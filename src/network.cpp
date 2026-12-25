#include "network.h"
#include "options.h"
#include "filesystem.h"
#include "json.h"
#include "catacharset.h"
#include <algorithm>
#include <fstream>
#include <chrono>
#include <curl/curl.h>
#include <map>
#include <vector>
#include <memory>
#include <sstream>
#include <iomanip>
#include "messages.h"

namespace
{

std::string json_escape( const std::string &value )
{
    std::string result;
    for( char c : value ) {
        switch( c ) {
            case '\"': result += "\\\""; break;
            case '\\': result += "\\\\"; break;
            case '\b': result += "\\b"; break;
            case '\f': result += "\\f"; break;
            case '\n': result += "\\n"; break;
            case '\r': result += "\\r"; break;
            case '\t': result += "\\t"; break;
            default:
                // JSON 不允许裸控制字符（U+0000–U+001F）。上面已处理常见的几个，
                // 其余一律转成 \u00XX，否则整条请求体会被服务端判为非法 JSON
                if( static_cast<unsigned char>( c ) < 0x20 ) {
                    static const char hex_digits[] = "0123456789abcdef";
                    const unsigned char uc = static_cast<unsigned char>( c );
                    result += "\\u00";
                    result += hex_digits[( uc >> 4 ) & 0xF];
                    result += hex_digits[uc & 0xF];
                } else {
                    result += c;
                }
                break;
        }
    }
    return result;
}

std::string url_encode( const std::string &value )
{
    char *encoded = curl_easy_escape( nullptr, value.c_str(), static_cast<int>( value.length() ) );
    std::string result;
    result = encoded;
    curl_free( encoded );
    return result;
}

struct Request
{
    network::RequestId id;
    network::RequestStatus status;
    CURL *handle;
    curl_slist *headers;
    std::string response_body;
    std::string error_message;
    long http_code;
    bool is_post;
    std::string post_data;
    std::chrono::steady_clock::time_point start_time;
    long long elapsed_ms = 0;
    // ===== 流式（SSE）状态 =====
    bool is_stream = false;
    int timeout_ms = 120000;
    int idle_timeout_ms = 60000;
    std::string sse_pending;          // 尚未成行的 SSE 尾段
    std::string stream_content;       // 已剥离思考标签的可见正文
    std::string think_tag_pending;    // 可能属于跨 chunk 标签的尾段（<thi / </thi 等）
    bool in_think_tag = false;
    // 回复开头的 [[表情:名]] 缓冲：仅在 header 未判定且 stream_content 为空时暂存潜在前缀
    std::string expression_name;      // 命中后写入，供 result/progress 回填
    std::string expression_pending;   // 潜在表情标签前缀的暂存字节（未判定时不外泄）
    bool header_resolved = false;     // 头部是否已判定（命中标签或确定非标签）
    // 回复末尾的 [[表情:名]] 缓冲：正文末尾可能是尾部标签前缀，暂存不外泄；
    // 命中闭合标签时写入 tail_expression_name 并从可见正文剥离，流结束时 flush 残留。
    std::string tail_expression_name;    // 收尾表情标签（命中后写入）
    std::string tail_pending;            // 末尾潜在尾部标签前缀的暂存字节
    size_t reasoning_bytes = 0;
    int content_chars = 0;            // stream_content 的 UTF-8 字符数
    int reasoning_chars = 0;
    int chunks = 0;                   // 已解析的 JSON data chunk 数
    bool saw_done = false;
    std::string finish_reason;
    long long ttft_ms = -1;
    long long first_content_ms = -1;
    std::chrono::steady_clock::time_point last_data_ms;
    long http_code_early = 0;         // 首次 write 回调时取到的 HTTP 状态码
    bool idle_timed_out = false;
    bool has_usage = false;
    int prompt_tokens = 0;
    int completion_tokens = 0;
    int total_tokens = 0;
    int cache_hit_tokens = -1;
    int cache_miss_tokens = -1;
};

CURLM *g_multi_handle = nullptr;
network::RequestId g_next_id = 1;
std::map<network::RequestId, std::unique_ptr<Request>> g_requests;
// 活跃请求计数（Pending + InProgress），供 has_active_requests() O(1) 判断。
// 单线程模型，所有增减都在本文件内与状态迁移同步进行。
int g_active_count = 0;

bool is_active_status( network::RequestStatus s )
{
    return s == network::RequestStatus::Pending || s == network::RequestStatus::InProgress;
}

size_t write_callback( void *contents, size_t size, size_t nmemb, std::string *s )
{
    size_t new_length = size * nmemb;
    try {
        s->append( static_cast<char *>( contents ), new_length );
    } catch( std::bad_alloc & ) {
        return 0;
    }
    return new_length;
}

// ===== SSE 流式解析辅助 =====

long long ms_since( const std::chrono::steady_clock::time_point &t )
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now() - t ).count();
}

// UTF-8 字符数：按首字节计数（(c & 0xC0) != 0x80）
int utf8_char_count( const std::string &s )
{
    int n = 0;
    for( const char c : s ) {
        if( ( static_cast<unsigned char>( c ) & 0xC0 ) != 0x80 ) {
            ++n;
        }
    }
    return n;
}

void append_visible_text( Request *req, const std::string &text )
{
    if( text.empty() ) {
        return;
    }
    if( req->first_content_ms < 0 ) {
        req->first_content_ms = ms_since( req->start_time );
    }
    req->stream_content += text;
    req->content_chars += utf8_char_count( text );
}

// 思考内容只累加字节数/字数，严禁写入 stream_content
void append_reasoning_text( Request *req, const std::string &text )
{
    if( text.empty() ) {
        return;
    }
    req->reasoning_bytes += text.size();
    req->reasoning_chars += utf8_char_count( text );
}

// 返回 text 末尾与 tag 前缀匹配的最长后缀长度（严格短于 tag 本身）
size_t partial_tag_suffix_len( const std::string &text, const std::string &tag )
{
    const size_t max_len = std::min( text.size(), tag.size() - 1 );
    for( size_t len = max_len; len > 0; --len ) {
        if( text.compare( text.size() - len, len, tag, 0, len ) == 0 ) {
            return len;
        }
    }
    return 0;
}

// 回复开头的 [[表情:名]] 缓冲：只在 header 未判定、stream_content 为空时暂存潜在前缀。
// 返回本次可写入 stream_content 的净文本；命中标签时写入 req->expression_name，标签本身不外泄。
static std::string feed_expression_header( Request *req, const std::string &text )
{
    if( req->header_resolved ) {
        return text;
    }
    req->expression_pending += text;
    const std::string &buf = req->expression_pending;
    // 跳过前导空白
    size_t lead = 0;
    while( lead < buf.size() && ( buf[lead] == ' ' || buf[lead] == '\t' ||
                                  buf[lead] == '\r' || buf[lead] == '\n' ) ) {
        ++lead;
    }
    if( lead >= buf.size() ) {
        // 暂时全是空白：继续缓冲，超过 64 字节当普通正文 flush（防无限暂存）
        if( buf.size() > 64 ) {
            req->header_resolved = true;
            const std::string out = req->expression_pending;
            req->expression_pending.clear();
            return out;
        }
        return std::string();
    }
    if( buf[lead] != '[' ) {
        // 首个非空字符不是 '['：确定不是表情标签，立即 flush 全部暂存
        req->header_resolved = true;
        const std::string out = req->expression_pending;
        req->expression_pending.clear();
        return out;
    }
    static const std::string open_half = "[[表情:";
    static const std::string open_full = "[[表情：";
    const std::string *open = nullptr;
    if( buf.compare( lead, open_half.size(), open_half ) == 0 ) {
        open = &open_half;
    } else if( buf.compare( lead, open_full.size(), open_full ) == 0 ) {
        open = &open_full;
    }
    if( open == nullptr ) {
        // 可能只是标签前缀还没到齐（例如只收到 "[[" 或 "[[表"）：判断是否为某个 open 的前缀
        const size_t remain = buf.size() - lead;
        bool still_possible = false;
        for( const std::string *cand : { &open_half, &open_full } ) {
            const size_t n = std::min( remain, cand->size() );
            if( buf.compare( lead, n, *cand, 0, n ) == 0 ) {
                still_possible = true;
                break;
            }
        }
        if( still_possible && buf.size() <= 64 ) {
            return std::string();
        }
        req->header_resolved = true;
        const std::string out = req->expression_pending;
        req->expression_pending.clear();
        return out;
    }
    // 已匹配开标签，找闭合 "]]"
    const size_t label_start = lead + open->size();
    const size_t close = buf.find( "]]", label_start );
    if( close == std::string::npos ) {
        if( buf.size() > 64 ) {
            req->header_resolved = true;
            const std::string out = req->expression_pending;
            req->expression_pending.clear();
            return out;
        }
        return std::string();
    }
    // 命中：提取标签（trim 空白/引号），写入 expression_name
    std::string label = buf.substr( label_start, close - label_start );
    const size_t b = label.find_first_not_of( " \t\r\n\"'" );
    const size_t e = label.find_last_not_of( " \t\r\n\"'" );
    if( b != std::string::npos && e >= b ) {
        req->expression_name = label.substr( b, e - b + 1 );
    }
    req->header_resolved = true;
    // 丢弃前导空白 + 标签 + 紧随的空白/单换行，剩余作为正文
    size_t after = close + 2;
    while( after < buf.size() && ( buf[after] == ' ' || buf[after] == '\t' ||
                                   buf[after] == '\r' || buf[after] == '\n' ) ) {
        ++after;
    }
    const std::string out = buf.substr( after );
    req->expression_pending.clear();
    return out;
}

// 流结束（含 [DONE]）时把未闭合的暂存字节 flush 回正文，防丢字（如服务器只吐了半个 "[["）
static void flush_expression_header( Request *req )
{
    if( !req->header_resolved && !req->expression_pending.empty() ) {
        req->header_resolved = true;
        const std::string out = req->expression_pending;
        req->expression_pending.clear();
        append_visible_text( req, out );
    }
}

// 回复末尾的 [[表情:名]] 缓冲：正文末尾可能是尾部标签的前缀或未闭合标签，暂存不外泄；
// 一旦凑齐完整闭合标签就写入 req->tail_expression_name 并从可见正文剥离（含其前导空白/换行）。
// 返回本次可写入 stream_content 的净文本。兼容半角/全角冒号。
static std::string feed_expression_tail( Request *req, const std::string &text )
{
    std::string buf = req->tail_pending + text;
    req->tail_pending.clear();
    static const std::string open_half = "[[表情:";
    static const std::string open_full = "[[表情：";
    std::string out;
    size_t pos = 0;
    while( pos < buf.size() ) {
        const size_t p = buf.find( "[[", pos );
        if( p == std::string::npos ) {
            // 末尾可能是 open 串的前缀片段，暂存不外泄
            const std::string rest = buf.substr( pos );
            const size_t h = std::max( partial_tag_suffix_len( rest, open_half ),
                                       partial_tag_suffix_len( rest, open_full ) );
            out += rest.substr( 0, rest.size() - h );
            req->tail_pending = rest.substr( rest.size() - h );
            break;
        }
        const std::string *open = nullptr;
        if( buf.compare( p, open_half.size(), open_half ) == 0 ) {
            open = &open_half;
        } else if( buf.compare( p, open_full.size(), open_full ) == 0 ) {
            open = &open_full;
        }
        if( open == nullptr ) {
            // 可能是 open 前缀还没到齐（如 "[["、"[[表"）：暂存等待，过长则当普通正文
            const size_t remain = buf.size() - p;
            bool still_possible = false;
            for( const std::string *cand : { &open_half, &open_full } ) {
                const size_t n = std::min( remain, cand->size() );
                if( buf.compare( p, n, *cand, 0, n ) == 0 ) {
                    still_possible = true;
                    break;
                }
            }
            if( still_possible && remain <= 64 ) {
                // 标签前导换行/空白一并暂存，避免跨 chunk 时提前漏到正文末尾
                size_t cut = p;
                while( cut > pos && ( buf[cut - 1] == ' ' || buf[cut - 1] == '\t' ||
                                      buf[cut - 1] == '\r' || buf[cut - 1] == '\n' ) ) {
                    --cut;
                }
                out += buf.substr( pos, cut - pos );
                req->tail_pending = buf.substr( cut );
                break;
            }
            out += buf.substr( pos, p + 2 - pos );
            pos = p + 2;
            continue;
        }
        const size_t label_start = p + open->size();
        const size_t close = buf.find( "]]", label_start );
        if( close == std::string::npos ) {
            // 已匹配 open 但未闭合：长度合理就暂存等待，过长则当普通正文
            const size_t remain = buf.size() - p;
            if( remain <= 64 ) {
                size_t cut = p;
                while( cut > pos && ( buf[cut - 1] == ' ' || buf[cut - 1] == '\t' ||
                                      buf[cut - 1] == '\r' || buf[cut - 1] == '\n' ) ) {
                    --cut;
                }
                out += buf.substr( pos, cut - pos );
                req->tail_pending = buf.substr( cut );
                break;
            }
            out += buf.substr( pos );
            return out;
        }
        // 命中完整尾部标签：提取 label（trim 空白/引号），写入 tail_expression_name
        std::string label = buf.substr( label_start, close - label_start );
        const size_t b = label.find_first_not_of( " \t\r\n\"'" );
        const size_t e = label.find_last_not_of( " \t\r\n\"'" );
        if( b != std::string::npos && e >= b ) {
            req->tail_expression_name = label.substr( b, e - b + 1 );
        }
        // 丢弃标签及其前导的换行/空白（标签独占一行）
        std::string head = buf.substr( pos, p - pos );
        while( !head.empty() && ( head.back() == ' ' || head.back() == '\t' ||
                                  head.back() == '\r' || head.back() == '\n' ) ) {
            head.pop_back();
        }
        out += head;
        pos = close + 2;
        // 标签独占最后一行：跳过其后紧随的空白/换行，避免残留空行
        while( pos < buf.size() && ( buf[pos] == ' ' || buf[pos] == '\t' ||
                                     buf[pos] == '\r' || buf[pos] == '\n' ) ) {
            ++pos;
        }
    }
    return out;
}

// 流结束时把未闭合的尾部标签暂存字节 flush 回正文，防丢字（如服务器只吐了半个 "[["）
static void flush_expression_tail( Request *req )
{
    if( !req->tail_pending.empty() ) {
        const std::string out = req->tail_pending;
        req->tail_pending.clear();
        append_visible_text( req, out );
    }
}

// 轻量 <think>...</think> 状态机：支持跨 chunk 边界标签；未闭合标签碎片暂存不显示
void feed_stream_content( Request *req, const std::string &piece )
{
    if( piece.empty() && req->think_tag_pending.empty() ) {
        return;
    }
    std::string work = req->think_tag_pending + piece;
    req->think_tag_pending.clear();
    static const std::string open_tag = "<think>";
    static const std::string close_tag = "</think>";
    while( !work.empty() ) {
        if( !req->in_think_tag ) {
            const size_t pos = work.find( open_tag );
            if( pos != std::string::npos ) {
                append_visible_text( req, feed_expression_tail( req,
                                    feed_expression_header( req, work.substr( 0, pos ) ) ) );
                req->in_think_tag = true;
                work.erase( 0, pos + open_tag.size() );
            } else {
                const size_t hold = partial_tag_suffix_len( work, open_tag );
                append_visible_text( req, feed_expression_tail( req,
                                    feed_expression_header( req, work.substr( 0, work.size() - hold ) ) ) );
                req->think_tag_pending = work.substr( work.size() - hold );
                work.clear();
            }
        } else {
            const size_t pos = work.find( close_tag );
            if( pos != std::string::npos ) {
                append_reasoning_text( req, work.substr( 0, pos ) );
                req->in_think_tag = false;
                work.erase( 0, pos + close_tag.size() );
            } else {
                const size_t hold = partial_tag_suffix_len( work, close_tag );
                append_reasoning_text( req, work.substr( 0, work.size() - hold ) );
                req->think_tag_pending = work.substr( work.size() - hold );
                work.clear();
            }
        }
    }
}

void parse_stream_data_line( Request *req, const std::string &payload )
{
    if( req->ttft_ms < 0 ) {
        req->ttft_ms = ms_since( req->start_time );
    }
    if( payload == "[DONE]" ) {
        req->saw_done = true;
        // 流结束：把未闭合的表情标签暂存字节 flush 回正文，防丢字
        flush_expression_header( req );
        flush_expression_tail( req );
        return;
    }
    ++req->chunks;
    try {
        std::istringstream ss( payload );
        TextJsonIn jsin( ss );
        TextJsonObject jo = jsin.get_object();
        jo.allow_omitted_members();

        // 先读顶层 usage：兼容 {"choices":[],"usage":{...}} 的末尾 usage chunk
        try {
            if( jo.has_object( "usage" ) ) {
                TextJsonObject usage = jo.get_object( "usage" );
                usage.allow_omitted_members();
                bool any = false;
                if( usage.has_number( "prompt_tokens" ) ) {
                    req->prompt_tokens = usage.get_int( "prompt_tokens" );
                    any = true;
                }
                if( usage.has_number( "completion_tokens" ) ) {
                    req->completion_tokens = usage.get_int( "completion_tokens" );
                    any = true;
                }
                if( usage.has_number( "total_tokens" ) ) {
                    req->total_tokens = usage.get_int( "total_tokens" );
                    any = true;
                }
                // DeepSeek 字段
                if( usage.has_number( "prompt_cache_hit_tokens" ) ) {
                    req->cache_hit_tokens = usage.get_int( "prompt_cache_hit_tokens" );
                    req->cache_miss_tokens = usage.has_number( "prompt_cache_miss_tokens" ) ?
                                             usage.get_int( "prompt_cache_miss_tokens" ) : 0;
                    any = true;
                }
                if( usage.has_number( "prompt_cache_miss_tokens" ) ) {
                    req->cache_miss_tokens = usage.get_int( "prompt_cache_miss_tokens" );
                    any = true;
                }
                // OpenAI 兼容字段：prompt_tokens_details.cached_tokens
                if( req->cache_hit_tokens < 0 && usage.has_object( "prompt_tokens_details" ) ) {
                    TextJsonObject details = usage.get_object( "prompt_tokens_details" );
                    details.allow_omitted_members();
                    if( details.has_number( "cached_tokens" ) ) {
                        req->cache_hit_tokens = details.get_int( "cached_tokens" );
                        if( req->cache_miss_tokens < 0 && req->prompt_tokens > 0 ) {
                            req->cache_miss_tokens = std::max( 0, req->prompt_tokens - req->cache_hit_tokens );
                        }
                        any = true;
                    }
                }
                if( any ) {
                    req->has_usage = true;
                }
            }
        } catch( ... ) {
            // usage 字段异常不影响正文解析
        }

        // 再读 choices[0]
        try {
            if( !jo.has_array( "choices" ) ) {
                return;
            }
            TextJsonArray choices = jo.get_array( "choices" );
            if( choices.empty() ) {
                return;
            }
            TextJsonObject choice = choices.get_object( 0 );
            choice.allow_omitted_members();
            if( choice.has_string( "finish_reason" ) ) {
                const std::string fr = choice.get_string( "finish_reason" );
                if( !fr.empty() ) {
                    req->finish_reason = fr;
                }
            }
            if( !choice.has_object( "delta" ) ) {
                return;
            }
            TextJsonObject delta = choice.get_object( "delta" );
            delta.allow_omitted_members();
            // 思考字段：只累加字数，绝不拼入可见正文
            if( delta.has_string( "reasoning_content" ) ) {
                append_reasoning_text( req, delta.get_string( "reasoning_content" ) );
            }
            if( delta.has_string( "reasoning" ) ) {
                append_reasoning_text( req, delta.get_string( "reasoning" ) );
            }
            if( delta.has_string( "content" ) ) {
                feed_stream_content( req, delta.get_string( "content" ) );
            }
        } catch( ... ) {
            // 单行 JSON 坏行 / 字段类型异常：跳过，不中断整条流
        }
    } catch( ... ) {
        // 坏行跳过
    }
}

// 从 sse_pending 切出完整行并处理 data: 行
void process_sse_pending( Request *req )
{
    std::string buffer;
    buffer.swap( req->sse_pending );
    size_t start = 0;
    while( true ) {
        const size_t nl = buffer.find( '\n', start );
        if( nl == std::string::npos ) {
            break;
        }
        std::string line = buffer.substr( start, nl - start );
        start = nl + 1;
        if( !line.empty() && line.back() == '\r' ) {
            line.pop_back();
        }
        if( line.empty() ) {
            continue;
        }
        if( line[0] == ':' || line.rfind( "event:", 0 ) == 0 || line.rfind( "id:", 0 ) == 0 ) {
            continue;
        }
        if( line.rfind( "data:", 0 ) != 0 ) {
            continue;
        }
        std::string payload = line.substr( 5 );
        if( !payload.empty() && payload[0] == ' ' ) {
            payload.erase( 0, 1 );
        }
        if( payload.empty() ) {
            continue;
        }
        parse_stream_data_line( req, payload );
    }
    if( start < buffer.size() ) {
        req->sse_pending = buffer.substr( start );
    }
}

size_t stream_write_callback( void *contents, size_t size, size_t nmemb, Request *req )
{
    if( req == nullptr ) {
        return 0;
    }
    const size_t new_length = size * nmemb;
    try {
        const char *data = static_cast<const char *>( contents );
        // 原始字节仅用于非 200 错误解析或排障，不参与正文
        req->response_body.append( data, new_length );
        req->last_data_ms = std::chrono::steady_clock::now();

        // 首次进入时取 HTTP 状态码（write 回调发生在响应头之后）
        if( req->http_code_early == 0 && req->handle != nullptr ) {
            long code = 0;
            if( curl_easy_getinfo( req->handle, CURLINFO_RESPONSE_CODE, &code ) == CURLE_OK ) {
                req->http_code_early = code;
            }
        }
        // 非 200：不做 SSE 解析，原始响应体已保留供上层解析错误
        if( req->http_code_early != 0 && req->http_code_early != 200 ) {
            return new_length;
        }
        // 状态码尚未取到：先缓存，待后续回调取到后再解析
        req->sse_pending.append( data, new_length );
        if( req->http_code_early == 0 ) {
            return new_length;
        }
        process_sse_pending( req );
    } catch( const std::bad_alloc & ) {
        return 0;
    } catch( ... ) {
        // 解析侧异常不打断传输
    }
    return new_length;
}

curl_slist *build_curl_headers( const network::Headers &headers )
{
    curl_slist *list = nullptr;
    for( const auto &pair : headers ) {
        std::string header = pair.first + ": " + pair.second;
        list = curl_slist_append( list, header.c_str() );
    }
    return list;
}

Request *find_request( CURL *handle )
{
    for( auto &pair : g_requests ) {
        if( pair.second->handle == handle ) {
            return pair.second.get();
        }
    }
    return nullptr;
}

Request *find_request( network::RequestId id )
{
    auto it = g_requests.find( id );
    if( it != g_requests.end() ) {
        return it->second.get();
    }
    return nullptr;
}

} // anonymous namespace

namespace network
{

std::string strip_leading_expression_tag( std::string &text, std::string &out_label )
{
    out_label.clear();
    // 忽略开头空白
    size_t pos = 0;
    while( pos < text.size() && ( text[pos] == ' ' || text[pos] == '\t' ||
                                  text[pos] == '\r' || text[pos] == '\n' ) ) {
        ++pos;
    }
    // 兼容半角/全角冒号：[[表情:xxx]] 与 [[表情：xxx]]
    static const std::string open_half = "[[表情:";
    static const std::string open_full = "[[表情：";
    const std::string *open = nullptr;
    if( text.compare( pos, open_half.size(), open_half ) == 0 ) {
        open = &open_half;
    } else if( text.compare( pos, open_full.size(), open_full ) == 0 ) {
        open = &open_full;
    }
    if( open == nullptr ) {
        return text;
    }
    const size_t label_start = pos + open->size();
    const size_t close = text.find( "]]", label_start );
    if( close == std::string::npos ) {
        return text;
    }
    std::string label = text.substr( label_start, close - label_start );
    // trim 首尾空白与引号
    const size_t b = label.find_first_not_of( " \t\r\n\"'" );
    if( b == std::string::npos ) {
        return text;
    }
    const size_t e = label.find_last_not_of( " \t\r\n\"'" );
    label = label.substr( b, e - b + 1 );
    if( label.empty() ) {
        return text;
    }
    // 移除标签及其后的空白（含单个换行与前导空白），只裁这一处
    size_t after = close + 2;
    while( after < text.size() && ( text[after] == ' ' || text[after] == '\t' ||
                                    text[after] == '\r' || text[after] == '\n' ) ) {
        ++after;
    }
    text.erase( 0, after );
    out_label = label;
    return text;
}

std::string strip_trailing_expression_tag( std::string &text, std::string &out_label )
{
    out_label.clear();
    // 忽略尾部空白
    size_t end = text.size();
    while( end > 0 && ( text[end - 1] == ' ' || text[end - 1] == '\t' ||
                        text[end - 1] == '\r' || text[end - 1] == '\n' ) ) {
        --end;
    }
    if( end < 2 || text.compare( end - 2, 2, "]]" ) != 0 ) {
        return text;
    }
    // 兼容半角/全角冒号：从尾部回找最近的 "[[表情" 起点
    static const std::string stem = "[[表情";
    const size_t stem_pos = text.rfind( stem, end - 2 );
    if( stem_pos == std::string::npos || end - 2 < stem_pos + stem.size() ) {
        return text;
    }
    const size_t label_start = stem_pos + stem.size();
    const size_t colon = text[label_start];
    // 半角冒号 1 字节（0x3A），全角冒号 3 字节（0xEF 0xBC 0x9A）
    size_t label_begin = std::string::npos;
    if( colon == ':' ) {
        label_begin = label_start + 1;
    } else if( label_start + 3 <= end - 2 &&
               static_cast<unsigned char>( text[label_start] ) == 0xEF &&
               static_cast<unsigned char>( text[label_start + 1] ) == 0xBC &&
               static_cast<unsigned char>( text[label_start + 2] ) == 0x9A ) {
        label_begin = label_start + 3;
    }
    if( label_begin == std::string::npos ) {
        return text;
    }
    std::string label = text.substr( label_begin, ( end - 2 ) - label_begin );
    const size_t b = label.find_first_not_of( " \t\r\n\"'" );
    if( b == std::string::npos ) {
        return text;
    }
    const size_t e = label.find_last_not_of( " \t\r\n\"'" );
    label = label.substr( b, e - b + 1 );
    if( label.empty() ) {
        return text;
    }
    // 移除标签及其前导空白/换行（标签独占一行），只裁这一处
    size_t cut = stem_pos;
    while( cut > 0 && ( text[cut - 1] == ' ' || text[cut - 1] == '\t' ||
                        text[cut - 1] == '\r' || text[cut - 1] == '\n' ) ) {
        --cut;
    }
    text.erase( cut );
    out_label = label;
    return text;
}

bool init()
{
    if( g_multi_handle ) {
        return true;
    }
    CURLcode res = curl_global_init( CURL_GLOBAL_DEFAULT );
    if( res != CURLE_OK ) {
        return false;
    }
    g_multi_handle = curl_multi_init();
    return g_multi_handle != nullptr;
}

void cleanup()
{
    for( auto &pair : g_requests ) {
        if( pair.second->handle ) {
            curl_multi_remove_handle( g_multi_handle, pair.second->handle );
            curl_easy_cleanup( pair.second->handle );
        }
        if( pair.second->headers ) {
            curl_slist_free_all( pair.second->headers );
        }
    }
    g_requests.clear();
    g_active_count = 0;

    if( g_multi_handle ) {
        curl_multi_cleanup( g_multi_handle );
        g_multi_handle = nullptr;
    }
    curl_global_cleanup();
}

RequestId start_get( const std::string &url )
{
    return start_get( url, Headers{} );
}

RequestId start_get( const std::string &url, const Headers &headers )
{
    CURL *handle = curl_easy_init();
    if( !handle ) {
        return 0;
    }

    RequestId id = g_next_id++;
    auto req = std::make_unique<Request>();
    req->id = id;
    req->status = RequestStatus::Pending;
    req->handle = handle;
    req->http_code = 0;
    req->is_post = false;
    req->headers = build_curl_headers( headers );
    req->start_time = std::chrono::steady_clock::now();
    req->last_data_ms = req->start_time;

    curl_easy_setopt( handle, CURLOPT_URL, url.c_str() );
    curl_easy_setopt( handle, CURLOPT_WRITEFUNCTION, write_callback );
    curl_easy_setopt( handle, CURLOPT_WRITEDATA, &req->response_body );
    curl_easy_setopt( handle, CURLOPT_FOLLOWLOCATION, 1L );
    curl_easy_setopt( handle, CURLOPT_SSL_VERIFYPEER, 0L );
    curl_easy_setopt( handle, CURLOPT_SSL_VERIFYHOST, 0L );
    if( req->headers ) {
        curl_easy_setopt( handle, CURLOPT_HTTPHEADER, req->headers );
    }
    curl_easy_setopt( handle, CURLOPT_PRIVATE, req.get() );

    curl_multi_add_handle( g_multi_handle, handle );
    req->status = RequestStatus::InProgress;

    g_requests[id] = std::move( req );
    ++g_active_count;
    return id;
}

RequestId start_post_impl( const std::string &url, const std::string &data,
                           const Headers &headers, bool stream,
                           int timeout_ms, int idle_timeout_ms );

RequestId start_post( const std::string &url, const std::string &data )
{
    return start_post( url, data, Headers{} );
}

RequestId start_post( const std::string &url, const std::string &data, const Headers &headers )
{
    return start_post_impl( url, data, headers, false, 120000, 60000 );
}

RequestId start_post_impl( const std::string &url, const std::string &data,
                           const Headers &headers, bool stream,
                           int timeout_ms, int idle_timeout_ms )
{
    CURL *handle = curl_easy_init();
    if( !handle ) {
        return 0;
    }

    RequestId id = g_next_id++;
    auto req = std::make_unique<Request>();
    req->id = id;
    req->status = RequestStatus::Pending;
    req->handle = handle;
    req->http_code = 0;
    req->is_post = true;
    req->post_data = data;
    req->headers = build_curl_headers( headers );
    req->start_time = std::chrono::steady_clock::now();
    req->last_data_ms = req->start_time;
    req->is_stream = stream;
    req->timeout_ms = timeout_ms > 0 ? timeout_ms : 120000;
    req->idle_timeout_ms = idle_timeout_ms > 0 ? idle_timeout_ms : 60000;

    curl_easy_setopt( handle, CURLOPT_URL, url.c_str() );
    curl_easy_setopt( handle, CURLOPT_POSTFIELDS, req->post_data.c_str() );
    curl_easy_setopt( handle, CURLOPT_POSTFIELDSIZE, req->post_data.size() );
    if( stream ) {
        curl_easy_setopt( handle, CURLOPT_WRITEFUNCTION, stream_write_callback );
        curl_easy_setopt( handle, CURLOPT_WRITEDATA, req.get() );
    } else {
        curl_easy_setopt( handle, CURLOPT_WRITEFUNCTION, write_callback );
        curl_easy_setopt( handle, CURLOPT_WRITEDATA, &req->response_body );
    }
    curl_easy_setopt( handle, CURLOPT_FOLLOWLOCATION, 1L );
    curl_easy_setopt( handle, CURLOPT_SSL_VERIFYPEER, 0L );
    curl_easy_setopt( handle, CURLOPT_SSL_VERIFYHOST, 0L );
    if( req->headers ) {
        curl_easy_setopt( handle, CURLOPT_HTTPHEADER, req->headers );
    }
    curl_easy_setopt( handle, CURLOPT_PRIVATE, req.get() );

    curl_multi_add_handle( g_multi_handle, handle );
    req->status = RequestStatus::InProgress;

    g_requests[id] = std::move( req );
    ++g_active_count;
    return id;
}

void process()
{
    if( !g_multi_handle ) {
        return;
    }

    int running_handles = 0;
    CURLMcode mc;

    do {
        mc = curl_multi_perform( g_multi_handle, &running_handles );
    } while( mc == CURLM_CALL_MULTI_PERFORM );

    int msgs_left;
    CURLMsg *msg;
    while( ( msg = curl_multi_info_read( g_multi_handle, &msgs_left ) ) != nullptr ) {
        if( msg->msg == CURLMSG_DONE ) {
            CURL *handle = msg->easy_handle;
            Request *req = find_request( handle );
            if( req ) {
                // 请求结束即定格耗时：正常响应、HTTP 错误码（curl 仍算完成）都走这里
                req->elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                      std::chrono::steady_clock::now() - req->start_time ).count();
                if( is_active_status( req->status ) && g_active_count > 0 ) {
                    --g_active_count;
                }
                if( msg->data.result == CURLE_OK ) {
                    curl_easy_getinfo( handle, CURLINFO_RESPONSE_CODE, &req->http_code );
                    req->status = RequestStatus::Completed;
                } else {
                    req->status = RequestStatus::Failed;
                    req->error_message = curl_easy_strerror( msg->data.result );
                    if( req->response_body.empty() ) {
                        req->response_body = "Error: " + req->error_message;
                    }
                }
                curl_multi_remove_handle( g_multi_handle, handle );
            }
        }
    }
    
    // 检查超时请求
    auto now = std::chrono::steady_clock::now();
    for( auto &pair : g_requests ) {
        Request *req = pair.second.get();
        if( req->status == RequestStatus::InProgress ) {
            const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                        now - req->start_time ).count();
            if( req->is_stream ) {
                const int total_limit = req->timeout_ms > 0 ? req->timeout_ms : 120000;
                const int idle_limit = req->idle_timeout_ms > 0 ? req->idle_timeout_ms : 60000;
                const auto idle_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                         now - req->last_data_ms ).count();
                const bool total_timed_out = elapsed_ms >= total_limit;
                const bool idle_timed_out = !total_timed_out && idle_ms >= idle_limit;
                if( total_timed_out || idle_timed_out ) {
                    if( g_active_count > 0 ) {
                        --g_active_count;
                    }
                    req->status = RequestStatus::Failed;
                    req->elapsed_ms = elapsed_ms;
                    req->idle_timed_out = idle_timed_out;
                    if( idle_timed_out ) {
                        req->error_message = "Stream idle timeout after " +
                                             std::to_string( idle_limit / 1000 ) + " seconds";
                    } else {
                        req->error_message = "Request timed out after " +
                                             std::to_string( total_limit / 1000 ) + " seconds";
                    }
                    // 不覆盖 stream_content，也不把原始 SSE 当错误文本
                    if( req->handle ) {
                        curl_multi_remove_handle( g_multi_handle, req->handle );
                    }
                }
            } else {
                // 非流式：默认 120000ms（与旧行为一致）；主动发言等可显式配置更短超时
                const int total_limit = req->timeout_ms > 0 ? req->timeout_ms : 120000;
                if( elapsed_ms >= total_limit ) {
                    if( g_active_count > 0 ) {
                        --g_active_count;
                    }
                    req->status = RequestStatus::Failed;
                    req->elapsed_ms = elapsed_ms;
                    req->error_message = "Request timed out after " +
                                         std::to_string( total_limit / 1000 ) + " seconds";
                    req->response_body = "Error: " + req->error_message;
                    if( req->handle ) {
                        curl_multi_remove_handle( g_multi_handle, req->handle );
                    }
                }
            }
        }
    }
}

RequestStatus get_status( RequestId id )
{
    Request *req = find_request( id );
    if( req ) {
        return req->status;
    }
    return RequestStatus::Failed;
}

RequestResult get_result( RequestId id )
{
    RequestResult result;
    Request *req = find_request( id );
    if( req ) {
        result.status = req->status;
        result.http_code = req->http_code;
        result.error_message = req->error_message;
        result.elapsed_ms = req->elapsed_ms;
        result.is_stream = req->is_stream;
        if( req->is_stream ) {
            // 兜底：流可能未发 [DONE] 就结束，这里再 flush 一次未闭合的表情暂存
            flush_expression_header( req );
            flush_expression_tail( req );
            result.content = req->stream_content;
            result.expression_name = req->expression_name;
            result.tail_expression_name = req->tail_expression_name;
            // 流式请求只回传非 200 的错误响应体；HTTP 200 的原始 SSE 不向上层暴露
            const long code = req->http_code != 0 ? req->http_code : req->http_code_early;
            if( code != 0 && code != 200 ) {
                result.response_body = req->response_body;
            }
            result.has_usage = req->has_usage;
            result.prompt_tokens = req->prompt_tokens;
            result.completion_tokens = req->completion_tokens;
            result.total_tokens = req->total_tokens;
            result.cache_hit_tokens = req->cache_hit_tokens;
            result.cache_miss_tokens = req->cache_miss_tokens;
            result.finish_reason = req->finish_reason;
            result.saw_done = req->saw_done;
            result.chunks = req->chunks;
            result.reasoning_chars = req->reasoning_chars;
            result.ttft_ms = req->ttft_ms;
            result.first_content_ms = req->first_content_ms;
            result.idle_timed_out = req->idle_timed_out;
        } else {
            result.response_body = req->response_body;
        }
    } else {
        result.status = RequestStatus::Failed;
        result.error_message = "Request not found";
    }
    return result;
}

bool get_stream_progress( RequestId id, StreamProgress &out )
{
    Request *req = find_request( id );
    if( !req ) {
        return false;
    }
    const long long live_elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                       std::chrono::steady_clock::now() - req->start_time ).count();
    out.is_stream = req->is_stream;
    out.elapsed_ms = req->elapsed_ms > 0 ? req->elapsed_ms : live_elapsed;
    if( !req->is_stream ) {
        out.content.clear();
        out.content_bytes = 0;
        out.content_chars = 0;
        out.reasoning_bytes = 0;
        out.reasoning_chars = 0;
        out.chunks = 0;
        out.ttft_ms = -1;
        out.first_content_ms = -1;
        out.saw_done = false;
        out.finish_reason.clear();
        return true;
    }
    if( !req->header_resolved && !req->expression_pending.empty() ) {
        // 等待期也可能读到未闭合的暂存字节：仅为展示一致性做 flush，不改 expression_name
        flush_expression_header( req );
    }
    out.expression_name = req->expression_name;
    out.tail_expression_name = req->tail_expression_name;
    out.content = req->stream_content;
    out.content_bytes = req->stream_content.size();
    out.content_chars = req->content_chars;
    out.reasoning_bytes = req->reasoning_bytes;
    out.reasoning_chars = req->reasoning_chars;
    out.chunks = req->chunks;
    out.ttft_ms = req->ttft_ms;
    out.first_content_ms = req->first_content_ms;
    out.saw_done = req->saw_done;
    out.finish_reason = req->finish_reason;
    return true;
}

void cancel_request( RequestId id )
{
    auto it = g_requests.find( id );
    if( it != g_requests.end() ) {
        Request *req = it->second.get();
        if( req->elapsed_ms == 0 ) {
            req->elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                  std::chrono::steady_clock::now() - req->start_time ).count();
        }
        if( req->handle ) {
            curl_multi_remove_handle( g_multi_handle, req->handle );
            curl_easy_cleanup( req->handle );
            req->handle = nullptr;
        }
        if( req->headers ) {
            curl_slist_free_all( req->headers );
            req->headers = nullptr;
        }
        // 只有仍在进行中的请求才转为 Failed 并扣减活跃计数；已完成/已失败的结果保持不变
        if( is_active_status( req->status ) ) {
            if( g_active_count > 0 ) {
                --g_active_count;
            }
            req->status = RequestStatus::Failed;
        }
    }
}

void release_request( RequestId id )
{
    auto it = g_requests.find( id );
    if( it == g_requests.end() ) {
        return;
    }
    Request *req = it->second.get();
    if( is_active_status( req->status ) ) {
        // 仍在等待/进行中：先安全取消（从 multi 移除、清理 easy/headers、扣减活跃计数）
        cancel_request( id );
    } else {
        // 已完成/失败/超时：handle 已从 multi 移除，这里只释放资源
        if( req->handle ) {
            curl_easy_cleanup( req->handle );
            req->handle = nullptr;
        }
        if( req->headers ) {
            curl_slist_free_all( req->headers );
            req->headers = nullptr;
        }
    }
    // 只删除本 id 的记录，绝不动其他请求
    g_requests.erase( it );
}

bool has_active_requests()
{
    return g_active_count > 0;
}

void pump_background()
{
    if( g_active_count == 0 || !g_multi_handle ) {
        return;
    }
    // 50ms 节流：快速长按移动或睡眠跳回合时 do_turn 会被高频调用，避免空转 curl_multi_perform
    static std::chrono::steady_clock::time_point last_pump{};
    const auto now = std::chrono::steady_clock::now();
    if( last_pump.time_since_epoch().count() != 0 &&
        now - last_pump < std::chrono::milliseconds( 50 ) ) {
        return;
    }
    last_pump = now;
    process();
}

void clear_completed()
{
    for( auto it = g_requests.begin(); it != g_requests.end(); ) {
        Request *req = it->second.get();
        if( req->status == RequestStatus::Completed || req->status == RequestStatus::Failed ) {
            if( req->handle ) {
                curl_easy_cleanup( req->handle );
            }
            if( req->headers ) {
                curl_slist_free_all( req->headers );
            }
            it = g_requests.erase( it );
        } else {
            ++it;
        }
    }
}

std::vector<RequestId> get_all_requests()
{
    std::vector<RequestId> ids;
    for( const auto &pair : g_requests ) {
        ids.push_back( pair.first );
    }
    return ids;
}

RequestId start_pollinations_request( const std::string &system_prompt, const std::string &user_prompt )
{
    return start_pollinations_request( system_prompt,
                                       std::vector<std::pair<std::string, std::string>>{},
                                       user_prompt );
}

RequestId start_pollinations_request( const std::string &system_prompt,
                                      const std::vector<std::pair<std::string, std::string>> &history,
                                      const std::string &user_prompt,
                                      const RequestConfig &cfg )
{
    // 三项配置都是「调用方给了就用，没给才读选项」。no_fallback 时没给就是空，
    // 用于已经单独填过地址的压缩请求——那种情况不该把通用密钥带过去
    const std::string api_key = !cfg.api_key.empty() ? cfg.api_key :
                                ( cfg.no_fallback ? std::string() : get_option<std::string>( "密钥" ) );
    const std::string model = !cfg.model.empty() ? cfg.model :
                              ( cfg.no_fallback ? std::string() : get_option<std::string>( "文本模型名称" ) );
    // 温度：调用方显式传入时用传入值（如记忆压缩用低温），否则用全局「温度」选项
    const float temp = cfg.temperature >= 0.0f ? cfg.temperature : get_option<float>( "温度" );
    std::string temperature_str = std::to_string( temp );
    // 思考强度：调用方显式传入优先；no_fallback（记忆压缩）视为 0，不读通用选项也不发字段
    const int effort = cfg.reasoning_effort >= 0 ? cfg.reasoning_effort :
                       ( cfg.no_fallback ? 0 : get_option<int>( "思考强度" ) );

    Headers headers;
    headers["Content-Type"] = "application/json";
    headers["Accept"] = cfg.stream ? "text/event-stream" : "application/json";
    if( !api_key.empty() ) {
        headers["Authorization"] = "Bearer " + api_key;
    }

    // messages 数组：system + 历史(user/assistant) + 本次 user，支持真多轮上下文
    std::string messages = "{\"content\":\"" + json_escape( system_prompt ) +
                           "\",\"role\":\"system\"}";
    for( const std::pair<std::string, std::string> &h : history ) {
        messages += ",{\"role\":\"" + json_escape( h.first ) +
                    "\",\"content\":\"" + json_escape( h.second ) + "\"}";
    }
    messages += ",{\"role\":\"user\",\"content\":\"" + json_escape( user_prompt ) + "\"}";
    std::string json_body = "{\"messages\":[" + messages + "], \"model\":\"" +
        json_escape(model.empty() ? "openai" : model ) +
        "\",\"stream\":" + ( cfg.stream ? "true" : "false" ) +
        ",\"temperature\":"+temperature_str;
    if( cfg.stream && cfg.stream_include_usage ) {
        json_body += ",\"stream_options\":{\"include_usage\":true}";
    }
    if( cfg.max_tokens > 0 ) {
        json_body += ",\"max_tokens\":" + std::to_string( cfg.max_tokens );
    }
    // 只在选了低/中/高时追加，默认「不设置」保持原有请求体不变
    if( effort == 1 ) {
        json_body += ",\"reasoning_effort\":\"low\"";
    } else if( effort == 2 ) {
        json_body += ",\"reasoning_effort\":\"medium\"";
    } else if( effort == 3 ) {
        json_body += ",\"reasoning_effort\":\"high\"";
    }
    // 显式关闭思考（DeepSeek OpenAI 兼容格式）：默认开启思考的模型必须传这个字段，
    // 否则即便不发 reasoning_effort 仍会产出思维链 token（2026-12-20 过程总结实测 1008 output）
    // enable_thinking_param 与 thinking.type 互斥：本字段优先，避免同一请求同时塞两种参数
    // （SiliconFlow 的 GLM-5.2 只认 enable_thinking，DeepSeek 系网关认 thinking.type）
    if( cfg.enable_thinking_param == 0 ) {
        json_body += ",\"enable_thinking\":false";
    } else if( cfg.enable_thinking_param == 1 ) {
        json_body += ",\"enable_thinking\":true";
    } else if( cfg.disable_thinking ) {
        json_body += ",\"thinking\":{\"type\":\"disabled\"}";
    } else if( cfg.enable_thinking ) {
        json_body += ",\"thinking\":{\"type\":\"enabled\"}";
    }
    json_body += "}";

    std::string base_url = !cfg.base_url.empty() ? cfg.base_url :
                           ( cfg.no_fallback ? std::string() : get_option<std::string>( "API地址" ) );
    if( !base_url.empty() && base_url.back() == '/' ) {
        base_url.pop_back();
    }
    // 兼容玩家把地址填到 /v1 的情况（OpenAI 兼容接口的常见写法），
    // 不去重会拼成 .../v1/v1/chat/completions
    if( base_url.size() >= 3 && base_url.compare( base_url.size() - 3, 3, "/v1" ) == 0 ) {
        base_url.erase( base_url.size() - 3 );
    }
    std::string url = base_url + "/v1/chat/completions";

    return start_post_impl( url, json_body, headers, cfg.stream,
                            cfg.timeout_ms, cfg.idle_timeout_ms );
}

std::string parse_pollinations_response( const std::string &json_response, bool include_token_usage,
        int *out_prompt, int *out_completion, int *out_cache_hit, int *out_cache_miss,
        std::string *out_finish_reason, int *out_reasoning_chars )
{
    try {
        std::istringstream ss( json_response );
        TextJsonIn jsin( ss );
        TextJsonObject jo = jsin.get_object();
        jo.allow_omitted_members();

        if( !jo.has_member( "choices" ) ) {
            return "";
        }

        TextJsonArray choices = jo.get_array( "choices" );
        if( choices.empty() ) {
            return "";
        }

        TextJsonObject choice = choices.get_object( 0 );
        choice.allow_omitted_members();
        if( !choice.has_member( "message" ) ) {
            return "";
        }

        TextJsonObject message = choice.get_object( "message" );
        message.allow_omitted_members();
        if( !message.has_member( "content" ) ) {
            return "";
        }

        std::string content = message.get_string( "content" );

        // 思考字数只统计不拼接：两套别名取其一，正文/历史/日志都不接触思考正文
        if( out_reasoning_chars != nullptr ) {
            *out_reasoning_chars = 0;
            if( message.has_string( "reasoning_content" ) ) {
                *out_reasoning_chars = utf8_char_count( message.get_string( "reasoning_content" ) );
            } else if( message.has_string( "reasoning" ) ) {
                *out_reasoning_chars = utf8_char_count( message.get_string( "reasoning" ) );
            }
        }

        // 结束原因：length 表示输出撞到服务商上限被截断（与「模型自己写短了」区分开）
        if( out_finish_reason != nullptr ) {
            if( choice.has_member( "finish_reason" ) ) {
                *out_finish_reason = choice.get_string( "finish_reason" );
            } else {
                out_finish_reason->clear();
            }
        }

        // usage 无论是否拼进正文都要解析：调用方可能只要数字自己排版
        int prompt_tokens = 0;
        int completion_tokens = 0;
        int total_tokens = 0;
        int cache_hit = -1;   // -1 表示服务端未提供该字段
        int cache_miss = -1;
        if( jo.has_member( "usage" ) ) {
            TextJsonObject usage = jo.get_object( "usage" );
            usage.allow_omitted_members();

            if( usage.has_member( "prompt_tokens" ) ) {
                prompt_tokens = usage.get_int( "prompt_tokens" );
            }
            if( usage.has_member( "completion_tokens" ) ) {
                completion_tokens = usage.get_int( "completion_tokens" );
            }
            if( usage.has_member( "total_tokens" ) ) {
                total_tokens = usage.get_int( "total_tokens" );
            }
            // DeepSeek 上下文缓存命中情况（用于核对缓存收益；字段缺失时保持 -1）
            if( usage.has_member( "prompt_cache_hit_tokens" ) ) {
                cache_hit = usage.get_int( "prompt_cache_hit_tokens" );
                cache_miss = usage.has_member( "prompt_cache_miss_tokens" ) ?
                             usage.get_int( "prompt_cache_miss_tokens" ) : 0;
            }
        }
        if( out_prompt ) {
            *out_prompt = prompt_tokens;
        }
        if( out_completion ) {
            *out_completion = completion_tokens;
        }
        if( out_cache_hit ) {
            *out_cache_hit = cache_hit;
        }
        if( out_cache_miss ) {
            *out_cache_miss = cache_miss;
        }

        if( include_token_usage && jo.has_member( "usage" ) ) {
            content += "\n\nToken消耗情况:\n";
            content += "输入消耗：" + std::to_string( prompt_tokens ) + "\n";
            content += "输出消耗：" + std::to_string( completion_tokens ) + "\n";
            content += "总消耗  ：" + std::to_string( total_tokens );
            if( cache_hit >= 0 ) {
                content += "\n缓存命中：" + std::to_string( cache_hit ) +
                           " / 未命中：" + std::to_string( cache_miss );
            }
        }

        return content;
    } catch( ... ) {
        // 返回空串，而不是原始响应体。三处调用点都有空串分支（提示错误、不写入历史、
        // 保留原台词）；返回原始 JSON 会被当成台词写进 ai_chat_history，一次异常会污染
        // 之后所有轮次的历史回灌。
        return "";
    }
}

RequestId start_pollinations_image_request( const std::string &prompt )
{
    std::string api_key = get_option<std::string>( "密钥" );
    std::string model = get_option<std::string>( "生图模型名称" );

    Headers headers;
    headers["Content-Type"] = "application/json";
    headers["Accept"] = "application/json";
    if( !api_key.empty() ) {
        headers["Authorization"] = "Bearer " + api_key;
    }

    std::string json_body = "{\"prompt\":\"" + json_escape( prompt ) + "\",\"model\":\"" + json_escape( model.empty() ? "flux" : model ) + "\",\"size\":\"381x522\",\"n\":1,\"response_format\":\"b64_json\"}";

    std::string base_url = get_option<std::string>( "API地址" );
    if( !base_url.empty() && base_url.back() == '/' ) {
        base_url.pop_back();
    }
    std::string url = base_url + "/v1/images/generations";

    return start_post( url, json_body, headers );
}

RequestId start_pollinations_image_edit_request( const std::string &prompt, const std::string &image_path )
{
    std::string api_key = get_option<std::string>( "密钥" );
    std::string model = get_option<std::string>( "生图模型名称" );

    // 读取本地图片文件数据
    std::ifstream image_file( image_path, std::ios::binary | std::ios::ate );
    if( !image_file.is_open() ) {
        add_msg(m_bad, string_format("无法打开参考图片：%s", image_path.c_str()));
        return 0;
    }

    std::streamsize file_size = image_file.tellg();
    image_file.seekg( 0, std::ios::beg );

    std::vector<char> buffer( file_size );
    image_file.read( buffer.data(), file_size );
    image_file.close();

    // 将图片数据转换为 base64（用于 data URI 格式）
    std::string base64_image;
    base64_image.resize( ( file_size + 2 ) / 3 * 4 );

    static const std::string base64_chars =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
        "abcdefghijklmnopqrstuvwxyz"
        "0123456789+/";

    int bi = 0;
    int out_i = 0;
    unsigned char char_array_3[3];
    unsigned char char_array_4[4];

    for( std::streamsize k = 0; k < file_size; ) {
        int char_array_3_len = 0;
        while( bi < 3 && k < file_size ) {
            char_array_3[bi++] = buffer[k++];
            char_array_3_len++;
        }

        char_array_4[0] = ( char_array_3[0] & 0xFC ) >> 2;
        char_array_4[1] = ( ( char_array_3[0] & 0x03 ) << 4 ) + ( ( char_array_3[1] & 0xF0 ) >> 4 );
        char_array_4[2] = ( ( char_array_3[1] & 0x0F ) << 2 ) + ( ( char_array_3[2] & 0xC0 ) >> 6 );
        char_array_4[3] = char_array_3[2] & 0x3F;

        for( int m = 0; m < char_array_3_len + 1; m++ ) {
            if( out_i < static_cast<int>( base64_image.size() ) ) {
                base64_image[out_i++] = base64_chars[char_array_4[m]];
            }
        }

        if( bi < 3 ) {
            char_array_4[bi] = 64; // '='
            while( bi < 3 ) {
                if( out_i < static_cast<int>( base64_image.size() ) ) {
                    base64_image[out_i++] = '=';
                }
                bi++;
            }
        }

        bi = 0;
    }

    // 构建 multipart/form-data body
    std::string boundary = "----CDDABreezeFormBoundary" + std::to_string( std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch() ).count() );

    std::string body;

    // prompt 字段
    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"prompt\"\r\n\r\n";
    body += prompt + "\r\n";

    // model 字段
    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"model\"\r\n\r\n";
    body += ( model.empty() ? "flux" : model ) + "\r\n";

    // size 字段
    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"size\"\r\n\r\n";
    body += "381x522\r\n";

    // n 字段
    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"n\"\r\n\r\n";
    body += "1\r\n";

    // response_format 字段
    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"response_format\"\r\n\r\n";
    body += "b64_json\r\n";

    // image 字段 - 使用 data URI 格式
    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"image\"\r\n\r\n";
    body += "data:image/png;base64," + base64_image + "\r\n";

    body += "--" + boundary + "--\r\n";

    Headers headers;
    headers["Content-Type"] = "multipart/form-data; boundary=" + boundary;
    headers["Accept"] = "application/json";
    if( !api_key.empty() ) {
        headers["Authorization"] = "Bearer " + api_key;
    }

    std::string base_url = get_option<std::string>( "API地址" );
    if( !base_url.empty() && base_url.back() == '/' ) {
        base_url.pop_back();
    }
    std::string url = base_url + "/v1/images/edits";

    return start_post( url, body, headers );
}

static std::string standard_base64_decode( const std::string &encoded_string )
{
    static const std::string base64_chars =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
        "abcdefghijklmnopqrstuvwxyz"
        "0123456789+/";

    auto is_base64 = []( unsigned char c ) {
        return ( isalnum( c ) || ( c == '+' ) || ( c == '/' ) );
    };

    int in_len = encoded_string.size();
    int i = 0;
    int j = 0;
    int in_ = 0;
    unsigned char char_array_4[4], char_array_3[3];
    std::string ret;

    while( in_len-- && ( encoded_string[in_] != '=' ) && is_base64( encoded_string[in_] ) ) {
        char_array_4[i++] = encoded_string[in_];
        in_++;
        if( i == 4 ) {
            for( i = 0; i < 4; i++ ) {
                char_array_4[i] = base64_chars.find( char_array_4[i] );
            }

            char_array_3[0] = ( char_array_4[0] << 2 ) + ( ( char_array_4[1] & 0x30 ) >> 4 );
            char_array_3[1] = ( ( char_array_4[1] & 0xF ) << 4 ) + ( ( char_array_4[2] & 0x3C ) >> 2 );
            char_array_3[2] = ( ( char_array_4[2] & 0x3 ) << 6 ) + char_array_4[3];

            for( i = 0; ( i < 3 ); i++ ) {
                ret += char_array_3[i];
            }
            i = 0;
        }
    }

    if( i ) {
        for( j = i; j < 4; j++ ) {
            char_array_4[j] = 0;
        }

        for( j = 0; j < 4; j++ ) {
            char_array_4[j] = base64_chars.find( char_array_4[j] );
        }

        char_array_3[0] = ( char_array_4[0] << 2 ) + ( ( char_array_4[1] & 0x30 ) >> 4 );
        char_array_3[1] = ( ( char_array_4[1] & 0xF ) << 4 ) + ( ( char_array_4[2] & 0x3C ) >> 2 );
        char_array_3[2] = ( ( char_array_4[2] & 0x3 ) << 6 ) + char_array_4[3];

        for( j = 0; ( j < i - 1 ); j++ ) {
            ret += char_array_3[j];
        }
    }

    return ret;
}

bool parse_pollinations_image_response( const std::string &json_response, const std::string &save_path )
{
    try {

        std::istringstream ss( json_response );
        TextJsonIn jsin( ss );
        TextJsonObject jo = jsin.get_object();
        jo.allow_omitted_members();

        if( !jo.has_member( "data" ) ) {
            return false;
        }

        TextJsonArray data = jo.get_array( "data" );
        if( data.empty() ) {
            return false;
        }

        TextJsonObject image_data = data.get_object( 0 );
        image_data.allow_omitted_members();
        if( image_data.has_member( "b64_json" ) ) {
            std::string b64_data = image_data.get_string( "b64_json" );
            std::string decoded_data = standard_base64_decode( b64_data );

            std::ofstream out_file( save_path, std::ios::binary );
            if( out_file.is_open() ) {
                out_file.write( decoded_data.c_str(), decoded_data.size() );
                out_file.close();
                
                // 验证文件是否成功写入
                std::ifstream check_file( save_path, std::ios::binary | std::ios::ate );
                if( check_file.is_open() ) {
                    std::streamsize file_size = check_file.tellg();
                    check_file.close();
                }
                return true;
            }
        }

        return false;
    } catch( const std::exception &e ) {
        return false;
    } catch( ... ) {
        return false;
    }
}

} // namespace network

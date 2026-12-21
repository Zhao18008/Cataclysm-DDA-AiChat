#include "network.h"
#include "options.h"
#include "filesystem.h"
#include "json.h"
#include "catacharset.h"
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

RequestId start_post( const std::string &url, const std::string &data )
{
    return start_post( url, data, Headers{} );
}

RequestId start_post( const std::string &url, const std::string &data, const Headers &headers )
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

    curl_easy_setopt( handle, CURLOPT_URL, url.c_str() );
    curl_easy_setopt( handle, CURLOPT_POSTFIELDS, req->post_data.c_str() );
    curl_easy_setopt( handle, CURLOPT_POSTFIELDSIZE, req->post_data.size() );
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
            if( elapsed_ms >= 120000 ) {
                if( g_active_count > 0 ) {
                    --g_active_count;
                }
                req->status = RequestStatus::Failed;
                req->elapsed_ms = elapsed_ms;
                req->error_message = "Request timed out after 120 seconds";
                req->response_body = "Error: Request timed out after 120 seconds";
                if( req->handle ) {
                    curl_multi_remove_handle( g_multi_handle, req->handle );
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
        result.response_body = req->response_body;
        result.error_message = req->error_message;
        result.elapsed_ms = req->elapsed_ms;
    } else {
        result.status = RequestStatus::Failed;
        result.error_message = "Request not found";
    }
    return result;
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
    headers["Accept"] = "application/json";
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
        "\",\"stream\":false,\"temperature\":"+temperature_str;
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
    if( cfg.disable_thinking ) {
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

    return start_post( url, json_body, headers );
}

std::string parse_pollinations_response( const std::string &json_response, bool include_token_usage,
        int *out_prompt, int *out_completion, int *out_cache_hit, int *out_cache_miss,
        std::string *out_finish_reason )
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

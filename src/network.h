#pragma once
#ifndef CATA_SRC_NETWORK_H
#define CATA_SRC_NETWORK_H

#include <string>
#include <functional>
#include <vector>
#include <map>
#include <utility>

namespace network
{

enum class RequestStatus
{
    Pending,
    InProgress,
    Completed,
    Failed
};

struct RequestResult
{
    RequestStatus status;
    int http_code;
    std::string response_body;
    std::string error_message;
    // 从发起请求到完成/失败/超时的耗时（毫秒，steady_clock 计时）
    long long elapsed_ms = 0;
    // 流式（SSE）结果：非流式请求保持 is_stream=false，其余字段为默认值
    bool is_stream = false;
    std::string content;          // 已剥离思考标签的可见正文
    std::string expression_name;  // 回复开头的 [[表情:名]] 标签（已剥离，不含正文）
    std::string tail_expression_name;  // 回复末尾的 [[表情:名]] 标签（收尾落点情绪，已剥离）
    bool has_usage = false;
    int prompt_tokens = 0;
    int completion_tokens = 0;
    int total_tokens = 0;
    int cache_hit_tokens = -1;
    int cache_miss_tokens = -1;
    std::string finish_reason;
    bool saw_done = false;
    int chunks = 0;
    int reasoning_chars = 0;
    long long ttft_ms = -1;
    long long first_content_ms = -1;
    bool idle_timed_out = false;
};

// 流式请求的轻量进度快照（等待循环轮询用，不拷贝原始 response_body）
struct StreamProgress
{
    bool is_stream = false;
    std::string content;          // 已剥离思考标签的当前可见正文
    std::string expression_name;  // 回复开头已解析出的表情标签（未命中时为空）
    std::string tail_expression_name;  // 回复末尾已解析出的收尾表情标签（未命中时为空）
    size_t content_bytes = 0;
    int content_chars = 0;        // UTF-8 字符数
    size_t reasoning_bytes = 0;
    int reasoning_chars = 0;      // UTF-8 字符数
    int chunks = 0;
    long long elapsed_ms = 0;
    long long ttft_ms = -1;
    long long first_content_ms = -1;
    bool saw_done = false;
    std::string finish_reason;
};

using RequestId = size_t;
using Headers = std::map<std::string, std::string>;

bool init();
void cleanup();

RequestId start_get( const std::string &url );
RequestId start_get( const std::string &url, const Headers &headers );
RequestId start_post( const std::string &url, const std::string &data );
RequestId start_post( const std::string &url, const std::string &data, const Headers &headers );

void process();

// 主循环后台驱动：无活跃请求时零开销返回；有活跃请求时按 50ms 节流调用 process()。
// 供 do_turn() 与主地图输入等待处周期调用，让非阻塞请求在玩家不操作时也能继续推进。
void pump_background();
// O(1) 判断当前是否还有进行中/待处理的请求（主循环快路径用）
bool has_active_requests();

RequestStatus get_status( RequestId id );
RequestResult get_result( RequestId id );
// 流式请求轻量进度（状态 + 可见正文/思考字数/耗时），非流式请求返回 is_stream=false
bool get_stream_progress( RequestId id, StreamProgress &out );
void cancel_request( RequestId id );
// 仅释放指定 id 的请求记录：进行中的先安全取消并从 curl_multi 移除，
// 只从 g_requests 删除该 id，绝不影响其他请求。新代码统一用它，避免并发下误清。
void release_request( RequestId id );
// 已弃用：会清掉所有已完成/失败的请求（并发时互相误清），保留仅为兼容；请改用 release_request( id )
void clear_completed();

std::vector<RequestId> get_all_requests();

// 发送 pollinations API 请求
RequestId start_pollinations_request( const std::string &system_prompt,const std::string& user_prompt);
// 单次请求的配置覆盖：字段留空则沿用对应选项（API地址 / 密钥 / 文本模型名称 / 温度）
struct RequestConfig {
    std::string base_url;        // 空 = 用「API地址」
    std::string api_key;         // 空 = 用「密钥」
    std::string model;           // 空 = 用「文本模型名称」
    float temperature = -1.0f;   // 负 = 用「温度」
    // 思考强度：-1 = 用「思考强度」选项；0 不设置（不发字段），1/2/3 = 低/中/高。
    // no_fallback（记忆压缩等独立配置）时 -1 按 0 处理，避免压缩请求带上思考参数
    int reasoning_effort = -1;
    // true：空字段就是空，一律不读通用选项。记忆压缩用完全独立的配置，永远置 true
    bool no_fallback = false;
    // true：请求体追加 "thinking":{"type":"disabled"}。
    // DeepSeek deepseek-flash 等默认开启思考的模型用（官方文档：思考模式默认打开，
    // 仅不发 reasoning_effort 并不会关闭思考）。
    bool disable_thinking = false;
    // true：请求体追加 "thinking":{"type":"enabled"}（与 disable_thinking 互斥，disable 优先）。
    // 供压缩/过程总结的「开启」档显式要求思考；默认 false，请求体与旧版一致。
    bool enable_thinking = false;
    // -1 不发送；0 发 "enable_thinking":false；1 发 "enable_thinking":true。
    // 与 thinking.type 互斥（本字段优先），避免严格网关同时收到两种思考参数报 400。
    int enable_thinking_param = -1;
    // ===== 流式与超时配置（默认值保持非流式原有行为）=====
    // true：请求体写 "stream":true，Accept 改为 text/event-stream，走 SSE 解析路径
    bool stream = false;
    // true（仅 stream=true 生效）：追加 "stream_options":{"include_usage":true}
    bool stream_include_usage = false;
    // 仅 > 0 时写入请求体；-1 表示不发送 max_tokens（避免思考模型饿死正文）
    int max_tokens = -1;
    // 总耗时超时（毫秒）；<= 0 时沿用 120000
    int timeout_ms = 120000;
    // 仅流式生效：无新字节空闲超时（毫秒）；<= 0 时沿用 60000
    int idle_timeout_ms = 60000;
};

// 带多轮历史的版本：history 每项为 (role, content)，role 取 "user"/"assistant"
RequestId start_pollinations_request( const std::string &system_prompt,
                                      const std::vector<std::pair<std::string, std::string>> &history,
                                      const std::string &user_prompt,
                                      const RequestConfig &cfg = {} );

// 纯文本辅助：剥离 text 开头的 [[表情:标签]] / [[表情：标签]]（兼容中英文冒号）。
// 命中时把标签写入 out_label（trim 首尾空白/引号），并从 text 移除标签及紧随的单个换行/前导空白；
// 不匹配时 text 原样保留、out_label 清空。思考正文/历史/日志均不应含该标签。
std::string strip_leading_expression_tag( std::string &text, std::string &out_label );

// 纯文本辅助：剥离 text 末尾的 [[表情:标签]] / [[表情：标签]]（兼容中英文冒号）。
// 命中时把标签写入 out_label（trim 首尾空白/引号），并从 text 移除标签及其前导换行/空白；
// 不匹配时 text 原样保留、out_label 清空。用于收尾落点情绪标签。
std::string strip_trailing_expression_tag( std::string &text, std::string &out_label );

// 解析 pollinations API 响应，提取 content，可选追加token消耗信息
// out_* 非空时回填本次请求的用量（供调用方自行排版；usage 缺失时置 0）
// out_finish_reason 非空时回填 choices[0].finish_reason（"stop"/"length"/...；缺失为空串）
// out_reasoning_chars 非空时回填 choices[0].message.reasoning_content / reasoning 的 UTF-8 字符数；
// 只计字数，思考正文绝不拼进返回的正文、历史或日志。
std::string parse_pollinations_response( const std::string &json_response, bool include_token_usage = false,
        int *out_prompt = nullptr, int *out_completion = nullptr,
        int *out_cache_hit = nullptr, int *out_cache_miss = nullptr,
        std::string *out_finish_reason = nullptr,
        int *out_reasoning_chars = nullptr );

// 发送 pollinations AI 生图 API 请求
RequestId start_pollinations_image_request( const std::string &prompt );

// 解析 pollinations AI 生图 API 响应，保存图片到指定路径
bool parse_pollinations_image_response( const std::string &json_response, const std::string &save_path );

// 发送 pollinations AI 改图 API 请求（基于已有图片进行修改）
RequestId start_pollinations_image_edit_request( const std::string &prompt, const std::string &image_path );

} // namespace network

#endif // CATA_SRC_NETWORK_H

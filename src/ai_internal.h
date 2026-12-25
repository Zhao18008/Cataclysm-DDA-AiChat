#pragma once
#ifndef CATA_SRC_AI_INTERNAL_H
#define CATA_SRC_AI_INTERNAL_H

#include <cstdint>
#include <filesystem>
#include <functional>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ai_context.h"
#include "ai_util.h"
#include "network.h"

class npc;
struct npc_opinion;
class dialogue_window;
struct dialogue;

// ===== AI 子系统内部共享声明（ai_*.cpp 之间使用，官方文件不 include）=====

// ---- 提示词模板 ----
extern const std::string basic_prompt;
extern const std::string basic_prompt_for_image;
extern const std::string free_chat_prompt;
extern const std::vector<std::string> APPEARANCE_TYPES;
std::string fill_prompt( const std::string &original_prompt, npc &n, bool for_image = false );
std::string build_prompt( npc &n, bool for_image = false );

// ---- 对话用量统计（ai_chat.cpp 定义，ai_memory.cpp 后台压缩写入）----
struct ai_token_tally {
    long long tokens = 0;
    int requests = 0;
    long long compress_tokens = 0;
    int compress_requests = 0;
    // 只累计输入（prompt）：占窗口的是输入，口径与 [单次上下文] 行一致。
    // 与 tokens 分开存，避免把输出算进上下文占用。
    long long context_tokens = 0;
    long long compress_context_tokens = 0;
    // 主动发言独立一栏：不混入对话次数/压缩次数，便于分别观察
    long long proactive_tokens = 0;
    long long proactive_context_tokens = 0;
    int proactive_requests = 0;
};
extern std::map<int, ai_token_tally> g_ai_token_tally;
std::string ai_usage_lines( npc &who, int prompt, int completion, int cache_hit, int cache_miss,
                            bool colored = false, bool has_usage = true );
void ai_usage_accumulate( npc &who, int prompt, int completion, bool is_compress = false );

// ---- 上下文窗口 ----
std::pair<size_t, size_t> ai_history_window();

// ---- 文本请求等待 ----
enum class ai_wait_status {
    completed,
    failed,
    cancelled,
};
ai_wait_status ai_wait_request_with_esc( network::RequestId id,
        dialogue_window *d_win = nullptr, const std::string &label = "" );

// ---- 后台压缩任务 ----
enum class ai_bg_wait_result {
    none,
    done,
    cancelled,
};
bool ai_bg_has_task_for_npc( npc &who );
ai_bg_wait_result ai_wait_bg_task_for_npc( npc &who, dialogue_window *d_win );
void ai_poll_background_tasks();
void ai_clear_background_tasks();

// ---- 记忆 / 摘要文件 ----
struct ai_memory_meta {
    bool has_header = false;
    std::size_t cursor = 0;
};
ai_memory_meta ai_memory_meta_load( npc &who );

struct ai_summary_block {
    std::string slots;
    bool has_sections = false;
};
// 文件 mtime + size 联合快照：读-改-写窗口内检测玩家外部手改
struct ai_file_stamp_snapshot {
    bool mtime_valid = false;
    std::filesystem::file_time_type mtime{};
    std::uintmax_t size = 0;
};
bool ai_file_stamp_capture( const std::filesystem::path &path, ai_file_stamp_snapshot &out );
bool ai_file_stamp_matches( const std::filesystem::path &path,
                            const ai_file_stamp_snapshot &snap );
void ai_file_stamp( const std::filesystem::path &path );
bool ai_file_touched( const std::filesystem::path &path );
bool ai_atomic_write( const std::filesystem::path &path,
                      const std::function<void( std::ofstream & )> &write_body );
bool ai_memory_save( npc &who, const std::vector<std::pair<std::string, std::string>> &hist );
std::optional<std::vector<std::pair<std::string, std::string>>> ai_memory_load( npc &who );
ai_summary_block ai_summary_block_of( const npc &who );
std::optional<ai_summary_block> ai_summary_load( npc &who );
bool ai_summary_save( npc &who, const ai_summary_block &blk );
std::string ai_trim( const std::string &s );
// 从字符串里取第一个整数（跳过冒号/空白），兼容半角与全角逗号千分位、防 int 溢出。
// 无数字返回 -1；若需区分「无数字」与真实的 -1，可传 found 接收是否命中。
int ai_parse_first_int( const std::string &s, bool *found = nullptr );
std::string ai_section( const std::string &text, const std::string &tag,
                        const std::string &next_tag );
bool ai_slots_has_content( const std::string &slots );
void ai_log_finish_reason( const std::string &tag, const std::string &finish_reason );
std::string ai_compress_if_needed( npc &who, bool manual, dialogue_window *d_win = nullptr );

// ---- 过程总结（ai_journal.cpp）----
struct ai_journal_run_result {
    ai_journal_sample sample;
    bool skipped_unconfigured = false; // 未配置地址/模型
    bool no_events = false;            // 区间内无消息，或清洗后全部为噪声
    bool too_few = false;              // 有效事件不足阈值（仅自动触发）
    bool ok = false;                   // 已成功调用模型并写入 _journal.txt
    bool failed = false;               // 请求/解析/写盘失败（游标未推进）
    bool cancelled = false;            // 用户按 ESC 取消（游标未推进）
    std::string error;
    std::string summary;
    std::string header;
    std::string model;
    int http_code = 0;
    long long elapsed_ms = 0;
    int prompt_tokens = 0;
    int completion_tokens = 0;
    std::string ui_text;
    std::string skipped_covered_note; // 固定区间部分重叠时已跳过的已覆盖区间提示
};
ai_journal_run_result ai_journal_summarize( npc &who, int min_turn, int max_turn,
        bool manual, int min_lines, dialogue_window *d_win = nullptr,
        bool replace_overlapping = false );
bool ai_journal_auto_check( npc &who, dialogue_window *d_win = nullptr );
bool ai_journal_is_auto_checked();
void ai_journal_mark_auto_checked( bool v = true );
void ai_journal_reset_auto_checked();
void ai_journal_log( const std::string &line );

// ---- 派生好感（ai_emotion.cpp，纯逻辑）----
int ai_calc_affection( const npc_opinion &op );
std::string ai_affection_label( int score );

// ---- 自由聊天（ai_chat.cpp）----
void do_free_chat( dialogue &d, dialogue_window &d_win );

#endif // CATA_SRC_AI_INTERNAL_H

#pragma once
#ifndef CATA_SRC_AI_UTIL_H
#define CATA_SRC_AI_UTIL_H

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

class npc;

namespace network
{
struct RequestConfig;
}

// ===== AI 子系统共享辅助（原 npctalk.h 中的 AI 导出声明，现由 ai_*.cpp 提供）=====

// 当前存档标识（世界路径 + 角色存档名）与校验
std::string ai_current_save_identity();
bool ai_save_identity_matches( const std::string &id );
// 思考模式四档映射到 RequestConfig（0 关闭 / 1 不发送 / 2 开启 / 3 关闭(enable_thinking)）
// effort: 0 不发送 / 1 低 / 2 中 / 3 高；仅 mode=1/2 时生效
void ai_apply_thinking_mode( network::RequestConfig &cfg, int mode, int effort = 0 );
// AI 调试日志路径（进程内复用同一文件）
const std::string &ai_chat_log_path();
// 记忆/摘要读写异常日志（写进 AI 调试日志，不弹窗）
void ai_memory_log( const std::string &msg );
// 记忆文件路径（ai_memory/<NPC名>.txt）
std::filesystem::path ai_memory_file( npc &who );
// 记忆文件路径（u8string 快照用）
std::string ai_memory_file_u8( npc &who );
// 剥离 <think>...</think> 残片
std::string ai_strip_think_tags( const std::string &raw );
// UTF-8 字符数（按首字节计数）
int ai_utf8_char_count( const std::string &s );
// 请求耗时排版
std::string ai_elapsed_text( long long elapsed_ms );
// 默认润色模板原文（用于区分是否玩家自定义人设）
const std::string &ai_default_polish_prompt();
// 主动发言独立 Token 统计累加（key = NPC ID）
void ai_proactive_accumulate( int npc_id, int prompt, int completion );
// 复用摘要文件路径与解析，取 unresolved: 段下的 topic= 条目（纯值）
std::vector<std::string> ai_proactive_unresolved_topics( npc &who );

#endif // CATA_SRC_AI_UTIL_H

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
// 是否为默认润色模板：空串、当前 basic_prompt、或旧存档里持久化的旧版 basic_prompt 都算默认
// （旧版模板：玩家打开过「编辑AI提示词【文本】」但没改字，编辑器会把当时的 basic_prompt 写进 ai_prompt 并随存档持久化）
bool ai_is_default_polish_template( const std::string &text );
// 是否有玩家自定义人设（自由对话专用提示词非空，或 AI 人设非空且不是默认润色模板）
bool ai_npc_has_custom_persona( const npc &who );
// 从一行「信任：3（较信任）；」式描述里提取括号内档位词（优先全角括号，其次半角），找不到返回空串
std::string ai_extract_paren_label( const std::string &line );
// 主动发言独立 Token 统计累加（key = NPC ID）
void ai_proactive_accumulate( int npc_id, int prompt, int completion );
// 复用摘要文件路径与解析，取 unresolved: 段下的 topic= 条目（纯值）
std::vector<std::string> ai_proactive_unresolved_topics( npc &who );

#endif // CATA_SRC_AI_UTIL_H

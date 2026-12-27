#pragma once
#ifndef CATA_SRC_AI_EMOTION_H
#define CATA_SRC_AI_EMOTION_H

#include <deque>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "ai_internal.h"
#include "character_id.h"
#include "color.h"
#include "network.h"
#include "npc_opinion.h"

class npc;
class dialogue_window;
struct npc_personality;

// ===== 对话驱动 NPC 好感与情绪变化（阶段 1：纯逻辑 + 外置 _emotion.txt 持久化）=====
// 本文件所有核心函数均不依赖 g / calendar::turn / UI，便于 Catch2 纯逻辑测试。

// 派生好感分与档位（与对话侧栏、prompt 注入完全一致）
int ai_calc_affection( const npc_opinion &op );
std::string ai_affection_label( int score );

enum class ai_emotion_mood {
    calm,
    happy,
    warm,
    shy,
    sad,
    annoyed,
    angry,
    afraid,
    grateful
};

enum class ai_emotion_mood_tier {
    none,
    slight,
    medium,
    strong
};

enum class ai_emotion_opinion_tier {
    down_clear,
    down_slight,
    none,
    up_slight,
    up_clear
};

const char *ai_emotion_mood_name( ai_emotion_mood m );
const char *ai_emotion_mood_cn( ai_emotion_mood m );
// 非法值返回 std::nullopt
std::optional<ai_emotion_mood> ai_emotion_mood_from_string( const std::string &s );
const char *ai_emotion_mood_tier_name( ai_emotion_mood_tier t );
const char *ai_emotion_mood_tier_cn( ai_emotion_mood_tier t );
std::optional<ai_emotion_mood_tier> ai_emotion_mood_tier_from_string( const std::string &s );
const char *ai_emotion_opinion_tier_name( ai_emotion_opinion_tier t );
std::optional<ai_emotion_opinion_tier> ai_emotion_opinion_tier_from_string( const std::string &s );

struct ai_emotion_judge_result {
    ai_emotion_mood mood = ai_emotion_mood::calm;
    ai_emotion_mood_tier mood_tier = ai_emotion_mood_tier::none;
    ai_emotion_opinion_tier trust_tier = ai_emotion_opinion_tier::none;
    ai_emotion_opinion_tier value_tier = ai_emotion_opinion_tier::none;
    ai_emotion_opinion_tier fear_tier = ai_emotion_opinion_tier::none;
    ai_emotion_opinion_tier anger_tier = ai_emotion_opinion_tier::none;
    bool severe_offense = false;
    bool sincere_apology = false;
    bool sincere_care = false; // 真诚关心/尊重边界/守信付出/悔改修复（非单纯嘴甜夸奖）
    std::string reason;
};

struct ai_emotion_event {
    int turn = 0;
    std::string header;
    std::string summary;
};

struct ai_emotion_state {
    ai_emotion_mood mood = ai_emotion_mood::calm;
    int mood_intensity = 0;      // 0..100
    std::string mood_reason;
    int morale_offset = 0;       // 对话情绪投影到原版士气(morale)的目标偏移，范围 [-44,44]
    int mood_turn = 0;
    int last_decay_turn = 0;     // 独立整小时衰减游标，只前进不后退
    int last_eval_turn = 0;
    int offense_streak = 0;      // 0..10
    int praise_chain = 0;        // 非走心同签名夸奖连击（0..10，每小时 -1）
    int last_praise_sig = -1;    // 上一轮非走心正向夸奖签名（-1 表示无）
    int last_offense_turn = 0;   // 最近一次冒犯性攻击（severe 或 anger up）回合
    int last_warn_turn = 0;
    int daily_window_day = 0;
    int daily_delta_trust = 0;
    int daily_delta_value = 0;
    int daily_delta_fear = 0;
    int daily_delta_anger = 0;
    // 累积槽限幅 [-300, 300]；满 ±100 结算原生 ±1 并保留余数（被安全帽/日上限拦截时回补余量）
    double trust_acc = 0.0;
    double value_acc = 0.0;
    double fear_acc = 0.0;
    double anger_acc = 0.0;
    std::vector<ai_emotion_event> recent_events; // 滚动上限 20
};

struct ai_emotion_apply_result {
    npc_opinion delta;
    bool has_change = false;
    bool hit_safe_cap = false;
    bool near_hostile_warning = false;
    // 0 无预警 / 1 黄色预警（触及 safe_cap）/ 2 红色最后通牒（hostile_lvl - 1 及以上）
    int warning_level = 0;
    bool should_make_angry = false;
    bool scale_frozen = false;
    int hostile_lvl = 0;
    int safe_cap = 0;
    std::string event_line;
};

enum class ai_emotion_load_status {
    missing,
    ok,
    io_error
};

struct ai_emotion_load_result {
    ai_emotion_load_status status = ai_emotion_load_status::missing;
    ai_emotion_state state;
    std::string error;
    // status == ok 时填充，供 save 做读写窗口校验
    ai_file_stamp_snapshot stamp;
    std::string raw_text;
};

// 严格解析 LLM 判定 JSON：先剥 <think> 与 markdown 围栏，直接解析失败再兜底截取首个 '{' 到末个 '}'；
// finish_reason == "length" 直接拒绝；枚举非法或字段缺失返回 false，reason 清洗控制字符并截断 <= 40 字。
bool ai_emotion_parse_judge_json( const std::string &raw, const std::string &finish_reason,
                                  ai_emotion_judge_result &out, std::string &err );

// 时间衰减（纯逻辑）：按 last_decay_turn 整小时推进；turns_per_hour <= 0 或 now_turn <= last_decay_turn 直接返回
void ai_emotion_decay( ai_emotion_state &state, int now_turn, int turns_per_hour );
// 只读副本预览衰减后的状态，不修改传入对象也不落盘；若来自未来返回默认 calm 状态
ai_emotion_state ai_emotion_preview_state( const ai_emotion_state &state, int now_turn, int turns_per_hour );

// 情绪 -> 士气目标偏移插值（纯函数）：intensity 先 clamp [0,100]；calm 或 intensity<=0 恒返回 0.0
double ai_emotion_target_morale_offset( ai_emotion_mood m, int intensity );

// 判定结果 -> 情绪状态与原生 npc_opinion delta（纯逻辑，不修改 cur_op）
// ext_morale 为不含本项目投影点的外部士气等级，仅用于轻度调制新刺激基准强度
ai_emotion_apply_result ai_emotion_apply_judge( ai_emotion_state &state, const npc_opinion &cur_op,
        const npc_personality &pers, const ai_emotion_judge_result &judge,
        int now_turn, int now_day, int turns_per_hour, double scale, int ext_morale = 0 );

// 过期轮次只结四维：用 state 的临时副本跑完整 apply_judge 取 delta，只对真实 state 的
// 日窗口 daily_delta_* 累加（跨天先清零），返回应加到 op_of_u 的 delta；不改 state 其它字段
npc_opinion ai_emotion_apply_stale_ledger( ai_emotion_state &state, const npc_opinion &cur_op,
        const npc_personality &pers, const ai_emotion_judge_result &judge,
        int now_turn, int now_day, int turns_per_hour, double scale, int ext_morale = 0 );

// 反向注入动态 prompt 段：严禁输出任何原生整数、op_of_u 数值或 ±20 阈值；proactive=true 输出精简无标题格式
std::string ai_emotion_format_prompt_section( const ai_emotion_state &state,
        const npc_opinion &cur_op, const npc_personality &pers, int now_turn, bool proactive );

// 回档检测：状态里任何回合字段晚于 now_turn
bool ai_emotion_is_from_future( const ai_emotion_state &state, int now_turn );
// 截断未来标记：把超过 now_turn 的时间字段与事件收敛到 now_turn，返回是否做了修改
bool ai_emotion_clamp_future( ai_emotion_state &state, int now_turn );
// 重置情绪与累积槽（不动原生 op_of_u）；时间基线字段以传入的当前回合/天数初始化，避免下轮误判跨天
ai_emotion_state ai_emotion_reset_state( int now_turn = 0, int now_day = 0 );

// 外置 _emotion.txt 纯文本序列化/解析
ai_emotion_state ai_emotion_parse_text( const std::string &text );
std::string ai_emotion_serialize_text( const ai_emotion_state &state,
                                       const std::string &npc_name, int npc_id );

ai_emotion_load_result ai_emotion_load_via_path( const std::filesystem::path &path );
// 显式窗口校验：非 force 时核对 load 时的存在性、mtime/size stamp 与完整文本 raw；旧式调用走即时 load 兜底
bool ai_emotion_save_via_path( const std::filesystem::path &path,
                               const ai_emotion_state &state,
                               const std::string &npc_name, int npc_id,
                               const ai_file_stamp_snapshot *expected_stamp = nullptr,
                               const std::string *expected_raw = nullptr,
                               bool file_existed_at_load = false, bool force = false,
                               bool window_explicit = false );
std::filesystem::path ai_emotion_path( npc &who );

// ---- 阶段 2：独立配置、异步情绪裁判队列与主线程安全结算 ----

// 队列容量上限（纯逻辑常量，测试也引用）
constexpr size_t AI_EMOTION_QUEUE_PER_NPC_MAX = 4;
constexpr size_t AI_EMOTION_QUEUE_GLOBAL_MAX = 8;

// 读取情绪评估独立配置：允许回退通用模型时留空项交给 network 回落到通用选项（仍校验最终 URL/模型非空）；
// 不允许回退时置 no_fallback = true 并严格要求独立 URL 与模型非空。cfg.stream 固定 false。
bool ai_emotion_config( network::RequestConfig &cfg, std::string &missing );

// 构造严格的中文裁判 system / user prompt（纯逻辑，不触碰 g/UI）。
// context_summary 由调用方准备，只含定性关系档位、当前情绪词/程度与简短人设，不含原生整数或阈值。
void ai_emotion_build_judge_prompts( const std::string &npc_name,
                                     const std::string &context_summary,
                                     const std::string &player_msg,
                                     const std::string &npc_reply,
                                     const std::vector<std::pair<std::string, std::string>> &recent_turns,
                                     std::string &out_system, std::string &out_user );

struct ai_emotion_job {
    character_id npc_id;
    std::string npc_name;
    // 入队时 NPC 的性别（玩家可见旁白按此选「他/她」）
    bool npc_is_male = false;
    int turn = 0;
    int day = 0;
    // 本进程内单调递增的回复序号（只存内存，不落盘）
    int reply_seq = 0;
    // 本轮模型回复最终有效 [[表情:]] 标签对应的槽号与标签（只存内存，不进裁判 prompt）
    int tag_slot = -1;
    std::string tag_label;
    std::string player_msg;
    std::string npc_reply;
    std::string context_summary;
    std::vector<std::pair<std::string, std::string>> recent_turns;
};

// 纯队列裁剪：把未发队列裁到 <= max_size，丢弃最旧的未发任务（绝不触碰已发出的在飞请求）
std::vector<ai_emotion_job> ai_emotion_cap_queue( std::deque<ai_emotion_job> &queue, size_t max_size );

struct ai_emotion_ui_status {
    enum state_t { idle, pending, queued, failed } state = idle;
    int active_count = 0;
    int queued_count = 0;
    std::string last_error;
    std::string last_event_line;
    int last_warning_level = 0;
};

struct ai_emotion_poll_notice {
    character_id npc_id;
    std::string npc_name;
    // 对应任务的 NPC 性别（玩家可见旁白按此选「他/她」）
    bool npc_is_male = false;
    bool has_change = false;
    bool failed = false;
    bool rollback_blocked = false;
    // 并发丢弃：job.turn 早于 last_eval_turn 的过期结果（并非读档回退），派发层静默不写正文
    bool superseded_drop = false;
    bool io_error = false;
    bool triggered_hostile = false;
    int warning_level = 0;
    std::string text;
    // 失败分支的简短原因（已剥掉 NPC 名前缀），供对话窗旁白直接拼入
    std::string fail_reason;
    // 结构化结算结果，供对话窗旁白与侧栏刷新组装使用（原生数值只进 UI，不进 prompt）
    bool settled = false;
    // 过期轮次：只入账四维 delta，不改心情/立绘/旁白
    bool stale_ledger_only = false;
    bool severe_offense = false;
    bool flip_angry = false;
    int reply_seq = 0;
    int tag_slot = -1;
    std::string tag_label;
    ai_emotion_mood mood = ai_emotion_mood::calm;
    int mood_intensity = 0;
    std::string mood_reason;
    int delta_trust = 0;
    int delta_value = 0;
    int delta_fear = 0;
    int delta_anger = 0;
    double trust_acc = 0.0;
    double value_acc = 0.0;
    double fear_acc = 0.0;
    double anger_acc = 0.0;
};

// 清洗近期对话背景条目：剥离 [[表情:...]]（兼容中英文冒号）与时间戳前缀、去控制字符并截断
std::string ai_emotion_sanitize_turn_text( const std::string &s, size_t max_chars = 300 );
std::string ai_emotion_sidebar_text( const ai_emotion_state &state, int now_turn, int turns_per_hour );
// 侧栏情绪统一配色与程度词（纯函数，不访问 ui_manager/g；后缀省略号由 UI 层追加且不改色）
nc_color ai_emotion_color_for( ai_emotion_mood m );
// 按强度取自然中文程度词（侧栏与 E 面板共用；calm 恒为「平静」，不产生数字）
std::string ai_emotion_mood_word_with_degree( ai_emotion_mood m, int intensity );
// 取衰减后状态的纯程度词（无数字无标签；calm 恒「平静」）
std::string ai_emotion_mood_word( const ai_emotion_state &decayed );

// ---- 第 1 层情绪投影进原版 morale（官方简中「心情」）----
// 把衰减后的情绪偏移投影进 NPC 原版 morale 的专用点 morale_ai_emotion（文本「情绪变化」）：
// 用 calc_morale_bonus_for_delta 按外部底色 E 求使整体等级最接近 E + eff_off 的 bonus；
// 总开关关闭 / 未来记录 / calm / eff_off == 0 时只 rem_morale( morale_ai_emotion ) 不写点。
void ai_emotion_sync_npc_morale( npc &who, const ai_emotion_state &state, int now_turn );

// 侧栏「心情:」行显示决策（纯函数，供 UI 与单测共用）：
// enabled 且 status_ok 且非未来 -> 具体情绪词（ai_emotion_mood_word_with_degree）+ ai_emotion_color_for；
// 否则回落 morale_word 档位词 + morale_word_color。pending（评估中）时词尾追加「…」不改色。
// 前缀「心情:」由绘制层固定，本函数只返回词与色。
struct ai_emotion_sidebar_mood {
    std::string word;
    nc_color color = c_light_gray;
};
ai_emotion_sidebar_mood ai_emotion_sidebar_mood_display( bool enabled, bool status_ok, bool is_future,
        ai_emotion_mood mood, int intensity, int active_count, int queued_count,
        int morale_level );
// 运行时版本：读该 NPC 的 _emotion.txt 并按开关/未来记录/pending 决定「心情:」行词与色。
// who == nullptr 时清空词（颜色保持默认灰）。
void ai_emotion_dialogue_mood_display( const npc *who, std::string &word, nc_color &color );

// 上层 UI 派发放置在 ai_emotion 以外的统一入口，避免纯逻辑层直接触碰 g->u 消息系统
namespace ai_hooks
{
// 轮询后台情绪评估并把结果派发到对话窗（d_win 非空且匹配 NPC 时写历史）或主消息栏 add_msg；
// 若当前玩家正与某 NPC 自由对话且其翻脸，close_current_dialogue 置 true 供调用栈安全退出。
void ai_emotion_pump_and_dispatch( dialogue_window *d_win, character_id active_npc_id,
                                  bool *close_current_dialogue = nullptr );
void ai_emotion_refresh_sidebar( npc &who, dialogue_window &d_win );
}

// 玩家在当前会话已见过该 NPC 的回档提示（每会话每 NPC 一次）；详情面板处理后清除
bool ai_emotion_rollback_prompt_shown( const character_id &id );
void ai_emotion_mark_rollback_prompted( const character_id &id );
void ai_emotion_clear_rollback_prompted( const character_id &id );

// 取消并释放该 NPC 在飞请求、清空其未发队列与近期上下文缓存（详情面板重置前调用）
void ai_emotion_clear_tasks_for_npc( const character_id &id );

// 每轮有效自由对话落盘后调用：按开关、倍率、敌对状态、回档状态与配置校验后入队或立即发出
void ai_emotion_enqueue( npc &who, const std::string &player_msg, const std::string &npc_reply,
                         int reply_seq = 0, int tag_slot = -1, const std::string &tag_label = "" );

// 会话内回复序号（纯内存，不落盘）：发起一轮流式回复前调用，返回本 NPC 本进程内新分配的序号
int ai_emotion_begin_reply_turn( character_id npc_id );
// 该序号是否已过期（内存里已有更新的回复轮次开始）
bool ai_emotion_has_newer_reply_turn( character_id npc_id, int seq );

// 主线程周期泵：推进网络 pump，对所有终态请求 release_request 后按顺序安全结算并派发下一任务
void ai_emotion_poll( std::vector<ai_emotion_poll_notice> *out_notices = nullptr );

int ai_emotion_pending_count( const character_id &id );
int ai_emotion_pending_total();
ai_emotion_ui_status ai_emotion_get_ui_status( const character_id &id );
std::string ai_emotion_last_error( const character_id &id );
// 把情绪评估 base_url 归一为服务根地址（去尾空白与尾 '/'、循环去末尾 /chat/completions 和 /v1）
std::string ai_emotion_normalize_base_url( std::string url );
// 从非 2xx 响应体提取 error.message 等简短原因（失败兜底截断去换行前 80 字符），供 UI 展示
std::string ai_emotion_extract_http_error_detail( const std::string &response_body );

// 取消并释放全部在飞情绪请求、清空未发队列（用于读档/回主菜单切档清理，或测试重置）
void ai_emotion_clear_tasks();
void ai_emotion_reset_status_for_tests();

#endif // CATA_SRC_AI_EMOTION_H

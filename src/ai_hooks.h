#pragma once
#ifndef CATA_SRC_AI_HOOKS_H
#define CATA_SRC_AI_HOOKS_H

#include <memory>
#include <string>

#include "ai_portrait.h"

class npc;
class dialogue_window;
class dialogue;
class input_context;
struct talk_effect_t;
enum talk_trial_type : unsigned char;

// ===== AI 子系统门面（官方文件唯一 include 的 AI 头）=====
// 官方文件（npctalk.cpp / game.cpp / do_turn.cpp / main.cpp / npctrade.cpp / npc.cpp）
// 只保留薄钩子调用这里的前置声明函数，AI 实现细节全部收在 ai_*.cpp 中。
namespace ai_hooks
{

// 整场对话的 RAII 守卫（对应原 talk_turn_stamp）：
// 构造时重置过程总结自动检查标记并写 dialog 社交埋点；
// 析构时回写 ai_last_talk_turn。挂在 avatar::talk_to 开头，覆盖所有 return 路径。
class talk_session_guard
{
    public:
        explicit talk_session_guard( npc *who );
        ~talk_session_guard();
        talk_session_guard( const talk_session_guard & ) = delete;
        talk_session_guard &operator=( const talk_session_guard & ) = delete;
    private:
        npc *who = nullptr;
};

// 对话开场立绘准备：按优先级选图（预设图 > 名字图 > 多表情 > AI 动态立绘），
// 接管底图纹理所有权，设置表情角标与士气显示。返回的会话句柄需在 talk_to 期间存活。
// 非 TILES 下返回空句柄。
std::unique_ptr<ai_portrait_session> setup_talk_portrait( npc *who, dialogue_window &d_win );

// 对话结束：触发对话结束压缩（未满轮数内部直接返回）并按需保存摘要。
void finish_talk_session( npc &who );

// 注册 5 个 AI 对话动作（AI_FREE_CHAT / AI_COMPRESS_MEMORY / AI_JOURNAL_SUMMARY / AI_EMOTION_INFO / CYCLE_NPC_DISPLAY）
void register_dialogue_actions( input_context &ctxt );

// 处理一个 AI 对话动作；返回 true 表示已消费该 action（调用方 continue）。
bool handle_dialogue_action( const std::string &action, dialogue &d, dialogue_window &d_win );

// 普通话题菜单 100ms TIMEOUT 轮询泵送：推进情绪裁判网络与结算；返回 true 表示 NPC 已不可交谈、
// 调用方（dialogue::opt）应返回 TALK_DONE 结束整场对话。非不可交谈情况返回 false 继续菜单输入。
bool pump_emotion_in_topic_menu( dialogue_window &d_win, npc *npc_actor );

// 对话窗好感度显示（dialogue::opt 开头调用）。
void update_dialogue_affection( npc &who, dialogue_window &d_win );

// AI 润色：开启选项时对 challenge 做一次润色请求（阻塞，可 ESC 取消）。
void polish_dialogue_response( dialogue &d, dialogue_window &d_win, std::string &challenge );

// 主循环后台泵：on_game_turn=true 时额外推进 ai_proactive_on_turn()。
void pump_background( bool on_game_turn );

// 推进 Toast 计时；返回 true 表示需要触发一次重绘。
bool tick_proactive_toast();

// 清理后台任务（读档/新建世界/回主菜单/退出）。
void reset_session_tasks();

// 退出清理：先 reset_session_tasks() 再 network::cleanup()。
void shutdown();

// 交易完成社交标注（金额以美分计）。
void on_trade_completed( npc &np, int paid_cents, int got_cents );

// 对话效果内的交易埋点（npctalk.cpp 买卖分支用）：按 actor(true) 优先、actor(false) 兜底找 NPC 并记 trade 记录。
void note_trade_social( dialogue &d, int paid_cents );

// NPC say() 社交前缀拼装：返回前缀串（如「张三对话后」），并按需就地修改 spoken_line 追加金额短语。
std::string on_npc_say( const npc &who, std::string &spoken_line );

// 原版对话选项的士气联动（不改 op_of_u、不干预 make_angry）：
// 原版闲聊（effects 含 morale_chat_activity）按当前合成心情加减 morale_chat / morale_chat_uncaring，
// 心情差时往对话窗写一条冷淡旁白；夸/哄/威胁等社交话术按成功与 opinion 方向加减
// morale_support / morale_moodswing。总开关关闭时直接返回。
void on_dialogue_response_morale( npc &np, const talk_effect_t &eff, bool success,
                                  talk_trial_type trial_type, dialogue_window *d_win );

} // namespace ai_hooks

#endif // CATA_SRC_AI_HOOKS_H

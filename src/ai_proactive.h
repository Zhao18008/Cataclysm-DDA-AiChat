#pragma once
#ifndef CATA_SRC_AI_PROACTIVE_H
#define CATA_SRC_AI_PROACTIVE_H

#include <string>

class npc;

// ===== AI NPC 主动发言（Batch L1 消息日志版）=====
// 复用单线程 curl_multi 轮询底座，不引入线程/锁。
// 主动发言不写入 ai_chat_history 或 ai_memory/，只在内存保留最近 3 条瞬态发言供 do_free_chat 衔接。

// 主循环每回合调用：消费待处理事件、低频检测威胁/天气、按冷却与限流发起主动发言请求。
// 总开关关闭/睡眠/长活动/防抖窗口/并发上限命中时 O(1) 早退。
void ai_proactive_on_turn();

// 主循环轮询：推进进行中的主动发言请求；完成时写瞬态缓冲、add_msg、累加 Token 统计并写日志。
void ai_proactive_poll();

// 读档 / 退出 / 新建世界 / 回主菜单：取消并释放进行中的请求，清空待办队列、瞬态缓冲与全部状态。
void ai_proactive_clear_tasks();

// 内置默认主动发言规则文本（NPC 自定义提示词为空时使用），供编辑菜单「恢复默认」预览。
const std::string &ai_default_proactive_prompt();

// 供 do_free_chat 注入「你刚才主动说过」的衔接段；无有效记录（或超过 30 游戏分钟）返回空串。
std::string ai_proactive_recent_context( const npc &who );

// 防回流：判断一条游戏消息（已去色）是否为本模块主动发言写入的原文。
bool ai_proactive_is_own_message( const std::string &text );

// ===== 主动发言提示条（Step 2：主地图角落 Toast）=====
// 纯值状态：绝不保存 npc* 或 SDL_Texture*；纹理由 sdltiles.cpp 独立缓存并独占销毁。
// 计时用 std::chrono::steady_clock 毫秒时间戳（start_ms），跨平台不依赖 SDL。
struct proactive_toast_state {
    bool active = false;
    std::string npc_name;
    std::string portrait_key;
    int expression_slot = -1;
    std::string expression_label;
    std::string text;
    int corner = 2;              // 0 左上 / 1 右上 / 2 左下 / 3 右下
    bool show_portrait = true;
    int size_mode = 1;           // 0 紧凑 / 1 标准 / 2 宽
    long long start_ms = 0;      // steady_clock 毫秒时间戳
    int duration_ms = 8000;
    int fade_ms = 800;
    float alpha = 1.0f;          // 0..1，由 ai_proactive_tick 推进
};

// 只读当前提示条状态（供 sdltiles.cpp 末层绘制）。
const proactive_toast_state &ai_proactive_get_toast();

// 主循环每 125ms 轮询调用：按真实时间推进淡出与到期；返回 true 表示需要触发一次重绘。
bool ai_proactive_tick();

// 立即清空提示条（读档 / 退出 / 新建世界）。
void ai_proactive_clear_toast();

#endif // CATA_SRC_AI_PROACTIVE_H

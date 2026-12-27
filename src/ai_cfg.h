#pragma once
#ifndef CATA_SRC_AI_CFG_H
#define CATA_SRC_AI_CFG_H

#include <string>

// ===== AI 子系统选项 key 常量与类型化读取 =====
// 中文 key 字面量保持不变（options.json 兼容红线）；全仓 AI 代码只经本模块读取选项。

namespace ai_cfg
{

// ---- 选项 key 常量（与 options.cpp add_options_ai / interface 页注册名严格一致）----
extern const char *const OPT_API_URL;              // API地址
extern const char *const OPT_API_KEY;              // 密钥
extern const char *const OPT_TEXT_MODEL;           // 文本模型名称
extern const char *const OPT_IMAGE_MODEL;          // 生图模型名称
extern const char *const OPT_TEMPERATURE;          // 温度
extern const char *const OPT_THINKING_EFFORT;      // 思考强度

extern const char *const OPT_COMPRESS_TEMPERATURE; // 记忆压缩温度
extern const char *const OPT_COMPRESS_THINKING;    // 压缩思考模式
extern const char *const OPT_COMPRESS_EFFORT;      // 压缩思考强度
extern const char *const OPT_COMPRESS_API_URL;     // 压缩API地址
extern const char *const OPT_COMPRESS_API_KEY;     // 压缩密钥
extern const char *const OPT_COMPRESS_MODEL;       // 压缩模型名称

extern const char *const OPT_JOURNAL_API_URL;      // 过程总结API地址
extern const char *const OPT_JOURNAL_API_KEY;      // 过程总结密钥
extern const char *const OPT_JOURNAL_MODEL;        // 过程总结模型名称
extern const char *const OPT_JOURNAL_TEMPERATURE;  // 过程总结温度
extern const char *const OPT_JOURNAL_THINKING;     // 过程总结思考模式
extern const char *const OPT_JOURNAL_EFFORT;       // 过程总结思考强度
extern const char *const OPT_JOURNAL_MAX_ENTRIES;  // 过程总结保留条数

extern const char *const OPT_EMOTION_ENABLED;          // 启用情绪与好感评估
extern const char *const OPT_EMOTION_API_URL;          // 情绪评估API地址
extern const char *const OPT_EMOTION_API_KEY;          // 情绪评估密钥
extern const char *const OPT_EMOTION_MODEL;            // 情绪评估模型名称
extern const char *const OPT_EMOTION_TEMPERATURE;      // 情绪评估温度
extern const char *const OPT_EMOTION_THINKING_MODE;    // 情绪评估思考模式
extern const char *const OPT_EMOTION_THINKING_EFFORT;  // 情绪评估思考强度
extern const char *const OPT_EMOTION_FALLBACK_GENERIC; // 情绪评估未配置时回退通用模型
extern const char *const OPT_EMOTION_SCALE;            // 情绪好感变化倍率

extern const char *const OPT_HISTORY_INJECT_ROUNDS; // 历史注入轮数
extern const char *const OPT_COMPRESS_INTERVAL;    // 记忆压缩间隔轮数
extern const char *const OPT_MANUAL_KEEP_ROUNDS;   // 手动压缩保留轮数
extern const char *const OPT_CONTEXT_WINDOW;       // 上下文窗口
extern const char *const OPT_POLISH_ENABLED;       // AI润色NPC的回复内容
extern const char *const OPT_SHOW_TOKEN_USAGE;     // 对话界面显示消耗的Token数量
extern const char *const OPT_RECENT_MESSAGES;      // AI近期见闻条数
extern const char *const OPT_GENERATE_PORTRAIT;    // AI生成NPC立绘
extern const char *const OPT_PORTRAIT_DRIVE_MODE;  // 对话立绘驱动模式
extern const char *const OPT_AI_MOOD_AUTO_PORTRAIT; // 立绘随心情自动切换
extern const char *const OPT_PORTRAIT_BADGE;       // 对话立绘来源角标
extern const char *const OPT_EXPRESSION_HISTORY;   // AI表情历史注入条数
extern const char *const OPT_SHOW_SPECIAL_NPC_IMAGE; // 显示特殊NPC的图片（interface 页）
extern const char *const OPT_MULTI_EXPRESSION;     // NPC多表情立绘（interface 页）

extern const char *const OPT_PROACTIVE_ENABLE;     // 启用 AI 主动发言
extern const char *const OPT_TRIGGER_WAKE;         // 主动触发：刚睡醒
extern const char *const OPT_TRIGGER_INJURY;       // 主动触发：明显受伤
extern const char *const OPT_TRIGGER_THREAT;       // 主动触发：发现强敌
extern const char *const OPT_TRIGGER_WEATHER;      // 主动触发：天候/昼夜突变
extern const char *const OPT_TRIGGER_ACTIVITY;     // 主动触发：长活动完成
extern const char *const OPT_TRIGGER_UNRESOLVED;   // 主动触发：待办话题闲聊
extern const char *const OPT_UNRESOLVED_SILENT;    // 待办话题最小静默（游戏分钟）
extern const char *const OPT_UNRESOLVED_REPEAT;    // 同一待办话题重提冷却（游戏小时）
extern const char *const OPT_CD_NORMAL;            // 主动发言普通事件冷却（分钟）
extern const char *const OPT_CD_URGENT;            // 主动发言紧急事件冷却（分钟）
extern const char *const OPT_MIN_INTERVAL;         // 主动发言全局最小间隔（秒）
extern const char *const OPT_COMBAT_LIMIT;         // 主动发言战斗中每场上限
extern const char *const OPT_PROACTIVE_API_URL;    // 主动发言API地址
extern const char *const OPT_PROACTIVE_API_KEY;    // 主动发言密钥
extern const char *const OPT_PROACTIVE_MODEL;      // 主动发言模型名称
extern const char *const OPT_PROACTIVE_TEMPERATURE; // 主动发言温度
extern const char *const OPT_PROACTIVE_THINKING;   // 主动发言思考模式
extern const char *const OPT_PROACTIVE_EFFORT;     // 主动发言思考强度
extern const char *const OPT_PROACTIVE_MAX_TOKENS; // 主动发言最大Token
extern const char *const OPT_TOAST_MODE;           // 主动发言展示方式
extern const char *const OPT_TOAST_CORNER;         // 提示条位置
extern const char *const OPT_TOAST_PORTRAIT;       // 提示条显示立绘
extern const char *const OPT_TOAST_DURATION;       // 提示条显示时长
extern const char *const OPT_TOAST_SIZE;           // 提示条尺寸

// ---- 类型化读取 ----
std::string get_string( const char *key );
int get_int( const char *key );
bool get_bool( const char *key );
float get_float( const char *key );

} // namespace ai_cfg

#endif // CATA_SRC_AI_CFG_H

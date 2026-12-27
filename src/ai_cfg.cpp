#include "ai_cfg.h"

#include <algorithm>

#include "ai_util.h"
#include "network.h"
#include "options.h"

namespace ai_cfg
{

const char *const OPT_API_URL = "API地址";
const char *const OPT_API_KEY = "密钥";
const char *const OPT_TEXT_MODEL = "文本模型名称";
const char *const OPT_IMAGE_MODEL = "生图模型名称";
const char *const OPT_TEMPERATURE = "温度";
const char *const OPT_THINKING_EFFORT = "思考强度";

const char *const OPT_COMPRESS_TEMPERATURE = "记忆压缩温度";
const char *const OPT_COMPRESS_THINKING = "压缩思考模式";
const char *const OPT_COMPRESS_EFFORT = "压缩思考强度";
const char *const OPT_COMPRESS_API_URL = "压缩API地址";
const char *const OPT_COMPRESS_API_KEY = "压缩密钥";
const char *const OPT_COMPRESS_MODEL = "压缩模型名称";

const char *const OPT_JOURNAL_API_URL = "过程总结API地址";
const char *const OPT_JOURNAL_API_KEY = "过程总结密钥";
const char *const OPT_JOURNAL_MODEL = "过程总结模型名称";
const char *const OPT_JOURNAL_TEMPERATURE = "过程总结温度";
const char *const OPT_JOURNAL_THINKING = "过程总结思考模式";
const char *const OPT_JOURNAL_EFFORT = "过程总结思考强度";
const char *const OPT_JOURNAL_MAX_ENTRIES = "过程总结保留条数";

const char *const OPT_EMOTION_ENABLED = "启用情绪与好感评估";
const char *const OPT_EMOTION_API_URL = "情绪评估API地址";
const char *const OPT_EMOTION_API_KEY = "情绪评估密钥";
const char *const OPT_EMOTION_MODEL = "情绪评估模型名称";
const char *const OPT_EMOTION_TEMPERATURE = "情绪评估温度";
const char *const OPT_EMOTION_THINKING_MODE = "情绪评估思考模式";
const char *const OPT_EMOTION_THINKING_EFFORT = "情绪评估思考强度";
const char *const OPT_EMOTION_FALLBACK_GENERIC = "情绪评估未配置时回退通用模型";
const char *const OPT_EMOTION_SCALE = "情绪好感变化倍率";

const char *const OPT_HISTORY_INJECT_ROUNDS = "历史注入轮数";
const char *const OPT_COMPRESS_INTERVAL = "记忆压缩间隔轮数";
const char *const OPT_MANUAL_KEEP_ROUNDS = "手动压缩保留轮数";
const char *const OPT_CONTEXT_WINDOW = "上下文窗口";
const char *const OPT_POLISH_ENABLED = "AI润色NPC的回复内容";
const char *const OPT_SHOW_TOKEN_USAGE = "对话界面显示消耗的Token数量";
const char *const OPT_RECENT_MESSAGES = "AI近期见闻条数";
const char *const OPT_GENERATE_PORTRAIT = "AI生成NPC立绘";
const char *const OPT_PORTRAIT_DRIVE_MODE = "对话立绘驱动模式";
const char *const OPT_AI_MOOD_AUTO_PORTRAIT = "立绘随心情自动切换";
const char *const OPT_PORTRAIT_BADGE = "对话立绘来源角标";
const char *const OPT_EXPRESSION_HISTORY = "AI表情历史注入条数";
const char *const OPT_SHOW_SPECIAL_NPC_IMAGE = "显示特殊NPC的图片";
const char *const OPT_MULTI_EXPRESSION = "NPC多表情立绘";

const char *const OPT_PROACTIVE_ENABLE = "启用 AI 主动发言";
const char *const OPT_TRIGGER_WAKE = "主动触发：刚睡醒";
const char *const OPT_TRIGGER_INJURY = "主动触发：明显受伤";
const char *const OPT_TRIGGER_THREAT = "主动触发：发现强敌";
const char *const OPT_TRIGGER_WEATHER = "主动触发：天候/昼夜突变";
const char *const OPT_TRIGGER_ACTIVITY = "主动触发：长活动完成";
const char *const OPT_TRIGGER_UNRESOLVED = "主动触发：待办话题闲聊";
const char *const OPT_UNRESOLVED_SILENT = "待办话题最小静默（游戏分钟）";
const char *const OPT_UNRESOLVED_REPEAT = "同一待办话题重提冷却（游戏小时）";
const char *const OPT_CD_NORMAL = "主动发言普通事件冷却（分钟）";
const char *const OPT_CD_URGENT = "主动发言紧急事件冷却（分钟）";
const char *const OPT_MIN_INTERVAL = "主动发言全局最小间隔（秒）";
const char *const OPT_COMBAT_LIMIT = "主动发言战斗中每场上限";
const char *const OPT_PROACTIVE_API_URL = "主动发言API地址";
const char *const OPT_PROACTIVE_API_KEY = "主动发言密钥";
const char *const OPT_PROACTIVE_MODEL = "主动发言模型名称";
const char *const OPT_PROACTIVE_TEMPERATURE = "主动发言温度";
const char *const OPT_PROACTIVE_THINKING = "主动发言思考模式";
const char *const OPT_PROACTIVE_EFFORT = "主动发言思考强度";
const char *const OPT_PROACTIVE_MAX_TOKENS = "主动发言最大Token";
const char *const OPT_TOAST_MODE = "主动发言展示方式";
const char *const OPT_TOAST_CORNER = "提示条位置";
const char *const OPT_TOAST_PORTRAIT = "提示条显示立绘";
const char *const OPT_TOAST_DURATION = "提示条显示时长";
const char *const OPT_TOAST_SIZE = "提示条尺寸";

std::string get_string( const char *key )
{
    return get_option<std::string>( key );
}

int get_int( const char *key )
{
    return get_option<int>( key );
}

bool get_bool( const char *key )
{
    return get_option<bool>( key );
}

float get_float( const char *key )
{
    return get_option<float>( key );
}

} // namespace ai_cfg

// 压缩/过程总结/主动发言的「思考模式」映射到 network::RequestConfig：
//   0 关闭  → 发 "thinking":{"type":"disabled"}，不发 reasoning_effort
//   1 不发送（兼容模式）→ 两个字段都不发，请求体与旧版一致，避免不认 thinking 的服务报 400
//   2 开启              → 发 "thinking":{"type":"enabled"}，不发 reasoning_effort
//   3 关闭(enable_thinking) → 只发 "enable_thinking":false，供 SiliconFlow GLM 等网关使用
// effort: 0 不发送 / 1 低 / 2 中 / 3 高；仅 mode=1/2 时生效——mode=0/3 已显式关闭思考，
// 再发强度会自相矛盾，故强制 effort=0。独立配置一律不走主对话的全局「思考强度」选项。
// 0/1/2 的 enable_thinking_param 保持 -1（不发送），旧配置 100% 向后兼容。
void ai_apply_thinking_mode( network::RequestConfig &cfg, int mode, int effort )
{
    cfg.reasoning_effort = 0;
    cfg.disable_thinking = ( mode == 0 );
    cfg.enable_thinking = ( mode == 2 );
    cfg.enable_thinking_param = ( mode == 3 ) ? 0 : -1;
    if( mode == 1 || mode == 2 ) {
        // 仅「不发送」/「开启」两档允许强度；effort 直传 0/1/2/3 由 network 映射 low/medium/high
        cfg.reasoning_effort = std::max( 0, std::min( 3, effort ) );
    }
}

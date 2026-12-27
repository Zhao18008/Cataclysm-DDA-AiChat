#include "options.h"

#include "ai_cfg.h"
#include "translations.h"

// ===== AI 相关选项注册（从 options.cpp 迁出；"ai" 页由 options_manager::init() 统一注册）=====
// 注意：两个立绘选项挂在 "interface" 页（原 add_options_interface 内），保持原页参数不变。
void options_manager::add_options_ai()
{
    const auto add_empty_line = [&]() {
        this->add_empty_line( "ai" );
    };

    add( "API地址", "ai", to_translation( "API地址" ),
         to_translation( "要调用的AI服务的API地址，需兼容OpenAI协议格式。例如 https://api.openai.com 或 https://gen.pollinations.ai" ),
         "https://gen.pollinations.ai", 100 );

    add( "密钥", "ai", to_translation( "密钥" ),
         to_translation( "填入AI服务对应的API密钥。" ),
         "", 200 );

    add( "文本模型名称", "ai", to_translation( "文本模型名称" ),
         to_translation( "要调用的文本模型名称。会应用于润色NPC的回复内容。" ),
         "llama-scout", 100 );

    add( "生图模型名称", "ai", to_translation( "生图模型名称" ),
         to_translation( "要调用的生图模型名称。会应用于生成NPC的立绘。" ),
         "zimage", 100 );

    add( "温度", "ai", to_translation( "温度" ),
         to_translation( "温度可以调节生成文本的多样性。低温生成的文本确定性更强，高温生成的文本多样性更强。" ),
         0.1f, 1.0f, 0.7f, 0.1f );

    // 只有显式选了低/中/高才往请求里发 reasoning_effort；「不设置」时请求体与旧版一致，
    // 不走推理的模型（或认识该字段但服务商拒绝的服务）不会因多出来的字段报 400
    add( "思考强度", "ai", to_translation( "思考强度" ),
         to_translation( "让支持 reasoning_effort 的推理模型在回答前投入更多思考。"
                         "选「不设置」时不发送该字段，普通模型完全不受影响；"
                         "低/中/高逐级增加内部推理，速度变慢、Token 消耗也变多。" ),
    {
        { 0, to_translation( "不设置" ) },
        { 1, to_translation( "低" ) },
        { 2, to_translation( "中" ) },
        { 3, to_translation( "高" ) },
    },
    0, 0 );

    add( "记忆压缩温度", "ai", to_translation( "记忆压缩温度" ),
         to_translation( "对话记忆压缩时使用的温度。低温让摘要更稳定、更贴近原始事实；不影响正常对话回复。" ),
         0.0f, 1.0f, 0.2f, 0.1f );

    // 压缩与过程总结各自独立选择思考模式：默认「关闭」显式发 thinking.type=disabled，
    // 避免 deepseek-flash 等默认开启思考的模型产出上千 reasoning token；不认 thinking 字段的服务
    // 可改选「不发送」。
    add( "压缩思考模式", "ai", to_translation( "压缩思考模式" ),
         to_translation( "记忆压缩请求是否要求模型输出思考过程。"
                         "「关闭」发送 thinking.type=disabled，适合 deepseek-flash 等默认开启思考的模型；"
                         "「不发送」不带任何思考参数，兼容不认识 thinking 字段的服务；"
                         "「开启」发送 thinking.type=enabled；"
                         "「关闭(enable_thinking)」只发送 enable_thinking=false，适合 SiliconFlow 的 GLM 系列网关。"
                         "仅影响记忆压缩，不影响正常对话。" ),
    {
        { 0, to_translation( "关闭" ) },
        { 1, to_translation( "不发送" ) },
        { 2, to_translation( "开启" ) },
        { 3, to_translation( "关闭(enable_thinking)" ) },
    },
    0, 0 );

    add( "压缩思考强度", "ai", to_translation( "压缩思考强度" ),
         to_translation( "记忆压缩时的推理强度。仅当「压缩思考模式」为「不发送」或「开启」时生效；"
                         "「关闭」两档已显式关闭思考，强度会被忽略。"
                         "低/中/高逐级增加内部推理，速度变慢、Token 消耗也变多。" ),
    {
        { 0, to_translation( "不设置" ) },
        { 1, to_translation( "低" ) },
        { 2, to_translation( "中" ) },
        { 3, to_translation( "高" ) },
    },
    0, 0 );

    // 压缩走独立服务商，三项都单独填，不沿用上面任何一项
    add( "压缩API地址", "ai", to_translation( "压缩API地址" ),
         to_translation( "记忆压缩专用的API地址，需兼容OpenAI协议格式。"
                         "例如 https://api.openai.com 或 https://gen.pollinations.ai" ),
         "", 100 );

    add( "压缩密钥", "ai", to_translation( "压缩密钥" ),
         to_translation( "填入记忆压缩所用AI服务的API密钥。" ),
         "", 200 );

    add( "压缩模型名称", "ai", to_translation( "压缩模型名称" ),
         to_translation( "填入记忆压缩所用AI服务的模型名称。" ),
         "", 100 );

    // 过程总结（时间段采样总结）走独立服务商，四项都单独填，不沿用上面任何一项。
    // 本批只做选项注册与落盘/界面展示，调用逻辑在后续批次接入（读取时 no_fallback = true）。
    add( "过程总结API地址", "ai", to_translation( "过程总结API地址" ),
         to_translation( "过程总结专用的API地址，需兼容OpenAI协议格式。"
                         "例如 https://api.openai.com 或 https://gen.pollinations.ai" ),
         "", 100 );

    add( "过程总结密钥", "ai", to_translation( "过程总结密钥" ),
         to_translation( "填入过程总结所用AI服务的API密钥。" ),
         "", 200 );

    add( "过程总结模型名称", "ai", to_translation( "过程总结模型名称" ),
         to_translation( "填入过程总结所用AI服务的模型名称。" ),
         "", 100 );

    add( "过程总结温度", "ai", to_translation( "过程总结温度" ),
         to_translation( "过程总结时使用的温度。低温让总结更稳定、更贴近原始事实；不影响正常对话回复。" ),
         0.0f, 1.0f, 0.2f, 0.1f );

    add( "过程总结思考模式", "ai", to_translation( "过程总结思考模式" ),
         to_translation( "过程总结请求是否要求模型输出思考过程。"
                         "「关闭」发送 thinking.type=disabled，适合 deepseek-flash 等默认开启思考的模型；"
                         "「不发送」不带任何思考参数，兼容不认识 thinking 字段的服务；"
                         "「开启」发送 thinking.type=enabled；"
                         "「关闭(enable_thinking)」只发送 enable_thinking=false，适合 SiliconFlow 的 GLM 系列网关。"
                         "仅影响过程总结，不影响正常对话。" ),
    {
        { 0, to_translation( "关闭" ) },
        { 1, to_translation( "不发送" ) },
        { 2, to_translation( "开启" ) },
        { 3, to_translation( "关闭(enable_thinking)" ) },
    },
    0, 0 );

    add( "过程总结思考强度", "ai", to_translation( "过程总结思考强度" ),
         to_translation( "过程总结时的推理强度。仅当「过程总结思考模式」为「不发送」或「开启」时生效；"
                         "「关闭」两档已显式关闭思考，强度会被忽略。"
                         "低/中/高逐级增加内部推理，速度变慢、Token 消耗也变多。" ),
    {
        { 0, to_translation( "不设置" ) },
        { 1, to_translation( "低" ) },
        { 2, to_translation( "中" ) },
        { 3, to_translation( "高" ) },
    },
    0, 0 );

    add( "过程总结保留条数", "ai", to_translation( "过程总结保留条数" ),
         to_translation( "过程总结日志最多保留多少条记录（0~20）。设为 0 时清空旧记录并只推进采样游标，不再调用模型。" ),
         0, 20, 20 );

    // 情绪与关系评估：独立配置与独立后台队列，默认关闭，不改变对话主流程等待时间
    add( "启用情绪与好感评估", "ai", to_translation( "启用情绪与好感评估" ),
         to_translation( "开启后，每轮有效自由对话落盘后在后台异步评估 NPC 的情绪与对玩家的关系倾向变化，"
                         "并写入独立情绪状态文件。不影响对话回复本身的速度。" ),
         false );

    add( "情绪评估API地址", "ai", to_translation( "情绪评估API地址" ),
         to_translation( "情绪评估专用的API地址，需兼容OpenAI协议格式。支持填写服务根地址、以 /v1 结尾的地址或完整的 /chat/completions 地址，程序会自动补齐路径。"
                         "留空且开启「情绪评估未配置时回退通用模型」时沿用通用API地址。" ),
         "", 100 );

    add( "情绪评估密钥", "ai", to_translation( "情绪评估密钥" ),
         to_translation( "填入情绪评估所用AI服务的API密钥。留空且允许回退时沿用通用密钥。" ),
         "", 200 );

    add( "情绪评估模型名称", "ai", to_translation( "情绪评估模型名称" ),
         to_translation( "填入情绪评估所用AI服务的模型名称。建议选用响应快的小模型。留空且允许回退时沿用通用模型。" ),
         "", 100 );

    add( "情绪评估温度", "ai", to_translation( "情绪评估温度" ),
         to_translation( "情绪评估时使用的温度。低温让JSON判定更稳定；不影响正常对话回复。" ),
         0.0f, 1.0f, 0.2f, 0.1f );

    add( "情绪评估思考模式", "ai", to_translation( "情绪评估思考模式" ),
         to_translation( "情绪评估请求是否要求模型输出思考过程。"
                         "「关闭」发送 thinking.type=disabled；「不发送」不带任何思考参数；"
                         "「开启」发送 thinking.type=enabled；「关闭(enable_thinking)」只发送 enable_thinking=false。"
                         "仅影响情绪评估。" ),
    {
        { 0, to_translation( "关闭" ) },
        { 1, to_translation( "不发送" ) },
        { 2, to_translation( "开启" ) },
        { 3, to_translation( "关闭(enable_thinking)" ) },
    },
    0, 0 );

    add( "情绪评估思考强度", "ai", to_translation( "情绪评估思考强度" ),
         to_translation( "情绪评估时的推理强度。仅当「情绪评估思考模式」为「不发送」或「开启」时生效。" ),
    {
        { 0, to_translation( "不设置" ) },
        { 1, to_translation( "低" ) },
        { 2, to_translation( "中" ) },
        { 3, to_translation( "高" ) },
    },
    0, 0 );

    add( "情绪评估未配置时回退通用模型", "ai", to_translation( "情绪评估未配置时回退通用模型" ),
         to_translation( "开启时，上方情绪评估的API地址、密钥、模型任一项留空则回退使用通用对话配置；"
                         "关闭时严格要求地址与模型已单独填写，否则跳过情绪评估。" ),
         true );

    add( "情绪好感变化倍率", "ai", to_translation( "情绪好感变化倍率" ),
         to_translation( "情绪与关系变化的影响倍率（0.0~2.0）：评估结果对信任、价值、恐惧、愤怒数值与情绪强度的影响幅度。"
                         "设为 0.0 时完全冻结结算。" ),
         0.0f, 2.0f, 1.0f, 0.1f );

    // 用 int_map 而不是 int：值仍是 token 数，但设置里显示「1k」「128k」「1m」这类带单位的形式，
    // 比裸数字直观，也避免玩家填出 1500 这种既不是整 K 也不是整 M 的值
    // 上下文注入窗口与记忆压缩间隔，单位「轮」（1 轮 = 玩家 1 句 + AI 1 句 = 2 条消息）。
    // 注入只取「上次压缩之后」的历史，故本项是累积上限；自动压缩不再按它保留原文。
    add( "历史注入轮数", "ai", to_translation( "历史注入轮数" ),
         to_translation( "每次对话请求最多注入多少轮原文（1 轮 = 玩家 1 句 + AI 1 句）。"
                         "只注入「上次压缩之后」的历史：刚压缩完为 0 条，随新对话累积增长，"
                         "超过本值则截断；被截断的部分会在下次压缩时并入摘要，不会丢失。"
                         "数值越大上下文越连贯，但消耗 Token 越多。" ),
         1, 20, 2 );

    add( "记忆压缩间隔轮数", "ai", to_translation( "记忆压缩间隔轮数" ),
         to_translation( "攒够几轮历史才触发一次自动压缩（对话结束时检查，不打断连续发言）。"
                         "自动压缩会把游标之后的原文全部并入摘要，不保留衔接原文。"
                         "数值越大压缩越省请求，但未压的历史越占 Token；设得太小会让摘要频繁重写、细节漂移。"
                         "与「历史注入轮数」相互独立，填多少就生效多少。" ),
         2, 60, 4 );

    // 手动压缩（对话界面按键触发）的保留原文轮数。自动压缩是全压（保留 0 条），
    // 只有手动这一路还保留衔接原文，因此本项实际就是「手动压缩后的注入窗口」。
    add( "手动压缩保留轮数", "ai", to_translation( "手动压缩保留轮数" ),
         to_translation( "在对话界面手动整理记忆时，保留最近几轮原文做衔接，其余并入摘要。"
                         "自动压缩（对话结束时触发）不保留原文，全部压完。"
                         "设得越小压得越彻底，但刚压完那几轮的对话细节只能靠摘要回忆。" ),
    {
        { 1, to_translation( "1 轮" ) },
        { 2, to_translation( "2 轮" ) },
        { 3, to_translation( "3 轮" ) },
        { 4, to_translation( "4 轮" ) },
        { 6, to_translation( "6 轮" ) },
        { 8, to_translation( "8 轮" ) },
        { 10, to_translation( "10 轮" ) },
        { 15, to_translation( "15 轮" ) },
        { 20, to_translation( "20 轮" ) },
    },
    2, 2 );

    add( "上下文窗口", "ai", to_translation( "上下文窗口" ),
         to_translation( "当前文本模型的上下文窗口大小。换模型时必须同步修改，否则占用百分比会算错。" ),
    {
        { 1000, to_translation( "1k" ) },
        { 2000, to_translation( "2k" ) },
        { 4000, to_translation( "4k" ) },
        { 8000, to_translation( "8k" ) },
        { 16000, to_translation( "16k" ) },
        { 32000, to_translation( "32k" ) },
        { 64000, to_translation( "64k" ) },
        { 128000, to_translation( "128k" ) },
        { 200000, to_translation( "200k" ) },
        { 256000, to_translation( "256k" ) },
        { 512000, to_translation( "512k" ) },
        { 1000000, to_translation( "1m" ) },
        { 2000000, to_translation( "2m" ) },
        { 10000000, to_translation( "10m" ) },
    },
    1000000, 1000000 );

    add_empty_line();

    add( "AI润色NPC的回复内容", "ai", to_translation( "AI润色NPC的回复内容" ),
         to_translation( "当此选项的值为 是 时，在与NPC对话时，AI会根据提示词结合游戏数据（NPC的基本信息、对玩家的态度......）来润色NPC的回复内容。" ),
         false );

    add( "对话界面显示消耗的Token数量", "ai", to_translation( "对话界面显示消耗的Token数量" ),
         to_translation( "当此选项的值为 是 时，对话界面会显示出润色过程消耗的Token数量。" ),
         false );

    add( "AI近期见闻条数", "ai", to_translation( "AI近期见闻条数" ),
         to_translation( "注入给AI的最近消息条数。数值越大，AI能读到越早之前的动静，但消耗的Token也越多。" ),
         0, 200, 60 );

    add_empty_line();

    add( "AI生成NPC立绘", "ai", to_translation( "AI生成NPC立绘" ),
         to_translation( "当此选项的值为 是 时，在与NPC对话时，AI会根据NPC的数据来生成立绘。当检测到填充后的提示词发生变化时，会以修改原图的方式更新立绘。" ),
         false );

    add( "对话立绘驱动模式", "ai", to_translation( "对话立绘驱动模式" ),
         to_translation( "原版士气：立绘按 NPC 当前心情与士气自动选择（若开启“立绘随心情自动切换”）；AI 情绪标签：让 AI 在回复中输出 [[表情:名]] 标签实时切换对应表情。" ),
    {
        { 0, to_translation( "原版士气" ) },
        { 1, to_translation( "AI 情绪标签" ) },
    },
    1, 0 );

    add( "立绘随心情自动切换", "ai", to_translation( "立绘随心情自动切换" ),
         to_translation( "开启时立绘根据对话心情自动切换；关闭时退回按开局士气选图与 AI 表情标签切图。" ),
         true );

    add( "对话立绘来源角标", "ai", to_translation( "对话立绘来源角标" ),
         to_translation( "开启时在对话窗左上角表情名旁附加 [AI] / [手动] / [士气] 标记；关闭时只显示纯表情名。" ),
         false );

    add( "AI表情历史注入条数", "ai", to_translation( "AI表情历史注入条数" ),
         to_translation( "在动态提示词中注入最近几次 AI 实际选用的立绘表情及场景短提示，让 AI 在相近场景避免连续重复同一表情。随存档保存，读档/切档自动跟随对应存档快照；0 为不注入。" ),
         0, 12, 6 );

    add_empty_line();

    // ===== AI 主动发言（L1 消息日志版）=====
    add( "启用 AI 主动发言", "ai", to_translation( "启用 AI 主动发言" ),
         to_translation( "总开关：开启后同伴 NPC 会在特定事件发生时主动说一句短台词（仅显示在消息日志，不写入正式对话历史/记忆）。默认关闭。" ),
         false );

    add( "主动触发：刚睡醒", "ai", to_translation( "主动触发：刚睡醒" ),
         to_translation( "玩家睡眠满 2 小时后醒来时，允许同伴主动开口。需先开启「启用 AI 主动发言」。" ),
         true );

    add( "主动触发：明显受伤", "ai", to_translation( "主动触发：明显受伤" ),
         to_translation( "玩家或同屏同伴单次受到明显伤害时，允许同伴紧急开口。需先开启「启用 AI 主动发言」。" ),
         true );

    add( "主动触发：发现强敌", "ai", to_translation( "主动触发：发现强敌" ),
         to_translation( "附近从无威胁变为出现已察觉/近距离的敌对生物时，允许同伴紧急开口。需先开启「启用 AI 主动发言」。" ),
         true );

    add( "主动触发：天候/昼夜突变", "ai", to_translation( "主动触发：天候/昼夜突变" ),
         to_translation( "天气类别突变、气温骤变（≥8℃）或入夜/天亮跨界时，允许同伴主动开口。需先开启「启用 AI 主动发言」。" ),
         true );

    add( "主动触发：长活动完成", "ai", to_translation( "主动触发：长活动完成" ),
         to_translation( "玩家完成持续 10 游戏分钟以上的活动（制作/维修/阅读等）时，允许同伴主动开口。需先开启「启用 AI 主动发言」。" ),
         true );

    add( "主动触发：待办话题闲聊", "ai", to_translation( "主动触发：待办话题闲聊" ),
         to_translation( "闲暇时从长期摘要的 unresolved 段挑一件还没办的事，自然地顺口提起。需先开启「启用 AI 主动发言」；睡眠、长活动、战斗或附近有已察觉的敌对生物时不会触发。" ),
         true );

    add( "待办话题最小静默（游戏分钟）", "ai", to_translation( "待办话题最小静默（游戏分钟）" ),
         to_translation( "距上次与该同伴正式对话至少经过这么多游戏分钟，才允许主动提起未办话题。" ),
         0, 1440, 60 );

    add( "同一待办话题重提冷却（游戏小时）", "ai", to_translation( "同一待办话题重提冷却（游戏小时）" ),
         to_translation( "同一件未办的事被主动提起后，至少间隔这么多游戏小时才会再次被提起。" ),
         0, 720, 24 );

    add( "主动发言普通事件冷却（分钟）", "ai", to_translation( "主动发言普通事件冷却（分钟）" ),
         to_translation( "普通事件（睡醒/天气/长活动）两次主动发言之间的游戏内分钟数冷却。" ),
         0, 240, 10 );

    add( "主动发言紧急事件冷却（分钟）", "ai", to_translation( "主动发言紧急事件冷却（分钟）" ),
         to_translation( "紧急事件（明显受伤/发现强敌）两次主动发言之间的游戏内分钟数冷却。" ),
         0, 120, 2 );

    add( "主动发言全局最小间隔（秒）", "ai", to_translation( "主动发言全局最小间隔（秒）" ),
         to_translation( "任意两次主动发言之间的现实时间最小间隔，防止短时间内连续刷屏。" ),
         0, 600, 20 );

    add( "主动发言战斗中每场上限", "ai", to_translation( "主动发言战斗中每场上限" ),
         to_translation( "处于战斗状态时每场战斗最多允许主动发言几次。设为 0 表示战斗中完全静默。" ),
         0, 10, 1 );

    add( "主动发言API地址", "ai", to_translation( "主动发言API地址" ),
         to_translation( "主动发言专用的API地址，留空则回退使用通用「API地址」。" ),
         "", 100 );

    add( "主动发言密钥", "ai", to_translation( "主动发言密钥" ),
         to_translation( "主动发言专用API密钥，留空则回退使用通用「密钥」。" ),
         "", 200 );

    add( "主动发言模型名称", "ai", to_translation( "主动发言模型名称" ),
         to_translation( "主动发言专用模型名称，留空则回退使用通用「文本模型名称」。" ),
         "", 100 );

    add( "主动发言温度", "ai", to_translation( "主动发言温度" ),
         to_translation( "主动发言请求使用的温度。默认 0.7，与通用温度一致。" ),
         0.0f, 1.0f, 0.7f, 0.1f );

    add( "主动发言思考模式", "ai", to_translation( "主动发言思考模式" ),
         to_translation( "主动发言请求是否要求模型输出思考过程。"
                         "「关闭」发送 thinking.type=disabled；"
                         "「不发送」不带思考参数，兼容不认识 thinking 字段的服务；"
                         "「开启」发送 thinking.type=enabled；"
                         "「关闭(enable_thinking)」只发送 enable_thinking=false，适合 SiliconFlow 的 GLM 系列网关。"
                         "SiliconFlow 上若「关闭」仍产生大量思考 token，请切到此档。" ),
    {
        { 0, to_translation( "关闭" ) },
        { 1, to_translation( "不发送" ) },
        { 2, to_translation( "开启" ) },
        { 3, to_translation( "关闭(enable_thinking)" ) },
    },
    0, 0 );

    add( "主动发言思考强度", "ai", to_translation( "主动发言思考强度" ),
         to_translation( "主动发言时的推理强度。仅当「主动发言思考模式」为「不发送」或「开启」时生效；"
                         "「关闭」两档已显式关闭思考，强度会被忽略。"
                         "SiliconFlow 的 GLM 系列若用「关闭(enable_thinking)」仍产思考 token，"
                         "可改选「不发送」+ 本项低/中/高来控制推理深浅。" ),
    {
        { 0, to_translation( "不设置" ) },
        { 1, to_translation( "低" ) },
        { 2, to_translation( "中" ) },
        { 3, to_translation( "高" ) },
    },
    0, 0 );

    add( "主动发言最大Token", "ai", to_translation( "主动发言最大Token" ),
         to_translation( "主动发言请求的 max_tokens 上限。0 表示不发送该字段（避免思考模型饿死正文）。" ),
         0, 32000, 0 );

    add_empty_line();

    // ===== 主动发言提示条（TILES 地图角落 Toast）=====
    add( "主动发言展示方式", "ai", to_translation( "主动发言展示方式" ),
         to_translation( "主动发言完成后的呈现方式。"
                         "「仅消息栏」维持原版 add_msg；"
                         "「仅提示条」在地图角落弹出卡片（非 TILES 端自动回退消息栏）；"
                         "「提示条 + 消息栏留底」两者同时显示。" ),
    {
        { 0, to_translation( "仅消息栏" ) },
        { 1, to_translation( "仅提示条" ) },
        { 2, to_translation( "提示条 + 消息栏留底" ) },
    },
    2, 2 );

    add( "提示条位置", "ai", to_translation( "提示条位置" ),
         to_translation( "主动发言提示条贴靠地图视口的哪个角落。" ),
    {
        { 0, to_translation( "地图左上角" ) },
        { 1, to_translation( "地图右上角" ) },
        { 2, to_translation( "地图左下角" ) },
        { 3, to_translation( "地图右下角" ) },
    },
    2, 2 );

    add( "提示条显示立绘", "ai", to_translation( "提示条显示立绘" ),
         to_translation( "开启时提示条左侧显示 NPC 立绘；关闭或无图时自动改为紧凑纯文字卡片。" ),
         true );

    add( "提示条显示时长", "ai", to_translation( "提示条显示时长" ),
         to_translation( "主动发言提示条停留的秒数（3–30 秒），到期前约 0.8 秒淡出。" ),
         3, 30, 8 );

    add( "提示条尺寸", "ai", to_translation( "提示条尺寸" ),
         to_translation( "提示条卡片宽度档位：紧凑约地图宽 36%、标准 45%、宽 56%（自动 clamp 到地图视口内）。" ),
    {
        { 0, to_translation( "紧凑" ) },
        { 1, to_translation( "标准" ) },
        { 2, to_translation( "宽" ) },
    },
    1, 1 );

    // ---- 以下两项原在 add_options_interface（页 "interface"），随立绘/多表情功能迁入此处 ----
    add( "显示特殊NPC的图片", "interface", to_translation( "显示特殊NPC的图片" ),
         to_translation( "开启后，在与特殊NPC进行交谈时，将显示该角色的图片。" ),
         true );
    add( "NPC多表情立绘", "interface", to_translation( "NPC多表情立绘" ),
         to_translation( "开启后，装有多表情包的NPC会按状态自动切换表情，对话中按 C 手动循环；关闭则只用单张立绘。" ),
         true );
}

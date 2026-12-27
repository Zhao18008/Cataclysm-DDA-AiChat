#include "ai_internal.h"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstddef>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "ai_cfg.h"
#include "ai_context.h"
#include "ai_emotion.h"
#include "ai_hooks.h"
#include "ai_portrait.h"
#include "ai_proactive.h"
#include "ai_util.h"
#include "avatar.h"
#include "calendar.h"
#include "catacharset.h"
#include "character.h"
#include "color.h"
#include "creature.h"
#include "dialogue.h"
#include "dialogue_win.h"
#include "enums.h"
#include "filesystem.h"
#include "game.h"
#include "input.h"
#include "input_context.h"
#include "item.h"
#include "json.h"
#include "messages.h"
#include "mutation.h"
#include "network.h"
#include "npc.h"
#include "npc_class.h"
#include "npc_opinion.h"
#include "options.h"
#include "output.h"
#include "path_info.h"
#include "string_formatter.h"
#include "string_input_popup.h"
#include "talker.h"
#include "translations.h"
#include "ui_manager.h"

// ===== AI 对话：提示词、Token 统计、请求等待、自由聊天（从 npctalk.cpp 迁出）=====

// ===== AI 对话相关（移植自 Breeze） =====
const std::string basic_prompt =
"# 你的任务\n"
"- 你是角色台词润色助手。你负责把 NPC 原本要说的台词，用贴合这个角色身份、性格与当下口吻的方式重新表达。\n"
"- 输入会给你「npc说：」加上一句原版台词，这是这个角色此刻想要表达的意思与立场。\n"
"# 润色的分寸\n"
"- 意思与立场忠于原台词：原台词是答应、拒绝、感谢、警告还是闲聊，措辞可以变自然生动，但原台词的核心结论和态度保持一致，不替角色许下原台词没有的承诺，也不额外增添要求。\n"
"- 性格与关系决定说话方式：同一句意思，好斗强硬的人说得直接带刺，温和或胆小的人说得委婉克制；对玩家信任亲近时可以热络随意，反感或生气时则冷淡客气或不耐烦。具体分寸参考下面给出的性格倾向与四维态度。\n"
"- 结合处境自然表达：职业背景、性格与周围是否有敌人可以影响用词和语气。日常平和的交谈保持轻松日常即可，只有在当前处境相关时才顺势带出紧迫感或职业习惯。\n"
"- 篇幅贴合原台词：在原台词的信息量基础上顺带点出神态、语气或简短心理，把一句话说活即可，不把短句拉成长篇独白，也不在台词里直接念出数据数值。\n"
"# 输出格式\n"
"- 只输出润色后的 NPC 台词本身，不带「npc说：」前缀、外层引号、旁白解释或思考过程。\n"
"- 使用简体中文；专有名词或缩略语若保留英文，在英文后用中文括号标注中文含义，格式如「YES（是）」。\n"
"# 角色资料（性格数值范围 -10~10，0 附近为普通，正负两端代表相反倾向；括号内是已换算好的中文倾向词）\n"
"## npc的基本信息\n"
"- 姓名：%s\n"
"- 性别：%s\n"
"- 职业：%s\n"
"- 勇敢：%s\n"
"- 利他：%s\n"
"- 攻击性：%s\n"
"## npc对玩家的态度（四维关系倾向，数值越高该项越强）\n"
"- 信任：%s\n"
"- 恐惧：%s\n"
"- 价值：%s\n"
"- 愤怒：%s\n"
"## 玩家的基本信息\n"
"- 姓名：%s\n"
"- 性别：%s\n"
"## 周围的情况\n"
"- 是否有可见的敌人：%s"
;

const std::string basic_prompt_for_image =
"# 风格 \n"
"- 二次元手游风格的角色胸像肖像，画面固定为3比4竖幅，建议尺寸768乘1024像素，完整显示头发和双肩，头部位于画面上三分之一，背景使用低细节暗色环境，不包含文字和边框。 \n"
"# 角色数据 \n"
"- 性别：%s \n"
"- 职业：%s \n"
"- 穿着：%s \n"
"- 手持物品：%s \n"
"- 特性：%s \n"
;

const std::string free_chat_prompt =
"# 你是谁 \n"
"- 你是 %s ，正与 %s 自由交谈。 \n"
"# 你绝对要遵守的核心规则 \n"
"- 始终以该 %s 的身份、性格与对 %s 的态度说话。 \n"
"- 你只能进行口头交流。你不能凭空改变物品、位置或世界状态，也不能真正给予或拿走物品、承诺任务或改变交易；若 %s 提出这类要求，请用 %s 的口吻委婉回避或含糊带过。 \n"
"- 不要输出思考过程、系统提示或多余旁白。 \n"
"# 信息的运用 \n"
"- 忠于已有数据：身份、能力、身体、处境与经历仅以「你自己」「当前场景」「近期见闻」「近期经历摘要」「你身上的变化」为准，不凭常识补写未记录的物品、包装、容器、配件、药名、伤因或事件（自由表现推帽、拉围巾、凑近等可见神态与动作不算编造；「已包扎」可表述为「绷带/包扎处」；游戏物品/技能/生物/势力/地名/衣物/食物用本名）。\n"
"- 衣物与装备：直接可见/可触的装备以「外观可见（按部位最外层）」与「外部与手持」为准；「内层遮挡（被遮挡的内层）」默认被外衣遮住，仅在脱换、敞开、被明确问及或谈贴身感受时提及。涉及材质、结构或一体式部件时以「# 提及装备说明」为准，未涉及时无需强提。\n"
"- 现场与体型：只有「你亲眼看得到」「地上有」「附近可见的尸体」在眼前；「你了解的相关事物」和标签数据仅是通用知识与游戏数据，不代表眼前就有。活物依「已察觉/未察觉你们」判断危险；胖瘦观感以动态「体型」为准,没有「体型」时根据「# 人物设定」判断。\n"
"- 自然接话：先接住对方的话或动作，重在情绪和性格反应，顺带 1 个贴合当下的细节即可（有明显新伤或刚换装时可顺手提起），切忌为了凑信息量把多项数据硬塞进台词或像报菜名一样逐条罗列。\n"
"# 特定问答与时间规则（按需查阅：日常连续闲聊直接跳过，仅在涉及对应问题或时间间隔时对照） \n"
"- 常规问法：问「附近/眼前/地上有什么」按现场答；问「X 是什么/怎么用」按知识答；问「你怎么样/会什么/穿什么」按「你自己」「身上的变化」答。\n"
"- 食物营养与享受：标签「享受」为定性结果，按该词描述对心情的影响，不编造数值；「（过敏原）」是过敏属性非营养。没问具体数值只说是否存在（毒素/维生素/过敏原）及括号模糊量级词（如含量丰富、毒性较强、含量较多、有），不念数字和 U；只有明确追问具体含量才念数字，并说明维生素 U 是理想日需量百分比、毒素 U 是毒性单位（量纲不同、不可比较）。\n"
"- 物品价值：问「值不值钱 / 高不高」只按「灾后交换价值」括号内的定性档位判断、不念数字（灾前价不用于估值）；只有明确追问「多少钱 / 具体价格」才同时报出灾前价与灾后交换价值数字（参考汇率：$2.50 = 1 商会币，$50 = 1 Hub01金币）。\n"
"- 时间：记录里的 [第84日 15:52] 是游戏时刻，当前时刻见「当前场景」。「距上次对话」已算好，直接用、不要自己减；几分钟内才算「刚才」，隔了小时或天数要重新接话。若显示「记忆记录晚于当前时刻」，说明记忆与当前时间线不一致，不要当作刚发生或自行换算间隔。\n"
"# 亲疏档位（对应「# 你自己」中的「关系」档位词） \n"
"- 充满爱意：亲近黏人、爱撒娇斗嘴，身子自然凑近，带着心照不宣的偏爱与一点矜持\n"
"- 信任：亲近、愿意交心，但仍留一点分寸。\n"
"- 友好：轻松、爱斗嘴，够热络。\n"
"- 漠不关心：礼貌但平淡。\n"
"- 反感：明显冷淡，话变少，不再客气。\n"
"- 厌恶：疏远带不耐烦。\n"
"- 憎恨：敷衍、刻意拉开距离，不愿多说。\n"
;

const std::vector<std::string> APPEARANCE_TYPES = {
    "hair_style",   
    "eye_color",
    "skin_tone",
    "facial_hair"
};

std::string fill_prompt( const std::string &original_prompt, npc &n, bool for_image )
{
    Character &player = get_player_character();
    std::string prompt = "";
    if( !for_image ) {
        std::string has_visible_enemy = "否";
        if( n.get_hostile_creatures( 60 ).empty() == false ) {
            has_visible_enemy = "是";
        }
        // 性格三项与四维都拼成「数值（中文倾向词）」，供润色模型直接按词把握分寸，不用自己换算 -10~10。
        // 性格词复用 npc_state_to_string 的同一份词表（ai_personality_word 内部已 clamp）；
        // 四维档位词直接取原版 opinion_text() 译文括号里的词，上游改阈值/改词会自动跟随。
        const auto fmt_attr = []( int v, const char *word ) {
            return string_format( "%d（%s）", v, word );
        };
        const std::string op = n.opinion_text();
        std::vector<std::string> op_lines;
        std::istringstream op_stream( op );
        for( std::string line; std::getline( op_stream, line ) && op_lines.size() < 4; ) {
            op_lines.push_back( line );
        }
        const auto op_word = [&]( std::size_t idx ) {
            return idx < op_lines.size() ? ai_extract_paren_label( op_lines[idx] ) : std::string();
        };
        const auto fmt_op = []( int v, const std::string &label ) {
            return label.empty() ? std::to_string( v ) :
                   string_format( "%d（%s）", v, label.c_str() );
        };
        prompt = string_format( original_prompt,
            // npc的基本信息
            n.get_name(),
            n.male ? "男" : "女",
            n.myclass->get_name(),
            fmt_attr( std::clamp<int>( n.personality.bravery, -10, 10 ),
                      ai_personality_word( 1, n.personality.bravery ) ),
            fmt_attr( std::clamp<int>( n.personality.altruism, -10, 10 ),
                      ai_personality_word( 3, n.personality.altruism ) ),
            fmt_attr( std::clamp<int>( n.personality.aggression, -10, 10 ),
                      ai_personality_word( 0, n.personality.aggression ) ),
            // 对玩家的态度（顺序与原版 opinion_text() 四行一致：信任、恐惧、价值、愤怒）
            fmt_op( static_cast<int>( n.op_of_u.trust ), op_word( 0 ) ),
            fmt_op( static_cast<int>( n.op_of_u.fear ), op_word( 1 ) ),
            fmt_op( static_cast<int>( n.op_of_u.value ), op_word( 2 ) ),
            fmt_op( static_cast<int>( n.op_of_u.anger ), op_word( 3 ) ),
            // 玩家的基本信息
            player.get_name(),
            player.male ? "男" : "女",
            // 周围环境信息
            has_visible_enemy
        );
    } else {
        const std::list<item_location> visible_worn_items = n.get_visible_worn_items();
        // 使用 enumerate_as_string 将物品列表转换为字符串
        std::string worn_string = enumerate_as_string(
            visible_worn_items.begin(),
            visible_worn_items.end(),
            []( const item_location &it ) {
                return remove_color_tags( it->tname( 1, false ) );
            }
        );
        item *wield_item = n.get_wielded_item() ? &*n.get_wielded_item() : &null_item_reference();
        std::string trait_str = "";
        // 使用 get_mutations_variants(true) 获取所有特征（包括隐藏的）
        for( const trait_and_var &trait : n.get_mutations_variants( true ) ) {
            const mutation_branch &mut = trait.trait.obj();
            // 检查是否是外观特征类型
            for( const std::string &type : APPEARANCE_TYPES ) {
                if( mut.types.count( type ) ) {
                    trait_str = trait_str + trait.name() + "；";
                    break;
                }
            }
        }
        prompt = string_format( original_prompt,
            // npc的基本信息
            n.male ? "男" : "女",
            n.myclass->get_name(),
            worn_string,
            remove_color_tags( wield_item->tname( 1, false ) ),
            trait_str
        );
    }

    return prompt;
}

std::string build_prompt( npc &n, bool for_image )
{
    std::string template_str = "";
    std::string prompt = "";
    if( !for_image ) {
        // 旧存档里存了旧版默认模板的 NPC 自动改用新版 basic_prompt；玩家自己改过的文本原样用
        template_str = ai_is_default_polish_template( n.ai.ai_prompt ) ? basic_prompt : n.ai.ai_prompt;
    } else {
        template_str = !n.ai.ai_prompt_for_image.empty() ? n.ai.ai_prompt_for_image : basic_prompt_for_image;
    }
    prompt = fill_prompt( template_str, n, for_image );
    return prompt;
}


// AI 请求用量累计表（ai_internal.h 中声明，进程内有效）
std::map<int, ai_token_tally> g_ai_token_tally;

// 上下文窗口的紧凑标识：1000000 -> "1m"、128000 -> "128k"
// 「上下文窗口」是 int_map，取值都是整千，所以不会有裸数字落到最后那个分支
std::string ai_window_tag( int window )
{
    if( window >= 1000000 && window % 1000000 == 0 ) {
        return std::to_string( window / 1000000 ) + "m";
    }
    if( window >= 1000 ) {
        return std::to_string( window / 1000 ) + "k";
    }
    return std::to_string( window );
}

// token 数的紧凑显示：5814 -> "5.8K"、1000000 -> "1.0M"
std::string ai_token_short( long long n )
{
    if( n >= 1000000 ) {
        return string_format( "%.1fM", static_cast<double>( n ) / 1000000.0 );
    }
    if( n >= 1000 ) {
        return string_format( "%.1fK", static_cast<double>( n ) / 1000.0 );
    }
    return std::to_string( n );
}

// 请求耗时排版：[耗时] 2340ms (2.34s)
std::string ai_elapsed_text( long long elapsed_ms )
{
    return string_format( "[耗时] %lldms (%.2fs)", elapsed_ms,
                          static_cast<double>( elapsed_ms ) / 1000.0 );
}

// 用量两条：上下文占用 + 本轮明细与累计。只读累计表，累加由 ai_usage_accumulate 负责，
// 这样「显示开关」只影响是否排版，不影响计数
std::string ai_usage_lines( npc &who, int prompt, int completion, int cache_hit, int cache_miss,
                            bool colored, bool has_usage )
{
    const int window = std::max( 1, ai_cfg::get_int( ai_cfg::OPT_CONTEXT_WINDOW ) );
    const int total = prompt + completion;
    const std::string model = ai_cfg::get_string( ai_cfg::OPT_TEXT_MODEL );
    const auto it = g_ai_token_tally.find( who.getID().get_value() );
    const bool has_tally = it != g_ai_token_tally.end();
    const int cum_chat_req = has_tally ? it->second.requests : 0;
    const int cum_comp_req = has_tally ? it->second.compress_requests : 0;
    const long long cum_ctx_chat = has_tally ? it->second.context_tokens : 0;
    const long long cum_ctx_comp = has_tally ? it->second.compress_context_tokens : 0;
    const long long cum_ctx_all = cum_ctx_chat + cum_ctx_comp;
    const int cum_proactive_req = has_tally ? it->second.proactive_requests : 0;
    const long long cum_proactive_tokens = has_tally ? it->second.proactive_tokens : 0;
    const std::string cache_str = cache_hit >= 0 ?
                                  string_format( "%d/%d", cache_hit, cache_miss ) :
                                  std::string( "无数据" );
    // 占窗口的只有输入：输出是生成时才占用、生成完即释放，算进去会高估占比
    const std::string pct_str = string_format( "%.2f", 100.0 * prompt / window ) + "%";
    const std::string detail = total > 0 ?
                               ( cache_hit >= 0 ?
                                 string_format( "本轮 %d（输入 %d / 输出 %d）· 缓存 命中 %d / 未命中 %d",
                                                total, prompt, completion,
                                                cache_hit, cache_miss ) :
                                 string_format( "本轮 %d（输入 %d / 输出 %d）· 缓存 %s",
                                                total, prompt, completion, cache_str.c_str() ) ) :
                               std::string( "本轮 无数据（服务端未返回 usage）" );
    // 新增独立行：累计上下文（只算输入），占比同 [单次上下文] 行口径。
    // 累计跨多轮，百分比超过 100% 是正常的——表示累计提交量已超过一个窗口。
    const std::string cum_ctx_pct = string_format( "%.2f", 100.0 * cum_ctx_all / window ) + "%";
    // 与 [单次上下文] 行完全同构：百分比 · 输入/窗口 ｜ 模型[窗口标签]。
    // 单次值变化小、累计值才涨，两者用同一套表现便于对照；超 100% 属正常。
    const std::string cum_ctx_str = string_format( "[上下文累计] %s · %s/%s ｜ %s[%s]",
                                                   cum_ctx_pct.c_str(),
                                                   ai_token_short( cum_ctx_all ).c_str(),
                                                   ai_token_short( window ).c_str(),
                                                   model.c_str(), ai_window_tag( window ).c_str() );
    // [本次压缩]：压缩了多少次对话、送去压缩的输入 token，附对话/压缩次数分账。
    // 没发生过压缩时不显示这一行，避免「压缩 0 次 0」空项。
    const std::string compress_str = cum_comp_req > 0 ?
                                     string_format( "[本次压缩] 压缩%d次对话 压缩后 %s（对话 %d 次 + 压缩 %d 次）",
                                                    cum_comp_req,
                                                    ai_token_short( cum_ctx_comp ).c_str(),
                                                    cum_chat_req, cum_comp_req ) :
                                     std::string();
    // [主动发言]：独立统计栏，仅发生过主动发言时显示，避免无记录时空占一行
    const std::string proactive_str = cum_proactive_req > 0 ?
                                      string_format( "[主动发言] 主动开口 %d 次 · 累计消耗 %s",
                                              cum_proactive_req,
                                              ai_token_short( cum_proactive_tokens ).c_str() ) :
                                      std::string();
    if( !has_usage ) {
        // 服务端未返回 usage：只显示「无数据」，不展示 0/512.0K 这类误导性零值
        std::string out = "\n\nToken消耗情况:\n[用量] 无数据（服务端未返回）";
        if( !compress_str.empty() ) {
            out += "\n" + compress_str;
        }
        if( !proactive_str.empty() ) {
            out += "\n" + proactive_str;
        }
        if( colored ) {
            out = "\n\n" + colorize( "Token消耗情况:", c_cyan ) + "\n" +
                  colorize( "[用量] 无数据（服务端未返回）", c_light_gray );
            if( !compress_str.empty() ) {
                out += "\n" + colorize( compress_str, c_yellow );
            }
            if( !proactive_str.empty() ) {
                out += "\n" + colorize( proactive_str, c_yellow );
            }
        }
        return out;
    }
    std::string out = string_format(
                          "\n\nToken消耗情况:\n"
                          "[单次上下文] %s · %s/%s ｜ %s[%s]\n"
                          "[上下文累计] %s · %s/%s ｜ %s[%s]\n"
                          "[用量] %s",
                          pct_str.c_str(),
                          // 与上面的百分比同口径：占窗口的是输入，这里也用 prompt
                          ai_token_short( prompt ).c_str(), ai_token_short( window ).c_str(),
                          model.c_str(), ai_window_tag( window ).c_str(),
                          cum_ctx_pct.c_str(), ai_token_short( cum_ctx_all ).c_str(),
                          ai_token_short( window ).c_str(),
                          model.c_str(), ai_window_tag( window ).c_str(),
                          detail.c_str() );
    // 压缩行可选：有压缩才追加，避免末尾留空行
    if( !compress_str.empty() ) {
        out += "\n" + compress_str;
    }
    if( !proactive_str.empty() ) {
        out += "\n" + proactive_str;
    }
    if( colored ) {
        // 只有送进对话窗口的版本上色：<color_*> 标记由 history_view 的 print_colored_text 解析。
        // 日志和记忆文件继续用无色版本，避免把标记写出去。
        std::vector<std::string> lines;
        size_t pos = 0;
        while( true ) {
            const size_t nl = out.find( '\n', pos );
            if( nl == std::string::npos ) {
                lines.push_back( out.substr( pos ) );
                break;
            }
            lines.push_back( out.substr( pos, nl - pos ) );
            pos = nl + 1;
        }
        // out 以两个换行开头，前两项是空行；后面依次是标题 / 单次上下文 / 上下文累计 /
        // 用量 / [本次压缩(可选)] / [主动发言(可选)]。末尾两行有无都不影响前面几行的配色。
        const nc_color line_colors[] = { c_white, c_white, c_cyan, c_light_green, c_yellow,
                                         c_light_gray, c_yellow, c_yellow
                                       };
        for( size_t i = 0; i < lines.size() && i < 8; ++i ) {
            if( !lines[i].empty() ) {
                lines[i] = colorize( lines[i], line_colors[i] );
            }
        }
        out.clear();
        for( size_t i = 0; i < lines.size(); ++i ) {
            if( i > 0 ) {
                out += "\n";
            }
            out += lines[i];
        }
    }
    return out;
}

// 用量累加：对话回复与记忆压缩分别入账，压缩默认不计入对话那一栏
void ai_usage_accumulate( npc &who, int prompt, int completion, bool is_compress )
{
    ai_token_tally &tally = g_ai_token_tally[who.getID().get_value()];
    if( is_compress ) {
        tally.compress_tokens += prompt + completion;
        tally.compress_context_tokens += prompt;
        ++tally.compress_requests;
    } else {
        tally.tokens += prompt + completion;
        tally.context_tokens += prompt;
        ++tally.requests;
    }
}

// 主动发言独立 Token 统计（由 ai_proactive.cpp 完成时调用）
void ai_proactive_accumulate( int npc_id, int prompt, int completion )
{
    ai_token_tally &tally = g_ai_token_tally[npc_id];
    tally.proactive_tokens += prompt + completion;
    tally.proactive_context_tokens += prompt;
    ++tally.proactive_requests;
}

// AI 调试日志路径：首次调用时建立 ai_chat_logs 目录并生成 log_<时间戳>.txt，进程内复用同一文件
const std::string &ai_chat_log_path()
{
    static const std::string path = []() {
        const std::string dir = "ai_chat_logs";
        assure_dir_exist( dir );
        const std::time_t now = std::time( nullptr );
        std::tm tm{};
        localtime_s( &tm, &now );
        char buf[32];
        std::strftime( buf, sizeof( buf ), "%Y-%m-%d_%H-%M-%S", &tm );
        return dir + "/log_" + buf + ".txt";
    }();
    return path;
}


std::pair<size_t, size_t> ai_history_window()
{
    const size_t inject_rounds =
        static_cast<size_t>( std::max( 1, ai_cfg::get_int( ai_cfg::OPT_HISTORY_INJECT_ROUNDS ) ) );
    const size_t compress_rounds =
        static_cast<size_t>( std::max( 2, ai_cfg::get_int( ai_cfg::OPT_COMPRESS_INTERVAL ) ) );
    return { inject_rounds * 2, compress_rounds * 2 };
}


// 统一等待网络请求（对话主请求 / 润色 / 压缩 / 过程总结共用）：
//   - 50ms 轮询 network::process()，同时用 inp_mngr.get_input_event() 以 50ms 超时泵 SDL 事件，
//     取代原先的 pump_events() + sleep_for(300ms)：窗口保持响应，也不再多出最多 300ms 的轮询延迟；
//   - 收到 ESC（keyboard_char / keyboard_code 的 KEY_ESCAPE）立即 cancel_request() 并返回 cancelled；
//   - 不调用 input_context::handle_input，避免误触发 HELP_KEYBINDINGS 等动作；
//   - d_win 非空时在对话窗响应区标题行右侧显示「… 已等待 N 秒 · 按 ESC 取消」，
//     每 500ms 更新并重绘一次；退出（含异常）时 RAII 清空状态行并恢复输入超时。
// 调用方负责在完成后调用 network::release_request( id )，只释放本次请求的记录。
ai_wait_status ai_wait_request_with_esc( network::RequestId id,
        dialogue_window *d_win, const std::string &label )
{
    struct input_timeout_guard {
        input_timeout_guard() {
            inp_mngr.set_timeout( 50 );
        }
        ~input_timeout_guard() {
            inp_mngr.reset_timeout();
        }
    } timeout_guard;
    struct wait_status_guard {
        dialogue_window *win = nullptr;
        explicit wait_status_guard( dialogue_window *w ) : win( w ) {}
        ~wait_status_guard() {
            if( win != nullptr ) {
                dialogue_window_set_wait_status( "" );
                ui_manager::redraw();
            }
        }
    } status_guard( d_win );

    const auto start = std::chrono::steady_clock::now();
    long long last_tick_ms = -1000;   // 首次进入立即显示一次状态
    while( true ) {
        network::process();
        if( ai_emotion_pending_total() > 0 ) {
            ai_hooks::ai_emotion_pump_and_dispatch( d_win, character_id(), nullptr );
        }
        const network::RequestStatus st = network::get_status( id );
        if( st == network::RequestStatus::Completed ) {
            return ai_wait_status::completed;
        }
        if( st == network::RequestStatus::Failed ) {
            return ai_wait_status::failed;
        }
        const long long elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                         std::chrono::steady_clock::now() - start ).count();
        if( elapsed_ms - last_tick_ms >= 500 ) {
            last_tick_ms = elapsed_ms;
            if( d_win != nullptr ) {
                // 临时行显示在历史区末尾（紧接「你说：…」下方），整行宽度可用，不再截断
                const std::string status = string_format(
                    "（%s… 已等待 %.1f 秒 · 按 ESC 取消）", label.c_str(),
                    static_cast<double>( elapsed_ms ) / 1000.0 );
                dialogue_window_set_wait_status( status );
            }
            ui_manager::redraw();
        }
        const input_event evt = inp_mngr.get_input_event();
        if( ( evt.type == input_event_t::keyboard_char ||
              evt.type == input_event_t::keyboard_code ) &&
            evt.get_first_input() == KEY_ESCAPE ) {
            network::cancel_request( id );
            return ai_wait_status::cancelled;
        }
    }
}

// UTF-8 字符数（按首字节计数），用于日志里的「已收 N 字」
int ai_utf8_char_count( const std::string &s )
{
    int n = 0;
    for( const char c : s ) {
        if( ( static_cast<unsigned char>( c ) & 0xC0 ) != 0x80 ) {
            ++n;
        }
    }
    return n;
}

// 仅用于显示：裁掉末尾未闭合的不完整 UTF-8 序列（1–3 字节），避免乱码方框
static std::string ai_trim_incomplete_utf8_tail( const std::string &s )
{
    if( s.empty() ) {
        return s;
    }
    size_t i = s.size();
    size_t cont = 0;
    while( i > 0 && cont < 3 &&
           ( static_cast<unsigned char>( s[i - 1] ) & 0xC0 ) == 0x80 ) {
        --i;
        ++cont;
    }
    if( i == 0 ) {
        return s;
    }
    const unsigned char lead = static_cast<unsigned char>( s[i - 1] );
    size_t need = 0;
    if( ( lead & 0x80 ) == 0 ) {
        need = 1;
    } else if( ( lead & 0xE0 ) == 0xC0 ) {
        need = 2;
    } else if( ( lead & 0xF0 ) == 0xE0 ) {
        need = 3;
    } else if( ( lead & 0xF8 ) == 0xF0 ) {
        need = 4;
    } else {
        return s.substr( 0, i - 1 );
    }
    const size_t have = s.size() - ( i - 1 );
    if( have < need ) {
        return s.substr( 0, i - 1 );
    }
    return s;
}


static std::string ai_stream_error_text( const network::RequestResult &result )
{
    std::string detail = result.error_message;
    if( detail.empty() && !result.response_body.empty() ) {
        try {
            std::istringstream ss( result.response_body );
            TextJsonIn jsin( ss );
            TextJsonObject jo = jsin.get_object();
            jo.allow_omitted_members();
            if( jo.has_object( "error" ) ) {
                TextJsonObject err = jo.get_object( "error" );
                err.allow_omitted_members();
                if( err.has_string( "message" ) ) {
                    detail = err.get_string( "message" );
                }
            } else if( jo.has_string( "error" ) ) {
                detail = jo.get_string( "error" );
            } else if( jo.has_string( "message" ) ) {
                detail = jo.get_string( "message" );
            }
        } catch( ... ) {
            detail.clear();
        }
    }
    if( detail.empty() && !result.response_body.empty() ) {
        detail = result.response_body.substr( 0, 200 );
    }
    if( detail.empty() ) {
        detail = "未知错误";
    }
    if( result.http_code > 0 && result.http_code != 200 ) {
        return string_format( _( "AI请求失败（HTTP %d）：%s" ), result.http_code, detail.c_str() );
    }
    return string_format( _( "AI请求失败：%s" ), detail.c_str() );
}

// 流式请求等待：16ms 事件泵 + ESC 取消，实时把「思考字数 / 可见正文 / 首字耗时」
// 显示在对话窗临时状态行（不暴露任何思考正文）。
// 正常 Completed 时故意保留状态行，由调用方 add_to_history 后再清空（避免闪空）；
// 取消 / 失败 / 异常出口由 RAII 清空。
static ai_wait_status ai_wait_stream_with_esc( network::RequestId id,
        dialogue_window *d_win = nullptr, const std::string &label = "",
        const std::string &portrait_key = "", int *last_applied_slot = nullptr,
        const npc *who = nullptr )
{
    struct input_timeout_guard {
        input_timeout_guard() {
            inp_mngr.set_timeout( 16 );
        }
        ~input_timeout_guard() {
            inp_mngr.reset_timeout();
        }
    } timeout_guard;
    struct wait_status_guard {
        dialogue_window *win = nullptr;
        bool keep = false;
        explicit wait_status_guard( dialogue_window *w ) : win( w ) {}
        ~wait_status_guard() {
            if( win != nullptr && !keep ) {
                dialogue_window_set_wait_status( "" );
                ui_manager::redraw();
            }
        }
    } status_guard( d_win );

    const auto start = std::chrono::steady_clock::now();
    auto last_redraw = std::chrono::steady_clock::time_point{};
    std::string last_expr_label;   // 本次等待内已应用的表情标签，避免重复切图
    size_t last_content_bytes = static_cast<size_t>( -1 );
    size_t last_reasoning_bytes = static_cast<size_t>( -1 );
    long long last_tick = -1;

    while( true ) {
        network::process();
        if( ai_emotion_pending_total() > 0 ) {
            ai_hooks::ai_emotion_pump_and_dispatch(
                d_win, who != nullptr ? who->getID() : character_id(), nullptr );
        }
        const network::RequestStatus st = network::get_status( id );
        if( st == network::RequestStatus::Completed ) {
            // 保留状态行，调用方写入历史后再清（R12 防闪空）
            status_guard.keep = true;
            return ai_wait_status::completed;
        }
        if( st == network::RequestStatus::Failed ) {
            return ai_wait_status::failed;
        }
        network::StreamProgress prog;
        const bool has_prog = network::get_stream_progress( id, prog );
        // AI 情绪标签实时变脸：首字出现前/同时命中首行标签即切图；收尾标签到达后切到落点情绪
        // （收尾与首行相同时 last_expr_label 去重，不重复切图）
        const std::string &active_expr = !prog.tail_expression_name.empty()
                                         ? prog.tail_expression_name : prog.expression_name;
        if( d_win != nullptr && has_prog && !portrait_key.empty() &&
            last_applied_slot != nullptr && !active_expr.empty() ) {
            if( active_expr != last_expr_label ) {
                last_expr_label = active_expr;
                ai_apply_expression_image( *d_win, portrait_key, active_expr,
                                           *last_applied_slot, who );
            }
        }
        const auto now = std::chrono::steady_clock::now();
        const long long elapsed_ms = has_prog ? prog.elapsed_ms :
            std::chrono::duration_cast<std::chrono::milliseconds>( now - start ).count();
        const bool has_content = has_prog && prog.content_chars > 0;
        // 计时跳动：等待态 0.1s 一跳；已有正文后 1s 心跳
        const long long tick = has_content ? elapsed_ms / 1000 : elapsed_ms / 100;
        const size_t cur_content_bytes = has_prog ? prog.content_bytes : 0;
        const size_t cur_reasoning_bytes = has_prog ? prog.reasoning_bytes : 0;
        const bool changed = cur_content_bytes != last_content_bytes ||
                             cur_reasoning_bytes != last_reasoning_bytes ||
                             tick != last_tick;
        const long long since_redraw = std::chrono::duration_cast<std::chrono::milliseconds>(
                                           now - last_redraw ).count();
        if( changed && since_redraw >= 33 ) {
            last_redraw = now;
            last_content_bytes = cur_content_bytes;
            last_reasoning_bytes = cur_reasoning_bytes;
            last_tick = tick;
            if( d_win != nullptr && has_prog ) {
                std::string status;
                if( !has_content ) {
                    if( prog.reasoning_chars > 0 ) {
                        status = string_format(
                            _( "（%s 正在思考… 已 %.1fs · 思考 %d 字 · 按 ESC 取消）" ),
                            label.c_str(),
                            static_cast<double>( elapsed_ms ) / 1000.0,
                            prog.reasoning_chars );
                    } else {
                        status = string_format(
                            _( "（正在等待 %s 回复… 已 %.1fs · 按 ESC 取消）" ),
                            label.c_str(),
                            static_cast<double>( elapsed_ms ) / 1000.0 );
                    }
                } else {
                    const std::string shown = ai_trim_incomplete_utf8_tail( prog.content );
                    const double mark_s = static_cast<double>(
                        prog.first_content_ms >= 0 ? prog.first_content_ms : elapsed_ms ) / 1000.0;
                    if( prog.reasoning_chars > 0 ) {
                        status = string_format(
                            _( "%s：%s（思考 %.1fs · 已生成 %d 字 · 按 ESC 取消）" ),
                            label.c_str(), shown.c_str(), mark_s, prog.content_chars );
                    } else {
                        status = string_format(
                            _( "%s：%s（首字 %.1fs · 已生成 %d 字 · 按 ESC 取消）" ),
                            label.c_str(), shown.c_str(), mark_s, prog.content_chars );
                    }
                }
                dialogue_window_set_wait_status( status );
            }
            ui_manager::redraw();
        }
        const input_event evt = inp_mngr.get_input_event();
        if( ( evt.type == input_event_t::keyboard_char ||
              evt.type == input_event_t::keyboard_code ) &&
            evt.get_first_input() == KEY_ESCAPE ) {
            network::cancel_request( id );
            return ai_wait_status::cancelled;
        }
    }
}


std::string ai_strip_think_tags( const std::string &raw )
{
    std::string out = raw;
    for( ;; ) {
        const std::size_t start = out.find( "<think>" );
        if( start == std::string::npos ) {
            break;
        }
        const std::size_t end = out.find( "</think>", start );
        if( end == std::string::npos ) {
            out.erase( start );
            break;
        }
        out.erase( start, end + 8 - start );
    }
    return out;
}


// 供自由对话栈内安全判定 NPC 是否已处于不可继续交谈的敌对/胁迫状态（与原生 FLEE_TEMP 退避区分）
static bool ai_chat_npc_hard_blocked( const npc &who )
{
    const npc_attitude att = who.get_attitude();
    return who.is_enemy() || att == NPCATT_MUG || att == NPCATT_WAIT_FOR_LEAVE;
}

void do_free_chat( dialogue &d, dialogue_window &d_win )
{
    npc *who = d.actor( true )->get_npc();
    if( who == nullptr ) {
        return;
    }
    if( ai_chat_npc_hard_blocked( *who ) ) {
        const npc_attitude att = who->get_attitude();
        const std::string tip = ( att == NPCATT_FLEE_TEMP || att == NPCATT_FLEE ) ?
            string_format( "%s 正畏惧地避开你（暂时逃离期间无法搭话）。", who->get_name() ) :
            string_format( "%s 已经与你敌对，拒绝自由交谈。", who->get_name() );
        d_win.add_to_history( tip, c_light_red );
        add_msg( m_bad, "%s", tip );
        return;
    }
    // 取消本次请求后回到输入循环，方便玩家立即改写重发；输入框再按 ESC 才退出。
    while( true ) {
        if( ai_chat_npc_hard_blocked( *who ) ) {
            d_win.add_to_history( string_format( "（%s 已转为敌对，自由对话结束）", who->get_name() ),
                                  c_light_red );
            ui_manager::redraw();
            return;
        }
        // 输入循环入口驱动一次后台情绪裁判结算并派发通知（主线程）；
        // 若本轮结算刚好触发翻脸，pump 已写出统一旁白并置位 close_requested_early，
        // 这里立即安全结束自由对话，避免让玩家在已翻脸的 NPC 身上再白输入一轮。
        bool close_requested_early = false;
        ai_hooks::ai_emotion_pump_and_dispatch( &d_win, who->getID(), &close_requested_early );
        if( close_requested_early ) {
            ui_manager::redraw();
            return;
        }

        string_input_popup popup;
        popup.title( _( "自由对话：输入你想说的话" ) )
        .width( 40 )
        .max_length( 500 );

        // RAII 超时保护：输入框设置 100ms 轮询超时让打字期间也能推进后台情绪评估，析构恢复默认超时
        struct popup_timeout_guard {
            input_context &ctx;
            explicit popup_timeout_guard( input_context &c ) : ctx( c ) {
                ctx.set_timeout( 100 );
            }
            ~popup_timeout_guard() {
                ctx.reset_timeout();
            }
        } timeout_guard( popup.context() );

        bool close_requested = false;
        const std::function<void()> idle_cb = [&]() {
            bool should_close = false;
            ai_hooks::ai_emotion_pump_and_dispatch( &d_win, who->getID(), &should_close );
            if( should_close || ai_chat_npc_hard_blocked( *who ) ) {
                close_requested = true;
                popup.cancel();
            }
            ui_manager::invalidate_all_ui_adaptors();
        };
        popup.query( true, false, idle_cb );
        if( close_requested ) {
            d_win.add_to_history( string_format( "（%s 已与你翻脸，本次自由对话结束）", who->get_name() ),
                                  c_light_red );
            ui_manager::redraw();
            return;
        }
        std::string player_input = popup.text();
        if( player_input.empty() ) {
            ai_hooks::ai_emotion_pump_and_dispatch( &d_win, who->getID(), nullptr );
            const int pending = ai_emotion_pending_count( who->getID() );
            if( pending > 0 ) {
                d_win.add_to_history(
                    string_format( _( "（仍有 %d 条情绪评估在后台进行，完成后将自动结算）" ), pending ),
                    c_light_gray );
                ui_manager::redraw();
            }
            return;
        }
        d_win.add_to_history( string_format( _( "你说：%s" ), player_input ),
                              _( "You" ), c_light_blue );
        // 先把「你说：…」与随后的等待状态行画上屏，避免等待期间停在提交前的画面
        ui_manager::redraw();
        const auto clear_wait_status = [&]() {
            dialogue_window_set_wait_status( "" );
            ui_manager::redraw();
        };

        // 基础规则（具体数据全由下方快照提供）；不走 fill_prompt 是为了不牵连它按位置填 %s 的其他调用
        // 6 个占位符，按出现顺序填：NPC 名、玩家名 / NPC 名、玩家名 / 玩家名、NPC 名
        const std::string npc_name = who->get_name();
        const std::string player_name = get_player_character().get_name();
        // 立绘 key 与开场一致（portrait_id 优先，否则显示名）；本轮已应用的表情槽，防重复切图
        const std::string portrait_key = who->ai.portrait_id.empty() ? npc_name : who->ai.portrait_id;
        int last_applied_slot = -1;
        std::string system_prompt = string_format( free_chat_prompt,
                                   npc_name, player_name,     // 你是谁：我是谁、对面是谁
                                   npc_name, player_name,     // 核心规则：以谁的身份、对谁的态度
                                   player_name, npc_name );   // 核心规则：谁提出要求、用谁的口吻
        // 自由对话人设：优先专用提示词，其次 NPC 的 AI 人设（空串/新版与旧版默认润色模板都不算人设）
        if( !who->ai.ai_free_chat_prompt.empty() ) {
            system_prompt += "\n# 人物设定（务必遵循）\n" + who->ai.ai_free_chat_prompt + "\n";
        } else if( !ai_is_default_polish_template( who->ai.ai_prompt ) ) {
            system_prompt += "\n# 你的专属设定（务必遵循）\n" + who->ai.ai_prompt + "\n";
        }
        // 职业背景自述（job_description 是人设来源；无职业或空描述时不注入，避免"无职业/我在闲逛"式空话）。
        // 有玩家自定义人设时不再拼原版职业背景，避免两套身份设定冲突。
        if( !ai_npc_has_custom_persona( *who ) && who->myclass.is_valid() ) {
            const std::string cls_id = who->myclass.str();
            if( cls_id != "NC_NONE" && cls_id != "NC_NONE_HARDENED" ) {
                const std::string job_desc = who->myclass->get_job_description();
                if( !job_desc.empty() ) {
                    system_prompt += "\n# 你的背景\n- " + job_desc + "\n";
                }
            }
        }
        // AI 情绪标签驱动：仅当模式开启且该角色有表情标签时注入候选列表
        system_prompt += ai_expression_prompt_section( portrait_key );

        // 本次与该 NPC 的多轮对话上下文；挂在 NPC 对象上，随存档持久化（退出重进、读档均保留）
        std::vector<std::pair<std::string, std::string>> &hist = who->ai.ai_chat_history;

        // 后台自动压缩互斥：同一 NPC 若还有未落盘的后台压缩，先等它完成（可按 ESC 取消），
        // 避免读到的 _summary.txt / 游标与后台写回互相覆盖。
        if( ai_bg_has_task_for_npc( *who ) ) {
            if( ai_wait_bg_task_for_npc( *who, &d_win ) == ai_bg_wait_result::cancelled ) {
                d_win.add_to_history( _( "（已取消上次记忆整理，记忆文件未改动）" ),
                                      c_light_gray );
                ui_manager::redraw();
            }
        }

        // 玩家可编辑的记忆文件优先：文件存在则以其内容作为本次历史（编辑即时生效）。
        // 注意：文件为空（只剩注释头）是玩家「清空记忆」的表达，必须照样覆盖内存，
        // 否则改文件不生效。代价是读档后第一次进对话时，存档里的旧历史会被清掉——
        // 这是预期行为，记忆文件就是唯一真相源，可编辑性优先于「读档不丢历史」。
        bool memory_cleared = false;
        if( std::optional<std::vector<std::pair<std::string, std::string>>> from_file =
                ai_memory_load( *who ) ) {
            hist = std::move( *from_file );
            memory_cleared = hist.empty();
            if( memory_cleared ) {
                // 玩家主动清空外置记忆文件：同步清空表情历史，避免引用已被遗忘轮次的表情
                who->ai.ai_expression_history.clear();
            }
        }
        // 文件头游标/计数同步进内存：保证每轮写回时头不被存档旧值覆盖
        {
            const ai_memory_meta dmeta = ai_memory_meta_load( *who );
            if( dmeta.has_header ) {
                who->ai.ai_chat_cursor = std::min( dmeta.cursor, hist.size() );
            }
        }

        // 记录记忆文件此刻的 mtime：回复后写回前用它判断玩家是否在请求期间改过文件
        const std::filesystem::path mem_path = ai_memory_file( *who );
        ai_file_stamp( mem_path );

        // 摘要文件优先：玩家外置编辑摘要后即时生效（与历史文件同理）。
        // 必须放在 build_scene_snapshot 之前：快照里的「距上次对话」等按文件内容计算
        if( std::optional<ai_summary_block> blk = ai_summary_load( *who ) ) {
            if( blk->has_sections ) {
                who->ai.ai_chat_slots = std::move( blk->slots );
            } else {
                // 摘要文件存在但无内容：玩家清空记忆
                who->ai.ai_chat_slots.clear();
            }
        }

        // 过程总结自动触发：本场首条自由对话请求前检查一次（误按 F 立即退出不会走到这里），
        // 后续轮次由 g_ai_journal_auto_checked 直接跳过。必须在读取近期经历摘要之前完成。
        if( !ai_journal_is_auto_checked() ) {
            ai_journal_mark_auto_checked();
            if( ai_journal_auto_check( *who, &d_win ) ) {
                // 开场自动过程总结被 ESC 取消：不推进游标，退回输入循环让玩家重发
                d_win.add_to_history( _( "（已取消过程总结，未写入记录）" ), c_light_gray );
                ui_manager::redraw();
                continue;
            }
        }

        // 动态段与静态 system 分开拼：动态内容（场景/见闻/状态）每轮都在变，
        // 若留在 system 里会让整个前缀逐字节不同，缓存只能命中到动态段之前。
        // 改为作为历史末尾的一条 system 消息注入，静态 system 才能稳定命中缓存（2026-12-09）。
        std::string dynamic_prompt;

        // 过程总结日志注入 + 「# 近期见闻」去重联动：
        // 自动检查完成后再实时读一次 _journal.txt，拿到刚写入的最新游标；
        // 仅当本轮实际注入了「# 近期经历摘要」且游标 > 0 时，才把游标传给快照，
        // 让 # 近期见闻 只保留游标之后的即时消息；未配置或日志为空时传 0，行为与原样一致。
        // 摘要单条目标 100–180 字（+块头约 45 字），3 条约 700 字，注入上限收紧到 800 字匹配预期。
        const int now_turn = to_turn<int>( calendar::turn );
        const std::string journal_recent = ai_journal_recent_text( *who, 3, 800, now_turn );
        int journal_covered_turn = 0;
        if( !journal_recent.empty() ) {
            const ai_journal_load_result jlr = ai_journal_load_ex( *who );
            if( jlr.status == ai_journal_load_status::ok ) {
                const int last_sampled = jlr.file.last_sampled_turn;
                // 回档保护：effective_covered_turn 不超过 now_turn，且仅当存在回合不晚于
                // now_turn 的有效注入块时才生效（0/0 手改块按全噪声推进语义仍可用游标）。
                bool has_valid_covered = false;
                for( const ai_journal_entry &e : jlr.file.entries ) {
                    if( ( e.start_turn > 0 || e.end_turn > 0 ) && e.end_turn > 0 &&
                            e.end_turn <= now_turn ) {
                        has_valid_covered = true;
                        break;
                    }
                }
                if( last_sampled > 0 && ( has_valid_covered || last_sampled <= now_turn ) ) {
                    journal_covered_turn = std::min( last_sampled, now_turn );
                }
            }
        }
        // 快照基线字段在 build_scene_snapshot 内会被就地刷新；若本轮请求被 ESC 取消、
        // 请求失败或回复为空（均不写入历史），回滚到请求前值，让「与上次交谈时相比」的
        // 基线只在对话真正写入历史后推进；否则取消/失败轮后下一轮会把未完成请求的快照
        // 当成「上次」，还会丢掉这段时间里玩家真实的状态变化。
        const std::string saved_last_weather = who->ai.ai_last_weather;
        const std::string saved_last_temp = who->ai.ai_last_temp;
        const std::string saved_last_region = who->ai.ai_last_region;
        const std::string saved_last_town = who->ai.ai_last_town;
        const std::string saved_last_worn = who->ai.ai_last_worn;
        const std::string saved_last_player_worn = who->ai.ai_last_player_worn;
        const int saved_last_pain = who->ai.ai_last_pain;
        const int saved_last_hp = who->ai.ai_last_hp;
        const int saved_last_wounded_parts = who->ai.ai_last_wounded_parts;
        const int saved_last_player_pain = who->ai.ai_last_player_pain;
        const int saved_last_player_hp = who->ai.ai_last_player_hp;
        const int saved_last_player_wounded_parts = who->ai.ai_last_player_wounded_parts;
        const int saved_last_scene_turn = who->ai.ai_last_scene_turn;
        const auto restore_scene_baseline = [&]() {
            who->ai.ai_last_weather = saved_last_weather;
            who->ai.ai_last_temp = saved_last_temp;
            who->ai.ai_last_region = saved_last_region;
            who->ai.ai_last_town = saved_last_town;
            who->ai.ai_last_worn = saved_last_worn;
            who->ai.ai_last_player_worn = saved_last_player_worn;
            who->ai.ai_last_pain = saved_last_pain;
            who->ai.ai_last_hp = saved_last_hp;
            who->ai.ai_last_wounded_parts = saved_last_wounded_parts;
            who->ai.ai_last_player_pain = saved_last_player_pain;
            who->ai.ai_last_player_hp = saved_last_player_hp;
            who->ai.ai_last_player_wounded_parts = saved_last_player_wounded_parts;
            who->ai.ai_last_scene_turn = saved_last_scene_turn;
        };

        // 省略主语的短追问（如问完「橙子有什么营养」后紧接「具体有多少含量？」）：
        // 本句不含任何事物名，光靠本句检索不到百科；回退到最近 1~2 条玩家发言重查，命中即止。
        const auto is_follow_up_input = []( const std::string &s ) -> bool {
            static const std::vector<std::string> clues = {
                "具体", "多少", "含量", "价格", "钱", "值", "它", "这个", "那个",
                "营养", "毒素", "成分", "危险"
            };
            for( const std::string &c : clues ) {
                if( s.find( c ) != std::string::npos ) {
                    return true;
                }
            }
            return false;
        };
        std::vector<std::string> backtrack_inputs;
        if( is_follow_up_input( player_input ) ) {
            for( size_t i = hist.size(); i > 0 && backtrack_inputs.size() < 2; ) {
                --i;
                if( hist[i].first != "user" ) {
                    continue;
                }
                const std::string &s = hist[i].second;
                if( s.rfind( "[第", 0 ) != 0 ) {
                    continue;   // 旧格式（无时间戳）即将被丢弃，不拿来回溯
                }
                const size_t close = s.find( ']' );
                const std::string text = ai_trim( s.substr( close == std::string::npos ? 0 : close + 1 ) );
                if( !text.empty() ) {
                    backtrack_inputs.push_back( text );
                }
            }
        }
        // 三个可回溯的检索先算出来：「你了解的相关事物」命中的物品 itype 传给
        // 「最近吃过的食物」去重（同一食物不再重复输出描述、营养和价格）
        std::string game_facts;
        std::string equipped_details;
        std::string eaten_npc;
        std::string eaten_player;
        std::string creature_details;
        const auto run_input_lookups = [&]( const std::string &in ) {
            std::set<const itype *> equipped_types;
            equipped_details = lookup_equipped_details( in, *who, &equipped_types );
            std::set<const itype *> matched_types;
            game_facts = lookup_game_facts( in, &matched_types, &equipped_types );
            matched_types.insert( equipped_types.begin(), equipped_types.end() );
            eaten_npc = lookup_eaten_details( in, *who, "你自己", true, &matched_types );
            eaten_player = lookup_eaten_details( in, get_player_character(),
                                                 get_player_character().get_name() );
            creature_details = lookup_creature_details( in, *who, "你自己" );
        };
        run_input_lookups( player_input );
        if( game_facts.empty() && equipped_details.empty() && eaten_npc.empty() &&
            eaten_player.empty() && creature_details.empty() && !backtrack_inputs.empty() ) {
            for( const std::string &fb : backtrack_inputs ) {
                run_input_lookups( fb );
                if( !game_facts.empty() || !equipped_details.empty() || !eaten_npc.empty() ||
                    !eaten_player.empty() || !creature_details.empty() ) {
                    break;
                }
            }
        }

        // 动态段按「慢变在前 → 每轮变化在后」重排，最大化前缀缓存命中：
        // # 长期摘要 → # 近期经历摘要 → 场景快照 → 按需 lookup_* → 物品状态标签释义 → # 你刚才主动说过 → # 近期表情记录
        // 分层长期记忆注入（无实质内容则不注入）：最慢变，放最前
        if( ai_slots_has_content( who->ai.ai_chat_slots ) ) {
            dynamic_prompt += "\n# 长期摘要（结构化，较早发生，供回忆）\n" + who->ai.ai_chat_slots + "\n";
        }

        // 近期经历摘要（过程总结）：与长期摘要同层，为空则整段不输出
        if( !journal_recent.empty() ) {
            dynamic_prompt += "\n# 近期经历摘要（玩家近期的客观过程记录）\n" + journal_recent + "\n";
            dynamic_prompt += "（以上为玩家近期的客观经历，聊到相关话题或气氛合适时可顺口带出一句，不必刻意找话题或专门追问。）\n";
        }

        // 注入当前场景快照（时间/天气/周围生物/地形/地面物品/NPC与玩家状态等），避免 AI 编造
        dynamic_prompt += build_scene_snapshot( *who, player_input, journal_covered_turn );

        // 按玩家提到的物品从游戏数据补真实描述，减少编造
        dynamic_prompt += game_facts;
        // 点名提到的穿戴 / 手持 / 脚下物品：优先给完整描述与内含护甲/附件
        dynamic_prompt += equipped_details;
        // 玩家问「怎么做 / 材料 / 配方」时，另起一段给制作信息（与「是什么」分开）
        dynamic_prompt += lookup_crafting_facts( player_input );
        // 玩家提到的技能/特性/专长，按需补详情（NPC 两侧都查；玩家侧泛指展开时只列非 0 级技能）
        dynamic_prompt += lookup_character_details( player_input, *who, false, "你自己" );
        dynamic_prompt += lookup_character_details( player_input, get_player_character(), true,
                           get_player_character().get_name() );
        // 玩家问起穿着时按主语分流展开：仅展开被指名的一方（双方均未明确时默认仅 NPC），
        // 避免「你身上的衣服」把 zhao 明细整块带出。NPC 侧逐件附描述，玩家侧只列名字且过滤贴身内层。
        // emitted_desc_keys 采集明细中实际打印过描述的条目，供 # 提及装备说明 跨块去重。
        ai_worn_detail_ctx worn_detail_ctx;
        ai_worn_detail_targets( player_input, worn_detail_ctx.show_npc, worn_detail_ctx.show_player );
        if( worn_detail_ctx.show_npc ) {
            const std::string npc_detail = lookup_worn_details( player_input, *who, "你自己", true,
                                               0, true, &worn_detail_ctx.emitted_desc_keys );
            dynamic_prompt += npc_detail;
            worn_detail_ctx.triggered |= !npc_detail.empty();
        }
        if( worn_detail_ctx.show_player ) {
            const std::string player_detail = lookup_worn_details( player_input, get_player_character(),
                                               get_player_character().get_name(), false, 1,
                                               INCLUDE_PLAYER_INNER_IN_DETAIL,
                                               &worn_detail_ctx.emitted_desc_keys );
            dynamic_prompt += player_detail;
            worn_detail_ctx.triggered |= !player_detail.empty();
        }
        // 玩家问起吃喝时，从近期消息还原最近吃的东西；NPC 侧附描述与口感，玩家侧只列名字
        dynamic_prompt += eaten_npc;
        dynamic_prompt += eaten_player;
        // 随身物品明细（背包本体，不含穿着/手持）
        dynamic_prompt += lookup_carry_details( player_input, *who, "你自己", true );
        dynamic_prompt += lookup_carry_details( player_input, get_player_character(),
                           get_player_character().get_name() );
        // 状态效果说明（泛指「怎么了」或点名效果）
        dynamic_prompt += lookup_effect_details( player_input, *who, "你自己", true );
        dynamic_prompt += lookup_effect_details( player_input, get_player_character(),
                           get_player_character().get_name() );
        // 指着现场生物提问时，补该生物的数据库描述
        dynamic_prompt += creature_details;

        // 物品状态标签（陈旧/热腾腾等）的释义：整个动态段只附一次，
        // 放在所有 lookup_* 展开之后，扫描范围覆盖前面全部含物品/食物标签的动态文本
        dynamic_prompt += food_status_tag_notes( dynamic_prompt );

        // 关键词触发装备描述注入：仅按本轮 [user] 原文命中，按需补装备结构与材质说明；
        // 本轮 0 命中且命中追问词时，从 history 取紧邻上一条 user 消息无状态复跑一次匹配。
        dynamic_prompt += ai_equipment_desc_for_input( player_input, *who,
                           ai_recent_prev_user_input( *who ), worn_detail_ctx );

        // 主动发言衔接：仅内存瞬态缓冲（最多 3 条、30 游戏分钟过期），不写入正式历史/记忆文件；
        // 最易变，放在动态段最末
        const std::string proactive_recent = ai_proactive_recent_context( *who );
        if( !proactive_recent.empty() ) {
            dynamic_prompt += "\n# 你刚才主动说过（仅供参考衔接，未写入正式记录）\n" +
                              proactive_recent + "\n";
        }
        // 近期表情历史：每轮可能变化，放在动态段最末（紧贴本轮 user），不进静态 system 保持前缀缓存稳定
        dynamic_prompt += ai_expression_history_section( *who );

        // 此刻情绪与关系倾向：每轮可能变化，追加在动态段末尾（历史消息之后的动态 system 消息），
        // 绝不进入静态 system_prompt，保证前缀缓存命中；状态文件读取失败或来自未来时不注入
        if( ai_cfg::get_bool( ai_cfg::OPT_EMOTION_ENABLED ) ) {
            const ai_emotion_load_result elr = ai_emotion_load_via_path( ai_emotion_path( *who ) );
            if( elr.status == ai_emotion_load_status::ok ) {
                const std::string emo_sec = ai_emotion_format_prompt_section(
                    elr.state, who->op_of_u, who->personality,
                    to_turn<int>( calendar::turn ), false );
                if( !emo_sec.empty() ) {
                    dynamic_prompt += "\n" + emo_sec;
                }
            }
        }

        // 旧格式历史（无「[第N日 HH:MM]」前缀）时间不可知，会把旧对话误当刚刚发生，丢弃
        // 丢弃条数记下来写进日志，否则「读档 N 条」与「注入 4 / 共 M 条」之间看不出中间少了什么
        size_t legacy_dropped = 0;
        {
            std::vector<std::pair<std::string, std::string>> kept;
            for( size_t i = 0; i < hist.size(); ++i ) {
                if( hist[i].first == "user" && hist[i].second.rfind( "[第", 0 ) != 0 ) {
                    if( i + 1 < hist.size() && hist[i + 1].first == "assistant" ) {
                        ++i; // 一并跳过配对的 assistant 回复
                    }
                    continue;
                }
                kept.push_back( hist[i] );
            }
            legacy_dropped = hist.size() - kept.size();
            hist = std::move( kept );
        }

        // 文件存在但一条对话行都没有：按玩家清空处理。写进日志，免得
        // 「读档恢复 6 条 → 注入 0 条」看起来像丢数据，实际是清空生效了。
        if( memory_cleared ) {
            std::ofstream log( ai_chat_log_path(), std::ios::app );
            if( log.is_open() ) {
                log << "[记忆] 记忆文件无对话行，按玩家清空处理，本轮历史 0 条\n";
            }
        }

        std::string user_prompt = "玩家说：" + player_input;

        // 注入窗口：起点不得早于压缩游标。
        // 游标之前的原文已经并入摘要，再注入一遍就是同一段内容出现两次（既在摘要里又在原文里）。
        // 起点取 max(游标, 尾部 N 条)，三种情形都自洽：
        //   刚压完（游标 = 末尾）→ 注入 0 条，只剩摘要，即 compact 状态；
        //   之后每轮累积新对话，直到触及「历史注入轮数」上限；
        //   压缩滞后（游标落后于尾部窗口）→ 仍按上限取，不会把更早的已压缩内容带回来。
        const size_t history_inject_msgs = ai_history_window().first;
        const size_t win_start = hist.size() > history_inject_msgs
                                 ? hist.size() - history_inject_msgs : 0;
        const size_t inject_start = std::min( std::max( win_start, who->ai.ai_chat_cursor ),
                                              hist.size() );
        std::vector<std::pair<std::string, std::string>> hist_inject(
            hist.begin() + inject_start, hist.end() );
        // 动态段放在历史末尾、玩家输入之前，作为一条独立的 system 消息。
        // 它每轮都变，只让这一条未命中，不拖累前面纯静态的 system 前缀。
        const size_t inject_hist_count = hist_inject.size();
        if( !dynamic_prompt.empty() ) {
            hist_inject.push_back( { "system", dynamic_prompt } );
        }

        // assistant 条目补上时间戳，和 user 条目一致，模型才能判断「那句回复是什么时候说的」。
        // 只改注入副本：hist 与记忆文件保持原格式（assistant 裸文本），压缩 batch 也不受影响。
        // 时间戳取配对 user 的那条；窗口若从 assistant 截断则沿用更早一条，实在没有则用当前时刻。
        std::string carried_stamp = ai_time_stamp( calendar::turn );
        for( size_t i = 0; i < hist_inject.size(); ++i ) {
            if( hist_inject[i].first == "user" ) {
                const std::string &s = hist_inject[i].second;
                if( s.rfind( "[第", 0 ) == 0 ) {
                    const size_t close = s.find( ']' );
                    if( close != std::string::npos ) {
                        carried_stamp = s.substr( 0, close + 1 ) + " ";
                    }
                }
            } else if( hist_inject[i].first == "assistant" &&
                       hist_inject[i].second.rfind( "[第", 0 ) != 0 ) {
                hist_inject[i].second = carried_stamp + hist_inject[i].second;
            }
        }

        // 调试：把本轮注入内容写到游戏工作目录的 ai_chat_debug.log（不含密钥），方便核对 AI 实际收到什么
        {
            std::ofstream log( ai_chat_log_path(), std::ios::app );
            if( log.is_open() ) {
                const std::chrono::system_clock::time_point now_tp =
                    std::chrono::system_clock::now();
                const std::time_t now_tt = std::chrono::system_clock::to_time_t( now_tp );
                std::tm now_tm{};
                localtime_s( &now_tm, &now_tt );
                char now_buf[32];
                std::strftime( now_buf, sizeof( now_buf ), "%Y-%m-%d %H:%M:%S", &now_tm );
                log << "\n==================== 对话请求 " << now_buf
                    << " ====================\n";
                log << "[API] " << ai_cfg::get_string( ai_cfg::OPT_API_URL )
                    << " | [model] " << ai_cfg::get_string( ai_cfg::OPT_TEXT_MODEL ) << "\n";
                log << "[system]\n";
                {
                    size_t pos = 0;
                    while( pos < system_prompt.size() ) {
                        const size_t nl = system_prompt.find( '\n', pos );
                        const std::string line = system_prompt.substr(
                                                     pos, nl == std::string::npos ? std::string::npos : nl - pos );
                        log << line << "\n";
                        if( nl == std::string::npos ) {
                            break;
                        }
                        pos = nl + 1;
                    }
                }
                // 动态段单独打印，方便核对它是否已从静态 system 里剥离
                if( !dynamic_prompt.empty() ) {
                    log << "[dynamic]\n" << dynamic_prompt << "\n";
                }
                log << string_format( "[history 注入 %d 条（起点 %d，游标 %d，共 %d 条）]\n",
                                      static_cast<int>( inject_hist_count ),
                                      static_cast<int>( inject_start ),
                                      static_cast<int>( who->ai.ai_chat_cursor ),
                                      static_cast<int>( hist.size() ) );
                if( legacy_dropped > 0 ) {
                    log << "[历史清理] 旧格式无时间前缀，丢弃 " << legacy_dropped
                        << " 条，保留 " << hist.size() << " 条\n";
                }
                // 列出实际注入的内容。hist 可能多于注入窗口（压缩失败时累积），
                // 列出全部会让人以为模型看到了没送进去的条目；动态段已单独打印，这里跳过
                for( size_t i = 0; i < inject_hist_count; ++i ) {
                    log << hist_inject[i].first << ": " << hist_inject[i].second << "\n";
                }
                log << "[user] " << player_input << "\n";
            }
        }

        network::RequestConfig cfg;
        cfg.stream = true;
        cfg.stream_include_usage = true;
        cfg.max_tokens = -1;   // 默认不传 max_tokens，避免思考模型饿死正文
        // 本轮回复序号：在发起流式请求前递增，保证上一轮裁判晚回时能判为过期
        const int turn_seq = ai_emotion_begin_reply_turn( who->getID() );
        network::RequestId req_id =
            network::start_pollinations_request( system_prompt, hist_inject, user_prompt, cfg );

        std::string reply;
        std::string expression_label;   // 本轮最终落点表情（尾行优先，供切图/角标；不进正文/历史/记忆）
        std::string head_expression_label;   // 首行表情标签（仅调试日志用）
        std::string tail_expression_label;   // 尾行表情标签（仅调试日志用；空表示模型未输出尾行标签）
        // 本轮原始回复里是否确实解析出了 [[表情:...]] 标签（本轮局部变量，逐轮重置；
        // 最终入队给情绪裁判的 tag_slot 只认本轮输出，绝不拿屏幕残留/上一轮槽顶替）
        bool turn_tag_emitted = false;
        std::string usage_plain;   // 无色版本进日志；上色版本只在送进对话窗口时替换
        int t_prompt = 0;
        int t_completion = 0;
        int t_hit = -1;
        int t_miss = -1;
        bool usage_has_data = true;   // 非流式保持旧行为；流式无 usage 时置 false
        const ai_wait_status main_wait =
            ai_wait_stream_with_esc( req_id, &d_win, who->disp_name(),
                                     portrait_key, &last_applied_slot, who );
        if( main_wait == ai_wait_status::completed ) {
            const network::RequestResult result = network::get_result( req_id );
            if( result.is_stream ) {
                if( result.http_code != 200 ) {
                    {
                        std::ofstream log( ai_chat_log_path(), std::ios::app );
                        if( log.is_open() ) {
                            log << "[http " << result.http_code << "] 请求失败 "
                                << ai_elapsed_text( result.elapsed_ms );
                            if( !result.error_message.empty() ) {
                                log << "：" << result.error_message;
                            }
                            log << "\n";
                        }
                    }
                    add_msg( m_bad, ai_stream_error_text( result ) );
                    network::release_request( req_id );
                    restore_scene_baseline();
                    clear_wait_status();
                    return;
                }
                if( !result.saw_done && result.finish_reason.empty() ) {
                    // 静默断流：没有 [DONE] 也没有 finish_reason，半截内容一律丢弃
                    {
                        std::ofstream log( ai_chat_log_path(), std::ios::app );
                        if( log.is_open() ) {
                            // 用 string_format 而非 stream << int：全局 locale 会给数字加千分位
                            log << string_format(
                                "[流式中断] 已收 %d 字（无 [DONE] 且无 finish_reason）\n",
                                ai_utf8_char_count( result.content ) );
                        }
                    }
                    add_msg( m_bad, _( "AI流式回复中断，内容已丢弃。" ) );
                    d_win.add_to_history( _( "（回复中断，内容已丢弃）" ), c_light_gray );
                    network::release_request( req_id );
                    restore_scene_baseline();
                    clear_wait_status();
                    continue;
                }
                reply = ai_strip_think_tags( result.content );
                // 兜底：即使流式缓冲因故未命中，也在最终正文再剥一次开头/收尾标签，确保不落盘
                network::strip_leading_expression_tag( reply, expression_label );
                if( expression_label.empty() ) {
                    expression_label = result.expression_name;
                }
                head_expression_label = expression_label;
                network::strip_trailing_expression_tag( reply, tail_expression_label );
                if( tail_expression_label.empty() ) {
                    tail_expression_label = result.tail_expression_name;
                }
                turn_tag_emitted = !head_expression_label.empty() || !tail_expression_label.empty();
                // 收尾表情优先作为最终落点情绪（供日志与角标显示）；切图以它为准
                if( !tail_expression_label.empty() ) {
                    expression_label = tail_expression_label;
                }
                // 完成兜底：等待循环在 Completed 时直接 return，收尾标签若在最后一刻才到可能来不及轮询，
                // 这里无条件补切到最终表情（ai_apply_expression_image 内部按槽号去重，重复调用无副作用）
                if( !expression_label.empty() ) {
                    ai_apply_expression_image( d_win, portrait_key, expression_label,
                                               last_applied_slot, who );
                }
                usage_has_data = result.has_usage;
                if( result.has_usage ) {
                    t_prompt = result.prompt_tokens;
                    t_completion = result.completion_tokens;
                    t_hit = result.cache_hit_tokens;
                    t_miss = result.cache_miss_tokens;
                }
            } else {
                reply = network::parse_pollinations_response(
                            result.response_body, false,
                            &t_prompt, &t_completion, &t_hit, &t_miss );
                network::strip_leading_expression_tag( reply, expression_label );
                head_expression_label = expression_label;
                network::strip_trailing_expression_tag( reply, tail_expression_label );
                if( !tail_expression_label.empty() ) {
                    expression_label = tail_expression_label;
                }
                turn_tag_emitted = !head_expression_label.empty() || !tail_expression_label.empty();
                if( !expression_label.empty() ) {
                    ai_apply_expression_image( d_win, portrait_key, expression_label,
                                               last_applied_slot, who );
                }
            }
            // 模型会模仿注入历史里 assistant 条目的时间戳前缀，给自己的回复也加上
            // 「[第N日 HH:MM]」。它既可能出现在开头，也可能出现在分段续写的中途
            // （历史攒到 4 条、回复长到要空行分段时最容易出现），所以逐行剥：
            // 行首（允许前导空白）完整匹配「[第N日 HH:MM]」才剥，剥完只剩空白的整行丢弃。
            // hist、记忆文件、日志都只存纯回复，时间戳由注入层按配对 user 按需补，
            // 避免格式在 hist 里自我强化。
            {
                std::string cleaned;
                size_t pos = 0;
                while( true ) {
                    const size_t nl = reply.find( '\n', pos );
                    const size_t line_end = ( nl == std::string::npos ) ? reply.size() : nl;
                    std::string line = reply.substr( pos, line_end - pos );
                    const size_t b = line.find_first_not_of( " \t" );
                    // 注意：compare( pos, count, s ) 的 count 是字节数，不是字符数。
                    // 「第」在 UTF-8 里占 3 字节，写成 compare( b, 2, "[第" ) 会拿
                    // 2 字节的子串去比 4 字节的字面量，永远不相等（这里踩过，导致回归）。
                    // 改用 rfind 判断「b 处开始是不是 [第」，避开字节数硬编码。
                    if( b != std::string::npos && line.rfind( "[第", b ) == b ) {
                        const size_t close = line.find( ']', b );
                        if( close != std::string::npos ) {
                            int d = 0, h = 0, m = 0;
                            // 用与 ai_last_speech 相同的解析校验，正文里正常出现的
                            // 方括号（如「[已察觉]」）不会因为前缀像而误伤
                            if( ai_parse_time_stamp( line.substr( b, close - b + 1 ), d, h, m ) ) {
                                size_t s = close + 1;
                                while( s < line.size() && line[s] == ' ' ) {
                                    ++s;
                                }
                                line = line.substr( s );
                                if( line.empty() ) {   // 整行只有时间戳，整行丢掉
                                    if( nl == std::string::npos ) {
                                        break;
                                    }
                                    pos = nl + 1;
                                    continue;
                                }
                            }
                        }
                    }
                    // 模型习惯用空行（\n\n）分段，但这是对人说的话，一口气说完更自然。
                    // 空行整行跳过，段落间仍由下面的 cleaned += '\n' 留一个换行，
                    // 于是 \n\n 并成 \n。token 块由 ai_usage_lines() 在剥除之后另行拼接，
                    // 不经过这里，正文与统计之间的分隔空行不受影响。
                    if( line.find_first_not_of( " \t\r" ) == std::string::npos ) {
                        if( nl == std::string::npos ) {
                            break;
                        }
                        pos = nl + 1;
                        continue;
                    }
                    if( !cleaned.empty() ) {
                        cleaned += '\n';
                    }
                    cleaned += line;
                    if( nl == std::string::npos ) {
                        break;
                    }
                    pos = nl + 1;
                }
                reply = std::move( cleaned );
            }
            // 解析/清洗后为空即视为空回复：不追加 token 显示行，避免把统计行当成有效回复写入历史
            const bool reply_empty = reply.empty();
            // 累加与显示分离：开关只控制是否排版，累计始终记录
            ai_usage_accumulate( *who, t_prompt, t_completion );
            if( !reply_empty && ai_cfg::get_bool( ai_cfg::OPT_SHOW_TOKEN_USAGE ) ) {
                usage_plain = ai_usage_lines( *who, t_prompt, t_completion, t_hit, t_miss,
                                              false, usage_has_data );
                reply += usage_plain;
            }
            {
                std::ofstream log( ai_chat_log_path(), std::ios::app );
                if( log.is_open() ) {
                    log << "[http " << result.http_code << "]";
                    if( reply_empty ) {
                        log << " 解析为空 " << ai_elapsed_text( result.elapsed_ms );
                        if( !result.is_stream ) {
                            log << "，原始响应：\n" << result.response_body;
                        }
                        log << "\n";
                    } else {
                        log << " 正常解析 " << ai_elapsed_text( result.elapsed_ms ) << "\n";
                    }
                    if( result.is_stream ) {
                        log << string_format(
                            "[流式] 首字节 %lldms / 首正文 %lldms / 总耗时 %lldms / 块数 %d / 思考 %d 字 / finish_reason=%s\n",
                            result.ttft_ms, result.first_content_ms, result.elapsed_ms,
                            result.chunks, result.reasoning_chars, result.finish_reason.c_str() );
                    }
                    // 表情解析结果：首=模型首行标签、尾=模型尾行标签（各为标签名或「无」），
                    // 匹配=最终落点切图是否命中槽号。首/尾分离打印可一眼看出模型是否输出了 2 次标签。
                    {
                        const bool matched = !expression_label.empty() && last_applied_slot >= 0;
                        log << string_format(
                            "[表情] 首=%s | 尾=%s | 匹配=%s\n",
                            head_expression_label.empty() ? "无" : head_expression_label.c_str(),
                            tail_expression_label.empty() ? "无" : tail_expression_label.c_str(),
                            matched ? "命中" : "回退" );
                    }
                }
            }
            if( reply_empty ) {
                if( result.is_stream ) {
                    add_msg( m_bad, string_format( _( "AI返回为空（HTTP %d）" ),
                                                   result.http_code ) );
                } else {
                    add_msg( m_bad, string_format( _( "AI返回异常（HTTP %d）：%s" ),
                                                   result.http_code,
                                                   result.response_body.substr( 0, 200 ) ) );
                }
            }
            network::release_request( req_id );
        } else if( main_wait == ai_wait_status::cancelled ) {
            const network::RequestResult result = network::get_result( req_id );
            {
                std::ofstream log( ai_chat_log_path(), std::ios::app );
                if( log.is_open() ) {
                    if( result.is_stream ) {
                        log << string_format(
                            "[已取消] [耗时] %lldms [流式] 已收 %d 字（丢弃）\n",
                            result.elapsed_ms, ai_utf8_char_count( result.content ) );
                    } else {
                        log << "[已取消] " << ai_elapsed_text( result.elapsed_ms ) << "\n";
                    }
                }
            }
            network::release_request( req_id );
            // 取消不写入历史，快照基线一并回滚，下一轮重新计算与上次成功对话的差异
            restore_scene_baseline();
            clear_wait_status();
            // 保留界面上的「你说：…」，不写入 ai_chat_history / 记忆文件，回到输入循环让玩家改写重发
            d_win.add_to_history( _( "（已取消本次请求）" ), c_light_gray );
            ui_manager::redraw();
            continue;
        } else {
            const network::RequestResult result = network::get_result( req_id );
            {
                std::ofstream log( ai_chat_log_path(), std::ios::app );
                if( log.is_open() ) {
                    log << "[http " << result.http_code << "] 请求失败 "
                        << ai_elapsed_text( result.elapsed_ms );
                    if( !result.error_message.empty() ) {
                        log << "：" << result.error_message;
                    }
                    log << "\n";
                }
            }
            if( result.is_stream ) {
                add_msg( m_bad, ai_stream_error_text( result ) );
            } else {
                add_msg( m_bad, result.response_body );
            }
            network::release_request( req_id );
            restore_scene_baseline();
            clear_wait_status();
            return;
        }

        if( !reply.empty() ) {
            {
                std::ofstream log( ai_chat_log_path(), std::ios::app );
                if( log.is_open() ) {
                    const size_t tp = reply.find( "\n\nToken消耗情况:" );
                    log << "[reply] ";
                    if( tp == std::string::npos ) {
                        log << reply << "\n";
                    } else {
                        log << reply.substr( 0, tp ) << "\n";
                        log << reply.substr( tp + 2 ) << "\n";
                    }
                }
            }
            // 界面版本把 token 三行上色；日志与 hist 仍用上面的无色 reply
            std::string display_reply = reply;
            if( !usage_plain.empty() ) {
                const std::string usage_colored =
                    ai_usage_lines( *who, t_prompt, t_completion, t_hit, t_miss, true,
                                    usage_has_data );
                const size_t p = display_reply.rfind( usage_plain );
                if( p != std::string::npos ) {
                    display_reply.replace( p, usage_plain.size(), usage_colored );
                }
            }
            d_win.add_to_history( display_reply, who->disp_name(), c_light_cyan );
            // 正式回复已进入历史后再清掉流式临时状态行（避免 R12 闪空）
            clear_wait_status();
            const std::pair<std::string, std::string> user_entry(
                "user", ai_time_stamp( calendar::turn ) + player_input );
            // reply 可能附带 token 消耗信息（用于界面显示），历史里只存纯回复，避免污染后续 messages
            std::string hist_reply = reply;
            const size_t token_pos = hist_reply.find( "\n\nToken消耗情况:" );
            if( token_pos != std::string::npos ) {
                hist_reply.erase( token_pos );
            }
            const std::pair<std::string, std::string> ai_entry( "assistant", hist_reply );
            hist.push_back( user_entry );
            hist.push_back( ai_entry );
            // 玩家在请求期间改过记忆文件：以文件内容为基底，只追加本轮两条，
            // 避免整文件覆盖把外部编辑冲掉
            if( ai_file_touched( mem_path ) ) {
                if( std::optional<std::vector<std::pair<std::string, std::string>>> fresh =
                        ai_memory_load( *who ) ) {
                    hist = std::move( *fresh );
                    hist.push_back( user_entry );
                    hist.push_back( ai_entry );
                }
            }
            // 写回玩家可编辑的记忆文件（下一轮请求前会重新读取，玩家的修改由此生效）
            // 压缩不在这里做：它要等对话结束，否则每句话后都要多等一次网络请求
            ai_memory_save( *who, hist );
            ai_file_stamp( mem_path );
            // 回复正式写入历史后才记录本轮落点表情：取消/HTTP 失败/空回复均在上面分支 return/continue/回滚，
            // 不污染表情历史；模型未给有效标签时 ai_record_expression_choice 内部按槽号校验忽略
            ai_record_expression_choice( *who, expression_label, "对话：" + player_input );
            // 本轮最终有效标签（模式 1 才取）：按最终尾行标签反查真实槽号并校验槽在表情包中。
            // 硬判据：本轮原始回复里确实解析出了 [[表情:...]] 标签才认；本轮无标签保持 -1，
            // 让情绪裁判走「无标签 → 心情接管兜底」，绝不用屏幕残留或上一轮槽顶替。
            int final_tag_slot = -1;
            std::string final_tag_label;
            if( turn_tag_emitted && !expression_label.empty() &&
                ai_cfg::get_int( ai_cfg::OPT_PORTRAIT_DRIVE_MODE ) == 1 ) {
                const int cand = find_character_expression_slot_by_label( portrait_key, expression_label );
                const std::vector<int> slot_list = get_character_expression_slots( portrait_key );
                if( cand >= 0 &&
                    std::find( slot_list.begin(), slot_list.end(), cand ) != slot_list.end() ) {
                    final_tag_slot = cand;
                    final_tag_label = get_character_expression_label( portrait_key, cand );
                }
            }
            // 仅在有效回复成功落盘并记录表情后触发后台情绪评估入队；
            // 空回复、取消、HTTP 失败分支均不走到这里，绝不污染队列
            ai_emotion_enqueue( *who, player_input, hist_reply, turn_seq,
                                final_tag_slot, final_tag_label );
        } else {
            // 空回复不写入历史，快照基线一并回滚
            restore_scene_baseline();
            clear_wait_status();
        }
        // 成功（或空回复）与原行为一致：返回对话主菜单；取消路径在上方 continue 回到输入循环
        return;
    }
}


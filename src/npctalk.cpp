
#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <list>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <ostream>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "achievement.h"
#include "action.h"
#include "ai_context.h"
#include "ai_proactive.h"
#include "auto_pickup.h"
#include "avatar.h"
#include "bionics.h"
#include "bodypart.h"
#include "calendar.h"
#include "cata_lazy.h"
#include "cata_utility.h"
#include "catacharset.h"
#include "character.h"
#include "character_id.h"
#include "city.h"
#include "clzones.h"
#include "color.h"
#include "condition.h"
#include "coordinates.h"
#include "crafting_gui.h"
#include "creature.h"
#include "creature_tracker.h"
#include "current_map.h"
#include "damage.h"
#include "debug.h"
#include "dialogue.h"
#include "dialogue_chatbin.h"
#include "dialogue_helpers.h"
#include "dialogue_win.h"
#include "effect_on_condition.h"
#include "enum_conversions.h"
#include "enum_traits.h"
#include "enums.h"
#include "event.h"
#include "event_bus.h"
#include "explosion.h"
#include "faction.h"
#include "faction_camp.h"
#include "field.h"
#include "filesystem.h"
#include "flag.h"
#include "flat_set.h"
#include "flexbuffer_json.h"
#include "game.h"
#include "game_constants.h"
#include "game_inventory.h"
#include "generic_factory.h"
#include "global_vars.h"
#include "gun_mode.h"
#include "help.h"
#include "input.h"
#include "input_context.h"
#include "input_enums.h"
#include "inventory.h"
#include "inventory_ui.h"
#include "item.h"
#include "item_category.h"
#include "item_group.h"
#include "item_location.h"
#include "itype.h"
#include "json.h"
#include "kill_tracker.h"
#include "magic.h"
#include "magic_teleporter_list.h"
#include "map.h"
#include "map_iterator.h"
#include "map_scale_constants.h"
#include "map_selector.h"
#include "mapbuffer.h"
#include "mapgen_functions.h"
#include "mapgendata.h"
#include "martialarts.h"
#include "math_parser_type.h"
#include "math_parser_diag_value.h"
#include "memory_fast.h"
#include "messages.h"
#include "mission.h"
#include "mongroup.h"
#include "monster.h"
#include "mtype.h"
#include "mutation.h"
#include "network.h"
#include "npc.h"
#include "npc_class.h"
#include "npc_opinion.h"
#include "npctalk.h"
#include "npctalk_rules.h"
#include "npctrade.h"
#include "output.h"
#include "options.h"
#include "overmap_ui.h"
#include "overmapbuffer.h"
#include "path_info.h"
#include "pimpl.h"
#include "player_activity.h"
#include "pocket_type.h"
#include "point.h"
#include "popup.h"
#if 1 // HACK: Hack to prevent reordering of #include "platform_win.h" by IWYU
#include "platform_win.h"
#endif
#include "proficiency.h"
#include "ranged.h"
#include "recipe.h"
#include "sdltiles.h"
#include "recipe_groups.h"
#include "requirements.h"
#include "ret_val.h"
#include "rng.h"
#include "simple_pathfinding.h"
#include "skill.h"
#include "sounds.h"
#include "string_editor_window.h"
#include "string_formatter.h"
#include "string_input_popup.h"
#include "submap.h"
#include "talker.h"
#include "talker_topic.h"
#include "teleport.h"
#include "text_snippets.h"
#include "timed_event.h"
#include "translation.h"
#include "translation_gendered.h"
#include "translations.h"
#include "trap.h"
#include "uilist.h"
#include "ui_manager.h"
#include "uistate.h"
#include "units.h"
#include "veh_type.h"
#include "vehicle.h"
#include "visitable.h"
#include "vitamin.h"
#include "vpart_position.h"
#include "vpart_range.h"
#include "weather.h"
#include "weighted_list.h"
#include "wcwidth.h"

class recipe_subset;

// dialogue_win.cpp 提供的对话窗临时等待状态行（不进入对话历史）。
// 仅改 dialogue_win.cpp 而不动 dialogue_win.h，避免触发包含 dialogue.h 的大量编译单元重编。
void dialogue_window_set_wait_status( const std::string &text );

static const activity_id ACT_AIM( "ACT_AIM" );
static const activity_id ACT_SOCIALIZE( "ACT_SOCIALIZE" );
static const activity_id ACT_TRAIN( "ACT_TRAIN" );
static const activity_id ACT_WAIT_NPC( "ACT_WAIT_NPC" );

static const efftype_id effect_asked_to_train( "asked_to_train" );
static const efftype_id effect_narcosis( "narcosis" );
static const efftype_id effect_riding( "riding" );
static const efftype_id effect_sleep( "sleep" );
static const efftype_id effect_under_operation( "under_operation" );

static const flag_id json_flag_NO_UNLOAD( "NO_UNLOAD" );

static const itype_id fuel_type_animal( "animal" );
static const itype_id itype_foodperson_mask( "foodperson_mask" );
static const itype_id itype_foodperson_mask_on( "foodperson_mask_on" );

static const skill_id skill_firstaid( "firstaid" );

static const skill_id skill_speech( "speech" );

static const trait_id trait_DEBUG_MIND_CONTROL( "DEBUG_MIND_CONTROL" );
static const trait_id trait_HALLUCINATION( "HALLUCINATION" );
static const trait_id trait_PROF_CHURL( "PROF_CHURL" );
static const trait_id trait_PROF_FOODP( "PROF_FOODP" );

static const zone_type_id zone_type_NPC_INVESTIGATE_ONLY( "NPC_INVESTIGATE_ONLY" );
static const zone_type_id zone_type_NPC_NO_INVESTIGATE( "NPC_NO_INVESTIGATE" );

static std::map<std::string, json_talk_topic> json_talk_topics;

using item_menu = std::function<item_location( const item_location_filter & )>;
using item_menu_mul = std::function<drop_locations( const item_location_filter & )>;

// ===== AI 对话相关（移植自 Breeze） =====
const std::string basic_prompt =
"# 你是谁 \n"
"- 你是一个只会润色文本的AI，绝对服从命令，像一个流水线一样，接受用户输入的文本，并将润色后的文本返回。 \n"
"# 你绝对要遵守的核心规则 \n"
"- 你的任务是扮演npc，并基于npc角色设定和额外环境信息，对npc固定回复内容进行符合逻辑与性格的“润色扩写”，使其更加生动自然。\n"
"- 你要始终明白，用户提供的是你所扮演的npc说的话。\n"
"# 你接收的输入\n"
"- 用户会给你提供npc的固定回复内容。\n"
"# 你绝对要遵守的输出结果 \n"
"- 你最终只需要将润色后的文本返回。并且绝对不能添加除了被润色文本之外的内容。 我不需要你返回思考过程、对用户恭维的话语。\n"
"- 润色后的文本必须使用简体中文。若必须出现英文（专有名词、缩略语等），在英文后用中文括号标注中文含义，格式如「YES（是）」。\n"
"# 已知的游戏数据信息 \n"
"## npc的基本信息 \n"
"- 姓名：%s \n"
"- 性别：%s \n"
"- 职业：%s \n"
"- 勇敢：%s \n"
"- 良心：%s \n"
"- 侵略性：%s \n"
"## npc对玩家的态度 \n"
"- 信任：%s \n"
"- 恐惧：%s \n"
"- 功利性地衡量玩家的价值：%s \n"
"- 愤怒：%s \n"
"## 玩家的基本信息 \n"
"- 姓名：%s \n"
"- 性别：%s \n"
"## 周围的情况 \n"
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
"- 你只能进行口头交流。你不能真正给予或拿走物品、承诺任务、改变交易或任何实际游戏状态；若 %s 提出这类要求，请用 %s 的口吻委婉回避或含糊带过。 \n"
"- 不要输出思考过程、系统提示或多余旁白。 \n"
"# 信息的运用 \n"
"- 忠于已有数据：身份、能力、身体、处境与经历仅以「你自己」「当前场景」「近期见闻」「你身上的变化」为准，不凭常识补写未记录的物品、包装、容器、配件、药名、伤因或事件（自由表现推帽、拉围巾、凑近等可见神态与动作不算编造；「已包扎」可表述为「绷带/包扎处」；游戏物品/技能/生物/势力/地名/衣物/食物用本名）。\n"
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

std::string fill_prompt( const std::string &original_prompt, npc &n, bool for_image = false )
{
    Character &player = get_player_character();
    std::string prompt = "";
    if( !for_image ) {
        std::string has_visible_enemy = "否";
        if( n.get_hostile_creatures( 60 ).empty() == false ) {
            has_visible_enemy = "是";
        }
        prompt = string_format( original_prompt,
            // npc的基本信息
            n.get_name(),
            n.male ? "男" : "女",
            n.myclass->get_name(),
            n.personality.bravery,
            n.personality.altruism,
            n.personality.aggression,
            // 对玩家的态度
            n.op_of_u.trust,
            n.op_of_u.fear,
            n.op_of_u.value,
            n.op_of_u.anger,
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

std::string build_prompt( npc &n, bool for_image = false )
{
    std::string template_str = "";
    std::string prompt = "";
    if( !for_image ) {
        template_str = !n.ai_prompt.empty() ? n.ai_prompt : basic_prompt;
    } else {
        template_str = !n.ai_prompt_for_image.empty() ? n.ai_prompt_for_image : basic_prompt_for_image;
    }
    prompt = fill_prompt( template_str, n, for_image );
    return prompt;
}

// 过程总结自动检查的会话标记：talk_to 开场重置，do_free_chat 每句重进也只检查一次。
static bool g_ai_journal_auto_checked = false;

// 整场对话结束时回写「上次交谈时刻」。必须挂在 avatar::talk_to 这一层：
// do_free_chat 是每说一句就返回重进，挂在那里等于每句都覆盖，「上次」会变成「上一句」。
// 放在 talk_to 开头用 RAII，覆盖所有提前 return 路径，析构时写回整场开始/结束的时刻。
struct talk_turn_stamp {
    npc *who = nullptr;
    explicit talk_turn_stamp( npc *n ) : who( n ) {
        g_ai_journal_auto_checked = false;
        if( who != nullptr ) {
            // 埋点 A：对话开头就写 dialog 记录，确保告别语 say() 执行时表里已有记录
            // （对话循环遇到 TALK_DONE 时先 say 告别语，而本 struct 到 talk_to 末尾才析构）。
            // 本场若刚交易过，ai_note_social 内部的 5-turn 保护会保留 trade 记录。
            ai_note_social( *who, ai_social_kind::dialog, 0 );
        }
    }
    ~talk_turn_stamp() {
        if( who != nullptr ) {
            who->ai_last_talk_turn = to_turn<int>( calendar::turn );
        }
    }
};

// AI 请求用量累计：key = NPC ID，进程内有效（重启清零，不写存档）
// 对话回复与记忆压缩分开记，压缩是内部行为，混在一起会让「次数」和玩家感知对不上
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
                            bool colored = false, bool has_usage = true )
{
    const int window = std::max( 1, get_option<int>( "上下文窗口" ) );
    const int total = prompt + completion;
    const std::string model = get_option<std::string>( "文本模型名称" );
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
                                 string_format( "本轮 %d（输入 %d / 输出 %d）· 缓存 %d（命中 %d / 未命中 %d）",
                                                total, prompt, completion, prompt,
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
void ai_usage_accumulate( npc &who, int prompt, int completion, bool is_compress = false )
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

// ===== AI 对话记忆文件（游戏根目录 ai_memory/，玩家可直接编辑） =====

// 记忆文件读写异常记入 AI 日志（不弹窗、不中断对话）
void ai_memory_log( const std::string &msg )
{
    std::ofstream log( ai_chat_log_path(), std::ios::app );
    if( log.is_open() ) {
        log << "[记忆] " << msg << "\n";
    }
}

// 记忆/摘要文件的 mtime 快照：进入对话时记录，写回前比较，判断玩家是否在游戏外改过文件。
// key 为路径（u8string），值可为空（记录时文件不存在）。
static std::map<std::string, std::optional<std::filesystem::file_time_type>> &ai_file_stamps()
{
    static std::map<std::string, std::optional<std::filesystem::file_time_type>> stamps;
    return stamps;
}

static std::optional<std::filesystem::file_time_type> ai_file_mtime(
    const std::filesystem::path &path )
{
    std::error_code ec;
    if( !std::filesystem::exists( path, ec ) ) {
        return std::nullopt;
    }
    const std::filesystem::file_time_type t = std::filesystem::last_write_time( path, ec );
    if( ec ) {
        return std::nullopt;
    }
    return t;
}

// 文件自上次记录快照以来是否变化（出现/消失/重写都会更新 mtime）
static bool ai_file_touched( const std::filesystem::path &path )
{
    const auto &stamps = ai_file_stamps();
    const auto it = stamps.find( path.u8string() );
    if( it == stamps.end() ) {
        return false;
    }
    return ai_file_mtime( path ) != it->second;
}

static void ai_file_stamp( const std::filesystem::path &path )
{
    ai_file_stamps()[path.u8string()] = ai_file_mtime( path );
}

// 把已写满的临时文件原子替换到正式路径：避免直接 trunc 覆盖中途崩溃留下 0 字节文件
// （契约中 0 字节文件等于玩家主动清空记忆）。
static bool ai_replace_file_atomic( const std::filesystem::path &tmp,
                                    const std::filesystem::path &target )
{
#if defined(_WIN32)
    if( ::MoveFileExW( tmp.c_str(), target.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH ) != 0 ) {
        return true;
    }
#else
    std::error_code ec;
    std::filesystem::rename( tmp, target, ec );
    if( !ec ) {
        return true;
    }
#endif
    std::error_code rm_ec;
    std::filesystem::remove( tmp, rm_ec );
    return false;
}

// 通用原子写盘：写同目录 <目标>.tmp，flush/close 并检查流状态后再原子 rename。
// write_body 返回 false 表示流写入失败（如磁盘满）。
static bool ai_atomic_write( const std::filesystem::path &path,
                             const std::function<void( std::ofstream & )> &write_body )
{
    std::error_code ec;
    if( !path.parent_path().empty() ) {
        std::filesystem::create_directories( path.parent_path(), ec );
    }
    const std::filesystem::path tmp = path.parent_path() /
                                      std::filesystem::u8path( path.filename().u8string() + ".tmp" );
    {
        std::ofstream out( tmp, std::ios::binary | std::ios::trunc );
        if( !out.is_open() ) {
            return false;
        }
        write_body( out );
        out.flush();
        if( !out.good() ) {
            out.close();
            std::filesystem::remove( tmp, ec );
            return false;
        }
        out.close();
        if( out.fail() ) {
            std::filesystem::remove( tmp, ec );
            return false;
        }
    }
    if( !ai_replace_file_atomic( tmp, path ) ) {
        ai_memory_log( "原子替换文件失败：" + path.u8string() );
        return false;
    }
    ai_file_stamp( path );
    return true;
}

// 双文件原子写：先把两份内容各自完整落盘到 .tmp，再按顺序替换。
// 顺序约定：先写「内容方」（如摘要文件），再写「索引方」（如带压缩游标的记忆文件）。
// 崩溃时宁可是「新内容 + 旧索引」（原文全在游标后、不丢上下文、可重压缩），
// 也不能是「新索引 + 旧内容」（游标已推走但摘要没更新，游标前原文永久跳过注入）。
static bool ai_atomic_write_pair( const std::filesystem::path &content_path,
                                  const std::function<void( std::ofstream & )> &write_content,
                                  const std::filesystem::path &index_path,
                                  const std::function<void( std::ofstream & )> &write_index )
{
    std::error_code ec;
    if( !content_path.parent_path().empty() ) {
        std::filesystem::create_directories( content_path.parent_path(), ec );
    }
    const auto tmp_of = []( const std::filesystem::path &p ) {
        return p.parent_path() / std::filesystem::u8path( p.filename().u8string() + ".tmp" );
    };
    const std::filesystem::path c_tmp = tmp_of( content_path );
    const std::filesystem::path i_tmp = tmp_of( index_path );
    auto write_one = []( const std::filesystem::path &tmp,
                         const std::function<void( std::ofstream & )> &body ) -> bool {
        std::ofstream out( tmp, std::ios::binary | std::ios::trunc );
        if( !out.is_open() ) {
            return false;
        }
        body( out );
        out.flush();
        if( !out.good() ) {
            out.close();
            return false;
        }
        out.close();
        return !out.fail();
    };
    if( !write_one( c_tmp, write_content ) || !write_one( i_tmp, write_index ) ) {
        std::filesystem::remove( c_tmp, ec );
        std::filesystem::remove( i_tmp, ec );
        return false;
    }
    // 先替换内容方；若此步失败清理两个 tmp，正式文件原样未动
    if( !ai_replace_file_atomic( c_tmp, content_path ) ) {
        std::filesystem::remove( i_tmp, ec );
        return false;
    }
    ai_file_stamp( content_path );
    // 再替换索引方；若此步失败只清理 tmp（content_path 已为新内容，游标仍为旧值，不会丢上下文）
    if( !ai_replace_file_atomic( i_tmp, index_path ) ) {
        ai_memory_log( "原子替换索引文件失败（内容已更新，游标保持原值）：" + index_path.u8string() );
        return false;
    }
    ai_file_stamp( index_path );
    return true;
}

// 名字 -> 可用作文件名的字符串（替换 Windows 非法字符；保留 UTF-8 多字节）
std::string ai_memory_sanitize( const std::string &name )
{
    std::string out;
    for( char c : name ) {
        const unsigned char uc = static_cast<unsigned char>( c );
        if( uc >= 0x80 ) {
            out += c;
        } else if( c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' ||
                   c == '"' || c == '<' || c == '>' || c == '|' || uc < 0x20 ) {
            out += '_';
        } else {
            out += c;
        }
    }
    return out.empty() ? std::string( "npc" ) : out;
}

// 记忆文件路径：默认「名字.txt」；若该文件头行标明是别的 NPC（同名冲突），改用「名字_ID.txt」
std::filesystem::path ai_memory_file( npc &who )
{
    const std::filesystem::path dir = std::filesystem::u8path( "ai_memory" );
    const std::string base = ai_memory_sanitize( who.get_name() );
    const std::filesystem::path plain = dir / std::filesystem::u8path( base + ".txt" );
    const std::string id_str = std::to_string( who.getID().get_value() );
    std::error_code ec;
    if( std::filesystem::exists( plain, ec ) ) {
        std::ifstream in( plain, std::ios::binary );
        std::string first;
        if( in.is_open() ) {
            std::getline( in, first );
        }
        const std::string header_tag = "# AI 对话记忆：";
        const std::string id_tag = "（NPC ID " + id_str + "）";
        if( first.rfind( header_tag, 0 ) == 0 && first.find( id_tag ) == std::string::npos ) {
            return dir / std::filesystem::u8path( base + "_" + id_str + ".txt" );
        }
    }
    return plain;
}

// 供 ai_proactive 做 mem_path 纯值快照（只用于身份一致性校验，不写入）
std::string ai_memory_file_u8( npc &who )
{
    return ai_memory_file( who ).u8string();
}

// 供 ai_proactive 判断 NPC 的 ai_prompt 是否只是默认润色模板
const std::string &ai_default_polish_prompt()
{
    return basic_prompt;
}

// 读取记忆文件；不存在/打不开返回 nullopt（调用方沿用存档历史）。空文件返回空 vector（玩家清空记忆）
// 格式与 ai_memory_save 对称：行首「玩家：/ AI：」开新条目，其后的续行（含空行）并入上一条，
// 时间戳取内容末尾的「[第N日 HH:MM]」并剥离。旧格式（行首时间戳）不兼容，会按续行处理。
std::optional<std::vector<std::pair<std::string, std::string>>> ai_memory_load( npc &who )
{
    const std::filesystem::path path = ai_memory_file( who );
    std::error_code ec;
    if( !std::filesystem::exists( path, ec ) ) {
        return std::nullopt;
    }
    std::ifstream in( path, std::ios::binary );
    if( !in.is_open() ) {
        ai_memory_log( "读取失败（可能被其他程序占用），本轮沿用存档历史：" + path.u8string() );
        return std::nullopt;
    }
    std::vector<std::pair<std::string, std::string>> hist;
    const std::string player_tag = "玩家：";
    const std::string ai_tag = "AI：";
    // 当前正在累积的条目；idx 指向 hist 里对应项，npos 表示还没有条目
    size_t cur = std::string::npos;
    bool cur_is_player = false;
    std::string cur_body;
    std::string line;
    bool first_line = true;

    // 收尾当前条目：把末尾时间戳剥出来，按内存里的格式写回
    auto flush = [&]() {
        if( cur == std::string::npos ) {
            return;
        }
        std::string stamp;
        const size_t close = cur_body.rfind( ']' );
        if( close != std::string::npos ) {
            // 从 ] 往前找「[第」，用与 ai_last_speech 相同的格式串校验；
            // 正文里正常的方括号（如「[已察觉]」）不会误判
            const size_t open = cur_body.rfind( "[第", close );
            if( open != std::string::npos && open < close ) {
                // 只有整条末尾才是时间戳：close 之后必须只剩空白。否则正文中间
                // 出现的仿格式方括号会被误当时间戳，erase 掉其后全部内容
                const size_t tail = cur_body.find_first_not_of( " \t\r\n", close + 1 );
                int d = 0, h = 0, m = 0;
                if( tail == std::string::npos &&
                    ai_parse_time_stamp( cur_body.substr( open, close - open + 1 ), d, h, m ) ) {
                    stamp = cur_body.substr( open, close - open + 1 );
                    cur_body.erase( open );
                }
            }
        }
        while( !cur_body.empty() && ( cur_body.back() == '\n' || cur_body.back() == '\r' ||
                                      cur_body.back() == ' ' ) ) {
            cur_body.pop_back();
        }
        if( stamp.empty() ) {
            stamp = ai_time_stamp( calendar::turn );
        }
        while( !stamp.empty() && stamp.back() == ' ' ) {
            stamp.pop_back();
        }
        if( cur_is_player ) {
            hist[cur].second = stamp + " " + cur_body;
        } else {
            hist[cur].second = cur_body;
        }
        cur = std::string::npos;
        cur_body.clear();
    };

    while( std::getline( in, line ) ) {
        if( !line.empty() && line.back() == '\r' ) {
            line.pop_back();
        }
        if( first_line ) {
            first_line = false;
            if( line.rfind( "\xEF\xBB\xBF", 0 ) == 0 ) {
                line.erase( 0, 3 );
            }
        }
        if( line[0] == '#' ) {
            continue;
        }
        if( line.empty() ) {
            // 条目内部的空行是分段，并入当前条目；条目之间的空行（cur 为空）忽略
            if( cur != std::string::npos ) {
                cur_body += "\n";
            }
            continue;
        }
        bool is_player = false;
        bool starts = false;
        std::string body = line;
        if( body.rfind( player_tag, 0 ) == 0 ) {
            is_player = true;
            starts = true;
            body.erase( 0, player_tag.size() );
        } else if( body.rfind( ai_tag, 0 ) == 0 ) {
            starts = true;
            body.erase( 0, ai_tag.size() );
        }
        if( starts ) {
            flush();
            hist.emplace_back( is_player ? "user" : "assistant", "" );
            cur = hist.size() - 1;
            cur_is_player = is_player;
            cur_body = body;
        } else if( cur != std::string::npos ) {
            // 续行（含空行外的正文）：并入当前条目，中间补回换行
            cur_body += "\n" + body;
        }
    }
    flush();
    return hist;
}

// FNV-1a 64 位：对游标前的正文求校验，检测玩家「改内容不改条数」
static std::uint64_t ai_fnv1a( const std::string &s, std::uint64_t h = 1469598103934665603ULL )
{
    for( const char c : s ) {
        h ^= static_cast<unsigned char>( c );
        h *= 1099511628211ULL;
    }
    return h;
}

// 记忆文件头的游标（唯一元信息：已并入摘要的条数）
struct ai_memory_meta {
    bool has_header = false;
    std::size_t cursor = 0;
};

// 只读解析记忆文件头的「# 压缩游标：」行
static ai_memory_meta ai_memory_meta_load( npc &who )
{
    ai_memory_meta meta;
    const std::filesystem::path path = ai_memory_file( who );
    std::error_code ec;
    if( !std::filesystem::exists( path, ec ) ) {
        return meta;
    }
    std::ifstream in( path, std::ios::binary );
    if( !in.is_open() ) {
        return meta;
    }
    const auto value_of = []( const std::string & body, const std::string & tag ) -> std::string {
        if( body.rfind( tag, 0 ) != 0 )
        {
            return std::string();
        }
        std::string v = body.substr( tag.size() );
        const std::size_t s = v.find_first_not_of( " \t" );
        if( s == std::string::npos )
        {
            return std::string();
        }
        v.erase( 0, s );
        const std::size_t e = v.find_last_not_of( " \t\r" );
        return e == std::string::npos ? std::string() : v.substr( 0, e + 1 );
    };
    std::string line;
    while( std::getline( in, line ) ) {
        if( !line.empty() && line.back() == '\r' ) {
            line.pop_back();
        }
        const std::size_t nz = line.find_first_not_of( " \t" );
        if( nz == std::string::npos || line[nz] != '#' ) {
            continue;
        }
        const std::string body = line.substr( nz );
        if( body.rfind( "# 压缩游标：", 0 ) == 0 ) {
            meta.cursor = static_cast<std::size_t>(
                std::strtoull( value_of( body, "# 压缩游标：" ).c_str(), nullptr, 10 ) );
            meta.has_header = true;
        }
    }
    return meta;
}

// 把当前对话历史写回记忆文件（覆盖）。格式与压缩 batch 同口径：行首「玩家：/ AI：」标签，
// 时间戳写在整条内容末尾——多段回复的续行都落在时间戳之前，读回时不会被当成孤儿行丢掉。
// 返回值表示是否真的落盘。cursor 由调用方给出（常规保存沿用 who 现值，压缩成功后推进）。
// 路径版写入：后台压缩任务没有 npc& 可用，只带提交时快照的路径/名字/ID。
// 与 ai_memory_save_impl 共用同一份格式，保证前台/后台写出的文件完全一致。
static void ai_memory_write_body( std::ofstream &out, const std::string &npc_name, int npc_id,
                                  const std::vector<std::pair<std::string, std::string>> &hist,
                                  std::size_t cursor )
{
    out << "# AI 对话记忆：" << npc_name
        << "（NPC ID " << npc_id << "）\n";
    // 唯一元信息：游标 = 已并入摘要的条数，注入时用于锚定起点
    out << "# 压缩游标：" << std::min( cursor, hist.size() ) << "\n";
    out << "# 可直接编辑：以「玩家：」或「AI：」开头的行开始一条记录，时间戳写在内容末尾，# 开头为注释\n";
    out << "# 「==== 已压缩」是分界标记，仅供阅读、可删除，不影响记忆\n\n";
    // 分界标记画在压缩游标处：线以上已并入摘要，线以下仍在每轮原文注入窗口内。
    // 标记是 # 注释行，读回时会被跳过（ai_memory_load 忽略 # 开头行），不影响历史重建。
    const std::size_t safe_cursor = std::min( cursor, hist.size() );
    std::string last_stamp;
    std::size_t idx = 0;
    for( const std::pair<std::string, std::string> &h : hist ) {
        if( safe_cursor > 0 && idx == safe_cursor ) {
            out << "# ===== 以上 " << safe_cursor << " 条已并入摘要（压缩分界）=====\n";
        }
        ++idx;
        std::string stamp;
        std::string body = h.second;
        if( h.first == "user" ) {
            // hist 里 user 条目带行首时间戳，剥出来留到末尾写
            if( !body.empty() && body[0] == '[' ) {
                const size_t close = body.find( ']' );
                if( close != std::string::npos ) {
                    stamp = body.substr( 0, close + 1 );
                    body.erase( 0, close + 1 );
                    const size_t nz = body.find_first_not_of( " \t" );
                    body.erase( 0, nz == std::string::npos ? body.size() : nz );
                }
            }
            last_stamp = stamp;
        } else {
            // assistant 的条目在 hist 里是裸文本，时间戳沿用配对 user 的那条
            stamp = last_stamp;
        }
        if( stamp.empty() ) {
            stamp = ai_time_stamp( calendar::turn );
        }
        // 去掉末尾换行，时间戳贴在最后一段正文后面
        while( !body.empty() && ( body.back() == '\n' || body.back() == '\r' ) ) {
            body.pop_back();
        }
        out << ( h.first == "user" ? "玩家：" : "AI：" ) << body << " " << stamp << "\n";
    }
    // 游标落在末尾（自动压缩全压）：循环内画不到，在文件末尾补一条全压缩标记
    if( safe_cursor > 0 && safe_cursor >= hist.size() ) {
        out << "# ===== 以上 " << hist.size() << " 条全部已并入摘要（压缩分界）=====\n";
    }
}

static bool ai_memory_write_path( const std::filesystem::path &path,
                                  const std::string &npc_name, int npc_id,
                                  const std::vector<std::pair<std::string, std::string>> &hist,
                                  std::size_t cursor )
{
    const bool ok = ai_atomic_write( path, [&]( std::ofstream & out ) {
        ai_memory_write_body( out, npc_name, npc_id, hist, cursor );
    } );
    if( !ok ) {
        ai_memory_log( "写入失败（可能被其他程序占用），本轮记忆仅保存在存档内：" + path.u8string() );
    }
    return ok;
}

static bool ai_memory_save_impl( npc &who,
                                 const std::vector<std::pair<std::string, std::string>> &hist,
                                 std::size_t cursor )
{
    return ai_memory_write_path( ai_memory_file( who ), who.get_name(),
                                 who.getID().get_value(), hist, cursor );
}

// 常规保存：游标/计数沿用 who 的当前值（压缩成功时由压缩流程显式推进）
bool ai_memory_save( npc &who, const std::vector<std::pair<std::string, std::string>> &hist )
{
    return ai_memory_save_impl( who, hist, who.ai_chat_cursor );
}

// 摘要文件路径：与记忆文件同目录，文件名加 _summary 后缀，玩家可外置编辑
static std::filesystem::path ai_summary_file( npc &who )
{
    const std::filesystem::path mem = ai_memory_file( who );
    return mem.parent_path() /
           std::filesystem::u8path( mem.stem().u8string() + "_summary.txt" );
}

// 分层记忆的摘要块：只有结构化槽位一段。
// 原「事实块」（2026-12-11 删）与「人格回执」（2026-12-12 删）都已移除：
// 前者与 timeline/unresolved 重复且固化过时状态；后者的口癖/动作/语气由每轮人设提供，
// 压缩里再存一份低质量副本只会把它们固化成死动作。
struct ai_summary_block {
    std::string slots;
    bool has_sections = false;
};

// 去首尾空白
static std::string ai_trim( const std::string &s )
{
    const std::size_t b = s.find_first_not_of( " \t\r\n" );
    if( b == std::string::npos ) {
        return std::string();
    }
    const std::size_t e = s.find_last_not_of( " \t\r\n" );
    return s.substr( b, e - b + 1 );
}

// 长期摘要槽位是否含实质内容：空串、或只剩 timeline:/unresolved: 标签行、注释、代码围栏时
// 视为「没有内容」，避免向 prompt 注入一个只有标题没有正文的 # 长期摘要 段。
static bool ai_slots_has_content( const std::string &slots )
{
    std::size_t pos = 0;
    while( pos < slots.size() ) {
        std::size_t nl = slots.find( '\n', pos );
        if( nl == std::string::npos ) {
            nl = slots.size();
        }
        const std::string line = ai_trim( slots.substr( pos, nl - pos ) );
        pos = nl + 1;
        if( line.empty() || line == "timeline:" || line == "unresolved:" ||
            line.rfind( "#", 0 ) == 0 || line.rfind( "```", 0 ) == 0 ) {
            continue;
        }
        return true;
    }
    return false;
}

// 从模型输出里切出 tag 到 next_tag 之间的内容
static std::string ai_section( const std::string &text, const std::string &tag,
                               const std::string &next_tag )
{
    const std::size_t p = text.find( tag );
    if( p == std::string::npos ) {
        return std::string();
    }
    const std::size_t b = p + tag.size();
    const std::size_t e = next_tag.empty() ? std::string::npos : text.find( next_tag, b );
    return ai_trim( text.substr( b, ( e == std::string::npos ? text.size() : e ) - b ) );
}

// 把 who 当前的摘要槽位打包成摘要块（供写盘 / 作为压缩输入）
static ai_summary_block ai_summary_block_of( const npc &who )
{
    ai_summary_block b;
    b.slots = who.ai_chat_slots;
    b.has_sections = !b.slots.empty();
    return b;
}

// 读取摘要文件；不存在/打不开返回 nullopt（沿用存档摘要）。
// 只认【摘要槽位】一段，其余段（含旧【事实块】【人格回执】）整段忽略。
static std::optional<ai_summary_block> ai_summary_load( npc &who )
{
    const std::filesystem::path path = ai_summary_file( who );
    std::error_code ec;
    if( !std::filesystem::exists( path, ec ) ) {
        return std::nullopt;
    }
    std::ifstream in( path, std::ios::binary );
    if( !in.is_open() ) {
        ai_memory_log( "摘要读取失败（可能被其他程序占用），沿用存档摘要：" + path.u8string() );
        return std::nullopt;
    }
    ai_summary_block blk;
    std::string section;
    std::string line;
    while( std::getline( in, line ) ) {
        if( !line.empty() && line.back() == '\r' ) {
            line.pop_back();
        }
        const std::string t = ai_trim( line );
        if( t.rfind( "#", 0 ) == 0 ) {
            continue;   // 头注释
        }
        if( t == "【摘要槽位】" ) {
            section = "slots";
            blk.has_sections = true;
            continue;
        }
        if( t == "【事实块】" || t == "【人格回执】" ) {
            section = "ignore";   // 旧段：整段忽略，不污染 slots
            continue;
        }
        if( t.empty() ) {
            continue;
        }
        if( section == "slots" ) {
            if( !blk.slots.empty() ) {
                blk.slots += "\n";
            }
            blk.slots += t;
        }
        // 未知段与无段标记的散行一律忽略
    }
    return blk;
}

// 供 AI 主动发言复用摘要解析与文件路径规则：取 unresolved: 段下 topic= 条目。
// 只返回话题正文（去掉「；since=…」元信息）；无摘要/无未了事项时安静返回空列表。
std::vector<std::string> ai_proactive_unresolved_topics( npc &who )
{
    std::vector<std::string> out;
    const std::optional<ai_summary_block> blk = ai_summary_load( who );
    if( !blk || blk->slots.empty() ) {
        return out;
    }
    bool in_unresolved = false;
    std::istringstream in( blk->slots );
    std::string line;
    while( std::getline( in, line ) ) {
        const std::string t = ai_trim( line );
        if( t.rfind( "unresolved:", 0 ) == 0 ) {
            in_unresolved = true;
            continue;
        }
        if( t.rfind( "timeline:", 0 ) == 0 ) {
            in_unresolved = false;
            continue;
        }
        if( !in_unresolved || t.rfind( "topic=", 0 ) != 0 ) {
            continue;
        }
        std::string topic = t.substr( 6 );
        const std::size_t since = topic.find( "；since=" );
        if( since != std::string::npos ) {
            topic = topic.substr( 0, since );
        }
        topic = ai_trim( topic );
        if( !topic.empty() ) {
            out.push_back( topic );
        }
    }
    return out;
}

// 把摘要写回文件（覆盖）：只写【摘要槽位】一段。路径版供后台压缩任务复用。
static void ai_summary_write_body( std::ofstream &out, const std::string &npc_name,
                                   int npc_id, const ai_summary_block &blk )
{
    out << "# AI 对话摘要：" << npc_name
        << "（NPC ID " << npc_id << "）\n";
    out << "# 可直接编辑：只有【摘要槽位】一段，# 开头为注释；删空即清空\n\n";
    if( blk.has_sections && !blk.slots.empty() ) {
        out << "【摘要槽位】\n" << blk.slots << "\n";
    }
}

static bool ai_summary_write_path( const std::filesystem::path &path,
                                   const std::string &npc_name, int npc_id,
                                   const ai_summary_block &blk )
{
    const bool ok = ai_atomic_write( path, [&]( std::ofstream & out ) {
        ai_summary_write_body( out, npc_name, npc_id, blk );
    } );
    if( !ok ) {
        ai_memory_log( "摘要写入失败（可能被其他程序占用），仅保存在存档内：" + path.u8string() );
    }
    return ok;
}

static bool ai_summary_save( npc &who, const ai_summary_block &blk )
{
    return ai_summary_write_path( ai_summary_file( who ), who.get_name(),
                                  who.getID().get_value(), blk );
}

// 从设置读取上下文注入与压缩的间隔，单位「轮」（1 轮 = 玩家 1 句 + AI 1 句 = 2 条消息）。
// 返回 {注入上限条数, 自动压缩门槛条数}，单位「条」（1 轮 = 2 条）。
// .first  注入上限：只限制「上次压缩之后」累积的新对话一次能带多少条，防止长对话未结束时上下文膨胀。
// .second 自动压缩门槛：攒够这么多条历史才在对话结束时压一次。
// 两者完全解耦，各自直读菜单里的值，不做隐式上调——菜单显示多少就是生效多少。
// （自动压缩是全压，end 恒等于 hist.size()，不存在「攒够阈值却没有可压历史」的情况，
//  原先「强制 compress > inject」的保护已无必要。）
static std::pair<size_t, size_t> ai_history_window()
{
    const size_t inject_rounds =
        static_cast<size_t>( std::max( 1, get_option<int>( "历史注入轮数" ) ) );
    const size_t compress_rounds =
        static_cast<size_t>( std::max( 2, get_option<int>( "记忆压缩间隔轮数" ) ) );
    return { inject_rounds * 2, compress_rounds * 2 };
}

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

// 文本请求统一等待结果：完成 / 失败（含超时）/ 用户按 ESC 取消
enum class ai_wait_status {
    completed,
    failed,
    cancelled,
};

// 统一等待网络请求（对话主请求 / 润色 / 压缩 / 过程总结共用）：
//   - 50ms 轮询 network::process()，同时用 inp_mngr.get_input_event() 以 50ms 超时泵 SDL 事件，
//     取代原先的 pump_events() + sleep_for(300ms)：窗口保持响应，也不再多出最多 300ms 的轮询延迟；
//   - 收到 ESC（keyboard_char / keyboard_code 的 KEY_ESCAPE）立即 cancel_request() 并返回 cancelled；
//   - 不调用 input_context::handle_input，避免误触发 HELP_KEYBINDINGS 等动作；
//   - d_win 非空时在对话窗响应区标题行右侧显示「… 已等待 N 秒 · 按 ESC 取消」，
//     每 500ms 更新并重绘一次；退出（含异常）时 RAII 清空状态行并恢复输入超时。
// 调用方负责在完成后调用 network::release_request( id )，只释放本次请求的记录。
static ai_wait_status ai_wait_request_with_esc( network::RequestId id,
        dialogue_window *d_win = nullptr, const std::string &label = "" )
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

// ===== 立绘表情（AI 情绪标签驱动）=====
// 表情提示词段落：仅当驱动模式=1 且该角色有可用标签时注入 system 末尾。
static std::string ai_expression_prompt_section( const std::string &portrait_key )
{
    if( get_option<int>( "对话立绘驱动模式" ) != 1 ) {
        return std::string();
    }
    const std::vector<std::string> labels = get_character_expression_labels( portrait_key );
    if( labels.empty() ) {
        return std::string();
    }
    std::string list;
    for( size_t i = 0; i < labels.size(); ++i ) {
        if( i > 0 ) {
            list += "、";
        }
        list += labels[i];
    }
    return "\n# 立绘表情输出（务必遵守）\n"
           "- 尾行单独占一行输出一次 `[[表情:表情名]]`：\n"
           "- **最后一行**：匹配本轮**台词收尾时的落点情绪**。\n"
           "- 表情名必须从以下列表原样挑选（根据语义与情绪选择）：" + list + "。\n"
           "- 正文中间不要穿插、提及或解释该标签。\n";
}

// 角标拼装：受选项控制；source 取 "AI" / "手动" / "士气"。
static std::string format_expression_badge( const std::string &label, const std::string &source )
{
    if( label.empty() ) {
        return std::string();
    }
    if( !get_option<bool>( "对话立绘来源角标" ) ) {
        return label;
    }
    return label + " [" + source + "]";
}

// 刷新侧栏士气：只显示档位描述词（如「感觉很棒」），不带数值（2026-12-23 用户定，为在 36 列侧栏内同框）。
// 前缀「士气:」与布局由 dialogue_win.cpp 绘制，颜色按 morale_word_color( morale ) 档位映射。
// 严格复用 talk_to 原有的 morale 读取方式；解除「!expression_label.empty()」绑定，
// 无表情包的 NPC 也统一展示士气；who == nullptr 时清空，防止残留上一位 NPC 的士气。
static void update_dialogue_expression_mood( dialogue_window &d_win, const npc *who )
{
    if( who == nullptr ) {
        d_win.set_expression_mood( "" );
        return;
    }
    const int morale = who->get_morale_level();
    d_win.set_expression_mood( morale_word( morale ), morale_word_color( morale ) );
}

// 按标签切图：命中且槽号变化时拿独占新纹理交给 dialogue_window（它独占销毁），并即时重绘。
// 返回是否实际切了图；未命中/非 TILES 安静返回 false。
// who 仅用于切图成功后同步刷新侧栏士气（调用栈内局部指针，绝不跨帧保存）。
static bool ai_apply_expression_image( dialogue_window &d_win, const std::string &portrait_key,
                                       const std::string &label, int &last_applied_slot,
                                       const npc *who = nullptr )
{
#if defined( TILES )
    if( label.empty() ) {
        return false;
    }
    const int slot = find_character_expression_slot_by_label( portrait_key, label );
    if( slot < 0 || slot == last_applied_slot ) {
        return false;
    }
    SDL_Texture *tex = get_character_expression( portrait_key, slot );
    if( tex == nullptr ) {
        return false;
    }
    d_win.set_temporary_image( tex );   // 独占新纹理，dialogue_window 负责销毁
    d_win.set_expression_label( format_expression_badge( label, "AI" ) );
    // 只有拿到合法 who 才刷新士气；默认 nullptr 不得清空侧栏已有的士气显示
    if( who != nullptr ) {
        update_dialogue_expression_mood( d_win, who );
    }
    ui_manager::redraw();
    last_applied_slot = slot;
    return true;
#else
    ( void )d_win;
    ( void )portrait_key;
    ( void )label;
    ( void )last_applied_slot;
    ( void )who;
    return false;
#endif
}

// 流式请求失败/非 200 时的简洁错误文案：优先 JSON error.message，其次 error_message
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

// ===== 后台自动记忆压缩（Batch B-3）=====
// 离开对话触发的自动压缩（manual=false）改为真·后台异步：提交后 0 秒返回游戏，
// 主循环在 do_turn / handle_mouseview 里调 network::pump_background() + ai_poll_background_tasks()
// 推进请求并在完成时静默落盘、写日志。
// 任务结构只保存提交时的纯值快照（路径/名字/ID/原文副本），绝不保存 npc* / dialogue* 指针，
// 读档、退出、切换世界后旧任务一律丢弃，不会把结果写到新存档。
enum class ai_bg_wait_result {
    none,
    done,
    cancelled,
};

struct ai_bg_compress_task {
    network::RequestId id = 0;
    int npc_id = 0;
    std::string npc_name;
    std::string mem_path;        // ai_memory_file 快照（u8string）
    std::string summary_path;    // ai_summary_file 快照（u8string）
    // 提交时的两个文件 mtime：落盘前比对，若外部/玩家改过则放弃本轮落盘不覆盖
    std::optional<std::filesystem::file_time_type> mem_mtime;
    std::optional<std::filesystem::file_time_type> summary_mtime;
    std::vector<std::pair<std::string, std::string>> hist;   // 提交时的完整历史副本
    std::size_t end = 0;         // 目标压缩游标
    std::string model;
    std::string save_identity;   // 提交时的存档标识（世界路径 + 角色存档名）
};

static std::map<network::RequestId, ai_bg_compress_task> g_ai_bg_compress;

// 当前存档标识：用于校验后台任务所属游戏局是否仍然有效
std::string ai_current_save_identity()
{
    if( g == nullptr ) {
        return "";
    }
    return PATH_INFO::world_base_save_path().generic_u8string() + "|" +
           get_avatar().get_save_id();
}

bool ai_save_identity_matches( const std::string &id )
{
    return !id.empty() && id == ai_current_save_identity();
}

static bool ai_bg_has_task_for_npc( npc &who )
{
    const int npc_id = who.getID().get_value();
    const std::string mem = ai_memory_file( who ).u8string();
    for( const auto &pair : g_ai_bg_compress ) {
        if( pair.second.npc_id == npc_id && pair.second.mem_path == mem ) {
            return true;
        }
    }
    return false;
}

// 剥离推理模型可能写进 content 的 <think>...</think>（含未闭合残片，常见于输出被截断）。
// 否则思考过程里提到的 "[摘要槽位]" 会被 ai_section 误命中，把思考碎片当摘要落盘。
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

// 匹配段头行（如 "timeline:" / "timeline：" / "Timeline:"，忽略大小写与前后空白），
// 命中时把冒号后的剩余内容写进 rest
static bool ai_slot_tag_line( const std::string &line, const std::string &tag, std::string &rest )
{
    if( line.size() < tag.size() ) {
        return false;
    }
    for( std::size_t i = 0; i < tag.size(); ++i ) {
        char a = line[i];
        if( a >= 'A' && a <= 'Z' ) {
            a = static_cast<char>( a - 'A' + 'a' );
        }
        if( a != tag[i] ) {
            return false;
        }
    }
    std::size_t p = tag.size();
    while( p < line.size() && ( line[p] == ' ' || line[p] == '\t' ) ) {
        ++p;
    }
    if( p >= line.size() ) {
        return false;
    }
    if( line[p] == ':' ) {
        p += 1;
    } else if( line.compare( p, 3, "：" ) == 0 ) {
        p += 3;
    } else {
        return false;
    }
    rest = ai_trim( line.substr( p ) );
    return true;
}

// unresolved 行的 since 排序键：tier 0=完整日期（年+季+日），1=仅日号，2=无法解析（沉底）。
// 不调用 ai_parse_time_stamp_ex()：它强制要求 [... HH:MM] 格式，会漏判 since=第1年 冬 第87日。
struct ai_unresolved_key {
    int tier = 2;
    int year = 0;
    int season_idx = 0;
    int day = 0;
};

static ai_unresolved_key ai_parse_unresolved_since_key( const std::string &line )
{
    ai_unresolved_key k;
    // rfind：topic= 正文里偶然出现 since= 时不误取前面的
    const std::size_t sp = line.rfind( "since=" );
    if( sp == std::string::npos ) {
        return k;
    }
    std::string s = ai_trim( line.substr( sp + 6 ) );
    // 去掉尾部标点（；。，;.,），按整串比较，避免逐字节截断多字节字符
    static const char *const trailing[] = { "；", "。", "，", ";", ".", "," };
    for( ;; ) {
        bool cut = false;
        for( const char *t : trailing ) {
            const std::string tt( t );
            if( s.size() >= tt.size() && s.compare( s.size() - tt.size(), tt.size(), tt ) == 0 ) {
                s.erase( s.size() - tt.size() );
                cut = true;
                break;
            }
        }
        if( !cut ) {
            break;
        }
        s = ai_trim( s );
    }
    if( s.empty() ) {
        return k;
    }
    // 在 pos 处解析十进制非负整数；无数字返回 npos
    auto parse_uint_at = []( const std::string &t, std::size_t pos, int &out ) -> std::size_t {
        std::size_t p = pos;
        while( p < t.size() && ( t[p] == ' ' || t[p] == '\t' ) ) {
            ++p;
        }
        std::size_t q = p;
        int v = 0;
        while( q < t.size() && t[q] >= '0' && t[q] <= '9' ) {
            v = v * 10 + ( t[q] - '0' );
            ++q;
        }
        if( q == p ) {
            return std::string::npos;
        }
        out = v;
        return q;
    };
    // 「第<year>年」（「第」3 字节、「年」3 字节）
    bool has_year = false;
    int year = 0;
    std::size_t pos_year = s.find( "年" );
    if( pos_year != std::string::npos ) {
        const std::size_t di = s.rfind( "第", pos_year );
        if( di != std::string::npos ) {
            int v = 0;
            std::size_t q = parse_uint_at( s, di + 3, v );
            if( q != std::string::npos ) {
                std::size_t r = q;
                while( r < s.size() && ( s[r] == ' ' || s[r] == '\t' ) ) {
                    ++r;
                }
                if( r == pos_year ) {
                    year = v;
                    has_year = true;
                }
            }
        }
    }
    // 季节：中文 春夏秋冬 或英文 Spring/Summer/Autumn/Fall/Winter（大小写不敏感），
    // 兼容「冬季」「春季」等带「季」写法与前后空格
    int season_idx = -1;
    {
        std::string lower = s;
        for( char &c : lower ) {
            if( c >= 'A' && c <= 'Z' ) {
                c = static_cast<char>( c - 'A' + 'a' );
            }
        }
        struct season_entry {
            const char *word;
            int idx;
        };
        static const season_entry table[] = {
            { "春", 0 }, { "夏", 1 }, { "秋", 2 }, { "冬", 3 },
            { "spring", 0 }, { "summer", 1 }, { "autumn", 2 }, { "fall", 2 }, { "winter", 3 },
        };
        for( const season_entry &e : table ) {
            if( lower.find( e.word ) != std::string::npos ) {
                season_idx = e.idx;
                break;
            }
        }
    }
    // 「第<day>日」：从年份之后开始找，避免把年份数字当日号
    int day = 0;
    bool has_day = false;
    std::size_t p = has_year ? pos_year + 3 : 0;
    while( ( p = s.find( "第", p ) ) != std::string::npos ) {
        int v = 0;
        std::size_t q = parse_uint_at( s, p + 3, v );
        if( q != std::string::npos ) {
            std::size_t r = q;
            while( r < s.size() && ( s[r] == ' ' || s[r] == '\t' ) ) {
                ++r;
            }
            if( r + 3 <= s.size() && s.compare( r, 3, "日" ) == 0 ) {
                day = v;
                has_day = true;
                break;
            }
        }
        p += 3;
    }
    if( has_day && day > 0 && has_year ) {
        k.tier = 0;
        k.year = year;
        k.season_idx = season_idx >= 0 ? season_idx : 0;
        k.day = day;
    } else if( has_day && day > 0 ) {
        k.tier = 1;
        k.year = 0;
        k.season_idx = 0;
        k.day = day;
    }
    return k;
}

// 校验并规范模型返回的摘要槽位（timeline + unresolved）：
//   - 去掉 ``` 围栏行、Markdown 标题行与空行
//   - timeline: 必须出现在 unresolved: 之前，且至少一行有效事件
//   - unresolved: 只保留以 "topic=" 开头的行，遇到其他非空行（注：/以上为总结）截断后续
// 返回 false 时调用方不得覆盖旧摘要（防止截断残片把旧摘要冲掉）。
static bool ai_sanitize_and_validate_slots( std::string &slots )
{
    std::vector<std::string> raw_lines;
    {
        std::size_t pos = 0;
        while( pos < slots.size() ) {
            std::size_t nl = slots.find( '\n', pos );
            if( nl == std::string::npos ) {
                nl = slots.size();
            }
            raw_lines.push_back( slots.substr( pos, nl - pos ) );
            pos = nl + 1;
        }
    }
    std::vector<std::string> timeline_lines;
    std::vector<std::string> unresolved_lines;
    int state = 0; // 0=尚未见到 timeline:，1=timeline 段，2=unresolved 段
    for( std::string line : raw_lines ) {
        line = ai_trim( line );
        if( line.empty() ) {
            continue;
        }
        // 去掉 Markdown 代码块围栏（``` / ```text）
        if( line.rfind( "```", 0 ) == 0 ) {
            continue;
        }
        if( state == 0 ) {
            std::string rest;
            if( ai_slot_tag_line( line, "timeline", rest ) ) {
                state = 1;
                if( !rest.empty() ) {
                    timeline_lines.push_back( rest );
                }
            }
            continue;
        }
        if( state == 1 ) {
            std::string rest;
            if( ai_slot_tag_line( line, "unresolved", rest ) ) {
                state = 2;
                if( rest.rfind( "topic=", 0 ) == 0 ) {
                    unresolved_lines.push_back( rest );
                }
                continue;
            }
            // 跳过 Markdown 标题行（### 等）
            if( line[0] == '#' ) {
                continue;
            }
            timeline_lines.push_back( line );
            continue;
        }
        if( state == 2 ) {
            if( line.rfind( "topic=", 0 ) != 0 ) {
                break;
            }
            unresolved_lines.push_back( line );
        }
    }
    if( timeline_lines.empty() || state < 2 ) {
        return false;
    }
    // unresolved 按 since 从早到晚排序：同日或无法解析的条目靠 stable_sort 保持原有相对顺序
    std::stable_sort( unresolved_lines.begin(), unresolved_lines.end(),
    []( const std::string &a, const std::string &b ) {
        const ai_unresolved_key ka = ai_parse_unresolved_since_key( a );
        const ai_unresolved_key kb = ai_parse_unresolved_since_key( b );
        return std::tie( ka.tier, ka.year, ka.season_idx, ka.day ) <
               std::tie( kb.tier, kb.year, kb.season_idx, kb.day );
    } );
    std::string out = "timeline:\n";
    for( const std::string &l : timeline_lines ) {
        out += l + "\n";
    }
    out += "unresolved:\n";
    for( const std::string &l : unresolved_lines ) {
        out += l + "\n";
    }
    slots = ai_trim( out );
    return true;
}

// finish_reason 日志：只在非 stop 且非空时记一行，length 直接标注「输出被截断」
static void ai_log_finish_reason( const std::string &tag, const std::string &finish_reason )
{
    if( finish_reason.empty() || finish_reason == "stop" ) {
        return;
    }
    std::ofstream log( ai_chat_log_path(), std::ios::app );
    if( log.is_open() ) {
        log << tag << " finish_reason=" << finish_reason;
        if( finish_reason == "length" ) {
            log << "（输出被截断）";
        }
        log << "\n";
    }
}

// 处理一个已到终态（Completed / Failed）的后台任务：解析、写盘、更新内存、写日志。
// 失败/解析为空/写盘失败一律不推进游标。只记日志，绝不弹窗。
static void ai_bg_finish_task( ai_bg_compress_task &task )
{
    const network::RequestStatus st = network::get_status( task.id );
    const network::RequestResult res = network::get_result( task.id );
    if( st != network::RequestStatus::Completed ) {
        std::ofstream log( ai_chat_log_path(), std::ios::app );
        if( log.is_open() ) {
            log << "[后台压缩] [" << task.model << "] [http " << res.http_code << "] 请求失败 "
                << ai_elapsed_text( res.elapsed_ms );
            if( !res.error_message.empty() ) {
                log << "：" << res.error_message;
            }
            log << "（游标未推进）\n";
        }
        return;
    }
    int p_tok = 0;
    int c_tok = 0;
    std::string finish_reason;
    const std::string raw = ai_strip_think_tags(
                                network::parse_pollinations_response( res.response_body, false,
                                        &p_tok, &c_tok, nullptr, nullptr, &finish_reason ) );
    ai_log_finish_reason( "[后台压缩]", finish_reason );
    {
        std::ofstream log( ai_chat_log_path(), std::ios::app );
        if( log.is_open() ) {
            log << "[后台压缩] [" << task.model << "] [http " << res.http_code << "] ";
            if( raw.empty() ) {
                log << "解析为空 " << ai_elapsed_text( res.elapsed_ms )
                    << "，原始响应：" << res.response_body.substr( 0, 200 ) << "\n";
            } else {
                log << "正常解析 " << ai_elapsed_text( res.elapsed_ms ) << "\n";
            }
        }
    }
    std::string new_slots = ai_section( raw, "[摘要槽位]", "" );
    if( raw.empty() || !ai_sanitize_and_validate_slots( new_slots ) ) {
        ai_memory_log( "[后台压缩] 模型未返回有效摘要槽位，游标未推进" );
        return;
    }
    {
        ai_token_tally &tally = g_ai_token_tally[task.npc_id];
        tally.compress_tokens += p_tok + c_tok;
        tally.compress_context_tokens += p_tok;
        ++tally.compress_requests;
    }
    {
        std::ofstream log( ai_chat_log_path(), std::ios::app );
        if( log.is_open() ) {
            log << "[压缩] usage：输入 " << p_tok << " / 输出 " << c_tok
                << "（共 " << ( p_tok + c_tok ) << "）\n";
        }
    }
    const std::filesystem::path mem_path = std::filesystem::u8path( task.mem_path );
    const std::filesystem::path summary_path = std::filesystem::u8path( task.summary_path );
    // 落盘前检查：后台请求期间玩家或外部改过记忆/摘要文件则放弃本轮，不覆盖外部修改
    if( ai_file_mtime( mem_path ) != task.mem_mtime ||
        ai_file_mtime( summary_path ) != task.summary_mtime ) {
        ai_memory_log( "[后台压缩] 记忆或摘要文件在后台请求期间被外部修改，放弃本轮落盘（游标未推进）：" +
                       mem_path.u8string() );
        return;
    }
    ai_summary_block new_blk;
    new_blk.slots = new_slots;
    new_blk.has_sections = true;
    // 双文件原子写：两份 .tmp 写完整后，先替换摘要再替换带新游标的记忆文件
    const bool wrote = ai_atomic_write_pair( summary_path,
    [&]( std::ofstream & out ) {
        ai_summary_write_body( out, task.npc_name, task.npc_id, new_blk );
    }, mem_path,
    [&]( std::ofstream & out ) {
        ai_memory_write_body( out, task.npc_name, task.npc_id, task.hist, task.end );
    } );
    if( !wrote ) {
        ai_memory_log( "[后台压缩] 摘要/历史原子写盘未全部完成，游标保持磁盘原值，本轮结束" );
        return;
    }
    // 同步内存：仅当存档未变、NPC 仍能按 ID 找到且名字/路径一致
    npc *target = nullptr;
    if( g != nullptr && ai_save_identity_matches( task.save_identity ) ) {
        target = g->find_npc( character_id( task.npc_id ) );
    }
    if( target != nullptr && target->get_name() == task.npc_name &&
        ai_memory_file( *target ).u8string() == task.mem_path ) {
        target->ai_chat_slots = new_slots;
        target->ai_chat_cursor = task.end;
    }
    if( const auto tally_it = g_ai_token_tally.find( task.npc_id );
        tally_it != g_ai_token_tally.end() ) {
        tally_it->second.context_tokens = 0;
        tally_it->second.compress_context_tokens = 0;
    }
    {
        std::ofstream log( ai_chat_log_path(), std::ios::app );
        if( log.is_open() ) {
            log << "[后台压缩] 自动·全量重算：并入 [0," << task.end << ") 共 " << task.end
                << " 条，游标 → " << task.end << "，原文全量保留 " << task.hist.size() << " 条\n";
            log << "[摘要] [" << task.model << "] slots:\n" << new_slots << "\n";
        }
    }
}

// 同 NPC 已有后台压缩时，等待它安全落盘（可 ESC 取消该后台任务）
static ai_bg_wait_result ai_wait_bg_task_for_npc( npc &who, dialogue_window *d_win )
{
    const int npc_id = who.getID().get_value();
    const std::string mem = ai_memory_file( who ).u8string();
    network::RequestId found = 0;
    for( const auto &pair : g_ai_bg_compress ) {
        if( pair.second.npc_id == npc_id && pair.second.mem_path == mem ) {
            found = pair.first;
            break;
        }
    }
    if( found == 0 ) {
        return ai_bg_wait_result::none;
    }
    const ai_wait_status ws = ai_wait_request_with_esc( found, d_win, _( "正在完成上次记忆整理" ) );
    if( ws == ai_wait_status::cancelled ) {
        const network::RequestResult res = network::get_result( found );
        {
            std::ofstream log( ai_chat_log_path(), std::ios::app );
            if( log.is_open() ) {
                log << "[压缩] [已取消] " << ai_elapsed_text( res.elapsed_ms )
                    << "（后台任务已中止，游标未推进）\n";
            }
        }
        network::release_request( found );
        g_ai_bg_compress.erase( found );
        return ai_bg_wait_result::cancelled;
    }
    const auto it = g_ai_bg_compress.find( found );
    if( it != g_ai_bg_compress.end() ) {
        ai_bg_finish_task( it->second );
        network::release_request( found );
        g_ai_bg_compress.erase( it );
    }
    return ai_bg_wait_result::done;
}

// 主循环轮询：推进后台压缩任务到终态时静默落盘；无任务时零开销返回。
void ai_poll_background_tasks()
{
    if( g_ai_bg_compress.empty() ) {
        return;
    }
    for( auto it = g_ai_bg_compress.begin(); it != g_ai_bg_compress.end(); ) {
        ai_bg_compress_task &task = it->second;
        const network::RequestStatus st = network::get_status( task.id );
        if( st != network::RequestStatus::Completed && st != network::RequestStatus::Failed ) {
            ++it;
            continue;
        }
        if( !ai_save_identity_matches( task.save_identity ) ) {
            std::ofstream log( ai_chat_log_path(), std::ios::app );
            if( log.is_open() ) {
                log << "[后台压缩] 丢弃过期结果（存档已切换或退出）：[" << task.model << "]\n";
            }
            network::release_request( task.id );
            it = g_ai_bg_compress.erase( it );
            continue;
        }
        ai_bg_finish_task( task );
        network::release_request( task.id );
        it = g_ai_bg_compress.erase( it );
    }
}

// 退出 / 读档 / 新建世界 / 回主菜单时清理所有后台任务：取消未完成的请求并释放记录，
// 避免旧存档的压缩结果写进新存档。
void ai_clear_background_tasks()
{
    // 主动发言与后台压缩同生命周期：读档/退出/新建世界时一并清空
    // （调用点保证在 network::cleanup() 之前执行）
    ai_proactive_clear_tasks();
    // 换档/退出时失效表情元数据缓存（目录扫描 + manifest），避免跨档残留
    clear_character_expression_cache();
    if( g_ai_bg_compress.empty() ) {
        return;
    }
    for( const auto &pair : g_ai_bg_compress ) {
        network::release_request( pair.first );
    }
    g_ai_bg_compress.clear();
}

// 把一条用户消息开头的时间戳换算成「绝对天数」（用于压缩输入分桶）：
//   正常世界：((year-1)*4 + season_idx) * season_len + (day-1)，日期串与绝对天一一对应；
//   永恒季节：年不换季，day 每 season_len 天回绕，用 wrap_in_year 记录年内第几圈，
//             ((year-1)*4 + wrap_in_year) * season_len + (day-1) 得到单调递增的相对天数。
// 旧格式（缺年季）或无法识别返回 -1（归入「日期未知」桶，不猜日期）。
// prev_year / prev_day / wrap_in_year 由调用方按历史顺序跨消息维护。
static int ai_compress_abs_day( const std::string &content, bool eternal, int season_len,
                                int &prev_year, int &prev_day, int &wrap_in_year )
{
    int year = 0, season_idx = 0, day = 0, hour = 0, minute = 0;
    bool has_year_season = false;
    if( !ai_parse_time_stamp_ex( content, year, season_idx, day, hour, minute, has_year_season ) ||
        !has_year_season ) {
        return -1;
    }
    if( eternal ) {
        if( year > prev_year ) {
            wrap_in_year = 0;
        } else if( year == prev_year && prev_day > 0 && day < prev_day ) {
            wrap_in_year = std::min( 3, wrap_in_year + 1 );
        }
        prev_year = year;
        prev_day = day;
        return ( ( year - 1 ) * 4 + wrap_in_year ) * season_len + ( day - 1 );
    }
    prev_year = year;
    prev_day = day;
    return ( ( year - 1 ) * 4 + season_idx ) * season_len + ( day - 1 );
}

// 两种模式，只差「保留多少原文」：
//   手动（manual=true）：玩家在对话界面按「整理记忆」，忽略压缩间隔阈值，
//       保留最近「手动压缩保留轮数」轮原文做衔接，其余并入摘要；返回一句结果说明。
//   自动（manual=false）：对话结束时检查，攒满「记忆压缩间隔轮数」才动手，
//       全部压完（游标推到历史末尾），静默返回空串。
// 分层记忆：原文全量保留（不再截断）；每次压缩都只依据完整原文从零重建【结构化摘要】，
// 不把旧摘要喂给压缩模型——旧摘要会锚定模型，让它沿旧写法微调而不是重新提炼。
static std::string ai_compress_if_needed( npc &who, bool manual, dialogue_window *d_win = nullptr )
{
    // 并发互斥：同一 NPC 已有后台自动压缩在跑时，手动整理先等它安全落盘（可按 ESC 取消），
    // 自动触发直接跳过；杜绝同时读写 _summary.txt 与 ai_chat_cursor 的覆盖冲突。
    if( ai_bg_has_task_for_npc( who ) ) {
        if( !manual ) {
            std::ofstream log( ai_chat_log_path(), std::ios::app );
            if( log.is_open() ) {
                log << "[后台压缩] 已有任务进行中，跳过重复提交\n";
            }
            return "";
        }
        if( ai_wait_bg_task_for_npc( who, d_win ) == ai_bg_wait_result::cancelled ) {
            return "已取消整理，记忆保持原样。";
        }
    }
    // 以文件为唯一真相源：压缩前重读历史，玩家在对话间隙的修改在此生效
    if( std::optional<std::vector<std::pair<std::string, std::string>>> from_file =
            ai_memory_load( who ) ) {
        who.ai_chat_history = std::move( *from_file );
    }
    std::vector<std::pair<std::string, std::string>> &hist = who.ai_chat_history;
    const std::pair<std::size_t, std::size_t> win = ai_history_window();
    // 两种模式，保留量语义分开：
    //   手动（按「整理记忆」）：保留最近「手动压缩保留轮数」轮原文做衔接，其余并入摘要；
    //   自动（对话结束触发）：全压，游标直接推到历史末尾，注入端只剩摘要 + 之后的新对话。
    // 自动不再沿用注入窗口：若沿用，压完仍留 N 条原文，而注入端也取尾部 N 条，
    // 两边按同一把尺子切不同的区间，必然重叠。
    const std::size_t keep_msgs = manual
                                  ? static_cast<std::size_t>( std::max( 1, get_option<int>( "手动压缩保留轮数" ) ) ) * 2
                                  : 0;
    const std::size_t compress_threshold = win.second;
    // 每次压缩都从完整原文重建，不再维护增量游标与周期性全量重算的二级机制。

    // 自动压缩的间隔按「距上次压缩游标之后新增的条数」算，不是历史总长。
    // 原文全量保留、总长只增不减；若拿总长比阈值，一旦越过阈值就每次对话结束都压，
    // 且压完游标落末尾后重复调用仍满足条件 → 同一批连压多次。游标钳到总长内防减下溢。
    const std::size_t safe_cursor = std::min( who.ai_chat_cursor, hist.size() );
    if( !manual && hist.size() - safe_cursor < compress_threshold ) {
        return "";   // 距上次压缩未攒够设定轮数，留到下次对话结束再判断
    }
    if( hist.size() <= keep_msgs ) {
        return manual ? string_format( "没有可整理的旧对话（当前 %d 条，保留 %d 条）",
                                       static_cast<int>( hist.size() ),
                                       static_cast<int>( keep_msgs ) ) : "";
    }
    // 保留条数比历史还长时 end 取 hist.size()，避免无符号下溢成天文数字
    const std::size_t end = hist.size() > keep_msgs ? hist.size() - keep_msgs : hist.size();

    const std::string player_name = get_player_character().get_name();
    const std::string npc_name = who.get_name();

    // 按消息时间戳预分桶：把日期推算从模型侧挪到 C++ 侧，降低小模型/推理模型的出错率。
    // AI 回复没有自己的时间戳，沿用前一条用户消息的日期；用户消息缺时间戳同样沿用。
    const bool eternal = calendar::eternal_season();
    const int season_len = std::max( 1, to_days<int>( calendar::season_length() ) );
    std::vector<int> msg_abs_day( end, -1 );
    int latest_abs_day = -1;
    {
        int prev_year = 0;
        int prev_day = 0;
        int wrap_in_year = 0;
        int cur_abs_day = -1;
        for( std::size_t i = 0; i < end; ++i ) {
            if( hist[i].first == "user" ) {
                const int ad = ai_compress_abs_day( hist[i].second, eternal, season_len,
                                                    prev_year, prev_day, wrap_in_year );
                if( ad >= 0 ) {
                    cur_abs_day = ad;
                }
            }
            msg_abs_day[i] = cur_abs_day;
            if( cur_abs_day > latest_abs_day ) {
                latest_abs_day = cur_abs_day;
            }
        }
    }
    // 每条前缀 [#n] 标明先后顺序：对话是模态的，同一场对话里游戏时间不推进，
    // 多条消息时间戳会完全相同，只靠时间戳模型分不出先后。
    // 索引即归类结果：0=当天、1=1-7日前、2=8日前以上、3=日期未知。
    // 输出顺序统一为从早到晚：日期未知 → 8日前以上 → 1-7日前 → 当天，
    // 与提示词的输入说明、输出 timeline 层级、示例顺序保持一致。
    static const char *const bucket_headers[4] = {
        "【当天】", "【1-7日前】", "【8日前以上】", "【日期未知】"
    };
    static const int bucket_order[4] = { 3, 2, 1, 0 };
    std::string bucket_body[4];
    int batch_seq = 0;
    for( std::size_t i = 0; i < end; ++i ) {
        int bucket = 3;
        if( msg_abs_day[i] >= 0 && latest_abs_day >= 0 ) {
            const int diff = latest_abs_day - msg_abs_day[i];
            if( diff <= 0 ) {
                bucket = 0;
            } else if( diff <= 7 ) {
                bucket = 1;
            } else {
                bucket = 2;
            }
        }
        bucket_body[bucket] += string_format( "[#%d] %s%s\n", ++batch_seq,
                                              hist[i].first == "user"
                                                  ? string_format( "%s：", player_name ) : std::string( "AI：" ),
                                              hist[i].second );
    }
    std::string batch;
    for( int k = 0; k < 4; ++k ) {
        const int b = bucket_order[k];
        if( bucket_body[b].empty() ) {
            continue;
        }
        batch += bucket_headers[b];
        batch += "\n";
        batch += bucket_body[b];
    }
    // 代码槽：只放快照抓不到或需固化的派生量（CDDA 无游戏侧承诺状态，承诺/偏好由模型抽取）
    const std::string mode_hint =
        "【分段说明】上面的旧对话已按消息时间戳从早到晚分段："
        "【日期未知】【8日前以上】【1-7日前】【当天】，没有消息的段已省略；"
        "段内按 [#n] 顺序排列，请直接按所在段归类，不要自行推算日期。";

    // 压缩只记「发生过什么、还欠着什么」。口癖/动作/语气由每轮的人设提供，
    // 压缩再存一份低质量副本只会把它们固化成死动作，故不设人格回执段。
    // 精简跨模型版本：只保留任务、禁止项、四段输入说明、固定输出结构与示例。
    const std::string compress_system =
        "【角色与输入】\n"
        "你是记忆压缩器，负责把「" + npc_name + "」与「" + player_name + "」的旧对话压成一份长期摘要。\n"
        "- 称谓映射：输入中「" + player_name + "：」为玩家，「AI：」为「" + npc_name + "」；"
        "输出一律使用「" + npc_name + "」和「" + player_name + "」，禁止出现「NPC」「AI」。\n"
        "- 输入结构：旧对话已按时间戳从早到晚分为【日期未知】【8日前以上】【1-7日前】【当天】四段；无对应消息的段已省略。\n"
        "\n"
        "【一、输出协议（硬性校验）】\n"
        "- 结构固定：严格以英文方括号 [摘要槽位] 开头，只包含 timeline: 与 unresolved: 两段；"
        "禁止使用 ``` 代码块，禁止新增第三段标签，禁止在开头或末尾加任何解释。\n"
        "- 行格式：每项独占一行；timeline: 按时间从早到晚排列，unresolved: 按 since 从早到晚排列。\n"
        "- 解析保护：unresolved: 下每行必须直接以 topic= 开头，中间严禁留空行、小标题或说明。\n"
        "\n"
        "【二、内容筛选（记什么 / 不记什么）】\n"
        "- 事实底线：只依据输入，不编造、不脑补未明说的后续（如只提开始制作而未提完成，勿写“随后换上”）；只记明确发生过的事、明确没办的事。\n"
        "- 必须保留（剥壳留核）：事件轮廓、主线转折、决策与结果、核心因果；"
        "明确产生的承诺、欠账、交换条件、赌约，以及明确表达的偏好/禁忌（剥离撒娇、动作与语气，只留核心结论，"
        "如“" + player_name + "答应以一份甜食作回报”“" + npc_name + "嫌糊状水果口感不佳”）；"
        "若某具体物品是未决约定/交易的核心标的，或被明确点名喜欢/排斥，保留其本名。\n"
        "- 严禁写入：身份设定、性格关系、态度评价、口癖、神态语气、台词原文；"
        "纯互动动作本身（如摸头、捏脸、脸红、卖萌）；"
        "当前时刻、周围无关生物、瞬时状态或数值（伤痛体感、疲劳、制作进度百分比）；"
        "逐项罗列的穿着、装备、食物或随身物品清单；纯粹寒暄与反复点菜。\n"
        "- 禁止空壳句：日常三餐与物资整理可用概括词代替，但严禁压成无信息的空壳句（禁止仅写“评价三餐”“询问XX并作答”）。\n"
        "\n"
        "【三、时间归档与日期格式】\n"
        "- 分段映射（严禁同一段日期在多档重复输出）：\n"
        "  · 【日期未知】→ 归入 ① 并排在最前，时间戳照原样只写「第M日」（勿补年季；整段仅为无价值寒暄可略去）；\n"
        "  · 【8日前以上】→ ①；【1-7日前】→ ②；【当天】→ ③。\n"
        "- 日期写法：输入带年季时写全「第N年 季 第M日」；跨季跨年起止各写全（如 第1年 冬 第89日到第2年 春 第2日）。\n"
        "- 时段定义：早上6-12 / 中午12-18 / 晚上18-22 / 深夜22-6。\n"
        "\n"
        "【四、分段细则】\n"
        "1. timeline:（越早越粗，块内多件事用分号「；」并列）\n"
        "  · ① 8日前以上：按 7–30 天或重要阶段合并为少量几行「第N年 季 第A日到第B日发生：...」；"
        "只留事件轮廓、主线转折及 unresolved 核心因果。\n"
        "  · ② 1-7日前：按连续几日合并为少量几行「第N年 季 第A日到第B日发生：...」（单日写「第N年 季 第M日发生：...」）；"
        "只留结果、决定，以及仍相关的约定或明确偏好结论，省略纯问答与闲聊。\n"
        "  · ③ 当天：按时段写「第N年 季 第M日 时段：...」；同一天同一时段只允许占一行（禁止拆行），"
        "写清核心问答结果、约定/欠账/交换条件与具体偏好结论。\n"
        "2. unresolved:（格式「topic=未了结的事；since=第N年 季 第M日」）\n"
        "  · 收录范围：1）主线目标与明确要办的事；2）双方明确说出口（含半开玩笑）的轻量约定、欠账或交换条件，"
        "此类在 topic 内容末尾加「（口头小事）」以区分于实际任务。\n"
        "  · 核销与排除（按 [#n] 先后顺序判断）：随口反问、猜测、纯情绪不列；"
        "后续已办完、明确兑现/抵账/说算了、或前提失效的不列；"
        "原计划因新情况变更时，只保留最新计划并删去旧目标；"
        "来自【8日前以上】段且后续未再提起的「（口头小事）」不再列入。\n"
        "  · 上限与淘汰：总条数最多 5 条，其中「（口头小事）」最多 2 条；"
        "超出时优先保留主线与较新事项，丢弃最早或最轻的「（口头小事）」。\n"
        "  · 空段处理：没有未了事项时只保留「unresolved:」一行，不要写“无”或“暂无”。\n"
        "\n"
        "【五、示例（架空内容，仅学格式与详略，严禁照抄）】\n"
        "[摘要槽位]\n"
        "timeline:\n"
        "第1年 秋 第12日到第25日发生：" + player_name + "与" + npc_name + "在南区修理皮卡并商定入冬前囤积木柴\n"
        "第1年 冬 第2日到第5日发生：两人在诊所取药后返回据点；" + player_name + "决定暂缓去东边仓库找卡车备胎，先加固围栏\n"
        "第1年 冬 第7日 早上：" + player_name + "检查发电机余油，" + npc_name + "提醒趁天冷前多备木柴；" + npc_name + "表示喜欢烤土豆、不喜欢凉罐头\n"
        "第1年 冬 第7日 晚上：" + player_name + "清理周边带回补给，两人吃晚饭并商定先修好轮胎再去东边仓库；" + player_name + "答应事后分" + npc_name + "一块巧克力作回报\n"
        "unresolved:\n"
        "topic=前往东边仓库搜寻卡车备胎；since=第1年 冬 第5日\n"
        "topic=入冬前囤积足够过冬的木柴；since=第1年 冬 第7日\n"
        "topic=" + player_name + "分给" + npc_name + "一块巧克力作回报（口头小事）；since=第1年 冬 第7日\n"
        "\n"
        "照示例只输出 [摘要槽位] 这一块。";
    const std::string compress_user =
        "【旧对话】\n"
        "（每行前缀 [#n] 表示先后顺序；同一时间戳的多条按 n 递增判先后）\n" +
        batch + "\n" + mode_hint;

    // 压缩走独立服务商，三项全部单独读取，不沿用对话的地址/密钥/模型。
    // 地址没填就跳过压缩——历史保持原样，比发一个注定失败的请求干净
    network::RequestConfig compress_cfg;
    compress_cfg.base_url = get_option<std::string>( "压缩API地址" );
    compress_cfg.api_key = get_option<std::string>( "压缩密钥" );
    compress_cfg.model = get_option<std::string>( "压缩模型名称" );
    compress_cfg.temperature = get_option<float>( "记忆压缩温度" );
    compress_cfg.no_fallback = true;
    ai_apply_thinking_mode( compress_cfg, get_option<int>( "压缩思考模式" ),
                            get_option<int>( "压缩思考强度" ) );
    if( compress_cfg.base_url.empty() ) {
        std::ofstream log( ai_chat_log_path(), std::ios::app );
        if( log.is_open() ) {
            log << "[压缩] 未配置「压缩API地址」，本次跳过\n";
        }
        return manual ? "未配置「压缩API地址」，已跳过整理。" : "";
    }
    network::RequestId cid =
        network::start_pollinations_request( compress_system, {}, compress_user, compress_cfg );
    // 自动压缩（manual=false）：真·后台异步——把路径/名字/ID/原文副本做成纯值快照后立即返回，
    // 不等待、不阻塞游戏；完成由主循环 ai_poll_background_tasks() 静默落盘。
    if( !manual ) {
        ai_bg_compress_task task;
        task.id = cid;
        task.npc_id = who.getID().get_value();
        task.npc_name = npc_name;
        task.mem_path = ai_memory_file( who ).u8string();
        task.summary_path = ai_summary_file( who ).u8string();
        task.mem_mtime = ai_file_mtime( std::filesystem::u8path( task.mem_path ) );
        task.summary_mtime = ai_file_mtime( std::filesystem::u8path( task.summary_path ) );
        task.hist = hist;
        task.end = end;
        task.model = compress_cfg.model;
        task.save_identity = ai_current_save_identity();
        g_ai_bg_compress[cid] = std::move( task );
        {
            std::ofstream log( ai_chat_log_path(), std::ios::app );
            if( log.is_open() ) {
                log << "[后台压缩] 已提交 [" << compress_cfg.model << "] 并入 [0," << end
                    << ") 共 " << end << " 条，原文全量保留 " << hist.size()
                    << " 条（游标待完成后推进）\n";
            }
        }
        return "";
    }
    std::string raw;
    int c_prompt = 0;
    int c_completion = 0;
    std::string finish_reason;
    const ai_wait_status cwait = ai_wait_request_with_esc( cid, d_win, _( "正在整理记忆" ) );
    if( cwait == ai_wait_status::completed ) {
        const network::RequestResult res = network::get_result( cid );
        {
            std::ofstream log( ai_chat_log_path(), std::ios::app );
            if( log.is_open() ) {
                log << "[压缩 http " << res.http_code << "] "
                    << ai_elapsed_text( res.elapsed_ms ) << "\n";
            }
        }
        raw = network::parse_pollinations_response( res.response_body, false,
                &c_prompt, &c_completion, nullptr, nullptr, &finish_reason );
        ai_log_finish_reason( "[压缩]", finish_reason );
        network::release_request( cid );
    } else if( cwait == ai_wait_status::cancelled ) {
        const network::RequestResult res = network::get_result( cid );
        {
            std::ofstream log( ai_chat_log_path(), std::ios::app );
            if( log.is_open() ) {
                log << "[压缩] [已取消] "
                    << ai_elapsed_text( res.elapsed_ms ) << "\n";
            }
        }
        network::release_request( cid );
        return manual ? "已取消整理，记忆保持原样。" : "";
    } else {
        const network::RequestResult res = network::get_result( cid );
        {
            std::ofstream log( ai_chat_log_path(), std::ios::app );
            if( log.is_open() ) {
                log << "[压缩 http " << res.http_code << "] 请求失败 "
                    << ai_elapsed_text( res.elapsed_ms );
                if( !res.error_message.empty() ) {
                    log << "：" << res.error_message;
                }
                log << "\n";
            }
        }
        network::release_request( cid );
        return manual ? "整理失败：压缩请求出错，记忆保持原样。" : "";
    }
    // 解析模型输出的摘要槽位（到文末）：先剥离 <think> 再校验 timeline/unresolved 结构
    raw = ai_strip_think_tags( raw );
    std::string new_slots = ai_section( raw, "[摘要槽位]", "" );
    if( !ai_sanitize_and_validate_slots( new_slots ) ) {
        return manual ? "整理失败：模型未返回有效摘要槽位，记忆保持原样。" : "";
    }
    ai_usage_accumulate( who, c_prompt, c_completion, true );
    {
        std::ofstream log( ai_chat_log_path(), std::ios::app );
        if( log.is_open() ) {
            log << "[压缩] usage：输入 " << c_prompt << " / 输出 " << c_completion
                << "（共 " << ( c_prompt + c_completion ) << "）\n";
        }
    }

    ai_summary_block new_blk;
    new_blk.slots = new_slots;
    new_blk.has_sections = true;

    // 先落盘（摘要 + 记忆文件头游标，两份 .tmp 写完后先摘要后记忆文件原子替换），成功后再改内存
    const bool wrote_pair = ai_atomic_write_pair( ai_summary_file( who ),
    [&]( std::ofstream & out ) {
        ai_summary_write_body( out, who.get_name(), who.getID().get_value(), new_blk );
    }, ai_memory_file( who ),
    [&]( std::ofstream & out ) {
        ai_memory_write_body( out, who.get_name(), who.getID().get_value(), hist, end );
    } );
    if( !wrote_pair ) {
        std::ofstream log( ai_chat_log_path(), std::ios::app );
        if( log.is_open() ) {
            log << "[压缩] 摘要/历史原子写盘未完成，游标保持磁盘原值，本轮结束\n";
        }
        return manual ? "整理失败：记忆写盘失败（可能被其他程序占用），本轮放弃。" : "";
    }
    who.ai_chat_slots = new_blk.slots;
    who.ai_chat_cursor = end;

    // 压缩是唯一的上下文重置点：请求无状态、模型从不累计上下文，[上下文累计] 只是
    // 本进程累计提交的输入量。压缩后旧窗口被摘要取代，从这里重新起算。
    // 只清两个 context 计数；请求次数与总 token 保留，[本次压缩] 行仍反映历史消耗。
    if( const auto tally_it = g_ai_token_tally.find( who.getID().get_value() );
            tally_it != g_ai_token_tally.end() ) {
        tally_it->second.context_tokens = 0;
        tally_it->second.compress_context_tokens = 0;
    }
    {
        std::ofstream log( ai_chat_log_path(), std::ios::app );
        if( log.is_open() ) {
            log << "[压缩] " << ( manual ? "手动" : "自动" ) << "·全量重算"
                << "：并入 [0," << end << ") 共 " << end
                << " 条，保留 " << keep_msgs << " 条，游标 → " << end
                << "，原文全量保留 " << hist.size() << " 条\n";
            log << "[摘要] [" << compress_cfg.model << "] slots:\n" << new_blk.slots << "\n";
        }
    }
    return manual ? string_format( "整理完成（全量重算）：并入 %d 条旧对话，原文全量保留 %d 条。",
                                   static_cast<int>( end ), static_cast<int>( hist.size() ) ) : "";
}

// ===== 过程总结（Batch 2C）：独立模型配置 + 采样/摘要写入 _journal.txt =====

// 过程总结模型配置：四项独立读取，不沿用对话/压缩的地址、密钥、模型。
// 地址或模型名为空视为未配置；no_fallback 防止 network 回落到通用配置。
static bool ai_journal_config( network::RequestConfig &cfg, std::string &missing )
{
    cfg.base_url = get_option<std::string>( "过程总结API地址" );
    cfg.api_key = get_option<std::string>( "过程总结密钥" );
    cfg.model = get_option<std::string>( "过程总结模型名称" );
    cfg.temperature = get_option<float>( "过程总结温度" );
    cfg.no_fallback = true;
    // 思考模式由「过程总结思考模式」独立控制：默认 0=关闭，
    // 显式带 "thinking":{"type":"disabled"}，避免 deepseek-flash 输出混入上千 reasoning token；
    // 换成不认 thinking 字段的服务时改选 1=不发送 即可。
    ai_apply_thinking_mode( cfg, get_option<int>( "过程总结思考模式" ),
                            get_option<int>( "过程总结思考强度" ) );
    if( cfg.base_url.empty() ) {
        missing = "过程总结API地址";
        return false;
    }
    if( cfg.model.empty() ) {
        missing = "过程总结模型名称";
        return false;
    }
    return true;
}

// 过程总结日志：统一走 ai_chat_log_path()，只记模型名/状态/耗时/用量/正文，绝不写密钥。
static void ai_journal_log( const std::string &line )
{
    std::ofstream log( ai_chat_log_path(), std::ios::app );
    if( log.is_open() ) {
        log << line << "\n";
    }
}

// 过程总结专用提炼 Prompt：只依据带时间戳的游戏消息，第三人称客观简报，100–180 字。
static std::string ai_journal_system_prompt( const std::string &player_name )
{
    return "【任务】\n"
           "你是过程记录员。根据下面给出的带时间戳的游戏消息，写一段该时间段的客观经历简报。\n"
           "\n"
           "【写法】\n"
           "用第三人称、客观简报口吻；以「" + player_name + "」称呼玩家，不出现「你」「我」「NPC」「AI」。\n"
           "只概括该时间段内发生的过程事件：战斗、伤病变化、探索地点、制造/读书/搜刮成果、关键交易或交互、环境突变。\n"
           "同类衣物、食物、种子、杂物或尸体请合并归纳为「多种衣物/食品/种子/多具丧尸尸体」，严禁逐件罗列物品名称清单。\n"
           "把同一件事的多条消息合并成一句，按时间顺序叙述；不要逐条复述消息原文。\n"
           "\n"
           "【严禁】\n"
           "严禁编造输入里没有出现的人物、地点、物品、数量或结果；不确定的细节不写。\n"
           "不写心理活动、不写对话台词、不写评价与建议。\n"
           "\n"
           "【格式】\n"
           "只输出一段中文正文，不要标题、不要列表、不要 Markdown、不要解释。\n"
           "总字数严格控制在 100–180 字。";
}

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
};

// 采样 [min_turn, max_turn] 并在有效事件足够时调用独立模型总结，成功则追加 _journal.txt。
// min_lines：自动=5（不足 5 条暂不总结也不推进游标），手动=1（测试时只要有有效事件就总结）。
// 失败（HTTP/解析/写盘）绝不推进游标；全部为噪声时仅推进游标避免重复空扫。
static ai_journal_run_result ai_journal_summarize( npc &who, int min_turn, int max_turn,
        bool manual, int min_lines, dialogue_window *d_win = nullptr )
{
    ai_journal_run_result out;
    const std::string trigger = manual ? "手动" : "自动";
    network::RequestConfig cfg;
    std::string missing;
    if( !ai_journal_config( cfg, missing ) ) {
        ai_journal_log( "[过程摘要] 未配置，跳过（缺少「" + missing + "」）" );
        out.skipped_unconfigured = true;
        out.ui_text = "未配置「" + missing + "」，已跳过过程总结。";
        return out;
    }
    out.sample = ai_sample_messages_in_range( min_turn, max_turn, who );
    out.model = cfg.model;
    {
        // 用 string_format 而非 stream << int：全局 locale 带千分位分组会把回合号写成 31,585,696
        const std::string sample_line = string_format(
            "[过程采样] 触发=%s 回合区间=[%d, %d] 窗口=[%d, %d] 原始=%d 清洗保留=%d 截断=%s",
            trigger.c_str(), min_turn, max_turn,
            out.sample.window_min_turn, out.sample.window_max_turn,
            out.sample.raw_in_range_count, out.sample.kept_count,
            out.sample.truncated ? "是" : "否" );
        ai_journal_log( sample_line );
    }
    if( out.sample.raw_in_range_count == 0 ) {
        out.no_events = true;
        ai_journal_log( "[过程摘要] 该时间段无游戏消息，跳过" );
        out.ui_text = "该时间段内没有游戏消息，未生成总结。";
        return out;
    }
    if( out.sample.kept_count == 0 ) {
        // 全为噪声：只推进游标，避免下次重复空扫（不写块）
        if( !ai_journal_append( who, max_turn, 0, 0, "" ) ) {
            out.failed = true;
            out.error = "写入 _journal.txt 失败";
            out.ui_text = "写入过程总结日志失败（游标未推进）。";
            return out;
        }
        out.no_events = true;
        ai_journal_log( string_format( "[过程摘要] 采样全部为噪声，仅推进游标 → %d", max_turn ) );
        out.ui_text = string_format( "采样原始 %d 条，清洗后全部为噪声；已推进游标至 %d。",
                                     out.sample.raw_in_range_count, max_turn );
        return out;
    }
    if( out.sample.kept_count < min_lines ) {
        out.too_few = true;
        ai_journal_log( string_format( "[过程摘要] 有效事件 %d 条，不足 %d 条，暂不总结，游标不变",
                                       out.sample.kept_count, min_lines ) );
        out.ui_text = string_format( "采样原始 %d 条，清洗保留 %d 条（不足 %d 条），暂不总结。",
                                     out.sample.raw_in_range_count, out.sample.kept_count, min_lines );
        return out;
    }

    const std::string player_name = get_player_character().get_name();
    const std::string sys = ai_journal_system_prompt( player_name );
    const std::string header = ai_journal_block_header( out.sample.covered_min_turn,
                               out.sample.covered_max_turn );
    std::string user = "【时间段】" + header + "\n";
    user += "【游戏消息】（每行「- [时刻 | 回合 N] 正文」，按时间升序）\n";
    user += out.sample.formatted_text + "\n";
    if( out.sample.truncated ) {
        user += "（注：记录过多，仅保留该时间段末尾的最新部分。）\n";
    }
    user += "请只依据以上消息，写这段经历的客观简报（100–180 字）。";

    network::RequestId jid = network::start_pollinations_request( sys, {}, user, cfg );
    std::string raw;
    int p_tok = 0;
    int c_tok = 0;
    std::string finish_reason;
    const ai_wait_status jwait = ai_wait_request_with_esc( jid, d_win, _( "正在总结近期经历" ) );
    if( jwait == ai_wait_status::completed ) {
        const network::RequestResult res = network::get_result( jid );
        out.http_code = res.http_code;
        out.elapsed_ms = res.elapsed_ms;
        raw = ai_strip_think_tags(
                  network::parse_pollinations_response( res.response_body, false, &p_tok, &c_tok,
                          nullptr, nullptr, &finish_reason ) );
        ai_log_finish_reason( "[过程摘要]", finish_reason );
        {
            std::ofstream log( ai_chat_log_path(), std::ios::app );
            if( log.is_open() ) {
                log << "[过程摘要] [" << cfg.model << "] [http " << res.http_code << "] ";
                if( raw.empty() ) {
                    log << "解析为空 " << ai_elapsed_text( res.elapsed_ms )
                        << "，原始响应：" << res.response_body.substr( 0, 200 ) << "\n";
                } else {
                    log << "正常解析 " << ai_elapsed_text( res.elapsed_ms ) << "\n";
                }
            }
        }
        network::release_request( jid );
    } else if( jwait == ai_wait_status::cancelled ) {
        const network::RequestResult res = network::get_result( jid );
        out.http_code = res.http_code;
        out.elapsed_ms = res.elapsed_ms;
        out.cancelled = true;
        out.failed = true;
        out.error = "已取消";
        {
            std::ofstream log( ai_chat_log_path(), std::ios::app );
            if( log.is_open() ) {
                log << "[过程摘要] [" << cfg.model << "] [已取消] "
                    << ai_elapsed_text( res.elapsed_ms ) << "\n";
            }
        }
        network::release_request( jid );
        out.ui_text = "已取消过程总结，游标未推进。";
        return out;
    } else {
        const network::RequestResult res = network::get_result( jid );
        out.http_code = res.http_code;
        out.elapsed_ms = res.elapsed_ms;
        out.failed = true;
        out.error = res.error_message.empty() ? "请求失败" : res.error_message;
        {
            std::ofstream log( ai_chat_log_path(), std::ios::app );
            if( log.is_open() ) {
                log << "[过程摘要] [" << cfg.model << "] [http " << res.http_code << "] 请求失败 "
                    << ai_elapsed_text( res.elapsed_ms );
                if( !res.error_message.empty() ) {
                    log << "：" << res.error_message;
                }
                log << "\n";
            }
        }
        network::release_request( jid );
        out.ui_text = "过程总结请求失败，游标未推进。";
        return out;
    }
    // 去掉首尾空白/换行；空则视为解析失败
    const size_t b = raw.find_first_not_of( " \t\r\n" );
    if( b == std::string::npos ) {
        out.failed = true;
        out.error = "模型返回为空";
        ai_journal_log( "[过程摘要] 解析为空，游标未推进" );
        out.ui_text = "过程总结解析为空，游标未推进。";
        return out;
    }
    const size_t e = raw.find_last_not_of( " \t\r\n" );
    out.summary = raw.substr( b, e - b + 1 );
    out.header = header;
    out.prompt_tokens = p_tok;
    out.completion_tokens = c_tok;
    ai_journal_log( string_format( "[过程摘要] usage：输入 %d / 输出 %d（共 %d）",
                                   p_tok, c_tok, p_tok + c_tok ) );
    ai_journal_log( "[过程摘要] 正文：\n" + out.summary );
    if( !ai_journal_append( who, max_turn, out.sample.covered_min_turn,
                            out.sample.covered_max_turn, out.summary ) ) {
        out.failed = true;
        out.error = "写入 _journal.txt 失败";
        ai_journal_log( "[过程摘要] 写入失败，游标未推进" );
        out.ui_text = "过程总结写盘失败（游标未推进）。";
        return out;
    }
    out.ok = true;
    ai_journal_log( string_format( "[过程摘要] 已写入 _journal.txt：%s，游标 → %d",
                                   header.c_str(), max_turn ) );
    out.ui_text = string_format( "过程总结完成：原始 %d 条，保留 %d 条，耗时 %.2fs。",
                                 out.sample.raw_in_range_count, out.sample.kept_count,
                                 static_cast<double>( out.elapsed_ms ) / 1000.0 );
    return out;
}

// 自动触发：每场对话最多一次（由 g_ai_journal_auto_checked 控制），距上次采样 >= 30 分钟才动手。
// 首次无记录时不拿 start_turn=1 写块头，窗口封顶最近 2 小时；已有记录时从 last+1 起、同样封顶 2 小时。
// 返回 true 表示请求被玩家按 ESC 取消（游标未推进，调用方退回输入循环）。
static bool ai_journal_auto_check( npc &who, dialogue_window *d_win = nullptr )
{
    const int now = to_turn<int>( calendar::turn );
    const ai_journal_file jf = ai_journal_load( who );
    const int last = jf.last_sampled_turn;
    const int interval = to_turns<int>( 30_minutes );
    if( last > 0 && now - last < interval ) {
        ai_journal_log( string_format( "[过程摘要] 距上次采样不足 30 分钟，跳过（上次=%d，现在=%d）",
                                       last, now ) );
        return false;
    }
    network::RequestConfig cfg;
    std::string missing;
    if( !ai_journal_config( cfg, missing ) ) {
        ai_journal_log( "[过程摘要] 未配置，跳过（缺少「" + missing + "」）" );
        return false;
    }
    const int two_hours = to_turns<int>( 2_hours );
    const int min_turn = last > 0 ? std::max( last + 1, now - two_hours ) : now - two_hours;
    if( min_turn > now ) {
        return false;
    }
    const ai_journal_run_result r = ai_journal_summarize( who, min_turn, now, false, 5, d_win );
    return r.cancelled;
}

// 档A：对话内自由聊天。纯口头交流，不改变任何游戏状态（不触发对话树/好感/任务）。
static void do_free_chat( dialogue &d, dialogue_window &d_win )
{
    npc *who = d.actor( true )->get_npc();
    if( who == nullptr ) {
        return;
    }
    // 取消本次请求后回到输入循环，方便玩家立即改写重发；输入框再按 ESC 才退出。
    while( true ) {

        string_input_popup popup;
        popup.title( _( "自由对话：输入你想说的话" ) )
        .width( 40 )
        .max_length( 500 )
        .query();
        std::string player_input = popup.text();
        if( player_input.empty() ) {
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
        const std::string portrait_key = who->portrait_id.empty() ? npc_name : who->portrait_id;
        int last_applied_slot = -1;
        std::string system_prompt = string_format( free_chat_prompt,
                                   npc_name, player_name,     // 你是谁：我是谁、对面是谁
                                   npc_name, player_name,     // 核心规则：以谁的身份、对谁的态度
                                   player_name, npc_name );   // 核心规则：谁提出要求、用谁的口吻
        // 自由对话人设：优先专用提示词，其次 NPC 的 AI 人设（排除默认润色模板 basic_prompt）
        if( !who->ai_free_chat_prompt.empty() ) {
            system_prompt += "\n# 人物设定（务必遵循）\n" + who->ai_free_chat_prompt + "\n";
        } else if( !who->ai_prompt.empty() && who->ai_prompt != basic_prompt ) {
            system_prompt += "\n# 你的专属设定（务必遵循）\n" + who->ai_prompt + "\n";
        }
        // 职业背景自述（job_description 是人设来源；无职业或空描述时不注入，避免"无职业/我在闲逛"式空话）
        if( who->myclass.is_valid() ) {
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
        std::vector<std::pair<std::string, std::string>> &hist = who->ai_chat_history;

        // 后台自动压缩互斥：同一 NPC 若还有未落盘的后台压缩，先等它完成（可按 ESC 取消），
        // 避免读到的 _summary.txt / 游标与后台写回互相覆盖。
        if( ai_bg_has_task_for_npc( *who ) ) {
            if( ai_wait_bg_task_for_npc( *who, &d_win ) == ai_bg_wait_result::cancelled ) {
                d_win.add_to_history( _( "（已取消上次记忆整理，记忆文件未改动）" ),
                                      _( "系统" ), c_light_gray );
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
        }
        // 文件头游标/计数同步进内存：保证每轮写回时头不被存档旧值覆盖
        {
            const ai_memory_meta dmeta = ai_memory_meta_load( *who );
            if( dmeta.has_header ) {
                who->ai_chat_cursor = std::min( dmeta.cursor, hist.size() );
            }
        }

        // 记录记忆文件此刻的 mtime：回复后写回前用它判断玩家是否在请求期间改过文件
        const std::filesystem::path mem_path = ai_memory_file( *who );
        ai_file_stamp( mem_path );

        // 摘要文件优先：玩家外置编辑摘要后即时生效（与历史文件同理）。
        // 必须放在 build_scene_snapshot 之前：快照里的「距上次对话」等按文件内容计算
        if( std::optional<ai_summary_block> blk = ai_summary_load( *who ) ) {
            if( blk->has_sections ) {
                who->ai_chat_slots = std::move( blk->slots );
            } else {
                // 摘要文件存在但无内容：玩家清空记忆
                who->ai_chat_slots.clear();
            }
        }

        // 过程总结自动触发：本场首条自由对话请求前检查一次（误按 F 立即退出不会走到这里），
        // 后续轮次由 g_ai_journal_auto_checked 直接跳过。必须在读取近期经历摘要之前完成。
        if( !g_ai_journal_auto_checked ) {
            g_ai_journal_auto_checked = true;
            if( ai_journal_auto_check( *who, &d_win ) ) {
                // 开场自动过程总结被 ESC 取消：不推进游标，退回输入循环让玩家重发
                d_win.add_to_history( _( "（已取消过程总结，未写入记录）" ), _( "系统" ), c_light_gray );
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
        const std::string journal_recent = ai_journal_recent_text( *who, 3, 800 );
        int journal_covered_turn = 0;
        if( !journal_recent.empty() ) {
            const int last_sampled = ai_journal_load( *who ).last_sampled_turn;
            if( last_sampled > 0 ) {
                journal_covered_turn = last_sampled;
            }
        }
        // 快照基线字段在 build_scene_snapshot 内会被就地刷新；若本轮请求被 ESC 取消、
        // 请求失败或回复为空（均不写入历史），回滚到请求前值，让「与上次交谈时相比」的
        // 基线只在对话真正写入历史后推进；否则取消/失败轮后下一轮会把未完成请求的快照
        // 当成「上次」，还会丢掉这段时间里玩家真实的状态变化。
        const std::string saved_last_weather = who->ai_last_weather;
        const std::string saved_last_temp = who->ai_last_temp;
        const std::string saved_last_region = who->ai_last_region;
        const std::string saved_last_town = who->ai_last_town;
        const std::string saved_last_worn = who->ai_last_worn;
        const std::string saved_last_player_worn = who->ai_last_player_worn;
        const int saved_last_pain = who->ai_last_pain;
        const int saved_last_hp = who->ai_last_hp;
        const int saved_last_wounded_parts = who->ai_last_wounded_parts;
        const int saved_last_player_pain = who->ai_last_player_pain;
        const int saved_last_player_hp = who->ai_last_player_hp;
        const int saved_last_player_wounded_parts = who->ai_last_player_wounded_parts;
        const int saved_last_scene_turn = who->ai_last_scene_turn;
        const auto restore_scene_baseline = [&]() {
            who->ai_last_weather = saved_last_weather;
            who->ai_last_temp = saved_last_temp;
            who->ai_last_region = saved_last_region;
            who->ai_last_town = saved_last_town;
            who->ai_last_worn = saved_last_worn;
            who->ai_last_player_worn = saved_last_player_worn;
            who->ai_last_pain = saved_last_pain;
            who->ai_last_hp = saved_last_hp;
            who->ai_last_wounded_parts = saved_last_wounded_parts;
            who->ai_last_player_pain = saved_last_player_pain;
            who->ai_last_player_hp = saved_last_player_hp;
            who->ai_last_player_wounded_parts = saved_last_player_wounded_parts;
            who->ai_last_scene_turn = saved_last_scene_turn;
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
        // # 长期摘要 → # 近期经历摘要 → 场景快照 → 按需 lookup_* → 物品状态标签释义 → # 你刚才主动说过
        // 分层长期记忆注入（无实质内容则不注入）：最慢变，放最前
        if( ai_slots_has_content( who->ai_chat_slots ) ) {
            dynamic_prompt += "\n# 长期摘要（结构化，较早发生，供回忆）\n" + who->ai_chat_slots + "\n";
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
        const size_t inject_start = std::min( std::max( win_start, who->ai_chat_cursor ),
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
                log << "[API] " << get_option<std::string>( "API地址" )
                    << " | [model] " << get_option<std::string>( "文本模型名称" ) << "\n";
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
                                      static_cast<int>( who->ai_chat_cursor ),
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
        network::RequestId req_id =
            network::start_pollinations_request( system_prompt, hist_inject, user_prompt, cfg );

        std::string reply;
        std::string expression_label;   // 本轮最终落点表情（尾行优先，供切图/角标；不进正文/历史/记忆）
        std::string head_expression_label;   // 首行表情标签（仅调试日志用）
        std::string tail_expression_label;   // 尾行表情标签（仅调试日志用；空表示模型未输出尾行标签）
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
                    d_win.add_to_history( _( "[回复中断，内容已丢弃]" ), _( "系统" ), c_light_gray );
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
            if( !reply_empty && get_option<bool>( "对话界面显示消耗的Token数量" ) ) {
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
            d_win.add_to_history( _( "[已取消本次请求]" ), _( "系统" ), c_light_gray );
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
        } else {
            // 空回复不写入历史，快照基线一并回滚
            restore_scene_baseline();
            clear_wait_status();
        }
        // 成功（或空回复）与原行为一致：返回对话主菜单；取消路径在上方 continue 回到输入循环
        return;
    }
}

// 好感值：与 Breeze 原版 npc::affection_score() 完全一致（官方基线无此方法，本地复算）
static int npc_affection_score( const npc &who )
{
    const int score = who.op_of_u.trust * 2 + who.op_of_u.value -
                      who.op_of_u.fear * 2 - who.op_of_u.anger * 5;
    return std::clamp( score, -100, 100 );
}

static std::pair<point, point> ai_prompt_window_position()
{
    return {
        point( TERMX / 4, TERMY / 4 ),
        point( TERMX / 2, TERMY / 2 )
    };
}

void talk_function::edit_ai_prompt(npc& n) {
    if (n.ai_prompt.empty()) {
        // 按照优先级初始化 ai_prompt
        if (!n.ai_prompt_from_npc_json.empty()) {
            n.ai_prompt = n.ai_prompt_from_npc_json;
        } else if (!n.ai_prompt_from_class_json.empty()) {
            n.ai_prompt = n.ai_prompt_from_class_json;
        } else {
            n.ai_prompt = basic_prompt;
        }
    }
    std::string old_text = n.ai_prompt;
    std::string new_text = old_text;
    while (true) {
        catacurses::window w_editor_border;
        catacurses::window w_editor;
        ui_adaptor editor_ui;
        
        auto create_editor_window = [&]() {
            const std::pair<point, point> beg_and_max = ai_prompt_window_position();
            const point &beg = beg_and_max.first;
            const point &max = beg_and_max.second;
            
            w_editor_border = catacurses::newwin(max.y + 4, max.x + 4, beg + point(-2, -2));
            w_editor = catacurses::newwin(max.y, max.x, beg);
            return w_editor;
        };
        
        editor_ui.on_screen_resize([&](ui_adaptor& ui) {
            create_editor_window();
            ui.position_from_window(w_editor_border);
        });
        editor_ui.mark_resize();
        editor_ui.on_redraw([&](const ui_adaptor&) {
            werase(w_editor_border);
            draw_border(w_editor_border);
            center_print(w_editor_border, 0, c_light_gray, _("编辑AI提示词【文本】"));
            wnoutrefresh(w_editor_border);
        });
        
        string_editor_window ed(create_editor_window, new_text);
        const std::pair<bool, std::string> result = ed.query_string();
        new_text = result.second;
        
        
        if (!result.first) {
            editor_ui.reset();

            uilist menu;
            int option_index = 0;
            menu.text = old_text != new_text ? "保存修改？" : "没有修改提示词。";
            menu.addentry(0, true, 'p', "预览");
            if (old_text != new_text) {
                menu.addentry(1, true, 's', "保存并退出");
            }
            // 添加重置选项
            menu.addentry(3, true, 'r', "重置为默认值");
            menu.addentry(2, true, 'q', "退出");
            menu.query();

            if (menu.ret == 1) {
                n.ai_prompt = new_text;
                return;
            }
            else if (menu.ret == 2) {
                return;
            }
            else if (menu.ret == 3) {
                // 按照优先级重置为默认值
                if (!n.ai_prompt_from_npc_json.empty()) {
                    new_text = n.ai_prompt_from_npc_json;
                } else if (!n.ai_prompt_from_class_json.empty()) {
                    new_text = n.ai_prompt_from_class_json;
                } else {
                    new_text = basic_prompt;
                }
                old_text = new_text;
                continue;
            }
            
            catacurses::window w_preview;
            catacurses::window w_border;
            
            ui_adaptor ui;
            int scroll_pos = 0;
            
            auto create_folded_text = [](const std::string& str, int width) -> std::vector<std::string> {
                std::vector<std::string> lines;
                std::string current_line;
                int current_width = 0;
                
                const char* src = str.c_str();
                int bytes = str.length();
                
                while (bytes > 0) {
                    const uint32_t uc = UTF8_getch(&src, &bytes);
                    const int cw = uc == '\n' ? 0 : std::max(0, mk_wcwidth(uc));
                    
                    if (uc == '\n') {
                        lines.push_back(current_line);
                        current_line.clear();
                        current_width = 0;
                    } else if (current_width + cw > width && !current_line.empty()) {
                        lines.push_back(current_line);
                        current_line = utf32_to_utf8(uc);
                        current_width = cw;
                    } else {
                        current_line += utf32_to_utf8(uc);
                        current_width += cw;
                    }
                }
                if (!current_line.empty()) {
                    lines.push_back(current_line);
                }
                
                return lines;
            };
            
            ui.on_screen_resize([&](ui_adaptor& ui) {
                const std::pair<point, point> beg_and_max = ai_prompt_window_position();
                const point &beg = beg_and_max.first;
                const point &max = beg_and_max.second;
                
                w_preview = catacurses::newwin(max.y, max.x, beg);
                w_border = catacurses::newwin(max.y + 4, max.x + 4, beg + point(-2, -2));
                
                ui.position_from_window(w_border);
            });
            
            ui.mark_resize();
            
            std::vector<std::string> preview_lines;
            int preview_height;
            
            ui.on_redraw([&](const ui_adaptor&) {
                werase(w_border);
                werase(w_preview);
                
                draw_border(w_border);
                center_print(w_border, 0, c_light_green, _("预览 - 上/下方向键滚动，其他键返回"));
                
                const int preview_width = getmaxx(w_preview);
                preview_height = getmaxy(w_preview);
                
                // Draw preview content
                std::string preview_text = fill_prompt(new_text,n);
                preview_lines = create_folded_text(preview_text, preview_width - 2);
                
                const int max_scroll = std::max(0, static_cast<int>(preview_lines.size()) - preview_height);
                if (scroll_pos > max_scroll) {
                    scroll_pos = max_scroll;
                }
                if (scroll_pos < 0) {
                    scroll_pos = 0;
                }
                
                const int end_line = std::min(scroll_pos + preview_height, static_cast<int>(preview_lines.size()));
                for (int i = scroll_pos; i < end_line; i++) {
                    const int y = i - scroll_pos;
                    mvwprintz(w_preview, point(1, y), c_white, "%s", preview_lines[i]);
                }
                
                // Draw scrollbar if needed
                if (static_cast<int>(preview_lines.size()) > preview_height) {
                    scrollbar()
                    .content_size(preview_lines.size())
                    .viewport_pos(scroll_pos)
                    .viewport_size(preview_height)
                    .apply(w_preview);
                }
                
                wnoutrefresh(w_border);
                wnoutrefresh(w_preview);
            });
            
            input_context ctxt("PREVIEW");
            ctxt.register_action("CONFIRM");
            ctxt.register_action("QUIT");
            ctxt.register_action("TEXT.UP");
            ctxt.register_action("TEXT.DOWN");
            ctxt.register_action("TEXT.PAGE_UP");
            ctxt.register_action("TEXT.PAGE_DOWN");
            ctxt.register_action("TEXT.HOME");
            ctxt.register_action("TEXT.END");
            ctxt.register_action("ANY_INPUT");
            
            while (true) {
                ui_manager::redraw();
                const std::string action = ctxt.handle_input();
                
                if (action == "TEXT.UP") {
                    scroll_pos = std::max(0, scroll_pos - 1);
                } else if (action == "TEXT.DOWN") {
                    scroll_pos = std::min(scroll_pos + 1, std::max(0, static_cast<int>(preview_lines.size()) - preview_height));
                } else if (action == "TEXT.PAGE_UP") {
                    scroll_pos = std::max(0, scroll_pos - preview_height);
                } else if (action == "TEXT.PAGE_DOWN") {
                    const int max_scroll = std::max(0, static_cast<int>(preview_lines.size()) - preview_height);
                    scroll_pos = std::min(scroll_pos + preview_height, max_scroll);
                } else if (action == "TEXT.HOME") {
                    scroll_pos = 0;
                } else if (action == "TEXT.END") {
                    scroll_pos = std::max(0, static_cast<int>(preview_lines.size()) - preview_height);
                } else {
                    break;
                }
            }
            continue;
        }
        
        if (result.first) {
            return;
        }
    }
}

void talk_function::edit_free_chat_prompt(npc& n) {
    std::string old_text = n.ai_free_chat_prompt;
    std::string new_text = old_text;
    while (true) {
        catacurses::window w_editor_border;
        catacurses::window w_editor;
        ui_adaptor editor_ui;

        auto create_editor_window = [&]() {
            const std::pair<point, point> beg_and_max = ai_prompt_window_position();
            const point &beg = beg_and_max.first;
            const point &max = beg_and_max.second;

            w_editor_border = catacurses::newwin(max.y + 4, max.x + 4, beg + point(-2, -2));
            w_editor = catacurses::newwin(max.y, max.x, beg);
            return w_editor;
        };

        editor_ui.on_screen_resize([&](ui_adaptor& ui) {
            create_editor_window();
            ui.position_from_window(w_editor_border);
        });
        editor_ui.mark_resize();
        editor_ui.on_redraw([&](const ui_adaptor&) {
            werase(w_editor_border);
            draw_border(w_editor_border);
            center_print(w_editor_border, 0, c_light_gray, _("编辑自由对话提示词"));
            wnoutrefresh(w_editor_border);
        });

        string_editor_window ed(create_editor_window, new_text);
        const std::pair<bool, std::string> result = ed.query_string();
        new_text = result.second;

        if (!result.first) {
            editor_ui.reset();

            uilist menu;
            menu.text = old_text != new_text ? "保存修改？" : "没有修改提示词。";
            if (old_text != new_text) {
                menu.addentry(1, true, 's', "保存并退出");
            }
            menu.addentry(3, true, 'r', "清空（使用默认规则）");
            menu.addentry(2, true, 'q', "退出");
            menu.query();

            if (menu.ret == 1) {
                n.ai_free_chat_prompt = new_text;
                return;
            }
            else if (menu.ret == 3) {
                n.ai_free_chat_prompt = "";
                return;
            }
            return;
        }
        return;
    }
}

void talk_function::edit_proactive_prompt(npc& n) {
    std::string old_text = n.ai_proactive_prompt;
    // 空则用内置默认规则作初值，玩家可直接看到并修改默认规则
    std::string new_text = old_text.empty() ? ai_default_proactive_prompt() : old_text;
    while (true) {
        catacurses::window w_editor_border;
        catacurses::window w_editor;
        ui_adaptor editor_ui;

        auto create_editor_window = [&]() {
            const std::pair<point, point> beg_and_max = ai_prompt_window_position();
            const point &beg = beg_and_max.first;
            const point &max = beg_and_max.second;

            w_editor_border = catacurses::newwin(max.y + 4, max.x + 4, beg + point(-2, -2));
            w_editor = catacurses::newwin(max.y, max.x, beg);
            return w_editor;
        };

        editor_ui.on_screen_resize([&](ui_adaptor& ui) {
            create_editor_window();
            ui.position_from_window(w_editor_border);
        });
        editor_ui.mark_resize();
        editor_ui.on_redraw([&](const ui_adaptor&) {
            werase(w_editor_border);
            draw_border(w_editor_border);
            center_print(w_editor_border, 0, c_light_gray, _("编辑主动发言提示词"));
            wnoutrefresh(w_editor_border);
        });

        string_editor_window ed(create_editor_window, new_text);
        const std::pair<bool, std::string> result = ed.query_string();
        new_text = result.second;

        if (!result.first) {
            editor_ui.reset();

            uilist menu;
            menu.text = old_text != new_text ? "保存修改？" : "没有修改提示词。";
            if (old_text != new_text) {
                menu.addentry(1, true, 's', "保存并退出");
            }
            menu.addentry(3, true, 'r', "清空（使用内置默认规则）");
            menu.addentry(2, true, 'q', "退出");
            menu.query();

            if (menu.ret == 1) {
                n.ai_proactive_prompt = new_text;
                return;
            }
            else if (menu.ret == 3) {
                n.ai_proactive_prompt = "";
                return;
            }
            return;
        }
        return;
    }
}

void talk_function::edit_ai_prompt_for_image(npc& n) {
    if (n.ai_prompt_for_image.empty()) {
        // 按照优先级初始化 ai_prompt_for_image
        if (!n.ai_prompt_for_image_from_npc_json.empty()) {
            n.ai_prompt_for_image = n.ai_prompt_for_image_from_npc_json;
        }
        else if (!n.ai_prompt_for_image_from_class_json.empty()) {
            n.ai_prompt_for_image = n.ai_prompt_for_image_from_class_json;
        }
        else {
            n.ai_prompt_for_image = basic_prompt_for_image;
        }
    }
    std::string old_text = n.ai_prompt_for_image;
    std::string new_text = old_text;
    while (true) {
        catacurses::window w_editor_border;
        catacurses::window w_editor;
        ui_adaptor editor_ui;

        auto create_editor_window = [&]() {
            const std::pair<point, point> beg_and_max = ai_prompt_window_position();
            const point& beg = beg_and_max.first;
            const point& max = beg_and_max.second;

            w_editor_border = catacurses::newwin(max.y + 4, max.x + 4, beg + point(-2, -2));
            w_editor = catacurses::newwin(max.y, max.x, beg);
            return w_editor;
            };

        editor_ui.on_screen_resize([&](ui_adaptor& ui) {
            create_editor_window();
            ui.position_from_window(w_editor_border);
            });
        editor_ui.mark_resize();
        editor_ui.on_redraw([&](const ui_adaptor&) {
            werase(w_editor_border);
            draw_border(w_editor_border);
            center_print(w_editor_border, 0, c_light_gray, _("编辑AI提示词【生图】"));
            wnoutrefresh(w_editor_border);
            });

        string_editor_window ed(create_editor_window, new_text);
        const std::pair<bool, std::string> result = ed.query_string();
        new_text = result.second;


        if (!result.first) {
            editor_ui.reset();

            uilist menu;
            int option_index = 0;
            menu.text = old_text != new_text ? "保存修改？" : "没有修改提示词。";
            menu.addentry(0, true, 'p', "预览");
            if (old_text != new_text) {
                menu.addentry(1, true, 's', "保存并退出");
            }
            // 添加重置选项
            menu.addentry(3, true, 'r', "重置为默认值");
            menu.addentry(2, true, 'q', "退出");
            menu.query();

            if (menu.ret == 1) {
                n.ai_prompt_for_image = new_text;
                return;
            }
            else if (menu.ret == 2) {
                return;
            }
            else if (menu.ret == 3) {
                // 按照优先级重置为默认值
                if (!n.ai_prompt_for_image_from_npc_json.empty()) {
                    new_text = n.ai_prompt_for_image_from_npc_json;
                }
                else if (!n.ai_prompt_for_image_from_class_json.empty()) {
                    new_text = n.ai_prompt_for_image_from_class_json;
                }
                else {
                    new_text = basic_prompt_for_image;
                }
                old_text = new_text;
                continue;
            }

            catacurses::window w_preview;
            catacurses::window w_border;

            ui_adaptor ui;
            int scroll_pos = 0;

            auto create_folded_text = [](const std::string& str, int width) -> std::vector<std::string> {
                std::vector<std::string> lines;
                std::string current_line;
                int current_width = 0;

                const char* src = str.c_str();
                int bytes = str.length();

                while (bytes > 0) {
                    const uint32_t uc = UTF8_getch(&src, &bytes);
                    const int cw = uc == '\n' ? 0 : std::max(0, mk_wcwidth(uc));

                    if (uc == '\n') {
                        lines.push_back(current_line);
                        current_line.clear();
                        current_width = 0;
                    }
                    else if (current_width + cw > width && !current_line.empty()) {
                        lines.push_back(current_line);
                        current_line = utf32_to_utf8(uc);
                        current_width = cw;
                    }
                    else {
                        current_line += utf32_to_utf8(uc);
                        current_width += cw;
                    }
                }
                if (!current_line.empty()) {
                    lines.push_back(current_line);
                }

                return lines;
                };

            ui.on_screen_resize([&](ui_adaptor& ui) {
                const std::pair<point, point> beg_and_max = ai_prompt_window_position();
                const point& beg = beg_and_max.first;
                const point& max = beg_and_max.second;

                w_preview = catacurses::newwin(max.y, max.x, beg);
                w_border = catacurses::newwin(max.y + 4, max.x + 4, beg + point(-2, -2));

                ui.position_from_window(w_border);
                });

            ui.mark_resize();

            std::vector<std::string> preview_lines;
            int preview_height;

            ui.on_redraw([&](const ui_adaptor&) {
                werase(w_border);
                werase(w_preview);

                draw_border(w_border);
                center_print(w_border, 0, c_light_green, _("预览 - 上/下方向键滚动，其他键返回"));

                const int preview_width = getmaxx(w_preview);
                preview_height = getmaxy(w_preview);

                // Draw preview content
                std::string preview_text = fill_prompt(new_text, n,true);
                preview_lines = create_folded_text(preview_text, preview_width - 2);

                const int max_scroll = std::max(0, static_cast<int>(preview_lines.size()) - preview_height);
                if (scroll_pos > max_scroll) {
                    scroll_pos = max_scroll;
                }
                if (scroll_pos < 0) {
                    scroll_pos = 0;
                }

                const int end_line = std::min(scroll_pos + preview_height, static_cast<int>(preview_lines.size()));
                for (int i = scroll_pos; i < end_line; i++) {
                    const int y = i - scroll_pos;
                    mvwprintz(w_preview, point(1, y), c_white, "%s", preview_lines[i]);
                }

                // Draw scrollbar if needed
                if (static_cast<int>(preview_lines.size()) > preview_height) {
                    scrollbar()
                        .content_size(preview_lines.size())
                        .viewport_pos(scroll_pos)
                        .viewport_size(preview_height)
                        .apply(w_preview);
                }

                wnoutrefresh(w_border);
                wnoutrefresh(w_preview);
                });

            input_context ctxt("PREVIEW");
            ctxt.register_action("CONFIRM");
            ctxt.register_action("QUIT");
            ctxt.register_action("TEXT.UP");
            ctxt.register_action("TEXT.DOWN");
            ctxt.register_action("TEXT.PAGE_UP");
            ctxt.register_action("TEXT.PAGE_DOWN");
            ctxt.register_action("TEXT.HOME");
            ctxt.register_action("TEXT.END");
            ctxt.register_action("ANY_INPUT");

            while (true) {
                ui_manager::redraw();
                const std::string action = ctxt.handle_input();

                if (action == "TEXT.UP") {
                    scroll_pos = std::max(0, scroll_pos - 1);
                }
                else if (action == "TEXT.DOWN") {
                    scroll_pos = std::min(scroll_pos + 1, std::max(0, static_cast<int>(preview_lines.size()) - preview_height));
                }
                else if (action == "TEXT.PAGE_UP") {
                    scroll_pos = std::max(0, scroll_pos - preview_height);
                }
                else if (action == "TEXT.PAGE_DOWN") {
                    const int max_scroll = std::max(0, static_cast<int>(preview_lines.size()) - preview_height);
                    scroll_pos = std::min(scroll_pos + preview_height, max_scroll);
                }
                else if (action == "TEXT.HOME") {
                    scroll_pos = 0;
                }
                else if (action == "TEXT.END") {
                    scroll_pos = std::max(0, static_cast<int>(preview_lines.size()) - preview_height);
                }
                else {
                    break;
                }
            }
            continue;
        }

        if (result.first) {
            return;
        }
    }
}

struct sub_effect_parser {
    using f_t = talk_effect_fun_t::func( * )( const JsonObject &, std::string_view,
                std::string_view src );
    using f_t_beta = talk_effect_fun_t::func( * )( const JsonObject &, std::string_view,
                     std::string_view src, bool );
    using f_t_effect = talk_effect_fun_t ( * )( const JsonObject &, std::string_view,
                       std::string_view src );
    using f_t_beta_effect = talk_effect_fun_t ( * )( const JsonObject &, std::string_view,
                            std::string_view src, bool );

    sub_effect_parser( std::string_view key_alpha_, jarg arg_, f_t f_ ) : key_alpha( key_alpha_ ),
        arg( arg_ ) {
        f = [f_]( const JsonObject & jo, std::string_view key, std::string_view src, bool ) {
            return talk_effect_fun_t( f_( jo, key, src ) );
        };
    }
    sub_effect_parser( std::string_view key_alpha_, std::string_view key_beta_, jarg arg_,
                       f_t_beta f_ ) : key_alpha( key_alpha_ ), key_beta( key_beta_ ), arg( arg_ ) {
        f = [f_]( const JsonObject & jo, std::string_view key, std::string_view src, bool beta ) {
            return talk_effect_fun_t( f_( jo, key, src, beta ) );
        };
        has_beta = true;
    }
    sub_effect_parser( std::string_view key_alpha_,
                       jarg arg_, f_t_effect f_ )
        : key_alpha( key_alpha_ ), arg( arg_ ) {
        f = [f_]( const JsonObject & jo, std::string_view key, std::string_view src, bool ) {
            return f_( jo, key, src );
        };
    }

    bool check( const JsonObject &jo, bool beta = false ) const {
        std::string_view key = beta ? key_beta : key_alpha;
        if( ( ( arg & jarg::member ) && jo.has_member( key ) ) ||
            ( ( arg & jarg::object ) && jo.has_object( key ) ) ||
            ( ( arg & jarg::string ) && jo.has_string( key ) ) ||
            ( ( arg & jarg::array ) && jo.has_array( key ) ) ) {
            return true;
        }
        return false;
    }

    bool has_beta = false;
    std::string_view key_alpha;
    std::string_view key_beta;
    jarg arg;
    std::function<talk_effect_fun_t( const JsonObject &, std::string_view, std::string_view src, bool )>
    f;
};

struct item_search_data {

    std::vector<str_or_var> id;
    std::vector<str_or_var> id_blacklist;
    std::vector<str_or_var> category;
    std::vector<str_or_var> material;
    std::vector<str_or_var> flags;
    std::vector<str_or_var> excluded_flags;
    std::optional<bool> uses_energy;
    std::optional<bool> is_chargeable;
    bool worn_only;
    bool wielded_only;
    bool held_only;

    std::function<bool( const_dialogue const & )> condition;
    bool has_condition = false;

    explicit item_search_data( const JsonObject &jo ) {

        if( jo.has_array( "id" ) ) {
            for( JsonValue jv : jo.get_array( "id" ) ) {
                id.emplace_back( get_str_or_var( jv, "id" ) );
            }
        }
        if( jo.has_object( "id" ) || jo.has_string( "id" ) ) {
            id.emplace_back( get_str_or_var( jo.get_member( "id" ), "id", false, "" ) );
        }

        if( jo.has_array( "id_blacklist" ) ) {
            for( JsonValue jv : jo.get_array( "id_blacklist" ) ) {
                id_blacklist.emplace_back( get_str_or_var( jv, "id_blacklist" ) );
            }
        }
        if( jo.has_object( "id_blacklist" ) || jo.has_string( "id_blacklist" ) ) {
            id_blacklist.emplace_back( get_str_or_var( jo.get_member( "id_blacklist" ), "id_blacklist", false,
                                       "" ) );
        }

        if( jo.has_array( "category" ) ) {
            for( JsonValue jv : jo.get_array( "category" ) ) {
                category.emplace_back( get_str_or_var( jv, "category" ) );
            }
        }
        if( jo.has_object( "category" ) || jo.has_string( "category" ) ) {
            category.emplace_back( get_str_or_var( jo.get_member( "category" ), "category", false, "" ) );
        }

        if( jo.has_array( "material" ) ) {
            for( JsonValue jv : jo.get_array( "material" ) ) {
                material.emplace_back( get_str_or_var( jv, "material" ) );
            }
        }
        if( jo.has_object( "material" ) || jo.has_string( "material" ) ) {
            material.emplace_back( get_str_or_var( jo.get_member( "material" ), "material", false, "" ) );
        }

        if( jo.has_array( "flags" ) ) {
            for( JsonValue jv : jo.get_array( "flags" ) ) {
                flags.emplace_back( get_str_or_var( jv, "flags" ) );
            }
        }
        if( jo.has_object( "flags" ) || jo.has_string( "flags" ) ) {
            flags.emplace_back( get_str_or_var( jo.get_member( "flags" ), "flags", false, "" ) );
        }

        if( jo.has_array( "excluded_flags" ) ) {
            for( JsonValue jv : jo.get_array( "excluded_flags" ) ) {
                excluded_flags.emplace_back( get_str_or_var( jv, "excluded_flags" ) );
            }
        }
        if( jo.has_object( "excluded_flags" ) || jo.has_string( "excluded_flags" ) ) {
            excluded_flags.emplace_back( get_str_or_var( jo.get_member( "excluded_flags" ), "excluded_flags",
                                         false, "" ) );
        }
        if( jo.has_member( "condition" ) ) {
            read_condition( jo, "condition", condition, false );
            has_condition = true;
        }
        if( jo.has_member( "uses_energy" ) ) {
            uses_energy.emplace( jo.get_member( "uses_energy" ) );
        }
        if( jo.has_member( "is_chargeable" ) ) {
            is_chargeable.emplace( jo.get_member( "is_chargeable" ) );
        }

        worn_only = jo.get_bool( "worn_only", false );
        wielded_only = jo.get_bool( "wielded_only", false );
        held_only = jo.get_bool( "held_only", false );
    }

    bool check( const Character *guy, const item_location &loc, const_dialogue const &d ) {

        bool match;

        if( !id.empty() ) {
            std::vector<itype_id> id_evaluated;
            id_evaluated.reserve( id.size() );
            for( const str_or_var &id_eval : id ) {
                id_evaluated.emplace_back( id_eval.evaluate( d ) );
            }
            match = false;
            for( itype_id id : id_evaluated ) {
                if( id == loc->typeId() ) {
                    match = true;
                }
            }
            if( !id_evaluated.empty() && !match ) {
                return false;
            }
        }

        if( !id_blacklist.empty() ) {
            std::vector<itype_id> id_blacklist_evaluated;
            id_blacklist_evaluated.reserve( id_blacklist.size() );
            for( const str_or_var &id_blacklist_eval : id_blacklist ) {
                id_blacklist_evaluated.emplace_back( id_blacklist_eval.evaluate( d ) );
            }
            match = false;
            for( itype_id id : id_blacklist_evaluated ) {
                if( id == loc->typeId() ) {
                    match = true;
                }
            }
            if( !id_blacklist_evaluated.empty() && match ) {
                return false;
            }
        }

        if( !category.empty() ) {
            std::vector<item_category_id> category_evaluated;
            category_evaluated.reserve( category.size() );
            for( const str_or_var &category_eval : category ) {
                category_evaluated.emplace_back( category_eval.evaluate( d ) );
            }
            match = false;
            for( item_category_id category : category_evaluated ) {
                if( category == loc->get_category_shallow().id ) {
                    match = true;
                }
            }
            if( !category_evaluated.empty() && !match ) {
                return false;
            }
        }

        if( !material.empty() ) {
            std::vector<material_id> material_evaluated;
            material_evaluated.reserve( material.size() );
            for( const str_or_var &material_eval : material ) {
                material_evaluated.emplace_back( material_eval.evaluate( d ) );
            }
            match = false;
            for( material_id id : material_evaluated ) {
                if( loc->made_of( id ) > 0 ) {
                    match = true;
                }
            }
            if( !material_evaluated.empty() && !match ) {
                return false;
            }
        }

        if( !flags.empty() ) {
            std::vector<flag_id> flags_evaluated;
            flags_evaluated.reserve( flags.size() );
            for( const str_or_var &flags_eval : flags ) {
                flags_evaluated.emplace_back( flags_eval.evaluate( d ) );
            }
            match = false;
            for( flag_id flag : flags_evaluated ) {
                if( loc->has_flag( flag ) ) {
                    match = true;
                }
            }
            if( !flags_evaluated.empty() && !match ) {
                return false;
            }
        }

        if( !excluded_flags.empty() ) {
            std::vector<flag_id> excluded_flags_evaluated;
            excluded_flags_evaluated.reserve( excluded_flags.size() );
            for( const str_or_var &excluded_flags_eval : excluded_flags ) {
                excluded_flags_evaluated.emplace_back( excluded_flags_eval.evaluate( d ) );
            }
            match = false;
            for( flag_id flag : excluded_flags_evaluated ) {
                if( loc->has_flag( flag ) ) {
                    match = true;
                }
            }
            if( !excluded_flags_evaluated.empty() && match ) {
                return false;
            }
        }

        if( uses_energy.has_value() && loc->uses_energy() != uses_energy.value() ) {
            return false;
        }

        if( is_chargeable.has_value() && ( ( is_chargeable.value() && !loc->is_chargeable() ) ||
                                           ( !is_chargeable.value() && ( loc->is_chargeable() || !loc->uses_energy() ) ) ) ) {
            return false;
        }

        if( worn_only && !guy->is_worn( *loc ) ) {
            return false;
        }
        if( wielded_only && !guy->is_wielding( *loc ) ) {
            return false;
        }
        if( held_only && !( guy->is_worn( *loc ) || guy->is_wielding( *loc ) ) ) {
            return false;
        }

        if( has_condition ) {
            const_dialogue dial( d.const_actor( false )->const_clone(), get_const_talker_for( loc ) );
            if( !condition( dial ) ) {
                return false;
            }
        }

        return true;
    }
};

#define dbg(x) DebugLog((x),D_GAME) << __FILE__ << ":" << __LINE__ << ": "

static int topic_category( const talk_topic &the_topic );

static const talk_topic &special_talk( const std::string &action );

static bool friendly_teacher( const Character &student, const Character &teacher )
{
    return ( student.is_npc() && teacher.is_avatar() ) ||
           ( teacher.is_npc() && teacher.as_npc()->is_player_ally() );
}

std::string talk_trial::name() const
{
    static const std::array<std::string, NUM_TALK_TRIALS> texts = { {
            "", translate_marker( "LIE" ), translate_marker( "PERSUADE" ), translate_marker( "INTIMIDATE" ), ""
        }
    };
    if( static_cast<size_t>( type ) >= texts.size() ) {
        debugmsg( "invalid trial type %d", static_cast<int>( type ) );
        return std::string();
    }
    return texts[type].empty() ? std::string() : _( texts[type] );
}

static void run_eoc_vector( const std::vector<effect_on_condition_id> &eocs, const dialogue &d )
{
    dialogue newDialog( d );
    for( const effect_on_condition_id &eoc : eocs ) {
        eoc->activate( newDialog );
    }
}

static std::vector<effect_on_condition_id> load_eoc_vector( const JsonObject &jo,
        std::string_view member, std::string_view src )
{
    std::vector<effect_on_condition_id> eocs;
    if( jo.has_array( member ) ) {
        for( JsonValue jv : jo.get_array( member ) ) {
            eocs.push_back( effect_on_conditions::load_inline_eoc( jv, src ) );
        }
    } else if( jo.has_member( member ) ) {
        eocs.push_back( effect_on_conditions::load_inline_eoc( jo.get_member( member ), src ) );
    }
    return eocs;
}

struct eoc_entry {
    effect_on_condition_id id;
    std::optional<str_or_var> var;
};
static std::vector<eoc_entry>
load_eoc_vector_id_and_var(
    const JsonObject &jo, std::string_view member, std::string_view src )
{
    std::vector<eoc_entry> eocs_entries;
    auto process_jv = [member, &eocs_entries, &src]( const JsonValue & jv ) {
        eoc_entry entry;
        if( jv.test_object() ) {
            JsonObject jo = jv.get_object();
            jo.allow_omitted_members();
            if( !jo.has_member( "id" ) ) {
                entry.var = get_str_or_var( jv, member, false );
            }
        }
        if( !entry.var ) {
            entry.id = effect_on_conditions::load_inline_eoc( jv, src );
        }
        eocs_entries.push_back( entry );
    };
    if( jo.has_array( member ) ) {
        for( JsonValue jv : jo.get_array( member ) ) {
            process_jv( jv );
        }
    } else if( jo.has_member( member ) ) {
        process_jv( jo.get_member( member ) );
    }
    return eocs_entries;
}


/** Time (in turns) and cost (in cent) for training: */
time_duration calc_skill_training_time_char( const Character &teacher, const Character &student,
        const skill_id &skill )
{
    return 1_hours + 30_minutes * student.get_skill_level( skill ) -
           1_minutes * teacher.get_skill_level( skill );
}

int calc_skill_training_cost_char( const Character &teacher, const Character &student,
                                   const skill_id &skill )
{
    if( friendly_teacher( student, teacher ) ) {
        return 0;
    }
    int skill_level = student.get_knowledge_level( skill );
    return 1000 * ( 1 + skill_level ) * ( 1 + skill_level );
}

time_duration calc_proficiency_training_time( const Character &, const Character &student,
        const proficiency_id &proficiency )
{
    return std::min( 30_minutes, student.proficiency_training_needed( proficiency ) );
}

int calc_proficiency_training_cost( const Character &teacher, const Character &student,
                                    const proficiency_id &proficiency )
{
    if( friendly_teacher( student, teacher ) ) {
        return 0;
    }
    return to_seconds<int>( calc_proficiency_training_time( teacher, student, proficiency ) );
}

// TODO: all styles cost the same and take the same time to train,
// maybe add values to the ma_style class to makes this variable
// TODO: maybe move this function into the ma_style class? Or into the NPC class?
time_duration calc_ma_style_training_time( const Character &, const Character &,
        const matype_id & )
{
    return 30_minutes;
}

int calc_ma_style_training_cost( const Character &teacher, const Character &student,
                                 const matype_id & )
{
    if( friendly_teacher( student, teacher ) ) {
        return 0;
    }
    return 800;
}

// quicker to learn with instruction as opposed to books.
// if this is a known spell, then there is a set time to gain some exp.
// if player doesn't know this spell, then the NPC will teach all of it
// which takes max 6 hours, min 3 hours.
// TODO: a system for NPCs to train new stuff in bits and pieces
// and remember the progress.
time_duration calc_spell_training_time( const Character &, const Character &student,
                                        const spell_id &id )
{
    if( student.magic->knows_spell( id ) ) {
        return 1_hours;
    } else {
        const int time_int = student.magic->time_to_learn_spell( student, id ) / 50;
        return time_duration::from_seconds( clamp( time_int, 7200, 21600 ) );
    }
}

static int calc_spell_training_cost_gen( const bool knows, int difficulty, int level )
{
    int ret = ( 100 * std::max( 1, difficulty ) * std::max( 1, level ) );
    if( !knows ) {
        ret = ret * 2;
    }
    return ret;
}

int calc_spell_training_cost( const Character &teacher, const Character &student,
                              const spell_id &id )
{
    if( friendly_teacher( student, teacher ) ) {
        return 0;
    }
    const spell &temp_spell = teacher.magic->get_spell( id );
    const bool knows = student.magic->knows_spell( id );
    return calc_spell_training_cost_gen( knows, temp_spell.get_difficulty( student ),
                                         temp_spell.get_level() );
}

int Character::calc_spell_training_cost( const bool knows, int difficulty, int level ) const
{
    const npc *n = as_npc();
    if( !n || n->is_player_ally() ) {
        return 0;
    }
    return calc_spell_training_cost_gen( knows, difficulty, level );
}

// Rescale values from "mission scale" to "opinion scale"
int npc_trading::cash_to_favor( const npc &, int cash )
{
    // TODO: It should affect different NPCs to a different degree
    // Square root of mission value in dollars
    // ~31 for zed mom, 50 for horde master, ~63 for plutonium cells
    double scaled_mission_val = std::sqrt( cash / 100.0 );
    return roll_remainder( scaled_mission_val );
}

enum npc_chat_menu {
    NPC_CHAT_DONE,
    NPC_CHAT_TALK,
    NPC_CHAT_YELL,
    NPC_CHAT_EMOTE,
    NPC_CHAT_START_SEMINAR,
    NPC_CHAT_SENTENCE,
    NPC_CHAT_GUARD,
    NPC_CHAT_MOVE_TO_POS,
    NPC_CHAT_FOLLOW,
    NPC_CHAT_AWAKE,
    NPC_CHAT_MOUNT,
    NPC_CHAT_DISMOUNT,
    NPC_CHAT_DANGER,
    NPC_CHAT_ORDERS,
    NPC_CHAT_NO_GUNS,
    NPC_CHAT_PULP,
    NPC_CHAT_FOLLOW_CLOSE,
    NPC_CHAT_MOVE_FREELY,
    NPC_CHAT_SLEEP,
    NPC_CHAT_FORBID_ENGAGE,
    NPC_CHAT_CLEAR_OVERRIDES,
    NPC_CHAT_ANIMAL_VEHICLE_FOLLOW,
    NPC_CHAT_ANIMAL_VEHICLE_STOP_FOLLOW,
    NPC_CHAT_COMMAND_MAGIC_VEHICLE_FOLLOW,
    NPC_CHAT_COMMAND_MAGIC_VEHICLE_STOP_FOLLOW,
    NPC_CHAT_ACTIVITIES,
    NPC_CHAT_ACTIVITIES_MOVE_LOOT,
    NPC_CHAT_ACTIVITIES_BUTCHERY,
    NPC_CHAT_ACTIVITIES_CHOP_PLANKS,
    NPC_CHAT_ACTIVITIES_CHOP_TREES,
    NPC_CHAT_ACTIVITIES_CONSTRUCTION,
    NPC_CHAT_ACTIVITIES_CRAFT,
    NPC_CHAT_ACTIVITIES_DISASSEMBLY,
    NPC_CHAT_ACTIVITIES_FARMING,
    NPC_CHAT_ACTIVITIES_FISHING,
    NPC_CHAT_ACTIVITIES_MINING,
    NPC_CHAT_ACTIVITIES_MOPPING,
    NPC_CHAT_ACTIVITIES_READ_REPEATEDLY,
    NPC_CHAT_ACTIVITIES_VEHICLE_DECONSTRUCTION,
    NPC_CHAT_ACTIVITIES_VEHICLE_REPAIR,
    NPC_CHAT_ACTIVITIES_UNASSIGN,
    NPC_CHAT_EDIT_AI_PROMPT,
    NPC_CHAT_EDIT_AI_PROMPT_FOR_IMAGE,
    NPC_CHAT_EDIT_FREE_CHAT_PROMPT,
    NPC_CHAT_EDIT_PROACTIVE_PROMPT
};

// given a vector of NPCs, presents a menu to allow a player to pick one.
// everyone == true adds another entry at the end to allow selecting all listed NPCs
// this implies a return value of npc_list.size() means "everyone"
static int npc_select_menu( const std::vector<npc *> &npc_list, const std::string &prompt,
                            const bool everyone = true )
{
    if( npc_list.empty() ) {
        return -1;
    }
    const int npc_count = npc_list.size();
    if( npc_count == 1 ) {
        return 0;
    } else {
        uilist nmenu;
        std::vector<tripoint_bub_ms> locations;
        nmenu.text = prompt;
        for( const npc *elem : npc_list ) {
            nmenu.addentry( -1, true, MENU_AUTOASSIGN, elem->name_and_activity() );
            locations.emplace_back( elem->pos_bub() );
        }
        if( npc_count > 1 && everyone ) {
            nmenu.addentry( -1, true, MENU_AUTOASSIGN, _( "Everyone" ) );
            locations.emplace_back( get_avatar().pos_bub() );
        }
        pointmenu_cb callback( locations );
        nmenu.callback = &callback;
        nmenu.query();
        return nmenu.ret;
    }

}

static int creature_select_menu( const std::vector<Creature *> &talker_list,
                                 const std::string &prompt,
                                 const bool everyone = true )
{
    if( talker_list.empty() ) {
        return -1;
    }
    const int npc_count = talker_list.size();
    if( npc_count == 1 ) {
        return 0;
    } else {
        uilist nmenu;
        std::vector<tripoint_bub_ms> locations;
        nmenu.text = prompt;
        for( const Creature *elem : talker_list ) {
            if( elem->is_npc() ) {
                nmenu.addentry( -1, true, MENU_AUTOASSIGN, elem->as_npc()->name_and_activity() );
            } else {
                nmenu.addentry( -1, true, MENU_AUTOASSIGN, elem->disp_name() );
            }
            locations.emplace_back( elem->pos_bub() );
        }
        if( npc_count > 1 && everyone ) {
            nmenu.addentry( -1, true, MENU_AUTOASSIGN, _( "Everyone" ) );
            locations.emplace_back( get_avatar().pos_bub() );
        }
        pointmenu_cb callback( locations );
        nmenu.callback = &callback;
        nmenu.query();
        return nmenu.ret;
    }
}

std::vector<int> npcs_select_menu( const std::vector<Character *> &npc_list,
                                   const std::string &prompt,
                                   const std::function<bool( const Character * )> &exclude_func )
{
    std::vector<int> picked;
    if( npc_list.empty() ) {
        return picked;
    }
    const int npc_count = npc_list.size();
    int last_index = 0;
    do {
        uilist nmenu;
        nmenu.text = prompt;
        for( int i = 0; i < npc_count; i++ ) {
            std::string entry;
            if( std::find( picked.begin(), picked.end(), i ) != picked.end() ) {
                entry = "* ";
            }
            bool enable = exclude_func == nullptr || !exclude_func( npc_list[i] );
            entry += npc_list[i]->name_and_maybe_activity();
            nmenu.addentry( i, enable, MENU_AUTOASSIGN, entry );
        }
        nmenu.addentry( npc_count, true, 'e', _( "Everyone" ) );
        nmenu.addentry( npc_count + 1, true, 'f', _( "Finish selection" ) );
        nmenu.selected = nmenu.fselected = last_index;
        nmenu.query();
        if( nmenu.ret < 0 ) {
            return std::vector<int>();
        } else if( nmenu.ret == npc_count ) {
            picked.resize( npc_count );
            std::iota( picked.begin(), picked.end(), 0 );
            last_index = nmenu.fselected;
            continue;
        } else if( nmenu.ret > npc_count ) {
            break;
        }
        std::vector<int>::iterator exists = std::find( picked.begin(), picked.end(), nmenu.ret );
        if( exists != picked.end() ) {
            picked.erase( exists );
        } else {
            picked.push_back( nmenu.ret );
        }
        last_index = nmenu.fselected;
    } while( true );
    return picked;
}

static std::string training_select_menu( const Character &c, const std::string &prompt )
{
    int i = 0;
    uilist nmenu;
    nmenu.text = prompt;
    std::vector<std::string> trainlist;
    for( const std::pair<const skill_id, SkillLevel> &s : *c._skills ) {
        bool enabled = s.first->is_teachable() && s.second.level() > 0;
        std::string entry = string_format( "%s: %s (%d)", _( "Skill" ), s.first->name(), s.second.level() );
        nmenu.addentry( i, enabled, MENU_AUTOASSIGN, entry );
        trainlist.emplace_back( s.first.c_str() );
        i++;
    }
    for( const proficiency_id &p : c.known_proficiencies() ) {
        std::string entry = string_format( "%s: %s", _( "Proficiency" ), p->name() );
        nmenu.addentry( i, p->is_teachable(), MENU_AUTOASSIGN, entry );
        trainlist.emplace_back( p.c_str() );
        i++;
    }
    for( const matype_id &m : c.known_styles( true ) ) {
        std::string entry = string_format( "%s: %s", _( "Style" ), m->name.translated() );
        nmenu.addentry( i, m->teachable, MENU_AUTOASSIGN, entry );
        trainlist.emplace_back( m.c_str() );
        i++;
    }
    for( const spell_id &s : c.magic->spells() ) {
        std::string entry = string_format( "%s: %s", _( "Spell" ), s->name.translated() );
        nmenu.addentry( i, s->teachable, MENU_AUTOASSIGN, entry );
        trainlist.emplace_back( s.c_str() );
        i++;
    }
    nmenu.query();
    if( nmenu.ret > -1 && nmenu.ret < static_cast<int>( trainlist.size() ) ) {
        return trainlist[nmenu.ret];
    }
    return "";
}

static void npc_batch_override_toggle(
    const std::vector<npc *> &npc_list, ally_rule rule, bool state )
{
    for( npc *p : npc_list ) {
        p->rules.toggle_specific_override_state( rule, state );
    }
}

static void npc_temp_orders_menu( const std::vector<npc *> &npc_list )
{
    if( npc_list.empty() ) {
        return;
    }
    npc *guy = npc_list.front();
    Character &player_character = get_player_character();
    bool done = false;
    uilist nmenu;

    while( !done ) {
        int override_count = 0;
        std::string output_string = string_format( _( "%s currently has these temporary orders:" ),
                                    guy->get_name() );
        for( const auto &rule : ally_rule_strs ) {
            if( guy->rules.has_override_enable( rule.second.rule ) ) {
                override_count++;
                output_string += "\n  ";
                output_string += ( guy->rules.has_override( rule.second.rule ) ? rule.second.rule_true_text :
                                   rule.second.rule_false_text );
            }
        }
        if( override_count == 0 ) {
            output_string += std::string( "\n  " ) + _( "None." ) + "\n";
        }
        if( npc_list.size() > 1 ) {
            output_string += std::string( "\n" ) +
                             _( "Other followers might have different temporary orders." );
        }
        nmenu.reset();
        nmenu.text = _( "Issue what temporary order?" );
        nmenu.desc_enabled = true;
        parse_tags( output_string, player_character, *guy );
        nmenu.footer_text = output_string;
        nmenu.addentry( NPC_CHAT_DONE, true, 'd', _( "Done issuing orders" ) );
        nmenu.addentry( NPC_CHAT_FORBID_ENGAGE, true, 'f',
                        guy->rules.has_override_enable( ally_rule::forbid_engage ) ?
                        _( "Go back to your usual engagement habits" ) : _( "Don't engage hostiles for the time being" ) );
        nmenu.addentry( NPC_CHAT_NO_GUNS, true, 'g', guy->rules.has_override_enable( ally_rule::use_guns ) ?
                        _( "Use whatever weapon you normally would" ) : _( "Don't use ranged weapons for a while" ) );
        nmenu.addentry( NPC_CHAT_PULP, true, 'p', guy->rules.has_override_enable( ally_rule::allow_pulp ) ?
                        _( "Pulp zombies if you like" ) : _( "Hold off on pulping zombies for a while" ) );
        nmenu.addentry( NPC_CHAT_FOLLOW_CLOSE, true, 'c',
                        guy->rules.has_override_enable( ally_rule::follow_close ) &&
                        guy->rules.has_override( ally_rule::follow_close ) ?
                        _( "Go back to keeping your usual distance" ) : _( "Stick close to me for now" ) );
        nmenu.addentry( NPC_CHAT_MOVE_FREELY, true, 'm',
                        guy->rules.has_override_enable( ally_rule::follow_close ) &&
                        !guy->rules.has_override( ally_rule::follow_close ) ?
                        _( "Go back to keeping your usual distance" ) : _( "Move farther from me if you need to" ) );
        nmenu.addentry( NPC_CHAT_SLEEP, true, 's',
                        guy->rules.has_override_enable( ally_rule::allow_sleep ) ?
                        _( "Go back to your usual sleeping habits" ) : _( "Take a nap if you need it" ) );
        nmenu.addentry( NPC_CHAT_CLEAR_OVERRIDES, true, 'o', _( "Let's go back to your usual behaviors" ) );
        nmenu.query();

        switch( nmenu.ret ) {
            case NPC_CHAT_FORBID_ENGAGE:
                npc_batch_override_toggle( npc_list, ally_rule::forbid_engage, true );
                break;
            case NPC_CHAT_NO_GUNS:
                npc_batch_override_toggle( npc_list, ally_rule::use_guns, false );
                break;
            case NPC_CHAT_PULP:
                npc_batch_override_toggle( npc_list, ally_rule::allow_pulp, false );
                break;
            case NPC_CHAT_FOLLOW_CLOSE:
                npc_batch_override_toggle( npc_list, ally_rule::follow_close, true );
                break;
            case NPC_CHAT_MOVE_FREELY:
                npc_batch_override_toggle( npc_list, ally_rule::follow_close, false );
                break;
            case NPC_CHAT_SLEEP:
                npc_batch_override_toggle( npc_list, ally_rule::allow_sleep, true );
                break;
            case NPC_CHAT_CLEAR_OVERRIDES:
                for( npc *p : npc_list ) {
                    p->rules.clear_overrides();
                }
                break;
            default:
                done = true;
                break;
        }
    }

}

static int npc_activities_menu()
{
    uilist nmenu;
    nmenu.text = _( "What should be worked on?" );

    nmenu.addentry( NPC_CHAT_ACTIVITIES_MOVE_LOOT, true, 'l', _( "Organizing loot into zones" ) );
    nmenu.addentry( NPC_CHAT_ACTIVITIES_BUTCHERY, true, 'b', _( "Butchering corpses" ) );
    nmenu.addentry( NPC_CHAT_ACTIVITIES_CHOP_TREES, true, 't', _( "Chopping down trees" ) );
    nmenu.addentry( NPC_CHAT_ACTIVITIES_CHOP_PLANKS, true, 'p', _( "Chopping logs into planks" ) );
    nmenu.addentry( NPC_CHAT_ACTIVITIES_CONSTRUCTION, true, 'c', _( "Constructing blueprints" ) );
    nmenu.addentry( NPC_CHAT_ACTIVITIES_CRAFT, true, 'C', _( "Crafting item" ) );
    nmenu.addentry( NPC_CHAT_ACTIVITIES_DISASSEMBLY, true, 'd', _( "Disassembly of items" ) );
    nmenu.addentry( NPC_CHAT_ACTIVITIES_FARMING, true, 'f', _( "Farming plots" ) );
    nmenu.addentry( NPC_CHAT_ACTIVITIES_FISHING, true, 'F', _( "Fishing in a zone" ) );
    nmenu.addentry( NPC_CHAT_ACTIVITIES_MINING, true, 'M', _( "Mining out tiles" ) );
    nmenu.addentry( NPC_CHAT_ACTIVITIES_MOPPING, true, 'm', _( "Mopping up stains" ) );
    nmenu.addentry( NPC_CHAT_ACTIVITIES_READ_REPEATEDLY, true, 'R',
                    _( "Study from books you have in order" ) );
    nmenu.addentry( NPC_CHAT_ACTIVITIES_VEHICLE_DECONSTRUCTION, true, 'v',
                    _( "Deconstructing vehicles" ) );
    nmenu.addentry( NPC_CHAT_ACTIVITIES_VEHICLE_REPAIR, true, 'V', _( "Repairing vehicles" ) );
    nmenu.addentry( NPC_CHAT_ACTIVITIES_UNASSIGN, true, '-',
                    _( "Taking it easy (Stop what they are working on)" ) );

    nmenu.query();

    return nmenu.ret;
}

static void tell_veh_stop_following()
{
    Character &player_character = get_player_character();
    for( wrapped_vehicle &veh : get_map().get_vehicles() ) {
        vehicle *v = veh.v;
        if( v->has_engine_type( fuel_type_animal, false ) && v->is_owned_by( player_character ) ) {
            v->is_following = false;
            v->engine_on = false;
        }
    }
}

static void assign_veh_to_follow()
{
    map &here = get_map();

    Character &player_character = get_player_character();
    for( wrapped_vehicle &veh : here.get_vehicles() ) {
        vehicle *v = veh.v;
        if( v->has_engine_type( fuel_type_animal, false ) && v->is_owned_by( player_character ) ) {
            v->activate_animal_follow( here );
        }
    }
}

static void tell_magic_veh_to_follow()
{
    Character &player_character = get_player_character();
    for( wrapped_vehicle &veh : get_map().get_vehicles() ) {
        vehicle *v = veh.v;
        if( v->magic ) {
            for( const vpart_reference &vp : v->get_all_parts() ) {
                const vpart_info &vpi = vp.info();
                if( vpi.has_flag( "MAGIC_FOLLOW" ) && v->is_owned_by( player_character ) ) {
                    v->activate_magical_follow();
                    break;
                }
            }
        }
    }
}

static void tell_magic_veh_stop_following()
{
    for( wrapped_vehicle &veh : get_map().get_vehicles() ) {
        vehicle *v = veh.v;
        if( v->magic ) {
            for( const vpart_reference &vp : v->get_all_parts() ) {
                const vpart_info &vpi = vp.info();
                if( vpi.has_flag( "MAGIC_FOLLOW" ) ) {
                    v->is_following = false;
                    v->engine_on = false;
                    break;
                }
            }
        }
    }
}

void game::chat()
{
    map &here = get_map();

    Character &player_character = get_player_character();
    int volume = player_character.get_shout_volume();

    const std::vector<Creature *> available = get_creatures_if( [&]( const Creature & guy ) {
        // TODO: Get rid of the z-level check when z-level vision gets "better"
        return ( guy.is_npc() || ( guy.is_monster() &&
                                   guy.as_monster()->has_flag( mon_flag_CONVERSATION ) &&
                                   !guy.as_monster()->type->chat_topics.empty() ) ) && u.posz() == guy.posz() &&
               u.sees( here, guy.pos_bub( here ) ) &&
               rl_dist( u.pos_abs(), guy.pos_abs() ) <= SEEX * 2;
    } );
    const int available_count = available.size();
    const std::vector<npc *> followers = get_npcs_if( [&]( const npc & guy ) {
        return guy.is_player_ally() && guy.is_following() && guy.can_hear( u.pos_bub(), volume );
    } );
    const int follower_count = followers.size();
    const std::vector<npc *> guards = get_npcs_if( [&]( const npc & guy ) {
        return guy.mission == NPC_MISSION_GUARD_ALLY &&
               guy.companion_mission_role_id != "FACTION_CAMP" &&
               guy.can_hear( u.pos_bub(), volume );
    } );
    const int guard_count = guards.size();

    const std::vector<npc *> available_for_activities = get_npcs_if( [&]( const npc & guy ) {
        return guy.is_player_ally() && guy.can_hear( u.pos_bub(), volume ) &&
               guy.companion_mission_role_id != "FACTION CAMP";
    } );
    const int available_for_activities_count = available_for_activities.size();

    if( player_character.has_trait( trait_PROF_FOODP ) &&
        !( player_character.is_wearing( itype_foodperson_mask ) ||
           player_character.is_wearing( itype_foodperson_mask_on ) ) ) {
        add_msg( m_warning, _( "You can't speak without your face!" ) );
        return;
    }
    std::vector<vehicle *> animal_vehicles;
    std::vector<vehicle *> following_vehicles;
    std::vector<vehicle *> magic_vehicles;
    std::vector<vehicle *> magic_following_vehicles;
    for( wrapped_vehicle &veh : here.get_vehicles() ) {
        vehicle *&v = veh.v;
        if( v->has_engine_type( fuel_type_animal, false ) &&
            v->is_owned_by( player_character ) ) {
            animal_vehicles.push_back( v );
            if( v->is_following ) {
                following_vehicles.push_back( v );
            }
        }
        if( v->magic ) {
            for( const vpart_reference &vp : v->get_all_parts() ) {
                const vpart_info &vpi = vp.info();
                if( vpi.has_flag( "MAGIC_FOLLOW" ) ) {
                    magic_vehicles.push_back( v );
                    if( v->is_following ) {
                        magic_following_vehicles.push_back( v );
                    }
                    break;
                }
            }
        }
    }

    uilist nmenu;
    nmenu.text = std::string( _( "What do you want to do?" ) );

    if( !available.empty() ) {
        const Creature *guy = available.front();
        std::string title;
        if( guy->is_npc() ) {
            title = guy->as_npc()->name_and_activity();
        } else if( guy->is_monster() ) {
            title = guy->as_monster()->disp_name();
        }
        nmenu.addentry( NPC_CHAT_TALK, true, 't', available_count == 1 ?
                        string_format( _( "Talk to %s" ), title ) :
                        _( "Talk to…" ) );
    }

    if( !available_for_activities.empty() ) {
        const Creature *guy = available_for_activities.front();
        std::string title;
        if( guy->is_npc() ) {
            title = guy->as_npc()->name_and_activity();
        } else if( guy->is_monster() ) {
            title = guy->as_monster()->disp_name();
        }
        nmenu.addentry( NPC_CHAT_ACTIVITIES, true, 'A', available_for_activities_count == 1 ?
                        string_format( _( "Tell %s to work on…" ), title ) :
                        _( "Tell someone to work on…" )
                      );
    }

    nmenu.addentry( NPC_CHAT_YELL, true, 'a', _( "Yell" ) );
    nmenu.addentry( NPC_CHAT_SENTENCE, true, 'b', _( "Yell a sentence" ) );
    nmenu.addentry( NPC_CHAT_EMOTE, true, 'E', _( "Emote" ) );
    if( !animal_vehicles.empty() ) {
        nmenu.addentry( NPC_CHAT_ANIMAL_VEHICLE_FOLLOW, true, 'F',
                        _( "Whistle at your animals pulling vehicles to follow you." ) );
    }
    if( !magic_vehicles.empty() ) {
        nmenu.addentry( NPC_CHAT_COMMAND_MAGIC_VEHICLE_FOLLOW, true, 'Q',
                        _( "Utter a magical command that will order your magical vehicles to follow you." ) );
    }
    if( !magic_following_vehicles.empty() ) {
        nmenu.addentry( NPC_CHAT_COMMAND_MAGIC_VEHICLE_STOP_FOLLOW, true, 'q',
                        _( "Utter a magical command that will order your magical vehicles to stop following you." ) );
    }
    if( !following_vehicles.empty() ) {
        nmenu.addentry( NPC_CHAT_ANIMAL_VEHICLE_STOP_FOLLOW, true, 'S',
                        _( "Whistle at your animals pulling vehicles to stop following you." ) );
    }
    if( !guards.empty() ) {
        nmenu.addentry( NPC_CHAT_FOLLOW, true, 'f', guard_count == 1 ?
                        string_format( _( "Tell %s to follow" ), guards.front()->get_name() ) :
                        _( "Tell someone to follow…" )
                      );
    }
    if( !followers.empty() ) {
        bool enable_seminar = !player_character.has_effect( effect_asked_to_train );
        nmenu.addentry( NPC_CHAT_START_SEMINAR, enable_seminar, 'T',
                        enable_seminar ? _( "Start a training seminar" ) :
                        _( "Start a training seminar (You've already taught enough for now)" ) );
        nmenu.addentry( NPC_CHAT_GUARD, true, 'g', follower_count == 1 ?
                        string_format( _( "Tell %s to guard" ), followers.front()->get_name() ) :
                        _( "Tell someone to guard…" )
                      );
        nmenu.addentry( NPC_CHAT_MOVE_TO_POS, true, 'G',
                        follower_count == 1 ? string_format( _( "Tell %s to move to location" ),
                                followers.front()->get_name() ) : _( "Tell someone to move to location…" ) );
        nmenu.addentry( NPC_CHAT_AWAKE, true, 'w', _( "Tell everyone on your team to wake up" ) );
        nmenu.addentry( NPC_CHAT_MOUNT, true, 'M', _( "Tell everyone on your team to mount up" ) );
        nmenu.addentry( NPC_CHAT_DISMOUNT, true, 'm', _( "Tell everyone on your team to dismount" ) );
        nmenu.addentry( NPC_CHAT_DANGER, true, 'D',
                        _( "Tell everyone on your team to prepare for danger" ) );
        nmenu.addentry( NPC_CHAT_CLEAR_OVERRIDES, true, 'r',
                        _( "Tell everyone on your team to relax (Clear Overrides)" ) );
        nmenu.addentry( NPC_CHAT_ORDERS, true, 'o', _( "Tell everyone on your team to temporarily…" ) );
        nmenu.addentry( NPC_CHAT_EDIT_AI_PROMPT, true, 'p', _( "自定义AI提示词【文本】" ) );
        nmenu.addentry( NPC_CHAT_EDIT_AI_PROMPT_FOR_IMAGE, true, 'p',
                        _( "自定义AI提示词【生图】" ) );
        nmenu.addentry( NPC_CHAT_EDIT_FREE_CHAT_PROMPT, true, 'x', _( "自定义自由对话提示词" ) );
        nmenu.addentry( NPC_CHAT_EDIT_PROACTIVE_PROMPT, true, 'a', _( "自定义主动发言提示词" ) );
    }
    std::string message;
    std::string yell_msg;
    std::string emote_msg;
    bool is_order = true;
    nmenu.query();

    if( nmenu.ret < 0 ) {
        return;
    }

    switch( nmenu.ret ) {
        case NPC_CHAT_TALK: {
            const int npcselect = creature_select_menu( available, _( "Talk to whom?" ), false );
            if( npcselect < 0 ) {
                return;
            }
            get_avatar().talk_to( get_talker_for( *available[npcselect] ) );
            break;
        }
        case NPC_CHAT_YELL:
            is_order = false;
            message = _( "loudly." );
            break;
        case NPC_CHAT_SENTENCE: {
            std::string popupdesc = _( "Enter a sentence to yell" );
            string_input_popup popup;
            popup.title( _( "Yell a sentence" ) )
            .width( 64 )
            .description( popupdesc )
            .identifier( "sentence" )
            .max_length( 128 )
            .query();
            yell_msg = popup.text();
            is_order = false;
            break;
        }
        case NPC_CHAT_EMOTE: {
            std::string popupdesc =
                _( "What do you want to emote?  (This will have no in-game effect!)" );
            string_input_popup popup;
            popup.title( _( "Emote" ) )
            .width( 64 )
            .description( popupdesc )
            .identifier( "sentence" )
            .max_length( 128 )
            .query();
            emote_msg = popup.text();
            is_order = false;
            break;
        }
        case NPC_CHAT_START_SEMINAR: {
            const std::string &t = training_select_menu( player_character,
                                   _( "What would you like to teach?" ) );
            if( t.empty() ) {
                return;
            }
            int id_type = -1;
            std::vector<Character *> clist( followers.begin(), followers.end() );
            const std::string query_str = _( "Who should participate in the training seminar?" );
            std::vector<int> selected;
            skill_id sk( t );
            if( sk.is_valid() ) {
                selected = npcs_select_menu( clist, query_str, [&]( const Character * n ) {
                    return !n ||
                           n->get_knowledge_level( sk ) >= static_cast<int>( player_character.get_skill_level( sk ) );
                } );
                id_type = 0;
            }
            matype_id ma( t );
            if( ma.is_valid() ) {
                selected = npcs_select_menu( clist, query_str, [&]( const Character * n ) {
                    return !n || n->has_martialart( ma );
                } );
                id_type = 1;
            }
            proficiency_id pr( t );
            if( pr.is_valid() ) {
                selected = npcs_select_menu( clist, query_str, [&]( const Character * n ) {
                    return !n || n->has_proficiency( pr );
                } );
                id_type = 2;
            }
            spell_id sp( t );
            if( sp.is_valid() ) {
                selected = npcs_select_menu( clist, query_str, [&]( const Character * n ) {
                    return !n || ( n->magic->knows_spell( sp ) &&
                                   n->magic->get_spell( sp ).get_level() >= player_character.magic->get_spell( sp ).get_level() );
                } );
                id_type = 3;
            }
            if( selected.empty() ) {
                return;
            }
            std::vector<Character *> to_train;
            for( int i : selected ) {
                if( followers[i] ) {
                    to_train.push_back( followers[i] );
                }
            }
            talk_function::teach_domain d;
            d.skill = id_type == 0 ? sk : skill_id();
            d.style = id_type == 1 ? ma : matype_id();
            d.prof = id_type == 2 ? pr : proficiency_id();
            d.spell = id_type == 3 ? sp : spell_id();
            talk_function::start_training_gen( player_character, to_train, d );
            break;
        }
        case NPC_CHAT_GUARD: {
            const int npcselect = npc_select_menu( followers, _( "Who should guard here?" ) );
            if( npcselect < 0 ) {
                return;
            }
            if( npcselect == follower_count ) {
                for( npc *them : followers ) {
                    talk_function::assign_guard( *them );
                }
                yell_msg = _( "Everyone guard here!" );
            } else {
                talk_function::assign_guard( *followers[npcselect] );
                yell_msg = string_format( _( "Guard here, %s!" ), followers[npcselect]->get_name() );
            }
            break;
        }
        case NPC_CHAT_MOVE_TO_POS: {
            const int npcselect = npc_select_menu( followers, _( "Who should move?" ) );
            if( npcselect < 0 ) {
                return;
            }

            std::optional<tripoint_bub_ms> p = look_around();

            if( !p ) {
                return;
            }

            if( here.impassable( *p ) ) {
                add_msg( m_info, _( "This destination can't be reached." ) );
                return;
            }

            if( npcselect == follower_count ) {
                for( npc *them : followers ) {
                    them->goto_to_this_pos = here.get_abs( *p );
                }
                yell_msg = _( "Everyone move there!" );
            } else {
                followers[npcselect]->goto_to_this_pos = here.get_abs( *p );
                yell_msg = string_format( _( "Move there, %s!" ), followers[npcselect]->get_name() );
            }
            break;
        }
        case NPC_CHAT_FOLLOW: {
            const int npcselect = npc_select_menu( guards, _( "Who should follow you?" ) );
            if( npcselect < 0 ) {
                return;
            }
            if( npcselect == guard_count ) {
                for( npc *them : guards ) {
                    talk_function::stop_guard( *them );
                }
                yell_msg = _( "Everyone follow me!" );
            } else {
                talk_function::stop_guard( *guards[npcselect] );
                yell_msg = string_format( _( "Follow me, %s!" ), guards[npcselect]->get_name() );
            }
            break;
        }
        case NPC_CHAT_AWAKE:
            for( npc *them : followers ) {
                talk_function::wake_up( *them );
            }
            yell_msg = _( "Stay awake!" );
            break;
        case NPC_CHAT_MOUNT:
            for( npc *them : followers ) {
                if( them->has_effect( effect_riding ) || them->is_hallucination() ) {
                    continue;
                }
                talk_function::find_mount( *them );
            }
            yell_msg = _( "Mount up!" );
            break;
        case NPC_CHAT_DISMOUNT:
            for( npc *them : followers ) {
                if( them->has_effect( effect_riding ) ) {
                    them->npc_dismount();
                }
            }
            yell_msg = _( "Dismount!" );
            break;
        case NPC_CHAT_DANGER:
            for( npc *them : followers ) {
                them->rules.set_danger_overrides();
            }
            yell_msg = _( "We're in danger.  Stay awake, stay close, don't go wandering off, "
                          "and don't open any doors." );
            break;
        case NPC_CHAT_CLEAR_OVERRIDES:
            for( npc *p : followers ) {
                talk_function::clear_overrides( *p );
            }
            yell_msg = _( "As you were." );
            break;
        case NPC_CHAT_ORDERS:
            npc_temp_orders_menu( followers );
            break;
        case NPC_CHAT_EDIT_AI_PROMPT: {
            const int npcselect = creature_select_menu( available, _( "为谁编辑自定义AI提示词?" ), false );
            if( npcselect < 0 || available[npcselect]->as_npc() == nullptr ) {
                return;
            }
            talk_function::edit_ai_prompt( *available[npcselect]->as_npc() );
            break;
        }
        case NPC_CHAT_EDIT_AI_PROMPT_FOR_IMAGE: {
            const int npcselect = creature_select_menu( available, _( "为谁编辑自定义AI提示词?" ), false );
            if( npcselect < 0 || available[npcselect]->as_npc() == nullptr ) {
                return;
            }
            talk_function::edit_ai_prompt_for_image( *available[npcselect]->as_npc() );
            break;
        }
        case NPC_CHAT_EDIT_FREE_CHAT_PROMPT: {
            const int npcselect = creature_select_menu( available, _( "为谁编辑自由对话提示词?" ), false );
            if( npcselect < 0 || available[npcselect]->as_npc() == nullptr ) {
                return;
            }
            talk_function::edit_free_chat_prompt( *available[npcselect]->as_npc() );
            break;
        }
        case NPC_CHAT_EDIT_PROACTIVE_PROMPT: {
            const int npcselect = creature_select_menu( available, _( "为谁编辑主动发言提示词?" ), false );
            if( npcselect < 0 || available[npcselect]->as_npc() == nullptr ) {
                return;
            }
            talk_function::edit_proactive_prompt( *available[npcselect]->as_npc() );
            break;
        }
        case NPC_CHAT_ANIMAL_VEHICLE_FOLLOW:
            assign_veh_to_follow();
            break;
        case NPC_CHAT_ANIMAL_VEHICLE_STOP_FOLLOW:
            tell_veh_stop_following();
            break;
        case NPC_CHAT_COMMAND_MAGIC_VEHICLE_FOLLOW:
            tell_magic_veh_to_follow();
            break;
        case NPC_CHAT_COMMAND_MAGIC_VEHICLE_STOP_FOLLOW:
            tell_magic_veh_stop_following();
            break;
        case NPC_CHAT_ACTIVITIES: {
            const int activity = npc_activities_menu();
            if( activity == UILIST_CANCEL ) {
                return;
            }

            std::vector<int> npcs_selected;

            if( available_for_activities_count == 1 ) {
                npcs_selected.push_back( 0 );
            } else {
                std::vector<Character *> clist( available_for_activities.begin(), available_for_activities.end() );
                npcs_selected = npcs_select_menu( clist, _( "Who should we assign?" ), nullptr );
            }

            for( int i : npcs_selected ) {

                npc *selected_npc = available_for_activities[i];

                switch( activity ) {
                    case NPC_CHAT_ACTIVITIES_MOVE_LOOT: {
                        talk_function::sort_loot( *selected_npc );
                        break;
                    }
                    case NPC_CHAT_ACTIVITIES_BUTCHERY: {
                        talk_function::do_butcher( *selected_npc );
                        break;
                    }
                    case NPC_CHAT_ACTIVITIES_CHOP_PLANKS: {
                        talk_function::do_chop_plank( *selected_npc );
                        break;
                    }
                    case NPC_CHAT_ACTIVITIES_CHOP_TREES: {
                        talk_function::do_chop_trees( *selected_npc );
                        break;
                    }
                    case NPC_CHAT_ACTIVITIES_CONSTRUCTION: {
                        talk_function::do_construction( *selected_npc );
                        break;
                    }
                    case NPC_CHAT_ACTIVITIES_CRAFT: {
                        talk_function::do_craft( *selected_npc );
                        break;
                    }
                    case NPC_CHAT_ACTIVITIES_DISASSEMBLY: {
                        talk_function::do_disassembly( *selected_npc );
                        break;
                    }
                    case NPC_CHAT_ACTIVITIES_FARMING: {
                        talk_function::do_farming( *selected_npc );
                        break;
                    }
                    case NPC_CHAT_ACTIVITIES_FISHING: {
                        talk_function::do_fishing( *selected_npc );
                        break;
                    }
                    case NPC_CHAT_ACTIVITIES_READ_REPEATEDLY: {
                        talk_function::do_read_repeatedly( *selected_npc );
                        break;
                    }
                    case NPC_CHAT_ACTIVITIES_MINING: {
                        talk_function::do_mining( *selected_npc );
                        break;
                    }
                    case NPC_CHAT_ACTIVITIES_MOPPING: {
                        talk_function::do_mopping( *selected_npc );
                        break;
                    }
                    case NPC_CHAT_ACTIVITIES_VEHICLE_DECONSTRUCTION: {
                        talk_function::do_vehicle_deconstruct( *selected_npc );
                        break;
                    }
                    case NPC_CHAT_ACTIVITIES_VEHICLE_REPAIR: {
                        talk_function::do_vehicle_repair( *selected_npc );
                        break;
                    }
                    case NPC_CHAT_ACTIVITIES_UNASSIGN: {
                        talk_function::revert_activity( *selected_npc );
                        break;
                    }
                    default:
                        break;
                }
            }
            break;
        }
        default:
            return;
    }

    if( !yell_msg.empty() ) {
        message = string_format( _( "\"%s\"" ), yell_msg );
    }
    if( !message.empty() ) {
        add_msg( _( "You yell %s" ), message );
        u.shout( string_format( _( "%s yelling %s" ), u.disp_name(), message ), is_order );
    }
    if( !emote_msg.empty() ) {
        add_msg( emote_msg );
    }

    u.mod_moves( -u.get_speed() );
}

void npc::handle_sound( const sounds::sound_t spriority, const std::string &description,
                        int heard_volume, const tripoint_bub_ms &spos )
{
    const map &here = get_map();
    const tripoint_abs_ms s_abs_pos = here.get_abs( spos );
    const tripoint_abs_ms my_abs_pos = pos_abs();

    add_msg_debug( debugmode::DF_NPC,
                   "%s heard '%s', priority %d at volume %d from %d:%d, my pos %d:%d",
                   disp_name(), description, static_cast<int>( spriority ), heard_volume,
                   s_abs_pos.x(), s_abs_pos.y(), my_abs_pos.x(), my_abs_pos.y() );

    Character &player_character = get_player_character();
    bool player_ally = player_character.pos_bub() == spos && is_player_ally();
    Character *const sound_source = get_creature_tracker().creature_at<Character>( spos );
    bool npc_ally = sound_source && sound_source->is_npc() && is_ally( *sound_source );

    if( ( player_ally || npc_ally ) && spriority == sounds::sound_t::order ) {
        say( chat_snippets().snip_acknowledged.translated() );
    }

    if( sees( here, spos ) || is_hallucination() ) {
        return;
    }
    // ignore low priority sounds if the NPC "knows" it came from a friend.
    // TODO: NPC will need to respond to talking noise eventually
    // but only for bantering purposes, not for investigating.
    if( spriority < sounds::sound_t::alarm ) {
        if( player_ally ) {
            add_msg_debug( debugmode::DF_NPC, "Allied NPC ignored same faction %s", get_name() );
            return;
        }
        if( npc_ally ) {
            add_msg_debug( debugmode::DF_NPC, "NPC ignored same faction %s", get_name() );
            return;
        }
    }
    // discount if sound source is player, or seen by player,
    // and listener is friendly and sound source is combat or alert only.
    if( spriority < sounds::sound_t::alarm && player_character.sees( here, spos ) ) {
        if( is_player_ally() ) {
            add_msg_debug( debugmode::DF_NPC, "NPC %s ignored low priority noise that player can see",
                           get_name() );
            return;
            // discount if sound source is player, or seen by player,
            // listener is neutral and sound type is worth investigating.
        } else if( spriority < sounds::sound_t::destructive_activity &&
                   get_attitude_group( get_attitude() ) != attitude_group::hostile ) {
            return;
        }
    }
    // patrolling guards will investigate more readily than stationary NPCS
    int investigate_dist = 10;
    if( mission == NPC_MISSION_GUARD_ALLY || mission == NPC_MISSION_GUARD_PATROL ) {
        investigate_dist = 50;
    }
    if( rules.has_flag( ally_rule::ignore_noise ) ) {
        investigate_dist = 0;
    }
    if( ai_cache.total_danger < 1.0f ) {
        if( spriority == sounds::sound_t::movement && !in_vehicle ) {
            warn_about( "movement_noise", rng( 1, 10 ) * 1_minutes, description );
        } else if( spriority > sounds::sound_t::movement ) {
            if( ( spriority == sounds::sound_t::speech || spriority == sounds::sound_t::alert ||
                  spriority == sounds::sound_t::order ) && sound_source &&
                !has_faction_relationship( *sound_source, npc_factions::relationship::knows_your_voice ) ) {
                warn_about( "speech_noise", rng( 1, 10 ) * 1_minutes );
            } else if( spriority > sounds::sound_t::activity ) {
                warn_about( "combat_noise", rng( 1, 10 ) * 1_minutes );
            }
            bool should_check = rl_dist( pos_bub(), spos ) < investigate_dist;
            if( should_check ) {
                const zone_manager &mgr = zone_manager::get_manager();
                // NOLINTNEXTLINE(bugprone-branch-clone)
                if( mgr.has( zone_type_NPC_NO_INVESTIGATE, s_abs_pos, fac_id ) ) {
                    should_check = false;
                } else if( mgr.has( zone_type_NPC_INVESTIGATE_ONLY, my_abs_pos, fac_id ) &&
                           !mgr.has( zone_type_NPC_INVESTIGATE_ONLY, s_abs_pos, fac_id ) ) {
                    should_check = false;
                }
            }
            if( should_check ) {
                add_msg_debug( debugmode::DF_NPC, "%s added noise at pos %d:%d", get_name(),
                               s_abs_pos.x(), s_abs_pos.y() );
                dangerous_sound temp_sound;
                temp_sound.abs_pos = s_abs_pos;
                temp_sound.volume = heard_volume;
                temp_sound.type = spriority;
                if( !ai_cache.sound_alerts.empty() ) {
                    if( ai_cache.sound_alerts.back().abs_pos != s_abs_pos ) {
                        ai_cache.sound_alerts.push_back( temp_sound );
                    }
                } else {
                    ai_cache.sound_alerts.push_back( temp_sound );
                }
            }
        }
    }
}

void avatar::talk_to( std::unique_ptr<talker> talk_with, bool radio_contact,
                      bool is_computer, bool is_not_conversation, const std::string &debug_topic )
{
    const bool has_mind_control = has_trait( trait_DEBUG_MIND_CONTROL );
    const bool force_topic = !debug_topic.empty();
    if( !talk_with->will_talk_to_u( *this, has_mind_control || force_topic ) ) {
        return;
    }
    npc *who = talk_with->get_npc();
    // 整场对话的边界在这里：do_free_chat 每句都返回重进，守卫必须挂在 talk_to 这一层。
    // 放在对话对象构造前，覆盖后续所有 return 路径。
    talk_turn_stamp turn_guard( who );
    dialogue d( get_talker_for( *this ), std::move( talk_with ), {} );
    d.by_radio = radio_contact;
    dialogue_by_radio = radio_contact;
    d.actor( true )->check_missions();
    for( mission *&mission : d.actor( true )->assigned_missions() ) {
        if( mission->get_assigned_player_id() == getID() ) {
            d.missions_assigned.push_back( mission );
        }
    }
    if( !force_topic ) {
        for( const std::string &topic_id : d.actor( true )->get_topics( radio_contact ) ) {
            d.add_topic( topic_id );
        }
        for( const std::string &topic_id : d.actor( true )->get_topics( radio_contact ) ) {
            d.add_topic( topic_id );
        }
    } else {
        d.add_topic( debug_topic );
    }

    // ===== NPC 立绘（移植自 Breeze）：模组预设图 > 旧名字图 > AI 动态立绘 =====
    SDL_Texture *image = nullptr;
    std::string expression_label; // 当前表情名，供对话窗口显示
#if defined( TILES )
    if( who != nullptr && get_option<bool>( "显示特殊NPC的图片" ) ) {
        std::string character_name = who->get_name();
        const int npc_id = who->getID().get_value();

        if( !who->portrait_id.empty() ) {
            std::string portrait_key = who->portrait_id;
            image = get_character_picture( portrait_key );
        }
        if( image == nullptr ) {
            image = get_character_picture( character_name );
        }
        // ===== 多表情立绘：手动锁定 > 士气档位 > 状态规则 > manifest 默认槽 > 单图兜底 =====
        // 仅当选项开启且角色目录下有表情包时生效；否则走原有 AI 动态立绘路径。
        if( image == nullptr && get_option<bool>( "NPC多表情立绘" ) ) {
            const std::string portrait_key = who->portrait_id.empty()
                                             ? character_name : who->portrait_id;
            if( !get_character_expression_slots( portrait_key ).empty() ) {
                const expression_manifest manifest = load_expression_manifest( portrait_key );
                int slot = -1;
                // 1. 玩家锁定槽（模板/存档预设；按 C 临时切换不写这里）
                if( who->portrait_slot >= 0 ) {
                    slot = who->portrait_slot;
                }
                // 2. 士气档位：按 morale_word 档位匹配文件名末尾情绪词，同档随机
                if( slot < 0 ) {
                    slot = match_expression_morale( portrait_key, *who );
                }
                // 3. NPC 状态规则（数据驱动，读 manifest 的 when 条件）
                if( slot < 0 ) {
                    slot = match_expression_rule( manifest, *who );
                }
                // 4. manifest 默认槽；未指定则由加载层用 1 号/最小编号兜底
                if( slot < 0 ) {
                    slot = manifest.default_slot;
                }
                image = get_character_expression( portrait_key, slot );
                if( image != nullptr ) {
                    expression_label = get_character_expression_label( portrait_key, slot );
                }
            }
        }
        if( image == nullptr ) {
            std::string current_prompt = build_prompt( *who, true );
            bool need_update = false;
            std::string image_path;
            bool has_existing_image = false;

            if( npc_id > 0 ) {
                image_path = get_npc_dynamic_picture_path( npc_id );
                image = get_npc_dynamic_picture( npc_id );
                has_existing_image = ( image != nullptr );

                if( has_existing_image && who->BUILT_ai_prompt_for_image != current_prompt ) {
                    need_update = true;
                }
            }

            if( get_option<bool>( "AI生成NPC立绘" ) && ( image == nullptr || need_update ) ) {
                network::RequestId req_id = 0;
                std::string waiting_msg;

                if( has_existing_image && need_update ) {
                    waiting_msg = string_format( _( "正在生成 %s 的新立绘..." ), character_name );
                    std::string edit_prompt =
                        "修改这个完全相同的角色，为其更换新的服装和装备。请保持其面部、体型不变：" + current_prompt;
                    req_id = network::start_pollinations_image_edit_request( edit_prompt, image_path );
                } else {
                    waiting_msg = string_format( _( "正在为 %s 生成首次立绘..." ), character_name );
                    req_id = network::start_pollinations_image_request( current_prompt );
                }

                catacurses::window w_wait_border = catacurses::newwin( 5, waiting_msg.length() + 6,
                                                  point( TERMX / 2 - ( waiting_msg.length() + 6 ) / 2, TERMY / 2 - 2 ) );
                catacurses::window w_wait = catacurses::newwin( 3, waiting_msg.length() + 4,
                                             point( TERMX / 2 - ( waiting_msg.length() + 4 ) / 2 + 1, TERMY / 2 - 1 ) );
                draw_border( w_wait_border );
                center_print( w_wait_border, 1, c_light_gray, waiting_msg );
                wnoutrefresh( w_wait_border );
                wnoutrefresh( w_wait );
                wrefresh( w_wait_border );
                wrefresh( w_wait );

                while( true ) {
                    network::process();
                    if( network::get_status( req_id ) == network::RequestStatus::Completed ) {
                        network::RequestResult result = network::get_result( req_id );
                        const size_t last_slash = image_path.find_last_of( "/\\" );
                        if( last_slash != std::string::npos ) {
                            assure_dir_exist( image_path.substr( 0, last_slash ) );
                        }
                        if( network::parse_pollinations_image_response( result.response_body, image_path ) ) {
                            who->BUILT_ai_prompt_for_image = current_prompt;
                            image = get_npc_dynamic_picture( npc_id );
                        } else {
                            add_msg( m_bad, string_format( "AI图片解析失败！HTTP状态码：%d",
                                                           result.http_code ) );
                        }
                        network::release_request( req_id );
                        break;
                    } else if( network::get_status( req_id ) == network::RequestStatus::Failed ) {
                        network::RequestResult result = network::get_result( req_id );
                        add_msg( m_bad, string_format( "AI图片请求失败！HTTP状态码：%d", result.http_code ) );
                        network::release_request( req_id );
                        break;
                    }
                    inp_mngr.pump_events();
                    std::this_thread::sleep_for( std::chrono::milliseconds( 300 ) );
                }

                werase( w_wait_border );
                wnoutrefresh( w_wait_border );
                wrefresh( w_wait_border );
            }
        }
    }
#endif

    dialogue_window d_win;
    d_win.is_computer = is_computer;
    d_win.is_not_conversation = is_not_conversation;
#if defined( TILES )
    d_win.set_image( image );
    // 开场角标：玩家锁定槽标 [手动]，否则按士气档位标 [士气]
    {
        const bool manual = who != nullptr && who->portrait_slot >= 0;
        d_win.set_expression_label(
            format_expression_badge( expression_label, manual ? "手动" : "士气" ) );
    }
    // 士气下沉至侧栏（与「关系:」同风格）：解除 !expression_label.empty() 绑定，
    // 无表情包的 NPC 也统一展示士气；who 为空则由 helper 清空。
    update_dialogue_expression_mood( d_win, who );
#endif
    // Main dialogue loop
    do {
        d.actor( true )->update_missions( d.missions_assigned );
        const talk_topic next = d.opt( d_win, d.topic_stack.back() );
        if( next.id == "TALK_NONE" ) {
            int cat = topic_category( d.topic_stack.back() );
            do {
                d.topic_stack.pop_back();
            } while( cat != -1 && topic_category( d.topic_stack.back() ) == cat );
        }
        if( next.id == "TALK_DONE" || d.topic_stack.empty() ) {
            npc *npc_actor = d.actor( true )->get_npc();
            if( npc_actor ) {
                if( npc_actor->myclass->bye_message_override.empty() ) {
                    d.actor( true )->say( npc_actor->chat_snippets().snip_bye.translated() );
                } else {
                    d.actor( true )->say( npc_actor->myclass->bye_message_override.translated() );
                }
            }
            d.done = true;
        } else if( next.id != "TALK_NONE" ) {
            d.add_topic( next );
        }
    } while( !d.done );

    // 对话结束：玩家已经离开对话界面，此时压缩的等待不会挡住连续发言。
    // 未攒满设定轮数时 ai_compress_if_needed 内部直接返回，不会发请求。
    if( npc *ai_npc = d.actor( true )->get_npc() ) {
        ai_compress_if_needed( *ai_npc, false );
        // 摘要写盘统一放在这里：压缩过就用新内容，没压缩则与内存一致。
        // 只有内存摘要非空才写：避免给从未压缩过的 NPC 凭空生成空壳摘要文件；
        // 玩家删空文件后若本轮经 ai_summary_load 读到空，也不会被写回空壳。
        if( !ai_npc->ai_chat_slots.empty() ) {
            ai_summary_save( *ai_npc, ai_summary_block_of( *ai_npc ) );
        }
    }

#if defined( TILES )
    if( image != nullptr ) {
        SDL_DestroyTexture( image );
    }
#endif

    if( activity.id() == ACT_AIM && !has_weapon() ) {
        cancel_activity();
        // don't query certain activities that are started from dialogue
    } else if( activity.id() == ACT_TRAIN || activity.id() == ACT_WAIT_NPC ||
               activity.id() == ACT_SOCIALIZE || activity.index == d.actor( true )->getID().get_value() ) {
        return;
    }

    if( uistate.distraction_conversation &&
        !d.actor( true )->has_effect( effect_under_operation, bodypart_str_id::NULL_ID() ) ) {
        g->cancel_activity_or_ignore_query( distraction_type::talked_to,
                                            string_format( _( "%s talked to you." ),
                                                    d.actor( true )->disp_name() ) );
    }
}

std::string dialogue::dynamic_line( const talk_topic &the_topic )
{
    if( !the_topic.item_type.is_null() ) {
        cur_item = the_topic.item_type;
    }

    // For compatibility
    const std::string &topic = the_topic.id;
    const auto iter = json_talk_topics.find( topic );
    if( iter != json_talk_topics.end() ) {
        std::string line = iter->second.get_dynamic_line( *this );
        if( !line.empty() ) {
            return line;
        }
    }

    if( topic == "TALK_NPC_NOFACE" ) {
        return string_format( _( "&%s stays silent." ), actor( true )->disp_name() );
    }

    if( topic == "TALK_NOFACE" ) {
        return _( "&You can't talk without your face." );
    } else if( topic == "TALK_DEAF" ) {
        return _( "&You are deaf and can't talk." );

    } else if( topic == "TALK_DEAF_ANGRY" ) {
        return string_format(
                   _( "&You are deaf and can't talk.  When you don't respond, %s becomes angry!" ),
                   actor( true )->disp_name() );
    } else if( topic == "TALK_MUTE" ) {
        return _( "&You are mute and can't talk." );

    } else if( topic == "TALK_MUTE_ANGRY" ) {
        return string_format(
                   _( "&You are mute and can't talk.  When you don't respond, %s becomes angry!" ),
                   actor( true )->disp_name() );
    } else if( topic == "TALK_CHURL" ) {
        return string_format(
                   _( "&Thou art but a lowley churl and ye know not this newe tongue.  %s seems unable to understand what you're saying." ),
                   actor( true )->disp_name() );

    } else if( topic == "TALK_CHURL_ANGRY" ) {
        return string_format(
                   _( "&Thou art but a lowley churl and ye know not this newe tongue.  Unable to understand your dialect, %s becomes angry!" ),
                   actor( true )->disp_name() );
    } else if( topic == "TALK_CHURL_TRADE" ) {
        return string_format(
                   _( "&Thou art but a lowley churl wyth litel understonding of this newe langage, yet %s can understand you and seems willing to trade!" ),
                   actor( true )->disp_name() );
    }
    avatar &player_character = get_avatar();
    if( topic == "TALK_SEDATED" ) {
        return string_format( _( "%1$s is sedated and can't be moved or woken up until the "
                                 "medication or sedation wears off.\nYou estimate it will wear "
                                 "off in %2$s." ),
                              actor( true )->disp_name(),
                              to_string_approx( player_character.estimate_effect_dur( skill_firstaid,
                                                effect_narcosis, 90_minutes, 60_minutes, 6,
                                                *actor( true )->get_npc() ) ) );
    }

    // Those topics are handled by the mission system, see there.
    static const std::unordered_set<std::string> mission_topics = { {
            "TALK_MISSION_DESCRIBE", "TALK_MISSION_DESCRIBE_URGENT",
            "TALK_MISSION_OFFER", "TALK_MISSION_ACCEPTED",
            "TALK_MISSION_REJECTED", "TALK_MISSION_ADVICE", "TALK_MISSION_INQUIRE",
            "TALK_MISSION_SUCCESS", "TALK_MISSION_SUCCESS_LIE", "TALK_MISSION_FAILURE"
        }
    };
    if( mission_topics.count( topic ) > 0 ) {
        mission *miss = actor( true )->selected_mission();
        if( miss == nullptr ) {
            return "mission_selected == nullptr; BUG!  (npctalk.cpp:dynamic_line)";
        }
        const mission_type &type = miss->get_type();
        // TODO: make it a member of the mission class, maybe at mission instance specific data
        const std::string &ret = miss->dialogue_for_topic( topic );
        if( ret.empty() ) {
            debugmsg( "Bug in npctalk.cpp:dynamic_line.  Wrong mission_id(%s) or topic(%s)",
                      type.id.c_str(), topic.c_str() );
            return "";
        }

        if( topic == "TALK_MISSION_SUCCESS" && miss->has_follow_up() ) {
            switch( rng( 1, 3 ) ) {
                case 1:
                    return ret + _( "  And I have more I'd like you to do." );
                case 2:
                    return ret + _( "  I could use a hand with something else if you are interested." );
                case 3:
                    return ret + _( "  If you are interested, I have another job for you." );
            }
        }

        return ret;
    }

    if( topic == "TALK_NONE" || topic == "TALK_DONE" ) {
        npc *guy = actor( true )->get_npc();
        if( guy->myclass->bye_message_override.empty() ) {
            return guy->chat_snippets().snip_bye.translated();
        } else {
            return guy->myclass->bye_message_override.translated();
        }
    } else if( topic == "TALK_TRAIN" ) {
        if( !player_character.backlog.empty() && player_character.backlog.front().id() == ACT_TRAIN ) {
            return _( "Shall we resume?" );
        } else if( !actor( false )->can_see() ) {
            return _( "Sorry, I'm not sure how to teach the blind." );
        } else if( actor( true )->skills_offered_to( *actor( false ) ).empty() &&
                   actor( true )->styles_offered_to( *actor( false ) ).empty() &&
                   actor( true )->spells_offered_to( *actor( false ) ).empty() &&
                   actor( true )->proficiencies_offered_to( *actor( false ) ).empty() ) {
            return _( "Sorry, but it doesn't seem I have anything to teach you." );
        } else {
            return _( "Here's what I can teach you…" );
        }
    } else if( topic == "TALK_TRAIN_NPC" ) {
        if( actor( false )->skills_offered_to( *actor( true ) ).empty() &&
            actor( false )->styles_offered_to( *actor( true ) ).empty() &&
            actor( false )->spells_offered_to( *actor( true ) ).empty() &&
            actor( false )->proficiencies_offered_to( *actor( true ) ).empty() ) {
            return _( "Sorry, there's nothing I can learn from you." );
        } else {
            return _( "Sure, I'm all ears." );
        }
    } else if( topic == "TALK_TRAIN_SEMINAR" ) {
        return _( "What do you want me to teach?" );
    } else if( topic == "TALK_HOW_MUCH_FURTHER" ) {
        return actor( true )->distance_to_goal();
    } else if( topic == "TALK_DESCRIBE_MISSION" ) {
        return actor( true )->get_job_description();
    } else if( topic == "TALK_SHOUT" ) {
        actor( false )->shout();
        if( actor( false )->is_deaf() ) {
            return _( "&You yell, but can't hear yourself." );
        } else {
            if( actor( false )->is_mute() ) {
                return _( "&You yell, but can't form words." );
            } else {
                return _( "&You yell." );
            }
        }
    } else if( topic == "TALK_SIZE_UP" ) {
        return actor( true )->evaluation_by( *actor( false ) );
    } else if( topic == "TALK_ASSESS_PERSON" ) {
        return actor( true )->view_personality_traits();
    } else if( topic == "TALK_LOOK_AT" ) {
        if( actor( false )->can_see() ) {
            return "&" + actor( true )->short_description();
        } else {
            return string_format( _( "&You're blind and can't look at %s." ), actor( true )->disp_name() );
        }
    } else if( topic == "TALK_OPINION" ) {
        return "&" + actor( true )->opinion_text();
    } else if( topic == "TALK_MIND_CONTROL" ) {
        if( actor( true )->enslave_mind() ) {
            return _( "YES, MASTER!" );
        }
    }

    debugmsg( "I don't know what to say for %s. (BUG (npctalk.cpp:dynamic_line))", topic );
    return "";
}

void dialogue::apply_speaker_effects( const talk_topic &the_topic )
{
    const std::string &topic = the_topic.id;
    const auto iter = json_talk_topics.find( topic );
    if( iter == json_talk_topics.end() ) {
        return;
    }
    for( json_dynamic_line_effect &npc_effect : iter->second.get_speaker_effects() ) {
        if( npc_effect.test_condition( *this ) ) {
            npc_effect.apply( *this );
        }
    }
}

talk_response &dialogue::add_response( const std::string &text, const std::string &r,
                                       const bool first )
{
    talk_response result = talk_response();
    result.truetext = no_translation( text );
    result.truefalse_condition = []( const_dialogue const & ) {
        return true;
    };
    result.success.next_topic = talk_topic( r );
    if( first ) {
        add_gen_response( result, true );
        return responses.front();
    } else {
        add_gen_response( result, false );
        return responses.back();
    }
}

talk_response &dialogue::add_response_done( const std::string &text )
{
    return add_response( text, "TALK_DONE" );
}

talk_response &dialogue::add_response_none( const std::string &text )
{
    return add_response( text, "TALK_NONE" );
}

talk_response &dialogue::add_response( const std::string &text, const std::string &r,
                                       const talkfunction_ptr &effect_success, const bool first )
{
    talk_response &result = add_response( text, r, first );
    result.success.set_effect( effect_success );
    return result;
}

talk_response &dialogue::add_response( const std::string &text, const std::string &r,
                                       const std::function<void( npc & )> &effect_success,
                                       dialogue_consequence consequence, const bool first )
{
    talk_response &result = add_response( text, r, first );
    result.success.set_effect_consequence( effect_success, consequence );
    return result;
}

talk_response &dialogue::add_response( const std::string &text, const std::string &r,
                                       mission *miss, const bool first )
{
    if( miss == nullptr ) {
        debugmsg( "tried to select null mission" );
    }
    talk_response &result = add_response( text, r, first );
    result.mission_selected = miss;
    return result;
}

talk_response &dialogue::add_response( const std::string &text, const std::string &r,
                                       const skill_id &skill, const bool first )
{
    talk_response &result = add_response( text, r, first );
    result.skill = skill;
    return result;
}

talk_response &dialogue::add_response( const std::string &text, const std::string &r,
                                       const proficiency_id &proficiency, const bool first )
{
    talk_response &result = add_response( text, r, first );
    result.proficiency = proficiency;
    return result;
}

talk_response &dialogue::add_response( const std::string &text, const std::string &r,
                                       const spell_id &sp, const bool first )
{
    talk_response &result = add_response( text, r, first );
    result.dialogue_spell = sp;
    return result;
}

talk_response &dialogue::add_response( const std::string &text, const std::string &r,
                                       const martialart &style, const bool first )
{
    talk_response &result = add_response( text, r, first );
    result.style = style.id;
    return result;
}

talk_response &dialogue::add_response( const std::string &text, const std::string &r,
                                       const itype_id &item_type, const bool first )
{
    if( item_type.is_null() ) {
        debugmsg( "explicitly specified null item" );
    }

    talk_response &result = add_response( text, r, first );
    result.success.next_topic.item_type = item_type;
    return result;
}

void dialogue::gen_responses( const talk_topic &the_topic )
{
    responses.clear();
    response_condition_exists.clear();
    response_condition_eval.clear();

    const auto iter = json_talk_topics.find( the_topic.id );
    if( iter != json_talk_topics.end() ) {
        json_talk_topic &jtt = iter->second;
        if( jtt.gen_responses( *this ) ) {
            return;
        }
    }

    Character &player_character = get_player_character();
    if( the_topic.id == "TALK_MISSION_LIST" ) {
        if( actor( true )->available_missions().size() == 1 ) {
            add_response( _( "Tell me about it." ), "TALK_MISSION_OFFER",
                          actor( true )->available_missions().front(), true );
        } else {
            for( mission *&mission : actor( true )->available_missions() ) {
                add_response( mission->get_type().tname(), "TALK_MISSION_OFFER", mission, true );
            }
        }
    } else if( the_topic.id == "TALK_MISSION_LIST_ASSIGNED" ) {
        if( missions_assigned.size() == 1 ) {
            add_response( _( "I have news." ), "TALK_MISSION_INQUIRE", missions_assigned.front() );
        } else {
            for( mission *&miss_it : missions_assigned ) {
                add_response( miss_it->get_type().tname(), "TALK_MISSION_INQUIRE", miss_it );
            }
        }
    } else if( the_topic.id == "TALK_TRAIN_NPC" ) {
        const std::vector<matype_id> &styles = actor( false )->styles_offered_to( *actor( true ) );
        const std::vector<skill_id> &skills = actor( false )->skills_offered_to( *actor( true ) );
        const std::vector<spell_id> &spells = actor( false )->spells_offered_to( *actor( true ) );
        const std::vector<proficiency_id> &profs =
            actor( false )->proficiencies_offered_to( *actor( true ) );
        if( skills.empty() && styles.empty() && spells.empty() && profs.empty() ) {
            add_response_none( _( "Oh, okay." ) );
            return;
        }
        if( !actor( false )->can_see() ) {
            add_response_none( _( "You're not sure how to teach them while blind." ) );
            return;
        }
        for( const spell_id &sp : spells ) {
            const std::string &text =
                string_format( "%s: %s", _( "Spell" ), actor( false )->spell_training_text( *actor( true ), sp ) );
            if( !text.empty() ) {
                add_response( text, "TALK_TRAIN_NPC_START", sp );
            }
        }
        for( const matype_id &ma : styles ) {
            const std::string &text =
                string_format( "%s: %s", _( "Style" ), actor( false )->style_training_text( *actor( true ), ma ) );
            if( !text.empty() ) {
                add_response( text, "TALK_TRAIN_NPC_START", ma.obj() );
            }
        }
        for( const skill_id &sk : skills ) {
            const std::string &text =
                string_format( "%s: %s", _( "Skill" ), actor( false )->skill_training_text( *actor( true ), sk ) );
            if( !text.empty() && !sk->obsolete() ) {
                add_response( text, "TALK_TRAIN_NPC_START", sk );
            }
        }
        for( const proficiency_id &pr : profs ) {
            const std::string &text =
                string_format( "%s: %s", _( "Proficiency" ),
                               actor( false )->proficiency_training_text( *actor( true ), pr ) );
            if( !text.empty() ) {
                add_response( text, "TALK_TRAIN_NPC_START", pr );
            }
        }
        add_response_none( _( "Eh, never mind." ) );
    } else if( the_topic.id == "TALK_TRAIN_SEMINAR" ) {
        const std::vector<skill_id> &sklist = actor( true )->skills_teacheable();
        const std::vector<proficiency_id> &prlist = actor( true )->proficiencies_teacheable();
        const std::vector<matype_id> &malist = actor( true )->styles_teacheable();
        const std::vector<spell_id> &splist = actor( true )->spells_teacheable();
        if( sklist.empty() && prlist.empty() && malist.empty() && splist.empty() ) {
            add_response_none( _( "Oh, okay." ) );
            return;
        }
        for( const skill_id &sk : sklist ) {
            if( sk->obsolete() ) {
                continue;
            }
            const std::string &text =
                string_format( "%s: %s", _( "Skill" ), actor( true )->skill_seminar_text( sk ) );
            add_response( text, "TALK_TRAIN_SEMINAR_START", sk );
        }
        for( const proficiency_id &pr : prlist ) {
            const std::string &text =
                string_format( "%s: %s", _( "Proficiency" ), actor( true )->proficiency_seminar_text( pr ) );
            add_response( text, "TALK_TRAIN_SEMINAR_START", pr );
        }
        for( const matype_id &ma : malist ) {
            const std::string &text =
                string_format( "%s: %s", _( "Style" ), actor( true )->style_seminar_text( ma ) );
            add_response( text, "TALK_TRAIN_SEMINAR_START", ma.obj() );
        }
        for( const spell_id &sp : splist ) {
            const std::string &text =
                string_format( "%s: %s", _( "Spell" ), actor( true )->spell_seminar_text( sp ) );
            add_response( text, "TALK_TRAIN_SEMINAR_START", sp );
        }
        add_response_none( _( "Eh, never mind." ) );
    } else if( the_topic.id == "TALK_TRAIN" ) {
        if( !player_character.backlog.empty() && player_character.backlog.front().id() == ACT_TRAIN &&
            player_character.backlog.front().index == actor( true )->getID().get_value() ) {
            player_activity &backlog = player_character.backlog.front();
            const skill_id skillt( backlog.name );
            // TODO: This is potentially dangerous. A skill and a martial art
            // could have the same ident!
            if( !skillt.is_valid() ) {
                const matype_id styleid = matype_id( backlog.name );
                if( !styleid.is_valid() ) {
                    const proficiency_id profid = proficiency_id( backlog.name );
                    if( !profid.is_valid() ) {
                        const spell_id &sp_id = spell_id( backlog.name );
                        if( actor( true )->knows_spell( sp_id ) ) {
                            add_response( string_format( _( "Yes, let's resume training %s" ),
                                                         sp_id->name ), "TALK_TRAIN_START", sp_id );
                        }
                    } else {
                        add_response( string_format( _( "Yes, let's resume training %s" ),
                                                     profid->name() ), "TALK_TRAIN_START", profid );
                    }
                } else {
                    const martialart &style = styleid.obj();
                    add_response( string_format( _( "Yes, let's resume training %s" ),
                                                 style.name ), "TALK_TRAIN_START", style );
                }
            } else {
                add_response( string_format( _( "Yes, let's resume training %s" ), skillt->name() ),
                              "TALK_TRAIN_START", skillt );
            }
        }

        if( !actor( false )->can_see() ) {
            add_response_none( _( "Oh, okay." ) );
            return;
        }
        const std::vector<matype_id> &styles = actor( true )->styles_offered_to( *actor( false ) );
        const std::vector<skill_id> &trainable = actor( true )->skills_offered_to( *actor( false ) );
        const std::vector<spell_id> &teachable = actor( true )->spells_offered_to( *actor( false ) );
        const std::vector<proficiency_id> &proficiencies = actor( true )->proficiencies_offered_to( *actor(
                    false ) );
        if( trainable.empty() && styles.empty() && teachable.empty() && proficiencies.empty() ) {
            add_response_none( _( "Oh, okay." ) );
            return;
        }
        for( const spell_id &sp : teachable ) {
            const std::string &text =
                string_format( "%s: %s", _( "Spell" ), actor( true )->spell_training_text( *actor( false ), sp ) );
            if( !text.empty() ) {
                add_response( text, "TALK_TRAIN_START", sp );
            }
        }
        for( const matype_id &style_id : styles ) {
            const std::string &text =
                string_format( "%s: %s", _( "Style" ),
                               actor( true )->style_training_text( *actor( false ), style_id ) );
            if( !text.empty() ) {
                add_response( text, "TALK_TRAIN_START", style_id.obj() );
            }
        }
        for( const skill_id &trained : trainable ) {
            const std::string &text =
                string_format( "%s: %s", _( "Skill" ),
                               actor( true )->skill_training_text( *actor( false ), trained ) );
            if( !text.empty() && !trained->obsolete() ) {
                add_response( text, "TALK_TRAIN_START", trained );
            }
        }
        for( const proficiency_id &trained : proficiencies ) {
            const std::string &text =
                string_format( "%s: %s", _( "Proficiency" ),
                               actor( true )->proficiency_training_text( *actor( false ), trained ) );
            if( !text.empty() ) {
                add_response( text, "TALK_TRAIN_START", trained );
            }
        }
        add_response_none( _( "Eh, never mind." ) );
    } else if( the_topic.id == "TALK_HOW_MUCH_FURTHER" ) {
        add_response_none( _( "Okay, thanks." ) );
        add_response_done( _( "Let's keep moving." ) );
    }

    if( actor( false )->has_trait( trait_DEBUG_MIND_CONTROL ) && !actor( true )->is_player_ally() ) {
        add_response( _( "OBEY ME!" ), "TALK_MIND_CONTROL" );
        add_response_done( _( "Bye." ) );
    }

    if( player_character.has_trait( trait_PROF_CHURL ) && ( actor( true )->get_npc_trust() >= 0 ) &&
        ( actor( true )->get_npc_anger() <= 0 ) && ( actor( true )->int_cur() >= 9 ) &&
        !( the_topic.id == "TALK_CHURL_FRIENDLY" ) ) {
        add_response( _( "Ho there, otherwyrldly devyl!  Have yow ware for to chaffare?" ),
                      "TALK_CHURL_FRIENDLY" );
        add_response_done( _( "Farewell!" ) );
    }

    if( responses.empty() ) {
        add_response_done( _( "Bye." ) );
    }
}

static int parse_mod( const_dialogue const &d, const std::string &attribute, const int factor )
{
    return d.const_actor( true )->parse_mod( attribute, factor ) +
           d.const_actor( false )->parse_mod( attribute, factor );
}

static int total_price( const_talker const &seller, const itype_id &item_type )
{
    int price = 0;
    item tmp( item_type );

    if( tmp.count_by_charges() ) {
        tmp.charges =  seller.charges_of( item_type );
        price = tmp.price( true );
    } else {
        std::vector<const item *> items = seller.const_items_with( [&item_type]( const item & e ) {
            return item_type == e.type->get_id();
        } );
        for( const item *it : items ) {
            price += it->price( true );
        }
    }
    return price;
}

int talk_trial::calc_chance( const_dialogue const &d ) const
{
    if( d.const_actor( false )->has_trait( trait_DEBUG_MIND_CONTROL ) ) {
        return 100;
    }
    int chance = difficulty;
    switch( type ) {
        case NUM_TALK_TRIALS:
            dbg( D_ERROR ) << "called calc_chance with invalid talk_trial value: " << type;
            break;
        case TALK_TRIAL_NONE:
            chance = 100;
            break;
        case TALK_TRIAL_SKILL_CHECK:
            chance = d.const_actor( false )->get_skill_level( skill_id( skill_required ) ) >= difficulty ? 100 :
                     0;
            break;
        case TALK_TRIAL_CONDITION:
            if( condition ) {
                chance = condition( d ) ? 100 : 0;
            } else {
                chance = 0;
            }
            break;
        case TALK_TRIAL_LIE:
            chance += d.const_actor( false )->trial_chance_mod( "lie" ) + d.const_actor(
                          true )->trial_chance_mod( "lie" );
            break;
        case TALK_TRIAL_PERSUADE:
            chance += d.const_actor( false )->trial_chance_mod( "persuade" ) +
                      d.const_actor( true )->trial_chance_mod( "persuade" );
            break;
        case TALK_TRIAL_INTIMIDATE:
            chance += d.const_actor( false )->trial_chance_mod( "intimidate" ) +
                      d.const_actor( true )->trial_chance_mod( "intimidate" );
            break;
    }
    for( const auto &this_mod : modifiers ) {
        chance += parse_mod( d, this_mod.first, this_mod.second );
    }

    return std::max( 0, std::min( 100, chance ) );
}

bool talk_trial::roll( dialogue &d ) const
{
    if( type == TALK_TRIAL_NONE || d.actor( false )->has_trait( trait_DEBUG_MIND_CONTROL ) ) {
        return true;
    }
    const int chance = calc_chance( d );
    const bool success = rng( 0, 99 ) < chance;
    const bool speech_trial = type == TALK_TRIAL_PERSUADE || type == TALK_TRIAL_INTIMIDATE ||
                              type == TALK_TRIAL_LIE;
    if( speech_trial && d.actor( false )->get_character() ) {
        Character &u = *d.actor( false )->get_character();
        if( success ) {
            u.practice( skill_speech, ( 100 - chance ) / 10 );
        } else {
            u.practice( skill_speech, ( 100 - chance ) / 7 );
        }
    }
    return success;
}

int topic_category( const talk_topic &the_topic )
{
    const std::string &topic = the_topic.id;
    // TODO: ideally, this would be a property of the topic itself.
    // How this works: each category has a set of topics that belong to it, each set is checked
    // for the given topic and if a set contains, the category number is returned.
    static const std::unordered_set<std::string> topic_1 = { {
            "TALK_MISSION_START", "TALK_MISSION_DESCRIBE", "TALK_MISSION_OFFER",
            "TALK_MISSION_ACCEPTED", "TALK_MISSION_REJECTED", "TALK_MISSION_ADVICE",
            "TALK_MISSION_INQUIRE", "TALK_MISSION_SUCCESS", "TALK_MISSION_SUCCESS_LIE",
            "TALK_MISSION_FAILURE", "TALK_MISSION_REWARD", "TALK_MISSION_END",
            "TALK_MISSION_DESCRIBE_URGENT"
        }
    };
    if( topic_1.count( topic ) > 0 ) {
        return 1;
    }
    static const std::unordered_set<std::string> topic_2 = { {
            "TALK_SHARE_EQUIPMENT", "TALK_GIVE_EQUIPMENT", "TALK_DENY_EQUIPMENT"
        }
    };
    if( topic_2.count( topic ) > 0 ) {
        return 2;
    }
    static const std::unordered_set<std::string> topic_3 = { {
            "TALK_SUGGEST_FOLLOW", "TALK_AGREE_FOLLOW", "TALK_DENY_FOLLOW",
        }
    };
    if( topic_3.count( topic ) > 0 ) {
        return 3;
    }
    static const std::unordered_set<std::string> topic_4 = { {
            "TALK_COMBAT_ENGAGEMENT",
        }
    };
    if( topic_4.count( topic ) > 0 ) {
        return 4;
    }
    static const std::unordered_set<std::string> topic_5 = { {
            "TALK_COMBAT_COMMANDS",
        }
    };
    if( topic_5.count( topic ) > 0 ) {
        return 5;
    }
    static const std::unordered_set<std::string> topic_6 = { {
            "TALK_TRAIN", "TALK_TRAIN_START", "TALK_TRAIN_FORCE",
            "TALK_TRAIN_NPC_START", "TALK_TRAIN_NPC_FORCE"
        }
    };
    if( topic_6.count( topic ) > 0 ) {
        return 6;
    }
    static const std::unordered_set<std::string> topic_7 = { {
            "TALK_MISC_RULES",
        }
    };
    if( topic_7.count( topic ) > 0 ) {
        return 7;
    }
    static const std::unordered_set<std::string> topic_8 = { {
            "TALK_AIM_RULES",
        }
    };
    if( topic_8.count( topic ) > 0 ) {
        return 8;
    }
    static const std::unordered_set<std::string> topic_9 = { {
            "TALK_FRIEND", "TALK_GIVE_ITEM", "TALK_USE_ITEM",
        }
    };
    if( topic_9.count( topic ) > 0 ) {
        return 9;
    }
    static const std::unordered_set<std::string> topic_99 = { {
            "TALK_SIZE_UP", "TALK_ASSESS_PERSON", "TALK_LOOK_AT", "TALK_OPINION", "TALK_SHOUT"
        }
    };
    if( topic_99.count( topic ) > 0 ) {
        return 99;
    }
    return -1; // Not grouped with other topics
}

static std::string faction_or_fallback( const_talker const &guy )
{
    faction *fac = guy.get_faction();
    if( !fac ) {
        return guy.get_name();
    }
    // Note: Check for translation, don't just return raw name.
    return _( fac->name );
}

void parse_tags( std::string &phrase, const Character &u, const Creature &me,
                 const itype_id &item_type )
{
    const_dialogue d( get_const_talker_for( u ), get_const_talker_for( me ) );
    parse_tags( phrase, u, me, d, item_type );
}

void parse_tags( std::string &phrase, const Character &u, const Creature &me,
                 const_dialogue const &d,
                 const itype_id &item_type )
{
    parse_tags( phrase, *get_const_talker_for( u ), *get_const_talker_for( me ), d, item_type );
}

void parse_tags( std::string &phrase, const_talker const &u, const_talker const &me,
                 const_dialogue const &d,
                 const itype_id &item_type )
{
    phrase = SNIPPET.expand( phrase );

    const Character *u_chr = u.get_const_character();
    const Character *me_chr = me.get_const_character();
    size_t fa;
    size_t fb;
    size_t fa_;
    std::string tag;
    do {
        fa = phrase.find( '<' );
        fb = phrase.find( '>' );
        // Skip the <color_XXX> and </color> tag
        while( fa != std::string::npos && ( phrase.compare( fa + 1, 6, "color_" ) == 0 ||
                                            phrase.compare( fa + 1, 7, "/color>" ) == 0 ) ) {
            if( phrase.compare( fa + 1, 6, "color_" ) == 0 ) {
                fa = phrase.find( '<', fa + 7 );
            } else { // phrase.compare(fa + 1, 7, "/color>") == 0
                fa = phrase.find( '<', fa + 8 );
            }
            fb = phrase.find( '>', fa );
        }
        if( fa != std::string::npos ) {
            size_t nest = 0;
            fa_ = phrase.find( '<', fa + 1 );
            while( fa_ < fb && fa_ != std::string::npos ) {
                nest++;
                fa_ = phrase.find( '<', fa_ + 1 );
            }
            while( nest > 0 && fb != std::string::npos ) {
                nest--;
                fb = phrase.find( '>', fb + 1 );
            }
        }
        int l = fb - fa + 1;
        if( fa != std::string::npos && fb != std::string::npos ) {
            tag = phrase.substr( fa, fb - fa + 1 );
        } else {
            return;
        }

        const item_location u_weapon = u_chr ? u_chr->get_wielded_item() : item_location();
        const item_location me_weapon = me_chr ? me_chr->get_wielded_item() : item_location();
        // Special, dynamic tags go here
        if( tag == "<yrwp>" ) {
            phrase.replace( fa, l, remove_color_tags( u_weapon->tname() ) );
        } else if( tag == "<mywp>" ) {
            if( me_chr && !me_chr->is_armed() ) {
                phrase.replace( fa, l, _( "fists" ) );
            } else {
                phrase.replace( fa, l, remove_color_tags( me_weapon->tname() ) );
            }
        } else if( tag == "<u_name>" ) {
            phrase.replace( fa, l, u.get_name() );
        } else if( tag == "<npc_name>" ) {
            phrase.replace( fa, l, me.get_name() );
        } else if( tag == "<u_faction>" ) {
            phrase.replace( fa, l, faction_or_fallback( u ) );
        } else if( tag == "<npc_faction>" ) {
            phrase.replace( fa, l, faction_or_fallback( me ) );
        } else if( tag == "<ammo>" ) {
            if( !me_weapon || !me_weapon->is_gun() ) {
                phrase.replace( fa, l, _( "BADAMMO" ) );
            } else {
                phrase.replace( fa, l, me_weapon->ammo_current()->nname( 1 ) );
            }
        } else if( tag == "<current_activity>" ) {
            std::string activity_name;
            const npc *guy = dynamic_cast<const npc *>( me_chr );
            if( guy && guy->current_activity_id ) {
                activity_name = guy->get_current_activity();
            } else {
                activity_name = _( "doing this and that" );
            }
            phrase.replace( fa, l, activity_name );
        } else if( tag == "<punc>" ) {
            switch( rng( 0, 2 ) ) {
                case 0:
                    phrase.replace( fa, l, pgettext( "punctuation", "." ) );
                    break;
                case 1:
                    phrase.replace( fa, l, pgettext( "punctuation", "…" ) );
                    break;
                case 2:
                    phrase.replace( fa, l, pgettext( "punctuation", "!" ) );
                    break;
            }
        } else if( tag == "<mypronoun>" ) {
            std::string npcstr = me.is_male() ? pgettext( "npc", "He" ) : pgettext( "npc", "She" );
            phrase.replace( fa, l, npcstr );
        } else if( tag == "<mypossesivepronoun>" ) {
            std::string npcstr = me.is_male() ? pgettext( "npc", "his" ) : pgettext( "npc", "her" );
            phrase.replace( fa, l, npcstr );
        } else if( tag == "<topic_item>" ) {
            phrase.replace( fa, l, item::nname( item_type, 2 ) );
        } else if( tag == "<topic_item_price>" ) {
            item tmp( item_type );
            phrase.replace( fa, l, format_money( tmp.price( true ) ) );
        } else if( tag == "<topic_item_my_total_price>" ) {
            int price = total_price( me, item_type );
            phrase.replace( fa, l, format_money( price ) );
        } else if( tag == "<topic_item_your_total_price>" ) {
            int price = total_price( u, item_type );
            phrase.replace( fa, l, format_money( price ) );
        } else if( tag == "<interval>" ) {
            const npc *guy = dynamic_cast<const npc *>( me_chr );
            std::string restock_interval = guy ? guy->get_restock_interval() : _( "a few days" );
            phrase.replace( fa, l, restock_interval );
        } else if( tag.find( "<u_val:" ) == 0 ) {
            //adding a user variable to the string
            std::string var = tag.substr( tag.find( ':' ) + 1 );
            // remove the trailing >
            var.pop_back();
            // resolve nest
            parse_tags( var, u, me, d, item_type );
            phrase.replace( fa, l, u.get_value( var ).to_string() );
        } else if( tag.find( "<npc_val:" ) == 0 ) {
            //adding a npc variable to the string
            std::string var = tag.substr( tag.find( ':' ) + 1 );
            // remove the trailing >
            var.pop_back();
            // resolve nest
            parse_tags( var, u, me, d, item_type );
            phrase.replace( fa, l, me.get_value( var ).to_string() );
        } else if( tag.find( "<global_val:" ) == 0 ) {
            //adding a global variable to the string
            std::string var = tag.substr( tag.find( ':' ) + 1 );
            // remove the trailing >
            var.pop_back();
            // resolve nest
            parse_tags( var, u, me, d, item_type );
            global_variables &globvars = get_globals();
            phrase.replace( fa, l, globvars.get_global_value( var ).to_string() );
        } else if( tag.find( "<context_val:" ) == 0 ) {
            //adding a context variable to the string requires dialogue to exist
            std::string var = tag.substr( tag.find( ':' ) + 1 );
            // remove the trailing >
            var.pop_back();
            // resolve nest
            parse_tags( var, u, me, d, item_type );
            phrase.replace( fa, l, d.get_value( var ).to_string() );
        } else if( tag.find( "<item_name:" ) == 0 ) {
            //embedding an items name in the string
            std::string var = tag.substr( tag.find( ':' ) + 1 );
            // remove the trailing >
            var.pop_back();
            // resolve nest
            parse_tags( var, u, me, d, item_type );
            // attempt to cast as an item
            phrase.replace( fa, l, itype_id( var )->nname( 1 ) );
        } else if( tag.find( "<item_description:" ) == 0 ) {
            //embedding an items name in the string
            std::string var = tag.substr( tag.find( ':' ) + 1 );
            // remove the trailing >
            var.pop_back();
            // resolve nest
            parse_tags( var, u, me, d, item_type );
            // attempt to cast as an item
            phrase.replace( fa, l, itype_id( var )->description.translated() );
        } else if( tag.find( "<trait_name:" ) == 0 ) {
            //embedding an items name in the string
            std::string var = tag.substr( tag.find( ':' ) + 1 );
            // remove the trailing >
            var.pop_back();
            // resolve nest
            parse_tags( var, u, me, d, item_type );
            // attempt to cast as an item
            phrase.replace( fa, l, trait_id( var )->name() );
        } else if( tag.find( "<trait_description:" ) == 0 ) {
            //embedding an items name in the string
            std::string var = tag.substr( tag.find( ':' ) + 1 );
            // remove the trailing >
            var.pop_back();
            // resolve nest
            parse_tags( var, u, me, d, item_type );
            // attempt to cast as an item
            phrase.replace( fa, l, me_chr->mutation_desc( trait_id( var ) ) );
        } else if( tag.find( "<spell_name:" ) == 0 ) {
            //embedding an items name in the string
            std::string var = tag.substr( tag.find( ':' ) + 1 );
            // remove the trailing >
            var.pop_back();
            // resolve nest
            parse_tags( var, u, me, d, item_type );
            // attempt to cast as an item
            phrase.replace( fa, l, spell_id( var )->name.translated() );
        } else if( tag.find( "<spell_description:" ) == 0 ) {
            //embedding an items name in the string
            std::string var = tag.substr( tag.find( ':' ) + 1 );
            // remove the trailing >
            var.pop_back();
            // resolve nest
            parse_tags( var, u, me, d, item_type );
            // attempt to cast as an item
            phrase.replace( fa, l, spell_id( var )->description.translated() );
        } else if( tag.find( "<keybind:" ) == 0 ) {
            //embedding an items name in the string
            std::string var = tag.substr( tag.find( ':' ) + 1 );
            // remove the trailing >
            var.pop_back();
            std::string keybind = var;

            //deal with category specific binds like <keybind:TARGET:PREV_TARGET>
            size_t pos_category_split = var.find( ':' );

            std::string category = "DEFAULTMODE";
            if( pos_category_split != std::string::npos ) {
                category = var.substr( 0, pos_category_split );
                keybind = var.substr( pos_category_split + 1 );
            }
            input_context ctxt( category );

            std::string keybind_desc;
            std::vector<input_event> keys = ctxt.keys_bound_to( keybind, -1, false, false );
            if( keys.empty() ) { // Display description for unbound keys
                keybind_desc = colorize( '<' + ctxt.get_desc( keybind ) + '>', c_red );

                if( !ctxt.is_registered_action( keybind ) ) {
                    debugmsg( "Keybind specified by <keybind:%s> is invalid/missing", var );
                }
            } else {
                keybind_desc = enumerate_as_string( keys.begin(), keys.end(), []( const input_event & k ) {
                    return colorize( '\'' + k.long_description() + '\'', c_yellow );
                }, enumeration_conjunction::or_ );
            }

            phrase.replace( fa, l, keybind_desc );
        } else if( tag.find( "<city>" ) == 0 ) {
            std::string cityname = "nowhere";
            tripoint_abs_sm abs_sub = get_map().get_abs_sub();
            const city *c = overmap_buffer.closest_city( abs_sub ).city;
            if( c != nullptr ) {
                cityname = c->name;
            }
            phrase.replace( fa, l, cityname );
        } else if( tag.find( "<time_survived>" ) == 0 ) {
            std::string time_survived;
            const time_duration survived = calendar::turn - calendar::start_of_game;
            const int minutes = to_minutes<int>( survived ) % 60;
            const int hours = to_hours<int>( survived ) % 24;
            const int days = to_days<int>( survived );
            if( days > 0 ) {
                // NOLINTNEXTLINE(cata-translate-string-literal)
                time_survived = string_format( "%dd %dh %dm", days, hours, minutes );
            } else if( hours > 0 ) {
                // NOLINTNEXTLINE(cata-translate-string-literal)
                time_survived = string_format( "%dh %dm", hours, minutes );
            } else {
                // NOLINTNEXTLINE(cata-translate-string-literal)
                time_survived = string_format( "%dm", minutes );
            }
            phrase.replace( fa, l, time_survived );
        } else if( tag.find( "<total_kills>" ) == 0 ) {
            const std::string total_kills = std::to_string( g->get_kill_tracker().monster_kill_count() );
            phrase.replace( fa, l, total_kills );
        } else if( !tag.empty() ) {
            debugmsg( "Bad tag.  '%s' (%d - %d)", tag.c_str(), fa, fb );
            phrase.replace( fa, fb - fa + 1, "????" );
        }
    } while( fa != std::string::npos && fb != std::string::npos );
}

void dialogue::add_gen_response( const talk_response &resp, bool insert_front,
                                 bool condition_exists, bool condition_result )
{
    if( insert_front ) {
        responses.insert( responses.begin(), resp );
    } else {
        responses.push_back( resp );
    }
    response_condition_exists.emplace_back( condition_exists );
    response_condition_eval.emplace_back( condition_result );
}

void dialogue::add_topic( const std::string &topic_id )
{
    if( actor( true )->get_npc() ) {
        topic_stack.emplace_back( actor( true )->get_npc()->get_specified_talk_topic( topic_id ) );
    } else {
        topic_stack.emplace_back( topic_id );
    }
}

void dialogue::add_topic( const talk_topic &topic )
{
    if( actor( true )->get_npc() ) {
        std::string const &newid = actor( true )->get_npc()->get_specified_talk_topic( topic.id );
        topic_stack.emplace_back( newid, topic.item_type, topic.reason );
    } else {
        topic_stack.push_back( topic );
    }
}

void const_dialogue::set_value( const std::string &key, diag_value value )
{
    context[key] = std::move( value );
}

void const_dialogue::remove_value( const std::string &key )
{
    context->erase( key );
}

diag_value const &const_dialogue::get_value( const std::string &key ) const
{
    return global_variables::_common_get_value( key, context );
}

diag_value const *const_dialogue::maybe_get_value( const std::string &key ) const
{
    return global_variables::_common_maybe_get_value( key, context );
}

void const_dialogue::set_conditional( const std::string &key,
                                      const std::function<bool( const_dialogue const & )> &value )
{
    conditionals[key] = value;
}

bool const_dialogue::evaluate_conditional( const std::string &key, const_dialogue const &d ) const
{
    auto it = conditionals->find( key );
    return ( it == conditionals->end() ) ? false : it->second( d );
}

global_variables::impl_t const &const_dialogue::get_context() const
{
    return context;
}

const std::unordered_map<std::string, std::function<bool( const_dialogue const & )>>
        &const_dialogue::get_conditionals() const
{
    return conditionals;
}

void const_dialogue::amend_callstack( const std::string &value )
{
    if( !callstack.empty() ) {
        callstack += " \\ " + value;
    } else {
        callstack = value;
    }
}

std::string const_dialogue::get_callstack() const
{
    if( !callstack.empty() ) {
        return "Callstack: " + callstack;
    }
    return "";
}

const_talker *const_dialogue::const_actor( bool is_beta ) const
{
    if( !has_beta && is_beta ) {
        debugmsg( "Tried to use an invalid beta talker.  %s", get_callstack() );
    } else if( !has_alpha && !is_beta ) {
        debugmsg( "Tried to use an invalid alpha talker.  %s", get_callstack() );
    }
    return ( is_beta ? beta : alpha ).get();
}

talker *dialogue::actor( const bool is_beta ) const
{
    if( !has_beta && !has_alpha ) {
        debugmsg( "Attempted to use a dialogue with no actors!  %s", get_callstack() );
    }
    if( is_beta && !has_beta ) {
        debugmsg( "Tried to use an invalid beta talker.  %s", get_callstack() );
        // Try to avoid a crash by using the alpha if it exists
        if( has_alpha ) {
            return alpha.get();
        }
    }
    if( !is_beta && !has_alpha ) {
        debugmsg( "Tried to use an invalid alpha talker.  %s", get_callstack() );
        // Try to avoid a crash by using the beta if it exists
        if( has_beta ) {
            return beta.get();
        }
    }
    return ( is_beta ? beta : alpha ).get();
}

bool const_dialogue::has_actor( bool is_beta ) const
{
    return is_beta ? has_beta : has_alpha;
}

const_dialogue::const_dialogue( const const_dialogue &d )
    : has_beta( d.has_beta ), has_alpha( d.has_alpha )
{
    if( has_alpha ) {
        alpha = d.const_actor( false )->const_clone();
    }
    if( has_beta ) {
        beta = d.const_actor( true )->const_clone();
    }
    if( !has_alpha && !has_beta ) {
        debugmsg( "Constructed a dialogue with no actors!  %s", get_callstack() );
    }
    if( d.context.has_value() ) {
        context = *d.context;
    }
    if( d.conditionals.has_value() ) {
        conditionals = *d.conditionals;
    }
    callstack = d.callstack;
}

dialogue::dialogue( const dialogue &d ) : const_dialogue( d )
{
    if( has_alpha ) {
        alpha = d.actor( false )->clone();
    }
    if( has_beta ) {
        beta = d.actor( true )->clone();
    }
}

const_dialogue::const_dialogue( std::unique_ptr<const_talker> alpha_in,
                                std::unique_ptr<const_talker> beta_in,
                                const std::unordered_map<std::string, std::function<bool( const_dialogue const & )>> &cond,
                                global_variables::impl_t const &ctx )
    : alpha( std::move( alpha_in ) ), beta( std::move( beta_in ) ), context( ctx ), conditionals( cond )
{
    has_alpha = static_cast<bool>( alpha );
    has_beta = static_cast<bool>( beta );
}

dialogue::dialogue(
    std::unique_ptr<talker> alpha_in, std::unique_ptr<talker> beta_in,
    const std::unordered_map<std::string, std::function<bool( const_dialogue const & )>> &cond,
    global_variables::impl_t const &ctx )
    : const_dialogue( alpha_in ? alpha_in->const_clone() : nullptr,
                      beta_in ? beta_in->const_clone() : nullptr, cond, ctx ),
      alpha( std::move( alpha_in ) ), beta( std::move( beta_in ) )
{
}

talk_data talk_response::create_option_line( dialogue &d, const input_event &hotkey,
        const bool is_computer )
{
    std::string ftext;
    text = ( truefalse_condition( d ) ? truetext : falsetext ).translated();
    if( trial.type == TALK_TRIAL_NONE || trial.type == TALK_TRIAL_CONDITION ) {
        // regular dialogue
        ftext = text;
    } else if( trial.type == TALK_TRIAL_SKILL_CHECK ) {
        const Skill &req_skill = skill_id( trial.skill_required ).obj();
        ftext = string_format( pgettext( "talk option", "[%1$s %2$d/%3$d] %4$s" ),
                               req_skill.name(),
                               std::min( d.actor( false )->get_skill_level( req_skill.ident() ),
                                         trial.difficulty ),
                               trial.difficulty,
                               text );
    } else {
        // dialogue w/ a % chance to work
        //~ %1$s is translated trial type, %2$d is a number, and %3$s is the translated response text
        ftext = string_format( pgettext( "talk option", "[%1$s %2$d%%] %3$s" ),
                               trial.name(), trial.calc_chance( d ), text );
    }

    if( ignore_conditionals ) {
        ftext = colorize( ftext, c_dark_gray );
        if( !show_reason.empty() ) {
            ftext += colorize( " -- [" + show_reason + "]", c_light_red );
        }
    }

    if( d.actor( true )->get_npc() ) {
        parse_tags( ftext, *d.actor( false )->get_character(), *d.actor( true )->get_npc(), d,
                    success.next_topic.item_type );
    } else {
        parse_tags( ftext, *d.actor( false )->get_character(), *d.actor( false )->get_character(), d,
                    success.next_topic.item_type );
    }

    nc_color color;
    std::set<dialogue_consequence> consequences = get_consequences( d );
    if( consequences.count( dialogue_consequence::hostile ) > 0 ) {
        color = c_red;
    } else if( text[0] == '*' || consequences.count( dialogue_consequence::helpless ) > 0 ) {
        color = c_light_red;
    } else if( text[0] == '&' || consequences.count( dialogue_consequence::action ) > 0 ||
               is_computer ) {
        color = c_green;
    } else {
        color = c_white;
    }
    talk_data results;
    results.color = color;
    results.hotkey_desc = right_justify( hotkey.short_description(), 2 );
    results.text = ftext;
    return results;
}

std::set<dialogue_consequence> talk_response::get_consequences( dialogue &d ) const
{
    int chance = trial.calc_chance( d );
    if( chance >= 100 ) {
        return { success.get_consequence( d ) };
    } else if( chance <= 0 ) {
        return { failure.get_consequence( d ) };
    }

    return {{ success.get_consequence( d ), failure.get_consequence( d ) }};
}

bool json_talk_response::show_anyways( dialogue &d ) const
{
    return actual_response.show_always || ( actual_response.show_condition &&
                                            actual_response.show_condition( d ) );
}

dialogue_consequence talk_effect_t::get_consequence( dialogue const &d ) const
{
    if( d.actor( true )->check_hostile_response( opinion.anger ) ) {
        return dialogue_consequence::hostile;
    }
    return guaranteed_consequence;
}

const talk_topic &special_talk( const std::string &action )
{
    static const std::map<std::string, talk_topic> key_map = {{
            { "LOOK_AT", talk_topic( "TALK_LOOK_AT" ) },
            { "SIZE_UP_STATS", talk_topic( "TALK_SIZE_UP" ) },
            { "ASSESS_PERSONALITY", talk_topic( "TALK_ASSESS_PERSON" ) },
            { "CHECK_OPINION", talk_topic( "TALK_OPINION" ) },
            { "YELL", talk_topic( "TALK_SHOUT" ) },
        }
    };

    const auto iter = key_map.find( action );
    if( iter != key_map.end() ) {
        return iter->second;
    }

    static const talk_topic no_topic = talk_topic( "TALK_NONE" );
    return no_topic;
}

talk_topic dialogue::opt( dialogue_window &d_win, const talk_topic &topic )
{
    d_win.add_history_separator();

    if( npc *npc_actor = actor( true )->get_npc() ) {
        d_win.set_affection_score( npc_affection_score( *npc_actor ) );
    }

    ui_adaptor ui;
    const auto resize_cb = [&]( ui_adaptor & ui ) {
        d_win.resize( ui );
    };
    ui.on_screen_resize( resize_cb );
    resize_cb( ui );
    // 提前注册重绘回调：下方润色请求等待期间即可刷新对话窗（含等待状态行），
    // 原先注册在 generate_response_lines() 之后，润色阻塞时 ui_manager::redraw() 画不到对话窗。
    ui.on_redraw( [&]( const ui_adaptor & ) {
        d_win.draw( d_win.is_not_conversation ? "" : actor( true )->disp_name() );
    } );

    // Construct full line
    std::string challenge = dynamic_line( topic );
    gen_responses( topic );

    // Put quotes around challenge (unless it's an action)
    if( challenge[0] != '*' && challenge[0] != '&' ) {
        challenge = string_format( _( "\"%s\"" ), challenge );
    }

    // Parse any tags in challenge
    if( actor( true )->get_npc() ) {
        parse_tags( challenge, *actor( false )->get_character(), *actor( true )->get_npc(), *this,
                    topic.item_type );
    } else {
        parse_tags( challenge, *actor( false )->get_character(), *actor( false )->get_character(), *this,
                    topic.item_type );
    }
    challenge = uppercase_first_letter( challenge );

    // AI 润色：仅在真实 NPC 对话时对固定回复做扩写（不改变游戏状态）
    npc *polish_speaker = actor( true )->get_npc();
    if( get_option<bool>( "AI润色NPC的回复内容" ) && polish_speaker != nullptr &&
        !d_win.is_computer && !d_win.is_not_conversation ) {
        network::RequestId requ_id = network::start_pollinations_request(
                                         build_prompt( *polish_speaker ), "npc说：" + challenge );
        const ai_wait_status polish_wait =
            ai_wait_request_with_esc( requ_id, &d_win, _( "正在润色回复" ) );
        if( polish_wait == ai_wait_status::completed ) {
            const network::RequestResult result = network::get_result( requ_id );
            const std::string polished = network::parse_pollinations_response(
                                             result.response_body,
                                             get_option<bool>( "对话界面显示消耗的Token数量" ) );
            {
                std::ofstream log( ai_chat_log_path(), std::ios::app );
                if( log.is_open() ) {
                    log << "\n[润色 http " << result.http_code << "]";
                    if( polished.empty() ) {
                        log << " 解析为空 " << ai_elapsed_text( result.elapsed_ms )
                            << "，原始响应：\n" << result.response_body << "\n";
                    } else {
                        log << " 正常解析 " << ai_elapsed_text( result.elapsed_ms ) << "\n";
                    }
                }
            }
            if( !polished.empty() ) {
                challenge = polished;
            } else {
                // 请求失败时保留原回复，避免把 NPC 的台词清空
                add_msg( m_bad, string_format( _( "AI润色返回异常（HTTP %d）：%s" ),
                                               result.http_code,
                                               result.response_body.substr( 0, 200 ) ) );
            }
            network::release_request( requ_id );
        } else if( polish_wait == ai_wait_status::cancelled ) {
            const network::RequestResult result = network::get_result( requ_id );
            {
                std::ofstream log( ai_chat_log_path(), std::ios::app );
                if( log.is_open() ) {
                    log << "\n[润色] [已取消] "
                        << ai_elapsed_text( result.elapsed_ms ) << "\n";
                }
            }
            network::release_request( requ_id );
            // 取消润色：保留原回复 challenge，不弹错误提示
        } else {
            const network::RequestResult result = network::get_result( requ_id );
            {
                std::ofstream log( ai_chat_log_path(), std::ios::app );
                if( log.is_open() ) {
                    log << "\n[润色 http " << result.http_code << "] 请求失败 "
                        << ai_elapsed_text( result.elapsed_ms );
                    if( !result.error_message.empty() ) {
                        log << "：" << result.error_message;
                    }
                    log << "\n";
                }
            }
            add_msg( m_bad, result.response_body );
            network::release_request( requ_id );
        }
    }

    d_win.clear_history_highlights();
    if( challenge[0] == '&' ) {
        // No name prepended!
        challenge = challenge.substr( 1 );
        d_win.add_to_history( challenge );
    } else if( challenge[0] == '*' ) {
        // Prepend name
        challenge = string_format( pgettext( "npc does something", "%s %s" ), actor( true )->disp_name(),
                                   challenge.substr( 1 ) );
        d_win.add_to_history( challenge );
    } else {
        npc *npc_actor = actor( true )->get_npc();
        d_win.add_to_history( challenge, d_win.is_not_conversation ? "" : actor( true )->disp_name(),
                              npc_actor ? npc_actor->basic_symbol_color() : c_red );
    }
    if( debug_mode ) {
        std::vector<std::string> dynamic_line_debug = build_debug_info( d_win, topic );
        for( auto &line : dynamic_line_debug ) {
            d_win.add_to_history( line );
        }
    }
    apply_speaker_effects( topic );

    if( responses.empty() ) {
        debugmsg( "No dialogue responses" );
        return talk_topic( "TALK_NONE" );
    }

    input_context ctxt( "DIALOGUE_CHOOSE_RESPONSE" );
    d_win.set_up_scrolling( ctxt );
    ctxt.register_action( "HELP_KEYBINDINGS" );
    ctxt.register_action( "CONFIRM" );
    ctxt.register_action( "ANY_INPUT" );
    ctxt.register_action( "DEBUG_DIALOGUE_DL_CONDITIONAL" );
    ctxt.register_action( "DEBUG_DIALOGUE_RESP_CONDITIONAL" );
    ctxt.register_action( "DEBUG_DIALOGUE_DL_EFFECT" );
    ctxt.register_action( "DEBUG_DIALOGUE_RESP_EFFECT" );
    ctxt.register_action( "DEBUG_DIALOGUE_SHOW_ALL_RESPONSE" );
    ctxt.register_action( "QUIT" );
    ctxt.register_action( "AI_FREE_CHAT" );
    ctxt.register_action( "AI_COMPRESS_MEMORY" );
    ctxt.register_action( "AI_JOURNAL_SUMMARY" );
    ctxt.register_action( "CYCLE_NPC_DISPLAY" );
    std::vector<talk_data> response_lines;
    std::vector<input_event> response_hotkeys;
    const auto generate_response_lines = [&]() {
#if defined(__ANDROID__)
        ctxt.get_registered_manual_keys().clear();
#endif
        const hotkey_queue &queue = hotkey_queue::alphabets();
        response_lines.clear();
        response_hotkeys.clear();
        input_event evt = ctxt.first_unassigned_hotkey( queue );
        for( talk_response &response : responses ) {
            const talk_data &td = response.create_option_line( *this, evt, d_win.is_computer );
            response_lines.emplace_back( td );
            response_hotkeys.emplace_back( evt );
#if defined(__ANDROID__)
            ctxt.register_manual_key( evt.get_first_input(), td.text );
#endif
            evt = ctxt.next_unassigned_hotkey( queue, evt );
        }
        d_win.set_responses( response_lines );
    };
    generate_response_lines();

    size_t response_ind = response_hotkeys.size();
    bool okay;
    do {
        std::string action;
        do {
            if( debug_mode ) {
                d_win.set_responses_debug( build_debug_info( d_win, topic, d_win.sel_response ) );
                d_win.debug_topic_name = topic.id;
            }
            ui_manager::redraw();
            input_event evt;
            action = ctxt.handle_input();
            evt = ctxt.get_raw_input();
            if( action == "AI_FREE_CHAT" ) {
                do_free_chat( *this, d_win );
                ui_manager::redraw();
                continue;
            }
            if( action == "AI_COMPRESS_MEMORY" ) {
                if( npc *ai_npc = actor( true )->get_npc() ) {
                    // 合并成单级全量后，每次整理都是从完整原文重建，耗时只与历史条数有关。
                    // 直接把条数报出来，避免界面停在提示上被当成卡死。
                    d_win.add_to_history(
                        string_format( _( "正在整理记忆（全量重建，历史 %d 条）…（按 ESC 取消）" ),
                                       static_cast<int>( ai_npc->ai_chat_history.size() ) ),
                        _( "系统" ), c_yellow );
                    ui_manager::redraw();
                    const std::string result = ai_compress_if_needed( *ai_npc, true, &d_win );
                    if( !result.empty() ) {
                        d_win.add_to_history( result, _( "系统" ), c_light_gray );
                        ui_manager::redraw();
                    }
                }
                continue;
            }
            if( action == "AI_JOURNAL_SUMMARY" ) {
                if( npc *ai_npc = actor( true )->get_npc() ) {
                    const int now = to_turn<int>( calendar::turn );
                    const ai_journal_file jf = ai_journal_load( *ai_npc );
                    const int last = jf.last_sampled_turn;
                    const int two_hours = to_turns<int>( 2_hours );
                    uilist menu;
                    menu.title = _( "总结近期经历（测试）" );
                    menu.text = last > 0
                                 ? string_format( _( "上次采样回合：%d（%s）" ), last,
                                                  ai_time_stamp( time_point::from_turn( last ) ).c_str() )
                                 : _( "尚无过程总结记录，首次自动窗口封顶最近 2 小时" );
                    menu.addentry( 0, true, 'a', _( "上次记录至今（若尚未记录则封顶最近 2 小时）" ) );
                    menu.addentry( 1, true, 'b', _( "最近 30 分钟" ) );
                    menu.addentry( 2, true, 'c', _( "最近 2 小时" ) );
                    menu.addentry( 3, true, 'd', _( "最近半天（6 小时）" ) );
                    menu.query();
                    if( menu.ret >= 0 && menu.ret <= 3 ) {
                        if( menu.ret == 0 && last > 0 && now <= last ) {
                            // 对话期间游戏时间不推进：明确提示，不再用 last + 1 > now 打印倒挂区间
                            const std::string tip = _( "自上次采样以来游戏时间未推进，暂无新消息" );
                            d_win.add_to_history( tip, _( "系统" ), c_light_gray );
                            std::ofstream log( ai_chat_log_path(), std::ios::app );
                            if( log.is_open() ) {
                                log << string_format(
                                        "[过程采样] 触发=手动 跳过：自上次采样以来游戏时间未推进（上次=%d，现在=%d）\n",
                                        last, now );
                            }
                            popup( tip );
                            ui_manager::redraw();
                        } else {
                            int min_turn = now - two_hours;
                            if( menu.ret == 0 ) {
                                min_turn = last > 0 ? last + 1 : now - two_hours;
                            } else if( menu.ret == 1 ) {
                                min_turn = now - to_turns<int>( 30_minutes );
                            } else if( menu.ret == 2 ) {
                                min_turn = now - two_hours;
                            } else if( menu.ret == 3 ) {
                                min_turn = now - to_turns<int>( 6_hours );
                            }
                            min_turn = std::max( 0, min_turn );
                            d_win.add_to_history( _( "正在总结近期经历…（按 ESC 取消）" ),
                                                  _( "系统" ), c_yellow );
                            ui_manager::redraw();
                            const ai_journal_run_result jr =
                                ai_journal_summarize( *ai_npc, min_turn, now, true, 1, &d_win );
                            if( jr.ok ) {
                                // 手动总结已成功推进游标：本场对话不再触发自动总结，避免同区间重复
                                g_ai_journal_auto_checked = true;
                            }
                            d_win.add_to_history( jr.ui_text, _( "系统" ), c_light_gray );
                            // 未配置时只记日志与历史提示，不弹窗；其余情况弹窗展示采样条数、耗时与摘要
                            if( !jr.skipped_unconfigured ) {
                                std::string popup_text = jr.ui_text;
                                if( jr.cancelled ) {
                                    popup_text = _( "已取消过程总结\n游标未推进。" );
                                } else if( jr.ok ) {
                                    popup_text = string_format(
                                                     _( "过程总结完成\n原始 %d 条 / 保留 %d 条 / 耗时 %.2f 秒\n%s\n\n%s" ),
                                                     jr.sample.raw_in_range_count, jr.sample.kept_count,
                                                     static_cast<double>( jr.elapsed_ms ) / 1000.0,
                                                     jr.header.c_str(), jr.summary.c_str() );
                                } else if( jr.failed ) {
                                    popup_text = string_format( _( "过程总结失败：%s\n游标未推进。" ),
                                                                jr.error.c_str() );
                                }
                                popup( popup_text );
                            }
                            ui_manager::redraw();
                        }
                    }
                }
                continue;
            }
            if( action == "CYCLE_NPC_DISPLAY" ) {
#if defined( TILES )
                // 手动切换多表情：只在选项开启且角色装了表情包时生效。
                // 当前槽按角色名记在内存里（不写存档），关对话/关游戏即失效。
                if( get_option<bool>( "NPC多表情立绘" ) ) {
                    if( npc *portrait_npc = actor( true )->get_npc() ) {
                        const std::string portrait_key = portrait_npc->portrait_id.empty()
                                                         ? portrait_npc->get_name() : portrait_npc->portrait_id;
                        const std::vector<int> slots = get_character_expression_slots( portrait_key );
                        if( !slots.empty() ) {
                            static std::map<std::string, int> display_slot; // 角色名 → 当前槽，缺席 = 未切换过
                            const auto rec = display_slot.find( portrait_key );
                            size_t next;
                            if( rec == display_slot.end() ) {
                                // 首次切换：从默认槽（1 号或最小编号）开始
                                const int default_slot = std::binary_search( slots.begin(), slots.end(), 1 ) ? 1 : slots.front();
                                next = static_cast<size_t>( std::find( slots.begin(), slots.end(), default_slot ) - slots.begin() );
                            } else {
                                const auto it = std::find( slots.begin(), slots.end(), rec->second );
                                next = ( it == slots.end() ) ? 0 :
                                       ( static_cast<size_t>( it - slots.begin() ) + 1 ) % slots.size();
                            }
                            const int cur = slots[next];
                            display_slot[portrait_key] = cur;
                            SDL_Texture *tex = get_character_expression( portrait_key, cur );
                            if( tex != nullptr ) {
                                d_win.set_temporary_image( tex );
                                d_win.set_expression_label( format_expression_badge(
                                            get_character_expression_label( portrait_key, cur ),
                                            "手动" ) );
                                update_dialogue_expression_mood( d_win, portrait_npc );
                            }
                        }
                    }
                }
#endif
                ui_manager::redraw();
                continue;
            }
            d_win.handle_scrolling( action, ctxt );
            talk_topic st = special_talk( action );
            if( st.id != "TALK_NONE" ) {
                return st;
            }
            if( action == "HELP_KEYBINDINGS" ) {
                // Reallocate hotkeys as keybindings may have changed
                generate_response_lines();
            } else if( action == "CONFIRM" ) {
                response_ind = d_win.sel_response;
                //response condition must be reverified since non-selectable responses can be displayed
                if( response_condition_exists[response_ind] && ( !response_condition_eval[response_ind] &&
                        !debug_mode ) ) {
                    action = "NONE";
                }
            } else if( action == "DEBUG_DIALOGUE_DL_CONDITIONAL" ) {
                d_win.show_dynamic_line_conditionals = !d_win.show_dynamic_line_conditionals;
            } else if( action == "DEBUG_DIALOGUE_RESP_CONDITIONAL" ) {
                d_win.show_response_conditionals = !d_win.show_response_conditionals;
            } else if( action == "DEBUG_DIALOGUE_DL_EFFECT" ) {
                d_win.show_dynamic_line_effects = !d_win.show_dynamic_line_effects;
            } else if( action == "DEBUG_DIALOGUE_RESP_EFFECT" ) {
                d_win.show_response_effects = !d_win.show_response_effects;
            } else if( action == "DEBUG_DIALOGUE_SHOW_ALL_RESPONSE" ) {
                d_win.show_all_responses = !d_win.show_all_responses;
                if( debug_mode ) {
                    this->debug_ignore_conditionals = !this->debug_ignore_conditionals;
                    gen_responses( topic );
                    generate_response_lines();
                }
            } else if( action == "ANY_INPUT" ) {
                // Check real hotkeys; equivalent functionally to CONFIRM
                const auto hotkey_it = std::find( response_hotkeys.begin(),
                                                  response_hotkeys.end(), evt );
                response_ind = std::distance( response_hotkeys.begin(), hotkey_it );
                if( response_condition_exists[response_ind] && ( !response_condition_eval[response_ind] &&
                        !debug_mode ) ) {
                    action = "NONE";
                }
            } else if( action == "QUIT" ) {
                response_ind = get_best_quit_response();
            }
        } while( response_ind >= response_hotkeys.size() ||
                 ( action != "ANY_INPUT" && action != "QUIT" && action != "CONFIRM" ) );
        okay = true;
        std::set<dialogue_consequence> consequences = responses[response_ind].get_consequences( *this );
        if( consequences.count( dialogue_consequence::hostile ) > 0 ) {
            okay = query_yn( _( "You may be attacked!  Proceed?" ) );
        } else if( consequences.count( dialogue_consequence::helpless ) > 0 ) {
            okay = query_yn( _( "You'll be helpless!  Proceed?" ) );
        }
    } while( !okay );

    d_win.add_history_separator();
    d_win.add_to_history( response_lines[response_ind].text, _( "You" ), c_light_blue );

    talk_response chosen = responses[response_ind];
    if( chosen.mission_selected != nullptr ) {
        actor( true )->select_mission( chosen.mission_selected );
    }

    // We can't set both skill and style or training will bug out
    // TODO: Allow setting both skill and style
    actor( true )->store_chosen_training( chosen.skill, chosen.style, chosen.dialogue_spell,
                                          chosen.proficiency );
    const bool success = chosen.trial.roll( *this );
    talk_effect_t const &effects = success ? chosen.success : chosen.failure;
    talk_topic ret_topic =  effects.apply( *this );
    talk_effect_t::update_missions( *this );
    return ret_topic;
}

/**
 * Finds the best response to use when the player is trying to quit.
 *
 * Returns the index into the response list.
 */
int dialogue::get_best_quit_response()
{
    if( responses.size() == 1 ) {
        // Only one response. Use it. Consequences will be prompted for by the caller.
        return 0;
    }

    // Find relevant responses
    for( size_t i = 0; i < responses.size(); ++i ) {
        const talk_response &response = responses[i];
        if( response.trial.calc_chance( *this ) < 100 ) {
            // Don't pick anything with a chance to fail.
            continue;
        }

        if( !response.success.effects.empty() ) {
            // Don't pick anything with side effects
            continue;
        }

        // Unfortunately, while we'd like to be able to go "back" from nested dialogue trees, the
        // topic stack doesn't always shrink. Returning to the previous topic is sometimes done
        // with TALK_NONE, or sometimes by referencing the topic id directly. No solution really
        // gives us something that feels right in all cases, so we only support completely leaving
        // the conversation via the quit key.

        if( response.success.next_topic.id == "TALK_DONE" ) {
            return i;
        }
    }

    return responses.size(); // Didn't find a good option
}

void get_raw_debug_fields( const JsonObject &jo, std::map<std::string, std::string> &debug_info )
{
    //check for object, add raw JSON text to map if exists
    auto add_to_debug = [&]( const JsonObject & jo, const char *key ) {
        std::string key_str( key );
        if( jo.has_string( key_str ) ) {
            debug_info.emplace( key_str, jo.get_string( key_str ) );
        } else if( jo.has_object( key_str ) ) {
            JsonObject json_cond = jo.get_object( key_str );
            json_cond.allow_omitted_members();
            debug_info.emplace( key_str, json_cond.str() );
        } else if( jo.has_array( key_str ) ) {
            JsonArray json_cond = jo.get_array( key_str );
            std::string concat;
            for( JsonValue elem : json_cond ) {
                if( elem.test_string() ) {
                    concat += elem.get_string();
                } else if( elem.test_object() ) {
                    JsonObject json_obj = elem.get_object();
                    json_obj.allow_omitted_members();
                    concat += json_obj.str();
                }
            }
            debug_info.emplace( key_str, concat );
        }
    };

    add_to_debug( jo, "condition" );
    add_to_debug( jo, "effect" );
    add_to_debug( jo, "trial" );
    add_to_debug( jo, "success" );
    add_to_debug( jo, "failure" );
}


std::vector<std::string> dialogue::build_debug_info( const dialogue_window &d_win,
        const talk_topic &topic, int do_response )
{
    std::vector<std::string> debug_output;
    json_talk_topic json_topic = json_talk_topics[topic.id];
    if( do_response > -1 ) {
        std::string write_str;
        std::vector<json_talk_response> json_responses = json_topic.get_responses();
        if( json_responses.empty() ) {
            return debug_output;
        }

        talk_response &actual_response = responses[do_response];
        std::map<std::string, std::string> &debug_info = actual_response.debug_info;
        if( d_win.show_response_conditionals ) {
            if( actual_response.condition && debug_info.find( "condition" ) != debug_info.end() ) {
                debug_output.emplace_back( std::string( "Conditional: [" ) + ( actual_response.condition(
                                               *this ) ? colorize( "true", c_light_green ) : colorize( "false",
                                                       c_light_red ) ) + std::string( "] - " ) + debug_info["condition"] );
            } else {
                debug_output.emplace_back( "No conditionals" );
            }
        }
        if( debug_info.find( "trial" ) != debug_info.end() ) {
            if( d_win.show_response_conditionals ) {
                if( actual_response.trial.condition ) {
                    debug_output.emplace_back( std::string( "Trial: [" ) + ( actual_response.trial.condition(
                                                   *this ) ? colorize( "true", c_light_green ) : colorize( "false",
                                                           c_light_red ) ) + std::string( "] - " ) + debug_info["trial"] );
                } else {
                    debug_output.emplace_back( "Trial: " + debug_info["trial"] );
                }
            }
            if( d_win.show_response_effects ) {
                debug_output.emplace_back( colorize( "Success: ", c_green ) + debug_info["success"] );
                debug_output.emplace_back( colorize( "Failure: ", c_red ) + debug_info["failure"] );
            }
        }
        if( d_win.show_response_effects ) {
            if( debug_info.find( "effect" ) != debug_info.end() ) {
                debug_output.emplace_back( "Effect: " + debug_info["effect"] );
            } else {
                debug_output.emplace_back( "No effects" );
            }
        }
    } else {
        std::vector<json_dynamic_line_effect> speaker_effects = json_topic.get_speaker_effects();
        int eff_count = 1;
        bool added_cond = false;
        bool added_eff = false;
        for( json_dynamic_line_effect eff : speaker_effects ) {
            std::map<std::string, std::string> &debug_info = eff.debug_info;
            std::string eff_count_str = std::to_string( eff_count );
            if( debug_info.find( "condition" ) != debug_info.end() && d_win.show_dynamic_line_conditionals ) {
                debug_output.emplace_back( colorize( "CND" + eff_count_str + std::string( ": [" ),
                                                     c_yellow ) + ( eff.test_condition(
                                                             *this ) ? colorize( "true", c_light_green ) : colorize( "false",
                                                                     c_light_red ) ) + std::string( "] - " ) + colorize( debug_info["condition"], c_yellow ) );
                added_cond = true;
            }
            if( debug_info.find( "effect" ) != debug_info.end() && d_win.show_dynamic_line_effects ) {
                debug_output.emplace_back( colorize( "EFF" + eff_count_str + ": " + debug_info["effect"],
                                                     c_yellow ) );
                added_eff = true;
            }
            eff_count++;
        }
        if( !added_cond && d_win.show_dynamic_line_conditionals ) {
            debug_output.emplace_back( colorize( "No conditionals", c_yellow ) );
        }
        if( !added_eff && d_win.show_dynamic_line_effects ) {
            debug_output.emplace_back( colorize( "No effects", c_yellow ) );
        }
    }

    return debug_output;
}

talk_trial::talk_trial( const JsonObject &jo )
{
    static const std::unordered_map<std::string, talk_trial_type> types_map = { {
#define WRAP(value) { #value, TALK_TRIAL_##value }
            WRAP( NONE ),
            WRAP( LIE ),
            WRAP( PERSUADE ),
            WRAP( INTIMIDATE ),
            WRAP( SKILL_CHECK ),
            WRAP( CONDITION )
#undef WRAP
        }
    };
    const auto iter = types_map.find( jo.get_string( "type", "NONE" ) );
    if( iter == types_map.end() ) {
        jo.throw_error_at( "type", "invalid talk trial type" );
    }
    type = iter->second;
    if( type != TALK_TRIAL_NONE && type != TALK_TRIAL_CONDITION ) {
        difficulty = jo.get_int( "difficulty" );
    }
    if( type == TALK_TRIAL_SKILL_CHECK ) {
        skill_required = jo.get_string( "skill_required" );
    }
    //condition remains empty instead of adding a default
    if( jo.has_member( "condition" ) ) {
        read_condition( jo, "condition", condition, false );
    }
    if( jo.has_member( "mod" ) ) {
        for( JsonArray jmod : jo.get_array( "mod" ) ) {
            trial_mod this_modifier;
            this_modifier.first = jmod.next_string();
            this_modifier.second = jmod.next_int();
            modifiers.push_back( this_modifier );
        }
    }
}

static talk_topic load_inline_topic( const JsonObject &jo, std::string_view src )
{
    const std::string id = jo.get_string( "id" );
    json_talk_topics[id].load( jo, src );
    return talk_topic( id );
}

talk_effect_fun_t::talk_effect_fun_t( const talkfunction_ptr &ptr )
{
    function = [ptr]( dialogue const & d ) {
        if( d.actor( true )->get_npc() ) {
            ptr( *d.actor( true )->get_npc() );
        }
    };
}

talk_effect_fun_t::talk_effect_fun_t( const std::function<void( npc &p )> &ptr )
{
    function = [ptr]( dialogue const & d ) {
        if( d.actor( true )->get_npc() ) {
            ptr( *d.actor( true )->get_npc() );
        }
    };
}

talk_effect_fun_t::talk_effect_fun_t( func &&fun )
{
    function = fun;
}

talk_effect_fun_t::likely_rewards_t &talk_effect_fun_t::get_likely_rewards()
{
    return likely_rewards;
}

static Character *get_character_from_id( const std::string &id_str, game *g )
{
    // Return the character with character_id, return nullptr if counldn't find the character with character_id
    Character *temp_guy = nullptr;

    character_id char_id;
    try {
        char_id = character_id( std::stoi( id_str ) );
    } catch( const std::exception & ) {
        return nullptr;
    }

    // Check Avatar
    if( char_id == get_avatar().getID() ) {
        return &get_avatar();
    }

    // Check visible NPC
    for( npc *guy : g->get_npcs_if( [char_id]( const npc & guy ) {
    return guy.getID() == char_id;
    } ) ) {
        temp_guy = guy;
    }

    // Check NPC in the OverMapBuffer
    if( temp_guy == nullptr ) {
        temp_guy = g->find_npc( char_id );
    }
    return temp_guy;
}

static void run_item_eocs( const dialogue &d, bool is_npc, const std::vector<item_location> &items,
                           std::string_view option, const std::vector<effect_on_condition_id> &true_eocs,
                           const std::vector<effect_on_condition_id> &false_eocs, const std::vector <item_search_data> &data,
                           const item_menu &f, const item_menu_mul &f_mul )
{
    Character *guy = d.actor( is_npc )->get_character();
    guy = guy ? guy : &get_player_character();
    std::vector<item_location> true_items;
    for( const item_location &loc : items ) {
        // Check if item matches any search_data.
        bool true_tgt = data.empty();
        for( item_search_data datum : data ) {
            if( datum.check( guy, loc, d ) ) {
                true_tgt = true;
                break;
            }
        }
        if( true_tgt ) {
            true_items.push_back( loc );
        }
    }
    const auto run_eoc = [&d, is_npc]( item_location & loc,
    const std::vector<effect_on_condition_id> &eocs ) {
        for( const effect_on_condition_id &eoc : eocs ) {
            // Check if item is outdated.
            if( loc.get_item() ) {
                dialogue newDialog( d.actor( is_npc )->clone(), get_talker_for( loc ),
                                    d.get_conditionals(), d.get_context() );
                eoc->activate( newDialog );
            }
        }
    };
    auto filter = [true_items]( const item_location & it ) {
        for( const item_location &true_it : true_items ) {
            if( true_it == it ) {
                return true;
            }
        }
        return false;
    };
    if( option == "all" ) {
        for( item_location target : true_items ) {
            run_eoc( target, true_eocs );
        }
        if( true_items.empty() ) {
            run_eoc_vector( false_eocs, d );
        }
    } else if( option == "random" ) {
        if( !true_items.empty() ) {
            std::shuffle( true_items.begin(), true_items.end(), rng_get_engine() );
            run_eoc( true_items.back(), true_eocs );
            true_items.pop_back();
        } else {
            run_eoc_vector( false_eocs, d );
        }
    } else if( option == "manual" ) {
        item_location selected = f( filter );
        run_eoc( selected, true_eocs );
        if( selected.get_item() == nullptr ) {
            run_eoc_vector( false_eocs, d );
        }
    } else if( option == "manual_mult" ) {
        const drop_locations &selected = f_mul( filter );
        for( item_location target : true_items ) {
            bool true_eoc = false;
            for( const drop_location &dloc : selected ) {
                if( target == dloc.first ) {
                    true_eoc = true;
                    break;
                }
            }
            if( true_eoc ) {
                run_eoc( target, true_eocs );
            }
        }
        if( true_items.empty() ) {
            run_eoc_vector( false_eocs, d );
        }
    }
}
namespace talk_effect_fun
{
namespace
{
talk_effect_fun_t::func f_companion_mission( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    str_or_var id = get_str_or_var( jo.get_member( member ), member, true );
    return [id]( dialogue const & d ) {
        std::string role_id = id.evaluate( d );
        d.actor( true )->set_companion_mission( role_id );
    };
}

talk_effect_fun_t::func f_add_effect( const JsonObject &jo, std::string_view member,
                                      std::string_view, bool is_npc )
{
    str_or_var new_effect = get_str_or_var( jo.get_member( member ), member, true );
    bool permanent = false;
    bool force = jo.get_bool( "force", false );
    duration_or_var dov_duration;
    dbl_or_var dov_intensity;
    if( jo.has_string( "duration" ) ) {
        const std::string dur_string = jo.get_string( "duration" );
        if( dur_string == "PERMANENT" ) {
            permanent = true;
            dov_duration = get_duration_or_var( jo, "", false, 1_turns );
        } else {
            dov_duration = get_duration_or_var( jo, "duration", false, 1000_turns );
        }
    } else {
        dov_duration = get_duration_or_var( jo, "duration", true );
    }
    dov_intensity = get_dbl_or_var( jo, "intensity", false, 0 );
    str_or_var target;
    if( jo.has_member( "target_part" ) ) {
        target = get_str_or_var( jo.get_member( "target_part" ), "target_part", false, "bp_null" );
    } else {
        target.str_val = "bp_null";
    }
    return [is_npc, new_effect, dov_duration, target, permanent, force,
            dov_intensity]( dialogue & d ) {
        d.actor( is_npc )->add_effect( efftype_id( new_effect.evaluate( d ) ),
                                       dov_duration.evaluate( d ),
                                       target.evaluate( d ), permanent, force,
                                       dov_intensity.evaluate( d ) );
    };
}

talk_effect_fun_t::func f_remove_effect( const JsonObject &jo, std::string_view member,
        std::string_view, bool is_npc )
{
    std::vector<str_or_var> old_effects;
    if( jo.has_string( member ) ) {
        old_effects.emplace_back( get_str_or_var( jo.get_member( member ), member ) );
    } else if( jo.has_array( member ) ) {
        for( JsonValue jv : jo.get_array( member ) ) {
            old_effects.emplace_back( get_str_or_var( jv, member ) );
        }
    }

    str_or_var target;
    if( jo.has_member( "target_part" ) ) {
        target = get_str_or_var( jo.get_member( "target_part" ), "target_part", false, "bp_null" );
    } else {
        target.str_val = "bp_null";
    }

    return [is_npc, old_effects, target]( dialogue const & d ) {
        if( target.evaluate( d ) == "ALL" ) {
            std::vector<bodypart_id> all_bprts = d.actor( is_npc )->get_all_body_parts(
                    get_body_part_flags::none );
            all_bprts.emplace_back( "bp_null" );
            for( const str_or_var &old_effect : old_effects ) {
                for( bodypart_id bp : all_bprts ) {
                    d.actor( is_npc )->remove_effect( efftype_id( old_effect.evaluate( d ) ), bp.id().c_str() );
                }
            }
        } else {
            for( const str_or_var &old_effect : old_effects ) {
                d.actor( is_npc )->remove_effect( efftype_id( old_effect.evaluate( d ) ), target.evaluate( d ) );
            }
        }
    };
}

talk_effect_fun_t::func f_add_trait( const JsonObject &jo, std::string_view member,
                                     std::string_view, bool is_npc )
{
    str_or_var new_trait = get_str_or_var( jo.get_member( member ), member, true );
    str_or_var new_variant;

    if( jo.has_member( "variant" ) ) {
        new_variant = get_str_or_var( jo.get_member( "variant" ), "variant", true );
    } else {
        new_variant.str_val = "";
    }

    return [is_npc, new_trait, new_variant]( dialogue const & d ) {
        const trait_id trait = trait_id( new_trait.evaluate( d ) );
        const mutation_variant *variant = trait->variant( new_variant.evaluate( d ) );

        d.actor( is_npc )->set_mutation( trait, variant );
    };
}

talk_effect_fun_t::func f_activate_trait( const JsonObject &jo, std::string_view member,
        std::string_view, bool is_npc )
{
    str_or_var new_trait = get_str_or_var( jo.get_member( member ), member, true );
    return [is_npc, new_trait]( dialogue const & d ) {
        d.actor( is_npc )->activate_mutation( trait_id( new_trait.evaluate( d ) ) );
    };
}

talk_effect_fun_t::func f_deactivate_trait( const JsonObject &jo, std::string_view member,
        std::string_view, bool is_npc )
{
    str_or_var new_trait = get_str_or_var( jo.get_member( member ), member, true );
    return [is_npc, new_trait]( dialogue const & d ) {
        d.actor( is_npc )->deactivate_mutation( trait_id( new_trait.evaluate( d ) ) );
    };
}

talk_effect_fun_t::func f_remove_trait( const JsonObject &jo, std::string_view member,
                                        std::string_view, bool is_npc )
{
    str_or_var old_trait = get_str_or_var( jo.get_member( member ), member, true );
    return [is_npc, old_trait]( dialogue const & d ) {
        d.actor( is_npc )->unset_mutation( trait_id( old_trait.evaluate( d ) ) );
    };
}

talk_effect_fun_t::func f_learn_martial_art( const JsonObject &jo, std::string_view member,
        std::string_view, bool is_npc )
{
    str_or_var ma_to_learn = get_str_or_var( jo.get_member( member ), member, true );
    return [is_npc, ma_to_learn]( dialogue const & d ) {
        d.actor( is_npc )->learn_martial_art( matype_id( ma_to_learn.evaluate( d ) ) );
    };
}

talk_effect_fun_t::func f_forget_martial_art( const JsonObject &jo, std::string_view member,
        std::string_view, bool is_npc )
{
    str_or_var ma_to_forget = get_str_or_var( jo.get_member( member ), member, true );
    return [is_npc, ma_to_forget]( dialogue const & d ) {
        d.actor( is_npc )->forget_martial_art( matype_id( ma_to_forget.evaluate( d ) ) );
    };
}

talk_effect_fun_t::func f_mutate( const JsonObject &jo, std::string_view member,
                                  std::string_view, bool is_npc )
{
    dbl_or_var highest_cat = get_dbl_or_var( jo, member, true, 0 );
    const bool use_vitamins = jo.get_bool( "use_vitamins", true );
    return [is_npc, highest_cat, use_vitamins]( dialogue & d ) {
        d.actor( is_npc )->mutate( highest_cat.evaluate( d ), use_vitamins );
    };
}

talk_effect_fun_t::func f_mutate_category( const JsonObject &jo, std::string_view member,
        std::string_view, bool is_npc )
{
    str_or_var mut_cat = get_str_or_var( jo.get_member( member ), member, true, "" );
    const bool use_vitamins = jo.get_bool( "use_vitamins", true );
    const bool true_random = jo.get_bool( "true_random", false );
    return [is_npc, mut_cat, use_vitamins, true_random]( dialogue const & d ) {
        d.actor( is_npc )->mutate_category( mutation_category_id( mut_cat.evaluate( d ) ), use_vitamins,
                                            true_random );
    };
}

talk_effect_fun_t::func f_mutate_towards( const JsonObject &jo, std::string_view member,
        std::string_view, bool is_npc )
{
    str_or_var trait = get_str_or_var( jo.get_member( member ), member, true, "" );
    str_or_var mut_cat;
    if( jo.has_member( "category" ) ) {
        mut_cat = get_str_or_var( jo.get_member( "category" ), "category", false, "" );
    } else {
        mut_cat.str_val = "";
    }
    const bool use_vitamins = jo.get_bool( "use_vitamins", true );

    return [is_npc, trait, mut_cat, use_vitamins]( dialogue const & d ) {
        d.actor( is_npc )->mutate_towards( trait_id( trait.evaluate( d ) ),
                                           mutation_category_id( mut_cat.evaluate( d ) ), use_vitamins );
    };
}

talk_effect_fun_t::func f_set_trait_purifiability( const JsonObject &jo, std::string_view member,
        std::string_view, bool is_npc )
{
    str_or_var trait = get_str_or_var( jo.get_member( member ), member, true, "" );
    const bool purifiable = jo.get_bool( "purifiable", true );

    return [is_npc, trait, purifiable]( dialogue const & d ) {
        d.actor( is_npc )->set_trait_purifiability( trait_id( trait.evaluate( d ) ), purifiable );
    };
}

talk_effect_fun_t::func f_add_bionic( const JsonObject &jo, std::string_view member,
                                      std::string_view, bool is_npc )
{
    str_or_var new_bionic = get_str_or_var( jo.get_member( member ), member, true );
    return [is_npc, new_bionic]( dialogue const & d ) {
        d.actor( is_npc )->add_bionic( bionic_id( new_bionic.evaluate( d ) ) );
    };
}

talk_effect_fun_t::func f_lose_bionic( const JsonObject &jo, std::string_view member,
                                       std::string_view, bool is_npc )
{
    str_or_var old_bionic = get_str_or_var( jo.get_member( member ), member, true );
    return [is_npc, old_bionic]( dialogue const & d ) {
        d.actor( is_npc )->remove_bionic( bionic_id( old_bionic.evaluate( d ) ) );
    };
}

talk_effect_fun_t::func f_add_var( const JsonObject &jo, std::string_view member,
                                   std::string_view, bool is_npc )
{
    dbl_or_var empty;
    const std::string var_name = get_talk_varname( jo, member );
    const std::string var_base_name = get_talk_var_basename( jo, member, false );
    const bool time_check = jo.has_member( "time" ) && jo.get_bool( "time" );
    std::vector<std::string> possible_values = jo.get_string_array( "possible_values" );
    if( possible_values.empty() ) {
        const std::string value = time_check ? "" : jo.get_string( "value" );
        possible_values.push_back( value );
    }
    return [is_npc, var_name, possible_values, time_check, var_base_name]( dialogue const & d ) {
        talker *actor = d.actor( is_npc );
        if( time_check ) {
            actor->set_value( var_name, string_format( "%d", to_turn<int>( calendar::turn ) ) );
        } else {
            int index = rng( 0, possible_values.size() - 1 );
            actor->set_value( var_name, possible_values[index] );
            get_event_bus().send<event_type::u_var_changed>( var_base_name, possible_values[index] );
        }
    };
}

talk_effect_fun_t::func f_remove_var( const JsonObject &jo, std::string_view member,
                                      std::string_view, bool is_npc )
{
    const std::string var_name = get_talk_varname( jo, member );
    return [is_npc, var_name]( dialogue const & d ) {
        d.actor( is_npc )->remove_value( var_name );
    };
}

void map_add_item( item &it, tripoint_abs_ms target_pos )
{
    map &here = get_map();

    if( here.inbounds( target_pos ) ) {
        here.add_item_or_charges( here.get_bub( target_pos ), it );
    } else {
        tinymap target_bay;
        target_bay.load( project_to<coords::omt>( target_pos ), false );
        // Redundant as long as map operations aren't using get_map() in a transitive call chain. Added for future proofing.
        swap_map swap( *target_bay.cast_to_map() );
        target_bay.add_item_or_charges( target_bay.get_omt( target_pos ), it );
    }
}

void receive_item( const itype_id &item_id, int count, const itype_id &container_id,
                   const dialogue &d, bool suppress_message,
                   const std::vector<std::string> &flags,
                   bool add_talker = true,
                   const tripoint_abs_ms &p = tripoint_abs_ms::zero, bool force_equip = false )
{
    item new_item = item( item_id, calendar::turn );
    for( const std::string &flag : flags ) {
        new_item.set_flag( flag_id( flag ) );
    }

    if( !container_id.is_valid() ) {
        if( new_item.count_by_charges() ) {
            new_item.charges = count;
            if( add_talker ) {
                d.actor( false )->i_add_or_drop( new_item, force_equip );
            } else {
                map_add_item( new_item, p );
            }
        } else {
            for( int i_cnt = 0; i_cnt < count; i_cnt++ ) {
                if( !new_item.ammo_default().is_null() ) {
                    new_item.ammo_set( new_item.ammo_default() );
                }
                if( add_talker ) {
                    d.actor( false )->i_add_or_drop( new_item, force_equip );
                } else {
                    map_add_item( new_item, p );
                }
            }
        }
        if( add_talker && !suppress_message && d.has_beta && !d.actor( true )->disp_name().empty() ) {
            if( count == 1 ) {
                //~ %1%s is the NPC name, %2$s is an item
                popup( _( "%1$s gives you a %2$s." ), d.actor( true )->disp_name(), new_item.tname() );
            } else {
                //~ %1%s is the NPC name, %2$d is a number of items, %3$s are items
                popup( _( "%1$s gives you %2$d %3$s." ), d.actor( true )->disp_name(), count,
                       new_item.tname() );
            }
        }
    } else {
        item container( container_id, calendar::turn );
        new_item.charges = count;
        container.put_in( new_item,
                          pocket_type::CONTAINER );
        if( add_talker ) {
            d.actor( false )->i_add_or_drop( container, force_equip );
        } else {
            map_add_item( container, p );
        }
        if( add_talker && !suppress_message && d.has_beta && !d.actor( true )->disp_name().empty() ) {
            //~ %1%s is the NPC name, %2$s is an item
            popup( _( "%1$s gives you a %2$s." ), d.actor( true )->disp_name(), container.tname() );
        }
    }
}

void receive_item_group( const item_group_id &group_id, const dialogue &d, bool suppress_message,
                         const std::vector<std::string> &flags, bool add_talker = true,
                         const tripoint_abs_ms &p = tripoint_abs_ms::zero, bool force_equip = false )
{
    item_group::ItemList new_items;
    new_items = item_group::items_from( group_id, calendar::turn );
    std::string popup_message;
    for( item &new_item : new_items ) {
        for( const std::string &flag : flags ) {
            new_item.set_flag( flag_id( flag ) );
        }
        if( add_talker ) {
            d.actor( false )->i_add_or_drop( new_item, force_equip );
        } else {
            map_add_item( new_item, p );
        }
        if( add_talker && !suppress_message && d.has_beta && !d.actor( true )->disp_name().empty() ) {
            if( new_item.count() == 1 ) {
                //~ %1%s is the NPC name, %2$s is an item
                popup_message += string_format( _( "%1$s gives you a %2$s." ), d.actor( true )->disp_name(),
                                                new_item.tname() ) + "\n";
            } else {
                //~ %1%s is the NPC name, %2$d is a number of items, %3$s are items
                popup_message += string_format( _( "%1$s gives you %2$d %3$s." ), d.actor( true )->disp_name(),
                                                new_item.count(), new_item.tname() ) + "\n";
            }
        }
    }
    if( !popup_message.empty() ) {
        popup( popup_message );
    }
}

talk_effect_fun_t f_spawn_item( const JsonObject &jo, std::string_view member,
                                std::string_view )
{
    str_or_var item_name = get_str_or_var( jo.get_member( member ), member, true );
    str_or_var container_name;
    if( jo.has_member( "container" ) ) {
        container_name = get_str_or_var( jo.get_member( "container" ), "container", true );
    } else {
        container_name.str_val = "";
    }
    bool use_item_group = jo.get_bool( "use_item_group", false );
    bool suppress_message = jo.get_bool( "suppress_message", false );
    dbl_or_var count;
    if( !jo.has_int( "charges" ) ) {
        count = get_dbl_or_var( jo, "count", false, 1 );
    } else {
        count = get_dbl_or_var( jo, "count", false, 0 );
    }
    bool add_talker = true;
    if( member == "u_spawn_item" ) {
        add_talker = true;
    } else if( member == "map_spawn_item" ) {
        add_talker = false;
    }
    std::optional<var_info> loc_var;
    if( jo.has_object( "loc" ) ) {
        loc_var = read_var_info( jo.get_object( "loc" ) );
    }
    bool force_equip = jo.get_bool( "force_equip", false );

    std::vector<str_or_var> flags;
    for( JsonValue jv : jo.get_array( "flags" ) ) {
        flags.emplace_back( get_str_or_var( jv, "flags" ) );
    }
    talk_effect_fun_t ret( [item_name, count, container_name, use_item_group, suppress_message,
               add_talker, loc_var, force_equip, flags]( dialogue & d ) {
        tripoint_abs_ms target_location;
        if( loc_var ) {
            target_location = read_var_value( *loc_var, d ).tripoint();
        } else {
            target_location = d.actor( false )->pos_abs();
        }
        std::vector<std::string> flags_str;
        flags_str.reserve( flags.size() );
        for( const str_or_var &flat_sov : flags ) {
            flags_str.emplace_back( flat_sov.evaluate( d ) );
        }
        if( use_item_group ) {
            const item_group_id group_id = item_group_id( item_name.evaluate( d ) );
            receive_item_group( group_id, d, suppress_message, flags_str, add_talker, target_location,
                                force_equip );
        } else {
            const itype_id item_id = itype_id( item_name.evaluate( d ) );
            const itype_id container_id = itype_id( container_name.evaluate( d ) );
            receive_item( item_id, count.evaluate( d ), container_id, d, suppress_message,
                          flags_str, add_talker, target_location, force_equip );
        }
    } );
    ret.get_likely_rewards().emplace_back( count, item_name );
    return ret;
}

talk_effect_fun_t::func f_u_buy_item( const JsonObject &jo, std::string_view member,
                                      std::string_view src )
{
    std::vector<effect_on_condition_id> true_eocs = load_eoc_vector( jo, "true_eocs", src );
    std::vector<effect_on_condition_id> false_eocs = load_eoc_vector( jo, "false_eocs", src );
    dbl_or_var cost = get_dbl_or_var( jo, "cost", false, 0 );
    dbl_or_var count;
    if( !jo.has_int( "charges" ) ) {
        count = get_dbl_or_var( jo, "count", false, 1 );
    } else {
        count = get_dbl_or_var( jo, "count", false, 0 );
    }
    bool use_item_group = jo.get_bool( "use_item_group", false );
    bool suppress_message = jo.get_bool( "suppress_message", false );
    str_or_var container_name;
    if( jo.has_member( "container" ) ) {
        container_name = get_str_or_var( jo.get_member( "container" ), "container", true );
    } else {
        container_name.str_val = "";
    }

    std::vector<str_or_var> flags;
    for( JsonValue jv : jo.get_array( "flags" ) ) {
        flags.emplace_back( get_str_or_var( jv, "flags" ) );
    }
    str_or_var item_name = get_str_or_var( jo.get_member( member ), member, true );
    return [item_name, cost, count, container_name, true_eocs, false_eocs,
               use_item_group, suppress_message, flags]( dialogue & d ) {
        const int cost_cents = static_cast<int>( cost.evaluate( d ) );
        if( !d.actor( true )->buy_from( cost_cents ) ) {
            popup( _( "You can't afford it!" ) );
            run_eoc_vector( false_eocs, d );
            return;
        }
        // 埋点 B1：玩家从 NPC 买物品成交。NPC 是 actor(true)（beta，参见 do_free_chat），
        // 兼容反向对话再退而取 actor(false)；金额 = 玩家付出的货币（美分）。
        npc *who = d.actor( true )->get_npc();
        if( who == nullptr ) {
            who = d.actor( false )->get_npc();
        }
        if( who != nullptr ) {
            ai_note_social( *who, ai_social_kind::trade, cost_cents );
        }
        std::vector<std::string> flags_str;
        flags_str.reserve( flags.size() );
        for( const str_or_var &flat_sov : flags ) {
            flags_str.emplace_back( flat_sov.evaluate( d ) );
        }
        if( use_item_group ) {
            const item_group_id group_id = item_group_id( item_name.evaluate( d ) );
            receive_item_group( group_id, d, suppress_message, flags_str );
        } else {
            const itype_id item_id = itype_id( item_name.evaluate( d ) );
            const itype_id container_id = itype_id( container_name.evaluate( d ) );
            receive_item( item_id, count.evaluate( d ), container_id, d, suppress_message,
                          flags_str );
        }
        run_eoc_vector( true_eocs, d );
    };
}

talk_effect_fun_t::func f_u_sell_item( const JsonObject &jo, std::string_view member,
                                       std::string_view src )
{
    std::vector<effect_on_condition_id> true_eocs = load_eoc_vector( jo, "true_eocs", src );
    std::vector<effect_on_condition_id> false_eocs = load_eoc_vector( jo, "false_eocs", src );
    dbl_or_var cost = get_dbl_or_var( jo, "cost", false, 0 );
    dbl_or_var count;
    if( !jo.has_int( "charges" ) ) {
        count = get_dbl_or_var( jo, "count", false, 1 );
    } else {
        count = get_dbl_or_var( jo, "count", false, 0 );
    }
    str_or_var item_name = get_str_or_var( jo.get_member( member ), member, true );
    return [item_name, cost, count, true_eocs, false_eocs]( dialogue & d ) {
        int current_count = count.evaluate( d );
        itype_id current_item_name = itype_id( item_name.evaluate( d ) );
        if( item::count_by_charges( current_item_name ) &&
            d.actor( false )->has_charges( current_item_name, current_count ) ) {
            for( item &it : d.actor( false )->use_charges( current_item_name, current_count ) ) {
                it.set_owner( d.actor( true )->get_faction()->id );
                d.actor( true )->i_add( it );
            }
        } else if( d.actor( false )->has_amount( current_item_name, current_count ) ) {
            for( item &it : d.actor( false )->use_amount( current_item_name, current_count ) ) {
                it.set_owner( d.actor( true )->get_faction()->id );
                d.actor( true )->i_add( it );
            }
        } else {
            //~ %1$s is a translated item name
            popup( _( "You don't have a %1$s!" ), item::nname( current_item_name ) );
            run_eoc_vector( false_eocs, d );
            return;
        }
        if( current_count == 1 ) {
            //~ %1%s is the NPC name, %2$s is an item
            popup( _( "You give %1$s a %2$s." ), d.actor( true )->disp_name(),
                   item::nname( current_item_name ) );
        } else {
            //~ %1%s is the NPC name, %2$d is a number of items, %3$s are items
            popup( _( "You give %1$s %2$d %3$s." ), d.actor( true )->disp_name(), current_count,
                   item::nname( current_item_name, current_count ) );
        }
        d.actor( true )->add_debt( cost.evaluate( d ) );
        run_eoc_vector( true_eocs, d );
    };
}

talk_effect_fun_t::func f_consume_item( const JsonObject &jo, std::string_view member,
                                        std::string_view, bool is_npc )
{
    str_or_var item_name = get_str_or_var( jo.get_member( member ), member, true );
    dbl_or_var charges = get_dbl_or_var( jo, "charges", false, 0 );
    dbl_or_var count;
    if( !jo.has_int( "charges" ) ) {
        count = get_dbl_or_var( jo, "count", false, 1 );
    } else {
        count = get_dbl_or_var( jo, "count", false, 0 );
    }
    const bool do_popup = jo.get_bool( "popup", false );
    return [do_popup, is_npc, item_name, count, charges]( dialogue & d ) {
        // this is stupid, but I couldn't get the assignment to work
        int current_count = count.evaluate( d );
        int current_charges = charges.evaluate( d );
        itype_id current_item_name = itype_id( item_name.evaluate( d ) );
        const auto consume_item = [&]( talker & p, const itype_id & item_name, int current_count,
        int current_charges ) {
            if( current_charges == 0 && item::count_by_charges( item_name ) ) {
                current_charges = current_count;
                current_count = 0;
            }

            if( current_count == 0 && current_charges > 0 &&
                p.has_charges( item_name, current_charges, true ) ) {
                p.use_charges( item_name, current_charges, true );
            } else if( p.has_amount( item_name, current_count ) ) {
                if( current_charges > 0 && p.has_charges( item_name, current_charges, true ) ) {
                    p.use_charges( item_name, current_charges, true );
                }
                p.use_amount( item_name, current_count );
            } else {
                item old_item( item_name );
                //~ %1%s is the "You" or the NPC name, %2$s are a translated item name
                popup( _( "%1$s doesn't have a %2$s!" ), p.disp_name(), old_item.tname() );
            }
        };
        if( is_npc ) {
            consume_item( *d.actor( true ), current_item_name, current_count, current_charges );
        } else {
            if( do_popup ) {
                if( current_count == 1 ) {
                    popup( _( "You give %1$s a %2$s." ), d.actor( true )->disp_name(),
                           item::nname( current_item_name ) );
                } else {
                    popup( _( "You give %1$s %2$d %3$s." ), d.actor( true )->disp_name(), current_count,
                           item::nname( current_item_name ), current_count );
                }
            }
            consume_item( *d.actor( false ), current_item_name, current_count, current_charges );
        }
    };
}

talk_effect_fun_t::func f_consume_item_sum( const JsonObject &jo, std::string_view member,
        std::string_view, bool is_npc )
{
    // Only after i implemented it, i realised it is a bad way to make it
    // What it should be is an expansion of f_run_inv_eocs
    // that allow to pick multiple ids and limit it to some amount of it

    std::vector<std::pair<str_or_var, dbl_or_var>> item_and_amount;

    for( const JsonObject jsobj : jo.get_array( member ) ) {
        const str_or_var item = get_str_or_var( jsobj.get_member( "item" ), "item", true );
        const dbl_or_var amount = get_dbl_or_var( jsobj, "amount", true, 1 );
        item_and_amount.emplace_back( item, amount );
    }

    return [item_and_amount, is_npc]( dialogue & d ) {
        add_msg_debug( debugmode::DF_TALKER, "using _consume_item_sum:" );

        itype_id item_to_remove;
        double percent = 0.0f;
        double ratio = 0.0f;
        double amount_desired = 0.0f;
        int count_present = 0;
        Character *you = d.actor( is_npc )->get_character();
        inventory inventory_and_around = you->crafting_inventory( you->pos_bub(), PICKUP_RANGE );
        std::vector<item_comp> items_to_remove_vector;

        for( const auto &pair : item_and_amount ) {
            int amount_to_remove = 0;
            item_to_remove = itype_id( pair.first.evaluate( d ) );
            amount_desired = pair.second.evaluate( d );
            count_present = inventory_and_around.count_item( item_to_remove );

            if( count_present == 0 ) {
                continue;
            }

            percent += count_present / amount_desired;

            if( percent <= 1.0 ) {
                // either lack or just right amount of items to consume
                items_to_remove_vector = { { item_to_remove, static_cast<int>( count_present ) } };
                you->consume_items( items_to_remove_vector );

            } else {
                // too much items to consume, consuming only to hit 1.00 percent
                percent -= count_present / amount_desired;
                ratio = count_present / amount_desired;

                while( percent < 1.0 ) {
                    percent += ratio / count_present;
                    ++amount_to_remove;
                }
                items_to_remove_vector = { { item_to_remove, amount_to_remove } };
                you->consume_items( items_to_remove_vector );
            }
        }
    };
}

talk_effect_fun_t::func f_remove_item_with( const JsonObject &jo, std::string_view member,
        std::string_view, bool is_npc )
{
    str_or_var item_name = get_str_or_var( jo.get_member( member ), member, true );
    return [is_npc, item_name]( dialogue const & d ) {
        itype_id item_id = itype_id( item_name.evaluate( d ) );
        d.actor( is_npc )->remove_items_with( [item_id]( const item & it ) {
            return it.typeId() == item_id;
        } );
    };
}

talk_effect_fun_t::func f_u_spend_cash( const JsonObject &jo, std::string_view member,
                                        std::string_view src )
{
    dbl_or_var amount = get_dbl_or_var( jo, member );
    std::vector<effect_on_condition_id> true_eocs = load_eoc_vector( jo, "true_eocs", src );
    std::vector<effect_on_condition_id> false_eocs = load_eoc_vector( jo, "false_eocs", src );
    return [amount, true_eocs, false_eocs]( dialogue & d ) {
        if( d.actor( true )->buy_from( amount.evaluate( d ) ) ) {
            run_eoc_vector( true_eocs, d );
        } else {
            run_eoc_vector( false_eocs, d );
        }
    };
}

talk_effect_fun_t::func f_npc_change_faction( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    str_or_var faction_name = get_str_or_var( jo.get_member( member ), member, true );
    return [faction_name]( dialogue const & d ) {
        d.actor( true )->set_fac( faction_id( faction_name.evaluate( d ) ) );
    };
}

talk_effect_fun_t::func f_npc_change_class( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    str_or_var class_name = get_str_or_var( jo.get_member( member ), member, true );
    return [class_name]( dialogue const & d ) {
        d.actor( true )->set_class( npc_class_id( class_name.evaluate( d ) ) );
    };
}

talk_effect_fun_t::func f_change_faction_rep( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    dbl_or_var rep_change = get_dbl_or_var( jo, member );
    return [rep_change]( dialogue & d ) {
        d.actor( true )->add_faction_rep( rep_change.evaluate( d ) );
    };
}

talk_effect_fun_t::func f_add_debt( const JsonObject &jo, std::string_view member,
                                    std::string_view )
{
    std::vector<trial_mod> debt_modifiers;
    for( JsonArray jmod : jo.get_array( member ) ) {
        trial_mod this_modifier;
        this_modifier.first = jmod.next_string();
        this_modifier.second = jmod.next_int();
        debt_modifiers.push_back( this_modifier );
    }
    return [debt_modifiers]( dialogue const & d ) {
        int debt = 0;
        for( const trial_mod &this_mod : debt_modifiers ) {
            if( this_mod.first == "TOTAL" ) {
                debt *= this_mod.second;
            } else {
                debt += parse_mod( d, this_mod.first, this_mod.second );
            }
        }
        d.actor( true )->add_debt( debt );
    };
}

talk_effect_fun_t::func f_npc_rules_menu()
{
    return []( dialogue const & d ) {
        follower_rules_ui new_ui;
        new_ui.draw_follower_rules_ui( d.actor( true )->get_npc() );
    };
}

talk_effect_fun_t::func f_toggle_npc_rule( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    str_or_var rule = get_str_or_var( jo.get_member( member ), member, true );
    return [rule]( dialogue const & d ) {
        d.actor( true )->toggle_ai_rule( "ally_rule", rule.evaluate( d ) );
    };
}

talk_effect_fun_t::func f_set_npc_rule( const JsonObject &jo, std::string_view member,
                                        std::string_view )
{
    str_or_var rule = get_str_or_var( jo.get_member( member ), member, true );
    return [rule]( dialogue const & d ) {
        d.actor( true )->set_ai_rule( "ally_rule", rule.evaluate( d ) );
    };
}

talk_effect_fun_t::func f_clear_npc_rule( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    str_or_var rule = get_str_or_var( jo.get_member( member ), member, true );
    return [rule]( dialogue const & d ) {
        d.actor( true )->clear_ai_rule( "ally_rule", rule.evaluate( d ) );
    };
}

talk_effect_fun_t::func f_npc_engagement_rule( const JsonObject &jo,
        std::string_view member, std::string_view )
{
    str_or_var rule = get_str_or_var( jo.get_member( member ), member, true );
    return [rule]( dialogue const & d ) {
        d.actor( true )->set_ai_rule( "engagement_rule", rule.evaluate( d ) );
    };
}

talk_effect_fun_t::func f_npc_aim_rule( const JsonObject &jo, std::string_view member,
                                        std::string_view )
{
    str_or_var rule = get_str_or_var( jo.get_member( member ), member, true );
    return [rule]( dialogue const & d ) {
        d.actor( true )->set_ai_rule( "aim_rule", rule.evaluate( d ) );
    };
}

talk_effect_fun_t::func f_npc_cbm_reserve_rule( const JsonObject &jo,
        std::string_view member, std::string_view )
{
    str_or_var rule = get_str_or_var( jo.get_member( member ), member, true );
    return [rule]( dialogue const & d ) {
        d.actor( true )->set_ai_rule( "cbm_reserve_rule", rule.evaluate( d ) );
    };
}

talk_effect_fun_t::func f_npc_cbm_recharge_rule( const JsonObject &jo,
        std::string_view member, std::string_view )
{
    str_or_var rule = get_str_or_var( jo.get_member( member ), member, true );
    return [rule]( dialogue const & d ) {
        d.actor( true )->set_ai_rule( "cbm_recharge_rule", rule.evaluate( d ) );
    };
}

talk_effect_fun_t::func f_location_variable( const JsonObject &jo, std::string_view member,
        std::string_view src, bool is_npc )
{
    dbl_or_var dov_min_radius = get_dbl_or_var( jo, "min_radius", false, 0 );
    dbl_or_var dov_max_radius = get_dbl_or_var( jo, "max_radius", false, 0 );
    dbl_or_var dov_z_adjust = get_dbl_or_var( jo, "z_adjust", false, 0 );
    dbl_or_var dov_x_adjust = get_dbl_or_var( jo, "x_adjust", false, 0 );
    dbl_or_var dov_y_adjust = get_dbl_or_var( jo, "y_adjust", false, 0 );
    bool z_override = jo.get_bool( "z_override", false );
    const bool outdoor_only = jo.get_bool( "outdoor_only", false );
    const bool passable_only = jo.get_bool( "passable_only", false );
    std::optional<mission_target_params> target_params;
    if( jo.has_object( "target_params" ) ) {
        JsonObject target_obj = jo.get_object( "target_params" );
        target_params = mission_util::parse_mission_om_target( target_obj );
    }

    std::optional<str_or_var> search_target;
    std::optional<std::string> search_type;
    dbl_or_var dov_target_min_radius = get_dbl_or_var( jo, "target_min_radius", false, 0 );
    dbl_or_var dov_target_max_radius = get_dbl_or_var( jo, "target_max_radius", false, 0 );
    int target_types = 0;
    if( jo.has_member( "terrain" ) ) {
        target_types++;
        search_type = "terrain";
    }
    if( jo.has_member( "furniture" ) ) {
        target_types++;
        search_type = "furniture";
    }
    if( jo.has_member( "field" ) ) {
        target_types++;
        search_type = "field";
    }
    if( jo.has_member( "monster" ) ) {
        target_types++;
        search_type = "monster";
    }
    if( jo.has_member( "npc" ) ) {
        target_types++;
        search_type = "npc";
    }
    if( jo.has_member( "species" ) ) {
        target_types++;
        search_type = "species";
    }
    if( jo.has_member( "trap" ) ) {
        target_types++;
        search_type = "trap";
    }
    if( jo.has_member( "zone" ) ) {
        target_types++;
        search_type = "zone";
    }
    if( target_types == 1 ) {
        search_target = get_str_or_var( jo.get_member( search_type.value() ), search_type.value(), true );
    } else if( target_types > 1 ) {
        jo.throw_error( "Can only have one of terrain, furniture, field, monster, species, trap, zone, or npc." );
    }

    var_info var = read_var_info( jo.get_object( member ) );
    var_type type = var.type;
    std::string var_name = var.name;

    std::vector<effect_on_condition_id> true_eocs = load_eoc_vector( jo, "true_eocs", src );
    std::vector<effect_on_condition_id> false_eocs = load_eoc_vector( jo, "false_eocs", src );

    return [dov_min_radius, dov_max_radius, var_name, outdoor_only, passable_only, target_params,
                            is_npc, type, dov_x_adjust, dov_y_adjust, dov_z_adjust, z_override, true_eocs, false_eocs,
                    search_target, search_type, dov_target_min_radius, dov_target_max_radius]( dialogue & d ) {
        talker *target = d.actor( is_npc );
        tripoint_abs_ms talker_pos = target->pos_abs();
        tripoint_abs_ms target_pos = talker_pos;
        if( target_params.has_value() ) {
            const tripoint_abs_omt omt_pos = mission_util::get_om_terrain_pos( target_params.value(), d );
            target_pos = tripoint_abs_ms( project_to<coords::ms>( omt_pos ).x(),
                                          project_to<coords::ms>( omt_pos ).y(),
                                          project_to<coords::ms>( omt_pos ).z() );
        }
        const tripoint_abs_ms abs_ms( target_pos );
        map *here_ptr = &get_map();
        std::unique_ptr<map> distant_map = std::make_unique<map>();
        if( !here_ptr->inbounds( abs_ms ) ) {
            distant_map->load( project_to<coords::sm>( abs_ms ), false );
            here_ptr = distant_map.get();
        }
        map &here = *here_ptr;
        if( search_target.has_value() ) {
            if( search_type.value() == "monster" && !here.inbounds( abs_ms ) ) {
                here.spawn_monsters( true, true );
            }
            int min_target_dist = dov_target_min_radius.evaluate( d );
            std::string cur_search_target = search_target.value().evaluate( d );
            bool found = false;
            tripoint_range<tripoint_bub_ms> points = here.points_in_radius( here.get_bub( abs_ms ),
                    size_t( dov_target_max_radius.evaluate( d ) ), size_t( 0 ) );
            for( const tripoint_bub_ms &search_loc : points ) {
                if( rl_dist( here.get_bub( talker_pos ), search_loc ) <= min_target_dist ) {
                    continue;
                }
                if( search_type.value() == "terrain" ) {
                    if( here.ter( search_loc ).id().c_str() == cur_search_target ) {
                        target_pos = here.get_abs( search_loc );
                        found = true;
                        break;
                    }
                } else if( search_type.value() == "furniture" ) {
                    const furn_str_id &fi = here.furn( search_loc ).id();
                    if( fi.c_str() == cur_search_target ||
                        ( !fi.is_null() && cur_search_target.empty() ) ) {
                        target_pos = here.get_abs( search_loc );
                        found = true;
                        break;
                    }
                } else if( search_type.value() == "field" ) {
                    field &fields_here = here.field_at( search_loc );
                    if( fields_here.find_field( field_type_id( cur_search_target ) ) || cur_search_target.empty() ) {
                        target_pos = here.get_abs( search_loc );
                        found = true;
                        break;
                    }
                } else if( search_type.value() == "trap" ) {
                    const trap &tr = here.tr_at( search_loc );
                    if( tr.id.c_str() == cur_search_target ||
                        ( !tr.is_null() &&
                          cur_search_target.empty() ) ) {
                        target_pos = here.get_abs( search_loc );
                        found = true;
                        break;
                    }
                } else if( search_type.value() == "monster" ) {
                    Creature *tmp_critter = get_creature_tracker().creature_at( here.get_abs( search_loc ) );
                    if( tmp_critter != nullptr && tmp_critter->is_monster() &&
                        ( tmp_critter->as_monster()->type->id.c_str() == cur_search_target ||
                          cur_search_target.empty() ) ) {
                        target_pos = here.get_abs( search_loc );
                        found = true;
                        g->despawn_nonlocal_monsters();
                        break;
                    }
                } else if( search_type.value() == "species" ) {
                    Creature *tmp_critter = get_creature_tracker().creature_at( here.get_abs( search_loc ) );
                    const species_id species_target( cur_search_target );
                    if( tmp_critter != nullptr && tmp_critter->is_monster() &&
                        ( tmp_critter->as_monster()->in_species( species_target ) ||
                          cur_search_target.empty() ) ) {
                        target_pos = here.get_abs( search_loc );
                        found = true;
                        g->despawn_nonlocal_monsters();
                        break;
                    }
                } else if( search_type.value() == "npc" ) {
                    for( shared_ptr_fast<npc> &person : overmap_buffer.get_npcs_near( project_to<coords::sm>( abs_ms ),
                            1 ) ) {
                        if( person->pos_bub() == search_loc && ( person->myclass.c_str() == cur_search_target ||
                                cur_search_target.empty() ) ) {
                            target_pos = here.get_abs( search_loc );
                            found = true;
                            break;
                        }
                    }
                } else if( search_type.value() == "zone" ) {
                    zone_manager &mgr = zone_manager::get_manager();
                    if( mgr.get_zone_at( here.get_abs( search_loc ), zone_type_id( cur_search_target ) ) ) {
                        target_pos = here.get_abs( search_loc );
                        found = true;
                        break;
                    }
                }
            }
            talker_pos = target_pos;
            if( search_type.value() == "monster" ) {
                g->despawn_nonlocal_monsters();
            }
            if( !found ) {
                run_eoc_vector( false_eocs, d );
                return;
            }
        }

        int max_radius = dov_max_radius.evaluate( d );
        if( max_radius > 0 ) {
            bool found = false;
            int min_radius = dov_min_radius.evaluate( d );
            for( int attempts = 0; attempts < 25; attempts++ ) {
                target_pos = talker_pos + tripoint_rel_ms( rng( -max_radius, max_radius ), rng( -max_radius,
                             max_radius ),
                             0 );
                if( ( !outdoor_only || here.is_outside( here.get_bub( target_pos ) ) ) &&
                    ( !passable_only || here.passable_through( here.get_bub( target_pos ) ) ) &&
                    rl_dist( target_pos, talker_pos ) >= min_radius ) {
                    found = true;
                    break;
                }
            }
            if( !found ) {
                run_eoc_vector( false_eocs, d );
                return;
            }
        }

        // move the found value by the adjusts
        target_pos = target_pos + tripoint( dov_x_adjust.evaluate( d ), dov_y_adjust.evaluate( d ), 0 );

        if( z_override ) {
            target_pos = { target_pos.xy(),
                           dov_z_adjust.evaluate( d )
                         };
        } else {
            target_pos = target_pos + tripoint( 0, 0,
                                                dov_z_adjust.evaluate( d ) );
        }
        write_var_value( type, var_name, &d, target_pos );
        run_eoc_vector( true_eocs, d );
    };
}

talk_effect_fun_t::func f_location_variable_adjust( const JsonObject &jo,
        std::string_view member, std::string_view )
{
    dbl_or_var dov_z_adjust = get_dbl_or_var( jo, "z_adjust", false, 0 );
    dbl_or_var dov_x_adjust = get_dbl_or_var( jo, "x_adjust", false, 0 );
    dbl_or_var dov_y_adjust = get_dbl_or_var( jo, "y_adjust", false, 0 );
    bool z_override = jo.get_bool( "z_override", false );
    bool overmap_tile = jo.get_bool( "overmap_tile", false );

    var_info input_var = read_var_info( jo.get_object( member ) );

    std::optional<var_info> output_var;
    if( jo.has_member( "output_var" ) ) {
        output_var = read_var_info( jo.get_object( "output_var" ) );
    }
    return [input_var, dov_x_adjust, dov_y_adjust, dov_z_adjust, z_override,
               output_var, overmap_tile ]( dialogue & d ) {
        tripoint_abs_ms target_pos = read_var_value( input_var, d ).tripoint();

        if( overmap_tile ) {
            target_pos = target_pos + tripoint( dov_x_adjust.evaluate( d ) * coords::map_squares_per(
                                                    coords::omt ), dov_y_adjust.evaluate( d ) * coords::map_squares_per( coords::omt ), 0 );
        } else {
            target_pos = target_pos + tripoint( dov_x_adjust.evaluate( d ), dov_y_adjust.evaluate( d ), 0 );
        }

        if( z_override ) {
            target_pos = { target_pos.xy(), dov_z_adjust.evaluate( d ) };
        } else {
            target_pos = target_pos + tripoint( 0, 0, dov_z_adjust.evaluate( d ) );
        }
        if( output_var.has_value() ) {
            write_var_value( output_var.value().type, output_var.value().name, &d, target_pos );
        } else {
            write_var_value( input_var.type, input_var.name,   &d, target_pos );
        }
    };
}

talk_effect_fun_t::func f_transform_radius( const JsonObject &jo, std::string_view member,
        std::string_view, bool is_npc )
{
    str_or_var transform = get_str_or_var( jo.get_member( "ter_furn_transform" ),
                                           "ter_furn_transform", true );
    dbl_or_var dov = get_dbl_or_var( jo, member );
    duration_or_var dov_time_in_future = get_duration_or_var( jo, "time_in_future", false,
                                         0_seconds );
    std::optional<var_info> target_var;
    if( jo.has_member( "target_var" ) ) {
        target_var = read_var_info( jo.get_object( "target_var" ) );
    }
    str_or_var key;
    if( jo.has_member( "key" ) ) {
        key = get_str_or_var( jo.get_member( "key" ), "key", false, "" );
    } else {
        key.str_val = "";
    }
    return [dov, transform, target_var, dov_time_in_future, key, is_npc]( dialogue & d ) {
        tripoint_abs_ms target_pos = d.actor( is_npc )->pos_abs();
        if( target_var.has_value() ) {
            target_pos = read_var_value( *target_var, d ).tripoint();
        } else {
            target_pos = d.actor( is_npc )->pos_abs();
        }

        int radius = dov.evaluate( d );
        time_duration future = dov_time_in_future.evaluate( d );
        if( future > 0_seconds ) {
            get_timed_events().add( timed_event_type::TRANSFORM_RADIUS,
                                    calendar::turn + future + 1_seconds,
                                    //Timed events happen before the player turn and eocs are during so we add a second here to sync them up using the same variable
                                    -1, target_pos, radius, transform.evaluate( d ), key.evaluate( d ) );
        } else {
            map &bubble_map = reality_bubble();
            // Use the main map when possible to reduce performance overhead.
            if( bubble_map.inbounds( target_pos - point{ radius, radius} ) &&
                bubble_map.inbounds( target_pos + point{ radius, radius} ) ) {
                bubble_map.transform_radius( ter_furn_transform_id( transform.evaluate( d ) ), radius, target_pos );
            } else {
                map tm;
                tm.load( project_to<coords::sm>( target_pos - point{ radius, radius} ), false );
                tm.transform_radius( ter_furn_transform_id( transform.evaluate( d ) ), radius, target_pos );
            }

        }
    };
}

talk_effect_fun_t::func f_explosion( const JsonObject &jo, std::string_view member,
                                     std::string_view, bool is_npc )
{
    map &here = get_map();

    dbl_or_var dov_power;
    dbl_or_var dov_distance_factor;
    dbl_or_var dov_max_noise;
    bool fire;
    dbl_or_var dov_shrapnel_casing_mass = dbl_or_var( 0 );
    dbl_or_var dov_shrapnel_fragment_mass = dbl_or_var( 0.005f );
    dbl_or_var dov_shrapnel_recovery = dbl_or_var( 0 );
    str_or_var dov_shrapnel_drop = str_or_var( "null" );

    std::optional<var_info> target_var;
    if( jo.has_member( "target_var" ) ) {
        target_var = read_var_info( jo.get_object( "target_var" ) );
    }

    JsonObject jo_explosion = jo.get_object( member );
    dov_power = get_dbl_or_var( jo_explosion, "power", false, 0 );
    dov_distance_factor = get_dbl_or_var( jo_explosion, "distance_factor", false, 0.75f );
    dov_max_noise = get_dbl_or_var( jo_explosion, "max_noise", false, 90000000 );
    fire = jo_explosion.get_bool( "fire", false );
    if( jo_explosion.has_int( "shrapnel" ) ) {
        dov_shrapnel_casing_mass = get_dbl_or_var( jo_explosion, "casing_mass", true );
    } else if( jo.has_object( "shrapnel" ) ) {
        JsonObject jo_shr = jo_explosion.get_object( "shrapnel" );
        dov_shrapnel_casing_mass = get_dbl_or_var( jo_shr, "casing_mass", true );
        dov_shrapnel_fragment_mass = get_dbl_or_var( jo_shr, "fragment_mass", false, 0.08 );
        dov_shrapnel_recovery = get_dbl_or_var( jo_shr, "recovery", false, 0 );
        dov_shrapnel_drop = get_str_or_var( jo_shr.get_member( "drop" ), "drop", false, "null" );
    }

    bool emp_blast = jo.get_bool( "emp_blast", false );
    bool scrambler_blast = jo.get_bool( "scrambler_blast", false );

    return [target_var, dov_power, dov_distance_factor, dov_max_noise, fire, dov_shrapnel_casing_mass,
                        dov_shrapnel_fragment_mass, dov_shrapnel_recovery, dov_shrapnel_drop, emp_blast, scrambler_blast,
                is_npc, &here]( dialogue const & d ) {
        tripoint_bub_ms target_pos;
        if( target_var.has_value() ) {
            tripoint_abs_ms abs_ms = read_var_value( *target_var, d ).tripoint();
            target_pos = here.get_bub( abs_ms );
        } else {
            target_pos = d.actor( is_npc )->pos_bub( here );
        }
        Creature &guy = *d.actor( is_npc )->get_creature();

        explosion_data expl_data;
        expl_data.power = dov_power.evaluate( d );
        expl_data.distance_factor = dov_distance_factor.evaluate( d );
        expl_data.max_noise = dov_max_noise.evaluate( d );
        expl_data.fire = fire;
        expl_data.shrapnel.casing_mass = dov_shrapnel_casing_mass.evaluate( d );
        expl_data.shrapnel.fragment_mass = dov_shrapnel_fragment_mass.evaluate( d );
        expl_data.shrapnel.recovery = dov_shrapnel_recovery.evaluate( d );
        expl_data.shrapnel.drop = itype_id( dov_shrapnel_drop.evaluate( d ) );

        explosion_handler::explosion( &guy, target_pos, expl_data );

        if( emp_blast ) {
            explosion_handler::emp_blast( target_pos );
        }
        if( scrambler_blast ) {
            explosion_handler::scrambler_blast( target_pos );
        }
    };
}

talk_effect_fun_t::func f_query_tile( const JsonObject &jo, std::string_view member,
                                      std::string_view, bool is_npc )
{
    std::string type = jo.get_string( member.data() );
    var_info target_var = read_var_info( jo.get_object( "target_var" ) );
    std::string message;
    if( jo.has_member( "message" ) ) {
        message = jo.get_string( "message" );
    }
    dbl_or_var range = get_dbl_or_var( jo, "range", false, 0 );
    bool z_level = jo.get_bool( "z_level", false );
    std::optional<var_info> center_var;
    if( jo.has_member( "center_var" ) ) {
        center_var = read_var_info( jo.get_object( "center_var" ) );
    }
    return [type, target_var, message, range, z_level, center_var, is_npc]( dialogue & d ) {
        map &here = get_map();
        std::optional<tripoint_bub_ms> loc;
        Character *ch = d.actor( is_npc )->get_character();
        tripoint_bub_ms center;
        if( center_var.has_value() ) {
            tripoint_abs_ms abs_ms = read_var_value( *center_var, d ).tripoint();
            center = here.get_bub( abs_ms );
        } else {
            center = d.actor( is_npc )->pos_bub( here );
        }

        if( type != "line_of_sight" && range.evaluate( d ) != 0 ) {
            debugmsg( "Effect has range, but uses type \"%s\".  %s", type, d.get_callstack() );
        }

        if( ch && ch->as_avatar() ) {
            if( type == "anywhere" ) {
                if( !message.empty() ) {
                    static_popup popup;
                    popup.on_top( true );
                    popup.message( "%s", message );
                }
                const look_around_params looka_params = { true, center, center, false, true, true, z_level };
                loc = g->look_around( looka_params ).position;
            } else if( type == "line_of_sight" ) {
                if( !message.empty() ) {
                    static_popup popup;
                    popup.on_top( true );
                    popup.message( "%s", message );
                }
                avatar dummy;
                dummy.set_pos_abs_only( get_avatar().pos_abs() );
                target_handler::trajectory traj = target_handler::mode_select_only( dummy, range.evaluate( d ) );
                if( !traj.empty() ) {
                    loc = traj.back();
                }
            } else {
                debugmsg( string_format( "Invalid selection type: %s", type ) );
            }

        }
        if( loc.has_value() ) {
            tripoint_abs_ms pos_global = here.get_abs( *loc );
            write_var_value( target_var.type, target_var.name, &d, pos_global );
        }
        return loc.has_value();
    };
}

talk_effect_fun_t::func f_query_omt( const JsonObject &jo, std::string_view member,
                                     std::string_view, bool is_npc )
{
    std::optional<var_info> output_var;
    if( jo.has_member( "output_var" ) ) {
        output_var = read_var_info( jo.get_object( "output_var" ) );
    }

    var_info var = read_var_info( jo.get_object( member ) );

    std::optional<var_info> target_var;
    if( jo.has_member( "target_var" ) ) {
        target_var = read_var_info( jo.get_object( "target_var" ) );
    }

    translation_or_var message = get_translation_or_var( jo.get_member( "message" ), "message", true );
    dbl_or_var distance_limit = get_dbl_or_var( jo, "distance_limit", false, INT_MAX );
    dbl_or_var spread = get_dbl_or_var( jo, "spread", false, 1.0 );

    return [message, var, spread, distance_limit, target_var, is_npc]( dialogue & d ) {

        Character const *ch = d.const_actor( is_npc )->get_const_character();
        if( ch && ch->as_avatar() ) {

            tripoint_abs_omt target_pos = d.actor( is_npc )->pos_abs_omt();
            if( target_var.has_value() ) {
                tripoint_abs_ms abs_ms = read_var_value( *target_var, d ).tripoint();
                target_pos = project_to<coords::omt>( abs_ms );
            }
            int distance = distance_limit.evaluate( d );
            bool is_distance_set = distance != INT_MAX;
            if( is_distance_set ) {
                ui::omap::range_mark( target_pos, distance );
            }
            tripoint_abs_omt pick =
                ui::omap::choose_point( message.evaluate( d ), target_pos, false,
                                        distance );
            if( is_distance_set ) {
                ui::omap::range_mark( target_pos, distance, false );
            }
            if( pick != tripoint_abs_omt::invalid ) {
                tripoint_abs_ms abs_pos_ms = project_to<coords::ms>( pick );
                // aim at the center of OMT
                abs_pos_ms.x() += rng_float( 12 - spread.evaluate( d ), 12 + spread.evaluate( d ) );
                abs_pos_ms.y() += rng_float( 12 - spread.evaluate( d ), 12 + spread.evaluate( d ) );
                write_var_value( var.type, var.name, &d, abs_pos_ms );
                return;
            }
            return;
        }
        return;
    };
}

talk_effect_fun_t::func f_choose_adjacent_highlight( const JsonObject &jo, std::string_view member,
        std::string_view src, bool is_npc )
{
    map &here = get_map();

    var_info output_var = read_var_info( jo.get_object( member ) );

    std::optional<var_info> target_var;
    if( jo.has_member( "target_var" ) ) {
        target_var = read_var_info( jo.get_object( "target_var" ) );
    }

    // i hate get_translation_or_var() `required` var do not work
    translation_or_var message;
    if( jo.has_member( "message" ) ) {
        message = get_translation_or_var( jo.get_member( "message" ), "message", true );
    } else {
        message.str_val = translation();
    }

    translation_or_var failure_message;
    if( jo.has_member( "failure_message" ) ) {
        failure_message = get_translation_or_var( jo.get_member( "failure_message" ), "failure_message",
                          true );
    } else {
        failure_message.str_val = translation();
    }

    bool allow_vertical = jo.get_bool( "allow_vertical", false );
    bool allow_autoselect = jo.get_bool( "allow_autoselect", true );

    std::vector<effect_on_condition_id> false_eocs = load_eoc_vector( jo, "false_eocs", src );

    std::function<bool( const_dialogue const & )> cond;
    read_condition( jo, "condition", cond, true );

    return [output_var, target_var, message, failure_message, allow_vertical, allow_autoselect, cond,
                false_eocs, is_npc, &here]( dialogue & d ) {
        tripoint_bub_ms target_pos;
        if( target_var.has_value() ) {
            tripoint_abs_ms abs_ms = read_var_value( *target_var, d ).tripoint();
            target_pos = here.get_bub( abs_ms );
        } else {
            target_pos = d.actor( is_npc )->pos_bub( here );
        }

        const std::function<bool( const tripoint_bub_ms & )> f = [cond, &d, &here](
        const tripoint_bub_ms & pnt ) {
            write_var_value( var_type::context, "loc", &d, here.get_abs( pnt ) );
            return cond( d );
        };

        std::optional<tripoint_bub_ms> picked_coord = choose_adjacent_highlight( here, target_pos,
                message.evaluate( d ), failure_message.evaluate( d ), f, allow_vertical, allow_autoselect );

        if( picked_coord.has_value() ) {
            write_var_value( output_var.type, output_var.name, &d,
                             here.get_abs( picked_coord.value() ) );
        } else {
            run_eoc_vector( false_eocs, d );
        }
    };
}

talk_effect_fun_t::func f_mirror_coordinates( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    // remove it once we get proper coordinate operations in math
    var_info center_var;
    if( jo.has_member( "center_var" ) ) {
        center_var = read_var_info( jo.get_object( "center_var" ) );
    }
    var_info relative_var;
    if( jo.has_member( "relative_var" ) ) {
        relative_var = read_var_info( jo.get_object( "relative_var" ) );
    }
    var_info output_var;
    if( jo.has_member( member ) ) {
        output_var = read_var_info( jo.get_object( member ) );
    }
    return [center_var, relative_var, output_var]( dialogue & d ) {
        tripoint_abs_ms const center = read_var_value( center_var, d ).tripoint();
        tripoint_abs_ms const relative = read_var_value( relative_var, d ).tripoint();

        tripoint_abs_ms const mirrored( center.x() * 2 - relative.x(),
                                        center.y() * 2 - relative.y(),
                                        center.z() * 2 - relative.z() );

        write_var_value( output_var.type, output_var.name, &d, mirrored );

    };
}

talk_effect_fun_t::func f_transform_line( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    str_or_var transform = get_str_or_var( jo.get_member( member ), member, true );
    var_info first = read_var_info( jo.get_object( "first" ) );
    var_info second = read_var_info( jo.get_object( "second" ) );

    return [transform, first, second]( dialogue const & d ) {
        tripoint_abs_ms const t_first = read_var_value( first, d ).tripoint();
        tripoint_abs_ms const t_second = read_var_value( second, d ).tripoint();
        tripoint_abs_ms const orig = coord_min( t_first, t_second );
        map tm;
        tm.load( project_to<coords::sm>( orig ), false );
        tm.transform_line( ter_furn_transform_id( transform.evaluate( d ) ), t_first, t_second );
    };
}

talk_effect_fun_t::func f_place_override( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    translation_or_var new_place = get_translation_or_var( jo.get_member( member ), member );
    duration_or_var dov_length = get_duration_or_var( jo, "length", true );
    str_or_var key;
    if( jo.has_member( "key" ) ) {
        key = get_str_or_var( jo.get_member( "key" ), "key", false, "" );
    } else {
        key.str_val = "";
    }
    return [new_place, dov_length, key]( dialogue & d ) {
        get_timed_events().add( timed_event_type::OVERRIDE_PLACE,
                                calendar::turn + dov_length.evaluate( d ) + 1_seconds,
                                //Timed events happen before the player turn and eocs are during so we add a second here to sync them up using the same variable
                                -1, tripoint_abs_ms::zero, -1, new_place.evaluate( d ), key.evaluate( d ) );
    };
}

talk_effect_fun_t::func f_mapgen_update( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    mission_target_params target_params = mission_util::parse_mission_om_target( jo );
    std::vector<str_or_var> update_ids;
    duration_or_var dov_time_in_future = get_duration_or_var( jo, "time_in_future", false,
                                         0_seconds );
    if( jo.has_string( member ) ) {
        update_ids.emplace_back( get_str_or_var( jo.get_member( member ), member ) );
    } else if( jo.has_array( member ) ) {
        for( JsonValue jv : jo.get_array( member ) ) {
            update_ids.emplace_back( get_str_or_var( jv, member ) );
        }
    }
    std::optional<var_info> target_var;
    if( jo.has_member( "target_var" ) ) {
        target_var = read_var_info( jo.get_object( "target_var" ) );
    }
    str_or_var key;
    if( jo.has_member( "key" ) ) {
        key = get_str_or_var( jo.get_member( "key" ), "key", false, "" );
    } else {
        key.str_val = "";
    }
    return [target_params, update_ids, target_var, dov_time_in_future, key]( dialogue & d ) {
        tripoint_abs_omt omt_pos;
        if( target_var.has_value() ) {
            const tripoint_abs_ms abs_ms = read_var_value( *target_var, d ).tripoint();
            omt_pos = project_to<coords::omt>( abs_ms );
        } else {
            mission_target_params update_params = target_params;
            if( d.has_beta ) {
                update_params.guy = d.actor( true )->get_npc();
            }
            omt_pos = mission_util::get_om_terrain_pos( update_params, d );
        }
        time_duration future = dov_time_in_future.evaluate( d );
        if( future > 0_seconds ) {
            time_point tif = calendar::turn + future + 1_seconds;
            //Timed events happen before the player turn and eocs are during so we add a second here to sync them up using the same variable
            for( const str_or_var &mapgen_update_id : update_ids ) {
                get_timed_events().add( timed_event_type::UPDATE_MAPGEN, tif, -1, project_to<coords::ms>( omt_pos ),
                                        0, mapgen_update_id.evaluate( d ), key.evaluate( d ) );
            }

        } else {
            for( const str_or_var &mapgen_update_id : update_ids ) {
                run_mapgen_update_func( update_mapgen_id( mapgen_update_id.evaluate( d ) ), omt_pos, {},
                                        d.actor( d.has_beta )->selected_mission() );
                set_queued_points();
            }
            reality_bubble().invalidate_map_cache( omt_pos.z() );
        }
    };
}

talk_effect_fun_t::func f_alter_timed_events( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    str_or_var key = get_str_or_var( jo.get_member( member ), member, true );
    duration_or_var time_in_future = get_duration_or_var( jo, "time_in_future", false,
                                     0_seconds );
    return [key, time_in_future]( dialogue & d ) {
        get_timed_events().set_all( key.evaluate( d ), time_in_future.evaluate( d ) );
    };
}

talk_effect_fun_t::func f_revert_location( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    duration_or_var dov_time_in_future = get_duration_or_var( jo, "time_in_future", true );
    str_or_var key;
    if( jo.has_member( "key" ) ) {
        key = get_str_or_var( jo.get_member( "key" ), "key", false, "" );
    } else {
        key.str_val = "";
    }
    var_info target_var = read_var_info( jo.get_object( member ) );
    return[target_var, dov_time_in_future, key]( dialogue & d ) {
        const tripoint_abs_ms abs_ms = read_var_value( target_var, d ).tripoint();
        tripoint_abs_omt omt_pos = project_to<coords::omt>( abs_ms );
        time_point tif = calendar::turn + dov_time_in_future.evaluate( d ) + 1_seconds;
        // Timed events happen before the player turn and eocs are during so we add a second here to sync them up using the same variable
        // maptile is 4 submaps so queue up 4 submap reverts
        const tripoint_abs_sm revert_sm_base = project_to<coords::sm>( omt_pos );

        if( !MAPBUFFER.submap_exists( revert_sm_base ) ) {
            tinymap tm;
            // This creates the submaps if they didn't already exist.
            // Note that all four submaps are loaded/created by this
            // call, so the submap lookup can fail at most once.
            tm.load( omt_pos, true );
        }
        for( int x = 0; x < 2; x++ ) {
            for( int y = 0; y < 2; y++ ) {
                const tripoint_abs_sm revert_sm = revert_sm_base + point( x, y );
                submap *sm = MAPBUFFER.lookup_submap( revert_sm );
                get_timed_events().add( timed_event_type::REVERT_SUBMAP, tif, -1,
                                        project_to<coords::ms>( revert_sm ), 0, "",
                                        sm->get_revert_submap(), key.evaluate( d ) );
            }
        }

        reality_bubble().invalidate_map_cache( omt_pos.z() );
    };
}

talk_effect_fun_t::func f_copy_location( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    duration_or_var dov_time_in_future = get_duration_or_var( jo, "time_in_future", true );
    str_or_var key;
    if( jo.has_member( "key" ) ) {
        key = get_str_or_var( jo.get_member( "key" ), "key", false, "" );
    } else {
        key.str_val = "";
    }
    var_info new_loc = read_var_info( jo.get_object( "new_loc" ) );
    var_info target_var = read_var_info( jo.get_object( member ) );
    return[target_var, new_loc, dov_time_in_future, key]( dialogue & d ) {
        const tripoint_abs_ms abs_ms = read_var_value( target_var, d ).tripoint();
        const tripoint_abs_ms abs_ms_new = read_var_value( new_loc, d ).tripoint();
        tripoint_abs_omt omt_pos = project_to<coords::omt>( abs_ms );
        tripoint_abs_omt omt_pos_new = project_to<coords::omt>( abs_ms_new );

        time_point tif = calendar::turn + dov_time_in_future.evaluate( d ) + 1_seconds;
        // Timed events happen before the player turn and eocs are during so we add a second here to sync them up using the same variable
        // maptile is 4 submaps so queue up 4 submap reverts
        const tripoint_abs_sm revert_sm_base = project_to<coords::sm>( omt_pos );
        const tripoint_abs_sm new_sm_base = project_to<coords::sm>( omt_pos_new );
        if( !MAPBUFFER.submap_exists( new_sm_base ) ) {
            tinymap tm;
            // This creates the submaps if they didn't already exist.
            // Note that all four submaps are loaded/created by this
            // call, so the submap lookup can fail at most once.
            tm.load( omt_pos_new, true );
        }
        for( int x = 0; x < 2; x++ ) {
            for( int y = 0; y < 2; y++ ) {
                const tripoint_abs_sm new_sm = new_sm_base + point( x, y );

                const tripoint_abs_sm revert_sm = revert_sm_base + point( x, y );
                submap *sm = MAPBUFFER.lookup_submap( revert_sm );
                get_timed_events().add( timed_event_type::REVERT_SUBMAP, tif, -1,
                                        project_to<coords::ms>( new_sm ), 0, "",
                                        sm->get_revert_submap(), key.evaluate( d ) );
            }
        }
        // We need to copy the translocator to target omt pos if it exists
        avatar &player_character = get_avatar();
        player_character.translocators.copy_translocator( omt_pos, omt_pos_new );
        reality_bubble().invalidate_map_cache( omt_pos_new.z() );
    };
}

talk_effect_fun_t::func f_npc_goal( const JsonObject &jo, std::string_view member,
                                    std::string_view src, bool is_npc )
{
    mission_target_params dest_params = mission_util::parse_mission_om_target( jo.get_object(
                                            member ) );
    std::vector<effect_on_condition_id> true_eocs = load_eoc_vector( jo, "true_eocs", src );
    std::vector<effect_on_condition_id> false_eocs = load_eoc_vector( jo, "false_eocs", src );
    return [dest_params, true_eocs, false_eocs, is_npc]( dialogue & d ) {
        npc *guy = d.actor( is_npc )->get_npc();
        if( guy ) {
            tripoint_abs_omt destination = mission_util::get_om_terrain_pos( dest_params, d );
            guy->goal = destination;
            guy->omt_path = overmap_buffer.get_travel_path( guy->pos_abs_omt(), guy->goal,
                            overmap_path_params::for_npc() ).points;
            if( destination == tripoint_abs_omt() || destination.is_invalid() ||
                guy->omt_path.empty() ) {
                guy->goal = npc::no_goal_point;
                guy->omt_path.clear();
                run_eoc_vector( false_eocs, d );
                return;
            }
            guy->set_mission( NPC_MISSION_TRAVELLING );
            guy->guard_pos = std::nullopt;
            guy->set_attitude( NPCATT_NULL );
            run_eoc_vector( true_eocs, d );
            return;
        }
        run_eoc_vector( false_eocs, d );
    };
}

talk_effect_fun_t::func f_guard_pos( const JsonObject &jo, std::string_view member,
                                     std::string_view, bool is_npc )
{
    var_info target_var = read_var_info( jo.get_object( member ) );
    bool unique_id = jo.get_bool( "unique_id", false );
    return [target_var, unique_id, is_npc]( dialogue const & d ) {
        npc *guy = d.actor( is_npc )->get_npc();
        if( guy ) {
            var_info cur_var = target_var;
            if( unique_id ) {
                cur_var.name.insert( 0, guy->get_unique_id() );
            }
            tripoint_abs_ms target_location = read_var_value( cur_var, d ).tripoint();
            guy->set_guard_pos( target_location );
        }
    };
}

talk_effect_fun_t::func f_bulk_trade_accept( const JsonObject &jo, std::string_view member,
        std::string_view, bool is_npc )
{
    dbl_or_var dov_quantity;
    if( jo.has_member( member ) ) {
        dov_quantity = get_dbl_or_var( jo, member, false, -1 );
    } else {
        dov_quantity.min.dbl_val = -1;
    }

    bool is_trade = member == "u_bulk_trade_accept" || member == "npc_bulk_trade_accept";

    return [is_trade, is_npc, dov_quantity]( dialogue & d ) {
        talker *seller = d.actor( is_npc );
        talker *buyer = d.actor( !is_npc );
        itype_id traded_itype_id = d.cur_item;
        int number_to_transfer = dov_quantity.evaluate( d );

        // Use a set! No duplicates! Duplicate pointers will be bad(crash) when we try to remove the item later.
        std::set<item *> items_to_transfer;

        seller->get_character()->visit_items( [&]( item * visited, item * parent ) {
            if( visited->typeId() == traded_itype_id ) {
                if( parent && ( parent->all_pockets_sealed() || visited->made_of( phase_id::LIQUID ) ||
                                parent->has_flag( json_flag_NO_UNLOAD ) ) ) {
                    items_to_transfer.emplace( parent );
                } else {
                    items_to_transfer.emplace( visited );
                }
            }
            return VisitResponse::NEXT;
        } );

        if( seller->get_character()->is_avatar() ) {
            std::string warning = _( "Really continue?  You will hand over the following items:" );
            int num_warnings = 0;
            for( item *checked_item : items_to_transfer ) {
                warning += "\n" + checked_item->tname();
                num_warnings++;
                if( !is_trade && num_warnings >= number_to_transfer ) {
                    break; // bulk donate has a variable number to transfer but bulk trade always takes everything
                }
            }
            if( !query_yn( warning ) ) {
                return;
            }
        }

        if( is_trade ) {

            const int npc_debt = d.actor( true )->debt();
            int price = total_price( *seller, traded_itype_id ) * ( is_npc ? -1 : 1 ) + npc_debt;
            if( d.actor( true )->get_faction() && d.actor( true )->get_faction()->currency.is_empty() ) {
                debugmsg( "%s has no faction currency to pay with in bulk_trade_accept!",
                          d.actor( true )->disp_name() );
                return; // Fatal, no reasonable way to recover.
            }

            // This can be very confusing, so for the benefit of future contributors I have elected to make the variable names
            // terribly verbose.
            const itype_id &currency_type = d.actor( true )->get_faction()->currency;
            item one_currency_unit( currency_type );
            const int int_value_of_one_currency_unit = d.actor( true )->value( one_currency_unit );
            if( int_value_of_one_currency_unit <= 0 ) {
                debugmsg( "%s pays in bulk_trade_accept with faction currency worth %d!",
                          d.actor( true )->disp_name(), int_value_of_one_currency_unit );
                return; // Fatal, no reasonable way to recover.
            }

            int num_transferred_currency_units = price / int_value_of_one_currency_unit;
            if( is_npc ) {
                num_transferred_currency_units = std::min( num_transferred_currency_units,
                                                 buyer->charges_of( currency_type ) );
                buyer->use_charges( currency_type, num_transferred_currency_units );
            } else {

                if( num_transferred_currency_units == 1 ) {
                    //~ %1%s is the NPC name, %2$s is an item
                    popup( _( "%1$s gives you a %2$s." ), buyer->disp_name(),
                           one_currency_unit.tname() );
                } else if( num_transferred_currency_units > 1 ) {
                    //~ %1%s is the NPC name, %2$d is a number of items, %3$s are items
                    popup( _( "%1$s gives you %2$d %3$s." ), buyer->disp_name(), num_transferred_currency_units,
                           one_currency_unit.tname() );
                }

            }

            // Currency is actually transferred
            for( int i = 0; i < num_transferred_currency_units; i++ ) {
                seller->i_add( one_currency_unit );
                price -= int_value_of_one_currency_unit;
            }

            // Tally up debts
            d.actor( true )->add_debt( -npc_debt );
            d.actor( true )->add_debt( price );

            // Now let's actually transfer the items!
            for( item *transferred : items_to_transfer ) {
                item transfer_copy( *transferred );
                buyer->i_add_or_drop( transfer_copy );

                auto remove_items_filter = [&]( const item & it ) {
                    return &it == const_cast<const item *>( transferred );
                };

                seller->remove_items_with( remove_items_filter );
            }

            // 埋点 B2：is_npc 分支中 buyer 是玩家（d.actor(false)），use_charges 扣的是玩家的
            // 货币；金额 = 实际转移的货币单位数 × 每单位价值（美分）。玩家卖货给 NPC 时
            // 玩家没有货币支出，记 0（只标「交易后」，不追加金额短语）。
            int player_spent_cents = 0;
            if( is_npc ) {
                player_spent_cents = num_transferred_currency_units * int_value_of_one_currency_unit;
                if( player_spent_cents < 0 ) {
                    player_spent_cents = 0;
                }
            }
            npc *who = d.actor( true )->get_npc();
            if( who == nullptr ) {
                who = d.actor( false )->get_npc();
            }
            if( who != nullptr ) {
                ai_note_social( *who, ai_social_kind::trade, player_spent_cents );
            }

        } else { // u_bulk_donate

            int number_transferred = 0;
            for( item *transferred : items_to_transfer ) {
                item transfer_copy( *transferred );
                buyer->i_add_or_drop( transfer_copy );

                // Count now, while the item still exists
                if( transferred->typeId() != traded_itype_id ) {
                    // Container traded over
                    if( item( traded_itype_id ).count_by_charges() ) {
                        number_transferred += transferred->charges_of( traded_itype_id );
                    } else {
                        number_transferred += transferred->amount_of( traded_itype_id );
                    }
                } else {
                    // Loose items traded over
                    if( transferred->count_by_charges() ) {
                        number_transferred += transferred->charges;
                    } else {
                        number_transferred++;
                    }
                }

                auto remove_items_filter = [&]( const item & it ) {
                    return &it == const_cast<const item *>( transferred );
                };

                seller->remove_items_with( remove_items_filter );

                if( number_transferred >= number_to_transfer ) {
                    return;
                }
            }

        }
    };
}

talk_effect_fun_t::func f_npc_gets_item( bool to_use )
{
    return [to_use]( dialogue const & d ) {
        d.reason = d.actor( true )->give_item_to( to_use );
    };
}

talk_effect_fun_t::func f_add_mission( const JsonObject &jo, std::string_view member,
                                       std::string_view )
{
    str_or_var mission_id = get_str_or_var( jo.get_member( member ), member, true );
    return [mission_id]( dialogue const & d ) {
        d.actor( true )->add_mission( mission_type_id( mission_id.evaluate( d ) ) );
    };
}

talk_effect_fun_t::func f_u_buy_monster( const JsonObject &jo, std::string_view member,
        std::string_view src )
{
    str_or_var monster_type_id = get_str_or_var( jo.get_member( member ), member, true );
    dbl_or_var cost = get_dbl_or_var( jo, "cost", false, 0 );
    dbl_or_var count = get_dbl_or_var( jo, "count", false, 1 );
    const bool pacified = jo.get_bool( "pacified", false );
    translation_or_var name;
    if( jo.has_member( "name" ) ) {
        name = get_translation_or_var( jo.get_member( "name" ), "name", true );
    } else {
        name.str_val = translation();
    }
    std::vector<effect_on_condition_id> true_eocs = load_eoc_vector( jo, "true_eocs", src );
    std::vector<effect_on_condition_id> false_eocs = load_eoc_vector( jo, "false_eocs", src );
    return [monster_type_id, cost, count, pacified, name, true_eocs,
                     false_eocs]( dialogue & d ) {
        const mtype_id mtype( monster_type_id.evaluate( d ) );
        translation translated_name = no_translation( name.evaluate( d ) );
        if( d.actor( false )->buy_monster( *d.actor( true ), mtype, cost.evaluate( d ), count.evaluate( d ),
                                           pacified, translated_name ) ) {
            run_eoc_vector( true_eocs, d );
        } else {
            run_eoc_vector( false_eocs, d );
        }
    };
}


talk_effect_fun_t::func f_level_spell_class( const JsonObject &jo, std::string_view member,
        std::string_view, bool is_npc )
{
    str_or_var spell_class = get_str_or_var( jo.get_member( member ), member, true );
    dbl_or_var levels = get_dbl_or_var( jo, "levels", false, 1 );
    const bool random = jo.get_bool( "random", false );
    return [spell_class, levels, random, is_npc]( dialogue const & d ) {
        std::vector<spell_id> known_spells = d.actor( is_npc )->get_character()->magic->spells();
        std::vector<spell_id> valid_spells ;
        if( spell_class.evaluate( d ) == "all" ) {
            valid_spells = known_spells;
        } else {
            for( const spell_id &sp : known_spells ) {
                if( sp->spell_class == trait_id( spell_class.evaluate( d ) ) ) {
                    valid_spells.push_back( sp );
                }
            }
        }
        if( !valid_spells.empty() ) {
            if( random ) {
                std::shuffle( valid_spells.begin(), valid_spells.end(), rng_get_engine() );
                const spell_id improve = valid_spells.front();
                const int current_level = d.actor( is_npc )->get_spell_level( improve );
                d.actor( is_npc )->set_spell_level( improve, current_level + levels.evaluate( d ) );
            } else {
                for( const spell_id &improve : valid_spells ) {
                    const int current_level = d.actor( is_npc )->get_spell_level( improve );
                    d.actor( is_npc )->set_spell_level( improve, current_level + levels.evaluate( d ) );
                }
            }
        }
    };
}

talk_effect_fun_t::func f_learn_recipe( const JsonObject &jo, std::string_view member,
                                        std::string_view, bool is_npc )
{
    str_or_var learned_recipe_id = get_str_or_var( jo.get_member( member ), member, true );
    return [learned_recipe_id, is_npc]( dialogue const & d ) {
        const recipe_id &r = recipe_id( learned_recipe_id.evaluate( d ) );
        d.actor( is_npc )->learn_recipe( r );
    };
}

talk_effect_fun_t::func f_forget_recipe( const JsonObject &jo, std::string_view member,
        std::string_view, bool is_npc )
{
    const bool use_subcategory = jo.has_member( "subcategory" );
    const bool forgotten_recipe_is_category = jo.get_bool( "category", false ) || use_subcategory;
    str_or_var forgotten_recipe = get_str_or_var( jo.get_member( member ), member, true );
    std::optional<str_or_var> forgotten_recipe_subcategory = std::nullopt;
    if( use_subcategory ) {
        forgotten_recipe_subcategory = get_str_or_var( jo.get_member( "subcategory" ), "subcategory",
                                       true );
    }

    return [forgotten_recipe, forgotten_recipe_is_category, forgotten_recipe_subcategory,
                      is_npc]( dialogue const & d ) {
        if( forgotten_recipe_is_category ) {
            const recipe_subset &known_recipes = d.actor( is_npc )->get_character()->get_learned_recipes();
            const crafting_category_id category_to_use( forgotten_recipe.evaluate( d ) );
            const std::string subcategory_to_forget = !forgotten_recipe_subcategory ? "" :
                    forgotten_recipe_subcategory.value().evaluate( d );
            const std::vector<const recipe *> recipes_to_forget =
                recipes_from_cat( known_recipes, category_to_use, subcategory_to_forget ).first;
            for( const recipe *recipe_to_forget : recipes_to_forget ) {
                d.actor( is_npc )->forget_recipe( recipe_to_forget->ident() );
            }
        } else {
            const recipe_id &r = recipe_id( forgotten_recipe.evaluate( d ) );
            d.actor( is_npc )->forget_recipe( r );
        }
    };
}

talk_effect_fun_t::func f_turn_cost( const JsonObject &jo, std::string_view member,
                                     std::string_view )
{
    duration_or_var cost = get_duration_or_var( jo, member, true );
    return [cost]( dialogue & d ) {
        Character *target = d.actor( false )->get_character();
        if( target ) {
            target->mod_moves( -to_moves<int>( cost.evaluate( d ) ) );
        }
    };
}

talk_effect_fun_t::func f_npc_first_topic( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    str_or_var chat_topic = get_str_or_var( jo.get_member( member ), member, true );
    return [chat_topic]( dialogue const & d ) {
        d.actor( true )->set_first_topic( chat_topic.evaluate( d ) );
    };
}

talk_effect_fun_t::func f_message( const JsonObject &jo, std::string_view member,
                                   std::string_view, bool is_npc )
{
    const bool snippet = jo.get_bool( "snippet", false );
    str_or_var snip_id;
    translation_or_var message;
    if( snippet ) {
        snip_id = get_str_or_var( jo.get_member( member ), member );
    } else {
        message = get_translation_or_var( jo.get_member( member ), member );
    }
    const bool same_snippet = jo.get_bool( "same_snippet", false );
    const bool outdoor_only = jo.get_bool( "outdoor_only", false );
    const bool store_in_lore = jo.get_bool( "store_in_lore", false );
    const bool sound = jo.get_bool( "sound", false );
    const bool popup_msg = jo.get_bool( "popup", false );
    const bool popup_w_interrupt_query_msg = jo.get_bool( "popup_w_interrupt_query", false );
    const PopupFlags popup_flag = jo.has_member( "popup_flag" ) ?
                                  popup_flag_from_string( jo.get_string( "popup_flag" ) ) : PF_NONE;
    str_or_var interrupt_type;
    if( jo.has_member( "interrupt_type" ) ) {
        interrupt_type = get_str_or_var( jo.get_member( "interrupt_type" ), "interrupt_type", true );
    } else {
        interrupt_type.str_val = "default";
    }
    const bool global = member == "message";
    str_or_var type_string;
    if( jo.has_member( "type" ) ) {
        type_string = get_str_or_var( jo.get_member( "type" ), "type", true );
    } else {
        type_string.str_val = "neutral";
    }
    return [snip_id, message, outdoor_only, sound, snippet, same_snippet, type_string, popup_msg,
                     popup_w_interrupt_query_msg, popup_flag, interrupt_type, global, store_in_lore, is_npc]
    ( dialogue const & d ) {
        Character *target;
        if( global ) {
            target = &get_player_character();
        } else {
            target = d.actor( is_npc )->get_character();
        }
        if( !target || target->is_npc() ) {
            return;
        }
        game_message_type type = m_neutral;
        if( type_string.evaluate( d ) == "good" ) {
            type = m_good;
        } else if( type_string.evaluate( d ) == "neutral" ) {
            type = m_neutral;
        } else if( type_string.evaluate( d ) == "bad" ) {
            type = m_bad;
        } else if( type_string.evaluate( d ) == "mixed" ) {
            type = m_mixed;
        } else if( type_string.evaluate( d ) == "warning" ) {
            type = m_warning;
        } else if( type_string.evaluate( d ) == "info" ) {
            type = m_info;
        } else if( type_string.evaluate( d ) == "debug" ) {
            type = m_debug;
        } else if( type_string.evaluate( d ) == "headshot" ) {
            type = m_headshot;
        } else if( type_string.evaluate( d ) == "critical" ) {
            type = m_critical;
        } else if( type_string.evaluate( d ) == "grazing" ) {
            type = m_grazing;
        } else {
            debugmsg( "Invalid message type." );
        }
        std::string translated_message;
        std::string sid;
        if( snippet ) {
            if( same_snippet ) {
                talker *target_talker = d.actor( !is_npc );
                sid = target_talker->get_value( snip_id.evaluate( d ) + "_snippet_id" ).to_string();
                if( sid.empty() ) {
                    sid = SNIPPET.random_id_from_category( snip_id.evaluate( d ) ).c_str();
                    target_talker->set_value( snip_id.evaluate( d ) + "_snippet_id", sid );
                    if( store_in_lore ) {
                        target->as_avatar()->add_snippet( snippet_id( sid ) );
                    }
                }
                translated_message = SNIPPET.expand( SNIPPET.get_snippet_by_id( snippet_id( sid ) ).value_or(
                        translation() ).translated() );
            } else {
                if( store_in_lore ) {
                    sid = SNIPPET.random_id_from_category( snip_id.evaluate( d ) ).c_str();
                    target->as_avatar()->add_snippet( snippet_id( sid ) );
                    translated_message = SNIPPET.expand( SNIPPET.get_snippet_by_id( snippet_id( sid ) ).value_or(
                            translation() ).translated() );
                } else {
                    translated_message = SNIPPET.expand( SNIPPET.random_from_category( snip_id.evaluate( d ) ).value_or(
                            translation() ).translated() );
                }
            }
        } else {
            translated_message = message.evaluate( d );
        }
        std::unique_ptr<talker> default_talker = get_talker_for( get_player_character() );
        talker &alpha = d.has_alpha ? *d.actor( false ) : *default_talker;
        talker &beta = d.has_beta ? *d.actor( true ) : *default_talker;
        parse_tags( translated_message, alpha, beta, d );
        if( sound ) {
            bool display = false;
            map &here = get_map();
            if( !target->has_effect( effect_sleep ) && !target->is_deaf() ) {
                if( !outdoor_only || here.get_abs_sub().z() >= 0 ||
                    one_in( std::max( roll_remainder( 2.0f * here.get_abs_sub().z() / target->hearing_ability() ),
                                      1 ) ) ) {
                    display = true;
                }
            }
            if( !display ) {
                return;
            }
        }
        if( popup_msg ) {
            popup( translated_message, popup_flag );
            g->cancel_activity_or_ignore_query( distraction_type::eoc, "" );
        }
        if( popup_w_interrupt_query_msg ) {
            if( interrupt_type.evaluate( d ) == "portal_storm_popup" ) {
                g->portal_storm_query( distraction_type::portal_storm_popup,
                                       translated_message );
            } else if( interrupt_type.evaluate( d ) == "default" ) {
                debugmsg( "Interrupt query called in json without proper interrupt type." );
            }
            // Would probably need an else-if for every possible distraction type, like this:
            //else if (interrupt_type == "hostile_spotted_near"){
            //    g->cancel_activity_or_ignore_query(distraction_type::hostile_spotted_near, "sample message");
            //}
            // I leave this to contributors who might actually wish to implement such interrupts,
            // so as to not overcomplicate the code.
        } else {
            target->add_msg_if_player( type, translated_message );
        }

    };
}

talk_effect_fun_t::func f_assign_activity( const JsonObject &jo, std::string_view member,
        std::string_view, bool is_npc )
{
    duration_or_var dov = get_duration_or_var( jo, "duration", true );
    str_or_var act = get_str_or_var( jo.get_member( member ), member, true );
    return [is_npc, dov, act]( dialogue & d ) {
        Character *target = d.actor( is_npc )->get_character();
        if( target ) {
            target->assign_activity( activity_id( act.evaluate( d ) ), to_moves<int>( dov.evaluate( d ) ) );
        }
    };
}

talk_effect_fun_t::func f_add_wet( const JsonObject &jo, std::string_view member,
                                   std::string_view, bool is_npc )
{
    dbl_or_var dov = get_dbl_or_var( jo, member );
    return [is_npc, dov]( dialogue & d ) {
        Character *target = d.actor( is_npc )->get_character();
        if( target ) {
            wet_character( *target, dov.evaluate( d ) );
        }
    };
}

talk_effect_fun_t::func f_open_dialogue( const JsonObject &jo, std::string_view member,
        std::string_view src )
{
    std::vector<effect_on_condition_id> true_eocs;
    std::vector<effect_on_condition_id> false_eocs;
    str_or_var topic;
    bool has_member = false;
    if( jo.has_object( member ) ) {
        has_member = true;
        JsonObject innerJo = jo.get_object( member );
        true_eocs = load_eoc_vector( innerJo, "true_eocs", src );
        false_eocs = load_eoc_vector( innerJo, "false_eocs", src );
        topic = get_str_or_var( innerJo.get_member( "topic" ), "topic" );
    }
    return [true_eocs, false_eocs, topic, has_member]( dialogue const & d ) {
        std::string actual_topic;
        if( has_member ) {
            actual_topic = topic.evaluate( d );
        }
        if( !d.actor( false )->get_character()->is_avatar() ) { //only open a dialog if the avatar is alpha
            run_eoc_vector( false_eocs, d );
            return;
        } else if( !actual_topic.empty() ) {
            get_avatar().talk_to( get_talker_for( std::vector<std::string> { actual_topic } ), false, false,
                                  true );
        } else {
            get_avatar().talk_to( d.actor( true )->clone() );
        }
        run_eoc_vector( true_eocs, d );
    };
}

talk_effect_fun_t::func f_take_control( const JsonObject &jo, std::string_view,
                                        std::string_view src )
{
    std::vector<effect_on_condition_id> true_eocs = load_eoc_vector( jo, "true_eocs", src );
    std::vector<effect_on_condition_id> false_eocs = load_eoc_vector( jo, "false_eocs", src );
    return [true_eocs, false_eocs]( dialogue const & d ) {
        if( !d.actor( false )->get_character()->is_avatar() ) { //only take control if the avatar is alpha
            run_eoc_vector( false_eocs, d );
            return;
        } else if( d.actor( true )->get_npc() != nullptr ) {
            get_avatar().control_npc( *d.actor( true )->get_npc() );
        }
        run_eoc_vector( true_eocs, d );
    };
}

talk_effect_fun_t::func f_take_control_menu()
{
    return []( dialogue const &/* d */ ) {
        get_avatar().control_npc_menu();
    };
}

talk_effect_fun_t::func f_sound_effect( const JsonObject &jo, std::string_view member,
                                        std::string_view )
{
    str_or_var variant = get_str_or_var( jo.get_member( member ), member, true );
    str_or_var id = get_str_or_var( jo.get_member( "id" ), "id", true );
    const bool outdoor_event = jo.get_bool( "outdoor_event", false );
    dbl_or_var volume;
    if( jo.has_member( "volume" ) ) {
        volume = get_dbl_or_var( jo, "volume", false, -1 );
    } else {
        volume.min.dbl_val = -1;
    }
    return [variant, id, outdoor_event, volume]( dialogue & d ) {
        map &here = get_map();
        int local_volume = volume.evaluate( d );
        Character *target = &get_player_character(); //Only the player can hear sound effects.
        if( target && !target->has_effect( effect_sleep ) && !target->is_deaf() ) {
            if( !outdoor_event || here.get_abs_sub().z() >= 0 ) {
                if( local_volume == -1 ) {
                    local_volume = 80;
                }
                sfx::play_variant_sound( id.evaluate( d ), variant.evaluate( d ), local_volume,
                                         random_direction() );
            } else if( one_in( std::max( roll_remainder( 2.0f * here.get_abs_sub().z() /
                                         target->hearing_ability() ), 1 ) ) ) {
                if( local_volume == -1 ) {
                    local_volume = 80 * target->hearing_ability();
                }
                sfx::play_variant_sound( id.evaluate( d ), variant.evaluate( d ), local_volume,
                                         random_direction() );
            }
        }
    };
}

talk_effect_fun_t::func f_give_achievment( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    str_or_var achieve = get_str_or_var( jo.get_member( member ), member, true );
    return [achieve]( dialogue const & d ) {
        const achievement_id achievement_to_give( achieve.evaluate( d ) );
        // make sure the achievement is being tracked and that it is currently pending
        std::vector<const achievement *> all_achievements = get_achievements().valid_achievements();
        if( std::find_if( all_achievements.begin(),
        all_achievements.end(), [&achievement_to_give]( const achievement * ach ) {
        return ach->id == achievement_to_give;
    } ) != all_achievements.end() ) {
            if( get_achievements().is_completed( achievement_to_give ) == achievement_completion::pending ) {
                get_achievements().report_achievement( &achievement_to_give.obj(),
                                                       achievement_completion::completed );
            }
        }
    };
}

talk_effect_fun_t::func f_cast_spell( const JsonObject &jo, std::string_view member,
                                      std::string_view src, bool is_npc )
{
    std::vector<effect_on_condition_id> true_eocs = load_eoc_vector( jo, "true_eocs", src );
    std::vector<effect_on_condition_id> false_eocs = load_eoc_vector( jo, "false_eocs", src );
    bool targeted = jo.get_bool( "targeted", false );

    std::optional<var_info> loc_var;
    if( jo.has_object( "loc" ) ) {
        loc_var = read_var_info( jo.get_object( "loc" ) );
    }
    JsonObject spell_jo = jo.get_object( member );
    str_or_var id = get_str_or_var( spell_jo.get_member( "id" ), "id" );
    bool hit_self = spell_jo.get_bool( "hit_self", false );

    int trigger_once_in = spell_jo.get_int( "once_in", 1 );
    translation_or_var trigger_message;
    if( spell_jo.has_member( "message" ) ) {
        trigger_message = get_translation_or_var( spell_jo.get_member( "message" ), "message", true );
    } else {
        trigger_message.str_val = translation();
    }
    translation_or_var npc_trigger_message;
    if( spell_jo.has_member( "npc_message" ) ) {
        npc_trigger_message = get_translation_or_var( spell_jo.get_member( "npc_message" ), "npc_message",
                              true );
    } else {
        npc_trigger_message.str_val = translation();
    }

    dbl_or_var dov_max_level = get_dbl_or_var( spell_jo, "max_level", false, -1 );
    dbl_or_var level = get_dbl_or_var( spell_jo, "min_level", false );
    if( spell_jo.has_string( "level" ) ) {
        debugmsg( "level member for fake_spell was renamed to min_level.  id: %s",
                  id.str_val.value_or( "" ) );
    }

    return [is_npc, id, hit_self, dov_max_level, trigger_once_in, level, trigger_message,
                    npc_trigger_message, targeted, loc_var, true_eocs,
            false_eocs]( dialogue & d ) {
        std::optional<int> max_level;
        int max_level_int = dov_max_level.evaluate( d );
        if( max_level_int == -1 ) {
            max_level = std::nullopt;
        } else {
            max_level = max_level_int;
        }
        fake_spell fake( spell_id( id.evaluate( d ) ), hit_self, max_level );
        fake.trigger_once_in = trigger_once_in;
        fake.level = level.evaluate( d );
        fake.trigger_message = no_translation( trigger_message.evaluate( d ) );
        fake.npc_trigger_message = no_translation( npc_trigger_message.evaluate( d ) );
        Creature *caster = d.actor( is_npc )->get_creature();
        if( !caster ) {
            debugmsg( "No valid caster for spell.  %s", d.get_callstack() );
            run_eoc_vector( false_eocs, d );
            return;
        } else {
            if( !fake.is_valid() ) {
                debugmsg( "%s is not a valid spell.  %s", fake.id.c_str(), d.get_callstack() );
                run_eoc_vector( false_eocs, d );
                return;
            }
            spell sp = fake.get_spell( *caster, 0 );
            if( targeted ) {
                if( std::optional<tripoint_bub_ms> target = sp.select_target( caster ) ) {
                    sp.cast_all_effects( *caster, *target );
                    caster->add_msg_player_or_npc( fake.trigger_message, fake.npc_trigger_message );
                }
            } else {
                const tripoint_bub_ms target_pos = loc_var
                                                   ? get_map().get_bub( read_var_value( *loc_var, d ).tripoint() )
                                                   : caster->pos_bub();
                sp.cast_all_effects( *caster, target_pos );
                caster->add_msg_player_or_npc( fake.trigger_message, fake.npc_trigger_message );
            }
        }
        run_eoc_vector( true_eocs, d );
    };
}

talk_effect_fun_t::func f_attack( const JsonObject &jo, std::string_view member,
                                  std::string_view, bool is_npc )
{
    str_or_var force_technique = get_str_or_var( jo.get_member( member ), member, true );
    bool allow_special = jo.get_bool( "allow_special", true );
    bool allow_unarmed = jo.get_bool( "allow_unarmed", true );
    dbl_or_var forced_movecost = get_dbl_or_var( jo, "forced_movecost", false, -1.0 );

    return [is_npc, allow_special, force_technique, allow_unarmed,
            forced_movecost]( dialogue & d ) {
        // if beta is attacking then target is the alpha
        talker *target = d.actor( !is_npc );
        talker *attacker = d.actor( is_npc );
        Creature *c = target->get_creature();

        if( c ) {
            matec_id m( force_technique.evaluate( d ) );
            attacker->attack_target( *c, allow_special, m, allow_unarmed, forced_movecost.evaluate( d ) );
        }
    };
}


talk_effect_fun_t::func f_ranged_attack( bool is_npc )
{

    return [is_npc]( dialogue & d ) {
        // if beta is attacking then target is the alpha
        talker *target = d.actor( !is_npc );
        Character *attacker = d.actor( is_npc )->get_character();
        Creature *c = target->get_creature();

        if( c ) {
            tripoint_bub_ms target_pos = c->pos_bub();
            item_location wielded = attacker->get_wielded_item();
            if( wielded->is_gun() ) {
                gun_mode mode = wielded->gun_current_mode();
                if( wielded->ammo_sufficient( attacker, mode.qty * 2 ) ) {
                    attacker->fire_gun( target_pos, mode.qty );

                }
            }
        }
    };
}

talk_effect_fun_t::func f_die( bool is_npc )
{
    return [is_npc]( dialogue const & d ) {
        map &here = get_map();
        d.actor( is_npc )->die( &here );
    };
}

talk_effect_fun_t::func f_die_advanced( const JsonObject &jo, std::string_view member,
                                        std::string_view, bool is_npc )
{
    JsonObject job = jo.get_object( member );
    std::optional<bool> remove_corpse;
    std::optional<bool> supress_message;
    std::optional<bool> remove_from_creature_tracker;

    if( job.has_bool( "remove_corpse" ) ) {
        remove_corpse = job.get_bool( "remove_corpse" );
    }
    if( job.has_bool( "supress_message" ) ) {
        supress_message = job.get_bool( "supress_message" );
    }
    if( job.has_bool( "remove_from_creature_tracker" ) ) {
        remove_from_creature_tracker = job.get_bool( "remove_from_creature_tracker" );
    }

    return [remove_corpse, supress_message, remove_from_creature_tracker,
                   is_npc]( dialogue const & d ) {
        map &here = get_map();

        if( d.actor( is_npc )->get_monster() ) {
            monster &mon = *d.actor( is_npc )->get_monster();
            if( remove_from_creature_tracker ) {
                get_creature_tracker().remove( mon );
                return;
            }
            mon.death_drops = remove_corpse.has_value() ? !remove_corpse.value() : mon.death_drops;
            mon.quiet_death = supress_message.has_value() ? supress_message.value() : mon.quiet_death;
        } else if( d.actor( is_npc )->get_npc() ) {
            npc &guy_npc = *d.actor( is_npc )->get_npc();
            guy_npc.spawn_corpse = remove_corpse.has_value() ? !remove_corpse.value() : guy_npc.spawn_corpse;
            guy_npc.quiet_death = supress_message.has_value() ? supress_message.value() : guy_npc.quiet_death;
        }

        d.actor( is_npc )->die( &here );
    };
}

talk_effect_fun_t::func f_cancel_activity( bool is_npc )
{
    return [is_npc]( dialogue const & d ) {
        Character *target = d.actor( is_npc )->get_character();
        if( target ) {
            target->cancel_activity();
        }
    };
}

talk_effect_fun_t::func f_prevent_death( bool is_npc )
{
    return [is_npc]( dialogue const & d ) {
        Character *ch = d.actor( is_npc )->get_character();
        if( ch ) {
            ch->prevent_death();
        }
    };
}

talk_effect_fun_t::func f_lightning()
{
    return []( dialogue const &/* d */ ) {
        if( get_player_character().posz() >= 0 ) {
            get_weather().lightning_active = true;
        }
    };
}

talk_effect_fun_t::func f_next_weather()
{
    return []( dialogue const &/* d */ ) {
        get_weather().set_nextweather( calendar::turn );
    };
}

talk_effect_fun_t::func f_copy_var( const JsonObject &jo, std::string_view member,
                                    std::string_view /* src */ )
{
    var_info from = read_var_info( jo.get_member( member ) );
    var_info to = read_var_info( jo.get_member( "target_var" ) );

    return [from, to]( dialogue & d ) {
        diag_value const &fd = read_var_value( from, d );
        write_var_value( to.type, to.name, &d, fd );
    };
}

talk_effect_fun_t::func f_set_string_var( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    const bool i18n = jo.get_bool( "i18n", false );
    std::optional<string_input_params> input_params;
    if( jo.has_object( "string_input" ) ) {
        JsonObject input_obj = jo.get_object( "string_input" );
        input_params = string_input_params::parse_string_input_params( input_obj );
    }

    std::vector<str_or_var> str_vals;
    std::vector<translation_or_var> i18n_vals;
    if( jo.has_array( member ) ) {
        for( JsonValue value : jo.get_array( member ) ) {
            if( i18n ) {
                i18n_vals.emplace_back( get_translation_or_var( value, member ) );
            } else {
                str_vals.emplace_back( get_str_or_var( value, member ) );
            }
        }
    } else {
        if( i18n ) {
            i18n_vals.emplace_back( get_translation_or_var( jo.get_member( member ), member ) );
        } else {
            str_vals.emplace_back( get_str_or_var( jo.get_member( member ), member ) );
        }
    }
    bool parse = jo.get_bool( "parse_tags", false );
    var_info var = read_var_info( jo.get_member( "target_var" ) );
    return [i18n, input_params, str_vals, i18n_vals, var, parse]( dialogue & d ) {
        int index = rng( 0, ( i18n ? i18n_vals.size() : str_vals.size() ) - 1 );
        std::string str = i18n ? i18n_vals[index].evaluate( d ) : str_vals[index].evaluate( d );

        if( input_params.has_value() ) {
            string_input_popup popup;
            popup
            .title( input_params.value().title ? input_params.value().title->evaluate( d ) : "" )
            .description( input_params.value().description ? input_params.value().description->evaluate(
                              d ) : "" )
            .width( input_params.value().width )
            .identifier( input_params.value().identifier ? input_params.value().identifier->evaluate(
                             d ) : "" );

            std::string str_temp = input_params.value().default_text ?
                                   input_params.value().default_text->evaluate( d ) : "";
            popup.edit( str_temp );
            if( !popup.canceled() ) {
                str = str_temp;
            }
        }

        if( parse ) {
            std::unique_ptr<talker> default_talker = get_talker_for( get_player_character() );
            talker &alpha = d.has_alpha ? *d.actor( false ) : *default_talker;
            talker &beta = d.has_beta ? *d.actor( true ) : *default_talker;
            parse_tags( str, alpha, beta, d );
        }
        write_var_value( var.type, var.name, &d, str );
    };
}

talk_effect_fun_t::func f_set_condition( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    str_or_var value;
    value = get_str_or_var( jo.get_member( member ), member );

    std::function<bool( const_dialogue const & )> cond;
    read_condition( jo, "condition", cond, false );
    return [value, cond]( dialogue & d ) {
        d.set_conditional( value.evaluate( d ), cond );
    };
}

talk_effect_fun_t::func f_set_item_category_spawn_rates( const JsonObject &jo,
        std::string_view member, std::string_view )
{
    if( jo.has_array( member ) ) {
        std::set<std::pair<item_category_id, float>> rates;
        for( const JsonObject joi : jo.get_array( member ) ) {
            item_category_id cat( joi.get_string( "id" ) );
            float spawn_rate = joi.get_float( "spawn_rate" );
            rates.insert( std::make_pair( cat, spawn_rate ) );
        }
        return [rates]( dialogue const &/* d */ ) {
            for( const std::pair<item_category_id, float> &rate : rates ) {
                rate.first.obj().set_spawn_rate( rate.second );
            }
        };
    } else {
        JsonObject joi = jo.get_member( member );
        item_category_id cat( joi.get_string( "id" ) );
        float spawn_rate = joi.get_float( "spawn_rate" );
        return [cat, spawn_rate]( dialogue const &/* d */ ) {
            cat.obj().set_spawn_rate( spawn_rate );
        };
    }
}

talk_effect_fun_t::func f_assign_mission( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    str_or_var mission_name = get_str_or_var( jo.get_member( member ), member, true );
    dbl_or_var deadline = get_dbl_or_var( jo, "deadline", false );
    return [mission_name, deadline]( dialogue & d ) {
        avatar &player_character = get_avatar();

        const mission_type_id &mission_type = mission_type_id( mission_name.evaluate( d ) );
        mission *new_mission = mission::reserve_new( mission_type, character_id() );
        new_mission->assign( player_character );
        // mission::assign assigns the type's deadline (which is often 0!), so if we want our specific
        // deadline to be kept, it must always be done after assignment
        const double deadline_dbl = deadline.evaluate( d );
        if( deadline_dbl ) {
            new_mission->set_deadline( calendar::turn_zero + time_duration::from_turns( deadline_dbl ) );
        }
    };
}

talk_effect_fun_t::func f_finish_mission( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    str_or_var mission_name = get_str_or_var( jo.get_member( member ), member, true );
    bool success = false;
    std::optional<int> step;
    if( jo.has_int( "step" ) ) {
        step = jo.get_int( "step" );
    } else {
        success = jo.get_bool( "success" );
    }
    return [mission_name, success, step]( dialogue const & d ) {
        avatar &player_character = get_avatar();
        const mission_type_id &mission_type = mission_type_id( mission_name.evaluate( d ) );
        std::vector<mission *> missions = player_character.get_active_missions();

        for( mission *mission : missions ) {
            if( mission->mission_id() == mission_type ) {
                if( step.has_value() ) {
                    mission->step_complete( step.value() );
                } else if( success ) {
                    mission->wrap_up();
                } else {
                    mission->fail();
                }
                break;
            }
        }
    };
}

talk_effect_fun_t::func f_remove_active_mission( const JsonObject &jo,
        std::string_view member, std::string_view )
{
    str_or_var mission_name = get_str_or_var( jo.get_member( member ), member, true );
    return [mission_name]( dialogue const & d ) {
        avatar &player_character = get_avatar();
        const mission_type_id &mission_type = mission_type_id( mission_name.evaluate( d ) );
        std::vector<mission *> missions = player_character.get_active_missions();
        for( mission *mission : missions ) {
            if( mission->mission_id() == mission_type ) {
                player_character.remove_active_mission( *mission );
                break;
            }
        }
    };
}

talk_effect_fun_t::func f_offer_mission( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    std::vector<std::string> mission_names;

    if( jo.has_array( member ) ) {
        for( const std::string mission_name : jo.get_array( member ) ) {
            mission_names.push_back( mission_name );
        }
    } else if( jo.has_string( member ) ) {
        mission_names.push_back( jo.get_string( std::string( member ) ) );
    } else {
        jo.throw_error( "Invalid input for set_offer_mission" );
    }

    return [mission_names]( dialogue const & d ) {
        // assume that the alpha is the npc if there isn't a beta
        npc *p = d.actor( d.has_beta )->get_npc();

        if( p ) {
            for( const std::string &mission_name : mission_names ) {
                p->add_new_mission( mission::reserve_new( mission_type_id( mission_name ), p->getID() ) );
            }
        }
    };
}

talk_effect_fun_t::func f_set_flag( const JsonObject &jo, std::string_view member,
                                    std::string_view, bool is_npc )
{
    str_or_var flag = get_str_or_var( jo.get_member( member ), member, true );

    return [is_npc, flag]( dialogue & d ) {
        item_location *it = d.actor( is_npc )->get_item();

        if( it && it->get_item() ) {
            flag_id f_id( flag.evaluate( d ) );
            it->get_item()->set_flag( f_id );
        } else {
            debugmsg( "No valid %s talker.", is_npc ? "beta" : "alpha" );
        }
    };
}

talk_effect_fun_t::func f_unset_flag( const JsonObject &jo, std::string_view member,
                                      std::string_view, bool is_npc )
{
    str_or_var flag = get_str_or_var( jo.get_member( member ), member, true );

    return [is_npc, flag]( dialogue & d ) {
        item_location *it = d.actor( is_npc )->get_item();

        if( it && it->get_item() ) {
            flag_id f_id( flag.evaluate( d ) );
            it->get_item()->unset_flag( f_id );
        } else {
            debugmsg( "No valid %s talker.", is_npc ? "beta" : "alpha" );
        }
    };
}

talk_effect_fun_t::func f_set_fault( const JsonObject &jo, std::string_view member,
                                     const std::string_view, bool is_npc )
{
    str_or_var fault_var = get_str_or_var( jo.get_member( member ), member, true );
    bool force = jo.get_bool( "force", false );
    bool msg = jo.get_bool( "message", true );
    return [fault_var, force, msg, is_npc]( dialogue const & d ) {
        item_location &it = *d.actor( is_npc )->get_item();
        it.get_item()->set_fault( fault_id( fault_var.evaluate( d ) ), force, msg );
    };
}

talk_effect_fun_t::func f_set_random_fault_of_type( const JsonObject &jo, std::string_view member,
        const std::string_view, bool is_npc )
{
    str_or_var fault_type_var = get_str_or_var( jo.get_member( member ), member, true );
    bool force = jo.get_bool( "force", false );
    bool msg = jo.get_bool( "message", true );
    return [fault_type_var, force, msg, is_npc]( dialogue const & d ) {
        item_location &it = *d.actor( is_npc )->get_item();
        it.get_item()->set_random_fault_of_type( fault_type_var.evaluate( d ), force, msg );
    };
}

talk_effect_fun_t::func f_activate( const JsonObject &jo, std::string_view member,
                                    std::string_view, bool is_npc )
{
    map &here = get_map();

    str_or_var method = get_str_or_var( jo.get_member( member ), member, true );
    std::optional<var_info> target_var;
    if( jo.has_member( "target_var" ) ) {
        target_var = read_var_info( jo.get_object( "target_var" ) );
    }

    return [is_npc, method, target_var, &here]( dialogue & d ) {
        Character *guy = d.actor( is_npc )->get_character();
        item_location *it = d.actor( !is_npc )->get_item();

        if( guy ) {
            const std::string method_str = method.evaluate( d );
            if( it && it->get_item() ) {
                if( !it->get_item()->get_usable_item( method_str ) ) {
                    add_msg_debug( debugmode::DF_NPC, "Invalid use action.  %s", method_str );
                    return;
                }
                if( target_var.has_value() ) {
                    tripoint_abs_ms target_pos = read_var_value( *target_var, d ).tripoint();
                    if( get_map().inbounds( target_pos ) ) {
                        guy->invoke_item( it->get_item(), method_str, here.get_bub( target_pos ) );
                        return;
                    }
                }
                guy->invoke_item( it->get_item(), method.evaluate( d ) );

            } else {
                debugmsg( "%s talker must be Item.", is_npc ? "alpha" : "beta" );
            }
        } else {
            debugmsg( "%s talker must be Character.", is_npc ? "beta" : "alpha" );
        }
    };
}

talk_effect_fun_t::func f_math( const JsonObject &jo, std::string_view member,
                                std::string_view )
{
    eoc_math math;
    math.from_json( jo, member, math_type_t::assign );
    return [math = std::move( math )]( dialogue & d ) {
        return math.act( d );
    };
}


talk_effect_fun_t::func f_transform_item( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    str_or_var target_id = get_str_or_var( jo.get_member( member ), member, true );
    bool activate = jo.get_bool( "active", false );

    return [target_id, activate]( dialogue & d ) {
        item_location *it = d.actor( true )->get_item();

        if( it && it->get_item() ) {
            const std::string target_str = target_id.evaluate( d );
            ( *it )->convert( itype_id( target_str ), it->carrier() );
            ( *it )->active = activate || ( *it )->has_temperature();
        } else {
            debugmsg( "beta talker must be Item." );
        }
    };
}

talk_effect_fun_t::func f_make_sound( const JsonObject &jo, std::string_view member,
                                      std::string_view, bool is_npc )
{
    dbl_or_var volume = get_dbl_or_var( jo, "volume", true );
    bool ambient = jo.get_bool( "ambient", false );
    bool snippet = jo.get_bool( "snippet", false );
    bool same_snippet = jo.get_bool( "same_snippet", false );
    str_or_var snip_id;
    translation_or_var message;
    if( snippet ) {
        snip_id = get_str_or_var( jo.get_member( member ), member, true );
    } else {
        message = get_translation_or_var( jo.get_member( member ), member, true );
    }
    sounds::sound_t type = sounds::sound_t::background;
    std::string type_string = jo.get_string( "type", "background" );
    if( type_string == "background" ) {
        type = sounds::sound_t::background;
    } else if( type_string == "weather" ) {
        type = sounds::sound_t::weather;
    } else if( type_string == "music" ) {
        type = sounds::sound_t::music;
    } else if( type_string == "movement" ) {
        type = sounds::sound_t::movement;
    } else if( type_string == "speech" ) {
        type = sounds::sound_t::speech;
    } else if( type_string == "electronic_speech" ) {
        type = sounds::sound_t::electronic_speech;
    } else if( type_string == "activity" ) {
        type = sounds::sound_t::activity;
    } else if( type_string == "destructive_activity" ) {
        type = sounds::sound_t::destructive_activity;
    } else if( type_string == "alarm" ) {
        type = sounds::sound_t::alarm;
    } else if( type_string == "combat" ) {
        type = sounds::sound_t::combat;
    } else if( type_string == "alert" ) {
        type = sounds::sound_t::alert;
    } else if( type_string == "order" ) {
        type = sounds::sound_t::order;
    } else {
        jo.throw_error( "Invalid message type." );
    }
    std::optional<var_info> target_var;
    if( jo.has_member( "target_var" ) ) {
        target_var = read_var_info( jo.get_object( "target_var" ) );
    }
    return [is_npc, snip_id, message, volume, ambient, type, target_var, snippet,
            same_snippet]( dialogue & d ) {
        tripoint_abs_ms target_pos;
        if( target_var ) {
            target_pos = read_var_value( *target_var, d ).tripoint();
        } else {
            target_pos = d.actor( is_npc )->pos_abs();
        }
        std::string translated_message;
        if( snippet ) {
            if( same_snippet ) {
                talker *target = d.actor( !is_npc );
                std::string sid = target->get_value( snip_id.evaluate( d ) + "_snippet_id" ).to_string();
                if( sid.empty() ) {
                    sid = SNIPPET.random_id_from_category( snip_id.evaluate( d ) ).c_str();
                    target->set_value( snip_id.evaluate( d ) + "_snippet_id", sid );
                }
                translated_message = SNIPPET.expand( SNIPPET.get_snippet_by_id( snippet_id( sid ) ).value_or(
                        translation() ).translated() );
            } else {
                translated_message = SNIPPET.expand( SNIPPET.random_from_category( snip_id.evaluate( d ) ).value_or(
                        translation() ).translated() );
            }
        } else {
            translated_message = message.evaluate( d );
        }
        sounds::sound( reality_bubble().get_bub( target_pos ), volume.evaluate( d ), type,
                       translated_message,
                       ambient );
    };
}

void process_eoc( const effect_on_condition_id &eoc, dialogue &d,
                  time_duration time_in_future )
{
    if( eoc->type == eoc_type::ACTIVATION ) {
        Character *alpha = d.has_alpha ? d.actor( false )->get_character() : nullptr;
        if( alpha ) {
            effect_on_conditions::queue_effect_on_condition( time_in_future, eoc, *alpha, d.get_context() );
        } else if( eoc->global ) {
            effect_on_conditions::queue_effect_on_condition( time_in_future, eoc, get_player_character(),
                    d.get_context() );
        }
        // If the target is a monster or item and the eoc is non global it won't be queued and will silently "fail"
        // this is so monster attacks against other monsters won't give error messages.
    } else {
        debugmsg( "Cannot queue a non activation effect_on_condition.  %s", d.get_callstack() );
    }
}

void queue_eocs( const std::vector<eoc_entry> &eocs, dialogue &d, dialogue newDialog,
                 duration_or_var const &dov_time, bool random_time )
{
    time_duration time_in_future = dov_time.evaluate( d );
    for( const eoc_entry &entry : eocs ) {
        effect_on_condition_id eoc_id =
            entry.var ? effect_on_condition_id( entry.var->evaluate( d ) ) : entry.id;
        if( random_time ) {
            process_eoc( eoc_id, newDialog, dov_time.evaluate( d ) );
        } else {
            process_eoc( eoc_id, newDialog, time_in_future );
        }
    }
}

void run_eocs( const std::vector<eoc_entry> &eocs, dialogue &d, dialogue newDialog,
               std::optional<dbl_or_var> const &iterations,
               std::optional<std::function<bool( dialogue & )>> const &cond )
{
    int i = 0;

    // if it's a loop, we will use iterations_amount as limit to amount of loops allowed
    // and bump it to 100 as default value
    int iterations_amount = iterations ? iterations->evaluate( d ) : cond ? 100 : 1;
    while( i < iterations_amount && ( !cond || ( *cond )( d ) ) ) {
        for( const eoc_entry &entry : eocs ) {
            effect_on_condition_id eoc_id =
                entry.var ? effect_on_condition_id( entry.var->evaluate( d ) ) : entry.id;
            eoc_id->activate( newDialog );
        }
        ++i;
    }
}

std::unique_ptr<talker> get_talker( dialogue const &d, std::optional<str_or_var> const &var,
                                    std::optional<var_info> loc, bool parent_beta )
{
    if( !var && !loc ) {
        if( d.has_actor( parent_beta ) ) {
            return d.actor( parent_beta )->clone();
        }
        return {};
    }

    Creature *crit = nullptr;

    if( var ) {
        std::string str = var->evaluate( d );

        if( str.empty() ) {
            return {};
        } else if( str == "u" && d.has_alpha ) {
            return  d.actor( false )->clone();
        } else if( str == "npc" && d.has_beta ) {
            return d.actor( true )->clone();
        } else if( str == "avatar" ) {
            return get_talker_for( get_avatar() );
        } else {
            crit = get_character_from_id( str, g.get() );
        }

    } else if( loc ) {
        crit = get_creature_tracker().creature_at( read_var_value( *loc, d ).tripoint() );
    }

    if( crit != nullptr ) {
        return get_talker_for( *crit );
    }

    debugmsg( R"(run_eocs error: no valid talker\n%s)", d.get_callstack() );
    return {};
}

talk_effect_fun_t::func f_run_eocs( const JsonObject &jo, std::string_view member,
                                    std::string_view src )
{
    std::vector<eoc_entry> eocs = load_eoc_vector_id_and_var( jo, member, src );
    if( eocs.empty() ) {
        jo.throw_error( "Invalid input for run_eocs" );
    }

    std::optional<dbl_or_var> iterations;
    if( jo.has_member( "iterations" ) ) {
        iterations = get_dbl_or_var( jo, "iterations" );
    }
    std::optional<std::function<bool( const_dialogue const & )>> cond;
    if( jo.has_object( "condition" ) ) {
        std::function<bool( const_dialogue const & )> cond_;
        read_condition( jo, "condition", cond_, false );
        cond = { std::move( cond_ ) };
    }

    std::optional<duration_or_var> dov_time;
    bool random_time = false;
    if( jo.has_member( "time_in_future" ) ) {
        if( iterations || cond ) {
            jo.throw_error_at(
                "time_in_future",
                R"("time_in_future" cannot be used with loops ("condition" or "iterations"). Use nested EOCs instead.)" );
        }
        dov_time = get_duration_or_var( jo, "time_in_future" );
        random_time = jo.get_bool( "randomize_time_in_future", false );
    }

    std::unordered_map<std::string, str_translation_or_var> context;
    if( jo.has_object( "variables" ) ) {
        const JsonObject &variables = jo.get_object( "variables" );
        for( const JsonMember &jv : variables ) {
            context[jv.name()] = get_str_translation_or_var( jv, jv.name(), true );
        }
    }

    std::optional<str_or_var> alpha_var;
    std::optional<var_info> alpha_loc;
    std::optional<str_or_var> beta_var;
    std::optional<var_info> beta_loc;

    if( jo.has_member( "beta_loc" ) ) {
        beta_loc = read_var_info( jo.get_object( "beta_loc" ) );
    } else if( jo.has_member( "beta_talker" ) ) {
        beta_var = get_str_or_var( jo.get_member( "beta_talker" ), "beta_talker" );
    }

    if( jo.has_member( "alpha_loc" ) ) {
        alpha_loc = read_var_info( jo.get_object( "alpha_loc" ) );
    } else if( jo.has_member( "alpha_talker" ) ) {
        alpha_var = get_str_or_var( jo.get_member( "alpha_talker" ), "alpha_talker" );
    }

    std::vector<effect_on_condition_id> false_eocs = load_eoc_vector( jo, "false_eocs", src );

    return [eocs, cond, iterations, dov_time, random_time, alpha_var, beta_var, alpha_loc,
          beta_loc, false_eocs, context]( dialogue & d ) {

        std::unique_ptr<talker> alpha = get_talker( d, alpha_var, alpha_loc, false );
        std::unique_ptr<talker> beta = get_talker( d, beta_var, beta_loc, true );
        if( !alpha && !beta ) {
            run_eoc_vector( false_eocs, d );
            return;
        }

        dialogue newDialog{ std::move( alpha ), std::move( beta ), d.get_conditionals(),
                            d.get_context() };

        for( const auto &val : context ) {
            // FXIXME: typed variables
            newDialog.set_value( val.first, diag_value::legacy_value{ val.second.evaluate( d, true ) } );
        }

        if( dov_time ) {
            queue_eocs( eocs, d, newDialog, *dov_time, random_time );
        } else {
            run_eocs( eocs, d, newDialog, iterations, cond );
        }
    };
}

talk_effect_fun_t::func f_run_eoc_selector( const JsonObject &jo, std::string_view member,
        std::string_view src )
{

    std::vector<eoc_entry> eocs = load_eoc_vector_id_and_var( jo, member, src );
    if( eocs.empty() ) {
        jo.throw_error( "Invalid input for run_eocs" );
    }

    std::vector<translation_or_var> eoc_names;
    if( jo.has_array( "names" ) ) {
        for( const JsonValue &jv : jo.get_array( "names" ) ) {
            eoc_names.emplace_back( get_translation_or_var( jv, "names", true ) );
        }
    }

    std::vector<translation_or_var> eoc_descriptions;
    if( jo.has_array( "descriptions" ) ) {
        for( const JsonValue &jv : jo.get_array( "descriptions" ) ) {
            eoc_descriptions.emplace_back( get_translation_or_var( jv, "descriptions", true ) );
        }
    }

    std::vector<char> eoc_keys;
    if( jo.has_array( "keys" ) ) {
        for( const JsonValue &jv : jo.get_array( "keys" ) ) {
            std::string val = jv.get_string();
            if( val.size() != 1 ) {
                jo.throw_error( "Invalid input for run_eoc_selector, key strings must be exactly 1 character." );
            } else {
                eoc_keys.push_back( val[0] );
            }
        }
    }

    if( !eoc_names.empty() && eoc_names.size() != eocs.size() ) {
        jo.throw_error( "Invalid input for run_eoc_selector, size of eocs and names needs to be identical, or names need to be empty" );
    }

    if( !eoc_descriptions.empty() && eoc_descriptions.size() != eocs.size() ) {
        jo.throw_error( "Invalid input for run_eoc_selector, size of eocs and descriptions needs to be identical, or descriptions need to be empty" );
    }

    if( !eoc_keys.empty() && eoc_keys.size() != eocs.size() ) {
        jo.throw_error( "Invalid input for run_eoc_selector, size of eocs and keys needs to be identical, or keys need to be empty." );
    }

    std::vector<std::unordered_map<std::string, str_translation_or_var>> context;
    if( jo.has_array( "variables" ) ) {
        for( const JsonValue &member : jo.get_array( "variables" ) ) {
            const JsonObject &variables = member.get_object();
            std::unordered_map<std::string, str_translation_or_var> temp_context;
            for( const JsonMember &jv : variables ) {
                temp_context[jv.name()] = get_str_translation_or_var( jv, jv.name(), true );
            }
            context.emplace_back( temp_context );
        }
    }

    if( !context.empty() && context.size() != 1 && context.size() != eocs.size() ) {
        jo.throw_error(
            string_format( "Invalid input for run_eoc_selector, size of vars needs to be 0 (no vars), 1 (all have the same vars), or the same size as the eocs (each has their own vars). Current size is: %d",
                           context.size() ) );
    }

    bool hide_failing = jo.get_bool( "hide_failing", false );
    bool allow_cancel = jo.get_bool( "allow_cancel", false );
    bool hilight_disabled = jo.get_bool( "hilight_disabled", false ) ;

    translation title = to_translation( "Select an option." );
    jo.read( "title", title );

    return [eocs, context, title, eoc_names, eoc_keys, eoc_descriptions,
          hide_failing, allow_cancel, hilight_disabled]( dialogue & d ) {
        uilist eoc_list;

        std::unique_ptr<talker> default_talker = get_talker_for( get_player_character() );
        talker &alpha = d.has_alpha ? *d.actor( false ) : *default_talker;
        talker &beta = d.has_beta ? *d.actor( true ) : *default_talker;


        eoc_list.text = title.translated();
        eoc_list.allow_cancel = allow_cancel;
        eoc_list.desc_enabled = !eoc_descriptions.empty();
        eoc_list.hilight_disabled = hilight_disabled;
        parse_tags( eoc_list.text, alpha, beta, d );

        for( size_t i = 0; i < eocs.size(); i++ ) {

            effect_on_condition_id eoc_id =
                eocs[i].var ? effect_on_condition_id( eocs[i].var->evaluate( d ) ) : eocs[i].id;
            // check and set condition
            bool display = false;
            if( eoc_id->has_condition ) {
                // if it has a condition check that it is true
                display = eoc_id->test_condition( d );
            } else {
                display = true;
            }

            if( hide_failing && !display ) {
                // skip hidden entries
                continue;
            }

            auto wrap60 = []( const std::string & text ) {
                return string_join( foldstring( text, 60 ), "\n" );
            };
            std::string name;
            std::string description;
            if( eoc_names.empty() ) {
                name = eoc_id.str();
            } else {
                name = eoc_names[i].evaluate( d );
                parse_tags( name, alpha, beta, d );
            }
            if( !eoc_descriptions.empty() ) {
                description = eoc_descriptions[i].evaluate( d );
                parse_tags( description, alpha, beta, d );
                description = wrap60( description );
            }

            if( eoc_keys.empty() ) {
                eoc_list.entries.emplace_back( static_cast<int>( i ), display, std::nullopt, name, description );
            } else {
                eoc_list.entries.emplace_back( static_cast<int>( i ), display, eoc_keys[i], name, description );
            }
        }

        if( eoc_list.entries.empty() ) {
            // if we have no entries should exit with error
            debugmsg( "No options for EOC_LIST" );
            return;
        }

        eoc_list.query();
        if( eoc_list.ret < 0 ) {
            return;
        }

        // add context variables
        dialogue newDialog( d );
        int contextIndex = 0;
        if( context.size() > 1 ) {
            contextIndex = eoc_list.ret;
        }
        if( !context.empty() ) {
            for( const auto &val : context[contextIndex] ) {
                // FIXME: typed variables
                newDialog.set_value( val.first, diag_value::legacy_value{ val.second.evaluate( d, true ) } );
            }
        }

        effect_on_condition_id chosen_eoc_id =
            eocs[eoc_list.ret].var ? effect_on_condition_id( eocs[eoc_list.ret].var->evaluate(
                        d ) ) : eocs[eoc_list.ret].id;
        chosen_eoc_id->activate( newDialog );
    };
}

struct span_param {
    bool has_min;
    dbl_or_var min;
    bool has_max;
    dbl_or_var max;
};

talk_effect_fun_t::func f_run_npc_eocs( const JsonObject &jo,
                                        std::string_view member, std::string_view src, bool is_npc )
{
    const map &here = get_map();

    std::vector<effect_on_condition_id> eocs = load_eoc_vector( jo, member, src );
    std::vector<str_or_var> unique_ids;
    for( JsonValue jv : jo.get_array( "unique_ids" ) ) {
        unique_ids.emplace_back( get_str_or_var( jv, "unique_ids" ) );
    }

    bool local = jo.get_bool( "local", false );
    std::optional<int> npc_range;
    if( jo.has_int( "npc_range" ) ) {
        npc_range = jo.get_int( "npc_range" );
    }

    span_param z_span;
    z_span.has_min = jo.has_member( "z_min" );
    z_span.has_max = jo.has_member( "z_max" );
    z_span.min = get_dbl_or_var( jo, "z_min", false, 0 );
    z_span.max = get_dbl_or_var( jo, "z_max", false, 0 );

    bool npc_must_see = jo.get_bool( "npc_must_see", false );
    if( local ) {
        return [eocs, unique_ids, npc_must_see, npc_range, z_span, is_npc,
              &here]( dialogue const & d ) {
            tripoint_bub_ms actor_pos = d.actor( is_npc )->pos_bub( here );
            std::vector<std::string> ids;
            ids.reserve( unique_ids.size() );
            for( const str_or_var &id : unique_ids ) {
                ids.emplace_back( id.evaluate( d ) );
            }
            // optimization: avoid repeat evaluations in loops
            int z_min = z_span.min.evaluate( d );
            int z_max = z_span.max.evaluate( d );
            const std::vector<npc *> available = g->get_npcs_if( [npc_must_see, npc_range, z_span, z_min,
                                                               z_max,
                                                               actor_pos,
                          ids, &here]( const npc & guy ) {
                bool id_valid = ids.empty();
                for( const std::string &id : ids ) {
                    if( id == guy.get_unique_id() ) {
                        id_valid = true;
                        break;
                    }
                }
                bool is_z_filter_set = z_span.has_min || z_span.has_max;
                return id_valid && ( !npc_range.has_value() || is_z_filter_set || actor_pos.z() == guy.posz() ) &&
                       ( !npc_must_see || guy.sees( here, actor_pos ) ) &&
                       ( !npc_range.has_value() || rl_dist( actor_pos, guy.pos_bub( here ) ) <= npc_range.value() ) &&
                       ( !z_span.has_min || guy.posz() >= z_min ) &&
                       ( !z_span.has_max || guy.posz() <= z_max );
            } );
            for( npc *target : available ) {
                for( const effect_on_condition_id &eoc : eocs ) {
                    dialogue newDialog( get_talker_for( target ), nullptr, d.get_conditionals(), d.get_context() );
                    eoc->activate( newDialog );
                }
            }
        };
    } else {
        return [eocs, unique_ids]( dialogue const & d ) {
            for( const str_or_var &target : unique_ids ) {
                if( g->unique_npc_exists( target.evaluate( d ) ) ) {
                    for( const effect_on_condition_id &eoc : eocs ) {
                        npc *npc = g->find_npc_by_unique_id( target.evaluate( d ) );
                        if( npc ) {
                            dialogue newDialog( get_talker_for( npc ), nullptr, d.get_conditionals(), d.get_context() );
                            eoc->activate( newDialog );
                        } else {
                            debugmsg( "Tried to use invalid npc: %s. %s", target.evaluate( d ), d.get_callstack() );
                        }
                    }
                }
            }
        };
    }
}

talk_effect_fun_t::func f_run_monster_eocs( const JsonObject &jo,
        std::string_view member, std::string_view src, bool is_npc )
{
    const map &here = get_map();

    std::vector<effect_on_condition_id> eocs = load_eoc_vector( jo, member, src );
    std::vector<str_or_var> mtype_ids;
    for( JsonValue jv : jo.get_array( "mtype_ids" ) ) {
        mtype_ids.emplace_back( get_str_or_var( jv, "mtype_ids" ) );
    }
    std::optional<int> monster_range;
    if( jo.has_int( "monster_range" ) ) {
        monster_range = jo.get_int( "monster_range" );
    }

    span_param z_span;
    z_span.has_min = jo.has_member( "z_min" );
    z_span.has_max = jo.has_member( "z_max" );
    z_span.min = get_dbl_or_var( jo, "z_min", false, 0 );
    z_span.max = get_dbl_or_var( jo, "z_max", false, 0 );

    bool monster_must_see = jo.get_bool( "monster_must_see", false );
    return [eocs, mtype_ids, monster_must_see, monster_range, z_span, is_npc,
          &here]( dialogue const & d ) {
        std::vector<mtype_id> ids;
        ids.reserve( mtype_ids.size() );
        for( const str_or_var &id : mtype_ids ) {
            ids.emplace_back( id.evaluate( d ) );
        }
        tripoint_bub_ms actor_pos = d.actor( is_npc )->pos_bub( here );
        // optimization: avoid repeat evaluations in loops
        int z_min = z_span.min.evaluate( d );
        int z_max = z_span.max.evaluate( d );
        const std::vector<Creature *> available = g->get_creatures_if( [ids, monster_must_see,
             monster_range, z_span, z_min, z_max, actor_pos, &here ]( const Creature & critter ) {
            bool id_valid = ids.empty();
            bool creature_is_monster = critter.is_monster();
            if( creature_is_monster ) {
                for( const mtype_id &id : ids ) {
                    if( id == critter.as_monster()->type->id ) {
                        id_valid = true;
                        break;
                    }
                }
            }
            bool is_z_filter_set = z_span.has_min || z_span.has_max;
            return creature_is_monster && id_valid &&
                   ( !monster_range.has_value() || is_z_filter_set || actor_pos.z() == critter.posz() ) &&
                   ( !monster_must_see || critter.sees( here, actor_pos ) ) &&
                   ( !monster_range.has_value() ||
                     rl_dist( actor_pos, critter.pos_bub( here ) ) <= monster_range.value() ) &&
                   ( !z_span.has_min || critter.posz() >= z_min ) &&
                   ( !z_span.has_max || critter.posz() <= z_max );
        } );
        for( Creature *target : available ) {
            for( const effect_on_condition_id &eoc : eocs ) {
                dialogue newDialog( get_talker_for( target ), nullptr, d.get_conditionals(), d.get_context() );
                eoc->activate( newDialog );
            }
        }
    };
}

talk_effect_fun_t::func f_run_vehicle_eocs( const JsonObject &jo,
        std::string_view member, std::string_view src, bool is_npc )
{
    std::vector<effect_on_condition_id> eocs = load_eoc_vector( jo, member, src );
    std::optional<int> vehicle_range;
    if( jo.has_int( "vehicle_range" ) ) {
        vehicle_range = jo.get_int( "vehicle_range" );
    }
    span_param z_span;
    z_span.has_min = jo.has_member( "z_min" );
    z_span.has_max = jo.has_member( "z_max" );
    z_span.min = get_dbl_or_var( jo, "z_min", false, 0 );
    z_span.max = get_dbl_or_var( jo, "z_max", false, 0 );

    return [eocs, vehicle_range, z_span, is_npc]( dialogue const & d ) {
        tripoint_abs_ms actor_pos = d.actor( is_npc )->pos_abs();
        int z_min = z_span.min.evaluate( d );
        int z_max = z_span.max.evaluate( d );
        for( wrapped_vehicle &elem : get_map().get_vehicles() ) {
            vehicle &veh = *elem.v;
            const tripoint_abs_ms &pos_abs = veh.pos_abs();
            if( z_span.has_min && pos_abs.z() < z_min ) {
                continue;
            }
            if( z_span.has_max && pos_abs.z() > z_max ) {
                continue;
            }
            if( !vehicle_range.has_value() ||
                rl_dist( actor_pos, veh.pos_abs() ) <= vehicle_range.value() ) {
                for( const effect_on_condition_id &eoc : eocs ) {
                    dialogue newDialog( get_talker_for( veh ), nullptr, d.get_conditionals(), d.get_context() );
                    eoc->activate( newDialog );
                }
            }
        }
    };
}

talk_effect_fun_t::func f_run_fixed_zone_eocs( const JsonObject &jo,
        std::string_view member, std::string_view src, bool is_npc )
{
    std::vector<effect_on_condition_id> eocs = load_eoc_vector( jo, member, src );
    std::optional<int> zone_range;
    if( jo.has_int( "zone_range" ) ) {
        zone_range = jo.get_int( "zone_range" );
    }

    span_param z_span;
    z_span.has_min = jo.has_member( "z_min" );
    z_span.has_max = jo.has_member( "z_max" );
    z_span.min = get_dbl_or_var( jo, "z_min", false, 0 );
    z_span.max = get_dbl_or_var( jo, "z_max", false, 0 );

    return [eocs, zone_range, z_span, is_npc]( dialogue const & d ) {
        zone_manager &mgr = zone_manager::get_manager();
        tripoint_abs_ms actor_pos = d.actor( is_npc )->pos_abs();
        int z_min = z_span.min.evaluate( d );
        int z_max = z_span.max.evaluate( d );
        for( zone_data &zone : mgr.get_zones() ) {
            if( zone.get_is_personal() || zone.get_is_vehicle() ) {
                continue;
            }
            const tripoint_abs_ms &pos_abs = zone.get_start_point();
            if( z_span.has_min && pos_abs.z() < z_min ) {
                continue;
            }
            if( z_span.has_max && pos_abs.z() > z_max ) {
                continue;
            }
            if( !zone_range.has_value() ||
                rl_dist( actor_pos, zone.get_start_point() ) <= zone_range.value() ) {
                for( const effect_on_condition_id &eoc : eocs ) {
                    dialogue newDialog( get_talker_for( zone ), nullptr, d.get_conditionals(), d.get_context() );
                    eoc->activate( newDialog );
                }
            }
        }
    };
}

talk_effect_fun_t::func f_run_inv_eocs( const JsonObject &jo,
                                        std::string_view member, std::string_view src, bool is_npc )
{
    str_or_var option = get_str_or_var( jo.get_member( member ), member );
    std::vector<effect_on_condition_id> true_eocs = load_eoc_vector( jo, "true_eocs", src );
    std::vector<effect_on_condition_id> false_eocs = load_eoc_vector( jo, "false_eocs", src );
    std::vector <item_search_data> data;
    for( const JsonValue &search_data_jo : jo.get_array( "search_data" ) ) {
        data.emplace_back( search_data_jo );
    }
    translation_or_var title;
    if( jo.has_member( "title" ) ) {
        title = get_translation_or_var( jo.get_member( "title" ), "title", true );
    } else {
        title.str_val = translation();
    }

    return [option, true_eocs, false_eocs, data, is_npc, title]( dialogue & d ) {
        Character *guy = d.actor( is_npc )->get_character();
        if( guy ) {
            const auto f = [d, guy, title]( const item_location_filter & filter ) {
                return game_menus::inv::titled_filter_menu( filter, *guy, title.evaluate( d ) );
            };
            const auto f_mul = [d, guy, title]( const item_location_filter & filter ) {
                return game_menus::inv::titled_multi_filter_menu( filter, *guy, title.evaluate( d ) );
            };
            run_item_eocs( d, is_npc, guy->all_items_loc(), option.evaluate( d ), true_eocs, false_eocs, data,
                           f, f_mul );
        }
    };
}

talk_effect_fun_t::func f_map_run_item_eocs( const JsonObject &jo, std::string_view member,
        std::string_view src, bool is_npc )
{
    str_or_var option = get_str_or_var( jo.get_member( member ), member );
    std::vector<effect_on_condition_id> true_eocs = load_eoc_vector( jo, "true_eocs", src );
    std::vector<effect_on_condition_id> false_eocs = load_eoc_vector( jo, "false_eocs", src );
    std::vector <item_search_data> data;
    for( const JsonValue &search_data_jo : jo.get_array( "search_data" ) ) {
        data.emplace_back( search_data_jo );
    }
    translation_or_var title;
    if( jo.has_member( "title" ) ) {
        title = get_translation_or_var( jo.get_member( "title" ), "title", true );
    } else {
        title.str_val = translation();
    }
    std::optional<var_info> loc_var;
    if( jo.has_object( "loc" ) ) {
        loc_var = read_var_info( jo.get_object( "loc" ) );
    }
    dbl_or_var dov_min_radius = get_dbl_or_var( jo, "min_radius", false, 0 );
    dbl_or_var dov_max_radius = get_dbl_or_var( jo, "max_radius", false, 0 );

    return [is_npc, option, true_eocs, false_eocs, data, loc_var, dov_min_radius, dov_max_radius,
            title]( dialogue & d ) {
        tripoint_abs_ms target_location;
        if( loc_var ) {
            target_location = read_var_value( *loc_var, d ).tripoint();
        } else {
            target_location = d.actor( is_npc )->pos_abs();
        }
        std::vector<item_location> items;
        map &here = get_map();
        tripoint_bub_ms center = here.get_bub( target_location );
        int max_radius = dov_max_radius.evaluate( d );
        int min_radius = dov_min_radius.evaluate( d );
        for( const tripoint_bub_ms &pos : here.points_in_radius( center, max_radius ) ) {
            if( rl_dist( center, pos ) >= min_radius && here.inbounds( pos ) ) {
                for( item &it : here.i_at( pos ) ) {
                    items.emplace_back( map_cursor( pos ), &it );
                }
            }
        }
        Character *guy = d.actor( is_npc )->get_character();
        guy = guy ? guy : &get_player_character();
        const auto f = [d, guy, title, center, min_radius,
           max_radius, &here]( const item_location_filter & filter ) {
            inventory_filter_preset preset( filter );
            inventory_pick_selector inv_s( *guy, preset );
            inv_s.set_title( title.evaluate( d ) );
            inv_s.set_display_stats( false );
            inv_s.clear_items();
            for( const tripoint_bub_ms &pos : here.points_in_radius( center, max_radius ) ) {
                if( rl_dist( center, pos ) >= min_radius ) {
                    inv_s.add_map_items( pos );
                }
            }
            if( inv_s.empty() ) {
                popup( _( "You don't have the necessary item at hand." ), PF_GET_KEY );
                return item_location();
            }
            return inv_s.execute();
        };
        const item_menu_mul f_mul = [d, guy, title, center, min_radius,
           max_radius, &here]( const item_location_filter & filter ) {
            inventory_filter_preset preset( filter );
            inventory_multiselector inv_s( *guy, preset );
            inv_s.set_title( title.evaluate( d ) );
            inv_s.set_display_stats( false );
            inv_s.clear_items();
            for( const tripoint_bub_ms &pos : here.points_in_radius( center, max_radius ) ) {
                if( rl_dist( center, pos ) >= min_radius ) {
                    inv_s.add_map_items( pos );
                }
            }
            if( inv_s.empty() ) {
                popup( _( "You don't have the necessary item at hand." ), PF_GET_KEY );
                return drop_locations();
            }
            return inv_s.execute();
        };
        run_item_eocs( d, is_npc, items, option.evaluate( d ), true_eocs, false_eocs, data,
                       f, f_mul );
    };
}

talk_effect_fun_t::func f_map_run_eocs( const JsonObject &jo, std::string_view member,
                                        std::string_view src, bool is_npc )
{
    std::vector<effect_on_condition_id> eocs = load_eoc_vector( jo, member, src );
    std::optional<var_info> target_var;
    if( jo.has_member( "target_var" ) ) {
        target_var = read_var_info( jo.get_object( "target_var" ) );
    }
    std::function<bool( const_dialogue const & )> cond;
    read_condition( jo, "condition", cond, true );
    dbl_or_var range = get_dbl_or_var( jo, "range", false, 1 );

    var_info store_coordinates_in;
    if( jo.has_member( "store_coordinates_in" ) ) {
        store_coordinates_in = read_var_info( jo.get_member( "store_coordinates_in" ) );
    }
    bool stop_at_first = jo.get_bool( "stop_at_first", true );

    return [is_npc, eocs, target_var, cond, range, store_coordinates_in,
            stop_at_first]( dialogue & d ) {

        tripoint_abs_ms pos;
        if( target_var.has_value() ) {
            pos = read_var_value( *target_var, d ).tripoint();
        } else {
            pos = d.actor( is_npc )->pos_abs();
        }

        std::vector<tripoint_abs_ms> adjacent = closest_points_first( pos, range.evaluate( d ) );

        for( tripoint_abs_ms point : adjacent ) {
            write_var_value( store_coordinates_in.type, store_coordinates_in.name, &d, point );
            for( effect_on_condition_id eoc_id : eocs ) {
                if( cond( d ) ) {
                    eoc_id->activate( d );
                    if( stop_at_first ) {
                        return;
                    }
                }
            }
        }
    };
}

talk_effect_fun_t::func f_set_talker( const JsonObject &jo, std::string_view member,
                                      std::string_view, bool is_npc )
{
    var_info var = read_var_info( jo.get_object( member ) );
    var_type type = var.type;
    std::string var_name = var.name;
    return [is_npc, var, type, var_name]( dialogue & d ) {
        int id = d.actor( is_npc )->getID().get_value();
        // stringify for `run_eocs` - see get_talker() above
        write_var_value( type, var_name, &d, std::to_string( id ) );
    };
}

talk_effect_fun_t::func f_weighted_list_eocs( const JsonObject &jo,
        std::string_view member, std::string_view src )
{
    std::vector<std::pair<effect_on_condition_id, dbl_or_var>> eoc_pairs;
    for( JsonArray ja : jo.get_array( member ) ) {
        JsonValue eoc = ja.next_value();
        dbl_or_var eoc_weight;
        if( ja.test_int() ) {
            eoc_weight.min = dbl_or_var_part{ ja.next_int() };
        } else {
            eoc_weight.min = get_dbl_or_var_part( ja.next_value() );
        }
        eoc_pairs.emplace_back( effect_on_conditions::load_inline_eoc( eoc, src ),
                                eoc_weight );
    }
    return [eoc_pairs]( dialogue & d ) {
        weighted_int_list<effect_on_condition_id> eocs;
        for( const std::pair<effect_on_condition_id, dbl_or_var> &eoc_pair :
             eoc_pairs ) {
            eocs.add( eoc_pair.first, eoc_pair.second.evaluate( d ) );
        }
        effect_on_condition_id picked_eoc = *eocs.pick();
        dialogue newDialog( d );
        picked_eoc->activate( newDialog );
    };
}

talk_effect_fun_t::func f_if( const JsonObject &jo, std::string_view member,
                              std::string_view src )
{
    std::function<bool( const_dialogue const & )> cond;
    talk_effect_t then_effect;
    talk_effect_t else_effect;
    read_condition( jo, std::string( member ), cond, false );
    then_effect.load_effect( jo, "then", src );
    if( jo.has_member( "else" ) || jo.has_array( "else" ) ) {
        else_effect.load_effect( jo, "else", src );
    }

    return [cond, then_effect, else_effect]( dialogue & d ) {
        if( cond( d ) ) {
            then_effect.apply( d );
        } else {
            else_effect.apply( d );
        }
    };
}

talk_effect_fun_t::func f_switch( const JsonObject &jo, std::string_view member,
                                  std::string_view src )
{
    dbl_or_var eoc_switch = get_dbl_or_var( jo, member );
    std::vector<std::pair<dbl_or_var, talk_effect_t>> case_pairs;
    for( const JsonValue jv : jo.get_array( "cases" ) ) {
        JsonObject array_case = jv.get_object();
        talk_effect_t case_effect;
        case_effect.load_effect( array_case, "effect", src );
        case_pairs.emplace_back( get_dbl_or_var( array_case, "case" ), case_effect );
    }
    return [eoc_switch, case_pairs]( dialogue & d ) {
        const double switch_int = eoc_switch.evaluate( d );
        talk_effect_t case_effect;
        for( const std::pair<dbl_or_var, talk_effect_t> &case_pair :
             case_pairs ) {
            if( switch_int >= case_pair.first.evaluate( d ) ) {
                case_effect = case_pair.second;
            }
        }
        case_effect.apply( d );
    };
}

talk_effect_fun_t::func f_foreach( const JsonObject &jo, std::string_view member,
                                   std::string_view src )
{
    std::string type = jo.get_string( member.data() );
    var_info itr = read_var_info( jo.get_object( "var" ) );
    talk_effect_t effect;
    effect.load_effect( jo, "effect", src );
    std::string target;
    std::vector<str_or_var> array;
    if( jo.has_string( "target" ) ) {
        target = jo.get_string( "target" );
    } else if( jo.has_array( "target" ) ) {
        for( const JsonValue &jv : jo.get_array( "target" ) ) {
            array.emplace_back( get_str_or_var( jv, "target" ) );
        }
    }
    return [type, itr, effect, target, array]( dialogue & d ) {
        std::vector<std::string> list;

        if( type == "ids" ) {
            if( target == "bodypart" ) {
                for( const body_part_type &bp : body_part_type::get_all() ) {
                    list.push_back( bp.id.str() );
                }
            } else if( target == "flag" ) {
                for( const json_flag &f : json_flag::get_all() ) {
                    list.push_back( f.id.str() );
                }
            } else if( target == "trait" ) {
                for( const mutation_branch &m : mutation_branch::get_all() ) {
                    list.push_back( m.id.str() );
                }
            } else if( target == "vitamin" ) {
                for( const std::pair<const vitamin_id, vitamin> &v : vitamin::all() ) {
                    list.push_back( v.first.str() );
                }
            }
        } else if( type == "item_group" ) {
            item_group_id ig( target );
            for( const itype *type : item_group::every_possible_item_from( ig ) ) {
                list.push_back( type->get_id().str() );
            }
        } else if( type == "monstergroup" ) {
            mongroup_id mg( target );
            for( const auto &m : MonsterGroupManager::GetMonstersFromGroup( mg, true ) ) {
                list.push_back( m.str() );
            }
        } else if( type == "array" ) {
            for( const str_or_var &v : array ) {
                list.emplace_back( v.evaluate( d ) );
            }
        }

        for( std::string_view str : list ) {
            write_var_value( itr.type, itr.name, &d, str.data() );
            effect.apply( d );
        }
    };
}

talk_effect_fun_t::func f_roll_remainder( const JsonObject &jo,
        std::string_view member, std::string_view src, bool is_npc )
{
    std::vector<str_or_var> list;
    for( JsonValue jv : jo.get_array( member ) ) {
        list.emplace_back( get_str_or_var( jv, member ) );
    }
    str_or_var type = get_str_or_var( jo.get_member( "type" ), "type", true );
    translation_or_var message;
    if( jo.has_member( "message" ) ) {
        message = get_translation_or_var( jo.get_member( "message" ), "message", true );
    } else {
        message.str_val = translation();
    }
    std::vector<effect_on_condition_id> true_eocs = load_eoc_vector( jo, "true_eocs", src );
    std::vector<effect_on_condition_id> false_eocs = load_eoc_vector( jo, "false_eocs", src );

    return [list, type, is_npc, true_eocs, false_eocs, message]( dialogue const & d ) {
        std::vector<std::string> not_had;
        for( const str_or_var &cur_string : list ) {
            if( type.evaluate( d ) == "bionic" ) {
                if( !d.actor( is_npc )->has_bionic( bionic_id( cur_string.evaluate( d ) ) ) ) {
                    not_had.push_back( cur_string.evaluate( d ) );
                }
            } else if( type.evaluate( d ) == "mutation" ) {
                if( !d.actor( is_npc )->has_trait( trait_id( cur_string.evaluate( d ) ) ) ) {
                    not_had.push_back( cur_string.evaluate( d ) );
                }
            } else if( type.evaluate( d ) == "spell" ) {
                if( d.actor( is_npc )->get_spell_level( spell_id( cur_string.evaluate( d ) ) ) == - 1 ) {
                    not_had.push_back( cur_string.evaluate( d ) );
                }
            } else if( type.evaluate( d ) == "recipe" ) {
                if( !d.actor( is_npc )->has_recipe( recipe_id( cur_string.evaluate( d ) ) ) ) {
                    not_had.push_back( cur_string.evaluate( d ) );
                }
            } else {
                debugmsg( "Invalid roll remainder type.  %s", d.get_callstack() );
            }
        }
        if( !not_had.empty() ) {
            int index = rng( 0, not_had.size() - 1 );
            std::string cur_choice = not_had[index];
            std::string name;
            if( type.evaluate( d ) == "bionic" ) {
                bionic_id bionic( cur_choice );
                d.actor( is_npc )->add_bionic( bionic );
                name = bionic->name.translated();
            } else if( type.evaluate( d ) == "mutation" ) {
                trait_id trait( cur_choice );
                d.actor( is_npc )->set_mutation( trait );
                name = trait->name();
            } else if( type.evaluate( d ) == "spell" ) {
                spell_id spell( cur_choice );
                d.actor( is_npc )->set_spell_level( spell, 1 );
                name = spell->name.translated();
            } else if( type.evaluate( d ) == "recipe" ) {
                recipe_id recipe( cur_choice );
                d.actor( is_npc )->learn_recipe( recipe );
                name = recipe->result_name();
            } else {
                debugmsg( "Invalid roll remainder type.  %s", d.get_callstack() );
            }
            std::string cur_message = message.evaluate( d );
            if( !cur_message.empty() ) {
                Character *target = d.actor( is_npc )->get_character();
                if( target ) {
                    target->add_msg_if_player( cur_message, name );
                }
            }
            run_eoc_vector( true_eocs, d );
        } else {
            run_eoc_vector( false_eocs, d );
        }
    };
}

talk_effect_fun_t::func f_set_fac_relation( const JsonObject &jo, std::string_view member,
        std::string_view, bool is_npc )
{
    str_or_var new_relation = get_str_or_var( jo.get_member( member ), member, true );
    const bool should_set_value = jo.get_bool( "set_value_to", true );
    return [is_npc, new_relation, should_set_value]( dialogue & d ) {
        std::string relationship_rule = new_relation.evaluate( d );
        auto rel_map_iter = npc_factions::relation_strs.find( relationship_rule );
        if( rel_map_iter == npc_factions::relation_strs.end() ) {
            debugmsg( "Invalid relationship string: %s", relationship_rule );
            return;
        } else {
            d.actor( is_npc )->set_fac_relation( d.actor( !is_npc )->get_character(),
                                                 rel_map_iter->second, should_set_value );
        }
    };
}

talk_effect_fun_t::func f_add_morale( const JsonObject &jo, std::string_view member,
                                      std::string_view, bool is_npc )
{
    str_or_var new_type = get_str_or_var( jo.get_member( member ), member, true );
    dbl_or_var dov_bonus = get_dbl_or_var( jo, "bonus" );
    dbl_or_var dov_max_bonus = get_dbl_or_var( jo, "max_bonus" );
    duration_or_var dov_duration = get_duration_or_var( jo, "duration", false, 1_hours );
    duration_or_var dov_decay_start = get_duration_or_var( jo, "decay_start", false, 30_minutes );
    const bool capped = jo.get_bool( "capped", false );
    return [is_npc, new_type, dov_bonus, dov_max_bonus, dov_duration, dov_decay_start,
            capped]( dialogue & d ) {
        d.actor( is_npc )->add_morale( morale_type( new_type.evaluate( d ) ),
                                       dov_bonus.evaluate( d ),
                                       dov_max_bonus.evaluate( d ),
                                       dov_duration.evaluate( d ),
                                       dov_decay_start.evaluate( d ),
                                       capped );
    };
}

talk_effect_fun_t::func f_lose_morale( const JsonObject &jo, std::string_view member,
                                       std::string_view, bool is_npc )
{
    str_or_var old_morale = get_str_or_var( jo.get_member( member ), member, true );
    return [is_npc, old_morale]( dialogue const & d ) {
        d.actor( is_npc )->remove_morale( morale_type( old_morale.evaluate( d ) ) );
    };
}

talk_effect_fun_t::func f_add_faction_trust( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    dbl_or_var dov = get_dbl_or_var( jo, member );
    return [dov]( dialogue & d ) {
        d.actor( true )->get_faction()->trusts_u += dov.evaluate( d );
    };
}

talk_effect_fun_t::func f_custom_light_level( const JsonObject &jo,
        std::string_view member, std::string_view )
{
    dbl_or_var dov = get_dbl_or_var( jo, member, true );
    duration_or_var dov_length = get_duration_or_var( jo, "length", false, 0_seconds );
    str_or_var key;
    if( jo.has_member( "key" ) ) {
        key = get_str_or_var( jo.get_member( "key" ), "key", false, "" );
    } else {
        key.str_val = "";
    }
    return [dov_length, dov, key]( dialogue & d ) {
        get_timed_events().add( timed_event_type::CUSTOM_LIGHT_LEVEL,
                                calendar::turn + dov_length.evaluate( d ) +
                                1_seconds/*We add a second here because this will get ticked on the turn its applied before it has an effect*/,
                                -1, dov.evaluate( d ), key.evaluate( d ) );
    };
}

talk_effect_fun_t::func f_knockback( const JsonObject &jo, std::string_view member,
                                     std::string_view, bool is_npc )
{
    dbl_or_var force = get_dbl_or_var( jo, member, false, 0 );
    dbl_or_var stun = get_dbl_or_var( jo, "stun", false, 0 );
    dbl_or_var dam_mult = get_dbl_or_var( jo, "dam_mult", false, 0 );

    std::optional<var_info> target_var;
    if( jo.has_member( "target_var" ) ) {
        target_var = read_var_info( jo.get_object( "target_var" ) );
    }

    std::optional<var_info> direction_var;
    if( jo.has_member( "direction_var" ) ) {
        direction_var = read_var_info( jo.get_object( "direction_var" ) );
    }

    return [force, stun, dam_mult, target_var, direction_var, is_npc]( dialogue & d ) {
        map &here = get_map();
        tripoint_bub_ms target_pos;
        if( target_var.has_value() ) {
            tripoint_abs_ms abs_ms = read_var_value( *target_var, d ).tripoint();
            target_pos = here.get_bub( abs_ms );
        } else {
            target_pos = d.actor( is_npc )->pos_bub( here );
        }

        tripoint_bub_ms direction_pos;
        if( direction_var.has_value() ) {
            tripoint_abs_ms abs_ms = read_var_value( *direction_var, d ).tripoint();
            direction_pos = here.get_bub( abs_ms );
        } else {
            direction_pos = d.actor( is_npc )->pos_bub( here );

            point d2( rng( -1, 1 ), rng( -1, 1 ) );

            // if we pass target_pos == direction_pos to knockback()->continue_line() the game gonna crash
            while( d2 == point::zero ) {
                d2 = point( rng( -1, 1 ), rng( -1, 1 ) );
            }

            direction_pos += d2;
        }

        g->knockback( direction_pos, target_pos, force.evaluate( d ), stun.evaluate( d ),
                      dam_mult.evaluate( d ) );
    };
}

talk_effect_fun_t::func f_give_equipment( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    JsonObject jobj = jo.get_object( member );
    int allowance = 0;
    std::vector<trial_mod> debt_modifiers;
    if( jobj.has_int( "allowance" ) ) {
        allowance = jobj.get_int( "allowance" );
    } else if( jobj.has_array( "allowance" ) ) {
        for( JsonArray jmod : jobj.get_array( "allowance" ) ) {
            trial_mod this_modifier;
            this_modifier.first = jmod.next_string();
            this_modifier.second = jmod.next_int();
            debt_modifiers.push_back( this_modifier );
        }
    }
    return [debt_modifiers, allowance]( dialogue const & d ) {
        int debt = allowance;
        for( const trial_mod &this_mod : debt_modifiers ) {
            if( this_mod.first == "TOTAL" ) {
                debt *= this_mod.second;
            } else {
                debt += parse_mod( d, this_mod.first, this_mod.second );
            }
        }
        if( npc *p = d.actor( true )->get_npc() ) {
            talk_function::give_equipment_allowance( *p, debt );
        }
    };
}


talk_effect_fun_t::func f_deal_damage( const JsonObject &jo, std::string_view member,
                                       std::string_view, bool is_npc )
{
    str_or_var dmg_type = get_str_or_var( jo.get_member( member ), member );
    dbl_or_var dmg_amount = get_dbl_or_var( jo, "amount", false, 0 );
    dbl_or_var arpen = get_dbl_or_var( jo, "arpen", false, 0 );
    dbl_or_var arpen_mult = get_dbl_or_var( jo, "arpen_mult", false, 1 );
    dbl_or_var dmg_mult = get_dbl_or_var( jo, "dmg_mult", false, 1 );

    dbl_or_var dbl_min_hit = get_dbl_or_var( jo, "min_hit", false, -1 );
    dbl_or_var dbl_max_hit = get_dbl_or_var( jo, "max_hit", false, -1 );
    dbl_or_var dbl_hit_roll = get_dbl_or_var( jo, "hit_roll", false, 0 );
    bool can_attack_high = jo.get_bool( "can_attack_high", true );


    str_or_var bodypart;

    if( jo.has_member( "bodypart" ) ) {
        bodypart = get_str_or_var( jo.get_member( "bodypart" ), "bodypart", false, "RANDOM" );
    } else {
        bodypart.str_val = "RANDOM";
    }

    return [is_npc, dmg_type, dmg_amount, bodypart, arpen, arpen_mult, dmg_mult, dbl_min_hit,
            dbl_max_hit, dbl_hit_roll, can_attack_high]( dialogue & d ) {

        damage_instance dmg_inst;
        damage_type_id damage_type = damage_type_id( dmg_type.evaluate( d ) );
        std::string const bp_str = bodypart.evaluate( d );
        bodypart_id bp;

        if( d.actor( is_npc )->get_character() ) {
            if( bp_str == "RANDOM" ) {
                Character &guy = *d.actor( is_npc )->get_character();
                int min_hit = dbl_min_hit.evaluate( d );
                int max_hit = dbl_max_hit.evaluate( d );
                int hit_roll = dbl_hit_roll.evaluate( d );

                if( max_hit == -1 ) {
                    max_hit = guy.get_max_hitsize_bodypart()->hit_size;
                }
                bp = guy.select_body_part( min_hit, max_hit, can_attack_high, hit_roll );
            } else {
                bp = bodypart_id( bp_str );
            }
        }

        if( d.actor( is_npc )->get_monster() ) {
            bp = bodypart_str_id::NULL_ID();
        }

        dmg_inst.add_damage( damage_type, dmg_amount.evaluate( d ), arpen.evaluate( d ),
                             arpen_mult.evaluate( d ), dmg_mult.evaluate( d ), 1, 1 );
        d.actor( is_npc )->deal_damage( d.actor( is_npc )->get_creature(), bp, dmg_inst );
    };
}

talk_effect_fun_t::func f_spawn_monster( const JsonObject &jo, std::string_view member,
        std::string_view src, bool is_npc )
{
    const map &here = get_map();

    bool group = jo.get_bool( "group", false );
    bool single_target = jo.get_bool( "single_target", false );
    str_or_var monster_id = get_str_or_var( jo.get_member( member ), member );
    dbl_or_var dov_target_range = get_dbl_or_var( jo, "target_range", false, 0 );
    dbl_or_var dov_hallucination_count = get_dbl_or_var( jo, "hallucination_count", false, 0 );
    dbl_or_var dov_real_count = get_dbl_or_var( jo, "real_count", false, 0 );
    dbl_or_var dov_min_radius = get_dbl_or_var( jo, "min_radius", false, 1 );
    dbl_or_var dov_max_radius = get_dbl_or_var( jo, "max_radius", false, 10 );
    bool summoner_is_alpha = jo.get_bool( "summoner_is_alpha", false );
    bool summoner_is_beta = jo.get_bool( "summoner_is_beta", false );
    std::unordered_map<std::string, str_or_var> set_mon_var;
    if( jo.has_object( "mon_variables" ) ) {
        const JsonObject &variables = jo.get_object( "mon_variables" );
        for( const JsonMember &jv : variables ) {
            set_mon_var[jv.name()] = get_str_or_var( jv, jv.name(), true );
        }
    }

    const bool outdoor_only = jo.get_bool( "outdoor_only", false );
    const bool indoor_only = jo.get_bool( "indoor_only", false );
    if( indoor_only && outdoor_only ) {
        jo.throw_error( "Cannot be outdoor_only and indoor_only at the same time." );
    }
    const bool open_air_allowed = jo.get_bool( "open_air_allowed", false );
    const bool temporary_drop_items = jo.get_bool( "temporary_drop_items", false );
    const bool friendly = jo.get_bool( "friendly", false );

    duration_or_var dov_lifespan = get_duration_or_var( jo, "lifespan", false, 0_seconds );
    std::optional<var_info> target_var;
    if( jo.has_member( "target_var" ) ) {
        target_var = read_var_info( jo.get_object( "target_var" ) );
    }
    translation spawn_message;
    jo.read( "spawn_message", spawn_message );
    translation spawn_message_plural;
    jo.read( "spawn_message_plural", spawn_message_plural );
    std::vector<effect_on_condition_id> true_eocs = load_eoc_vector( jo, "true_eocs", src );
    std::vector<effect_on_condition_id> false_eocs = load_eoc_vector( jo, "false_eocs", src );
    return [monster_id, dov_target_range, dov_hallucination_count, dov_real_count, dov_min_radius,
                        dov_max_radius, outdoor_only, indoor_only, group, single_target, dov_lifespan, target_var,
                        spawn_message, spawn_message_plural, true_eocs, false_eocs, open_air_allowed, temporary_drop_items,
                friendly, summoner_is_alpha, summoner_is_beta, set_mon_var, is_npc, &here]( dialogue & d ) {
        monster target_monster;
        std::vector<Creature *> target_monsters;
        mongroup_id target_mongroup;
        bool use_target_monster = single_target;

        if( group ) {
            if( monster_id.evaluate( d ).empty() ) {
                debugmsg( "Cannot use group without a valid monstergroup.  %s", d.get_callstack() );
            }
            if( single_target ) {
                target_monster = monster( MonsterGroupManager::GetRandomMonsterFromGroup( mongroup_id(
                                              monster_id.evaluate( d ) ) ) );
            } else {
                target_mongroup = mongroup_id( monster_id.evaluate( d ) );
            }
        } else if( monster_id.evaluate( d ).empty() ) {
            int target_range = dov_target_range.evaluate( d );
            if( single_target ) {
                // Find a hostile creature in range to be used to create a hallucination or a copy of
                Creature *copy = g->get_creature_if( [target_range]( const Creature & critter ) -> bool {
                    bool not_self = get_player_character().pos_bub() != critter.pos_bub();
                    bool in_range = std::round( rl_dist_exact( get_player_character().pos_bub(), critter.pos_bub() ) ) <= target_range;
                    bool valid_target = get_player_character().attitude_to( critter ) == Creature::Attitude::HOSTILE;
                    return not_self && in_range && valid_target;
                } );
                if( copy == nullptr ) {
                    run_eoc_vector( false_eocs, d );
                    return;
                }
                target_monster = *copy->as_monster();
            } else {
                // Find all hostile creatures in range to be used to create hallucinations or copies of
                std::vector<Creature *> monsters_in_range = g->get_creatures_if( [target_range](
                const Creature & critter ) -> bool {
                    bool not_self = get_player_character().pos_bub() != critter.pos_bub();
                    bool in_range = std::round( rl_dist_exact( get_player_character().pos_bub(), critter.pos_bub() ) ) <= target_range;
                    bool valid_target = get_player_character().attitude_to( critter ) == Creature::Attitude::HOSTILE;
                    return not_self && in_range && valid_target;
                } );
                int valid_monsters = monsters_in_range.size();
                if( valid_monsters == 0 ) {
                    run_eoc_vector( false_eocs, d );
                    return;
                } else if( valid_monsters == 1 ) {
                    Creature *copy = monsters_in_range[0];
                    target_monster = *copy->as_monster();
                    use_target_monster = true;
                } else {
                    target_monsters = monsters_in_range;
                }
            }
        } else {
            if( single_target ) {
                debugmsg( "single_target doesn't need to be defined for a singlular monster_id.  %s",
                          d.get_callstack() );
            }
            target_monster = monster( mtype_id( monster_id.evaluate( d ) ) );
            use_target_monster = true;
        }
        int min_radius = dov_min_radius.evaluate( d );
        int max_radius = dov_max_radius.evaluate( d );
        int real_count = dov_real_count.evaluate( d );
        int hallucination_count = dov_hallucination_count.evaluate( d );
        std::optional<time_duration> lifespan;
        tripoint_bub_ms target_pos = d.actor( is_npc )->pos_bub( here );
        if( target_var.has_value() ) {
            target_pos = here.get_bub( read_var_value( *target_var, d ).tripoint() );
        }
        int visible_spawns = 0;
        int spawns = 0;
        for( int i = 0; i < hallucination_count; i++ ) {
            tripoint_bub_ms spawn_point;
            if( !use_target_monster ) {
                if( group ) {
                    target_monster = monster( MonsterGroupManager::GetRandomMonsterFromGroup( target_mongroup ) );
                } else {
                    Creature *copy = target_monsters[ rng( 0, target_monsters.size() - 1 ) ];
                    target_monster = *copy->as_monster();
                }
            }
            if( g->find_nearby_spawn_point( target_pos, target_monster.type->id, min_radius,
                                            max_radius, spawn_point, outdoor_only, indoor_only, open_air_allowed ) ) {
                lifespan = dov_lifespan.evaluate( d );
                if( lifespan.value() == 0_seconds ) {
                    lifespan.reset();
                }
                if( g->spawn_hallucination( spawn_point, target_monster.type->id, lifespan ) ) {
                    Creature *critter = get_creature_tracker().creature_at( spawn_point );
                    if( critter ) {
                        if( friendly ) {
                            critter->as_monster()->friendly = -1;
                        }
                        spawns++;
                        if( get_avatar().sees( here, *critter ) ) {
                            visible_spawns++;
                        }
                    }
                }
            }
        }
        for( int i = 0; i < real_count; i++ ) {
            tripoint_bub_ms spawn_point;
            if( !use_target_monster ) {
                if( group ) {
                    target_monster = monster( MonsterGroupManager::GetRandomMonsterFromGroup( target_mongroup ) );
                } else {
                    Creature *copy = target_monsters[ rng( 0, target_monsters.size() - 1 ) ];
                    target_monster = *copy->as_monster();
                }
            }
            if( g->find_nearby_spawn_point( target_pos, target_monster.type->id, min_radius,
                                            max_radius, spawn_point, outdoor_only, indoor_only, open_air_allowed ) ) {
                monster *spawned = g->place_critter_at( target_monster.type->id, spawn_point );
                if( spawned ) {
                    if( friendly ) {
                        spawned->friendly = -1;
                    }
                    if( summoner_is_alpha && d.actor( false )->get_creature() != nullptr ) {
                        spawned->set_summoner( d.actor( false )->get_creature() );
                    }
                    if( summoner_is_beta && d.actor( true )->get_creature() != nullptr ) {
                        spawned->set_summoner( d.actor( true )->get_creature() );
                    }
                    if( !set_mon_var.empty() ) {
                        for( const auto &val : set_mon_var ) {
                            // FIXME: typed variables
                            spawned->set_value( val.first, diag_value::legacy_value{ val.second.evaluate( d, true ) } );
                        }
                    }
                    spawns++;
                    if( get_avatar().sees( here, *spawned ) ) {
                        visible_spawns++;
                    }
                    lifespan = dov_lifespan.evaluate( d );
                    if( lifespan.value() > 0_seconds ) {
                        spawned->set_summon_time( lifespan.value() );
                        // Temporary monsters shouldn't drop items unless told to
                        spawned->no_extra_death_drops = !temporary_drop_items;
                        spawned->no_corpse_quiet = !temporary_drop_items;
                    }
                }
            }
        }
        if( visible_spawns > 1 && !spawn_message_plural.empty() ) {
            get_avatar().add_msg_if_player( m_bad, spawn_message_plural );
        } else if( visible_spawns > 0 && !spawn_message.empty() ) {
            get_avatar().add_msg_if_player( m_bad, spawn_message );
        }
        if( spawns > 0 ) {
            run_eoc_vector( true_eocs, d );
        } else {
            run_eoc_vector( false_eocs, d );
        }
    };
}

talk_effect_fun_t::func f_spawn_npc( const JsonObject &jo, std::string_view member,
                                     std::string_view src, bool is_npc )
{
    const map &here = get_map();

    str_or_var sov_npc_class = get_str_or_var( jo.get_member( member ), member );
    str_or_var unique_id;
    if( jo.has_member( "unique_id" ) ) {
        unique_id = get_str_or_var( jo.get_member( "unique_id" ), "unique_id" );
    } else {
        unique_id.str_val = "";
    }
    std::vector<str_or_var> traits;
    for( JsonValue jv : jo.get_array( "traits" ) ) {
        str_or_var entry = get_str_or_var( jv, "traits" );
        traits.emplace_back( entry );
    }

    dbl_or_var dov_hallucination_count = get_dbl_or_var( jo, "hallucination_count", false, 0 );
    dbl_or_var dov_real_count = get_dbl_or_var( jo, "real_count", false, 0 );
    dbl_or_var dov_min_radius = get_dbl_or_var( jo, "min_radius", false, 1 );
    dbl_or_var dov_max_radius = get_dbl_or_var( jo, "max_radius", false, 10 );

    const bool open_air_allowed = jo.get_bool( "open_air_allowed", false );
    const bool outdoor_only = jo.get_bool( "outdoor_only", false );
    const bool indoor_only = jo.get_bool( "indoor_only", false );
    if( indoor_only && outdoor_only ) {
        jo.throw_error( "Cannot be outdoor_only and indoor_only at the same time." );
    }

    duration_or_var dov_lifespan = get_duration_or_var( jo, "lifespan", false, 0_seconds );
    std::optional<var_info> target_var;
    if( jo.has_member( "target_var" ) ) {
        target_var = read_var_info( jo.get_object( "target_var" ) );
    }
    translation spawn_message;
    jo.read( "spawn_message", spawn_message );
    translation spawn_message_plural;
    jo.read( "spawn_message_plural", spawn_message_plural );
    std::vector<effect_on_condition_id> true_eocs = load_eoc_vector( jo, "true_eocs", src );
    std::vector<effect_on_condition_id> false_eocs = load_eoc_vector( jo, "false_eocs", src );
    return [sov_npc_class, unique_id, traits, dov_hallucination_count, dov_real_count,
                           dov_min_radius,
                           dov_max_radius, outdoor_only, indoor_only, dov_lifespan, target_var, spawn_message,
                   spawn_message_plural, true_eocs, false_eocs, open_air_allowed, is_npc, &here]( dialogue & d ) {
        int min_radius = dov_min_radius.evaluate( d );
        int max_radius = dov_max_radius.evaluate( d );
        int real_count = dov_real_count.evaluate( d );
        int hallucination_count = dov_hallucination_count.evaluate( d );
        string_id<npc_template> cur_npc_class( sov_npc_class.evaluate( d ) );
        std::string cur_unique_id = unique_id.evaluate( d );
        std::vector<trait_id> cur_traits;
        cur_traits.reserve( traits.size() ); // Reserve space for all elements in traits
        for( const str_or_var &cur_trait : traits ) {
            cur_traits.emplace_back( cur_trait.evaluate( d ) );
        }
        std::optional<time_duration> lifespan;
        tripoint_bub_ms target_pos = d.actor( is_npc )->pos_bub( here );
        if( target_var.has_value() ) {
            target_pos = here.get_bub( read_var_value( *target_var, d ).tripoint() );
        }
        int visible_spawns = 0;
        int spawns = 0;
        for( int i = 0; i < real_count; i++ ) {
            tripoint_bub_ms spawn_point;
            if( g->find_nearby_spawn_point( target_pos, min_radius,
                                            max_radius, spawn_point, outdoor_only, indoor_only, open_air_allowed ) ) {
                lifespan = dov_lifespan.evaluate( d );
                if( lifespan.value() == 0_seconds ) {
                    lifespan.reset();
                }
                if( g->spawn_npc( spawn_point, cur_npc_class, cur_unique_id, cur_traits, lifespan ) ) {
                    Creature *guy = get_creature_tracker().creature_at( spawn_point );
                    if( guy ) {
                        spawns++;
                        if( get_avatar().sees( here, *guy ) ) {
                            visible_spawns++;
                        }
                    }
                }
            }
        }
        cur_traits.emplace_back( trait_HALLUCINATION );
        for( int i = 0; i < hallucination_count; i++ ) {
            tripoint_bub_ms spawn_point;
            if( g->find_nearby_spawn_point( target_pos, min_radius,
                                            max_radius, spawn_point, outdoor_only, indoor_only, open_air_allowed ) ) {
                lifespan = dov_lifespan.evaluate( d );
                if( lifespan.value() == 0_seconds ) {
                    lifespan.reset();
                }
                std::string empty;
                if( g->spawn_npc( spawn_point, cur_npc_class, empty, cur_traits, lifespan ) ) {
                    Creature *guy = get_creature_tracker().creature_at( spawn_point );
                    if( guy ) {
                        spawns++;
                        if( get_avatar().sees( here, *guy ) ) {
                            visible_spawns++;
                        }
                    }
                }
            }
        }
        if( visible_spawns > 1 && !spawn_message_plural.empty() ) {
            get_avatar().add_msg_if_player( m_bad, spawn_message_plural );
        } else if( visible_spawns > 0 && !spawn_message.empty() ) {
            get_avatar().add_msg_if_player( m_bad, spawn_message );
        }
        if( spawns > 0 ) {
            run_eoc_vector( true_eocs, d );
        } else {
            run_eoc_vector( false_eocs, d );
        }
    };
}

talk_effect_fun_t::func f_field( const JsonObject &jo, std::string_view member,
                                 std::string_view, bool is_npc )
{
    str_or_var new_field = get_str_or_var( jo.get_member( member ), member, true );
    dbl_or_var dov_intensity = get_dbl_or_var( jo, "intensity", false, 1 );
    duration_or_var dov_age = get_duration_or_var( jo, "age", false, 1_turns );
    dbl_or_var dov_radius = get_dbl_or_var( jo, "radius", false, 10000000 );

    const bool outdoor_only = jo.get_bool( "outdoor_only", false );
    const bool indoor_only = jo.get_bool( "indoor_only", false );
    const bool hit_player = jo.get_bool( "hit_player", true );

    std::optional<var_info> target_var;
    if( jo.has_member( "target_var" ) ) {
        target_var = read_var_info( jo.get_object( "target_var" ) );
    }
    return [new_field, dov_intensity, dov_age, dov_radius, outdoor_only,
               hit_player, target_var, is_npc, indoor_only]( dialogue & d ) {
        map &here = get_map();

        int radius = dov_radius.evaluate( d );
        int intensity = dov_intensity.evaluate( d );

        tripoint_abs_ms target_pos = d.actor( is_npc )->pos_abs();
        if( target_var.has_value() ) {
            target_pos = read_var_value( *target_var, d ).tripoint();
        }
        for( const tripoint_bub_ms &dest : here.points_in_radius( here.get_bub( target_pos ),
                radius ) ) {
            if( ( !outdoor_only || here.is_outside( dest ) ) && ( !indoor_only ||
                    !here.is_outside( dest ) ) ) {
                here.add_field( dest, field_type_str_id( new_field.evaluate( d ) ), intensity,
                                dov_age.evaluate( d ),
                                hit_player );
            }
        }
    };
}

talk_effect_fun_t::func f_emit( const JsonObject &jo, std::string_view member,
                                std::string_view, bool is_npc )
{
    str_or_var emit = get_str_or_var( jo.get_member( member ), member, true );
    dbl_or_var chance_mult = get_dbl_or_var( jo, "chance_mult", false, 1 );

    std::optional<var_info> target_var;
    if( jo.has_member( "target_var" ) ) {
        target_var = read_var_info( jo.get_object( "target_var" ) );
    }
    return [emit, target_var, chance_mult, is_npc ]( dialogue & d ) {
        map &here = get_map();

        tripoint_abs_ms target_pos = d.actor( is_npc )->pos_abs();
        if( target_var.has_value() ) {
            target_pos = read_var_value( *target_var, d ).tripoint();
        }
        tripoint_bub_ms target = here.get_bub( target_pos );
        here.emit_field( target, emit_id( emit.evaluate( d ) ), chance_mult.evaluate( d ) );
    };
}

talk_effect_fun_t::func f_reveal_map( const JsonObject &jo, std::string_view member,
                                      std::string_view )
{
    var_info target_var = read_var_info( jo.get_object( member ) );
    dbl_or_var radius = get_dbl_or_var( jo, "radius", false, 0 );

    return [ radius, target_var ]( dialogue & d ) {
        tripoint_abs_omt omt = project_to<coords::omt>( read_var_value( target_var, d ).tripoint() );
        overmap_buffer.reveal( omt, radius.evaluate( d ) );
    };
}

talk_effect_fun_t::func f_reveal_route( const JsonObject &jo, std::string_view member,
                                        std::string_view )
{
    var_info from = read_var_info( jo.get_object( member ) );
    var_info to = read_var_info( jo.get_object( "target_var" ) );
    dbl_or_var radius = get_dbl_or_var( jo, "radius", false, 0 );
    bool road_only = jo.get_bool( "road_only", false );

    return [ radius, from, to, road_only ]( dialogue & d ) {
        tripoint_abs_ms from_pos = read_var_value( from, d ).tripoint();
        tripoint_abs_omt omt_from = project_to<coords::omt>( from_pos );
        tripoint_abs_ms to_pos = read_var_value( to, d ).tripoint();
        tripoint_abs_omt omt_to = project_to<coords::omt>( to_pos );

        overmap_buffer.reveal_route( omt_from, omt_to, radius.evaluate( d ), road_only );
    };
}

talk_effect_fun_t::func f_closest_city( const JsonObject &jo, std::string_view member,
                                        std::string_view )
{
    var_info var = read_var_info( jo.get_object( member ) );
    var_type type = var.type;
    std::string var_name = var.name;
    bool known = jo.get_bool( "known", true );

    return [var, type, var_name, known]( dialogue & d ) {
        tripoint_abs_ms loc_ms = read_var_value( var, d ).tripoint();
        tripoint_abs_sm loc_sm = project_to<coords::sm>( loc_ms );

        if( known ) {
            city_reference city = overmap_buffer.closest_known_city( loc_sm );
            if( city ) {
                tripoint_abs_omt city_center_omt = project_to<coords::omt>( city.abs_sm_pos );
                write_var_value( type, var_name, &d, tripoint_abs_ms{ city_center_omt.raw() } );
                write_var_value( var_type::context, "city_name", &d, city.city->name );
                write_var_value( var_type::context, "city_size", &d, city.city->size );
            } else {
                return;
            }
        } else {
            city_reference city = overmap_buffer.closest_city( loc_sm );
            if( city ) {
                tripoint_abs_omt city_center_omt = project_to<coords::omt>( city.abs_sm_pos );
                write_var_value( type, var_name, &d, tripoint_abs_ms{ city_center_omt.raw() } );
                write_var_value( var_type::context, "city_name", &d, city.city->name );
                write_var_value( var_type::context, "city_size", &d, city.city->size );
            }
        }
    };
}

talk_effect_fun_t::func f_teleport( const JsonObject &jo, std::string_view member,
                                    std::string_view, bool is_npc )
{
    var_info target_var = read_var_info( jo.get_object( member ) );
    translation_or_var fail_message;
    if( jo.has_member( "fail_message" ) ) {
        fail_message = get_translation_or_var( jo.get_member( "fail_message" ), "fail_message",
                                               false, translation() );
    } else {
        fail_message.str_val = translation();
    }
    translation_or_var success_message;
    if( jo.has_member( "success_message" ) ) {
        success_message = get_translation_or_var( jo.get_member( "success_message" ), "success_message",
                          false, translation() );
    } else {
        success_message.str_val = translation();
    }
    bool force = jo.get_bool( "force", false );
    bool force_safe = jo.get_bool( "force_safe", false );
    return [is_npc, target_var, fail_message, success_message, force,
            force_safe]( dialogue const & d ) {
        tripoint_abs_ms target_pos = read_var_value( target_var, d ).tripoint();
        Creature *teleporter = d.actor( is_npc )->get_creature();
        if( teleporter ) {
            if( teleport::teleport_to_point( *teleporter, get_map().get_bub( target_pos ), true, false,
                                             false, force, force_safe ) ) {
                teleporter->add_msg_if_player( success_message.evaluate( d ) );
            } else {
                teleporter->add_msg_if_player( fail_message.evaluate( d ) );
            }
        }
        item_location *it = d.actor( is_npc )->get_item();
        if( it && it->get_item() ) {
            map_add_item( *it->get_item(), target_pos );
            add_msg( success_message.evaluate( d ) );
            it->remove_item();
        }
        vehicle *veh = d.actor( is_npc )->get_vehicle();
        if( veh ) {
            if( teleport::teleport_vehicle( *veh, target_pos, force ) ) {
                add_msg( success_message.evaluate( d ) );
            } else {
                add_msg( fail_message.evaluate( d ) );
            }
        }
        zone_data *zone = d.actor( is_npc )->get_zone();
        if( zone ) {
            if( teleport::teleport_zone( *zone, target_pos ) ) {
                add_msg( success_message.evaluate( d ) );
            } else {
                add_msg( fail_message.evaluate( d ) );
            }
        }
    };
}

talk_effect_fun_t::func f_wants_to_talk( bool is_npc )
{
    const map &here = get_map();

    return [is_npc, &here]( dialogue const & d ) {
        npc *p = d.actor( is_npc )->get_npc();
        if( p ) {
            if( p->get_attitude() == NPCATT_TALK ) {
                return;
            }
            if( p->sees( here, get_player_character() ) ) {
                add_msg( _( "%s wants to talk to you." ), p->get_name() );
            }
            p->set_attitude( NPCATT_TALK );
        }
    };
}

talk_effect_fun_t::func f_trigger_event( const JsonObject &jo, std::string_view member,
        std::string_view )
{
    std::string const type_str = jo.get_string( member.data() );
    JsonArray const &jargs = jo.get_array( "args" );

    event_type type = io::string_to_enum<event_type>( type_str );
    std::vector<str_or_var> args;
    args.reserve( jargs.size() );
    for( JsonValue const &jv : jargs ) {
        args.emplace_back( get_str_or_var( jv, "args" ) );
    }

    return [type, args]( dialogue & d ) {
        std::vector<std::string> args_str;
        args_str.reserve( args.size() );
        std::transform( args.cbegin(), args.cend(),
        std::back_inserter( args_str ), [&d]( str_or_var const & sov ) {
            return sov.evaluate( d, true );
        } );
        get_event_bus().send( cata::event::make_dyn( type, args_str ) );
    };
}

} // namespace
} // namespace talk_effect_fun

void talk_effect_t::set_effect_consequence( const talk_effect_fun_t &fun,
        dialogue_consequence con )
{
    effects.push_back( fun );
    guaranteed_consequence = std::max( guaranteed_consequence, con );
}

void talk_effect_t::set_effect_consequence( const std::function<void( npc &p )> &ptr,
        dialogue_consequence con )
{
    talk_effect_fun_t npctalk_setter( ptr );
    set_effect_consequence( npctalk_setter, con );
}

void talk_effect_t::set_effect( const talk_effect_fun_t &fun )
{
    effects.push_back( fun );
    guaranteed_consequence = std::max( guaranteed_consequence, dialogue_consequence::none );
}

void talk_effect_t::set_effect( talkfunction_ptr ptr )
{
    talk_effect_fun_t npctalk_setter( ptr );
    dialogue_consequence response;
    if( ptr == &talk_function::hostile ) {
        response = dialogue_consequence::hostile;
    } else if( ptr == &talk_function::player_weapon_drop ||
               ptr == &talk_function::player_weapon_away ||
               ptr == &talk_function::start_mugging ) {
        response = dialogue_consequence::helpless;
    } else {
        response = dialogue_consequence::none;
    }
    set_effect_consequence( npctalk_setter, response );
}

talk_topic talk_effect_t::apply( dialogue &d ) const
{
    if( d.has_beta ) {
        // Need to get a reference to the mission before effects are applied, because effects can remove the mission
        const mission *miss = d.actor( true )->selected_mission();
        for( const talk_effect_fun_t &effect : effects ) {
            effect( d );
        }
        d.actor( true )->add_opinion( opinion );
        if( miss && ( mission_opinion.trust || mission_opinion.fear ||
                      mission_opinion.value || mission_opinion.anger ) ) {
            const int m_value = d.actor( true )->cash_to_favor( miss->get_value() );
            npc_opinion op;
            op.trust = mission_opinion.trust ? m_value / mission_opinion.trust : 0;
            op.fear = mission_opinion.fear ? m_value / mission_opinion.fear : 0;
            op.value = mission_opinion.value ? m_value / mission_opinion.value : 0;
            op.anger = mission_opinion.anger ? m_value / mission_opinion.anger : 0;
            d.actor( true )->add_opinion( op );
        }
        if( d.actor( true )->turned_hostile() ) {
            d.actor( true )->make_angry();
            return talk_topic( "TALK_DONE" );
        }
    } else {
        for( const talk_effect_fun_t &effect : effects ) {
            effect( d );
        }
    }

    return next_topic;
}

void talk_effect_t::update_missions( dialogue &d )
{
    auto &ma = d.missions_assigned;
    ma.clear();
    if( d.has_beta ) {
        // Update the missions we can talk about (must only be current, non-complete ones)
        for( mission *&mission : d.actor( true )->assigned_missions() ) {
            if( mission->get_assigned_player_id() == d.actor( false )->getID() ) {
                ma.push_back( mission );
            }
        }
    }
}

talk_effect_t::talk_effect_t( const JsonObject &jo, const std::string &member_name,
                              std::string_view src )
{
    load_effect( jo, member_name, src );
    if( jo.has_object( "topic" ) ) {
        next_topic = load_inline_topic( jo.get_object( "topic" ), src );
    } else if( jo.has_string( "topic" ) ) {
        next_topic = talk_topic( jo.get_string( "topic" ) );
    }
}

static const
std::vector<sub_effect_parser>
parsers = {
    { "u_add_effect", "npc_add_effect", jarg::member, &talk_effect_fun::f_add_effect },
    { "u_lose_effect", "npc_lose_effect", jarg::member, &talk_effect_fun::f_remove_effect },
    { "u_add_var", "npc_add_var", jarg::string, &talk_effect_fun::f_add_var },
    { "u_lose_var", "npc_lose_var", jarg::string, &talk_effect_fun::f_remove_var },
    { "u_add_trait", "npc_add_trait", jarg::member, &talk_effect_fun::f_add_trait },
    { "u_lose_trait", "npc_lose_trait", jarg::member, &talk_effect_fun::f_remove_trait },
    { "u_deactivate_trait", "npc_deactivate_trait", jarg::member, &talk_effect_fun::f_deactivate_trait },
    { "u_activate_trait", "npc_activate_trait", jarg::member, &talk_effect_fun::f_activate_trait },
    { "u_mutate", "npc_mutate", jarg::member | jarg::array, &talk_effect_fun::f_mutate },
    { "u_mutate_category", "npc_mutate_category", jarg::member, &talk_effect_fun::f_mutate_category },
    { "u_mutate_towards", "npc_mutate_towards", jarg::member, &talk_effect_fun::f_mutate_towards},
    { "u_set_trait_purifiability", "npc_set_trait_purifiability", jarg::member, &talk_effect_fun::f_set_trait_purifiability},
    { "u_learn_martial_art", "npc_learn_martial_art", jarg::member, &talk_effect_fun::f_learn_martial_art },
    { "u_forget_martial_art", "npc_forget_martial_art", jarg::member, &talk_effect_fun::f_forget_martial_art },
    { "u_location_variable", "npc_location_variable", jarg::object, &talk_effect_fun::f_location_variable },
    { "u_transform_radius", "npc_transform_radius", jarg::member | jarg::array, &talk_effect_fun::f_transform_radius },
    { "u_explosion", "npc_explosion", jarg::member, &talk_effect_fun::f_explosion },
    { "u_query_tile", "npc_query_tile", jarg::member, &talk_effect_fun::f_query_tile },
    { "u_query_omt", "npc_query_omt", jarg::member, &talk_effect_fun::f_query_omt },
    { "u_choose_adjacent_highlight", "npc_choose_adjacent_highlight", jarg::member, &talk_effect_fun::f_choose_adjacent_highlight },
    { "u_set_goal", "npc_set_goal", jarg::member, &talk_effect_fun::f_npc_goal },
    { "u_set_guard_pos", "npc_set_guard_pos", jarg::member, &talk_effect_fun::f_guard_pos },
    { "u_level_spell_class", "npc_level_spell_class", jarg::member, &talk_effect_fun::f_level_spell_class },
    { "u_learn_recipe", "npc_learn_recipe", jarg::member, &talk_effect_fun::f_learn_recipe },
    { "u_forget_recipe", "npc_forget_recipe", jarg::member, &talk_effect_fun::f_forget_recipe },
    { "u_message", "npc_message", jarg::member, &talk_effect_fun::f_message },
    { "u_add_wet", "npc_add_wet", jarg::member | jarg::array, &talk_effect_fun::f_add_wet },
    { "u_assign_activity", "npc_assign_activity", jarg::member, &talk_effect_fun::f_assign_activity },
    { "u_make_sound", "npc_make_sound", jarg::member, &talk_effect_fun::f_make_sound },
    { "u_run_npc_eocs", "npc_run_npc_eocs", jarg::array, &talk_effect_fun::f_run_npc_eocs },
    { "u_run_monster_eocs", "npc_run_monster_eocs", jarg::array, &talk_effect_fun::f_run_monster_eocs },
    { "u_run_vehicle_eocs", "npc_run_vehicle_eocs", jarg::array, &talk_effect_fun::f_run_vehicle_eocs },
    { "u_run_fixed_zone_eocs", "npc_run_fixed_zone_eocs", jarg::array, &talk_effect_fun::f_run_fixed_zone_eocs },
    { "u_run_inv_eocs", "npc_run_inv_eocs", jarg::member, &talk_effect_fun::f_run_inv_eocs },
    { "u_roll_remainder", "npc_roll_remainder", jarg::member, &talk_effect_fun::f_roll_remainder },
    { "u_set_fac_relation", "npc_set_fac_relation", jarg::member, &talk_effect_fun::f_set_fac_relation },
    { "u_add_morale", "npc_add_morale", jarg::member, &talk_effect_fun::f_add_morale },
    { "u_lose_morale", "npc_lose_morale", jarg::member, &talk_effect_fun::f_lose_morale },
    { "u_add_bionic", "npc_add_bionic", jarg::member, &talk_effect_fun::f_add_bionic },
    { "u_lose_bionic", "npc_lose_bionic", jarg::member, &talk_effect_fun::f_lose_bionic },
    { "u_attack", "npc_attack", jarg::member, &talk_effect_fun::f_attack },
    { "u_die", "npc_die", jarg::object, &talk_effect_fun::f_die_advanced},
    { "u_spawn_monster", "npc_spawn_monster", jarg::member, &talk_effect_fun::f_spawn_monster },
    { "u_spawn_npc", "npc_spawn_npc", jarg::member, &talk_effect_fun::f_spawn_npc },
    { "u_set_field", "npc_set_field", jarg::member, &talk_effect_fun::f_field },
    { "u_emit", "npc_emit", jarg::member, &talk_effect_fun::f_emit },
    { "u_teleport", "npc_teleport", jarg::object, &talk_effect_fun::f_teleport },
    { "u_set_flag", "npc_set_flag", jarg::member, &talk_effect_fun::f_set_flag },
    { "u_unset_flag", "npc_unset_flag", jarg::member, &talk_effect_fun::f_unset_flag },
    { "u_set_fault", "npc_set_fault", jarg::member, &talk_effect_fun::f_set_fault },
    { "u_set_random_fault_of_type", "npc_set_random_fault_of_type", jarg::member, &talk_effect_fun::f_set_random_fault_of_type },
    { "u_activate", "npc_activate", jarg::member, &talk_effect_fun::f_activate },
    { "u_consume_item", "npc_consume_item", jarg::member, &talk_effect_fun::f_consume_item },
    { "u_consume_item_sum", "npc_consume_item_sum", jarg::array, &talk_effect_fun::f_consume_item_sum },
    { "u_remove_item_with", "npc_remove_item_with", jarg::member, &talk_effect_fun::f_remove_item_with },
    { "u_bulk_trade_accept", "npc_bulk_trade_accept", jarg::member, &talk_effect_fun::f_bulk_trade_accept },
    { "u_deal_damage", "npc_deal_damage", jarg::member, &talk_effect_fun::f_deal_damage },
    { "u_bulk_donate", "npc_bulk_donate", jarg::member, &talk_effect_fun::f_bulk_trade_accept },
    { "u_cast_spell", "npc_cast_spell", jarg::member, &talk_effect_fun::f_cast_spell },
    { "u_map_run_eocs", "npc_map_run_eocs", jarg::member, &talk_effect_fun::f_map_run_eocs },
    { "u_map_run_item_eocs", "npc_map_run_item_eocs", jarg::member, &talk_effect_fun::f_map_run_item_eocs },
    { "companion_mission", jarg::string, &talk_effect_fun::f_companion_mission },
    { "copy_var", jarg::member, &talk_effect_fun::f_copy_var },
    { "reveal_map", jarg::object, &talk_effect_fun::f_reveal_map },
    { "reveal_route", jarg::object, &talk_effect_fun::f_reveal_route },
    { "closest_city", jarg::object, &talk_effect_fun::f_closest_city },
    { "u_spend_cash", jarg::member | jarg::array, &talk_effect_fun::f_u_spend_cash },
    { "npc_change_faction", jarg::member, &talk_effect_fun::f_npc_change_faction },
    { "npc_change_class", jarg::member, &talk_effect_fun::f_npc_change_class },
    { "u_faction_rep", jarg::member | jarg::array, &talk_effect_fun::f_change_faction_rep },
    { "add_mission", jarg::member, &talk_effect_fun::f_add_mission },
    { "u_sell_item", jarg::member, &talk_effect_fun::f_u_sell_item },
    { "u_buy_item", jarg::member, &talk_effect_fun::f_u_buy_item },
    { "u_spawn_item", jarg::member, &talk_effect_fun::f_spawn_item },
    { "toggle_npc_rule", jarg::member, &talk_effect_fun::f_toggle_npc_rule },
    { "set_npc_rule", jarg::member, &talk_effect_fun::f_set_npc_rule },
    { "clear_npc_rule", jarg::member, &talk_effect_fun::f_clear_npc_rule },
    { "set_npc_engagement_rule", jarg::member, &talk_effect_fun::f_npc_engagement_rule },
    { "set_npc_aim_rule", jarg::member, &talk_effect_fun::f_npc_aim_rule },
    { "set_npc_cbm_reserve_rule", jarg::member, &talk_effect_fun::f_npc_cbm_reserve_rule },
    { "set_npc_cbm_recharge_rule", jarg::member, &talk_effect_fun::f_npc_cbm_recharge_rule },
    { "map_spawn_item", jarg::member, &talk_effect_fun::f_spawn_item },
    { "mapgen_update", jarg::member, &talk_effect_fun::f_mapgen_update },
    { "alter_timed_events", jarg::member, &talk_effect_fun::f_alter_timed_events },
    { "revert_location", jarg::member, &talk_effect_fun::f_revert_location },
    { "copy_location", jarg::member, &talk_effect_fun::f_copy_location },
    { "place_override", jarg::member, &talk_effect_fun::f_place_override },
    { "transform_line", jarg::member, &talk_effect_fun::f_transform_line },
    { "location_variable_adjust", jarg::member, &talk_effect_fun::f_location_variable_adjust },
    { "u_buy_monster", jarg::member, &talk_effect_fun::f_u_buy_monster },
    { "u_add_faction_trust", jarg::member | jarg::array, &talk_effect_fun::f_add_faction_trust },
    { "npc_first_topic", jarg::member, &talk_effect_fun::f_npc_first_topic },
    { "sound_effect", jarg::member, &talk_effect_fun::f_sound_effect },
    { "give_achievement", jarg::member, &talk_effect_fun::f_give_achievment },
    { "assign_mission", jarg::member, &talk_effect_fun::f_assign_mission },
    { "finish_mission", jarg::member, &talk_effect_fun::f_finish_mission },
    { "remove_active_mission", jarg::member, &talk_effect_fun::f_remove_active_mission },
    { "offer_mission", jarg::array | jarg::string, &talk_effect_fun::f_offer_mission },
    { "run_eocs", jarg::member | jarg::array, &talk_effect_fun::f_run_eocs },
    { "run_eoc_selector", jarg::member, &talk_effect_fun::f_run_eoc_selector },
    { "weighted_list_eocs", jarg::array, &talk_effect_fun::f_weighted_list_eocs },
    { "if", jarg::member, &talk_effect_fun::f_if },
    { "switch", jarg::member, &talk_effect_fun::f_switch },
    { "foreach", jarg::string, &talk_effect_fun::f_foreach },
    { "math", jarg::array, &talk_effect_fun::f_math },
    { "custom_light_level", jarg::member | jarg::array, &talk_effect_fun::f_custom_light_level },
    { "mirror_coordinates", jarg::member, &talk_effect_fun::f_mirror_coordinates },
    { "u_knockback", "npc_knockback", jarg::member, &talk_effect_fun::f_knockback },
    { "give_equipment", jarg::object, &talk_effect_fun::f_give_equipment },
    { "set_string_var", jarg::member | jarg::array, &talk_effect_fun::f_set_string_var },
    { "set_condition", jarg::member, &talk_effect_fun::f_set_condition },
    { "set_item_category_spawn_rates", jarg::member | jarg::array, &talk_effect_fun::f_set_item_category_spawn_rates },
    { "open_dialogue", jarg::member, &talk_effect_fun::f_open_dialogue },
    { "take_control", jarg::member, &talk_effect_fun::f_take_control },
    { "trigger_event", jarg::member, &talk_effect_fun::f_trigger_event },
    { "add_debt", jarg::array, &talk_effect_fun::f_add_debt },
    { "u_set_talker", "npc_set_talker", jarg::member, &talk_effect_fun::f_set_talker },
    { "turn_cost", jarg::member, &talk_effect_fun::f_turn_cost },
    { "transform_item", jarg::member, &talk_effect_fun::f_transform_item },
    // since parser checks all effects in order, having "message" field in any another effect (like in f_roll_remainder)
    // would cause parser to think it's a "message" effect
    { "message", "message", jarg::member, &talk_effect_fun::f_message },
};

void talk_effect_t::parse_sub_effect( const JsonObject &jo, std::string_view src )
{
    for( const sub_effect_parser &p : parsers ) {
        if( p.has_beta ) {
            if( p.check( jo ) ) {
                set_effect( p.f( jo, p.key_alpha, src, false ) );
                return;
            } else if( p.check( jo, true ) ) {
                set_effect( p.f( jo, p.key_beta, src, true ) );
                return;
            }
        } else if( p.check( jo ) ) {
            set_effect( p.f( jo, p.key_alpha, src, false ) );
            return;
        }
    }
    jo.throw_error( "invalid sub effect syntax: " + jo.str() );
}

void talk_effect_t::parse_string_effect( const std::string &effect_id, const JsonObject &jo,
        std::string_view src )
{
    static const std::unordered_map<std::string, void( * )( npc & )> static_functions_map = {
        {
#define WRAP( function ) { #function, &talk_function::function }
            WRAP( assign_mission ),
            WRAP( mission_success ),
            WRAP( mission_failure ),
            WRAP( clear_mission ),
            WRAP( mission_reward ),
            WRAP( start_trade ),
            WRAP( sort_loot ),
            WRAP( find_mount ),
            WRAP( dismount ),
            WRAP( do_chop_plank ),
            WRAP( do_vehicle_deconstruct ),
            WRAP( do_vehicle_repair ),
            WRAP( do_chop_trees ),
            WRAP( do_fishing ),
            WRAP( do_construction ),
            WRAP( do_mining ),
            WRAP( do_mopping ),
            WRAP( do_read ),
            WRAP( do_eread ),
            WRAP( do_read_repeatedly ),
            WRAP( do_craft ),
            WRAP( do_butcher ),
            WRAP( do_farming ),
            WRAP( assign_guard ),
            WRAP( assign_camp ),
            WRAP( abandon_camp ),
            WRAP( stop_guard ),
            WRAP( start_camp ),
            WRAP( buy_cow ),
            WRAP( buy_chicken ),
            WRAP( buy_horse ),
            WRAP( basecamp_mission ),
            WRAP( wake_up ),
            WRAP( reveal_stats ),
            WRAP( end_conversation ),
            WRAP( insult_combat ),
            WRAP( give_equipment ),
            WRAP( lesser_give_aid ),
            WRAP( lesser_give_all_aid ),
            WRAP( give_aid ),
            WRAP( give_all_aid ),
            WRAP( barber_beard ),
            WRAP( barber_hair ),
            WRAP( buy_haircut ),
            WRAP( buy_shave ),
            WRAP( morale_chat_activity ),
            WRAP( bionic_install ),
            WRAP( bionic_install_allies ),
            WRAP( bionic_remove ),
            WRAP( bionic_remove_allies ),
            WRAP( drop_items_in_place ),
            WRAP( follow ),
            WRAP( follow_only ),
            WRAP( deny_follow ),
            WRAP( deny_lead ),
            WRAP( deny_equipment ),
            WRAP( deny_train ),
            WRAP( deny_personal_info ),
            WRAP( hostile ),
            WRAP( flee ),
            WRAP( leave ),
            WRAP( stop_following ),
            WRAP( revert_activity ),
            WRAP( goto_location ),
            WRAP( stranger_neutral ),
            WRAP( start_mugging ),
            WRAP( player_leaving ),
            WRAP( drop_weapon ),
            WRAP( drop_stolen_item ),
            WRAP( remove_stolen_status ),
            WRAP( player_weapon_away ),
            WRAP( player_weapon_drop ),
            WRAP( lead_to_safety ),
            WRAP( start_training ),
            WRAP( start_training_npc ),
            WRAP( start_training_seminar ),
            WRAP( copy_npc_rules ),
            WRAP( set_npc_pickup ),
            WRAP( npc_thankful ),
            WRAP( clear_overrides ),
            WRAP( pick_style ),
            WRAP( do_disassembly ),
            WRAP( edit_ai_prompt ),
            WRAP( edit_ai_prompt_for_image ),
            WRAP( edit_free_chat_prompt ),
            WRAP( edit_proactive_prompt ),
            WRAP( distribute_food_auto ),
            WRAP( nothing )
#undef WRAP
        }
    };
    const auto iter = static_functions_map.find( effect_id );
    if( iter != static_functions_map.end() ) {
        set_effect( iter->second );
        return;
    }

    if( effect_id == "u_bulk_trade_accept" || effect_id == "npc_bulk_trade_accept" ||
        effect_id == "u_bulk_donate" || effect_id == "npc_bulk_donate" ) {
        bool is_npc = effect_id == "npc_bulk_trade_accept" || effect_id == "npc_bulk_donate";
        set_effect( talk_effect_fun_t( talk_effect_fun::f_bulk_trade_accept( jo, effect_id, src,
                                       is_npc ) ) );
        return;
    }

    if( effect_id == "lightning" ) {
        set_effect( talk_effect_fun_t( talk_effect_fun::f_lightning() ) );
        return;
    }

    if( effect_id == "u_die" ) {
        set_effect( talk_effect_fun_t( talk_effect_fun::f_die( false ) ) );
        return;
    }

    if( effect_id == "npc_die" ) {
        set_effect( talk_effect_fun_t( talk_effect_fun::f_die( true ) ) );
        return;
    }

    if( effect_id == "u_cancel_activity" ) {
        set_effect( talk_effect_fun_t( talk_effect_fun::f_cancel_activity( false ) ) );
        return;
    }

    if( effect_id == "npc_cancel_activity" ) {
        set_effect( talk_effect_fun_t( talk_effect_fun::f_cancel_activity( true ) ) );
        return;
    }


    if( effect_id == "u_prevent_death" ) {
        set_effect( talk_effect_fun_t( talk_effect_fun::f_prevent_death( false ) ) );
        return;
    }

    if( effect_id == "npc_prevent_death" ) {
        set_effect( talk_effect_fun_t( talk_effect_fun::f_prevent_death( true ) ) );
        return;
    }

    if( effect_id == "next_weather" ) {
        set_effect( talk_effect_fun_t( talk_effect_fun::f_next_weather() ) );
        return;
    }

    if( effect_id == "npc_gets_item" || effect_id == "npc_gets_item_to_use" ) {
        bool to_use = effect_id == "npc_gets_item_to_use";
        set_effect( talk_effect_fun_t( talk_effect_fun::f_npc_gets_item( to_use ) ) );
        return;
    }

    if( effect_id == "u_ranged_attack" ) {
        set_effect( talk_effect_fun_t( talk_effect_fun::f_ranged_attack( false ) ) );
        return;
    }

    if( effect_id == "npc_ranged_attack" ) {
        set_effect( talk_effect_fun_t( talk_effect_fun::f_ranged_attack( true ) ) );
        return;
    }

    if( effect_id == "open_dialogue" ) {
        set_effect( talk_effect_fun_t( talk_effect_fun::f_open_dialogue( jo, "", src ) ) );
        return;
    }
    if( effect_id == "take_control" ) {
        set_effect( talk_effect_fun_t( talk_effect_fun::f_take_control( jo, "", src ) ) );
        return;
    }
    if( effect_id == "take_control_menu" ) {
        set_effect( talk_effect_fun_t( talk_effect_fun::f_take_control_menu() ) );
        return;
    }
    if( effect_id == "u_wants_to_talk" ) {
        set_effect( talk_effect_fun_t( talk_effect_fun::f_wants_to_talk( false ) ) );
        return;
    }
    if( effect_id == "npc_wants_to_talk" ) {
        set_effect( talk_effect_fun_t( talk_effect_fun::f_wants_to_talk( true ) ) );
        return;
    }
    if( effect_id == "npc_rules_menu" ) {
        set_effect( talk_effect_fun_t( talk_effect_fun::f_npc_rules_menu() ) );
        return;
    }
    jo.throw_error_at( effect_id, "unknown effect string" );
}

void talk_effect_t::load_effect( const JsonObject &jo, const std::string &member_name,
                                 std::string_view src )
{
    if( jo.has_member( "opinion" ) ) {
        JsonValue jv = jo.get_member( "opinion" );
        // Same format as when saving a game (-:
        opinion.deserialize( jv );
    }
    if( jo.has_member( "mission_opinion" ) ) {
        JsonValue jv = jo.get_member( "mission_opinion" );
        // Same format as when saving a game (-:
        mission_opinion.deserialize( jv );
    }
    if( !jo.has_member( member_name ) ) {
        return;
    } else if( jo.has_string( member_name ) ) {
        const std::string type = jo.get_string( member_name );
        parse_string_effect( type, jo, src );
    } else if( jo.has_object( member_name ) ) {
        JsonObject sub_effect = jo.get_object( member_name );
        parse_sub_effect( sub_effect, src );
    } else if( jo.has_array( member_name ) ) {
        for( const JsonValue entry : jo.get_array( member_name ) ) {
            if( entry.test_string() ) {
                const std::string type = entry.get_string();
                parse_string_effect( type, jo, src );
            } else if( entry.test_object() ) {
                JsonObject sub_effect = entry.get_object();
                parse_sub_effect( sub_effect, src );
            } else {
                jo.throw_error_at( member_name, "invalid effect array syntax" );
            }
        }
    } else {
        jo.throw_error_at( member_name, "invalid effect syntax" );
    }
}

talk_response::talk_response()
{
    truefalse_condition = []( const_dialogue const & ) {
        return true;
    };
    mission_selected = nullptr;
    // Why aren't these null ids? Well, it turns out most responses give
    // empty ids, so things like the training code check for these empty ids
    // and when it's given a null id, it breaks
    // FIXME: Use null ids
    skill = skill_id();
    style = matype_id();
    proficiency = proficiency_id();
    dialogue_spell = spell_id();
}

talk_response::talk_response( const JsonObject &jo, std::string_view src )
{
    if( jo.has_member( "truefalsetext" ) ) {
        JsonObject truefalse_jo = jo.get_object( "truefalsetext" );
        read_condition( truefalse_jo, "condition", truefalse_condition, true );
        truefalse_jo.read( "true", truetext );
        truefalse_jo.read( "false", falsetext );
    } else {
        jo.read( "text", truetext );
        truefalse_condition = []( const_dialogue const & ) {
            return true;
        };
    }
    if( jo.has_member( "trial" ) ) {
        JsonObject trial_obj = jo.get_object( "trial" );
        trial = talk_trial( trial_obj );
    }
    if( jo.has_member( "success" ) ) {
        JsonObject success_obj = jo.get_object( "success" );
        success = talk_effect_t( success_obj, "effect", src );
    } else if( jo.has_string( "topic" ) ) {
        // This is for simple topic switching without a possible failure
        success.next_topic = talk_topic( jo.get_string( "topic" ) );
        success.load_effect( jo, "effect", src );
    } else if( jo.has_object( "topic" ) ) {
        success.next_topic = load_inline_topic( jo.get_object( "topic" ), src );
    }
    if( trial && !jo.has_member( "failure" ) ) {
        jo.throw_error( "the failure effect is mandatory if a talk_trial has been defined" );
    }
    if( jo.has_member( "failure" ) ) {
        JsonObject failure_obj = jo.get_object( "failure" );
        failure = talk_effect_t( failure_obj, "effect", src );
    }
    if( jo.has_member( "show_always" ) ) {
        show_always = jo.get_bool( "show_always" );
    }
    if( jo.has_member( "show_reason" ) ) {
        show_reason = jo.get_string( "show_reason" );
    }
    if( jo.has_member( "show_condition" ) ) {
        if( show_always ) {
            jo.throw_error( "show_always and show_condition cannot both be defined" );
        }
        read_condition( jo, "show_condition", show_condition, false );
    }
    // TODO: mission_selected
    // TODO: skill
    // TODO: style
}

json_talk_repeat_response::json_talk_repeat_response( const JsonObject &jo,
        std::string_view src )
{
    if( jo.has_bool( "is_npc" ) ) {
        is_npc = true;
    }
    if( jo.has_bool( "include_containers" ) ) {
        include_containers = true;
    }
    if( jo.has_string( "for_item" ) ) {
        for_item.emplace_back( jo.get_string( "for_item" ) );
    } else if( jo.has_array( "for_item" ) ) {
        for( const std::string line : jo.get_array( "for_item" ) ) {
            for_item.emplace_back( line );
        }
    } else if( jo.has_string( "for_category" ) ) {
        for_category.emplace_back( jo.get_string( "for_category" ) );
    } else if( jo.has_array( "for_category" ) ) {
        for( const std::string line : jo.get_array( "for_category" ) ) {
            for_category.emplace_back( line );
        }
    } else {
        jo.throw_error( "Repeat response with no repeat information!" );
    }
    if( for_item.empty() && for_category.empty() ) {
        jo.throw_error( "Repeat response with empty repeat information!" );
    }
    if( jo.has_object( "response" ) ) {
        JsonObject response_obj = jo.get_object( "response" );
        response = json_talk_response( response_obj, src );
    } else {
        jo.throw_error( "Repeat response with no response!" );
    }
}

json_talk_response::json_talk_response( const JsonObject &jo, std::string_view src )
    : actual_response( jo, src )
{
    load_condition( jo, src );
    get_raw_debug_fields( jo, actual_response.debug_info );
    actual_response.condition = condition;
}

void json_talk_response::load_condition( const JsonObject &jo, std::string_view )
{
    has_condition_ = jo.has_member( "condition" );
    is_switch = jo.get_bool( "switch", false );
    is_default = jo.get_bool( "default", false );
    read_condition( jo, "condition", condition, true );

    optional( jo, true, "failure_explanation", failure_explanation );
    optional( jo, true, "failure_topic", failure_topic );
}

bool json_talk_response::test_condition( dialogue &d ) const
{
    if( condition ) {
        return condition( d );
    }
    //if condition doesn't exist, it evaluates to true if tested
    return true;
}

const talk_response &json_talk_response::get_actual_response() const
{
    return actual_response;
}

bool json_talk_response::gen_responses( dialogue &d, bool switch_done )
{
    bool condition_result = test_condition( d );

    if( !is_switch || !switch_done || d.debug_ignore_conditionals ) {
        if( condition_result || show_anyways( d ) || d.debug_ignore_conditionals ) {
            actual_response.ignore_conditionals = !condition_result && ( show_anyways( d ) ||
                                                  d.debug_ignore_conditionals );
            d.add_gen_response( actual_response, false, !!condition, condition_result );
            return is_switch && !is_default;
        } else if( !failure_explanation.empty() || !failure_topic.empty() ) {
            // build additional talk responses for failed options with an explanation if details are given
            talk_response tr = talk_response();
            tr.truetext = no_translation(
                              string_format( pgettext( "failure_explanation: actual_response", "*%s: %s" ),
                                             failure_explanation.translated(), actual_response.truetext.translated() ) );
            if( !failure_topic.empty() ) {
                // Default is TALK_NONE otherwise go to the failure topic provided
                tr.success.next_topic = talk_topic( failure_topic );
            }
            d.add_gen_response( tr, false, !!condition, condition_result );
        }
    }
    return false;
}

// repeat responses always go in front
bool json_talk_response::gen_repeat_response( dialogue &d, const itype_id &item_id,
        bool switch_done ) const
{
    if( !is_switch || !switch_done ) {
        if( test_condition( d ) ) {
            talk_response result = actual_response;
            result.success.next_topic.item_type = item_id;
            result.failure.next_topic.item_type = item_id;
            d.add_gen_response( result, !!condition, true, true );
            return is_switch && !is_default;
        }
    }
    return false;
}

static std::string translate_gendered_line(
    const std::string &line,
    const std::vector<std::string> &relevant_genders,
    const dialogue &d
)
{
    GenderMap gender_map;
    for( const std::string &subject : relevant_genders ) {
        if( subject == "npc" ) {
            gender_map[subject] = d.actor( true )->get_grammatical_genders();
        } else if( subject == "u" ) {
            gender_map[subject] = d.actor( false )->get_grammatical_genders();
        } else {
            debugmsg( "Unsupported subject '%s' for grammatical gender in dialogue", subject );
        }
    }
    return gettext_gendered( gender_map, line );
}

dynamic_line_t dynamic_line_t::from_member( const JsonObject &jo,
        std::string_view member_name )
{
    if( jo.has_array( member_name ) ) {
        return dynamic_line_t( jo.get_array( member_name ) );
    } else if( jo.has_object( member_name ) ) {
        JsonObject dl = jo.get_object( member_name );
        if( dl.has_member( "str" ) ) {
            dl.allow_omitted_members();
            translation line;
            jo.read( member_name, line );
            return dynamic_line_t( line );
        } else {
            return dynamic_line_t( dl );
        }
    } else if( jo.has_string( member_name ) ) {
        translation line;
        jo.read( member_name, line );
        return dynamic_line_t( line );
    } else {
        return dynamic_line_t{};
    }
}

dynamic_line_t::dynamic_line_t( const translation &line )
{
    function = [line]( const dialogue & ) {
        return line.translated();
    };
}

dynamic_line_t::dynamic_line_t( const JsonObject &jo )
{
    if( jo.has_member( "concatenate" ) ) {
        std::vector<dynamic_line_t> lines;
        for( const JsonValue entry : jo.get_array( "concatenate" ) ) {
            if( entry.test_string() ) {
                translation line;
                entry.read( line );
                lines.emplace_back( line );
            } else if( entry.test_array() ) {
                lines.emplace_back( entry.get_array() );
            } else if( entry.test_object() ) {
                JsonObject dl = entry.get_object();
                if( dl.has_member( "str" ) ) {
                    dl.allow_omitted_members();
                    translation line;
                    entry.read( line );
                    lines.emplace_back( line );
                } else {
                    lines.emplace_back( dl );
                }
            } else {
                entry.throw_error( "invalid format: must be string, array or object" );
            }
        }
        function = [lines]( dialogue & d ) {
            std::string all_lines;
            for( const dynamic_line_t &line : lines ) {
                all_lines += line( d );
            }
            return all_lines;
        };
    } else if( jo.get_bool( "give_hint", false ) ) {
        function = [&]( const dialogue & ) {
            return get_hint();
        };
    } else if( jo.get_bool( "use_reason", false ) ) {
        function = [&]( const dialogue & d ) {
            std::string tmp = d.reason;
            d.reason.clear();
            return tmp;
        };
    } else if( jo.get_bool( "list_faction_camp_sites", false ) ) {
        function = [&]( const dialogue & ) {
            const auto &sites = recipe_group::get_recipes_by_id( "all_faction_base_types" );
            if( sites.empty() ) {
                return std::string( _( "I can't think of a single place I can build a camp." ) );
            }
            std::string tmp = "I can start a new camp as a ";
            tmp += enumerate_as_string( sites.begin(), sites.end(),
            []( const std::pair<recipe_id, translation> &site ) {
                return site.second.translated();
            },
            enumeration_conjunction::or_ );
            return tmp;
        };
    } else if( jo.has_string( "gendered_line" ) ) {
        std::string line;
        mandatory( jo, false, "gendered_line", line, text_style_check_reader() );
        if( !jo.has_array( "relevant_genders" ) ) {
            jo.throw_error(
                R"(dynamic line with "gendered_line" must also have "relevant_genders")" );
        }
        std::vector<std::string> relevant_genders;
        for( const std::string gender : jo.get_array( "relevant_genders" ) ) {
            relevant_genders.push_back( gender );
            if( gender != "npc" && gender != "u" ) {
                jo.throw_error( "Unexpected subject in relevant_genders; expected 'npc' or 'u'" );
            }
        }
        function = [line, relevant_genders]( const dialogue & d ) {
            return translate_gendered_line( line, relevant_genders, d );
        };
    } else {
        conditional_t dcondition;
        const dynamic_line_t yes = from_member( jo, "yes" );
        const dynamic_line_t no = from_member( jo, "no" );
        for( const std::string &sub_member : dialogue_data::simple_string_conds() ) {
            if( jo.has_bool( sub_member ) ) {
                // This also marks the member as visited.
                if( !jo.get_bool( sub_member ) ) {
                    jo.throw_error_at( sub_member, "value must be true" );
                }
                dcondition = conditional_t( sub_member );
                function = [dcondition, yes, no]( dialogue & d ) {
                    return ( dcondition( d ) ? yes : no )( d );
                };
                return;
            } else if( jo.has_member( sub_member ) ) {
                dcondition = conditional_t( sub_member );
                const dynamic_line_t yes_member = from_member( jo, sub_member );
                function = [dcondition, yes_member, no]( dialogue & d ) {
                    return ( dcondition( d ) ? yes_member : no )( d );
                };
                return;
            }
        }
        for( const std::string &sub_member : dialogue_data::complex_conds() ) {
            if( jo.has_member( sub_member ) ) {
                dcondition = conditional_t( jo );
                function = [dcondition, yes, no]( dialogue & d ) {
                    return ( dcondition( d ) ? yes : no )( d );
                };
                return;
            }
        }
        jo.throw_error( "dynamic line not supported" );
    }
}

dynamic_line_t::dynamic_line_t( const JsonArray &ja )
{
    std::vector<dynamic_line_t> lines;
    for( const JsonValue entry : ja ) {
        if( entry.test_string() ) {
            translation line;
            entry.read( line );
            lines.emplace_back( line );
        } else if( entry.test_array() ) {
            lines.emplace_back( entry.get_array() );
        } else if( entry.test_object() ) {
            JsonObject dl = entry.get_object();
            if( dl.has_member( "str" ) ) {
                dl.allow_omitted_members();
                translation line;
                entry.read( line );
                lines.emplace_back( line );
            } else {
                lines.emplace_back( dl );
            }
        } else {
            entry.throw_error( "invalid format: must be string, array or object" );
        }
    }
    function = [lines]( dialogue & d ) {
        const dynamic_line_t &line = random_entry_ref( lines );
        return line( d );
    };
}

json_dynamic_line_effect::json_dynamic_line_effect( const JsonObject &jo,
        const std::string &id, std::string_view src )
{
    std::function<bool( const_dialogue const & )> tmp_condition;
    read_condition( jo, "condition", tmp_condition, true );
    talk_effect_t tmp_effect = talk_effect_t( jo, "effect", src );
    get_raw_debug_fields( jo, debug_info );
    // if the topic has a sentinel, it means implicitly add a check for the sentinel value
    // and do not run the effects if it is set.  if it is not set, run the effects and
    // set the sentinel
    if( jo.has_string( "sentinel" ) ) {
        const std::string sentinel = jo.get_string( "sentinel" );
        const std::string varname = "sentinel_" + id + "_" + sentinel;
        condition = [varname, tmp_condition]( dialogue & d ) {
            return d.actor( false )->get_value( varname ).str() != "yes" && tmp_condition( d );
        };
        std::function<void( const dialogue &d )> function = [varname]( const dialogue & d ) {
            d.actor( false )->set_value( varname, "yes" );
        };
        tmp_effect.effects.emplace_back( function );
    } else {
        condition = tmp_condition;
    }
    effect = tmp_effect;
}

bool json_dynamic_line_effect::test_condition( dialogue &d ) const
{
    return condition( d );
}

void json_dynamic_line_effect::apply( dialogue &d ) const
{
    effect.apply( d );
}

void json_talk_topic::load( const JsonObject &jo, std::string_view src )
{
    if( jo.has_member( "dynamic_line" ) ) {
        dynamic_line = dynamic_line_t::from_member( jo, "dynamic_line" );
    }
    if( jo.has_member( "speaker_effect" ) ) {
        std::string id = "no_id";
        if( jo.has_string( "id" ) ) {
            id = jo.get_string( "id" );
        } else if( jo.has_array( "id" ) ) {
            id = jo.get_array( "id" ).next_string();
        }
        if( jo.has_object( "speaker_effect" ) ) {
            JsonObject speaker_effect = jo.get_object( "speaker_effect" );
            speaker_effects.emplace_back( speaker_effect, id, src );
        } else if( jo.has_array( "speaker_effect" ) ) {
            for( JsonObject speaker_effect : jo.get_array( "speaker_effect" ) ) {
                speaker_effects.emplace_back( speaker_effect, id, src );
            }
        }
    }
    bool insert_above_bottom = false;
    if( jo.has_bool( "insert_before_standard_exits" ) ) {
        insert_above_bottom = jo.get_bool( "insert_before_standard_exits" );
    }
    if( !insert_above_bottom || responses.empty() ) {
        for( JsonObject response : jo.get_array( "responses" ) ) {
            responses.emplace_back( response, src );
        }
    } else {
        int dec_count = 0;
        if( !responses.empty() &&
            responses.back().get_actual_response().success.next_topic.id == "TALK_DONE" ) {
            dec_count = 1;
        }
        if( responses.size() >= 2 &&
            responses[ responses.size() - 2].get_actual_response().success.next_topic.id == "TALK_NONE" ) {
            dec_count = 2;
        }
        for( JsonObject response : jo.get_array( "responses" ) ) {
            responses.emplace( responses.end() - dec_count, response, src );
        }
    }
    if( jo.has_object( "repeat_responses" ) ) {
        repeat_responses.emplace_back( jo.get_object( "repeat_responses" ), src );
    } else if( jo.has_array( "repeat_responses" ) ) {
        for( JsonObject elem : jo.get_array( "repeat_responses" ) ) {
            repeat_responses.emplace_back( elem, src );
        }
    }
    if( responses.empty() ) {
        jo.throw_error_at( "responses", "no responses for talk topic defined" );
    }
    replace_built_in_responses = jo.get_bool( "replace_built_in_responses",
                                 replace_built_in_responses );
}

bool json_talk_topic::gen_responses( dialogue &d )
{
    d.responses.reserve( responses.size() ); // A wild guess, can actually be more or less

    bool switch_done = false;
    for( json_talk_response &r : responses ) {
        switch_done |= r.gen_responses( d, switch_done );
    }
    for( const json_talk_repeat_response &repeat : repeat_responses ) {
        talker *actor =  d.actor( repeat.is_npc );
        std::function<bool( const item & )> filter = return_true<item>;
        for( const itype_id &item_id : repeat.for_item ) {
            if( actor->charges_of( item_id ) > 0 || actor->has_amount( item_id, 1 ) ) {
                switch_done |= repeat.response.gen_repeat_response( d, item_id, switch_done );
            }
        }
        for( const item_category_id &category_id : repeat.for_category ) {
            const bool include_containers = repeat.include_containers;
            const auto items_with = actor->items_with( [category_id,
            include_containers]( const item & it ) {
                if( include_containers ) {
                    return it.get_category_of_contents().get_id() == category_id;
                }
                return it.type && it.type->category_force == category_id;
            } );
            for( item * const &it : items_with ) {
                switch_done |= repeat.response.gen_repeat_response( d, it->typeId(), switch_done );
            }
        }
    }

    return replace_built_in_responses;
}

cata::flat_set<std::string> json_talk_topic::get_directly_reachable_topics(
    bool only_unconditional ) const
{
    std::vector<std::string> result;

    auto add_reachable_for_response = [&]( const json_talk_response & json_response ) {
        const talk_response &response = json_response.get_actual_response();
        if( !only_unconditional || !json_response.has_condition() ) {
            result.push_back( response.success.next_topic.id );
            result.push_back( response.failure.next_topic.id );
        }
    };

    for( const json_talk_response &r : responses ) {
        add_reachable_for_response( r );
    }
    for( const json_talk_repeat_response &r : repeat_responses ) {
        add_reachable_for_response( r.response );
    }

    return cata::flat_set<std::string>( result.begin(), result.end() );
}

std::vector<json_talk_response> json_talk_topic::get_responses()
{
    return responses;
}

std::string json_talk_topic::get_dynamic_line( dialogue &d ) const
{
    return dynamic_line( d );
}

std::vector<json_dynamic_line_effect> json_talk_topic::get_speaker_effects() const
{
    return speaker_effects;
}

void json_talk_topic::check_consistency() const
{
    // TODO: check that all referenced topic actually exist. This is currently not possible
    // as they only exist as built in strings, not in the json_talk_topics map.
}

void unload_talk_topics()
{
    json_talk_topics.clear();
}

void load_talk_topic( const JsonObject &jo, std::string_view src )
{
    if( jo.has_array( "id" ) ) {
        for( auto &id : jo.get_string_array( "id" ) ) {
            json_talk_topics[id].load( jo, src );
        }
    } else {
        const std::string id = jo.get_string( "id" );
        json_talk_topics[id].load( jo, src );
    }
}

std::string npc::pick_talk_topic( const Character &/*u*/ )
{
    if( personality.aggression > 0 ) {
        if( op_of_u.fear * 2 < personality.bravery && personality.altruism < 0 ) {
            set_attitude( NPCATT_MUG );
            return chatbin.talk_mug ;
        }

        if( personality.aggression + personality.bravery - op_of_u.fear > 0 ) {
            return chatbin.talk_stranger_aggressive ;
        }
    }

    if( op_of_u.fear * 2 > personality.altruism + personality.bravery ) {
        return chatbin.talk_stranger_scared;
    }

    if( op_of_u.fear * 2 > personality.bravery + op_of_u.trust ) {
        return chatbin.talk_stranger_wary;
    }

    if( op_of_u.trust - op_of_u.fear +
        ( personality.bravery + personality.altruism ) / 2 > 0 ) {
        return chatbin.talk_stranger_friendly;
    }

    set_attitude( NPCATT_NULL );
    return chatbin.talk_stranger_neutral;
}

std::string const &npc::get_specified_talk_topic( std::string const &topic_id )
{
    static const dialogue_chatbin default_chatbin;
    std::vector<std::pair<std::string const &, std::string const &>> const talk_topics = {
        {default_chatbin.first_topic, chatbin.first_topic},
        {default_chatbin.talk_radio, chatbin.talk_radio},
        {default_chatbin.talk_leader, chatbin.talk_leader},
        {default_chatbin.talk_friend, chatbin.talk_friend},
        {default_chatbin.talk_stole_item, chatbin.talk_stole_item},
        {default_chatbin.talk_wake_up, chatbin.talk_wake_up},
        {default_chatbin.talk_mug, chatbin.talk_mug},
        {default_chatbin.talk_stranger_aggressive, chatbin.talk_stranger_aggressive},
        {default_chatbin.talk_stranger_scared, chatbin.talk_stranger_scared},
        {default_chatbin.talk_stranger_wary, chatbin.talk_stranger_wary},
        {default_chatbin.talk_stranger_friendly, chatbin.talk_stranger_friendly},
        {default_chatbin.talk_stranger_neutral, chatbin.talk_stranger_neutral},
        {default_chatbin.talk_friend_guard, chatbin.talk_friend_guard}
    };

    const auto iter = std::find_if( talk_topics.begin(), talk_topics.end(),
    [&topic_id]( const std::pair<std::string, std::string> &pair ) {
        return pair.first == topic_id;
    } );
    if( iter != talk_topics.end() ) {
        return iter->second;
    }

    return topic_id;
}

bool npc::has_item_whitelist() const
{
    return is_player_ally() && !rules.pickup_whitelist->empty();
}

bool npc::item_name_whitelisted( const std::string &to_match )
{
    if( !has_item_whitelist() ) {
        return true;
    }

    auto_pickup::npc_settings &wlist = *rules.pickup_whitelist;
    const rule_state rule = wlist.check_item( to_match );
    if( rule == rule_state::WHITELISTED ) {
        return true;
    }

    if( rule == rule_state::BLACKLISTED ) {
        return false;
    }

    wlist.create_rule( to_match );
    return wlist.check_item( to_match ) == rule_state::WHITELISTED;
}

bool npc::item_whitelisted( const item &it )
{
    if( !has_item_whitelist() ) {
        return true;
    }

    const std::string to_match = it.tname( 1, false );
    return item_name_whitelisted( to_match );
}

const json_talk_topic *get_talk_topic( const std::string &id )
{
    auto it = json_talk_topics.find( id );
    if( it == json_talk_topics.end() ) {
        return nullptr;
    }
    return &it->second;
}

std::vector<std::string> get_all_talk_topic_ids()
{
    std::vector<std::string> dialogue_ids;
    dialogue_ids.reserve( json_talk_topics.size() );
    for( auto &elem : json_talk_topics ) {
        dialogue_ids.push_back( elem.first );
    }
    return dialogue_ids;
}


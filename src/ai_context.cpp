#include "ai_context.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <list>
#include <locale>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "activity_type.h"
#include "ai_cfg.h"
#include "ai_emotion.h"
#include "ai_internal.h"
#include "ai_proactive.h"
#include "ai_util.h"
#include "basecamp.h"
#include "bodypart.h"
#include "cached_options.h"
#include "calendar.h"
#include "catacharset.h"
#include "character.h"
#include "coordinates.h"
#include "creature.h"
#include "display.h"
#include "effect.h"
#include "faction.h"
#include "game.h"
#include "game_constants.h"
#include "inventory.h"
#include "item.h"
#include "item_factory.h"
#include "item_location.h"
#include "item_pocket.h"
#include "item_tname.h"
#include "lightmap.h"
#include "line.h"
#include "map.h"
#include "mapdata.h"
#include "messages.h"
#include "monstergenerator.h"
#include "monster.h"
#include "mood_face.h"
#include "mtype.h"
#include "mutation.h"
#include "npc.h"
#include "npc_class.h"
#include "output.h"
#include "omdata.h"
#include "options.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "proficiency.h"
#include "recipe.h"
#include "recipe_dictionary.h"
#include "skill.h"
#include "string_formatter.h"
#include "submap.h"
#include "translation.h"
#include "translations.h"
#include "vitamin.h"
#include "veh_type.h"
#include "vehicle.h"
#include "weather.h"

// overmap.cpp 导出：overmap_special 的注册表定义在那边匿名 namespace 里，外部链接不到。
std::vector<overmap_special> get_all_overmap_specials();
// AI 调试日志路径（穿着未归类告警写这里）：声明见 ai_util.h

// 近期社交互动状态表：npctalk.cpp 埋点写入，npc.cpp::say() 窥视读取。
std::map<int, ai_social_record> g_ai_social_log;

void ai_note_social( const npc &who, ai_social_kind kind, int paid_cents, int got_cents )
{
    const int key = who.getID().get_value();
    const int now = to_turn<int>( calendar::turn );
    const auto it = g_ai_social_log.find( key );
    // dialog 在对话开头（构造函数）写入，若本场刚发生过交易则保留更具体的 trade 记录。
    if( kind == ai_social_kind::dialog && it != g_ai_social_log.end() &&
        it->second.kind == ai_social_kind::trade && now - it->second.turn <= 5 ) {
        return;
    }
    g_ai_social_log[key] = ai_social_record{ kind, now, paid_cents, got_cents };
}

std::optional<ai_social_record> ai_take_social( const npc &who, int max_turn_age )
{
    const int key = who.getID().get_value();
    const auto it = g_ai_social_log.find( key );
    if( it == g_ai_social_log.end() ) {
        return std::nullopt;
    }
    const ai_social_record rec = it->second;
    const int now = to_turn<int>( calendar::turn );
    if( now < rec.turn || now - rec.turn > max_turn_age ) {
        // 记录已超期：顺手清掉这条，避免过期记录留在表里无限增长。
        g_ai_social_log.erase( it );
        return std::nullopt;
    }
    // 前缀窥视不删：同一场对话/交易中 NPC 说的多句话都带同一标注，直到过期；
    // 金额短语只输出一次，由 value_shown 标记控制。
    return rec;
}

void ai_mark_social_value_shown( const npc &who )
{
    const int key = who.getID().get_value();
    const auto it = g_ai_social_log.find( key );
    if( it == g_ai_social_log.end() ) {
        return;
    }
    it->second.value_shown = true;
}

// 情绪（morale）语义档位：阈值为本项目自定义（2026-12-14 起），不再照 mood_faces.json 的官方分档；
// 档位词与图片文件名末尾的情绪词对应，供多表情立绘选图按词匹配，改动阈值时无需改选图代码。
// 文字与阈值都是为了让轻量模型读懂裸数字，可按需自行调整。
// 定义放在匿名 namespace 之外：多表情立绘选图（sdltiles.cpp）也要复用，需外部链接。
std::string morale_word( int m )
{
    if( m >= 60 ) {
        return "极度愉悦";
    }
    if( m >= 40 ) {
        return "非常开心";
    }
    if( m >= 20 ) {
        return "感觉很棒";
    }
    if( m >= 10 ) {
        return "感觉不错";
    }
    if( m > -10 ) {
        return "感到平静";
    }
    if( m > -20 ) {
        return "感到不悦";
    }
    if( m > -30 ) {
        return "感到不快";
    }
    if( m > -40 ) {
        return "感到痛苦";
    }
    return "极度痛苦";
}

// 按档位词映射显示色（2026-12-14 定稿），复用 morale_word 的判定结果，阈值零重复。
// 大众认知配色：正向 蓝/浅绿/高亮黄/浅青（越愉悦越醒目），中性灰，
// 负向 棕/浅红/红/品红（越痛苦越烈）。只喂给 UI 的 set_expression_mood；
// AI 提示词与选图匹配仍用无色的 morale_word。
nc_color morale_word_color( int m )
{
    const std::string word = morale_word( m );
    if( word == "极度愉悦" ) {
        return c_blue;
    }
    if( word == "非常开心" ) {
        return c_light_green;
    }
    if( word == "感觉很棒" ) {
        return c_yellow;
    }
    if( word == "感觉不错" ) {
        return c_light_cyan;
    }
    if( word == "感到平静" ) {
        return c_light_gray;
    }
    if( word == "感到不悦" ) {
        return c_brown;
    }
    if( word == "感到不快" ) {
        return c_light_red;
    }
    if( word == "感到痛苦" ) {
        return c_red;
    }
    return c_magenta; // 极度痛苦
}

// 体型语义档位：阈值直接引用 character_weight_category（game_constants.h），
// 与 display::weight_text_color() 的判定口径和比较符（均为 >，其余归最低档）保持一致。
// 只看纯脂肪 BMI（get_bmi_fat），与角色面板体重档位同源；仅用于 AI 提示词的定性描述。
static std::string body_type_word( float bmi_fat )
{
    if( bmi_fat > character_weight_category::morbidly_obese ) {
        return "极度肥胖";
    }
    if( bmi_fat > character_weight_category::very_obese ) {
        return "重度肥胖";
    }
    if( bmi_fat > character_weight_category::obese ) {
        return "肥胖";
    }
    if( bmi_fat > character_weight_category::overweight ) {
        return "偏胖";
    }
    if( bmi_fat > character_weight_category::normal ) {
        return "正常匀称";
    }
    if( bmi_fat > character_weight_category::underweight ) {
        return "偏瘦";
    }
    if( bmi_fat > character_weight_category::emaciated ) {
        return "瘦弱";
    }
    return "瘦骨伶仃";
}

namespace
{

// 性格维度语义档位：值越高越强、0 为中性。各维度作用取自源码
// （aggression→敌对倾向/武力偏好、bravery→勇气检定与逃跑阈值、
//  collector→囤积与给予意愿、altruism→帮助与分享意愿），直接给标签，
// 避免轻量模型自己对照 -10~10 换算强弱。
enum class personality_dim {
    aggression, bravery, collector, altruism
};
const char *personality_word( personality_dim d, int v )
{
    switch( d ) {
        case personality_dim::aggression:
            return v >= 5 ? "好斗" : v >= 1 ? "强硬" : v == 0 ? "中性" :
                   v >= -4 ? "温和" : "逆来顺受";
        case personality_dim::bravery:
            return v >= 5 ? "悍不畏死" : v >= 1 ? "大胆" : v == 0 ? "平常" :
                   v >= -4 ? "谨慎" : "胆怯";
        case personality_dim::collector:
            return v >= 5 ? "极度囤积" : v >= 1 ? "爱囤物" : v == 0 ? "平常" :
                   v >= -4 ? "不囤物" : "断舍离";
        case personality_dim::altruism:
        default:
            return v >= 5 ? "舍己为人" : v >= 1 ? "乐于助人" : v == 0 ? "平常" :
                   v >= -4 ? "自利" : "极度自私";
    }
}

// 属性档位描述：阈值同 newcharacter.cpp 的 stat_level_description()（借自 GAME_BALANCE.md），
// 内联中文，直接注入 AI 上下文
std::string stat_level_desc( int v )
{
    if( v >= 20 ) {
        return "非人";
    }
    if( v > 14 ) {
        return "卓越";
    }
    if( v > 12 ) {
        return "前1%";
    }
    if( v > 10 ) {
        return "前10%";
    }
    if( v > 8 ) {
        return "高于常人";
    }
    if( v == 8 ) {
        return "常人";
    }
    if( v > 6 ) {
        return "低于常人";
    }
    if( v > 4 ) {
        return "受损";
    }
    return "衰弱";
}

// 伤势档位：按部位「当前/最大」生命比例转语义标签。
// 原始数值（如 122/124、1486/1488）在高血量模组下模型判不出轻重，故补一个语义锚点，
// 同时保留原数值不丢信息。
std::string wound_level_desc( int cur, int mx )
{
    if( mx <= 0 ) {
        return "无损伤";
    }
    const int pct = cur * 100 / mx;
    if( pct >= 90 ) {
        return "擦伤";
    }
    if( pct >= 70 ) {
        return "轻伤";
    }
    if( pct >= 50 ) {
        return "中伤";
    }
    if( pct >= 20 ) {
        return "重伤";
    }
    if( pct >= 10 ) {
        return "濒临骨折";
    }
    // 骨折严格对齐游戏机制：Character::is_limb_broken() 判的是 hp_cur == 0。
    // 1~9% 的肢体在游戏里仍可正常使用，标成骨折会让 NPC 说出与实际不符的话。
    if( cur == 0 ) {
        return "骨折";
    }
    return "濒临骨折";
}

// 原版 NPC 社交冷却效果（socialized_recently / asked_to_socialize）：对对话 AI 无信息价值，
// 注入前过滤，避免「最近进行社交过」这类噪声占 token（2026-12-09）。
bool is_dialogue_noise_effect( const effect &e )
{
    static const efftype_id socialized( "socialized_recently" );
    static const efftype_id asked( "asked_to_socialize" );
    const efftype_id &id = e.get_id();
    return id == socialized || id == asked;
}

// 角色属性数据：复刻 @ 角色信息面板（属性/体型/特性）
// 技能/专长只给按需展开（lookup_character_details），常驻不再输出计数。
std::string stats_to_string( Character &c )
{
    std::string out;
    // 属性行（力量/敏捷/智力/感知 + 档位词）已按需求过滤：纯后台系统数值，
    // 日常对话几乎用不到，反而淹没伤势/情绪等有用信息。stat_level_desc 保留供按需查询。
    out += "- 身高：" + c.height_string() + "；年龄：" + c.age_string() + "\n";
    // 体型只给需要进食的角色：开了 Disable NPC Needs（NO_NPC_FOOD）时 NPC 的
    // 卡路里/BMI 不再维护，display::weight_text_color 也会直接谎报「Normal」，这里跳过不写。
    if( c.needs_food() ) {
        out += "- 体型：" + body_type_word( c.get_bmi_fat() ) + "\n";
    }
    const std::string pain_desc = remove_color_tags(
        display::pain_text_color( static_cast<const Creature &>( c ) ).first );
    out += string_format( "- 生命 %d/%d；疼痛 %d（%s）",
                          c.get_hp(), c.get_hp_max(), c.get_perceived_pain(),
                          pain_desc.c_str() );
    // 原版身体士气（morale，官译「心情」）只给 NPC 侧显示：玩家侧不显示（玩家自己就是操作者）。
    // 第 1 层对话情绪（ai_emotion 的 mood）在下方注入块里叫「情绪」，两者不撞名；
    // 数值 + 语义档位：档位词取本项目自定义 morale_word（阈值见其定义）。
    // 构建快照前先按当前衰减态重写投影槽，保证发给裁判/聊天模型的心情值是刷新过的当前值。
    if( !c.is_avatar() ) {
        if( npc *npc_ref = dynamic_cast<npc *>( &c ) ) {
            const int now_turn = to_turn<int>( calendar::turn );
            const ai_emotion_load_result lr = ai_emotion_load_via_path( ai_emotion_path( *npc_ref ) );
            const ai_emotion_state st = lr.status == ai_emotion_load_status::ok ?
                                        lr.state : ai_emotion_state{};
            ai_emotion_sync_npc_morale( *npc_ref, st, now_turn );
        }
        const int morale = c.get_morale_level();
        out += string_format( "；心情 %d（%s）", morale, morale_word( morale ) );
    }
    out += "\n";
    // display:: 的饥饿/口渴/疲劳在"正常"状态返回空串，补成"正常"避免 AI 误读为缺数据
    auto need_text = []( const std::pair<std::string, nc_color> &p ) -> std::string {
        return p.first.empty() ? "正常" : p.first;
    };
    out += "- 饥饿：" + need_text( display::hunger_text_color( c ) ) +
           "；口渴：" + need_text( display::thirst_text_color( c ) );
    // 玩家侧不显示疲劳：玩家自己清楚，常驻「疲劳：正常」只是噪声（2026-12-09 要求）。
    if( !c.is_avatar() ) {
        out += "；疲劳：" + display::weariness_text_color( c ).first;
    }
    out += "\n";

    std::string traits;
    // 特性白名单：仅保留「外观 + 性格/偏好」类，滤掉纯机制数值词条（标准神经生化接口、
    // 打包专家、优良基因、快速学习、出色记忆、抗病/抗毒体质、精力充沛、灵巧等），避免淹没
    // 洁癖、伤势、情绪等有用信息。
    // 1) 官方 vanity 外观变体（肤色/眼睛/发色/发型/胡须，见 mutation_appearance.json），
    //    但排除 natural_hair_growth / natural_beard_growth 这两条纯机制词条（vanity 也为 true）；
    // 2) 性格/偏好 trait_id 白名单（洁癖/美食家/书虫/户外客/动物共鸣）；
    // 3) [萌] 系列自定义外观（名称含 "[萌"）兜底。
    static const std::set<std::string> keep_personality_traits = {
        "PRETTY",        // 长相俊美（外观类，带社交加成故非 vanity）
        "SQUEAMISH",     // 洁癖
        "GOURMAND",      // 美食家
        "LOVES_BOOKS",   // 书虫
        "OUTDOORSMAN",   // 户外客
        "ANIMALEMPATH",  // 动物共鸣
    };
    static const std::set<std::string> vanity_exclude = {
        "natural_hair_growth",   // 自然生发
        "natural_beard_growth",  // 胡须自然生长
    };
    // 排除隐藏特质（如"起始NPC"等内部标记）；用 variants 版让外观类特质显示实际值（"眼睛：绿"而非"眼睛颜色"）
    for( const trait_and_var &tv : c.get_mutations_variants( false ) ) {
        const std::string tid = tv.trait.str();
        const std::string name = tv.name();
        const bool vanity_ok = tv.trait.obj().vanity && vanity_exclude.count( tid ) == 0;
        const bool personality_ok = keep_personality_traits.count( tid ) != 0;
        const bool moe_ok = name.find( "[萌" ) != std::string::npos;
        if( !vanity_ok && !personality_ok && !moe_ok ) {
            continue;
        }
        if( !traits.empty() ) {
            traits += "、";
        }
        traits += name;
    }
    out += "- 特性：" + ( traits.empty() ? "无" : traits ) + "\n";

    // 状态效果（去重）
    std::string effects;
    std::set<std::string> seen_eff;
    for( const effect &e : c.get_effects() ) {
        // disp_name() 内部直接解引用 eff_type，旧存档里被移除的效果 eff_type 为 null 会崩
        if( e.is_null() || is_dialogue_noise_effect( e ) ) {
            continue;
        }
        const std::string n = remove_color_tags( e.disp_name() );
        if( !n.empty() && seen_eff.insert( n ).second ) {
            if( !effects.empty() ) {
                effects += "、";
            }
            effects += n;
        }
    }
    out += "- 状态效果：" + ( effects.empty() ? "无" : effects ) + "\n";

    // 受伤部位（仅列受损的主部位）
    std::string wounds;
    for( const bodypart_id &bp : c.get_all_body_parts( get_body_part_flags::only_main ) ) {
        const int cur = c.get_part_hp_cur( bp );
        const int mx = c.get_part_hp_max( bp );
        if( cur < mx ) {
            if( !wounds.empty() ) {
                wounds += "、";
            }
            wounds += string_format( "%s %s（%d/%d）", bp->name.translated(),
                                     wound_level_desc( cur, mx ), cur, mx );
        }
    }
    if( !wounds.empty() ) {
        out += "- 受伤：" + wounds + "\n";
    }
    return out;
}

// NPC 专属：对玩家的态度/观感/性格/当前活动（这些只有 npc 有，玩家块不注入）
std::string npc_state_to_string( npc &who )
{
    std::string out;
    out += "- 对" + get_player_character().get_name() + "的态度：" +
           npc_attitude_name( who.get_attitude() ) + "\n";

    // 关系档位与派生好感分统一收口在 ai_emotion.cpp，与对话侧栏一致
    const int aff = ai_calc_affection( who.op_of_u );
    const std::string rel = ai_affection_label( aff );
    out += string_format( "- 对%s的关系：%s（好感值 %d，范围 -100~100）\n",
                          get_player_character().get_name(), rel, aff );
    // 有玩家自定义人设（自由对话专用提示词，或非默认润色模板的 AI 人设）时，
    // 人物性格以玩家写的提示词为准，不再注入引擎性格数值，避免与提示词设定冲突或稀释其效果。
    if( !ai_npc_has_custom_persona( who ) ) {
        // 性格值标称范围 -10~10，但高血量/属性类模组会让它越界（实测出现勇敢 127），
        // 直接输出会让模型把越界值当真实性格强度，故截断到标称范围。
        // personality 成员是 int8_t，与字面量 -10/10 混用会让 std::clamp 模板推导歧义，故显式指定 <int>
        const int p_agg = std::clamp<int>( who.personality.aggression, -10, 10 );
        const int p_bra = std::clamp<int>( who.personality.bravery, -10, 10 );
        const int p_col = std::clamp<int>( who.personality.collector, -10, 10 );
        const int p_alt = std::clamp<int>( who.personality.altruism, -10, 10 );
        out += string_format(
                   "- 性格（-10~10）：攻击性 %d（%s）、勇敢 %d（%s）、收集癖 %d（%s）、利他 %d（%s）\n",
                   p_agg, personality_word( personality_dim::aggression, p_agg ),
                   p_bra, personality_word( personality_dim::bravery, p_bra ),
                   p_col, personality_word( personality_dim::collector, p_col ),
                   p_alt, personality_word( personality_dim::altruism, p_alt ) );
    }
    if( !who.current_activity_id.is_null() ) {
        out += "- 当前正在：" + who.current_activity_id->verb().translated() + "\n";
    }
    return out;
}

// 衣物名称用的 tname 段：沿用原有的 unprefixed 语义（不含耐久/燃烧/收藏前缀）并额外去掉内容物段。
// 注意前缀段本来就是排除的——tname(1, false) 走 unprefixed_tname，已去掉
// FAVORITE_PRE / DURABILITY / BURN；这里只是把这一行为写明并叠加内容物段。
// 耐久信息不在这里恢复，改由 worn_damage_to_string() 单独成行注入。
// 额外排除 EMEMORY 段（电子存储剩余容量，如「高级智能手表(UPS)（64.0 GB空）」）：
// 纯后台数值、日常对话用不到；保留 ACTIVE / CLOTHING_SIZE 等段，故（取出）（激活）（松）（完好）
// 等影响穿戴状态的词不受影响。
// enum_bitset 没有 operator~，但几个 bits 常量都是 constexpr uint64_t，
// 所以先在 uint64_t 上做 & ~ 再构造 segment_bitset。
tname::segment_bitset worn_name_bits()
{
    return tname::segment_bitset(
        tname::default_tname_bits & ~tname::tname_prefix_bits & ~tname::tname_contents_bits &
        ~( 1ULL << static_cast<size_t>( tname::segments::EMEMORY ) ) );
}

// 该物品是否属于「贴身衣物」：**所有层**都是 SKINTIGHT 才算。
// 不能用「任一层是 SKINTIGHT」——get_layer() 返回的是多层 vector，同时带外层的可见装备
// （实测 防切割护臂、潜水手套、强化游牧紧身衣）会被误隐藏。
// 非护甲类物品 get_layer() 返回空 vector，没有层概念，不算贴身。
bool is_inner_layer( const item &it )
{
    const std::vector<layer_level> layers = it.get_layer();
    if( layers.empty() ) {
        return false;
    }
    return std::all_of( layers.begin(), layers.end(), []( const layer_level l ) {
        return l == layer_level::SKINTIGHT;
    } );
}

// 贴身衣物件数，供调用方单独成行注入。
// 计数故意不放进 worn_to_string 的返回串，见该函数注释。
int worn_inner_count( Character &c )
{
    std::vector<item *> all;
    c.worn.inv_dump( all );
    int n = 0;
    for( const item *it : all ) {
        if( is_inner_layer( *it ) ) {
            ++n;
        }
    }
    return n;
}

// 外层穿着。贴身层（全部层均为 SKINTIGHT）与容器内容物计数（" > 3 服装"、"> 54 件物品"）
// 对外观和当下对话没有信息量，却占掉大量 token，故折叠。
// 注：PERSONAL 层（随身小物，如耳环/潜水表）可能影响外观描述，保守起见仍列出。
//
// **返回值只含物品名，不含任何标注**：它是 worn_diff_note 的换装对比基线（写入 ai_last_worn），
// 把「（另有 N 件贴身衣物未列出）」拼进去会被 split_worn 当成一件物品参与差集——
// 实测报出「新穿上 （另有 5 件贴身衣物未列出）」，且件数变化会持续造出假换装事件。
// 贴身件数改由 worn_inner_count() 在调用方单独成行注入（与 worn_damage_to_string 同理）。
std::string worn_to_string( Character &c )
{
    std::vector<item *> all;
    c.worn.inv_dump( all );
    if( all.empty() ) {
        return "无";
    }
    // 名称段：沿用原有的 unprefixed 语义（不含耐久/燃烧/收藏前缀）并额外去掉内容物段。
    // 注意前缀段本来就是排除的——tname(1, false) 走 unprefixed_tname，已去掉
    // FAVORITE_PRE / DURABILITY / BURN；这里只是把这一行为写明并叠加内容物段。
    // 耐久信息不在这里恢复，改由 worn_damage_to_string() 单独成行注入。
    const tname::segment_bitset worn_name = worn_name_bits();
    std::string result;
    for( const item *it : all ) {
        if( is_inner_layer( *it ) ) {
            continue;
        }
        if( !result.empty() ) {
            result += "、";
        }
        result += remove_color_tags( it->tname( 1, worn_name ) );
    }
    return result.empty() ? "无" : result;
}

// 按游戏服装分层（layer_level，枚举升序即「从里到外」）分组展示穿着，仅用于 prompt 展示。
// 与 worn_to_string() 严格分离：后者是 worn_diff_note 的换装对比基线，必须只含物品名，
// 混入「普通：」这类层标注会被 split_worn 当成一件衣服导致换装全误报。
// 贴身层（SKINTIGHT）同样列出并标「贴身」；跨层衣物取覆盖到的最外层归类，一件只出现一次；
// 非护甲（get_layer() 为空）归入默认普通层。层名直接用游戏的 item::layer_to_string() 译名。
std::string worn_layered_to_string( Character &c )
{
    std::vector<item *> all;
    c.worn.inv_dump( all );
    if( all.empty() ) {
        return "无";
    }
    const tname::segment_bitset worn_name = worn_name_bits();
    // std::map 按 layer_level 升序迭代，即自体光环→贴身→普通→腰部→外→系住→外部光环
    std::map<layer_level, std::vector<std::string>> by_layer;
    for( const item *it : all ) {
        const std::vector<layer_level> layers = it->get_layer();
        layer_level top = layer_level::NORMAL;
        if( !layers.empty() ) {
            top = *std::max_element( layers.begin(), layers.end() );
        }
        by_layer[top].push_back( remove_color_tags( it->tname( 1, worn_name ) ) );
    }
    std::string result;
    for( const auto &kv : by_layer ) {
        if( !result.empty() ) {
            result += "；";
        }
        result += item::layer_to_string( kv.first ) + "：";
        for( size_t i = 0; i < kv.second.size(); ++i ) {
            if( i > 0 ) {
                result += "，";
            }
            result += kv.second[i];
        }
    }
    return result.empty() ? "无" : result;
}

// 单件物品的耐久状态词：损伤/强化、劣化、烧焦。无耐久概念的物品返回空。
// 不走 item::durability_indicator()：后者随玩家 ITEM_HEALTH 显示设置漂移，
// 会输出 ++/||/█ 之类符号，既污染 prompt，又让注入内容因玩家设置而变。
std::vector<std::string> item_condition_words( const item &it )
{
    std::vector<std::string> states;
    if( it.max_damage() <= 0 && it.type->degrade_increments() == 0 ) {
        return states;
    }
    // 损伤 / 强化
    if( it.damage() < 0 ) {
        states.push_back( it.is_gun() ? "校准过" : "加固过" );
    } else if( it.damage() > 0 ) {
        // dmg_adj 在 damage_level <= 1 时返回空串，只有真正受损才给形容词
        const std::string adj = it.get_base_material().dmg_adj( it.damage_level() );
        if( !adj.empty() ) {
            states.push_back( adj );
        }
    }
    // 劣化：官方 degradation_symbol() 只有方块符号（█▇▅▃▁），按同一套分级
    // （inc = max_damage / 5）转成文字。degrade_increments() == 0 的物品无劣化概念。
    if( it.type->degrade_increments() != 0 && it.degradation() > 0 ) {
        const int inc = it.max_damage() / 5;
        const int dgr_lvl = it.degradation() / ( inc > 0 ? inc : 1 );
        if( dgr_lvl >= 1 ) {
            static const char *const dgr_words[] = {
                "", "轻微劣化", "劣化", "严重劣化", "濒临报废"
            };
            states.push_back( dgr_words[std::min( dgr_lvl, 4 )] );
        }
    }
    // 烧焦：判定逻辑照搬官方 tname 的 burn() 段（纯文字，无符号）
    if( !it.made_of_from_type( phase_id::LIQUID ) ) {
        if( it.volume() >= 1_liter && it.burnt * 125_ml >= it.volume() ) {
            states.push_back( "严重烧焦" );
        } else if( it.burnt > 0 ) {
            states.push_back( "烧焦" );
        }
    }
    return states;
}

// 括号里的状态短语：完好时显式给「完好」；无耐久概念返回空串。
std::string item_condition_text( const item &it )
{
    if( it.max_damage() <= 0 && it.type->degrade_increments() == 0 ) {
        return "";
    }
    const std::vector<std::string> states = item_condition_words( it );
    if( states.empty() ) {
        return "完好";
    }
    std::string out;
    for( const std::string &s : states ) {
        if( !out.empty() ) {
            out += "，";
        }
        out += s;
    }
    return out;
}

std::string wielded_to_string( const item_location &wield )
{
    if( !wield ) {
        return "空手";
    }
    std::string out = remove_color_tags( wield->tname( 1, false ) );
    const std::string cond = item_condition_text( *wield );
    if( !cond.empty() ) {
        out += "（" + cond + "）";
    }
    return out;
}

// 消息原文里物品名嵌着耐久指示（item::durability_indicator() 的 bars 输出）：
// 玩家可配置的损伤符号（默认 ++ / || / |\ 等，见 damage_indicators）+ 劣化方块（▁▃▅▇█）
// + 不换行空格。remove_color_tags 只去颜色、去不掉这些符号，进 AI 上下文前按运行时配置剥掉。
// 不能硬编码符号集：damage_indicators 随玩家显示设置漂移，故遍历运行时数组。
std::string strip_item_symbols( std::string text )
{
    text = string_replace( text, "\u00A0", " " );
    static const std::vector<std::string> degrade = {
        "\u2581", "\u2583", "\u2585", "\u2587", "\u2588"
    };
    for( const std::string &s : degrade ) {
        text = string_replace( text, s, "" );
    }
    for( const std::string &raw : cata::options::damage_indicators ) {
        const std::string sym = remove_color_tags( raw );
        if( !sym.empty() ) {
            text = string_replace( text, sym, "" );
        }
    }
    // 剥符号后残留的连续空格压成一个
    std::string squeezed;
    squeezed.reserve( text.size() );
    for( const char ch : text ) {
        if( ch == ' ' && !squeezed.empty() && squeezed.back() == ' ' ) {
            continue;
        }
        squeezed.push_back( ch );
    }
    return squeezed;
}

// 近期见闻噪声：存档/UI 反馈/空间限制/音效等，不属于「你和玩家做的事」
bool is_rumor_noise( const std::string &text )
{
    // 主动发言（ai_proactive）写入消息窗口的专属台词：按本模块登记过的精确原文过滤，
    // 不用泛化的「以【开头」规则，避免误杀原版游戏日志里可能出现的普通【…】。
    if( ai_proactive_is_own_message( text ) ) {
        return true;
    }
    static const std::vector<std::string> noise = {
        "正在存档",
        "算了",
        "你能不受限制地活动了",
        "周围的环境限制了你的行动",
        "你所携带的各类物品让你没法轻易挤进这里",
        "协助你完成这项任务",
        "你听见 ",
        // AI 请求失败/空回复时 do_free_chat 会 add_msg 报错，这条会随消息窗口回流进「近期见闻」，
        // 让 NPC 把自己的接口故障当成身边发生的事
        "AI返回异常",
        "AI返回为空",
        "AI润色返回异常",
        // curl 级失败（超时/连接断开/DNS 等）的 response_body 会被原样 add_msg，
        // 形如「Error: Request timed out after 120 seconds」，同样不能当成游戏事件
        "Error: ",
        "Request timed out",
        "请求失败",
        // 游戏机制提示 / UI 反馈，不属于「你和玩家做的事」
        "无法训练",
        "等待一回合",
        "范围内没有敌对生物",
        // 载具操控提示、无效武器提示：都是 UI 反馈，不是发生的事
        "那里有一个载具控制器",
        "开始驾驶",
        "不是有效",
        // 操作失败 / 拾取无果提示：没做成的事不是发生的事
        "不能再用这种方法改进",
        "没有可以拾取的物品",
        // 检视/扫书吐出的属性提示：一次检视连吐 5~8 行，会把近期见闻刷满。
        // 原文按游戏内实际中文消息（avatar::identify 及书籍信息页）核对；
        // 「目光扫过 X 来了解其内容」这一条动作本身保留，让 NPC 知道玩家翻过书。
        "理论知识到 ",            // 可以提升你的 <技能> 理论知识到 N 级。
        "级才能理解",             // 需要 <技能> 理论知识 N 级才能理解。
        "会难以理解 阅读减慢",     // 智力小于 N 会难以理解 阅读减慢。
        "阅读此书的一个章节需要",   // 阅读此书的一个章节需要 X 。
        "阅读此书训练一次需要",     // 阅读此书训练一次需要 X。
        "阅读此书将使",            // 阅读此书将使你的心情值产生 N 点变化。
        "本书可协助制造：",         // 本书可协助制造：…
        "本书可协助练习：",         // 本书可协助练习：…
        "发掘更多配方",            // 这可以帮助你发掘更多配方。
        "可以从中学习到",           // 你可以从中学习到<武术>。
        "掌握这种武术流派",         // 掌握这种武术流派对你而言较难/较易。
        "学起来会更加轻松",         // 如果你擅长<技能>，学起来会更加轻松。
        // 慢速地形移动提示：在座椅/车门/货舱等之间挪动时高频重复，不是有意义的事件
        "放慢脚步，移动到",
        "放慢脚步，移动出",
        // 安全模式开关/暂停、自动扫视、NPC 闲聊结算、体型受限、未知按键提示：
        // 都是系统/UI 反馈，不属于「你和玩家做的事」。
        // 用完整短语（含前缀/标点）而非「在这里看到」「未知指令：」这类过短子串，
        // 避免误伤正常见闻里恰好含这些字样的句子。
        "触发安全模式，游戏暂停！",
        "你在这里看到 ",
        "进行了亲切友好的交谈。",
        "勉强把巨大的身体塞进去。",
        "安全模式关闭！",
        "未知指令：\"",
        "查看及修改与当前操作相关的快捷键。",
        // 购物车/重物挪动提示：「移开购物车需要花点时间。」（grab.cpp）
        // 一次整理购物车会连续刷十几条，属于耗时反馈而非事件
        "需要花点时间。",
        // AI mod 调试日志指标：这些本应只写 ai_chat_logs，但某些异常路径会以 add_msg 回流消息窗口；
        // 一律用精确特征（带括号/空格/斜杠），不用裸 "HTTP" / "Token"，以免误过滤正常游戏日志
        "[流式]",
        "[表情]",
        "[用量]",
        "[单次上下文]",
        "[上下文累计]",
        "HTTP ",
        "（HTTP ",
        "(HTTP ",
        "[http ",
        "HTTP/",
        "Token消耗",
    };
    // 「无法将 %1$s 放到 %2$s 的 %3$s 里面。」（activity_item_handling.cpp 装不进容器的失败提示）：
    // 三个特征同时命中才滤，避免误伤其他含「无法将」的真实事件
    if( text.find( "无法将 " ) != std::string::npos &&
        text.find( " 放到 " ) != std::string::npos &&
        text.find( " 里面。" ) != std::string::npos ) {
        return true;
    }
    // 「%s结束了和你的闲聊。」（activity_handlers.cpp）：两个词同时出现才判噪声，避免短词误伤正常句子
    if( text.find( "结束了和" ) != std::string::npos &&
        text.find( "的闲聊" ) != std::string::npos ) {
        return true;
    }
    for( const std::string &n : noise ) {
        if( text.find( n ) != std::string::npos ) {
            return true;
        }
    }
    return false;
}

// 「你」→ 玩家名的替换会误伤怪物名里的「你」：如「迷你融合怪」变成「迷zhao融合怪」。
// 替换前把所有含「你」的怪物名用占位符存起来，替换后还原。
// 用 static 延迟初始化：game 启动时 MonsterGenerator 已就绪，此处遍历一次即可。
std::string replace_player_you( const std::string &raw, const std::string &player_name )
{
    static const std::vector<std::string> ni_names = []() {
        std::vector<std::string> v;
        for( const mtype &mt : MonsterGenerator::generator().get_all_mtypes() ) {
            // 消息模板里的 %s 可能是单数或复数，中文多数同形，但两种都收更保险
            for( unsigned int qty : { 1u, 2u } ) {
                const std::string n = mt.nname( qty );
                if( n.find( "你" ) != std::string::npos &&
                    std::find( v.begin(), v.end(), n ) == v.end() ) {
                    v.push_back( n );
                }
            }
        }
        return v;
    }();

    std::string out = raw;
    std::vector<std::string> stashed;
    for( const std::string &name : ni_names ) {
        if( name.empty() || out.find( name ) == std::string::npos ) {
            continue;
        }
        const std::string ph = "\x01P" + std::to_string( stashed.size() ) + "P\x01";
        out = string_replace( out, name, ph );
        stashed.push_back( name );
    }
    out = string_replace( out, "你", player_name );
    for( size_t i = 0; i < stashed.size(); ++i ) {
        const std::string ph = "\x01P" + std::to_string( i ) + "P\x01";
        out = string_replace( out, ph, stashed[i] );
    }
    return out;
}

std::string join_names( const std::vector<std::string> &names )
{
    std::string result;
    for( size_t i = 0; i < names.size(); i++ ) {
        if( i > 0 ) {
            result += "、";
        }
        result += names[i];
    }
    return result;
}

// 「、」分隔的件名列表 -> 向量
std::vector<std::string> split_worn( const std::string &s )
{
    std::vector<std::string> v;
    // 「无」是 worn_to_string 的空状态占位，不是一件衣服。不排除的话它会参与差集，
    // 输出「新穿上 T恤；脱下 无」这种假换装事件
    if( s.empty() || s == "无" ) {
        return v;
    }
    size_t start = 0;
    while( start <= s.size() ) {
        const size_t pos = s.find( "、", start );
        const std::string tok = s.substr( start, pos == std::string::npos
                                          ? std::string::npos : pos - start );
        if( !tok.empty() ) {
            v.push_back( tok );
        }
        if( pos == std::string::npos ) {
            break;
        }
        start = pos + std::string( "、" ).size();
    }
    return v;
}

// 衣着差异提示：比较上次与本次衣着串，返回「新穿上 X；脱下 Y」或空串
std::string worn_diff_note( const std::string &before, const std::string &after )
{
    if( before.empty() || before == after ) {
        return std::string();
    }
    std::vector<std::string> prev = split_worn( before );
    std::vector<std::string> cur = split_worn( after );
    // 只比外层衣着本身：容器名带「 > 内容物」，内容变动不该算作换装
    auto strip_contents = []( std::string &s ) {
        const size_t sep = s.find( " > " );
        if( sep != std::string::npos ) {
            s.erase( sep );
        }
    };
    for( std::string &s : prev ) {
        strip_contents( s );
    }
    for( std::string &s : cur ) {
        strip_contents( s );
    }
    std::vector<std::string> put_on;
    for( const std::string &w : cur ) {
        if( std::find( prev.begin(), prev.end(), w ) == prev.end() ) {
            put_on.push_back( w );
        }
    }
    std::vector<std::string> took_off;
    for( const std::string &w : prev ) {
        if( std::find( cur.begin(), cur.end(), w ) == cur.end() ) {
            took_off.push_back( w );
        }
    }
    if( put_on.empty() && took_off.empty() ) {
        return std::string();
    }
    std::string note;
    if( !put_on.empty() ) {
        note += "新穿上 " + join_names( put_on );
        if( !took_off.empty() ) {
            note += "；";
        }
    }
    if( !took_off.empty() ) {
        note += "脱下 " + join_names( took_off );
    }
    return note;
}

// 身上装备状态的纯文字描述（损伤 / 劣化 / 烧焦），三者都无异常时该物品不输出。
// 不走 item::durability_indicator()：它读玩家 ITEM_HEALTH 显示选项，bars 模式下
// show_bars && is_armor() 会让每件护甲（哪怕完好）都输出 "++█" 符号，既是噪声，
// 又让注入内容随玩家显示设置漂移。这里只取文字分支，输出稳定。
// 单独成行、不拼进 worn_to_string：后者是 worn_diff_note 的换装对比基线，
// 把状态标注拼进去会让「损伤变化」被误判成「脱下 X + 新穿上 X（受损）」的假换装。
std::string worn_damage_to_string( Character &c )
{
    std::vector<item *> all;
    c.worn.inv_dump( all );
    std::vector<std::string> parts;
    for( const item *it : all ) {
        const std::vector<std::string> states = item_condition_words( *it );
        if( states.empty() ) {
            continue;
        }
        // 用 worn_name_bits() 而非 tname(1,false)：后者保留内容物段，会让这件状态异常的
        // 衣物带出「> 3 服装」这类背包详情。耐久/燃烧前缀由 worn_name_bits 去掉，
        // 损伤状态已在括号里单独给，不重复。
        parts.push_back( remove_color_tags( it->tname( 1, worn_name_bits() ) ) +
                         "（" + join_names( states ) + "）" );
    }
    return join_names( parts );
}

// 把主部位归并成可见部位标签；左右对称部位（臂/手/腿/脚）合理合并去重。
// 返回 nullptr 表示该主部位不映射到可见标签（突变部位等），由调用方按「其他」兜底。
static const char *ai_visible_part_label( const bodypart_id &bp )
{
    const std::string id = bp.id().str();
    if( id == "head" || id == "big_head" ) {
        return "头部";
    }
    if( id == "mouth" ) {
        return "口部";
    }
    if( id == "eyes" ) {
        return "眼部";
    }
    if( id == "arm_l" || id == "arm_r" ) {
        return "手臂";
    }
    if( id == "hand_l" || id == "hand_r" ) {
        return "手部";
    }
    if( id == "leg_l" || id == "leg_r" ) {
        return "腿部";
    }
    if( id == "foot_l" || id == "foot_r" ) {
        return "脚部";
    }
    if( id == "torso" ) {
        return "躯干";
    }
    return nullptr;
}

// 物品在指定部位的**可见覆盖层级**（数值越大越外层）；按该部位实际层取最高，回退到整体 all_layers。
// BELTED 层是外挂/系住，不参与「外观可见」的部位最外层竞争（如 Hub 01 模块化防护系统带
// OUTER+BELTED，应按 OUTER 归「躯干=」，而不是被当成挂具）；纯 BELTED 挂具返回 -1。
static int ai_item_layer_at( const item &it, const bodypart_id &bp )
{
    std::vector<layer_level> layers = it.get_layer( bp );
    if( layers.empty() ) {
        layers = it.get_layer();
    }
    int top = -1;
    for( const layer_level l : layers ) {
        if( l != layer_level::BELTED && static_cast<int>( l ) > top ) {
            top = static_cast<int>( l );
        }
    }
    return top;
}

// 穿着可见度分层（针对 NPC 射命丸·文本人，也可用于玩家侧）：
// 按 bodypart 真实覆盖关系（item::covers / get_layer(bp)）计算每个可见部位的最外层穿着，
// 并把每件 worn + wielded 物品**互斥且仅**归入一类：
//   1) 手持                -> 外挂与手持：手持=
//   2) BELTED 挂具         -> 外挂与手持：挂具=
//   3) 在至少一个部位最外层 -> 外观可见（按部位最外层）：部位=物品名；...
//   4) 覆盖部位但全被遮盖   -> 内层遮挡（平时不可见）
//   5) 以上都不匹配         -> 其他：（仅非空输出）+ 调试日志 string_format 告警，绝不静默丢件
// 无 armor 数据的纯饰品（耳环/项链等）归入外观可见的「耳/饰」槽。
// include_inner=false 时省略「内层遮挡」（玩家侧，避免隔着护甲透视玩家贴身衣物）。
std::string worn_visibility_to_string( Character &c, bool include_inner, const std::string &owner )
{
    const tname::segment_bitset worn_name = worn_name_bits();
    auto iname = [&]( const item &it ) {
        return remove_color_tags( it.tname( 1, worn_name ) );
    };

    std::vector<item *> all;
    c.worn.inv_dump( all );

    std::set<const item *> classified;
    std::vector<std::string> belt_names;
    std::vector<std::string> inner_names;
    std::vector<std::string> other_names;
    std::vector<const item *> accessory_names;  // 耳/饰
    std::vector<const item *> cover_items;      // 有 armor 数据、非 BELTED 的候选

    for( const item *it : all ) {
        const std::vector<layer_level> layers = it->get_layer();
        const bool has_belted = std::find( layers.begin(), layers.end(), layer_level::BELTED ) != layers.end();
        const bool has_visible_layer = std::any_of( layers.begin(), layers.end(),
                                       []( const layer_level l ) {
            return l != layer_level::BELTED;
        } );
        // 纯挂具：带 BELTED 且没有任何可见覆盖层（枪袋/刀鞘/剑鞘/表/监测仪等）
        // 若同时带 OUTER/NORMAL 等层（如 Hub 01 模块化防护系统 OUTER+BELTED），
        // 它不是纯挂具，交给下面的部位最外层判定，归入「外观可见：躯干=」。
        if( has_belted && !has_visible_layer ) {
            belt_names.push_back( iname( *it ) );
            classified.insert( it );
            continue;
        }
        const islot_armor *armor = it->find_armor_data();
        // 纯饰品（耳环/项链/耳塞等）：要么无 armor 数据，要么是 subtypes:["ARMOR"] 但 JSON 无
        // armor 覆盖段——CDDA 会补一个空 islot_armor，使 find_armor_data() 非空、get_layer()
        // fallback 到 NORMAL，但 covers() 任何部位恒为 false。这两类都归入「耳/饰」槽，
        // 避免误落「其他」并触发漏件告警（如红宝石银耳环、十字架项链、防噪耳塞）。
        if( armor == nullptr || ( armor->data.empty() && armor->sub_data.empty() ) ) {
            accessory_names.push_back( it );
            classified.insert( it );
            continue;
        }
        cover_items.push_back( it );
    }

    // 外观可见部位固定输出顺序
    static const char *const part_order[] = {
        "头部", "口部", "耳部/饰品", "眼部", "手部", "手臂", "腿部", "脚部", "躯干"
    };
    std::map<std::string, std::vector<const item *>> by_part;
    auto push_unique = []( std::vector<const item *> &v, const item *it ) {
        if( std::find( v.begin(), v.end(), it ) == v.end() ) {
            v.push_back( it );
        }
    };
    for( const item *it : accessory_names ) {
        push_unique( by_part["耳部/饰品"], it );
    }

    // 逐部位求最外层（左右部位映射到同一标签，天然合并去重；
    // 用全部部位而非 only_main，否则手/脚/眼/口会被漏掉——它们的 main_part 指向臂/腿/头）
    for( const bodypart_id &bp : c.get_all_body_parts() ) {
        const char *label = ai_visible_part_label( bp );
        if( !label ) {
            continue;
        }
        int max_layer = -1;
        std::vector<const item *> cover_here;
        for( const item *it : cover_items ) {
            if( !it->covers( bp ) ) {
                continue;
            }
            const int l = ai_item_layer_at( *it, bp );
            if( l > max_layer ) {
                max_layer = l;
            }
            cover_here.push_back( it );
        }
        for( const item *it : cover_here ) {
            if( ai_item_layer_at( *it, bp ) == max_layer ) {
                push_unique( by_part[label], it );
                classified.insert( it );
            }
        }
    }

    // 覆盖了部位但在所有覆盖部位都不是最外层 -> 内层遮挡（平时不可见）；
    // 完全不覆盖任何可见部位 -> 留给「其他」兜底并告警（便于排查 sub_bodypart 漏映射）
    for( const item *it : cover_items ) {
        if( classified.count( it ) != 0 ) {
            continue;
        }
        bool covers_any = false;
        for( const bodypart_id &bp : c.get_all_body_parts() ) {
            if( it->covers( bp ) ) {
                covers_any = true;
                break;
            }
        }
        if( covers_any ) {
            inner_names.push_back( iname( *it ) );
            classified.insert( it );
        }
    }

    // 防漏件兜底：任何仍未归类的 worn 物品单列「其他」并打日志告警
    for( const item *it : all ) {
        if( classified.count( it ) == 0 ) {
            other_names.push_back( iname( *it ) );
            classified.insert( it );
        }
    }
    if( !other_names.empty() ) {
        std::ofstream log( ai_chat_log_path(), std::ios::app );
        if( log.is_open() ) {
            log << string_format(
                    "[穿着分层] 告警：%s 有 %d 件 worn 物品未匹配可见/挂具/内层/饰品分类，已单列「其他」：%s\n",
                    owner.c_str(), static_cast<int>( other_names.size() ),
                    join_names( other_names ).c_str() );
        }
    }

    // 同一部位多件最外层物品的稳定排序：不依赖 c.worn 的穿脱遍历顺序，
    // 使不同角色同部位顺序一致。主序按覆盖率（覆盖的 bodypart 数）降序，
    // 次序按固定层级降序，末序按名称升序兜底保证完全确定。
    const std::vector<bodypart_id> all_bp = c.get_all_body_parts();
    auto coverage_count = [&]( const item *it ) {
        int n = 0;
        for( const bodypart_id &bp : all_bp ) {
            if( it->covers( bp ) ) {
                ++n;
            }
        }
        return n;
    };
    auto top_layer = [&]( const item *it ) {
        int top = -1;
        for( const bodypart_id &bp : all_bp ) {
            if( it->covers( bp ) ) {
                top = std::max( top, ai_item_layer_at( *it, bp ) );
            }
        }
        return top;
    };
    auto item_less = [&]( const item *a, const item *b ) {
        const int ca = coverage_count( a ), cb = coverage_count( b );
        if( ca != cb ) {
            return ca > cb;
        }
        const int la = top_layer( a ), lb = top_layer( b );
        if( la != lb ) {
            return la > lb;
        }
        return iname( *a ) < iname( *b );
    };

    std::string out;
    // 外观可见（按部位最外层）
    {
        std::string line;
        for( const char *label : part_order ) {
            auto f = by_part.find( label );
            if( f == by_part.end() || f->second.empty() ) {
                continue;
            }
            std::vector<const item *> &items = f->second;
            std::sort( items.begin(), items.end(), item_less );
            std::vector<std::string> names;
            names.reserve( items.size() );
            for( const item *it : items ) {
                names.push_back( iname( *it ) );
            }
            if( !line.empty() ) {
                line += "；";
            }
            line += std::string( label ) + "=" + join_names( names );
        }
        out += "- 外观可见（按部位最外层）：" + ( line.empty() ? std::string( "无" ) : line ) + "\n";
    }
    // 外挂与手持
    {
        std::string line = "手持=" + wielded_to_string( c.get_wielded_item() );
        if( !belt_names.empty() ) {
            line += "；披挂用具=" + join_names( belt_names );
        }
        out += "- 外部与手持：" + line + "\n";
    }
    // 内层遮挡（平时不可见）
    if( include_inner ) {
        out += "- 内层遮挡（平时不可见）：" +
               ( inner_names.empty() ? std::string( "无" ) : join_names( inner_names ) ) + "\n";
    }
    // 其他（仅非空输出，NPC/玩家同规则）
    if( !other_names.empty() ) {
        out += "- 其他：" + join_names( other_names ) + "\n";
    }
    return out;
}

// 泛指能力提问：玩家没点名具体技能/专长，而是问「你会什么」「有什么本事」这类。
// 没有这层触发时 lookup_character_details 的 mentioned() 一个名字都匹配不上，
// 被折叠的 0 级技能与专长就永远拿不到（实测 10 轮里「# 相关技能与特性」出现 0 次，
// 而玩家问过「你都会什么」「告诉我你所有会的东西」）。
bool asks_ability_overview( const std::string &input )
{
    static const std::vector<std::string> keys = {
        "会什么", "会做", "会的", "会的东西", "都会", "擅长", "拿手", "本事", "特长",
        "技能", "能力", "专长", "特性", "懂什么", "掌握", "会哪些", "能做什么"
    };
    for( const std::string &k : keys ) {
        if( input.find( k ) != std::string::npos ) {
            return true;
        }
    }
    return false;
}

// 泛指穿着提问：玩家问「你穿什么」「内衣有哪些」这类，需要展开被折叠的贴身衣物。
// 「衣服」这类词偏宽，宁可多展开——漏词会退化成「AI 没数据只能编」，比多花 token 糟。
bool asks_worn_overview( const std::string &input )
{
    static const std::vector<std::string> keys = {
        "穿什么", "穿着", "衣服", "衣物", "内衣", "贴身", "里面穿", "底下", "打底",
        "全部穿", "所有衣", "穿的是", "穿了什么", "打扮"
    };
    for( const std::string &k : keys ) {
        if( input.find( k ) != std::string::npos ) {
            return true;
        }
    }
    return false;
}

// 上次发言的时刻与距现在的间隔，一次扫描算出两个结果（snapshot 的「当前时刻」行
// 与「与上次交谈时相比」行都要用，原先两个函数各扫一遍历史）。
// 取历史里最后一条带时间戳的发言，不用 ai_last_talk_turn——后者整场对话结束才写一次，
// 读到的是上一场结束时刻，而模型看到的历史里 last 是上一轮 user 的原话，语义要对上。
// 间隔只给语义档位：轻量模型不会自己做「第86日 13:08 → 14:02 是多久」这种换算。
struct speech_timing {
    std::string stamp;   // 「第86日 14:02」，无记录时「无记录」
    std::string gap;     // 「42 分钟前」，无记录时「无记录」
};

// 相对间隔文案。diff 为「现在 - 记录时刻」的分钟数；负数代表记录时刻在当前时间之后
// （读旧档回滚到较早时间，而外置记忆/快照基线还留着较晚时间），绝不能再按季节回绕倒算，
// 统一输出明确提示，避免模型把未来记录说成「几周前」。
static std::string ai_elapsed_gap_text( int diff )
{
    static const int minutes_per_day = 1440;
    if( diff < 0 ) {
        return "记忆记录晚于当前时刻";
    }
    if( diff < 2 ) {
        return "刚刚";
    }
    if( diff < 60 ) {
        return string_format( "%d 分钟前", diff );
    }
    if( diff < minutes_per_day ) {
        return string_format( "%d 小时前", diff / 60 );
    }
    if( diff < minutes_per_day * 7 ) {
        return string_format( "%d 天前", diff / minutes_per_day );
    }
    return string_format( "%d 周前", diff / ( minutes_per_day * 7 ) );
}

speech_timing ai_last_speech( const npc &who )
{
    static const int minutes_per_day = 1440;
    const int season_days = to_days<int>( calendar::season_length() );
    const int season_minutes = season_days * minutes_per_day;
    // 当前时刻按「年 + 季 + 季内日 + 时:分」换算成绝对分钟，与历史时间戳同一坐标系；
    // 只拿季内日号相减会把跨季/读旧档的时间戳算错。
    const int cur_year = to_turns<int>( calendar::turn - calendar::turn_zero ) /
                         to_turns<int>( calendar::year_length() ) + 1;
    const int cur_season = static_cast<int>( season_of_year( calendar::turn ) );
    const int cur_day = day_of_season<int>( calendar::turn ) + 1;
    const int cur_abs = ( ( cur_year - 1 ) * 4 + cur_season ) * season_minutes +
                        ( cur_day - 1 ) * minutes_per_day +
                        hour_of_day<int>( calendar::turn ) * 60 +
                        minute_of_hour<int>( calendar::turn );

    const std::vector<std::pair<std::string, std::string>> &hist = who.ai.ai_chat_history;
    for( auto it = hist.rbegin(); it != hist.rend(); ++it ) {
        const std::string &s = it->second;
        if( s.rfind( "[第", 0 ) != 0 ) {
            continue;
        }
        const size_t close = s.find( ']' );
        if( close == std::string::npos ) {
            continue;
        }
        int year = 0, season_idx = 0, day = 0, hour = 0, minute = 0;
        bool has_year_season = false;
        if( !ai_parse_time_stamp_ex( s.substr( 0, close + 1 ), year, season_idx, day, hour, minute,
                                     has_year_season ) ) {
            continue;
        }
        speech_timing res;
        res.stamp = s.substr( 1, close - 1 );   // 去方括号 -> "第1年 冬 第86日 14:02"（旧记录为 "第86日 14:02"）
        int diff = 0;
        if( has_year_season ) {
            const int past_abs = ( ( year - 1 ) * 4 + season_idx ) * season_minutes +
                                 ( day - 1 ) * minutes_per_day + hour * 60 + minute;
            diff = cur_abs - past_abs;
        } else {
            // 旧格式只有季内日号：按当前年季对齐；仅当季内日号回退（跨季）时才回绕一个季节。
            // 同一天但时刻更晚属于未来记录，不能回绕成「一季前」。
            const int cur_base = ( ( cur_year - 1 ) * 4 + cur_season ) * season_minutes;
            const int past_abs = cur_base + ( day - 1 ) * minutes_per_day + hour * 60 + minute;
            diff = cur_abs - past_abs;
            if( diff < 0 && day > cur_day ) {
                diff += season_minutes;
            }
        }
        res.gap = ai_elapsed_gap_text( diff );
        return res;
    }
    return { "无记录", "无记录" };
}

// ---------- 物品类别：多个「问起才展开」的段共用 ----------
// 类别词只回答「问到了哪一类」，是否展开该段仍由各段自己的触发条件决定。
enum class item_cat {
    none, drugs, ammo, food, books, weapons
};

const char *item_cat_label( item_cat cat )
{
    switch( cat ) {
        case item_cat::drugs:
            return "药物";
        case item_cat::ammo:
            return "弹药";
        case item_cat::food:
            return "食物";
        case item_cat::books:
            return "书籍";
        case item_cat::weapons:
            return "武器";
        case item_cat::none:
            break;
    }
    return "";
}

// 输入中最左命中的类别词生效；同类内长词在前，保证「弹药」不会先命中单字「药」。
item_cat classify_item_input( const std::string &input )
{
    struct cat_word {
        const char *word;
        item_cat cat;
    };
    static const cat_word words[] = {
        { "药物", item_cat::drugs },   { "药品", item_cat::drugs },
        { "药片", item_cat::drugs },   { "药丸", item_cat::drugs },
        { "药剂", item_cat::drugs },   { "药",   item_cat::drugs },
        { "弹药", item_cat::ammo },    { "子弹", item_cat::ammo },
        { "弹匣", item_cat::ammo },    { "弹鼓", item_cat::ammo },
        { "弹壳", item_cat::ammo },
        { "食物", item_cat::food },    { "食品", item_cat::food },
        { "吃的", item_cat::food },    { "喝的", item_cat::food },
        { "口粮", item_cat::food },    { "干粮", item_cat::food },
        { "书",   item_cat::books },   { "杂志", item_cat::books },
        { "读物", item_cat::books },   { "手册", item_cat::books },
        { "武器", item_cat::weapons }, { "枪械", item_cat::weapons },
        { "枪支", item_cat::weapons }, { "刀",   item_cat::weapons },
        { "枪",   item_cat::weapons },
    };
    item_cat cat = item_cat::none;
    size_t best = std::string::npos;
    for( const cat_word &w : words ) {
        const size_t p = input.find( w.word );
        if( p != std::string::npos && p < best ) {
            best = p;
            cat = w.cat;
        }
    }
    return cat;
}

// 名称兜底：部分通用急救品没有显式 category，只能靠名字里的关键字认。
bool name_in_cat( item_cat cat, const std::string &name )
{
    if( cat != item_cat::drugs ) {
        return false;
    }
    static const char *const keys[] = {
        "药", "绷带", "创可贴", "止血", "抗菌", "消毒", "注射"
    };
    for( const char *k : keys ) {
        if( name.find( k ) != std::string::npos ) {
            return true;
        }
    }
    return false;
}

bool type_in_cat( item_cat cat, const itype *type )
{
    if( cat == item_cat::none ) {
        return true;
    }
    if( type == nullptr ) {
        return false;
    }
    const item_category_id &c = type->category_force;
    switch( cat ) {
        case item_cat::drugs:
            return c == item_category_id( "drugs" ) ||
                   ( type->comestible != nullptr && type->comestible->comesttype == "MED" ) ||
                   name_in_cat( cat, remove_color_tags( type->nname( 1 ) ) );
        case item_cat::ammo:
            return c == item_category_id( "ammo" ) ||
                   c == item_category_id( "magazines" ) ||
                   type->ammo != nullptr || type->magazine != nullptr;
        case item_cat::food:
            return type->comestible != nullptr &&
                   ( type->comestible->comesttype == "FOOD" ||
                     type->comestible->comesttype == "DRINK" );
        case item_cat::books:
            return c == item_category_id( "books" ) || type->book != nullptr;
        case item_cat::weapons:
            return type->gun != nullptr || c == item_category_id( "guns" ) ||
                   c == item_category_id( "weapons" ) ||
                   !type->weapon_category.empty();
        case item_cat::none:
            break;
    }
    return false;
}

// 附近其他 NPC 的结构化档案：从「你亲眼看得到」同一批可见生物里筛出 NPC，
// 给姓名/性别、阵营、对玩家态度与评价、伤势档位、距离方向与是否察觉。
// 口径：只收文能看见的（与 get_visible_creatures 同视野），排除玩家与文自己；
// 字段全走官方译文，评价只取定性档位 —— opinion_text() 原文带 trust/fear 数值且多行，
// 直接注入既破坏列表结构又违反「不写数值」，故拆成单档短语。
static std::string build_nearby_npcs( npc &who, Character &player )
{
    const map &here = get_map();
    const tripoint who_raw = who.pos_bub().raw();
    std::vector<std::string> lines;
    // 距离档与可见生物段保持一致
    auto tier_label = []( int d ) -> std::string {
        if( d <= 10 ) {
            return "近处（10格内）";
        }
        if( d <= 20 ) {
            return "不远处（约20格外）";
        }
        if( d <= 30 ) {
            return "远处（约30格外）";
        }
        return "更远处（约50格外）";
    };
    for( Creature *c : who.get_visible_creatures( 50 ) ) {
        if( !c->is_npc() ) {
            continue;
        }
        npc *other = static_cast<npc *>( c );
        // get_visible_creatures 已排除 who 自身；玩家是 avatar 不是 npc，这里按
        // Creature 指针比对兜底排除（避免把 zhao 当成「附近的人」列进去）
        if( static_cast<Creature *>( other ) == static_cast<Creature *>( &player ) ) {
            continue;
        }
        std::string line = "- " + other->disp_name() + "（" +
                           ( other->male ? "男" : "女" ) + "）";
        // 阵营：get_faction() 在无阵营时回退到 no_faction，其 name 无意义，过滤掉
        const faction_id fid = other->get_fac_id();
        const faction *fac = other->get_faction();
        if( !fid.str().empty() && fid.str() != "no_faction" && fac != nullptr &&
            !fac->name.empty() ) {
            line += "，" + _( fac->name );
        }
        // 对玩家的态度：官方 npc_attitude_name（想交谈/跟随/攻击你…），已是译文
        line += "，" + npc_attitude_name( other->get_attitude() );
        // 对玩家评价：按 attitude_to 给敌对/中立/友好的定性，不带 trust/fear 数值
        const std::string attitude = Creature::get_attitude_ui_data( other->attitude_to( player ) )
                                     .first.translated();
        line += "，对" + player.get_name() + "：" + attitude;
        // 伤势：官方 hp_description().first 是「她些许轻伤。」这类第三人称译文，
        // 正好符合文旁观另一个人的视角；不自己拼档位（单独词 msgid 不存在，会漏英文）
        line += "，" + other->hp_description().first;
        // 方位与察觉（「你们」：文或玩家任一察觉即算）
        const int dist = rl_dist( who_raw, other->pos_bub().raw() );
        const std::string dir = direction_name( direction_from( who_raw, other->pos_bub().raw() ) );
        const bool aware = other->sees( here, who ) || other->sees( here, player );
        line += "，" + tier_label( dist ) + dir + ( aware ? "（已察觉你们）" : "（未察觉你们）" );
        lines.push_back( line );
    }
    if( lines.empty() ) {
        return "";
    }
    std::string out = "\n# 附近的人（你能看见的其他人；不代表对方也看见你）\n";
    for( const std::string &l : lines ) {
        out += l + "\n";
    }
    return out;
}

// 可食用物品（含 MED 药品）的营养标签，接在物品描述后。
// 与游戏物品信息卡同源：nutrients::vitamins() 按 vitamin_type 分「维生素」与「其它成分」，
// 后者含 mutant_toxin（毒素）——问「能不能吃」时最该让模型看到的就是这一类，
// 否则只看描述会把黄蜂卵这类带毒食物当成普通营养品答非所问。
// 过滤沿用官方 item::food_info：数量为 0 或带 NO_DISPLAY 的成分不显示。
// 物品标签：营养（仅可食用）+ 价值（所有物品）。价值取 itype 的灾前 price 与
// 灾后 price_post（item_factory 已将未定义者回退为 price），与官方物品信息卡同源：
// 官方 UI 显示「价格：$X」，仅当两者不同时再显示「交换价值：$Y」。
// 对齐官方物品信息卡：价格 = cents / 100，iteminfo 用 fixed + setprecision(2)
// 显示两位小数（item.cpp:6100-6109），故这里也固定两位。
static std::string item_price_str( int cents )
{
    return string_format( "$%.2f", static_cast<double>( cents ) / 100 );
}

static std::string enjoy_word( int fun )
{
    if( fun >= 41 ) {
        return "极度愉悦";
    }
    if( fun >= 21 ) {
        return "非常愉快";
    }
    if( fun >= 11 ) {
        return "感到愉快";
    }
    if( fun >= 1 ) {
        return "略微愉快";
    }
    if( fun == 0 ) {
        return "无明显影响";
    }
    if( fun >= -10 ) {
        return "略微不适";
    }
    if( fun >= -20 ) {
        return "感到不适";
    }
    if( fun >= -40 ) {
        return "非常不适";
    }
    return "极度不适";
}

// 灾后交换价值定性档位（入参 cents，100 = $1.00），不夹带具体高价值物品举例以防轻量模型幻觉
static std::string price_tier_word( int cents )
{
    if( cents <= 0 ) {
        return "无价值";
    }
    if( cents <= 10 ) {
        return "极低价值：低级消耗品";
    }
    if( cents <= 50 ) {
        return "低价值：常见基础工业品";
    }
    if( cents <= 250 ) {
        return "中等价值：基础必需品与工具";
    }
    if( cents <= 1000 ) {
        return "较高价值：民用防身品与实用工具";
    }
    if( cents <= 6000 ) {
        return "高价值：常见军械与防护装备";
    }
    if( cents <= 25000 ) {
        return "极高价值：稀有大口径武器与定制护甲";
    }
    if( cents <= 100000 ) {
        return "定制工业品：手工可产、难以搜得";
    }
    if( cents <= 250000 ) {
        return "高科技工业品：工业链已断、有价无市";
    }
    return "战略物资：当前技术无法生产";
}

static std::string nutrient_level_word( vitamin_type vtype, int amount )
{
    if( vtype == vitamin_type::VITAMIN ) {
        return amount > 10 ? "含量丰富" : "有";
    }
    if( vtype == vitamin_type::TOXIN ) {
        return amount > 10 ? "毒性较强" : "有";
    }
    // 含 DRUG 及非过敏原 COUNTER
    return amount > 10 ? "含量较多" : "有";
}

static std::string item_fact_note( const itype *t )
{
    if( t == nullptr ) {
        return std::string();
    }
    std::string out;
    if( t->comestible != nullptr ) {
        const item sample( t );
        const nutrients nutr = t->comestible->default_nutrition_read_only();
        std::vector<std::string> nums;
        const int kcal = static_cast<int>( nutr.kcal() );
        if( kcal > 0 ) {
            nums.push_back( string_format( "约 %d 千卡", kcal ) );
        }
        const int quench = t->comestible->quench;
        if( quench > 0 ) {
            nums.push_back( string_format( "解渴 +%d", quench ) );
        }
        const int fun = sample.get_comestible_fun();
        if( fun != 0 ) {
            nums.push_back( "享受：" + enjoy_word( fun ) );
        }
        std::vector<std::string> vits;
        std::vector<std::string> others;
        for( const std::pair<const vitamin_id, int> &v : nutr.vitamins() ) {
            if( v.second == 0 || v.first->has_flag( "NO_DISPLAY" ) ) {
                continue;
            }
            const std::string vname = v.first->name();
            if( vname.empty() ) {
                continue;
            }
            // 量一律用 U 值（食物本身的客观量）。RDA 百分比依赖玩家角色，
            // 质量 mg 依赖 SHOW_VITAMIN_MASS 开关——百科层两者都取不到，故不采用。
            // U 的量纲按类型而异，统一在 npctalk.cpp 的 free_chat_prompt 里向模型解释。
            if( v.first->type() == vitamin_type::VITAMIN ) {
                vits.push_back( string_format( "%s %d U（%s）", vname, v.second,
                                               nutrient_level_word( vitamin_type::VITAMIN, v.second ) ) );
            } else if( v.first->type() == vitamin_type::COUNTER ) {
                // 官方定义：counter 是「既非毒素、非维生素、非药物的计数器」，值恒 0/1。
                // 过敏原裸词译名（蛋/肉/奶）会被当成营养成分，按 id 加注且不带数值（值恒 1 无意义）；
                // 其余 counter 保留官方译名 + U 值，量纲交给系统提示词解释，不自拟「标记」等词。
                const std::string vid = v.first->id().str();
                const bool is_allergen = vid.size() >= 9 &&
                                         vid.compare( vid.size() - 9, 9, "_allergen" ) == 0;
                if( is_allergen ) {
                    others.push_back( vname + "（过敏原）" );
                } else {
                    others.push_back( string_format( "%s %d U（%s）", vname, v.second,
                                                     nutrient_level_word( vitamin_type::COUNTER,
                                                             v.second ) ) );
                }
            } else {
                // TOXIN / DRUG：实质危险/活性成分，不加注
                others.push_back( string_format( "%s %d U（%s）", vname, v.second,
                                                 nutrient_level_word( v.first->type(), v.second ) ) );
            }
        }
        for( const std::string &p : nums ) {
            if( !out.empty() ) {
                out += "，";
            }
            out += p;
        }
        if( !vits.empty() ) {
            if( !out.empty() ) {
                out += "；";
            }
            out += "维生素：" + join_names( vits );
        }
        if( !others.empty() ) {
            if( !out.empty() ) {
                out += "；";
            }
            out += "其它成分：" + join_names( others );
        }
    }
    // 价值：所有物品都带（不只食物）。灾后价未定义时 item_factory 已回退为灾前价，
    // 故两者相等时只写一项，与官方物品信息卡一致。
    const int pre = units::to_cent( t->price );
    const int post = units::to_cent( t->price_post );
    if( !out.empty() ) {
        out += "；";
    }
    out += "灾前价：" + item_price_str( pre );
    if( post != pre ) {
        out += "，灾后交换价值：" + item_price_str( post ) +
               "（" + price_tier_word( post ) + "）";
    } else {
        out += "（灾后交换价值同价：" + price_tier_word( post ) + "）";
    }
    return "（" + out + "）";
}

} // namespace

// 四维性格档位词对外入口：复用匿名 namespace 内的 personality_word，保持单一词表
const char *ai_personality_word( int dim_index, int v )
{
    const int clamped = std::clamp( v, -10, 10 );
    switch( dim_index ) {
        case 0:
            return personality_word( personality_dim::aggression, clamped );
        case 1:
            return personality_word( personality_dim::bravery, clamped );
        case 2:
            return personality_word( personality_dim::collector, clamped );
        case 3:
        default:
            return personality_word( personality_dim::altruism, clamped );
    }
}

std::string ai_npc_personality_qualitative( const npc_personality &p )
{
    const int agg = std::clamp<int>( p.aggression, -10, 10 );
    const int bra = std::clamp<int>( p.bravery, -10, 10 );
    const int col = std::clamp<int>( p.collector, -10, 10 );
    const int alt = std::clamp<int>( p.altruism, -10, 10 );
    return std::string( "攻击性：" ) + personality_word( personality_dim::aggression, agg ) +
           "、勇敢：" + personality_word( personality_dim::bravery, bra ) +
           "、收集癖：" + personality_word( personality_dim::collector, col ) +
           "、利他：" + personality_word( personality_dim::altruism, alt );
}

// ===== 关键词触发装备描述注入（2026-12-23） =====
// 仅扫描当前这一轮 [user] 原文（player_input），按「装备基础名(P1) / 武器类别词(P2) /
// 身体部位词(P3)」三层命中，按需向 [dynamic] 注入命中装备的 itype::description
// （去重、限流、UTF-8 安全截断）；本轮 0 命中且命中追问词时，从 history 取紧邻上一条
// user 消息（ai_recent_prev_user_input）无状态复跑一次匹配逻辑，不依赖任何跨轮缓存。
static size_t utf8_seq_len( const std::string &s, size_t i );
static std::string norm_name_for_match( const std::string &s );
static size_t norm_char_count( const std::string &s );

namespace ai_equip_desc {

// 部位掩码规则：排除词按长度降序替换为等长 ASCII 空格后，再检测触发词
struct part_rule {
    const char *key;
    const char *label;   // 与 worn_visibility_to_string 的 part_order 标签对齐
    std::vector<std::string> triggers;
    std::vector<std::string> excludes;
};

static const std::vector<part_rule> &part_rules()
{
    static const std::vector<part_rule> rules = {
        { "foot", "脚部", { "脚", "鞋", "靴", "袜", "光脚", "踩" },
          { "脚踏实地", "脚下", "脚本", "手脚", "阵脚", "落脚", "歇脚", "山脚", "墙脚",
            "拳脚", "踩雷", "踩坑", "踩点", "踩空" } },
        { "hand", "手部", { "手", "手套", "指尖", "拳" },
          { "动手能力", "手忙脚乱", "手榴弹", "顺手", "随手", "动手", "出手", "插手",
            "帮手", "助手", "对手", "凶手", "高手", "新手", "老手", "二手", "携手",
            "联手", "放手", "停手", "住手", "松手", "收手", "甩手", "分手", "下手",
            "入手", "着手", "拿手", "棘手", "手头", "手机", "手册", "手段", "手续",
            "手术", "手电", "手雷", "手枪", "手柄", "手动", "手艺", "手气", "人手",
            "打手", "射手", "洗手间", "洗手" } },
        { "head", "头部", { "头", "帽", "呆毛", "发型", "头发", "发梢", "发丝", "刘海" },
          { "头皮发麻", "头一回", "头一次", "回头", "转头", "抬头", "低头", "点头",
            "摇头", "碰头", "到头", "开头", "念头", "源头", "尽头", "前头", "后头",
            "里头", "外头", "上头", "下头", "这头", "那头", "一头", "从头", "带头",
            "出头", "头绪", "头等", "头脑", "甜头", "苦头", "看头", "苗头", "来头",
            "骨头", "石头", "木头", "馒头", "拳头", "舌头", "指头", "肩头", "眉头",
            "心头", "口头", "手头", "门头", "床头", "桌头", "枕头", "罐头", "箭头",
            "斧头", "砖头", "镜头", "街头", "码头", "船头", "车头", "猪头", "鱼头",
            "年头", "劲头" } },
        { "eyes", "眼部", { "眼", "眼睛", "墨镜", "护目镜", "兜帽" },
          { "死心眼", "窟窿眼", "眼前", "眼下", "眼看", "转眼", "显眼", "顺眼",
            "碍眼", "眼熟", "眼红", "眼馋", "眼里", "眼中", "傻眼", "心眼", "字眼",
            "针眼", "枪眼", "猫眼", "锁眼", "泉眼", "羊眼" } },
        { "mouth", "口部", { "嘴", "脸", "围巾", "口罩", "面罩", "牙" },
          { "厚脸皮", "西班牙", "葡萄牙", "嘴硬", "嘴上", "斗嘴", "顶嘴", "回嘴",
            "插嘴", "多嘴", "闭嘴", "拌嘴", "嘴炮", "嘴馋", "嘴甜", "丢脸", "没脸",
            "笑脸", "冷脸", "翻脸", "脸面", "脸皮", "给脸", "脸红", "牙酸", "咬牙",
            "刷牙", "牙膏", "牙签", "月牙", "狼牙", "象牙", "蓝牙" } },
        { "torso", "躯干", { "身体", "身上", "身材", "胸", "肚", "小腹", "腰", "背",
                          "肩", "抱", "衣服", "护甲", "外套", "防护服" },
          { "胸有成竹", "肚子饿", "一肚子", "抱歉", "抱怨", "抱负", "心胸", "胸怀",
            "胸襟", "鸡胸", "肚量", "毛肚", "牛肚", "背后", "背景", "背叛", "背诵",
            "背离", "违背", "背影", "背书", "背面", "背着", "并肩", "撑腰", "山腰",
            "弯腰" } },
        { "arm", "手臂", { "臂", "胳膊", "手肘", "袖", "护臂" },
          { "一臂之力", "袖手旁观", "臂力", "领袖" } },
        { "leg", "腿部", { "腿", "膝", "裤", "护胫" },
          { "拖后腿", "跑腿", "火腿", "鸡腿", "鸭腿", "猪蹄", "猪腿" } },
    };
    return rules;
}

static const std::vector<std::string> &inner_switch_words()
{
    static const std::vector<std::string> w = {
        "里面", "内衣", "贴身", "脱下", "脱掉", "脱了", "敞开",
        "掀开", "掀起", "掀起来", "撩起", "撩开", "解开"
    };
    return w;
}

static const std::vector<std::string> &weapon_words()
{
    static const std::vector<std::string> w = {
        "剑", "刀", "枪", "斧", "锤", "盾", "武器"
    };
    return w;
}

static const std::vector<std::string> &weapon_excludes()
{
    // 「枪眼」里的「枪」不是武器；「手枪」不排除，仍可命中手持/腰挂枪械
    static const std::vector<std::string> w = { "枪眼" };
    return w;
}

static const std::vector<std::string> &followup_words()
{
    static const std::vector<std::string> w = {
        "它", "那件", "这件", "这双", "那双", "这把", "那把", "这顶", "那顶",
        "材质", "防水", "保暖", "厚不厚", "透不透气", "透气", "耐磨", "结实",
        "夹层", "闷不闷"
    };
    return w;
}

// 归一化文本里把排除词替换为等长 ASCII 空格（按字节长度等长，保持 UTF-8 边界，
// 且不会让前后两字粘贴出新的假词）
static std::string mask_excludes( std::string text, const std::vector<std::string> &excludes )
{
    std::vector<std::string> sorted = excludes;
    std::sort( sorted.begin(), sorted.end(),
               []( const std::string &a, const std::string &b ) {
        return a.size() > b.size();
    } );
    for( const std::string &ex : sorted ) {
        if( ex.empty() ) {
            continue;
        }
        for( size_t pos = 0; ( pos = text.find( ex, pos ) ) != std::string::npos; ) {
            text.replace( pos, ex.size(), std::string( ex.size(), ' ' ) );
            pos += ex.size();
        }
    }
    return text;
}

static bool contains_any( const std::string &s, const std::vector<std::string> &words )
{
    if( s.empty() ) {
        return false;
    }
    for( const std::string &w : words ) {
        if( !w.empty() && s.find( w ) != std::string::npos ) {
            return true;
        }
    }
    return false;
}

// 剥离状态/数值后缀得到基础名：去掉全/半角括号及其内容（含（松）（完好）（激活）（取出）
// （64.0 GB空）（腰）（腿）），再剥掉尾部 +数字 / ⁺ 等强化后缀
static std::string strip_status_suffix( const std::string &display_name )
{
    std::string s;
    s.reserve( display_name.size() );
    int depth = 0;
    for( size_t i = 0; i < display_name.size(); ) {
        const size_t len = utf8_seq_len( display_name, i );
        const std::string cp = display_name.substr( i, len );
        if( cp == "（" || cp == "(" ) {
            ++depth;
        } else if( cp == "）" || cp == ")" ) {
            if( depth > 0 ) {
                --depth;
            }
        } else if( depth == 0 ) {
            s += cp;
        }
        i += len;
    }
    const std::string sup_plus = "\xE2\x81\xBA";  // ⁺ U+207A
    const std::string full_plus = "\xEF\xBC\x8B"; // ＋ U+FF0B
    const auto ends_with = []( const std::string &x, const std::string &suf ) {
        return x.size() >= suf.size() &&
               x.compare( x.size() - suf.size(), suf.size(), suf ) == 0;
    };
    bool changed = true;
    while( changed ) {
        changed = false;
        if( ends_with( s, sup_plus ) ) {
            s.erase( s.size() - sup_plus.size() );
            changed = true;
            continue;
        }
        size_t p = s.size();
        while( p > 0 && s[p - 1] >= '0' && s[p - 1] <= '9' ) {
            --p;
        }
        if( p < s.size() && p > 0 ) {
            if( s[p - 1] == '+' ) {
                s.erase( p - 1 );
                changed = true;
                continue;
            }
            if( p >= full_plus.size() + 1 &&
                s.compare( p - 1 - full_plus.size(), full_plus.size(), full_plus ) == 0 ) {
                s.erase( p - 1 - full_plus.size() );
                changed = true;
                continue;
            }
        }
        if( !s.empty() && s.back() == '+' ) {
            s.pop_back();
            changed = true;
        }
    }
    return trim( s );
}

// 装备池条目：与 worn_visibility_to_string 同一套分类口径
struct entry {
    int role = 0;             // 0 = npc（射命丸·文），1 = player（zhao）
    const item *it = nullptr;
    std::string role_name;
    std::string part;         // 部位标签 / 手持 / 披挂用具 / 内层遮挡
    std::string name;         // 完整显示名（保留状态后缀）
    std::string base_norm;    // 归一化基础名（剥离状态后缀后）
    std::string key;          // role + "|" + item_type_id，去重键
};

struct hit {
    entry e;
    int priority = 9;         // 1=P1, 2=P2, 3=P3
    bool weighted = false;    // 是否命中归属倾向加权
};

// 按 worn_visibility_to_string 同口径分类，输出可检索的装备池
static std::vector<entry> collect_pool( Character &c, int role, bool include_inner )
{
    const tname::segment_bitset worn_name = worn_name_bits();
    auto iname = [&]( const item &it ) {
        return remove_color_tags( it.tname( 1, worn_name ) );
    };

    std::vector<item *> all;
    c.worn.inv_dump( all );

    std::set<const item *> classified;
    std::vector<const item *> belt_items;
    std::vector<const item *> inner_items;
    std::vector<const item *> accessory_items;
    std::vector<const item *> cover_items;

    for( const item *it : all ) {
        const std::vector<layer_level> layers = it->get_layer();
        const bool has_belted = std::find( layers.begin(), layers.end(), layer_level::BELTED ) !=
                                layers.end();
        const bool has_visible_layer = std::any_of( layers.begin(), layers.end(),
                                       []( const layer_level l ) {
            return l != layer_level::BELTED;
        } );
        if( has_belted && !has_visible_layer ) {
            belt_items.push_back( it );
            classified.insert( it );
            continue;
        }
        const islot_armor *armor = it->find_armor_data();
        if( armor == nullptr || ( armor->data.empty() && armor->sub_data.empty() ) ) {
            accessory_items.push_back( it );
            classified.insert( it );
            continue;
        }
        cover_items.push_back( it );
    }

    static const char *const part_order[] = {
        "头部", "口部", "耳部/饰品", "眼部", "手部", "手臂", "腿部", "脚部", "躯干"
    };
    std::map<std::string, std::vector<const item *>> by_part;
    auto push_unique = []( std::vector<const item *> &v, const item *it ) {
        if( std::find( v.begin(), v.end(), it ) == v.end() ) {
            v.push_back( it );
        }
    };
    for( const item *it : accessory_items ) {
        push_unique( by_part["耳部/饰品"], it );
    }
    const std::vector<bodypart_id> all_bp = c.get_all_body_parts();
    for( const bodypart_id &bp : all_bp ) {
        const char *label = ai_visible_part_label( bp );
        if( !label ) {
            continue;
        }
        int max_layer = -1;
        std::vector<const item *> cover_here;
        for( const item *it : cover_items ) {
            if( !it->covers( bp ) ) {
                continue;
            }
            const int l = ai_item_layer_at( *it, bp );
            if( l > max_layer ) {
                max_layer = l;
            }
            cover_here.push_back( it );
        }
        for( const item *it : cover_here ) {
            if( ai_item_layer_at( *it, bp ) == max_layer ) {
                push_unique( by_part[label], it );
                classified.insert( it );
            }
        }
    }
    for( const item *it : cover_items ) {
        if( classified.count( it ) != 0 ) {
            continue;
        }
        bool covers_any = false;
        for( const bodypart_id &bp : all_bp ) {
            if( it->covers( bp ) ) {
                covers_any = true;
                break;
            }
        }
        if( covers_any ) {
            inner_items.push_back( it );
            classified.insert( it );
        }
    }

    std::vector<entry> pool;
    const std::string role_name = c.get_name();
    auto add = [&]( const item *it, const std::string &part, const std::string &name ) {
        if( it == nullptr ) {
            return;
        }
        entry e;
        e.role = role;
        e.it = it;
        e.role_name = role_name;
        e.part = part;
        e.name = name;
        e.base_norm = norm_name_for_match( strip_status_suffix( name ) );
        e.key = std::to_string( role ) + "|" + it->typeId().str();
        pool.push_back( e );
    };
    for( const char *label : part_order ) {
        auto f = by_part.find( label );
        if( f == by_part.end() ) {
            continue;
        }
        for( const item *it : f->second ) {
            add( it, label, iname( *it ) );
        }
    }
    {
        const item_location wield = c.get_wielded_item();
        if( wield ) {
            add( wield.get_item(), "手持", wielded_to_string( wield ) );
        }
    }
    for( const item *it : belt_items ) {
        add( it, "披挂用具", iname( *it ) );
    }
    if( include_inner ) {
        for( const item *it : inner_items ) {
            add( it, "内层遮挡", iname( *it ) );
        }
    }
    return pool;
}

// 返回某角色 worn 中「外观可见 / 外挂与手持」的 item 指针集合（即非内层遮挡、非贴身层）。
// 复用 collect_pool 同口径分类，供玩家穿着明细隐私过滤使用：不在此集合内的 worn
// 属于内层遮挡 / 纯贴身层（护齿牙套、潜水短裤等），默认不展示。
static std::set<const item *> visible_worn_set( Character &c )
{
    std::set<const item *> visible;
    for( const entry &e : collect_pool( c, 1, false ) ) {
        if( e.it != nullptr ) {
            visible.insert( e.it );
        }
    }
    return visible;
}

// 屏蔽祈使句里「让/给/叫/帮 + 我 + 看/瞧/瞅/摸」中的「我」为等长空格：
// 这类句式里「我」是观看者/请求对象，不是衣服主人（如「把衣服掀开来让我看看」）。
// 用等长 ASCII 空格替换，避免删除后被前后字拼出新假词；只屏蔽紧邻使役词与观看动词
// 的那个「我」，同句里另有真正表归属的「我」（如「让我看看我穿了什么」）仍照常保留。
static std::string mask_viewer_wo( const std::string &norm )
{
    static const std::vector<std::string> causatives = { "让", "给", "叫", "帮" };
    static const std::vector<std::string> verbs = { "看", "瞧", "瞅", "摸", "检" };
    std::string out = norm;
    for( size_t i = 0; i < out.size(); ) {
        const size_t wlen = utf8_seq_len( out, i );
        if( out.compare( i, wlen, "我" ) == 0 ) {
            bool prev_ok = false;
            if( i >= 3 ) {
                for( const std::string &c : causatives ) {
                    if( out.compare( i - 3, 3, c ) == 0 ) {
                        prev_ok = true;
                        break;
                    }
                }
            }
            bool next_ok = false;
            if( i + wlen < out.size() ) {
                for( const std::string &v : verbs ) {
                    if( out.compare( i + wlen, 3, v ) == 0 ) {
                        next_ok = true;
                        break;
                    }
                }
            }
            if( prev_ok && next_ok ) {
                out.replace( i, wlen, wlen, ' ' );
            }
        }
        i += wlen;
    }
    return out;
}

// 归属倾向：含「你」不含「我」→ npc 优先；含「我」不含「你」→ player 优先；其余交替
// 先屏蔽「让我看看」这类观看者「我」，避免把对 NPC 下指令的祈使句误判成玩家自己
static std::optional<bool> owner_bias( const std::string &norm )
{
    const std::string text = mask_viewer_wo( norm );
    const bool has_you = text.find( "你" ) != std::string::npos;
    const bool has_wo = text.find( "我" ) != std::string::npos;
    if( has_you && !has_wo ) {
        return true;
    }
    if( has_wo && !has_you ) {
        return false;
    }
    return std::nullopt;
}

// P2 武器类别词命中的披挂用具判定：武器/护具/鞘具
static bool is_weapon_gear( const std::string &name )
{
    static const std::vector<std::string> clues = {
        "剑", "刀", "枪", "斧", "锤", "盾", "鞘", "套", "袋", "弩", "弓", "弹匣",
        "护具", "护甲", "头盔"
    };
    return contains_any( name, clues );
}

// 描述清洗：压平空白、去 UI 操作键位提示尾句、按 UTF-8 码点安全截断（优先句末标点收口）
static std::string clean_description( const item *it )
{
    if( it == nullptr || it->type == nullptr ) {
        return "";
    }
    std::string desc = remove_color_tags( it->type->description.translated() );
    if( desc.empty() ) {
        return "";
    }
    std::string cleaned;
    cleaned.reserve( desc.size() );
    bool prev_space = false;
    for( size_t i = 0; i < desc.size(); ) {
        const size_t len = utf8_seq_len( desc, i );
        const std::string cp = desc.substr( i, len );
        if( cp == "\r" || cp == "\n" || cp == "\t" || cp == " " ) {
            if( !prev_space ) {
                cleaned += ' ';
                prev_space = true;
            }
        } else {
            cleaned += cp;
            prev_space = false;
        }
        i += len;
    }
    cleaned = trim( cleaned );
    // 去掉包含「按下 [」「按 [」的纯 UI 操作提示尾句（回退到该句句首）
    size_t ui = cleaned.find( "按下 [" );
    if( ui == std::string::npos ) {
        ui = cleaned.find( "按 [" );
    }
    if( ui != std::string::npos ) {
        size_t sent = std::string::npos;
        static const std::vector<std::string> puncts = { "。", "！", "？", "；", ".", "!", "?" };
        for( const std::string &p : puncts ) {
            const size_t pos = cleaned.rfind( p, ui );
            if( pos != std::string::npos && ( sent == std::string::npos || pos > sent ) ) {
                sent = pos;
            }
        }
        if( sent == std::string::npos ) {
            cleaned.clear();
        } else {
            cleaned = trim( cleaned.substr( 0, sent + utf8_seq_len( cleaned, sent ) ) );
        }
    }
    if( cleaned.empty() ) {
        return "";
    }
    // 按码点计上限约 100 字符，优先在句末标点收口；超长末尾加「…」
    static const int max_chars = 100;
    int count = 0;
    size_t cut = cleaned.size();
    size_t last_punct_end = 0;
    static const std::set<std::string> end_puncts = {
        "。", "！", "？", "；", ";", ".", "!", "?"
    };
    for( size_t i = 0; i < cleaned.size(); ) {
        const size_t len = utf8_seq_len( cleaned, i );
        const std::string cp = cleaned.substr( i, len );
        ++count;
        if( end_puncts.count( cp ) != 0 ) {
            last_punct_end = i + len;
        }
        if( count > max_chars ) {
            cut = i;
            break;
        }
        i += len;
    }
    if( cut < cleaned.size() ) {
        if( last_punct_end > 0 && last_punct_end <= cut ) {
            return trim( cleaned.substr( 0, last_punct_end ) );
        }
        return trim( cleaned.substr( 0, cut ) ) + "…";
    }
    return cleaned;
}

static int part_rank( const std::string &part )
{
    static const std::vector<std::string> order = {
        "头部", "口部", "耳部/饰品", "眼部", "手部", "手臂", "腿部", "脚部", "躯干",
        "手持", "披挂用具", "内层遮挡"
    };
    auto it = std::find( order.begin(), order.end(), part );
    return it == order.end() ? 100 : static_cast<int>( it - order.begin() );
}

} // namespace ai_equip_desc

// 无状态回看：取对话历史里紧邻上一条 user 消息（去掉 "[第N年 季 第M日 HH:MM] " 前缀），
// 仅当它带合法时间戳且距当前时刻不超过 max_minutes 游戏分钟才返回，否则返回空串。
// 不依赖任何跨轮缓存——读档/切档/换角色后历史时间戳与当前时刻对不上，自然不复用。
std::string ai_recent_prev_user_input( const npc &who, int max_minutes )
{
    static const int minutes_per_day = 1440;
    const int season_days = to_days<int>( calendar::season_length() );
    const int season_minutes = season_days * minutes_per_day;
    const int cur_year = to_turns<int>( calendar::turn - calendar::turn_zero ) /
                         to_turns<int>( calendar::year_length() ) + 1;
    const int cur_season = static_cast<int>( season_of_year( calendar::turn ) );
    const int cur_day = day_of_season<int>( calendar::turn ) + 1;
    const int cur_abs = ( ( cur_year - 1 ) * 4 + cur_season ) * season_minutes +
                        ( cur_day - 1 ) * minutes_per_day +
                        hour_of_day<int>( calendar::turn ) * 60 +
                        minute_of_hour<int>( calendar::turn );

    const std::vector<std::pair<std::string, std::string>> &hist = who.ai.ai_chat_history;
    for( auto it = hist.rbegin(); it != hist.rend(); ++it ) {
        if( it->first != "user" ) {
            continue;
        }
        const std::string &s = it->second;
        if( s.rfind( "[第", 0 ) != 0 ) {
            return "";   // 紧邻上一条是旧格式（无时间戳），不做回看
        }
        const size_t close = s.find( ']' );
        if( close == std::string::npos ) {
            return "";
        }
        int year = 0, season_idx = 0, day = 0, hour = 0, minute = 0;
        bool has_year_season = false;
        if( !ai_parse_time_stamp_ex( s.substr( 0, close + 1 ), year, season_idx, day, hour, minute,
                                     has_year_season ) ) {
            return "";
        }
        int diff = 0;
        if( has_year_season ) {
            const int past_abs = ( ( year - 1 ) * 4 + season_idx ) * season_minutes +
                                 ( day - 1 ) * minutes_per_day + hour * 60 + minute;
            diff = cur_abs - past_abs;
        } else {
            const int cur_base = ( ( cur_year - 1 ) * 4 + cur_season ) * season_minutes;
            const int past_abs = cur_base + ( day - 1 ) * minutes_per_day + hour * 60 + minute;
            diff = cur_abs - past_abs;
            if( diff < 0 && day > cur_day ) {
                diff += season_minutes;
            }
        }
        if( diff < 0 || diff > max_minutes ) {
            return "";   // 未来记录或相隔太久，不复用
        }
        return trim( s.substr( close + 1 ) );
    }
    return "";
}

void ai_worn_detail_targets( const std::string &input, bool &show_npc, bool &show_player )
{
    static const std::vector<std::string> both_words = {
        "咱们", "咱俩", "我们", "两人", "彼此", "双方", "各自"
    };
    static const std::vector<std::string> npc_words = { "你", "文文", "射命丸" };
    static const std::vector<std::string> player_words = { "我", "zhao" };
    // 先屏蔽「让我看看」这类祈使句中的观看者「我」，它不指向玩家自己的穿着
    const std::string norm = ai_equip_desc::mask_viewer_wo( norm_name_for_match( input ) );
    const bool has_both = ai_equip_desc::contains_any( norm, both_words );
    const bool has_npc = ai_equip_desc::contains_any( norm, npc_words );
    const bool has_player = ai_equip_desc::contains_any( norm, player_words );
    if( has_both || ( has_npc && has_player ) ) {
        show_npc = true;
        show_player = true;
    } else if( has_npc ) {
        show_npc = true;
        show_player = false;
    } else if( has_player ) {
        show_npc = false;
        show_player = true;
    } else {
        // 未明确指向（如「穿着明细」「看看衣服」）：默认仅展开 NPC，更省 token 且贴合默认语境
        show_npc = true;
        show_player = false;
    }
}

std::string ai_equipment_desc_for_input( const std::string &player_input, npc &who,
                                         const std::string &prev_user_input,
                                         const ai_worn_detail_ctx &detail_ctx )
{
    using namespace ai_equip_desc;
    // 对一段输入文本跑一次完整匹配（Step 2/3 + B.1 + 去重/排序），返回有序候选。
    // 本轮输入与「无状态回看」的上一条 user 消息共用同一套匹配逻辑，不依赖任何跨轮缓存。
    auto match_for = [&]( const std::string &text,
                          const ai_worn_detail_ctx &ctx ) -> std::vector<hit> {
        const std::string norm = norm_name_for_match( text );
        if( norm.empty() ) {
            return {};
        }

        // Step 2：内层开关；zhao 的内层遮挡始终不注入（防透视）
        const bool unlock_npc_inner = contains_any( norm, inner_switch_words() );
        std::vector<entry> pool = collect_pool( who, 0, unlock_npc_inner );
        {
            std::vector<entry> pp = collect_pool( get_player_character(), 1, false );
            pool.insert( pool.end(), pp.begin(), pp.end() );
        }

        // Step 3：分层匹配
        std::vector<hit> hits;
        const std::optional<bool> bias = owner_bias( norm );
        auto weight_of = [&]( int role ) {
            return bias.has_value() && ( *bias == ( role == 0 ) );
        };

        // 内层开关命中：直接收集 npc 的内层遮挡装备作为候选（如「你里面穿的什么？」），
        // 隐私硬规则下 pool 仅含 npc 内层，player 内层始终不进池
        if( unlock_npc_inner ) {
            for( const entry &e : pool ) {
                if( e.role == 0 && e.part == "内层遮挡" ) {
                    hits.push_back( { e, 1, weight_of( e.role ) } );
                }
            }
        }

        // P1：显式装备名（基础名归一化后长度 >= 2 且是输入子串）
        for( const entry &e : pool ) {
            if( norm_char_count( e.base_norm ) < 2 ) {
                continue;
            }
            if( norm.find( e.base_norm ) != std::string::npos ) {
                hits.push_back( { e, 1, weight_of( e.role ) } );
            }
        }
        // P2：武器/手持类别词（独立副本屏蔽武器排除词）
        const std::string weapon_masked = mask_excludes( norm, weapon_excludes() );
        if( contains_any( weapon_masked, weapon_words() ) ) {
            for( const entry &e : pool ) {
                if( e.part != "手持" && e.part != "披挂用具" ) {
                    continue;
                }
                if( is_weapon_gear( e.name ) ) {
                    hits.push_back( { e, 2, weight_of( e.role ) } );
                }
            }
        }
        // P3：身体部位词（每部位独立掩码，排除词替换等长空格后再测触发词）
        for( const part_rule &rule : part_rules() ) {
            const std::string masked = mask_excludes( norm, rule.excludes );
            bool hit = contains_any( masked, rule.triggers );
            // 组合词「腿脚」独立检查，同时触发 leg 与 foot
            if( !hit && ( rule.key == "leg" || rule.key == "foot" ) &&
                norm.find( "腿脚" ) != std::string::npos ) {
                hit = true;
            }
            if( !hit ) {
                continue;
            }
            for( const entry &e : pool ) {
                if( e.part == rule.label ) {
                    hits.push_back( { e, 3, weight_of( e.role ) } );
                }
            }
        }

        // B.1 单目标收束：本轮触发了穿着明细且为严格单目标时，P3 部位泛词（如「身上」「衣服」）
        // 命中的条目仅保留同一目标角色，避免玩家问「你」却把 zhao 的同款装备单独冒出来。
        // P1 显式装备名（priority 1）与 P2 武器类别词（priority 2）不受影响，仍可命中另一方。
        if( ctx.triggered && ( ctx.show_npc != ctx.show_player ) ) {
            const int target_role = ctx.show_npc ? 0 : 1;
            hits.erase( std::remove_if( hits.begin(), hits.end(), [&]( const hit &h ) {
                return h.priority == 3 && h.e.role != target_role;
            } ), hits.end() );
        }

        // Step 5：按 (role, item_type_id) 去重，同键取更高优先级 / 加权
        std::map<std::string, hit> uniq;
        for( const hit &h : hits ) {
            auto f = uniq.find( h.e.key );
            if( f == uniq.end() || h.priority < f->second.priority ||
                ( h.priority == f->second.priority && h.weighted && !f->second.weighted ) ) {
                uniq[h.e.key] = h;
            }
        }
        std::vector<hit> picked;
        picked.reserve( uniq.size() );
        for( auto &kv : uniq ) {
            picked.push_back( kv.second );
        }
        std::stable_sort( picked.begin(), picked.end(), []( const hit &a, const hit &b ) {
            if( a.priority != b.priority ) {
                return a.priority < b.priority;
            }
            if( a.weighted != b.weighted ) {
                return a.weighted > b.weighted;
            }
            if( a.e.role != b.e.role ) {
                return a.e.role < b.e.role;   // 角色默认顺序：npc 优先于 player
            }
            return part_rank( a.e.part ) < part_rank( b.e.part );
        } );
        return picked;
    };

    std::vector<hit> picked = match_for( player_input, detail_ctx );

    // 无状态回看：仅当本轮 0 命中且原文命中追问词时，从紧邻上一条 user 消息
    // （由 ai_recent_prev_user_input 取得，带时间戳且间隔不久）复跑一次匹配逻辑。
    if( picked.empty() && !prev_user_input.empty() &&
        contains_any( norm_name_for_match( player_input ), followup_words() ) ) {
        picked = match_for( prev_user_input, ai_worn_detail_ctx{} );
    }

    // Step 5 限流：单轮最多 4 条
    static const int max_items = 4;
    if( static_cast<int>( picked.size() ) > max_items ) {
        picked.resize( max_items );
    }

    if( picked.empty() ) {
        return "";
    }

    // B.2 跨块去重：移除本轮穿着明细中「实际打印过 description」的条目。
    // 只按 emitted_desc_keys 过滤，纯名称行不在集合里、不会被误删。
    std::vector<hit> remaining;
    remaining.reserve( picked.size() );
    for( const hit &h : picked ) {
        if( detail_ctx.emitted_desc_keys.count( h.e.key ) == 0 ) {
            remaining.push_back( h );
        }
    }

    // B.3 跨角色同描述合并：按 (item_type_id, cleaned_description) 分组，
    // 同组同时含 npc 与 player 且描述完全相同时合并为 1 行（严禁丢状态后缀）。
    struct merged_line {
        const hit *npc = nullptr;
        const hit *player = nullptr;
        std::string desc;
    };
    std::vector<merged_line> lines;
    std::map<std::string, size_t> group_index;
    for( const hit &h : remaining ) {
        const std::string desc = clean_description( h.e.it );
        if( desc.empty() ) {
            continue;
        }
        const std::string gk = h.e.it->typeId().str() + "\x1F" + desc;
        auto f = group_index.find( gk );
        size_t idx;
        if( f == group_index.end() ) {
            idx = lines.size();
            group_index[gk] = idx;
            lines.push_back( merged_line{} );
            lines.back().desc = desc;
        } else {
            idx = f->second;
        }
        if( h.e.role == 0 ) {
            lines[idx].npc = &h;
        } else {
            lines[idx].player = &h;
        }
    }

    // Step 6/7 / B.4：拼装输出，0 条则整块（含标题行）省略
    std::string body;
    for( const merged_line &l : lines ) {
        if( l.npc != nullptr && l.player != nullptr ) {
            const entry &a = l.npc->e;
            const entry &b = l.player->e;
            if( a.part == b.part && a.name == b.name ) {
                body += "- " + a.role_name + " / " + b.role_name + " · " + a.part +
                        "「" + a.name + "」：" + l.desc + "\n";
            } else {
                body += "- " + a.role_name + "（" + a.part + "「" + a.name + "」） / " +
                        b.role_name + "（" + b.part + "「" + b.name + "」）：" + l.desc + "\n";
            }
        } else {
            const entry &e = l.npc != nullptr ? l.npc->e : l.player->e;
            body += "- " + e.role_name + " · " + e.part + "「" + e.name + "」：" + l.desc + "\n";
        }
    }
    if( body.empty() ) {
        return "";
    }

    return "\n# 提及装备说明（结构、材质与外观事实参考；若当前话题未涉及穿戴或触感，无需强行提起）\n" +
           body;
}

// 游戏内日期标注：第N年 季 第M日（与「灾变始于」同格式；年份公式与 to_string(time_point) 一致）
static std::string ai_calendar_date( const time_point &p )
{
    const int year = to_turns<int>( p - calendar::turn_zero ) /
                     to_turns<int>( calendar::year_length() ) + 1;
    return string_format( "第%d年 %s 第%d日", year,
                          calendar::name_season( season_of_year( p ) ),
                          day_of_season<int>( p ) + 1 );
}

std::string ai_time_stamp( const time_point &p )
{
    return "[" + ai_calendar_date( p ) + string_format( " %02d:%02d] ",
            hour_of_day<int>( p ), minute_of_hour<int>( p ) );
}

// 解析历史时间戳：新格式「[第N年 季 第M日 HH:MM]」与旧格式「[第M日 HH:MM]」都认。
// 只取出日号/时/分（用于间隔计算与格式校验）；年季不参与计算。
bool ai_parse_time_stamp( const std::string &s, int &day, int &hour, int &minute )
{
    int year = 0, d = 0, h = 0, m = 0;
    char season[32] = { 0 };
    if( std::sscanf( s.c_str(), "[第%d年 %31s 第%d日 %d:%d]", &year, season, &d, &h, &m ) == 5 ) {
        day = d; hour = h; minute = m;
        return true;
    }
    if( std::sscanf( s.c_str(), "[第%d日 %d:%d]", &d, &h, &m ) == 3 ) {
        day = d; hour = h; minute = m;
        return true;
    }
    return false;
}

// 季节名 → 0..3；无法识别返回 -1（调用方按解析失败处理，避免误归入某一天）
static int ai_season_name_index( const std::string &name )
{
    if( name.find( "春" ) != std::string::npos || name == "Spring" || name == "spring" ) {
        return 0;
    }
    if( name.find( "夏" ) != std::string::npos || name == "Summer" || name == "summer" ) {
        return 1;
    }
    if( name.find( "秋" ) != std::string::npos || name == "Autumn" || name == "autumn" ||
        name == "Fall" || name == "fall" ) {
        return 2;
    }
    if( name.find( "冬" ) != std::string::npos || name == "Winter" || name == "winter" ) {
        return 3;
    }
    return -1;
}

bool ai_parse_time_stamp_ex( const std::string &s, int &year, int &season_idx, int &day,
                             int &hour, int &minute, bool &has_year_season )
{
    int y = 0, d = 0, h = 0, m = 0;
    char season[32] = { 0 };
    if( std::sscanf( s.c_str(), "[第%d年 %31s 第%d日 %d:%d]", &y, season, &d, &h, &m ) == 5 ) {
        const int si = ai_season_name_index( season );
        if( si < 0 ) {
            return false;
        }
        year = y; season_idx = si; day = d; hour = h; minute = m;
        has_year_season = true;
        return true;
    }
    if( std::sscanf( s.c_str(), "[第%d日 %d:%d]", &d, &h, &m ) == 3 ) {
        year = 0; season_idx = 0; day = d; hour = h; minute = m;
        has_year_season = false;
        return true;
    }
    return false;
}

// 游戏内时刻标注：同一天只写 HH:MM，跨天带日号避免把昨晚的事当成刚才
static std::string ai_scene_time_label( int turn )
{
    const time_point tp = time_point::from_turn( turn );
    if( season_of_year( tp ) == season_of_year( calendar::turn ) &&
        day_of_season<int>( tp ) == day_of_season<int>( calendar::turn ) ) {
        return string_format( "%02d:%02d", hour_of_day<int>( tp ), minute_of_hour<int>( tp ) );
    }
    return string_format( "第%d日 %02d:%02d", day_of_season<int>( tp ) + 1,
                          hour_of_day<int>( tp ), minute_of_hour<int>( tp ) );
}

// 清洗后的单条游戏消息：供「# 近期见闻」与后续时间段采样共用
struct ai_cleaned_message {
    int turn = 0;
    int last_turn = 0;             // 折叠后的最后一条原始消息回合（未折叠时等于 turn）
    std::string time_label;        // 游戏内时刻标注（同天 HH:MM，跨天带日号）
    std::string text;              // 清洗后的正文
    bool npc_worn_event = false;   // 是否为该 NPC 自己的穿/脱衣事件
};

// 「将 <物品> 放进 <容器>」消息解析：用于折叠连续装箱刷屏。
// 游戏原句（activity_item_handling.cpp）：`你将 %1$s 放进 %2$s 的 %3$s。` /
// `你将一些物品放进 %1$s 的 %2$s。`，经 replace_player_you 后主语变成玩家名；
// get_with_count() 追加的「 x N」重复计数单独解析。
struct ai_put_into_info {
    bool matched = false;
    std::string dest;   // 「放进 ...」后缀（含句末标点）
    std::string item;   // 物品名；「一些物品」为空
    int repeat = 1;     // 消息自带重复次数
};

static ai_put_into_info ai_parse_put_into( const std::string &text, const std::string &player_name )
{
    ai_put_into_info info;
    std::string body = text;
    const size_t cnt_pos = body.rfind( " x " );
    if( cnt_pos != std::string::npos && cnt_pos + 3 < body.size() ) {
        bool all_digits = true;
        for( size_t i = cnt_pos + 3; i < body.size(); ++i ) {
            if( body[i] < '0' || body[i] > '9' ) {
                all_digits = false;
                break;
            }
        }
        if( all_digits ) {
            info.repeat = std::atoi( body.c_str() + cnt_pos + 3 );
            if( info.repeat < 1 ) {
                info.repeat = 1;
            }
            body.erase( cnt_pos );
        }
    }
    const std::string prefix = player_name + "将";
    if( body.compare( 0, prefix.size(), prefix ) != 0 ) {
        return info;
    }
    const size_t put_pos = body.find( "放进 " );
    if( put_pos == std::string::npos ) {
        return info;
    }
    const std::string before = body.substr( prefix.size(), put_pos - prefix.size() );
    std::string item;
    if( before == "一些物品" ) {
        item.clear();
    } else if( before.size() >= 2 && before.front() == ' ' && before.back() == ' ' ) {
        item = before.substr( 1, before.size() - 2 );
    } else {
        return info;
    }
    info.matched = true;
    info.dest = body.substr( put_pos );
    info.item = item;
    return info;
}

// 折叠行文案：最多保留 3 个物品名 + 总次数，避免逐件罗列
static std::string ai_put_into_merged_text( const std::string &player_name, const std::string &dest,
        const std::vector<std::string> &names, int total )
{
    std::string d = dest;
    if( !d.empty() && d.back() == '。' ) {
        d.pop_back();
    }
    std::string out;
    if( names.empty() ) {
        out = player_name + "将多件物品";
    } else {
        out = player_name + "将 ";
        for( size_t i = 0; i < names.size(); ++i ) {
            if( i > 0 ) {
                out += "、";
            }
            out += names[i];
        }
        out += " 等物品";
    }
    return out + d + string_format( "（共 %d 次）。", total );
}

// 共享消息清洗管道：去色标签 → 噪声黑名单 → 换装分类 → 「你」→玩家名 → 剥物品符号 → 尸体内容物截断
// → 伤口包扎/消毒失效同类提示合并（原地保留最后一次出现）→ 相邻同容器「放进」消息折叠。
// 所有需要消费游戏消息日志的地方都走这里，保证过滤与改写口径一致。
static std::vector<ai_cleaned_message> ai_clean_recent_messages(
    const std::vector<Messages::recent_message> &recent,
    const std::string &player_name, const std::string &npc_name )
{
    // 第一阶段：逐条清洗并过滤噪声（先不折叠，方便后面按时间顺序合并失效提示）
    std::vector<ai_cleaned_message> entries;
    entries.reserve( recent.size() );
    for( const Messages::recent_message &m : recent ) {
        // 游戏消息是玩家视角，「你」指玩家本人。原样注入会让 NPC 把玩家的动作
        // 当成自己的（"你放慢脚步，说你的观点"）。故先按原文做噪声/换装判定，
        // 再把「你」替换成玩家名后输出，避免人称错位。
        const std::string raw = remove_color_tags( m.text );
        if( is_rumor_noise( raw ) ) {
            continue;
        }
        const bool npc_worn_event = raw.find( npc_name ) != std::string::npos &&
                                    ( raw.find( "穿上了" ) != std::string::npos ||
                                      raw.find( "脱下了" ) != std::string::npos );
        std::string text = strip_item_symbols(
                               replace_player_you( raw, player_name ) );
        // 尸体名称自带容器内容物段（"> 2 服装 / 3 物品"），对现场描述无信息量且占 token。
        // 只砍尸体消息（"在这里看到 … 的尸体"），背包/盒子等其他容器的内容物保留。
        // 中文尸体名固定含「尸体」；剥皮/切块等条件名（carcass）译名未验证，不在本轮范围。
        const size_t contents_sep = text.find( " > " );
        if( contents_sep != std::string::npos &&
            text.substr( 0, contents_sep ).find( "尸体" ) != std::string::npos ) {
            text.erase( contents_sep );
        }
        ai_cleaned_message item;
        item.turn = m.turn;
        item.last_turn = m.turn;
        item.time_label = ai_scene_time_label( m.turn );
        item.text = std::move( text );
        item.npc_worn_event = npc_worn_event;
        entries.push_back( std::move( item ) );
    }

    // 第二阶段：伤口包扎/消毒失效同类提示合并（只限这两类，不泛化到其他消息）。
    // 同一窗口里反复播报的失效提示只在最后一次出现的位置保留一条并标次数，
    // 时间轴保持单调（不把旧时刻的行挪到末尾去）。
    {
        int bandage_total = 0;
        int disinfect_total = 0;
        for( const ai_cleaned_message &e : entries ) {
            if( e.text.find( "包扎失效" ) != std::string::npos ) {
                ++bandage_total;
            } else if( e.text.find( "消毒失效" ) != std::string::npos ) {
                ++disinfect_total;
            }
        }
        if( bandage_total > 0 || disinfect_total > 0 ) {
            int bandage_seen = 0;
            int disinfect_seen = 0;
            std::vector<ai_cleaned_message> merged;
            merged.reserve( entries.size() );
            for( ai_cleaned_message &e : entries ) {
                if( e.text.find( "包扎失效" ) != std::string::npos ) {
                    if( ++bandage_seen != bandage_total ) {
                        continue;
                    }
                    if( bandage_total > 1 ) {
                        e.text += string_format( "（同类提示共 %d 次）", bandage_total );
                    }
                } else if( e.text.find( "消毒失效" ) != std::string::npos ) {
                    if( ++disinfect_seen != disinfect_total ) {
                        continue;
                    }
                    if( disinfect_total > 1 ) {
                        e.text += string_format( "（同类提示共 %d 次）", disinfect_total );
                    }
                }
                merged.push_back( std::move( e ) );
            }
            entries = std::move( merged );
        }
    }

    // 第三阶段：往购物车/容器连续塞几十件东西会刷满窗口与字符上限：
    // 相邻同目标「放进」消息折叠为一行（放在失效提示合并之后，保持时间轴顺序）
    std::vector<ai_cleaned_message> out;
    out.reserve( entries.size() );
    bool put_run_active = false;
    std::string put_run_dest;
    std::vector<std::string> put_run_names;
    int put_run_total = 0;
    size_t put_run_index = 0;
    for( ai_cleaned_message &item : entries ) {
        const ai_put_into_info put = ai_parse_put_into( item.text, player_name );
        if( put.matched && put_run_active && put.dest == put_run_dest ) {
            if( !put.item.empty() &&
                std::find( put_run_names.begin(), put_run_names.end(), put.item ) == put_run_names.end() &&
                put_run_names.size() < 3 ) {
                put_run_names.push_back( put.item );
            }
            put_run_total += put.repeat;
            out[put_run_index].text = ai_put_into_merged_text( player_name, put_run_dest,
                                       put_run_names, put_run_total );
            out[put_run_index].last_turn = item.last_turn;
            continue;
        }
        if( put.matched ) {
            put_run_active = true;
            put_run_dest = put.dest;
            put_run_names.clear();
            if( !put.item.empty() ) {
                put_run_names.push_back( put.item );
            }
            put_run_total = put.repeat;
            put_run_index = out.size();
        } else {
            put_run_active = false;
        }
        out.push_back( std::move( item ) );
    }
    return out;
}

std::string build_scene_snapshot( npc &who, const std::string &player_input,
                                  int journal_covered_turn, bool update_baseline )
{
    Character &player = get_player_character();
    // 先缓存上次快照值，供文末「与上次交谈时相比」段并排显示（各段随后会回写新值）
    const std::string prev_weather = who.ai.ai_last_weather;
    const std::string prev_temp = who.ai.ai_last_temp;
    const std::string prev_region = who.ai.ai_last_region;
    const std::string prev_town = who.ai.ai_last_town;
    const std::string prev_worn = who.ai.ai_last_worn;
    const std::string prev_player_worn = who.ai.ai_last_player_worn;
    const int prev_npc_pain = who.ai.ai_last_pain;
    const int prev_npc_hp = who.ai.ai_last_hp;
    const int prev_npc_wounded = who.ai.ai_last_wounded_parts;
    const int prev_player_pain = who.ai.ai_last_player_pain;
    const int prev_player_hp = who.ai.ai_last_player_hp;
    const int prev_player_wounded = who.ai.ai_last_player_wounded_parts;
    const int prev_scene_turn = who.ai.ai_last_scene_turn;
    // 距上次对话的间隔统一由快照基线 prev_scene_turn 计算（「# 当前场景」与
    // 「# 与上次交谈时相比」共用），避免两处一个「1 天前」一个「刚刚」自相矛盾、
    // 触发时间线校验。turn 换算分钟为 /60（见 calendar.h:261 to_minutes），给语义档位，
    // 不让模型自己拿两个绝对时刻做减法。
    auto prev_gap = [prev_scene_turn]() -> std::string {
        if( prev_scene_turn < 0 ) {
            return "无记录";
        }
        const int diff_turns = to_turn<int>( calendar::turn ) - prev_scene_turn;
        if( diff_turns < 0 ) {
            return "记忆记录晚于当前时刻";
        }
        return ai_elapsed_gap_text( diff_turns / 60 );
    };
    // 近期见闻中 NPC 自己的穿/脱衣事件（消息窗口与快照基线不同源，尾注要一并呈现避免矛盾）
    std::vector<std::string> self_worn_events;
    std::string out;
    std::string scene_block;

    scene_block += "# 当前场景\n";
    // 注：原先这里还有一行 "- 时间：" + to_string( calendar::turn )，它走
    // to_string_time_of_day()，会随玩家「24_HOUR=military」设置输出成 1114.49 这类原生格式，
    // 且与下面的「当前时刻」行重复。已删除，时刻一律由下面的 24 小时制行提供。
    // 距上次对话的间隔与「与上次交谈时相比」同源（快照基线），绝对时刻仍保留供判断昼夜。
    scene_block += string_format( "- 当前时刻：%02d:%02d（24 小时制，现在%s；距上次对话 %s）\n",
                          hour_of_day<int>( calendar::turn ),
                          minute_of_hour<int>( calendar::turn ),
                          ai_calendar_date( calendar::turn ).c_str(),
                          prev_gap().c_str() );
    // 灾变起点的世界日期：给绝对日期锚点，模型据此知道灾变始于哪一天。
    const int start_year = to_turns<int>( calendar::start_of_cataclysm - calendar::turn_zero ) /
                           to_turns<int>( calendar::year_length() ) + 1;
    scene_block += string_format( "- 灾变始于：第%d年 %s 第%d日\n", start_year,
                          calendar::name_season( season_of_year( calendar::start_of_cataclysm ) ),
                          day_of_season<int>( calendar::start_of_cataclysm ) + 1 );
    const std::string cur_weather = get_weather().weather_id->name.translated();
    const std::string cur_temp =
        print_temperature( get_weather().get_temperature( who.pos_bub() ), 0 );
    scene_block += "- 天气：" + cur_weather + "，气温 " + cur_temp + "\n";
    if( update_baseline ) {
        who.ai.ai_last_weather = cur_weather;
        who.ai.ai_last_temp = cur_temp;
    }
    // 天气只讲天上、不讲脚下；补一行具体环境，供模型回答「你现在在哪」。
    // 车内优先，避免「室外+在车里」自相矛盾。
    {
        const map &env_map = get_map();
        const tripoint_bub_ms env_pos = who.pos_bub();
        // veh_at 非空只代表此格有载具部件，人在车内须 is_inside
        const optional_vpart_position vp = env_map.veh_at( env_pos );
        const bool in_vehicle = vp && vp->is_inside();

        std::string env_text;
        if( in_vehicle ) {
            const std::string vname = vp->vehicle().name;   // 不带 "the" 的成员
            env_text = "在「" + ( vname.empty() ? std::string( "载具" ) : vname ) + "」里";
        } else {
            std::string terrain = env_map.maptile_at( env_pos ).get_ter_t().name();
            if( terrain.empty() ) {
                terrain = "地面";
            }
            env_text = std::string( env_map.is_outside( env_pos ) ? "室外，" : "室内，" ) + terrain;
        }

        const float light = env_map.ambient_light_at( env_pos );
        env_text += "；" + std::string( light < 1.0f ? "一片漆黑" :
                                        light < LIGHT_AMBIENT_LOW ? "很暗，几乎看不清" :
                                        light < LIGHT_AMBIENT_LIT ? "光线昏暗" : "光线明亮" );

        // 车内是封闭空间，扫家具意义不大；仅车外/室内扫描半径 2 格
        if( !in_vehicle ) {
            std::vector<std::string> furn_names;
            std::set<int> seen;
            for( int dx = -2; dx <= 2; dx++ ) {
                for( int dy = -2; dy <= 2; dy++ ) {
                    if( dx == 0 && dy == 0 ) {
                        continue;   // 脚下格单独显示，不在「附近有」里重复
                    }
                    const tripoint_bub_ms p( env_pos.x() + dx, env_pos.y() + dy, env_pos.z() );
                    if( !env_map.inbounds( p ) ) {
                        continue;
                    }
                    const const_maptile tile = env_map.maptile_at( p );
                    const furn_id f = tile.get_furn();
                    if( !f || f.id().is_null() ) {
                        continue;
                    }
                    if( seen.insert( f.to_i() ).second ) {   // 按 id 去重
                        furn_names.push_back( tile.get_furn_t().name() );
                    }
                }
            }
            if( furn_names.size() > 6u ) {
                furn_names.resize( 6 );
            }
            if( !furn_names.empty() ) {
                env_text += "；附近有：" + join_names( furn_names );
            }
        }
        // 脚下这一格：车内显示游戏画面里该格的载具部件，车外/室内显示家具
        if( in_vehicle ) {
            if( const std::optional<vpart_reference> dp = vp->part_displayed() ) {
                env_text += "；脚下：" + dp->info().name();
            } else if( env_map.has_furn( env_pos ) ) {
                env_text += "；脚下：" + env_map.maptile_at( env_pos ).get_furn_t().name();
            }
        } else if( env_map.has_furn( env_pos ) ) {
            env_text += "；脚下：" + env_map.maptile_at( env_pos ).get_furn_t().name();
        }
        scene_block += "- 所处环境：" + env_text + "\n";
    }
    // 大地图（overmap）层级信息：所在 OMT 地形 + 最近城镇
    const tripoint_abs_omt omt = coords::project_to<coords::omt>( who.pos_abs() );
    const std::string cur_region = overmap_buffer.ter( omt )->get_name( om_vision_level::full );
    scene_block += "- 你和" + player.get_name() + "所在区域（大地图）：" + cur_region + "\n";
    if( update_baseline ) {
        who.ai.ai_last_region = cur_region;
    }
    const tripoint_abs_sm omt_sm = coords::project_to<coords::sm>( omt );
    const city_reference cref = overmap_buffer.closest_city( omt_sm );
    const std::string cur_town = ( cref && cref.city != nullptr ) ? cref.city->name : "无";
    scene_block += "- 最近的城镇：" + cur_town + "\n";
    if( update_baseline ) {
        who.ai.ai_last_town = cur_town;
    }
    // 当前所在地所属势力：与侧边栏 faction_territory widget 同源，保证 AI 看到的与玩家看到的一致
    scene_block += "- 所有者：" + display::faction_text( player ).first + "\n";

    // 玩家视角可见的生物（已自带可见性过滤并排除玩家自身），按距离档位与所在方向合并
    scene_block += "- 你亲眼看得到：\n";
    const tripoint who_raw = who.pos_bub().raw();
    const map &here = get_map();

    // 档位：0 近处(10格内) / 1 11~20 / 2 21~30 / 3 30格以上
    struct Seen_group {
        int tier = 0;
        std::string dir;
        bool aware = false;
        bool hostile = true;
        std::map<std::string, int> names;   // 名字 -> 数量
    };
    std::vector<Seen_group> groups;
    auto tier_of = []( int d ) -> int {
        if( d <= 10 ) {
            return 0;
        }
        if( d <= 20 ) {
            return 1;
        }
        if( d <= 30 ) {
            return 2;
        }
        return 3;
    };
    auto tier_label = []( int t ) -> std::string {
        switch( t ) {
            case 0:
                return "近处（10格内）";
            case 1:
                return "不远处（11~20格）";
            case 2:
                return "远处（21~30格）";
            default:
                return "更远处（30格外）";
        }
    };

    // 可见性改从 NPC 自己出发：原先列表用玩家视野、距离却从 NPC 算，标签写「你亲眼」，
    // NPC 离队或被墙隔开时会露出破绽。get_visible_creatures 内部已排除 this，
    // 故这里要排除的是玩家（否则「你亲眼看得到」里会出现玩家本人）。
    for( Creature *c : who.get_visible_creatures( 50 ) ) {
        if( c == static_cast<Creature *>( &player ) ) {
            continue;
        }
        const tripoint c_raw = c->pos_bub().raw();
        const int dist = rl_dist( who_raw, c_raw );
        const std::string dir = direction_name( direction_from( who_raw, c_raw ) );
        // 「你们」是群体：察觉 NPC 或玩家任一方都算察觉
        const bool aware = c->sees( here, who ) || c->sees( here, player );
        // 非敌对生物（野鸽等中立动物）单列一组，不跟敌对生物混在一起，
        // 但仍保留察觉状态（「非敌对·已察觉/未察觉你们」），不丢危险感知信息
        const bool hostile = c->attitude_to( player ) == Creature::Attitude::HOSTILE;
        const int tier = tier_of( dist );
        int gi = -1;
        for( int i = 0; i < static_cast<int>( groups.size() ); i++ ) {
            if( groups[i].tier == tier && groups[i].dir == dir && groups[i].aware == aware &&
                groups[i].hostile == hostile ) {
                gi = i;
                break;
            }
        }
        if( gi < 0 ) {
            Seen_group g;
            g.tier = tier;
            g.dir = dir;
            g.aware = aware;
            g.hostile = hostile;
            groups.push_back( g );
            gi = static_cast<int>( groups.size() ) - 1;
        }
        ++groups[gi].names[c->disp_name()];
    }

    if( groups.empty() ) {
        scene_block += "  - 附近没有其他活物\n";
    } else {
        std::sort( groups.begin(), groups.end(), []( const Seen_group & a, const Seen_group & b ) {
            if( a.tier != b.tier ) {
                return a.tier < b.tier;
            }
            return a.dir < b.dir;
        } );
        for( const Seen_group &g : groups ) {
            std::vector<std::string> parts;
            for( const auto &kv : g.names ) {
                if( kv.second > 1 ) {
                    parts.push_back( string_format( "%s ×%d", kv.first, kv.second ) );
                } else {
                    parts.push_back( kv.first );
                }
            }
            const std::string status_text = g.hostile
                                            ? ( g.aware ? "（已察觉你们）" : "（未察觉你们）" )
                                            : ( g.aware ? "（非敌对·已察觉你们）" : "（非敌对·未察觉你们）" );
            scene_block += "  - " + tier_label( g.tier ) + g.dir + "：" + join_names( parts ) +
                   status_text + "\n";
        }
    }
    // 附近的人：上面「你亲眼看得到」把 NPC 当普通生物只列了名字，这里补一份结构化档案
    scene_block += build_nearby_npcs( who, player );

    // NPC 脚下地面物品：尸体交给下面的「附近可见的尸体」段，这里只列非尸体物品，
    // 避免同一批尸体在两段里各列一次。清符号、砍内容物详情、同种聚合，
    // 与尸体段的口径一致（日志里曾出现含「> 2 服装 / 3 物品」的 300 字长行）。
    std::map<std::string, int> ground_counts;
    for( const item &it : get_map().i_at( who.pos_bub() ) ) {
        if( it.is_corpse() ) {
            continue;
        }
        std::string n = strip_item_symbols( remove_color_tags( it.tname( 1, false ) ) );
        const size_t sep = n.find( " > " );
        if( sep != std::string::npos ) {
            n = n.substr( 0, sep );
        }
        ++ground_counts[n];
    }
    if( !ground_counts.empty() ) {
        std::vector<std::string> parts;
        for( const auto &kv : ground_counts ) {
            parts.push_back( kv.second > 1 ?
                             string_format( "%s×%d", kv.first, kv.second ) : kv.first );
        }
        scene_block += "  - 地上有：" + join_names( parts ) + "\n";
    }

    // 玩家周围可见的尸体（玩家视角，用于回答"附近有什么尸体"这类现场问题）
    {
        std::map<std::string, int> corpse_counts;   // 纯尸体名 -> 数量
        int corpse_total = 0;
        const tripoint_bub_ms wpos = who.pos_bub();
        const int radius = 15;
        for( int dx = -radius; dx <= radius; dx++ ) {
            for( int dy = -radius; dy <= radius; dy++ ) {
                const tripoint_bub_ms p( wpos.x() + dx, wpos.y() + dy, wpos.z() );
                if( !get_map().inbounds( p ) || !who.sees( get_map(), p ) ) {
                    continue;
                }
                for( const item &it : get_map().i_at( p ) ) {
                    if( !it.is_corpse() ) {
                        continue;
                    }
                    // 与地面段同口径：清耐久/劣化符号 + 砍内容物详情，只留尸体本体名
                    std::string n = strip_item_symbols( remove_color_tags( it.tname( 1, false ) ) );
                    // 砍掉内容物详情（" > 3 服装"等），只保留尸体本体名，同种合并计数
                    const size_t sep = n.find( " > " );
                    if( sep != std::string::npos ) {
                        n = n.substr( 0, sep );
                    }
                    ++corpse_counts[n];
                    ++corpse_total;
                }
            }
        }
        if( !corpse_counts.empty() ) {
            // 平时只给概数行：实测单轮最多平铺 25 种尸体，是动态区的 token 大头。
            // 只有玩家问起地面/尸体/搜刮时才展开明细，展开判定用本轮输入。
            static const std::vector<std::string> ask_keys = {
                "尸体", "地上", "地面", "附近", "周围", "周边", "什么东西",
                "搜", "翻", "战利品", "掉落", "死"
            };
            bool expand = false;
            for( const std::string &k : ask_keys ) {
                if( player_input.find( k ) != std::string::npos ) {
                    expand = true;
                    break;
                }
            }
            if( expand ) {
                std::vector<std::string> items;
                for( const auto &kv : corpse_counts ) {
                    items.push_back( string_format( "%s×%d", kv.first, kv.second ) );
                }
                scene_block += "  - 附近可见的尸体：" + join_names( items ) + "\n";
            } else {
                scene_block += string_format( "  - 附近可见的尸体：共 %d 具、%d 种\n",
                                              corpse_total, corpse_counts.size() );
            }
        }
    }

    // 玩家消息日志（按 ~ 可见的历史），反映"刚才发生了什么"，供 NPC 当旁观情报
    {
        const std::vector<Messages::recent_message> recent =
            Messages::recent_messages_ex( static_cast<size_t>( ai_cfg::get_int( ai_cfg::OPT_RECENT_MESSAGES ) ) );
        const std::vector<ai_cleaned_message> cleaned =
            ai_clean_recent_messages( recent, player.get_name(), who.get_name() );
        std::vector<std::string> rumor_lines;
        for( const ai_cleaned_message &m : cleaned ) {
            // 过程总结已覆盖到 journal_covered_turn：更早的即时消息不再重复注入。
            // 传 0（未配置过程总结 / _journal.txt 为空）时此分支不生效，行为与原样一致。
            if( journal_covered_turn > 0 && m.turn <= journal_covered_turn ) {
                continue;
            }
            const std::string line = "- [" + m.time_label + "] " + m.text;
            rumor_lines.push_back( line );
            if( m.npc_worn_event ) {
                // B9：调整装备菜单是玩家操作的，但游戏原文案是「<NPC名> 穿上了/脱下了 …。」，
                // 直接注入会让 NPC 以为是自己换了衣服。尾注按实际文案补玩家归属：
                // 「<玩家名> 帮你穿上了/脱下了 …。」（不改官方 character_attire.cpp 的文案）
                std::string assist = m.text;
                const std::string npc_prefix = who.get_name() + " ";
                bool attributed = false;
                for( const std::string &verb : { "穿上了", "脱下了" } ) {
                    const std::string from = npc_prefix + verb + " ";
                    if( assist.compare( 0, from.size(), from ) == 0 ) {
                        assist = player.get_name() + " 帮你" + verb + " " + assist.substr( from.size() );
                        attributed = true;
                        break;
                    }
                }
                if( !attributed ) {
                    assist = player.get_name() + " 帮你：" + assist;
                }
                self_worn_events.push_back( "- [" + m.time_label + "] " + assist );
            }
        }
        if( !rumor_lines.empty() ) {
            scene_block += "# 近期见闻（周围发生的事，" + player.get_name() + "视角记录）\n";
            scene_block += "（以下是游戏消息日志，每条开头是游戏内时刻。记录中的「" +
                           player.get_name() + "」指本人及其行动，「" + who.get_name() +
                           "」指你自己；没点名的是环境或其他生物的变化。" +
                           player.get_name() + "提到「刚才/之前/刚刚」或你要接话时据此回应，"
                           "但只把主语是你的事当作亲身经历，不要把" + player.get_name() +
                           "做的事说成你做的。）\n";
            for( const std::string &line : rumor_lines ) {
                scene_block += line + "\n";
            }
        }
        // 「上次交谈时刻」的写回不在这里：本函数每轮请求都会调用，写在这里会让
        // 下一轮读到「上一句」而不是「上一场对话」。改由 do_free_chat 返回时统一写。
    }

    // 先给玩家画像：NPC 自述之前先知道对方是谁、状态如何，便于后续对照。
    out += "# 关于" + player.get_name() + "\n";
    out += "- 姓名：" + player.get_name() + "；性别：" + ( player.male ? "男" : "女" ) + "\n";
    out += stats_to_string( player );
    // 基线仍用纯物品名（worn_to_string）供换装对比；展示用可见度分层（玩家省略「内层遮挡」，防透视贴身衣物）
    const std::string cur_player_worn = worn_to_string( player );
    out += worn_visibility_to_string( player, false, player.get_name() );
    if( update_baseline ) {
        who.ai.ai_last_player_worn = cur_player_worn;
    }
    {
        const std::string player_dmg = worn_damage_to_string( player );
        if( !player_dmg.empty() ) {
            out += "- 其中状态异常的：" + player_dmg + "\n";
        }
    }

    out += "# 你自己\n";
    // 有玩家自定义人设时不显示原版职业名，避免与自定义身份设定冲突
    const bool has_real_job = !ai_npc_has_custom_persona( who ) &&
                              who.myclass.is_valid() &&
                              who.myclass.str() != "NC_NONE" &&
                              who.myclass.str() != "NC_NONE_HARDENED";
    out += "- 姓名：" + who.get_name() +
           ( has_real_job ? "；职业：" + who.myclass->get_name() : std::string() ) +
           "；性别：" + ( who.male ? "男" : "女" ) + "\n";
    if( faction *fac = who.get_faction() ) {
        out += "- 派系：" + _( fac->name ) + "\n";
    }
    out += stats_to_string( who );
    out += npc_state_to_string( who );
    // 基线仍用纯物品名（worn_to_string）供换装对比；展示用可见度三段式（针对 NPC 射命丸·文本人）
    const std::string cur_worn = worn_to_string( who );
    out += worn_visibility_to_string( who, true, who.get_name() );
    if( update_baseline ) {
        who.ai.ai_last_worn = cur_worn;
    }
    {
        const std::string npc_dmg = worn_damage_to_string( who );
        if( !npc_dmg.empty() ) {
            out += "- 其中状态异常的：" + npc_dmg + "\n";
        }
    }

    // 背包携带物品（inv 为人物携带物），全部列出
    std::vector<std::string> carried;
    for( const std::list<item> *stack : who.inv->const_slice() ) {
        for( const item &it : *stack ) {
            carried.push_back( remove_color_tags( it.tname( 1, false ) ) );
        }
    }
    if( !carried.empty() ) {
        out += "- 背包里：" + join_names( carried ) + "\n";
    }

    // 所在营地（可能不存在，必须判空）
    if( std::optional<basecamp *> bc = overmap_buffer.find_camp( omt.xy() ) ) {
        out += "- 所在营地：" + ( *bc )->camp_name() + "\n";
    }

    // 集中对比段：无论有无变化都并排显示现值与上次值
    const int cur_npc_pain = who.get_perceived_pain();
    const int cur_npc_hp = who.get_hp();
    const int cur_npc_hp_max = who.get_hp_max();
    int cur_npc_wounded = 0;
    for( const bodypart_id &bp : who.get_all_body_parts() ) {
        if( who.get_part_hp_cur( bp ) < who.get_part_hp_max( bp ) ) {
            ++cur_npc_wounded;
        }
    }
    const int cur_player_pain = player.get_perceived_pain();
    const int cur_player_hp = player.get_hp();
    const int cur_player_hp_max = player.get_hp_max();
    int cur_player_wounded = 0;
    for( const bodypart_id &bp : player.get_all_body_parts() ) {
        if( player.get_part_hp_cur( bp ) < player.get_part_hp_max( bp ) ) {
            ++cur_player_wounded;
        }
    }
    // 「上次」值的时刻后缀：同一天只写 HH:MM，跨天带日号避免歧义；无记录（prev_scene_turn<0）时为空
    auto prev_time = [prev_scene_turn]() -> std::string {
        if( prev_scene_turn < 0 ) {
            return "";
        }
        return ai_scene_time_label( prev_scene_turn );
    };
    // 上次快照的完整时刻（总是带日号），供「时间」行使用；
    // 相对间隔 prev_gap 已在函数开头定义，与「# 当前场景」共用，保证全段「上次」同源。
    auto prev_stamp = [prev_scene_turn]() -> std::string {
        const time_point tp = time_point::from_turn( prev_scene_turn );
        return ai_calendar_date( tp ) + string_format( " %02d:%02d",
                              hour_of_day<int>( tp ), minute_of_hour<int>( tp ) );
    };
    auto prev_or_missing = [&prev_time]( const std::string &v ) -> std::string {
        if( v.empty() ) {
            return "无记录";
        }
        const std::string t = prev_time();
        return t.empty() ? v : v + " " + t;
    };
    // 疼痛语义档位：上次血量上限不可知，裸数字（「疼痛 20」）模型判不出轻重，补语义锚点。
    // 阈值与文案逐条照抄 display::pain_text_color( const Creature & )，
    // 译文走 _() 跟随游戏语言包，保证与界面显示完全一致，不另立标准。
    auto pain_word = []( int p ) -> std::string {
        const float scale = p / 10.f;
        if( scale > 7 ) {
            return _( "Severe pain" );
        }
        if( scale > 6 ) {
            return _( "Intense pain" );
        }
        if( scale > 5 ) {
            return _( "Unmanageable pain" );
        }
        if( scale > 4 ) {
            return _( "Distressing pain" );
        }
        if( scale > 3 ) {
            return _( "Distracting pain" );
        }
        if( scale > 2 ) {
            return _( "Moderate pain" );
        }
        if( scale > 1 ) {
            return _( "Mild pain" );
        }
        if( scale > 0 ) {
            return _( "Minimal pain" );
        }
        return _( "No pain" );
    };
    // hp_max < 0 表示「上次的血量上限不可知」：ai_last_* 里没存这个值，
    // 用当前上限会造出不存在的组合（上限从 100 降到 80 时，上次会显示成 42/80）
    auto state_line = [&pain_word]( int pain, int hp, int hp_max, int wounded ) -> std::string {
        if( pain < 0 || hp < 0 || wounded < 0 ) {
            return "无记录";
        }
        if( hp_max < 0 ) {
            return string_format( "疼痛 %d（%s） / 生命 %d / 受伤 %d 处",
                                  pain, pain_word( pain ).c_str(), hp, wounded );
        }
        return string_format( "疼痛 %d（%s） / 生命 %d/%d / 受伤 %d 处",
                              pain, pain_word( pain ).c_str(), hp, hp_max, wounded );
    };
    // 换装差异只算一次：对比段、体感重点、尾注三处共用同一个结果。
    // 原来对比段的 worn_line 内部又调一次 worn_diff_note，与下面的缓存重复。
    const std::string worn_diff_cached = worn_diff_note( prev_worn, cur_worn );
    auto worn_line = [&prev_time]( const std::string &prev, const std::string &diff ) -> std::string {
        if( prev.empty() ) {
            return "首次记录";
        }
        if( diff.empty() ) {
            const std::string t = prev_time();
            return t.empty() ? "与上次相同" : "与上次相同（上次：" + t + "）";
        }
        return diff;
    };

    auto prev_state = [&state_line, &prev_time]( int pain, int hp, int wounded ) -> std::string {
        if( pain < 0 || hp < 0 || wounded < 0 ) {
            return "无记录";
        }
        const std::string s = state_line( pain, hp, -1, wounded );
        const std::string t = prev_time();
        return t.empty() ? s : s + " " + t;
    };

    if( update_baseline ) {
        who.ai.ai_last_pain = cur_npc_pain;
        who.ai.ai_last_hp = cur_npc_hp;
        who.ai.ai_last_wounded_parts = cur_npc_wounded;
        who.ai.ai_last_player_pain = cur_player_pain;
        who.ai.ai_last_player_hp = cur_player_hp;
        who.ai.ai_last_player_wounded_parts = cur_player_wounded;
        who.ai.ai_last_scene_turn = to_turn<int>( calendar::turn );
    }

    // 现场与近期见闻先注入；紧接其后的「与上次交谈时相比」与「体感重点」便于模型对照
    out += scene_block;

    out += "# 与上次交谈时相比\n";
    out += "- 时间：" + ai_calendar_date( calendar::turn ) + string_format( " %02d:%02d",
                                    hour_of_day<int>( calendar::turn ),
                                    minute_of_hour<int>( calendar::turn ) ) +
           ( prev_scene_turn < 0 ? "（上次：无记录）"
             : "（上次：" + prev_stamp() + "；" + prev_gap() + "）" ) + "\n";
    // 未变化的项合并成一行「与上次相同：…（上次：HH:MM）」，有变化的项保留并排格式
    std::vector<std::string> unchanged;
    std::string changed_lines;
    auto same_or_line = [&]( const std::string &label, const std::string &cur,
                             const std::string &prev ) {
        if( !prev.empty() && prev == cur ) {
            unchanged.push_back( label );
            return;
        }
        changed_lines += "- " + label + "：" + cur + "（上次：" + prev_or_missing( prev ) + "）\n";
    };
    same_or_line( "天气", cur_weather, prev_weather );
    same_or_line( "气温", cur_temp, prev_temp );
    same_or_line( "所在区域", cur_region, prev_region );
    same_or_line( "最近的城镇", cur_town, prev_town );
    if( !prev_worn.empty() && worn_diff_cached.empty() ) {
        unchanged.push_back( "你的穿着" );
    } else {
        changed_lines += "- 你的穿着：" + worn_line( prev_worn, worn_diff_cached ) + "\n";
    }
    changed_lines += "- 你的状态：" + state_line( cur_npc_pain, cur_npc_hp, cur_npc_hp_max, cur_npc_wounded ) +
                     "（上次：" + prev_state( prev_npc_pain, prev_npc_hp, prev_npc_wounded ) + "）\n";
    const std::string player_worn_diff = worn_diff_note( prev_player_worn, cur_player_worn );
    if( !prev_player_worn.empty() && player_worn_diff.empty() ) {
        unchanged.push_back( player.get_name() + "穿着" );
    } else {
        changed_lines += "- " + player.get_name() + "穿着：" + worn_line( prev_player_worn, player_worn_diff ) + "\n";
    }
    changed_lines += "- " + player.get_name() + "状态：" + state_line( cur_player_pain, cur_player_hp, cur_player_hp_max, cur_player_wounded ) +
                     "（上次：" + prev_state( prev_player_pain, prev_player_hp, prev_player_wounded ) + "）\n";
    if( !unchanged.empty() ) {
        out += "- 与上次相同：" + join_names( unchanged );
        const std::string t = prev_time();
        if( !t.empty() ) {
            out += "（上次：" + t + "）";
        }
        out += "\n";
    }
    out += changed_lines;

    // 体感与环境重点：把最容易在长上下文里被漏看的异常状态单独提一行。
    // 轻量模型在 5000+ token 的上下文里容易「中间迷失」，漏掉 -6℃ 严寒、结膜炎这类
    // 真正影响当下对话的信号；这里只做追加，不改动上面任何既有输出。
    {
        std::vector<std::string> hi;
        // 与「气温」行 print_temperature(..., 0) 的四舍五入口径对齐，避免 -5.x 一个显示 -6 一个显示 -5
        const int temp_c = static_cast<int>( std::lround( units::to_celsius(
                               get_weather().get_temperature( who.pos_bub() ) ) ) );
        if( temp_c <= -5 ) {
            hi.push_back( string_format( "严寒（%d℃）", temp_c ) );
        } else if( temp_c >= 35 ) {
            hi.push_back( string_format( "酷热（%d℃）", temp_c ) );
        }
        std::set<std::string> seen_hi;
        for( const effect &e : who.get_effects() ) {
            // 与 stats_to_string 同理：旧存档里被移除的效果 eff_type 为 null，disp_name 会崩
            if( e.is_null() || is_dialogue_noise_effect( e ) ) {
                continue;
            }
            const std::string n = remove_color_tags( e.disp_name() );
            if( !n.empty() && seen_hi.insert( n ).second ) {
                hi.push_back( n );
            }
        }
        const std::string &worn_now = worn_diff_cached;
        if( !worn_now.empty() ) {
            hi.push_back( "刚换装（" + worn_now + "）" );
        }
        // 玩家自身的饥饿/口渴/疼痛不再进体感重点：玩家状态行已有，重复且易出「zhao满足」这类拼句
        // （2026-12-09 用户要求去掉玩家项）。体感重点只保留 NPC 自身与环境。
        if( !hi.empty() ) {
            out += "【此刻体感与环境重点】" + join_names( hi ) + "\n";
        }
    }

    // 尾注：自身变化。放在最后，提醒 AI 在话题相关时自然回应，无关不硬提
    {
        std::string self_changes;
        const std::string &worn_note = worn_diff_cached;
        if( !worn_note.empty() ) {
            self_changes += "- 你换装了：" + worn_note + "。\n";
        } else if( !self_worn_events.empty() ) {
            self_changes += "- 你最近的换装：\n";
            for( const std::string &e : self_worn_events ) {
                self_changes += "  " + e + "\n";
            }
        }
        std::vector<std::string> body_changes;
        if( prev_npc_pain >= 0 && cur_npc_pain != prev_npc_pain ) {
            const std::string cur_desc = remove_color_tags(
                                             display::pain_text_color( static_cast<const Creature &>( who ) ).first );
            body_changes.push_back( string_format( "疼痛从 %d 变成 %d（%s）", prev_npc_pain,
                                                   cur_npc_pain, cur_desc.c_str() ) );
        }
        if( prev_npc_hp >= 0 && cur_npc_hp != prev_npc_hp ) {
            body_changes.push_back( string_format( "生命 %d→%d", prev_npc_hp, cur_npc_hp ) );
        }
        if( prev_npc_wounded >= 0 && cur_npc_wounded != prev_npc_wounded ) {
            body_changes.push_back( string_format( "受伤部位从 %d 处变成 %d 处",
                                                   prev_npc_wounded, cur_npc_wounded ) );
        }
        if( !body_changes.empty() ) {
            self_changes += "- 你身上的状态：" + join_names( body_changes ) + "。\n";
        }
        out += "# 你身上的变化\n";
        if( self_changes.empty() ) {
            out += "- 较上次对话没有新增变化（现有伤病与状态仍以「# 你自己」为准）。\n";
        } else {
            out += self_changes;
        }
    }

    return out;
}

// 食物状态标签释义：tname 会给食物附加（陈旧）（热腾腾）这类后缀（见 item_tname.cpp 的
// food_status / temperature 段），但 AI 只看到后缀、不知道含义。由 npctalk 在动态段
// 拼接完成后统一调用一次（各列表分别调用会重复），只列出现过的标签；中文界面匹配。
std::string food_status_tag_notes( const std::string &items_text )
{
    struct tag_note {
        const char *tag;
        const char *note;
    };
    static const tag_note notes[] = {
        { "（新鲜）", "新鲜：没到保质期，口感和营养最好。" },
        { "（陈旧）", "陈旧：已过约九成保质期，仍能安全吃，但很快会腐烂，维生素也减少了。" },
        { "（腐坏）", "腐坏：已经彻底变质，吃了会生病甚至食物中毒。" },
        { "（糊状）", "糊状：受冻或受潮后质地变烂，还能吃。" },
        { "（热腾腾）", "热腾腾：刚加热过，趁热吃口感最好。" },
        { "（冰凉）", "冰凉：已经放凉了。" },
        { "（冷冻）", "冷冻：冻得梆硬，一般要解冻或加热再吃。" },
        { "（融化）", "融化：已经解冻化开。" },
    };
    // 尸体名也会带「（新鲜）」「（冷冻）」等标签（tname 对尸体同样走 FOOD_STATUS / 温度段），
    // 但尸体不是食物，不能触发「口感和营养最好」这类说明。按行扫描并跳过尸体行。
    std::string filtered;
    size_t pos = 0;
    while( pos <= items_text.size() ) {
        const size_t nl = items_text.find( '\n', pos );
        const std::string line = items_text.substr(
                                     pos, nl == std::string::npos ? std::string::npos : nl - pos );
        if( line.find( "的尸体" ) == std::string::npos &&
            line.find( "附近可见的尸体" ) == std::string::npos ) {
            filtered += line;
            filtered += '\n';
        }
        if( nl == std::string::npos ) {
            break;
        }
        pos = nl + 1;
    }
    std::string out;
    for( const tag_note &n : notes ) {
        if( filtered.find( n.tag ) != std::string::npos ) {
            out += std::string( "- " ) + n.note + "\n";
        }
    }
    if( out.empty() ) {
        return "";
    }
    return "\n# 物品状态标签说明\n" + out;
}

// 玩家问起吃喝时，把「最近吃了什么」从消息日志还原，并回查物品表补上描述与口感。
// 食物吃下即销毁，没有物品对象，唯一痕迹是消息窗口里「吃下/喝下/喝了一口」的行；
// 与衣物明细一致：被问起才展开，NPC 侧逐项附描述，玩家侧只给名字。
std::string lookup_eaten_details( const std::string &input, Character &c, const std::string &owner,
                                  bool with_desc, const std::set<const itype *> *already_listed )
{
    if( input.empty() ) {
        return "";
    }
    const bool c_is_player = &c == &get_player_character();

    struct eaten_entry {
        std::string name;
        std::string tags;
        const itype *type = nullptr;
        int turn = 0;   // 消息时刻，用于标注「什么时候吃的」
    };
    std::vector<eaten_entry> entries;
    std::map<std::string, std::size_t> seen;   // 去重键 -> 条目下标；同种再吃只把时刻更新为最新

    const std::vector<Messages::recent_message> recent =
        Messages::recent_messages_ex( static_cast<size_t>( ai_cfg::get_int( ai_cfg::OPT_RECENT_MESSAGES ) ) );
    for( const Messages::recent_message &m : recent ) {
        const std::string raw = remove_color_tags( m.text );
        // 消息是玩家视角：玩家本人是「你」，NPC 用自己的名字
        const bool is_player_line = raw.rfind( "你", 0 ) == 0;
        if( is_player_line != c_is_player ) {
            continue;
        }
        if( !is_player_line && raw.rfind( c.get_name(), 0 ) != 0 ) {
            continue;
        }
        // 动词：喝了一口 / 吃下 / 喝下，取最靠前的一处
        size_t verb_pos = std::string::npos;
        size_t verb_len = 0;
        for( const std::string &v : { "喝了一口", "吃下", "喝下" } ) {
            const size_t p = raw.find( v );
            if( p != std::string::npos && ( verb_pos == std::string::npos || p < verb_pos ) ) {
                verb_pos = p;
                verb_len = v.size();
            }
        }
        if( verb_pos == std::string::npos ) {
            continue;
        }
        std::string rest = raw.substr( verb_pos + verb_len );
        // 「吃下了」：跳过动词后的「了」
        const std::string le = "了";
        if( rest.rfind( le, 0 ) == 0 ) {
            rest = rest.substr( le.size() );
        }
        // 名字后可能跟句号/逗号；多字节分隔符必须整串 find，
        // 用 find_first_of 会按单字节匹配，切进汉字的续接字节里。
        size_t text_end = std::string::npos;
        for( const std::string &sep : { "。", "，" } ) {
            const size_t p = rest.find( sep );
            if( p != std::string::npos && ( text_end == std::string::npos || p < text_end ) ) {
                text_end = p;
            }
        }
        // 括号有两种：itype 名自带（如「MRE 主菜（辣肠披萨）」）与状态标签
        // （「（新鲜）（热腾腾）」）。从整串开始逐组剥末尾括号生成候选名，
        // 剥掉的组按原顺序拼成 tags。匹配时按候选顺序优先取最长名。
        std::vector<std::string> name_candidates;
        std::vector<std::string> tag_candidates;
        std::string cur = strip_item_symbols( trim(
                               rest.substr( 0, text_end == std::string::npos
                                            ? std::string::npos : text_end ) ) );
        std::string acc_tags;
        static const std::string close_paren = "）";
        while( !cur.empty() ) {
            name_candidates.push_back( cur );
            tag_candidates.push_back( acc_tags );
            const size_t p = cur.rfind( "（" );
            // 全角括号是多字节字符：cur.back() 只取 UTF-8 末字节，
            // 与 '）'（multi-character literal）永不相等，必须整串比后缀。
            if( p == std::string::npos ||
                cur.size() < close_paren.size() ||
                cur.compare( cur.size() - close_paren.size(), close_paren.size(),
                             close_paren ) != 0 ) {
                break;
            }
            acc_tags = cur.substr( p ) + acc_tags;
            cur = trim( cur.substr( 0, p ) );
        }
        if( name_candidates.empty() || name_candidates.front().size() < 2 ) {
            continue;
        }
        const itype *type = nullptr;
        std::string name = name_candidates.front();
        std::string tags = tag_candidates.front();
        if( item_controller != nullptr ) {
            for( const itype *t : item_controller->all() ) {
                if( t == nullptr || !t->comestible ) {
                    continue;
                }
                const std::string tn = remove_color_tags( t->nname( 1 ) );
                for( size_t k = 0; k < name_candidates.size(); ++k ) {
                    if( tn == name_candidates[k] ) {
                        type = t;
                        name = name_candidates[k];
                        tags = tag_candidates[k];
                        break;
                    }
                }
                if( type != nullptr ) {
                    break;
                }
            }
        }
        const std::string dedup_key = name + tags;
        const auto seen_it = seen.find( dedup_key );
        if( seen_it != seen.end() ) {
            entries[seen_it->second].turn = m.turn;   // 同种后来再吃，时刻取最新
            continue;
        }
        seen.emplace( dedup_key, entries.size() );
        entries.push_back( { name, tags, type, m.turn } );
        if( entries.size() >= 12 ) {
            break;
        }
    }
    if( entries.empty() ) {
        return "";
    }

    // 触发：泛指吃喝提问，或点名了某样最近吃过的东西
    bool hit = false;
    static const std::vector<std::string> keys = {
        "吃", "喝", "饭", "食", "味", "尝", "餐", "饿", "饱"
    };
    for( const std::string &k : keys ) {
        if( input.find( k ) != std::string::npos ) {
            hit = true;
            break;
        }
    }
    if( !hit ) {
        for( const eaten_entry &e : entries ) {
            if( input.find( e.name ) != std::string::npos ) {
                hit = true;
                break;
            }
        }
    }
    if( !hit ) {
        return "";
    }

    // 类别词只收窄结果、不单独触发本段：能走到这里说明吃喝触发已命中。
    const item_cat cat = classify_item_input( input );
    if( cat != item_cat::none ) {
        entries.erase( std::remove_if( entries.begin(), entries.end(),
                                       [&]( const eaten_entry &e ) {
                                           return !type_in_cat( cat, e.type ) &&
                                                  !name_in_cat( cat, e.name );
                                       } ),
                       entries.end() );
        if( entries.empty() ) {
            return "\n# " + owner + "最近吃喝（按类别筛选）\n- 最近没有吃过" +
                   item_cat_label( cat ) + "\n";
        }
    }
    const std::string cat_label = item_cat_label( cat );

    if( !with_desc ) {
        std::string names;
        for( const eaten_entry &e : entries ) {
            if( !names.empty() ) {
                names += "、";
            }
            names += e.name + e.tags + "（" + ai_scene_time_label( e.turn ) + "）";
        }
        return cat_label.empty()
               ? "\n# " + owner + "最近吃过的东西（被问起时展开，仅名称；已吃掉，不在身边，没有包装或容器）\n- " + names + "\n"
               : "\n# " + owner + "最近吃过的" + cat_label +
                 "（按类别筛选，仅名称；已吃掉，不在身边，没有包装或容器）\n- " + names + "\n";
    }

    std::string out = cat_label.empty()
                      ? "\n# " + owner + "最近吃过的食物（被问起时展开；已吃掉，不在身边，没有包装或容器；描述是这类食物的口感与样子）\n"
                      : "\n# " + owner + "最近吃过的" + cat_label +
                        "（按类别筛选；已吃掉，不在身边，没有包装或容器；描述是这类食物的口感与样子）\n";
    static const int max_desc_width = 480;
    for( const eaten_entry &e : entries ) {
        std::string line = "  - " + e.name + e.tags + "（" + ai_scene_time_label( e.turn ) + "）";
        if( e.type == nullptr ) {
            out += line + "\n";
            continue;
        }
        // 本轮「你了解的相关事物」已完整输出过该食物（描述+营养+价格），这里不再重复一遍
        if( already_listed != nullptr && already_listed->count( e.type ) > 0 ) {
            out += line + "：详情见上方「# 你了解的相关事物」\n";
            continue;
        }
        std::string desc = remove_color_tags( e.type->description.translated() );
        std::replace( desc.begin(), desc.end(), '\n', ' ' );
        desc = trim( desc );
        if( utf8_width( desc ) > max_desc_width ) {
            desc = utf8_truncate( desc, max_desc_width ) + "…";
        }
        // 与 B 层百科共用同一个标签函数：营养（含享受）+ 价值，措辞与量纲解释一致。
        const std::string extra = item_fact_note( e.type );
        if( !desc.empty() ) {
            line += "：" + desc;
        }
        if( !extra.empty() ) {
            line += extra;
        }
        out += line + "\n";
    }
    return out;
}

// 玩家问起随身物品时展开背包明细（只取背包本体，不含穿着与手持，
// 避免与穿着明细段重复）。与衣物同一思路：问起才展开，NPC 侧附描述。
std::string lookup_carry_details( const std::string &input, Character &c, const std::string &owner,
                                  bool with_desc )
{
    if( input.empty() ) {
        return "";
    }
    // 触发：泛指「你带了什么」，或点名了某件随身物品。
    // 「带了」是前缀，能覆盖「带了些什么/带了没/带了些啥」等变体——
    // 只写「带了什么」时实测「你带了些什么？」匹配不上，AI 拿穿着列表硬答。
    static const std::vector<std::string> keys = {
        "背包", "行囊", "行李", "包里", "兜里", "口袋", "携带", "随身",
        "带了", "带些", "带点", "带啥", "带的东西", "带的有",
        "身上有", "身上带", "有什么东西"
    };
    bool key_hit = false;
    for( const std::string &k : keys ) {
        if( input.find( k ) != std::string::npos ) {
            key_hit = true;
            break;
        }
    }

    // 类别词命中时只列该类；类别优先，不再因输入点名物品而展开全量。
    const item_cat cat = classify_item_input( input );
    const bool cat_hit = cat != item_cat::none;
    const std::string cat_label = item_cat_label( cat );

    // 收集随身物品。inventory::dump 只摊平背包堆叠、不递归容器内容物，
    // 且 NPC 的多数随身物其实塞在衣物口袋里（属于 worn，不在 inv），
    // 只查 inv->dump() 会把它们全漏掉。这里三处都收：
    // 背包堆叠（含其内部容器内容）+ 衣物口袋内容 + 手持容器内容；
    // 衣物/手持物品本体不列（另见穿着段），只取它们装的东西。
    std::vector<const item *> items;
    std::set<const item *> seen_ptr;
    auto add_with_contents = [&]( const item *top, bool include_self ) {
        for( const item *sub : top->all_items_ptr() ) {
            if( !include_self && sub == top ) {
                continue;
            }
            if( seen_ptr.insert( sub ).second ) {
                items.push_back( sub );
            }
        }
    };
    std::vector<item *> inv_items;
    c.inv->dump( inv_items );
    for( const item *it : inv_items ) {
        add_with_contents( it, true );
    }
    std::vector<item *> worn_items;
    c.worn.inv_dump( worn_items );
    for( const item *w : worn_items ) {
        add_with_contents( w, false );
    }
    const item_location weap = c.get_wielded_item();
    if( const item *wielded = weap.get_item() ) {
        add_with_contents( wielded, false );
    }

    // 类别筛选：先按类型筛掉不相关物品再聚合，计数自然只含目标类别。
    if( cat_hit ) {
        items.erase( std::remove_if( items.begin(), items.end(),
                                     [&]( const item *it ) { return !type_in_cat( cat, it->type ); } ),
                     items.end() );
    }

    // 同种物品聚合计数；名字砍掉容器内容物段（"> 3 物品"），与地面/尸体口径一致。
    // 武器另记同种里状态最差的一件：聚合会丢掉单件信息，展示时取最差偏保守。
    std::map<std::string, std::pair<int, const itype *>> counts;
    std::map<std::string, const item *> worst_weapon;
    for( const item *it : items ) {
        std::string n = strip_item_symbols( remove_color_tags( it->tname( 1, worn_name_bits() ) ) );
        const size_t sep = n.find( " > " );
        if( sep != std::string::npos ) {
            n = n.substr( 0, sep );
        }
        if( n.empty() ) {
            continue;
        }
        std::pair<int, const itype *> &entry = counts[n];
        ++entry.first;
        if( entry.second == nullptr ) {
            entry.second = it->type;
        }
        if( type_in_cat( item_cat::weapons, it->type ) ) {
            const item *&worst = worst_weapon[n];
            if( worst == nullptr ||
                it->damage() + it->degradation() > worst->damage() + worst->degradation() ) {
                worst = it;
            }
        }
    }

    bool hit = cat_hit || key_hit;
    if( !hit ) {
        for( const auto &kv : counts ) {
            if( kv.first.size() >= 2 && input.find( kv.first ) != std::string::npos ) {
                hit = true;
                break;
            }
        }
    }
    if( !hit ) {
        return "";
    }
    // 触发但背包为空：必须明确说「没带」，否则模型会拿穿着列表凑答案。
    // 类别筛选时更要说清「没带这类」——沉默会被模型当成否定。
    if( counts.empty() ) {
        if( cat_hit ) {
            return "\n# " + owner + "的随身物品（按类别筛选）\n"
                   "- 随身没有携带" + cat_label + "\n";
        }
        return "\n# " + owner + "的随身物品明细（被问起时展开；不含穿着的衣物与手持物品）\n"
               "- 除穿在身上的衣物与手持物品外，随身没有携带其他东西\n";
    }

    if( !with_desc ) {
        std::string names;
        for( const auto &kv : counts ) {
            if( !names.empty() ) {
                names += "、";
            }
            std::string item_label = kv.first;
            const auto wit = worst_weapon.find( kv.first );
            if( wit != worst_weapon.end() ) {
                const std::string cond = item_condition_text( *wit->second );
                if( !cond.empty() ) {
                    item_label += "（" + cond + "）";
                }
            }
            names += kv.second.first > 1 ?
                     string_format( "%s×%d", item_label, kv.second.first ) : item_label;
        }
        return cat_hit
               ? "\n# " + owner + "的随身" + cat_label + "（按类别筛选，仅名称）\n- 全部" +
                 cat_label + "：" + names + "\n"
               : "\n# " + owner + "的随身物品（被问起时展开，仅名称）\n- 全部随身物品：" + names + "\n";
    }

    int total = 0;
    for( const auto &kv : counts ) {
        total += kv.second.first;
    }
    std::string out = cat_hit
                      ? "\n# " + owner + "的随身" + cat_label +
                      "明细（按类别筛选；不含穿着的衣物与手持物品）\n"
                      : "\n# " + owner + "的随身物品明细（被问起时展开；不含穿着的衣物与手持物品）\n";
    out += string_format( "- 共 %d 种（%d 件）：\n", static_cast<int>( counts.size() ), total );
    static const int max_desc_width = 480;
    int lines = 0;
    for( const auto &kv : counts ) {
        if( ++lines > 30 ) {
            out += "  - ……（其余省略）\n";
            break;
        }
        std::string item_label = kv.first;
        const auto wit = worst_weapon.find( kv.first );
        if( wit != worst_weapon.end() ) {
            const std::string cond = item_condition_text( *wit->second );
            if( !cond.empty() ) {
                item_label += "（" + cond + "）";
            }
        }
        std::string line = "  - " + item_label;
        if( kv.second.first > 1 ) {
            line += string_format( "×%d", kv.second.first );
        }
        const itype *type = kv.second.second;
        std::string desc;
        if( type != nullptr ) {
            desc = remove_color_tags( type->description.translated() );
            std::replace( desc.begin(), desc.end(), '\n', ' ' );
            desc = trim( desc );
            if( utf8_width( desc ) > max_desc_width ) {
                desc = utf8_truncate( desc, max_desc_width ) + "…";
            }
        }
        if( !desc.empty() ) {
            line += "：" + desc;
        }
        out += line + "\n";
    }
    return out;
}

// 玩家问起状态效果（泛指「你怎么了」或点名某效果）时，注入官方说明。
// 常驻只有效果名（结膜炎/已消毒），说明按需展开，同衣物明细的思路。
std::string lookup_effect_details( const std::string &input, Character &c, const std::string &owner,
                                   bool with_desc )
{
    if( input.empty() ) {
        return "";
    }
    struct eff_entry {
        std::string name;
        std::string desc;
    };
    std::vector<eff_entry> entries;
    std::set<std::string> seen;
    for( const effect &e : c.get_effects() ) {
        // 旧存档里被移除的效果 eff_type 为 null，disp_name/disp_desc 会崩
        if( e.is_null() || is_dialogue_noise_effect( e ) ) {
            continue;
        }
        const std::string n = remove_color_tags( e.disp_name() );
        if( n.empty() || !seen.insert( n ).second ) {
            continue;
        }
        std::string desc;
        if( with_desc ) {
            desc = remove_color_tags( e.disp_desc() );
            std::replace( desc.begin(), desc.end(), '\n', ' ' );
            desc = trim( desc );
            if( utf8_width( desc ) > 480 ) {
                desc = utf8_truncate( desc, 480 ) + "…";
            }
        }
        entries.push_back( { n, desc } );
    }
    if( entries.empty() ) {
        return "";
    }

    bool hit = false;
    static const std::vector<std::string> keys = {
        "状态", "效果", "怎么了", "不舒服", "难受", "毛病", "症状", "药效"
    };
    for( const std::string &k : keys ) {
        if( input.find( k ) != std::string::npos ) {
            hit = true;
            break;
        }
    }
    if( !hit ) {
        for( const eff_entry &e : entries ) {
            if( e.name.size() >= 2 && input.find( e.name ) != std::string::npos ) {
                hit = true;
                break;
            }
        }
    }
    if( !hit ) {
        return "";
    }

    std::string out = "\n# " + owner + "的状态效果说明（被问起时展开）\n";
    if( !with_desc ) {
        std::string names;
        for( const eff_entry &e : entries ) {
            if( !names.empty() ) {
                names += "、";
            }
            names += e.name;
        }
        out += "- 全部状态效果：" + names + "\n";
        return out;
    }
    for( const eff_entry &e : entries ) {
        out += "  - " + e.name + ( e.desc.empty() ? "" : "：" + e.desc ) + "\n";
    }
    return out;
}

// 玩家指着现场生物提问（「那是什么/好对付吗/前面安全吗」）时，注入可见生物的类型描述。
// 与 lookup_game_facts 分工：点名生物走原名匹配，指代提问走这里的现场列表。
// 必须「指代词 + 询问词」同时出现才触发，避免闲聊每轮都注入。
std::string lookup_creature_details( const std::string &input, npc &who,
                                     const std::string &owner )
{
    if( input.empty() ) {
        return "";
    }
    static const std::vector<std::string> refer_keys = {
        "那", "这", "它", "前面", "前边", "那边", "附近", "周围", "远处", "旁边", "眼前", "对面"
    };
    static const std::vector<std::string> ask_keys = {
        "是什么", "什么东西", "什么玩意", "好对付", "难打", "打得过", "危险",
        "怕不怕", "会攻击", "安全"
    };
    bool refer = false;
    bool ask = false;
    for( const std::string &k : refer_keys ) {
        if( input.find( k ) != std::string::npos ) {
            refer = true;
            break;
        }
    }
    for( const std::string &k : ask_keys ) {
        if( input.find( k ) != std::string::npos ) {
            ask = true;
            break;
        }
    }
    if( !refer || !ask ) {
        return "";
    }

    const map &here = get_map();
    Character &player = get_player_character();
    const tripoint who_raw = who.pos_bub().raw();

    struct seen_entry {
        std::string name;
        std::string key;
        int min_dist = 0;
        int max_dist = 0;
        std::string dir;
        bool aware = false;
        bool hostile = true;
        std::string desc;
        int count = 0;
    };
    // 同物种 + 同方向 + 同察觉 + 同敌我的生物合并成一行（×N、距离给区间），
    // 避免同一段百科重复打印，把 5 行限额留给更多不同物种
    std::vector<seen_entry> seen_list;
    for( Creature *cr : who.get_visible_creatures( 50 ) ) {
        if( cr == static_cast<Creature *>( &player ) ) {
            continue;
        }
        const tripoint c_raw = cr->pos_bub().raw();
        const int dist = rl_dist( who_raw, c_raw );
        const std::string dir = direction_name( direction_from( who_raw, c_raw ) );
        const bool aware = cr->sees( here, who ) || cr->sees( here, player );
        const bool hostile = cr->attitude_to( player ) == Creature::Attitude::HOSTILE;
        const std::string name = remove_color_tags( cr->disp_name() );
        const std::string species = cr->is_monster() ? cr->as_monster()->type->id.str() : name;
        const std::string key = species + "|" + dir + "|" +
                                ( aware ? "1" : "0" ) + "|" + ( hostile ? "1" : "0" );
        auto hit = std::find_if( seen_list.begin(), seen_list.end(),
                                 [&key]( const seen_entry & s ) {
                                     return s.key == key;
                                 } );
        if( hit != seen_list.end() ) {
            ++hit->count;
            hit->min_dist = std::min( hit->min_dist, dist );
            hit->max_dist = std::max( hit->max_dist, dist );
            continue;
        }
        seen_entry e;
        e.name = name;
        e.key = key;
        e.min_dist = dist;
        e.max_dist = dist;
        e.dir = dir;
        e.aware = aware;
        e.hostile = hostile;
        e.count = 1;
        if( cr->is_monster() ) {
            std::string desc = remove_color_tags( cr->as_monster()->type->get_description() );
            std::replace( desc.begin(), desc.end(), '\n', ' ' );
            desc = trim( desc );
            if( utf8_width( desc ) > 480 ) {
                desc = utf8_truncate( desc, 480 ) + "…";
            }
            e.desc = desc;
        }
        seen_list.push_back( e );
    }
    if( seen_list.empty() ) {
        return "\n# 眼前生物的情况\n- 附近没有可见生物\n";
    }
    std::sort( seen_list.begin(), seen_list.end(), []( const seen_entry & a, const seen_entry & b ) {
        return a.min_dist < b.min_dist;
    } );
    std::string out = "\n# 眼前生物的情况（描述是这类生物的样子与习性）\n";
    int lines = 0;
    for( const seen_entry &e : seen_list ) {
        if( ++lines > 5 ) {
            out += "  - ……（更远的略）\n";
            break;
        }
        const std::string dist_text = e.min_dist == e.max_dist
                                      ? string_format( "约 %d 格外", e.min_dist )
                                      : string_format( "约 %d~%d 格外", e.min_dist, e.max_dist );
        // 非敌对生物单列，但保留察觉状态（「非敌对·已察觉/未察觉你们」），不丢危险感知
        const std::string status_text = e.hostile
                                        ? ( e.aware ? "已察觉你们" : "未察觉你们" )
                                        : ( e.aware ? "非敌对·已察觉你们" : "非敌对·未察觉你们" );
        out += "  - " + e.name + ( e.count > 1 ? string_format( " ×%d", e.count ) : std::string() ) +
               "（" + e.dir + "，" + dist_text + "，" + status_text + "）：" +
               ( e.desc.empty() ? "（无详细描述）" : e.desc ) + "\n";
    }
    return out;
}

// —— 名称宽松匹配（2026-12-11） ——
// 枪械名普遍带空格、连字符、& 和类型后缀（「FN 5.7mm 手枪」「H&K416 A5 步枪」），
// 玩家输入时几乎都会省略（「讲解FN57」「讲解H&K416 A5」），纯精确子串匹配会把
// 整个枪械类漏掉，AI 只能拿训练数据瞎讲。这里加两层兜底：
//   1) 归一化（小写、去空格与标点）后整名包含；
//   2) 退到「名称前缀命中」—— 名称开头连续若干字符出现在输入里。
// 阈值取 4 个字符；3 个字符仅在前缀含数字时放行（「9mm」「5.7」这类口径名）。
static size_t utf8_seq_len( const std::string &s, size_t i )
{
    const unsigned char c = static_cast<unsigned char>( s[i] );
    if( ( c & 0xE0 ) == 0xC0 ) {
        return 2;
    }
    if( ( c & 0xF0 ) == 0xE0 ) {
        return 3;
    }
    if( ( c & 0xF8 ) == 0xF0 ) {
        return 4;
    }
    return 1;
}

static std::string norm_name_for_match( const std::string &s )
{
    std::string out;
    out.reserve( s.size() );
    for( size_t i = 0; i < s.size(); ) {
        const unsigned char c = static_cast<unsigned char>( s[i] );
        if( c < 0x80 ) {
            if( c >= 'A' && c <= 'Z' ) {
                out += static_cast<char>( c - 'A' + 'a' );
            } else if( ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' ) ) {
                out += static_cast<char>( c );
            }
            i++;
        } else {
            size_t len = utf8_seq_len( s, i );
            if( i + len > s.size() ) {
                len = 1;
            }
            out.append( s, i, len );
            i += len;
        }
    }
    return out;
}

// 归一化后的字符数（UTF-8 字符计，不是字节）
static size_t norm_char_count( const std::string &s )
{
    size_t n = 0;
    for( size_t i = 0; i < s.size(); ) {
        size_t len = utf8_seq_len( s, i );
        if( i + len > s.size() ) {
            len = 1;
        }
        i += len;
        n++;
    }
    return n;
}

// 名称匹配用的虚词表：这些词在对话里高频出现，也可能恰好是某个物品名，
// 命中后会注入「我们：…」这类噪声，直接排除
static bool is_stopword_name( const std::string &name )
{
    static const std::set<std::string> stop = {
        "我们", "你们", "他们", "她们", "它们", "什么", "怎么", "为什么",
        "这个", "那个", "这里", "那里", "哪里", "现在", "刚才", "一下",
        "可以", "没有", "还是", "就是", "自己", "东西", "大家"
    };
    return stop.count( name ) != 0;
}

// 前缀里含非 ASCII 字节（中文）时，3 个字符已足够辨识（「抗生素」→「抗生素药片」）
static bool prefix_has_wide_char( const std::string &s, size_t bytes )
{
    const size_t end = std::min( bytes, s.size() );
    for( size_t i = 0; i < end; i++ ) {
        if( static_cast<unsigned char>( s[i] ) >= 0x80 ) {
            return true;
        }
    }
    return false;
}

// 返回名称开头连续命中输入的字符数；不足阈值返回 0
static size_t fuzzy_prefix_hit( const std::string &norm_input, const std::string &norm_name )
{
    size_t best_chars = 0;
    size_t best_bytes = 0;
    size_t chars = 0;
    for( size_t i = 0; i < norm_name.size(); ) {
        size_t len = utf8_seq_len( norm_name, i );
        if( i + len > norm_name.size() ) {
            len = 1;
        }
        i += len;
        chars++;
        if( norm_input.find( norm_name.substr( 0, i ) ) == std::string::npos ) {
            break;
        }
        best_chars = chars;
        best_bytes = i;
    }
    // 命中点后面紧跟数字，说明玩家输入的数字串与名称不是同一型号
    // （「HK416」对「HK417 步枪」只到 hk41，后面是 7），拒绝，避免同族武器互串
    if( best_bytes < norm_name.size() && norm_name[best_bytes] >= '0' && norm_name[best_bytes] <= '9' ) {
        return 0;
    }
    if( best_chars >= 4 ) {
        return best_chars;
    }
    if( best_chars >= 3 ) {
        // 中文 3 字辨识度足够（「抗生素」→「抗生素药片」），直接放行；
        // 纯 ASCII 仍要求含数字（「9mm」），否则「gun」会命中「gun mod」一堆同族条目
        if( prefix_has_wide_char( norm_name, best_bytes ) ) {
            return best_chars;
        }
        for( size_t k = 0; k < best_bytes; k++ ) {
            if( norm_name[k] >= '0' && norm_name[k] <= '9' ) {
                return best_chars;
            }
        }
    }
    return 0;
}

// UTF-8 解码为码点序列（仅用于名称片段匹配，避免按字节切坏多字节字符）
static std::vector<unsigned int> ai_utf8_codepoints( const std::string &s )
{
    std::vector<unsigned int> out;
    out.reserve( s.size() );
    for( size_t i = 0; i < s.size(); ) {
        const unsigned char c = static_cast<unsigned char>( s[i] );
        size_t len = utf8_seq_len( s, i );
        if( len == 0 || i + len > s.size() ) {
            len = 1;
        }
        unsigned int cp = 0;
        if( len == 1 ) {
            cp = c;
        } else if( len == 2 ) {
            cp = ( ( c & 0x1Fu ) << 6 ) |
                 ( static_cast<unsigned char>( s[i + 1] ) & 0x3Fu );
        } else if( len == 3 ) {
            cp = ( ( c & 0x0Fu ) << 12 ) |
                 ( ( static_cast<unsigned char>( s[i + 1] ) & 0x3Fu ) << 6 ) |
                 ( static_cast<unsigned char>( s[i + 2] ) & 0x3Fu );
        } else {
            cp = ( ( c & 0x07u ) << 18 ) |
                 ( ( static_cast<unsigned char>( s[i + 1] ) & 0x3Fu ) << 12 ) |
                 ( ( static_cast<unsigned char>( s[i + 2] ) & 0x3Fu ) << 6 ) |
                 ( static_cast<unsigned char>( s[i + 3] ) & 0x3Fu );
        }
        out.push_back( cp );
        i += len;
    }
    return out;
}

static bool ai_cp_is_ascii_digit( unsigned int cp )
{
    return cp >= '0' && cp <= '9';
}

// 名称中与输入共享的最长连续片段（字符数）。用于「Hub 01 模块化防护系统」这类
// 品牌前缀 + 核心名的匹配：玩家只说「模块化防护系统」也能命中本体。
// 阈值沿用前缀规则：4 字以上，或 3 字且含中文；命中点后紧跟数字视为型号不符（HK416/HK417）。
static size_t ai_longest_fragment_hit( const std::vector<unsigned int> &name_cps,
                                       const std::vector<unsigned int> &input_cps )
{
    if( name_cps.size() < 3 || input_cps.size() < 3 ) {
        return 0;
    }
    std::vector<size_t> prev( input_cps.size() + 1, 0 );
    std::vector<size_t> cur( input_cps.size() + 1, 0 );
    size_t best = 0;
    for( size_t i = 0; i < name_cps.size(); ++i ) {
        std::fill( cur.begin(), cur.end(), 0 );
        for( size_t j = 0; j < input_cps.size(); ++j ) {
            if( name_cps[i] != input_cps[j] ) {
                continue;
            }
            const size_t len = prev[j] + 1;
            cur[j + 1] = len;
            if( len <= best ) {
                continue;
            }
            // 命中点后面紧跟数字，说明型号不同（「hk41」对「hk417」）
            if( i + 1 < name_cps.size() && ai_cp_is_ascii_digit( name_cps[i + 1] ) ) {
                continue;
            }
            bool has_non_ascii = false;
            bool all_digits = true;
            for( size_t k = i + 1 - len; k <= i; ++k ) {
                if( name_cps[k] > 0x7Fu ) {
                    has_non_ascii = true;
                }
                if( !ai_cp_is_ascii_digit( name_cps[k] ) ) {
                    all_digits = false;
                }
            }
            if( all_digits ) {
                continue;
            }
            if( len >= 4 || ( len >= 3 && has_non_ascii ) ) {
                best = len;
            }
        }
        prev.swap( cur );
    }
    return best;
}

// 归一化后的输入与码点只算一次，供大量候选名称复用
struct ai_match_input {
    std::string raw;
    std::string norm;
    std::vector<unsigned int> cps;
};

static ai_match_input ai_make_match_input( const std::string &input )
{
    ai_match_input mi;
    mi.raw = input;
    mi.norm = norm_name_for_match( input );
    mi.cps = ai_utf8_codepoints( mi.norm );
    return mi;
}

// 名称与输入的匹配结果：score 2 = 完整/整名包含，1 = 部分命中，0 = 不命中；
// len = 命中的字符数（排序用：完整 > 更长核心片段 > 短前缀）。
struct ai_name_match {
    int score = 0;
    size_t len = 0;
};

static ai_name_match ai_match_name( const ai_match_input &in, const std::string &name )
{
    // 过滤极短名（单字/缩写）避免误匹配
    if( name.size() < 4 ) {
        return {};
    }
    const std::string norm_name = norm_name_for_match( name );
    if( norm_name.empty() ) {
        return {};
    }
    const size_t name_chars = norm_char_count( norm_name );
    if( in.raw.find( name ) != std::string::npos ) {
        return { 2, name_chars };
    }
    if( in.norm.find( norm_name ) != std::string::npos ) {
        // 归一化后只剩一两个字符的名称（「 - %s」→「s」）会命中任何输入，只放行 2 字以上
        if( name_chars < 2 ) {
            return {};
        }
        return { 2, name_chars };
    }
    const size_t prefix = fuzzy_prefix_hit( in.norm, norm_name );
    const std::vector<unsigned int> name_cps = ai_utf8_codepoints( norm_name );
    const size_t frag = ai_longest_fragment_hit( name_cps, in.cps );
    const size_t best = std::max( prefix, frag );
    return best > 0 ? ai_name_match{ 1, best } : ai_name_match{};
}

// 注入前的描述清洗：换行会打断「- 名字：…」的列表结构，过长描述会吃掉上下文预算
static std::string clean_fact_desc( const std::string &desc, size_t max_chars = 240 )
{
    std::string out;
    out.reserve( desc.size() );
    bool last_space = false;
    for( const char c : desc ) {
        if( c == '\n' || c == '\r' || c == '\t' ) {
            if( !out.empty() && !last_space ) {
                out += ' ';
                last_space = true;
            }
            continue;
        }
        if( c == ' ' ) {
            if( last_space ) {
                continue;
            }
            last_space = true;
        } else {
            last_space = false;
        }
        out += c;
    }
    while( !out.empty() && out.back() == ' ' ) {
        out.pop_back();
    }
    // 按 UTF-8 字符截断，不切碎多字节字符
    size_t chars = 0;
    for( size_t i = 0; i < out.size(); ) {
        size_t len = utf8_seq_len( out, i );
        if( i + len > out.size() ) {
            len = 1;
        }
        chars++;
        if( chars > max_chars ) {
            out = out.substr( 0, i ) + "…";
            break;
        }
        i += len;
    }
    return out;
}

// 怪物百科条目：把官方怪物信息卡（mtype::faction_display / monster::extended_description）
// 展示的字段浓缩成一句话标签，再接原始描述。只取看得见或能直接感知的信息 ——
// 物种、体型、显著外观、感官、移动方式、官方六档威胁；
// 不写 hp/speed/攻击数值/掉落/进化链（数值与剧透，按用户口径排除）。
static std::string monster_fact_text( const mtype &mt )
{
    std::vector<std::string> bits;

    // 物种：逐个取 species 的译文（不走 species_descriptions()，要按 id 过滤）。
    // ZOMBIE 标签覆盖 320 条、其中 133 条名字无「丧尸」也无 HUMAN（真菌狗、真菌鹿角兽、
    // 改造吞噬者、瘟疫若虫等）——对玩家来说这些是「被真菌感染的动物」不是丧尸，
    // 标 ZOMBIE 会误导。只在名字含「丧尸/僵尸」或本身是 HUMAN 时才保留该标签。
    std::vector<std::string> species;
    const std::string mt_name = mt.nname();
    const bool keep_zombie = mt_name.find( "丧尸" ) != std::string::npos ||
                             mt_name.find( "僵尸" ) != std::string::npos ||
                             mt.in_species( species_id( "HUMAN" ) );
    // 歧义标签覆写（用户拍板 2026-12-12，只影响 AI 百科，不改 po / 游戏界面）：
    // ABERRATION 官方译「异形」在 CDDA 社区 0 用例，中文默认联想电影《异形》；
    //   数据里 20 条全是躯体器官融合的畸变聚合体，且 po 中「异形」实为 alien 的泛用译法
    //   （alien flesh→异形肉块、biollante→异形花），语义错位 → 改「畸变体」。
    // HALLUCINATION 官方译「你的想象」是第二人称叙述，不像分类标签；
    //   3 条实体均 DISAPPEAR + NO_CORPSE，机制上是精神幻觉产物 → 改「幻觉」。
    // 上游核对：官方仓库最后一个 zh_CN.po（41fb8518, 2025-11）这 8 条译名与 0.I 逐字一致，
    //   无 upstream 改译可依；本次属项目自定覆写。
    static const std::map<std::string, std::string> species_override = {
        { "ABERRATION", "畸变体" },
        { "HALLUCINATION", "幻觉" }
    };
    for( const species_id &sp : mt.species ) {
        if( sp.str() == "ZOMBIE" && !keep_zombie ) {
            continue;
        }
        const auto ov = species_override.find( sp.str() );
        if( ov != species_override.end() ) {
            species.push_back( ov->second );
        } else if( !sp->description.empty() ) {
            species.push_back( sp->description.translated() );
        }
    }
    if( mt.has_flag( mon_flag_ANIMAL ) ) {
        species.push_back( _( "an animal" ) );
    }
    std::sort( species.begin(), species.end() );
    species.erase( std::unique( species.begin(), species.end() ), species.end() );
    if( !species.empty() ) {
        std::string s;
        for( const std::string &v : species ) {
            if( !s.empty() ) {
                s += "、";
            }
            s += v;
        }
        bits.push_back( s );
    }

    // 体型：与官方 extended_description 同组译文（size adj），monster.cpp:221
    static const std::map<creature_size, const char *> size_word = {
        { creature_size::tiny, "tiny" }, { creature_size::small, "small" },
        { creature_size::medium, "medium" }, { creature_size::large, "large" },
        { creature_size::huge, "huge" }
    };
    const auto sz = size_word.find( mt.size );
    if( sz != size_word.end() ) {
        bits.push_back( std::string( "体型" ) + pgettext( "size adj", sz->second ) );
    }

    // 显著外观标签（无头/持械/污秽/燃烧/发光）已移除：这些是自拟短标签，
    // 官方信息卡不显示，且 FILTHY 官方语义是「掉落衣物变脏」属掉落物属性，
    // 塞进外观段既无官方译名依据又误导。只保留有官方译文的字段。

    // 感官：官方 "It has the following senses: %s." 同组译文（monster.cpp:1156）
    std::vector<std::string> senses;
    if( mt.has_flag( mon_flag_SEES ) ) {
        senses.push_back( pgettext( "Sight as sense", "sight" ) );
    }
    if( mt.has_flag( mon_flag_HEARS ) ) {
        senses.push_back( pgettext( "Hearing as sense", "hearing" ) );
    }
    if( mt.has_flag( mon_flag_SMELLS ) ) {
        senses.push_back( pgettext( "Smell as sense", "smell" ) );
    }
    if( !senses.empty() ) {
        std::string s = "有";
        for( const std::string &v : senses ) {
            if( s != "有" ) {
                s += "、";
            }
            s += v;
        }
        bits.push_back( s );
    }

    // 移动方式：官方 "It can %s." 同组译文（monster.cpp:1162）；IMMOBILE 如炮塔
    std::vector<std::string> moves;
    if( mt.has_flag( mon_flag_SWIMS ) ) {
        moves.push_back( pgettext( "Swim as an action", "swim" ) );
    }
    if( mt.has_flag( mon_flag_FLIES ) ) {
        moves.push_back( pgettext( "Fly as an action", "fly" ) );
    }
    if( mt.has_flag( mon_flag_DIGS ) ) {
        moves.push_back( pgettext( "Dig as an action", "dig" ) );
    }
    if( mt.has_flag( mon_flag_CLIMBS ) ) {
        moves.push_back( pgettext( "Climb as an action", "climb" ) );
    }
    if( mt.has_flag( mon_flag_IMMOBILE ) ) {
        moves.push_back( "不会移动" );
    }
    if( !moves.empty() ) {
        std::string s = "会";
        for( const std::string &v : moves ) {
            if( s != "会" ) {
                s += "、";
            }
            s += v;
        }
        bits.push_back( s );
    }

    // 威胁档位：官方六档（mtype.cpp:554-570），去色后只留档位词，不输出数值
    std::string threat;
    if( mt.difficulty < 3 ) {
        threat = _( "<color_light_gray>Minimal threat.</color>" );
    } else if( mt.difficulty < 10 ) {
        threat = _( "<color_light_gray>Mildly dangerous.</color>" );
    } else if( mt.difficulty < 20 ) {
        threat = _( "<color_light_red>Dangerous.</color>" );
    } else if( mt.difficulty < 30 ) {
        threat = _( "<color_red>Very dangerous.</color>" );
    } else if( mt.difficulty < 50 ) {
        threat = _( "<color_red>Extremely dangerous.</color>" );
    } else {
        threat = _( "<color_red>Fatally dangerous!</color>" );
    }
    threat = remove_color_tags( threat );
    while( !threat.empty() && ( threat.back() == '。' || threat.back() == '！'
                                || threat.back() == '.' || threat.back() == '!' ) ) {
        threat.pop_back();
    }
    if( !threat.empty() ) {
        bits.push_back( threat );
    }

    std::string out;
    for( const std::string &b : bits ) {
        if( !out.empty() ) {
            out += "，";
        }
        out += b;
    }
    const std::string desc = mt.get_description();
    if( !desc.empty() ) {
        out += "；" + desc;
    }
    return out;
}

// 按玩家输入中提到的物品名，从游戏数据库取真实描述，减少 AI 编造
std::string lookup_game_facts( const std::string &input )
{
    return lookup_game_facts( input, nullptr, nullptr );
}

std::string lookup_game_facts( const std::string &input, std::set<const itype *> *matched_types )
{
    return lookup_game_facts( input, matched_types, nullptr );
}

std::string lookup_game_facts( const std::string &input, std::set<const itype *> *matched_types,
                               const std::set<const itype *> *exclude_types )
{
    if( input.empty() ) {
        return "";
    }
    // 候选：分数（2 = 精确/整名包含，1 = 核心片段/前缀命中）+ 匹配长度，最后统一排序取前 8。
    // 排序保证完整匹配 > 更长核心片段（如「模块化防护系统」7 字）> 短前缀（「模块化」3 字）。
    struct fact_hit {
        int score = 0;
        size_t match_len = 0;
        std::string text;
        const itype *itype_ptr = nullptr;   // 物品条目才有，供调用方去重
    };
    std::vector<fact_hit> cand;
    const ai_match_input match_input = ai_make_match_input( input );
    // 同名只留一条：物品、怪物、地形会重名（同一地形名对应多个 id），
    // 不去重会出现多条「泥土地：…」
    std::set<std::string> hit_names;
    const size_t max_hits = 8;

    // 返回 {分数, 匹配长度}：2 = 精确/整名包含，1 = 核心片段/前缀命中，0 = 不命中
    auto match_name = [&]( const std::string &name ) -> std::pair<int, size_t> {
        const ai_name_match m = ai_match_name( match_input, name );
        return { m.score, m.len };
    };

    // prefix 只影响显示、不参与匹配：技能要标「技能」，否则「手枪」会被当成武器名
    // max_chars 默认 240（物品描述上限）；势力条目要带关系注记，Balthazar 一条能到 242 字符，
    // 用默认值会把注记尾部（knows your voice）切掉，故单独放宽。
    // aliases：口语别名，名字没命中时再试一轮。玩家常按「他们干什么」问而不是「叫什么」，
    // 势力名多是书面译名（地狱掠夺者），口语里说的是强盗、土匪。
    auto add = [&]( const std::string &name, const std::string &desc,
                    const std::string &prefix = std::string(), size_t max_chars = 240,
                    const std::vector<std::string> &aliases = {},
                    const itype *for_type = nullptr ) {
        if( is_stopword_name( name ) ) {
            return;
        }
        if( for_type != nullptr && exclude_types != nullptr &&
            exclude_types->count( for_type ) != 0 ) {
            return;   // 已由「你身边的物品」段优先注入，避免重复占位
        }
        auto r = match_name( name );
        if( r.first == 0 ) {
            for( const std::string &a : aliases ) {
                const auto ra = match_name( a );
                if( ra.first > 0 ) {
                    r = ra;
                    break;
                }
            }
        }
        // 括号后缀名（如「长剑（低碳钢）」）：整名和别名都没命中时，取括号前主名再试一轮。
        // 全角「（」在 norm_name_for_match 里被原样保留（非 ASCII），归一化后仍带括号，
        // 于是「长剑（…）」对输入「长剑」只能前缀命中 2 字，够不到中文 3 字阈值而落选。
        // 半角括号会被归一化剔除、前缀能命中，不受此问题影响，故只处理全角。
        // 主名不足 2 字不放行，避免「长（…）」这类残留片段误匹配。
        if( r.first == 0 ) {
            const size_t open = name.find( "（" );
            if( open != std::string::npos ) {
                const std::string main_name = name.substr( 0, open );
                if( norm_char_count( norm_name_for_match( main_name ) ) >= 2 ) {
                    r = match_name( main_name );
                }
            }
        }
        if( r.first == 0 ) {
            return;
        }
        if( !hit_names.insert( name ).second ) {
            return;
        }
        const std::string d = clean_fact_desc( desc, max_chars );
        cand.push_back( { r.first, r.second,
                          prefix + name + ( d.empty() ? std::string() : "：" + d ),
                          for_type } );
    };

    // 特殊地点：只取 GLOBALLY_UNIQUE —— 一个存档全世界只生成一个（军事基地、航母、核电站等）。
    // 名字在数据里取不到：overmap_special 没有 name 字段，overmap_terrain 的 1227 条 description
    // 全是空的；按中心地块名反推不可靠（exodii_base 众数是「岩丘」、evac_center 是「旷野」、
    // hub_01 是「气象站」），33 条里 7 条取不到或取错。所以中文名按 id 硬编码。
    // 专名译名全部取自 mo 表，不是自拟：Glooscap=格鲁斯卡普、Lapin=拉宾、Liam=利亚姆、
    // LIXA=LIXA 实验室、Barry=巴里、Exodii=流亡族。
    // 占地由 required_locations() 的坐标算出面积，再折成程度词 —— 这是数据里唯一可靠的客观信息。
    // 层数不输出（用户要求），具体数值也不输出。
    {
        // 名字 + 一句话外观。名字在数据里取不到（overmap_special 无 name 字段，
        // overmap_terrain 的 description 全空，按地块名反推 33 条里 7 条会取错），故硬编码。
        // 专名译名取自 mo 表：Glooscap=格鲁斯卡普、Lapin=拉宾、Liam=利亚姆、LIXA=LIXA 实验室、
        // Barry=巴里、Exodii=流亡族。
        // 外观依据：官方 wiki 的 Locations 页面正文为空，站内搜这些地点全部 0 结果，
        // 所以改读 0.I-branch 的 mapgen（ASCII 布局 + 调色板）归纳，写到的墙、塔、炮位都能逐格对上。
        // 只写看得见的结构，不写怪物、战利品、层数、数值。
        static const std::map<std::string, std::pair<std::string, std::string>> special_zh = {
            { "aircraft_carrier",
              { "航母", "搁浅在湖中，飞行甲板带三色标线，一侧立着玻璃幕墙的舰岛与三座炮塔，甲板下是机库" } },
            { "Strange warehouse",
              { "奇异仓库", "岩壁围成的方形仓库，南面一道金属大门，屋顶立着定位天线" } },
            { "exodii_base", { "流亡族基地", "地面入口通向地下，周围是废料营地" } },
            { "nuclear power plant", { "核电站", "含反应堆、放射地埋点与大型变电所" } },
            { "quiet_farm", { "安静农庄", "带一片果园" } },
            { "farm_abandoned", { "废弃农舍", "农舍与谷仓，带无线发射塔" } },
            { "Locked LMOE Shelter",
              { "上锁的 LMOE 避难所", "地面只有一道向下的楼梯与金属门，地下是金属结构的密闭避难所" } },
            { "Hunting Lodge Glooscap", { "格鲁斯卡普狩猎小屋", "有二楼与地下室" } },
            { "gas station bunker", { "加油站地堡", "加油站下藏着一座碉堡" } },
            { "Cabin_Lapin", { "拉宾小屋", "林间木屋，窗台上养着一箱萤火虫" } },
            { "cabin_liam", { "利亚姆小屋", "原木小屋，起居室与卧室俱全" } },
            { "Alcatraz Prison",
              { "恶魔岛监狱", "湖心小岛上的砖砌监狱，牢房翼楼围着中央放风院，屋顶四角各有一座岗楼" } },
            { "Island prison",
              { "监狱岛", "湖心岛监狱，砖砌高墙围起两列平行牢房，一侧有伸入水面的码头" } },
            { "Prison Hidden Lab",
              { "监狱隐藏实验室", "砖墙围合的监狱，地下暗室的楼梯继续向下通往实验室" } },
            { "evac_center", { "疏散中心", "难民收容中心" } },
            { "New England Church Retreat", { "新英格兰教会静修所", "教堂改建的避难所" } },
            { "ranch_camp", { "牧场营地", "牧场带池塘、筒仓与谷仓" } },
            { "balthazar_bunker", { "巴尔萨泽地堡", "地堡群，带太阳能农场" } },
            { "hub_01",
              { "Hub 01", "大灾变前的气象站，地下有实验室通道井与地铁控制中心" } },
            { "isolated_road", { "孤立公路", "枪匠与铁匠的院子" } },
            { "gun_show", { "枪械展会", "野外搭起的帆布大棚，棚下摆着枪械摊位" } },
            { "ws_biker_dump",
              { "飞车党废料场", "铁丝网围起的废料场，散着车壳残骸、汽油桶与路障" } },
            { "Barry's Mi-Go Scout Tower",
              { "巴里的米·戈侦察塔", "四层树脂高塔，逐层收窄，顶层四面围着树脂栅笼" } },
            { "Mi-Go Portal", { "米·戈传送门", "树脂凝成的圆丘状巢穴，壁上鼓着荚囊" } },
            { "mil_base",
              { "军事基地", "铁丝网围栏外环绕雷区，内有营房、仓库、瞭望塔、无线电塔与直升机停机坪，地下是隧道" } },
            { "Bastion Fort",
              { "堡垒要塞", "星形石砌棱堡，外墙折出角堡，胸墙上架着 3 英寸火炮" } },
            { "Occupied Chem Lab",
              { "被占据的化学实验室", "木栅栏围起的小院，中央一座原木小屋，窗上钉着木板" } },
            { "Occupied Scrap Yard",
              { "被占据的废料场", "铁丝网与废铁尖桩围了两道墙，散着报废车壳" } },
            { "Occupied Lumbermill",
              { "被占据的木材厂", "铁丝网围起的厂区，砖砌车间与办公房，院内散着伐倒的树干" } },
            { "Occupied Homeless Camp",
              { "被占据的流浪者营地", "林间水边的营地，帆布帐篷里是简易床与草垫" } },
            { "nursing_home_sh", { "疗养院", "带停车场，地下有实验室" } },
            { "physics_lab_LIXA", { "LIXA 实验室", "科研大楼，地下是研究设施" } },
            { "Militia Lodge",
              { "民兵小屋", "劈木栅栏围起的木屋院落，主屋铺红地毯，门口堆着沙袋" } },
        };
        for( const overmap_special &sp : get_all_overmap_specials() ) {
            if( !sp.has_flag( "GLOBALLY_UNIQUE" ) ) {
                continue;
            }
            const auto zh = special_zh.find( sp.id.str() );
            if( zh == special_zh.end() ) {
                continue;
            }
            // fixed 型返回全部地块（含 z）；mutable 型只返回可放置点，尺寸会偏小
            const std::vector<overmap_special_locations> pts = sp.required_locations();
            if( pts.empty() ) {
                continue;
            }
            int min_x = pts.front().p.x();
            int max_x = min_x;
            int min_y = pts.front().p.y();
            int max_y = min_y;
            for( const overmap_special_locations &l : pts ) {
                min_x = std::min( min_x, l.p.x() );
                max_x = std::max( max_x, l.p.x() );
                min_y = std::min( min_y, l.p.y() );
                max_y = std::max( max_y, l.p.y() );
            }
            // 占地只给程度词，不给具体数值；层数不显示
            const int area = ( max_x - min_x + 1 ) * ( max_y - min_y + 1 );
            const char *scale = area <= 4 ? "狭小" : area <= 20 ? "中等"
                               : area <= 60 ? "广阔" : area <= 150 ? "庞大" : "极大";
            std::string text = std::string( "占地" ) + scale;
            if( !zh->second.second.empty() ) {
                text += "，" + zh->second.second;
            }
            // 英文 id 作别名：下划线换空格，玩家输「mil base」「nuclear power plant」也能中
            std::string en = sp.id.str();
            std::replace( en.begin(), en.end(), '_', ' ' );
            add( zh->second.first, text, "特殊地点 ", 240, { en } );
        }
    }

    // 势力：factions.json 的 name + description，附三层关系：
    //   对其他势力 —— 只取「kill on sight」与「share my stuff」，其余位是行为细节；
    //   对玩家（your_followers）—— 八位全列，只有 9 个势力显式写了这一项，有区分度；
    //   对自己成员（key == 本势力 id）—— 不列：24 个势力里 10 个是同一组六位，是模板不是特征。
    // 关系标签一律用官方 JSON key 原文（doc/JSON/FACTIONS.md:98）：中文 mo 对这 8 个 key 零翻译，
    // 游戏 UI 也不显示（faction::faction_display 只画 Attitude to you 与 description），自译必然偏离定义。
    // 放在物品之前：玩家问「Hub 01」时意图是势力，不该被同名装备挤到后面。
    //
    // 数据源用 all_faction_templates() 而不是 g->faction_manager_ptr->all()：
    // 后者是**存档里的实例**，读档时由 faction_manager::deserialize() 填入，
    // 只含存档记录过的势力 —— 实测某存档 27 条里缺 9 个模板势力
    // （tacoma_commune / marloss / the_great_library …），关系注记会 fallback 成 id；
    // 且混入一堆 solo_<NPC名> 的个人势力，那不是百科该有的条目。
    // create_if_needed() 首句是 `if( !factions.empty() ) return;`，非空时不会补全，指望不上。
    {
        // 顺序必须与 npc_factions::relationship 枚举一致，static_assert 兜底防错位
        static const char *const rel_keys[] = {
            "kill on sight", "watch your back", "share my stuff", "share public goods",
            "guard your stuff", "lets you in", "defends your space", "knows your voice"
        };
        static_assert( sizeof( rel_keys ) / sizeof( rel_keys[0] ) ==
                       static_cast<size_t>( npc_factions::relationship::rel_types ),
                       "rel_keys 必须与 relationship 枚举一一对应" );
        static const std::string your_followers_id = "your_followers";
        // 势力口语别名。只配地狱掠夺者：数据依据是 npcs/hells_raiders/npc.json 的
        // NPC 模板 id 就是 thug / bandit，mo 表里 bandit / raider 均译「强盗」；
        // 且 24 个势力的中文描述里含「强盗/土匪/恶棍/掠夺」的只有它一条，冲突面最小。
        // 其余势力不配 —— 「商人」「蜜蜂」「囚犯」这类通用词会大量误命中日常对话。
        static const std::map<std::string, std::vector<std::string>> faction_aliases = {
            { "hells_raiders", { "强盗", "土匪", "恶棍", "劫匪" } },
            { "isolated_artisans", { "铁匠", "枪匠", "工匠" } },
        };
        static const std::vector<std::string> no_alias;
        const std::vector<faction_template> &fac_tpls = npc_factions::all_faction_templates();
        // id → 中文名。关系注记要引用对方势力，必须先建好这张表再遍历，
        // 否则前向引用（A 的注记提到排在后面的 B）查不到名字。
        std::map<std::string, std::string> fac_zh_name;
        for( const faction_template &t : fac_tpls ) {
            fac_zh_name[t.id.str()] = _( t.name );
        }
        for( const faction_template &f : fac_tpls ) {
            // faction_template::name 是 std::string，构造函数里用 get_string 读的 JSON 原文（英文），
            // 不像 desc 是 translation 会翻译。直接拿它匹配，「自由商会」永远命中不了
            // 「The Free Merchants」，只有中英同名的 Hub 01 / Balthazar 能中。
            const std::string fac_name = fac_zh_name[f.id.str()];
            std::string text = f.desc.translated();
            // 索居工匠：势力描述只有一句笼统的「一对居住在乡下的天才工匠」，
            // 补上两名成员的官方自述，让玩家问「铁匠/枪匠」时能认出是谁。
            // 数据源是 npc_class 模板的 job_description（po 现成译文），不自拟文案、不带位置。
            if( f.id.str() == "isolated_artisans" ) {
                for( const npc_class &nc : npc_class::get_all() ) {
                    if( nc.id.str() == "CODY_MILLER" || nc.id.str() == "JAY_RUCKERS" ) {
                        text += nc.get_job_description();
                    }
                }
            }
            // 仅 robofac 的中文描述以「Hub 01，」开头（24 条里唯一一条），与标题重复，剥掉
            const std::string dup = fac_name + "，";
            if( text.compare( 0, dup.size(), dup ) == 0 ) {
                text = text.substr( dup.size() );
            }
            std::string enemy;
            std::string ally;
            std::string to_you;
            for( const auto &rel : f.relations ) {
                if( rel.first == f.id.str() ) {
                    continue;
                }
                if( rel.first == your_followers_id ) {
                    for( size_t i = 0; i < static_cast<size_t>(
                                npc_factions::relationship::rel_types ); i++ ) {
                        if( rel.second.test( i ) ) {
                            to_you += ( to_you.empty() ? "" : "、" ) + std::string( rel_keys[i] );
                        }
                    }
                    continue;
                }
                const auto other = fac_zh_name.find( rel.first );
                const std::string other_name =
                    other != fac_zh_name.end() ? other->second : rel.first;
                if( rel.second.test( static_cast<size_t>(
                            npc_factions::relationship::kill_on_sight ) ) ) {
                    enemy += ( enemy.empty() ? "" : "、" ) + other_name;
                } else if( rel.second.test( static_cast<size_t>(
                               npc_factions::relationship::share_my_stuff ) ) ) {
                    ally += ( ally.empty() ? "" : "、" ) + other_name;
                }
            }
            std::string note;
            if( !enemy.empty() ) {
                note = "对 " + enemy + "：kill on sight";
            }
            if( !ally.empty() ) {
                note += ( note.empty() ? "" : "；" ) + std::string( "对 " ) + ally + "：share my stuff";
            }
            if( !to_you.empty() ) {
                note += ( note.empty() ? "" : "；" ) + std::string( "对你们：" ) + to_you;
            }
            if( !note.empty() ) {
                text = text.empty() ? note : text + "（" + note + "）";
            }
            const auto alias_it = faction_aliases.find( f.id.str() );
            add( fac_name, text, "势力 ", 400,
                 alias_it != faction_aliases.end() ? alias_it->second : no_alias );
        }
    }
    // 物品（主名 + 变体名：枪械在游戏里显示的常是变体名，如「FN-57 手枪」）
    if( item_controller != nullptr ) {
        for( const itype *t : item_controller->all() ) {
            if( t == nullptr ) {
                continue;
            }
            const std::string base_name = t->nname( 1 );
            const std::string base_desc = t->description.translated();
            const std::string fact_note = item_fact_note( t );
            // 标签（营养+价值）在末尾，上限须含标签长度，避免长描述把标签截掉
            const size_t desc_limit = 240 + fact_note.size();
            add( base_name, base_desc + fact_note, std::string(), desc_limit, {}, t );
            for( const itype_variant_data &v : t->variants ) {
                const std::string vname = v.alt_name.translated();
                if( vname.empty() || vname == base_name ) {
                    continue;
                }
                const std::string vdesc = v.alt_description.translated();
                add( vname, ( vdesc.empty() ? base_desc : vdesc ) + fact_note, std::string(), desc_limit,
                     {}, t );
            }
        }
    }
    // 怪物（mtype::name 是 private，拿不到英文原名，只按中文名匹配）
    // 加「怪物 」前缀：物种词（丧尸/狗/人）与物品、技能同名时会撞，前缀用于区分类型。
    // 跳过调试/测试怪：11 条 id 含 debug/test/pseudo 的条目，中文名就是「调试用怪物」
    //「抓取测试怪物（弱）」等，还有 mon_pseudo_dormant_zombie（假的休眠丧尸，名字就叫「丧尸」，
    // 会顶掉真丧尸的那一条）。这些是开发者工具，不是游戏世界里的常识。
    // 米戈别名：数据库名「米·戈」带间隔号，norm_name_for_match 不剔多字节标点，
    // 玩家问「米戈」时名字不中、前缀只到「米」（1 字不够阈值）。只给米戈系配「米戈」，
    // 不改通用归一化（全局剔标点会影响所有条目，风险大得多）。
    static const std::vector<std::string> mi_go_alias = { "米戈" };
    for( const mtype &mt : MonsterGenerator::generator().get_all_mtypes() ) {
        const std::string mid = mt.id.str();
        const std::string mn = mt.nname();
        if( mid.find( "debug" ) != std::string::npos ||
            mid.find( "test" ) != std::string::npos ||
            mid.find( "pseudo" ) != std::string::npos ||
            mn.find( "调试" ) != std::string::npos ||
            mn.find( "测试" ) != std::string::npos ) {
            continue;
        }
        add( mn, monster_fact_text( mt ), "怪物 ",
             240, mid.find( "mi_go" ) != std::string::npos ? mi_go_alias : std::vector<std::string>() );
    }
    // 技能：加「技能」前缀，避免与武器类别同名（「手枪」「步枪」）时被误当成物品
    for( const Skill &sk : Skill::skills ) {
        add( sk.name(), sk.description(), "技能 " );
    }
    // 变异：玩家自身已有的变异另由 lookup_character_details 注入，这里只答「这是什么」
    for( const mutation_branch &mb : mutation_branch::get_all() ) {
        if( !mb.valid ) {
            continue;
        }
        add( mb.name(), mb.desc(), "变异 " );
    }
    // 地形 / 家具：名字短、语义具体，实测不撞日常句
    for( const ter_t &t : get_all_terrain() ) {
        add( t.name(), t.description.translated() );
    }
    for( const furn_t &f : get_all_furniture() ) {
        add( f.name(), f.description.translated() );
    }

    if( cand.empty() ) {
        return "";
    }
    // 精确优先；同分按匹配长度降序；再同则保持插入顺序（物品 > 怪物 > 技能 > 变异 > 地形）
    std::stable_sort( cand.begin(), cand.end(), []( const fact_hit & a, const fact_hit & b ) {
        if( a.score != b.score ) {
            return a.score > b.score;
        }
        return a.match_len > b.match_len;
    } );
    std::string out = "\n# 你了解的相关事物（游戏数据库原文：你关于这类事物的常识知识，说明其定义与用途，不代表眼前存在）\n";
    for( size_t i = 0; i < cand.size() && i < max_hits; i++ ) {
        out += "- " + cand[i].text + "\n";
        if( matched_types != nullptr && cand[i].itype_ptr != nullptr ) {
            matched_types->insert( cand[i].itype_ptr );
        }
    }
    return out;
}

// 玩家问「怎么做 / 材料 / 配方」时，从配方表取制作信息。
// 与 lookup_game_facts 分开：配方 5579 条里九成没有描述，混进百科段只会白扫并被去重拦掉。
std::string lookup_crafting_facts( const std::string &input )
{
    if( input.empty() ) {
        return "";
    }
    static const std::vector<std::string> triggers = {
        "怎么做", "怎么造", "怎么制作", "如何制作", "如何做", "材料", "配方",
        "合成", "制作", "需要什么", "要什么", "用什么做"
    };
    bool asked = false;
    for( const std::string &t : triggers ) {
        if( input.find( t ) != std::string::npos ) {
            asked = true;
            break;
        }
    }
    if( !asked ) {
        return "";
    }
    std::vector<std::string> lines;
    std::set<std::string> seen;
    const size_t max_hits = 5;
    for( const auto &kv : recipe_dict ) {
        if( lines.size() >= max_hits ) {
            break;
        }
        const recipe &r = kv.second;
        // obsolete 配方的 result 多为失效旧 id，result_name() 会触发 Missing 报错
        if( r.obsolete ) {
            continue;
        }
        const std::string rname = r.result_name();
        if( rname.size() < 4 || input.find( rname ) == std::string::npos ) {
            continue;
        }
        if( !seen.insert( rname ).second ) {
            continue;
        }
        // 材料：组间是「都要满足」（「；」分隔），组内是「任一即可」（「或」连接）。
        // 每组最多列 2 个候选，其余折成「等 N 种」，避免一行撑爆。
        // 数值是 item_comp::count，即单次制作的消耗量；胶带/液体等 AMMO 类按 charge 计。
        const requirement_data &req = r.simple_requirements();
        std::string comps;
        int groups = 0;
        for( const std::vector<item_comp> &group : req.get_components() ) {
            std::vector<std::string> opts;
            for( const item_comp &c : group ) {
                // requirement = true 表示这一项是子需求（requirement id）而不是具体物品，跳过
                if( c.requirement || c.type.is_null() ) {
                    continue;
                }
                opts.push_back( c.type->nname( 1 ) + "×" + std::to_string( c.count ) );
            }
            if( opts.empty() ) {
                continue;
            }
            if( groups > 0 ) {
                comps += "；";
            }
            comps += opts[0];
            if( opts.size() > 1 ) {
                comps += " 或" + opts[1];
            }
            if( opts.size() > 2 ) {
                comps += " 等" + std::to_string( opts.size() ) + "种";
            }
            groups++;
            if( groups >= 6 ) {
                comps += " 等";
                break;
            }
        }
        std::string line = "- " + rname;
        // makes_amount() = 单次制作的总产出（含 result_mult，按 charge 计产的物品另算），
        // 不写出来会让玩家以为做 1 个就要这些料
        const int made = r.makes_amount();
        if( made > 1 ) {
            line += " ×" + std::to_string( made );
        }
        if( !comps.empty() ) {
            line += "：材料 " + comps;
        }
        if( !r.skill_used.is_null() ) {
            line += "（需 " + r.skill_used->name() + " " + std::to_string( r.difficulty ) + " 级）";
        }
        lines.push_back( line );
    }
    if( lines.empty() ) {
        return "";
    }
    std::string out = "\n# 可制作（游戏数据库配方：回答「怎么做」时用，不代表玩家材料齐备；"
                      "数值为单次制作消耗，「或」组内任选、「；」都要满足；胶带/液体按 charge 计）\n";
    for( const std::string &l : lines ) {
        out += l + "\n";
    }
    return out;
}

// 玩家输入提到该角色的技能/特性/专长时，注入对应详情（常驻只有名称，详情按需）。
// simplified = true 用于玩家侧：泛指展开时只列非 0 级技能（专长两侧都列）。
std::string lookup_character_details( const std::string &input, Character &c, bool simplified,
                                      const std::string &owner )
{
    if( input.empty() ) {
        return "";
    }
    std::vector<std::string> hits;
    const size_t max_hits = 8;
    auto mentioned = [&]( const std::string &name ) {
        // NULL_ID 占位技能 name() 返回 "nothing"（中文「无」），会被输入里任何
        // 带「无」字的普通词（如「无所谓」）命中，注入三条「技能 无 0」噪声。
        // 中文单字 3 字节能过 name.size() >= 2 的过滤，故在这里显式排除。
        if( name.size() < 2 || name == "无" || name == "nothing" ) {
            return false;
        }
        return input.find( name ) != std::string::npos;
    };
    for( const auto &kv : c.get_all_skills() ) {
        if( hits.size() >= max_hits ) {
            break;
        }
        if( mentioned( kv.first->name() ) ) {
            const int lvl = kv.second.level();
            const std::string desc = kv.first->get_level_description( lvl, true );
            hits.push_back( "技能 " + kv.first->name() + " " + std::to_string( lvl ) +
                            ( desc.empty() ? std::string() : "：" + desc ) );
        }
    }
    for( const trait_and_var &tv : c.get_mutations_variants( false ) ) {
        if( hits.size() >= max_hits ) {
            break;
        }
        if( mentioned( tv.name() ) ) {
            const std::string d = tv.desc();
            hits.push_back( "特性 " + tv.name() + ( d.empty() ? std::string() : "：" + d ) );
        }
    }
    for( const proficiency_id &p : c.known_proficiencies() ) {
        if( hits.size() >= max_hits ) {
            break;
        }
        if( mentioned( p->name() ) ) {
            const std::string d = p->description();
            hits.push_back( "专长 " + p->name() + ( d.empty() ? std::string() : "：" + d ) );
        }
    }
    std::string out;
    if( !hits.empty() ) {
        out += "\n# " + owner + "的相关技能与特性（此类能力的详细描述）\n";
        for( const std::string &h : hits ) {
            out += "- " + h + "\n";
        }
    }

    // 泛指提问（「你会什么」）时 mentioned() 匹配不到任何名字，被折叠的 0 级技能与专长就永远拿不到，
    // 这里按关键词展开全览。NPC 侧附官方等级描述（供自评），玩家侧只给名称+等级——
    // 与上面的按名查询不同：全览是「你都会什么」的清单，玩家侧不必再背一份长描述。
    if( asks_ability_overview( input ) ) {
        out += "\n# " + owner + "的技能与专长全览（被问起时展开）\n";
        // 按档位分组：0 级只留名字。官方 0 级描述是给玩家看的夸张贬损句
        // （「你手抖成老太太」「箭像回旋镖横着飞」），注入成 NPC 自评会生成自我贬低，
        // 且实测 0 级 9 项占整行 33% 篇幅。5 级以上描述给 NPC 侧自评用，玩家侧只给名称+等级。
        std::vector<std::string> high_lines, mid_skills, zero_names;
        for( const auto &kv : c.get_all_skills() ) {
            // 技能表里的无效 id：既包括 NULL_ID（skill 的 null id 是 "none"），
            // 也包括旧存档/移除模组残留的失效 id。两者 obj() 都静默落到
            // invalid_skill，name() 返回 "nothing"（中文「无」）。
            // is_null() 只判 == NULL_ID，拦不住失效 id，故用 is_valid()。
            // 不跳过会输出「不会（0 级）：…、无、无」。
            if( !kv.first.is_valid() ) {
                continue;
            }
            const int lvl = kv.second.level();
            const std::string name = kv.first->name();
            if( lvl >= 5 ) {
                // NPC 侧每项独占行，带两格缩进与描述；玩家侧单行，不带缩进
                std::string line = simplified ? string_format( "%s %d", name, lvl ) :
                                   string_format( "  %s %d", name, lvl );
                if( !simplified ) {
                    const std::string sdesc = kv.first->get_level_description( lvl, true );
                    if( !sdesc.empty() ) {
                        line += "：" + sdesc;
                    }
                }
                high_lines.push_back( line );
            } else if( lvl >= 1 ) {
                mid_skills.push_back( string_format( "%s %d", name, lvl ) );
            } else {
                zero_names.push_back( name );
            }
        }
        if( !high_lines.empty() ) {
            if( simplified ) {
                // 玩家侧不带描述，单行顿号分隔即可；每项一行会白占 15 行
                out += "- 擅长的（5 级以上）：" + join_names( high_lines ) + "\n";
            } else {
                out += "- 擅长的（5 级以上）：\n";
                for( const std::string &line : high_lines ) {
                    out += line + "\n";
                }
            }
        }
        if( !mid_skills.empty() ) {
            out += "- 一般（1~4 级）：" + join_names( mid_skills ) + "\n";
        }
        if( !zero_names.empty() ) {
            out += string_format( "- 不会（0 级，共 %d 项）：", zero_names.size() ) +
                   join_names( zero_names ) + "\n";
        }
        if( high_lines.empty() && mid_skills.empty() && zero_names.empty() ) {
            out += "- 全部技能：无\n";
        }

        std::string all_profs;
        for( const proficiency_id &p : c.known_proficiencies() ) {
            if( !all_profs.empty() ) {
                all_profs += "、";
            }
            all_profs += p->name();
        }
        out += string_format( "- 全部专长（共 %d 项）：%s\n",
                              c.known_proficiencies().size(),
                              all_profs.empty() ? "无" : all_profs.c_str() );
    }
    return out;
}

// 可插甲口袋（ablative）里挂着的护甲组件：防弹衣的护甲板、外骨骼的躯干装甲、
// Hub 01 模块化防护系统的披风甲/护裙都走这个机制。worn_name_bits 把 tname 的
// 内容物段裁掉了，模型看不到。组件**必须带描述**：只给名字时模型会对护甲板凭空发挥。
struct ai_ablative_comp {
    std::string name;
    int count = 0;
    const itype *type = nullptr;
};

static std::vector<ai_ablative_comp> ai_collect_ablative_parts(
    item *it, const tname::segment_bitset &bits )
{
    std::vector<ai_ablative_comp> comps;
    if( it == nullptr ) {
        return comps;
    }
    std::map<std::string, std::pair<int, const itype *>> counts;
    for( item_pocket *pk : it->get_all_contained_pockets() ) {
        if( pk == nullptr || !pk->is_ablative() ) {
            continue;
        }
        for( const item &sub : pk->edit_contents() ) {
            std::string sn = strip_item_symbols( remove_color_tags( sub.tname( 1, bits ) ) );
            const size_t sep = sn.find( " > " );
            if( sep != std::string::npos ) {
                sn = sn.substr( 0, sep );
            }
            if( sn.empty() ) {
                continue;
            }
            std::pair<int, const itype *> &entry = counts[sn];
            ++entry.first;
            if( entry.second == nullptr ) {
                entry.second = sub.type;
            }
        }
    }
    for( const auto &kv : counts ) {
        comps.push_back( { kv.first, kv.second.first, kv.second.second } );
    }
    return comps;
}

// 返回实际打印了描述的附件 itype（供穿着明细采集 emitted_desc_keys 做跨块去重）。
static std::vector<const itype *> ai_append_ablative_lines(
    std::string &buf, const std::vector<ai_ablative_comp> &comps )
{
    std::vector<const itype *> emitted;
    if( comps.empty() ) {
        return emitted;
    }
    buf += "    · 内含护甲/附件：\n";
    int shown = 0;
    for( const ai_ablative_comp &c : comps ) {
        if( ++shown > 10 ) {
            buf += "      - ……（其余省略）\n";
            break;
        }
        std::string line = "      - " + c.name +
                           ( c.count > 1 ? string_format( "×%d", c.count ) : "" );
        std::string desc;
        if( c.type != nullptr ) {
            desc = remove_color_tags( c.type->description.translated() );
            std::replace( desc.begin(), desc.end(), '\n', ' ' );
            desc = trim( desc );
            if( utf8_width( desc ) > 480 ) {
                desc = utf8_truncate( desc, 480 ) + "…";
            }
        }
        if( !desc.empty() ) {
            line += "：" + desc;
            emitted.push_back( c.type );
        }
        buf += line + "\n";
    }
    return emitted;
}

// 玩家点名提到穿戴 / 手持 / 脚下可见的具体物品时，优先注入该物品的完整描述与内含护甲/附件，
// 不把整张穿着清单展开。宽泛穿搭提问（「你穿了什么」）仍走 lookup_worn_details 的全量明细。
std::string lookup_equipped_details( const std::string &input, npc &who,
                                     std::set<const itype *> *matched_types )
{
    if( input.empty() ) {
        return "";
    }
    Character &player = get_player_character();
    const ai_match_input match_input = ai_make_match_input( input );
    const tname::segment_bitset bits = worn_name_bits();

    struct equipped_hit {
        item *it = nullptr;
        std::string loc;
        std::string name;
        int score = 0;
        size_t match_len = 0;
    };
    std::vector<equipped_hit> hits;
    std::set<const item *> seen_ptr;
    auto try_add = [&]( item *it, const std::string &loc ) {
        if( it == nullptr || it->is_corpse() ) {
            return;
        }
        if( !seen_ptr.insert( it ).second ) {
            return;
        }
        std::string name = strip_item_symbols( remove_color_tags( it->tname( 1, bits ) ) );
        const size_t sep = name.find( " > " );
        if( sep != std::string::npos ) {
            name = name.substr( 0, sep );
        }
        if( name.empty() ) {
            return;
        }
        auto best_match = [&]( const std::string &n ) -> ai_name_match {
            ai_name_match m = ai_match_name( match_input, n );
            // 括号后缀名（如「迅捷剑（回火碳钢）」）：取括号前主名再试一轮
            const size_t open = n.find( "（" );
            if( open != std::string::npos ) {
                const std::string main_name = n.substr( 0, open );
                if( norm_char_count( norm_name_for_match( main_name ) ) >= 2 ) {
                    const ai_name_match mm = ai_match_name( match_input, main_name );
                    if( mm.score > m.score || ( mm.score == m.score && mm.len > m.len ) ) {
                        m = mm;
                    }
                }
            }
            return m;
        };
        ai_name_match m = best_match( name );
        if( m.score == 0 && it->type != nullptr ) {
            const std::string base = it->type->nname( 1 );
            if( !base.empty() && base != name ) {
                m = best_match( base );
            }
        }
        if( m.score == 0 ) {
            return;
        }
        equipped_hit h;
        h.it = it;
        h.loc = loc;
        h.name = name;
        h.score = m.score;
        h.match_len = m.len;
        hits.push_back( h );
    };

    std::vector<item *> worn;
    who.worn.inv_dump( worn );
    for( item *it : worn ) {
        try_add( it, "你穿着" );
    }
    {
        item_location wield = who.get_wielded_item();
        try_add( wield.get_item(), "你手持" );
    }
    const std::string pname = player.get_name();
    worn.clear();
    player.worn.inv_dump( worn );
    for( item *it : worn ) {
        try_add( it, pname + "穿着" );
    }
    {
        item_location wield = player.get_wielded_item();
        try_add( wield.get_item(), pname + "手持" );
    }
    const auto add_ground = [&]( const tripoint_bub_ms &pos, const std::string &loc ) {
        for( item &it : get_map().i_at( pos ) ) {
            try_add( &it, loc );
        }
    };
    add_ground( who.pos_bub(), "地上（你脚下）" );
    if( player.pos_bub() != who.pos_bub() ) {
        add_ground( player.pos_bub(), "地上（" + pname + "脚下）" );
    }
    if( hits.empty() ) {
        return "";
    }

    // 只保留最相关的一档：完整命中全保留；部分命中按最长片段截断，避免「模块化」3 字
    // 把同前缀的无关武器一起拉进来，同时「抗生素」这类 3 字核心词仍能命中。
    bool has_full = false;
    size_t max_partial = 0;
    for( const equipped_hit &h : hits ) {
        if( h.score >= 2 ) {
            has_full = true;
        } else if( h.match_len > max_partial ) {
            max_partial = h.match_len;
        }
    }
    const size_t partial_min = has_full ? std::max<size_t>( 4, max_partial ) : max_partial;
    hits.erase( std::remove_if( hits.begin(), hits.end(),
    [&]( const equipped_hit &h ) {
        return h.score < 2 && h.match_len < partial_min;
    } ), hits.end() );
    if( hits.empty() ) {
        return "";
    }
    std::stable_sort( hits.begin(), hits.end(), []( const equipped_hit &a, const equipped_hit &b ) {
        if( a.score != b.score ) {
            return a.score > b.score;
        }
        return a.match_len > b.match_len;
    } );

    std::string out = "\n# 你身边的物品（玩家提到的具体装备/物品，含完整描述）\n";
    int shown = 0;
    for( const equipped_hit &h : hits ) {
        if( ++shown > 5 ) {
            out += "  - ……（其余略）\n";
            break;
        }
        item &it = *h.it;
        const std::string cond = item_condition_text( it );
        std::string desc = it.type != nullptr ?
                           remove_color_tags( it.type->description.translated() ) : std::string();
        std::replace( desc.begin(), desc.end(), '\n', ' ' );
        desc = trim( desc );
        if( !desc.empty() && utf8_width( desc ) > 480 ) {
            desc = utf8_truncate( desc, 480 ) + "…";
        }
        out += "  - [" + h.loc + "] " + h.name +
               ( cond.empty() ? "" : "（" + cond + "）" ) +
               ( desc.empty() ? "" : "：" + desc ) + "\n";
        ai_append_ablative_lines( out, ai_collect_ablative_parts( h.it, bits ) );
        if( matched_types != nullptr && it.type != nullptr ) {
            matched_types->insert( it.type );
        }
    }
    return out;
}

// 玩家问起穿着时展开衣物明细（含被折叠的贴身层，NPC 侧逐件附描述）。
// 常驻的 worn_to_string 只给外层 + 贴身件数；实测玩家追问「内衣有哪些」时 AI 只能拿到一个数字，
// 只能靠人设打太极绕过去（「文文只报个数，就不念名字了」），再追问就会编。
// with_desc = true 时逐件附物品描述，只给 NPC 侧用（玩家自己的穿着玩家清楚，补描述是白花 token）。
// include_inner = false 时过滤掉内层遮挡 / 纯贴身层（复用外观可见集合），标题与计数同步改。
// emitted_desc_keys 只收录本轮「实际打印过 description」的条目键（含内含护甲/附件），
// 供 # 提及装备说明 跨块去重：只印名称、没印描述的条目不得入集合，否则会误删真正需要的描述。
// 只响应宽泛穿搭提问；点名具体装备由 lookup_equipped_details 精准命中，不整张展开穿着清单。
std::string lookup_worn_details( const std::string &input, Character &c, const std::string &owner,
                                 bool with_desc, int role, bool include_inner,
                                 std::set<std::string> *emitted_desc_keys )
{
    if( input.empty() || !asks_worn_overview( input ) ) {
        return "";
    }
    std::vector<item *> all;
    c.worn.inv_dump( all );

    // 隐私口径：不展示贴身内层时，只保留「外观可见 / 外挂与手持」里的 worn 条目，
    // 与 worn_visibility_to_string 同口径，避免 zhao 明细把护齿牙套/潜水短裤等贴身层铺出来。
    std::set<const item *> visible;
    if( !include_inner ) {
        visible = ai_equip_desc::visible_worn_set( c );
    }
    std::vector<item *> shown;
    shown.reserve( all.size() );
    for( item *it : all ) {
        if( include_inner || visible.count( it ) != 0 ) {
            shown.push_back( it );
        }
    }

    const tname::segment_bitset bits = worn_name_bits();
    const char *scope = include_inner ? "含贴身衣物" : "不含贴身内层";
    // 仅 NPC 侧（with_desc=true）按官方层级由外到内排列，标题注明排列口径；
    // 玩家侧（with_desc=false）仍按穿脱顺序，不标层级。
    const std::string layer_note = with_desc ? "；按层级由外到内排列，外层在前、内层在后" : "";
    std::string out = "\n# " + owner + "的穿着明细（被问起时展开，" + scope + layer_note + "）\n";
    auto note_key = [&]( const itype *t ) {
        if( emitted_desc_keys != nullptr && t != nullptr ) {
            emitted_desc_keys->insert( std::to_string( role ) + "|" + t->id.str() );
        }
    };
    auto note_ablative = [&]( const std::vector<const itype *> &types ) {
        for( const itype *t : types ) {
            note_key( t );
        }
    };

    if( !with_desc ) {
        out += string_format( "- 全部穿着（共 %d 件）：\n", static_cast<int>( shown.size() ) );
        if( shown.empty() ) {
            out += "  - 无\n";
        }
        for( item *it : shown ) {
            const std::string cond = item_condition_text( *it );
            out += "  - " + remove_color_tags( it->tname( 1, bits ) ) +
                   ( cond.empty() ? "" : "（" + cond + "）" ) + "\n";
            note_ablative( ai_append_ablative_lines( out, ai_collect_ablative_parts( it, bits ) ) );
        }
        return out;
    }

    // 描述与排列口径（按官方 layer_level 分层，见 enums.h:303）：
    //  PERSONAL=0 < SKINTIGHT=1 < NORMAL=2 < WAIST=3 < OUTER=4 < BELTED=5 < AURA=6，
    //  数值越大越外层。按官方层级降序排，内衣（SKINTIGHT）无论覆盖面积多大都恒在所有
    //  外层（NORMAL/WAIST/OUTER）之下；同层再按覆盖 bodypart 数降序、名称升序兜底。
    //  描述池 = 外观可见身体部位衣物 + 内层遮挡，排除披挂用具/耳部饰品/手持。
    //  A 大范围（无具体部位词）：全件列名字，描述按排序取配额 9 件；
    //  B/C 小范围（有具体部位词）：只显示命中部位的服装（含该部位内层），
    //    其他部位连名字都不显示，命中即给描述、不限额。
    const std::vector<bodypart_id> all_bp = c.get_all_body_parts();
    using namespace ai_equip_desc;

    // 泛衣服词：只出现这些词不代表指向某个具体部位，走 A 大范围
    static const std::vector<std::string> generic_cloth_words = {
        "上身", "身上", "身体", "身材", "衣服", "衣物", "护甲", "外套", "防护服",
        "穿着", "打扮", "全部穿", "所有衣", "穿的是", "穿了什么", "穿什么",
        "底下", "打底", "内衣", "贴身"
    };
    const std::string norm = norm_name_for_match( input );
    const std::string specific_norm = mask_excludes( norm, generic_cloth_words );
    std::set<std::string> hit_labels;
    for( const part_rule &rule : part_rules() ) {
        const std::string masked = mask_excludes( specific_norm, rule.excludes );
        if( contains_any( masked, rule.triggers ) ) {
            hit_labels.insert( rule.label );
        }
    }
    if( specific_norm.find( "腿脚" ) != std::string::npos ) {
        hit_labels.insert( "腿部" );
        hit_labels.insert( "脚部" );
    }
    const bool specific_mode = !hit_labels.empty();

    // 官方层级（该物品覆盖所有部位中的最高非 BELTED 层，回退整体 all_layers）
    auto official_layer = [&]( const item *it ) {
        int best = -1;
        for( const bodypart_id &bp : all_bp ) {
            if( it->covers( bp ) ) {
                best = std::max( best, ai_item_layer_at( *it, bp ) );
            }
        }
        if( best < 0 ) {
            for( const layer_level l : it->get_layer() ) {
                if( l != layer_level::BELTED ) {
                    best = std::max( best, static_cast<int>( l ) );
                }
            }
        }
        return best;
    };
    auto cover_area = [&]( const item *it ) {
        int n = 0;
        for( const bodypart_id &bp : all_bp ) {
            if( it->covers( bp ) ) {
                ++n;
            }
        }
        return n;
    };
    std::set<const item *> desc_pool;
    for( const entry &e : collect_pool( c, role, true ) ) {
        if( e.it != nullptr && e.part != "披挂用具" && e.part != "耳部/饰品" &&
            e.part != "手持" ) {
            desc_pool.insert( e.it );
        }
    }

    // 排序：官方层级降序 → 覆盖面积降序 → 名称升序（名字行与描述行一起重排）
    std::vector<item *> ordered = shown;
    std::stable_sort( ordered.begin(), ordered.end(), [&]( const item *a, const item *b ) {
        const int la = official_layer( a ), lb = official_layer( b );
        if( la != lb ) {
            return la > lb;
        }
        const int ca = cover_area( a ), cb = cover_area( b );
        if( ca != cb ) {
            return ca > cb;
        }
        return remove_color_tags( a->tname( 1, bits ) ) <
               remove_color_tags( b->tname( 1, bits ) );
    } );

    std::vector<item *> listed;
    if( specific_mode ) {
        for( item *it : ordered ) {
            for( const bodypart_id &bp : all_bp ) {
                if( !it->covers( bp ) ) {
                    continue;
                }
                const char *lbl = ai_visible_part_label( bp );
                if( lbl != nullptr && hit_labels.count( lbl ) != 0 ) {
                    listed.push_back( it );
                    break;
                }
            }
        }
    } else {
        listed = ordered;
    }

    out += string_format( specific_mode ? "- 命中部位穿着（共 %d 件）：\n"
                                        : "- 全部穿着（共 %d 件）：\n",
                          static_cast<int>( listed.size() ) );
    // 阈值 480 显示列（约 240 汉字）：换行压平、去颜色标记后按显示宽度截断
    //（utf8_truncate 走 cursorx 单位，中文算 2 列，直接 substr 会切坏多字节字符）。
    static const int max_desc_width = 480;
    static const int max_desc_items = 9;   // 仅 A 大范围生效；B/C 命中即给、不限额
    int desc_given = 0;
    for( item *it : listed ) {
        const std::string cond = item_condition_text( *it );
        const std::string name = remove_color_tags( it->tname( 1, bits ) ) +
                                 ( cond.empty() ? "" : "（" + cond + "）" );
        std::string desc;
        if( desc_pool.count( it ) != 0 && ( specific_mode || desc_given < max_desc_items ) ) {
            desc = remove_color_tags( it->type->description.translated() );
            std::replace( desc.begin(), desc.end(), '\n', ' ' );
            desc = trim( desc );
            if( !desc.empty() && utf8_width( desc ) > max_desc_width ) {
                desc = utf8_truncate( desc, max_desc_width ) + "…";
            }
        }
        out += "  - " + name + ( desc.empty() ? "" : "：" + desc ) + "\n";
        if( !desc.empty() ) {
            note_key( it->type );
            ++desc_given;
        }
        note_ablative( ai_append_ablative_lines( out, ai_collect_ablative_parts( it, bits ) ) );
    }
    return out;
}

// ===== 时间段游戏消息采样与过程总结日志（Batch 2B） =====
// 本段只负责「采样 + 外置文件读写」，不发起任何 LLM 请求、不接对话菜单（Batch 2C 接入）。

// 记忆/摘要文件的路径构造与日志由 ai_memory.cpp 提供（声明见 ai_util.h）。
// 复用 ai_memory_file 保证文件名清洗（Windows 非法字符替换）与同名冲突「_<NPC ID>」规则
// 与 ai_memory/<NPC>.txt、<NPC>_summary.txt 完全一致，不另维护第二套规则。

// 过程总结日志路径：默认 <stem>_journal.txt；若该文件首行明确属于另一 NPC ID，
// 回退到 <base>_<id>_journal.txt，避免同名 NPC 串档。
static std::filesystem::path ai_journal_path( npc &who )
{
    const std::filesystem::path mem = ai_memory_file( who );
    const std::string base = mem.stem().u8string();
    const std::string id_str = std::to_string( who.getID().get_value() );
    const std::filesystem::path plain = mem.parent_path() /
                                        std::filesystem::u8path( base + "_journal.txt" );
    const std::string header_tag = "# AI 过程总结日志：";
    const std::string id_tag = "（NPC ID " + id_str + "）";
    std::error_code ec;
    if( std::filesystem::exists( plain, ec ) ) {
        std::ifstream in( plain, std::ios::binary );
        std::string first;
        if( in.is_open() ) {
            std::getline( in, first );
            if( !first.empty() && first.back() == '\r' ) {
                first.pop_back();
            }
        }
        if( first.rfind( header_tag, 0 ) == 0 && first.find( id_tag ) == std::string::npos ) {
            return mem.parent_path() /
                   std::filesystem::u8path( base + "_" + id_str + "_journal.txt" );
        }
    }
    return plain;
}

// 去首尾空白（空格、制表符、CR、LF）
static std::string ai_journal_trim( const std::string &s )
{
    size_t b = 0;
    size_t e = s.size();
    while( b < e && ( s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n' ) ) {
        ++b;
    }
    while( e > b && ( s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n' ) ) {
        --e;
    }
    return s.substr( b, e - b );
}

// UTF-8 字符数（按首字节计，中文算 1；不依赖 locale）
static size_t ai_journal_char_count( const std::string &s )
{
    size_t n = 0;
    for( unsigned char c : s ) {
        if( ( c & 0xC0 ) != 0x80 ) {
            ++n;
        }
    }
    return n;
}

// 按 UTF-8 字符数截断（不切坏多字节字符）
static std::string ai_journal_truncate_chars( const std::string &s, size_t max_chars )
{
    size_t n = 0;
    for( size_t i = 0; i < s.size(); ++i ) {
        const unsigned char c = static_cast<unsigned char>( s[i] );
        if( ( c & 0xC0 ) != 0x80 ) {
            if( n == max_chars ) {
                return s.substr( 0, i );
            }
            ++n;
        }
    }
    return s;
}

// 超长截断并加省略号；max_chars 含省略号本身
static std::string ai_journal_clip( const std::string &s, size_t max_chars )
{
    if( ai_journal_char_count( s ) <= max_chars ) {
        return s;
    }
    if( max_chars == 0 ) {
        return std::string();
    }
    if( max_chars == 1 ) {
        return "…";
    }
    return ai_journal_truncate_chars( s, max_chars - 1 ) + "…";
}

// 分段的整数解析（跳过分隔符直到数字或到 end），与游标口径一致兼容半角/全角逗号并防溢出。
// 起点无数字返回 -1。
static int ai_journal_parse_int_at( const char *p, const char *&end_out )
{
    size_t i = 0;
    while( p[i] != '\0' && !( p[i] >= '0' && p[i] <= '9' ) &&
           !( p[i] == '-' && p[i + 1] >= '0' && p[i + 1] <= '9' ) &&
           !( p[i] == ',' ) &&
           !( p[i] == '\xEF' && p[i + 1] == '\xBC' && p[i + 2] == '\x8C' ) ) {
        ++i;
    }
    bool neg = false;
    if( p[i] == '-' ) {
        neg = true;
        ++i;
    }
    long long v = 0;
    bool any_digit = false;
    for( ; p[i] != '\0'; ++i ) {
        const char c = p[i];
        if( c >= '0' && c <= '9' ) {
            any_digit = true;
            v = v * 10 + ( c - '0' );
            if( v > 2147483647LL ) {
                v = 2147483647LL;
            }
        } else if( c == ',' ) {
            continue;
        } else if( c == '\xEF' && p[i + 1] == '\xBC' && p[i + 2] == '\x8C' ) {
            i += 2;
            continue;
        } else {
            break;
        }
    }
    end_out = p + i;
    if( !any_digit ) {
        return -1;
    }
    return static_cast<int>( neg ? -v : v );
}

// 从块头解析「回合 A~B」；兼容半角 ~ 与全角 ～、两侧空白与半角/全角千分位逗号。
// 解析失败保持 0。
void ai_journal_parse_header( const std::string &header, int &start_turn, int &end_turn )
{
    start_turn = 0;
    end_turn = 0;
    const std::string tag = "回合";
    const size_t pos = header.find( tag );
    if( pos == std::string::npos ) {
        return;
    }
    const char *p = header.c_str() + pos + tag.size();
    const char *end1 = nullptr;
    const int a = ai_journal_parse_int_at( p, end1 );
    if( a < 0 ) {
        return;
    }
    while( *end1 == ' ' || *end1 == '\t' ) {
        ++end1;
    }
    if( *end1 == '~' ) {
        ++end1;
    } else if( *end1 == '\xEF' && end1[1] == '\xBD' && end1[2] == '\x9E' ) {
        end1 += 3; // 全角「～」UTF-8 为 EF BD 9E
    } else {
        return;
    }
    const char *end2 = nullptr;
    const int b = ai_journal_parse_int_at( end1, end2 );
    if( b < 0 ) {
        return;
    }
    start_turn = a;
    end_turn = b;
}

// 「====」分隔行：至少 3 个 =，允许两侧空白
static bool ai_journal_is_separator( const std::string &line )
{
    size_t eq = 0;
    for( char c : line ) {
        if( c == '=' ) {
            ++eq;
        } else if( c != ' ' && c != '\t' && c != '\r' ) {
            return false;
        }
    }
    return eq >= 3;
}

// 块头行特征：[...] 且含「回合」；手改后不标准的块头不会被误当块头
static bool ai_journal_looks_like_header( const std::string &trimmed )
{
    return !trimmed.empty() && trimmed[0] == '[' && trimmed.back() == ']' &&
           trimmed.find( "回合" ) != std::string::npos;
}

std::string ai_journal_block_header( int start_turn, int end_turn )
{
    int a = std::max( 0, start_turn );
    int b = std::max( 0, end_turn );
    if( b < a ) {
        std::swap( a, b );
    }
    const time_point ta = time_point::from_turn( a );
    const time_point tb = time_point::from_turn( b );
    const std::string da = ai_calendar_date( ta );
    const std::string db = ai_calendar_date( tb );
    if( da == db ) {
        return string_format( "[%s %02d:%02d ~ %02d:%02d | 回合 %d~%d]", da,
                              hour_of_day<int>( ta ), minute_of_hour<int>( ta ),
                              hour_of_day<int>( tb ), minute_of_hour<int>( tb ), a, b );
    }
    return string_format( "[%s %02d:%02d ~ %s %02d:%02d | 回合 %d~%d]", da,
                          hour_of_day<int>( ta ), minute_of_hour<int>( ta ),
                          db, hour_of_day<int>( tb ), minute_of_hour<int>( tb ), a, b );
}

ai_journal_file ai_journal_parse_text( const std::string &text )
{
    ai_journal_file out;
    bool in_block = false;
    bool have_header = false;
    std::string header;
    std::vector<std::string> body_lines;
    const auto flush_block = [&]() {
        if( !in_block ) {
            return;
        }
        while( !body_lines.empty() && ai_journal_trim( body_lines.front() ).empty() ) {
            body_lines.erase( body_lines.begin() );
        }
        while( !body_lines.empty() && ai_journal_trim( body_lines.back() ).empty() ) {
            body_lines.pop_back();
        }
        std::string body;
        for( size_t i = 0; i < body_lines.size(); ++i ) {
            if( i > 0 ) {
                body += "\n";
            }
            body += body_lines[i];
        }
        if( !header.empty() || !body.empty() ) {
            ai_journal_entry e;
            e.header = header;
            e.body = body;
            ai_journal_parse_header( header, e.start_turn, e.end_turn );
            out.entries.push_back( std::move( e ) );
        }
        in_block = false;
        have_header = false;
        header.clear();
        body_lines.clear();
    };
    std::istringstream in( text );
    std::string line;
    while( std::getline( in, line ) ) {
        if( !line.empty() && line.back() == '\r' ) {
            line.pop_back();
        }
        const std::string t = ai_journal_trim( line );
        if( ai_journal_is_separator( line ) ) {
            flush_block();
            in_block = true;
            continue;
        }
        if( !in_block ) {
            if( t.empty() || t[0] == '#' ) {
                // 版本标记与缺口注释（# 格式版本: 1 / # gap: 回合 X~Y 未在内存窗口内）
                if( t.rfind( "# 格式版本:", 0 ) == 0 || t.rfind( "# 格式版本：", 0 ) == 0 ) {
                    const int v = ai_parse_first_int( t );
                    if( v >= 0 ) {
                        out.format_version = v;
                    }
                } else if( t.rfind( "# gap:", 0 ) == 0 || t.rfind( "# gap：", 0 ) == 0 ) {
                    out.gap_notes.push_back( t );
                }
                continue;
            }
            if( t.rfind( "上次采样回合", 0 ) == 0 ) {
                const int v = ai_parse_first_int( t );
                if( v >= 0 ) {
                    out.last_sampled_turn = v;
                }
                continue;
            }
            // 手改删掉了 ==== 分隔符：遇到块头行也直接开块，避免整段被忽略
            if( ai_journal_looks_like_header( t ) ) {
                in_block = true;
                have_header = true;
                header = t;
            }
            continue;
        }
        // 块内：仅标准块头行（[...回合...]）才开新块，避免误吞「[注]」等正文首行
        if( !t.empty() && ai_journal_looks_like_header( t ) ) {
            if( have_header ) {
                flush_block();
                in_block = true;
            }
            header = t;
            have_header = true;
            continue;
        }
        if( !have_header && t.empty() ) {
            continue;
        }
        body_lines.push_back( line );
    }
    flush_block();
    return out;
}

ai_journal_load_result ai_journal_load_ex( npc &who )
{
    ai_journal_load_result res;
    const std::filesystem::path path = ai_journal_path( who );
    std::error_code ec;
    if( !std::filesystem::exists( path, ec ) || ec ) {
        res.status = ai_journal_load_status::missing;
        return res;
    }
    std::ifstream in( path, std::ios::binary );
    if( !in.is_open() ) {
        ai_memory_log( "过程总结读取失败（可能被其他程序占用）：" + path.u8string() );
        res.status = ai_journal_load_status::io_error;
        res.error = "过程总结日志无法打开：" + path.u8string();
        return res;
    }
    const std::string text( ( std::istreambuf_iterator<char>( in ) ),
                            std::istreambuf_iterator<char>() );
    if( in.bad() ) {
        ai_memory_log( "过程总结读取失败（流错误）：" + path.u8string() );
        res.status = ai_journal_load_status::io_error;
        res.error = "过程总结日志读取流错误：" + path.u8string();
        return res;
    }
    res.status = ai_journal_load_status::ok;
    res.file = ai_journal_parse_text( text );
    return res;
}

ai_journal_file ai_journal_load( npc &who )
{
    return ai_journal_load_ex( who ).file;
}

std::string ai_journal_serialize_text( const ai_journal_file &jf, const std::string &npc_name,
                                       int npc_id )
{
    // classic locale 保证整数绝不带千分位逗号（旧版中文 locale 曾把 31,597,505 写成带逗号）
    std::ostringstream out;
    out.imbue( std::locale::classic() );
    out << "# AI 过程总结日志：" << npc_name
        << "（NPC ID " << npc_id << "）\n";
    out << "# 可直接编辑：每块以 ==== 分隔，块头为 [日期 时间 ~ 时间 | 回合 A~B]，# 开头为注释\n";
    out << "# 格式版本: 1\n";
    for( const std::string &note : jf.gap_notes ) {
        out << note << "\n";
    }
    out << "上次采样回合: " << jf.last_sampled_turn << "\n";
    for( const ai_journal_entry &e : jf.entries ) {
        out << "====\n";
        if( !e.header.empty() ) {
            out << e.header << "\n";
        }
        if( !e.body.empty() ) {
            out << e.body << "\n";
        }
    }
    return out.str();
}

// 原子重写整个日志文件（注释头 + 游标 + 各块）；写失败记入 AI 日志并返回 false。
static bool ai_journal_write( npc &who, const ai_journal_file &jf )
{
    const std::filesystem::path path = ai_journal_path( who );
    const std::string text = ai_journal_serialize_text( jf, who.get_name(),
                             who.getID().get_value() );
    const bool ok = ai_atomic_write( path, [&]( std::ofstream & out ) {
        out.imbue( std::locale::classic() );
        out << text;
    } );
    if( !ok ) {
        ai_memory_log( "过程总结写入失败：" + path.u8string() );
    }
    return ok;
}

namespace
{
// 按 start_turn 升序插入，保持 0/0 手改/旧块相对顺序；与 [a,b] 有交集的块替换。
void ai_journal_upsert_entries( std::vector<ai_journal_entry> &entries,
                                const ai_journal_entry &incoming, bool *out_replaced )
{
    const bool has_range = incoming.start_turn > 0 || incoming.end_turn > 0;
    bool replaced = false;
    std::vector<ai_journal_entry> merged;
    merged.reserve( entries.size() + 1 );
    bool inserted = !has_range;
    const int a = incoming.start_turn;
    const int b = incoming.end_turn;
    for( const ai_journal_entry &e : entries ) {
        const bool e_has_range = e.start_turn > 0 || e.end_turn > 0;
        // 有区间的旧块若与新区间的回合范围相交，则替换（合并进 incoming）
        if( has_range && e_has_range && e.start_turn <= b && e.end_turn >= a ) {
            replaced = true;
            continue;
        }
        if( !inserted && has_range && e_has_range && e.start_turn > b ) {
            merged.push_back( incoming );
            inserted = true;
        }
        merged.push_back( e );
    }
    if( !inserted ) {
        merged.push_back( incoming );
    }
    entries = std::move( merged );
    if( out_replaced != nullptr ) {
        *out_replaced = replaced;
    }
}
} // namespace

bool ai_journal_range_is_covered( const std::vector<ai_journal_entry> &entries,
                                  int min_turn, int max_turn )
{
    if( min_turn <= 0 || min_turn > max_turn ) {
        return false;
    }
    std::vector<std::pair<int, int>> spans;
    for( const ai_journal_entry &e : entries ) {
        if( e.start_turn > 0 && e.end_turn >= e.start_turn ) {
            spans.emplace_back( e.start_turn, e.end_turn );
        }
    }
    if( spans.empty() ) {
        return false;
    }
    std::sort( spans.begin(), spans.end() );
    int reach = min_turn;
    for( const auto &sp : spans ) {
        // 闭区间相邻（前块 end=200、后块 start=201）视作连续覆盖，无空档
        if( reach < 2147483647 && sp.first > reach + 1 ) {
            return false;
        }
        reach = std::max( reach, sp.second );
        if( reach >= max_turn ) {
            return true;
        }
    }
    return false;
}

std::string ai_journal_window_gap_note( int min_turn, int window_min_turn )
{
    const int gap_lo = std::max( 0, min_turn );
    if( window_min_turn <= gap_lo ) {
        return std::string();
    }
    return string_format( "# gap: 回合 %d~%d 未在内存窗口内", gap_lo, window_min_turn - 1 );
}

int ai_journal_scanned_max_turn( const std::vector<int> &turns )
{
    int m = 0;
    for( int t : turns ) {
        if( t > m ) {
            m = t;
        }
    }
    return m;
}

bool ai_journal_write_via_path( const std::filesystem::path &path,
                                const std::string &npc_name, int npc_id,
                                int new_last_sampled_turn, int start_turn, int end_turn,
                                const std::string &header, const std::string &body,
                                size_t max_entries, const std::vector<std::string> &gap_notes,
                                bool *out_replaced )
{
    if( out_replaced != nullptr ) {
        *out_replaced = false;
    }
    ai_journal_load_status status = ai_journal_load_status::missing;
    ai_journal_file jf;
    {
        std::error_code ec;
        if( !std::filesystem::exists( path, ec ) || ec ) {
            status = ai_journal_load_status::missing;
        } else {
            std::ifstream in( path, std::ios::binary );
            if( !in.is_open() ) {
                status = ai_journal_load_status::io_error;
            } else {
                const std::string text( ( std::istreambuf_iterator<char>( in ) ),
                                        std::istreambuf_iterator<char>() );
                if( in.bad() ) {
                    status = ai_journal_load_status::io_error;
                } else {
                    status = ai_journal_load_status::ok;
                    jf = ai_journal_parse_text( text );
                }
            }
        }
    }
    if( status == ai_journal_load_status::io_error ) {
        ai_memory_log( "过程总结读取失败，拒绝覆写原文件：" + path.u8string() );
        return false;
    }
    ai_file_stamp_snapshot snap;
    if( status == ai_journal_load_status::ok && !ai_file_stamp_capture( path, snap ) ) {
        ai_memory_log( "过程总结文件 stamp 捕获失败，放弃本轮落盘：" + path.u8string() );
        return false;
    }
    const std::string trimmed_body = ai_journal_trim( body );
    if( !trimmed_body.empty() ) {
        int a = std::max( 0, start_turn );
        int b = std::max( 0, end_turn );
        if( b < a ) {
            std::swap( a, b );
        }
        ai_journal_entry e;
        e.start_turn = a;
        e.end_turn = b;
        e.header = header.empty() ? ai_journal_block_header( a, b ) : ai_journal_trim( header );
        e.body = trimmed_body;
        ai_journal_upsert_entries( jf.entries, e, out_replaced );
    }
    jf.last_sampled_turn = std::max( jf.last_sampled_turn, std::max( 0, new_last_sampled_turn ) );
    if( !gap_notes.empty() ) {
        for( const std::string &note : gap_notes ) {
            if( std::find( jf.gap_notes.begin(), jf.gap_notes.end(), note ) == jf.gap_notes.end() ) {
                jf.gap_notes.push_back( note );
            }
        }
    }
    // max_entries == 0：清空全部旧块并保留游标
    if( max_entries == 0 ) {
        jf.entries.clear();
        jf.gap_notes.clear();
    } else if( jf.entries.size() > max_entries ) {
        jf.entries.erase( jf.entries.begin(),
                          jf.entries.begin() +
                          static_cast<std::ptrdiff_t>( jf.entries.size() - max_entries ) );
    }
    if( status == ai_journal_load_status::ok && !ai_file_stamp_matches( path, snap ) ) {
        ai_memory_log( "过程总结文件在读写窗口内被外部修改，放弃本轮落盘：" + path.u8string() );
        return false;
    }
    const std::string text = ai_journal_serialize_text( jf, npc_name, npc_id );
    return ai_atomic_write( path, [&]( std::ofstream & out ) {
        out.imbue( std::locale::classic() );
        out << text;
    } );
}

bool ai_journal_upsert( npc &who, int new_last_sampled_turn, int start_turn, int end_turn,
                        const std::string &header, const std::string &body, size_t max_entries,
                        const std::vector<std::string> &gap_notes, bool *out_replaced )
{
    return ai_journal_write_via_path( ai_journal_path( who ), who.get_name(),
                                      who.getID().get_value(), new_last_sampled_turn,
                                      start_turn, end_turn, header, body, max_entries,
                                      gap_notes, out_replaced );
}

bool ai_journal_append( npc &who, int new_last_sampled_turn, int start_turn, int end_turn,
                        const std::string &body, size_t max_entries,
                        const std::vector<std::string> &gap_notes )
{
    return ai_journal_upsert( who, new_last_sampled_turn, start_turn, end_turn, std::string(),
                              body, max_entries, gap_notes );
}

std::string ai_journal_recent_text( npc &who, size_t max_entries, size_t max_chars, int now_turn )
{
    if( max_entries == 0 || max_chars == 0 ) {
        return std::string();
    }
    const ai_journal_load_result lr = ai_journal_load_ex( who );
    if( lr.status != ai_journal_load_status::ok || lr.file.entries.empty() ) {
        return std::string();
    }
    const ai_journal_file &jf = lr.file;
    std::vector<std::string> picked; // 先按新→旧收集
    size_t used_chars = 0;
    for( size_t i = jf.entries.size(); i > 0 && picked.size() < max_entries; --i ) {
        const ai_journal_entry &e = jf.entries[i - 1];
        // 回档过滤：未来块隐藏；start/end 均为 0 的旧/手改块保留
        if( now_turn > 0 && ( e.start_turn > 0 || e.end_turn > 0 ) && e.start_turn > now_turn ) {
            continue;
        }
        std::string block;
        if( !e.header.empty() ) {
            block += e.header + "\n";
        }
        block += e.body;
        if( ai_journal_trim( block ).empty() ) {
            continue;
        }
        const size_t len = ai_journal_char_count( block );
        const size_t add = len + ( picked.empty() ? 0 : 2 );
        if( used_chars + add > max_chars ) {
            if( picked.empty() ) {
                picked.push_back( ai_journal_clip( block, max_chars ) );
            }
            break;
        }
        picked.push_back( std::move( block ) );
        used_chars += add;
    }
    std::reverse( picked.begin(), picked.end() );
    std::string out;
    for( size_t i = 0; i < picked.size(); ++i ) {
        if( i > 0 ) {
            out += "\n\n";
        }
        out += picked[i];
    }
    return out;
}

std::string ai_journal_proactive_excerpt( const std::string &header, const std::string &body,
        size_t max_chars )
{
    if( max_chars == 0 ) {
        return std::string();
    }
    const std::string hdr = ai_journal_trim( header );
    const size_t hdr_len = hdr.empty() ? 0 : ai_journal_char_count( hdr ) + 1; // 含换行
    if( hdr_len >= max_chars ) {
        return ai_journal_clip( hdr, max_chars );
    }
    const size_t body_budget = max_chars - hdr_len;
    std::string clipped = ai_journal_truncate_chars( body, body_budget > 1 ? body_budget - 1 : 0 );
    // 在预算内最后一个中文句末/分句标点处收尾，避免腰斩
    size_t cut = std::string::npos;
    for( size_t i = 0; i < clipped.size(); ) {
        const unsigned char c = static_cast<unsigned char>( clipped[i] );
        size_t step = 1;
        if( c >= 0xF0 ) {
            step = 4;
        } else if( c >= 0xE0 ) {
            step = 3;
        } else if( c >= 0xC0 ) {
            step = 2;
        }
        const unsigned char c1 = i + 1 < clipped.size()
                                 ? static_cast<unsigned char>( clipped[i + 1] ) : 0;
        const unsigned char c2 = i + 2 < clipped.size()
                                 ? static_cast<unsigned char>( clipped[i + 2] ) : 0;
        if( step == 3 &&
            ( ( c == 0xE3 && c1 == 0x80 && c2 == 0x82 ) ||
              ( c == 0xEF && c1 == 0xBC && c2 == 0x9B ) ||
              ( c == 0xEF && c1 == 0xBC && c2 == 0x8C ) ) ) {
            cut = i + step; // 。 ； ，
        } else if( step == 1 && ( c == '\n' || c == ';' || c == ',' ) ) {
            cut = i + 1;
        }
        i += step;
    }
    if( cut != std::string::npos && cut > 0 ) {
        clipped = clipped.substr( 0, cut );
    } else {
        clipped = ai_journal_truncate_chars( body, body_budget - 1 );
    }
    if( ai_journal_char_count( clipped ) < ai_journal_char_count( body ) ) {
        clipped += "…";
    }
    return hdr + "\n" + clipped;
}

std::string ai_journal_sanitize_and_validate( const std::string &raw,
        const std::string &finish_reason, std::string &reason )
{
    reason.clear();
    if( finish_reason == "length" ) {
        reason = "finish_reason=length（输出被截断）";
        return std::string();
    }
    std::string s = ai_journal_trim( raw );
    // 剥外层 Markdown 代码围栏（```text ... ```）与标题/无序列表前缀
    if( s.rfind( "```", 0 ) == 0 ) {
        const size_t nl = s.find( '\n' );
        if( nl != std::string::npos ) {
            s = ai_journal_trim( s.substr( nl + 1 ) );
        } else {
            s.clear();
        }
        const size_t fence = s.rfind( "```" );
        if( fence != std::string::npos ) {
            s = ai_journal_trim( s.substr( 0, fence ) );
        }
    }
    std::vector<std::string> lines;
    {
        std::istringstream in( s );
        std::string line;
        while( std::getline( in, line ) ) {
            std::string t = ai_journal_trim( line );
            // Markdown 标题行整行剔除（标题文字不是简报正文）
            if( !t.empty() && t[0] == '#' ) {
                continue;
            }
            while( t.rfind( "- ", 0 ) == 0 || t.rfind( "* ", 0 ) == 0 ) {
                t = ai_journal_trim( t.substr( 2 ) );
            }
            if( !t.empty() ) {
                lines.push_back( std::move( t ) );
            }
        }
    }
    s.clear();
    for( size_t i = 0; i < lines.size(); ++i ) {
        if( i > 0 ) {
            s += "\n";
        }
        s += lines[i];
    }
    s = ai_journal_trim( s );
    if( s.empty() ) {
        reason = "清洗后为空";
        return std::string();
    }
    const size_t chars = ai_journal_char_count( s );
    if( chars < 10 || chars > 400 ) {
        reason = string_format( "字数异常（%d，允许 10~400）", static_cast<int>( chars ) );
        return std::string();
    }
    if( chars < 100 || chars > 180 ) {
        ai_memory_log( string_format( "[过程摘要] 字数轻微偏离目标 100–180（实际 %d），正常接受",
                                      static_cast<int>( chars ) ) );
    }
    return s;
}

ai_journal_sample ai_journal_select_head_chunks( const std::vector<std::string> &lines,
        size_t max_lines, size_t max_chars )
{
    ai_journal_sample result;
    if( lines.empty() || max_lines == 0 || max_chars == 0 ) {
        result.truncated = !lines.empty();
        return result;
    }
    // 按回合分组，正序累加；超过上限时在上一回合边界截断
    std::vector<std::vector<std::string>> groups;
    std::vector<int> group_turns;
    for( const std::string &line : lines ) {
        const size_t pos = line.find( " | 回合 " );
        const int turn = pos == std::string::npos ? -1 : ai_parse_first_int( line.substr( pos ) );
        if( groups.empty() || group_turns.back() != turn ) {
            groups.emplace_back();
            group_turns.push_back( turn );
        }
        groups.back().push_back( line );
    }
    std::vector<std::string> kept;
    size_t used_chars = 0;
    for( size_t gi = 0; gi < groups.size(); ++gi ) {
        const std::vector<std::string> &grp = groups[gi];
        size_t grp_chars = 0;
        for( size_t j = 0; j < grp.size(); ++j ) {
            grp_chars += ai_journal_char_count( grp[j] ) + ( j > 0 ? 1 : 0 );
        }
        const size_t add_chars = grp_chars + ( kept.empty() ? 0 : 1 );
        if( kept.size() + grp.size() <= max_lines && used_chars + add_chars <= max_chars ) {
            for( const std::string &line : grp ) {
                kept.push_back( line );
            }
            used_chars += add_chars;
            continue;
        }
        // 兜底：单个回合自身超限（或已有内容放不下整组），则在该回合内按行取到上限
        for( const std::string &line : grp ) {
            const size_t len = ai_journal_char_count( line );
            const size_t single_add = len + ( kept.empty() ? 0 : 1 );
            if( !kept.empty() && ( kept.size() >= max_lines ||
                                  used_chars + single_add > max_chars ) ) {
                result.truncated = true;
                break;
            }
            if( kept.empty() && ( single_add > max_chars || kept.size() >= max_lines ) ) {
                kept.push_back( ai_journal_clip( line, max_chars ) );
                used_chars += ai_journal_char_count( kept.back() );
                result.truncated = true;
                break;
            }
            kept.push_back( line );
            used_chars += single_add;
        }
        if( result.truncated ) {
            break;
        }
    }
    std::string text;
    for( size_t i = 0; i < kept.size(); ++i ) {
        if( i > 0 ) {
            text += "\n";
        }
        text += kept[i];
    }
    result.formatted_text = std::move( text );
    result.kept_lines = std::move( kept );
    result.kept_count = static_cast<int>( result.kept_lines.size() );
    if( result.kept_count > 0 ) {
        result.covered_min_turn = group_turns[0];
        const std::string &last = result.kept_lines.back();
        const size_t pos = last.find( " | 回合 " );
        result.covered_max_turn = pos == std::string::npos ? -1 :
                                  ai_parse_first_int( last.substr( pos ) );
    }
    return result;
}

ai_journal_sample ai_journal_sample_metadata( const std::vector<Messages::recent_message> &all,
        int min_turn, int max_turn )
{
    ai_journal_sample result;
    bool have_window = false;
    for( const Messages::recent_message &m : all ) {
        if( m.turn < 0 ) {
            continue; // 异常时间戳不参与窗口边界
        }
        if( !have_window ) {
            result.window_min_turn = m.turn;
            result.window_max_turn = m.turn;
            have_window = true;
        } else {
            result.window_min_turn = std::min( result.window_min_turn, m.turn );
            result.window_max_turn = std::max( result.window_max_turn, m.turn );
        }
    }
    if( max_turn < 0 || max_turn < min_turn ) {
        return result;
    }
    const int lo = std::max( 0, min_turn );
    int in_range_count = 0;
    for( const Messages::recent_message &m : all ) {
        if( m.turn < 0 || m.turn < lo || m.turn > max_turn ) {
            continue;
        }
        ++in_range_count;
        result.scanned_max_turn = std::max( result.scanned_max_turn, m.turn );
    }
    result.raw_in_range_count = in_range_count;
    return result;
}

ai_journal_sample ai_sample_messages_in_range( int min_turn, int max_turn, npc &who,
        size_t max_lines, size_t max_chars )
{
    // 只读快照：recent_messages_ex(count) 取窗口尾部 min(count, messages.size()) 条。
    // 这里传 Messages::size() 拿回当前窗口全部消息，不改 messages.{cpp,h}。
    // 注意窗口本身受 MESSAGE_LIMIT 的 pop_front 裁剪：更早的消息已不在内存里。
    const std::vector<Messages::recent_message> all =
        Messages::recent_messages_ex( Messages::size() );
    ai_journal_sample result = ai_journal_sample_metadata( all, min_turn, max_turn );
    if( result.raw_in_range_count == 0 ) {
        return result;
    }
    const int lo = std::max( 0, min_turn );
    std::vector<Messages::recent_message> in_range;
    in_range.reserve( static_cast<size_t>( result.raw_in_range_count ) );
    for( const Messages::recent_message &m : all ) {
        if( m.turn < 0 || m.turn < lo || m.turn > max_turn ) {
            continue;
        }
        in_range.push_back( m );
    }
    Character &player = get_player_character();
    const std::vector<ai_cleaned_message> cleaned =
        ai_clean_recent_messages( in_range, player.get_name(), who.get_name() );

    struct sample_line {
        int first_turn = 0;
        int last_turn = 0;
        std::string text;
        int repeat = 1;
    };
    std::vector<sample_line> merged;
    for( const ai_cleaned_message &m : cleaned ) {
        if( m.text.empty() ) {
            continue;
        }
        // npc_worn_event 在这里不单列：它本身就是一条有效事件，作为普通行保留，不丢
        if( !merged.empty() && merged.back().text == m.text ) {
            ++merged.back().repeat;
            merged.back().last_turn = m.last_turn > 0 ? m.last_turn : m.turn;
            continue;
        }
        sample_line sl;
        sl.first_turn = m.turn;
        sl.last_turn = m.last_turn > 0 ? m.last_turn : m.turn;
        sl.text = m.text;
        merged.push_back( std::move( sl ) );
    }
    std::vector<std::string> lines;
    lines.reserve( merged.size() );
    for( const sample_line &sl : merged ) {
        std::string line = "- [" + ai_scene_time_label( sl.first_turn ) +
                           string_format( " | 回合 %d] ", sl.first_turn ) + sl.text;
        if( sl.repeat > 1 ) {
            line += string_format( "（连续×%d）", sl.repeat );
        }
        lines.push_back( std::move( line ) );
    }
    if( lines.empty() ) {
        return result;
    }
    // head-chunk 返回的是独立采样结果，必须把窗口/原始条数/扫描回合元数据合并回去，
    // 否则下游会把非空采样误判为「该时间段无游戏消息」。
    return ai_journal_merge_sample_metadata(
               ai_journal_select_head_chunks( lines, max_lines, max_chars ), result );
}

ai_journal_sample ai_journal_merge_sample_metadata( ai_journal_sample chunk,
        const ai_journal_sample &meta )
{
    chunk.raw_in_range_count = meta.raw_in_range_count;
    chunk.window_min_turn = meta.window_min_turn;
    chunk.window_max_turn = meta.window_max_turn;
    chunk.scanned_max_turn = meta.scanned_max_turn;
    return chunk;
}

#include "ai_proactive.h"
#include "ai_util.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <climits>
#include <cmath>
#include <ctime>
#include <deque>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "activity_type.h"
#include "ai_cfg.h"
#include "ai_context.h"
#include "ai_emotion.h"
#include "avatar.h"
#include "calendar.h"
#include "character.h"
#include "character_id.h"
#include "city.h"
#include "coordinates.h"
#include "creature.h"
#include "effect.h"
#include "event.h"
#include "event_bus.h"
#include "event_subscriber.h"
#include "filesystem.h"
#include "game.h"
#include "item.h"
#include "item_location.h"
#include "itype.h"
#include "map.h"
#include "messages.h"
#include "monster.h"
#include "mtype.h"
#include "network.h"
#include "npc.h"
#include "npc_class.h"
#include "options.h"
#include "output.h"
#include "overmap.h"
#include "overmapbuffer.h"
#include "player_activity.h"
#include "ai_portrait.h"
#include "skill.h"
#include "string_formatter.h"
#include "translations.h"
#include "type_id.h"
#include "units.h"
#include "weather.h"

namespace
{

// 选项 key 常量统一由 ai_cfg 提供（见 ai_cfg.h）
using namespace ai_cfg;

const efftype_id effect_sleep( "sleep" );

// 活动目标快照（纯值，绝不保存 item* / item_location）：
// 在 starts_activity / finished_activity 回调瞬间 targets 仍有效时抓取。
struct activity_target_info {
    bool valid = false;
    std::string name;          // targets[0].tname()，长度已截断
    std::string type_id;
    bool is_book = false;
    std::string book_skill;    // 技能名（无技能则为空）
    int book_level = 0;        // 可训练到的等级上限
    int book_req = 0;          // 阅读所需技能等级
    int book_fun = 0;          // 娱乐值
    int book_chapters = 0;     // 总章数
    int book_remaining = 0;    // 读前剩余章数（finished 回调时尚未 mark_chapter_as_read）
};

// 纯值任务快照：绝不保存 npc* 指针，读档/切换世界后靠 save_identity 校验丢弃
struct ai_proactive_task {
    network::RequestId req_id = 0;
    character_id npc_id;
    std::string npc_name;
    std::string mem_path;        // 仅用于校验身份/一致性，不写入
    std::string save_identity;
    std::string trigger_kind;
    std::string trigger_summary;
    std::string danger_hint;     // 威胁存在但未能抢占时附带的一行提示
    activity_target_info activity_target;   // activity_done 捕获的活动目标（纯值）
    time_point trigger_turn;
    bool is_urgent = false;
};

struct proactive_line {
    int turn = 0;
    std::string text;
    std::string trigger_kind;
};

struct pending_trigger {
    int turn = 0;
    std::string kind;
    std::string summary;
    std::string danger_hint;
    std::string topic_key;      // unresolved_topic 命中话题，成功后才记入重提冷却表
    activity_target_info activity_target;   // activity_done 捕获的活动目标（纯值）
    bool urgent = false;
};

struct cooldown_state {
    int last_normal_turn = -1000000;
    int last_urgent_turn = -1000000;
};

// ===== 进程内状态（随读档/退出清空，不写存档）=====
std::map<network::RequestId, ai_proactive_task> g_tasks;
std::deque<pending_trigger> g_pending;
std::map<int, std::deque<proactive_line>> g_recent;     // key = NPC ID，每 NPC 最多 3 条
std::map<int, cooldown_state> g_cooldowns;              // key = NPC ID
std::vector<std::string> g_emitted;                     // 最近输出过的精确消息原文（防回流用）
std::map<std::string, int> g_topic_last_turn;           // 已提起过的 unresolved 话题 → 回合
size_t g_topic_cursor = 0;                              // 轮询起点

bool g_subscribed = false;
std::chrono::steady_clock::time_point g_last_send_real =
    std::chrono::steady_clock::now() - std::chrono::seconds( 3600 );

int g_last_scan_turn = -1;
int g_sleep_start_turn = -1;
int g_sleep_planned_turns = 0;

// activity_done 用：character_finished_activity 触发时 u.activity 已是结束后的状态
// （空或下一本），必须在 starts_activity 时记下开始回合，finished 时按实际经过时长判断。
// 同类活动去重窗口（游戏分钟）：连续做同一活动（如连读几本书）只在首次完成时发言。
constexpr int ACTIVITY_DEDUP_MINUTES = 60;
int g_activity_start_turn = -1;
std::string g_activity_id;
int g_activity_done_turn = -1000000;
std::string g_activity_done_id;
activity_target_info g_activity_target;   // starts/finished 回调瞬间抓取的活动目标纯值
std::string g_last_threat_name;           // 最近一次威胁检测到的最近敌对生物显示名

std::set<std::string> g_last_threat_ids;
bool g_in_combat = false;
int g_combat_speech_count = 0;

bool g_weather_init = false;
std::string g_weather_cat;
int g_temp_c = 0;
bool g_night = false;

// 提示条纯值状态 + 重绘节流桶（只在 alpha/进度明显变化时触发重绘）
proactive_toast_state g_toast;
long long g_toast_last_start_ms = -1;
int g_toast_last_alpha_bucket = -1;
int g_toast_last_progress_bucket = -1;

long long proactive_now_ms()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch() ).count();
}

// 主动发言独立日志路径：与 ai_chat_logs/（对话/压缩/过程总结）分开存放，进程内复用同一文件
const std::string &proactive_log_path()
{
    static const std::string path = []() {
        const std::string dir = "ai_proactive_logs";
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

// 日志：所有数字一律 string_format，避免全局 locale 给 ofstream << int 加千分位逗号
void proactive_log( const std::string &line )
{
    std::ofstream log( proactive_log_path(), std::ios::app );
    if( log.is_open() ) {
        log << line << "\n";
    }
}

// 与「对话请求」日志一致的时间戳格式
std::string proactive_now_string()
{
    const std::chrono::system_clock::time_point now_tp = std::chrono::system_clock::now();
    const std::time_t now_tt = std::chrono::system_clock::to_time_t( now_tp );
    std::tm now_tm{};
    localtime_s( &now_tm, &now_tt );
    char now_buf[32];
    std::strftime( now_buf, sizeof( now_buf ), "%Y-%m-%d %H:%M:%S", &now_tm );
    return now_buf;
}

// 触发类型开关（每个触发器严格受对应选项控制）
bool trigger_enabled( const std::string &kind )
{
    if( kind == "wake_up" ) {
        return ai_cfg::get_bool( ai_cfg::OPT_TRIGGER_WAKE );
    }
    if( kind == "injury" ) {
        return ai_cfg::get_bool( ai_cfg::OPT_TRIGGER_INJURY );
    }
    if( kind == "threat" ) {
        return ai_cfg::get_bool( ai_cfg::OPT_TRIGGER_THREAT );
    }
    if( kind == "weather" ) {
        return ai_cfg::get_bool( ai_cfg::OPT_TRIGGER_WEATHER );
    }
    if( kind == "activity_done" ) {
        return ai_cfg::get_bool( ai_cfg::OPT_TRIGGER_ACTIVITY );
    }
    if( kind == "unresolved_topic" ) {
        return ai_cfg::get_bool( ai_cfg::OPT_TRIGGER_UNRESOLVED );
    }
    return false;
}

void push_pending( const std::string &kind, const std::string &summary, bool urgent,
                   const activity_target_info &target = activity_target_info() )
{
    if( !trigger_enabled( kind ) ) {
        return;
    }
    if( g_pending.size() >= 8 ) {
        return;
    }
    pending_trigger t;
    t.turn = to_turn<int>( calendar::turn );
    t.kind = kind;
    t.summary = summary;
    t.urgent = urgent;
    t.activity_target = target;
    g_pending.push_back( std::move( t ) );
}

activity_target_info capture_activity_target( const std::string &act_key );

// 事件订阅者：只做 O(1) 标记，绝不在事件回调里发 HTTP
class ai_proactive_subscriber : public event_subscriber
{
    public:
        void notify( const cata::event &e ) override {
            if( g == nullptr || !ai_cfg::get_bool( ai_cfg::OPT_PROACTIVE_ENABLE ) ) {
                return;
            }
            switch( e.type() ) {
                case event_type::character_falls_asleep: {
                    const character_id cid = e.get<character_id>( "character" );
                    if( cid == get_avatar().getID() ) {
                        g_sleep_start_turn = to_turn<int>( calendar::turn );
                        // duration 字段单位为秒（与 turn 1:1）
                        g_sleep_planned_turns = e.get<int>( "duration" );
                    }
                    break;
                }
                case event_type::character_wakes_up: {
                    const character_id cid = e.get<character_id>( "character" );
                    if( cid == get_avatar().getID() ) {
                        const int now_turn = to_turn<int>( calendar::turn );
                        int slept = g_sleep_start_turn >= 0 ?
                                    now_turn - g_sleep_start_turn : g_sleep_planned_turns;
                        if( slept < 0 ) {
                            slept = g_sleep_planned_turns;
                        }
                        if( slept >= to_turns<int>( 2_hours ) ) {
                            const int hrs = slept / 3600;
                            const int mins = ( slept % 3600 ) / 60;
                            push_pending( "wake_up",
                                          string_format( "玩家刚睡醒（睡了约 %d 小时 %d 分钟）",
                                                  hrs, mins ),
                                          false );
                        }
                        g_sleep_start_turn = -1;
                        g_sleep_planned_turns = 0;
                    }
                    break;
                }
                case event_type::character_takes_damage: {
                    const character_id cid = e.get<character_id>( "character" );
                    const int dmg = e.get<int>( "damage" );
                    // 明显受伤阈值：单次 >= 8 点，避免小刮痧刷屏
                    if( dmg < 8 ) {
                        break;
                    }
                    if( cid == get_avatar().getID() ) {
                        push_pending( "injury",
                                      string_format( "%s 刚受到了明显伤害（单次 %d 点）",
                                              get_player_character().get_name().c_str(), dmg ),
                                      true );
                    } else {
                        npc *ally = g->find_npc( cid );
                        if( ally != nullptr && !ally->is_dead() && ally->is_player_ally() &&
                            rl_dist( get_player_character().pos_bub(), ally->pos_bub() ) <= 30 ) {
                            push_pending( "injury",
                                          string_format( "同伴 %s 刚受到了明显伤害（单次 %d 点）",
                                                  ally->get_name().c_str(), dmg ),
                                          true );
                        }
                    }
                    break;
                }
                case event_type::character_starts_activity: {
                    // 记录 avatar 本次活动的开始回合与 id；finished 事件触发时 u.activity
                    // 已被清空或换成下一本，只有这里能拿到「刚开始这段」的准确起点。
                    const character_id cid = e.get<character_id>( "character" );
                    if( cid != get_avatar().getID() ) {
                        break;
                    }
                    const activity_id act_id = e.get<activity_id>( "activity" );
                    g_activity_start_turn = to_turn<int>( calendar::turn );
                    g_activity_id = act_id.str();
                    // 回调瞬间 targets 仍有效：抓取活动目标纯值（书籍/制造对象等）
                    g_activity_target = capture_activity_target( g_activity_id );
                    break;
                }
                case event_type::character_finished_activity: {
                    const character_id cid = e.get<character_id>( "character" );
                    if( cid != get_avatar().getID() || e.get<bool>( "canceled" ) ) {
                        break;
                    }
                    const activity_id act_id = e.get<activity_id>( "activity" );
                    const std::string act_key = act_id.str();
                    // 事件早于 actor->finish 清空 activity：此时 targets 仍有效，优先重新抓取，
                    // 失败（如读档后未触发 starts）再用 starts 时保存的纯值。
                    const activity_target_info fresh_target = capture_activity_target( act_key );
                    const activity_target_info target = fresh_target.valid ?
                                                        fresh_target : g_activity_target;
                    g_activity_target = activity_target_info();
                    const int now_turn = to_turn<int>( calendar::turn );
                    // 用 starts_activity 记录的开始回合算实际时长，不再读 end 后的 u.activity
                    const int elapsed_turns = g_activity_start_turn >= 0 ?
                                              now_turn - g_activity_start_turn : 0;
                    const int elapsed_min = elapsed_turns / 60;
                    // 清理本次起点（无论后面是否发声，避免残留污染下一次活动）
                    g_activity_start_turn = -1;
                    g_activity_id.clear();
                    // 仅持续 >= 10 游戏分钟的长活动；忽略短交互
                    if( elapsed_min < 10 ) {
                        break;
                    }
                    // 同类活动去重：连续做同一活动（如连读几本书）在窗口内只发言一次，
                    // 避免一项完成就发一条，把网关 RPM 打满导致 429。
                    if( act_key == g_activity_done_id &&
                        now_turn - g_activity_done_turn < ACTIVITY_DEDUP_MINUTES * 60 ) {
                        break;
                    }
                    std::string act_name = act_key;
                    if( !act_id.is_null() ) {
                        const std::string verb = act_id->verb().translated();
                        if( !verb.empty() ) {
                            act_name = verb;
                        }
                    }
                    const std::string player_name = get_player_character().get_name();
                    std::string summary;
                    if( act_key == "ACT_READ" && target.is_book && !target.name.empty() ) {
                        summary = string_format( "%s 刚完成阅读《%s》（约 %d 分钟）",
                                                 player_name.c_str(), target.name.c_str(), elapsed_min );
                    } else if( target.valid && !target.name.empty() && target.name != act_name ) {
                        summary = string_format( "%s 刚完成了一项持续较久的活动：%s「%s」（约 %d 分钟）",
                                                 player_name.c_str(), act_name.c_str(),
                                                 target.name.c_str(), elapsed_min );
                    } else {
                        summary = string_format( "%s 刚完成了一项持续较久的活动：%s（约 %d 分钟）",
                                                 player_name.c_str(), act_name.c_str(), elapsed_min );
                    }
                    push_pending( "activity_done", summary, false, target );
                    g_activity_done_turn = now_turn;
                    g_activity_done_id = act_key;
                    break;
                }
                default:
                    break;
            }
        }
};

ai_proactive_subscriber *g_subscriber = nullptr;

void ensure_subscribed()
{
    if( g_subscribed ) {
        return;
    }
    g_subscribed = true;
    // 故意不析构：避免静态析构顺序晚于 event_bus 造成悬空退订
    g_subscriber = new ai_proactive_subscriber();
    get_event_bus().subscribe( g_subscriber );
}

// 按字符（UTF-8 首字节）截断，用于控制主动发言 prompt 长度
std::string truncate_chars( const std::string &s, int max_chars )
{
    if( max_chars <= 0 || ai_utf8_char_count( s ) <= max_chars ) {
        return s;
    }
    int n = 0;
    size_t i = 0;
    for( ; i < s.size(); ++i ) {
        if( ( static_cast<unsigned char>( s[i] ) & 0xC0 ) != 0x80 ) {
            if( n >= max_chars ) {
                break;
            }
            ++n;
        }
    }
    return s.substr( 0, i ) + "…";
}

// 按换行边界截断：超长时先截到 max_chars 以内，再回退到最后一个完整行，避免半行截断
// （如「- [18:24] 现在正在阅…」）。整段没有任何换行时才退回普通字符截断。
std::string truncate_chars_at_line( const std::string &s, int max_chars )
{
    if( max_chars <= 0 || ai_utf8_char_count( s ) <= max_chars ) {
        return s;
    }
    // 给末尾「…」留 1 字符，保证结果（含省略号）不超过 max_chars
    const std::string cut = truncate_chars( s, max_chars - 1 );
    const size_t nl = cut.rfind( '\n' );
    if( nl != std::string::npos && nl > 0 ) {
        return cut.substr( 0, nl + 1 ) + "…";
    }
    return cut;
}

// 抓取 avatar 当前活动 targets[0] 的纯值信息；只存字符串/整数，绝不保存 item* 或 item_location。
// 仅在 starts_activity / finished_activity 回调瞬间调用（此时 activity.targets 仍有效）。
activity_target_info capture_activity_target( const std::string &act_key )
{
    activity_target_info info;
    const avatar &you = get_avatar();
    const std::vector<item_location> &targets = you.activity.targets;
    if( targets.empty() || !targets[0] ) {
        return info;
    }
    const item &it = *targets[0];
    info.valid = true;
    info.type_id = it.typeId().str();
    info.name = truncate_chars( it.tname(), 48 );
    if( act_key == "ACT_READ" && it.is_book() && it.type != nullptr && it.type->book ) {
        const islot_book &bk = *it.type->book;
        info.is_book = true;
        if( !bk.skill.is_null() ) {
            info.book_skill = bk.skill->name();
        }
        info.book_level = bk.level;
        info.book_req = bk.req;
        info.book_fun = bk.fun;
        info.book_chapters = bk.chapters;
        // finished 回调早于 actor->finish 内的 mark_chapter_as_read，此处是「读前剩余章数」
        info.book_remaining = it.get_remaining_chapters( you );
    }
    return info;
}

// 失败/解析为空时记录原始响应片段，便于排障（不含密钥）
std::string proactive_body_snippet( const std::string &body, int max_chars = 500 )
{
    return truncate_chars( body, max_chars );
}

// 把模型输出压成自然短句：换行/制表/多空格压成单空格，去首尾空白
std::string compact_reply( const std::string &raw )
{
    std::string out;
    bool last_space = true;
    for( const char c : raw ) {
        if( c == '\r' || c == '\n' || c == '\t' || c == ' ' ) {
            if( !last_space && !out.empty() ) {
                out += ' ';
                last_space = true;
            }
        } else {
            out += c;
            last_space = false;
        }
    }
    while( !out.empty() && out.back() == ' ' ) {
        out.pop_back();
    }
    return truncate_chars( out, 200 );
}

std::string weather_category( const std::string &id )
{
    std::string lower = id;
    std::transform( lower.begin(), lower.end(), lower.begin(),
                    []( unsigned char c ) {
        return static_cast<char>( std::tolower( c ) );
    } );
    if( lower.find( "snow" ) != std::string::npos ||
        lower.find( "blizzard" ) != std::string::npos ||
        lower.find( "flurry" ) != std::string::npos ||
        lower.find( "frost" ) != std::string::npos ||
        lower.find( "ice" ) != std::string::npos ) {
        return "雪";
    }
    if( lower.find( "thunder" ) != std::string::npos ||
        lower.find( "lightning" ) != std::string::npos ||
        lower.find( "storm" ) != std::string::npos ||
        lower.find( "rain" ) != std::string::npos ||
        lower.find( "drizzle" ) != std::string::npos ||
        lower.find( "shower" ) != std::string::npos ) {
        return "雨";
    }
    if( lower.find( "fog" ) != std::string::npos ||
        lower.find( "mist" ) != std::string::npos ||
        lower.find( "haze" ) != std::string::npos ||
        lower.find( "smoke" ) != std::string::npos ) {
        return "雾";
    }
    if( lower.find( "cloud" ) != std::string::npos ||
        lower.find( "overcast" ) != std::string::npos ||
        lower.find( "dark" ) != std::string::npos ) {
        return "阴";
    }
    if( lower.find( "clear" ) != std::string::npos ||
        lower.find( "sun" ) != std::string::npos ) {
        return "晴";
    }
    return id;
}

// 当前是否存在「已察觉且近距离（<=12 格）的敌对生物」；摘要只含名称与距离，不含思考正文。
// ids 非空时回填怪物类型集合，供威胁「从无到有」去重使用。
bool detect_nearby_spotted_threat( std::string &summary, std::set<std::string> *ids = nullptr,
                                   std::string *nearest_name_out = nullptr )
{
    summary.clear();
    if( nearest_name_out != nullptr ) {
        nearest_name_out->clear();
    }
    if( g == nullptr ) {
        return false;
    }
    const Character &player = get_player_character();
    const map &here = get_map();
    const std::vector<Creature *> creatures = g->get_creatures_if(
    []( const Creature & c ) {
        return c.is_monster();
    } );
    std::set<std::string> found;
    std::string nearest_name;
    int nearest_dist = INT_MAX;
    for( Creature *critter : creatures ) {
        if( critter == nullptr ||
            critter->attitude_to( player ) != Creature::Attitude::HOSTILE ) {
            continue;
        }
        const int d = rl_dist( player.pos_bub(), critter->pos_bub() );
        if( d > 12 || !player.sees( here, *critter ) ) {
            continue;
        }
        std::string id = "unknown";
        if( const monster *mon = dynamic_cast<const monster *>( critter ) ) {
            if( mon->type != nullptr ) {
                id = mon->type->id.str();
            }
        }
        found.insert( id );
        if( d < nearest_dist ) {
            nearest_dist = d;
            nearest_name = critter->get_name();
        }
    }
    if( ids != nullptr ) {
        *ids = found;
    }
    if( found.empty() ) {
        return false;
    }
    if( nearest_name_out != nullptr ) {
        *nearest_name_out = nearest_name;
    }
    summary = string_format( "附近有敌对生物：%s（约 %d 格，已察觉你们）",
                             nearest_name.c_str(), nearest_dist );
    return true;
}

// 低频扫描（约每 10 回合）：威胁/战斗状态 + 天气/气温/昼夜突变
void scan_world()
{
    if( g == nullptr ) {
        return;
    }
    const Character &player = get_player_character();

    // 1) 威胁检测：复用轻量探测函数；此前无威胁 → 新出现则触发 threat
    std::set<std::string> cur_ids;
    std::string threat_summary;
    const bool spotted = detect_nearby_spotted_threat( threat_summary, &cur_ids, &g_last_threat_name );
    bool any_combat = false;
    const std::vector<Creature *> creatures = g->get_creatures_if(
    []( const Creature & c ) {
        return c.is_monster();
    } );
    for( Creature *critter : creatures ) {
        if( critter == nullptr ||
            critter->attitude_to( player ) != Creature::Attitude::HOSTILE ) {
            continue;
        }
        if( rl_dist( player.pos_bub(), critter->pos_bub() ) <= 20 ) {
            any_combat = true;
        }
    }
    if( spotted && g_last_threat_ids.empty() ) {
        push_pending( "threat", "附近出现了强敌：" + threat_summary, true );
    }
    g_last_threat_ids = std::move( cur_ids );
    if( !any_combat ) {
        g_in_combat = false;
        g_combat_speech_count = 0;
    } else {
        g_in_combat = true;
    }

    // 2) 天气/气温/昼夜
    weather_manager &wm = get_weather();
    const std::string cat = weather_category( wm.weather_id.str() );
    const int temp_c = static_cast<int>(
                           std::lround( units::to_celsius( wm.get_temperature( player.pos_bub() ) ) ) );
    const bool night = is_night( calendar::turn );
    if( !g_weather_init ) {
        g_weather_init = true;
        g_weather_cat = cat;
        g_temp_c = temp_c;
        g_night = night;
        return;
    }
    std::string parts;
    if( cat != g_weather_cat ) {
        parts += string_format( "天气由「%s」转为「%s」",
                                g_weather_cat.c_str(), cat.c_str() );
    }
    if( std::abs( temp_c - g_temp_c ) >= 8 ) {
        if( !parts.empty() ) {
            parts += "；";
        }
        parts += string_format( "气温从 %d℃ 变为 %d℃", g_temp_c, temp_c );
    }
    if( night != g_night ) {
        if( !parts.empty() ) {
            parts += "；";
        }
        parts += night ? "天黑了（入夜）" : "天亮了";
    }
    if( !parts.empty() ) {
        push_pending( "weather", "环境突变：" + parts, false );
    }
    g_weather_cat = cat;
    g_temp_c = temp_c;
    g_night = night;
}

// 选择玩家身边最近的一个可发言同伴（活跃、存活、友方、未睡眠、同屏 30 格内）
npc *pick_npc()
{
    if( g == nullptr ) {
        return nullptr;
    }
    Character &player = get_player_character();
    npc *best = nullptr;
    int best_dist = INT_MAX;
    for( npc *guy : g->get_npcs_if( []( const npc & n ) {
    return !n.is_dead() && n.is_active() && n.is_player_ally() &&
           !n.has_effect( effect_sleep );
    } ) ) {
        if( guy == nullptr ) {
            continue;
        }
        const int d = rl_dist( player.pos_bub(), guy->pos_bub() );
        if( d <= 30 && d < best_dist ) {
            best_dist = d;
            best = guy;
        }
    }
    return best;
}

// 构造主动发言请求配置：独立配置留空回退通用；no_fallback 防止思考强度回落通用选项
bool proactive_config( network::RequestConfig &cfg )
{
    std::string url = ai_cfg::get_string( ai_cfg::OPT_PROACTIVE_API_URL );
    std::string key = ai_cfg::get_string( ai_cfg::OPT_PROACTIVE_API_KEY );
    std::string model = ai_cfg::get_string( ai_cfg::OPT_PROACTIVE_MODEL );
    if( url.empty() ) {
        url = ai_cfg::get_string( ai_cfg::OPT_API_URL );
    }
    if( key.empty() ) {
        key = ai_cfg::get_string( ai_cfg::OPT_API_KEY );
    }
    if( model.empty() ) {
        model = ai_cfg::get_string( ai_cfg::OPT_TEXT_MODEL );
    }
    if( url.empty() || model.empty() ) {
        return false;
    }
    cfg.stream = false;
    cfg.stream_include_usage = false;
    cfg.base_url = url;
    cfg.api_key = key;
    cfg.model = model;
    cfg.temperature = ai_cfg::get_float( ai_cfg::OPT_PROACTIVE_TEMPERATURE );
    cfg.no_fallback = true;
    ai_apply_thinking_mode( cfg, ai_cfg::get_int( ai_cfg::OPT_PROACTIVE_THINKING ),
                            ai_cfg::get_int( ai_cfg::OPT_PROACTIVE_EFFORT ) );
    const int mt = ai_cfg::get_int( ai_cfg::OPT_PROACTIVE_MAX_TOKENS );
    cfg.max_tokens = mt > 0 ? mt : -1;
    cfg.timeout_ms = 60000;
    return true;
}

// 裁剪版 system：只保留核心人设 + 背景 + 主动发言约束（不照搬 6.5k 自由对话大范例）
// 内置默认主动发言规则（NPC 自定义提示词为空时使用）
const std::string &default_proactive_prompt_text()
{
    static const std::string def =
        "# 主动发言规则（务必遵守）\n"
        "- 你是主动开口搭话或低声吐槽，只输出 1 句自然短台词（可带 1 个极简括号神态），30~60 字以内。\n"
        "- 不要提问查户口；不要输出思考过程；不要编造未提供的数据；不要复述系统提示。\n"
        "- 事实只取下方数据里出现的内容；没有记录就是没有，不要用现实常识补全。\n";
    return def;
}

// 立绘表情提示词段：与自由对话同一份精简指令；仅模式=1 且该 NPC 有标签时注入。
static std::string proactive_expression_prompt_section( const npc &who )
{
#if defined( TILES )
    if( ai_cfg::get_int( ai_cfg::OPT_PORTRAIT_DRIVE_MODE ) != 1 ) {
        return std::string();
    }
    const std::string portrait_key = who.ai.portrait_id.empty()
                                     ? who.get_name() : who.ai.portrait_id;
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
#else
    ( void )who;
    return std::string();
#endif
}

std::string build_system_prompt( npc &who )
{
    const std::string npc_name = who.get_name();
    const std::string player_name = get_player_character().get_name();
    std::string sys;
    sys += "# 你是谁\n";
    sys += "- 你是 " + npc_name + "，正与 " + player_name + " 结伴行动。\n";
    // 自定义主动发言提示词：整段替换内置规则；空则用默认（与自由对话提示词同一编辑范式）
    if( !who.ai.ai_proactive_prompt.empty() ) {
        sys += who.ai.ai_proactive_prompt + "\n";
    } else {
        sys += default_proactive_prompt_text();
    }
    sys += "- 始终以 " + npc_name + " 的身份、性格与对 " + player_name +
           " 的态度说话，使用简体中文。\n";

    std::string persona;
    if( !who.ai.ai_free_chat_prompt.empty() ) {
        persona = who.ai.ai_free_chat_prompt;
    } else if( !ai_is_default_polish_template( who.ai.ai_prompt ) ) {
        persona = who.ai.ai_prompt;
    }
    if( !persona.empty() ) {
        // 只取核心人设与禁区：超长时按字符截断，不把十几段大范例全部塞进来
        sys += "\n# 人物设定（核心，务必遵循）\n" + truncate_chars( persona, 900 ) + "\n";
    }
    // 有玩家自定义人设时不再拼原版职业背景，避免两套身份设定冲突
    if( !ai_npc_has_custom_persona( who ) && who.myclass.is_valid() ) {
        const std::string cls_id = who.myclass.str();
        if( cls_id != "NC_NONE" && cls_id != "NC_NONE_HARDENED" ) {
            const std::string job_desc = who.myclass->get_job_description();
            if( !job_desc.empty() ) {
                sys += "\n# 你的背景\n- " + job_desc + "\n";
            }
        }
    }
    sys += proactive_expression_prompt_section( who );
    // 固定不变的「你的任务」句放 system 末尾：每次请求逐字节一致，可命中前缀缓存；
    // 若留在 dynamic 里，动态段每次都在变，无法稳定缓存。
    sys += "\n# 你的任务\n- 请以 " + npc_name +
           " 的身份，针对此刻的情境主动说一句简短自然的话，只输出台词本身。\n";
    return sys;
}

// ===== 此刻线索（主动发言精准信息注入）=====
// 只传窄词或精确对象名给 lookup_*，绝不把整段近期见闻喂进去（防单字命中 Token 暴涨）。

// 取 text 中 marker 所在行的 marker 之后部分（到行尾），并去首尾空白
std::string extract_after_marker( const std::string &text, const std::string &marker )
{
    const size_t pos = text.find( marker );
    if( pos == std::string::npos ) {
        return std::string();
    }
    const size_t start = pos + marker.size();
    const size_t nl = text.find( '\n', start );
    std::string line = text.substr( start, nl == std::string::npos ? std::string::npos : nl - start );
    // 去首尾空白（仅 ASCII 空格/制表）
    const size_t first = line.find_first_not_of( " \t\r" );
    if( first == std::string::npos ) {
        return std::string();
    }
    const size_t last = line.find_last_not_of( " \t\r" );
    return line.substr( first, last - first + 1 );
}

// 地图备注可带「符号:颜色;正文」或「符号:正文」前缀，剥掉前缀只留正文
std::string strip_note_prefix( const std::string &note )
{
    size_t start = 0;
    size_t pos = 0;
    for( int fields = 0; fields < 2; ++fields ) {
        const size_t tok_end = note.find_first_of( " :;", pos );
        if( tok_end == std::string::npos ) {
            break;
        }
        const char delim = note[tok_end];
        if( delim != ':' && delim != ';' ) {
            break;
        }
        if( tok_end - pos > 12 ) {
            break;   // 前缀 token 过长，视为正文
        }
        start = tok_end + 1;
        pos = tok_end + 1;
    }
    return note.substr( start );
}

// 近 within_turns 游戏回合内是否有玩家吃/喝记录
bool has_recent_eat_drink( int within_turns )
{
    const int now_turn = to_turn<int>( calendar::turn );
    const std::vector<Messages::recent_message> recent =
        Messages::recent_messages_ex( static_cast<size_t>( ai_cfg::get_int( ai_cfg::OPT_RECENT_MESSAGES ) ) );
    for( const Messages::recent_message &m : recent ) {
        if( now_turn - m.turn > within_turns ) {
            continue;
        }
        if( m.text.find( "吃下" ) != std::string::npos ||
            m.text.find( "喝下" ) != std::string::npos ||
            m.text.find( "喝了一口" ) != std::string::npos ) {
            return true;
        }
    }
    return false;
}

struct clue_candidate {
    std::string category;
    std::string line;
};

// 组装 # 此刻线索：整段硬上限 <= 450 字符（含标题），空则整段省略；cats_out 记录启用类别
std::string build_clue_section( const std::vector<clue_candidate> &items, std::string &cats_out )
{
    static const std::string header = "# 此刻线索\n";
    const int max_chars = 450;
    std::string body;
    int used = ai_utf8_char_count( header );
    for( const clue_candidate &c : items ) {
        if( c.line.empty() ) {
            continue;
        }
        const int remaining = max_chars - used;
        if( remaining < 4 ) {
            break;
        }
        std::string line = c.line;
        const int line_chars = ai_utf8_char_count( line );
        // "- " + line + "\n" 共 3 个字符开销
        if( line_chars > remaining - 3 ) {
            const int keep = remaining - 4;
            if( keep <= 0 ) {
                break;
            }
            line = truncate_chars( line, keep );   // truncate_chars 会追加 "…"
        }
        body += "- " + line + "\n";
        used += 3 + ai_utf8_char_count( line );
        if( !cats_out.empty() ) {
            cats_out += ",";
        }
        cats_out += c.category;
    }
    if( body.empty() ) {
        return std::string();
    }
    return header + body;
}

// 按触发情境按需填充五类线索（书籍 / 食品 / 物资 / 怪物 / 位置）
std::string build_current_clues( npc &who, const ai_proactive_task &task,
                                 const std::string &snap, std::string &cats_out )
{
    ( void )who;
    Character &player = get_player_character();
    const std::string player_name = player.get_name();
    std::vector<clue_candidate> items;

    // 1) 书籍：activity_done 且捕获到阅读目标
    if( task.trigger_kind == "activity_done" && task.activity_target.is_book &&
        !task.activity_target.name.empty() ) {
        const activity_target_info &t = task.activity_target;
        std::string line = "阅读书籍：《" + t.name + "》";
        if( !t.book_skill.empty() ) {
            line += "｜技能 " + t.book_skill +
                    string_format( "（等级 %d→%d）", t.book_req, t.book_level );
        }
        if( t.book_fun != 0 ) {
            line += string_format( "｜娱乐 %d", t.book_fun );
        }
        if( t.book_chapters > 0 ) {
            line += string_format( "｜共 %d 章（读前剩余 %d 章）",
                                   t.book_chapters, t.book_remaining );
        }
        items.push_back( { "书籍", truncate_chars( line, 90 ) } );
    }

    // 2) 食品：触发摘要含吃/喝/料理，或近 30 分钟内有吃/喝记录
    {
        bool food_wanted = false;
        for( const std::string &kw : { "吃", "喝", "料理", "烹饪", "饭", "餐" } ) {
            if( task.trigger_summary.find( kw ) != std::string::npos ) {
                food_wanted = true;
                break;
            }
        }
        if( !food_wanted ) {
            food_wanted = has_recent_eat_drink( to_turns<int>( 30_minutes ) );
        }
        if( food_wanted ) {
            // with_desc 必须为 false：只取名称+状态标签，不展开描述
            const std::string eaten = lookup_eaten_details( "吃", player, player_name, false );
            std::string line = extract_after_marker( eaten, "- " );
            if( !line.empty() ) {
                // 最多保留最近 2 样（按「、」分隔）
                std::vector<std::string> parts;
                size_t start = 0;
                while( start <= line.size() && parts.size() < 2 ) {
                    const size_t sep = line.find( "、", start );
                    parts.push_back( line.substr(
                                         start, sep == std::string::npos ? std::string::npos : sep - start ) );
                    if( sep == std::string::npos ) {
                        break;
                    }
                    start = sep + std::string( "、" ).size();
                }
                std::string joined;
                for( const std::string &p : parts ) {
                    if( !joined.empty() ) {
                        joined += "、";
                    }
                    joined += p;
                }
                items.push_back( { "食品", truncate_chars( "最近吃过：" + joined, 100 ) } );
            }
        }
    }

    // 3) 物资：近期见闻含拾取/放进，或非阅读类 activity_done（制作/拆解/搜刮等）
    {
        bool carry_wanted = task.trigger_kind == "activity_done" && !task.activity_target.is_book;
        if( !carry_wanted ) {
            for( const std::string &kw : { "拾取", "放进", "拿起", "放入", "捡起", "装进" } ) {
                if( task.trigger_summary.find( kw ) != std::string::npos ||
                    snap.find( kw ) != std::string::npos ) {
                    carry_wanted = true;
                    break;
                }
            }
        }
        if( carry_wanted ) {
            // with_desc 必须为 false：只取单行精简随身物品摘要
            const std::string carried = lookup_carry_details( "带了", player, player_name, false );
            const std::string line = extract_after_marker( carried, "- 全部随身物品：" );
            if( !line.empty() ) {
                items.push_back( { "物资", truncate_chars( "随身物品：" + line, 100 ) } );
            }
        }
    }

    // 4) 怪物：仅 threat 触发或存在眼前危险提示时，用精确怪物显示名查百科
    if( task.trigger_kind == "threat" || !task.danger_hint.empty() ) {
        std::string threat_summary;
        std::string nearest;
        detect_nearby_spotted_threat( threat_summary, nullptr, &nearest );
        if( nearest.empty() ) {
            nearest = g_last_threat_name;
        }
        if( !nearest.empty() ) {
            const std::string facts = lookup_game_facts( nearest );
            const std::string line = extract_after_marker( facts, "- " );
            if( !line.empty() ) {
                items.push_back( { "怪物", truncate_chars( "怪物：" + line, 140 ) } );
            }
        }
    }

    // 5) 位置：最近已知城镇 + 附近 1~2 条地图备注（closest_known_city 不剧透未探索城镇）
    {
        const tripoint_abs_omt omt = coords::project_to<coords::omt>( player.pos_abs() );
        const tripoint_abs_sm loc_sm = coords::project_to<coords::sm>( player.pos_abs() );
        const city_reference cref = overmap_buffer.closest_known_city( loc_sm );
        std::string line;
        if( cref && cref.city != nullptr && !cref.city->name.empty() ) {
            line = "已知地标：最近已知城镇 " + cref.city->name;
        }
        std::vector<std::pair<int, std::string>> notes;
        for( const auto &n : overmap_buffer.get_all_notes( omt.z() ) ) {
            const int d = std::abs( n.first.x() - omt.x() ) + std::abs( n.first.y() - omt.y() );
            if( d <= 40 ) {
                notes.emplace_back( d, n.second );
            }
        }
        std::sort( notes.begin(), notes.end(),
        []( const std::pair<int, std::string> &a, const std::pair<int, std::string> &b ) {
            return a.first < b.first;
        } );
        std::string note_text;
        for( size_t i = 0; i < notes.size() && i < 2; ++i ) {
            // 先去颜色标签再剥前缀/截断：否则截断可能把 </color> 切成半截标签漏进 prompt
            std::string cleaned = remove_color_tags( notes[i].second );
            cleaned = strip_note_prefix( cleaned );
            const size_t first = cleaned.find_first_not_of( " \t\r" );
            if( first == std::string::npos ) {
                continue;
            }
            cleaned = cleaned.substr( first );
            // 跳过系统自动生成的「自动标记：」笔记，优先展示玩家手写备注
            if( cleaned.rfind( "自动标记：", 0 ) == 0 ) {
                continue;
            }
            cleaned = truncate_chars( cleaned, 20 );
            if( !note_text.empty() ) {
                note_text += "、";
            }
            note_text += cleaned;
        }
        if( !note_text.empty() ) {
            if( !line.empty() ) {
                line += "；";
            }
            line += "附近备注：" + note_text;
        }
        if( !line.empty() ) {
            items.push_back( { "位置", truncate_chars( line, 90 ) } );
        }
    }

    return build_clue_section( items, cats_out );
}

// 动态段：按「慢变在前 → 中频居中 → 每轮动态在后」重排，最大化前缀缓存命中：
// 摘要兜底 → 场景快照（按换行边界截断 <= 1600）→ 此刻线索（独立预算 <= 450）→ 近期表情记录 → 当前触发事件（最末）
// 只读场景快照（update_baseline=false，不改 ai_last_* 基线）
std::string build_dynamic_prompt( npc &who, const ai_proactive_task &task,
                                  std::string *clue_cats_out = nullptr, int *clue_bytes_out = nullptr )
{
    const int now_turn = to_turn<int>( calendar::turn );
    const ai_journal_load_result jlr = ai_journal_load_ex( who );
    // 1) 摘要兜底：covered 推进后更早的即时消息会被过滤，近期见闻可能稀疏，
    // 补最多 <= 300 字符的近期过程总结（保留完整块头，正文按中文标点收尾，避免腰斩）
    // journal_recent 为空（0 条）时 covered 保持 0，确保 # 近期见闻 不被误隐藏。
    std::string recent_note;
    if( jlr.status == ai_journal_load_status::ok && !jlr.file.entries.empty() ) {
        for( size_t i = jlr.file.entries.size(); i > 0; --i ) {
            const ai_journal_entry &e = jlr.file.entries[i - 1];
            // 回档过滤：未来块隐藏；0/0 旧/手改块保留
            if( now_turn > 0 && ( e.start_turn > 0 || e.end_turn > 0 ) && e.start_turn > now_turn ) {
                continue;
            }
            if( e.start_turn > 0 && e.end_turn > now_turn ) {
                continue;
            }
            if( !e.header.empty() || !e.body.empty() ) {
                recent_note = ai_journal_proactive_excerpt( e.header, e.body, 300 );
                break;
            }
        }
    }
    int covered = 0;
    if( !recent_note.empty() && jlr.status == ai_journal_load_status::ok ) {
        const int last_sampled = jlr.file.last_sampled_turn;
        bool has_valid_covered = false;
        for( const ai_journal_entry &e : jlr.file.entries ) {
            if( ( e.start_turn > 0 || e.end_turn > 0 ) && e.end_turn > 0 &&
                    e.end_turn <= now_turn ) {
                has_valid_covered = true;
                break;
            }
        }
        if( last_sampled > 0 && ( has_valid_covered || last_sampled <= now_turn ) ) {
            covered = std::min( last_sampled, now_turn );
        }
    }
    // 2) 场景快照：按换行边界独立截断至 <= 1600 字符，避免半行截断
    std::string snap = build_scene_snapshot( who, "", covered, false );
    snap = truncate_chars_at_line( snap, 1600 );

    // 线索关键词检索仍把摘要兜底并入搜索文本（与上一版行为一致），但 prompt 里的先后顺序独立
    std::string clue_search_text = snap;
    if( !recent_note.empty() ) {
        clue_search_text += "\n" + recent_note;
    }
    std::string clue_cats;
    const std::string clues = build_current_clues( who, task, clue_search_text, clue_cats );
    if( clue_cats_out != nullptr ) {
        *clue_cats_out = clue_cats;
    }
    if( clue_bytes_out != nullptr ) {
        *clue_bytes_out = static_cast<int>( clues.size() );
    }

    std::string dyn;
    if( !recent_note.empty() ) {
        dyn += recent_note;
        dyn += "\n";
    }
    dyn += snap;
    // 3) 此刻线索独立分段、独立预算（<= 450 字符），拼在截断后的 snapshot 之后，绝不被砍掉
    if( !clues.empty() ) {
        dyn += "\n";
        dyn += clues;
    }
    // 3.5) 近期表情记录：放在触发事件之前，既贴近本轮决策又不挤占「触发事件紧贴 user」的位置
    dyn += ai_expression_history_section( who );
    // 4) 当前触发事件放在最末，紧贴 [user]，让模型注意力落在本轮变化上
    dyn += "\n# 当前触发事件\n- " + task.trigger_summary + "\n";
    if( !task.danger_hint.empty() ) {
        dyn += "[眼前危险提示] " + task.danger_hint + "（请优先顾及当前危险）\n";
    }
    // 情绪状态属于每轮可能变化的动态信息，追加在动态段末尾，不进静态 system_prompt
    if( ai_cfg::get_bool( ai_cfg::OPT_EMOTION_ENABLED ) ) {
        const ai_emotion_load_result elr = ai_emotion_load_via_path( ai_emotion_path( who ) );
        if( elr.status == ai_emotion_load_status::ok ) {
            const std::string emo_sec = ai_emotion_format_prompt_section(
                elr.state, who.op_of_u, who.personality, now_turn, true );
            if( !emo_sec.empty() ) {
                dyn += "\n" + emo_sec;
            }
        }
    }
    return dyn;
}

void remember_line( int npc_id, const std::string &kind, const std::string &text )
{
    std::deque<proactive_line> &dq = g_recent[npc_id];
    proactive_line l;
    l.turn = to_turn<int>( calendar::turn );
    l.text = text;
    l.trigger_kind = kind;
    dq.push_back( std::move( l ) );
    while( dq.size() > 3 ) {
        dq.pop_front();
    }
}

void purge_recent( int now_turn )
{
    const int expire = to_turns<int>( 30_minutes );
    for( auto it = g_recent.begin(); it != g_recent.end(); ) {
        std::deque<proactive_line> &dq = it->second;
        while( !dq.empty() && now_turn - dq.front().turn > expire ) {
            dq.pop_front();
        }
        if( dq.empty() ) {
            it = g_recent.erase( it );
        } else {
            ++it;
        }
    }
}

void purge_pending( int now_turn )
{
    const int expire = to_turns<int>( 30_minutes );
    while( !g_pending.empty() && now_turn - g_pending.front().turn > expire ) {
        g_pending.pop_front();
    }
}

void remember_emitted( const std::string &full )
{
    g_emitted.push_back( full );
    while( g_emitted.size() > 32 ) {
        g_emitted.erase( g_emitted.begin() );
    }
}

bool start_proactive( const pending_trigger &trig )
{
    npc *who = pick_npc();
    if( who == nullptr ) {
        return false;
    }
    const int npc_id = who->getID().get_value();
    const int now_turn = to_turn<int>( calendar::turn );

    // 双冷却：紧急/普通各算各的（按 NPC 记）
    cooldown_state &cd = g_cooldowns[npc_id];
    if( trig.urgent ) {
        const int cd_min = std::max( 0, ai_cfg::get_int( ai_cfg::OPT_CD_URGENT ) );
        const int cd_turns = to_turns<int>( time_duration::from_minutes( cd_min ) );
        if( now_turn - cd.last_urgent_turn < cd_turns ) {
            return false;
        }
    } else {
        const int cd_min = std::max( 0, ai_cfg::get_int( ai_cfg::OPT_CD_NORMAL ) );
        const int cd_turns = to_turns<int>( time_duration::from_minutes( cd_min ) );
        if( now_turn - cd.last_normal_turn < cd_turns ) {
            return false;
        }
    }

    network::RequestConfig cfg;
    if( !proactive_config( cfg ) ) {
        proactive_log( string_format( "[主动] 未配置（缺少 API 地址或模型名），跳过 触发=%s",
                                      trig.kind.c_str() ) );
        return false;
    }

    ai_proactive_task task;
    task.npc_id = who->getID();
    task.npc_name = who->get_name();
    task.mem_path = ai_memory_file_u8( *who );
    task.save_identity = ai_current_save_identity();
    task.trigger_kind = trig.kind;
    task.trigger_summary = trig.summary;
    task.danger_hint = trig.danger_hint;
    task.activity_target = trig.activity_target;
    task.trigger_turn = time_point::from_turn( trig.turn );
    task.is_urgent = trig.urgent;

    const std::string sys = build_system_prompt( *who );
    std::string clue_cats;
    int clue_bytes = 0;
    const std::string dyn = build_dynamic_prompt( *who, task, &clue_cats, &clue_bytes );
    std::vector<std::pair<std::string, std::string>> hist;
    hist.push_back( { "system", dyn } );
    const std::string user = "（此刻轮到你主动开口，请只输出一句台词）";
    // 与「对话请求」日志同构：记录本次实际发送的触发、API/模型、system/dynamic/user，信息透明（不含密钥）
    {
        std::string block = "\n==================== 主动发言请求 " +
                            proactive_now_string() + " ====================\n";
        block += string_format( "[触发] %s | 紧急=%s | NPC=%s | 冷却类=%s\n",
                                trig.kind.c_str(),
                                trig.urgent ? "是" : "否",
                                task.npc_name.c_str(),
                                trig.urgent ? "紧急" : "普通" );
        block += "[触发摘要] " + trig.summary + "\n";
        block += string_format( "[线索] 字节=%d | 启用=%s\n",
                                clue_bytes, clue_cats.empty() ? "无" : clue_cats.c_str() );
        block += "[API] " + cfg.base_url + " | [model] " + cfg.model + "\n";
        // 明确本轮实际发出的思考字段：mode=3 时 thinking.type 为「未发送」，enable_thinking 为 false
        {
            const int mode = ai_cfg::get_int( ai_cfg::OPT_PROACTIVE_THINKING );
            const char *think_type = cfg.disable_thinking ? "disabled" :
                                     ( cfg.enable_thinking ? "enabled" : "未发送" );
            const char *enable_think = cfg.enable_thinking_param == 0 ? "false" :
                                       ( cfg.enable_thinking_param == 1 ? "true" : "未发送" );
            const char *effort = cfg.reasoning_effort == 0 ? "未发送" :
                                 ( cfg.reasoning_effort == 1 ? "low" :
                                   ( cfg.reasoning_effort == 2 ? "medium" : "high" ) );
            block += string_format( "[思考参数] mode=%d → thinking.type=%s, enable_thinking=%s, reasoning_effort=%s\n",
                                    mode, think_type, enable_think, effort );
        }
        block += "[system]\n" + sys + "\n";
        block += "[dynamic]\n" + dyn + "\n";
        block += "[user] " + user;
        proactive_log( block );
    }
    task.req_id = network::start_pollinations_request( sys, hist, user, cfg );
    if( task.req_id == 0 ) {
        proactive_log( string_format( "[主动失败] 请求创建失败 触发=%s NPC=%s",
                                      trig.kind.c_str(), task.npc_name.c_str() ) );
        return false;
    }
    g_tasks[task.req_id] = task;
    // 待办话题只在真正发出请求后才记入重提冷却表，避免冷却失败白耗一次机会
    if( !trig.topic_key.empty() ) {
        g_topic_last_turn[trig.topic_key] = now_turn;
    }
    if( trig.urgent ) {
        cd.last_urgent_turn = now_turn;
    } else {
        cd.last_normal_turn = now_turn;
    }
    g_last_send_real = std::chrono::steady_clock::now();
    if( g_in_combat ) {
        ++g_combat_speech_count;
    }
    proactive_log( string_format( "[主动] 已提交 触发=%s NPC=%s 紧急=%s 冷却类=%s",
                                  trig.kind.c_str(), task.npc_name.c_str(),
                                  trig.urgent ? "是" : "否",
                                  trig.urgent ? "紧急" : "普通" ) );
    return true;
}

} // namespace

// ===== 对外接口 =====

// 紧急冷却是否可用：用于判断威胁抢占是否会浪费这次发射机会
bool urgent_cooldown_ready( int npc_id )
{
    const int cd_min = std::max( 0, ai_cfg::get_int( ai_cfg::OPT_CD_URGENT ) );
    const int cd_turns = to_turns<int>( time_duration::from_minutes( cd_min ) );
    const auto it = g_cooldowns.find( npc_id );
    const int last = it == g_cooldowns.end() ? -1000000 : it->second.last_urgent_turn;
    return to_turn<int>( calendar::turn ) - last >= cd_turns;
}

// 从长期摘要的 unresolved 段里轮询挑一个可提起的话题（无摘要/无未了事项时安静返回）
void maybe_push_unresolved_topic()
{
    if( !trigger_enabled( "unresolved_topic" ) ) {
        return;
    }
    npc *who = pick_npc();
    if( who == nullptr ) {
        return;
    }
    const int now_turn = to_turn<int>( calendar::turn );
    const int silent_min = std::max( 0, ai_cfg::get_int( ai_cfg::OPT_UNRESOLVED_SILENT ) );
    const int silent_turns = to_turns<int>( time_duration::from_minutes( silent_min ) );
    // ai_last_scene_turn 由正式对话推进，主动发言的快照传 false 不会动它
    if( who->ai.ai_last_scene_turn >= 0 && now_turn - who->ai.ai_last_scene_turn < silent_turns ) {
        return;
    }
    const std::vector<std::string> topics = ai_proactive_unresolved_topics( *who );
    if( topics.empty() ) {
        return;
    }
    const int repeat_hours = std::max( 0, ai_cfg::get_int( ai_cfg::OPT_UNRESOLVED_REPEAT ) );
    const int repeat_turns = to_turns<int>( time_duration::from_hours( repeat_hours ) );
    for( size_t i = 0; i < topics.size(); ++i ) {
        const size_t idx = ( g_topic_cursor + i ) % topics.size();
        const std::string &topic = topics[idx];
        const auto it = g_topic_last_turn.find( topic );
        if( it != g_topic_last_turn.end() && now_turn - it->second < repeat_turns ) {
            continue;
        }
        g_topic_cursor = ( idx + 1 ) % topics.size();
        pending_trigger t;
        t.turn = now_turn;
        t.kind = "unresolved_topic";
        t.summary = string_format( "闲暇时刻：你突然想起你们之前提到过但还没办的一件事——「%s」",
                                   topic.c_str() );
        t.topic_key = topic;
        g_pending.push_back( std::move( t ) );
        return;
    }
}

void ai_proactive_on_turn()
{
    // O(1) 早退：总开关关闭
    if( !ai_cfg::get_bool( ai_cfg::OPT_PROACTIVE_ENABLE ) ) {
        return;
    }
    ensure_subscribed();
    if( g == nullptr || !g_tasks.empty() ) {
        return;
    }
    avatar &you = get_avatar();
    // 睡眠 / 长活动硬性静默：不发请求，仅由事件订阅者保留待处理标记
    if( you.has_effect( effect_sleep ) || !you.activity.is_null() ) {
        return;
    }
    // 全局现实时间防抖
    const int min_interval = std::max( 0, ai_cfg::get_int( ai_cfg::OPT_MIN_INTERVAL ) );
    if( std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - g_last_send_real ).count() < min_interval ) {
        return;
    }

    const int now_turn = to_turn<int>( calendar::turn );
    purge_recent( now_turn );
    purge_pending( now_turn );

    // 低频扫描威胁与天气（约每 10 回合一次）
    if( g_last_scan_turn < 0 || now_turn - g_last_scan_turn >= 10 ) {
        g_last_scan_turn = now_turn;
        scan_world();
    }

    // 战斗中每场上限（0 = 完全静默）
    if( g_in_combat ) {
        const int limit = ai_cfg::get_int( ai_cfg::OPT_COMBAT_LIMIT );
        if( limit <= 0 || g_combat_speech_count >= limit ) {
            return;
        }
    }

    // 威胁优先：非紧急触发发射前先看眼前危险；有威胁时绝不新起未决话题闲聊
    std::string threat_summary;
    const bool threat_now = detect_nearby_spotted_threat( threat_summary, nullptr, &g_last_threat_name );
    if( g_pending.empty() && !threat_now ) {
        maybe_push_unresolved_topic();
    }
    if( g_pending.empty() ) {
        return;
    }
    pending_trigger trig = g_pending.front();
    g_pending.pop_front();
    if( !trigger_enabled( trig.kind ) ) {
        return;
    }
    if( !trig.urgent && threat_now ) {
        npc *speaker = pick_npc();
        const bool can_preempt = speaker != nullptr && trigger_enabled( "threat" ) &&
                                 urgent_cooldown_ready( speaker->getID().get_value() );
        if( can_preempt ) {
            proactive_log( string_format( "[主动] 威胁抢占：原触发=%s → threat",
                                          trig.kind.c_str() ) );
            trig.kind = "threat";
            trig.summary = "附近出现了强敌：" + threat_summary;
            trig.urgent = true;
            trig.danger_hint.clear();
            trig.topic_key.clear();
            trig.activity_target = activity_target_info();
        } else if( trig.kind == "unresolved_topic" ) {
            // 怪物盯着时绝不聊给狗起名这类未办小事
            proactive_log( "[主动] 威胁下硬性放弃未决话题闲聊" );
            return;
        } else {
            // 其他低优事件允许发出，但必须把眼前危险写进 prompt
            trig.danger_hint = threat_summary;
        }
    }
    start_proactive( trig );
}

void ai_proactive_poll()
{
    if( g_tasks.empty() ) {
        return;
    }
    for( auto it = g_tasks.begin(); it != g_tasks.end(); ) {
        ai_proactive_task &task = it->second;
        const network::RequestStatus st = network::get_status( task.req_id );
        if( st != network::RequestStatus::Completed && st != network::RequestStatus::Failed ) {
            ++it;
            continue;
        }
        const network::RequestResult res = network::get_result( task.req_id );
        if( !ai_save_identity_matches( task.save_identity ) ) {
            proactive_log( string_format(
                               "[主动失败] 丢弃过期结果（存档已切换或退出） 触发=%s NPC=%s %s",
                               task.trigger_kind.c_str(), task.npc_name.c_str(),
                               ai_elapsed_text( res.elapsed_ms ).c_str() ) );
            network::release_request( task.req_id );
            it = g_tasks.erase( it );
            continue;
        }
        npc *who = g != nullptr ? g->find_npc( task.npc_id ) : nullptr;
        const bool valid = who != nullptr && !who->is_dead() && who->is_active() &&
                           who->is_player_ally() &&
                           ai_memory_file_u8( *who ) == task.mem_path;
        if( !valid ) {
            proactive_log( string_format(
                               "[主动失败] NPC 不可用或身份不一致 触发=%s NPC=%s [http %d] %s",
                               task.trigger_kind.c_str(), task.npc_name.c_str(),
                               res.http_code, ai_elapsed_text( res.elapsed_ms ).c_str() ) );
            network::release_request( task.req_id );
            it = g_tasks.erase( it );
            continue;
        }
        if( st != network::RequestStatus::Completed || res.http_code != 200 ) {
            proactive_log( string_format(
                               "[主动失败] 触发=%s NPC=%s [http %d] 请求失败 %s：%s",
                               task.trigger_kind.c_str(), task.npc_name.c_str(),
                               res.http_code, ai_elapsed_text( res.elapsed_ms ).c_str(),
                               res.error_message.empty() ? "无" : res.error_message.c_str() ) );
            if( !res.response_body.empty() ) {
                proactive_log( "[主动失败] 原始响应：" +
                               proactive_body_snippet( res.response_body ) );
            }
            network::release_request( task.req_id );
            it = g_tasks.erase( it );
            continue;
        }
        int p_tok = 0;
        int c_tok = 0;
        int hit_tok = -1;
        int miss_tok = -1;
        std::string finish_reason;
        int reasoning_chars = 0;   // 只计字数，绝不拼进 reply / 瞬态缓冲 / 日志正文
        std::string parsed = network::parse_pollinations_response( res.response_body, false,
                                 &p_tok, &c_tok, &hit_tok, &miss_tok, &finish_reason,
                                 &reasoning_chars );
        // 表情标签：与 network 流式端顺序一致——先剥 <think>，再剥开头表情标签，最后压短句。
        // 若先剥表情再剥 <think>，带思考块的模型输出（<think>…</think> 在前、[[表情:…]] 在后）
        // 会把开头 '<' 当作普通正文，导致标签漏解析并残留在消息栏/瞬态缓冲。
        const std::string raw = ai_strip_think_tags( parsed );
        std::string without_tag = raw;
        std::string expression_label;
        int expression_slot = -1;
        network::strip_leading_expression_tag( without_tag, expression_label );
        // 收尾表情标签：与流式端一致，剥掉末尾的 [[表情:…]] 并以收尾情绪作为提示条表情
        {
            std::string tail_expression_label;
            network::strip_trailing_expression_tag( without_tag, tail_expression_label );
            if( !tail_expression_label.empty() ) {
                expression_label = tail_expression_label;
            }
        }
        const std::string portrait_key = who->ai.portrait_id.empty()
                                         ? who->get_name() : who->ai.portrait_id;
#if defined( TILES )
        // 目前主动发言提示条的胸像表情只有固定的 toast.png 一张（不分情绪槽位）：
        // 只要角色目录下有 toast.png，toast_get_texture 就恒优先返回它；
        // 下面解析出的 expression_slot 仅在缺 toast.png 回退到表情槽/单图时才参与取图。
        if( !expression_label.empty() ) {
            expression_slot = find_character_expression_slot_by_label( portrait_key,
                              expression_label );
        }
#endif
        const std::string reply = compact_reply( without_tag );
        if( reply.empty() ) {
            proactive_log( string_format(
                               "[主动失败] 触发=%s NPC=%s [http %d] 解析为空 %s finish_reason=%s",
                               task.trigger_kind.c_str(), task.npc_name.c_str(),
                               res.http_code, ai_elapsed_text( res.elapsed_ms ).c_str(),
                               finish_reason.empty() ? "无" : finish_reason.c_str() ) );
            if( !res.response_body.empty() ) {
                proactive_log( "[主动失败] 原始响应：" +
                               proactive_body_snippet( res.response_body ) );
            }
            network::release_request( task.req_id );
            it = g_tasks.erase( it );
            continue;
        }
        // 1) 瞬态缓冲（最多 3 条，不写 ai_chat_history / ai_memory）
        remember_line( task.npc_id.get_value(), task.trigger_kind, reply );
        // 记录主动发言的落点表情供后续防重复参考：已通过 save_identity / NPC 有效性 / 非空回复校验，
        // 随 who->ai 写进当前存档快照，不写进正式对话历史；解析不出有效表情标签时内部自动忽略
        ai_record_expression_choice( *who, expression_label, "主动：" + task.trigger_summary );
        // 2) 展示方式分流：0 仅消息栏 / 1 仅提示条（非 TILES 自动回退消息栏）/ 2 提示条 + 消息栏留底
        const int toast_mode = std::clamp( ai_cfg::get_int( ai_cfg::OPT_TOAST_MODE ), 0, 2 );
        bool emit_toast = false;
#if defined( TILES )
        if( toast_mode == 1 || toast_mode == 2 ) {
            emit_toast = true;
            g_toast.active = true;
            g_toast.npc_name = task.npc_name;
            g_toast.portrait_key = portrait_key;
            g_toast.expression_slot = expression_slot;
            g_toast.expression_label = expression_label;
            g_toast.text = reply;
            g_toast.corner = std::clamp( ai_cfg::get_int( ai_cfg::OPT_TOAST_CORNER ), 0, 3 );
            g_toast.show_portrait = ai_cfg::get_bool( ai_cfg::OPT_TOAST_PORTRAIT );
            g_toast.size_mode = std::clamp( ai_cfg::get_int( ai_cfg::OPT_TOAST_SIZE ), 0, 2 );
            const int duration_s = std::clamp( ai_cfg::get_int( ai_cfg::OPT_TOAST_DURATION ), 3, 30 );
            g_toast.duration_ms = duration_s * 1000;
            g_toast.fade_ms = std::min( 800, g_toast.duration_ms / 3 );
            g_toast.start_ms = proactive_now_ms();
            g_toast.alpha = 1.0f;
            proactive_log( string_format( "[提示条] 显示 NPC=%s 位置=%d 立绘=%s 时长=%ds 尺寸=%d",
                                          task.npc_name.c_str(), g_toast.corner,
                                          g_toast.show_portrait ? "开" : "关",
                                          duration_s, g_toast.size_mode ) );
        }
#else
        ( void )portrait_key;
#endif
        const bool emit_msg = !emit_toast || toast_mode == 2;
        if( emit_msg ) {
            // 原版 NPC 说话样式（「%1$s 说道："%2$s"」）+ 绿色整行；登记无色原文供防回流
            const std::string full = string_format(
                                         _( "%1$s saying \"%2$s\"" ),
                                         task.npc_name, reply );
            remember_emitted( full );
            const std::string colored = "<color_light_green>" + full + "</color>";
            add_msg( m_neutral, "%s", colored.c_str() );
        }
        // 3) 独立 Token 统计
        ai_proactive_accumulate( task.npc_id.get_value(), p_tok, c_tok );
        // 4) 日志：与对话/压缩日志同构（[http] 正常解析 → usage → 主动元信息 → [reply]），数字全 string_format
        proactive_log( string_format( "[http %d] 正常解析 %s",
                                      res.http_code,
                                      ai_elapsed_text( res.elapsed_ms ).c_str() ) );
        proactive_log( string_format( "[主动] usage：输入 %d / 输出 %d（共 %d）",
                                      p_tok, c_tok, p_tok + c_tok ) );
        proactive_log( string_format(
                           "[主动] 触发=%s NPC=%s 耗时 %lldms finish_reason=%s 字数 %d 思考 %d 字",
                           task.trigger_kind.c_str(), task.npc_name.c_str(),
                           res.elapsed_ms,
                           finish_reason.empty() ? "无" : finish_reason.c_str(),
                           ai_utf8_char_count( reply ), reasoning_chars ) );
        proactive_log( string_format( "[表情] 解析=%s | 槽=%d",
                                      expression_label.empty() ? "无" : expression_label.c_str(),
                                      expression_slot ) );
        proactive_log( "[reply] " + reply );
        network::release_request( task.req_id );
        it = g_tasks.erase( it );
    }
}

void ai_proactive_clear_tasks()
{
    for( const auto &pair : g_tasks ) {
        network::release_request( pair.first );
    }
    g_tasks.clear();
    g_pending.clear();
    g_recent.clear();
    g_cooldowns.clear();
    g_emitted.clear();
    g_topic_last_turn.clear();
    g_topic_cursor = 0;
    g_last_threat_ids.clear();
    g_in_combat = false;
    g_combat_speech_count = 0;
    g_sleep_start_turn = -1;
    g_sleep_planned_turns = 0;
    g_activity_start_turn = -1;
    g_activity_id.clear();
    g_activity_done_turn = -1000000;
    g_activity_done_id.clear();
    g_activity_target = activity_target_info();
    g_last_threat_name.clear();
    g_weather_init = false;
    g_weather_cat.clear();
    g_temp_c = 0;
    g_night = false;
    g_last_scan_turn = -1;
    g_last_send_real = std::chrono::steady_clock::now() - std::chrono::seconds( 3600 );
    ai_proactive_clear_toast();
}

const proactive_toast_state &ai_proactive_get_toast()
{
    return g_toast;
}

void ai_proactive_clear_toast()
{
    g_toast = proactive_toast_state();
    g_toast_last_start_ms = -1;
    g_toast_last_alpha_bucket = -1;
    g_toast_last_progress_bucket = -1;
}

bool ai_proactive_tick()
{
    if( !g_toast.active ) {
        return false;
    }
    const long long now = proactive_now_ms();
    const long long elapsed = now - g_toast.start_ms;
    if( elapsed >= g_toast.duration_ms ) {
        g_toast.active = false;
        g_toast.alpha = 0.0f;
        g_toast_last_start_ms = -1;
        g_toast_last_alpha_bucket = -1;
        g_toast_last_progress_bucket = -1;
        return true;
    }
    const long long remain = g_toast.duration_ms - elapsed;
    const int fade = std::clamp( g_toast.fade_ms, 1, g_toast.duration_ms );
    g_toast.alpha = remain >= fade ? 1.0f
                    : static_cast<float>( remain ) / static_cast<float>( fade );
    // 量化节流：alpha 每 8/255 一档、剩余进度每 2% 一档，只有跨档或新卡片才要求重绘
    const int alpha_bucket = static_cast<int>( g_toast.alpha * 255.0f ) / 8;
    const int progress_bucket = static_cast<int>( remain * 50 / g_toast.duration_ms );
    const bool changed = g_toast.start_ms != g_toast_last_start_ms ||
                         alpha_bucket != g_toast_last_alpha_bucket ||
                         progress_bucket != g_toast_last_progress_bucket;
    g_toast_last_start_ms = g_toast.start_ms;
    g_toast_last_alpha_bucket = alpha_bucket;
    g_toast_last_progress_bucket = progress_bucket;
    return changed;
}

std::string ai_proactive_recent_context( const npc &who )
{
    const auto it = g_recent.find( who.getID().get_value() );
    if( it == g_recent.end() ) {
        return "";
    }
    const int now_turn = to_turn<int>( calendar::turn );
    const int expire = to_turns<int>( 30_minutes );
    std::string out;
    for( const proactive_line &l : it->second ) {
        if( now_turn - l.turn > expire ) {
            continue;
        }
        if( !out.empty() ) {
            out += "\n";
        }
        out += "- " + l.text;
    }
    return out;
}

bool ai_proactive_is_own_message( const std::string &text )
{
    for( const std::string &s : g_emitted ) {
        if( s == text ) {
            return true;
        }
    }
    return false;
}

// 对外导出：转调匿名命名空间内的默认规则文本
const std::string &ai_default_proactive_prompt()
{
    return default_proactive_prompt_text();
}

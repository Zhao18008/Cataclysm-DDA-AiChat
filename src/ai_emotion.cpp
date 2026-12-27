#include "ai_emotion.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <locale>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "ai_internal.h"
#include "ai_util.h"
#include "ai_cfg.h"
#include "ai_portrait.h"
#include "calendar.h"
#include "character.h"
#include "dialogue_win.h"
#include "flexbuffer_json.h"
#include "game.h"
#include "json_loader.h"
#include "messages.h"
#include "morale.h"
#include "npc.h"
#include "npc_class.h"
#include "string_formatter.h"
#include "translations.h"
#include "ui_manager.h"

static const morale_type morale_ai_emotion( "morale_ai_emotion" );

namespace
{

constexpr int k_event_max = 20;
constexpr int k_reason_max_chars = 40;
constexpr double k_acc_parse_limit = 300.0;
constexpr double k_acc_sum_limit = 10000.0;
constexpr double k_acc_store_limit = 300.0;
constexpr double k_acc_settle = 100.0;

double clamp_d( double v, double lo, double hi )
{
    return std::max( lo, std::min( hi, v ) );
}

int clamp_i( int v, int lo, int hi )
{
    return std::max( lo, std::min( hi, v ) );
}

// 去首尾空白（空格、制表符、CR、LF）
std::string em_trim( const std::string &s )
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

size_t em_char_count( const std::string &s )
{
    size_t n = 0;
    for( unsigned char c : s ) {
        if( ( c & 0xC0 ) != 0x80 ) {
            ++n;
        }
    }
    return n;
}

std::string em_truncate_chars( const std::string &s, size_t max_chars )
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

std::string em_clip( const std::string &s, size_t max_chars )
{
    if( em_char_count( s ) <= max_chars ) {
        return s;
    }
    if( max_chars == 0 ) {
        return std::string();
    }
    if( max_chars == 1 ) {
        return "…";
    }
    return em_truncate_chars( s, max_chars - 1 ) + "…";
}

std::string em_clean_line( const std::string &s )
{
    std::string out;
    out.reserve( s.size() );
    for( unsigned char c : s ) {
        if( c < 0x20 || c == 0x7F ) {
            out += ' ';
        } else {
            out += static_cast<char>( c );
        }
    }
    return em_trim( out );
}

bool em_has_fullwidth_colon( const std::string &s, size_t pos )
{
    return pos + 2 < s.size() && s[pos] == '\xEF' &&
           static_cast<unsigned char>( s[pos + 1] ) == 0xBC &&
           static_cast<unsigned char>( s[pos + 2] ) == 0x9A;
}

// 解析「键: 值」或「键：值」，返回去首尾空白的值；无匹配返回 false
bool em_key_value( const std::string &line, const std::string &key, std::string &value )
{
    const std::string t = em_trim( line );
    if( t.rfind( key, 0 ) != 0 ) {
        return false;
    }
    size_t pos = key.size();
    while( pos < t.size() && ( t[pos] == ' ' || t[pos] == '\t' ) ) {
        ++pos;
    }
    if( pos >= t.size() ) {
        return false;
    }
    if( t[pos] == ':' ) {
        ++pos;
    } else if( em_has_fullwidth_colon( t, pos ) ) {
        pos += 3;
    } else {
        return false;
    }
    value = em_trim( t.substr( pos ) );
    return true;
}

bool em_parse_double( const std::string &s, double &out )
{
    std::string clean;
    clean.reserve( s.size() );
    bool has_digit = false;
    for( size_t i = 0; i < s.size(); ++i ) {
        const unsigned char c = static_cast<unsigned char>( s[i] );
        if( c >= '0' && c <= '9' ) {
            clean += static_cast<char>( c );
            has_digit = true;
        } else if( c == '-' || c == '+' || c == '.' ) {
            clean += static_cast<char>( c );
        } else if( c == ',' ) {
            // 逗号后恰好跟 3 位数字（千分位分组，如 1,000 / 31,600,009）视作千分位忽略；
            // 否则视作小数点（兼容手改 12,5 这类写法）
            size_t j = i + 1;
            int digits = 0;
            while( j < s.size() && s[j] >= '0' && s[j] <= '9' ) {
                ++j;
                ++digits;
            }
            if( digits == 3 && ( j == s.size() || s[j] == '.' || s[j] == ',' ) ) {
                continue;
            }
            clean += '.';
        } else if( c == '\xEF' && i + 2 < s.size() &&
                   static_cast<unsigned char>( s[i + 1] ) == 0xBC &&
                   static_cast<unsigned char>( s[i + 2] ) == 0x8C ) {
            // 全角逗号「，」作为小数点处理（手改 12，5 视作 12.5）
            clean += '.';
            i += 2;
            continue;
        } else {
            return false;
        }
    }
    if( !has_digit ) {
        return false;
    }
    if( std::count( clean.begin(), clean.end(), '.' ) > 1 ) {
        return false;
    }
    try {
        size_t consumed = 0;
        const double v = std::stod( clean, &consumed );
        if( consumed != clean.size() || !std::isfinite( v ) ) {
            return false;
        }
        out = v;
        return true;
    } catch( ... ) {
        return false;
    }
}

int em_parse_int_strict( const std::string &s, bool &ok )
{
    ok = false;
    std::string clean;
    clean.reserve( s.size() );
    bool has_digit = false;
    for( size_t i = 0; i < s.size(); ++i ) {
        const unsigned char c = static_cast<unsigned char>( s[i] );
        if( c >= '0' && c <= '9' ) {
            clean += static_cast<char>( c );
            has_digit = true;
        } else if( c == '-' ) {
            clean += static_cast<char>( c );
        } else if( c == ',' ) {
            continue;
        } else if( c == '\xEF' && i + 2 < s.size() &&
                   static_cast<unsigned char>( s[i + 1] ) == 0xBC &&
                   static_cast<unsigned char>( s[i + 2] ) == 0x8C ) {
            i += 2;
        } else {
            return 0;
        }
    }
    if( !has_digit ) {
        return 0;
    }
    try {
        size_t consumed = 0;
        const long long v = std::stoll( clean, &consumed, 10 );
        if( consumed != clean.size() || v < std::numeric_limits<int>::min() ||
            v > std::numeric_limits<int>::max() ) {
            return 0;
        }
        ok = true;
        return static_cast<int>( v );
    } catch( ... ) {
        return 0;
    }
}

// 向下取整整除（消除 C++ 负数向零取整陷阱），b 必须 > 0
long long floor_div_ll( long long a, long long b )
{
    long long q = a / b;
    const long long r = a % b;
    if( r != 0 && a < 0 ) {
        --q;
    }
    return q;
}

// 累积槽结算：先吸收 raw_delta，按向零取整吐出 ±step（单次最多 ±3 步）并保留同号余数；
// 槽内余数暂存限幅 [-300,300]。向零取整保证 -63.5 出 0 步余 -63.5（绝不符号反转）、-110 出 -1 步余 -10。
int settle_acc( double &acc, double raw_delta )
{
    const double sum = clamp_d( acc + raw_delta, -k_acc_sum_limit, k_acc_sum_limit );
    int step = static_cast<int>( std::trunc( sum / k_acc_settle ) );
    step = clamp_i( step, -3, 3 );
    acc = clamp_d( sum - step * k_acc_settle, -k_acc_store_limit, k_acc_store_limit );
    return step;
}

// 单维吸收与初步结算：返回原始 step（未做日上限/安全帽裁剪），由外层统一做日限裁剪与回补。
// raw = (base_delta * personality_mult + extra_delta) * scale（extra_delta 如 severe/apology 加成分，不乘性格倍率）。
// 软夹：原生 cur_soft 已越过边界且 raw 继续推向极端时不吸收新 raw、不动 acc。
// 若 raw == 0（含 none 档位）仍调用 settle_acc(acc, 0) 释放之前积压的余数。
int apply_dim( double &acc, double base_delta, double personality_mult, double extra_delta,
               double scale, int cur_soft, int soft_min, int soft_max, int hard_max = 1000000 )
{
    if( scale <= 0.0 ) {
        return 0;
    }
    const double raw = ( base_delta * personality_mult + extra_delta ) * scale;
    if( raw == 0.0 ) {
        return settle_acc( acc, 0.0 );
    }
    if( raw > 0.0 && cur_soft >= hard_max ) {
        return 0;
    }
    const bool blocked_by_soft = ( raw > 0.0 && cur_soft >= soft_max ) ||
                                 ( raw < 0.0 && cur_soft <= soft_min );
    if( blocked_by_soft ) {
        return 0;
    }
    return settle_acc( acc, raw );
}

// 把因日上限被裁掉的 delta 回补进累积槽（回补后再次限幅 [-300,300]）
void refund_acc( double &acc, int raw_step, int final_delta )
{
    const int cut = raw_step - final_delta;
    if( cut != 0 ) {
        acc = clamp_d( acc + static_cast<double>( cut ) * k_acc_settle,
                       -k_acc_store_limit, k_acc_store_limit );
    }
}

int turns_per_hour_hint()
{
    return std::max( 1, to_turns<int>( 1_hours ) );
}

double tier_base( ai_emotion_opinion_tier t, double slight, double clear )
{
    switch( t ) {
        case ai_emotion_opinion_tier::up_clear:
            return clear;
        case ai_emotion_opinion_tier::up_slight:
            return slight;
        case ai_emotion_opinion_tier::down_slight:
            return -slight;
        case ai_emotion_opinion_tier::down_clear:
            return -clear;
        case ai_emotion_opinion_tier::none:
        default:
            return 0.0;
    }
}

double mood_tier_value( ai_emotion_mood_tier t )
{
    switch( t ) {
        case ai_emotion_mood_tier::slight:
            return 25.0;
        case ai_emotion_mood_tier::medium:
            return 50.0;
        case ai_emotion_mood_tier::strong:
            return 75.0;
        case ai_emotion_mood_tier::none:
        default:
            return 0.0;
    }
}

// 事件时刻：用原版时间轴换算（减 calendar::turn_zero 并取模），同日 HH:MM、跨日带第 N 日
// （与 ai_context.cpp 的 ai_scene_time_label 同款）。turns_per_hour 仅为兼容旧签名保留。
std::string anchor_time( int turn, int turns_per_hour )
{
    ( void )turns_per_hour;
    if( turn <= 0 ) {
        return "未知时刻";
    }
    const time_point tp = time_point::from_turn( turn );
    const int ev_day = to_days<int>( tp - calendar::turn_zero );
    const int cur_day = to_days<int>( calendar::turn - calendar::turn_zero );
    if( ev_day == cur_day ) {
        return string_format( "%02d:%02d", hour_of_day<int>( tp ), minute_of_hour<int>( tp ) );
    }
    return string_format( "第%d日 %02d:%02d", day_of_season<int>( tp ) + 1,
                          hour_of_day<int>( tp ), minute_of_hour<int>( tp ) );
}

} // namespace

// 从字符串里取第一个整数（跳过冒号/空白），兼容半角与全角逗号千分位并防 int 溢出。
// 供 ai_context.cpp 与 ai_emotion.cpp 共用；无数字返回 -1，found 输出是否命中。
int ai_parse_first_int( const std::string &s, bool *found )
{
    if( found != nullptr ) {
        *found = false;
    }
    size_t i = 0;
    while( i < s.size() && !( s[i] >= '0' && s[i] <= '9' ) &&
           !( s[i] == '-' && i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '9' ) ) {
        ++i;
    }
    if( i >= s.size() ) {
        return -1;
    }
    bool neg = false;
    if( s[i] == '-' ) {
        neg = true;
        ++i;
    }
    long long v = 0;
    bool any_digit = false;
    for( ; i < s.size(); ++i ) {
        const char c = s[i];
        if( c >= '0' && c <= '9' ) {
            any_digit = true;
            v = v * 10 + ( c - '0' );
            if( v > 2147483647LL ) {
                v = 2147483647LL;
            }
        } else if( c == ',' ) {
            continue; // 千分位分隔符
        } else if( c == '\xEF' && i + 2 < s.size() &&
                   static_cast<unsigned char>( s[i + 1] ) == 0xBC &&
                   static_cast<unsigned char>( s[i + 2] ) == 0x8C ) {
            i += 2; // 全角逗号「，」
            continue;
        } else {
            break;
        }
    }
    if( !any_digit ) {
        return -1;
    }
    if( found != nullptr ) {
        *found = true;
    }
    return static_cast<int>( neg ? -v : v );
}

int ai_calc_affection( const npc_opinion &op )
{
    return clamp_i( op.trust * 2 + op.value - op.fear * 2 - op.anger * 5, -100, 100 );
}

std::string ai_affection_label( int score )
{
    if( score >= 60 ) {
        return "充满爱意";
    }
    if( score >= 40 ) {
        return "信任";
    }
    if( score >= 20 ) {
        return "友好";
    }
    if( score <= -60 ) {
        return "憎恨";
    }
    if( score <= -40 ) {
        return "厌恶";
    }
    if( score <= -20 ) {
        return "反感";
    }
    return "漠不关心";
}

const char *ai_emotion_mood_name( ai_emotion_mood m )
{
    switch( m ) {
        case ai_emotion_mood::calm:      return "calm";
        case ai_emotion_mood::happy:     return "happy";
        case ai_emotion_mood::warm:      return "warm";
        case ai_emotion_mood::shy:       return "shy";
        case ai_emotion_mood::sad:       return "sad";
        case ai_emotion_mood::annoyed:   return "annoyed";
        case ai_emotion_mood::angry:     return "angry";
        case ai_emotion_mood::afraid:    return "afraid";
        case ai_emotion_mood::grateful:  return "grateful";
    }
    return "calm";
}

const char *ai_emotion_mood_cn( ai_emotion_mood m )
{
    switch( m ) {
        case ai_emotion_mood::calm:      return "平静";
        case ai_emotion_mood::happy:     return "愉快";
        case ai_emotion_mood::warm:      return "亲近";
        case ai_emotion_mood::shy:       return "害羞";
        case ai_emotion_mood::sad:       return "低落";
        case ai_emotion_mood::annoyed:   return "烦躁";
        case ai_emotion_mood::angry:     return "生气";
        case ai_emotion_mood::afraid:    return "害怕";
        case ai_emotion_mood::grateful:  return "感激";
    }
    return "平静";
}

std::optional<ai_emotion_mood> ai_emotion_mood_from_string( const std::string &s )
{
    for( int i = 0; i <= static_cast<int>( ai_emotion_mood::grateful ); ++i ) {
        const ai_emotion_mood m = static_cast<ai_emotion_mood>( i );
        if( s == ai_emotion_mood_name( m ) || s == ai_emotion_mood_cn( m ) ) {
            return m;
        }
    }
    return std::nullopt;
}

const char *ai_emotion_mood_tier_name( ai_emotion_mood_tier t )
{
    switch( t ) {
        case ai_emotion_mood_tier::none:    return "none";
        case ai_emotion_mood_tier::slight:  return "slight";
        case ai_emotion_mood_tier::medium:  return "medium";
        case ai_emotion_mood_tier::strong:  return "strong";
    }
    return "none";
}

const char *ai_emotion_mood_tier_cn( ai_emotion_mood_tier t )
{
    switch( t ) {
        case ai_emotion_mood_tier::none:    return "无明显波动";
        case ai_emotion_mood_tier::slight:  return "稍有";
        case ai_emotion_mood_tier::medium:  return "明显";
        case ai_emotion_mood_tier::strong:  return "强烈";
    }
    return "无明显波动";
}

std::optional<ai_emotion_mood_tier> ai_emotion_mood_tier_from_string( const std::string &s )
{
    for( int i = 0; i <= static_cast<int>( ai_emotion_mood_tier::strong ); ++i ) {
        const ai_emotion_mood_tier t = static_cast<ai_emotion_mood_tier>( i );
        if( s == ai_emotion_mood_tier_name( t ) ) {
            return t;
        }
    }
    return std::nullopt;
}

const char *ai_emotion_opinion_tier_name( ai_emotion_opinion_tier t )
{
    switch( t ) {
        case ai_emotion_opinion_tier::down_clear:   return "down_clear";
        case ai_emotion_opinion_tier::down_slight:  return "down_slight";
        case ai_emotion_opinion_tier::none:         return "none";
        case ai_emotion_opinion_tier::up_slight:    return "up_slight";
        case ai_emotion_opinion_tier::up_clear:     return "up_clear";
    }
    return "none";
}

std::optional<ai_emotion_opinion_tier> ai_emotion_opinion_tier_from_string( const std::string &s )
{
    for( int i = 0; i <= static_cast<int>( ai_emotion_opinion_tier::up_clear ); ++i ) {
        const ai_emotion_opinion_tier t = static_cast<ai_emotion_opinion_tier>( i );
        if( s == ai_emotion_opinion_tier_name( t ) ) {
            return t;
        }
    }
    return std::nullopt;
}

bool ai_emotion_parse_judge_json( const std::string &raw, const std::string &finish_reason,
                                  ai_emotion_judge_result &out, std::string &err )
{
    if( finish_reason == "length" ) {
        err = "判定输出被截断（finish_reason=length）";
        return false;
    }
    std::string s = ai_strip_think_tags( raw );
    s = em_trim( s );
    // 剥 markdown 围栏（```json ... ``` / ``` ... ```）
    if( s.rfind( "```", 0 ) == 0 ) {
        const size_t nl = s.find( '\n' );
        if( nl == std::string::npos ) {
            err = "判定 JSON 围栏不完整";
            return false;
        }
        s = em_trim( s.substr( nl + 1 ) );
        const size_t fence = s.rfind( "```" );
        if( fence == std::string::npos ) {
            err = "判定 JSON 围栏未闭合";
            return false;
        }
        s = em_trim( s.substr( 0, fence ) );
    }
    std::optional<JsonValue> jv = json_loader::from_string_opt( s );
    if( ( !jv || !jv->test_object() ) ) {
        // 兜底提取：模型在 JSON 前后附带了简短前言/结语时，截取首个 '{' 到最后一个 '}' 子串重试
        const size_t lb = s.find( '{' );
        const size_t rb = s.rfind( '}' );
        if( lb != std::string::npos && rb != std::string::npos && rb > lb ) {
            jv = json_loader::from_string_opt( s.substr( lb, rb - lb + 1 ) );
        }
    }
    if( !jv || !jv->test_object() ) {
        err = "判定 JSON 解析失败或非对象";
        return false;
    }
    try {
        JsonObject jo = jv->get_object();
        // 允许模型附带说明性字段；必需字段与枚举值仍逐项严格校验
        jo.allow_omitted_members();
        if( !jo.has_string( "mood" ) || !jo.has_string( "mood_tier" ) ||
            !jo.has_string( "trust_tier" ) || !jo.has_string( "value_tier" ) ||
            !jo.has_string( "fear_tier" ) || !jo.has_string( "anger_tier" ) ) {
            err = "判定 JSON 缺少必需字段";
            return false;
        }
        ai_emotion_judge_result parsed;
        const auto mood = ai_emotion_mood_from_string( jo.get_string( "mood" ) );
        const auto mt = ai_emotion_mood_tier_from_string( jo.get_string( "mood_tier" ) );
        const auto tt = ai_emotion_opinion_tier_from_string( jo.get_string( "trust_tier" ) );
        const auto vt = ai_emotion_opinion_tier_from_string( jo.get_string( "value_tier" ) );
        const auto ft = ai_emotion_opinion_tier_from_string( jo.get_string( "fear_tier" ) );
        const auto at = ai_emotion_opinion_tier_from_string( jo.get_string( "anger_tier" ) );
        if( !mood || !mt || !tt || !vt || !ft || !at ) {
            err = "判定 JSON 枚举值非法";
            return false;
        }
        parsed.mood = *mood;
        parsed.mood_tier = *mt;
        parsed.trust_tier = *tt;
        parsed.value_tier = *vt;
        parsed.fear_tier = *ft;
        parsed.anger_tier = *at;
        if( jo.has_bool( "severe_offense" ) ) {
            parsed.severe_offense = jo.get_bool( "severe_offense" );
        }
        if( jo.has_bool( "sincere_apology" ) ) {
            parsed.sincere_apology = jo.get_bool( "sincere_apology" );
        }
        if( jo.has_bool( "sincere_care" ) ) {
            parsed.sincere_care = jo.get_bool( "sincere_care" );
        }
        if( jo.has_string( "reason" ) ) {
            parsed.reason = em_clip( em_clean_line( jo.get_string( "reason" ) ), k_reason_max_chars );
        }
        out = std::move( parsed );
        err.clear();
        return true;
    } catch( const std::exception &e ) {
        err = std::string( "判定 JSON 字段类型错误：" ) + e.what();
        return false;
    }
}

void ai_emotion_decay( ai_emotion_state &state, int now_turn, int turns_per_hour )
{
    if( turns_per_hour <= 0 ) {
        return;
    }
    // 旧文件无衰减游标时从最后情绪回合起算；last_decay_turn 只前进不后退
    if( state.last_decay_turn == 0 && state.mood_turn > 0 ) {
        state.last_decay_turn = state.mood_turn;
    }
    if( now_turn <= state.last_decay_turn ) {
        return;
    }
    const int prev_anchor = state.last_decay_turn;
    const long long hours = ( static_cast<long long>( now_turn ) - prev_anchor ) / turns_per_hour;
    if( hours <= 0 ) {
        return;
    }
    const long long next_anchor = static_cast<long long>( prev_anchor ) +
                                  hours * turns_per_hour;
    state.mood_intensity = std::max( 0, state.mood_intensity - static_cast<int>( 15 * hours ) );
    if( state.mood_intensity == 0 ) {
        if( state.mood != ai_emotion_mood::calm ) {
            state.mood = ai_emotion_mood::calm;
        }
        state.mood_reason.clear();
    }
    // 士气偏移随整小时衰减向当前衰减后目标收敛：calm 归 0，其余每小时最多 ±15
    if( state.mood == ai_emotion_mood::calm ) {
        state.morale_offset = 0;
    } else {
        const int decayed_want = static_cast<int>( std::round(
                                     ai_emotion_target_morale_offset( state.mood, state.mood_intensity ) ) );
        const int step = static_cast<int>( std::min<long long>( 15LL * hours, 1000LL ) );
        state.morale_offset = clamp_i( state.morale_offset +
                                       clamp_i( decayed_want - state.morale_offset, -step, step ), -44, 44 );
    }
    // 冒犯连击每满 2 小时无新冒犯回落 1：用 floor_div_ll 处理 last_offense_turn > last_decay_turn 的负差
    const long long period_off = 2LL * turns_per_hour;
    const long long off_ticks = std::max( 0LL,
        floor_div_ll( static_cast<long long>( now_turn ) - state.last_offense_turn, period_off ) -
        floor_div_ll( static_cast<long long>( prev_anchor ) - state.last_offense_turn, period_off ) );
    if( off_ticks > 0 && state.offense_streak > 0 ) {
        state.offense_streak = std::max( 0, state.offense_streak -
                                         static_cast<int>( std::min<long long>( off_ticks, state.offense_streak ) ) );
    }
    // 6 小时平静 anger_acc 回落：按本次完成的整小时数平滑扣减（10/小时 * 6 等效每小时 10/6），分段等价
    const bool calm_period = state.mood != ai_emotion_mood::annoyed &&
                             state.mood != ai_emotion_mood::angry;
    if( calm_period && state.anger_acc > 0.0 ) {
        state.anger_acc = std::max( 0.0, state.anger_acc - static_cast<double>( hours ) * ( 10.0 / 6.0 ) );
    }
    if( state.praise_chain > 0 ) {
        state.praise_chain = std::max( 0, state.praise_chain - static_cast<int>(
                                            std::min<long long>( hours, state.praise_chain ) ) );
    }
    state.last_decay_turn = static_cast<int>( next_anchor );
}

ai_emotion_state ai_emotion_preview_state( const ai_emotion_state &state,
        int now_turn, int turns_per_hour )
{
    if( ai_emotion_is_from_future( state, now_turn ) ) {
        return ai_emotion_state{};
    }
    ai_emotion_state copy = state;
    ai_emotion_decay( copy, now_turn, turns_per_hour );
    return copy;
}

bool ai_emotion_is_from_future( const ai_emotion_state &state, int now_turn )
{
    return state.mood_turn > now_turn || state.last_decay_turn > now_turn ||
           state.last_eval_turn > now_turn || state.last_offense_turn > now_turn ||
           state.last_warn_turn > now_turn ||
           std::any_of( state.recent_events.begin(), state.recent_events.end(),
                        [now_turn]( const ai_emotion_event &e ) {
        return e.turn > now_turn;
    } );
}

bool ai_emotion_clamp_future( ai_emotion_state &state, int now_turn )
{
    if( !ai_emotion_is_from_future( state, now_turn ) ) {
        return false;
    }
    const int cap = std::max( 0, now_turn );
    state.mood_turn = std::min( state.mood_turn, cap );
    state.last_decay_turn = std::min( state.last_decay_turn, cap );
    state.last_eval_turn = std::min( state.last_eval_turn, cap );
    state.last_offense_turn = std::min( state.last_offense_turn, cap );
    state.last_warn_turn = std::min( state.last_warn_turn, cap );
    state.recent_events.erase(
        std::remove_if( state.recent_events.begin(), state.recent_events.end(),
                        [cap]( const ai_emotion_event &e ) { return e.turn > cap; } ),
        state.recent_events.end() );
    return true;
}

ai_emotion_state ai_emotion_reset_state( int now_turn, int now_day )
{
    ai_emotion_state s;
    s.mood_turn = now_turn;
    s.last_decay_turn = now_turn;
    s.last_eval_turn = now_turn;
    s.daily_window_day = now_day;
    return s;
}

double ai_emotion_target_morale_offset( ai_emotion_mood m, int intensity )
{
    const int v = clamp_i( intensity, 0, 100 );
    if( m == ai_emotion_mood::calm || v <= 0 ) {
        return 0.0;
    }
    struct anchor {
        int intensity;
        double value;
    };
    switch( m ) {
        case ai_emotion_mood::happy:
        case ai_emotion_mood::warm:
        case ai_emotion_mood::grateful:
        case ai_emotion_mood::shy: {
            static const std::vector<anchor> happy_tbl = { { 35, 12.0 }, { 55, 20.0 }, { 75, 28.0 }, { 100, 34.0 } };
            static const std::vector<anchor> warm_tbl = { { 35, 10.0 }, { 55, 17.0 }, { 75, 24.0 }, { 100, 30.0 } };
            static const std::vector<anchor> grateful_tbl = { { 35, 13.0 }, { 55, 22.0 }, { 75, 30.0 }, { 100, 36.0 } };
            static const std::vector<anchor> shy_tbl = { { 35, 6.0 }, { 55, 12.0 }, { 75, 18.0 }, { 100, 22.0 } };
            const std::vector<anchor> &tbl = m == ai_emotion_mood::happy ? happy_tbl :
                                              ( m == ai_emotion_mood::warm ? warm_tbl :
                                                ( m == ai_emotion_mood::grateful ? grateful_tbl : shy_tbl ) );
            int prev_i = 0;
            double prev_v = 0.0;
            for( const anchor &a : tbl ) {
                if( v <= a.intensity ) {
                    return prev_v + ( a.value - prev_v ) *
                           static_cast<double>( v - prev_i ) / static_cast<double>( a.intensity - prev_i );
                }
                prev_i = a.intensity;
                prev_v = a.value;
            }
            return prev_v;
        }
        case ai_emotion_mood::annoyed:
        case ai_emotion_mood::sad:
        case ai_emotion_mood::angry:
        case ai_emotion_mood::afraid: {
            static const std::vector<anchor> annoyed_tbl = { { 35, -10.0 }, { 55, -16.0 }, { 75, -22.0 }, { 100, -28.0 } };
            static const std::vector<anchor> sad_tbl = { { 35, -12.0 }, { 55, -20.0 }, { 75, -28.0 }, { 100, -35.0 } };
            static const std::vector<anchor> angry_tbl = { { 35, -15.0 }, { 55, -25.0 }, { 75, -35.0 }, { 100, -44.0 } };
            static const std::vector<anchor> afraid_tbl = { { 35, -12.0 }, { 55, -21.0 }, { 75, -30.0 }, { 100, -36.0 } };
            const std::vector<anchor> &tbl = m == ai_emotion_mood::annoyed ? annoyed_tbl :
                                              ( m == ai_emotion_mood::sad ? sad_tbl :
                                                ( m == ai_emotion_mood::angry ? angry_tbl : afraid_tbl ) );
            int prev_i = 0;
            double prev_v = 0.0;
            for( const anchor &a : tbl ) {
                if( v <= a.intensity ) {
                    return prev_v + ( a.value - prev_v ) *
                           static_cast<double>( v - prev_i ) / static_cast<double>( a.intensity - prev_i );
                }
                prev_i = a.intensity;
                prev_v = a.value;
            }
            return prev_v;
        }
        case ai_emotion_mood::calm:
        default:
            return 0.0;
    }
}

ai_emotion_apply_result ai_emotion_apply_judge( ai_emotion_state &state,
        const npc_opinion &cur_op, const npc_personality &pers,
        const ai_emotion_judge_result &judge_in, int now_turn, int now_day,
        int turns_per_hour, double scale, int ext_morale )
{
    ai_emotion_apply_result res;
    const int p_agg = clamp_i( static_cast<int>( pers.aggression ), -10, 10 );
    const int p_bra = clamp_i( static_cast<int>( pers.bravery ), -10, 10 );
    const int p_alt = clamp_i( static_cast<int>( pers.altruism ), -10, 10 );
    res.hostile_lvl = std::max( 3, 20 + cur_op.fear - p_agg );
    res.safe_cap = std::max( 0, res.hostile_lvl - 3 );

    if( scale <= 0.0 ) {
        res.scale_frozen = true;
        return res;
    }
    scale = clamp_d( scale, 0.0, 2.0 );

    ai_emotion_decay( state, now_turn, turns_per_hour );
    const int off_before = state.morale_offset;
    const ai_emotion_mood mood_before = state.mood;
    const int intensity_before = state.mood_intensity;
    if( now_day != state.daily_window_day ) {
        state.daily_window_day = now_day;
        state.daily_delta_trust = 0;
        state.daily_delta_value = 0;
        state.daily_delta_fear = 0;
        state.daily_delta_anger = 0;
    }

    // severe_offense 与 sincere_apology 互斥：同时 true 时 severe 优先
    ai_emotion_judge_result judge = judge_in;
    if( judge.severe_offense ) {
        judge.sincere_apology = false;
    }
    // 低好感冷处理：反感/厌恶/憎恨关系下，非走心、非道歉、非 severe 的正向情绪一律压成轻微烦躁
    bool cold_shoulder = false;
    if( !judge.severe_offense && !judge.sincere_care && !judge.sincere_apology &&
        ( judge.mood == ai_emotion_mood::happy || judge.mood == ai_emotion_mood::warm ||
          judge.mood == ai_emotion_mood::shy || judge.mood == ai_emotion_mood::grateful ) ) {
        const std::string aff = ai_affection_label( ai_calc_affection( cur_op ) );
        if( aff == "反感" || aff == "厌恶" || aff == "憎恨" ) {
            cold_shoulder = true;
            judge.mood = ai_emotion_mood::annoyed;
            judge.mood_tier = ai_emotion_mood_tier::slight;
            if( judge.trust_tier == ai_emotion_opinion_tier::up_slight ||
                judge.trust_tier == ai_emotion_opinion_tier::up_clear ) {
                judge.trust_tier = ai_emotion_opinion_tier::none;
            }
            if( judge.value_tier == ai_emotion_opinion_tier::up_slight ||
                judge.value_tier == ai_emotion_opinion_tier::up_clear ) {
                judge.value_tier = ai_emotion_opinion_tier::none;
            }
        }
    }

    const int streak_before = state.offense_streak;
    const double acc_trust_before = state.trust_acc;
    const double acc_value_before = state.value_acc;
    const double acc_fear_before = state.fear_acc;
    const double acc_anger_before = state.anger_acc;
    // severe 清零挡刀正/负余量：正向夸奖余量不抵扣严重冒犯，前段消气余量不抵扣反复越界
    if( judge.severe_offense ) {
        if( state.trust_acc > 0.0 ) {
            state.trust_acc = 0.0;
        }
        if( state.value_acc > 0.0 ) {
            state.value_acc = 0.0;
        }
        if( state.anger_acc < 0.0 ) {
            state.anger_acc = 0.0;
        }
    }
    // 第 2 层冒犯连击互斥更新（结果夹在 [0, 10]）
    if( judge.severe_offense ) {
        state.offense_streak = std::min( 10, state.offense_streak + 2 );
    } else if( judge.sincere_apology ) {
        state.offense_streak = std::max( 0, state.offense_streak - 2 );
    } else if( judge.anger_tier == ai_emotion_opinion_tier::up_clear ||
               ( judge.anger_tier == ai_emotion_opinion_tier::up_slight &&
                 ( judge.mood == ai_emotion_mood::angry ||
                   judge.mood == ai_emotion_mood::annoyed ) ) ) {
        state.offense_streak = std::min( 10, state.offense_streak + 1 );
    } else if( judge.anger_tier == ai_emotion_opinion_tier::up_slight ) {
        // anger_tier == up_slight 但情绪不是 angry/annoyed 时保持连击不变
    } else {
        state.offense_streak = std::max( 0, state.offense_streak - 1 );
    }

    const double d_trust = tier_base( judge.trust_tier, 25.0, 50.0 );
    const double d_value = tier_base( judge.value_tier, 25.0, 50.0 );
    const double d_fear = tier_base( judge.fear_tier, 25.0, 50.0 );
    const double d_anger = tier_base( judge.anger_tier, 20.0, 35.0 );

    const double trust_mult = clamp_d( 1.0 + p_alt * 0.025, 0.75, 1.25 );
    const double fear_mult = clamp_d( 1.0 - p_bra * 0.03, 0.7, 1.3 );
    const double anger_mult = clamp_d( 1.0 + p_agg * 0.03, 0.7, 1.3 );

    // 非走心轻夸奖吸收权重（整数百分比防浮点误差）：首次 35%，同签名连续 30% / 25% / 20% 保底
    const auto praise_code = []( ai_emotion_opinion_tier t ) {
        switch( t ) {
            case ai_emotion_opinion_tier::up_clear:   return 3;
            case ai_emotion_opinion_tier::up_slight:  return 2;
            case ai_emotion_opinion_tier::none:       return 0;
            default:                                 return 1;
        }
    };
    const bool pos_trust = judge.trust_tier == ai_emotion_opinion_tier::up_slight ||
                           judge.trust_tier == ai_emotion_opinion_tier::up_clear;
    const bool pos_value = judge.value_tier == ai_emotion_opinion_tier::up_slight ||
                           judge.value_tier == ai_emotion_opinion_tier::up_clear;
    const bool light_praise = ( pos_trust || pos_value ) && !judge.sincere_care;
    int weight_pct = 100;
    if( light_praise ) {
        const int sig = praise_code( judge.trust_tier ) * 10 + praise_code( judge.value_tier );
        if( sig == state.last_praise_sig ) {
            state.praise_chain = std::min( 10, state.praise_chain + 1 );
            weight_pct = std::max( 20, 35 - 5 * state.praise_chain );
        } else {
            weight_pct = 35;
            state.praise_chain = 0;
            state.last_praise_sig = sig;
        }
    } else {
        state.praise_chain = 0;
        state.last_praise_sig = -1;
    }
    const double pos_weight = static_cast<double>( weight_pct ) / 100.0;

    // trust_acc / anger_acc 只经由 apply_dim 一处写入（含 severe/apology extra_delta 与余数释放）
    // 仅对 trust/value 的正向 raw 乘关系吸收权重（负向全额吸收；severe 的冲击走 extra 不被权重削弱）
    const double effective_trust_base = d_trust > 0.0 ? d_trust * pos_weight : d_trust;
    const double effective_value_base = d_value > 0.0 ? d_value * pos_weight : d_value;
    // severe 冲击不吃性格衰减也不吃轻夸奖折扣：extra_delta -300 保证 raw 稳定 <= -300 出 -3 步；
    // severe 也不再叠加 25 怒火外溢（改用 265 直接推到 raw >= 300 出 +3 步）
    const bool severe = judge.severe_offense;
    const double severe_trust_base = severe ? std::min( d_trust, -50.0 ) : effective_trust_base;
    const double severe_trust_mult = severe ? 1.0 : ( d_trust > 0.0 ? trust_mult : 1.0 );
    const double severe_trust_extra = severe ? -300.0 : 0.0;
    const double severe_value_base = severe ? std::min( d_value, -50.0 ) : effective_value_base;
    const double severe_value_mult = severe ? 1.0 : ( d_value > 0.0 ? trust_mult : 1.0 );
    const double severe_value_extra = severe ? -300.0 : 0.0;
    // trust/value 软夹放开到 100，并以 hard_max=100 硬顶：cur<100 正向均可入槽，满 100 不再入新正向
    const int raw_step_trust = apply_dim( state.trust_acc, severe_trust_base,
                                         severe_trust_mult, severe_trust_extra, scale,
                                         cur_op.trust, -15, 100, 100 );
    const int raw_step_value = apply_dim( state.value_acc, severe_value_base,
                                         severe_value_mult, severe_value_extra, scale,
                                         cur_op.value, -15, 100, 100 );
    const int raw_step_fear = apply_dim( state.fear_acc, d_fear,
                                        d_fear > 0.0 ? fear_mult : 1.0, 0.0, scale,
                                        cur_op.fear, -10, 15 );
    // anger 软夹上界设为敌对阈值 eff_hostile（基于写入前 fear）：未敌对即可进槽，安全帽负责日常拦截
    const int eff_hostile = std::max( 3, 20 + cur_op.fear - p_agg );
    const int eff_safe_cap = std::max( 0, eff_hostile - 3 );
    const int flip_line = std::max( 1, eff_safe_cap );
    // 怒火外溢：severe 直接 35 + 265（不吃性格倍率，angry_tier 为 none 也按 35 计）；
    // 非 severe 保持 apology -35 与「愤怒强烈 或 更新前愤怒 >=60」额外 +25
    const bool anger_up_tier = judge.anger_tier == ai_emotion_opinion_tier::up_slight ||
                               judge.anger_tier == ai_emotion_opinion_tier::up_clear;
    double d_anger_eff = d_anger;
    double extra_anger = judge.sincere_apology ? -35.0 : 0.0;
    double anger_mult_eff = d_anger > 0.0 ? anger_mult : 1.0;
    if( severe ) {
        if( judge.anger_tier == ai_emotion_opinion_tier::none ) {
            d_anger_eff = 35.0;
        }
        extra_anger = 265.0;
        anger_mult_eff = 1.0;
    } else if( anger_up_tier &&
               ( ( judge.mood == ai_emotion_mood::angry &&
                   judge.mood_tier == ai_emotion_mood_tier::strong ) ||
                 ( mood_before == ai_emotion_mood::angry && intensity_before >= 60 ) ) ) {
        extra_anger += 25.0;
    }
    const int raw_step_anger = apply_dim( state.anger_acc, d_anger_eff,
                                         anger_mult_eff, extra_anger, scale,
                                         cur_op.anger, -10, eff_hostile );

    const bool offense_push = judge.severe_offense ||
                              judge.anger_tier == ai_emotion_opinion_tier::up_slight ||
                              judge.anger_tier == ai_emotion_opinion_tier::up_clear;
    // 解锁条件：第 2~3 次 severe 翻脸（streak_before >= 2），道歉绝不解锁
    const bool allow_final_buffer = ( streak_before >= 2 && offense_push &&
                                     judge.anger_tier != ai_emotion_opinion_tier::down_slight &&
                                     judge.anger_tier != ai_emotion_opinion_tier::down_clear &&
                                     !judge.sincere_apology );

    // 单轮分档区间 + 日窗口剩余额度 + 原生 100 硬顶的统一裁剪（每维只调用一次 refund_acc）。
    // 日窗口只按该步方向扣减剩余额度：额度用尽时夹成 0，绝不把正增量反成负值（反之亦然）。
    const auto clip_step = []( int raw_step, int cur_val, int turn_lo, int turn_hi,
                               int day_lo, int day_hi, int daily_used, bool no_pos_overflow ) {
        if( raw_step == 0 ) {
            return 0;
        }
        int v = clamp_i( raw_step, turn_lo, turn_hi );
        if( v > 0 ) {
            v = std::min( v, std::max( 0, day_hi - daily_used ) );
        } else if( v < 0 ) {
            v = std::max( v, std::min( 0, day_lo - daily_used ) );
        }
        if( no_pos_overflow && cur_val >= 100 && v > 0 ) {
            return 0;
        }
        return v;
    };
    const int trust_turn_lo = severe ? -4 : ( judge.trust_tier == ai_emotion_opinion_tier::down_clear ? -2 : -1 );
    const int trust_turn_hi = ( judge.sincere_care && judge.trust_tier == ai_emotion_opinion_tier::up_clear ) ? 2 : 1;
    const int value_turn_lo = severe ? -3 : ( judge.value_tier == ai_emotion_opinion_tier::down_clear ? -2 : -1 );
    const int value_turn_hi = ( judge.sincere_care && judge.value_tier == ai_emotion_opinion_tier::up_clear ) ? 2 : 1;
    const int fear_turn_lo = judge.fear_tier == ai_emotion_opinion_tier::down_clear ? -2 : -1;
    const int fear_turn_hi = judge.fear_tier == ai_emotion_opinion_tier::up_clear ? 2 : 1;
    const int anger_turn_lo = judge.anger_tier == ai_emotion_opinion_tier::down_clear ? -2 : -1;
    // 未解锁正向单轮：up_clear 或 severe 冲击给 +2，其余 +1（再受安全帽房间裁剪）；解锁后 +4
    const int anger_turn_hi = allow_final_buffer ? 4 :
                              ( judge.anger_tier == ai_emotion_opinion_tier::up_clear || severe ? 2 : 1 );

    res.delta.trust = clip_step( raw_step_trust, cur_op.trust, trust_turn_lo, trust_turn_hi,
                                 -4, 2, state.daily_delta_trust, true );
    res.delta.value = clip_step( raw_step_value, cur_op.value, value_turn_lo, value_turn_hi,
                                 -4, 2, state.daily_delta_value, true );
    res.delta.fear = clip_step( raw_step_fear, cur_op.fear, fear_turn_lo, fear_turn_hi,
                                -3, 2, state.daily_delta_fear, false );
    // 解锁路径豁免 anger 正日上限（负日下限 -2 保留），避免当日已到正上限后翻脸永久失效
    res.delta.anger = clip_step( raw_step_anger, cur_op.anger, anger_turn_lo, anger_turn_hi,
                                 -2, allow_final_buffer ? 1000 : 2, state.daily_delta_anger, false );

    // 本轮安全帽：eff_hostile 用写入前 fear 计算（降 fear 不收紧阈值更不引爆，涨 fear 时亦保持与软夹一致）
    res.hostile_lvl = eff_hostile;
    res.safe_cap = eff_safe_cap;

    if( !allow_final_buffer ) {
        if( res.delta.anger > 0 ) {
            const int room = cur_op.anger >= eff_safe_cap ? 0 : eff_safe_cap - cur_op.anger;
            const int adjusted_anger = std::min( res.delta.anger, room );
            if( adjusted_anger < res.delta.anger ) {
                res.hit_safe_cap = true;
            }
            res.delta.anger = adjusted_anger;
        }
        if( cur_op.anger >= eff_safe_cap && judge.severe_offense ) {
            res.hit_safe_cap = true;
        }
    }
    // 每维只调用一次 refund_acc：被单轮/日窗口/安全帽裁掉的差额回补槽内（满 100 硬顶的正溢出除外）
    refund_acc( state.trust_acc, raw_step_trust, res.delta.trust );
    refund_acc( state.value_acc, raw_step_value, res.delta.value );
    refund_acc( state.fear_acc, raw_step_fear, res.delta.fear );
    refund_acc( state.anger_acc, raw_step_anger, res.delta.anger );

    // daily_delta_* 存档字段范围不变（trust/value [-4,4]、fear [-3,3]、anger [-2,3]），
    // 与当轮 delta 的日窗口约束一致；解锁超额的正 anger 在记录里停在 3
    state.daily_delta_trust = clamp_i( state.daily_delta_trust + res.delta.trust, -4, 4 );
    state.daily_delta_value = clamp_i( state.daily_delta_value + res.delta.value, -4, 4 );
    state.daily_delta_fear = clamp_i( state.daily_delta_fear + res.delta.fear, -3, 3 );
    state.daily_delta_anger = clamp_i( state.daily_delta_anger + res.delta.anger, -2, 3 );

    const int final_anger = cur_op.anger + res.delta.anger;
    res.should_make_angry = allow_final_buffer && res.delta.anger > 0 && final_anger >= flip_line;
    // 预警档位：2 级（忍耐极限）当本轮翻脸，或未翻脸且解锁后到 flip_line-1，或未解锁已在 flip_line-1 且还在涨；
    // 1 级（竭力压火）当 hit_safe_cap，或仍在涨且已到 flip_line-2 附近（解锁/未解锁同判）
    if( res.should_make_angry ) {
        res.near_hostile_warning = true;
        res.warning_level = 2;
    } else if( allow_final_buffer && final_anger >= flip_line - 1 ) {
        res.near_hostile_warning = true;
        res.warning_level = 2;
    } else if( !allow_final_buffer && cur_op.anger >= flip_line - 1 && res.delta.anger > 0 ) {
        res.near_hostile_warning = true;
        res.warning_level = 2;
    } else if( res.hit_safe_cap || ( final_anger >= flip_line - 2 && res.delta.anger > 0 ) ) {
        res.near_hostile_warning = true;
        res.warning_level = std::max( res.warning_level, 1 );
    }
    if( res.near_hostile_warning ) {
        state.last_warn_turn = now_turn;
    }

    // 冒犯连击独立时间戳：severe 或 anger 上升即刷新（不要求已结算出整数 +1）
    if( judge.severe_offense || judge.anger_tier == ai_emotion_opinion_tier::up_slight ||
        judge.anger_tier == ai_emotion_opinion_tier::up_clear ) {
        state.last_offense_turn = now_turn;
    }

    // 第 1 层即时情绪：灵敏基准（35/55/75）+ 同向延续加成 + 负面情绪惯性防洗白
    const bool mood_changed = judge.mood != state.mood;
    const auto mood_tier_base = []( ai_emotion_mood_tier t ) -> double {
        switch( t ) {
            case ai_emotion_mood_tier::slight: return 35.0;
            case ai_emotion_mood_tier::medium: return 55.0;
            case ai_emotion_mood_tier::strong: return 75.0;
            default:                           return 0.0;
        }
    };
    const auto tier_bonus = []( ai_emotion_mood_tier t ) -> int {
        switch( t ) {
            case ai_emotion_mood_tier::slight: return 10;
            case ai_emotion_mood_tier::medium: return 15;
            case ai_emotion_mood_tier::strong: return 20;
            default:                           return 0;
        }
    };
    const bool neg_before = state.mood == ai_emotion_mood::angry ||
                            state.mood == ai_emotion_mood::sad ||
                            state.mood == ai_emotion_mood::afraid;
    const bool judge_neutral_or_pos = judge.mood == ai_emotion_mood::calm ||
                                      judge.mood == ai_emotion_mood::happy ||
                                      judge.mood == ai_emotion_mood::warm ||
                                      judge.mood == ai_emotion_mood::shy ||
                                      judge.mood == ai_emotion_mood::grateful;
    const bool soothe = judge.sincere_apology ||
                        judge.anger_tier == ai_emotion_opinion_tier::down_slight ||
                        judge.anger_tier == ai_emotion_opinion_tier::down_clear;
    // 原负面情绪强度 >=40 且无安抚消气信号、本轮被洗成 calm 或中性/正面：保留原情绪衰减 -20（下限 20）
    const bool inertia_keep = neg_before && intensity_before >= 40 && !soothe &&
                              judge_neutral_or_pos;
    const bool neg_apology_before = state.mood == ai_emotion_mood::angry ||
                                    state.mood == ai_emotion_mood::annoyed ||
                                    state.mood == ai_emotion_mood::sad ||
                                    state.mood == ai_emotion_mood::afraid;
    if( cold_shoulder ) {
        // 冷处理：不走惯性保留，转为轻微烦躁（25~35）
        state.mood = ai_emotion_mood::annoyed;
        if( mood_changed ) {
            state.mood_intensity = 28;
        } else {
            state.mood_intensity = clamp_i( state.mood_intensity - 15, 25, 35 );
        }
    } else if( judge.sincere_apology ) {
        // 真诚道歉是纯降温：最优先作用于原负面情绪，不吃同向加成、不被裁判改成其他情绪
        if( neg_apology_before && intensity_before > 0 ) {
            const int cool_extra = judge.anger_tier == ai_emotion_opinion_tier::down_clear ? 15 :
                                   ( judge.anger_tier == ai_emotion_opinion_tier::down_slight ? 10 : 0 );
            state.mood_intensity = std::max( 0, intensity_before - 35 - cool_extra );
            if( state.mood_intensity <= 0 ) {
                state.mood = ai_emotion_mood::calm;
                state.mood_intensity = 0;
                state.mood_reason.clear();
            } else {
                if( state.mood == ai_emotion_mood::angry && state.mood_intensity < 25 ) {
                    state.mood = ai_emotion_mood::annoyed;
                }
                if( !judge.reason.empty() ) {
                    state.mood_reason = judge.reason;
                }
            }
        } else {
            // 原情绪非负面或强度为 0：保持原情绪与强度；裁判给 warm 且非 none 时温和转 warm
            if( judge.mood == ai_emotion_mood::warm && judge.mood_tier != ai_emotion_mood_tier::none ) {
                state.mood = ai_emotion_mood::warm;
                state.mood_intensity = std::max( state.mood_intensity,
                    static_cast<int>( mood_tier_base( judge.mood_tier ) ) );
            }
            if( !judge.reason.empty() ) {
                state.mood_reason = judge.reason;
            }
        }
    } else if( inertia_keep ) {
        state.mood_intensity = std::max( 20, state.mood_intensity - 20 );
        // 惯性保留原情绪时 mood 与 mood_reason 均不改写
    } else if( judge.mood == ai_emotion_mood::calm ) {
        state.mood = ai_emotion_mood::calm;
        state.mood_intensity = 0;
    } else if( judge.mood_tier == ai_emotion_mood_tier::none ) {
        if( mood_changed ) {
            state.mood = judge.mood;
            state.mood_intensity = 30;
        } else {
            state.mood_intensity = std::max( 25, state.mood_intensity );
        }
    } else {
        double tier_val = mood_tier_base( judge.mood_tier );
        // 心境底色 E 温和调制新刺激基准（不乘残余强度；severe 不调制）
        if( !severe ) {
            const bool neg_stim = judge.mood == ai_emotion_mood::annoyed ||
                                  judge.mood == ai_emotion_mood::angry ||
                                  judge.mood == ai_emotion_mood::sad ||
                                  judge.mood == ai_emotion_mood::afraid;
            const bool pos_stim = judge.mood == ai_emotion_mood::happy ||
                                  judge.mood == ai_emotion_mood::warm ||
                                  judge.mood == ai_emotion_mood::shy ||
                                  judge.mood == ai_emotion_mood::grateful;
            if( neg_stim ) {
                if( ext_morale >= 20 ) {
                    tier_val *= 0.85;
                }
                if( ext_morale <= -20 ) {
                    tier_val *= 1.15;
                }
                if( ai_affection_label( ai_calc_affection( cur_op ) ) == "充满爱意" ) {
                    tier_val *= 0.90;
                }
            } else if( pos_stim && !light_praise ) {
                if( judge.sincere_care && ext_morale < 0 ) {
                    tier_val *= 1.10;
                }
                if( !judge.sincere_care && ext_morale <= -20 ) {
                    tier_val *= 0.80;
                }
            }
        }
        if( mood_changed ) {
            state.mood_intensity = clamp_i( static_cast<int>( std::lround( tier_val ) ), 0, 100 );
        } else {
            state.mood_intensity = clamp_i(
                static_cast<int>( std::max( static_cast<double>( state.mood_intensity ),
                                            std::round( tier_val ) ) ) +
                tier_bonus( judge.mood_tier ), 0, 100 );
        }
        state.mood = judge.mood;
    }

    if( state.mood == ai_emotion_mood::calm ) {
        state.mood_intensity = 0;
        state.mood_reason.clear();
    } else if( !inertia_keep && !judge.sincere_apology ) {
        if( !judge.reason.empty() ) {
            state.mood_reason = judge.reason;
        } else if( mood_changed ) {
            state.mood_reason.clear();
        }
    }

    // 士气偏移推进：calm 归 0；severe 或翻脸当轮直接落目标（豁免限步）；其余每轮最多 ±15
    if( state.mood == ai_emotion_mood::calm ) {
        state.morale_offset = 0;
    } else {
        const int want = static_cast<int>( std::round(
                              ai_emotion_target_morale_offset( state.mood, state.mood_intensity ) ) );
        if( judge.severe_offense || res.should_make_angry ) {
            state.morale_offset = clamp_i( want, -44, 44 );
        } else {
            state.morale_offset = clamp_i( off_before +
                                           clamp_i( want - off_before, -15, 15 ), -44, 44 );
        }
    }

    const bool has_native = res.delta.trust != 0 || res.delta.value != 0 ||
                            res.delta.fear != 0 || res.delta.anger != 0;
    const bool has_acc = std::abs( state.trust_acc - acc_trust_before ) > 1e-6 ||
                         std::abs( state.value_acc - acc_value_before ) > 1e-6 ||
                         std::abs( state.fear_acc - acc_fear_before ) > 1e-6 ||
                         std::abs( state.anger_acc - acc_anger_before ) > 1e-6;
    const bool mood_state_changed = state.mood != mood_before ||
                                    state.mood_intensity != intensity_before;
    res.has_change = mood_state_changed || has_native || has_acc || res.near_hostile_warning;
    if( mood_state_changed || has_native || res.near_hostile_warning ) {
        state.mood_turn = now_turn;
    }
    state.last_eval_turn = now_turn;

    // 事件摘要（仅中文定性描述，不含原生整数；summary 不重复时刻，reason 附在末尾）
    std::string parts;
    const auto add_part = [&]( const std::string &label ) {
        if( label.empty() ) {
            return;
        }
        if( !parts.empty() ) {
            parts += "、";
        }
        parts += label;
    };
    const auto add_nat_part = [&]( const char *label, int d, const char *up_word, const char *down_word ) {
        if( d == 0 ) {
            return;
        }
        add_part( std::string( label ) + ( d > 0 ? up_word : down_word ) );
    };
    if( has_native ) {
        add_nat_part( "信任", res.delta.trust, "上升", "下降" );
        add_nat_part( "价值", res.delta.value, "上升", "下降" );
        add_nat_part( "恐惧", res.delta.fear, "加深", "减轻" );
        add_nat_part( "愤怒", res.delta.anger, "上升", "消减" );
        parts += "，情绪";
        parts += ai_emotion_mood_cn( state.mood );
    } else if( judge.mood_tier != ai_emotion_mood_tier::none || mood_changed ) {
        // 防误导：不再按累积槽余数增减拼「愤怒在积攒/有所平息」等趋势词，只写真实情绪与强度
        parts = std::string( "情绪" ) + ai_emotion_mood_cn( state.mood );
        if( judge.mood_tier != ai_emotion_mood_tier::none ) {
            parts += "（" + std::string( ai_emotion_mood_tier_cn( judge.mood_tier ) ) + "）";
        }
    }
    if( res.warning_level == 2 ) {
        parts += parts.empty() ? "耐心已近极限" : "，耐心已近极限";
    } else if( res.hit_safe_cap ) {
        parts += parts.empty() ? "仍在忍耐" : "，仍在忍耐";
    }
    if( !judge.reason.empty() && !parts.empty() ) {
        parts += "：" + em_clean_line( judge.reason );
    }
    if( !parts.empty() ) {
        const std::string summary = em_clip( parts, 60 );
        res.event_line = anchor_time( now_turn, turns_per_hour ) + " " + summary;
        ai_emotion_event ev;
        ev.turn = now_turn;
        ev.header = anchor_time( now_turn, turns_per_hour );
        ev.summary = summary;
        state.recent_events.push_back( std::move( ev ) );
        while( state.recent_events.size() > k_event_max ) {
            state.recent_events.erase( state.recent_events.begin() );
        }
    }
    return res;
}

npc_opinion ai_emotion_apply_stale_ledger( ai_emotion_state &state, const npc_opinion &cur_op,
        const npc_personality &pers, const ai_emotion_judge_result &judge,
        int now_turn, int now_day, int turns_per_hour, double scale, int ext_morale )
{
    if( scale <= 0.0 ) {
        return npc_opinion{};
    }
    ai_emotion_state tmp = state;
    const ai_emotion_apply_result tres = ai_emotion_apply_judge(
            tmp, cur_op, pers, judge, now_turn, now_day, turns_per_hour, scale, ext_morale );
    if( tres.scale_frozen ) {
        return npc_opinion{};
    }
    if( now_day != state.daily_window_day ) {
        state.daily_window_day = now_day;
        state.daily_delta_trust = 0;
        state.daily_delta_value = 0;
        state.daily_delta_fear = 0;
        state.daily_delta_anger = 0;
    }
    state.daily_delta_trust = clamp_i( state.daily_delta_trust + tres.delta.trust, -4, 4 );
    state.daily_delta_value = clamp_i( state.daily_delta_value + tres.delta.value, -4, 4 );
    state.daily_delta_fear = clamp_i( state.daily_delta_fear + tres.delta.fear, -3, 3 );
    state.daily_delta_anger = clamp_i( state.daily_delta_anger + tres.delta.anger, -2, 3 );
    return tres.delta;
}

std::string ai_emotion_format_prompt_section( const ai_emotion_state &state,
        const npc_opinion &cur_op, const npc_personality &pers, int now_turn, bool proactive )
{
    if( ai_emotion_is_from_future( state, now_turn ) ) {
        return std::string();
    }
    const ai_emotion_state decayed = ai_emotion_preview_state( state, now_turn,
            turns_per_hour_hint() );
    const int p_agg = clamp_i( static_cast<int>( pers.aggression ), -10, 10 );
    const int hostile_lvl = std::max( 3, 20 + cur_op.fear - p_agg );
    const bool notable_acc = std::abs( decayed.trust_acc ) >= 25.0 ||
                             std::abs( decayed.value_acc ) >= 25.0 ||
                             std::abs( decayed.fear_acc ) >= 25.0 ||
                             std::abs( decayed.anger_acc ) >= 20.0;
    if( decayed.mood == ai_emotion_mood::calm && decayed.mood_intensity == 0 &&
        decayed.offense_streak == 0 && !notable_acc && decayed.last_eval_turn == 0 ) {
        return std::string();
    }
    std::string mood_desc = ai_emotion_mood_cn( decayed.mood );
    if( decayed.mood_intensity >= 60 ) {
        mood_desc += "（很强烈）";
    } else if( decayed.mood_intensity >= 30 ) {
        mood_desc += "（明显）";
    } else if( decayed.mood_intensity > 0 ) {
        mood_desc += "（轻微）";
    }
    std::string rel_desc;
    if( notable_acc ) {
        // 先负向/警戒后正向，避免正向信任槽盖住正在堆积的怒火
        if( decayed.trust_acc <= -25.0 || decayed.value_acc <= -25.0 ) {
            rel_desc = "心里对你有了芥蒂";
        } else if( decayed.anger_acc >= 20.0 ) {
            rel_desc = "火气还在积攒";
        } else if( decayed.fear_acc >= 25.0 ) {
            rel_desc = "心里对你多了几分害怕";
        } else if( decayed.trust_acc >= 25.0 || decayed.value_acc >= 25.0 ) {
            rel_desc = "心里更愿意亲近你";
        } else {
            rel_desc = "态度仍在细微变化中";
        }
    } else {
        rel_desc = ai_affection_label( ai_calc_affection( cur_op ) );
    }
    // 这段 prompt 写给 NPC 本人，用第二人称或无人称，不写死第三人称「她」
    std::string patience;
    if( decayed.offense_streak >= 3 || cur_op.anger >= hostile_lvl - 1 ) {
        patience = "已接近忍耐极限";
    } else if( decayed.offense_streak > 0 || cur_op.anger >= hostile_lvl - 3 ) {
        patience = "你的耐心已不如从前";
    }

    if( proactive ) {
        std::string out = "你此刻情绪" + mood_desc;
        if( !decayed.mood_reason.empty() ) {
            out += "（" + em_clip( decayed.mood_reason, k_reason_max_chars ) + "）";
        }
        out += "，对玩家的态度：" + rel_desc;
        if( !patience.empty() ) {
            out += "；" + patience;
        }
        out += "，按此刻情绪回应\n";
        return out;
    }

    std::string out = "# 此刻情绪与关系状态\n";
    out += "- 长期关系底子：" + ai_affection_label( ai_calc_affection( cur_op ) ) +
           "（稳定的关系基础，不因一时情绪轻易改变）\n";
    out += "- 此刻即时情绪：" + mood_desc + "\n";
    if( !decayed.mood_reason.empty() ) {
        out += "- 情绪来由：" + em_clip( decayed.mood_reason, k_reason_max_chars ) + "\n";
    }
    if( notable_acc ) {
        out += "- 关系趋势：" + rel_desc + "\n";
    }
    if( !patience.empty() ) {
        out += "- 忍耐状态：" + patience + "\n";
    }
    out += "- 演绎要求：本轮语气、亲疏分寸与身体边界优先按此刻即时情绪与忍耐状态表现；上方身体状态中的「心情」数值正反映了你此刻的整体心情好坏，可与这里的即时情绪相互印证。长期关系好只代表彼此熟悉、事后更容易和好，不代表此刻可以无视对方当下的抗拒与情绪；若此刻情绪为生气、烦躁或害怕，应真实表现抗拒与不满，但表现方式贴合你自己的性格与说话习惯（例如克制内敛的人更可能沉默疏远、语气冷淡，直率急躁的人更可能直接呛声或发火），不必套用统一反应，也不必把一时情绪直接等同于彻底否定长期感情。\n";
    return out;
}

ai_emotion_state ai_emotion_parse_text( const std::string &text )
{
    ai_emotion_state st;
    std::istringstream in( text );
    std::string line;
    bool in_event = false;
    bool has_last_decay = false;
    bool has_last_offense = false;
    ai_emotion_event ev;
    const auto flush_event = [&]() {
        // 旧脏 header 自动清洗：有回合号的事件按原版时间轴重算时刻（修复历史「8778时25分」）
        if( ev.turn > 0 ) {
            ev.header = anchor_time( ev.turn, turns_per_hour_hint() );
        }
        if( ev.turn > 0 || !ev.header.empty() || !ev.summary.empty() ) {
            st.recent_events.push_back( std::move( ev ) );
        }
        ev = ai_emotion_event();
    };
    while( std::getline( in, line ) ) {
        if( !line.empty() && line.back() == '\r' ) {
            line.pop_back();
        }
        const std::string t = em_trim( line );
        if( t.empty() || t[0] == '#' ) {
            continue;
        }
        const bool event_sep = t.rfind( "==== 事件", 0 ) == 0 || t == "====";
        if( event_sep ) {
            if( in_event ) {
                flush_event();
            }
            in_event = true;
            continue;
        }
        std::string val;
        bool ok = false;
        if( in_event ) {
            if( em_key_value( t, "回合", val ) ) {
                ev.turn = std::max( 0, ai_parse_first_int( val, &ok ) );
            } else if( em_key_value( t, "时刻", val ) ) {
                ev.header = em_clip( val, 40 );
            } else if( em_key_value( t, "摘要", val ) ) {
                ev.summary = em_clip( val, 80 );
            }
            continue;
        }
        if( em_key_value( t, "情绪", val ) ) {
            const auto m = ai_emotion_mood_from_string( val );
            if( m ) {
                st.mood = *m;
            }
        } else if( em_key_value( t, "情绪强度", val ) ) {
            st.mood_intensity = clamp_i( ai_parse_first_int( val, &ok ), 0, 100 );
        } else if( em_key_value( t, "士气偏移", val ) ) {
            st.morale_offset = clamp_i( ai_parse_first_int( val, &ok ), -44, 44 );
        } else if( em_key_value( t, "情绪来由", val ) ) {
            st.mood_reason = em_clip( val, k_reason_max_chars );
        } else if( em_key_value( t, "情绪回合", val ) ) {
            st.mood_turn = std::max( 0, ai_parse_first_int( val, &ok ) );
        } else if( em_key_value( t, "衰减回合", val ) ) {
            st.last_decay_turn = std::max( 0, ai_parse_first_int( val, &ok ) );
            has_last_decay = true;
        } else if( em_key_value( t, "上次判定回合", val ) ) {
            st.last_eval_turn = std::max( 0, ai_parse_first_int( val, &ok ) );
        } else if( em_key_value( t, "连续冒犯", val ) ) {
            st.offense_streak = clamp_i( ai_parse_first_int( val, &ok ), 0, 10 );
        } else if( em_key_value( t, "夸奖连击", val ) ) {
            st.praise_chain = clamp_i( ai_parse_first_int( val, &ok ), 0, 10 );
        } else if( em_key_value( t, "夸奖签名", val ) ) {
            st.last_praise_sig = clamp_i( ai_parse_first_int( val, &ok ), -1, 1000000 );
        } else if( em_key_value( t, "上次冒犯回合", val ) ) {
            st.last_offense_turn = std::max( 0, ai_parse_first_int( val, &ok ) );
            has_last_offense = true;
        } else if( em_key_value( t, "上次预警回合", val ) ) {
            st.last_warn_turn = std::max( 0, ai_parse_first_int( val, &ok ) );
        } else if( em_key_value( t, "单日窗口", val ) ) {
            st.daily_window_day = std::max( 0, ai_parse_first_int( val, &ok ) );
        } else if( em_key_value( t, "单日信任变化", val ) ) {
            st.daily_delta_trust = clamp_i( ai_parse_first_int( val, &ok ), -4, 4 );
        } else if( em_key_value( t, "单日价值变化", val ) ) {
            st.daily_delta_value = clamp_i( ai_parse_first_int( val, &ok ), -4, 4 );
        } else if( em_key_value( t, "单日戒备变化", val ) ) {
            st.daily_delta_fear = clamp_i( ai_parse_first_int( val, &ok ), -3, 3 );
        } else if( em_key_value( t, "单日怒意变化", val ) ) {
            st.daily_delta_anger = clamp_i( ai_parse_first_int( val, &ok ), -2, 3 );
        } else if( em_key_value( t, "信任累积", val ) ) {
            double d = 0.0;
            if( em_parse_double( val, d ) ) {
                st.trust_acc = clamp_d( d, -k_acc_parse_limit, k_acc_parse_limit );
            }
        } else if( em_key_value( t, "价值累积", val ) ) {
            double d = 0.0;
            if( em_parse_double( val, d ) ) {
                st.value_acc = clamp_d( d, -k_acc_parse_limit, k_acc_parse_limit );
            }
        } else if( em_key_value( t, "戒备累积", val ) ) {
            double d = 0.0;
            if( em_parse_double( val, d ) ) {
                st.fear_acc = clamp_d( d, -k_acc_parse_limit, k_acc_parse_limit );
            }
        } else if( em_key_value( t, "怒意累积", val ) ) {
            double d = 0.0;
            if( em_parse_double( val, d ) ) {
                st.anger_acc = clamp_d( d, -k_acc_parse_limit, k_acc_parse_limit );
            }
        }
    }
    if( !has_last_decay ) {
        st.last_decay_turn = st.mood_turn;
    }
    if( !has_last_offense ) {
        st.last_offense_turn = st.mood_turn;
    }
    if( st.mood == ai_emotion_mood::calm ) {
        st.mood_intensity = 0;
    }
    if( in_event ) {
        flush_event();
    }
    while( st.recent_events.size() > k_event_max ) {
        st.recent_events.erase( st.recent_events.begin() );
    }
    return st;
}

std::string ai_emotion_serialize_text( const ai_emotion_state &state,
                                       const std::string &npc_name, int npc_id )
{
    // classic locale 保证数字不带千分位逗号
    std::ostringstream out;
    out.imbue( std::locale::classic() );
    out << "# AI 情绪与关系状态：" << npc_name << "（NPC ID " << npc_id << "）\n";
    out << "# 可直接编辑，# 开头为注释；纯文本持有，不占 NPC 存档 JSON\n";
    out << "# 累积槽范围 -300~300，满 ±100 结算原生 ±1 并保留余数（被安全帽/日上限拦截的余量回补保留）\n";
    out << "# 格式版本: 1\n";
    out << "情绪: " << ai_emotion_mood_name( state.mood ) << "\n";
    out << "情绪强度: " << ( state.mood == ai_emotion_mood::calm ? 0 : state.mood_intensity ) << "\n";
    out << "士气偏移: " << state.morale_offset << "\n";
    out << "情绪来由: " << em_clip( state.mood_reason, k_reason_max_chars ) << "\n";
    out << "情绪回合: " << state.mood_turn << "\n";
    out << "衰减回合: " << state.last_decay_turn << "\n";
    out << "上次判定回合: " << state.last_eval_turn << "\n";
    out << "连续冒犯: " << state.offense_streak << "\n";
    out << "夸奖连击: " << state.praise_chain << "\n";
    out << "夸奖签名: " << state.last_praise_sig << "\n";
    out << "上次冒犯回合: " << state.last_offense_turn << "\n";
    out << "上次预警回合: " << state.last_warn_turn << "\n";
    out << "单日窗口: " << state.daily_window_day << "\n";
    out << "单日信任变化: " << state.daily_delta_trust << "\n";
    out << "单日价值变化: " << state.daily_delta_value << "\n";
    out << "单日戒备变化: " << state.daily_delta_fear << "\n";
    out << "单日怒意变化: " << state.daily_delta_anger << "\n";
    out << std::fixed << std::setprecision( 4 );
    out << "信任累积: " << state.trust_acc << "\n";
    out << "价值累积: " << state.value_acc << "\n";
    out << "戒备累积: " << state.fear_acc << "\n";
    out << "怒意累积: " << state.anger_acc << "\n";
    for( const ai_emotion_event &e : state.recent_events ) {
        out << "==== 事件\n";
        out << "回合: " << e.turn << "\n";
        out << "时刻: " << e.header << "\n";
        out << "摘要: " << e.summary << "\n";
    }
    return out.str();
}

ai_emotion_load_result ai_emotion_load_via_path( const std::filesystem::path &path )
{
    ai_emotion_load_result res;
    std::error_code ec;
    if( !std::filesystem::exists( path, ec ) || ec ) {
        res.status = ai_emotion_load_status::missing;
        return res;
    }
    std::ifstream in( path, std::ios::binary );
    if( !in.is_open() ) {
        res.status = ai_emotion_load_status::io_error;
        res.error = "情绪状态文件无法打开：" + path.u8string();
        ai_memory_log( res.error );
        return res;
    }
    const std::string text( ( std::istreambuf_iterator<char>( in ) ),
                            std::istreambuf_iterator<char>() );
    if( in.bad() ) {
        res.status = ai_emotion_load_status::io_error;
        res.error = "情绪状态文件读取流错误：" + path.u8string();
        ai_memory_log( res.error );
        return res;
    }
    res.status = ai_emotion_load_status::ok;
    res.raw_text = text;
    res.state = ai_emotion_parse_text( text );
    if( !ai_file_stamp_capture( path, res.stamp ) ) {
        res.status = ai_emotion_load_status::io_error;
        res.error = "情绪状态 stamp 捕获失败：" + path.u8string();
        res.raw_text.clear();
        ai_memory_log( res.error );
    }
    return res;
}

static bool em_read_file_text( const std::filesystem::path &path, std::string &out )
{
    std::ifstream in( path, std::ios::binary );
    if( !in.is_open() ) {
        return false;
    }
    out.assign( std::istreambuf_iterator<char>( in ), std::istreambuf_iterator<char>() );
    return !in.bad();
}

bool ai_emotion_save_via_path( const std::filesystem::path &path,
                               const ai_emotion_state &state,
                               const std::string &npc_name, int npc_id,
                               const ai_file_stamp_snapshot *expected_stamp,
                               const std::string *expected_raw,
                               bool file_existed_at_load, bool force,
                               bool window_explicit )
{
    std::error_code ec;
    const bool exists_now = std::filesystem::exists( path, ec ) && !ec;
    if( !force ) {
        if( window_explicit || expected_stamp != nullptr || expected_raw != nullptr || file_existed_at_load ) {
            // 显式预期窗口：核对存在性 + stamp + 完整文本三重一致
            if( exists_now != file_existed_at_load ) {
                ai_memory_log( "情绪状态文件存在性在读写窗口内改变，放弃落盘：" + path.u8string() );
                return false;
            }
            if( exists_now ) {
                if( expected_stamp != nullptr && !ai_file_stamp_matches( path, *expected_stamp ) ) {
                    ai_memory_log( "情绪状态文件 stamp 在读写窗口内改变，放弃落盘：" + path.u8string() );
                    return false;
                }
                if( expected_raw != nullptr ) {
                    std::string cur_text;
                    if( !em_read_file_text( path, cur_text ) || cur_text != *expected_raw ) {
                        ai_memory_log( "情绪状态文件内容在读写窗口内被外部手改，放弃落盘：" +
                                       path.u8string() );
                        return false;
                    }
                }
            }
        } else {
            // 旧式直写兜底：即时 load 后再核一次 stamp 与 raw
            const ai_emotion_load_result lr = ai_emotion_load_via_path( path );
            if( lr.status == ai_emotion_load_status::io_error ) {
                ai_memory_log( "情绪状态文件读取失败，拒绝覆写：" + path.u8string() );
                return false;
            }
            if( lr.status == ai_emotion_load_status::ok ) {
                std::string cur_text;
                if( !ai_file_stamp_matches( path, lr.stamp ) ||
                    !em_read_file_text( path, cur_text ) || cur_text != lr.raw_text ) {
                    ai_memory_log( "情绪状态文件在读写窗口内被外部修改，放弃本轮落盘：" +
                                   path.u8string() );
                    return false;
                }
            }
        }
    }
    const std::string text = ai_emotion_serialize_text( state, npc_name, npc_id );
    return ai_atomic_write( path, [&]( std::ofstream & out ) {
        out.imbue( std::locale::classic() );
        out << text;
    } );
}

std::filesystem::path ai_emotion_path( npc &who )
{
    const std::filesystem::path mem = ai_memory_file( who );
    const std::string base = mem.stem().u8string();
    const std::string id_str = std::to_string( who.getID().get_value() );
    const std::filesystem::path plain = mem.parent_path() /
                                        std::filesystem::u8path( base + "_emotion.txt" );
    const std::string header_tag = "# AI 情绪与关系状态：";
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
                   std::filesystem::u8path( base + "_" + id_str + "_emotion.txt" );
        }
    }
    return plain;
}

namespace
{

struct ai_emotion_flight {
    network::RequestId req_id = 0;
    ai_emotion_job job;
    std::string model_name;
    long long elapsed_ms = 0;
};

struct ai_emotion_channel {
    std::deque<ai_emotion_job> queue;
    bool has_inflight = false;
    ai_emotion_flight inflight;
    ai_emotion_ui_status ui;
    std::string pending_ui_notice;   // 每会话一次提示（如检测到未来记录回档），由下次 poll 抛出
    int next_reply_seq = 0;          // 本进程内已分配的最大回复序号（只存内存，不落盘）
    int last_settled_reply_seq = 0;  // 已入账的最新一轮 reply_seq 水位
};

// key 为 npc_id.get_value()，只存 character_id 与纯数据，绝不缓存裸 npc*
std::map<int, ai_emotion_channel> g_emotion_channels;
// 每个 NPC 最近若干轮纯文本对话背景（剥离表情标签与时间戳前缀），随 job 拷贝给裁判
std::map<int, std::deque<std::pair<std::string, std::string>>> g_recent_rounds;
constexpr size_t k_recent_rounds_max = 6;
// 每会话记录已提示过回档的 NPC，避免反复刷屏
std::map<int, bool> g_rollback_prompted;

// 不可继续自由对话的态度：包含 is_enemy()（KILL / FLEE / FLEE_TEMP）以及 MUG / WAIT_FOR_LEAVE；
// 文案通过 em_hostile_block_reason 对 FLEE_TEMP 畏惧退避与其他永久敌对另行区分。
bool em_is_hard_hostile( const npc &who )
{
    const npc_attitude att = who.get_attitude();
    return who.is_enemy() || att == NPCATT_MUG || att == NPCATT_WAIT_FOR_LEAVE;
}

std::string em_hostile_block_reason( const npc &who )
{
    const npc_attitude att = who.get_attitude();
    if( att == NPCATT_FLEE_TEMP || att == NPCATT_FLEE ) {
        return "对方正畏惧退避（暂时逃离中，退避期间无法搭话）";
    }
    if( att == NPCATT_MUG || att == NPCATT_WAIT_FOR_LEAVE ) {
        return "对方正处于胁迫/抢劫对峙状态，无法自由交谈";
    }
    return "对方已与你彻底敌对，拒绝继续交谈";
}

// 和平翻脸（裁决 §1 + 终审修正 C）：绝不调用 npc::make_angry()，绝不改任何 my_fac 声望字段。
// 盟友先按原生解散队友干净子集脱离跟随与阵营：
// - game::remove_npc_follower（game.cpp:1882-1886）擦除 g 与 u 的 follower_ids；
// - job.clear_all_priorities() 与 mission = NPC_MISSION_NULL（参照 talk_function::leave 的
//   npctalk_funcs.cpp:956,960,970 与 game::reset_npc_dispositions 的 game.cpp:3477），避免同伴任务标记残留；
// - set_fac( faction_no_faction )（npc.cpp:848-864 与官方解散 game.cpp:3480、入队 game.cpp:1891 对偶）：
//   只改 my_fac/fac_id 归属与随身物 owner（apply_ownership_to_inv），不改 likes_u/respects_u/trusts_u 数值，
//   确保即使翻成 FLEE_TEMP，24h 退避结束后 is_player_ally()（npc.cpp:2479 看 my_fac）也不会恢复同盟。
void em_turn_hostile_peaceful( npc &who )
{
    if( who.get_attitude() == NPCATT_KILL || who.get_attitude() == NPCATT_MUG ) {
        return;
    }
    if( g != nullptr ) {
        g->remove_npc_follower( who.getID() );
    }
    who.job.clear_all_priorities();
    who.mission = NPC_MISSION_NULL;
    who.set_fac( faction_id( "no_faction" ) );
    if( who.op_of_u.fear > 10 + who.personality.aggression + who.personality.bravery ) {
        who.set_attitude( NPCATT_FLEE_TEMP );
    } else {
        who.set_attitude( NPCATT_KILL );
    }
}

void em_log_line( const std::string &line )
{
    std::ofstream log( ai_chat_log_path(), std::ios::app );
    if( log.is_open() ) {
        log << line << "\n";
    }
}

int em_total_queued()
{
    int total = 0;
    for( const auto &kv : g_emotion_channels ) {
        total += static_cast<int>( kv.second.queue.size() );
    }
    return total;
}

void em_refresh_channel_counts( ai_emotion_channel &ch )
{
    ch.ui.active_count = ch.has_inflight ? 1 : 0;
    ch.ui.queued_count = static_cast<int>( ch.queue.size() );
    if( ch.ui.state != ai_emotion_ui_status::failed ) {
        if( ch.has_inflight ) {
            ch.ui.state = ai_emotion_ui_status::pending;
        } else if( !ch.queue.empty() ) {
            ch.ui.state = ai_emotion_ui_status::queued;
        } else {
            ch.ui.state = ai_emotion_ui_status::idle;
        }
    }
}

// 单飞派发：发起一条非流式裁判请求并登记 RequestId
bool em_dispatch_job( ai_emotion_channel &ch, const ai_emotion_job &job,
                      const network::RequestConfig &cfg, std::string &err )
{
    std::string sys;
    std::string user;
    ai_emotion_build_judge_prompts( job.npc_name, job.context_summary,
                                    job.player_msg, job.npc_reply, job.recent_turns, sys, user );
    const network::RequestId id = network::start_pollinations_request( sys, {}, user, cfg );
    if( id == 0 ) {
        err = "无法创建网络请求（curl 初始化失败）";
        return false;
    }
    ch.has_inflight = true;
    ch.inflight = ai_emotion_flight{ id, job, cfg.model, 0 };
    em_refresh_channel_counts( ch );
    return true;
}

// 派发队首下一条未发任务；配置失效时清空剩余未发队列，避免卡死反复重试
void em_drain_next( ai_emotion_channel &ch, std::vector<ai_emotion_poll_notice> *out_notices )
{
    em_refresh_channel_counts( ch );
    if( ch.has_inflight || ch.queue.empty() ) {
        return;
    }
    network::RequestConfig cfg;
    std::string missing;
    if( !ai_emotion_config( cfg, missing ) ) {
        const ai_emotion_job dropped = ch.queue.front();
        ch.queue.clear();
        ch.ui.state = ai_emotion_ui_status::failed;
        ch.ui.last_error = "缺少「" + missing + "」";
        em_log_line( "[情绪评估] 配置失效，清空 " + dropped.npc_name + " 的剩余未发队列" );
        if( out_notices ) {
            ai_emotion_poll_notice n;
            n.npc_id = dropped.npc_id;
            n.npc_name = dropped.npc_name;
            n.npc_is_male = dropped.npc_is_male;
            n.failed = true;
            n.fail_reason = "情绪评估未配置（缺少「" + missing + "」）";
            n.text = "情绪评估未配置（缺少「" + missing + "」），后台队列已清空";
            out_notices->push_back( n );
        }
        return;
    }
    while( !ch.queue.empty() && !ch.has_inflight ) {
        const ai_emotion_job next = ch.queue.front();
        ch.queue.pop_front();
        std::string err;
        if( em_dispatch_job( ch, next, cfg, err ) ) {
            ch.ui.state = ai_emotion_ui_status::pending;
            ch.ui.last_error.clear();
            break;
        }
        ch.ui.state = ai_emotion_ui_status::failed;
        ch.ui.last_error = err;
        em_log_line( "[情绪评估] 派发失败：" + next.npc_name + " " + err );
        if( out_notices ) {
            ai_emotion_poll_notice n;
            n.npc_id = next.npc_id;
            n.npc_name = next.npc_name;
            n.npc_is_male = next.npc_is_male;
            n.failed = true;
            n.fail_reason = "情绪评估请求未能发出";
            n.text = "情绪评估请求未能发出";
            out_notices->push_back( n );
        }
    }
    em_refresh_channel_counts( ch );
}

// 对单个终态结果做主线程安全结算：所有分支都不抛异常，写盘成功后才改原生 op_of_u
void em_settle_completed( ai_emotion_channel &ch, const ai_emotion_job &job,
                          const std::string &model_name, const network::RequestResult &nres,
                          std::vector<ai_emotion_poll_notice> *out_notices )
{
    ai_emotion_poll_notice notice;
    notice.npc_id = job.npc_id;
    notice.npc_name = job.npc_name;
    notice.npc_is_male = job.npc_is_male;

    auto fail = [&]( const std::string &reason ) {
        ch.ui.state = ai_emotion_ui_status::failed;
        ch.ui.last_error = em_clip( reason, 160 );
        notice.failed = true;
        notice.fail_reason = reason;
        notice.text = job.npc_name + "：" + reason + "（关系数值未变）";
        em_log_line( "[情绪评估] [" + model_name + "] " + job.npc_name + " 失败：" + reason +
                     "，关系数值未变" );
        if( out_notices ) {
            out_notices->push_back( notice );
        }
    };

    npc *who = g != nullptr ? g->find_npc( job.npc_id ) : nullptr;
    if( who == nullptr ) {
        const size_t dropped = ch.queue.size();
        ch.queue.clear();
        ch.ui.last_error = "NPC 已不存在";
        ch.ui.state = ai_emotion_ui_status::failed;
        em_log_line( "[情绪评估] NPC " + job.npc_name + " 不存在，丢弃结果及剩余 " +
                     std::to_string( dropped ) + " 条队列" );
        notice.failed = true;
        notice.fail_reason = "已不在当前世界，情绪结果已丢弃";
        notice.text = job.npc_name + " 已不在当前世界，情绪结果已丢弃";
        if( out_notices ) {
            out_notices->push_back( notice );
        }
        return;
    }
    if( em_is_hard_hostile( *who ) ) {
        // 非本次结算导致的不可交谈（外部战斗/偷窃/先前翻脸等）：取消任务而非评估服务故障，
        // 不设 failed / rollback_blocked，保持侧栏不显示评估失败态。
        const size_t dropped = ch.queue.size();
        ch.queue.clear();
        ch.ui.last_error.clear();
        ch.ui.state = ai_emotion_ui_status::idle;
        em_refresh_channel_counts( ch );
        ch.ui.state = ai_emotion_ui_status::idle;
        em_log_line( "[情绪评估] NPC " + job.npc_name + " 已不可交谈，取消结果及剩余 " +
                     std::to_string( dropped ) + " 条队列" );
        notice.failed = false;
        notice.rollback_blocked = false;
        notice.settled = false;
        notice.triggered_hostile = true;
        notice.text = job.npc_name + " " + em_hostile_block_reason( *who ) + "，剩余情绪评估已取消";
        if( out_notices ) {
            out_notices->push_back( notice );
        }
        return;
    }

    const int now_turn = to_turn<int>( calendar::turn );
    if( now_turn < job.turn ) {
        notice.rollback_blocked = true;
        notice.text = job.npc_name + "：时间线已回退，本次情绪评估结果已丢弃";
        em_log_line( string_format( "[情绪评估] 回档保护：now_turn=%d < job.turn=%d（%s），丢弃结果不写入",
                                    now_turn, job.turn, job.npc_name ) );
        if( out_notices ) {
            out_notices->push_back( notice );
        }
        return;
    }

    if( nres.http_code < 200 || nres.http_code >= 300 ) {
        std::string detail = nres.error_message;
        const std::string body_detail = ai_emotion_extract_http_error_detail( nres.response_body );
        if( !body_detail.empty() ) {
            detail = detail.empty() ? body_detail : ( detail + "：" + body_detail );
        }
        if( detail.empty() ) {
            detail = "请求未成功（检查情绪评估API地址与模型名称）";
        }
        fail( string_format( "HTTP %d（%s）", nres.http_code, em_clip( detail, 140 ).c_str() ) );
        return;
    }

    std::string finish_reason;
    const std::string body = network::parse_pollinations_response(
                                 nres.response_body, false, nullptr, nullptr, nullptr, nullptr,
                                 &finish_reason );
    const std::string raw = ai_strip_think_tags( body );
    ai_log_finish_reason( "[情绪评估]", finish_reason );

    ai_emotion_judge_result judge;
    std::string perr;
    if( !ai_emotion_parse_judge_json( raw, finish_reason, judge, perr ) ) {
        fail( "判定解析未通过：" + perr );
        return;
    }

    const std::filesystem::path path = ai_emotion_path( *who );
    const ai_emotion_load_result lr = ai_emotion_load_via_path( path );
    if( lr.status == ai_emotion_load_status::io_error ) {
        notice.io_error = true;
        fail( "情绪状态文件读取失败，拒绝写入" );
        return;
    }
    if( ai_emotion_is_from_future( lr.state, now_turn ) ) {
        notice.rollback_blocked = true;
        notice.text = job.npc_name + "：情绪记录晚于当前时间线，已跳过本次结算";
        em_log_line( "[情绪评估] 回档保护：" + job.npc_name + " 的 _emotion.txt 状态来自未来，拒绝写入" );
        if( out_notices ) {
            out_notices->push_back( notice );
        }
        return;
    }
    // 过期判定：纯内存水位比较；无 reply_seq 的旧路径退回 job.turn 比较
    const bool stale_job = job.reply_seq > 0
                           ? ( ch.last_settled_reply_seq > 0 && job.reply_seq < ch.last_settled_reply_seq )
                           : ( job.turn < lr.state.last_eval_turn );

    const double scale = static_cast<double>( ai_cfg::get_float( ai_cfg::OPT_EMOTION_SCALE ) );
    const int turns_per_hour = std::max( 1, to_turns<int>( 1_hours ) );
    const int job_day = job.day > 0 ? job.day : to_days<int>( time_point::from_turn( job.turn ) - calendar::turn_zero );
    const int ext_morale_now = who->get_morale_level_excluding( morale_ai_emotion );

    if( stale_job ) {
        // 过期轮次：只入账四维 delta，不改当前心情/偏移/余数槽/立绘，不翻脸不预警
        ai_emotion_state st = lr.state;
        const npc_opinion delta = ai_emotion_apply_stale_ledger(
                                      st, who->op_of_u, who->personality, judge, job.turn, job_day,
                                      turns_per_hour, scale, ext_morale_now );
        const ai_file_stamp_snapshot *stamp_ptr = lr.status == ai_emotion_load_status::ok ? &lr.stamp : nullptr;
        const std::string *raw_ptr = lr.status == ai_emotion_load_status::ok ? &lr.raw_text : nullptr;
        if( !ai_emotion_save_via_path( path, st, who->get_name(), job.npc_id.get_value(),
                                       stamp_ptr, raw_ptr, lr.status == ai_emotion_load_status::ok,
                                       false, true ) ) {
            notice.io_error = true;
            fail( "情绪记录文件刚被外部改动，未覆盖你的修改" );
            return;
        }
        who->op_of_u += delta;
        em_log_line( string_format( "[情绪评估] 过期任务只入账四维：job.reply_seq=%d < settled=%d（%s）",
                                    job.reply_seq, ch.last_settled_reply_seq, job.npc_name ) );
        ch.ui.last_error.clear();
        ch.ui.state = ai_emotion_ui_status::idle;
        notice.settled = true;
        notice.stale_ledger_only = true;
        notice.superseded_drop = false;
        notice.has_change = delta.trust != 0 || delta.value != 0 ||
                            delta.fear != 0 || delta.anger != 0;
        notice.mood = st.mood;
        notice.mood_intensity = st.mood_intensity;
        notice.mood_reason = st.mood_reason;
        notice.delta_trust = delta.trust;
        notice.delta_value = delta.value;
        notice.delta_fear = delta.fear;
        notice.delta_anger = delta.anger;
        notice.warning_level = 0;
        notice.triggered_hostile = false;
        notice.flip_angry = false;
        notice.severe_offense = false;
        notice.reply_seq = job.reply_seq;
        notice.tag_slot = -1;
        notice.tag_label.clear();
        if( out_notices ) {
            out_notices->push_back( notice );
        }
        return;
    }

    ai_emotion_state st = lr.state;
    const ai_emotion_apply_result res = ai_emotion_apply_judge(
        st, who->op_of_u, who->personality, judge, job.turn, job_day, turns_per_hour, scale, ext_morale_now );
    if( res.scale_frozen || scale <= 0.0 ) {
        em_log_line( "[情绪评估] 变化倍率为 0，冻结结算：" + job.npc_name );
        notice.text = job.npc_name + "：情绪变化倍率为 0，本次未改动";
        if( out_notices ) {
            out_notices->push_back( notice );
        }
        return;
    }

    // 先原子写盘（带 load 时的 stamp 与完整文本做真实窗口校验），写盘失败绝不改原生状态。
    // 仅本条失败：保留 ch.queue，由外层 em_drain_next 继续后续任务。
    const ai_file_stamp_snapshot *stamp_ptr = lr.status == ai_emotion_load_status::ok ? &lr.stamp : nullptr;
    const std::string *raw_ptr = lr.status == ai_emotion_load_status::ok ? &lr.raw_text : nullptr;
    if( !ai_emotion_save_via_path( path, st, who->get_name(), job.npc_id.get_value(),
                                   stamp_ptr, raw_ptr, lr.status == ai_emotion_load_status::ok,
                                   false, true ) ) {
        notice.io_error = true;
        fail( "情绪记录文件刚被外部改动，未覆盖你的修改" );
        return;
    }

    who->op_of_u += res.delta;
    if( job.reply_seq > 0 ) {
        ch.last_settled_reply_seq = job.reply_seq;
    }
    // 本轮情绪变化立即投影进原版 morale（官方简中「心情」），翻脸也照常写入
    ai_emotion_sync_npc_morale( *who, st, now_turn );
    if( res.should_make_angry ) {
        em_turn_hostile_peaceful( *who );
    }
    notice.triggered_hostile = em_is_hard_hostile( *who );

    ch.ui.last_error.clear();
    ch.ui.state = ai_emotion_ui_status::idle;
    ch.ui.last_event_line = res.event_line;
    ch.ui.last_warning_level = res.warning_level;

    notice.settled = true;
    notice.stale_ledger_only = false;
    notice.severe_offense = judge.severe_offense;
    notice.flip_angry = res.should_make_angry;
    notice.reply_seq = job.reply_seq;
    notice.tag_slot = job.tag_slot;
    notice.tag_label = job.tag_label;
    notice.has_change = res.has_change;
    notice.warning_level = res.warning_level;
    notice.mood = st.mood;
    notice.mood_intensity = st.mood_intensity;
    notice.mood_reason = st.mood_reason;
    notice.delta_trust = res.delta.trust;
    notice.delta_value = res.delta.value;
    notice.delta_fear = res.delta.fear;
    notice.delta_anger = res.delta.anger;
    notice.trust_acc = st.trust_acc;
    notice.value_acc = st.value_acc;
    notice.fear_acc = st.fear_acc;
    notice.anger_acc = st.anger_acc;

    // notice.text 供主地图消息栏使用：只写中文定性描述（UI 对话流行另在派发 helper 里组数字）
    std::string cn_parts;
    const auto add_cn = [&]( const char *label, int d, const char *up_word, const char *down_word ) {
        if( d == 0 ) {
            return;
        }
        if( !cn_parts.empty() ) {
            cn_parts += "、";
        }
        cn_parts += std::string( label ) + ( d > 0 ? up_word : down_word );
    };
    add_cn( "信任", res.delta.trust, "上升", "下降" );
    add_cn( "价值", res.delta.value, "上升", "下降" );
    add_cn( "恐惧", res.delta.fear, "加深", "减轻" );
    add_cn( "愤怒", res.delta.anger, "上升", "消减" );
    notice.text = job.npc_name + "此刻" + std::string( ai_emotion_mood_cn( st.mood ) );
    if( !cn_parts.empty() ) {
        notice.text += "（" + cn_parts + "）";
    }
    if( res.warning_level == 2 && !notice.triggered_hostile ) {
        notice.text += "，耐心已近极限！";
    } else if( res.warning_level == 1 || res.hit_safe_cap ) {
        notice.text += "，已在竭力忍耐";
    }
    if( notice.triggered_hostile ) {
        notice.text += "，已忍无可忍翻脸";
    }

    em_log_line( string_format(
                     "[情绪评估] [%s] %s mood=%s/%s judge=(%s,%s,%s,%s) sev=%d apo=%d "
                     "delta=(%d,%d,%d,%d) hostile=%d cap=%d warn=%d angry=%d http=%d elapsed=%lldms 正文=%s",
                     model_name, job.npc_name, ai_emotion_mood_name( judge.mood ),
                     ai_emotion_mood_tier_name( judge.mood_tier ),
                     ai_emotion_opinion_tier_name( judge.trust_tier ),
                     ai_emotion_opinion_tier_name( judge.value_tier ),
                     ai_emotion_opinion_tier_name( judge.fear_tier ),
                     ai_emotion_opinion_tier_name( judge.anger_tier ),
                     judge.severe_offense ? 1 : 0, judge.sincere_apology ? 1 : 0,
                     res.delta.trust, res.delta.value, res.delta.fear, res.delta.anger,
                     res.hostile_lvl, res.safe_cap, res.warning_level,
                     notice.triggered_hostile ? 1 : 0, nres.http_code, nres.elapsed_ms,
                     judge.reason ) );
    if( out_notices ) {
        out_notices->push_back( notice );
    }
}

} // namespace

std::vector<ai_emotion_job> ai_emotion_cap_queue( std::deque<ai_emotion_job> &queue, size_t max_size )
{
    std::vector<ai_emotion_job> dropped;
    while( queue.size() > max_size ) {
        dropped.push_back( queue.front() );
        queue.pop_front();
    }
    return dropped;
}

std::string ai_emotion_normalize_base_url( std::string url )
{
    auto is_space = []( char c ) {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n';
    };
    size_t begin = 0;
    while( begin < url.size() && is_space( url[begin] ) ) {
        ++begin;
    }
    url.erase( 0, begin );
    auto trim_end = [&]() {
        while( !url.empty() && ( is_space( url.back() ) || url.back() == '/' ) ) {
            url.pop_back();
        }
    };
    trim_end();
    auto ends_ci = [&]( const char *suffix ) {
        const size_t n = std::char_traits<char>::length( suffix );
        if( url.size() < n ) {
            return false;
        }
        for( size_t i = 0; i < n; ++i ) {
            char a = url[ url.size() - n + i ];
            char b = suffix[i];
            if( a >= 'A' && a <= 'Z' ) {
                a = static_cast<char>( a - 'A' + 'a' );
            }
            if( a != b ) {
                return false;
            }
        }
        return true;
    };
    // 循环去除末尾 /chat/completions 与 /v1，兼容玩家粘贴完整接口地址或 /v1 根地址；
    // 注意只去掉紧贴在末尾的路径段，不动主机名或端口中的 'v1' 字符
    while( true ) {
        if( ends_ci( "/chat/completions" ) ) {
            url.erase( url.size() - std::char_traits<char>::length( "/chat/completions" ) );
            trim_end();
            continue;
        }
        if( ends_ci( "/v1" ) ) {
            url.erase( url.size() - 3 );
            trim_end();
            continue;
        }
        break;
    }
    return url;
}

std::string ai_emotion_extract_http_error_detail( const std::string &response_body )
{
    std::string s = response_body;
    while( !s.empty() && ( s.front() == ' ' || s.front() == '\t' ||
                           s.front() == '\r' || s.front() == '\n' ) ) {
        s.erase( s.begin() );
    }
    if( s.empty() ) {
        return "";
    }
    auto clean = []( std::string t ) {
        for( char &c : t ) {
            if( c == '\n' || c == '\r' || c == '\t' ) {
                c = ' ';
            }
        }
        return em_clip( t, 80 );
    };
    try {
        std::optional<JsonValue> jv = json_loader::from_string_opt( response_body );
        if( jv && jv->test_object() ) {
            JsonObject jo = jv->get_object();
            jo.allow_omitted_members();
            if( jo.has_object( "error" ) ) {
                JsonObject eo = jo.get_object( "error" );
                eo.allow_omitted_members();
                if( eo.has_string( "message" ) ) {
                    const std::string msg = eo.get_string( "message" );
                    if( !msg.empty() ) {
                        return clean( msg );
                    }
                }
            } else if( jo.has_string( "error" ) ) {
                const std::string msg = jo.get_string( "error" );
                if( !msg.empty() ) {
                    return clean( msg );
                }
            }
            if( jo.has_string( "message" ) ) {
                const std::string msg = jo.get_string( "message" );
                if( !msg.empty() ) {
                    return clean( msg );
                }
            }
        }
    } catch( ... ) {
        // 非 JSON 或非对象结构走下方纯文本截断兜底
    }
    return clean( s );
}

bool ai_emotion_config( network::RequestConfig &cfg, std::string &missing )
{
    missing.clear();
    cfg = network::RequestConfig{};
    cfg.base_url = ai_emotion_normalize_base_url( ai_cfg::get_string( ai_cfg::OPT_EMOTION_API_URL ) );
    cfg.api_key = ai_cfg::get_string( ai_cfg::OPT_EMOTION_API_KEY );
    cfg.model = ai_cfg::get_string( ai_cfg::OPT_EMOTION_MODEL );
    cfg.temperature = ai_cfg::get_float( ai_cfg::OPT_EMOTION_TEMPERATURE );
    cfg.stream = false;
    cfg.timeout_ms = 60000;
    ai_apply_thinking_mode( cfg, ai_cfg::get_int( ai_cfg::OPT_EMOTION_THINKING_MODE ),
                            ai_cfg::get_int( ai_cfg::OPT_EMOTION_THINKING_EFFORT ) );

    // network::start_pollinations_request 中 base_url/api_key/model 在 no_fallback=false 时
    // 遇空会自动读取通用选项「API地址 / 密钥 / 文本模型名称」，回退路径真实有效。
    const bool allow_fallback = ai_cfg::get_bool( ai_cfg::OPT_EMOTION_FALLBACK_GENERIC );
    cfg.no_fallback = !allow_fallback;
    const std::string eff_url = !cfg.base_url.empty() ? cfg.base_url :
                                ( allow_fallback ? ai_cfg::get_string( ai_cfg::OPT_API_URL ) :
                                  std::string() );
    const std::string eff_model = !cfg.model.empty() ? cfg.model :
                                  ( allow_fallback ? ai_cfg::get_string( ai_cfg::OPT_TEXT_MODEL ) :
                                    std::string() );
    if( eff_url.empty() ) {
        missing = "情绪评估API地址";
        return false;
    }
    if( eff_model.empty() ) {
        missing = "情绪评估模型名称";
        return false;
    }
    return true;
}

void ai_emotion_build_judge_prompts( const std::string &npc_name,
                                     const std::string &context_summary,
                                     const std::string &player_msg,
                                     const std::string &npc_reply,
                                     const std::vector<std::pair<std::string, std::string>> &recent_turns,
                                     std::string &out_system, std::string &out_user )
{
    out_system =
        "你是 NPC 情绪与关系裁判。只根据玩家与 " + npc_name + " 的最新一轮对话，判断 " + npc_name +
        " 当下的情绪与对玩家的四维关系倾向变化。\n"
        "【输出契约】只输出一个 JSON 对象，不要输出任何解释、前言、markdown 围栏或多余字段：\n"
        "{\"mood\":\"...\",\"mood_tier\":\"...\",\"trust_tier\":\"...\",\"value_tier\":\"...\","
        "\"fear_tier\":\"...\",\"anger_tier\":\"...\",\"severe_offense\":false,"
        "\"sincere_apology\":false,\"sincere_care\":false,\"reason\":\"...\"}\n"
        "【字段取值】（必须逐字使用下列英文值之一）\n"
        "- mood：calm（平静）、happy（愉快）、warm（亲近）、shy（害羞）、sad（低落）、"
        "annoyed（烦躁）、angry（生气）、afraid（恐惧不安）、grateful（感激）\n"
        "- mood_tier：none、slight、medium、strong；mood 为 calm 且情绪无波动时用 none，否则至少 slight\n"
        "- trust_tier / value_tier / fear_tier / anger_tier："
        "down_clear（明显下降）、down_slight（轻微下降）、none（基本不变）、"
        "up_slight（轻微上升）、up_clear（明显上升）。\n"
        "  方向说明：trust/value 的 up 表示信任/看重上升，down 表示信任/看重下降（value 指看重你这个人与你在其心中的分量）；"
        "anger 的 up 表示愤怒上升（更生气），down 表示愤怒消减（平静消气）；"
        "fear 的 up 表示恐惧加深（更害怕/警惕），down 表示恐惧减轻（放松安心）。\n"
        "- severe_offense：布尔值，只有严重侮辱、人格践踏、致命威胁、严重背叛，或玩家无视 NPC 明确拒绝/警告后仍继续或加重肢体与隐私越界行为时才为 true\n"
        "- sincere_apology：布尔值，只有明确、真诚的悔意与道歉才为 true（随口敷衍不算）\n"
        "- sincere_care：布尔值，只有玩家表现出真诚关心对方处境或感受、尊重对方明确表达的边界与拒绝、守信履行承诺、实质帮助付出或真诚悔改修复关系时才为 true；单纯嘴甜、夸外貌、调情、重复说好听的话一律为 false。\n"
        "- severe_offense 与 sincere_apology 互斥，不能同时为 true（若玩家边威胁边道歉，以严重冒犯为准）。\n"
        "- reason：不超过四十字的中文短语，简述判定理由\n"
        "【判定尺度】\n"
        "- 保守判定：日常寒暄、普通问答、闲聊和轻微调侃，四维大多取 none 或 slight，mood 多为 calm、happy、warm 等。\n"
        "- 愤怒与冒犯程度相称：冒犯既包括攻击性言语，也包括违背 NPC 意愿的肢体与隐私越界。玩家的话里括号或动作描述（如摸、抱、靠近等动作）应视为真实发生的行为而非口头说说。\n"
        "- 重视 NPC 回应佐证：NPC 回复中若明确抗拒、推开、警告、拔剑或要求道歉，是判断行为越界与愤怒程度的重要依据；若上一轮 NPC 已明确拒绝或警告、本轮玩家仍继续同类行为，应判 severe_offense=true 且 anger_tier 给 up_clear。\n"
        "- 关系层比情绪层保守：日常嘴甜、外貌夸奖、调情、重复同一类恭维主要改变 mood（情绪），trust/value 多给 none、少数给 up_slight，且 sincere_care 给 false；只有真诚关心、尊重对方明确表达的拒绝与边界、守信付出时才给 trust/value up 并令 sincere_care=true。\n"
        "- 恐惧加深只在玩家威胁恐吓或展示压倒性恶意时考虑；对方示弱求助、温柔安慰时 fear 可取 down（放松安心）。\n"
        "- 结合人设与身份判断分寸：不同性格、职业背景与气质的角色对夸奖、调情、玩笑与亲近动作的接受度不同；人设中明确写出的雷区、底线与喜好优先作为判断依据，不要用千篇一律的标准套用所有角色。\n"
        "- 结合同行关系理解玩笑与冒犯：正在同行跟随或身为盟友的角色，其日常互怼、玩笑与陌生人冒犯的含义可能不同，可结合上下文判断；但触及人设明确底线，或在对方已明确拒绝/警告后仍继续越界时，冒犯与愤怒判定尺度不放松。\n"
        "- 结合天生性格理解反应强度：上下文给出天生性格倾向时，结合它把握情绪档位与起伏（例如好斗强硬者被冒犯更易愤怒、胆怯者面对威胁更易不安、利他者受真诚帮助更易感激亲近，温和或怯懦者日常更倾向忍耐或回避，但反复冒犯同样会累积不满），性格只影响情绪档位与强度倾向，不放宽明确拒绝后仍越界的严重冒犯判定。\n"
        "- trust / value 的 up 主要来自真诚关心、帮助与守信，日常奉承夸奖不足以提升；down 来自欺骗、嘲讽、拒绝与刻薄。\n";

    out_user = "【NPC 当前状态摘要】\n" + context_summary + "\n\n";
    if( !recent_turns.empty() ) {
        out_user += "【最近几轮对话背景（仅供理解反讽、玩笑与连续话题，变化判定只针对最新一轮）】\n";
        for( const auto &kv : recent_turns ) {
            if( kv.first == "user" ) {
                out_user += "玩家：" + kv.second + "\n";
            } else {
                out_user += npc_name + "：" + kv.second + "\n";
            }
        }
        out_user += "\n";
    }
    out_user += "【玩家这一轮说的话与动作】\n" + player_msg + "\n\n";
    out_user += "【" + npc_name + " 这一轮的口头回复】\n" + npc_reply + "\n\n";
    out_user += "请综合玩家的话与 " + npc_name + " 的回应判断其当下真实情绪与关系倾向，严格只输出 JSON。";
}

std::string ai_emotion_sanitize_turn_text( const std::string &s, size_t max_chars )
{
    std::string out;
    out.reserve( s.size() );
    for( size_t i = 0; i < s.size(); ) {
        // 剥离 [[表情:...]] / [[表情：...]]（到最近的 ]]）
        if( i + 8 < s.size() && s[i] == '[' && s[i + 1] == '[' &&
            s[i + 2] == '\xE8' && static_cast<unsigned char>( s[i + 3] ) == 0xA1 &&
            static_cast<unsigned char>( s[i + 4] ) == 0xA8 ) {
            const size_t close = s.find( "]]", i + 5 );
            if( close != std::string::npos ) {
                i = close + 2;
                continue;
            }
        }
        const unsigned char c = static_cast<unsigned char>( s[i] );
        if( c < 0x20 || c == 0x7F ) {
            if( !out.empty() && out.back() != ' ' ) {
                out += ' ';
            }
        } else {
            out += static_cast<char>( c );
        }
        ++i;
    }
    std::string trimmed = em_trim( out );
    // 去「[第2年 春 第1日 10:00] 」或「[10:00] 」形式的时间戳前缀
    if( !trimmed.empty() && trimmed.front() == '[' ) {
        const size_t rb = trimmed.find( ']' );
        if( rb != std::string::npos && rb <= 48 ) {
            const std::string inside = trimmed.substr( 1, rb - 1 );
            if( inside.find( ':' ) != std::string::npos || inside.rfind( "第", 0 ) == 0 ) {
                trimmed = em_trim( trimmed.substr( rb + 1 ) );
            }
        }
    }
    return em_clip( trimmed, max_chars );
}

nc_color ai_emotion_color_for( ai_emotion_mood m )
{
    switch( m ) {
        case ai_emotion_mood::happy:
        case ai_emotion_mood::warm:
        case ai_emotion_mood::grateful:
            return c_light_green;
        case ai_emotion_mood::annoyed:
        case ai_emotion_mood::shy:
            return c_yellow;
        case ai_emotion_mood::angry:
            return c_red;
        case ai_emotion_mood::afraid:
            return c_magenta;
        case ai_emotion_mood::sad:
            return c_light_blue;
        case ai_emotion_mood::calm:
        default:
            return c_light_gray;
    }
}

std::string ai_emotion_mood_word_with_degree( ai_emotion_mood m, int intensity )
{
    if( m == ai_emotion_mood::calm ) {
        return "平静";
    }
    if( intensity < 30 ) {
        return ai_emotion_mood_cn( m );
    }
    if( intensity < 60 ) {
        switch( m ) {
            case ai_emotion_mood::shy:       return "有点害羞";
            case ai_emotion_mood::happy:     return "挺开心";
            case ai_emotion_mood::warm:      return "很亲近";
            case ai_emotion_mood::sad:       return "有些低落";
            case ai_emotion_mood::annoyed:   return "有些烦躁";
            case ai_emotion_mood::angry:     return "挺生气";
            case ai_emotion_mood::afraid:    return "有些不安";
            case ai_emotion_mood::grateful:  return "很感激";
            case ai_emotion_mood::calm:
            default:                         return "平静";
        }
    }
    switch( m ) {
        case ai_emotion_mood::shy:       return "十分害羞";
        case ai_emotion_mood::happy:     return "非常开心";
        case ai_emotion_mood::warm:      return "格外亲近";
        case ai_emotion_mood::sad:       return "很失落";
        case ai_emotion_mood::annoyed:   return "很烦躁";
        case ai_emotion_mood::angry:     return "很生气";
        case ai_emotion_mood::afraid:    return "很害怕";
        case ai_emotion_mood::grateful:  return "十分感激";
        case ai_emotion_mood::calm:
        default:                         return "平静";
    }
}

std::string ai_emotion_mood_word( const ai_emotion_state &decayed )
{
    return ai_emotion_mood_word_with_degree( decayed.mood, decayed.mood_intensity );
}

std::string ai_emotion_sidebar_text( const ai_emotion_state &state, int now_turn, int turns_per_hour )
{
    if( ai_emotion_is_from_future( state, now_turn ) ) {
        return "未知";
    }
    const ai_emotion_state decayed = ai_emotion_preview_state( state, now_turn, turns_per_hour );
    return ai_emotion_mood_word( decayed );
}

void ai_emotion_sync_npc_morale( npc &who, const ai_emotion_state &state, int now_turn )
{
    // 总开关关闭或未来记录：先清掉自身投影点再返回，防残留旧投影
    if( !ai_cfg::get_bool( ai_cfg::OPT_EMOTION_ENABLED ) ||
        ai_emotion_is_from_future( state, now_turn ) ) {
        who.rem_morale( morale_ai_emotion );
        return;
    }
    const ai_emotion_state pv = ai_emotion_preview_state( state, now_turn, turns_per_hour_hint() );
    const int eff_off = pv.mood == ai_emotion_mood::calm ? 0 : pv.morale_offset;
    if( eff_off == 0 ) {
        who.rem_morale( morale_ai_emotion );
        return;
    }
    const int b = who.calc_morale_bonus_for_delta( morale_ai_emotion, eff_off );
    who.rem_morale( morale_ai_emotion );
    if( b != 0 ) {
        // decay_start = duration = 24h：到期前不自行衰减；capped=true 直接落 bonus
        who.add_morale( morale_ai_emotion, b, b, 24_hours, 24_hours, true );
    }
}

ai_emotion_sidebar_mood ai_emotion_sidebar_mood_display( bool enabled, bool status_ok, bool is_future,
        ai_emotion_mood mood, int intensity, int active_count, int queued_count,
        int morale_level )
{
    ai_emotion_sidebar_mood out;
    if( enabled && status_ok && !is_future ) {
        if( mood == ai_emotion_mood::calm ) {
            out.word = morale_word( morale_level );
            out.color = morale_word_color( morale_level );
        } else {
            out.word = ai_emotion_mood_word_with_degree( mood, intensity );
            out.color = ai_emotion_color_for( mood );
        }
    } else {
        out.word = morale_word( morale_level );
        out.color = morale_word_color( morale_level );
    }
    if( active_count > 0 || queued_count > 0 ) {
        out.word += "…";
    }
    return out;
}

void ai_emotion_dialogue_mood_display( const npc *who, std::string &word, nc_color &color )
{
    word.clear();
    color = c_light_gray;
    if( who == nullptr ) {
        return;
    }
    npc *npc_ref = const_cast<npc *>( who );
    const bool enabled = ai_cfg::get_bool( ai_cfg::OPT_EMOTION_ENABLED );
    const int now_turn = to_turn<int>( calendar::turn );
    const ai_emotion_load_result lr = ai_emotion_load_via_path( ai_emotion_path( *npc_ref ) );
    const bool ok = lr.status == ai_emotion_load_status::ok;
    const ai_emotion_state st = ok ? lr.state : ai_emotion_state{};
    // 顺带把投影槽刷新到当前衰减态，保证回落 morale_word 时数值也与情绪一致
    ai_emotion_sync_npc_morale( *npc_ref, st, now_turn );
    bool is_future = false;
    ai_emotion_mood mood = ai_emotion_mood::calm;
    int intensity = 0;
    if( ok ) {
        is_future = ai_emotion_is_from_future( lr.state, now_turn );
        if( enabled && !is_future ) {
            const ai_emotion_state dec = ai_emotion_preview_state( lr.state, now_turn,
                                           turns_per_hour_hint() );
            mood = dec.mood;
            intensity = dec.mood_intensity;
        }
    }
    const ai_emotion_ui_status us = ai_emotion_get_ui_status( who->getID() );
    const ai_emotion_sidebar_mood d = ai_emotion_sidebar_mood_display( enabled, ok, is_future,
                                     mood, intensity, us.active_count, us.queued_count,
                                     who->get_morale_level() );
    word = d.word;
    color = d.color;
}

int ai_emotion_begin_reply_turn( character_id npc_id )
{
    ai_emotion_channel &ch = g_emotion_channels[npc_id.get_value()];
    return ++ch.next_reply_seq;
}

bool ai_emotion_has_newer_reply_turn( character_id npc_id, int seq )
{
    return seq < g_emotion_channels[npc_id.get_value()].next_reply_seq;
}

void ai_emotion_enqueue( npc &who, const std::string &player_msg, const std::string &npc_reply,
                         int reply_seq, int tag_slot, const std::string &tag_label )
{
    if( !ai_cfg::get_bool( ai_cfg::OPT_EMOTION_ENABLED ) ) {
        return;
    }
    if( ai_cfg::get_float( ai_cfg::OPT_EMOTION_SCALE ) <= 0.0f ) {
        return;
    }
    if( em_is_hard_hostile( who ) || who.turned_hostile() ||
        player_msg.empty() || npc_reply.empty() ) {
        em_log_line( "[情绪评估] 跳过入队（敌对/越界阈值或空对话）：" + who.get_name() );
        return;
    }
    network::RequestConfig cfg;
    std::string missing;
    if( !ai_emotion_config( cfg, missing ) ) {
        em_log_line( "[情绪评估] 未配置完整（缺少「" + missing + "」），跳过入队：" + who.get_name() );
        return;
    }

    const int now_turn = to_turn<int>( calendar::turn );
    const int now_day = to_days<int>( calendar::turn - calendar::turn_zero );
    const int key = who.getID().get_value();
    const ai_emotion_load_result lr = ai_emotion_load_via_path( ai_emotion_path( who ) );
    ai_emotion_state prev_state;
    if( lr.status == ai_emotion_load_status::ok ) {
        if( ai_emotion_is_from_future( lr.state, now_turn ) ) {
            em_log_line( "[情绪评估] 回档未来状态（_emotion.txt 晚于当前回合），跳过入队：" + who.get_name() );
            if( !ai_emotion_rollback_prompt_shown( who.getID() ) ) {
                ai_emotion_mark_rollback_prompted( who.getID() );
                g_emotion_channels[key].pending_ui_notice = who.get_name() +
                    "：情绪记录来自更晚时间（可能读取了旧档），本次未评估；可按 E 打开情绪详情修复时间标记或清空重来";
            }
            return;
        }
        prev_state = ai_emotion_preview_state( lr.state, now_turn, turns_per_hour_hint() );
    } else if( lr.status == ai_emotion_load_status::io_error ) {
        em_log_line( "[情绪评估] 读取 _emotion.txt 失败，跳过本次入队：" + who.get_name() );
        return;
    }

    // 把本轮对话清洗后并入近期上下文缓存（每 NPC 最多 6 轮=12 条，本轮入队后再记录供下一轮背景参考）
    std::deque<std::pair<std::string, std::string>> &rounds = g_recent_rounds[key];
    std::vector<std::pair<std::string, std::string>> bg_rounds( rounds.begin(), rounds.end() );
    const std::string clean_user = ai_emotion_sanitize_turn_text( player_msg, 300 );
    const std::string clean_reply = ai_emotion_sanitize_turn_text( npc_reply, 300 );
    if( !clean_user.empty() ) {
        rounds.emplace_back( "user", clean_user );
    }
    if( !clean_reply.empty() ) {
        rounds.emplace_back( "assistant", clean_reply );
    }
    while( rounds.size() > k_recent_rounds_max * 2 ) {
        rounds.pop_front();
    }

    // context_summary 只放定性档位、中文情绪词与简短人设，绝不放原生整数或敌对阈值。
    // 性别与同行身份照实告知裁判，只陈述事实不预设倾向（分寸由裁判按人设与关系自行判断）。
    std::string context_summary = "- 当前对玩家的关系档位：" +
                                  ai_affection_label( ai_calc_affection( who.op_of_u ) ) + "\n";
    context_summary += "- 当前情绪：" + std::string( ai_emotion_mood_cn( prev_state.mood ) );
    if( prev_state.mood_intensity >= 60 ) {
        context_summary += "（很强烈）";
    } else if( prev_state.mood_intensity >= 30 ) {
        context_summary += "（明显）";
    } else if( prev_state.mood_intensity > 0 ) {
        context_summary += "（轻微）";
    }
    context_summary += "\n";
    // 天生性格倾向：仅无自定义人设时给出（有自定义人设时以人设为准，与主对话快照隐藏口径一致）
    if( !ai_npc_has_custom_persona( who ) ) {
        context_summary += "- 天生性格倾向：" +
                           ai_npc_personality_qualitative( who.personality ) + "\n";
    }
    context_summary += std::string( "- 性别：" ) + ( who.male ? "男" : "女" ) + "\n";
    if( who.is_following() ) {
        context_summary += "- 与玩家的同行关系：正在同行跟随玩家\n";
    } else if( who.is_ally( get_player_character() ) ) {
        context_summary += "- 与玩家的同行关系：玩家的盟友（当前未在同行跟随）\n";
    } else {
        context_summary += "- 与玩家的同行关系：无同行或盟友关系的独立角色\n";
    }
    if( ai_npc_has_custom_persona( who ) ) {
        // 有自定义人设：只取人设摘要，不再附原版职业名或职业描述，避免两套身份设定冲突
        const std::string persona = !who.ai.ai_free_chat_prompt.empty() ?
                                    who.ai.ai_free_chat_prompt : who.ai.ai_prompt;
        context_summary += "- 性格与人设摘要：" +
                           em_clip( em_clean_line( persona ), 240 ) + "\n";
    } else {
        const bool has_real_job = who.myclass.is_valid() &&
                                  who.myclass.str() != "NC_NONE" &&
                                  who.myclass.str() != "NC_NONE_HARDENED";
        if( has_real_job ) {
            context_summary += "- 职业身份：" + who.myclass->get_name() + "\n";
            const std::string job_desc = em_clean_line( who.myclass->get_job_description() );
            if( !job_desc.empty() ) {
                context_summary += "- 性格与职业背景：" + em_clip( job_desc, 160 ) + "\n";
            }
        }
        // 走到这里 ai_prompt 必为空或默认润色模板，没有可另附的自定义人设摘要
    }

    ai_emotion_job job;
    job.npc_id = who.getID();
    job.npc_name = who.get_name();
    job.npc_is_male = who.male;
    job.turn = now_turn;
    job.day = now_day;
    job.player_msg = em_clip( player_msg, 800 );
    job.npc_reply = em_clip( npc_reply, 800 );
    job.context_summary = context_summary;
    job.recent_turns = std::move( bg_rounds );
    job.reply_seq = reply_seq > 0 ? reply_seq : ai_emotion_begin_reply_turn( who.getID() );
    job.tag_slot = tag_slot;
    job.tag_label = tag_label;

    ai_emotion_channel &ch = g_emotion_channels[key];

    // 该 NPC 当前无在飞请求且队列为空时立即发出，否则入队等待（单飞 FIFO）
    if( !ch.has_inflight && ch.queue.empty() ) {
        std::string err;
        if( !em_dispatch_job( ch, job, cfg, err ) ) {
            ch.ui.state = ai_emotion_ui_status::failed;
            ch.ui.last_error = err;
            em_log_line( "[情绪评估] 首发失败：" + job.npc_name + " " + err );
        } else {
            ch.ui.state = ai_emotion_ui_status::pending;
            ch.ui.last_error.clear();
        }
        return;
    }

    ch.queue.push_back( job );
    // 每 NPC 排队上限 4：超限丢弃该 NPC 最旧未发出的任务
    const std::vector<ai_emotion_job> local_dropped =
        ai_emotion_cap_queue( ch.queue, AI_EMOTION_QUEUE_PER_NPC_MAX );
    for( const ai_emotion_job &d : local_dropped ) {
        em_log_line( "[情绪评估] 单 NPC 队列超限（>4），丢弃最旧未发出任务：NPC=" + d.npc_name );
    }
    // 全局未发队列上限 8：超限时从积压最多的队列丢其最旧未发任务
    while( em_total_queued() > static_cast<int>( AI_EMOTION_QUEUE_GLOBAL_MAX ) ) {
        int victim_key = -1;
        size_t biggest = 0;
        for( auto &kv : g_emotion_channels ) {
            if( kv.second.queue.size() > biggest ) {
                biggest = kv.second.queue.size();
                victim_key = kv.first;
            }
        }
        if( victim_key < 0 || biggest == 0 ) {
            break;
        }
        ai_emotion_channel &victim = g_emotion_channels[victim_key];
        const ai_emotion_job d = victim.queue.front();
        victim.queue.pop_front();
        em_log_line( "[情绪评估] 全局队列超限（>8），丢弃最旧未发出任务：NPC=" + d.npc_name );
        em_refresh_channel_counts( victim );
    }

    if( ch.ui.state != ai_emotion_ui_status::failed ) {
        ch.ui.state = ch.has_inflight ? ai_emotion_ui_status::pending : ai_emotion_ui_status::queued;
    }
    em_refresh_channel_counts( ch );
}

void ai_emotion_poll( std::vector<ai_emotion_poll_notice> *out_notices )
{
    // pump_background 内部无活跃请求零开销返回且有 50ms 节流，重复调用安全（幂等）
    network::pump_background();
    if( g_emotion_channels.empty() ) {
        return;
    }

    std::vector<int> keys;
    keys.reserve( g_emotion_channels.size() );
    for( const auto &kv : g_emotion_channels ) {
        keys.push_back( kv.first );
    }

    for( int key : keys ) {
        auto it = g_emotion_channels.find( key );
        if( it == g_emotion_channels.end() ) {
            continue;
        }
        ai_emotion_channel &ch = it->second;
        if( !ch.pending_ui_notice.empty() ) {
            ai_emotion_poll_notice n;
            n.npc_id = character_id( key );
            n.npc_name.clear();
            n.rollback_blocked = true;
            n.text = ch.pending_ui_notice;
            ch.pending_ui_notice.clear();
            if( out_notices ) {
                out_notices->push_back( n );
            }
        }
        if( !ch.has_inflight ) {
            em_drain_next( ch, out_notices );
            continue;
        }
        const network::RequestId rid = ch.inflight.req_id;
        const network::RequestStatus st = network::get_status( rid );
        if( st != network::RequestStatus::Completed && st != network::RequestStatus::Failed ) {
            continue;
        }
        const network::RequestResult nres = network::get_result( rid );
        // 终态（Completed / Failed；取消在 network 内亦转为 Failed）统一释放该 id
        network::release_request( rid );
        ch.has_inflight = false;
        const ai_emotion_job finished_job = ch.inflight.job;
        const std::string model_name = ch.inflight.model_name;
        ch.inflight = ai_emotion_flight{};

        if( st == network::RequestStatus::Failed ) {
            ai_emotion_poll_notice notice;
            notice.npc_id = finished_job.npc_id;
            notice.npc_name = finished_job.npc_name;
            notice.npc_is_male = finished_job.npc_is_male;
            notice.reply_seq = finished_job.reply_seq;
            notice.failed = true;
            ch.ui.state = ai_emotion_ui_status::failed;
            ch.ui.last_error = nres.error_message.empty() ? "网络错误" : nres.error_message;
            notice.fail_reason = "情绪评估请求失败：" + ch.ui.last_error;
            notice.text = finished_job.npc_name + " 情绪评估请求失败：" + ch.ui.last_error +
                          "（关系数值未变）";
            em_log_line( "[情绪评估] [" + model_name + "] " + finished_job.npc_name +
                         " 网络失败：" + ch.ui.last_error );
            if( out_notices ) {
                out_notices->push_back( notice );
            }
        } else {
            em_settle_completed( ch, finished_job, model_name, nres, out_notices );
        }
        em_drain_next( ch, out_notices );
        em_refresh_channel_counts( ch );
    }
}

int ai_emotion_pending_count( const character_id &id )
{
    const auto it = g_emotion_channels.find( id.get_value() );
    if( it == g_emotion_channels.end() ) {
        return 0;
    }
    return ( it->second.has_inflight ? 1 : 0 ) + static_cast<int>( it->second.queue.size() );
}

int ai_emotion_pending_total()
{
    int total = 0;
    for( const auto &kv : g_emotion_channels ) {
        total += ( kv.second.has_inflight ? 1 : 0 );
        total += static_cast<int>( kv.second.queue.size() );
    }
    return total;
}

ai_emotion_ui_status ai_emotion_get_ui_status( const character_id &id )
{
    const auto it = g_emotion_channels.find( id.get_value() );
    if( it == g_emotion_channels.end() ) {
        return ai_emotion_ui_status{};
    }
    ai_emotion_channel &ch = it->second;
    ai_emotion_ui_status out = ch.ui;
    out.active_count = ch.has_inflight ? 1 : 0;
    out.queued_count = static_cast<int>( ch.queue.size() );
    if( ch.ui.state != ai_emotion_ui_status::failed ) {
        if( ch.has_inflight ) {
            out.state = ai_emotion_ui_status::pending;
        } else if( !ch.queue.empty() ) {
            out.state = ai_emotion_ui_status::queued;
        } else {
            out.state = ai_emotion_ui_status::idle;
        }
    }
    return out;
}

std::string ai_emotion_last_error( const character_id &id )
{
    const auto it = g_emotion_channels.find( id.get_value() );
    if( it == g_emotion_channels.end() ) {
        return "";
    }
    return it->second.ui.last_error;
}

void ai_emotion_clear_tasks()
{
    for( auto &kv : g_emotion_channels ) {
        if( kv.second.has_inflight && kv.second.inflight.req_id != 0 ) {
            network::release_request( kv.second.inflight.req_id );
            kv.second.has_inflight = false;
        }
        kv.second.queue.clear();
    }
    g_emotion_channels.clear();
    g_recent_rounds.clear();
    g_rollback_prompted.clear();
}

void ai_emotion_clear_tasks_for_npc( const character_id &id )
{
    const int key = id.get_value();
    const auto it = g_emotion_channels.find( key );
    if( it != g_emotion_channels.end() ) {
        if( it->second.has_inflight && it->second.inflight.req_id != 0 ) {
            network::release_request( it->second.inflight.req_id );
        }
        g_emotion_channels.erase( it );
    }
    g_recent_rounds.erase( key );
}

bool ai_emotion_rollback_prompt_shown( const character_id &id )
{
    return g_rollback_prompted.find( id.get_value() ) != g_rollback_prompted.end();
}

void ai_emotion_mark_rollback_prompted( const character_id &id )
{
    g_rollback_prompted[id.get_value()] = true;
}

void ai_emotion_clear_rollback_prompted( const character_id &id )
{
    g_rollback_prompted.erase( id.get_value() );
}

void ai_emotion_reset_status_for_tests()
{
    ai_emotion_clear_tasks();
}

namespace ai_hooks
{

static void ai_emotion_refresh_sidebar_text( dialogue_window &d_win,
        const ai_emotion_poll_notice &n )
{
    // 侧栏合并为单行「心情:」：优先用该 NPC 已落盘的最新状态刷新（含衰减与 pending 省略号），
    // 找不到 NPC 时按 notice 的结构化字段兜底（同一显示规则：情绪词 + 情绪色）。
    std::string word;
    nc_color col = c_light_gray;
    npc *who = g != nullptr ? g->find_npc( n.npc_id ) : nullptr;
    if( who != nullptr ) {
        ai_emotion_dialogue_mood_display( who, word, col );
    } else {
        word = ai_emotion_mood_word_with_degree( n.mood, n.mood_intensity );
        col = ai_emotion_color_for( n.mood );
        const ai_emotion_ui_status us = ai_emotion_get_ui_status( n.npc_id );
        if( us.active_count > 0 || us.queued_count > 0 ) {
            word += "…";
        }
    }
    d_win.set_expression_mood( word, col );
}

void ai_emotion_pump_and_dispatch( dialogue_window *d_win, character_id active_npc_id,
                                  bool *close_current_dialogue )
{
    std::vector<ai_emotion_poll_notice> notices;
    ai_emotion_poll( &notices );
    // 注意：不在入口重置 *close_current_dialogue。关窗信号只置位不清除，
    // 否则同一批多条 notice 时，后面一条会把前面已触发的翻脸关窗标记清掉。
    // 调用方需自备初始化为 false 的局部 bool。
    for( const ai_emotion_poll_notice &n : notices ) {
        const bool in_window = d_win != nullptr &&
                               ( n.npc_id == active_npc_id || active_npc_id.get_value() == 0 );
        if( n.failed ) {
            // 失败提示带具体原因，窗口内仅 1 行淡红字不连刷；原因已剥掉 NPC 名前缀
            const char *npc_pron = n.npc_is_male ? "他" : "她";
            std::string body = !n.fail_reason.empty() ? n.fail_reason :
                               ( n.text.empty() ? "未知原因" : n.text );
            if( n.fail_reason.empty() && !n.npc_name.empty() ) {
                if( body.rfind( n.npc_name + "：", 0 ) == 0 ) {
                    body = body.substr( n.npc_name.size() + 3 );
                } else if( body.rfind( n.npc_name + " ", 0 ) == 0 ) {
                    body = body.substr( n.npc_name.size() + 1 );
                }
            }
            if( in_window ) {
                d_win->add_to_history(
                    string_format( _( "（本轮情绪变化未能评估：%s，未影响%s的关系数值。）" ),
                                   body.c_str(), npc_pron ), c_light_red );
            } else {
                std::string msg = n.text.empty() ? body : n.text;
                if( !n.npc_name.empty() && msg.find( n.npc_name ) == std::string::npos ) {
                    msg = n.npc_name + "：" + msg;
                }
                add_msg( m_bad, "%s", msg );
            }
        } else if( n.rollback_blocked ) {
            if( n.superseded_drop ) {
                // 过期并发丢弃（快速连续对话时旧请求晚回）：日志已记 em_log_line，正文与消息栏静默
            } else if( in_window ) {
                d_win->add_to_history( _( "（时间线发生了回退，这段情绪变化未生效。）" ), c_light_gray );
            } else {
                add_msg( m_info, "%s", ( n.npc_name.empty() || n.text.find( n.npc_name ) == 0 ) ?
                         n.text : ( n.npc_name + "：" + n.text ) );
            }
        } else if( n.triggered_hostile && !n.settled ) {
            // 不可交谈导致的取消（非本次结算翻脸但已敌对/逃跑）：输出原因并触发关窗
            if( in_window ) {
                d_win->add_to_history(
                    string_format( _( "（%s已经不愿意继续和你交谈了。）" ),
                                   n.npc_is_male ? "他" : "她" ), c_light_red );
            } else {
                add_msg( m_bad, "%s", n.text );
            }
            if( in_window && close_current_dialogue != nullptr ) {
                *close_current_dialogue = true;
            }
        } else if( n.settled ) {
            if( n.stale_ledger_only ) {
                // 过期轮次已只入账四维 delta：不改当前心情词、不切立绘、不写旁白；仅同步侧栏关系分
                if( in_window ) {
                    npc *who = g != nullptr ? g->find_npc( n.npc_id ) : nullptr;
                    if( who != nullptr ) {
                        d_win->set_affection_score( ai_calc_affection( who->op_of_u ) );
                    }
                }
            } else {
                // 侧栏缓存文本刷新
                if( in_window ) {
                    ai_emotion_refresh_sidebar_text( *d_win, n );
                    npc *who = g != nullptr ? g->find_npc( n.npc_id ) : nullptr;
                    if( who != nullptr ) {
                        ai_refresh_portrait_from_settled( *d_win, *who, n );
                        d_win->set_affection_score( ai_calc_affection( who->op_of_u ) );
                    }
                    // 正文只在预警/翻脸时写原版旁白风短句；普通情绪与数值变化交给台词、表情与侧栏
                    if( n.triggered_hostile ) {
                        d_win->add_to_history(
                            string_format( _( "%s已经无法再忍受你，不愿再跟你继续交谈了。" ),
                                           n.npc_is_male ? "他" : "她" ), c_light_red );
                    } else if( n.warning_level == 2 ) {
                        d_win->add_to_history(
                            string_format( _( "你看得出，%s已经快按捺不住火气，到了忍耐的极限。" ),
                                           n.npc_is_male ? "他" : "她" ), c_light_red );
                    } else if( n.warning_level == 1 ) {
                        d_win->add_to_history(
                            string_format( _( "你看得出，%s正在竭力压着火气。" ),
                                           n.npc_is_male ? "他" : "她" ), c_yellow );
                    }
                } else if( n.has_change || n.warning_level > 0 || n.triggered_hostile ) {
                    add_msg( "%s", n.text.c_str() );
                    if( n.triggered_hostile ) {
                        add_msg( m_bad, _( "%s 与你翻脸了！（若正畏惧逃跑，退避结束后若仍愤怒仍会避开你）" ),
                                 n.npc_name.c_str() );
                    }
                }
            }
        }
        if( n.triggered_hostile && !n.failed ) {
            if( in_window && close_current_dialogue != nullptr ) {
                *close_current_dialogue = true;
                // 关窗退回主地图后对话历史不再可见，在主消息栏同步留一条红字
                add_msg( m_bad, _( "%s 与你翻脸了！（若正畏惧逃跑，退避结束后若仍愤怒仍会避开你）" ),
                         n.npc_name.c_str() );
            }
        }
    }
    if( d_win != nullptr ) {
        ui_manager::invalidate_all_ui_adaptors();
    }
}

} // namespace ai_hooks

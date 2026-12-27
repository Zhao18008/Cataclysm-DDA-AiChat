#include "cata_catch.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <filesystem>
#include <fstream>
#include <locale>
#include <string>
#include <vector>

#include "ai_cfg.h"
#include "ai_context.h"
#include "ai_emotion.h"
#include "ai_internal.h"
#include "ai_portrait.h"
#include "calendar.h"
#include "morale.h"
#include "npc.h"
#include "npc_opinion.h"
#include "options_helpers.h"

namespace
{

std::string read_file_text( const std::filesystem::path &p )
{
    std::ifstream in( p, std::ios::binary );
    return std::string( ( std::istreambuf_iterator<char>( in ) ),
                        std::istreambuf_iterator<char>() );
}

void write_file_text( const std::filesystem::path &p, const std::string &s )
{
    std::ofstream out( p, std::ios::binary | std::ios::trunc );
    out << s;
}

struct scoped_emotion_dir {
    std::filesystem::path root;
    std::filesystem::path prev;

    explicit scoped_emotion_dir( const std::string &name )
    {
        prev = std::filesystem::current_path();
        root = std::filesystem::temp_directory_path() /
               ( "cdda_emotion_test_" + name + "_" +
                 std::to_string( std::chrono::steady_clock::now().time_since_epoch().count() ) );
        std::filesystem::create_directories( root / "ai_memory" );
        std::filesystem::current_path( root );
    }
    ~scoped_emotion_dir()
    {
        std::error_code ec;
        std::filesystem::current_path( prev, ec );
        std::filesystem::remove_all( root, ec );
    }
};

ai_emotion_judge_result judge( ai_emotion_mood m, ai_emotion_mood_tier mt,
                               ai_emotion_opinion_tier tt = ai_emotion_opinion_tier::none,
                               ai_emotion_opinion_tier vt = ai_emotion_opinion_tier::none,
                               ai_emotion_opinion_tier ft = ai_emotion_opinion_tier::none,
                               ai_emotion_opinion_tier at = ai_emotion_opinion_tier::none )
{
    ai_emotion_judge_result r;
    r.mood = m;
    r.mood_tier = mt;
    r.trust_tier = tt;
    r.value_tier = vt;
    r.fear_tier = ft;
    r.anger_tier = at;
    return r;
}

npc make_test_npc( const std::string &name, int id )
{
    npc who;
    who.name = name;
    who.setID( character_id( id ), true );
    return who;
}

} // namespace

TEST_CASE( "ai_affection_formula_and_labels_match_legacy", "[ai_emotion]" )
{
    const auto calc = []( int t, int v, int f, int a ) {
        return std::clamp( t * 2 + v - f * 2 - a * 5, -100, 100 );
    };
    npc_opinion op;
    op.trust = 0;
    op.value = 0;
    op.fear = 0;
    op.anger = 0;
    CHECK( ai_calc_affection( op ) == 0 );
    CHECK( ai_affection_label( 0 ) == "漠不关心" );
    CHECK( ai_affection_label( 19 ) == "漠不关心" );
    CHECK( ai_affection_label( 20 ) == "友好" );
    CHECK( ai_affection_label( 39 ) == "友好" );
    CHECK( ai_affection_label( 40 ) == "信任" );
    CHECK( ai_affection_label( 59 ) == "信任" );
    CHECK( ai_affection_label( 60 ) == "充满爱意" );
    CHECK( ai_affection_label( -20 ) == "反感" );
    CHECK( ai_affection_label( -40 ) == "厌恶" );
    CHECK( ai_affection_label( -60 ) == "憎恨" );
    CHECK( ai_affection_label( 100 ) == "充满爱意" );
    CHECK( ai_affection_label( -100 ) == "憎恨" );
    const int samples[][4] = {
        { 10, 5, 2, 1 }, { -8, -3, 6, 4 }, { 50, 20, -10, -5 }, { 0, 0, 30, 20 }
    };
    for( const auto &s : samples ) {
        op.trust = s[0];
        op.value = s[1];
        op.fear = s[2];
        op.anger = s[3];
        CHECK( ai_calc_affection( op ) == calc( s[0], s[1], s[2], s[3] ) );
    }
    npc_opinion big;
    big.trust = 1000;
    big.value = 1000;
    big.fear = -1000;
    big.anger = -1000;
    CHECK( ai_calc_affection( big ) == 100 );
    big.trust = -1000;
    big.value = -1000;
    big.fear = 1000;
    big.anger = 1000;
    CHECK( ai_calc_affection( big ) == -100 );
}

TEST_CASE( "ai_emotion_parse_judge_json_strict_and_sanitize", "[ai_emotion]" )
{
    const std::string good = R"({"mood":"warm","mood_tier":"medium","trust_tier":"up_clear",
        "value_tier":"up_slight","fear_tier":"down_slight","anger_tier":"none",
        "severe_offense":false,"sincere_apology":true,"reason":"你帮我挡下了袭击\n\treally close"})";
    ai_emotion_judge_result out;
    std::string err;
    CHECK( ai_emotion_parse_judge_json( "```json\n" + good + "\n```", "stop", out, err ) );
    CHECK( err.empty() );
    CHECK( out.mood == ai_emotion_mood::warm );
    CHECK( out.mood_tier == ai_emotion_mood_tier::medium );
    CHECK( out.trust_tier == ai_emotion_opinion_tier::up_clear );
    CHECK( out.value_tier == ai_emotion_opinion_tier::up_slight );
    CHECK( out.fear_tier == ai_emotion_opinion_tier::down_slight );
    CHECK( out.sincere_apology );
    CHECK_FALSE( out.severe_offense );
    CHECK( out.reason.find( '\n' ) == std::string::npos );
    CHECK( out.reason.find( '\t' ) == std::string::npos );
    CHECK( ai_utf8_char_count( out.reason ) <= 40 );

    CHECK_FALSE( ai_emotion_parse_judge_json( good, "length", out, err ) );
    CHECK( err.find( "length" ) != std::string::npos );
    CHECK( ai_emotion_parse_judge_json( "<think>plan</think>" + good, "stop", out, err ) );
    CHECK( out.mood == ai_emotion_mood::warm );
    // 前言 + 围栏 + 结语混合容错，字段与枚举仍严格校验
    CHECK( ai_emotion_parse_judge_json(
               "好的，以下是判定结果：\n```json\n" + good + "\n```\n以上仅供参考。",
               "stop", out, err ) );
    CHECK( out.mood == ai_emotion_mood::warm );
    CHECK_FALSE( ai_emotion_parse_judge_json(
                     "前言 {\"mood\":\"bogus\",\"mood_tier\":\"medium\",\"trust_tier\":\"none\","
                     "\"value_tier\":\"none\",\"fear_tier\":\"none\",\"anger_tier\":\"none\"} 后记",
                     "stop", out, err ) );
    CHECK_FALSE( ai_emotion_parse_judge_json( R"({"mood":"bogus","mood_tier":"medium","trust_tier":"none","value_tier":"none","fear_tier":"none","anger_tier":"none"})", "stop", out, err ) );
    CHECK_FALSE( ai_emotion_parse_judge_json( R"({"mood":"calm","mood_tier":"none","trust_tier":"none","value_tier":"none","fear_tier":"none"})", "stop", out, err ) );
    CHECK_FALSE( ai_emotion_parse_judge_json( "not json", "stop", out, err ) );
    CHECK_FALSE( ai_emotion_mood_tier_from_string( "bogus" ).has_value() );
    CHECK_FALSE( ai_emotion_opinion_tier_from_string( "bogus" ).has_value() );
    CHECK( ai_emotion_mood_from_string( "grateful" ) == ai_emotion_mood::grateful );
    CHECK( ai_emotion_mood_from_string( "害怕" ) == ai_emotion_mood::afraid );

    std::string long_reason;
    for( int i = 0; i < 50; ++i ) {
        long_reason += "\xE5\xA5\xBD"; // 「好」的 UTF-8 编码
    }
    const std::string long_json =
        R"({"mood":"sad","mood_tier":"slight","trust_tier":"none","value_tier":"none","fear_tier":"none","anger_tier":"none","reason":")" +
        long_reason + "\"}";
    CHECK( ai_emotion_parse_judge_json( long_json, "stop", out, err ) );
    CHECK( ai_utf8_char_count( out.reason ) == 40 );
}

TEST_CASE( "ai_emotion_accumulator_carry_offset_and_personality", "[ai_emotion]" )
{
    npc_opinion op;
    npc_personality pers;
    ai_emotion_state st;
    pers.aggression = 0;
    pers.bravery = 0;
    pers.altruism = 0;

    // 走心信任 up_slight=25（sincere_care=true 权重 1.0），连续 4 轮：25/50/75/100 -> 第 4 轮结算 +1 且余 0
    const auto care_j = []( ai_emotion_opinion_tier tt ) {
        auto j = judge( ai_emotion_mood::warm, ai_emotion_mood_tier::slight, tt );
        j.sincere_care = true;
        return j;
    };
    for( int i = 1; i <= 3; ++i ) {
        const auto r = ai_emotion_apply_judge( st, op, pers, care_j( ai_emotion_opinion_tier::up_slight ),
                                               i * 10, 1, 10, 1.0 );
        CHECK( r.delta.trust == 0 );
        CHECK( st.trust_acc == Approx( 25.0 * i ) );
    }
    const auto r4 = ai_emotion_apply_judge( st, op, pers, care_j( ai_emotion_opinion_tier::up_slight ),
                                            40, 1, 10, 1.0 );
    CHECK( r4.delta.trust == 1 );
    CHECK( st.trust_acc == Approx( 0.0 ) );
    CHECK( st.daily_delta_trust == 1 );

    // 正负抵消：走心 up_clear 50 -> down_clear -50（负向全额不打折）
    ai_emotion_state st2;
    ai_emotion_apply_judge( st2, op, pers,
                            care_j( ai_emotion_opinion_tier::up_clear ), 10, 1, 10, 1.0 );
    CHECK( st2.trust_acc == Approx( 50.0 ) );
    ai_emotion_apply_judge( st2, op, pers,
                            judge( ai_emotion_mood::calm, ai_emotion_mood_tier::none,
                                   ai_emotion_opinion_tier::down_clear ), 20, 1, 10, 1.0 );
    CHECK( st2.trust_acc == Approx( 0.0 ) );

    // 性格倍率：高利他正向信任更快；高勇敢正向恐惧更慢；高攻击性正向怒意更快
    npc_personality high_alt;
    high_alt.altruism = 10;
    ai_emotion_state st_alt;
    ai_emotion_apply_judge( st_alt, op, high_alt, care_j( ai_emotion_opinion_tier::up_slight ), 10, 1, 10, 1.0 );
    CHECK( st_alt.trust_acc == Approx( 31.25 ) );

    npc_personality high_bra;
    high_bra.bravery = 10;
    ai_emotion_state st_bra;
    ai_emotion_apply_judge( st_bra, op, high_bra,
                            judge( ai_emotion_mood::afraid, ai_emotion_mood_tier::slight,
                                   ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none,
                                   ai_emotion_opinion_tier::up_clear ), 10, 1, 10, 1.0 );
    CHECK( st_bra.fear_acc == Approx( 35.0 ) );

    npc_personality high_agg;
    high_agg.aggression = 10;
    ai_emotion_state st_agg;
    ai_emotion_apply_judge( st_agg, op, high_agg,
                            judge( ai_emotion_mood::angry, ai_emotion_mood_tier::slight,
                                   ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none,
                                   ai_emotion_opinion_tier::none,
                                   ai_emotion_opinion_tier::up_clear ), 10, 1, 10, 1.0 );
    CHECK( st_agg.anger_acc == Approx( 45.5 ) );

    // scale == 0 完全冻结
    ai_emotion_state frozen;
    frozen.trust_acc = 12.0;
    frozen.mood_turn = 5;
    frozen.last_eval_turn = 5;
    const auto rf = ai_emotion_apply_judge( frozen, op, pers,
                                            judge( ai_emotion_mood::angry, ai_emotion_mood_tier::strong,
                                                   ai_emotion_opinion_tier::up_clear,
                                                   ai_emotion_opinion_tier::none,
                                                   ai_emotion_opinion_tier::none,
                                                   ai_emotion_opinion_tier::up_clear ),
                                            100, 2, 10, 0.0 );
    CHECK( rf.scale_frozen );
    CHECK_FALSE( rf.has_change );
    CHECK( frozen.trust_acc == Approx( 12.0 ) );
    CHECK( frozen.mood == ai_emotion_mood::calm );
    CHECK( frozen.last_eval_turn == 5 );
}

TEST_CASE( "ai_emotion_single_turn_and_daily_caps", "[ai_emotion]" )
{
    npc_opinion op;
    npc_personality pers;
    ai_emotion_state st;
    auto j = judge( ai_emotion_mood::warm, ai_emotion_mood_tier::strong,
                    ai_emotion_opinion_tier::up_clear, ai_emotion_opinion_tier::up_clear,
                    ai_emotion_opinion_tier::up_clear, ai_emotion_opinion_tier::up_clear );
    j.sincere_care = true; // 隔离轻夸奖防复读权重，纯测日限与单轮上限
    for( int i = 0; i < 12; ++i ) {
        const auto r = ai_emotion_apply_judge( st, op, pers, j, ( i + 1 ) * 10, 1, 10, 2.0 );
        CHECK( r.delta.trust >= -4 );
        CHECK( r.delta.trust <= 2 );
        CHECK( r.delta.value >= -4 );
        CHECK( r.delta.value <= 2 );
        CHECK( r.delta.fear >= -3 );
        CHECK( r.delta.fear <= 2 );
        CHECK( r.delta.anger >= -2 );
        CHECK( r.delta.anger <= 4 );
    }
    CHECK( st.daily_delta_trust == 2 );
    CHECK( st.daily_delta_value == 2 );
    CHECK( st.daily_delta_fear == 2 );
    // anger 连击解锁后正日上限豁免，记录仍夹在存档范围 [-2,3]
    CHECK( st.daily_delta_anger <= 3 );
    CHECK( st.daily_delta_anger >= -2 );

    // 跨天清零；累积槽余数可大于 99 保留，不在结算外强行截断到 99
    const auto next = ai_emotion_apply_judge( st, op, pers, j, 200, 2, 10, 2.0 );
    CHECK( st.daily_window_day == 2 );
    CHECK( next.delta.trust == 2 );
    CHECK( st.daily_delta_trust == 2 );
    CHECK( st.trust_acc <= 300.0 );
    CHECK( st.value_acc <= 300.0 );
    CHECK( st.fear_acc <= 300.0 );
    CHECK( st.anger_acc <= 300.0 );

    // 软夹与硬顶：trust/value 软夹上界 100 且原生硬上限 100（满 100 不入新正向），fear 保持 15
    npc_opinion soft;
    soft.trust = 101;
    soft.value = 101;
    soft.fear = 15;
    ai_emotion_state st_soft;
    const auto rs = ai_emotion_apply_judge( st_soft, soft, pers, j, 10, 1, 10, 1.0 );
    CHECK( rs.delta.trust == 0 );
    CHECK( rs.delta.value == 0 );
    CHECK( rs.delta.fear == 0 );
    CHECK( st_soft.trust_acc == 0.0 );
    // 好感满 100 正向不入槽；99 可走心 +1 恰好到 100（不超 101）
    soft.trust = 100;
    soft.value = 100;
    auto care_up = judge( ai_emotion_mood::warm, ai_emotion_mood_tier::medium,
                          ai_emotion_opinion_tier::up_clear, ai_emotion_opinion_tier::up_clear );
    care_up.sincere_care = true;
    ai_emotion_state st_soft2;
    ai_emotion_apply_judge( st_soft2, soft, pers, care_up, 10, 1, 10, 1.0 );
    CHECK( st_soft2.trust_acc == Approx( 0.0 ) );
    soft.trust = 99;
    soft.value = 99;
    const auto r99 = ai_emotion_apply_judge( st_soft2, soft, pers, care_up, 11, 1, 10, 2.0 );
    CHECK( r99.delta.trust == 1 );
    CHECK( r99.delta.value == 1 );
}

TEST_CASE( "ai_emotion_dynamic_hostile_buffer_and_apology", "[ai_emotion]" )
{
    npc_opinion op;
    npc_personality pers;
    pers.aggression = 10;
    ai_emotion_state st;
    auto offense = judge( ai_emotion_mood::angry, ai_emotion_mood_tier::strong,
                                ai_emotion_opinion_tier::down_slight,
                                ai_emotion_opinion_tier::none,
                                ai_emotion_opinion_tier::none,
                                ai_emotion_opinion_tier::up_clear );
    offense.severe_offense = true;

    // hostile_lvl = 20 + 0 - 10 = 10，safe_cap = 7
    const auto r1 = ai_emotion_apply_judge( st, op, pers, offense, 10, 1, 10, 1.0 );
    CHECK( r1.hostile_lvl == 10 );
    CHECK( r1.safe_cap == 7 );
    CHECK_FALSE( r1.should_make_angry );
    CHECK( st.offense_streak == 2 ); // severe 新规则 +2
    CHECK( op.anger + r1.delta.anger <= 7 );

    // streak_before=1 未解锁：在安全帽线 safe_cap=7 被卡住（delta 压回 0 并回补槽）
    ai_emotion_state capped;
    capped.offense_streak = 1;
    capped.mood_turn = 20;
    capped.last_decay_turn = 20;
    npc_opinion op7;
    op7.anger = 7;
    const auto rc = ai_emotion_apply_judge( capped, op7, pers, offense, 20, 1, 10, 1.0 );
    CHECK( capped.offense_streak == 3 );
    CHECK( rc.hit_safe_cap );
    CHECK( rc.near_hostile_warning );
    CHECK( rc.warning_level == 1 );
    CHECK( rc.delta.anger == 0 );
    CHECK( capped.anger_acc <= 300.0 );

    // streak_before >= 2 解锁后，severe 冲击步直接跨过 flip_line=7 翻脸
    ai_emotion_state breach;
    breach.offense_streak = 3;
    breach.mood_turn = 20;
    breach.last_decay_turn = 20;
    npc_opinion cur = op7;
    ai_emotion_apply_result last;
    bool saw_unlock_step = false;
    for( int i = 1; i <= 8 && !last.should_make_angry; ++i ) {
        last = ai_emotion_apply_judge( breach, cur, pers, offense, 20 + i, 1, 10, 1.0 );
        CHECK( last.delta.anger >= 1 );
        CHECK( last.delta.anger <= 4 );
        if( last.delta.anger > 0 ) {
            saw_unlock_step = true;
            CHECK( cur.anger + last.delta.anger > 7 );
        }
        cur.anger += last.delta.anger;
        CHECK( breach.daily_delta_anger <= 3 );
        CHECK( breach.daily_delta_anger >= -2 );
    }
    CHECK( saw_unlock_step );
    CHECK( last.warning_level == 2 );
    CHECK( last.should_make_angry );
    CHECK( cur.anger >= last.hostile_lvl );
    CHECK( cur.anger == 10 );

    // 已经越过上锁阈值但非 severe（普通安抚/闲聊）时绝不触发翻脸，且正增量被压为 0
    ai_emotion_state over;
    over.offense_streak = 1;
    over.anger_acc = 200.0;
    npc_opinion high_anger;
    high_anger.anger = 9;
    const auto rover = ai_emotion_apply_judge(
        over, high_anger, pers,
        judge( ai_emotion_mood::calm, ai_emotion_mood_tier::none ), 30, 1, 10, 2.0 );
    CHECK( rover.delta.anger <= 0 );
    CHECK_FALSE( rover.should_make_angry );

    // 真诚道歉降低 offense_streak 与怒意累积
    ai_emotion_state apology;
    apology.offense_streak = 5;
    apology.anger_acc = 60.0;
    apology.mood_turn = 100;
    apology.last_decay_turn = 100;
    auto ap = judge( ai_emotion_mood::sad, ai_emotion_mood_tier::medium,
                           ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none,
                           ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::down_clear );
    ap.sincere_apology = true;
    const auto ra = ai_emotion_apply_judge( apology, op7, pers, ap, 100, 1, 10, 1.0 );
    CHECK( apology.offense_streak == 3 );
    CHECK( apology.anger_acc < 60.0 );
    CHECK( ra.delta.anger <= 0 );
}

TEST_CASE( "ai_emotion_decay_curve_and_rollbacks", "[ai_emotion]" )
{
    ai_emotion_state st;
    st.mood = ai_emotion_mood::annoyed;
    st.mood_intensity = 75;
    st.mood_turn = 0;
    st.last_decay_turn = 0;
    st.last_eval_turn = 0;
    st.offense_streak = 5;
    st.last_offense_turn = 0;
    st.anger_acc = 50.0;

    ai_emotion_decay( st, 0, 10 );
    CHECK( st.mood_intensity == 75 );
    ai_emotion_decay( st, -1, 10 );
    CHECK( st.mood_intensity == 75 );

    ai_emotion_decay( st, 10, 10 );   // 1 小时
    CHECK( st.mood_intensity == 60 );
    CHECK( st.offense_streak == 5 );
    ai_emotion_decay( st, 20, 10 );   // 2 小时
    CHECK( st.mood_intensity == 45 );
    CHECK( st.offense_streak == 4 );
    ai_emotion_decay( st, 40, 10 );   // 4 小时
    CHECK( st.mood_intensity == 15 );
    CHECK( st.offense_streak == 3 );
    // 前 4 小时都是 annoyed（非平静），anger_acc 不回落
    CHECK( st.anger_acc == Approx( 50.0 ) );

    // 6 小时节点时 mood 已在前 5 小时衰减归零转 calm：按整小时平滑扣减 hours*(10/6)
    st.mood = ai_emotion_mood::calm;
    ai_emotion_decay( st, 60, 10 );   // 第 5、6 小时为平静 -> -10/6*2 = -3.3333
    CHECK( st.mood_intensity == 0 );
    CHECK( st.anger_acc == Approx( 50.0 - 20.0 / 6.0 ) );
    ai_emotion_decay( st, 120, 10 );  // 再到第 12 小时
    CHECK( st.offense_streak == 0 );
    CHECK( st.anger_acc == Approx( 50.0 - 80.0 / 6.0 ) );

    // 分段调用与一次性调用严格等价（不受 mood_turn 干扰）
    ai_emotion_state one_shot;
    one_shot.mood = ai_emotion_mood::warm;
    one_shot.mood_intensity = 80;
    one_shot.mood_turn = 500;
    one_shot.last_decay_turn = 100;
    one_shot.last_offense_turn = 300;
    one_shot.offense_streak = 6;
    one_shot.anger_acc = 120.0;
    ai_emotion_state stepped = one_shot;
    ai_emotion_decay( one_shot, 640, 10 );
    for( int t = 105; t <= 640; t += 7 ) {
        ai_emotion_decay( stepped, t, 10 );
    }
    ai_emotion_decay( stepped, 640, 10 );
    CHECK( stepped.last_decay_turn == one_shot.last_decay_turn );
    CHECK( stepped.mood_intensity == one_shot.mood_intensity );
    CHECK( stepped.offense_streak == one_shot.offense_streak );
    CHECK( stepped.anger_acc == Approx( one_shot.anger_acc ) );

    // last_offense_turn 晚于 last_decay_turn 的负商 floor_div 场景：只在真正跨过 2h 整点网格时扣减
    ai_emotion_state neg;
    neg.last_decay_turn = 90;
    neg.last_offense_turn = 115;  // 下一次 2h 边界在 120+... 相对 last_offense_turn 的周期网格：115 + 20 = 135
    neg.offense_streak = 3;
    // floor((124-115)/20)=0，floor((90-115)/20)=floor(-25/20)=-2（而非向零取整的 -1），跨格差为 2
    neg.offense_streak = 5;
    ai_emotion_decay( neg, 124, 10 );
    CHECK( neg.offense_streak == 3 );
    ai_emotion_state neg_once;
    neg_once.last_decay_turn = 90;
    neg_once.last_offense_turn = 115;
    neg_once.offense_streak = 3;
    ai_emotion_decay( neg_once, 200, 10 );
    ai_emotion_state neg_step = neg;
    neg_step.offense_streak = 3;
    for( int t = 91; t <= 200; ++t ) {
        ai_emotion_decay( neg_step, t, 10 );
    }
    CHECK( neg_step.offense_streak == neg_once.offense_streak );
    CHECK( neg_step.last_decay_turn == neg_once.last_decay_turn );

    ai_emotion_state future;
    future.mood_turn = 500;
    CHECK( ai_emotion_is_from_future( future, 400 ) );
    CHECK_FALSE( ai_emotion_is_from_future( future, 500 ) );
    future.mood_turn = 0;
    future.last_eval_turn = 600;
    CHECK( ai_emotion_is_from_future( future, 400 ) );
    future.last_eval_turn = 0;
    future.recent_events.push_back( ai_emotion_event{ 450, "时刻", "摘要" } );
    CHECK( ai_emotion_is_from_future( future, 400 ) );

    // preview_state 不修改原状态；is_from_future 时返回默认 calm
    ai_emotion_state prev_src;
    prev_src.mood = ai_emotion_mood::angry;
    prev_src.mood_intensity = 50;
    prev_src.mood_turn = 10;
    prev_src.last_decay_turn = 10;
    const ai_emotion_state pv = ai_emotion_preview_state( prev_src, 40, 10 );
    CHECK( pv.mood_intensity == 5 );
    CHECK( prev_src.mood_intensity == 50 );
    CHECK( prev_src.mood == ai_emotion_mood::angry );
    const ai_emotion_state pv_fut = ai_emotion_preview_state( future, 400, 10 );
    CHECK( pv_fut.mood == ai_emotion_mood::calm );
    CHECK( pv_fut.mood_intensity == 0 );
}

TEST_CASE( "ai_emotion_file_roundtrip_stamp_and_npc_path", "[ai_emotion]" )
{
    scoped_emotion_dir dir( "file" );
    const std::filesystem::path p = std::filesystem::u8path( "ai_memory/test_emotion.txt" );
    CHECK( ai_emotion_load_via_path( p ).status == ai_emotion_load_status::missing );

    ai_emotion_state st;
    st.mood = ai_emotion_mood::warm;
    st.mood_intensity = 65;
    st.mood_reason = "分享食物";
    st.mood_turn = 31600001;
    st.last_decay_turn = 31600000;  // 故意不等于 mood_turn，验证游标不耦合
    st.last_eval_turn = 31600002;
    st.offense_streak = 2;
    st.last_offense_turn = 31599990;
    st.last_warn_turn = 31599999;
    st.daily_window_day = 42;
    st.daily_delta_trust = 1;
    st.daily_delta_anger = 3;
    st.trust_acc = 12.5678;
    st.value_acc = -20.0;
    st.fear_acc = 0.0;
    st.anger_acc = 5.0;
    st.recent_events.push_back( ai_emotion_event{ 31600001, "10时00分", "信任上升" } );

    CHECK( ai_emotion_save_via_path( p, st, "射命丸·文", 2 ) );
    const std::string text = read_file_text( p );
    CHECK( text.find( "# 格式版本: 1" ) != std::string::npos );
    CHECK( text.find( "31600001" ) != std::string::npos );
    CHECK( text.find( "31,600,001" ) == std::string::npos );
    const auto lr = ai_emotion_load_via_path( p );
    CHECK( lr.status == ai_emotion_load_status::ok );
    CHECK( lr.state.mood == ai_emotion_mood::warm );
    CHECK( lr.state.mood_intensity == 65 );
    CHECK( lr.state.mood_reason == "分享食物" );
    CHECK( lr.state.offense_streak == 2 );
    CHECK( lr.state.daily_delta_trust == 1 );
    CHECK( lr.state.trust_acc == Approx( 12.5678 ).margin( 1e-6 ) );
    CHECK( lr.state.value_acc == Approx( -20.0 ) );
    CHECK( lr.state.last_decay_turn == 31600000 );
    CHECK( lr.state.last_offense_turn == 31599990 );
    CHECK( lr.state.daily_delta_anger == 3 );
    CHECK( lr.raw_text == text );
    CHECK( lr.stamp.mtime_valid );
    CHECK( lr.state.recent_events.size() == 1 );
    CHECK( lr.state.recent_events[0].turn == 31600001 );
    CHECK( lr.state.recent_events[0].summary == "信任上升" );

    // 全角冒号 + 千分位逗号兼容
    const std::string fullwidth =
        "情绪：happy\n情绪强度：1,000\n情绪回合：31,600,009\n信任累积：12,5\n";
    const auto fw = ai_emotion_parse_text( fullwidth );
    CHECK( fw.mood == ai_emotion_mood::happy );
    CHECK( fw.mood_intensity == 100 );
    CHECK( fw.mood_turn == 31600009 );
    CHECK( fw.trust_acc == Approx( 12.5 ) );

    // 外部手改保护（真实调用 save_via_path 带显式预期参数）：
    // 1) load 后外部改写同尺寸文本（size 不变、mtime 可能不变也靠 raw 比对拦截），save 拒绝且保留外部文本
    ai_emotion_load_result before = ai_emotion_load_via_path( p );
    CHECK( before.status == ai_emotion_load_status::ok );
    const std::string external_text = before.raw_text.substr( 0, before.raw_text.size() - 1 ) + "\n";
    std::string same_len_text = before.raw_text;
    same_len_text[0] = '#';
    if( same_len_text.size() >= 2 ) {
        same_len_text[same_len_text.size() - 2] = 'X';
    }
    ( void )external_text;
    write_file_text( p, same_len_text );
    CHECK( read_file_text( p ).size() == before.raw_text.size() );
    ai_emotion_state st2 = before.state;
    st2.mood = ai_emotion_mood::grateful;
    CHECK_FALSE( ai_emotion_save_via_path(
        p, st2, "射命丸·文", 2, &before.stamp, &before.raw_text, true, false ) );
    CHECK( read_file_text( p ) == same_len_text );

    // 2) load 时文件不存在，落盘前外部新建 -> 拒绝写入
    const std::filesystem::path p_new = std::filesystem::u8path( "ai_memory/new_race_emotion.txt" );
    const ai_emotion_load_result miss = ai_emotion_load_via_path( p_new );
    CHECK( miss.status == ai_emotion_load_status::missing );
    write_file_text( p_new, "# 外部新建\n" );
    CHECK_FALSE( ai_emotion_save_via_path( p_new, st2, "射命丸·文", 2,
                                         nullptr, nullptr, false, false, true ) );
    CHECK( read_file_text( p_new ) == "# 外部新建\n" );

    // 3) 未改动的正常窗口可写入成功
    CHECK( ai_emotion_save_via_path( p, st2, "射命丸·文", 2,
                                    &miss.stamp, nullptr, false, true ) ); // 先恢复存在
    const ai_emotion_load_result cur = ai_emotion_load_via_path( p );
    CHECK( cur.status == ai_emotion_load_status::ok );
    CHECK( ai_emotion_save_via_path( p, st, "射命丸·文", 2,
                                    &cur.stamp, &cur.raw_text, true, false ) );

    // 旧文件兼容：缺「上次冒犯回合」与「衰减回合」时分别回退到 mood_turn
    const std::string legacy_text = "情绪: annoyed\n情绪强度: 40\n情绪回合: 888\n";
    const auto lg = ai_emotion_parse_text( legacy_text );
    CHECK( lg.last_decay_turn == 888 );
    CHECK( lg.last_offense_turn == 888 );
    const auto calm_st = ai_emotion_parse_text( "情绪: calm\n情绪强度: 70\n" );
    CHECK( calm_st.mood_intensity == 0 );
    CHECK( ai_emotion_parse_text( "单日怒意变化: 3\n" ).daily_delta_anger == 3 );

    // 目录路径模拟 io_error：load 三态与 save 拒写
    const std::filesystem::path dir_path = std::filesystem::u8path( "ai_memory/blocked_dir" );
    std::filesystem::create_directories( dir_path );
    CHECK( ai_emotion_load_via_path( dir_path ).status == ai_emotion_load_status::io_error );
    CHECK_FALSE( ai_emotion_save_via_path( dir_path, st2, "射命丸·文", 2 ) );

    // NPC ID 冲突回退
    npc who_a = make_test_npc( "射命丸·文", 7 );
    npc who_b = make_test_npc( "射命丸·文", 9 );
    write_file_text( std::filesystem::u8path( "ai_memory/射命丸·文.txt" ),
                     "# AI 对话记忆：射命丸·文（NPC ID 9）\n" );
    CHECK( ai_memory_file( who_a ).u8string().find( "_7.txt" ) != std::string::npos );
    write_file_text( std::filesystem::u8path( "ai_memory/射命丸·文_emotion.txt" ),
                     "# AI 情绪与关系状态：射命丸·文（NPC ID 9）\n" );
    CHECK( ai_emotion_path( who_a ).u8string().find( "_7_emotion.txt" ) != std::string::npos );
    CHECK( ai_emotion_path( who_b ).u8string().find( "_7_emotion.txt" ) == std::string::npos );
}

TEST_CASE( "ai_emotion_prompt_section_no_numbers_and_empty_cases", "[ai_emotion]" )
{
    npc_opinion op;
    npc_personality pers;
    pers.aggression = 10;

    const ai_emotion_state empty;
    CHECK( ai_emotion_format_prompt_section( empty, op, pers, 100, false ).empty() );

    ai_emotion_state future;
    future.mood = ai_emotion_mood::angry;
    future.mood_intensity = 80;
    future.mood_turn = 200;
    CHECK( ai_emotion_format_prompt_section( future, op, pers, 100, true ).empty() );

    ai_emotion_state active;
    active.mood = ai_emotion_mood::annoyed;
    active.mood_intensity = 70;
    active.mood_reason = "被反复打断";
    active.offense_streak = 3;
    active.last_eval_turn = 50;
    active.trust_acc = 30.0;
    const std::string sec = ai_emotion_format_prompt_section( active, op, pers, 100, false );
    CHECK_FALSE( sec.empty() );
    CHECK( sec.find( "此刻情绪与关系状态" ) != std::string::npos );
    CHECK( sec.find( "长期关系底子" ) != std::string::npos );
    CHECK( sec.find( "演绎要求" ) != std::string::npos );
    // active 同时有 trust_acc=30 与 offense_streak=3，但 rel_desc 只在 notable_acc 时输出关系趋势
    CHECK( sec.find( "关系趋势：" ) != std::string::npos );
    CHECK( sec.find( "烦躁" ) != std::string::npos );
    CHECK( sec.find( "忍耐极限" ) != std::string::npos );
    CHECK( sec.find( "20" ) == std::string::npos );
    CHECK( sec.find( "-100" ) == std::string::npos );
    CHECK( sec.find( "30.0" ) == std::string::npos );
    CHECK( sec.find( "op_of_u" ) == std::string::npos );
    const std::string pro = ai_emotion_format_prompt_section( active, op, pers, 100, true );
    CHECK_FALSE( pro.empty() );
    CHECK( pro != sec );
    CHECK( pro.find( "#" ) == std::string::npos );
    CHECK( pro.find( "- " ) == std::string::npos );
    CHECK( pro.find( "\n" ) != std::string::npos );
    CHECK( pro.find( "\n" ) == pro.size() - 1 );
    CHECK( pro.find( "20" ) == std::string::npos );
    CHECK( pro.find( "30" ) == std::string::npos );
    CHECK( pro.find( "烦躁" ) != std::string::npos );

    // 注入使用衰减后预览：离最后更新 10 小时后烦躁应已回落 calm
    ai_emotion_state stale = active;
    stale.mood_turn = 0;
    stale.last_decay_turn = 0;
    stale.offense_streak = 0;
    stale.trust_acc = 0;
    stale.last_eval_turn = 1;
    const std::string decayed_sec = ai_emotion_format_prompt_section(
        stale, op, pers, to_turns<int>( 10_hours ), false );
    CHECK( decayed_sec.find( "此刻即时情绪：平静" ) != std::string::npos );
}

TEST_CASE( "ai_emotion_stage2_judge_prompts_and_queue_cap", "[ai_emotion]" )
{
    const std::string context = "- 当前对玩家的关系档位：友好\n- 当前情绪：平静\n";
    std::string sys;
    std::string user;
    ai_emotion_build_judge_prompts( "射命丸·文", context, "谢谢你帮我捡回笔记本", "多谢啦，下次小心点",
                                    {}, sys, user );

    // 所有 JSON 契约字段名必须出现
    const char *fields[] = {
        "mood", "mood_tier", "trust_tier", "value_tier", "fear_tier", "anger_tier",
        "severe_offense", "sincere_apology", "sincere_care", "reason"
    };
    for( const char *f : fields ) {
        CHECK( sys.find( f ) != std::string::npos );
    }
    // 9 个精确 mood 英文枚举值与档位取值必须列全
    const char *moods[] = {
        "calm", "happy", "warm", "shy", "sad", "annoyed", "angry", "afraid", "grateful"
    };
    for( const char *m : moods ) {
        CHECK( sys.find( m ) != std::string::npos );
    }
    CHECK( sys.find( "down_clear" ) != std::string::npos );
    CHECK( sys.find( "down_slight" ) != std::string::npos );
    CHECK( sys.find( "up_slight" ) != std::string::npos );
    CHECK( sys.find( "up_clear" ) != std::string::npos );

    // 严禁暴露原生敌对阈值或原生数值尺度
    CHECK( sys.find( "20" ) == std::string::npos );
    CHECK( sys.find( "-20" ) == std::string::npos );
    CHECK( sys.find( "op_of_u" ) == std::string::npos );
    CHECK( sys.find( "信任值" ) == std::string::npos );
    CHECK( sys.find( "数值" ) == std::string::npos );

    // 裁判原则关键字：普通寒暄保守、严重冒犯限定、sincere_apology 限定真诚、方向词对称与互斥说明
    CHECK( sys.find( "寒暄" ) != std::string::npos );
    CHECK( sys.find( "致命威胁" ) != std::string::npos );
    CHECK( sys.find( "真诚" ) != std::string::npos );
    CHECK( sys.find( "愤怒上升" ) != std::string::npos );
    CHECK( sys.find( "愤怒消减" ) != std::string::npos );
    CHECK( sys.find( "恐惧加深" ) != std::string::npos );
    CHECK( sys.find( "放松安心" ) != std::string::npos );
    CHECK( sys.find( "戒备恐惧" ) == std::string::npos );
    CHECK( sys.find( "守信与赞美" ) == std::string::npos );
    CHECK( sys.find_first_of( "0123456789" ) == std::string::npos );
    CHECK( user.find( "【玩家这一轮说的话与动作】" ) != std::string::npos );
    CHECK( sys.find( "互斥" ) != std::string::npos );

    // user 段携带 NPC 名、关系档位上下文与双方对话原文
    CHECK( user.find( "射命丸·文" ) != std::string::npos );
    CHECK( user.find( "友好" ) != std::string::npos );
    CHECK( user.find( "谢谢你帮我捡回笔记本" ) != std::string::npos );
    CHECK( user.find( "多谢啦" ) != std::string::npos );

    // 近期对话背景注入与反讽提示；清洗函数剥离中英文冒号表情标签与时间戳前缀
    std::vector<std::pair<std::string, std::string>> recent = {
        { "user", ai_emotion_sanitize_turn_text( "[第2年 春 第1日 10:00] 你是笨蛋吗[[表情:嘲笑]]", 300 ) },
        { "assistant", ai_emotion_sanitize_turn_text( "哼[[表情：无奈]]\t行吧", 300 ) }
    };
    CHECK( recent[0].second.find( "表情" ) == std::string::npos );
    CHECK( recent[0].second.find( "第2年" ) == std::string::npos );
    CHECK( recent[0].second == "你是笨蛋吗" );
    CHECK( recent[1].second == "哼 行吧" );
    std::string sys2;
    std::string user2;
    ai_emotion_build_judge_prompts( "射命丸·文", context, "开你玩笑呢", "哈哈是吗", recent,
                                    sys2, user2 );
    CHECK( user2.find( "你是笨蛋吗" ) != std::string::npos );
    CHECK( user2.find( "仅供理解反讽、玩笑与连续话题，变化判定只针对最新一轮" ) != std::string::npos );
    CHECK( user2.find( "开你玩笑呢" ) < user2.size() );
    CHECK( user2.find( "你是笨蛋吗" ) < user2.find( "开你玩笑呢" ) );

    // 纯队列裁剪：只裁未发队列最旧任务，保留尾部最新任务
    std::deque<ai_emotion_job> q;
    for( int i = 1; i <= 6; ++i ) {
        ai_emotion_job j;
        j.npc_id = character_id( 10 );
        j.turn = i;
        j.player_msg = "msg_" + std::to_string( i );
        q.push_back( j );
    }
    const std::vector<ai_emotion_job> dropped4 = ai_emotion_cap_queue(
                q, AI_EMOTION_QUEUE_PER_NPC_MAX );
    CHECK( dropped4.size() == 2 );
    CHECK( dropped4[0].turn == 1 );
    CHECK( dropped4[1].turn == 2 );
    CHECK( q.size() == 4 );
    CHECK( q.front().turn == 3 );
    CHECK( q.back().turn == 6 );

    // 二次裁剪幂等，未超限不动
    CHECK( ai_emotion_cap_queue( q, AI_EMOTION_QUEUE_PER_NPC_MAX ).empty() );
    CHECK( q.size() == 4 );
    CHECK( AI_EMOTION_QUEUE_GLOBAL_MAX == 8 );

    // 阶段 3 预留状态接口在未产生任何任务时安全返回 idle
    ai_emotion_reset_status_for_tests();
    const ai_emotion_ui_status ui = ai_emotion_get_ui_status( character_id( 99999 ) );
    CHECK( ui.state == ai_emotion_ui_status::idle );
    CHECK( ui.active_count == 0 );
    CHECK( ui.queued_count == 0 );
    CHECK( ai_emotion_pending_count( character_id( 99999 ) ) == 0 );
    CHECK( ai_emotion_pending_total() == 0 );
}

TEST_CASE( "ai_emotion_strict_invariants_and_remainder_release", "[ai_emotion]" )
{
    npc_personality pers;
    const ai_emotion_opinion_tier tiers[] = {
        ai_emotion_opinion_tier::down_clear, ai_emotion_opinion_tier::down_slight,
        ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::up_slight,
        ai_emotion_opinion_tier::up_clear
    };
    // 200+ 组网格穷举：四维单轮落在分档区间（trust/value [-4,2]、fear [-3,2]、anger [-2,4]）、
    // daily_delta 与实际 delta 累加恒一致；fear 下降/安慰绝不允许因阈值下降而触发 should_make_angry。
    int cases_checked = 0;
    for( int f : {-8, -3, 0, 5, 12} ) {
        for( int a : {0, 3, 7, 12} ) {
            for( int agg : {-10, 0, 10} ) {
                for( int i = 0; i < 5; ++i ) {
                    npc_opinion op;
                    op.fear = f;
                    op.anger = a;
                    npc_personality p = pers;
                    p.aggression = agg;
                    ai_emotion_state st;
                    st.offense_streak = ( i % 5 );
                    st.anger_acc = 150.0;
                    st.trust_acc = -250.0;
                    ai_emotion_judge_result j = judge( ai_emotion_mood::calm, ai_emotion_mood_tier::none,
                        tiers[ i % 5 ], tiers[ ( i + 1 ) % 5 ], ai_emotion_opinion_tier::down_clear,
                        tiers[ i % 5 ] );
                    if( i == 0 ) {
                        j.severe_offense = true;
                        j.sincere_apology = true; // 测互斥：severe 优先
                    } else if( i == 1 ) {
                        j.sincere_apology = true;
                    }
                    const int before_daily_a = st.daily_delta_anger;
                    const auto r = ai_emotion_apply_judge( st, op, p, j, 10, 1, 10, 2.0 );
                    CHECK( r.delta.trust >= -4 );
                    CHECK( r.delta.trust <= 2 );
                    CHECK( r.delta.value >= -4 );
                    CHECK( r.delta.value <= 2 );
                    CHECK( r.delta.fear >= -3 );
                    CHECK( r.delta.fear <= 2 );
                    CHECK( r.delta.anger >= -2 );
                    CHECK( r.delta.anger <= 4 );
                    CHECK( st.daily_delta_trust == r.delta.trust );
                    CHECK( st.daily_delta_value == r.delta.value );
                    CHECK( st.daily_delta_fear == r.delta.fear );
                    CHECK( st.daily_delta_anger == std::max( -2, std::min( 3, before_daily_a + r.delta.anger ) ) );
                    if( i < 2 || j.anger_tier == ai_emotion_opinion_tier::down_slight ||
                        j.anger_tier == ai_emotion_opinion_tier::down_clear ||
                        j.sincere_apology ||
                        ( !j.severe_offense &&
                          j.anger_tier != ai_emotion_opinion_tier::up_slight &&
                          j.anger_tier != ai_emotion_opinion_tier::up_clear ) ) {
                        // streak_before < 2 或非 offense_push 或道歉时恒不翻脸
                        CHECK_FALSE( r.should_make_angry );
                    }
                    ++cases_checked;
                }
            }
        }
    }
    CHECK( cases_checked >= 200 );

    // 明确验证：安慰降 fear 时（ anger 已在敌对线附近 ），即使 fear 掉 1 点拉低 eff_hostile 也绝不引爆
    {
        npc_opinion op;
        op.fear = 4;
        op.anger = 14;   // 原 hostile = 20+4 = 24，safe_cap=21；这里测试 fear 下降前后均不触发的另一个例
        pers.aggression = 0;
        ai_emotion_state st;
        st.offense_streak = 5;
        st.anger_acc = 0.0;
        auto comfort = judge( ai_emotion_mood::warm, ai_emotion_mood_tier::medium,
                              ai_emotion_opinion_tier::up_slight, ai_emotion_opinion_tier::none,
                              ai_emotion_opinion_tier::down_clear, ai_emotion_opinion_tier::down_slight );
        op.anger = 20;   // 已达 eff_hostile-4 附近；若 fear 降 1 且错用新 fear 算 cap 会误推正增量
        const auto r = ai_emotion_apply_judge( st, op, pers, comfort, 10, 1, 10, 2.0 );
        CHECK( r.delta.fear <= 0 );
        CHECK( r.delta.anger <= 0 );
        CHECK_FALSE( r.should_make_angry );

        op.fear = 2;
        op.anger = 19;   // 旧 hostile=22, cap=19；fear 降到 1 后新 hostile=21, cap=18 < 19。
        st = ai_emotion_state{};
        st.anger_acc = 200.0; // 余数充足，若 cap 误用新 fear 会算出 +1
        const auto r2 = ai_emotion_apply_judge( st, op, pers, comfort, 10, 1, 10, 2.0 );
        CHECK( r2.delta.anger <= 0 );
        CHECK_FALSE( r2.should_make_angry );
    }

    // 大额 raw 多步吐出与单次回补：severe anger raw = 35 + 265 = 300 稳定出 +3 步
    {
        pers.aggression = 0;
        ai_emotion_state st;
        st.anger_acc = 0.0;
        st.offense_streak = 3; // 解锁路径
        auto j = judge( ai_emotion_mood::angry, ai_emotion_mood_tier::none,
                        ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none,
                        ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none );
        j.severe_offense = true;
        // 第 1 轮：raw = 35 + 265 = 300，出 +3 步余 0；解锁路径单轮上限 +4 不裁
        const auto r1 = ai_emotion_apply_judge( st, npc_opinion{}, pers, j, 10, 1, 10, 1.0 );
        CHECK( r1.delta.anger == 3 );
        CHECK( st.anger_acc == Approx( 0.0 ) );
        // scale=2 时 raw = 600，向零取整出 6 步但单次夹到 +3，余 300 保留（槽限幅 300）
        const auto r2 = ai_emotion_apply_judge( st, npc_opinion{}, pers, j, 20, 1, 10, 2.0 );
        CHECK( r2.delta.anger == 3 );
        CHECK( st.anger_acc == Approx( 300.0 ) );

        // 日上限满 3 时：非解锁路径 step 回补到 anger_acc；解锁路径豁免 +3 日限仍产正 delta
        ai_emotion_state full_day;
        full_day.daily_window_day = 1;
        full_day.daily_delta_anger = 3;
        full_day.offense_streak = 0;
        full_day.mood = ai_emotion_mood::annoyed; // 非 calm，隔离 6h 平滑 anger_acc 扣减对断言的干扰
        full_day.mood_intensity = 50;
        full_day.mood_turn = 10;
        full_day.last_decay_turn = 10;
        full_day.anger_acc = 105.0;
        npc_opinion op_low;
        op_low.anger = 0;
        auto anger_up = judge( ai_emotion_mood::angry, ai_emotion_mood_tier::none,
                               ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none,
                               ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::up_slight );
        const auto rf = ai_emotion_apply_judge( full_day, op_low, pers, anger_up, 20, 1, 10, 1.0 );
        CHECK( rf.delta.anger == 0 );
        CHECK( full_day.daily_delta_anger == 3 );
        // raw = 20，105 + 20 = 125 -> settle step=+1 剩 25；delta 被日限裁成 0 -> 回补 100 得 125
        CHECK( full_day.anger_acc == Approx( 125.0 ) );

        ai_emotion_state full_day_unlock = full_day;
        full_day_unlock.offense_streak = 3;
        full_day_unlock.anger_acc = 105.0;
        const auto rf_unlock = ai_emotion_apply_judge( full_day_unlock, op_low, pers, anger_up, 21, 1, 10, 1.0 );
        CHECK( rf_unlock.delta.anger == 1 );
        CHECK( full_day_unlock.daily_delta_anger == 3 ); // 记录仍夹在 [-2,3]
        CHECK( full_day_unlock.anger_acc == Approx( 25.0 ) );

        // severe 与 apology 同 true：按 severe 处理，apology 的 -35 不叠加
        // （streak_before=0 未解锁，+3 步被单轮上限 +2 裁掉 1 步回补，槽余 100）
        ai_emotion_state both;
        both.last_offense_turn = 10;
        auto j_both = judge( ai_emotion_mood::angry, ai_emotion_mood_tier::none,
                             ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none,
                             ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none );
        j_both.severe_offense = true;
        j_both.sincere_apology = true;
        const auto rb = ai_emotion_apply_judge( both, npc_opinion{}, pers, j_both, 20, 1, 10, 1.0 );
        CHECK( rb.delta.anger == 2 );
        CHECK( both.anger_acc == Approx( 100.0 ) );
        CHECK( both.offense_streak == 2 ); // severe 优先且 +2
        CHECK( both.last_offense_turn == 20 );

        // 同日不同累计：last_offense_turn 在 anger up 但未出整数 step 时也刷新
        ai_emotion_state s_up;
        ai_emotion_apply_judge( s_up, npc_opinion{}, pers, anger_up, 33, 1, 10, 1.0 );
        CHECK( s_up.anger_acc == Approx( 20.0 ) );
        CHECK( s_up.last_offense_turn == 33 );
        // last_offense_turn 不进入旧式单调限制（不要求 > last_decay_turn），序列化往返一致
        CHECK( ai_emotion_parse_text( ai_emotion_serialize_text( s_up, "测试", 1 ) )
               .last_offense_turn == 33 );
    }

    // mood 与 mood_reason 一致性规则
    {
        npc_opinion op;
        ai_emotion_state st;
        st.mood = ai_emotion_mood::annoyed;
        st.mood_intensity = 60;
        st.mood_reason = "旧原因";
        const int mt = st.mood_turn;
        // calm 带消气信号（soothe）时即使有强度也强制归零且清 reason（不被负面惯性拦截）
        auto j_cal = judge( ai_emotion_mood::calm, ai_emotion_mood_tier::slight,
                            ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none,
                            ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::down_slight );
        ai_emotion_apply_judge( st, op, pers, j_cal, mt + 1, 1, 10, 1.0 );
        CHECK( st.mood == ai_emotion_mood::calm );
        CHECK( st.mood_intensity == 0 );
        CHECK( st.mood_reason.empty() );
        // 切到 sad（medium）无 reason -> 新基准强度 55、reason 空
        ai_emotion_apply_judge( st, op, pers,
            judge( ai_emotion_mood::sad, ai_emotion_mood_tier::medium ), mt + 2, 1, 10, 1.0 );
        CHECK( st.mood == ai_emotion_mood::sad );
        CHECK( st.mood_intensity == 55 );
        // 同 mood 空 reason 保留旧 reason 需要先有 reason：给 reason 后同 mood 无 reason 保留
        auto j_sad_r = judge( ai_emotion_mood::sad, ai_emotion_mood_tier::none );
        j_sad_r.reason = "还在难过";
        ai_emotion_apply_judge( st, op, pers, j_sad_r, mt + 3, 1, 10, 1.0 );
        CHECK( st.mood_intensity == 55 ); // 同 mood 且 tier none：保持原强度（>=25）
        ai_emotion_apply_judge( st, op, pers, j_sad_r, mt + 4, 1, 10, 1.0 );
        CHECK( st.mood_intensity == 55 );
        CHECK( st.mood_reason == "还在难过" );
        // 切到新 mood（带 soothe 不受惯性拦截）且 tier none 给基础强度 30
        auto j_happy_none = judge( ai_emotion_mood::happy, ai_emotion_mood_tier::none,
                                   ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none,
                                   ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::down_slight );
        ai_emotion_apply_judge( st, op, pers, j_happy_none, mt + 5, 1, 10, 1.0 );
        CHECK( st.mood == ai_emotion_mood::happy );
        CHECK( st.mood_intensity == 30 );
        CHECK( st.mood_reason.empty() );
    }

    // 回档未来截断与清空重置不再锁死
    {
        ai_emotion_state fut;
        fut.mood = ai_emotion_mood::angry;
        fut.mood_intensity = 90;
        fut.mood_turn = 5000;
        fut.last_eval_turn = 5001;
        fut.last_offense_turn = 4999;
        fut.last_warn_turn = 5002;
        fut.recent_events.push_back( ai_emotion_event{ 5000, "t", "未来" } );
        fut.recent_events.push_back( ai_emotion_event{ 100, "t0", "过去" } );
        CHECK( ai_emotion_clamp_future( fut, 1000 ) );
        CHECK_FALSE( ai_emotion_is_from_future( fut, 1000 ) );
        CHECK( fut.mood_turn == 1000 );
        CHECK( fut.last_eval_turn == 1000 );
        CHECK( fut.recent_events.size() == 1 );
        CHECK_FALSE( ai_emotion_clamp_future( fut, 1000 ) );
        // 截断后新一轮 apply_judge 能正常推进 last_eval_turn 与原生 delta
        npc_personality p;
        const auto r = ai_emotion_apply_judge( fut, npc_opinion{}, p,
            judge( ai_emotion_mood::warm, ai_emotion_mood_tier::slight,
                   ai_emotion_opinion_tier::up_clear ), 1010, 1, 10, 1.0 );
        CHECK( !r.scale_frozen );
        CHECK( fut.last_eval_turn == 1010 );
        const ai_emotion_state reset = ai_emotion_reset_state();
        CHECK_FALSE( ai_emotion_is_from_future( reset, 1000 ) );
        CHECK( reset.mood == ai_emotion_mood::calm );
        CHECK( reset.trust_acc == 0.0 );
        CHECK( reset.mood_turn == 0 );
        CHECK( reset.last_decay_turn == 0 );
        CHECK( reset.last_eval_turn == 0 );
        CHECK( reset.daily_window_day == 0 );

        // 带时间基线的重置：时间字段初始化为当前回合/天数，其余清零
        ai_emotion_state timed = ai_emotion_reset_state( 50000, 7 );
        CHECK( timed.mood_turn == 50000 );
        CHECK( timed.last_decay_turn == 50000 );
        CHECK( timed.last_eval_turn == 50000 );
        CHECK( timed.daily_window_day == 7 );
        CHECK( timed.last_offense_turn == 0 );
        CHECK( timed.mood == ai_emotion_mood::calm );
        CHECK( timed.mood_intensity == 0 );
        CHECK( timed.trust_acc == 0.0 );
        CHECK( timed.anger_acc == 0.0 );
        CHECK_FALSE( ai_emotion_is_from_future( timed, 50000 ) );

        // 同日（now_day 不变）下轮 apply_judge：日限与 last_eval_turn 正确推进
        npc_personality rp;
        ai_emotion_apply_result same_day = ai_emotion_apply_judge(
            timed, npc_opinion{}, rp,
            judge( ai_emotion_mood::happy, ai_emotion_mood_tier::slight,
                   ai_emotion_opinion_tier::up_clear ), 50010, 7, 10, 1.0 );
        CHECK( !same_day.scale_frozen );
        CHECK( timed.daily_window_day == 7 );
        CHECK( timed.last_eval_turn == 50010 );
        CHECK( timed.mood == ai_emotion_mood::happy );
        CHECK( timed.daily_delta_trust == same_day.delta.trust );
        // 跨天（now_day 变为 8）下轮 apply_judge：日限正确清零重算
        // （trust_acc 每 100 点兑换 1 点原生 trust，预置槽内余量使当轮稳定产出负整数 delta）
        timed.daily_delta_trust = 5;
        timed.trust_acc = -50.0;
        ai_emotion_apply_result next_day = ai_emotion_apply_judge(
            timed, npc_opinion{}, rp,
            judge( ai_emotion_mood::angry, ai_emotion_mood_tier::medium,
                   ai_emotion_opinion_tier::down_clear ), 50100, 8, 10, 1.0 );
        CHECK( !next_day.scale_frozen );
        CHECK( timed.daily_window_day == 8 );
        CHECK( timed.daily_delta_trust == next_day.delta.trust );
        CHECK( next_day.delta.trust < 0 );
        CHECK( timed.daily_delta_trust < 0 );
    }

    // 侧栏配色与文案前缀统一 helper 契约（纯逻辑，不触碰 ui_manager/g）
    SECTION( "sidebar_color_and_prefix_consistent" ) {
        CHECK( ai_emotion_color_for( ai_emotion_mood::happy ) == c_light_green );
        CHECK( ai_emotion_color_for( ai_emotion_mood::warm ) == c_light_green );
        CHECK( ai_emotion_color_for( ai_emotion_mood::grateful ) == c_light_green );
        CHECK( ai_emotion_color_for( ai_emotion_mood::calm ) == c_light_gray );
        CHECK( ai_emotion_color_for( ai_emotion_mood::annoyed ) == c_yellow );
        CHECK( ai_emotion_color_for( ai_emotion_mood::shy ) == c_yellow );
        CHECK( ai_emotion_color_for( ai_emotion_mood::angry ) == c_red );
        CHECK( ai_emotion_color_for( ai_emotion_mood::afraid ) == c_magenta );
        CHECK( ai_emotion_color_for( ai_emotion_mood::sad ) == c_light_blue );

        // 侧栏/面板共用纯情绪程度词：无数字、无方括号标签、无「心情:」前缀
        ai_emotion_state st;
        st.mood = ai_emotion_mood::angry;
        st.mood_intensity = 85;
        CHECK( ai_emotion_mood_word( st ) == "很生气" );
        CHECK( ai_emotion_sidebar_text( st, 0, 10 ) == "很生气" );
        CHECK( ai_emotion_mood_word( st ).find_first_of( "0123456789[]【】" ) ==
               std::string::npos );
        // 与 sidebar_text 对同一衰减态的词完全一致
        st.mood = ai_emotion_mood::annoyed;
        st.mood_intensity = 40;
        CHECK( ai_emotion_mood_word( st ) == "有些烦躁" );
        CHECK( ai_emotion_sidebar_text( st, 0, 10 ) == ai_emotion_mood_word( st ) );
        // 积累状态不再在词尾追加 [怒意积压]/[亲近积累]
        st.anger_acc = 60.0;
        st.offense_streak = 2;
        CHECK( ai_emotion_mood_word( st ) == "有些烦躁" );
        st.offense_streak = 0;
        st.trust_acc = 50.0;
        CHECK( ai_emotion_mood_word( st ) == "有些烦躁" );

        // calm 无论强度多少都只返回「平静」
        st.mood = ai_emotion_mood::calm;
        st.mood_intensity = 50;
        st.anger_acc = 80.0;
        CHECK( ai_emotion_mood_word( st ) == "平静" );
        // 三档程度词与未来记录显示
        CHECK( ai_emotion_mood_word_with_degree( ai_emotion_mood::shy, 10 ) == "害羞" );
        CHECK( ai_emotion_mood_word_with_degree( ai_emotion_mood::happy, 45 ) == "挺开心" );
        CHECK( ai_emotion_mood_word_with_degree( ai_emotion_mood::sad, 70 ) == "很失落" );
        CHECK( ai_emotion_mood_word_with_degree( ai_emotion_mood::afraid, 70 ) == "很害怕" );
        ai_emotion_state fut = st;
        fut.mood_turn = 9999;
        fut.last_decay_turn = 9999;
        CHECK( ai_emotion_sidebar_text( fut, 0, 10 ) == "未知" );
        // 派发通知默认不带过期并发丢弃标记（仅 job.turn < last_eval_turn 分支置 true 静默）
        ai_emotion_poll_notice def_notice;
        CHECK( !def_notice.superseded_drop );
        CHECK( !def_notice.rollback_blocked );
    }

    SECTION( "url_normalize_http_error_detail_and_last_error_helpers" ) {
        // URL 归一：根地址 / /v1 / 完整 chat/completions 地址统一成服务根地址
        CHECK( ai_emotion_normalize_base_url( "http://127.0.0.1:8788" ) == "http://127.0.0.1:8788" );
        CHECK( ai_emotion_normalize_base_url( "http://127.0.0.1:8788/" ) == "http://127.0.0.1:8788" );
        CHECK( ai_emotion_normalize_base_url( "http://127.0.0.1:8788/v1" ) == "http://127.0.0.1:8788" );
        CHECK( ai_emotion_normalize_base_url( "http://127.0.0.1:8788/v1/" ) == "http://127.0.0.1:8788" );
        CHECK( ai_emotion_normalize_base_url( "http://127.0.0.1:8788/v1/chat/completions" ) ==
               "http://127.0.0.1:8788" );
        CHECK( ai_emotion_normalize_base_url( "http://127.0.0.1:8788/chat/completions" ) ==
               "http://127.0.0.1:8788" );
        CHECK( ai_emotion_normalize_base_url( "http://127.0.0.1:8788/v1/chat/completions/" ) ==
               "http://127.0.0.1:8788" );
        CHECK( ai_emotion_normalize_base_url( "https://api.example.com/openai/v1" ) ==
               "https://api.example.com/openai" );
        // 尾部空白清洗，非末尾的路径段不被误删
        CHECK( ai_emotion_normalize_base_url( " http://127.0.0.1:8788/v1/ \r\n" ) ==
               "http://127.0.0.1:8788" );
        CHECK( ai_emotion_normalize_base_url( "" ).empty() );

        // HTTP 错误详情提取：wb-proxy OpenAI 格式 error.message、字符串 error、纯文本与非 JSON 兜底
        CHECK( ai_emotion_extract_http_error_detail(
                   R"({"error":{"message":"model not found","type":"invalid_request_error"}})" ) ==
               "model not found" );
        CHECK( ai_emotion_extract_http_error_detail( R"({"error":"bad route"})" ) == "bad route" );
        CHECK( ai_emotion_extract_http_error_detail( R"({"message":"Not Found"})" ) == "Not Found" );
        CHECK( ai_emotion_extract_http_error_detail( "<html>404 Not Found</html>" ) ==
               "<html>404 Not Found</html>" );
        CHECK( ai_emotion_extract_http_error_detail( "" ).empty() );
        // 换行替换为空格且截断不超过 80 字符（长串）
        const std::string long_body( 200, 'a' );
        const std::string clipped = ai_emotion_extract_http_error_detail( long_body );
        // em_clip 保留 max_chars-1 个原字符并追加 UTF-8 省略号（3 字节），总字节数 <= 79+3=82
        CHECK( clipped.size() <= 82 );
        CHECK( clipped.size() > 70 );
        CHECK( ai_emotion_extract_http_error_detail(
                   "line1\nline2" ).find( '\n' ) == std::string::npos );

        // last_error 纯数据 getter：未知 NPC 返回空字符串，清空任务不崩溃
        CHECK( ai_emotion_last_error( character_id( 999888777 ) ).empty() );
        ai_emotion_clear_tasks_for_npc( character_id( 999888777 ) );
        CHECK( ai_emotion_last_error( character_id( 999888777 ) ).empty() );
    }

    // 清理单 NPC 任务后 pending 归零
    ai_emotion_clear_tasks_for_npc( character_id( 424242 ) );
    CHECK( ai_emotion_pending_count( character_id( 424242 ) ) == 0 );
}

TEST_CASE( "ai_emotion_two_layer_mood_inertia_and_praise_weights", "[ai_emotion]" )
{
    npc_personality pers; // 全 0 性格：trust_mult / anger_mult = 1.0
    npc_opinion op;

    // 1) 即时心情同向累加：medium 基准 55，同向延续 +15 快速推高
    ai_emotion_state st;
    ai_emotion_apply_judge( st, op, pers, judge( ai_emotion_mood::shy, ai_emotion_mood_tier::medium ), 10, 1, 10, 1.0 );
    CHECK( st.mood_intensity == 55 );
    ai_emotion_apply_judge( st, op, pers, judge( ai_emotion_mood::shy, ai_emotion_mood_tier::medium ), 11, 1, 10, 1.0 );
    CHECK( st.mood_intensity == 70 );
    ai_emotion_apply_judge( st, op, pers, judge( ai_emotion_mood::shy, ai_emotion_mood_tier::medium ), 12, 1, 10, 1.0 );
    CHECK( st.mood_intensity == 85 ); // >= 80 快速到位

    // 2) 情绪惯性防洗白：angry 85 遇无 soothe 的 calm/happy 保留 angry 每次 -20
    ai_emotion_state angry_st;
    angry_st.mood = ai_emotion_mood::angry;
    angry_st.mood_intensity = 85;
    angry_st.mood_reason = "被强行触碰";
    angry_st.mood_turn = 10;
    angry_st.last_decay_turn = 10;
    ai_emotion_apply_judge( angry_st, op, pers,
                            judge( ai_emotion_mood::calm, ai_emotion_mood_tier::none ), 11, 1, 10, 1.0 );
    CHECK( angry_st.mood == ai_emotion_mood::angry );
    CHECK( angry_st.mood_intensity == 65 );
    CHECK( angry_st.mood_reason == "被强行触碰" );
    ai_emotion_apply_judge( angry_st, op, pers,
                            judge( ai_emotion_mood::happy, ai_emotion_mood_tier::medium ), 12, 1, 10, 1.0 );
    CHECK( angry_st.mood == ai_emotion_mood::angry );
    CHECK( angry_st.mood_intensity == 45 );
    ai_emotion_apply_judge( angry_st, op, pers,
                            judge( ai_emotion_mood::calm, ai_emotion_mood_tier::none ), 13, 1, 10, 1.0 );
    CHECK( angry_st.mood == ai_emotion_mood::angry );
    CHECK( angry_st.mood_intensity == 25 );

    // sincere_apology 纯降温：作用于原心情，强度 25 扣 35 -> <=0 转 calm/0 清 reason
    auto ap_j = judge( ai_emotion_mood::annoyed, ai_emotion_mood_tier::none );
    ap_j.sincere_apology = true;
    ai_emotion_apply_judge( angry_st, op, pers, ap_j, 14, 1, 10, 1.0 );
    CHECK( angry_st.mood == ai_emotion_mood::calm ); // 25 - 35 <= 0 -> 强制 calm/0
    CHECK( angry_st.mood_intensity == 0 );
    CHECK( angry_st.mood_reason.empty() );

    // sincere_apology 不被裁判改写成 sad，而是保留 angry 降温 50 - 35 = 15（<25 降级 annoyed）
    angry_st.mood = ai_emotion_mood::angry;
    angry_st.mood_intensity = 50;
    ap_j = judge( ai_emotion_mood::sad, ai_emotion_mood_tier::medium );
    ap_j.sincere_apology = true;
    ai_emotion_apply_judge( angry_st, op, pers, ap_j, 15, 1, 10, 1.0 );
    CHECK( angry_st.mood == ai_emotion_mood::annoyed );
    CHECK( angry_st.mood_intensity == 15 );

    // anger_tier=down_clear 提供 soothe，可正常消气切换 calm/0
    auto clear_j = judge( ai_emotion_mood::calm, ai_emotion_mood_tier::none,
                          ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none,
                          ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::down_clear );
    ai_emotion_apply_judge( angry_st, op, pers, clear_j, 16, 1, 10, 1.0 );
    CHECK( angry_st.mood == ai_emotion_mood::calm );
    CHECK( angry_st.mood_intensity == 0 );

    // 更激烈的愤怒升级不受惯性拦截：angry 45 遇 annoyed -> angry strong 切 angry 75
    angry_st.mood = ai_emotion_mood::angry;
    angry_st.mood_intensity = 45;
    ai_emotion_apply_judge( angry_st, op, pers,
                            judge( ai_emotion_mood::angry, ai_emotion_mood_tier::strong ), 17, 1, 10, 1.0 );
    CHECK( angry_st.mood_intensity == 95 ); // 同 mood angry 45 vs 基准 75 -> max(45,75)+20 = 95
    ai_emotion_apply_judge( angry_st, op, pers,
                            judge( ai_emotion_mood::angry, ai_emotion_mood_tier::strong ), 18, 1, 10, 1.0 );
    CHECK( angry_st.mood_intensity == 100 );

    // 3) 关系吸收权重：cur_trust=100 硬顶不入槽；cur_trust=99 走心 +1 恰好到 100；中低信任正常入槽
    npc_opinion full_op;
    full_op.trust = 100;
    full_op.value = 100;
    ai_emotion_state care_st;
    care_st.trust_acc = 40.0; // 预置余数，验证满值不入槽不动 acc
    auto care_j = judge( ai_emotion_mood::grateful, ai_emotion_mood_tier::slight,
                         ai_emotion_opinion_tier::up_clear, ai_emotion_opinion_tier::up_clear );
    care_j.sincere_care = true;
    const auto care_res = ai_emotion_apply_judge( care_st, full_op, pers, care_j, 10, 1, 10, 2.0 );
    CHECK( care_res.delta.trust == 0 );
    CHECK( care_st.trust_acc == Approx( 40.0 ) );
    full_op.trust = 99;
    full_op.value = 99;
    ai_emotion_state near_full_st;
    const auto near_full_res = ai_emotion_apply_judge( near_full_st, full_op, pers, care_j, 11, 1, 10, 2.0 );
    CHECK( near_full_res.delta.trust == 1 );
    CHECK( near_full_res.delta.value == 1 );
    CHECK( full_op.trust + near_full_res.delta.trust == 100 );
    npc_opinion mid_op;
    mid_op.trust = 30;
    ai_emotion_state mid_st;
    ai_emotion_apply_judge( mid_st, mid_op, pers, care_j, 12, 1, 10, 1.0 );
    CHECK( mid_st.trust_acc == Approx( 50.0 ) );

    // 非走心轻夸奖首下 0.35、同签名重复 0.30 / 0.25 / 0.20 保底（整数百分比）
    ai_emotion_state light_st;
    const auto light_j = judge( ai_emotion_mood::happy, ai_emotion_mood_tier::slight,
                                ai_emotion_opinion_tier::up_slight ); // raw 25
    const double expect_w[] = { 8.75, 7.5, 6.25, 5.0, 5.0 };
    double expected_acc = 0.0;
    for( int i = 0; i < 5; ++i ) {
        ai_emotion_apply_judge( light_st, op, pers, light_j, 10 + i, 1, 10, 1.0 );
        expected_acc += expect_w[i];
        CHECK( light_st.trust_acc == Approx( expected_acc ).margin( 1e-6 ) );
    }
    // 换签名（trust up_slight -> trust up_clear）后回到 0.35，praise_chain 归零
    auto other_light = judge( ai_emotion_mood::happy, ai_emotion_mood_tier::slight,
                              ai_emotion_opinion_tier::up_clear ); // 50 * 0.35 = 17.5 只进 trust_acc
    ai_emotion_apply_judge( light_st, op, pers, other_light, 20, 1, 10, 1.0 );
    CHECK( light_st.trust_acc == Approx( expected_acc + 17.5 ).margin( 1e-6 ) );
    CHECK( light_st.praise_chain == 0 );

    // 负向 down_clear 不打折，全额 -50 进槽
    ai_emotion_state neg_st;
    ai_emotion_apply_judge( neg_st, op, pers,
                            judge( ai_emotion_mood::sad, ai_emotion_mood_tier::slight,
                                   ai_emotion_opinion_tier::down_clear ), 10, 1, 10, 1.0 );
    CHECK( neg_st.trust_acc == Approx( -50.0 ) );

    // praise_chain 序列化往返、旧文件缺省值与整小时衰减 -1
    CHECK( ai_emotion_parse_text( ai_emotion_serialize_text( light_st, "测试", 1 ) )
           .last_praise_sig == light_st.last_praise_sig );
    const auto legacy = ai_emotion_parse_text( "情绪: calm\n连续冒犯: 1\n" );
    CHECK( legacy.praise_chain == 0 );
    CHECK( legacy.last_praise_sig == -1 );
    ai_emotion_state dec_chain;
    dec_chain.last_decay_turn = 0;
    dec_chain.mood_turn = 0;
    dec_chain.praise_chain = 3;
    ai_emotion_decay( dec_chain, 25, 10 ); // 2 整小时 -> praise_chain -2
    CHECK( dec_chain.praise_chain == 1 );

    // JSON 解析 sincere_care 可选兼容
    ai_emotion_judge_result parsed;
    std::string perr;
    const std::string base_json =
        R"({"mood":"happy","mood_tier":"slight","trust_tier":"none","value_tier":"none","fear_tier":"none","anger_tier":"none")";
    CHECK( ai_emotion_parse_judge_json( base_json + ",\"sincere_care\":true}", "stop", parsed, perr ) );
    CHECK( parsed.sincere_care );
    CHECK( ai_emotion_parse_judge_json( base_json + "}", "stop", parsed, perr ) );
    CHECK_FALSE( parsed.sincere_care );
}

TEST_CASE( "ai_emotion_two_layer_streak_unlock_prompt_and_event_summary", "[ai_emotion]" )
{
    npc_personality pers;
    npc_opinion op;

    // 1) offense_streak 新互斥规则：severe +2、apology -2、生气 up_clear +1、up_slight(非 angry/annoyed) +0、平静 -1
    int turn_seq = 100;
    auto run_once = [&]( ai_emotion_judge_result j, ai_emotion_state &target ) {
        return ai_emotion_apply_judge( target, op, pers, j, ++turn_seq, 1, 10, 1.0 );
    };
    ai_emotion_state st;
    auto sev = judge( ai_emotion_mood::angry, ai_emotion_mood_tier::medium );
    sev.severe_offense = true;
    run_once( sev, st );
    CHECK( st.offense_streak == 2 );
    auto angry_clear = judge( ai_emotion_mood::angry, ai_emotion_mood_tier::medium,
                              ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none,
                              ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::up_clear );
    run_once( angry_clear, st );
    CHECK( st.offense_streak == 3 );
    auto annoyed_slight = judge( ai_emotion_mood::annoyed, ai_emotion_mood_tier::slight,
                                 ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none,
                                 ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::up_slight );
    run_once( annoyed_slight, st );
    CHECK( st.offense_streak == 4 );
    auto calm_slight_anger = judge( ai_emotion_mood::calm, ai_emotion_mood_tier::none,
                                    ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none,
                                    ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::up_slight );
    run_once( calm_slight_anger, st );
    CHECK( st.offense_streak == 4 ); // up_slight 但 mood=calm -> +0
    auto ap = judge( ai_emotion_mood::sad, ai_emotion_mood_tier::slight );
    ap.sincere_apology = true;
    run_once( ap, st );
    CHECK( st.offense_streak == 2 ); // -2
    run_once( judge( ai_emotion_mood::calm, ai_emotion_mood_tier::none ), st );
    CHECK( st.offense_streak == 1 ); // 平静 -1

    // 2) 翻脸解锁新条件：streak_before>=2 无需 severe，anger up_slight/up_clear 且非道歉即可跨线；道歉绝不解锁
    npc_personality agg_pers; // aggression=10 -> hostile_lvl=10, safe_cap=7
    agg_pers.aggression = 10;
    ai_emotion_state breach;
    breach.offense_streak = 3;
    breach.anger_acc = 100.0; // 预置余量确保本轮能产出正整数 anger delta
    npc_opinion near_hostile;
    near_hostile.fear = 0;
    near_hostile.anger = 9;  // 越过 safe_cap=7 卡着安全帽，未达 eff_hostile=10
    const auto bres = ai_emotion_apply_judge( breach, near_hostile, agg_pers, annoyed_slight, 10, 1, 10, 1.0 );
    CHECK( bres.delta.anger == 1 );
    CHECK( bres.delta.anger > 0 );
    CHECK( near_hostile.anger + bres.delta.anger >= bres.hostile_lvl );
    CHECK( bres.should_make_angry );

    ai_emotion_state ap_block = breach;
    ap_block.offense_streak = 3;
    ap_block.anger_acc = 150.0;
    ap.sincere_apology = true;
    auto ap_ang = annoyed_slight; // 即使 anger_tier=up_slight，只要 sincere_apology=true 也不解锁
    ap_ang.sincere_apology = true;
    const auto ap_res = ai_emotion_apply_judge( ap_block, near_hostile, agg_pers, ap_ang, 20, 1, 10, 1.0 );
    CHECK( ap_res.delta.anger <= 0 ); // 安全帽压回 0
    CHECK_FALSE( ap_res.should_make_angry );

    // 3) 怒火外溢：angry/strong 且 anger up_slight 额外 +25（20 + 25 = 45 进 anger_acc）
    ai_emotion_state spill;
    const auto spill_res = ai_emotion_apply_judge(
        spill, op, pers,
        judge( ai_emotion_mood::angry, ai_emotion_mood_tier::strong,
               ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none,
               ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::up_slight ), 10, 1, 10, 1.0 );
    CHECK( spill.anger_acc == Approx( 45.0 ) );

    // 4) 裁判 prompt 与注入段契约：含 sincere_care / 越界说明、无阿拉伯数字阈值
    std::string sys, user;
    ai_emotion_build_judge_prompts( "测试NPC", "关系友好", "玩家动作", "NPC抗拒", {}, sys, user );
    CHECK( sys.find( "sincere_care" ) != std::string::npos );
    CHECK( sys.find( "无视 NPC 明确拒绝/警告" ) != std::string::npos );
    CHECK( sys.find( "20" ) == std::string::npos );
    CHECK( sys.find( "100" ) == std::string::npos );

    ai_emotion_state sec_st;
    sec_st.mood = ai_emotion_mood::angry;
    sec_st.mood_intensity = 70;
    sec_st.mood_reason = "被推搡";
    sec_st.last_eval_turn = 5;
    sec_st.trust_acc = 50.0;
    sec_st.anger_acc = 30.0; // 正负槽同时 notable 时负向/怒火优先于信任累积
    const std::string sec = ai_emotion_format_prompt_section( sec_st, op, pers, 5, false );
    CHECK( sec.find( "# 此刻情绪与关系状态" ) == 0 );
    CHECK( sec.find( "长期关系底子：" ) != std::string::npos );
    CHECK( sec.find( "演绎要求：" ) != std::string::npos );
    CHECK( sec.find( "火气还在积攒" ) != std::string::npos );
    CHECK( sec.find( "心里更愿意亲近你" ) == std::string::npos );
    CHECK( sec.find( "戒备心" ) == std::string::npos );
    CHECK( sec.find( "怒意" ) == std::string::npos );
    CHECK( sec.find_first_of( "0123456789" ) == std::string::npos );
    const std::string pro = ai_emotion_format_prompt_section( sec_st, op, pers, 5, true );
    CHECK( pro.find( "按此刻情绪回应" ) != std::string::npos );
    CHECK( pro.find_first_of( "0123456789#" ) == std::string::npos );

    // 5) 事件摘要：summary 不含时刻前缀、包含 reason；原生 delta 附情绪词；UTF-8 截断不切半字
    auto ev_j = judge( ai_emotion_mood::angry, ai_emotion_mood_tier::strong,
                       ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none,
                       ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::up_clear );
    ev_j.reason = "无视警告继续越界";
    ai_emotion_state ev_st;
    const auto ev_res = ai_emotion_apply_judge( ev_st, op, pers, ev_j, 125, 1, 10, 1.0 );
    CHECK( ev_st.recent_events.size() == 1 );
    const auto &ev = ev_st.recent_events.back();
    CHECK_FALSE( ev.header.empty() );
    CHECK( ev.summary.find( ev.header ) == std::string::npos );
    CHECK( ev.summary.find( "无视警告继续越界" ) != std::string::npos );
    CHECK( ev.summary.find( "情绪" ) != std::string::npos );
    // 防误导摘要：不得再按累积槽余数拼「愤怒在积攒/愤怒有所平息/关系受了些影响」
    CHECK( ev.summary.find( "愤怒在积攒" ) == std::string::npos );
    CHECK( ev.summary.find( "愤怒有所平息" ) == std::string::npos );
    CHECK( ev.summary.find( "关系受了些影响" ) == std::string::npos );
    CHECK( ev.summary.find( "怒意" ) == std::string::npos );
    CHECK( ev.summary.find( "戒备" ) == std::string::npos );
    CHECK( ev_res.event_line == ev.header + " " + ev.summary );
    CHECK( ai_utf8_char_count( ev.summary ) <= 60 );
}

TEST_CASE( "ai_emotion_review_fix_anger_cap_daily_unlock_and_apology_cool", "[ai_emotion]" )
{
    npc_personality calm_pers; // aggression = 0 -> eff_hostile = 20, safe_cap = 17
    npc_opinion op;
    const auto annoy_up = judge( ai_emotion_mood::annoyed, ai_emotion_mood_tier::slight,
                                 ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none,
                                 ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::up_slight );

    // 1) anger=12 超过旧软夹 10 仍正常入槽，日常未解锁在安全帽 17 截停且绝不翻脸
    npc_opinion mid_angry;
    mid_angry.anger = 12;
    ai_emotion_state soak;
    soak.anger_acc = 180.0; // 保证首轮即出整数 step
    const auto soak_res = ai_emotion_apply_judge( soak, mid_angry, calm_pers, annoy_up, 10, 1, 10, 1.0 );
    CHECK( soak_res.delta.anger > 0 );
    CHECK_FALSE( soak_res.should_make_angry );
    CHECK( mid_angry.anger + soak_res.delta.anger <= 17 );

    // 逐步推到安全帽 17 后，未解锁的正增量被截停回补
    int cur_a = mid_angry.anger + soak_res.delta.anger;
    for( int t = 11; t <= 30; ++t ) {
        ai_emotion_state s2 = soak;
        s2.anger_acc = 200.0;
        s2.offense_streak = 0;
        const auto rr = ai_emotion_apply_judge( s2, mid_angry, calm_pers, annoy_up, t, 1, 10, 1.0 );
        CHECK_FALSE( rr.should_make_angry );
        if( cur_a < 17 ) {
            cur_a += rr.delta.anger;
        } else {
            CHECK( rr.delta.anger == 0 );
            CHECK( rr.hit_safe_cap );
        }
        mid_angry.anger = cur_a;
    }
    CHECK( cur_a == 17 );

    // streak_before>=2 解锁后从 cur_anger=19 再冒犯一轮跨过 flip_line=17（safe_cap）触发翻脸
    ai_emotion_state unlock_st;
    unlock_st.mood = ai_emotion_mood::annoyed; // 避免跨小时 calm_period 扣 anger_acc
    unlock_st.offense_streak = 3;
    unlock_st.anger_acc = 150.0;
    unlock_st.last_offense_turn = 40; // 锚点贴近 now_turn，避免跨小时连击自然回落掉下 3
    unlock_st.last_decay_turn = 40;
    unlock_st.mood_turn = 40;
    npc_opinion op19;
    op19.anger = 19;
    const auto unlock_res = ai_emotion_apply_judge( unlock_st, op19, calm_pers, annoy_up, 40, 1, 10, 1.0 );
    CHECK( unlock_res.hostile_lvl == 20 );
    CHECK( unlock_res.delta.anger == 1 );
    CHECK( unlock_res.should_make_angry );
    CHECK( op19.anger + unlock_res.delta.anger >= unlock_res.hostile_lvl );

    // 2) 当日 daily_delta_anger=3 且 streak_before>=2 解锁时仍可产出正 delta 并翻脸；非解锁被日限拦截
    ai_emotion_state used_day;
    used_day.daily_window_day = 1;
    used_day.daily_delta_anger = 3;
    used_day.mood = ai_emotion_mood::annoyed;
    used_day.offense_streak = 3;
    used_day.anger_acc = 150.0;
    used_day.last_offense_turn = 41;
    used_day.last_decay_turn = 41;
    used_day.mood_turn = 41;
    const auto used_res = ai_emotion_apply_judge( used_day, op19, calm_pers, annoy_up, 41, 1, 10, 1.0 );
    CHECK( used_res.delta.anger == 1 );
    CHECK( used_res.should_make_angry );
    CHECK( used_day.daily_delta_anger == 3 ); // 记录仍夹在 [-2,3]

    ai_emotion_state used_day_locked = used_day;
    used_day_locked.offense_streak = 0;
    used_day_locked.anger_acc = 150.0;
    const auto locked_res = ai_emotion_apply_judge( used_day_locked, op19, calm_pers, annoy_up, 42, 1, 10, 1.0 );
    CHECK( locked_res.delta.anger == 0 );
    CHECK_FALSE( locked_res.should_make_angry );

    // 3) 真诚道歉纯降温：angry/50 遇 apology + angry/strong + anger up_slight 仍降温不反升
    ai_emotion_state a50;
    a50.mood = ai_emotion_mood::angry;
    a50.mood_intensity = 50;
    a50.mood_reason = "被越界触碰";
    a50.mood_turn = 10;
    a50.last_decay_turn = 10;
    auto ap_hot = judge( ai_emotion_mood::angry, ai_emotion_mood_tier::strong );
    ap_hot.sincere_apology = true;
    ap_hot.anger_tier = ai_emotion_opinion_tier::up_slight;
    ai_emotion_apply_judge( a50, op, calm_pers, ap_hot, 11, 1, 10, 1.0 );
    CHECK( a50.mood == ai_emotion_mood::annoyed ); // 50 - 35 = 15 < 25 降级 annoyed
    CHECK( a50.mood_intensity == 15 );
    CHECK( a50.mood_reason == "被越界触碰" );

    // angry/85 连续三次真诚道歉：85 -> 50(angry) -> 15(annoyed) -> calm/0 清 reason
    ai_emotion_state chain;
    chain.mood = ai_emotion_mood::angry;
    chain.mood_intensity = 85;
    chain.mood_reason = "严重冒犯";
    chain.mood_turn = 10;
    chain.last_decay_turn = 10;
    auto ap_plain = judge( ai_emotion_mood::calm, ai_emotion_mood_tier::none );
    ap_plain.sincere_apology = true;
    ai_emotion_apply_judge( chain, op, calm_pers, ap_plain, 11, 1, 10, 1.0 );
    CHECK( chain.mood == ai_emotion_mood::angry );
    CHECK( chain.mood_intensity == 50 );
    ai_emotion_apply_judge( chain, op, calm_pers, ap_plain, 12, 1, 10, 1.0 );
    CHECK( chain.mood == ai_emotion_mood::annoyed );
    CHECK( chain.mood_intensity == 15 );
    ai_emotion_apply_judge( chain, op, calm_pers, ap_plain, 13, 1, 10, 1.0 );
    CHECK( chain.mood == ai_emotion_mood::calm );
    CHECK( chain.mood_intensity == 0 );
    CHECK( chain.mood_reason.empty() );

    // 道歉 + anger down_clear 额外多降 15（85 - 35 - 15 = 35，仍保留 angry）
    ai_emotion_state down_c;
    down_c.mood = ai_emotion_mood::angry;
    down_c.mood_intensity = 85;
    down_c.mood_turn = 10;
    down_c.last_decay_turn = 10;
    auto ap_dc = ap_plain;
    ap_dc.anger_tier = ai_emotion_opinion_tier::down_clear;
    ai_emotion_apply_judge( down_c, op, calm_pers, ap_dc, 11, 1, 10, 1.0 );
    CHECK( down_c.mood == ai_emotion_mood::angry );
    CHECK( down_c.mood_intensity == 35 );
}

TEST_CASE( "ai_emotion_gender_neutral_prompt_and_judge_identity_rules", "[ai_emotion]" )
{
    // 1) 裁判 system：人设/同行两条判定说明存在、无人称代词「她」、无阿拉伯数字
    std::string sys, user;
    ai_emotion_build_judge_prompts( "测试NPC", "- 当前对玩家的关系档位：友好\n", "玩家的话", "NPC的回复",
                                    {}, sys, user );
    CHECK( sys.find( "结合人设与身份判断分寸" ) != std::string::npos );
    CHECK( sys.find( "结合同行关系理解玩笑与冒犯" ) != std::string::npos );
    CHECK( sys.find( "在其心中" ) != std::string::npos );
    CHECK( sys.find( "在她心中" ) == std::string::npos );
    CHECK( sys.find_first_of( "0123456789" ) == std::string::npos );
    // 原有严重冒犯定义与拒绝后越界判定保持原样
    CHECK( sys.find( "若上一轮 NPC 已明确拒绝或警告、本轮玩家仍继续同类行为，应判 severe_offense=true 且 anger_tier 给 up_clear" ) != std::string::npos );

    // 2) 注入段忍耐状态去第三人称：极限档与次档文案
    npc_opinion op;
    npc_personality pers;
    pers.aggression = 10;
    ai_emotion_state limit;
    limit.mood = ai_emotion_mood::annoyed;
    limit.mood_intensity = 40;
    limit.mood_reason = "被反复冒犯";
    limit.offense_streak = 3;
    limit.last_eval_turn = 5;
    const std::string sec_limit = ai_emotion_format_prompt_section( limit, op, pers, 5, false );
    CHECK( sec_limit.find( "- 忍耐状态：已接近忍耐极限\n" ) != std::string::npos );
    CHECK( sec_limit.find( "她" ) == std::string::npos );
    CHECK( sec_limit.find( "演绎要求：" ) != std::string::npos );
    CHECK( sec_limit.find( "表现方式贴合你自己的性格与说话习惯" ) != std::string::npos );
    CHECK( sec_limit.find_first_of( "0123456789" ) == std::string::npos );

    ai_emotion_state mild = limit;
    mild.offense_streak = 1;
    const std::string sec_mild = ai_emotion_format_prompt_section( mild, op, pers, 5, false );
    CHECK( sec_mild.find( "- 忍耐状态：你的耐心已不如从前\n" ) != std::string::npos );
    CHECK( sec_mild.find( "她" ) == std::string::npos );
    const std::string pro_mild = ai_emotion_format_prompt_section( mild, op, pers, 5, true );
    CHECK( pro_mild.find( "；你的耐心已不如从前，按此刻情绪回应" ) != std::string::npos );
    CHECK( pro_mild.find( "她" ) == std::string::npos );
    CHECK( pro_mild.find_first_of( "0123456789#" ) == std::string::npos );

    // 3) 性别字段默认值
    ai_emotion_poll_notice notice;
    CHECK_FALSE( notice.npc_is_male );
    ai_emotion_job job;
    CHECK_FALSE( job.npc_is_male );
}

TEST_CASE( "ai_emotion_personality_qualitative_and_judge_personality_rule", "[ai_emotion]" )
{
    // 四维性格定性串：复用 npc_state_to_string 同一词表，clamp 到 -10~10，不含阿拉伯数字
    npc_personality p;
    p.aggression = -5;
    p.bravery = 6;
    p.collector = 0;
    p.altruism = 4;
    const std::string q = ai_npc_personality_qualitative( p );
    CHECK( q == "攻击性：逆来顺受、勇敢：悍不畏死、收集癖：平常、利他：乐于助人" );
    CHECK( q.find_first_of( "0123456789" ) == std::string::npos );

    // 越界值 clamp 到标称范围（防模组把性格值顶到 127）
    npc_personality over;
    over.aggression = 127;
    over.bravery = -128;
    over.collector = 9;
    over.altruism = -9;
    const std::string q_over = ai_npc_personality_qualitative( over );
    CHECK( q_over.find( "攻击性：好斗" ) != std::string::npos );
    CHECK( q_over.find( "勇敢：胆怯" ) != std::string::npos );
    CHECK( q_over.find( "收集癖：极度囤积" ) != std::string::npos );
    CHECK( q_over.find( "利他：极度自私" ) != std::string::npos );
    CHECK( q_over.find_first_of( "0123456789" ) == std::string::npos );

    // 维度下标与 npc_state_to_string 同源：0/1/2/3 顺序一致，越界下标落到利他
    CHECK( std::string( ai_personality_word( 0, 5 ) ) == "好斗" );
    CHECK( std::string( ai_personality_word( 1, -5 ) ) == "胆怯" );
    CHECK( std::string( ai_personality_word( 2, 3 ) ) == "爱囤物" );
    CHECK( std::string( ai_personality_word( 3, 3 ) ) == "乐于助人" );
    CHECK( std::string( ai_personality_word( 99, 0 ) ) == "平常" );

    // 裁判 system 含天生性格判定说明且仍无阿拉伯数字
    std::string sys, user;
    ai_emotion_build_judge_prompts( "测试NPC", "- 当前对玩家的关系档位：友好\n", "玩家的话", "NPC的回复",
                                    {}, sys, user );
    CHECK( sys.find( "结合天生性格理解反应强度" ) != std::string::npos );
    CHECK( sys.find( "不放宽明确拒绝后仍越界的严重冒犯判定" ) != std::string::npos );
    CHECK( sys.find( "不逆来顺受" ) == std::string::npos );
    CHECK( sys.find_first_of( "0123456789" ) == std::string::npos );
}

TEST_CASE( "ai_polish_basic_prompt_and_paren_label_extraction", "[ai_emotion]" )
{
    // 1) 括号档位词提取：中文全角括号优先，英文半角括号兼容，无括号返回空串
    CHECK( ai_extract_paren_label( "信任：3（较信任）；" ) == "较信任" );
    CHECK( ai_extract_paren_label( "Trust: -3 (Untrusting);\n" ) == "Untrusting" );
    CHECK( ai_extract_paren_label( "没有括号的一行" ) == "" );
    CHECK( ai_extract_paren_label( "愤怒：0（模棱两可）。" ) == "模棱两可" );
    // 只有左括号没有右括号时不误取
    CHECK( ai_extract_paren_label( "信任：3（半截" ) == "" );
    CHECK( ai_extract_paren_label( "Trust: -3 (半截" ) == "" );

    // 2) 润色模板为用户定稿文案：新标题、新性格项、四维标题，旧措辞不残留
    CHECK( basic_prompt.find( "# 你的任务" ) != std::string::npos );
    CHECK( basic_prompt.find( "# 润色的分寸" ) != std::string::npos );
    CHECK( basic_prompt.find( "## npc对玩家的态度（四维关系倾向，数值越高该项越强）" ) != std::string::npos );
    CHECK( basic_prompt.find( "- 利他：%s" ) != std::string::npos );
    CHECK( basic_prompt.find( "- 攻击性：%s" ) != std::string::npos );
    CHECK( basic_prompt.find( "良心" ) == std::string::npos );
    CHECK( basic_prompt.find( "侵略性" ) == std::string::npos );
    CHECK( basic_prompt.find( "# 你是谁" ) == std::string::npos );
    // 除 13 个 %s 外不能有未转义的 %（fill_prompt 按位置填参，个数或顺序错会直接崩）
    std::size_t placeholders = 0;
    for( std::size_t pos = basic_prompt.find( "%s" ); pos != std::string::npos;
         pos = basic_prompt.find( "%s", pos + 2 ) ) {
        placeholders++;
    }
    CHECK( placeholders == 13 );
    CHECK( basic_prompt.find( '%' ) == basic_prompt.find( "%s" ) );
    for( std::size_t pos = basic_prompt.find( '%' ); pos != std::string::npos;
         pos = basic_prompt.find( '%', pos + 1 ) ) {
        CHECK( basic_prompt.compare( pos, 2, "%s" ) == 0 );
    }

    // 3) 旧存档兼容：空串 / 新版 basic_prompt / 旧版 basic_prompt（打开过编辑提示词但没改字）
    //    都算默认润色模板；玩家改过一个字的模板不算默认，不能误判成自定义人设
    CHECK( ai_is_default_polish_template( "" ) );
    CHECK( ai_is_default_polish_template( basic_prompt ) );
    const std::string legacy_probe =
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
    "- 是否有可见的敌人：%s";
    CHECK( legacy_probe != basic_prompt );
    CHECK( ai_is_default_polish_template( legacy_probe ) );
    // 只差一个字（玩家在旧模板上微调过）必须判为自定义，不能吞掉
    std::string legacy_edited = legacy_probe;
    const std::size_t edit_pos = legacy_edited.find( "良心" );
    REQUIRE( edit_pos != std::string::npos );
    legacy_edited.replace( edit_pos, std::string( "良心" ).size(), "良心X" );
    CHECK_FALSE( ai_is_default_polish_template( legacy_edited ) );
    // 新版模板加一个换行 / 只保留片段也不算默认
    CHECK_FALSE( ai_is_default_polish_template( basic_prompt + "\n" ) );
    CHECK_FALSE( ai_is_default_polish_template( "你是一个只会润色文本的AI" ) );
    CHECK_FALSE( ai_is_default_polish_template( "自定义人设文本" ) );

    // 4) 组合口径：ai_npc_has_custom_persona 把空串/新旧默认模板都当「无自定义人设」
    npc probe = make_test_npc( "模板探针", 901 );
    probe.ai.ai_free_chat_prompt.clear();
    probe.ai.ai_prompt.clear();
    CHECK_FALSE( ai_npc_has_custom_persona( probe ) );
    probe.ai.ai_prompt = basic_prompt;
    CHECK_FALSE( ai_npc_has_custom_persona( probe ) );
    probe.ai.ai_prompt = legacy_probe;
    CHECK_FALSE( ai_npc_has_custom_persona( probe ) );
    probe.ai.ai_prompt = legacy_edited;
    CHECK( ai_npc_has_custom_persona( probe ) );
    probe.ai.ai_prompt.clear();
    probe.ai.ai_free_chat_prompt = "自定义人设文本";
    CHECK( ai_npc_has_custom_persona( probe ) );
}

TEST_CASE( "ai_emotion_accumulator_multistep_and_single_refund", "[ai_emotion]" )
{
    npc_personality pers; // 性格全 0：trust_mult / anger_mult = 1.0
    npc_opinion op;

    // 1) 向零取整：-63.5 出 0 步且余 -63.5（绝不符号反转成正数），-110 出 -1 步余 -10，+300 出 +3 步余 0
    ai_emotion_state st;
    st.trust_acc = -63.5;
    ai_emotion_apply_judge( st, op, pers, judge( ai_emotion_mood::calm, ai_emotion_mood_tier::none ),
                            10, 1, 10, 1.0 );
    CHECK( st.trust_acc == Approx( -63.5 ) );
    st.trust_acc = -110.0;
    const auto r_minus = ai_emotion_apply_judge(
        st, op, pers, judge( ai_emotion_mood::calm, ai_emotion_mood_tier::none ), 11, 1, 10, 1.0 );
    CHECK( r_minus.delta.trust == -1 );
    CHECK( st.trust_acc == Approx( -10.0 ) );
    st.trust_acc = 300.0;
    const auto r_plus = ai_emotion_apply_judge(
        st, op, pers, judge( ai_emotion_mood::calm, ai_emotion_mood_tier::none ), 12, 1, 10, 1.0 );
    CHECK( r_plus.delta.trust == 1 ); // 非走心 trust_tier=none 单轮正向上限 +1
    CHECK( st.trust_acc == Approx( 200.0 ) ); // 被裁的 2 步共 200 只回补一次

    // 2) 日上限裁剪后只回补一次：已用 +2 时再出 +1 步被夹 0，差额 100 回到槽里
    ai_emotion_state full;
    full.daily_window_day = 1;
    full.daily_delta_trust = 2;
    full.trust_acc = 120.0;
    auto care = judge( ai_emotion_mood::warm, ai_emotion_mood_tier::slight,
                       ai_emotion_opinion_tier::up_clear );
    care.sincere_care = true; // 单轮上限 +2，raw 50 -> 120+50=170 出 +1 步
    const auto rf = ai_emotion_apply_judge( full, op, pers, care, 20, 1, 10, 1.0 );
    CHECK( rf.delta.trust == 0 );
    CHECK( full.daily_delta_trust == 2 );
    CHECK( full.trust_acc == Approx( 170.0 ) ); // 170-100+100
}

TEST_CASE( "ai_emotion_tiered_turn_delta_and_positive_daily_cap", "[ai_emotion]" )
{
    npc_personality pers;
    npc_opinion op;

    // 1) 普通 up_slight 单轮 +1；sincere_care + up_clear 单轮 +2，但当日正向 +2 封顶
    ai_emotion_state light;
    light.trust_acc = 95.0;
    const auto rl = ai_emotion_apply_judge(
        light, op, pers, judge( ai_emotion_mood::happy, ai_emotion_mood_tier::slight,
                                ai_emotion_opinion_tier::up_slight ), 10, 1, 10, 1.0 );
    CHECK( rl.delta.trust == 1 ); // 轻夸奖 35% 权重 25*0.35=8.75，95+8.75 出 +1 步
    CHECK( light.daily_delta_trust == 1 );

    ai_emotion_state care_st;
    care_st.trust_acc = 150.0;
    care_st.value_acc = 150.0;
    auto care = judge( ai_emotion_mood::warm, ai_emotion_mood_tier::strong,
                       ai_emotion_opinion_tier::up_clear, ai_emotion_opinion_tier::up_clear );
    care.sincere_care = true;
    const auto rc1 = ai_emotion_apply_judge( care_st, op, pers, care, 10, 1, 10, 1.0 );
    CHECK( rc1.delta.trust == 2 );
    CHECK( rc1.delta.value == 2 );
    CHECK( care_st.daily_delta_trust == 2 );
    CHECK( care_st.daily_delta_value == 2 );
    // 当日已 +2：再走心 up_clear 被正日窗口夹 0，裁掉的步回补槽
    care_st.trust_acc = 150.0;
    care_st.value_acc = 150.0;
    const auto rc2 = ai_emotion_apply_judge( care_st, op, pers, care, 11, 1, 10, 1.0 );
    CHECK( rc2.delta.trust == 0 );
    CHECK( rc2.delta.value == 0 );
    CHECK( care_st.daily_delta_trust == 2 );
    CHECK( care_st.trust_acc == Approx( 200.0 ) );
    CHECK( care_st.value_acc == Approx( 200.0 ) );

    // 2) down_clear 单轮 -2
    ai_emotion_state down;
    down.trust_acc = -150.0;
    const auto rd = ai_emotion_apply_judge(
        down, op, pers, judge( ai_emotion_mood::sad, ai_emotion_mood_tier::medium,
                               ai_emotion_opinion_tier::down_clear ), 10, 1, 10, 1.0 );
    CHECK( rd.delta.trust == -2 );
    CHECK( down.daily_delta_trust == -2 );

    // 3) severe 单轮 trust=-3 / value=-3，不受事先攒下的正余量抵消
    ai_emotion_state sev_st;
    sev_st.trust_acc = 250.0;
    sev_st.value_acc = 250.0;
    auto sev = judge( ai_emotion_mood::angry, ai_emotion_mood_tier::strong,
                      ai_emotion_opinion_tier::down_clear, ai_emotion_opinion_tier::down_clear,
                      ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::up_clear );
    sev.severe_offense = true;
    const auto rs = ai_emotion_apply_judge( sev_st, op, pers, sev, 10, 1, 10, 1.0 );
    CHECK( rs.delta.trust == -3 );
    CHECK( rs.delta.value == -3 );
    CHECK( rs.delta.anger == 2 ); // 未解锁（streak_before=0）：+3 步被单轮上限 +2 裁掉 1 步
    CHECK( sev_st.trust_acc == Approx( -50.0 ) ); // 正余量先清零，raw -350 出 -3 步余 -50
    CHECK( sev_st.value_acc == Approx( -50.0 ) );
    CHECK( sev_st.anger_acc == Approx( 100.0 ) ); // 300-200=100，裁掉 1 步回补
    CHECK( sev_st.daily_delta_trust == -3 );
    CHECK( sev_st.daily_delta_value == -3 );
    CHECK( sev_st.daily_delta_anger == 2 );
}

TEST_CASE( "ai_emotion_hostile_turn_takes_2_to_3_severe_offenses", "[ai_emotion]" )
{
    npc_personality pers;
    pers.aggression = 10; // fear=0 -> eff_hostile=10, eff_safe_cap=7, flip_line=7
    npc_opinion op;
    ai_emotion_state st;
    int turn = 100;

    auto warm = judge( ai_emotion_mood::warm, ai_emotion_mood_tier::medium,
                       ai_emotion_opinion_tier::up_slight, ai_emotion_opinion_tier::up_slight );
    warm.sincere_care = true;
    for( int i = 0; i < 3; ++i ) {
        const auto rw = ai_emotion_apply_judge( st, op, pers, warm, ++turn, 1, 10, 1.0 );
        CHECK_FALSE( rw.should_make_angry );
    }
    auto sev = judge( ai_emotion_mood::angry, ai_emotion_mood_tier::strong,
                      ai_emotion_opinion_tier::down_clear, ai_emotion_opinion_tier::down_clear,
                      ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::up_clear );
    sev.severe_offense = true;
    npc_opinion cur = op;
    const auto s1 = ai_emotion_apply_judge( st, cur, pers, sev, ++turn, 1, 10, 1.0 );
    CHECK_FALSE( s1.should_make_angry );
    CHECK( s1.delta.anger >= 2 );
    CHECK( st.offense_streak == 2 );
    cur.anger += s1.delta.anger;
    bool saw_warning = s1.warning_level >= 1;
    int offenses = 1;
    bool flipped = false;
    for( int i = 0; i < 2 && !flipped; ++i ) {
        const auto s = ai_emotion_apply_judge( st, cur, pers, sev, ++turn, 1, 10, 1.0 );
        offenses++;
        cur.anger += s.delta.anger;
        saw_warning = saw_warning || s.warning_level >= 1;
        flipped = s.should_make_angry;
    }
    CHECK( offenses >= 2 );
    CHECK( offenses <= 3 );
    CHECK( flipped );
    CHECK( saw_warning );

    // 更暴躁者（cap=2，如 aggression 顶格且低 fear 情形）第 2 次 severe 即翻脸
    npc_personality hot;
    hot.aggression = 10;
    npc_opinion op_low;
    op_low.fear = -5; // eff_hostile = 20-5-10 = 5, eff_safe_cap = 2, flip_line = 2
    ai_emotion_state st_hot;
    auto sev_none_anger = sev;
    sev_none_anger.anger_tier = ai_emotion_opinion_tier::none;
    const auto h1 = ai_emotion_apply_judge( st_hot, op_low, hot, sev_none_anger, 10, 1, 10, 1.0 );
    CHECK_FALSE( h1.should_make_angry );
    CHECK( h1.warning_level >= 1 );
    CHECK( h1.delta.anger == 2 ); // 未解锁 severe 单轮上限 +2，安全帽 room = 2 不额外裁
    op_low.anger = 2;
    const auto h2 = ai_emotion_apply_judge( st_hot, op_low, hot, sev_none_anger, 11, 1, 10, 1.0 );
    CHECK( h2.should_make_angry );

    // 真诚道歉在 streak_before>=2 时也绝不解锁
    ai_emotion_state ap_st;
    ap_st.offense_streak = 2;
    npc_opinion op7;
    op7.anger = 5;
    auto ap = judge( ai_emotion_mood::sad, ai_emotion_mood_tier::medium,
                     ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none,
                     ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::up_slight );
    ap.sincere_apology = true;
    const auto ra = ai_emotion_apply_judge( ap_st, op7, pers, ap, 20, 1, 10, 1.0 );
    CHECK_FALSE( ra.should_make_angry );
    CHECK( ra.delta.anger <= 0 );
}

TEST_CASE( "ai_emotion_anchor_time_and_legacy_dirty_header_fix", "[ai_emotion]" )
{
    // anchor_time 在匿名 namespace 内：通过解析清洗与 event_line 间接验证
    const time_point tp = calendar::turn_zero + 2 * 1_days + 18_hours + 24_minutes;
    const int turn = to_turn<int>( tp );
    ai_emotion_state st;
    npc_personality pers;
    npc_opinion op;
    const auto r = ai_emotion_apply_judge(
        st, op, pers, judge( ai_emotion_mood::happy, ai_emotion_mood_tier::slight,
                             ai_emotion_opinion_tier::up_slight ), turn, 1, 10, 1.0 );
    CHECK_FALSE( r.event_line.empty() );
    CHECK( r.event_line.find( "18:24" ) != std::string::npos );
    CHECK( r.event_line.find( "8778" ) == std::string::npos );

    // 旧脏 header 清洗：回合号正确但时刻写成「8778时25分」，解析后自动重算
    const std::string dirty =
        "情绪: happy\n==== 事件\n回合: " + std::to_string( turn ) +
        "\n时刻: 8778时25分\n摘要: 信任上升\n";
    const ai_emotion_state parsed = ai_emotion_parse_text( dirty );
    REQUIRE( parsed.recent_events.size() == 1 );
    CHECK( parsed.recent_events[0].header.find( "18:24" ) != std::string::npos );
    CHECK( parsed.recent_events[0].header.find( "8778" ) == std::string::npos );
    CHECK( parsed.recent_events[0].summary == "信任上升" );
    // 无回合号的事件保留原 header（turn<=0 视为未知时刻）
    const ai_emotion_state keep = ai_emotion_parse_text(
        "情绪: happy\n==== 事件\n时刻: 旧时刻\n摘要: 旧事件\n" );
    REQUIRE( keep.recent_events.size() == 1 );
    CHECK( keep.recent_events[0].header == "旧时刻" );
}

TEST_CASE( "ai_emotion_terminology_emotion_vs_mood", "[ai_emotion]" )
{
    npc_opinion op;
    npc_personality pers;
    ai_emotion_state st;
    st.mood = ai_emotion_mood::annoyed;
    st.mood_intensity = 70;
    st.mood_reason = "被反复打断";
    st.offense_streak = 3;
    st.last_eval_turn = 5;
    const std::string sec = ai_emotion_format_prompt_section( st, op, pers, 5, false );
    CHECK( sec.find( "# 此刻情绪与关系状态" ) != std::string::npos );
    CHECK( sec.find( "此刻即时情绪：" ) != std::string::npos );
    CHECK( sec.find( "此刻心情" ) == std::string::npos );
    CHECK( sec.find( "此刻即时心情" ) == std::string::npos );
    // 第 1 层情绪已投影进原版 morale：提示词改为正向说明「心情」数值与即时情绪相互印证
    CHECK( sec.find( "上方身体状态中的「心情」数值正反映了你此刻的整体心情好坏" ) != std::string::npos );
    CHECK( sec.find( "按上方身体「心情」档位词" ) == std::string::npos );
    const std::string pro = ai_emotion_format_prompt_section( st, op, pers, 5, true );
    CHECK( pro.find( "你此刻情绪" ) != std::string::npos );
    CHECK( pro.find( "按此刻情绪回应" ) != std::string::npos );
    CHECK( pro.find( "此刻心情" ) == std::string::npos );
}

TEST_CASE( "ai_emotion_morale_projection_mapping", "[ai_emotion]" )
{
    // 情绪 -> 士气目标偏移插值表：calm 或 intensity<=0 恒 0
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::calm, 80 ) == Approx( 0.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::happy, 0 ) == Approx( 0.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::happy, -5 ) == Approx( 0.0 ) );
    // 锚点：35 / 55 / 75 / 100
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::happy, 35 ) == Approx( 12.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::happy, 55 ) == Approx( 20.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::happy, 75 ) == Approx( 28.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::happy, 100 ) == Approx( 34.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::warm, 35 ) == Approx( 10.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::warm, 55 ) == Approx( 17.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::warm, 75 ) == Approx( 24.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::warm, 100 ) == Approx( 30.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::grateful, 35 ) == Approx( 13.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::grateful, 55 ) == Approx( 22.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::grateful, 75 ) == Approx( 30.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::grateful, 100 ) == Approx( 36.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::shy, 35 ) == Approx( 6.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::shy, 55 ) == Approx( 12.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::shy, 75 ) == Approx( 18.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::shy, 100 ) == Approx( 22.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::annoyed, 35 ) == Approx( -10.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::annoyed, 55 ) == Approx( -16.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::annoyed, 75 ) == Approx( -22.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::annoyed, 100 ) == Approx( -28.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::sad, 35 ) == Approx( -12.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::sad, 55 ) == Approx( -20.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::sad, 75 ) == Approx( -28.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::sad, 100 ) == Approx( -35.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::angry, 35 ) == Approx( -15.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::angry, 55 ) == Approx( -25.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::angry, 75 ) == Approx( -35.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::angry, 100 ) == Approx( -44.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::afraid, 35 ) == Approx( -12.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::afraid, 55 ) == Approx( -21.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::afraid, 75 ) == Approx( -30.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::afraid, 100 ) == Approx( -36.0 ) );
    // 中点插值：angry 45 -> -20；happy 45 -> 16
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::angry, 45 ) == Approx( -20.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::happy, 45 ) == Approx( 16.0 ) );
    // 越界 clamp
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::happy, 200 ) == Approx( 34.0 ) );
    CHECK( ai_emotion_target_morale_offset( ai_emotion_mood::angry, 0 ) == Approx( 0.0 ) );

    // morale_offset 序列化往返与旧文本缺省
    ai_emotion_state st;
    st.mood = ai_emotion_mood::angry;
    st.mood_intensity = 55;
    st.morale_offset = -25;
    const std::string txt = ai_emotion_serialize_text( st, "测试", 1 );
    CHECK( txt.find( "士气偏移: -25" ) != std::string::npos );
    const ai_emotion_state rt = ai_emotion_parse_text( txt );
    CHECK( rt.morale_offset == -25 );
    const ai_emotion_state legacy = ai_emotion_parse_text( "情绪: happy\n情绪强度: 40\n" );
    CHECK( legacy.morale_offset == 0 );
}

TEST_CASE( "ai_emotion_morale_sidebar_display_rule", "[ai_emotion]" )
{
    // 开关关闭：回落原版 morale 档位词与档位色
    const ai_emotion_sidebar_mood off = ai_emotion_sidebar_mood_display(
            false, true, false, ai_emotion_mood::angry, 85, 0, 0, 45 );
    CHECK( off.word == "非常开心" );
    CHECK( off.color == morale_word_color( 45 ) );
    // 加载不到（missing）/ 未来记录：同样回落 morale 档位词
    const ai_emotion_sidebar_mood missing = ai_emotion_sidebar_mood_display(
            true, false, false, ai_emotion_mood::angry, 85, 0, 0, -25 );
    CHECK( missing.word == "感到不快" );
    CHECK( missing.color == morale_word_color( -25 ) );
    const ai_emotion_sidebar_mood future = ai_emotion_sidebar_mood_display(
            true, true, true, ai_emotion_mood::angry, 85, 0, 0, 12 );
    CHECK( future.word == "感觉不错" );
    CHECK( future.color == morale_word_color( 12 ) );

    // 开关开且读到非未来记录：显示第 1 层具体情绪词与情绪色
    const ai_emotion_sidebar_mood on = ai_emotion_sidebar_mood_display(
            true, true, false, ai_emotion_mood::angry, 85, 0, 0, -5 );
    CHECK( on.word == "很生气" );
    CHECK( on.color == ai_emotion_color_for( ai_emotion_mood::angry ) );
    // 绝不出现旧前缀「士气:」或旧标签「情绪:」
    CHECK( on.word.find( "士气:" ) == std::string::npos );
    CHECK( on.word.find( "情绪:" ) == std::string::npos );

    // 后台评估中（active 或 queued）词尾追加「…」且不改色
    const ai_emotion_sidebar_mood active = ai_emotion_sidebar_mood_display(
            true, true, false, ai_emotion_mood::angry, 85, 1, 0, -5 );
    CHECK( active.word == "很生气…" );
    CHECK( active.color == ai_emotion_color_for( ai_emotion_mood::angry ) );
    const ai_emotion_sidebar_mood queued = ai_emotion_sidebar_mood_display(
            true, true, false, ai_emotion_mood::happy, 45, 0, 2, 0 );
    CHECK( queued.word == "挺开心…" );
    // 兜底 morale 档位词时同样可带省略号
    const ai_emotion_sidebar_mood off_pending = ai_emotion_sidebar_mood_display(
            false, false, false, ai_emotion_mood::calm, 0, 0, 1, 0 );
    CHECK( off_pending.word == "感到平静…" );
    CHECK( off_pending.color == morale_word_color( 0 ) );

    // 运行时版本：who == nullptr 时清空词
    std::string word = "残留";
    nc_color col = c_red;
    ai_emotion_dialogue_mood_display( nullptr, word, col );
    CHECK( word.empty() );
    CHECK( col == c_light_gray );
}

TEST_CASE( "ai_emotion_morale_offset_stepping_and_cold_shoulder", "[ai_emotion]" )
{
    npc_opinion op;
    npc_personality pers;
    // 限步：cur=0, want=-35 -> 首轮 -15，次轮 -30，第三轮 -35
    ai_emotion_state st;
    ai_emotion_judge_result j = judge( ai_emotion_mood::angry, ai_emotion_mood_tier::strong );
    ai_emotion_apply_judge( st, op, pers, j, 10, 1, 10, 1.0 );
    CHECK( st.mood == ai_emotion_mood::angry );
    CHECK( st.morale_offset == -15 );
    ai_emotion_apply_judge( st, op, pers, j, 11, 1, 10, 1.0 );
    CHECK( st.morale_offset == -30 );
    ai_emotion_apply_judge( st, op, pers, j, 12, 1, 10, 1.0 );
    CHECK( st.morale_offset == -44 );
    // cur=-15, want=-25 时落 -25
    ai_emotion_state st2;
    st2.mood = ai_emotion_mood::angry;
    st2.mood_intensity = 55;
    st2.morale_offset = -15;
    st2.mood_turn = 10;
    st2.last_decay_turn = 10;
    st2.last_eval_turn = 10;
    ai_emotion_apply_judge( st2, op, pers, j, 11, 1, 10, 1.0 );
    CHECK( st2.morale_offset == -30 );
    // severe 豁免限步
    ai_emotion_state st3;
    ai_emotion_judge_result sev = judge( ai_emotion_mood::angry, ai_emotion_mood_tier::strong );
    sev.severe_offense = true;
    ai_emotion_apply_judge( st3, op, pers, sev, 10, 1, 10, 1.0 );
    CHECK( st3.morale_offset == -35 );

    // 低好感冷处理：综合分 -37 -> 反感
    npc_opinion bad;
    bad.trust = -2;
    bad.value = -8;
    bad.anger = 5;
    ai_emotion_judge_result sweet = judge( ai_emotion_mood::shy, ai_emotion_mood_tier::medium,
                                           ai_emotion_opinion_tier::up_slight,
                                           ai_emotion_opinion_tier::up_clear );
    ai_emotion_state cs;
    const ai_emotion_apply_result r = ai_emotion_apply_judge( cs, bad, pers, sweet, 10, 1, 10, 1.0 );
    CHECK( cs.mood == ai_emotion_mood::annoyed );
    CHECK( cs.mood_intensity >= 25 );
    CHECK( cs.mood_intensity <= 35 );
    CHECK( r.delta.trust == 0 );
    CHECK( r.delta.value == 0 );
    CHECK( cs.trust_acc == Approx( 0.0 ) );
    // sincere_care 豁免
    ai_emotion_judge_result care = sweet;
    care.sincere_care = true;
    ai_emotion_state cs2;
    ai_emotion_apply_judge( cs2, bad, pers, care, 10, 1, 10, 1.0 );
    CHECK( cs2.mood == ai_emotion_mood::shy );
    // 关系友好时不拦截
    npc_opinion good;
    good.trust = 10;
    good.value = 10;
    ai_emotion_state cs3;
    ai_emotion_apply_judge( cs3, good, pers, sweet, 10, 1, 10, 1.0 );
    CHECK( cs3.mood == ai_emotion_mood::shy );
    CHECK( cs3.mood_intensity == 55 );

    // 心境底色调制：ext_morale=32 时 annoyed medium 基准 55*0.85
    ai_emotion_judge_result ann = judge( ai_emotion_mood::annoyed, ai_emotion_mood_tier::medium );
    ai_emotion_state es;
    ai_emotion_apply_judge( es, op, pers, ann, 10, 1, 10, 1.0, 32 );
    CHECK( es.mood_intensity == static_cast<int>( std::lround( 55.0 * 0.85 ) ) );
    // severe 不受 0.85 调制（基准 75）
    ai_emotion_judge_result ann_sev = judge( ai_emotion_mood::annoyed, ai_emotion_mood_tier::strong );
    ann_sev.severe_offense = true;
    ai_emotion_state es2;
    ai_emotion_apply_judge( es2, op, pers, ann_sev, 10, 1, 10, 1.0, 32 );
    CHECK( es2.mood_intensity == 75 );
    // ext_morale=-25 时非 care happy slight 基准 35*0.8
    ai_emotion_judge_result hap = judge( ai_emotion_mood::happy, ai_emotion_mood_tier::slight );
    ai_emotion_state es3;
    ai_emotion_apply_judge( es3, op, pers, hap, 10, 1, 10, 1.0, -25 );
    CHECK( es3.mood_intensity == static_cast<int>( std::lround( 35.0 * 0.8 ) ) );
    // sincere_care 时 35*1.1 不被 0.8 折减
    ai_emotion_judge_result hap_care = hap;
    hap_care.sincere_care = true;
    ai_emotion_state es4;
    ai_emotion_apply_judge( es4, op, pers, hap_care, 10, 1, 10, 1.0, -25 );
    CHECK( es4.mood_intensity == static_cast<int>( std::lround( 35.0 * 1.1 ) ) );
    // 残余强度不被乘：angry 40 同 mood mild + ext 32
    ai_emotion_state es5;
    es5.mood = ai_emotion_mood::angry;
    es5.mood_intensity = 40;
    es5.mood_turn = 10;
    es5.last_decay_turn = 10;
    es5.last_eval_turn = 10;
    ai_emotion_judge_result mild = judge( ai_emotion_mood::angry, ai_emotion_mood_tier::slight );
    ai_emotion_apply_judge( es5, op, pers, mild, 11, 1, 10, 1.0, 32 );
    CHECK( es5.mood_intensity >= 40 );
    CHECK( es5.mood_intensity == 50 );
}

TEST_CASE( "ai_emotion_stale_ledger_and_reply_seq", "[ai_emotion]" )
{
    npc_opinion op;
    npc_personality pers;
    ai_emotion_state st;
    st.mood = ai_emotion_mood::warm;
    st.mood_intensity = 50;
    st.morale_offset = 12;
    st.trust_acc = 95.0;
    st.offense_streak = 3;
    st.last_decay_turn = 100;
    st.last_eval_turn = 100;
    st.mood_turn = 100;
    const int now_turn = 100 + 3 * 3600;
    ai_emotion_judge_result j = judge( ai_emotion_mood::happy, ai_emotion_mood_tier::medium,
                                       ai_emotion_opinion_tier::up_clear,
                                       ai_emotion_opinion_tier::up_clear );
    const npc_opinion delta = ai_emotion_apply_stale_ledger(
                                  st, op, pers, j, now_turn, 1, 3600, 1.0 );
    CHECK( ( delta.trust != 0 || delta.value != 0 ) );
    CHECK( st.mood == ai_emotion_mood::warm );
    CHECK( st.mood_intensity == 50 );
    CHECK( st.morale_offset == 12 );
    CHECK( st.trust_acc == Approx( 95.0 ) );
    CHECK( st.offense_streak == 3 );
    CHECK( st.last_decay_turn == 100 );
    CHECK( st.last_eval_turn == 100 );
    CHECK( st.daily_delta_trust == delta.trust );
    // scale=0 返回全 0 且 state 不变
    ai_emotion_state stz = st;
    const npc_opinion z = ai_emotion_apply_stale_ledger( stz, op, pers, j, now_turn, 1, 3600, 0.0 );
    CHECK( z.trust == 0 );
    CHECK( z.value == 0 );
    CHECK( stz.mood == ai_emotion_mood::warm );
    CHECK( stz.daily_delta_trust == st.daily_delta_trust );

    // 回复序号：严格递增与过期判断
    const character_id cid( 99001 );
    const int s1 = ai_emotion_begin_reply_turn( cid );
    const int s2 = ai_emotion_begin_reply_turn( cid );
    CHECK( s1 < s2 );
    CHECK( ai_emotion_has_newer_reply_turn( cid, s1 ) );
    CHECK_FALSE( ai_emotion_has_newer_reply_turn( cid, s2 ) );
    ai_emotion_reset_status_for_tests();
}

TEST_CASE( "ai_emotion_morale_sync_integration", "[ai_emotion]" )
{
    override_option opt_em( ai_cfg::OPT_EMOTION_ENABLED, "true" );
    static const morale_type morale_food_good( "morale_food_good" );
    static const morale_type morale_ai_emotion( "morale_ai_emotion" );
    npc dummy;
    dummy.name = "测试员";
    dummy.setID( character_id( 99002 ), true );
    dummy.clear_morale();
    dummy.add_morale( morale_food_good, 30, 30, 2_hours, 1_hours );
    const int now_turn = to_turn<int>( calendar::turn );
    const int ext_before = dummy.get_morale_level_excluding( morale_ai_emotion );
    ai_emotion_state st;
    st.mood = ai_emotion_mood::angry;
    st.mood_intensity = 55;
    st.morale_offset = -25;
    st.last_decay_turn = now_turn;
    st.mood_turn = now_turn;
    st.last_eval_turn = now_turn;
    st.last_offense_turn = now_turn;
    ai_emotion_sync_npc_morale( dummy, st, now_turn );
    // 外部食物点原封不动
    CHECK( dummy.has_morale( morale_food_good ) == 30 );
    CHECK( dummy.get_morale_level() >= ext_before - 25 - 1 );
    CHECK( dummy.get_morale_level() <= ext_before - 25 + 1 );
    CHECK( dummy.has_morale( morale_ai_emotion ) != 0 );
    // calm 归 0：清掉投影点并回到外部 E
    st.mood = ai_emotion_mood::calm;
    st.mood_intensity = 0;
    st.morale_offset = 0;
    ai_emotion_sync_npc_morale( dummy, st, now_turn );
    CHECK( dummy.has_morale( morale_ai_emotion ) == 0 );
    CHECK( dummy.get_morale_level() == ext_before );
    CHECK( dummy.has_morale( morale_food_good ) == 30 );
    dummy.clear_morale();
}

TEST_CASE( "ai_portrait_mood_slot_selection", "[ai_emotion]" )
{
    // 模拟射命丸·文 15 标签内置包（槽号 1~15）
    std::vector<expression_slot_info> slots;
    struct row { int slot; const char *label; const char *tail; };
    static const row rows[] = {
        { 1, "半睁眼轻笑", "感觉不错" }, { 2, "惊恐含泪", "感到不快" },
        { 3, "爽朗大笑", "感觉不错" }, { 4, "娇羞微笑", "非常开心与极度愉悦" },
        { 5, "温和微笑", "感到平静" }, { 6, "甜蜜开心", "非常开心与感觉很棒" },
        { 7, "惊羞含泪", "非常开心" }, { 8, "惊讶", "待定" },
        { 9, "惊讶脸红", "感觉不错与感觉很棒" }, { 10, "慌张冒汗", "感到不快与感到不悦" },
        { 11, "冷笑", "感到痛苦与极度痛苦" }, { 12, "面无表情", "感到平静" },
        { 13, "羞怯脸红", "感觉不错" }, { 14, "不悦", "感到不悦" }, { 15, "尴尬无奈", "感觉不错" }
    };
    for( const row &r : rows ) {
        expression_slot_info info;
        info.slot = r.slot;
        info.label = r.label;
        info.tail = r.tail;
        slots.push_back( info );
    }
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::happy, 20, 0, 0, 5 ) == 3 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::happy, 40, 0, 0, 5 ) == 6 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::happy, 70, 0, 0, 5 ) == 6 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::warm, 20, 0, 0, 5 ) == 5 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::warm, 40, 0, 0, 5 ) == 5 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::warm, 70, 0, 0, 5 ) == 1 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::shy, 20, 0, 0, 5 ) == 13 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::shy, 40, 0, 0, 5 ) == 4 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::shy, 70, 0, 0, 5 ) == 7 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::sad, 20, 0, 0, 5 ) == 15 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::sad, 40, 0, 0, 5 ) == 15 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::sad, 70, 0, 0, 5 ) == 12 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::annoyed, 20, 0, 0, 5 ) == 14 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::annoyed, 40, 0, 0, 5 ) == 14 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::annoyed, 70, 0, 0, 5 ) == 11 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::angry, 20, 0, 0, 5 ) == 14 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::angry, 40, 0, 0, 5 ) == 14 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::angry, 70, 0, 0, 5 ) == 14 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::afraid, 20, 0, 0, 5 ) == 10 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::afraid, 40, 0, 0, 5 ) == 10 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::afraid, 70, 0, 0, 5 ) == 2 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::grateful, 20, 0, 0, 5 ) == 5 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::grateful, 40, 0, 0, 5 ) == 5 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::grateful, 70, 0, 0, 5 ) == 6 );
    // calm 士气档
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::calm, 0, 0, -5, 5 ) == 5 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::calm, 0, 0, 15, 5 ) == 5 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::calm, 0, 0, 28, 5 ) == 1 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::calm, 0, 0, 50, 5 ) == 6 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::calm, 0, 0, 65, 5 ) == 6 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::calm, 0, 0, -15, 5 ) == 14 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::calm, 0, 0, -25, 5 ) == 15 );
    CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::calm, 0, 0, -35, 5 ) == 12 );
    // auto:false 槽不参与
    std::vector<expression_slot_info> no6 = slots;
    for( expression_slot_info &s : no6 ) {
        if( s.slot == 6 ) {
            s.auto_flag = false;
        }
    }
    CHECK( ai_pick_mood_portrait_slot( no6, ai_emotion_mood::happy, 40, 0, 0, 5 ) == 3 );

    // 关键词归类优先级
    CHECK( ai_classify_label_mood( "惊羞含泪" ) == "shy" );
    CHECK( ai_classify_label_mood( "半睁眼轻笑" ) == "warm" );
    CHECK( ai_classify_label_mood( "尴尬无奈" ) == "sad" );
    CHECK( ai_classify_label_mood( "惊讶" ) == "neutral" );
    CHECK( ai_classify_label_mood( "冷笑" ) == "angry" );
    CHECK( ai_classify_label_mood( "不悦" ) == "angry" );

    // 文件名解析
    CHECK( parse_expression_label_from_filename( "1_射命丸·文_微笑_感到平静.png", "射命丸·文" ) == "微笑" );
    CHECK( parse_expression_label_from_filename( "射命丸·文_微笑_5.png", "射命丸·文" ) == "微笑" );
    CHECK( parse_expression_label_from_filename( "微笑.png", "射命丸·文" ) == "微笑" );
    CHECK( parse_expression_label_from_filename( "1_角色_冷笑_感到痛苦与极度痛苦.png", "角色" ) == "冷笑" );

    // 强爆发冲突判定
    CHECK_FALSE( ai_portrait_should_take_over( true, 1, 11, "冷笑", {}, ai_emotion_mood::angry, 80, false, false ) );
    CHECK_FALSE( ai_portrait_should_take_over( true, 1, 14, "不悦", {}, ai_emotion_mood::angry, 80, false, false ) );
    CHECK_FALSE( ai_portrait_should_take_over( true, 1, 8, "惊讶", {}, ai_emotion_mood::angry, 80, false, false ) );
    CHECK( ai_portrait_should_take_over( true, 1, 6, "甜蜜开心", {}, ai_emotion_mood::angry, 80, false, false ) );
    CHECK( ai_portrait_should_take_over( true, 1, -1, "", {}, ai_emotion_mood::angry, 80, false, false ) );
    CHECK_FALSE( ai_portrait_should_take_over( true, 1, 15, "尴尬无奈", {}, ai_emotion_mood::sad, 70, false, false ) );
    CHECK_FALSE( ai_portrait_should_take_over( true, 1, 12, "面无表情", {}, ai_emotion_mood::sad, 70, false, false ) );
    CHECK( ai_portrait_should_take_over( true, 1, 5, "温和微笑", {}, ai_emotion_mood::sad, 70, false, false ) );
    CHECK_FALSE( ai_portrait_should_take_over( true, 1, 5, "温和微笑", {}, ai_emotion_mood::angry, 40, false, false ) );
    CHECK_FALSE( ai_portrait_should_take_over( false, 1, -1, "", {}, ai_emotion_mood::angry, 80, true, true ) );
    // severe 但心情惯性仍是正向：同组标签不接管（保住模型演出的甜蜜/亲近），异组标签才接管
    CHECK_FALSE( ai_portrait_should_take_over( true, 1, 6, "甜蜜开心", {}, ai_emotion_mood::happy, 50, true, false ) );
    CHECK_FALSE( ai_portrait_should_take_over( true, 1, 6, "甜蜜开心", {}, ai_emotion_mood::warm, 50, true, false ) );
    CHECK( ai_portrait_should_take_over( true, 1, 11, "冷笑", {}, ai_emotion_mood::happy, 50, true, false ) );
    CHECK_FALSE( ai_portrait_should_take_over( true, 1, 5, "温和微笑", {}, ai_emotion_mood::happy, 50, false, true ) );
    // calm 选图只依赖 morale_level：任意 ext_morale 下结果一致（新 NPC 无情绪文件时与侧栏 morale_word 一致）
    for( int ext = -60; ext <= 60; ext += 20 ) {
        CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::calm, 0, ext, 50, 5 ) == 6 );
        CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::calm, 0, ext, -25, 5 ) == 15 );
        CHECK( ai_pick_mood_portrait_slot( slots, ai_emotion_mood::calm, 0, ext, 0, 5 ) == 5 );
    }
}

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

#include "ai_emotion.h"
#include "ai_internal.h"
#include "calendar.h"
#include "npc.h"
#include "npc_opinion.h"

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
    CHECK( ai_emotion_mood_from_string( "戒备恐惧" ) == ai_emotion_mood::afraid );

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

    // 信任 up_slight=25，连续 4 轮：25/50/75/100 -> 第 4 轮结算 +1 且余 0
    for( int i = 1; i <= 3; ++i ) {
        const auto r = ai_emotion_apply_judge( st, op, pers,
                                               judge( ai_emotion_mood::warm, ai_emotion_mood_tier::slight,
                                                      ai_emotion_opinion_tier::up_slight ),
                                               i * 10, 1, 10, 1.0 );
        CHECK( r.delta.trust == 0 );
        CHECK( st.trust_acc == Approx( 25.0 * i ) );
    }
    const auto r4 = ai_emotion_apply_judge( st, op, pers,
                                            judge( ai_emotion_mood::warm, ai_emotion_mood_tier::slight,
                                                   ai_emotion_opinion_tier::up_slight ),
                                            40, 1, 10, 1.0 );
    CHECK( r4.delta.trust == 1 );
    CHECK( st.trust_acc == Approx( 0.0 ) );
    CHECK( st.daily_delta_trust == 1 );

    // 正负抵消：up_clear 50 -> down_clear -50
    ai_emotion_state st2;
    ai_emotion_apply_judge( st2, op, pers,
                            judge( ai_emotion_mood::calm, ai_emotion_mood_tier::none,
                                   ai_emotion_opinion_tier::up_clear ), 10, 1, 10, 1.0 );
    CHECK( st2.trust_acc == Approx( 50.0 ) );
    ai_emotion_apply_judge( st2, op, pers,
                            judge( ai_emotion_mood::calm, ai_emotion_mood_tier::none,
                                   ai_emotion_opinion_tier::down_clear ), 20, 1, 10, 1.0 );
    CHECK( st2.trust_acc == Approx( 0.0 ) );

    // 性格倍率：高利他正向信任更快；高勇敢正向恐惧更慢；高攻击性正向怒意更快
    npc_personality high_alt;
    high_alt.altruism = 10;
    ai_emotion_state st_alt;
    ai_emotion_apply_judge( st_alt, op, high_alt,
                            judge( ai_emotion_mood::warm, ai_emotion_mood_tier::slight,
                                   ai_emotion_opinion_tier::up_slight ), 10, 1, 10, 1.0 );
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
    const auto j = judge( ai_emotion_mood::warm, ai_emotion_mood_tier::strong,
                          ai_emotion_opinion_tier::up_clear, ai_emotion_opinion_tier::up_clear,
                          ai_emotion_opinion_tier::up_clear, ai_emotion_opinion_tier::up_clear );
    for( int i = 0; i < 12; ++i ) {
        const auto r = ai_emotion_apply_judge( st, op, pers, j, ( i + 1 ) * 10, 1, 10, 2.0 );
        CHECK( r.delta.trust >= -1 );
        CHECK( r.delta.trust <= 1 );
        CHECK( r.delta.value >= -1 );
        CHECK( r.delta.value <= 1 );
        CHECK( r.delta.fear >= -1 );
        CHECK( r.delta.fear <= 1 );
        CHECK( r.delta.anger >= -1 );
        CHECK( r.delta.anger <= 1 );
    }
    CHECK( st.daily_delta_trust == 4 );
    CHECK( st.daily_delta_value == 4 );
    CHECK( st.daily_delta_fear == 3 );
    CHECK( st.daily_delta_anger <= 3 );
    CHECK( st.daily_delta_anger >= -2 );

    // 跨天清零；累积槽余数可大于 99 保留，不在结算外强行截断到 99
    const auto next = ai_emotion_apply_judge( st, op, pers, j, 200, 2, 10, 2.0 );
    CHECK( st.daily_window_day == 2 );
    CHECK( next.delta.trust == 1 );
    CHECK( st.daily_delta_trust == 1 );
    CHECK( st.trust_acc <= 300.0 );
    CHECK( st.value_acc <= 300.0 );
    CHECK( st.fear_acc <= 300.0 );
    CHECK( st.anger_acc <= 300.0 );

    // 软夹：原生已在正向极端时停止继续累积
    npc_opinion soft;
    soft.trust = 20;
    soft.value = 20;
    soft.fear = 15;
    ai_emotion_state st_soft;
    const auto rs = ai_emotion_apply_judge( st_soft, soft, pers, j, 10, 1, 10, 1.0 );
    CHECK( rs.delta.trust == 0 );
    CHECK( rs.delta.value == 0 );
    CHECK( rs.delta.fear == 0 );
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
    CHECK( st.offense_streak == 1 );
    CHECK( op.anger + r1.delta.anger <= 7 );

    // 循环直至 offense_streak >= 3，此时原本会被 safe_cap 卡住
    ai_emotion_state capped;
    capped.offense_streak = 2;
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

    // offense_streak >= 3 且 severe_offense 时逐轮消耗最后 3 点缓冲（累积槽满 100 才出整数 step）
    ai_emotion_state breach;
    breach.offense_streak = 3;
    breach.mood_turn = 20;
    breach.last_decay_turn = 20;
    npc_opinion cur = op7;
    ai_emotion_apply_result last;
    bool saw_unlock_step = false;
    for( int i = 1; i <= 8 && !last.should_make_angry; ++i ) {
        last = ai_emotion_apply_judge( breach, cur, pers, offense, 20 + i, 1, 10, 1.0 );
        CHECK( last.delta.anger >= -1 );
        CHECK( last.delta.anger <= 1 );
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
    CHECK( sec.find( "此刻情绪与关系倾向" ) != std::string::npos );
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
    CHECK( decayed_sec.find( "当前情绪：平静" ) != std::string::npos );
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
        "severe_offense", "sincere_apology", "reason"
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
    CHECK( sys.find( "怒意上升" ) != std::string::npos );
    CHECK( sys.find( "怒意消减" ) != std::string::npos );
    CHECK( sys.find( "戒备升高" ) != std::string::npos );
    CHECK( sys.find( "放松安心" ) != std::string::npos );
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
    // 200+ 组网格穷举：四维单轮恒在 [-1,1]、daily_delta 与实际 delta 累加恒一致；
    // fear 下降/安慰绝不允许因阈值下降而触发 should_make_angry。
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
                    CHECK( r.delta.trust >= -1 );
                    CHECK( r.delta.trust <= 1 );
                    CHECK( r.delta.value >= -1 );
                    CHECK( r.delta.value <= 1 );
                    CHECK( r.delta.fear >= -1 );
                    CHECK( r.delta.fear <= 1 );
                    CHECK( r.delta.anger >= -1 );
                    CHECK( r.delta.anger <= 1 );
                    CHECK( st.daily_delta_trust == r.delta.trust );
                    CHECK( st.daily_delta_value == r.delta.value );
                    CHECK( st.daily_delta_fear == r.delta.fear );
                    CHECK( st.daily_delta_anger == before_daily_a + r.delta.anger );
                    if( st.offense_streak < 3 || j.anger_tier == ai_emotion_opinion_tier::down_slight ||
                        j.anger_tier == ai_emotion_opinion_tier::down_clear ) {
                        // 非本轮解锁条件时恒不翻脸（注意 streak_before 在 apply 内读取）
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

    // 大额 raw 余数吸收与逐轮释放：severe 直加 45*scale 不被吞；被日上限拦截时回补 acc
    {
        pers.aggression = 0;
        ai_emotion_state st;
        st.anger_acc = 0.0;
        st.offense_streak = 3; // 解锁路径
        auto j = judge( ai_emotion_mood::angry, ai_emotion_mood_tier::none,
                        ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none,
                        ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none );
        j.severe_offense = true;
        // 第 1 轮：raw = 0 + 45 = 45，acc=45，delta=0
        const auto r1 = ai_emotion_apply_judge( st, npc_opinion{}, pers, j, 10, 1, 10, 1.0 );
        CHECK( r1.delta.anger == 0 );
        CHECK( st.anger_acc == Approx( 45.0 ) );
        // scale=2 时 raw = 45*2 = 90，累加 45 -> 135 出一个 step，余 35 保留（旧实现会被压成 99 或吞掉）
        const auto r2 = ai_emotion_apply_judge( st, npc_opinion{}, pers, j, 20, 1, 10, 2.0 );
        CHECK( r2.delta.anger == 1 );
        CHECK( st.anger_acc == Approx( 35.0 ) );

        // 日上限满 3 后，继续满槽被拦截的 step 必须回补到 anger_acc，不白废
        ai_emotion_state full_day;
        full_day.daily_window_day = 1;
        full_day.daily_delta_anger = 3;
        full_day.offense_streak = 3;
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

        // severe 与 apology 同 true：按 severe 处理，apology 的 -35 不叠加
        ai_emotion_state both;
        both.last_offense_turn = 10;
        auto j_both = judge( ai_emotion_mood::angry, ai_emotion_mood_tier::none,
                             ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none,
                             ai_emotion_opinion_tier::none, ai_emotion_opinion_tier::none );
        j_both.severe_offense = true;
        j_both.sincere_apology = true;
        ai_emotion_apply_judge( both, npc_opinion{}, pers, j_both, 20, 1, 10, 1.0 );
        CHECK( both.anger_acc == Approx( 45.0 ) );
        CHECK( both.offense_streak == 1 );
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
        // calm 即使带 slight tier 也强制强度 0 且清 reason
        auto j_cal = judge( ai_emotion_mood::calm, ai_emotion_mood_tier::slight );
        ai_emotion_apply_judge( st, op, pers, j_cal, mt + 1, 1, 10, 1.0 );
        CHECK( st.mood == ai_emotion_mood::calm );
        CHECK( st.mood_intensity == 0 );
        CHECK( st.mood_reason.empty() );
        // 切到 sad（medium）无 reason -> 强度 50、reason 空
        ai_emotion_apply_judge( st, op, pers,
            judge( ai_emotion_mood::sad, ai_emotion_mood_tier::medium ), mt + 2, 1, 10, 1.0 );
        CHECK( st.mood == ai_emotion_mood::sad );
        CHECK( st.mood_intensity == 50 );
        // 同 mood 空 reason 保留旧 reason 需要先有 reason：给 reason 后同 mood 无 reason 保留
        auto j_sad_r = judge( ai_emotion_mood::sad, ai_emotion_mood_tier::none );
        j_sad_r.reason = "还在难过";
        ai_emotion_apply_judge( st, op, pers, j_sad_r, mt + 3, 1, 10, 1.0 );
        CHECK( st.mood_intensity == 50 ); // 同 mood 且 tier none：保持原强度
        ai_emotion_apply_judge( st, op, pers, j_sad_r, mt + 4, 1, 10, 1.0 );
        CHECK( st.mood_intensity == 50 );
        CHECK( st.mood_reason == "还在难过" );
        // 切到新 mood 且 tier none 给基础强度 25
        ai_emotion_apply_judge( st, op, pers,
            judge( ai_emotion_mood::happy, ai_emotion_mood_tier::none ), mt + 5, 1, 10, 1.0 );
        CHECK( st.mood == ai_emotion_mood::happy );
        CHECK( st.mood_intensity == 25 );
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

        ai_emotion_state st;
        st.mood = ai_emotion_mood::annoyed;
        st.mood_intensity = 40;
        st.anger_acc = 60.0;
        CHECK( ai_emotion_format_mood_prefix( st ) == "心情:烦躁(40) [怒意积压]" );
        // 与 sidebar_text 对同一衰减态的前缀完全一致
        CHECK( ai_emotion_sidebar_text( st, 0, 10 ) == ai_emotion_format_mood_prefix( st ) );

        // offense_streak >= 2 也归入 [怒意积压]（三处共用同一判断）
        st.anger_acc = 0.0;
        st.offense_streak = 2;
        CHECK( ai_emotion_format_mood_prefix( st ).find( "[怒意积压]" ) != std::string::npos );
        st.offense_streak = 0;
        st.trust_acc = 50.0;
        CHECK( ai_emotion_format_mood_prefix( st ).find( "[亲近积累]" ) != std::string::npos );

        // calm 强度恒不显示，怒意积压优先于亲近积累
        st.mood = ai_emotion_mood::calm;
        st.mood_intensity = 50;
        st.anger_acc = 80.0;
        CHECK( ai_emotion_format_mood_prefix( st ) == "心情:平静 [怒意积压]" );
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

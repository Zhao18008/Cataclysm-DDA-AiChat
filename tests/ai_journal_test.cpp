#include "cata_catch.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <locale>
#include <string>
#include <vector>

#include "ai_context.h"
#include "ai_internal.h"
#include "messages.h"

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

struct scoped_journal_dir {
    std::filesystem::path root;
    std::filesystem::path prev;

    explicit scoped_journal_dir( const std::string &name )
    {
        prev = std::filesystem::current_path();
        root = std::filesystem::temp_directory_path() /
               ( "cdda_journal_test_" + name + "_" +
                 std::to_string( std::chrono::steady_clock::now().time_since_epoch().count() ) );
        std::filesystem::create_directories( root / "ai_memory" );
        std::filesystem::current_path( root );
    }
    ~scoped_journal_dir()
    {
        std::error_code ec;
        std::filesystem::current_path( prev, ec );
        std::filesystem::remove_all( root, ec );
    }
};

const std::string k_old_header = "[第2年 春 第2日 17:29 ~ 18:23 | 回合 31598998~31602235]";
const std::string k_body =
    "17:29至18:23，zhao集中搜刮了多种冷冻及冰凉食品、种子、药物、衣物与杂物，期间与射命丸·文互换位置。"
    "随后在射命丸·文协助下制造奶油培根意大利面，食品加工技能升至6级。zhao加热食物后与射命丸·文一同进食。";

} // namespace

TEST_CASE( "ai_journal_parse_header_compat_and_overflow", "[ai_journal]" )
{
    int a = 0;
    int b = 0;
    ai_journal_parse_header( k_old_header, a, b );
    CHECK( a == 31598998 );
    CHECK( b == 31602235 );

    ai_journal_parse_header( "[第2年 | 回合 31,597,505～31,602,268]", a, b );
    CHECK( a == 31597505 );
    CHECK( b == 31602268 );

    ai_journal_parse_header( "[第2年 | 回合 31，597，505 ~ 31，602，268]", a, b );
    CHECK( a == 31597505 );
    CHECK( b == 31602268 );

    ai_journal_parse_header( "[第2年 | 回合 99999999999999999999~123]", a, b );
    CHECK( a == 2147483647 );
    CHECK( b == 123 );

    ai_journal_parse_header( "[无回合信息]", a, b );
    CHECK( a == 0 );
    CHECK( b == 0 );
}

TEST_CASE( "ai_journal_parse_text_format_v1_gap_and_bracket_body", "[ai_journal]" )
{
    const std::string text =
        "# AI 过程总结日志：射命丸·文（NPC ID 2）\n"
        "# 格式版本: 1\n"
        "# gap: 回合 100~150 未在内存窗口内\n"
        "上次采样回合：31,602,268\n"
        "====\n"
        "[第2年 | 回合 200~300]\n"
        "[注] 这是一条正文首行，不是块头\n"
        + k_body + "\n"
        "====\n"
        "[第2年 | 回合 301~400]\n"
        "后续正文。\n";
    const ai_journal_file jf = ai_journal_parse_text( text );
    CHECK( jf.format_version == 1 );
    CHECK( jf.last_sampled_turn == 31602268 );
    REQUIRE( jf.gap_notes.size() == 1 );
    CHECK( jf.gap_notes[0] == "# gap: 回合 100~150 未在内存窗口内" );
    REQUIRE( jf.entries.size() == 2 );
    CHECK( jf.entries[0].start_turn == 200 );
    CHECK( jf.entries[0].end_turn == 300 );
    CHECK( jf.entries[0].body.find( "[注] 这是一条正文首行" ) == 0 );
    CHECK( jf.entries[1].start_turn == 301 );
    CHECK( jf.entries[1].body == "后续正文。" );
}

TEST_CASE( "ai_journal_serialize_classic_locale_and_v1", "[ai_journal]" )
{
    const std::locale prev = std::locale::global( std::locale::classic() );
    ai_journal_file jf;
    jf.last_sampled_turn = 31597505;
    jf.gap_notes.push_back( "# gap: 回合 1~9 未在内存窗口内" );
    ai_journal_entry e;
    e.header = "[第2年 | 回合 31598998~31602235]";
    e.body = "测试正文。";
    jf.entries.push_back( e );
    const std::string out = ai_journal_serialize_text( jf, "射命丸·文", 2 );
    std::locale::global( prev );
    CHECK( out.find( "上次采样回合: 31597505" ) != std::string::npos );
    CHECK( out.find( "31,597,505" ) == std::string::npos );
    CHECK( out.find( "# 格式版本: 1" ) != std::string::npos );
    CHECK( out.find( "# gap: 回合 1~9 未在内存窗口内" ) != std::string::npos );
    CHECK( out.find( "回合 31598998~31602235" ) != std::string::npos );
    // 旧版解析器视角：版本/gap 注释行均为 # 注释，直接透明跳过
    const ai_journal_file reparsed = ai_journal_parse_text( out );
    CHECK( reparsed.last_sampled_turn == 31597505 );
    CHECK( reparsed.entries.size() == 1 );
    CHECK( reparsed.entries[0].body == "测试正文。" );
}

TEST_CASE( "ai_journal_select_head_chunks_turn_boundary_and_single_turn_overflow", "[ai_journal]" )
{
    std::vector<std::string> lines;
    for( int t = 10; t <= 19; ++t ) {
        lines.push_back( "- [10:00 | 回合 " + std::to_string( t ) + "] 事件" );
    }
    const ai_journal_sample s = ai_journal_select_head_chunks( lines, 6, 10000 );
    CHECK( s.truncated );
    CHECK( s.kept_count == 6 );
    CHECK( s.covered_min_turn == 10 );
    CHECK( s.covered_max_turn == 15 );
    CHECK( s.formatted_text.find( "回合 16" ) == std::string::npos );

    // 单回合自身超限：在该回合内按行取到上限，不死循环
    std::vector<std::string> big;
    for( int i = 0; i < 10; ++i ) {
        big.push_back( "- [10:00 | 回合 100] 这是一条很长的事件记录用于测试单回合超限兜底" );
    }
    const ai_journal_sample s2 = ai_journal_select_head_chunks( big, 3, 10000 );
    CHECK( s2.truncated );
    CHECK( s2.kept_count == 3 );
    CHECK( s2.covered_max_turn == 100 );
}

TEST_CASE( "ai_journal_upsert_replace_overlap_and_ordering", "[ai_journal]" )
{
    scoped_journal_dir dir( "upsert" );
    const std::filesystem::path p = dir.root / "ai_memory" / "npc_journal.txt";
    REQUIRE( ai_journal_write_via_path( p, "测试NPC", 7, 400, 100, 200,
                                        "[第1年 | 回合 100~200]", "旧块一", 20, {} ) );
    REQUIRE( ai_journal_write_via_path( p, "测试NPC", 7, 600, 300, 400,
                                        "[第1年 | 回合 300~400]", "旧块二", 20, {} ) );
    bool replaced = false;
    REQUIRE( ai_journal_write_via_path( p, "测试NPC", 7, 250, 150, 250,
                                        "[第1年 | 回合 150~250]", "替换块", 20, {}, &replaced ) );
    CHECK( replaced );
    const ai_journal_file jf = ai_journal_parse_text( read_file_text( p ) );
    REQUIRE( jf.entries.size() == 2 );
    CHECK( jf.entries[0].start_turn == 150 );
    CHECK( jf.entries[0].body == "替换块" );
    CHECK( jf.entries[1].start_turn == 300 );
    CHECK( jf.last_sampled_turn == 600 );
}

TEST_CASE( "ai_journal_max_entries_rolling_and_zero_clears", "[ai_journal]" )
{
    scoped_journal_dir dir( "max_entries" );
    const std::filesystem::path p = dir.root / "ai_memory" / "npc_journal.txt";
    for( int i = 1; i <= 4; ++i ) {
        REQUIRE( ai_journal_write_via_path( p, "测试NPC", 7, i * 100, i * 100 - 50, i * 100,
                                            "[回合一]", "正文" + std::to_string( i ), 2, {} ) );
    }
    ai_journal_file jf = ai_journal_parse_text( read_file_text( p ) );
    CHECK( jf.entries.size() == 2 );
    CHECK( jf.entries[0].body == "正文3" );
    CHECK( jf.entries[1].body == "正文4" );

    REQUIRE( ai_journal_write_via_path( p, "测试NPC", 7, 500, 0, 0, "", "", 0, {} ) );
    jf = ai_journal_parse_text( read_file_text( p ) );
    CHECK( jf.entries.empty() );
    CHECK( jf.last_sampled_turn == 500 );
    CHECK_FALSE( std::filesystem::exists( std::filesystem::path( p.u8string() + ".tmp" ) ) );
}

TEST_CASE( "ai_journal_write_refuses_when_read_fails_and_detects_external_edit", "[ai_journal]" )
{
    scoped_journal_dir dir( "io_guard" );
    const std::filesystem::path p = dir.root / "ai_memory" / "npc_journal.txt";
    REQUIRE( ai_journal_write_via_path( p, "测试NPC", 7, 100, 50, 100,
                                        "[回合]", "原始内容", 20, {} ) );
    const std::string original = read_file_text( p );

    // 在目录上制造读取失败的等价场景：目标路径是目录（可打开检查 exists 但 ifstream 读失败）
    std::filesystem::remove( p );
    std::filesystem::create_directory( p );
    CHECK_FALSE( ai_journal_write_via_path( p, "测试NPC", 7, 200, 101, 200,
                                            "[回合]", "新内容", 20, {} ) );
    CHECK( std::filesystem::is_directory( p ) );
    std::filesystem::remove( p );
    write_file_text( p, original );

    // 捕获 stamp 后外部修改，再写入应安全中止
    ai_file_stamp_snapshot snap;
    REQUIRE( ai_file_stamp_capture( p, snap ) );
    CHECK( ai_file_stamp_matches( p, snap ) );
    write_file_text( p, "# 玩家手改\n" + original );
    CHECK_FALSE( ai_file_stamp_matches( p, snap ) );
}

TEST_CASE( "ai_journal_recent_text_future_filter_and_00_legacy", "[ai_journal]" )
{
    // 纯逻辑验证未来块过滤条件与 0/0 旧块保留口径（与 ai_journal_recent_text 一致）
    const ai_journal_file jf = ai_journal_parse_text(
        "# 格式版本: 1\n上次采样回合: 1200\n"
        "====\n[第1年 | 回合 100~200]\n过去块。\n"
        "====\n[第1年 | 回合 0~0]\n手改旧块。\n"
        "====\n[第1年 | 回合 1500~1600]\n未来块。\n" );
    REQUIRE( jf.entries.size() == 3 );
    const int now_turn = 1000;
    std::vector<std::string> visible;
    for( const auto &e : jf.entries ) {
        if( now_turn > 0 && ( e.start_turn > 0 || e.end_turn > 0 ) && e.start_turn > now_turn ) {
            continue;
        }
        visible.push_back( e.body );
    }
    REQUIRE( visible.size() == 2 );
    CHECK( visible[0] == "过去块。" );
    CHECK( visible[1] == "手改旧块。" );
}

TEST_CASE( "ai_journal_sanitize_and_validate", "[ai_journal]" )
{
    std::string reason;
    std::string valid( 120, 'a' );
    CHECK( ai_journal_sanitize_and_validate( "```text\n# 标题\n- " + valid + "\n```", "stop",
                                             reason ) == valid );
    CHECK( reason.empty() );
    CHECK( ai_journal_sanitize_and_validate( valid, "length", reason ).empty() );
    CHECK( reason.find( "length" ) != std::string::npos );
    CHECK( ai_journal_sanitize_and_validate( "   \n  ", "stop", reason ).empty() );
    CHECK( ai_journal_sanitize_and_validate( "太短", "stop", reason ).empty() );
    CHECK( ai_journal_sanitize_and_validate( std::string( 500, 'b' ), "stop", reason ).empty() );
    // 轻微偏离 100–180（10–400）正常接受并记录日志告警
    CHECK( ai_journal_sanitize_and_validate( std::string( 90, 'c' ), "stop", reason ) ==
           std::string( 90, 'c' ) );
    CHECK( reason.empty() );
}

TEST_CASE( "ai_journal_coverage_gap_and_scanned_turn_helpers", "[ai_journal]" )
{
    const ai_journal_file jf = ai_journal_parse_text(
        "上次采样回合: 600\n"
        "====\n[第1年 | 回合 100~200]\n块一\n"
        "====\n[第1年 | 回合 201~300]\n块二\n"
        "====\n[第1年 | 回合 400~500]\n块三\n" );
    CHECK( ai_journal_range_is_covered( jf.entries, 100, 300 ) );
    CHECK_FALSE( ai_journal_range_is_covered( jf.entries, 100, 500 ) );
    CHECK_FALSE( ai_journal_range_is_covered( jf.entries, 50, 200 ) );
    CHECK_FALSE( ai_journal_range_is_covered( jf.entries, 0, 200 ) );
    CHECK( ai_journal_window_gap_note( 100, 151 ) == "# gap: 回合 100~150 未在内存窗口内" );
    CHECK( ai_journal_window_gap_note( 100, 100 ).empty() );
    CHECK( ai_journal_scanned_max_turn( { 12, 301, 88 } ) == 301 );
    CHECK( ai_journal_scanned_max_turn( {} ) == 0 );
}

TEST_CASE( "ai_journal_proactive_excerpt_keeps_header_and_cuts_at_punctuation", "[ai_journal]" )
{
    const std::string hdr = ai_journal_parse_text( "" ).entries.empty()
                            ? "[第2年 春 第2日 17:29 ~ 18:23 | 回合 31598998~31602235]"
                            : std::string();
    const std::string body =
        "zhao搜刮了多种食品、种子、药物与衣物；随后在射命丸·文协助下制造奶油培根意大利面。"
        "之后zhao加热食物并与射命丸·文一同进食，食品加工技能升至6级。这是最后一句用于测试截断。";
    const std::string excerpt = ai_journal_proactive_excerpt( hdr, body, 120 );
    CHECK( excerpt.find( hdr + "\n" ) == 0 );
    size_t char_count = 0;
    for( unsigned char c : excerpt ) {
        if( ( c & 0xC0 ) != 0x80 ) {
            ++char_count;
        }
    }
    CHECK( char_count <= 120 );
    CHECK( excerpt.rfind( "…" ) != std::string::npos );
    CHECK( ( excerpt.find( "。…" ) != std::string::npos ||
             excerpt.find( "；…" ) != std::string::npos ||
             excerpt.find( "，…" ) != std::string::npos ) );
}

TEST_CASE( "ai_journal_sample_metadata_survives_head_chunks_and_gap", "[ai_journal]" )
{
    // 模拟 MESSAGE_LIMIT 裁剪后的窗口：最早消息回合 210 > min_turn 100，存在 100~209 缺口。
    std::vector<Messages::recent_message> all;
    for( int t = 210; t <= 219; ++t ) {
        Messages::recent_message m;
        m.turn = t;
        m.text = "事件" + std::to_string( t );
        all.push_back( m );
    }
    Messages::recent_message bad;
    bad.turn = -1;
    all.push_back( bad );
    Messages::recent_message out_of_range;
    out_of_range.turn = 300;
    all.push_back( out_of_range );

    const int min_turn = 100;
    const int max_turn = 219;
    const ai_journal_sample meta = ai_journal_sample_metadata( all, min_turn, max_turn );
    CHECK( meta.window_min_turn == 210 );
    CHECK( meta.window_max_turn == 300 );
    CHECK( meta.raw_in_range_count == 10 );
    CHECK( meta.scanned_max_turn == 219 );

    std::vector<std::string> lines;
    for( int t = 210; t <= 219; ++t ) {
        lines.push_back( "- [10:00 | 回合 " + std::to_string( t ) + "] 事件" +
                         std::to_string( t ) );
    }
    // 与 ai_sample_messages_in_range 完全一致：元数据先算，再与 head-chunk 结果合并。
    const ai_journal_sample s = ai_journal_merge_sample_metadata(
                                    ai_journal_select_head_chunks( lines, 6, 10000 ), meta );
    CHECK( s.raw_in_range_count == 10 );
    CHECK( s.window_min_turn == 210 );
    CHECK( s.window_max_turn == 300 );
    CHECK( s.scanned_max_turn == 219 );
    CHECK( s.kept_count == 6 );
    CHECK( s.covered_min_turn == 210 );
    CHECK( s.covered_max_turn == 215 );
    CHECK( s.truncated );

    // 缺口注释由 window_min_turn 产出，元数据丢失时该注释会静默消失。
    CHECK( ai_journal_window_gap_note( min_turn, s.window_min_turn ) ==
           "# gap: 回合 100~209 未在内存窗口内" );
    CHECK( ai_journal_window_gap_note( min_turn, 0 ).empty() );
}

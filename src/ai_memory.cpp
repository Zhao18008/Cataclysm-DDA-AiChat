#include "ai_internal.h"

#include <algorithm>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include "platform_win.h"
#endif

#include "ai_cfg.h"
#include "ai_context.h"
#include "ai_portrait.h"
#include "ai_proactive.h"
#include "ai_util.h"
#include "avatar.h"
#include "calendar.h"
#include "character.h"
#include "dialogue.h"
#include "dialogue_win.h"
#include "game.h"
#include "npc.h"
#include "options.h"
#include "path_info.h"
#include "string_formatter.h"
#include "translations.h"
#include "ui_manager.h"

// ===== AI 记忆文件 / 摘要 / 后台自动压缩（从 npctalk.cpp 迁出）=====


// ===== AI 对话记忆文件（游戏根目录 ai_memory/，玩家可直接编辑） =====

// 记忆文件读写异常记入 AI 日志（不弹窗、不中断对话）
void ai_memory_log( const std::string &msg )
{
    std::ofstream log( ai_chat_log_path(), std::ios::app );
    if( log.is_open() ) {
        log << "[记忆] " << msg << "\n";
    }
}

// 文件自上次记录快照以来是否变化（mtime 或大小变化；新增 size 维度避免同秒同 mtime 的手改漏检）。
// key 为路径（u8string），值可为空（记录时文件不存在）。
struct ai_file_stamp_state {
    std::optional<std::filesystem::file_time_type> mtime;
    std::uintmax_t size = 0;
};

static std::map<std::string, ai_file_stamp_state> &ai_file_stamps()
{
    static std::map<std::string, ai_file_stamp_state> stamps;
    return stamps;
}

static std::optional<ai_file_stamp_state> ai_file_stamp_state_of( const std::filesystem::path &path )
{
    std::error_code ec;
    if( !std::filesystem::exists( path, ec ) ) {
        return std::nullopt;
    }
    const std::filesystem::file_time_type t = std::filesystem::last_write_time( path, ec );
    if( ec ) {
        return std::nullopt;
    }
    ai_file_stamp_state st;
    st.mtime = t;
    st.size = std::filesystem::file_size( path, ec );
    if( ec ) {
        return std::nullopt;
    }
    return st;
}

static std::optional<std::filesystem::file_time_type> ai_file_mtime(
    const std::filesystem::path &path )
{
    const auto st = ai_file_stamp_state_of( path );
    return st ? st->mtime : std::nullopt;
}

// 文件自上次记录快照以来是否变化（出现/消失/重写都会更新 mtime/size）
bool ai_file_touched( const std::filesystem::path &path )
{
    const auto &stamps = ai_file_stamps();
    const auto it = stamps.find( path.u8string() );
    if( it == stamps.end() ) {
        return false;
    }
    const auto cur = ai_file_stamp_state_of( path );
    if( cur.has_value() != it->second.mtime.has_value() ) {
        return true;
    }
    if( !cur.has_value() ) {
        return false;
    }
    return cur->mtime != it->second.mtime || cur->size != it->second.size;
}

void ai_file_stamp( const std::filesystem::path &path )
{
    ai_file_stamps()[path.u8string()] = ai_file_stamp_state_of( path ).value_or( ai_file_stamp_state() );
}

bool ai_file_stamp_capture( const std::filesystem::path &path, ai_file_stamp_snapshot &out )
{
    const auto st = ai_file_stamp_state_of( path );
    if( !st ) {
        return false;
    }
    out.mtime_valid = st->mtime.has_value();
    if( st->mtime.has_value() ) {
        out.mtime = *st->mtime;
    }
    out.size = st->size;
    return true;
}

bool ai_file_stamp_matches( const std::filesystem::path &path, const ai_file_stamp_snapshot &snap )
{
    const auto st = ai_file_stamp_state_of( path );
    if( !st || st->mtime.has_value() != snap.mtime_valid ) {
        return false;
    }
    if( snap.mtime_valid && *st->mtime != snap.mtime ) {
        return false;
    }
    return st->size == snap.size;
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
bool ai_atomic_write( const std::filesystem::path &path,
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

// 旧版 basic_prompt 原文（2026-12-27 定稿前）。必须逐字节保持原样（含行末空格与标点），
// 否则旧存档里持久化的旧模板串匹配不上，会被误判成玩家自定义人设。
static const std::string legacy_basic_prompt =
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

// 是否为默认润色模板：空串（未设置，回退 basic_prompt）、当前 basic_prompt、或旧存档里
// 持久化的旧版 basic_prompt 都算默认模板；其余（玩家自己改过的）一律算自定义。
// 用整串精确比较而不是子串/前缀匹配，避免把玩家基于模板微调过的文本误吞成默认。
bool ai_is_default_polish_template( const std::string &text )
{
    if( text.empty() ) {
        return true;
    }
    if( text == basic_prompt ) {
        return true;
    }
    return text == legacy_basic_prompt;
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

// 记忆文件头的游标结构 ai_memory_meta 定义在 ai_internal.h

// 只读解析记忆文件头的「# 压缩游标：」行
ai_memory_meta ai_memory_meta_load( npc &who )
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
    return ai_memory_save_impl( who, hist, who.ai.ai_chat_cursor );
}

// 摘要文件路径：与记忆文件同目录，文件名加 _summary 后缀，玩家可外置编辑
static std::filesystem::path ai_summary_file( npc &who )
{
    const std::filesystem::path mem = ai_memory_file( who );
    return mem.parent_path() /
           std::filesystem::u8path( mem.stem().u8string() + "_summary.txt" );
}

// 分层记忆的摘要块结构 ai_summary_block 定义在 ai_internal.h

// 去首尾空白
std::string ai_trim( const std::string &s )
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
bool ai_slots_has_content( const std::string &slots )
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
std::string ai_section( const std::string &text, const std::string &tag,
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
ai_summary_block ai_summary_block_of( const npc &who )
{
    ai_summary_block b;
    b.slots = who.ai.ai_chat_slots;
    b.has_sections = !b.slots.empty();
    return b;
}

// 读取摘要文件；不存在/打不开返回 nullopt（沿用存档摘要）。
// 只认【摘要槽位】一段，其余段（含旧【事实块】【人格回执】）整段忽略。
std::optional<ai_summary_block> ai_summary_load( npc &who )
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

bool ai_summary_save( npc &who, const ai_summary_block &blk )
{
    return ai_summary_write_path( ai_summary_file( who ), who.get_name(),
                                  who.getID().get_value(), blk );
}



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

bool ai_bg_has_task_for_npc( npc &who )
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
void ai_log_finish_reason( const std::string &tag, const std::string &finish_reason )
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
        target->ai.ai_chat_slots = new_slots;
        target->ai.ai_chat_cursor = task.end;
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


ai_bg_wait_result ai_wait_bg_task_for_npc( npc &who, dialogue_window *d_win )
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
std::string ai_compress_if_needed( npc &who, bool manual, dialogue_window *d_win )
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
        who.ai.ai_chat_history = std::move( *from_file );
    }
    std::vector<std::pair<std::string, std::string>> &hist = who.ai.ai_chat_history;
    const std::pair<std::size_t, std::size_t> win = ai_history_window();
    // 两种模式，保留量语义分开：
    //   手动（按「整理记忆」）：保留最近「手动压缩保留轮数」轮原文做衔接，其余并入摘要；
    //   自动（对话结束触发）：全压，游标直接推到历史末尾，注入端只剩摘要 + 之后的新对话。
    // 自动不再沿用注入窗口：若沿用，压完仍留 N 条原文，而注入端也取尾部 N 条，
    // 两边按同一把尺子切不同的区间，必然重叠。
    const std::size_t keep_msgs = manual
                                  ? static_cast<std::size_t>( std::max( 1, ai_cfg::get_int( ai_cfg::OPT_MANUAL_KEEP_ROUNDS ) ) ) * 2
                                  : 0;
    const std::size_t compress_threshold = win.second;
    // 每次压缩都从完整原文重建，不再维护增量游标与周期性全量重算的二级机制。

    // 自动压缩的间隔按「距上次压缩游标之后新增的条数」算，不是历史总长。
    // 原文全量保留、总长只增不减；若拿总长比阈值，一旦越过阈值就每次对话结束都压，
    // 且压完游标落末尾后重复调用仍满足条件 → 同一批连压多次。游标钳到总长内防减下溢。
    const std::size_t safe_cursor = std::min( who.ai.ai_chat_cursor, hist.size() );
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
    compress_cfg.base_url = ai_cfg::get_string( ai_cfg::OPT_COMPRESS_API_URL );
    compress_cfg.api_key = ai_cfg::get_string( ai_cfg::OPT_COMPRESS_API_KEY );
    compress_cfg.model = ai_cfg::get_string( ai_cfg::OPT_COMPRESS_MODEL );
    compress_cfg.temperature = ai_cfg::get_float( ai_cfg::OPT_COMPRESS_TEMPERATURE );
    compress_cfg.no_fallback = true;
    ai_apply_thinking_mode( compress_cfg, ai_cfg::get_int( ai_cfg::OPT_COMPRESS_THINKING ),
                            ai_cfg::get_int( ai_cfg::OPT_COMPRESS_EFFORT ) );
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
    who.ai.ai_chat_slots = new_blk.slots;
    who.ai.ai_chat_cursor = end;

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


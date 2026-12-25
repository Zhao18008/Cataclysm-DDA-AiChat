#include "ai_portrait.h"

#include <algorithm>
#include <chrono>
#include <climits>
#include <exception>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ai_cfg.h"
#include "ai_context.h"
#include "ai_proactive.h"
#include "calendar.h"
#include "cata_path.h"
#include "cata_utility.h"
#include "catacharset.h"
#include "color.h"
#include "cursesdef.h"
#include "dialogue_win.h"
#include "filesystem.h"
#include "flexbuffer_json.h"
#include "game.h"
#include "input_context.h"
#include "json.h"
#include "mod_manager.h"
#include "npc.h"
#include "options.h"
#include "output.h"
#include "path_info.h"
#include "point.h"
#include "rng.h"
#include "string_formatter.h"
#include "translations.h"
#include "ui_manager.h"
#include "worldfactory.h"

#if defined( TILES )
#include "sdl_font.h"
#include "sdl_geometry.h"
#include "sdl_wrappers.h"
#include "sdltiles.h"
#endif

// ===== NPC 立绘 / 多表情 / 主动发言提示条（从 sdltiles.cpp 迁出）=====
// 元数据接口在 TILES 与非 TILES 下都有实现（非 TILES 返回空/默认值）；
// 涉及 SDL_Texture 的接口仅在 TILES 下编译。
#if defined( TILES )

static SDL_Texture *load_character_picture( const cata_path &path )
{
    if( !file_exist( path ) ) {
        return nullptr;
    }
    const std::string image_path = path.get_unrelative_path().u8string();
    const SDL_Renderer_Ptr &renderer = get_sdl_renderer();
    SDL_Texture *texture = IMG_LoadTexture( renderer.get(), image_path.c_str() );
    if( texture != nullptr ) {
        SDL_SetTextureScaleMode( texture, SDL_ScaleModeLinear );
    }
    return texture;
}

// 多表情立绘：目录即注册表。
// 目录名 = 角色名（portrait_id 或显示名），文件名 = <任意表情词>_<编号>.png。
// 代码只认末尾 _(\d+)\.png$ 的数字，表情词不参与匹配，可随意改名/翻译/增删。

// 从文件名取编号，支持两种格式（前缀优先）：
//   编号_表情.png      → 1_射命丸·文_半睁眼微笑.png（开头数字到第一个 '_'）
//   表情_编号.png      → 射命丸·文_开心_6.png（最后一个 '_' 到扩展名）
// 多字节注意：只按字节找 ASCII '.' 和 '_'，再整串比 ".png"，不用 find_first_of。
static int expression_slot_from_filename( const std::string &filename )
{
    static const std::string ext = ".png";
    if( filename.size() <= ext.size() ) {
        return -1;
    }
    if( filename.compare( filename.size() - ext.size(), ext.size(), ext ) != 0 ) {
        return -1;
    }
    const size_t dot = filename.size() - ext.size();

    // 格式一：开头数字 + '_'。取第一个 '_' 之前的数字串。
    const size_t first_us = filename.find( '_' );
    if( first_us != std::string::npos && first_us > 0 && first_us < dot ) {
        const std::string digits = filename.substr( 0, first_us );
        bool all_digits = true;
        for( const char ch : digits ) {
            if( ch < '0' || ch > '9' ) {
                all_digits = false;
                break;
            }
        }
        if( all_digits ) {
            try {
                return std::stoi( digits );
            } catch( const std::exception & ) {
                return -1;
            }
        }
    }

    // 格式二：末尾 '_' + 数字。取最后一个 '_' 到扩展名之前的数字串。
    const size_t underscore = filename.rfind( '_', dot - 1 );
    if( underscore == std::string::npos || underscore + 1 >= dot ) {
        return -1;
    }
    const std::string digits = filename.substr( underscore + 1, dot - underscore - 1 );
    if( digits.empty() ) {
        return -1;
    }
    for( const char ch : digits ) {
        if( ch < '0' || ch > '9' ) {
            return -1;
        }
    }
    // 编号不封顶、不要求连续、不从 1 开始；int 范围内合法
    try {
        return std::stoi( digits );
    } catch( const std::exception & ) {
        return -1;
    }
}

// 一个角色的表情包：真实所在目录 + 编号到文件名的映射（按数值排序）。
struct character_expression_pack {
    cata_path dir;
    std::map<int, std::string> files;
    bool empty() const {
        return files.empty();
    }
};

// 扫描单个角色目录。目录不存在时 get_files_from_path 返回空，无需单独判断。
// 重复编号取字典序靠前者（get_files_from_path 已按字典序返回，emplace 保留首个）。
static character_expression_pack scan_expression_files( const cata_path &dir )
{
    character_expression_pack pack;
    pack.dir = dir;
    for( const cata_path &file : get_files_from_path( std::string( ".png" ), dir, false, true ) ) {
        const std::string filename = file.get_unrelative_path().filename().u8string();
        const int slot = expression_slot_from_filename( filename );
        if( slot >= 0 ) {
            pack.files.emplace( slot, filename );
        }
    }
    return pack;
}

// 表情元数据进程内缓存（只存目录/文件名/manifest，绝不缓存纹理）。
// 纹理由 get_character_expression 每次新建并交给 dialogue_window 独占，避免双重释放。
// 负缓存（空 pack / 空 manifest）也入表，防止无图角色反复扫盘。
static std::map<std::string, character_expression_pack> g_expression_pack_cache;
static std::map<std::string, expression_manifest> g_expression_manifest_cache;

void clear_character_expression_cache()
{
    g_expression_pack_cache.clear();
    g_expression_manifest_cache.clear();
}

// 按 mod 倒序 → gfx 的顺序查找角色的表情包，命中第一个非空目录即返回。
// 结果（含空结果）按角色名缓存；改图后调用 clear_character_expression_cache() 失效。
static character_expression_pack find_character_expressions( const std::string &name )
{
    const auto cached = g_expression_pack_cache.find( name );
    if( cached != g_expression_pack_cache.end() ) {
        return cached->second;
    }
    character_expression_pack found;
    if( world_generator && world_generator->active_world ) {
        const auto &active_mod_list = world_generator->active_world->active_mod_order;
        for( auto iter = active_mod_list.rbegin(); iter != active_mod_list.rend(); ++iter ) {
            const mod_id &some_mod = *iter;
            if( !some_mod.is_valid() ) {
                continue;
            }
            const MOD_INFORMATION &mod = *some_mod;
            const auto pack = scan_expression_files( mod.path / "character_picture" / name );
            if( !pack.empty() ) {
                found = pack;
                break;
            }
        }
    }
    if( found.empty() ) {
        found = scan_expression_files( PATH_INFO::gfxdir() / "character_picture" / name );
    }
    g_expression_pack_cache[name] = found;
    return found;
}

std::vector<int> get_character_expression_slots( const std::string &name )
{
    const auto pack = find_character_expressions( name );
    std::vector<int> result;
    result.reserve( pack.files.size() );
    for( const auto &entry : pack.files ) {
        result.push_back( entry.first );
    }
    return result;
}

SDL_Texture *get_character_expression( const std::string &name, int slot )
{
    const auto pack = find_character_expressions( name );
    if( pack.empty() ) {
        return nullptr;
    }
    // slot == -1 → 默认槽：1 号存在用 1 号，否则取最小编号
    if( slot < 0 ) {
        slot = pack.files.count( 1 ) ? 1 : pack.files.begin()->first;
    }
    const auto it = pack.files.find( slot );
    if( it == pack.files.end() ) {
        return nullptr;
    }
    return load_character_picture( pack.dir / it->second );
}

expression_manifest load_expression_manifest( const std::string &name )
{
    const auto cached = g_expression_manifest_cache.find( name );
    if( cached != g_expression_manifest_cache.end() ) {
        return cached->second;
    }
    expression_manifest result;
    const cata_path manifest_path = PATH_INFO::gfxdir() / "character_picture" / name / "manifest.json";
    read_from_file_optional_json( manifest_path, [&]( const JsonValue &jsin ) {
        if( !jsin.test_object() ) {
            return;
        }
        const JsonObject jo = jsin.get_object();
        // 以下字段代码不依赖，但必须读掉，否则 CDDA 的 JsonObject 析构会报
        // "Unread data. Invalid or misplaced field name" 的 debugmsg。
        if( jo.has_string( "key" ) ) {
            jo.get_string( "key" );
        }
        if( jo.has_string( "_note" ) ) {
            jo.get_string( "_note" );
        }
        if( jo.has_int( "default" ) ) {
            result.default_slot = jo.get_int( "default" );
        }
        if( jo.has_array( "slots" ) ) {
            for( const JsonObject slot : jo.get_array( "slots" ) ) {
                const int id = slot.has_int( "id" ) ? slot.get_int( "id" ) : -1;
                if( id < 0 ) {
                    continue;
                }
                if( slot.has_string( "file" ) ) {
                    slot.get_string( "file" ); // 图片按目录扫描+编号定位，此字段仅作人可读映射
                }
                if( slot.has_string( "label" ) ) {
                    result.labels[id] = slot.get_string( "label" );
                }
                if( slot.has_object( "when" ) ) {
                    const JsonObject when = slot.get_object( "when" );
                    expression_rule rule;
                    rule.slot = id;
                    if( when.has_string( "state" ) ) {
                        rule.state = when.get_string( "state" );
                    }
                    if( when.has_string( "op" ) ) {
                        rule.op = when.get_string( "op" );
                    }
                    if( when.has_string( "rule" ) ) {
                        rule.rule = when.get_string( "rule" );
                    }
                    if( when.has_int( "value" ) ) {
                        rule.value = when.get_int( "value" );
                    }
                    if( slot.has_string( "label" ) ) {
                        rule.label = slot.get_string( "label" );
                    }
                    result.rules.push_back( rule );
                }
            }
        }
    } );
    // 空 manifest（无文件/无 slots）也入表，负缓存防反复读盘
    g_expression_manifest_cache[name] = result;
    return result;
}

std::string get_character_expression_label( const std::string &name, int slot )
{
    const character_expression_pack pack = find_character_expressions( name );
    if( pack.empty() ) {
        return std::string();
    }
    if( slot < 0 ) {
        slot = pack.files.count( 1 ) ? 1 : pack.files.begin()->first;
    }
    const auto it = pack.files.find( slot );
    if( it == pack.files.end() ) {
        return std::string();
    }

    // 优先取 manifest 里的 label；文件名解析作为无 manifest 时的兜底。
    const expression_manifest manifest = load_expression_manifest( name );
    const auto label_it = manifest.labels.find( slot );
    if( label_it != manifest.labels.end() && !label_it->second.empty() ) {
        return label_it->second;
    }

    std::string label = it->second;
    const size_t ext = label.rfind( ".png" );
    if( ext != std::string::npos ) {
        label.erase( ext );
    }
    const std::string prefix = name + "_";
    // 格式一：前缀编号 1_射命丸·文_半睁眼微笑 → 去开头数字 + 角色名前缀
    const size_t first_us = label.find( '_' );
    if( first_us != std::string::npos && first_us > 0 &&
        label.find_first_not_of( "0123456789", 0, first_us ) == std::string::npos ) {
        label.erase( 0, first_us + 1 );
        if( label.compare( 0, prefix.size(), prefix ) == 0 ) {
            label.erase( 0, prefix.size() );
        }
        return label;
    }
    // 格式二：末尾编号 射命丸·文_害羞_4 → 去末尾数字 + 角色名前缀
    const size_t last_us = label.rfind( '_' );
    if( last_us != std::string::npos &&
        label.find_first_not_of( "0123456789", last_us + 1 ) == std::string::npos ) {
        label.erase( last_us );
    }
    if( label.compare( 0, prefix.size(), prefix ) == 0 ) {
        label.erase( 0, prefix.size() );
    }
    return label;
}

// 角色全部可用表情标签（去重保序）。优先 manifest.labels（按槽号升序），
// 无 manifest 或 labels 为空时回退遍历各槽、用 get_character_expression_label 从文件名兜底。
// 无图返回空 vector。
std::vector<std::string> get_character_expression_labels( const std::string &name )
{
    std::vector<std::string> out;
    const expression_manifest manifest = load_expression_manifest( name );
    // manifest.labels 是 map<int,string>，迭代天然按槽号升序，保序且去重
    for( const auto &entry : manifest.labels ) {
        const std::string &label = entry.second;
        if( label.empty() ) {
            continue;
        }
        if( std::find( out.begin(), out.end(), label ) == out.end() ) {
            out.push_back( label );
        }
    }
    if( !out.empty() ) {
        return out;
    }
    // manifest 缺失或没有 label：从文件名兜底
    const character_expression_pack pack = find_character_expressions( name );
    for( const auto &entry : pack.files ) {
        const std::string label = get_character_expression_label( name, entry.first );
        if( label.empty() ) {
            continue;
        }
        if( std::find( out.begin(), out.end(), label ) == out.end() ) {
            out.push_back( label );
        }
    }
    return out;
}

// 按标签精确反查槽号：manifest.labels 命中优先，再从文件名兜底；未命中返回 -1。
int find_character_expression_slot_by_label( const std::string &name, const std::string &label )
{
    if( label.empty() ) {
        return -1;
    }
    const expression_manifest manifest = load_expression_manifest( name );
    for( const auto &entry : manifest.labels ) {
        if( entry.second == label ) {
            return entry.first;
        }
    }
    const character_expression_pack pack = find_character_expressions( name );
    for( const auto &entry : pack.files ) {
        if( get_character_expression_label( name, entry.first ) == label ) {
            return entry.first;
        }
    }
    return -1;
}

// 数据驱动的状态比较：把 NPC 的实时状态映射为一个整数，再按 op 与 value 比较。
// state 不认识时返回 false（跳过该规则），绝不猜测。
static int expression_state_value( const std::string &state, const npc &who, bool &valid )
{
    valid = true;
    if( state == "anger" ) {
        return who.op_of_u.anger;
    }
    if( state == "trust" ) {
        return who.op_of_u.trust;
    }
    if( state == "fear" ) {
        return who.op_of_u.fear;
    }
    if( state == "value" ) {
        return who.op_of_u.value;
    }
    if( state == "hp_percentage" ) {
        return who.hp_percentage();
    }
    if( state == "pain" ) {
        return who.get_pain();
    }
    if( state == "morale" ) {
        return who.get_morale_level();
    }
    valid = false;
    return 0;
}

int match_expression_rule( const expression_manifest &manifest, const npc &who )
{
    for( const expression_rule &rule : manifest.rules ) {
        // hostile 是 anger 的派生阈值：20 + fear - aggression，走 NPC 现成实现
        int lhs = 0;
        if( rule.rule == "hostile" && rule.state == "anger" ) {
            lhs = who.op_of_u.anger;
        } else {
            bool valid = false;
            lhs = expression_state_value( rule.state, who, valid );
            if( !valid ) {
                continue; // 未知 state：跳过，不猜测
            }
        }

        int rhs = rule.value;
        if( rule.rule == "hostile" && rule.state == "anger" ) {
            rhs = who.hostile_anger_level();
        }

        bool matched = false;
        if( rule.op == "gte" ) {
            matched = lhs >= rhs;
        } else if( rule.op == "gt" ) {
            matched = lhs > rhs;
        } else if( rule.op == "lte" ) {
            matched = lhs <= rhs;
        } else if( rule.op == "lt" ) {
            matched = lhs < rhs;
        } else if( rule.op == "eq" ) {
            matched = lhs == rhs;
        }
        // 未知 op：忽略该规则，不猜
        if( matched ) {
            return rule.slot;
        }
    }
    return -1;
}

// 按士气档位从文件名末尾的情绪词选图。
// 情绪词形如「感觉不错」「感到不快与感到平静」，多个词用「与」分隔（UTF-8 三字节，整串 find）。
// -9~9 是「无情绪」中间层，用「常态」与「感到平静」两个词匹配；其余档位用 morale_word 的字面词。
// 同档多张用 rng 等概率随机；无候选返回 -1，由调用方降级。
int match_expression_morale( const std::string &name, const npc &who )
{
    const character_expression_pack pack = find_character_expressions( name );
    if( pack.empty() ) {
        return -1;
    }

    const int morale = who.get_morale_level();
    std::vector<std::string> wanted;
    if( morale >= -9 && morale <= 9 ) {
        wanted.push_back( "常态" );
        wanted.push_back( "感到平静" );
    } else {
        wanted.push_back( morale_word( morale ) );
    }

    static const std::string ext = ".png";
    static const std::string sep = "与";
    std::vector<int> candidates;
    for( const auto &entry : pack.files ) {
        const std::string &file = entry.second;
        if( file.size() <= ext.size() ||
            file.compare( file.size() - ext.size(), ext.size(), ext ) != 0 ) {
            continue;
        }
        const size_t dot = file.size() - ext.size();
        const size_t us = file.rfind( '_', dot - 1 );
        if( us == std::string::npos || us + 1 >= dot ) {
            continue;
        }
        const std::string emo = file.substr( us + 1, dot - us - 1 );
        size_t pos = 0;
        while( pos <= emo.size() ) {
            const size_t end = emo.find( sep, pos );
            const std::string part = emo.substr( pos, end == std::string::npos
                                                     ? std::string::npos : end - pos );
            if( std::find( wanted.begin(), wanted.end(), part ) != wanted.end() ) {
                candidates.push_back( entry.first );
                break;
            }
            if( end == std::string::npos ) {
                break;
            }
            pos = end + sep.size();
        }
    }

    if( candidates.empty() ) {
        return -1;
    }
    return candidates[rng( 0, static_cast<int>( candidates.size() ) - 1 )];
}

SDL_Texture *get_character_picture( std::string &name )
{
    const std::string filename = name + ".png";

    // Active mods may provide character_picture/<display name>.png. Search in reverse load
    // order so a later-loaded compatibility or portrait pack can intentionally override an
    // earlier mod. Only mods enabled in the current world participate.
    if( world_generator && world_generator->active_world ) {
        const auto &active_mod_list = world_generator->active_world->active_mod_order;
        for( auto iter = active_mod_list.rbegin(); iter != active_mod_list.rend(); ++iter ) {
            const mod_id &some_mod = *iter;
            if( !some_mod.is_valid() ) {
                continue;
            }
            const MOD_INFORMATION &mod = *some_mod;
            if( SDL_Texture *image = load_character_picture(
                                        mod.path / "character_picture" / filename ) ) {
                return image;
            }
        }
    }

    // Preserve the original built-in portrait location as the fallback.
    return load_character_picture( PATH_INFO::gfxdir() / "character_picture" / filename );
}

// 提示条专用独立裁切头像：<mod.path>/character_picture/<name>/toast.png，
// 未命中回退 gfxdir 同名路径。不带 _数字 后缀，不会被表情扫描当作表情槽。
static SDL_Texture *get_character_toast_avatar( const std::string &name )
{
    if( name.empty() ) {
        return nullptr;
    }
    if( world_generator && world_generator->active_world ) {
        const auto &active_mod_list = world_generator->active_world->active_mod_order;
        for( auto iter = active_mod_list.rbegin(); iter != active_mod_list.rend(); ++iter ) {
            const mod_id &some_mod = *iter;
            if( !some_mod.is_valid() ) {
                continue;
            }
            const MOD_INFORMATION &mod = *some_mod;
            if( SDL_Texture *image = load_character_picture(
                                        mod.path / "character_picture" / name / "toast.png" ) ) {
                return image;
            }
        }
    }
    return load_character_picture( PATH_INFO::gfxdir() / "character_picture" / name / "toast.png" );
}

// ===== 主动发言提示条（Step 2）：独立纹理缓存 + 末层绘制 =====
// 与 dialogue_window 完全隔离：本缓存独占自己创建的 SDL_Texture*，绝不与对话窗共享所有权。
namespace
{

struct toast_tex_key {
    std::string portrait_key;
    int slot = -1;
    bool is_toast_avatar = false;   // 独立 toast.png 与表情槽/单图缓存隔离
    bool operator<( const toast_tex_key &rhs ) const {
        if( portrait_key != rhs.portrait_key ) {
            return portrait_key < rhs.portrait_key;
        }
        if( slot != rhs.slot ) {
            return slot < rhs.slot;
        }
        return is_toast_avatar < rhs.is_toast_avatar;
    }
};

constexpr size_t TOAST_TEX_CACHE_MAX = 24;
std::map<toast_tex_key, SDL_Texture_Ptr> g_toast_tex_cache;

// 调色板索引（windowsPalette）：15 = WHITE，7 = GRAY（浅灰）
constexpr unsigned char TOAST_COLOR_WHITE = 15;
constexpr unsigned char TOAST_COLOR_GRAY = 7;

long long toast_now_ms()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch() ).count();
}

// 注意：目前主动发言提示条的胸像表情只有 toast.png 这一张（固定图，不区分情绪槽位）。
// 只要存在 toast.png 就始终返回它（第 1 步即 return），传入的 slot 不会切换胸像表情；
// slot 只在无 toast.png 时作为回退候选参与第 2 步取表情槽图。
SDL_Texture *toast_get_texture( const std::string &portrait_key, int slot )
{
    if( portrait_key.empty() ) {
        return nullptr;
    }
    // 1) 最高优先级：独立裁切头像 toast.png（专用 key，不与表情槽/单图冲突；未命中不写缓存）
    {
        const toast_tex_key avatar_key{ portrait_key, -2, true };
        const auto avatar_it = g_toast_tex_cache.find( avatar_key );
        if( avatar_it != g_toast_tex_cache.end() ) {
            if( avatar_it->second ) {
                return avatar_it->second.get();
            }
        } else {
            SDL_Texture *avatar = get_character_toast_avatar( portrait_key );
            if( avatar != nullptr ) {
                if( g_toast_tex_cache.size() >= TOAST_TEX_CACHE_MAX ) {
                    g_toast_tex_cache.clear();
                }
                g_toast_tex_cache.emplace( avatar_key, SDL_Texture_Ptr( avatar ) );
                return avatar;
            }
        }
    }
    // 2) 表情槽 → 3) 单图 → 4) nullptr（纯文字紧凑卡片）
    const toast_tex_key key{ portrait_key, slot, false };
    const auto it = g_toast_tex_cache.find( key );
    if( it != g_toast_tex_cache.end() ) {
        return it->second.get();
    }
    if( g_toast_tex_cache.size() >= TOAST_TEX_CACHE_MAX ) {
        g_toast_tex_cache.clear();
    }
    SDL_Texture *tex = nullptr;
    if( slot >= 0 ) {
        tex = get_character_expression( portrait_key, slot );
    }
    if( tex == nullptr ) {
        std::string name = portrait_key;
        tex = get_character_picture( name );
    }
    g_toast_tex_cache.emplace( key, SDL_Texture_Ptr( tex ) );
    return tex;
}

int toast_text_width( Font *f, const std::string &text )
{
    if( f == nullptr ) {
        return 0;
    }
    return utf8_width( text ) * f->width;
}

std::string toast_fit_line( Font *f, const std::string &text, int max_px )
{
    if( f == nullptr || max_px <= 0 ) {
        return "";
    }
    std::vector<std::string_view> chars;
    utf8_display_split_into( text, chars );
    int total = 0;
    for( const std::string_view ch : chars ) {
        total += utf8_width( ch ) * f->width;
    }
    if( total <= max_px ) {
        return text;
    }
    const int ell_w = utf8_width( "…" ) * f->width;
    std::string out;
    int cur = 0;
    for( const std::string_view ch : chars ) {
        const int cw = utf8_width( ch ) * f->width;
        if( cur + cw + ell_w > max_px ) {
            break;
        }
        out.append( ch.data(), ch.size() );
        cur += cw;
    }
    return out + "…";
}

// 安全 UTF-8 自动折行：按显示字符切分，绝不截断多字节字符；超出 max_lines 时末行加「…」
std::vector<std::string> toast_wrap_text( Font *f, const std::string &text, int max_px,
        int max_lines )
{
    std::vector<std::string> lines;
    if( f == nullptr || max_px <= 0 || max_lines <= 0 ) {
        return lines;
    }
    std::vector<std::string_view> chars;
    utf8_display_split_into( text, chars );
    std::string cur;
    int cur_px = 0;
    bool truncated = false;
    for( const std::string_view ch : chars ) {
        if( ch == "\n" ) {
            if( static_cast<int>( lines.size() ) >= max_lines ) {
                truncated = true;
                break;
            }
            lines.push_back( cur );
            cur.clear();
            cur_px = 0;
            continue;
        }
        const int cw = utf8_width( ch ) * f->width;
        if( cur_px + cw > max_px && !cur.empty() ) {
            if( static_cast<int>( lines.size() ) >= max_lines - 1 ) {
                truncated = true;
                break;
            }
            lines.push_back( cur );
            cur.clear();
            cur_px = 0;
            if( ch == " " ) {
                continue;   // 行首空格丢弃
            }
        }
        cur.append( ch.data(), ch.size() );
        cur_px += cw;
    }
    if( !truncated && !cur.empty() ) {
        if( static_cast<int>( lines.size() ) < max_lines ) {
            lines.push_back( cur );
        } else {
            truncated = true;
        }
    }
    if( truncated ) {
        if( lines.empty() ) {
            lines.push_back( "" );
        }
        std::string &last = lines.back();
        const int ell_w = utf8_width( "…" ) * f->width;
        std::vector<std::string_view> last_chars;
        utf8_display_split_into( last, last_chars );
        int w = 0;
        std::string fitted;
        for( const std::string_view ch : last_chars ) {
            const int cw = utf8_width( ch ) * f->width;
            if( w + cw + ell_w > max_px ) {
                break;
            }
            fitted.append( ch.data(), ch.size() );
            w += cw;
        }
        lines.back() = fitted + "…";
    }
    return lines;
}

void toast_draw_text( const SDL_Renderer_Ptr &renderer, const GeometryRenderer_Ptr &geometry,
                      Font *f, const std::string &text, int x, int y,
                      unsigned char color, float opacity, int max_px = -1 )
{
    if( f == nullptr || text.empty() || !renderer || !geometry ) {
        return;
    }
    std::vector<std::string_view> chars;
    utf8_display_split_into( text, chars );
    int cx = x;
    const int limit = max_px < 0 ? INT_MAX : x + max_px;
    for( const std::string_view ch : chars ) {
        if( ch.empty() || ch == "\n" ) {
            continue;
        }
        const int cw = utf8_width( ch ) * f->width;
        if( cx + cw > limit ) {
            break;
        }
        f->OutputChar( renderer, geometry, std::string( ch ), point( cx, y ), color, opacity );
        cx += cw;
    }
}

void toast_fill_rect( const SDL_Renderer_Ptr &renderer, int x, int y, int w, int h, int r, int g,
                      int b, float alpha )
{
    if( w <= 0 || h <= 0 ) {
        return;
    }
    const int a = std::clamp( static_cast<int>( alpha * 255.0f ), 0, 255 );
    if( a <= 0 ) {
        return;
    }
    SetRenderDrawColor( renderer, static_cast<Uint8>( r ), static_cast<Uint8>( g ),
                        static_cast<Uint8>( b ), static_cast<Uint8>( a ) );
    SDL_Rect rect{ x, y, w, h };
    RenderFillRect( renderer, &rect );
}

} // namespace

void clear_proactive_toast_texture_cache()
{
    g_toast_tex_cache.clear();
}

void ai_portrait_draw_toast( const SDL_Renderer_Ptr &renderer, const GeometryRenderer_Ptr &geometry,
                             Font *f, int window_width, int window_height, int scaling_factor )
{
    if( !renderer || !geometry || g == nullptr ) {
        return;
    }
    const proactive_toast_state &t = ai_proactive_get_toast();
    if( !t.active || t.alpha <= 0.0f ) {
        return;
    }
    // 模态屏蔽：只有主地图 UI 处于栈顶时才绘制，对话/背包/选项/菜单等一律不盖
    if( !g->is_main_ui_on_top() || !g->w_terrain ) {
        return;
    }
    if( f == nullptr || f->width <= 0 || f->height <= 0 ) {
        return;
    }
    const window_dimensions dim = get_window_dimensions( g->w_terrain );
    SDL_Rect view{ dim.window_pos_pixel.x, dim.window_pos_pixel.y,
                   dim.window_size_pixel.x, dim.window_size_pixel.y };
    // 裁剪到当前显示缓冲逻辑范围
    const int buf_w = window_width / std::max( 1, scaling_factor );
    const int buf_h = window_height / std::max( 1, scaling_factor );
    if( view.x < 0 ) {
        view.w += view.x;
        view.x = 0;
    }
    if( view.y < 0 ) {
        view.h += view.y;
        view.y = 0;
    }
    view.w = std::min( view.w, buf_w - view.x );
    view.h = std::min( view.h, buf_h - view.y );
    if( view.w < 160 || view.h < 80 ) {
        return;
    }

    const float alpha = std::clamp( t.alpha, 0.0f, 1.0f );
    const int margin = std::max( 8, view.w / 80 );
    const float ratio = t.size_mode <= 0 ? 0.36f : ( t.size_mode == 1 ? 0.45f : 0.56f );
    int card_w = static_cast<int>( view.w * ratio );
    card_w = std::clamp( card_w, 300, 720 );
    const int max_card_w = std::max( 120, view.w - 2 * margin );
    card_w = std::min( card_w, max_card_w );
    const int pad_x = t.size_mode <= 0 ? 10 : ( t.size_mode == 1 ? 14 : 18 );
    const int pad_y = t.size_mode <= 0 ? 8 : ( t.size_mode == 1 ? 12 : 14 );

    SDL_Texture *ptex = nullptr;
    if( t.show_portrait ) {
        ptex = toast_get_texture( t.portrait_key, t.expression_slot );
    }
    const bool has_portrait = ptex != nullptr;
    int portrait_w = 0;
    if( has_portrait ) {
        portrait_w = t.size_mode <= 0 ? 72 : ( t.size_mode == 1 ? 88 : 104 );
        portrait_w = std::min( portrait_w, card_w / 3 );
    }
    const int text_x = pad_x + ( has_portrait ? portrait_w + pad_x : 0 );
    const int text_max_w = std::max( f->width * 4,
                                     card_w - pad_x * 2 - ( has_portrait ? portrait_w + pad_x : 0 ) );

    // 标题：NPC 名 + 可选 [表情名]
    const std::string name_txt = toast_fit_line( f, t.npc_name, text_max_w );
    const int name_px = toast_text_width( f, name_txt );
    std::string badge_txt;
    if( !t.expression_label.empty() ) {
        const int avail = text_max_w - name_px;
        if( avail >= f->width * 3 ) {
            badge_txt = toast_fit_line( f, " [" + t.expression_label + "]", avail );
        }
    }
    const std::vector<std::string> lines = toast_wrap_text( f, t.text, text_max_w, 4 );
    const int line_h = f->height + std::max( 2, f->height / 8 );
    const int title_gap = std::max( 3, f->height / 5 );
    int text_h = f->height;
    if( !lines.empty() ) {
        text_h += title_gap + static_cast<int>( lines.size() ) * line_h;
    }
    int content_h = text_h;
    if( has_portrait ) {
        content_h = std::max( content_h, portrait_w * 5 / 4 );
    }
    const int progress_h = 2;
    const int bottom_extra = progress_h + 4;
    int card_h = pad_y * 2 + content_h + bottom_extra;
    card_h = std::min( card_h, std::max( 60, view.h - 2 * margin ) );

    int card_x = view.x + margin;
    int card_y = view.y + margin;
    switch( t.corner ) {
        case 1:
            card_x = view.x + view.w - margin - card_w;
            break;
        case 2:
            card_y = view.y + view.h - margin - card_h;
            break;
        case 3:
            card_x = view.x + view.w - margin - card_w;
            card_y = view.y + view.h - margin - card_h;
            break;
        default:
            break;
    }
    card_x = std::clamp( card_x, view.x, std::max( view.x, view.x + view.w - card_w ) );
    card_y = std::clamp( card_y, view.y, std::max( view.y, view.y + view.h - card_h ) );

    SDL_BlendMode prev_blend = SDL_BLENDMODE_NONE;
    GetRenderDrawBlendMode( renderer, prev_blend );
    SetRenderDrawBlendMode( renderer, SDL_BLENDMODE_BLEND );

    // 半透明深色底框 + 1px 柔和暖灰描边
    toast_fill_rect( renderer, card_x, card_y, card_w, card_h, 18, 20, 26, alpha * 225.0f / 255.0f * 1.0f );
    const float border_a = alpha * 0.70f;
    toast_fill_rect( renderer, card_x, card_y, card_w, 1, 150, 145, 135, border_a );
    toast_fill_rect( renderer, card_x, card_y + card_h - 1, card_w, 1, 150, 145, 135, border_a );
    toast_fill_rect( renderer, card_x, card_y, 1, card_h, 150, 145, 135, border_a );
    toast_fill_rect( renderer, card_x + card_w - 1, card_y, 1, card_h, 150, 145, 135, border_a );

    // 左侧立绘（有图且开关开启时）：等比居中缩放 + 细边框
    if( has_portrait ) {
        const int box_x = card_x + pad_x;
        const int box_y = card_y + pad_y;
        const int box_w = portrait_w;
        const int box_h = std::max( f->height, card_h - pad_y * 2 - bottom_extra );
        toast_fill_rect( renderer, box_x, box_y, box_w, box_h, 28, 30, 38, alpha * 0.90f );
        toast_fill_rect( renderer, box_x, box_y, box_w, 1, 90, 88, 84, border_a );
        toast_fill_rect( renderer, box_x, box_y + box_h - 1, box_w, 1, 90, 88, 84, border_a );
        toast_fill_rect( renderer, box_x, box_y, 1, box_h, 90, 88, 84, border_a );
        toast_fill_rect( renderer, box_x + box_w - 1, box_y, 1, box_h, 90, 88, 84, border_a );
        int tw = 0;
        int th = 0;
        SDL_QueryTexture( ptex, nullptr, nullptr, &tw, &th );
        const int inner_w = box_w - 2;
        const int inner_h = box_h - 2;
        if( tw > 0 && th > 0 && inner_w > 0 && inner_h > 0 ) {
            const float scale = std::min( static_cast<float>( inner_w ) / tw,
                                          static_cast<float>( inner_h ) / th );
            const int dw = std::max( 1, static_cast<int>( tw * scale ) );
            const int dh = std::max( 1, static_cast<int>( th * scale ) );
            SDL_Rect dst{ box_x + 1 + ( inner_w - dw ) / 2,
                          box_y + 1 + ( inner_h - dh ) / 2, dw, dh };
            SDL_SetTextureAlphaMod( ptex, static_cast<Uint8>( alpha * 255.0f ) );
            SDL_RenderCopy( renderer.get(), ptex, nullptr, &dst );
            SDL_SetTextureAlphaMod( ptex, 255 );
        }
    }

    // 右侧文字：标题行（NPC 名白字 + [表情名] 浅灰）+ 自动折行台词
    const int title_y = card_y + pad_y;
    toast_draw_text( renderer, geometry, f, name_txt, card_x + text_x, title_y, TOAST_COLOR_WHITE, alpha, text_max_w );
    if( !badge_txt.empty() ) {
        toast_draw_text( renderer, geometry, f, badge_txt, card_x + text_x + name_px, title_y, TOAST_COLOR_GRAY,
                         alpha, text_max_w - name_px );
    }
    int line_y = title_y + f->height + title_gap;
    for( const std::string &line : lines ) {
        if( line_y + f->height > card_y + card_h - bottom_extra ) {
            break;
        }
        toast_draw_text( renderer, geometry, f, line, card_x + text_x, line_y, TOAST_COLOR_WHITE, alpha, text_max_w );
        line_y += line_h;
    }

    // 底部 2px 细进度条：随剩余显示时间从左到右缩短
    const long long remain = std::max( 0LL, static_cast<long long>( t.duration_ms ) -
                                       ( toast_now_ms() - t.start_ms ) );
    const float frac = t.duration_ms > 0
                       ? std::clamp( static_cast<float>( remain ) / t.duration_ms, 0.0f, 1.0f )
                       : 0.0f;
    const int bar_y = card_y + card_h - progress_h;
    toast_fill_rect( renderer, card_x + 1, bar_y, card_w - 2, progress_h, 60, 62, 70, alpha * 0.60f );
    const int bar_w = static_cast<int>( ( card_w - 2 ) * frac );
    if( bar_w > 0 ) {
        toast_fill_rect( renderer, card_x + 1, bar_y, bar_w, progress_h, 224, 190, 110, alpha * 0.90f );
    }

    SetRenderDrawBlendMode( renderer, prev_blend );
}

std::string get_npc_dynamic_picture_path( int npc_id )
{
    if( !world_generator || !world_generator->active_world ) {
        return "";
    }

    const std::string world_path =
        world_generator->active_world->folder_path().get_unrelative_path().u8string();
    const std::string image_dir = world_path + "/image/npc/";
    return image_dir + std::to_string( npc_id ) + ".png";
}

SDL_Texture *get_npc_dynamic_picture( int npc_id )
{
    const std::string image_path = get_npc_dynamic_picture_path( npc_id );
    if( image_path.empty() ) {
        return nullptr;
    }
    std::ifstream check_file( image_path, std::ios::binary );
    if( !check_file.good() ) {
        return nullptr;
    }
    check_file.close();
    const SDL_Renderer_Ptr &renderer = get_sdl_renderer();
    SDL_Texture *texture = IMG_LoadTexture( renderer.get(), image_path.c_str() );
    if( texture != nullptr ) {
        SDL_SetTextureScaleMode( texture, SDL_ScaleModeLinear );
    }
    return texture;
}

#else // TILES

// ---- 非 TILES 空实现：元数据/规则/路径接口返回空或默认值 ----
std::vector<int> get_character_expression_slots( const std::string &name )
{
    ( void )name;
    return {};
}

expression_manifest load_expression_manifest( const std::string &name )
{
    ( void )name;
    return expression_manifest();
}

std::string get_character_expression_label( const std::string &name, int slot )
{
    ( void )name;
    ( void )slot;
    return std::string();
}

std::vector<std::string> get_character_expression_labels( const std::string &name )
{
    ( void )name;
    return {};
}

int find_character_expression_slot_by_label( const std::string &name, const std::string &label )
{
    ( void )name;
    ( void )label;
    return -1;
}

void clear_character_expression_cache()
{
}

int match_expression_rule( const expression_manifest &manifest, const npc &who )
{
    ( void )manifest;
    ( void )who;
    return -1;
}

int match_expression_morale( const std::string &name, const npc &who )
{
    ( void )name;
    ( void )who;
    return -1;
}

std::string get_npc_dynamic_picture_path( int npc_id )
{
    ( void )npc_id;
    return std::string();
}

#endif // TILES

// ===== 立绘表情驱动（AI 情绪标签）：不依赖 SDL，TILES / 非 TILES 共用 =====

std::string ai_expression_prompt_section( const std::string &portrait_key )
{
    if( ai_cfg::get_int( ai_cfg::OPT_PORTRAIT_DRIVE_MODE ) != 1 ) {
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

void ai_record_expression_choice( npc &who, const std::string &label,
                                  const std::string &context_hint )
{
    if( ai_cfg::get_int( ai_cfg::OPT_PORTRAIT_DRIVE_MODE ) != 1 || label.empty() ) {
        return;
    }
    const std::string portrait_key = who.ai.portrait_id.empty()
                                     ? who.get_name() : who.ai.portrait_id;
    // 只记录能命中真实表情槽的标签：幻觉标签 / 未命中槽位的不进历史，非 TILES 下槽号恒 -1 自然不记
    const int slot = find_character_expression_slot_by_label( portrait_key, label );
    if( slot < 0 ) {
        return;
    }
    const std::string canon_label = get_character_expression_label( portrait_key, slot );
    const std::string &out_label = canon_label.empty() ? label : canon_label;

    // 场景短提示压成单行（合并换行/制表/连续空格）并限长 24 个 UTF-8 字符，保证每条记录单行输出
    std::string flat;
    bool pending_space = false;
    for( char c : context_hint ) {
        if( c == ' ' || c == '\t' || c == '\r' || c == '\n' ) {
            pending_space = !flat.empty();
            continue;
        }
        if( pending_space ) {
            flat.push_back( ' ' );
            pending_space = false;
        }
        flat.push_back( c );
    }
    size_t chars = 0;
    size_t cut_pos = std::string::npos;
    for( size_t i = 0; i < flat.size(); ++i ) {
        if( ( static_cast<unsigned char>( flat[i] ) & 0xC0 ) != 0x80 ) {
            if( chars == 24 ) {
                cut_pos = i;
                break;
            }
            ++chars;
        }
    }
    if( cut_pos != std::string::npos ) {
        flat = flat.substr( 0, cut_pos ) + "…";
    }

    const int now_turn = to_turn<int>( calendar::turn );
    std::vector<ai_expression_entry> &hist = who.ai.ai_expression_history;
    // 时间倒流（如调试跳时间）后，清掉晚于当前时刻的旧记录再追加新选择
    hist.erase( std::remove_if( hist.begin(), hist.end(),
                                [now_turn]( const ai_expression_entry &e ) {
                                    return e.turn > now_turn;
                                } ), hist.end() );
    ai_expression_entry entry;
    entry.turn = now_turn;
    entry.label = out_label;
    entry.context = flat;
    hist.push_back( std::move( entry ) );
    if( hist.size() > AI_EXPRESSION_HISTORY_STORE_MAX ) {
        hist.erase( hist.begin(),
                    hist.begin() + ( hist.size() - AI_EXPRESSION_HISTORY_STORE_MAX ) );
    }
}

std::string ai_expression_history_section( const npc &who )
{
    if( ai_cfg::get_int( ai_cfg::OPT_PORTRAIT_DRIVE_MODE ) != 1 ) {
        return std::string();
    }
    const int max_inject = std::clamp( ai_cfg::get_int( ai_cfg::OPT_EXPRESSION_HISTORY ),
                                       0, static_cast<int>( AI_EXPRESSION_HISTORY_STORE_MAX ) );
    if( max_inject <= 0 || who.ai.ai_expression_history.empty() ) {
        return std::string();
    }
    const std::string portrait_key = who.ai.portrait_id.empty()
                                     ? who.get_name() : who.ai.portrait_id;
    const std::vector<std::string> labels = get_character_expression_labels( portrait_key );
    if( labels.empty() ) {
        return std::string();
    }
    const int now_turn = to_turn<int>( calendar::turn );
    // 从尾部往前挑 max_inject 条：剔除晚于当前回合（读档/跳时间倒流）与当前立绘包已不存在的标签
    std::vector<const ai_expression_entry *> picked;
    for( auto it = who.ai.ai_expression_history.rbegin();
         it != who.ai.ai_expression_history.rend() && picked.size() < static_cast<size_t>( max_inject );
         ++it ) {
        if( it->turn < 0 || it->turn > now_turn ) {
            continue;
        }
        if( std::find( labels.begin(), labels.end(), it->label ) == labels.end() ) {
            continue;
        }
        picked.push_back( &*it );
    }
    if( picked.empty() ) {
        return std::string();
    }
    std::reverse( picked.begin(), picked.end() );

    std::string out = "\n# 近期表情记录（你最近实际选用的立绘表情）\n";
    for( const ai_expression_entry *e : picked ) {
        const time_point tp = time_point::from_turn( e->turn );
        out += "- " + string_format( "%02d:%02d", hour_of_day<int>( tp ), minute_of_hour<int>( tp ) ) +
               " " + e->label;
        if( !e->context.empty() ) {
            out += "（" + e->context + "）";
        }
        out += "\n";
    }
    out += "参考方式：按时间先后排列。当前场景或情绪与之前接近时，优先选同样贴切但近期少用或未用过的表情，"
           "避免连续重复同一个；若当下情绪强烈、非它不可，仍可选它。\n";
    return out;
}

// 角标拼装：受选项控制；source 取 "AI" / "手动" / "士气"。

std::string format_expression_badge( const std::string &label, const std::string &source )
{
    if( label.empty() ) {
        return std::string();
    }
    if( !ai_cfg::get_bool( ai_cfg::OPT_PORTRAIT_BADGE ) ) {
        return label;
    }
    return label + " [" + source + "]";
}

// 刷新侧栏士气：只显示档位描述词（如「感觉很棒」），不带数值（2026-12-23 用户定，为在 36 列侧栏内同框）。
// 前缀「士气:」与布局由 dialogue_win.cpp 绘制，颜色按 morale_word_color( morale ) 档位映射。
// 严格复用 talk_to 原有的 morale 读取方式；解除「!expression_label.empty()」绑定，
// 无表情包的 NPC 也统一展示士气；who == nullptr 时清空，防止残留上一位 NPC 的士气。

void update_dialogue_expression_mood( dialogue_window &d_win, const npc *who )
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

bool ai_apply_expression_image( dialogue_window &d_win, const std::string &portrait_key,
                                const std::string &label, int &last_applied_slot,
                                const npc *who )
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
    // 纹理所有权交给当前活动对话会话（会话句柄独占销毁）；无活动会话时由其释放并返回 false
    if( !ai_portrait_set_temporary_image( d_win, tex ) ) {
        return false;
    }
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

// ===== 对话窗侧栏 / 静态立绘绘制（从 dialogue_win.cpp 迁出，仍为 dialogue_window 成员函数）=====

void dialogue_window::draw_character_sidebar( const std::string &npc_name )
{
    if( !has_character_sidebar() || sidebar_width <= 0 ) {
        return;
    }

    // 关系词与语义色（立绘框底边框内嵌 / 无框时回落 npc_name 下方，共用同一份）
    nc_color relationship_color = c_light_gray;
    std::string relationship = _( "漠不关心" );
    if( has_affection_score ) {
        if( affection_score_value <= -60 ) {
            relationship = _( "憎恨" );
            relationship_color = c_red;
        } else if( affection_score_value <= -40 ) {
            relationship = _( "厌恶" );
            relationship_color = c_light_red;
        } else if( affection_score_value <= -20 ) {
            relationship = _( "反感" );
            relationship_color = c_yellow;
        } else if( affection_score_value >= 60 ) {
            relationship = _( "充满爱意" );
            relationship_color = c_pink;
        } else if( affection_score_value >= 40 ) {
            relationship = _( "信任" );
            relationship_color = c_cyan;
        } else if( affection_score_value >= 20 ) {
            relationship = _( "友好" );
            relationship_color = c_light_green;
        }
    }

    // 立绘框只保留完整纯边框：顶行画表情名 + 来源角标；关系/士气移到框下方状态行。
    if( portrait_win ) {
        werase( portrait_win );
        draw_border( portrait_win );   // 先画框再写文字，文字覆盖框线，避免被边框盖住
        const int max_x = getmaxx( portrait_win );

        // ---- 顶行（第 0 行）：表情名裸词左置 + 来源角标裸词右置 ----
        // 只在白名单后缀精确命中时拆解，避免误拆玩家自定义表情名。
        std::string label_text = expression_label;
        std::string source_text;
        struct badge_suffix {
            const char *suffix;
            const char *word;
        };
        static const badge_suffix badge_suffixes[] = {
            { " [AI]", "AI" },
            { " [手动]", "手动" },
            { " [士气]", "士气" },
        };
        for( const badge_suffix &b : badge_suffixes ) {
            const std::string suffix = b.suffix;
            if( label_text.size() > suffix.size() &&
                label_text.compare( label_text.size() - suffix.size(), suffix.size(), suffix ) == 0 ) {
                label_text.erase( label_text.size() - suffix.size() );
                source_text = b.word;
                break;
            }
        }
        if( !source_text.empty() ) {
            // 右侧来源角标：左右各带 1 个空格切开框线（─ AI ─┐），优先保住角标
            const std::string padded_src = " " + source_text + " ";
            const int src_w = utf8_width( padded_src );
            const int source_x = std::max( 1, max_x - 2 - src_w );
            trim_and_print( portrait_win, point( source_x, 0 ), src_w, c_light_gray, padded_src );
            // 左侧表情名：最大宽度受限在 source_x - 2 以内（留 1 格框线），超长时截断表情名
            const int label_max_w = source_x - 2;
            if( !label_text.empty() && label_max_w >= 2 ) {
                trim_and_print( portrait_win, point( 1, 0 ), label_max_w, c_white,
                                " " + label_text + " " );
            }
        } else if( !label_text.empty() ) {
            // 无角标：可用宽度 max_x - 3，右侧留 1 格框线 + 右上角
            trim_and_print( portrait_win, point( 1, 0 ), std::max( 1, max_x - 3 ), c_white,
                            " " + label_text + " " );
        }

        // 底边框不写任何文字，保持完整不断角的纯边框（关系/士气移到框下方状态行）
    }

    // 侧栏不再绘制 npc_name（右侧对话区已有名字）；状态行紧接立绘框底边。
    const int portrait_w = portrait_win ? getmaxx( portrait_win )
                                        : std::max( 1, sidebar_width - 2 );
    int text_y = 2 + portrait_height_cells;

    // 状态行：左右与立绘内缘对齐，左「关系:词」右「士气:词」，冒号后无空格。
    // 窄窗兜底：两段放不下时自动回退为上下两行，绝不重叠或截断。
    const int status_left_x = 2;
    const int status_right_excl = portrait_w;              // 右内缘（不含）
    const int status_avail_w = std::max( 1, status_right_excl - status_left_x );
    const std::string rel_prefix = "关系:";
    const std::string mood_prefix = "士气:";
    const int rel_prefix_w = utf8_width( rel_prefix );
    const int mood_prefix_w = utf8_width( mood_prefix );
    const int rel_val_w = utf8_width( relationship );
    const int mood_val_w = utf8_width( expression_mood );
    const int rel_w = rel_prefix_w + rel_val_w;
    const int mood_w = mood_prefix_w + mood_val_w;
    const auto draw_status_left = [&]( int y ) {
        trim_and_print( d_win, point( status_left_x, y ), rel_prefix_w, c_light_gray, rel_prefix );
        trim_and_print( d_win, point( status_left_x + rel_prefix_w, y ),
                        std::max( 1, status_avail_w - rel_prefix_w ), relationship_color,
                        relationship );
    };
    const auto draw_status_right = [&]( int y ) {
        const int rx = std::max( status_left_x, status_right_excl - mood_w );
        trim_and_print( d_win, point( rx, y ), mood_prefix_w, c_light_gray, mood_prefix );
        trim_and_print( d_win, point( rx + mood_prefix_w, y ),
                        std::max( 1, status_right_excl - rx - mood_prefix_w ), expression_mood_color,
                        expression_mood );
    };
    const bool show_rel = has_affection_score;
    const bool show_mood = !expression_mood.empty();
    if( show_rel || show_mood ) {
        const int right_x = status_right_excl - mood_w;
        const bool same_row = show_rel && show_mood && right_x >= status_left_x + rel_w + 1;
        if( same_row ) {
            if( text_y < getmaxy( d_win ) - 1 ) {
                draw_status_left( text_y );
                draw_status_right( text_y );
                ++text_y;
            }
        } else {
            if( show_rel && text_y < getmaxy( d_win ) - 1 ) {
                draw_status_left( text_y );
                ++text_y;
            }
            if( show_mood && text_y < getmaxy( d_win ) - 1 ) {
                draw_status_right( text_y );
                ++text_y;
            }
        }
    }

    // 心情状态行（情绪系统）：仅在设置非空文本时绘制，受底部边界保护且按列宽安全截断
    if( !ai_emotion_line.empty() && text_y < getmaxy( d_win ) - 1 ) {
        trim_and_print( d_win, point( status_left_x, text_y ), status_avail_w,
                        ai_emotion_line_color, ai_emotion_line );
        ++text_y;
    }

    input_context ctxt( "DIALOGUE_CHOOSE_RESPONSE" );
    nc_color cur_color = c_magenta;
    std::string formatted_text;

    // 动作键两列排布：窗口较矮时单列会把最后几项挤出侧栏底部（越界守卫会静默跳过，
    // 玩家就看不到入口）。两列把 10 项压到 5 行；侧栏过窄放不下两列时自动回退单列。
    struct sidebar_action {
        const char *action;
        const char *label;
    };
    static const sidebar_action actions[] = {
        { "AI_FREE_CHAT", "自由对话" },
        { "AI_EMOTION_INFO", "情绪详情" },
        { "LOOK_AT", "Look at" },
        { "SIZE_UP_STATS", "Size up stats" },
        { "ASSESS_PERSONALITY", "Assess personality" },
        { "YELL", "Yell" },
        { "CHECK_OPINION", "Check opinion" },
        { "AI_COMPRESS_MEMORY", "整理记忆" },
        { "AI_JOURNAL_SUMMARY", "总结经历" },
        { "CYCLE_NPC_DISPLAY", "切换表情" }, // 必须保持在最后一项：仅在有表情包时显示，见下方 count 计算
    };
    // 无表情包时不显示 C 提示，按键也无反应。
    const int action_count = static_cast<int>( sizeof( actions ) / sizeof( actions[0] ) )
                             - ( expression_label.empty() ? 1 : 0 );
    int action_w[16] = {};
    int col1_w = 0;
    int col2_w = 0;
    for( int i = 0; i < action_count && i < 16; ++i ) {
        // 热键标记形如「F: 」，宽度 = 键名 + 2（冒号空格）
        const int w = utf8_width( ctxt.get_desc( actions[i].action, 1 ) ) + 2 +
                      utf8_width( _( actions[i].label ) );
        action_w[i] = w;
        if( i % 2 == 0 ) {
            col1_w = std::max( col1_w, w );
        } else {
            col2_w = std::max( col2_w, w );
        }
    }
    const int action_avail_w = std::max( 1, status_right_excl - status_left_x );
    const bool two_cols = col2_w > 0 && col1_w + 2 + col2_w <= action_avail_w;
    const int cols = two_cols ? 2 : 1;
    const int action_rows = two_cols ? ( action_count + 1 ) / 2 : action_count;
    // 第二列起始 x：右对齐到立绘内缘，且与第一列至少隔 2 格
    const int col2_x = std::max( status_left_x + col1_w + 2,
                                 status_right_excl - col2_w );

    // 呼吸感：状态行与动作键之间空 1 行；仅当剩余高度足够完整放下动作键时插空行
    int action_y = text_y;
    if( action_y + action_rows < getmaxy( d_win ) - 1 ) {
        ++action_y;
    }

    for( int i = 0; i < action_count; ++i ) {
        const int row = two_cols ? i / 2 : i;
        const int y = action_y + row;
        if( y >= getmaxy( d_win ) - 1 ) {
            continue;
        }
        const int x = two_cols && ( i % 2 == 1 ) ? col2_x : status_left_x;
        formatted_text = formatted_hotkey( ctxt.get_desc( actions[i].action, 1 ), cur_color )
                         .append( _( actions[i].label ) );
        print_colored_text( d_win, point( x, y ), cur_color, c_magenta, formatted_text );
    }
}

void dialogue_window::draw_static_portrait() const
{
#if defined( TILES )
    if( !image || portrait_inner_w <= 0 || portrait_inner_h <= 0 ) {
        return;
    }

    const SDL_Renderer_Ptr &renderer = get_sdl_renderer();
    if( !renderer ) {
        return;
    }

    int texture_width = 0;
    int texture_height = 0;
    if( SDL_QueryTexture( image, nullptr, nullptr, &texture_width, &texture_height ) != 0 ||
        texture_width <= 0 || texture_height <= 0 ) {
        return;
    }

    SDL_Rect source = { 0, 0, texture_width, texture_height };
    SDL_Rect dest = { portrait_inner_x, portrait_inner_y, portrait_inner_w, portrait_inner_h };

    const long long lhs = static_cast<long long>( texture_width ) * dest.h;
    const long long rhs = static_cast<long long>( texture_height ) * dest.w;
    if( lhs > rhs ) {
        source.w = std::max( 1, texture_height * dest.w / dest.h );
        source.x = ( texture_width - source.w ) / 2;
    } else if( lhs < rhs ) {
        source.h = std::max( 1, texture_width * dest.h / dest.w );
        source.y = ( texture_height - source.h ) / 3;
    }

    SDL_RenderCopy( renderer.get(), image, &source, &dest );
#endif
}

// ===== 对话立绘纹理所有权句柄（RAII）=====
namespace
{
// 当前活动对话会话（同一时刻至多一个，对话界面单线程）
ai_portrait_session *g_active_portrait_session = nullptr;
} // namespace

ai_portrait_session::ai_portrait_session()
{
    g_active_portrait_session = this;
}

ai_portrait_session::~ai_portrait_session()
{
    release_all( nullptr );
    if( g_active_portrait_session == this ) {
        g_active_portrait_session = nullptr;
    }
}

void ai_portrait_session::set_base_image( dialogue_window &d_win, SDL_Texture *tex )
{
#if defined( TILES )
    // 先清空对话窗指针并销毁旧底图/旧临时图，再接管新底图
    release_all( &d_win );
    base_image = tex;
    d_win.set_image( tex );
#else
    ( void )d_win;
    ( void )tex;
#endif
}

void ai_portrait_session::set_temporary_image( dialogue_window &d_win, SDL_Texture *tex )
{
#if defined( TILES )
    if( temporary_image != nullptr && temporary_image != tex ) {
        SDL_DestroyTexture( temporary_image );
    }
    temporary_image = tex;
    // 非拥有：dialogue_window 只换指针并刷新宽高，不销毁纹理
    d_win.set_temporary_image( tex );
#else
    ( void )d_win;
    ( void )tex;
#endif
}

void ai_portrait_session::reset_temporary_image( dialogue_window &d_win )
{
#if defined( TILES )
    if( temporary_image != nullptr ) {
        SDL_DestroyTexture( temporary_image );
        temporary_image = nullptr;
    }
    d_win.reset_temporary_image();
#else
    ( void )d_win;
#endif
}

void ai_portrait_session::release_all( dialogue_window *d_win )
{
#if defined( TILES )
    // 先让对话窗放弃指针（set_image(nullptr) 只清指针、不销毁），再销毁纹理，避免悬空查询
    if( d_win != nullptr ) {
        d_win->set_image( nullptr );
    }
    if( temporary_image != nullptr ) {
        SDL_DestroyTexture( temporary_image );
        temporary_image = nullptr;
    }
    if( base_image != nullptr ) {
        SDL_DestroyTexture( base_image );
        base_image = nullptr;
    }
#else
    ( void )d_win;
#endif
}

bool ai_portrait_set_temporary_image( dialogue_window &d_win, SDL_Texture *tex )
{
#if defined( TILES )
    if( g_active_portrait_session == nullptr ) {
        // 无活动会话：不泄漏纹理，销毁后返回 false
        if( tex != nullptr ) {
            SDL_DestroyTexture( tex );
        }
        return false;
    }
    g_active_portrait_session->set_temporary_image( d_win, tex );
    return true;
#else
    ( void )d_win;
    ( void )tex;
    return false;
#endif
}

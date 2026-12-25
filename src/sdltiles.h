#pragma once
#ifndef CATA_SRC_SDLTILES_H
#define CATA_SRC_SDLTILES_H

#include "point.h" // IWYU pragma: keep

#include <string>
#include <vector>

namespace catacurses
{
class window;
} // namespace catacurses

#if defined(TILES)

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "color_loader.h"
#include "coords_fwd.h"
#include "sdl_wrappers.h"
#include "string_id.h"

#if defined(__APPLE__)
// For TARGET_OS_IPHONE macro to test if is on iOS
#include <TargetConditionals.h>
#endif

class cata_tiles;

struct weather_type;

using weather_type_id = string_id<weather_type>;

namespace catacurses
{
class window;
} // namespace catacurses

extern std::shared_ptr<cata_tiles> tilecontext;
extern std::shared_ptr<cata_tiles> closetilecontext;
extern std::shared_ptr<cata_tiles> fartilecontext;
extern std::unique_ptr<cata_tiles> overmap_tilecontext;
extern std::array<SDL_Color, color_loader<SDL_Color>::COLOR_NAMES_COUNT> windowsPalette;
extern int fontheight;
extern int fontwidth;

// 立绘加载（移植自 Breeze）
SDL_Texture *get_character_picture( std::string &name );
// 多表情立绘：按角色名目录下的编号取图，slot 为 -1 表示取默认槽。
// 没有表情包或该编号不存在时返回 nullptr，调用方负责降级到 get_character_picture。
SDL_Texture *get_character_expression( const std::string &name, int slot = -1 );
// 该角色可用的表情编号列表（升序）。无表情包时返回空。
std::vector<int> get_character_expression_slots( const std::string &name );

// manifest.json 里一条状态规则（数据驱动，不写死具体状态名）：
//   state = 状态标识（anger / trust / hp_percentage / pain / morale）
//   op    = 比较符（gte / gt / lte / lt / eq）
//   rule  = 特殊取值（hostile = npc::hostile_anger_level()，state 为 anger 时可用）
//   value = 比较阈值；label 仅用于手动切换时的 UI 显示
struct expression_rule {
    std::string state;
    std::string op;
    std::string rule;
    int value = 0;
    int slot = -1;
    std::string label;
};

// 读取角色表情包的 manifest（可选，不存在时返回空结构）。
// result.default_slot 为 -1 表示未指定，调用方按 1 号/最小编号兜底。
struct expression_manifest {
    int default_slot = -1;
    std::vector<expression_rule> rules;
    std::map<int, std::string> labels; // 编号 → 显示名，手动切换 UI 用
};
expression_manifest load_expression_manifest( const std::string &name );
// 表情显示名：manifest 的 labels 优先，缺失时从文件名剥离角色前缀与末尾编号。
// slot < 0 时按默认槽（1 号或最小编号）解析；无表情包或编号不存在返回空串。
std::string get_character_expression_label( const std::string &name, int slot );
// 角色全部可用表情标签（去重保序）：优先 manifest.labels，无 manifest 时从文件名兜底。
// 无图返回空 vector。供 AI 提示词注入候选列表。
std::vector<std::string> get_character_expression_labels( const std::string &name );
// 按标签反查槽号：先精确匹配 manifest.labels，再从文件名兜底；未命中返回 -1。
int find_character_expression_slot_by_label( const std::string &name, const std::string &label );
// 清空角色表情元数据缓存（目录扫描 + manifest），换档/退出或改图后可调用。
void clear_character_expression_cache();
// 主动发言提示条（Step 2）：末层覆盖绘制 + 独立纹理缓存清理（退出/切分辨率时调用）
void draw_proactive_toast();
void clear_proactive_toast_texture_cache();

// 按 NPC 实时状态从 manifest 规则中选出匹配的槽号；无匹配返回 -1。
// only_state 用于复用：传空串评估全部规则；仅校验某条规则时传该 state。
int match_expression_rule( const expression_manifest &manifest, const class npc &who );
// 按士气档位从文件名末尾的情绪词选图，同档多张随机；无匹配返回 -1。
// 依赖 morale_word（ai_context.h），-9~9 归「常态」、10 号跨档由文件名情绪词决定。
int match_expression_morale( const std::string &name, const class npc &who );
// 从世界存档的 image/npc 目录获取 NPC 动态立绘
SDL_Texture *get_npc_dynamic_picture( int npc_id );
// 获取 NPC 动态立绘的保存路径
std::string get_npc_dynamic_picture_path( int npc_id );

// This function may refresh the screen, so it should not be used where tiles
// may be displayed. Actually, this is supposed to be called from init.cpp,
// and only from there.
void load_tileset();
void rescale_tileset( int size );
bool save_screenshot( const std::string &file_path );
void toggle_fullscreen_window();

struct window_dimensions {
    point scaled_font_size;
    point window_pos_cell;
    point window_size_cell;
    point window_pos_pixel;
    point window_size_pixel;
};
window_dimensions get_window_dimensions( const catacurses::window &win );
// Get dimensional info of an imaginary normal catacurses::window with the given
// position and size. Unlike real catacurses::window, size can be zero.
window_dimensions get_window_dimensions( const point &pos, const point &size );

const SDL_Renderer_Ptr &get_sdl_renderer();

#endif // TILES

// 非 TILES 端（无 SDL/立绘）：反查辅助提供安全空实现，调用方无需 #if 分支。
#if !defined( TILES )
inline std::vector<std::string> get_character_expression_labels( const std::string & )
{
    return {};
}
inline int find_character_expression_slot_by_label( const std::string &, const std::string & )
{
    return -1;
}
inline void clear_character_expression_cache() {}
inline void draw_proactive_toast() {}
inline void clear_proactive_toast_texture_cache() {}
#endif

// Text level, valid only for a point relative to the window, not a point in overall space.
bool window_contains_point_relative( const catacurses::window &win, const point &p );
#endif // CATA_SRC_SDLTILES_H

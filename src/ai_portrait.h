#pragma once
#ifndef CATA_SRC_AI_PORTRAIT_H
#define CATA_SRC_AI_PORTRAIT_H

#include <map>
#include <string>
#include <vector>

struct SDL_Texture;
class npc;
class dialogue_window;

#if defined(TILES)
#include "sdl_geometry.h"
#include "sdl_wrappers.h"

class Font;
#endif

// ===== NPC 立绘 / 多表情 / 主动发言提示条（AI 子系统 UI 层）=====
// 本文件是 ai_portrait.cpp 与其它 AI 模块（ai_hooks、ai_proactive）之间的契约。
// 元数据类接口在 TILES 与非 TILES 下都有实现（非 TILES 返回空/默认值）；
// 涉及 SDL_Texture 的接口仅在 TILES 下声明。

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

// 该角色可用的表情编号列表（升序）。无表情包时返回空。
std::vector<int> get_character_expression_slots( const std::string &name );
// 读取角色表情包的 manifest（可选，不存在时返回空结构）。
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
// 按 NPC 实时状态从 manifest 规则中选出匹配的槽号；无匹配返回 -1。
int match_expression_rule( const expression_manifest &manifest, const npc &who );
// 按士气档位从文件名末尾的情绪词选图，同档多张随机；无匹配返回 -1。
// 依赖 morale_word（ai_context.h），-9~9 归「常态」、10 号跨档由文件名情绪词决定。
int match_expression_morale( const std::string &name, const npc &who );
// 获取 NPC 动态立绘的保存路径（世界存档 image/npc/<id>.png）；无活动世界返回空串。
std::string get_npc_dynamic_picture_path( int npc_id );

// ---- 立绘表情驱动（AI 情绪标签）----
// 表情提示词段落：仅当驱动模式=1 且该角色有可用标签时注入静态 system 末尾（保持字节稳定命中缓存）。
std::string ai_expression_prompt_section( const std::string &portrait_key );
// 记录一次 AI 实际落点表情：仅当驱动模式=1 且 label 能命中该角色真实表情槽时写入 who.ai；
// 标签规范化为 manifest/文件名对应标签，context_hint 压成单行并限长。自由对话在回复成功写入
// 历史后调用；主动发言在 save_identity 与 NPC 有效性校验通过后调用。
void ai_record_expression_choice( npc &who, const std::string &label,
                                  const std::string &context_hint );
// 生成「近期表情记录」动态提示词段（无数据/模式关闭/注入条数=0/非 TILES 返回空串）。
// 只读 npc.ai，过滤 turn 晚于当前回合（时间倒流）以及当前立绘包已不存在的标签。
std::string ai_expression_history_section( const npc &who );
// 角标拼装：受选项控制；source 取 "AI" / "手动" / "士气"。
std::string format_expression_badge( const std::string &label, const std::string &source );
// 刷新侧栏士气：显示 morale_word 档位描述与颜色；who == nullptr 时清空。
void update_dialogue_expression_mood( dialogue_window &d_win, const npc *who );
// 按标签切图：命中且槽号变化时取新纹理交给当前对话会话（会话句柄独占销毁），并即时重绘。
// 返回是否实际切了图；未命中/非 TILES 返回 false。
bool ai_apply_expression_image( dialogue_window &d_win, const std::string &portrait_key,
                                const std::string &label, int &last_applied_slot,
                                const npc *who = nullptr );

#if defined(TILES)
// 立绘加载（移植自 Breeze）
SDL_Texture *get_character_picture( std::string &name );
// 多表情立绘：按角色名目录下的编号取图，slot 为 -1 表示取默认槽。
// 没有表情包或该编号不存在时返回 nullptr，调用方负责降级到 get_character_picture。
SDL_Texture *get_character_expression( const std::string &name, int slot = -1 );
// 从世界存档的 image/npc 目录获取 NPC 动态立绘
SDL_Texture *get_npc_dynamic_picture( int npc_id );
// 主动发言提示条：末层覆盖绘制（参数由 sdltiles.cpp 传入其文件内静态资源）+
// 独立纹理缓存清理（退出/切分辨率时调用）。
void ai_portrait_draw_toast( const SDL_Renderer_Ptr &renderer,
                             const GeometryRenderer_Ptr &geometry, Font *f,
                             int window_width, int window_height, int scaling_factor );
void clear_proactive_toast_texture_cache();
#endif

// 单场对话的立绘纹理所有权句柄（RAII）：
// 本句柄独占底图与临时表情图，析构时统一销毁；dialogue_window 只保存非拥有指针。
// 同一时刻至多一个活动会话（对话界面单线程）。
class ai_portrait_session
{
    public:
        ai_portrait_session();
        ~ai_portrait_session();
        ai_portrait_session( const ai_portrait_session & ) = delete;
        ai_portrait_session &operator=( const ai_portrait_session & ) = delete;

        // 接管 tex 所有权并设为对话窗底图（先销毁旧底图与旧临时图）
        void set_base_image( dialogue_window &d_win, SDL_Texture *tex );
        // 接管 tex 所有权作为临时表情图（先销毁上一张临时图）
        void set_temporary_image( dialogue_window &d_win, SDL_Texture *tex );
        // 销毁当前临时表情图并恢复底图显示
        void reset_temporary_image( dialogue_window &d_win );
        // 销毁本句柄持有的全部纹理并清空对话窗指针（d_win 可为空）
        void release_all( dialogue_window *d_win = nullptr );

    private:
        SDL_Texture *base_image = nullptr;
        SDL_Texture *temporary_image = nullptr;
};

// 当前活动对话会话切换临时表情图（接管 tex 所有权）；无活动会话或非 TILES 返回 false。
bool ai_portrait_set_temporary_image( dialogue_window &d_win, SDL_Texture *tex );

#endif // CATA_SRC_AI_PORTRAIT_H

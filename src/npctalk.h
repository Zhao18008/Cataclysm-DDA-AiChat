#pragma once
#ifndef CATA_SRC_NPCTALK_H
#define CATA_SRC_NPCTALK_H

#include <functional>
#include <string>
#include <vector>

#include "type_id.h"

class Character;
class item;
class json_talk_topic;
class npc;
class time_duration;

namespace talk_function
{

struct teach_domain {
    skill_id skill;
    matype_id style;
    spell_id spell;
    proficiency_id prof;
};

void nothing( npc & );
void assign_mission( npc & );
void mission_success( npc & );
void mission_failure( npc & );
void clear_mission( npc & );
void mission_reward( npc & );
void mission_favor( npc & );
void give_equipment( npc & );
void give_equipment_allowance( npc &p, int allowance );
void lesser_give_aid( npc & );
void lesser_give_all_aid( npc & );
void give_aid( npc & );
void give_all_aid( npc & );
void buy_horse( npc & );
void buy_cow( npc & );
void buy_chicken( npc & );
void bionic_install( npc & );
void bionic_install_allies( npc & );
void bionic_remove( npc & );
void bionic_remove_allies( npc & );
void dismount( npc & );
void find_mount( npc & );

void barber_beard( npc & );
void barber_hair( npc & );
void buy_haircut( npc & );
void buy_shave( npc & );
void morale_chat_activity( npc & );
void start_trade( npc & );
void sort_loot( npc & );
void do_construction( npc & );
void do_mining( npc & );
void do_mopping( npc & );
void do_read( npc & );
void do_eread( npc & );
void do_read_repeatedly( npc & );
void do_chop_plank( npc & );
void do_vehicle_deconstruct( npc & );
void do_vehicle_repair( npc & );
void do_chop_trees( npc & );
void do_fishing( npc & );
void do_farming( npc & );
void do_butcher( npc & );
void revert_activity( npc & );
void goto_location( npc & );
void assign_base( npc & );
void assign_guard( npc & );
void assign_camp( npc & );
void abandon_camp( npc & );
void stop_guard( npc & );
void end_conversation( npc & );
void insult_combat( npc & );
void reveal_stats( npc & );
void drop_items_in_place( npc &p );
void follow( npc & );                // p becomes a member of your_followers
void follow_only( npc & );           // p starts following you
void deny_follow( npc & );           // p gets "asked_to_follow"
void deny_lead( npc & );             // p gets "asked_to_lead"
void deny_equipment( npc & );        // p gets "asked_for_item"
void deny_train( npc & );            // p gets "asked_to_train"
void deny_personal_info( npc & );    // p gets "asked_personal_info"
void hostile( npc & );               // p turns hostile to u
void flee( npc & );
void leave( npc & );                 // p becomes indifferent
void stop_following( npc & );
void stranger_neutral( npc & );      // p is now neutral towards you

bool drop_stolen_item( item &cur_item, npc &p );

void start_mugging( npc & );
void player_leaving( npc & );

void remove_stolen_status( npc & );

void drop_weapon( npc & );
void player_weapon_away( npc & );
void player_weapon_drop( npc & );
void drop_stolen_item( npc & );

void lead_to_safety( npc & );
void start_training( npc & );
void start_training_npc( npc & );
void start_training_seminar( npc &p );
void start_training_gen( Character &teacher, std::vector<Character *> &students, teach_domain &d );

// used for NPC camps
void distribute_food_auto( npc &p );

void wake_up( npc & );
void copy_npc_rules( npc &p );
void set_npc_pickup( npc &p );
void npc_thankful( npc &p );
void clear_overrides( npc &p );
void pick_style( npc &p );
void do_craft( npc & );
void do_disassembly( npc &p );
void edit_ai_prompt( npc &p );
void edit_ai_prompt_for_image( npc &p );
void edit_free_chat_prompt( npc &p );
void edit_proactive_prompt( npc &p );
} // namespace talk_function

time_duration calc_skill_training_time_char( const Character &teacher, const Character &student,
        const skill_id &skill );
int calc_skill_training_cost_char( const Character &teacher, const Character &student,
                                   const skill_id &skill );
time_duration calc_proficiency_training_time( const Character &teacher, const Character &student,
        const proficiency_id &proficiency );
int calc_proficiency_training_cost( const Character &teacher, const Character &student,
                                    const proficiency_id &proficiency );
time_duration calc_ma_style_training_time( const Character &teacher, const Character &student,
        const matype_id &id );
int calc_ma_style_training_cost( const Character &teacher, const Character &student,
                                 const matype_id &id );
time_duration calc_spell_training_time( const Character &teacher, const Character &student,
                                        const spell_id &id );
int calc_spell_training_cost( const Character &teacher, const Character &student,
                              const spell_id &id );

const json_talk_topic *get_talk_topic( const std::string &id );

std::vector<std::string> get_all_talk_topic_ids();

std::vector<int> npcs_select_menu( const std::vector<Character *> &npc_list,
                                   const std::string &prompt,
                                   const std::function<bool( const Character * )> &exclude_func );

// ===== AI 模块共享辅助（npctalk.cpp 导出，ai_proactive.cpp 复用）=====
namespace network
{
struct RequestConfig;
}

// 当前存档标识（世界路径 + 角色存档名）与校验
std::string ai_current_save_identity();
bool ai_save_identity_matches( const std::string &id );
// 思考模式三档映射到 RequestConfig
// effort: 0 不发送 / 1 低 / 2 中 / 3 高；仅 mode=1/2（未显式关闭思考）时生效
void ai_apply_thinking_mode( network::RequestConfig &cfg, int mode, int effort = 0 );
// AI 调试日志路径（进程内复用同一文件）
const std::string &ai_chat_log_path();
// 剥离 <think>...</think> 残片
std::string ai_strip_think_tags( const std::string &raw );
// UTF-8 字符数（按首字节计数）
int ai_utf8_char_count( const std::string &s );
// 请求耗时排版
std::string ai_elapsed_text( long long elapsed_ms );
// 记忆文件路径（u8string 快照用）
std::string ai_memory_file_u8( npc &who );
// 默认润色模板原文（用于区分是否玩家自定义人设）
const std::string &ai_default_polish_prompt();
// 主动发言独立 Token 统计累加（key = NPC ID）
void ai_proactive_accumulate( int npc_id, int prompt, int completion );
// 复用摘要文件路径与解析，取 unresolved: 段下的 topic= 条目（纯值）
std::vector<std::string> ai_proactive_unresolved_topics( npc &who );

#endif // CATA_SRC_NPCTALK_H

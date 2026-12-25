#include "ai_npc_state.h"

#include <cstdint>
#include <ctime>
#include <fstream>

#include "ai_util.h"
#include "json.h"

void ai_npc_state::deserialize( const JsonObject &data )
{
    // AI 对话相关字段（移植自 Breeze）
    data.read( "portrait_id", portrait_id );
    // 老存档缺该字段时 data.read 返回 false，portrait_slot 保持初始化值 -1
    data.read( "portrait_slot", portrait_slot );
    data.read( "ai_prompt", ai_prompt );
    data.read( "ai_free_chat_prompt", ai_free_chat_prompt );
    data.read( "ai_proactive_prompt", ai_proactive_prompt );
    data.read( "ai_chat_history", ai_chat_history );
    data.read( "ai_chat_slots", ai_chat_slots );
    {
        std::uint64_t cursor_u = static_cast<std::uint64_t>( ai_chat_cursor );
        data.read( "ai_chat_cursor", cursor_u );
        ai_chat_cursor = static_cast<std::size_t>( cursor_u );
    }
    data.read( "ai_last_pain", ai_last_pain );
    data.read( "ai_last_hp", ai_last_hp );
    data.read( "ai_last_wounded_parts", ai_last_wounded_parts );
    data.read( "ai_last_weather", ai_last_weather );
    data.read( "ai_last_temp", ai_last_temp );
    data.read( "ai_last_region", ai_last_region );
    data.read( "ai_last_town", ai_last_town );
    data.read( "ai_last_worn", ai_last_worn );
    data.read( "ai_last_player_worn", ai_last_player_worn );
    data.read( "ai_last_player_pain", ai_last_player_pain );
    data.read( "ai_last_player_hp", ai_last_player_hp );
    data.read( "ai_last_player_wounded_parts", ai_last_player_wounded_parts );
    data.read( "ai_last_talk_turn", ai_last_talk_turn );
    data.read( "ai_last_scene_turn", ai_last_scene_turn );
    // 先清空再读：旧档缺 ai_expression_history 键（或复用实例反序列化）时绝不残留旧快照数据
    ai_expression_history.clear();
    if( data.has_array( "ai_expression_history" ) ) {
        for( JsonObject jo : data.get_array( "ai_expression_history" ) ) {
            ai_expression_entry e;
            jo.read( "turn", e.turn );
            jo.read( "label", e.label );
            jo.read( "context", e.context );
            if( !e.label.empty() && e.turn >= 0 ) {
                ai_expression_history.push_back( std::move( e ) );
            }
        }
        if( ai_expression_history.size() > AI_EXPRESSION_HISTORY_STORE_MAX ) {
            ai_expression_history.erase(
                ai_expression_history.begin(),
                ai_expression_history.begin() +
                ( ai_expression_history.size() - AI_EXPRESSION_HISTORY_STORE_MAX ) );
        }
    }
    std::string npc_name;
    data.read( "name", npc_name );
    // 调试标识：读档时若有 NPC 恢复了对话历史，写入 AI 日志，便于确认跨存档持久化生效
    if( !ai_chat_history.empty() ) {
        std::ofstream log( ai_chat_log_path(), std::ios::app );
        if( log.is_open() ) {
            const std::time_t now_tt = std::time( nullptr );
            std::tm now_tm{};
            localtime_s( &now_tm, &now_tt );
            char now_buf[32];
            std::strftime( now_buf, sizeof( now_buf ), "%Y-%m-%d %H:%M:%S", &now_tm );
            log << "[读档] " << now_buf << " " << npc_name
                << " 恢复对话历史 " << ai_chat_history.size() << " 条\n";
        }
    }
    data.read( "ai_prompt_for_image", ai_prompt_for_image );
    data.read( "BUILT_ai_prompt_for_image", BUILT_ai_prompt_for_image );
    data.read( "ai_prompt_from_npc_json", ai_prompt_from_npc_json );
    data.read( "ai_prompt_for_image_from_npc_json", ai_prompt_for_image_from_npc_json );
    data.read( "ai_prompt_from_class_json", ai_prompt_from_class_json );
    data.read( "ai_prompt_for_image_from_class_json", ai_prompt_for_image_from_class_json );
}

void ai_npc_state::serialize( JsonOut &json ) const
{
    json.member( "portrait_id", portrait_id );
    json.member( "portrait_slot", portrait_slot );
    json.member( "ai_prompt", ai_prompt );
    json.member( "ai_free_chat_prompt", ai_free_chat_prompt );
    json.member( "ai_proactive_prompt", ai_proactive_prompt );
    json.member( "ai_prompt_for_image", ai_prompt_for_image );
    json.member( "BUILT_ai_prompt_for_image", BUILT_ai_prompt_for_image );
    json.member( "ai_prompt_from_npc_json", ai_prompt_from_npc_json );
    json.member( "ai_prompt_for_image_from_npc_json", ai_prompt_for_image_from_npc_json );
    json.member( "ai_prompt_from_class_json", ai_prompt_from_class_json );
    json.member( "ai_prompt_for_image_from_class_json", ai_prompt_for_image_from_class_json );
    if( !ai_chat_history.empty() ) {
        json.member( "ai_chat_history", ai_chat_history ); // 自由对话历史
    }
    if( !ai_chat_slots.empty() ) {
        json.member( "ai_chat_slots", ai_chat_slots );
    }
    json.member( "ai_chat_cursor", static_cast<std::uint64_t>( ai_chat_cursor ) );
    json.member( "ai_last_pain", ai_last_pain );
    json.member( "ai_last_hp", ai_last_hp );
    json.member( "ai_last_wounded_parts", ai_last_wounded_parts );
    json.member( "ai_last_weather", ai_last_weather );
    json.member( "ai_last_temp", ai_last_temp );
    json.member( "ai_last_region", ai_last_region );
    json.member( "ai_last_town", ai_last_town );
    json.member( "ai_last_worn", ai_last_worn );
    json.member( "ai_last_player_worn", ai_last_player_worn );
    json.member( "ai_last_player_pain", ai_last_player_pain );
    json.member( "ai_last_player_hp", ai_last_player_hp );
    json.member( "ai_last_player_wounded_parts", ai_last_player_wounded_parts );
    json.member( "ai_last_talk_turn", ai_last_talk_turn );
    json.member( "ai_last_scene_turn", ai_last_scene_turn );
    if( !ai_expression_history.empty() ) {
        json.member( "ai_expression_history" );
        json.start_array();
        for( const ai_expression_entry &e : ai_expression_history ) {
            json.start_object();
            json.member( "turn", e.turn );
            json.member( "label", e.label );
            json.member( "context", e.context );
            json.end_object();
        }
        json.end_array();
    }
}

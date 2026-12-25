#pragma once
#ifndef CATA_SRC_AI_NPC_STATE_H
#define CATA_SRC_AI_NPC_STATE_H

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

class JsonObject;
class JsonOut;

// ===== NPC 的 AI / 立绘状态聚合（28 个字段）=====
// 轻量头：只依赖 STL，不 include 官方头，保证 npc 移动构造/赋值仍为默认。
// JSON 键名与原散字段完全一致（兼容红线）。
struct ai_npc_state
{
    std::string portrait_id;
    int portrait_slot = -1;
    std::string ai_prompt;
    std::string ai_free_chat_prompt;
    std::string ai_proactive_prompt;
    std::string ai_prompt_for_image;
    std::string BUILT_ai_prompt_for_image;
    std::string ai_prompt_from_npc_json;
    std::string ai_prompt_from_class_json;
    std::string ai_prompt_for_image_from_npc_json;
    std::string ai_prompt_for_image_from_class_json;
    std::vector<std::pair<std::string, std::string>> ai_chat_history;
    std::string ai_chat_slots;
    std::size_t ai_chat_cursor = 0;
    int ai_last_pain = -1;
    int ai_last_hp = -1;
    int ai_last_wounded_parts = -1;
    std::string ai_last_weather;
    std::string ai_last_temp;
    std::string ai_last_region;
    std::string ai_last_town;
    std::string ai_last_worn;
    std::string ai_last_player_worn;
    int ai_last_player_pain = -1;
    int ai_last_player_hp = -1;
    int ai_last_player_wounded_parts = -1;
    int ai_last_talk_turn = -1;
    int ai_last_scene_turn = -1;

    // 读取 AI 相关存档键；缺键保留当前字段值（data.read 语义）。
    void deserialize( const JsonObject &data );
    // 写出 AI 相关存档键（ai_chat_history / ai_chat_slots 非空才写，其余无条件写）。
    void serialize( JsonOut &json ) const;
};

#endif // CATA_SRC_AI_NPC_STATE_H

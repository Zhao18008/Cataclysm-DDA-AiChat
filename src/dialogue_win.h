#pragma once
#ifndef CATA_SRC_DIALOGUE_WIN_H
#define CATA_SRC_DIALOGUE_WIN_H

#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include "color.h"
#include "cursesdef.h"
#include "output.h"

struct SDL_Texture;

class input_context;
class ui_adaptor;

struct talk_data {
    nc_color color;
    std::string hotkey_desc;
    std::string text;
    multiline_list_entry get_entry() const;
};

/**
 * NPC conversation dialogue window.
 */
class dialogue_window
{
    public:
        dialogue_window();
        void resize( ui_adaptor &ui );
        void draw( const std::string &npc_name );

        void handle_scrolling( std::string &action, input_context &ctxt );

        /** Adds a message to the conversation history. */
        void add_to_history( const std::string &text );
        /** Adds a message to the conversation history for a given speaker. */
        void add_to_history( const std::string &text, const std::string &speaker_name,
                             nc_color speaker_color );
        /** Adds a message to the conversation history with a specific color (no speaker line). */
        void add_to_history( const std::string &text, nc_color color );
        /** Adds a separator to the conversation history. */
        void add_history_separator();

        void set_responses( const std::vector<talk_data> &responses );

        void set_up_scrolling( input_context &ctxt ) const;

        /** sets debug info to draw for a response */
        void set_responses_debug( const std::vector<std::string> &responses );

        /** Unhighlights all messages. */
        void clear_history_highlights();
        bool is_computer = false;
        bool is_not_conversation = false;
        bool show_dynamic_line_conditionals = true;
        bool show_dynamic_line_effects = true;
        bool show_response_conditionals = true;
        bool show_response_effects = true;
        //copy of dialogue::show_all_responses
        bool show_all_responses = false;
        int sel_response = 0;
        std::string debug_topic_name;

        // 立绘/角色侧栏（移植自 Breeze）
        // 纹理所有权归 ai_portrait_session：dialogue_window 只保存非拥有指针，不销毁任何纹理。
        void set_image( SDL_Texture *image );
        void set_temporary_image( SDL_Texture *image );
        void reset_temporary_image();
        void set_affection_score( int score );
        // 侧栏「心情:...」紧凑情绪状态行（空串 = 不显示），只缓存字符串不做文件 IO
        void set_ai_emotion_line( const std::string &text, nc_color color = c_light_gray );
        // 当前表情显示名；非空时立绘窗口显示标签，并在动作列表加 C 切换提示。
        void set_expression_label( const std::string &label );
        // 当前士气档位描述（如「当前:感到不快(35)」），显示在立绘窗口边框顶行右侧。
        // color 为整行文字色（正向绿 / 中间灰 / 负向红），默认灰保持旧调用兼容。
        void set_expression_mood( const std::string &mood, nc_color color = c_light_gray );
        bool has_character_sidebar() const {
            return sidebar_enabled;
        }
        /** Main dialogue window, for positioning auxiliary popups. */
        catacurses::window get_main_window() const {
            return d_win;
        }

    private:
        catacurses::window d_win;
        catacurses::window history_win;
        catacurses::window resp_win;
        catacurses::window portrait_win;

        struct history_message {
            inline history_message( nc_color c, const std::string &t ) : color( c ), text( t ) {}

            nc_color color; // Text color when highlighted
            std::string text;
        };

        // 非拥有指针：由 ai_portrait_session 拥有并销毁
        SDL_Texture *image = nullptr;
        SDL_Texture *base_image = nullptr;

        bool sidebar_enabled = false;
        int sidebar_width = 0;
        int image_tex_w = 0;
        int image_tex_h = 0;
        int content_left = 0;
        int content_width = 0;
        int response_width = 0;
        int portrait_height_cells = 0;
        int separator_y = 0;
        int affection_score_value = 0;
        bool has_affection_score = false;
        std::string ai_emotion_line;
        nc_color ai_emotion_line_color = c_light_gray;
        std::string expression_label; // 当前表情名，空 = 无表情包
        std::string expression_mood;  // 当前士气档位描述，空 = 不显示
        nc_color expression_mood_color = c_light_gray; // 档位描述整行颜色
        int portrait_inner_x = 0;
        int portrait_inner_y = 0;
        int portrait_inner_w = 0;
        int portrait_inner_h = 0;

        void update_image_aspect( SDL_Texture *tex );
        bool wants_character_sidebar() const;
        void draw_character_sidebar( const std::string &npc_name );
        void draw_static_portrait() const;

        /**
         * This contains the exchanged words, it is basically like the global message log.
         *
         * Each responses of the player character and the NPC are added as are information about
         * what each of them does (e.g. the npc drops their weapon).
         * This will be displayed in the dialog window and should already be translated.
         */
        std::vector<history_message> history;
        std::unique_ptr<scrolling_text_view> history_view;
        bool update_history_view = true;
        /** Number of history messages to highlight. */
        int num_lines_highlighted = 0;
        /** Stored responses (hotkey, lines) */
        std::vector<std::tuple<std::string, std::vector<std::string>>> folded_txt;
        std::vector<int> folded_heights;
        std::unique_ptr<multiline_list> responses_list;
        std::vector<std::string> responses_debug;

        nc_color default_color() const;
        void print_header( const std::string &name ) const;
};

// 等待网络请求时的临时状态提示（不进入对话历史），定义在 dialogue_win.cpp。
void dialogue_window_set_wait_status( const std::string &text );
#endif // CATA_SRC_DIALOGUE_WIN_H

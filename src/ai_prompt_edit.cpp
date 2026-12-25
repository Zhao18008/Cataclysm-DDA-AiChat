#include "ai_internal.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "ai_portrait.h"
#include "ai_proactive.h"
#include "ai_util.h"
#include "catacharset.h"
#include "cursesdef.h"
#include "dialogue.h"
#include "input.h"
#include "input_context.h"
#include "npc.h"
#include "npctalk.h"
#include "output.h"
#include "point.h"
#include "string_editor_window.h"
#include "translations.h"
#include "ui_manager.h"
#include "uilist.h"
#include "wcwidth.h"

// ===== AI 提示词编辑器（talk_function::edit_*_prompt，从 npctalk.cpp 迁出）=====


static std::pair<point, point> ai_prompt_window_position()
{
    return {
        point( TERMX / 4, TERMY / 4 ),
        point( TERMX / 2, TERMY / 2 )
    };
}

void talk_function::edit_ai_prompt(npc& n) {
    if (n.ai.ai_prompt.empty()) {
        // 按照优先级初始化 ai_prompt
        if (!n.ai.ai_prompt_from_npc_json.empty()) {
            n.ai.ai_prompt = n.ai.ai_prompt_from_npc_json;
        } else if (!n.ai.ai_prompt_from_class_json.empty()) {
            n.ai.ai_prompt = n.ai.ai_prompt_from_class_json;
        } else {
            n.ai.ai_prompt = basic_prompt;
        }
    }
    std::string old_text = n.ai.ai_prompt;
    std::string new_text = old_text;
    while (true) {
        catacurses::window w_editor_border;
        catacurses::window w_editor;
        ui_adaptor editor_ui;
        
        auto create_editor_window = [&]() {
            const std::pair<point, point> beg_and_max = ai_prompt_window_position();
            const point &beg = beg_and_max.first;
            const point &max = beg_and_max.second;
            
            w_editor_border = catacurses::newwin(max.y + 4, max.x + 4, beg + point(-2, -2));
            w_editor = catacurses::newwin(max.y, max.x, beg);
            return w_editor;
        };
        
        editor_ui.on_screen_resize([&](ui_adaptor& ui) {
            create_editor_window();
            ui.position_from_window(w_editor_border);
        });
        editor_ui.mark_resize();
        editor_ui.on_redraw([&](const ui_adaptor&) {
            werase(w_editor_border);
            draw_border(w_editor_border);
            center_print(w_editor_border, 0, c_light_gray, _("编辑AI提示词【文本】"));
            wnoutrefresh(w_editor_border);
        });
        
        string_editor_window ed(create_editor_window, new_text);
        const std::pair<bool, std::string> result = ed.query_string();
        new_text = result.second;
        
        
        if (!result.first) {
            editor_ui.reset();

            uilist menu;
            int option_index = 0;
            menu.text = old_text != new_text ? "保存修改？" : "没有修改提示词。";
            menu.addentry(0, true, 'p', "预览");
            if (old_text != new_text) {
                menu.addentry(1, true, 's', "保存并退出");
            }
            // 添加重置选项
            menu.addentry(3, true, 'r', "重置为默认值");
            menu.addentry(2, true, 'q', "退出");
            menu.query();

            if (menu.ret == 1) {
                n.ai.ai_prompt = new_text;
                return;
            }
            else if (menu.ret == 2) {
                return;
            }
            else if (menu.ret == 3) {
                // 按照优先级重置为默认值
                if (!n.ai.ai_prompt_from_npc_json.empty()) {
                    new_text = n.ai.ai_prompt_from_npc_json;
                } else if (!n.ai.ai_prompt_from_class_json.empty()) {
                    new_text = n.ai.ai_prompt_from_class_json;
                } else {
                    new_text = basic_prompt;
                }
                old_text = new_text;
                continue;
            }
            
            catacurses::window w_preview;
            catacurses::window w_border;
            
            ui_adaptor ui;
            int scroll_pos = 0;
            
            auto create_folded_text = [](const std::string& str, int width) -> std::vector<std::string> {
                std::vector<std::string> lines;
                std::string current_line;
                int current_width = 0;
                
                const char* src = str.c_str();
                int bytes = str.length();
                
                while (bytes > 0) {
                    const uint32_t uc = UTF8_getch(&src, &bytes);
                    const int cw = uc == '\n' ? 0 : std::max(0, mk_wcwidth(uc));
                    
                    if (uc == '\n') {
                        lines.push_back(current_line);
                        current_line.clear();
                        current_width = 0;
                    } else if (current_width + cw > width && !current_line.empty()) {
                        lines.push_back(current_line);
                        current_line = utf32_to_utf8(uc);
                        current_width = cw;
                    } else {
                        current_line += utf32_to_utf8(uc);
                        current_width += cw;
                    }
                }
                if (!current_line.empty()) {
                    lines.push_back(current_line);
                }
                
                return lines;
            };
            
            ui.on_screen_resize([&](ui_adaptor& ui) {
                const std::pair<point, point> beg_and_max = ai_prompt_window_position();
                const point &beg = beg_and_max.first;
                const point &max = beg_and_max.second;
                
                w_preview = catacurses::newwin(max.y, max.x, beg);
                w_border = catacurses::newwin(max.y + 4, max.x + 4, beg + point(-2, -2));
                
                ui.position_from_window(w_border);
            });
            
            ui.mark_resize();
            
            std::vector<std::string> preview_lines;
            int preview_height;
            
            ui.on_redraw([&](const ui_adaptor&) {
                werase(w_border);
                werase(w_preview);
                
                draw_border(w_border);
                center_print(w_border, 0, c_light_green, _("预览 - 上/下方向键滚动，其他键返回"));
                
                const int preview_width = getmaxx(w_preview);
                preview_height = getmaxy(w_preview);
                
                // Draw preview content
                std::string preview_text = fill_prompt(new_text,n);
                preview_lines = create_folded_text(preview_text, preview_width - 2);
                
                const int max_scroll = std::max(0, static_cast<int>(preview_lines.size()) - preview_height);
                if (scroll_pos > max_scroll) {
                    scroll_pos = max_scroll;
                }
                if (scroll_pos < 0) {
                    scroll_pos = 0;
                }
                
                const int end_line = std::min(scroll_pos + preview_height, static_cast<int>(preview_lines.size()));
                for (int i = scroll_pos; i < end_line; i++) {
                    const int y = i - scroll_pos;
                    mvwprintz(w_preview, point(1, y), c_white, "%s", preview_lines[i]);
                }
                
                // Draw scrollbar if needed
                if (static_cast<int>(preview_lines.size()) > preview_height) {
                    scrollbar()
                    .content_size(preview_lines.size())
                    .viewport_pos(scroll_pos)
                    .viewport_size(preview_height)
                    .apply(w_preview);
                }
                
                wnoutrefresh(w_border);
                wnoutrefresh(w_preview);
            });
            
            input_context ctxt("PREVIEW");
            ctxt.register_action("CONFIRM");
            ctxt.register_action("QUIT");
            ctxt.register_action("TEXT.UP");
            ctxt.register_action("TEXT.DOWN");
            ctxt.register_action("TEXT.PAGE_UP");
            ctxt.register_action("TEXT.PAGE_DOWN");
            ctxt.register_action("TEXT.HOME");
            ctxt.register_action("TEXT.END");
            ctxt.register_action("ANY_INPUT");
            
            while (true) {
                ui_manager::redraw();
                const std::string action = ctxt.handle_input();
                
                if (action == "TEXT.UP") {
                    scroll_pos = std::max(0, scroll_pos - 1);
                } else if (action == "TEXT.DOWN") {
                    scroll_pos = std::min(scroll_pos + 1, std::max(0, static_cast<int>(preview_lines.size()) - preview_height));
                } else if (action == "TEXT.PAGE_UP") {
                    scroll_pos = std::max(0, scroll_pos - preview_height);
                } else if (action == "TEXT.PAGE_DOWN") {
                    const int max_scroll = std::max(0, static_cast<int>(preview_lines.size()) - preview_height);
                    scroll_pos = std::min(scroll_pos + preview_height, max_scroll);
                } else if (action == "TEXT.HOME") {
                    scroll_pos = 0;
                } else if (action == "TEXT.END") {
                    scroll_pos = std::max(0, static_cast<int>(preview_lines.size()) - preview_height);
                } else {
                    break;
                }
            }
            continue;
        }
        
        if (result.first) {
            return;
        }
    }
}

void talk_function::edit_free_chat_prompt(npc& n) {
    std::string old_text = n.ai.ai_free_chat_prompt;
    std::string new_text = old_text;
    while (true) {
        catacurses::window w_editor_border;
        catacurses::window w_editor;
        ui_adaptor editor_ui;

        auto create_editor_window = [&]() {
            const std::pair<point, point> beg_and_max = ai_prompt_window_position();
            const point &beg = beg_and_max.first;
            const point &max = beg_and_max.second;

            w_editor_border = catacurses::newwin(max.y + 4, max.x + 4, beg + point(-2, -2));
            w_editor = catacurses::newwin(max.y, max.x, beg);
            return w_editor;
        };

        editor_ui.on_screen_resize([&](ui_adaptor& ui) {
            create_editor_window();
            ui.position_from_window(w_editor_border);
        });
        editor_ui.mark_resize();
        editor_ui.on_redraw([&](const ui_adaptor&) {
            werase(w_editor_border);
            draw_border(w_editor_border);
            center_print(w_editor_border, 0, c_light_gray, _("编辑自由对话提示词"));
            wnoutrefresh(w_editor_border);
        });

        string_editor_window ed(create_editor_window, new_text);
        const std::pair<bool, std::string> result = ed.query_string();
        new_text = result.second;

        if (!result.first) {
            editor_ui.reset();

            uilist menu;
            menu.text = old_text != new_text ? "保存修改？" : "没有修改提示词。";
            if (old_text != new_text) {
                menu.addentry(1, true, 's', "保存并退出");
            }
            menu.addentry(3, true, 'r', "清空（使用默认规则）");
            menu.addentry(2, true, 'q', "退出");
            menu.query();

            if (menu.ret == 1) {
                n.ai.ai_free_chat_prompt = new_text;
                return;
            }
            else if (menu.ret == 3) {
                n.ai.ai_free_chat_prompt = "";
                return;
            }
            return;
        }
        return;
    }
}

void talk_function::edit_proactive_prompt(npc& n) {
    std::string old_text = n.ai.ai_proactive_prompt;
    // 空则用内置默认规则作初值，玩家可直接看到并修改默认规则
    std::string new_text = old_text.empty() ? ai_default_proactive_prompt() : old_text;
    while (true) {
        catacurses::window w_editor_border;
        catacurses::window w_editor;
        ui_adaptor editor_ui;

        auto create_editor_window = [&]() {
            const std::pair<point, point> beg_and_max = ai_prompt_window_position();
            const point &beg = beg_and_max.first;
            const point &max = beg_and_max.second;

            w_editor_border = catacurses::newwin(max.y + 4, max.x + 4, beg + point(-2, -2));
            w_editor = catacurses::newwin(max.y, max.x, beg);
            return w_editor;
        };

        editor_ui.on_screen_resize([&](ui_adaptor& ui) {
            create_editor_window();
            ui.position_from_window(w_editor_border);
        });
        editor_ui.mark_resize();
        editor_ui.on_redraw([&](const ui_adaptor&) {
            werase(w_editor_border);
            draw_border(w_editor_border);
            center_print(w_editor_border, 0, c_light_gray, _("编辑主动发言提示词"));
            wnoutrefresh(w_editor_border);
        });

        string_editor_window ed(create_editor_window, new_text);
        const std::pair<bool, std::string> result = ed.query_string();
        new_text = result.second;

        if (!result.first) {
            editor_ui.reset();

            uilist menu;
            menu.text = old_text != new_text ? "保存修改？" : "没有修改提示词。";
            if (old_text != new_text) {
                menu.addentry(1, true, 's', "保存并退出");
            }
            menu.addentry(3, true, 'r', "清空（使用内置默认规则）");
            menu.addentry(2, true, 'q', "退出");
            menu.query();

            if (menu.ret == 1) {
                n.ai.ai_proactive_prompt = new_text;
                return;
            }
            else if (menu.ret == 3) {
                n.ai.ai_proactive_prompt = "";
                return;
            }
            return;
        }
        return;
    }
}

void talk_function::edit_ai_prompt_for_image(npc& n) {
    if (n.ai.ai_prompt_for_image.empty()) {
        // 按照优先级初始化 ai_prompt_for_image
        if (!n.ai.ai_prompt_for_image_from_npc_json.empty()) {
            n.ai.ai_prompt_for_image = n.ai.ai_prompt_for_image_from_npc_json;
        }
        else if (!n.ai.ai_prompt_for_image_from_class_json.empty()) {
            n.ai.ai_prompt_for_image = n.ai.ai_prompt_for_image_from_class_json;
        }
        else {
            n.ai.ai_prompt_for_image = basic_prompt_for_image;
        }
    }
    std::string old_text = n.ai.ai_prompt_for_image;
    std::string new_text = old_text;
    while (true) {
        catacurses::window w_editor_border;
        catacurses::window w_editor;
        ui_adaptor editor_ui;

        auto create_editor_window = [&]() {
            const std::pair<point, point> beg_and_max = ai_prompt_window_position();
            const point& beg = beg_and_max.first;
            const point& max = beg_and_max.second;

            w_editor_border = catacurses::newwin(max.y + 4, max.x + 4, beg + point(-2, -2));
            w_editor = catacurses::newwin(max.y, max.x, beg);
            return w_editor;
            };

        editor_ui.on_screen_resize([&](ui_adaptor& ui) {
            create_editor_window();
            ui.position_from_window(w_editor_border);
            });
        editor_ui.mark_resize();
        editor_ui.on_redraw([&](const ui_adaptor&) {
            werase(w_editor_border);
            draw_border(w_editor_border);
            center_print(w_editor_border, 0, c_light_gray, _("编辑AI提示词【生图】"));
            wnoutrefresh(w_editor_border);
            });

        string_editor_window ed(create_editor_window, new_text);
        const std::pair<bool, std::string> result = ed.query_string();
        new_text = result.second;


        if (!result.first) {
            editor_ui.reset();

            uilist menu;
            int option_index = 0;
            menu.text = old_text != new_text ? "保存修改？" : "没有修改提示词。";
            menu.addentry(0, true, 'p', "预览");
            if (old_text != new_text) {
                menu.addentry(1, true, 's', "保存并退出");
            }
            // 添加重置选项
            menu.addentry(3, true, 'r', "重置为默认值");
            menu.addentry(2, true, 'q', "退出");
            menu.query();

            if (menu.ret == 1) {
                n.ai.ai_prompt_for_image = new_text;
                return;
            }
            else if (menu.ret == 2) {
                return;
            }
            else if (menu.ret == 3) {
                // 按照优先级重置为默认值
                if (!n.ai.ai_prompt_for_image_from_npc_json.empty()) {
                    new_text = n.ai.ai_prompt_for_image_from_npc_json;
                }
                else if (!n.ai.ai_prompt_for_image_from_class_json.empty()) {
                    new_text = n.ai.ai_prompt_for_image_from_class_json;
                }
                else {
                    new_text = basic_prompt_for_image;
                }
                old_text = new_text;
                continue;
            }

            catacurses::window w_preview;
            catacurses::window w_border;

            ui_adaptor ui;
            int scroll_pos = 0;

            auto create_folded_text = [](const std::string& str, int width) -> std::vector<std::string> {
                std::vector<std::string> lines;
                std::string current_line;
                int current_width = 0;

                const char* src = str.c_str();
                int bytes = str.length();

                while (bytes > 0) {
                    const uint32_t uc = UTF8_getch(&src, &bytes);
                    const int cw = uc == '\n' ? 0 : std::max(0, mk_wcwidth(uc));

                    if (uc == '\n') {
                        lines.push_back(current_line);
                        current_line.clear();
                        current_width = 0;
                    }
                    else if (current_width + cw > width && !current_line.empty()) {
                        lines.push_back(current_line);
                        current_line = utf32_to_utf8(uc);
                        current_width = cw;
                    }
                    else {
                        current_line += utf32_to_utf8(uc);
                        current_width += cw;
                    }
                }
                if (!current_line.empty()) {
                    lines.push_back(current_line);
                }

                return lines;
                };

            ui.on_screen_resize([&](ui_adaptor& ui) {
                const std::pair<point, point> beg_and_max = ai_prompt_window_position();
                const point& beg = beg_and_max.first;
                const point& max = beg_and_max.second;

                w_preview = catacurses::newwin(max.y, max.x, beg);
                w_border = catacurses::newwin(max.y + 4, max.x + 4, beg + point(-2, -2));

                ui.position_from_window(w_border);
                });

            ui.mark_resize();

            std::vector<std::string> preview_lines;
            int preview_height;

            ui.on_redraw([&](const ui_adaptor&) {
                werase(w_border);
                werase(w_preview);

                draw_border(w_border);
                center_print(w_border, 0, c_light_green, _("预览 - 上/下方向键滚动，其他键返回"));

                const int preview_width = getmaxx(w_preview);
                preview_height = getmaxy(w_preview);

                // Draw preview content
                std::string preview_text = fill_prompt(new_text, n,true);
                preview_lines = create_folded_text(preview_text, preview_width - 2);

                const int max_scroll = std::max(0, static_cast<int>(preview_lines.size()) - preview_height);
                if (scroll_pos > max_scroll) {
                    scroll_pos = max_scroll;
                }
                if (scroll_pos < 0) {
                    scroll_pos = 0;
                }

                const int end_line = std::min(scroll_pos + preview_height, static_cast<int>(preview_lines.size()));
                for (int i = scroll_pos; i < end_line; i++) {
                    const int y = i - scroll_pos;
                    mvwprintz(w_preview, point(1, y), c_white, "%s", preview_lines[i]);
                }

                // Draw scrollbar if needed
                if (static_cast<int>(preview_lines.size()) > preview_height) {
                    scrollbar()
                        .content_size(preview_lines.size())
                        .viewport_pos(scroll_pos)
                        .viewport_size(preview_height)
                        .apply(w_preview);
                }

                wnoutrefresh(w_border);
                wnoutrefresh(w_preview);
                });

            input_context ctxt("PREVIEW");
            ctxt.register_action("CONFIRM");
            ctxt.register_action("QUIT");
            ctxt.register_action("TEXT.UP");
            ctxt.register_action("TEXT.DOWN");
            ctxt.register_action("TEXT.PAGE_UP");
            ctxt.register_action("TEXT.PAGE_DOWN");
            ctxt.register_action("TEXT.HOME");
            ctxt.register_action("TEXT.END");
            ctxt.register_action("ANY_INPUT");

            while (true) {
                ui_manager::redraw();
                const std::string action = ctxt.handle_input();

                if (action == "TEXT.UP") {
                    scroll_pos = std::max(0, scroll_pos - 1);
                }
                else if (action == "TEXT.DOWN") {
                    scroll_pos = std::min(scroll_pos + 1, std::max(0, static_cast<int>(preview_lines.size()) - preview_height));
                }
                else if (action == "TEXT.PAGE_UP") {
                    scroll_pos = std::max(0, scroll_pos - preview_height);
                }
                else if (action == "TEXT.PAGE_DOWN") {
                    const int max_scroll = std::max(0, static_cast<int>(preview_lines.size()) - preview_height);
                    scroll_pos = std::min(scroll_pos + preview_height, max_scroll);
                }
                else if (action == "TEXT.HOME") {
                    scroll_pos = 0;
                }
                else if (action == "TEXT.END") {
                    scroll_pos = std::max(0, static_cast<int>(preview_lines.size()) - preview_height);
                }
                else {
                    break;
                }
            }
            continue;
        }

        if (result.first) {
            return;
        }
    }
}
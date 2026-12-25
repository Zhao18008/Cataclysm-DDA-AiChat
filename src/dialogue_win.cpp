#include "dialogue_win.h"

#include <algorithm>
#include <array>
#include <string>
#include <vector>

#include "catacharset.h"
#include "debug.h"
#include "input_context.h"
#include "output.h"
#include "point.h"
#include "string_formatter.h"
#include "translations.h"
#include "ui_manager.h"

#if defined( TILES )
#include <SDL2/SDL.h>
#include "sdltiles.h"
#endif

// Height of the response section
static const int RESPONSES_LINES = 15;

// 等待网络请求时的临时状态提示（不进入对话历史）。
// 由 npctalk.cpp 的统一等待函数设置/清除，作为临时行附加在历史区末尾（像聊天软件的「正在输入…」）；
// 用文件级全局而非 dialogue_window 成员，避免改动 dialogue_win.h 触发大量编译单元重编。
static std::string g_wait_status_text;
// 上一次绘制时的状态文本：文本变化时强制重建历史视图（临时行随之刷新）
static std::string g_last_drawn_wait_status;

void dialogue_window_set_wait_status( const std::string &text )
{
    g_wait_status_text = text;
}

multiline_list_entry talk_data::get_entry() const
{
    multiline_list_entry entry;
    entry.entry_text = colorize( text, color );
    entry.prefix = formatted_hotkey( hotkey_desc, color );
    return entry;
}

dialogue_window::dialogue_window()
{
    responses_list = std::make_unique<multiline_list>( resp_win );
    history_view = std::make_unique<scrolling_text_view>( history_win );
}

dialogue_window::~dialogue_window()
{
    if( temporary_image != nullptr ) {
        SDL_DestroyTexture( temporary_image );
    }
}

bool dialogue_window::wants_character_sidebar() const
{
    return !is_computer && !is_not_conversation;
}

void dialogue_window::resize( ui_adaptor &ui )
{
    const int win_beginy = TERMY > FULL_SCREEN_HEIGHT ? ( TERMY - FULL_SCREEN_HEIGHT ) / 4 : 0;
    const int win_beginx = TERMX > FULL_SCREEN_WIDTH ? ( TERMX - FULL_SCREEN_WIDTH ) / 4 : 0;
    const int maxy = win_beginy ? TERMY - 2 * win_beginy : FULL_SCREEN_HEIGHT;
    const int maxx = win_beginx ? TERMX - 2 * win_beginx : FULL_SCREEN_WIDTH;
    d_win = catacurses::newwin( maxy, maxx, point( win_beginx, win_beginy ) );
    ui.position_from_window( d_win );

    sidebar_enabled = false;
    sidebar_width = 0;
    content_left = 0;
    content_width = std::max( 1, maxx - 2 );
    portrait_height_cells = 0;
    portrait_win = catacurses::window();

    // A character card needs at least 20 columns of its own and 20 columns for dialogue.
    if( wants_character_sidebar() && maxx >= 60 ) {
        sidebar_enabled = true;
        sidebar_width = std::max( 20, maxx * 3 / 10 );
        sidebar_width = std::min( sidebar_width, std::max( 0, maxx - 40 ) );
        content_left = sidebar_width;
        content_width = std::max( 1, maxx - content_left - 2 );

        const int portrait_cols = std::max( 8, sidebar_width - 2 );
        const int inner_width_px = std::max( 1, ( portrait_cols - 2 ) * fontwidth );
        // Match the frame to the image's real aspect ratio when known, so the portrait
        // fills the sidebar vertically without cropping the art.
        const int desired_inner_height_px = ( image_tex_w > 0 && image_tex_h > 0 )
                                            ? inner_width_px * image_tex_h / image_tex_w
                                            : inner_width_px * 4 / 3;
        const int max_portrait_rows = std::max( 6, maxy - 12 );
        portrait_height_cells = std::clamp(
                                    ( desired_inner_height_px + fontheight - 1 ) / fontheight + 2,
                                    6, max_portrait_rows );

        const point portrait_begin( win_beginx + 1, win_beginy + 2 );
        const int inner_height_px = std::max( 1, ( portrait_height_cells - 2 ) * fontheight );
        portrait_inner_x = ( portrait_begin.x + 1 ) * fontwidth;
        portrait_inner_y = ( portrait_begin.y + 1 ) * fontheight;
        portrait_inner_w = inner_width_px;
        portrait_inner_h = inner_height_px;
        portrait_win = catacurses::newwin( portrait_height_cells, portrait_cols, portrait_begin );
    }

    response_width = has_character_sidebar() ? std::max( 1, content_width ) :
                     std::max( 1, maxx / 2 );

    if( has_character_sidebar() ) {
        const int usable_rows = std::max( 10, maxy - 3 );
        const int response_rows = std::clamp( ( usable_rows * 3 + 5 ) / 10, 7,
                                  std::max( 7, usable_rows - 6 ) );
        separator_y = maxy - response_rows - 2;

        history_win = catacurses::newwin( std::max( 1, separator_y - 2 ), content_width + 1,
                                          point( win_beginx + content_left, win_beginy + 2 ) );
        resp_win = catacurses::newwin( std::max( 1, maxy - separator_y - 3 ),
                                       response_width + 1,
                                       point( win_beginx + content_left,
                                              win_beginy + separator_y + 2 ) );
    } else {
        separator_y = maxy - 1 - RESPONSES_LINES - 1;
        history_win = catacurses::newwin( maxy - 1 - RESPONSES_LINES - 2 - 1, maxx - 1,
                                          point( win_beginx, win_beginy + 2 ) );
        resp_win = catacurses::newwin( RESPONSES_LINES - 1, response_width,
                                       point( win_beginx, win_beginy + maxy - RESPONSES_LINES ) );
    }

    // Reset size-dependant state
    update_history_view = true;
    responses_list->fold_entries();
}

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

    input_context ctxt( "DIALOGUE_CHOOSE_RESPONSE" );
    nc_color cur_color = c_magenta;
    std::string formatted_text;

    // 动作键两列排布：窗口较矮时单列会把最后几项挤出侧栏底部（越界守卫会静默跳过，
    // 玩家就看不到入口）。两列把 7 项压到 4 行；侧栏过窄放不下两列时自动回退单列。
    struct sidebar_action {
        const char *action;
        const char *label;
    };
    static const sidebar_action actions[] = {
        { "AI_FREE_CHAT", "自由对话" },
        { "LOOK_AT", "Look at" },
        { "SIZE_UP_STATS", "Size up stats" },
        { "ASSESS_PERSONALITY", "Assess personality" },
        { "YELL", "Yell" },
        { "CHECK_OPINION", "Check opinion" },
        { "AI_COMPRESS_MEMORY", "整理记忆" },
        { "AI_JOURNAL_SUMMARY", "总结经历" },
        { "CYCLE_NPC_DISPLAY", "切换表情" }, // 仅在有表情包时显示，见下方 count 计算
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

void dialogue_window::draw( const std::string &npc_name )
{
    werase( d_win );

    print_header( npc_name );
    int ycurrent = getmaxy( d_win ) - 1 - RESPONSES_LINES + 1;
    const int xmid = getmaxx( d_win ) / 2;
    // Actions go on the right column; they're unaffected by scrolling.
    const int actions_xoffset = xmid + 2;
    nc_color cur_color = c_magenta;
    input_context ctxt( "DIALOGUE_CHOOSE_RESPONSE" );
    if( debug_mode ) {
        for( const std::string &line : responses_debug ) {
            ycurrent += fold_and_print( d_win, point( actions_xoffset, ycurrent - 1 ), xmid - 4,
                                        c_yellow, line );
        }
    } else {
        if( !is_computer && !is_not_conversation ) {
            if( has_character_sidebar() ) {
                draw_character_sidebar( npc_name );
            } else {
                std::string formatted_text = formatted_hotkey( ctxt.get_desc( "LOOK_AT", 1 ),
                                             cur_color ).append( _( "Look at" ) );
                print_colored_text( d_win, point( actions_xoffset, ycurrent ), cur_color, c_magenta,
                                    formatted_text );
                ++ycurrent;
                formatted_text = formatted_hotkey( ctxt.get_desc( "SIZE_UP_STATS", 1 ),
                                                   cur_color ).append( _( "Size up stats" ) );
                print_colored_text( d_win, point( actions_xoffset, ycurrent ), cur_color, c_magenta,
                                    formatted_text );
                ++ycurrent;
                formatted_text = formatted_hotkey( ctxt.get_desc( "ASSESS_PERSONALITY", 1 ),
                                                   cur_color ).append( _( "Assess personality" ) );
                print_colored_text( d_win, point( actions_xoffset, ycurrent ), cur_color, c_magenta,
                                    formatted_text );
                ++ycurrent;
                formatted_text = formatted_hotkey( ctxt.get_desc( "YELL", 1 ), cur_color ).append( _(
                                                       "Yell" ) );
                print_colored_text( d_win, point( actions_xoffset, ycurrent ), cur_color, c_magenta,
                                    formatted_text );
                ++ycurrent;
                formatted_text = formatted_hotkey( ctxt.get_desc( "CHECK_OPINION", 1 ),
                                                   cur_color ).append( _( "Check opinion" ) );
                print_colored_text( d_win, point( actions_xoffset, ycurrent ), cur_color, c_magenta,
                                    formatted_text );
                ++ycurrent;
                formatted_text = formatted_hotkey( ctxt.get_desc( "AI_FREE_CHAT", 1 ),
                                                   cur_color ).append( _( "自由对话" ) );
                print_colored_text( d_win, point( actions_xoffset, ycurrent ), cur_color, c_magenta,
                                    formatted_text );
                ++ycurrent;
                formatted_text = formatted_hotkey( ctxt.get_desc( "AI_COMPRESS_MEMORY", 1 ),
                                                   cur_color ).append( _( "整理记忆" ) );
                print_colored_text( d_win, point( actions_xoffset, ycurrent ), cur_color, c_magenta,
                                    formatted_text );
            }
        }
    }

    wnoutrefresh( d_win );
    if( portrait_win ) {
        wnoutrefresh( portrait_win );
    }

    responses_list->print_entries();

    // 等待状态行变化（出现/秒数更新/消失）时重建历史视图，让临时行即时刷新
    if( g_last_drawn_wait_status != g_wait_status_text ) {
        g_last_drawn_wait_status = g_wait_status_text;
        update_history_view = true;
    }
    if( update_history_view ) {
        update_history_view = false;
        const int newindex = history.size() - num_lines_highlighted;
        std::string assembled;
        for( int i = 0; i < static_cast<int>( history.size() ); ++i ) {
            nc_color col = ( i >= newindex ) ? history[i].color : c_light_gray;
            assembled += colorize( history[i].text, col ).append( "\n" );
        }
        // 临时等待状态行：只拼在渲染文本末尾，不写入 history 数组（不进存档/记忆/日志）
        if( !g_wait_status_text.empty() ) {
            assembled += colorize( g_wait_status_text, c_yellow ).append( "\n" );
        }

        history_view->set_text( assembled, false );
    }
    history_view->draw( c_light_gray );

#if defined( TILES )
    if( image ) {
        draw_static_portrait();
    }
#endif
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

void dialogue_window::handle_scrolling( std::string &action, input_context &ctxt )
{
    if( responses_list->handle_navigation( action, ctxt ) ||
        history_view->handle_navigation( action, ctxt ) ) {
        // No further action required
    }
    sel_response = responses_list->get_entry_pos();
}

void dialogue_window::set_up_scrolling( input_context &ctxt ) const
{
    if( !is_computer && !is_not_conversation ) {
        ctxt.register_action( "LOOK_AT" );
        ctxt.register_action( "SIZE_UP_STATS" );
        ctxt.register_action( "ASSESS_PERSONALITY" );
        ctxt.register_action( "YELL" );
        ctxt.register_action( "CHECK_OPINION" );
    }
    history_view->set_up_navigation( ctxt, scrolling_key_scheme::angle_bracket_scroll );
    responses_list->set_up_navigation( ctxt );
}

void dialogue_window::update_image_aspect( SDL_Texture *tex )
{
    image_tex_w = 0;
    image_tex_h = 0;
#if defined( TILES )
    if( tex != nullptr ) {
        SDL_QueryTexture( tex, nullptr, nullptr, &image_tex_w, &image_tex_h );
    }
#else
    ( void )tex;
#endif
}

void dialogue_window::set_image( SDL_Texture *new_image )
{
    reset_temporary_image();
    base_image = new_image;
    image = new_image;
    update_image_aspect( new_image );
}

void dialogue_window::set_temporary_image( SDL_Texture *new_image )
{
    if( temporary_image != nullptr && temporary_image != new_image ) {
        SDL_DestroyTexture( temporary_image );
    }
    temporary_image = new_image;
    image = temporary_image;
    update_image_aspect( new_image );
}

void dialogue_window::reset_temporary_image()
{
    if( temporary_image != nullptr ) {
        SDL_DestroyTexture( temporary_image );
        temporary_image = nullptr;
    }
    image = base_image;
    update_image_aspect( base_image );
}

void dialogue_window::set_expression_label( const std::string &label )
{
    expression_label = label;
}

void dialogue_window::set_expression_mood( const std::string &mood, nc_color color )
{
    expression_mood = mood;
    expression_mood_color = color;
}

void dialogue_window::set_affection_score( const int score )
{
    affection_score_value = std::clamp( score, -100, 100 );
    has_affection_score = true;
}

void dialogue_window::add_to_history( const std::string &text, const std::string &speaker_name,
                                      nc_color speaker_color )
{
    add_to_history( speaker_name, speaker_color );
    add_to_history( text );
}

void dialogue_window::add_to_history( const std::string &text )
{
    add_to_history( text, default_color() );
}

void dialogue_window::add_to_history( const std::string &text, nc_color color )
{
    history.emplace_back( color, text );
    ++num_lines_highlighted;
    update_history_view = true;
}

void dialogue_window::add_history_separator()
{
    if( !history.empty() && !history.back().text.empty() ) {
        add_to_history( "", default_color() );
    }
}

void dialogue_window::clear_history_highlights()
{
    num_lines_highlighted = 0;
}

nc_color dialogue_window::default_color() const
{
    return is_computer ? c_green : c_white;
}

void dialogue_window::print_header( const std::string &name ) const
{
    draw_border( d_win );
    const int xmax = getmaxx( d_win );
    const int ymax = getmaxy( d_win );
    const int ybar = separator_y;
    if( sidebar_width > 0 ) {
        mvwvline( d_win, point( sidebar_width, 1 ), LINE_XOXO, ymax - 2 );
        mvwputch( d_win, point( sidebar_width, 0 ), BORDER_COLOR, LINE_OXXX );
        mvwputch( d_win, point( sidebar_width, ymax - 1 ), BORDER_COLOR, LINE_XXOX );
    }

    const int header_x = content_left + 2;
    if( is_computer ) {
        mvwprintz( d_win, point( header_x, 1 ), default_color(), _( "Interaction: %s" ), name );
    } else if( !is_not_conversation && !has_character_sidebar() ) {
        mvwprintz( d_win, point( header_x, 1 ), default_color(), _( "Dialogue: %s" ), name );
    }
    int x_debug = header_x + 12 + utf8_width( name );
    const int flag_count = 5;
    std::array<bool, flag_count> debug_flags = { show_dynamic_line_conditionals, show_response_conditionals, show_dynamic_line_effects, show_response_effects, show_all_responses };
    std::array<std::string, flag_count> debug_show_toggle = { "DL_COND", "RESP_COND", "DL_EFF", "RESP_EFF", "ALL_RESP" };
    if( debug_mode ) {
        for( int i = 0; i < flag_count; i++ ) {
            mvwprintz( d_win, point( x_debug, 1 ), debug_flags[i] ? c_yellow : c_brown,
                       debug_show_toggle[i] );
            x_debug += utf8_width( debug_show_toggle[i] ) + 1;
        }
        x_debug += 2;
        mvwprintz( d_win, point( x_debug, 1 ), default_color(), "talk_topic: " + debug_topic_name );
    }

    // Horizontal bar dividing history and responses.
    if( sidebar_width > 0 ) {
        mvwputch( d_win, point( sidebar_width, ybar ), BORDER_COLOR, LINE_XXXX );
        mvwhline( d_win, point( sidebar_width + 1, ybar ), LINE_OXOX,
                   std::max( 0, xmax - sidebar_width - 2 ) );
        mvwputch( d_win, point( xmax - 1, ybar ), BORDER_COLOR, LINE_XOXX );
    } else {
        wattron( d_win, BORDER_COLOR );
        mvwaddch( d_win, point( 0, ybar ), LINE_XXXO );
        mvwhline( d_win, point( 1, ybar ), LINE_OXOX, xmax - 1 );
        mvwaddch( d_win, point( xmax - 1, ybar ), LINE_XOXX );
        wattroff( d_win, BORDER_COLOR );
    }
    if( is_computer ) {
        mvwprintz( d_win, point( header_x, ybar + 1 ), default_color(), _( "Your input:" ) );
    } else if( is_not_conversation ) {
        mvwprintz( d_win, point( header_x, ybar + 1 ), default_color(), _( "What do you do?" ) );
    } else {
        mvwprintz( d_win, point( header_x, ybar + 1 ), default_color(), _( "Your response:" ) );
    }
}

void dialogue_window::set_responses( const std::vector<talk_data> &responses )
{
    responses_list->create_entries( responses );
}

void dialogue_window::set_responses_debug( const std::vector<std::string> &responses )
{
    responses_debug = responses;
}

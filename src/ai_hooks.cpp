#include "ai_hooks.h"

#include <algorithm>
#include <chrono>
#include <climits>
#include <ctime>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "ai_cfg.h"
#include "ai_context.h"
#include "ai_emotion.h"
#include "ai_internal.h"
#include "ai_portrait.h"
#include "ai_proactive.h"
#include "ai_util.h"
#include "avatar.h"
#include "calendar.h"
#include "catacharset.h"
#include "character.h"
#include "cursesdef.h"
#include "dialogue.h"
#include "dialogue_helpers.h"
#include "dialogue_win.h"
#include "filesystem.h"
#include "game.h"
#include "input.h"
#include "input_context.h"
#include "messages.h"
#include "morale.h"
#include "network.h"
#include "npc.h"
#include "npc_opinion.h"
#include "npctalk.h"
#include "options.h"
#include "output.h"
#include "path_info.h"
#include "popup.h"
#include "string_formatter.h"
#include "talker.h"
#include "translations.h"
#include "ui_manager.h"
#include "uilist.h"

// ===== AI 子系统门面实现（从 npctalk.cpp / npc.cpp / npctrade.cpp / game.cpp 等抽出的薄钩子）=====

namespace ai_hooks
{

talk_session_guard::talk_session_guard( npc *who ) : who( who )
{
    ai_journal_reset_auto_checked();
    if( who != nullptr ) {
        // 埋点 A：对话开头就写 dialog 记录，确保告别语 say() 执行时表里已有记录
        // （对话循环遇到 TALK_DONE 时先 say 告别语，而守卫到 talk_to 末尾才析构）。
        // 本场若刚交易过，ai_note_social 内部的 5-turn 保护会保留 trade 记录。
        ai_note_social( *who, ai_social_kind::dialog, 0 );
    }
}

talk_session_guard::~talk_session_guard()
{
    if( who != nullptr ) {
        who->ai.ai_last_talk_turn = to_turn<int>( calendar::turn );
    }
}

std::unique_ptr<ai_portrait_session> setup_talk_portrait( npc *who, dialogue_window &d_win )
{
#if defined( TILES )
    SDL_Texture *image = nullptr;
    std::string expression_label; // 当前表情名，供对话窗口显示
    if( who != nullptr && ai_cfg::get_bool( ai_cfg::OPT_SHOW_SPECIAL_NPC_IMAGE ) ) {
        std::string character_name = who->get_name();
        const int npc_id = who->getID().get_value();
        // 开场先清掉该 NPC 上一场的立绘显示记录，避免跨场残留
        ai_clear_portrait_display( npc_id );

        if( !who->ai.portrait_id.empty() ) {
            std::string portrait_key = who->ai.portrait_id;
            image = get_character_picture( portrait_key );
        }
        if( image == nullptr ) {
            image = get_character_picture( character_name );
        }
        // ===== 多表情立绘：手动锁定 > 心情映射 > 士气档位 > 状态规则 > manifest 默认槽 > 单图兜底 =====
        // 仅当选项开启且角色目录下有表情包时生效；否则走原有 AI 动态立绘路径。
        if( image == nullptr && ai_cfg::get_bool( ai_cfg::OPT_MULTI_EXPRESSION ) ) {
            const std::string portrait_key = who->ai.portrait_id.empty()
                                             ? character_name : who->ai.portrait_id;
            const std::vector<int> slot_list = get_character_expression_slots( portrait_key );
            if( !slot_list.empty() ) {
                const expression_manifest manifest = load_expression_manifest( portrait_key );
                int slot = -1;
                std::string portrait_source = "士气";
                // 1. 玩家锁定槽（模板/存档预设；按 C 临时切换不写这里）：必须落在真实存在的槽里才生效
                if( who->ai.portrait_slot >= 0 &&
                    std::find( slot_list.begin(), slot_list.end(), who->ai.portrait_slot ) != slot_list.end() ) {
                    slot = who->ai.portrait_slot;
                    portrait_source = "手动";
                }
                // 2. 心情映射：确定性选槽（非随机），标 [心情]
                // 开关开启即生效，不要求有情绪文件；无情绪记录或情绪开关关时按 calm + 外部真实士气档位选图
                // （与侧栏 morale_word 完全一致，不再退回含随机的旧士气匹配）
                if( slot < 0 && ai_cfg::get_bool( ai_cfg::OPT_AI_MOOD_AUTO_PORTRAIT ) ) {
                    static const morale_type morale_ai_emotion( "morale_ai_emotion" );
                    const bool em_enabled = ai_cfg::get_bool( ai_cfg::OPT_EMOTION_ENABLED );
                    const int now_turn = to_turn<int>( calendar::turn );
                    const ai_emotion_load_result lr = ai_emotion_load_via_path( ai_emotion_path( *who ) );
                    const bool em_ok = em_enabled && lr.status == ai_emotion_load_status::ok;
                    if( em_ok ) {
                        ai_emotion_sync_npc_morale( *who, lr.state, now_turn );
                    }
                    ai_emotion_mood mood = ai_emotion_mood::calm;
                    int intensity = 0;
                    if( em_ok && !ai_emotion_is_from_future( lr.state, now_turn ) ) {
                        const ai_emotion_state pv = ai_emotion_preview_state(
                                                        lr.state, now_turn, std::max( 1, to_turns<int>( 1_hours ) ) );
                        mood = pv.mood;
                        intensity = pv.mood_intensity;
                    }
                    const std::vector<expression_slot_info> infos =
                        collect_expression_slot_infos( portrait_key, manifest );
                    slot = ai_pick_mood_portrait_slot(
                               infos, mood, intensity,
                               who->get_morale_level_excluding( morale_ai_emotion ),
                               who->get_morale_level(), manifest.default_slot );
                    if( slot >= 0 ) {
                        portrait_source = "心情";
                    }
                }
                // 3. 士气档位：按 morale_word 档位匹配文件名末尾情绪词，同档随机
                if( slot < 0 ) {
                    slot = match_expression_morale( portrait_key, *who );
                }
                // 4. NPC 状态规则（数据驱动，读 manifest 的 when 条件）
                if( slot < 0 ) {
                    slot = match_expression_rule( manifest, *who );
                }
                // 5. manifest 默认槽；未指定则由加载层用 1 号/最小编号兜底
                if( slot < 0 ) {
                    slot = manifest.default_slot;
                }
                image = get_character_expression( portrait_key, slot );
                if( image != nullptr ) {
                    expression_label = get_character_expression_label( portrait_key, slot );
                    ai_note_portrait_display( npc_id, slot, expression_label, portrait_source );
                }
            }
        }
        if( image == nullptr ) {
            std::string current_prompt = build_prompt( *who, true );
            bool need_update = false;
            std::string image_path;
            bool has_existing_image = false;

            if( npc_id > 0 ) {
                image_path = get_npc_dynamic_picture_path( npc_id );
                image = get_npc_dynamic_picture( npc_id );
                has_existing_image = ( image != nullptr );

                if( has_existing_image && who->ai.BUILT_ai_prompt_for_image != current_prompt ) {
                    need_update = true;
                }
            }

            if( ai_cfg::get_bool( ai_cfg::OPT_GENERATE_PORTRAIT ) && ( image == nullptr || need_update ) ) {
                network::RequestId req_id = 0;
                std::string waiting_msg;

                if( has_existing_image && need_update ) {
                    waiting_msg = string_format( _( "正在生成 %s 的新立绘..." ), character_name );
                    std::string edit_prompt =
                        "修改这个完全相同的角色，为其更换新的服装和装备。请保持其面部、体型不变：" + current_prompt;
                    req_id = network::start_pollinations_image_edit_request( edit_prompt, image_path );
                } else {
                    waiting_msg = string_format( _( "正在为 %s 生成首次立绘..." ), character_name );
                    req_id = network::start_pollinations_image_request( current_prompt );
                }

                catacurses::window w_wait_border = catacurses::newwin( 5, waiting_msg.length() + 6,
                                                  point( TERMX / 2 - ( waiting_msg.length() + 6 ) / 2, TERMY / 2 - 2 ) );
                catacurses::window w_wait = catacurses::newwin( 3, waiting_msg.length() + 4,
                                             point( TERMX / 2 - ( waiting_msg.length() + 4 ) / 2 + 1, TERMY / 2 - 1 ) );
                draw_border( w_wait_border );
                center_print( w_wait_border, 1, c_light_gray, waiting_msg );
                wnoutrefresh( w_wait_border );
                wnoutrefresh( w_wait );
                wrefresh( w_wait_border );
                wrefresh( w_wait );

                while( true ) {
                    network::process();
                    if( network::get_status( req_id ) == network::RequestStatus::Completed ) {
                        network::RequestResult result = network::get_result( req_id );
                        const size_t last_slash = image_path.find_last_of( "/\\" );
                        if( last_slash != std::string::npos ) {
                            assure_dir_exist( image_path.substr( 0, last_slash ) );
                        }
                        if( network::parse_pollinations_image_response( result.response_body, image_path ) ) {
                            who->ai.BUILT_ai_prompt_for_image = current_prompt;
                            image = get_npc_dynamic_picture( npc_id );
                        } else {
                            add_msg( m_bad, string_format( "AI图片解析失败！HTTP状态码：%d",
                                                           result.http_code ) );
                        }
                        network::release_request( req_id );
                        break;
                    } else if( network::get_status( req_id ) == network::RequestStatus::Failed ) {
                        network::RequestResult result = network::get_result( req_id );
                        add_msg( m_bad, string_format( "AI图片请求失败！HTTP状态码：%d", result.http_code ) );
                        network::release_request( req_id );
                        break;
                    }
                    inp_mngr.pump_events();
                    std::this_thread::sleep_for( std::chrono::milliseconds( 300 ) );
                }

                werase( w_wait_border );
                wnoutrefresh( w_wait_border );
                wrefresh( w_wait_border );
            }
        }
    }

    auto session = std::make_unique<ai_portrait_session>();
    session->set_base_image( d_win, image );
    // 开场角标：按选图时记录的来源标 [手动] / [心情]，无记录或其余来源标 [士气]
    {
        int disp_slot = -1;
        std::string disp_label;
        std::string disp_source;
        const bool has_note = who != nullptr &&
                              ai_get_portrait_display( who->getID().get_value(), disp_slot, disp_label, disp_source );
        const std::string badge_source =
            ( has_note && ( disp_source == "心情" || disp_source == "手动" ) ) ? disp_source : "士气";
        d_win.set_expression_label( format_expression_badge( expression_label, badge_source ) );
    }
    // 士气下沉至侧栏（与「关系:」同风格）：解除 !expression_label.empty() 绑定，
    // 无表情包的 NPC 也统一展示士气；who 为空则由 helper 清空。
    update_dialogue_expression_mood( d_win, who );

    return session;
#else
    ( void )who;
    ( void )d_win;
    return nullptr;
#endif
}

void finish_talk_session( npc &who )
{
    // 对话结束：玩家已经离开对话界面，此时压缩的等待不会挡住连续发言。
    // 未攒满设定轮数时 ai_compress_if_needed 内部直接返回，不会发请求。
    ai_compress_if_needed( who, false );
    // 摘要写盘统一放在这里：压缩过就用新内容，没压缩则与内存一致。
    // 只有内存摘要非空才写：避免给从未压缩过的 NPC 凭空生成空壳摘要文件。
    if( !who.ai.ai_chat_slots.empty() ) {
        ai_summary_save( who, ai_summary_block_of( who ) );
    }
}

void register_dialogue_actions( input_context &ctxt )
{
    ctxt.register_action( "AI_FREE_CHAT" );
    ctxt.register_action( "AI_COMPRESS_MEMORY" );
    ctxt.register_action( "AI_JOURNAL_SUMMARY" );
    ctxt.register_action( "AI_EMOTION_INFO" );
    ctxt.register_action( "CYCLE_NPC_DISPLAY" );
}

namespace
{

// 主地图 / 非自由对话上下文里的轮询派发：收集 notices 输出到全局消息栏，不触碰对话窗
void pump_emotion_to_messages()
{
    ai_hooks::ai_emotion_pump_and_dispatch( nullptr, character_id(), nullptr );
}

// E 键情绪与关系详情面板（uilist）：标题复用原版 opinion_text() 四维描述并附关系档位，
// 正文展示情绪程度词、关系积累、今日已变化、冒犯积累与最近记录，以及 3 个手动操作项。
// 所有写盘都走显式 stamp/raw 窗口校验，失败不覆盖外部手改。
void show_emotion_info_panel( npc &who, dialogue_window &d_win )
{
    if( g == nullptr ) {
        return;
    }
    const int now_turn = to_turn<int>( calendar::turn );
    const int turns_per_hour = std::max( 1, to_turns<int>( 1_hours ) );
    const std::filesystem::path path = ai_emotion_path( who );
    const auto steady_ms = []() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now().time_since_epoch() ).count();
    };

    auto build_header_text = [&]( const ai_emotion_state &st ) {
        // 直接复用原版四维描述：统一措辞、自动本地化，改数值口径时无需两边改词
        std::string txt = who.opinion_text();
        txt += string_format( _( "\n关系：%s" ),
                              ai_affection_label( ai_calc_affection( who.op_of_u ) ).c_str() );
        const std::string last_err = ai_emotion_last_error( who.getID() );
        const ai_emotion_ui_status panel_us = ai_emotion_get_ui_status( who.getID() );
        if( panel_us.state == ai_emotion_ui_status::failed || !last_err.empty() ) {
            txt += _( "\n<color_light_red>上次评估未成功：" ) +
                   ( last_err.empty() ? panel_us.last_error : last_err ) + "</color>";
        }
        if( ai_emotion_is_from_future( st, now_turn ) ) {
            txt += _( "\n<color_light_red>这份记录来自更晚的时间（可能读取了旧档），当前已暂时隐藏。按 t 可恢复。</color>" );
        }
        return txt;
    };
    auto fill_top_entries = [&]( uilist &m, const ai_emotion_state &st ) {
        if( m.entries.size() < 4 ) {
            return;
        }
        const bool from_future = ai_emotion_is_from_future( st, now_turn );
        const ai_emotion_state dec = ai_emotion_preview_state( st, now_turn, turns_per_hour );
        const std::string word_dec = ai_emotion_mood_word_with_degree( dec.mood, dec.mood_intensity );
        const std::string word_now = ai_emotion_mood_word_with_degree( st.mood, st.mood_intensity );
        const std::string reason = dec.mood_reason.empty() ? "无" : dec.mood_reason;
        if( from_future ) {
            // 未来记录已整体隐藏，不能把隐藏后的默认态误显示成「平静」
            m.entries[0].txt = "当前情绪：未知  缘由：已因读取旧档暂时隐藏（按 t 修复）";
        } else if( word_now == word_dec ) {
            m.entries[0].txt = string_format( "当前情绪：%s  缘由：%s",
                                              word_now.c_str(), reason.c_str() );
        } else {
            m.entries[0].txt = string_format( "当前情绪：%s（时间平复后：%s）  缘由：%s",
                                              word_now.c_str(), word_dec.c_str(), reason.c_str() );
        }
        m.entries[1].txt = string_format(
            "关系积累（满 100 转化 1 点变化）：信任 %+.1f  价值 %+.1f  恐惧 %+.1f  愤怒 %+.1f",
            dec.trust_acc, dec.value_acc, dec.fear_acc, dec.anger_acc );
        m.entries[2].txt = string_format(
            "今日已变化：信任 %+d  价值 %+d  恐惧 %+d  愤怒 %+d（日常上限：信任/价值 ±4、恐惧 ±3、愤怒 -2~+3）",
            st.daily_delta_trust, st.daily_delta_value, st.daily_delta_fear, st.daily_delta_anger );
        const int pending_n = ai_emotion_pending_count( who.getID() );
        m.entries[3].txt = string_format(
            "冒犯积累：%d（2 小时无冒犯淡忘 1 点）  正在评估：%s",
            st.offense_streak,
            pending_n > 0 ? string_format( "%d 项", pending_n ).c_str() : "无" );
    };

    bool closed = false;
    while( !closed ) {
        const ai_emotion_load_result lr = ai_emotion_load_via_path( path );
        if( lr.status == ai_emotion_load_status::io_error ) {
            const std::string tip = "情绪状态文件读取失败：" + lr.error;
            d_win.add_to_history( tip, c_light_red );
            popup( "%s", tip );
            return;
        }
        const ai_emotion_state st = lr.status == ai_emotion_load_status::ok ?
                                    lr.state : ai_emotion_state{};

        // 菜单对象只在外层构造一次：内层 query(false) 复用同一 menu，方向键/翻页更新的
        // selected/fselected 与滚动位置不会因 UILIST_WAIT_INPUT 而重建清零。
        uilist menu;
        menu.title = string_format( "%s — 情绪与关系详情（E 面板）", who.get_name() );
        menu.text = build_header_text( st );
        for( int id = 0; id < 4; ++id ) {
            menu.addentry( id, true, -2, "" );
        }
        fill_top_entries( menu, st );

        const size_t ev_count = st.recent_events.size();
        const size_t start_ev = ev_count > 10 ? ev_count - 10 : 0;
        if( ev_count > start_ev ) {
            menu.addentry( 300, false, -2, _( "──── 最近的变化 ────" ) );
        }
        for( size_t i = start_ev; i < ev_count; ++i ) {
            const auto &ev = st.recent_events[i];
            // 兼容旧文件：旧 summary 可能已以「时刻 」开头，避免重复显示时刻
            const bool dup_header = !ev.header.empty() &&
                                    ev.summary.rfind( ev.header + " ", 0 ) == 0;
            const std::string line = "· " + ( dup_header || ev.header.empty() ?
                                             ev.summary : ev.header + " " + ev.summary );
            menu.addentry( 100 + static_cast<int>( i ), false, -2, line );
        }

        menu.addentry( 301, false, -2, _( "──── 手动操作 ────" ) );
        menu.addentry( 200, true, 't', _( "修复时间标记（读取旧档后恢复正常评估，保留当前情绪与积累）" ) );
        menu.addentry( 201, true, 'r', _( "清空情绪与积累（不影响现有的信任、价值、恐惧、愤怒数值）" ) );
        menu.addentry( 202, true, 'l', _( "重新读取记录（加载你在文件里手改的内容）" ) );

        int sig_pending_total = ai_emotion_pending_total();
        int sig_npc_pending = ai_emotion_pending_count( who.getID() );
        std::string sig_last_error = ai_emotion_last_error( who.getID() );
        ai_emotion_ui_status::state_t sig_ui_state = ai_emotion_get_ui_status( who.getID() ).state;
        int64_t last_reload_ms = steady_ms();

        // 内层循环不离开、不重建 menu：仅 50ms 超时回返时原地泵网络并原地刷新文本。
        for( ;; ) {
            menu.query( false );
            if( menu.ret == UILIST_CANCEL ) {
                closed = true;
                break;
            }
            if( menu.ret != UILIST_WAIT_INPUT ) {
                // 200 / 201 / 202：跳出内层，走下方手动操作并让外层完整重建一次菜单
                break;
            }
            if( ai_emotion_pending_total() > 0 ) {
                bool em_close = false;
                ai_hooks::ai_emotion_pump_and_dispatch( &d_win, who.getID(), &em_close );
                (void)em_close; // 详情面板本身允许在敌对状态查看，不在面板内强制关闭外层对话
            }
            const int cur_pending_total = ai_emotion_pending_total();
            const int cur_npc_pending = ai_emotion_pending_count( who.getID() );
            const std::string cur_last_error = ai_emotion_last_error( who.getID() );
            const ai_emotion_ui_status::state_t cur_ui_state =
                ai_emotion_get_ui_status( who.getID() ).state;
            const int64_t now_ms = steady_ms();
            // 无后台任务且状态未变时零文件 IO；仅在后台状态变化或仍有任务时每 1s 节流重读。
            if( cur_pending_total != sig_pending_total ||
                cur_npc_pending != sig_npc_pending ||
                cur_last_error != sig_last_error ||
                cur_ui_state != sig_ui_state ||
                ( cur_pending_total > 0 && now_ms - last_reload_ms >= 1000 ) ) {
                const ai_emotion_load_result fresh = ai_emotion_load_via_path( path );
                if( fresh.status != ai_emotion_load_status::io_error ) {
                    const std::string new_text = build_header_text( fresh.state );
                    // uilist 窗口高度只在首次 setup 计算一次：仅当 header 行数不变时原地替换文本，
                    // 行数变化（如首次出现「上次评估未成功」行）则 break 内层走外层完整重建菜单以重算高度。
                    if( std::count( new_text.begin(), new_text.end(), '\n' ) ==
                        std::count( menu.text.begin(), menu.text.end(), '\n' ) ) {
                        menu.text = new_text;
                        fill_top_entries( menu, fresh.state );
                    } else {
                        break;
                    }
                }
                last_reload_ms = now_ms;
                sig_pending_total = cur_pending_total;
                sig_npc_pending = cur_npc_pending;
                sig_last_error = cur_last_error;
                sig_ui_state = cur_ui_state;
            }
        }
        if( menu.ret == 202 ) {
            continue;
        }
        if( menu.ret == 200 || menu.ret == 201 ) {
            ai_emotion_state next = st;
            if( menu.ret == 201 ) {
                // 先取消并释放该 NPC 在飞与排队任务，防止旧异步结果在清空后立刻写回
                ai_emotion_clear_tasks_for_npc( who.getID() );
                next = ai_emotion_reset_state( now_turn, to_days<int>( calendar::turn - calendar::turn_zero ) );
            } else {
                ai_emotion_clamp_future( next, now_turn );
            }
            const bool ok = ai_emotion_save_via_path(
                path, next, who.get_name(), who.getID().get_value(),
                lr.status == ai_emotion_load_status::ok ? &lr.stamp : nullptr,
                lr.status == ai_emotion_load_status::ok ? &lr.raw_text : nullptr,
                lr.status == ai_emotion_load_status::ok, false, true );
            if( ok ) {
                ai_emotion_clear_rollback_prompted( who.getID() );
                // 清空/修复写盘成功后立即重写原版 morale 投影槽（清空即清掉旧投影，避免残留生气）
                ai_emotion_sync_npc_morale( who, next, now_turn );
                ai_emotion_refresh_sidebar( who, d_win );
                const std::string done = menu.ret == 200 ?
                    _( "已把时间标记修复到当前回合，后续对话可正常累积情绪。" ) :
                    _( "已清空情绪与积累（信任、价值、恐惧、愤怒数值未变），并取消了后台未完成的评估。" );
                d_win.add_to_history( done, c_light_green );
            } else {
                const std::string fail_msg =
                    _( "写入被拦截：文件在窗口内被外部修改或写入失败，未覆盖你的修改。请按 重新读取 后再试。" );
                d_win.add_to_history( fail_msg, c_light_red );
                popup( "%s", fail_msg );
            }
            continue;
        }
    }
    ai_emotion_refresh_sidebar( who, d_win );
}

} // namespace

bool handle_dialogue_action( const std::string &action, dialogue &d, dialogue_window &d_win )
{
    npc *act_npc = d.actor( true ) != nullptr ? d.actor( true )->get_npc() : nullptr;
    if( action == "AI_EMOTION_INFO" ) {
        if( act_npc != nullptr ) {
            show_emotion_info_panel( *act_npc, d_win );
            ui_manager::redraw();
        }
        return true;
    }
    if( action == "AI_FREE_CHAT" ) {
        if( act_npc != nullptr ) {
            const npc_attitude att = act_npc->get_attitude();
            if( act_npc->is_enemy() || att == NPCATT_MUG || att == NPCATT_WAIT_FOR_LEAVE ) {
                const std::string tip = ( att == NPCATT_FLEE_TEMP || att == NPCATT_FLEE ) ?
                    string_format( "%s 正畏惧地避开你，暂时不肯交谈。", act_npc->get_name() ) :
                    string_format( "%s 已经与你敌对，不愿与你自由交谈。", act_npc->get_name() );
                d_win.add_to_history( tip, c_light_red );
                add_msg( m_bad, "%s", tip );
                return true;
            }
        }
        do_free_chat( d, d_win );
        // 自由对话期间若因情绪结算翻脸/逃跑（attitude 变为不可交谈），不再退回话题菜单，
        // 由 npctalk.cpp 的 AI_FREE_CHAT 分支检查 NPC 态度后直接返回 TALK_DONE 结束整场对话。
        ui_manager::redraw();
        return true;
    }
            if( action == "AI_COMPRESS_MEMORY" ) {
                if( npc *ai_npc = d.actor( true )->get_npc() ) {
                    // 合并成单级全量后，每次整理都是从完整原文重建，耗时只与历史条数有关。
                    // 直接把条数报出来，避免界面停在提示上被当成卡死。
                    d_win.add_to_history(
                        string_format( _( "正在整理记忆（全量重建，历史 %d 条）…（按 ESC 取消）" ),
                                       static_cast<int>( ai_npc->ai.ai_chat_history.size() ) ),
                        _( "系统" ), c_yellow );
                    ui_manager::redraw();
                    const std::string result = ai_compress_if_needed( *ai_npc, true, &d_win );
                    if( !result.empty() ) {
                        d_win.add_to_history( result, _( "系统" ), c_light_gray );
                        ui_manager::redraw();
                    }
                }
                return true;
            }
            if( action == "AI_JOURNAL_SUMMARY" ) {
                if( npc *ai_npc = d.actor( true )->get_npc() ) {
                    const int now = to_turn<int>( calendar::turn );
                    const ai_journal_load_result lr = ai_journal_load_ex( *ai_npc );
                    if( lr.status == ai_journal_load_status::io_error ) {
                        const std::string tip = _( "过程总结日志读取失败，已拒绝覆写原文件。" );
                        d_win.add_to_history( tip, _( "系统" ), c_light_red );
                        popup( tip );
                        ui_manager::redraw();
                        return true;
                    }
                    const ai_journal_file &jf = lr.file;
                    const int last = jf.last_sampled_turn;
                    const int two_hours = to_turns<int>( 2_hours );
                    uilist menu;
                    menu.title = _( "总结近期经历" );
                    menu.text = last > 0
                                 ? string_format( _( "上次采样回合：%d（%s）" ), last,
                                                  ai_time_stamp( time_point::from_turn( last ) ).c_str() )
                                 : _( "尚无过程总结记录，首次自动窗口封顶最近 2 小时" );
                    menu.addentry( 0, true, 'a', _( "上次记录至今（若尚未记录则封顶最近 2 小时）" ) );
                    menu.addentry( 1, true, 'b', _( "最近 30 分钟" ) );
                    menu.addentry( 2, true, 'c', _( "最近 2 小时" ) );
                    menu.addentry( 3, true, 'd', _( "最近半天（6 小时）" ) );
                    menu.query();
                    if( menu.ret >= 0 && menu.ret <= 3 ) {
                        int min_turn = now - two_hours;
                        if( menu.ret == 0 ) {
                            min_turn = last > 0 ? last + 1 : now - two_hours;
                        } else if( menu.ret == 1 ) {
                            min_turn = now - to_turns<int>( 30_minutes );
                        } else if( menu.ret == 2 ) {
                            min_turn = now - two_hours;
                        } else if( menu.ret == 3 ) {
                            min_turn = now - to_turns<int>( 6_hours );
                        }
                        min_turn = std::max( 0, min_turn );
                        const auto log_manual_skip = [&]( const std::string &reason ) {
                            std::ofstream log( ai_chat_log_path(), std::ios::app );
                            if( log.is_open() ) {
                                log << string_format(
                                        "[过程采样] 触发=手动 跳过：%s（上次=%d，现在=%d，min_turn=%d）\n",
                                        reason.c_str(), last, now, min_turn );
                            }
                        };
                        // 倒挂拦截：任意分支 min_turn > now 禁止生成倒挂块
                        if( min_turn > now ) {
                            const std::string tip = _( "所选区间起点晚于当前时刻（回档/时间倒流），已跳过。" );
                            log_manual_skip( "区间起点晚于当前时刻" );
                            d_win.add_to_history( tip, _( "系统" ), c_light_gray );
                            popup( tip );
                            ui_manager::redraw();
                            return true;
                        }
                        if( menu.ret == 0 && last > 0 && now <= last ) {
                            const std::string tip = _( "自上次采样以来游戏时间未推进，暂无新消息" );
                            log_manual_skip( "自上次采样以来游戏时间未推进" );
                            d_win.add_to_history( tip, _( "系统" ), c_light_gray );
                            popup( tip );
                            ui_manager::redraw();
                            return true;
                        }
                        // 计算固定区间的重叠状态
                        std::string skipped_covered_note;
                        bool force_replace = false;
                        if( menu.ret != 0 && last > 0 ) {
                            if( now <= last ||
                                    ai_journal_range_is_covered( jf.entries, min_turn, now ) ) {
                                // 完全重叠：弹窗确认，取消则不操作
                                const std::string ask = string_format(
                                                            _( "所选区间已完全被已有过程总结覆盖（上次采样回合 %d）。\n是否强制重新总结并替换有交集的旧块？" ),
                                                            last );
                                if( !query_yn( ask ) ) {
                                    const std::string tip = _( "已取消强制重总结，未修改过程总结。" );
                                    log_manual_skip( "用户取消完全重叠重总结" );
                                    d_win.add_to_history( tip, _( "系统" ), c_light_gray );
                                    ui_manager::redraw();
                                    return true;
                                }
                                force_replace = true;
                            } else if( min_turn <= last ) {
                                // 部分重叠：默认仅补记未覆盖部分
                                const int skipped_to = last;
                                min_turn = last + 1;
                                const int orig_start = menu.ret == 1
                                                       ? std::max( 0, now - to_turns<int>( 30_minutes ) )
                                                       : ( menu.ret == 2 ? std::max( 0, now - two_hours )
                                                           : std::max( 0, now - to_turns<int>( 6_hours ) ) );
                                skipped_covered_note = string_format(
                                                           _( "已跳过已覆盖区间（回合 %d~%d），仅补记 %d~%d。" ),
                                                           orig_start, skipped_to, min_turn, now );
                                ai_journal_log( "[过程采样] 触发=手动 部分重叠：" + skipped_covered_note );
                            }
                        }
                        if( min_turn > now ) {
                            const std::string tip = _( "所选区间已被完全覆盖，暂无新消息" );
                            log_manual_skip( "部分重叠后无未覆盖尾部" );
                            d_win.add_to_history( tip, _( "系统" ), c_light_gray );
                            popup( tip );
                            ui_manager::redraw();
                            return true;
                        }
                        // 中间留空档保护：小窗口跳越了 last+1 之前的未覆盖回合，不盲目推进游标
                        const int effective_cursor = ( !force_replace && last > 0 &&
                                                       min_turn > last + 1 ) ? last : now;
                        const int max_entries = std::max( 0,
                                                          ai_cfg::get_int( ai_cfg::OPT_JOURNAL_MAX_ENTRIES ) );
                        d_win.add_to_history( _( "正在总结近期经历…（按 ESC 取消）" ),
                                              _( "系统" ), c_yellow );
                        ui_manager::redraw();
                        ai_journal_run_result jr;
                        if( max_entries == 0 ) {
                            // 0 模式：跳过 LLM，仅清空旧块并按规则推进游标
                            const std::string tip = _( "过程总结保留条数为 0：仅清空旧记录并推进游标。" );
                            if( ai_journal_append( *ai_npc, effective_cursor, 0, 0, "", 0 ) ) {
                                jr.ok = true;
                                jr.ui_text = tip;
                            } else {
                                jr.failed = true;
                                jr.error = "写入 _journal.txt 失败";
                                jr.ui_text = "过程总结写盘失败（游标未推进）。";
                            }
                        } else {
                            jr = ai_journal_summarize( *ai_npc, min_turn, now, true, 1, &d_win,
                                                       force_replace );
                        }
                        // 若小窗口留下空档，把游标限制回 last，避免跳过旧未覆盖回合
                        if( jr.ok && effective_cursor < now ) {
                            ai_journal_append( *ai_npc, effective_cursor, 0, 0, "",
                                               static_cast<size_t>( max_entries ) );
                            ai_journal_log( string_format(
                                                "[过程摘要] 小窗口指定区间 [%d, %d]，游标保持 %d 以保留旧空档",
                                                min_turn, now, effective_cursor ) );
                        }
                        if( !skipped_covered_note.empty() ) {
                            jr.skipped_covered_note = skipped_covered_note;
                            jr.ui_text += "\n" + skipped_covered_note;
                        }
                        if( jr.ok ) {
                            ai_journal_mark_auto_checked();
                        }
                        d_win.add_to_history( jr.ui_text, _( "系统" ), c_light_gray );
                        if( !jr.skipped_unconfigured ) {
                            std::string popup_text = jr.ui_text;
                            if( jr.cancelled ) {
                                popup_text = _( "已取消过程总结\n游标未推进。" );
                            } else if( jr.ok && max_entries > 0 ) {
                                popup_text = string_format(
                                                 _( "过程总结完成\n原始 %d 条 / 保留 %d 条 / 耗时 %.2f 秒\n%s\n\n%s" ),
                                                 jr.sample.raw_in_range_count, jr.sample.kept_count,
                                                 static_cast<double>( jr.elapsed_ms ) / 1000.0,
                                                 jr.header.c_str(), jr.summary.c_str() );
                                if( !jr.skipped_covered_note.empty() ) {
                                    popup_text += "\n" + jr.skipped_covered_note;
                                }
                            } else if( jr.failed ) {
                                popup_text = string_format( _( "过程总结失败：%s\n游标未推进。" ),
                                                            jr.error.c_str() );
                            }
                            popup( popup_text );
                        }
                        ui_manager::redraw();
                    }
                }
                return true;
            }
            if( action == "CYCLE_NPC_DISPLAY" ) {
#if defined( TILES )
                // 手动切换多表情：只在选项开启且角色装了表情包时生效。
                // 当前槽按角色名记在内存里（不写存档），关对话/关游戏即失效。
                if( ai_cfg::get_bool( ai_cfg::OPT_MULTI_EXPRESSION ) ) {
                    if( npc *portrait_npc = d.actor( true )->get_npc() ) {
                        const std::string portrait_key = portrait_npc->ai.portrait_id.empty()
                                                         ? portrait_npc->get_name() : portrait_npc->ai.portrait_id;
                        const std::vector<int> slots = get_character_expression_slots( portrait_key );
                        if( !slots.empty() ) {
                            static std::map<std::string, int> display_slot; // 角色名 → 当前槽，缺席 = 未切换过
                            // 真实屏幕显示记录优先（心情接管/AI 标签切图后旧 map 已失真）
                            int cur_slot = -1;
                            std::string cur_label;
                            std::string cur_source;
                            const bool has_disp = ai_get_portrait_display(
                                                      portrait_npc->getID().get_value(), cur_slot, cur_label, cur_source );
                            int base_slot = -1;
                            if( has_disp && cur_slot >= 0 &&
                                std::find( slots.begin(), slots.end(), cur_slot ) != slots.end() ) {
                                base_slot = cur_slot;
                            } else {
                                const auto rec = display_slot.find( portrait_key );
                                if( rec != display_slot.end() ) {
                                    base_slot = rec->second;
                                }
                            }
                            size_t next;
                            if( base_slot < 0 ) {
                                // 首次切换：从默认槽（1 号或最小编号）开始
                                const int default_slot = std::binary_search( slots.begin(), slots.end(), 1 ) ? 1 : slots.front();
                                next = static_cast<size_t>( std::find( slots.begin(), slots.end(), default_slot ) - slots.begin() );
                            } else {
                                const auto it = std::find( slots.begin(), slots.end(), base_slot );
                                next = ( it == slots.end() ) ? 0 :
                                       ( static_cast<size_t>( it - slots.begin() ) + 1 ) % slots.size();
                            }
                            const int cur = slots[next];
                            display_slot[portrait_key] = cur;
                            SDL_Texture *tex = get_character_expression( portrait_key, cur );
                            if( tex != nullptr ) {
                                ai_portrait_set_temporary_image( d_win, tex );
                                const std::string cur_label =
                                    get_character_expression_label( portrait_key, cur );
                                d_win.set_expression_label( format_expression_badge(
                                            cur_label, "手动" ) );
                                ai_note_portrait_display( portrait_npc->getID().get_value(), cur,
                                                          cur_label, "手动" );
                                update_dialogue_expression_mood( d_win, portrait_npc );
                            }
                        }
                    }
                }
#endif
                ui_manager::redraw();
                return true;
            }

    return false;
}

bool pump_emotion_in_topic_menu( dialogue_window &d_win, npc *npc_actor )
{
    bool close_dlg = false;
    const character_id em_id = npc_actor != nullptr ? npc_actor->getID() : character_id();
    ai_hooks::ai_emotion_pump_and_dispatch( &d_win, em_id, &close_dlg );
    if( close_dlg && npc_actor != nullptr ) {
        const npc_attitude att = npc_actor->get_attitude();
        if( npc_actor->is_enemy() || att == NPCATT_MUG || att == NPCATT_WAIT_FOR_LEAVE ) {
            return true;
        }
    }
    return false;
}

void ai_emotion_refresh_sidebar( npc &who, dialogue_window &d_win )
{
    // 侧栏合并为单行「心情:」：开关开且读到非未来情绪记录时显示第 1 层具体情绪词（如「很生气」），
    // 否则回落 morale 档位词；顺带按当前衰减态重写原版 morale 投影槽，保证数值与情绪一致。
    std::string word;
    nc_color col = c_light_gray;
    ai_emotion_dialogue_mood_display( &who, word, col );
    d_win.set_expression_mood( word, col );
}

void update_dialogue_affection( npc &who, dialogue_window &d_win )
{
    // 普通对话菜单轮询（dialogue::opt 每次进菜单调用）顺带结算并派发已完成的后台情绪评估
    if( ai_emotion_pending_total() > 0 ) {
        pump_emotion_to_messages();
    }
    ai_emotion_refresh_sidebar( who, d_win );
    // 好感派生分与档位口径统一收口在 ai_emotion.cpp，与 prompt 注入保持一致
    d_win.set_affection_score( ai_calc_affection( who.op_of_u ) );
#if defined( TILES )
    // 普通对话菜单刷新立绘：驱动模式 0 总是同步到心情映射目标槽；
    // 模式 1 只在不覆盖正在演出的本轮 AI 标签（cur_source != "AI"）时同步。
    // 手动预设锁槽（portrait_slot >= 0）最高优先，不覆盖。
    if( ai_cfg::get_bool( ai_cfg::OPT_AI_MOOD_AUTO_PORTRAIT ) &&
        ai_cfg::get_bool( ai_cfg::OPT_MULTI_EXPRESSION ) &&
        ai_cfg::get_bool( ai_cfg::OPT_EMOTION_ENABLED ) &&
        who.ai.portrait_slot < 0 ) {
        static const morale_type morale_ai_emotion( "morale_ai_emotion" );
        const int now_turn = to_turn<int>( calendar::turn );
        const ai_emotion_load_result lr = ai_emotion_load_via_path( ai_emotion_path( who ) );
        if( lr.status == ai_emotion_load_status::ok &&
            !ai_emotion_is_from_future( lr.state, now_turn ) ) {
            const std::string portrait_key = who.ai.portrait_id.empty()
                                             ? who.get_name() : who.ai.portrait_id;
            const expression_manifest manifest = load_expression_manifest( portrait_key );
            const std::vector<expression_slot_info> infos =
                collect_expression_slot_infos( portrait_key, manifest );
            if( !infos.empty() ) {
                const int npc_id = who.getID().get_value();
                int cur_slot = -1;
                std::string cur_label;
                std::string cur_source;
                ai_get_portrait_display( npc_id, cur_slot, cur_label, cur_source );
                const int drive_mode = ai_cfg::get_int( ai_cfg::OPT_PORTRAIT_DRIVE_MODE );
                const bool can_sync = drive_mode == 0 || cur_source != "AI";
                if( can_sync ) {
                    const ai_emotion_state pv = ai_emotion_preview_state(
                                                    lr.state, now_turn, std::max( 1, to_turns<int>( 1_hours ) ) );
                    const int target = ai_pick_mood_portrait_slot(
                                           infos, pv.mood, pv.mood_intensity,
                                           who.get_morale_level_excluding( morale_ai_emotion ),
                                           who.get_morale_level(), manifest.default_slot );
                    if( target >= 0 && ( target != cur_slot || cur_source != "心情" ) ) {
                        if( SDL_Texture *tex = get_character_expression( portrait_key, target ) ) {
                            if( ai_portrait_set_temporary_image( d_win, tex ) ) {
                                const std::string label =
                                    get_character_expression_label( portrait_key, target );
                                d_win.set_expression_label(
                                    format_expression_badge( label, "心情" ) );
                                ai_note_portrait_display( npc_id, target, label, "心情" );
                            }
                        }
                    }
                }
            }
        }
    }
#endif
}

void on_dialogue_response_morale( npc &np, const talk_effect_t &eff, bool success,
                                  talk_trial_type trial_type, dialogue_window *d_win )
{
    if( !ai_cfg::get_bool( ai_cfg::OPT_EMOTION_ENABLED ) ) {
        return;
    }
    static const morale_type morale_chat( "morale_chat" );
    static const morale_type morale_chat_uncaring( "morale_chat_uncaring" );
    static const morale_type morale_support( "morale_support" );
    static const morale_type morale_moodswing( "morale_moodswing" );

    const int now_turn = to_turn<int>( calendar::turn );
    const ai_emotion_load_result lr = ai_emotion_load_via_path( ai_emotion_path( np ) );
    const ai_emotion_state st = lr.status == ai_emotion_load_status::ok ? lr.state : ai_emotion_state{};
    ai_emotion_sync_npc_morale( np, st, now_turn );

    // 识别原版闲聊：effect 列表里含 talk_function::morale_chat_activity
    bool is_chat = false;
    for( const talk_effect_fun_t &e : eff.effects ) {
        if( e.get_raw_func() == &talk_function::morale_chat_activity ) {
            is_chat = true;
            break;
        }
    }

    const char *npc_pron = np.male ? "他" : "她";
    if( is_chat ) {
        // (A) 原版闲聊按当前合成心情（含投影与其它原版来源）加减士气
        const int m = np.get_morale_level();
        if( m >= 10 ) {
            np.add_morale( morale_chat, 5, 10, 2_hours, 1_hours, false );
        } else if( m <= -10 ) {
            np.add_morale( morale_chat_uncaring, -6, -15, 2_hours, 1_hours, false );
            // (C) 心情差时给一条冷淡旁白提示
            if( d_win != nullptr ) {
                if( m <= -20 ) {
                    d_win->add_to_history(
                        string_format( _( "%s此刻心情很差，只是勉强应付着你的搭话。" ), npc_pron ),
                        c_light_red );
                } else {
                    d_win->add_to_history(
                        string_format( _( "%s兴致不高，回应有些敷衍。" ), npc_pron ), c_yellow );
                }
            }
        }
        return;
    }

    // (B) 原版夸/哄/损等社交话术：排除闲聊后按 trial 类型与 opinion 方向小幅加减士气
    const bool has_opinion = eff.opinion.trust != 0 || eff.opinion.value != 0 ||
                             eff.opinion.fear != 0 || eff.opinion.anger != 0;
    const bool social_trial = trial_type == TALK_TRIAL_LIE || trial_type == TALK_TRIAL_PERSUADE ||
                              trial_type == TALK_TRIAL_INTIMIDATE;
    if( !social_trial && !has_opinion ) {
        return;
    }
    if( trial_type == TALK_TRIAL_INTIMIDATE ) {
        if( success ) {
            np.add_morale( morale_moodswing, -4, -8, 60_minutes, 30_minutes, false );
        } else {
            np.add_morale( morale_moodswing, -3, -8, 60_minutes, 30_minutes, false );
        }
        return;
    }
    const bool pos = ( eff.opinion.trust > 0 || eff.opinion.value > 0 ) && eff.opinion.anger <= 0;
    const bool neg = eff.opinion.trust < 0 || eff.opinion.value < 0 || eff.opinion.anger > 0;
    if( pos ) {
        if( success ) {
            np.add_morale( morale_support, 5, 10, 60_minutes, 30_minutes, false );
        } else {
            np.add_morale( morale_moodswing, -3, -8, 60_minutes, 30_minutes, false );
        }
    } else if( neg ) {
        np.add_morale( morale_moodswing, -5, -12, 60_minutes, 30_minutes, false );
    } else if( trial_type == TALK_TRIAL_PERSUADE || trial_type == TALK_TRIAL_LIE ) {
        if( success ) {
            np.add_morale( morale_support, 4, 10, 60_minutes, 30_minutes, false );
        } else {
            np.add_morale( morale_moodswing, -4, -10, 60_minutes, 30_minutes, false );
        }
    }
}

void polish_dialogue_response( dialogue &d, dialogue_window &d_win, std::string &challenge )
{
    npc *polish_speaker = d.actor( true )->get_npc();
    if( ai_cfg::get_bool( ai_cfg::OPT_POLISH_ENABLED ) && polish_speaker != nullptr &&
        !d_win.is_computer && !d_win.is_not_conversation ) {
        network::RequestId requ_id = network::start_pollinations_request(
                                         build_prompt( *polish_speaker ), "npc说：" + challenge );
        const ai_wait_status polish_wait =
            ai_wait_request_with_esc( requ_id, &d_win, _( "正在润色回复" ) );
        if( polish_wait == ai_wait_status::completed ) {
            const network::RequestResult result = network::get_result( requ_id );
            const std::string polished = network::parse_pollinations_response(
                                             result.response_body,
                                             ai_cfg::get_bool( ai_cfg::OPT_SHOW_TOKEN_USAGE ) );
            {
                std::ofstream log( ai_chat_log_path(), std::ios::app );
                if( log.is_open() ) {
                    log << "\n[润色 http " << result.http_code << "]";
                    if( polished.empty() ) {
                        log << " 解析为空 " << ai_elapsed_text( result.elapsed_ms )
                            << "，原始响应：\n" << result.response_body << "\n";
                    } else {
                        log << " 正常解析 " << ai_elapsed_text( result.elapsed_ms ) << "\n";
                    }
                }
            }
            if( !polished.empty() ) {
                challenge = polished;
            } else {
                // 请求失败时保留原回复，避免把 NPC 的台词清空
                add_msg( m_bad, string_format( _( "AI润色返回异常（HTTP %d）：%s" ),
                                               result.http_code,
                                               result.response_body.substr( 0, 200 ) ) );
            }
            network::release_request( requ_id );
        } else if( polish_wait == ai_wait_status::cancelled ) {
            const network::RequestResult result = network::get_result( requ_id );
            {
                std::ofstream log( ai_chat_log_path(), std::ios::app );
                if( log.is_open() ) {
                    log << "\n[润色] [已取消] "
                        << ai_elapsed_text( result.elapsed_ms ) << "\n";
                }
            }
            network::release_request( requ_id );
            // 取消润色：保留原回复 challenge，不弹错误提示
        } else {
            const network::RequestResult result = network::get_result( requ_id );
            {
                std::ofstream log( ai_chat_log_path(), std::ios::app );
                if( log.is_open() ) {
                    log << "\n[润色 http " << result.http_code << "] 请求失败 "
                        << ai_elapsed_text( result.elapsed_ms );
                    if( !result.error_message.empty() ) {
                        log << "：" << result.error_message;
                    }
                    log << "\n";
                }
            }
            add_msg( m_bad, result.response_body );
            network::release_request( requ_id );
        }
    }

}

void pump_background( bool on_game_turn )
{
    network::pump_background();
    ai_poll_background_tasks();
    ai_proactive_poll();
    // 关闭对话窗口后由主循环周期驱动情绪裁判结算；无任务时不调用，零额外开销
    if( ai_emotion_pending_total() > 0 ) {
        pump_emotion_to_messages();
    }
    if( on_game_turn ) {
        ai_proactive_on_turn();
    }
}

bool tick_proactive_toast()
{
    if( ai_proactive_tick() ) {
        g->invalidate_main_ui_adaptor();
        ui_manager::redraw_invalidated();
        refresh_display();
        return true;
    }
    return false;
}

void reset_session_tasks()
{
    ai_clear_background_tasks();
    // 切档/读档时取消未完成的情绪裁判请求并清空未发队列，避免跨档串数据
    ai_emotion_clear_tasks();
}

void shutdown()
{
    ai_clear_background_tasks();
    network::cleanup();
}

void on_trade_completed( npc &np, int paid_cents, int got_cents )
{
    ai_note_social( np, ai_social_kind::trade, paid_cents, got_cents );

    // C 菜单交易后 NPC 不会 say()，金额无处显示；成交当场输出并标记，say() 只留前缀不重复
    std::string amt;
    if( paid_cents > 0 && got_cents > 0 ) {
        amt = string_format( "以价值$%.2f的物品换得价值$%.2f的物品", paid_cents / 100.0, got_cents / 100.0 );
    } else if( paid_cents > 0 ) {
        amt = string_format( "付出了价值$%.2f的物品", paid_cents / 100.0 );
    } else if( got_cents > 0 ) {
        amt = string_format( "换得价值$%.2f的物品", got_cents / 100.0 );
    }
    if( !amt.empty() ) {
        add_msg( "你与%s交易后：%s", np.get_name(), amt );
        ai_mark_social_value_shown( np );
    }
}

void note_trade_social( dialogue &d, int paid_cents )
{
    npc *who = d.actor( true )->get_npc();
    if( who == nullptr ) {
        who = d.actor( false )->get_npc();
    }
    if( who != nullptr ) {
        ai_note_social( *who, ai_social_kind::trade, paid_cents );
    }
}

std::string on_npc_say( const npc &who, std::string &spoken_line )
{
    std::string social_prefix;
    const std::optional<ai_social_record> social = ai_take_social( who, 5 );
    if( social ) {
        social_prefix = who.get_name() +
                        ( social->kind == ai_social_kind::trade ? "交易后" : "对话后" );
        if( social->kind == ai_social_kind::trade && !social->value_shown ) {
            if( social->paid_cents > 0 && social->got_cents > 0 ) {
                spoken_line += string_format( "以价值$%.2f的物品换得价值$%.2f的物品",
                                              social->paid_cents / 100.0,
                                              social->got_cents / 100.0 );
            } else if( social->paid_cents > 0 ) {
                spoken_line += string_format( "付出了价值$%.2f的物品",
                                              social->paid_cents / 100.0 );
            } else if( social->got_cents > 0 ) {
                spoken_line += string_format( "换得价值$%.2f的物品",
                                              social->got_cents / 100.0 );
            }
            // 只在真正拼了金额短语时消费掉它；paid=got=0 的纯赠予无短语可消费。
            if( social->paid_cents > 0 || social->got_cents > 0 ) {
                ai_mark_social_value_shown( who );
            }
        }
    }
    return social_prefix;
}

} // namespace ai_hooks

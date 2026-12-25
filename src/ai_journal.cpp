#include "ai_internal.h"

#include <algorithm>
#include <ctime>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "ai_cfg.h"
#include "ai_context.h"
#include "ai_util.h"
#include "avatar.h"
#include "calendar.h"
#include "dialogue_win.h"
#include "npc.h"
#include "options.h"
#include "string_formatter.h"
#include "translations.h"

// ===== 过程总结（Batch 2C）：独立模型配置 + 采样/摘要写入 _journal.txt（从 npctalk.cpp 迁出）=====

namespace
{
// 过程总结自动检查的会话标记：talk_to 开场重置，do_free_chat 每句重进也只检查一次。
bool g_ai_journal_auto_checked = false;
} // namespace

bool ai_journal_is_auto_checked()
{
    return g_ai_journal_auto_checked;
}

void ai_journal_mark_auto_checked( bool v )
{
    g_ai_journal_auto_checked = v;
}

void ai_journal_reset_auto_checked()
{
    g_ai_journal_auto_checked = false;
}


// 过程总结模型配置：四项独立读取，不沿用对话/压缩的地址、密钥、模型。
// 地址或模型名为空视为未配置；no_fallback 防止 network 回落到通用配置。
bool ai_journal_config( network::RequestConfig &cfg, std::string &missing )
{
    cfg.base_url = ai_cfg::get_string( ai_cfg::OPT_JOURNAL_API_URL );
    cfg.api_key = ai_cfg::get_string( ai_cfg::OPT_JOURNAL_API_KEY );
    cfg.model = ai_cfg::get_string( ai_cfg::OPT_JOURNAL_MODEL );
    cfg.temperature = ai_cfg::get_float( ai_cfg::OPT_JOURNAL_TEMPERATURE );
    cfg.no_fallback = true;
    // 思考模式由「过程总结思考模式」独立控制：默认 0=关闭，
    // 显式带 "thinking":{"type":"disabled"}，避免 deepseek-flash 输出混入上千 reasoning token；
    // 换成不认 thinking 字段的服务时改选 1=不发送 即可。
    ai_apply_thinking_mode( cfg, ai_cfg::get_int( ai_cfg::OPT_JOURNAL_THINKING ),
                            ai_cfg::get_int( ai_cfg::OPT_JOURNAL_EFFORT ) );
    if( cfg.base_url.empty() ) {
        missing = "过程总结API地址";
        return false;
    }
    if( cfg.model.empty() ) {
        missing = "过程总结模型名称";
        return false;
    }
    return true;
}

// 过程总结日志：统一走 ai_chat_log_path()，只记模型名/状态/耗时/用量/正文，绝不写密钥。
void ai_journal_log( const std::string &line )
{
    std::ofstream log( ai_chat_log_path(), std::ios::app );
    if( log.is_open() ) {
        log << line << "\n";
    }
}

// 过程总结专用提炼 Prompt：只依据带时间戳的游戏消息，第三人称客观简报，100–180 字。
std::string ai_journal_system_prompt( const std::string &player_name )
{
    return "【任务】\n"
           "你是过程记录员。根据下面给出的带时间戳的游戏消息，写一段该时间段的客观经历简报。\n"
           "\n"
           "【写法】\n"
           "用第三人称、客观简报口吻；以「" + player_name + "」称呼玩家，不出现「你」「我」「NPC」「AI」。\n"
           "只概括该时间段内发生的过程事件：战斗、伤病变化、探索地点、制造/读书/搜刮成果、关键交易或交互、环境突变。\n"
           "同类衣物、食物、种子、杂物或尸体请合并归纳为「多种衣物/食品/种子/多具丧尸尸体」，严禁逐件罗列物品名称清单。\n"
           "把同一件事的多条消息合并成一句，按时间顺序叙述；不要逐条复述消息原文。\n"
           "\n"
           "【严禁】\n"
           "严禁编造输入里没有出现的人物、地点、物品、数量或结果；不确定的细节不写。\n"
           "不写心理活动、不写对话台词、不写评价与建议。\n"
           "\n"
           "【格式】\n"
           "只输出一段中文正文，不要标题、不要列表、不要 Markdown、不要解释。\n"
           "总字数严格控制在 100–180 字。";
}


// 采样 [min_turn, max_turn] 并在有效事件足够时调用独立模型总结，成功则追加 _journal.txt。
// min_lines：自动=5（不足 5 条暂不总结也不推进游标），手动=1（测试时只要有有效事件就总结）。
// 失败（HTTP/解析/写盘）绝不推进游标；全部为噪声时仅推进游标避免重复空扫。
ai_journal_run_result ai_journal_summarize( npc &who, int min_turn, int max_turn,
        bool manual, int min_lines, dialogue_window *d_win )
{
    ai_journal_run_result out;
    const std::string trigger = manual ? "手动" : "自动";
    network::RequestConfig cfg;
    std::string missing;
    if( !ai_journal_config( cfg, missing ) ) {
        ai_journal_log( "[过程摘要] 未配置，跳过（缺少「" + missing + "」）" );
        out.skipped_unconfigured = true;
        out.ui_text = "未配置「" + missing + "」，已跳过过程总结。";
        return out;
    }
    out.sample = ai_sample_messages_in_range( min_turn, max_turn, who );
    out.model = cfg.model;
    {
        // 用 string_format 而非 stream << int：全局 locale 带千分位分组会把回合号写成 31,585,696
        const std::string sample_line = string_format(
            "[过程采样] 触发=%s 回合区间=[%d, %d] 窗口=[%d, %d] 原始=%d 清洗保留=%d 截断=%s",
            trigger.c_str(), min_turn, max_turn,
            out.sample.window_min_turn, out.sample.window_max_turn,
            out.sample.raw_in_range_count, out.sample.kept_count,
            out.sample.truncated ? "是" : "否" );
        ai_journal_log( sample_line );
    }
    if( out.sample.raw_in_range_count == 0 ) {
        out.no_events = true;
        ai_journal_log( "[过程摘要] 该时间段无游戏消息，跳过" );
        out.ui_text = "该时间段内没有游戏消息，未生成总结。";
        return out;
    }
    if( out.sample.kept_count == 0 ) {
        // 全为噪声：只推进游标，避免下次重复空扫（不写块）
        if( !ai_journal_append( who, max_turn, 0, 0, "" ) ) {
            out.failed = true;
            out.error = "写入 _journal.txt 失败";
            out.ui_text = "写入过程总结日志失败（游标未推进）。";
            return out;
        }
        out.no_events = true;
        ai_journal_log( string_format( "[过程摘要] 采样全部为噪声，仅推进游标 → %d", max_turn ) );
        out.ui_text = string_format( "采样原始 %d 条，清洗后全部为噪声；已推进游标至 %d。",
                                     out.sample.raw_in_range_count, max_turn );
        return out;
    }
    if( out.sample.kept_count < min_lines ) {
        out.too_few = true;
        ai_journal_log( string_format( "[过程摘要] 有效事件 %d 条，不足 %d 条，暂不总结，游标不变",
                                       out.sample.kept_count, min_lines ) );
        out.ui_text = string_format( "采样原始 %d 条，清洗保留 %d 条（不足 %d 条），暂不总结。",
                                     out.sample.raw_in_range_count, out.sample.kept_count, min_lines );
        return out;
    }

    const std::string player_name = get_player_character().get_name();
    const std::string sys = ai_journal_system_prompt( player_name );
    const std::string header = ai_journal_block_header( out.sample.covered_min_turn,
                               out.sample.covered_max_turn );
    std::string user = "【时间段】" + header + "\n";
    user += "【游戏消息】（每行「- [时刻 | 回合 N] 正文」，按时间升序）\n";
    user += out.sample.formatted_text + "\n";
    if( out.sample.truncated ) {
        user += "（注：记录过多，仅保留该时间段末尾的最新部分。）\n";
    }
    user += "请只依据以上消息，写这段经历的客观简报（100–180 字）。";

    network::RequestId jid = network::start_pollinations_request( sys, {}, user, cfg );
    std::string raw;
    int p_tok = 0;
    int c_tok = 0;
    std::string finish_reason;
    const ai_wait_status jwait = ai_wait_request_with_esc( jid, d_win, _( "正在总结近期经历" ) );
    if( jwait == ai_wait_status::completed ) {
        const network::RequestResult res = network::get_result( jid );
        out.http_code = res.http_code;
        out.elapsed_ms = res.elapsed_ms;
        raw = ai_strip_think_tags(
                  network::parse_pollinations_response( res.response_body, false, &p_tok, &c_tok,
                          nullptr, nullptr, &finish_reason ) );
        ai_log_finish_reason( "[过程摘要]", finish_reason );
        {
            std::ofstream log( ai_chat_log_path(), std::ios::app );
            if( log.is_open() ) {
                log << "[过程摘要] [" << cfg.model << "] [http " << res.http_code << "] ";
                if( raw.empty() ) {
                    log << "解析为空 " << ai_elapsed_text( res.elapsed_ms )
                        << "，原始响应：" << res.response_body.substr( 0, 200 ) << "\n";
                } else {
                    log << "正常解析 " << ai_elapsed_text( res.elapsed_ms ) << "\n";
                }
            }
        }
        network::release_request( jid );
    } else if( jwait == ai_wait_status::cancelled ) {
        const network::RequestResult res = network::get_result( jid );
        out.http_code = res.http_code;
        out.elapsed_ms = res.elapsed_ms;
        out.cancelled = true;
        out.failed = true;
        out.error = "已取消";
        {
            std::ofstream log( ai_chat_log_path(), std::ios::app );
            if( log.is_open() ) {
                log << "[过程摘要] [" << cfg.model << "] [已取消] "
                    << ai_elapsed_text( res.elapsed_ms ) << "\n";
            }
        }
        network::release_request( jid );
        out.ui_text = "已取消过程总结，游标未推进。";
        return out;
    } else {
        const network::RequestResult res = network::get_result( jid );
        out.http_code = res.http_code;
        out.elapsed_ms = res.elapsed_ms;
        out.failed = true;
        out.error = res.error_message.empty() ? "请求失败" : res.error_message;
        {
            std::ofstream log( ai_chat_log_path(), std::ios::app );
            if( log.is_open() ) {
                log << "[过程摘要] [" << cfg.model << "] [http " << res.http_code << "] 请求失败 "
                    << ai_elapsed_text( res.elapsed_ms );
                if( !res.error_message.empty() ) {
                    log << "：" << res.error_message;
                }
                log << "\n";
            }
        }
        network::release_request( jid );
        out.ui_text = "过程总结请求失败，游标未推进。";
        return out;
    }
    // 去掉首尾空白/换行；空则视为解析失败
    const size_t b = raw.find_first_not_of( " \t\r\n" );
    if( b == std::string::npos ) {
        out.failed = true;
        out.error = "模型返回为空";
        ai_journal_log( "[过程摘要] 解析为空，游标未推进" );
        out.ui_text = "过程总结解析为空，游标未推进。";
        return out;
    }
    const size_t e = raw.find_last_not_of( " \t\r\n" );
    out.summary = raw.substr( b, e - b + 1 );
    out.header = header;
    out.prompt_tokens = p_tok;
    out.completion_tokens = c_tok;
    ai_journal_log( string_format( "[过程摘要] usage：输入 %d / 输出 %d（共 %d）",
                                   p_tok, c_tok, p_tok + c_tok ) );
    ai_journal_log( "[过程摘要] 正文：\n" + out.summary );
    if( !ai_journal_append( who, max_turn, out.sample.covered_min_turn,
                            out.sample.covered_max_turn, out.summary ) ) {
        out.failed = true;
        out.error = "写入 _journal.txt 失败";
        ai_journal_log( "[过程摘要] 写入失败，游标未推进" );
        out.ui_text = "过程总结写盘失败（游标未推进）。";
        return out;
    }
    out.ok = true;
    ai_journal_log( string_format( "[过程摘要] 已写入 _journal.txt：%s，游标 → %d",
                                   header.c_str(), max_turn ) );
    out.ui_text = string_format( "过程总结完成：原始 %d 条，保留 %d 条，耗时 %.2fs。",
                                 out.sample.raw_in_range_count, out.sample.kept_count,
                                 static_cast<double>( out.elapsed_ms ) / 1000.0 );
    return out;
}

// 自动触发：每场对话最多一次（由 g_ai_journal_auto_checked 控制），距上次采样 >= 30 分钟才动手。
// 首次无记录时不拿 start_turn=1 写块头，窗口封顶最近 2 小时；已有记录时从 last+1 起、同样封顶 2 小时。
// 返回 true 表示请求被玩家按 ESC 取消（游标未推进，调用方退回输入循环）。
bool ai_journal_auto_check( npc &who, dialogue_window *d_win )
{
    const int now = to_turn<int>( calendar::turn );
    const ai_journal_file jf = ai_journal_load( who );
    const int last = jf.last_sampled_turn;
    const int interval = to_turns<int>( 30_minutes );
    if( last > 0 && now - last < interval ) {
        ai_journal_log( string_format( "[过程摘要] 距上次采样不足 30 分钟，跳过（上次=%d，现在=%d）",
                                       last, now ) );
        return false;
    }
    network::RequestConfig cfg;
    std::string missing;
    if( !ai_journal_config( cfg, missing ) ) {
        ai_journal_log( "[过程摘要] 未配置，跳过（缺少「" + missing + "」）" );
        return false;
    }
    const int two_hours = to_turns<int>( 2_hours );
    const int min_turn = last > 0 ? std::max( last + 1, now - two_hours ) : now - two_hours;
    if( min_turn > now ) {
        return false;
    }
    const ai_journal_run_result r = ai_journal_summarize( who, min_turn, now, false, 5, d_win );
    return r.cancelled;
}


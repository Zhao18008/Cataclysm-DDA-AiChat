#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "calendar.h"
#include "color.h"

class Character;
struct itype;
class npc;
struct npc_personality;
namespace Messages
{
struct recent_message;
}

// 玩家与 NPC 的最近一次社交互动（进程内全局，不写存档）。
// key = npc->getID().get_value()，避免用指针（重载/读档后失效）。
enum class ai_social_kind : int {
    dialog,
    trade
};

struct ai_social_record {
    ai_social_kind kind = ai_social_kind::dialog;
    int turn = 0;         // to_turn<int>( calendar::turn )
    int paid_cents = 0;   // trade：玩家付出的物品估值（美分）；dialog：0
    int got_cents = 0;    // trade：玩家获得的物品估值（美分）；dialog：0
    bool value_shown = false; // 金额短语是否已输出过（只输出一次，前缀保留到过期）
};

extern std::map<int, ai_social_record> g_ai_social_log;

// 士气（morale）语义档位词。阈值为本项目自定义，不再照 mood_faces.json 的官方分档。
// 供 AI 上下文描述与多表情立绘选图共用；-9~9 返回「感到平静」（语义上是「无情绪」中间层），
// -19~-10 为「感到不悦」。档位词需与图片文件名末尾的情绪词一致。
std::string morale_word( int m );
// 四维性格档位词（与 npc_state_to_string 共用同一份词表，不另起映射）：
// dim_index 0 攻击性 / 1 勇敢 / 2 收集癖 / 3 利他；v 先 clamp 到 -10~10 再取词。
const char *ai_personality_word( int dim_index, int v );
// 四维性格定性串（不带数字，供情绪裁判上下文用）：
// 「攻击性：<词>、勇敢：<词>、收集癖：<词>、利他：<词>」
std::string ai_npc_personality_qualitative( const npc_personality &p );
// 档位显示色：按 morale_word 的档位词映射，正向绿 / 中间灰 / 负向红（同 mood_faces.json 语义）。
// 只用于 UI 显示，绝不拼进 AI 提示词或选图匹配——那些走无色的 morale_word。
nc_color morale_word_color( int m );

// 埋点：记录一次社交互动。对话结束的 dialog 记录不会覆盖近期（5 turn 内）的 trade 记录。
void ai_note_social( const npc &who, ai_social_kind kind, int paid_cents, int got_cents = 0 );
// 窥视不删：返回该 NPC 在 max_turn_age 个 turn 内的最近记录，但不清除，
// 前缀保留到过期，使同一次对话/交易中 NPC 说的多句话都带同一标注；
// 金额短语只输出一次，由 value_shown 标记（见 ai_mark_social_value_shown）。
// 超期或无记录返回空；发现记录超期时顺手清掉它，避免过期记录留在表里无限增长。
std::optional<ai_social_record> ai_take_social( const npc &who, int max_turn_age );
// 标记该 NPC 的近期记录的金额短语已输出过，之后不再重复追加金额。
// 找不到记录时什么都不做。
void ai_mark_social_value_shown( const npc &who );

// player_input 用于按需展开现场明细（如玩家问起地面/尸体时才列尸体种类）
// journal_covered_turn > 0 时，「# 近期见闻」只保留回合晚于该值的即时消息（过程总结已覆盖的部分不重复注入）；
// 传 0 时行为与原样完全一致。
// update_baseline = false 时只读快照，不修改任何 ai_last_* / ai_last_scene_turn 基线字段
// （供主动发言等旁路调用，避免吞掉正式对话的「与上次交谈时相比」基线）。
std::string build_scene_snapshot( npc &who, const std::string &player_input,
                                  int journal_covered_turn = 0, bool update_baseline = true );
std::string lookup_game_facts( const std::string &input );
// 重载：把「你了解的相关事物」实际命中的物品 itype 收集起来，供「最近吃过的食物」去重
std::string lookup_game_facts( const std::string &input, std::set<const itype *> *matched_types );
// 重载：exclude_types 里的物品已由「你身边的物品」段注入，这里跳过以免重复占位
std::string lookup_game_facts( const std::string &input, std::set<const itype *> *matched_types,
                               const std::set<const itype *> *exclude_types );
// 玩家点名提到穿戴 / 手持 / 脚下可见的具体物品时，优先注入该物品完整描述与内含护甲/附件，
// 不展开整张穿着清单。matched_types 收集命中的物品 itype 供百科段去重。
std::string lookup_equipped_details( const std::string &input, npc &who,
                                     std::set<const itype *> *matched_types = nullptr );

// 玩家（zhao）穿着明细是否包含贴身内层。默认 false——明细按主语展开给玩家看时，
// 默认不暴露 zhao 的贴身内层（护齿牙套/潜水短裤等），与「外观可见」防透视口径一致。
constexpr bool INCLUDE_PLAYER_INNER_IN_DETAIL = false;

// 本轮「穿着明细」的展开状态，供 ai_equipment_desc_for_input 做单目标收束与跨块去重。
// 由 do_free_chat 在调用 lookup_worn_details 时填充。
struct ai_worn_detail_ctx {
    bool triggered = false;                // 本轮是否实际输出了穿着明细块
    bool show_npc = false;                 // 是否展开 # 你自己的穿着明细
    bool show_player = false;              // 是否展开 # zhao的穿着明细
    // 明细中「实际打印过 description」的条目键（role|type_id / role|base_name）。
    // 只列名称、没印描述的条目不得入此集合，否则会误删 # 提及装备说明 里真正需要的描述。
    std::set<std::string> emitted_desc_keys;
};

// 按当前轮 [user] 主语判定穿着明细展开对象（仅穿着明细触发时调用）。
// has_both（咱们/我们/双方…）或同时含你+我 → 双方；仅你 → npc；仅我 → player；都未命中 → 默认仅 npc。
void ai_worn_detail_targets( const std::string &input, bool &show_npc, bool &show_player );

// 无状态回看：从对话历史取紧邻上一条 user 消息（去掉时间戳前缀），仅当它带合法时间戳、
// 且距当前时刻在 max_minutes 游戏分钟内才返回，否则返回空串。供追问装备描述复用匹配逻辑，
// 不依赖任何跨轮缓存（读档/切档/换角色天然失效）。
std::string ai_recent_prev_user_input( const npc &who, int max_minutes = 30 );

// 关键词触发装备描述注入：仅扫描当前这一轮 [user] 原文，按需向 [dynamic] 注入命中的
// 装备结构描述（去重、限流、UTF-8 安全截断）。本轮 0 命中且原文命中追问词时，
// 用 prev_user_input（由 ai_recent_prev_user_input 取得）无状态复跑一次匹配逻辑。
// detail_ctx 传入本轮穿着明细状态，用于单目标收束、跨块去重与跨角色同描述合并。
std::string ai_equipment_desc_for_input( const std::string &player_input, npc &who,
                                         const std::string &prev_user_input,
                                         const ai_worn_detail_ctx &detail_ctx = {} );

// 玩家问「怎么做 / 材料 / 配方」时，从配方表取该物品的制作信息（材料清单与技能要求）。
// 与 lookup_game_facts 分工：那边答「这是什么」，这边答「怎么做」，两段不混排。
std::string lookup_crafting_facts( const std::string &input );

// 玩家输入提到该角色的技能/特性/专长时，注入对应详情（概览在 stats_to_string 里常驻）。
// simplified = true 用于玩家侧：泛指展开时只列非 0 级技能（专长两侧都列）。
// owner 用于标题归属（「你自己」/「玩家」），两侧各调一次时便于模型区分是谁的能力。
std::string lookup_character_details( const std::string &input, Character &c, bool simplified,
                                      const std::string &owner );

// 玩家问起穿着（泛指或点名某件）时，展开衣物明细。
// owner 用于标题归属（「你自己」/「玩家」）；with_desc = true 时逐件附上物品描述（只给 NPC 侧用）。
// role（0=npc, 1=player）用于构造与 ai_equipment_desc_for_input 一致的去重键。
// include_inner = false 时过滤掉「内层遮挡 / 纯贴身层」（复用外观可见集合），并动态改标题与计数。
// emitted_desc_keys 输出本轮实际打印过 description 的条目键，供 # 提及装备说明 跨块去重。
std::string lookup_worn_details( const std::string &input, Character &c, const std::string &owner,
                                 bool with_desc, int role, bool include_inner,
                                 std::set<std::string> *emitted_desc_keys = nullptr );

// 玩家问起吃喝时，从近期消息日志还原该角色最近吃了什么，回查物品表补描述与口感。
// 食物入口即销毁，没有物品对象可查，唯一痕迹是消息窗口里的「吃下/喝下」行。
// owner 用于标题归属；with_desc = true 只给 NPC 侧（玩家自己吃的只列名字）。
std::string lookup_eaten_details( const std::string &input, Character &c, const std::string &owner,
                                  bool with_desc = false,
                                  const std::set<const itype *> *already_listed = nullptr );

// 玩家问起随身物品时展开背包明细（不含穿着/手持，避免与穿着段重复）。
std::string lookup_carry_details( const std::string &input, Character &c, const std::string &owner,
                                  bool with_desc = false );

// 玩家问起状态效果（泛指或点名）时，注入效果的官方说明。
std::string lookup_effect_details( const std::string &input, Character &c, const std::string &owner,
                                   bool with_desc = false );

// 玩家指着现场生物提问（「那是什么/好对付吗」）时，注入可见生物的类型描述。
std::string lookup_creature_details( const std::string &input, npc &who,
                                     const std::string &owner );

// 食物状态标签（陈旧/热腾腾等）的释义段：检测文本里出现过的标签，返回一段简短说明。
// 由调用方在动态段拼接完成后统一调用一次，只在有标签时返回非空。
std::string food_status_tag_notes( const std::string &items_text );

// AI 可见的时刻标签，如「[第1年 冬 第84日 15:52] 」；不受玩家 24_HOUR 显示设置影响
std::string ai_time_stamp( const time_point &p );
// 解析历史时间戳：新格式「[第N年 季 第M日 HH:MM]」与旧格式「[第M日 HH:MM]」都认；
// 成功返回 true 并输出日号/时/分（年季不参与间隔计算）
bool ai_parse_time_stamp( const std::string &s, int &day, int &hour, int &minute );
// 带年季的扩展解析：新格式输出 year/season_idx(春0 夏1 秋2 冬3)/day/hour/minute 且
// has_year_season = true；旧格式「[第M日 HH:MM]」has_year_season = false、year = season_idx = 0。
// 年季齐全但季节名无法识别时返回 false（避免把无法归类的日期误分桶）。
bool ai_parse_time_stamp_ex( const std::string &s, int &year, int &season_idx, int &day,
                             int &hour, int &minute, bool &has_year_season );

// ===== 时间段游戏消息采样（Batch 2B，供后续过程总结调用） =====

// 区间采样结果。底层读的是 Messages::recent_messages_ex 的消息窗口，该窗口受游戏选项
// MESSAGE_LIMIT 的 pop_front 裁剪：早于 window_min_turn 的消息已不在内存里，采样器看不到
// （不是被清洗规则滤掉，而是窗口里根本没有）。调用方可用 window_min_turn 判断是否有缺口。
// kept_lines 保留的行正文（不含时间/回合前缀），供纯逻辑测试与调用方复用。
struct ai_journal_sample {
    // 逐行「- [时刻 | 回合 N] 正文」，按时间升序，行间以 \n 连接，末尾无换行。
    // 时刻用 ai_scene_time_label()（同天 HH:MM，跨天带日号）。
    std::string formatted_text;
    int raw_in_range_count = 0;  // 区间内原始消息条数（清洗前，含被噪声黑名单滤掉的）
    int kept_count = 0;          // 最终输出行数（清洗、相邻去重、截断之后）
    int covered_min_turn = 0;    // 输出内容覆盖的最小回合；无输出为 0
    int covered_max_turn = 0;    // 输出内容覆盖的最大回合；无输出为 0
    bool truncated = false;      // 是否因条数/字符上限丢弃了较早的记录
    int window_min_turn = 0;     // 当前消息窗口内最早一条的回合（受 MESSAGE_LIMIT 限制）；无消息为 0
    int window_max_turn = 0;     // 当前消息窗口内最晚一条的回合；无消息为 0
    int scanned_max_turn = 0;    // 区间内实际扫描到的原始消息最大回合（全噪声时用于游标推进）
    std::vector<std::string> kept_lines; // 保留行的正文，按回合边界升序
};

// 从当前消息窗口采样 [min_turn, max_turn] 闭区间内的游戏消息，复用「# 近期见闻」的清洗管道
// （去色→噪声黑名单→人称替换→剥符号→尸体截断），NPC 自己的穿/脱衣事件照常保留为普通行。
// 回合 < 0 视为异常时间戳丢弃；回合 0 是合法的游戏起始回合，min_turn <= 0 时纳入。
// 相邻且清洗后正文完全相同的消息合并为一行并标注「（连续×N）」。
// 超限时按回合边界正序切块（head-chunk）：保留从最早回合起的完整回合组，仅当单回合自身超限时
// 在该回合内按行取到上限，置 truncated = true；区间无效（max_turn < min_turn 或 max_turn < 0）返回空结果。
ai_journal_sample ai_sample_messages_in_range( int min_turn, int max_turn, npc &who,
        size_t max_lines = 300, size_t max_chars = 10000 );

// 纯逻辑正序回合边界切块：lines 每行格式为「- [时刻 | 回合 N] 正文」，按回合分组。
// 返回保留的行及是否因上限截断；result.covered_max_turn 为最后保留行的回合。
ai_journal_sample ai_journal_select_head_chunks( const std::vector<std::string> &lines,
        size_t max_lines = 300, size_t max_chars = 10000 );

// 纯逻辑采样元数据：从消息快照计算窗口边界、区间原始条数与已扫描最大回合（不依赖游戏全局状态）。
// 供 ai_sample_messages_in_range 与单测共用，避免采样元数据在后续切块返回时被覆盖丢失。
ai_journal_sample ai_journal_sample_metadata( const std::vector<Messages::recent_message> &all,
        int min_turn, int max_turn );

// 把 head-chunk 结果与采样元数据合并为同一次采样的完整结果（供生产路径与单测共用）。
ai_journal_sample ai_journal_merge_sample_metadata( ai_journal_sample chunk,
        const ai_journal_sample &meta );

// ===== 过程总结日志 ai_memory/<NPC>_journal.txt（独立外置文件，玩家可手改） =====

// 一条过程总结记录（文件里的一个 ==== 块）
struct ai_journal_entry {
    std::string header;   // 块头原文，如「[第2年 春 第2日 10:15 ~ 12:30 | 回合 120100~121450]」
    std::string body;     // 块正文（保留内部换行，首尾空白已去）
    int start_turn = 0;   // 从块头解析出的起始回合；手改后无法解析为 0
    int end_turn = 0;     // 从块头解析出的结束回合；手改后无法解析为 0
};

struct ai_journal_file {
    int last_sampled_turn = 0;              // 文件头「上次采样回合」；文件不存在/缺失为 0
    int format_version = 0;                 // 0=旧版无标记；1=含「# 格式版本: 1」
    std::vector<std::string> gap_notes;     // 头部的「# gap: 回合 X~Y 未在内存窗口内」等注释
    std::vector<ai_journal_entry> entries;  // 按 start_turn 升序（0/0 手改块保留相对顺序）
};

enum class ai_journal_load_status {
    missing,
    ok,
    io_error
};

struct ai_journal_load_result {
    ai_journal_load_status status = ai_journal_load_status::missing;
    ai_journal_file file;
    std::string error;
};

// 读取过程总结日志；带显式状态区分 missing / ok / io_error。
// 解析容错：允许空行、# 注释、缺失块头或 ==== 分隔、多余空白；无法识别的正文原样并入当前块。
ai_journal_load_result ai_journal_load_ex( npc &who );
// 兼容包装：缺失/读失败时返回空结构与游标 0
ai_journal_file ai_journal_load( npc &who );

// 生成块头「[第N年 季 第M日 HH:MM ~ HH:MM | 回合 A~B]」（跨天时两端都带日期）。
std::string ai_journal_block_header( int start_turn, int end_turn );

// 追加一条总结并更新「上次采样回合」（游标只增不减），只保留最近 max_entries 条后原子重写文件。
// body 为空时不追加块，但仍会持久化游标（文件不存在则创建）。读失败/外部修改冲突/写失败返回 false。
bool ai_journal_append( npc &who, int new_last_sampled_turn, int start_turn, int end_turn,
                        const std::string &body, size_t max_entries = 20,
                        const std::vector<std::string> &gap_notes = {} );

// 按 start_turn 有序插入/替换有交集的旧块，并更新游标；返回是否成功写盘。
bool ai_journal_upsert( npc &who, int new_last_sampled_turn, int start_turn, int end_turn,
                        const std::string &header, const std::string &body, size_t max_entries,
                        const std::vector<std::string> &gap_notes = {},
                        bool *out_replaced = nullptr );

// 取最近 max_entries 条总结拼成可注入 Prompt 的文本（按时间升序，块间空行分隔），
// 总字符数不超过 max_chars（Unicode 字符，中文算 1）；最新一条超长时截断并加「…」。
// now_turn > 0 时跳过 start_turn > now_turn 的未来块（回档过滤）；0/0 旧/手改块保留。
std::string ai_journal_recent_text( npc &who, size_t max_entries = 3, size_t max_chars = 1200,
                                    int now_turn = 0 );

// 纯逻辑：在保留块头预算后按中文句末/分句标点截断正文并补「…」，供主动发言兜底注入。
std::string ai_journal_proactive_excerpt( const std::string &header, const std::string &body,
        size_t max_chars = 300 );

// 纯逻辑：输出清洗与轻量校验。返回清洗后的正文；校验失败返回空串并在 reason 写原因。
// 轻微偏离 100–180 字（10–400 内）仅记日志告警正常接受。
std::string ai_journal_sanitize_and_validate( const std::string &raw,
        const std::string &finish_reason, std::string &reason );

// 纯逻辑：解析块头中的回合区间（兼容半角/全角逗号千分位，防 int 溢出）。
void ai_journal_parse_header( const std::string &header, int &start_turn, int &end_turn );

// 纯逻辑：从文件文本解析过程总结日志（供单测直接覆盖解析容错）。
ai_journal_file ai_journal_parse_text( const std::string &text );

// 纯逻辑：把过程总结日志序列化为纯文本（classic locale，写盘前供单测覆盖）。
std::string ai_journal_serialize_text( const ai_journal_file &jf, const std::string &npc_name,
                                       int npc_id );

// 纯逻辑：现有块区间是否已连续覆盖 [min_turn, max_turn]。
bool ai_journal_range_is_covered( const std::vector<ai_journal_entry> &entries,
                                  int min_turn, int max_turn );

// 纯逻辑：MESSAGE_LIMIT 窗口缺口注释；无缺口返回空串。
std::string ai_journal_window_gap_note( int min_turn, int window_min_turn );

// 纯逻辑：取实际扫描到的最大回合（全噪声时用于游标推进；无有效回合返回 0）。
int ai_journal_scanned_max_turn( const std::vector<int> &turns );

// 纯逻辑：按路径执行一次「读 → 校验 → 合并/替换 → 原子写」，返回是否落盘。
// 供单测覆盖 io_error 拒写、外部修改检测与原子写（不依赖 npc/游戏全局状态）。
bool ai_journal_write_via_path( const std::filesystem::path &path,
                                const std::string &npc_name, int npc_id,
                                int new_last_sampled_turn, int start_turn, int end_turn,
                                const std::string &header, const std::string &body,
                                size_t max_entries, const std::vector<std::string> &gap_notes,
                                bool *out_replaced = nullptr );

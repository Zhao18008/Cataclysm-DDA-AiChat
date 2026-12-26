#include "ai_util.h"

#include "npc.h"

// 是否有玩家自定义人设：优先自由对话专用提示词，其次非默认润色模板的 AI 人设
// （ai_is_default_polish_template 已把空串、新版 basic_prompt、旧存档里持久化的旧版 basic_prompt 都算默认）
bool ai_npc_has_custom_persona( const npc &who )
{
    if( !who.ai.ai_free_chat_prompt.empty() ) {
        return true;
    }
    return !ai_is_default_polish_template( who.ai.ai_prompt );
}

// 从一行描述里取括号内的档位词：全角括号各占 3 字节 UTF-8，半角括号各占 1 字节。
// 原版 opinion_text() 的中文译文用全角括号（「信任：3（较信任）；」），英文原文用半角括号
// （「Trust: -3 (Untrusting);」），两种都兼容；都没有则返回空串，调用方只写数字。
std::string ai_extract_paren_label( const std::string &line )
{
    static const std::string full_open = "（";
    static const std::string full_close = "）";
    const std::size_t lpos = line.find( full_open );
    if( lpos != std::string::npos ) {
        const std::size_t rpos = line.find( full_close, lpos + full_open.size() );
        if( rpos != std::string::npos && rpos > lpos + full_open.size() ) {
            return line.substr( lpos + full_open.size(), rpos - lpos - full_open.size() );
        }
    }
    const std::size_t apos = line.find( '(' );
    if( apos != std::string::npos ) {
        const std::size_t bpos = line.find( ')', apos + 1 );
        if( bpos != std::string::npos && bpos > apos + 1 ) {
            return line.substr( apos + 1, bpos - apos - 1 );
        }
    }
    return "";
}

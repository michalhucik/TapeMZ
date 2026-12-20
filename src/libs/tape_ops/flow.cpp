/**
 * @file flow.cpp
 * @brief Kontrola fyzických cílů a párování smyček TZX a TMZ.
 */
#include "flow.hpp"
#include "libs/tmz/tmz_player.h"
#include "libs/tmz/tmz_tlv.h"
#include <libintl.h>

/** @brief Přeloží text diagnostiky, argument vyhodnocuje jednou. */
#define _(s) gettext(s)

namespace tape {
std::vector<Link> controlFlow(const Revision &r) {
    std::vector<Link> result;
    if (!r.doc || (r.doc->format!=TAPE_TZX && r.doc->format!=TAPE_TMZ)) return result;
    auto &doc=*r.doc;
    std::vector<int> context(doc.count,-1);
    std::vector<unsigned> stack;
    std::vector<int> start(doc.count,-1),end(doc.count,-1);
    bool calls=false,returns=false;
    for (unsigned i=0; i<doc.count; ++i) {
        auto &e=doc.entries[i];
        if (!stack.empty()) context[i]=(int)stack.back();
        if (e.status!=TAPE_OK) continue;
        if (e.id==0x24) stack.push_back(i);
        else if (e.id==0x25 && !stack.empty()) {
            start[i]=(int)stack.back();
            end[stack.back()]=(int)i;
            stack.pop_back();
        }
        calls|=e.id==0x26 && e.size>3;
        returns|=e.id==0x27;
    }
    constexpr size_t limit=262144;
    for (unsigned i=0; i<doc.count; ++i) {
        auto &e=doc.entries[i];
        if (e.status!=TAPE_OK) continue;
        auto p=r.bytes.data()+e.offset;
        auto issue=[&](const char *why) { result.push_back({i,-1,LinkKind::Issue,0,{},why}); };
        auto add=[&](LinkKind kind,int delta,unsigned number,std::string label) {
            int target=(int)i+delta;
            const char *why="";
            if (target<0 || target>=(int)doc.count) why=_("Target outside the tape");
            else if (!delta) why=_("Self reference");
            else if (context[target]!=context[i] && context[target]>=0) why=_("Target inside a different loop");
            else if (kind!=LinkKind::Call && context[target]!=context[i]) why=_("Branch leaves a loop");
            else if (kind==LinkKind::Call && !returns) why=_("No Return block on this tape");
            result.push_back({i,target,kind,number,std::move(label),why});
        };
        switch (e.id) {
            case 0x20:
                if (e.size==3 && !tmz_rd16(p+1)) result.push_back({i,-1,LinkKind::Stop,0,{},{}});
                break;
            case 0x23:
                if (e.size==3) add(LinkKind::Jump,(int16_t)tmz_rd16(p+1),0,{});
                else issue(_("Invalid jump"));
                break;
            case 0x24:
                if (end[i]<0) issue(_("Unclosed loop"));
                else if (e.size!=3 || !tmz_rd16(p+1)) issue(_("Invalid loop count"));
                else {
                    unsigned depth=1;
                    for (int j=context[i]; j>=0 && depth<=TMZ_PLAYER_MAX_LOOP_DEPTH; j=context[j]) ++depth;
                    if (depth>TMZ_PLAYER_MAX_LOOP_DEPTH) issue(_("Loop nesting limit exceeded"));
                }
                break;
            case 0x25:
                if (start[i]<0) issue(_("Loop end without loop start"));
                else {
                    auto &first=doc.entries[start[i]];
                    unsigned count=first.size==3 ? tmz_rd16(r.bytes.data()+first.offset+1) : 0;
                    result.push_back({i,start[i]+1,LinkKind::Loop,count,{},start[i]+1==(int)i ? _("Empty loop") : ""});
                }
                break;
            case 0x26:
                if (e.size<3 || e.size!=3u+2u*tmz_rd16(p+1)) issue(_("Invalid call sequence"));
                else for (unsigned j=0; j<tmz_rd16(p+1) && result.size()<=limit; ++j)
                    add(LinkKind::Call,(int16_t)tmz_rd16(p+3+2*j),j+1,{});
                break;
            case 0x27:
                result.push_back({i,-1,LinkKind::Return,0,{},calls ? "" : _("No Call block on this tape")});
                break;
            case 0x28: {
                auto options=branches(p,e.size);
                if (options.empty()) issue(_("Invalid Select menu"));
                for (unsigned j=0; j<options.size() && result.size()<=limit; ++j)
                    add(LinkKind::Select,options[j].offset,j+1,std::move(options[j].name));
                break;
            }
        }
        if (result.size()>limit) {
            result.resize(limit);
            issue(_("Too many links. The list is incomplete."));
            break;
        }
    }
    return result;
}
} // namespace tape

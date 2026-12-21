/**
 * @file code_view.cpp
 * @brief Zobrazení Z80 od začátku těla, zadaného posunu nebo adresy spuštění a výpis programu BASIC.
 */
#include "controls.hpp"
#include "code_view.hpp"
#include "question.hpp"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
#include <libintl.h>
#include <algorithm>
#include <cstdio>

/** @brief Vyhledá překlad popisku, argument vyhodnocuje jednou. */
#define _(s) gettext(s)
namespace ui=ImGui;

void CodeView::draw(const tape::Revision &r,bool request,bool list,ImFont *mono) {
    if (request || list) basic=list;
    const char *title=basic ? _("BASIC listing (1Z-016)") : _("Z80 disassembly");
    if (request || list) {
        program=basic ? tape::basicListing(r) : tape::BasicListing{};
        source=basic ? tape::CodeRange{} : tape::codeRange(r);
        version=r.version;
        selected=r.selected;
        base=source.base;
        start=0;
        positions.clear();
        jump.reset();
        question::open(title);
    }
    const auto area=ui::GetWindowViewport()->WorkSize;
    question::place();
    ui::SetNextWindowSize({std::min(area.x*.94f,ui::GetFontSize()*49),area.y*.9f});
    if (!ui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_NoResize)) return;
    if (version!=r.version || selected!=r.selected) {
        ui::CloseCurrentPopup();
        ui::EndPopup();
        return;
    }
    bool rebuild=positions.empty();
    bool savable=false;
    const auto save=_("Save listing...");
    const float footer=question::footerHeight(save,_("Close")); // Před písmem výpisu, které má jinou šířku.
    if (basic && program.lines.empty())
        ui::TextWrapped("%s",_("Select a complete type 05h program with valid line lengths and a final zero word."));
    else if (basic) {
        ui::TextWrapped("%s",_("Assumes 1Z-016. Click a line to inspect its bytes. Unknown bytes appear as {XX}."));
        ui::Text(_("Escaped bytes: %u"),program.escaped);
        ui::PushFont(mono,0);
        if (ui::BeginChild("##basic",{0,std::max(ui::GetTextLineHeight()*2,
                ui::GetContentRegionAvail().y-footer)},ImGuiChildFlags_Borders,
                ImGuiWindowFlags_HorizontalScrollbar)) {
            if (list) ui::SetScrollY(0);
            ImGuiListClipper clip;
            clip.Begin((int)program.lines.size());
            while (clip.Step()) for (int i=clip.DisplayStart;i<clip.DisplayEnd;++i) {
                const auto &line=program.lines[i];
                ui::PushID(i);
                const auto pos=ui::GetCursorScreenPos();
                if (ui::Selectable("##line",false,ImGuiSelectableFlags_NoAutoClosePopups,
                                   {ui::CalcTextSize(line.text.c_str()).x,ui::GetTextLineHeight()})) {
                    jump=line.offset;
                    span=line.size;
                }
                ui::GetWindowDrawList()->AddText(pos,ui::GetColorU32(ImGuiCol_Text),line.text.c_str());
#ifdef TAPEMZ_UI_PROBE
                if (!i) probeItem("listFirst");
#endif
                if (ui::IsItemHovered()) ui::SetTooltip("%08Xh",line.offset);
                ui::PopID();
            }
        }
        ui::EndChild();
        ui::PopFont();
        savable=true;
    }
    else if (!source.size) ui::TextWrapped("%s",_("Select a complete MZF program, a ZX data block with a valid XOR or a binary file up to 64 KiB."));
    else {
        const auto u=ui::GetFontSize();
        const float width=ui::GetContentRegionAvail().x;
        {
            const controls::Form form("listing",{_("Base (hex)"),_("Offset (hex)")});
            rebuild|=controls::hex(_("Base (hex)"),&base,4);
            rebuild|=controls::hex(_("Offset (hex)"),&start,4);
        }
        if (controls::action(_("Start"))) { base=source.base; start=0; rebuild=true; }
        if (source.exec) {
            ui::SameLine();
            if (controls::action(_("Exec"))) { base=source.base; start=*source.exec-source.base; rebuild=true; }
#ifdef TAPEMZ_UI_PROBE
            probeItem("z80Exec");
#endif
        }
        const bool valid=base<65536 && source.size<=65536-base && start<source.size;
        if (rebuild) positions.clear();
        const auto body=r.bytes.data()+source.offset;
        if (valid && rebuild) {
            for (unsigned pos=start;pos<source.size;) {
                positions.push_back(pos);
                pos+=tape::decodeZ80(body+pos,source.size-pos,(uint16_t)(base+pos)).size;
            }
        }
        if (!valid) ui::TextWrapped("%s",_("The offset must be inside the body and the last address must fit in 16 bits."));
        else {
            if (width>30*u) ui::SameLine();
            ui::TextWrapped("%s",_("Linear view. Data may look like code. Click a line to inspect its bytes."));
            ui::PushFont(mono,0);
            if (ui::BeginChild("##listing",{0,std::max(ui::GetTextLineHeight()*2,
                    ui::GetContentRegionAvail().y-footer)},ImGuiChildFlags_Borders,
                    ImGuiWindowFlags_HorizontalScrollbar)) {
                if (rebuild) ui::SetScrollY(0);
                ImGuiListClipper clip;
                clip.Begin((int)positions.size());
                while (clip.Step()) for (int i=clip.DisplayStart;i<clip.DisplayEnd;++i) {
                    const unsigned pos=positions[i];
                    const auto pc=(uint16_t)(base+pos);
                    auto row=tape::decodeZ80(body+pos,source.size-pos,pc);
                    char bytes[13]{};
                    for (unsigned n=0;n<row.size;++n)
                        std::snprintf(bytes+3*n,4,"%02X ",unsigned(body[pos+n]));
                    char line[128];
                    std::snprintf(line,sizeof line,"%04X  %-12s %s%s",unsigned(pc),bytes,row.text.c_str(),row.unusual ? " *" : "");
                    ui::PushID(i);
                    if (ui::Selectable(line,false,ImGuiSelectableFlags_NoAutoClosePopups)) {
                        jump=source.offset+pos;
                        span=row.size;
                    }
#ifdef TAPEMZ_UI_PROBE
                    if (!i) probeItem("z80First");
#endif
                    if (ui::IsItemHovered()) {
                        if (row.truncated) ui::SetTooltip("%s",_("Incomplete instruction at the end of the body."));
                        else if (row.unusual) ui::SetTooltip("%s",_("Undocumented instruction or ignored prefix."));
                        else ui::SetTooltip("%08Xh",source.offset+pos);
                    }
                    ui::PopID();
                }
            }
            ui::EndChild();
            ui::PopFont();
            savable=true;
        }
    }
    // Enter patří poli s adresou, výpis uloží jen tlačítko.
    const auto answer=question::footer(savable ? save : nullptr,true,_("Close"),false);
#ifdef TAPEMZ_UI_PROBE
    if (savable) probeDialog(basic ? "listSave" : "z80Save");
#endif
    if (answer==question::Footer::Accept)
        output=basic ? program.text() : tape::listingZ80(r.bytes.data()+source.offset+start,source.size-start,(uint16_t)(base+start));
    if (answer!=question::Footer::Wait || jump) ui::CloseCurrentPopup();
    ui::EndPopup();
}

/**
 * @file flow_ui.cpp
 * @brief Tabulka a schéma hran statického grafu TZX a TMZ včetně filtrů a navigace.
 */
#include "controls.hpp"
#include "flow_ui.hpp"
#include "imgui.h"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
#include <algorithm>
#include <libintl.h>

/** @brief Přeloží text panelu, argument vyhodnocuje jednou. */
#define _(s) gettext(s)
namespace ui=ImGui;
using tape::LinkKind;

/**
 * @brief Sestaví společný popis hrany filtrované tabulky i schématu.
 * @param link Vypůjčená hrana z controlFlow s platným druhem.
 * @return Vlastněný lokalizovaný text, případně s pořadím nebo počtem opakování.
 */
static std::string linkAction(const tape::Link &link) {
    const char *names[]={_("Jump"),_("Call"),_("Select"),_("Loop"),_("Return"),_("Stop"),_("Issue")};
    auto action=std::string(names[(unsigned)link.kind]);
    if (link.number) action+=" "+std::to_string(link.number);
    return action;
}

int FlowView::drawDiagram(unsigned count,bool locked) {
    int next=-1;
    if (ui::BeginChild("diagramRows",{},0,ImGuiWindowFlags_HorizontalScrollbar)) {
        auto *draw=ui::GetWindowDrawList();
        const float u=ui::GetFontSize(),h=ui::GetFrameHeight(),step=2*h+ui::GetStyle().ItemSpacing.y;
        const float node=ui::CalcTextSize("#0000000").x+2*ui::GetStyle().FramePadding.x;
        const float edit=ui::CalcTextSize(_("Set...")).x+2*ui::GetStyle().FramePadding.x;
        const float width=std::max(ui::GetContentRegionAvail().x,2*node+edit+8*u);
#ifdef TAPEMZ_UI_PROBE
        const auto corner=ui::GetCursorScreenPos();
        probePoint("diagramHeight",corner.x+u,corner.y+2*h-1);
#endif
        ImGuiListClipper clip;
        clip.Begin((int)rows.size(),step);
        while (clip.Step()) for (int j=clip.DisplayStart;j<clip.DisplayEnd;++j) {
            unsigned i=rows[j];
            const auto &link=links[i];
            bool editable=link.kind==LinkKind::Jump || link.kind==LinkKind::Call || link.kind==LinkKind::Select;
            bool valid=link.to>=0 && link.to<(int)count;
            bool first=j==clip.DisplayStart || links[rows[j-1]].from!=link.from;
            bool more=j+1<(int)rows.size() && links[rows[j+1]].from==link.from;
            auto p=ui::GetCursorScreenPos();
            float y=p.y+h,left=p.x+node+u,right=p.x+width-edit-node-u;
            auto color=ui::GetColorU32(!link.warning.empty() ? ImGuiCol_PlotHistogramHovered :
                link.from==selected || link.to==(int)selected ? ImGuiCol_PlotHistogram : ImGuiCol_TextDisabled);
            const float thick=std::max(1.f,u*.11f);
            ui::PushID((int)i);
            auto endpoint=[&](int index,float x,const char *id) {
                ui::SetCursorScreenPos({x,y-h*.5f});
                bool active=index==(int)selected;
                if (active) ui::PushStyleColor(ImGuiCol_Button,ui::GetStyleColorVec4(ImGuiCol_ButtonActive));
                auto name="#"+std::to_string(index)+id;
                if (ui::Button(name.c_str(),{node,h})) next=index;
                if (active) {
                    ui::PopStyleColor();
                    draw->AddRect(ui::GetItemRectMin(),ui::GetItemRectMax(),ui::GetColorU32(ImGuiCol_Text),ui::GetStyle().FrameRounding,thick);
                }
            };
            if (first) {
                endpoint((int)link.from,p.x,"##from");
#ifdef TAPEMZ_UI_PROBE
                if (!j) probeItem("diagramFrom");
#endif
                draw->AddLine({p.x+node,y},{left,y},color,thick);
            }
            if (!first || more) draw->AddLine({left,first ? y : p.y},{left,more ? p.y+step : y},color,thick);
            draw->AddCircleFilled({left,y},u*.2f,color);
            draw->AddLine({left,y},{right-u*.25f,y},color,thick);
            auto text=linkAction(link);
            if (!link.warning.empty()) text="! "+text;
            auto &detail=link.warning.empty() ? link.label : link.warning;
            draw->PushClipRect({left,p.y},{right,p.y+2*h},true);
            draw->AddText({left+.4f*u,y-u*1.25f},ui::GetColorU32(ImGuiCol_Text),text.c_str());
            draw->AddText({left+.4f*u,y+.18f*u},ui::GetColorU32(ImGuiCol_Text),detail.c_str());
            draw->PopClipRect();
            if (ui::IsWindowHovered() && ui::IsMouseHoveringRect({left,p.y},{right,p.y+2*h}))
                ui::SetTooltip("%s%s%s",text.c_str(),detail.empty() ? "" : "\n",detail.c_str());
            if (valid) {
                draw->AddTriangleFilled({right,y},{right-.6f*u,y-.32f*u},{right-.6f*u,y+.32f*u},color);
                endpoint(link.to,right,"##to");
#ifdef TAPEMZ_UI_PROBE
                if (!j) probeItem("diagramTo");
#endif
            } else {
                draw->AddRectFilled({right-.4f*u,y-.32f*u},{right,y+.32f*u},color);
                if (editable) draw->AddText({right+.2f*u,y-u*.5f},color,("! "+std::to_string(link.to)).c_str());
            }
            if (editable && editing<0 && !locked) {
                ui::SetCursorScreenPos({p.x+width-edit,y-h*.5f});
                if (controls::action(_("Set..."))) {
                    editing=(int)i;
                    target=link.to;
                }
            }
            ui::PopID();
            ui::SetCursorScreenPos(p);
            ui::Dummy({width,2*h});
        }
    }
    ui::EndChild();
    return next;
}

int FlowView::draw(const tape::Revision &r,Deck &deck,bool locked) {
    if (deck.signal.route.empty()) playback=false;
    else controls::check(_("Show prepared signal occurrences"),&playback);
    if (playback) {
        auto &route=deck.signal.route;
        int next=-1;
        ui::TextWrapped("%s",_("Select an occurrence to seek to its exact position. Stops are single points."));
        if (ui::BeginTable("occurrences",4,ImGuiTableFlags_BordersInner|ImGuiTableFlags_RowBg|
                           ImGuiTableFlags_ScrollY|ImGuiTableFlags_Resizable)) {
            ui::TableSetupScrollFreeze(0,1);
            const char *names[]={"#",_("Index"),_("Start (s)"),_("Length (s)")};
            for (auto name : names) ui::TableSetupColumn(name);
            ui::TableHeadersRow();
            ImGuiListClipper clip;
            clip.Begin((int)route.size());
            while (clip.Step()) for (int j=clip.DisplayStart; j<clip.DisplayEnd; ++j) {
                auto &part=route[j];
                ui::TableNextRow();
                ui::TableNextColumn();
                auto active=part.stop ? part.begin==deck.head && deck.waiting :
                                       part.begin<=deck.head && deck.head<part.end;
                if (ui::Selectable(std::to_string(j+1).c_str(),active,ImGuiSelectableFlags_SpanAllColumns)) {
                    deck.pause();
                    deck.seek(part.begin);
                    next=(int)part.index;
                }
                ui::TableNextColumn();
                ui::Text("%u",part.index);
                ui::TableNextColumn();
                ui::Text("%.6f",(double)part.begin/deck.signal.rate);
                ui::TableNextColumn();
                if (part.stop) ui::TextUnformatted(_("Stop"));
                else ui::Text("%.6f",(double)(part.end-part.begin)/deck.signal.rate);
            }
            ui::EndTable();
        }
        return next;
    }
    bool refresh=version!=r.version;
    if (refresh) {
        links=tape::controlFlow(r);
        version=r.version;
        editing=-1;
        warnings=0;
        for (auto &link : links) warnings+=!link.warning.empty();
    }
    controls::check(_("Diagram"),&diagram);
#ifdef TAPEMZ_UI_PROBE
    probeItem("diagram");
#endif
    const auto hint=_("Static links by physical index. Normal steps to the next block are hidden. Signal shows actual playback.");
    if (ui::IsItemHovered()) ui::SetTooltip("%s",hint);
    ui::SameLine();
    auto filter=std::string(_("Filter"))+(related || issues ? " *" : "")+"###linkFilters";
    if (controls::action(filter.c_str())) ui::OpenPopup("linksFilter");
#ifdef TAPEMZ_UI_PROBE
    probeItem("diagramFilter");
#endif
    if (ui::BeginPopup("linksFilter")) {
        refresh|=controls::check(_("Incoming / outgoing only"),&related);
        refresh|=controls::check(_("Warnings only"),&issues);
#ifdef TAPEMZ_UI_PROBE
        probeItem("diagramWarnings");
#endif
        ui::EndPopup();
    }
    const bool roomy=ui::GetContentRegionAvail().x>40*ui::GetFontSize();
    if (roomy) ui::SameLine();
    ui::Text(_("Links: %zu   Warnings: %u   Selected: %u"),links.size(),warnings,r.selected);
    if (!diagram && ui::GetContentRegionAvail().y>10*ui::GetFrameHeight()) ui::TextWrapped("%s",hint);
    if (refresh || selected!=r.selected) {
        rows.clear();
        selected=r.selected;
        for (unsigned i=0; i<links.size(); ++i) {
            auto &link=links[i];
            if (issues && link.warning.empty()) continue;
            if (related && link.from!=selected && link.to!=(int)selected) continue;
            rows.push_back(i);
        }
    }
    if (!r.problem.empty()) ui::TextWrapped("%s",r.problem.c_str());
    if (editing>=0) {
        auto &link=links[editing];
        ui::Separator();
        ui::TextWrapped(_("Change target from index %u. Current target: %d. This changes the recording."),link.from,link.to);
        {
            const controls::Form form("target");
            auto index=(unsigned)std::max(target,0);
            if (controls::number(_("New index"),&index,r.doc->count-1)) target=(int)index;
        }
        ui::BeginDisabled(locked || target<0 || target>=(int)r.doc->count || target==(int)link.from || target==link.to);
        if (controls::action(_("Apply target"),UI_BUTTON_PRIMARY)) change=true;
        ui::EndDisabled();
        ui::SameLine();
        if (controls::action(_("Cancel"))) editing=-1;
    }
    if (rows.empty()) {
        controls::secondary("%s",_("No matching control links."));
        return -1;
    }
    if (diagram) return drawDiagram(r.doc->count,locked);
    int navigate=-1;
    bool wide=ui::GetContentRegionAvail().x>33*ui::GetFontSize();
    if (ui::BeginTable("links",wide ? 5 : 4,ImGuiTableFlags_BordersInner|ImGuiTableFlags_RowBg|
                       ImGuiTableFlags_ScrollY|ImGuiTableFlags_Resizable)) {
        auto u=ui::GetFontSize();
        ui::TableSetupScrollFreeze(0,1);
        ui::TableSetupColumn(_("From"),ImGuiTableColumnFlags_WidthFixed,4*u);
        ui::TableSetupColumn(_("Action"),ImGuiTableColumnFlags_WidthFixed,6*u);
        ui::TableSetupColumn(_("To"),ImGuiTableColumnFlags_WidthFixed,4*u);
        if (wide) ui::TableSetupColumn(_("Details"));
        ui::TableSetupColumn(_("Edit"),ImGuiTableColumnFlags_WidthFixed,4*u);
        ui::TableHeadersRow();
        ImGuiListClipper clip;
        clip.Begin((int)rows.size());

        while (clip.Step()) for (int j=clip.DisplayStart; j<clip.DisplayEnd; ++j) {
            unsigned i=rows[j];
            auto &link=links[i];
            bool editable=link.kind==LinkKind::Jump || link.kind==LinkKind::Call || link.kind==LinkKind::Select;
            auto description=link.warning.empty() ? link.label : link.warning;
            ui::PushID((int)i);
            ui::TableNextRow();
            ui::TableNextColumn();
            auto from=std::to_string(link.from)+"##from";
            if (ui::Selectable(from.c_str(),link.from==selected)) navigate=(int)link.from;
            ui::TableNextColumn();
            auto action=linkAction(link);
            if (!link.warning.empty()) ui::TextColored(ui::ColorConvertU32ToFloat4(UI_COL_RED_TEXT),"! %s",action.c_str());
            else ui::TextUnformatted(action.c_str());
            if (ui::IsItemHovered() && !description.empty()) ui::SetTooltip("%s",description.c_str());
            ui::TableNextColumn();
            if (link.to>=0 && link.to<(int)r.doc->count) {
                auto to=std::to_string(link.to)+"##to";
                if (ui::Selectable(to.c_str(),link.to==(int)selected)) navigate=link.to;
            } else if (editable) ui::Text("%d",link.to);
            else ui::TextDisabled("-");
            if (wide) {
                ui::TableNextColumn();
                ui::TextUnformatted(description.c_str());
                if (ui::IsItemHovered() && !description.empty()) ui::SetTooltip("%s",description.c_str());
            }
            ui::TableNextColumn();
            if (editable && editing<0 && !locked && ui::Selectable(_("Set..."))) {
                editing=(int)i;
                target=link.to;
            }
            ui::PopID();
        }
        ui::EndTable();
    }
    return navigate;
}

bool FlowView::apply(tape::Revision &r) {
    if (!change) return false;
    change=false;
    if (r.version!=version || editing<0 || editing>=(int)links.size()) return false;
    auto &link=links[editing];
    auto old=r.selected;
    r.selected=link.from;
    if (r.retarget(link.number,(unsigned)target)) return true;
    r.selected=old;
    return false;
}

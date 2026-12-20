/**
 * @file tape_switcher.cpp
 * @brief Kreslení dialogu Switch tape. Kontrakty jsou v hlavičce.
 */
#include "controls.hpp"
#include "tape_switcher.hpp"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
#include "uikit/toolbar.hpp"
#include <SDL3/SDL_stdinc.h>
#include <algorithm>
#include <libintl.h>
#include <string>

/** @brief Přeloží text rozhraní v aktuálním katalogu. Argument vyhodnotí jednou. */
#define _(s) gettext(s)

namespace ui = ImGui;
using tapeui::px;

size_t TapeSwitcher::draw(bool open,size_t current,const std::vector<std::unique_ptr<Tape>> &tapes) {
    const auto title=_("Switch tape");
    if (open) {
        query[0]=0;
        modified=false;
        selected=current<tapes.size() ? tapes[current]->identity : 0;
        ui::OpenPopup(title);
    }
    auto vp=ui::GetWindowViewport();
    // Dialog zůstane uvnitř okna vlastníka i při vypnutém slučování viewportů.
    ui::SetNextWindowViewport(vp->ID);
    ui::SetNextWindowPos(vp->GetCenter(),ImGuiCond_Always,{.5f,.5f});
    const float height=px(148)+std::clamp<size_t>(tapes.size(),2,8)*ui::GetTextLineHeightWithSpacing()*2.5f;
    ui::SetNextWindowSize({std::min(vp->Size.x*.92f,px(680)),std::min(vp->Size.y*.84f,height)});
    bool keep=true;
    size_t result=tapes.size();
    if (!ui::BeginPopupModal(title,&keep,ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoMove)) return result;
    const bool first=ui::IsWindowAppearing();
    if (first || refocus) ui::SetKeyboardFocusHere();
    refocus=false;
    ui::SetNextItemWidth(-1);
    int step=0;
    bool enter=ui::InputTextWithHint("##path",_("Filter by file name or path"),query,sizeof query,
        ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_CallbackHistory,arrows,&step);
    bool reveal=first || ui::IsItemEdited() || step!=0;
    ui::Spacing();
    if (controls::check(_("Unsaved tapes only"),&modified)) {
        reveal=true;
        // Po změně filtru vrátíme kurzor do pole v dalším snímku.
        refocus=true;
    }
#ifdef TAPEMZ_UI_PROBE
    probeItem("unsavedTapes");
#endif
    std::vector<size_t> matches;
    size_t cursor=0;
    for (size_t i=0;i<tapes.size();++i) {
        const auto &item=*tapes[i];
        if ((modified && !item.unsaved()) || (*query && !SDL_strcasestr(item.path.c_str(),query))) continue;
        if (item.identity==selected) cursor=matches.size();
        matches.push_back(i);
    }
    if (!matches.empty()) {
        if (step<0) cursor=cursor ? cursor-1 : matches.size()-1;
        if (step>0) cursor=(cursor+1)%matches.size();
        selected=tapes[matches[cursor]]->identity;
        if (enter) result=matches[cursor];
    } else selected=0;
    ui::SameLine();
    controls::secondary("%zu / %zu",matches.size(),tapes.size());
    ui::Spacing();
    if (ui::BeginChild("##matches",{0,-ui::GetFrameHeightWithSpacing()},ImGuiChildFlags_Borders)) {
        if (matches.empty()) controls::secondary("%s",_("No matching tapes."));
        for (size_t j=0;j<matches.size();++j) {
            const auto &item=*tapes[matches[j]];
            ui::PushID(&item);
            const auto at=ui::GetCursorScreenPos();
            const auto line=ui::GetTextLineHeightWithSpacing();
            if (ui::Selectable("##document",j==cursor,ImGuiSelectableFlags_NoAutoClosePopups,{0,2.25f*line}))
                result=matches[j];
            if (j==cursor && reveal) ui::SetScrollHereY(.5f);
            if (ui::IsItemHovered()) ui::SetTooltip("%s",item.path.c_str());
            auto draw=ui::GetWindowDrawList();
            const auto name=std::string(item.unsaved() ? "* " : "")+item.filename();
            draw->AddText(at,ui::GetColorU32(ImGuiCol_Text),name.c_str());
            draw->AddText({at.x,at.y+line},ui::GetColorU32(ImGuiCol_Text,.78f),item.path.c_str());
            ui::PopID();
        }
    }
    ui::EndChild();
    controls::secondary("%s",_("Up / Down to select    Enter to switch    Esc to cancel"));
    if (result<tapes.size() || ui::IsKeyPressed(ImGuiKey_Escape)) ui::CloseCurrentPopup();
    ui::EndPopup();
    return result;
}

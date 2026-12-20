/**
 * @file welcome.cpp
 * @brief Kreslení úvodu. Kontrakt je v hlavičce.
 */
#include "welcome.hpp"
#include "controls.hpp"
#include "help.hpp"
#include "libs/tape_ops/codec.hpp"
#include "uikit/IconsLucide.h"
#include "uikit/literal.hpp"
#include "uikit/toolbar.hpp"
#include "uikit/ui_tokens.h"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#include "probe_check.hpp"
#endif
#include <algorithm>
#include <cmath>
#include <libintl.h>

/** @brief Přeloží text rozhraní v aktuálním katalogu. Argument vyhodnotí jednou. */
#define _(s) gettext(s)

namespace ui = ImGui;
using controls::captionText;
using tapeui::px;
using tapeui::tool;

/** @brief Barva symbolu kazety na tmavém pozadí. */
static const ImVec4 amber=ui::ColorConvertU32ToFloat4(UI_COL_ACCENT_TEXT);

WelcomeRequest welcome(Preferences &prefs,float foot,const std::function<void()> &newTape) {
    WelcomeRequest ask;
    const float width=std::min(px(556),ui::GetWindowWidth()-px(32));
    const float top=ui::GetCursorPosY()+std::max(px(12),std::min(ui::GetContentRegionAvail().y*.21f,
                                                   ui::GetContentRegionAvail().y-px(300)));
    ui::SetCursorPos({std::floor((ui::GetWindowWidth()-width)/2),top});
    // Lišta, uvítací akce a historie mají společné pořadí klávesové navigace.
    ui::BeginChild("welcome",{width,-px(12)-foot},ImGuiChildFlags_NavFlattened);
    const auto origin=ui::GetCursorScreenPos();
    const auto room=ui::GetContentRegionAvail();
    const bool tight=room.y<px(260);
    ui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{px(8),px(tight ? 5 : 8)});
    ui::SetCursorPosY(ui::GetCursorPosY()+px(6));
    ui::PushFont(nullptr,tight ? 34 : 60);
    ui::TextColored(amber,"\uE4CA");
    ui::PopFont();
    ui::SameLine(0,px(tight ? 10 : 16));
    ui::BeginGroup();
    ui::PushFont(nullptr,tight ? 23 : 30);
    ui::TextUnformatted("TapeMZ!");
    ui::PopFont();
    ui::SameLine();
    controls::secondary("v%s",desktopVersion);
    const auto subtitle=_("Tape images and recordings for Sharp MZ computers");
    if (!tight) ui::TextWrapped("%s",subtitle);
    ui::EndGroup();
    if (!tight) ui::Dummy({0,px(8)});
    // Překlady mají odlišné délky. Zalamujeme celé tlačítko včetně popisku.
    auto action=[&](const char *icon,const char *label,bool first=false) {
        if (!first && ui::GetItemRectMax().x+ui::GetStyle().ItemSpacing.x+
            tapeui::toolWidth(label)<=origin.x+room.x) ui::SameLine();
        const bool pressed=tool(icon,label);
#ifdef TAPEMZ_UI_PROBE
        const auto end=ui::GetItemRectMax();
        if (ui::IsItemFocused()) welcomeFocus|=2;
        welcomeFits=(first || welcomeFits) && ui::IsItemVisible() &&
                    end.x<=origin.x+room.x+1 && end.y<=origin.y+room.y+1;
#endif
        return pressed;
    };
    ui::PushStyleColor(ImGuiCol_Button,UI_COL_ACCENT_FILL);
    ui::PushStyleColor(ImGuiCol_ButtonHovered,UI_COL_ACCENT_FILL_HOVER);
    if (action("\uE247",_("Open Tape..."),true)) ask.open=true;
    ui::PopStyleColor(2);
    if (action("\uE0C9",_("New Tape..."))) ui::OpenPopup("newWelcome");
    if (action("\uE118",_("Record audio..."))) ask.record=true;
    if (ui::BeginPopup("newWelcome")) {
        newTape();
        ui::EndPopup();
    }
    if (tight) ui::TextWrapped("%s",subtitle);
    ui::Dummy({0,px(10)});
    captionText(_("DROP FILES HERE"));
    ui::TextWrapped("%s","MZF  /  M12  /  MZT  /  TMZ  /  TZX  /  ZX TAP  /  BIN  /  ZIP  /  .tmzsession");
    ui::TextWrapped("%s",tape::codecs() ?
        "WAV  /  RF64  /  W64  /  FLAC  /  AIFF  /  AU  /  CAF  /  Ogg  /  Opus  /  MP3" : "WAV");
    if (!prefs.recent.empty()) {
        ui::Spacing();
        ui::SeparatorText(_("Recent files"));
        int remove=-1;
        for (int i=0; i<(int)prefs.recent.size(); ++i) {
            ui::PushID(i);
            auto &file=prefs.recent[i];
            // Jméno je první a největší cíl, vedlejší akce jsou na konci řádku.
            const float actions=2*(px(UI_CONTROL_H)+ui::GetStyle().ItemSpacing.x);
            ui::AlignTextToFramePadding();
            if (tapeui::literalChoice(prefs.recentLabel(i).c_str(),false,0,
                                      {ui::GetContentRegionAvail().x-actions,0})) ask.file=file;
#ifdef TAPEMZ_UI_PROBE
            if (ui::IsItemFocused()) welcomeFocus|=4;
#endif
            if (ui::IsItemHovered()) ui::SetTooltip("%s\n%s",file.c_str(),_("Shift+click to open in a new window"));
            ui::SameLine();
            if (tool(ICON_LC_FOLDER_SEARCH,_("Locate file..."),true,true)) ask.locate=file;
#ifdef TAPEMZ_UI_PROBE
            if (!i) probeItem("locateRecent");
#endif
            ui::SameLine();
            if (tool(ICON_LC_X,_("Remove from history"),true,true)) remove=i;
            ui::PopID();
        }
        if (remove>=0) prefs.recent.erase(prefs.recent.begin()+remove);
    }
    ui::Dummy({0,px(10)});
    captionText(_("DISCLAIMER"));
    ui::PushFont(nullptr,UI_FONT_SMALL);
    controls::note(_("Always work on a copy of your tape file, never on the original."));
    controls::note(_("The author provides no warranty and accepts no liability for data loss or damage. Distributed under the GPLv3 license."));
    ui::PopFont();
    ui::PopStyleVar();
    ui::EndChild();
    return ask;
}

/**
 * @file print_view.cpp
 * @brief Dialog tiskových štítků. Kontrakt je v hlavičce.
 */
#include "print_view.hpp"
#include "controls.hpp"
#include "libs/tape_ops/print.hpp"
#include "question.hpp"
#include "save_flow.hpp"
#include "uikit/literal.hpp"
#include "uikit/ui_widgets.h"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
#include <SDL3/SDL.h>
#include <algorithm>
#include <libintl.h>
#include <memory>
#include <vector>

/** @brief Přeloží text rozhraní v aktuálním katalogu. Argument vyhodnotí jednou. */
#define _(s) gettext(s)

namespace ui = ImGui;

void printSheet(SDL_Window *window,Tape &t,const std::vector<std::unique_ptr<Tape>> &tapes,bool request) {
    auto title=_("Cassette labels");
    if (request) {
        if (!*t.sheetTitle) SDL_utf8strlcpy(t.sheetTitle,t.filename(),sizeof t.sheetTitle);
        t.sheetError.clear();
        question::open(title);
    }
    const auto area=ui::GetWindowViewport()->WorkSize;
    question::place();
    ui::SetNextWindowSize({std::min(area.x*.9f,ui::GetFontSize()*33),
                           std::min(area.y*.94f,ui::GetFontSize()*24)});
    if (!ui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_NoResize)) return;
    auto &options=t.sheet;
    const Tape *second=nullptr;
    for (const auto &item:tapes) if (item->identity==t.sheetB) second=item.get();
    if (!second) t.sheetB=0;
    const char *save=_("Save printable HTML...");
    if (!t.sheetError.empty()) controls::problem(t.sheetError.c_str());
    if (ui::BeginChild("##options",{0,-question::footerHeight(save)})) {
        const controls::Form form("labels",{_("Cassette title"),_("Width (mm)"),_("Height (mm)")});
        controls::text(_("Cassette title"),t.sheetTitle,sizeof t.sheetTitle);
        controls::row(options.onlyB ? "B" : "A");
        ui::TextWrapped("%s",t.filename());
        controls::row(options.onlyB ? "A" : "B");
        if (ui_combo_begin("##otherSide",second ? second->filename() : _("Single side"))) {
            if (ui::Selectable(_("Single side"),!second)) { second=nullptr; t.sheetB=0; }
            for (const auto &item:tapes) {
                if (item.get()==&t || !item->doc->count || item->doc->format==TAPE_RAW || item->doc->format==TAPE_WAV) continue;
                ui::PushID(item.get());
                if (tapeui::literalChoice(("B   "+item->path).c_str(),item.get()==second)) {
                    second=item.get();
                    t.sheetB=item->identity;
                    options.onlyB=false;
                }
#ifdef TAPEMZ_UI_PROBE
                probeItem("sheetOther");
#endif
                ui::PopID();
            }
            ui_combo_end();
        }
#ifdef TAPEMZ_UI_PROBE
        else probeItem("sheetCombo");
#endif
        if (!second) controls::option(_("Mark this side as B"),&options.onlyB);
        controls::option(_("Include the list of physical entries"),&options.list);
        controls::stepper(_("Width (mm)"),&options.width,40,100,1);
        controls::stepper(_("Height (mm)"),&options.height,8,30,1);
        controls::note(_("Width 40-100 mm, height 8-30 mm. Use 100% print scale. Long titles may be shortened on the labels."));

    }
    ui::EndChild();
    const auto answer=question::footer(save);
#ifdef TAPEMZ_UI_PROBE
    probeDialog("sheetSave");
#endif
    if (answer==question::Footer::Accept) {
        try {
            options.title=t.sheetTitle;
            auto data=tape::cassetteSheet(t,t.jp,second,second && second->jp,options);
            save_as(window,"cassette.html",data);
            ui::CloseCurrentPopup();
        } catch (const std::exception &e) { t.sheetError=e.what(); }
    }
    if (answer==question::Footer::Cancel) ui::CloseCurrentPopup();
    ui::EndPopup();
}

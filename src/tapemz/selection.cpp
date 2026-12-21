/**
 * @file selection.cpp
 * @brief Uspořádání souborů a příprava pracovní kopie pásky s původem jednotlivých řádků.
 */
#include "worker.hpp"
#include "question.hpp"
#include "selection.hpp"
#include "preferences.hpp"
#include "controls.hpp"
#include "uikit/IconsLucide.h"
#include "uikit/ui_widgets.h"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
#include "imgui.h"
#include <libintl.h>
#include <algorithm>
#include <chrono>

/** @brief Přeloží text GUI, argument vyhodnocuje jednou. */
#define _(s) gettext(s)
namespace ui=ImGui;

void SDLCALL Selection::chosen(void *context,const char *const *paths,int) {
    auto &list=*static_cast<Selection *>(context);
    if (paths) for (;*paths;++paths) list.files.emplace_back(*paths);
    if (list.files.empty()) {
        list.owner=0;
        list.destination.clear();
    }
}

Selection::~Selection() {
    progress.cancel=true;
    if (job.valid()) job.wait();
}

Selection::Action Selection::draw(bool exiting) {
    bool finished=false;
    if (job.valid() && job.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        try { preview=job.get(); }
        catch (const std::exception &e) { preview.error=e.what(); }
        if (progress.cancel) preview={};
        else finished=true;
    }
    const char *title=owner ? _("Put MZF") : _("Open multiple files");
    if (!ui::IsPopupOpen(title)) question::open(title);
    question::place();
    ui::SetNextWindowSize({ui::GetWindowViewport()->Size.x*.9f,ui::GetWindowViewport()->Size.y*.86f});
    Action next=Action::Wait;
    if (ui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_NoResize)) {
        if (job.valid()) {
            ui::TextUnformatted(_("Preparing a combined image..."));
#ifdef TAPEMZ_UI_PROBE
            probeItem("putBusy");
#endif
            if (question::footer(nullptr)==question::Footer::Cancel || exiting) progress.cancel=true;
        } else if (exiting) next=Action::Dismiss;
        else {
            const auto confirm=!owner ? _("Open as new tape") : atEnd ? _("Append") : _("Insert at");
            const auto prepare=_("Preview combined tape");
            const auto &style=ui::GetStyle();
            // Úprava pořadí může náhled zahodit uprostřed snímku. Patička si do jeho konce nechá tlačítko,
            // pro které má místo, ale potvrdit už nejde.
            const bool built=!preview.data.empty();
            const float footer=question::footerHeight(built ? confirm : prepare);
            ui::BeginChild("details",{0,-footer});
            if (owner) {
                ui::TextWrapped("%s   %s",format==TAPE_TMZ ? "TMZ" : "MZT",destination.c_str());
                if (fromDrop) {
                    if (atEnd) ui::TextUnformatted(_("Append"));
                    else ui::Text("%s   #%u",_("Insert at"),put.boundary+unsigned(format==TAPE_MZF));
                }
            }
            if (!owner || fromDrop) {
                if (controls::action(_("Open separately"))) next=Action::Open;
#ifdef TAPEMZ_UI_PROBE
                probeItem("pickOpen");
#endif
                controls::beside(_("Add to batch"));
                if (controls::action(_("Add to batch"))) next=Action::Batch;
            }
            ui::Separator();
            ui::Text(_("Tape order (%zu)"),files.size());
            const auto rows=std::min(6.f,std::max(2.f,ui::GetContentRegionAvail().y/ui::GetFrameHeightWithSpacing()-4));
            const auto listHeight=rows*ui::GetTextLineHeightWithSpacing()+2*style.WindowPadding.y+
                                  style.ScrollbarSize+2*style.ChildBorderSize;
            ui::BeginChild("order",{0,listHeight},ImGuiChildFlags_Borders,ImGuiWindowFlags_HorizontalScrollbar);
            ImGuiListClipper clip;
            clip.Begin((int)files.size());
            int src=-1,dest=-1;
            while (clip.Step()) for (int i=clip.DisplayStart; i<clip.DisplayEnd; ++i) {
                ui::PushID(i);
                ui::BeginDisabled(!i);
                if (ui_button_icon("##up",ICON_LC_ARROW_UP,UI_BUTTON_DEFAULT,ui_px(UI_CONTROL_H))) { src=i; dest=i-1; }
                ui::EndDisabled();
                ui::SameLine();
                ui::BeginDisabled(i+1==(int)files.size());
                if (ui_button_icon("##down",ICON_LC_ARROW_DOWN,UI_BUTTON_DEFAULT,ui_px(UI_CONTROL_H))) { src=i; dest=i+1; }
                ui::EndDisabled();
                ui::SameLine();
                ui::BeginDisabled(files.size()==1);
                if (ui_button_icon("##remove",ICON_LC_X,UI_BUTTON_DEFAULT,ui_px(UI_CONTROL_H))) src=i;
                ui::EndDisabled();
                ui::SameLine();
                const auto &path=files[i];
#ifdef _WIN32
                const auto slash=path.find_last_of("/\\");
#else
                const auto slash=path.rfind('/');
#endif
                const auto name=slash==std::string::npos ? path.c_str() : path.c_str()+slash+1;
                ui::Text("%d   %s",i+1,name);
                if (ui::IsItemHovered()) ui::SetTooltip("%s",path.c_str());
                if (slash!=std::string::npos) {
                    ui::SameLine();
                    controls::secondary("%.*s",int(slash+1),path.c_str());
                }
                ui::PopID();
            }
            ui::EndChild();
            if (src>=0) {
                if (dest>=0) std::swap(files[src],files[dest]);
                else files.erase(files.begin()+src);
                preview={};
            }
            if (!owner) {
                const controls::Form form("output");
                const char *formats[]={"TMZ 1.1","MZT"};
                int choice=format==TAPE_MZF ? 1 : 0;
                controls::row(_("Format"));
                if (ui_segmented("##format",formats,2,&choice)) {
                    format=choice ? TAPE_MZF : TAPE_TMZ;
                    preview={};
                }
            }
            ui::TextWrapped("%s",format==TAPE_MZF ? _("Join complete MZF, M12 or MZT files without changing program bytes or speeds.") :
                owner ? _("Use ROM-800-NOMINAL for a single program and UNICMT for MZT.") :
                _("Use ROM-800-NOMINAL for single MZF, UNICMT for MZT and a 1000 ms pause for ZX TAP. Keep existing TMZ and TZX blocks."));
            if (!preview.error.empty()) controls::problem(preview.error.c_str());
            for (auto &message : preview.warnings) ui::TextWrapped("%s",message.c_str());
            if (!preview.data.empty()) {
                ui::Text(_("Output: %zu bytes"),preview.data.size()-(owner && format==TAPE_TMZ ? 10 : 0));
            }
            if (finished) ui::SetScrollHereY(1.f);
            ui::EndChild();
            const auto answer=question::footer(built ? confirm : prepare,!built || !preview.data.empty());
#ifdef TAPEMZ_UI_PROBE
            probeDialog(built ? "putAppend" : "putPreview");
#endif
            if (answer==question::Footer::Cancel) next=Action::Dismiss;
            else if (answer==question::Footer::Accept && next==Action::Wait) {
                if (built) next=owner ? Action::Append : Action::Create;
                else {
                    progress.cancel=false;
                    try {
                        for (auto &path:files) path=Preferences::absolutePath(path);
                        job=launchWorker([this]{
                            return assemble(files,format,progress,owner ? &put : nullptr,owner ? nullptr : &put.origins);
                        });
                    }
                    catch (const std::exception &e) { preview.error=e.what(); }
                }
            }
        }
        if (next!=Action::Wait) ui::CloseCurrentPopup();
        ui::EndPopup();
    }
    return next;
}

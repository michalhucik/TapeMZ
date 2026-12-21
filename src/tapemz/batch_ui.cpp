/**
 * @file batch_ui.cpp
 * @brief Pořadí, strany a volby detekce dávky, přehled CSV, detail výsledků s odkazy a opakování neúspěšných zápisů.
 */
#include "controls.hpp"
#include "uikit/IconsLucide.h"
#include "uikit/ui_widgets.h"
#include "question.hpp"
#include "uikit/ui_tokens.h"
#include "worker.hpp"
#include "profile_ui.hpp"
#include "batch.hpp"
#include "export.hpp"
#include "transfer.hpp"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
#include "libs/tape_ops/codec.hpp"
#include "imgui.h"
#include "browser.hpp"
#include <libintl.h>
#include <chrono>
#include <filesystem>
#include <algorithm>

/** @brief Přeloží text uživatelského rozhraní, argument vyhodnocuje jednou. */
#define _(s) gettext(s)
namespace ui = ImGui;

void SDLCALL Batch::picked(void *context,const char *const *files,int filter) {
    auto &batch = *static_cast<Batch *>(context);
    std::lock_guard<std::mutex> guard(batch.lock);
    if (!files) batch.dialogError = SDL_GetError();
    else for (; *files; ++files) batch.chosen.emplace_back(*files);
    batch.overwrite = filter==browserOverwrite;
    batch.picker = false;
}

bool Batch::update() {
    if (job.valid()) {
        if (job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return true;
        collecting=false;
        scanningInputs=false;
        try { job.get(); }
        catch (const std::exception &e) { error = e.what(); }
    }
    std::lock_guard<std::mutex> guard(lock);
    if (picker) return true;
    if (!dialogError.empty()) { error = dialogError; dialogError.clear(); }
    if (!chosen.empty()) {
        if (request==Pick::Csv || request==Pick::Results) {
            progress.cancel=false;
            done=0;
            total=1;
            saving=true;
            listSaved=false;
            error.clear();
            try {
                job=launchWorker([this,path=chosen.front(),results=request==Pick::Results,replace=overwrite] {
                    auto data=results ? resultsCsv() : collection.csv(visible,progress.cancel);
                    WriteFailure failure;
                    listSaved=replace ? overwrite_file(path,data,&progress.cancel,nullptr,&failure) :
                                        save_new_file(path,data,&progress.cancel,nullptr,&failure);
                    if (!listSaved) error=writeFailureText(failure);
                    done=1;
                });
            } catch (const std::exception &e) { error=e.what(); }
        }
        else if (request==Pick::InputFolder) {
            progress.cancel=false;
            done=0;
            scanningInputs=true;
            error.clear();
            try {
                job=launchWorker([this,root=chosen.front(),recursive=recursiveInputs] {
                    addDirectory(root,recursive);
                });
            } catch (const std::exception &e) { scanningInputs=false; error=e.what(); }
        }
        else if (request==Pick::Save) savePlan(chosen.front(),overwrite);
        else if (request==Pick::Load) loadPlan(chosen.front());
        else if (request==Pick::Folder) folder = chosen.front();
        else paths.insert(paths.end(),chosen.begin(),chosen.end());
        chosen.clear();
        if (job.valid()) return true;
    }
    return false;
}

bool Batch::draw(SDL_Window *window) {
    if (job.valid()) {
        if (scanningInputs) {
            ui::Text(_("Source files: %zu"),(size_t)done.load());
            ui::ProgressBar(-(float)ui::GetTime(),{-1,ui::GetFontSize()*.5f},"");
        } else {
            ui::TextUnformatted(collecting ? _("Indexing collection") : saving ? _("Writing verified files") : _("Preparing outputs"));
            ui_progress_thin(total ? (float)done.load()/total : 0);
            ui::Text(_("%u of %u"),done.load(),total);
        }
        if (controls::action(_("Cancel"))) progress.cancel = true;
        return false;
    }
    {
        std::lock_guard<std::mutex> guard(lock);
        if (picker || !chosen.empty()) { ui::TextUnformatted(_("Selecting paths...")); return false; }
    }
    auto choose = [&](Pick mode) {
        {
            std::lock_guard<std::mutex> guard(lock);
            request = mode;
            picker = true;
        }
        const SDL_DialogFileFilter filter={_("TapeMZ! batch plan"),"tmzbatch"};
        const SDL_DialogFileFilter csv={"CSV","csv"};
        if (mode==Pick::Results) choosePath(PathMode::Write,picked,this,window,&csv,1,"batch.csv");
        else if (mode==Pick::Csv) choosePath(PathMode::Write,picked,this,window,&csv,1,"collection.csv");
        else if (mode==Pick::Save) choosePath(PathMode::Write,picked,this,window,&filter,1,"batch.tmzbatch");
        else if (mode==Pick::Load) choosePath(PathMode::Read,picked,this,window,&filter,1,nullptr,false);
        else if (mode==Pick::Folder || mode==Pick::InputFolder) choosePath(PathMode::Folder,picked,this,window,nullptr,0,nullptr);
        else choosePath(PathMode::Read,picked,this,window,nullptr,0,nullptr,true);
    };
    auto start = [&](bool save) {
        progress.cancel = false;
        done = 0;
        saving = save;
        listSaved=false;
        total = (unsigned)(save ? items.size() : paths.size());
        try {
            job = launchWorker(save ? &Batch::publish : &Batch::prepare,this);
        } catch (const std::exception &e) { error = e.what(); }
    };
    if (!error.empty()) controls::problem(error.c_str());
    if (!collection.files.empty()) {
        ui::TextWrapped(_("Collection: %zu files, %zu of %zu entries"),collection.files.size(),visible.size(),collection.rows.size());
        const char *modes[]{_("All entries"),_("Same MZF"),_("Same body"),_("Errors")};
        const float width=ui::GetContentRegionAvail().x;
        const bool compact=width<ui::GetFontSize()*40;
        float combo=0;
        for (auto mode:modes) combo=std::max(combo,ui::CalcTextSize(mode).x);
        ui::SetNextItemWidth(std::min(width*.52f,combo+2*ui::GetStyle().FramePadding.x+ui::GetFrameHeight()+2));
        bool filter=ui_combo("##matches",&matchMode,modes,4);
        ui::SameLine();
        ui::SetNextItemWidth(-1);
        const char *hint=_("File, name, format or SHA-256");
        filter|=ui::InputTextWithHint("##find",compact ? _("Filter") : hint,search,sizeof search);
        if (compact && ui::IsItemHovered()) ui::SetTooltip("%s",hint);
#ifdef TAPEMZ_UI_PROBE
        probeItem("catalogSearch");
#endif
        if (filter) { filterCollection(search,matchMode); listSaved=false; }
        if (listSaved && request==Pick::Csv) ui::TextUnformatted(_("Collection saved."));
        ui::TextWrapped("%s",_("Counts include all matching SHA-256 entries, even hidden rows. Click a file to open it."));
        const float h=std::max(ui::GetFontSize()*4,ui::GetContentRegionAvail().y-2*ui::GetFrameHeightWithSpacing());
        std::string selectedHash;
        if (ui::BeginTable(compact ? "collectionSmall" : "collection",7,ImGuiTableFlags_RowBg|ImGuiTableFlags_BordersInner|
            ImGuiTableFlags_ScrollY|ImGuiTableFlags_ScrollX|ImGuiTableFlags_Resizable,{0,h})) {
            ui::TableSetupScrollFreeze(0,1);
            ui::TableSetupColumn(_("File"),ImGuiTableColumnFlags_WidthFixed,compact ? width*.32f : ui::GetFontSize()*14);
            ui::TableSetupColumn("#");
            ui::TableSetupColumn(_("Name"),ImGuiTableColumnFlags_WidthFixed,compact ? width*.27f : ui::GetFontSize()*12);
            ui::TableSetupColumn(_("Status"),ImGuiTableColumnFlags_WidthFixed,compact ? width*.19f : ui::GetFontSize()*8);
            ui::TableSetupColumn(_("Format"));
            ui::TableSetupColumn(_("Same MZF"));
            ui::TableSetupColumn(_("Same body"));
            ui::TableHeadersRow();
            ImGuiListClipper clip;
            clip.Begin((int)visible.size());
            while (clip.Step()) for (int n=clip.DisplayStart;n<clip.DisplayEnd;++n) {
                const auto &r=collection.rows[visible[n]];
                const auto &f=collection.files[r.file];
                ui::TableNextRow();
                ui::TableNextColumn();
                ui::PushID(n);
                ui::BeginDisabled(!f.error.empty());
                auto pos=ui::GetCursorScreenPos();
                if (ui::Selectable("##source",false,ImGuiSelectableFlags_NoAutoClosePopups)) {
                    jump={paths[r.file],f.digest,r.index<0 ? 0u : (unsigned)r.index};
                }
#ifdef TAPEMZ_UI_PROBE
                if (!n) probeItem("catalogFirst");
#endif
                ui::GetWindowDrawList()->AddText(pos,ui::GetColorU32(ImGuiCol_Text),f.name.c_str());
                ui::EndDisabled();
                if (ui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui::SetTooltip("%s",paths[r.file].c_str());
                ui::PopID();
                ui::TableNextColumn(); if (r.index>=0) ui::Text("%d",r.index);
                ui::TableNextColumn(); ui::TextUnformatted(r.name.c_str());
                if (ui::IsItemHovered()) ui::SetTooltip("%s",r.name.c_str());
                const auto status=f.error.empty() ? tape::status_text(r.status) : f.error.c_str();
                ui::TableNextColumn(); ui::TextUnformatted(status);
                if (ui::IsItemHovered()) ui::SetTooltip("%s",status);
                ui::TableNextColumn(); ui::TextUnformatted(f.format.c_str());
                ui::TableNextColumn();
                if (r.copies) {
                    ui::PushID(n);
                    ui::PushID("program");
                    if (ui::Selectable(std::to_string(r.copies).c_str(),false,ImGuiSelectableFlags_NoAutoClosePopups))
                        selectedHash="mzf:"+r.program;
                    ui::PopID();
                    ui::PopID();
                    if (ui::IsItemHovered()) ui::SetTooltip("%s",r.program.c_str());
                }
                ui::TableNextColumn();
                if (r.bodies) {
                    ui::PushID(n);
                    ui::PushID("body");
                    if (ui::Selectable(std::to_string(r.bodies).c_str(),false,ImGuiSelectableFlags_NoAutoClosePopups))
                        selectedHash="body:"+r.body;
                    ui::PopID();
                    ui::PopID();
                    if (ui::IsItemHovered()) ui::SetTooltip("%s",r.body.c_str());
                }
            }
            ui::EndTable();
        }
        if (!selectedHash.empty()) {
            SDL_strlcpy(search,selectedHash.c_str(),sizeof search);
            matchMode=0;
            filterCollection(search,matchMode);
            listSaved=false;
        }
        if (!jump.path.empty()) return true;
        if (controls::action(_("Back")) || question::escape()) {
            collection={};
            visible.clear();
            error.clear();
            return false;
        }
        controls::beside(_("Save filtered CSV..."));
        ui::BeginDisabled(visible.empty());
        if (controls::action(_("Save filtered CSV..."))) choose(Pick::Csv);
#ifdef TAPEMZ_UI_PROBE
        probeItem("catalogSave");
#endif
        ui::EndDisabled();
        return false;
    }
    bool execute = false;
    if (items.empty()) {
        if (programs.empty()) {
            if (controls::action(_("Add files..."))) { choose(Pick::Inputs); return false; }
            controls::beside(_("Add folder..."));
            if (controls::action(_("Add folder..."))) { choose(Pick::InputFolder); return false; }
#ifdef TAPEMZ_UI_PROBE
            probeItem("addDirectory");
#endif
            controls::beside(_("Include subfolders"),true);
            controls::check(_("Include subfolders"),&recursiveInputs);
#ifdef TAPEMZ_UI_PROBE
            probeItem("scanSubfolders");
#endif
            controls::beside(_("Clear"));
            if (controls::action(_("Clear"))) { paths.clear(); sides.clear(); routes.clear(); }
            controls::beside(_("Index collection"));
            ui::BeginDisabled(paths.empty());
            bool scan=controls::action(_("Index collection"));
#ifdef TAPEMZ_UI_PROBE
            probeItem("catalogScan");
#endif
            ui::EndDisabled();
            if (scan) {
                progress.cancel=false;
                done=0;
                total=(unsigned)paths.size();
                collecting=true;
                try { job=launchWorker(&Batch::scanCollection,this); }
                catch (const std::exception &e) { collecting=false; error=e.what(); }
                return false;
            }
        } else {
            ui::TextWrapped("%s   %s",_("Extract each MZF"),paths.front().c_str());
            ui::Text(_("%zu selected"),programs.size());
            ui::TextWrapped("%s",_("Header and body only. Timing is omitted."));
        }
        if (programs.empty()) controls::beside(_("Output folder..."));
        if (controls::action(_("Output folder..."))) { choose(Pick::Folder); return false; }
#ifdef TAPEMZ_UI_PROBE
        probeItem("chooseFolder");
#endif
        if (programs.empty()) {
            controls::beside(_("Load plan..."));
            if (controls::action(_("Load plan..."))) { choose(Pick::Load); return false; }
            if (ui::IsItemHovered()) ui::SetTooltip("%s",_("Replaces the current list and settings. Review all paths before preparing."));
            controls::beside(_("Save plan..."));
            if (controls::action(_("Save plan..."))) { choose(Pick::Save); return false; }
            if (ui::IsItemHovered()) ui::SetTooltip("%s",_("Includes file paths. Use a new name."));
        }
        ui::TextWrapped("%s",folder.empty() ? _("Select an existing folder.") : folder.c_str());
        {
        const controls::Form form("options",{_("Target"),_("MZF profile"),_("Machine tag"),_("Synthesis rate"),_("Output")});
        if (programs.empty()) {
            const char *names[]{"TMZ","MZT","MZT / UniCMT","TZX","ZX TAP","WAV",_("Extract each MZF"),
                                 _("Audio to TMZ"),"FLAC","AIFF","AU"};
            using tape::Target;
            controls::choice(_("Target"),&format,names,tape::codecs() ? 11 : 8);
            setFormat(format);
            controls::option(_("Treat matching MZF sizes as end addresses"),&normalizeEnd);
            if (normalizeEnd)
                controls::hint(_("Only for type 01h when the size equals start + available bytes - 1. Check all warnings before writing."));
            if (options.target == Target::Tmz) controls::option(_("Upgrade legacy blocks to 46h"),&options.upgrade);
            if (format == 0 || options.target == Target::Wav) {
                profileSettings(options,true);
                int pause=(int)options.pause;
                if (controls::stepper(_("Pause (ms)"),&pause,0,65535,100)) options.pause=(unsigned)pause;
            }
            if (options.target == Target::Wav) {
                controls::option(_("Invert polarity"),&options.invert);
                controls::also(_("Require successful MZF / MZT decoding"),&options.verifyAudio);
                controls::row(_("Synthesis rate"));
                if (ui_combo_begin("##rate",std::to_string(options.rate).c_str())) {
                    for (unsigned value : {44100u,48000u,96000u})
                        if (ui::Selectable(std::to_string(value).c_str(),options.rate == value)) options.rate = value;
                    ui_combo_end();
                }
            }
            if (options.target == Target::Decode) {
                const char *channels[]={_("Left"),_("Right")};
                int side=options.channel==1 ? 1 : 0;
                controls::row(_("Channel"));
                if (ui_segmented("##channel",channels,2,&side)) options.channel=(unsigned)side;
                controls::option(_("Keep unknown intervals"),&options.keepUnknown);
                controls::also(_("Invert polarity"),&options.invert);
                detectorSettings(options,true);
            }
        }
        controls::text(_("File name"),pattern,sizeof pattern);
        controls::hint(_("Name: {stem}, {index}, {side}"));
        controls::option(_("Resume by skipping byte-identical outputs"),&resume);
        }
        auto chooseSide=[&](size_t index) {
            const char *names[]={"-","A","B"};
            const char mark=side(index);
            int choice=mark=='A' ? 1 : mark=='B' ? 2 : 0;
            ui::SetNextItemWidth(ui::GetFrameHeight()+ui::CalcTextSize("B").x+ui::GetStyle().FramePadding.x*3);
            if (ui_combo("##side",&choice,names,3)) {
                sides.resize(paths.size(),'-');
                sides[index]=names[choice][0];
            }
            if (ui::IsItemHovered()) ui::SetTooltip("%s",_("Choose side A or B for {side}."));
#ifdef TAPEMZ_UI_PROBE
            if (!index) probeItem("batchSide");
#endif
        };
        bool useSide=SDL_strstr(pattern,"{side}")!=nullptr;
        if (useSide) controls::note(_("Choose side A or B for {side}."));
        if (!programs.empty() && (useSide || !sides.empty())) chooseSide(0);
        if (options.target==tape::Target::Wav && std::any_of(routes.begin(),routes.end(),[](auto &r){return !r.second.menus.empty();})) {
            ui::TextWrapped("%s",_("Select branches from the last preview (shared by identical tapes)"));
            ui::BeginChild("routes",{0,ui::GetFrameHeightWithSpacing()*4},ImGuiChildFlags_Borders);
            {
            const controls::Form form("routes");
            for (auto &pair : routes) {
                auto &route=pair.second;
                ui::PushID(pair.first.c_str());
                controls::line();
                ui::TextWrapped("%s",route.source.c_str());
                for (auto &menu : route.menus) {
                    unsigned i=menu.first;
                    auto &choices=menu.second;
                    auto found=route.choices.find(i);
                    auto current=found==route.choices.end() ? choices.size() : found->second;
                    auto label=[&](size_t j) {
                        return std::to_string(j+1)+" -> "+std::to_string((int)i+choices[j].offset)+"   "+choices[j].name;
                    };
                    auto caption=std::string(_("Select at index"))+" "+std::to_string(i);
                    controls::row(caption.c_str());
                    ui::PushID((int)i);
                    if (ui_combo_begin("##branch",current<choices.size() ? label(current).c_str() : _("Choose a branch"))) {
                        for (unsigned j=0; j<choices.size(); ++j) {
                            int dest=(int)i+choices[j].offset;
                            ui::PushID((int)j);
                            ui::BeginDisabled(dest<0 || dest>=(int)route.count || dest==(int)i);
                            if (ui::Selectable(label(j).c_str(),current==j)) route.choices[i]=j;
                            ui::EndDisabled();
                            ui::PopID();
                        }
                        ui_combo_end();
                    }
                    ui::PopID();
                }
                ui::PopID();
            }
            }
            ui::EndChild();
        }
        if (programs.empty()) {
            ui::Text(_("Source files: %zu"),paths.size());
            int erase=-1,from=-1,to=-1;
            ui::BeginChild("inputs",{0,std::max(ui::GetFontSize()*3,ui::GetContentRegionAvail().y-2*ui::GetFrameHeightWithSpacing())},
                           ImGuiChildFlags_Borders,ImGuiWindowFlags_HorizontalScrollbar);
            ImGuiListClipper clip;
            clip.Begin((int)paths.size());
            while (clip.Step()) for (int i=clip.DisplayStart; i<clip.DisplayEnd; ++i) {
                ui::PushID(i);
                if (ui_button_icon("##remove",ICON_LC_X,UI_BUTTON_DEFAULT,ui_px(UI_CONTROL_H))) erase=i;
                ui::SetItemTooltip("%s",_("Remove"));
                ui::SameLine();
                ui::BeginDisabled(!i);
                if (ui_button_icon("##up",ICON_LC_ARROW_UP,UI_BUTTON_DEFAULT,ui_px(UI_CONTROL_H))) { from=i; to=i-1; }
                ui::EndDisabled();
                ui::SameLine();
                ui::BeginDisabled(i+1==(int)paths.size());
                if (ui_button_icon("##down",ICON_LC_ARROW_DOWN,UI_BUTTON_DEFAULT,ui_px(UI_CONTROL_H))) { from=i; to=i+1; }
                ui::EndDisabled();
                ui::SameLine();
                chooseSide(i);
                ui::SameLine();
                ui::AlignTextToFramePadding();
                ui::Text("%d   %s",i+1,paths[i].c_str());
                ui::PopID();
            }
            ui::EndChild();
#ifdef TAPEMZ_UI_PROBE
            probeItem("batchInputs");
#endif
            if (erase>=0) eraseInput(erase);
            else if (from>=0) swapInputs(from,to);
        }
        ui::BeginDisabled(paths.empty() || folder.empty());
        execute = controls::action(_("Prepare preview"),UI_BUTTON_PRIMARY);
#ifdef TAPEMZ_UI_PROBE
        probeItem("batchPreview");
#endif
        ui::EndDisabled();
        if (execute) { accepted = false; start(false); return false; }
    } else {
        unsigned saved = 0, pending = 0, failed = 0;
        uint64_t bytes = 0;
        for (auto &item : items) {
            saved += item.saved;
            pending += !item.saved && item.size != 0;
            failed += !item.error.empty();
            if (!item.saved) bytes += item.size;
        }
        ui::TextWrapped("%s",folder.c_str());
        ui::TextWrapped(_("Pending: %u (%.2f MiB)    Saved: %u    Errors: %u"),pending,bytes/1048576.,saved,failed);
        if (options.target==tape::Target::Decode) {
            if (options.schmitt) ui::TextWrapped(_("Schmitt threshold: %.2f"),options.threshold);
            if (options.recoverHeader || options.recoverBody || options.recoverBsd)
                ui::TextWrapped("%s",_("Recovery can produce incomplete or incorrect data. Verify checksums before use."));
        }
        const bool wide=ui::GetContentRegionAvail().x>ui::GetFontSize()*60;
        const char *formats[]={_("Raw"),"MZF / MZT","ZX TAP","TMZ","TZX","WAV"};
        const auto title=std::string(_("Details"))+"###batchDetails";
        int requested=-1;
        if (ui::BeginTable("batch",wide ? 6 : 4,ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInner |
                ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY,
                {0,std::max(ui::GetFontSize()*5,ui::GetContentRegionAvail().y-5*ui::GetFrameHeightWithSpacing())})) {
            ui::TableSetupScrollFreeze(0,1);
            ui::TableSetupColumn(_("Source"));
            if (wide) {
                ui::TableSetupColumn(_("Format"));
                ui::TableSetupColumn(_("MZF profile"));
            }
            ui::TableSetupColumn(_("Output"));
            ui::TableSetupColumn(_("Status"));
            ui::TableSetupColumn("##details",ImGuiTableColumnFlags_WidthFixed,ui::CalcTextSize(_("Details")).x+ui::GetFontSize());
            ui::TableHeadersRow();
            ImGuiListClipper clip;
            clip.Begin((int)items.size());
            while (clip.Step()) for (int i=clip.DisplayStart; i<clip.DisplayEnd; ++i) {
                auto &item = items[i];
                auto status = item.saved ? _("Saved") : !item.error.empty() ? item.error.c_str() :
                              !item.warning.empty() ? item.warning.c_str() : _("Ready");
                auto name = item.source.substr(item.source.find_last_of("/\\")+1);
                ui::TableNextRow();
                auto cell=[&](const char *text) {
                    ui::TableNextColumn();
                    ui::TextUnformatted(text);
                    if (ui::IsItemHovered()) ui::SetTooltip("%s\n%s\n%u B\n%s\n%s",item.source.c_str(),
                        item.name.c_str(),item.size,item.warning.c_str(),item.error.c_str());
                };
                cell(name.c_str());
                if (wide) {
                    cell(formats[item.detected]);
                    cell(item.profile.empty() ? "-" : item.profile.c_str());
                }
                cell(item.name.c_str());
                if (!item.error.empty()) ui::PushStyleColor(ImGuiCol_Text,UI_COL_RED_TEXT);
                cell(item.renamed && item.error.empty() && !item.saved ? _("Name collision") : status);
                if (!item.error.empty()) ui::PopStyleColor();
                ui::TableNextColumn();
                ui::PushID(i);
                if (ui::Selectable(_("Details"))) requested=i;
#ifdef TAPEMZ_UI_PROBE
                if (!i) probeItem("batchDetails");
#endif
                ui::PopID();
            }
            ui::EndTable();
        }
#ifdef TAPEMZ_UI_PROBE
        probeItem("batchResults");
#endif
        if (requested>=0) {
            detail=requested;
            question::open(title.c_str());
        }
        const auto limit=ui::GetWindowViewport()->Size;
        question::place();
        ui::SetNextWindowSize({std::min(ui::GetFontSize()*45,limit.x*.85f),limit.y*.77f});
        if (ui::BeginPopupModal(title.c_str(),nullptr,ImGuiWindowFlags_NoResize)) {
            const auto &item=items.at(detail);
            auto out=item.name.empty() ? std::string{} :
                (std::filesystem::u8path(folder)/std::filesystem::u8path(item.name)).u8string();
            ui::BeginChild("description",{0,-question::footerHeight(nullptr,_("Close"))});
            ui::TextWrapped("%s #%zu   %s",_("Source"),item.input+1,formats[item.detected]);
            ui::TextWrapped("%s",item.source.c_str());
            if (!item.profile.empty()) ui::TextWrapped(_("Profile: %s"),item.profile.c_str());
            if (!out.empty()) {
                ui::Separator();
                ui::TextWrapped("%s   %u B",_("Output"),item.size);
                ui::TextWrapped("%s",out.c_str());
            }
            if (item.renamed) ui::TextWrapped("%s",_("The requested name was taken. A number was added."));
            if (!item.warning.empty()) ui::TextWrapped("%s",item.warning.c_str());
            if (!item.error.empty()) {
                ui::PushStyleColor(ImGuiCol_Text,UI_COL_RED_TEXT);
                ui::TextWrapped("%s",item.error.c_str());
                ui::PopStyleColor();
            }
            if (item.saved) ui::TextUnformatted(_("Saved"));
            ui::Separator();
            if (pending) ui::TextWrapped("%s",_("Opening a file discards all pending outputs."));
            if (programs.empty()) {
                if (controls::action(_("Open source report"))) jump={item.source,{},0,true};
#ifdef TAPEMZ_UI_PROBE
                probeItem("batchSource");
#endif
            }
            if (item.saved) {
                if (controls::action(_("Open saved file"))) jump={out,{},0,false};
#ifdef TAPEMZ_UI_PROBE
                probeItem("batchResult");
#endif
            }
            ui::EndChild();
            if (question::footer(nullptr,true,_("Close"))==question::Footer::Cancel || !jump.path.empty())
                ui::CloseCurrentPopup();
            ui::EndPopup();
            if (!jump.path.empty()) {
                items.clear();
                accepted=false;
                spool.reset();
                error.clear();
                return true;
            }
            return false;
        }
        ui::TextWrapped("%s",_("File conversions can change timing, omit metadata or discard unsupported entries. Existing files are never replaced."));
        if (pending) controls::check(_("I accept these outputs and listed losses"),&accepted);
#ifdef TAPEMZ_UI_PROBE
        if (pending) probeItem("batchConsent");
#endif
        ui::BeginDisabled(!accepted || !pending);
        execute = controls::action(_("Write pending files"),UI_BUTTON_PRIMARY);
#ifdef TAPEMZ_UI_PROBE
        if (pending) probeItem(accepted ? "batchWrite" : "batchLocked");
#endif
        ui::EndDisabled();
        if (execute) { start(true); return false; }
        controls::beside(_("Back to inputs"));
        if (controls::action(_("Back to inputs"))) { items.clear(); spool.reset(); accepted = false; }
#ifdef TAPEMZ_UI_PROBE
        probeItem("batchBack");
#endif
        if (!items.empty()) {
            controls::beside(_("Save results CSV..."));
            if (controls::action(_("Save results CSV..."))) { choose(Pick::Results); return false; }
#ifdef TAPEMZ_UI_PROBE
            probeItem("batchCsv");
#endif
            if (listSaved && request==Pick::Results) ui::TextWrapped("%s",_("Report saved."));
        }
        if (programs.empty()) {
            controls::beside(_("Save plan..."));
            if (controls::action(_("Save plan..."))) { choose(Pick::Save); return false; }
            if (failed && !pending && !items.empty()) {
                controls::beside(_("Failed inputs only"));
                if (controls::action(_("Failed inputs only"))) retryFailedInputs();
            }
        }
    }
    controls::beside(_("Close"));
    if (controls::action(_("Close")) || question::escape()) {
        items.clear();
        spool.reset();
        accepted = false;
        error.clear();
        return true;
    }
    return false;
}

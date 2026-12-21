/**
 * @file basic_import.cpp
 * @brief Čtení dat a kreslení dialogu pro BASIC-1Z016. Kontrakty jsou v hlavičce.
 */
#include "controls.hpp"
#include "basic_import.hpp"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
#include "question.hpp"
#include "libs/tape_ops/codec.hpp"
#include "imgui.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <libintl.h>
#include <memory>

/** @brief Přeloží text rozhraní v aktuálním katalogu. Argument vyhodnotí jednou. */
#define _(s) gettext(s)

namespace ui = ImGui;

tape::Result BasicImport::load(std::string file) {
    tape::Result result;
    SDL_PathInfo info{};
    if (!SDL_GetPathInfo(file.c_str(),&info) || info.type!=SDL_PATHTYPE_FILE) {
        result.error=_("Cannot open the data file.");
        return result;
    }
    std::unique_ptr<SDL_IOStream,decltype(&SDL_CloseIO)> in(SDL_IOFromFile(file.c_str(),"rb"),SDL_CloseIO);
    auto n=in ? SDL_GetIOSize(in.get()) : -1;
    if (n<0) result.error=_("Cannot open the data file.");
    else if (n>65024) result.error=_("BASIC data cannot exceed 65024 bytes.");
    else {
        result.data.resize((size_t)n);
        if (n && SDL_ReadIO(in.get(),result.data.data(),(size_t)n)!=(size_t)n)
            result.error=_("Could not read the entire file.");
        else if (SDL_GetIOSize(in.get())!=n)
            result.error=_("The file size changed while reading.");
    }
    return result;
}

void SDLCALL BasicImport::chosen(void *context,const char *const *paths,int filter) {
    (void)filter;
    if (!paths || !paths[0]) return;
    auto &form=*static_cast<BasicImport *>(context);
    form=BasicImport{};
    form.path=paths[0];
    auto stem=form.path.substr(form.path.find_last_of("/\\")+1);
    auto dot=stem.find_last_of('.');
    if (dot && dot!=std::string::npos) stem.resize(dot);
    if (stem.size()<=16 && std::all_of(stem.begin(),stem.end(),[](unsigned char c){return c>=32 && c<127;}))
        SDL_strlcpy(form.name,stem.c_str(),sizeof form.name);
    try { form.read=std::async(std::launch::async,load,form.path); }
    catch (const std::exception &e) { form.source.error=e.what(); }
}

tape::Bytes BasicImport::draw() {
    if (path.empty()) return {};
    const auto title=_("BASIC data from file");
    if (!ui::IsPopupOpen(title)) question::open(title);
    question::place();
    ui::SetNextWindowSizeConstraints({0,0},{ui::GetWindowViewport()->Size.x*.94f,ui::GetWindowViewport()->Size.y*.93f});
    ui::SetNextWindowSize({std::min(ui::GetWindowViewport()->Size.x*.92f,ui::GetFontSize()*32),0});
    if (!ui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_AlwaysAutoResize)) return {};
    tape::Bytes output;
    question::beginBody(_("Create TMZ"));
    ui::TextWrapped("%s",path.c_str());
    if (read.valid() && read.wait_for(std::chrono::milliseconds(0))==std::future_status::ready) {
        try { source=read.get(); }
        catch (const std::exception &e) { source.error=e.what(); }
    }
    if (read.valid()) ui::TextUnformatted(_("Reading..."));
    else if (!source.error.empty()) controls::problem(source.error.c_str());
    else {
        auto n=source.data.size(), count=std::max<size_t>(1,(n+255)/256);
        ui::TextWrapped(_("BASIC-1Z016: %zu bytes, %zu chunks, %zu padding bytes."),n,count,256*count-n);
        ui::TextWrapped("%s",_("Padding is kept when extracting the data."));
        const char *models[]={_("Generic"),"MZ-700","MZ-800","MZ-1500","MZ-80B"};
        const char *types[]={"BSD (03h)","BRD (04h)"};
        const controls::Form form("basic",{_("Name (ASCII)"),_("File type"),_("Machine tag"),_("Pause (ms)")});
        if (controls::text(_("Name (ASCII)"),name,sizeof name)) problem.clear();
        controls::choice(_("File type"),&type,types,2);
        controls::choice(_("Machine tag"),&machine,models,5);
        ui::SetItemTooltip("%s",_("Metadata only. This tag has no effect on timing."));
        controls::stepper(_("Pause (ms)"),&pause,0,65535,100);
        if (!problem.empty()) controls::problem(problem.c_str());
    }
    ui::EndChild();
    const bool reading=read.valid();
    const bool ready=!reading && source.error.empty();
    ui::BeginDisabled(reading);
    const auto answer=question::footer(ready ? _("Create TMZ") : nullptr);
    ui::EndDisabled();
#ifdef TAPEMZ_UI_PROBE
    if (ready) probeDialog("createBasic");
#endif
    if (answer==question::Footer::Accept) {
        auto result=tape::basicTape(source.data,name,type==1,machine,(uint16_t)pause);
        problem=std::move(result.error);
        output.swap(result.data);
    }
    if (!reading && (answer==question::Footer::Cancel || !output.empty())) {
        path.clear();
        source={};
        ui::CloseCurrentPopup();
    }
    ui::EndPopup();
    return output;
}

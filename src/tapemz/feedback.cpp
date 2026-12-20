/** @file feedback.cpp
 * @brief Chybové okno a stavový řádek nad vrstvou dialogů a uikitem. */
#include "feedback.hpp"
#include "dialogs/dialogs_imgui.h"
#include "uikit/i18n.h"
#include "uikit/toolbar.hpp"
#include "uikit/ui_scale.h"
#include "uikit/ui_table_tool.h"
#include "uikit/ui_tokens.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <imgui.h>

namespace ui = ImGui;

/** @brief Názvy operace: pro stavový řádek a pro titulek chybového okna, oba nepřeložené. */
struct OperationNames {
    const char *name; /**< Název do věty "name - OK". */
    const char *failed; /**< Titulek chybového okna. */
};

/** @brief Vrátí názvy operace. @param operation Platná operace kromě Count. @return Statická dvojice msgid. */
static const OperationNames &names(Operation operation) {
    static const OperationNames table[]={
        {N_("Open"),N_("Open failed")},
        {N_("Reload"),N_("Reload failed")},
        {N_("New Tape"),N_("Cannot create the tape")},
        {N_("Save"),N_("Save failed")},
        {N_("Save Copy As"),N_("Save failed")},
        {N_("Export"),N_("Export failed")},
        {N_("Get MZF"),N_("Export failed")},
        {N_("Put MZF"),N_("Put failed")},
        {N_("Drag and drop"),N_("Drag and drop failed")},
        {N_("Paste"),N_("Paste failed")},
        {N_("Remove"),N_("Remove failed")},
        {N_("Rename"),N_("Rename failed")},
        {N_("Edit"),N_("Edit failed")},
        {N_("Undo"),N_("Edit failed")},
        {N_("Redo"),N_("Edit failed")},
        {N_("Load session"),N_("Cannot load the session")},
        {N_("Load labels"),N_("Cannot load the labels")},
        {N_("Record audio"),N_("Recording failed")},
        {N_("New Window"),N_("Cannot open a new window")},
        {N_("Settings"),N_("Settings error")},
    };
    static_assert(sizeof table/sizeof *table==size_t(Operation::Count),"Every operation needs its names");
    return table[size_t(operation)];
}

void Feedback::ok(uint64_t host,Operation operation) { results[host]={Tone::Ok,operation,{}}; }

void Feedback::fail(uint64_t host,Operation operation,const std::string &reason,const std::string &file) {
    if (reason.empty()) return;
    results[host]={Tone::Failed,operation,{}};
    failures.push_back({host,operation,reason,file});
}

void Feedback::note(uint64_t host,Tone tone,const std::string &text) { results[host]={tone,Operation::Open,text}; }

void Feedback::retire(uint64_t host) {
    if (!host) return;
    results.erase(host);
    for (auto &failure:failures) if (failure.host==host) failure.host=0;
    if (!failures.empty() && !failures.front().host) announced=false; // Okno chyby se změnilo, ohlásíme ho znovu.
}

bool Feedback::announce() {
    if (failures.empty() || announced) return false;
    return announced=true;
}

bool Feedback::draw() {
    if (failures.empty()) return false;
    if (!dialog.open) {
        const auto &first=failures.front();
        mzdisk_dlg_error_set_text(&dialog,names(first.operation).failed,first.file.c_str(),first.reason.c_str(),nullptr);
    }
    if (mzdisk_dlg_error("failure",&dialog)!=1) return false;
    failures.pop_front();
    announced=false;
    return true;
}

std::string Feedback::text(uint64_t host,bool loaded,Tone &tone) const {
    tone=Tone::Idle;
    const auto found=results.find(host);
    if (found==results.end() || (!loaded && found->second.tone!=Tone::Failed))
        return loaded ? "" : _("No tape loaded");
    const auto &result=found->second;
    tone=result.tone;
    if (!result.text.empty()) return result.text;
    return std::string(_(names(result.operation).name))+" - "+(tone==Tone::Ok ? _("OK") : _("FAILED"));
}

float Feedback::height() { return ui_statusline_height(); }

/** @brief Popíše zobrazenou pásku pro pravou část řádku.
 * @param doc Platný index pásky. @return Formát a počet položek, u WAV parametry zvuku. */
static std::string summary(const TapeDocument &doc) {
    char text[160];
    if (doc.format==TAPE_WAV) {
        SDL_snprintf(text,sizeof text,_("%u Hz, %u channels, %u frames"),doc.rate,doc.channels,doc.frames);
        return std::string("WAV, ")+text;
    }
    if (doc.format==TAPE_RAW) return _("Raw");
    const char *format=doc.format==TAPE_MZF ? (doc.count>1 ? "MZT" : "MZF") : doc.format==TAPE_TAP ? "ZX TAP" :
                       doc.format==TAPE_TMZ ? "TMZ" : "TZX";
    SDL_snprintf(text,sizeof text,_("%u entries"),doc.count);
    return std::string(format)+", "+text;
}

void Feedback::drawLine(uint64_t host,const TapeDocument *doc,const std::vector<Job> &jobs) const {
    const float row=height(),edge=ui_px(UI_ROW_GAP);
    const float width=ui::GetWindowWidth()-2*edge;
    const auto flags=ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse;
    ui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(0,0));
    if (jobs.empty()) {
        Tone tone;
        const auto left=text(host,doc!=nullptr,tone);
        ui::SetCursorPos({edge,ui::GetWindowHeight()-row});
        ui::BeginChild("status",{width,row},0,flags);
        ui_statusline_tone(left.c_str(),tone==Tone::Ok ? UI_STATUS_OK : tone==Tone::Failed ? UI_STATUS_ERROR : UI_STATUS_IDLE,
                           doc ? summary(*doc).c_str() : nullptr);
        ui::EndChild();
    }
    // Čtení i zápis mohou běžet zároveň, každý přenos má svůj díl řádku i tlačítko.
    const float part=jobs.empty() ? 0 : width/jobs.size();
    for (size_t i=0;i<jobs.size();++i) {
        const auto &job=jobs[i];
        const std::string percent=job.percent<0 ? "" : std::to_string(job.percent)+" %";
        ui::PushID(int(i));
        ui::PushFont(nullptr,UI_FONT_SMALL);
        const float button=ui::CalcTextSize(job.cancel).x+2*ui::GetStyle().FramePadding.x;
        const float line=std::max(1.f,part-button-2*edge);
        ui::SetCursorPos({edge+i*part,ui::GetWindowHeight()-row});
        ui::BeginChild("status",{line,row},0,flags);
        ui_statusline_set_next_left_tooltip(job.path.c_str());
        ui_statusline_tone(job.text,UI_STATUS_WARN,percent.c_str());
        ui::EndChild();
        ui::SetCursorPos({edge+i*part+line+edge,ui::GetWindowHeight()-row+(row-ui::GetTextLineHeight())*.5f});
        if (ui::SmallButton(job.cancel)) job.stop();
        ui::PopFont();
        ui::PopID();
    }
    ui::PopStyleVar();
}

/**
 * @file audio_settings.cpp
 * @brief Kreslení oddílu Audio a řízení měřidla, zkušebního tónu a příposlechu nad konceptem nastavení.
 */
#include "audio_settings.hpp"
#include "controls.hpp"
#include "monitor_button.hpp"
#include "settings_controls.hpp"
#include "uikit/ui_widgets.h"
#include <imgui.h>
#include <algorithm>
#include <libintl.h>
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif

/** @brief Vyhledá překlad jednou vyhodnoceného řetězce. */
#define _(s) gettext(s)
namespace ui=ImGui;
using tapeui::px;

namespace audio {
namespace {

/** @brief Stav oddílu mezi snímky, jen pro hlavní vlákno. Jeho adresa je vlastníkem linky v Session::claim().
 * @invariant Mimo otevřený dialog je shown false, tón neexistuje a linku panel nedrží. */
struct Panel {
    bool shown=false; /**< Oddíl se od leaveSettings() už kreslil a seznamy jsou načtené. */
    std::vector<Device> outputs; /**< Výstupy z posledního load(). */
    std::vector<Device> inputs; /**< Vstupy z posledního load(). */
    std::string failure; /**< Chyba zvuku SDL nebo čtení seznamů. */
    std::string inputError; /**< Proč neběží měřidlo zvoleného vstupu. */
    std::string notice; /**< Proč nejde tón nebo příposlech. */
    Stream tone; /**< Hrající zkušební tón. */
    SDL_AudioDeviceID toneDevice=0; /**< Fyzický výstup, na kterém byl tón otevřen. */
    Line used; /**< Koncept, podle kterého teď běží měřidlo, tón a příposlech. */
    bool watched=false; /**< Vstup z used už se zkoušel otevřít, znovu až po změně nebo Refresh devices. */
} panel;

/** @brief Načte seznamy zařízení, neúspěch popíše v panel.failure. */
void load() {
    panel.outputs.clear();
    panel.inputs.clear();
    if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        panel.failure=SDL_GetError();
        return;
    }
    std::string second;
    panel.outputs=devices(false,&panel.failure);
    panel.inputs=devices(true,&second);
    if (panel.failure.empty()) panel.failure=second;
}

/** @brief Zavře měřidlo s příposlechem a uvolní linku, pokud ji nedrží ještě tón. Cizí linku nechá být. */
void closeInput(Session &session) {
    if (session.owner()!=&panel) return;
    session.probe.close();
    session.monitor.stop();
    session.meter.reset();
    if (!panel.tone) session.release(&panel);
}

/** @brief Spustí příposlech měřeného vstupu do zařízení z konceptu, neúspěch popíše v panel.notice.
 * @pre Panel drží linku a sonda je otevřená. */
void startMonitor(const Line &draft,Session &session) {
    panel.notice=session.monitor.start(resolve(draft.listen,false),resolve(draft.out,false).id,
                                       Probe::format(),session.monitorGain);
    if (!panel.notice.empty()) session.monitorWanted=false;
}

/** @brief Pustí do výstupu z konceptu sekundový obdélník 1 kHz v plném rozsahu, předchozí tón nahradí.
 * Změnu úrovně a polarity v konceptu za běhu uplatní run().
 * @return Prázdný text při úspěchu, jinak hlášení nebo chyba SDL. Linku pak uvolní nejpozději run(). */
std::string playTone(const Line &draft,Session &session) {
    constexpr int rate=48000,half=rate/1000/2;
    panel.tone.reset();
    const auto output=resolve(draft.out,false);
    if (output.state!=State::Ready) {
        load();
        return _("Output to the computer is not available.");
    }
    if (!session.claim(&panel)) return _("The line to the computer is already in use.");
    std::vector<uint8_t> samples(rate+rate/10,128);
    for (int i=0; i<rate; ++i) samples[i]=i/half%2 ? 0 : 255;
    if (draft.outInvert) invert(samples.data(),rate);
    const SDL_AudioSpec format{SDL_AUDIO_U8,1,rate};
    Stream next(SDL_OpenAudioDeviceStream(output.id,&format,nullptr,nullptr));
    if (!next || !SDL_SetAudioStreamGain(next.get(),draft.outLevel/100.f) ||
        !SDL_PutAudioStreamData(next.get(),samples.data(),int(samples.size())) ||
        !SDL_FlushAudioStream(next.get()) || !SDL_ResumeAudioStreamDevice(next.get())) {
        const std::string problem=SDL_GetError();
        next.reset();
        if (!session.probe.active()) session.release(&panel);
        return problem;
    }
    panel.tone=std::move(next);
    panel.toneDevice=output.id;
    return {};
}

/** @brief Přizpůsobí měřidlo, tón a příposlech konceptu a vyčte nové vzorky vstupu. */
void run(const Line &draft,Session &session) {
    const bool output=!(draft.out==panel.used.out),route=output || !(draft.listen==panel.used.listen);
    const bool level=draft.outLevel!=panel.used.outLevel,polarity=draft.outInvert!=panel.used.outInvert;
    if (!(draft.in==panel.used.in) || draft.inInvert!=panel.used.inInvert) {
        panel.watched=false;
        panel.inputError.clear();
    }
    panel.used=draft;
    if (output) panel.tone.reset();
    if (route) {
        panel.notice.clear();
        if (session.owner()==&panel && session.monitor.active()) startMonitor(draft,session);
    }
    // Za tónem je ve frontě krátké ticho, zavření zařízení tak konec tónu neusekne.
    if (panel.tone && SDL_GetAudioStreamQueued(panel.tone.get())<=0) panel.tone.reset();
    // Vzorky tónu už čekají ve frontě s původní polaritou, úroveň se uplatní až při jejich odběru.
    if (panel.tone && polarity) panel.notice=playTone(draft,session);
    else if (panel.tone && level && !SDL_SetAudioStreamGain(panel.tone.get(),draft.outLevel/100.f)) {
        panel.notice=SDL_GetError();
        panel.tone.reset();
    }
    const auto input=pick(panel.inputs,draft.in);
    if (input.state!=State::Ready) {
        panel.watched=false;
        closeInput(session);
        return;
    }
    if (!session.claim(&panel)) {
        panel.watched=false;
        return;
    }
    if (!panel.watched) {
        panel.watched=true;
        session.meter.reset();
        panel.inputError=session.probe.open(input.id,draft.inInvert);
        if (panel.inputError.empty() && session.monitorWanted && !session.monitor.active()) startMonitor(draft,session);
    }
    session.probe.poll(session.meter,&session.monitor);
    if (session.probe.lost()) {
        load();
        panel.inputError=_("Recording input disconnected.");
    }
    if (!session.probe.active()) closeInput(session);
}

/** @brief Nakreslí výběr zařízení. Vybrané chybějící zařízení zůstane v seznamu označené jako nedostupné.
 * @param id Identita pole. @param none Přeložený název nenastavené volby.
 * @param list Nabízená zařízení. @param hidden Zařízení, které se nenabízí.
 * @param value Zařízení v konceptu, změní se po volbě. */
void choose(const char *id,const char *none,const std::vector<Device> &list,const Endpoint &hidden,Endpoint &value) {
    std::vector<Endpoint> values{Endpoint{}};
    std::vector<std::string> labels{none};
    int selected=0;
    for (const auto &device:list) {
        const auto item=endpoint(device);
        if (item==hidden) continue;
        if (item==value) selected=int(values.size());
        values.push_back(item);
        labels.push_back(label(device));
    }
    if (value.set() && !selected) {
        selected=int(values.size());
        values.push_back(value);
        labels.push_back(label(value)+" "+_("(unavailable)"));
    }
    std::vector<const char *> names;
    for (const auto &text:labels) names.push_back(text.c_str());
    const int picked=settingsChoice(id,names.data(),int(names.size()),selected);
    if (picked!=selected) value=values[size_t(picked)];
}

/** @brief Nakreslí zalomený text. @param text Přeložený text. @param color Barva textu. */
void message(const char *text,ImU32 color) {
    ui::PushStyleColor(ImGuiCol_Text,color);
    ui::TextWrapped("%s",text);
    ui::PopStyleColor();
}

/** @brief Nastaví dalším prvkům ImGui výšku ostatních prvků dialogu, volající styl vrátí přes PopStyleVar(). */
void pushHeight() {
    ui::PushStyleVar(ImGuiStyleVar_FramePadding,{px(12),std::max(0.f,(px(UI_CONTROL_H)-ui::GetFontSize())*.5f)});
}

/** @brief Nakreslí tlačítko. @param label Přeložený popisek. @return True po stisku. */
bool button(const char *label) {
    pushHeight();
    const bool pressed=ui::Button(label);
    ui::PopStyleVar();
    return pressed;
}

/** @brief Nakreslí měřidlo vstupu nebo důvod, proč neběží. @param busy Linku drží někdo jiný. */
void drawMeter(const Session &session,bool busy) {
    const bool active=!busy && session.probe.active();
    if (active) for (int i=0; i<2; ++i) {
        settingsRow(i ? _("Right") : _("Left"));
        pushHeight();
        controls::levelBar(session.meter.peak[i]/32768.f,session.meter.hold[i]/32768.f);
        ui::PopStyleVar();
#ifdef TAPEMZ_UI_PROBE
        if (!i) probeItem("audioMeter");
#endif
    }
    const float indent=settingsIndent();
    if (indent) ui::Indent(indent);
    if (busy) message(_("The line to the computer is in use."),UI_COL_TEXT_SECONDARY);
    if (active) ui::Text(_("Samples at limits: %u"),session.meter.clipped.load());
    if (!panel.inputError.empty()) message(panel.inputError.c_str(),UI_COL_RED_TEXT);
    if (indent) ui::Unindent(indent);
}

/** @brief Nakreslí společné tlačítko příposlechu s jeho hlasitostí a stavem a stisk provede. */
void drawMonitor(const Line &draft,Session &session) {
    const bool input=session.probe.active() || !session.mayMonitor(&panel);
    const bool toggle=monitorButton(session,&panel,false,input ? nullptr : _("Recording input is not available."));
#ifdef TAPEMZ_UI_PROBE
    probeItem("audioMonitor");
#endif
    ui::SameLine();
    monitorVolume(session,px(160));
    controls::secondary("%s",monitorStatus(session));
    message(_("Monitoring is delayed and not exact."),UI_COL_TEXT_SECONDARY);
    if (!toggle) return;
    panel.notice.clear();
    if (session.setMonitoring(&panel,!session.monitorOn()) && session.probe.active()) startMonitor(draft,session);
}

}

bool drawSettings(Line &draft,Session &session) {
    const controls::Scope scope("audio");
    const Line before=draft;
    if (!panel.shown) {
        panel.shown=true;
        panel.used=draft;
        load();
    }
    if (draft.out.set() && draft.listen==draft.out) draft.listen={};
    run(draft,session);
    const bool busy=session.owner() && session.owner()!=&panel;
    const float indent=settingsIndent();
    settingsSection(_("Audio"));

    settingsRow(_("Output to computer"));
    choose("##output",_("Not set"),panel.outputs,{},draft.out);
#ifdef TAPEMZ_UI_PROBE
    probeItem("audioOut");
#endif
    settingsRow(_("Output level"));
    float level=float(draft.outLevel);
    if (ui_slider_float("##level",&level,0,100,"%.0f %%",100)) draft.outLevel=std::clamp(int(level+.5f),0,100);
    if (indent) ui::Indent(indent);
    settingsOption(_("Invert output polarity"),draft.outInvert);
    ui::BeginDisabled(busy || pick(panel.outputs,draft.out).state!=State::Ready);
    if (button(_("Test tone"))) panel.notice=playTone(draft,session);
    ui::EndDisabled();
#ifdef TAPEMZ_UI_PROBE
    probeItem("audioTone");
#endif
    if (indent) ui::Unindent(indent);

    settingsRow(_("Input from computer"));
    choose("##input",_("Not set"),panel.inputs,{},draft.in);
#ifdef TAPEMZ_UI_PROBE
    probeItem("audioIn");
#endif
    if (indent) ui::Indent(indent);
    settingsOption(_("Invert input polarity"),draft.inInvert);
    if (indent) ui::Unindent(indent);
    drawMeter(session,busy);
    if (indent) ui::Indent(indent);
    drawMonitor(draft,session);
    if (indent) ui::Unindent(indent);

    settingsRow(_("Listening device"));
    choose("##listen",_("System default"),panel.outputs,draft.out,draft.listen);
    if (indent) ui::Indent(indent);
    const bool taken=defaultIsLine(pick(panel.outputs,draft.out).id);
    if (taken || (draft.out.set() && !draft.listen.set())) {
        message(taken ? _("The system default output is the line to the computer. Sounds of other programs will reach it.") :
                _("The system default output should not be the line to the computer."),
                taken ? UI_COL_RED_TEXT : UI_COL_TEXT_SECONDARY);
#ifdef TAPEMZ_UI_PROBE
        probeItem("audioNote");
#endif
    }
    if (!panel.notice.empty()) message(panel.notice.c_str(),UI_COL_RED_TEXT);
    if (!panel.failure.empty()) message(panel.failure.c_str(),UI_COL_RED_TEXT);
    if (button(_("Refresh devices"))) {
        load();
        panel.watched=false;
        panel.notice.clear();
        panel.inputError.clear();
    }
    if (indent) ui::Unindent(indent);
    return !(draft==before);
}

void handleSettingsEvent(const SDL_Event &event,Session &session) {
    if (!panel.tone || event.type!=SDL_EVENT_AUDIO_DEVICE_REMOVED || event.adevice.recording || !event.adevice.which ||
        (event.adevice.which!=panel.toneDevice && event.adevice.which!=SDL_GetAudioStreamDevice(panel.tone.get()))) return;
    panel.tone.reset();
    if (!session.probe.active()) session.release(&panel);
    load();
    panel.notice=_("Output to the computer is not available.");
}

void leaveSettings(Session &session) {
    if (!panel.shown) return;
    panel.tone.reset();
    closeInput(session);
    panel=Panel{};
}

}

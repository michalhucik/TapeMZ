/**
 * @file deck.cpp
 * @brief Transport SDL3, náhled průběhu a výběr po vzorcích.
 */
#include "tape_colors.hpp"
#include "deck.hpp"
#include "monitor_button.hpp"
#include "question.hpp"
#include "libs/tzx/tzx.h"
#include "controls.hpp"
#include "uikit/IconsLucide.h"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
#include "uikit/toolbar.hpp"
#include "uikit/ui_widgets.h"
#include "imgui.h"
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <charconv>
#include <stdexcept>
#include <libintl.h>

/** @brief Přeloží text transportu, argument vyhodnocuje jednou. */
#define _(s) gettext(s)
namespace ui = ImGui;

void Deck::install(tape::Result next) {
    unsigned size=0;
    for (auto &step:next.route) {
        if (step.index>=262144 || !next.rate || step.begin>step.end || step.end>next.data.size())
            throw std::invalid_argument(_("Invalid selection or destination."));
        size=std::max(size,step.index+1);
    }
    std::vector<Visits> map(size);
    for (unsigned i=0;i<next.route.size();++i) {
        auto &slot=map[next.route[i].index];
        if (!slot.count++) slot.first=i;
    }
    visits.swap(map);
    close();
    ++generation;
    signal = std::move(next);
    playing = waiting = repeat = false;
    nextOccurrence = stopAfter = 0;
    queued = head = origin = left = right = start = anchor = boundary = 0;
    zoom = 1;
    views=0;
    dragging=false;
    error.clear();
}

Deck::~Deck() { close(); }

void Deck::releaseLine() {
    if (!session || session->owner()!=this) return;
    session->monitor.stop();
    session->release(this);
}

void Deck::close() {
    device.reset();
    streamId=0;
    releaseLine();
}

void Deck::failed() {
    error = SDL_GetError();
    close();
    playing = false;
    queued = head;
}

audio::Endpoint Deck::destination(Target next) const {
    if (!session) return {};
    return next==Target::Send ? session->line.out : session->line.listen;
}

bool Deck::find(Target next,SDL_AudioDeviceID &id) {
    const auto wanted=destination(next);
    if (next==Target::Send && !wanted.set()) {
        error=settingsHint=_("Set the output to the computer in Settings first.");
        return false;
    }
    if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        error=SDL_GetError();
        return false;
    }
    const auto found=audio::resolve(wanted,false);
    if (found.state==audio::State::Missing) {
        if (next==Target::Send) error=settingsHint=_("Output to the computer is not available.");
        else error=_("Listening device is not available. Choose one in Settings.");
        return false;
    }
    if (session && next==Target::Listen && found.state==audio::State::Unset &&
        audio::defaultIsLine(audio::resolve(session->line.out,false).id)) {
        error=settingsHint=_("Listening would play to the line to the computer. Choose a listening device in Settings.");
        return false;
    }
    id=found.state==audio::State::Ready ? found.id : SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
    return true;
}

bool Deck::setTarget(Target next) {
    if (next==aim && !outputLost) return true;
    SDL_AudioDeviceID id=SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
    if (!find(next,id) && next==Target::Send) return false;
    error.clear();
    pause();
    close();
    aim=next;
    deviceId=id;
    outputLost=false;
    return true;
}

void Deck::startMonitor() {
    error=session->monitor.start(audio::resolve(session->line.listen,false),deviceId,
                                 {SDL_AUDIO_U8,1,(int)signal.rate},session->monitorGain);
    if (!error.empty()) session->monitorWanted=false;
}

void Deck::setMonitoring(bool wanted) {
    if (session && session->setMonitoring(this,wanted)) startMonitor();
}

void Deck::handleEvent(const SDL_Event &event) {
    if (!device || event.type!=SDL_EVENT_AUDIO_DEVICE_REMOVED || event.adevice.recording || !event.adevice.which) return;
    const auto id=event.adevice.which;
    if (id!=streamId && (deviceId==SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK || id!=deviceId)) return;
    playing=waiting=false;
    queued=head;
    close();
    outputLost=deviceId!=SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
    error=_("Playback device disconnected. Choose an output before continuing.");
}

/** @brief Popisky cílů v pořadí Deck::Target. @return Vypůjčené překlady platné do změny jazyka. */
static std::array<const char *,2> targetNames() { return {_("Listen"),_("Send to computer")}; }

void Deck::targetSwitch(bool icons) {
    const auto names=targetNames();
    const char *symbols[]={ICON_LC_HEADPHONES,ICON_LC_CABLE};
    int choice=outputLost ? -1 : int(aim);
    const bool changed=ui_segmented("##target",icons ? symbols : names.data(),2,&choice);
    const auto lo=ui::GetItemRectMin(),hi=ui::GetItemRectMax();
    if (icons && ui::IsItemHovered()) ui::SetTooltip("%s",names[ui::GetIO().MousePos.x>=(lo.x+hi.x)/2]);
    if (changed) setTarget(Target(choice));
}

void Deck::sendingStatus(bool compact) {
    const int level=playing ? int(volume()*100+.5f) : session->line.outLevel;
    ui::AlignTextToFramePadding();
    ui::PushStyleColor(ImGuiCol_Text,playing ? UI_COL_ACCENT_TEXT : UI_COL_TEXT_SECONDARY);
    ui::Text(_("Sending at %d %%"),level);
    ui::PopStyleColor();
    ui::SameLine();
    const bool toggle=audio::monitorButton(*session,this,compact);
#ifdef TAPEMZ_UI_PROBE
    probeItem("monitorSend");
#endif
    if (toggle) setMonitoring(!session->monitorOn());
}

void Deck::monitor(float level,bool silence) {
    gain=std::clamp(level,0.f,1.f);
    muted=silence;
    if (device && aim==Target::Listen && !SDL_SetAudioStreamGain(device.get(),muted ? 0.f : gain)) failed();
}

float Deck::volume() const {
    if (device) return SDL_GetAudioStreamGain(device.get());
    if (aim==Target::Send) return session->line.outLevel/100.f;
    return muted ? 0.f : gain;
}

void Deck::volumeSlider() {
    float level=gain*100;
    ui::SetNextItemWidth(-1);
    if (ui_slider_float("##gain",&level,0,100,"%.0f %%",25)) monitor(level/100,muted);
    if (ui::IsItemHovered()) ui::SetTooltip("%s",_("Monitor volume only"));
}

void Deck::play() { launch(false); }

void Deck::launch(bool resume) {
    if (playing || signal.data.empty()) return;
    // Nové nastavení platí až po zastavení, další průchod nebo skok zůstane na otevřeném zařízení
    // a odesílá se stejnou úrovní a polaritou.
    if (!resume || !device) {
        SDL_AudioDeviceID id=0;
        if (!find(aim,id)) return;
        if (id!=deviceId) close();
        deviceId=id;
        inverted=aim==Target::Send && session->line.outInvert;
        if (aim==Target::Send) sendGain=session->line.outLevel/100.f;
    }
    outputLost=false;
    const bool send=aim==Target::Send;
    if (send && !session->claim(this)) {
        error=_("The line to the computer is already in use.");
        return;
    }
    if (!device) {
        SDL_AudioSpec spec{SDL_AUDIO_U8, 1, (int)signal.rate};
        device.reset(SDL_OpenAudioDeviceStream(deviceId, &spec, nullptr, nullptr));
        streamId=device ? SDL_GetAudioStreamDevice(device.get()) : 0;
        if (!streamId) return failed();
    }
    if (!SDL_SetAudioStreamGain(device.get(),send ? sendGain : muted ? 0.f : gain)) return failed();
    error.clear();
    const bool range = left < right;
    boundary = range ? right : (unsigned)signal.data.size();
    if ((head>=boundary && !waiting) || (range && (head<left || head>=right))) {
        head=range ? left : 0;
        nextOccurrence=0;
    }
    stopAfter=0;
    // Shodné časy nejsou totožné příkazy. Přeskočíme jen již dosažené výskyty.
    auto first=std::lower_bound(signal.route.begin()+nextOccurrence,signal.route.end(),head,
        [](const tape::Occurrence &part,unsigned pos){ return part.begin<pos; });
    for (auto it=first;it!=signal.route.end();++it) {
        if (it->begin>boundary || (range && it->begin==boundary)) break;
        if (it->stop) {
            boundary=it->begin;
            stopAfter=(size_t)(it-signal.route.begin())+1;
            break;
        }
    }
    if (!waiting) origin = head;
    waiting = false;
    queued = monitored = head;
    primed = false;
    if (send && session->monitorWanted && !(resume && session->monitor.active())) startMonitor();
    playing = true;
    update();
    if (playing && !SDL_ResumeAudioStreamDevice(device.get())) failed();
}

bool Deck::halt(bool keep) {
    playing = false;
    waiting = false;
    if (device) {
        int remaining = -1;
        if (SDL_PauseAudioStreamDevice(device.get())) remaining = SDL_GetAudioStreamQueued(device.get());
        // Zavření příposlechu chvíli trvá, linka už při něm stojí.
        if (!keep) releaseLine();
        if (remaining < 0 || !SDL_ClearAudioStream(device.get())) {
            failed();
            return false;
        }
        head = queued - std::min<unsigned>(queued, remaining);
    }
    queued = head;
    return true;
}

void Deck::pause() { halt(); }

void Deck::setView(unsigned first,unsigned factor) {
    const auto n=(unsigned)signal.data.size();
    factor=std::clamp(factor,1u,std::max(n/32,1u));
    first=std::min(first,n-n/factor);
    if (zoom==factor && start==first) return;
    if (views==history.size()) {
        std::move(history.begin()+1,history.end(),history.begin());
        --views;
    }
    history[views++]=view();
    zoom=factor;
    start=first;
}

bool Deck::back() {
    if (!views) return false;
    pause();
    const auto previous=history[--views];
    start=previous.first;
    zoom=previous.factor;
    return true;
}

void Deck::selectRange(unsigned first, unsigned last) {
    unsigned n = (unsigned)signal.data.size();
    if (!n || first > last || last > n) return;
    pause();
    left = first;
    right = last;
    seek(first);
    unsigned width = std::max(32u,last-first);
    unsigned factor = std::max(1u,n/(width+width/5));
    unsigned margin = (n/factor-(last-first))/2;
    setView(first > margin ? first-margin : 0u,factor);
}

void Deck::seek(unsigned sample) {
    const bool resume = playing;
    halt(resume);
    // Zvuk z původního místa už by se jen pletl do nového.
    if (resume && session && session->owner()==this) session->monitor.clear();
    place(sample);
    if (resume) launch(true);
}

void Deck::place(unsigned sample) {
    nextOccurrence=stopAfter=0;
    queued = head = monitored = std::min<unsigned>(sample, signal.data.size());
}

const uint8_t *Deck::batch(unsigned first,unsigned count) {
    const uint8_t *samples = signal.data.data()+first;
    if (!inverted) return samples;
    flipped.assign(samples,samples+count);
    audio::invert(flipped.data(),flipped.size());
    return flipped.data();
}

void Deck::update() {
    if (!playing) return;
    int pending = SDL_GetAudioStreamQueued(device.get());
    if (pending < 0) return failed();
    head = queued - std::min<unsigned>(pending, queued);
    if (head == boundary) {
        // Podle error poznat selhání nejde, může v něm čekat hlášení příposlechu.
        const bool again = !stopAfter && repeat;
        if (!halt(again)) return;
        waiting=stopAfter!=0;
        if (waiting) nextOccurrence=stopAfter;
        if (again) {
            place(left < right ? left : 0);
            launch(true);
        }
        return;
    }
    const bool send = aim==Target::Send;
    if (send && primed && !pending) {
        halt();
        error = _("Sending to the computer was interrupted.");
        return;
    }
    const unsigned ahead = std::min(boundary, head + signal.rate/4);
    unsigned goal = send ? boundary : ahead;
#ifdef TAPEMZ_RECORDER_TEST
    if (send && testAhead) goal = std::min(boundary, head + testAhead);
#endif
    if (goal > queued) {
        // Po částech, obrácená kopie dlouhé pásky by zabrala tolik paměti co páska.
        while (queued < goal) {
            const unsigned count = std::min(goal-queued, 65536u);
            if (!SDL_PutAudioStreamData(device.get(), batch(queued,count), (int)count)) return failed();
            queued += count;
        }
        primed = true;
        if (queued == boundary && !SDL_FlushAudioStream(device.get())) return failed();
    }
    if (!send) return;
    // Zastavený příposlech nic nedluží, po zapnutí dostane celé okno od hlavy.
    monitored = session->monitor.active() ? std::max(monitored, head) : head;
    if (ahead > monitored) {
        session->monitor.feed(batch(monitored,ahead-monitored), (int)(ahead-monitored));
        monitored = ahead;
    }
}

int Deck::current() const {
    if (waiting && nextOccurrence) return (int)signal.route[nextOccurrence-1].index;
    auto it = std::upper_bound(signal.route.begin(), signal.route.end(), head,
        [](unsigned pos, const tape::Occurrence &o) { return pos < o.begin; });
    return it == signal.route.begin() ? -1 : (int)(it-1)->index;
}

const tape::Occurrence *Deck::firstVisit(unsigned index,unsigned *count) const {
    auto slot=index<visits.size() ? visits[index] : Visits{};
    if (count) *count=slot.count;
    return slot.count ? &signal.route[slot.first] : nullptr;
}

void Deck::locate(unsigned index) {
    if (playing) return;
    if (auto part=firstVisit(index)) seek(part->begin);
}

/**
 * @brief Převede absolutní polohu na minuty, sekundy a milisekundy.
 * @param sample Index vzorku.
 * @param rate Nenulová frekvence v Hz.
 * @return Vlastněný text, bez změny přehrávání.
 */
static std::string stamp(unsigned sample, unsigned rate) {
    char text[48];
    unsigned ms = (unsigned)((uint64_t)sample*1000/rate);
    std::snprintf(text, sizeof text, "%02u:%02u.%03u", ms/60000, ms/1000%60, ms%1000);
    return text;
}

std::string Deck::axisValue(unsigned sample,unsigned rate,Unit scale) {
    if (!rate) return {};
    if (scale==Unit::Samples) return std::to_string(sample);
    if (scale==Unit::Time || scale==Unit::Auto) return stamp(sample,rate);
    const auto units=scale==Unit::Cycles ? TZX_DEFAULT_CPU_CLOCK : 1000000;
    const auto count=(uint64_t(sample)*units+rate/2)/rate;
    if (scale!=Unit::Seconds) return std::to_string(count);
    char text[48];
    std::snprintf(text,sizeof text,"%llu.%06u",(unsigned long long)(count/1000000),unsigned(count%1000000));
    return text;
}

int Deck::controls() {
    if (signal.data.empty()) return -1;
    const bool small = ui::GetContentRegionAvail().x < 49*ui::GetFontSize();
    const float right = ui::GetCursorScreenPos().x+ui::GetContentRegionAvail().x;
    int selected = -1;
    if (tapeui::tool("\uE3E9",cues.empty() ? _("Previous block") : _("Previous"),true,true)) {
        seek(head ? interval(head-1).first : 0);
        selected = current();
    }
#ifdef TAPEMZ_UI_PROBE
    probeItem("prevInterval");
#endif
    ui::SameLine();
    if (tapeui::tool(playing ? "\uE07F" : "\uE080",playing ? _("Pause") : waiting ? _("Resume") : _("Play"),true,small) ||
        (!ui::GetIO().WantTextInput && ui::Shortcut(ImGuiKey_Space))) {
        if (playing) pause(); else play();
    }
    ui::SameLine();
    if (tapeui::tool("\uE083",_("Stop"),true,small)) { pause(); seek(origin); selected = current(); }
    ui::SameLine();
    if (tapeui::tool("\uE3EA",cues.empty() ? _("Next block") : _("Next"),true,true)) {
        auto pos=interval(head).second;
        if (pos<signal.data.size()) {
            seek(pos);
            selected=current();
        }
    }
#ifdef TAPEMZ_UI_PROBE
    probeItem("nextInterval");
#endif
    ui::SameLine();
    const bool send=aim==Target::Send;
    const bool silenced=muted && !send;
    if (silenced) ui::PushStyleColor(ImGuiCol_Text,UI_COL_ACCENT_TEXT);
    const bool toggle=tapeui::tool(silenced ? "\uE1AC" : "\uE1AB",silenced ? _("Unmute") : _("Mute"),!send,true,
                                   nullptr,_("Monitor volume only"));
    if (silenced) ui::PopStyleColor();
    if (toggle) monitor(gain,!muted);
#ifdef TAPEMZ_UI_PROBE
    probeItem("toggleMute");
#endif
    ui::SameLine();
    const auto now=stamp(head,signal.rate);
    const auto full=now+" / "+stamp((unsigned)signal.data.size(),signal.rate);
    const float gap=ui::GetStyle().ItemSpacing.x;
    const float whole=ui::CalcTextSize(full.c_str()).x;
    // Místo pro prvky za časem, jejich popisky se liší podle jazyka. Na délku času dojde až po popiscích.
    float rest=0;
    if (!small) rest=gap*2+tapeui::px(UI_CONTROL_H)+ui::CalcTextSize(_("Loop")).x+
        (send ? ui::CalcTextSize(_("Sending at %d %%")).x+gap+tapeui::toolWidth(_("Monitor")) : tapeui::px(120));
    const bool icons=small || ui::GetContentRegionAvail().x<ui_segmented_fit_width(targetNames().data(),2)+gap+whole+rest;
    if (icons && send && !small) rest-=tapeui::toolWidth(_("Monitor"))-tapeui::toolWidth("",true);
    {
        const controls::Scope scope("target");
        targetSwitch(icons);
#ifdef TAPEMZ_UI_PROBE
        const auto lo=ui::GetItemRectMin(),hi=ui::GetItemRectMax();
        probePoint("barListen",(lo.x*3+hi.x)/4,(lo.y+hi.y)/2);
        probePoint("barSend",(lo.x+hi.x*3)/4,(lo.y+hi.y)/2);
#endif
    }
    ui::SameLine();
    ui::AlignTextToFramePadding();
    bool shortTime=ui::GetContentRegionAvail().x<whole+rest;
    ui::TextUnformatted((shortTime ? now : full).c_str());
    if (shortTime && ui::IsItemHovered()) ui::SetTooltip("%s",full.c_str());
    if (!small) {
        ui::SameLine();
        ui_checkbox(_("Loop"), &repeat);
        ui::SameLine();
        if (aim==Target::Send) {
            sendingStatus(icons);
            // Bez místa zůstává hlasitost příposlechu jen v panelu.
            if (right-ui::GetItemRectMax().x-gap>=tapeui::px(audio::monitorVolumeWidth)) {
                ui::SameLine();
                audio::monitorVolume(*session,-1);
            }
        } else volumeSlider();
    }
    // Chyba výstupu nesmí přepsat výsledek souběžného exportu ani zavřít jeho dialog.
    if (!error.empty()) {
        const auto title=_("Playback output");
        if (!ui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup)) question::open(title);
        question::place();
        ui::SetNextWindowSize({std::min(ui::GetWindowViewport()->Size.x*.9f,tapeui::px(410)),0});
        if (ui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
            ui::TextWrapped("%s",error.c_str());
            const bool offer=offersSettings();
            const auto answer=question::footer(offer ? _("Open Settings") : nullptr,true,offer ? _("Close") : _("OK"));
            if (answer!=question::Footer::Wait) {
                settingsRequested=answer==question::Footer::Accept;
                error.clear();
                ui::CloseCurrentPopup();
            }
            ui::EndPopup();
        }
    }
    return selected;
}

void Deck::replaceCues(std::vector<tape::Cue> next,uint64_t &version) {
    cueHistory.reserve(17);
    cueHistory.resize(cueCursor);
    cueHistory.push_back({std::move(cues),version});
    if (cueHistory.size()>16) cueHistory.erase(cueHistory.begin());
    cueCursor=cueHistory.size();
    cues=std::move(next);
    cueSerial=std::max(cueSerial,version)+1;
    version=cueSerial;
}

void Deck::restoreCues(std::vector<tape::Cue> next) noexcept {
    cueHistory.clear();
    cueCursor=0;
    cues=std::move(next);
}

bool Deck::travelCues(bool forward,uint64_t &version) noexcept {
    if (!canTravelCues(forward)) return false;
    auto &other=cueHistory[forward ? cueCursor++ : --cueCursor];
    cues.swap(other.items);
    std::swap(version,other.id);
    return true;
}

bool Deck::annotations(uint64_t &version) {
    bool changed = false;
    ui::SetNextItemWidth(std::min(ui::GetFontSize()*15,ui::GetContentRegionAvail().x));
    ui::InputTextWithHint("##cue",_("Marker name"),cueName,sizeof cueName);
    controls::beside(left<right ? _("Add region") : _("Add marker"));
    ui::BeginDisabled(!cueName[0] || cues.size() >= 4096);
    if (controls::action(left < right ? _("Add region") : _("Add marker"))) {
        auto next=cues;
        next.push_back({left < right ? left : head,left < right ? right : head,cueName});
        replaceCues(std::move(next),version);
        cueName[0] = 0;
        changed = true;
    }
    ui::EndDisabled();
    if (cues.empty()) return changed;
    if (ui::BeginTable("cues",3,ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
                       {0,ui::GetFrameHeightWithSpacing()*std::min<size_t>(4,cues.size())})) {
        ui::TableSetupColumn("##time",ImGuiTableColumnFlags_WidthFixed,ui::GetFontSize()*15);
        ui::TableSetupColumn("##name",ImGuiTableColumnFlags_WidthStretch);
        ui::TableSetupColumn("##actions",ImGuiTableColumnFlags_WidthFixed,ui::GetFontSize()*11);
        int remove = -1,rename = -1;
        ImGuiListClipper clip;
        clip.Begin((int)cues.size());
        while (clip.Step()) for (int i=clip.DisplayStart; i<clip.DisplayEnd; ++i) {
            auto &cue = cues[i];
            ui::PushID(i);
            ui::TableNextRow();
            ui::TableNextColumn();
            auto label = stamp(cue.first,signal.rate);
            if (cue.last > cue.first) label += " - "+stamp(cue.last,signal.rate);
            if (ui::Selectable(label.c_str())) {
                if (cue.last > cue.first) selectRange(cue.first,cue.last);
                else {
                    pause();
                    left = right = 0;
                    seek(cue.first);
                    auto half=(unsigned)signal.data.size()/zoom/2;
                    setView(head>half ? head-half : 0,zoom);
                }
            }
            ui::TableNextColumn();
            ui::TextUnformatted(cue.name.c_str());
            ui::TableNextColumn();
            ui::BeginDisabled(!cueName[0]);
            if (controls::action(_("Rename")) && cue.name!=cueName) rename=i;
            ui::EndDisabled();
            ui::SameLine();
            if (controls::action(_("Remove"))) remove = i;
            ui::PopID();
        }
        if (remove>=0 || rename>=0) {
            auto next=cues;
            if (remove>=0) next.erase(next.begin()+remove);
            else next[rename].name=cueName;
            replaceCues(std::move(next),version);
            if (rename>=0) cueName[0]=0;
            changed=true;
        }
        ui::EndTable();
    }
    return changed;
}

std::pair<unsigned,unsigned> Deck::interval(unsigned sample) const {
    const auto n=unsigned(signal.data.size());
    if (!n) return {0,0};
    sample=std::min(n-1,sample);
    unsigned first=0,last=n;
    auto edge=[&](unsigned pos) {
        if (pos<=sample) first=std::max(first,pos);
        else last=std::min(last,pos);
    };
    const auto &route=signal.route;
    auto next=std::upper_bound(route.begin(),route.end(),sample,
        [](unsigned at,const tape::Occurrence &step){ return at<step.begin; });
    if (next!=route.end()) edge(next->begin);
    if (next!=route.begin()) {
        --next;
        edge(next->begin);
        edge(next->end);
    }
    for (auto &cue:cues) {
        edge(cue.first);
        edge(cue.last);
    }
    return {first,last};
}

unsigned Deck::snapPosition(unsigned sample,unsigned radius,bool edges) const {
    const auto n=unsigned(signal.data.size());
    const unsigned at=std::min(n,sample);
    unsigned best=at,dist=UINT32_MAX;
    auto offer=[&](unsigned pos) {
        const unsigned delta=std::max(pos,at)-std::min(pos,at);
        if (pos<=n && delta<=radius && (delta<dist || (delta==dist && pos<best))) {
            best=pos;
            dist=delta;
        }
    };
    for (const auto &cue:cues) { offer(cue.first); offer(cue.last); }
    auto next=std::lower_bound(signal.route.begin(),signal.route.end(),at,
        [](const tape::Occurrence &o,unsigned pos) { return o.begin<pos; });
    if (next!=signal.route.end()) offer(next->begin);
    if (next!=signal.route.begin()) { --next; offer(next->begin); offer(next->end); }
    if (edges && dist==UINT32_MAX && n) {
        const unsigned reach=std::min(radius,128u);
        for (unsigned i=std::max(1u,at-std::min(at,reach));i<n && i<=at+reach;++i)
            if ((signal.data[i-1]<128)!=(signal.data[i]<128)) offer(i);
    }
    return best;
}

int Deck::draw(bool compact,TapeFormat format) {
    if (signal.data.empty()) return -1;
    const unsigned n = (unsigned)signal.data.size();
    const auto rate = signal.rate;
    ui::BeginDisabled(!views);
    if (controls::action(_("Back"))) back();
#ifdef TAPEMZ_UI_PROBE
    probeItem("viewBack");
#endif
    ui::EndDisabled();
    controls::beside(_("Fit"));
    if (controls::action(_("Fit"))) setView(0,1);
    ui::SameLine();
    if (ui_button_icon("##zoomOut",ICON_LC_ZOOM_OUT,UI_BUTTON_DEFAULT,ui_px(UI_CONTROL_H))) setView(start,zoom/2);
    ui::SameLine();
    if (ui_button_icon("##zoomIn",ICON_LC_ZOOM_IN,UI_BUTTON_DEFAULT,ui_px(UI_CONTROL_H))) setView(start,zoom*2);
#ifdef TAPEMZ_UI_PROBE
    probeItem("viewPlus");
#endif
    controls::beside(_("Zoom to selection"));
    ui::BeginDisabled(left >= right);
    if (controls::action(_("Zoom to selection"))) selectRange(left,right);
    ui::EndDisabled();
    controls::beside(_("Clear selection"));
    if (controls::action(_("Clear selection"))) { pause(); left = right = 0; }
    const unsigned span = std::max(1u,n/zoom);
    start = std::min(start, n-span);
    if (playing && (head < start || head >= start+span)) start = std::min(head, n-span);
    const bool zx=format==TAPE_TZX || format==TAPE_TAP;
    const char *names[]={_("Automatic"),"mm:ss.ms","s",_("Samples"),"µs","T (3.5 MHz)"};
    if (!zx && unit==Unit::Cycles) unit=Unit::Auto;
    ui::SetNextItemWidth(std::min(ui::GetContentRegionAvail().x,ui::GetFontSize()*10));
    if (ui_combo_begin("##units",names[int(unit)])) {
        for (int i=0;i<(zx ? 6 : 5);++i) {
            if (ui::Selectable(names[i],unit==Unit(i))) unit=Unit(i);
#ifdef TAPEMZ_UI_PROBE
            if (i==int(Unit::Micros)) probeItem("unitMicros");
#endif
        }
        ui_combo_end();
    }
#ifdef TAPEMZ_UI_PROBE
    probeItem("unitCombo");
#endif
    const auto widthEstimate=std::max(1.f,ui::GetContentRegionAvail().x);
    const auto mode=unit!=Unit::Auto ? unit : double(span)*6*ui::GetFontSize()*1000<rate*widthEstimate ? Unit::Samples : Unit::Time;
    std::string range=std::string(format==TAPE_WAV ? _("Source") : _("Rendered"))+"   "+
        axisValue(start,rate,mode)+" - "+axisValue(start+span,rate,mode)+"   "+std::to_string(rate)+" Hz";
    controls::beside(range.c_str());
    ui::TextWrapped("%s",range.c_str());
    const ImVec2 p = ui::GetCursorScreenPos();
    const int width = std::max(1,(int)ui::GetContentRegionAvail().x);
    const float h = std::max(7.f*ui::GetFontSize(),ui::GetContentRegionAvail().y-
                              (zoom > 1 ? 2 : 1)*ui::GetFrameHeightWithSpacing()-ui::GetTextLineHeightWithSpacing()-
                              ui::GetStyle().ItemSpacing.y);
    const auto x = [&](unsigned s) { return p.x+(float)(((double)s-start)*width/span); };
    ui::InvisibleButton("##wave", {(float)width,h});
#ifdef TAPEMZ_UI_PROBE
    probeItem("waveDrag");
#endif
    int selected = -1;
    auto *draw = ui::GetWindowDrawList();
    draw->PushClipRect(p, {p.x+width,p.y+h}, true);
    draw->AddRectFilled(p, {p.x+width,p.y+h}, TAPE_COL_GRAPH);
    const float u = ui::GetFontSize();
    const auto extent=ui::CalcTextSize(axisValue(start+span,rate,mode).c_str()).x+u;
    const double tickSpan = (double)span*std::max(6*u,extent)/width;
    const double quantum = mode==Unit::Time ? std::max(1.,rate/1000.) : 1.;
    uint64_t tick = 1;
    while (tick*10*quantum <= tickSpan) tick *= 10;
    if (tick*quantum < tickSpan) tick *= (2*tick*quantum >= tickSpan ? 2 : 5*tick*quantum >= tickSpan ? 5 : 10);
    const double step = tick*quantum;
    for (uint64_t i=(uint64_t)(start/step); i*step < start+span; ++i) {
        unsigned t = (unsigned)(i*step+.5);
        if (t < start) continue;
        float at = x(t);
        draw->AddLine({at,p.y+h-u},{at,p.y},TAPE_COL_GRID);
        auto label = axisValue(t,rate,mode);
        if (at+3+ui::CalcTextSize(label.c_str()).x < p.x+width)
            draw->AddText({at+3,p.y+h-u-1},TAPE_COL_AXIS_TEXT,label.c_str());
    }
    draw->AddLine({p.x,p.y+h*.5f},{p.x+width,p.y+h*.5f},TAPE_COL_AXIS);
    const auto first = std::lower_bound(signal.route.begin(), signal.route.end(), start,
        [](const tape::Occurrence &o, unsigned at) { return o.end < at; });
    float last = -10;
    for (auto it = first; signal.route.size() > 1 && it != signal.route.end() && it->begin < start+span; ++it) {
        float at = x(it->begin);
        if (at-last < 2 && (!it->stop || at == last)) continue;
        draw->AddLine({at,p.y},{at,p.y+h},it->stop ? TAPE_COL_STOP : TAPE_COL_ENTRY,2);
        if (it->stop || x(it->end)-at > 60) {
            auto label = it->stop ? _("Stop") : std::to_string(it->index);
            draw->AddText({at+4,p.y+2}, UI_COL_TEXT,label.c_str());
        }
        last = at;
    }
    if (left < right) draw->AddRectFilled({x(left),p.y},{x(right),p.y+h},TAPE_COL_RANGE);
    const auto y = [&](uint8_t v) { return p.y + h*.5f - (h-2*u)*((int)v-128)/268.f; };
    float prev = y(signal.data[start]);
    for (int col = 0; col < width; ++col) {
        unsigned a = start + (uint64_t)col*span/width;
        unsigned b = start + (uint64_t)(col+1)*span/width;
        auto [low,high] = tape::extrema(signal,a,std::max(a+1,b));
        float top = y(high), bottom = y(low);
        draw->AddLine({p.x+col,std::min(top,prev)}, {p.x+col,std::max(bottom,prev)+1}, TAPE_COL_WAVE);
        prev = y(signal.data[b > a ? b-1 : a]);
    }
    float lastLabel = p.x-1;
    for (auto &cue : cues) {
        if (cue.last < start || cue.first > start+span) continue;
        const auto color = TAPE_COL_CUE;
        float a = x(std::max(cue.first,start)), b = x(std::min(cue.last,start+span));
        if (cue.first >= start) draw->AddLine({a,p.y},{a,p.y+h},color);
        if (cue.first != cue.last) {
            draw->AddRectFilled({a,p.y},{b,p.y+h},TAPE_COL_CUE_RANGE);
            if (cue.last <= start+span) draw->AddLine({b,p.y},{b,p.y+h},color);
        }
        if (a > lastLabel) {
            draw->AddText({a+3,p.y+u},color,cue.name.c_str());
            lastLabel = a+6+ui::CalcTextSize(cue.name.c_str()).x;
        }
    }
    draw->AddLine({x(head),p.y},{x(head),p.y+h}, TAPE_COL_HEAD,2);
    const float tolerance=tapeui::px(6);
    const auto mouse=ui::GetIO().MousePos;
    const auto handle=[&](unsigned at) {
        if (left>=right || at<start || at>start+span) return false;
        const float ax=x(at);
        const bool near=ui::IsItemHovered() && std::abs(ax-mouse.x)<=tolerance;
        const auto color=near ? IM_COL32_WHITE : TAPE_COL_RANGE_EDGE;
        draw->AddLine({ax,p.y},{ax,p.y+h},color,tapeui::px(2));
        draw->AddRectFilled({ax-tolerance,p.y+h*.5f-u},{ax+tolerance,p.y+h*.5f+u},color,tapeui::px(3));
        return near;
    };
    const bool nearLeft=handle(left),nearRight=handle(right);
    if (nearLeft || nearRight) ui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    draw->PopClipRect();
    const double ratio = std::clamp((ui::GetIO().MousePos.x-p.x)/width,0.f,1.f);
    const unsigned raw=start+unsigned(ratio*span);
    unsigned cursor=raw;
    if (!ui::GetIO().KeyAlt && (ui::IsItemHovered() || ui::IsItemActive())) {
        const auto candidate=snapPosition(raw,unsigned(double(span)*tolerance/width),span<=uint64_t(width)*8);
        if (candidate>=start && candidate<=start+span) cursor=candidate;
    }
    if (ui::IsItemHovered()) {
        ui::SetTooltip("%s   %s / %u",axisValue(cursor,rate,mode).c_str(),names[int(mode)],cursor);
        float wheel = ui::GetIO().MouseWheel;
        if (wheel && ui::GetIO().KeyShift) {
            auto step = std::max(1u,span/8);
            setView(wheel > 0 ? (start < step ? 0 : start-step) : start+step,zoom);
        } else if (wheel && ui::GetIO().KeyCtrl) {
            const auto factor=wheel > 0 ? std::min(std::max(n/32,1u),zoom*2) : std::max(1u,zoom/2);
            const auto delta=unsigned(ratio*(n/factor));
            setView(cursor>delta ? cursor-delta : 0,factor);
        }
    }
    if (ui::IsItemClicked()) {
        pause();
        oldLeft=left;
        oldRight=right;
        oldHead=head;
        dragging=true;
        if (nearLeft || nearRight) {
            const bool moveLeft=!nearRight || (nearLeft && std::abs(x(left)-mouse.x)<=std::abs(x(right)-mouse.x));
            anchor=moveLeft ? right : left;
        } else {
            anchor=cursor;
            left=right=0;
            seek(cursor);
            selected=current();
            if (ui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                auto [firstSample,endSample]=interval(cursor);
                selectRange(firstSample,endSample);
                selected=current();
            }
        }
    }
    if (dragging && ui::IsKeyPressed(ImGuiKey_Escape,false)) {
        left=oldLeft;
        right=oldRight;
        seek(oldHead);
        selected=current();
        dragging=false;
    }
    if (!ui::IsItemActive()) dragging=false;
    if (dragging && ui::IsMouseDragging(0)) {
        left=std::min(cursor,anchor);
        right=std::max(cursor,anchor);
        seek(left);
        selected=current();
    }
    if (zoom > 1) {
        ui::SetNextItemWidth(-1);
        unsigned min = 0, max = n-span;
        ui::SliderScalar("##offset", ImGuiDataType_U32, &start, &min, &max, "%u", ImGuiSliderFlags_AlwaysClamp);
    }
    if (left < right) ui::TextWrapped(_("Selected: %s - %s (%u samples)"), stamp(left,rate).c_str(),
                                      stamp(right,rate).c_str(), right-left);
    else ui::TextWrapped("%s", _("Click to seek. Drag to select. Ctrl + wheel to zoom."));
    if (controls::action(_("Set in")) || (!ui::GetIO().WantTextInput && ui::Shortcut(ImGuiKey_I))) { pause(); left = head; if (right <= left) right = n; }
    controls::beside(_("Set out"));
    if (controls::action(_("Set out")) || (!ui::GetIO().WantTextInput && ui::Shortcut(ImGuiKey_O))) { pause(); right = head; if (left >= right) left = 0; }
    if (compact) {
        controls::beside(_("Repeat"),true);
        ui_checkbox(_("Repeat"), &repeat);
    }
    controls::beside(_("Exact range..."));
    if (controls::action(_("Exact range..."))) {
        std::snprintf(exactFirst,sizeof exactFirst,"%u",left<right ? left : std::min(head,n-1));
        std::snprintf(exactEnd,sizeof exactEnd,"%u",left<right ? right : n);
        ui::OpenPopup("exact");
    }
#ifdef TAPEMZ_UI_PROBE
    probeItem("exactRange");
#endif
    ui::SetNextWindowPos(ui::GetWindowViewport()->GetCenter(),ImGuiCond_Always,{.5f,.5f});
    ui::SetNextWindowSize({std::min(ui::GetWindowViewport()->Size.x*.9f,tapeui::px(410)),0});
    if (ui::BeginPopup("exact")) {
        {
        const controls::Form form("exact",{_("First sample"),_("End (exclusive)")});
        controls::row(_("First sample"));
        ui::InputText("##first",exactFirst,sizeof exactFirst,ImGuiInputTextFlags_CharsDecimal);
#ifdef TAPEMZ_UI_PROBE
        probeItem("exactFirst");
#endif
        controls::row(_("End (exclusive)"));
        ui::InputText("##end",exactEnd,sizeof exactEnd,ImGuiInputTextFlags_CharsDecimal);
#ifdef TAPEMZ_UI_PROBE
        probeItem("exactEnd");
#endif
        }
        ui::Text(_("Total samples: %u"),n);
        const auto read=[](const char *text,unsigned &value) {
            const auto end=text+std::strlen(text);
            const auto parsed=std::from_chars(text,end,value);
            return parsed.ec==std::errc{} && parsed.ptr==end;
        };
        unsigned a=0,b=0;
        const bool valid=read(exactFirst,a) && read(exactEnd,b) && a<b && b<=n;
        if (!valid) controls::problem(_("Invalid range."));
        else controls::secondary("%u - %u",a,b);
        ui::BeginDisabled(!valid);
        if (controls::action(_("Done"),UI_BUTTON_PRIMARY)) {
            selectRange(a,b);
            selected=current();
            ui::CloseCurrentPopup();
        }
#ifdef TAPEMZ_UI_PROBE
        probeItem("exactDone");
#endif
        ui::EndDisabled();
        controls::beside(_("Cancel"));
        if (controls::action(_("Cancel"))) ui::CloseCurrentPopup();
        ui::EndPopup();
    }
    const controls::Scope scope("output");
    ui::TextWrapped("%s",_("Playback output"));
    ui::SetNextItemWidth(std::min(ui::GetContentRegionAvail().x,ui_segmented_fit_width(targetNames().data(),2)));
    targetSwitch(false);
#ifdef TAPEMZ_UI_PROBE
    probeItem("panelListen",ui::GetItemRectSize().x/2);
#endif
    if (aim==Target::Send) {
        if (compact) sendingStatus(false);
        ui::TextUnformatted(_("Monitoring volume"));
        audio::monitorVolume(*session,std::min(ui::GetContentRegionAvail().x,tapeui::px(320)));
    } else if (compact) {
        ui::TextUnformatted(_("Monitor volume only"));
        volumeSlider();
    }
    return selected;
}

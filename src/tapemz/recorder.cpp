/**
 * @file recorder.cpp
 * @brief Proudový záznam PCM16 až do 2000 MiB se záhlavím aktualizovaným po sekundách.
 */
#include "controls.hpp"
#include "monitor_button.hpp"
#include "uikit/ui_widgets.h"
#include "worker.hpp"
#include "recorder.hpp"
#include "imgui.h"
#include <libintl.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <memory>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

/** @brief Vyhledá překlad jednou vyhodnoceného řetězce. */
#define _(s) gettext(s)
namespace ui = ImGui;
namespace {

/** @brief Celý soubor se vejde do kladného long pro fseek i na Windows.
 * Při 96 kHz ve stereu pojme více než 90 minut, editor jej otevírá po výřezech. */
constexpr unsigned maxBytes = 2000u*1024*1024;
static_assert(maxBytes<INT32_MAX);

/**
 * @brief Aktualizuje délky ve WAV a vrátí kurzor na konec záznamu.
 * @param file Vlastněný zapisovatelný soubor otevřený v binárním režimu.
 * @param rate Počet rámců za sekundu.
 * @param channels Jeden nebo dva kanály.
 * @param frames Počet kompletních zapsaných rámců do limitu rekordéru.
 * @return true po úspěšném zápisu, vyprázdnění bufferu a nastavení pozice.
 * @pre Soubor obsluhuje jen pracovní vlákno.
 */
bool checkpoint(FILE *file,unsigned rate,unsigned channels,unsigned frames) {
    uint8_t h[44]{'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,
                  (uint8_t)channels,0,0,0,0,0,0,0,0,0,(uint8_t)(2*channels),0,16,0,'d','a','t','a'};
    auto field = [&](unsigned index,unsigned value) {
        for (unsigned i=0; i<4; ++i) h[index+i] = (uint8_t)(value>>(8*i));
    };
    unsigned size = frames*channels*2;
    field(4,36+size);
    field(24,rate);
    field(28,rate*channels*2);
    field(40,size);
    return !std::fseek(file,0,SEEK_SET) && std::fwrite(h,1,sizeof h,file) == sizeof h &&
           !std::fflush(file) && !std::fseek(file,(long)(44+size),SEEK_SET);
}

/**
 * @brief Změří skutečný konec WAV po zápisu a odstraní případný zlomek rámce.
 * @param file Vypůjčený proud od vytvoření výhradně v rukou pracovního vlákna.
 * @param align Velikost rámce v bajtech, 2 nebo 4.
 * @param[out] count Po úspěchu počet úplných rámců v souboru, při chybě beze změny.
 * @return True po ověření velikosti. Při chybě měření nebo zkrácení vrátí false.
 * @pre Proud už prošel pokusem o fflush. Hlavička PCM16 zabírá 44 bajtů.
 * @post Pozice vyžaduje nové nastavení před zápisem. Cesta se znovu neotevírá.
 */
bool completeFrames(FILE *file,unsigned align,unsigned &count) {
    std::clearerr(file);
    if (std::fseek(file,0,SEEK_END)) return false;
    const auto end=std::ftell(file);
    if (end<44 || end>static_cast<long>(maxBytes)) return false;
    const unsigned tail=(static_cast<unsigned>(end)-44)%align;
    if (tail) {
#ifdef _WIN32
        if (_chsize_s(_fileno(file),end-tail)) return false;
#else
        if (ftruncate(fileno(file),end-tail)) return false;
#endif
    }
    count=(static_cast<unsigned>(end)-44)/align;
    return true;
}
} // namespace

unsigned Recorder::recover(const std::vector<uint8_t> &data,std::vector<uint8_t> *copy) {
    if (data.size() < 46 || data.size() > 128u*1024*1024 || std::memcmp(data.data(),"RIFF",4) ||
        std::memcmp(data.data()+8,"WAVEfmt ",8) || std::memcmp(data.data()+36,"data",4)) return 0;
    auto read = [&](unsigned pos) {
        return data[pos] | (data[pos+1]<<8) | (data[pos+2]<<16) | ((unsigned)data[pos+3]<<24);
    };
    unsigned channels = read(20)>>16;
    if (read(16) != 16 || (read(20)&65535) != 1 || channels < 1 || channels > 2 ||
        read(24) < 8000 || read(24) > 192000 || read(28) != 2*channels*read(24) ||
        read(32) != (16u<<16)+2*channels) return 0;
    // Úplný RIFF může za daty obsahovat seznam značek nebo jiná metadata.
    if (uint64_t(read(4))+8==data.size() && uint64_t(read(40))+44<data.size()) return 0;
    unsigned frames = ((unsigned)data.size()-44)/(2*channels);
    unsigned size = frames*channels*2;
    if (!frames || (read(4) == size+36 && read(40) == size && size+44 == data.size())) return 0;
    if (copy) {
        std::vector<uint8_t> result(data.begin(),data.begin()+44+size);
        for (unsigned i=0; i<4; ++i) {
            result[4+i] = (uint8_t)((size+36)>>(8*i));
            result[40+i] = (uint8_t)(size>>(8*i));
        }
        copy->swap(result);
    }
    return frames;
}

Recorder::~Recorder() {
    stop = true;
    if (job.valid()) job.wait();
    releaseLine();
}

void Recorder::releaseLine() {
    if (!session || session->owner()!=this) return;
    session->probe.close();
    session->monitor.stop();
    session->meter.reset();
    session->release(this);
}

void Recorder::closeDialog() {
    if (job.valid()) return;
    releaseLine();
    shown=watched=refused=false;
    notice.clear();
    error.clear();
}

void Recorder::startMonitor(bool recording) {
    const auto format=recording ? SDL_AudioSpec{SDL_AUDIO_S16,(int)channels,(int)rate} : audio::Probe::format();
    notice=session->monitor.start(audio::resolve(session->line.listen,false),audio::resolve(session->line.out,false).id,
                                  format,session->monitorGain);
    if (!notice.empty()) session->monitorWanted=false;
}

void Recorder::setMonitoring(bool wanted) {
    if (!session || (wanted && !session->mayMonitor(this))) return;
    notice.clear();
    // Bez vstupu by hrálo ticho, příposlech pak spustí až otevření sondy.
    if (session->setMonitoring(this,wanted) && (job.valid() || session->probe.active())) startMonitor(job.valid());
}

void Recorder::refresh() {
    inputs.assign(1,{SDL_AUDIO_DEVICE_DEFAULT_RECORDING,_("Default recording device"),0,1});
    watched=refused=false;
    error.clear();
    std::vector<audio::Device> found;
    if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) error=SDL_GetError();
    else found=audio::devices(true,&error);
    const auto chosen=audio::pick(found,source);
    device=chosen.state==audio::State::Unset ? SDL_AUDIO_DEVICE_DEFAULT_RECORDING : chosen.id;
    inputs.insert(inputs.end(),found.begin(),found.end());
}

void Recorder::watch() {
    if (!device) {
        releaseLine();
        watched=false;
        return;
    }
    if (!session->claim(this)) {
        watched=false;
        return;
    }
    if (refused) {
        refused=false;
        error.clear();
    }
    if (!watched || watchedDevice!=device || watchedInvert!=invert) {
        watched=true;
        watchedDevice=device;
        watchedInvert=invert;
        session->meter.reset();
        notice=session->probe.open(device,invert);
        if (notice.empty() && session->monitorWanted && !session->monitor.active()) startMonitor(false);
    }
    session->probe.poll(session->meter,&session->monitor);
    if (session->probe.lost()) {
        // Znovu ho otevře až volba uživatele nebo Refresh devices.
        session->probe.close();
        session->monitor.stop();
        session->meter.reset();
        refresh();
        watched=true;
        notice=_("Recording input disconnected.");
    }
}

void Recorder::handleEvent(const SDL_Event &event) {
    if (event.type!=SDL_EVENT_AUDIO_DEVICE_REMOVED || !event.adevice.recording || !job.valid()) return;
    const auto id=event.adevice.which;
    if (id && (id==logical.load() || (device!=SDL_AUDIO_DEVICE_DEFAULT_RECORDING && id==device)))
        disconnected=true;
}

void Recorder::begin(const std::string &filename) {
    if (job.valid()) return;
    path = filename;
    error.clear();
    frames = actualRate = actualChannels = 0;
    logical = 0;
    available = 0;
    stop = disconnected = false;
    refused = false;
    if (path.empty() || !channels || channels > 2 || rate < 8000 || rate > 192000) {
        error = _("Invalid output path or PCM format.");
        return;
    }
    if (!device) {
        error = _("Recording input is not available.");
        return;
    }
    if (session) {
        if (!session->claim(this)) {
            error = _("The line to the computer is already in use.");
            refused = true;
            return;
        }
        session->probe.close();
        watched = false;
        notice.clear();
        session->meter.reset();
        if (session->monitorWanted) startMonitor(true);
    }
    try {
        job = launchWorker(&Recorder::capture,this);
    } catch (const std::exception &e) {
        error = e.what();
        releaseLine();
    }
}

bool Recorder::poll() {
    if (!job.valid() || job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
    try {
        error = job.get();
    } catch (const std::exception &e) {
        error = e.what();
    }
    logical = 0;
    releaseLine();
    shown = watched = false;
    notice.clear();
    return true;
}

/**
 * @post Soubor se uzavře přes fclose také při předčasném ukončení záznamu.
 * @details Pouze v testovacím cíli může testPrefix simulovat již nahraný úsek
 * a testWrite omezit počet skutečně zapsaných bajtů.
 */
std::string Recorder::capture() {
    namespace fs = std::filesystem;
    auto target = fs::u8path(path);
    std::error_code ec;
    if (fs::exists(target,ec) || ec) return _("Choose a new file for the recording.");
    auto freeSpace = [&] {
        auto space = fs::space(target.has_parent_path() ? target.parent_path() : fs::path("."),ec);
        available = ec ? 0 : space.available;
    };
    freeSpace();
    SDL_AudioSpec desired{SDL_AUDIO_S16,(int)channels,(int)rate}, hardware{};
    audio::Stream input(audio::openInput(device,desired));
    if (!input) return SDL_GetError();
    logical = SDL_GetAudioStreamDevice(input.get());
    if (!SDL_GetAudioDeviceFormat(logical,&hardware,nullptr)) return SDL_GetError();
    actualRate = hardware.freq;
    actualChannels = hardware.channels;
#ifdef _WIN32
    FILE *f = _wfopen(target.c_str(),L"w+bx");
#else
    FILE *f = std::fopen(target.c_str(),"w+bx");
#endif
    if (!f) return _("Cannot create a new recording at this path.");
    std::unique_ptr<FILE,int (*)(FILE *)> file(f,std::fclose);
    if (!checkpoint(f,rate,channels,0)) return _("Cannot write the WAV header.");
    if (!SDL_ResumeAudioStreamDevice(input.get())) return SDL_GetError();
    int16_t buffer[16384];
    const unsigned align = channels*2;
    const unsigned capacity = (maxBytes-44)/align;
    unsigned done = 0, committed = 0;
    auto writeFrames=std::fwrite;
#ifdef TAPEMZ_RECORDER_TEST
    if (testWrite) writeFrames=testWrite;
    if (testPrefix) {
        done=testPrefix(f,capacity);
        if (done>=capacity || !checkpoint(f,rate,channels,done)) return _("Cannot write the WAV header.");
        committed=done;
    }
#endif
    bool draining = false;
    std::string problem;
    auto last = SDL_GetTicks();
    while (done < capacity) {
        if (disconnected) { problem = _("Recording input disconnected."); break; }
        if (stop && !draining) {
            draining = true;
            if (!SDL_PauseAudioStreamDevice(input.get()) || !SDL_FlushAudioStream(input.get())) {
                problem = SDL_GetError();
                break;
            }
        }
        int want = (int)std::min<unsigned>(sizeof buffer,(capacity-done)*align);
        int n = SDL_GetAudioStreamData(input.get(),buffer,want);
        if (n < 0) { problem = SDL_GetError(); break; }
        if (!n) {
            if (draining) break;
            if (SDL_GetTicks()-last > 3000) { problem = _("Recording input stopped supplying samples."); break; }
            SDL_Delay(8);
            continue;
        }
        last = SDL_GetTicks();
        if (n%align) { problem = _("Incomplete audio frame."); break; }
        auto count = (unsigned)n/align;
        const size_t samples = size_t(count)*channels;
        if (invert) audio::invert(buffer,samples);
        if (session) {
            session->meter.feed(buffer,count,channels);
            session->monitor.feed(buffer,n);
        }
        // WAV je vždy little-endian, měřidlo a příposlech berou pořadí bajtů počítače.
        for (size_t i=0; i<samples; ++i) buffer[i] = (int16_t)SDL_Swap16LE((uint16_t)buffer[i]);
        unsigned written = (unsigned)writeFrames(buffer,align,count,f);
        done += written;
        frames = done;
        if (written != count) { problem = _("Recording write failed. Check free disk space."); break; }
        if (done-committed >= rate) {
            if (!checkpoint(f,rate,channels,done)) { problem = _("Cannot update the recording on disk."); break; }
            committed = done;
            freeSpace();
        }
    }
    input.reset();
    const bool failed=std::fflush(f)!=0 || std::ferror(f);
    unsigned actual=done;
    bool ok=completeFrames(f,align,actual);
    if (ok) {
        if (failed || actual!=done) problem=_("Recording write failed. Check free disk space.");
        frames=done=actual;
        ok=checkpoint(f,rate,channels,done);
    }
    if (std::fclose(file.release()) || !ok) return _("Cannot finalize the WAV. Keep the file for recovery.");
    if (!problem.empty()) return problem;
    if (!done) return _("No samples were recorded.");
    return {};
}

void Recorder::levels(unsigned count) {
    const auto &meter=session->meter;
    for (unsigned i=0; i<count; ++i)
        controls::level(i ? _("Right") : count == 1 ? _("Mono") : _("Left"),meter.peak[i]/32768.f,meter.hold[i]/32768.f);
    controls::line();
    ui::Text(_("Samples at limits: %u"),meter.clipped.load());
}

void Recorder::lineOptions(bool recording) {
    ui::BeginDisabled(recording);
    controls::option(_("Invert polarity"),&invert);
    ui::EndDisabled();
    controls::hint(_("Applied to the saved WAV. Do not invert it again when decoding."));
    const bool input=recording || session->probe.active() || !session->mayMonitor(this);
    controls::line();
    const bool toggle=audio::monitorButton(*session,this,false,input ? nullptr : _("Recording input is not available."));
    ui::SameLine();
    audio::monitorVolume(*session,tapeui::px(160));
    controls::line();
    controls::secondary("%s",audio::monitorStatus(*session));
    controls::note(_("Monitoring is delayed and not exact."));
    if (toggle) setMonitoring(!session->monitorOn());
    if (!notice.empty()) controls::problem(notice.c_str());
}

bool Recorder::draw() {
    const controls::Scope scope("recorder");
    if (job.valid()) {
        ui::TextWrapped("%s",path.c_str());
        ui::Text(_("Device: %u Hz, %u channel(s)"),actualRate.load(),actualChannels.load());
        unsigned n = frames.load();
        ui::Text(_("PCM16: %u Hz, %u channel(s), %.2f s"),rate,channels,double(n)/rate);
        if (session) levels(channels);
        if (auto free = available.load()) ui::Text(_("Disk space available: %.1f MiB"),free/1048576.);
        ui::Text(_("Time to size limit: %.1f min"),((maxBytes-44)/(2*channels)-n)/(60.*rate));
        if (session) lineOptions(true);
        if (stop) ui::TextUnformatted(_("Finalizing recording..."));
        else if (controls::action(_("Stop and open WAV"))) stop = true;
        return false;
    }
    if (!shown) {
        shown = true;
        if (session) {
            // Bez linky zůstává poslední zdroj, volba z dob nastavené linky ale ne.
            if (session->line.in.set() || lineSource) source = session->line.in;
            lineSource = session->line.in.set();
            invert = session->line.inInvert;
            if (session->mayMonitor(this)) session->meter.reset();
        }
        refresh();
    }
    if (session) watch();
    const controls::Form form("form",{_("Source"),_("Sample rate")});
    std::string selected = source.set() ? audio::label(source) : inputs.front().name;
    if (!device) selected += std::string(" ")+_("(unavailable)");
    controls::row(_("Source"));
    if (ui_combo_begin("##input",selected.c_str())) {
        for (size_t i=0; i<inputs.size(); ++i) {
            ui::PushID((int)i);
            if (ui::Selectable(audio::label(inputs[i]).c_str(),device == inputs[i].id)) {
                device = inputs[i].id;
                source = i ? audio::endpoint(inputs[i]) : audio::Endpoint{};
                watched = refused = false;
                error.clear();
            }
            ui::PopID();
        }
        ui_combo_end();
    }
    controls::beside(_("Refresh devices"));
    if (controls::action(_("Refresh devices"))) {
        refresh();
        return false;
    }
    controls::row(_("Sample rate"));
    if (ui_combo_begin("##rate",std::to_string(rate).c_str())) {
        for (unsigned value : {22050u,32000u,44100u,48000u,96000u})
            if (ui::Selectable(std::to_string(value).c_str(),rate == value)) rate = value;
        ui_combo_end();
    }
    bool stereo = channels == 2;
    if (controls::option(_("Stereo"),&stereo)) channels = stereo ? 2 : 1;
    controls::line();
    ui::TextWrapped(_("PCM16, up to %.1f min per file (2000 MiB)"),(maxBytes-44)/(120.*channels*rate));
    const bool busy = session && session->owner() && session->owner()!=this;
    if (session) {
        if (busy) controls::problem(_("The line to the computer is already in use."));
        else if (session->probe.active()) levels(2);
        lineOptions(false);
    }
    controls::note(_("Recording starts after you choose a new WAV file. Recording stops at the size limit."));
    if (!error.empty()) controls::problem(error.c_str());
    controls::commands();
    ui::BeginDisabled(!device || busy);
    const bool record = controls::action(_("Choose file and record..."),UI_BUTTON_PRIMARY);
    ui::EndDisabled();
    return record;
}

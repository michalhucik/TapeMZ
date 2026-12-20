/**
 * @file recorder.cpp
 * @brief Proudový záznam PCM16 až do 2000 MiB se záhlavím aktualizovaným po sekundách.
 */
#include "controls.hpp"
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
    frames = clipped = peak[0] = peak[1] = actualRate = actualChannels = 0;
    logical = 0;
    available = 0;
    stop = disconnected = false;
    if (path.empty() || !channels || channels > 2 || rate < 8000 || rate > 192000) {
        error = _("Invalid output path or PCM format.");
        return;
    }
    try {
        job = launchWorker(&Recorder::capture,this);
    } catch (const std::exception &e) {
        error = e.what();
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
    SDL_AudioSpec desired{SDL_AUDIO_S16LE,(int)channels,(int)rate}, hardware{};
    std::unique_ptr<SDL_AudioStream,decltype(&SDL_DestroyAudioStream)> input(
        SDL_OpenAudioDeviceStream(device,&desired,nullptr,nullptr),SDL_DestroyAudioStream);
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
    uint8_t buffer[32768];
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
        unsigned written = (unsigned)writeFrames(buffer,align,count,f);
        done += written;
        frames = done;
        if (written != count) { problem = _("Recording write failed. Check free disk space."); break; }
        unsigned hi[2]{}, limits = 0;
        for (unsigned i=0; i<count*channels; ++i) {
            int v = (int16_t)(buffer[i*2]+256u*buffer[i*2+1]);
            auto &top = hi[i%channels];
            top = std::max(top,(unsigned)std::abs(v));
            if (v == 32767 || v == -32768) ++limits;
        }
        peak[0] = hi[0];
        peak[1] = hi[1];
        clipped += limits;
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

bool Recorder::draw() {
    if (job.valid()) {
        ui::TextWrapped("%s",path.c_str());
        ui::Text(_("Device: %u Hz, %u channel(s)"),actualRate.load(),actualChannels.load());
        unsigned n = frames.load();
        ui::Text(_("PCM16: %u Hz, %u channel(s), %.2f s"),rate,channels,double(n)/rate);
        for (unsigned i=0; i<channels; ++i)
            ui::ProgressBar(peak[i].load()/32768.f,{-1,0},i ? _("Right") : channels == 1 ? _("Mono") : _("Left"));
        ui::Text(_("Samples at limits: %u"),clipped.load());
        if (auto free = available.load()) ui::Text(_("Disk space available: %.1f MiB"),free/1048576.);
        ui::Text(_("Time to size limit: %.1f min"),((maxBytes-44)/(2*channels)-n)/(60.*rate));
        if (stop) ui::TextUnformatted(_("Finalizing recording..."));
        else if (controls::action(_("Stop and open WAV"))) stop = true;
        return false;
    }
    auto refresh = [&] {
        inputs.clear();
        inputs.push_back({SDL_AUDIO_DEVICE_DEFAULT_RECORDING,_("Default recording device")});
        if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) { error = SDL_GetError(); return; }
        int count = 0;
        auto list = SDL_GetAudioRecordingDevices(&count);
        if (!list) { error = SDL_GetError(); return; }
        for (int i=0; i<count; ++i)
            if (auto name = SDL_GetAudioDeviceName(list[i])) inputs.push_back({list[i],name});
        SDL_free(list);
        device = inputs.front().id;
    };
    if (inputs.empty()) refresh();
    const controls::Form form("recorder",{_("Source"),_("Sample rate")});
    const char *selected = inputs.front().name.c_str();
    for (auto &item : inputs) if (device == item.id) selected = item.name.c_str();
    controls::row(_("Source"));
    if (ui_combo_begin("##input",selected)) {
        for (auto &item : inputs) {
            ui::PushID(&item);
            if (ui::Selectable(item.name.c_str(),device == item.id)) device = item.id;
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
    controls::note(_("Recording starts after you choose a new WAV file. Monitoring is off. Recording stops at the size limit."));
    if (!error.empty()) controls::problem(error.c_str());
    controls::commands();
    return controls::action(_("Choose file and record..."),UI_BUTTON_PRIMARY);
}

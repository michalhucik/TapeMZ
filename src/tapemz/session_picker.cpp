/** @file session_picker.cpp
 * @brief Volba zdroje relace s kontrolou otisku mimo hlavní vlákno. */
#include "session_picker.hpp"
#include "question.hpp"
#include "worker.hpp"
#include "browser.hpp"
#include "libs/tape_ops/audio_source.hpp"
#include "libs/tape_ops/codec.hpp"
#include <imgui.h>
#include <libintl.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
/** @brief Přeloží text v aktivním katalogu, parametr se vyhodnotí jednou. */
#define _(s) gettext(s)
namespace ui=ImGui;

std::string sessionBytes(const std::string &path,tape::Bytes &data) {
    std::unique_ptr<SDL_IOStream,decltype(&SDL_CloseIO)> file(SDL_IOFromFile(path.c_str(),"rb"),SDL_CloseIO);
    if (!file) return SDL_GetError();
    const auto size=SDL_GetIOSize(file.get());
    if (size<=0 || size>2*1024*1024) return _("Invalid session size.");
    tape::Bytes next((size_t)size);
    if (SDL_ReadIO(file.get(),next.data(),next.size())!=next.size()) return _("Cannot read the session.");
    data.swap(next);
    return {};
}

SessionPicker::~SessionPicker() {
    source.cancel=true;
    progress.cancel=true;
    if (checking.valid()) checking.wait();
}

std::string SessionPicker::open(const std::string &name,uint64_t owner) {
    path=name;
    host=owner;
    tape::Bytes data;
    auto problem=sessionBytes(name,data);
    return problem.empty() ? tape::readSession(data,file) : problem;
}

std::string SessionPicker::verify() {
    const auto dot=source.path.find_last_of('.');
    const auto ext=dot==std::string::npos ? "" : source.path.c_str()+dot;
    if (source.index->format==TAPE_RAW && tape::audio_candidate(source.bytes,ext)) {
        auto audio=tape::convert(*source.index,source.bytes,{tape::Target::Import},progress);
        if (!audio.error.empty()) return audio.error;
        original.swap(source.bytes);
        source.bytes.swap(audio.data);
        source.index.reset(tape_document_open(source.bytes.data(),(uint32_t)source.bytes.size(),TAPE_RAW));
    }
    if (!source.index || source.index->format!=TAPE_WAV || !source.index->count ||
        source.index->entries[0].status!=TAPE_OK || !file.matches(*source.index,tape::fingerprint(source.bytes)))
        return _("This recording does not match the session. Choose another file.");
    return {};
}

/** @brief Převezme výběr jednoho souboru z prohlížeče na hlavním vlákně.
 * @param user Živý SessionPicker po celou dobu výběru.
 * @param paths Vypůjčené cesty UTF-8, prázdný seznam při zrušení a nullptr při chybě.
 * @param filter Nepoužitý index filtru.
 * @post Při volbě spustí přenos kopie cesty, při chybě připraví zprávu pro dialog. */
static void SDLCALL picked(void *user,const char *const *paths,int filter) {
    (void)filter;
    auto &picker=*static_cast<SessionPicker *>(user);
    if (!paths) picker.error=SDL_GetError();
    else if (*paths) {
        picker.error.clear();
        if (!picker.source.start(*paths)) picker.error=picker.source.error;
    }
}

bool SessionPicker::draw(SDL_Window *window,Preferences &prefs,bool cancel) {
    stopped|=cancel;
    if (stopped) { source.cancel=true; progress.cancel=true; }
    try {
        if (source.poll() && !stopped) {
            if (source.choose) error=_("Select the saved WAV excerpt used by this session.");
            else if (!source.success || !source.index) error=source.error;
            else checking=launchWorker([this]{ return verify(); });
        }
        if (checking.valid() && checking.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            error=checking.get();
            accepted=!stopped && error.empty();
            if (!accepted) {
                source.index.reset();
                tape::Bytes{}.swap(source.bytes);
                tape::Bytes{}.swap(original);
            }
        }
    } catch (const std::exception &e) { error=e.what(); }
    const auto title=_("Locate session recording");
    const bool running=source.busy() || checking.valid();
    bool done=(accepted || stopped) && !running && !browserActive();
    if (!ui::IsPopupOpen(title)) {
        if (done) return true;
        question::open(title);
    }
    auto size=ui::GetWindowViewport()->Size;
    question::place();
    ui::SetNextWindowSize({std::min(size.x*.94f,ui::GetFontSize()*38),std::min(size.y*.94f,ui::GetFontSize()*19)});
    if (ui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_NoResize)) {
        // Po úspěchu už nesmí vzniknout nový callback odkazující na končící dialog.
        if (done) {
            ui::CloseCurrentPopup();
            ui::EndPopup();
            return true;
        }
        const auto choose=_("Choose recording...");
        ui::BeginChild("##sessionInfo",{0,-question::footerHeight(choose)});
        if (!error.empty()) ui::TextWrapped("%s",error.c_str());
        else ui::TextWrapped("%s",running ? _("Checking the recording...") :
                             _("Choose the original audio. The session will open only if its checksum matches."));
        ui::TextWrapped("%s",path.c_str());
        if (!file.recording.empty()) ui::TextWrapped("%s  %s",_("Source file"),file.recording.c_str());
        ui::TextWrapped(_("%u Hz, %u channels, %u frames"),file.rate,file.channels,file.frames);
        ui::TextWrapped("SHA-256  %s",file.hash.c_str());
        ui::EndChild();
        const auto answer=question::footer(choose,!running && !stopped);
#ifdef TAPEMZ_UI_PROBE
        probeDialog("sessionAudio");
#endif
        if (answer==question::Footer::Accept) {
            const SDL_DialogFileFilter filter={_("Audio"),tape::codecs() ?
                "wav;flac;aiff;aif;aifc;au;ogg;oga;opus;mp3;rf64;w64;caf" : "wav"};
            auto folder=std::filesystem::u8path(Preferences::absolutePath(path)).parent_path().u8string();
            choosePath(PathMode::Read,picked,this,window,&filter,1,file.recording.c_str(),false,
                       file.recording.empty() ? nullptr : folder.c_str());
        }
        if (answer==question::Footer::Cancel && !browserActive()) stopped=true;
        drawBrowser(prefs,stopped);
        ui::EndPopup();
    }
    return done;
}

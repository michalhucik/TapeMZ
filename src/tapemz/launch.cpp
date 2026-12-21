/**
 * @file launch.cpp
 * @brief Zprávy mezi instancemi TapeMZ!, jejich postupné přebírání a cesta k programu.
 */
#include "launch.hpp"
#include "preferences.hpp"
#include "libs/tape_ops/session.hpp"
#include <SDL3/SDL_filesystem.h>
#include <filesystem>
#include <string_view>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

namespace {
/** @brief Verze zprávy. Samotná značka je žádost o prázdné okno. */
constexpr std::string_view magic="TMZ-OPEN-1";
/** @brief Počet požadavků včetně prázdných oken v jedné frontě. */
constexpr size_t limit=1024;

/** @brief Ověří text a absolutní tvar cesty bez přístupu k médiu.
 * @param path Vypůjčená cesta v UTF-8 bez koncového nulového bajtu.
 * @return True pro použitelný tvar. Chyba alokace nebo převodu se předá volajícímu.
 * @pre Platný řetězec, bez požadavků na vlákno. Stav souborů se nemění. */
bool usable(const std::string &path) {
    return tape::singleLine(path,32768) && std::filesystem::u8path(path).is_absolute();
}
}

std::string programPath() {
#ifdef __APPLE__
    // První volání jen zjistí potřebnou velikost včetně koncové nuly.
    uint32_t size=0;
    _NSGetExecutablePath(nullptr,&size);
    std::string path(size,'\0');
    if (!size || _NSGetExecutablePath(path.data(),&size)) return {};
    path.resize(path.find('\0'));
    return path;
#else
    const char *base=SDL_GetBasePath();
    if (!base) return {};
#ifdef _WIN32
    return std::string(base)+"tapemz.exe";
#else
    return std::string(base)+"tapemz";
#endif
#endif
}

bool LaunchInbox::receive(const void *data,size_t size,void *user) noexcept {
    auto &in=*static_cast<LaunchInbox *>(user);
    if (*in.exiting || !data || size<magic.size() || size>TAPEMZ_LAUNCH_MSG_MAX-in.bytes || in.pending>=limit)
        return false;
    try {
        std::string_view payload(static_cast<const char *>(data),size);
        if (payload.substr(0,magic.size())!=magic) return false;
        payload.remove_prefix(magic.size());
        std::vector<std::string> paths;
        if (payload.empty()) paths.emplace_back();
        while (!payload.empty()) {
            auto end=payload.find('\0');
            if (end==std::string_view::npos || end>32768 || in.pending+paths.size()>=limit) return false;
            paths.emplace_back(payload.substr(0,end));
            if (!usable(paths.back())) return false;
            payload.remove_prefix(end+1);
        }
        in.batches.push_back(std::move(paths));
        in.pending+=in.batches.back().size();
        in.bytes+=size;
        in.fresh=true;
        return true;
    } catch (...) {
        // Výjimka nesmí překročit rozhraní C ani proceduru okna.
        return false;
    }
}

bool LaunchInbox::forward(const std::string &profile,bool independent,int count,char **paths,const bool &stopping) {
    exiting=&stopping;
    if (profile.empty()) return false;
    try {
        const auto dir=std::filesystem::u8path(profile).parent_path().u8string();
        if (dir.empty()) return false;
        auto role=tapemz_instance_open(dir.c_str(),receive,this,&link);
        if (role!=TAPEMZ_INSTANCE_OTHER || independent || count<0 || size_t(count)>limit) return false;
        std::string message(magic);
        for (int i=0;i<count;++i) {
            auto path=Preferences::absolutePath(paths[i]);
            if (!usable(path) || path.size()+1>TAPEMZ_LAUNCH_MSG_MAX-message.size()) return false;
            message+=path;
            message+='\0';
        }
        if (tapemz_instance_send(dir.c_str(),message.data(),message.size(),TAPEMZ_INSTANCE_TIMEOUT_MS)) return true;
        // Původní příjemce mohl mezitím skončit. Stejnou zprávu po časovém limitu neopakujeme.
        tapemz_instance_open(dir.c_str(),receive,this,&link);
    } catch (...) {
        return false;
    }
    return false;
}

bool LaunchInbox::add(const char *path) noexcept {
    if (!path || pending>=limit) return false;
    try {
        std::vector<std::string> one{path};
        // Započítá se stejně jako zpráva s jednou cestou, take() tolik zase odečte.
        const size_t size=magic.size()+one.front().size()+1;
        if (size>TAPEMZ_LAUNCH_MSG_MAX-bytes || !usable(one.front())) return false;
        batches.push_back(std::move(one));
        ++pending;
        bytes+=size;
        fresh=true;
        return true;
    } catch (...) {
        return false;
    }
}

bool LaunchInbox::take(std::string &path) {
    if (!pending) return false;
    auto &batch=batches.front();
    path=std::move(batch[cursor++]);
    if (!path.empty()) bytes-=path.size()+1;
    --pending;
    if (cursor==batch.size()) {
        bytes-=magic.size();
        batches.pop_front();
        cursor=0;
    }
    return true;
}

/** @file save_target.cpp
 * @brief Pravidla pro cíl ukládání. */
#include "save_target.hpp"
#include "preferences.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <filesystem>
#include <vector>
namespace fs=std::filesystem;

namespace {
/** @brief Přípony téhož formátu. První je výchozí. */
const std::vector<std::vector<const char *>> groups={
    {".mzf",".m12",".mzt"},{".tmz"},{".tzx"},{".tap"},{".tmzsession"},{".zip"},
    {".wav"},{".flac"},{".aiff",".aif"},{".aifc"},{".au"},{".ogg",".oga"},{".opus"},{".mp3"},{".rf64"},{".w64"},{".caf"}};

/** @brief Vrátí příponu včetně tečky.
 * @param name Jméno nebo cesta v UTF-8.
 * @return Přípona, u jmen bez ní prázdný řetězec. */
std::string extension(const std::string &name) {
    const auto slash=name.find_last_of("/\\"),dot=name.rfind('.');
    if (dot==std::string::npos || (slash!=std::string::npos && dot<slash)) return {};
    return name.substr(dot);
}

/** @brief Najde skupinu přípony bez ohledu na velikost písmen.
 * @param ext Přípona včetně tečky.
 * @return Vypůjčená skupina, nebo NULL pro ostatní soubory. */
const std::vector<const char *> *groupOf(const std::string &ext) {
    for (const auto &group:groups)
        for (auto item:group) if (!SDL_strcasecmp(item,ext.c_str())) return &group;
    return nullptr;
}
}

namespace saving {
std::string suggestedName(const std::string &current,TapeFormat format,unsigned entries,bool copy) {
    const bool sharp=format!=TAPE_TMZ && format!=TAPE_TZX && format!=TAPE_TAP && format!=TAPE_WAV;
    std::string ext=format==TAPE_TMZ ? ".tmz" : format==TAPE_TZX ? ".tzx" : format==TAPE_TAP ? ".tap" :
                    format==TAPE_WAV ? ".wav" : entries==1 ? ".mzf" : ".mzt";
    const auto old=extension(current);
    const auto kind=groupOf(old);
    std::string stem=kind ? current.substr(0,current.size()-old.size()) : current;
    // Více programů s příponou .mzf by jiné programy četly jen do konce prvního.
    if (sharp && kind && kind==groupOf(ext) && (entries==1 || !SDL_strcasecmp(old.c_str(),".mzt"))) ext=old;
    if (stem.empty()) stem=format==TAPE_WAV ? "rendered" : sharp && entries==1 ? "program" : "tape";
    return stem+(copy ? "-copy" : "")+ext;
}

std::string wantedExtension(const std::string &suggested,const std::string &chosen) {
    const auto want=extension(suggested),got=extension(chosen);
    const auto kind=groupOf(want);
    if (kind==groupOf(got)) return {};
    if (!kind) return want;
    std::string list;
    for (auto item:*kind) list+=(list.empty() ? "" : ", ")+std::string(item);
    return list;
}

bool sameFile(const std::string &a,const std::string &b) {
    if (Preferences::samePath(a,b)) return true;
    try {
        const auto left=fs::u8path(a),right=fs::u8path(b);
        std::error_code ec;
        return left.is_absolute() && right.is_absolute() && fs::equivalent(left,right,ec) && !ec;
    } catch (const fs::filesystem_error &) { return false; }
}
}

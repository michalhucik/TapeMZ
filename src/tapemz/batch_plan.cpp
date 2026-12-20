/**
 * @file batch_plan.cpp
 * @brief Přenos nastavení dávky včetně parametrů detekce zvuku a stran jednotlivých vstupů bez zápisu výsledků.
 */
#include "batch.hpp"
#include "libs/tape_ops/session.hpp"
#include "export.hpp"
#include "libs/tape_ops/codec.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <libintl.h>

/** @brief Přeloží text zprávy, argument vyhodnocuje jednou. */
#define _(s) gettext(s)
namespace {
/** @brief Maximální délka souboru s cestami, volbami a otisky. */
constexpr size_t limit = 16u*1024*1024;

/**
 * @brief Ověří textové pole plánu před předáním GUI a souborovému systému.
 * @param s Vypůjčený text v UTF-8.
 * @return true pro neprázdný řetězec bez řídicích znaků do 32768 bajtů.
 */
bool field(const std::string &s) {
    return tape::singleLine(s,32768);
}
/**
 * @brief Zkontroluje meze posuvníků detekce včetně odmítnutí NaN a nekonečna.
 * @param o Vypůjčené volby dekodéru bez souběžných změn.
 * @return True při platném prahu a toleranci. Bez vedlejších účinků.
 */
bool validDetector(const tape::Options &o) {
    return o.threshold>=.01f && o.threshold<=.95f && o.tolerance>=.01f && o.tolerance<=.45f;
}
} // namespace

bool Batch::savePlan(const std::string &path,bool overwrite) {
    error.clear();
    try {
        if (!programs.empty() || paths.empty() || paths.size()>262144 || !field(folder) || !field(pattern))
            throw std::runtime_error(_("Choose files, a folder and a naming pattern first."));
        std::ostringstream s;
        s.imbue(std::locale::classic());
        const tape::Options defaults;
        const bool detector=options.schmitt || options.recoverHeader || options.recoverBody || options.recoverBsd ||
            options.exact || !options.dc || !options.highpass || !options.normalize ||
            options.threshold!=defaults.threshold || options.tolerance!=defaults.tolerance;
        if (!validDetector(options)) throw std::runtime_error(_("Invalid or unsupported batch plan."));
        const bool withSides=detector || SDL_strstr(pattern,"{side}") ||
            std::any_of(sides.begin(),sides.end(),[](char c){ return c!='-'; });
        if (sides.size()>paths.size()) throw std::runtime_error(_("Invalid or unsupported batch plan."));
        s << "TapeMZ-Batch " << (detector ? 5 : withSides ? 4 : 3) << '\n'  << format << ' ' << normalizeEnd << ' ' << resume << ' '
          << options.upgrade << ' ' << options.rate << ' ' << options.channel << ' '
          << options.keepUnknown << ' ' << options.bd << ' ' << options.loader << ' '
          << options.pause << ' ' << options.invert << ' ' << options.verifyAudio << '\n'
          << options.machine << ' ' << options.gap << ' ' << options.numerator << ' ' << options.denominator
          << ' ' << options.speed << ' ' << options.pulses[0] << ' ' << options.pulses[1]
          << ' ' << options.pulses[2] << ' ' << options.pulses[3] << '\n';
        if (detector) {
            s << options.dc << ' ' << options.highpass << ' ' << options.normalize << ' ' << options.schmitt
              << ' ' << std::setprecision(std::numeric_limits<float>::max_digits10) << options.threshold
              << ' ' << options.tolerance << ' ' << options.exact << ' ' << options.recoverHeader
              << ' ' << options.recoverBody << ' ' << options.recoverBsd << '\n';
        }
        s << std::quoted(options.profile) << '\n' << std::quoted(pattern) << '\n'
          << std::quoted(folder) << '\n' << paths.size() << '\n';
        for (size_t i=0;i<paths.size();++i) {
            const auto &file=paths[i];
            if (!field(file) || s.tellp()>(std::streamoff)limit)
                throw std::runtime_error(_("Invalid path or plan too large."));
            s << std::quoted(file);
            if (withSides) {
                const auto mark=side(i);
                if (mark!='-' && mark!='A' && mark!='B')
                    throw std::runtime_error(_("Invalid or unsupported batch plan."));
                s << ' ' << mark;
            }
            s << '\n';
        }
        unsigned choices=0;
        for (auto &route : routes) for (auto &entry : route.second.choices) {
            if (++choices>65536) throw std::runtime_error(_("Too many Select branches."));
            s << route.first << ' ' << entry.first << ' ' << entry.second << '\n';
        }
        s << "END\n";
        auto text=s.str();
        if (!s || text.size()>limit || !(overwrite ? overwrite_file(path,tape::Bytes(text.begin(),text.end())) :
                                                    save_new_file(path,tape::Bytes(text.begin(),text.end()))))
            throw std::runtime_error(_("Cannot save plan. Use a new name and check the size limit (16 MiB)."));
        return true;
    } catch (const std::exception &e) { error=e.what(); return false; }
}

bool Batch::loadPlan(const std::string &path) {
    try {
        error=_("Invalid or unsupported batch plan.");
        if (!programs.empty()) return false;
        std::ifstream in(std::filesystem::u8path(path),std::ios::binary|std::ios::ate);
        auto n=(std::streamoff)in.tellg();
        if (n<=0 || n>(std::streamoff)limit) return false;
        std::string text((size_t)n,0);
        in.seekg(0);
        if (!in.read(text.data(),n)) return false;
        std::istringstream s(text);
        s.imbue(std::locale::classic());
        std::string magic,mask,dir,hash;
        unsigned version=0,count=0;
        int kind=0;
        bool fix=false,skip=false;
        tape::Options o;
        if (!(s>>magic>>version>>kind>>fix>>skip>>o.upgrade>>o.rate>>o.channel>>o.keepUnknown
              >>o.bd>>o.loader>>o.pause>>o.invert) || (version>=2 && !(s>>o.verifyAudio))
            || (version>=3 && !(s>>o.machine>>o.gap>>o.numerator>>o.denominator>>o.speed
                 >>o.pulses[0]>>o.pulses[1]>>o.pulses[2]>>o.pulses[3]))
            || (version==5 && !(s>>o.dc>>o.highpass>>o.normalize>>o.schmitt>>o.threshold>>o.tolerance
                                  >>o.exact>>o.recoverHeader>>o.recoverBody>>o.recoverBsd))
            || !o.validTiming() || !validDetector(o)
            || !(s>>std::quoted(o.profile)>>std::quoted(mask)>>std::quoted(dir)>>count)
            || magic!="TapeMZ-Batch" || (version<1 || version>5) || kind<0 || kind>10 || !field(dir) ||
            !field(mask) || mask.size()>=sizeof pattern || !count || count>262144 ||
            o.channel>1 || o.bd>65535 || o.pause>65535 || (o.rate!=44100 && o.rate!=48000 && o.rate!=96000)) return false;
        if (kind>=8 && !tape::codecs()) { error=_("This plan requires audio codecs."); return false; }
        auto ids=tape::profiles();
        if (!o.profile.empty() && (o.profile=="TAPEMZ-V1-LEGACY" ||
            std::find(ids.begin(),ids.end(),o.profile)==ids.end())) return false;
        std::vector<std::string> files(count);
        std::vector<char> marks;
        for (auto &file : files) {
            if (!(s>>std::quoted(file)) || !field(file)) return false;
            if (version>=4) {
                std::string mark;
                if (!(s>>mark) || (mark!="-" && mark!="A" && mark!="B")) return false;
                marks.push_back(mark.front());
            }
        }
        std::map<std::string,Route> restored;
        unsigned choices=0;
        while (s>>hash && hash!="END") {
            unsigned i,j;
            if (++choices>65536 || hash.size()!=64 || hash.find_first_not_of("0123456789abcdef")!=std::string::npos ||
                !(s>>i>>j) || j>=255 || !restored[hash].choices.emplace(i,j).second) return false;
        }
        if (!s || hash!="END" || !(s>>std::ws).eof()) return false;
        options=std::move(o);
        paths.swap(files);
        sides.swap(marks);
        folder.swap(dir);
        routes.swap(restored);
        SDL_strlcpy(pattern,mask.c_str(),sizeof pattern);
        setFormat(kind);
        normalizeEnd=fix;
        resume=skip;
        accepted=false;
        error.clear();
        return true;
    } catch (const std::exception &e) { error=e.what(); return false; }
}

void Batch::setFormat(int kind) {
    using tape::Target;
    const Target targets[]={Target::Tmz,Target::Mzt,Target::UniCmt,Target::Tzx,Target::Tap,
        Target::Wav,Target::Mzt,Target::Decode,Target::Wav,Target::Wav,Target::Wav};
    format=kind;
    extract=kind==6;
    options.target=targets[kind];
    options.container=kind>=8 ? (tape::Container)(kind-7) : tape::Container::Wave;
}

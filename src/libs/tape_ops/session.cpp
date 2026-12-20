/**
 * @file session.cpp
 * @brief Čtení a zápis relací bez přístupu k cestám uvedeným ve vstupu.
 */
#include "session.hpp"
#include <algorithm>
#include <iomanip>
#include <cmath>
#include <sstream>
#include <libintl.h>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#else
#include <openssl/evp.h>
#endif

/** @brief Přeloží text zprávy. Argument se vyhodnotí jednou. */
#define _(s) gettext(s)
namespace tape {
std::string fingerprint(const Bytes &data) {
    return data.size()>128u*1024*1024 ? std::string{} : outputFingerprint(data);
}

std::string outputFingerprint(const Bytes &data) {
    if (data.empty() || data.size()>UINT32_MAX) return {};
    unsigned char hash[32];
#ifdef _WIN32
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0) < 0) return {};
    BCRYPT_HASH_HANDLE handle = nullptr;
    bool ok = BCryptCreateHash(alg,&handle,nullptr,0,nullptr,0,0) >= 0;
    if (ok) {
        ok = BCryptHashData(handle,const_cast<unsigned char *>(data.data()),(ULONG)data.size(),0) >= 0 &&
             BCryptFinishHash(handle,hash,sizeof hash,0) >= 0;
        BCryptDestroyHash(handle);
    }
    BCryptCloseAlgorithmProvider(alg,0);
    if (!ok) return {};
#else
    if (!EVP_Digest(data.data(),data.size(),hash,nullptr,EVP_sha256(),nullptr)) return {};
#endif
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s << std::hex << std::setfill('0');
    for (auto v : hash) s << std::setw(2) << (unsigned)v;
    return s.str();
}

bool singleLine(const std::string &name,size_t maxBytes) {
    if (name.empty() || name.size() > maxBytes) return false;
    size_t i = 0;
    while (i < name.size()) {
        auto c = (unsigned char)name[i++];
        if (c < 32 || c == 127) return false;
        if (c < 128) continue;
        if (c < 0xc2 || c > 0xf4) return false;
        unsigned n = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        if (i+n > name.size()) return false;
        auto next = (unsigned char)name[i];
        if ((c == 0xe0 && next < 0xa0) || (c == 0xed && next >= 0xa0) ||
            (c == 0xf0 && next < 0x90) || (c == 0xf4 && next > 0x8f)) return false;
        while (n--) if (((unsigned char)name[i++] & 0xc0) != 0x80) return false;
    }
    return true;
}

namespace {
/**
 * @brief Ověří všechny hodnoty před předáním hlavnímu vláknu.
 * @param d Vypůjčený popis zvuku.
 * @param s Hodnoty z formuláře nebo manifestu.
 * @return true pro podporované rozsahy, bez vedlejších účinků.
 */
bool valid(const TapeDocument &d,const Session &s) {
    auto allowed=[&](const Options &o) {
        return o.channel<d.channels && o.threshold>=.01f && o.threshold<=.95f &&
               o.tolerance>=.01f && o.tolerance<=.45f;
    };
    if (d.format != TAPE_WAV || !d.frames || !d.rate || !allowed(s.recipe) || s.passes.size()>4096 ||
        s.head > d.frames || s.left > s.right || s.right > d.frames || s.cues.size() > 4096) return false;
    for (const auto &step:s.passes) {
        if (!allowed(step) || step.target!=Target::Decode || step.from>=step.to || step.to>d.frames ||
            step.from<s.passes.front().from || step.to>s.passes.front().to) return false;
    }
    for (auto &c : s.cues) {
        if (c.first > c.last || c.last > d.frames || !singleLine(c.name)) return false;
    }
    return true;
}
} // namespace

bool recordingName(const std::string &name) {
    if (!singleLine(name) || name.find_first_of("/\\:*?\"<>|")!=std::string::npos ||
        name.back()=='.' || name.back()==' ' || name.front()==' ') return false;
    auto dot=name.find('.');
    if (dot==std::string::npos || !dot) return false;
    auto stem=name.substr(0,dot);
    while (!stem.empty() && stem.back()==' ') stem.pop_back();
    for (char &c:stem) if (c>='a' && c<='z') c=char(c-'a'+'A');
    for (auto device:{"CON","NUL","PRN","AUX","CONIN$","CONOUT$","CLOCK$"})
        if (stem==device) return false;
    if (stem.compare(0,3,"COM")==0 || stem.compare(0,3,"LPT")==0) {
        const auto suffix=stem.substr(3);
        if ((suffix.size()==1 && suffix[0]>='0' && suffix[0]<='9') ||
            suffix=="¹" || suffix=="²" || suffix=="³") return false;
    }
    return true;
}

Bytes manifest(const TapeDocument &doc,const Bytes &wav,const Session &state,const std::string &recording) {
    if (!valid(doc,state) || (!recording.empty() && !recordingName(recording))) return {};
    auto hash = fingerprint(wav);
    if (hash.empty()) return {};
    std::ostringstream s;
    s.imbue(std::locale::classic());
    auto writeOptions=[&](const Options &o) {
        s << o.channel << ' ' << o.invert << ' ' << o.dc << ' ' << o.highpass << ' ' << o.normalize
          << ' ' << o.schmitt << ' ' << std::setprecision(9) << o.threshold << ' ' << o.tolerance
          << ' ' << o.exact << ' ' << o.keepUnknown << ' ' << o.recoverHeader
          << ' ' << o.recoverBody << ' ' << o.recoverBsd << '\n';
    };
    s << "TapeMZ-Session " << (!recording.empty() ? 3 : state.passes.empty() ? 1 : 2) << '\n' << hash << '\n'
      << doc.rate << ' ' << doc.frames << ' ' << doc.channels << '\n'
      << state.head << ' ' << state.left << ' ' << state.right << '\n';
    writeOptions(state.recipe);
    s << state.cues.size() << '\n';
    for (auto &c : state.cues) s << c.first << ' ' << c.last << '\t' << c.name << '\n';
    if (!state.passes.empty() || !recording.empty()) {
        s << state.passes.size() << '\n';
        for (const auto &step:state.passes) {
            s << step.from << ' ' << step.to << ' ';
            writeOptions(step);
        }
    }
    if (!recording.empty()) s << "audio\t" << recording << '\n';
    if (!s) return {};
    auto text = s.str();
    if (text.size()>2u*1024*1024) return {};
    return {text.begin(),text.end()};
}

std::string restore(const TapeDocument &doc,const Bytes &wav,const Bytes &data,Session &state) {
    SessionFile file;
    if (auto error=readSession(data,file); !error.empty()) return error;
    if (!file.matches(doc,fingerprint(wav)))
        return _("This session belongs to a different recording. Open the matching source first.");
    state=std::move(file.state);
    return {};
}

bool SessionFile::matches(const TapeDocument &doc,const std::string &digest) const {
    return doc.format==TAPE_WAV && hash.size()==64 && hash==digest &&
           doc.rate==rate && doc.frames==frames && doc.channels==channels;
}

std::string readSession(const Bytes &data,SessionFile &file) {
    auto invalid = _("Invalid or unsupported TapeMZ! session.");
    if (data.size() > 2u*1024*1024) return invalid;
    std::istringstream s(std::string(data.begin(),data.end()));
    s.imbue(std::locale::classic());
    std::string magic,hash;
    unsigned version,rate,frames,channels,count;
    if (!(s >> magic >> version >> hash >> rate >> frames >> channels) ||
        magic != "TapeMZ-Session" || (version<1 || version>3) || hash.size() != 64) return invalid;
    if (!rate || !frames || !channels || channels>UINT16_MAX ||
        hash.find_first_not_of("0123456789abcdef")!=std::string::npos) return invalid;
    TapeDocument doc{};
    doc.format=TAPE_WAV;
    doc.rate=rate;
    doc.frames=frames;
    doc.channels=uint16_t(channels);
    Session next;
    auto readOptions=[&](Options &o) {
        return bool(s >> o.channel >> o.invert >> o.dc >> o.highpass >> o.normalize >> o.schmitt
                      >> o.threshold >> o.tolerance >> o.exact >> o.keepUnknown >> o.recoverHeader
                      >> o.recoverBody >> o.recoverBsd);
    };
    if (!(s >> next.head >> next.left >> next.right) || !readOptions(next.recipe) ||
        !(s >> count) || count > 4096) return invalid;
    next.cues.resize(count);
    for (auto &c : next.cues) {
        if (!(s >> c.first >> c.last) || s.get() != '\t' || !std::getline(s,c.name)) return invalid;
        if (!c.name.empty() && c.name.back() == '\r') c.name.pop_back();
    }
    if (version>=2) {
        if (!(s>>count) || (!count && version==2) || count>4096) return invalid;
        next.passes.resize(count);
        for (auto &step:next.passes) {
            step.target=Target::Decode;
            if (!(s>>step.from>>step.to) || !readOptions(step)) return invalid;
        }
    }
    std::string recording;
    if (version==3) {
        std::string label;
        if (!(s>>label) || label!="audio" || s.get()!='\t' || !std::getline(s,recording)) return invalid;
        if (!recording.empty() && recording.back()=='\r') recording.pop_back();
        if (!recordingName(recording)) return invalid;
    }
    s >> std::ws;
    if (!s.eof() || !valid(doc,next)) return invalid;
    file={std::move(hash),rate,frames,channels,std::move(recording),std::move(next)};
    return {};
}

Bytes cueLabels(const std::vector<Cue> &cues,unsigned rate) {
    if (!rate) return {};
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s << std::fixed << std::setprecision(9);
    for (auto &c : cues) s << double(c.first)/rate << '\t' << double(c.last)/rate << '\t' << c.name << '\n';
    auto text = s.str();
    return {text.begin(),text.end()};
}

std::string importLabels(const Bytes &data,const TapeDocument &doc,std::vector<Cue> &cues) {
    if (doc.format != TAPE_WAV || !doc.rate || data.empty() || data.size() > 2u*1024*1024)
        return _("Expected a label file up to 2 MiB and a valid recording.");
    auto next = cues;
    std::istringstream input(std::string(data.begin(),data.end()));
    std::string line;
    unsigned number = 0;
    while (std::getline(input,line)) {
        ++number;
        if (number == 1 && line.compare(0,3,"\xef\xbb\xbf") == 0) line.erase(0,3);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        std::istringstream row(line);
        row.imbue(std::locale::classic());
        double a,b;
        Cue cue;
        if (!(row >> a) || row.get() != '\t' || !(row >> b) || row.get() != '\t' ||
            !std::getline(row,cue.name) || !singleLine(cue.name) || next.size() >= 4096 ||
            !(a >= 0 && b >= a && b*doc.rate < doc.frames+.5))
            return std::string(_("Invalid label or recording range at line"))+" "+std::to_string(number);
        cue.first = (unsigned)std::round(a*doc.rate);
        cue.last = (unsigned)std::round(b*doc.rate);
        next.push_back(std::move(cue));
    }
    if (next.size() == cues.size()) return _("No labels found.");
    cues.swap(next);
    return {};
}
} // namespace tape

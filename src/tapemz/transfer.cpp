/**
 * @file transfer.cpp
 * @brief Čtení po částech, přerušitelné indexování a ověřený zápis snímku.
 */
#include "worker.hpp"
#include "transfer.hpp"
#include "libs/tape_ops/session.hpp"
#include <SDL3/SDL.h>
#include <libintl.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include "libs/tmz/tmz_tlv.h"
#include <stdexcept>

/** @brief Přeloží text přenosu, argument vyhodnocuje jednou. */
#define _(s) gettext(s)

unsigned WaveRange::capacity() const {
    return width ? std::min(64000000u,(128u*1024*1024-64)/width) : 0;
}

namespace {
/**
 * @brief Zkontroluje rozložení velkého WAV bez načtení datového chunku.
 * @param in Vypůjčený proud od začátku souboru. Pozici po návratu neurčuje.
 * @param size Velikost souboru v bajtech.
 * @param cancel Požadavek na ukončení mezi chunky.
 * @return Parametry pro převzetí jednotlivých rámců včetně výchozího úseku.
 * @details Za jednoduchým PCM16 se shodnými délkami RIFF a dat rozpozná také
 * úplné rámce až do fyzického konce. Zahrnou se jen po samostatném potvrzení.
 * @throws std::runtime_error Neplatná struktura, nepodporované kódování nebo chyba čtení.
 */
WaveRange inspectWave(SDL_IOStream *in,uint64_t size,const std::atomic<bool> &cancel) {
    WaveRange w;
    uint8_t h[16]{};
    if (SDL_ReadIO(in,h,12)!=12 || std::memcmp(h,"RIFF",4) || std::memcmp(h+8,"WAVE",4))
        throw std::runtime_error(_("Above 128 MiB, open a RIFF WAV recording with PCM or float samples."));
    w.size=size;
    const uint64_t end=8ull+tmz_rd32(h+4);
    if (end>size || end<12) throw std::runtime_error(_("Invalid RIFF length."));
    unsigned bytes=0;
    for (uint64_t at=12;at<end;) {
        if (cancel) return {};
        if (end-at<8 || SDL_SeekIO(in,(Sint64)at,SDL_IO_SEEK_SET)<0 || SDL_ReadIO(in,h,8)!=8)
            throw std::runtime_error(_("Invalid WAV chunk header."));
        unsigned n=tmz_rd32(h+4);
        at+=8;
        if (n>end-at) throw std::runtime_error(_("Truncated WAV chunk."));
        if (!std::memcmp(h,"fmt ",4)) {
            if (w.encoding || n<16 || SDL_ReadIO(in,h,16)!=16)
                throw std::runtime_error(_("Invalid WAV format chunk."));
            w.encoding=tmz_rd16(h);
            w.channels=tmz_rd16(h+2);
            w.rate=tmz_rd32(h+4);
            w.width=tmz_rd16(h+12);
            w.bits=tmz_rd16(h+14);
            bool pcm=w.encoding==1 && (w.bits==8 || w.bits==16 || w.bits==24 || w.bits==32);
            bool real=w.encoding==3 && (w.bits==32 || w.bits==64);
            if ((!pcm && !real) || !w.rate || w.rate>768000 || w.channels<1 || w.channels>2 ||
                w.width!=w.channels*w.bits/8 || tmz_rd32(h+8)!=w.width*w.rate)
                throw std::runtime_error(_("Expected mono or stereo WAV with PCM or IEEE float samples."));
        } else if (!std::memcmp(h,"data",4)) {
            if (w.offset) throw std::runtime_error(_("Multiple WAV data chunks are not supported."));
            w.offset=at;
            bytes=n;
        }
        at+=uint64_t(n)+(n&1);
    }
    if (!w.width || !bytes || bytes%w.width) throw std::runtime_error(_("Incomplete WAV frames."));
    w.frames=bytes/w.width;
    if (w.offset==44 && w.encoding==1 && w.bits==16 && w.rate>=8000 && w.rate<=192000 &&
        w.offset+bytes==end && size<=2000ull*1024*1024 && size-end>=w.width) {
        w.declared=w.frames;
        w.physical=unsigned((size-w.offset)/w.width);
    }
    w.last=std::min({w.frames,w.capacity(),w.rate*60u});
    return w;
}

/**
 * @brief Založí samostatný RIFF pro vybrané rámce včetně fact u floatu.
 * @param w Ověřený neprázdný interval v mezích kapacity.
 * @return Vlastní hlavička bez vzorků, délky již zahrnují koncové zarovnání.
 * @throws std::bad_alloc Nedostatek paměti. Vstup nemění.
 */
tape::Bytes waveHeader(const WaveRange &w) {
    tape::Bytes h{'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0};
    h.resize(36);
    tmz_wr16(h.data()+20,(uint16_t)w.encoding);
    tmz_wr16(h.data()+22,(uint16_t)w.channels);
    tmz_wr32(h.data()+24,w.rate);
    tmz_wr32(h.data()+28,w.rate*w.width);
    tmz_wr16(h.data()+32,(uint16_t)w.width);
    tmz_wr16(h.data()+34,(uint16_t)w.bits);
    if (w.encoding==3) {
        h.insert(h.end(),{'f','a','c','t',4,0,0,0,0,0,0,0});
        tmz_wr32(h.data()+44,w.last-w.first);
    }
    h.insert(h.end(),{'d','a','t','a',0,0,0,0});
    unsigned data=(w.last-w.first)*w.width;
    tmz_wr32(h.data()+h.size()-4,data);
    tmz_wr32(h.data()+4,(unsigned)h.size()-8+data+(data&1));
    return h;
}
} // namespace

Transfer::~Transfer() {
    cancel=true;
    if (busy()) job.wait();
}

void WaveOverview::Span::include(Span other) {
    low=std::min(low,other.low);
    high=std::max(high,other.high);
}

WaveOverview::Node WaveOverview::bounds(unsigned first,unsigned last) const {
    Node result{};
    const size_t count=tree.size()/2;
    if (first>=last || first/stride>=count) return result;
    size_t a=count+first/stride,b=count+std::min(count,size_t((last-1)/stride)+1);
    auto add=[&](size_t i) {
        for (unsigned c=0;c<2;++c) result[c].include(tree[i][c]);
    };
    while (a<b) {
        if (a&1) add(a++);
        if (b&1) add(--b);
        a/=2;
        b/=2;
    }
    return result;
}

namespace {
/** @brief Dekóduje jeden vzorek little endian přímo do normalizovaného rozsahu přehledu.
 * @tparam Bits Kladná šířka PCM nebo záporná šířka IEEE float v bitech.
 * @param p Vypůjčený ukazatel na úplný vzorek.
 * @return Amplituda od -1 do 1, nula pro nečíselné a nekonečné hodnoty. */
template<int Bits> float amplitude(const uint8_t *p) {
    if constexpr (Bits==8) return (int(*p)-128)/128.f;
    else if constexpr (Bits==16) return (int(tmz_rd16(p)^0x8000)-32768)/32768.f;
    else if constexpr (Bits==24) return (int(tmz_rd16(p))+(int(p[2]^128)-128)*65536)/8388608.f;
    else if constexpr (Bits==32) return float(int64_t(tmz_rd32(p)^0x80000000u)-2147483648ll)/2147483648.f;
    else {
        using Real=std::conditional_t<Bits==-32,float,double>;
        using Word=std::conditional_t<Bits==-32,uint32_t,uint64_t>;
        Word word=tmz_rd32(p);
        if constexpr (Bits==-64) word|=uint64_t(tmz_rd32(p+4))<<32;
        Real value;
        std::memcpy(&value,&word,sizeof(value));
        return std::isfinite(value) ? float(std::clamp(value,Real(-1),Real(1))) : 0.f;
    }
}

/** @brief Načte celý datový chunk postupně do omezeného stromu extrémů.
 * @tparam Bits Kód vzorku podle amplitude().
 * @param in Vypůjčený proud na začátku dat, posunuje se čtením.
 * @param t Přenos vlastněný tímto vláknem s ověřeným popisem WAV.
 * @post Zveřejní celý strom až po dokončení. Při zrušení jej zahodí.
 * @throws std::runtime_error Neúplná data. Při nedostatku paměti vyhodí std::bad_alloc. */
template<int Bits> void scanOverview(SDL_IOStream *in,Transfer &t) {
    const auto &w=t.range;
    WaveOverview result;
    result.end=w.frames;
    while ((w.frames-1)/result.stride>=262144) result.stride*=2;
    const unsigned leaves=1+(w.frames-1)/result.stride;
    result.tree.resize(2*leaves);
    t.total=size_t(w.frames)*w.width;
    tape::Bytes buffer(262144);
    unsigned frame=0;
    while (frame<w.frames) {
        if (t.cancel) return;
        const unsigned n=std::min(w.frames-frame,unsigned(buffer.size()/w.width));
        if (SDL_ReadIO(in,buffer.data(),n*w.width)!=n*w.width)
            throw std::runtime_error(_("Could not read the entire file."));
        for (unsigned i=0;i<n;) {
            const unsigned pos=frame+i;
            auto &node=result.tree[leaves+pos/result.stride];
            const unsigned length=std::min(n-i,result.stride-pos%result.stride);
            for (unsigned c=0;c<w.channels;++c) {
                auto p=buffer.data()+i*w.width+c*(w.bits/8);
                auto span=node[c];
                for (unsigned j=0;j<length;++j) {
                    const float value=amplitude<Bits>(p+j*w.width);
                    span.include({value,value});
                }
                node[c]=span;
            }
            i+=length;
        }
        frame+=n;
        t.done=size_t(frame)*w.width;
    }
    for (unsigned i=leaves-1;i>0;--i) {
        if (!(i%4096) && t.cancel) return;
        result.tree[i]=result.tree[2*i];
        for (unsigned c=0;c<w.channels;++c) result.tree[i][c].include(result.tree[2*i+1][c]);
    }
    t.overview=std::move(result);
}
} // namespace

void Transfer::read(bool preview) {
    std::unique_ptr<SDL_IOStream,decltype(&SDL_CloseIO)> in(SDL_IOFromFile(path.c_str(),"rb"),SDL_CloseIO);
    if (!in) throw std::runtime_error(SDL_GetError());
    auto size=SDL_GetIOSize(in.get());
    if (size<=0) throw std::runtime_error(_("Expected a non-empty file."));
    const auto original=size;
    if (size>128*1024*1024 || range.frames) {
        auto w=inspectWave(in.get(),size,cancel);
        if (cancel) return;
        SDL_PathInfo info{};
        if (!SDL_GetPathInfo(path.c_str(),&info)) throw std::runtime_error(SDL_GetError());
        w.modified=info.modify_time;
        if (!range.frames) {
            range=w;
            choose=true;
            return;
        }
        if (w.physical && range.frames==w.physical) w.frames=w.physical;
        if (w.size!=range.size || w.modified!=range.modified || w.frames!=range.frames ||
            w.declared!=range.declared || w.physical!=range.physical ||
            w.offset!=range.offset || w.encoding!=range.encoding || w.rate!=range.rate ||
            w.channels!=range.channels || w.bits!=range.bits || w.width!=range.width)
            throw std::runtime_error(_("Recording changed. Reopen it before choosing the range."));
        if (preview) {
            if (SDL_SeekIO(in.get(),(Sint64)w.offset,SDL_IO_SEEK_SET)<0)
                throw std::runtime_error(SDL_GetError());
            switch (w.encoding==3 ? -int(w.bits) : int(w.bits)) {
                case 8: scanOverview<8>(in.get(),*this); break;
                case 16: scanOverview<16>(in.get(),*this); break;
                case 24: scanOverview<24>(in.get(),*this); break;
                case 32: scanOverview<32>(in.get(),*this); break;
                case -32: scanOverview<-32>(in.get(),*this); break;
                case -64: scanOverview<-64>(in.get(),*this); break;
            }
            if (cancel) return;
            if (!SDL_GetPathInfo(path.c_str(),&info) || info.modify_time!=range.modified || info.size!=range.size)
                throw std::runtime_error(_("Recording changed while reading."));
            choose=true;
            return;
        }
        if (range.first>=range.last || range.last>w.frames || range.last-range.first>w.capacity())
            throw std::runtime_error(_("Invalid or oversized recording range."));
        bytes=waveHeader(range);
        size=(Sint64)bytes.size()+(range.last-range.first)*w.width;
        if (SDL_SeekIO(in.get(),(Sint64)w.offset+(Sint64)range.first*w.width,SDL_IO_SEEK_SET)<0)
            throw std::runtime_error(SDL_GetError());
    }
    total=2*(size_t)size;
    bytes.reserve((size_t)size);
    while (bytes.size()<(size_t)size) {
        if (cancel) return;
        auto at=bytes.size();
        auto n=std::min<size_t>(262144,(size_t)size-at);
        bytes.resize(at+n);
        if (SDL_ReadIO(in.get(),bytes.data()+at,n)!=n) throw std::runtime_error(_("Could not read the entire file."));
        done=bytes.size();
    }
    if (range.frames) {
        SDL_PathInfo info{};
        if (!SDL_GetPathInfo(path.c_str(),&info) || info.modify_time!=range.modified)
            throw std::runtime_error(_("Recording changed while reading."));
        if (bytes.size()%2) { bytes.push_back(0); ++size; total=2*bytes.size(); }
    }
    if (SDL_GetIOSize(in.get())!=original) throw std::runtime_error(_("The file size changed while reading."));
    in.reset();
    if (cancel) return;
    if (path.size()>=4 && !SDL_strcasecmp(path.c_str()+path.size()-4,".zip")) {
        archive=std::make_unique<tape::Zip>(std::move(bytes));
        choose=true;
        return;
    }
    scan(path);
}

void Transfer::scan(const std::string &name) {
    auto dot=name.rfind('.');
    const char *ext=dot==std::string::npos ? "" : name.c_str()+dot;
    TapeFormat hint=TAPE_RAW;
    if (!SDL_strcasecmp(ext,".tap")) hint=TAPE_TAP;
    for (auto s : {".mzf",".m12",".mzt"}) if (!SDL_strcasecmp(ext,s)) hint=TAPE_MZF;
    auto update=[](void *context,uint32_t offset)->int {
        auto &self=*static_cast<Transfer *>(context);
        self.done=self.bytes.size()+offset;
        return self.cancel ? 1 : 0;
    };
    index.reset(tape_document_scan(bytes.data(),(uint32_t)bytes.size(),hint,update,this));
    if (cancel) return;
    if (!index) throw std::runtime_error(_("Cannot build the tape index. Check available memory and the 262144 entry limit."));
    done=total.load();
    success=true;
}

std::string writeFailureText(const WriteFailure &failure,bool original) {
    using Reason=WriteFailure::Reason;
    switch (failure.reason) {
        case Reason::Cancelled: return _("Cancelled.");
        case Reason::Occupied:
            return std::string(_("An unfinished copy is in the way. Another save is running, or an earlier one was interrupted. "
                                 "Check this file and remove it, then save again:"))+"\n"+failure.file;
        case Reason::Exists: return _("A file with this name already exists. Choose another name.");
        case Reason::Missing: return _("The original file is no longer there. Use Save As to keep your changes.");
        case Reason::Changed: return _("Another program changed the original file. Use Save As to keep your changes.");
        case Reason::Linked:
            if (!original) return _("This file is a link or has more names, so it cannot be replaced. Choose another name.");
            return _("The original is a link or has more names, so it cannot be replaced. Use Save As to keep your changes.");
        case Reason::Detached:
            return std::string(_("The original was lost while it was being replaced. Your changes are complete in this file:"))+"\n"+failure.file;
        case Reason::None: case Reason::System: break;
    }
    std::string text=_("Cannot save the output. Check the folder, its permissions and free space.");
    if (!failure.system.empty()) text+="\n"+failure.system;
    return text;
}

bool Transfer::start(std::string file,tape::Bytes output,WaveRange selection,std::string expected,bool preview,bool overwrite) {
    if (busy()) return false;
    overview={};
    range=selection;
    archive.reset();
    member.clear();
    choose=false;
    path=std::move(file);
    error.clear();
    index.reset();
    bytes=std::move(output);
    done=0;
    total=2*bytes.size();
    success=false;
    cancel=false;
    refused=WriteFailure::Reason::None;
    try {
        digest.clear();
        job=launchWorker([this,preview,overwrite,expected=std::move(expected)] {
            WriteFailure failure;
            if (bytes.empty()) {
                read(preview);
                if (success && index && index->format!=TAPE_WAV && index->format!=TAPE_RAW)
                    digest=tape::fingerprint(bytes);
            } else if (!expected.empty()) {
                digest=tape::fingerprint(bytes);
                success=!digest.empty() && replace_tape_file(path,bytes,expected,&cancel,&done,&failure);
                if (!success && !cancel) error=writeFailureText(failure,true);
            } else {
                if (owner) digest=tape::fingerprint(bytes);
                success=overwrite ? overwrite_file(path,bytes,&cancel,&done,&failure) :
                                    save_new_file(path,bytes,&cancel,&done,&failure);
                if (!success && !cancel) error=writeFailureText(failure);
            }
            if (!success) refused=failure.reason;
        });
        return true;
    } catch (const std::exception &e) {
        error=e.what();
        return false;
    }
}

bool Transfer::openMember(size_t position) {
    if (busy() || !choose || !archive || position>=archive->members().size()) return false;
    choose=false;
    done=0;
    cancel=false;
    success=false;
    try {
        member=archive->members()[position].name;
        total=2u*archive->members()[position].size;
        job=launchWorker([this,position,zip=std::move(archive)] {
            bytes=zip->extract(position,cancel);
            if (cancel) return;
            done=bytes.size();
            scan(member);
            if (success && !cancel) digest=tape::fingerprint(bytes);
        });
        return true;
    } catch (const std::exception &e) {
        error=e.what();
        archive.reset();
        return false;
    }
}

bool Transfer::poll(bool wait) {
    if (!busy() || (!wait && job.wait_for(std::chrono::seconds(0))!=std::future_status::ready)) return false;
    try { job.get(); }
    catch (const std::exception &e) {
        success=false;
        choose=false;
        archive.reset();
        digest.clear();
        error=e.what();
    }
    if (!choose || cancel) overview={};
    if (cancel) archive.reset();
    if (!success || !index) {
        index.reset();
        tape::Bytes{}.swap(bytes);
    }
    return true;
}

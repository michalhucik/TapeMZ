/**
 * @file codec.cpp
 * @brief Přenos PCM přes ohraničené paměťové proudy libsndfile.
 */
#include "codec.hpp"
#include <algorithm>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <libintl.h>
#ifdef TAPEMZ_SNDFILE
#include <sndfile.h>
#endif

/** @brief Přeloží text zprávy. Argument vyhodnotí jednou. */
#define _(s) gettext(s)
namespace tape {

bool codecs() {
#ifdef TAPEMZ_SNDFILE
    return true;
#else
    return false;
#endif
}

bool audio_candidate(const Bytes &data,const std::string &ext) {
    auto tag = [&](const char *id) { return data.size() >= 4 && std::memcmp(data.data(),id,4) == 0; };
    if (tag("RIFF") || tag("Tape") || tag("ZXTa")) return false;
    if (tag("fLaC") || tag("OggS") || tag(".snd") || tag("RF64") ||
        (tag("FORM") && data.size() >= 12 && std::memcmp(data.data()+8,"AIF",3) == 0)) return true;
    for (auto s : {".flac",".aif",".aiff",".aifc",".au",".ogg",".oga",".opus",".mp3",".rf64",".w64",".caf"}) {
        if (ext.size() == std::strlen(s) && std::equal(ext.begin(),ext.end(),s,[](char a,char b) {
            return (a >= 'A' && a <= 'Z' ? a+32 : a) == b;
        })) return true;
    }
    return false;
}

#ifdef TAPEMZ_SNDFILE
namespace {
/** @brief Maximální velikost vstupního nebo výstupního virtuálního souboru. */
constexpr sf_count_t limit = 256ll*1024*1024;

/**
 * @brief Virtuální soubor vlastněný zásobníkem po celou dobu otevření kodeku.
 * @invariant data žijí až do uzavření. U výstupu ukazují obě pole na týž objekt.
 * Pozice leží v rozsahu 0 až capacity. Chyba zápisu je trvalá.
 */
struct Stream {
    const Bytes &data; /**< Zdroj nebo právě vytvářený soubor. */
    Bytes *out; /**< NULL u čteného zdroje. */
    sf_count_t capacity = limit; /**< Maximální počet bajtů včetně hlavičky a výplně. */
    sf_count_t pos = 0; /**< Pozice příští operace. */
    bool failed = false; /**< Selhání zápisu včetně alokace. */
};

/**
 * @brief Vrátí aktuální délku bez změny pozice.
 * @param ctx Živý Stream.
 * @return Počet bajtů, nemůže selhat.
 */
sf_count_t length(void *ctx) { return (sf_count_t)static_cast<Stream *>(ctx)->data.size(); }

/**
 * @brief Přesune pozici virtuálního souboru.
 * @param offset Posun od zvolené základny.
 * @param whence SEEK_SET, SEEK_CUR nebo SEEK_END.
 * @param ctx Živý Stream.
 * @return Nová poloha, při chybě -1 bez změny.
 */
sf_count_t seek(sf_count_t offset,int whence,void *ctx) {
    auto &s = *static_cast<Stream *>(ctx);
    sf_count_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? s.pos : whence == SEEK_END ? length(ctx) : -1;
    if (base < 0 || offset < -base || offset > s.capacity-base) return -1;
    if (!s.out && base+offset > length(ctx)) return -1;
    return s.pos = base+offset;
}

/**
 * @brief Načte dostupnou část a posune pozici.
 * @param dst Zapisovatelný rozsah o velikosti count.
 * @param count Požadovaný počet bajtů.
 * @param ctx Živý Stream.
 * @return Skutečný počet, nula při konci nebo neplatné délce.
 */
sf_count_t read(void *dst,sf_count_t count,void *ctx) {
    auto &s = *static_cast<Stream *>(ctx);
    auto n = std::min(count,length(ctx)-s.pos);
    if (n <= 0) return 0;
    std::memcpy(dst,s.data.data()+s.pos,(size_t)n);
    s.pos += n;
    return n;
}

/**
 * @brief Zapíše dávku, případnou mezeru vyplní nulami a posune pozici.
 * @param src Vypůjčené bajty platné po dobu volání.
 * @param count Počet bajtů.
 * @param ctx Živý Stream.
 * @return Počet zapsaných bajtů, při chybě nula a trvalý příznak failed.
 */
sf_count_t write(const void *src,sf_count_t count,void *ctx) {
    auto &s = *static_cast<Stream *>(ctx);
    if (!count) return 0;
    if (s.failed || !s.out || count < 0 || count > s.capacity-s.pos) { s.failed = true; return 0; }
    try {
        if (s.pos+count > length(ctx)) s.out->resize((size_t)(s.pos+count));
        std::memcpy(s.out->data()+s.pos,src,(size_t)count);
        s.pos += count;
        return count;
    } catch (...) {
        s.failed = true;
        return 0;
    }
}

/**
 * @brief Zjistí polohu ve virtuálním souboru.
 * @param ctx Živý Stream.
 * @return Pozice od začátku v bajtech, bez vedlejších účinků a chyb.
 */
sf_count_t tell(void *ctx) { return static_cast<Stream *>(ctx)->pos; }

/**
 * @brief Určí výstupní formát bez tichého snížení bitové hloubky.
 * @param info Vstup ověřený libsndfile.
 * @param target Cílový kontejner.
 * @param r Výsledek pro varování o ztrátovém původu.
 * @return Konstanty formátu a podtypu pro sf_open_virtual().
 * @throws std::runtime_error Nereprezentovatelné vzorky nebo neznámý kodek.
 */
int outputFormat(const SF_INFO &info,Container target,Result &r) {
    int sub = info.format & SF_FORMAT_SUBMASK;
    int major = info.format & SF_FORMAT_TYPEMASK;
    if (major == SF_FORMAT_OGG || major == SF_FORMAT_MPEG) {
        r.warnings.emplace_back(_("Lossy source. Compression may have shifted pulse edges."));
        sub = SF_FORMAT_FLOAT;
    }
    if (sub == SF_FORMAT_PCM_S8 || sub == SF_FORMAT_PCM_U8)
        /* U liché délky mono PCM8 považuje čtečka AIFF zarovnání za další vzorek. */
        sub = target == Container::Wave ? SF_FORMAT_PCM_U8 : target == Container::Au ? SF_FORMAT_PCM_S8 : SF_FORMAT_PCM_16;
    if (sub != SF_FORMAT_PCM_S8 && sub != SF_FORMAT_PCM_U8 && sub != SF_FORMAT_PCM_16 &&
        sub != SF_FORMAT_PCM_24 && sub != SF_FORMAT_PCM_32 && sub != SF_FORMAT_FLOAT && sub != SF_FORMAT_DOUBLE)
        throw std::runtime_error(_("Unsupported sample encoding."));
    if (target == Container::Flac && sub != SF_FORMAT_PCM_16 && sub != SF_FORMAT_PCM_24)
        throw std::runtime_error(_("FLAC export requires integer PCM of at most 24 bits."));
    int container = target == Container::Wave ? SF_FORMAT_WAV : target == Container::Aiff ? SF_FORMAT_AIFF :
                    target == Container::Flac ? SF_FORMAT_FLAC : SF_FORMAT_AU;
    return container | sub;
}
} // namespace
#endif

Result transcode(const Bytes &source,Container target,Progress &progress) {
    Result r;
#ifdef TAPEMZ_SNDFILE
    try {
        if (source.empty() || source.size() > (size_t)limit) throw std::runtime_error(_("Invalid audio file size."));
        SF_VIRTUAL_IO io{length,seek,read,write,tell};
        Stream src{source,nullptr}, dst{r.data,&r.data};
        SF_INFO in{}, out{};
        using File = std::unique_ptr<SNDFILE,decltype(&sf_close)>;
        File input(sf_open_virtual(&io,SFM_READ,&in,&src),sf_close);
        if (!input || in.channels < 1 || in.channels > 8 || in.samplerate < 1000 || in.samplerate > 768000)
            throw std::runtime_error(_("Cannot read audio format, channels or sample rate."));
        out.channels = in.channels;
        out.samplerate = in.samplerate;
        out.format = outputFormat(in,target,r);
        if (!sf_format_check(&out)) throw std::runtime_error(_("Unsupported audio conversion."));
        if (target==Container::Wave) {
            dst.capacity=128ll*1024*1024;
            const auto code=out.format & SF_FORMAT_SUBMASK;
            const unsigned width=code==SF_FORMAT_PCM_U8 ? 1 : code==SF_FORMAT_PCM_16 ? 2 :
                                 code==SF_FORMAT_PCM_24 ? 3 : code==SF_FORMAT_DOUBLE ? 8 : 4;
            if (in.frames>0 && in.frames!=SF_COUNT_MAX && !waveFits(in.frames,width*out.channels,dst.capacity))
                throw std::runtime_error(_("Audio output exceeds the size limit or cannot be written."));
        }
        File output(sf_open_virtual(&io,SFM_WRITE,&out,&dst),sf_close);
        if (!output) throw std::runtime_error(_("Cannot initialize audio encoder."));
        auto sub = out.format & SF_FORMAT_SUBMASK;
        const bool real = sub == SF_FORMAT_DOUBLE || sub == SF_FORMAT_FLOAT;
        constexpr int batch = 8192;
        std::vector<int> integers(real ? 0 : batch*in.channels);
        std::vector<double> floats(real ? batch*in.channels : 0);
        sf_count_t done = 0;
        for (;;) {
            if (progress.cancel) throw std::runtime_error(_("Cancelled."));
            auto n = real ? sf_readf_double(input.get(),floats.data(),batch) :
                            sf_readf_int(input.get(),integers.data(),batch);
            if (n <= 0) break;
            auto written = real ? sf_writef_double(output.get(),floats.data(),n) :
                                  sf_writef_int(output.get(),integers.data(),n);
            if (written != n || dst.failed)
                throw std::runtime_error(_("Audio output exceeds the size limit or cannot be written."));
            done += n;
            progress.samples = (unsigned)done;
        }
        if (!done || sf_error(input.get()) || sf_error(output.get()) ||
            (in.frames > 0 && in.frames != SF_COUNT_MAX && done != in.frames))
            throw std::runtime_error(_("Incomplete audio data."));
        if (sf_close(output.release()) || dst.failed || r.data.empty())
            throw std::runtime_error(_("Cannot finalize audio output."));
        r.rate = in.samplerate;
        r.frames = (unsigned)done;
    } catch (const std::exception &error) {
        r = {};
        r.error = error.what();
    }
#else
    (void)source;
    (void)target;
    (void)progress;
    r.error = _("This build does not include libsndfile.");
#endif
    return r;
}
} // namespace tape

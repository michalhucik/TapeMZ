/**
 * @file audio_source.cpp
 * @brief Přesné výřezy zvuku, poslech a dekódování s vazbou na vzorky originálu.
 */
#include "audio_source.hpp"
#include "libs/wav_import/wav_import.h"
#include "libs/mzf/mzf_tools.h"
#include "libs/tmz/tmz_tlv.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <libintl.h>

/** @brief Přeloží text panelu v aktuálním katalogu. Parametr se vyhodnotí jednou. */
#define _(s) gettext(s)

namespace tape {
namespace {

/**
 * @brief Vypůjčený paměťový vstup pro čtení knihovnou wav.
 * @invariant Handler odkazuje na místní driver, držitel se nepřesouvá ani nekopíruje.
 * Nepoužívá se generic_driver_close(), protože buffer vlastní volající.
 */
struct Input {
    st_DRIVER driver; /**< Lokální tabulka operací. */
    st_HANDLER handler; /**< Vypůjčený zdroj pouze ke čtení. */

    /**
     * @brief Zaregistruje neměnnou paměťovou oblast.
     * @param bytes Nejvýše UINT32_MAX bajtů žijících déle než tato instance.
     * @post Handler je připraven ke čtení bez alokace. Nemůže selhat.
     */
    explicit Input(const Bytes &bytes) {
        generic_driver_register_handler(&handler, HANDLER_TYPE_MEMORY);
        handler.driver = generic_driver_memory_init(&driver);
        handler.spec.memspec.ptr = const_cast<uint8_t *>(bytes.data());
        handler.spec.memspec.open_size = handler.spec.memspec.size = (uint32_t)bytes.size();
        handler.status = (en_HANDLER_STATUS)(HANDLER_STATUS_READY | HANDLER_STATUS_READ_ONLY);
    }
    Input(const Input &) = delete;
    Input &operator=(const Input &) = delete;
};

/**
 * @brief Zapíše číslo v pořadí RIFF do již vyhrazeného prostoru.
 * @param p Alespoň čtyři zapisovatelné bajty.
 * @param n Neznaménková hodnota. Zápis neselže.
 */
void put32(uint8_t *p, uint32_t n) {
    for (unsigned i=0; i<4; ++i) p[i] = (uint8_t)(n >> (8*i));
}

/**
 * @brief Zkopíruje fmt a přesné rámce všech kanálů do samostatného RIFF.
 * @param src Původní bajty.
 * @param h Platná ověřená hlavička.
 * @param first První zahrnutý rámec.
 * @param last První nezahrnutý rámec nejvýše h.blocks.
 * @return Nový soubor včetně zarovnání a počtu vzorků pro float.
 * @throws std::runtime_error Neplatná délka chunku nebo chybějící fmt.
 */
Bytes slice(const Bytes &src, const st_WAV_SIMPLE_HEADER &h, unsigned first, unsigned last) {
    size_t i = 12;
    while (i+8 <= src.size()) {
        uint32_t n = tmz_rd32(src.data()+i+4);
        if (n > src.size()-i-8) break;
        if (!std::memcmp(src.data()+i, "fmt ", 4)) {
            Bytes out(src.begin(),src.begin()+12);
            out.insert(out.end(),src.begin()+i,src.begin()+i+8+n);
            if (n%2) out.push_back(0);
            if (h.sample_format == WAVE_FORMAT_CODE_IEEE_FLOAT) {
                out.insert(out.end(),{'f','a','c','t',4,0,0,0,0,0,0,0});
                put32(out.data()+out.size()-4,last-first);
            }
            out.insert(out.end(),{'d','a','t','a',0,0,0,0});
            put32(out.data()+out.size()-4,(last-first)*h.block_size);
            auto base = src.begin()+h.real_data_offset;
            out.insert(out.end(),base+first*h.block_size,base+last*h.block_size);
            if (out.size()%2) out.push_back(0);
            put32(out.data()+4,(uint32_t)out.size()-8);
            return out;
        }
        i += 8ull+n+n%2;
    }
    throw std::runtime_error(_("Missing WAV format chunk."));
}

/**
 * @brief Zpracuje jeden kanál do náhledu U8 a určí špičku, mezní hodnoty a DC složku.
 * @param src Platný nezměněný WAV.
 * @param h Ověřená hlavička včetně délek.
 * @param o Volba kanálu a polarity.
 * @param progress Průběh po skupinách rámců.
 * @return Vlastněný celý náhled na původní vzorkovací frekvenci.
 * @throws std::runtime_error Chyba dekodéru nebo přerušená práce.
 */
Result monitor(const Bytes &src, const st_WAV_SIMPLE_HEADER &h, const Options &o, Progress &progress) {
    Result r;
    r.rate = h.sample_rate;
    r.data.resize(h.blocks);
    auto p = src.data()+h.real_data_offset+o.channel*(h.bits_per_sample/8);
    double max = h.sample_format == WAVE_FORMAT_CODE_PCM ? 1-std::ldexp(1.0,1-h.bits_per_sample) : 1;
    for (uint32_t i=0; i<h.blocks; ++i) {
        if (!(i%16384)) {
            if (progress.cancel) throw std::runtime_error(_("Cancelled."));
            progress.samples = i;
        }
        double value;
        if (wav_decode_sample(&h,p+(size_t)i*h.block_size,&value) != WAV_OK)
            throw std::runtime_error(_("Cannot read the audio channel."));
        r.peak = std::max(r.peak,std::abs(value));
        r.dc += value;
        if (value <= -1 || value >= max) ++r.clipped;
        double sample = std::clamp(o.invert ? -value : value,-1.0,1.0);
        r.data[i] = (uint8_t)std::clamp(std::lround(128+128*sample),0L,255L);
    }
    r.dc /= h.blocks;
    r.route.push_back({0,0,h.blocks,false});
    progress.samples = h.blocks;
    return r;
}

/**
 * @brief Popíše dostupnost a výsledek součtu z pásky.
 * @param s Stav analyzéru.
 * @return Vypůjčený text katalogu nebo údaj o chybějícím součtu. Bez chyb.
 */
const char *checksum(en_WAV_CRC_STATUS s) {
    return s == WAV_CRC_OK ? _("OK") : s == WAV_CRC_ERROR ? _("Failed") : _("N/A");
}

/**
 * @brief Ořízne odhad časového rozsahu na původní výběr.
 * @param f Položka, které nastaví absolutní meze v rámcích.
 * @param start Sekundy od začátku výřezu.
 * @param duration Délka záznamu v sekundách.
 * @param rate Počet vzorků za sekundu.
 * @param first Absolutní index začátku.
 * @param last Absolutní mez za koncem.
 * @post Při záporné délce vznikne prázdný rozsah, jinak platí first <= begin <= end <= last.
 */
void timing(Finding &f, double start, double duration, unsigned rate, unsigned first, unsigned last) {
    auto at = [&](double t) {
        return first+(unsigned)std::llround(std::clamp(t*rate,0.,double(last-first)));
    };
    f.begin = at(start);
    f.end = std::max(f.begin,at(start+duration));
}

/**
 * @brief Seřadí nálezy, obnoví pokrytí a sestaví společný výsledek TMZ.
 * @param r Vlastní rozpracovaný výsledek s platnými mezemi a nálezy uvnitř.
 * @post Mapa vyznačuje všechny mezery a překryvy. Neuložitelný nález zablokuje společný export.
 * @throws std::bad_alloc Při nedostatku paměti. Volat bez souběžného přístupu.
 */
void summarize(Result &r) {
    r.intervals.clear();
    auto first=r.scanFirst,last=r.scanLast;
    std::stable_sort(r.findings.begin(),r.findings.end(),[](auto &x,auto &y) { return x.begin < y.begin; });
    /* Sjednocení všech uložitelných intervalů včetně neznámých přímých záznamů. */
    unsigned cursor = first;
    for (auto &f : r.findings) {
        if (f.block.empty() || f.end <= f.begin) continue;
        if (f.begin > cursor) r.intervals.push_back({cursor,f.begin,false});
        else if (f.begin < cursor) r.intervals.push_back({f.begin,std::min(cursor,f.end),true});
        cursor = std::max(cursor,f.end);
    }
    if (cursor < last) r.intervals.push_back({cursor,last,false});
    r.data = decoded_tape(r.findings);
}

/**
 * @brief Převede výsledek analyzéru do podoby nezávislé na jeho alokátorech.
 * @param a Vypůjčená analýza výřezu.
 * @param first Index začátku výřezu ve zdroji.
 * @param last Index za posledním rámcem.
 * @param o Způsob přenosu pulzů.
 * @return Záznamy, diagnostika a případně sdružený TMZ. Při chybě bloku zachová diagnostiku.
 */
Result findings(const st_WAV_ANALYZER_RESULT &a, unsigned first, unsigned last, const Options &o) {
    Result r;
    r.rate = a.sample_rate;
    r.pulses = a.total_pulses;
    r.leaders = a.leaders.count;
    for (unsigned i=0; i<a.file_count; ++i) {
        const auto &file = a.files[i];
        Finding f;
        timing(f,file.start_time_sec,file.duration_sec,a.sample_rate,first,last);
        f.format = wav_tape_format_name(file.format);
        if (file.mzf) {
            char name[MZF_FNAME_UTF8_BUF_SIZE];
            mzf_tools_get_fname_ex(&file.mzf->header,name,sizeof name,MZF_NAME_UTF8_EU);
            f.name = name;
        }
        f.header = checksum(file.header_crc);
        f.body = checksum(file.body_crc);
        f.recovery = _(wav_recovery_status_string(file.recovery_status));
        f.recovered = file.recovered_bytes;
        f.expected = file.expected_bytes;
        f.shortUs = file.short_pulse_us;
        f.longUs = file.long_pulse_us;
        f.headerCopy = file.header_copy2;
        f.sizeRepaired = file.recovery_status & WAV_RECOVERY_FSIZE_REPAIRED;
        f.differences = file.copy_diff_bytes;
        if (file.mzf) {
            for (unsigned j=0; j<file.mzf->body_size; ++j) {
                unsigned source = wav_analyzer_byte_source(&file,j);
                if (f.origins.empty() || f.origins.back().source != source)
                    f.origins.push_back({j,j+1,source});
                else f.origins.back().last = j+1;
                f.filled += source == WAV_BYTE_PADDING;
                f.copied += source == WAV_BYTE_COPY2;
            }
        }
        f.copy2 = file.copy2_used || f.copied;
        if (!file.recovery_status && (file.header_crc == WAV_CRC_ERROR || file.body_crc == WAV_CRC_ERROR))
            f.recovery = _("Checksum mismatch");
        if (f.differences) f.recovery += std::string(", ")+_("copies differ");
        f.damaged = f.differences || file.recovery_status || file.header_crc == WAV_CRC_ERROR ||
                    file.body_crc == WAV_CRC_ERROR || file.bsd_crc_errors;
        char message[WAV_IMPORT_MESSAGE_SIZE];
        std::unique_ptr<st_TZX_BLOCK, decltype(&tmz_block_free)> block(
            wav_import_block(&file,a.sample_rate,o.exact,message),tmz_block_free);
        if (*message) r.warnings.emplace_back(message);
        if (block) {
            f.block.push_back(block->id);
            f.block.insert(f.block.end(),block->data,block->data+block->length);
        } else r.warnings.push_back(_("A decoded record cannot be stored as TMZ."));
        r.findings.push_back(std::move(f));
    }
    for (unsigned i=0; i<a.raw_block_count; ++i) {
        const auto &raw = a.raw_blocks[i];
        if (!raw.data_size || !raw.data || !raw.sample_rate) continue;
        Finding f;
        f.raw = true;
        f.format = _("Direct recording");
        timing(f,raw.start_time_sec,raw.duration_sec,a.sample_rate,first,last);
        st_TZX_BLOCK block{};
        if (tzx_block_create_direct_recording((uint16_t)(TZX_DEFAULT_CPU_CLOCK/raw.sample_rate),0,
            raw.used_bits_last,raw.data,raw.data_size,&block) == TZX_OK) {
            std::unique_ptr<uint8_t, decltype(&std::free)> owned(block.data,std::free);
            f.block.push_back(block.id);
            f.block.insert(f.block.end(),block.data,block.data+block.length);
        } else r.warnings.push_back(_("Cannot represent an unknown interval as direct recording."));
        r.findings.push_back(std::move(f));
    }
    for (auto &item:r.findings) item.channel=o.channel;
    r.passes.push_back(o);
    r.passes.back().from=first;
    r.passes.back().to=last;
    r.scanFirst=first;
    r.scanLast=last;
    summarize(r);
    return r;
}
/**
 * @brief Přenese tóny a histogram bez druhého čtení nahrávky.
 * @param seq Extrahované půlperiody v pořadí poslechu.
 * @param a Analýza stejné sekvence s platnými pozicemi tónů.
 * @param tones Vlastní seznam verdiktů v pořadí tónů, se stejnou délkou jako a.leaders.
 * @param width Šířka intervalu histogramu v mikrosekundách, kladná.
 * @param first Začátek analyzovaného úseku v původních rámcích.
 * @param last První nezahrnutý rámec v původní nahrávce.
 * @return Vlastněný přehled. Při chybě histogramu zůstává seznam tónů.
 */
Diagnostics diagnose(const st_WAV_PULSE_SEQUENCE &seq,const st_WAV_ANALYZER_RESULT &a,
                     std::vector<Leader> tones,double width,unsigned first,unsigned last) {
    Diagnostics d;
    d.tones=std::move(tones);
    unsigned index = 0, at = first;
    auto frame = [&](unsigned target) {
        while (index < target && index < seq.count)
            at += std::min(last-at,seq.pulses[index++].duration_samples);
        return at;
    };
    for (unsigned i=0; i<a.leaders.count; ++i) {
        auto &l = a.leaders.leaders[i];
        unsigned begin = frame(l.start_index);
        unsigned end = frame(l.start_index+l.pulse_count);
        auto &tone=d.tones[i];
        tone.first=begin;
        tone.last=end;
        tone.count=l.pulse_count;
        tone.average=l.avg_period_us;
        tone.deviation=l.stddev_us;
    }
    st_WAV_HISTOGRAM hist{};
    std::unique_ptr<st_WAV_HISTOGRAM,decltype(&wav_histogram_destroy)> cleanup(&hist,wav_histogram_destroy);
    if (seq.count && wav_histogram_analyze(&seq,0,seq.count,width,&hist) == WAV_ANALYZER_OK) {
        d.minimum = hist.min_pulse_us;
        d.width = hist.bin_width_us;
        unsigned n = std::min(hist.bin_count,(unsigned)std::ceil(2000/d.width));
        d.outside = seq.count;
        for (unsigned i=0; i<n; ++i) {
            d.bins.push_back((float)hist.bins[i]);
            d.outside -= hist.bins[i];
        }
        for (unsigned i=0; i<hist.peak_count; ++i) d.centers.push_back(hist.peaks[i].center_us);
        for (unsigned i=0; i<hist.threshold_count; ++i) d.thresholds.push_back(hist.thresholds[i]);
    }
    return d;
}
} // namespace

Result retryScan(const Result &previous,Result section) {
    auto fail=[](const char *why) { Result out; out.error=why; return out; };
    if (!section.error.empty()) return section;
    auto first=section.scanFirst,last=section.scanLast;
    if (!previous.error.empty() || !previous.rate || section.rate!=previous.rate || section.retries ||
        first>=last || first<previous.scanFirst || last>previous.scanLast)
        return fail(_("Select a range inside the previous scan."));
    if (previous.passes.size()>=4096 || section.passes.size()!=1)
        return fail(_("Cannot extend this scan history."));
    if (section.findings.empty() || section.data.empty())
        return fail(_("No usable replacement. Previous results kept."));
    size_t records=0,good=0;
    for (const auto &f:previous.findings) {
        if (f.end<=first || f.begin>=last) continue;
        if (f.begin<first || f.end>last)
            return fail(_("Selection cuts through a record. Include the whole record."));
        if (!f.raw) { ++records; if (!f.damaged) ++good; }
    }
    for (const auto &f:section.findings) {
        if (f.begin<first || f.end>last || f.begin>=f.end || f.block.empty())
            return fail(_("No usable replacement. Previous results kept."));
        if (!f.raw) {
            if (records) --records;
            if (!f.damaged && good) --good;
        }
    }
    if (records || good) return fail(_("Fewer programs recovered. Previous results kept."));
    for (auto &f:section.findings) f.pass=previous.retries+2;
    for (const auto &f:previous.findings)
        if (f.end<=first || f.begin>=last) section.findings.push_back(f);
    for (const auto &warning:previous.warnings)
        if (std::find(section.warnings.begin(),section.warnings.end(),warning)==section.warnings.end())
            section.warnings.push_back(warning);
    section.passes.insert(section.passes.begin(),previous.passes.begin(),previous.passes.end());
    section.scanFirst=previous.scanFirst;
    section.scanLast=previous.scanLast;
    section.retries=previous.retries+1;
    summarize(section);
    return section;
}

Result replayScan(const TapeDocument &doc,const Bytes &source,const std::vector<Options> &passes,Progress &progress) {
    Result out;
    if (passes.empty() || passes.size()>4096 || doc.format!=TAPE_WAV) {
        out.error=_("Invalid or unsupported TapeMZ! session.");
        return out;
    }
    for (const auto &step:passes) {
        if (step.target!=Target::Decode || progress.cancel) {
            Result failure;
            failure.error=progress.cancel ? _("Cancelled.") : _("Invalid or unsupported TapeMZ! session.");
            return failure;
        }
        auto part=convert(doc,source,step,progress);
        if (!part.error.empty()) return part;
        out=out.rate ? retryScan(out,std::move(part)) : std::move(part);
        if (!out.error.empty()) return out;
    }
    return out;
}

Bytes decoded_tape(const std::vector<Finding> &items, int single) {
    if (items.empty() || single < -1 || single >= (int)items.size()) return {};
    Bytes out{'T','a','p','e','M','Z','!',0x1a,1,1};
    for (unsigned i=0; i<items.size(); ++i) {
        if (single >= 0 && i != (unsigned)single) continue;
        auto &f = items[i];
        if (f.block.empty()) return {};
        if (f.damaged || f.copy2) {
            std::string info = f.damaged ? "WARNING: Check data, " : "Copy 2: ";
            info += f.recovery + ", source sample " + std::to_string(f.begin);
            if (f.expected) info += ", recovered " + std::to_string(f.recovered) + "/" + std::to_string(f.expected);
            if (f.filled) info += ", zero fill " + std::to_string(f.filled);
            if (f.copied) info += ", copy 2 bytes " + std::to_string(f.copied);
            if (f.differences) info += ", copy differences " + std::to_string(f.differences);
            info.resize(std::min<size_t>(info.size(),255));
            out.push_back(0x30);
            out.push_back((uint8_t)info.size());
            out.insert(out.end(),info.begin(),info.end());
        }
        out.insert(out.end(),f.block.begin(),f.block.end());
    }
    return out;
}

Result audio_source(const TapeDocument &doc, const Bytes &source, const Options &o, Progress &progress) {
    if (doc.format != TAPE_WAV || !doc.count || doc.entries[0].status != TAPE_OK || o.channel >= doc.channels)
        throw std::runtime_error(_("Invalid WAV, truncated data or unavailable channel."));
    Input input(source);
    en_WAV_ERROR err;
    std::unique_ptr<st_WAV_SIMPLE_HEADER,decltype(&wav_simple_header_destroy)> h(
        wav_simple_header_new_from_handler(&input.handler,&err),wav_simple_header_destroy);
    if (!h) throw std::runtime_error(_(wav_error_string(err)));
    if (progress.cancel) throw std::runtime_error(_("Cancelled."));
    if (o.target == Target::Audio) return monitor(source,*h,o,progress);
    unsigned first = o.from, last = o.to ? o.to : h->blocks;
    if (last > h->blocks || first >= last) throw std::runtime_error(_("Invalid sample range."));
    if (o.target == Target::Wav) {
        Result r;
        r.frames = last-first;
        r.rate = h->sample_rate;
        if (first == 0 && last == h->blocks) r.data = source;
        else r.data = slice(source,*h,first,last);
        return r;
    }
    if (o.target != Target::Decode) throw std::runtime_error(_("Analyze this recording first."));
    if (h->channels > 2 || h->sample_rate < 8000 || h->sample_rate > 384000)
        throw std::runtime_error(_("Analysis requires mono or stereo at 8 to 384 kHz."));
    if (last-first > 64000000) throw std::runtime_error(_("Select at most 64 million frames per analysis."));
    Bytes fragment;
    if (first || last != h->blocks) fragment = slice(source,*h,first,last);
    Input work(fragment.empty() ? source : fragment);
    st_WAV_ANALYZER_CONFIG config;
    wav_analyzer_config_default(&config);
    config.channel = o.channel ? WAV_CHANNEL_RIGHT : WAV_CHANNEL_LEFT;
    config.polarity = o.invert ? WAV_SIGNAL_POLARITY_INVERTED : WAV_SIGNAL_POLARITY_NORMAL;
    config.recover_header = o.recoverHeader;
    config.recover_body = o.recoverBody;
    config.recover_bsd = o.recoverBsd;
    config.enable_dc_offset = o.dc;
    config.enable_highpass = o.highpass;
    config.enable_normalize = o.normalize;
    config.keep_unknown = o.keepUnknown;
    config.tolerance = o.tolerance;
    config.pulse_mode = o.schmitt ? WAV_PULSE_MODE_SCHMITT_TRIGGER : WAV_PULSE_MODE_ZERO_CROSSING;
    config.schmitt_high = o.threshold;
    config.schmitt_low = -o.threshold;
    auto check = [&](en_WAV_ANALYZER_ERROR code) {
        if (progress.cancel) throw std::runtime_error(_("Cancelled."));
        if (code != WAV_ANALYZER_OK) throw std::runtime_error(_(wav_analyzer_error_string(code)));
    };
    std::unique_ptr<st_WAV_SIMPLE_HEADER,decltype(&wav_simple_header_destroy)> header(
        wav_simple_header_new_from_handler(&work.handler,&err),wav_simple_header_destroy);
    if (!header) throw std::runtime_error(_(wav_error_string(err)));
    progress.entry = 1;
    double *buffer = nullptr;
    uint32_t count = 0;
    auto code = wav_preprocess_run(&work.handler,header.get(),&config,&buffer,&count);
    std::unique_ptr<double,decltype(&std::free)> samples(buffer,std::free);
    check(code);
    progress.entry = 2;
    st_WAV_PULSE_SEQUENCE seq{};
    std::unique_ptr<st_WAV_PULSE_SEQUENCE,decltype(&wav_pulse_sequence_destroy)> release(&seq,wav_pulse_sequence_destroy);
    code = wav_pulse_extract(samples.get(),count,h->sample_rate,&config,&seq);
    samples.reset();
    check(code);
    progress.entry = 3;
    st_WAV_ANALYZER_RESULT a{};
    std::unique_ptr<st_WAV_ANALYZER_RESULT, decltype(&wav_analyzer_result_destroy)> cleanup(&a,wav_analyzer_result_destroy);
    std::vector<Leader> tones;
    auto observer=[](void *context,uint32_t index,en_WAV_LEADER_OUTCOME outcome,
                     en_WAV_ANALYZER_ERROR error,uint32_t added) noexcept {
        auto &items=*static_cast<std::vector<Leader> *>(context);
        if (items.size()!=index) return;
        try {
            items.push_back({0,0,0,0.,0.,outcome,error,added});
        } catch (...) {
            // Výjimka nesmí překročit rozhraní C. Chybějící položku zachytí kontrola po návratu.
        }
    };
    check(wav_analyzer_observe_pulses(&seq,&config,&a,observer,&tones));
    if (tones.size()!=a.leaders.count) throw std::bad_alloc();
    progress.entry = 4;
    auto r = findings(a,first,last,o);
    r.diagnostics = diagnose(seq,a,std::move(tones),config.histogram_bin_width,first,last);
    return r;
}
} // namespace tape

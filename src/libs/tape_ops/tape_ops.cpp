/**
 * @file tape_ops.cpp
 * @brief Společná stavba bloků, render signálu a převody kontejnerů.
 */
#include "tape_ops.hpp"
#include "audio_source.hpp"
#include "codec.hpp"
#include "libs/mzf/mzf_tools.h"
#include "libs/tmz/tmz_player.h"
#include "libs/tmz/tmz_v1conv.h"
#include "libs/tmz/tmz_mzt.h"
#include "libs/tmz/tmz_blocks.h"
#include "libs/tmz/tmz_tlv.h"
#include "libs/cmt_stream/cmt_vstream.h"
#include "libs/cmt_stream/cmt_bitstream.h"
#include "libs/generic_driver/memory_driver.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <limits>
#include <iterator>
#include <mutex>
#include <chrono>
#include <stdexcept>
#include <libintl.h>

/** @brief Překlad textu v katalogu aplikace, výraz vyhodnotí jednou. */
#define _(s) gettext(s)

namespace tape {

std::vector<Branch> branches(const uint8_t *data,unsigned size) {
    if (!data || size < 4 || data[0] != 0x28 || tmz_rd16(data+1) != size-3) return {};
    std::vector<Branch> out;
    unsigned pos = 4;
    for (unsigned i=0; i<data[3]; ++i) {
        if (pos+3 > size || pos+3+data[pos+2] > size) return {};
        int offset = (int16_t)tmz_rd16(data+pos);
        std::string name((const char *)data+pos+3,data[pos+2]);
        for (auto &c : name) if (c < 32 || c > 126) c = '?';
        out.push_back({offset,std::move(name)});
        pos += 3+data[pos+2];
    }
    if (pos != size) return {};
    return out;
}

namespace {

/** @brief Strop výstupních dat v paměti. Omezuje i smyčky s generovaným zvukem. */
constexpr unsigned maxBytes = 256u * 1024 * 1024;

/** @brief Vlastněný výstup registru, jehož alokátor se po celou dobu nemění. */
using ProfileBlock = std::unique_ptr<st_TZX_BLOCK, decltype(&tmz_block_free)>;

/**
 * @brief Index bloků sdílený přehráním a exporty.
 * @invariant blocks a origin mají stejné pořadí. Data jsou ve vstupním snímku,
 * v generated nebo v tap. Všechny tři zdroje přežijí použití pohledu na soubor.
 */
struct Blocks {
    std::vector<st_TZX_BLOCK> blocks; /**< Pohledy na data bez vlastnictví. */
    std::vector<unsigned> origin; /**< Původní index před vynecháním CMTSPEED. */
    std::vector<ProfileBlock> generated; /**< Vygenerované soubory 46h. */
    std::vector<Bytes> tap; /**< Bloky ZX doplněné o pauzu. */
};

/**
 * @brief Přeruší operaci s polohou problému.
 * @param index Index zdroje od nuly.
 * @param message Popis chyby, do výjimky se kopíruje.
 * @throws std::runtime_error Vždy. Zachytí ji convert().
 */
[[noreturn]] void fail(unsigned index, const char *message) {
    throw std::runtime_error(std::string(_("Source index")) + " " + std::to_string(index) + ": " + message);
}

/**
 * @brief Převede jednu položku MZF na profilovaný blok bez změny zdrojové hlavičky.
 * @param e Ověřená položka s úplnou hlavičkou a tělem.
 * @param o Zvolený profil a parametry.
 * @param index Původní index.
 * @return Vlastněný blok 46h.
 * @throws std::runtime_error Pokud registr profil nebo parametry odmítne.
 */
ProfileBlock make_profile(const TapeEntry &e, const Options &o, unsigned index) {
    st_TMZ_PROFILE_ARGS args;
    tmz_profile_args_init(&args);
    args.pause_ms = o.pause;
    if (!o.validTiming()) fail(index, _("Invalid timing parameters."));
    args.machine = o.machine;
    if (o.profile.find("IC-")==0 || o.profile=="PEZIK-2.0A") args.bd = static_cast<uint16_t>(o.bd);
    if (o.profile=="UNICMT" || o.profile.find("ROM-")==0) args.gap_rom=o.gap;
    if (o.profile==TMZ_PROFILE_ID_MZ800EMU_CMT) {
        if (o.speed==CMTSPEED_CUSTOM) std::copy(o.pulses.begin(),o.pulses.end(),args.cmtspeed);
        else args.speed=static_cast<en_CMTSPEED>(o.speed);
    }
    if (o.profile == "UNICMT") std::copy_n(e.pulses, 4, args.cmtspeed);
    if (o.profile == "TC-1.21") {
        args.loader = o.loader;
        args.tc_a=static_cast<uint8_t>(o.numerator);
        args.tc_b=static_cast<uint8_t>(o.denominator);
    }
    st_MZF_HEADER header;
    std::memcpy(&header, e.header, sizeof header);
    mzf_header_swap_endianity(&header);
    en_TMZ_PROFILE_ERROR err;
    ProfileBlock block(tmz_profile_build_block(o.profile.c_str(), &args, &header, e.body,
                                               e.body_size, &err), tmz_block_free);
    if (!block) fail(index, _(tmz_profile_error_string(err)));
    return block;
}

/**
 * @brief Připraví sekvenci v původním pořadí, bez rozvíjení toku řízení.
 * @param doc Index odpovídající zdroji.
 * @param source Soukromá kopie pro kodeky přijímající zapisovatelný ukazatel.
 * @param o Parametry převodu.
 * @param progress Stav a zrušení.
 * @param[out] result Případná varování o rychlosti a ztrátě časování.
 * @return Vlastněné bloky s vypůjčenými rozsahy do source.
 * @throws std::runtime_error Neplatná položka, neznámý formát nebo zrušení.
 */
Blocks prepare(const TapeDocument &doc, Bytes &source, const Options &o, Progress &progress, Result &result) {
    if (o.single < -1 || o.single >= static_cast<int>(doc.count) || o.pause > 65535 || o.bd > 65535)
        throw std::runtime_error(_("Invalid range or recording parameters."));
    if (doc.format == TAPE_RAW) throw std::runtime_error(_("Unrecognized input format."));
    const unsigned first = o.single < 0 ? 0 : (unsigned)o.single;
    const unsigned end = o.single < 0 ? doc.count : first+1;
    Blocks b;
    uint64_t bytes = 0;
    for (unsigned i = first; i < end; ++i) {
        if (progress.cancel) throw std::runtime_error(_("Cancelled."));
        progress.entry = i;
        const auto &e = doc.entries[i];
        if (e.status != TAPE_OK && e.status != TAPE_SIZE && e.status != TAPE_XOR)
            fail(i, _("Incomplete or invalid record. Select a complete record instead."));
        if (doc.format==TAPE_TZX && tmz_block_is_mz_extension(e.id) && o.target!=Target::Tzx)
            fail(i,_("Reserved TZX blocks and snapshots cannot be interpreted as MZ data. Export as TZX."));
        if (e.status == TAPE_XOR) result.warnings.push_back(_("Original ZX checksum mismatch preserved."));
        if (e.status == TAPE_SIZE) result.warnings.push_back(_("Body length differs from the MZF header."));
        if (e.chunks && (o.target==Target::Mzt || o.target==Target::UniCmt)) {
            result.omitted.push_back(i);
            result.warnings.push_back(_("BSD / BRD data cannot be stored as an ordinary MZF. Use Extract DAT."));
            continue;
        }
        if (e.speed) {
            if (o.profile != "UNICMT") fail(i, _("Use the UNICMT profile for tapes with speed headers."));
            if (i == 0 || i+1 == end) result.warnings.push_back(_("An unused speed header will not produce audio."));
            continue;
        }
        auto p = source.data()+e.offset;
        if (doc.format == TAPE_MZF) {
            b.generated.push_back(make_profile(e, o, i));
            b.blocks.push_back(*b.generated.back());
        } else if (doc.format == TAPE_TAP) {
            b.tap.emplace_back(Bytes{(uint8_t)o.pause, (uint8_t)(o.pause >> 8)});
            auto &data = b.tap.back();
            data.insert(data.end(), p, p+e.size);
            b.blocks.push_back({TZX_BLOCK_ID_STANDARD_SPEED, (uint32_t)data.size(), data.data()});
        } else if (doc.format == TAPE_TMZ && o.target == Target::Tmz && o.upgrade &&
                   e.id >= 0x40 && e.id <= 0x45 && e.id != 0x43) {
            st_TZX_BLOCK original{e.id,e.size-1,p+1};
            st_TZX_BLOCK *out = nullptr;
            auto status = tmz_v1conv_block(&original,nullptr,&out);
            ProfileBlock owner(out,tmz_block_free);
            if (status == TMZ_V1CONV_ERROR) fail(i,_("Cannot upgrade this MZ block."));
            if (status == TMZ_V1CONV_OK && owner) {
                result.upgraded.push_back(i);
                b.blocks.push_back(*owner);
                b.generated.push_back(std::move(owner));
            } else {
                result.legacy.push_back(i);
                b.blocks.push_back(original);
            }
        } else if (e.id == TZX_BLOCK_ID_SELECT_BLOCK && (o.target == Target::Audio || o.target == Target::Wav || o.target == Target::Duration)) {
            if (o.single >= 0) fail(i,_("Select requires the surrounding tape."));
            auto items = branches(p,e.size);
            if (items.empty()) fail(i,_("Invalid Select block."));
            auto choice = o.choices.find(i);
            if (choice == o.choices.end() || choice->second >= items.size())
                fail(i,_("Choose a branch in Signal or Export before rendering."));
            /* Přehrávač dostává soukromou kopii, původní nabídka zůstává v revizi. */
            tmz_wr16(p+1,(uint16_t)items[choice->second].offset);
            b.blocks.push_back({TZX_BLOCK_ID_JUMP,2,p+1});
        } else {
            if (o.single >= 0 && e.id >= 0x21 && e.id <= 0x28)
                fail(i,_("Routing and group blocks require the surrounding tape."));
            b.blocks.push_back({e.id, e.size-1, p+1});
        }
        b.origin.push_back(i);
        bytes += 1ull + b.blocks.back().length;
        if (bytes > maxBytes) fail(i, _("Block data exceeds the memory limit."));
    }
    if (!result.upgraded.empty())
        result.warnings.push_back(_("Converted MZ blocks use version 1.1 timing. Verify playback before replacing the original."));
    if (!result.legacy.empty())
        result.warnings.push_back(_("Some legacy blocks cannot be upgraded and have been preserved."));
    if (b.blocks.empty()) throw std::runtime_error(_("No data blocks in this range."));
    return b;
}

/**
 * @brief Ověří pevné odkazy a nepodporované volby před přehráním.
 * @param b Bloky s délkami ověřenými indexem.
 * @throws std::runtime_error Odkaz mimo rozsah, nevyřešená volba či překročení limitu.
 * @post Úspěch nevylučuje dynamickou smyčku, tu omezuje rozpočet přehrávače.
 */
void check_route(const Blocks &b) {
    unsigned depth = 0;
    for (unsigned i = 0; i < b.blocks.size(); ++i) {
        const auto &block = b.blocks[i];
        auto index = b.origin[i];
        if (block.id == TZX_BLOCK_ID_SELECT_BLOCK) fail(index, _("Select requires a branch choice."));
        if (block.id == TMZ_BLOCK_ID_MZ_EXTRA_BODY ||
            block.id == TMZ_BLOCK_ID_MZ_LOADER || (block.id >= 0x47 && block.id <= 0x4f))
            fail(index, _("Unsupported playback block."));
        if (block.id == TZX_BLOCK_ID_LOOP_START) {
            if (!tmz_rd16(block.data) || ++depth > TMZ_PLAYER_MAX_LOOP_DEPTH)
                fail(index, _("Invalid loop count or depth."));
        } else if (block.id == TZX_BLOCK_ID_LOOP_END) {
            if (!depth) fail(index, _("Loop end without loop start."));
            --depth;
        } else if (block.id == TZX_BLOCK_ID_JUMP || block.id == TZX_BLOCK_ID_CALL_SEQUENCE) {
            bool call = block.id == TZX_BLOCK_ID_CALL_SEQUENCE;
            unsigned count = call ? tmz_rd16(block.data) : 1;
            for (unsigned j = 0; j < count; ++j) {
                int target = (int)i + (int16_t)tmz_rd16(block.data + 2*(j+call));
                if (target < 0 || target >= (int)b.blocks.size() || target == (int)i)
                    fail(index, _("Invalid jump or call target."));
            }
        }
    }
    if (depth) throw std::runtime_error(_("Unclosed loop."));
}

/**
 * @brief Vygeneruje vzorky jednotlivých výskytů při zadané frekvenci.
 * @param file Vypůjčený pohled na celou sekvenci.
 * @param b Překlad indexů do zdroje.
 * @param o Frekvence, polarita a cíl. Duration sčítá délky proudů bez rozbalení do PCM.
 * @pre Platný index a výhradní přístup k přehrávači, výsledek je dosud bez vzorků.
 * @post U Duration je počet rámců v r.frames, data zůstávají prázdná. Zastavení má nulovou délku.
 * @param progress Atomická signalizace průběhu a zrušení.
 * @param[out] r Cíl vzorků, zastavení a časové mapy.
 * @throws std::runtime_error Nepodporovaný průběh, chybná data, vyčerpání limitů nebo zrušení.
 */
void render(const st_TZX_FILE &file, const Blocks &b, const Options &o, Progress &progress, Result &r) {
    if (o.rate != 44100 && o.rate != 48000 && o.rate != 96000)
        throw std::runtime_error(_("Unsupported sample rate."));
    check_route(b);
    st_TMZ_PLAYER_CONFIG cfg;
    tmz_player_config_init(&cfg);
    cfg.sample_rate = r.rate = o.rate;
    cfg.stream_type = CMT_STREAM_TYPE_VSTREAM;
    st_TMZ_PLAYER_STATE state;
    tmz_player_state_init(&state, &file, &cfg);
    uint32_t budget = TMZ_PLAYER_MAX_ITERATIONS;
    bool stopped = false;
    while (!state.finished) {
        if (progress.cancel) throw std::runtime_error(_("Cancelled."));
        if (state.current_block < b.origin.size()) progress.entry = b.origin[state.current_block];
        en_TMZ_PLAYER_ERROR err;
        std::unique_ptr<st_CMT_STREAM, decltype(&cmt_stream_destroy)> stream(
            tmz_player_play_next_budget(&state, &budget, &err), cmt_stream_destroy);
        if (!budget && err != TMZ_PLAYER_OK) throw std::runtime_error(_("Playback step limit reached."));
        unsigned index = b.origin.at(state.last_played_block);
        if (err != TMZ_PLAYER_OK) fail(index, _(tmz_player_error_string(err)));
        if (!stream && !state.stopped) continue;
        if (r.route.size() >= 262144) fail(index, _("Playback occurrence limit reached."));
        const bool measure=o.target==Target::Duration;
        const unsigned start=measure ? r.frames : (unsigned)r.data.size();
        if (stream) {
            if (stream->stream_type != CMT_STREAM_TYPE_VSTREAM || !stream->str.vstream ||
                cmt_stream_get_rate(stream.get()) != o.rate) fail(index, _("Unexpected signal format."));
            auto *v = stream->str.vstream;
            const auto count=cmt_vstream_get_count_scans(v);
            if (measure) {
                if (count>std::numeric_limits<unsigned>::max()-start) fail(index,_("Recording time exceeds the frame limit."));
                r.frames+=(unsigned)count;
            } else {
                if (count > maxBytes-start) fail(index, _("Audio exceeds 256 MiB. Select a shorter range."));
                cmt_vstream_read_reset(v);
                uint64_t samples;
                int value;
                while (cmt_vstream_read_pulse(v, &samples, &value) == EXIT_SUCCESS) {
                    if (progress.cancel) throw std::runtime_error(_("Cancelled."));
                    if (samples > maxBytes-r.data.size()) fail(index, _("Signal exceeds the memory limit."));
                    r.data.insert(r.data.end(), (size_t)samples, cmt_bitstream_pcm8(value ^ o.invert));
                }
                if (r.data.size()-start != count) fail(index, _("Incomplete signal."));
            }
        } else stopped = true;
        const unsigned end=measure ? r.frames : (unsigned)r.data.size();
        progress.samples=end;
        r.route.push_back({index,start,end,state.stopped});
    }
    if (state.loop_depth || state.call_depth) throw std::runtime_error(_("Unbalanced playback stack."));
    if (!r.frames && r.data.empty()) throw std::runtime_error(_("No playable audio in this range."));
    if (o.target == Target::Wav) {
        r.frames = (unsigned)r.data.size();
        if (stopped) r.warnings.push_back(_("Stop commands will be continued immediately in WAV."));
        auto bytes = waveClip(r,0,r.frames);
        r.data.swap(bytes);
    }
}

/** @brief Přeloží indexy exportéru MZT na fyzické řádky vstupní pásky.
 * @invariant Vypůjčené odkazy žijí po celou dobu synchronního převodu.
 * Pro blockSources je rezervováno místo na dvě položky na každý vstupní blok. */
struct MztTrace {
    const std::vector<unsigned> &origin; /**< Indexy před vynecháním rychlostí nebo zúžením výběru. */
    Result &result; /**< Výsledek jediného převodu, při neúspěchu se zahodí. */
};

/** @brief Připojí fyzický původ programu a případné nové hlavičky rychlosti bez alokace.
 * @param user Výhradně vypůjčený MztTrace s předem rezervovaným místem.
 * @param i Platný index právě zapsaného programu v připravené sekvenci.
 * @param speed Nenulové při zápisu CMTSPEED před programem.
 * @pre Synchronní volání z tmz_mzt_export_traced, nejvýše jednou na blok.
 * @post Obě položky odkazují na blok s účinným časováním. Nemůže selhat. */
void mzt_emit(void *user, uint32_t i, int speed) noexcept {
    auto &trace=*static_cast<MztTrace *>(user);
    if (speed) trace.result.blockSources.push_back(trace.origin[i]);
    trace.result.blockSources.push_back(trace.origin[i]);
}

/**
 * @brief Zaznamená hlášení knihovny MZT s fyzickým indexem. Přes rozhraní C nepropustí výjimku.
 * @param user Vypůjčený MztTrace po dobu synchronního exportu.
 * @param i Index bloku v připravené sekvenci.
 * @param text Dočasný popis knihovny. Při nedostatku paměti se detail vynechá.
 */
void mzt_message(void *user, uint32_t i, const char *text) noexcept {
    try {
        auto &trace=*static_cast<MztTrace *>(user);
        trace.result.warnings.push_back(std::to_string(trace.origin[i]) + ": " + _(text));
    } catch (const std::bad_alloc &) {}
}

} // namespace

Bytes waveClip(const Result &signal,unsigned first,unsigned last) {
    if (!signal.rate || first >= last || last > signal.data.size() || last-first > maxBytes)
        throw std::runtime_error(_("Invalid audio selection."));
    Bytes bytes(44+last-first);
    st_DRIVER driver;
    st_HANDLER h;
    generic_driver_register_handler(&h,HANDLER_TYPE_MEMORY);
    h.driver = generic_driver_memory_init(&driver);
    h.spec.memspec.ptr = bytes.data();
    h.spec.memspec.open_size = h.spec.memspec.size = (uint32_t)bytes.size();
    h.status = HANDLER_STATUS_READY;
    if (wav_write(&h,signal.rate,1,8,signal.data.data()+first,last-first) != WAV_OK)
        throw std::runtime_error(_("Could not encode WAV."));
    return bytes;
}

bool Options::validTiming() const {
    return machine>=-1 && machine<TMZ_MACHINE_COUNT && gap>=-1 && gap<=1 &&
           numerator>=1 && numerator<=9 && denominator>=1 && denominator<=9 &&
           numerator*2>=denominator && numerator<=denominator*3 &&
           speed>=0 && speed<=CMTSPEED_CUSTOM &&
           std::all_of(pulses.begin(),pulses.end(),[](int n){ return n>=1 && n<=65535; });
}

std::vector<std::string> profiles() {
    std::vector<std::string> ids;
    for (size_t i = 0; i < tmz_profile_count(); ++i) ids.emplace_back(tmz_profile_get(i)->id);
    return ids;
}

/**
 * @brief Sestaví intervalový strom úplných skupin vzorků pro náhled.
 * @param r Hotový signál U8, po návratu s indexem stejné životnosti.
 * @param progress Požadavek na přerušení kontrolovaný mezi dávkami.
 * @throws std::runtime_error Při přerušení se rozpracovaný výsledek zahodí.
 */
static void indexSignal(Result &r,Progress &progress) {
    unsigned n = (unsigned)r.data.size()/128;
    r.envelope.resize(2*n);
    for (unsigned i=0; i<n; ++i) {
        if (!(i%1024) && progress.cancel) throw std::runtime_error(_("Cancelled."));
        auto p = r.data.data()+128*i;
        uint8_t lo = *p, hi = *p;
        for (unsigned j=1; j<128; ++j) {
            lo = std::min(lo,p[j]);
            hi = std::max(hi,p[j]);
        }
        r.envelope[n+i] = {lo,hi};
    }
    for (unsigned i=n; i>1;) {
        --i;
        auto a = r.envelope[2*i], b = r.envelope[2*i+1];
        r.envelope[i] = {std::min(a.low,b.low),std::max(a.high,b.high)};
    }
}

Peaks extrema(const Result &signal,unsigned first,unsigned last) {
    if (first >= last || last > signal.data.size()) return {128,128};
    Peaks range{255,0};
    auto add = [&](Peaks value) {
        range.low = std::min(range.low,value.low);
        range.high = std::max(range.high,value.high);
    };
    auto sample = [&](unsigned i) { add({signal.data[i],signal.data[i]}); };
    if (signal.envelope.empty()) {
        for (unsigned i=first; i<last; ++i) sample(i);
        return range;
    }
    while (first < last && first%128) sample(first++);
    while (first < last && last%128) sample(--last);
    unsigned base = (unsigned)signal.envelope.size()/2;
    for (unsigned a=base+first/128,b=base+last/128; a<b; a/=2,b/=2) {
        if (a%2) add(signal.envelope[a++]);
        if (b%2) add(signal.envelope[--b]);
    }
    return range;
}

std::string checkPrograms(const TapeDocument &source,const TapeDocument &decoded,int single,unsigned &matched) {
    matched=0;
    if (source.format!=TAPE_MZF || single < -1 || single>=(int)source.count)
        return _("Choose a valid MZF source.");
    unsigned pos=0;
    for (unsigned i=0; i<source.count; ++i) {
        auto &a=source.entries[i];
        if (a.speed || (single>=0 && i!=(unsigned)single)) continue;
        auto prefix=std::string(_("Source index "))+std::to_string(i)+": ";
        if (!tape_entry_mzf(&a,nullptr,0)) return prefix+_("Invalid original program.");
        while (pos<decoded.count && !decoded.entries[pos].header) ++pos;
        if (pos==decoded.count) return prefix+_("Missing decoded program.");
        auto &b=decoded.entries[pos++];
        if (!tape_entry_mzf(&b,nullptr,0)) return prefix+_("Incomplete decoded program.");
        for (unsigned j=0; j<128; ++j)
            if (a.header[j]!=b.header[j]) return prefix+_("First differing header byte: ")+std::to_string(j);
        if (a.body_size!=b.body_size) return prefix+_("Body lengths differ.");
        for (unsigned j=0; j<a.body_size; ++j)
            if (a.body[j]!=b.body[j]) return prefix+_("First differing body byte: ")+std::to_string(j);
        ++matched;
    }
    for (; pos<decoded.count; ++pos) if (decoded.entries[pos].header) return _("Extra decoded program.");
    return matched ? std::string{} : _("No programs to verify.");
}

/**
 * @brief Znovu otevře finální zvuk a dekóduje jej bez režimů záchrany.
 * @param source Platný zdroj MZF nebo MZT.
 * @param o Volby syntézy včetně polarity a rozsahu.
 * @param progress Sdílený příznak zrušení, během práce lze sledovat průběh.
 * @param[in,out] r Vlastní zakódovaný signál, doplní se výsledek kontroly.
 * @pre Volat uvnitř serializovaného převodu mimo vlákno GUI.
 * @post Chyba kontroly neodstraní připravený export. Při zrušení jej zahodí volající.
 */
static void verifyPrograms(const TapeDocument &source,const Options &o,Progress &progress,Result &r) {
    try {
        Result unpacked;
        if (o.container!=Container::Wave) {
            unpacked=transcode(r.data,Container::Wave,progress);
            if (!unpacked.error.empty()) throw std::runtime_error(unpacked.error);
        }
        auto &wave=o.container==Container::Wave ? r.data : unpacked.data;
        using Document=std::unique_ptr<TapeDocument,decltype(&tape_document_free)>;
        Document wav(tape_document_open(wave.data(),(uint32_t)wave.size(),TAPE_RAW),tape_document_free);
        if (!wav) throw std::runtime_error(_("Cannot open the encoded waveform."));
        Options read{Target::Decode};
        read.invert=o.invert;
        auto scan=audio_source(*wav,wave,read,progress);
        if (!scan.error.empty()) throw std::runtime_error(scan.error);
        Document decoded(tape_document_open(scan.data.data(),(uint32_t)scan.data.size(),TAPE_RAW),tape_document_free);
        if (!decoded) throw std::runtime_error(_("Cannot index decoded data."));
        r.verificationError=checkPrograms(source,*decoded,o.single,r.verified);
        if (r.verificationError.empty()) for (auto &item : scan.findings)
            if (item.damaged || item.copy2 || item.headerCopy || item.sizeRepaired || item.raw || item.filled || item.copied) {
                r.verificationError=_("Program bytes match but the decoder reported recovery or unclassified data.");
                break;
            }
    } catch (const std::exception &e) { r.verificationError=e.what(); }
}

/** @brief Zamezí souběhu převodů sdílejících stav profilů a ovladačů. */
static std::timed_mutex converterGuard;

Result basicTape(const Bytes &data,const std::string &name,bool brd,int machine,uint16_t pause) {
    Result r;
    if (name.empty() || name.size()>MZF_FILE_NAME_LENGTH ||
        std::any_of(name.begin(),name.end(),[](unsigned char c){ return c<32 || c>126; }))
        r.error=_("Enter 1 to 16 printable ASCII characters.");
    else if (data.size()>TMZ_BASIC_MAX_CHUNKS*TMZ_BASIC_CHUNK_DATA_SIZE)
        r.error=_("BASIC data cannot exceed 65024 bytes.");
    else if (machine<0 || machine>=TMZ_MACHINE_COUNT)
        r.error=_("Unknown target machine.");
    if (!r.error.empty()) return r;
    std::unique_lock<std::timed_mutex> serial(converterGuard,std::try_to_lock);
    if (!serial) {
        r.error=_("Converter busy. Try again when conversion finishes.");
        return r;
    }
    uint16_t count=0;
    std::unique_ptr<uint8_t,decltype(&std::free)> chunks(tmz_basic_pack(data.data(),data.size(),&count),std::free);
    if (!chunks) {
        r.error=_("Cannot allocate BASIC chunks.");
        return r;
    }
    st_MZF_HEADER header{};
    header.ftype=brd ? MZF_FTYPE_BRD : MZF_FTYPE_BSD;
    mzf_tools_set_fname(&header,name.c_str());
    st_TMZ_PROFILE_ARGS args;
    tmz_profile_args_init(&args);
    args.machine=machine;
    args.pause_ms=pause;
    en_TMZ_PROFILE_ERROR err;
    ProfileBlock block(tmz_profile_build_block("BASIC-1Z016",&args,&header,chunks.get(),
        count*TMZ_BASIC_CHUNK_SIZE,&err),tmz_block_free);
    if (!block) {
        r.error=_(tmz_profile_error_string(err));
        return r;
    }
    r.data={'T','a','p','e','M','Z','!',0x1a,1,TMZ_VERSION_MINOR,block->id};
    r.data.insert(r.data.end(),block->data,block->data+block->length);
    return r;
}

Result convert(const TapeDocument &doc, const Bytes &source, const Options &o, Progress &progress) {
    Result r;
    try {
        if (progress.cancel) throw std::runtime_error(_("Cancelled."));
        std::unique_lock<std::timed_mutex> serial(converterGuard,std::defer_lock);
        if (progress.immediate) {
            if (!serial.try_lock()) throw std::runtime_error(_("Converter busy. Retry paste when conversion finishes."));
        } else {
            while (!serial.try_lock_for(std::chrono::milliseconds(20)))
                if (progress.cancel) throw std::runtime_error(_("Cancelled."));
        }
        if (progress.cancel) throw std::runtime_error(_("Cancelled."));
        static std::once_flag initialized;
        std::call_once(initialized, memory_driver_init);
        if (o.target == Target::Import) return transcode(source,Container::Wave,progress);
        auto encode = [&] {
            auto out = transcode(r.data,o.container,progress);
            if (!out.error.empty()) throw std::runtime_error(out.error);
            if (out.frames != r.frames || out.rate != r.rate)
                throw std::runtime_error(_("The encoder changed the audio length or rate."));
            r.data.swap(out.data);
        };
        if (doc.format == TAPE_WAV) {
            if (o.target==Target::Duration) throw std::runtime_error(_("Read-only format."));
            r = audio_source(doc,source,o,progress);
            if (o.target == Target::Audio) indexSignal(r,progress);
            if (o.target == Target::Wav && o.container != Container::Wave) encode();
            return r;
        }
        if (o.target == Target::Decode) throw std::runtime_error(_("Select a WAV recording first."));
        Bytes copy(source);
        auto b = prepare(doc, copy, o, progress, r);
        st_TZX_FILE file{};
        file.block_count = file.block_capacity = (uint32_t)b.blocks.size();
        file.blocks = b.blocks.data();
        file.is_tmz = doc.format != TAPE_TZX;
        if (file.is_tmz) tmz_header_init(&file.header);
        else tzx_header_init(&file.header);
        if (o.target == Target::Audio || o.target == Target::Wav || o.target == Target::Duration) {
            render(file, b, o, progress, r);
            if (o.target == Target::Audio) indexSignal(r,progress);
            if (o.target == Target::Wav && o.container != Container::Wave) encode();
            if (o.target==Target::Wav && doc.format==TAPE_MZF && o.verifyAudio)
                verifyPrograms(doc,o,progress,r);
        } else if (o.target == Target::Mzt || o.target == Target::UniCmt) {
            MztTrace trace{b.origin,r};
            r.blockSources.reserve(b.origin.size()*2);
            uint8_t *raw = nullptr;
            uint32_t n = 0;
            auto mode = o.target == Target::Mzt ? TMZ_MZT_CLASSIC : TMZ_MZT_UNICMT;
            if (tmz_mzt_export_traced(&file, mode, &raw, &n, mzt_message, mzt_emit, &trace) != EXIT_SUCCESS)
                throw std::runtime_error(r.warnings.empty() ? _("No compatible MZF records.") : r.warnings.back());
            std::unique_ptr<uint8_t, decltype(&std::free)> owner(raw, std::free);
            r.data.assign(raw, raw+n);
            // Obě řady jsou ve fyzickém pořadí, změna rychlosti může index ve výstupu zdvojit.
            std::set_difference(b.origin.begin(),b.origin.end(),r.blockSources.begin(),r.blockSources.end(),
                                std::back_inserter(r.omitted));
            std::sort(r.omitted.begin(),r.omitted.end());
        } else {
            const bool tap = o.target == Target::Tap;
            const bool tzx = o.target == Target::Tzx;
            if (!tap) {
                const char *id = tzx ? TZX_SIGNATURE : TMZ_SIGNATURE;
                r.data.assign(id, id+7);
                if (tzx && doc.format==TAPE_TZX && source.size()>=10)
                    r.data.insert(r.data.end(),source.begin()+7,source.begin()+10);
                else r.data.insert(r.data.end(), {0x1a, 1, (uint8_t)(tzx ? TZX_VERSION_MINOR : TMZ_VERSION_MINOR)});
            }
            for (unsigned i = 0; i < b.blocks.size(); ++i) {
                if (progress.cancel) throw std::runtime_error(_("Cancelled."));
                auto &block = b.blocks[i];
                if (tzx && doc.format!=TAPE_TZX && tmz_block_is_mz_extension(block.id)) fail(b.origin[i], _("TZX cannot represent MZ extensions."));
                if (tap && block.id != TZX_BLOCK_ID_STANDARD_SPEED) {
                    r.omitted.push_back(b.origin[i]);
                    continue;
                }
                // Teprve po vynechání nepřenositelných položek odpovídá pořadí cíli.
                r.blockSources.push_back(b.origin[i]);
                if (!tap) r.data.push_back(block.id);
                if (block.length) r.data.insert(r.data.end(), block.data+(tap ? 2 : 0), block.data+block.length);
            }
            if (r.data.empty()) throw std::runtime_error(_("No standard speed ZX blocks."));
        }
        if (progress.cancel) throw std::runtime_error(_("Cancelled."));
    } catch (const std::exception &error) {
        r = Result{};
        r.error = error.what();
    }
    return r;
}
} // namespace tape

/**
 * @file blocks.cpp
 * @brief Čtení časování a hardwarových údajů TZX a TMZ a změny polí bez přeuspořádání neznámých TLV.
 */
#include <algorithm>
#include "blocks.hpp"
#include "libs/mzcmt_turbo/mzcmt_turbo.h"
#include "libs/tmz/tmz_blocks.h"
#include "libs/tmz/tmz_part_fm.h"
#include "libs/tmz/tmz_part_manchester.h"
#include "libs/tmz/tmz_mzfile.h"
#include <libintl.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

/** @brief Vyhledá překlad jednou vyhodnoceného výrazu. */
#define _(s) gettext(s)
namespace tape {

BasicData basicData(const Revision &r) {
    if (!r.doc || r.selected>=r.doc->count) return {};
    auto &e=r.doc->entries[r.selected];
    if (!e.chunks || e.status!=TAPE_OK || !e.size || e.offset>r.bytes.size() || e.size>r.bytes.size()-e.offset) return {};
    st_TZX_BLOCK block{e.id,e.size-1,const_cast<uint8_t *>(r.bytes.data()+e.offset+1)};
    st_MZF_HEADER header{};
    uint8_t *raw=nullptr;
    uint16_t count=0;
    if (tmz_block_bsd_chunks(&block,&header,&raw,&count)!=EXIT_SUCCESS) return {};
    std::unique_ptr<uint8_t,decltype(&std::free)> owner(raw,std::free);
    if (count!=e.chunks) return {};
    BasicData result;
    result.ids.reserve(count);
    result.data.reserve((size_t)count*TMZ_BASIC_CHUNK_DATA_SIZE);
    for (unsigned i=0; i<count; ++i) {
        auto chunk=raw+i*TMZ_BASIC_CHUNK_SIZE;
        auto id=tmz_rd16(chunk);
        if ((id==TMZ_BASIC_LAST_CHUNK_ID)!=(i+1==count) ||
            (i && id!=TMZ_BASIC_LAST_CHUNK_ID && id!=result.ids.back()+1)) result.unusual=true;
        result.ids.push_back(id);
        result.data.insert(result.data.end(),chunk+2,chunk+TMZ_BASIC_CHUNK_SIZE);
    }
    return result;
}

namespace {

/**
 * @brief Vyhledá časovou základnu podle předchozích položek Machine Info.
 * @param r Revize s platným výběrem.
 * @return Poslední neprázdný takt před výběrem nebo výchozí základna FM.
 * @note U přehrávání s větvením se skutečná trasa může lišit.
 */
unsigned clockFor(const Revision &r) {
    for (unsigned i=r.selected; i>0; --i) {
        auto &e = r.doc->entries[i-1];
        if (e.id == 0x43 && e.size >= 10 && e.status == TAPE_OK) {
            unsigned hz = tmz_rd32(r.bytes.data()+e.offset+6);
            return hz ? hz : MZCMT_FM_DEFAULT_TIMEBASE;
        }
    }
    return MZCMT_FM_DEFAULT_TIMEBASE;
}

/**
 * @brief Ověří zdroj a parametry a spočte model čtecího bodu.
 * @param mf Platný naparsovaný blok.
 * @param part Část uvnitř mf.
 * @param clock Výchozí základna časování v Hz.
 * @param rate Vzorkovací frekvence modelu nebo nula.
 * @param[out] d Výsledky kontroly, chybné hodnoty se neaplikují.
 * @throws std::runtime_error Neplatná nebo nepodporovaná část.
 */
void validate(const st_TMZ_MZFILE &mf,const st_TMZ_PART &part,unsigned clock,unsigned rate,Detail &d) {
    en_TMZ_PART_ERROR err;
    tmz_mzfile_part_data(&mf,&part,&d.bytes,&err);
    if (err != TMZ_PART_OK) throw std::runtime_error(_(tmz_part_error_string(err)));
    st_TMZ_PART_COMMON common{};
    if (part.family == TMZ_FAMILY_FM) {
        auto p = std::make_unique<st_MZCMT_FM_PARAMS>();
        err = tmz_part_fm_decode(part.tlv,part.tlv_length,clock,p.get(),&common);
        if (err == TMZ_PART_OK) {
            d.clock = p->timebase;
            st_TMZ_READER_MARGINS m{};
            d.reader = tmz_part_fm_check_reader(p.get(),&common,rate,&m);
            d.margins[0] = m.short_high_us;
            d.margins[1] = m.long_high_us;
            d.margins[2] = m.short_period_us;
        }
    } else if (part.family == TMZ_FAMILY_MANCHESTER) {
        auto p = std::make_unique<st_MZCMT_MANCH_PARAMS>();
        err = tmz_part_manchester_decode(part.tlv,part.tlv_length,clock,p.get(),&common);
        if (err == TMZ_PART_OK) d.clock = p->timebase;
    } else err = TMZ_PART_ERROR_UNSUPPORTED_FAMILY;
    if (err != TMZ_PART_OK) throw std::runtime_error(_(tmz_part_error_string(err)));
}

/**
 * @brief Vrátí název podle specifikace a omezený náhled obsahu TLV.
 * @param t Platná položka, jejíž hodnota je dostupná po dobu volání.
 * @return Vlastní text s ASCII receptem nebo šestnáctkovými bajty v pořadí na pásce.
 * @throws std::bad_alloc Při nedostatku paměti. Vstup nemění.
 */
std::string describeTag(const st_TMZ_TLV &t) {
    const char *name=_("Unknown");
    switch (t.tag) {
        case TMZ_TAG_TIMEBASE: name="TIMEBASE"; break;
        case TMZ_TAG_LEVEL: name="LEVEL"; break;
        case TMZ_TAG_PAUSE: name="PAUSE"; break;
        case TMZ_TAG_STOP: name="STOP"; break;
        case TMZ_TAG_READER: name="READER"; break;
        case TMZ_TAG_PROFILE_ARGS: name="PROFILE_ARGS"; break;
        case TMZ_TAG_FM_PULSES: name="FM_PULSES"; break;
        case TMZ_TAG_FM_TONE: name="FM_TONE"; break;
        case TMZ_TAG_FM_TAPEMARK: name="FM_TAPEMARK"; break;
        case TMZ_TAG_FM_FRAMING: name="FM_FRAMING"; break;
        case TMZ_TAG_FM_CHECKSUM: name="FM_CHECKSUM"; break;
        case TMZ_TAG_FM_END: name="FM_END"; break;
        case TMZ_TAG_FM_COPIES: name="FM_COPIES"; break;
        case TMZ_TAG_FM_CONTEXT: name="FM_CONTEXT"; break;
        case TMZ_TAG_MANCH_HALVES: name="MANCH_HALVES"; break;
        case TMZ_TAG_MANCH_PILOT: name="MANCH_PILOT"; break;
        case TMZ_TAG_MANCH_SYNC: name="MANCH_SYNC"; break;
        case TMZ_TAG_MANCH_FLAG: name="MANCH_FLAG"; break;
        case TMZ_TAG_MANCH_CHECKSUM: name="MANCH_CHECKSUM"; break;
        case TMZ_TAG_MANCH_END: name="MANCH_END"; break;
        case TMZ_TAG_MANCH_CARRY: name="MANCH_CARRY"; break;
        case TMZ_TAG_MANCH_CONTEXT: name="MANCH_CONTEXT"; break;
    }
    char label[80];
    std::snprintf(label,sizeof label,"%04Xh%s  %s  (%u B)  ",t.tag,t.critical ? " *" : "",name,t.length);
    std::string text=label;
    const bool recipe=t.tag==TMZ_TAG_PROFILE_ARGS;
    const unsigned limit=recipe ? 512 : 32;
    for (unsigned i=0;i<t.length && i<limit;++i) {
        auto c=t.value[i];
        if (recipe) text+=c>=32 && c<=126 ? static_cast<char>(c) : '.';
        else {
            std::snprintf(label,sizeof label,"%02X ",c);
            text+=label;
        }
    }
    if (t.length>limit) text+="...";
    return text;
}

/**
 * @brief Zapamatuje pozici stránky a konec poslední položky bez kopírování hodnot.
 * @param index Vlastník indexu, doplňovaný v pořadí vstupního iterátoru.
 * @param t Úplná položka ve vypůjčené oblasti aktuální revize.
 * @param image Začátek stejného obrazu pásky, dlouhého nejvýše UINT32_MAX bajtů.
 * @post Počet položek vzroste o jednu. Životnost ukazatelů nepřesáhne volání.
 * @throws std::bad_alloc Pokud není místo pro novou stránku. */
void indexTag(TagIndex &index,const st_TMZ_TLV &t,const uint8_t *image) {
    const auto value=(unsigned)(t.value-image);
    if (index.count%TagIndex::pageSize==0) index.pages.push_back(value-4);
    index.end=value+t.length;
    ++index.count;
}

/**
 * @brief Popíše známá skalární pole, ostatní zobrazí jen v seznamu tagů.
 * @param d Vlastník výsledných parametrů.
 * @param part Část se strukturálně platnou oblastí TLV.
 * @param base První bajt živého bloku včetně ID.
 * @param image Začátek obrazu obsahujícího blok, pro absolutní polohy TLV.
 * @post Rozsahy odkazují na pořadí bajtů v původním bloku, neukládají ukazatele.
 */
void parameters(Detail &d,const st_TMZ_PART &part,const uint8_t *base,const uint8_t *image) {
    st_TMZ_TLV_ITER it;
    st_TMZ_TLV t;
    tmz_tlv_iter_init(&it,part.tlv,part.tlv_length);
    while (tmz_tlv_iter_next(&it,&t) == 1) {
        indexTag(d.partIndex,t,image);
        if (d.tags.size()<512) d.tags.push_back(describeTag(t));
        auto add = [&](const char *name,unsigned offset,unsigned width) {
            if (offset+width > t.length || d.fields.size() >= 128) return;
            auto p = t.value+offset;
            d.fields.push_back({name,(unsigned)(p-base),width,width == 4 ? tmz_rd32(p) : width == 2 ? tmz_rd16(p) : *p});
        };
        switch (t.tag) {
            case TMZ_TAG_TIMEBASE: add(_("Timebase (Hz)"),0,4); break;
            case TMZ_TAG_LEVEL: add(_("Initial level"),0,1); break;
            case TMZ_TAG_PAUSE: add(_("Pause (ticks)"),0,4); add(_("Pause level"),4,1); break;
            case TMZ_TAG_STOP: if (t.length == 1) add(_("Stop flag"),0,1); break;
            case TMZ_TAG_READER:
                if (t.length==3) { add(_("Reader routine"),0,1); add(_("Reader N"),1,2); }
                break;
            case TMZ_TAG_FM_FRAMING:
                if (part.family!=TMZ_FAMILY_FM || t.length!=2) break;
                add(_("Start bits"),0,1); add(_("LSB first"),1,1); break;
            case TMZ_TAG_FM_END:
                if (part.family!=TMZ_FAMILY_FM || t.length!=3) break;
                add(_("Final long pulses"),0,1); add(_("Trailing short pulses"),1,2); break;
            case TMZ_TAG_FM_COPIES:
                if (part.family!=TMZ_FAMILY_FM || t.length!=3) break;
                add(_("Copies"),0,1); add(_("Copy separation"),1,2); break;
            case TMZ_TAG_FM_PULSES:
                if (part.family != TMZ_FAMILY_FM || t.length != 16) break;
                add(_("Short first (ticks)"),0,4); add(_("Short second (ticks)"),4,4);
                add(_("Long first (ticks)"),8,4); add(_("Long second (ticks)"),12,4); break;
            case TMZ_TAG_FM_TONE: if (part.family == TMZ_FAMILY_FM && t.length == 4) add(_("Leader count"),0,4); break;
            case TMZ_TAG_FM_TAPEMARK:
                if (part.family != TMZ_FAMILY_FM || t.length != 5) break;
                add(_("Long marks"),0,2); add(_("Short marks"),2,2); add(_("Final long mark"),4,1); break;
            case TMZ_TAG_MANCH_HALVES:
                if (part.family != TMZ_FAMILY_MANCHESTER || t.length != 16) break;
                add(_("First half of zero"),0,4); add(_("First half of one"),4,4);
                add(_("Second half of zero"),8,4); add(_("Second half of one"),12,4); break;
            case TMZ_TAG_MANCH_PILOT:
                if (part.family!=TMZ_FAMILY_MANCHESTER || t.length!=6) break;
                add(_("Pilot count"),0,4); add(_("Pilot bits"),4,1); add(_("Pilot pattern"),5,1); break;
            case TMZ_TAG_MANCH_SYNC:
                if (part.family!=TMZ_FAMILY_MANCHESTER || t.length!=2) break;
                add(_("Sync bits"),0,1); add(_("Sync pattern"),1,1); break;
            case TMZ_TAG_MANCH_FLAG:
                if (part.family==TMZ_FAMILY_MANCHESTER && t.length==1) add(_("Flag byte"),0,1);
                break;
            case TMZ_TAG_MANCH_END:
                if (part.family!=TMZ_FAMILY_MANCHESTER || t.length!=2) break;
                add(_("End bits"),0,1); add(_("End pattern"),1,1); break;
        }
    }
}
} // namespace

bool legacySpeedAllowed(int format,int speed) {
    const bool ratio=format==TMZ_FORMAT_NORMAL || format==TMZ_FORMAT_TURBO || format==TMZ_FORMAT_FASTIPL;
    const bool valid=ratio ? speed>=CMTSPEED_1_1 && speed<CMTSPEED_CUSTOM :
        format==TMZ_FORMAT_FSK ? speed>=0 && speed<=6 :
        format==TMZ_FORMAT_SLOW ? speed>=0 && speed<=4 : format==TMZ_FORMAT_DIRECT && speed==0;
    return valid && !(format==TMZ_FORMAT_TURBO &&
        !mzcmt_turbo_speed_is_supported(MZCMT_TURBO_PROFILE_TURBOCOPY_V12X,(en_CMTSPEED)speed));
}

Bytes legacyRecording(const Revision &r,int format,int speed,bool replacePulses,std::string &error,
                      const std::array<int,4> *widths) {
    error.clear();
    if (!r.doc || r.doc->format!=TAPE_TMZ || r.selected>=r.doc->count) {
        error=_("Select a TMZ file block.");
        return {};
    }
    const auto &e=r.doc->entries[r.selected];
    if ((e.id!=0x40 && e.id!=0x41) || e.status!=TAPE_OK || !e.header || !e.body || e.body_size>65535) {
        error=_("Select a complete 40h or 41h program.");
        return {};
    }
    if (widths && (speed!=0 || (format!=TMZ_FORMAT_NORMAL && format!=TMZ_FORMAT_TURBO && format!=TMZ_FORMAT_FASTIPL) ||
        std::any_of(widths->begin(),widths->end(),[](int n){return n<1 || n>65535;}))) {
        error=_("Custom pulses require Normal, Turbo or Fast IPL and four lengths from 1 to 65535.");
        return {};
    }
    if (!widths && !legacySpeedAllowed(format,speed)) {
        error=_("Unsupported recording format or speed.");
        return {};
    }
    const auto *p=r.bytes.data()+e.offset;
    const bool extended=e.id==0x41;
    if (p[5]>=TMZ_MACHINE_COUNT || p[6]>=TMZ_PULSESET_COUNT) {
        error=_("Invalid machine or pulse set.");
        return {};
    }
    if (extended && !replacePulses && std::any_of(p+15,p+23,[](uint8_t c){ return c!=0; })) {
        error=_("Confirm replacement of the custom pulses.");
        return {};
    }
    st_TMZ_MZ_TURBO_DATA params{};
    params.machine=p[5];
    params.pulseset=p[6];
    params.format=(uint8_t)format;
    // Direct rychlost nečte. Pro shodu s tmzedit ponecháme původní bajt.
    params.speed=format==TMZ_FORMAT_DIRECT ? (extended ? p[8] : (uint8_t)CMTSPEED_1_1) : (uint8_t)speed;
    if (widths) {
        params.long_high=(uint16_t)(*widths)[0];
        params.long_low=(uint16_t)(*widths)[1];
        params.short_high=(uint16_t)(*widths)[2];
        params.short_low=(uint16_t)(*widths)[3];
    }
    params.pause_ms=tmz_rd16(p+(extended ? 13 : 7));
    if (extended) {
        params.lgap_length=tmz_rd16(p+9);
        params.sgap_length=tmz_rd16(p+11);
        params.flags=p[23];
    }
    std::memcpy(&params.mzf_header,e.header,sizeof params.mzf_header);
    mzf_header_swap_endianity(&params.mzf_header);
    const bool standard=format==TMZ_FORMAT_NORMAL && speed==CMTSPEED_1_1 &&
                        !params.flags && !params.lgap_length && !params.sgap_length;
    std::unique_ptr<st_TZX_BLOCK,decltype(&tmz_block_free)> out(
        standard ? tmz_block_create_mz_standard((en_TMZ_MACHINE)params.machine,(en_TMZ_PULSESET)params.pulseset,
            params.pause_ms,&params.mzf_header,e.body,(uint16_t)e.body_size) :
            tmz_block_create_mz_turbo(&params,e.body,(uint16_t)e.body_size),tmz_block_free);
    if (!out) { error=_("Cannot create the recording block."); return {}; }
    Bytes data{out->id};
    data.insert(data.end(),out->data,out->data+out->length);
    if (data.size()==e.size && std::equal(data.begin(),data.end(),p)) {
        error=_("No changes.");
        return {};
    }
    return data;
}

std::vector<Parameter> timingFields(const Revision &r) {
    std::vector<Parameter> out;
    if ((r.doc->format != TAPE_TMZ && r.doc->format != TAPE_TZX) || r.selected >= r.doc->count) return {};
    auto &e = r.doc->entries[r.selected];
    if (e.status != TAPE_OK || !e.size) return {};
    auto p = r.bytes.data()+e.offset;
    auto add = [&](std::string name,unsigned offset,unsigned width,unsigned low,unsigned high) {
        if (offset+width > e.size) return;
        auto at = p+offset;
        unsigned value = width == 4 ? tmz_rd32(at) : width == 2 ? tmz_rd16(at) : *at;
        out.push_back({std::move(name),offset,width,value,low,high});
    };
    auto pause = [&](unsigned offset) { add(_("Pause (ms)"),offset,2,0,65535); };
    auto bits = [&](unsigned offset) { add(_("Used bits in last byte"),offset,1,1,8); };
    switch (e.id) {
        case 0x10:
            if (e.size >= 5) pause(1);
            break;
        case 0x11:
            if (e.size < 19) return {};
            add(_("Pilot pulse (T-states)"),1,2,1,65535);
            add(_("Sync 1 (T-states)"),3,2,1,65535);
            add(_("Sync 2 (T-states)"),5,2,1,65535);
            add(_("Zero pulse (T-states)"),7,2,1,65535);
            add(_("One pulse (T-states)"),9,2,1,65535);
            add(_("Pilot count"),11,2,0,65535);
            bits(13);
            pause(14);
            break;
        case 0x13:
            if (e.size < 2 || e.size != 2u+2u*p[1]) return {};
            for (unsigned i=0; i<p[1]; ++i)
                add(std::string(_("Pulse (T-states)"))+" "+std::to_string(i+1),2+i*2,2,1,65535);
            break;
        case 0x14:
            if (e.size < 11) return {};
            add(_("Zero pulse (T-states)"),1,2,1,65535);
            add(_("One pulse (T-states)"),3,2,1,65535);
            bits(5);
            pause(6);
            break;
        case 0x15:
            if (e.size < 9) return {};
            add(_("T-states per sample"),1,2,1,65535);
            pause(3);
            bits(5);
            break;
        case 0x24:
            if (e.size==3) add(_("Loop repetitions"),1,2,1,65535);
            break;
        case 0x2b:
            if (e.size >= 6) add(_("Signal level"),5,1,0,1);
            break;
        case 0x40:
        case 0x41:
        case 0x43:
            if (r.doc->format != TAPE_TMZ || e.size < (e.id == 0x43 ? 11u : e.id == 0x40 ? 139u : 154u)) return {};
            add(_("Machine"),5,1,0,TMZ_MACHINE_COUNT-1);
            if (e.id == 0x43) {
                add(_("CPU clock (Hz)"),6,4,1,UINT32_MAX);
                add(_("ROM version"),10,1,0,255);
                break;
            }
            add(_("Pulse set"),6,1,0,TMZ_PULSESET_COUNT-1);
            if (e.id == 0x40) { pause(7); break; }
            add(_("Long gap (pulses)"),9,2,0,65535);
            add(_("Short gap (pulses)"),11,2,0,65535);
            pause(13);
            if (p[7] <= TMZ_FORMAT_SINCLAIR) {
                add(_("Long high (0.1 us)"),15,2,0,65535);
                add(_("Long low (0.1 us)"),17,2,0,65535);
                add(_("Short high (0.1 us)"),19,2,0,65535);
                add(_("Short low (0.1 us)"),21,2,0,65535);
            }
            break;
    }
    return out;
}

bool sinclairTiming(std::vector<Parameter> &fields,unsigned baud) {
    if (std::find(sinclairRates.begin(),sinclairRates.end(),baud)==sinclairRates.end() || fields.size()!=8)
        return false;
    constexpr unsigned offsets[]={1,3,5,7,9,11,13,14};
    for (unsigned i=0;i<8;++i)
        if (fields[i].offset!=offsets[i] || fields[i].width!=(i==6 ? 1u : 2u)) return false;
    // Zaokrouhlujeme až jednotlivé délky, bez mezikroku se zaokrouhlenou nulou.
    constexpr unsigned nominal[]={2168,667,735,855,1710};
    const uint64_t denominator=3ull*baud*855;
    for (unsigned i=0;i<5;++i)
        fields[i].value=(unsigned)((3500000ull*nominal[i]+denominator/2)/denominator);
    return true;
}

Bytes modifyTiming(const Revision &r,const std::vector<Parameter> &fields,std::string &error) {
    error.clear();
    try {
        auto original = timingFields(r);
        if (original.empty() || original.size() != fields.size()) throw std::runtime_error(_("Select a supported timing block."));
        auto &e = r.doc->entries[r.selected];
        Bytes copy(r.bytes.begin()+e.offset,r.bytes.begin()+e.offset+e.size);
        bool changed = false;
        for (size_t i=0; i<fields.size(); ++i) {
            auto &a = original[i];
            auto &b = fields[i];
            if (a.offset != b.offset || a.width != b.width || b.value < a.low || b.value > a.high)
                throw std::runtime_error(a.name+" ("+std::to_string(a.low)+" - "+std::to_string(a.high)+")");
            if (a.value == b.value) continue;
            for (unsigned j=0; j<a.width; ++j) copy[a.offset+j] = (uint8_t)(b.value>>(8*j));
            changed = true;
        }
        if (!changed) throw std::runtime_error(_("No changes."));
        return copy;
    } catch (const std::exception &e) {
        error = e.what();
        return {};
    }
}

std::vector<TagRow> tagPage(const Bytes &bytes,const TagIndex &index,size_t page) {
    if (page>=index.pages.size() || !index.count || page>(index.count-1)/TagIndex::pageSize) return {};
    const auto start=index.pages[page];
    const auto end=page+1<index.pages.size() ? index.pages[page+1] : index.end;
    if (start>=end || end>index.end || index.end>bytes.size()) return {};
    const auto count=std::min<size_t>(TagIndex::pageSize,index.count-page*TagIndex::pageSize);
    std::vector<TagRow> rows;
    st_TMZ_TLV_ITER it;
    tmz_tlv_iter_init(&it,bytes.data()+start,end-start);
    for (size_t i=0;i<count;++i) {
        st_TMZ_TLV t;
        const auto offset=it.pos;
        if (tmz_tlv_iter_next(&it,&t)!=1) return {};
        rows.push_back({start+offset,it.pos-offset,describeTag(t)});
    }
    if (it.pos!=it.length) return {};
    return rows;
}

Detail detail(const Revision &r,unsigned part,unsigned rate) {
    Detail d;
    try {
        if (r.doc->format != TAPE_TMZ || r.selected >= r.doc->count)
            throw std::runtime_error(_("Select a TMZ file block."));
        auto &e = r.doc->entries[r.selected];
        auto base = r.bytes.data()+e.offset;
        st_TZX_BLOCK block{e.id,e.size-1,const_cast<uint8_t *>(base+1)};
        st_TMZ_MZFILE mf{};
        if (tmz_mzfile_parse(&block,&mf) != TZX_OK) throw std::runtime_error(_("Invalid MZ file block."));
        std::unique_ptr<st_TMZ_MZFILE,decltype(&tmz_mzfile_free)> cleanup(&mf,tmz_mzfile_free);
        if (part >= mf.part_count) throw std::runtime_error(_("Invalid part index."));
        auto &p = mf.parts[part];
        d.role = _(tmz_part_role_name(p.role));
        d.family = _(tmz_family_name(p.family));
        const char *names[]{_("Header"),_("Body"),_("Body slice"),_("Inline data")};
        d.source = p.source < 4 ? names[p.source] : _("Unknown source");
        st_TMZ_TLV_ITER it;
        st_TMZ_TLV t;
        tmz_tlv_iter_init(&it,mf.block_tlv,mf.block_tlv_length);
        while (tmz_tlv_iter_next(&it,&t)==1) {
            indexTag(d.blockIndex,t,r.bytes.data());
            if (d.metadata.size()<512) d.metadata.push_back(describeTag(t));
        }
        parameters(d,p,base,r.bytes.data());
        validate(mf,p,clockFor(r),rate,d);
    } catch (const std::exception &e) {
        d.error = e.what();
    }
    return d;
}

ClockImpact clockImpact(const Revision &r,unsigned block,unsigned part,unsigned hz,unsigned rate,bool inserting) {
    ClockImpact result;
    try {
        if (!r.doc || r.doc->format!=TAPE_TMZ || r.selected>block || block>=r.doc->count || !hz ||
            (!inserting && (r.selected==block || r.doc->entries[r.selected].id!=0x43 ||
                            r.doc->entries[r.selected].status!=TAPE_OK || r.doc->entries[r.selected].size<11)))
            throw std::runtime_error(_("Select a valid clock and a following MZ file block."));
        for (auto i=r.selected+unsigned(!inserting);i<block;++i)
            if (r.doc->entries[i].id==0x43) throw std::runtime_error(_("Outside the selected clock region."));
        const auto &e=r.doc->entries[block];
        if (e.id!=0x46 || e.status!=TAPE_OK || e.size<5)
            throw std::runtime_error(_("Invalid MZ file block."));
        st_TZX_BLOCK raw{e.id,e.size-1,const_cast<uint8_t *>(r.bytes.data()+e.offset+1)};
        st_TMZ_MZFILE mf{};
        if (tmz_mzfile_parse(&raw,&mf)!=TZX_OK) throw std::runtime_error(_("Invalid MZ file block."));
        std::unique_ptr<st_TMZ_MZFILE,decltype(&tmz_mzfile_free)> cleanup(&mf,tmz_mzfile_free);
        if (part>=mf.part_count) throw std::runtime_error(_("Invalid part index."));
        const auto &p=mf.parts[part];
        st_TMZ_TLV_ITER it;
        st_TMZ_TLV tag;
        tmz_tlv_iter_init(&it,p.tlv,p.tlv_length);
        while (tmz_tlv_iter_next(&it,&tag)==1)
            if (tag.tag==TMZ_TAG_TIMEBASE) result.fixed=true;
        const unsigned original=inserting ? clockFor(r) : tmz_rd32(r.bytes.data()+r.doc->entries[r.selected].offset+6);
        validate(mf,p,original ? original : MZCMT_FM_DEFAULT_TIMEBASE,rate,result.before);
        validate(mf,p,hz,rate,result.after);
    } catch (const std::exception &e) {
        result.error=e.what();
    }
    return result;
}

/**
 * @brief Ověří změny na samostatné kopii TLV jedné části a volitelně sestaví nový blok.
 * @param r Platná revize se zvolenou částí 46h, po dobu volání bez souběžných změn.
 * @param part Index části od nuly.
 * @param fields Vypůjčená pole ve stejném pořadí a šířkách jako ve zdroji.
 * @param rate Nominální kontrola pro nulu, jinak frekvence modelu čtečky v Hz.
 * @param[out] output Při úspěchu převezme nový blok. NULL znamená pouze kontrolu.
 * @return Samostatný výsledek čtečky nebo chyba v error. Při chybě se výstup nemění.
 * @throws std::bad_alloc Při nedostatku paměti na uložení popisu chyby.
 */
static Detail preparePart(const Revision &r,unsigned part,const std::vector<Parameter> &fields,
                          unsigned rate,Bytes *output) {
    try {
        auto original=detail(r,part,rate);
        if (!original.error.empty()) return original;
        if (fields.size()!=original.fields.size()) throw std::runtime_error(_("The part has changed."));
        const auto &e=r.doc->entries[r.selected];
        const auto base=r.bytes.data()+e.offset;
        st_TZX_BLOCK block{e.id,e.size-1,const_cast<uint8_t *>(base+1)};
        st_TMZ_MZFILE mf{};
        if (tmz_mzfile_parse(&block,&mf)!=TZX_OK) throw std::runtime_error(_("Invalid MZ file block."));
        std::unique_ptr<st_TMZ_MZFILE,decltype(&tmz_mzfile_free)> cleanup(&mf,tmz_mzfile_free);
        auto &target=mf.parts[part];
        if (!target.tlv_length) throw std::runtime_error(_("No changes."));
        const auto offset=size_t(target.tlv-base);
        Bytes copy(target.tlv,target.tlv+target.tlv_length);
        bool changed=false;
        for (size_t i=0;i<fields.size();++i) {
            const auto &a=original.fields[i];
            const auto &b=fields[i];
            if (a.offset!=b.offset || a.width!=b.width || (a.width==1 && b.value>255) ||
                (a.width==2 && b.value>65535) || a.offset<offset || a.offset-offset+a.width>copy.size())
                throw std::runtime_error(_("Invalid parameter width or value."));
            if (a.value==b.value) continue;
            for (unsigned j=0;j<a.width;++j) copy[a.offset-offset+j]=uint8_t(b.value>>(8*j));
            changed=true;
        }
        if (!changed) throw std::runtime_error(_("No changes."));
        target.tlv=copy.data();
        Detail checked;
        validate(mf,target,clockFor(r),rate,checked);
        if (!output) return checked;
        /* Ruční parametry už nelze obnovit podle původního receptu. */
        Bytes extras;
        st_TMZ_TLV_ITER it;
        st_TMZ_TLV t;
        tmz_tlv_iter_init(&it,mf.block_tlv,mf.block_tlv_length);
        while (it.pos < it.length) {
            unsigned pos = it.pos;
            if (tmz_tlv_iter_next(&it,&t) != 1) throw std::runtime_error(_("Invalid block metadata."));
            if (t.tag != TMZ_TAG_PROFILE_ARGS) extras.insert(extras.end(),it.area+pos,it.area+it.pos);
        }
        mf.profile_id[0] = 0;
        mf.block_tlv = extras.data();
        mf.block_tlv_length = (uint16_t)extras.size();
        en_TZX_ERROR err;
        std::unique_ptr<st_TZX_BLOCK,decltype(&tmz_block_free)> out(tmz_mzfile_create_block(&mf,&err),tmz_block_free);
        if (!out) throw std::runtime_error(_("Cannot preserve all parts of this block."));
        Bytes result{out->id};
        result.insert(result.end(),out->data,out->data+out->length);
        output->swap(result);
        return checked;
    } catch (const std::exception &e) {
        Detail failure;
        failure.error=e.what();
        return failure;
    }
}

Detail previewPart(const Revision &r,unsigned part,const std::vector<Parameter> &fields,unsigned rate) {
    return preparePart(r,part,fields,rate,nullptr);
}

Bytes modifyPart(const Revision &r,unsigned part,const std::vector<Parameter> &fields,std::string &error) {
    Bytes result;
    error=preparePart(r,part,fields,0,&result).error;
    return result;
}

bool readHardware(const Bytes &block,std::vector<HardwareRow> &rows) {
    if (block.size()<2 || block[0]!=0x33 || block.size()!=2u+3u*block[1]) return false;
    std::vector<HardwareRow> result;
    result.reserve(block[1]);
    for (size_t i=2;i<block.size();i+=3) result.push_back({block[i],block[i+1],block[i+2]});
    rows.swap(result);
    return true;
}

Bytes hardwareBlock(const std::vector<HardwareRow> &rows) {
    if (rows.empty() || rows.size()>255) return {};
    Bytes result{0x33,uint8_t(rows.size())};
    result.reserve(2+3*rows.size());
    for (const auto &row:rows) {
        if (row.type>255 || row.id>255 || row.info>255) return {};
        result.insert(result.end(),{uint8_t(row.type),uint8_t(row.id),uint8_t(row.info)});
    }
    return result;
}

bool readArchive(const Bytes &block,Archive &entries) {
    if (block.size() < 4 || block[0] != 0x32 || tmz_rd16(block.data()+1) != block.size()-3) return false;
    Archive data;
    size_t pos = 4;
    for (unsigned i=0; i<block[3]; ++i) {
        if (pos+2 > block.size()) return false;
        unsigned n = block[pos+1];
        if (pos+2+n > block.size()) return false;
        data.emplace_back(block[pos],std::string((const char *)block.data()+pos+2,n));
        pos += 2+n;
    }
    if (pos != block.size()) return false;
    entries.swap(data);
    return true;
}

Bytes archiveBlock(const Archive &entries) {
    if (entries.empty() || entries.size() > 255) return {};
    Bytes out{0x32,0,0,(uint8_t)entries.size()};
    for (auto &entry : entries) {
        if (entry.second.size() > 255 || out.size()+2+entry.second.size() > 65538) return {};
        out.insert(out.end(),{entry.first,(uint8_t)entry.second.size()});
        out.insert(out.end(),entry.second.begin(),entry.second.end());
    }
    tmz_wr16(out.data()+1,(uint16_t)(out.size()-3));
    return out;
}
} // namespace tape

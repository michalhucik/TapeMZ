/**
 * @file revision.cpp
 * @brief Bezpečné přesuny, kontrola hranic, výměna voleb 28h a vratné změny včetně dat 35h.
 */
#include "revision.hpp"
#include "flow.hpp"
#include "session.hpp"
#include "libs/mzf/mzf_tools.h"
#include "libs/sharpmz_ascii/sharpmz_ascii.h"
#include "libs/tmz/tmz.h"
#include "libs/tmz/tmz_mzfile.h"
#include "libs/tmz/tmz_mzt.h"
#include "libs/tmz/tmz_tlv.h"
#include <algorithm>
#include <cstring>
#include <functional>
#include <numeric>
#include <stdexcept>
#include <libintl.h>

/** @brief Přeloží uživatelskou zprávu, argument se vyhodnotí jednou. */
#define _(s) gettext(s)

namespace tape {
namespace {

/**
 * @brief Načte dvoubajtovou hodnotu v pořadí od nejnižšího bajtu.
 * @param p Alespoň dva čitelné bajty.
 * @return Hodnota v pořadí hostitele, bez chyb.
 */
unsigned word(const uint8_t *p) { return p[0]+256u*p[1]; }

/**
 * @brief Uloží dolních 16 bitů v pořadí od nejnižšího bajtu.
 * @param p Alespoň dva zapisovatelné bajty.
 * @param n Hodnota pole. Nemůže selhat.
 */
void writeWord(uint8_t *p, unsigned n) { p[0] = (uint8_t)n; p[1] = (uint8_t)(n>>8); }

/**
 * @brief Zkontroluje předpoklad rozpracované transakce.
 * @param valid Pravdivost předpokladu.
 * @param message Popis odmítnutí, vypůjčený do návratu.
 * @throws std::runtime_error Při nesplnění předpokladu.
 */
void require(bool valid, const char *message) {
    if (!valid) throw std::runtime_error(message);
}

/**
 * @brief Znovu indexuje snímek před zveřejněním.
 * @param bytes Vlastník dat, přežije vrácený index.
 * @param format Požadovaný typ souboru.
 * @param allowXor Při opravě nebo návratu historie tolerovat chybný XOR samostatného TAP.
 * @return Ověřený index bez neúplných záznamů.
 * @throws std::runtime_error Při neplatném formátu, velikosti nebo struktuře.
 */
Index checked(const Bytes &bytes, TapeFormat format,bool allowXor=false) {
    require(!bytes.empty() && bytes.size() <= 128u*1024*1024,_("Tape must contain 1 byte to 128 MiB."));
    Index index(tape_document_open(bytes.data(),(uint32_t)bytes.size(),format),tape_document_free);
    require(index && index->format == format,_("Cannot rebuild the tape index."));
    for (unsigned i=0; i<index->count; ++i)
        require(index->entries[i].status == TAPE_OK || (allowXor && format==TAPE_TAP && index->entries[i].status==TAPE_XOR),_("The tape contains an incomplete or invalid entry."));
    return index;
}

/**
 * @brief Určí vlastníka skupiny, smyčky a časové základny pro každou pozici.
 * @param d Úplný index kontejneru.
 * @param ids Původní čísla položek, u nových čísla vyšší než původní rozsah.
 * @return Vnější kontext každé položky, kořen má hodnotu -1.
 * @throws std::runtime_error Nespárovaná nebo chybně vnořená značka.
 */
std::vector<std::pair<int,int>> scopes(const TapeDocument &d, const std::vector<unsigned> &ids) {
    std::vector<std::pair<int,int>> result, stack;
    int clock = -1;
    for (unsigned i=0; i<d.count; ++i) {
        auto id = d.entries[i].id;
        result.emplace_back(stack.empty() ? -1 : stack.back().first,clock);
        if (id == 0x43) clock = (int)ids[i];
        if (id == 0x21 || id == 0x24) stack.emplace_back((int)ids[i],id+1);
        if (id == 0x22 || id == 0x25) {
            require(!stack.empty() && stack.back().second == id,_("Mismatched group or loop."));
            stack.pop_back();
        }
    }
    require(stack.empty(),_("Unclosed group or loop."));
    return result;
}

/**
 * @brief Přepočítá všechny relativní cíle Jump, Call Sequence a Select.
 * @param p Zapisovatelná kopie celého bloku včetně ID.
 * @param size Délka bloku v bajtech.
 * @param old Původní index zdroje odkazu.
 * @param now Nový index zdroje odkazu.
 * @param map Nové pozice původních bloků, záporné pro smazané.
 * @throws std::runtime_error Neexistující cíl, neplatná délka nebo překročení dosahu.
 */
void relocate(uint8_t *p, unsigned size, unsigned old, unsigned now, const std::vector<int> &map) {
    if (*p != 0x23 && *p != 0x26 && *p != 0x28) return;
    const char *invalid = _("Invalid control block.");
    require(size >= (*p == 0x28 ? 4u : 3u),invalid);
    unsigned count = *p == 0x23 ? 1 : *p == 0x26 ? word(p+1) : p[3];
    size_t pos = *p == 0x23 ? 1 : *p == 0x26 ? 3 : 4;
    for (unsigned j=0; j<count; ++j) {
        require(pos+2 <= size,invalid);
        int target = (int)old+(int16_t)word(p+pos);
        require(target >= 0 && (size_t)target < map.size() && map[target] >= 0,
                _("A jump, call or selection would lose its target."));
        int delta = map[target]-(int)now;
        require(delta >= -32768 && delta <= 32767 && delta != 0,_("Invalid relative target or distance."));
        writeWord(p+pos,(unsigned)delta);
        pos += 2;
        if (*p == 0x28) {
            require(pos < size,invalid);
            pos += 1+p[pos];
        }
    }
    require(pos == size,invalid);
}

/**
 * @brief Ověří, že skupiny, smyčky a relativní cíle zůstanou uvnitř úseku.
 * @param data Vlastní kopie souboru s indexem d. Přepočet používá identitu pozic.
 * @param d Strukturálně platný index TMZ nebo TZX.
 * @throws std::runtime_error Při otevřené struktuře nebo neplatném cíli.
 * @post Platná relativní pole zůstávají bitově shodná.
 */
void independent(Bytes &data,const TapeDocument &d) {
    std::vector<unsigned> ids(d.count);
    std::iota(ids.begin(),ids.end(),0u);
    scopes(d,ids);
    std::vector<int> positions(ids.begin(),ids.end());
    bool call = false, ret = false;
    for (unsigned i=0; i<d.count; ++i) {
        auto &e = d.entries[i];
        relocate(data.data()+e.offset,e.size,i,i,positions);
        call |= e.id == 0x26;
        ret |= e.id == 0x27;
    }
    require(call == ret,_("Keep calls and returns on the same side."));
}

/**
 * @brief Zabrání samostatné manipulaci s hranicemi a řídicími bloky.
 * @param id ID bloku TZX nebo TMZ.
 * @return true pro chráněný blok. Nemůže selhat.
 */
bool control(unsigned id) { return (id >= 0x21 && id <= 0x28) || id == 0x43; }

/**
 * @brief Spočítá délku uzavřeného úseku včetně první a poslední značky.
 * @param doc Stabilní index TZX nebo TMZ.
 * @param row Pozice první značky při čtení vpřed, poslední při čtení vzad.
 * @param forward Směr hledání párové značky.
 * @return Počet položek po vyrovnání vnoření, nula při chybném začátku či chybějícím konci.
 * @pre Index nesmí být během hledání změněn. Správnost typů ověřuje scopes().
 */
unsigned extent(const TapeDocument &doc,unsigned row,bool forward) {
    unsigned depth=0;
    for (unsigned n=1;row<doc.count;++n) {
        const auto id=doc.entries[row].id;
        const bool start=id==0x21 || id==0x24;
        const bool end=id==0x22 || id==0x25;
        if (forward ? start : end) ++depth;
        else if (!depth) return 0;
        else if ((forward ? end : start) && !--depth) return n;
        if (!forward && !row) break;
        row=forward ? row+1 : row-1;
    }
    return 0;
}

/**
 * @brief Přemístí souvislý rozsah bez změny pořadí jeho prvků.
 * @tparam T Číslo původní pozice nebo identita záznamu.
 * @param[in,out] order Vlastněné pořadí, jeho délka se nemění.
 * @param from Původní začátek.
 * @param to Výsledný začátek.
 * @param span Počet přesouvaných prvků.
 * @pre Oba rozsahy se vejdou do pole. Volající má výhradní přístup.
 * @post Inverzní přesun se stejnou délkou obnoví původní pořadí.
 */
template<typename T>
void moveUnit(std::vector<T> &order,unsigned from,unsigned to,unsigned span) {
    auto first=order.begin();
    if (to<from) std::rotate(first+to,first+from,first+from+span);
    else std::rotate(first+from,first+from+span,first+to+span);
}

} // namespace

BitPayload bitPayload(const TapeDocument &doc,const Bytes &bytes,unsigned row) noexcept {
    if ((doc.format!=TAPE_TZX && doc.format!=TAPE_TMZ) || row>=doc.count) return {};
    const auto &e=doc.entries[row];
    const unsigned header=e.id==0x11 ? 19 : e.id==0x14 ? 11 : e.id==0x15 ? 9 : e.id==0x35 ? 21 : 0;
    if (!header || e.status!=TAPE_OK || e.size<=header || e.offset>bytes.size() ||
        e.size>bytes.size()-e.offset) return {};
    const auto p=bytes.data()+e.offset;
    if (e.id==0x35) {
        if (doc.format==TAPE_TZX && (bytes[8]!=1 || !bytes[9])) return {};
        if (*p!=e.id || tmz_rd32(p+17)!=e.size-header) return {};
        return {e.offset+header,e.size-header,8};
    }
    const unsigned used=p[e.id==0x11 ? 13 : 5];
    const unsigned size=word(p+header-3)+(unsigned(p[header-1])<<16);
    if (*p!=e.id || used<1 || used>8 || size!=e.size-header) return {};
    return {e.offset+header,size,used};
}

Bytes zxData(TapeFormat format,const Bytes &data,unsigned flag,unsigned pause,
             const std::string &name,unsigned address) {
    const bool tap=format==TAPE_TAP;
    if ((!tap && format!=TAPE_TZX && format!=TAPE_TMZ) || (!tap && pause>65535) ||
        data.empty() || data.size()>65533 || flag>255) return {};
    Bytes result;
    auto putWord=[&](unsigned value) {
        result.push_back(uint8_t(value));
        result.push_back(uint8_t(value>>8));
    };
    auto begin=[&](unsigned length,unsigned marker) {
        if (!tap) {
            result.push_back(0x10);
            putWord(pause);
        }
        putWord(length+2);
        result.push_back(uint8_t(marker));
    };
    if (!name.empty()) {
        if (flag!=255 || name.size()>10 || address>65536-data.size() ||
            !std::all_of(name.begin(),name.end(),[](unsigned char c){ return c>=32 && c<127; })) return {};
        begin(17,0);
        result.push_back(3);
        result.insert(result.end(),name.begin(),name.end());
        result.insert(result.end(),10-name.size(),' ');
        putWord(unsigned(data.size()));
        putWord(address);
        putWord(0x8000);
        result.push_back(std::accumulate(result.end()-17,result.end(),uint8_t(0),std::bit_xor<uint8_t>()));
    }
    begin(unsigned(data.size()),flag);
    result.insert(result.end(),data.begin(),data.end());
    result.push_back(std::accumulate(data.begin(),data.end(),uint8_t(flag),std::bit_xor<uint8_t>()));
    return result;
}

ZxRecord zxRecord(const TapeDocument &doc,const Bytes &bytes,unsigned i) {
    if (i>=doc.count) return {};
    auto &e=doc.entries[i];
    bool tap=doc.format==TAPE_TAP;
    if (!tap && ((doc.format!=TAPE_TZX && doc.format!=TAPE_TMZ) || e.id!=0x10)) return {};
    unsigned prefix=tap ? 2 : 5;
    if ((e.status!=TAPE_OK && e.status!=TAPE_XOR) || e.size<prefix+2 || e.offset>bytes.size() ||
        e.size>bytes.size()-e.offset) return {};
    const uint8_t *p=bytes.data()+e.offset+prefix;
    if (word(p-2)!=e.size-prefix) return {};
    ZxRecord result;
    result.valid=true;
    result.flag=*p;
    result.offset=e.offset+prefix+1;
    result.size=e.size-prefix-2;
    result.stored=p[1+result.size];
    for (unsigned j=0; j<=result.size; ++j) result.expected^=p[j];
    if (p[0]==0 && result.size==17 && p[1]<4) {
        result.header=true;
        result.type=p[1];
        for (unsigned j=2; j<12; ++j) result.name+=p[j]>=32 && p[j]<127 ? (char)p[j] : '.';
        result.length=word(p+12);
        result.first=word(p+14);
        result.second=word(p+16);
    }
    return result;
}

std::string zxName(const TapeDocument &doc,const Bytes &bytes,unsigned i) {
    if (i>=doc.count || doc.entries[i].size!=(doc.format==TAPE_TAP ? 21u : 24u)) return {};
    auto name=zxRecord(doc,bytes,i).name;
    name.erase(name.find_last_not_of(' ')+1);
    return name;
}

unsigned validatePart(Bytes &data,TapeFormat format) {
    require(format==TAPE_TMZ || format==TAPE_TZX,_("Expected a TMZ or TZX tape."));
    auto index=checked(data,format);
    independent(data,*index);
    return index->count;
}

unsigned balancedCut(Bytes &data,TapeFormat format,Progress &progress) {
    const auto unavailable=_("No automatic split found. Select the start of side B manually.");
    require(!progress.cancel,_("Cancelled."));
    auto doc=checked(data,format);
    const bool mz=format==TAPE_MZF, zx=format==TAPE_TAP;
    const unsigned n=doc->count;
    require(n>1 && (mz || zx || format==TAPE_TZX || format==TAPE_TMZ),unavailable);
    // U složitějšího toku, smyček a skupin nelze odvodit délku stran odečtem.
    unsigned firstProgram=n,lastProgram=0;
    if (!mz && !zx) for (unsigned i=0;i<n;++i) {
        const auto id=doc->entries[i].id;
        if (id!=0x20 && id!=0x43) {
            firstProgram=std::min(firstProgram,i);
            lastProgram=i;
        }
        require(id==0x10 || id==0x20 || (format==TAPE_TMZ &&
                (id==0x40 || id==0x41 || id==0x43 || id==0x46)),unavailable);
    }
    Options options{Target::Duration};
    auto total=convert(*doc,data,options,progress);
    if (!total.error.empty()) throw std::runtime_error(total.error);
    // Samostatné MZF měří editor nominálním profilem místo UniCMT.
    auto single=[&](unsigned i) {
        Options one{Target::Duration};
        one.single=int(i);
        one.profile="ROM-800-NOMINAL";
        auto time=convert(*doc,data,one,progress);
        if (!time.error.empty()) throw std::runtime_error(time.error);
        return time.frames;
    };
    const uint16_t standard[4]=TMZ_MZT_CMTSPEED_PULSES_1X;
    unsigned best=0;
    uint64_t shortest=UINT64_MAX;
    size_t cursor=0;
    unsigned elapsed=0;
    for (unsigned i=1;i<n;++i) {
        require(!progress.cancel,_("Cancelled."));
        while (cursor<total.route.size() && total.route[cursor].index<i)
            elapsed=total.route[cursor++].end;
        if (!elapsed || elapsed>=total.frames) continue;
        auto &left=doc->entries[i-1];
        auto &right=doc->entries[i];
        if (mz) {
            // Po střihu by první nastavení rychlosti nemělo účinek.
            if (left.speed || right.speed || std::memcmp(right.pulses,standard,sizeof standard)) continue;
        } else if (zx) {
            if (left.id==0 && left.size==21 && right.id==255) continue;
        } else {
            if (i<=firstProgram || i>lastProgram || right.id==0x20 || left.id==0x43) continue;
            if (left.id==0x10 && left.size==24 && right.id==0x10 && right.size>5 &&
                !data[left.offset+5] && data[right.offset+5]==255) continue;
        }
        const auto a=mz && i==1 ? single(0) : elapsed;
        const auto b=mz && i==n-1 ? single(i) : total.frames-elapsed;
        const auto longer=std::max(a,b);
        if (longer<shortest) {
            shortest=longer;
            best=i;
        }
    }
    require(best!=0,unavailable);
    return best;
}

Sides split(const Revision &r,unsigned cut) {
    try {
        auto &d = *r.doc;
        bool blocks = d.format == TAPE_TMZ || d.format == TAPE_TZX;
        require(blocks || d.format == TAPE_MZF || d.format == TAPE_TAP,_("Read-only format."));
        require(cut > 0 && cut < d.count,_("Both sides need at least one entry."));
        auto &left = d.entries[cut-1];
        auto &right = d.entries[cut];
        if (d.format == TAPE_MZF)
            require(!left.speed,_("Do not separate a CMTSPEED header from its program."));
        if (d.format == TAPE_TAP)
            require(!(left.id == 0 && left.size == 21 && right.id == 255),_("Keep the ZX header and data together."));
        if (blocks && left.id == 0x10 && left.size == 24 && right.id == 0x10 && right.size > 5)
            require(r.bytes[left.offset+5] != 0 || r.bytes[right.offset+5] != 255,_("Keep the ZX header and data together."));
        Sides result;
        result.originsA.reserve(cut);
        result.originsB.reserve(d.count-cut+1);
        for (unsigned i=0;i<cut;++i) result.originsA.push_back(r.origin(i));
        result.a.assign(r.bytes.begin(),r.bytes.begin()+right.offset);
        if (blocks) result.b.assign(r.bytes.begin(),r.bytes.begin()+10);
        if (d.format == TAPE_TMZ && right.id != 0x43) {
            for (unsigned i=cut; i>0; --i) {
                auto &e = d.entries[i-1];
                if (e.id != 0x43) continue;
                result.b.insert(result.b.end(),r.bytes.begin()+e.offset,r.bytes.begin()+e.offset+e.size);
                result.originsB.push_back(r.origin(i-1));
                result.clock = true;
                break;
            }
        }
        for (unsigned i=cut;i<d.count;++i) result.originsB.push_back(r.origin(i));
        result.b.insert(result.b.end(),r.bytes.begin()+right.offset,r.bytes.end());
        auto a = checked(result.a,d.format);
        auto b = checked(result.b,d.format);
        require(a->count == cut && b->count == d.count-cut+result.clock,_("Unexpected record boundaries."));
        if (blocks) {
            independent(result.a,*a);
            independent(result.b,*b);
            /* Odkaz na duplikovaný takt nesmí zamaskovat skok přes řez. */
            if (result.clock) {
                std::vector<int> positions(b->count,-1);
                std::iota(positions.begin()+1,positions.end(),1);
                for (unsigned j=1; j<b->count; ++j) {
                    auto &e = b->entries[j];
                    relocate(result.b.data()+e.offset,e.size,j,j,positions);
                }
            }
        } else if (d.format == TAPE_MZF) {
            for (unsigned i=0; i<b->count; ++i) {
                auto &e = b->entries[i];
                require(e.speed || !std::memcmp(e.pulses,d.entries[cut+i].pulses,sizeof e.pulses),
                        _("Side B would lose its UniCMT speed. Convert to TMZ before splitting."));
            }
        }
        return result;
    } catch (const std::exception &e) {
        return {{},{},false,e.what(),{}, {}};
    }
}

Bytes measuredProgram(const TapeEntry &entry,bool onlyEnd) {
    if (!entry.header || !entry.body || entry.speed || !entry.body_size || entry.body_size > 65535) return {};
    if (entry.status != TAPE_END_ADDRESS && (onlyEnd || (entry.status != TAPE_SHORT && entry.status != TAPE_SIZE)))
        return {};
    if (entry.header[0] == 1 && word(entry.header+20)+entry.body_size > 65536) return {};
    Bytes copy(entry.header,entry.header+128);
    writeWord(copy.data()+18,entry.body_size);
    copy.insert(copy.end(),entry.body,entry.body+entry.body_size);
    return copy;
}

Bytes sharpText(const std::string &text,bool jp,unsigned limit,std::string &error) {
    error.clear();
    auto charset = jp ? SHARPMZ_CHARSET_JP : SHARPMZ_CHARSET_EU;
    Bytes result;
    for (size_t pos=0; pos<text.size();) {
        if (result.size() == limit) {
            error = std::string(_("Maximum field length in bytes: "))+std::to_string(limit);
            return {};
        }
        unsigned char lead = text[pos];
        size_t n = lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
        char unit[5]{};
        if (pos+n <= text.size()) std::memcpy(unit,text.data()+pos,n);
        int code = lead >= 32 && lead != 127 && *unit ? sharpmz_from_utf8(unit,charset) : -1;
        if (code < 0 || code == 13 || text.compare(pos,n,sharpmz_to_utf8((uint8_t)code,charset)) != 0) {
            error = std::string(_("Cannot represent character at position "))+std::to_string(result.size()+1);
            return {};
        }
        result.push_back((uint8_t)code);
        pos += n;
    }
    return result;
}

Bytes nameField(const uint8_t *original,const Bytes &encoded,bool &risk) {
    risk=false;
    constexpr uint8_t end=MZF_FNAME_TERMINATOR;
    if (encoded.size()>MZF_FILE_NAME_LENGTH ||
        std::find(encoded.begin(),encoded.end(),end)!=encoded.end()) return {};
    Bytes result(MZF_FNAME_FULL_LENGTH,end);
    if (original) {
        std::copy_n(original,result.size(),result.begin());
        auto stop=std::find(result.begin(),result.end(),end);
        risk=stop==result.end();
        if (!risk) {
            for (size_t i=(size_t)(stop-result.begin())+1;i<=encoded.size();++i) {
                if (result[i]!=end && (i==encoded.size() || result[i]!=encoded[i])) risk=true;
            }
        }
    }
    std::copy(encoded.begin(),encoded.end(),result.begin());
    result[encoded.size()]=end;
    return result;
}

Bytes program(const TapeEntry *original, const char *name, unsigned type, unsigned start,
              unsigned exec, const Bytes *data) {
    if ((!original && (!data || !name)) || (original && !tape_entry_mzf(original,nullptr,0)) ||
        type > 255 || start > 65535 || exec > 65535) return {};
    size_t n = data ? data->size() : original->body_size;
    if (n > 65535 || (type == 1 && start+n > 65536 && (data || !original ||
        start != word(original->header+20) || original->header[0] != type))) return {};
    Bytes out(128+n);
    if (original) std::copy_n(original->header,128,out.begin());
    if (name) {
        if (std::strlen(name) > 16) return {};
        for (auto c = name; *c; ++c) if (*c < 32 || *c > 126) return {};
        st_MZF_HEADER h{};
        mzf_tools_set_fname(&h,name);
        size_t count=original ? std::strlen(name)+1 : MZF_FNAME_FULL_LENGTH;
        std::memcpy(out.data()+1,&h.fname,count);
    }
    out[0] = (uint8_t)type;
    writeWord(out.data()+18,(unsigned)n);
    writeWord(out.data()+20,start);
    writeWord(out.data()+22,exec);
    if (n) std::copy_n(data ? data->data() : original->body,n,out.data()+128);
    return out;
}

ByteLock EntryBytes::lock(size_t at) const noexcept {
    if (!holds(at)) return ByteLock::Structure;
    if (at>=offset && at-offset<size) return ByteLock::None;
    if (!size) return ByteLock::Block;
    if (checksum && at==checksum) return recalculate ? ByteLock::Checksum : ByteLock::WrongChecksum;
    return ByteLock::Header;
}

std::optional<EntryBytes> entryBytes(const TapeDocument &doc,const Bytes &bytes,size_t at) {
    const auto last=doc.entries+doc.count;
    const auto next=std::upper_bound(doc.entries,last,at,[](size_t pos,const TapeEntry &e) { return pos<e.offset; });
    if (next==doc.entries) return {};
    const auto &e=next[-1];
    EntryBytes part;
    part.row=unsigned(next-doc.entries-1);
    part.begin=e.offset;
    part.end=size_t(e.offset)+e.size;
    if (!part.holds(at)) return {};
    const auto zx=zxRecord(doc,bytes,part.row);
    const auto bits=bitPayload(doc,bytes,part.row);
    const bool mz=doc.format==TAPE_MZF || (doc.format==TAPE_TMZ && (e.id==0x40 || e.id==0x41 || e.id==0x46));
    if (zx.valid) {
        part.offset=zx.offset;
        part.size=zx.size;
        part.checksum=size_t(zx.offset)+zx.size;
        part.expected=uint8_t(zx.expected);
        part.recalculate=doc.format==TAPE_TAP || zx.stored==zx.expected;
    } else if (bits.size) {
        part.offset=bits.offset;
        part.size=bits.size;
        part.fixed=uint8_t((1u<<(8-bits.used))-1);
    } else if (mz && e.status==TAPE_OK && e.header && e.body && !e.chunks && !e.speed) {
        part.offset=size_t(e.body-bytes.data());
        part.size=e.body_size;
    }
    return part;
}

const char *byteLockText(ByteLock lock) {
    switch (lock) {
    case ByteLock::None: return "";
    case ByteLock::Structure: return _("This byte belongs to the file structure and cannot be edited.");
    case ByteLock::Header: return _("Headers and block parameters are changed in Edit.");
    case ByteLock::Checksum: return _("The checksum is recalculated when the changes are written.");
    case ByteLock::WrongChecksum: return _("This checksum does not match the data. Correct it in Edit.");
    case ByteLock::Block: return _("The bytes of this entry cannot be edited.");
    }
    return "";
}

bool Revision::patchBytes(const std::map<size_t,uint8_t> &values) {
    problem.clear();
    try {
        require(doc!=nullptr,_("Select an entry first."));
        Bytes next=bytes;
        std::vector<unsigned> rows;
        std::optional<EntryBytes> part;
        for (const auto &[at,value]:values) {
            if (!part || !part->holds(at)) {
                part=at<bytes.size() ? entryBytes(*doc,bytes,at) : std::nullopt;
                require(part.has_value(),byteLockText(ByteLock::Structure));
                if (part->recalculate) next[part->checksum]=part->expected;
                rows.push_back(part->row);
            }
            const auto lock=part->lock(at);
            require(lock==ByteLock::None,byteLockText(lock));
            require(part->accepts(at,bytes[at],value),_("Keep the unused low bits of the last byte unchanged."));
            next[at]=value;
            if (part->recalculate) next[part->checksum]^=uint8_t(bytes[at]^value);
        }
        require(std::any_of(values.begin(),values.end(),[&](const auto &item) { return bytes[item.first]!=item.second; }),
                _("No changes."));
        auto index=checked(next,doc->format,doc->format==TAPE_TAP);
        require(index->count==doc->count && std::all_of(rows.begin(),rows.end(),[&](unsigned row) {
            return index->entries[row].status==TAPE_OK;
        }),_("Unexpected record boundaries."));
        commitChange(std::move(next),std::move(index),selected);
        return true;
    } catch (const std::exception &e) {
        problem=e.what();
        return false;
    }
}

bool Revision::patchByte(unsigned offset,unsigned value,bool updateXor) {
    problem.clear();
    try {
        require(doc && selected<doc->count,_("Select an entry first."));
        const auto &e=doc->entries[selected];
        auto zx=zxRecord(*doc,bytes,selected);
        bool tap=doc->format==TAPE_TAP;
        bool mz=doc->format==TAPE_MZF || (doc->format==TAPE_TMZ &&
                (e.id==0x40 || e.id==0x41 || e.id==0x46));
        const auto bits=bitPayload(*doc,bytes,selected);
        require(zx.valid || bits.size || (mz && e.status==TAPE_OK && e.header && e.body && !e.chunks && !e.speed),
                _("Select a complete program or ZX block."));
        require((!tap || updateXor) && (!updateXor || zx.valid),_("Check the ZX checksum option."));
        size_t start=zx.valid ? zx.offset : bits.size ? bits.offset : (size_t)(e.body-bytes.data());
        size_t length=zx.valid ? zx.size : bits.size ? bits.size : e.body_size;
        require(offset<length && start<=bytes.size() && length<=bytes.size()-start && value<256,
                _("Invalid byte offset or value."));
        size_t at=start+offset;
        require(!bits.size || bits.accepts(offset,bytes[at],value),_("Keep the unused low bits of the last byte unchanged."));
        require(bytes[at]!=value,_("No changes."));
        Bytes next=bytes;
        next[at]=(uint8_t)value;
        if (updateXor) next[start+length]=(uint8_t)(zx.expected^bytes[at]^value);
        auto index=checked(next,doc->format,tap);
        require(index->count==doc->count && index->entries[selected].status==TAPE_OK,
                _("Unexpected record boundaries."));
        commitChange(std::move(next),std::move(index),selected);
        return true;
    } catch (const std::exception &e) {
        problem=e.what();
        return false;
    }
}

Bytes Slice::read(const Bytes &data) const {
    if (!valid() || data.size()!=source->length || data.size()>128u*1024*1024 ||
        source->digest.empty() || fingerprint(data)!=source->digest) return {};
    return Bytes(data.begin()+offset,data.begin()+offset+size);
}

bool Revision::bindSource(const std::string &path,const std::string &digest) {
    if (!doc || initial || !ids.empty() || serial!=1 || digest.size()!=64 ||
        digest.find_first_not_of("0123456789abcdef")!=std::string::npos) return false;
    initial=std::make_shared<const Source>(Source{path,digest,bytes.size()});
    return true;
}

bool Revision::bindOrigins(const std::vector<Slice> &sources) {
    if (!doc || initial || !ids.empty() || serial!=1 || sources.empty() || sources.size()!=doc->count)
        return false;
    std::vector<Identity> rows;
    rows.reserve(sources.size());
    for (const auto &slice:sources) {
        if (slice.source ? !slice.valid() : slice.offset || slice.size) return false;
        rows.push_back({rows.size()+1,slice});
    }
    ids.swap(rows);
    return true;
}

Slice Revision::origin(unsigned row) const noexcept {
    if (!doc || row>=doc->count) return {};
    if (!ids.empty()) return ids[row].origin;
    if (!initial) return {};
    const auto &e=doc->entries[row];
    return {initial,e.offset,e.size};
}

unsigned Revision::moveSpan() const {
    if (!doc || (doc->format!=TAPE_TZX && doc->format!=TAPE_TMZ)) return 0;
    return extent(*doc,selected,true);
}

/** @brief Sestaví permutaci původních řádků po přesunu výběru v pořadí pásky.
 * @param n Počet řádků v obou revizích.
 * @param moved Zapůjčené platné původní pozice, vzestupně bez opakování.
 * @param row Výsledný začátek přesunutých položek od nuly, nejvýše n minus velikost výběru.
 * @return Vlastní mapa z nové pozice na původní, vstup zůstává beze změny.
 * @throws std::bad_alloc Při nedostatku paměti. */
static std::vector<unsigned> reordered(unsigned n,const std::vector<unsigned> &moved,unsigned row) {
    std::vector<unsigned> order;
    order.reserve(n);
    auto next=moved.begin();
    for (unsigned i=0;i<n;++i) {
        if (next!=moved.end() && *next==i) ++next;
        else order.push_back(i);
    }
    order.insert(order.begin()+row,moved.begin(),moved.end());
    return order;
}

bool Revision::edit(Action action,const Bytes &payload,const std::vector<Slice> &sources) {
    return transact(action,payload,sources,{},action==Action::Insert && selected<doc->count ? selected+1 : 0);
}

bool Revision::insertAt(unsigned boundary,const Bytes &payload,const std::vector<Slice> &sources) {
    auto kind=boundary==doc->count ? Action::Append : boundary ? Action::Insert : Action::Prepend;
    return transact(kind,payload,sources,{},boundary);
}

bool Revision::moveRows(const std::vector<unsigned> &rows,unsigned boundary) {
    return transact(Action::Reorder,{},{},rows,boundary);
}

bool Revision::removeRows(const std::vector<unsigned> &rows) {
    if (rows.empty()) {
        problem=_("Invalid selection or destination.");
        return false;
    }
    return transact(Action::Remove,{},{},rows,0);
}

bool Revision::removable(const std::vector<unsigned> &rows) {
    if (rows.empty()) {
        problem=_("Invalid selection or destination.");
        return false;
    }
    return transact(Action::Remove,{},{},rows,0,true);
}

std::string Revision::renameBlocker() const {
    if (!doc || selected>=doc->count || (doc->format!=TAPE_MZF && doc->format!=TAPE_TMZ) ||
        !tape_entry_mzf(&doc->entries[selected],nullptr,0)) return _("Select a complete program.");
    const auto &e=doc->entries[selected];
    if (doc->format==TAPE_MZF || e.id!=TMZ_BLOCK_ID_MZ_FILE) return {};
    st_TZX_BLOCK block{};
    block.id=e.id;
    block.length=e.size-1;
    // Parser data jen čte, typ bez const vyžaduje jeho rozhraní.
    block.data=const_cast<uint8_t *>(bytes.data())+e.offset+1;
    st_TMZ_MZFILE file;
    if (tmz_mzfile_parse(&block,&file)!=TZX_OK) return _("Select a complete program.");
    const char *why=nullptr;
    for (unsigned i=0;!why && i<file.part_count;++i) {
        const auto &part=file.parts[i];
        if (part.source==TMZ_SOURCE_INLINE)
            why=_("This block also holds a loader with its own copy of the name. Rename the MZF program and convert it again.");
        else if (part.source==TMZ_SOURCE_MZF_HEADER) {
            st_TMZ_TLV_ITER it;
            st_TMZ_TLV item;
            tmz_tlv_iter_init(&it,part.tlv,part.tlv_length);
            while (tmz_tlv_iter_next(&it,&item)==1)
                if ((item.tag==TMZ_TAG_FM_CHECKSUM || item.tag==TMZ_TAG_MANCH_CHECKSUM) && item.length>1)
                    why=_("This block stores the recorded checksum of its header. A new name would not match it.");
        }
    }
    tmz_mzfile_free(&file);
    return why ? why : std::string();
}

bool Revision::rename(const Bytes &field) {
    problem=renameBlocker();
    if (!problem.empty()) return false;
    if (field.size()!=MZF_FNAME_FULL_LENGTH || std::find(field.begin(),field.end(),MZF_FNAME_TERMINATOR)==field.end()) {
        problem=_("Invalid MZF name.");
        return false;
    }
    const auto &e=doc->entries[selected];
    const size_t at=size_t(e.header-bytes.data())+1-e.offset;
    Bytes record(bytes.begin()+e.offset,bytes.begin()+e.offset+e.size);
    std::copy(field.begin(),field.end(),record.begin()+at);
    return transact(Action::Replace,record,{},{},0);
}

bool Revision::wrap(unsigned last,const Bytes &opening) {
    problem.clear();
    try {
        require(doc && (doc->format==TAPE_TMZ || doc->format==TAPE_TZX),_("Read-only format."));
        const unsigned n=doc->count;
        require(selected<=last && last<n,_("Invalid selection or destination."));
        const bool group=opening.size()>=3 && opening[0]==0x21 && opening.size()==2u+opening[1] &&
            std::all_of(opening.begin()+2,opening.end(),[](uint8_t c){ return c>=32 && c<=126; });
        require(group || (opening.size()==3 && opening[0]==0x24 && word(opening.data()+1)),
                _("Check the duration, count and ASCII text."));
        insertControl(last,opening,group ? 0x22 : 0x25);
        return true;
    } catch (const std::exception &e) {
        problem=e.what();
        return false;
    }
}

void Revision::insertControl(unsigned last,const Bytes &opening,uint8_t closing) {
    const unsigned n=doc->count;
    require(bytes.size()+opening.size()+(closing!=0)<=128u*1024*1024,_("Tape exceeds 128 MiB."));
    std::vector<unsigned> idsBefore(n);
    std::iota(idsBefore.begin(),idsBefore.end(),0u);
    auto context=scopes(*doc,idsBefore);
    if (closing) require(context[selected].first==(last+1<n ? context[last+1].first : -1),
            _("This move would cross a group, loop or clock boundary."));
    std::vector<int> positions(n);
    for (unsigned i=0;i<n;++i) positions[i]=int(i+(i>=selected)+(closing && i>last));
    Revision next;
    next.bytes.reserve(bytes.size()+opening.size()+(closing!=0));
    next.bytes.insert(next.bytes.end(),bytes.begin(),bytes.begin()+10);
    for (unsigned i=0;i<n;++i) {
        const auto &e=doc->entries[i];
        require(e.status==TAPE_OK,_("Resolve invalid entries first."));
        if (i==selected) next.bytes.insert(next.bytes.end(),opening.begin(),opening.end());
        auto offset=next.bytes.size();
        next.bytes.insert(next.bytes.end(),bytes.begin()+e.offset,bytes.begin()+e.offset+e.size);
        relocate(next.bytes.data()+offset,e.size,i,positions[i],positions);
        if (closing && i==last) next.bytes.push_back(closing);
    }
    next.doc=checked(next.bytes,doc->format);
    require(next.doc->count==n+1+(closing!=0),_("Unexpected record boundaries."));
    independent(next.bytes,*next.doc);
    for (const auto &link:controlFlow(next))
        if (!link.warning.empty()) throw std::runtime_error(link.warning);
    commitChange(std::move(next.bytes),std::move(next.doc),selected,closing ? Action::Wrap : Action::InsertBranch,{},last-selected+1);
}

/**
 * @brief Sestaví 23h nebo 28h s relativními odkazy pro vložení nebo výměnu.
 * @param targets Vypůjčené cíle v původním pořadí pásky.
 * @param selected Index výběru, zároveň index vytvářeného bloku.
 * @param count Počet bloků před úpravou.
 * @param insert Při vložení posune cíle od výběru dál, při výměně vyžaduje nabídku.
 * @return Nový blok bez hlavičky pásky. Nemění vstupy.
 * @throws std::runtime_error Při chybném názvu, cíli nebo délce.
 * @throws std::bad_alloc Při nedostatku paměti.
 */
static Bytes branchBlock(const std::vector<BranchTarget> &targets,unsigned selected,unsigned count,bool insert) {
    require(selected<count && !targets.empty() && targets.size()<=255,_("Invalid selection or destination."));
    const bool menu=!insert || targets.size()!=1 || !targets.front().label.empty();
    Bytes block=menu ? Bytes{0x28,0,0,uint8_t(targets.size())} : Bytes{0x23};
    for (const auto &target:targets) {
        require(target.index<count,_("Target outside the tape"));
        require(insert || target.index!=selected,_("Select a different target on this tape."));
        const int delta=int(target.index)+(insert && target.index>=selected)-int(selected);
        require(delta>=-32768 && delta<=32767,_("Target beyond the signed 16-bit range."));
        block.push_back(uint8_t(delta));
        block.push_back(uint8_t(uint16_t(delta)>>8));
        if (menu) {
            const auto &label=target.label;
            require(!label.empty() && label.size()<=255 &&
                    std::all_of(label.begin(),label.end(),[](uint8_t c){ return c>=32 && c<=126; }),
                    _("Check the duration, count and ASCII text."));
            block.push_back(uint8_t(label.size()));
            block.insert(block.end(),label.begin(),label.end());
        }
    }
    if (menu) {
        require(block.size()-3<=65535,_("Invalid control block."));
        writeWord(block.data()+1,unsigned(block.size()-3));
    }
    return block;
}

bool Revision::insertBranch(const std::vector<BranchTarget> &targets) {
    problem.clear();
    try {
        require(doc && (doc->format==TAPE_TMZ || doc->format==TAPE_TZX),_("Read-only format."));
        insertControl(selected,branchBlock(targets,selected,doc->count,true),0);
        return true;
    } catch (const std::exception &e) {
        problem=e.what();
        return false;
    }
}

std::vector<BranchTarget> Revision::menuTargets() const {
    if (!doc || (doc->format!=TAPE_TMZ && doc->format!=TAPE_TZX) || selected>=doc->count) return {};
    const auto &e=doc->entries[selected];
    if (e.id!=0x28 || e.status!=TAPE_OK || e.offset>bytes.size() || e.size>bytes.size()-e.offset) return {};
    const auto *raw=bytes.data()+e.offset;
    std::vector<BranchTarget> result;
    size_t pos=4;
    for (const auto &option:branches(raw,e.size)) {
        const int index=int(selected)+option.offset;
        // Zobrazovací náhrada otazníkem ani výchozí název nesmí přepsat zdrojové bajty.
        if (index<0 || unsigned(index)>=doc->count || option.name.empty() ||
            raw[pos+2]!=option.name.size() || std::memcmp(raw+pos+3,option.name.data(),option.name.size())) return {};
        result.push_back({unsigned(index),option.name});
        pos+=3+option.name.size();
    }
    return result;
}

bool Revision::replaceMenu(const std::vector<BranchTarget> &targets) {
    problem.clear();
    try {
        require(!menuTargets().empty(),_("Invalid control block."));
        auto block=branchBlock(targets,selected,doc->count,false);
        const auto &e=doc->entries[selected];
        require(bytes.size()-e.size+block.size()<=128u*1024*1024,_("Tape exceeds 128 MiB."));
        require(e.size!=block.size() || !std::equal(block.begin(),block.end(),bytes.begin()+e.offset),_("No changes."));
        Revision next;
        next.bytes.reserve(bytes.size()-e.size+block.size());
        next.bytes.insert(next.bytes.end(),bytes.begin(),bytes.begin()+e.offset);
        next.bytes.insert(next.bytes.end(),block.begin(),block.end());
        next.bytes.insert(next.bytes.end(),bytes.begin()+e.offset+e.size,bytes.end());
        next.doc=checked(next.bytes,doc->format);
        require(next.doc->count==doc->count,_("Unexpected record boundaries."));
        independent(next.bytes,*next.doc);
        for (const auto &link:controlFlow(next))
            if (!link.warning.empty()) throw std::runtime_error(link.warning);
        commitChange(std::move(next.bytes),std::move(next.doc),selected);
        return true;
    } catch (const std::exception &e) {
        problem=e.what();
        return false;
    }
}

bool Revision::transact(Action action,const Bytes &payload,const std::vector<Slice> &sources,
                        const std::vector<unsigned> &rows,unsigned boundary,bool dry) {
    problem.clear();
    try {
        bool blocks = doc->format == TAPE_TZX || doc->format == TAPE_TMZ;
        require(blocks || doc->format == TAPE_MZF || doc->format == TAPE_TAP,_("Read-only format."));
        require(!blocks || bytes.size() >= 10,_("Missing container header."));
        unsigned n = doc->count;
        require(action!=Action::Wrap && action!=Action::InsertBranch,_("Invalid selection or destination."));
        const bool removeBranch=action==Action::RemoveBranch;
        if (removeBranch) {
            require(blocks && selected<n && (doc->entries[selected].id==0x23 || doc->entries[selected].id==0x28),
                    _("Invalid control block."));
            action=Action::Remove;
        }
        const bool unwrap=action==Action::Unwrap;
        if (unwrap) action=Action::Remove;
        if (action==Action::Insert) require(boundary<=n,_("Invalid selection or destination."));
        const bool insertClock=action==Action::InsertClock;
        if (insertClock) {
            require(doc->format==TAPE_TMZ && (!n || selected<n) && payload.size()==11 && payload[0]==0x43 &&
                    tmz_rd32(payload.data()+1)==6 && payload[5]<TMZ_MACHINE_COUNT && tmz_rd32(payload.data()+6),
                    _("Invalid Machine Info or changed extension data."));
            boundary=n ? selected : 0;
        }
        bool adding = insertClock || action == Action::Prepend || action == Action::Append ||
                      action == Action::Insert || action == Action::Replace;
        require(adding == !payload.empty(),_("Expected complete entries."));
        require(selected < n || (adding && action != Action::Replace),_("Select an entry first."));
        bool checksum=action==Action::Checksum;
        for (unsigned i=0; i<n; ++i)
            require(doc->entries[i].status==TAPE_OK || (checksum && doc->format==TAPE_TAP &&
                    doc->entries[i].status==TAPE_XOR),_("Resolve invalid entries first."));
        unsigned row = selected;
        bool clockEdit = doc->format == TAPE_TMZ && action == Action::Replace && doc->entries[row].id == 0x43;
        if (clockEdit) {
            auto &old = doc->entries[row];
            require(payload.size() >= 11 && payload.size() == old.size && payload[0] == 0x43 &&
                    payload[5] < TMZ_MACHINE_COUNT && tmz_rd32(payload.data()+6) &&
                    std::equal(payload.begin()+11,payload.end(),bytes.begin()+old.offset+11),
                    _("Invalid Machine Info or changed extension data."));
        }
        // U počáteční značky lze upravit jen pojmenování nebo počet opakování.
        const bool boundaryEdit=blocks && action==Action::Replace &&
            (doc->entries[row].id==0x21 || doc->entries[row].id==0x24);
        if (boundaryEdit) {
            const auto &old=doc->entries[row];
            require(payload[0]==old.id,_("Cannot edit a control boundary alone."));
            if (old.id==0x24) {
                require(payload.size()==3 && word(payload.data()+1),_("Invalid loop count or depth."));
            } else {
                const auto ascii=[](uint8_t c){ return c>=32 && c<127; };
                require(old.size>=2 && std::all_of(bytes.begin()+old.offset+2,bytes.begin()+old.offset+old.size,ascii) &&
                        payload.size()>=3 && payload.size()-2==payload[1] &&
                        std::all_of(payload.begin()+2,payload.end(),ascii),_("Check the duration, count and ASCII text."));
            }
        }
        const bool moving=action==Action::Up || action==Action::Down;
        const auto span=moving ? moveSpan() : 0u;
        if (action!=Action::Reorder && action!=Action::Remove && blocks && n && !clockEdit && !boundaryEdit && !span && (!adding || action == Action::Replace))
            require(!control(doc->entries[selected].id),_("Cannot edit a control boundary alone."));
        std::vector<unsigned> order(n);
        std::iota(order.begin(),order.end(),0u);
        auto context = blocks ? scopes(*doc,order) : std::vector<std::pair<int,int>>{};
        unsigned incoming = 0;
        std::vector<unsigned> moved;
        if (action==Action::Reorder || action==Action::Remove) {
            const bool remove=action==Action::Remove;
            if (unwrap) {
                const auto length=moveSpan();
                require(length>=2,_("Cannot edit a control boundary alone."));
                moved={selected,selected+length-1};
                // Přímí potomci přecházejí k vnějšímu vlastníkovi, vnořené vztahy se nemění.
                for (unsigned i=selected+1;i<moved.back();++i)
                    if (context[i].first==int(selected)) context[i].first=context[selected].first;
            } else if (remove && rows.empty()) moved.push_back(selected);
            else moved=rows;
            require(!moved.empty() && moved.size()<=n && boundary<=n,_("Invalid selection or destination."));
            std::sort(moved.begin(),moved.end());
            require(moved.back()<n && std::adjacent_find(moved.begin(),moved.end())==moved.end(),
                    _("Invalid selection or destination."));
            if (blocks && !unwrap && !removeBranch) for (size_t j=0;j<moved.size();++j) {
                const auto i=moved[j];
                if (!control(doc->entries[i].id)) continue;
                unsigned length=extent(*doc,i,true);
                require(length && length<=moved.size()-j && moved[j+length-1]==i+length-1,
                        remove ? _("Cannot edit a control boundary alone.") : _("Select a complete group or loop to move its control blocks."));
                j+=length-1;
            }
            if (remove) {
                size_t skip=0;
                for (unsigned i=0;i<n;++i) {
                    if (skip<moved.size() && moved[skip]==i) ++skip;
                    else order[i-skip]=i;
                }
                order.resize(n-skip);
                row=order.empty() ? 0u : std::min(moved.front(),unsigned(order.size()-1));
            } else {
                row=boundary-unsigned(std::lower_bound(moved.begin(),moved.end(),boundary)-moved.begin());
                order=reordered(n,moved,row);
            }
        } else if (adding) {
            require(payload.size() <= 128u*1024*1024-bytes.size()+
                    (action == Action::Replace ? doc->entries[row].size : 0u),_("Tape exceeds 128 MiB."));
            Bytes fragment(bytes.begin(),bytes.begin()+(blocks ? 10 : 0));
            fragment.insert(fragment.end(),payload.begin(),payload.end());
            auto extra = checked(fragment,doc->format);
            incoming = extra->count;
            if (blocks && action == Action::Append) independent(fragment,*extra);
            else for (unsigned i=0; blocks && !insertClock && !clockEdit && !boundaryEdit && i<incoming; ++i)
                require(!control(extra->entries[i].id),_("Append control blocks as a complete tape."));
            if (action == Action::Replace) {
                require(incoming == 1,_("Replacement requires exactly one record."));
                order.erase(order.begin()+row);
            } else row = action == Action::Append ? n : action == Action::Prepend ? 0u : boundary;
            order.insert(order.begin()+row,incoming,n);
            std::iota(order.begin()+row,order.begin()+row+incoming,n);
        } else if (checksum) {
            auto record=zxRecord(*doc,bytes,row);
            require(record.valid && record.expected!=record.stored,_("No ZX checksum to update."));
        } else if (action == Action::Duplicate) {
            order.insert(order.begin()+row+1,n);
            ++row;
        } else {
            const bool down=action==Action::Down;
            const auto length=span ? span : 1u;
            require(down ? row+length<n : row>0,_("Cannot move past the end of the tape."));
            const unsigned neighbor=down ? row+length : row-1;
            unsigned step=1;
            if (span && control(doc->entries[neighbor].id)) {
                step=extent(*doc,neighbor,down);
                require(step!=0,_("Cannot move a group or loop across this control block."));
            }
            unsigned next=down ? row+step : row-step;
            moveUnit(order,row,next,length);
            row=next;
        }
        std::vector<int> positions(n,-1);
        for (unsigned i=0; i<order.size(); ++i)
            if (order[i] < n) positions[order[i]] = (int)i;
        if (action == Action::Replace) positions[selected] = (int)row;
        Bytes next(bytes.begin(),bytes.begin()+(blocks ? 10 : 0));
        for (unsigned i=0; i<order.size(); ++i) {
            auto id = order[i];
            if (id >= n && adding) {
                if (id == n) next.insert(next.end(),payload.begin(),payload.end());
                continue;
            }
            auto &e = doc->entries[id < n ? id : selected];
            require(e.size <= 128u*1024*1024-next.size(),_("Tape exceeds 128 MiB."));
            auto at = next.size();
            next.insert(next.end(),bytes.begin()+e.offset,bytes.begin()+e.offset+e.size);
            if (blocks) relocate(next.data()+at,e.size,id,i,positions);
        }
        if (checksum) {
            auto record=zxRecord(*doc,bytes,row);
            next[record.offset+record.size]=(uint8_t)record.expected;
        }
        require(next != bytes,_("No changes."));
        auto index = checked(next,doc->format,checksum);
        require(index->count == order.size(),_("Unexpected record boundaries."));
        if (blocks) {
            /* Oprava nastavení zachovává identitu i polohu hranice. */
            if (clockEdit || boundaryEdit) order[row] = selected;
            auto after = scopes(*index,order);
            if (insertClock) {
                // Pouze nový 43h smí převzít působnost až po příští původní 43h včetně jeho vstupu.
                for (unsigned i=row;i<n;++i) {
                    context[i].second=int(n);
                    if (doc->entries[i].id==0x43) break;
                }
            }
            for (unsigned i=0; i<order.size(); ++i) if (order[i] < n)
                require(context[order[i]] == after[i],_("This move would cross a group, loop or clock boundary."));
        } else if (doc->format == TAPE_MZF) {
            for (unsigned i=0; i<order.size(); ++i) {
                auto &e = index->entries[i];
                if (order[i] < n && !e.speed)
                    require(!std::memcmp(e.pulses,doc->entries[order[i]].pulses,sizeof e.pulses),
                            _("This change would alter UniCMT timing for another program."));
                if (action == Action::Replace && i == row)
                    require(!e.speed && !doc->entries[row].speed,_("CMTSPEED requires timing controls."));
            }
        }
        if (!dry) commitChange(std::move(next),std::move(index),row,action,sources,span ? span : 1u,std::move(moved));
        return true;
    } catch (const std::exception &e) {
        problem = e.what();
        return false;
    }
}

std::vector<Revision::Identity> Revision::nextIds(const Change &c,bool forward) const {
    auto order=ids;
    if (order.empty()) {
        order.reserve(doc->count);
        for (unsigned i=0;i<doc->count;++i) order.push_back({entryId(i),origin(i)});
    }
    if (c.action==Action::Reorder) {
        auto positions=reordered(doc->count,c.moved,c.newRow);
        std::vector<Identity> result(order.size());
        for (unsigned i=0;i<positions.size();++i) {
            if (forward) result[i]=std::move(order[positions[i]]);
            else result[positions[i]]=std::move(order[i]);
        }
        return result;
    }
    if (c.action==Action::Up || c.action==Action::Down)
        moveUnit(order,forward ? c.oldRow : c.newRow,forward ? c.newRow : c.oldRow,c.span);
    else if (c.action==Action::Remove) {
        const size_t count=forward ? order.size() : order.size()+c.removed.size();
        std::vector<Identity> result;
        result.reserve(forward ? count-c.removed.size() : count);
        size_t skipped=0;
        for (size_t i=0;i<count;++i) {
            if (skipped<c.moved.size() && i==c.moved[skipped]) {
                if (!forward) result.push_back(c.removed[skipped]);
                ++skipped;
            } else result.push_back(std::move(order[forward ? i : i-skipped]));
        }
        return result;
    } else if (c.action==Action::Wrap) {
        // Začátek a konec přibyly odděleně. Původní obsah nesmí při návratu ztratit identitu.
        const auto end=c.newRow+c.span+1;
        if (forward) {
            order.insert(order.begin()+c.newRow,Identity{c.firstId,{}});
            order.insert(order.begin()+end,Identity{c.firstId+1,{}});
        } else {
            order.erase(order.begin()+end);
            order.erase(order.begin()+c.newRow);
        }
    } else if (c.amount) {
        auto at=order.begin()+c.newRow;
        if (!forward) order.erase(at,at+c.amount);
        else {
            auto first=order.insert(at,c.amount,Identity{});
            for (unsigned i=0;i<c.amount;++i)
                first[i]={c.firstId+i,c.origins.empty() ? Slice{} : c.origins[i]};
        }
    }
    return order;
}

void Revision::commitChange(Bytes next,Index index,unsigned row,Action action,const std::vector<Slice> &sources,unsigned span,std::vector<unsigned> moved) {
    size_t a = 0, b = 0, common = std::min(bytes.size(),next.size());
    while (a < common && bytes[a] == next[a]) ++a;
    while (b < common-a && bytes[bytes.size()-1-b] == next[next.size()-1-b]) ++b;
    Change c{a,Bytes(bytes.begin()+a,bytes.end()-b),Bytes(next.begin()+a,next.end()-b),
             selected,row,version,serial+1,action,0,0,span,{},std::move(moved),{}};
    const auto previous=std::max<uint64_t>(lastId,doc->count);
    const unsigned added=index->count>doc->count ? index->count-doc->count : 0;
    if (added) {
        if (previous>UINT64_MAX-added) throw std::overflow_error(_("No more entry identifiers available."));
        c.firstId=previous+1;
        c.amount=added;
        if (action==Action::Duplicate) c.origins.push_back(origin(selected));
        else if (!sources.empty()) {
            require(sources.size()==added && std::all_of(sources.begin(),sources.end(),[](const auto &s) {
                return s.source ? s.valid() : !s.offset && !s.size;
            }),_("Invalid source ranges for the inserted records."));
            c.origins=sources;
        }
    } else if (action==Action::Remove) {
        c.removed.reserve(c.moved.size());
        for (unsigned i:c.moved) c.removed.push_back({entryId(i),origin(i)});
    }
    auto order=nextIds(c,true);
    size_t add = c.memory();
    require(add<=256u*1024*1024,_("Change exceeds the undo memory limit."));
    changes.insert(changes.begin()+cursor,std::move(c));
    while (changes.size() > cursor+1) {
        cost -= changes.back().memory();
        changes.pop_back();
    }
    ++cursor;
    cost += add;
    while (changes.size() > 512 || cost > 256u*1024*1024) {
        cost -= changes.front().memory();
        changes.pop_front();
        --cursor;
    }
    ids.swap(order);
    lastId=previous+added;
    doc.swap(index);
    bytes.swap(next);
    selected = row;
    version = ++serial;
}

bool Revision::retarget(unsigned number,unsigned destination) {
    problem.clear();
    try {
        require((doc->format==TAPE_TMZ || doc->format==TAPE_TZX) && selected<doc->count &&
                destination<doc->count && selected!=destination,_("Select a different target on this tape."));
        int delta=(int)destination-(int)selected;
        require(delta>=-32768 && delta<=32767,_("Target beyond the signed 16-bit range."));
        auto &e=doc->entries[selected];
        require(e.status==TAPE_OK && e.size>=3,_("Invalid control block."));
        const uint8_t *p=bytes.data()+e.offset;
        size_t offset=0;
        if (e.id==0x23 && !number && e.size==3) offset=1;
        if (e.id==0x26 && number && number<=word(p+1) && e.size==3+2*word(p+1)) offset=1+2*number;
        if (e.id==0x28 && number && number<=branches(p,e.size).size()) {
            offset=4;
            for (unsigned j=1; j<number; ++j) offset+=3+p[offset+2];
        }
        require(offset && offset+2<=e.size,_("Select a valid jump, call or menu entry."));
        std::vector<unsigned> stack;
        int from=-1,to=-1;
        for (unsigned i=0; i<doc->count; ++i) {
            int parent=stack.empty() ? -1 : (int)stack.back();
            if (i==selected) from=parent;
            if (i==destination) to=parent;
            if (doc->entries[i].id==0x24) stack.push_back(i);
            if (doc->entries[i].id==0x25) {
                require(!stack.empty(),_("Loop end without loop start."));
                stack.pop_back();
            }
        }
        require(stack.empty(),_("Unclosed loop."));
        require(from==to || (e.id==0x26 && to<0),_("Do not branch across a loop boundary."));
        Bytes next=bytes;
        writeWord(next.data()+e.offset+offset,(unsigned)delta);
        require(next!=bytes,_("No changes."));
        auto index=checked(next,doc->format);
        require(index->count==doc->count,_("Unexpected record boundaries."));
        commitChange(std::move(next),std::move(index),selected);
        return true;
    } catch (const std::exception &e) {
        problem=e.what();
        return false;
    }
}

bool Revision::travel(bool forward) {
    problem.clear();
    try {
        require(forward ? redoable() : undoable(),_("No history in that direction."));
        auto &c = changes[forward ? cursor : cursor-1];
        auto &remove = forward ? c.before : c.after;
        auto &insert = forward ? c.after : c.before;
        Bytes next;
        next.reserve(bytes.size()-remove.size()+insert.size());
        next.insert(next.end(),bytes.begin(),bytes.begin()+c.offset);
        next.insert(next.end(),insert.begin(),insert.end());
        next.insert(next.end(),bytes.begin()+c.offset+remove.size(),bytes.end());
        auto index = checked(next,doc->format,true);
        auto order=nextIds(c,forward);
        ids.swap(order);
        doc.swap(index);
        bytes.swap(next);
        selected = forward ? c.newRow : c.oldRow;
        version = forward ? c.to : c.from;
        if (forward) ++cursor;
        else --cursor;
        return true;
    } catch (const std::exception &e) {
        problem = e.what();
        return false;
    }
}

} // namespace tape

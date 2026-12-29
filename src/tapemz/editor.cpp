/**
 * @file editor.cpp
 * @brief Úprava MZF, nabídek 28h a dat 35h, sestavování pásek a přenos záznamů přes interní i systémovou schránku.
 */
#include "controls.hpp"
#include "editor.hpp"
#include "libs/tape_ops/find.hpp"
#include "libs/tmz/tmz_mzt.h"
#include "question.hpp"
#include "worker.hpp"
#include "uikit/ui_tokens.h"
#include "uikit/ui_widgets.h"
#include <chrono>
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
#include "imgui.h"
#include "imgui_internal.h"
#include <SDL3/SDL.h>
#include "libs/sharpmz_ascii/sharpmz_ascii.h"
#include <libintl.h>
#include <algorithm>
#include <cstring>
#include <cstdio>

/** @brief Vyhledá překlad jednou vyhodnoceného argumentu. */
#define _(s) gettext(s)
namespace ui = ImGui;
using tape::Action;
using tape::Bytes;
namespace {

/**
 * @brief Vykreslí úplné pole jména včetně výplně a zalomí je podle šířky inspektoru.
 * @param label Platný vypůjčený popisek UTF-8.
 * @param field Vypůjčených 17 bajtů od prvního znaku jména.
 * @pre Volá vlákno GUI v otevřeném okně ImGui. Žádné ukazatele se neukládají.
 * @post Do okna přibyl náhled. Funkce nehlásí chyby.
 */
void showNameField(const char *label,const uint8_t *field) {
    char hex[52]{};
    for (unsigned i=0;i<17;++i) std::snprintf(hex+3*i,4,"%02X ",unsigned(field[i]));
    ui::TextWrapped("%s  %s",label,hex);
}

/** @brief Délky dlouhé a krátké periody po půlvlnách v mikrosekundách ve formátu UniCMT. */
using ClipSpeed=std::array<uint16_t,4>;
/** @brief Účinné časování před prvním programem MZT, před první změnou rychlosti. */
constexpr ClipSpeed initialSpeed=TMZ_MZT_CMTSPEED_PULSES_1X;

/** @brief Schránka aplikace vlastní fyzické položky bez signatury, žije do ukončení.
 * @invariant U výběru se změnou rychlosti má timing jednu čtveřici pro každý řádek.
 * Samostatné MZF bez řízení rychlosti se přenášejí jako dříve bez timing. */
struct Clipboard {
    bool reserved=false; /**< Rozsah TZX 40h až 4Fh nesmí být vložen do TMZ. */
    TapeFormat format = TAPE_RAW; /**< Typ odpovídající uloženým datům. */
    Bytes items; /**< Celé položky nebo surový binární vstup. */
    std::vector<tape::Slice> sources; /**< Jen místní schránka, systémová nabídka neobsahuje cesty. */

    ClipSpeed embedded=initialSpeed; /**< Rychlost podle samotných bajtů při sestavování místní nabídky. */
    bool needsTable=false; /**< Při publikování musí MZP1 doplnit časování nezachycené ve výběru. */
    std::vector<ClipSpeed> timing; /**< Účinné pulzy u programu, u CMTSPEED hodnoty z hlavičky. */
    Bytes body; /**< Samostatná data pro náhradu těla programu. */
    std::string label; /**< Popis zdroje, bez vazby na jeho další úpravy. */

    /** @brief Připojí program nebo rychlost k místnímu snímku v pořadí výběru.
     * @param src Vypůjčená otevřená revize s úplným indexem.
     * @param row Platný index právě přidané položky.
     * @pre Hlavní vlákno. Formát již odpovídá zdroji, předchozí řádky byly přidány stejnou cestou.
     * @post Uloží původ a podle potřeby časování, zdroj nezmění.
     * @throws std::bad_alloc Při nedostatku paměti. Snímek pak musí volající zahodit. */
    void remember(const tape::Revision &src,unsigned row) {
        sources.push_back(src.origin(row));
        if (format!=TAPE_MZF) return;
        const auto &entry=src.doc->entries[row];
        ClipSpeed speed;
        std::copy_n(entry.pulses,4,speed.begin());
        if (entry.speed) {
            if (sources.size()>1) embedded=speed;
        } else if (speed!=embedded) needsTable=true;
        if (timing.empty() && !entry.speed && speed==initialSpeed) return;
        timing.resize(sources.size()-1,initialSpeed);
        timing.push_back(speed);
    }
};
/** @brief Sdílená kopie pro všechny dokumenty na vlákně GUI. */
Clipboard clip;

/**
 * @brief Připraví vložení fyzické kopie, případně převod MZF nebo TAP na bloky.
 * @param r Cílová revize.
 * @param boundary Počet položek cíle před vloženým výběrem. Určuje zděděné časování MZT.
 * @param source Vypůjčená schránka nebo snímek přetažené položky.
 * @param[out] origins Volitelný výstup místního přenosu. Každé cílové položce přiřadí
 * původní záznam, při převodu vynechá řídicí hlavičky rychlosti. Systémová schránka
 * cesty nepřenáší. Při chybě výstup nepoužívat. Nesmí se překrývat se source.
 * @throws std::bad_alloc Při nedostatku paměti na kopii nebo seznam původů.
 * @return Bajty bez signatury. Při chybě prázdné pole a popis v r.problem.
 * @pre Schránka obsahuje platná data. Import nevyvolává přehrávání a nečeká na převod jiné karty.
 */
Bytes paste(tape::Revision &r,const Clipboard &source,unsigned boundary,std::vector<tape::Slice> *origins=nullptr) {
    if (origins) origins->clear();
    auto format = r.doc->format;
    if (format==TAPE_TMZ && source.reserved) {
        r.problem=_("Cannot insert a legacy snapshot or reserved TZX block into TMZ.");
        return {};
    }
    tape::Index timed(nullptr,tape_document_free);
    if (!source.timing.empty()) {
        timed.reset(tape_document_open(source.items.data(),uint32_t(source.items.size()),TAPE_MZF));
        if (!timed || timed->format!=TAPE_MZF || timed->count!=source.timing.size() || boundary>r.doc->count) {
            r.problem=_("Invalid source ranges for the inserted records.");
            return {};
        }
        auto inherited=initialSpeed;
        if (format==TAPE_MZF && boundary) {
            const auto &last=r.doc->entries[boundary-1];
            if (!last.speed || boundary>1) std::copy_n(last.pulses,4,inherited.begin());
        }
        for (unsigned i=0;i<timed->count;++i) {
            auto &entry=timed->entries[i];
            if (entry.speed) {
                if (boundary || i) std::copy_n(entry.pulses,4,inherited.begin());
            } else if (std::find(source.timing[i].begin(),source.timing[i].end(),0)!=source.timing[i].end()) {
                r.problem=_("Invalid timing parameters.");
                return {};
            } else if (format==TAPE_MZF && inherited!=source.timing[i]) {
                r.problem=_("Combining would change UniCMT timing. Use TMZ instead.");
                return {};
            } else {
                // Původní index mohl převzít rychlost z řádku mimo výběr.
                std::copy_n(source.timing[i].begin(),4,entry.pulses);
            }
        }
    }
    if (format == source.format || (format == TAPE_TMZ && source.format == TAPE_TZX)) {
        if (origins) *origins=source.sources;
        return source.items;
    }
    if ((format == TAPE_TMZ || format == TAPE_TZX) &&
        (source.format == TAPE_TAP || (format == TAPE_TMZ && source.format == TAPE_MZF))) {
        auto index=std::move(timed);
        if (!index) index.reset(tape_document_open(source.items.data(),(uint32_t)source.items.size(),source.format));
        if (index && index->format == source.format) {
            tape::Progress progress;
            progress.immediate=true;
            tape::Options options;
            options.target = format == TAPE_TMZ ? tape::Target::Tmz : tape::Target::Tzx;
            if (source.format == TAPE_MZF && index->count == 1 && source.timing.empty()) options.profile = "ROM-800-NOMINAL";
            auto out = tape::convert(*index,source.items,options,progress);
            if (!out.error.empty()) { r.problem = out.error; return {}; }
            if (!out.warnings.empty()) { r.problem = out.warnings.front(); return {}; }
            if (out.data.size() > 10) {
                if (origins && !source.sources.empty()) {
                    for (auto i:out.blockSources) {
                        if (i>=source.sources.size()) {
                            r.problem=_("Invalid source ranges for the inserted records.");
                            origins->clear();
                            return {};
                        }
                        origins->push_back(source.sources[i]);
                    }
                }
                return Bytes(out.data.begin()+10,out.data.end());
            }
        }
    }
    r.problem = _("Clipboard format does not match this tape. Use Export to convert it first.");
    return {};
}

/** @brief Připraví nezávislou kopii výběru bez zásahu do historie.
 * @param src Vypůjčený zdroj se stabilními daty a indexem.
 * @param rows Indexy ve fyzickém pořadí.
 * @param[out] source Prázdný vlastněný snímek, při chybě jej volající zahodí.
 * @pre Hlavní vlákno, platný index dokumentu.
 * @return Prázdný řetězec při úspěchu, jinak lokalizovaná chyba. */
std::string snapshot(const tape::Revision &src,const std::vector<unsigned> &rows,Clipboard &source) {
    source.format=src.doc->format;
    if (rows.empty() || source.format==TAPE_RAW || source.format==TAPE_WAV)
        return _("Select complete tape entries first.");
    size_t size=0;
    bool control=false;
    for (size_t j=0;j<rows.size();++j) {
        unsigned i=rows[j];
        if (i>=src.doc->count || (j && i<=rows[j-1]) || src.doc->entries[i].status!=TAPE_OK)
            return _("Select complete tape entries first.");
        const auto &entry=src.doc->entries[i];
        if (source.format==TAPE_TMZ || source.format==TAPE_TZX)
            control|=(entry.id>=0x21 && entry.id<=0x28) || entry.id==0x43;
        source.reserved|=source.format==TAPE_TZX && entry.id>=0x40 && entry.id<=0x4f;
        size+=entry.size;
    }
    if (control && rows.back()-rows.front()+1!=rows.size())
        return _("Keep control blocks and intervening entries together.");
    source.items.reserve(size);
    source.sources.reserve(rows.size());
    for (auto i:rows) {
        auto &entry=src.doc->entries[i];
        source.remember(src,i);
        source.items.insert(source.items.end(),src.bytes.begin()+entry.offset,src.bytes.begin()+entry.offset+entry.size);
    }
    const auto &first=src.doc->entries[rows.front()];
    if (rows.size()==1 && tape_entry_mzf(&first,nullptr,0) && first.body_size)
        source.body.assign(first.body,first.body+first.body_size);
    source.label=std::to_string(rows.size())+" "+_("entries");
    return {};
}

/** @brief Verze protokolu určuje hlavičku se značkou formátu, délkou a CRC32 v pořadí little endian. */
constexpr const char *mime="application/x-tapemz-entries-v1";
/** @brief Horní mez dat přenášených do systémové schránky bez dvanáctibajtové hlavičky. */
constexpr size_t transferLimit=64*1024*1024;
/** @brief Dvě úložiště na hlavním vlákně, aby nabídka SDL zůstala platná až do převzetí nové. */
Bytes offers[2];
/** @brief Index volného úložiště pro následující nabídku. */
unsigned nextOffer=0;

/** @brief Poskytne SDL vypůjčený obsah do odvolání nabídky.
 * @param data Stabilní úložiště nabídky na hlavním vlákně SDL.
 * @param type Požadovaný typ dat.
 * @param[out] size Délka dat, při neshodě nula.
 * @return Bajty vlastněné nabídkou nebo nullptr pro jiný typ. */
const void *SDLCALL readOffer(void *data,const char *type,size_t *size) {
    auto &bytes=*static_cast<Bytes *>(data);
    *size=type && !std::strcmp(type,mime) ? bytes.size() : 0;
    return *size ? bytes.data() : nullptr;
}

/** @brief Uvolní obsah odvolané nabídky na hlavním vlákně SDL.
 * @param data Adresa jednoho z úložišť offers, po návratu je prázdné. */
void SDLCALL clearOffer(void *data) {
    Bytes().swap(*static_cast<Bytes *>(data));
}

/** @brief Ověří cizí zprávu a znovu sestaví index, včetně příznaku rezervovaných bloků.
 * @details MZP1 nese délku původní pásky ve výběru, její bajty a čtyři 16bitové
 * nenulové délky půlvln na řádek. U řídicích hlaviček musí souhlasit s jejich obsahem.
 * @param data Vypůjčená zpráva SDL o size bajtech, smí být nulová.
 * @param size Velikost zprávy včetně hlavičky.
 * @param[out] source Prázdný snímek na hlavním vlákně. Při úspěchu vlastní kopii.
 * @return True pro úplné položky podporovaného formátu, jinak false bez změny cílové pásky. */
bool decodeOffer(const Uint8 *data,size_t size,Clipboard &source) {
    if (!data || size<=12 || size>transferLimit+12) return false;
    Uint32 length,crc;
    std::memcpy(&length,data+4,4);
    std::memcpy(&crc,data+8,4);
    if (SDL_Swap32LE(length)!=size-12 ||
        SDL_Swap32LE(crc)!=SDL_crc32(SDL_crc32(0,data,8),data+12,size-12)) return false;
    const bool timed=!std::memcmp(data,"MZP1",4);
    const auto format=timed || !std::memcmp(data,"MZF1",4) ? TAPE_MZF : !std::memcmp(data,"TAP1",4) ? TAPE_TAP :
                      !std::memcmp(data,"TMZ1",4) ? TAPE_TMZ : !std::memcmp(data,"TZX1",4) ? TAPE_TZX : TAPE_RAW;
    if (format==TAPE_RAW) return false;
    auto first=data+12;
    auto last=data+size;
    if (timed) {
        if (size<16+128+8) return false;
        Uint32 bytes;
        std::memcpy(&bytes,first,4);
        const auto n=SDL_Swap32LE(bytes);
        if (n<128 || n>size-16-8 || (size-16-n)%8 || (size-16-n)/8>n/128) return false;
        first+=4;
        last=first+n;
    }
    Bytes file;
    if (format==TAPE_TMZ || format==TAPE_TZX) {
        const char *header=format==TAPE_TMZ ? "TapeMZ!\x1a\x02\x00" : "ZXTape!\x1a\x01\x14";
        file.assign(header,header+10);
    }
    file.insert(file.end(),first,last);
    tape::Index index(tape_document_open(file.data(),(uint32_t)file.size(),format),tape_document_free);
    if (!index || index->format!=format || !index->count) return false;
    if (timed && size_t(data+size-last)!=8u*index->count) return false;
    for (unsigned i=0;i<index->count;++i) {
        const auto &entry=index->entries[i];
        if (entry.status!=TAPE_OK) return false;
        if (format==TAPE_MZF && (timed || !source.timing.empty() || entry.speed)) {
            source.timing.resize(i+1,initialSpeed);
            auto &speed=source.timing.back();
            for (unsigned j=0;j<4;++j) {
                speed[j]=entry.pulses[j];
                if (timed) {
                    const auto *p=last+8*i+2*j;
                    speed[j]=uint16_t(p[0]|(unsigned(p[1])<<8));
                    if (!speed[j] || (entry.speed && speed[j]!=entry.pulses[j])) return false;
                }
            }
        }
        source.reserved|=format==TAPE_TZX && entry.id>=0x40 && entry.id<=0x4f;
    }
    source.format=format;
    source.items.assign(first,last);
    return true;
}
} // namespace

bool Editor::publish(tape::Revision &src,const std::vector<unsigned> &rows) {
    Clipboard source;
    src.problem=snapshot(src,rows,source);
    if (!src.problem.empty()) return false;
    if (source.needsTable) for (const auto &speed:source.timing) {
        if (std::find(speed.begin(),speed.end(),0)!=speed.end()) {
            src.problem=_("Invalid timing parameters.");
            return false;
        }
    }
    const size_t extra=source.needsTable ? 4+8*source.timing.size() : 0;
    if (source.items.size()>transferLimit || extra>transferLimit-source.items.size()) {
        src.problem=_("The system clipboard transfer limit is 64 MiB.");
        return false;
    }
    const char *tag=extra ? "MZP1" : source.format==TAPE_MZF ? "MZF1" : source.format==TAPE_TAP ? "TAP1" :
                    source.format==TAPE_TMZ ? "TMZ1" : "TZX1";
    auto &offer=offers[nextOffer];
    offer.resize(12);
    std::memcpy(offer.data(),tag,4);
    Uint32 length=SDL_Swap32LE(Uint32(source.items.size()+extra));
    std::memcpy(offer.data()+4,&length,4);
    offer.reserve(12+source.items.size()+extra);
    if (extra) {
        offer.resize(16);
        const Uint32 n=SDL_Swap32LE(Uint32(source.items.size()));
        std::memcpy(offer.data()+12,&n,4);
    }
    offer.insert(offer.end(),source.items.begin(),source.items.end());
    if (extra) for (const auto &speed:source.timing) for (auto v:speed) {
        offer.push_back(uint8_t(v));
        offer.push_back(uint8_t(v>>8));
    }
    Uint32 crc=SDL_Swap32LE(SDL_crc32(SDL_crc32(0,offer.data(),8),offer.data()+12,offer.size()-12));
    std::memcpy(offer.data()+8,&crc,4);
    // Lokální seznam typů vyhovuje i starší deklaraci SDL s parametrem const char **.
    const char *types[]={mime};
    if (!SDL_SetClipboardData(readOffer,clearOffer,&offer,types,1)) {
        src.problem=_("Could not copy tape entries to the system clipboard.");
        return false;
    }
    nextOffer^=1;
    return true;
}

bool Editor::receive(tape::Revision &dst,bool append) {
    size_t size=0;
    std::unique_ptr<Uint8,decltype(&SDL_free)> data(static_cast<Uint8 *>(SDL_GetClipboardData(mime,&size)),SDL_free);
    Clipboard source;
    if (!decodeOffer(data.get(),size,source)) {
        dst.problem=_("No valid TapeMZ! entries on the system clipboard.");
        return false;
    }
    auto bytes=paste(dst,source,append ? dst.doc->count : std::min(dst.selected+1,dst.doc->count));
    return !bytes.empty() && dst.edit(append ? Action::Append : Action::Insert,bytes);
}

bool Editor::copyRows(tape::Revision &src,const std::vector<unsigned> &rows) {
    Clipboard source;
    src.problem=snapshot(src,rows,source);
    if (!src.problem.empty()) return false;
    clip=std::move(source);
    return true;
}

bool Editor::hasEntries() { return !clip.items.empty() && clip.format!=TAPE_RAW; }

bool Editor::pasteRows(tape::Revision &dst,bool append) {
    if (clip.items.empty()) {
        dst.problem=_("The tape clipboard is empty.");
        return false;
    }
    std::vector<tape::Slice> origins;
    auto bytes=paste(dst,clip,append ? dst.doc->count : std::min(dst.selected+1,dst.doc->count),&origins);
    return !bytes.empty() && dst.edit(append ? Action::Append : Action::Insert,bytes,origins);
}

bool Editor::copyAfter(tape::Revision &dst,const tape::Revision &src,const std::vector<unsigned> &rows,unsigned after) {
    if (&dst==&src || after>dst.doc->count || dst.doc->format==TAPE_RAW || dst.doc->format==TAPE_WAV) {
        dst.problem=_("Drag a complete entry to a different editable tape.");
        return false;
    }
    Clipboard source;
    dst.problem=snapshot(src,rows,source);
    if (!dst.problem.empty()) return false;
    std::vector<tape::Slice> origins;
    auto bytes=paste(dst,source,after,&origins);
    if (bytes.empty()) return false;
    const unsigned previous=dst.selected;
    const bool append=after==dst.doc->count;
    if (!append) dst.selected=after;
    if (dst.edit(append ? Action::Append : Action::Insert,bytes,origins)) return true;
    dst.selected=previous;
    return false;
}

bool Editor::moveAfter(tape::Revision &dst,tape::Revision &src,const std::vector<unsigned> &rows,unsigned after) {
    if (&dst!=&src && !src.removable(rows)) {
        dst.problem=std::exchange(src.problem,{});
        return false;
    }
    if (!copyAfter(dst,src,rows,after)) return false;
    if (src.removeRows(rows)) return true;
    // Po úspěšném ověření zbývá jen limit historie nebo paměti. Kopie bez odebrání by nebyla přesun.
    auto why=std::exchange(src.problem,{});
    dst.travel(false);
    dst.problem=std::move(why);
    return false;
}

std::string Editor::state(Form form) const {
    std::string text;
    auto add=[&](const std::string &value) { text+=value; text+='\0'; };
    auto number=[&](long long value) { add(std::to_string(value)); };
    switch (form) {
    case Form::Header:
        if (!headerForm) break;
        number(type); number(start); number(exec); number(replace);
        add(rename && name!=shownName ? std::string("=")+name : "");
        add(replaceComment ? std::string("=")+comment : "");
        break;
    case Form::Byte:
        if (byte!=shownByte) { number(offset); number(byte); }
        break;
    case Form::Part:
        if (proposed) for (const auto &field:detail.fields) number(field.value);
        break;
    case Form::Recording:
        if (legacyFormat<0) break;
        number(legacyFormat); number(legacySpeed); number(manualPulses);
        if (manualPulses) for (auto width:widths) number(width);
        break;
    case Form::Timing:
        for (const auto &field:timing) number(field.value);
        break;
    case Form::Block:
        number(kind);
        if (!kind || kind==3 || kind==5) number(duration);
        if (kind==5) number(pulses);
        if (kind>=2 && kind<=4) add(this->text);
        for (const auto &field:archive) { number(field.first); add(field.second); }
        for (const auto &device:hardware) { number(device.type); number(device.id); number(device.info); }
        break;
    case Form::Group:
        add(groupName);
        break;
    case Form::Menu:
        if (editMenu) for (const auto &item:destinations) { number(item.index); add(item.label); }
        break;
    case Form::None: break;
    }
    return text;
}

bool Editor::pending(const tape::Revision &r,Form except) const {
    if (version!=r.version) return false;
    for (size_t i=0;i<loaded.size();++i) {
        const auto form=Form(i);
        // Jiný druh bloku je návrh pro vložení, vybraný blok se jím nahradit nedá.
        if (form==except || (form==Form::Block && loadedKind!=kind && !(loadedKind>=0 && loadedKind<=1 && kind<=1))) continue;
        if (state(form)!=loaded[i]) return true;
    }
    return false;
}

bool Editor::submit(const char *label,Form form) {
    const bool pressed=controls::action(label);
    const bool wanted=confirming==form && !(ui::GetCurrentContext()->CurrentItemFlags&ImGuiItemFlags_Disabled);
    if (pressed || wanted) sending=form;
    return pressed || wanted;
}

void Editor::unfold(Form form) const {
    if (confirming==form) ui::SetNextItemOpen(true);
}

void Editor::commit(tape::Revision &r) {
    confirming=Form::None;
    drawn=false;
    if (!pending(r)) return;
    r.selected=row;
    r.problem.clear();
    for (size_t i=0;i<loaded.size();++i) if (pending(r) && !pending(r,Form(i))) confirming=Form(i);
    if (!committing()) r.problem=_("Several forms have unapplied values. Apply or discard them first.");
}

void Editor::discard() {
    for (size_t i=0;i<loaded.size();++i) loaded[i]=state(Form(i));
    stale=true;
}

void Editor::dropCommand() {
    command.reset();
    payload.clear();
    payloadSources.clear();
    patch=false;
    sending=Form::None;
}

bool Editor::apply(tape::Revision &r,int history) {
    // Po použití rozepsaných hodnot pokračuje výběr, který je vyvolal. Neúspěch nechá uživatele u nich.
    const bool requested=committing() && drawn;
    const auto target=requested ? nextRow : std::optional<unsigned>{};
    if (requested) {
        abort();
        if (!command && !patch && r.problem.empty()) r.problem=_("The values cannot be applied. Check the fields and confirmations.");
    }
    if ((patch || command) && (row != r.selected || version != r.version)) {
        command.reset();
        patch=false;
        r.problem = _("The selection changed. Repeat the edit.");
    }
    auto op = command;
    command.reset();
    Bytes data;
    data.swap(payload);
    std::vector<tape::Slice> sources;
    sources.swap(payloadSources);
    bool changeByte=patch;
    patch=false;
    sending=Form::None;
    if (history) return r.travel(history > 0);
    if (requested) {
        const bool done=changeByte ? r.patchByte(offset,byte,updateXor) :
                        op==Action::InsertBranch ? r.replaceMenu(destinations) : op && r.edit(*op,data,sources);
        if (done && target && *target<r.doc->count) r.selected=*target;
        return done;
    }
    if (changeByte) return r.patchByte(offset,byte,updateXor);
    if (op==Action::Wrap) return r.wrap(wrapLast,data);
    if (op==Action::InsertBranch) {
        if (editMenu) return r.replaceMenu(destinations);
        if (menuBranch) return r.insertBranch(destinations);
        return r.insertBranch({{jumpTarget,{}}});
    }
    return op && r.edit(*op,data,sources);
}

Editor::~Editor() {
    sideProgress.cancel=true;
    if (measuring.valid()) measuring.wait();
}

void Editor::drawSides(const tape::Revision &r,const std::map<unsigned,unsigned> &choices) {
    const controls::Scope scope("sides");
    if (choices!=measuredChoices) {
        lengths={};
        if (measuring.valid()) sideProgress.cancel=true;
    }
    const bool expanded=controls::fold(_("Split into sides A and B"));
#ifdef TAPEMZ_UI_PROBE
    probeItem("splitTree");
#endif
    if (!expanded) return;
    controls::note(_("Side B starts with the selected entry. Both sides open as new documents. Check playback and loaders separately."));
    ui::Text(_("A: %u entries    B: %u entries"),row,r.doc->count-row);
    if (measuring.valid()) {
        ui::Text(_("Processing source index %u"),sideProgress.entry.load());
        if (controls::action(_("Cancel"))) sideProgress.cancel=true;
        return;
    }
    if (controls::action(_("Suggest a balanced split"))) {
        discardSides=false;
        sideProgress.cancel=false;
        sideProgress.samples=sideProgress.entry=0;
        lengths={};
        sides={};
        measuredChoices=choices;
        try {
            measuring=launchWorker([data=r.bytes,format=r.doc->format,progress=&sideProgress]() mutable {
                Measurement result;
                result.cut=tape::balancedCut(data,format,*progress);
                return result;
            });
        } catch (const std::exception &e) {
            sides.error=e.what();
        }
        return;
    }
#ifdef TAPEMZ_UI_PROBE
    probeItem("splitSuggest");
#endif
    controls::beside(_("Check split"));
    ui::BeginDisabled(!row);
    if (controls::action(_("Check split"))) {
        lengths={};
        sides=tape::split(r,row);
    }
#ifdef TAPEMZ_UI_PROBE
    probeItem("splitCheck");
#endif
    ui::EndDisabled();
    if (!sides.error.empty()) controls::problem(sides.error.c_str());
    if (!sides.a.empty() && !sides.b.empty()) {
        ui::Text("A: %zu B    B: %zu B",sides.a.size(),sides.b.size());
        if (sides.clock) ui::TextWrapped("%s",_("An extra Machine Info block will restore the clock at the start of B."));
        controls::stepper(_("Minutes per side"),&minutes,1,180,1);
#ifdef TAPEMZ_UI_PROBE
        probeItem("splitMinutes",2*ui::GetFontSize());
#endif
        controls::line();
        ui::TextUnformatted(r.doc->format==TAPE_MZF ? "44100 Hz   ROM-800-NOMINAL / UNICMT" : "44100 Hz");
        if (controls::action(_("Measure both sides"))) {
            discardSides=false;
            sideProgress.cancel=false;
            sideProgress.samples=sideProgress.entry=0;
            lengths={};
            measuredChoices=choices;
            try {
                measuring=launchWorker([images=std::move(sides),format=r.doc->format,cut=row,choices,
                                        progress=&sideProgress]() mutable {
                    Measurement out;
                    out.images=std::move(images);
                    for (unsigned side=0;side<2 && !progress->cancel;++side) {
                        auto &data=side ? out.images.b : out.images.a;
                        tape::Index index(tape_document_open(data.data(),(uint32_t)data.size(),format),tape_document_free);
                        if (!index) throw std::runtime_error(_("Unexpected record boundaries."));
                        tape::Options options{tape::Target::Duration};
                        if (format==TAPE_MZF && index->count==1) options.profile="ROM-800-NOMINAL";
                        for (auto [i,choice]:choices) {
                            if (!side && i<cut) options.choices[i]=choice;
                            if (side && i>=cut) options.choices[i-cut+out.images.clock]=choice;
                        }
                        out.times[side]=tape::convert(*index,data,options,*progress);
                    }
                    return out;
                });
            } catch (const std::exception &e) {
                sides={};
                sides.error=e.what();
            }
            return;
        }
#ifdef TAPEMZ_UI_PROBE
        probeItem("splitMeasure");
#endif
        if (revealLengths) {
            revealLengths=false;
            ui::SetScrollHereY(0.12f);
        }
        for (unsigned side=0;side<2;++side) {
            const auto &time=lengths[side];
            const char letter=side ? 'B' : 'A';
            if (!time.error.empty()) ui::TextWrapped("%c: %s",letter,time.error.c_str());
            if (!time.rate || !time.frames) continue;
            const auto room=int64_t(minutes)*60*time.rate-time.frames;
            const auto ms=(uint64_t(time.frames)*1000+time.rate/2)/time.rate;
            ui::Text("%c   %02u:%02u.%03u",letter,unsigned(ms/60000),unsigned(ms/1000%60),unsigned(ms%1000));
            char status[256];
            SDL_snprintf(status,sizeof status,room<0 ? _("Over capacity by %.3f s") : _("Remaining: %.3f s"),
                         (room<0 ? -room : room)/double(time.rate));
            controls::beside(status);
            if (room<0) ui::PushStyleColor(ImGuiCol_Text,UI_COL_AMBER);
            ui::TextWrapped("%s",status);
            if (room<0) ui::PopStyleColor();
#ifdef TAPEMZ_UI_PROBE
            probeItem(room<0 ? "splitOver" : room==0 ? "splitExact" : "splitFits");
#endif
            ui::PushStyleColor(ImGuiCol_PlotHistogram,room<0 ? UI_COL_AMBER : UI_COL_GREEN);
            ui::ProgressBar(float(time.frames)/(minutes*60*time.rate),{-1,ui::GetFontSize()*0.4f},"");
            ui::PopStyleColor();
            if (std::any_of(time.route.begin(),time.route.end(),[](auto &v){return v.stop;}))
                ui::TextWrapped("%s",_("Stop commands will be continued immediately in WAV."));
            for (const auto &warning:time.warnings) ui::TextWrapped("%s",warning.c_str());
        }
        if (controls::action(_("Open both sides"))) openSides=true;
#ifdef TAPEMZ_UI_PROBE
        probeItem("splitOpen");
#endif
        controls::beside(_("Cancel split"));
        if (controls::action(_("Cancel split"))) { sides={}; lengths={}; }
    }
}

void Editor::drawZx(const tape::Revision &r) {
    const controls::Scope scope("zx");
    const auto format=r.doc->format;
    const bool raw=format==TAPE_RAW;
    const bool tap=raw || format==TAPE_TAP;
    const bool expanded=controls::fold(raw ? _("Open as new ZX TAP") : tap ? _("ZX block") : _("ZX block (10h)"));
#ifdef TAPEMZ_UI_PROBE
    probeItem("zxTree");
#endif
    if (!expanded) return;
    if (ui::IsItemToggledOpen()) ui::SetScrollHereY(.1f);
    if (!raw) {
        const char *origins[]{_("Hex bytes"),_("Binary data")};
        int origin=zxFromClip ? 1 : 0;
        controls::row(_("Source"));
        if (ui_segmented("##zxSource",origins,2,&origin)) zxFromClip=origin!=0;
        if (zxFromClip) {
            char label[512];
            std::snprintf(label,sizeof label,_("Clipboard: %s"),clip.label.c_str());
            controls::hint(clip.body.empty() ? _("Copy binary") : label);
        } else {
            controls::text(_("Hex bytes"),zxHex,sizeof zxHex,"01 AB FF");
#ifdef TAPEMZ_UI_PROBE
            probeItem("zxBytes");
#endif
        }
    }
    const auto manual=!raw && !zxFromClip && std::strlen(zxHex)<sizeof zxHex-1 ?
        tape::hexPattern(zxHex) : Bytes{};
    const auto &data=raw ? r.bytes : zxFromClip ? clip.body : manual;
    controls::option(_("ZX header (CODE)"),&zxCode);
#ifdef TAPEMZ_UI_PROBE
    probeItem("zxCode");
#endif
    if (zxCode) {
        controls::text(_("Name (ASCII)"),zxLabel,sizeof zxLabel);
        controls::hex(_("Start"),&zxAddress,4);
    } else controls::hex(_("Flag byte"),&zxFlag,2);
    if (!tap) controls::stepper(_("Pause (ms)"),&zxPause,0,65535,100);
    const unsigned flag=zxCode ? 255 : zxFlag;
    auto image=zxCode && !*zxLabel ? Bytes{} :
        tape::zxData(tap ? TAPE_TAP : format,data,flag,unsigned(zxPause),zxCode ? zxLabel : "",zxAddress);
    controls::commands();
    if (image.empty()) {
        controls::note(_("Use 1 to 65533 bytes. CODE needs a name of 1 to 10 ASCII characters and must fit in 64 KiB."));
    } else ui::TextWrapped("%u B   %02Xh   XOR %02Xh",unsigned(data.size()),flag,unsigned(image.back()));
    ui::BeginDisabled(image.empty());
    const bool insert=controls::action(raw ? _("Open as new tape") : _("Insert after"));
#ifdef TAPEMZ_UI_PROBE
    probeItem(image.empty() ? "zxLocked" : "zxApply");
#endif
    bool append=false;
    if (!raw) {
        controls::beside(_("Append"));
        append=controls::action(_("Append"));
    }
    ui::EndDisabled();
    if (insert || append) {
        const auto origin=raw ? r.origin(0) : zxFromClip && clip.sources.size()==1 ? clip.sources.front() : tape::Slice{};
        std::vector<tape::Slice> sources(zxCode ? 2 : 1);
        sources.back()=origin;
        if (raw) {
            created=std::move(image);
            createdTap=true;
            createdOrigins=std::move(sources);
        } else {
            command=append || !r.doc->count ? Action::Append : Action::Insert;
            payload=std::move(image);
            payloadSources=std::move(sources);
        }
    }
}

void Editor::draw(tape::Revision &r,bool &jp,const std::map<unsigned,unsigned> &choices) {
    bool suggested=false;
    if (measuring.valid() && measuring.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        const bool current=!discardSides && version==r.version && row==r.selected;
        try {
            auto result=measuring.get();
            if (current && !result.cut) sides=std::move(result.images);
            if (current && !sideProgress.cancel && measuredChoices==choices) {
                if (result.cut) {
                    r.selected=result.cut;
                    suggested=true;
                } else {
                    lengths=std::move(result.times);
                    revealLengths=true;
                }
            }
        } catch (const std::exception &error) {
            if (current && !sideProgress.cancel) sides.error=error.what();
        }
    }
    drawn=true;
    if (row!=r.selected && !stale && pending(r)) {
        // Rozepsaná položka zůstane zobrazená, dokud uživatel nerozhodne.
        nextRow=r.selected;
        r.selected=row;
        suggested=false;
    }
    if (nextRow && !committing()) {
        const auto answer=question::unapplied(_("The values entered for this entry were not applied. Apply them before opening another entry?"),true);
        if (answer==question::Draft::Apply) {
            const auto target=nextRow;
            commit(r);
            drawn=true;
            if (committing()) nextRow=target;
            else nextRow.reset();
        } else if (answer==question::Draft::Discard) {
            discard();
            r.selected=std::min(*nextRow,r.doc->count-1);
            nextRow.reset();
        } else if (answer==question::Draft::Cancel) nextRow.reset();
    }
    auto &doc = *r.doc;
    auto e = doc.count ? &doc.entries[r.selected] : nullptr;
    bool mz = doc.format == TAPE_MZF;
    bool raw = doc.format == TAPE_RAW;
    bool blocks = doc.format == TAPE_TMZ || doc.format == TAPE_TZX;
    auto zx=tape::zxRecord(doc,r.bytes,r.selected);
    bool mzBody=e && e->status==TAPE_OK && e->header && e->body && !e->chunks && !e->speed &&
        (mz || (doc.format==TAPE_TMZ && (e->id==0x40 || e->id==0x41 || e->id==0x46)));
    const auto bits=tape::bitPayload(doc,r.bytes,r.selected);
    auto body=zx.valid ? r.bytes.data()+zx.offset : bits.size ? r.bytes.data()+bits.offset : mzBody ? e->body : nullptr;
    auto length=zx.valid ? zx.size : bits.size ? bits.size : mzBody ? e->body_size : 0u;
    if (version != r.version || row != r.selected || stale) {
        stale=false;
        sideProgress.cancel=true;
        discardSides=true;
        revealLengths=false;
        lengths={};
        sides = {};
        version = r.version;
        row = r.selected;
        acceptedName.clear();
        replaceComment = confirmSize = rename = replace = false;
        comment[0] = 0;
        offset=0;
        byte=shownByte=length ? body[0] : 0;
        headerForm=mz && e && e->header;
        updateXor=doc.format==TAPE_TAP;
        if (blocks) loadBlock(r);
        if (mz && e && e->header) {
            type = e->header[0];
            start = e->header[20]+256u*e->header[21];
            exec = e->header[22]+256u*e->header[23];
        }
        for (size_t i=0;i<loaded.size();++i) loaded[i]=state(Form(i));
    }
    if (suggested) sides=tape::split(r,row);
    const controls::Form form("editor",{_("Entries"),_("Name (16 bytes)"),_("Block type"),_("Text (ASCII)"),
                                        _("Block index"),_("CPU clock (Hz)"),_("Loop repetitions")});
    if (!raw) {
        // Tlačítko zůstává na místě i bez rozepsaných hodnot, aby psaní neposouvalo formulář pod myší.
        const bool draft=pending(r);
        ui::BeginDisabled(!draft);
        if (controls::action(_("Discard"))) discard();
        ui::EndDisabled();
        const char *states[]={_("Unapplied values"),_("Unsaved changes"),_("Unchanged")};
        const auto status=states[draft ? 0 : r.dirty() ? 1 : 2];
        // O zalomení rozhoduje nejdelší stav, jinak by se při psaní změnil počet řádků.
        controls::beside(*std::max_element(std::begin(states),std::end(states),[](auto a,auto b) {
            return ui::CalcTextSize(a).x<ui::CalcTextSize(b).x;
        }));
        ui::TextColored(ui::ColorConvertU32ToFloat4(draft ? UI_COL_AMBER : UI_COL_TEXT_DISABLED),"%s",status);
    }
    if (!r.problem.empty()) {
        controls::problem(r.problem.c_str());
        if (controls::action(_("Dismiss"))) r.problem.clear();
    }
    if (e) {
        auto label = [&](unsigned i) {
            auto &item = doc.entries[i];
            char title[69]{};
            tape_entry_name(&item,jp,title);
            const char *what = item.speed ? "CMTSPEED" : *title ? title : blocks ? _(tape_format_block_name(doc.format,item.id)) :
                               raw ? _("Binary") : mz ? _("Untitled") : _("ZX block");
            auto zx=tape::zxName(doc,r.bytes,i);
            return std::to_string(i+(blocks ? 0 : 1))+"   "+(zx.empty() ? what : zx)+"   ("+std::to_string(item.size)+" B)";
        };
        controls::line();
        ui::SetNextItemWidth(-1);
        if (ui_combo_begin("##entry",label(row).c_str())) {
            ImGuiListClipper list;
            list.Begin((int)doc.count);
            list.IncludeItemByIndex((int)row);
            while (list.Step()) for (int i=list.DisplayStart; i<list.DisplayEnd; ++i) {
                ui::PushID(i);
                if (ui::Selectable(label(i).c_str(),row == (unsigned)i)) r.selected = i;
                if (row == (unsigned)i) ui::SetItemDefaultFocus();
                ui::PopID();
            }
            ui_combo_end();
        }
        if (r.selected != row) return;
        if (!raw) {
            const unsigned span=blocks ? unitLength : 0u;
            if (span) ui::TextWrapped(_("Up and Down move blocks %u to %u together."),row,row+span-1);
            ui::BeginDisabled(!row);
            if (controls::action(_("Up"))) command = Action::Up;
            ui::EndDisabled(); controls::beside(_("Down"));
            ui::BeginDisabled(row+(span ? span : 1u) == doc.count);
            if (controls::action(_("Down"))) command = Action::Down;
#ifdef TAPEMZ_UI_PROBE
            if (span) probeItem("moveUnit");
#endif
            ui::EndDisabled(); controls::beside(_("Duplicate"));
            ui::BeginDisabled(span!=0);
            if (controls::action(_("Duplicate"))) command = Action::Duplicate;
            controls::beside(_("Remove"));
            if (controls::action(_("Remove"))) askRemove=true;
            ui::EndDisabled();
            if (span) {
                if (controls::action(_("Remove markers and keep contents"))) command=Action::Unwrap;
#ifdef TAPEMZ_UI_PROBE
                probeItem("unwrap");
#endif
            }
        }
        if (!raw) controls::beside(_("Copy entry"));
        if (controls::action(raw ? _("Copy binary") : _("Copy entry"))) {
            clip = {};
            clip.label = label(row);
            clip.format = doc.format;
            clip.reserved=doc.format==TAPE_TZX && e->id>=0x40 && e->id<=0x4f;
            clip.remember(r,row);
            clip.items.assign(r.bytes.begin()+e->offset,r.bytes.begin()+e->offset+e->size);
            if (raw && e->size <= 65535) clip.body = clip.items;
            else if (tape_entry_mzf(e,nullptr,0) && e->body_size)
                clip.body.assign(e->body,e->body+e->body_size);
        }
        if (!raw) {
            controls::beside(_("Copy all"));
            if (controls::action(_("Copy all"))) {
                clip = {};
                clip.label = std::to_string(doc.count)+" "+_("entries");
                clip.format = doc.format;
                if (doc.format==TAPE_TZX)
                    for (unsigned i=0;i<doc.count;++i)
                        clip.reserved|=doc.entries[i].id>=0x40 && doc.entries[i].id<=0x4f;
                for (unsigned i=0;i<doc.count;++i) clip.remember(r,i);
                clip.items.assign(r.bytes.begin()+(blocks ? 10 : 0),r.bytes.end());
            }
            if (blocks && tape_entry_mzf(e,nullptr,0)) {
                controls::beside(_("Copy as MZF"));
                if (controls::action(_("Copy as MZF"))) {
                    clip = {};
                    clip.format = TAPE_MZF;
                    clip.label = label(row);
                    clip.sources.push_back(r.origin(row));
                    clip.items.resize(tape_entry_mzf(e,nullptr,0));
                    tape_entry_mzf(e,clip.items.data(),(uint32_t)clip.items.size());
                    clip.body.assign(clip.items.begin()+128,clip.items.end());
                }
            }
        }
    }
    if (!clip.items.empty()) {
        const controls::Scope scope("clipboard");
        ui::TextWrapped(_("Clipboard: %s"),clip.label.c_str());
        if (!raw && clip.format != TAPE_RAW) {
            if (blocks && clip.format == TAPE_MZF) {
                if (clip.timing.empty()) ui::TextWrapped("%s",_("MZF import uses ROM-800-NOMINAL for one program or UNICMT for a tape."));
                else {
                    if (clip.timing.size()!=1) ui::TextUnformatted("UNICMT");
                    else {
                        auto &p=clip.timing.front();
                        ui::TextWrapped("%s: %u / %u, %u / %u",_("UNICMT / µs"),unsigned(p[0]),unsigned(p[1]),unsigned(p[2]),unsigned(p[3]));
                    }
                }
            }
            bool insert = controls::action(_("Insert after"));
            controls::beside(_("Append"));
            if (controls::action(_("Append")) || insert) {
                payload = paste(r,clip,insert ? std::min(row+1,doc.count) : doc.count,&payloadSources);
                if (!payload.empty()) {
                    command = insert ? Action::Insert : Action::Append;
                }
            }
        }
        if (!raw && clip.format!=TAPE_RAW) controls::beside(_("Clear clipboard"));
        if (controls::action(_("Clear clipboard"))) { clip = {}; replace = false; }
    } else if (!raw) controls::note(_("Copy entries here or in another open document to combine tapes."));
    if (zx.valid && zx.stored!=zx.expected) {
        ui::TextWrapped(_("ZX XOR: %02Xh   Calculated: %02Xh"),zx.stored,zx.expected);
        controls::note(_("Changing the checksum cannot repair lost data. Only use this for a ZX block after checking its contents."));
        if (controls::action(_("Replace ZX checksum only"))) command=Action::Checksum;
    }
    if (e && e->header && !e->speed && e->body_size &&
        (e->status == TAPE_SHORT || e->status == TAPE_END_ADDRESS || e->status == TAPE_SIZE)) {
        auto declared = e->header[18]+256u*e->header[19];
        auto address = e->header[20]+256u*e->header[21];
        ui::TextWrapped(_("Declared: %u B    Available: %u B"),declared,e->body_size);
        if (e->status == TAPE_END_ADDRESS)
            ui::TextWrapped(_("Size field %04Xh matches the inclusive end address: %04Xh + %u - 1."),declared,address,e->body_size);
        controls::note(_("This may be an incomplete recording. The new MZF will use the available body length. No missing bytes will be added. Timing and other entries are omitted."));
        controls::check(_("Use the measured length in a separate copy"),&confirmSize);
        ui::BeginDisabled(!confirmSize);
        if (controls::action(_("Open corrected MZF"))) {
            created = tape::measuredProgram(*e,false);
            if (created.empty()) r.problem = _("The body does not fit the MZF size or address space.");
        }
        ui::EndDisabled();
    }
    if (raw || (mz && tape_entry_mzf(e,nullptr,0))) {
        const controls::Scope scope("header");
        if (raw && r.bytes.size() > 65535) {
            ui::TextWrapped("%s",_("A single MZF program can hold at most 65535 bytes."));
            return;
        }
        controls::section(_("MZF HEADER"));
        controls::option(_("Japanese character set"),&jp);
        if (!raw && !rename) {
            tape_entry_name(e,jp,name);
            shownName=name;
        }
        if (!raw && controls::option(_("Replace name"),&rename)) acceptedName.clear();
#ifdef TAPEMZ_UI_PROBE
        if (!raw) probeItem("rename");
#endif
        std::string nameError,commentError;
        Bytes field,encodedComment;
        bool risk=false;
        if (raw || rename) {
            controls::text(_("Name (16 bytes)"),name,sizeof name);
#ifdef TAPEMZ_UI_PROBE
            probeItem("renameText");
            if (!SDL_strcmp(name,"AX")) probeItem("typedAX");
#endif
            auto encoded=tape::sharpText(name,jp,16,nameError);
            if (!raw) showNameField(_("Original name bytes"),e->header+1);
            if (!nameError.empty()) controls::problem(nameError.c_str());
            else {
                field=tape::nameField(raw ? nullptr : e->header+1,encoded,risk);
                ui::TextWrapped(_("%zu / 16 B + 0D terminator"),encoded.size());
                showNameField(_("New name bytes"),field.data());
            }
            if (acceptedName!=field) acceptedName.clear();
            if (risk) {
                bool consent=!acceptedName.empty();
                if (controls::option(_("Overwrite nonstandard name data"),&consent))
                    acceptedName=consent ? field : Bytes{};
#ifdef TAPEMZ_UI_PROBE
        probeItem("renameConfirm");
#endif
            }
        }
        if (!raw) {
            char original[417]{};
            sharpmz_str_to_utf8(e->header+24,104,original,sizeof original,
                                jp ? SHARPMZ_CHARSET_JP : SHARPMZ_CHARSET_EU);
            std::string preview(original);
            preview.erase(preview.find_last_not_of(' ')+1);
            if (!preview.empty()) ui::TextWrapped(_("Comment preview: %s"),preview.c_str());
        }
        controls::option(raw ? _("Add comment") : _("Replace all 104 comment bytes"),&replaceComment);
        if (replaceComment) {
            if (!raw) controls::hint(_("This area may contain loader code or binary data. The unused bytes will be cleared."));
            controls::text(_("Comment"),comment,sizeof comment);
            encodedComment = tape::sharpText(comment,jp,104,commentError);
            if (!commentError.empty()) controls::problem(commentError.c_str());
            else ui::Text("%zu / 104 B",encodedComment.size());
        }
        controls::hex(_("Type"),&type,2);
        controls::hex(_("Start"),&start,4);
        controls::hex(_("Exec"),&exec,4);
        if (!raw && !clip.body.empty()) controls::option(_("Replace body from clipboard and recalculate size"),&replace);
        if (clip.body.empty()) replace = false;
        auto data = raw ? &r.bytes : replace ? &clip.body : nullptr;
        controls::commands();
        ui::TextWrapped(_("Body: %zu bytes"),data ? data->size() : (size_t)e->body_size);
        ui::BeginDisabled(!nameError.empty() || !commentError.empty() || (risk && acceptedName.empty()));
        if (raw ? controls::action(_("Open as new MZF"),UI_BUTTON_PRIMARY) : submit(_("Apply header and body"),Form::Header)) {
            auto bytes = tape::program(raw ? nullptr : e,raw ? "" : nullptr,type,start,exec,data);
            if (!bytes.empty() && !field.empty()) std::copy(field.begin(),field.end(),bytes.begin()+1);
            if (!bytes.empty() && replaceComment) {
                std::fill(bytes.begin()+24,bytes.begin()+128,0);
                std::copy(encodedComment.begin(),encodedComment.end(),bytes.begin()+24);
            }
            if (bytes.empty()) r.problem = _("Check the field ranges and address space.");
            else if (raw) created = std::move(bytes);
            else { command = Action::Replace; payload = std::move(bytes); }
        }
#ifdef TAPEMZ_UI_PROBE
        probeItem("renameApply");
#endif
        ui::EndDisabled();
    }
    unfold(Form::Byte);
    const bool editBody=length && controls::fold(_("Edit body byte"));
#ifdef TAPEMZ_UI_PROBE
    if (length) probeItem("bodyTree");
#endif
    if (editBody) {
        const controls::Scope scope("byte");
        ui::TextWrapped(_("Body: %zu bytes"),(size_t)length);
        if (controls::hex(_("Offset"),&offset,4) && offset<length) byte=shownByte=body[offset];
        controls::hex(_("Value"),&byte,2);
#ifdef TAPEMZ_UI_PROBE
        probeItem("bodyValue");
#endif
        if (zx.valid && doc.format!=TAPE_TAP) {
            controls::hint(_("Block 10h may contain non-ZX data. The first and last bytes are excluded."));
            controls::option(_("Recalculate ZX XOR"),&updateXor);
        }
        bool valid=offset<length && byte<256;
        if (bits.size) {
            if (e && e->id==0x35) {
                char name[17]{};
                for (unsigned j=0;j<16;++j) {
                    const auto c=r.bytes[e->offset+1+j];
                    name[j]=c>=32 && c<=126 ? char(c) : '?';
                }
                ui::TextWrapped("%s: [%s]",_("Custom Info"),name);
                controls::note(_("Only the data after the identifier and length can be edited. Application checksums are not updated."));
            } else controls::note(_("Raw bit data. The first and last bytes are editable. No checksum is recalculated."));
            if (bits.used<8 && offset==length-1) {
                ui::Text("%s: %u",_("Used bits in last byte"),bits.used);
                controls::note(_("Keep the unused low bits of the last byte unchanged."));
            }
            valid=valid && bits.accepts(offset,body[offset],byte);
        }
        if (valid) {
            ui::TextWrapped(_("Byte at %08Xh: %02Xh -> %02Xh"),(unsigned)(body-r.bytes.data())+offset,(unsigned)body[offset],byte);
            if (updateXor) ui::TextWrapped(_("ZX XOR: %02Xh -> %02Xh"),zx.stored,zx.expected^body[offset]^byte);
        }
        ui::BeginDisabled(!valid || byte==body[offset]);
        if (submit(_("Apply byte"),Form::Byte)) patch=true;
#ifdef TAPEMZ_UI_PROBE
        probeItem("bodyApply");
#endif
        ui::EndDisabled();
    }
    if (blocks) drawBlock(r);
    if (raw || blocks || doc.format==TAPE_TAP) drawZx(r);
    if (!raw && doc.count>1) drawSides(r,choices);
}

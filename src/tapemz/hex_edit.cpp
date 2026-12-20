/**
 * @file hex_edit.cpp
 * @brief Rozepsané změny bajtů v Hexdumpu. Kontrakty jsou v hlavičce.
 */
#include "hex_edit.hpp"
#include "libs/sharpmz_ascii/sharpmz_ascii.h"
#include <cstdio>
#include <cstring>
#include <libintl.h>

/** @brief Přeloží text rozhraní v aktuálním katalogu. Argument vyhodnotí jednou. */
#define _(s) gettext(s)

/** @brief Zapíše znak v UTF-8.
 * @param code Znak v Unicode. @param out Pole volajícího, po návratu zakončené nulou, mimo rozsah Unicode prázdné. */
static void utf8(uint32_t code,char (&out)[5]) {
    std::memset(out,0,sizeof out);
    if (code<0x80) out[0]=char(code);
    else if (code<0x800) {
        out[0]=char(0xc0|code>>6);
        out[1]=char(0x80|(code&63));
    } else if (code<0x10000) {
        out[0]=char(0xe0|code>>12);
        out[1]=char(0x80|(code>>6&63));
        out[2]=char(0x80|(code&63));
    } else if (code<0x110000) {
        out[0]=char(0xf0|code>>18);
        out[1]=char(0x80|(code>>12&63));
        out[2]=char(0x80|(code>>6&63));
        out[3]=char(0x80|(code&63));
    }
}

/** @brief Vrátí režim, který sadu ukazuje v Unicode nebo ASCII.
 * @param mode Režim výpisu. @return Pro znakovou ROM odpovídající sada v Unicode, jinak tentýž režim. */
static HexCharset readable(HexCharset mode) {
    if (mode==HexCharset::EuCg1 || mode==HexCharset::EuCg2) return HexCharset::EuUtf;
    if (mode==HexCharset::JpCg1 || mode==HexCharset::JpCg2) return HexCharset::JpUtf;
    return mode;
}

std::optional<uint8_t> hexByte(HexCharset mode,uint32_t code) {
    if (code<32 || code==127) return {};
    if (mode==HexCharset::Raw) return code<127 ? std::optional<uint8_t>(uint8_t(code)) : std::nullopt;
    const auto set=readable(mode);
    char typed[5],shown[8];
    utf8(code,typed);
    auto matches=[&](unsigned value) {
        hexCharacter(set,uint8_t(value),shown);
        return !std::strcmp(shown,typed);
    };
    const auto charset=set==HexCharset::JpUtf || set==HexCharset::JpAscii ? SHARPMZ_CHARSET_JP : SHARPMZ_CHARSET_EU;
    const int direct=sharpmz_from_utf8(typed,charset);
    if (direct>=0 && matches(unsigned(direct))) return uint8_t(direct);
    // Tečka zastupuje i nepřevoditelné bajty, jiná než přímá shoda by byla náhodná.
    if (code!='.') for (unsigned value=0;value<256;++value) if (matches(value)) return uint8_t(value);
    return {};
}

uint8_t HexEdit::value(const tape::Revision &r,size_t at) const {
    if (const auto it=changes.find(at); it!=changes.end()) return it->second;
    return r.bytes[at];
}

const std::optional<tape::EntryBytes> &HexEdit::entry(const tape::Revision &r,size_t at) {
    if (!part || partVersion!=r.version || !part->holds(at)) {
        part=r.doc && at<r.bytes.size() ? tape::entryBytes(*r.doc,r.bytes,at) : std::nullopt;
        partVersion=r.version;
    }
    return part;
}

tape::ByteLock HexEdit::lock(const tape::Revision &r,size_t at) {
    const auto &found=entry(r,at);
    return found ? found->lock(at) : tape::ByteLock::Structure;
}

size_t HexEdit::first(const tape::Revision &r,size_t start,size_t length) {
    for (size_t at=start;at-start<length;) {
        const auto &found=entry(r,at);
        if (!found) ++at; // Hlavička kontejneru má nejvýše desítky bajtů.
        else if (found->size && found->offset>=start && found->offset-start<length) return found->offset;
        else at=found->end;
    }
    return start;
}

bool HexEdit::put(const tape::Revision &r,size_t at,uint8_t byte) {
    sync(r);
    error.clear();
    const auto reason=lock(r,at);
    if (reason!=tape::ByteLock::None) error=tape::byteLockText(reason);
    else if (!part->accepts(at,r.bytes[at],byte)) error=_("Keep the unused low bits of the last byte unchanged.");
    if (!error.empty()) return false;
    if (byte==r.bytes[at]) changes.erase(at);
    else changes[at]=byte;
    return true;
}

bool HexEdit::nibble(const tape::Revision &r,size_t at,unsigned digit) {
    if (at>=r.bytes.size() || digit>15) return false;
    const auto before=value(r,at);
    if (!put(r,at,uint8_t(low ? (before&0xf0)|digit : digit<<4|(before&15)))) return false;
    low=!low;
    return !low;
}

bool HexEdit::character(const tape::Revision &r,size_t at,uint32_t code,HexCharset mode) {
    if (at>=r.bytes.size()) return false;
    low=false;
    const auto byte=hexByte(mode,code);
    if (byte) return put(r,at,*byte);
    char typed[5],message[256];
    utf8(code,typed);
    const auto set=readable(mode);
    const char *name=set==HexCharset::Raw ? "ASCII" : set==HexCharset::EuUtf || set==HexCharset::EuAscii ? "Sharp EU" : "Sharp JP";
    std::snprintf(message,sizeof message,_("Character %s is not in the %s set."),typed,name);
    error=message;
    return false;
}

void HexEdit::revert() {
    changes.clear();
    requested=false;
    moved();
}

void HexEdit::sync(const tape::Revision &r) {
    if (version==r.version) return;
    version=r.version;
    if (dirty()) revert();
}

bool HexEdit::write(tape::Revision &r) {
    requested=false;
    sync(r);
    if (!r.patchBytes(changes)) {
        error=r.problem;
        return false;
    }
    revert();
    version=r.version;
    return true;
}

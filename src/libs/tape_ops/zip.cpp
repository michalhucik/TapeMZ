/**
 * @file zip.cpp
 * @brief Omezený import ZIP bez rozbalování souborů na disk.
 */
#include "zip.hpp"
#include "session.hpp"
#include <algorithm>
#include <cstring>
#include <libintl.h>
#include <set>
#include <memory>
#include <stdexcept>
#include <zlib.h>

/** @brief Přeloží text jednou při vytvoření diagnostiky. */
#define _(s) gettext(s)

namespace tape {
namespace {
/** @brief Ukončí rozbor při porušení mezí nebo nepodporované podobě ZIPu.
 * @param valid Splněná podmínka pro další práci s obrazem.
 * @throws std::runtime_error Při neplatné podmínce, jinak bez účinků. */
void ensure(bool valid) {
    if (!valid) throw std::runtime_error(_("Invalid or unsupported ZIP archive."));
}

/** @brief Přečte číslo v pořadí od nejnižšího bajtu bez požadavků na zarovnání.
 * @param p Vypůjčený začátek nejméně dvou dostupných bajtů.
 * @return Hodnota 0 až 65535, bez zápisu a bez selhání. */
unsigned u16(const uint8_t *p) { return p[0]+unsigned(p[1])*256; }

/** @brief Přečte pole CRC, délky či pozice bez požadavků na zarovnání.
 * @param p Vypůjčený začátek nejméně čtyř dostupných bajtů.
 * @return Neznaménková hodnota v pořadí od nejnižšího bajtu. Bez zápisu a bez selhání. */
uint32_t u32(const uint8_t *p) { return u16(p)+(uint32_t(u16(p+2))<<16); }

/** @brief Ověří bezpečný relativní název a rozpozná podporovanou příponu média.
 * @param name Vypůjčené jméno ze ZIPu včetně případného koncového lomítka.
 * @return True pro kandidáta k otevření. Adresáře a ostatní typy se nezobrazují.
 * @throws std::runtime_error Nebezpečný nebo příliš hluboký název. Žádný přístup k systému souborů.
 * @throws std::bad_alloc Při nedostatku paměti. */
bool candidate(const std::string &name) {
    ensure(singleLine(name,1024) && name.find_first_of("\\:")==std::string::npos);
    size_t start=0;
    unsigned depth=0;
    while (start<name.size()) {
        auto slash=name.find('/',start);
        auto part=name.substr(start,slash-start);
        ensure(!part.empty() && part!="." && part!=".." && ++depth<=16);
        if (slash==std::string::npos) break;
        start=slash+1;
    }
    const auto dot=name.rfind('.');
    if (dot==std::string::npos || dot<=start) return false;
    auto ext=name.substr(dot+1);
    for (char &c:ext) if (c>='A' && c<='Z') c=char(c+32);
    for (auto s:{"mzf","m12","mzt","tmz","tzx","tap","wav","aiff","aif","aifc","au","flac","mp3","ogg","oga","opus","caf","w64","rf64"})
        if (ext==s) return true;
    return false;
}
}

Zip::Zip(Bytes data):image(std::move(data)) {
    ensure(image.size()>=22 && image.size()<=128u*1024*1024);
    const auto base=image.data();
    size_t pos=image.size()-22;
    const auto limit=pos>65535 ? pos-65535 : 0;
    for (;;) {
        if (u32(base+pos)==0x06054b50 && pos+22+u16(base+pos+20)==image.size()) break;
        ensure(pos>limit);
        --pos;
    }
    const auto end=base+pos;
    const auto count=u16(end+10);
    const size_t central=u32(end+16);
    ensure(!u32(end+4) && count==u16(end+8) && central<=pos && u32(end+12)==pos-central);
    ensure(count<=4096);
    uint64_t total=0;
    size_t cursor=central;
    std::set<std::string> names;
    std::vector<std::pair<size_t,size_t>> intervals;
    for (unsigned i=0;i<count;++i) {
        ensure(pos-cursor>=46);
        auto p=base+cursor;
        ensure(u32(p)==0x02014b50 && !u16(p+34));
        const auto flags=u16(p+8),method=u16(p+10),len=u16(p+28);
        const auto packed=u32(p+20),size=u32(p+24),crc=u32(p+16);
        ensure(!(flags&~0x080eu) && (method==8 || (!method && size==packed)));
        ensure(size<=128u*1024*1024 && (total+=size)<=512u*1024*1024);
        ensure(len<=1024 && (u32(p+38)>>28)!=10);
        cursor+=46+len+u16(p+30)+u16(p+32);
        ensure(cursor<=pos);
        std::string name(reinterpret_cast<const char *>(p+46),len);
        const bool include=candidate(name);
        ensure(names.insert(name).second);
        const size_t local=u32(p+42);
        ensure(local<=central && central-local>=30);
        auto h=base+local;
        ensure(u32(h)==0x04034b50 && u16(h+6)==flags && u16(h+8)==method && u16(h+26)==len);
        const auto offset=local+30+len+u16(h+28);
        ensure(offset<=central && packed<=central-offset && !std::memcmp(h+30,p+46,len));
        size_t next=offset+packed;
        if (flags&8) {
            ensure(central-next>=12);
            if (u32(base+next)==0x08074b50) next+=4;
            ensure(central-next>=12 && u32(base+next)==crc && u32(base+next+4)==packed &&
                   u32(base+next+8)==size);
            next+=12;
        } else ensure(u32(h+14)==crc && u32(h+18)==packed && u32(h+22)==size);
        intervals.emplace_back(local,next);
        if (include && size) list.push_back({std::move(name),size,unsigned(offset),packed,method,crc});
    }
    ensure(cursor==pos);
    std::sort(intervals.begin(),intervals.end());
    for (size_t i=1;i<intervals.size();++i) ensure(intervals[i-1].second<=intervals[i].first);
    if (list.empty()) throw std::runtime_error(_("No supported tape files in the ZIP archive."));
}

Bytes Zip::extract(size_t index,const std::atomic<bool> &cancel) const {
    ensure(index<list.size());
    if (cancel) throw std::runtime_error(_("Cancelled."));
    const auto &item=list[index];
    const auto source=image.data()+item.offset;
    // Jediný bajt navíc odhalí delší proud i na přesné hranici deklarované délky.
    Bytes out(size_t(item.size)+1);
    constexpr unsigned chunk=65536;
    if (!item.method) {
        for (unsigned i=0;i<item.size;i+=chunk) {
            if (cancel) throw std::runtime_error(_("Cancelled."));
            std::memcpy(out.data()+i,source+i,std::min(item.size-i,chunk));
        }
    } else {
        z_stream stream{};
        ensure(inflateInit2(&stream,-MAX_WBITS)==Z_OK);
        std::unique_ptr<z_stream,decltype(&inflateEnd)> cleanup(&stream,inflateEnd);
        stream.next_in=const_cast<Bytef *>(source);
        stream.next_out=out.data();
        for (;;) {
            if (cancel) throw std::runtime_error(_("Cancelled."));
            if (!stream.avail_in) stream.avail_in=std::min(chunk,item.packed-unsigned(stream.total_in));
            stream.avail_out=std::min(chunk,unsigned(out.size()-stream.total_out));
            const auto code=inflate(&stream,Z_NO_FLUSH);
            ensure(stream.total_out<=item.size);
            if (code==Z_STREAM_END) break;
            ensure(code==Z_OK);
        }
        ensure(stream.total_in==item.packed && stream.total_out==item.size);
    }
    out.resize(item.size);
    ensure(crc32(0,out.data(),item.size)==item.crc);
    if (cancel) throw std::runtime_error(_("Cancelled."));
    return out;
}
} // namespace tape

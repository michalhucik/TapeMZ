/**
 * @file disassembly.cpp
 * @brief Ohraničený dekodér Z80 nad šablonami instrukcí emulátoru.
 */
#include "disassembly.hpp"
#include <algorithm>
#include <cstdio>

namespace tape {
namespace {

/** @brief Šablona bez dynamické paměti. Prázdná položka odkazuje na náhradní dekódování. */
struct Opcode {
    const char *pattern=nullptr; /**< Statický text s @ pro slovo, # pro bajt, % pro relativní cíl a $ pro posun indexu. */
    unsigned kind=0; /**< Nula pro běžnou instrukci, ostatní třídy jsou nestandardní. */
};

/** @brief Neměnné tabulky dasm-z80 podle skupiny prefixů a posledního operačního kódu. */
constexpr Opcode ops[7][256]={
#include "z80/opcodes.inc"
};

/** @brief Přidá číslo ve stylu emulátoru s pevnou šířkou.
 * @param out Cílový text ve výhradním užívání volajícího.
 * @param n Hodnota do FFFFh pro šířku 4, jinak nejvýše FFh.
 * @param digits Počet číslic, 2 nebo 4.
 * @post Připojí znak # a velké hexadecimální číslice.
 * @throws std::bad_alloc Při nedostatku paměti. */
void appendHex(std::string &out,unsigned n,int digits=2) {
    constexpr char hex[]="0123456789ABCDEF";
    out+='#';
    for (int i=digits-1;i>=0;--i) out+=hex[(n>>(4*i))&15];
}

} // namespace

CodeRange codeRange(const Revision &r) {
    CodeRange range;
    if (r.doc->format==TAPE_RAW && r.bytes.size()<=65536) {
        range.size=(unsigned)r.bytes.size();
        return range;
    }
    if (r.selected>=r.doc->count) return {};
    const auto &e=r.doc->entries[r.selected];
    if (e.body_size && e.body && tape_entry_mzf(&e,nullptr,0)) {
        range.offset=(unsigned)(e.body-r.bytes.data());
        range.size=e.body_size;
        range.base=e.header[20]+256u*e.header[21];
        const unsigned exec=e.header[22]+256u*e.header[23];
        if (exec>=range.base && exec-range.base<range.size) range.exec=exec;
        return range;
    }
    const auto zx=zxRecord(*r.doc,r.bytes,r.selected);
    if (!zx.valid || zx.header || !zx.size || zx.stored!=zx.expected) return {};
    range.offset=zx.offset;
    range.size=zx.size;
    if (r.selected && zx.flag==255) {
        const auto h=zxRecord(*r.doc,r.bytes,r.selected-1);
        if (h.valid && h.header && h.stored==h.expected && h.type==3 && h.length==zx.size) range.base=h.first;
    }
    return range;
}

Instruction decodeZ80(const uint8_t *data,size_t size,uint16_t pc) {
    if (!data || !size) return {};
    auto tail=[&]() {
        Instruction row{"DB ",(unsigned)std::min<size_t>(size,4),false,true};
        for (unsigned i=0;i<row.size;++i) {
            if (i) row.text+=',';
            appendHex(row.text,data[i]);
        }
        return row;
    };
    unsigned op=data[0],group=0,cursor=1;
    if (op==0xcb || op==0xed || op==0xdd || op==0xfd) {
        if (size<2) return tail();
        group=op==0xcb ? 1 : op==0xed ? 2 : op==0xdd ? 3 : 4;
        op=data[cursor++];
        if (group>=3) {
            if (op==0xdd || op==0xfd || op==0xed) return {group==3 ? "DD*" : "FD*",1,true,false};
            if (op==0xcb) {
                if (size<4) return tail();
                group+=2;
                op=data[3];
                cursor=4;
            } else if (!ops[group][op].pattern) group=0;
        }
    }
    const auto &entry=ops[group][op];
    if (!entry.pattern) return {"NOP*",cursor,true,false};
    Instruction row;
    row.unusual=entry.kind!=0;
    for (auto p=entry.pattern;*p;++p) {
        if (*p=='@') {
            if (cursor+2>size) return tail();
            appendHex(row.text,data[cursor]+256u*data[cursor+1],4);
            cursor+=2;
        } else if (*p=='#') {
            if (cursor>=size) return tail();
            appendHex(row.text,data[cursor++]);
        } else if (*p=='%') {
            if (cursor>=size) return tail();
            const int d=data[cursor++];
            appendHex(row.text,(uint16_t)(int(pc)+int(cursor)+(d>=128 ? d-256 : d)),4);
        } else if (*p=='$') {
            if (group<5 && cursor>=size) return tail();
            unsigned d=group>=5 ? data[2] : data[cursor++];
            if (d>=128) {
                if (!row.text.empty() && row.text.back()=='+') row.text.back()='-';
                d=256-d;
            }
            appendHex(row.text,d);
        } else row.text+=*p;
    }
    if (row.text.compare(0,4,"RST ")==0) row.text.insert(4,"#");
    row.size=cursor;
    return row;
}

Bytes listingZ80(const uint8_t *data,size_t size,uint16_t pc) {
    if (!data || size>65536u-pc) return {};
    std::string text;
    for (size_t pos=0;pos<size;) {
        const auto address=(uint16_t)(pc+pos);
        const auto inst=decodeZ80(data+pos,size-pos,address);
        char left[24]{};
        std::snprintf(left,sizeof left,"%04X  ",unsigned(address));
        for (unsigned i=0;i<inst.size;++i)
            std::snprintf(left+6+3*i,4,"%02X ",unsigned(data[pos+i]));
        text+=left;
        text.append(1+3*(4-inst.size),' ');
        text+=inst.text;
        text+='\n';
        pos+=inst.size;
    }
    return {text.begin(),text.end()};
}

} // namespace tape

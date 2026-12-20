/**
 * @file test_hex_edit.cpp
 * @brief Pohyb kurzoru, znakové sady a rozepsané změny Hexdumpu bez okna.
 */
#include "tapemz/hex_edit.hpp"
#include <algorithm>
#include <cstdio>

/** @brief Vyhodnotí podmínku právě jednou a při chybě ukončí funkci s číslem řádku. */
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"Hex edit check failed at %d: %s\n",__LINE__,#x); return false; } } while (0)

/** @brief Vytvoří pásku z bajtů.
 * @param bytes Obsah souboru. @param format Formát, RAW ho nechá poznat.
 * @return Revize s platným indexem. */
static tape::Revision opened(tape::Bytes bytes,TapeFormat format=TAPE_RAW) {
    tape::Revision r;
    r.bytes=std::move(bytes);
    r.doc.reset(tape_document_open(r.bytes.data(),uint32_t(r.bytes.size()),format));
    return r;
}

/** @brief Program MZF s tělem 55h. @param size Délka těla nejvýše 255. @return Hlavička 128 B a tělo. */
static tape::Bytes program(unsigned size) {
    tape::Bytes data(128+size,0);
    data[0]=1;
    for (unsigned i=1;i<18;++i) data[i]=0x0d;
    data[1]='A';
    data[18]=uint8_t(size);
    std::fill(data.begin()+128,data.end(),uint8_t(0x55));
    return data;
}

/** @brief Ověří okraje výřezu, stránky a neúplný poslední řádek. @return True při shodě. */
static bool movement() {
    using S=HexStep;
    const unsigned n=35,cols=16,rows=2;
    CHECK(hexTarget(S::Left,0,n,cols,rows)==0 && hexTarget(S::Left,17,n,cols,rows)==16);
    CHECK(hexTarget(S::Right,34,n,cols,rows)==34 && hexTarget(S::Right,15,n,cols,rows)==16);
    CHECK(hexTarget(S::Up,18,n,cols,rows)==2 && hexTarget(S::Up,5,n,cols,rows)==0);
    CHECK(hexTarget(S::Down,2,n,cols,rows)==18 && hexTarget(S::Down,25,n,cols,rows)==34);
    CHECK(hexTarget(S::PageDown,1,n,cols,rows)==33 && hexTarget(S::PageDown,9,n,cols,rows)==34);
    CHECK(hexTarget(S::PageUp,33,n,cols,rows)==1 && hexTarget(S::PageUp,20,n,cols,rows)==0);
    CHECK(hexTarget(S::RowStart,33,n,cols,rows)==32 && hexTarget(S::RowEnd,33,n,cols,rows)==34);
    CHECK(hexTarget(S::RowEnd,3,n,cols,rows)==15 && hexTarget(S::Start,20,n,cols,rows)==0);
    CHECK(hexTarget(S::End,0,n,cols,rows)==34 && hexTarget(S::End,0,1,4,1)==0);
    return true;
}

/** @brief Ověří, že zapsaný znak výpis ukáže stejně a ostatní znaky sada odmítne. @return True při shodě. */
static bool charsets() {
    for (int i=0;i<9;++i) {
        const auto mode=HexCharset(i);
        for (uint32_t c:{' ','.','0','9','A','Z','a','z'}) {
            const auto byte=hexByte(mode,c);
            const bool japanese=mode==HexCharset::JpUtf || mode==HexCharset::JpAscii || mode>=HexCharset::JpCg1;
            CHECK(byte.has_value()==!(japanese && c>='a')); // Japonská sada malá písmena nemá.
            if (!byte) continue;
            if (mode>=HexCharset::EuCg1) continue;
            char shown[8];
            hexCharacter(mode,*byte,shown);
            CHECK(shown[0]==char(c) && !shown[1]);
        }
        CHECK(!hexByte(mode,0x0d) && !hexByte(mode,127) && !hexByte(mode,0x20ac) && !hexByte(mode,0x1f600));
    }
    CHECK(*hexByte(HexCharset::Raw,'a')=='a' && *hexByte(HexCharset::EuUtf,'A')=='A');
    CHECK(*hexByte(HexCharset::EuUtf,'a')!='a' && hexByte(HexCharset::EuCg2,'a')==hexByte(HexCharset::EuUtf,'a'));
    CHECK(!hexByte(HexCharset::Raw,0xe9));
    return true;
}

/** @brief Ověří psaní číslic a znaků, zámky, zahození a zápis v jednom kroku. @return True při shodě. */
static bool typing() {
    const auto source=program(4);
    auto r=opened(source,TAPE_MZF);
    CHECK(r.doc && r.doc->count==1);
    HexEdit edit;
    CHECK(edit.first(r,0,r.bytes.size())==128 && edit.first(r,0,64)==0 && edit.first(r,130,2)==130);
    CHECK(!edit.nibble(r,128,0xa) && edit.low && edit.value(r,128)==0xa5 && edit.changed(128));
    CHECK(edit.nibble(r,128,0xb) && !edit.low && edit.value(r,128)==0xab && r.bytes==source);
    // Původní hodnota změnu zruší.
    CHECK(!edit.nibble(r,128,5) && edit.nibble(r,128,5) && !edit.dirty());
    CHECK(!edit.nibble(r,1,4) && !edit.low && !edit.dirty() && !edit.error.empty());
    edit.moved();
    CHECK(edit.error.empty() && edit.lock(r,1)==tape::ByteLock::Header && edit.lock(r,131)==tape::ByteLock::None);
    CHECK(!edit.nibble(r,132,1) && !edit.character(r,132,'A',HexCharset::Raw));
    CHECK(edit.character(r,130,'A',HexCharset::Raw) && edit.value(r,130)=='A');
    CHECK(!edit.character(r,131,0x20ac,HexCharset::EuUtf) && edit.error.find("\xe2\x82\xac")!=std::string::npos);
    CHECK(!edit.changed(131) && !edit.character(r,0,'A',HexCharset::Raw));
    CHECK(!edit.nibble(r,131,1) && edit.low);
    edit.revert();
    CHECK(!edit.dirty() && !edit.low && edit.value(r,130)==0x55);
    CHECK(edit.character(r,128,'X',HexCharset::Raw) && edit.character(r,131,'Y',HexCharset::Raw));
    edit.active=edit.requested=true;
    CHECK(edit.write(r) && !edit.dirty() && edit.active && !edit.requested);
    CHECK(r.bytes[128]=='X' && r.bytes[131]=='Y' && r.travel(false) && r.bytes==source && !r.undoable());
    CHECK(!edit.write(r) && !edit.error.empty() && r.bytes==source);
    // Změny patří jen revizi, ve které vznikly.
    CHECK(edit.character(r,128,'X',HexCharset::Raw) && r.travel(true));
    edit.sync(r);
    CHECK(!edit.dirty() && edit.value(r,131)=='Y');
    return true;
}

/** @brief Ověří záznam ZX s XOR a nehrané bity bloku 14h. @return True při shodě. */
static bool records() {
    auto zx=opened({4,0,255,1,2,255^1^2},TAPE_TAP);
    HexEdit edit;
    CHECK(edit.lock(zx,0)==tape::ByteLock::Header && edit.lock(zx,5)==tape::ByteLock::Checksum);
    CHECK(edit.lock(zx,6)==tape::ByteLock::Structure);
    CHECK(!edit.nibble(zx,3,7) && edit.nibble(zx,3,0) && edit.write(zx));
    CHECK(zx.bytes==tape::Bytes({4,0,255,0x70,2,255^0x70^2}) && zx.doc->entries[0].status==TAPE_OK);
    auto pure=opened({'Z','X','T','a','p','e','!',0x1a,1,20,0x14,87,3,174,6,4,0,0,2,0,0,0x11,0x55});
    CHECK(pure.doc->count==1 && edit.lock(pure,9)==tape::ByteLock::Structure);
    CHECK(edit.first(pure,0,pure.bytes.size())==21);
    CHECK(!edit.nibble(pure,22,0xc) && edit.low && !edit.nibble(pure,22,6) && !edit.error.empty());
    CHECK(edit.value(pure,22)==0xc5 && edit.low && edit.nibble(pure,22,5) && edit.write(pure) && pure.bytes[22]==0xc5);
    return true;
}

/** @brief Spustí všechny kontroly. @return Nula po úspěchu, jinak jedna a řádek chyby na stderr. */
int main() {
    if (!movement() || !charsets() || !typing() || !records()) return 1;
    std::puts("Hex edit checks passed");
    return 0;
}

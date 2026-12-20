/**
 * @file test_tape_revision.cpp
 * @brief Transakce, stránkování TLV, zachování cizích metadat, historie, úpravy 28h, 33h a 35h a relativní cíle po strukturálních úpravách.
 */
#include "libs/tape_ops/revision.hpp"
#include "libs/tape_ops/session.hpp"
#include "libs/tape_ops/catalog.hpp"
#include "libs/tape_ops/print.hpp"
#include "libs/tape_ops/disassembly.hpp"
#include "libs/tape_ops/basic_listing.hpp"
#include <iostream>
#include "libs/tape_ops/find.hpp"
#include "libs/tape_ops/flow.hpp"
#include "libs/tape_ops/blocks.hpp"
#include "libs/tmz/tmz_mzt.h"
#include <algorithm>
#include "libs/tmz/tmz_tlv.h"
#include "libs/tmz/tmz_blocks.h"
#include "libs/tmz/tmz_profile.h"
#include "libs/mzf/mzf_tools.h"
#include <cstdio>
#include <stdexcept>
using namespace tape;

/** @brief Při selhání jednou vyhodnocené podmínky vrátí z testu jedna. */
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"Check failed at line %d: %s\n",__LINE__,#x); return 1; } } while (0)

/**
 * @brief Připraví novou revizi nad testovacími daty.
 * @param data Bajty zdroje, předají se výsledku.
 * @param hint Typ zdroje bez signatury.
 * @return Dokument s vlastním indexem.
 * @throws std::runtime_error Při chybě otevření.
 */
static Revision openTape(Bytes data,TapeFormat hint=TAPE_RAW) {
    Revision r;
    r.bytes = std::move(data);
    r.doc.reset(tape_document_open(r.bytes.data(),(uint32_t)r.bytes.size(),hint));
    if (!r.doc) throw std::runtime_error("Cannot index test data");
    return r;
}

/**
 * @brief Zapíše pojmenovaný hexadecimální vzorek na standardní výstup integračního testu.
 * @param name Platný krátký název bez mezer, zapůjčený po dobu volání.
 * @param data Zapůjčené bajty celé pásky. Chybu výstupu zjistí porovnání v testu.
 */
static void emitCase(const char *name,const Bytes &data) {
    std::printf("%s ",name);
    for (auto byte:data) std::printf("%02x",(unsigned)byte);
    std::puts("");
}

/**
 * @brief Prověří převody 40h a 41h, vlastní pulzy, návrh střihu TMZ, poměry, časování 11h a návrat v historii.
 * @param emit Při pravdě zapíše výsledky pro porovnání s tmzedit na stdout.
 * @return Nula při úspěchu nebo jedna po vypsání porušené podmínky.
 */
static int editorCases(bool emit) {
    Bytes raw{'T','a','p','e','M','Z','!',0x1a,1,1,0x40,137,0,0,0,2,0,0xe8,3,1,'X',13};
    raw.resize(19+128);
    raw[19+18]=3;
    raw[19+127]=0xa5;
    raw.insert(raw.end(),{3,0,0x41,0x42,0xc9});
    auto r=openTape(raw);
    std::string err;
    CHECK(r.doc->count==1 && r.doc->entries[0].status==TAPE_OK);
    if (emit) emitCase("original",raw);
    CHECK(r.patchByte(2,0,false) && r.bytes.back()==0 && r.travel(false) && r.bytes==raw);
    CHECK(legacyRecording(r,0,1,false,err).empty() && !err.empty());
    CHECK(!legacySpeedAllowed(3,2) && !legacySpeedAllowed(7,1) && !legacySpeedAllowed(0,0));
    CHECK(!legacySpeedAllowed(4,7) && !legacySpeedAllowed(5,5) && !legacySpeedAllowed(6,1));
    struct Sample { const char *name; int format; int speed; };
    for (auto sample : {Sample{"fastipl",2,2},Sample{"fsk",4,5},Sample{"slow",5,2},
                        Sample{"direct",6,0},Sample{"turbo",1,2}}) {
        auto block=legacyRecording(r,sample.format,sample.speed,false,err);
        CHECK(err.empty() && block.size()==157 && block[0]==0x41);
        CHECK(block[7]==sample.format && block[8]==(sample.format==6 ? 1 : sample.speed) && block[13]==0xe8 && block[14]==3);
        CHECK(std::equal(raw.begin()+19,raw.end(),block.begin()+24));
        CHECK(r.edit(Action::Replace,block));
        if (emit) emitCase(sample.name,r.bytes);
        CHECK(r.travel(false) && r.bytes==raw);
    }
    CHECK(r.travel(true));
    auto extended=r.bytes;
    for (int input=0;input<2;++input) {
        const auto &before=input ? extended : raw;
        auto rec=openTape(before);
        std::array<int,4> lengths{4981,4982,2493,2494};
        CHECK(legacyRecording(rec,4,0,true,err,&lengths).empty());
        CHECK(legacyRecording(rec,0,1,true,err,&lengths).empty());
        for (auto bad : {-1,0,65536}) {
            auto invalid=lengths;
            invalid[2]=bad;
            CHECK(legacyRecording(rec,1,0,true,err,&invalid).empty());
        }
        for (int format=0;format<=2;++format) {
            auto block=legacyRecording(rec,format,0,false,err,&lengths);
            CHECK(block.size()==157 && block[7]==format && block[8]==0);
            for (int i=0;i<4;++i) CHECK(block[15+2*i]+256*block[16+2*i]==lengths[i]);
            CHECK(rec.edit(Action::Replace,block));
            auto name="pulse"+std::to_string(input)+std::to_string(format);
            if (emit) emitCase(name.c_str(),rec.bytes);
            CHECK(legacyRecording(rec,format,0,false,err,&lengths).empty() && !err.empty());
            CHECK(rec.travel(false) && rec.bytes==before);
        }
        for (int speed=2;speed<=9;++speed) {
            auto block=legacyRecording(rec,0,speed,false,err);
            CHECK(block.size()==157 && block[7]==0 && block[8]==speed);
            CHECK(rec.edit(Action::Replace,block));
            auto name="ratio"+std::to_string(input)+std::to_string(speed);
            if (emit) emitCase(name.c_str(),rec.bytes);
            CHECK(rec.travel(false) && rec.bytes==before);
        }
    }
    CHECK(r.patchByte(1,0,false) && r.bytes[r.bytes.size()-2]==0 && r.travel(false) && r.bytes==extended);
    auto direct=legacyRecording(r,6,0,false,err);
    CHECK(direct.size()==157 && direct[7]==6 && direct[8]==2);
    CHECK(r.edit(Action::Replace,direct));
    if (emit) emitCase("direct41",r.bytes);
    CHECK(r.travel(false) && r.bytes==extended);
    CHECK(r.edit(Action::Replace,legacyRecording(r,0,1,false,err)) && r.bytes==raw);
    if (emit) emitCase("normal",r.bytes);
    auto pair=openTape(raw);
    CHECK(pair.edit(Action::Append,Bytes(extended.begin()+10,extended.end())));
    if (emit) emitCase("merge",pair.bytes);
    Progress cutProgress;
    CHECK(balancedCut(pair.bytes,TAPE_TMZ,cutProgress)==1);
    auto parts=split(pair,1);
    CHECK(parts.error.empty() && parts.a==raw && parts.b==extended);
    if (emit) { emitCase("first",parts.a); emitCase("second",parts.b); }
    pair.selected=1;
    CHECK(pair.edit(Action::Up));
    if (emit) emitCase("move",pair.bytes);
    CHECK(pair.edit(Action::Remove) && pair.bytes==raw);
    if (emit) emitCase("remove",pair.bytes);
    CHECK(pair.edit(Action::Append,{0x30,3,'M','Z','!'}));
    if (emit) emitCase("add-text",pair.bytes);
    CHECK(pair.edit(Action::Append,{0x31,7,3,'R','U','N'}));
    if (emit) emitCase("add-message",pair.bytes);
    auto info=archiveBlock({{0,"Program"},{2,"Author"}});
    CHECK(pair.edit(Action::Prepend,info) && pair.selected==0 && pair.bytes[10]==0x32);
    if (emit) emitCase("archive-info",pair.bytes);
    CHECK(pair.edit(Action::Replace,archiveBlock({{0,"New"}})));
    if (emit) emitCase("update",pair.bytes);
    CHECK(pair.travel(false) && pair.travel(false) && pair.doc->count==3 && pair.bytes[10]==0x40);
    extended[25]=123;
    auto custom=openTape(extended);
    CHECK(legacyRecording(custom,0,1,false,err).empty() && !err.empty());
    CHECK(custom.bytes==extended && legacyRecording(custom,0,1,true,err)==Bytes(raw.begin()+10,raw.end()));
    extended[19]=12;
    extended[33]=1;
    auto flags=openTape(extended);
    auto kept=legacyRecording(flags,0,1,true,err);
    CHECK(kept.size()==157 && kept[0]==0x41 && kept[9]==12 && kept[23]==1 && kept[15]==0);
    for (bool zx : {false,true}) {
        Bytes source=zx ? Bytes{'Z','X','T','a','p','e','!',0x1a,1,20} :
                          Bytes{'T','a','p','e','M','Z','!',0x1a,1,1};
        source.insert(source.end(),{0x11,120,8,155,2,223,2,87,3,174,6,0x33,0x10,8,0x34,0x12,3,0,0,255,1,254});
        auto image=openTape(source);
        const std::string prefix=zx ? "tzx11" : "tmz11";
        if (emit) emitCase(prefix.c_str(),source);
        auto fields=timingFields(image);
        CHECK(fields.size()==8 && !sinclairTiming(fields,0) && !sinclairTiming(fields,2400) && fields[0].value==2168);
        for (auto rate:sinclairRates) {
            CHECK(sinclairTiming(fields,rate));
            auto block=modifyTiming(image,fields,err);
            CHECK(block.size()==22 && std::equal(block.begin()+11,block.end(),source.begin()+21));
            CHECK(image.edit(Action::Replace,block));
            if (emit) emitCase((prefix+std::to_string(rate)).c_str(),image.bytes);
            CHECK(image.travel(false) && image.bytes==source);
        }
        fields.back().offset=13;
        CHECK(!sinclairTiming(fields,1381));
    }
    return 0;
}

/**
 * @brief Porovná všechny neprázdné výběry šesti bloků TAP a všech sedm míst vložení.
 * @return Nula při shodě pořadí bajtů, identit a původu po přesunu i v historii, jinak jedna.
 * @pre Test běží samostatně bez souborů.
 * @post Vstupy zůstávají v paměti pouze po dobu testu.
 * @throws std::runtime_error Pokud nelze vytvořit index TAP.
 */
static int reorderRows() {
    Bytes raw;
    for (uint8_t i=1;i<=6;++i) raw.insert(raw.end(),{2,0,i,i});
    auto r=openTape(raw,TAPE_TAP);
    CHECK(r.bindSource("order.tap",fingerprint(raw)));
    CHECK(!r.moveRows({},0) && !r.moveRows({0},7) && !r.moveRows({6},0) && !r.moveRows({1,1},0));
    for (unsigned mask=1;mask<64;++mask) for (unsigned gap=0;gap<=6;++gap) {
        std::vector<unsigned> selected,order;
        for (unsigned i=6;i--;) if (mask & (1u<<i)) selected.push_back(i);
        for (unsigned i=0;i<gap;++i) if (!(mask & (1u<<i))) order.push_back(i);
        unsigned first=order.size();
        for (unsigned i=0;i<6;++i) if (mask & (1u<<i)) order.push_back(i);
        for (unsigned i=gap;i<6;++i) if (!(mask & (1u<<i))) order.push_back(i);
        Bytes expected;
        for (auto i:order) expected.insert(expected.end(),raw.begin()+4*i,raw.begin()+4*i+4);
        r.selected=selected.front();
        CHECK(r.moveRows(selected,gap)==(raw!=expected));
        CHECK(r.bytes==expected);
        if (raw==expected) { CHECK(!r.undoable()); continue; }
        for (int pass=0;pass<2;++pass) {
            CHECK(r.selected==first && r.bytes==expected);
            for (unsigned i=0;i<6;++i) CHECK(r.entryId(i)==order[i]+1 && r.origin(i).offset==4*order[i]);
            CHECK(r.travel(false) && !r.undoable() && r.bytes==raw && r.selected==selected.front());
            for (unsigned i=0;i<6;++i) CHECK(r.entryId(i)==i+1 && r.origin(i).offset==4*i);
            if (!pass) CHECK(r.travel(true));
        }
    }
    return 0;
}

/**
 * @brief Prověří všechny neprázdné výběry šesti řádků a hromadné mazání v TZX.
 * @return Nula při shodě dat, původu i historie, jinak jedna a diagnostika na stderr.
 * @pre Syntetická data, není nutný přístup k souborům.
 * @post Vyzkouší také návrat celé vnořené skupiny a ochranu cíle skoku.
 * @throws std::runtime_error Pokud nelze vytvořit index vstupu.
 */
static int removeSelection() {
    Bytes raw;
    for (uint8_t i=1;i<=6;++i) raw.insert(raw.end(),{2,0,i,i});
    auto r=openTape(raw,TAPE_TAP);
    CHECK(r.bindSource("remove.tap",fingerprint(raw)));
    CHECK(!r.removeRows({}) && !r.removeRows({1,1}) && !r.removeRows({0,6}));
    for (unsigned mask=1;mask<64;++mask) {
        Bytes expected;
        std::vector<unsigned> selected,kept;
        for (unsigned i=0;i<6;++i) {
            if (mask & (1u<<i)) selected.push_back(i);
            else {
                kept.push_back(i);
                expected.insert(expected.end(),raw.begin()+4*i,raw.begin()+4*i+4);
            }
        }
        std::reverse(selected.begin(),selected.end());
        r.selected=selected.front();
        CHECK(r.removeRows(selected)==!expected.empty());
        if (expected.empty()) { CHECK(!r.undoable() && r.bytes==raw); continue; }
        for (int pass=0;pass<2;++pass) {
            CHECK(r.bytes==expected && r.doc->count==kept.size());
            CHECK(r.selected==std::min(selected.back(),unsigned(kept.size()-1)));
            for (unsigned i=0;i<kept.size();++i)
                CHECK(r.entryId(i)==kept[i]+1 && r.origin(i).offset==4*kept[i]);
            CHECK(r.travel(false) && !r.undoable() && r.bytes==raw && r.selected==selected.front());
            for (unsigned i=0;i<6;++i) CHECK(r.entryId(i)==i+1 && r.origin(i).offset==4*i);
            if (!pass) CHECK(r.travel(true));
        }
    }
    Bytes group{'Z','X','T','a','p','e','!',0x1a,1,20,
        0x23,6,0,0x21,1,'A',0x24,2,0,0x20,77,0,0x25,0x22,0x20,88,0};
    for (bool tmz:{false,true}) {
        auto source=group;
        if (tmz) {
            const Bytes header{'T','a','p','e','M','Z','!',0x1a,1,1};
            std::copy(header.begin(),header.end(),source.begin());
        }
        auto image=openTape(source);
        image.selected=1;
        CHECK(!image.edit(Action::Replace,{0x24,2,0}) && !image.edit(Action::Replace,{0x21,2,'X'}));
        CHECK(!image.edit(Action::Replace,{0x21,1,0}) && !image.edit(Action::Replace,{0x21,0}));
        CHECK(image.edit(Action::Replace,{0x21,3,'A','#','#'}));
        CHECK(image.doc->entries[2].offset==18 && image.bytes[11]==6 && image.entryId(1)==2);
        image.selected=2;
        auto params=timingFields(image);
        CHECK(params.size()==1 && params.front().value==2);
        CHECK(!image.edit(Action::Replace,{0x24,0,0}) && !image.edit(Action::Replace,{0x21,1,'X'}));
        std::string err;
        params[0].value=65535;
        CHECK(image.edit(Action::Replace,modifyTiming(image,params,err)) && image.entryId(2)==3);
        auto expected=source;
        expected[14]=3;
        expected[17]=expected[18]=255;
        expected.insert(expected.begin()+16,2,'#');
        CHECK(image.bytes==expected && image.travel(false) && image.travel(false) && image.bytes==source);
        CHECK(image.travel(true) && image.travel(true) && image.bytes==expected);
        source[15]=0x80;
        auto binary=openTape(source);
        binary.selected=1;
        CHECK(!binary.edit(Action::Replace,{0x21,1,'X'}) && binary.bytes==source);
    }
    auto tape=openTape(group);
    CHECK(!tape.removeRows({1,5}) && !tape.removeRows({3,6}) && !tape.removeRows({0}));
    CHECK(tape.bytes==group && !tape.undoable());
    CHECK(tape.removeRows({1,2,3,4,5}) && tape.entryId(1)==7 && tape.bytes[11]==1);
    CHECK(tape.travel(false) && tape.bytes==group && tape.entryId(3)==4);
    CHECK(tape.travel(true) && tape.doc->count==2 && tape.entryId(1)==7);
    auto empty=openTape(Bytes(group.begin(),group.begin()+10));
    CHECK(empty.edit(Action::Append,Bytes(group.begin()+13,group.end())));
    CHECK(empty.removeRows({0,1,2,3,4,5}) && !empty.doc->count);
    CHECK(empty.travel(false) && empty.doc->count==6 && empty.entryId(5)==6);
    return 0;
}

/**
 * @brief Přesune dvě různě dlouhé skupiny, z nichž jedna obsahuje smyčku.
 * @return Nula při zachování cílů, identit a původu, jinak jedna s diagnostikou.
 * @pre Test běží samostatně nad syntetickým TZX, nevyžaduje soubory.
 * @post Zkontroluje oba směry historie i odmítnutí neúplných skupin a přetečení skoku.
 * @throws std::runtime_error Pokud nelze vytvořit index vstupu.
 */
static int groupMoves() {
    const Bytes header{'Z','X','T','a','p','e','!',0x1a,1,20};
    Bytes tape=header;
    tape.insert(tape.end(),{0x23,1,0,
        0x21,1,'A',0x24,2,0,0x20,77,0,0x25,0x22,
        0x21,1,'B',0x20,88,0,0x22,0x20,99,0,
        0x28,9,0,2,0xf7,255,1,'A',0xfc,255,1,'B'});
    auto r=openTape(tape);
    CHECK(r.doc->count==11 && r.bindSource("nested.tzx",fingerprint(tape)));
    r.selected=2;
    CHECK(r.moveSpan()==3 && !r.edit(Action::Up) && !r.edit(Action::Down) && !r.undoable());
    r.selected=1;
    CHECK(!r.edit(Action::Up) && r.moveSpan()==5 && !r.edit(Action::Remove));
    CHECK(r.edit(Action::Down) && r.selected==4 && r.moveSpan()==5);
    auto links=controlFlow(r);
    CHECK(links.size()==4 && links.front().to==4 && links[2].to==4 && links[3].to==1);
    const auto moved=r.bytes;
    auto drag=openTape(tape);
    CHECK(!drag.moveRows({1,3,5},9) && !drag.moveRows({0},9) && !drag.moveRows({3},9));
    CHECK(!drag.undoable() && drag.bytes==tape);
    CHECK(drag.moveRows({5,4,3,2,1},9) && drag.bytes==moved && drag.selected==4);
    CHECK(drag.travel(false) && drag.bytes==tape && drag.travel(true) && drag.bytes==moved);
    const unsigned ids[]={1,7,8,9,2,3,4,5,6,10,11};
    for (unsigned i=0;i<11;++i) CHECK(r.entryId(i)==ids[i]);
    CHECK(r.origin(4).offset==13 && r.origin(1).offset==24);
    CHECK(r.travel(false) && r.bytes==tape && r.selected==1);
    for (unsigned i=0;i<11;++i) CHECK(r.entryId(i)==i+1);
    CHECK(r.travel(true) && r.bytes==moved && r.selected==4);
    for (unsigned i=0;i<11;++i) CHECK(r.entryId(i)==ids[i]);
    CHECK(r.edit(Action::Down) && r.selected==5 && r.entryId(5)==2);
    CHECK(r.edit(Action::Up) && r.bytes==moved && r.selected==4);
    CHECK(r.edit(Action::Up) && r.bytes==tape && r.selected==1);
    CHECK(r.travel(false) && r.bytes==moved && r.entryId(4)==2);

    Bytes bad=header;
    bad.insert(bad.end(),{0x21,1,'A',0x20,1,0,0x25});
    auto invalid=openTape(bad);
    CHECK(!invalid.edit(Action::Down) && !invalid.undoable() && invalid.bytes==bad);
    bad.pop_back();
    auto missing=openTape(bad);
    CHECK(!missing.moveSpan() && !missing.edit(Action::Down) && missing.bytes==bad);

    Bytes far=header;
    far.insert(far.end(),{0x23,255,127});
    for (unsigned i=1;i<32767;++i) far.insert(far.end(),{0x20,1,0});
    far.insert(far.end(),{0x21,1,'A',0x20,2,0,0x22,0x20,3,0});
    auto edge=openTape(far);
    edge.selected=32767;
    CHECK(edge.moveSpan()==3 && !edge.edit(Action::Down) && !edge.undoable() && edge.bytes==far);
    CHECK(edge.edit(Action::Up) && edge.bytes[11]==254 && edge.bytes[12]==127);
    return 0;
}

/**
 * @brief Prověří původ ve třech dokumentech včetně zániku původního vlastníka.
 * @pre Používá pouze syntetické TAP bez přístupu k souborům.
 * @return Nula při shodě dat, jinak jedna a zpráva na stderr.
 * @post Uvolní všechny záznamy i sdílené popisy zdrojů.
 * @throws std::runtime_error Pokud nelze vytvořit index vstupu.
 */
static int origins() {
    const Bytes first{2,0,1,1,2,0,2,2},second{2,0,3,3};
    auto dst=openTape(second,TAPE_TAP);
    CHECK(dst.bindSource("B.tap",fingerprint(second)));
    {
        auto src=openTape(first,TAPE_TAP);
        CHECK(!src.bindSource("A.tap",""));
        CHECK(src.bindSource("A.tap",fingerprint(first)));
        CHECK(!src.bindSource("C.tap",fingerprint(second)));
        auto bad=src.origin(1);
        bad.size=UINT64_MAX;
        CHECK(!bad.valid() && bad.read(first).empty());
        CHECK(!dst.edit(Action::Insert,first,{bad,src.origin(0)}) && dst.bytes==second);
        CHECK(!dst.edit(Action::Insert,first,{src.origin(1)}) && !dst.undoable());
        CHECK(dst.edit(Action::Insert,first,{src.origin(0),src.origin(1)}));
    }
    CHECK(dst.origin(0).read(second)==second && dst.origin(1).offset==0);
    CHECK(dst.origin(2).source->path=="A.tap" && dst.origin(2).offset==4);
    auto modified=first;
    modified[0]^=1;
    CHECK(dst.origin(2).read(modified).empty());
    dst.selected=2;
    CHECK(dst.edit(Action::Up) && dst.origin(1).offset==4);
    CHECK(dst.edit(Action::Duplicate) && dst.origin(2).offset==4);
    CHECK(dst.edit(Action::Replace,second) && dst.origin(2).read(first)==Bytes(first.begin()+4,first.end()));
    auto another=openTape(first,TAPE_TAP);
    CHECK(another.edit(Action::Append,second,{dst.origin(2)}));
    CHECK(another.origin(2).source==dst.origin(2).source && !another.origin(0).valid());
    CHECK(dst.edit(Action::Remove) && dst.origin(2).offset==0);
    CHECK(dst.travel(false) && dst.origin(2).offset==4);
    for (int i=0;i<4;++i) CHECK(dst.travel(false));
    CHECK(dst.bytes==second && dst.origin(0).read(second)==second && !dst.origin(1).valid());
    CHECK(dst.travel(true) && dst.origin(2).offset==4);
    return 0;
}

/**
 * @brief Porovná identity po přesunu, kopii, odbočení historie a opětovném vložení.
 * @pre Používá výhradně vlastní syntetická data ZX TAP a TZX v paměti.
 * @return Nula při shodě, jinak jedna a zpráva na stderr.
 * @post Veškeré revize se uvolní i při předčasném návratu.
 * @throws std::runtime_error Pokud nelze vytvořit index vstupu.
 */
static int identities() {
    const Bytes pair{2,0,1,1,2,0,2,2};
    auto r=openTape(pair,TAPE_TAP);
    const auto a=r.entryId(0),b=r.entryId(1);
    CHECK(a && b && a!=b && !r.entryId(2));
    CHECK(r.edit(Action::Down) && r.entryId(0)==b && r.entryId(1)==a);
    CHECK(r.edit(Action::Duplicate));
    const auto c=r.entryId(2);
    CHECK(c && c!=a && c!=b);
    CHECK(r.edit(Action::Replace,{2,0,3,3}) && r.entryId(2)==c);
    CHECK(r.edit(Action::Remove) && !r.entryId(2));
    CHECK(r.travel(false) && r.entryId(2)==c);
    CHECK(r.travel(false) && r.entryId(2)==c);
    CHECK(r.travel(false) && !r.entryId(2));
    CHECK(r.travel(true) && r.entryId(2)==c);
    CHECK(r.travel(false) && r.travel(false) && r.bytes==pair && r.entryId(0)==a);
    CHECK(r.edit(Action::Prepend,pair) && !r.redoable());
    const auto d=r.entryId(0),e=r.entryId(1);
    CHECK(d>c && e>d && r.entryId(2)==a && r.entryId(3)==b);
    CHECK(r.travel(false) && r.entryId(0)==a && r.entryId(1)==b);
    CHECK(r.travel(true) && r.entryId(0)==d && r.entryId(1)==e);
    CHECK(!r.edit(Action::Up) && r.entryId(0)==d);
    auto single=openTape({2,0,1,1},TAPE_TAP);
    CHECK(!single.edit(Action::Remove) && single.entryId(0)==1);
    auto container=openTape({'Z','X','T','a','p','e','!',0x1a,1,20,0x20,1,0});
    CHECK(container.edit(Action::Remove) && !container.entryId(0));
    CHECK(container.edit(Action::Append,{0x20,1,0}) && container.entryId(0)>1);
    CHECK(container.travel(false) && container.travel(false) && container.entryId(0)==1);
    return 0;
}

/**
 * @brief Projde všechny skupiny operačních kódů a jejich zkrácené konce.
 * @param dump Vypsat řádky pro porovnání s dekodérem mz800new.
 * @return Nula po ověření, jedna při první neshodě. Může vyhodit výjimku alokace.
 * @pre Samostatný běh testu, výhradní přístup ke standardnímu výstupu.
 * @post Nečte ani nemění soubory.
 */
static int instructions(bool dump) {
    constexpr uint8_t prefix[]={0,0xcb,0xed,0xdd,0xfd,0xdd,0xfd};
    for (unsigned g=0;g<7;++g) for (unsigned op=0;op<256;++op) {
        Bytes code{0xa5,0x83,0xf2,0x18};
        if (g) code[0]=prefix[g];
        if (g>=5) code[1]=0xcb;
        code[g>=5 ? 3 : g ? 1 : 0]=(uint8_t)op;
        auto row=decodeZ80(code.data(),code.size(),0x8100);
        CHECK(!row.truncated && row.size>=1 && row.size<=4 && !row.text.empty());
        for (size_t n=1;n<row.size;++n) {
            Bytes shortCode(code.begin(),code.begin()+n);
            auto tail=decodeZ80(shortCode.data(),n,0x8100);
            CHECK(tail.truncated && tail.size==n && tail.text.find("DB ")==0);
        }
        if (dump) std::printf("%02X%02X%02X%02X %u %s\n",code[0],code[1],code[2],code[3],row.size,row.text.c_str());
    }
    Bytes code{0x18,0xfe,0xdd,0x36,0x80,0x7f,0xfd,0xcb,1,0xc0,0xc3,0x10};
    CHECK(decodeZ80(code.data(),2,0xfffe).text=="JR #FFFE");
    CHECK(decodeZ80(code.data()+2,4,0).text=="LD (IX-#80),#7F");
    CHECK(decodeZ80(code.data()+6,4,0).text=="SET 0,(IY+#01),B");
    CHECK(decodeZ80(code.data()+10,2,0).text=="DB #C3,#10");
    CHECK(!decodeZ80(nullptr,5,0).size && !decodeZ80(code.data(),0,0).size);
    CHECK(listingZ80(code.data(),code.size(),0xfff5).empty());
    auto listing=listingZ80(code.data(),code.size(),0xfff4);
    CHECK(std::count(listing.begin(),listing.end(),'\n')==4);
    return 0;
}

/** @brief Zkontroluje syntaxi i porušenou délku programu 1Z-016.
 * @return Nula při shodě, jinak jedna a zpráva na standardní chybový výstup. */
static int basicCases() {
    Bytes raw(128);
    raw[0]=5;
    raw[1]='A';
    raw[2]=13;
    auto line=[&](uint8_t number,Bytes data) {
        raw.insert(raw.end(),{uint8_t(data.size()+5),0,number,0});
        raw.insert(raw.end(),data.begin(),data.end());
        raw.push_back(0);
    };
    line(10,{0x97,32,0x80,'#','#'});
    line(20,{0x8d,32,'I',0xf4,21,129,0,0,0,0,32,0xe0,32,21,132,32,0,0,0});
    line(30,{0x8f,32,'"',0x80,'"',';',255,128,'(',21,128,0,0,0,0,')'});
    line(40,{0x94,'"',':','"',0x81,':',254,144,32,17,0,208,':',128,32,11,0,1});
    line(50,{0xfe,0xff,0xff});
    raw.insert(raw.end(),{0,0});
    raw[18]=uint8_t(raw.size()-128);
    auto r=openTape(raw,TAPE_MZF);
    auto listing=basicListing(r);
    CHECK(listing.lines.size()==5 && listing.escaped==6);
    CHECK(listing.lines[0].offset==128 && listing.lines[0].size==10);
    CHECK(listing.lines[0].text=="10 REM {80}##");
    CHECK(listing.lines[1].text=="20 FOR I=1 TO 10");
    CHECK(listing.lines[2].text=="30 PRINT \"{80}\";INT(0.5)");
    CHECK(listing.lines[3].text=="40 DATA\":\"{81}:COLOR $D000:GOTO 256");
    CHECK(listing.lines[4].text=="50 {FE}{FF}{FF}");
    CHECK(listing.text().back()==10 && r.bytes==raw);
    for (size_t i:{size_t(0),size_t(128),size_t(137),raw.size()-1}) {
        auto bad=raw;
        bad[i]=1;
        CHECK(basicListing(openTape(bad,TAPE_MZF)).text().empty());
    }
    for (size_t n=129;n<raw.size();++n) {
        Bytes shortFile(raw.begin(),raw.begin()+n);
        shortFile[18]=uint8_t(n-128);
        CHECK(basicListing(openTape(shortFile,TAPE_MZF)).lines.empty());
    }
    return 0;
}

/** @brief Čte po řádcích úplné obrazy MZF v hexadecimálním tvaru a vypisuje jejich náhledy.
 * @pre Vstup i výstup jsou textové proudy vlastněné volajícím.
 * @return Nula po posledním obrazu, jedna při porušeném rozsahu nebo formátu. */
static int basicStream() {
    std::string hex;
    while (std::getline(std::cin,hex)) {
        CHECK(hex.size()%2==0);
        Bytes data;
        auto digit=[](char c){ return c>='0' && c<='9' ? c-'0' : c>='a' && c<='f' ? c-'a'+10 : -1; };
        for (size_t i=0;i<hex.size();i+=2) {
            int a=digit(hex[i]),b=digit(hex[i+1]);
            CHECK(a>=0 && b>=0);
            data.push_back(uint8_t(16*a+b));
        }
        auto listing=basicListing(openTape(std::move(data),TAPE_MZF));
        unsigned pos=128;
        for (const auto &line:listing.lines) {
            CHECK(pos==line.offset && line.size>=5);
            pos+=line.size;
        }
        if (!listing.lines.empty()) CHECK(pos+2==hex.size()/2);
        emitCase("basic",listing.text());
    }
    return 0;
}

/**
 * @brief Porovná maskované hledání s přímým porovnáním ve výřezu včetně přenosu mezi 64bitovými slovy.
 * @pre Nevyžaduje soubory ani inicializaci SDL.
 * @return Nula při shodě, jinak jedna a zpráva na stderr.
 * @post Nemění stav programu, kontroluje oba směry i oběh přes krajní pozice.
 */
static int maskedSearch() {
    Bytes bits;
    auto key=hexPattern("a? ?? ?F 01",&bits);
    CHECK(key==Bytes({160,0,15,1}) && bits==Bytes({240,0,15,255}));
    CHECK(hexPattern("??").empty() && hexPattern("?? ?",&bits).empty() && bits.empty());
    CHECK(hexPattern("?? !0",&bits).empty() && bits.empty());
    CHECK(!findMasked(key,0,4,key,bits,{},false));
    CHECK(!findMasked(key,2,3,{0},{0},{},true));
    CHECK(!findMasked(Bytes(129),0,129,Bytes(129),Bytes(129),{},false));
    for (unsigned n:{1u,2u,3u,63u,64u,65u,66u,127u,128u}) {
        Bytes data(401),pattern(n),mask(n);
        for (size_t i=0;i<data.size();++i) data[i]=uint8_t(i*119+41);
        for (unsigned i=0;i<n;++i) {
            pattern[i]=data[i+7];
            mask[i]=uint8_t((i*3%4)*85);
            data[i+211]=pattern[i]^uint8_t(~mask[i]);
        }
        std::vector<size_t> hits;
        for (size_t i=5;i+n<=397;++i) {
            bool ok=true;
            for (size_t j=0;j<n && ok;++j) ok=((data[i+j]^pattern[j])&mask[j])==0;
            if (ok) hits.push_back(i);
        }
        CHECK(hits.size()>=2);
        for (bool back:{false,true}) {
            if (back) std::reverse(hits.begin(),hits.end());
            std::optional<size_t> current;
            for (size_t j=0;j<=hits.size();++j) {
                current=findMasked(data,5,392,pattern,mask,current,back);
                CHECK(current==hits[j%hits.size()]);
            }
        }
        CHECK(!findMasked(data,5,n-1,pattern,mask,{},false));
    }
    Bytes split{0xaf,0xff,0x01,0x5f,0xaf};
    CHECK(findMasked(split,0,5,{0xa0,15},{240,15},2,false)==0);
    CHECK(!findMasked(split,1,4,{0xa0,15},{240,15},3,false));
    return 0;
}

/** @brief Sestaví pásku TMZ s jedním blokem 46h z profilu.
 * @param id ID profilu z registru.
 * @param args Parametry profilu, vypůjčené do návratu.
 * @return Bajty celé pásky, při chybě profilu prázdné. */
static Bytes profileTape(const char *id,const st_TMZ_PROFILE_ARGS &args) {
    st_MZF_HEADER header{};
    header.ftype=1;
    mzf_tools_set_fname(&header,"STARE");
    header.fsize=3;
    const uint8_t body[3]{1,2,3};
    auto block=tmz_profile_build_block(id,&args,&header,body,sizeof body,nullptr);
    if (!block) return {};
    Bytes tape{'T','a','p','e','M','Z','!',0x1a,1,1,block->id};
    // Data bloku už začínají jeho délkou.
    tape.insert(tape.end(),block->data,block->data+block->length);
    tmz_block_free(block);
    return tape;
}

/** @brief Přejmenuje program v MZF a v blocích TMZ a ověří odmítnutí bloků, kterým by nové jméno odporovalo.
 * @return Nula při úspěchu nebo jedna po vypsání porušené podmínky. */
static int renameProgram() {
    bool risk=false;
    const auto field=nameField(nullptr,{'N','O','V','E'},risk);
    Bytes mzf(128+2,0);
    mzf[0]=1;
    mzf[1]='A';
    mzf[2]=13;
    mzf[3]=0xe8;
    mzf[0x12]=2;
    Bytes legacy{'T','a','p','e','M','Z','!',0x1a,1,1,0x40,137,0,0,0,2,0,0xe8,3,1,'X',13};
    legacy.resize(19+128);
    legacy[19+18]=3;
    legacy.insert(legacy.end(),{3,0,1,2,3});
    st_TMZ_PROFILE_ARGS args;
    tmz_profile_args_init(&args);
    const auto plain=profileTape("ROM-800-NOMINAL",args),manchester=profileTape("PEZIK-2.0A",args);
    CHECK(!plain.empty() && !manchester.empty());
    auto turbo=openTape(legacy);
    std::string err;
    CHECK(turbo.edit(Action::Replace,legacyRecording(turbo,1,2,false,err)) && turbo.doc->entries[0].id==0x41);
    for (const auto &source:{mzf,legacy,turbo.bytes,plain,manchester}) {
        auto r=openTape(source,TAPE_MZF);
        CHECK(r.doc->count==1 && r.renameBlocker().empty());
        const auto at=size_t(r.doc->entries[0].header-r.bytes.data())+1;
        auto expected=source;
        std::copy(field.begin(),field.end(),expected.begin()+at);
        const auto id=r.entryId(0);
        CHECK(!r.rename({}) && !r.rename(Bytes(17,'A')) && !r.undoable());
        CHECK(r.rename(field) && r.bytes==expected && r.entryId(0)==id);
        CHECK(!r.rename(field) && r.travel(false) && r.bytes==source && !r.undoable());
    }
    const uint8_t sum[2]{0x12,0x34};
    auto stored=args;
    stored.ck_header=sum;
    for (const auto &source:{profileTape("TC-1.21",args),profileTape("IC-10.2-FASTIPL",args),
                             profileTape("ROM-800-NOMINAL",stored)}) {
        CHECK(!source.empty());
        auto r=openTape(source);
        // Jméno STARE je v bloku se zavaděčem dvakrát, v bloku s uloženým součtem jen v hlavičce MZF.
        const uint8_t name[]{'S','T','A','R','E'};
        unsigned copies=0;
        for (auto at=source.begin();(at=std::search(at,source.end(),name,name+5))!=source.end();++at) ++copies;
        CHECK(copies==(r.renameBlocker().find("loader")==std::string::npos ? 1u : 2u));
        CHECK(r.doc->count==1 && !r.renameBlocker().empty() && !r.rename(field) && !r.problem.empty() && r.bytes==source);
    }
    // Uložený součet těla jméno neovlivní.
    stored.ck_header=nullptr;
    stored.ck_body=sum;
    auto body=openTape(profileTape("ROM-800-NOMINAL",stored));
    CHECK(body.renameBlocker().empty() && body.rename(field));
    auto tap=openTape({2,0,255,255},TAPE_TAP);
    CHECK(!tap.rename(field) && tap.removable({0})==tap.removeRows({0}));
    Bytes two=mzf;
    two.insert(two.end(),mzf.begin(),mzf.end());
    auto pair=openTape(two,TAPE_MZF);
    CHECK(pair.removable({1}) && pair.bytes==two && !pair.undoable() && pair.problem.empty());
    CHECK(!pair.removable({}) && !pair.removable({0,1}) && !pair.problem.empty() && pair.bytes==two);
    return 0;
}

/**
 * @brief Ověří změny programu, původ stran, střih, obalení bloků, vložení 43h, sestavení ZX, náhled 46h, vložení 23h a 28h, odkazy a chybové cesty.
 * @param argc Počet argumentů včetně názvu programu.
 * @param argv Přepínač --basic čte MZF ze vstupu, --z80 vypíše 1792 výsledků dekódování, --editor-cases vypíše vzorky pro porovnání s CLI a kontrolu rozsahů JSON.
 * @return Nula při úspěchu, jedna po vypsání porušené podmínky.
 */
int main(int argc,char **argv) {
    if (argc==2 && std::string(argv[1])=="--z80") return instructions(true);
    if (argc==2 && std::string(argv[1])=="--basic") return basicStream();
    CHECK(maskedSearch()==0);
    CHECK(basicCases()==0);
    CHECK(instructions(false)==0);
    const bool emit=argc==2 && std::string(argv[1])=="--editor-cases";
    CHECK(identities()==0 && origins()==0 && groupMoves()==0 && reorderRows()==0 && removeSelection()==0 && renameProgram()==0);
    CHECK(editorCases(emit)==0);
    if (emit) {
        auto broken=openTape({2,0,255,255, 2,0,255,0, 7,0,255,1},TAPE_TAP);
        CHECK(broken.bindSource("PrivatePath.tap",fingerprint(broken.bytes)));
        emitCase("issues",catalog(broken,nullptr,ReportType::Json,false));
        return 0;
    }
    Bytes zxBytes{19,0,0,3,'S','A','M','P','L','E',' ',' ',' ',' ',2,0,0,128,0,0,0,4,0,255,1,2,0};
    auto code=zxBytes;
    code[19]=128;
    code[20]=3^'S'^'A'^'M'^'P'^'L'^'E'^2;
    code[26]=252;
    CHECK(zxData(TAPE_TAP,{1,2},255,1000,"SAMPLE",32768)==code);
    CHECK(zxData(TAPE_TZX,{1,2},17,1000,"",0)==Bytes({16,232,3,4,0,17,1,2,18}));
    CHECK(zxData(TAPE_TMZ,{1,2},0,0,"",0)==Bytes({16,0,0,4,0,0,1,2,3}));
    CHECK(zxData(TAPE_TAP,Bytes(65533),255,0,"1234567890",3).size()==65558);
    CHECK(zxData(TAPE_TAP,Bytes(65534),255,0,"",0).empty());
    CHECK(zxData(TAPE_TAP,{},255,0,"",0).empty());
    CHECK(zxData(TAPE_TAP,{1,2},255,0,"A",65535).empty());
    CHECK(zxData(TAPE_TAP,{1},255,0,"A",65535).size()==26);
    CHECK(zxData(TAPE_TAP,{1},256,0,"",0).empty());
    CHECK(zxData(TAPE_TAP,{1},0,0,"CODE",0).empty());
    CHECK(zxData(TAPE_TAP,{1},255,0,"12345678901",0).empty());
    CHECK(zxData(TAPE_TAP,{1},255,0,"Š",0).empty());
    CHECK(zxData(TAPE_MZF,{1},255,0,"",0).empty());
    CHECK(zxData(TAPE_TZX,{1},255,65536,"",0).empty());
    auto pair=openTape(code,TAPE_TAP);
    CHECK(pair.doc->count==2 && pair.doc->entries[0].status==TAPE_OK && pair.doc->entries[1].status==TAPE_OK);
    CHECK(pair.edit(Action::Append,code) && pair.doc->count==4 && pair.travel(false) && pair.bytes==code);
    auto zx=openTape(zxBytes,TAPE_TAP);
    zx.selected=1;
    CHECK(!zx.patchByte(0,8,false) && !zx.patchByte(0,256,true) && !zx.patchByte(2,8,true));
    CHECK(!zx.patchByte(0,1,true) && zx.bytes==zxBytes && !zx.undoable());
    CHECK(zx.patchByte(0,8,true));
    auto corrected=zxBytes;
    corrected[24]=8;
    corrected[26]=255^8^2;
    CHECK(zx.bytes==corrected && zx.doc->entries[1].status==TAPE_OK && zx.doc->entries[0].status==TAPE_XOR);
    CHECK(zx.travel(false) && zx.bytes==zxBytes && zx.travel(true) && zx.bytes==corrected);
    CHECK(zx.travel(false));
    zx.selected=0;
    auto h=zxRecord(*zx.doc,zx.bytes,0);
    CHECK(zxName(*zx.doc,zx.bytes,0)=="SAMPLE" && zxName(*zx.doc,zx.bytes,1).empty());
    CHECK(h.header && h.valid && h.type==3 && h.name=="SAMPLE    " && h.length==2 && h.first==0x8000);
    CHECK(zx.doc->entries[0].status==TAPE_XOR && zx.doc->entries[1].status==TAPE_XOR);
    CHECK(zx.edit(Action::Checksum) && zx.bytes[20]==h.expected && zx.bytes.back()==0);
    CHECK(!zx.edit(Action::Checksum));
    zx.selected=1;
    CHECK(zx.edit(Action::Checksum) && zx.bytes.back()==252);
    CHECK(zx.travel(false) && zx.travel(false) && zx.bytes==zxBytes);
    CHECK(zx.travel(true) && zx.travel(true) && zx.doc->entries[1].status==TAPE_OK);
    Bytes standard{'Z','X','T','a','p','e','!',0x1a,1,20,0x10,0xe8,3,4,0,255,1,2,0};
    auto zxt=openTape(standard);
    CHECK(zxRecord(*zxt.doc,zxt.bytes,0).offset==16);
    CHECK(zxt.edit(Action::Checksum) && zxt.bytes.back()==252 && zxt.bytes[11]==0xe8);
    CHECK(zxt.travel(false) && zxt.bytes==standard);
    CHECK(zxt.patchByte(1,7,false) && zxt.bytes[17]==7 && zxt.bytes.back()==0);
    CHECK(zxt.travel(false) && zxt.bytes==standard);
    CHECK(zxt.patchByte(1,7,true) && zxt.bytes[17]==7 && zxt.bytes.back()==(255^1^7));
    CHECK(zxt.travel(false) && zxt.bytes==standard);
    auto shortZx=openTape({4,0,255,1},TAPE_TAP);
    // Více bajtů najednou: oba záznamy TAP v jednom kroku, každý se svým XOR.
    auto batch=openTape(code,TAPE_TAP);
    auto wanted=code;
    wanted[4]='X';
    wanted[20]^='S'^'X';
    wanted[24]=8;
    wanted[25]=9;
    wanted[26]=255^8^9;
    CHECK(batch.patchBytes({{4,'X'},{24,8},{25,9}}) && batch.bytes==wanted && batch.doc->entries[0].status==TAPE_OK);
    CHECK(batch.travel(false) && batch.bytes==code && !batch.undoable() && batch.travel(true) && batch.bytes==wanted);
    CHECK(batch.travel(false) && !batch.patchBytes({}) && !batch.patchBytes({{24,1}}) && batch.bytes==code);
    for (size_t at:{0u,2u,20u,21u,23u,26u,27u}) {
        CHECK(!batch.patchBytes({{24,8},{at,0x77}}) && !batch.problem.empty() && batch.bytes==code);
    }
    CHECK(entryBytes(*batch.doc,code,20)->lock(20)==ByteLock::Checksum);
    CHECK(entryBytes(*batch.doc,code,23)->lock(23)==ByteLock::Header && !entryBytes(*batch.doc,code,27));
    CHECK(entryBytes(*shortZx.doc,shortZx.bytes,3)->lock(3)==ByteLock::Block);
    // U 10h se součet, který nesouhlasí, nemění. Souhlasný zůstane souhlasný.
    CHECK(entryBytes(*zxt.doc,zxt.bytes,18)->lock(18)==ByteLock::WrongChecksum);
    CHECK(entryBytes(*zxt.doc,zxt.bytes,3) ==std::nullopt);
    CHECK(zxt.patchBytes({{16,3},{17,7}}) && zxt.bytes.back()==0 && zxt.travel(false) && zxt.bytes==standard);
    CHECK(zxt.edit(Action::Checksum) && zxt.patchBytes({{16,3},{17,7}}) && zxt.bytes.back()==(255^3^7));
    CHECK(zxt.travel(false) && zxt.travel(false) && zxt.bytes==standard);
    CHECK(!shortZx.patchByte(0,7,true));
    CHECK(!shortZx.edit(Action::Checksum) && !zxRecord(*shortZx.doc,shortZx.bytes,0).valid);
    Bytes hay=hexPattern("AF 00 00 00 00 af");
    CHECK(hay.size()==6 && hay.front()==175 && hay.back()==175);
    CHECK(hexPattern("0 00").empty() && hexPattern("BA QF").empty());
    Bytes key={0,0};
    CHECK(findBytes(hay,1,4,key,{},false)==1);
    CHECK(findBytes(hay,1,4,key,1,false)==2);
    CHECK(findBytes(hay,1,4,key,3,false)==1);
    CHECK(findBytes(hay,1,4,key,1,true)==3);
    CHECK(findBytes(hay,1,4,key,3,true)==2);
    CHECK(!findBytes(hay,1,4,{175},{},false));
    CHECK(!findBytes(hay,1,6,key,{},true));
    CHECK(findBytes(hay,0,6,hay,0,true)==0);
    std::string error;
    CHECK(sharpText("Ä",false,16,error) == Bytes{0xb9} && error.empty());
    CHECK(sharpText("カ",true,16,error) == Bytes{0x96} && error.empty());
    CHECK(sharpText("A B",false,16,error).size() == 3 && error.empty());
    CHECK(sharpText("A\nB",false,16,error).empty() && !error.empty());
    CHECK(sharpText("Aカ",false,16,error).empty() && !error.empty());
    CHECK(sharpText(std::string(16,'A'),false,16,error).size() == 16);
    CHECK(sharpText(std::string(17,'A'),false,16,error).empty() && !error.empty());
    CHECK(sharpText(std::string(104,'A'),false,104,error).size() == 104);
    bool risk=true;
    Bytes full(17,13);
    CHECK(nameField(nullptr,{},risk)==full && !risk);
    CHECK(nameField(nullptr,Bytes(17,'Z'),risk).empty() && !risk);
    CHECK(nameField(nullptr,{'A',13},risk).empty() && !risk);
    full[0]='A';
    full[2]=0xb9;
    full[16]=0xfe;
    auto field=nameField(full.data(),{'B'},risk);
    CHECK(!risk && field[0]=='B' && std::equal(field.begin()+1,field.end(),full.begin()+1));
    field=nameField(full.data(),{'A','B'},risk);
    CHECK(risk && field[2]==13 && field[16]==0xfe);
    field=nameField(full.data(),{'A','B',0xb9},risk);
    CHECK(!risk && field[2]==0xb9 && field[3]==13 && full[1]==13);
    field=nameField(full.data(),Bytes(16,'X'),risk);
    CHECK(risk && field[16]==13);
    full.assign(17,'G');
    field=nameField(full.data(),{},risk);
    CHECK(risk && field[0]==13 && field[1]=='G' && field[16]=='G');
    Bytes data{1,2,3,4};
    auto raw = program(nullptr,"PROGRAM",1,0,0x1234,&data);
    CHECK(raw.size() == 132 && raw[18] == 4 && raw[22] == 0x34 && raw[23] == 0x12);
    CHECK(program(nullptr,"A",1,65533,0,&data).empty());
    CHECK(program(nullptr,"A",1,65532,0,&data).size() == 132);
    CHECK(program(nullptr,"01234567890123456",1,0,0,&data).empty());
    raw[17] = 0xfe;
    raw[48] = 0xb7;
    auto nonstandard = raw;
    nonstandard[18] = 3;
    nonstandard[19] = nonstandard[21] = 0x12;
    auto possible = openTape(nonstandard,TAPE_MZF);
    CHECK(possible.doc->entries[0].status == TAPE_END_ADDRESS);
    CHECK(!tape_entry_mzf(possible.doc->entries,nullptr,0));
    auto measured = measuredProgram(*possible.doc->entries,true);
    auto expectedCopy = raw;
    expectedCopy[21] = 0x12;
    CHECK(measured == expectedCopy && possible.bytes == nonstandard);
    nonstandard[18] = 4;
    auto shortTape = openTape(nonstandard,TAPE_MZF);
    CHECK(shortTape.doc->entries[0].status == TAPE_SHORT);
    CHECK(measuredProgram(*shortTape.doc->entries,true).empty());
    CHECK(measuredProgram(*shortTape.doc->entries,false) == expectedCopy);
    auto r = openTape(raw,TAPE_MZF);
    CHECK(!r.patchByte(0,1,true) && !r.patchByte(r.doc->entries[0].body_size,1,false));
    CHECK(r.patchByte(0,raw[128]^1,false) && r.bytes[128]==(raw[128]^1) && r.travel(false) && r.bytes==raw);
    auto renamed=program(r.doc->entries,"Z",1,0,0x1234,nullptr);
    CHECK(renamed[1]=='Z' && renamed[2]==13 && std::equal(renamed.begin()+3,renamed.end(),raw.begin()+3));
    CHECK(r.edit(Action::Replace,renamed) && r.bytes==renamed && r.travel(false) && r.bytes==raw);
    auto replacement = program(r.doc->entries,nullptr,1,16,0,nullptr);
    CHECK(replacement[17] == 0xfe && replacement[48] == 0xb7);
    CHECK(r.edit(Action::Replace,replacement) && r.dirty());
    auto second = r.version;
    r.saved = second;
    CHECK(r.edit(Action::Append,raw) && r.doc->count == 2 && r.selected == 1);
    CHECK(r.edit(Action::Up) && r.selected == 0 && r.doc->entries[1].header[20] == 16);
    CHECK(r.edit(Action::Remove) && r.bytes == replacement);
    CHECK(r.travel(false) && r.travel(false) && r.travel(false) && !r.dirty());
    CHECK(r.travel(false) && !r.undoable() && r.bytes == raw);
    CHECK(r.travel(true) && !r.dirty() && r.bytes == replacement);
    auto abandoned = r.version;
    CHECK(r.edit(Action::Duplicate) && !r.redoable() && r.version > abandoned);
    CHECK(r.travel(false) && r.version == second);
    CHECK(!r.edit(Action::Remove) && r.redoable() && !r.dirty());
    CHECK(!r.edit(Action::Replace,Bytes{1,2}) && r.bytes == replacement);
    CHECK(r.travel(true) && r.doc->count == 2);
    Bytes speed(128);
    uint16_t timing[]{231,234,119,118};
    tmz_mzt_build_cmtspeed(timing,speed.data());
    auto multi = openTape(raw,TAPE_MZF);
    CHECK(multi.edit(Action::Append,speed) && multi.edit(Action::Append,replacement));
    CHECK(multi.doc->entries[2].pulses[0] == 231);
    CHECK(!split(multi,1).error.empty() && !split(multi,2).error.empty());
    {
        Progress measuring;
        bool rejected=false;
        try { balancedCut(multi.bytes,TAPE_MZF,measuring); }
        catch (const std::runtime_error &) { rejected=true; }
        CHECK(rejected);
        Bytes four;
        for (int i=0;i<4;++i) four.insert(four.end(),raw.begin(),raw.end());
        CHECK(balancedCut(four,TAPE_MZF,measuring)==2);
        // Jediný dlouhý program rozhoduje o čase více než počet záznamů.
        Bytes large(26000,0x55);
        auto heavy=program(nullptr,"LONG",1,0x1200,0x1200,&large);
        heavy.insert(heavy.end(),four.begin()+raw.size(),four.end());
        CHECK(balancedCut(heavy,TAPE_MZF,measuring)==1);
        Bytes tap={3,0,255,1,254,3,0,255,2,253,3,0,255,3,252,3,0,255,4,251};
        CHECK(balancedCut(tap,TAPE_TAP,measuring)==2);
        // Hranice mezi hlavičkou ZX a daty nesmí být navržena ani při přesně dvou blocích.
        Bytes header(21);
        header[0]=19;
        header[14]=header[20]=1;
        Bytes zx=header;
        zx.insert(zx.end(),tap.begin(),tap.begin()+5);
        rejected=false;
        try { balancedCut(zx,TAPE_TAP,measuring); }
        catch (const std::runtime_error &) { rejected=true; }
        CHECK(rejected);
        Bytes tzx={'Z','X','T','a','p','e','!',0x1a,1,20};
        for (int i=0;i<2;++i) {
            tzx.insert(tzx.end(),{0x10,0xe8,3});
            tzx.insert(tzx.end(),header.begin(),header.end());
            tzx.insert(tzx.end(),{0x10,0xe8,3});
            tzx.insert(tzx.end(),tap.begin(),tap.begin()+5);
        }
        CHECK(balancedCut(tzx,TAPE_TZX,measuring)==2);
        tzx.resize(42);
        rejected=false;
        try { balancedCut(tzx,TAPE_TZX,measuring); }
        catch (const std::runtime_error &) { rejected=true; }
        CHECK(rejected);
        tzx.resize(10);
        tzx.insert(tzx.end(),{0x24,2,0,0x20,100,0,0x20,200,0,0x25});
        rejected=false;
        try { balancedCut(tzx,TAPE_TZX,measuring); }
        catch (const std::runtime_error &) { rejected=true; }
        CHECK(rejected);
        measuring.cancel=true;
        rejected=false;
        try { balancedCut(tap,TAPE_TAP,measuring); }
        catch (const std::runtime_error &) { rejected=true; }
        CHECK(rejected);
    }
    CHECK(!multi.edit(Action::Up));
    multi.selected = 1;
    CHECK(!multi.edit(Action::Remove));
    multi.selected = 0;
    CHECK(!multi.edit(Action::Remove));
    CHECK(!multi.removeRows({1}) && multi.doc->count==3);
    CHECK(multi.removeRows({1,2}) && multi.bytes==raw && multi.travel(false));
    CHECK(multi.doc->entries[2].pulses[0]==231);
    auto history = openTape(raw,TAPE_MZF);
    for (unsigned i=0; i<514; ++i) {
        Bytes changed = raw;
        changed[20] = (uint8_t)(i+1);
        CHECK(history.edit(Action::Replace,changed));
    }
    for (unsigned i=0; i<512; ++i) CHECK(history.travel(false));
    CHECK(!history.undoable() && history.bytes[20] == 2);
    Bytes tape{'Z','X','T','a','p','e','!',0x1a,1,20,
        0x23,4,0, 0x26,2,0,3,0,2,0, 0x28,5,0,1,2,0,1,'X', 0x20,1,0, 0x20,2,0};
    for (auto signature:{Bytes{'Z','X','T','a','p','e','!',0x1a,1,20},
                         Bytes{'T','a','p','e','M','Z','!',0x1a,1,1}}) {
        auto image=signature;
        image.insert(image.end(),{0x23,2,0,0x20,1,0,0x20,2,0});
        auto fork=openTape(image);
        CHECK(fork.bindSource("source",fingerprint(image)));
        fork.selected=1;
        CHECK(!fork.insertBranch({}) && !fork.insertBranch({{3,{}}}) && !fork.insertBranch({{1,"A"},{2,""}}));
        CHECK(!fork.insertBranch({{1,"č"}}) && !fork.insertBranch({{1,std::string(256,'A')}}));
        CHECK(!fork.insertBranch(std::vector<BranchTarget>(256,{0,"A"})));
        CHECK(!fork.insertBranch(std::vector<BranchTarget>(255,{0,std::string(255,'A')})));
        CHECK(!fork.edit(Action::RemoveBranch) && !fork.edit(Action::InsertBranch,{0x23,1,0}));
        CHECK(fork.bytes==image && !fork.undoable());
        CHECK(fork.insertBranch({{0,"Back"},{1,"Next"},{2,"Last"}}));
        auto links=controlFlow(fork);
        CHECK(links.size()==4 && links[0].to==3 && links[1].to==0 && links[2].to==2 && links[3].to==3);
        CHECK(links[1].label=="Back" && links[3].label=="Last" && fork.selected==1);
        CHECK(fork.entryId(1)==4 && fork.entryId(2)==2 && !fork.origin(1).valid() && fork.origin(2).offset==13);
        const auto menu=fork.bytes;
        auto initial=fork.menuTargets();
        CHECK(initial.size()==3 && initial[0].index==0 && initial[2].index==3 && initial[2].label=="Last");
        CHECK(!fork.replaceMenu(initial) && !fork.replaceMenu({}) && !fork.replaceMenu({{1,"Self"}}));
        CHECK(!fork.replaceMenu({{4,"Missing"}}) && !fork.replaceMenu({{2,""}}) && !fork.replaceMenu({{2,"č"}}));
        CHECK(!fork.replaceMenu(std::vector<BranchTarget>(255,{0,std::string(255,'X')})) && fork.bytes==menu);
        CHECK(fork.replaceMenu({{3,"Final"},{0,"Back"}}) && fork.entryId(1)==4 && fork.entryId(3)==3);
        auto edited=controlFlow(fork);
        CHECK(edited.size()==3 && edited[0].to==3 && edited[1].to==3 && edited[2].to==0);
        CHECK(edited[1].label=="Final" && fork.origin(2).offset==13 && fork.origin(3).offset==16);
        auto reloaded=openTape(fork.bytes);
        reloaded.selected=1;
        CHECK(reloaded.bindSource("edited",fingerprint(reloaded.bytes)));
        CHECK(reloaded.menuTargets().size()==2 && reloaded.replaceMenu({{2,"Only"}}));
        CHECK(reloaded.entryId(1)==2 && reloaded.origin(1).offset==13 && reloaded.menuTargets().size()==1);
        CHECK(fork.travel(false) && fork.bytes==menu && fork.travel(true) && fork.bytes!=menu);
        CHECK(fork.travel(false) && fork.bytes==menu && fork.entryId(1)==4);
        auto opaque=menu;
        opaque[20]=0xff;
        auto special=openTape(opaque);
        special.selected=1;
        CHECK(special.menuTargets().empty() && !special.replaceMenu(initial) && special.bytes==opaque);
        CHECK(special.retarget(1,2) && special.bytes[20]==0xff);
        auto withLoop=signature;
        withLoop.insert(withLoop.end(),{0x28,5,0,1,1,0,1,'X',0x24,2,0,0x20,1,0,0x25,0x20,2,0});
        auto invalid=openTape(withLoop);
        CHECK(!invalid.replaceMenu({{2,"Inside"}}) && invalid.bytes==withLoop && !invalid.undoable());
        CHECK(invalid.replaceMenu({{4,"After"}}) && invalid.travel(false) && invalid.bytes==withLoop);
        CHECK(fork.travel(false) && fork.bytes==image && fork.travel(true) && fork.bytes==menu);
        fork.selected=0;
        CHECK(fork.retarget(0,1));
        fork.selected=1;
        CHECK(!fork.edit(Action::RemoveBranch));
        CHECK(fork.travel(false) && fork.bytes==menu);
        fork.selected=1;
        CHECK(fork.edit(Action::RemoveBranch) && fork.bytes==image && fork.entryId(1)==2);
        CHECK(fork.travel(false) && fork.bytes==menu && fork.entryId(1)==4);
        CHECK(fork.travel(false) && fork.insertBranch({{0,{}}}));
        CHECK(fork.bytes[13]==0x23 && fork.bytes[14]==255 && fork.bytes[15]==255);
        CHECK(fork.edit(Action::RemoveBranch) && fork.bytes==image);
        auto nested=signature;
        nested.insert(nested.end(),{0x24,2,0,0x20,1,0,0x25,0x20,2,0});
        auto looping=openTape(nested);
        CHECK(!looping.insertBranch({{1,{}}}) && looping.bytes==nested);
        looping.selected=1;
        CHECK(!looping.insertBranch({{1,"A"},{3,"B"}}) && looping.bytes==nested);
        CHECK(looping.insertBranch({{1,{}}}) && looping.travel(false) && looping.bytes==nested);
        Bytes distant=signature;
        for (unsigned i=0;i<32769;++i) distant.insert(distant.end(),{0x20,1,0});
        auto far=openTape(distant);
        CHECK(!far.insertBranch({{32767,{}}}) && far.insertBranch({{32766,{}}}));
        CHECK(far.travel(false));
        far.selected=32768;
        CHECK(far.insertBranch({{0,{}}}) && far.travel(false) && far.bytes==distant);
    }
    auto t = openTape(tape);
    CHECK(t.doc->count == 5);
    auto links=controlFlow(t);
    CHECK(links.size()==4 && links[0].to==4 && links[1].to==4 && links[2].to==3);
    CHECK(links[3].kind==LinkKind::Select && links[3].label=="X" && links[3].to==4);
    CHECK(!links[1].warning.empty() && links[0].warning.empty());
    CHECK(t.retarget(0,3) && t.bytes[11]==3 && t.travel(false) && t.bytes==tape);
    t.selected=1;
    CHECK(t.retarget(2,0) && t.bytes[18]==255 && t.bytes[19]==255 && t.travel(false));
    t.selected=2;
    CHECK(!t.retarget(0,1) && !t.retarget(1,2) && !t.retarget(1,99));
    CHECK(t.retarget(1,3) && t.bytes[24]==1 && t.bytes[27]=='X' && t.travel(false));
    t.selected=0;
    CHECK(t.bytes==tape);
    CHECK(!split(t,3).error.empty());
    t.selected = 4;
    CHECK(!t.edit(Action::Remove) && t.bytes == tape);
    CHECK(t.edit(Action::Up));
    CHECK(t.bytes[11] == 3 && t.bytes[16] == 2 && t.bytes[18] == 3 && t.bytes[24] == 1);
    CHECK(t.travel(false) && t.bytes == tape && t.selected == 4);
    CHECK(t.travel(true) && t.selected == 3);
    CHECK(t.edit(Action::Insert,Bytes{0x30,1,'A',0x20,0,0}) && t.doc->count == 7);
    CHECK(t.bytes[18] == 5);
    Bytes loop(tape.begin(),tape.begin()+10);
    loop.insert(loop.end(),{0x24,2,0,0x20,77,0,0x25,0x20,1,0,0x23,0xfe,0xff});
    auto l = openTape(loop);
    auto loopLinks=controlFlow(l);
    CHECK(loopLinks.size()==2 && loopLinks[0].kind==LinkKind::Loop && loopLinks[0].to==1);
    CHECK(!loopLinks[1].warning.empty());
    l.selected=4;
    CHECK(!l.retarget(0,1) && l.bytes==loop);
    CHECK(l.retarget(0,0) && controlFlow(l)[1].warning.empty());
    CHECK(l.travel(false));
    CHECK(!split(l,1).error.empty() && !split(l,3).error.empty());
    Bytes grouped(tape.begin(),tape.begin()+10);
    grouped.insert(grouped.end(),{0x24,2,0,0x20,77,0,0x25,0x23,2,0,0x20,1,0,0x20,2,0});
    auto complete = openTape(grouped);
    for (bool zx:{false,true}) {
        Bytes source=zx ? Bytes{'Z','X','T','a','p','e','!',0x1a,1,20} :
                          Bytes{'T','a','p','e','M','Z','!',0x1a,1,1};
        source.insert(source.end(),{0x23,3,0,0x20,10,0,0x20,20,0,0x20,30,0});
        auto wrap=openTape(source);
        CHECK(wrap.bindSource("old",fingerprint(source)));
        wrap.selected=1;
        CHECK(!wrap.wrap(0,{0x24,2,0}) && !wrap.wrap(4,{0x24,2,0}));
        CHECK(!wrap.wrap(1,{0x24,0,0}) && !wrap.wrap(1,{0x21,2,'A'}));
        CHECK(!wrap.wrap(1,{0x21,1,0x80}) && !wrap.wrap(1,{0x22}));
        CHECK(!wrap.edit(Action::Wrap) && !wrap.undoable());
        CHECK(!wrap.wrap(3,{0x24,2,0}) && wrap.bytes==source && !wrap.dirty());
        CHECK(wrap.wrap(2,{0x24,3,0}) && wrap.doc->count==6 && wrap.bytes[11]==5);
        CHECK(wrap.entryId(1)==5 && wrap.entryId(4)==6 && wrap.entryId(2)==2 &&
              wrap.entryId(3)==3 && wrap.entryId(5)==4 && wrap.origin(3).offset==16);
        CHECK(!wrap.origin(1).valid() && !wrap.origin(4).valid());
        const auto repeated=wrap.bytes;
        CHECK(!wrap.wrap(2,{0x21,1,'X'}) && wrap.bytes==repeated);
        CHECK(wrap.wrap(4,{0x21,1,'G'}) && wrap.doc->count==8 && wrap.bytes[11]==7);
        const auto nested=wrap.bytes;
        CHECK(wrap.entryId(2)==5 && wrap.entryId(5)==6 && wrap.entryId(6)==8);
        CHECK(wrap.travel(false) && wrap.bytes==repeated && wrap.entryId(3)==3);
        CHECK(wrap.travel(false) && wrap.bytes==source && wrap.entryId(1)==2 && !wrap.dirty());
        CHECK(wrap.travel(true) && wrap.travel(true) && wrap.bytes==nested && wrap.origin(4).offset==16);
        CHECK(wrap.entryId(1)==7 && wrap.entryId(6)==8 && wrap.entryId(7)==4);
        CHECK(wrap.edit(Action::Unwrap) && wrap.bytes==repeated && wrap.entryId(1)==5);
        CHECK(wrap.edit(Action::Unwrap) && wrap.bytes==source && wrap.entryId(1)==2);
        CHECK(!wrap.edit(Action::Unwrap) && wrap.bytes==source);
        CHECK(wrap.travel(false) && wrap.travel(false) && wrap.bytes==nested && wrap.entryId(1)==7);
        CHECK(wrap.travel(true) && wrap.travel(true) && wrap.bytes==source && wrap.origin(1).offset==13);
        auto linked=nested;
        linked[11]=1;
        auto target=openTape(linked);
        target.selected=1;
        CHECK(!target.edit(Action::Unwrap) && target.bytes==linked && !target.undoable());
    }
    auto halves = split(complete,3);
    CHECK(halves.error.empty() && !halves.clock && !halves.a.empty() && !halves.b.empty());
    auto united = openTape(halves.a);
    CHECK(united.edit(Action::Append,Bytes(halves.b.begin()+10,halves.b.end())));
    CHECK(united.bytes == grouped && united.travel(false) && united.bytes == halves.a);
    CHECK(!united.edit(Action::Append,Bytes{0x23,0xff,0xff}));
    Bytes clocks{'T','a','p','e','M','Z','!',0x1a,1,1,0x43,6,0,0,0,1,0x0f,0x1f,0x36,0,0,
                 0x20,50,0,0x20,100,0};
    auto machine = openTape(clocks);
    CHECK(machine.bindSource("master.tmz",fingerprint(clocks)));
    auto clockFields = timingFields(machine);
    CHECK(clockFields.size() == 3 && clockFields[1].offset == 6);
    std::string timingError;
    clockFields[1].value = 0;
    CHECK(modifyTiming(machine,clockFields,timingError).empty() && !timingError.empty());
    clockFields[1].value = 3500000;
    CHECK(machine.edit(Action::Replace,modifyTiming(machine,clockFields,timingError)));
    CHECK(timingFields(machine)[1].value == 3500000 && machine.doc->count == 3);
    CHECK(!machine.edit(Action::Replace,Bytes{0x20,1,0}));
    CHECK(machine.travel(false) && machine.bytes == clocks);
    for (bool zxFormat:{false,true}) for (unsigned id:{0x11u,0x14u,0x15u}) for (unsigned used=1;used<=8;++used) {
        Bytes source=zxFormat ? Bytes{'Z','X','T','a','p','e','!',0x1a,1,20} :
                                Bytes{'T','a','p','e','M','Z','!',0x1a,1,1};
        if (id==0x11) source.insert(source.end(),{0x11,120,8,155,2,223,2,87,3,174,6,0x33,0x10,uint8_t(used),0,0});
        if (id==0x14) source.insert(source.end(),{0x14,87,3,174,6,uint8_t(used),0,0});
        if (id==0x15) source.insert(source.end(),{0x15,80,0,10,0,uint8_t(used)});
        source.insert(source.end(),{2,0,0,0x01,0x55,0x20,1,0});
        auto image=openTape(source);
        const auto bits=bitPayload(*image.doc,image.bytes,0);
        CHECK(bits.size==2 && bits.offset==source.size()-5 && bits.used==used);
        CHECK(!bitPayload(*image.doc,image.bytes,1).size && !bitPayload(*image.doc,image.bytes,2).size);
        CHECK(!image.patchByte(0,0xab,true) && !image.patchByte(2,0xff,false));
        if (used<8) CHECK(!image.patchByte(1,0x54,false));
        CHECK(!image.undoable() && image.bytes==source);
        if (used<8) CHECK(!image.patchBytes({{bits.offset+1,0x54}}));
        CHECK(!image.patchBytes({{bits.offset-1,0}}) && image.bytes==source);
        CHECK(image.patchBytes({{bits.offset,0xab},{bits.offset+1,0xd5}}) && image.bytes[bits.offset]==0xab);
        CHECK(image.travel(false) && image.bytes==source);
        CHECK(image.patchByte(0,0xab,false));
        CHECK(image.patchByte(1,0xd5,false));
        auto expected=source;
        expected[bits.offset]=0xab;
        expected[bits.offset+1]=0xd5;
        CHECK(image.bytes==expected && image.doc->count==2);
        CHECK(image.travel(false) && image.travel(false) && image.bytes==source);
        CHECK(image.travel(true) && image.travel(true) && image.bytes==expected);
    }
    Bytes pulses(tape.begin(),tape.begin()+10);
    pulses.insert(pulses.end(),{0x13,2,12,0,24,0,0x15,80,0,10,0,8,2,0,0,0xaa,0x55});
    auto sequence = openTape(pulses);
    auto numbers = timingFields(sequence);
    CHECK(numbers.size() == 2 && numbers[1].value == 24);
    numbers[1].value = 65536;
    CHECK(modifyTiming(sequence,numbers,timingError).empty());
    numbers[1].value = 450;
    CHECK(sequence.edit(Action::Replace,modifyTiming(sequence,numbers,timingError)));
    sequence.selected = 1;
    numbers = timingFields(sequence);
    CHECK(numbers.size() == 3 && numbers[2].value == 8);
    numbers[2].value = 9;
    CHECK(modifyTiming(sequence,numbers,timingError).empty());
    numbers[2].value = 4;
    CHECK(sequence.edit(Action::Replace,modifyTiming(sequence,numbers,timingError)));
    CHECK(sequence.bytes.back() == 0x55 && sequence.travel(false) && sequence.travel(false) && sequence.bytes == pulses);
    auto sides = split(machine,2);
    CHECK(sides.error.empty() && sides.clock && sides.b.size() == 24);
    CHECK(sides.originsA.size()==2 && sides.originsB.size()==2);
    CHECK(sides.originsA[0].source==sides.originsB[0].source && sides.originsA[1].offset==21);
    auto back=openTape(sides.b);
    CHECK(!back.bindOrigins({sides.originsA[0]}));
    auto bad=sides.originsB;
    bad[1].offset=UINT64_MAX;
    CHECK(!back.bindOrigins(bad) && !back.origin(0).valid());
    CHECK(back.bindOrigins(sides.originsB) && !back.bindOrigins(sides.originsB));
    CHECK(!back.bindSource("other.tmz",fingerprint(sides.b)));
    CHECK(back.origin(0).read(clocks)==Bytes(clocks.begin()+10,clocks.begin()+21));
    CHECK(back.origin(1).read(clocks)==Bytes(clocks.begin()+24,clocks.end()));
    back.selected=1;
    CHECK(back.edit(Action::Duplicate) && back.entryId(2)==3 && back.origin(2).offset==24);
    CHECK(back.travel(false) && back.travel(true) && back.origin(2).offset==24);
    CHECK(std::equal(sides.b.begin(),sides.b.begin()+21,clocks.begin()));
    clocks[24] = 0x23;
    clocks[25] = 0xff;
    clocks[26] = 0xff;
    auto reverse = openTape(clocks);
    CHECK(!split(reverse,2).error.empty());
    l.selected = 1;
    CHECK(!l.edit(Action::Up) && !l.edit(Action::Down) && l.bytes == loop);
    CHECK(l.edit(Action::Duplicate) && l.bytes[l.bytes.size()-2] == 0xfe);
    l.selected = 4;
    CHECK(l.edit(Action::Duplicate) && l.bytes[l.bytes.size()-2] == 0xfd);
    auto fresh = openTape(Bytes(tape.begin(),tape.begin()+10));
    CHECK(fresh.edit(Action::Append,Bytes{0x20,0,0}));
    CHECK(fresh.travel(false) && !fresh.doc->count);
    auto a = openTape(raw,TAPE_MZF);
    CHECK(a.edit(Action::Append,replacement));
    CHECK(a.edit(Action::Append,raw));
    auto programs = split(a,1);
    CHECK(programs.error.empty() && programs.a == raw && programs.b.size() == raw.size()+replacement.size());
    CHECK(!split(a,0).error.empty() && !split(a,3).error.empty());
    auto pairs = compare(a,nullptr);
    CHECK(pairs[0].match == Match::First && pairs[1].match == Match::Body);
    CHECK(pairs[2].match == Match::Exact && pairs[2].right == 0);
    auto b = openTape(replacement,TAPE_MZF);
    CHECK(b.edit(Action::Append,raw));
    pairs = compare(a,&b);
    CHECK(pairs[0].right == 1 && pairs[1].right == 0 && pairs[2].right == -1);
    CHECK(pairs[2].match == Match::Missing);
    Progress progress;
    auto tmz = convert(*b.doc,b.bytes,{Target::Tmz},progress);
    CHECK(tmz.error.empty());
    auto converted = openTape(tmz.data);
    const auto &mzEntry=converted.doc->entries[0];
    CHECK(mzEntry.id==0x46 && mzEntry.body_size);
    Bytes region(clocks.begin(),clocks.begin()+21);
    region.insert(region.end(),tmz.data.begin()+10,tmz.data.end());
    region.insert(region.end(),clocks.begin()+10,clocks.begin()+21);
    region.insert(region.end(),tmz.data.begin()+10,tmz.data.end());
    auto scoped=openTape(region);
    CHECK(scoped.doc->count==6 && scoped.doc->entries[1].parts>0);
    CHECK(!clockImpact(scoped,1,0,0,44100).error.empty());
    CHECK(!clockImpact(scoped,1,scoped.doc->entries[1].parts,3500000,0).error.empty());
    CHECK(!clockImpact(scoped,4,0,3500000,0).error.empty());
    auto impact=clockImpact(scoped,1,0,2500000,44100);
    CHECK(impact.error.empty() && impact.before.bytes==128);
    CHECK(impact.after.clock==(impact.fixed ? impact.before.clock : 2500000u));
    CHECK(scoped.bytes==region && !scoped.undoable());
    {
        auto setup=openTape(region);
        setup.selected=1;
        CHECK(setup.bindSource("clock.tmz",fingerprint(region)));
        auto preview=clockImpact(setup,1,0,2500000,44100,true);
        CHECK(preview.error.empty() && preview.before.clock==impact.before.clock &&
              preview.after.clock==impact.after.clock);
        CHECK(!clockImpact(setup,4,0,2500000,44100,true).error.empty());
        const Bytes add={0x43,6,0,0,0,2,0xa0,0x25,0x26,0,1};
        auto invalid=add;
        invalid[5]=255;
        CHECK(!setup.edit(Action::InsertClock,invalid));
        invalid=add;
        invalid[6]=invalid[7]=invalid[8]=0;
        CHECK(!setup.edit(Action::InsertClock,invalid) && !setup.undoable());
        CHECK(setup.edit(Action::InsertClock,add) && setup.doc->count==7 && setup.selected==1);
        CHECK(setup.entryId(1)==7 && setup.entryId(2)==2 && setup.origin(2).offset==21);
        CHECK(setup.doc->entries[4].id==0x43 && setup.entryId(4)==4 && !setup.origin(1).valid());
        setup.selected=2;
        CHECK(detail(setup,0,44100).clock==preview.after.clock);
        CHECK(setup.travel(false) && setup.bytes==region && setup.travel(true));
        CHECK(setup.entryId(1)==7 && setup.selected==1);
        auto empty=openTape(Bytes(region.begin(),region.begin()+10));
        CHECK(empty.edit(Action::InsertClock,add) && empty.doc->count==1 && empty.travel(false));
        auto zx=openTape(Bytes{'Z','X','T','a','p','e','!',0x1a,1,20});
        CHECK(!zx.edit(Action::InsertClock,add) && !zx.undoable());
    }
    auto cpu=timingFields(scoped);
    cpu[1].value=2500000;
    CHECK(scoped.edit(Action::Replace,modifyTiming(scoped,cpu,timingError)));
    scoped.selected=1;
    auto observed=detail(scoped,0,44100);
    CHECK(observed.clock==impact.after.clock && observed.reader==impact.after.reader);
    for (unsigned i=0;i<3;++i) CHECK(observed.margins[i]==impact.after.margins[i]);
    CHECK(scoped.travel(false) && scoped.bytes==region);
    auto changed=tmz.data;
    changed[mzEntry.body-converted.bytes.data()]^=1;
    CHECK(converted.patchByte(0,mzEntry.body[0]^1,false) && converted.bytes==changed);
    CHECK(converted.travel(false) && converted.bytes==tmz.data);
    pairs = compare(b,&converted);
    CHECK(pairs.size() == 2 && pairs[0].match == Match::Program && pairs[1].match == Match::Program);
    auto timingInfo = detail(converted,0,44100);
    if (!timingInfo.error.empty()) std::fprintf(stderr,"%s\n",timingInfo.error.c_str());
    CHECK(timingInfo.error.empty() && timingInfo.bytes == 128 && timingInfo.clock);
    CHECK(!timingInfo.fields.empty() && !timingInfo.tags.empty());
    std::string issue;
    CHECK(modifyPart(converted,0,timingInfo.fields,issue).empty() && !issue.empty());
    auto originalFields = timingInfo.fields;
    CHECK(!previewPart(converted,0,originalFields,44100).error.empty());
    CHECK(!previewPart(converted,0,{},44100).error.empty());
    for (auto &field : timingInfo.fields) if (field.name == "Timebase (Hz)") field.value = 0;
    CHECK(!previewPart(converted,0,timingInfo.fields,44100).error.empty());
    CHECK(modifyPart(converted,0,timingInfo.fields,issue).empty() && !issue.empty());
    for (unsigned hz:{0u,44100u,48000u,96000u}) {
        for (auto &field:timingInfo.fields) if (field.name=="Timebase (Hz)") field.value=2500000;
        auto before=converted.bytes;
        auto pending=previewPart(converted,0,timingInfo.fields,hz);
        CHECK(pending.error.empty() && pending.clock==2500000 && converted.bytes==before);
        auto proposed=modifyPart(converted,0,timingInfo.fields,issue);
        CHECK(!proposed.empty() && converted.edit(Action::Replace,proposed));
        auto after=detail(converted,0,hz);
        CHECK(after.error.empty() && after.clock==pending.clock && after.reader==pending.reader);
        for (unsigned j=0;j<3;++j) CHECK(after.margins[j]==pending.margins[j]);
        CHECK(converted.travel(false) && converted.bytes==before);
    }
    timingInfo.fields = originalFields;
    for (auto &field : timingInfo.fields) if (field.name == "Pause (ticks)") field.value = 123456;
    auto custom = modifyPart(converted,0,timingInfo.fields,issue);
    CHECK(!custom.empty() && issue.empty());
    CHECK(converted.edit(Action::Replace,custom));
    CHECK(!converted.doc->entries[0].profile[0]);
    auto rebuilt = detail(converted,0,44100);
    CHECK(rebuilt.metadata.empty());
    CHECK(rebuilt.fields.size() == timingInfo.fields.size());
    for (size_t i=0; i<rebuilt.fields.size(); ++i)
        CHECK(rebuilt.fields[i].value == timingInfo.fields[i].value);
    CHECK(compare(b,&converted)[0].match == Match::Program);
    CHECK(converted.travel(false) && converted.bytes == tmz.data);
    /* Přidání neznámého volitelného TLV na začátek metadat bloku 46h. */
    auto enriched = tmz.data;
    const Bytes opaque{0x76,0x71,3,0,0x80,0,0xf5};
    auto start = converted.doc->entries[0].offset;
    auto sizeOffset = start+7+enriched[start+6]+128;
    auto meta = sizeOffset+4+tmz_rd32(enriched.data()+sizeOffset);
    CHECK(meta+2 < enriched.size());
    tmz_wr32(enriched.data()+start+1,tmz_rd32(enriched.data()+start+1)+(unsigned)opaque.size());
    tmz_wr16(enriched.data()+meta,(uint16_t)(tmz_rd16(enriched.data()+meta)+opaque.size()));
    enriched.insert(enriched.begin()+meta+2,opaque.begin(),opaque.end());
    auto tagged = openTape(enriched);
    auto annotated=detail(tagged,0,0);
    CHECK(annotated.metadata.size()==2 && annotated.metadata[0].find("80 00 F5")!=std::string::npos);
    CHECK(annotated.metadata[1].find("PROFILE_ARGS")!=std::string::npos &&
          annotated.metadata[1].find("cmtspeed=")!=std::string::npos);
    auto fields = annotated.fields;
    for (auto &field : fields) if (field.name == "Pause (ticks)") field.value = 123456;
    auto preserved = modifyPart(tagged,0,fields,issue);
    CHECK(std::search(preserved.begin(),preserved.end(),opaque.begin(),opaque.end()) != preserved.end());
    CHECK(tagged.edit(Action::Replace,preserved) && tagged.travel(false) && tagged.bytes == enriched);

    // Třicátá třetí stránka obsahuje cizí značku i původní recept profilu.
    Bytes many=tmz.data, extra;
    for (unsigned i=0;i<513;++i) {
        auto tag=opaque;
        tag[4]=(uint8_t)i;
        tag[5]=(uint8_t)(i>>8);
        extra.insert(extra.end(),tag.begin(),tag.end());
    }
    tmz_wr32(many.data()+start+1,tmz_rd32(many.data()+start+1)+(unsigned)extra.size());
    tmz_wr16(many.data()+meta,(uint16_t)(tmz_rd16(many.data()+meta)+extra.size()));
    many.insert(many.begin()+meta+2,extra.begin(),extra.end());
    auto paged=openTape(many);
    auto description=detail(paged,0,0);
    CHECK(description.error.empty() && description.blockIndex.count==514);
    CHECK(description.blockIndex.pages.size()==33 && description.metadata.size()==512);
    auto tail=tagPage(many,description.blockIndex,32);
    CHECK(tail.size()==2 && tail[0].offset==meta+2+512*opaque.size() && tail[0].size==opaque.size());
    CHECK(tail[0].text.find("00 02 F5")!=std::string::npos && tail[1].text.find("PROFILE_ARGS")!=std::string::npos);
    CHECK(tagPage(many,description.blockIndex,33).empty() && tagPage({},description.blockIndex,0).empty());
    for (const auto *area : {&description.blockIndex,&description.partIndex}) {
        CHECK(!area->pages.empty());
        unsigned pos=area->pages.front(), count=0;
        for (size_t page=0;page<area->pages.size();++page) {
            for (const auto &row:tagPage(many,*area,page)) {
                CHECK(row.offset==pos && row.size==4u+tmz_rd16(many.data()+pos+2));
                pos+=row.size;
                ++count;
            }
        }
        CHECK(pos==area->end && count==area->count);
    }
    // Pozice parametrů z kratší varianty bloku již nejsou použitelné.
    CHECK(modifyPart(paged,0,fields,issue).empty() && !issue.empty() && paged.bytes==many);
    auto currentFields=description.fields;
    for (auto &field:currentFields) if (field.name=="Pause (ticks)") field.value=123456;
    auto modified=modifyPart(paged,0,currentFields,issue);
    CHECK(!modified.empty() && paged.edit(Action::Replace,modified));
    auto editedBytes=paged.bytes;
    auto afterEdit=detail(paged,0,0);
    CHECK(afterEdit.blockIndex.count==513 && !afterEdit.blockIndex.pages.empty());
    CHECK(std::equal(extra.begin(),extra.end(),editedBytes.begin()+afterEdit.blockIndex.pages.front()));
    CHECK(paged.travel(false) && paged.bytes==many && paged.travel(true) && paged.bytes==editedBytes);
    auto reopened=openTape(editedBytes);
    CHECK(detail(reopened,0,0).blockIndex.count==513);
    CHECK(tagPage(reopened.bytes,afterEdit.blockIndex,32).size()==1);

    {
        for (auto header:{Bytes{'Z','X','T','a','p','e','!',0x1a,1,20},
                          Bytes{'T','a','p','e','M','Z','!',0x1a,1,1}}) {
            header.push_back(0x35);
            header.resize(27,0xff);
            header.insert(header.end(),{3,0,0,0,1,2,3,0x20,10,0});
            auto custom=openTape(header);
            auto view=bitPayload(*custom.doc,custom.bytes,0);
            CHECK(view.offset==31 && view.size==3 && view.used==8);
            CHECK(!custom.patchByte(0,7,true) && !custom.patchByte(3,5,false) && custom.bytes==header);
            CHECK(custom.patchByte(0,0,false) && custom.patchByte(2,255,false));
            auto expected=header;
            expected[31]=0;
            expected[33]=255;
            CHECK(custom.bytes==expected && custom.entryId(1)==2);
            CHECK(custom.travel(false) && custom.travel(false) && custom.bytes==header);
            CHECK(custom.travel(true) && custom.travel(true) && custom.bytes==expected);
            if (header[0]=='Z') {
                auto legacy=header;
                legacy[9]=0;
                auto old=openTape(legacy);
                CHECK(!bitPayload(*old.doc,old.bytes,0).size && !old.patchByte(0,7,false) && old.bytes==legacy);
            }
            header[30]=255;
            CHECK(!bitPayload(*custom.doc,header,0).size);
            header.resize(31);
            header[30]=header[27]=0;
            auto emptyCustom=openTape(header);
            CHECK(!bitPayload(*emptyCustom.doc,header,0).size && !emptyCustom.patchByte(0,1,false));
        }
    }
    {
        const Bytes rawHardware{0x33,2,0,1,0,0xfe,0x88,0xdb};
        std::vector<HardwareRow> rows;
        CHECK(readHardware(rawHardware,rows) && rows.size()==2 && hardwareBlock(rows)==rawHardware);
        CHECK(!readHardware({0x33},rows) && !readHardware({0x33,1,2,3},rows));
        CHECK(!readHardware({0x33,0,1},rows) && !readHardware({0x32,0},rows) && hardwareBlock(rows)==rawHardware);
        CHECK(hardwareBlock({}).empty() && hardwareBlock({{256,0,0}}).empty());
        CHECK(hardwareBlock({{0,256,1}}).empty() && hardwareBlock({{0,1,256}}).empty());
        CHECK(hardwareBlock(std::vector<HardwareRow>(256)).empty());
        CHECK(hardwareBlock(std::vector<HardwareRow>(255)).size()==767);
        for (auto header:{Bytes{'Z','X','T','a','p','e','!',0x1a,1,20},
                          Bytes{'T','a','p','e','M','Z','!',0x1a,1,1}}) {
            header.insert(header.end(),{0x20,1,0});
            auto hardware=openTape(header);
            CHECK(hardware.edit(Action::Append,rawHardware) && hardware.selected==1);
            auto copy=rows;
            copy.front()={3,0,1};
            copy.push_back({0,1,3});
            CHECK(hardware.edit(Action::Replace,hardwareBlock(copy)) && hardware.entryId(1)==2);
            const auto saved=hardware.bytes;
            auto next=openTape(saved);
            CHECK(next.doc->count==2 && next.doc->entries[1].size==11);
            CHECK((Bytes(saved.begin()+13,saved.end())==Bytes{0x33,3,3,0,1,0xfe,0x88,0xdb,0,1,3}));
            CHECK(hardware.travel(false) && Bytes(hardware.bytes.begin()+13,hardware.bytes.end())==rawHardware);
            CHECK(hardware.travel(false) && hardware.bytes==header && hardware.travel(true) && hardware.travel(true));
            CHECK(hardware.bytes==saved);
        }
    }
    Archive entries{{0,"Title"},{2,"Author"},{197,std::string("X\0Y",3)},{2,"Other"}};
    Archive parsed;
    auto archive = archiveBlock(entries);
    CHECK(readArchive(archive,parsed) && parsed == entries);
    archive.pop_back();
    CHECK(!readArchive(archive,parsed) && parsed == entries);
    CHECK(archiveBlock({{0,std::string(256,'A')}}).empty());
    Result analysis;
    analysis.rate = 44100;
    analysis.findings.emplace_back();
    analysis.findings.back().pass=2;
    analysis.findings.back().channel=1;
    analysis.intervals.push_back({50,70,true});
    analysis.findings.back().name = "=formula\",test\n";
    auto report = catalog(b,&analysis,ReportType::Json,false);
    std::string json(report.begin(),report.end());
    CHECK(json.find("\"offset\":132") != std::string::npos);
    CHECK(json.find("=formula\\\",test\\u000a") != std::string::npos);
    CHECK(json.find("\"pass\":2,\"channel\":2")!=std::string::npos);
    CHECK(json.find("\"first\":50,\"last\":70,\"overlap\":true")!=std::string::npos);
    report = catalog(b,&analysis,ReportType::Csv,false);
    CHECK(std::string(report.begin(),report.end()).find("\"'=formula\"\",test ") != std::string::npos);
    auto broken = openTape(Bytes{1,2},TAPE_MZF);
    {
        PrintOptions print;
        print.title="Páska </title><script> & 100%";
        auto single=openTape(raw,TAPE_MZF);
        auto code=codeRange(single);
        CHECK(code.size==4 && code.offset==128 && !code.exec && !code.base);
        auto atEnd=openTape(program(nullptr,"END",1,65532,65535,&data),TAPE_MZF);
        code=codeRange(atEnd);
        CHECK(code.exec && *code.exec==65535 && code.base==65532 && code.size==4);
        CHECK(!codeRange(broken).size);
        CHECK(codeRange(openTape(Bytes(65536,1))).size==65536 && !codeRange(openTape(Bytes(65537,1))).size);
        CHECK(!codeRange(openTape({3,0,255,1,1},TAPE_TAP)).size);
        code=codeRange(openTape({3,0,255,1,254},TAPE_TAP));
        CHECK(code.size==1 && code.offset==3);
        auto sheet=cassetteSheet(single,false,&b,true,print);
        std::string html(sheet.begin(),sheet.end());
        CHECK(html.find("<script>")==std::string::npos && html.find("&lt;script&gt; &amp;")!=std::string::npos);
        CHECK(html.find("<h2>A</h2>")<html.find("<h2>B</h2>") && html.find("<h2>B</h2>")!=std::string::npos);
        CHECK(html.find("width:88mm;height:12mm")!=std::string::npos && html.find("1234h")!=std::string::npos);
        print.onlyB=true;
        print.width=40;
        print.height=8;
        print.list=false;
        sheet=cassetteSheet(single,true,nullptr,false,print);
        html.assign(sheet.begin(),sheet.end());
        CHECK(html.find("<table>")==std::string::npos && html.find("<b>B</b>")!=std::string::npos);
        CHECK(html.find("<b>A</b>")==std::string::npos && html.find("width:40mm;height:8mm")!=std::string::npos);
        auto rejected=[&](const Revision *second) {
            try { cassetteSheet(single,false,second,false,print); }
            catch (const std::runtime_error &) { return true; }
            return false;
        };
        CHECK(rejected(&b));
        print.onlyB=false;
        print.height=31;
        CHECK(rejected(nullptr));
        print.height=30;
        print.width=101;
        CHECK(rejected(nullptr));
        print.width=100;
        print.title.clear();
        CHECK(rejected(nullptr) && single.bytes==raw);
    }
    CHECK(!broken.edit(Action::Duplicate));
    return 0;
}

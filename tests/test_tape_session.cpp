/**
 * @file test_tape_session.cpp
 * @brief Výběr záznamů, filtr stavu a opětovné načtení otevřené pásky bez okna a bez zápisu na disk.
 */
#include "tapemz/tape_session.hpp"
#include "tapemz/save_target.hpp"
#include "libs/tape_ops/revision.hpp"
#include <cstdio>
#include <cstring>

/** @brief Vyhodnotí podmínku právě jednou a při chybě ukončí funkci s číslem řádku. */
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"Tape session check failed at %d: %s\n",__LINE__,#x); return false; } } while (0)

/** @brief Seznam fyzických indexů pro porovnání výběru. */
using Rows=std::vector<unsigned>;

/** @brief Sestaví platný program MZF se zadaným jménem.
 * @param name Jméno v ASCII, nejvýše 16 znaků.
 * @param size Délka těla v bajtech, nejvýše 255.
 * @return Hlavička 128 B a tělo vyplněné hodnotou 55h. */
static tape::Bytes program(const char *name,unsigned size=4) {
    tape::Bytes data(128+size,0);
    data[0]=1;
    std::memset(&data[1],0x0d,17);
    std::memcpy(&data[1],name,std::strlen(name));
    data[0x12]=uint8_t(size);
    std::fill(data.begin()+128,data.end(),uint8_t(0x55));
    return data;
}

/** @brief Otevře data jako pásku stejnou cestou jako po načtení souboru.
 * @param path Jméno s příponou, soubor nemusí existovat.
 * @param bytes Obsah převzatý hodnotou.
 * @return Páska s otiskem zdroje, při chybě indexu prázdný ukazatel a text na stderr. */
static std::unique_ptr<Tape> opened(const char *path,tape::Bytes bytes) {
    auto item=std::make_unique<Tape>();
    item->path=path;
    item->diskHash=tape::fingerprint(bytes);
    item->bytes=std::move(bytes);
    std::string error;
    auto next=indexed(std::move(item),error);
    if (!next) std::fprintf(stderr,"%s\n",error.c_str());
    return next;
}

/** @brief Připraví dokončené čtení téhož souboru, jaké by předalo pracovní vlákno.
 * @param sample Prázdný přenos volajícího.
 * @param old Páska, která se má nahradit.
 * @param bytes Nový obsah souboru.
 * @param hint Formát pro sestavení indexu. */
static void finished(Transfer &sample,const Tape &old,tape::Bytes bytes,TapeFormat hint) {
    sample.path=old.path;
    sample.owner=old.identity;
    sample.version=old.version;
    sample.bytes=std::move(bytes);
    sample.digest=tape::fingerprint(sample.bytes);
    sample.index.reset(tape_document_open(sample.bytes.data(),(uint32_t)sample.bytes.size(),hint));
}

/** @brief Ověří bajty z Hexdumpu: počítají se jako neuložené, zápis nechá výpis na místě a odložený krok počká na úspěch.
 * @return True při shodě, jinak false s diagnostikou. */
static bool typedBytes() {
    tape::Bytes source=program("FIRST");
    const auto second=program("SECOND");
    source.insert(source.end(),second.begin(),second.end());
    auto t=opened("two.mzt",source);
    CHECK(t && t->doc->count==2 && !t->unsaved() && !t->pending());
    t->select(1);
    t->show(Hex);
    t->whole=true;
    t->reveal=false;
    t->match=t->address=132+129;
    t->span=1;
    t->hexEdit.active=true;
    CHECK(t->hexEdit.character(*t,132+129,'Z',HexCharset::Raw) && t->pending() && t->unsaved() && !t->dirty());
    auto other=opened("other.mzt",program("OTHER"));
    other->dragRows={0};
    t->dragRows={0};
    CHECK(!takeRows(*other,*t,1) && t->doc->count==2 && !other->problem.empty());
    t->applyDraft(Tape::Deferred::Save);
    CHECK(t->deferred==Tape::Deferred::Save && !t->pending() && t->dirty() && t->bytes[132+129]=='Z');
    CHECK(t->panel==Hex && t->whole && !t->reveal && t->selected==1 && t->match==size_t(132+129) && t->hexEdit.active);
    t->deferred=Tape::Deferred::None;
    CHECK(!t->writeBytes() && !t->hexEdit.error.empty() && t->travel(false) && t->bytes==source && !t->undoable());
    // Mimo Hexdump začíná výběr po změně pásky jako dřív od začátku položky.
    t->show(Records);
    t->whole=true;
    t->reveal=false;
    refreshAfterEdit(*t);
    CHECK(!t->whole && t->reveal);
    return true;
}

/** @brief Ověří zachování panelu při nahrazení jediného bloku prázdnou páskou TMZ i TZX.
 * @return True při shodě, jinak false s diagnostikou. */
static bool emptyReload() {
    for (auto format:{TAPE_TMZ,TAPE_TZX}) {
        const char *header=format==TAPE_TMZ ? "TapeMZ!\x1a\x02\x00" : "ZXTape!\x1a\x01\x14";
        tape::Bytes data(header,header+10);
        data.insert(data.end(),{0x20,100,0});
        auto old=opened(format==TAPE_TMZ ? "empty.tmz" : "empty.tzx",data);
        CHECK(old && old->doc->format==format && old->doc->count==1);
        old->show(Hex);
        Transfer sample;
        finished(sample,*old,tape::Bytes(header,header+10),TAPE_RAW);
        std::string error;
        auto next=reloaded(*old,sample,error);
        CHECK(next && !next->doc->count && next->panel==Hex && error.empty());
        CHECK(old->doc->count==1 && old->panel==Hex);
    }
    return true;
}

/** @brief Ověří odmítnutí opožděného, zkráceného a cizího výsledku čtení bez ztráty úprav.
 * @return True při shodě, jinak false s diagnostikou. */
static bool rejectedReload() {
    auto old=opened("edited.mzf",program("FIRST"));
    CHECK(old && !old->dirty());
    auto changed=old->bytes;
    changed[1]='R';
    CHECK(old->edit(tape::Action::Replace,changed) && old->dirty() && old->undoable());
    const auto kept=old->bytes;
    std::string error;
    Transfer sample;
    finished(sample,*old,kept,TAPE_MZF);
    ++sample.version;
    CHECK(sample.index && !reloaded(*old,sample,error) && !error.empty());
    error.clear();
    finished(sample,*old,tape::Bytes(kept.begin(),kept.begin()+32),TAPE_MZF);
    CHECK(sample.index && !reloaded(*old,sample,error) && !error.empty());
    error.clear();
    const char header[]="TapeMZ!\x1a\x02\x00";
    finished(sample,*old,tape::Bytes(header,header+10),TAPE_RAW);
    CHECK(sample.index && !reloaded(*old,sample,error) && !error.empty());
    CHECK(old->bytes==kept && old->dirty() && old->undoable());
    return true;
}

/** @brief Ověří přenos nastavení pohledu a omezení výběru na kratší pásku.
 * @return True při shodě, jinak false s diagnostikou. */
static bool keptView() {
    auto three=program("ONE");
    for (auto name:{"TWO","THREE"}) {
        auto more=program(name);
        three.insert(three.end(),more.begin(),more.end());
    }
    auto old=opened("list.mzt",three);
    CHECK(old && old->doc->count==3 && old->label(old->doc->entries[2])=="THREE");
    old->host=7;
    old->jp=true;
    old->nameStyle=1;
    old->showInspector=false;
    old->other=42;
    old->select(2,false);
    old->show(Report);
    Transfer sample;
    finished(sample,*old,tape::Bytes(three.begin(),three.begin()+2*132),TAPE_MZF);
    std::string error;
    auto next=reloaded(*old,sample,error);
    CHECK(next && error.empty() && next->doc->count==2 && next->selected==1);
    CHECK(next->identity!=old->identity && !next->dirty() && !next->undoable());
    CHECK(next->host==7 && next->jp && next->nameStyle==1 && !next->showInspector);
    CHECK(next->other==42 && next->panel==Report);
    return true;
}

/** @brief Ověří výběr s Ctrl a Shift v pořadí pásky i v seřazeném a filtrovaném výpisu.
 * @return True při shodě, jinak false s diagnostikou. */
static bool marking() {
    tape::Bytes data;
    for (auto name:{"A","B","C","D","E"}) {
        auto more=program(name);
        data.insert(data.end(),more.begin(),more.end());
    }
    auto item=opened("marks.mzt",data);
    CHECK(item && item->doc->count==5);
    auto &t=*item;
    t.rows={0,1,2,3,4};
    t.select(99,false);
    CHECK(t.selected==4 && t.marked.empty() && !t.unmarked);
    t.mark(1,false,false);
    t.mark(3,false,true);
    CHECK(t.marked==(Rows{1,2,3}) && t.selected==3);
    t.mark(0,true,false);
    CHECK(t.marked==(Rows{0,1,2,3}) && t.selected==0);
    t.mark(0,true,false);
    CHECK(t.marked==(Rows{1,2,3}) && t.selected==1);
    t.mark(2,false,false);
    CHECK(t.marked.empty() && t.selected==2 && !t.unmarked);
    t.mark(2,true,false);
    CHECK(t.unmarked && t.marked.empty() && t.selected==2);
    t.mark(4,true,false);
    CHECK(!t.unmarked && t.marked.empty() && t.selected==4);
    // Rozsah se Shift sleduje pořadí na obrazovce, výsledek je ve fyzickém pořadí.
    t.rows={0,1,3,4};
    t.sorted={4,0,3,1};
    t.rank={1,3,4,2,0};
    CHECK(t.position(2)==t.rows.size() && t.position(3)==2 && !t.reorderable());
    t.mark(4,false,false);
    t.mark(3,false,true);
    CHECK(t.marked==(Rows{0,3,4}) && t.selected==3);
    refreshAfterEdit(t);
    CHECK(t.rows.empty() && t.sorted.empty() && t.rank.empty() && t.marked.empty() && t.refresh && !t.issues);
    return true;
}

/** @brief Ověří navržené jméno pro uložení a pravidlo pro příponu.
 * @return True při shodě, jinak false s diagnostikou. */
static bool saveNames() {
    using saving::suggestedName;
    using saving::wantedExtension;
    CHECK(suggestedName("demo.mzt",TAPE_MZF,3,false)=="demo.mzt" && suggestedName("demo.mzt",TAPE_MZF,3,true)=="demo-copy.mzt");
    CHECK(suggestedName("Hra.M12",TAPE_MZF,1,false)=="Hra.M12" && suggestedName("hra.mzf",TAPE_MZF,2,false)=="hra.mzt");
    CHECK(suggestedName("v1.2",TAPE_MZF,1,false)=="v1.2.mzf" && suggestedName("a.b.mzt",TAPE_MZF,1,true)=="a.b-copy.mzt");
    CHECK(suggestedName("demo.mzt",TAPE_TMZ,3,false)=="demo.tmz" && suggestedName("x.tzx",TAPE_TZX,1,false)=="x.tzx");
    CHECK(suggestedName("",TAPE_TAP,1,false)=="tape.tap" && suggestedName("",TAPE_MZF,1,true)=="program-copy.mzf");
    CHECK(suggestedName("a.flac",TAPE_WAV,1,false)=="a.wav" && suggestedName("",TAPE_WAV,0,false)=="rendered.wav");
    CHECK(wantedExtension("a.mzt","C:/x.y/b.MZF").empty() && wantedExtension("a.mzt","b.tap")==".mzf, .m12, .mzt");
    CHECK(wantedExtension("a.mzt","C:/x.mzt/b")==".mzf, .m12, .mzt" && wantedExtension("a.tmz","a.tzx")==".tmz");
    CHECK(wantedExtension("a.wav","a.flac")==".wav" && wantedExtension("a.wav","a.WAV").empty() &&
          wantedExtension("a.flac","a.wav")==".flac" && wantedExtension("a.aiff","a.aif").empty());
    CHECK(wantedExtension("batch.csv","x.txt").empty() && wantedExtension("batch.csv","x").empty() &&
          wantedExtension("batch.csv","tape.tmz")==".csv");
    CHECK(saving::sameFile("tape.mzt","tape.mzt") && !saving::sameFile("tape.mzt","other.mzt"));
    return true;
}

/** @brief Spustí všechny kontroly.
 * @return Nula při úspěchu, jinak 1 s diagnostikou na stderr. */
/** @brief Ověří přesun záznamů mezi páskami a že neúspěch nezmění ani jednu.
 * @return True po všech kontrolách. */
static bool moving() {
    auto two=program("ONE"),one=program("TWO"),dest=program("DEST");
    const auto first=two;
    two.insert(two.end(),one.begin(),one.end());
    auto src=opened("source.mzt",two),dst=opened("target.mzf",dest);
    CHECK(src && dst);
    src->dragRows={0};
    // Řádky 0 a 1 jsou celá páska a ta by zůstala prázdná.
    auto all=src->dragRows;
    src->dragRows={0,1};
    CHECK(!takeRows(*dst,*src,1) && !dst->problem.empty() && src->problem.empty());
    CHECK(src->bytes==two && dst->bytes==dest && !src->undoable() && !dst->undoable());
    src->dragRows=all;
    CHECK(takeRows(*dst,*src,1));
    auto joined=dest;
    joined.insert(joined.end(),first.begin(),first.end());
    CHECK(src->bytes==one && dst->bytes==joined && src->dirty() && dst->dirty() && src->refresh);
    CHECK(src->travel(false) && src->bytes==two && dst->bytes==joined);
    CHECK(dst->travel(false) && dst->bytes==dest);
    // Cíl, který záznam nepřijme, nechá zdroj beze změny.
    auto tap=opened("target.tap",{2,0,255,255});
    CHECK(tap);
    src->dragRows={1};
    CHECK(!takeRows(*tap,*src,1) && !tap->problem.empty() && src->bytes==two && !src->undoable());
    return true;
}

/** @brief Ověří počet nálezů a čas kontroly u dobrých a poškozených záznamů.
 * @return True při shodě, jinak false s diagnostikou. */
static bool checks() {
    auto good=opened("good.mzt",program("A"));
    CHECK(good && !good->issues && good->checkedAt().size()==8);
    // Délka 3, příznak FFh, bajt 01h a špatný součet. Druhý blok je v pořádku.
    auto tap=opened("bad.tap",tape::Bytes{3,0,0xff,1,0,3,0,0xff,1,0xfe});
    CHECK(tap && tap->doc->format==TAPE_TAP && tap->doc->count==2 && tap->issues==1);
    auto data=program("B");
    data.pop_back();
    auto cut=opened("cut.mzf",data);
    CHECK(cut && cut->doc->count==1 && cut->issues==1);
    cut->checked=0;
    CHECK(cut->checkedAt()=="-");
    return true;
}

/** @brief Ověří posouzení nového jména v okně pro přejmenování.
 * @return True po všech kontrolách. */
static bool renaming() {
    auto t=opened("name.mzf",program("OLD"));
    CHECK(t);
    auto &d=t->renaming;
    d.begin(*t,false);
    CHECK(std::string(d.name)=="OLD");
    CHECK(d.check(*t)==tape::Bytes(t->bytes.begin()+1,t->bytes.begin()+18) && d.error.empty() && d.warning.empty());
    std::strcpy(d.name,"NEW");
    const auto field=d.check(*t);
    CHECK(field.size()==17 && field[0]=='N' && field[3]==0x0d && d.error.empty() && d.warning.empty());
    CHECK(t->rename(field) && std::memcmp(&t->bytes[1],"NEW\r",4)==0);
    std::strcpy(d.name,"12345678901234567");
    CHECK(d.check(*t).empty() && !d.error.empty());
    // Varuje, jen když delší jméno přepíše data za původním ukončením.
    auto odd=program("OLD");
    odd[6]=0xfe;
    auto hidden=opened("hidden.mzf",odd);
    CHECK(hidden);
    hidden->renaming.begin(*hidden,false);
    CHECK(hidden->renaming.check(*hidden)[5]==0xfe && hidden->renaming.warning.empty());
    std::strcpy(hidden->renaming.name,"NEW");
    CHECK(hidden->renaming.check(*hidden)[5]==0xfe && hidden->renaming.warning.empty());
    std::strcpy(hidden->renaming.name,"LONGER");
    CHECK(!hidden->renaming.check(*hidden).empty() && !hidden->renaming.warning.empty());
    return true;
}

/** @brief Ověří převzetí práce na pozadí bez vykreslení: úspěch, vadný zvuk a dekódovanou nahrávku.
 * @return True při shodě, jinak false s diagnostikou. */
static bool collected() {
    auto t=opened("one.mzf",program("ONE"));
    CHECK(t);
    t->tools.begin(*t->doc,t->bytes,tape::Target::Wav,0);
    CHECK(t->tools.future.valid());
    t->tools.future.wait();
    t->collect();
    CHECK(!t->tools.future.valid() && t->tools.result.error.empty() && !t->tools.result.data.empty() && t->panel!=Signal);
    const auto wav=t->tools.result.data;
    const auto source=t->bytes;
    // Dokončený výsledek dekodéru zastoupíme daty přímo, kodeky sestavení mít nemusí.
    t->tools.pending.target=tape::Target::Import;
    t->tools.result.data={'b','a','d'};
    t->collect();
    CHECK(t->panel==Signal && !t->tools.result.error.empty() && t->bytes==source && t->original.empty());
    t->tools.result={};
    t->tools.result.data=wav;
    t->collect();
    CHECK(t->bytes==wav && t->original==source && t->doc->format==TAPE_WAV && t->tools.future.valid());
    t->tools.future.wait();
    t->collect();
    CHECK(!t->tools.future.valid() && !t->tools.deck.signal.data.empty());
    return true;
}

int main() {
    if (!collected() || !emptyReload() || !typedBytes() || !rejectedReload() || !keptView() || !marking() || !saveNames() || !moving() || !renaming() || !checks()) return 1;
    std::puts("Tape session: selection, reload and rejected results passed");
    return 0;
}

/**
 * @file test_tape_batch.cpp
 * @brief Ověření migrace a souběžných změn předvoleb, matice převodů, parametrů detekce, izolace náhledu, přehledu CSV a obnovy po kolizi cíle.
 */
#include "tapemz/batch.hpp"
#include "libs/tape_ops/codec.hpp"
#include "libs/tape_ops/flow.hpp"
#include "libs/tape_ops/session.hpp"
#include "tape/write_probe.hpp"
#include "tapemz/preferences.hpp"
#include "tapemz/local_uri.hpp"
#include "tapemz/transfer.hpp"
#include "libs/tmz/tmz_mzt.h"
#include "tapemz/export.hpp"
#include <chrono>
#include <algorithm>
#include <thread>
#include "libs/tmz/tmz_tlv.h"
#include <SDL3/SDL_main.h>
#include <filesystem>
#include <fstream>
#include "libs/tape_ops/zip.hpp"
#include <cstring>
#include <SDL3/SDL_filesystem.h>

/** @brief Ukončí test s číslem řádku, pokud jednou vyhodnocený výraz neplatí. */
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"Batch check failed at %d: %s\n",__LINE__,#x); return 1; } } while (0)

/**
 * @brief Projde adresář stejnou cestou jako GUI a připraví pouze MZF do TMZ bez publikování.
 * @param normalizeEnd Povolit pouze přesnou shodu koncové adresy a skutečné délky.
 * @param root Adresář dostupný jen pro čtení, včetně podadresářů.
 * @return Nula při dokončení celé dávky, jedna při chybě sestavení náhledu.
 * @post Vypíše pouze souhrn, názvy zdrojů nezveřejňuje.
 */
static int preview(const std::filesystem::path &root,bool normalizeEnd) {
    namespace fs = std::filesystem;
    Batch batch;
    batch.options.target = tape::Target::Tmz;
    batch.options.profile.clear();
    batch.normalizeEnd = normalizeEnd;
    batch.folder = fs::current_path().u8string();
    batch.addDirectory(root.u8string(),true);
    CHECK(batch.error.empty() && std::is_sorted(batch.paths.begin(),batch.paths.end()));
    batch.paths.erase(std::remove_if(batch.paths.begin(),batch.paths.end(),[](const auto &path) {
        return SDL_strcasecmp(fs::u8path(path).extension().u8string().c_str(),".mzf")!=0;
    }),batch.paths.end());
    batch.prepare();
    unsigned failures = 0, warnings = 0;
    uint64_t bytes = 0;
    for (auto &item : batch.items) {
        failures += !item.error.empty();
        warnings += !item.warning.empty();
        bytes += item.size;
    }
    std::printf("Files: %zu, prepared: %zu, errors: %u, warnings: %u, bytes: %llu\n",
                batch.paths.size(),batch.items.size()-failures,failures,warnings,(unsigned long long)bytes);
    return batch.paths.empty() || !batch.error.empty() || batch.paths.size() != batch.items.size();
}

/**
 * @brief Ověří obnovení dávky bez původní fronty a dočasného úložiště.
 * @param dir Vypůjčená prázdná zapisovatelná složka vyhrazená tomuto testu.
 * @pre Složku neupravuje jiný proces. Volá se synchronně z hlavního vlákna.
 * @return Nula po ověření obou převodů, jedna při první neshodě. Výjimky souborového systému se šíří.
 * @post Úspěšný test odstraní vlastní soubory. Při chybě ponechá podklady pro rozbor.
 */
static int interruptedBatch(const std::filesystem::path &dir) {
    namespace fs = std::filesystem;
    const auto plan=dir/"restart.tmzbatch";
    const auto first=dir/"part-1.tmz", blocked=dir/"part-2.tmz";
    const auto next=dir/"part-2-2.tmz";
    const tape::Bytes foreign{0x58,0x33};
    tape::Bytes expected[2];
    {
        Batch task;
        task.folder=dir.u8string();
        task.resume=true;
        task.options.target=tape::Target::Tmz;
        SDL_strlcpy(task.pattern,"part-{index}",sizeof task.pattern);
        for (unsigned i=0;i<2;++i) {
            tape::Bytes body{0x20,(uint8_t)i,0x77};
            auto raw=tape::program(nullptr,i?"TWO":"ONE",1,0,0,&body);
            auto source=dir/(std::to_string(i)+".mzf");
            CHECK(save_new_file(source.u8string(),raw));
            task.paths.push_back(source.u8string());
            tape::Index doc(tape_document_open(raw.data(),(uint32_t)raw.size(),TAPE_MZF),tape_document_free);
            CHECK(doc);
            tape::Progress progress;
            expected[i]=tape::convert(*doc,raw,task.options,progress).data;
            CHECK(!expected[i].empty());
        }
        CHECK(expected[0]!=expected[1] && task.savePlan(plan.u8string()));
        task.prepare();
        CHECK(task.items.size()==2 && !task.items[0].saved && !task.items[1].saved);
        CHECK(save_new_file(blocked.u8string(),foreign));
        task.publish();
        CHECK(task.items[0].saved && !task.items[1].saved && !task.items[1].error.empty());
    }
    const auto stamp=fs::last_write_time(first);
    Batch fresh;
    CHECK(fresh.loadPlan(plan.u8string()) && fresh.resume);
    fresh.prepare();
    CHECK(fresh.items.size()==2 && fresh.items[0].saved && !fresh.items[1].saved);
    CHECK(fresh.items[1].name==next.filename().u8string());
    fresh.publish();
    CHECK(fresh.items[1].saved && fs::last_write_time(first)==stamp);
    for (const auto &file : {first,next,blocked}) {
        std::ifstream input(file,std::ios::binary);
        CHECK(input && tape::Bytes(std::istreambuf_iterator<char>(input),{})==
              (file==blocked?foreign:expected[file==next]));
    }
    fresh.prepare();
    CHECK(fresh.items.size()==2 && fresh.items[0].saved && fresh.items[1].saved);
    for (const auto &file : {first,next,blocked,plan,dir/"0.mzf",dir/"1.mzf"}) CHECK(fs::remove(file));
    return 0;
}

/** @brief Povolení zastavení na první části druhého WAV v izolovaném potomkovi. */
static bool pauseSecond=false;

void tapeWriteCheckpoint(const std::string &path,std::FILE *file,std::size_t written) {
    if (!pauseSecond || written!=262144 || std::filesystem::u8path(path).filename()!="part-2.wav") return;
    if (std::fflush(file)!=0) return;
    std::ofstream("paused").put('1');
    // Rodič otevřenou rouru neuzavře, proces má být v tomto místě ukončen.
    (void)std::getchar();
}

/**
 * @brief Spustí plán do přerušení nebo jej obnoví bez původního procesu.
 * @param restart Při pravdě načte uložený plán a dokončí zbývající výstup.
 * @pre Pracovní adresář je vyhrazený testu. Při prvním spuštění je prázdný.
 * @return Nula po obnově a ověření dat. Jedna při chybě či nepřerušeném zápisu.
 * @post Soubory zůstanou v adresáři pro kontrolu rodičem. Výjimky se šíří.
 */
static int crashBatch(bool restart) {
    namespace fs=std::filesystem;
    Batch task;
    const auto dir=fs::current_path();
    const auto plan=(dir/"job.tmzbatch").u8string();
    if (!restart) {
        task.folder=dir.u8string();
        task.resume=true;
        task.setFormat(5);
        SDL_strlcpy(task.pattern,"part-{index}",sizeof task.pattern);
        for (int i=0;i<2;++i) {
            tape::Bytes body(1024,(uint8_t)(i+1));
            const auto source=(dir/(std::to_string(i)+".mzf")).u8string();
            CHECK(save_new_file(source,tape::program(nullptr,i?"TWO":"ONE",1,0,0,&body)));
            task.paths.push_back(source);
        }
        CHECK(task.savePlan(plan));
        task.prepare();
        CHECK(task.items.size()==2 && task.items[1].size>262144);
        pauseSecond=true;
        task.publish();
        return 1;
    }
    CHECK(task.loadPlan(plan) && task.resume && task.options.target==tape::Target::Wav);
    task.prepare();
    CHECK(task.items.size()==2 && task.items[0].saved && !task.items[1].saved);
    CHECK(task.items[1].name=="part-2-2.wav");
    task.publish();
    CHECK(task.items[1].saved);
    task.prepare();
    CHECK(task.items.size()==2 && task.items[0].saved && task.items[1].saved);
    return 0;
}

/**
 * @brief Porovná vrcholy všech šesti kódování ve stromu s lichým počtem listů.
 * @param dir Vlastní prázdný adresář testu. Vytvořený WAV po kontrole odstraní.
 * @return Nula při shodě, jinak jedna a diagnostika na stderr.
 * @pre Hostitel používá IEEE 754 little endian jako testované platformy.
 */
static int overviewTest(const std::filesystem::path &dir) {
    auto path=(dir/"overview.wav").u8string();
    for (int type:{8,16,24,32,-32,-64}) {
        WaveRange w;
        w.frames=w.last=1025;
        w.encoding=type<0 ? 3 : 1;
        w.bits=std::abs(type);
        w.width=w.bits/8;
        w.rate=48000;
        w.channels=1;
        w.offset=44;
        w.size=44+w.frames*w.width+(w.width%2);
        tape::Bytes data(w.size,type==8 ? 128 : 0);
        std::memcpy(data.data(),"RIFF    WAVEfmt ",16);
        tmz_wr32(data.data()+4,w.size-8);
        tmz_wr32(data.data()+16,16);
        tmz_wr16(data.data()+20,w.encoding);
        tmz_wr16(data.data()+22,1);
        tmz_wr32(data.data()+24,w.rate);
        tmz_wr32(data.data()+28,w.rate*w.width);
        tmz_wr16(data.data()+32,w.width);
        tmz_wr16(data.data()+34,w.bits);
        std::memcpy(data.data()+36,"data",4);
        tmz_wr32(data.data()+40,w.frames*w.width);
        for (unsigned i:{255u,1024u}) {
            auto out=data.data()+44+i*w.width;
            double v=i==255 ? -0.5 : 0.25;
            float f=float(v);
            if (type==-64) std::memcpy(out,&v,8);
            else if (type==-32) std::memcpy(out,&f,4);
            else out[w.width-1]=uint8_t(int(v*128)+(type==8 ? 128 : 0));
        }
        CHECK(save_new_file(path,data));
        SDL_PathInfo info{};
        CHECK(SDL_GetPathInfo(path.c_str(),&info));
        w.modified=info.modify_time;
        Transfer t;
        CHECK(t.start(path,{},w,{},true) && t.poll(true) && t.choose && t.error.empty());
        auto &o=t.overview;
        CHECK(o.tree.size()==10 && o.stride==256);
        CHECK(o.bounds(0,1025)[0].low==-.5f && o.bounds(0,1025)[0].high==.25f);
        CHECK(o.bounds(256,1024)[0].low==0 && o.bounds(256,1024)[0].high==0);
        CHECK(o.bounds(1024,1025)[0].low==.25f && o.bounds(0,1025)[1].low==1);
        CHECK(o.bounds(256,256)[0].high==-1 && o.bounds(0,UINT32_MAX)[0].high==.25f);
        CHECK(std::filesystem::remove(std::filesystem::u8path(path)));
    }
    return 0;
}

/**
 * @brief Ověří historii strukturálních změn od načtení až po zápis a nové načtení.
 * @param path Dosud neexistující soubor v soukromé testovací složce.
 * @param tmz True pro TMZ 1.1, false pro TZX 1.20.
 * @pre Výhradní přístup k cestě po dobu všech přenosů.
 * @return Nula po úspěšné kontrole, jedna s číslem řádku při selhání.
 * @post Po úspěchu odstraní svůj testovací obraz. Čeká na dokončení každé úlohy.
 * Při chybě může obraz ve složce zůstat pro kontrolu.
 */
static int editRoundTrip(const std::filesystem::path &path,bool tmz) {
    using namespace tape;
    const auto name=path.u8string();
    const Bytes header=tmz ? Bytes{'T','a','p','e','M','Z','!',0x1a,1,1} :
                             Bytes{'Z','X','T','a','p','e','!',0x1a,1,20};
    // Původní pořadí: skok, skupina A se smyčkou, B, cizí data, pauza, nabídka.
    const Bytes opaque{0x35,'X',0xff,0,1,2,3,4,5,6,7,8,9,10,11,12,13,4,0,0,0,0,0xff,0x1a,0x80};
    Bytes raw=header;
    raw.insert(raw.end(),{0x23,1,0,0x21,1,'A',0x24,2,0,0x20,77,0,0x25,0x22,0x21,1,'B',0x20,88,0,0x22});
    raw.insert(raw.end(),opaque.begin(),opaque.end());
    raw.insert(raw.end(),{0x20,99,0,0x28,9,0,2,0xf6,255,1,'A',0xfb,255,1,'B'});
    Transfer io;
    CHECK(save_new_file(name,raw) && io.start(name) && io.poll(true) && io.success);
    CHECK(io.index && io.index->count==12 && io.digest==fingerprint(raw));
    Revision r;
    r.doc=std::move(io.index);
    r.bytes=std::move(io.bytes);
    const auto original=io.digest;
    CHECK(r.bindSource(name,original));
    std::vector<Bytes> versions{raw};
    r.selected=1;
    CHECK(r.edit(Action::Down) && r.selected==4);
    versions.push_back(r.bytes);
    r.selected=10;
    CHECK(r.edit(Action::Remove));
    versions.push_back(r.bytes);
    r.selected=0;
    CHECK(r.edit(Action::Insert,{0x30,1,'Z'}));
    versions.push_back(r.bytes);
    r.selected=7;
    CHECK(r.edit(Action::Replace,{0x20,123,0}));
    versions.push_back(r.bytes);
    CHECK(!r.removeRows({2,3,4}) && r.bytes==versions.back());
    // Očekávaný výsledek vzniká nezávisle na výpočtu relativních cílů editoru.
    Bytes expected=header;
    expected.insert(expected.end(),{0x23,5,0,0x30,1,'Z',0x21,1,'B',0x20,88,0,0x22,
                                    0x21,1,'A',0x24,2,0,0x20,123,0,0x25,0x22});
    expected.insert(expected.end(),opaque.begin(),opaque.end());
    expected.insert(expected.end(),{0x28,9,0,2,0xfa,255,1,'A',0xf7,255,1,'B'});
    CHECK(r.bytes==expected && r.entryId(5)==2 && r.entryId(2)==7 && r.entryId(10)==10);
    for (size_t i=versions.size()-1;i>0;--i) CHECK(r.travel(false) && r.bytes==versions[i-1]);
    CHECK(!r.dirty() && !r.undoable());
    for (size_t i=1;i<versions.size();++i) CHECK(r.travel(true) && r.bytes==versions[i]);
    CHECK(r.dirty() && !r.redoable() && r.entryId(5)==2 && r.entryId(2)==7 && r.entryId(10)==10);
    CHECK(io.start(name,r.bytes,{},original) && io.poll(true) && io.success);
    CHECK(io.start(name) && io.poll(true) && io.success && io.digest==fingerprint(expected));
    Revision saved;
    saved.bytes=std::move(io.bytes);
    saved.doc=std::move(io.index);
    CHECK(saved.bytes==expected && saved.doc && saved.doc->count==12);
    auto links=controlFlow(saved);
    CHECK(links.size()==4 && links[0].from==0 && links[0].to==5 && links[0].kind==LinkKind::Jump);
    CHECK(links[1].from==8 && links[1].to==7 && links[1].kind==LinkKind::Loop && links[1].number==2);
    CHECK(links[2].from==11 && links[2].to==5 && links[2].kind==LinkKind::Select && links[2].label=="A");
    CHECK(links[3].from==11 && links[3].to==2 && links[3].kind==LinkKind::Select && links[3].label=="B");
    CHECK(std::filesystem::remove(path));
    return 0;
}

/**
 * @brief Porovná výstupy dávky s přímým převodem a samostatnou extrakcí MZF.
 * @pre Aktuální adresář je prázdný a zapisovatelný, patří jen volajícímu testu.
 * @post Ve složkách zůstávají syntetické vstupy a výstupy pro nezávislou kontrolu.
 * Na stdout vypíše jednu položku pro každou kombinaci. Žádné cesty z počítače nevypisuje.
 * @return Nula při shodě všech bajtů a stavů, jinak jedna a diagnostika na stderr.
 * @throws std::exception Při chybě adresáře nebo nedostatku paměti.
 */
static int compareBatchFormats() {
    namespace fs=std::filesystem;
    using namespace tape;
    CHECK(fs::is_empty("."));
    const Bytes body{0x21,0x00,0x12,0xc9};
    const auto mzf=program(nullptr,"TEST",1,0x1200,0x1200,&body);
    Bytes mzt=mzf;
    uint16_t timing[]{231,234,119,118};
    mzt.resize(mzf.size()+128);
    tmz_mzt_build_cmtspeed(timing,mzt.data()+mzf.size());
    mzt.insert(mzt.end(),mzf.begin(),mzf.end());
    const Bytes tap{4,0,0xff,0x21,0x12,0xcc};
    Bytes tzx{'Z','X','T','a','p','e','!',0x1a,1,20,0x10,0xe8,3};
    tzx.insert(tzx.end(),tap.begin(),tap.end());
    Index single(tape_document_open(mzf.data(),(uint32_t)mzf.size(),TAPE_MZF),tape_document_free);
    CHECK(single && single->count==1);
    Progress progress;
    Options settings;
    settings.profile="ROM-800-NOMINAL";
    settings.target=Target::Tmz;
    auto image=convert(*single,mzf,settings,progress);
    CHECK(image.error.empty() && !image.data.empty());
    settings.target=Target::Wav;
    settings.verifyAudio=true;
    auto wave=convert(*single,mzf,settings,progress);
    CHECK(wave.error.empty() && wave.verified==1);
    const char *names[]{"tmz","mzt","unicmt","tzx","tap","wav","mzf","decode","flac","aiff","au"};
    std::map<std::string,Bytes> sources{
        {"program.mzf",mzf},{"program.m12",mzf},{"speed.mzt",mzt},{"program.tmz",image.data},
        {"data.tap",tap},{"data.tzx",tzx},{"recording.wav",wave.data},
        {"short.mzf",Bytes(mzf.begin(),mzf.end()-1)}};
    if (codecs()) for (int kind=8;kind<=10;++kind) {
        auto other=transcode(wave.data,(Container)(kind-7),progress);
        CHECK(other.error.empty() && !other.data.empty());
        sources.emplace(std::string("recording.")+names[kind],std::move(other.data));
    }
    for (const auto &[name,data]:sources) {
        CHECK(save_new_file(name,data));
        auto ext=fs::path(name).extension().string();
        auto hint=ext==".tap" ? TAPE_TAP : ext==".mzt" || ext==".mzf" || ext==".m12" ? TAPE_MZF : TAPE_RAW;
        auto raw=audio_candidate(data,ext) ? transcode(data,Container::Wave,progress).data : data;
        Index doc(tape_document_open(raw.data(),(uint32_t)raw.size(),hint),tape_document_free);
        CHECK(doc);
        for (int kind=0;kind<(codecs()?11:8);++kind) {
            Batch task;
            task.paths={name};
            task.folder=name+"-"+names[kind];
            CHECK(fs::create_directory(task.folder));
            task.setFormat(kind);
            task.options.profile=name=="speed.mzt" ? "UNICMT" : "ROM-800-NOMINAL";
            std::vector<Bytes> expected;
            if (kind==6) {
                for (unsigned i=0;i<doc->count;++i) {
                    const auto *entry=&doc->entries[i];
                    Bytes result(tape_entry_mzf(entry,nullptr,0));
                    if (result.empty()) continue;
                    CHECK(tape_entry_mzf(entry,result.data(),(uint32_t)result.size())==result.size());
                    expected.push_back(std::move(result));
                }
            } else {
                auto result=convert(*doc,raw,task.options,progress);
                if (result.error.empty() && !result.data.empty()) expected.push_back(std::move(result.data));
            }
            task.prepare();
            CHECK(task.error.empty() && task.items.size()==std::max<size_t>(1,expected.size()));
            CHECK(fs::is_empty(task.folder));
            task.publish();
            CHECK(task.error.empty());
            if (expected.empty()) {
                CHECK(!task.items.front().error.empty() && !task.items.front().saved && fs::is_empty(task.folder));
            }
            for (size_t i=0;i<expected.size();++i) {
                const auto &item=task.items[i];
                CHECK(item.saved && item.error.empty() && item.size==expected[i].size());
                std::ifstream input(fs::path(task.folder)/item.name,std::ios::binary);
                CHECK(input.good() && Bytes(std::istreambuf_iterator<char>(input),{})==expected[i]);
            }
            std::printf("Matrix %s %s %zu\n",name.c_str(),names[kind],expected.size());
        }
        std::ifstream input(name,std::ios::binary);
        CHECK(input.good() && Bytes(std::istreambuf_iterator<char>(input),{})==data);
    }
    return 0;
}

/**
 * @brief Ověří uložený tvar zařízení zvukové linky včetně zvláštních znaků a odmítnutí chybného zápisu.
 * @return Nula při úspěchu, jedna při první neshodě. Bez souborů a zvukových zařízení.
 */
static int endpoint_roundtrip_special() {
    const audio::Endpoint device{"USB = Audio #2: ČŘ",1,2};
    CHECK(device.set() && audio::encode(device)=="1/2/USB = Audio #2: ČŘ");
    audio::Endpoint read;
    CHECK(audio::decode(audio::encode(device),read) && read==device);
    CHECK(audio::decode("0/1/a/b",read) && read.name=="a/b");
    // Prázdný text znamená nenastaveno.
    read=device;
    CHECK(audio::encode({}).empty() && audio::decode("",read) && !read.set() && read==audio::Endpoint{});
    for (const char *bad:{"5/2/x","2/2/x","a/1/x","0/a/x","0/0/x","-1/1/x","0/1/","0/1","x","/1/x","0//x",
                          " 0/1/x","0/1/a\nb","0/1/a\tb","0/99999999999/x"}) {
        read=device;
        CHECK(!audio::decode(bad,read) && read==device);
    }
    // Co by nešlo načíst zpět, se nezapíše.
    CHECK(audio::encode({"a\nb",0,1}).empty() && audio::encode({"x",2,2}).empty());
    return 0;
}

/**
 * @brief Zapíše a znovu načte nastavení linky a sloučí souběžné změny dvou instancí.
 * @param dir Existující testovací adresář.
 * @return Nula při úspěchu, jedna při první neshodě.
 * @post Po úspěchu odstraní vlastní soubory.
 */
static int audio_prefs_roundtrip(const std::filesystem::path &dir) {
    namespace fs = std::filesystem;
    const auto settings=(dir/"audio.conf").u8string();
    Preferences source;
    source.audio.out={"USB = Audio #2: ČŘ",1,2};
    source.audio.outLevel=35;
    source.audio.outInvert=true;
    source.audio.in={"Line In",0,1};
    source.audio.inInvert=true;
    source.audio.listen={"Speakers",0,1};
    Preferences read;
    CHECK(source.write(settings) && read.read(settings) && read.audio==source.audio);
    for (const char *bad:{"audio_out_level=150","audio_out_level=-1","audio_out_level=","audio_out_invert=2",
                          "audio_in_invert=yes","audio_out=5/2/x","audio_in=x","audio_listen=0/0/x"}) {
        std::ofstream(fs::u8path(settings),std::ios::binary)<<bad<<'\n';
        Preferences fresh;
        CHECK(fresh.read(settings) && fresh.audio==audio::Line{} && fresh.audio.outLevel==100);
    }
    source.audio.outLevel=101;
    CHECK(!source.write(settings));
    CHECK(fs::remove(fs::u8path(settings)));
    // Každá položka linky se slučuje zvlášť.
    Preferences one,two;
    PreferenceSync syncOne,syncTwo;
    CHECK(syncOne.exchange(settings,one,true));
    one.audio.out={"Out",0,1};
    one.audio.outLevel=40;
    one.audio.outInvert=true;
    CHECK(syncOne.exchange(settings,one,false));
    two.audio.in={"In",0,1};
    two.audio.inInvert=true;
    two.audio.listen={"Speakers",0,1};
    CHECK(syncTwo.exchange(settings,two,false));
    CHECK(two.audio.out==one.audio.out && two.audio.outLevel==40 && two.audio.outInvert);
    CHECK(syncOne.exchange(settings,one,false) && one.audio==two.audio);
    // Zrušení výběru je také změna.
    one.audio.in={};
    CHECK(syncOne.exchange(settings,one,false) && syncTwo.exchange(settings,two,false) && !two.audio.in.set());
    CHECK(fs::remove(fs::u8path(settings)) && fs::remove(fs::u8path(settings+".lock")));
    return 0;
}

/**
 * @brief Ověří rozpoznaný formát, použitý profil, kolize, průchod složkou, porovná dávkový a přímý převod, pořadí a strany vstupů i po chybě, plány, původ po spojení, historii a hromadnou extrakci.
 * @details Při vložení do TMZ ověří i správné přidělení původu po vynechání CMTSPEED
 * a odstranění částečného výsledku po chybě následujícího vstupu.
 * @details Pro přidání programů porovná původ bajtů a časování podle hranice UniCMT i návrat k výběru.
 * U dlouhého WAV změří sondu, poslední sekundu a odezvu na zrušení dvaceti čtení.
 * Ověří také migraci nastavení, poškozené hodnoty šířek a sloučení změn dvou instancí.
 * @param argc Počet argumentů včetně názvu nástroje.
 * @param argv Volitelně --preview nebo --preview-end a cesta k místní sadě vstupů MZF, případně --long-wave a testovací WAV 90 minut.
 * Režim --matrix v prázdné pracovní složce sestaví matici shody ručních a dávkových převodů.
 * Ověřuje historii s diakritikou včetně zachování lomítek při čtení staršího profilu
 * a upřednostnění poslední otevřené cesty při změně pořadí.
 * Základní běh zkouší rezervaci jmen s diakritikou i jmen zařízení před zápisem dávky.
 * Režim --zip otevře testovací archiv, ověří přerušení a vypíše délky a SHA-256 položek.
 * Režim --collection sestaví z ploché složky CSV do nového souboru vedle ní.
 * Režim --crash nebo --resume pracuje ve vyhrazeném adresáři testu přerušené dávky.
 * @pre Aktuální adresář je zapisovatelný a dočasný adresář dostupný.
 * @return Nula při úspěchu, jinak jedna a diagnostika na stderr.
 * @post Základní test po úspěchu odstraní výhradně vlastní soubory v novém testovacím adresáři.
 * Výstupy režimu --matrix uklízí volající.
 */
int main(int argc,char **argv) {
    namespace fs = std::filesystem;
    if (argc==2 && std::string(argv[1])=="--matrix") return compareBatchFormats();
    if (argc==3 && std::string(argv[1])=="--zip") {
        std::ifstream input(fs::u8path(argv[2]),std::ios::binary);
        CHECK(input.good());
        try {
            tape::Zip zip(tape::Bytes(std::istreambuf_iterator<char>(input),{}));
            std::atomic<bool> cancel{true};
            bool stopped=false;
            try { zip.extract(0,cancel); }
            catch (const std::runtime_error &) { stopped=true; }
            CHECK(stopped);
            cancel=false;
            for (size_t i=0;i<zip.members().size();++i) {
                auto data=zip.extract(i,cancel);
                CHECK(data.size()==zip.members()[i].size);
                auto digest=tape::fingerprint(data);
                std::printf("%zu %s\n",data.size(),digest.c_str());
            }
            return 0;
        } catch (const std::runtime_error &e) {
            std::fprintf(stderr,"%s\n",e.what());
            return 2;
        }
    }
    if (argc==4 && std::string(argv[1])=="--collection") {
        Batch b;
        for (const auto &f:fs::directory_iterator(fs::u8path(argv[2])))
            if (f.is_regular_file()) b.paths.push_back(f.path().u8string());
        std::sort(b.paths.begin(),b.paths.end());
        b.scanCollection();
        CHECK(b.error.empty() && !b.collection.files.empty() && b.collection.files.size()==b.paths.size());
        CHECK(save_new_file(argv[3],b.collection.csv(b.visible,b.progress.cancel)));
        return 0;
    }
    if (argc==2 && std::string(argv[1])=="--crash") return crashBatch(false);
    if (argc==2 && std::string(argv[1])=="--resume") return crashBatch(true);
    if (argc == 3 && (std::string(argv[1]) == "--preview" || std::string(argv[1]) == "--preview-end"))
        return preview(fs::u8path(argv[2]),std::string(argv[1]) == "--preview-end");
    if (argc==3 && std::string(argv[1])=="--long-wave") {
        using Clock=std::chrono::steady_clock;
        auto milliseconds=[](Clock::time_point start) {
            return std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        };
        Transfer t;
        const auto start=Clock::now();
        CHECK(t.start(argv[2]) && t.poll(true) && t.choose && t.bytes.empty());
        const auto probeMs=milliseconds(start);
        auto w=t.range;
        CHECK(w.frames==518400000 && w.channels==2 && w.rate==96000 && w.width==4);
        CHECK(t.start(argv[2],{},w,{},true));
        while (t.done<1048576) { CHECK(!t.poll()); std::this_thread::yield(); }
        t.cancel=true;
        CHECK(t.poll(true) && !t.choose && t.overview.tree.empty());
        const auto scan=Clock::now();
        CHECK(t.start(argv[2],{},w,{},true) && t.poll(true) && t.choose && t.error.empty());
        auto all=t.overview.bounds(0,w.frames);
        CHECK(all[0].low==-21555/32768.f && all[0].high==0x3210/32768.f);
        CHECK(all[1].low==0 && all[1].high==0x7654/32768.f);
        CHECK(t.overview.bounds(0,w.frames/2)[1].high==0);
        CHECK(t.overview.bounds(w.frames-1,w.frames)[0].low==0);
        CHECK(t.overview.tree.size()<=524288 && t.done.load()==t.total.load());
        std::printf("Overview: %.3f ms, %zu bytes.\n",milliseconds(scan),t.overview.tree.size()*sizeof(WaveOverview::Node));
        w.last=w.frames;
        w.first=w.last-w.capacity()-1;
        CHECK(t.start(argv[2],{},w) && t.poll(true) && !t.success && !t.error.empty());
        w.first=w.frames-96000;
        auto stale=w;
        ++stale.modified;
        CHECK(t.start(argv[2],{},stale) && t.poll(true) && !t.success && !t.error.empty());
        auto last=Clock::now();
        CHECK(t.start(argv[2],{},w) && t.poll(true) && t.success && !t.choose);
        const auto lastMs=milliseconds(last);
        CHECK(t.bytes.size()==384044 && t.index->frames==96000 && t.index->channels==2);
        CHECK(tmz_rd32(t.bytes.data()+44)==0x1234abcd && tmz_rd32(t.bytes.data()+384040)==0x76543210);
        std::printf("Large WAV: %u frames, extracted %u frames at %u Hz.\n",w.frames,t.index->frames,w.rate);
        std::printf("Header: %.3f ms, last second: %.3f ms.\n",probeMs,lastMs);
        w.first=w.last-w.capacity();
        std::vector<double> samples;
        for (int i=0;i<20;++i) {
            CHECK(t.start(argv[2],{},w));
            while (t.done.load()<1024*1024) {
                CHECK(!t.poll());
                std::this_thread::yield();
            }
            const auto interrupt=Clock::now();
            t.cancel=true;
            CHECK(t.poll(true) && !t.success && !t.index && t.bytes.empty() && t.error.empty());
            samples.push_back(milliseconds(interrupt));
        }
        std::sort(samples.begin(),samples.end());
        std::printf("Cancel (20 reads): median %.3f ms, p95 %.3f ms, max %.3f ms.\n",
                    (samples[9]+samples[10])/2,samples[18],samples.back());
        return 0;
    }
    if (argc != 1) return 1;
    {
        Batch task;
        task.paths={"private/ +1,\"A\".mzf","private\\bad.mzt"};
        task.sides={'B'};
        task.items={{task.paths[0],"=1.tmz","@warn\nnext",{},0,50,false,0,TAPE_MZF,"ROM",true},
                    {task.paths[1],{},{},"incomplete",0,0,false,1,TAPE_MZF}};
        auto report=[&task] {
            auto bytes=task.resultsCsv();
            return std::string(bytes.begin(),bytes.end());
        };
        CHECK(report()=="input,side,source,format,profile,output,bytes,renamed,state,warning,error\r\n"
                        "1,B,\"' +1,\"\"A\"\".mzf\",MZF/MZT,\"ROM\",\"'=1.tmz\",50,1,pending,\"'@warn next\",\"\"\r\n"
                        "2,,\"bad.mzt\",MZF/MZT,\"\",\"\",0,0,input_error,\"\",\"incomplete\"\r\n");
        task.items[0].error="locked";
        CHECK(report().find(",write_error,")!=std::string::npos);
        task.items[0].error.clear();
        task.items[0].saved=true;
        CHECK(report().find(",saved,")!=std::string::npos);
        task.progress.cancel=true;
        bool stopped=false;
        try { report(); } catch (const std::runtime_error &) { stopped=true; }
        CHECK(stopped && task.items[0].saved);
    }
    auto dir = fs::path("batch-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(dir));
    CHECK(editRoundTrip(dir/"round.tzx",false)==0);
    CHECK(editRoundTrip(dir/"round.tmz",true)==0);
    CHECK(overviewTest(dir)==0);
    {
        auto root=fs::absolute(dir/"inputs"),nested=root/fs::u8path("Složka");
        CHECK(fs::create_directories(nested));
        Batch scan;
        scan.paths={"previous.tzx"};
        scan.sides={'B'};
        scan.addDirectory(root.u8string(),true);
        CHECK(!scan.error.empty() && scan.paths.size()==1);
        for (auto file:{root/"b.MzT",root/"a.m12",root/"data.txt",nested/"test.TZX",nested/"a.mzf.tapemz-part"})
            CHECK(save_new_file(file.u8string(),tape::Bytes{0}));
#ifndef _WIN32
        fs::create_directory_symlink(root,nested/"cycle");
        fs::create_symlink(root/"b.MzT",root/"duplicate.mzt");
#endif
        scan.progress.cancel=true;
        scan.addDirectory(root.u8string(),true);
        CHECK(!scan.error.empty() && scan.paths.size()==1);
        scan.progress.cancel=false;
        scan.addDirectory(root.u8string(),false);
        CHECK(scan.error.empty() && scan.paths.size()==3 && scan.side(0)=='B' && scan.side(1)=='-');
        CHECK(scan.paths[1]==(root/"a.m12").u8string() && scan.paths[2]==(root/"b.MzT").u8string());
        scan.addDirectory(root.u8string(),true);
        CHECK(scan.error.empty() && scan.paths.size()==6 && scan.paths[3]==(nested/"test.TZX").u8string());
        scan.addDirectory((root/"no-folder").u8string(),false);
        CHECK(!scan.error.empty() && scan.paths.size()==6);
#ifndef _WIN32
        CHECK(fs::remove(nested/"cycle") && fs::remove(root/"duplicate.mzt"));
#endif
        for (auto file:{root/"b.MzT",root/"a.m12",root/"data.txt",nested/"test.TZX",nested/"a.mzf.tapemz-part"})
            CHECK(fs::remove(file));
        CHECK(fs::remove(nested) && fs::remove(root));
    }
    CHECK(interruptedBatch(dir)==0);
    CHECK(endpoint_roundtrip_special()==0 && audio_prefs_roundtrip(dir)==0);
    auto path = dir/fs::u8path("Páska.mzf");
    auto settings=(dir/"desktop.conf").u8string();
    {
        const auto first=Preferences::absolutePath("ÄČ"),last=Preferences::absolutePath("äč");
        const auto latest=fs::u8path(Preferences::absolutePath("ÄČ/NEW.mzf")).generic_u8string();
        const auto older=Preferences::absolutePath("äč/new.mzf");
        const auto legacy=dir/"legacy.conf";
        std::ofstream out(legacy,std::ios::binary);
        out<<"recent="<<latest<<"\nrecent="<<older<<"\nrecent_folder="<<first<<"\nrecent_folder="<<last<<'\n';
        out.close();
        Preferences old;
        CHECK(out && old.read(legacy.u8string()));
#ifdef _WIN32
        constexpr size_t expected=1;
        CHECK(Preferences::samePath("C:/Ä/Č","c:\\ä\\č"));
        CHECK(!Preferences::samePath("C:/Straße","C:/Strasse"));
#else
        constexpr size_t expected=2;
#endif
        CHECK(old.recent.size()==expected && old.folders.size()==expected);
        CHECK(old.recent.front()==latest && old.folders.front()==first);
        old.remember(older);
        old.rememberFolder(last);
        CHECK(old.recent.size()==expected && old.folders.size()==expected);
        CHECK(old.recent.front()==older && old.folders.front()==last);
        CHECK(old.write(legacy.u8string()));
        Preferences reread;
        CHECK(reread.read(legacy.u8string()) && reread.recent==old.recent && reread.folders==old.folders);
        CHECK(fs::remove(legacy));
    }
    Preferences history;
    history.remember("A/Archiv/Páska.mzt");
    history.remember("B/Archiv/Páska.mzt");
    history.remember("Hry/Páska.mzt");
    history.remember("Záznam.wav");
    CHECK(history.recentLabel(0)=="Záznam.wav" && history.recentLabel(1)=="Páska.mzt  (Hry)");
    CHECK(history.recentLabel(2)=="Páska.mzt  (B/Archiv)" && history.recentLabel(3)=="Páska.mzt  (A/Archiv)");
    CHECK(history.recentLabel(4).empty());
    {
        Preferences moved;
        for (int i=0;i<10;++i) moved.remember(std::to_string(i)+".mzf");
        const auto initial=moved.recent;
        moved.rememberLocated("bad\nname",moved.recent[2]);
        CHECK(moved.recent==initial);
        moved.rememberLocated("dohledáno.mzf",moved.recent[2]);
        CHECK(moved.recent.size()==10 && moved.recent.back()==initial.back());
        CHECK(moved.recentLabel(0)=="dohledáno.mzf" && moved.recent[3]==initial[3]);
        moved.rememberLocated(moved.recent[4],moved.recent[0]);
        CHECK(moved.recent.size()==9 && moved.recent.front()==initial[4]);
    }
    history.recent.resize(2);
    CHECK(history.recentLabel(1)=="Páska.mzt");
    Preferences prefs;
    CHECK(prefs.read(settings));
    for (unsigned i=0; i<12; ++i) prefs.remember(std::to_string(i)+".mzf");
    prefs.remember(path.u8string());
    prefs.remember(path.u8string());
    CHECK(prefs.recent.size()==10 && prefs.recent[0]==fs::absolute(path).u8string());
    auto replace=[&](const std::string &text) {
        std::ofstream out(fs::u8path(settings),std::ios::binary);
        out<<text;
    };
    // Chybějící klíče mají výchozí hodnoty, konce řádků Windows ani BOM nevadí.
    Preferences oldPrefs;
    replace("\xef\xbb\xbf# TapeMZ! settings\r\nzoom=90\r\njapanese_names=1\r\n");
    CHECK(oldPrefs.read(settings) && oldPrefs.zoom==90 && oldPrefs.japanese && oldPrefs.language=="en" &&
          oldPrefs.inspector && oldPrefs.persist && oldPrefs.bookmarks.empty());
    prefs.language="cs";
    prefs.inspector=false;
    prefs.style=3;
    // Chybná hodnota nechá výchozí, neznámý klíč a řádek bez rovnítka se přeskočí, dobré hodnoty za nimi platí.
    const auto place=Preferences::absolutePath("place");
    for (const char *bad:{"zoom=74","zoom=151","zoom=100%","zoom=","zoom= 90","zoom=99999999999","width=799","height=559","maximized=2",
                          "inspector=yes","name_style=4","places_width=79","places_open=16","language=xx","remember_recent=",
                          "open_folder=relative","save_folder=","recent=relative.mzf","recent_folder=relative","bookmark=bez cesty",
                          "bookmark=A\trelative","window.33=0 0 900 700","window.=0 0 900 700","window.1=0 0 900",
                          "window.1=0 0 900 700 5","window.1=0 0 10 10","inspector_width.96=320","inspector_width.0=179",
                          "inspector_width.1=641","inspector_width.1=320 more","inspector_width.x=320","future=1","no separator","=","\n"}) {
        Preferences read;
        const Preferences defaults;
        replace("new_window=1\n"+std::string(bad)+"\nbookmark=Místo\t"+place+"\n");
        CHECK(read.read(settings));
        CHECK(read.newWindow && read.bookmarks.size()==1 && read.bookmarks.front().second==place);
        CHECK(read.zoom==defaults.zoom && read.width==defaults.width && read.height==defaults.height && !read.maximized);
        CHECK(read.inspector && read.style==defaults.style && read.placesWidth==defaults.placesWidth &&
              read.placesOpen==defaults.placesOpen && read.language=="en" && read.persist);
        CHECK(read.openDir.empty() && read.saveDir.empty() && read.recent.empty() && read.folders.empty());
        CHECK(read.layout.empty() && read.inspectorWidths.empty());
    }
    // Historie ze souboru se zahodí, ať je vypínač před ní nebo za ní.
    for (const char *order:{"before","after"}) {
        const std::string off="remember_recent=0\n",paths="recent="+place+"\nopen_folder="+place+"\nrecent_folder="+place+"\n";
        replace(std::string(order)=="before" ? off+paths : paths+off);
        Preferences read;
        CHECK(read.read(settings) && !read.persist && read.recent.empty() && read.openDir.empty() && read.folders.empty());
    }
    // Soubor bez jediného našeho klíče se při spuštění odloží a ukládání pokračuje.
    const auto aside=fs::u8path(settings+".bad");
    for (const auto &text:{std::string(),std::string(300,'\0'),std::string("TapeMZ-Desktop 5\n1280 800 0 100 0 0 0\n"),
                           "zoom=90\n"+std::string(1024*1024,' ')}) {
        replace(text);
        Preferences fresh;
        PreferenceSync sync;
        CHECK(fresh.load(settings)==Preferences::Load::Damaged && fs::exists(fs::u8path(settings)));
        CHECK(sync.start(settings,fresh) && sync.damaged && fresh.zoom==100 && !fs::exists(fs::u8path(settings)));
        CHECK(fs::file_size(aside)==text.size());
        fresh.zoom=110;
        CHECK(sync.exchange(settings,fresh,false));
        Preferences again;
        PreferenceSync next;
        CHECK(next.start(settings,again) && !next.damaged && again.zoom==110);
        // Poškození za běhu: bez vlastní změny soubor nechá být, s ní ho odloží a zapíše místní stav.
        replace(text);
        sync.damaged=false;
        CHECK(!sync.exchange(settings,fresh,false) && !sync.damaged && fs::file_size(fs::u8path(settings))==text.size());
        fresh.style=1;
        CHECK(sync.exchange(settings,fresh,false) && sync.damaged);
        CHECK(again.read(settings) && again.zoom==110 && again.style==1 && fs::file_size(aside)==text.size());
        // Dřívější odložený soubor zůstal jako .bad.2.
        CHECK(fs::file_size(fs::u8path(settings+".bad.2"))==text.size());
        CHECK(fs::remove(aside) && fs::remove(fs::u8path(settings+".bad.2")) && fs::remove(fs::u8path(settings)));
    }
    // Opakované poškození starší odložené soubory nepřepíše: nejnovější je .bad, starší .bad.2 až .bad.10.
    {
        auto older=[&](int n) { return fs::u8path(settings+".bad."+std::to_string(n)); };
        for (int n=1;n<=11;++n) {
            replace(std::string(size_t(n),'\0'));
            Preferences fresh;
            PreferenceSync sync;
            CHECK(sync.start(settings,fresh) && sync.damaged && fs::file_size(aside)==size_t(n));
        }
        CHECK(fs::file_size(older(2))==10 && fs::file_size(older(10))==2 && !fs::exists(older(11)));
        CHECK(fs::remove(aside));
        for (int n=2;n<=10;++n) CHECK(fs::remove(older(n)));
    }
    // Složka místo souboru není poškozený profil, nesmí se přejmenovat.
    {
        Preferences fresh;
        PreferenceSync sync;
        CHECK(fs::create_directory(fs::u8path(settings)) && !sync.start(settings,fresh) && !sync.damaged);
        CHECK(!sync.exchange(settings,fresh,true) && !fs::exists(aside) && fs::remove(fs::u8path(settings)));
    }
    CHECK(fs::remove(fs::u8path(settings+".lock")));
    const WindowRect mainScreen{0,0,1920,1080},leftScreen{-1600,-30,1600,900};
    const WindowRect leftWindow{-1550,20,950,740},centered{485,170,950,740};
    // Úzký monitor, záporné souřadnice, okno mimo plochu a vnořený vlastník.
    CHECK((leftWindow.dialog(leftScreen,800,600)==WindowRect{-1475,90,800,600}));
    CHECK((WindowRect{-1850,810,960,630}.dialog(leftScreen,900,610)==WindowRect{-1600,260,900,610}));
    CHECK((WindowRect{1740,-300,1000,800}.dialog(mainScreen,960,620)==WindowRect{960,0,960,620}));
    CHECK((WindowRect{30,40,360,240}.dialog(mainScreen,300,200)==WindowRect{60,60,300,200}));
    CHECK((leftWindow.dialog(leftScreen,2400,1600)==leftScreen));
    CHECK(leftWindow.fit({mainScreen,leftScreen})==leftWindow);
    CHECK(leftWindow.fit({mainScreen})==centered);
    CHECK(leftWindow.fit({})==leftWindow);
    const WindowRect oversized{-2200,-100,2100,1400};
    CHECK(oversized.fit({mainScreen,leftScreen})==leftScreen);
    const WindowRect spanning{-300,100,900,700},hiddenTitle{200,-100,900,700};
    CHECK(spanning.recover({leftScreen,mainScreen})==spanning);
    CHECK(leftWindow.recover({mainScreen})==centered);
    CHECK(hiddenTitle.recover({mainScreen}).y==0);
    CHECK(leftWindow.recover({})==leftWindow);
    CHECK(mainScreen.arrange(0).empty());
    const WindowRect initial{320,140,1280,800};
    CHECK(mainScreen.arrange(1,true).front()==initial);
    const auto resetPair=leftScreen.arrange(2,true);
    CHECK(resetPair.size()==2 && resetPair[0].x==-1456 && resetPair[0].y==4);
    CHECK(resetPair[1].x==resetPair[0].x+32 && resetPair[1].y==36);
    const WindowRect minimum{2,3,800,560};
    CHECK(minimum.arrange(20,true).back()==minimum);
    const auto pair=mainScreen.arrange(2);
    CHECK(pair.size()==2 && pair[0].x+pair[0].w<pair[1].x && pair[1].x+pair[1].w<=1920);
    const WindowRect desktop{0,40,1920,1040};
    const auto grid=desktop.arrange(4);
    CHECK(grid.size()==4 && grid[0].w>=800 && grid[0].h>=560);
    CHECK(grid[0].y+grid[0].h<grid[2].y && grid[2].x+grid[2].w<grid[3].x);
    for (auto item:grid) CHECK(item.valid() && item.fit({desktop})==item);
    const auto cascade=leftScreen.arrange(4);
    CHECK(cascade.size()==4 && cascade[0].x<cascade[1].x && cascade[0].y<cascade[1].y);
    for (auto item:cascade) CHECK(item.valid() && item.fit({leftScreen})==item);
    const WindowRect tall{0,-2000,1100,1900};
    const auto stack=tall.arrange(3);
    CHECK(stack.size()==3 && stack[0].y+stack[0].h<stack[1].y && stack[2].fit({tall})==stack[2]);
    prefs.layout[1]=leftWindow;
    prefs.newWindow=true;
    // Systémová obsluha URI má na Windows jiná pravidla pro znaky mimo ASCII.
    CHECK(localUri("rel/path").empty() && localUri("").empty());
#ifdef _WIN32
    CHECK(localUri("C:\\Příliš #50%\\日本")=="file:///C:/Příliš%20%2350%25/日本");
    CHECK(localUri("\\\\server\\pásky\\A B")=="file://server/pásky/A%20B");
    CHECK(localUri("C:local").empty() && localUri("\\\\server").empty());
#else
    CHECK(localUri("/pásky #50%/a\\b")=="file:///p%C3%A1sky%20%2350%25/a%5Cb");
#endif
    prefs.openDir=Preferences::absolutePath("open");
    prefs.saveDir=Preferences::absolutePath("save");
    prefs.rememberFolder("relative");
    CHECK(prefs.folders.empty());
    for (unsigned i=0;i<12;++i) prefs.rememberFolder(Preferences::absolutePath("Dir"+std::to_string(i)));
    CHECK(prefs.folders.size()==10 && prefs.folderLabel(0)=="Dir11" && prefs.folderLabel(9)=="Dir2");
    prefs.rememberFolder(Preferences::absolutePath("Dir4")+"/");
    CHECK(prefs.folders.size()==10 && prefs.folderLabel(0)=="Dir4" && prefs.folderLabel(9)=="Dir2");
    prefs.rememberFolder(Preferences::absolutePath("A/Archiv"));
    prefs.rememberFolder(Preferences::absolutePath("B/Archiv"));
    CHECK(prefs.folderLabel(0)=="Archiv  (B)" && prefs.folderLabel(1)=="Archiv  (A)");
    // Počáteční složka dialogu: z Finderu je pracovní adresář "/", dialog pak začne v Dokumentech.
    {
        const auto base=fs::current_path()/"dialog-start";
        for (const char *name:{"work","docs","home","open","save"}) fs::create_directories(base/name);
        const auto at=[&](const char *name) { return Preferences::absolutePath((base/name).u8string()); };
        const auto root=fs::current_path().root_path().u8string(),missing=(base/"missing").u8string();
        CHECK(Preferences::fallbackFolder(at("work"),at("docs"),at("home"))==at("work"));
        CHECK(Preferences::fallbackFolder((base/"work/").u8string(),at("docs"),at("home"))==at("work"));
        CHECK(Preferences::fallbackFolder(root,at("docs"),at("home"))==at("docs"));
        CHECK(Preferences::fallbackFolder(root,missing,at("home"))==at("home"));
        CHECK(Preferences::fallbackFolder(missing,"",at("home"))==at("home"));
        CHECK(Preferences::fallbackFolder(root,"","")==Preferences::absolutePath(root));
        Preferences start;
        CHECK(start.dialogFolder(false,"","fallback")=="fallback" && start.dialogFolder(true,missing,"fallback")=="fallback");
        start.openDir=at("open");
        CHECK(start.dialogFolder(false,"","fallback")==at("open") && start.dialogFolder(true,"","fallback")==at("open"));
        start.saveDir=missing;
        CHECK(start.dialogFolder(true,"","fallback")==at("open"));
        start.saveDir=at("save");
        CHECK(start.dialogFolder(true,"","fallback")==at("save") && start.dialogFolder(false,"","fallback")==at("open"));
        CHECK(start.dialogFolder(true,at("work"),"fallback")==at("work") && start.dialogFolder(false,missing,"x")==at("open"));
        fs::remove_all(base);
    }
    prefs.bookmarks.emplace_back("Pásky 1",prefs.openDir);
    prefs.placesWidth=234;
    prefs.placesOpen=5;
    prefs.zoom=125;
    prefs.japanese=true;
    prefs.persist=true;
    CHECK(prefs.write(settings));
    Preferences restored;
    CHECK(restored.read(settings) && restored.recent==prefs.recent && restored.zoom==125 && restored.japanese);
    CHECK(restored.language=="cs" && !restored.inspector && restored.style==3);
    CHECK(restored.layout==prefs.layout && restored.folders==prefs.folders);
    CHECK(restored.newWindow && restored.bookmarks==prefs.bookmarks && restored.placesWidth==234);
    CHECK(restored.placesOpen==5 && restored.openDir==prefs.openDir && restored.saveDir==prefs.saveDir);
    oldPrefs.language="zz";
    CHECK(!oldPrefs.write(settings));
    prefs.persist=false;
    CHECK(prefs.write(settings) && restored.read(settings) && restored.recent.empty());
    CHECK(restored.folders.empty() && restored.openDir.empty() && restored.saveDir.empty() && restored.bookmarks==prefs.bookmarks);
    replace({0,1,2});
    CHECK(!restored.read(settings) && restored.japanese && fs::remove(fs::u8path(settings)));
    // Náhrada staré cesty nesmí smazat soubor přidaný mezitím z druhého procesu.
    {
        const auto location=(dir/"locate.conf").u8string();
        Preferences source;
        source.persist=true;
        source.remember("original.mzf");
        source.remember("keep.mzf");
        CHECK(source.write(location));
        auto peer=source;
        PreferenceSync a,b;
        a.base=source;
        b.base=peer;
        peer.remember("elsewhere.mzf");
        CHECK(b.exchange(location,peer,true));
        source.rememberLocated("relocated.mzf",source.recent.back());
        CHECK(a.exchange(location,source,true) && b.exchange(location,peer,false));
        CHECK(peer.recent==source.recent && peer.recent.size()==3);
        CHECK(peer.recentLabel(0)=="relocated.mzf" && peer.recentLabel(1)=="elsewhere.mzf" &&
              peer.recentLabel(2)=="keep.mzf");
        CHECK(fs::remove(fs::u8path(location)) && fs::remove(fs::u8path(location+".lock")));
    }
    // Dvě instance mají před souběžnými úpravami shodný výchozí stav.
    Preferences one,two;
    PreferenceSync syncOne,syncTwo;
    one.language="de";
    one.persist=true;
    one.remember("shared.mzf");
    one.rememberFolder(Preferences::absolutePath("shared"));
    // Druhá instance historii neukládala, zapnutí z první nesmí její cesty zveřejnit.
    two.persist=syncTwo.base.persist=false;
    two.rememberFolder(Preferences::absolutePath("private"));
    two.remember("private.mzf");
    CHECK(syncOne.exchange(settings,one,true));
    two.zoom=110;
    CHECK(syncTwo.exchange(settings,two,true));
    CHECK(two.language=="de" && two.persist && two.recent==one.recent && two.folders==one.folders);
    one.layout[1]=leftWindow;
    one.width=960;
    CHECK(syncOne.exchange(settings,one,false) && one.zoom==110);
    two.rememberFolder(Preferences::absolutePath("new"));
    two.remember("new.mzf");
    CHECK(syncTwo.exchange(settings,two,false));
    one.folders.clear();
    one.recent.clear();
    CHECK(syncOne.exchange(settings,one,true));
    CHECK(restored.read(settings) && restored.width==960 && restored.recent.size()==1);
    CHECK(restored.recent.front()==Preferences::absolutePath("new.mzf"));
    CHECK(restored.folders.size()==1 && restored.folderLabel(0)=="new");
    two.layout[2]=centered;
    two.style=3;
    CHECK(syncTwo.exchange(settings,two,true) && two.width==1280);
    CHECK(restored.read(settings) && restored.width==960 && restored.style==3);
    CHECK(restored.layout.size()==2 && restored.layout.at(1)==leftWindow && restored.layout.at(2)==centered);
    // Každý prohlížeč vyšel ze stejné verze profilu. Druhý nesmí přepsat změny prvního.
    const auto alpha=Preferences::absolutePath("alpha"), beta=Preferences::absolutePath("beta");
    one.bookmarks.emplace_back("A",alpha);
    two.bookmarks.emplace_back("B",beta);
    CHECK(syncOne.exchange(settings,one,false) && syncTwo.exchange(settings,two,true));
    CHECK(two.bookmarks.size()==2 && two.bookmarks[0].first=="A" && two.bookmarks[1].first=="B");
    CHECK(syncOne.exchange(settings,one,false) && one.bookmarks==two.bookmarks);
    one.bookmarks[0].first="Páska ## A";
    two.bookmarks.erase(two.bookmarks.begin()+1);
    CHECK(syncOne.exchange(settings,one,true) && syncTwo.exchange(settings,two,false));
    CHECK(two.bookmarks.size()==1 && two.bookmarks.front().first=="Páska ## A");
    CHECK(syncOne.exchange(settings,one,false));
    one.bookmarks.emplace_back("B1",beta);
    two.bookmarks.emplace_back("B2",beta);
    CHECK(syncOne.exchange(settings,one,false) && syncTwo.exchange(settings,two,true));
    CHECK(two.bookmarks.size()==3 && two.bookmarks[1].first=="B1" && two.bookmarks[2].first=="B2");
    CHECK(syncOne.exchange(settings,one,false));
    one.bookmarks[0].first="First";
    two.bookmarks[0].first="Second";
    CHECK(syncOne.exchange(settings,one,true) && syncTwo.exchange(settings,two,true));
    CHECK(two.bookmarks.front().first=="Second" && syncOne.exchange(settings,one,false));
    one.bookmarks.clear();
    two.bookmarks.emplace_back("C",Preferences::absolutePath("gamma"));
    CHECK(syncOne.exchange(settings,one,true) && syncTwo.exchange(settings,two,true));
    CHECK(two.bookmarks.size()==1 && two.bookmarks.front().first=="C");
    CHECK(syncOne.exchange(settings,one,false));
    for (int i=0;i<127;++i) one.bookmarks.emplace_back("Mark"+std::to_string(i),alpha);
    two.bookmarks.emplace_back("Last",beta);
    CHECK(syncOne.exchange(settings,one,true) && !syncTwo.exchange(settings,two,true));
    CHECK(restored.read(settings) && restored.bookmarks==one.bookmarks && two.bookmarks.size()==2);
    two.bookmarks.clear();
    CHECK(syncTwo.exchange(settings,two,true) && two.bookmarks.size()==127);
    two.bookmarks.clear();
    CHECK(syncTwo.exchange(settings,two,true) && two.bookmarks.empty());
    // Různé panely a displeje se sloučí i při souběžné úpravě ve dvou procesech.
    CHECK(syncOne.exchange(settings,one,false));
    one.inspectorWidths[0]=310;
    two.inspectorWidths[1]=180;
    two.inspectorWidths[95]=640;
    CHECK(syncOne.exchange(settings,one,false) && syncTwo.exchange(settings,two,true));
    CHECK(restored.read(settings) && restored.inspectorWidths==two.inspectorWidths);
    CHECK(restored.inspectorWidths.size()==3 && restored.inspectorWidths.at(0)==310);
    one.inspectorWidths.clear();
    CHECK(syncOne.exchange(settings,one,false) && one.inspectorWidths.size()==2);
    CHECK(!one.inspectorWidths.count(0) && one.inspectorWidths.at(95)==640);
    restored.inspectorWidths[96]=200;
    CHECK(!restored.write(settings));
    restored.inspectorWidths={{0,179}};
    CHECK(!restored.write(settings));
    restored.inspectorWidths={{0,641}};
    CHECK(!restored.write(settings));
    CHECK(restored.read(settings) && restored.inspectorWidths==one.inspectorWidths);
    // Výchozí geometrie se zapíše až při potvrzení a přežije ukončení původní instance.
    const auto kept=two.recent;
    two.bookmarks=prefs.bookmarks;
    two.openDir=Preferences::absolutePath("open");
    CHECK(!syncTwo.exchange(settings,two,false,true) && !syncTwo.layoutReset);
    CHECK(syncTwo.exchange(settings,two,true,true) && syncTwo.layoutReset);
    CHECK(two.layout.count(2) && restored.read(settings) && restored.layout.empty());
    CHECK(restored.inspectorWidths.empty() && two.inspectorWidths.empty());
    CHECK(restored.recent==kept && restored.openDir==two.openDir && restored.bookmarks==two.bookmarks);
    two.width=999;
    two.layout[2]=leftWindow;
    CHECK(syncTwo.exchange(settings,two,true) && restored.read(settings));
    CHECK(restored.width==1280 && restored.height==800 && !restored.maximized && restored.layout.empty());
    Preferences local=restored;
    local.layout[3]=leftWindow;
    CHECK(local.write(settings));
    PreferenceSync syncLayout;
    syncLayout.base=local;
    local.layout.clear();
    local.layout[0]=initial;
    CHECK(syncLayout.exchange(settings,local,true) && restored.read(settings) && restored.layout==local.layout);
    // Staré nekrokované hodnoty zůstávají platné i po uložení jiného nastavení.
    for (int zoom=75;zoom<=150;++zoom) {
        int left=zoom,right=zoom;
        if (left>75) do { --left; } while (left%5);
        if (right<150) do { ++right; } while (right%5);
        CHECK(Preferences::adjacentZoom(zoom,false)==left);
        CHECK(Preferences::adjacentZoom(zoom,true)==right);
    }
    for (int zoom:{75,80,103,149,150}) {
        local.zoom=zoom;
        CHECK(local.write(settings) && restored.read(settings) && restored.zoom==zoom);
    }
    for (int zoom:{74,151}) {
        local.zoom=zoom;
        CHECK(!local.write(settings) && restored.read(settings) && restored.zoom==150);
    }
    CHECK(fs::remove(fs::u8path(settings)) && save_new_file(settings,{1}));
    CHECK(syncOne.exchange(settings,one,true) && fs::file_size(aside)==1 && restored.read(settings) && restored.recent==one.recent);
    CHECK(fs::remove(aside) && fs::remove(fs::u8path(settings)) && fs::remove(fs::u8path(settings+".lock")));
    tape::Bytes data{0,1,2};
    auto raw = tape::program(nullptr,"TEST",1,0,0,&data);
    CHECK(save_new_file(path.u8string(),raw));
    Transfer transfer;
    CHECK(transfer.start(path.u8string()) && !transfer.start(path.u8string()));
    CHECK(transfer.poll(true) && transfer.success && transfer.index && transfer.index->count==1);
    CHECK(transfer.index->entries[0].header==transfer.bytes.data() && transfer.done==2*raw.size());
    CHECK(transfer.start(path.u8string(),raw) && transfer.poll(true) && !transfer.success && !transfer.error.empty());
    auto copy=dir/"saved.mzf";
    std::atomic<bool> cancelWrite{true};
    CHECK(!save_new_file(copy.u8string(),raw,&cancelWrite) && !fs::exists(copy));
    CHECK(transfer.start(copy.u8string(),raw) && transfer.poll(true) && transfer.success);
    CHECK(transfer.done==2*raw.size() && fs::remove(copy));
    CHECK(transfer.start(copy.u8string()) && transfer.poll(true) && !transfer.success && !transfer.index);
    tape::Progress joining;
    auto multi=assemble({path.u8string(),path.u8string()},TAPE_MZF,joining);
    auto expected=raw;
    expected.insert(expected.end(),raw.begin(),raw.end());
    CHECK(multi.error.empty() && multi.data==expected);
    auto image=assemble({path.u8string(),path.u8string()},TAPE_TMZ,joining);
    CHECK(image.error.empty() && tape::validatePart(image.data,TAPE_TMZ)==2);
    {
        auto other=dir/"=Pokus.mzf",tmz=dir/"multi.tmz";
        auto different=raw;
        different[1]='Q';
        CHECK(save_new_file(other.u8string(),different) && save_new_file(tmz.u8string(),image.data));
        Batch group;
        group.paths={path.u8string(),tmz.u8string(),other.u8string(),copy.u8string()};
        group.scanCollection();
        CHECK(group.error.empty() && group.collection.files.size()==4 && !group.collection.files.back().error.empty());
        const auto &records=group.collection.rows;
        CHECK(records.size()>=5 && records.front().copies==3 && records.front().bodies==4);
        group.filterCollection("",1);
        CHECK(group.visible.size()==3);
        group.filterCollection("pOkUs",2);
        CHECK(group.visible.size()==1 && records[group.visible[0]].copies==1);
        auto report=group.collection.csv(group.visible,group.progress.cancel);
        std::string text(report.begin(),report.end());
        CHECK(text.find("'=Pokus.mzf")!=std::string::npos && text.find(dir.u8string())==std::string::npos);
        group.filterCollection("",3);
        CHECK(group.visible.size()==1 && records[group.visible[0]].index<0);
        group.filterCollection(records.front().body.c_str(),0);
        CHECK(group.visible.size()==4);
        group.filterCollection(("body:"+records.front().body).c_str(),0);
        CHECK(group.visible.size()==4);
        group.filterCollection(("mzf:"+records.front().program).c_str(),0);
        CHECK(group.visible.size()==3);
        group.filterCollection(("mzf:"+records.front().body).c_str(),0);
        CHECK(group.visible.empty());
        group.progress.cancel=true;
        group.scanCollection();
        CHECK(!group.error.empty() && group.collection.rows.empty() && group.visible.empty());
        CHECK(fs::remove(other) && fs::remove(tmz));
    }
    CHECK(assemble({path.u8string(),"missing-file.mzf"},TAPE_MZF,joining).data.empty());
    auto speedFile=dir/"speed.mzt";
    tape::Bytes speedData(128);
    uint16_t timing[]{231,234,119,118};
    tmz_mzt_build_cmtspeed(timing,speedData.data());
    speedData.insert(speedData.end(),raw.begin(),raw.end());
    CHECK(save_new_file(speedFile.u8string(),speedData));
    CHECK(!assemble({path.u8string(),speedFile.u8string()},TAPE_MZF,joining).error.empty());
    CHECK(assemble({path.u8string(),speedFile.u8string()},TAPE_TMZ,joining).error.empty());
    {
        ProgramImport front;
        tape::Index single(tape_document_open(raw.data(),(uint32_t)raw.size(),TAPE_MZF),tape_document_free);
        CHECK(single && single->count==1);
        front.capture(*single,0);
        auto linked=assemble({path.u8string(),speedFile.u8string()},TAPE_TMZ,joining,&front);
        CHECK(linked.error.empty() && front.origins.size()==2);
        CHECK(front.origins[0].offset==0 && front.origins[0].read(raw)==raw);
        CHECK(front.origins[1].offset==128 && front.origins[1].read(speedData)==raw);
        CHECK(!assemble({path.u8string(),"missing-file.mzf"},TAPE_TMZ,joining,&front).error.empty());
        CHECK(front.origins.empty());
        CHECK(assemble({speedFile.u8string()},TAPE_MZF,joining,&front).error.empty());
        front.capture(*single);
        CHECK(!assemble({speedFile.u8string()},TAPE_MZF,joining,&front).error.empty());
    }
    CHECK(fs::remove(speedFile));
    {
        // Snímek přežije zavření i změnu zdroje, CMTSPEED nikdy nevydá za program.
        speedData.insert(speedData.end(),raw.begin(),raw.end());
        speedData.insert(speedData.end(),raw.begin(),raw.end());
        tape::Index doc(tape_document_open(speedData.data(),(uint32_t)speedData.size(),TAPE_MZF),tape_document_free);
        CHECK(doc && doc->count==4);
        for (auto rows:std::vector<std::vector<unsigned>>{{},{1,0},{1,1},{4}}) {
            try { Batch bad(*doc,"a.mzt",rows); CHECK(false); }
            catch (const std::invalid_argument &) {}
        }
        ProgramImport put;
        put.capture(*doc);
        auto pair=assemble({path.u8string(),path.u8string()},TAPE_MZF,joining,&put);
        CHECK(pair.error.empty() && pair.data==expected && put.origins.size()==2);
        CHECK(put.origins.front().source && put.origins.front().source->digest==tape::fingerprint(raw));
        CHECK(put.origins.back().offset==0 && put.origins.back().source->path==path.u8string());
        CHECK(assemble({path.u8string()},TAPE_TMZ,joining,&put).error.empty() && put.origins.size()==1);
        CHECK(put.origins[0].read(raw)==raw);
        auto fast=raw;
        fast.insert(fast.end(),speedData.begin(),speedData.end());
        tape::Index tail(tape_document_open(fast.data(),(uint32_t)fast.size(),TAPE_MZF),tape_document_free);
        CHECK(tail && tail->count==5);
        put.capture(*tail,2);
        CHECK(!assemble({path.u8string()},TAPE_MZF,joining,&put).error.empty());
        put.capture(*tail,1);
        auto middle=assemble({path.u8string()},TAPE_MZF,joining,&put);
        CHECK(middle.error.empty() && put.boundary==1 && put.origins.size()==1);
        tape::Revision target;
        target.bytes=fast;
        target.doc.reset(tape_document_open(target.bytes.data(),(uint32_t)fast.size(),TAPE_MZF));
        CHECK(target.doc && target.doc->count==5);
        target.selected=4;
        CHECK(!target.insertAt(6,middle.data) && target.bytes==fast && target.selected==4);
        CHECK(target.insertAt(put.boundary,middle.data,put.origins));
        CHECK(target.selected==1 && target.doc->count==6 && target.origin(1).source);
        CHECK(target.doc->entries[2].speed && target.doc->entries[3].pulses[0]==231);
        CHECK(target.travel(false) && target.selected==4 && target.bytes==fast);
        CHECK(target.travel(true) && target.selected==1 && target.origin(1).source);
        put.capture(*tail);
        CHECK(put.pulses.front()==231);
        CHECK(!assemble({path.u8string()},TAPE_MZF,joining,&put).error.empty() && put.origins.empty());
        CHECK(assemble({path.u8string()},TAPE_TMZ,joining,&put).error.empty() && put.origins.size()==1);
        CHECK(put.origins[0].read(raw)==raw);
        Batch chosen(*doc,"selection.mzt",{0,1,3});
        doc.reset();
        speedData.assign(speedData.size(),0);
        chosen.folder=dir.u8string();
        CHECK(!chosen.savePlan((dir/"selection.tmzbatch").u8string()));
        chosen.prepare();
        CHECK(chosen.items.size()==3 && !chosen.items[0].error.empty() && !chosen.items[0].size);
        CHECK(chosen.items[1].name=="selection-2.mzf" && chosen.items[2].name=="selection-4.mzf");
        chosen.publish();
        for (unsigned i:{1u,2u}) {
            CHECK(chosen.items[i].saved);
            auto out=dir/chosen.items[i].name;
            std::ifstream read(out,std::ios::binary);
            tape::Bytes bytes(std::istreambuf_iterator<char>(read),{});
            CHECK(bytes==raw);
            read.close();
            CHECK(fs::remove(out));
        }
    }
    joining.cancel=true;
    CHECK(assemble({path.u8string()},TAPE_TMZ,joining).data.empty());
    joining.cancel=false;
    {
        Batch task;
        task.folder=dir.u8string();
        task.paths={path.u8string(),path.u8string(),path.u8string()};
        task.setFormat(0);
        SDL_strlcpy(task.pattern,"{index}-{side}-{stem}",sizeof task.pattern);
        task.sides={'A','B'};
        task.swapInputs(1,2);
        task.swapInputs(3,0);
        CHECK(task.side(0)=='A' && task.side(1)=='-' && task.side(2)=='B' && task.side(3)=='-');
        auto plan=dir/"sides.tmzbatch";
        CHECK(task.savePlan(plan.u8string()));
        Batch loaded;
        CHECK(loaded.loadPlan(plan.u8string()) && loaded.sides==task.sides && loaded.paths==task.paths);
        std::ifstream saved(plan,std::ios::binary);
        std::string text(std::istreambuf_iterator<char>(saved),{});
        saved.close();
        CHECK(text.find("TapeMZ-Batch 4\n")==0 && fs::remove(plan));
        auto where=text.find("\" A\n");
        CHECK(where!=std::string::npos);
        for (auto value:{"X","AB","/",""}) {
            auto broken=text;
            broken.replace(where+2,1,value);
            CHECK(save_new_file(plan.u8string(),tape::Bytes(broken.begin(),broken.end())));
            CHECK(!loaded.loadPlan(plan.u8string()) && loaded.paths==task.paths && loaded.sides==task.sides);
            CHECK(fs::remove(plan));
        }
        loaded.prepare();
        CHECK(loaded.items.size()==3 && loaded.items[0].name=="1-A-Páska.tmz" && loaded.items[0].size);
        CHECK(!loaded.items[1].size && !loaded.items[1].error.empty());
        CHECK(loaded.items[2].name=="3-B-Páska.tmz" && loaded.items[2].size);
        loaded.publish();
        for (unsigned i:{0u,2u}) {
            CHECK(loaded.items[i].saved && fs::remove(dir/fs::u8path(loaded.items[i].name)));
        }
        CHECK(loaded.items[0].input==0 && loaded.items[1].input==1 && loaded.items[2].input==2);
        loaded.retryFailedInputs();
        CHECK(loaded.items.empty() && loaded.paths.size()==1 && loaded.paths.front()==path.u8string() && loaded.side(0)=='-');
        task.eraseInput(1);
        CHECK(task.paths.size()==2 && task.side(1)=='B');
        task.eraseInput(5);
        task.swapInputs(0,1);
        CHECK(task.side(0)=='B' && task.side(1)=='A');
        task.sides[1]='/';
        CHECK(!task.savePlan(plan.u8string()) && !fs::exists(plan));
    }
    {
        Batch names;
        names.folder=dir.u8string();
        names.options.target=tape::Target::Tmz;
        const auto sub=dir/"unicode";
        CHECK(fs::create_directory(sub));
        const auto upper=dir/fs::u8path("ÄČ.mzf"),lower=sub/fs::u8path("äč.mzf");
        CHECK(save_new_file(upper.u8string(),raw) && save_new_file(lower.u8string(),raw));
        names.paths={upper.u8string(),lower.u8string()};
        SDL_strlcpy(names.pattern,"{stem}",sizeof names.pattern);
        names.prepare();
        CHECK(names.items.size()==2 && names.items[0].name=="ÄČ.tmz" && names.items[1].name=="äč-2.tmz");
        CHECK(!names.items[0].renamed && names.items[1].renamed);
        names.publish();
        for (auto &item:names.items) CHECK(item.saved && fs::remove(dir/fs::u8path(item.name)));
        for (const char *base:{"CON","Nul.foo","Lpt1","COM²","AuX .old"}) {
            SDL_strlcpy(names.pattern,base,sizeof names.pattern);
            names.prepare();
            CHECK(names.items.size()==2 && names.items[0].renamed && names.items[1].renamed);
            CHECK(names.items[0].name=="_"+std::string(base)+".tmz");
            CHECK(names.items[1].name=="_"+std::string(base)+"-2.tmz");
            names.publish();
            for (auto &item:names.items) CHECK(item.saved && fs::remove(dir/fs::u8path(item.name)));
        }
        CHECK(fs::remove(upper) && fs::remove(lower) && fs::remove(sub));
    }
    Batch batch;
    batch.folder = dir.u8string();
    batch.paths = {path.u8string(),path.u8string(),(dir/"missing.mzf").u8string()};
    batch.options.target = tape::Target::Tmz;
    SDL_strlcpy(batch.pattern,"../{stem}",sizeof batch.pattern);
    batch.prepare();
    CHECK(batch.items.size() == 3 && !batch.items[0].size);
    SDL_strlcpy(batch.pattern,"{stem}",sizeof batch.pattern);
    batch.prepare();
    if (!batch.error.empty()) std::fprintf(stderr,"%s\n",batch.error.c_str());
    CHECK(batch.items.size() == 3 && batch.items[0].size && batch.items[1].size && !batch.items[2].error.empty());
    CHECK(batch.items[0].detected==TAPE_MZF && !batch.items[0].profile.empty());
    CHECK(!batch.items[0].renamed && batch.items[1].renamed && batch.items[2].detected==TAPE_RAW);
    auto first = dir/fs::u8path(batch.items[0].name);
    auto second = dir/fs::u8path(batch.items[1].name);
    CHECK(first != second && !fs::exists(first) && !fs::exists(second));
    CHECK(save_new_file(second.u8string(),data));
    CHECK(fs::remove(path));
    batch.publish();
    CHECK(batch.items[0].saved && !batch.items[1].saved && !batch.items[1].error.empty());
    CHECK(fs::file_size(second) == 3 && fs::remove(second));
    batch.publish();
    CHECK(batch.items[1].saved && batch.items[1].error.empty() && batch.items[0].error.empty());
    std::ifstream in(first,std::ios::binary);
    tape::Bytes result(std::istreambuf_iterator<char>(in),{});
    in.close();
    tape::Index index(tape_document_open(raw.data(),(uint32_t)raw.size(),TAPE_MZF),tape_document_free);
    tape::Progress progress;
    CHECK(index && tape::convert(*index,raw,batch.options,progress).data == result);
    batch.paths = {first.u8string()};
    batch.extract = true;
    SDL_strlcpy(batch.pattern,"program-{index}",sizeof batch.pattern);
    batch.prepare();
    CHECK(batch.items.size() == 1 && batch.items.front().size == raw.size());
    CHECK(batch.items[0].name == "program-1-1.mzf");
    batch.progress.cancel = true;
    batch.publish();
    CHECK(!batch.items.front().saved && !batch.error.empty());
    batch.progress.cancel = false;
    batch.publish();
    CHECK(batch.items.front().saved);
    auto extracted = dir/fs::u8path(batch.items.front().name);
    std::ifstream source(extracted,std::ios::binary);
    CHECK(tape::Bytes(std::istreambuf_iterator<char>(source),{}) == raw);
    source.close();
    auto end = raw;
    end[20] = 0;
    end[21] = 0x12;
    end[18] = 2;
    end[19] = 0x12;
    CHECK(save_new_file(path.u8string(),end));
    batch.paths = {path.u8string()};
    batch.prepare();
    CHECK(batch.items.size() == 1 && !batch.items[0].error.empty());
    batch.normalizeEnd = true;
    batch.prepare();
    CHECK(batch.items.size() == 1 && batch.items[0].size == raw.size() && !batch.items[0].warning.empty());
    batch.publish();
    CHECK(batch.items[0].saved);
    auto adjusted = dir/fs::u8path(batch.items[0].name);
    std::ifstream corrected(adjusted,std::ios::binary);
    raw[21] = 0x12;
    CHECK(tape::Bytes(std::istreambuf_iterator<char>(corrected),{}) == raw);
    corrected.close();
    std::ifstream unmodified(path,std::ios::binary);
    CHECK(tape::Bytes(std::istreambuf_iterator<char>(unmodified),{}) == end);
    unmodified.close();
    CHECK(fs::remove(path) && fs::remove(adjusted));
    auto menu=dir/"select.tzx";
    tape::Bytes selectTape{'Z','X','T','a','p','e','!',0x1a,1,20,
        0x28,9,0,2,1,0,1,'A',2,0,1,'B',0x20,100,0,0x20,200,0};
    CHECK(save_new_file(menu.u8string(),selectTape));
    std::vector<tape::Slice> combined;
    auto combo=assemble({menu.u8string(),first.u8string()},TAPE_TMZ,joining,nullptr,&combined);
    CHECK(combo.error.empty() && tape::validatePart(combo.data,TAPE_TMZ)==4);
    CHECK(combined.size()==4 && combined[0].valid() && combined[3].valid());
    CHECK(combined[0].source->path==menu.u8string() && combined[3].source->path==first.u8string());
    CHECK(combined[0].offset==10 && combined[1].offset==22 && combined[2].offset==25);
    CHECK(combined[2].read(selectTape)==tape::Bytes(selectTape.begin()+25,selectTape.end()));
    CHECK(!assemble({menu.u8string(),"missing-file.mzf"},TAPE_TMZ,joining,nullptr,&combined).error.empty());
    CHECK(combined.empty());
    CHECK(!assemble({menu.u8string()},TAPE_MZF,joining).error.empty());
    Batch job;
    job.setFormat(5);
    job.folder=dir.u8string();
    job.paths={menu.u8string()};
    job.prepare();
    CHECK(job.routes.size()==1 && job.items.size()==1 && !job.items[0].error.empty());
    auto &route=job.routes.begin()->second;
    CHECK(route.menus.size()==1 && route.menus[0].size()==2);
    route.choices[0]=1;
    job.prepare();
    CHECK(job.items.size()==1 && job.items[0].size==8820+44 && !job.items[0].warning.empty());
    job.publish();
    CHECK(job.items[0].saved);
    job.options.verifyAudio=true;
    job.resume=true;
    job.prepare();
    CHECK(job.items.size()==1 && job.items[0].saved && job.items[0].name=="select.wav");
    job.options.machine=3;
    job.options.numerator=5;
    job.options.denominator=3;
    job.options.pulses[3]=322;
    auto plan=dir/"test.tmzbatch";
    auto bad=dir/"bad.tmzbatch";
    CHECK(job.savePlan(plan.u8string()) && !job.savePlan(plan.u8string()));
    Batch resumed;
    resumed.sides={'B'};
    CHECK(resumed.loadPlan(plan.u8string()) && resumed.sides.empty());
    CHECK(resumed.paths==job.paths && resumed.folder==job.folder && resumed.resume);
    CHECK(resumed.options.verifyAudio && resumed.options.target==tape::Target::Wav && resumed.items.empty());
    CHECK(resumed.options.machine==3 && resumed.options.numerator==5 &&
          resumed.options.denominator==3 && resumed.options.pulses[3]==322);
    resumed.prepare();
    CHECK(resumed.items.size()==1 && resumed.items[0].saved && resumed.items[0].size==8820+44);
    std::ifstream savedPlan(plan,std::ios::binary);
    tape::Bytes broken(std::istreambuf_iterator<char>(savedPlan),{});
    savedPlan.close();
    {
        Batch detector;
        detector.setFormat(7);
        detector.paths={"recording.wav","recording2.flac"};
        detector.sides={'B'};
        detector.folder=dir.u8string();
        auto &o=detector.options;
        o.dc=o.normalize=o.highpass=false;
        o.schmitt=o.recoverHeader=o.recoverBody=o.recoverBsd=true;
        o.invert=o.exact=o.keepUnknown=true;
        o.threshold=.25001234f;
        o.tolerance=.10987654f;
        o.channel=1;
        CHECK(detector.savePlan(bad.u8string()));
        Batch loaded;
        CHECK(loaded.loadPlan(bad.u8string()) && loaded.side(0)=='B' && loaded.side(1)=='-');
        const auto &r=loaded.options;
        CHECK(r.target==tape::Target::Decode && r.channel==1 && r.invert && r.keepUnknown);
        CHECK(!r.dc && !r.normalize && !r.highpass && r.schmitt && r.recoverHeader && r.recoverBody && r.recoverBsd);
        CHECK(r.exact && r.threshold==o.threshold && r.tolerance==o.tolerance);
        std::ifstream inPlan(bad,std::ios::binary);
        std::string text(std::istreambuf_iterator<char>(inPlan),{});
        inPlan.close();
        CHECK(text.find("TapeMZ-Batch 5\n")==0 && fs::remove(bad));
        auto at=text.find("\n0 0 0 1 0.");
        CHECK(at!=std::string::npos);
        text.replace(at+9,1,"3");
        CHECK(save_new_file(bad.u8string(),tape::Bytes(text.begin(),text.end())));
        CHECK(!loaded.loadPlan(bad.u8string()) && loaded.options.threshold==o.threshold && fs::remove(bad));
        o.tolerance=.46f;
        CHECK(!detector.savePlan(bad.u8string()) && !fs::exists(bad));
        CHECK(loaded.loadPlan(plan.u8string()) && !loaded.options.schmitt && !loaded.options.recoverBody);
        CHECK(loaded.options.dc && loaded.options.highpass && loaded.options.normalize && loaded.options.threshold==.1f);
    }
    auto legacy=dir/"legacy.tmzbatch";
    std::string v1="TapeMZ-Batch 1\n5 0 1 0 44100 0 0 0 1 1000 0\n\"UNICMT\"\n\"{stem}\"\n\"dir\"\n1\n\"a.mzf\"\nEND\n";
    CHECK(save_new_file(legacy.u8string(),tape::Bytes(v1.begin(),v1.end())));
    Batch old;
    CHECK(old.loadPlan(legacy.u8string()) && old.resume && !old.options.verifyAudio);
    CHECK(old.paths.size()==1 && old.paths[0]=="a.mzf" && fs::remove(legacy));
    auto v2=v1;
    v2.replace(v2.find("Batch 1"),7,"Batch 2");
    v2.insert(v2.find("\n\"UNICMT")," 1");
    CHECK(save_new_file(legacy.u8string(),tape::Bytes(v2.begin(),v2.end())));
    CHECK(old.loadPlan(legacy.u8string()) && old.options.verifyAudio && old.options.machine==-1);
    CHECK(fs::remove(legacy));
    broken.push_back('X');
    CHECK(save_new_file(bad.u8string(),broken));
    resumed.items.clear();
    CHECK(!resumed.loadPlan(bad.u8string()) && resumed.paths==job.paths && resumed.resume);
    CHECK(fs::remove(plan) && fs::remove(bad));
    job.routes.begin()->second.choices[0]=0;
    job.prepare();
    CHECK(!job.items[0].saved && job.items[0].name=="select-2.wav");
    CHECK(fs::remove(menu));
    selectTape[17]='C';
    CHECK(save_new_file(menu.u8string(),selectTape));
    job.prepare();
    CHECK(!job.items[0].size && job.routes.begin()->second.choices.empty());
    CHECK(fs::remove(menu) && fs::remove(dir/"select.wav"));
    CHECK(fs::remove(first) && fs::remove(second) && fs::remove(extracted) && fs::remove(dir));
    return 0;
}

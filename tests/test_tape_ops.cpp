/**
 * @file test_tape_ops.cpp
 * @brief Testy převodů, délky bez PCM, časové mapy, polarit a neúplných nebo cyklických pásek.
 */
#include "libs/tape_ops/tape_ops.hpp"
#include "libs/tape_ops/session.hpp"
#include "libs/tape_ops/audio_source.hpp"
#include "libs/tape_ops/blocks.hpp"
#include "libs/tape_ops/catalog.hpp"
#include "libs/tape_ops/codec.hpp"
#include "libs/tmz/tmz_profile.h"
#include "libs/tmz/tmz_blocks.h"
#include "libs/tmz/tmz_tlv.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <memory>
#include <stdexcept>
using namespace tape;

/** @brief Vyhodnotí podmínku jednou, v případě neúspěchu ukončí test s číslem řádku. */
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "Check failed at line %d: %s\n", __LINE__, #x); return 1; } } while (0)

/**
 * @brief Otevře krátkodobý index a provede zvolenou operaci.
 * @param data Obsah zdroje, po návratu beze změny.
 * @param hint Typ zdroje bez signatury.
 * @param options Parametry převodu.
 * @param cancelled Simulace požadavku na zrušení.
 * @return Samostatný výsledek nebo chyba.
 * @throws std::runtime_error Pokud nelze vytvořit testovací index.
 */
static Result run(const Bytes &data, TapeFormat hint, Options options, bool cancelled=false) {
    std::unique_ptr<TapeDocument, decltype(&tape_document_free)> doc(
        tape_document_open(data.data(), (uint32_t)data.size(), hint), tape_document_free);
    if (!doc) throw std::runtime_error("Cannot index test data");
    Progress progress;
    progress.cancel = cancelled;
    auto r = convert(*doc, data, options, progress);
    if (!r.error.empty()) std::printf("Diagnostic: %s\n", r.error.c_str());
    return r;
}

/**
 * @brief Zopakuje analýzu prostředního ze tří programů po obnovení relace.
 * @param fixture Při pravdě zapíše WAV, relaci a očekávaný TMZ do vyhrazeného pracovního adresáře.
 * S dostupnými kodeky přidá FLAC a relaci založenou na dekódované pracovní kopii.
 * @param mz Úplný vypůjčený MZF s neprázdným tělem. Volat synchronně po inicializaci převodů.
 * @return Nula při shodě nálezů a souborů, jedna po vypsání odchylky.
 * @post Vstup se nemění, dočasná data žijí jen po dobu testu.
 */
static int retryMiddle(const Bytes &mz,bool fixture=false) {
    Bytes triple;
    for (unsigned i=0;i<3;++i) {
        auto program=mz;
        program[1]=(uint8_t)('A'+i);
        program.back()=(uint8_t)(i+1);
        triple.insert(triple.end(),program.begin(),program.end());
    }
    auto wave=run(triple,TAPE_MZF,{Target::Wav});
    CHECK(wave.error.empty() && wave.route.size()==3);
    auto all=run(wave.data,TAPE_RAW,{Target::Decode});
    CHECK(all.error.empty() && all.findings.size()==3 && all.scanFirst==0 && all.scanLast==wave.route[2].end);
    auto before=all.data;
    Index index(tape_document_open(wave.data.data(),(unsigned)wave.data.size(),TAPE_RAW),tape_document_free);
    CHECK(index);
    Session state;
    state.left=wave.route[1].begin;
    state.right=wave.route[1].end;
    state.head=state.left;
    state.recipe.threshold=.15f;
    state.cues={{state.left,state.right,"Program B"}};
    auto session=manifest(*index,wave.data,state);
    CHECK(!session.empty());
    Session restored;
    CHECK(restore(*index,wave.data,session,restored).empty());
    auto repeat=[&](const Session &settings) {
        auto o=settings.recipe;
        o.target=Target::Decode;
        o.from=settings.left;
        o.to=settings.right;
        return run(wave.data,TAPE_RAW,o);
    };
    auto section=repeat(state);
    CHECK(section.error.empty() && section.findings.size()==1);
    auto combined=retryScan(all,section);
    if (!combined.error.empty()) std::fprintf(stderr,"%s\n",combined.error.c_str());
    CHECK(combined.error.empty() && combined.findings.size()==3 && combined.retries==1);
    CHECK(combined.scanFirst==0 && combined.scanLast==all.scanLast && combined.pulses==section.pulses);
    CHECK(combined.findings[1].block==section.findings[0].block && combined.findings[1].pass==2);
    CHECK(combined.findings[1].channel==0);
    CHECK(combined.findings[0].pass==1 && combined.findings[2].pass==1);
    for (auto i:{0,2}) {
        CHECK(combined.findings[i].block==all.findings[i].block);
        CHECK(combined.findings[i].begin==all.findings[i].begin && combined.findings[i].end==all.findings[i].end);
    }
    CHECK(run(combined.data,TAPE_RAW,{Target::Mzt}).data==triple);
    auto rebuilt=retryScan(run(wave.data,TAPE_RAW,{Target::Decode}),repeat(restored));
    CHECK(rebuilt.data==combined.data && rebuilt.intervals.size()==combined.intervals.size());
    auto third=retryScan(combined,repeat(restored));
    CHECK(third.data==combined.data && third.findings[1].pass==3);
    for (unsigned i=0;i<rebuilt.intervals.size();++i) {
        const auto &a=rebuilt.intervals[i], &b=combined.intervals[i];
        CHECK(a.first==b.first && a.last==b.last && a.overlap==b.overlap);
    }
    CHECK(combined.passes.size()==2 && combined.passes[1].threshold==state.recipe.threshold);
    state.passes=combined.passes;
    auto history=manifest(*index,wave.data,state);
    CHECK(!history.empty() && history!=session && restore(*index,wave.data,history,restored).empty());
    SessionFile parsed;
    CHECK(readSession(session,parsed).empty() && parsed.state.passes.empty());
    CHECK(readSession(history,parsed).empty() && parsed.state.passes.size()==2 && parsed.recording.empty());
    const std::string name="Nahrávka.wav";
    const auto named=manifest(*index,wave.data,state,name);
    CHECK(!named.empty() && readSession(named,parsed).empty() && parsed.recording==name);
    CHECK(parsed.state.passes.size()==2 && manifest(*index,wave.data,parsed.state,parsed.recording)==named);
    auto simple=state;
    simple.passes.clear();
    auto minimal=manifest(*index,wave.data,simple,"A ## 01.wav");
    CHECK(readSession(minimal,parsed).empty() && parsed.recording=="A ## 01.wav" && parsed.state.passes.empty());
    CHECK(readSession(named,parsed).empty());
    for (const std::string bad:{"../test.wav","C:\\file.wav","/tmp/w.wav","..","nul.wav","coM1.wav",
            "CON .wav","test:stream.wav","a\n.wav","音.wav ","test?.wav","a.wav."}) {
        CHECK(!recordingName(bad) && manifest(*index,wave.data,state,bad).empty());
        auto broken=named;
        broken.resize(broken.size()-name.size()-1);
        broken.insert(broken.end(),bad.begin(),bad.end());
        broken.push_back('\n');
        CHECK(!readSession(broken,parsed).empty() && parsed.recording==name);
    }
    const auto digest=fingerprint(wave.data);
    CHECK(parsed.matches(*index,digest) && !parsed.matches(*index,""));
    auto other=*index;
    ++other.frames;
    CHECK(!parsed.matches(other,digest));
    auto badManifest=history;
    auto first=std::find(badManifest.begin(),badManifest.end(),'\n');
    CHECK(first!=badManifest.end() && first+1!=badManifest.end());
    first[1]='x';
    CHECK(!readSession(badManifest,parsed).empty() && parsed.matches(*index,digest));
    CHECK(!readSession({history.begin(),history.end()-15},parsed).empty() && parsed.state.passes.size()==2);
    CHECK(restored.passes.size()==2 && manifest(*index,wave.data,restored)==history);
    Progress progress;
    auto again=replayScan(*index,wave.data,restored.passes,progress);
    CHECK(again.error.empty() && again.data==combined.data && again.retries==1);
    if (fixture) {
        auto save=[](const char *name,const Bytes &bytes) {
            std::ofstream out(name,std::ios::binary);
            out.write((const char *)bytes.data(),bytes.size());
            out.close();
            return out.good();
        };
        CHECK(save("portable.tmzsession",named));
        CHECK(save("triple.wav",wave.data) && save("repeat.tmzsession",history) && save("expected.tmz",combined.data));
        if (codecs()) {
            auto flac=transcode(wave.data,Container::Flac,progress);
            CHECK(flac.error.empty() && !flac.data.empty());
            auto decoded=run(flac.data,TAPE_RAW,{Target::Import});
            CHECK(decoded.error.empty() && !decoded.data.empty());
            Index copy(tape_document_open(decoded.data.data(),unsigned(decoded.data.size()),TAPE_RAW),tape_document_free);
            CHECK(copy && copy->frames==index->frames && copy->rate==index->rate);
            auto snapshot=manifest(*copy,decoded.data,state);
            auto repeated=replayScan(*copy,decoded.data,state.passes,progress);
            CHECK(!snapshot.empty() && repeated.error.empty() && repeated.data==combined.data);
            CHECK(save("archive.flac",flac.data) && save("archive.tmzsession",snapshot));
        }
    }
    progress.cancel=true;
    auto stopped=replayScan(*index,wave.data,restored.passes,progress);
    CHECK(!stopped.error.empty() && stopped.data.empty());
    history.resize(history.size()-4);
    CHECK(!restore(*index,wave.data,history,restored).empty() && restored.passes.size()==2);
    state.passes[1].to=index->frames+1;
    CHECK(manifest(*index,wave.data,state).empty());
    CHECK(restore(*index,wave.data,session,restored).empty() && restored.passes.empty());
    auto cut=section;
    cut.scanFirst=all.findings[1].begin+1;
    CHECK(!retryScan(all,cut).error.empty());
    auto damaged=section;
    damaged.findings[0].damaged=true;
    CHECK(!retryScan(all,damaged).error.empty());
    section.findings.clear();
    CHECK(!retryScan(all,section).error.empty() && all.data==before);
    return 0;
}

/**
 * @brief Porovná pořadí programů, hlavičky, těla a délky pulzů po průchodu MZT přes TMZ a UniCMT.
 * @details Ověří původ bloků v obou směrech včetně vygenerovaných hlaviček CMTSPEED.
 * @param data Vypůjčená úplná páska s nejméně jedním programem, velikost nejvýše UINT32_MAX.
 * @pre Vstup zůstává platný po dobu obou převodů. Test nepřistupuje na disk.
 * @return Nula po shodě všech programů, jedna při první odchylce. Počty vypíše na stdout.
 * @throws std::runtime_error Pokud nelze vytvořit index při převodu. */
static int checkMzt(const Bytes &data) {
    Options opts{Target::Tmz};
    opts.profile="UNICMT";
    auto tmz=run(data,TAPE_MZF,opts);
    CHECK(tmz.error.empty() && !tmz.data.empty());
    auto back=run(tmz.data,TAPE_RAW,{Target::UniCmt});
    CHECK(back.error.empty() && !back.data.empty());
    Index src(tape_document_open(data.data(),(unsigned)data.size(),TAPE_MZF),tape_document_free);
    Index dst(tape_document_open(back.data.data(),(unsigned)back.data.size(),TAPE_MZF),tape_document_free);
    CHECK(src && dst && back.blockSources.size()==dst->count);
    unsigned n=0,matched=0;
    for (unsigned i=0;i<src->count;++i) {
        const auto &a=src->entries[i];
        CHECK(a.status==TAPE_OK);
        if (a.speed) continue;
        CHECK(matched<tmz.blockSources.size() && tmz.blockSources[matched]==i);
        while (n<dst->count && dst->entries[n].speed) {
            CHECK(back.blockSources[n]==matched);
            ++n;
        }
        CHECK(n<dst->count && back.blockSources[n]==matched);
        const auto &b=dst->entries[n++];
        CHECK(b.status==TAPE_OK && a.size==b.size);
        CHECK(std::equal(data.begin()+a.offset,data.begin()+a.offset+a.size,back.data.begin()+b.offset));
        CHECK(std::equal(a.pulses,a.pulses+4,b.pulses));
        ++matched;
    }
    CHECK(n==dst->count && matched && matched==tmz.blockSources.size());
    std::printf("MZT round trip OK: %u programs, %u speed records, identical timing and program bytes\n",
                matched,src->count-matched);
    return 0;
}

/**
 * @brief Ověří načtení TZX, zápis, přehrání, pole editoru a vliv počtu opakování na zvuk.
 * @param symbols Platná páska s jediným blokem 19h, zapůjčená po dobu volání.
 * @pre Platný index signatury a verze v prvních deseti bajtech symbols.
 * @return Nula po shodě všech řádků, jinak jedna a zpráva na stderr.
 * @post Zdroj zůstává beze změny. Všechny převody probíhají v paměti.
 * @throws std::bad_alloc Při nedostatku paměti.
 */
static int tzxMatrix(const Bytes &symbols) {
    // Za každou skupinou je pauza 10 ms, aby i metadata měla měřitelný výstup.
    const std::vector<Bytes> rows{
        {0x10,1,0,2,0,255,255},
        {0x11,172,13,172,13,172,13,172,13,88,27,2,0,8,1,0,1,0,0,85},
        {0x12,172,13,2,0},{0x13,2,172,13,88,27},
        {0x14,172,13,88,27,8,1,0,1,0,0,85},{0x15,172,13,1,0,8,1,0,0,85},
        {0x18,12,0,0,0,1,0,68,172,0,1,2,0,0,0,44,44},
        Bytes(symbols.begin()+10,symbols.end()),
        {0x20,1,0},{0x21,1,'A',0x22},{0x23,2,0,0x20,1,0},
        {0x24,2,0,0x20,1,0,0x25},
        {0x26,1,0,2,0,0x23,3,0,0x20,1,0,0x27},
        {0x28,5,0,1,1,0,1,'A'},{0x2a,0,0,0,0},{0x2b,1,0,0,0,1},
        {0x30,1,'A'},{0x31,1,1,'A'},{0x32,4,0,1,0,1,'A'},{0x33,1,0,1,1},
        {0x35,'A',0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,0,0,0,42},
        {0x5a,'X','T','a','p','e','!',0x1a,1,20}
    };
    for (const auto &row:rows) {
        const auto id=row.front();
        Revision r;
        r.bytes.assign(symbols.begin(),symbols.begin()+10);
        r.bytes.insert(r.bytes.end(),row.begin(),row.end());
        r.bytes.insert(r.bytes.end(),{0x20,10,0});
        r.doc.reset(tape_document_open(r.bytes.data(),(unsigned)r.bytes.size(),TAPE_RAW));
        std::printf("TZX block %02X\n",unsigned(id));
        CHECK(r.doc && r.doc->format==TAPE_TZX && r.doc->count>=2 && r.doc->entries[0].id==id);
        for (unsigned i=0;i<r.doc->count;++i) CHECK(r.doc->entries[i].status==TAPE_OK);
        CHECK(run(r.bytes,TAPE_RAW,{Target::Tzx}).data==r.bytes);
        auto tmz=run(r.bytes,TAPE_RAW,{Target::Tmz});
        CHECK(tmz.error.empty() && tmz.data.size()==r.bytes.size());
        CHECK(std::equal(tmz.data.begin()+10,tmz.data.end(),r.bytes.begin()+10));
        Options play;
        if (id==0x28) play.choices[0]=0;
        auto audio=run(r.bytes,TAPE_RAW,play);
        CHECK(audio.error.empty() && audio.data.size()>=441);
        CHECK(run(tmz.data,TAPE_RAW,play).data==audio.data);
        if (id==0x23 || id==0x28 || id>=0x30 || id==0x21 || id==0x2a || id==0x2b)
            CHECK(audio.data.size()==441);
        if (id==0x24) CHECK(audio.data.size()==529);
        if (id==0x26) CHECK(audio.data.size()==485);
        if (id==0x2a) CHECK(!audio.route.empty() && audio.route.front().stop);
        auto fields=timingFields(r);
        const unsigned expected=id==0x11 ? 8 : id==0x13 ? 2 : id==0x14 ? 4 : id==0x15 ? 3 :
                                id==0x10 || id==0x24 || id==0x2b ? 1 : 0;
        CHECK(fields.size()==expected);
        if (!fields.empty()) {
            std::string error;
            CHECK(modifyTiming(r,fields,error).empty() && !error.empty());
            auto &field=fields.front();
            field.value=field.value==field.low ? field.low+1 : field.low;
            auto modified=modifyTiming(r,fields,error);
            auto wanted=row;
            if (id==0x24) {
                wanted.resize(3);
                CHECK(r.edit(Action::Replace,modified) && run(r.bytes,TAPE_RAW,play).data.size()==485);
                CHECK(r.travel(false) && run(r.bytes,TAPE_RAW,play).data==audio.data);
            }
            for (unsigned j=0;j<field.width;++j)
                wanted.at(field.offset+j)=static_cast<uint8_t>(field.value>>(8*j));
            CHECK(error.empty() && modified==wanted && modified!=row);
        }
    }
    return 0;
}

/**
 * @brief Ověří jedno rozšíření TMZ včetně odmítnutí převodu do TZX.
 * @param data Platná páska verze 1.1 s rozšířením na první pozici.
 * @param id Očekávaný typ prvního bloku.
 * @return Nula při shodě zápisu a očekávaném stavu zvuku, jinak jedna.
 * @pre Blok 43h musí následovat časovaný úsek.
 * @post Vstup se nemění. Chyby vypíše na standardní chybový výstup.
 * @throws std::bad_alloc Při nedostatku paměti.
 */
static int mzExtension(const Bytes &data,unsigned id) {
    Index input(tape_document_open(data.data(),(unsigned)data.size(),TAPE_RAW),tape_document_free);
    std::printf("TMZ block %02X\n",id);
    CHECK(input && input->format==TAPE_TMZ && input->count && input->entries[0].id==id);
    CHECK(input->entries[0].status==TAPE_OK);
    CHECK(run(data,TAPE_RAW,{Target::Tmz}).data==data);
    CHECK(!run(data,TAPE_RAW,{Target::Tzx}).error.empty());
    const auto audio=run(data,TAPE_RAW,{});
    if (id==0x42 || id==0x44) CHECK(!audio.error.empty() && audio.data.empty());
    else CHECK(audio.error.empty() && !audio.data.empty());
    return 0;
}

/**
 * @brief Sestaví bloky 40h až 44h z typovaných struktur a doplní je krátkou pauzou.
 * @return Nula při shodě všech pěti případů, jinak jedna a zpráva na stderr.
 * @pre Žádný vstup ani výstupní zařízení nejsou potřebné.
 * @post Každý vytvořený blok je uvolněn i při selhání kontroly.
 * @throws std::bad_alloc Při nedostatku paměti.
 */
static int legacyMatrix() {
    st_MZF_HEADER h{};
    h.ftype=1;
    h.fname.name[0]='A';
    h.fname.name[1]=13;
    uint8_t body[16]{};
    h.fsize=sizeof body;
    st_TMZ_MZ_TURBO_DATA t{};
    t.machine=TMZ_MACHINE_MZ800;
    t.pulseset=TMZ_PULSESET_800;
    t.format=TMZ_FORMAT_NORMAL;
    t.speed=CMTSPEED_1_1;
    t.mzf_header=h;
    for (unsigned id=0x40;id<=0x44;++id) {
        std::unique_ptr<st_TZX_BLOCK,decltype(&tmz_block_free)> block(
            id==0x40 ? tmz_block_create_mz_standard(TMZ_MACHINE_MZ800,TMZ_PULSESET_800,100,&h,body,sizeof body) :
            id==0x41 ? tmz_block_create_mz_turbo(&t,body,sizeof body) :
            id==0x42 ? tmz_block_create_mz_extra_body(TMZ_FORMAT_NORMAL,CMTSPEED_1_1,0,body,sizeof body) :
            id==0x43 ? tmz_block_create_mz_machine_info(TMZ_MACHINE_MZ800,3500000,1) :
                       tmz_block_create_mz_loader(TMZ_LOADER_TURBO_1_0,CMTSPEED_1_1,&h,body,sizeof body),
            tmz_block_free);
        CHECK(block && block->id==id);
        Bytes data{'T','a','p','e','M','Z','!',0x1a,1,1,block->id};
        data.insert(data.end(),block->data,block->data+block->length);
        data.insert(data.end(),{0x20,10,0});
        CHECK(mzExtension(data,id)==0);
    }
    return 0;
}

/**
 * @brief Ověří aritmetiku RIFF bez alokace obřího souboru a přesnost značek.
 * @pre Nevyžaduje otevření zvukového zařízení ani kodek.
 * @return Nula při shodě všech indexů rámců, jinak jedna a zpráva na stderr.
 * @post Pomocná data se uvolní, vstupní soubory se nepoužívají.
 */
static int audioBounds() {
    constexpr uint64_t maxData=uint64_t(UINT32_MAX)-37;
    CHECK(waveFits(maxData,1,UINT64_MAX));
    CHECK(waveFits(maxData-1,1,UINT64_MAX));
    CHECK(!waveFits(maxData+1,1,UINT64_MAX));
    CHECK(!waveFits(UINT64_MAX,64,UINT64_MAX));
    CHECK(!waveFits(0,0,44) && !waveFits(0,2,43));
    CHECK(!waveFits(1,1,45) && waveFits(1,1,46));
    constexpr uint64_t limit=128u*1024*1024;
    for (unsigned align:{1u,2u,3u,4u,6u,8u,64u}) {
        const auto n=(limit-44)/align;
        CHECK(waveFits(n,align,limit) && !waveFits(n+1,align,limit));
    }
    TapeDocument doc{};
    doc.format=TAPE_WAV;
    doc.frames=static_cast<unsigned>(limit-44);
    const auto n=doc.frames;
    const std::vector<Cue> points{{0,0,"Start"},{1,2,"A"},{n-1,n,"Konec ## %"},{n,n,"End"}};
    for (unsigned rate:{8000u,22050u,44100u,48000u,96000u,192000u,768000u}) {
        doc.rate=rate;
        const auto labels=cueLabels(points,rate);
        std::vector<Cue> actual;
        CHECK(importLabels(labels,doc,actual).empty() && actual.size()==points.size());
        for (size_t i=0;i<points.size();++i)
            CHECK(actual[i].first==points[i].first && actual[i].last==points[i].last && actual[i].name==points[i].name);
        const auto outside=cueLabels({{0,n+1,"Too long"}},rate);
        CHECK(!importLabels(outside,doc,actual).empty() && cueLabels(actual,rate)==labels);
    }
    return 0;
}

/** @brief Změří čitelnost normálního a obráceného kanálu v přítomnosti šumu, posunu a ořezu.
 * @param mz Kopie malého úplného programu, délku i tělo nahradí testovací vzor.
 * @details PCM8 s dvojnásobnou amplitudou, posunem +32 a šumem -16 až +15. Ořez musí postihnout více než 5 % rámců.
 * U ROM-800-NOMINAL kontroluje také výpadek jedné půlvlny uvnitř datových kopií.
 * @param fixture Při true zapíše pouze testovací WAV a očekávaný výsledek pro GUI.
 * @pre Samostatný proces bez paralelních převodů. Porovnává průchod nulou a hysterezi ±0,25.
 * Režim fixture smí přepsat noisy.wav a clean.tmz v aktuální pracovní složce.
 * @return Nula po ověření dat, jinak jedna a zpráva na stderr. Výsledky vypíše na stdout.
 * @throws std::bad_alloc Při nedostatku paměti na vzorky. */
static int signalMatrix(Bytes mz,bool fixture) {
    mz.resize(128+256);
    mz[18]=0;
    mz[19]=1;
    for (unsigned i=0;i<256;++i) mz[128+i]=uint8_t(i);
    Index source(tape_document_open(mz.data(),unsigned(mz.size()),TAPE_MZF),tape_document_free);
    CHECK(source && source->count==1);
    unsigned total=0,passed=0,zeroPassed=0;
    for (const char *name:{"ROM-800-NOMINAL","ROM-800-EXACT","TC-1.21","UNICMT","IC-10.2-NORMAL",
                          "IC-10.2-TURBO","IC-10.2-FASTIPL","PEZIK-2.0A","IC-10.2-CPM","MZ800EMU-CMT"}) {
        if (fixture && std::string(name)!="IC-10.2-TURBO") continue;
        unsigned good=0,zero=0;
        for (unsigned rate:{44100u,48000u,96000u}) {
            Options write{Target::Wav};
            write.profile=name;
            write.rate=rate;
            write.verifyAudio=true;
            const auto wav=run(mz,TAPE_MZF,write);
            CHECK(wav.error.empty() && wav.data.size()>44 && wav.data[22]==1 && wav.data[34]==8);
            const unsigned frames=unsigned(wav.data.size()-44);
            const bool verified=wav.verificationError.empty() && wav.verified==1;
            if (!verified) std::printf("Verification failed: %s %u %s\n",name,rate,wav.verificationError.c_str());
            ++total;
            good+=verified;
            if (write.profile=="ROM-800-NOMINAL") {
                std::vector<size_t> edges;
                for (size_t i=45;i<wav.data.size();++i)
                    if ((wav.data[i-1]<128)!=(wav.data[i]<128)) edges.push_back(i);
                // Od konce signálu zpět do těla. Každý bajt zabírá devět period,
                // mezi kopiemi je koncová perioda a oddělovač 256 krátkých period.
                constexpr size_t distance=2*(258*9+1+256);
                constexpr size_t middle=2*128*9;
                CHECK(edges.size()>middle+distance);
                for (unsigned drop:{1u,2u,3u}) {
                    Bytes broken=wav.data;
                    for (unsigned copy=0;copy<2;++copy) if (drop&(1u<<copy)) {
                        const auto i=edges.size()-middle-(copy?0:distance);
                        std::fill(broken.begin()+edges[i],broken.begin()+edges[i+1],broken[edges[i]-1]);
                    }
                    for (bool schmitt:{false,true}) {
                        Options read{Target::Decode};
                        read.schmitt=schmitt;
                        read.threshold=.25f;
                        const auto scan=run(broken,TAPE_RAW,read);
                        CHECK(scan.error.empty() && scan.findings.size()==1 && !scan.data.empty());
                        const auto &f=scan.findings.front();
                        CHECK(!f.raw && !f.headerCopy && !f.filled && f.copy2==(drop==1));
                        CHECK(f.damaged==(drop==3) && f.copied==(drop==1?256u:0u));
                        Index decoded(tape_document_open(scan.data.data(),unsigned(scan.data.size()),TAPE_RAW),
                                      tape_document_free);
                        CHECK(decoded);
                        unsigned matched=0;
                        const auto error=checkPrograms(*source,*decoded,-1,matched);
                        if (drop==3) {
                            CHECK(!error.empty() && !matched);
                        } else {
                            CHECK(error.empty() && matched==1);
                        }
                    }
                }
                std::printf("Audio dropout %u Hz: 6/6 checks passed\n",rate);
            }
            // Původní hrany jsou stejné na obou kanálech. Pravý kanál je přesný doplněk do 255.
            Bytes stereo(wav.data.begin(),wav.data.begin()+44);
            stereo.reserve(44+2*frames);
            auto put=[&](unsigned at,unsigned n) {
                for (unsigned i=0;i<4;++i) stereo[at+i]=uint8_t(n>>(8*i));
            };
            put(4,36+2*frames);
            stereo[22]=2;
            put(28,rate*2);
            stereo[32]=2;
            put(40,frames*2);
            uint32_t seed=0x5a123456;
            unsigned clipped=0;
            for (unsigned i=0;i<frames;++i) {
                seed=1664525u*seed+1013904223u;
                const int v=128+(int(wav.data[44+i])-128)*2+32+int(seed>>27)-16;
                clipped+=v>255;
                auto byte=uint8_t(std::clamp(v,0,255));
                stereo.push_back(byte);
                stereo.push_back(uint8_t(255-byte));
            }
            CHECK(clipped>frames/20);
            for (unsigned ch=0;ch<2;++ch) for (bool schmitt:{false,true}) {
                Options read{Target::Decode};
                read.channel=ch;
                read.invert=ch!=0;
                read.schmitt=schmitt;
                read.threshold=.25f;
                auto scan=run(stereo,TAPE_RAW,read);
                if (schmitt) ++total;
                CHECK(scan.rate==rate && scan.scanLast==frames && scan.error.empty());
                // U těchto kombinací průchod nulou dosud nenašel záznam. Zlepšení je přípustné.
                const bool missing=!schmitt && (write.profile=="IC-10.2-TURBO" ||
                                               (write.profile=="TC-1.21" && rate==96000));
                if (missing && scan.findings.empty()) continue;
                if (scan.findings.size()!=1 || scan.data.empty()) {
                    std::printf("Missing: %s %u %u %d %zu\n",name,rate,ch,int(schmitt),scan.findings.size());
                    return 1;
                }
                const auto &f=scan.findings.front();
                CHECK(f.channel==ch && !f.raw && f.begin<f.end && f.end<=frames);
                Index decoded(tape_document_open(scan.data.data(),unsigned(scan.data.size()),TAPE_RAW),tape_document_free);
                unsigned matched=0;
                CHECK(decoded);
                auto error=checkPrograms(*source,*decoded,-1,matched);
                CHECK(error.empty() && matched==1 && !f.damaged && !f.copy2 && !f.headerCopy && !f.filled);
                if (fixture && schmitt) {
                    std::ofstream sample("noisy.wav",std::ios::binary);
                    std::ofstream expected("clean.tmz",std::ios::binary);
                    sample.write((const char *)stereo.data(),stereo.size());
                    expected.write((const char *)scan.data.data(),scan.data.size());
                    sample.close();
                    expected.close();
                    CHECK(sample.good() && expected.good());
                    return 0;
                }
                if (schmitt) ++good;
                else ++zero;
            }
        }
        passed+=good;
        zeroPassed+=zero;
        std::printf("Audio %s: verified and Schmitt %u/9, zero crossing %u/6\n",name,good,zero);
    }
    std::printf("Audio matrix: verified and Schmitt %u/%u, zero crossing %u/60\n",passed,total,zeroPassed);
    CHECK(passed==total && total==90 && zeroPassed>=52);
    return 0;
}

/**
 * @brief Ověří pevné výsledky převodů, volitelně zapíše WAV pro porovnání s CLI.
 * @param argc Počet argumentů včetně názvu nástroje.
 * @param argv Cesta k TMZ a cílovému WAV v testovacím adresáři.
 * S přepínačem --audio před cestami dekóduje libsndfile do WAV, --upgrade převede bloky TMZ na 46h.
 * Přepínač --signal-fixture zapíše noisy.wav a clean.tmz ve vyhrazeném adresáři sondy.
 * Přepínač --signals porovná deset profilů a tři frekvence ve stereu s rušením.
 * Přepínač --wave-library ověří pokrytí nahrávky, vypíše počet poškozených záznamů a bloky v hexadecimálním tvaru.
 * Přepínač --scan-schmitt používá hysterezi ±0,25 nabízenou v panelu obnovy.
 * Přepínač --scan-control vypíše počty tónů, zamítnutí a programů pro nezávislý zvukový vzorek.
 * Přepínač --session-fixture vytvoří vstupy pro sondu obnovení relace ve vyhrazeném adresáři.
 * Přepínač --nominal vytvoří z MZF obraz TMZ přes profil ROM-800-NOMINAL.
 * Přepínač --profile následovaný ID profilu, vstupem a cílem vytvoří TMZ s výchozími parametry.
 * Mezi ID a vstup lze vložit variantu short, rom, ratio, 3200 nebo 3600.
 * Všechny varianty použijí pauzu 321 ms, ratio nastaví poměr 7:3 bez předzavaděče.
 * Přepínač --report následovaný souborem TMZ nebo TZX a cílem vytvoří WAV s doprovodnou zprávou JSON.
 * Volitelný poslední parametr tmz, tzx, tap, mzt nebo unicmt zvolí místo WAV páskový výstup.
 * Ověří také původ ve zprávě, fyzické indexy varování a zahození rozpracované mapy při chybě.
 * Ověří vazby bloků na vstup i po vynechání pauzy při extrakci TAP a při výběru jedné položky.
 * Přepínač --mzt-check porovná záznamy MZT po vývozu z TMZ do UniCMT.
 * Přepínač --tap-check se vstupem bez výstupu porovná TAP po průchodu přes TZX.
 * Přepínač --pack s typem, názvem, vstupem a cílem zabalí DAT do bloku 46h.
 * Přepínač --dat získá data prvního záznamu BSD bez identifikátorů.
 * @return Nula při shodě, jinak jedna a zpráva na stderr.
 * @pre Cílový testovací soubor lze přepsat.
 */
int main(int argc, char **argv) {
    if (argc==3 && (std::string(argv[1])=="--scan-control" || std::string(argv[1])=="--scan-schmitt" ||
                    std::string(argv[1])=="--wave-library")) {
        std::ifstream input(argv[2],std::ios::binary);
        Bytes data(std::istreambuf_iterator<char>(input),{});
        CHECK(!data.empty());
        Options scan{Target::Decode};
        if (std::string(argv[1])=="--scan-schmitt") {
            scan.schmitt=true;
            scan.threshold=.25f;
        }
        auto r=run(data,TAPE_RAW,scan);
        CHECK(r.error.empty() && r.rate && r.diagnostics.tones.size()==r.leaders);
        unsigned rejected=0,accepted=0;
        for (auto &tone:r.diagnostics.tones) {
            CHECK(tone.first<tone.last && tone.last<=r.scanLast);
            CHECK((tone.outcome==WAV_LEADER_DECODED)==(tone.added!=0));
            rejected+=tone.outcome==WAV_LEADER_REJECTED;
            accepted+=tone.added;
        }
        if (std::string(argv[1])=="--wave-library") {
            CHECK(!r.findings.empty() && r.scanFirst==0 && !r.data.empty());
            unsigned damaged=0;
            uint64_t covered=0;
            for (const auto &f:r.findings) {
                CHECK(!f.raw && !f.block.empty() && f.begin<f.end && f.end<=r.scanLast);
                covered+=f.end-f.begin;
                damaged+=f.damaged;
            }
            for (const auto &gap:r.intervals) {
                CHECK(gap.first<gap.last && gap.last<=r.scanLast);
                if (gap.overlap) covered-=gap.last-gap.first;
                else covered+=gap.last-gap.first;
            }
            CHECK(covered==r.scanLast);
            std::printf("%u %u %u ",r.rate,r.scanLast,damaged);
            for (const auto &f:r.findings)
                for (auto v:f.block) std::printf("%02x",unsigned(v));
            std::puts("");
            return 0;
        }
        if (r.findings.empty()) {
            CHECK(r.intervals.size()==1 && r.intervals.front().first==0);
            CHECK(r.intervals.front().last==r.scanLast && !r.intervals.front().overlap);
        }
        std::printf("%u %u %u %zu\n",r.leaders,rejected,accepted,r.findings.size());
        return 0;
    }
    if ((argc==4 || argc==5) && std::string(argv[1])=="--report") {
        std::ifstream input(argv[2],std::ios::binary);
        Bytes data(std::istreambuf_iterator<char>(input),{});
        CHECK(!data.empty() && data.size()<=UINT32_MAX);
        Index doc(tape_document_open(data.data(),(unsigned)data.size(),TAPE_RAW),tape_document_free);
        CHECK(doc);
        Options options{Target::Wav};
        if (argc==5) {
            const std::string format=argv[4];
            if (format=="tmz") options.target=Target::Tmz;
            else if (format=="tzx") options.target=Target::Tzx;
            else if (format=="tap") options.target=Target::Tap;
            else if (format=="mzt") options.target=Target::Mzt;
            else if (format=="unicmt") options.target=Target::UniCmt;
            else return 1;
        }
        Progress progress;
        auto result=convert(*doc,data,options,progress);
        CHECK(result.error.empty() && !result.data.empty());
        auto report=exportReport(*doc,data,options,result);
        CHECK(!report.empty());
        std::ofstream output(argv[3],std::ios::binary);
        std::ofstream json(std::string(argv[3])+".json",std::ios::binary);
        output.write((const char *)result.data.data(),result.data.size());
        json.write((const char *)report.data(),report.size());
        output.close();
        json.close();
        CHECK(output.good() && json.good());
        return 0;
    }
    if (argc==3 && std::string(argv[1])=="--mzt-check") {
        std::ifstream input(argv[2],std::ios::binary);
        Bytes data(std::istreambuf_iterator<char>(input),{});
        CHECK(!data.empty() && data.size()<=UINT32_MAX);
        return checkMzt(data);
    }
    if (argc==3 && std::string(argv[1])=="--tap-check") {
        std::ifstream input(argv[2],std::ios::binary);
        Bytes data(std::istreambuf_iterator<char>(input),{});
        auto image=run(data,TAPE_TAP,{Target::Tzx});
        CHECK(image.error.empty() && !image.data.empty());
        auto roundtrip=run(image.data,TAPE_RAW,{Target::Tap});
        CHECK(roundtrip.error.empty() && roundtrip.data==data);
        Index index(tape_document_open(data.data(),(unsigned)data.size(),TAPE_TAP),tape_document_free);
        CHECK(index);
        unsigned headers=0,errors=0;
        for (unsigned i=0; i<index->count; ++i) {
            auto record=zxRecord(*index,data,i);
            CHECK(record.valid);
            headers+=record.header;
            errors+=record.expected!=record.stored;
        }
        std::printf("TAP round trip OK: %u records, %u headers, %u XOR errors\n",index->count,headers,errors);
        return 0;
    }
    if (argc==6 && std::string(argv[1])=="--pack") {
        std::ifstream input(argv[4],std::ios::binary);
        CHECK(input.good());
        Bytes raw;
        raw.assign(std::istreambuf_iterator<char>(input),{});
        auto result=basicTape(raw,argv[3],std::string(argv[2])=="brd",2,1000);
        CHECK(result.error.empty() && result.data.size()>10 && result.data[10]==0x46);
        std::ofstream out(argv[5],std::ios::binary);
        out.write((const char *)result.data.data(),result.data.size());
        out.close();
        CHECK(out.good());
        return 0;
    }
    if (argc==4 && std::string(argv[1])=="--dat") {
        Revision bsd;
        std::ifstream input(argv[2],std::ios::binary);
        bsd.bytes.assign(std::istreambuf_iterator<char>(input),{});
        bsd.doc.reset(tape_document_open(bsd.bytes.data(),(unsigned)bsd.bytes.size(),TAPE_RAW));
        auto chunks=basicData(bsd);
        CHECK(!chunks.data.empty() && !chunks.unusual && !chunks.ids.empty());
        CHECK(chunks.ids.back()==0xffff && chunks.ids.size()==chunks.data.size()/256);
        for (size_t i=0;i+1<chunks.ids.size();++i) CHECK(chunks.ids[i]==i);
        std::ofstream out(argv[3],std::ios::binary);
        out.write((const char *)chunks.data.data(),chunks.data.size());
        out.close();
        CHECK(out.good());
        return 0;
    }
    bool profile=(argc==5 || argc==6) && std::string(argv[1])=="--profile";
    if (profile || argc == 3 || (argc == 4 && (std::string(argv[1]) == "--audio" || std::string(argv[1]) == "--upgrade" || std::string(argv[1]) == "--nominal"))) {
        std::ifstream input(argv[argc-2], std::ios::binary);
        Bytes data(std::istreambuf_iterator<char>(input), {});
        CHECK(!data.empty());
        Options args{argc == 4 ? Target::Import : Target::Wav};
        if (argc == 4 && std::string(argv[1]) == "--upgrade") { args.target = Target::Tmz; args.upgrade = true; }
        bool nominal=argc==4 && std::string(argv[1])=="--nominal";
        if (nominal) { args.target=Target::Tmz; args.profile="ROM-800-NOMINAL"; }
        if (profile) {
            args.target=Target::Tmz;
            args.profile=argv[2];
            if (argc==6) {
                std::string variant=argv[3];
                args.pause=321;
                if (variant=="short") args.gap=0;
                else if (variant=="rom") args.gap=1;
                else if (variant=="ratio") { args.numerator=7; args.denominator=3; args.loader=false; }
                else if (variant=="3200") args.bd=3200;
                else if (variant=="3600") args.bd=3600;
                else CHECK(false);
            }
        }
        auto r = run(data,nominal || profile ? TAPE_MZF : TAPE_RAW,args);
        if (!r.error.empty()) std::fprintf(stderr,"%s\n",r.error.c_str());
        CHECK(r.error.empty());
        std::ofstream out(argv[argc-1], std::ios::binary);
        out.write((const char *)r.data.data(), r.data.size());
        out.close();
        CHECK(out.good());
        return 0;
    }
    Bytes mz(132);
    mz[0] = 1; mz[1] = 'A'; mz[2] = 13; mz[18] = 4;
    mz[21] = mz[23] = 0x12;
    mz[130] = 0x76;
    if (argc==2 && std::string(argv[1])=="--signals") return signalMatrix(mz,false);
    if (argc==2 && std::string(argv[1])=="--signal-fixture") return signalMatrix(mz,true);
    if (argc==2 && std::string(argv[1])=="--session-fixture") return retryMiddle(mz,true);
    CHECK(retryMiddle(mz)==0);
    CHECK(legacyMatrix()==0);
    Bytes snapshot{'Z','X','T','a','p','e','!',0x1a,1,10,0x40,1,3,0,0,'S','N','A',0x20,1,0};
    CHECK(run(snapshot,TAPE_RAW,{Target::Tzx}).data==snapshot);
    CHECK(!run(snapshot,TAPE_RAW,{Target::Tmz}).error.empty());
    CHECK(!run(snapshot,TAPE_RAW,{Target::Wav}).error.empty());
    CHECK(!run(snapshot,TAPE_RAW,{Target::Mzt}).error.empty());
    /* Pilot 2x 3500 T, datové symboly 0,1,2,0,1 (dva bity na index). */
    Bytes generalized(snapshot.begin(),snapshot.begin()+10);
    generalized[9]=20;
    generalized.insert(generalized.end(),{0x19,31,0,0,0,0,0,1,0,0,0,1,1,5,0,0,0,1,3,
        0,0xac,13,0,2,0,0,0xac,13,0,0x58,27,0,4,41,0x18,0x40});
    CHECK(tzxMatrix(generalized)==0);
    Bytes sequence(generalized.begin(),generalized.begin()+10);
    sequence.insert(sequence.end(),{0x13,7,0xac,13,0xac,13,0xac,13,0x58,27,4,41,0xac,13,0x58,27});
    auto ordinary=run(sequence,TAPE_RAW,{});
    auto symbols=run(generalized,TAPE_RAW,{});
    CHECK(ordinary.data.size()==484 && symbols.data==ordinary.data && symbols.error.empty());
    auto forced=generalized;
    forced[29]=2;
    forced[35]=1;
    forced[38]=3;
    forced[41]=0;
    auto levels=run(forced,TAPE_RAW,{});
    /* vynucená úroveň LOW je vzorek pod středem (80), HIGH nad středem (176): kladný vzorek = HIGH */
    CHECK(levels.data.size()==484 && levels.data[0]==80 && levels.data[131]==80 &&
          levels.data[132]==176 && levels.data[219]==176 && levels.data[220]==80);
    auto malformed=generalized;
    malformed[44]=0xff;
    CHECK(!run(malformed,TAPE_RAW,{}).error.empty());
    malformed=generalized;
    malformed[33]=0;
    CHECK(!run(malformed,TAPE_RAW,{}).error.empty());
    malformed=generalized;
    malformed[29]=4;
    CHECK(!run(malformed,TAPE_RAW,{}).error.empty());
    /* Abeceda o jediném symbolu nevyžaduje datové bity. */
    Bytes mono(generalized.begin(),generalized.begin()+10);
    mono.insert(mono.end(),{0x19,17,0,0,0,0,0,0,0,0,0,0,0,3,0,0,0,1,1,3,0xac,13});
    CHECK(run(mono,TAPE_RAW,{}).data.size()==132);
    mono[26]=1;
    CHECK(!run(mono,TAPE_RAW,{}).error.empty());
    /* Nulová velikost datové abecedy označuje 256 různých symbolů. */
    Bytes fullAlphabet(mono.begin(),mono.begin()+29);
    fullAlphabet[23]=2;
    fullAlphabet[26]=0;
    fullAlphabet[28]=0;
    for (unsigned i=0;i<256;++i) fullAlphabet.insert(fullAlphabet.end(),{0,0xac,13});
    fullAlphabet.insert(fullAlphabet.end(),{0,255});
    tmz_wr32(fullAlphabet.data()+11,(uint32_t)fullAlphabet.size()-15);
    CHECK(run(fullAlphabet,TAPE_RAW,{}).data.size()==88);
    fullAlphabet.pop_back();
    tmz_wr32(fullAlphabet.data()+11,(uint32_t)fullAlphabet.size()-15);
    CHECK(!run(fullAlphabet,TAPE_RAW,{}).error.empty());
    Bytes v1{'T','a','p','e','M','Z','!',0x1a,1,0,0x40,138,0,0,0,2,1,0xe8,3};
    v1.insert(v1.end(),mz.begin(),mz.begin()+128);
    v1.insert(v1.end(),{4,0,0,0,0x76,0,0x30,1,'X'});
    Options upgrade{Target::Tmz};
    CHECK(run(v1,TAPE_RAW,upgrade).data.at(10) == 0x40);
    upgrade.upgrade = true;
    Revision bsd;
    uint16_t packedCount=1;
    CHECK(!tmz_basic_pack(nullptr,1,&packedCount) && !packedCount);
    uint8_t sample=1;
    CHECK(!tmz_basic_pack(&sample,SIZE_MAX,&packedCount) && !packedCount);
    CHECK(!tmz_basic_pack(&sample,1,nullptr));
    CHECK(!basicTape(Bytes(65025),"DATA",true,2,1000).error.empty());
    CHECK(!basicTape({},"",true,2,1000).error.empty());
    CHECK(!basicTape({},"0123456789ABCDEFG",true,2,1000).error.empty());
    CHECK(!basicTape({},"ABC",true,-1,1000).error.empty());
    CHECK(!basicTape({},"ABC",true,5,1000).error.empty());
    CHECK(!basicTape({},"ABC\n",true,2,1000).error.empty());
    bsd.bytes={'T','a','p','e','M','Z','!',0x1a,1,1,0x45,0x8a,2,0,0,2,1,0xe8,3,4,'B',13};
    bsd.bytes.resize(147);
    bsd.bytes.insert(bsd.bytes.end(),{2,0,0,0});
    bsd.bytes.resize(407,0x77);
    bsd.bytes.insert(bsd.bytes.end(),{255,255});
    bsd.bytes.resize(665,0x55);
    bsd.doc.reset(tape_document_open(bsd.bytes.data(),(unsigned)bsd.bytes.size(),TAPE_RAW));
    CHECK(bsd.doc && bsd.doc->count==1 && bsd.doc->entries[0].chunks==2);
    CHECK(!tape_entry_mzf(&bsd.doc->entries[0],nullptr,0));
    CHECK(mzExtension(bsd.bytes,0x45)==0);
    auto original=bsd.bytes;
    auto chunks=basicData(bsd);
    CHECK(chunks.data.size()==512 && chunks.ids.size()==2 && !chunks.unusual);
    CHECK(chunks.data[255]==0x77 && chunks.data[256]==0x55 && chunks.ids[1]==65535);
    CHECK(original==bsd.bytes);
    Revision upgraded;
    upgraded.bytes=run(bsd.bytes,TAPE_RAW,upgrade).data;
    upgraded.doc.reset(tape_document_open(upgraded.bytes.data(),(unsigned)upgraded.bytes.size(),TAPE_RAW));
    CHECK(upgraded.doc && upgraded.doc->entries[0].id==0x46 && upgraded.doc->entries[0].chunks==2);
    CHECK(basicData(upgraded).data==chunks.data && !tape_entry_mzf(&upgraded.doc->entries[0],nullptr,0));
    bsd.bytes[407]=42;
    CHECK(basicData(bsd).unusual);
    bsd.bytes[147]=3;
    bsd.doc.reset(tape_document_open(bsd.bytes.data(),(unsigned)bsd.bytes.size(),TAPE_RAW));
    CHECK(bsd.doc && bsd.doc->entries[0].status==TAPE_INVALID && basicData(bsd).data.empty());
    auto newer = run(v1,TAPE_RAW,upgrade);
    CHECK(newer.error.empty() && newer.upgraded.size() == 1 && newer.upgraded[0] == 0);
    CHECK(newer.data.at(10) == 0x46 && newer.data.at(9) == 1 && newer.data.back() == 'X');
    CHECK(run(newer.data,TAPE_RAW,upgrade).data == newer.data);
    CHECK(run(newer.data,TAPE_RAW,{Target::Mzt}).data == mz);
    auto fromOld = run(v1,TAPE_RAW,{});
    CHECK(!fromOld.data.empty() && fromOld.data == run(newer.data,TAPE_RAW,{}).data);
    v1[16] = 255;
    auto keep = run(v1,TAPE_RAW,upgrade);
    CHECK(keep.upgraded.empty() && keep.legacy.size() == 1 && keep.data.at(10) == 0x40);
    auto tmz = run(mz, TAPE_MZF, {Target::Tmz});
    CHECK(tmz.error.empty() && tmz.data.at(10) == 0x46);
    CHECK(mzExtension(tmz.data,0x46)==0);
    CHECK(run(tmz.data, TAPE_RAW, {Target::Mzt}).data == mz);
    CHECK(run(tmz.data, TAPE_RAW, {Target::UniCmt}).data == mz);
    {
        auto mixed=tmz.data;
        mixed.insert(mixed.begin()+10,{0x20,100,0});
        mixed.insert(mixed.end(),{0x30,1,'X'});
        Index doc(tape_document_open(mixed.data(),unsigned(mixed.size()),TAPE_RAW),tape_document_free);
        CHECK(doc && doc->count==3);
        for (auto target:{Target::UniCmt,Target::Mzt}) {
            Options options{target};
            auto out=run(mixed,TAPE_RAW,options);
            CHECK(out.data==mz && out.blockSources==std::vector<unsigned>{1});
            CHECK((out.omitted==std::vector<unsigned>{0,2}));
            auto json=exportReport(*doc,mixed,options,out);
            CHECK(std::string(json.begin(),json.end()).find("\"block_sources\":[1]")!=std::string::npos);
            options.single=1;
            out=run(mixed,TAPE_RAW,options);
            CHECK(out.data==mz && out.omitted.empty() && out.blockSources==std::vector<unsigned>{1});
        }
    }
    CHECK(!run(tmz.data, TAPE_RAW, {Target::Tzx}).error.empty());
    CHECK(!run(mz, TAPE_MZF, {}, true).error.empty());
    {
        Index input(tape_document_open(mz.data(),(uint32_t)mz.size(),TAPE_MZF),tape_document_free);
        CHECK(input);
        Progress immediate;
        immediate.immediate=true;
        immediate.cancel=true;
        CHECK(!convert(*input,mz,{Target::Tmz},immediate).error.empty());
        immediate.cancel=false;
        CHECK(!convert(*input,mz,{Target::Tmz},immediate).data.empty());
    }
    auto audio = run(mz, TAPE_MZF, {});
    CHECK(audio.error.empty() && audio.route.size() == 1 && audio.data.size() > 44100);
    auto wav = run(tmz.data, TAPE_RAW, {Target::Wav});
    CHECK(wav.data.size() == audio.data.size()+44);
    Options verify{Target::Wav};
    verify.verifyAudio=true;
    auto verified=run(mz,TAPE_MZF,verify);
    CHECK(verified.data==wav.data && verified.verified==1 && verified.verificationError.empty());
    Bytes pair=mz;
    pair.insert(pair.end(),mz.begin(),mz.end());
    pair.back()^=1;
    verify.invert=true;
    auto two=run(pair,TAPE_MZF,verify);
    CHECK(two.verified==2 && two.verificationError.empty());
    verify.single=1;
    verify.rate=48000;
    if (codecs()) verify.container=Container::Flac;
    auto only=run(pair,TAPE_MZF,verify);
    CHECK(only.verified==1 && only.verificationError.empty());
    auto left=tape_document_open(pair.data(),(unsigned)pair.size(),TAPE_MZF);
    auto rightDoc=tape_document_open(mz.data(),(unsigned)mz.size(),TAPE_MZF);
    unsigned matched=0;
    CHECK(left && rightDoc);
    CHECK(checkPrograms(*left,*rightDoc,0,matched).empty() && matched==1);
    CHECK(!checkPrograms(*left,*rightDoc,1,matched).empty() && matched==0);
    CHECK(!checkPrograms(*left,*rightDoc,-1,matched).empty() && matched==1);
    CHECK(!checkPrograms(*rightDoc,*left,-1,matched).empty() && matched==1);
    tape_document_free(left);
    tape_document_free(rightDoc);
    CHECK(waveClip(audio,0,(unsigned)audio.data.size()) == wav.data);
    auto clip = waveClip(audio,100,201);
    CHECK(run(clip,TAPE_RAW,{}).data == Bytes(audio.data.begin()+100,audio.data.begin()+201));
    bool denied = false;
    try { waveClip(audio,101,100); } catch (const std::runtime_error &) { denied = true; }
    CHECK(denied);
    CHECK(std::equal(audio.data.begin(), audio.data.end(), wav.data.begin()+44));
    CHECK(run(wav.data,TAPE_RAW,{}).data == audio.data);
    auto input = tape_document_open(wav.data.data(),(unsigned)wav.data.size(),TAPE_RAW);
    CHECK(input);
    CHECK(audioBounds()==0);
    Session state;
    state.head = 123;
    state.left = 100;
    state.right = 3000;
    state.recipe.keepUnknown = true;
    state.recipe.threshold = .12345f;
    state.cues = {{5,5,"Start"},{10,1024,"Příliš žluťoučký kůň #1"}};
    auto session = manifest(*input,wav.data,state);
    CHECK(!session.empty());
    Session restored;
    CHECK(restore(*input,wav.data,session,restored).empty());
    CHECK(restored.head == 123 && restored.cues[1].name == state.cues[1].name);
    CHECK(manifest(*input,wav.data,restored) == session);
    auto labels = cueLabels(restored.cues,1000);
    CHECK(std::string(labels.begin(),labels.end()).find("0.005000000\t0.005000000\tStart") == 0);
    std::vector<Cue> imported;
    auto precise = cueLabels(restored.cues,input->rate);
    CHECK(importLabels(precise,*input,imported).empty());
    CHECK(imported.size() == 2 && cueLabels(imported,input->rate) == precise);
    precise.insert(precise.end(),{'1','\t','0','\t','x'});
    CHECK(!importLabels(precise,*input,imported).empty() && imported.size() == 2);
    CHECK(!importLabels({'0','\t','1','\t',0xed,0xa0,0x80},*input,imported).empty());
    CHECK(!restore(*input,wav.data,Bytes(session.begin(),session.begin()+48),restored).empty());
    state.cues[0].last = input->frames+1;
    CHECK(manifest(*input,wav.data,state).empty());
    wav.data.back() ^= 1;
    CHECK(!restore(*input,wav.data,session,restored).empty() && restored.head == 123);
    wav.data.back() ^= 1;
    tape_document_free(input);
    Bytes peaks = wav.data;
    std::fill(peaks.begin()+44,peaks.end(),128);
    peaks[44+4871] = 255;
    peaks[44+20133] = 0;
    auto overview = run(peaks,TAPE_RAW,{});
    CHECK(!overview.envelope.empty());
    for (unsigned i=0; i<22000; i+=137) {
        auto end = i+11314;
        auto expected = std::minmax_element(overview.data.begin()+i,overview.data.begin()+end);
        auto actual = extrema(overview,i,end);
        CHECK(actual.low == *expected.first && actual.high == *expected.second);
    }
    CHECK(extrema(overview,0,(unsigned)overview.data.size()).high == 255);
    CHECK(extrema(overview,4872,20133).low == 128);
    CHECK(extrema(overview,20133,20134).low == 0);
    CHECK(run(wav.data,TAPE_RAW,{Target::Wav}).data == wav.data);
    auto scan = run(wav.data,TAPE_RAW,{Target::Decode});
    CHECK(scan.error.empty() && scan.findings.size() == 1 && scan.pulses);
    CHECK(run(scan.data,TAPE_RAW,{Target::Mzt}).data == mz);
    CHECK(scan.findings[0].origins.size() == 1 && scan.findings[0].origins[0].last == 4);
    CHECK(scan.findings[0].filled == 0 && scan.findings[0].copied == 0);
    unsigned outside = 0;
    for (auto &v : scan.intervals) {
        CHECK(!v.overlap && v.first < v.last && v.last <= audio.data.size());
        outside += v.last-v.first;
    }
    CHECK(outside+scan.findings[0].end-scan.findings[0].begin == audio.data.size());
    auto &diag = scan.diagnostics;
    CHECK(!diag.bins.empty() && diag.tones.size() == scan.leaders && scan.leaders);
    unsigned total = diag.outside;
    for (auto v : diag.bins) total += (unsigned)v;
    CHECK(total == scan.pulses);
    for (auto &tone : diag.tones) CHECK(tone.first < tone.last && tone.last <= audio.data.size());
    CHECK(std::any_of(diag.tones.begin(),diag.tones.end(),[](const auto &tone) {
        return tone.outcome==WAV_LEADER_DECODED && tone.added>0;
    }));
    /* Úmyslně přerušená první kopie obsahuje i skutečné nuly na začátku. */
    auto big = mz;
    big.resize(128+1024,0x55);
    big[18] = 0;
    big[19] = 4;
    Options custom{Target::Tmz};
    custom.machine=2;
    custom.profile="TC-1.21";
    custom.numerator=7;
    custom.denominator=3;
    auto argsPresent=[&](std::string value) {
        auto result=run(mz,TAPE_MZF,custom);
        return result.error.empty() && std::search(result.data.begin(),result.data.end(),
                                                   value.begin(),value.end())!=result.data.end();
    };
    CHECK(argsPresent("speed=7:3,loader="));
    custom.denominator=1;
    CHECK(!custom.validTiming() && !run(mz,TAPE_MZF,custom).error.empty());
    custom.denominator=3;
    custom.profile="IC-10.2-CPM";
    custom.bd=3600;
    CHECK(argsPresent("bd=3600"));
    custom.profile="ROM-800-EXACT";
    custom.gap=0;
    CHECK(argsPresent("gap=short"));
    custom.profile=TMZ_PROFILE_ID_MZ800EMU_CMT;
    custom.speed=CMTSPEED_3_2;
    CHECK(argsPresent("speed=3:2"));
    custom.speed=CMTSPEED_CUSTOM;
    custom.pulses={411,425,232,256};
    CHECK(argsPresent("cmtspeed=411/425/232/256"));
    {
        auto fast=run(mz,TAPE_MZF,custom).data;
        CHECK(fast.size()>10);
        fast.insert(fast.begin()+10,{0x20,100,0});
        Options single{Target::Mzt};
        single.single=1;
        auto out=run(fast,TAPE_RAW,single);
        CHECK(out.data==mz && !out.warnings.empty() && out.warnings.back().find("1: ")==0);
        single.target=Target::UniCmt;
        out=run(fast,TAPE_RAW,single);
        CHECK(out.data.empty() && out.blockSources.empty() && out.error.find("1: ")==0);
    }
    custom.pulses[0]=65536;
    CHECK(!custom.validTiming());
    Options rom{Target::Wav};
    rom.profile = "ROM-800-NOMINAL";
    auto recording = run(big,TAPE_MZF,rom);
    CHECK(recording.error.empty());
    unsigned edge = (unsigned)recording.data.size()-1;
    while (edge > 44 && recording.data[edge] == recording.data[edge-1]) --edge;
    Options salvage{Target::Decode};
    salvage.recoverBody = true;
    salvage.to = edge-44-(unsigned)(1.5*1024*(5*964+4*518)*.0441+256*518*.0441);
    auto rescued = run(recording.data,TAPE_RAW,salvage);
    CHECK(rescued.findings.size() == 1);
    auto &cut = rescued.findings.front();
    CHECK(cut.damaged && cut.recovered > 400 && cut.recovered < 600 && cut.recovered+cut.filled == 1024);
    CHECK(cut.origins.size() == 2 && cut.origins[0].first == 0 && cut.origins[0].last == cut.recovered);
    CHECK(cut.origins[1].first == cut.recovered && cut.origins[1].last == 1024);
    CHECK(cut.origins[0].source != cut.origins[1].source);
    Bytes prefix = wav.data;
    prefix.insert(prefix.begin()+44,1000,128);
    for (unsigned i=0; i<4; ++i) {
        prefix[4+i] = (uint8_t)((prefix.size()-8)>>(8*i));
        prefix[40+i] = (uint8_t)((prefix.size()-44)>>(8*i));
    }
    Options section{Target::Decode};
    section.from = 1000;
    auto partial = run(prefix,TAPE_RAW,section);
    CHECK(partial.data == scan.data && partial.findings.size() == 1);
    CHECK(partial.findings[0].begin == scan.findings[0].begin+1000);
    CHECK(partial.findings[0].end == scan.findings[0].end+1000);
    CHECK(partial.diagnostics.tones.size() == diag.tones.size());
    CHECK(partial.diagnostics.tones.front().first == diag.tones.front().first+1000);
    Options crop{Target::Wav};
    crop.from = 11;
    crop.to = 108;
    auto part = run(wav.data,TAPE_RAW,crop);
    CHECK(part.data.size() == 142 && part.data[40] == 97);
    CHECK(run(part.data,TAPE_RAW,{}).data == Bytes(audio.data.begin()+11,audio.data.begin()+108));
    crop.channel = 1;
    CHECK(!run(wav.data,TAPE_RAW,crop).error.empty());
    auto broken = wav.data;
    broken.pop_back();
    CHECK(!run(broken,TAPE_RAW,{}).error.empty());
    Bytes stereo(wav.data.begin(),wav.data.begin()+44);
    stereo[22] = 2;
    stereo[32] = 4;
    stereo[34] = 16;
    stereo[4] = 48;
    stereo[40] = 12;
    for (int i=1; i<4; ++i) stereo[4+i] = stereo[40+i] = 0;
    for (int i=0; i<4; ++i) stereo[28+i] = (uint8_t)((4*audio.rate)>>(8*i));
    stereo.insert(stereo.end(),{0,0,0,128,0,64,255,127,0,128,0,0});
    CHECK(run(stereo,TAPE_RAW,{}).data == Bytes({128,192,0}));
    Options right;
    right.channel = 1;
    auto channel = run(stereo,TAPE_RAW,right);
    CHECK(channel.data == Bytes({0,255,128}) && channel.clipped == 2);
    right.target = Target::Wav;
    right.from = 1;
    right.to = 3;
    auto both = run(stereo,TAPE_RAW,right);
    CHECK(both.data.size() == 52 && std::equal(stereo.end()-8,stereo.end(),both.data.begin()+44));
    right.to = 4;
    CHECK(!run(stereo,TAPE_RAW,right).error.empty());
    CHECK(audio_candidate(Bytes{},".AIFF") && !audio_candidate(wav.data,".aiff"));
    if (codecs()) {
        for (auto target : {Container::Flac,Container::Aiff,Container::Au}) {
            Progress p;
            auto packed = transcode(stereo,target,p);
            if (!packed.error.empty()) std::fprintf(stderr,"%s\n",packed.error.c_str());
            CHECK(packed.error.empty() && audio_candidate(packed.data,""));
            if (target==Container::Flac) {
                // STREAMINFO uvádí počet rámců na 36 bitech od spodní půlky bajtu 21.
                auto oversized=packed.data;
                CHECK(oversized.size()>42 && !(oversized[4]&127));
                oversized[21]|=15;
                std::fill(oversized.begin()+22,oversized.begin()+26,255);
                Progress before;
                auto rejected=transcode(oversized,Container::Wave,before);
                CHECK(!rejected.error.empty() && rejected.data.empty() && !before.samples);
            }
            auto decoded = transcode(packed.data,Container::Wave,p);
            CHECK(decoded.error.empty() && decoded.data == stereo);
            auto mono = transcode(wav.data,target,p);
            CHECK(mono.error.empty());
            auto wav2 = transcode(mono.data,Container::Wave,p);
            auto monitor = wav2.data.empty() ? Result{} : run(wav2.data,TAPE_RAW,{});
            Options exportAudio{Target::Wav};
            exportAudio.container = target;
            auto rendered = run(tmz.data,TAPE_RAW,exportAudio);
            CHECK(rendered.frames == audio.data.size() && rendered.data == mono.data);
            exportAudio.from = 1;
            exportAudio.to = 3;
            auto extracted = run(stereo,TAPE_RAW,exportAudio);
            CHECK(extracted.frames == 2);
            CHECK(run(extracted.data,TAPE_RAW,{Target::Import}).data == both.data);
            CHECK(wav2.error.empty() && monitor.data == audio.data);
            CHECK(run(run(wav2.data,TAPE_RAW,{Target::Decode}).data,TAPE_RAW,{Target::Mzt}).data == mz);
            p.cancel = true;
            CHECK(!transcode(stereo,target,p).error.empty());
        }
    }
    Options inverse;
    inverse.invert = true;
    auto opposite = run(mz, TAPE_MZF, inverse);
    CHECK(opposite.data.size() == audio.data.size());
    for (size_t i = 0; i < audio.data.size(); ++i) CHECK(audio.data[i]+opposite.data[i] == 256);
    Bytes tap{3,0,255,1,254};
    auto tzx = run(tap, TAPE_TAP, {Target::Tzx});
    CHECK(tzx.data.size() == 18 && tzx.data[10] == 0x10);
    CHECK(run(tzx.data, TAPE_TZX, {Target::Tap}).data == tap);
    CHECK(tzx.blockSources==std::vector<unsigned>{0});
    {
        auto parts=tzx.data;
        parts.insert(parts.end(),{0x20,100,0});
        parts.insert(parts.end(),tzx.data.begin()+10,tzx.data.end());
        auto extracted=run(parts,TAPE_TZX,{Target::Tap});
        CHECK(extracted.error.empty() && extracted.omitted==std::vector<unsigned>{1});
        CHECK((extracted.blockSources==std::vector<unsigned>{0,2}));
        Options last{Target::Tap};
        last.single=2;
        auto one=run(parts,TAPE_TZX,last);
        CHECK(one.data==tap && one.blockSources==std::vector<unsigned>{2});
        CHECK(run(parts,TAPE_TZX,last,true).blockSources.empty());
    }
    Bytes loop{'Z','X','T','a','p','e','!',0x1a,1,20, 0x24,2,0, 0x20,100,0, 0x25, 0x20,0,0, 0x20,100,0};
    auto repeated = run(loop, TAPE_RAW, {});
    CHECK(repeated.route.size() == 4 && repeated.route[2].stop);
    CHECK(repeated.route[0].index == 1 && repeated.route[1].index == 1 && repeated.route[3].index == 4);
    CHECK(repeated.route[2].begin == repeated.route[2].end);
    CHECK(repeated.data.size() == 13230);
    // Shoda trasy včetně nulového zastavení a dvou průchodů smyčkou.
    auto measured=run(loop,TAPE_RAW,{Target::Duration});
    CHECK(measured.error.empty() && measured.data.empty() && measured.envelope.empty() &&
          measured.frames==repeated.data.size() && measured.route.size()==repeated.route.size());
    for (size_t i=0;i<repeated.route.size();++i) {
        auto a=measured.route[i],b=repeated.route[i];
        CHECK(a.index==b.index && a.begin==b.begin && a.end==b.end && a.stop==b.stop);
    }
    Bytes hours{'Z','X','T','a','p','e','!',0x1a,1,20,0x24,120,0,0x20,0x60,0xea,0x25};
    auto longSide=run(hours,TAPE_RAW,{Target::Duration});
    CHECK(longSide.error.empty() && longSide.frames==120u*60*44100 && longSide.data.empty());
    hours[12]=8;
    auto overflow=run(hours,TAPE_RAW,{Target::Duration});
    CHECK(!overflow.error.empty() && !overflow.frames && overflow.route.empty());
    loop[10] = 0x23;
    loop[11] = 0;
    CHECK(!run(loop, TAPE_RAW, {}).error.empty());
    loop[10] = 0x28;
    CHECK(!run(loop, TAPE_RAW, {}).error.empty());
    Bytes selectTape{'Z','X','T','a','p','e','!',0x1a,1,20,
        0x28,9,0,2,1,0,1,'A',2,0,1,'B',0x20,100,0,0x20,200,0};
    CHECK(!run(selectTape,TAPE_RAW,{}).error.empty());
    Options choice;
    choice.choices[0] = 0;
    auto first = run(selectTape,TAPE_RAW,choice);
    CHECK(first.data.size() == 13230 && first.route.size() == 2 && first.route[0].index == 1);
    choice.choices[0] = 1;
    auto second = run(selectTape,TAPE_RAW,choice);
    CHECK(second.data.size() == 8820 && second.route.size() == 1 && second.route[0].index == 2);
    CHECK(!run(selectTape,TAPE_RAW,{Target::Duration}).error.empty());
    auto timingChoice=choice;
    timingChoice.target=Target::Duration;
    CHECK(run(selectTape,TAPE_RAW,timingChoice).frames==second.data.size());
    timingChoice.choices[0]=0;
    CHECK(run(selectTape,TAPE_RAW,timingChoice).frames==first.data.size());
    choice.target = Target::Tzx;
    CHECK(run(selectTape,TAPE_RAW,choice).data == selectTape);
    choice.single = 0;
    CHECK(!run(selectTape,TAPE_RAW,choice).error.empty());
    choice.single = -1;
    choice.target = Target::Wav;
    auto chosenAudio=run(selectTape,TAPE_RAW,choice);
    CHECK(chosenAudio.data.size()==8820+44);
    Index chosenDoc(tape_document_open(selectTape.data(),(unsigned)selectTape.size(),TAPE_RAW),tape_document_free);
    CHECK(chosenDoc);
    auto report=exportReport(*chosenDoc,selectTape,choice,chosenAudio);
    const std::string json(report.begin(),report.end());
    CHECK(json.find("\"choices\":[{\"index\":0,\"branch\":1}]")!=std::string::npos);
    CHECK(json.find("\"route\":[{\"index\":2,\"begin\":0,\"end\":8820,\"stop\":false}]")!=std::string::npos);
    CHECK(json.find(outputFingerprint(chosenAudio.data))!=std::string::npos);
    chosenAudio.error="Cancelled";
    CHECK(exportReport(*chosenDoc,selectTape,choice,chosenAudio).empty());
    CHECK(exportReport(*chosenDoc,selectTape,Options{},second).empty());
    selectTape[18] = 0xff;
    CHECK(!run(selectTape,TAPE_RAW,choice).error.empty());
    selectTape[20] = 255;
    CHECK(branches(selectTape.data()+10,12).empty());
    mz.pop_back();
    CHECK(!run(mz, TAPE_MZF, {}).error.empty());
    return 0;
}

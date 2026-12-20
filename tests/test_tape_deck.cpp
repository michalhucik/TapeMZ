/**
 * @file test_tape_deck.cpp
 * @brief Poslech a záznam přes virtuální zařízení SDL včetně krátkých zápisů PCM a dekódování vstupu, měřítko rozhraní.
 */
#include "tapemz/deck.hpp"
#include "tapemz/desktop_input.hpp"
#include "libs/tape_ops/revision.hpp"
#include <cstdio>
#include <cerrno>
#ifdef _WIN32
#ifndef NOMINMAX
/** @brief Zamezí konfliktu maker Windows se std::min a std::max v testu. */
#define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>
#include <io.h>
#endif
#include <algorithm>
#include "tapemz/recorder.hpp"
#include <filesystem>
#include <fstream>
#include <chrono>
#include <stdexcept>
#ifdef __linux__
#include <csignal>
#include <sys/resource.h>
#endif

// Pauza po snímku jen s minimalizovaným hlavním oknem.
static_assert(desktop::idleDelay(false,false)==0 && desktop::idleDelay(true,true)==16 && desktop::idleDelay(true,false)==100);
// Měřítko rozhraní: běžný displej, 150 %, Retina, hustota 2 se 125 %, chyby SDL.
static_assert(desktop::uiScale(1,1)==1 && desktop::uiScale(1.5f,1)==1.5f);
static_assert(desktop::uiScale(2,2)==1 && desktop::uiScale(2.5f,2)==1.25f);
static_assert(desktop::uiScale(0,0)==1 && desktop::uiScale(1.5f,0)==1.5f && desktop::uiScale(0,2)==1);

/** @brief Vyhodnotí podmínku právě jednou a při chybě zastaví test s číslem řádku. */
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "Audio check failed at %d: %s (%s)\n", __LINE__, #x, SDL_GetError()); return 1; } } while (0)

/**
 * @brief Ověří poslech, pozici hlavy, zastavení, ztlumení bez změny exportu, opakované výskyty, výběr, jednotky a historii výřezů.
 * @pre SDL je inicializované s ovladačem dummy.
 * @return Nula při úspěchu, jinak jedna a zpráva na stderr.
 * @post Proud je zničen před opuštěním funkce.
 */
static int test_transport() {
    Deck deck;
    tape::Result audio;
    audio.rate = 48000;
    audio.data.resize(48000, 128);
    audio.route = {{0,0,4800,false}, {1,4800,4800,true}, {2,4800,48000,false}};
    deck.install(std::move(audio));
    const auto original=tape::waveClip(deck.signal,0,48000);
    deck.monitor(.75f,true);
    CHECK(!deck.volume() && deck.gain==.75f);
    deck.play();
    CHECK(deck.playing && !deck.volume());
    deck.monitor(.5f,true);
    CHECK(deck.muted && !deck.volume() && deck.gain==.5f);
    CHECK(tape::waveClip(deck.signal,0,48000)==original);
    deck.monitor(deck.gain,false);
    CHECK(deck.playing && !deck.muted && deck.volume()==.5f);
    auto until = SDL_GetTicks()+3000;
    while (deck.playing && SDL_GetTicks() < until) { SDL_Delay(5); deck.update(); }
    CHECK(deck.waiting && deck.head == 4800 && deck.error.empty());
    deck.play();
    CHECK(deck.playing && !deck.waiting);
    deck.seek(20000);
    CHECK(deck.playing && deck.head >= 20000);
    deck.pause();
    CHECK(!deck.playing && deck.head >= 20000);
    deck.locate(0);
    CHECK(!deck.head);
    deck.left = 8000;
    deck.right = 10000;
    deck.play();
    CHECK(deck.playing && deck.head >= 8000);
    until = SDL_GetTicks()+3000;
    while (deck.playing && SDL_GetTicks() < until) { SDL_Delay(5); deck.update(); }
    CHECK(!deck.playing && !deck.waiting && deck.head == 10000);
    using Unit=Deck::Unit;
    CHECK(Deck::axisValue(48000,48000,Unit::Time)=="00:01.000");
    CHECK(Deck::axisValue(48001,48000,Unit::Seconds)=="1.000021");
    CHECK(Deck::axisValue(48001,48000,Unit::Micros)=="1000021");
    CHECK(Deck::axisValue(48000,48000,Unit::Cycles)=="3500000");
    CHECK(Deck::axisValue(268435456,96000,Unit::Samples)=="268435456");
    CHECK(Deck::axisValue(268435456,44100,Unit::Micros)=="6086971791");
    CHECK(Deck::axisValue(1,0,Unit::Seconds).empty() && !deck.back());
    deck.selectRange(20000,21000);
    auto middle=deck.view();
    deck.selectRange(42000,42050);
    CHECK(deck.back() && deck.view().first==middle.first && deck.view().factor==middle.factor);
    CHECK(deck.back() && !deck.view().first && deck.view().factor==1 && !deck.back());
    CHECK(deck.left==42000 && deck.right==42050 && deck.head==42000);
    for (unsigned i=1;i<=40;++i) deck.selectRange(i*1000,i*1000+100);
    for (int i=0;i<32;++i) CHECK(deck.back());
    CHECK(!deck.back());
    deck.selectRange(1,2);
    tape::Result repeated;
    repeated.rate=44100;
    repeated.data.resize(13230);
    repeated.route={{4,0,4410,false},{0,4410,8820,false},{1,8820,8820,true},{0,8820,13230,false}};
    deck.install(std::move(repeated));
    unsigned visits=0;
    CHECK(deck.firstVisit(0,&visits)==&deck.signal.route[1] && visits==2);
    CHECK(deck.firstVisit(1,&visits)->stop && visits==1);
    CHECK(!deck.firstVisit(3,&visits) && !visits && !deck.firstVisit(UINT32_MAX));
    deck.locate(0);
    CHECK(deck.head==4410);
    deck.locate(3);
    CHECK(deck.head==4410);
    for (auto invalid:{tape::Occurrence{UINT32_MAX,0,1,false},tape::Occurrence{0,2,1,false},tape::Occurrence{0,0,2,false}}) {
        tape::Result bad;
        bad.data={1};
        bad.rate=44100;
        bad.route={invalid};
        try { deck.install(std::move(bad)); CHECK(false); }
        catch (const std::invalid_argument &) {}
        CHECK(deck.head==4410 && deck.firstVisit(0,&visits)==&deck.signal.route[1] && visits==2);
    }
    deck.install({});
    CHECK(!deck.firstVisit(0,&visits) && !visits);
    CHECK(!deck.back());
    deck.play();
    CHECK(!deck.playing && !deck.head);
    return 0;
}

/**
 * @brief Ověří příkazy Stop 20h a 2Ah na začátku, ve shodném čase a na konci skutečné trasy.
 * @pre Hlavní vlákno s virtuálním výstupem SDL, bez aktivního přehrávání.
 * @return Nula při shodě pořadí, časů i původních vzorků po skocích, jedna při chybě.
 * @post Vlastní proud a index se uvolní, nevzniká soubor. */
static int test_stops() {
    using namespace tape;
    const Bytes data{'Z','X','T','a','p','e','!',0x1a,1,20,
        0x20,0,0, 0x2a,0,0,0,0, 0x20,100,0, 0x20,0,0, 0x2a,0,0,0,0, 0x20,100,0, 0x2a,0,0,0,0};
    Index doc(tape_document_open(data.data(),(unsigned)data.size(),TAPE_RAW),tape_document_free);
    CHECK(doc && doc->count==7);
    Progress progress;
    auto audio=convert(*doc,data,Options{},progress);
    CHECK(audio.error.empty() && audio.data.size()==8820 && audio.route.size()==7);
    auto wav=convert(*doc,data,{Target::Wav},progress);
    CHECK(wav.error.empty() && !wav.warnings.empty() && wav.data==waveClip(audio,0,8820));
    Deck deck;
    deck.install(std::move(audio));
    auto settled=[&] {
        auto until=SDL_GetTicks()+3000;
        while (deck.playing && SDL_GetTicks()<until) { SDL_Delay(5); deck.update(); }
        return !deck.playing && deck.error.empty();
    };
    for (unsigned pos:{0u,0u,4410u,4410u,8820u}) {
        deck.play();
        CHECK(settled() && deck.waiting && deck.head==pos);
    }
    deck.play();
    CHECK(settled() && !deck.waiting && deck.head==8820);
    deck.seek(4410);
    deck.play();
    CHECK(deck.waiting && deck.head==4410);
    deck.seek(4409);
    deck.play();
    CHECK(settled() && deck.waiting && deck.head==4410);
    deck.selectRange(100,4410);
    deck.play();
    CHECK(settled() && !deck.waiting && deck.head==4410);
    CHECK(wav.data==waveClip(deck.signal,0,8820));
    return 0;
}

/**
 * @brief Prožene simulované odebrání zařízení skutečnou frontou SDL a obsluhou GUI.
 * @tparam Device Přehrávač nebo záznamník s obsluhou handleEvent.
 * @param receiver Živý objekt vlastněný testem v hlavním vlákně.
 * @param id Identifikátor simulovaného zařízení.
 * @param input True pro vstup, false pro výstup.
 * @return True po doručení požadované události, false při chybě nebo filtrování SDL.
 * @pre Izolovaný proces s ovladačem dummy nebo disk nemá jiného příjemce událostí.
 * @post Vybere události z fronty, skutečné zařízení nemění. Záznam může doběhnout.
 */
template<class Device>
static bool sendRemoval(Device &receiver,SDL_AudioDeviceID id,bool input) {
    SDL_Event event{};
    event.type=SDL_EVENT_AUDIO_DEVICE_REMOVED;
    event.adevice.which=id;
    event.adevice.recording=input;
    if (!SDL_PushEvent(&event)) return false;
    bool seen=false;
    while (SDL_PollEvent(&event)) {
        receiver.handleEvent(event);
        if (event.type==SDL_EVENT_AUDIO_DEVICE_REMOVED && event.adevice.which==id &&
            event.adevice.recording==input) seen=true;
    }
    return seen;
}

/**
 * @brief Ověří oddělené úrovně, ztrátu konkrétního výstupu a blokaci automatického přepnutí.
 * @pre Inicializované SDL s ovladačem dummy. Jediný příjemce událostí.
 * @return Nula při shodě, jinak jedna a zpráva na stderr.
 * @post Uvolní zvukový proud, zkontroluje neměnnost signálu a návrat k výchozímu poslechu.
 */
static int test_output() {
    CHECK(SDL_strcmp(SDL_GetCurrentAudioDriver(),"dummy")==0);
    int count=0;
    auto outputs=SDL_GetAudioPlaybackDevices(&count);
    CHECK(outputs && count>0);
    auto physical=outputs[0];
    SDL_free(outputs);
    auto inputs=SDL_GetAudioRecordingDevices(&count);
    CHECK(inputs && count>0);
    auto input=inputs[0];
    SDL_free(inputs);
    Deck deck;
    tape::Result signal;
    signal.data.resize(48000,64);
    signal.rate=48000;
    signal.route={{0,0,48000,false}};
    auto expected=tape::waveClip(signal,0,48000);
    deck.install(std::move(signal));
    deck.monitor(.625f,false);
    deck.play();
    CHECK(deck.playing && !deck.selectOutput(input) && !deck.selectOutput(0) && deck.playing);
    CHECK(deck.selectOutput(physical) && !deck.playing && deck.output()==physical);
    CHECK(deck.muted && !deck.volume());
    deck.monitor(.125f,false);
    deck.play();
    CHECK(deck.playing && deck.volume()==.125f && deck.output()==physical);
    CHECK(sendRemoval(deck,physical,true) && sendRemoval(deck,0,false) && sendRemoval(deck,input,false));
    CHECK(deck.playing);
    CHECK(sendRemoval(deck,physical,false));
    CHECK(!deck.playing && deck.muted && !deck.error.empty() && deck.output()==physical);
    deck.error.clear();
    deck.play();
    CHECK(!deck.playing && !deck.error.empty() && deck.output()==physical);
    CHECK(deck.selectOutput(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK));
    CHECK(!deck.muted && deck.volume()==.625f && !deck.playing);
    deck.play();
    CHECK(deck.playing && deck.error.empty() && deck.volume()==.625f);
    CHECK(tape::waveClip(deck.signal,0,48000)==expected);
    return 0;
}

#ifdef TAPEMZ_RECORDER_TEST
/** @brief Zbývající počet bajtů do simulované chyby zápisu, pouze v jednom pracovním vlákně. */
static size_t remainingPcm=0;

/** @brief Zapíše nejvýše zbývající počet bajtů, pak vyvolá chybu nedostatku místa.
 * @param data Vypůjčená dávka PCM16.
 * @param width Délka jednoho rámce v bajtech, dvě nebo čtyři.
 * @param count Počet rámců v dávce do 32768 bajtů.
 * @param file Vypůjčený zapisovatelný proud nového zkušebního WAV.
 * @return Počet celých zapsaných rámců, při simulovaném zkrácení nastaví errno na ENOSPC.
 * @pre Volá výhradně vlákno jediného testovaného rekordéru po nastavení remainingPcm.
 * @post Soubor může končit uprostřed rámce. Počet zbývajících bajtů klesne o délku zápisu. */
static size_t limitedPcm(const void *data,size_t width,size_t count,FILE *file) {
    const auto bytes=std::min(width*count,remainingPcm);
    auto n=std::fwrite(data,1,bytes,file);
    remainingPcm-=n;
    if (n==bytes && n<width*count) errno=ENOSPC;
    return n/width;
}
#endif

/**
 * @brief Ověří uzavření nahrávky, kolizi souboru a odpojení z fronty SDL.
 * @details V testovacím sestavení vynutí krátký zápis uvnitř PCM16 i přesně na hranici.
 * S proměnnou TAPEMZ_TEST_LONG ověří dosažení limitu rekordéru v řídkém souboru.
 * Ověří, že úplný RIFF s metadaty za datovým chunkem nenabízí obnovu.
 * @details Ověří logické i fyzické ID a ignorování výstupu, nulového ID a cizího vstupu.
 * @pre SDL používá výhradně virtuální vstup dummy, pracovní adresář je zapisovatelný.
 * @details Na Linuxu omezí velikost souboru uprostřed rámce a ověří oba údaje
 * o délce. Omezení i obsluhu SIGXFSZ obnoví před vyhodnocením výsledku.
 * @return Nula při úspěchu, jedna po vypsání porušené podmínky.
 * @post Po úspěchu odstraní pouze soubory v právě vytvořeném testovacím adresáři.
 */
static int test_recording() {
    namespace fs = std::filesystem;
    CHECK(SDL_strcmp(SDL_GetCurrentAudioDriver(),"dummy") == 0);
    auto dir = fs::path("recorder-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(dir));
    Recorder recorder;
    auto finish = [&] {
        auto until = SDL_GetTicks()+4000;
        while (SDL_GetTicks() < until) {
            if (recorder.poll()) return true;
            SDL_Delay(5);
        }
        return false;
    };
    int count=0;
    auto inputs=SDL_GetAudioRecordingDevices(&count);
    CHECK(inputs && count>0);
    const auto physical=inputs[0];
    SDL_free(inputs);
    for (unsigned scenario : {0u,1u,2u}) {
        unsigned channels=scenario ? 2 : 1;
        recorder.device=scenario==2 ? physical : SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
        auto path = dir/fs::u8path("Páska.wav");
        recorder.channels = channels;
        recorder.begin(path.u8string());
        auto until = SDL_GetTicks()+4000;
        while (recorder.frames < 50000 && SDL_GetTicks() < until && !recorder.poll()) SDL_Delay(10);
        if (!recorder.error.empty()) std::fprintf(stderr,"%s\n",recorder.error.c_str());
        CHECK(recorder.frames >= 50000 && recorder.actualRate > 0);
        const auto logical=recorder.logical.load();
        CHECK(logical && logical!=physical);
        CHECK(sendRemoval(recorder,logical,false) && !recorder.disconnected);
        CHECK(sendRemoval(recorder,0,true) && !recorder.disconnected);
        SDL_AudioDeviceID other=1;
        while (other==logical || other==physical) ++other;
        CHECK(sendRemoval(recorder,other,true) && !recorder.disconnected);
        if (channels == 2) {
            CHECK(sendRemoval(recorder,scenario==1 ? logical : physical,true));
            CHECK(recorder.disconnected);
        }
        else recorder.stop = true;
        CHECK(finish() && recorder.error.empty() == (channels == 1));
        if (channels==1) CHECK(sendRemoval(recorder,logical,true) && !recorder.disconnected);
        else CHECK(recorder.error=="Recording input disconnected.");
        std::ifstream input(path,std::ios::binary);
        tape::Bytes bytes(std::istreambuf_iterator<char>(input),{});
        input.close();
        CHECK(bytes.size() == 44+recorder.frames*2*channels);
        auto d = tape_document_open(bytes.data(),(uint32_t)bytes.size(),TAPE_RAW);
        CHECK(d && d->format == TAPE_WAV && d->channels == channels && d->frames == recorder.frames);
        CHECK(d->rate == 48000 && d->bits == 16 && d->entries[0].status == TAPE_OK);
        tape_document_free(d);
        CHECK(!Recorder::recover(bytes));
        auto tagged=bytes;
        tagged.insert(tagged.end(),{'J','U','N','K',4,0,0,0,1,2,3,4});
        for (unsigned i=0;i<4;++i) tagged[4+i]=uint8_t((tagged.size()-8)>>(8*i));
        CHECK(!Recorder::recover(tagged));
        auto stale = bytes;
        std::fill(stale.begin()+4,stale.begin()+8,0);
        std::fill(stale.begin()+40,stale.begin()+44,0);
        stale.push_back(1);
        tape::Bytes copy;
        CHECK(Recorder::recover(stale,&copy) == recorder.frames && copy == bytes);
        stale[34] = 8;
        CHECK(!Recorder::recover(stale,&copy) && copy == bytes);
        recorder.begin(path.u8string());
        CHECK(finish() && !recorder.error.empty() && fs::file_size(path) == bytes.size());
        CHECK(fs::remove(path));
    }
#ifdef TAPEMZ_RECORDER_TEST
    recorder.testWrite=limitedPcm;
    for (unsigned channels:{1u,2u}) for (unsigned tail=0;tail<2*channels;++tail) {
        const auto dest=dir/"partial.wav";
        constexpr unsigned kept=5000;
        remainingPcm=kept*2*channels+tail;
        recorder.channels=channels;
        recorder.begin(dest.u8string());
        CHECK(finish() && recorder.error=="Recording write failed. Check free disk space.");
        CHECK(!remainingPcm && recorder.frames==kept);
        std::ifstream input(dest,std::ios::binary);
        tape::Bytes bytes(std::istreambuf_iterator<char>(input),{});
        input.close();
        CHECK(bytes.size()==44+kept*2*channels && !Recorder::recover(bytes));
        auto doc=tape_document_open(bytes.data(),unsigned(bytes.size()),TAPE_RAW);
        CHECK(doc && doc->format==TAPE_WAV && doc->channels==channels &&
              doc->frames==kept && doc->count==1 && doc->entries[0].status==TAPE_OK);
        tape_document_free(doc);
        CHECK(fs::remove(dest));
    }
    recorder.testWrite=nullptr;
    std::puts("Six simulated full-disk PCM writes verified");
    if (SDL_getenv("TAPEMZ_TEST_LONG")) {
        const auto dest=dir/"capacity.wav";
        constexpr unsigned size=2000u*1024*1024;
        constexpr unsigned count=(size-44)/4;
        recorder.rate=96000;
        recorder.channels=2;
        recorder.testPrefix=[](FILE *file,unsigned capacity)->unsigned {
#ifdef _WIN32
            DWORD returned=0;
            auto handle=reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(file)));
            if (!DeviceIoControl(handle,FSCTL_SET_SPARSE,nullptr,0,nullptr,0,&returned,nullptr)) return capacity;
#else
            (void)file;
#endif
            return capacity-32;
        };
        recorder.begin(dest.u8string());
        CHECK(finish() && recorder.error.empty() && recorder.frames==count);
        CHECK(fs::file_size(dest)==size && count>90*60*96000);
        std::ifstream input(dest,std::ios::binary);
        uint8_t h[44];
        CHECK(input.read(reinterpret_cast<char *>(h),sizeof h));
        input.close();
        auto word=[&](unsigned i){ return h[i]+256u*h[i+1]+65536u*h[i+2]+16777216u*h[i+3]; };
        CHECK(word(4)==size-8 && word(24)==96000 && word(28)==384000 && word(40)==size-44);
        CHECK(fs::remove(dest));
        recorder.testPrefix=nullptr;
        recorder.rate=48000;
        std::puts("Recording stopped and finalized at 2000 MiB");
    }
#endif
#ifdef __linux__
    const auto path=dir/"short.wav";
    struct rlimit original{};
    CHECK(!getrlimit(RLIMIT_FSIZE,&original));
    constexpr unsigned complete=5000;
    constexpr unsigned size=44+4*complete;
    auto limit=original;
    limit.rlim_cur=size+3;
    auto previous=std::signal(SIGXFSZ,SIG_IGN);
    CHECK(previous!=SIG_ERR);
    const int limited=setrlimit(RLIMIT_FSIZE,&limit);
    bool finished=false;
    if (!limited) {
        recorder.channels=2;
        recorder.begin(path.u8string());
        finished=finish();
    }
    const int restored=setrlimit(RLIMIT_FSIZE,&original);
    CHECK(std::signal(SIGXFSZ,previous)!=SIG_ERR);
    CHECK(!limited && !restored && finished && !recorder.error.empty());
    std::ifstream input(path,std::ios::binary);
    tape::Bytes bytes(std::istreambuf_iterator<char>(input),{});
    input.close();
    CHECK(fs::remove(path));
    CHECK(fs::remove(dir));
    if (recorder.frames!=complete || bytes.size()!=size)
        std::fprintf(stderr,"Incomplete recording: %u frames, %zu bytes, %s\n",recorder.frames.load(),bytes.size(),recorder.error.c_str());
    CHECK(recorder.frames==complete && bytes.size()==size && !Recorder::recover(bytes));
    auto doc=tape_document_open(bytes.data(),size,TAPE_RAW);
    CHECK(doc && doc->format==TAPE_WAV && doc->frames==complete && doc->entries[0].status==TAPE_OK);
    tape_document_free(doc);
#else
    std::puts("SKIP: system file size limit requires Linux RLIMIT_FSIZE");
    CHECK(fs::remove(dir));
#endif
    return 0;
}

/**
 * @brief Prověří přichycení a intervaly mezi bloky, zastaveními a značkami i na okrajích signálu.
 * @return Nula při shodě, jinak jedna a diagnostika na stderr.
 * @pre Hlavní vlákno. Test neotevírá zvukové zařízení ani soubory.
 * @post Ověří také shodu vzdáleností, hranice, ticho a nezměněný stav transportu.
 */
static int test_snap() {
    Deck deck;
    tape::Result audio;
    audio.rate=44100;
    audio.data.resize(1000,128);
    std::fill(audio.data.begin()+412,audio.data.begin()+425,64);
    audio.route={{0,0,500,false},{1,500,500,true},{2,500,1000,false}};
    deck.install(std::move(audio));
    deck.cues={{250,350,"A"},{230,230,"B"},{408,408,"C"}};
    CHECK(deck.interval(0)==std::make_pair(0u,230u));
    CHECK(deck.interval(230)==std::make_pair(230u,250u));
    CHECK(deck.interval(349)==std::make_pair(250u,350u));
    CHECK(deck.interval(350)==std::make_pair(350u,408u));
    CHECK(deck.interval(499)==std::make_pair(408u,500u));
    CHECK(deck.interval(500)==std::make_pair(500u,1000u));
    CHECK(deck.interval(UINT32_MAX)==deck.interval(999));
    CHECK(deck.snapPosition(241,10,false)==250 && deck.snapPosition(240,10,false)==230);
    CHECK(deck.snapPosition(348,3,true)==350 && deck.snapPosition(348,1,true)==348);
    CHECK(deck.snapPosition(412,5,true)==408 && deck.snapPosition(413,2,true)==412);
    CHECK(deck.snapPosition(423,2,true)==425 && deck.snapPosition(423,2,false)==423);
    CHECK(deck.snapPosition(499,1,true)==500 && deck.snapPosition(501,1,true)==500);
    CHECK(deck.snapPosition(2,3,true)==0 && deck.snapPosition(999,1,false)==1000);
    CHECK(deck.snapPosition(1001,0,true)==1000 && deck.snapPosition(850,128,true)==850);
    CHECK(!deck.playing && !deck.head && !deck.left && !deck.right);
    deck.install({});
    CHECK(deck.interval(0)==std::make_pair(0u,0u));
    return 0;
}

/** @brief Ověří návrat, opakování, větvení, limit i záměnu relace značek.
 * @pre Hlavní vlákno s inicializovaným SDL.
 * @return Nula při úspěchu, jinak jedna s diagnostikou. Nemění soubory.
 * @throws std::bad_alloc Při nedostatku paměti. */
static int test_cue_history() {
    Deck deck;
    uint64_t version=1;
    CHECK(!deck.travelCues(false,version) && !deck.travelCues(true,version));
    deck.replaceCues({{1,1,"A"},{2,4,"B"}},version);
    const auto saved=version;
    deck.replaceCues({{1,1,"C"},{2,4,"B"}},version);
    const auto newer=version;
    deck.replaceCues({{2,4,"B"}},version);
    CHECK(deck.travelCues(false,version) && version==newer && deck.cues[0].name=="C");
    CHECK(deck.travelCues(false,version) && version==saved && deck.cues[0].name=="A");
    CHECK(deck.travelCues(true,version) && version==newer);
    CHECK(deck.travelCues(false,version) && version==saved);
    deck.replaceCues({},version);
    CHECK(version>newer+1 && !deck.canTravelCues(true));
    for (unsigned i=0;i<20;++i) deck.replaceCues({{i,i,"A"}},version);
    for (unsigned i=0;i<16;++i) CHECK(deck.travelCues(false,version));
    CHECK(deck.cues.at(0).first==3 && !deck.canTravelCues(false));
    CHECK(deck.travelCues(true,version) && deck.cues.at(0).first==4);
    deck.restoreCues({{1,1,"M"}});
    CHECK(!deck.canTravelCues(false) && !deck.canTravelCues(true) && deck.cues.at(0).name=="M");
    return 0;
}

/**
 * @brief Nahraje přes souborový ovladač SDL signál ROM-800 a porovná rozpoznaný program.
 * @param unplug Po přijetí posledního rámce simuluje odebrání vstupu místo běžného zastavení.
 * @pre Hlavní vlákno před inicializací zvuku a zapisovatelná pracovní složka.
 * @return Nula při shodě obou kanálů PCM, hlavičky a všech bajtů programu.
 * Při chybě vypíše diagnostiku, vrátí jednu a ponechá dočasná data pro rozbor.
 * @post Nepřistupuje na fyzické zařízení. Po úspěchu ukončí SDL a smaže vlastní
 * vstup i výstup. Nastavení ovladače SDL platí do konce procesu.
 * @throws std::bad_alloc Nedostatek paměti na vzorky nebo zpracování pásky.
 * @throws std::filesystem::filesystem_error Chyba vytvoření nebo úklidu složky.
 */
static int test_disk_signal(bool unplug) {
    namespace fs=std::filesystem;
    using namespace tape;
    Bytes body(256);
    for (unsigned i=0;i<body.size();++i) body[i]=uint8_t(i);
    auto original=program(nullptr,"SDL TEST",1,0x1200,0x1200,&body);
    Index source(tape_document_open(original.data(),unsigned(original.size()),TAPE_MZF),tape_document_free);
    CHECK(source && source->count==1);
    Progress progress;
    Options write{Target::Wav};
    write.profile="ROM-800-NOMINAL";
    write.rate=48000;
    auto wave=convert(*source,original,write,progress);
    CHECK(wave.error.empty() && wave.data.size()>44 && wave.data[34]==8 && wave.data[22]==1);
    Bytes pcm;
    for (size_t i=44;i<wave.data.size();++i) {
        // Levý kanál obsahuje pásku, pravý je záměrně tichý.
        pcm.insert(pcm.end(),{0,uint8_t(wave.data[i]^128),0,0});
    }
    const auto tick=std::chrono::steady_clock::now().time_since_epoch().count();
    const auto dir=fs::current_path()/("tapemz-signal-"+std::to_string(tick));
    CHECK(fs::create_directory(dir));
    const auto signal=dir/"input.raw",output=dir/fs::u8path("Záznam.wav");
    std::ofstream raw(signal,std::ios::binary);
    raw.write(reinterpret_cast<const char *>(pcm.data()),std::streamsize(pcm.size()));
    raw.close();
    CHECK(raw);
    CHECK(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER,"disk",SDL_HINT_OVERRIDE));
    CHECK(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DISK_INPUT_FILE,signal.u8string().c_str(),SDL_HINT_OVERRIDE));
    CHECK(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DISK_TIMESCALE,"0.1",SDL_HINT_OVERRIDE));
    CHECK(SDL_Init(SDL_INIT_AUDIO));
    CHECK(SDL_strcmp(SDL_GetCurrentAudioDriver(),"disk")==0);
    Recorder recorder;
    recorder.channels=2;
    recorder.rate=48000;
    recorder.begin(output.u8string());
    const auto deadline=SDL_GetTicks()+30000;
    while (recorder.frames<pcm.size()/4 && SDL_GetTicks()<deadline && !recorder.poll()) SDL_Delay(5);
    if (unplug) {
        CHECK(recorder.logical && sendRemoval(recorder,recorder.logical,true) && recorder.disconnected);
    } else recorder.stop=true;
    while (recorder.job.valid() && SDL_GetTicks()<deadline+4000 && !recorder.poll()) SDL_Delay(5);
    CHECK(!recorder.job.valid() && recorder.frames>=pcm.size()/4);
    if (unplug) CHECK(recorder.error=="Recording input disconnected.");
    else CHECK(recorder.error.empty());
    CHECK(recorder.actualChannels==2 && recorder.actualRate==48000);
    SDL_Quit();
    std::ifstream input(output,std::ios::binary);
    Bytes bytes(std::istreambuf_iterator<char>(input),{});
    input.close();
    CHECK(bytes.size()==44+recorder.frames*4 && std::equal(pcm.begin(),pcm.end(),bytes.begin()+44));
    Index recorded(tape_document_open(bytes.data(),unsigned(bytes.size()),TAPE_RAW),tape_document_free);
    CHECK(recorded && recorded->format==TAPE_WAV && recorded->channels==2 && recorded->rate==48000);
    Options read{Target::Decode};
    auto scan=convert(*recorded,bytes,read,progress);
    CHECK(scan.error.empty() && scan.findings.size()==1 && !scan.data.empty());
    Index decoded(tape_document_open(scan.data.data(),unsigned(scan.data.size()),TAPE_RAW),tape_document_free);
    unsigned matched=0;
    CHECK(decoded && checkPrograms(*source,*decoded,-1,matched).empty() && matched==1);
    read.channel=1;
    auto silent=convert(*recorded,bytes,read,progress);
    CHECK(silent.findings.empty() && silent.data.empty());
    CHECK(fs::remove(signal) && fs::remove(output) && fs::remove(dir));
    std::printf("SDL disk (%s): %zu stereo frames verified, one intact program on left, silence on right\n",
                unplug ? "disconnected" : "stopped",pcm.size()/4);
    return 0;
}

/**
 * @brief Zvolí virtuální zvukové zařízení pouze pro proces testu a po testu uvolní SDL.
 * Proměnná TAPEMZ_TEST_SIGNAL vybere souborový vstup místo tichého ovladače dummy.
 * Hodnota unplug vyvolá zkoušku odpojení, jiná hodnota běžné zastavení.
 * @return Nula při úspěchu, jedna při chybě inicializace nebo přehrávání.
 * @pre Proces ještě nezahájil práci se SDL.
 */
int main() {
    if (auto mode=SDL_getenv("TAPEMZ_TEST_SIGNAL")) return test_disk_signal(SDL_strcmp(mode,"unplug")==0);
    CHECK(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    CHECK(SDL_Init(SDL_INIT_AUDIO));
    CHECK(SDL_strcmp(SDL_GetCurrentAudioDriver(), "dummy") == 0);
    int status = test_cue_history();
    if (!status) status = test_snap();
    if (!status) status = test_transport();
    if (!status) status = test_stops();
    if (!status) status = test_output();
    if (!status) status = test_recording();
    SDL_Quit();
    return status;
}

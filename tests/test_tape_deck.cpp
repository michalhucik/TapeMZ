/**
 * @file test_tape_deck.cpp
 * @brief Poslech a záznam přes virtuální zařízení SDL včetně krátkých zápisů PCM a dekódování vstupu, měřítko rozhraní.
 */
#include "tapemz/deck.hpp"
#include "tapemz/desktop_input.hpp"
#include "libs/tape_ops/revision.hpp"
#include <cstdio>
#include <cerrno>
#include <cstring>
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
#include "tapemz/uikit/ui_fonts.h"
#include "tapemz/uikit/ui_scale.h"
#include "imgui.h"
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

/** @brief Najde výstup ovladače dummy.
 * @return Zařízení ze seznamu SDL, při prázdném seznamu nebo jiném ovladači s nulovým id.
 * @pre Inicializovaný zvuk SDL. */
static audio::Device dummyOutput() {
    const char *driver=SDL_GetCurrentAudioDriver();
    auto list=audio::devices(false);
    if (!driver || SDL_strcmp(driver,"dummy") || list.empty()) return {};
    return list.front();
}

/** @brief Vloží do přehrávače sekundu signálu 48 kHz s proměnlivými vzorky.
 * @param deck Přehrávač ve vlastnictví testu.
 * @throws std::bad_alloc Při nedostatku paměti. */
static void load(Deck &deck) {
    tape::Result signal;
    signal.data.resize(48000);
    for (size_t i=0;i<signal.data.size();++i) signal.data[i]=uint8_t(i*7);
    signal.rate=48000;
    signal.route={{0,0,48000,false}};
    deck.install(std::move(signal));
}

/** @brief Odesílání bez relace, bez nastavené linky a s chybějícím zařízením se nezvolí a poslech neovlivní.
 * @pre SDL s ovladačem dummy. @return Nula při shodě, jinak jedna a zpráva na stderr. */
static int send_needs_line() {
    audio::Session session;
    Deck deck;
    load(deck);
    CHECK(deck.target()==Deck::Target::Listen);
    CHECK(!deck.setTarget(Deck::Target::Send) && deck.target()==Deck::Target::Listen);
    CHECK(deck.error=="Set the output to the computer in Settings first.");
    deck.session=&session;
    deck.play();
    CHECK(deck.playing && deck.error.empty());
    CHECK(!deck.setTarget(Deck::Target::Send) && deck.target()==Deck::Target::Listen && deck.playing);
    CHECK(deck.error=="Set the output to the computer in Settings first.");
    session.line.out={"No such output",0,1};
    CHECK(!deck.setTarget(Deck::Target::Send) && deck.target()==Deck::Target::Listen && deck.playing);
    CHECK(deck.error=="Output to the computer is not available." && !session.owner());
    return 0;
}

/** @brief Odesílání zabere linku jen po dobu přehrávání, má úroveň linky a nemění hlasitost poslechu.
 * @pre SDL s ovladačem dummy. @return Nula při shodě, jinak jedna a zpráva na stderr. */
static int send_uses_line() {
    const auto output=dummyOutput();
    CHECK(output.id);
    audio::Session session;
    Deck deck;
    deck.session=&session;
    load(deck);
    deck.monitor(.625f,false);
    deck.play();
    session.line.out=audio::endpoint(output);
    session.line.outLevel=50;
    CHECK(deck.playing && !session.owner() && deck.volume()==.625f);
    CHECK(deck.setTarget(Deck::Target::Send) && !deck.playing && deck.target()==Deck::Target::Send);
    CHECK(deck.error.empty() && !session.owner() && deck.volume()==.5f);
    deck.play();
    CHECK(deck.playing && session.owner()==&deck && deck.volume()==.5f);
    // Ztlumení a hlasitost patří poslechu.
    deck.monitor(.25f,true);
    CHECK(deck.playing && deck.volume()==.5f);
    // Změna nastavení platí od dalšího spuštění.
    session.line.outLevel=75;
    CHECK(deck.volume()==.5f);
    deck.pause();
    CHECK(!deck.playing && !session.owner());
    deck.play();
    CHECK(deck.playing && deck.volume()==.75f);
    deck.seek(47000);
    CHECK(deck.playing && session.owner()==&deck);
    const auto until=SDL_GetTicks()+3000;
    while (deck.playing && SDL_GetTicks()<until) { SDL_Delay(5); deck.update(); }
    CHECK(!deck.playing && deck.head==48000 && deck.error.empty() && !session.owner());
    deck.play();
    CHECK(session.owner()==&deck);
    deck.install({});
    CHECK(!deck.playing && !session.owner());
    CHECK(deck.setTarget(Deck::Target::Listen) && deck.volume()==0.f && deck.gain==.25f && deck.muted);
    return 0;
}

/** @brief Linku drží nejvýš jeden přehrávač, druhý se nespustí. Zánik vlastníka ji uvolní.
 * @pre SDL s ovladačem dummy. @return Nula při shodě, jinak jedna a zpráva na stderr. */
static int send_second_deck_refused() {
    const auto output=dummyOutput();
    CHECK(output.id);
    audio::Session session;
    session.line.out=audio::endpoint(output);
    Deck second;
    second.session=&session;
    load(second);
    CHECK(second.setTarget(Deck::Target::Send));
    {
        Deck first;
        first.session=&session;
        load(first);
        CHECK(first.setTarget(Deck::Target::Send));
        first.play();
        CHECK(first.playing && session.owner()==&first);
        second.play();
        CHECK(!second.playing && !second.error.empty() && second.target()==Deck::Target::Send);
        second.pause();
        CHECK(first.playing && session.owner()==&first);
    }
    CHECK(!session.owner());
    second.play();
    CHECK(second.playing && second.error.empty() && session.owner()==&second);
    return 0;
}

/** @brief Po odpojení linky přehrávání stojí a cíl se nezmění. Zařízení, které je zase v seznamu, použije další Play.
 * Odpojení se týká jen pásky s otevřeným zařízením.
 * @details Ovladač dummy zařízení ze seznamu neodebere, stav po odpojení zastupuje jiný název v nastavení.
 * @pre SDL s ovladačem dummy, jediný příjemce událostí. @return Nula při shodě, jinak jedna a zpráva na stderr. */
static int send_lost_and_back() {
    const auto output=dummyOutput();
    CHECK(output.id);
    int count=0;
    auto inputs=SDL_GetAudioRecordingDevices(&count);
    CHECK(inputs && count>0);
    const auto input=inputs[0];
    SDL_free(inputs);
    audio::Session session;
    session.line.out=audio::endpoint(output);
    Deck deck;
    deck.session=&session;
    load(deck);
    CHECK(deck.setTarget(Deck::Target::Send));
    deck.play();
    CHECK(sendRemoval(deck,output.id,true) && sendRemoval(deck,0,false) && sendRemoval(deck,input,false));
    CHECK(deck.playing && session.owner()==&deck);
    CHECK(sendRemoval(deck,output.id,false));
    CHECK(!deck.playing && !deck.error.empty() && !session.owner());
    CHECK(deck.target()==Deck::Target::Send && !deck.muted);
    session.line.out={"No such output",0,1};
    deck.play();
    CHECK(!deck.playing && deck.error=="Output to the computer is not available.");
    CHECK(!deck.setTarget(Deck::Target::Send) && deck.target()==Deck::Target::Send);
    CHECK(!deck.playing && !session.owner());
    session.line.out=audio::endpoint(output);
    deck.play();
    CHECK(deck.playing && deck.error.empty() && deck.target()==Deck::Target::Send && session.owner()==&deck);
    // Páska, která na zařízení hrála dřív, ale žádné otevřené nemá, odpojení nehlásí.
    deck.install({});
    load(deck);
    CHECK(sendRemoval(deck,output.id,false) && deck.error.empty());
    deck.play();
    CHECK(deck.playing && sendRemoval(deck,output.id,false) && !deck.playing);
    session.line.out={};
    CHECK(deck.setTarget(Deck::Target::Listen));
    deck.play();
    CHECK(deck.playing && deck.error.empty() && deck.volume()==.25f);
    return 0;
}

/** @brief Poslech na výchozím zařízení systému se nespustí, když je tím zařízením linka. Chyba nabídne nastavení.
 * @pre SDL s ovladačem dummy. @return Nula při shodě, jinak jedna a zpráva na stderr. */
static int listen_refuses_line() {
    const auto output=dummyOutput();
    CHECK(output.id && audio::defaultIsLine(output.id));
    audio::Session session;
    session.line.out=audio::endpoint(output);
    Deck deck;
    deck.session=&session;
    load(deck);
    deck.play();
    CHECK(!deck.playing && deck.offersSettings());
    CHECK(deck.error=="Listening would play to the line to the computer. Choose a listening device in Settings.");
    // Přepnout zpět na poslech jde vždy, odmítne se až přehrávání.
    CHECK(deck.setTarget(Deck::Target::Send) && deck.setTarget(Deck::Target::Listen) && deck.error.empty());
    session.line.out={};
    deck.play();
    CHECK(deck.playing && deck.error.empty());
    return 0;
}

/** @brief Odesílání má celý úsek ve frontě hned, zdržení hlavního vlákna ho nepřeruší. Příposlech dostává jen
 * krátké okno a opakování ani skok ho nezavřou.
 * @pre SDL s ovladačem dummy. @return Nula při shodě, jinak jedna a zpráva na stderr. */
static int send_survives_stall() {
    const auto output=dummyOutput();
    CHECK(output.id);
    audio::Session session;
    session.line.out=audio::endpoint(output);
    Deck deck;
    deck.session=&session;
    load(deck);
    CHECK(deck.setTarget(Deck::Target::Send));
    deck.play();
    CHECK(deck.playing);
    SDL_Delay(600); // Déle než 250 ms, které stačí poslechu.
    deck.update();
    CHECK(deck.playing && deck.head>=18000 && deck.error.empty());
    deck.seek(0);
    const int window=48000/4;
    CHECK(session.monitor.start({},0,{SDL_AUDIO_U8,1,48000},.25f).empty());
    session.monitorWanted=true;
    deck.update();
    SDL_Delay(100);
    deck.update();
    CHECK(session.monitor.queued()>0 && session.monitor.queued()<=window);
    deck.seek(24000);
    CHECK(deck.playing && session.monitor.active() && session.monitor.queued()<=window);
    CHECK(session.monitorWanted && deck.error.empty());
    deck.repeat=true;
    deck.seek(40000);
    const auto until=SDL_GetTicks()+3000;
    while (deck.playing && deck.head>=40000 && SDL_GetTicks()<until) { SDL_Delay(5); deck.update(); }
    CHECK(deck.playing && deck.head<40000 && session.monitor.active() && session.monitorWanted && deck.error.empty());
    CHECK(session.owner()==&deck);
    deck.pause();
    CHECK(!session.monitor.active() && !session.owner());
    return 0;
}

/** @brief Obrácení polarity na lince nezmění signál ani export WAV.
 * @pre SDL s ovladačem dummy. @return Nula při shodě, jinak jedna a zpráva na stderr. */
static int send_keeps_signal() {
    const auto output=dummyOutput();
    CHECK(output.id);
    audio::Session session;
    session.line.out=audio::endpoint(output);
    session.line.outInvert=true;
    Deck deck;
    deck.session=&session;
    load(deck);
    const auto samples=deck.signal.data;
    const auto expected=tape::waveClip(deck.signal,0,48000);
    CHECK(deck.setTarget(Deck::Target::Send));
    deck.seek(40000);
    deck.play();
    CHECK(deck.playing);
    const auto until=SDL_GetTicks()+3000;
    while (deck.playing && SDL_GetTicks()<until) { SDL_Delay(5); deck.update(); }
    CHECK(!deck.playing && deck.head==48000 && deck.error.empty());
    CHECK(deck.signal.data.size()==samples.size() && !std::memcmp(deck.signal.data.data(),samples.data(),samples.size()));
    const auto after=tape::waveClip(deck.signal,0,48000);
    CHECK(after.size()==expected.size() && !std::memcmp(after.data(),expected.data(),after.size()));
    return 0;
}

/** @brief Chybějící zařízení pro poslech se ničím nenahradí, dostupné se použije a jeho ztráta poslech zastaví.
 * @pre SDL s ovladačem dummy, jediný příjemce událostí. @return Nula při shodě, jinak jedna a zpráva na stderr. */
static int listen_missing_device() {
    const auto output=dummyOutput();
    CHECK(output.id);
    audio::Session session;
    session.line.listen={"No such output",0,1};
    Deck deck;
    deck.session=&session;
    load(deck);
    deck.play();
    CHECK(!deck.playing && deck.error=="Listening device is not available. Choose one in Settings.");
    session.line.listen=audio::endpoint(output);
    deck.play();
    CHECK(deck.playing && deck.error.empty() && deck.volume()==.25f && !session.owner());
    CHECK(sendRemoval(deck,output.id,false) && !deck.playing && !deck.error.empty());
    CHECK(deck.target()==Deck::Target::Listen);
    deck.play();
    CHECK(deck.playing && deck.error.empty());
    // Zařízení změněné v nastavení se projeví při dalším spuštění.
    deck.pause();
    session.line.listen={"No such output",0,1};
    deck.play();
    CHECK(!deck.playing && !deck.error.empty());
    return 0;
}

#ifdef TAPEMZ_RECORDER_TEST
/** @brief Fronta odesílání vyčerpaná před koncem úseku odesílání zastaví, uvolní linku a ohlásí se.
 * @details Zkouší pojistku nad uměle zkrácenou frontou, běžné odesílání zařadí celý úsek předem.
 * @pre SDL s ovladačem dummy. @return Nula při shodě, jinak jedna a zpráva na stderr. */
static int send_reports_gap() {
    const auto output=dummyOutput();
    CHECK(output.id);
    audio::Session session;
    session.line.out=audio::endpoint(output);
    Deck deck;
    deck.session=&session;
    load(deck);
    CHECK(deck.setTarget(Deck::Target::Send));
    deck.testAhead=4800;
    deck.play();
    CHECK(deck.playing && deck.error.empty());
    SDL_Delay(400);
    deck.update();
    CHECK(!deck.playing && !deck.waiting && deck.head==4800 && !session.owner());
    CHECK(deck.error=="Sending to the computer was interrupted." && !deck.offersSettings());
    deck.testAhead=0;
    deck.play();
    CHECK(deck.playing && deck.head>=4800 && deck.error.empty());
    return 0;
}
#endif

/** @brief Příposlech dostává odesílané vzorky, končí s odesíláním a jeho odmítnutí odesílání nezastaví.
 * @details Ovladač dummy má jediný výstup, příposlech na zařízení linky se proto vždy odmítne. Předávání
 * vzorků zkouší příposlech spuštěný přímo na relaci.
 * @pre SDL s ovladačem dummy. @return Nula při shodě, jinak jedna a zpráva na stderr. */
static int send_monitoring() {
    const auto output=dummyOutput();
    CHECK(output.id);
    audio::Session session;
    session.monitorWanted=true;
    Deck deck;
    deck.session=&session;
    load(deck);
    deck.play();
    CHECK(deck.playing && deck.error.empty() && !session.monitor.active() && session.monitorWanted);
    session.line.out=audio::endpoint(output);
    CHECK(deck.setTarget(Deck::Target::Send));
    deck.play();
    CHECK(deck.playing && session.owner()==&deck && !session.monitor.active());
    CHECK(deck.error=="Monitoring needs a listening device other than the line to the computer.");
    CHECK(!session.monitorWanted);
    // Hlášení příposlechu nesmí přerušit obsluhu konce signálu.
    deck.repeat=true;
    deck.seek(47000);
    deck.error="refused";
    auto until=SDL_GetTicks()+3000;
    while (deck.playing && deck.head>=47000 && SDL_GetTicks()<until) { SDL_Delay(5); deck.update(); }
    CHECK(deck.playing && deck.head<47000);
    deck.repeat=false;
    deck.seek(0);
    CHECK(session.monitor.start({},0,{SDL_AUDIO_U8,1,48000},.25f).empty() && !session.monitor.queued());
    until=SDL_GetTicks()+3000;
    while (!session.monitor.queued() && SDL_GetTicks()<until) { SDL_Delay(5); deck.update(); }
    CHECK(session.monitor.queued()>0 && deck.playing);
    deck.setMonitoring(false);
    CHECK(deck.playing && !session.monitor.active());
    deck.setMonitoring(true);
    CHECK(deck.playing && !deck.error.empty() && !session.monitorWanted);
    CHECK(session.monitor.start({},0,{SDL_AUDIO_U8,1,48000},.25f).empty());
    deck.pause();
    CHECK(!session.monitor.active() && !session.owner());
    // Mimo odesílání se jen zapamatuje přání.
    deck.setMonitoring(true);
    CHECK(session.monitorWanted && !session.monitor.active());
    // Přehrávač, který linku nedrží, cizí příposlech nezastaví.
    CHECK(session.monitor.start({},0,{SDL_AUDIO_U8,1,48000},.25f).empty());
    deck.pause();
    CHECK(session.monitor.active());
    session.monitor.stop();
    // Přepínač je společný: druhá páska příposlech vypne, zapnout ho nad cizí linkou nejde.
    session.monitorWanted=false;
    Deck other;
    other.session=&session;
    load(other);
    CHECK(other.setTarget(Deck::Target::Send));
    deck.seek(0);
    deck.play();
    CHECK(deck.playing && session.owner()==&deck);
    CHECK(session.monitor.start({},0,{SDL_AUDIO_U8,1,48000},.25f).empty());
    session.monitorWanted=true;
    other.setMonitoring(false);
    CHECK(!session.monitorWanted && !session.monitor.active() && deck.playing);
    other.setMonitoring(true);
    CHECK(!session.monitorWanted && !session.monitor.active() && deck.playing && session.owner()==&deck);
    deck.pause();
    other.setMonitoring(true);
    CHECK(session.monitorWanted);
    return 0;
}

/** @brief Změna nastavení za běhu nechá odesílání na otevřeném zařízení i přes opakování a skok, platí až po zastavení.
 * @pre SDL s ovladačem dummy. @return Nula při shodě, jinak jedna a zpráva na stderr. */
static int send_survives_new_settings() {
    const auto output=audio::endpoint(dummyOutput());
    CHECK(output.set());
    audio::Session session;
    session.line.out=output;
    session.line.outLevel=40;
    Deck deck;
    deck.session=&session;
    tape::Result audio;
    audio.data.assign(4800,200);
    audio.rate=48000;
    audio.route={{0,0,4800,false}};
    deck.install(std::move(audio));
    deck.repeat=true;
    CHECK(deck.setTarget(Deck::Target::Send));
    deck.play();
    CHECK(deck.playing);
    session.apply({});
    const auto until=SDL_GetTicks()+500;
    while (SDL_GetTicks()<until) {
        SDL_Delay(5);
        deck.update();
        CHECK(deck.playing && deck.error.empty() && session.owner()==&deck && deck.volume()==.4f);
    }
    deck.seek(100);
    CHECK(deck.playing && deck.error.empty() && session.owner()==&deck && deck.volume()==.4f);
    deck.pause();
    deck.play();
    CHECK(!deck.playing && !session.owner() && deck.offersSettings());
    audio::Line line;
    line.out={"No such output",0,1};
    session.apply(line);
    deck.play();
    CHECK(!deck.playing && deck.offersSettings());
    line.out=output;
    session.apply(line);
    deck.play();
    CHECK(deck.playing && deck.volume()==1);
    deck.pause();
    const int other=0;
    CHECK(session.claim(&other));
    deck.play();
    CHECK(!deck.playing && !deck.error.empty() && !deck.offersSettings());
    return 0;
}

/** @brief Přehraje na linku krátký signál a přečte, co ovladač SDL disk skutečně zapsal.
 * @param file Nový výstupní soubor v existující složce, dřívější obsah se přepíše.
 * @param signal Vzorky U8 mono 48 kHz bez hodnot 127 a 128.
 * @param invert Obrátit polaritu linky.
 * @param change Přehrávat opakovaně 700 ms, během prvního průchodu změnit úroveň i polaritu nastavení
 * a v dalším průchodu skočit na začátek.
 * @param stall Po spuštění nechat přehrávač bez obsluhy tolik milisekund, jako když systém drží hlavní smyčku.
 * @return Levý kanál převedený na U8 bez úvodního a koncového ticha. Prázdný při chybě.
 * @pre Hlavní vlákno, zvuk SDL neinicializovaný. @post Zvuk SDL je ukončený. */
static tape::Bytes sentSamples(const std::filesystem::path &file,const tape::Bytes &signal,bool invert,
                               bool change=false,unsigned stall=0) {
    SDL_AudioSpec spec{};
    {
        audio::Session session;
        Deck deck;
        if (!SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER,"disk",SDL_HINT_OVERRIDE) ||
            !SDL_SetHintWithPriority(SDL_HINT_AUDIO_DISK_OUTPUT_FILE,file.u8string().c_str(),SDL_HINT_OVERRIDE) ||
            !SDL_Init(SDL_INIT_AUDIO)) return {};
        const auto list=audio::devices(false);
        if (SDL_strcmp(SDL_GetCurrentAudioDriver(),"disk") || list.empty()) { SDL_Quit(); return {}; }
        session.line.out=audio::endpoint(list.front());
        session.line.outInvert=invert;
        deck.session=&session;
        tape::Result audio;
        audio.data=signal;
        audio.rate=48000;
        audio.route={{0,0,unsigned(signal.size()),false}};
        deck.install(std::move(audio));
        deck.repeat=change;
        if (deck.setTarget(Deck::Target::Send)) deck.play();
        const bool known=SDL_GetAudioDeviceFormat(list.front().id,&spec,nullptr);
        SDL_Delay(stall);
        if (change) {
            auto line=session.line;
            line.outInvert=!invert;
            line.outLevel=50;
            session.apply(line);
            for (int part=0;part<2;++part) {
                const auto until=SDL_GetTicks()+350;
                while (deck.playing && SDL_GetTicks()<until) { SDL_Delay(5); deck.update(); }
                if (!deck.playing) { spec={}; break; }
                if (part) deck.pause();
                else deck.seek(0);
            }
            if (!deck.error.empty()) spec={};
        }
        const auto until=SDL_GetTicks()+5000;
        while (deck.playing && SDL_GetTicks()<until) { SDL_Delay(5); deck.update(); }
        if (change) {
            if (!known || deck.playing) spec={};
        } else if (!known || deck.playing || deck.head!=signal.size() || !deck.error.empty()) spec={};
    }
    SDL_Quit();
    if (spec.freq!=48000 || spec.channels<1) return {};
    std::ifstream input(file,std::ios::binary);
    const tape::Bytes raw(std::istreambuf_iterator<char>(input),{});
    // Zařízení si formát volí samo podle ovladače.
    int size=0;
    Uint8 *converted=nullptr;
    const SDL_AudioSpec mono{SDL_AUDIO_S16LE,1,48000};
    const auto frame=size_t(SDL_AUDIO_FRAMESIZE(spec));
    if (!SDL_ConvertAudioSamples(&spec,raw.data(),int(raw.size()/frame*frame),&mono,&converted,&size)) return {};
    tape::Bytes samples;
    for (int i=0;i+1<size;i+=2) samples.push_back(uint8_t(converted[i+1]^128));
    SDL_free(converted);
    const auto sound=[](uint8_t value) { return value!=128; };
    const auto first=std::find_if(samples.begin(),samples.end(),sound);
    const auto last=std::find_if(samples.rbegin(),samples.rend(),sound).base();
    return first<last ? tape::Bytes(first,last) : tape::Bytes{};
}

/** @brief Na zařízení linky odejde signál beze změny, s obrácenou polaritou jako 255 - x. Změna úrovně a polarity
 * v nastavení běžící odesílání nezmění ani po opakování a skoku. Zdržení hlavní smyčky v něm neudělá mezeru.
 * @pre Zvuk SDL není inicializovaný, pracovní adresář je zapisovatelný.
 * @return Nula při shodě všech vzorků, jinak jedna a zpráva na stderr. @post Složka testu je smazaná i při chybě. */
static int send_polarity_on_wire() {
    namespace fs=std::filesystem;
    /** @brief Vlastní dočasnou složku testu, smaže ji destruktor. */
    struct Folder {
        fs::path path; /**< Nově vytvořená složka. */
        /** @brief Smaže složku s obsahem, chybu přejde. */
        ~Folder() { std::error_code ignored; fs::remove_all(path,ignored); }
    } folder{fs::current_path()/("tapemz-polarity-"+
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))};
    CHECK(fs::create_directory(folder.path));
    // Nesouměrný průběh bez ticha, 200 ms.
    tape::Bytes signal(9600);
    for (size_t i=0;i<signal.size();++i) signal[i]=uint8_t(i*7%97+(i%5 ? 10 : 140));
    // Ovladač disk hlásí každé otevření jako kritickou zprávu, ve výpisu testu by vypadala jako chyba.
    SDL_LogOutputFunction log=nullptr;
    void *context=nullptr;
    SDL_GetLogOutputFunction(&log,&context);
    SDL_SetLogOutputFunction([](void *,int,SDL_LogPriority,const char *) {},nullptr);
    const auto plain=sentSamples(folder.path/"plain.raw",signal,false);
    const auto inverted=sentSamples(folder.path/"inverted.raw",signal,true);
    const auto changed=sentSamples(folder.path/"changed.raw",signal,false,true);
    tape::Bytes longer(48000);
    for (size_t i=0;i<longer.size();++i) longer[i]=signal[i%signal.size()];
    const auto stalled=sentSamples(folder.path/"stalled.raw",longer,true,false,700);
    SDL_SetLogOutputFunction(log,context);
    CHECK(plain==signal);
    CHECK(stalled.size()==longer.size());
    for (size_t i=0;i<longer.size();++i) CHECK(stalled[i]==255-longer[i]);
    CHECK(inverted.size()==signal.size());
    for (size_t i=0;i<signal.size();++i) CHECK(inverted[i]==255-signal[i]);
    // Průchody oddělené tichem, skok smí průchod uříznout.
    size_t at=0,passes=0;
    for (const auto value:changed) {
        if (value==128) continue;
        if (at==signal.size() || value!=signal[at]) at=0;
        CHECK(value==signal[at]);
        if (!at++) ++passes;
    }
    CHECK(passes>=3);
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

/** @brief Vlastní dočasnou složku zkoušky, smaže ji destruktor. */
struct TestFolder {
    std::filesystem::path path; /**< Nově vytvořená složka, prázdná při chybě. */
    /** @brief Vytvoří složku v pracovním adresáři. @param name Začátek jména. */
    explicit TestFolder(const char *name) {
        auto target=std::filesystem::current_path()/
            (name+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::error_code failed;
        if (std::filesystem::create_directory(target,failed)) path=std::move(target);
    }
    /** @brief Smaže složku s obsahem, chybu přejde. */
    ~TestFolder() { std::error_code ignored; if (!path.empty()) std::filesystem::remove_all(path,ignored); }
};

/** @brief Čeká na konec záznamu. @param recorder Rekordér s běžící úlohou.
 * @return True po převzetí výsledku, false po čtyřech sekundách. */
static bool recorded(Recorder &recorder) {
    const auto until=SDL_GetTicks()+4000;
    while (SDL_GetTicks()<until) {
        if (recorder.poll()) return true;
        SDL_Delay(5);
    }
    return false;
}

/** @brief Čeká na první uložené rámce. @param recorder Rekordér s běžící úlohou.
 * @return True, když úloha běží a něco uložila. */
static bool capturing(Recorder &recorder) {
    const auto until=SDL_GetTicks()+4000;
    while (!recorder.frames && SDL_GetTicks()<until) SDL_Delay(5);
    return recorder.frames && recorder.job.valid();
}

/** @brief Linka patří rekordéru od begin() do převzetí výsledku, i při chybě vstupu a zániku rekordéru.
 * @pre SDL s ovladačem dummy. @return Nula při shodě, jinak jedna a zpráva na stderr. */
static int record_claims_line() {
    TestFolder folder("tapemz-line-");
    CHECK(!folder.path.empty());
    audio::Session session;
    {
        Recorder recorder;
        recorder.session=&session;
        recorder.begin((folder.path/"line.wav").u8string());
        CHECK(session.owner()==&recorder && capturing(recorder) && session.owner()==&recorder);
        // Zavření dialogu běžícímu záznamu linku nevezme.
        recorder.closeDialog();
        CHECK(session.owner()==&recorder && recorder.job.valid());
        recorder.stop=true;
        CHECK(recorded(recorder) && recorder.error.empty() && !session.owner());
        // Obsazený soubor skončí chybou až ve vlákně, linka se uvolní také.
        recorder.begin((folder.path/"line.wav").u8string());
        CHECK(recorded(recorder) && !recorder.error.empty() && !session.owner());
        recorder.begin("");
        CHECK(!recorder.job.valid() && !recorder.error.empty() && !session.owner());
        recorder.begin((folder.path/"left.wav").u8string());
        CHECK(capturing(recorder));
    }
    CHECK(!session.owner());
    return 0;
}

/** @brief Nad linkou jiného vlastníka se záznam nespustí, soubor nevznikne a cizí sonda běží dál.
 * @pre SDL s ovladačem dummy. @return Nula při shodě, jinak jedna a zpráva na stderr. */
static int record_refused_when_busy() {
    TestFolder folder("tapemz-busy-");
    CHECK(!folder.path.empty());
    audio::Session session;
    const int other=0;
    CHECK(session.claim(&other) && session.probe.open(SDL_AUDIO_DEVICE_DEFAULT_RECORDING,false).empty());
    Recorder recorder;
    recorder.session=&session;
    const auto path=folder.path/"busy.wav";
    recorder.begin(path.u8string());
    CHECK(!recorder.job.valid() && recorder.error=="The line to the computer is already in use.");
    CHECK(!std::filesystem::exists(path) && session.owner()==&other && session.probe.active());
    recorder.closeDialog();
    CHECK(session.owner()==&other && session.probe.active());
    session.release(&other);
    recorder.begin(path.u8string());
    CHECK(capturing(recorder) && !session.probe.active() && session.owner()==&recorder);
    recorder.stop=true;
    CHECK(recorded(recorder) && recorder.error.empty() && !session.owner());
    return 0;
}

/** @brief Příposlech dostává nahrávané vzorky ve formátu záznamu a končí s ním. Odmítnutí záznam nezastaví.
 * @pre SDL s ovladačem dummy. @return Nula při shodě, jinak jedna a zpráva na stderr. */
static int record_monitoring() {
    TestFolder folder("tapemz-monitor-");
    CHECK(!folder.path.empty());
    audio::Session session;
    session.monitorWanted=true;
    Recorder recorder;
    recorder.session=&session;
    recorder.begin((folder.path/"on.wav").u8string());
    CHECK(session.monitor.active() && capturing(recorder));
    auto until=SDL_GetTicks()+3000;
    while (!session.monitor.queued() && SDL_GetTicks()<until) SDL_Delay(2);
    CHECK(session.monitor.queued()>0);
    recorder.setMonitoring(false);
    CHECK(!session.monitor.active() && !session.monitorWanted && recorder.job.valid());
    recorder.setMonitoring(true);
    CHECK(session.monitor.active() && session.monitorWanted);
    recorder.stop=true;
    CHECK(recorded(recorder) && recorder.error.empty() && !session.monitor.active() && session.monitorWanted);
    // Poslech na výstupu linky by dělal zpětnou vazbu, odmítne se jen on.
    const auto output=dummyOutput();
    CHECK(output.id);
    session.line.out=session.line.listen=audio::endpoint(output);
    recorder.begin((folder.path/"refused.wav").u8string());
    CHECK(capturing(recorder) && !session.monitor.active() && !session.monitorWanted);
    recorder.stop=true;
    CHECK(recorded(recorder) && recorder.error.empty());
    // Nad cizí linkou jde příposlech jen vypnout.
    const int other=0;
    session.line={};
    CHECK(session.claim(&other) && session.monitor.start({},0,{SDL_AUDIO_S16,2,48000},.25f).empty());
    session.monitorWanted=true;
    recorder.setMonitoring(false);
    CHECK(!session.monitor.active() && !session.monitorWanted);
    recorder.setMonitoring(true);
    CHECK(!session.monitor.active() && !session.monitorWanted);
    return 0;
}

/** @brief Nakreslí jeden snímek dialogu záznamu. @param recorder Rekordér ve vlastnictví zkoušky.
 * @pre Existující kontext ImGui s písmy. */
static void dialogFrame(Recorder &recorder) {
    ImGui::NewFrame();
    ImGui::SetNextWindowSize({520,560});
    ImGui::Begin("Record audio");
    recorder.draw();
    ImGui::End();
    ImGui::Render();
}

/** @brief Otevřený dialog drží linku a měří vstup, zavření obojí ukončí. Bez relace dialog nic neotevírá.
 * @pre SDL s ovladačem dummy, existující kontext ImGui s písmy, jediný příjemce událostí.
 * @return Nula při shodě, jinak jedna a zpráva na stderr. */
static int dialogSteps() {
    const auto inputs=audio::devices(true);
    CHECK(!inputs.empty());
    const auto line=inputs.front();
    {
        Recorder bare;
        dialogFrame(bare);
        CHECK(bare.error.empty() && bare.device==SDL_AUDIO_DEVICE_DEFAULT_RECORDING && !bare.invert);
        bare.closeDialog();
    }
    audio::Session session;
    Recorder recorder;
    recorder.session=&session;
    dialogFrame(recorder);
    CHECK(recorder.device==SDL_AUDIO_DEVICE_DEFAULT_RECORDING && !recorder.invert);
    CHECK(session.owner()==&recorder && session.probe.active() && !session.monitor.active());
    recorder.closeDialog();
    CHECK(!session.owner() && !session.probe.active());
    // Linka je výchozí zdroj, její polarita výchozí volba. Změna platí jen do zavření dialogu.
    session.line.in=audio::endpoint(line);
    session.line.inInvert=true;
    session.monitorWanted=true;
    dialogFrame(recorder);
    CHECK(recorder.device==line.id && recorder.invert && session.probe.active() && session.monitor.active());
    recorder.invert=false;
    dialogFrame(recorder);
    CHECK(!recorder.invert && session.probe.active() && session.monitor.active());
    recorder.closeDialog();
    CHECK(!session.probe.active() && !session.monitor.active() && !session.owner() && session.monitorWanted);
    session.monitorWanted=false;
    dialogFrame(recorder);
    CHECK(recorder.invert);
    // Odpojený vstup se sám znovu neotevírá, nezůstane po něm úroveň ani příposlech.
    const int16_t loud[]={INT16_MAX,INT16_MIN};
    const auto silent=[&] { return !session.meter.peak[0] && !session.meter.hold[0] && !session.meter.clipped; };
    recorder.setMonitoring(true);
    CHECK(session.monitor.active());
    session.meter.feed(loud,1,2);
    CHECK(sendRemoval(session.probe,line.id,true) && session.probe.lost() && !silent());
    dialogFrame(recorder);
    dialogFrame(recorder);
    CHECK(!session.probe.active() && !session.probe.lost() && silent() && !session.monitor.active());
    recorder.setMonitoring(true);
    CHECK(session.monitorWanted && !session.monitor.active());
    recorder.closeDialog();
    recorder.setMonitoring(false);
    // Chybějící vstup zůstane vybraný a nic se místo něj neotevře. Úroveň z dřívějška se neukáže.
    session.line.in={"No such input",0,1};
    session.meter.feed(loud,1,2);
    dialogFrame(recorder);
    CHECK(!recorder.device && !session.probe.active() && !session.owner() && silent());
    TestFolder folder("tapemz-dialog-");
    CHECK(!folder.path.empty());
    const auto path=folder.path/"dialog.wav";
    recorder.begin(path.u8string());
    CHECK(!recorder.job.valid() && !recorder.error.empty() && !std::filesystem::exists(path));
    recorder.closeDialog();
    // Obsazená linka: dialog jen čeká, po uvolnění začne měřit sám.
    session.line.in={};
    const int other=0;
    CHECK(session.claim(&other));
    dialogFrame(recorder);
    CHECK(session.owner()==&other && !session.probe.active());
    recorder.begin(path.u8string());
    CHECK(!recorder.error.empty());
    session.release(&other);
    dialogFrame(recorder);
    CHECK(session.owner()==&recorder && session.probe.active() && recorder.error.empty());
    // Záznam převezme vstup od sondy. Po jeho konci se dialog zavírá a sonda už se neotevře.
    recorder.begin(path.u8string());
    CHECK(!session.probe.active() && capturing(recorder));
    dialogFrame(recorder);
    CHECK(!session.probe.active() && session.owner()==&recorder);
    recorder.stop=true;
    CHECK(recorded(recorder) && recorder.error.empty() && !session.owner() && !session.probe.active());
    return 0;
}

/** @brief Připraví ImGui s písmy programu pro dialogSteps(). @return Výsledek dialogSteps().
 * @pre SDL s ovladačem dummy. */
static int record_dialog() {
    ImGui::CreateContext();
    auto &io=ImGui::GetIO();
    io.DisplaySize={1000,600};
    io.IniFilename=nullptr;
    ui_fonts_load(io.Fonts,TAPEMZ_TEST_FONTS);
    ui_scale_set_monitor(1);
    ui_scale_set_user_percent(100);
    ui_scale_apply_to_imgui();
    unsigned char *pixels=nullptr;
    int w=0,h=0;
    io.Fonts->GetTexDataAsRGBA32(&pixels,&w,&h);
    const int status=dialogSteps();
    ImGui::DestroyContext();
    return status;
}

/** @brief Nahraje soubor virtuálního vstupu ovladačem SDL disk.
 * @param folder Složka se vstupem input.raw (S16LE stereo 48 kHz).
 * @param frames Počet rámců vstupu.
 * @param invert Obrátit polaritu.
 * @param held Převezme podrženou špičku levého kanálu.
 * @return Uložené vzorky bez hlavičky, prázdné při chybě.
 * @pre Hlavní vlákno, zvuk SDL neinicializovaný. @post Zvuk SDL je ukončený. */
static std::vector<int16_t> recordedSamples(const std::filesystem::path &folder,unsigned frames,bool invert,unsigned &held) {
    const auto output=folder/(invert ? "inverted.wav" : "plain.wav");
    bool valid=false;
    if (SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER,"disk",SDL_HINT_OVERRIDE) &&
        SDL_SetHintWithPriority(SDL_HINT_AUDIO_DISK_INPUT_FILE,(folder/"input.raw").u8string().c_str(),SDL_HINT_OVERRIDE) &&
        SDL_Init(SDL_INIT_AUDIO) && !SDL_strcmp(SDL_GetCurrentAudioDriver(),"disk")) {
        audio::Session session;
        Recorder recorder;
        recorder.session=&session;
        recorder.channels=2;
        recorder.invert=invert;
        recorder.begin(output.u8string());
        const auto until=SDL_GetTicks()+5000;
        while (recorder.frames<frames && recorder.job.valid() && SDL_GetTicks()<until) SDL_Delay(5);
        // Konec záznamu měřidlo vynuluje.
        held=session.meter.hold[0];
        recorder.stop=true;
        valid=recorded(recorder) && recorder.error.empty() && recorder.frames>=frames && !session.meter.hold[0];
    }
    SDL_Quit();
    if (!valid) return {};
    std::ifstream input(output,std::ios::binary);
    const tape::Bytes raw(std::istreambuf_iterator<char>(input),{});
    std::vector<int16_t> samples;
    for (size_t i=44;i+1<raw.size() && samples.size()<frames*2;i+=2) samples.push_back(int16_t(raw[i]|raw[i+1]<<8));
    return samples;
}

/** @brief Záznam téhož vstupu s obrácením a bez něj se liší jen znaménkem, měřidlo vidí uložené vzorky.
 * @pre Zvuk SDL není inicializovaný, pracovní adresář je zapisovatelný.
 * @return Nula při shodě všech vzorků, jinak jedna a zpráva na stderr. */
static int record_inverted() {
    TestFolder folder("tapemz-inverted-");
    CHECK(!folder.path.empty());
    // Nesouměrný průběh 200 ms, jediná špička je krajní záporná hodnota.
    constexpr unsigned frames=9600;
    std::vector<int16_t> source(frames*2);
    for (unsigned i=0;i<source.size();++i) source[i]=int16_t(i*37%9001+100);
    source[1000]=INT16_MIN;
    std::ofstream raw(folder.path/"input.raw",std::ios::binary);
    for (auto value:source) raw.put(char(value&255)).put(char(uint16_t(value)>>8));
    raw.close();
    CHECK(raw);
    // Ovladač disk hlásí každé otevření jako kritickou zprávu, ve výpisu testu by vypadala jako chyba.
    SDL_LogOutputFunction log=nullptr;
    void *context=nullptr;
    SDL_GetLogOutputFunction(&log,&context);
    SDL_SetLogOutputFunction([](void *,int,SDL_LogPriority,const char *) {},nullptr);
    unsigned plainPeak=0,invertedPeak=0;
    const auto plain=recordedSamples(folder.path,frames,false,plainPeak);
    const auto inverted=recordedSamples(folder.path,frames,true,invertedPeak);
    SDL_SetLogOutputFunction(log,context);
    CHECK(plain==source && inverted.size()==source.size());
    for (size_t i=0;i<source.size();++i) CHECK(inverted[i]==(source[i]==INT16_MIN ? INT16_MAX : -source[i]));
    CHECK(plainPeak==32768 && invertedPeak==32767);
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
 * @param inverted Vstup má obrácenou polaritu a záznam ji obrací zpět. Dekodér hledá program vždy bez obrácení.
 * @pre Hlavní vlákno před inicializací zvuku a zapisovatelná pracovní složka.
 * @return Nula při shodě obou kanálů PCM, hlavičky a všech bajtů programu.
 * Při chybě vypíše diagnostiku, vrátí jednu a ponechá dočasná data pro rozbor.
 * @post Nepřistupuje na fyzické zařízení. Po úspěchu ukončí SDL a smaže vlastní
 * vstup i výstup. Nastavení ovladače SDL platí do konce procesu.
 * @throws std::bad_alloc Nedostatek paměti na vzorky nebo zpracování pásky.
 * @throws std::filesystem::filesystem_error Chyba vytvoření nebo úklidu složky.
 */
static int test_disk_signal(bool unplug,bool inverted) {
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
    // Po obrácení na vstupu a zpět při záznamu má WAV obsahovat původní průběh.
    auto device=pcm;
    if (inverted) {
        std::vector<int16_t> samples(pcm.size()/2);
        for (auto *bytes:{&device,&pcm}) {
            std::memcpy(samples.data(),bytes==&device ? pcm.data() : device.data(),pcm.size());
            audio::invert(samples.data(),samples.size());
            std::memcpy(bytes->data(),samples.data(),pcm.size());
        }
    }
    const auto tick=std::chrono::steady_clock::now().time_since_epoch().count();
    const auto dir=fs::current_path()/("tapemz-signal-"+std::to_string(tick));
    CHECK(fs::create_directory(dir));
    const auto signal=dir/"input.raw",output=dir/fs::u8path("Záznam.wav");
    std::ofstream raw(signal,std::ios::binary);
    raw.write(reinterpret_cast<const char *>(device.data()),std::streamsize(device.size()));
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
    recorder.invert=inverted;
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
                unplug ? "disconnected" : inverted ? "inverted" : "stopped",pcm.size()/4);
    return 0;
}

/**
 * @brief Zvolí virtuální zvukové zařízení pouze pro proces testu a po testu uvolní SDL.
 * Proměnná TAPEMZ_TEST_SIGNAL vybere souborový vstup místo tichého ovladače dummy.
 * Hodnota unplug vyvolá zkoušku odpojení, inverted záznam obrácené polarity, jiná hodnota běžné zastavení.
 * @return Nula při úspěchu, jedna při chybě inicializace nebo přehrávání.
 * @pre Proces ještě nezahájil práci se SDL.
 */
int main() {
    if (auto mode=SDL_getenv("TAPEMZ_TEST_SIGNAL"))
        return test_disk_signal(SDL_strcmp(mode,"unplug")==0,SDL_strcmp(mode,"inverted")==0);
    CHECK(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    CHECK(SDL_Init(SDL_INIT_AUDIO));
    CHECK(SDL_strcmp(SDL_GetCurrentAudioDriver(), "dummy") == 0);
    int status = test_cue_history();
    if (!status) status = test_snap();
    if (!status) status = test_transport();
    if (!status) status = test_stops();
    for (auto test:{send_needs_line,send_uses_line,send_second_deck_refused,send_lost_and_back,send_keeps_signal,
                    listen_missing_device,listen_refuses_line,send_survives_stall,send_monitoring,
                    send_survives_new_settings,record_claims_line,record_refused_when_busy,
                    record_monitoring,record_dialog})
        if (!status) status = test();
#ifdef TAPEMZ_RECORDER_TEST
    if (!status) status = send_reports_gap();
#endif
    if (!status) status = test_recording();
    SDL_Quit();
    if (!status) status = send_polarity_on_wire();
    if (!status) status = record_inverted();
    return status;
}

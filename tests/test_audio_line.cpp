/**
 * @file test_audio_line.cpp
 * @brief Vyhledání zařízení, obrácení polarity, měřidlo, příposlech, sonda vstupu a vlastnictví linky.
 * Jen ovladače SDL dummy a disk.
 */
#include "tapemz/audio_line.hpp"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

/** @brief Vyhodnotí podmínku právě jednou a při chybě ukončí zkoušku s číslem řádku. */
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "Audio line check failed at %d: %s (%s)\n", __LINE__, #x, SDL_GetError()); return 1; } } while (0)

using audio::Device;
using audio::Endpoint;
using audio::State;

/** @brief Ověří výběr ze seznamu podle názvu, pořadí a počtu bez zapamatovaného stavu.
 * @return Nula při úspěchu, jinak jedna a zpráva na stderr. */
static int test_pick() {
    // pick_by_name
    const std::vector<Device> two={{10,"A",0,1},{11,"B",0,1}};
    auto found=audio::pick(two,Endpoint{"B",0,1});
    CHECK(found.state==State::Ready && found.id==11);
    // pick_duplicates
    const std::vector<Device> same={{20,"X",0,2},{21,"X",1,2}};
    found=audio::pick(same,Endpoint{"X",1,2});
    CHECK(found.state==State::Ready && found.id==21);
    found=audio::pick(same,Endpoint{"X",0,1});
    CHECK(found.state==State::Missing && !found.id);
    // pick_unset
    found=audio::pick(two,Endpoint{});
    CHECK(found.state==State::Unset && !found.id);
    // resolve_without_devices
    found=audio::pick({},Endpoint{"A",0,1});
    CHECK(found.state==State::Missing && !found.id);
    // resolve_is_fresh
    const Endpoint wanted{"A",0,1};
    CHECK(audio::pick(two,wanted).id==10);
    CHECK(audio::pick({{30,"A",0,1}},wanted).id==30);
    CHECK(audio::pick(same,wanted).state==State::Missing);
    return 0;
}

/** @brief Ověří obrácení polarity obou formátů včetně mezí rozsahu a prázdné dávky.
 * @return Nula při úspěchu, jinak jedna a zpráva na stderr. */
static int test_invert() {
    uint8_t bytes[]={0,1,128,255};
    audio::invert(bytes,4);
    CHECK(bytes[0]==255 && bytes[1]==254 && bytes[2]==127 && bytes[3]==0);
    int16_t words[]={-32768,-1,0,32767};
    audio::invert(words,4);
    CHECK(words[0]==32767 && words[1]==1 && words[2]==0 && words[3]==-32767);
    audio::invert(words,0);
    CHECK(words[0]==32767);
    return 0;
}

/** @brief Ověří špičku poslední dávky, podrženou špičku, počítadlo mezí a vynulování.
 * @return Nula při úspěchu, jinak jedna a zpráva na stderr. */
static int test_meter() {
    audio::Meter meter;
    const int16_t loud[]={100,-200,32767,-32768};
    meter.feed(loud,2,2);
    CHECK(meter.peak[0]==32767 && meter.peak[1]==32768);
    CHECK(meter.hold[0]==32767 && meter.hold[1]==32768 && meter.clipped==2);
    const int16_t quiet[]={0,0,0,0};
    meter.feed(quiet,2,2);
    CHECK(!meter.peak[0] && !meter.peak[1]);
    CHECK(meter.hold[0]==32767 && meter.hold[1]==32768 && meter.clipped==2);
    meter.reset();
    CHECK(!meter.peak[0] && !meter.peak[1] && !meter.hold[0] && !meter.hold[1] && !meter.clipped);
    // Mono patří celé do prvního kanálu.
    meter.feed(loud,4,1);
    CHECK(meter.peak[0]==32768 && !meter.peak[1] && meter.clipped==2);
    return 0;
}

/** @brief Ověří seznam virtuálních zařízení a jejich zpětné vyhledání.
 * @pre SDL je inicializované s ovladačem dummy.
 * @return Nula při úspěchu, jinak jedna a zpráva na stderr. */
static int test_devices() {
    for (bool recording:{false,true}) {
        std::string error;
        const auto list=audio::devices(recording,&error);
        CHECK(error.empty() && !list.empty());
        for (const auto &device:list) {
            CHECK(device.id && !device.name.empty() && device.ordinal>=0 && device.ordinal<device.count);
            const auto found=audio::resolve(audio::endpoint(device),recording);
            CHECK(found.state==State::Ready && found.id==device.id);
        }
        CHECK(audio::resolve(Endpoint{"No such device",0,1},recording).state==State::Missing);
        CHECK(audio::resolve(Endpoint{},recording).state==State::Unset);
    }
    return 0;
}

/** @brief Ověří číslování stejně pojmenovaných zařízení a vynechání zařízení bez názvu.
 * @return Nula při úspěchu, jinak jedna a zpráva na stderr. */
static int test_numbered() {
    const auto list=audio::numbered({{1,"X"},{2,"Y"},{3,""},{4,"X"},{5,"X"}});
    CHECK(list.size()==4);
    CHECK(list[0].id==1 && list[0].name=="X" && list[0].ordinal==0 && list[0].count==3);
    CHECK(list[1].id==2 && list[1].name=="Y" && list[1].ordinal==0 && list[1].count==1);
    CHECK(list[2].id==4 && list[2].ordinal==1 && list[2].count==3);
    CHECK(list[3].id==5 && list[3].ordinal==2 && list[3].count==3);
    CHECK(audio::numbered({}).empty());
    return 0;
}

/** @brief Ověří, že popisek rozliší jen stejně pojmenovaná zařízení, i u uloženého zařízení mimo seznam.
 * @return Nula při úspěchu, jinak jedna a zpráva na stderr. */
static int test_label() {
    const auto list=audio::numbered({{1,"X"},{2,"Y"},{3,"X"}});
    CHECK(audio::label(list[0])=="X (1)");
    CHECK(audio::label(list[1])=="Y");
    CHECK(audio::label(list[2])=="X (2)");
    CHECK(audio::label(audio::endpoint(list[2]))=="X (2)");
    CHECK(audio::label(audio::Endpoint{})=="");
    return 0;
}

/** @brief Ověří ovladač skrytého běhu: dummy, disk jen na výslovné přání, odmítnutí už běžícího jiného ovladače.
 * @pre Zvuk SDL není inicializovaný. @return Nula při úspěchu, jinak jedna a zpráva na stderr.
 * @post SDL je ukončené i s upravenou kopií prostředí. */
static int test_virtual_driver() {
    for (const char *asked:{"","no-such-driver","disk"}) {
        auto *environment=SDL_GetEnvironment(); // SDL_Quit() předchozí prostředí zruší.
        CHECK(SDL_SetEnvironmentVariable(environment,"SDL_AUDIO_DRIVER",asked,true));
        CHECK(audio::useVirtualDriver());
        CHECK(SDL_strcmp(SDL_GetCurrentAudioDriver(),SDL_strcmp(asked,"disk") ? "dummy" : "disk")==0);
        // Druhé volání nad jiným běžícím ovladačem ho nesmí přejít.
        CHECK(SDL_SetEnvironmentVariable(environment,"SDL_AUDIO_DRIVER",SDL_strcmp(asked,"disk") ? "disk" : "dummy",true));
        CHECK(!audio::useVirtualDriver());
        SDL_Quit();
    }
    return 0;
}

/** @brief Vloží do fronty SDL odebrání zařízení a všechny události předá příjemci.
 * @tparam Receiver Sonda nebo příposlech s handleEvent().
 * @param receiver Příjemce v hlavním vlákně.
 * @param id Identifikátor údajně odebraného zařízení.
 * @param recording True pro vstup.
 * @return True po vložení a výběru fronty. */
template<class Receiver>
static bool sendRemoval(Receiver &receiver,SDL_AudioDeviceID id,bool recording) {
    SDL_Event event{};
    event.type=SDL_EVENT_AUDIO_DEVICE_REMOVED;
    event.adevice.which=id;
    event.adevice.recording=recording;
    if (!SDL_PushEvent(&event)) return false;
    while (SDL_PollEvent(&event)) receiver.handleEvent(event);
    return true;
}

/** @brief Ověří odmítnutí a spuštění příposlechu a volání z druhého vlákna.
 * @pre SDL je inicializované s ovladačem dummy.
 * @return Nula při úspěchu, jinak jedna a zpráva na stderr. */
static int test_monitor() {
    const auto outputs=audio::devices(false);
    CHECK(!outputs.empty());
    // Ovladač dummy má jediný výstup a ten je zároveň výchozí. Jinou linkou je proto zařízení jiného jména.
    const auto output=outputs[0].id;
    const auto inputs=audio::devices(true);
    CHECK(!inputs.empty() && inputs[0].name!=outputs[0].name);
    const auto line=inputs[0].id;
    const SDL_AudioSpec format{SDL_AUDIO_S16,2,48000};
    const int16_t frames[64]{};
    audio::Monitor monitor;
    CHECK(!monitor.active());
    // monitor_refuses_line
    CHECK(!monitor.start({State::Ready,line},line,format,.25f).empty() && !monitor.active());
    // Chybějící zařízení pro poslech se nenahrazuje výchozím.
    CHECK(monitor.start({State::Missing,0},line,format,.25f)=="Listening device is not available. Choose one in Settings.");
    CHECK(!monitor.active());
    // Výchozí výstup systému, který je sám linkou, se odmítne se stejným hlášením.
    CHECK(audio::sameDeviceName("Card A","Card A") && !audio::sameDeviceName("Card A","Card B"));
    CHECK(!audio::sameDeviceName(nullptr,"A") && !audio::sameDeviceName("A",nullptr));
    CHECK(!audio::sameDeviceName(nullptr,nullptr) && !audio::sameDeviceName("",""));
    CHECK(audio::defaultIsLine(output) && !audio::defaultIsLine(line) && !audio::defaultIsLine(0));
    CHECK(monitor.start({State::Unset,0},output,format,.25f)==
          "Monitoring needs a listening device other than the line to the computer.");
    CHECK(!monitor.active() && !monitor.queued());
    // monitor_default_ok
    CHECK(monitor.start({State::Unset,0},line,format,.25f).empty() && monitor.active());
    monitor.feed(frames,sizeof frames);
    monitor.gain(2.f);
    monitor.gain(-1.f);
    // Odmítnutý start nenechá běžet předchozí příposlech.
    CHECK(!monitor.start({State::Ready,line},line,format,.25f).empty() && !monitor.active());
    monitor.feed(frames,sizeof frames);
    monitor.gain(.5f);
    monitor.stop();
    // Pracovní vlákno dodává vzorky, zatímco hlavní příposlech spouští a zastavuje.
    std::atomic<bool> done{false};
    std::thread worker([&] { while (!done) { monitor.feed(frames,sizeof frames); std::this_thread::yield(); } });
    bool started=true;
    for (int i=0; i<50; ++i) {
        started=monitor.start({State::Unset,0},line,format,.25f).empty() && started;
        monitor.gain(.5f);
        monitor.stop();
    }
    done=true;
    worker.join();
    CHECK(started && !monitor.active());
    monitor.feed(frames,sizeof frames);
    // Deset sekund zvuku najednou: fronta nesmí narůst nad půl sekundy a po zahození v ní zůstane nejnovější zvuk.
    CHECK(monitor.start({State::Unset,0},line,format,.25f).empty());
    const std::vector<int16_t> chunk(2400);
    const int bytes=int(chunk.size()*sizeof chunk[0]),limit=48000*2*2/2;
    int least=limit;
    for (int i=0; i<400; ++i) {
        monitor.feed(chunk.data(),bytes);
        CHECK(monitor.queued()>=0 && monitor.queued()<=limit);
        if (i>=20) least=std::min(least,monitor.queued());
    }
    CHECK(least>limit/4);
    // Přehrávač předává čtvrt sekundy napřed. Ani s další dávkou se nesmí nic zahodit.
    CHECK(monitor.start({State::Unset,0},line,format,.25f).empty());
    const std::vector<int16_t> ahead(size_t(limit)/4);
    monitor.feed(ahead.data(),limit/2);
    monitor.feed(chunk.data(),bytes);
    CHECK(monitor.queued()>limit/4 && monitor.queued()<=limit/2+bytes);
    // Skok v signálu zahodí čekající zvuk, příposlech ale běží dál.
    monitor.clear();
    CHECK(monitor.active() && monitor.queued()==0);
    monitor.feed(chunk.data(),bytes);
    CHECK(monitor.queued()>0);
    // Výchozím zařízením systému linka není, přidané zařízení ani změna formátu tedy příposlech nezastaví.
    for (const auto type:{SDL_EVENT_AUDIO_DEVICE_ADDED,SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED,SDL_EVENT_AUDIO_DEVICE_REMOVED}) {
        SDL_Event event{};
        event.type=type;
        event.adevice.which=output+1000;
        monitor.handleEvent(event);
        CHECK(monitor.active());
    }
    // monitor_survives_removal
    CHECK(monitor.start({State::Ready,output},line,format,.25f).empty());
    CHECK(sendRemoval(monitor,output,true) && sendRemoval(monitor,output+1000,false));
    CHECK(monitor.active());
    CHECK(sendRemoval(monitor,output,false));
    CHECK(!monitor.active());
    CHECK(sendRemoval(monitor,output,false) && !monitor.active());
    return 0;
}

/** @brief Ověří, že linku drží nejvýš jeden vlastník, relace přebírá nastavení a mění hlasitost příposlechu.
 * @pre SDL je inicializované s ovladačem dummy.
 * @return Nula při úspěchu, jinak jedna a zpráva na stderr. */
static int test_session() {
    // claim_single_owner
    audio::Session session;
    const int a=0,b=0;
    CHECK(!session.owner() && !session.claim(nullptr));
    CHECK(session.claim(&a) && !session.claim(&b) && session.claim(&a) && session.owner()==&a);
    session.release(&b);
    CHECK(session.owner()==&a);
    session.release(&a);
    CHECK(!session.owner() && session.claim(&b) && session.owner()==&b);
    audio::Line line;
    line.outLevel=40;
    line.inInvert=true;
    session.apply(line);
    CHECK(session.line==line && session.owner()==&b);
    CHECK(session.monitorGain==.25f && !session.monitorWanted);
    // Hlasitost platí hned pro běžící příposlech, u zastaveného až od dalšího spuštění.
    CHECK(session.monitor.volume()<0);
    session.setMonitorGain(.5f);
    CHECK(session.monitorGain==.5f && session.monitor.start({},0,audio::Probe::format(),session.monitorGain).empty());
    CHECK(session.monitor.volume()==.5f);
    session.setMonitorGain(2);
    CHECK(session.monitorGain==1 && session.monitor.volume()==1);
    session.setMonitorGain(-1);
    CHECK(!session.monitorGain && !session.monitor.volume() && session.monitor.active());
    return 0;
}

/** @brief Příposlech smí zapnout jen držitel linky, u volné linky kdokoli jako přání. Vypnout ho smí každý.
 * @pre SDL je inicializované s ovladačem dummy.
 * @return Nula při úspěchu, jinak jedna a zpráva na stderr. */
static int test_monitor_rule() {
    audio::Session session;
    const int a=0,b=0;
    const SDL_AudioSpec format{SDL_AUDIO_S16,2,48000};
    CHECK(session.mayMonitor(&a) && !session.mayMonitor(nullptr) && !session.monitorOn());
    // Volná linka: jen přání, přepínač se bere jako zapnutý.
    CHECK(!session.setMonitoring(&a,true) && session.monitorWanted && session.monitorOn());
    CHECK(session.claim(&a) && session.mayMonitor(&a) && !session.mayMonitor(&b));
    // Přání nad zabranou linkou zůstává vidět, i když příposlech ještě nehraje, a jde vypnout.
    CHECK(session.monitorOn() && !session.monitor.active());
    CHECK(!session.setMonitoring(&a,false) && !session.monitorOn());
    CHECK(session.setMonitoring(&a,true) && session.monitor.start({},0,format,.25f).empty() && session.monitorOn());
    CHECK(!session.setMonitoring(&b,false) && !session.monitorWanted && !session.monitor.active() && !session.monitorOn());
    CHECK(!session.setMonitoring(&b,true) && !session.monitorWanted);
    CHECK(!session.setMonitoring(nullptr,true) && !session.monitorWanted);
    session.release(&a);
    CHECK(!session.setMonitoring(nullptr,true) && !session.monitorWanted);
    return 0;
}

/** @brief Ověří, že openInput() po sobě vrátí hodnotu nápovědy o zpracování zvuku systémem.
 * @pre SDL je inicializované s ovladačem dummy.
 * @return Nula při úspěchu, jinak jedna a zpráva na stderr. */
static int test_open_input() {
    const char *hint="SDL_AUDIO_DEVICE_RAW_STREAM";
    const SDL_AudioSpec format{SDL_AUDIO_S16,2,48000};
    for (const char *before:{static_cast<const char *>(nullptr),"0"}) {
        if (before) CHECK(SDL_SetHint(hint,before));
        SDL_AudioStream *stream=audio::openInput(SDL_AUDIO_DEVICE_DEFAULT_RECORDING,format);
        CHECK(stream);
        SDL_DestroyAudioStream(stream);
        const char *after=SDL_GetHint(hint);
        CHECK(before ? after && SDL_strcmp(after,before)==0 : !after);
    }
    CHECK(SDL_ResetHint(hint));
    return 0;
}

/** @brief Ověří měřidlo nad vstupem bez záznamu a chování po odpojení zařízení.
 * @pre SDL je inicializované s ovladačem dummy.
 * @return Nula při úspěchu, jinak jedna a zpráva na stderr. */
static int test_probe() {
    audio::Meter meter;
    audio::Probe probe;
    CHECK(!probe.active() && !probe.lost());
    probe.poll(meter,nullptr);
    // probe_meter
    CHECK(probe.open(SDL_AUDIO_DEVICE_DEFAULT_RECORDING,false).empty());
    for (int i=0; i<5; ++i) { SDL_Delay(20); probe.poll(meter,nullptr); }
    CHECK(probe.active() && !probe.lost());
    probe.close();
    CHECK(!probe.active() && !probe.lost());
    // probe_survives_removal
    const auto inputs=audio::devices(true);
    CHECK(!inputs.empty());
    const auto id=inputs[0].id;
    CHECK(probe.open(id,false).empty());
    CHECK(sendRemoval(probe,id,false) && sendRemoval(probe,id+1000,true));
    CHECK(probe.active() && !probe.lost());
    CHECK(sendRemoval(probe,id,true));
    CHECK(!probe.active() && probe.lost());
    meter.reset();
    probe.poll(meter,nullptr);
    CHECK(!probe.active() && probe.lost() && !meter.hold[0]);
    CHECK(probe.open(id,false).empty() && probe.active() && !probe.lost());
    return 0;
}

/** @brief Ověří cestu vzorků sondou přes obrácení polarity do měřidla nad ovladačem disk.
 * Vstupní soubor vzniká vedle spustitelného souboru zkoušky a po ní se smaže.
 * @pre SDL není inicializované.
 * @post Zvukový subsystém je ukončený, ovladač zůstane nastavený na disk.
 * @return Nula při úspěchu, jinak jedna a zpráva na stderr. */
static int test_probe_samples() {
    const char *base=SDL_GetBasePath();
    CHECK(base);
    const auto path=std::filesystem::u8path(std::string(base)+"test_audio_line_input.raw");
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { std::error_code ignored; std::filesystem::remove(path,ignored); }
    } cleanup{path};
    // Samé -32768: po obrácení polarity nejvýš 32767.
    SDL_IOStream *file=SDL_IOFromFile(path.u8string().c_str(),"wb");
    CHECK(file);
    const std::vector<int16_t> input(96000*2,INT16_MIN);
    const size_t bytes=input.size()*sizeof input[0];
    const bool written=SDL_WriteIO(file,input.data(),bytes)==bytes;
    CHECK(SDL_CloseIO(file) && written);
    CHECK(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER,"disk",SDL_HINT_OVERRIDE));
    CHECK(SDL_SetHint(SDL_HINT_AUDIO_DISK_INPUT_FILE,path.u8string().c_str()));
    // Ovladač disk o sobě hlásí do protokolu SDL, do výstupu zkoušky to nepatří.
    SDL_SetLogOutputFunction([](void *,int,SDL_LogPriority,const char *) {},nullptr);
    for (bool inverted:{false,true}) {
        audio::Meter meter;
        {
            audio::Probe probe;
            CHECK(probe.open(SDL_AUDIO_DEVICE_DEFAULT_RECORDING,inverted).empty());
            for (int i=0; i<100 && !meter.hold[0]; ++i) { SDL_Delay(10); probe.poll(meter,nullptr); }
            // Snímek bez nových vzorků špičku poslední dávky nemaže.
            const unsigned expected=inverted ? 32767u : 32768u;
            for (int i=0; i<200; ++i) {
                probe.poll(meter,nullptr);
                CHECK(meter.peak[0]==expected && meter.peak[1]==expected);
            }
        }
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        CHECK(meter.hold[0]==(inverted ? 32767u : 32768u) && meter.hold[1]==meter.hold[0]);
    }
    return 0;
}

/** @brief Zvolí virtuální zvukové zařízení jen pro proces zkoušky a po ní uvolní SDL.
 * @return Nula při úspěchu, jinak jedna.
 * @pre Proces ještě nezahájil práci se SDL. */
int main() {
    CHECK(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER,"dummy",SDL_HINT_OVERRIDE));
    // Bez inicializace zvuku smí přijít seznam nebo chyba, nikdy pád.
    std::string error;
    const auto early=audio::devices(false,&error);
    CHECK(!early.empty() || !error.empty());
    CHECK(SDL_Init(SDL_INIT_AUDIO));
    CHECK(SDL_strcmp(SDL_GetCurrentAudioDriver(),"dummy")==0);
    int status=test_pick();
    if (!status) status=test_numbered();
    if (!status) status=test_label();
    if (!status) status=test_monitor();
    if (!status) status=test_session();
    if (!status) status=test_monitor_rule();
    if (!status) status=test_open_input();
    if (!status) status=test_probe();
    if (!status) status=test_invert();
    if (!status) status=test_meter();
    if (!status) status=test_devices();
    SDL_Quit();
    if (!status) status=test_probe_samples();
    SDL_Quit();
    if (!status) status=test_virtual_driver();
    return status;
}

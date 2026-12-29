/**
 * @file audio_line.hpp
 * @brief Zvuková linka nad SDL: vyhledání zařízení podle názvu, obrácení polarity, měřidlo, příposlech,
 * sonda vstupu a vlastnictví linky jedním uživatelem v procesu.
 */
#pragma once
#include "audio_config.hpp"
#include <SDL3/SDL.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace audio {

/** @brief Zařízení z aktuálního seznamu SDL.
 * @invariant U zařízení z devices() je name neprázdné a 0 <= ordinal < count.
 * id platí jen do odpojení zařízení nebo ukončení zvuku SDL, instance nic neotevírá. */
struct Device {
    SDL_AudioDeviceID id; /**< Identifikátor SDL fyzického zařízení. */
    std::string name; /**< Název v UTF-8 z SDL_GetAudioDeviceName. */
    int ordinal; /**< Pořadí mezi stejně pojmenovanými zařízeními v pořadí seznamu SDL, od 0. */
    int count; /**< Počet stejně pojmenovaných zařízení v seznamu. */
};

/** @brief Očísluje stejně pojmenovaná zařízení. Čistá funkce.
 * @param named Dvojice identifikátoru a názvu v pořadí SDL, pouze vypůjčené. Prázdný název se vynechá.
 * @return Vlastní seznam v témže pořadí s vyplněným ordinal a count.
 * @throws std::bad_alloc Při nedostatku paměti. */
std::vector<Device> numbered(const std::vector<std::pair<SDL_AudioDeviceID,std::string>> &named);

/** @brief Přečte aktuální seznam zařízení SDL. Vždy čte znovu, nic nedrží a zvuk neinicializuje.
 * Zařízení bez názvu vynechá, nedalo by se znovu najít.
 * @param recording True pro vstupy, false pro výstupy.
 * @param error Není-li NULL, při chybě převezme text SDL, jinak se vyprázdní.
 * @return Seznam v pořadí SDL, při chybě prázdný.
 * @pre Volá hlavní vlákno. Bez inicializovaného SDL_INIT_AUDIO skončí chybou.
 * @throws std::bad_alloc Při nedostatku paměti. */
std::vector<Device> devices(bool recording,std::string *error=nullptr);

/** @brief Vytvoří údaje k uložení ze zařízení ze seznamu.
 * @param device Zařízení, pouze vypůjčené.
 * @return Vlastní kopie názvu, pořadí a počtu.
 * @throws std::bad_alloc Při nedostatku paměti. */
Endpoint endpoint(const Device &device);

/** @brief Sestaví popisek uloženého zařízení pro seznam.
 * @param device Zařízení, pouze vypůjčené.
 * @return Název, u stejně pojmenovaných zařízení (count > 1) s pořadím od jedné, například "Line (2)".
 * U nenastaveného zařízení prázdný text.
 * @throws std::bad_alloc Při nedostatku paměti. */
std::string label(const Endpoint &device);

/** @brief Sestaví popisek zařízení ze seznamu, viz label(const Endpoint &).
 * @param device Zařízení, pouze vypůjčené. @return Název, případně s pořadím.
 * @throws std::bad_alloc Při nedostatku paměti. */
std::string label(const Device &device);

/** @brief Zvolí ovladač SDL bez skutečných zařízení a ověří, že na něm zvuk opravdu běží.
 * Použije dummy, nebo disk, když si ho výslovně řekne proměnná prostředí SDL_AUDIO_DRIVER.
 * @return True, když je zvuk inicializovaný na zvoleném ovladači. Při false nesmí volající zvuk použít,
 * SDL_GetCurrentAudioDriver() pak vrací skutečný ovladač nebo NULL.
 * @pre Volá hlavní vlákno dřív, než program zvuk inicializuje.
 * @post Ovladač je zvolený s předností SDL_HINT_OVERRIDE a zvuk zůstane inicializovaný do SDL_Quit(). */
bool useVirtualDriver();

/** @brief Dostupnost uloženého zařízení. */
enum class State {
    Unset, /**< Zařízení není vybrané. */
    Ready, /**< Zařízení je v seznamu. */
    Missing /**< Zařízení je vybrané, ale v seznamu mu nic přesně neodpovídá. */
};

/** @brief Výsledek vyhledání zařízení.
 * @invariant id je nenulové právě ve stavu Ready. */
struct Resolved {
    State state=State::Unset; /**< Dostupnost. */
    SDL_AudioDeviceID id=0; /**< Identifikátor nalezeného zařízení, jinak 0. */
};

/** @brief Najde zařízení v seznamu. Vyžaduje shodu názvu, pořadí i počtu, jiné zařízení nenabízí.
 * Čistá funkce, mezi voláními nic nedrží.
 * @param list Seznam zařízení, pouze vypůjčený.
 * @param wanted Uložené zařízení, pouze vypůjčené.
 * @return Unset pro nevybrané zařízení, Ready s id při shodě, jinak Missing. */
Resolved pick(const std::vector<Device> &list,const Endpoint &wanted);

/** @brief Najde zařízení v právě přečteném seznamu SDL.
 * @param wanted Uložené zařízení, pouze vypůjčené.
 * @param recording True pro vstup, false pro výstup.
 * @return Jako pick(). Selže-li čtení seznamu, vybrané zařízení je Missing.
 * @pre Stejné jako u devices().
 * @throws std::bad_alloc Při nedostatku paměti. */
Resolved resolve(const Endpoint &wanted,bool recording);

/** @brief Obrátí polaritu vzorků U8 na místě (255 - x).
 * @param samples Vypůjčené vzorky, smí být NULL jen při nulovém počtu.
 * @param count Počet vzorků včetně všech kanálů. */
void invert(uint8_t *samples,size_t count);

/** @brief Obrátí polaritu vzorků S16 na místě. Hodnota -32768 přejde na 32767.
 * @param samples Vypůjčené vzorky v pořadí bajtů počítače, smí být NULL jen při nulovém počtu.
 * @param count Počet vzorků včetně všech kanálů. */
void invert(int16_t *samples,size_t count);

/** @brief Špičky vstupu. Zapisuje pracovní vlákno přes feed(), čte hlavní vlákno.
 * @invariant peak a hold jsou v rozsahu 0 až 32768.
 * Jednotlivé údaje jsou atomické, jejich společný stav z jedné dávky zaručený není.
 * feed() smí volat jen jedno vlákno, reset() a čtení kdykoli. */
struct Meter {
    std::atomic<unsigned> peak[2]{}; /**< Špičky kanálů za poslední dávku. */
    std::atomic<unsigned> hold[2]{}; /**< Nejvyšší špičky od reset(). */
    std::atomic<unsigned> clipped{0}; /**< Počet vzorků na hranici rozsahu (-32768 a 32767) od reset(). */
    /** @brief Započte dávku prokládaných vzorků.
     * @param frames Vypůjčené vzorky v pořadí bajtů počítače, smí být NULL jen při nulovém počtu.
     * @param count Počet rámců.
     * @param channels Počet kanálů rámce. Špičky se vedou pro první dva, meze pro všechny.
     * Nula kanálů nic nezmění. U mona je peak druhého kanálu nula. */
    void feed(const int16_t *frames,size_t count,unsigned channels);
    /** @brief Vynuluje špičky, podržené špičky i počítadlo mezí.
     * Souběžná dávka se může započíst ještě před vynulováním i po něm. */
    void reset();
};

/** @brief Porovná názvy dvou zařízení. Čistá funkce.
 * @param first Název v UTF-8 nebo NULL, pouze vypůjčený.
 * @param second Název v UTF-8 nebo NULL, pouze vypůjčený.
 * @return True pro dva neprázdné shodné názvy, jinak false. */
bool sameDeviceName(const char *first,const char *second);

/** @brief Zjistí, zda je právě výchozím výstupem systému výstup linky. Porovnávají se jen názvy, jde tedy
 * o odhad: shodně pojmenovaná zařízení nerozliší a výchozí zařízení se může kdykoli změnit.
 * @param lineOut Fyzický výstup linky, 0 když linka výstup nemá.
 * @return True při shodě názvů, false i když některý název není k dispozici.
 * @pre Zvukový subsystém SDL je inicializovaný, jinak vrací false. */
bool defaultIsLine(SDL_AudioDeviceID lineOut);

/** @brief Uvolnění proudu SDL, které tím zavře i jeho zařízení. */
struct StreamCloser {
    /** @brief Zruší proud. @param stream Vlastněný proud, smí být NULL. */
    void operator()(SDL_AudioStream *stream) const { SDL_DestroyAudioStream(stream); }
};

/** @brief Vlastněný proud SDL. Zrušit ho je nutné před SDL_Quit(). */
using Stream=std::unique_ptr<SDL_AudioStream,StreamCloser>;

/** @brief Příposlech: druhý proud do zařízení pro poslech.
 *
 * Vlákna: start(), stop() a handleEvent() volá hlavní vlákno. feed() smí volat pracovní vlákno souběžně se
 * start(), gain(), stop(), handleEvent(), active() i queued(), proud chrání vnitřní zámek. Konec života
 * objektu s feed() souběžný být nesmí.
 * @invariant Proud existuje právě tehdy, když je příposlech spuštěný. Objekt ho vlastní a musí být zrušený
 * nebo zastavený před SDL_Quit(). */
class Monitor {
public:
    /** @brief Spustí příposlech. Předchozí nejdřív zastaví, i když nový start neuspěje.
     * @param listen Zařízení pro poslech. Unset znamená SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, Missing se
     * ničím nenahrazuje a je chybou. Unset se odmítne i tehdy, když defaultIsLine(lineOut).
     * @param lineOut Fyzický výstup linky, 0 když linka výstup nemá. Poslech na témže zařízení se odmítne,
     * u výchozího zařízení systému jen podle názvu, tedy bez záruky.
     * @param format Formát vzorků, které bude dostávat feed().
     * @param gain Hlasitost 0 až 1, hodnoty mimo rozsah se oříznou.
     * @return Prázdný text při úspěchu, jinak přeložené hlášení nebo text chyby SDL.
     * @post Při neúspěchu active()==false.
     * @note Inicializuje zvukový subsystém SDL, není-li inicializovaný.
     * @throws std::bad_alloc Při nedostatku paměti. */
    std::string start(const Resolved &listen,SDL_AudioDeviceID lineOut,const SDL_AudioSpec &format,float gain);
    /** @brief Zařadí kopii vzorků k přehrání. Mimo start() a stop() nedělá nic.
     * Hodiny vstupu a zařízení pro poslech se rozcházejí. Když by ve frontě čekalo víc než 500 ms zvuku, zahodí se
     * nejstarší část a zůstane posledních 250 ms, zpoždění příposlechu tak neroste bez omezení.
     * @param data Vypůjčené celé rámce ve formátu ze start(), smí být NULL jen při nulové délce.
     * @param bytes Délka v bajtech. Chyba SDL se nehlásí, příposlech jen vynechá. */
    void feed(const void *data,int bytes);
    /** @brief Zahodí nepřehrané vzorky a příposlech nechá běžet, například po skoku v signálu. */
    void clear();
    /** @brief Změní hlasitost běžícího příposlechu, zastavený nechá být.
     * @param value 0 až 1, hodnoty mimo rozsah se oříznou. */
    void gain(float value);
    /** @brief Přečte hlasitost běžícího příposlechu.
     * @return 0 až 1, u zastaveného příposlechu a při chybě SDL záporná hodnota. */
    float volume() const;
    /** @brief Zastaví příposlech, zahodí nepřehrané vzorky a zavře zařízení. Smí se volat opakovaně. */
    void stop();
    /** @brief Zjistí, zda je příposlech spuštěný.
     * @return True od úspěšného start() do stop(), nebo dokud ho nezastaví handleEvent() či checkDefault(). */
    bool active() const;
    /** @brief Vrátí množství zvuku čekajícího ve frontě.
     * @return Bajty ve formátu ze start(), 0 u zastaveného příposlechu, -1 při chybě SDL. */
    int queued() const;
    /** @brief Po odpojení zařízení pro poslech příposlech zastaví. Po přidání, odebrání a změně formátu výstupu
     * zavolá checkDefault().
     * @param event Událost SDL, pouze vypůjčená. Ostatní události ignoruje. */
    void handleEvent(const SDL_Event &event);
    /** @brief Zastaví příposlech na výchozím zařízení systému, když se tím zařízením stala linka.
     * @details SDL nemá událost o změně výchozího zařízení, volá se proto i každý snímek. Platí omezení
     * defaultIsLine(). Příposlech na výslovně zvoleném zařízení nemění.
     * @pre Hlavní vlákno. */
    void checkDefault();
private:
    mutable std::mutex lock; /**< Chrání ostatní členy. */
    Stream stream; /**< Proud do zařízení pro poslech. */
    SDL_AudioDeviceID requested=0; /**< Zařízení, na kterém byl proud otevřen. */
    SDL_AudioDeviceID logical=0; /**< Logické zařízení otevřeného proudu. */
    SDL_AudioDeviceID line=0; /**< Výstup linky zadaný do start(), 0 když linka výstup nemá. */
    int limit=0; /**< Nejdelší fronta v bajtech, 500 ms formátu ze start(). */
    std::vector<uint8_t> recent; /**< Posledních nejvýš 250 ms ze feed(), po zahození se zařadí znovu. Rezervuje start(). */
};

/** @brief Vstup bez záznamu: měřidlo a volitelně příposlech. Všechny metody volá jen hlavní vlákno.
 * @invariant active() a lost() nejsou nikdy true zároveň. Objekt vlastní svůj proud a musí být zrušený
 * nebo zavřený před SDL_Quit(). */
class Probe {
public:
    /** @brief Otevře a spustí vstup ve formátu format() přes openInput(). Předchozí zavře.
     * @param input Fyzické vstupní zařízení nebo SDL_AUDIO_DEVICE_DEFAULT_RECORDING.
     * @param invert True obrátí polaritu vzorků před měřidlem i příposlechem.
     * @return Prázdný text při úspěchu, jinak text chyby SDL.
     * @post lost()==false, při neúspěchu i active()==false.
     * @note Inicializuje zvukový subsystém SDL, není-li inicializovaný.
     * @throws std::bad_alloc Při nedostatku paměti. */
    std::string open(SDL_AudioDeviceID input,bool invert);
    /** @brief Vrátí formát vzorků, které sonda předává příposlechu. @return S16 stereo 48 kHz. */
    static SDL_AudioSpec format() { return {SDL_AUDIO_S16,2,48000}; }
    /** @brief Vyčte nahromaděné vzorky, volá se každý snímek. Zavřená sonda nedělá nic.
     * @param meter Vypůjčené měřidlo, které v té době nesmí plnit jiné vlákno.
     * @param monitor Vypůjčený příposlech nebo NULL. Dostává vzorky po obrácení polarity.
     * Bez nových vzorků měřidlo nemění, špička poslední dávky zůstane.
     * @post Při chybě čtení se sonda zavře a lost()==true. */
    void poll(Meter &meter,Monitor *monitor);
    /** @brief Po odpojení sledovaného vstupu sondu zavře a nastaví lost().
     * @param event Událost SDL, pouze vypůjčená. Ostatní události ignoruje. */
    void handleEvent(const SDL_Event &event);
    /** @brief Zavře vstup a smaže příznak lost(). Smí se volat opakovaně. */
    void close();
    /** @brief Zjistí, zda je vstup otevřený. @return True mezi úspěšným open() a zavřením. */
    bool active() const { return static_cast<bool>(stream); }
    /** @brief Zjistí, zda vstup zanikl sám. @return True po odpojení nebo chybě čtení, do open() a close(). */
    bool lost() const { return gone; }
private:
    /** @brief Zavře proud a nastaví lost(). */
    void drop();
    Stream stream; /**< Proud ze vstupu. */
    SDL_AudioDeviceID requested=0; /**< Zařízení zadané do open(). */
    SDL_AudioDeviceID logical=0; /**< Logické zařízení otevřeného proudu. */
    bool inverted=false; /**< Obracet polaritu. */
    bool gone=false; /**< Viz lost(). */
};

/** @brief Sdílená relace linky. Jedna na proces, vlastní ji stav hlavního okna.
 *
 * Metody relace volá jen hlavní vlákno.
 * @invariant Linku drží nejvýš jeden vlastník. Instance musí být zrušená před SDL_Quit(), nebo mít
 * zavřenou sondu a zastavený příposlech. */
struct Session {
    Line line; /**< Kopie nastavení z Preferences, obnovuje apply(). */
    Meter meter; /**< Měřidlo vstupu linky. */
    Monitor monitor; /**< Příposlech. */
    Probe probe; /**< Vstup bez záznamu. */
    float monitorGain=.25f; /**< Hlasitost příposlechu 0 až 1, neukládá se. Mění ji setMonitorGain(). */
    bool monitorWanted=false; /**< Uživatel chce příposlech, neukládá se. */
    /** @brief Převezme nastavení, volá se po startu a po uložení nastavení. Otevřené proudy nemění.
     * @param next Nové nastavení, pouze vypůjčené.
     * @throws std::bad_alloc Při nedostatku paměti. */
    void apply(const Line &next);
    /** @brief Zabere linku. Vlastníkem je Deck při odesílání, Recorder při záznamu a Settings při tónu
     * a měřidle.
     * @param owner Neprázdný identifikátor žadatele, relace ho jen porovnává.
     * @return True, když linka byla volná nebo ji žadatel už drží, false pro NULL nebo cizího držitele. */
    bool claim(const void *owner);
    /** @brief Uvolní linku. Volání od jiného než vlastníka nic nezmění.
     * @param owner Identifikátor použitý v claim(). */
    void release(const void *owner);
    /** @brief Vrátí vlastníka linky. @return Identifikátor z claim(), NULL když je linka volná. */
    const void *owner() const { return holder; }
    /** @brief Zjistí, zda smí žadatel zapnout příposlech. Vypnout ho smí každý.
     * @param owner Identifikátor žadatele.
     * @return True, když linku drží žadatel nebo je volná, false pro NULL a cizí linku. */
    bool mayMonitor(const void *owner) const { return owner && (!holder || holder==owner); }
    /** @brief Zjistí stav přepínače příposlechu, společný pro přehrávač, záznam i nastavení.
     * @return Přání uživatele. Zda příposlech právě hraje, říká monitor.active(). */
    bool monitorOn() const { return monitorWanted; }
    /** @brief Nastaví hlasitost příposlechu, u běžícího hned. Úroveň linky ani nahrávku nemění.
     * @param value 0 až 1, hodnoty mimo rozsah se oříznou. */
    void setMonitorGain(float value);
    /** @brief Zapíše přání uživatele a vypnutý příposlech hned zastaví. Volá jen hlavní vlákno.
     * @param owner Identifikátor žadatele.
     * @param wanted False platí vždy. True se bez mayMonitor() ignoruje.
     * @return True, když žadatel linku drží a má teď příposlech sám spustit ve svém formátu. */
    bool setMonitoring(const void *owner,bool wanted);
private:
    const void *holder=nullptr; /**< Vlastník linky. */
};

/** @brief Otevře vstup bez zpracování zvuku systémem. Nápovědu SDL_AUDIO_DEVICE_RAW_STREAM nastaví na "1"
 * jen po dobu otevření a potom vrátí předchozí hodnotu. Nápovědu z prostředí nebo s vyšší prioritou nemění.
 * Na SDL před 3.4 se nápověda neuplatní.
 * @param id Fyzické vstupní zařízení nebo SDL_AUDIO_DEVICE_DEFAULT_RECORDING.
 * @param format Formát, ve kterém proud vydává vzorky.
 * @return Pozastavený proud ve vlastnictví volajícího (SDL_DestroyAudioStream), NULL při chybě
 * s textem v SDL_GetError() téhož vlákna.
 * @pre Zvukový subsystém SDL je inicializovaný. Smí volat libovolné vlákno, souběžná volání se řadí. */
SDL_AudioStream *openInput(SDL_AudioDeviceID id,const SDL_AudioSpec &format);

}

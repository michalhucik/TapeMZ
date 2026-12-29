/**
 * @file deck.hpp
 * @brief Přehrávání připravené pásky do poslechu nebo na linku k počítači a ovládání časového výběru.
 */
#pragma once
#include "audio_line.hpp"
#include "libs/tape_ops/session.hpp"
#include <SDL3/SDL.h>
#include <memory>
#include <array>
#include <utility>

/**
 * @brief Transport jedné pásky, obsluhovaný výhradně z hlavního vlákna.
 * @invariant 0 <= head <= queued <= signal.data.size(). Zařízení se zruší před
 * ukončením SDL. Výběr je polouzavřený, shodné meze znamenají celý signál.
 * Při odesílání je přehrávač vlastníkem linky v relaci, vlastníka určuje jeho adresa. Nekopíruje se ani nepřesouvá.
 */
struct Deck {
    /** @brief Kam páska hraje. Volba patří otevřené pásce, neukládá se. */
    enum class Target {
        Listen, /**< Zařízení pro poslech s hlasitostí a ztlumením přehrávače. */
        Send /**< Linka do počítače s úrovní a polaritou z nastavení. */
    };
    /** @brief Založí prázdný přehrávač s cílem Listen, zařízení neotevírá. */
    Deck()=default;
    /** @brief Zavře zařízení a uvolní linku. @pre Relace session, je-li nastavená, ještě žije. */
    ~Deck();
    Deck(const Deck &)=delete;
    Deck &operator=(const Deck &)=delete;

    audio::Session *session=nullptr; /**< Nevlastní, musí přehrávač přežít. NULL znamená jen poslech na výchozím zařízení. */

    /** @brief Jednotka pro popisky osy a hranic výřezu. Měření vychází z indexu vzorku. */
    enum class Unit {
        Auto, /**< Při velkém zvětšení vzorky, jinak minuty a sekundy. */
        Time, /**< Minuty a sekundy s přesností na milisekundy. */
        Seconds, /**< Sekundy se šesti desetinnými místy. */
        Samples, /**< Absolutní index od nuly. */
        Micros, /**< Mikrosekundy zaokrouhlené na nejbližší celé číslo. */
        Cycles /**< T-stavy ZX při frekvenci TZX_DEFAULT_CPU_CLOCK, pouze pro TZX a ZX TAP. */
    };
    Unit unit=Unit::Auto; /**< Uživatelská volba osy pro aktuální dokument. */

    /** @brief Vyjádří absolutní pozici vzorku v jednotkách osy.
     * @param sample Index vzorku nebo poloha za posledním vzorkem.
     * @param rate Vzorkovací frekvence v Hz.
     * @param scale Jednotka, Auto mimo vykreslení použije minuty.
     * @return Vlastněný text bez přípony jednotky, při nulové frekvenci prázdný.
     * @pre Cycles předpokládá časování ZX. Nepoužívá stav přehrávače.
     * @throws std::bad_alloc Při nedostatku paměti. */
    static std::string axisValue(unsigned sample,unsigned rate,Unit scale);

    /** @brief Výřez nad právě instalovaným signálem, nezávislý na poloze hlavy.
     * @invariant Násobek je nejméně jedna, začátek nejvýše délka minus šířka výřezu. */
    struct View {
        unsigned first; /**< Levá hranice ve vzorcích od začátku. */
        unsigned factor; /**< Násobek zvětšení. */
    };
    /** @brief Vrátí aktuální výřez hodnotou, bez vedlejších účinků.
     * @return Pozice a zvětšení aktuálního signálu. */
    View view() const { return {start,zoom}; }

    /** @brief Pozastaví poslech a vrátí předchozí výřez bez zásahu do výběru.
     * @pre Hlavní vlákno GUI.
     * @return False pro prázdnou historii beze změny. Při chybě výstupu zapíše error jako pause().
     * @post Po úspěchu spotřebuje jedinou uloženou polohu. */
    bool back();
    uint64_t generation = 0; /**< Pořadí poslední instalace, včetně uvolnění zvuku. */
    tape::Result signal; /**< Vlastní PCM U8 s mapou výskytů a zastavení. */
    unsigned head = 0; /**< Pozice čtení ve vzorcích. */
    unsigned origin = 0; /**< Pozice návratu po Stop ve vzorcích. */
    unsigned left = 0; /**< První vzorek výběru. */
    unsigned right = 0; /**< Pozice za posledním vzorkem výběru. */
    bool playing = false; /**< Probíhá přehrávání. */
    bool waiting = false; /**< Čeká na pokračování po příkazu Stop na pásce. */
    bool repeat = false; /**< Opakovat výběr. */
    bool muted=false; /**< Při ztlumení ponechat gain, na proud SDL použít nulu. */
    float gain = 0.25f; /**< Hlasitost poslechu, nemá vliv na výstupní PCM. */
    std::string error; /**< Chyba zařízení, prázdná při úspěchu. */
#ifdef TAPEMZ_RECORDER_TEST
    /** @brief Jen testovací cíl: nejdelší fronta odesílání ve vzorcích místo celého úseku, 0 bez omezení. */
    unsigned testAhead=0;
#endif
    bool settingsRequested=false; /**< Uživatel zvolil Open Settings u chyby linky. Hlavní okno požadavek převezme a smaže. */

    /** @brief Zjistí, zda chybu v error vyřeší nastavení zvuku.
     * @return True pro nenastavený a chybějící výstup linky a pro poslech, který by hrál na linku. */
    bool offersSettings() const { return !error.empty() && error==settingsHint; }

    std::vector<tape::Cue> cues; /**< Body WAV nezávislé na právě poslouchaném kanálu. */

    /** @brief Nahradí seznam značek jedním vratným krokem a zruší větev vpřed.
     * @param next Ověřené značky téže nahrávky, nejvýše 4096 názvů do 255 bajtů.
     * @param version Aktuální nenulové číslo verze dokumentu WAV, po změně nové unikátní číslo.
     * @pre Výhradní přístup v hlavním vlákně, čítač verzí není vyčerpán.
     * @post Zachová nejvýše 16 kroků, zvuk, hlavu ani výběr nemění.
     * @throws std::bad_alloc Při nedostatku paměti před změnou dokumentu. */
    void replaceCues(std::vector<tape::Cue> next,uint64_t &version);

    /** @brief Načte značky z ověřené relace jako nový výchozí stav.
     * @param next Převzaté body a oblasti stejné nahrávky.
     * @pre Hlavní vlákno, dokument bez neuložených změn.
     * @post Zruší obě větve historie, ponechá čítač verzí. Neprovádí I/O. */
    void restoreCues(std::vector<tape::Cue> next) noexcept;

    /** @brief Ověří dostupnost kroku historie značek bez vedlejších účinků.
     * @param forward True pro opakování, false pro návrat.
     * @return True právě pro dostupný krok. Volat v hlavním vlákně. */
    bool canTravelCues(bool forward) const noexcept {
        return forward ? cueCursor<cueHistory.size() : cueCursor!=0;
    }

    /** @brief Vymění aktuální značky za sousední stav bez alokace.
     * @param forward True pro opakování, false pro návrat.
     * @param version Číslo aktuální verze WAV, po úspěchu identita cílového stavu.
     * @pre Výhradní přístup v hlavním vlákně.
     * @return False na konci historie beze změny. Při úspěchu nemění zvuk ani výběr. */
    bool travelCues(bool forward,uint64_t &version) noexcept;

    /**
     * @brief Nabídne pojmenování výběru nebo bodu a úpravu uložených značek.
     * @param version Číslo verze WAV pro vratnou úpravu značek.
     * @throws std::bad_alloc Při nedostatku paměti.
     * @return true při změně seznamu, false při procházení nebo neplatném vstupu.
     * @pre Aktivní panel ImGui a platný signál WAV se stejnou délkou jako značky.
     * @post Volba značky přesune hlavu a pozastaví poslech.
     */
    bool annotations(uint64_t &version);

    /**
     * @brief Vytvoří index prvních výskytů a jejich počtů, převezme nový signál a zavře starý výstup.
     * @pre Hlavní vlákno. Trasa pochází z převodníku, indexy jsou menší než 262144.
     * @throws std::invalid_argument Při překročení limitu indexu nebo neplatném rozsahu trasy.
     * @throws std::bad_alloc Při nedostatku paměti na index, původní stav zůstane beze změny.
     * @param next Vlastněná úspěšná syntéza s platnými rozsahy a nenulovou frekvencí.
     * @post Zvýší generation, hlava i výběr jsou na začátku, historie výřezů je prázdná. Zařízení se otevře až při poslechu.
     */
    void install(tape::Result next);

    /** @brief Vyhledá čas prvního průchodu bez procházení opakování smyček.
     * @param index Fyzický index zdrojové položky.
     * @param count Nepovinný výstup počtu průchodů, při nenalezení nula.
     * @pre Hlavní vlákno, trasa nezměněná od install().
     * @return Vypůjčený výskyt do další instalace nebo zániku přehrávače, jinak NULL.
     * @post Přehrávání a poloha hlavy se nemění. */
    const tape::Occurrence *firstVisit(unsigned index,unsigned *count=nullptr) const;

    /**
     * @brief Spustí přehrávání od hlavy, případně od začátku výběru.
     * @pre Hlavní vlákno, trasa v pořadí syntézy se vzestupnými nebo stejnými počátky.
     * @post Při chybě nebo bez dat zůstane zastaveno. Chyba zařízení je v error.
     * Každý Stop od aktuální pozice vyžaduje samostatné pokračování i na shodném vzorku.
     * Stop přesně na konci výběru je mimo výběr. Při poslechu celku platí i koncový Stop.
     * @details Zařízení se pokaždé vyhledá v nastavení. Nenastavený poslech použije výchozí zařízení systému,
     * chybějící zařízení se ničím nenahradí. Je-li tím výchozím zařízením linka, poslech se nespustí.
     * Send zabere linku a podle session->monitorWanted spustí příposlech.
     * Drží-li linku někdo jiný, nespustí se. Úroveň a polarita linky platí ve stavu při spuštění až do zastavení.
     * Odmítnutý příposlech ohlásí v error, monitorWanted vypne a odesílání nezastaví.
     * Opakování a skok za běhu zůstanou na otevřeném zařízení i se stejnou úrovní a polaritou, změněné
     * nastavení platí až po zastavení a novém spuštění. Také příposlech při nich zůstane otevřený.
     */
    void play();

    /** @brief Nastaví hlasitost poslechu, aniž se změní vzorky nebo časová osa.
     * @param level Lineární zesílení v intervalu 0 až 1, hodnoty mimo rozsah se omezí.
     * @param silence True pro ztlumený poslech se zachováním nové hodnoty level.
     * @pre Hlavní vlákno a konečná hodnota level.
     * @post Platí i pro příští otevření zařízení, na odesílání nemá vliv. Při selhání SDL ukončí poslech a vyplní error. */
    void monitor(float level,bool silence);

    /** @brief Přečte účinnou hlasitost cíle: při poslechu včetně ztlumení, při odesílání úroveň linky.
     * @pre Hlavní vlákno.
     * @return Hlasitost živého proudu SDL nebo nastavení pro příští otevření. Při chybě SDL záporná hodnota. */
    float volume() const;

    /** @brief Vrátí zvolený cíl. @return Volba uživatele, platí i po odpojení zařízení. */
    Target target() const { return aim; }

    /** @brief Zastaví přehrávání a přepne cíl. Zařízení se otevře až při přehrávání, linka se zabere také až tehdy.
     * @param next Nový cíl. Opakovaná volba téhož cíle nic nemění, jen po odpojení znovu vyhledá zařízení.
     * @pre Hlavní vlákno.
     * @return True po přepnutí. False a důvod v error, když Send nejde, protože linka není nastavená nebo její
     * zařízení chybí. Cíl i přehrávání pak zůstanou beze změny. Chybějící zařízení pro poslech ohlásí až play().
     * @throws std::bad_alloc Při nedostatku paměti. */
    bool setTarget(Target next);

    /** @brief Zapne nebo vypne příposlech odesílaného signálu. Přepínač je společný všem páskám relace.
     * @param wanted False příposlech zastaví vždy, i když linku drží někdo jiný. True ho při odesílání této pásky
     * hned spustí, u volné linky si jen zapamatuje přání pro příští odesílání. Bez relace a při zapínání nad
     * linkou, kterou drží někdo jiný, se nestane nic.
     * @pre Hlavní vlákno.
     * @post Když příposlech nejde spustit, je důvod v error a monitorWanted zůstane false, odesílání pokračuje. */
    void setMonitoring(bool wanted);

    /** @brief Reaguje na zánik výstupu, který má tato páska otevřený, ostatní události vynechá.
     * @param event Vypůjčená událost ze smyčky SDL.
     * @pre Hlavní vlákno před dalším update().
     * @post Přeruší přenos, uvolní proud i linku a zakáže přechod na náhradní zařízení, cíl zůstane.
     * Další play() zařízení znovu vyhledá podle uloženého názvu, po opětovném připojení tedy hraje dál. */
    void handleEvent(const SDL_Event &event);

    /**
     * @brief Pozastaví zvuk, zahodí přednačtené vzorky, uvolní linku a zastaví její příposlech. Nemění výběr.
     * @post Hlava zůstane na poslední odebrané pozici. Při chybě zavře zařízení.
     */
    void pause();

    /**
     * @brief Posune hlavu, obnoví platnost příkazů Stop v cíli a zneplatní starou frontu.
     * @param sample Cílový vzorek, ořízne se na rozsah signálu.
     * @post Při běhu obnoví poslech, při chybě zůstane stát.
     */
    void seek(unsigned sample);

    /**
     * @brief Pozastaví poslech a zobrazí nalezený úsek ve výřezu s okrajem.
     * @param first První vybraný rámec.
     * @param last První nezahrnutý rámec.
     * @pre Volat na vlákně GUI. Neplatný nebo obrácený rozsah ignoruje.
     * @post U platného rozsahu stojí hlava na jeho začátku. Změnu výřezu lze vrátit přes back().
     */
    void selectRange(unsigned first, unsigned last);

    /**
     * @brief Doplní frontu do nejbližšího zastavení nebo konce výběru a předá zvuk příposlechu.
     * @details Poslech má napřed 250 ms. Odesílání má ve frontě hned celý úsek, protože systém může hlavní smyčku
     * zastavit na libovolnou dobu, například při tažení okna, a mezera v signálu by nahrávání v počítači zkazila.
     * Příposlech dostává samostatně 250 ms napřed.
     * @pre Volat pravidelně z hlavního vlákna.
     * @post Aktualizuje head, při chybě nastaví error a zastaví přehrávání. Vyčerpanou frontu odesílání před koncem
     * úseku nedoplní, odesílání zastaví a ohlásí. Je to pojistka, po zařazení celého úseku nastat nemá.
     */
    void update();

    /**
     * @brief Vykreslí ovládání transportu v běžícím snímku ImGui.
     * @return Index položky pod hlavou po uživatelském skoku, jinak -1.
     * @details Předchozí a další přechází také na značky a oba okraje oblastí nahrávky.
     * @post Tlačítko reproduktoru přepíná ztlumení, hlasitost a poslech se mění pouze v této instanci.
     * Přepínač cíle v úzké liště ukazuje jen ikony. U cíle Send je ztlumení nedostupné a místo hlasitosti je
     * úroveň linky, přepínač příposlechu a při dostatku místa jeho hlasitost.
     * Chybu z error zobrazí po uzavření jiných dialogů a smaže až po potvrzení.
     */
    int controls();

    /** @brief Najde sousední hranice přehrávaných bloků a uživatelských značek.
     * @param sample Index vzorku, na konci nebo mimo rozsah se použije poslední vzorek.
     * @pre Hlavní vlákno, platná trasa seřazená podle času. Značky mohou být neuspořádané.
     * @return Polouzavřený interval obsahující daný vzorek. Hranice patří úseku vpravo.
     * Prázdný signál vrátí dvojici nul. Rozsah, hlava i přehrávání zůstanou beze změny. */
    std::pair<unsigned,unsigned> interval(unsigned sample) const;

    /** @brief Vybere nejbližší značku nebo hranici bloku, v detailu případně hranu signálu.
     * @param sample Požadovaná pozice včetně konce zvuku.
     * @param radius Přípustná odchylka na každou stranu v počtu vzorků.
     * @param edges Hledat také překročení střední úrovně v okruhu nejvýše 128 vzorků.
     * @pre Platný signál se seřazenými nepřekrývajícími se výskyty, hlavní vlákno.
     * @return Pozice uvnitř signálu, při shodě vzdáleností dřívější. Bez kandidátů
     * vstup omezený délkou signálu. Nemění výběr ani přehrávání. */
    unsigned snapPosition(unsigned sample,unsigned radius,bool edges) const;

    /**
     * @brief Vykreslí zvuk, polohu, výběr a mapu bloků.
     * @param compact Zobrazit zde opakování a hlasitost nebo stav odesílání, pokud se nevejdou dolů do lišty.
     * Hlasitost příposlechu je zde při odesílání vždy.
     * @param format Formát vstupu pro rozlišení zdroje a syntézy. Jen TZX a TAP nabízejí přepočet na takty ZX.
     * @return Index po kliknutí na čas nebo -1 bez změny či při prázdném signálu.
     * @pre Aktivní panel ImGui. Gesta upravují výběr, poslech a měřítko.
     * @details Dvojklik vybere úsek mezi sousedními značkami nebo hranicemi trasy.
     * @post Tažení hranice zachová protější okraj. Alt dočasně vypíná přichycení.
     * Escape při tažení vrátí výběr a hlavu před gesto, přehrávání zůstane zastavené.
     * Přesné zadání platí až po potvrzení obou platných hranic.
     */
    int draw(bool compact=false,TapeFormat format=TAPE_RAW);

    /**
     * @brief Vyhledá první výskyt záznamu, pokud přehrávání stojí.
     * @param index Fyzická položka indexu, bez výskytu se nic nezmění.
     */
    void locate(unsigned index);

private:
    /** @brief Alternativní stav seznamu před krokem vlevo od kurzoru nebo po kroku vpravo.
     * @invariant Vlastní právě jeden seznam stejné nahrávky a jeho nenulové číslo verze. */
    struct CueState {
        std::vector<tape::Cue> items; /**< Všechny body a oblasti v původním pořadí. */
        uint64_t id; /**< Verze používaná i při asynchronním uložení relace. */
    };
    std::vector<CueState> cueHistory; /**< Nejvýše 16 kroků bez zvukových dat. */
    size_t cueCursor=0; /**< Počet provedených kroků v historii. */
    uint64_t cueSerial=1; /**< Nejvyšší přidělená verze, nikdy neklesá při návratu. */
    /** @brief Odkaz do vlastní trasy. Při nulovém počtu není první pozice platná. */
    struct Visits {
        unsigned first=0; /**< Pořadí prvního průchodu v trase od nuly. */
        unsigned count=0; /**< Počet průchodů včetně případných zastavení. */
    };
    std::vector<Visits> visits; /**< Podle fyzického indexu, prázdné při uvolnění zvuku. */
    /** @brief Zobrazí posuvník hlasitosti na dostupnou šířku, při ztlumení mění jen předvolbu.
     * @pre Hlavní vlákno, uvnitř okna ImGui s volným místem.
     * @post Chyba proudu SDL zastaví poslech a nastaví error. */
    void volumeSlider();

    Target aim=Target::Listen; /**< Viz target(). */
    SDL_AudioDeviceID deviceId=SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK; /**< Naposledy vyhledané zařízení cíle. Konkrétní se nikdy nepřesměruje. */
    SDL_AudioDeviceID streamId=0; /**< Logické ID otevřeného proudu pro rozpoznání jeho odpojení. */
    bool outputLost=false; /**< Otevřené konkrétní zařízení zmizelo a play() ho zatím znovu nenašlo. Přepínač cíle pak nemá volbu. */
    bool inverted=false; /**< Obracet odesílané dávky, stav nastavení při spuštění, do zastavení se nemění. */
    float sendGain=1; /**< Úroveň odesílání 0 až 1, stav nastavení při spuštění, do zastavení se nemění. */
    std::vector<uint8_t> flipped; /**< Obrácená kopie poslední dávky, signal se nemění. */

    /** @brief Připraví vzorky k odeslání se zvolenou polaritou.
     * @param first První vzorek. @param count Počet vzorků uvnitř signálu.
     * @return Vypůjčené vzorky platné do dalšího volání nebo změny signálu. @throws std::bad_alloc Při nedostatku paměti. */
    const uint8_t *batch(unsigned first,unsigned count);

    /** @brief Přesune hlavu bez zastavení a zneplatní frontu i dosažené příkazy Stop.
     * @param sample Cílový vzorek, ořízne se na rozsah signálu. @pre Fronta SDL je prázdná a přehrávání stojí. */
    void place(unsigned sample);

    /** @brief Provede play(). @param resume True při pokračování běžícího přehrávání po skoku nebo opakování,
     * zařízení, úroveň a polarita se pak z nastavení znovu nečtou. */
    void launch(bool resume);

    /** @brief Vrátí uložené zařízení cíle. @param next Cíl. @return Kopie z relace, bez ní nenastavené zařízení. */
    audio::Endpoint destination(Target next) const;

    /** @brief Vyhledá zařízení cíle v aktuálním seznamu SDL, stav přehrávače kromě error nemění.
     * @param next Cíl. @param id Převezme identifikátor, u nenastaveného poslechu výchozí zařízení systému.
     * @return True při nálezu, jinak false a důvod v error.
     * @note Inicializuje zvukový subsystém SDL, není-li inicializovaný. */
    bool find(Target next,SDL_AudioDeviceID &id);

    /** @brief Pozastaví zvuk jako pause().
     * @param keep True před bezprostředním launch(true): linka i příposlech zůstanou, jak jsou.
     * @return False, když proud selhal a byl zavřen, linka je pak uvolněná vždy. */
    bool halt(bool keep=false);

    /** @brief Zavře proud a uvolní linku. Polohu ani volby nemění, smí se volat opakovaně. */
    void close();

    /** @brief Uvolní linku a zastaví její příposlech, pokud ji drží tento přehrávač. */
    void releaseLine();

    /** @brief Spustí příposlech odesílaného signálu, neúspěch popíše v error a zruší monitorWanted.
     * @pre Přehrávač drží linku a deviceId je její výstup. */
    void startMonitor();

    /** @brief Nakreslí přepínač cíle. Po odpojení není zvolený žádný, dokud play() nebo nová volba zařízení nenajde.
     * @param icons True pro ikony s nápovědou místo popisků.
     * @pre Hlavní vlákno, v panelu nebo liště s vlastním rozsahem ID. */
    void targetSwitch(bool icons);

    /** @brief Nakreslí úroveň linky a na stejném řádku tlačítko příposlechu. Barva odlišuje probíhající odesílání.
     * Zapnout příposlech nejde, dokud linku drží někdo jiný, vypnout ho jde vždy.
     * @param compact True pro tlačítko příposlechu jen s ikonou.
     * @pre Hlavní vlákno, zvolený cíl Send a nastavená relace. */
    void sendingStatus(bool compact);

    char cueName[256]{}; /**< Rozpracovaný jednořádkový popisek v UTF-8. */
    std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)> device{nullptr, SDL_DestroyAudioStream}; /**< Zvukový proud včetně zařízení SDL. */
    std::string settingsHint; /**< Poslední chyba, kterou vyřeší nastavení linky, viz offersSettings(). */
    unsigned queued = 0; /**< Pozice za posledním vzorkem ve frontě. */
    unsigned monitored = 0; /**< Pozice za posledním vzorkem předaným příposlechu při odesílání. */
    bool primed = false; /**< Od spuštění už se něco zařadilo, prázdná fronta pak znamená přerušení. */
    unsigned boundary = 0; /**< Nejbližší pozice zastavení. */
    size_t stopAfter = 0; /**< Pořadí za nejbližším příkazem Stop, nula pro běžný konec rozsahu. */
    size_t nextOccurrence = 0; /**< První nezpracovaný výskyt po posledním dosaženém Stop, při skoku se vynuluje. */
    std::array<View,32> history{}; /**< Posledních 32 výřezů, od nejstaršího po nejnovější. */
    size_t views=0; /**< Počet platných výřezů, po instalaci signálu nula. */

    /** @brief Omezí požadovaný výřez na signál a při změně uloží dosavadní pozici.
     * @param first Požadovaný začátek ve vzorcích.
     * @param factor Zvětšení, nula se nahradí jedničkou.
     * @pre Hlavní vlákno. Bez signálu je výřez nulový se zvětšením jedna.
     * @post Při plné historii zahodí nejstarší polohu. Nemění hlavu ani výběr. */
    void setView(unsigned first,unsigned factor);
    unsigned zoom = 1; /**< Zvětšení výřezu. */
    unsigned start = 0; /**< Začátek výřezu ve vzorcích. */
    unsigned anchor = 0; /**< Pevný okraj aktuálního tahu myši. */
    bool dragging=false; /**< Probíhá gesto, které může Escape zrušit. */
    unsigned oldLeft=0; /**< Levá mez před zahájením gesta. */
    unsigned oldRight=0; /**< Pravá mez před zahájením gesta. */
    unsigned oldHead=0; /**< Hlava před zahájením gesta. */
    char exactFirst[32]{}; /**< Rozepsané číslo prvního vzorku bez dopadu na výběr. */
    char exactEnd[32]{}; /**< Rozepsaná hranice za posledním vzorkem v dialogu přesného výběru. */

    /** @brief Zavře vadný proud, uvolní linku a uloží poslední chybu SDL. Nevyžaduje otevřený proud. */
    void failed();
    /** @brief Vrátí aktuální fyzické pořadí od nuly, mimo signál -1. Bez vedlejších účinků.
     * @return Při čekání index právě dosaženého Stop, jinak index aktuálního záznamu nebo -1. */
    int current() const;
};

/**
 * @file deck.hpp
 * @brief Poslech připravené pásky a ovládání časového výběru.
 */
#pragma once
#include "libs/tape_ops/session.hpp"
#include <SDL3/SDL.h>
#include <memory>
#include <array>
#include <utility>

/**
 * @brief Transport jedné pásky, obsluhovaný výhradně z hlavního vlákna.
 * @invariant 0 <= head <= queued <= signal.data.size(). Zařízení se zruší před
 * ukončením SDL. Výběr je polouzavřený, shodné meze znamenají celý signál.
 */
struct Deck {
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
     */
    void play();

    /** @brief Nastaví hlasitost poslechu, aniž se změní vzorky nebo časová osa.
     * @param level Lineární zesílení v intervalu 0 až 1, hodnoty mimo rozsah se omezí.
     * @param silence True pro ztlumený poslech se zachováním nové hodnoty level.
     * @pre Hlavní vlákno a konečná hodnota level.
     * @post Platí i pro příští otevření zařízení. Při selhání SDL ukončí poslech a vyplní error. */
    void monitor(float level,bool silence);

    /** @brief Přečte účinnou hlasitost včetně ztlumení.
     * @pre Hlavní vlákno.
     * @return Hlasitost živého proudu SDL nebo nastavení pro příští otevření. Při chybě SDL záporná hodnota. */
    float volume() const;

    /** @brief Vybere výchozí poslech nebo konkrétní fyzický výstup této pásky.
     * @param id Platné ID fyzického zařízení přehrávání SDL nebo SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK.
     * @pre Hlavní vlákno, pro konkrétní výstup inicializovaný zvuk SDL.
     * @return True po výběru. Při neplatném ID false, beze změny přehrávání.
     * @post Změna cíle zastaví proud. Nový fyzický výstup je ztlumený, při návratu
     * se obnoví hlasitost běžného poslechu. Žádné automatické přehrání ani zápis do předvoleb. */
    bool selectOutput(SDL_AudioDeviceID id);

    /** @brief Vrátí cílové ID, i když byl výstup odpojen.
     * @return Výchozí konstanta nebo ID vybraného fyzického zařízení pro tuto relaci SDL. */
    SDL_AudioDeviceID output() const { return outputId; }

    /** @brief Reaguje na zánik právě používaného výstupu, ostatní události vynechá.
     * @param event Vypůjčená událost ze smyčky SDL.
     * @pre Hlavní vlákno před dalším update().
     * @post Přeruší přenos, uvolní proud a zakáže přechod na náhradní zařízení.
     * Po ztrátě konkrétního cíle je třeba znovu zvolit výstup. */
    void handleEvent(const SDL_Event &event);

    /**
     * @brief Pozastaví zvuk a zahodí přednačtené vzorky. Nemění výběr.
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
     * @brief Doplní krátkou frontu do nejbližšího zastavení nebo konce výběru.
     * @pre Volat pravidelně z hlavního vlákna.
     * @post Aktualizuje head, při chybě nastaví error a zastaví přehrávání.
     */
    void update();

    /**
     * @brief Vykreslí ovládání transportu v běžícím snímku ImGui.
     * @return Index položky pod hlavou po uživatelském skoku, jinak -1.
     * @details Předchozí a další přechází také na značky a oba okraje oblastí nahrávky.
     * @post Tlačítko reproduktoru přepíná ztlumení, hlasitost a poslech se mění pouze v této instanci.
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
     * @param compact Zobrazit zde opakování a hlasitost, pokud se nevejdou dolů do lišty.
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

    SDL_AudioDeviceID outputId=SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK; /**< Při přímé volbě nikdy nepřesměruje na jiný výstup. */
    SDL_AudioDeviceID streamId=0; /**< Logické ID otevřeného proudu pro rozpoznání jeho odpojení. */
    bool outputLost=false; /**< Konkrétní zařízení zmizelo. Nové otevření vyžaduje ruční volbu. */
    bool savedMute=false; /**< Ztlumení výchozího poslechu před přepnutím na přímý výstup. */
    float savedGain=.25f; /**< Hlasitost výchozího poslechu před přepnutím na přímý výstup. */

    /** @brief Nabídne cíle přehrávání podle aktuálního seznamu SDL a úroveň pro zkoušku výběru.
     * @pre Aktivní panel signálu na vlákně GUI.
     * @post Enumeruje pouze při otevření seznamu. Chybu SDL ukáže v seznamu.
     * Volba mění pouze přehrávač otevřené pásky a může ukončit poslech. */
    void outputControls();

    char cueName[256]{}; /**< Rozpracovaný jednořádkový popisek v UTF-8. */
    std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)> device{nullptr, SDL_DestroyAudioStream}; /**< Zvukový proud včetně zařízení SDL. */
    unsigned queued = 0; /**< Pozice za posledním vzorkem ve frontě. */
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

    /** @brief Zavře vadný proud a uloží poslední chybu SDL. Nevyžaduje otevřený proud. */
    void failed();
    /** @brief Vrátí aktuální fyzické pořadí od nuly, mimo signál -1. Bez vedlejších účinků.
     * @return Při čekání index právě dosaženého Stop, jinak index aktuálního záznamu nebo -1. */
    int current() const;
};

/**
 * @file tape_ops.hpp
 * @brief Převody pásky, časová mapa a diagnostika bez závislosti na GUI.
 */
#pragma once
#include "libs/tape_document/tape_document.h"
#include "libs/wav_analyzer/wav_analyzer_types.h"
#include <atomic>
#include <array>
#include <cstdint>
#include <string>
#include <map>
#include <vector>

namespace tape {

/** @brief Vlastněná posloupnost bajtů souboru nebo vzorků PCM. */
using Bytes = std::vector<uint8_t>;

/** @brief Formát cílového souboru při zachování frekvence a kanálů. */
enum class Container {
    Wave, /**< Pracovní kopie WAV v paměti. */
    Flac, /**< Bezeztrátový celočíselný FLAC do 24 bitů. */
    Aiff, /**< AIFF nebo AIFC podle reprezentace vzorků. */
    Au /**< Sun/NeXT AU. */
};

/** @brief Druh operace nad fyzickým pořadím nebo trasou přehrávače. */
enum class Target {
    Audio,  /**< Přehrání do paměti s mapou výskytů a zastavení. */
    Wav,    /**< Lineární soubor WAVE, PCM 8 bitů mono. */
    Tmz,    /**< Kontejner TapeMZ! včetně případných rozšíření MZ. */
    Tzx,    /**< Kontejner ZXTape! bez bloků rozšíření MZ. */
    Tap,    /**< Extrakce původních dat standardních bloků ZX. */
    Mzt,    /**< Klasický MZT bez časování. */
    UniCmt, /**< MZT s hlavičkami rychlosti. */
    Import, /**< Načtení zvukového kontejneru do pracovního WAV. */
    Decode, /**< Analýza vybraného intervalu WAV na bloky TMZ a zprávu. */
    Duration /**< Délka a trasa syntézy bez uložení PCM, jen pro páskové obrazy. */
};

/**
 * @brief Parametry převodu. Vlastní své texty, po předání úloze se nemění.
 * @invariant Rozsah je jedna položka nebo celý dokument, frekvence je v Hz.
 */
struct Options {
    Target target = Target::Audio; /**< Výsledný formát. */
    unsigned rate = 44100; /**< Frekvence syntézy. */
    unsigned pause = 1000; /**< Pauza v ms při importu souborových formátů. */
    std::string profile = "UNICMT"; /**< Zapisovač při importu MZF a MZT. */
    unsigned bd = 0; /**< Rychlost Intercopy a Pezik, nula pro výchozí. */
    bool loader = true; /**< Předzavaděč TurboCopy. */
    bool verifyAudio = false; /**< U zvukového exportu MZF a MZT porovnat zpětně dekódované programy. */
    bool upgrade = false; /**< Při exportu TMZ převést podporované bloky v1.0 na 46h. */
    bool invert = false; /**< Opačná polarita výsledného signálu. */
    int single = -1; /**< Fyzický index izolované položky, -1 pro celou pásku. */
    Container container = Container::Wave; /**< Kontejner výstupu pro cíl Wav. */
    unsigned from = 0; /**< První rámec WAV. */
    unsigned to = 0; /**< Rámec za koncem výřezu, nula značí konec WAV. */
    unsigned channel = 0; /**< Kanál zdrojového WAV, nula pro levý. */
    bool recoverHeader = false; /**< Povolit obnovu hlavičky. */
    bool recoverBody = false; /**< Povolit obnovu těla programu. */
    bool recoverBsd = false; /**< Povolit obnovu částí BSD. */
    bool schmitt = false; /**< Použít hysterezi. */
    bool exact = false; /**< Použít naměřené délky pulzů. */
    bool keepUnknown = false; /**< Zachovat neznámé úseky. */
    bool dc = true; /**< Odstranit stejnosměrnou složku pro dekódování. */
    bool highpass = true; /**< Použít horní propust pro dekódování. */
    bool normalize = true; /**< Normalizovat pracovní kopii signálu. */
    std::map<unsigned,unsigned> choices{}; /**< Fyzický index 28h na pořadí vybrané větve od nuly, stejné pro každý průchod. */
    float threshold = 0.1f; /**< Symetrický práh detekce. */
    float tolerance = 0.2f; /**< Relativní tolerance tónu. */
    int machine = -1; /**< Informativní typ stroje TMZ, -1 bez značky. */
    int gap = -1; /**< Délka úvodních tónů ROM a UniCMT, -1 výchozí, 0 krátká, 1 plná. */
    int numerator = 2; /**< Čitatel poměru TurboCopy od 1 do 9. */
    int denominator = 1; /**< Jmenovatel od 1 do 9, výsledný poměr musí být v rozsahu 1/2 až 3. */
    int speed = 0; /**< Rychlost MZ800EMU-CMT dle en_CMTSPEED, nula výchozí. */
    std::array<int,4> pulses{470,494,240,278}; /**< Vlastní pulzy emulátoru v µs, LONG H/L a SHORT H/L. */
    /** @brief Ověří meze rozšířených parametrů před zúžením na typy registru.
     * @return True pro platný stroj, úvodní tóny, poměr, rychlost a délky. Nic nemění. */
    bool validTiming() const;
};

/**
 * @brief Jedna položka nabídky Select, vlastní zobrazený text.
 * @invariant Posun je znaménkový a vztahuje se k indexu bloku nabídky.
 */
struct Branch {
    int offset; /**< Relativní posun v počtu bloků, i mimo rozsah při vadném vstupu. */
    std::string name; /**< Popis s náhradou netisknutelných a neznámých znaků. */
};

/**
 * @brief Rozebere jednu nabídku TZX bez úpravy původních dat.
 * @param data Vypůjčený blok od ID 28h včetně, může být NULL.
 * @param size Velikost dostupné oblasti v bajtech.
 * @return Vlastní seznam voleb nebo prázdný seznam při vadné struktuře.
 * @throws std::bad_alloc Nedostatek paměti.
 */
std::vector<Branch> branches(const uint8_t *data,unsigned size);

/**
 * @brief Souvislá oblast těla se shodným původem, bez odkazů na analyzátor.
 * @invariant Oblasti nálezu v pořadí vyplní celé tělo bez překryvu.
 */
struct Origin {
    unsigned first; /**< První bajt těla od nuly. */
    unsigned last; /**< Pozice za posledním bajtem těla. */
    unsigned source; /**< Hodnota en_WAV_BYTE_SOURCE, nezávislá na hodnotě bajtu. */
};

/**
 * @brief Mezera nebo překryv v pokrytí nahrávky.
 * @invariant Rozsah leží v analyzovaném výběru a má nenulovou délku.
 */
struct Interval {
    unsigned first; /**< První absolutní rámec. */
    unsigned last; /**< Absolutní pozice za posledním rámcem. */
    bool overlap; /**< Více nálezů ve stejném čase, jinak žádný. */
};

/**
 * @brief Diagnostika jednoho nalezeného záznamu WAV v souřadnicích zdroje.
 * @invariant [begin,end) je odhad odpovídajícího výřezu v původním WAV.
 * Pole textů a dat vlastní položka. Žádné závislosti na životnosti dekodéru.
 */
struct Finding {
    unsigned pass = 1; /**< Pořadí analýzy od jedné, ve které tento záznam vznikl. */
    unsigned channel = 0; /**< Kanál zdrojové nahrávky od nuly pro tento nález. */
    unsigned begin = 0; /**< První vzorek. */
    unsigned end = 0; /**< Pozice za posledním vzorkem. */
    std::string name; /**< Název programu. */
    std::string format; /**< Rozpoznaná rodina záznamu. */
    std::string header; /**< Výsledek kontroly součtu hlavičky. */
    std::string body; /**< Výsledek kontroly součtu těla. */
    std::string recovery; /**< Stav rekonstrukce. */
    unsigned recovered = 0; /**< Počet dekódovaných bajtů při obnově. */
    unsigned expected = 0; /**< Očekávaný počet bajtů při obnově. */
    double shortUs = 0; /**< Délka krátkého pulzu v µs, nula pro neznámou. */
    double longUs = 0; /**< Délka dlouhého pulzu v µs, nula pro neznámou. */
    bool copy2 = false; /**< Použita druhá kopie. */
    bool damaged = false; /**< Zjištěné poškození. */
    bool raw = false; /**< Neklasifikovaný signál. */
    bool headerCopy = false; /**< Hlavička pochází z druhé kopie. */
    bool sizeRepaired = false; /**< Délka byla dopočtena. */
    unsigned differences = 0; /**< Počet neshod kopií. */
    unsigned filled = 0; /**< Počet doplněných nul. */
    unsigned copied = 0; /**< Počet bajtů z druhé kopie těla. */
    std::vector<Origin> origins; /**< Rozsahy těla s doloženým zdrojem, mimo MZF prázdné. */
    Bytes block; /**< Samostatný blok TMZ včetně ID. Prázdný při chybě sestavení. */
};

/**
 * @brief Jeden průchod zdrojovou položkou. Úsek [begin, end) je v PCM vzorcích.
 * @invariant stop znamená bod bez zvuku. Index odkazuje na původní dokument.
 */
struct Occurrence {
    unsigned index; /**< Původní index položky od nuly. */
    unsigned begin; /**< První vzorek. */
    unsigned end; /**< Pozice za posledním vzorkem. */
    bool stop; /**< Při přehrávání vyžaduje ruční pokračování. */
};

/**
 * @brief Zaváděcí tón detekovaný před dekódováním souborů.
 * @invariant Absolutní rozsah [first,last) leží ve zkoumaném výřezu.
 */
struct Leader {
    unsigned first; /**< Začátek v rámcích původní nahrávky. */
    unsigned last; /**< Konec v rámcích původní nahrávky. */
    unsigned count; /**< Počet půlperiod. */
    double average; /**< Průměrná délka v mikrosekundách. */
    double deviation; /**< Směrodatná odchylka v mikrosekundách. */
    en_WAV_LEADER_OUTCOME outcome; /**< Rozhodnutí hlavního průchodu ještě před doplňkovým hledáním. */
    en_WAV_ANALYZER_ERROR error; /**< Chyba pokusu, případně WAV_ANALYZER_OK i při neúspěchu bez diagnózy. */
    unsigned added; /**< Počet záznamů získaných v tomto pokusu včetně částečných. */
};

/** @brief Vlastněná diagnostika přesně těch pulzů, které obdržel dekodér. */
struct Diagnostics {
    std::vector<Leader> tones; /**< Všechny detekované tóny včetně nevyužitých. */
    std::vector<float> bins; /**< Počty po intervalech od minimum, do 2 ms nad minimum. */
    std::vector<double> centers; /**< Středy maxim v mikrosekundách. */
    std::vector<double> thresholds; /**< Odhady prahů v mikrosekundách. */
    double minimum = 0; /**< Začátek histogramu v mikrosekundách. */
    double width = 0; /**< Šířka intervalu histogramu v mikrosekundách. */
    unsigned outside = 0; /**< Pulzy mimo zobrazený rozsah. */
};

/** @brief Minimum a maximum neprázdného úseku PCM U8, low <= high. */
struct Peaks {
    uint8_t low; /**< Nejmenší hodnota vzorku včetně. */
    uint8_t high; /**< Největší hodnota vzorku včetně. */
};

/**
 * @brief Výsledek bez vypůjčených ukazatelů, lze přenést mezi vlákny.
 * @invariant Při chybě není žádný částečný soubor k vydání.
 */
struct Result {
    Bytes data; /**< Audio obsahuje vzorky U8, Duration ponechá prázdné pole, ostatní cíle hotový soubor. */
    std::vector<Peaks> envelope; /**< Strom mezí nad skupinami 128 vzorků U8, mimo náhled prázdný. */
    std::vector<Occurrence> route; /**< Pořadí přehrávání zvukového výstupu. */
    std::vector<unsigned> upgraded; /**< Zdrojové indexy převedené na 46h. */
    std::vector<unsigned> legacy; /**< Zdrojové indexy ponechané ve starším formátu. */
    std::vector<unsigned> omitted; /**< Vynechané fyzické položky při extrakci. */
    std::vector<std::string> warnings; /**< Konkrétní důvody ztrát nebo změn. */
    std::string error; /**< Prázdný text znamená úspěch. */
    unsigned rate = 0; /**< Skutečná frekvence výstupu, u dat nula. */
    unsigned frames = 0; /**< Počet rámců zvukového souboru před zapouzdřením nebo délka syntézy pro Duration. */
    unsigned verified = 0; /**< Počet shodných programů před první odchylkou při zpětné kontrole. */
    std::string verificationError; /**< Neprázdná při nedokončené nebo neúspěšné kontrole zvuku. */
    unsigned pulses = 0; /**< Počet pulzů z analyzéru WAV. */
    unsigned leaders = 0; /**< Počet zaváděcích tónů z analyzéru WAV. */
    std::vector<Options> passes; /**< Nastavení průchodů včetně přesných mezí, první je základ pro opakované výřezy. */
    unsigned scanFirst = 0; /**< První rámec pokrytí všech nálezů, mimo dekódování nula. */
    unsigned scanLast = 0; /**< Rámec za koncem pokrytí v původním WAV. */
    unsigned retries = 0; /**< Počet začleněných výřezů. Histogram a pulzy patří jen poslednímu běhu. */
    std::vector<Interval> intervals; /**< Úseky mimo nálezy a jejich překryvy. */
    Diagnostics diagnostics; /**< Podklady pro histogram a inspekci tónů. */
    std::vector<Finding> findings; /**< Rozpoznané a zachované neznámé úseky WAV. */
    double peak = 0; /**< Absolutní špička zdrojového kanálu. */
    double dc = 0; /**< Průměrná hodnota zdrojového kanálu. */
    unsigned clipped = 0; /**< Počet vzorků na hranici rozsahu. */
    std::vector<unsigned> blockSources; /**< U převodu do TMZ, TZX, TAP, MZT nebo UniCMT jeden fyzický index vstupního záznamu od nuly na každý vydaný blok. Nová hlavička CMTSPEED odkazuje na blok programu s příslušným časováním. Nevyjadřuje shodu bajtů ani původ časování. Při chybě a u jiných převodů prázdné. */
    Bytes exportJson; /**< Volitelná zpráva náhledu souboru, připravená před předáním výsledku GUI. */
};

/**
 * @brief Porovná v pořadí všechny programy MZF včetně 128 bajtů hlavičky.
 * @param source Původní MZF nebo MZT s platnými vypůjčenými daty.
 * @param decoded Index zpětně dekódované pásky s živými daty.
 * @param single Index programu v originálu nebo -1 pro všechny. CMTSPEED se neporovnává.
 * @param[out] matched Počet zcela shodných záznamů před první odchylkou.
 * @return Prázdný řetězec při úplné shodě, jinak důvod a případně pozice prvního rozdílu.
 * @throws std::bad_alloc Nedostatek paměti. Funkce nemění oba indexy.
 */
std::string checkPrograms(const TapeDocument &source,const TapeDocument &decoded,int single,unsigned &matched);

/**
 * @brief Zapouzdří přesný úsek hotového poslechového PCM jako samostatný WAV.
 * @param signal Platný výsledek Audio ve formátu mono U8, po dobu čtení neměnný.
 * @param first První rámec od nuly.
 * @param last První nezahrnutý rámec, nejvýše délka připraveného signálu.
 * @return Vlastní obraz WAV bez změny polarity či hlasitosti. Neobsahuje zastavení pásky.
 * @throws std::runtime_error Neplatné meze, velikost nad 256 MiB nebo chyba zápisu.
 * @throws std::bad_alloc Nedostatek paměti. Funkce nemění stav přehrávače.
 */
Bytes waveClip(const Result &signal,unsigned first,unsigned last);

/**
 * @brief Sdílený stav jediného výpočtu. Vytváří se vždy nový před spuštěním.
 * @invariant Obsluha smí kdykoli nastavit cancel, ostatní pole zapisuje jen výpočet.
 */
struct Progress {
    bool immediate=false; /**< Při obsazeném převodníku ihned selhat. Nastavit před spuštěním a dále neměnit. */
    std::atomic<bool> cancel{false}; /**< Přerušit mezi bloky nebo při čtení pulzů. */
    std::atomic<unsigned> entry{0}; /**< Poslední zpracovaný index od nuly. */
    std::atomic<unsigned> samples{0}; /**< Zatím připravené vzorky. */
};

/**
 * @brief Změří skutečné meze vzorků bez vynechání krátkých špiček.
 * @param signal Náhled U8 s neměnnými daty a příslušným stromem nebo bez stromu.
 * @param first První zahrnutý vzorek.
 * @param last První nezahrnutý vzorek.
 * @return Přesné meze, při prázdném či neplatném rozsahu klidová úroveň 128.
 * @pre Současné čtení je přípustné, zápis nikoli.
 */
Peaks extrema(const Result &signal, unsigned first, unsigned last);

/**
 * @brief Sestaví samostatnou pásku TMZ 1.1 s datovým souborem BASIC-1Z016.
 * @param data Vypůjčený obsah DAT včetně možnosti prázdného souboru, nejvýše 65 024 bajtů.
 * @param name Název o délce 1 až 16 tisknutelných znaků ASCII.
 * @param brd Typ BRD (04h), při false BSD (03h).
 * @param machine Číslo cílového stroje podle en_TMZ_MACHINE.
 * @param pause Pauza za záznamem v milisekundách.
 * @return Vlastněný obraz v data nebo popis chyby v error bez částečného výsledku.
 * @pre Vstupní objekty se během volání nesmějí změnit.
 * @post Nemění vstup ani disk. Při obsazení převodníku vrací chybu bez čekání.
 */
Result basicTape(const Bytes &data,const std::string &name,bool brd,int machine,uint16_t pause);

/**
 * @brief Připraví převod nebo náhled nad neměnnou páskou.
 * @param doc Index platný po dobu volání.
 * @param source Původní bajty příslušné k doc, během volání je nelze změnit.
 * @param options Parametry a rozsah.
 * @param progress Stav právě této operace, musí přežít celé volání.
 * @details U vstupních obrazů uvádí blockSources pro každý blok výstupu TMZ, TZX nebo TAP
 * fyzický index zdrojové položky. Samostatné hlavičky rychlosti nejsou programy.
 * Duration používá tentýž přehrávač i rozlišení voleb jako Audio.
 * Vrací rate, frames a route včetně zastavení bez započtení čekání obsluhy.
 * Nad rozsah unsigned rámců nebo při chybě nevrací částečný odhad.
 * @return Vlastněná data nebo popis chyby včetně zrušení. Žádné souborové I/O.
 * @pre Neměnit globální konfiguraci kodeků. Současné převody se serializují.
 * @details Během čekání na zámek kontroluje cancel po 20 ms. Režim immediate nečeká
 * na zámek a vrací chybu při souběhu. Vlastní převod probíhá vždy synchronně.
 */
Result convert(const TapeDocument &doc, const Bytes &source, const Options &options, Progress &progress);

/**
 * @brief Poskytne ID zapisovačů přímo z registru.
 * @return Vlastní seznam ID. Prázdný při prázdném registru.
 * @pre Během volání neměnit registr profilů.
 */
std::vector<std::string> profiles();

} // namespace tape

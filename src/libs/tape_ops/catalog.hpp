/**
 * @file catalog.hpp
 * @brief Porovnání fyzických položek a obsahu programů, zprávy o pásce.
 */
#pragma once
#include "revision.hpp"
#include <iosfwd>

namespace tape {

/**
 * @brief Zapíše jediné citované pole CSV se zdvojenými uvozovkami.
 * @param out Vypůjčený zapisovatelný proud, výhradní přístup do návratu.
 * @param value Vypůjčený text UTF-8. Řídicí znaky nahradí mezerami, před možný vzorec vloží apostrof.
 * @post Připojí pole bez čárky nebo konce řádku, neukládá odkazy. Chyby hlásí podle nastavení proudu.
 */
void csvField(std::ostream &out,const std::string &value);

/** @brief Typ exportované zprávy. */
enum class ReportType {
    Text, /**< Čitelný přehled ve sloupcích. */
    Csv, /**< CSV s citovanými názvy a ochranou před vzorci. */
    Json /**< JSON v UTF-8 s číselnými offsety a délkami. */
};

/**
 * @brief Samostatný katalog fyzických položek více pásek bez kopie jejich dat.
 * @invariant Řádky odkazují do files podle pořadí vstupů. Obsahuje i řádek
 * pro prázdnou či nečitelnou pásku. Sestavuje jediné pracovní vlákno.
 */
struct Collection {
    /** @brief Identita vstupu. Adresářovou cestu vlastní volající, zde je jen poslední složka názvu. */
    struct File {
        std::string name; /**< Název souboru bez cesty. */
        std::string format; /**< Zkratka formátu nebo prázdný text při chybě. */
        std::string digest; /**< SHA-256 obrazu s fyzickými záznamy, bez zvuku. */
        std::string error; /**< Popis chyby vstupu jen pro místní zobrazení. */
    };
    /** @brief Jeden výskyt v původním pořadí, bez odkazů na živý dokument. */
    struct Row {
        unsigned file=0; /**< Pozice ve files od nuly. */
        int index=-1; /**< Fyzický index od nuly, -1 pro soubor bez položek. */
        unsigned size=0; /**< Délka fyzického záznamu v bajtech. */
        std::string name; /**< Název Sharp nebo popis typu bloku. */
        TapeStatus status=TAPE_UNPARSED; /**< Diagnostika z indexu. */
        std::string program; /**< SHA-256 úplného MZF, jinak prázdný. */
        std::string body; /**< SHA-256 neprázdného těla úplného MZF, jinak prázdný. */
        unsigned copies=0; /**< Počet výskytů programu v celé sadě včetně tohoto. */
        unsigned bodies=0; /**< Počet výskytů těla v celé sadě včetně tohoto. */
    };
    std::vector<File> files; /**< Vlastní jména v pořadí vstupů dávky. */
    std::vector<Row> rows; /**< Nejvýše 262144 řádků včetně chybových. */

    /** @brief Přidá všechny fyzické položky jednoho souboru.
     * @param name Název souboru bez cesty.
     * @param input Vypůjčená revize s platným indexem, NULL při chybě.
     * @param error Popis chyby souboru, u úspěšného vstupu prázdný.
     * @param jp Zobrazit jména japonskou sadou.
     * @param cancel Sdílený příznak zrušení kontrolovaný mezi položkami.
     * @pre Výhradní přístup, vstup se během volání nemění.
     * @post Názvy typů bloků se uloží v aktuálním jazyce. Při výjimce zahodit celý rozpracovaný katalog. Nevlastní žádné bajty zdroje.
     * @throws std::runtime_error Při zrušení, překročení limitu nebo chybě otisku.
     * @throws std::bad_alloc Při nedostatku paměti. */
    void add(std::string name,const Revision *input,std::string error,bool jp,const std::atomic<bool> &cancel);

    /** @brief Spočítá četnosti podle obou otisků bez slučování řádků.
     * @param cancel Sdílený příznak přerušení.
     * @pre Po posledním add, výhradní přístup.
     * @post Prázdné otisky mají četnost nula. Při chybě výsledek zahodit.
     * @throws std::runtime_error Při přerušení.
     * @throws std::bad_alloc Při nedostatku paměti. */
    void count(const std::atomic<bool> &cancel);

    /** @brief Připraví CSV vybraných řádků bez cest a bez místních chybových zpráv.
     * @param visible Vypůjčené indexy řádků v pořadí zobrazení.
     * @param cancel Sdílený příznak zrušení.
     * @pre Po count, katalog i výběr se během zápisu nemění.
     * @return Samostatné CSV UTF-8 včetně záhlaví. Žádné soubory nemění.
     * @throws std::exception Při zrušení, výstupu nad 64 MiB, chybě indexu nebo alokace. */
    Bytes csv(const std::vector<unsigned> &visible,const std::atomic<bool> &cancel) const;
};

/** @brief Nejpřesnější ověřená shoda dvou položek. */
enum class Match {
    Exact, /**< Celý fyzický rozsah a účinná rychlost MZT souhlasí. */
    Program, /**< Souhlasí 128 bajtů hlavičky a obsah těla. */
    Body, /**< Souhlasí pouze tělo úplného programu. */
    Changed, /**< Rozdíl ve zbývajících položkách ve stejném pořadí. */
    Missing, /**< Chybí protějšek. */
    First /**< První výskyt v režimu kontroly duplicit. */
};

/**
 * @brief Jeden pár v samostatném výsledku porovnání.
 * @invariant Nejméně jedna pozice je platná v revizi použité k porovnání.
 */
struct Pair {
    int left = -1; /**< Fyzický index vlevo od nuly, -1 při absenci. */
    int right = -1; /**< Fyzický index vpravo od nuly, -1 při absenci. */
    Match match = Match::Missing; /**< Ověřená úroveň shody. */
};

/**
 * @brief Porovná pásky včetně přesunutých záznamů, případně hledá duplicity.
 * @param left Živá revize s ověřenými rozsahy.
 * @param right Druhá revize, NULL pro porovnání s předchozími položkami left.
 * @return Indexy bez vlastnictví vstupních bajtů. Každý pravý výskyt je při
 * porovnání dvou dokumentů použit nejvýše jednou. Při chybě alokace vyhodí výjimku.
 * @pre Oba dokumenty musejí být po celou dobu neměnné.
 */
std::vector<Pair> compare(const Revision &left,const Revision *right);

/**
 * @brief Vytvoří úplný přehled struktury a výsledků analýzy nahrávky.
 * @details JSON uvádí u každé fyzické položky stabilní entry_id platné v otevřeném
 * dokumentu. Objekt origin při známém původu obsahuje otisk, délku zdroje a původní rozsah.
 * U poškozených položek přidává objekt issue s kódem nezávislým
 * na jazyce, typem rozsahu, absolutní pozicí a dostupnou délkou označení.
 * Při neshodě délek zahrnuje také počty bajtů. Možná koncová adresa se uvádí zvlášť.
 * @param r Neměnný dokument s platným indexem.
 * @param analysis Poslední dokončená analýza WAV nebo NULL. JSON přidává ke každému
 * nálezu číslo průchodu a kanál od jedné, za seznam pak pokrytí v absolutních rámcích,
 * počet opakování a polootevřené intervaly mezer a překryvů.
 * @param type Formát výstupu.
 * @param jp Použít japonské kódování názvů Sharp.
 * @return Samostatné bajty UTF-8. Při chybě alokace vyhodí výjimku.
 * @pre Bez souběžných změn vstupů. Cesty zdrojů se do přehledu neukládají.
 */
Bytes catalog(const Revision &r,const Result *analysis,ReportType type,bool jp);

/**
 * @brief Popíše jeden hotový převod jako JSON včetně nastavení, trasy a otisků vstupu a výstupu.
 * @param doc Index předaný převodu, pro dekódovaný zvuk popisuje pracovní WAV.
 * @param source Přesné vstupní bajty převodu, bez názvu a cesty.
 * @param options Snímek voleb předaný úloze, nikoli pozdější stav formuláře.
 * @param result Dokončený výsledek téže úlohy včetně výstupního souboru.
 * @details Pole block_sources obsahuje pro každý výstupní blok pásky fyzický index zdroje od nuly.
 * U zvukového výstupu je prázdné, výskyty ve zvuku popisuje route.
 * @pre Všechny vstupy jsou vypůjčené a neměnné do návratu. Volat mimo vykreslovací vlákno.
 * @return Vlastní zpráva UTF-8. Při neúspěšném převodu, neznámém formátu, chybě otisku
 * nebo operaci bez souborového výstupu vrátí prázdná data.
 * @throws std::bad_alloc Při nedostatku paměti. Zpráva nemění stav ani nepřistupuje na disk.
 */
Bytes exportReport(const TapeDocument &doc,const Bytes &source,const Options &options,const Result &result);

/**
 * @brief Vrátí název diagnostiky pro jednu položku.
 * @param status Výsledek kontroly.
 * @return Vypůjčený překlad, při neznámé hodnotě obecný popis.
 */
const char *status_text(TapeStatus status);

/**
 * @brief Vrátí lidsky čitelné označení shody.
 * @param match Výsledek porovnání.
 * @return Vypůjčený překlad, při neznámé hodnotě údaj o chybějící položce.
 */
const char *match_text(Match match);
} // namespace tape

/**
 * @file transfer.hpp
 * @brief Přerušitelný přenos a indexování pásky bez přístupu k rozhraní.
 */
#pragma once
#include "export.hpp"
#include "libs/tape_ops/revision.hpp"
#include "libs/tape_ops/zip.hpp"
#include <future>
#include <array>

/** @brief Sestaví přeloženou hlášku o neúspěšném zápisu s důvodem a případně jménem souboru.
 * @param failure Důvod ze save_new_file(), replace_tape_file() nebo overwrite_file().
 * @param original Šlo o původní soubor pásky, text pak poradí Save As. Jinak poradí jiné jméno.
 * @return Neprázdný text v UTF-8. Nic nemění, lze volat z pracovního vlákna. */
std::string writeFailureText(const WriteFailure &failure,bool original=false);

/**
 * @brief Popis souvislého úseku velkého WAV, bez otevřeného souboru.
 * @invariant Nulový počet rámců znamená běžný přenos. Jinak platí first před last a last nejvýše frames
 * pro potvrzený výběr. Obě hranice jsou v rámcích původní nahrávky.
 */
struct WaveRange {
    uint64_t size=0; /**< Velikost souboru v bajtech. */
    uint64_t offset=0; /**< Začátek zvukových dat v bajtech. */
    int64_t modified=0; /**< Čas posledního zápisu podle SDL pro druhou kontrolu zdroje. */
    unsigned frames=0; /**< Rozsah pro výběr. Při nabídce obnovy odpovídá declared, po potvrzení physical. */
    unsigned declared=0; /**< Při nabídce obnovy počet rámců podle datového chunku, jinak nula. */
    unsigned physical=0; /**< Úplné rámce včetně neuzavřeného konce PCM16, jinak nula. */
    unsigned rate=0; /**< Vzorkovací frekvence v Hz. */
    unsigned width=0; /**< Počet bajtů na rámec. */
    unsigned channels=0; /**< Počet zvukových kanálů. */
    unsigned bits=0; /**< Bitová hloubka vzorku. */
    unsigned encoding=0; /**< Značka formátu PCM nebo IEEE float. */
    unsigned first=0; /**< První načítaný rámec. */
    unsigned last=0; /**< Pozice za posledním načítaným rámcem. */
    /** @brief Vrátí největší délku zpracovatelnou jako WAV do 128 MiB a 64 milionů rámců.
     * @return Nula pro neinicializovaný popis. Stav nemění. */
    unsigned capacity() const;
};

/**
 * @brief Index extrémů obou kanálů nad stejně dlouhými úseky WAV.
 * @invariant Prázdný strom nemá data. Jinak druhá polovina obsahuje listy
 * po stride rámcích kromě případně kratšího posledního. Uzly vlastní index.
 * Po dokončení přenosu čte a mění výřez výhradně hlavní vlákno.
 */
struct WaveOverview {
    /** @brief Krajní hodnoty jednoho kanálu po omezení na interval od -1 do 1.
     * @invariant Po započtení vzorku je low nejvýše high. */
    struct Span {
        float low=1; /**< Nejmenší hodnota, výchozí pro prázdný interval. */
        float high=-1; /**< Největší hodnota, výchozí pro prázdný interval. */
        /** @brief Zahrne meze dalšího úseku, prázdný úsek nic nezmění.
         * @param other Kopie mezí téhož kanálu. */
        void include(Span other);
    };
    using Node=std::array<Span,2>; /**< Dvojice levého a pravého kanálu, u mono druhý zůstává prázdný. */
    std::vector<Node> tree; /**< Strom v poli, kořen na pozici 1. */
    unsigned stride=256; /**< Rámce na list, nejvýše 262144 listů. */
    unsigned begin=0; /**< První zobrazený rámec. */
    unsigned end=0; /**< Hranice za posledním zobrazeným rámcem. */
    unsigned anchor=0; /**< Výchozí hranice výběru při tažení. */
    /** @brief Sloučí listy dotčené polouzavřeným intervalem, bez přístupu k souboru.
     * @param first První rámec.
     * @param last První nezahrnutý rámec.
     * @return Extrémy včetně okrajových listů. Mimo index nebo při prázdném zadání prázdné meze. */
    Node bounds(unsigned first,unsigned last) const;
};

/**
 * @brief Jediná asynchronní úloha otevření nebo uložení.
 * @invariant Pracovní vlákno vlastní bytes, index a error až do dokončení poll().
 * GUI může za běhu číst cestu a identifikátory a používat atomické čítače.
 * Aktivní úloha se nesmí přesouvat ani kopírovat.
 */
struct Transfer {
    WaveOverview overview; /**< Výsledek vyžádaného přehledu, číst až po poll(). */
    WaveRange range; /**< Načtený popis nebo potvrzený výřez. Číst pouze po poll(). */
    bool choose=false; /**< Po převzetí poll() čeká na výběr položky ZIP nebo rozsahu WAV. */
    std::unique_ptr<tape::Zip> archive; /**< Vlastní snímek ZIP pouze pro dobu výběru po poll(). */
    std::string member; /**< Relativní jméno vybrané položky uvnitř archivu, jinak prázdné. */
    std::string path; /**< Neměnná cesta probíhajícího přenosu. */
    std::string error; /**< Chyba posledního dokončeného přenosu nebo prázdný text. */
    tape::Bytes bytes; /**< Vlastní snímek ukládané revize nebo přijatý obsah. */
    tape::Index index{nullptr,tape_document_free}; /**< Index čteného snímku, platný po dobu života bytes. */
    uint64_t owner=0; /**< Identita relace, nula při exportu nebo prvním otevření. */
    uint64_t version=0; /**< Revize při uložení či opětovném načtení. */
    uint64_t preview=0; /**< Identita pásky, jejíž náhled exportu se zapisuje, jinak nula. Řídí GUI. */
    uint64_t generation=0; /**< Číslo zapisovaného náhledu, platné při nenulovém preview. */
    WriteFailure::Reason refused=WriteFailure::Reason::None; /**< Důvod neúspěšného zápisu, číst až po poll(). */
    bool close=false; /**< Po zápisu zavřít pouze tentýž nezměněný dokument. */
    std::atomic<bool> cancel{false}; /**< Přerušení před dalším úsekem nebo před zveřejněním. */
    std::atomic<size_t> done{0}; /**< Zpracované bajty obou fází dohromady. */
    std::atomic<size_t> total{0}; /**< Celková práce v bajtech, nula při otevírání. */
    std::string digest; /**< Otisk načteného nebo zapsaného obrazu, číst až po poll(). */
    bool success=false; /**< Platné pouze po dokončení. U sondy bez dat zůstává false. Rozhoduje i při pozdním zrušení. */

    /** @brief Přeruší dosud aktivní úlohu a počká na konec přístupu k datům. */
    ~Transfer();
    /** @brief Vrátí ve vlákně GUI true, pokud výsledek ještě nebyl převzat.
     * @return True do převzetí výsledku přenosu. */
    bool busy() const { return job.valid(); }

    /**
     * @brief Zahájí čtení nebo zápis. Při chybě vlákna předá diagnostiku do error.
     * @param file Vlastní cesta v UTF-8.
     * @param output Neprázdný snímek pro zápis. Prázdný vektor určuje čtení.
     * @param expected Otisk cíle pro přímé uložení. Prázdný řetězec povoluje jen nový soubor.
     * @param preview Při čtení se známým popisem sestavit přehled místo výřezu.
     * @param selection Potvrzený interval z předchozí sondy WAV, jinak prázdný.
     * @param overwrite Uživatel potvrdil přepsání cíle. Platí jen při zápisu s prázdným expected.
     * @pre Předchozí výsledek byl zpracován a úloha není aktivní.
     * @return true při zahájení, jinak false. Identifikátory vlastníka nastavuje GUI.
     */
    bool start(std::string file,tape::Bytes output={},WaveRange selection={},std::string expected={},bool preview=false,
               bool overwrite=false);

    /**
     * @brief Spustí ověření, rozbalení a indexaci jedné položky z nabídnutého ZIPu.
     * @param position Index do archive->members() od nuly.
     * @pre Hlavní vlákno po převzetí nabídky přes poll(), výhradní přístup.
     * @return True po spuštění. Bez nabídky či při chybném indexu false bez změny.
     * Při chybě spuštění false s diagnostikou v error.
     * @post Aktivní úloha vlastní obraz ZIP. Po převzetí obsahují bytes data člena,
     * path zůstává cestou archivu. Na disk se nezapisuje.
     */
    bool openMember(size_t position);

    /**
     * @brief Převezme výsledek do polí instance včetně případné chyby.
     * @post Po výjimce pracovní úlohy jsou success i choose nepravdivé, index, archiv a data uvolněné.
     * @param wait Při testování vyčkat na dokončení aktivní úlohy.
     * @return true právě jednou po dokončení, jinak false.
     * @pre Používá pouze hlavní vlákno před dalším start().
     */
    bool poll(bool wait=false);
private:
    std::future<void> job; /**< Vlastněná úloha čtení nebo zápisu. */
    /** @brief Načte index nad bytes s příponou dokumentu uvnitř ZIPu nebo samostatné pásky.
     * @param name Vypůjčená cesta v UTF-8, nemění se.
     * @pre Pracovní vlákno s neprázdnými daty do 128 MiB.
     * @post Při úspěchu nastaví success, index a done. Při zrušení výsledek zahodí poll().
     * @throws std::runtime_error Při chybě indexace. */
    void scan(const std::string &name);
    /** @brief Načte bloky po 256 KiB a vytvoří index nebo nabídne položky ZIP. Při chybě vyhodí výjimku do poll().
     * @param preview Místo výřezu načíst extrémy kanálů do overview. */
    void read(bool preview);
};

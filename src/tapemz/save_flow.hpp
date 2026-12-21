/**
 * @file save_flow.hpp
 * @brief Cesta od výběru jména přes zápis po zavření pásky nebo ukončení programu.
 * @details Prohlížeč souborů odevzdá cestu a data přes jednu frontu, SaveFlow z ní zápis spustí, dokončí a při
 * ukončení určí další krok. Dotazy samy kreslí hlavní smyčka.
 */
#pragma once
#include "feedback.hpp"
#include "tape_manager.hpp"
#include <SDL3/SDL.h>
#include <string>
#include <vector>

/**
 * @brief Převezme cesty z prohlížeče bez dalších volání ImGui.
 * @param files Vypůjčené cesty do návratu, NULL při chybě nebo odmítnutém cíli. Prázdný seznam znamená zrušení.
 * @param filter browserOverwrite po potvrzeném přepsání.
 * @post Hlavní smyčka může pod zámkem převzít výsledek.
 */
void SDLCALL pathChosen(void *, const char *const *files, int filter);

/**
 * @brief Vyžádá cestu pro záznam bez otevření nahrávacího zařízení.
 * @param window Hlavní okno žijící po dobu dialogu.
 * @pre Volat pouze z tlačítka nahrávání. Obsazený dialog požadavek odmítne.
 * @post Cestu nebo chybu předá callback pathChosen(). Zrušení nespustí nahrávání.
 */
void recording_path(SDL_Window *window);

/**
 * @brief Otevře výběr s filtry skupin formátů na hlavním vlákně, souběžný požadavek ignoruje.
 * @param window Živé rodičovské okno. Chybu předává callback pathChosen().
 * @param host Stabilní klíč okna pro výsledek, nezávislý na pozdějším zaměření.
 * @param previous Původní cesta z historie. Při neprázdné hodnotě předvyplní jméno bez adresáře a vyžádá jediný soubor.
 * @pre Hlavní vlákno s aktivním GUI. Historii mění až úspěšné otevření dokumentu.
 */
void browse(SDL_Window *window,uint64_t host,const std::string &previous={});

/**
 * @brief Vyžádá textové značky pro danou nahrávku.
 * @param window Rodič dialogu žijící do dokončení výběru.
 * @param t Živý dokument WAV. Do dialogu se kopíruje pouze identifikátor.
 * @post Obsazený dialog požadavek ignoruje, výsledek převezme hlavní smyčka.
 */
void browse_labels(SDL_Window *window,const Tape &t);

/**
 * @brief Zkopíruje data před otevřením asynchronního dialogu, aby zdroj mohl zaniknout.
 * @param japanese Určuje převod názvu do UTF-8 pro návrh cíle, nikoli změnu dat.
 * @param window Živé hlavní okno.
 * @param e Vybraná položka. Neúplný záznam nebo souběžný dialog ignoruje.
 * @post Skutečný zápis provede hlavní vlákno po potvrzení cesty.
 */
void extract(SDL_Window *window, const TapeEntry &e,bool japanese);

/**
 * @brief Předá hotový výstup dialogu pro výběr nové cesty.
 * @param window Rodič dialogu platný do dokončení výběru.
 * @param name Navržený název s příponou, kopíruje se.
 * @param data Výstup ke zveřejnění. Při obsazeném dialogu se nepřevezme.
 * @param preview Vlastník připraveného náhledu nebo NULL pro jednorázová data.
 * @pre Při nenulovém preview patří data jeho výsledku, owner je NULL a close je false.
 * @param owner Dokument pro uložení revize, NULL při exportu. Dialog převezme jen identifikátory.
 * @param close Při úspěchu požadovat zavření právě uložené verze.
 * @param operation Název operace pro hlášení výsledku.
 * @post Dialog převezme jednorázová data ihned. U náhledu uloží jen identifikátory.
 * Až po potvrzení cesty hlavní smyčka převezme data z téže revize a generace.
 * Zrušení dialogu ponechá náhled i souhlas uživatele nedotčené.
 */
void save_as(SDL_Window *window, const char *name, tape::Bytes &data, const Tape *owner=nullptr, bool close=false,
                    const Tape *preview=nullptr,Operation operation=Operation::Export);

/**
 * @brief Nabídne uložení revize nebo samostatné relace WAV do nového souboru.
 * @details Jméno zdroje bez adresáře přidá pouze po zapnutí volby v této kartě. Navrhne jméno podle dokumentu,
 * kopii s příponou "-copy".
 * @param window Hlavní okno žijící po dobu dialogu.
 * @param t Platná revize. Při zrušení nebo chybě zůstane označení změn.
 * @param close Po úspěšném uložení zavřít původní dokument.
 * @param copyOnly Nezměnit cestu a stav revize, ani když zápis uspěje. Vylučuje close.
 * @pre Volat na vlákně GUI. Při obsazeném dialogu se požadavek ignoruje.
 */
void save_revision(SDL_Window *window, Tape &t, bool close=false,bool copyOnly=false);

/** @brief Zařadí náhradu původního obrazu do fronty zápisu.
 * @details Soubor změněný jiným programem zápis odmítne a hlavní smyčka se pak zeptá.
 * @param t Živý dokument se známým otiskem poslední uložené verze.
 * @param close Po úspěchu zavřít pouze tentýž nezměněný dokument.
 * @param overwrite Uživatel potvrdil zahození cizí změny na disku, obsah souboru se neporovnává.
 * @pre Hlavní vlákno, bez probíhající práce s páskou.
 * @return True po převzetí snímku. Obsazený dialog a neplatný cíl odmítne bez změny. */
bool saveOriginal(const Tape &t,bool close=false,bool overwrite=false);

/** @brief Zjistí, kterou pásku právě ukládá otevřený výběr jména. @return Identita pásky, jinak 0. */
uint64_t savingOwner();

/** @brief Jednou převzatý výsledek výběru cesty. */
struct PickedPath {
    std::string path; /**< Vybraná cesta, prázdná bez výsledku. */
    std::string expected; /**< Otisk nahrazovaného souboru, prázdný při zápisu bez porovnání. */
    std::string previous; /**< Nahrazovaná položka historie. */
    std::vector<std::string> more; /**< Další cesty hromadného výběru. */
    tape::Bytes output; /**< Data k zápisu, prázdná při otevírání a načtení značek. */
    uint64_t host=0; /**< Cílové okno otevírání. */
    uint64_t owner=0; /**< Páska, které zápis nebo značky patří, jinak 0. */
    uint64_t revision=0; /**< Verze pásky při výběru. */
    uint64_t preview=0; /**< Páska zapisovaného náhledu exportu, jinak 0. */
    uint64_t generation=0; /**< Číslo náhledu. */
    Operation operation=Operation::Export; /**< Operace k ohlášení. */
    bool close=false; /**< Po zápisu pásku zavřít. */
    bool record=false; /**< Cesta patří nahrávání. */
    bool overwrite=false; /**< Přepsání cíle je potvrzené. */
    bool discard=false; /**< Cizí změna v původním souboru se smí zahodit. */
    bool busy=false; /**< Výběr nebo zápis dosud běží, platí i bez cesty. */
};

/** @brief Zápis pásek a kroky ukončení. Patří hlavnímu vláknu, aktivní zápis dokončí destruktor. */
class SaveFlow {
public:
    /** @brief Co má hlavní smyčka udělat při ukončování. */
    enum class Leave {
        Quit, /**< Nic neuloženého nezbývá. */
        Ask, /**< Zeptat se v hlavním okně na neuložené pásky. */
        Wait /**< Čeká se na úpravy nebo zápis, případně bylo ukončení právě zrušeno. */
    };
    /** @brief Průběh volby Save All. Platí jen při ukončování, potom ho smyčka vynuluje. */
    struct Exit {
        bool all=false; /**< Postupně uložit všechny změněné pásky a potom skončit. */
        uint64_t asked=0; /**< Páska, jejíž uložení už začalo. Zůstane-li změněná, ukončení se zruší. */
        uint64_t applied=0; /**< Páska, jejíž rozepsané hodnoty se už měly použít. Zůstanou-li, ukončení se zruší. */
    };

    /** @brief Připojí správce pásek. @param tapes Správce s nastavenou funkcí fail před prvním voláním.
     * @param leaving Příznak ukončování, neúspěch ho zruší. Obojí musí objekt přežít. */
    SaveFlow(TapeManager &tapes,bool &leaving) : manager(tapes), exiting(leaving) {}

    /** @brief Převezme vybranou cestu a ohlásí chybu výběru.
     * @return Výsledek. Změněný nebo zavřený náhled exportu cestu zahodí a ohlásí chybu, jinak jeho data zkopíruje. */
    PickedPath take();
    /** @brief Spustí zápis. @param picked Výsledek take() s cestou i daty. @pre Zápis neběží.
     * @post Save As na vlastní soubor pásky porovná otisk, cizí změna se bez souhlasu nepřepíše. Vlastní soubor,
     * který mezitím zmizel, Save As založí jako nový soubor (výhradně, existující soubor nepřepíše). */
    void write(PickedPath picked);
    /** @brief Převezme dokončený zápis, jinak nic.
     * @post Úspěch aktualizuje cestu, otisk a uloženou verzi pásky a případně ji zavře. Cizí změna na disku připraví
     * dotaz changedOnDisk, jiný neúspěch se ohlásí. Obojí zastaví ukončování. */
    void finish();
    /** @brief Určí další krok ukončení a při volbě exit.all sám uloží další pásku.
     * @param window Rodič výběru jména, NULL jen v testu. @pre Nic se nečte ani nezapisuje a není otevřený dotaz.
     * @return Krok pro hlavní smyčku. */
    Leave leave(SDL_Window *window);
    /** @brief Pokračuje v ukončení, které zastavil dotaz na cizí změnu souboru, po volbě Overwrite nebo Save As.
     * @param t Páska, jejíž zápis nebo výběr jména právě začal.
     * @post Ukončování běží dál s volbou Save All. Zůstane-li páska neuložená, například po zrušeném výběru jména,
     * příští leave() ukončení zruší. */
    void resumeExit(const Tape &t);

    Transfer writer; /**< Jediný zápis, průběh ukazuje stavový řádek. */
    uint64_t writerHost=0; /**< Okno, kterému se ohlásí výsledek zápisu. */
    Exit exit; /**< Průběh uložení všech pásek. */

private:
    TapeManager &manager; /**< Vypůjčené pásky a okna. */
    bool &exiting; /**< Vypůjčený příznak ukončování. */
    Operation operation=Operation::Export; /**< Operace běžícího zápisu. */
};

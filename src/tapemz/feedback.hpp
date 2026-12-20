/** @file feedback.hpp
 * @brief Výsledky operací: chybové okno a stavový řádek každého okna.
 * @details Chyba patří oknu, ve kterém vznikla, a nese název operace a soubor. Ukazuje ji vrstva dialogů, program
 * mezitím běží dál. Stavový řádek drží výsledek poslední operace a průběh čtení nebo zápisu. */
#pragma once
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "dialogs/dialogs.h"
#include "libs/tape_document/tape_document.h"

/** @brief Operace, jejíž výsledek se uživateli hlásí. Pořadí odpovídá tabulce názvů ve feedback.cpp. */
enum class Operation {
    Open, /**< Otevření souboru. */
    Reload, /**< Nové načtení z disku. */
    Create, /**< Založení nové pásky. */
    Save, /**< Uložení pásky nebo relace. */
    SaveCopy, /**< Uložení samostatné kopie. */
    Export, /**< Zápis exportu. */
    Extract, /**< Vytažení programu do MZF. */
    Put, /**< Přidání programů na pásku. */
    Drag, /**< Přetažení záznamů. */
    Paste, /**< Vložení ze schránky. */
    Remove, /**< Odebrání záznamů. */
    Rename, /**< Přejmenování programu. */
    Edit, /**< Použití úprav. */
    Undo, /**< Krok zpět. */
    Redo, /**< Krok vpřed. */
    Session, /**< Načtení relace nahrávky. */
    Labels, /**< Načtení textových značek. */
    Record, /**< Nahrávání zvuku. */
    Window, /**< Spuštění dalšího okna programu. */
    Settings, /**< Předvolby programu. */
    Count /**< Počet operací. */
};

/** @brief Druh textu ve stavovém řádku, určuje jeho barvu. */
enum class Tone {
    Idle, /**< Nic k hlášení. */
    Ok, /**< Operace uspěla. */
    Failed /**< Operace selhala. */
};

/** @brief Fronta chyb a poslední výsledky podle oken.
 * @details Okna určuje stabilní klíč, nula je hlavní okno. Instance patří hlavnímu vláknu.
 * Další chyba počká, až uživatel potvrdí předchozí, žádná se nezahodí. */
class Feedback {
public:
    /** @brief Probíhající přenos pro stavový řádek. */
    struct Job {
        const char *text; /**< Přeložený popis činnosti. */
        const char *cancel; /**< Přeložený popisek tlačítka pro přerušení. */
        std::string path; /**< Cesta pro bublinu. */
        int percent; /**< Hotový podíl 0 až 100, záporný při neznámém rozsahu. */
        std::function<void()> stop; /**< Přeruší přenos, volá se nejvýš jednou za snímek. */
    };

    /** @brief Zapíše do stavového řádku okna úspěch operace.
     * @param host Klíč okna. @param operation Dokončená operace. */
    void ok(uint64_t host,Operation operation);

    /** @brief Zařadí chybu k zobrazení a zapíše ji do stavového řádku.
     * @param host Klíč okna, kterého se chyba týká. @param operation Neúspěšná operace.
     * @param reason Přeložený důvod, prázdný text se neohlásí. @param file Cesta k souboru nebo prázdný text. */
    void fail(uint64_t host,Operation operation,const std::string &reason,const std::string &file={});

    /** @brief Zapíše do stavového řádku větu bez chybového okna.
     * @param host Klíč okna. @param tone Barva. @param text Přeložená věta. */
    void note(uint64_t host,Tone tone,const std::string &text);

    /** @brief Vymaže výsledek okna, například po zrušeném zápisu. @param host Klíč okna. */
    void clear(uint64_t host) { results.erase(host); }

    /** @brief Převede chyby zaniklého okna na hlavní okno a zapomene jeho výsledek.
     * @param host Klíč zavřeného okna. Hlavní okno nezaniká. */
    void retire(uint64_t host);

    /** @brief Zjistí, zda některá chyba čeká na potvrzení. @return True do potvrzení poslední chyby. */
    bool waiting() const { return !failures.empty(); }

    /** @brief Vrátí okno první čekající chyby. @pre waiting() @return Klíč okna. */
    uint64_t host() const { return failures.front().host; }

    /** @brief Ohlásí novou první chybu, aby volající zvedl její okno.
     * @return True jednou pro každou chybu, před jejím zobrazením. */
    bool announce();

    /** @brief Vykreslí okno první čekající chyby.
     * @pre Aktivní snímek uvnitř okna host(). Volat každý snímek, dokud platí waiting().
     * @return True ve snímku, kdy uživatel chybu potvrdil. */
    bool draw();

    /** @brief Sestaví text výsledku v současném jazyce.
     * @param host Klíč okna. @param loaded V okně je páska. Bez ní se ukazuje jen neúspěch.
     * @param tone Převezme barvu textu.
     * @return Text pro levou část řádku, bez výsledku prázdný. */
    std::string text(uint64_t host,bool loaded,Tone &tone) const;

    /** @brief Nakreslí stavový řádek ke spodnímu okraji okna.
     * @param host Klíč kresleného okna. @param doc Zobrazená páska nebo NULL.
     * @param jobs Přenosy, které mají přednost před výsledkem.
     * @pre Aktivní snímek uvnitř kořene okna, dole je volná výška height(). */
    void drawLine(uint64_t host,const TapeDocument *doc,const std::vector<Job> &jobs) const;

    /** @brief Výška, kterou má obsah okna nechat dole volnou. @pre Aktivní snímek. @return Pixely. */
    static float height();

private:
    /** @brief Chyba čekající na potvrzení. */
    struct Failure {
        uint64_t host; /**< Klíč okna. */
        Operation operation; /**< Neúspěšná operace. */
        std::string reason; /**< Přeložený důvod. */
        std::string file; /**< Cesta nebo prázdný text. */
    };
    /** @brief Poslední výsledek okna. */
    struct Result {
        Tone tone; /**< Úspěch nebo neúspěch. */
        Operation operation; /**< Operace, platí jen s prázdným text. */
        std::string text; /**< Hotová věta místo názvu operace. */
    };
    std::deque<Failure> failures; /**< Čekající chyby v pořadí vzniku. */
    std::map<uint64_t,Result> results; /**< Výsledky podle klíče okna. */
    bool announced=false; /**< Okno první chyby už volající zvedl. */
    st_MZDISK_ERROR_DIALOG dialog{}; /**< Právě zobrazená chyba. */
};

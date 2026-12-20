/**
 * @file emulator.hpp
 * @brief Předání kopie otevřené revize emulátoru Sharp MZ v režimu STOP.
 */
#pragma once
#include "libs/tape_ops/revision.hpp"
#include <atomic>
#include <future>

/** @brief Výsledek importu přes rozhraní JSONL nebo interaktivního spuštění. */
struct Emulation {
    std::string error; /**< Popis chyby, při úspěchu prázdný. */
    std::string copy; /**< Cesta k samostatné předané kopii. */
    std::string machine; /**< Název stroje z úvodní odpovědi. */
    unsigned count = 0; /**< Počet bloků nahlášený emulátorem. */
    std::vector<std::string> rows; /**< Popis dostupné části importovaných bloků. */
    bool truncated = false; /**< Emulátor vrátil pouze část seznamu. */
    bool launched = false; /**< Interaktivní proces se podařilo založit. */
};

/**
 * @brief Ověří kopii v oddělené instanci nebo ji vloží do běžného okna emulátoru.
 * @param exe Absolutní cesta k uživatelem vybranému emulátoru.
 * @param directory Adresář pro samostatnou relaci, vytvoří se, pokud chybí.
 * @param bytes Vypůjčená neměnná revize do návratu funkce.
 * @param format Typ revize určuje příponu souboru.
 * @param launch true pro okno, false pro dotaz na obsah bez přehrávání.
 * @param cancel Vypůjčený příznak zrušení, smí ho nastavit jiné vlákno. Platí jen pro dotaz na obsah, spouštění okna neruší.
 * @return Vlastněný výsledek nebo chyba v poli error.
 * @pre SDL je inicializované. Spouští pouze předaný program bez příkazového interpretu.
 * @post Kopie i pracovní adresář zůstávají na disku. Ověření čeká nejvýše 30 s
 * na odpověď, při překročení limitu nebo zrušení ukončí pouze vlastní ověřovací proces.
 */
Emulation emulate(const std::string &exe,const std::string &directory,const tape::Bytes &bytes,
                  TapeFormat format,bool launch,const std::atomic<bool> &cancel);

/**
 * @brief Panel vázaný na jediný dokument a jeho poslední kontrolovanou revizi.
 * @invariant Pracovní vlákno vlastní kopii zdroje, bez vazby na vykreslování. Půjčuje si jen příznak cancel.
 */
struct Emulator {
    std::atomic<bool> cancel{false}; /**< Zrušení běžící kontroly, nastavuje ho jen destruktor. */
    std::future<Emulation> job; /**< Běžící ověření, nejvýše jedno pro dokument. */
    Emulation result; /**< Poslední dokončený požadavek. */
    uint64_t version = 0; /**< Identita odeslané revize, nula před prvním použitím. */
    bool initialized = false; /**< Adresář už byl navržen. */
    int model = 0; /**< Volba počítače. */
    char folder[1024]{}; /**< Adresář emulátorů v UTF-8. */

    /** @brief Založí panel bez úlohy. */
    Emulator()=default;

    /** @brief Zruší běžící kontrolu a počká na konec vlákna, ověřovací proces přitom skončí.
     * @post Okno spuštěné na pokyn uživatele běží dál. */
    ~Emulator();

    Emulator(const Emulator &)=delete;
    Emulator &operator=(const Emulator &)=delete;

    /**
     * @brief Založí úlohu nad kopií revize. Chybu spuštění uloží do result.
     * @param source Živá revize s platným indexem, kopíruje se.
     * @param exe Absolutní cesta k emulátoru.
     * @param directory Adresář pro relace, vytvoří se, pokud chybí.
     * @param launch True pro běžné okno, false pro kontrolu obsahu.
     * @pre Hlavní vlákno, předchozí úloha je převzatá.
     */
    void start(const tape::Revision &source,const std::string &exe,const std::string &directory,bool launch);

    /**
     * @brief Nabídne předání pásky a zobrazí odpověď emulátoru.
     * @param source Živá revize s platným indexem, beze změny.
     * @param profile Složka profilu uživatele v UTF-8, relace vznikají v její podsložce emulator. Prázdná značí chybu v panelu.
     * @pre Běžící snímek ImGui na hlavním vlákně.
     * @post Při výslovném pokynu uživatele založí úlohu, chybu zobrazí v panelu.
     */
    void draw(const tape::Revision &source,const std::string &profile);
};

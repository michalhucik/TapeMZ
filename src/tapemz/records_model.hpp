/**
 * @file records_model.hpp
 * @brief Filtrování, řazení, výběr a pohyb v seznamu záznamů bez okna a bez ImGui.
 *
 * Aktivní řádek (poloha na pásce) vlastní revize, model ho dostává jako parametr a nový jen navrhne.
 */
#pragma once
#include "libs/tape_document/tape_document.h"
#include <optional>
#include <string>
#include <vector>

/** @brief Stálé identifikátory sloupců nezávislé na jejich viditelnosti a jazyku. Hodnota nula znamená pořadí na pásce. */
enum RecordColumn : unsigned {
    Physical=1, /**< Číslo záznamu nebo index bloku. */
    Kind, /**< Typ z hlavičky nebo ID bloku. */
    Title, /**< Název programu či popis bloku v aktivní znakové sadě. */
    Length, /**< Velikost záznamu na pásce v bajtech. */
    LoadAddress, /**< Počáteční adresa, chybějící hodnota je před nulou. */
    RunAddress, /**< Spouštěcí adresa, chybějící hodnota je před nulou. */
    FileOffset, /**< Fyzická poloha v souboru. */
    FirstTime, /**< Začátek prvního průchodu, nedostupné časy za všemi platnými. */
    Condition /**< Přeložený text diagnostiky. */
};

/** @brief Pohyb aktivního řádku klávesnicí v pořadí na obrazovce. */
enum class RecordStep {
    Down, /**< Další řádek. */
    Up, /**< Předchozí řádek. */
    First, /**< První řádek. */
    Last, /**< Poslední řádek. */
    PageDown, /**< O stránku dál. */
    PageUp /**< O stránku zpět. */
};

/**
 * @brief Vrátí číselný klíč řazení, který jde vyčíst z položky samotné.
 * @param doc Platný index pásky. @param index Fyzický index pod doc.count.
 * @param column Typ, velikost nebo adresa, pro ostatní sloupce vrátí fyzický index.
 * @return Klíč, chybějící adresa má nulu a existující adresa hodnotu o jedna vyšší.
 */
unsigned recordKey(const TapeDocument &doc,unsigned index,RecordColumn column);

/**
 * @brief Viditelné řádky seznamu a jejich výběr.
 *
 * Aktivní řádek a výběr jsou dvě věci. Po otevření pásky je aktivní první záznam, ale vybráno není nic.
 * @invariant rows je vzestupné. marked je prázdné, nebo obsahuje aspoň dva vzestupné indexy z rows. Prázdné marked
 * při !unmarked znamená výběr jediného, aktivního řádku. sorted a rank jsou buď prázdné, nebo obě platné pro rows.
 */
struct RecordsModel {
    std::vector<unsigned> rows; /**< Viditelné indexy po filtraci, vždy ve fyzickém pořadí. */
    std::vector<unsigned> sorted; /**< Permutace viditelných indexů, prázdná pro pořadí pásky. */
    std::vector<unsigned> rank; /**< Inverze sorted, skrytá položka má hodnotu rows.size(). */
    bool unmarked=false; /**< Není vybráno nic, aktivní řádek zůstává jen jako poloha na pásce. */
    std::vector<unsigned> marked; /**< Rostoucí viditelné indexy, prázdný vektor zastupuje aktivní řádek jen při !unmarked. */
    std::optional<unsigned> anchor; /**< Začátek rozsahu pro Shift, platí, dokud je řádek vidět. */

    /** @brief Vrátí aktuální pořadí řádků bez zásahu do fyzických indexů.
     * @return Vypůjčená posloupnost platná do změny filtru, řazení nebo revize. */
    const std::vector<unsigned> &displayRows() const { return sorted.empty() ? rows : sorted; }

    /** @brief Určí pozici fyzického indexu po filtraci a řazení.
     * @param index Index na pásce od nuly.
     * @return Pozice od nuly nebo počet viditelných položek při nenalezení. Stav se nemění. */
    size_t position(unsigned index) const;

    /** @brief Zjistí, zda je řádek vybraný. @param index Fyzický index. @param active Aktivní řádek.
     * @return True pro člena výběru. */
    bool isMarked(unsigned index,unsigned active) const;

    /** @brief Vyjmenuje vybrané řádky. @param active Aktivní řádek.
     * @return Vzestupné fyzické indexy, prázdné bez výběru.
     * @throws std::bad_alloc Při nedostatku paměti. */
    std::vector<unsigned> chosen(unsigned active) const;

    /** @brief Zruší výběr, aktivní řádek zůstane. */
    void markNone();

    /** @brief Vybere všechny viditelné řádky. @param active Aktivní viditelný řádek, stane se kotvou.
     * @throws std::bad_alloc Při nedostatku paměti. */
    void markAll(unsigned active);

    /** @brief Nechá vybraný jen aktivní řádek a zapomene kotvu. */
    void markActive();

    /** @brief Změní výběr podle modifikátorů bez zahrnutí skrytých položek.
     * @param active Dosavadní aktivní řádek.
     * @param index Viditelný fyzický index.
     * @param ctrl Přidat rozsah nebo změnit členství jediného řádku.
     * @param shift Vybrat rozsah od kotvy v pořadí seřazeného výřezu. Výsledek se uloží ve fyzickém pořadí.
     * @pre rows je aktuální a obsahuje index.
     * @return Nový aktivní řádek, člen výběru. Bez hodnoty po odznačení posledního řádku, aktivní se pak nemění.
     * @throws std::bad_alloc Při nedostatku paměti. */
    std::optional<unsigned> change(unsigned active,unsigned index,bool ctrl,bool shift);

    /** @brief Převezme nový filtr. Vybrané řádky, které zůstaly vidět, zůstanou vybrané.
     * @param visible Vzestupné fyzické indexy vyhovujících záznamů.
     * @param active Dosavadní aktivní řádek.
     * @return Nový aktivní řádek. Skrytý se nahradí prvním vybraným nebo viditelným, bez viditelných se nemění.
     * @post Řazení je zrušené, volající ho použije znovu.
     * @throws std::bad_alloc Při nedostatku paměti. */
    unsigned refilter(std::vector<unsigned> visible,unsigned active);

    /** @brief Vrátí pořadí na pásce. */
    void unsort();

    /** @brief Seřadí viditelné řádky podle čísel, při shodě zachová pořadí na pásce.
     * @param keys Klíč pro každý fyzický index. @param descending Sestupně.
     * @throws std::bad_alloc Při nedostatku paměti. */
    void sortBy(const std::vector<unsigned> &keys,bool descending);

    /** @brief Seřadí viditelné řádky podle textů bez ohledu na velikost písmen, při shodě zachová pořadí na pásce.
     * @param keys Text UTF-8 pro každý fyzický index. @param descending Sestupně.
     * @throws std::bad_alloc Při nedostatku paměti. */
    void sortBy(const std::vector<std::string> &keys,bool descending);

    /** @brief Najde cíl pohybu klávesnicí.
     * @param step Směr. @param active Aktivní řádek. @param page Počet řádků stránky, nejméně jedna.
     * @return Fyzický index viditelného řádku. Bez výběru první stisk Down nebo Up vybere aktivní řádek.
     * Bez hodnoty při prázdném seznamu. */
    std::optional<unsigned> target(RecordStep step,unsigned active,int page) const;

private:
    /** @brief Dopočítá rank podle sorted. @param count Počet fyzických položek. */
    void index(size_t count);
};

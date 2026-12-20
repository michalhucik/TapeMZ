/**
 * @file code_view.hpp
 * @brief Stav lineárního náhledu programu Z80 nebo BASIC pro jeden dokument.
 */
#pragma once
#include "libs/tape_ops/disassembly.hpp"
#include "libs/tape_ops/basic_listing.hpp"
#include "imgui.h"

/** @brief Dialog nevlastní vstupní bajty a mezi snímky drží pozice a vytvořený výpis.
 * @invariant Indexy platí pro stejnou revizi i položku, přístup má pouze vlákno GUI. */
struct CodeView {
    tape::Bytes output; /**< Výpis pro uložení do nového textového souboru, spotřebuje volající. */
    std::optional<unsigned> jump; /**< Absolutní pozice vybraného řádku pro Hexdump. */
    bool basic=false; /**< Příznak výpisu BASICu, určuje též výchozí jméno pro uložení. */
    unsigned span=0; /**< Počet bajtů požadovaného výběru, platí jen s jump. */

    /** @brief Otevře nebo obslouží modální dialog, připraví výpis nebo přechod do Hexdumpu.
     * @param r Živá stabilní revize s vybraným tělem nebo binárním obsahem.
     * @param request Jednorázová žádost o otevření nad aktuálním výběrem.
     * @param list Jednorázová žádost o výpis BASICu, má přednost před Z80.
     * @param mono Vypůjčené písmo výpisu načtené v aktuálním kontextu.
     * @pre Uvnitř aktivního snímku ImGui v okně příslušného dokumentu.
     * @post Vrátí řízení bez změny vstupu. Neplatný rozsah oznámí v dialogu.
     * Výběr či vývoz ukončí modalitu. Výsledek se přebírá před dalším voláním.
     * @throws std::bad_alloc Při nedostatku paměti na výpis. */
    void draw(const tape::Revision &r,bool request,bool list,ImFont *mono);

private:
    tape::BasicListing program; /**< Rozvinuté řádky vybraného programu typu 05h. */
    uint64_t version=0; /**< Identita otevřené revize v rámci jednoho dokumentu. */
    unsigned selected=0; /**< Fyzická položka při otevření. */
    tape::CodeRange source; /**< Pozice bez odkazů do dat. */
    unsigned base=0; /**< Měnitelná adresa prvního bajtu těla. */
    unsigned start=0; /**< Relativní posun začátku dekódování uvnitř těla. */
    std::vector<unsigned> positions; /**< Vzestupné relativní začátky instrukcí. */
};

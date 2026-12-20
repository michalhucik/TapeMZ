/**
 * @file basic_listing.hpp
 * @brief Čtecí náhled tokenizovaného programu Sharp BASIC 1Z-016.
 */
#pragma once
#include "revision.hpp"

namespace tape {

/** @brief Jeden řádek s vlastním textem a přesným rozsahem v původním dokumentu.
 * @invariant Rozsah obsahuje délku, číslo, obsah i koncovou nulu řádku. */
struct BasicLine {
    unsigned offset; /**< Absolutní pozice slova délky. */
    unsigned size; /**< Počet bajtů včetně režie, nejméně pět. */
    std::string text; /**< Číslo a obsah bez konce řádku, neznámé bajty ve složených závorkách. */
};

/** @brief Vlastní výsledek náhledu bez vazeb na paměť dokumentu.
 * @invariant Neúplný nebo prázdný program nemá žádné řádky. */
struct BasicListing {
    std::vector<BasicLine> lines; /**< Řádky v původním fyzickém pořadí. */
    unsigned escaped=0; /**< Počet bajtů převedených na číselnou značku. */

    /** @brief Sestaví text pro čtení mimo aplikaci.
     * @return Nový vektor ASCII s LF po každém řádku, při chybě rozboru prázdný.
     * @post Stav se nemění. Volání nad stabilní instancí nevyžaduje zámek.
     * @throws std::bad_alloc Při nedostatku paměti. */
    Bytes text() const;
};

/** @brief Zkontroluje celé tělo a vyloží tokeny vybraného programu typu 05h podle 1Z-016.
 * @param r Stabilní revize s platným indexem nad svými bajty po celou dobu volání.
 * @return Samostatné řádky nebo prázdný výsledek pro jiný typ, neúplné a prázdné programy.
 * @post Data i výběr zůstanou beze změny. Rozsahy platí jen v předané revizi.
 * @throws std::bad_alloc Při nedostatku paměti. */
BasicListing basicListing(const Revision &r);
} // namespace tape

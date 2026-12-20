/** @file rename.hpp
 * @brief Malé okno pro přejmenování jednoho programu na pásce. */
#pragma once
#include <optional>
#include <string>
#include "libs/tape_ops/revision.hpp"

/** @brief Rozpracované jméno jednoho programu.
 * @invariant Platí jen pro revizi a řádek, pro které se okno otevřelo. Pásku samo nemění. */
struct RenameDialog {
    bool ask=false; /**< Požadavek na otevření z klávesy, nabídky nebo lišty. Převezme ho draw(). */
    std::optional<tape::Bytes> field; /**< Potvrzených 17 bajtů jména pro tape::Revision::rename(). Spotřebuje vlastník. */

    /** @brief Převezme požadavek na otevření a načte současné jméno.
     * @param r Živá revize s vybraným programem.
     * @param jp Japonská znaková sada, jinak evropská.
     * @post Okno je otevřené, jen když je vybraný úplný program. */
    void begin(const tape::Revision &r,bool jp);

    /** @brief Vykreslí okno a po potvrzení vyplní field.
     * @param r Tatáž revize. Když se mezitím změnila, okno se zavře jako po Cancel.
     * @param jp Současná znaková sada dokumentu.
     * @pre Hlavní vlákno uvnitř okna pásky, volat každý snímek. */
    void draw(const tape::Revision &r,bool jp);

    /** @brief Posoudí rozepsané jméno proti bajtům programu.
     * @param r Revize, pro kterou se okno otevřelo.
     * @post Nastaví error a warning. Při neprázdném error je výsledek prázdný.
     * @return Celé pole jména, u nezměněného textu původní bajty.
     * @throws std::bad_alloc Při nedostatku paměti. */
    tape::Bytes check(const tape::Revision &r);

    char name[128]{}; /**< Editovaný text v UTF-8. Delší než 16 znaků, aby šla chyba ukázat. */
    std::string error; /**< Důvod, proč jméno nejde použít. */
    std::string warning; /**< Co změna jména přepíše navíc. Potvrzení je pak nevratná volba bez Enteru. */
private:
    bool open=false; /**< Okno je otevřené. */
    bool japanese=false; /**< Znaková sada při otevření. */
    bool exact=true; /**< Zobrazený text jde beze ztráty převést zpět na původní bajty. */
    uint64_t version=0; /**< Revize při otevření. */
    unsigned row=0; /**< Vybraný řádek při otevření. */
    std::string shown; /**< Jméno při otevření. */
    std::string blocker; /**< Důvod, proč tento program přejmenovat nejde, nebo prázdný text. */
};

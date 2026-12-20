/**
 * @file print.hpp
 * @brief Štítky a seznam fyzických záznamů jedné kazety pro tisk z prohlížeče.
 */
#pragma once
#include "revision.hpp"

namespace tape {

/** @brief Parametry jednoho páru štítků ve fyzických jednotkách.
 * @invariant Rozměry se kontrolují před vytvořením výstupu, uživatelský text je UTF-8. */
struct PrintOptions {
    std::string title; /**< Společný název kazety do 256 bajtů, bez automatického přidávání cesty. */
    int width=88; /**< Vnější šířka štítku v milimetrech, 40 až 100. */
    int height=12; /**< Vnější výška štítku v milimetrech, 8 až 30. */
    bool onlyB=false; /**< Při tisku jediného dokumentu označit stranu písmenem B. */
    bool list=true; /**< Za štítky připojit úplný seznam fyzických záznamů. */
};

/**
 * @brief Sestaví samostatnou stránku HTML bez skriptů, externích zdrojů a cest.
 * @param first Vypůjčená revize první strany s odpovídajícím indexem.
 * @param jpFirst Použít japonské znaky jmen první strany.
 * @param second Vypůjčená druhá revize, NULL pro jedinou stranu.
 * @param jpSecond Použít japonské znaky druhé strany, u jediné se ignoruje.
 * @param options Nastavení rozměrů a obsahu, po dobu volání se nemění.
 * @pre Platné indexy a stabilní data. Pouze strukturované páskové obrazy.
 * @return Samostatné HTML v UTF-8. Dokumenty ani souborový systém nemění.
 * @throws std::runtime_error Neplatné volby, nepodporovaný vstup nebo přes 10000 řádků seznamu.
 * @throws std::bad_alloc Při nedostatku paměti.
 */
Bytes cassetteSheet(const Revision &first,bool jpFirst,const Revision *second,bool jpSecond,const PrintOptions &options);

} // namespace tape

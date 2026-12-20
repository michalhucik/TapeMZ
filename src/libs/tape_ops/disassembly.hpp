/**
 * @file disassembly.hpp
 * @brief Statický výpis zvoleného úseku Z80 bez emulace nebo přístupu k paměti počítače.
 */
#pragma once
#include "revision.hpp"
#include <optional>

namespace tape {

/** @brief Umístění souvislého programu bez vlastnictví dat.
 * @invariant Nulová velikost znamená nepodporovaný vstup. Nenulový rozsah patří aktuální revizi. */
struct CodeRange {
    unsigned offset=0; /**< Pozice prvního bajtu těla v souboru. */
    unsigned size=0; /**< Počet dostupných bajtů do 65536. */
    unsigned base=0; /**< Předpokládaná adresa prvního bajtu, bez hlavičky nula. */
    std::optional<unsigned> exec; /**< Vstupní adresa MZF, jen uvnitř těla. */
};

/** @brief Vybere tělo úplného MZF, datový blok ZX nebo krátký binární obraz.
 * @param r Stabilní revize s fyzickým výběrem a platným indexem.
 * @return Pozice pro aktuální revizi, prázdný rozsah u neúplných nebo nevhodných dat.
 * @pre Platný index odpovídá bajtům. Nic nemění, vstup si neponechá.
 * @throws std::bad_alloc Při nedostatku paměti na rozbor hlavičky ZX. */
CodeRange codeRange(const Revision &r);

/** @brief Dekódovaný řádek, vlastní text a neuchovává odkazy do programu.
 * @invariant Délka je 1 až 4 bajty, u prázdného vstupu nula. */
struct Instruction {
    std::string text; /**< Instrukce ve stylu emulátoru, na neúplném konci direktiva DB. */
    unsigned size=0; /**< Počet skutečně dostupných bajtů patřících k řádku. */
    bool unusual=false; /**< Nedokumentovaná kombinace nebo ignorovaný prefix. */
    bool truncated=false; /**< Bajty do konce vstupu nestačily k dokončení instrukce. */
};

/** @brief Dekóduje první instrukci v omezeném výřezu programu.
 * @param data Vypůjčený začátek výřezu, NULL vrátí prázdný výsledek.
 * @param size Dostupné bajty, nejvýše první čtyři se čtou.
 * @param pc Adresa prvního bajtu pro výpočet relativního cíle modulo 65536.
 * @pre Zdroj platí po dobu volání. Nepoužívá globální měnitelný stav.
 * @return Samostatný řádek. U neúplného konce DB pro zbývající bajty, u nulové délky prázdný.
 * @throws std::bad_alloc Při nedostatku paměti. */
Instruction decodeZ80(const uint8_t *data,size_t size,uint16_t pc);

/** @brief Připraví lineární výpis bez domněnek o skocích přes data.
 * @param data Vypůjčené stabilní bajty od první zvolené instrukce.
 * @param size Délka výřezu, maximálně do konce adresového prostoru.
 * @param pc Adresa prvního bajtu v paměti Z80.
 * @return Samostatný text v ASCII, prázdný při nulové délce, NULL nebo přesahu přes FFFFh.
 * @post Žádný soubor se nezapisuje a data se nemění.
 * @throws std::bad_alloc Při nedostatku paměti. */
Bytes listingZ80(const uint8_t *data,size_t size,uint16_t pc);

} // namespace tape

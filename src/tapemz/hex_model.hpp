/**
 * @file hex_model.hpp
 * @brief Převod bajtů do znakové části Hexdumpu bez kreslení.
 */
#pragma once
#include <cstdint>

/** @brief Zobrazovací režimy znakové části výpisu v pořadí jako v mzdisku. */
enum class HexCharset {
    Raw, /**< Tisknutelné sedmibitové ASCII, ostatní bajty tečkou. */
    EuUtf, /**< Evropské kódy Sharp převedené do Unicode. */
    JpUtf, /**< Japonské kódy Sharp převedené do Unicode. */
    EuAscii, /**< Evropské kódy Sharp převedené do ASCII. */
    JpAscii, /**< Japonské kódy Sharp převedené do ASCII. */
    EuCg1, /**< Evropská první sada znakové ROM. */
    EuCg2, /**< Evropská druhá sada znakové ROM. */
    JpCg1, /**< Japonská první sada znakové ROM. */
    JpCg2 /**< Japonská druhá sada znakové ROM. */
};

/** @brief Převede jediný bajt do jedné buňky výpisu.
 * @param mode Platný režim znakové části. Neovlivňuje interpretaci hledaného vzoru.
 * @param value Zdrojový bajt bez převodu řídicích znaků na konec textu.
 * @param out Výstupní prostor pro jeden znak UTF-8 včetně koncové nuly.
 * @pre Platné výstupní pole volajícího. Převodníky Unicode vrací jeden znak.
 * @post Obsahuje tečku pro nepřevoditelný znak nebo kód pro zvolené písmo.
 * Neponechává odkazy na dočasný výstup převodníků. */
void hexCharacter(HexCharset mode,uint8_t value,char (&out)[8]);

/** @brief Pohyb kurzoru ve výpisu. */
enum class HexStep {
    Left, /**< O bajt zpět. */
    Right, /**< O bajt dál. */
    Up, /**< O řádek zpět. */
    Down, /**< O řádek dál. */
    PageUp, /**< O stránku zpět. */
    PageDown, /**< O stránku dál. */
    RowStart, /**< Na začátek řádku. */
    RowEnd, /**< Na konec řádku. */
    Start, /**< Na první bajt výřezu. */
    End /**< Na poslední bajt výřezu. */
};

/** @brief Spočítá nový bajt pod kurzorem.
 * @param step Pohyb. @param at Poloha od začátku výřezu, menší než length.
 * @param length Délka výřezu, kladná a nejvýše 128 MiB. @param cols Bajtů v řádku, kladné. @param rows Řádků na stránce, kladné.
 * @return Poloha od začátku výřezu. Pohyb za okraj končí na prvním nebo posledním bajtu, i v neúplném řádku. */
unsigned hexTarget(HexStep step,unsigned at,unsigned length,unsigned cols,unsigned rows);

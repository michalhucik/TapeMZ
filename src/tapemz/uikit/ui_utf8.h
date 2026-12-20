/**
 * @file   ui_utf8.h
 * @brief  Malé pomocné funkce pro UTF-8 text a řetězce (náhrada použitých funkcí glib).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef MZDISK_UIKIT_UI_UTF8_H
#define MZDISK_UIKIT_UI_UTF8_H

#include <stdbool.h>
#include <stddef.h>

/**
 * @brief Převede UTF-8 text na velká písmena (ASCII a latinka).
 *
 * Mapuje ASCII, Latin-1 Supplement (U+00E0..U+00FE bez U+00F7, U+00FF)
 * a Latin Extended-A (U+0100..U+017F). Ostatní znaky (řečtina, cyrilice,
 * ...) i neplatné bajty zůstanou beze změny. Délka výsledku v bajtech je
 * vždy shodná s délkou vstupu (rozdíl proti glib: "ß" se nezmění na "SS").
 *
 * @param text Vstupní text (UTF-8, ukončený nulou); NULL se nepřijímá.
 * @return Nově alokovaný text; uvolňuje volající pomocí free(). NULL = nedostatek paměti.
 */
char *ui_utf8_strup(const char *text);

/**
 * @brief Převede UTF-8 text na malá písmena pro porovnání bez ohledu na velikost (náhrada casefold).
 *
 * Pravidla a omezení jako ui_utf8_strup(), opačným směrem.
 *
 * @param text Vstupní text (UTF-8, ukončený nulou); NULL se nepřijímá.
 * @return Nově alokovaný text; uvolňuje volající pomocí free(). NULL = nedostatek paměti.
 */
char *ui_utf8_casefold(const char *text);

/**
 * @brief Zkopíruje řetězec do bufferu s ořezem a vždy ho ukončí nulou (jako strlcpy).
 *
 * @param dst  Cílový buffer; při size == 0 se nezapisuje.
 * @param src  Zdrojový text ukončený nulou.
 * @param size Velikost cílového bufferu v bajtech.
 * @return Délka zdrojového textu (bez ukončující nuly).
 */
size_t ui_strlcpy(char *dst, const char *src, size_t size);

#endif /* MZDISK_UIKIT_UI_UTF8_H */

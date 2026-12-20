/**
 * @file   ui_utf8.cpp
 * @brief  Implementace malých pomocných funkcí pro UTF-8 text (kontrakty v ui_utf8.h).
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

#include <stdlib.h>
#include <string.h>

#include "ui_utf8.h"

/**
 * @brief Převede kódový bod na velké nebo malé písmeno (ASCII, Latin-1, Latin Extended-A).
 *
 * @param c     Kódový bod v rozsahu U+0000..U+07FF.
 * @param upper true = na velké písmeno, false = na malé.
 * @return Převedený kódový bod; neznámé znaky se vracejí beze změny.
 */
static unsigned int ui_utf8_map_cp(unsigned int c, bool upper)
{
    if (c < 0x80) {
        if (upper) return (c >= 'a' && c <= 'z') ? c - 0x20 : c;
        return (c >= 'A' && c <= 'Z') ? c + 0x20 : c;
    }
    if (upper) {
        if (c >= 0xE0 && c <= 0xFE && c != 0xF7) return c - 0x20;
        if (c == 0xFF) return 0x178;
        /* Latin Extended-A: páry velké/malé; sudé je velké, liché malé (a opačně v druhém bloku) */
        if (((c >= 0x100 && c <= 0x12F) || (c >= 0x132 && c <= 0x137) || (c >= 0x14A && c <= 0x177)) && (c & 1)) return c - 1;
        if (((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) && !(c & 1)) return c - 1;
    } else {
        if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 0x20;
        if (c == 0x178) return 0xFF;
        if (((c >= 0x100 && c <= 0x12F) || (c >= 0x132 && c <= 0x137) || (c >= 0x14A && c <= 0x177)) && !(c & 1)) return c + 1;
        if (((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) && (c & 1)) return c + 1;
    }
    return c;
}

/**
 * @brief Společná část ui_utf8_strup() a ui_utf8_casefold().
 *
 * @param text  Vstupní text.
 * @param upper Směr převodu.
 * @return Nově alokovaný výsledek se stejnou délkou v bajtech; NULL = nedostatek paměti.
 */
static char *ui_utf8_map(const char *text, bool upper)
{
    const size_t n = strlen(text);
    char *out = (char *)malloc(n + 1);
    if (!out) return NULL;
    size_t i = 0;
    while (i < n) {
        const unsigned char b0 = (unsigned char)text[i];
        if (b0 >= 0xC2 && b0 <= 0xDF && i + 1 < n && ((unsigned char)text[i + 1] & 0xC0) == 0x80) {
            const unsigned int cp = ((unsigned int)(b0 & 0x1F) << 6) | ((unsigned char)text[i + 1] & 0x3F);
            const unsigned int m = ui_utf8_map_cp(cp, upper);
            out[i] = (char)(0xC0 | (m >> 6));
            out[i + 1] = (char)(0x80 | (m & 0x3F));
            i += 2;
        } else {
            out[i] = (b0 < 0x80) ? (char)ui_utf8_map_cp(b0, upper) : (char)b0;
            i++;
        }
    }
    out[n] = '\0';
    return out;
}

char *ui_utf8_strup(const char *text)
{
    return ui_utf8_map(text, true);
}

char *ui_utf8_casefold(const char *text)
{
    return ui_utf8_map(text, false);
}

size_t ui_strlcpy(char *dst, const char *src, size_t size)
{
    const size_t len = strlen(src);
    if (size > 0) {
        const size_t n = (len >= size) ? size - 1 : len;
        memcpy(dst, src, n);
        dst[n] = '\0';
    }
    return len;
}

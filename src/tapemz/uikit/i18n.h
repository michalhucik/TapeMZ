/**
 * @file i18n.h
 * @brief Vazba převzatého uikitu a vrstvy dialogů na katalog TapeMZ!.
 *
 * Nahrazuje `i18n.h` projektu mzdisk. Obsahuje jen makra, která převzaté
 * soubory používají; doménu a jazyk nastavuje aplikace.
 */
#ifndef TAPEMZ_UIKIT_I18N_H
#define TAPEMZ_UIKIT_I18N_H

#include <libintl.h>
#include <stdio.h>

/** @brief Přeloží text při vykreslení. Argument se použije pouze jednou. */
#define _(s) gettext(s)
/** @brief Označí literál k překladu při pozdějším použití, sám nic nepřekládá. */
#define N_(s) s

/** @brief Počet střídaných vyrovnávacích pamětí pro _L(). */
#define L_BUFFERS_COUNT 32
/** @brief Velikost jedné paměti pro _L() v bajtech, delší text se ořízne. */
#define L_BUFFER_SIZE 512

/**
 * @brief Přeloží popisek ovládacího prvku a připojí k němu ID nezávislé na jazyku.
 * @param text Anglický literál, smí už obsahovat vlastní část "##ID".
 * @return Text "překlad##originál" v jedné z L_BUFFERS_COUNT statických pamětí.
 *         Platí do L_BUFFERS_COUNT dalších volání ve stejném souboru.
 * @pre Hlavní vlákno.
 */
static inline const char *_L(const char *text)
{
    static char buffers[L_BUFFERS_COUNT][L_BUFFER_SIZE];
    static int idx = 0;
    char *buf = buffers[idx++ & (L_BUFFERS_COUNT - 1)];
    snprintf(buf, L_BUFFER_SIZE, "%s##%s", gettext(text), text);
    return buf;
}

#endif /* TAPEMZ_UIKIT_I18N_H */

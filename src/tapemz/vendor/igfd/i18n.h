/** @file i18n.h
 * @brief Vazba knihovny ImGuiFileDialog na katalog TapeMZ! */
#pragma once
#include <libintl.h>
/** @brief Přeloží text při vykreslení. Argument se použije pouze jednou. */
#define _(s) gettext(s)
/** @brief Označí literál k překladu při pozdějším použití. */
#define N_(s) s

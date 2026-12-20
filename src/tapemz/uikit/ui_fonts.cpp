/**
 * @file   ui_fonts.cpp
 * @brief  Písma UI: naplnění atlasu ImGui písmy Inter, JetBrains Mono, Lucide a znaky Sharp.
 *
 * Vlastní náhrada ui_fonts.cpp a ui_font_loader.cpp z uikitu, důvod je
 * v UIKIT_ORIGIN.md. Kontrakty jsou v ui_fonts.h.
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

#include <string>

#include "imgui.h"
#include "imgui_internal.h"

#include "CustomFont.cpp" /* data písma ikon výběru souborů (static) */
#include "CustomFont.h"
#include "ui_fonts.h"

/** @brief Neproporcionální písmo; NULL = nenačteno. */
static ImFont *s_mono = NULL;
/** @brief Tučnější písmo; NULL = nenačteno. */
static ImFont *s_bold = NULL;
/** @brief Písmo ikon Lucide; NULL = nenačteno. */
static ImFont *s_icons = NULL;
/** @brief Písmo znaků Sharp; NULL = nenačteno. */
static ImFont *s_sharp = NULL;

/** @brief Referenční velikost zdrojů; poměr ke zdroji ikon IGFD (16) určuje jejich velikost v textu. */
static const float UI_FONTS_SOURCE_SIZE = 15.0f;

/**
 * @brief Přidá do atlasu soubor písma, pokud existuje.
 *
 * Soubor se zkouší otevřít předem: ImGui chybějící soubor hlásí jako chybu
 * uživatele, která v ladicím sestavení ukončí proces. ImFileOpen() bere na
 * Windows cestu v UTF-8, takže složka programu smí mít diakritiku.
 *
 * @param atlas Atlas písem.
 * @param path  Cesta v UTF-8.
 * @param merge true = sloučit do naposledy přidaného písma; false = nové písmo
 *              bez glyfů soukromé oblasti Unicode, kterou mají ikony a znaky Sharp.
 * @return Přidané nebo doplněné písmo; NULL = soubor nejde otevřít.
 */
static ImFont *ui_fonts_add(ImFontAtlas *atlas, const std::string &path, bool merge)
{
    ImFileHandle file = ImFileOpen(path.c_str(), "rb");
    if (!file) return NULL;
    ImFileClose(file);
    static const ImWchar private_area[] = {0xE000, 0xF8FF, 0};
    ImFontConfig cfg;
    cfg.MergeMode = merge;
    if (!merge) cfg.GlyphExcludeRanges = private_area;
    return atlas->AddFontFromFileTTF(path.c_str(), UI_FONTS_SOURCE_SIZE, &cfg);
}

/**
 * @brief Přidá samostatné písmo, které se skládá jen ze symbolů (ikony, znaky Sharp).
 * @param atlas Atlas písem.
 * @param path  Cesta v UTF-8.
 * @return Písmo; NULL = soubor nejde otevřít.
 */
static ImFont *ui_fonts_add_symbols(ImFontAtlas *atlas, const std::string &path)
{
    ImFileHandle file = ImFileOpen(path.c_str(), "rb");
    if (!file) return NULL;
    ImFileClose(file);
    return atlas->AddFontFromFileTTF(path.c_str(), UI_FONTS_SOURCE_SIZE);
}

/**
 * @brief Doplní naposledy přidané písmo o znaky CJK z prvního nalezeného systémového písma.
 *
 * Vlastní písmo CJK TapeMZ! nedodává. Bez systémového písma se znaky kreslí
 * náhradním glyfem.
 *
 * @param atlas Atlas s aspoň jedním písmem.
 */
static void ui_fonts_merge_cjk(ImFontAtlas *atlas)
{
#ifdef _WIN32
    const char *root = getenv("WINDIR");
    if (!root) return;
    const std::string dir = std::string(root) + "/Fonts/";
    if (!ui_fonts_add(atlas, dir + "YuGothR.ttc", true)) ui_fonts_add(atlas, dir + "msgothic.ttc", true);
#elif defined(__APPLE__)
    /* Hiragino Sans je písmo systému, Arial Unicode jeho záloha. */
    for (const char *path : {"/System/Library/Fonts/ヒラギノ角ゴシック W3.ttc",
                             "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
                             "/Library/Fonts/Arial Unicode.ttf"})
        if (ui_fonts_add(atlas, path, true)) break;
#else
    for (const char *path : {"/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
                             "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
                             "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc",
                             "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf"})
        if (ui_fonts_add(atlas, path, true)) break;
#endif
}

bool ui_fonts_load(ImFontAtlas *atlas, const char *res_dir)
{
    s_mono = s_bold = s_icons = s_sharp = NULL;
    if (!atlas) return false;
    const std::string dir = res_dir ? res_dir : "";

    const bool have_base = res_dir && ui_fonts_add(atlas, dir + UI_FONTS_BASE_FILE, false);
    if (!have_base) atlas->AddFontDefault();
    if (res_dir) ui_fonts_add(atlas, dir + "lucide.ttf", true);
    { /* ikony výběru souborů */
        static const ImWchar range[] = {ICON_MIN_IGFD, ICON_MAX_IGFD, 0};
        ImFontConfig cfg;
        cfg.MergeMode = true;
        atlas->AddFontFromMemoryCompressedBase85TTF(FONT_ICON_BUFFER_NAME_IGFD, 16, &cfg, range);
    }
    ui_fonts_merge_cjk(atlas);
    if (!res_dir) return false;

    s_mono = ui_fonts_add(atlas, dir + "JetBrainsMono-Regular.ttf", false);
    if (s_mono) ui_fonts_merge_cjk(atlas);
    s_bold = ui_fonts_add(atlas, dir + "Inter-SemiBold.ttf", false);
    if (s_bold) ui_fonts_merge_cjk(atlas);
    s_icons = ui_fonts_add_symbols(atlas, dir + "lucide.ttf");
    s_sharp = ui_fonts_add_symbols(atlas, dir + "mzglyphs.ttf");
    return have_base;
}

ImFont *ui_font_text(void)
{
    if (!ImGui::GetCurrentContext()) return NULL;
    ImGuiIO &io = ImGui::GetIO();
    if (io.FontDefault) return io.FontDefault;
    return (io.Fonts && io.Fonts->Fonts.Size > 0) ? io.Fonts->Fonts[0] : NULL;
}

ImFont *ui_font_mono(void)
{
    return s_mono;
}

ImFont *ui_font_bold(void)
{
    return s_bold;
}

ImFont *ui_font_icons(void)
{
    return s_icons;
}

ImFont *ui_font_sharp(void)
{
    return s_sharp;
}

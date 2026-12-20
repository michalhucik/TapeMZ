# Původ modulu uikit

Sdílený UI modul převzatý z emulátoru mz800new (`src/ui-imgui/uikit/`) přes
kopii v projektu mzdisk (`src/mzdisk/libs/uikit/`), která už nepotřebuje glib.

- Emulátor: commit `8a391437e` (poslední změna uikitu, 2026-12-18)
- mzdisk: commit `f7f6ebcc` (uikit podle emulátoru `250c013de`)
- Převzato: 2026-12-19

## Pravidlo

**Kanonická kopie je emulátor.** Změny převzatých souborů se dělají
v emulátoru a sem se přenášejí kopií a opakováním úprav z tabulky. Místní
úprava je dovolená jen tam, kde je níže uvedená. Komentáře převzatých souborů
se nepřepisují, ani když zmiňují zkoušky emulátoru nebo mzdisk.

## Soubory a úpravy

| Soubor | Úpravy |
|---|---|
| `ui_theme.h/.cpp` | z emulátoru, jen cesty include |
| `ui_tokens.h` | z emulátoru, cesty include a jantarový akcent (odchylka 1) |
| `ui_table_tool.h/.cpp` | z mzdisku, cesty include, doplněné makro `UI_TOOL_ROW_SELECTABLE_FLAGS` z `8a391437e` |
| `ui_form.h/.cpp`, `ui_widgets.h/.cpp`, `ui_window.h/.cpp`, `ui_scale.h/.cpp`, `ui_utf8.h/.cpp` | z mzdisku, jen cesty include |
| `IconsLucide.h` | beze změny, licence v `IconFontCppHeaders-licence.txt` |
| `ui_fonts.h` | rozhraní z mzdisku, popis zdrojů přepsaný, navíc `ui_font_sharp()` |
| `ui_fonts.cpp` | vlastní soubor (odchylka 2) |
| `i18n.h` | vlastní soubor, makra `_`, `N_` a `_L` nad katalogem TapeMZ! |

Jen TapeMZ!: `toolbar.hpp`, `literal.hpp`, `mzglyphs.*`, `mz_vcode.*`.
Nepřevzaté: `ui_font_loader.*`, `ui_chip.*` a `ui_scale_cfg.*`.

## Odchylky

1. **Akcent je jantarový.** Jiné hodnoty mají jen `UI_COL_ACCENT`,
   `UI_COL_ACCENT_FILL`, `UI_COL_ACCENT_TEXT` a `UI_COL_ACCENT_FILL_HOVER`.
2. **Vlastní načítání písem.** `ui_font_loader.cpp` ověřuje a čte soubory přes
   `stat()` a `fopen()`, které ve Windows neberou cestu v UTF-8. TapeMZ! hledá
   písma ve složce programu, která smí mít diakritiku, a proto používá
   `ImFileOpen()` a `AddFontFromFileTTF()`. Znaky CJK bere z písma systému
   (Windows, Linux i macOS),
   `NotoSansJP` se nedodává. Ikony Lucide jsou i v základním písmu a znaky
   Sharp proto mají písmo vlastní.

Odchylky kopie mzdisku proti emulátoru platí i tady: převod velikosti písmen
v `ui_utf8.cpp` zná jen ASCII, Latin-1 a Latin Extended-A, a první umístění
okna v `ui_window.cpp` je vždy střed hlavního viewportu.

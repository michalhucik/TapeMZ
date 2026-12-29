/**
 * @file click_probe.h
 * @brief Sonda UI pro externí harness GUI (jen ve zvláštním buildu `TAPEMZ_CLICK_PROBE`).
 *
 * Sonda implementuje háčky Dear ImGui pro Test Engine (`IMGUI_ENABLE_TEST_ENGINE`:
 * ImGuiTestEngineHook_ItemAdd/_ItemInfo/_Log a ImGuiTestEngine_FindItemDebugLabel)
 * bez knihovny Test Engine. V každém snímku sbírá prvky UI (ID, popisek, okno,
 * obdélník, příznaky) a vykreslené texty (click_probe_text(), volané z ImDrawList::AddText
 * jako odchylka TapeMZ v `vendor/imgui/imgui_draw.cpp`). Na vyžádání (soubor `<cesta>.req`)
 * je na konci snímku zapíše jako JSON do souboru z proměnné prostředí
 * `TAPEMZ_CLICK_PROBE_FILE`. Harness (`tests/gui-click/`) podle nich najde prvek
 * podle popisku nebo textu a klikne na něj skutečným vstupem systému (Windows, nebo X11
 * pod virtuálním X serverem).
 *
 * Produkční build sondu neobsahuje (makra a soubory se přidávají jen s CMake volbou
 * `TAPEMZ_CLICK_PROBE`, výstup `build/desktop-click/` přes `make gui-click-probe`).
 *
 * Sonda nic nepřehrává a o scénářích neví. Na rozdíl od `probe.cpp` (TAPEMZ_UI_PROBE) jen vypisuje,
 * co je na obrazovce; vstup posílá harness přes operační systém. Převzato z mzdisku (`src/mzdisk/ui_probe.cpp`).
 *
 * Vlákna: vše se volá z UI vlákna (stejného jako ImGui), bez zámků.
 */

#ifndef TAPEMZ_CLICK_PROBE_H
#define TAPEMZ_CLICK_PROBE_H

#ifdef TAPEMZ_CLICK_PROBE

/**
 * @brief Připraví sondu: převezme cílový soubor z proměnné `TAPEMZ_CLICK_PROBE_FILE`.
 *
 * Proměnná `GUI_ID_LOG` navíc zapne kontrolu duplicitních ID: když dva různé prvky jednoho snímku mají
 * stejné ID, připíše se do uvedeného souboru řádek s oknem, popiskem a polohami. Na sběru nezávisí.
 *
 * Bez proměnné `TAPEMZ_CLICK_PROBE_FILE` (nebo s prázdnou) nedělá nic a sonda zůstane vypnutá. Háčky prvků
 * (`TestEngineHookItems`) zapíná až požadavek harnessu, viz click_probe_frame_end().
 *
 * @pre Existuje aktuální kontext ImGui (po ImGui::CreateContext()).
 * @post Při zadaném souboru je sonda připravená, sběr je vypnutý.
 */
void click_probe_init ( void );

/**
 * @brief Na konci snímku obslouží požadavek harnessu: zapne sběr, nebo zapíše sebraný snímek.
 *
 * Volá se jednou za snímek po ImGui::Render() a po UpdatePlatformWindows(), aby
 * odpovídaly i pozice a HWND oken mimo hlavní okno. Bez sběru jen zkontroluje soubor
 * `<cesta>.req` (vytvoří ho harness); když existuje, zapne sběr pro následující snímek
 * (háčky prvků a textů do té doby nic nedělají). Na konci sebraného snímku `.req` smaže
 * a stav zapíše do dočasného souboru, který nahradí cílový (MoveFileEx / rename), čtenář
 * tak nikdy nevidí půlku zápisu. Když zápis selže (soubor má otevřený čtenář), sběr
 * zůstane zapnutý a zápis se zopakuje v dalším snímku. Soubor `<cesta>.drop` převede na
 * události puštění souborů ze systému.
 *
 * @pre click_probe_init() proběhlo v tomtéž kontextu.
 * @post Data snímku jsou prázdná; sběr je zapnutý jen do zápisu vyžádaného stavu.
 */
void click_probe_frame_end ( void );

#endif /* TAPEMZ_CLICK_PROBE */

#endif /* TAPEMZ_CLICK_PROBE_H */

# Původ prohlížeče souborů (ImGuiFileDialog)

ImGuiFileDialog v0.6.8 (upstream `aiekick/ImGuiFileDialog`) ve variantě
emulátoru mz800new. K nám přišel přes mzdisk. Kanonickou kopii vede
emulátor, obecné opravy patří tam.

| Zdroj | Commit | Stav |
|---|---|---|
| mz800new `src/libs/igfd/` | `9d7b0ad59` (2026-12-19) | všechny opravy `.cpp` a `.h` do tohoto commitu |
| mzdisk `src/mzdisk/libs/igfd/` | `cabf36d8` (2026-12-19) | navíc opravy zavíracího křížku a trojúhelníku sbalení, v kódu označené `mzdisk:` |

Jednotlivě převzato z mz800new `b67381d5f` (2026-12-29): výšku řádku výpisu souborů a složek měří clipper
(`m_FileListClipper`, `m_PathListClipper`), poslední řádky dlouhého výpisu jdou doscrollovat. Ostatní změny emulátoru
po `9d7b0ad59` převzaté nejsou.

`dirent/` a `LICENSE` jsou shodné s mzdiskem. `CustomFont.cpp` má jiné
formátování a `i18n.h` je náš.

## Místní odchylky

`ImGuiFileDialogConfig.h`: cesta k ImWidgets, velikosti v KiB, MiB a GiB, jiná ikona míst.

`ImGuiFileDialog.cpp` a `.h`:

- Alt+šipky, F5 a Ctrl+H (na macOS Shift+Cmd+tečka): historie složek, nadřazená složka, obnovení, názvy s tečkou
  (`m_DrawNavigation()`, `FileManager::Refresh()`).
- Ctrl+F vybere filtr a Ctrl+L pole se jménem.
- Dlouhá cesta se sbalí do nabídky nadřazených složek, jednotlivá složka se zkrátí
  na dostupnou šířku. Proto tu není `inNamePathButton()` z emulátoru.
- Panel míst ustoupí seznamu souborů, když je dialog úzký. Skupiny míst mají přeložené názvy.
- Ručně zadané jméno nebo cesta má přednost před výběrem (`FileManager::NameEdited()`).
  Neexistující složka dialog nezavře.
- Výběr více souborů: Shift v dialogu pro jeden soubor vybírá jako běžný klik
  a Ctrl+A respektuje nejvyšší počet.
- Přípony se porovnávají bez rozlišení velikosti písmen, i když jich jméno má míň než filtr.
- Přepínač panelu míst má barvy záhlaví.
- Potvrzení jména záložky ukončí úpravu.
- Cíle pro testy v sestavení se sondou (`TAPEMZ_UI_PROBE`).

Záložky ukládá TapeMZ! vlastními předvolbami, ne přes `SerializePlaces()`.

## Převzetí nové verze

Třícestné sloučení po převodu konců řádků na LF: základ je emulátor ve výše
uvedeném commitu, jedna strana tato kopie, druhá nový emulátor. Po něm
upravit commit v tabulce a spustit `make gui-test` a `make gui-harness`.

# Proklikávání TapeMZ! skutečnou myší a klávesnicí

Harness spustí běžnou aplikaci, najde prvek podle textu na obrazovce a klikne na něj vstupem operačního systému.
Výsledek ověřuje hlavně čtením souborů na disku. Aplikace o scénáři neví a není v žádném testovacím režimu.
Doplňuje `tests/gui-harness/`: ten přehrává události uvnitř programu a hodí se na matici jazyků a měřítek.

Převzato ze sesterského projektu mzdisk.

## Části

| Soubor | Co dělá |
| --- | --- |
| `src/tapemz/click_probe.cpp` | Sonda. Na požádání vypíše do JSON okna, prvky, texty, fokus a otevřené dotazy. Nic nepřehrává. |
| `clickapp.py` | Třída `App`: start, čtení sondy, hledání prvků, klik, tah, klávesy, text, snímky, stráž vstupu. |
| `input_x11.py`, `input_win32.py` | Vstup a okna systému (XTest, SendInput) se stejným rozhraním. |
| `xrun.sh` | Virtuální plocha Xvfb se správcem oken openbox. Uživateli nebere myš ani klávesnici. |
| `runner.py` | Spustí scénáře, zapíše `results.jsonl`, při chybě uloží snímky. |
| `steps.py` | Společné kroky: tlačítko, dotaz, nabídka, řádek záznamu, prohlížeč souborů. |
| `tapes.py` | Syntetické MZF a MZT a nezávislé čtení jmen ze souboru. |
| `scen_core.py`, `scen_dialogs.py`, `scen_edit.py`, `scen_hex.py`, `scen_panels.py` | Scénáře: základ, dotazy a ukončení, rozepsané hodnoty v panelu Edit, úpravy bajtů v Hexdumpu, formuláře panelů. |
| `scen_look.py`, `scen_explore.py` | Prohlídka panelů a dialogů: snímky a výpis textů. Začni jimi, když píšeš nový scénář. |

## Spuštění v Linuxu a WSL

```bash
make gui-click-probe
tests/gui-click/xrun.sh python3 tests/gui-click/scen_core.py /tmp/vystup            # všechny scénáře
tests/gui-click/xrun.sh python3 tests/gui-click/scen_core.py /tmp/vystup save drag  # jen vybrané
```

Potřebuje Xvfb, openbox, xkbcomp a python3 s Pillow (XCB). Bez práv správce stačí balíky rozbalit a cestu dát do
`CLICK_XROOT`. WSLg připojuje `/tmp/.X11-unix` jen pro čtení, běh tam proto potřebuje vlastní připojení:

```bash
unshare -rm bash -c 'mount -t tmpfs tmpfs /tmp/.X11-unix && chmod 1777 /tmp/.X11-unix && exec "$@"' _ \
    tests/gui-click/xrun.sh python3 tests/gui-click/scen_core.py /tmp/vystup
```

SDL z jiné než systémové složky se zadá přes `LD_LIBRARY_PATH`.

`make test-gui-click` sestaví program a pustí sady `scen_core` a `scen_dialogs` (jiné vybere `GUI_CLICK_SETS`)
postupně pod `xrun.sh`. Výsledky jsou v `build/gui-click/`, cíl skončí chybou při FAIL nebo ERROR. Pouští ho CI
v úloze Linux.

Každý běh má vlastní plochu, skripty jde pouštět souběžně. Víc než tři najednou v mzdisku dávaly falešné chyby časování.

## Spuštění ve Windows

`input_win32.py` posílá vstup celému počítači a **bere myš a klávesnici**. Každý běh předem domluv s uživatelem. Pohne-li
myší nebo přepne okno, harness skončí kódem 3 a bez nové domluvy se znovu nespouští. Pro odezvu oken bez vstupu slouží
soukromá plocha v `tests/gui-harness/windows_desktop.py`, ta nic nebere.

Vrstva pro Windows je převzatá z mzdisku. Pro TapeMZ! je vyzkoušená na scénářích oken a dotazů ze `scen_dialogs.py`,
ostatní sady ve Windows zatím neběžely. Klávesy posílá jako skenkódy, písmena ale podle rozložení okna v popředí:
v české QWERTZ jsou Z a Y prohozené a Ctrl+Z by jinak program dostal jako Ctrl+Y.

## Jak psát scénář

1. `scen_look.py` nebo `scen_explore.py` ti vypíše skutečné texty a jména oken.
2. Scénář je funkce `scen_<jméno>(ctx)`. `ctx.check(podmínka, věta)` zapíše PASS nebo FAIL a pokračuje.
3. Výsledek ověř mimo aplikaci: `tapes.names(soubor)`, `tapes.digest(soubor)`. Text "uloženo" v okně nestačí.
4. Očekávání piš podle toho, co má vidět uživatel, ne podle kódu.
5. Nová chyba dostane nejdřív scénář, který padá, a teprve pak opravu.

Pravidla, která se v mzdisku vyplatila:

- Klik drží tlačítko 80 ms a kurzor jede plynule. Klik nulové délky hlásí SDL pod openboxem dvakrát.
- Po vstupu čekej na snímky (`settle`) nebo na stav (`wait`), ne pevnou dobu.
- Souřadnice mezi Pythonem a C++ předávej jako celá čísla. V českém prostředí čte `sscanf` desetinnou čárku.
- Obsah vstupních polí sonda nehlásí. Rozepsanou hodnotu poznáš podle stavu "Unapplied values" v panelu Edit, Save v liště
  je povolené i pro ni.
- Tlačítka uikit nemají popisek v prvku, hledají se podle vykresleného textu (`steps.button()`).
- "TapeMZ!" mají v titulku všechna okna. Hlavní od samostatných rozliší `clickapp.belongs()`.
- Systémové chybové okno sonda nevidí a program při něm stojí. `xrun.sh` podstrčí vlastní `zenity`, text vrátí
  `App.system_box()`. Platí to pro SDL 3.4.22. Verze 3.3.0 kreslí okno sama, harness pak jen pozná, že program neodpovídá
  (`App.responds()`), scénář skončí chybou a je pomalejší. Jakmile budou chyby v okně aplikace, náhrada půjde odstranit.
- Snímky po vyhodnocení smaž.

## Co znamená FAIL

- `duplicate ImGui ID`: dva různé prvky jednoho snímku mají stejné ID. Řádek uvádí okno, popisek (tlačítka uikitu ho
  nehlásí) a polohu obou prvků. Kontroluje se ve všech scénářích, i u prvků mimo viditelnou část panelu.
Scénáře popisují chování, jaké má mít uživatel. FAIL je nalezená chyba programu nebo odchylka od mzdisku, ne chyba harnessu.

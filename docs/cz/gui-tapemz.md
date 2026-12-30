# TapeMZ! - příručka grafického rozhraní

Verze aplikace: 0.2.0. Součást projektu [TapeMZ](https://github.com/michalhucik/TapeMZ).

> **Upozornění:** Pracujte vždy s kopií souboru pásky, nikdy s originálem. Autor neposkytuje žádnou záruku
> a neodpovídá za ztrátu ani poškození dat. Program je šířen pod licencí GPLv3.

TapeMZ! otevírá obrazy pásek a nahrávky pro počítače Sharp MZ a ZX Spectrum. Ukazuje jejich obsah, přehrává je,
upravuje, převádí mezi formáty a pomáhá číst poškozené nahrávky.

Příručka používá názvy prvků tak, jak je program zobrazuje v češtině. Snímky ukazují malé pásky vytvořené jen pro tuto
příručku. Přehled zkratek a stručná nápověda v jazyce programu jsou přímo v něm pod F1 a Shift+F1.

## 1. Spuštění

Spusťte `tapemz` (ve Windows `tapemz.exe`). Soubory otevřete tlačítkem **Otevřít**, puštěním do okna nebo jako parametry:

```
tapemz [--new-process] [--video-driver auto|windows|x11|wayland] [soubor ...]
```

| Volba | Význam |
|-------|--------|
| `--new-process` | Spustí samostatný program, i když už TapeMZ! běží. |
| `--video-driver D` | Vybere ovladač obrazu. V Linuxu jsou samostatná systémová okna k dispozici jen s `x11`, i přes XWayland. S `wayland` zůstanou pásky uvnitř hlavního okna. |
| `--` | Konec voleb, vše za ním jsou soubory. |
| `--version`, `--help` | Vypíše verzi nebo použití a skončí. |

Další spuštění předá soubory už běžícímu programu se stejnou složkou nastavení. Samostatný program otevře
**Soubor > Spustit další instanci**.

Souborový dialog začne ve složce, kterou jste naposledy potvrdili, při ukládání ve složce posledního ukládání, jinak
posledního otevření. Napoprvé začne v pracovní složce programu, a když je to kořen disku (na macOS po otevření z Finderu),
ve složce Dokumenty.

### 1.1 Podporované soubory

| Soubor | Co s ním jde dělat |
|--------|--------------------|
| MZF, M12, MZT | Programy Sharp MZ. Prohlížení, úpravy, přehrávání, převod. |
| TMZ, TZX | Páskové obrazy s bloky. Některé bloky TZX jde jen prohlížet. |
| TAP | Pásky ZX Spectrum. Samotná přípona formát neurčuje, rozhoduje obsah. |
| WAV | Nahrávky. Přehrávání, značky, převod na TMZ a obnova. Sestavení s knihovnou libsndfile otevře i další zvukové formáty, například FLAC. |
| BIN | Binární data, ze kterých jde vytvořit MZF nebo ZX TAP. |
| ZIP | Vybere pásku uvnitř archivu. Archiv se nemění, pracovní kopii uložte zvlášť. |
| tmzsession | Uložená práce s nahrávkou: výběr, značky a nastavení detekce. |

Dokument může mít nejvýš 128 MiB a 262144 položek. U větší nahrávky WAV nabídne otevření výběr úseku.

## 2. Okno

![Úvodní obrazovka](img/gui-empty.png)

Nahoře je nabídka a lišta s nejčastějšími příkazy, vlevo panely otevřené pásky, uprostřed obsah zvoleného panelu a dole
ovládání přehrávání. Stavový řádek ukazuje výsledek poslední operace a údaje o pásce.

![Seznam bloků pásky TMZ](img/gui-records.png)

Panely přepínáte myší nebo klávesami:

| Klávesa | Panel | K čemu je |
|---------|-------|-----------|
| Ctrl+1 | Info | Souhrn souboru a vybrané položky. |
| Ctrl+2 | Záznamy, u TMZ a TZX Bloky | Seznam obsahu a práce s ním. |
| Ctrl+3 | Signál | Průběh signálu, přehrávání, výběr úseku. |
| Ctrl+4 | Zpráva | Nálezy kontroly. |
| Ctrl+5 | Hexdump | Bajty souboru a jejich úprava. |
| Ctrl+6 | Editace | Pořadí, časování, vkládání bloků, dělení stran. |
| Ctrl+7 | Obnova | Čtení programů z nahrávky WAV. |
| Ctrl+8 | Export | Převod do jiného formátu. |
| Ctrl+9 | Emulátor | Vyzkoušení kopie pásky v emulátoru. |
| Ctrl+D | Porovnat | Rozdíly mezi páskami a duplicity. |
| Ctrl+L | Tok řízení | Skoky, smyčky a větvení v TZX a TMZ. |

Panely, které pro otevřený soubor nedávají smysl, v seznamu nejsou.

## 3. Záznamy a bloky

Klik vybere položku, Ctrl a Shift výběr rozšíří, Ctrl+A vybere všechny viditelné. Po otevření není vybráno nic, pruh vlevo
jen označuje aktuální řádek. Vpravo je inspektor s podrobnostmi, jeho šířku změníte tažením.

- **Export MZF** (Ctrl+E) uloží program do samostatného souboru, **Vložit MZF** (Insert) ho na pásku přidá.
- Soubory MZF, M12 a MZT puštěné na řádek seznamu se vloží do pásky. Při tažení seznam vyznačí hranici mezi řádky, kam
  půjdou. Okno **Vložit MZF** ukáže pozici, pořadí souborů změníte šipkami, **Náhled spojené pásky** připraví výsledek
  a **Vložit na pozici** (na konci **Přidat na konec**) ho potvrdí. **Otevřít samostatně** a **Přidat do dávky** pásku
  nezmění. Vkládat jde jen do neseřazeného a nefiltrovaného seznamu, jinak se soubory otevřou jako při puštění do okna.
- **Odebrat** (Del) se nejdřív zeptá. Ctrl+Z vrátí celé odebrání najednou.
- **Přejmenovat**, klávesa F2, změní jméno programu.
- Dvojklik na program v MZF a MZT ho uloží do souboru, u bloku TMZ a TZX ukáže jeho bajty. Enter ukáže bajty vždy.
- Ctrl+F přejde do filtru. Klik na záhlaví sloupce seřadí, další obrátí a třetí vrátí pořadí pásky.
- **Kódování** mění jen zobrazení názvů ve znakové sadě Sharp, data pásky se nemění.

**Přesun a kopírování.** Tažením řádků změníte pořadí na pásce. Tažením do jiné pásky se položky zkopírují, s klávesou Ctrl
přesunou. Funguje i Ctrl+C a Ctrl+V. Skupiny a smyčky vybírejte celé.

**Programy v BASICu a strojovém kódu.** V nabídce Zobrazení je **Výpis BASICu (1Z-016)** pro programy typu 05h
a **Disassemblování Z80**.

## 4. Signál a přehrávání

![Signál celé pásky](img/gui-signal.png)

Tlačítko **Připravit signál** vytvoří zvuk celé pásky. Přehrávání spustí mezerník nebo **Přehrát**. Svislé čáry s čísly
označují začátky položek.

- Tažením vyberete úsek, Ctrl a kolečko mění přiblížení, Shift a kolečko posouvá.
- Dvojklik vybere úsek mezi značkami nebo hranicemi položek.
- Hlasitost a ztlumení mění jen poslech, ne export.
- Pásku můžete místo poslechu odeslat do počítače Sharp, viz oddíl 5.
- Když páska obsahuje zastavení, přehrávání čeká na **Pokračovat**.

Dlouhá páska se celá připravuje v paměti, nejvýš 256 MiB zvuku.

## 5. Linka k počítači Sharp

PC a počítač Sharp MZ nebo ZX Spectrum můžete propojit dvěma zvukovými kabely: jedním z výstupu PC do počítače, druhým
z počítače do vstupu PC. TapeMZ! pak pásku rovnou odešle do počítače a z počítače nahraje. Nejlépe k tomu poslouží
zvuková zařízení, která jinak nepoužíváte, aby se zvuk ostatních programů nedostal na linku.

### Nastavení

**Soubor > Nastavení** (Ctrl+,), oddíl **Zvuk**:

| Položka | Význam |
|---------|--------|
| Výstup do počítače | Zařízení, ze kterého vede kabel do počítače. |
| Úroveň výstupu | Úroveň odesílaného signálu, výchozí 100 %. |
| Obrátit polaritu výstupu | Obrátí polaritu odesílaného signálu. |
| Zkušební tón | Pustí do výstupu sekundový tón 1 kHz se zvolenou úrovní a polaritou. |
| Vstup z počítače | Zařízení, do kterého vede kabel z počítače. |
| Obrátit polaritu vstupu | Výchozí volba polarity pro záznam. |
| Zařízení pro poslech | Reproduktory nebo sluchátka pro volbu Poslech a pro odposlech. |

- U vstupu běží měřidlo, dokud je Nastavení otevřené. Ukazuje oba kanály a počet vzorků na mezích rozsahu.
- Hodnoty se vyzkoušejí hned, uloží se až tlačítkem **Uložit**.
- Stejně pojmenovaná zařízení mají v seznamu číslo, například `Line (2)`. Když se jejich počet změní, vyberte zařízení
  znovu.
- Uložené zařízení, které právě chybí, zůstane v seznamu označené jako nedostupné. Program ho nikdy sám nenahradí
  jiným a po odpojení při přehrávání nepřejde na reproduktory. Po připojení stačí znovu **Přehrát**, cíl vybírat
  nemusíte. Seznam v Nastavení obnoví **Obnovit zařízení**.
- Výchozím zařízením systému pro zvuk by linka být neměla. Když jím je, Nastavení ukáže červené upozornění, že se na
  linku dostanou zvuky ostatních programů. Volba Poslech a odposlech se pak na výchozím zařízení nespustí a je třeba
  zvolit konkrétní zařízení pro poslech.

### Odeslání pásky do počítače

Ve spodní liště nebo na konci panelu Signál (**Výstup přehrávání**) zvolte cíl **Poslech**, nebo **Odeslat do počítače**.

- Poslech hraje do zařízení pro poslech, platí pro něj posuvník hlasitosti a ztlumení.
- Odeslat do počítače hraje na linku s úrovní a polaritou z Nastavení. Obojí se čte při spuštění přehrávání a během
  odesílání se nemění, ani při opakování nebo skoku. Změna se uplatní po pauze nebo zastavení.
- Exportované soubory ani data pásky se úrovní a polaritou nikdy nemění.
- Volba cíle patří otevřené pásce, neukládá se a nová páska začíná na Poslech.
- Celý úsek do nejbližšího zastavení se do fronty zvuku předá hned při spuštění. Přesouvání okna ani krátké zaseknutí
  programu proto odesílání nepřeruší. Kdyby zvuk přesto došel dřív, program odesílání zastaví a oznámí, že se přerušilo.
- V úzkém okně jsou úroveň odesílání, tlačítko Odposlech a jeho hlasitost v panelu Signál místo spodní lišty.
- Na linku odesílá vždy jen jedna páska. Během odesílání nejde spustit záznam ani zkušební tón.
- Když linka není nastavená nebo zařízení chybí, program nabídne **Otevřít nastavení**.

### Záznam z počítače

**Soubor > Nahrát zvuk** (Ctrl+R). Dialog má předvolený vstup linky a jeho polaritu a ukazuje úroveň signálu už před
volbou souboru. Jiný zdroj zvolený v dialogu pak platí jen pro tento záznam. Bez nastaveného vstupu linky dialog nabídne
výchozí nahrávací zařízení a zdroj, který vyberete, zůstane zvolený i pro další záznamy do ukončení programu.

- **Obrátit polaritu** se zapíše přímo do souboru WAV. Při dekódování proto polaritu znovu neobracejte. Během záznamu
  volbu změnit nejde.
- Program žádá systém o vstup bez úprav zvuku (potlačení šumu, automatická úroveň), pokud běží s knihovnou SDL 3.4 nebo
  novější. Se starší o to nežádá. Zda to ovladač dodrží, záleží na systému a zařízení.

### Odposlech linky

Tlačítko **Odposlech** hraje do zařízení pro poslech. Co uslyšíte, záleží na místě:

- v Nastavení a v dialogu záznamu vstup z počítače,
- v přehrávači (spodní lišta nebo panel Signál při cíli Odeslat do počítače) odesílaný signál, a to jen po dobu
  přehrávání. Vstup z počítače tam slyšet není.

Po spuštění programu je odposlech vždy vypnutý.

- Tlačítko svítí, dokud odposlech chcete, a vypnout jde vždy. Text pod ním, v přehrávači nápověda tlačítka, říká, zda
  právě opravdu hraje.
- Hlasitost odposlechu nastavuje posuvník u tlačítka, výchozí je 25 %. Neukládá se a úroveň odesílání ani nahrávku
  nemění. Když se posuvník do lišty nevejde, najdete ho v panelu Signál.
- Hraje se zpožděním a nepřesně.
- Do výstupu linky odposlouchávat nejde, zařízení pro poslech musí být jiné.

### Rady

- Výstup PC nastavte v systému i v programu co nejvýš. Když se v počítači nahrání nezdaří, zkuste druhou polaritu.
- Program posílá vysokou úroveň signálu jako kladný vzorek. Tak ji čte vstup READ počítače MZ-800 s přepínačem 4
  systémového přepínače v poloze ON (změřeno na MZ-800). V poloze OFF počítač signál z konektoru obrací, zapněte
  proto Obrátit polaritu výstupu. Zvuková karta nebo kabel mohou polaritu obrátit také.
- Citlivost vstupu program nastavit neumí, použijte nastavení zvuku v systému.
- Chování se skutečnými zařízeními závisí na zvukové kartě a ovladači. Program si zařízení nevyhrazuje, jiné programy
  je mohou dál používat.

## 6. Zpráva o kontrole

![Nález ve Zprávě](img/gui-report.png)

Každou pásku program po otevření a po každé změně zkontroluje. Zpráva vypíše neúplné a poškozené položky, dvojklik ukáže
související bajty. Při neshodě kontrolního součtu je znám jen kontrolovaný rozsah, ne konkrétní vadný bajt. Kontrola
struktury nezaručuje, že páska půjde nahrát do skutečného počítače.

Zprávu jde uložit do souboru.

## 7. Hexdump

![Hexdump vybraného bloku](img/gui-hexdump.png)

**Výběr** ukazuje jen aktuální položku, **Celý soubor** i hlavičku kontejneru. Ctrl+G přejde na pozici v souboru, Ctrl+F
hledá bajty nebo text a F3 pokračuje na další shodu. Ve vzoru nahradí otazník libovolnou číslici, například `A? ?? ?F`.

**Úprava bajtů.** Tužka v liště zapne úpravy. Pište šestnáctkové číslice, klávesa Tab přepne na znaky. Hlavičky, struktura
a kontrolní součty jsou zamčené. Ctrl+Enter zapíše všechny změněné bajty na pásku jako jeden krok historie. Uložení souboru
je zapíše také.

## 8. Úpravy pásky

![Panel Editace](img/gui-edit.png)

Panel mění pořadí položek, jejich časování a parametry, vkládá pauzy, skupiny, smyčky a další bloky, rozděluje pásku na dvě
strany a spojuje pásky. Co jde změnit, záleží na formátu a typu vybrané položky.

Novou pásku založí **Nová páska** (Ctrl+Shift+T): prázdné TMZ 1.1 nebo TZX 1.20, MZF z binárního souboru nebo data pro BASIC.

## 9. Ukládání

Všechny změny probíhají v paměti, soubor na disku se změní až uložením. Ctrl+Z a Ctrl+Y změny vrací a opakují.

- Ctrl+S uloží na místo bez dotazu.
- Když soubor mezitím změnil jiný program, můžete uložení zrušit, uložit jinam nebo přepsat.
- **Uložit jako** pokračuje s novým souborem, **Uložit kopii jako** ponechá otevřený původní.
- Soubor otevřený v jiném okně se nikdy nepřepíše.
- F5 načte soubor znovu z disku a vymaže historii změn.

Program zapisuje nejdřív do pracovního souboru vedle cíle, například `kazeta.tmz.tapemz-part`, a cíl nahradí až po
úplném zápisu. Když zápis přeruší pád programu nebo odpojení disku, pracovní soubor zůstane a může obsahovat neúplná
data. Další uložení pod stejným jménem se odmítne a hláška pracovní soubor jmenuje. Zkontrolujte ho a smažte, nebo
uložte pod jiným jménem. V Linuxu a macOS na svazcích bez pevných odkazů (FAT, exFAT) si nový soubor nejdřív
zabere jméno prázdným souborem. Po přerušení v tu chvíli může pod cílovým jménem zůstat i prázdný soubor.

Při zavření neuložené pásky se program zeptá. Při ukončení nabídne seznam všech neuložených pásek najednou.

## 10. Export

![Export do zvuku s výsledkem](img/gui-export.png)

Cílem může být zvuk (WAV), TMZ 1.1, TZX 1.20, MZT, MZT s rychlostmi pro UniCMT nebo ZX TAP. **Náhled exportu** (Ctrl+Enter)
výsledek připraví a ukáže jeho velikost, délku a upozornění na to, co se převodem ztratí. Teprve potom jde uložit.
Původní soubor se nemění.

Zpráva o exportu ve formátu JSON zaznamená otisky vstupu a výstupu a použité nastavení.

## 11. Obnova z nahrávky

![Výsledek analýzy nahrávky](img/gui-recovery.png)

1. Otevřete nahrávku WAV, nebo ji pořiďte příkazem **Soubor > Nahrát zvuk** (Ctrl+R, viz oddíl 5). Původní nahrávku
   si uschovejte.
2. V panelu Obnova stiskněte **Analyzovat vše**. Chcete-li jen část, vyberte ji nejdřív v panelu Signál.
3. Zkontrolujte sloupce Hlavička a Tělo. Na snímku má první kopie programu výpadek signálu a program použil druhou, kterou
   počítače Sharp MZ na pásku ukládají.
4. Potvrďte, že jste výsledky zkontrolovali, a otevřete je jako TMZ nebo uložte.

Nenajde-li analýza nic, zkuste obrátit polaritu, zvolit druhý kanál nebo v nastavení detekce zapnout Schmittův klopný obvod
s hodnotou 0,25. Obnova umí uložit i neúplné programy a chybějící data doplní nulami, takový výsledek vždy ověřte.

Značky a nastavení detekce uchová relace (`.tmzsession`), kterou uložíte vedle nahrávky.

## 12. Porovnání

![Porovnání dvou pásek](img/gui-compare.png)

Panel Porovnat najde duplicity na jedné pásce, nebo porovná dvě otevřené pásky po položkách. Vyberte druhou pásku v seznamu
nahoře.

## 13. Dávkový převod

![Dávkový převod](img/gui-batch.png)

**Soubor > Dávkový převod** (Ctrl+B) převede více souborů najednou. Přidejte soubory nebo složku, zvolte cíl a výstupní složku
a připravte náhled. Než dávku spustíte, uvidíte všechny cílové cesty. Dávka existující soubory nepřepisuje a čte verze z disku,
neuložené změny proto nejdřív uložte.

Ve jménu výstupu znamená `{stem}` jméno zdroje bez přípony, `{index}` pořadí od jedné a `{side}` stranu kazety.

**Vytvořit katalog sbírky** místo převodu sestaví prohledávatelný seznam programů na všech přidaných páskách.

## 14. Štítky a emulátor

**Soubor > Štítky kazety** (Ctrl+Shift+P) uloží štítek se seznamem programů jako HTML k vytištění. Tiskněte v měřítku 100 %.

Panel **Emulátor** vloží kopii pásky do emulátoru mz800emu, který je potřeba nainstalovat zvlášť. Používejte jen emulátor,
kterému důvěřujete. Úspěšná zkouška nezaručuje, že se páska načte i na skutečném počítači.

## 15. Více oken

Ctrl+N otevře další okno. Pásky jdou mezi okny přesouvat příkazy v nabídce Zobrazení a Ctrl+P najde otevřenou pásku podle
jména. Zavření hlavního okna ukončí program.

**Zobrazení > Obnovit rozvržení** vrátí okna na obrazovku a obnoví šířky.

## 16. Nastavení

![Nastavení](img/gui-settings.png)

**Soubor > Nastavení** (Ctrl+,) volí jazyk, velikost rozhraní od 75 do 150 %, kódování názvů a chování při otevírání.
Nedávné soubory a složky se pamatují i po ukončení, zde to jde vypnout. Oddíl **Zvuk** nastavuje linku k počítači
(viz oddíl 5). **Obnovit výchozí hodnoty** vrátí na výchozí i zvuková zařízení.

Nastavení je v souboru `desktop.conf` ve složce, kterou dialog ukazuje. Ve Windows je to obvykle
`%APPDATA%\SharpMZ\TapeMZ`, v Linuxu `~/.local/share/SharpMZ/TapeMZ` (s nastavenou proměnnou `XDG_DATA_HOME`
`$XDG_DATA_HOME/SharpMZ/TapeMZ`) a na macOS `~/Library/Application Support/SharpMZ/TapeMZ`. Jinou existující
složku zadáte proměnnou prostředí `TAPEMZ_CONFIG_DIR`.
Poškozený soubor nastavení program přejmenuje na `desktop.conf.bad` a pokračuje s výchozím nastavením. Dřívější
takové soubory ponechá jako `desktop.conf.bad.2` až `desktop.conf.bad.10`.

## 17. macOS

Na macOS používejte místo Ctrl klávesu Cmd. Nabídky, tipy tlačítek a okno Klávesové zkratky ji ukazují
jako ⌘. V souborovém dialogu zobrazí názvy začínající tečkou ⇧⌘. (tečka) jako ve Finderu, ⌘H tam skryje
program. Aplikaci `TapeMZ.app` sestaví `make portable-mac`. Není podepsaná certifikátem vývojáře Apple, proto ji
systém po stažení zablokuje. Postup povolení je v přiloženém souboru `README-macOS.txt`.

Soubory TMZ, TZX, TAP, MZF, MZT, M12 a nahrávky WAV otevřete z Finderu volbou **Otevřít v aplikaci** nebo puštěním
na ikonu TapeMZ! v Docku. Výchozím programem pro tyto soubory se TapeMZ! sám nenastaví, to jde změnit v okně
**Informace** ve Finderu. Soubor se otevře do prázdného okna, jinak do nového, a okno přijde do popředí. Když je
otevřený dotaz, přijde do popředí okno s dotazem a soubor se otevře po jeho zavření.

Nastavení je ve složce `~/Library/Application Support/SharpMZ/TapeMZ` (viz oddíl 16).

## 18. Kam dál

- [Přehled projektu](TapeMZ.md) - formát TMZ, knihovny a nástroje.
- Převody z příkazové řádky: [mzf2tmz](tools-mzf2tmz.md), [tmz2mzf](tools-tmz2mzf.md), [tmz2wav](tools-tmz2wav.md),
  [wav2tmz](tools-wav2tmz.md).
- [Specifikace TMZ 1.1](tmz-v1.1-specification.md).

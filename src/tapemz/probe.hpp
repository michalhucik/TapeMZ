/** @file probe.hpp
 * @brief Řízení skrytého testu přes události ImGui, jen v sestavení se sondou. */
#pragma once
#include "preferences.hpp"
/** @brief Zapamatuje střed posledního prvku aktuálního snímku.
 * @param name Název sledovaného prvku, kopíruje se.
 * @param inputWidth Kladná šířka vstupu bez popisku v pixelech, nula pro celý prvek.
 * @post Při přesahu určeného cíle přes horní nebo dolní okraj výřezu požádá
 * o svislý posun pro příští snímek. Skrytý prvek nelze stisknout.
 * @pre Hlavní vlákno ihned po vykreslení prvku. */
void probeItem(const char *name,float inputWidth=0);

/** @brief Zapamatuje souřadnice viditelného cíle uvnitř kresleného řádku.
 * @param name Název cíle, kopíruje se.
 * @param x Vodorovná souřadnice v prostoru ImGui.
 * @param y Svislá souřadnice v prostoru ImGui.
 * @pre Aktivní snímek GUI s platným ořezem. Mimo výřez cíl nezaregistruje. */
void probePoint(const char *name,float x,float y);
/** @brief Zapamatuje pravé tlačítko patičky modálního okna, tedy jeho hlavní volbu.
 * @param name Název cíle, kopíruje se.
 * @details Uvnitř modálního okna platí pro ně, jinak pro nejvyšší otevřený dotaz.
 * @pre Hlavní vlákno ve snímku, který patičku nakreslil. Bez modálního okna cíl nezaregistruje. */
void probeDialog(const char *name);
/** @brief Ověří, že sonda našla viditelný prvek po posledním vyčištění cílů.
 * @param name Vypůjčený klíč předaný probeItem.
 * @return True při nalezení, jinak false. Žádné vedlejší účinky.
 * @pre Hlavní vlákno po vykreslení snímku scénáře s pravidelným čištěním cílů. */
bool probeVisible(const char *name);
/** @brief Vloží výběr jazyka z TAPEMZ_CHOOSE, kliknutí v Settings a obsluhu filtru, dvojkliku, hledání, výběru 17 bajtů názvu a prohlížeče souborů do fronty ImGui.
 * V režimu TAPEMZ_RESET vyzkouší zrušení vnitřního potvrzení, zrušení celého návrhu a uložení výchozích hodnot.
 * Před naplánovaným kliknutím přes tapButton vyžádá posun podle ořezu prvku bez ohledu na velikost okna.
 * TAPEMZ_CLOCK mění takt po potvrzení a rozbalí obě varianty náhledu časové základny.
 * TAPEMZ_WAVE_TAIL ověří oba stavy souhlasu s obnovou konce PCM16 a otevření poslední minuty.
 * TAPEMZ_WAVE_SCAN přetáhne výběr přes špičku uprostřed dlouhého WAV a zvětší výřez.
 * TAPEMZ_HANDLES kontroluje i historii výřezu, mikrosekundy a přepnutí ztlumení.
 * TAPEMZ_HANDLES zkusí odesílání bez linky, potom ho s výstupem ovladače dummy zvolí v liště, přepne příposlech,
 * spustí přehrávání, potvrdí odpojení a v panelu vrátí poslech.
 * TAPEMZ_HANDLES projde značku v obou směrech a dvojklikem vybere zbytek nahrávky.
 * TAPEMZ_HANDLES vybere rozsah u značky, posune pravý úchyt, zruší levý a zadá čísla vzorků.
 * TAPEMZ_REMOVE nejprve zruší Delete a poté potvrdí odebrání přes lištu.
 * TAPEMZ_REORDER přetáhne nesouvislý výběr na začátek téže pásky a ověří historii.
 * TAPEMZ_TAB prochází prázdné okno a TAPEMZ_HEX_TAB zkouší potvrzení adresy přes Tab a zrušení přes Escape.
 * Po přepnutí oken a historie v Nastavení přejede myší také přes jejich nápovědu.
 * TAPEMZ_KEY_UP ponechá řízení kláves přímo frontě SDL.
 * TAPEMZ_ZOOM zkouší myš, šipky, zadání čísel a návrat měřítka při zrušení.
 * TAPEMZ_SUGGEST po neshodě potvrdí předvyplněné jméno ze třetí verze relace.
 * TAPEMZ_LINK_GOOD vybírá nahrávku relace po neshodě. TAPEMZ_CANCEL_LINK zkouší oba stupně zrušení.
 * TAPEMZ_LIST přejde na zdrojové bajty řádku BASICu a uloží rozvinutý výpis.
 * TAPEMZ_Z80 přejde z adresy spuštění na zdrojové bajty a uloží lineární výpis.
 * TAPEMZ_SHEET vybere druhou stranu kazety a uloží tiskovou stránku přes prohlížeč.
 * TAPEMZ_ROUTE připraví signál a přejde na první průchod smyčkou v tabulce řazené podle času.
 * TAPEMZ_NAV_DPI ověří cestu od uvítání přes Ctrl+O až k chybným bajtům a zpět bez myši.
 * TAPEMZ_MASK pokračuje přes kraje, stránkování, změnu směru se Shift a tažení z hex do ASCII.
 * TAPEMZ_MASK hledá překrývající se výskyty v Hexdumpu klávesami Enter, F3 a Shift+F3.
 * TAPEMZ_KEYS ověří pohyb a rozsah ve změněném pořadí, psaní do filtru a detail přes Enter.
 * TAPEMZ_SORT kliká na čísla řádků mimo dělicí čáry. Ověří oba směry řazení, výběr ve výřezu a původní pořadí.
 * TAPEMZ_SIDES ověří rozdělení, hraniční kapacitu a otevření obou stran.
 * TAPEMZ_PUT_DROP přetáhne soubor dvakrát, nejprve zruší náhled a potom potvrdí vložení.
 * TAPEMZ_ZIP vybere položku filtrem nebo zruší dialog. Při TAPEMZ_ZIP_SAVE vybere druhý řádek a uloží kopii na zadanou novou cestu.
 * TAPEMZ_LOCATE zruší první pokus o dohledání a při druhém zadá novou cestu klávesnicí.
 * TAPEMZ_ZX_CREATE vytvoří CODE z BIN nebo vloží dvojici z hexadecimálních dat a ověří historii.
 * TAPEMZ_PART_PREVIEW zkouší chybu, nový souhlas a zápis základny v části 46h.
 * TAPEMZ_INSERT_CLOCK založí 43h, zkusí starý souhlas a po potvrzení ověří oba směry historie.
 * TAPEMZ_INPUT_FOLDER přidá složku s volitelným průchodem podadresářů.
 * TAPEMZ_BATCH_CSV zkontroluje export výsledků přes dialog po uložení nebo chybě vstupu.
 * TAPEMZ_BATCH_DETAIL otevře detail a přejde na zdroj nebo zapsaný výstup.
 * TAPEMZ_BATCH_SIDE zobrazí seznam, otevře volbu strany a vybere B pro šablonu názvu.
 * TAPEMZ_SETTINGS_DPI zvolí jazyk systému a přepne všechny čtyři volby Nastavení.
 * TAPEMZ_AUDIO_SETTINGS vybere v Nastavení výstup i vstup linky, pustí zkušební tón, uloží a dialog znovu otevře.
 * TAPEMZ_GRAPH přejde ve schématu na cíl i zdroj a zapne filtr varování v nabídce.
 * TAPEMZ_HARDWARE upraví ID v 33h, zkontroluje neznámou položku i historii.
 * TAPEMZ_BRANCH v režimu Edit upraví první popisek původního 28h a ověří historii.
 * Jinak vloží skok nebo nabídku, provede Undo, Redo a cílené odstranění.
 * TAPEMZ_WRAP zadá konec rozsahu a název skupiny nebo zvolí smyčku, potom vrátí a zopakuje změnu a odstraní jen značky.
 * TAPEMZ_BALANCE v testu stran vyžádá návrh řezu a otevře navržené strany.
 * TAPEMZ_JOIN připraví a potvrdí náhled nové pásky ze dvou souborů.
 * TAPEMZ_PUT ověří vložení programů přes IGFD, náhled, potvrzení a historii.
 * TAPEMZ_EXTRACT_ONE potvrdí nabídnuté jméno v prohlížeči přes Ctrl+L a Enter.
 * TAPEMZ_EXTRACT_ROWS zadává cílovou složku pro Ctrl+E nad výběrem programů MZT.
 * TAPEMZ_BATCH_DECODE nastaví práh pro dávkové dekódování rušeného WAV a potvrdí náhled i zápis.
 * TAPEMZ_BATCH_WRITE ověří nový souhlas po návratu ze seznamu výstupů.
 * TAPEMZ_COLLECTION sestaví katalog, uloží CSV a vybere konkrétní záznam.
 * TAPEMZ_BASIC založí pásku přes Ctrl+Shift+T, výběr DAT a potvrzení profilu BASIC.
 * TAPEMZ_EXPORT_JSON uloží popis náhledu před potvrzením ztrát a poté
 * po zrušení dialogu uloží schválený zvuk do TAPEMZ_EXPORT_WAV bez nového výpočtu.
 * TAPEMZ_WIDTHS táhne rozdělovač dvou panelů, po restartu dvojklikem obnoví šířku jednoho.
 * TAPEMZ_MOVE_UNIT přesune skupinu se smyčkou a vyvolá Undo i Redo.
 * TAPEMZ_HYSTERESIS zopakuje prázdný výsledek s prahem 0,25.
 * TAPEMZ_MEDIA přepne na záznamy, TAPEMZ_REPLAY spustí obnovené průchody analýzy
 * TAPEMZ_RENAME ověří F2 a ochranu výplně názvu MZF, s TAPEMZ_RENAME_MOUSE používá panel Edit
 * a TAPEMZ_BYTE upraví bajt TAP, 15h či 35h včetně návratu i opakování změny.
 * V režimu TAPEMZ_TAGS zobrazí poslední stránku metadat a následující chybu v přehledu.
 * TAPEMZ_FORMAT_FILTER změní filtr přípon po výběru souboru a ověří viditelná jména.
 * TAPEMZ_PICK_FILES zvolí všechny soubory, rozsah nebo jednotlivé soubory v opačném pořadí.
 * TAPEMZ_FOLDER odmítne neexistující složku a ověří opravu zadání přes Ctrl+L.
 * TAPEMZ_TYPED přepíše myší vybraný soubor přes klávesnici.
 * TAPEMZ_VISITS kontroluje dvojklik na složku i soubor pod kurzorem po změně výpisu.
 * V režimu TAPEMZ_LITERAL otevře dvojklikem řádek se speciálními znaky v názvu souboru.
 * Při TAPEMZ_PARENT nejprve přejde přes nabídku dlouhé cesty do nadřazené složky.
 * V režimu TAPEMZ_PLACES ovládá přidání, přejmenování nebo odstranění záložky a zavře dialog klávesou Escape.
 * Pro stabilní dvojklik nastavuje testovací snímek na 1/60 s.
 * @param frame Číslo snímku od nuly. Při čekání na pracovní vlákno se může opakovat.
 * @pre Hlavní vlákno mezi aktualizací SDL a začátkem snímku. */
void probeFrame(int frame);
/** @brief Porovná předvolby s uloženými hodnotami a načteným překladem.
 * @param prefs Živý stav po scénáři.
 * @param path Testovací soubor UTF-8. Oba argumenty jsou vypůjčené.
 * @return True při shodě, jinak false a diagnostika na stderr.
 * @pre Volá hlavní vlákno po posledním snímku. */
bool probeCheck(const Preferences &prefs,const std::string &path);

/** @brief Přetáhne myší položku mezi dvěma skrytými viewporty bez pohybu systémového kurzoru.
 * TAPEMZ_CHECKS přepíná políčka místo výběru myší s klávesami Ctrl a Shift.
 * @param frame Číslo snímku od nuly, roste o jednu.
 * TAPEMZ_GROUP vybere rozsah a vynechá řádek, TAPEMZ_CLIPBOARD následně použije
 * všechny viditelné řádky přes Ctrl+A, Ctrl+C a Ctrl+V místo přetažení.
 * TAPEMZ_ROW_MENU ve skupinovém testu otevře pravým tlačítkem nabídku zdroje
 * a cíle a vybere kopírování a vložení myší bez změny rozsahu.
 * TAPEMZ_APPEND přesune cíl na konec, při vložení použije Ctrl+Shift+V.
 * @pre Hlavní vlákno po zpracování SDL před snímkem, dvě okna v pohledu záznamů.
 * @post Při nenalezení zdroje nebo cíle událost vynechá, kontrola výsledku selže. */
void probeDrag(int frame);

/** @brief Odešle přes SDL kombinaci Ctrl+pravý Alt+S a pak Ctrl+levý Alt+S.
 * @param frame Číslo snímku sondy výběru souboru.
 * @param window ID vedlejšího okna SDL, do něhož se mají události doručit.
 * @return False, pokud SDL odmítlo některou událost nebo chybí cílové okno.
 * @pre Hlavní vlákno před zpracováním událostí SDL, okno existuje od předchozí fáze.
 * @post Ve snímcích 94, 95, 102 a 103 přidá stisk či uvolnění tří kláves.
 * Klávesnice systému ani jeho fronta vstupu se nemění. */
bool probeCopyKeys(int frame,unsigned window);

/** @brief Otevře okno, prohlížeč a zadá cestu z TAPEMZ_PICK klávesnicí.
 * @param frame Číslo snímku od nuly.
 * @pre Hlavní vlákno před snímkem, prázdná aplikace a existující testovací soubor.
 * Volitelná cesta TAPEMZ_PICK_SAVE musí vést na nový soubor v testovací složce.
 * Od snímku 45 sonda vyvolá Ctrl+Shift+S a přepíše návrh jména touto cestou.
 * Volitelný TAPEMZ_PICK_COPY využije probeCopyKeys pro uložení do další nové cesty a potvrzení Ctrl+S
 * na výstupu z předchozí fáze. Pátá fáze zruší F5 a potvrdí nové načtení přes lištu.
 * Každá fáze trvá 45 snímků.
 * @post Události jsou ve frontě ImGui. Nenalezené pole způsobí selhání následné kontroly. */
void probePick(int frame);

/** @brief Ověří nabídku nebo příjem binárních dat přes skutečnou schránku SDL.
 * @param mode Režim local s ovladačem dummy nebo send, insert či append na vyhrazeném X11.
 * @param marker Cesta pro oznámení připravenosti odesílatele. Po odstranění skončí.
 * @pre Hlavní vlákno s inicializovaným SDL na izolovaném displeji. Proměnná
 * TAPEMZ_ISOLATED_CLIPBOARD určuje testovací formát MZF, MZT, TAP, TZX nebo TMZ.
 * Pro MZT čte TAPEMZ_SPEED_SOURCE a ověřuje časování převzaté mimo výběr.
 * @return Nula při úspěchu, jedna při chybě nebo vypršení limitu.
 * @post Odesílatel nahradí systémovou schránku. Skryté okno uvolní následné SDL_Quit. */
int probeClipboard(const char *mode,const char *marker);

/** @brief Přepne dvě pásky filtrem cesty a šipkami, omezí výsledky na neuložené a zruší hledání bez shody.
 * @param frame Číslo snímku od nuly, roste po jedné.
 * @pre Hlavní vlákno po SDL před snímkem, první ze dvou cest obsahuje alpha.
 * @post Události jsou ve frontě ImGui. Při chybě cíle selže kontrola v hlavní smyčce. */
void probeSwitch(int frame);

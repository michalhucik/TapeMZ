/**
 * @file dialogs_imgui.h
 * @brief Render sdílené vrstvy dialogů mzdisk GUI (ImGui, C++).
 *
 * Tenká vrstva modálů nad `ui_form_*` a `ui_dialog_footer_*`
 * (uikit se nemění; vzor `media_unsaved_dialog.cpp` a
 * `membrowser_fill_dialog.cpp` emulátoru mz800new). Tvary odpovídají
 * buňkám konceptu `d2-modals-v2.png` (`d2-modals.spec.md`):
 * - A: mzdisk_dlg_confirm() - potvrzení s textem, řádky a hláškou patičky,
 * - B: mzdisk_dlg_file_exists() - volba při existujícím souboru,
 * - C: mzdisk_dlg_error() - chybový modál s řádky File a Reason,
 * - D: mzdisk_dlg_form_begin() / mzdisk_dlg_form_end() a mzdisk_dlg_rename()
 *   - formulář v modálu; s destruktivní akcí mzdisk_dlg_form_end_danger(),
 *   jen s tlačítkem Close mzdisk_dlg_form_end_close(),
 * - E: mzdisk_dlg_unsaved() - neuložené změny (volitelně se seznamem),
 * - F: mzdisk_dlg_confirm_list() - destruktivní potvrzení se seznamem,
 *   mzdisk_dlg_move_loss() - totéž s třetí volbou Copy (přesun s Quick Diskem),
 *   mzdisk_dlg_file_changed() - Save přes soubor změněný na disku.
 * Zpráva bez řádků (MM) se kreslí `ui_message_modal()` přes
 * mzdisk_dlg_message(), která hlídá frontu modálů (mzdisk_dlg_modal_busy()).
 *
 * @par Společná pravidla všech modálů vrstvy
 * - Funkce se volá každý snímek uvnitř okna, nad kterým má modál stát
 *   (okno session nebo `##MainWindow`), na stejné úrovni zásobníku ID.
 * - Při `*open == true` a volném zásobníku modálů otevře popup
 *   `"<title>###<id>"` (`ImGuiWindowFlags_AlwaysAutoResize |
 *   ImGuiWindowFlags_NoSavedSettings`, okraj `UI_WINDOW_PAD`, titulek
 *   v liště, bez křížku) uprostřed kořenového okna volajícího
 *   (`ui_modal_center_next()` s vlastním počítadlem
 *   `UI_MODAL_RECENTER_FRAMES`). Je-li otevřený jiný modál, čeká
 *   (vrací -1) a nic neotevírá: `OpenPopup()` z jiného okna by otevřený
 *   modál zavřel. Čeká i ve snímku, ve kterém se jiný modál vrstvy zavřel:
 *   klávesa, která rozhodla jeden dotaz, tak nikdy neplatí pro další
 *   (stejný modál má ve všech oknech stejná ID tlačítek) a nový dotaz vždy
 *   dostane svůj výchozí fokus.
 * - Otevře-li se modál v okně, které nemá fokus (dotaz v cílovém okně po
 *   drag and drop), dostane ho nejdřív toto okno a aktivuje se i jeho okno
 *   systému, je-li aktivní jiné okno mzdisku. Po zavření tak zůstane fokus
 *   i cíl globálních zkratek v okně, které se ptalo.
 * - `*open == false` u otevřeného popupu ho zavře bez výsledku (-1).
 * - Po výsledku volá `ui_modal_consume_keys()` (Enter ani Esc, které
 *   modál vyřídil, nedostane okno pod ním), zavře popup a nastaví
 *   `*open = false`. Výjimka: `MZDISK_DLG_UNSAVED_SAVE` nechá modál
 *   otevřený, zavře ho volající přes `*open = false` po úspěšném uložení.
 * - Esc = Cancel. Enter potvrzuje jen PRIMARY tlačítko nedestruktivních
 *   modálů, Save v Unsaved Changes a OK formuláře; destruktivní tlačítko
 *   (`UI_BUTTON_DANGER`) Enter nebere, výchozí fokus navigace má Cancel
 *   a Enter, který nestojí na jiném tlačítku patičky, = Cancel. Enter
 *   ze snímku otevření se nepočítá.
 * - Šířka modálu se počítá v témže snímku z titulku, obsahu a řady
 *   tlačítek (`ImGui::SetNextWindowContentSize()`), text se zalamuje jen
 *   na mezerách na `UI_CONFIRM_WRAP`.
 *
 * @par Vlákna
 * Jen UI vlákno, uvnitř snímku ImGui. Vrstva drží malý statický stav
 * (počítadla polohy podle ID popupu, časy posledního otevření a zavření
 * modálu, rozpracovaný formulář mezi mzdisk_dlg_form_begin()
 * a mzdisk_dlg_form_end()).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#ifndef MZDISK_DIALOGS_IMGUI_H
#define MZDISK_DIALOGS_IMGUI_H

#ifndef __cplusplus
#error "dialogs_imgui.h je jen pro C++"
#endif

#include "imgui.h"
#include "../uikit/ui_form.h"
#include "dialogs.h"


/**
 * @brief Řádek popisek / hodnota modálu (ui_form_row).
 *
 * Popisek se kreslí hlavní barvou, hodnota jen pro čtení vedlejší barvou
 * (UI_COL_TEXT_SECONDARY), s `warn` jantarově, volitelně neproporcionálním písmem.
 *
 * @par Vlastnictví a životnost:
 * Řetězce jsou už přeložené a stačí platné po dobu volání funkce
 * vrstvy, která řádek dostala.
 */
typedef struct st_MZDISK_DLG_ROW {
    const char *label;  /**< Přeložený popisek řádku; NULL = řádek bez popisku. */
    const char *value;  /**< Hodnota; NULL = "". Delší hodnota se zalomí na šířku sloupce prvků. */
    bool mono;          /**< true = hodnota písmem JetBrains Mono (jména souborů, cesty). */
    bool warn = false;  /**< true = hodnota jantarově (UI_COL_AMBER): skutečná ztráta dat. */
} st_MZDISK_DLG_ROW;


/**
 * @brief Zadání potvrzovacího modálu (buňka A) pro mzdisk_dlg_confirm().
 *
 * @par Invarianty:
 * - `title` a `confirm_label` nejsou NULL.
 * - `rows == NULL` právě když `row_count == 0` (záporný počet = 0).
 *
 * @par Vlastnictví a životnost:
 * Všechny řetězce i pole `rows` jsou ve vlastnictví volajícího a stačí
 * platné po dobu volání; vrstva si nic neukládá.
 */
typedef struct st_MZDISK_DLG_CONFIRM {
    const char *title;                  /**< Přeložený titulek (lišta modálu). */
    const char *text;                   /**< Přeložený text; NULL = bez textu, "\n" dělí řádky. */
    const st_MZDISK_DLG_ROW *rows;      /**< Řádky popisek / hodnota pod textem; NULL = bez řádků. */
    int row_count;                      /**< Počet řádků v `rows`. */
    const char *warning;                /**< Přeložená hláška patičky nad tlačítky; NULL = bez hlášky. */
    en_UI_FOOTER_TONE warning_tone;     /**< Barva hlášky (UI_FOOTER_TONE_ERROR pro nevratné akce). */
    const char *confirm_label;          /**< Popisek potvrzovacího tlačítka (tvar `_L()`). */
    bool destructive;                   /**< true = UI_BUTTON_DANGER bez Enteru, Enter = Cancel; false = PRIMARY s Enterem. */
} st_MZDISK_DLG_CONFIRM;


/**
 * @brief Potvrzovací modál (buňka A): text, řádky, hláška patičky, Cancel a akce.
 *
 * Tlačítka zleva Cancel (`UI_BUTTON_DEFAULT`) a akce `c->confirm_label`:
 * destruktivní (`c->destructive`) je `UI_BUTTON_DANGER` bez Enteru
 * (výchozí fokus navigace má Cancel, Enter mimo tlačítko akce = Cancel),
 * jinak `UI_BUTTON_PRIMARY` s Enterem a výchozím fokusem. Hláška
 * `c->warning` leží v patičce pod linkou nad tlačítky
 * (`ui_dialog_footer_begin_messages()`). Esc = Cancel.
 *
 * @param id   Stabilní ID modálu bez "###" (unikátní v rámci okna volajícího).
 * @param open Řídí viditelnost; nesmí být NULL. Po výsledku false.
 * @param c    Zadání modálu; nesmí být NULL.
 * @return 1 = potvrzeno, 0 = zrušeno (Cancel, Esc, Enter u destruktivní akce),
 *         -1 = čeká, modál není otevřený nebo čeká na volný zásobník modálů;
 *         -1 i při NULL `id`, `open`, `c`, `c->title` nebo `c->confirm_label` (nic se nekreslí).
 * @pre Uvnitř okna, UI vlákno; `c->title` a `c->confirm_label` nejsou NULL.
 * @post Při 0 nebo 1 je `*open == false` a popup zavřený.
 */
int mzdisk_dlg_confirm ( const char *id, bool *open, const st_MZDISK_DLG_CONFIRM *c );


/**
 * @brief Destruktivní potvrzení se seznamem (buňka F), např. Delete N files.
 *
 * Seznam leží ve vnořeném okně s okrajem `UI_COL_BORDER` přes šířku těla,
 * řádky neproporcionálním písmem; výška je min(item_count, 8) řádků, nad
 * 8 položek má seznam svislý posuvník. Tlačítka Cancel a `confirm_label`
 * (`UI_BUTTON_DANGER` bez Enteru); výchozí fokus navigace má Cancel, Enter
 * mimo tlačítko akce = Cancel, Esc = Cancel.
 *
 * @param id            Stabilní ID modálu bez "###".
 * @param open          Řídí viditelnost; nesmí být NULL.
 * @param title         Přeložený titulek; nesmí být NULL.
 * @param items         Položky seznamu (už převedené na UTF-8); smí být NULL při item_count 0.
 * @param item_count    Počet položek.
 * @param confirm_label Popisek destruktivního tlačítka (tvar `_L()`); nesmí být NULL.
 * @return 1 = potvrzeno, 0 = zrušeno, -1 = čeká; -1 i při NULL `id`, `open`,
 *         `title` nebo `confirm_label` (nic se nekreslí).
 * @pre Uvnitř okna, UI vlákno.
 * @post Při 0 nebo 1 je `*open == false`.
 */
int mzdisk_dlg_confirm_list ( const char *id, bool *open, const char *title, const char *const *items,
                              int item_count, const char *confirm_label );


/**
 * @brief Výsledek mzdisk_dlg_move_loss().
 */
typedef enum en_MZDISK_DLG_LOSS {
    MZDISK_DLG_LOSS_PENDING = -1,   /**< Čeká, modál není otevřený nebo čeká na volný zásobník modálů. */
    MZDISK_DLG_LOSS_CANCEL = 0,     /**< Nic nepřenášet (Cancel, Esc, Enter). */
    MZDISK_DLG_LOSS_COPY = 1,       /**< Přenést a zdroj nechat. */
    MZDISK_DLG_LOSS_MOVE = 2        /**< Přenést a zdroj smazat. */
} en_MZDISK_DLG_LOSS;


/**
 * @brief Dotaz přesunu, při kterém cíl nevrátí všechny údaje souborů nebo ze zdroje nejde mazat.
 *
 * Text, seznam souborů (jméno neproporcionálním písmem, těsně pod ním údaje
 * malým písmem barvou UI_COL_TEXT_SECONDARY, mezi soubory mezera
 * MZDISK_DLG_LIST_GROUP_GAP; posuvník jako mzdisk_dlg_confirm_list()), věta pod seznamem a tlačítka Cancel, Copy
 * a Move anyway (`UI_BUTTON_DANGER` bez Enteru). Výchozí fokus navigace má
 * Cancel; Enter mimo Copy a Esc = Cancel.
 *
 * @param id         Stabilní ID modálu bez "###".
 * @param open       Řídí viditelnost; nesmí být NULL.
 * @param text       Přeložený text nad seznamem; smí být NULL.
 * @param items      Jména souborů v UTF-8; smí být NULL při item_count 0.
 * @param details    Přeložené ztracené údaje pod jmény (index jako @p items); smí být NULL.
 * @param item_count Počet souborů; 0 = bez seznamu.
 * @param note       Přeložená věta pod seznamem; smí být NULL.
 * @param allow_move false = ze zdroje nejde mazat, tlačítko Move anyway chybí (jen Copy a Cancel).
 * @return en_MZDISK_DLG_LOSS; MZDISK_DLG_LOSS_PENDING i při NULL `id` nebo
 *         `open` (nic se nekreslí). S @p allow_move false nikdy MZDISK_DLG_LOSS_MOVE.
 * @pre Uvnitř okna, UI vlákno.
 * @post Po jiném výsledku než MZDISK_DLG_LOSS_PENDING je `*open == false`.
 */
int mzdisk_dlg_move_loss ( const char *id, bool *open, const char *text, const char *const *items,
                           const char *const *details, int item_count, const char *note, bool allow_move );


/**
 * @brief Výsledek mzdisk_dlg_file_changed().
 */
typedef enum en_MZDISK_DLG_CHANGED {
    MZDISK_DLG_CHANGED_PENDING = -1,    /**< Čeká, modál není otevřený nebo čeká na volný zásobník modálů. */
    MZDISK_DLG_CHANGED_CANCEL = 0,      /**< Neukládat (Cancel, Esc, Enter). */
    MZDISK_DLG_CHANGED_SAVE_AS = 1,     /**< Uložit do jiného souboru. */
    MZDISK_DLG_CHANGED_OVERWRITE = 2    /**< Přepsat změněný soubor. */
} en_MZDISK_DLG_CHANGED;


/**
 * @brief Dotaz, když se ukládaný soubor od načtení změnil.
 *
 * Věta mzdisk_dlg_file_changed_reason(), jméno souboru neproporcionálním
 * písmem, věta o zahození změn a tlačítka Cancel, Save As... a Overwrite
 * (`UI_BUTTON_DANGER` bez Enteru). Výchozí fokus navigace má Cancel; Enter
 * mimo Save As... a Esc = Cancel.
 *
 * Overwrite je prvních 0,5 s po otevření zakázané (myš i klávesnice; čas
 * ze snímků ImGui, z jednoho nejvýš 0,1 s, takže zaseknutý snímek ochranu
 * neukončí): leží na místě Save All v seznamu disků při ukončení
 * a druhý klik dvojkliku by jinak přepsal soubor bez přečtení dotazu.
 * Cancel, Save As... a Esc platí hned.
 *
 * @param id           Stabilní ID modálu bez "###".
 * @param open         Řídí viditelnost; nesmí být NULL.
 * @param name         Jméno souboru v UTF-8; smí být NULL.
 * @param other_window true = přidat větu, že soubor má otevřený i jiné okno.
 * @return en_MZDISK_DLG_CHANGED; MZDISK_DLG_CHANGED_PENDING i při NULL `id`
 *         nebo `open` (nic se nekreslí).
 * @pre Uvnitř okna, UI vlákno.
 * @post Po jiném výsledku než MZDISK_DLG_CHANGED_PENDING je `*open == false`.
 */
int mzdisk_dlg_file_changed ( const char *id, bool *open, const char *name, bool other_window );


/**
 * @brief Volba při existujícím souboru (buňka B): Cancel / Skip / Rename / Overwrite.
 *
 * Titulek `_("File already exists")`, jméno souboru neproporcionálním
 * písmem, pod ním vysvětlení Rename (`rename_note`, `ui_form_hint_wide`)
 * a zaškrtávátko `_L("Apply to all remaining files")`. Tlačítka Cancel,
 * Skip, Rename (`UI_BUTTON_DEFAULT`) a Overwrite (`UI_BUTTON_DANGER` bez
 * Enteru); výchozí fokus navigace má Cancel, Enter mimo Skip, Rename
 * a Overwrite = Cancel, Esc = Cancel. Tlačítka mají stejnou šířku, dokud
 * se řada vejde do `UI_CONFIRM_WRAP`; delší překlad dá každému tlačítku
 * šířku podle jeho popisku.
 *
 * @param id          Stabilní ID modálu bez "###".
 * @param open        Řídí viditelnost; nesmí být NULL.
 * @param name        Jméno existujícího souboru (UTF-8); NULL = "".
 * @param rename_note Přeložená věta, jak Rename soubor pojmenuje; NULL = bez věty.
 * @param apply_all   Stav zaškrtávátka; nesmí být NULL. Při otevření modálu se nastaví na false.
 * @return Hodnota en_MZDISK_DLG_DUP: `MZDISK_DLG_DUP_PENDING` (-1) = čeká,
 *         jinak volba uživatele (`*apply_all` platí spolu s ní).
 * @pre Uvnitř okna, UI vlákno.
 * @post Při volbě je `*open == false`.
 */
int mzdisk_dlg_file_exists ( const char *id, bool *open, const char *name, const char *rename_note,
                             bool *apply_all );


/**
 * @brief Volba při existujícím souboru s vlastními popisky a volitelným Overwrite.
 *
 * Totéž jako mzdisk_dlg_file_exists() (to je tato funkce s `rename_label`
 * a `overwrite_label` NULL a `allow_overwrite` true). Bez Overwrite má
 * patička tři tlačítka Cancel, Skip a Rename (Quick Disk s víc soubory
 * kolidujícího jména) a Enter, který neaktivoval žádný prvek, je Cancel.
 *
 * @param id              Stabilní ID modálu bez "###".
 * @param open            Řídí viditelnost; nesmí být NULL.
 * @param name            Jméno existujícího souboru (UTF-8); NULL = "".
 * @param rename_note     Přeložená věta, jak Rename soubor pojmenuje; NULL = bez věty.
 * @param apply_all       Stav zaškrtávátka; nesmí být NULL. Při otevření modálu se nastaví na false.
 * @param rename_label    Popisek tlačítka Rename ve tvaru `_L()`; NULL = `_L("Rename")`.
 * @param overwrite_label Popisek tlačítka Overwrite ve tvaru `_L()` (Quick Disk "Replace"); NULL = `_L("Overwrite")`.
 * @param allow_overwrite false = bez tlačítka Overwrite (volba MZDISK_DLG_DUP_OVERWRITE nepřijde).
 * @return Hodnota en_MZDISK_DLG_DUP jako mzdisk_dlg_file_exists().
 * @pre Uvnitř okna, UI vlákno.
 * @post Při volbě je `*open == false`.
 */
int mzdisk_dlg_file_exists_ex ( const char *id, bool *open, const char *name, const char *rename_note,
                                bool *apply_all, const char *rename_label, const char *overwrite_label,
                                bool allow_overwrite );


/**
 * @brief Chybový modál session (buňka C) nad stavem st_MZDISK_ERROR_DIALOG.
 *
 * Titulek `_(e->title_msgid)`, řádky `_("File")` (jen při neprázdném
 * `e->file`, neproporcionálně) a `_("Reason")` (`_(e->reason_msgid)`,
 * nebo `e->reason_text`), hodnoty vedlejší barvou, pod nimi volitelná věta
 * `_(e->note_msgid)` písmem `UI_FONT_SMALL`. Jediné tlačítko
 * `_L("OK##dlg_error_ok")` (`UI_BUTTON_PRIMARY`); zavírá ho Enter i Esc.
 * Řídí ho `e->open`; po zavření volá mzdisk_dlg_error_clear().
 *
 * Chyba se nezahazuje bez potvrzení: když BeginPopupModal() vrátí false
 * (popup zavřený mimo vrstvu, okno skryté nebo úplně oříznuté), zůstane
 * `e->open == true`, funkce vrátí -1 a modál se ukáže v dalším snímku,
 * až bude zásobník modálů volný.
 *
 * @param id Stabilní ID modálu bez "###".
 * @param e  Stav modálu; NULL = nic (vrací -1).
 * @return 1 = zavřeno v tomto snímku (`e` je vynulovaný), -1 = čeká nebo není otevřený.
 * @pre Uvnitř okna, UI vlákno; při `e->open` je `e->title_msgid != NULL`.
 * @post Při 1 je `e->open == false`.
 */
int mzdisk_dlg_error ( const char *id, st_MZDISK_ERROR_DIALOG *e );


/**
 * @brief Neuložené změny (buňka E): Cancel, zahodit (DANGER), uložit (PRIMARY).
 *
 * Text `text` (zalomený), volitelně seznam disků jako u buňky F, pod
 * jménem disku chyba z `item_errors` barvou `UI_COL_RED_TEXT`. Chyba
 * uložení `error` leží v patičce (`ui_dialog_footer_begin_error()`).
 * Tlačítka zleva Cancel (`UI_BUTTON_DEFAULT`), `discard_label`
 * (`UI_BUTTON_DANGER` bez Enteru) a `save_label` (`UI_BUTTON_PRIMARY`,
 * Enter a výchozí fokus navigace; Cancel výchozí fokus nemá). Esc = Cancel.
 *
 * @param id            Stabilní ID modálu bez "###".
 * @param open          Řídí viditelnost; nesmí být NULL.
 * @param title         Přeložený titulek; nesmí být NULL.
 * @param text          Přeložený text; NULL = bez textu.
 * @param items         Jména disků seznamu; NULL = bez seznamu.
 * @param item_errors   Chyba pod jménem disku (index jako `items`); NULL nebo
 *                      prázdná položka = bez chyby.
 * @param item_count    Počet položek `items`.
 * @param discard_label Popisek zahození (tvar `_L()`); nesmí být NULL.
 * @param save_label    Popisek uložení (tvar `_L()`); nesmí být NULL.
 * @param error         Přeložená chyba posledního uložení; NULL nebo "" = bez chyby.
 * @return Hodnota en_MZDISK_DLG_UNSAVED: `MZDISK_DLG_UNSAVED_PENDING` (-1)
 *         = čeká, `_CANCEL`, `_DISCARD` (modál zavřen, `*open == false`),
 *         `_SAVE` (modál zůstává otevřený, `*open` beze změny).
 * @pre Uvnitř okna, UI vlákno.
 * @post Po `MZDISK_DLG_UNSAVED_SAVE` volající po úspěšném uložení nastaví
 *       `*open = false` (další snímek modál zavře), při chybě předá `error`.
 */
int mzdisk_dlg_unsaved ( const char *id, bool *open, const char *title, const char *text,
                         const char *const *items, const char *const *item_errors, int item_count,
                         const char *discard_label, const char *save_label, const char *error );


/**
 * @brief Otevře formulářový modál (buňka D) a formulář `ui_form_begin()` v něm.
 *
 * Šířka modálu je `ui_form_fit_window_width(0, labels, label_count,
 * control_need_px)` (nejméně titulek a řada tlačítek), sloupec prvků
 * dostane aspoň `control_need_px`. Mezi begin a end volající kreslí
 * řádky `ui_form_row()` a prvky; Enter v textovém poli předá jako
 * `submit` do mzdisk_dlg_form_end().
 *
 * @param id              Stabilní ID modálu bez "###".
 * @param open            Řídí viditelnost; nesmí být NULL.
 * @param title           Přeložený titulek; nesmí být NULL.
 * @param labels          Přeložené popisky všech řádků formuláře; smí být NULL při label_count 0.
 * @param label_count     Počet popisků.
 * @param control_need_px Šířka nejširšího prvku v px (`ui_px()`); <= 0 = minimum formuláře.
 * @return true = modál i formulář jsou otevřené, volající MUSÍ zavolat
 *         mzdisk_dlg_form_end() (právě jednou); false = nic se nekreslí
 *         a mzdisk_dlg_form_end() se volat nesmí (modál není otevřený, čeká
 *         na volný zásobník modálů, nebo ho zavřel někdo jiný - pak je
 *         `*open == false` a volající to bere jako Cancel).
 * @pre Uvnitř okna, UI vlákno; žádný jiný formulář vrstvy není rozpracovaný.
 * @post Při true platí rozestupy ui_layout_push() a otevřený ui_form_begin()
 *       do mzdisk_dlg_form_end().
 */
bool mzdisk_dlg_form_begin ( const char *id, bool *open, const char *title, const char *const *labels,
                             int label_count, float control_need_px );


/**
 * @brief Uzavře formulářový modál: patička Cancel + OK, klávesy a výsledek.
 *
 * Patička `ui_dialog_footer_begin_error(error, ...)`, tlačítka Cancel
 * (`UI_BUTTON_DEFAULT`) a `ok_label` (`UI_BUTTON_PRIMARY`, zakázané při
 * `!ok_enabled`). OK potvrzuje i Enter (mimo pole s vlastním Enter)
 * a `submit` (Enter v poli formuláře) při `ok_enabled`. Esc = Cancel,
 * jen když není aktivní žádný prvek (Esc v aktivním poli nejdřív vyřídí
 * pole; pole ho po vyřízení deaktivuje, takže tentýž Esc zruší i modál,
 * jako `membrowser_fill_dialog.cpp` emulátoru). Esc, který zavírá popup
 * nad formulářem (rozbalené combo), formulář neruší: Esc se nebere, když
 * je nad modálem popup otevřený teď nebo byl na konci minulého snímku
 * (navigace ImGui ho zavře už na začátku snímku); další Esc pak zruší.
 *
 * @param error      Přeložená chyba validace; NULL nebo "" = bez chyby.
 * @param ok_label   Popisek potvrzení (tvar `_L()`); NULL = výchozí `_L("OK##dlg_form_ok")`.
 * @param ok_enabled false = OK zakázané (ani Enter, ani `submit` nepotvrdí).
 * @param submit     true = volající v tomto snímku dostal Enter v poli formuláře.
 * @return 1 = potvrzeno, 0 = zrušeno, -1 = čeká.
 * @pre Předcházelo mzdisk_dlg_form_begin(), které vrátilo true.
 * @post Při 0 nebo 1 je modál zavřený a `*open == false` (ukazatel z begin).
 */
int mzdisk_dlg_form_end ( const char *error, const char *ok_label, bool ok_enabled, bool submit );


/**
 * @brief Uzavře formulářový modál, který jen něco oznamuje: patička s jediným tlačítkem Close.
 *
 * Enter i Esc = Close; výchozí fokus navigace má Close, i když jsou v těle jiná
 * tlačítka. Na tlačítko těla, na které uživatel přejde klávesami, Enter platí.
 *
 * @return 0 = zavřeno, -1 = čeká.
 * @pre Předcházelo mzdisk_dlg_form_begin(), které vrátilo true.
 * @post Při 0 je modál zavřený a `*open == false` (ukazatel z begin).
 */
int mzdisk_dlg_form_end_close ( void );


/**
 * @brief Uzavře formulářový modál s destruktivní akcí (např. #39 Shrink Image): Cancel + červené tlačítko.
 *
 * Jako mzdisk_dlg_form_end(), ale akce `ok_label` je `UI_BUTTON_DANGER` bez
 * Enteru: výchozí fokus navigace má Cancel (vidět i po otevření myší)
 * a Enter, který nestojí na tlačítku akce ani nevyřizuje aktivní prvek
 * (pole formuláře v tomto ani minulém snímku), = Cancel. Patička nese nad
 * tlačítky chybu validace a varování (obojí `UI_FOOTER_TONE_ERROR`). Esc =
 * Cancel za stejných podmínek jako u mzdisk_dlg_form_end().
 *
 * @param error      Přeložená chyba validace; NULL nebo "" = bez chyby.
 * @param warning    Přeložené varování o nevratné akci; NULL nebo "" = bez varování.
 * @param ok_label   Popisek destruktivní akce (tvar `_L()`); nesmí být NULL.
 * @param ok_enabled false = akce zakázaná.
 * @return 1 = potvrzeno (jen klikem nebo mezerníkem/Enterem s fokusem na akci), 0 = zrušeno, -1 = čeká.
 * @pre Předcházelo mzdisk_dlg_form_begin(), které vrátilo true.
 * @post Při 0 nebo 1 je modál zavřený a `*open == false` (ukazatel z begin).
 */
int mzdisk_dlg_form_end_danger ( const char *error, const char *warning, const char *ok_label, bool ok_enabled );


/**
 * @brief Modál Rename (buňka D): současné jméno a pole nového jména.
 *
 * Titulek `_("Rename")`, řádek `_("Current name")` (neproporcionálně,
 * vedlejší barvou) a řádek `new_label` s textovým polem (neproporcionálně,
 * Enter potvrdí). Při otevření má pole fokus a celý text je označený.
 * OK je zakázané při prázdném `buf` nebo neprázdném `error`.
 *
 * @param id       Stabilní ID modálu bez "###".
 * @param open     Řídí viditelnost; nesmí být NULL.
 * @param current  Současné jméno; NULL = "".
 * @param new_label Přeložený popisek pole nového jména; nesmí být NULL.
 * @param buf      Buffer nového jména (vstup i výstup); nesmí být NULL.
 * @param buf_size Velikost `buf` v bajtech (> 0).
 * @param error    Přeložená chyba validace jména; NULL nebo "" = bez chyby.
 * @return 1 = potvrzeno (nové jméno v `buf`), 0 = zrušeno, -1 = čeká;
 *         -1 i při NULL `id`, `open`, `new_label`, `buf` nebo `buf_size <= 0` (nic se nekreslí).
 * @pre Uvnitř okna, UI vlákno.
 * @post Při 0 nebo 1 je `*open == false`.
 */
int mzdisk_dlg_rename ( const char *id, bool *open, const char *current, const char *new_label,
                        char *buf, int buf_size, const char *error );


/**
 * @brief Nakreslí text zalomený jen na mezerách a na '\n' na šířku `UI_CONFIRM_WRAP`.
 *
 * Kopie `ut_text_wrapped_at_spaces()` z `ui_table_tool.cpp` (statická
 * v uikit, ten se nemění): jméno souboru se za tečkou nerozdělí; slovo
 * širší než řádek zalomí ImGui po svém; mezery na okrajích zalomeného
 * řádku se nekreslí, prázdný řádek ("\n\n") zůstane. Mezi řádky není
 * mezera položek, platí jen za posledním.
 *
 * @param text Text (UTF-8); NULL = nic.
 * @pre Uvnitř okna; aktuální písmo je písmo textu.
 * @post Kurzor je pod posledním řádkem a mezerou položek za ním.
 */
void mzdisk_dlg_text_wrapped ( const char *text );


/**
 * @brief Umístí příští okno vodorovně na střed kořenového okna volajícího, horní hranou na `top_frac` jeho výšky.
 *
 * Pro nemodální formulářová okna (Create New Disk, Raw I/O, Settings):
 * pivot (0,5 / 0) drží horní hranu na místě, i když okno s automatickou
 * velikostí mění výšku. Dokud je `*frames > 0`, platí poloha každý snímek
 * (`ImGuiCond_Always`) a počítadlo se snižuje; pak jen při objevení okna
 * (`ImGuiCond_Appearing`), takže okno jde přesunout.
 *
 * @param frames   Počítadlo snímků s vnucenou polohou (funkce ho snižuje); NULL = jen při objevení.
 * @param top_frac Poloha horní hrany jako podíl výšky kořenového okna (0 = nahoře).
 * @pre Uvnitř snímku ImGui a uvnitř okna volajícího (jinak se vztahuje
 *      k záložnímu oknu "Debug"; současné okno musí existovat, hlídá
 *      IM_ASSERT), těsně před `ImGui::Begin()` umisťovaného okna.
 */
void mzdisk_dlg_place_next_window ( int *frames, float top_frac );


/**
 * @brief Zjistí, zda je otevřený jiný modál, kvůli kterému musí nový modál počkat.
 *
 * Kontroluje nejvyšší modál zásobníku popupů (ImGui::GetTopMostPopupModal()).
 * Modál, který se v tomto ani minulém snímku nekreslil (vlastník ho už
 * nevolá, např. zaniklá session), za obsazení nepočítá: jinak by všechny
 * další modály čekaly navždy; nový OpenPopup() ho pak nahradí.
 *
 * Používají ji modály vrstvy (dlg_begin()) a volající, kteří kreslí
 * modál mimo vrstvu (`ui_message_modal()`, `ui_choice_modal()`,
 * `ui_confirm_modal()` uikitu otevírají popup bez fronty): takový modál
 * se má začít kreslit (`*open = true` předat), jen když funkce vrací
 * false, nebo když je jeho popup už otevřený.
 *
 * @return true = nový modál musí čekat.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
bool mzdisk_dlg_modal_busy ( void );


/**
 * @brief Před otevřením modálu dá fokus oknu, které se ptá, a aktivuje jeho okno systému.
 *
 * ImGui vrací po zavření popupu fokus oknu, které ho mělo při otevření. Modál
 * otevřený v jiném okně, než kde uživatel pracoval (dotaz v cílovém okně po
 * přetažení souboru ze zdrojového), by tak vrátil fokus zdroji a globální
 * zkratky (Ctrl+S) by mířily na něj, i když uživatel odpověděl jinde (bug
 * 2026-12-17-004). Okno systému se aktivuje také, jinak by po odpovědi
 * klávesnicí zůstalo aktivní jiné okno, než na které míří zkratky.
 *
 * Modály vrstvy ji volají samy; volající, který otevírá popup mimo vrstvu
 * (About, Keyboard Shortcuts), ji volá těsně před `OpenPopupEx()`.
 *
 * - Má-li fokus okno volajícího, jeho potomek nebo popup otevřený z něj,
 *   fokus ImGui se nemění.
 * - Má-li ho nemodální okno začaté uvnitř okna volajícího (Raw I/O, New Disk),
 *   nemění se nic: zůstalo by schované za oknem volajícího.
 * - Okno systému se aktivuje, jen když je na začátku snímku aktivní jiné okno
 *   mzdisku, takže modál z úlohy na pozadí nebere popředí jiné aplikaci.
 *   Minimalizované okno se neobnovuje. ImGui ho od té chvíle počítá za nejvyšší, i když ho systém
 *   ještě nezvedl, jinak by modál vložilo do hlavního okna pod ním.
 *
 * - První snímek modálu patří do okna systému volajícího (`SetNextWindowViewport()`), jinak by ImGui modál
 *   odpojeného okna vložilo do hlavního okna pod ním.
 *
 * @pre UI vlákno, uvnitř okna volajícího (mezi Begin a End). Příští Begin v tomto snímku musí být otevíraný modál.
 */
void mzdisk_dlg_focus_host ( void );


/**
 * @brief Vrátí fokus ImGui hlavnímu oknu, když je jeho okno systému aktivní a fokus nemá žádné okno.
 *
 * ImGui si u hlavního okna systému pamatuje, zda v něm naposledy byl fokus. Po odpojení nového okna (fokus už má
 * odpojené okno, aktivní je ještě hlavní okno systému) si zapamatuje, že ne, a po další aktivaci jiným způsobem než
 * klikem do obsahu (titulek, Alt+Tab, hlavní panel) fokus zruší. Globální zkratky (Ctrl+S, Ctrl+W) by pak dál mířily
 * na odpojené okno.
 *
 * Nic nemění, když fokus má některé okno, když je aktivní jiné okno systému nebo jiná aplikace, když je
 * otevřený popup či modál a když okno @p name ještě neexistuje. Aktivní okno systému nemění nikdy.
 *
 * @param name Jméno okna ImGui v hlavním okně systému; nesmí být NULL.
 * @pre UI vlákno, hned po ImGui::NewFrame().
 * @post Fokus má okno @p name, nebo jeho potomek, který ho měl naposledy.
 */
void mzdisk_dlg_main_focus_new_frame ( const char *name );


/**
 * @brief Zadá třídu okna modálu podle toho, ve kterém okně systému se kreslí; volá se v každém snímku.
 *
 * Modál odpojeného okna má vlastní okno systému. ImGui ho vloží do hlavního okna, jakmile se do něj vejde a žádné jiné
 * okno neleží mezi nimi; stačí kliknout do hlavního okna, které je potom v pořadí nad odpojeným. Odpojené okno by modál
 * po návratu zakrylo a nešlo by na něj odpovědět. Modál hlavního okna dostane výchozí třídu, protože
 * ImGui si třídu podle jména okna pamatuje a stejný modál se kreslí v různých oknech.
 *
 * Modály vrstvy ji volají samy, volající popupu mimo vrstvu (About, Keyboard Shortcuts) těsně před
 * `BeginPopupModal()`.
 *
 * @pre UI vlákno, uvnitř okna volajícího. Příští Begin v tomto snímku musí být modál.
 */
void mzdisk_dlg_window_class ( void );


/**
 * @brief Zpráva bez řádků (MM): `ui_message_modal()` zařazená do fronty modálů vrstvy.
 *
 * `ui_message_modal()` uikitu otevírá popup bezpodmínečně a otevřený modál
 * jiného okna by tím zavřel. Tato funkce ho proto volá, jen když je jeho
 * popup už otevřený, nebo když je zásobník modálů volný
 * (mzdisk_dlg_modal_busy() == false) a jiný modál vrstvy se nezavřel
 * v tomtéž snímku; jinak čeká a `*open` nechá beze změny. Vzhled a klávesy
 * jsou z `ui_message_modal()`: text zalomený na mezerách na
 * `UI_CONFIRM_WRAP`, jediné tlačítko OK, Enter i Esc zavírají.
 *
 * @param id    Stabilní ID modálu bez "###".
 * @param open  Řídí viditelnost; nesmí být NULL. Po zavření false.
 * @param title Přeložený titulek; NULL = "".
 * @param text  Přeložený text zprávy ("\n" dělí odstavce).
 * @return 1 = zavřeno v tomto snímku, -1 = čeká, modál není otevřený nebo
 *         chybí `id` či `open`.
 * @pre Uvnitř okna, nad kterým má zpráva stát, na stejné úrovni zásobníku
 *      ID každý snímek; UI vlákno.
 * @post Při 1 je `*open == false`.
 */
int mzdisk_dlg_message ( const char *id, bool *open, const char *title, const char *text );


#endif /* MZDISK_DIALOGS_IMGUI_H */

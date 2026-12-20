/**
 * @file dialogs.h
 * @brief Logika sdílené vrstvy dialogů mzdisk GUI (bez ImGui).
 *
 * Čistě C část vrstvy dialogů: stav chybového modálu (st_MZDISK_ERROR_DIALOG),
 * výsledky modálů "soubor existuje" (en_MZDISK_DLG_DUP) a "neuložené změny"
 * (en_MZDISK_DLG_UNSAVED) a sběr řádků chyb hromadných operací s ořezem
 * (mzdisk_dlg_append_line()). Převzato z mzdisku bez částí pro disky, viz
 * DIALOGS_ORIGIN.md.
 *
 * Texty se ukládají jako nepřeložené msgid (značené `N_()`) a překládá
 * je až render přes `_()`, takže změna jazyka za běhu se projeví i na
 * už otevřeném modálu. Výjimkou je volný text důvodu (`reason_text`),
 * který volající skládá z formátovacího řetězce a ukládá už přeložený.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#ifndef MZDISK_DIALOGS_H
#define MZDISK_DIALOGS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stddef.h>

/** @brief Velikost bufferu cesty v chybovém modálu včetně koncové nuly; delší cesta se ořízne. */
#define MZDISK_CONFIG_PATH_MAX 1024


/**
 * @brief Velikost bufferu pro volný (už přeložený) text důvodu chyby.
 *
 * Včetně koncové nuly; delší text se při uložení ořízne na
 * `MZDISK_DLG_REASON_MAX - 1` bajtů. Pojme přeložený důvod i s úplnou
 * cestou dlouhou až `MZDISK_CONFIG_PATH_MAX - 1` bajtů.
 */
#define MZDISK_DLG_REASON_MAX 2048


/**
 * @brief Stav chybového modálu jedné session.
 *
 * Chybový modál ukazuje titulek (název operace), volitelný řádek File,
 * důvod a volitelnou větu pod řádky. Session má nejvýš jeden chybový
 * modál: novější chyba přepíše ještě otevřenou (předchozí obsah se
 * ztratí, stavový řádek ho dál nese).
 *
 * @par Invarianty:
 * - `open == true` implikuje `title_msgid != NULL`.
 * - Platí právě jeden zdroj důvodu: je-li `reason_msgid != NULL`,
 *   render ho přeloží a `reason_text` je prázdný; jinak se zobrazí
 *   `reason_text` (může být i prázdný).
 * - `file` a `reason_text` jsou vždy ukončené nulou.
 *
 * @par Vlastnictví a životnost:
 * - `title_msgid`, `note_msgid` a `reason_msgid` jen ukazují na
 *   řetězcové literály se statickou životností (typicky `N_("...")`);
 *   struktura je nevlastní a nikdy neuvolňuje.
 * - `file` a `reason_text` jsou vlastní kopie, zdrojové řetězce
 *   volajícího mohou po návratu ze setteru zaniknout.
 */
typedef struct st_MZDISK_ERROR_DIALOG {
    bool open;                                  /**< Modál se má zobrazit; render ho po zavření nuluje (mzdisk_dlg_error_clear()). */
    const char *title_msgid;                    /**< Nepřeložený titulek (`N_()`), překládá render. */
    const char *note_msgid;                     /**< Nepřeložená věta pod řádky (`N_()`); NULL = bez věty. */
    const char *reason_msgid;                   /**< Nepřeložený důvod z mzdisk_dlg_error_set_reason(); NULL = platí `reason_text`. */
    char file[MZDISK_CONFIG_PATH_MAX];          /**< Cesta k souboru pro řádek File; "" = bez řádku File. */
    char reason_text[MZDISK_DLG_REASON_MAX];    /**< Už přeložený volný text důvodu (platí jen při `reason_msgid == NULL`). */
} st_MZDISK_ERROR_DIALOG;


/**
 * @brief Výsledek modálu "soubor existuje" (Get/Put/drag&drop).
 *
 * Render vrací `MZDISK_DLG_DUP_PENDING`, dokud uživatel nerozhodl;
 * ostatní hodnoty jsou konečná volba pro aktuální soubor.
 */
typedef enum en_MZDISK_DLG_DUP {
    MZDISK_DLG_DUP_PENDING = -1,    /**< Modál je otevřený, uživatel zatím nevolil. */
    MZDISK_DLG_DUP_CANCEL = 0,      /**< Cancel (i Esc): ukončit zbytek operace, přenesené soubory zůstanou. */
    MZDISK_DLG_DUP_SKIP,            /**< Skip: soubor přeskočit a pokračovat dalším. */
    MZDISK_DLG_DUP_RENAME,          /**< Rename: uložit pod jménem s příponou ~N. */
    MZDISK_DLG_DUP_OVERWRITE        /**< Overwrite: přepsat existující soubor (destruktivní, bez Enteru). */
} en_MZDISK_DLG_DUP;


/**
 * @brief Výsledek modálu "neuložené změny" (zavření, otevření jiného
 *        disku, reload, ukončení).
 */
typedef enum en_MZDISK_DLG_UNSAVED {
    MZDISK_DLG_UNSAVED_PENDING = -1,    /**< Modál je otevřený, uživatel zatím nevolil. */
    MZDISK_DLG_UNSAVED_CANCEL = 0,      /**< Cancel (i Esc): akci nevykonat, disk zůstává otevřený. */
    MZDISK_DLG_UNSAVED_DISCARD,         /**< Don't Save: zahodit změny a pokračovat (destruktivní, bez Enteru). */
    MZDISK_DLG_UNSAVED_SAVE             /**< Save: uložit a pokračovat (jediné tlačítko s Enterem). */
} en_MZDISK_DLG_UNSAVED;


/**
 * @brief Vrátí nepřeloženou větu o souboru změněném na disku.
 *
 * Věta modálu mzdisk_dlg_file_changed().
 *
 * @return Statický msgid "The file on disk has changed since it was loaded.".
 */
extern const char *mzdisk_dlg_file_changed_reason ( void );


/**
 * @brief Otevře chybový modál s volným, už přeloženým textem důvodu.
 *
 * Přepíše celý předchozí obsah `e` (i otevřenou chybu): nastaví
 * `open`, titulek, větu, `reason_msgid = NULL` a zkopíruje `file`
 * a `reason_text`. Delší text se ořízne na velikost bufferu
 * (`MZDISK_DLG_REASON_MAX - 1` bajtů, resp. `MZDISK_CONFIG_PATH_MAX - 1`
 * u cesty); ořez může rozdělit vícebajtový znak UTF-8.
 *
 * @param e           Stav modálu. NULL = bez efektu.
 * @param title_msgid Nepřeložený titulek (`N_()`) se statickou životností.
 * @param file        Cesta pro řádek File; NULL nebo "" = bez řádku.
 * @param reason_text Už přeložený text důvodu; NULL = prázdný.
 * @param note_msgid  Nepřeložená věta pod řádky (`N_()`); NULL = bez věty.
 *
 * @pre `title_msgid != NULL`.
 * @post `e->open == true`, `e->reason_msgid == NULL`.
 */
extern void mzdisk_dlg_error_set_text ( st_MZDISK_ERROR_DIALOG *e, const char *title_msgid,
                                        const char *file, const char *reason_text,
                                        const char *note_msgid );


/**
 * @brief Otevře chybový modál s důvodem zadaným jako msgid.
 *
 * Jako mzdisk_dlg_error_set_text(), jen se uloží ukazatel @p reason_msgid
 * a přeloží ho až render.
 *
 * @param e            Stav modálu. NULL = bez efektu.
 * @param title_msgid  Nepřeložený titulek (`N_()`) se statickou životností.
 * @param file         Cesta pro řádek File; NULL nebo "" = bez řádku.
 * @param reason_msgid Nepřeložený důvod se statickou životností; NULL = prázdný důvod.
 * @param note_msgid   Nepřeložená věta pod řádky (`N_()`); NULL = bez věty.
 *
 * @pre `title_msgid != NULL`.
 * @post `e->open == true`, `e->reason_msgid == reason_msgid`, `e->reason_text[0] == '\0'`.
 */
extern void mzdisk_dlg_error_set_reason ( st_MZDISK_ERROR_DIALOG *e, const char *title_msgid,
                                          const char *file, const char *reason_msgid,
                                          const char *note_msgid );


/**
 * @brief Zavře chybový modál a vynuluje jeho obsah.
 *
 * Volá ho render po potvrzení modálu (OK, Esc) a session při vzniku.
 *
 * @param e Stav modálu. NULL = bez efektu.
 *
 * @post `e->open == false`, všechny ukazatele NULL, `file`
 *       a `reason_text` prázdné.
 */
extern void mzdisk_dlg_error_clear ( st_MZDISK_ERROR_DIALOG *e );


/**
 * @brief Sestaví přeloženou větu modálu "soubor existuje", jak Rename pojmenuje nový soubor.
 *
 * Z cesty kandidáta (zjišťuje ji volající)
 * vezme jméno bez adresáře (za posledním `/` nebo `\`) a vloží ho do
 * `_("Rename keeps both files: the new one is saved as %s.")`. Bez
 * kandidáta (NULL nebo prázdný řetězec, např. když výpočet selhal) dá
 * obecnou větu `_("Rename keeps both files: the new one gets a ~N suffix.")`
 * (stejná jako u dotazu drag&drop).
 *
 * @param candidate_path Cesta kandidáta; NULL nebo "" = obecná věta.
 * @param out            Výstupní buffer; NULL = bez efektu.
 * @param out_size       Velikost `out` v bajtech; <= 0 = bez efektu.
 *
 * @post Při platném `out` a `out_size > 0` je v `out` ukončený řetězec
 *       (při malém bufferu oříznutý).
 */
extern void mzdisk_dlg_rename_note ( const char *candidate_path, char *out, int out_size );


/**
 * @brief Zkrátí délku textu tak, aby nekončil neúplným znakem UTF-8.
 *
 * Projde poslední vícebajtovou sekvenci v `s[0 .. len)`: je-li úvodní
 * bajt sekvence (0xC0-0xFF) blíž ke konci, než kolik bajtů sekvence
 * potřebuje, vrátí pozici úvodního bajtu. Neplatná data (osamělé
 * pokračovací bajty bez úvodního) nechá beze změny.
 *
 * @param s   Text (nemusí být ukončený nulou v rozsahu `len`); NULL = 0.
 * @param len Počet platných bajtů textu.
 * @return Délka <= @p len končící celým znakem UTF-8.
 */
extern size_t mzdisk_dlg_utf8_cut_len ( const char *s, size_t len );


/**
 * @brief Připojí formátovaný řádek (typicky "jméno: důvod\n") k bufferu chyb s ořezem.
 *
 * Sdílený pomocník pro sběr chyb hromadných operací (Get, Put, Delete
 * ve FSMZ, CP/M a MRS). Na rozdíl od holého `snprintf ( buf + len, size - len, ... )`
 * nikdy nezapíše za konec bufferu: při zaplnění zkrátí text na
 * nejvýš `size - 1` bajtů (po celých znacích UTF-8, mzdisk_dlg_utf8_cut_len()).
 * Když ořez UTF-8 skončí pod `size - 1`, další volání může ještě připojit
 * začátek dalšího řádku do zbylých 1 až 3 bajtů (vždy v mezích bufferu).
 *
 * @param buf  Buffer chyb (ukončený nulou na pozici `*len`); NULL = bez efektu.
 * @param size Velikost @p buf v bajtech; 0 = bez efektu.
 * @param len  Vstup/výstup: aktuální délka textu v @p buf; NULL = bez efektu.
 *             Záporná hodnota se bere jako 0.
 * @param fmt  Formát printf (přeložené části předává volající jako argumenty).
 * @return true = celý řádek se vešel; false = ořez, plný buffer nebo neplatné argumenty.
 *
 * @pre `*len <= strlen ( buf )` a `buf[*len] == '\0'` (pokud `*len < size`).
 * @post Při platných argumentech `0 <= *len <= size - 1`, `buf[*len] == '\0'`.
 */
extern bool mzdisk_dlg_append_line ( char *buf, size_t size, int *len, const char *fmt, ... )
#if defined ( __GNUC__ )
    __attribute__ ( ( format ( printf, 4, 5 ) ) )
#endif
    ;

#ifdef __cplusplus
}
#endif

#endif /* MZDISK_DIALOGS_H */

/**
 * @file dialogs.c
 * @brief Implementace logiky sdílené vrstvy dialogů (bez ImGui).
 *
 * Plnění a čištění stavu chybového modálu a sběr řádků chyb s ořezem
 * (UTF-8). Viz dialogs.h.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "dialogs.h"
#include "../uikit/i18n.h"


const char *mzdisk_dlg_file_changed_reason ( void )
{
    return N_ ( "The file on disk has changed since it was loaded." );
}


/**
 * @brief Společná část setterů: přepíše stav modálu a otevře ho.
 *
 * Vynuluje celý stav (předchozí otevřená chyba se ztratí), uloží
 * ukazatele na msgid a zkopíruje cestu s ořezem na velikost bufferu.
 * Důvod (`reason_msgid` / `reason_text`) doplní volající.
 *
 * @param e           Stav modálu. Nesmí být NULL.
 * @param title_msgid Nepřeložený titulek se statickou životností.
 * @param file        Cesta pro řádek File; NULL = bez řádku.
 * @param note_msgid  Nepřeložená věta pod řádky; NULL = bez věty.
 *
 * @post `e->open == true`, `e->reason_msgid == NULL`, `e->reason_text` prázdný.
 */
static void dlg_error_open ( st_MZDISK_ERROR_DIALOG *e, const char *title_msgid,
                             const char *file, const char *note_msgid )
{
    mzdisk_dlg_error_clear ( e );
    e->title_msgid = title_msgid;
    e->note_msgid = note_msgid;
    if ( file ) snprintf ( e->file, sizeof ( e->file ), "%s", file );
    e->open = true;
}


void mzdisk_dlg_error_set_text ( st_MZDISK_ERROR_DIALOG *e, const char *title_msgid,
                                 const char *file, const char *reason_text,
                                 const char *note_msgid )
{
    if ( !e ) return;
    dlg_error_open ( e, title_msgid, file, note_msgid );
    if ( reason_text ) snprintf ( e->reason_text, sizeof ( e->reason_text ), "%s", reason_text );
}


void mzdisk_dlg_error_set_reason ( st_MZDISK_ERROR_DIALOG *e, const char *title_msgid,
                                   const char *file, const char *reason_msgid,
                                   const char *note_msgid )
{
    if ( !e ) return;
    dlg_error_open ( e, title_msgid, file, note_msgid );
    e->reason_msgid = reason_msgid;
}


void mzdisk_dlg_error_clear ( st_MZDISK_ERROR_DIALOG *e )
{
    if ( !e ) return;
    e->open = false;
    e->title_msgid = NULL;
    e->note_msgid = NULL;
    e->reason_msgid = NULL;
    e->file[0] = '\0';
    e->reason_text[0] = '\0';
}


void mzdisk_dlg_rename_note ( const char *candidate_path, char *out, int out_size )
{
    if ( !out || out_size <= 0 ) return;
    if ( !candidate_path || !candidate_path[0] ) {
        snprintf ( out, (size_t) out_size, "%s", _ ( "Rename keeps both files: the new one gets a ~N suffix." ) );
        return;
    }
    const char *base = candidate_path;
    for ( const char *p = candidate_path; *p; p++ ) {
        if ( *p == '/' || *p == '\\' ) base = p + 1;
    }
    snprintf ( out, (size_t) out_size, _ ( "Rename keeps both files: the new one is saved as %s." ), base );
}


size_t mzdisk_dlg_utf8_cut_len ( const char *s, size_t len )
{
    if ( !s ) return 0;
    /* úvodní bajt poslední sekvence hledáme nejvýš 4 bajty od konce */
    size_t i = len;
    size_t back = 0;
    while ( i > 0 && back < 4 ) {
        const unsigned char c = (unsigned char) s[i - 1];
        if ( ( c & 0xC0 ) != 0x80 ) {
            if ( c < 0xC0 ) return len;                 /* ASCII: konec je celý */
            size_t need = 2;
            if ( c >= 0xF0 ) need = 4;
            else if ( c >= 0xE0 ) need = 3;
            const size_t have = len - ( i - 1 );
            return ( have < need ) ? ( i - 1 ) : len;
        }
        i--;
        back++;
    }
    return len;                                         /* bez úvodního bajtu: nechat */
}


bool mzdisk_dlg_append_line ( char *buf, size_t size, int *len, const char *fmt, ... )
{
    if ( !buf || size == 0 || !len || !fmt ) return false;
    size_t cur = ( *len > 0 ) ? (size_t) *len : 0;
    if ( cur > size - 1 ) cur = size - 1;
    if ( cur >= size - 1 ) {
        buf[cur] = '\0';
        *len = (int) cur;
        return false;
    }

    va_list ap;
    va_start ( ap, fmt );
    const int n = vsnprintf ( buf + cur, size - cur, fmt, ap );
    va_end ( ap );

    if ( n < 0 ) {
        buf[cur] = '\0';
        *len = (int) cur;
        return false;
    }
    if ( (size_t) n >= size - cur ) {
        /* ořez: nechat jen celé znaky UTF-8 */
        const size_t cut = mzdisk_dlg_utf8_cut_len ( buf, size - 1 );
        buf[cut] = '\0';
        *len = (int) cut;
        return false;
    }
    *len = (int) ( cur + (size_t) n );
    return true;
}

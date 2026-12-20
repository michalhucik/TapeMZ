/**
 * @file test_tape_document.c
 * @brief Regrese časování UniCMT, diagnostických rozsahů, hranic kontejnerů, poškozených vstupů a sonda referenčních vzorků.
 */
#include "libs/tape_document/tape_document.h"
#include "libs/tmz/tmz_mzt.h"
#include "libs/generic_driver/generic_driver.h"
#include "libs/generic_driver/memory_driver.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

/** @brief Ověří výraz jednou, při selhání vypíše řádek a ukončí test chybou. */
#define CHECK(x) do { if ( !(x) ) { fprintf ( stderr, "Check failed at line %d: %s\n", __LINE__, #x ); return 1; } } while (0)

/**
 * @brief Prověří meze čtení i nulování nového prostoru při změně délky a zápisu.
 * @pre Samostatný test bez souběžného použití g_memory_driver_realloc.
 * @return Jedna při úspěchu, nula při nedostatku paměti nebo porušení kontraktu.
 * @post Uvolní vlastní paměť včetně případné realokace. Inicializuje oba paměťové ovladače a mění chybový stav.
 */
static int memory_bounds ( void ) {
    memory_driver_init ();
    st_HANDLER h = { 0 };
    h.driver = &g_memory_driver_realloc;
    h.spec.memspec.ptr = malloc ( 4096 );
    if ( !h.spec.memspec.ptr ) return 0;
    h.spec.memspec.size = 4096;
    h.type = HANDLER_TYPE_MEMORY;
    h.status = HANDLER_STATUS_READY;
    uint8_t bytes[8] = { 0x55 }, mark = 0x77;
    void *direct = bytes;
    int ok = 1;
    for ( int resize = 0; resize < 2 && ok; ++resize ) {
        memset ( h.spec.memspec.ptr, 0xAB, 4096 );
        ok = generic_driver_truncate ( &h, 16 ) == EXIT_SUCCESS &&
             generic_driver_read ( &h, 12, bytes, 8 ) != EXIT_SUCCESS &&
             g_memory_driver_realloc.err == GENERIC_DRIVER_ERROR_SIZE &&
             generic_driver_read ( &h, 17, bytes, 1 ) != EXIT_SUCCESS &&
             g_memory_driver_realloc.err == GENERIC_DRIVER_ERROR_SEEK &&
             generic_driver_direct_read ( &h, 12, &direct, bytes, 8 ) != EXIT_SUCCESS &&
             !direct && bytes[0] == 0x55 && h.spec.memspec.size == 16 &&
             generic_driver_read ( &h, 8, bytes, 8 ) == EXIT_SUCCESS && bytes[7] == 0xAB &&
             ( resize ? generic_driver_truncate ( &h, 4096 ) : generic_driver_write ( &h, 4095, &mark, 1 ) ) == EXIT_SUCCESS &&
             h.spec.memspec.size == 4096 && h.spec.memspec.ptr[15] == 0xAB &&
             h.spec.memspec.ptr[4095] == ( resize ? 0 : mark );
        for ( unsigned i = 16; ok && i < 4095; ++i ) ok = h.spec.memspec.ptr[i] == 0;
        bytes[0] = 0x55;
        direct = bytes;
    }
    free ( h.spec.memspec.ptr );
    return ok;
}

/**
 * @brief Ukončí zkušební indexování před druhou hlavičkou.
 * @param context Zapisovatelná poslední pozice ve vlastnictví testu.
 * @param offset První neprozkoumaný bajt.
 * @return Jedna od druhé položky, jinak nula. Nevyžaduje synchronizaci.
 */
static int stop_scan ( void *context, uint32_t offset ) {
    *( uint32_t * ) context = offset;
    return offset >= 128;
}

/**
 * @brief Vypíše index malého samostatného vzorku pro porovnání s nezávislým manifestem.
 * @param path Vypůjčená cesta k binárnímu vzorku do 4 KiB v pracovním adresáři.
 * @param hint Vypůjčený název rodiny MZF, TAP nebo RAW pro rozpoznání podle signatury.
 * @pre Samostatný test bez souběžného přístupu k souboru.
 * @return Nula po výpisu, jedna při chybě čtení, neplatném vstupu, změně zdroje či chybě výpisu.
 * @post Soubor i index jsou uzavřeny. První řádek obsahuje formát a údaje zvuku.
 * Další řádky obsahují rozsah, stav, ID, délku těla, příznak rychlosti, pulzy a celé pole jména.
 */
static int inspect_sample ( const char *path, const char *hint ) {
    uint8_t bytes[4097], original[4097];
    TapeFormat format = TAPE_RAW;
    if ( !strcmp ( hint, "MZF" ) ) format = TAPE_MZF;
    else if ( !strcmp ( hint, "TAP" ) ) format = TAPE_TAP;
    else if ( strcmp ( hint, "RAW" ) ) return 1;
    FILE *f = fopen ( path, "rb" );
    if ( !f ) return 1;
    size_t size = fread ( bytes, 1, sizeof bytes, f );
    int failed = ferror ( f );
    if ( fclose ( f ) || failed || !size || size == sizeof bytes ) return 1;
    memcpy ( original, bytes, size );
    TapeDocument *doc = tape_document_open ( bytes, ( uint32_t ) size, format );
    if ( !doc ) return 1;
    static const char *const families[] = { "RAW", "MZF", "TAP", "TMZ", "TZX", "WAV" };
    static const char *const states[] = { "OK", "SHORT", "TAIL", "INVALID", "XOR", "SIZE", "UNPARSED", "END_ADDRESS" };
    if ( ( unsigned ) doc->format >= sizeof families / sizeof families[0] ) failed = 1;
    else printf ( "%s %u %u %u %u\n", families[doc->format], ( unsigned ) doc->rate,
                  ( unsigned ) doc->channels, ( unsigned ) doc->bits, ( unsigned ) doc->frames );
    for ( uint32_t i = 0; !failed && i < doc->count; ++i ) {
        const TapeEntry *entry = doc->entries + i;
        if ( ( unsigned ) entry->status >= sizeof states / sizeof states[0] ) { failed = 1; break; }
        printf ( "%u %u %s %02x %u %d", ( unsigned ) entry->offset, ( unsigned ) entry->size,
                 states[entry->status], ( unsigned ) entry->id, ( unsigned ) entry->body_size, !!entry->speed );
        for ( int j = 0; j < 4; ++j ) printf ( " %u", ( unsigned ) entry->pulses[j] );
        if ( entry->header ) {
            putchar ( ' ' );
            for ( int j = 1; j <= 17; ++j ) printf ( "%02x", ( unsigned ) entry->header[j] );
        }
        putchar ( '\n' );
    }
    tape_document_free ( doc );
    return failed || ferror ( stdout ) || memcmp ( original, bytes, size ) != 0;
}

/**
 * @brief Sestaví krátké pásky a sto tisíc pauz v paměti, ověří jejich index a uvolní ho.
 * @param argc Počet argumentů včetně názvu programu.
 * @param argv Bez voleb spustí regrese. Volba --inspect očekává cestu a nápovědu formátu.
 * @return Nula při úspěchu, jinak jedna. Regresní kontroly vypisují chybu na stderr.
 * @pre Spouštět samostatně s výchozími alokátory.
 */
int main ( int argc, char **argv ) {
    if ( argc == 4 && !strcmp ( argv[1], "--inspect" ) ) return inspect_sample ( argv[2], argv[3] );
    if ( argc != 1 ) return 1;
    CHECK ( memory_bounds () );
    uint8_t mz[515] = { 0 };
    uint16_t speed[4] = { 235, 247, 120, 139 };
    tmz_mzt_build_cmtspeed ( speed, mz );
    memcpy ( mz + 128, "\x01" "ABC\r", 5 );
    tmz_mzt_build_cmtspeed ( speed, mz + 256 );
    mz[384 + 18] = 2;
    uint8_t original[sizeof mz];
    memcpy ( original, mz, sizeof mz );
    CHECK ( !tape_document_open ( mz, 0, TAPE_MZF ) );
    uint32_t offset = 0;
    CHECK ( !tape_document_scan ( mz, sizeof mz, TAPE_MZF, stop_scan, &offset ) );
    CHECK ( offset == 128 && !memcmp ( original, mz, sizeof mz ) );
    TapeDocument *d = tape_document_open ( mz, sizeof mz, TAPE_MZF );
    CHECK ( d && d->count == 5 && d->entries[0].speed );
    CHECK ( d->entries[1].pulses[0] == 470 && d->entries[3].pulses[0] == 235 );
    CHECK ( d->entries[3].body == mz + 512 && d->entries[3].body_size == 2 );
    CHECK ( d->entries[4].status == TAPE_TAIL && d->entries[4].size == 1 );
    TapeIssue issue = { 0 };
    CHECK ( tape_document_issue ( d, mz, sizeof mz, 4, &issue ) );
    CHECK ( issue.index == 4 && issue.offset == 514 && issue.size == 1 && issue.kind == TAPE_ISSUE_ENTRY );
    CHECK ( !tape_document_issue ( d, mz, sizeof mz, 5, &issue ) );
    CHECK ( !tape_document_issue ( d, mz, sizeof mz, 3, &issue ) );
    CHECK ( !tape_document_issue ( d, mz, 514, 4, &issue ) );
    CHECK ( !tape_document_issue ( d, NULL, 514, 4, &issue ) );
    CHECK ( issue.index == 4 && issue.offset == 514 && issue.status == TAPE_TAIL );
    uint8_t output[130] = { 0x55 };
    CHECK ( !tape_entry_mzf ( &d->entries[0], output, sizeof output ) );
    CHECK ( !tape_entry_mzf ( &d->entries[3], output, 129 ) && output[0] == 0x55 );
    CHECK ( tape_entry_mzf ( &d->entries[3], NULL, 0 ) == sizeof output );
    CHECK ( tape_entry_mzf ( &d->entries[3], output, sizeof output ) == sizeof output );
    CHECK ( !memcmp ( output, mz + 384, sizeof output ) );
    char name[69];
    tape_entry_name ( &d->entries[1], 0, name );
    CHECK ( !strcmp ( name, "ABC" ) );
    tape_document_free ( d );
    d = tape_document_open ( mz, 513, TAPE_MZF );
    CHECK ( d && d->count == 4 && d->entries[3].body_size == 1 && d->entries[3].status == TAPE_SHORT );
    CHECK ( tape_document_issue ( d, mz, 513, 3, &issue ) );
    CHECK ( issue.kind == TAPE_ISSUE_LENGTH && issue.offset == 402 && issue.size == 2 );
    CHECK ( issue.expected == 2 && issue.actual == 1 );
    CHECK ( !tape_entry_mzf ( &d->entries[3], output, sizeof output ) );
    tape_document_free ( d );
    CHECK ( !memcmp ( original, mz, sizeof mz ) );

    uint8_t address[131] = { 1, 'A', 13 };
    address[18] = 2;
    address[19] = address[21] = 18;
    d = tape_document_open ( address, sizeof address, TAPE_MZF );
    CHECK ( tape_document_issue ( d, address, sizeof address, 0, &issue ) );
    CHECK ( issue.kind == TAPE_ISSUE_ADDRESS && issue.expected == 0x1202 && issue.actual == 3 );
    tape_document_free ( d );
    const uint8_t tap[] = { 2,0,255,255, 2,0,1,0, 0,0, 3 };
    d = tape_document_open ( tap, sizeof tap, TAPE_TAP );
    CHECK ( d && d->count == 4 && d->entries[0].status == TAPE_OK );
    CHECK ( d->entries[1].status == TAPE_XOR && d->entries[2].status == TAPE_INVALID );
    CHECK ( d->entries[3].status == TAPE_SHORT );
    CHECK ( tape_document_issue ( d, tap, sizeof tap, 1, &issue ) );
    CHECK ( issue.kind == TAPE_ISSUE_CHECKSUM && issue.offset == 6 && issue.size == 2 );
    CHECK ( tape_document_issue ( d, tap, sizeof tap, 3, &issue ) );
    CHECK ( issue.kind == TAPE_ISSUE_HEADER && issue.actual == 1 && issue.expected == 2 );
    tape_document_free ( d );

    const uint8_t tzx[] = "ZXTape!\x1a\x01\x14\x20\x01\x00\x22\x30\x02" "AB";
    d = tape_document_open ( tzx, sizeof tzx - 1, TAPE_MZF );
    CHECK ( d && d->format == TAPE_TZX && d->count == 3 );
    CHECK ( d->entries[1].offset == 13 && d->entries[1].size == 1 );
    CHECK ( d->entries[2].size == 4 && d->entries[2].status == TAPE_OK );
    tape_document_free ( d );
    const uint8_t snapshot[] = "ZXTape!\x1a\x01\x0a\x40\x00\x02\x00\x00" "ab" "\x20\x01\x00";
    d = tape_document_open ( snapshot, sizeof snapshot - 1, TAPE_RAW );
    CHECK ( d && d->count == 2 && d->entries[0].size == 7 && d->entries[1].offset == 17 );
    CHECK ( d->entries[0].status == TAPE_OK && !d->entries[0].header );
    CHECK ( strcmp ( tape_format_block_name ( TAPE_TZX, 0x40 ), tape_format_block_name ( TAPE_TMZ, 0x40 ) ) );
    tape_document_free ( d );
    for ( uint32_t n = 11; n < 17; ++n ) {
        d = tape_document_open ( snapshot, n, TAPE_RAW );
        CHECK ( d && d->count == 1 && d->entries[0].status == TAPE_SHORT && d->entries[0].size == n-10 );
        CHECK ( tape_document_issue ( d, snapshot, n, 0, &issue ) );
        if ( n < 15 ) CHECK ( issue.kind == TAPE_ISSUE_HEADER && issue.expected == 5 && issue.actual == n-10 );
        else CHECK ( issue.kind == TAPE_ISSUE_LENGTH && issue.offset == 12 && issue.size == 3 &&
                     issue.expected == 2 && issue.actual == n-15 );
        tape_document_free ( d );
    }
    const uint8_t reserved[] = "ZXTape!\x1a\x01\x14\x46\x00\x00\x00\x00";
    d = tape_document_open ( reserved, sizeof reserved - 1, TAPE_RAW );
    CHECK ( d && d->count == 1 && d->entries[0].status == TAPE_UNPARSED && !d->entries[0].header );
    tape_document_free ( d );

    const uint8_t tmz[] = "TapeMZ!\x1a\x01\x01\x46\0\0\0\0\x46\xff\xff\xff\xff";
    d = tape_document_open ( tmz, sizeof tmz - 1, TAPE_RAW );
    CHECK ( d && d->format == TAPE_TMZ && d->count == 2 );
    CHECK ( d->entries[0].status == TAPE_INVALID && d->entries[1].status == TAPE_SHORT );
    CHECK ( tape_document_issue ( d, tmz, sizeof tmz-1, 1, &issue ) );
    CHECK ( issue.kind == TAPE_ISSUE_LENGTH && issue.offset == 16 && issue.size == 4 );
    CHECK ( issue.expected == UINT32_MAX && issue.actual == 0 );
    tape_document_free ( d );

    for ( uint32_t n = 1; n < sizeof tzx; ++n ) {
        d = tape_document_open ( tzx, n, TAPE_RAW );
        CHECK ( d );
        uint32_t offset = n >= 10 ? 10 : 0;
        for ( uint32_t i = 0; i < d->count; ++i ) {
            CHECK ( d->entries[i].offset == offset && d->entries[i].size > 0 );
            offset += d->entries[i].size;
        }
        CHECK ( offset == n );
        tape_document_free ( d );
    }
    /* Stejná páska jako při měření posuvu v GUI. */
    static uint8_t large[10+3*100000];
    memcpy ( large, tzx, 10 );
    for ( uint32_t i = 10; i < sizeof large; i += 3 ) {
        large[i] = 0x20;
        large[i+1] = 1;
    }
    d = tape_document_open ( large, sizeof large, TAPE_RAW );
    CHECK ( d && d->count == 100000 && d->entries[99999].offset == sizeof large - 3 );
    for ( uint32_t i = 0; i < d->count; ++i ) {
        CHECK ( d->entries[i].status == TAPE_OK && d->entries[i].id == 0x20 );
    }
    tape_document_free ( d );
    return 0;
}

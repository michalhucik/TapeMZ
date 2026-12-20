/**
 * @file cli_output.c
 * @brief Ochrana vstupního souboru a kontrola pozdních chyb zápisu nástrojů CLI.
 */
#include "cli_output.h"
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifdef _WIN32
/** @brief Přečte identitu souboru bez změny jeho obsahu.
 * @param path Vypůjčená cesta pro Windows API ve stejném kódování jako fopen().
 * @param info Výstup platný jen při úspěchu.
 * @return Jedna při úspěchu, nula při chybě otevření nebo dotazu.
 * @pre Nenulové argumenty bez souběžné změny cesty. Popisovač nezůstane otevřený. */
static int file_info ( const char *path, BY_HANDLE_FILE_INFORMATION *info ) {
    HANDLE h = CreateFileA ( path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL );
    if ( h == INVALID_HANDLE_VALUE ) return 0;
    int ok = GetFileType ( h ) == FILE_TYPE_DISK && GetFileInformationByHandle ( h, info );
    CloseHandle ( h );
    return ok;
}
#endif

FILE *cli_output_begin ( CliOutput *out, const char *source, const char *target ) {
    static const char suffix[] = ".tapemz-part";
    *out = (CliOutput){ 0 };
    if ( !target || !*target ) return NULL;
    size_t n = strlen ( target );
    if ( n > SIZE_MAX - sizeof suffix ) return NULL;
#ifdef _WIN32
    DWORD attrs = GetFileAttributesA ( target );
    if ( attrs == INVALID_FILE_ATTRIBUTES ) {
        if ( GetLastError () != ERROR_FILE_NOT_FOUND ) return NULL;
    } else {
        BY_HANDLE_FILE_INFORMATION dst, src;
        if ( attrs & ( FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_READONLY ) ) return NULL;
        if ( !file_info ( target, &dst ) || dst.nNumberOfLinks != 1 ) return NULL;
        if ( source && ( !file_info ( source, &src ) ||
             ( src.dwVolumeSerialNumber == dst.dwVolumeSerialNumber &&
               src.nFileIndexHigh == dst.nFileIndexHigh && src.nFileIndexLow == dst.nFileIndexLow ) ) ) return NULL;
        out->exists = 1;
    }
#else
    struct stat dst, src;
    if ( lstat ( target, &dst ) != 0 ) {
        if ( errno != ENOENT ) return NULL;
    } else {
        if ( !S_ISREG ( dst.st_mode ) || dst.st_nlink != 1 || access ( target, W_OK ) != 0 ) return NULL;
        if ( source && ( stat ( source, &src ) != 0 ||
             ( src.st_dev == dst.st_dev && src.st_ino == dst.st_ino ) ) ) return NULL;
        out->exists = 1;
    }
#endif
    out->part = malloc ( n + sizeof suffix );
    if ( !out->part ) return NULL;
    memcpy ( out->part, target, n );
    memcpy ( out->part + n, suffix, sizeof suffix );
    out->target = target;
    out->stream = fopen ( out->part, "wbx" );
    if ( !out->stream ) {
        free ( out->part );
        out->part = NULL;
        return NULL;
    }
#ifndef _WIN32
    if ( out->exists && fchmod ( fileno ( out->stream ), dst.st_mode & 0777 ) != 0 ) {
        cli_output_finish ( out, 0 );
        return NULL;
    }
#endif
    return out->stream;
}

#ifndef _WIN32
/** @brief Zveřejní hotový pracovní soubor pod novým jménem, existující cíl nikdy nepřepíše.
 * @param part Uzavřený pracovní soubor ve stejném adresáři.
 * @param target Cesta cíle.
 * @return Jedna po zveřejnění, nula při chybě nebo obsazeném cíli.
 * @post Pracovní soubor může po úspěchu zůstat jako druhé jméno, uklidí ho volající.
 * @details Na svazku bez pevných odkazů (FAT, exFAT) zabere jméno výhradně založený prázdný soubor
 * a rename() ho nahradí hotovým. Pád mezi oběma kroky může nechat prázdný cíl. */
static int publish_new ( const char *part, const char *target ) {
    if ( link ( part, target ) == 0 ) return 1;
    if ( errno == EEXIST ) return 0;
    int fd = open ( target, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666 );
    if ( fd < 0 ) return 0;
    close ( fd );
    if ( rename ( part, target ) == 0 ) return 1;
    unlink ( target );
    return 0;
}
#endif

int cli_output_finish ( CliOutput *out, int complete ) {
    int ok = complete && !ferror ( out->stream ) && fflush ( out->stream ) == 0;
    if ( fclose ( out->stream ) != 0 ) ok = 0;
#ifdef _WIN32
    if ( ok ) ok = out->exists ? ReplaceFileA ( out->target, out->part, NULL, 0, NULL, NULL ) != 0 :
                                MoveFileA ( out->part, out->target ) != 0;
    if ( !ok ) remove ( out->part );
#else
    if ( ok ) ok = out->exists ? rename ( out->part, out->target ) == 0 : publish_new ( out->part, out->target );
    if ( !ok || !out->exists ) remove ( out->part );
#endif
    free ( out->part );
    *out = (CliOutput){ 0 };
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

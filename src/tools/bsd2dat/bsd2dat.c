/**
 * @file   bsd2dat.c
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 1.3.0
 * @brief  Export dat BSD/BRD z TMZ (bloky 0x45 a 0x46 s částmi BSD_CHUNK) do binárního souboru.
 *
 * Načte TMZ soubor, najde bloky 0x45 (MZ BASIC Data, v1.0) a 0x46 s částmi
 * BSD_CHUNK (profil BASIC-1Z016), extrahuje z nich kusy a sestaví
 * binární výstup. Podporuje dva režimy: výchozí spojí data ze všech kusů
 * do jednoho souboru, --chunks uloží každý kus jako samostatný soubor do
 * adresáře. Výchozí výstup leží vedle vstupního souboru.
 *
 * @par Použití:
 * @code
 *   bsd2dat input.tmz [volby]
 * @endcode
 *
 * @par Volby
 * - --output CESTA zvolí výstupní soubor nebo adresář částí.
 * - --index N vybere jediný blok s indexem N počítaným od nuly.
 * - --list vypíše bloky BSD bez extrakce.
 * - --chunks uloží každou část do samostatného souboru.
 * - --charset REŽIM vybere znakovou sadu eu (výchozí), jp, utf8-eu nebo utf8-jp.
 * - --version zobrazí verzi programu.
 * - --lib-versions zobrazí verze knihoven.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2017-2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <errno.h>
#include "../common/cli_output.h"

#include "libs/tmz/tmz.h"
#include "libs/tmz/tmz_blocks.h"
#include "libs/tzx/tzx.h"
#include "libs/mzf/mzf.h"
#include "libs/mzf/mzf_tools.h"
#include "libs/endianity/endianity.h"


/** @brief Verze programu bsd2dat. */
#define BSD2DAT_VERSION "1.3.0"


/** @brief Maximální délka cesty k výstupnímu souboru včetně ukončení. */
#define MAX_PATH_LENGTH  1024


/** @brief Znaková sada pro zobrazení názvu souboru (nastaveno z --charset). */
static en_MZF_NAME_ENCODING name_encoding = MZF_NAME_ASCII_EU;


/**
 * @brief Vrátí textový název typu MZF souboru.
 * @param ftype Hodnota MZF ftype pole.
 * @return Statický řetězec s názvem typu.
 */
static const char* mzf_ftype_name ( uint8_t ftype ) {
    switch ( ftype ) {
        /* jména typů podle tabulky ROM !TYP; 04h zapisuje WOPEN# BASICu 1Z-016 */
        case MZF_FTYPE_BSD: return "BSD (BASIC data)";
        case MZF_FTYPE_BRD: return "BRD (BASIC data, WOPEN#)";
        default:            return "Unknown";
    }
}


/**
 * @brief Extrahuje základní název souboru z cesty (bez adresáře a přípony).
 *
 * Z cesty "path/to/file.tmz" vrátí "file".
 *
 * @param path Vstupní cesta k souboru.
 * @param[out] buf Výstupní buffer pro základní název.
 * @param buf_size Velikost výstupního bufferu.
 *
 * @pre path != NULL, buf != NULL, buf_size > 0.
 * @post buf obsahuje nulou ukonceny retezec.
 */
static void extract_basename ( const char *path, char *buf, size_t buf_size ) {
    const char *name = path;
    const char *p;
    for ( p = path; *p; p++ ) {
        if ( *p == '/' || *p == '\\' ) name = p + 1;
    }
    strncpy ( buf, name, buf_size - 1 );
    buf[buf_size - 1] = '\0';
    char *dot = strrchr ( buf, '.' );
    if ( dot && dot != buf ) {
        *dot = '\0';
    }
}


/**
 * @brief Adresář cesty včetně posledního oddělovače.
 *
 * Z "path/to/file.tmz" vrátí "path/to/", z "file.tmz" prázdný řetězec.
 *
 * @param path Cesta.
 * @param[out] buf Výstupní buffer.
 * @param buf_size Velikost bufferu (> 0); delší adresář se zkrátí.
 */
static void extract_dirname ( const char *path, char *buf, size_t buf_size ) {
    size_t len = 0;
    for ( const char *p = path; *p; p++ ) {
        if ( *p == '/' || *p == '\\' ) len = ( size_t ) ( p - path ) + 1;
    }
    if ( len >= buf_size ) len = buf_size - 1;
    memcpy ( buf, path, len );
    buf[len] = '\0';
}


/**
 * @brief Exportuje data BSD z bloku 0x45 nebo 0x46 do jednoho binárního souboru.
 *
 * Spojí datové části všech kusů (včetně posledního s ID 0xFFFF, který nese
 * data jako ostatní) do jednoho souboru.
 *
 * @param input Vypůjčená cesta ke vstupu, který výstup nesmí nahradit.
 * @pre Platné cesty i blok po dobu volání, stabilní výstupní adresář.
 * @post Zveřejní jen úplné soubory. Při chybě ponechá dříve dokončené části.
 * @param block Blok 0x45 nebo 0x46 s částmi BSD_CHUNK.
 * @param block_index Index bloku v TMZ souboru (pro diagnostiku).
 * @param output_path Cesta k výstupnímu souboru.
 * @return EXIT_SUCCESS při úspěchu, EXIT_FAILURE při chybě.
 */
static int export_solid ( const char *input, const st_TZX_BLOCK *block, uint32_t block_index, const char *output_path ) {
    st_MZF_HEADER header;
    uint8_t *chunks_data = NULL;
    uint16_t chunk_count = 0;
    if ( tmz_block_bsd_chunks ( block, &header, &chunks_data, &chunk_count ) != EXIT_SUCCESS ) {
        fprintf ( stderr, "Error: block [%u] is not a valid BSD block\n", block_index );
        return EXIT_FAILURE;
    }

    size_t total_size = ( size_t ) chunk_count * TMZ_BASIC_CHUNK_DATA_SIZE;

    CliOutput output;
    FILE *fp = cli_output_begin ( &output, input, output_path );
    if ( !fp ) {
        fprintf ( stderr, "Error: cannot create output file '%s'\n", output_path );
        free ( chunks_data );
        return EXIT_FAILURE;
    }
    for ( uint16_t i = 0; i < chunk_count; i++ ) {
        const uint8_t *chunk = chunks_data + ( size_t ) i * TMZ_BASIC_CHUNK_SIZE;
        if ( fwrite ( chunk + 2, 1, TMZ_BASIC_CHUNK_DATA_SIZE, fp ) != TMZ_BASIC_CHUNK_DATA_SIZE ) {
            cli_output_finish ( &output, 0 );
            fprintf ( stderr, "Error: cannot write '%s'\n", output_path );
            free ( chunks_data );
            return EXIT_FAILURE;
        }
    }
    if ( cli_output_finish ( &output, chunk_count != 0 ) != EXIT_SUCCESS ) {
        fprintf ( stderr, "Error: cannot finish '%s'\n", output_path );
        free ( chunks_data );
        return EXIT_FAILURE;
    }

    char fname[MZF_FNAME_UTF8_BUF_SIZE];
    mzf_tools_get_fname_ex ( &header, fname, sizeof ( fname ), name_encoding );

    printf ( "  Block [%u] -> %s\n", block_index, output_path );
    printf ( "    Filename : \"%s\"\n", fname );
    printf ( "    Type     : 0x%02X (%s)\n", header.ftype, mzf_ftype_name ( header.ftype ) );
    printf ( "    Chunks   : %u (last ID 0xFFFF)\n", chunk_count );
    printf ( "    Data size: %zu bytes\n", total_size );

    free ( chunks_data );
    return EXIT_SUCCESS;
}


/**
 * @brief Exportuje data BSD z bloku 0x45 nebo 0x46 jako jednotlivé soubory kusů.
 *
 * Vytvoří adresář a do něj uloží každý kus jako samostatný soubor
 * pojmenovaný prefix_NNNN.dat, kde NNNN je ID kusu (do kusu s ID 0xFFFF).
 *
 * @param input Vypůjčená cesta ke vstupu, který výstup nesmí nahradit.
 * @pre Platné cesty i blok po dobu volání, stabilní výstupní adresář.
 * @post Zveřejní jen úplné soubory. Při chybě ponechá dříve dokončené části.
 * @param block Blok 0x45 nebo 0x46 s částmi BSD_CHUNK.
 * @param block_index Index bloku v TMZ souboru (pro diagnostiku).
 * @param output_dir Cesta k výstupnímu adresáři.
 * @param prefix Prefix názvu souborů kusů.
 * @return EXIT_SUCCESS při úspěchu, EXIT_FAILURE při chybě.
 */
static int export_chunks ( const char *input, const st_TZX_BLOCK *block, uint32_t block_index,
                            const char *output_dir, const char *prefix ) {
    st_MZF_HEADER header;
    uint8_t *chunks_data = NULL;
    uint16_t chunk_count = 0;
    if ( tmz_block_bsd_chunks ( block, &header, &chunks_data, &chunk_count ) != EXIT_SUCCESS ) {
        fprintf ( stderr, "Error: block [%u] is not a valid BSD block\n", block_index );
        return EXIT_FAILURE;
    }

    /* POSIX mkdir() vyžaduje druhý argument (mode), Windows mkdir() ne */
#if defined ( _WIN32 )
    if ( mkdir ( output_dir ) != 0 && errno != EEXIST ) {
#else
    if ( mkdir ( output_dir, 0755 ) != 0 && errno != EEXIST ) {
#endif
        fprintf ( stderr, "Error: cannot create output directory '%s': %s\n",
                  output_dir, strerror ( errno ) );
        free ( chunks_data );
        return EXIT_FAILURE;
    }

    uint16_t exported = 0;
    for ( uint16_t i = 0; i < chunk_count; i++ ) {
        const uint8_t *chunk = chunks_data + ( size_t ) i * TMZ_BASIC_CHUNK_SIZE;
        uint16_t chunk_id;
        memcpy ( &chunk_id, chunk, 2 );
        chunk_id = endianity_bswap16_LE ( chunk_id );

        char chunk_path[MAX_PATH_LENGTH];
        int length = snprintf ( chunk_path, sizeof ( chunk_path ), "%s/%s_%04X.dat", output_dir, prefix, chunk_id );

        CliOutput output;
        FILE *fp = length >= 0 && (size_t) length < sizeof chunk_path ?
                   cli_output_begin ( &output, input, chunk_path ) : NULL;
        if ( !fp ) {
            fprintf ( stderr, "Error: cannot create chunk file '%s'\n", chunk_path );
            free ( chunks_data );
            return EXIT_FAILURE;
        }
        int ok = fwrite ( chunk + 2, 1, TMZ_BASIC_CHUNK_DATA_SIZE, fp ) == TMZ_BASIC_CHUNK_DATA_SIZE;
        if ( cli_output_finish ( &output, ok ) != EXIT_SUCCESS ) {
            fprintf ( stderr, "Error: cannot finish chunk '%s'\n", chunk_path );
            free ( chunks_data );
            return EXIT_FAILURE;
        }
        exported++;

        if ( chunk_id == TMZ_BASIC_LAST_CHUNK_ID ) break;
    }

    char fname[MZF_FNAME_UTF8_BUF_SIZE];
    mzf_tools_get_fname_ex ( &header, fname, sizeof ( fname ), name_encoding );

    printf ( "  Block [%u] -> %s/\n", block_index, output_dir );
    printf ( "    Filename : \"%s\"\n", fname );
    printf ( "    Type     : 0x%02X (%s)\n", header.ftype, mzf_ftype_name ( header.ftype ) );
    printf ( "    Chunks   : %u files exported\n", exported );

    free ( chunks_data );
    return EXIT_SUCCESS;
}


/**
 * @brief Zjistí, zda blok nese soubor BSD (0x45, nebo 0x46 s částmi BSD_CHUNK).
 * @param block Blok.
 * @return true = ano.
 */
static bool is_bsd_block ( const st_TZX_BLOCK *block ) {
    if ( block->id != TMZ_BLOCK_ID_MZ_BASIC_DATA && block->id != TMZ_BLOCK_ID_MZ_FILE ) return false;
    st_MZF_HEADER h;
    uint8_t *c = NULL;
    uint16_t n = 0;
    bool ok = ( tmz_block_bsd_chunks ( block, &h, &c, &n ) == EXIT_SUCCESS );
    free ( c );
    return ok;
}


/**
 * @brief Vypíše verze všech použitých knihoven na stdout.
 */
static void print_lib_versions ( void ) {
    printf ( "Library versions:\n" );
    printf ( "  tmz            %s (TMZ format v%s)\n", tmz_version (), tmz_format_version () );
    printf ( "  tzx            %s (TZX format v%s)\n", tzx_version (), tzx_format_version () );
    printf ( "  mzf            %s\n", mzf_version () );
    printf ( "  endianity      %s\n", endianity_version () );
}


/**
 * @brief Vypíše nápovědu programu.
 * @param prog_name Název spuštěného programu (argv[0]).
 */
static void print_usage ( const char *prog_name ) {
    fprintf ( stderr, "Usage: %s <input.tmz> [options]\n\n", prog_name );
    fprintf ( stderr, "Exports BSD/BRD data from TMZ blocks 0x45 and 0x46 (BSD chunks,\n" );
    fprintf ( stderr, "profile BASIC-1Z016) to binary file(s).\n\n" );
    fprintf ( stderr, "Options:\n" );
    fprintf ( stderr, "  --output <path>   Output file (solid) or directory (chunks)\n" );
    fprintf ( stderr, "                    (default: derived from input, next to the input file)\n" );
    fprintf ( stderr, "  --index <N>       Extract only block at index N (0-based)\n" );
    fprintf ( stderr, "  --list            List BSD blocks without extracting\n" );
    fprintf ( stderr, "  --chunks          Export each chunk as separate file into directory\n" );
    fprintf ( stderr, "  --charset <mode>        Character set: eu (default), jp, utf8-eu, utf8-jp\n" );
    fprintf ( stderr, "  --version             Show program version\n" );
    fprintf ( stderr, "  --lib-versions        Show library versions\n" );
}


/**
 * @brief Hlavní funkce - export dat BSD/BRD z TMZ.
 *
 * Zpracuje argumenty příkazové řádky, načte TMZ soubor, najde bloky
 * 0x45 a 0x46 s částmi BSD_CHUNK a extrahuje z nich data. Výchozí
 * výstup leží vedle vstupního souboru, s --output a více bloky vedle
 * --output.
 *
 * @param argc Počet argumentů.
 * @param argv Pole argumentů vypůjčené od systému.
 * @pre Platné argumenty procesu a stabilní cesty po celou dobu převodu.
 * @return EXIT_SUCCESS při úspěchu, EXIT_FAILURE při chybě čtení, zápisu nebo argumentů.
 * @post Informace zapisuje na stdout, chyby na stderr. Jednotlivé hotové soubory
 * zůstávají na disku i při pozdější chybě. Vstup nelze použít jako výstup.
 */
int main ( int argc, char *argv[] ) {

    /* kontrola --version a --lib-versions před kontrolou minimálního počtu argumentů */
    for ( int i = 1; i < argc; i++ ) {
        if ( strcmp ( argv[i], "--version" ) == 0 ) {
            printf ( "bsd2dat %s\n", BSD2DAT_VERSION );
            return EXIT_SUCCESS;
        }
        if ( strcmp ( argv[i], "--lib-versions" ) == 0 ) {
            print_lib_versions ();
            return EXIT_SUCCESS;
        }
    }

    if ( argc < 2 ) {
        print_usage ( argv[0] );
        return EXIT_FAILURE;
    }

    /* výchozí parametry */
    const char *input_file = NULL;
    const char *output_path = NULL;
    int selected_index = -1;
    bool list_only = false;
    bool chunks_mode = false;

    /* zpracování argumentů */
    int positional = 0;
    for ( int i = 1; i < argc; i++ ) {
        if ( strcmp ( argv[i], "--output" ) == 0 ) {
            if ( ++i >= argc ) {
                fprintf ( stderr, "Error: --output requires a value\n" );
                return EXIT_FAILURE;
            }
            output_path = argv[i];
        } else if ( strcmp ( argv[i], "--index" ) == 0 ) {
            if ( ++i >= argc ) {
                fprintf ( stderr, "Error: --index requires a value\n" );
                return EXIT_FAILURE;
            }
            char *endptr;
            long val = strtol ( argv[i], &endptr, 10 );
            if ( *endptr != '\0' || val < 0 || val > 0xFFFFFF ) {
                fprintf ( stderr, "Error: invalid block index '%s'\n", argv[i] );
                return EXIT_FAILURE;
            }
            selected_index = (int) val;
        } else if ( strcmp ( argv[i], "--list" ) == 0 ) {
            list_only = true;
        } else if ( strcmp ( argv[i], "--chunks" ) == 0 ) {
            chunks_mode = true;
        } else if ( strcmp ( argv[i], "--charset" ) == 0 ) {
            if ( ++i >= argc ) {
                fprintf ( stderr, "Error: --charset requires a value\n" );
                return EXIT_FAILURE;
            }
            if ( strcmp ( argv[i], "eu" ) == 0 ) {
                name_encoding = MZF_NAME_ASCII_EU;
            } else if ( strcmp ( argv[i], "jp" ) == 0 ) {
                name_encoding = MZF_NAME_ASCII_JP;
            } else if ( strcmp ( argv[i], "utf8-eu" ) == 0 ) {
                name_encoding = MZF_NAME_UTF8_EU;
            } else if ( strcmp ( argv[i], "utf8-jp" ) == 0 ) {
                name_encoding = MZF_NAME_UTF8_JP;
            } else {
                fprintf ( stderr, "Error: unknown charset '%s' (use: eu, jp, utf8-eu, utf8-jp)\n", argv[i] );
                return EXIT_FAILURE;
            }
        } else if ( argv[i][0] == '-' ) {
            fprintf ( stderr, "Error: unknown option '%s'\n", argv[i] );
            return EXIT_FAILURE;
        } else {
            if ( positional == 0 ) input_file = argv[i];
            else {
                fprintf ( stderr, "Error: too many arguments\n" );
                return EXIT_FAILURE;
            }
            positional++;
        }
    }

    if ( !input_file ) {
        print_usage ( argv[0] );
        return EXIT_FAILURE;
    }

    /* načtení souboru TMZ/TZX */
    st_HANDLER in_handler;
    st_DRIVER in_driver;
    generic_driver_file_init ( &in_driver );

    st_HANDLER *h_in = generic_driver_open_file ( &in_handler, &in_driver,
                                                   (char*) input_file, FILE_DRIVER_OPMODE_RO );
    if ( !h_in ) {
        fprintf ( stderr, "Error: cannot open input file '%s'\n", input_file );
        return EXIT_FAILURE;
    }

    en_TZX_ERROR err;
    st_TZX_FILE *file = tzx_load ( h_in, &err );
    generic_driver_close ( h_in );

    if ( !file ) {
        fprintf ( stderr, "Error: %s\n", tzx_error_string ( err ) );
        return EXIT_FAILURE;
    }

    /* spočítat bloky BSD */
    uint32_t bsd_count = 0;
    for ( uint32_t i = 0; i < file->block_count; i++ ) {
        if ( is_bsd_block ( &file->blocks[i] ) ) {
            bsd_count++;
        }
    }

    /* kontrola --index */
    if ( selected_index >= 0 ) {
        if ( (uint32_t) selected_index >= file->block_count ) {
            fprintf ( stderr, "Error: block index %d out of range (0-%u)\n",
                      selected_index, file->block_count - 1 );
            tzx_free ( file );
            return EXIT_FAILURE;
        }
        if ( !is_bsd_block ( &file->blocks[selected_index] ) ) {
            fprintf ( stderr, "Error: block [%d] is 0x%02X (%s), not a BSD block (0x45 or 0x46 with BSD chunks)\n",
                      selected_index, file->blocks[selected_index].id,
                      tmz_block_id_name ( file->blocks[selected_index].id ) );
            tzx_free ( file );
            return EXIT_FAILURE;
        }
    }

    /* režim --list */
    if ( list_only ) {
        printf ( "=== %s ===\n\n", input_file );
        printf ( "File type: %s, Version: %u.%u, Blocks: %u\n\n",
                 file->is_tmz ? "TMZ" : "TZX",
                 file->header.ver_major, file->header.ver_minor,
                 file->block_count );

        if ( bsd_count == 0 ) {
            printf ( "No BSD blocks (0x45, 0x46) found.\n" );
        } else {
            printf ( "BSD blocks (%u):\n\n", bsd_count );
            for ( uint32_t i = 0; i < file->block_count; i++ ) {
                st_MZF_HEADER hdr;
                uint8_t *chunks_data = NULL;
                uint16_t chunk_count = 0;
                if ( tmz_block_bsd_chunks ( &file->blocks[i], &hdr, &chunks_data, &chunk_count ) != EXIT_SUCCESS ) continue;

                char fname[MZF_FNAME_UTF8_BUF_SIZE];
                mzf_tools_get_fname_ex ( &hdr, fname, sizeof ( fname ), name_encoding );

                printf ( "  [%3u] 0x%02X %s  \"%s\"  type=0x%02X (%s)  chunks=%u  data=%u bytes\n",
                         i, file->blocks[i].id,
                         file->blocks[i].id == TMZ_BLOCK_ID_MZ_BASIC_DATA ? "MZ BASIC Data" : "MZ File",
                         fname, hdr.ftype, mzf_ftype_name ( hdr.ftype ), chunk_count,
                         (unsigned) ( chunk_count * TMZ_BASIC_CHUNK_DATA_SIZE ) );

                free ( chunks_data );
            }
        }

        tzx_free ( file );
        return EXIT_SUCCESS;
    }

    /* extrakce */
    if ( bsd_count == 0 && selected_index < 0 ) {
        fprintf ( stderr, "Error: no BSD blocks (0x45, 0x46) found in '%s'\n", input_file );
        tzx_free ( file );
        return EXIT_FAILURE;
    }

    /* bázový název a adresář výstupu: vedle --output, jinak vedle vstupu */
    char basename[MAX_PATH_LENGTH / 2];
    char dirname[MAX_PATH_LENGTH / 2 - 32];
    if ( output_path ) {
        extract_basename ( output_path, basename, sizeof ( basename ) - 16 );
        extract_dirname ( output_path, dirname, sizeof ( dirname ) );
    } else {
        extract_basename ( input_file, basename, sizeof ( basename ) - 16 );
        extract_dirname ( input_file, dirname, sizeof ( dirname ) );
    }

    printf ( "Extracting from: %s\n\n", input_file );

    int result = EXIT_SUCCESS;
    uint32_t target_count = ( selected_index >= 0 ) ? 1 : bsd_count;
    if ( output_path && strlen ( output_path ) >= MAX_PATH_LENGTH ) {
        fprintf ( stderr, "Error: output path too long\n" );
        tzx_free ( file );
        return EXIT_FAILURE;
    }
    uint32_t extracted = 0;

    for ( uint32_t i = 0; i < file->block_count; i++ ) {

        if ( selected_index >= 0 ) {
            if ( (uint32_t) selected_index != i ) continue;
        } else {
            if ( !is_bsd_block ( &file->blocks[i] ) ) continue;
        }

        if ( chunks_mode ) {
            /* režim částí - export do adresáře */
            char dir_path[MAX_PATH_LENGTH];
            char prefix[MAX_PATH_LENGTH];

            if ( target_count == 1 ) {
                if ( output_path ) {
                    strncpy ( dir_path, output_path, sizeof ( dir_path ) - 1 );
                    dir_path[sizeof ( dir_path ) - 1] = '\0';
                } else {
                    snprintf ( dir_path, sizeof ( dir_path ), "%s%s_chunks", dirname, basename );
                }
                strncpy ( prefix, basename, sizeof ( prefix ) - 1 );
                prefix[sizeof ( prefix ) - 1] = '\0';
            } else {
                snprintf ( dir_path, sizeof ( dir_path ), "%s%s_%03u_chunks",
                           dirname, basename, extracted + 1 );
                snprintf ( prefix, sizeof ( prefix ), "%s_%03u",
                           basename, extracted + 1 );
            }

            if ( export_chunks ( input_file, &file->blocks[i], i, dir_path, prefix ) != EXIT_SUCCESS ) {
                result = EXIT_FAILURE;
            }
        } else {
            /* souvislý režim - export do jednoho souboru */
            char out_path[MAX_PATH_LENGTH];

            if ( target_count == 1 ) {
                if ( output_path ) {
                    strncpy ( out_path, output_path, sizeof ( out_path ) - 1 );
                    out_path[sizeof ( out_path ) - 1] = '\0';
                } else {
                    snprintf ( out_path, sizeof ( out_path ), "%s%s.dat", dirname, basename );
                }
            } else {
                snprintf ( out_path, sizeof ( out_path ), "%s%s_%03u.dat",
                           dirname, basename, extracted + 1 );
            }

            if ( export_solid ( input_file, &file->blocks[i], i, out_path ) != EXIT_SUCCESS ) {
                result = EXIT_FAILURE;
            }
        }

        extracted++;
        if ( selected_index >= 0 ) break;
    }

    if ( result == EXIT_SUCCESS ) printf ( "\nExtracted %u BSD block(s).\n", extracted );

    tzx_free ( file );
    return result;
}

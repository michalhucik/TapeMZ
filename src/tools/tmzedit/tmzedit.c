/**
 * @file   tmzedit.c
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 1.8.0
 * @brief  Editor a spravce TZX/TMZ tape souboru.
 *
 * Nastroj pro manipulaci s bloky v TZX/TMZ souborech:
 * pridavani, odebirani, presun, spojovani, rozdelovani,
 * editace metadat a validace integrity.
 *
 * @par Pouziti:
 * @code
 *   tmzedit list     <file>
 *   tmzedit dump     [--dump-charset <mode>] <file> <index>
 *   tmzedit remove   <file> <index> -o <output>
 *   tmzedit move     <file> <from> <to> -o <output>
 *   tmzedit merge    <file1> <file2> ... -o <output>
 *   tmzedit split    <file> [-o <prefix>]
 *   tmzedit add-text <file> --text "..." -o <output>
 *   tmzedit add-message <file> --text "..." [--time N] -o <output>
 *   tmzedit archive-info <file> [--title X] [--author X] [--year X] [--publisher X] [--comment X] -o <output>
 *   tmzedit set      <file> <index> [--format <fmt>] [--speed <spd>] [--pulse <l_h/l_l,s_h/s_l>] -o <output>
 *   tmzedit validate <file>
 * @endcode
 *
 * @par Volby:
 * Prikazy (subcommands):
 * - list                     : vypsat vsechny bloky v souboru
 * - dump                     : hex dump dat bloku (--dump-charset raw|eu|jp|utf8-eu|utf8-jp)
 * - remove                   : odebrat blok podle indexu
 * - move                     : presunout blok na jinou pozici
 * - merge                    : spojit vice tape souboru do jednoho
 * - split                    : rozdelit pasku na jednotlive programy
 * - add-text                 : pridat Text Description blok (0x30)
 * - add-message              : pridat Message blok (0x31)
 * - archive-info             : pridat/nahradit Archive Info blok (0x32)
 * - set                      : nastavit format/rychlost/pulzy na MZ blocich (0x40/0x41/0x45)
 * - validate                 : zkontrolovat integritu souboru
 *
 * Spolecne volby:
 * - -o &lt;soubor&gt;              : vystupni soubor (vychozi: prepsat vstup)
 * - --charset &lt;mode&gt;         : znakova sada: eu (vychozi), jp, utf8-eu, utf8-jp
 * - --version                : zobrazit verzi programu
 * - --lib-versions           : zobrazit verze knihoven
 *
 * Volby pro add-text:
 * - --text &lt;retezec&gt;         : text popisu
 *
 * Volby pro add-message:
 * - --text &lt;retezec&gt;         : text zpravy
 * - --time &lt;N&gt;               : doba zobrazeni v sekundach (vychozi: 5)
 *
 * Volby pro archive-info:
 * - --title &lt;text&gt;           : nazev programu
 * - --publisher &lt;text&gt;       : vydavatel
 * - --author &lt;text&gt;          : autor(i)
 * - --year &lt;text&gt;            : rok vydani
 * - --comment &lt;text&gt;         : komentar
 *
 * Volby pro set:
 * - --format &lt;fmt&gt;           : format zaznamu (normal, turbo, fastipl, ...)
 * - --speed &lt;spd&gt;            : rychlost zaznamu (1:1, 2:1, ...)
 *
 * @par Changelog:
 * - 2026-12-20: výsledek se zveřejní až po úplném zápisu, neúspěšná úprava nechá původní soubor (1.8.0)
 * - 2026-11-09: bajt rychlosti mimo en_CMTSPEED se vypíše jako neznámý, neindexuje tabulku (1.7.2)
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
#include "../common/cli_driver.h"
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <ctype.h>
#include <math.h>

#include "libs/tmz/tmz.h"
#include "libs/tmz/tmz_blocks.h"
#include "libs/tzx/tzx.h"
#include "libs/mzf/mzf.h"
#include "libs/mzf/mzf_tools.h"
#include "libs/cmtspeed/cmtspeed.h"
#include "libs/endianity/endianity.h"
#include "libs/mzcmt_turbo/mzcmt_turbo.h"


/** @brief Verze programu tmzedit. */
#define TMZEDIT_VERSION "1.8.0"


/** @brief Znakova sada pro zobrazeni nazvu souboru (nastaveno z --charset). */
static en_MZF_NAME_ENCODING name_encoding = MZF_NAME_ASCII_EU;


/* ========================================================================= */
/*  Pomocne funkce                                                           */
/* ========================================================================= */


/**
 * @brief Nacte TZX/TMZ soubor z cesty.
 * @param filename Cesta k souboru.
 * @param err Vystupni chybovy kod.
 * @return Nacteny soubor, nebo NULL pri chybe (hlaseni na stderr).
 */
static st_TZX_FILE* load_file ( const char *filename, en_TZX_ERROR *err ) {

    st_HANDLER handler;
    st_DRIVER driver;
    generic_driver_file_init ( &driver );

    st_HANDLER *h = generic_driver_open_file ( &handler, &driver,
                                                (char*) filename, FILE_DRIVER_OPMODE_RO );
    if ( !h ) {
        fprintf ( stderr, "Error: cannot open file '%s'\n", filename );
        return NULL;
    }

    st_TZX_FILE *file = tzx_load ( h, err );
    generic_driver_close ( h );

    if ( !file ) {
        fprintf ( stderr, "Error: %s\n", tzx_error_string ( *err ) );
    }
    return file;
}


/**
 * @brief Uloží změněný kontejner včetně záměrné úpravy původního souboru.
 * @param filename Vypůjčená cesta k cíli.
 * @param file Vypůjčená data kontejneru.
 * @pre Platné argumenty a stabilní cílový adresář po dobu volání.
 * @post Cíl nahradí až po uzavření dokončeného souboru. Chybu vypíše na stderr.
 * @return EXIT_SUCCESS při úspěchu, EXIT_FAILURE při chybě uložení.
 */
static int save_file ( const char *filename, const st_TZX_FILE *file ) {

    st_HANDLER handler;
    st_DRIVER driver;
    generic_driver_file_init ( &driver );

    CliOutput pending;
    st_HANDLER *h = cli_driver_begin ( &pending, &handler, &driver, NULL, filename );
    if ( !h ) {
        fprintf ( stderr, "Error: cannot create output file '%s'\n", filename );
        return EXIT_FAILURE;
    }

    en_TZX_ERROR err = cli_tzx_finish ( &pending, tzx_save ( h, file ) );

    if ( err != TZX_OK ) {
        fprintf ( stderr, "Error: %s\n", tzx_error_string ( err ) );
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}


/**
 * @brief Parsuje index z retezce.
 * @param str Textova reprezentace cisla.
 * @param[out] value Vystupni hodnota.
 * @return true pri uspechu, false pri chybe.
 */
static bool parse_uint32 ( const char *str, uint32_t *value ) {
    char *end;
    unsigned long v = strtoul ( str, &end, 10 );
    if ( end == str || *end != '\0' ) return false;
    *value = (uint32_t) v;
    return true;
}


/**
 * @brief Vrati textovy nazev typu MZF souboru.
 * @param ftype Hodnota MZF ftype.
 * @return Staticky retezec s nazvem.
 */
static const char* mzf_ftype_name ( uint8_t ftype ) {
    switch ( ftype ) {
        case 0x01: return "OBJ (machine code)";
        case 0x02: return "BTX (BASIC text)";
        case 0x03: return "BSD (BASIC data)";
        case 0x04: return "BRD (BASIC data, WOPEN#)";   /* zapisuje WOPEN# BASICu 1Z-016 */
        case 0x05: return "RB (read and branch)";
        default: return "Unknown";
    }
}


/**
 * @brief Vrati textovy nazev typu Archive Info zaznamu.
 * @param id ID textu dle TZX specifikace.
 * @return Staticky retezec s nazvem.
 */
static const char* archive_text_id_name ( uint8_t id ) {
    switch ( id ) {
        case 0x00: return "Title";
        case 0x01: return "Publisher";
        case 0x02: return "Author(s)";
        case 0x03: return "Year";
        case 0x04: return "Language";
        case 0x05: return "Type";
        case 0x06: return "Price";
        case 0x07: return "Protection";
        case 0x08: return "Origin";
        case 0xFF: return "Comment";
        default:   return "Unknown";
    }
}


/* ========================================================================= */
/*  Subcommand: list                                                         */
/* ========================================================================= */


/**
 * @brief Vypise strucny prehled vsech bloku v souboru.
 *
 * Kazdy blok zobrazuje index, ID, nazev, velikost dat
 * a zakladni info (nazev programu pro MZ bloky, text
 * pro informacni bloky apod.)
 *
 * @param argc Pocet argumentu (za subcommand).
 * @param argv Argumenty.
 * @return EXIT_SUCCESS nebo EXIT_FAILURE.
 */
static int cmd_list ( int argc, char *argv[] ) {

    if ( argc < 1 ) {
        fprintf ( stderr, "Usage: tmzedit list [--charset <mode>] <file>\n" );
        return EXIT_FAILURE;
    }

    /* parsovani voleb specifickych pro list */
    const char *input_file = NULL;
    for ( int i = 0; i < argc; i++ ) {
        if ( strcmp ( argv[i], "--charset" ) == 0 ) {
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
        } else if ( argv[i][0] != '-' ) {
            input_file = argv[i];
        }
    }

    if ( !input_file ) {
        fprintf ( stderr, "Usage: tmzedit list [--charset <mode>] <file>\n" );
        return EXIT_FAILURE;
    }

    en_TZX_ERROR err;
    st_TZX_FILE *file = load_file ( input_file, &err );
    if ( !file ) return EXIT_FAILURE;

    printf ( "File: %s\n", input_file );
    printf ( "Type: %s, version %u.%u, %u block(s)\n\n",
             file->is_tmz ? "TMZ (TapeMZ!)" : "TZX (ZXTape!)",
             file->header.ver_major, file->header.ver_minor,
             file->block_count );

    for ( uint32_t i = 0; i < file->block_count; i++ ) {
        const st_TZX_BLOCK *b = &file->blocks[i];
        bool is_mz = tmz_block_is_mz_extension ( b->id );

        printf ( "  [%3u] 0x%02X  %-25s  %6u B%s",
                 i, b->id, tmz_block_id_name ( b->id ),
                 b->length, is_mz ? "  [MZ]" : "" );

        /* doplnkova informace pro bezne bloky */
        switch ( b->id ) {

            case TMZ_BLOCK_ID_MZ_STANDARD_DATA:
            case TMZ_BLOCK_ID_MZ_TURBO_DATA:
            {
                /* zobrazime nazev programu z MZF hlavicky */
                uint8_t *copy = malloc ( b->length );
                if ( copy ) {
                    memcpy ( copy, b->data, b->length );
                    st_TZX_BLOCK bc = *b;
                    bc.data = copy;
                    uint8_t *body;
                    if ( b->id == TMZ_BLOCK_ID_MZ_STANDARD_DATA ) {
                        st_TMZ_MZ_STANDARD_DATA *d = tmz_block_parse_mz_standard ( &bc, &body, &err );
                        if ( d ) {
                            char fname[MZF_FNAME_UTF8_BUF_SIZE];
                            mzf_tools_get_fname_ex ( &d->mzf_header, fname, sizeof ( fname ), name_encoding );
                            printf ( "  \"%s\"", fname );
                        }
                    } else {
                        st_TMZ_MZ_TURBO_DATA *d = tmz_block_parse_mz_turbo ( &bc, &body, &err );
                        if ( d ) {
                            char fname[MZF_FNAME_UTF8_BUF_SIZE];
                            mzf_tools_get_fname_ex ( &d->mzf_header, fname, sizeof ( fname ), name_encoding );
                            printf ( "  \"%s\"", fname );
                        }
                    }
                    free ( copy );
                }
                break;
            }

            case TZX_BLOCK_ID_STANDARD_SPEED:
                if ( b->length >= 5 ) {
                    uint16_t dlen = b->data[2] | ( b->data[3] << 8 );
                    uint8_t flag = b->data[4];
                    if ( flag == 0x00 && dlen >= 18 ) {
                        /* ZX TAP header: extrakce jmena programu */
                        char zxname[11];
                        memcpy ( zxname, &b->data[6], 10 );
                        zxname[10] = '\0';
                        for ( int j = 9; j >= 0 && zxname[j] == ' '; j-- ) zxname[j] = '\0';
                        printf ( "  \"%s\" (%u B, header)", zxname, dlen );
                    } else {
                        printf ( "  %u B, flag=0x%02X (%s)", dlen, flag,
                                 flag < 128 ? "header" : "data" );
                    }
                }
                break;

            case TZX_BLOCK_ID_PAUSE:
                if ( b->length >= 2 ) {
                    uint16_t p = b->data[0] | ( b->data[1] << 8 );
                    printf ( "  %u ms%s", p, p == 0 ? " (STOP)" : "" );
                }
                break;

            case TZX_BLOCK_ID_GROUP_START:
                if ( b->length >= 1 ) {
                    uint8_t len = b->data[0];
                    if ( 1 + (uint32_t) len <= b->length ) {
                        printf ( "  \"%.*s\"", len, (const char*) ( b->data + 1 ) );
                    }
                }
                break;

            case TZX_BLOCK_ID_TEXT_DESCRIPTION:
                if ( b->length >= 1 ) {
                    uint8_t len = b->data[0];
                    if ( 1 + (uint32_t) len <= b->length ) {
                        int show = len > 50 ? 50 : len;
                        printf ( "  \"%.*s%s\"", show, (const char*) ( b->data + 1 ),
                                 len > 50 ? "..." : "" );
                    }
                }
                break;

            case TZX_BLOCK_ID_ARCHIVE_INFO:
                if ( b->length >= 3 ) {
                    uint8_t cnt = b->data[2];
                    printf ( "  (%u entries)", cnt );
                }
                break;

            default:
                break;
        }

        printf ( "\n" );
    }

    printf ( "\nTotal: %u block(s)\n", file->block_count );
    tzx_free ( file );
    return EXIT_SUCCESS;
}


/* ========================================================================= */
/*  Subcommand: dump                                                         */
/* ========================================================================= */


/**
 * @brief Vypise hex dump dat bloku na danem indexu.
 *
 * Format: 16 bajtu na radek, offset | hex | znaky. Textovy sloupec se
 * interpretuje podle volby --dump-charset (vychozi raw = standardni ASCII;
 * eu/jp/utf8-eu/utf8-jp = konverze ze Sharp MZ znakove sady pres
 * mzf_tools_hex_dump(), nezobrazitelne bajty jako '.').
 *
 * @param argc Pocet argumentu (za subcommand).
 * @param argv Argumenty.
 * @return EXIT_SUCCESS nebo EXIT_FAILURE.
 */
static int cmd_dump ( int argc, char *argv[] ) {

    static const char *usage = "Usage: tmzedit dump [--dump-charset <mode>] <file> <index>\n";

    /* parsovani voleb specifickych pro dump */
    en_MZF_DUMP_CHARSET dump_charset = MZF_DUMP_RAW;
    const char *pos[2] = { NULL, NULL };
    int npos = 0;
    for ( int i = 0; i < argc; i++ ) {
        if ( strcmp ( argv[i], "--dump-charset" ) == 0 ) {
            if ( ++i >= argc ) {
                fprintf ( stderr, "Error: --dump-charset requires a value\n" );
                return EXIT_FAILURE;
            }
            if ( !mzf_tools_parse_dump_charset ( argv[i], &dump_charset ) ) {
                fprintf ( stderr, "Error: unknown dump charset '%s' (use: raw, eu, jp, utf8-eu, utf8-jp)\n", argv[i] );
                return EXIT_FAILURE;
            }
        } else if ( argv[i][0] == '-' && argv[i][1] != '\0' && !isdigit ( ( unsigned char ) argv[i][1] ) ) {
            fprintf ( stderr, "Error: unknown option '%s'\n", argv[i] );
            return EXIT_FAILURE;
        } else if ( npos < 2 ) {
            pos[npos++] = argv[i];
        }
    }

    if ( npos < 2 ) {
        fprintf ( stderr, "%s", usage );
        return EXIT_FAILURE;
    }

    uint32_t index;
    if ( !parse_uint32 ( pos[1], &index ) ) {
        fprintf ( stderr, "Error: invalid block index '%s'\n", pos[1] );
        return EXIT_FAILURE;
    }

    en_TZX_ERROR err;
    st_TZX_FILE *file = load_file ( pos[0], &err );
    if ( !file ) return EXIT_FAILURE;

    if ( index >= file->block_count ) {
        fprintf ( stderr, "Error: block index %u out of range (0-%u)\n",
                  index, file->block_count - 1 );
        tzx_free ( file );
        return EXIT_FAILURE;
    }

    const st_TZX_BLOCK *b = &file->blocks[index];
    printf ( "Block [%u]: ID 0x%02X (%s), %u bytes\n\n",
             index, b->id, tmz_block_id_name ( b->id ), b->length );

    if ( b->length == 0 || !b->data ) {
        printf ( "  (no data)\n" );
        tzx_free ( file );
        return EXIT_SUCCESS;
    }

    /* hex dump: 16 bajtu na radek, textovy sloupec dle --dump-charset */
    mzf_tools_hex_dump ( stdout, b->data, b->length, 0, dump_charset, "  " );

    tzx_free ( file );
    return EXIT_SUCCESS;
}


/* ========================================================================= */
/*  Subcommand: remove                                                       */
/* ========================================================================= */


/**
 * @brief Odebere blok na danem indexu a ulozi vysledek.
 *
 * @param argc Pocet argumentu (za subcommand).
 * @param argv Argumenty.
 * @return EXIT_SUCCESS nebo EXIT_FAILURE.
 */
static int cmd_remove ( int argc, char *argv[] ) {

    const char *output = NULL;
    const char *input = NULL;
    const char *idx_str = NULL;

    /* parsovani argumentu */
    for ( int i = 0; i < argc; i++ ) {
        if ( strcmp ( argv[i], "-o" ) == 0 && i + 1 < argc ) {
            output = argv[++i];
        } else if ( !input ) {
            input = argv[i];
        } else if ( !idx_str ) {
            idx_str = argv[i];
        }
    }

    if ( !input || !idx_str ) {
        fprintf ( stderr, "Usage: tmzedit remove <file> <index> -o <output>\n" );
        return EXIT_FAILURE;
    }

    uint32_t index;
    if ( !parse_uint32 ( idx_str, &index ) ) {
        fprintf ( stderr, "Error: invalid block index '%s'\n", idx_str );
        return EXIT_FAILURE;
    }

    /* pokud neni -o, pouzijeme vstupni soubor (in-place) */
    if ( !output ) output = input;

    en_TZX_ERROR err;
    st_TZX_FILE *file = load_file ( input, &err );
    if ( !file ) return EXIT_FAILURE;

    if ( index >= file->block_count ) {
        fprintf ( stderr, "Error: block index %u out of range (0-%u)\n",
                  index, file->block_count - 1 );
        tzx_free ( file );
        return EXIT_FAILURE;
    }

    printf ( "Removing block [%u]: 0x%02X (%s)\n",
             index, file->blocks[index].id,
             tmz_block_id_name ( file->blocks[index].id ) );

    err = tzx_file_remove_block ( file, index );
    if ( err != TZX_OK ) {
        fprintf ( stderr, "Error: %s\n", tzx_error_string ( err ) );
        tzx_free ( file );
        return EXIT_FAILURE;
    }

    int ret = save_file ( output, file );
    if ( ret == EXIT_SUCCESS ) {
        printf ( "Saved: %s (%u blocks)\n", output, file->block_count );
    }
    tzx_free ( file );
    return ret;
}


/* ========================================================================= */
/*  Subcommand: move                                                         */
/* ========================================================================= */


/**
 * @brief Presune blok z pozice from na pozici to.
 *
 * @param argc Pocet argumentu (za subcommand).
 * @param argv Argumenty.
 * @return EXIT_SUCCESS nebo EXIT_FAILURE.
 */
static int cmd_move ( int argc, char *argv[] ) {

    const char *output = NULL;
    const char *input = NULL;
    const char *from_str = NULL;
    const char *to_str = NULL;

    for ( int i = 0; i < argc; i++ ) {
        if ( strcmp ( argv[i], "-o" ) == 0 && i + 1 < argc ) {
            output = argv[++i];
        } else if ( !input ) {
            input = argv[i];
        } else if ( !from_str ) {
            from_str = argv[i];
        } else if ( !to_str ) {
            to_str = argv[i];
        }
    }

    if ( !input || !from_str || !to_str ) {
        fprintf ( stderr, "Usage: tmzedit move <file> <from> <to> -o <output>\n" );
        return EXIT_FAILURE;
    }

    uint32_t from, to;
    if ( !parse_uint32 ( from_str, &from ) || !parse_uint32 ( to_str, &to ) ) {
        fprintf ( stderr, "Error: invalid index\n" );
        return EXIT_FAILURE;
    }

    if ( !output ) output = input;

    en_TZX_ERROR err;
    st_TZX_FILE *file = load_file ( input, &err );
    if ( !file ) return EXIT_FAILURE;

    if ( from >= file->block_count || to >= file->block_count ) {
        fprintf ( stderr, "Error: index out of range (0-%u)\n", file->block_count - 1 );
        tzx_free ( file );
        return EXIT_FAILURE;
    }

    printf ( "Moving block [%u] -> [%u]: 0x%02X (%s)\n",
             from, to, file->blocks[from].id,
             tmz_block_id_name ( file->blocks[from].id ) );

    err = tzx_file_move_block ( file, from, to );
    if ( err != TZX_OK ) {
        fprintf ( stderr, "Error: %s\n", tzx_error_string ( err ) );
        tzx_free ( file );
        return EXIT_FAILURE;
    }

    int ret = save_file ( output, file );
    if ( ret == EXIT_SUCCESS ) {
        printf ( "Saved: %s (%u blocks)\n", output, file->block_count );
    }
    tzx_free ( file );
    return ret;
}


/* ========================================================================= */
/*  Subcommand: merge                                                        */
/* ========================================================================= */


/**
 * @brief Spoji vice TZX/TMZ souboru do jednoho.
 *
 * Bloky vsech vstupnich souboru se spoji v zadanem poradi.
 * Hlavicka vystupu odpovida prvnimu souboru.
 *
 * @param argc Pocet argumentu (za subcommand).
 * @param argv Argumenty.
 * @return EXIT_SUCCESS nebo EXIT_FAILURE.
 */
static int cmd_merge ( int argc, char *argv[] ) {

    const char *output = NULL;

    /* najdi -o */
    int file_count = 0;
    for ( int i = 0; i < argc; i++ ) {
        if ( strcmp ( argv[i], "-o" ) == 0 && i + 1 < argc ) {
            output = argv[++i];
        } else {
            file_count++;
        }
    }

    if ( file_count < 2 || !output ) {
        fprintf ( stderr, "Usage: tmzedit merge <file1> <file2> ... -o <output>\n" );
        return EXIT_FAILURE;
    }

    /* nacteni prvniho souboru jako zaklad */
    en_TZX_ERROR err;
    st_TZX_FILE *result = NULL;
    int files_merged = 0;

    for ( int i = 0; i < argc; i++ ) {
        if ( strcmp ( argv[i], "-o" ) == 0 ) {
            i++;  /* preskocit hodnotu -o */
            continue;
        }

        st_TZX_FILE *f = load_file ( argv[i], &err );
        if ( !f ) {
            if ( result ) tzx_free ( result );
            return EXIT_FAILURE;
        }

        if ( !result ) {
            result = f;
            printf ( "Base: %s (%u blocks)\n", argv[i], f->block_count );
        } else {
            printf ( "Merge: %s (%u blocks)\n", argv[i], f->block_count );
            err = tzx_file_merge ( result, f );
            tzx_free ( f );
            if ( err != TZX_OK ) {
                fprintf ( stderr, "Error: %s\n", tzx_error_string ( err ) );
                tzx_free ( result );
                return EXIT_FAILURE;
            }
        }
        files_merged++;
    }

    int ret = save_file ( output, result );
    if ( ret == EXIT_SUCCESS ) {
        printf ( "Saved: %s (%u blocks from %d files)\n",
                 output, result->block_count, files_merged );
    }
    tzx_free ( result );
    return ret;
}


/* ========================================================================= */
/*  Subcommand: split                                                        */
/* ========================================================================= */


/**
 * @brief Rozdeli tape soubor na jednotlive programy.
 *
 * Rozdeluje podle Group Start (0x21) / Group End (0x22) bloku.
 * Pokud skupiny neexistuji, kazdy datovy blok je samostatny soubor.
 * Vystupni soubory: &lt;prefix&gt;_000.tzx, &lt;prefix&gt;_001.tzx, ...
 *
 * @param argc Pocet argumentu (za subcommand).
 * @param argv Argumenty.
 * @return EXIT_SUCCESS nebo EXIT_FAILURE.
 */
static int cmd_split ( int argc, char *argv[] ) {

    const char *input = NULL;
    const char *prefix = NULL;

    for ( int i = 0; i < argc; i++ ) {
        if ( strcmp ( argv[i], "-o" ) == 0 && i + 1 < argc ) {
            prefix = argv[++i];
        } else if ( !input ) {
            input = argv[i];
        }
    }

    if ( !input ) {
        fprintf ( stderr, "Usage: tmzedit split <file> [-o <prefix>]\n" );
        return EXIT_FAILURE;
    }

    /* vychozi prefix = vstupni soubor bez pripony */
    char default_prefix[256];
    if ( !prefix ) {
        strncpy ( default_prefix, input, sizeof ( default_prefix ) - 1 );
        default_prefix[sizeof ( default_prefix ) - 1] = '\0';
        char *dot = strrchr ( default_prefix, '.' );
        if ( dot ) *dot = '\0';
        prefix = default_prefix;
    }

    en_TZX_ERROR err;
    st_TZX_FILE *file = load_file ( input, &err );
    if ( !file ) return EXIT_FAILURE;

    /* detekce skupin */
    bool has_groups = false;
    for ( uint32_t i = 0; i < file->block_count; i++ ) {
        if ( file->blocks[i].id == TZX_BLOCK_ID_GROUP_START ) {
            has_groups = true;
            break;
        }
    }

    int part = 0;
    uint32_t start = 0;

    if ( has_groups ) {
        /* rozdeleni podle Group Start / Group End */
        uint32_t i = 0;
        while ( i < file->block_count ) {

            if ( file->blocks[i].id != TZX_BLOCK_ID_GROUP_START ) {
                i++;
                continue;
            }

            /* najdi odpovidajici Group End */
            start = i;
            uint32_t end = i + 1;
            while ( end < file->block_count &&
                    file->blocks[end].id != TZX_BLOCK_ID_GROUP_END ) {
                end++;
            }
            if ( end < file->block_count ) end++; /* vcetne Group End */

            /* vytvorit novy soubor s bloky start..end-1 */
            st_TZX_FILE out = { 0 };
            out.header = file->header;
            out.is_tmz = file->is_tmz;

            /* docasne nastavime bloky primo (bez kopirovani dat) */
            out.blocks = &file->blocks[start];
            out.block_count = end - start;

            char outname[300];
            snprintf ( outname, sizeof ( outname ), "%s_%03d.%s",
                       prefix, part, file->is_tmz ? "tmz" : "tzx" );

            int ret = save_file ( outname, &out );
            if ( ret != EXIT_SUCCESS ) {
                tzx_free ( file );
                return EXIT_FAILURE;
            }

            printf ( "  Part %d: blocks [%u-%u] -> %s\n",
                     part, start, end - 1, outname );
            part++;
            i = end;
        }
    } else {
        /* bez skupin: kazdy audio/datovy blok je samostatny */
        for ( uint32_t i = 0; i < file->block_count; i++ ) {
            uint8_t id = file->blocks[i].id;

            /* preskocit ciste informacni a ridici bloky */
            if ( id == TZX_BLOCK_ID_TEXT_DESCRIPTION ||
                 id == TZX_BLOCK_ID_MESSAGE ||
                 id == TZX_BLOCK_ID_ARCHIVE_INFO ||
                 id == TZX_BLOCK_ID_HARDWARE_TYPE ||
                 id == TZX_BLOCK_ID_CUSTOM_INFO ||
                 id == TZX_BLOCK_ID_GLUE ) continue;

            st_TZX_FILE out = { 0 };
            out.header = file->header;
            out.is_tmz = file->is_tmz;
            out.blocks = &file->blocks[i];
            out.block_count = 1;

            char outname[300];
            snprintf ( outname, sizeof ( outname ), "%s_%03d.%s",
                       prefix, part, file->is_tmz ? "tmz" : "tzx" );

            int ret = save_file ( outname, &out );
            if ( ret != EXIT_SUCCESS ) {
                tzx_free ( file );
                return EXIT_FAILURE;
            }

            printf ( "  Part %d: block [%u] 0x%02X (%s) -> %s\n",
                     part, i, id, tmz_block_id_name ( id ), outname );
            part++;
        }
    }

    printf ( "Split into %d part(s)\n", part );
    tzx_free ( file );
    return EXIT_SUCCESS;
}


/* ========================================================================= */
/*  Subcommand: add-text                                                     */
/* ========================================================================= */


/**
 * @brief Prida blok 0x30 (Text Description) do souboru.
 *
 * @param argc Pocet argumentu (za subcommand).
 * @param argv Argumenty.
 * @return EXIT_SUCCESS nebo EXIT_FAILURE.
 */
static int cmd_add_text ( int argc, char *argv[] ) {

    const char *input = NULL;
    const char *output = NULL;
    const char *text = NULL;

    for ( int i = 0; i < argc; i++ ) {
        if ( strcmp ( argv[i], "-o" ) == 0 && i + 1 < argc ) {
            output = argv[++i];
        } else if ( strcmp ( argv[i], "--text" ) == 0 && i + 1 < argc ) {
            text = argv[++i];
        } else if ( !input ) {
            input = argv[i];
        }
    }

    if ( !input || !text ) {
        fprintf ( stderr, "Usage: tmzedit add-text <file> --text \"...\" [-o <output>]\n" );
        return EXIT_FAILURE;
    }
    if ( !output ) output = input;

    en_TZX_ERROR err;
    st_TZX_FILE *file = load_file ( input, &err );
    if ( !file ) return EXIT_FAILURE;

    st_TZX_BLOCK block;
    err = tzx_block_create_text_description ( text, &block );
    if ( err != TZX_OK ) {
        fprintf ( stderr, "Error: %s\n", tzx_error_string ( err ) );
        tzx_free ( file );
        return EXIT_FAILURE;
    }

    err = tzx_file_append_block ( file, &block );
    if ( err != TZX_OK ) {
        fprintf ( stderr, "Error: %s\n", tzx_error_string ( err ) );
        free ( block.data );
        tzx_free ( file );
        return EXIT_FAILURE;
    }

    printf ( "Added Text Description: \"%s\"\n", text );

    int ret = save_file ( output, file );
    if ( ret == EXIT_SUCCESS ) {
        printf ( "Saved: %s (%u blocks)\n", output, file->block_count );
    }
    tzx_free ( file );
    return ret;
}


/* ========================================================================= */
/*  Subcommand: add-message                                                  */
/* ========================================================================= */


/**
 * @brief Prida blok 0x31 (Message) do souboru.
 *
 * @param argc Pocet argumentu (za subcommand).
 * @param argv Argumenty.
 * @return EXIT_SUCCESS nebo EXIT_FAILURE.
 */
static int cmd_add_message ( int argc, char *argv[] ) {

    const char *input = NULL;
    const char *output = NULL;
    const char *text = NULL;
    uint8_t time_s = 5;

    for ( int i = 0; i < argc; i++ ) {
        if ( strcmp ( argv[i], "-o" ) == 0 && i + 1 < argc ) {
            output = argv[++i];
        } else if ( strcmp ( argv[i], "--text" ) == 0 && i + 1 < argc ) {
            text = argv[++i];
        } else if ( strcmp ( argv[i], "--time" ) == 0 && i + 1 < argc ) {
            uint32_t v;
            if ( parse_uint32 ( argv[i + 1], &v ) && v <= 255 ) {
                time_s = (uint8_t) v;
            }
            i++;
        } else if ( !input ) {
            input = argv[i];
        }
    }

    if ( !input || !text ) {
        fprintf ( stderr, "Usage: tmzedit add-message <file> --text \"...\" [--time N] [-o <output>]\n" );
        return EXIT_FAILURE;
    }
    if ( !output ) output = input;

    en_TZX_ERROR err;
    st_TZX_FILE *file = load_file ( input, &err );
    if ( !file ) return EXIT_FAILURE;

    st_TZX_BLOCK block;
    err = tzx_block_create_message ( text, time_s, &block );
    if ( err != TZX_OK ) {
        fprintf ( stderr, "Error: %s\n", tzx_error_string ( err ) );
        tzx_free ( file );
        return EXIT_FAILURE;
    }

    err = tzx_file_append_block ( file, &block );
    if ( err != TZX_OK ) {
        fprintf ( stderr, "Error: %s\n", tzx_error_string ( err ) );
        free ( block.data );
        tzx_free ( file );
        return EXIT_FAILURE;
    }

    printf ( "Added Message: \"%s\" (%u s)\n", text, time_s );

    int ret = save_file ( output, file );
    if ( ret == EXIT_SUCCESS ) {
        printf ( "Saved: %s (%u blocks)\n", output, file->block_count );
    }
    tzx_free ( file );
    return ret;
}


/* ========================================================================= */
/*  Subcommand: archive-info                                                 */
/* ========================================================================= */


/** @brief Maximalni pocet Archive Info zaznamu */
#define MAX_ARCHIVE_ENTRIES 16


/**
 * @brief Prida nebo nahradi blok 0x32 (Archive Info) v souboru.
 *
 * Pokud soubor uz obsahuje blok 0x32, novy ho nahradi.
 * Podporovane volby: --title, --publisher, --author, --year,
 * --language, --type, --price, --protection, --origin, --comment.
 *
 * @param argc Pocet argumentu (za subcommand).
 * @param argv Argumenty.
 * @return EXIT_SUCCESS nebo EXIT_FAILURE.
 */
static int cmd_archive_info ( int argc, char *argv[] ) {

    const char *input = NULL;
    const char *output = NULL;

    st_TZX_ARCHIVE_ENTRY entries[MAX_ARCHIVE_ENTRIES];
    uint8_t entry_count = 0;

    /* mapovani nazvu voleb na type_id */
    struct { const char *opt; uint8_t type_id; } field_map[] = {
        { "--title",      0x00 },
        { "--publisher",  0x01 },
        { "--author",     0x02 },
        { "--year",       0x03 },
        { "--language",   0x04 },
        { "--type",       0x05 },
        { "--price",      0x06 },
        { "--protection", 0x07 },
        { "--origin",     0x08 },
        { "--comment",    0xFF },
        { NULL, 0 }
    };

    for ( int i = 0; i < argc; i++ ) {
        if ( strcmp ( argv[i], "-o" ) == 0 && i + 1 < argc ) {
            output = argv[++i];
            continue;
        }

        /* zkusit matchovat --title, --author atd. */
        bool matched = false;
        for ( int f = 0; field_map[f].opt; f++ ) {
            if ( strcmp ( argv[i], field_map[f].opt ) == 0 && i + 1 < argc ) {
                if ( entry_count >= MAX_ARCHIVE_ENTRIES ) {
                    fprintf ( stderr, "Error: too many archive info entries\n" );
                    return EXIT_FAILURE;
                }
                entries[entry_count].type_id = field_map[f].type_id;
                entries[entry_count].text = argv[++i];
                entry_count++;
                matched = true;
                break;
            }
        }

        if ( !matched && argv[i][0] != '-' ) {
            if ( !input ) input = argv[i];
        }
    }

    if ( !input || entry_count == 0 ) {
        fprintf ( stderr, "Usage: tmzedit archive-info <file> [--title X] [--author X] "
                  "[--year X] [--publisher X] [--comment X] [-o <output>]\n" );
        return EXIT_FAILURE;
    }
    if ( !output ) output = input;

    en_TZX_ERROR err;
    st_TZX_FILE *file = load_file ( input, &err );
    if ( !file ) return EXIT_FAILURE;

    /* odebrat existujici Archive Info blok (0x32) */
    for ( uint32_t i = 0; i < file->block_count; i++ ) {
        if ( file->blocks[i].id == TZX_BLOCK_ID_ARCHIVE_INFO ) {
            printf ( "Replacing existing Archive Info block [%u]\n", i );
            tzx_file_remove_block ( file, i );
            break;
        }
    }

    /* vytvorit novy blok */
    st_TZX_BLOCK block;
    err = tzx_block_create_archive_info ( entries, entry_count, &block );
    if ( err != TZX_OK ) {
        fprintf ( stderr, "Error: %s\n", tzx_error_string ( err ) );
        tzx_free ( file );
        return EXIT_FAILURE;
    }

    /* vlozit na zacatek (za hlavicku = index 0) */
    err = tzx_file_insert_block ( file, 0, &block );
    if ( err != TZX_OK ) {
        fprintf ( stderr, "Error: %s\n", tzx_error_string ( err ) );
        free ( block.data );
        tzx_free ( file );
        return EXIT_FAILURE;
    }

    printf ( "Added Archive Info (%u entries):\n", entry_count );
    for ( uint8_t i = 0; i < entry_count; i++ ) {
        printf ( "  %-12s: \"%s\"\n",
                 archive_text_id_name ( entries[i].type_id ), entries[i].text );
    }

    int ret = save_file ( output, file );
    if ( ret == EXIT_SUCCESS ) {
        printf ( "Saved: %s (%u blocks)\n", output, file->block_count );
    }
    tzx_free ( file );
    return ret;
}


/* ========================================================================= */
/*  Subcommand: validate                                                     */
/* ========================================================================= */


/**
 * @brief Zkontroluje blok 0x45 (MZ BASIC Data) pro validate.
 *
 * Chyby: blok nejde naparsovat, žádný kus, ID kusu i (kromě posledního)
 * různé od i, poslední ID různé od FFFFh, stroj nebo pulzní sada mimo
 * rozsah. Varování: ftype jiný než 03h/04h, fsize/fstrt/fexec různé od 0,
 * víc než 254 kusů (player blok nepřehraje, BASIC-1Z016 dovolí 254).
 *
 * @param b Blok 0x45 (data se nemění, parsuje se kopie).
 * @param index Index bloku (do výpisu).
 * @param[in,out] errors Počítadlo chyb.
 * @param[in,out] warnings Počítadlo varování.
 */
static void validate_basic_block ( const st_TZX_BLOCK *b, uint32_t index, int *errors, int *warnings ) {
    uint8_t *copy = malloc ( b->length ? b->length : 1 );
    if ( !copy ) {
        printf ( "  ERROR: block [%u] 0x45: out of memory\n", index );
        ( *errors )++;
        return;
    }
    memcpy ( copy, b->data, b->length );
    st_TZX_BLOCK bc = *b;
    bc.data = copy;
    uint8_t *chunks = NULL;
    en_TZX_ERROR err;
    st_TMZ_MZ_BASIC_DATA *d = tmz_block_parse_mz_basic_data ( &bc, &chunks, &err );
    if ( !d ) {
        printf ( "  ERROR: block [%u] 0x45: cannot parse (%s)\n", index, tzx_error_string ( err ) );
        ( *errors )++;
        free ( copy );
        return;
    }
    if ( d->chunk_count == 0 ) {
        printf ( "  ERROR: block [%u] 0x45: no chunks\n", index );
        ( *errors )++;
    }
    for ( uint32_t k = 0; k < d->chunk_count; k++ ) {
        uint16_t id = ( uint16_t ) ( chunks[k * TMZ_BASIC_CHUNK_SIZE] | ( chunks[k * TMZ_BASIC_CHUNK_SIZE + 1] << 8 ) );
        if ( k + 1 < d->chunk_count && id != k ) {
            printf ( "  ERROR: block [%u] 0x45: chunk %u has ID %04X, expected %04X\n", index, k, id, k );
            ( *errors )++;
        } else if ( k + 1 == d->chunk_count && id != TMZ_BASIC_LAST_CHUNK_ID ) {
            printf ( "  ERROR: block [%u] 0x45: last chunk ID %04X, expected FFFF\n", index, id );
            ( *errors )++;
        }
    }
    if ( d->machine >= TMZ_MACHINE_COUNT || d->pulseset >= TMZ_PULSESET_COUNT ) {
        printf ( "  ERROR: block [%u] 0x45: invalid machine %u or pulse set %u\n", index, d->machine, d->pulseset );
        ( *errors )++;
    }
    if ( d->mzf_header.ftype != MZF_FTYPE_BSD && d->mzf_header.ftype != MZF_FTYPE_BRD ) {
        printf ( "  WARNING: block [%u] 0x45: MZF ftype 0x%02X is not 03h or 04h\n", index, d->mzf_header.ftype );
        ( *warnings )++;
    }
    if ( d->mzf_header.fsize || d->mzf_header.fstrt || d->mzf_header.fexec ) {
        printf ( "  WARNING: block [%u] 0x45: MZF fsize/fstrt/fexec are not 0\n", index );
        ( *warnings )++;
    }
    if ( d->chunk_count > 254 ) {
        printf ( "  WARNING: block [%u] 0x45: more than 254 chunks: not playable (BASIC-1Z016)\n", index );
        ( *warnings )++;
    }
    free ( copy );
}


/**
 * @brief Validuje integritu TZX/TMZ souboru.
 *
 * Kontroluje:
 * - Platnost signatury a verze
 * - Zname blokove ID
 * - Parovanost Group Start / Group End
 * - Parovanost Loop Start / Loop End
 * - MZF hlavicky v MZ blocich (ftype, fsize vs body_size)
 * - blok 0x45: kusy, ID, stroj a pulzní sadu (validate_basic_block)
 *
 * @param argc Pocet argumentu (za subcommand).
 * @param argv Argumenty.
 * @return EXIT_SUCCESS pokud je soubor validni, EXIT_FAILURE jinak.
 */
static int cmd_validate ( int argc, char *argv[] ) {

    if ( argc < 1 ) {
        fprintf ( stderr, "Usage: tmzedit validate <file>\n" );
        return EXIT_FAILURE;
    }

    en_TZX_ERROR err;
    st_TZX_FILE *file = load_file ( argv[0], &err );
    if ( !file ) return EXIT_FAILURE;

    int warnings = 0;
    int errors = 0;

    printf ( "Validating: %s\n", argv[0] );
    printf ( "  Type: %s, version %u.%u\n",
             file->is_tmz ? "TMZ" : "TZX",
             file->header.ver_major, file->header.ver_minor );

    /* kontrola verze */
    if ( !file->is_tmz && ( file->header.ver_major != 1 || file->header.ver_minor > 20 ) ) {
        printf ( "  WARNING: unusual TZX version %u.%u\n",
                 file->header.ver_major, file->header.ver_minor );
        warnings++;
    }

    /* kontrola bloku */
    int group_depth = 0;
    int loop_depth = 0;

    for ( uint32_t i = 0; i < file->block_count; i++ ) {
        const st_TZX_BLOCK *b = &file->blocks[i];

        /* neznamy blok? */
        const char *name = tmz_block_id_name ( b->id );
        if ( strcmp ( name, "Unknown" ) == 0 ) {
            printf ( "  WARNING: block [%u] unknown ID 0x%02X (%u bytes)\n",
                     i, b->id, b->length );
            warnings++;
        }

        /* group tracking */
        if ( b->id == TZX_BLOCK_ID_GROUP_START ) {
            group_depth++;
            if ( group_depth > 1 ) {
                printf ( "  ERROR: block [%u] nested Group Start (depth %d)\n",
                         i, group_depth );
                errors++;
            }
        } else if ( b->id == TZX_BLOCK_ID_GROUP_END ) {
            group_depth--;
            if ( group_depth < 0 ) {
                printf ( "  ERROR: block [%u] Group End without matching Group Start\n", i );
                errors++;
                group_depth = 0;
            }
        }

        /* loop tracking */
        if ( b->id == TZX_BLOCK_ID_LOOP_START ) {
            loop_depth++;
            if ( loop_depth > 1 ) {
                printf ( "  ERROR: block [%u] nested Loop Start (depth %d)\n",
                         i, loop_depth );
                errors++;
            }
        } else if ( b->id == TZX_BLOCK_ID_LOOP_END ) {
            loop_depth--;
            if ( loop_depth < 0 ) {
                printf ( "  ERROR: block [%u] Loop End without matching Loop Start\n", i );
                errors++;
                loop_depth = 0;
            }
        }

        /* MZ Standard Data (0x40) - validace MZF hlavicky */
        if ( b->id == TMZ_BLOCK_ID_MZ_STANDARD_DATA && b->length > 0 ) {
            uint8_t *copy = malloc ( b->length );
            if ( copy ) {
                memcpy ( copy, b->data, b->length );
                st_TZX_BLOCK bc = *b;
                bc.data = copy;
                uint8_t *body;
                st_TMZ_MZ_STANDARD_DATA *d = tmz_block_parse_mz_standard ( &bc, &body, &err );
                if ( !d ) {
                    printf ( "  ERROR: block [%u] MZ Standard Data parse failed\n", i );
                    errors++;
                } else {
                    if ( d->mzf_header.ftype == 0 || d->mzf_header.ftype > 0x05 ) {
                        printf ( "  WARNING: block [%u] unusual MZF ftype 0x%02X (%s)\n",
                                 i, d->mzf_header.ftype,
                                 mzf_ftype_name ( d->mzf_header.ftype ) );
                        warnings++;
                    }
                    if ( d->mzf_header.fsize != d->body_size ) {
                        printf ( "  WARNING: block [%u] MZF fsize=%u but body_size=%u\n",
                                 i, d->mzf_header.fsize, d->body_size );
                        warnings++;
                    }
                }
                free ( copy );
            }
        }

        /* MZ BASIC Data (0x45) - kusy a ID */
        if ( b->id == TMZ_BLOCK_ID_MZ_BASIC_DATA ) validate_basic_block ( b, i, &errors, &warnings );
    }

    /* neuzavrene skupiny/smycky */
    if ( group_depth > 0 ) {
        printf ( "  ERROR: %d unclosed Group Start block(s)\n", group_depth );
        errors++;
    }
    if ( loop_depth > 0 ) {
        printf ( "  ERROR: %d unclosed Loop Start block(s)\n", loop_depth );
        errors++;
    }

    /* souhrn */
    printf ( "\n  Blocks: %u, Errors: %d, Warnings: %d\n", file->block_count, errors, warnings );
    if ( errors == 0 && warnings == 0 ) {
        printf ( "  Result: VALID\n" );
    } else if ( errors == 0 ) {
        printf ( "  Result: VALID (with warnings)\n" );
    } else {
        printf ( "  Result: INVALID\n" );
    }

    tzx_free ( file );
    return errors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}


/* ========================================================================= */
/*  Subcommand: set                                                          */
/* ========================================================================= */


/**
 * @brief Naparsuje retezec na hodnotu en_TMZ_FORMAT.
 *
 * Rozpoznava: "normal", "turbo", "fastipl", "sinclair", "fsk",
 * "slow", "direct", "cpm-tape". Prikaz set "sinclair" a "cpm-tape"
 * pro blok 0x41 odmitne (SINCLAIR = TZX blok 0x11, CPM-TAPE = blok 0x46).
 *
 * @param str Vstupni retezec.
 * @param[out] format Vystupni hodnota.
 * @return 0 pri uspechu, -1 pokud retezec neodpovida.
 */
static int parse_format ( const char *str, en_TMZ_FORMAT *format ) {
    if ( strcasecmp ( str, "normal" ) == 0 )   { *format = TMZ_FORMAT_NORMAL;   return 0; }
    if ( strcasecmp ( str, "turbo" ) == 0 )    { *format = TMZ_FORMAT_TURBO;    return 0; }
    if ( strcasecmp ( str, "fastipl" ) == 0 )  { *format = TMZ_FORMAT_FASTIPL;  return 0; }
    if ( strcasecmp ( str, "sinclair" ) == 0 ) { *format = TMZ_FORMAT_SINCLAIR; return 0; }
    if ( strcasecmp ( str, "fsk" ) == 0 )      { *format = TMZ_FORMAT_FSK;      return 0; }
    if ( strcasecmp ( str, "slow" ) == 0 )     { *format = TMZ_FORMAT_SLOW;     return 0; }
    if ( strcasecmp ( str, "direct" ) == 0 )   { *format = TMZ_FORMAT_DIRECT;   return 0; }
    if ( strcasecmp ( str, "cpm-tape" ) == 0 ) { *format = TMZ_FORMAT_CPM_TAPE; return 0; }
    return -1;
}


/**
 * @brief Naparsuje retezec na hodnotu en_CMTSPEED.
 *
 * Rozpoznava pomery: "1:1", "2:1", "2:1cpm", "3:1", "3:2", "7:3",
 * "8:3", "9:7", "25:14".
 * Rozpoznava take baudrate: "1200", "2400", "2800", "3200", "3600" atd.
 * Baudrate se mapuje na nejblizsi en_CMTSPEED s bazi 1200 Bd.
 *
 * @param str Vstupni retezec.
 * @param[out] speed Vystupni hodnota.
 * @return 0 pri uspechu, -1 pokud retezec neodpovida.
 */
static int parse_speed ( const char *str, en_CMTSPEED *speed ) {
    /* pomery */
    if ( strcmp ( str, "1:1" ) == 0 )    { *speed = CMTSPEED_1_1;    return 0; }
    if ( strcmp ( str, "2:1" ) == 0 )    { *speed = CMTSPEED_2_1;    return 0; }
    if ( strcasecmp ( str, "2:1cpm" ) == 0 ) { *speed = CMTSPEED_2_1_CPM; return 0; }
    if ( strcmp ( str, "3:1" ) == 0 )    { *speed = CMTSPEED_3_1;    return 0; }
    if ( strcmp ( str, "3:2" ) == 0 )    { *speed = CMTSPEED_3_2;    return 0; }
    if ( strcmp ( str, "7:3" ) == 0 )    { *speed = CMTSPEED_7_3;    return 0; }
    if ( strcmp ( str, "8:3" ) == 0 )    { *speed = CMTSPEED_8_3;    return 0; }
    if ( strcmp ( str, "9:7" ) == 0 )    { *speed = CMTSPEED_9_7;    return 0; }
    if ( strcmp ( str, "25:14" ) == 0 )  { *speed = CMTSPEED_25_14;  return 0; }

    /* baudrate (ciselna hodnota > 100) */
    char *endptr;
    long val = strtol ( str, &endptr, 10 );
    if ( *endptr == '\0' && val > 100 && val <= 10000 ) {
        *speed = cmtspeed_from_bdspeed ( ( uint16_t ) val, 1200 );
        return 0;
    }

    return -1;
}


/**
 * @brief Vrati textovy nazev formatu zaznamu.
 * @param format Hodnota en_TMZ_FORMAT.
 * @return Staticky retezec s nazvem.
 */
static const char* format_name ( en_TMZ_FORMAT format ) {
    switch ( format ) {
        case TMZ_FORMAT_NORMAL:   return "NORMAL";
        case TMZ_FORMAT_TURBO:    return "TURBO";
        case TMZ_FORMAT_FASTIPL:  return "FASTIPL";
        case TMZ_FORMAT_SINCLAIR: return "SINCLAIR";
        case TMZ_FORMAT_FSK:      return "FSK";
        case TMZ_FORMAT_SLOW:     return "SLOW";
        case TMZ_FORMAT_DIRECT:   return "DIRECT";
        case TMZ_FORMAT_CPM_TAPE: return "CPM-TAPE";
        default:                  return "Unknown";
    }
}


/**
 * @brief Upraví standardní datový blok nebo jej pro nové časování převede na 0x41.
 * @param file Vypůjčený kontejner vlastnící upravovaný blok.
 * @param index Platný index bloku 0x40.
 * @param format Cílový formát, záporná hodnota ponechá původní.
 * @param speed Nová rychlost en_CMTSPEED nebo -1 pro ponechání.
 * @param fsk_speed Úroveň FSK 0 až 6, jinak -1.
 * @param slow_speed Úroveň SLOW 0 až 4, jinak -1.
 * @param has_pulse Nenulové pro vlastní délky pulzů. Při nule se zbývající parametry ignorují.
 * @param p_lh Vysoká část dlouhého pulzu v desetinách mikrosekundy.
 * @param p_ll Nízká část dlouhého pulzu v desetinách mikrosekundy.
 * @param p_sh Vysoká část krátkého pulzu v desetinách mikrosekundy.
 * @param p_sl Nízká část krátkého pulzu v desetinách mikrosekundy.
 * @pre Platný kontejner a ověřené argumenty bez souběžného přístupu.
 * @post Změny proběhnou v paměti. Zápis kontejneru provede volající.
 * @return EXIT_SUCCESS při úspěchu, EXIT_FAILURE při selhání převodu nebo alokace.
 */
static int set_block_0x40 ( st_TZX_FILE *file, uint32_t index,
                             int format, int speed,
                             int fsk_speed, int slow_speed,
                             int has_pulse, uint16_t p_lh, uint16_t p_ll,
                             uint16_t p_sh, uint16_t p_sl ) {
    st_TZX_BLOCK *b = &file->blocks[index];

    /* parsovani bloku do pracovni kopie */
    uint8_t *copy = malloc ( b->length );
    if ( !copy ) {
        fprintf ( stderr, "Error: memory allocation failed\n" );
        return EXIT_FAILURE;
    }
    memcpy ( copy, b->data, b->length );

    st_TZX_BLOCK bc = *b;
    bc.data = copy;
    uint8_t *body_data;
    en_TZX_ERROR err;
    st_TMZ_MZ_STANDARD_DATA *std = tmz_block_parse_mz_standard ( &bc, &body_data, &err );
    if ( !std ) {
        fprintf ( stderr, "Error: failed to parse block [%u]: %s\n",
                  index, tzx_error_string ( err ) );
        free ( copy );
        return EXIT_FAILURE;
    }

    en_TMZ_FORMAT new_format = ( format >= 0 ) ? ( en_TMZ_FORMAT ) format : TMZ_FORMAT_NORMAL;

    /* resolve surove hodnoty speed pro blok 0x41 */
    uint8_t speed_byte;
    if ( new_format == TMZ_FORMAT_FSK ) {
        speed_byte = ( uint8_t ) ( fsk_speed >= 0 ? fsk_speed : 0 );
    } else if ( new_format == TMZ_FORMAT_SLOW ) {
        speed_byte = ( uint8_t ) ( slow_speed >= 0 ? slow_speed : 0 );
    } else {
        speed_byte = ( speed >= 0 ) ? ( uint8_t ) speed : ( uint8_t ) CMTSPEED_1_1;
    }

    if ( !has_pulse && new_format == TMZ_FORMAT_NORMAL && speed_byte == ( uint8_t ) CMTSPEED_1_1 ) {
        /* neni co menit - blok 0x40 uz odpovida */
        printf ( "Block [%u]: already NORMAL 1:1 (0x40), no change needed\n", index );
        free ( copy );
        return EXIT_SUCCESS;
    }

    /* konverze na blok 0x41 */
    st_TMZ_MZ_TURBO_DATA params;
    memset ( &params, 0, sizeof ( params ) );
    params.machine = std->machine;
    params.pulseset = std->pulseset;
    params.format = ( uint8_t ) new_format;
    params.pause_ms = std->pause_ms;
    params.flags = 0;
    memcpy ( &params.mzf_header, &std->mzf_header, sizeof ( st_MZF_HEADER ) );
    params.body_size = std->body_size;

    if ( has_pulse ) {
        params.speed = ( uint8_t ) CMTSPEED_NONE;
        params.long_high = p_lh;
        params.long_low = p_ll;
        params.short_high = p_sh;
        params.short_low = p_sl;
    } else {
        params.speed = speed_byte;
    }

    st_TZX_BLOCK *new_block = tmz_block_create_mz_turbo (
        &params, body_data, std->body_size );
    free ( copy );

    if ( !new_block ) {
        fprintf ( stderr, "Error: failed to create block 0x41\n" );
        return EXIT_FAILURE;
    }

    /* nahradit stary blok novym */
    free ( b->data );
    *b = *new_block;
    free ( new_block );

    if ( has_pulse ) {
        uint32_t sum = p_lh + p_ll + p_sh + p_sl;
        double bd = ( sum > 0 ) ? 2e7 / ( double ) sum : 0;
        printf ( "Block [%u]: converted 0x40 -> 0x41 (custom pulses, ~%.0f Bd)\n",
                 index, bd );
    } else if ( new_format == TMZ_FORMAT_FSK ) {
        printf ( "Block [%u]: converted 0x40 -> 0x41 (format=%s, speed=level %u)\n",
                 index, format_name ( new_format ), speed_byte );
    } else if ( new_format == TMZ_FORMAT_SLOW ) {
        printf ( "Block [%u]: converted 0x40 -> 0x41 (format=%s, speed=level %u)\n",
                 index, format_name ( new_format ), speed_byte );
    } else if ( new_format == TMZ_FORMAT_FASTIPL ) {
        printf ( "Block [%u]: converted 0x40 -> 0x41 (format=%s, speed=%u Bd)\n",
                 index, format_name ( new_format ),
                 cmtspeed_get_bdspeed ( ( en_CMTSPEED ) speed_byte, 1200 ) );
    } else {
        printf ( "Block [%u]: converted 0x40 -> 0x41 (format=%s, speed=%s)\n",
                 index, format_name ( new_format ),
                 cmtspeed_get_ratiotxt ( ( en_CMTSPEED ) speed_byte ) );
    }

    return EXIT_SUCCESS;
}


/**
 * @brief Zmeni format a/nebo rychlost na bloku 0x41 (MZ Turbo Data).
 *
 * Modifikuje format a speed primo v binarnim obsahu bloku.
 * Pokud cilovy format je NORMAL a rychlost 1:1 (bez custom pulzu),
 * blok se prekonvertuje na 0x40 (MZ Standard Data).
 * Pokud has_pulse == 1, nastavi custom pulse rezim (speed=0, pulse fields vyplneny).
 * Pokud speed >= 0, vynuluje pulse fields (tabulkovy rezim).
 *
 * @param file TZX soubor.
 * @param index Index bloku v souboru.
 * @param format Novy format (nebo -1 pro ponechani).
 * @param speed Nova rychlost jako en_CMTSPEED (nebo -1 pro ponechani).
 * @param fsk_speed FSK rychlostni uroven 0-6 (nebo -1 pokud nerelevantni).
 * @param slow_speed SLOW rychlostni uroven 0-4 (nebo -1 pokud nerelevantni).
 * @param has_pulse 1 pokud byly zadany custom pulse hodnoty.
 * @param p_lh Long pulse HIGH (0,1 us, ignorovano pokud has_pulse == 0).
 * @param p_ll Long pulse LOW (0,1 us, ignorovano pokud has_pulse == 0).
 * @param p_sh Short pulse HIGH (0,1 us, ignorovano pokud has_pulse == 0).
 * @param p_sl Short pulse LOW (0,1 us, ignorovano pokud has_pulse == 0).
 * @return EXIT_SUCCESS pri uspechu, EXIT_FAILURE pri chybe.
 */
static int set_block_0x41 ( st_TZX_FILE *file, uint32_t index,
                             int format, int speed,
                             int fsk_speed, int slow_speed,
                             int has_pulse, uint16_t p_lh, uint16_t p_ll,
                             uint16_t p_sh, uint16_t p_sl ) {
    st_TZX_BLOCK *b = &file->blocks[index];

    /* parsovani bloku do pracovni kopie */
    uint8_t *copy = malloc ( b->length );
    if ( !copy ) {
        fprintf ( stderr, "Error: memory allocation failed\n" );
        return EXIT_FAILURE;
    }
    memcpy ( copy, b->data, b->length );

    st_TZX_BLOCK bc = *b;
    bc.data = copy;
    uint8_t *body_data;
    en_TZX_ERROR err;
    st_TMZ_MZ_TURBO_DATA *turbo = tmz_block_parse_mz_turbo ( &bc, &body_data, &err );
    if ( !turbo ) {
        fprintf ( stderr, "Error: failed to parse block [%u]: %s\n",
                  index, tzx_error_string ( err ) );
        free ( copy );
        return EXIT_FAILURE;
    }

    en_TMZ_FORMAT old_format = ( en_TMZ_FORMAT ) turbo->format;
    uint8_t old_speed_byte = turbo->speed;
    en_TMZ_FORMAT new_format = ( format >= 0 ) ? ( en_TMZ_FORMAT ) format : old_format;

    /* validace: --speed neni platny pro FSK/SLOW, --fsk-speed/--slow-speed pro ostatni */
    if ( new_format == TMZ_FORMAT_FSK && speed >= 0 ) {
        fprintf ( stderr, "Error: --speed is not valid for FSK format, use --fsk-speed 0-6\n" );
        free ( copy );
        return EXIT_FAILURE;
    }
    if ( new_format == TMZ_FORMAT_SLOW && speed >= 0 ) {
        fprintf ( stderr, "Error: --speed is not valid for SLOW format, use --slow-speed 0-4\n" );
        free ( copy );
        return EXIT_FAILURE;
    }
    if ( new_format != TMZ_FORMAT_FSK && fsk_speed >= 0 ) {
        fprintf ( stderr, "Error: --fsk-speed is only valid with FSK format\n" );
        free ( copy );
        return EXIT_FAILURE;
    }
    if ( new_format != TMZ_FORMAT_SLOW && slow_speed >= 0 ) {
        fprintf ( stderr, "Error: --slow-speed is only valid with SLOW format\n" );
        free ( copy );
        return EXIT_FAILURE;
    }

    /* resolve surove hodnoty speed pro blok 0x41 */
    uint8_t new_speed_byte;
    if ( new_format == TMZ_FORMAT_FSK ) {
        new_speed_byte = ( fsk_speed >= 0 ) ? ( uint8_t ) fsk_speed : old_speed_byte;
    } else if ( new_format == TMZ_FORMAT_SLOW ) {
        new_speed_byte = ( slow_speed >= 0 ) ? ( uint8_t ) slow_speed : old_speed_byte;
    } else {
        new_speed_byte = ( speed >= 0 ) ? ( uint8_t ) speed : old_speed_byte;
    }

    /*
     * Konverze na 0x40 pouze pokud NORMAL 1:1 a vysledny blok nebude mit custom pulzy.
     * Custom pulzy v novem bloku budou pokud:
     * - has_pulse (uzivatel je explicitne zadal)
     * - speed < 0 (nezmenil rychlost) a original mel custom pulzy
     */
    int existing_custom_pulses = ( turbo->long_high || turbo->long_low ||
                                   turbo->short_high || turbo->short_low );
    int final_has_custom = has_pulse || ( speed < 0 && existing_custom_pulses );

    /* TURBO bez vlastních pulzů: rychlost musí umět profil TurboCopy (jinak by blok nešel přehrát) */
    if ( new_format == TMZ_FORMAT_TURBO && !final_has_custom &&
         !mzcmt_turbo_speed_is_supported ( MZCMT_TURBO_PROFILE_TURBOCOPY_V12X, ( en_CMTSPEED ) new_speed_byte ) ) {
        fprintf ( stderr, "Error: speed %s is not supported by TURBO format (TurboCopy ratios: 1:1, 2:1, 3:2, 7:3, 8:3, 9:7, 3:1)\n",
                  cmtspeed_get_ratiotxt ( ( en_CMTSPEED ) new_speed_byte ) );
        free ( copy );
        return EXIT_FAILURE;
    }

    if ( !final_has_custom &&
         new_format == TMZ_FORMAT_NORMAL && new_speed_byte == ( uint8_t ) CMTSPEED_1_1 ) {
        /* konverze zpet na blok 0x40 */
        st_MZF mzf;
        memcpy ( &mzf.header, &turbo->mzf_header, sizeof ( st_MZF_HEADER ) );
        mzf.body = body_data;
        mzf.body_size = turbo->body_size;

        st_TZX_BLOCK *new_block = tmz_block_from_mzf (
            &mzf, ( en_TMZ_MACHINE ) turbo->machine,
            ( en_TMZ_PULSESET ) turbo->pulseset, turbo->pause_ms );
        free ( copy );

        if ( !new_block ) {
            fprintf ( stderr, "Error: failed to create block 0x40\n" );
            return EXIT_FAILURE;
        }

        free ( b->data );
        *b = *new_block;
        free ( new_block );

        printf ( "Block [%u]: converted 0x41 -> 0x40 (NORMAL 1:1)\n", index );
        return EXIT_SUCCESS;
    }

    /* rekonstrukce bloku 0x41 s novymi parametry */
    st_TMZ_MZ_TURBO_DATA params;
    memset ( &params, 0, sizeof ( params ) );
    params.machine = turbo->machine;
    params.pulseset = turbo->pulseset;
    params.format = ( uint8_t ) new_format;
    params.lgap_length = turbo->lgap_length;
    params.sgap_length = turbo->sgap_length;
    params.pause_ms = turbo->pause_ms;
    params.flags = turbo->flags;
    memcpy ( &params.mzf_header, &turbo->mzf_header, sizeof ( st_MZF_HEADER ) );
    params.body_size = turbo->body_size;

    if ( has_pulse ) {
        /* --pulse: custom pulse rezim (speed=0, pulse fields vyplneny) */
        params.speed = ( uint8_t ) CMTSPEED_NONE;
        params.long_high = p_lh;
        params.long_low = p_ll;
        params.short_high = p_sh;
        params.short_low = p_sl;
    } else if ( speed >= 0 ) {
        /* --speed: tabulkovy rezim (vynulovat pulse fields) */
        params.speed = new_speed_byte;
        params.long_high = 0;
        params.long_low = 0;
        params.short_high = 0;
        params.short_low = 0;
    } else {
        /* zadna zmena rychlosti - zachovat stavajici hodnoty */
        params.speed = new_speed_byte;
        params.long_high = turbo->long_high;
        params.long_low = turbo->long_low;
        params.short_high = turbo->short_high;
        params.short_low = turbo->short_low;
    }

    st_TZX_BLOCK *new_block = tmz_block_create_mz_turbo (
        &params, body_data, turbo->body_size );
    free ( copy );

    if ( !new_block ) {
        fprintf ( stderr, "Error: failed to create block 0x41\n" );
        return EXIT_FAILURE;
    }

    free ( b->data );
    *b = *new_block;
    free ( new_block );

    /* vypis o zmene */
    if ( has_pulse ) {
        uint32_t sum = p_lh + p_ll + p_sh + p_sl;
        double bd = ( sum > 0 ) ? 2e7 / ( double ) sum : 0;
        printf ( "Block [%u]: 0x41 set custom pulses long=%.1f/%.1f short=%.1f/%.1f us (~%.0f Bd)\n",
                 index, p_lh / 10.0, p_ll / 10.0, p_sh / 10.0, p_sl / 10.0, bd );
    } else if ( new_format == TMZ_FORMAT_FSK || new_format == TMZ_FORMAT_SLOW ) {
        printf ( "Block [%u]: 0x41 set format=%s speed=level %u",
                 index, format_name ( new_format ), new_speed_byte );
        if ( new_format != old_format )
            printf ( " (format: %s -> %s)", format_name ( old_format ), format_name ( new_format ) );
        if ( new_speed_byte != old_speed_byte )
            printf ( " (speed: %u -> %u)", old_speed_byte, new_speed_byte );
        printf ( "\n" );
    } else if ( new_format == TMZ_FORMAT_FASTIPL ) {
        printf ( "Block [%u]: 0x41 set format=%s speed=%u Bd",
                 index, format_name ( new_format ),
                 cmtspeed_get_bdspeed ( ( en_CMTSPEED ) new_speed_byte, 1200 ) );
        if ( new_format != old_format )
            printf ( " (format: %s -> %s)", format_name ( old_format ), format_name ( new_format ) );
        if ( new_speed_byte != old_speed_byte )
            printf ( " (speed: %u -> %u Bd)",
                     cmtspeed_get_bdspeed ( ( en_CMTSPEED ) old_speed_byte, 1200 ),
                     cmtspeed_get_bdspeed ( ( en_CMTSPEED ) new_speed_byte, 1200 ) );
        printf ( "\n" );
    } else {
        printf ( "Block [%u]: 0x41 set format=%s speed=%s",
                 index, format_name ( new_format ),
                 cmtspeed_get_ratiotxt ( ( en_CMTSPEED ) new_speed_byte ) );
        if ( new_format != old_format )
            printf ( " (format: %s -> %s)", format_name ( old_format ), format_name ( new_format ) );
        if ( new_speed_byte != old_speed_byte )
            printf ( " (speed: %s -> %s)",
                     cmtspeed_get_ratiotxt ( ( en_CMTSPEED ) old_speed_byte ),
                     cmtspeed_get_ratiotxt ( ( en_CMTSPEED ) new_speed_byte ) );
        printf ( "\n" );
    }

    return EXIT_SUCCESS;
}


/**
 * @brief Zmeni format a/nebo rychlost na MZ bloku.
 *
 * Podporovane bloky:
 * - 0x40 (MZ Standard Data): --format a --speed/--fsk-speed/--slow-speed.
 *   Pokud se nastavi nestandardni hodnoty, blok se konvertuje na 0x41.
 * - 0x41 (MZ Turbo Data): --format a --speed/--fsk-speed/--slow-speed/--pulse.
 *   Pokud se nastavi NORMAL 1:1 (bez custom pulzu), blok se konvertuje na 0x40.
 *   Pro FSK format se pouziva --fsk-speed (0-6), pro SLOW --slow-speed (0-4),
 *   pro ostatni formaty --speed (pomer, napr. 2:1).
 *   --pulse nastavi custom pulse rezim (speed=0, pulse fields vyplneny).
 *   --speed vynuluje pulse fields (tabulkovy rezim).
 *   Kombinace --speed s FSK/SLOW je chyba, stejne jako --fsk-speed/--slow-speed
 *   s jinym formatem. --pulse nelze kombinovat s --speed/--fsk-speed/--slow-speed.
 * - 0x45 (MZ BASIC Data): rychlost neni podporovana.
 *
 * @param argc Pocet argumentu (za subcommand).
 * @param argv Argumenty.
 * @return EXIT_SUCCESS nebo EXIT_FAILURE.
 */
static int cmd_set ( int argc, char *argv[] ) {

    const char *input = NULL;
    const char *output = NULL;
    const char *idx_str = NULL;
    int format = -1;          /* -1 = nezmeneno */
    int speed = -1;           /* -1 = nezmeneno */
    int fsk_speed = -1;       /* -1 = nezadano; platne hodnoty 0-6 */
    int slow_speed = -1;      /* -1 = nezadano; platne hodnoty 0-4 */
    int sinclair_speed = -1;  /* -1 = nezadano; platne hodnoty: 1381, 1772, 2074, 2487 */
    int has_pulse = 0;        /* 1 = --pulse bylo zadano */
    uint16_t pulse_long_h = 0, pulse_long_l = 0;
    uint16_t pulse_short_h = 0, pulse_short_l = 0;

    for ( int i = 0; i < argc; i++ ) {
        if ( strcmp ( argv[i], "-o" ) == 0 && i + 1 < argc ) {
            output = argv[++i];
        } else if ( strcmp ( argv[i], "--format" ) == 0 && i + 1 < argc ) {
            en_TMZ_FORMAT f;
            if ( parse_format ( argv[++i], &f ) != 0 ) {
                fprintf ( stderr, "Error: unknown format '%s'\n", argv[i] );
                return EXIT_FAILURE;
            }
            /* CPM-TAPE se zapisuje jako blok 0x46 (profil PEZIK-2.0A) */
            if ( f == TMZ_FORMAT_CPM_TAPE ) {
                fprintf ( stderr, "Error: CPM-TAPE is written as block 0x46; use mzf2tmz --format cpm-tape "
                                  "or --profile PEZIK-2.0A / IC-10.2-CPM\n" );
                return EXIT_FAILURE;
            }
            /* SINCLAIR je ZX záznam: ukládá se jako TZX blok 0x10/0x11, blok 0x41 SINCLAIR player nepřehraje */
            if ( f == TMZ_FORMAT_SINCLAIR ) {
                fprintf ( stderr, "Error: SINCLAIR is stored as TZX block 0x11 (wav2tmz writes it); "
                                  "use --sinclair-speed on block 0x11\n" );
                return EXIT_FAILURE;
            }
            format = ( int ) f;
        } else if ( strcmp ( argv[i], "--speed" ) == 0 && i + 1 < argc ) {
            en_CMTSPEED s;
            if ( parse_speed ( argv[++i], &s ) != 0 ) {
                fprintf ( stderr, "Error: unknown speed '%s'\n", argv[i] );
                return EXIT_FAILURE;
            }
            speed = ( int ) s;
        } else if ( strcmp ( argv[i], "--fsk-speed" ) == 0 && i + 1 < argc ) {
            char *endptr;
            long val = strtol ( argv[++i], &endptr, 10 );
            if ( *endptr != '\0' || val < 0 || val > 6 ) {
                fprintf ( stderr, "Error: --fsk-speed must be 0-6, got '%s'\n", argv[i] );
                return EXIT_FAILURE;
            }
            fsk_speed = ( int ) val;
        } else if ( strcmp ( argv[i], "--slow-speed" ) == 0 && i + 1 < argc ) {
            char *endptr;
            long val = strtol ( argv[++i], &endptr, 10 );
            if ( *endptr != '\0' || val < 0 || val > 4 ) {
                fprintf ( stderr, "Error: --slow-speed must be 0-4, got '%s'\n", argv[i] );
                return EXIT_FAILURE;
            }
            slow_speed = ( int ) val;
        } else if ( strcmp ( argv[i], "--pulse" ) == 0 && i + 1 < argc ) {
            /* format: long_h/long_l,short_h/short_l (hodnoty v 0,1 us) */
            unsigned lh, ll, sh, sl;
            if ( sscanf ( argv[++i], "%u/%u,%u/%u", &lh, &ll, &sh, &sl ) != 4 ) {
                fprintf ( stderr, "Error: --pulse format: <long_h/long_l,short_h/short_l> (values in 0.1 us)\n" );
                return EXIT_FAILURE;
            }
            if ( lh > 65535 || ll > 65535 || sh > 65535 || sl > 65535 ) {
                fprintf ( stderr, "Error: --pulse values must be 0-65535\n" );
                return EXIT_FAILURE;
            }
            has_pulse = 1;
            pulse_long_h = ( uint16_t ) lh;
            pulse_long_l = ( uint16_t ) ll;
            pulse_short_h = ( uint16_t ) sh;
            pulse_short_l = ( uint16_t ) sl;
        } else if ( strcmp ( argv[i], "--sinclair-speed" ) == 0 && i + 1 < argc ) {
            char *endptr;
            long val = strtol ( argv[++i], &endptr, 10 );
            if ( *endptr != '\0' ||
                 ( val != 1381 && val != 1772 && val != 2074 && val != 2487 ) ) {
                fprintf ( stderr, "Error: --sinclair-speed must be 1381, 1772, 2074 or 2487, got '%s'\n", argv[i] );
                return EXIT_FAILURE;
            }
            sinclair_speed = ( int ) val;
        } else if ( !input ) {
            input = argv[i];
        } else if ( !idx_str ) {
            idx_str = argv[i];
        }
    }

    if ( !input || !idx_str || ( format < 0 && speed < 0 && fsk_speed < 0 && slow_speed < 0 && sinclair_speed < 0 && !has_pulse ) ) {
        fprintf ( stderr, "Usage: tmzedit set <file> <index> [options] [-o <output>]\n\n" );
        fprintf ( stderr, "Options:\n" );
        fprintf ( stderr, "  --format <fmt>       Recording format: normal, turbo, fastipl, fsk, slow,\n" );
        fprintf ( stderr, "                       direct (SINCLAIR is TZX block 0x11, see --sinclair-speed)\n" );
        fprintf ( stderr, "  --speed <ratio>      Speed ratio: 1:1, 2:1, 2:1cpm, 3:1, 3:2, 7:3,\n" );
        fprintf ( stderr, "                       8:3, 9:7, 25:14 (not valid for FSK/SLOW/SINCLAIR)\n" );
        fprintf ( stderr, "  --fsk-speed <level>  FSK speed level: 0-6 (only with --format fsk)\n" );
        fprintf ( stderr, "  --slow-speed <level> SLOW speed level: 0-4 (only with --format slow)\n" );
        fprintf ( stderr, "  --sinclair-speed <Bd> SINCLAIR speed: 1381, 1772, 2074, 2487\n" );
        fprintf ( stderr, "                       (only for block 0x11 Turbo Speed Data)\n" );
        fprintf ( stderr, "  --pulse <l_h/l_l,s_h/s_l>  Custom pulse widths in 0.1 us (e.g. 4980/4980,2490/2490)\n" );
        fprintf ( stderr, "                       Sets speed=0 and custom pulse mode on block 0x41\n\n" );
        fprintf ( stderr, "Block 0x40: --format and --speed (converts to 0x41 if non-standard)\n" );
        fprintf ( stderr, "Block 0x41: --format and --speed/--fsk-speed/--slow-speed/--pulse\n" );
        fprintf ( stderr, "Block 0x11: --sinclair-speed (modifies timing parameters)\n" );
        fprintf ( stderr, "Block 0x45: speed not supported\n" );
        return EXIT_FAILURE;
    }

    /* cross-validace --pulse vs. ostatni rychlostni parametry */
    if ( has_pulse && ( speed >= 0 || fsk_speed >= 0 || slow_speed >= 0 || sinclair_speed >= 0 ) ) {
        fprintf ( stderr, "Error: --pulse cannot be combined with --speed, --fsk-speed, --slow-speed or --sinclair-speed\n" );
        return EXIT_FAILURE;
    }

    /* cross-validace parametru rychlosti vs. format */
    en_TMZ_FORMAT target_format = ( format >= 0 ) ? ( en_TMZ_FORMAT ) format : ( en_TMZ_FORMAT ) -1;

    if ( target_format == TMZ_FORMAT_FSK ) {
        if ( speed >= 0 ) {
            fprintf ( stderr, "Error: --speed is not valid for FSK format, use --fsk-speed 0-6\n" );
            return EXIT_FAILURE;
        }
        if ( slow_speed >= 0 ) {
            fprintf ( stderr, "Error: --slow-speed is not valid for FSK format, use --fsk-speed 0-6\n" );
            return EXIT_FAILURE;
        }
    } else if ( target_format == TMZ_FORMAT_SLOW ) {
        if ( speed >= 0 ) {
            fprintf ( stderr, "Error: --speed is not valid for SLOW format, use --slow-speed 0-4\n" );
            return EXIT_FAILURE;
        }
        if ( fsk_speed >= 0 ) {
            fprintf ( stderr, "Error: --fsk-speed is not valid for SLOW format, use --slow-speed 0-4\n" );
            return EXIT_FAILURE;
        }
    } else if ( target_format == TMZ_FORMAT_SINCLAIR ) {
        if ( speed >= 0 ) {
            fprintf ( stderr, "Error: --speed is not valid for SINCLAIR format, use --sinclair-speed\n" );
            return EXIT_FAILURE;
        }
        if ( fsk_speed >= 0 || slow_speed >= 0 ) {
            fprintf ( stderr, "Error: --fsk-speed/--slow-speed is not valid for SINCLAIR format\n" );
            return EXIT_FAILURE;
        }
    } else if ( format >= 0 ) {
        /* explicitne zadany ne-FSK/ne-SLOW/ne-SINCLAIR format */
        if ( fsk_speed >= 0 ) {
            fprintf ( stderr, "Error: --fsk-speed is only valid with --format fsk\n" );
            return EXIT_FAILURE;
        }
        if ( slow_speed >= 0 ) {
            fprintf ( stderr, "Error: --slow-speed is only valid with --format slow\n" );
            return EXIT_FAILURE;
        }
        if ( sinclair_speed >= 0 ) {
            fprintf ( stderr, "Error: --sinclair-speed is only valid for block 0x11\n" );
            return EXIT_FAILURE;
        }
    } else {
        /* format neni zadany - --fsk-speed/--slow-speed muzou byt platne,
           pokud existujici blok ma FSK/SLOW format. Validace probehne pozdeji
           pri zpracovani bloku, nebo zde zkontrolujeme vzajemnou exkluzivitu. */
        if ( speed >= 0 && ( fsk_speed >= 0 || slow_speed >= 0 || sinclair_speed >= 0 ) ) {
            fprintf ( stderr, "Error: --speed cannot be combined with --fsk-speed, --slow-speed or --sinclair-speed\n" );
            return EXIT_FAILURE;
        }
        if ( fsk_speed >= 0 && ( slow_speed >= 0 || sinclair_speed >= 0 ) ) {
            fprintf ( stderr, "Error: --fsk-speed cannot be combined with --slow-speed or --sinclair-speed\n" );
            return EXIT_FAILURE;
        }
        if ( slow_speed >= 0 && sinclair_speed >= 0 ) {
            fprintf ( stderr, "Error: --slow-speed and --sinclair-speed cannot be used together\n" );
            return EXIT_FAILURE;
        }
    }

    uint32_t index;
    if ( !parse_uint32 ( idx_str, &index ) ) {
        fprintf ( stderr, "Error: invalid block index '%s'\n", idx_str );
        return EXIT_FAILURE;
    }

    if ( !output ) output = input;

    en_TZX_ERROR err;
    st_TZX_FILE *file = load_file ( input, &err );
    if ( !file ) return EXIT_FAILURE;

    if ( index >= file->block_count ) {
        fprintf ( stderr, "Error: block index %u out of range (0-%u)\n",
                  index, file->block_count - 1 );
        tzx_free ( file );
        return EXIT_FAILURE;
    }

    uint8_t block_id = file->blocks[index].id;
    int ret;

    switch ( block_id ) {

        case TMZ_BLOCK_ID_MZ_STANDARD_DATA:
            ret = set_block_0x40 ( file, index, format, speed, fsk_speed, slow_speed,
                                   has_pulse, pulse_long_h, pulse_long_l, pulse_short_h, pulse_short_l );
            break;

        case TMZ_BLOCK_ID_MZ_TURBO_DATA:
            ret = set_block_0x41 ( file, index, format, speed, fsk_speed, slow_speed,
                                   has_pulse, pulse_long_h, pulse_long_l, pulse_short_h, pulse_short_l );
            break;

        case TZX_BLOCK_ID_TURBO_SPEED:
        {
            if ( sinclair_speed < 0 ) {
                fprintf ( stderr, "Error: block 0x11 (Turbo Speed Data) requires --sinclair-speed\n" );
                tzx_free ( file );
                return EXIT_FAILURE;
            }
            if ( format >= 0 || speed >= 0 || fsk_speed >= 0 || slow_speed >= 0 ) {
                fprintf ( stderr, "Error: block 0x11 only supports --sinclair-speed\n" );
                tzx_free ( file );
                return EXIT_FAILURE;
            }

            st_TZX_BLOCK *b = &file->blocks[index];
            if ( b->length < 0x12 ) {
                fprintf ( stderr, "Error: block 0x11 too short\n" );
                tzx_free ( file );
                return EXIT_FAILURE;
            }

            uint16_t old_zero = b->data[6] | ( b->data[7] << 8 );
            uint16_t old_one  = b->data[8] | ( b->data[9] << 8 );
            uint32_t old_bd = ( old_zero + old_one > 0 )
                              ? 3500000 / ( old_zero + old_one ) : 0;

            /*
             * SINCLAIR casovani: zachovavame ZX pomer zero:one = 1:2.
             * Bd = 3500000 / (zero + one) = 3500000 / (3 * zero)
             * => zero = 3500000 / (3 * Bd)
             */
            uint32_t bd = ( uint32_t ) sinclair_speed;
            double zero_d = 3500000.0 / ( 3.0 * bd );
            uint16_t new_zero  = ( uint16_t ) round ( zero_d );
            uint16_t new_one   = ( uint16_t ) round ( 2.0 * zero_d );
            double scale = zero_d / 855.0;
            uint16_t new_pilot = ( uint16_t ) round ( 2168.0 * scale );
            uint16_t new_sync1 = ( uint16_t ) round ( 667.0 * scale );
            uint16_t new_sync2 = ( uint16_t ) round ( 735.0 * scale );

            /* zapis novych hodnot do bloku (LE) */
            b->data[0] = ( uint8_t ) ( new_pilot & 0xFF );
            b->data[1] = ( uint8_t ) ( new_pilot >> 8 );
            b->data[2] = ( uint8_t ) ( new_sync1 & 0xFF );
            b->data[3] = ( uint8_t ) ( new_sync1 >> 8 );
            b->data[4] = ( uint8_t ) ( new_sync2 & 0xFF );
            b->data[5] = ( uint8_t ) ( new_sync2 >> 8 );
            b->data[6] = ( uint8_t ) ( new_zero & 0xFF );
            b->data[7] = ( uint8_t ) ( new_zero >> 8 );
            b->data[8] = ( uint8_t ) ( new_one & 0xFF );
            b->data[9] = ( uint8_t ) ( new_one >> 8 );

            printf ( "Block [%u]: 0x11 set speed=%u Bd (was %u Bd)\n",
                     index, bd, old_bd );

            ret = EXIT_SUCCESS;
            break;
        }

        case TMZ_BLOCK_ID_MZ_BASIC_DATA:
            if ( format >= 0 ) {
                fprintf ( stderr, "Error: block 0x45 (MZ BASIC Data) does not support --format "
                          "(format is always NORMAL)\n" );
                tzx_free ( file );
                return EXIT_FAILURE;
            }
            if ( speed >= 0 || fsk_speed >= 0 || slow_speed >= 0 || sinclair_speed >= 0 ) {
                fprintf ( stderr, "Error: block 0x45 (MZ BASIC Data) does not have a speed field\n" );
                tzx_free ( file );
                return EXIT_FAILURE;
            }
            ret = EXIT_SUCCESS;
            break;

        default:
            fprintf ( stderr, "Error: block [%u] is 0x%02X (%s) - not an MZ data block\n",
                      index, block_id, tmz_block_id_name ( block_id ) );
            tzx_free ( file );
            return EXIT_FAILURE;
    }

    if ( ret != EXIT_SUCCESS ) {
        tzx_free ( file );
        return ret;
    }

    ret = save_file ( output, file );
    if ( ret == EXIT_SUCCESS ) {
        printf ( "Saved: %s (%u blocks)\n", output, file->block_count );
    }
    tzx_free ( file );
    return ret;
}


/* ========================================================================= */
/*  Hlavni funkce                                                            */
/* ========================================================================= */


/**
 * @brief Vypise verze vsech pouzitych knihoven na stdout.
 */
static void print_lib_versions ( void ) {
    printf ( "Library versions:\n" );
    printf ( "  tmz            %s (TMZ format v%s)\n", tmz_version (), tmz_format_version () );
    printf ( "  tzx            %s (TZX format v%s)\n", tzx_version (), tzx_format_version () );
    printf ( "  mzf            %s\n", mzf_version () );
    printf ( "  cmtspeed       %s\n", cmtspeed_version () );
    printf ( "  endianity      %s\n", endianity_version () );
}


/**
 * @brief Vypise napovedu programu.
 * @param prog_name Nazev spusteneho programu (argv[0]).
 */
static void print_usage ( const char *prog_name ) {
    fprintf ( stderr, "Usage: %s <command> [options] <file> [args...]\n\n", prog_name );
    fprintf ( stderr, "Commands:\n" );
    fprintf ( stderr, "  list          List all blocks in the file\n" );
    fprintf ( stderr, "  dump          Hex dump of a block's data\n" );
    fprintf ( stderr, "  remove        Remove a block by index\n" );
    fprintf ( stderr, "  move          Move a block from one position to another\n" );
    fprintf ( stderr, "  merge         Merge multiple tape files into one\n" );
    fprintf ( stderr, "  split         Split tape into separate programs\n" );
    fprintf ( stderr, "  add-text      Add a Text Description block (0x30)\n" );
    fprintf ( stderr, "  add-message   Add a Message block (0x31)\n" );
    fprintf ( stderr, "  archive-info  Add/replace Archive Info block (0x32)\n" );
    fprintf ( stderr, "  set           Set format/speed/pulse on MZ data blocks (0x40/0x41/0x45)\n" );
    fprintf ( stderr, "  validate      Validate file integrity\n" );
    fprintf ( stderr, "\nOptions:\n" );
    fprintf ( stderr, "  -o <output>   Output file (default: overwrite input)\n" );
    fprintf ( stderr, "  --charset <mode>        Character set: eu (default), jp, utf8-eu, utf8-jp\n" );
    fprintf ( stderr, "  --dump-charset <mode>   Dump text column charset: raw (default), eu, jp, utf8-eu, utf8-jp\n" );
    fprintf ( stderr, "  --version             Show program version\n" );
    fprintf ( stderr, "  --lib-versions        Show library versions\n" );
}


/**
 * @brief Hlavni funkce - dispatch na subcommand.
 *
 * Prvni argument za nazvem programu je subcommand.
 * Zbyle argumenty se predaji odpovidajici funkci.
 *
 * @param argc Pocet argumentu.
 * @param argv Pole argumentu.
 * @return EXIT_SUCCESS nebo EXIT_FAILURE.
 */
int main ( int argc, char *argv[] ) {

    if ( argc < 2 ) {
        print_usage ( argv[0] );
        return EXIT_FAILURE;
    }

    const char *cmd = argv[1];
    int sub_argc = argc - 2;
    char **sub_argv = argv + 2;

    if ( strcmp ( cmd, "--version" ) == 0 ) {
        printf ( "tmzedit %s\n", TMZEDIT_VERSION );
        return EXIT_SUCCESS;
    }
    if ( strcmp ( cmd, "--lib-versions" ) == 0 ) {
        print_lib_versions ();
        return EXIT_SUCCESS;
    }

    if ( strcmp ( cmd, "list" ) == 0 )          return cmd_list ( sub_argc, sub_argv );
    if ( strcmp ( cmd, "dump" ) == 0 )          return cmd_dump ( sub_argc, sub_argv );
    if ( strcmp ( cmd, "remove" ) == 0 )        return cmd_remove ( sub_argc, sub_argv );
    if ( strcmp ( cmd, "move" ) == 0 )          return cmd_move ( sub_argc, sub_argv );
    if ( strcmp ( cmd, "merge" ) == 0 )         return cmd_merge ( sub_argc, sub_argv );
    if ( strcmp ( cmd, "split" ) == 0 )         return cmd_split ( sub_argc, sub_argv );
    if ( strcmp ( cmd, "add-text" ) == 0 )      return cmd_add_text ( sub_argc, sub_argv );
    if ( strcmp ( cmd, "add-message" ) == 0 )   return cmd_add_message ( sub_argc, sub_argv );
    if ( strcmp ( cmd, "archive-info" ) == 0 )  return cmd_archive_info ( sub_argc, sub_argv );
    if ( strcmp ( cmd, "set" ) == 0 )           return cmd_set ( sub_argc, sub_argv );
    if ( strcmp ( cmd, "validate" ) == 0 )      return cmd_validate ( sub_argc, sub_argv );

    if ( strcmp ( cmd, "help" ) == 0 || strcmp ( cmd, "--help" ) == 0 || strcmp ( cmd, "-h" ) == 0 ) {
        print_usage ( argv[0] );
        return EXIT_SUCCESS;
    }

    fprintf ( stderr, "Error: unknown command '%s'\n\n", cmd );
    print_usage ( argv[0] );
    return EXIT_FAILURE;
}

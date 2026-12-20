/**
 * @file   tmz2wav.c
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 1.4.0
 * @brief  Konverzni utility TMZ/TZX -> WAV.
 *
 * Nacte TMZ nebo TZX soubor, prehaje vybrane (nebo vsechny) audio bloky
 * pomoci TMZ playeru a vysledny CMT audio signal ulozi
 * jako WAV soubor (mono, 8-bit PCM). Podporuje vyber bloku
 * a pripojeni k existujicimu WAV souboru.
 *
 * Podporuje vsechny bloky, ktere TMZ player umi prehrat:
 * - MZ bloky 0x40, 0x41 a 0x45 přes převod na blok 0x46 (tmz_v1conv),
 *   nepřevoditelné formáty 0x41 přes kodéry mzcmt_*
 * - TZX bloky 0x10-0x15, 0x18 (CSW RLE) a 0x20 pres TZX knihovnu
 * - blok 0x46 (MZ File, TMZ v1.1) přes generátor FM
 *
 * Ridici a informacni bloky jsou preskoceny.
 *
 * Když player odmítne vybraný blok jako nečitelný při zvolené vzorkovací
 * frekvenci (TMZ_PLAYER_ERROR_UNREADABLE), WAV se neuloží a program
 * skončí chybou: záznam bez bloku by se nenahrál. Jiná chyba vybraného
 * bloku se vypíše, WAV se uloží bez něj a program skončí kódem 1.
 * Bloky, které nejsou vybrané (--blocks), návratový kód neovlivní.
 *
 * @par Pouziti:
 * @code
 *   tmz2wav input.tmz output.wav [volby]
 * @endcode
 *
 * @par Volby:
 * - --rate &lt;Hz&gt;        : vzorkovaci frekvence (vychozi: 44100)
 * - --pulseset &lt;sada&gt;  : vychozi pulzni sada: 700, 800, 80b (vychozi: 800)
 * - --blocks &lt;spec&gt;    : vyber bloku (napr. "0", "0,2", "0-2,5")
 * - --append           : pripojit k existujicimu WAV souboru
 * - --version          : zobrazit verzi programu
 * - --lib-versions     : zobrazit verze knihoven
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
#include "libs/cmt_stream/cmt_bitstream.h"
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>

#include "libs/tmz/tmz.h"
#include "libs/tzx/tzx.h"
#include "libs/tmz/tmz_blocks.h"
#include "libs/tmz/tmz_player.h"
#include "libs/cmt_stream/cmt_stream.h"
#include "libs/wav/wav.h"
#include "libs/generic_driver/generic_driver.h"
#include "libs/generic_driver/memory_driver.h"

/** @brief Verze programu tmz2wav (z @version v hlavicce souboru). */
#define TMZ2WAV_VERSION  "1.4.0"


/**
 * @brief Pripoji vsechny pulzy ze zdrojoveho vstreamu do ciloveho vstreamu.
 *
 * Cte pulzy ze zdrojoveho vstreamu pres cmt_vstream_read_pulse()
 * a zapisuje je do ciloveho vstreamu pres cmt_vstream_add_value_long()
 * (pulz s 0 vzorky se vynecha; souvisly beh stejne urovne, i delsi nez
 * jeden event, se v cili spoji nebo rozdeli spravne).
 * Po zavolani je cteci pozice zdrojoveho vstreamu na konci.
 *
 * @param dst Cilovy vstream (nesmi byt NULL).
 * @param src Zdrojovy vstream (nesmi byt NULL).
 * @return EXIT_SUCCESS pri uspechu, EXIT_FAILURE pri chybe zapisu.
 *
 * @pre Oba vstreamy musi mit stejnou vzorkovaci frekvenci.
 * @post Vsechny pulzy ze src jsou pridany na konec dst.
 */
static int vstream_append ( st_CMT_VSTREAM *dst, st_CMT_VSTREAM *src ) {
    cmt_vstream_read_reset ( src );
    uint64_t samples;
    int value;
    while ( cmt_vstream_read_pulse ( src, &samples, &value ) == EXIT_SUCCESS ) {
        if ( samples == 0 ) continue;
        if ( cmt_vstream_add_value_long ( dst, value, samples ) != EXIT_SUCCESS ) {
            return EXIT_FAILURE;
        }
    }
    return EXIT_SUCCESS;
}


/**
 * @brief Naparsuje retezec na hodnotu en_MZTAPE_PULSESET.
 *
 * Rozpoznava: "700", "800", "80b".
 *
 * @param str Vstupni retezec.
 * @param[out] pulseset Vystupni hodnota.
 * @return 0 pri uspechu, -1 pokud retezec neodpovida.
 */
static int parse_pulseset ( const char *str, en_MZTAPE_PULSESET *pulseset ) {
    if ( strcasecmp ( str, "700" ) == 0 )  { *pulseset = MZTAPE_PULSESET_700; return 0; }
    if ( strcasecmp ( str, "800" ) == 0 )  { *pulseset = MZTAPE_PULSESET_800; return 0; }
    if ( strcasecmp ( str, "80b" ) == 0 )  { *pulseset = MZTAPE_PULSESET_80B; return 0; }
    return -1;
}


/**
 * @brief Vrati textovy nazev pulsni sady.
 * @param pulseset Hodnota en_MZTAPE_PULSESET.
 * @return Staticky retezec s nazvem.
 */
static const char* pulseset_name ( en_MZTAPE_PULSESET pulseset ) {
    switch ( pulseset ) {
        case MZTAPE_PULSESET_700: return "MZ-700/80K/80A";
        case MZTAPE_PULSESET_800: return "MZ-800/1500";
        case MZTAPE_PULSESET_80B: return "MZ-80B";
        default:                  return "Unknown";
    }
}


/**
 * @brief Naparsuje retezec vyberu bloku do bool pole.
 *
 * Podporovane formaty:
 * - "0"         - jeden blok
 * - "0,2"       - vice bloku oddelenych carkou
 * - "0-2"       - rozsah (vcetne obou koncu)
 * - "0-2,5,7-9" - kombinace
 *
 * @param spec Vstupni retezec specifikace.
 * @param block_count Celkovy pocet bloku v souboru.
 * @return Dynamicky alokovane bool pole o velikosti block_count,
 *         kde true = blok je vybrany. NULL pri chybe (nevalidni format,
 *         index mimo rozsah, selhani alokace).
 *
 * @post Volajici musi uvolnit vracene pole pres free().
 */
static bool* parse_block_spec ( const char *spec, uint32_t block_count ) {
    bool *selected = calloc ( block_count, sizeof ( bool ) );
    if ( !selected ) return NULL;

    const char *p = spec;
    while ( *p ) {
        /* preskocit mezery */
        while ( *p == ' ' ) p++;
        if ( !*p ) break;

        /* naparsovat cislo */
        char *endptr;
        long start = strtol ( p, &endptr, 10 );
        if ( endptr == p || start < 0 ) { free ( selected ); return NULL; }
        long end = start;
        p = endptr;

        /* kontrola rozsahu "N-M" */
        if ( *p == '-' ) {
            p++;
            end = strtol ( p, &endptr, 10 );
            if ( endptr == p || end < 0 ) { free ( selected ); return NULL; }
            p = endptr;
        }

        /* validace indexu */
        if ( start >= (long) block_count || end >= (long) block_count || start > end ) {
            free ( selected );
            return NULL;
        }

        /* oznacit vybrane bloky */
        for ( long i = start; i <= end; i++ ) {
            selected[i] = true;
        }

        /* preskocit carku */
        if ( *p == ',' ) p++;
        else if ( *p != '\0' ) { free ( selected ); return NULL; }
    }

    return selected;
}


/**
 * @brief Vypise verze vsech pouzitych knihoven na stdout.
 */
static void print_lib_versions ( void ) {
    printf ( "Library versions:\n" );
    printf ( "  tmz            %s (TMZ format v%s)\n", tmz_version (), tmz_format_version () );
    printf ( "  tzx            %s (TZX format v%s)\n", tzx_version (), tzx_format_version () );
    printf ( "  cmt_stream     %s\n", cmt_stream_version () );
    printf ( "  generic_driver %s\n", generic_driver_version () );
}


/**
 * @brief Vypise napovedu programu.
 * @param prog_name Nazev spusteneho programu (argv[0]).
 */
static void print_usage ( const char *prog_name ) {
    fprintf ( stderr, "Usage: %s <input.tmz|input.tzx> <output.wav> [options]\n\n", prog_name );
    fprintf ( stderr, "Converts TMZ/TZX tape archive to WAV audio file.\n\n" );
    fprintf ( stderr, "Options:\n" );
    fprintf ( stderr, "  --rate <Hz>          Sample rate (default: 44100)\n" );
    fprintf ( stderr, "  --pulseset <set>     Default pulse set: 700, 800, 80b (default: 800)\n" );
    fprintf ( stderr, "  --blocks <spec>      Select blocks to export (e.g. \"0\", \"0,2\", \"0-2,5\")\n" );
    fprintf ( stderr, "  --append             Append to existing WAV file\n" );
    fprintf ( stderr, "  --version            Show program version\n" );
    fprintf ( stderr, "  --lib-versions       Show library versions\n" );
}


/**
 * @brief Hlavni funkce - konverze TMZ/TZX -> WAV.
 *
 * Zpracuje argumenty prikazove radky, nacte TMZ/TZX soubor,
 * prehaje vybrane (nebo vsechny) audio bloky pomoci TMZ playeru
 * do jednoho spojeneho vstreamu a ulozi vysledek jako WAV soubor.
 *
 * Podporuje vyber konkretnich bloku (--blocks) a pripojeni
 * k existujicimu WAV souboru (--append).
 *
 * @param argc Počet argumentů.
 * @param argv Pole argumentů vypůjčené od systému.
 * @pre Platné argumenty procesu a stabilní cesty po dobu převodu.
 * @post Cíl nesmí být vstup. Při chybě zápisu nebo zavření zůstává původní WAV
 * zachován i při připojení. Informace zapisuje na stdout, chyby na stderr.
 * @return EXIT_SUCCESS při úspěchu, EXIT_FAILURE při chybě. Chyba je i vybraný
 *         blok, který se nepřehrál: nečitelný blok (UNREADABLE) WAV neuloží,
 *         jiná chyba bloku WAV uloží bez něj.
 */
int main ( int argc, char *argv[] ) {

    /* Inicializace paměťových ovladačů. */
    memory_driver_init();

    if ( argc < 2 ) {
        print_usage ( argv[0] );
        return EXIT_FAILURE;
    }

    /* vychozi parametry */
    const char *input_file = NULL;
    const char *output_file = NULL;
    uint32_t sample_rate = CMTSTREAM_DEFAULT_RATE;
    en_MZTAPE_PULSESET pulseset = MZTAPE_PULSESET_800;
    const char *blocks_spec = NULL;
    bool append_mode = false;

    /* parsovani argumentu */
    int positional = 0;
    for ( int i = 1; i < argc; i++ ) {
        if ( strcmp ( argv[i], "--version" ) == 0 ) {
            printf ( "tmz2wav %s\n", TMZ2WAV_VERSION );
            return EXIT_SUCCESS;
        } else if ( strcmp ( argv[i], "--lib-versions" ) == 0 ) {
            print_lib_versions ();
            return EXIT_SUCCESS;
        } else if ( strcmp ( argv[i], "--rate" ) == 0 ) {
            if ( ++i >= argc ) {
                fprintf ( stderr, "Error: --rate requires a value\n" );
                return EXIT_FAILURE;
            }
            char *endptr;
            long val = strtol ( argv[i], &endptr, 10 );
            if ( *endptr != '\0' || val < 8000 || val > 192000 ) {
                fprintf ( stderr, "Error: sample rate must be 8000-192000 Hz\n" );
                return EXIT_FAILURE;
            }
            sample_rate = (uint32_t) val;
        } else if ( strcmp ( argv[i], "--pulseset" ) == 0 ) {
            if ( ++i >= argc ) {
                fprintf ( stderr, "Error: --pulseset requires a value\n" );
                return EXIT_FAILURE;
            }
            if ( parse_pulseset ( argv[i], &pulseset ) != 0 ) {
                fprintf ( stderr, "Error: unknown pulseset '%s'\n", argv[i] );
                return EXIT_FAILURE;
            }
        } else if ( strcmp ( argv[i], "--blocks" ) == 0 ) {
            if ( ++i >= argc ) {
                fprintf ( stderr, "Error: --blocks requires a value\n" );
                return EXIT_FAILURE;
            }
            blocks_spec = argv[i];
        } else if ( strcmp ( argv[i], "--append" ) == 0 ) {
            append_mode = true;
        } else if ( argv[i][0] == '-' ) {
            fprintf ( stderr, "Error: unknown option '%s'\n", argv[i] );
            return EXIT_FAILURE;
        } else {
            if ( positional == 0 ) input_file = argv[i];
            else if ( positional == 1 ) output_file = argv[i];
            else {
                fprintf ( stderr, "Error: too many arguments\n" );
                return EXIT_FAILURE;
            }
            positional++;
        }
    }

    if ( !input_file || !output_file ) {
        print_usage ( argv[0] );
        return EXIT_FAILURE;
    }

    /* nacteni TMZ/TZX souboru */
    st_HANDLER in_handler;
    st_DRIVER in_driver;
    generic_driver_file_init ( &in_driver );

    st_HANDLER *h_in = generic_driver_open_file ( &in_handler, &in_driver,
                                                   (char*) input_file, FILE_DRIVER_OPMODE_RO );
    if ( !h_in ) {
        fprintf ( stderr, "Error: cannot open input file '%s'\n", input_file );
        return EXIT_FAILURE;
    }

    en_TZX_ERROR tmz_err;
    st_TZX_FILE *file = tzx_load ( h_in, &tmz_err );
    generic_driver_close ( h_in );

    if ( !file ) {
        fprintf ( stderr, "Error: %s\n", tzx_error_string ( tmz_err ) );
        return EXIT_FAILURE;
    }

    printf ( "Input  : %s (%s, v%u.%u, %u blocks)\n",
             input_file,
             file->is_tmz ? "TMZ" : "TZX",
             file->header.ver_major, file->header.ver_minor,
             file->block_count );
    printf ( "Output : %s%s\n", output_file, append_mode ? " (append)" : "" );
    printf ( "Rate   : %u Hz\n", sample_rate );
    printf ( "Pulseset: %s\n", pulseset_name ( pulseset ) );

    /* parsovani vyberu bloku */
    bool *block_selection = NULL;
    if ( blocks_spec ) {
        block_selection = parse_block_spec ( blocks_spec, file->block_count );
        if ( !block_selection ) {
            fprintf ( stderr, "Error: invalid block specification '%s' (valid range: 0-%u)\n",
                      blocks_spec, file->block_count - 1 );
            tzx_free ( file );
            return EXIT_FAILURE;
        }
        printf ( "Blocks : %s\n", blocks_spec );
    }

    printf ( "\n" );

    /* konfigurace playeru */
    st_TMZ_PLAYER_CONFIG config;
    tmz_player_config_init ( &config );
    config.sample_rate = sample_rate;
    config.stream_type = CMT_STREAM_TYPE_VSTREAM;
    config.default_pulseset = pulseset;

    /* vytvorit nebo nacist master vstream */
    st_CMT_VSTREAM *master = NULL;

    if ( append_mode ) {
        /* append mod - nacist existujici WAV */
        st_HANDLER append_handler;
        st_DRIVER append_driver;
        generic_driver_file_init ( &append_driver );

        st_HANDLER *h_append = generic_driver_open_file ( &append_handler, &append_driver,
                                                           (char*) output_file, FILE_DRIVER_OPMODE_RO );
        if ( !h_append ) {
            fprintf ( stderr, "Error: cannot open WAV file '%s' for append\n", output_file );
            free ( block_selection );
            tzx_free ( file );
            return EXIT_FAILURE;
        }

        /* parsovani a validace WAV hlavicky */
        en_WAV_ERROR wav_err;
        st_WAV_SIMPLE_HEADER *wav_hdr = wav_simple_header_new_from_handler ( h_append, &wav_err );
        if ( !wav_hdr ) {
            fprintf ( stderr, "Error: cannot read WAV header: %s\n", wav_error_string ( wav_err ) );
            generic_driver_close ( h_append );
            free ( block_selection );
            tzx_free ( file );
            return EXIT_FAILURE;
        }

        if ( wav_hdr->sample_rate != sample_rate ) {
            fprintf ( stderr, "Error: WAV sample rate mismatch (%u Hz in file, %u Hz requested)\n",
                      wav_hdr->sample_rate, sample_rate );
            wav_simple_header_destroy ( wav_hdr );
            generic_driver_close ( h_append );
            free ( block_selection );
            tzx_free ( file );
            return EXIT_FAILURE;
        }

        if ( wav_hdr->format_code != WAVE_FORMAT_CODE_PCM || wav_hdr->channels != 1 ) {
            fprintf ( stderr, "Error: append requires mono PCM WAV file\n" );
            wav_simple_header_destroy ( wav_hdr );
            generic_driver_close ( h_append );
            free ( block_selection );
            tzx_free ( file );
            return EXIT_FAILURE;
        }

        printf ( "Existing WAV: %.3f s, %u Hz, %u-bit\n\n",
                 wav_hdr->count_sec, wav_hdr->sample_rate, wav_hdr->bits_per_sample );

        wav_simple_header_destroy ( wav_hdr );

        /* nacist WAV do vstreamu */
        master = cmt_vstream_new_from_wav ( h_append, CMT_STREAM_POLARITY_NORMAL );
        generic_driver_close ( h_append );

        if ( !master ) {
            fprintf ( stderr, "Error: failed to load WAV as vstream\n" );
            free ( block_selection );
            tzx_free ( file );
            return EXIT_FAILURE;
        }
    } else {
        /* standardni mod - prazdny master vstream */
        master = cmt_vstream_new ( sample_rate, CMT_VSTREAM_BYTELENGTH8, 0,
                                    CMT_STREAM_POLARITY_NORMAL );
        if ( !master ) {
            fprintf ( stderr, "Error: failed to create master vstream\n" );
            free ( block_selection );
            tzx_free ( file );
            return EXIT_FAILURE;
        }
    }

    /* prehrat bloky a pripojit do master vstreamu */
    uint32_t audio_blocks = 0;
    uint32_t skipped_blocks = 0;
    uint32_t error_blocks = 0;
    uint32_t unreadable_blocks = 0;
    uint32_t failed_selected = 0;   /* vybrané bloky, které se nepřehrály z jiného důvodu než UNREADABLE */

    st_TMZ_PLAYER_STATE state;
    tmz_player_state_init ( &state, file, &config );

    while ( !tmz_player_state_finished ( &state ) ) {
        en_TMZ_PLAYER_ERROR player_err;
        st_CMT_STREAM *stream = tmz_player_play_next ( &state, &player_err );

        if ( stream ) {
            uint32_t bi = state.last_played_block;
            const st_TZX_BLOCK *block = &file->blocks[bi];

            /* filtrovani podle vyberu bloku */
            if ( block_selection && !block_selection[bi] ) {
                printf ( "  [%3u] 0x%02X %-25s    SKIPPED\n",
                         bi, block->id, tmz_block_id_name ( block->id ) );
                cmt_stream_destroy ( stream );
                skipped_blocks++;
                continue;
            }

            /* prehrani bylo uspesne - pripojit do master vstreamu */
            if ( stream->stream_type == CMT_STREAM_TYPE_VSTREAM && stream->str.vstream ) {
                if ( vstream_append ( master, stream->str.vstream ) != EXIT_SUCCESS ) {
                    fprintf ( stderr, "  [%3u] 0x%02X %-25s - ERROR: append failed\n",
                              bi, block->id, tmz_block_id_name ( block->id ) );
                }
            }

            printf ( "  [%3u] 0x%02X %-25s -> %.3f s\n",
                     bi, block->id, tmz_block_id_name ( block->id ),
                     cmt_stream_get_length ( stream ) );

            cmt_stream_destroy ( stream );
            audio_blocks++;
        } else if ( player_err != TMZ_PLAYER_OK ) {
            /* chyba prehravani */
            uint32_t bi = state.last_played_block;
            const st_TZX_BLOCK *block = &file->blocks[bi];
            fprintf ( stderr, "  [%3u] 0x%02X %-25s - ERROR: %s\n",
                      bi, block->id, tmz_block_id_name ( block->id ),
                      tmz_player_error_string ( player_err ) );
            error_blocks++;
            if ( !block_selection || block_selection[bi] ) {
                if ( player_err == TMZ_PLAYER_ERROR_UNREADABLE ) unreadable_blocks++;
                else failed_selected++;
            }
        }
        else if ( tmz_player_state_stopped ( &state ) ) {
            /* Pause 0 / 0x2A: zastavení pásky má smysl pro emulátor, WAV pokračuje */
            uint32_t bi = state.last_played_block;
            printf ( "  [%3u] 0x%02X %-25s    STOP TAPE (WAV continues)\n",
                     bi, file->blocks[bi].id, tmz_block_id_name ( file->blocks[bi].id ) );
        }
        /* player_err == OK && stream == NULL: ridici/info blok */
    }

    printf ( "\nAudio blocks: %u", audio_blocks );
    if ( skipped_blocks > 0 ) printf ( ", Skipped: %u", skipped_blocks );
    if ( error_blocks > 0 ) printf ( ", Errors: %u", error_blocks );
    printf ( "\n" );

    if ( unreadable_blocks > 0 ) {
        fprintf ( stderr, "Error: %u block(s) not readable at %u Hz (see the messages above), WAV not saved\n",
                  unreadable_blocks, sample_rate );
        free ( block_selection );
        cmt_vstream_destroy ( master );
        tzx_free ( file );
        return EXIT_FAILURE;
    }

    if ( audio_blocks == 0 && !append_mode ) {
        fprintf ( stderr, "Error: no audio blocks to export\n" );
        free ( block_selection );
        cmt_vstream_destroy ( master );
        tzx_free ( file );
        return EXIT_FAILURE;
    }

    double total_length = cmt_vstream_get_length ( master );
    uint64_t total_samples = cmt_vstream_get_count_scans ( master );

    printf ( "Total  : %.3f s (%llu samples, %u bytes vstream data)\n",
             total_length, (unsigned long long) total_samples,
             cmt_vstream_get_size ( master ) );

    /* Přímý zápis do pracovního souboru nevyžaduje druhou kopii celého PCM. */
    CliOutput pending;
    st_HANDLER destination;
    st_DRIVER writer;
    generic_driver_file_init ( &writer );
    int result = EXIT_FAILURE;
    if ( cli_driver_begin ( &pending, &destination, &writer, input_file, output_file ) ) {
        st_CMT_BITSTREAM *bits = cmt_bitstream_new_from_vstream ( master, sample_rate );
        int written = bits && cmt_bitstream_create_wav ( &destination, bits ) == EXIT_SUCCESS;
        if ( bits ) cmt_bitstream_destroy ( bits );
        result = cli_output_finish ( &pending, written );
    }

    if ( result == EXIT_SUCCESS ) {
        printf ( "Saved  : %s\n", output_file );
    } else {
        fprintf ( stderr, "Error: failed to save WAV file '%s'\n", output_file );
    }

    /* vybraný selhaný blok (jiný než nečitelný, ten WAV neuloží výš): WAV bez něj, rc 1 */
    if ( failed_selected > 0 ) {
        fprintf ( stderr, "Error: %u block(s) failed to play (see above); the WAV does not contain them\n",
                  failed_selected );
        result = EXIT_FAILURE;
    }

    /* Uvolnění výběru a sloučeného záznamu. */
    free ( block_selection );
    cmt_vstream_destroy ( master );
    tzx_free ( file );

    return result;
}

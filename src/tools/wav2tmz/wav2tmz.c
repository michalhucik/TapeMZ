/**
 * @file   wav2tmz.c
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 2.14.0
 * @brief  Konverzni utilita WAV -> MZF/TMZ - dekodovani Sharp MZ kazetovych nahravek.
 *
 * Analyzuje WAV soubor obsahujici nahravku magnetofonove kazety
 * pocitacu Sharp MZ. Implicitne provadi pouze analyzu a vypis vysledku.
 * S volbou -o nebo --output-format extrahuje MZF soubory nebo TMZ archiv.
 *
 * Podporovane formaty: NORMAL, CPM-CMT, CPM-TAPE, MZ-80B, TURBO,
 * FASTIPL, BSD, FSK, SLOW, DIRECT.
 *
 * @par Pouziti:
 * @code
 *   wav2tmz input.wav [-o output] [volby]
 * @endcode
 *
 * @par Volby:
 * - -o &lt;soubor&gt;                : vystupni soubor (aktivuje ukladani, vychozi: input_N.mzf nebo input.tmz)
 * - --output-format <mzf|tmz> : format vystupu (aktivuje ukladani, vychozi: mzf)
 * - --append-tmz               : pridat bloky do existujiciho TMZ souboru
 * - --overwrite-mzf                : prepsat existujici vystupni soubory
 * - --schmitt                  : pouzit Schmitt trigger misto zero-crossing
 * - --tolerance &lt;N&gt;            : tolerance detekce leaderu (0.02-0.35, výchozí 0.20)
 * - --preprocess               : zapnout preprocessing (zpetna kompatibilita)
 * - --no-preprocess            : vypnout preprocessing (DC offset + HP filtr + normalizace)
 * - --histogram                : vypsat histogram delek pulzu
 * - --verbose (-v)             : podrobny vystup
 * - --channel <L|R>            : vyber kanalu ze sterea (vychozi: L)
 * - --invert                   : invertovat polaritu signalu
 * - --keep-unknown             : ulozit neidentifikovane bloky jako Direct Recording
 * - --raw-format &lt;direct&gt;      : format pro neidentifikovane bloky (vychozi: direct)
 * - --pass &lt;N&gt;                 : pocet pruchodu (vychozi: 1, zatim nepouzit)
 * - --pulse-mode &lt;mode&gt;        : rezim ukladani delek pulzu: approximate, exact (vychozi: approximate)
 * - --charset &lt;mode&gt;           : znakova sada: eu (vychozi), jp, utf8-eu, utf8-jp
 * - --recover                  : zapnout vsechny recovery mody
 * - --recover-bsd              : obnovit nekompletni BSD soubory (chybejici terminator, chybejici kusy)
 * - --recover-body             : ponechat neuplne telo (FM, TURBO, FASTIPL, CPM-TAPE, zbytek 00h)
 *                                a slozit telo FM ze dvou poskozenych kopii
 * - --recover-header           : ponechat hlavicku zaznamu FM bez tela (telo 00h)
 * - --version                  : zobrazit verzi programu
 * - --lib-versions             : zobrazit verze knihoven
 * - --help (-h)                : zobrazit napovedu
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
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
#include <math.h>

#include "libs/generic_driver/generic_driver.h"
#include "libs/wav/wav.h"
#include "libs/mzf/mzf.h"
#include "libs/mzf/mzf_tools.h"
#include "libs/endianity/endianity.h"
#include "libs/tmz/tmz.h"
#include "libs/tmz/tmz_blocks.h"
#include "libs/tmz/tmz_profile.h"
#include "libs/tzx/tzx.h"
#include "libs/cmtspeed/cmtspeed.h"
#include "libs/wav_analyzer/wav_analyzer.h"
#include "libs/wav_import/wav_import.h"


/** @brief Verze programu wav2tmz. */
#define WAV2TMZ_VERSION "2.14.0"


/** @brief Znakova sada pro zobrazeni nazvu souboru (nastaveno z --charset). */
static en_MZF_NAME_ENCODING name_encoding = MZF_NAME_ASCII_EU;


/** @brief Vystupni format programu. */
typedef enum en_OUTPUT_FORMAT {
    OUTPUT_FORMAT_MZF = 0,  /**< jednotlive MZF soubory (vychozi) */
    OUTPUT_FORMAT_TMZ,      /**< jeden TMZ archiv se vsemi bloky */
} en_OUTPUT_FORMAT;


/** @brief Rezim ukladani delek pulzu do TMZ bloku 0x41. */
typedef enum en_PULSE_MODE {
    PULSE_MODE_APPROXIMATE = 0, /**< tabulkovy rezim - kvantizace na en_CMTSPEED (vychozi) */
    PULSE_MODE_EXACT,           /**< custom rezim - presne delky pulzu z histogramu */
} en_PULSE_MODE;

/** @brief Aktualni rezim ukladani delek pulzu (nastaveno z --pulse-mode). */
static en_PULSE_MODE pulse_mode = PULSE_MODE_APPROXIMATE;

/**
 * @brief Vypise verze vsech pouzitych knihoven na stdout.
 */
static void print_lib_versions ( void ) {
    printf ( "Library versions:\n" );
    printf ( "  wav_analyzer   %s\n", wav_analyzer_version () );
    printf ( "  tmz            %s (TMZ format v%s)\n", tmz_version (), tmz_format_version () );
    printf ( "  tzx            %s (TZX format v%s)\n", tzx_version (), tzx_format_version () );
    printf ( "  mzf            %s\n", mzf_version () );
    printf ( "  wav            %s\n", wav_version () );
    printf ( "  cmtspeed       %s\n", cmtspeed_version () );
    printf ( "  generic_driver %s\n", generic_driver_version () );
    printf ( "  endianity      %s\n", endianity_version () );
}


/**
 * @brief Zobrazi napovedu programu.
 *
 * @param prog_name Nazev programu (argv[0]).
 */
static void print_usage ( const char *prog_name ) {
    fprintf ( stderr,
              "Usage: %s input.wav [-o output] [options]\n"
              "\n"
              "Analyze WAV file with Sharp MZ tape recordings.\n"
              "Without -o or --output-format, only analysis is performed (no files saved).\n"
              "\n"
              "Output options:\n"
              "  -o <file>                 Output file (enables saving, default: input_N.mzf or input.tmz)\n"
              "  --output-format <mzf|tmz> Output format (enables saving, default: mzf)\n"
              "  --append-tmz              Append blocks to existing TMZ file (without this, existing TMZ is error)\n"
              "  --overwrite-mzf               Overwrite existing output files (without this, existing MZF is error)\n"
              "\n"
              "Analysis options:\n"
              "  --schmitt                 Use Schmitt trigger instead of zero-crossing\n"
              "  --tolerance <N>           Leader detection tolerance (0.02-0.35, default 0.20)\n"
              "  --no-preprocess           Disable preprocessing (DC offset + HP filter + normalize)\n"
              "  --preprocess              Enable preprocessing (default, for backward compatibility)\n"
              "  --histogram               Print pulse histogram\n"
              "  --verbose                 Verbose output (real speed, approx speed, pulse set)\n"
              "  --channel <L|R>           Select stereo channel (default: L)\n"
              "  --invert                  Invert signal polarity\n"
              "  --keep-unknown            Save unidentified blocks as Direct Recording\n"
              "  --raw-format <direct>     Format for unidentified blocks (default: direct)\n"
              "  --pass <N>               Number of passes (default: 1, not yet used)\n"
              "  --pulse-mode <mode>      Pulse width mode: approximate, exact (default: approximate)\n"
              "  --charset <mode>            Character set: eu (default), jp, utf8-eu, utf8-jp\n"
              "\n"
              "Recovery options:\n"
              "  --recover                 Enable all partial data recovery\n"
              "  --recover-bsd             Recover incomplete BSD files (missing terminator or chunks)\n"
              "  --recover-body            Keep a body cut short on the tape (rest filled with 00h),\n"
              "                            merge an FM body from two damaged copies\n"
              "  --recover-header          Keep a valid header whose body is missing (body filled with 00h)\n"
              "\n"
              "  --version                 Show program version\n"
              "  --lib-versions            Show library versions\n"
              "  --help                    Show this help\n",
              prog_name );
}


/**
 * @brief Vygeneruje vystupni jmeno souboru z vstupniho.
 *
 * Nahradi priponu za _N.mzf kde N je index souboru.
 *
 * @param input_path Vstupni cesta k souboru.
 * @param index Index souboru (0-based).
 * @param[out] output Vystupni buffer pro cestu.
 * @param output_size Velikost vystupniho bufferu.
 */
static void generate_mzf_output_name ( const char *input_path, uint32_t index,
                                       char *output, size_t output_size ) {
    const char *dot = strrchr ( input_path, '.' );
    size_t base_len;

    if ( dot ) {
        base_len = ( size_t ) ( dot - input_path );
    } else {
        base_len = strlen ( input_path );
    }

    if ( base_len >= output_size - 10 ) {
        base_len = output_size - 10;
    }

    snprintf ( output, output_size, "%.*s_%u.mzf", ( int ) base_len, input_path, index + 1 );
}


/**
 * @brief Vygeneruje vystupni jmeno TMZ souboru z vstupniho WAV.
 *
 * Nahradi priponu .wav za .tmz.
 *
 * @param input_path Vstupni cesta k souboru.
 * @param[out] output Vystupni buffer pro cestu.
 * @param output_size Velikost vystupniho bufferu.
 */
static void generate_tmz_output_name ( const char *input_path,
                                       char *output, size_t output_size ) {
    const char *dot = strrchr ( input_path, '.' );
    size_t base_len;

    if ( dot ) {
        base_len = ( size_t ) ( dot - input_path );
    } else {
        base_len = strlen ( input_path );
    }

    if ( base_len >= output_size - 5 ) {
        base_len = output_size - 5;
    }

    snprintf ( output, output_size, "%.*s.tmz", ( int ) base_len, input_path );
}


/**
 * @brief Popíše obnovu souboru jednou větou (pro blok 0x30).
 *
 * @param fr Výsledek souboru. Nesmí být NULL.
 * @param[out] buf Buffer pro text.
 * @param n Velikost bufferu.
 * @return buf.
 */
static const char* recovery_describe ( const st_WAV_ANALYZER_FILE_RESULT *fr, char *buf, size_t n ) {
    if ( fr->recovery_status & WAV_RECOVERY_PARTIAL_BODY ) {
        snprintf ( buf, n, "partial body (%u of %u bytes read, rest filled with 00h)",
                   fr->recovered_bytes, fr->expected_bytes );
    } else if ( fr->recovery_status & WAV_RECOVERY_HEADER_ONLY ) {
        snprintf ( buf, n, "header only (body %u bytes filled with 00h)", fr->expected_bytes );
    } else if ( fr->recovery_status & WAV_RECOVERY_FSIZE_REPAIRED ) {
        snprintf ( buf, n, "fsize repaired from body length (%u bytes on tape)", fr->expected_bytes );
    } else if ( fr->recovery_status & WAV_RECOVERY_COPY_MERGED ) {
        snprintf ( buf, n, "body merged from two damaged copies (%u bytes from the second copy)", fr->merged_bytes );
    } else if ( fr->recovery_status & WAV_RECOVERY_BSD_GAPS ) {
        snprintf ( buf, n, "%u BSD chunks missing, filled with 00h", fr->bsd_gap_chunks );
    } else {
        snprintf ( buf, n, "%s", wav_recovery_status_string ( fr->recovery_status ) );
    }
    return buf;
}


/**
 * @brief Sestaví krátkou značku obnovy do souhrnu (" [RECOVERED: ...]").
 *
 * @param fr Výsledek souboru s recovery_status != 0. Nesmí být NULL.
 * @param[out] buf Buffer pro text.
 * @param n Velikost bufferu.
 */
static void recovery_tag ( const st_WAV_ANALYZER_FILE_RESULT *fr, char *buf, size_t n ) {
    if ( fr->recovery_status & WAV_RECOVERY_PARTIAL_BODY ) {
        snprintf ( buf, n, " [RECOVERED: partial body %u/%u]", fr->recovered_bytes, fr->expected_bytes );
    } else if ( fr->recovery_status & WAV_RECOVERY_HEADER_ONLY ) {
        snprintf ( buf, n, " [RECOVERED: header only]" );
    } else if ( fr->recovery_status & WAV_RECOVERY_FSIZE_REPAIRED ) {
        snprintf ( buf, n, " [RECOVERED: fsize repaired]" );
    } else if ( fr->recovery_status & WAV_RECOVERY_COPY_MERGED ) {
        snprintf ( buf, n, " [RECOVERED: copies merged]" );
    } else if ( fr->recovery_status & WAV_RECOVERY_BSD_GAPS ) {
        snprintf ( buf, n, " [RECOVERED: %u BSD chunks missing]", fr->bsd_gap_chunks );
    } else {
        snprintf ( buf, n, " [RECOVERED]" );
    }
}


/**
 * @brief Uloží MZF do samostatného souboru.
 * @param input_path Vypůjčená cesta vstupního záznamu, který nesmí být přepsán.
 *
 * @param mzf Vypůjčená data k uložení, nesmí být NULL.
 * @param output_path Cesta k výstupnímu souboru.
 * @pre Platné cesty a data po dobu volání. Stabilní cílový adresář.
 * @post Dokončený výstup nahrazuje cíl až po úspěšném zavření proudu.
 * @return EXIT_SUCCESS při úspěchu, EXIT_FAILURE při chybě převodu, zápisu či kolizi cest.
 */
static int save_mzf ( const st_MZF *mzf, const char *input_path, const char *output_path ) {
    st_HANDLER h;
    st_DRIVER d;

    generic_driver_file_init ( &d );

    CliOutput pending;
    if ( !cli_driver_begin ( &pending, &h, &d, input_path, output_path ) ) {
        fprintf ( stderr, "Error: cannot create output file '%s'\n", output_path );
        return EXIT_FAILURE;
    }

    en_MZF_ERROR err = mzf_save ( &h, mzf );

    if ( cli_output_finish ( &pending, err == MZF_OK ) != EXIT_SUCCESS && err == MZF_OK ) err = MZF_ERROR_IO;

    if ( err != MZF_OK ) {
        fprintf ( stderr, "Error: failed to save MZF: %s\n", mzf_error_string ( err ) );
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}


/**
 * @brief Vytvori text description retezec s metadaty o zdroji.
 *
 * Format: "Decoded from <filename> (WAV <sample_rate> Hz, <duration>s, <file_count> files)"
 *
 * @param input_path Cesta k vstupnimu WAV souboru.
 * @param result Vysledek analyzy.
 * @param[out] buf Vystupni buffer pro text.
 * @param buf_size Velikost bufferu.
 */
static void format_description_text ( const char *input_path,
                                      const st_WAV_ANALYZER_RESULT *result,
                                      char *buf, size_t buf_size ) {
    /* extrahujeme jen jmeno souboru z cesty */
    const char *filename = strrchr ( input_path, '/' );
    if ( !filename ) filename = strrchr ( input_path, '\\' );
    if ( filename ) filename++;
    else filename = input_path;

    snprintf ( buf, buf_size,
               "Decoded from %s (WAV %u Hz, %.1fs, %u file%s)",
               filename,
               result->sample_rate,
               result->wav_duration_sec,
               result->file_count,
               result->file_count == 1 ? "" : "s" );
}


/**
 * @brief Ulozi vsechny dekodovane soubory jako TMZ archiv.
 *
 * Chovani podle append_tmz:
 *   - append_tmz=0: pokud soubor existuje -> ERROR.
 *     Pokud neexistuje, vytvori novy TMZ.
 *   - append_tmz=1: pokud soubor existuje, nacte ho a prida bloky.
 *     Pokud neexistuje, vytvori novy TMZ s warningem.
 *
 * TMZ soubor obsahuje:
 * 1. Text Description (blok 0x30) s metadaty o zdrojovem WAV souboru
 * 2. Pro kazdy dekodovany soubor odpovidajici datovy blok (0x40/0x41/0x46)
 *
 * @param result Vysledek analyzy WAV souboru. Nesmi byt NULL.
 * @param input_path Cesta ke vstupnímu WAV pro metadata a ochranu zdroje.
 * @param output_path Cesta k výstupnímu TMZ souboru.
 * @param append_tmz 1 = pripojit k existujicimu souboru, 0 = chyba pokud existuje.
 * @pre Platné cesty a data po dobu volání. Stabilní cílový adresář.
 * @post Dokončený výstup nahrazuje cíl až po úspěšném zavření proudu.
 * @return EXIT_SUCCESS při úspěchu, EXIT_FAILURE při chybě převodu, zápisu či kolizi cest.
 */
static int save_tmz ( const st_WAV_ANALYZER_RESULT *result,
                      const char *input_path,
                      const char *output_path,
                      int append_tmz ) {

    /* kontrola existence a nacteni existujiciho TMZ souboru */
    st_TZX_FILE *tmz_file = NULL;
    uint32_t old_block_count = 0;

    {
        st_HANDLER exist_handler;
        st_DRIVER exist_driver;
        generic_driver_file_init ( &exist_driver );
        st_HANDLER *h_exist = generic_driver_open_file ( &exist_handler, &exist_driver,
                                                          ( char* ) output_path, FILE_DRIVER_OPMODE_RO );
        if ( h_exist ) {
            if ( !append_tmz ) {
                /* soubor existuje a append neni povoleny -> chyba */
                generic_driver_close ( h_exist );
                fprintf ( stderr, "Error: output file '%s' already exists (use --append-tmz to append)\n",
                          output_path );
                return EXIT_FAILURE;
            }

            en_TZX_ERROR load_err;
            tmz_file = tzx_load ( h_exist, &load_err );
            generic_driver_close ( h_exist );

            if ( !tmz_file ) {
                fprintf ( stderr, "Error: failed to load existing file '%s': %s\n",
                          output_path, tzx_error_string ( load_err ) );
                return EXIT_FAILURE;
            }
            old_block_count = tmz_file->block_count;
        } else if ( append_tmz ) {
            /* append pozadovan, ale soubor neexistuje - warning a vytvorime novy */
            fprintf ( stderr, "Warning: --append-tmz specified but '%s' does not exist, creating new file\n",
                      output_path );
        }
    }

    if ( !tmz_file ) {
        /* soubor neexistuje - vytvorit novy */
        tmz_file = ( st_TZX_FILE* ) calloc ( 1, sizeof ( st_TZX_FILE ) );
        if ( !tmz_file ) {
            fprintf ( stderr, "Error: memory allocation failed\n" );
            return EXIT_FAILURE;
        }
        tmz_header_init ( &tmz_file->header );
        tmz_file->is_tmz = true;
    }

    en_TZX_ERROR tzx_err;

    /* 1. Text Description blok (0x30) s metadaty */
    char desc_text[256];
    format_description_text ( input_path, result, desc_text, sizeof ( desc_text ) );

    st_TZX_BLOCK desc_block;
    tzx_err = tzx_block_create_text_description ( desc_text, &desc_block );

    if ( tzx_err == TZX_OK ) {
        tzx_err = tzx_file_append_block ( tmz_file, &desc_block );
        if ( tzx_err != TZX_OK ) {
            fprintf ( stderr, "Error: failed to add text description block: %s\n",
                      tzx_error_string ( tzx_err ) );
            if ( desc_block.data ) free ( desc_block.data );
            tzx_free ( tmz_file );
            return EXIT_FAILURE;
        }
        /* data ownership predano na tmz_file, desc_block je lokalni na zasobniku */
    }

    /*
     * 2. datove bloky a raw bloky chronologicky prokladane.
     *
     * Dekodovane soubory (files[]) a neidentifikovane useky (raw_blocks[])
     * se radi podle pozice ve WAV: files[].leader.start_index
     * a raw_blocks[].pulse_start. Vypisujeme v poradi na pasce.
     */
    uint32_t fi = 0;   /* index do files[] */
    uint32_t ri = 0;   /* index do raw_blocks[] */

    while ( fi < result->file_count || ri < result->raw_block_count ) {
        /* urcime pozici dalsiho souboru a dalsiho raw bloku */
        uint32_t file_pos = ( fi < result->file_count )
                            ? result->files[fi].leader.start_index
                            : UINT32_MAX;
        uint32_t raw_pos = ( ri < result->raw_block_count )
                           ? result->raw_blocks[ri].pulse_start
                           : UINT32_MAX;

        if ( raw_pos < file_pos ) {
            /* raw blok je drive - zapsat Direct Recording */
            const st_WAV_ANALYZER_RAW_BLOCK *rb = &result->raw_blocks[ri];
            ri++;

            if ( !rb->data || rb->data_size == 0 ) continue;

            uint16_t tstates = ( uint16_t ) ( TZX_DEFAULT_CPU_CLOCK / rb->sample_rate );
            st_TZX_BLOCK raw_block;
            en_TZX_ERROR raw_err = tzx_block_create_direct_recording (
                tstates, 0, rb->used_bits_last,
                rb->data, rb->data_size, &raw_block
            );

            if ( raw_err == TZX_OK ) {
                tzx_err = tzx_file_append_block ( tmz_file, &raw_block );
                if ( tzx_err != TZX_OK ) {
                    fprintf ( stderr, "Error: failed to append raw block: %s\n",
                              tzx_error_string ( tzx_err ) );
                    free ( raw_block.data );
                    tzx_free ( tmz_file );
                    return EXIT_FAILURE;
                }
            }
        } else {
            /* dekodovany soubor je drive (nebo stejne) - zapsat datovy blok */
            const st_WAV_ANALYZER_FILE_RESULT *file_result = &result->files[fi];
            fi++;

            if ( !file_result->mzf && !file_result->tap_data ) continue;

            /* recovery metadata jako Text Description (blok 0x30) */
            if ( file_result->recovery_status != WAV_RECOVERY_NONE ) {
                char recovery_desc[256];
                char recovery_text[128];
                snprintf ( recovery_desc, sizeof ( recovery_desc ),
                           "WARNING: Recovered - %s",
                           recovery_describe ( file_result, recovery_text, sizeof ( recovery_text ) ) );

                st_TZX_BLOCK rec_desc_block;
                en_TZX_ERROR rec_err = tzx_block_create_text_description (
                    recovery_desc, &rec_desc_block );
                if ( rec_err == TZX_OK ) {
                    tzx_err = tzx_file_append_block ( tmz_file, &rec_desc_block );
                    if ( tzx_err != TZX_OK ) {
                        if ( rec_desc_block.data ) free ( rec_desc_block.data );
                    }
                }
            }

            char message[WAV_IMPORT_MESSAGE_SIZE];
            st_TZX_BLOCK *block = wav_import_block ( file_result, result->sample_rate,
                                                      pulse_mode == PULSE_MODE_EXACT, message );
            if ( message[0] ) fputs ( message, stderr );
            if ( !block ) {
                fprintf ( stderr, "Error: failed to create TMZ block for file %u (%s)\n",
                          fi, wav_tape_format_name ( file_result->format ) );
                tzx_free ( tmz_file );
                return EXIT_FAILURE;
            }

            tzx_err = tzx_file_append_block ( tmz_file, block );
            if ( tzx_err != TZX_OK ) {
                fprintf ( stderr, "Error: failed to append block: %s\n",
                          tzx_error_string ( tzx_err ) );
                tmz_block_free ( block );
                tzx_free ( tmz_file );
                return EXIT_FAILURE;
            }

            free ( block );
        }
    }

    /* blok 0x46 (CPM-TAPE, BSD) vyžaduje formát v1.1; připojení k souboru v1.0 verzi zvýší (jako mzf2tmz) */
    for ( uint32_t bi = 0; bi < tmz_file->block_count; bi++ ) {
        if ( tmz_file->blocks[bi].id == TMZ_BLOCK_ID_MZ_FILE && tmz_file->header.ver_major == 1
             && tmz_file->header.ver_minor < 1 ) {
            tmz_file->header.ver_minor = 1;
        }
    }

    /* 4. zapis TMZ souboru na disk */
    st_HANDLER h;
    st_DRIVER d;
    generic_driver_file_init ( &d );

    CliOutput pending;
    st_HANDLER *h_out = cli_driver_begin ( &pending, &h, &d, input_path, output_path );
    if ( !h_out ) {
        fprintf ( stderr, "Error: cannot create output file '%s'\n", output_path );
        tzx_free ( tmz_file );
        return EXIT_FAILURE;
    }

    tzx_err = cli_tzx_finish ( &pending, tzx_save ( h_out, tmz_file ) );

    if ( tzx_err != TZX_OK ) {
        fprintf ( stderr, "Error: failed to write TMZ file: %s\n",
                  tzx_error_string ( tzx_err ) );
        tzx_free ( tmz_file );
        return EXIT_FAILURE;
    }

    /* vypis souhrnu */
    if ( old_block_count > 0 ) {
        fprintf ( stdout, "Appended to TMZ: %s (%u -> %u blocks)\n",
                  output_path, old_block_count, tmz_file->block_count );
    } else {
        fprintf ( stdout, "Saved TMZ: %s (%u block%s)\n",
                  output_path, tmz_file->block_count,
                  tmz_file->block_count == 1 ? "" : "s" );
    }

    for ( uint32_t i = 0; i < result->file_count; i++ ) {
        const st_WAV_ANALYZER_FILE_RESULT *fr = &result->files[i];

        if ( fr->tap_data && fr->tap_data_size > 0 ) {
            /* ZX Spectrum / SINCLAIR blok */
            if ( fr->format == WAV_TAPE_FORMAT_SINCLAIR ) {
                double ratio = fr->leader.avg_period_us / WAV_IMPORT_ZX_PILOT_US;
                fprintf ( stdout, "  [%u] SINCLAIR flag=0x%02X, %u bytes, speed=%.2fx (%.0f us), CRC: %s\n",
                          i + 1, fr->tap_data[0], fr->tap_data_size,
                          1.0 / ratio, fr->leader.avg_period_us,
                          fr->header_crc == WAV_CRC_OK ? "OK" : ( fr->header_crc == WAV_CRC_ERROR ? "ERROR" : "N/A" ) );
            } else {
                fprintf ( stdout, "  [%u] ZX SPECTRUM flag=0x%02X, %u bytes, CRC: %s\n",
                          i + 1, fr->tap_data[0], fr->tap_data_size,
                          fr->header_crc == WAV_CRC_OK ? "OK" : ( fr->header_crc == WAV_CRC_ERROR ? "ERROR" : "N/A" ) );
            }
        } else if ( fr->mzf ) {
            char fname[MZF_FNAME_UTF8_BUF_SIZE];
            mzf_tools_get_fname_ex ( &fr->mzf->header, fname, sizeof ( fname ), name_encoding );

            char recovered_tag[64] = "";
            if ( fr->recovery_status != WAV_RECOVERY_NONE ) {
                recovery_tag ( fr, recovered_tag, sizeof ( recovered_tag ) );
            }

            fprintf ( stdout, "  [%u] \"%s\" - %s, %u bytes, CRC: header=%s body=%s%s%s\n",
                      i + 1, fname,
                      wav_tape_format_name ( fr->format ),
                      fr->mzf->body_size,
                      fr->header_crc == WAV_CRC_OK ? "OK" : ( fr->header_crc == WAV_CRC_ERROR ? "ERROR" : "N/A" ),
                      fr->body_crc == WAV_CRC_OK ? "OK" : ( fr->body_crc == WAV_CRC_ERROR ? "ERROR" : "N/A" ),
                      fr->copy2_used ? " (Copy2)" : "",
                      recovered_tag );
        }
    }

    if ( result->raw_block_count > 0 ) {
        double total_raw_sec = 0.0;
        for ( uint32_t i = 0; i < result->raw_block_count; i++ ) {
            total_raw_sec += result->raw_blocks[i].duration_sec;
        }
        fprintf ( stdout, "  Raw blocks: %u (%.2f sec)\n", result->raw_block_count, total_raw_sec );
    }

    tzx_free ( tmz_file );
    return EXIT_SUCCESS;
}


/**
 * @brief Hlavni funkce - parsovani argumentu a spusteni analyzy.
 *
 * @param argc Pocet argumentu prikazove radky.
 * @param argv Pole argumentu prikazove radky.
 * @post Výstupy nezapisuje přes zdrojovou nahrávku. Každý zveřejňuje samostatně.
 * @return EXIT_SUCCESS při úspěchu, EXIT_FAILURE při chybě. V režimu MZF je
 *         chyba i to, že analyzer našel bloky, ale žádný nešlo uložit
 *         (bloky bez dat MZF, např. SINCLAIR).
 */
int main ( int argc, char *argv[] ) {
    if ( argc < 2 ) {
        print_usage ( argv[0] );
        return EXIT_FAILURE;
    }

    const char *input_path = NULL;
    const char *output_path = NULL;
    int show_histogram = 0;
    int output_requested = 0;   /**< 1 = ukladani pozadovano (-o nebo --output-format) */
    int append_tmz = 0;         /**< 1 = pripojit k existujicimu TMZ (--append-tmz) */
    int overwrite = 0;          /**< 1 = prepsat existujici vystupni soubory (--overwrite-mzf) */
    en_OUTPUT_FORMAT output_format = OUTPUT_FORMAT_MZF;

    st_WAV_ANALYZER_CONFIG config;
    wav_analyzer_config_default ( &config );

    /* parsovani argumentu */
    for ( int i = 1; i < argc; i++ ) {
        if ( strcmp ( argv[i], "--version" ) == 0 ) {
            printf ( "wav2tmz %s\n", WAV2TMZ_VERSION );
            return EXIT_SUCCESS;
        } else if ( strcmp ( argv[i], "--lib-versions" ) == 0 ) {
            print_lib_versions ();
            return EXIT_SUCCESS;
        } else if ( strcmp ( argv[i], "--help" ) == 0 || strcmp ( argv[i], "-h" ) == 0 ) {
            print_usage ( argv[0] );
            return EXIT_SUCCESS;
        } else if ( strcmp ( argv[i], "-o" ) == 0 ) {
            if ( i + 1 >= argc ) {
                fprintf ( stderr, "Error: -o requires an argument\n" );
                return EXIT_FAILURE;
            }
            output_path = argv[++i];
            output_requested = 1;
        } else if ( strcmp ( argv[i], "--output-format" ) == 0 ) {
            if ( i + 1 >= argc ) {
                fprintf ( stderr, "Error: --output-format requires mzf or tmz\n" );
                return EXIT_FAILURE;
            }
            i++;
            if ( strcmp ( argv[i], "tmz" ) == 0 || strcmp ( argv[i], "TMZ" ) == 0 ) {
                output_format = OUTPUT_FORMAT_TMZ;
                output_requested = 1;
            } else if ( strcmp ( argv[i], "mzf" ) == 0 || strcmp ( argv[i], "MZF" ) == 0 ) {
                output_format = OUTPUT_FORMAT_MZF;
                output_requested = 1;
            } else {
                fprintf ( stderr, "Error: unknown output format '%s' (use mzf or tmz)\n", argv[i] );
                return EXIT_FAILURE;
            }
        } else if ( strcmp ( argv[i], "--schmitt" ) == 0 ) {
            config.pulse_mode = WAV_PULSE_MODE_SCHMITT_TRIGGER;
        } else if ( strcmp ( argv[i], "--tolerance" ) == 0 ) {
            if ( i + 1 >= argc ) {
                fprintf ( stderr, "Error: --tolerance requires an argument\n" );
                return EXIT_FAILURE;
            }
            config.tolerance = atof ( argv[++i] );
            if ( config.tolerance < WAV_ANALYZER_MIN_TOLERANCE ||
                 config.tolerance > WAV_ANALYZER_MAX_TOLERANCE ) {
                fprintf ( stderr, "Error: tolerance must be %.2f-%.2f\n",
                          WAV_ANALYZER_MIN_TOLERANCE, WAV_ANALYZER_MAX_TOLERANCE );
                return EXIT_FAILURE;
            }
        } else if ( strcmp ( argv[i], "--preprocess" ) == 0 ) {
            /* zpetna kompatibilita - preprocessing je nyni ve vychozim stavu zapnuty */
            config.enable_dc_offset = 1;
            config.enable_highpass = 1;
            config.enable_normalize = 1;
        } else if ( strcmp ( argv[i], "--no-preprocess" ) == 0 ) {
            config.enable_dc_offset = 0;
            config.enable_highpass = 0;
            config.enable_normalize = 0;
        } else if ( strcmp ( argv[i], "--histogram" ) == 0 ) {
            show_histogram = 1;
        } else if ( strcmp ( argv[i], "--verbose" ) == 0 || strcmp ( argv[i], "-v" ) == 0 ) {
            config.verbose = 1;
        } else if ( strcmp ( argv[i], "--channel" ) == 0 ) {
            if ( i + 1 >= argc ) {
                fprintf ( stderr, "Error: --channel requires L or R\n" );
                return EXIT_FAILURE;
            }
            i++;
            if ( argv[i][0] == 'R' || argv[i][0] == 'r' ) {
                config.channel = WAV_CHANNEL_RIGHT;
            } else {
                config.channel = WAV_CHANNEL_LEFT;
            }
        } else if ( strcmp ( argv[i], "--invert" ) == 0 ) {
            config.polarity = WAV_SIGNAL_POLARITY_INVERTED;
        } else if ( strcmp ( argv[i], "--keep-unknown" ) == 0 ) {
            config.keep_unknown = 1;
        } else if ( strcmp ( argv[i], "--raw-format" ) == 0 ) {
            if ( i + 1 >= argc ) {
                fprintf ( stderr, "Error: --raw-format requires an argument\n" );
                return EXIT_FAILURE;
            }
            i++;
            if ( strcmp ( argv[i], "direct" ) == 0 || strcmp ( argv[i], "DIRECT" ) == 0 ) {
                config.raw_format = WAV_RAW_FORMAT_DIRECT;
            } else {
                fprintf ( stderr, "Error: unknown raw format '%s' (use: direct)\n", argv[i] );
                return EXIT_FAILURE;
            }
        } else if ( strcmp ( argv[i], "--pass" ) == 0 ) {
            if ( i + 1 >= argc ) {
                fprintf ( stderr, "Error: --pass requires a number\n" );
                return EXIT_FAILURE;
            }
            config.pass_count = atoi ( argv[++i] );
            if ( config.pass_count < 1 ) config.pass_count = 1;
        } else if ( strcmp ( argv[i], "--pulse-mode" ) == 0 ) {
            if ( i + 1 >= argc ) {
                fprintf ( stderr, "Error: --pulse-mode requires approximate or exact\n" );
                return EXIT_FAILURE;
            }
            i++;
            if ( strcmp ( argv[i], "approximate" ) == 0 ) {
                pulse_mode = PULSE_MODE_APPROXIMATE;
            } else if ( strcmp ( argv[i], "exact" ) == 0 ) {
                pulse_mode = PULSE_MODE_EXACT;
            } else {
                fprintf ( stderr, "Error: unknown pulse mode '%s' (use: approximate, exact)\n", argv[i] );
                return EXIT_FAILURE;
            }
        } else if ( strcmp ( argv[i], "--recover" ) == 0 ) {
            config.recover_bsd = 1;
            config.recover_body = 1;
            config.recover_header = 1;
        } else if ( strcmp ( argv[i], "--recover-bsd" ) == 0 ) {
            config.recover_bsd = 1;
        } else if ( strcmp ( argv[i], "--recover-body" ) == 0 ) {
            config.recover_body = 1;
        } else if ( strcmp ( argv[i], "--recover-header" ) == 0 ) {
            config.recover_header = 1;
        } else if ( strcmp ( argv[i], "--append-tmz" ) == 0 ) {
            append_tmz = 1;
        } else if ( strcmp ( argv[i], "--overwrite-mzf" ) == 0 ) {
            overwrite = 1;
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
        } else if ( argv[i][0] != '-' ) {
            if ( !input_path ) {
                input_path = argv[i];
            } else {
                fprintf ( stderr, "Error: unexpected argument '%s'\n", argv[i] );
                return EXIT_FAILURE;
            }
        } else {
            fprintf ( stderr, "Error: unknown option '%s'\n", argv[i] );
            return EXIT_FAILURE;
        }
    }

    if ( !input_path ) {
        fprintf ( stderr, "Error: no input file specified\n" );
        print_usage ( argv[0] );
        return EXIT_FAILURE;
    }

    /* otevreme WAV soubor */
    st_HANDLER h;
    st_DRIVER d;

    generic_driver_file_init ( &d );

    st_HANDLER *h_in = generic_driver_open_file ( &h, &d, ( char* ) input_path, FILE_DRIVER_OPMODE_RO );
    if ( !h_in ) {
        fprintf ( stderr, "Error: cannot open input file '%s'\n", input_path );
        return EXIT_FAILURE;
    }

    /* spustime analyzu */
    st_WAV_ANALYZER_RESULT result;
    en_WAV_ANALYZER_ERROR err = wav_analyzer_analyze ( h_in, &config, &result );

    generic_driver_close ( h_in );

    if ( err != WAV_ANALYZER_OK ) {
        fprintf ( stderr, "Error: analysis failed: %s\n", wav_analyzer_error_string ( err ) );
        wav_analyzer_result_destroy ( &result );
        return EXIT_FAILURE;
    }

    /* vypiseme shrnuti */
    wav_analyzer_print_summary ( &result, stdout, config.verbose );

    /* volitelny histogram */
    if ( show_histogram ) {
        fprintf ( stdout, "(Histogram is printed in verbose mode during analysis.)\n" );
        fprintf ( stdout, "Use --verbose to see pulse histograms.\n" );
    }

    /* bez -o / --output-format: pouze analyza, nic neukladame */
    if ( !output_requested ) {
        int has_files = ( result.file_count > 0 );
        wav_analyzer_result_destroy ( &result );
        return has_files ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    /* overime, ze byly dekodovany nejake soubory */
    if ( result.file_count == 0 ) {
        fprintf ( stderr, "No files decoded.\n" );
        wav_analyzer_result_destroy ( &result );
        return EXIT_FAILURE;
    }

    int exit_code;

    if ( output_format == OUTPUT_FORMAT_TMZ ) {
        /* TMZ vystup: jeden soubor se vsemi bloky */
        char out_name[512];

        if ( output_path ) {
            snprintf ( out_name, sizeof ( out_name ), "%s", output_path );
        } else {
            generate_tmz_output_name ( input_path, out_name, sizeof ( out_name ) );
        }

        exit_code = save_tmz ( &result, input_path, out_name, append_tmz );
    } else {
        /* MZF vystup: kazdy soubor zvlast */
        exit_code = EXIT_SUCCESS;
        uint32_t saved = 0;   /* uložené soubory MZF */

        for ( uint32_t i = 0; i < result.file_count; i++ ) {
            char out_name[512];

            if ( output_path && result.file_count == 1 ) {
                snprintf ( out_name, sizeof ( out_name ), "%s", output_path );
            } else if ( output_path ) {
                generate_mzf_output_name ( output_path, i, out_name, sizeof ( out_name ) );
            } else {
                generate_mzf_output_name ( input_path, i, out_name, sizeof ( out_name ) );
            }

            if ( result.files[i].format == WAV_TAPE_FORMAT_ZX_SPECTRUM ) {
                fprintf ( stderr, "Warning: skipping ZX Spectrum block #%u (not MZF format, use --output-format tmz)\n", i + 1 );
            } else if ( result.files[i].mzf ) {
                /* kontrola existence MZF souboru */
                FILE *test_fp = fopen ( out_name, "rb" );
                if ( test_fp ) {
                    fclose ( test_fp );
                    if ( !overwrite ) {
                        fprintf ( stderr, "Error: output file '%s' already exists (use --overwrite-mzf)\n", out_name );
                        exit_code = EXIT_FAILURE;
                        continue;
                    }
                    fprintf ( stderr, "Warning: overwriting existing file '%s'\n", out_name );
                }

                if ( save_mzf ( result.files[i].mzf, input_path, out_name ) == EXIT_SUCCESS ) {
                    saved++;
                    fprintf ( stdout, "Saved: %s (%s, %u bytes%s)\n",
                              out_name,
                              wav_tape_format_name ( result.files[i].format ),
                              result.files[i].mzf->body_size,
                              result.files[i].recovery_status != WAV_RECOVERY_NONE ? " [RECOVERED]" : "" );
                } else {
                    exit_code = EXIT_FAILURE;
                }
            } else {
                /* blok bez dat MZF (např. SINCLAIR): dřív se tiše zahodil */
                fprintf ( stderr, "Warning: skipping block #%u (%s, no MZF data; use --output-format tmz)\n",
                          i + 1, wav_tape_format_name ( result.files[i].format ) );
            }
        }

        /* analyzer něco našel, ale nic se neuložilo: neúspěch */
        if ( result.file_count > 0 && saved == 0 && exit_code == EXIT_SUCCESS ) {
            fprintf ( stderr, "Error: no MZF file saved (all blocks skipped)\n" );
            exit_code = EXIT_FAILURE;
        }
    }

    wav_analyzer_result_destroy ( &result );
    return exit_code;
}

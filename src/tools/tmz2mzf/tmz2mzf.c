/**
 * @file   tmz2mzf.c
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 1.5.0
 * @brief  Konverzni utility TMZ/TZX -> MZF.
 *
 * Nacte TMZ nebo TZX soubor, najde bloky obsahujici MZF data
 * (0x40 MZ Standard Data, 0x41 MZ Turbo Data) a extrahuje
 * z nich MZF soubory. Podporuje extrakci vsech bloku najednou
 * nebo vyber konkretniho bloku podle indexu.
 *
 * Ve vychozim rezimu odmitne prepsat existujici vystupni soubor.
 * Pro prepis je nutne pouzit --overwrite, pro pripojeni na konec
 * existujiciho souboru (multi-MZF/MZT) --append.
 *
 * @par Pouziti:
 * @code
 *   tmz2mzf input.tmz [volby]
 * @endcode
 *
 * @par Volby:
 * - --output &lt;soubor&gt;      : vystupni soubor (vychozi: odvozeno ze vstupu)
 * - --index &lt;N&gt;            : extrahovat jen blok na indexu N (0-based)
 * - --list                 : vypsat extrahovatelne bloky bez extrakce
 * - --overwrite            : povolit prepis existujiciho souboru
 * - --append               : pripojit na konec existujiciho souboru (multi-MZF)
 * - --mzt                  : všechny MZF do jednoho MZT (klasické, časování se ztratí; výchozí pro --output *.mzt)
 * - --mzt-unicmt           : MZT s hlavičkami CMTSPEED UniCMT, kde se mění rychlost (spec 10.3)
 * - --charset &lt;mode&gt;       : znakova sada: eu (vychozi), jp, utf8-eu, utf8-jp
 * - --version              : zobrazit verzi programu
 * - --lib-versions         : zobrazit verze knihoven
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
#include <stdbool.h>
#include <string.h>

#include "libs/tmz/tmz.h"
#include "libs/tzx/tzx.h"
#include "libs/tmz/tmz_blocks.h"
#include "libs/mzf/mzf.h"
#include "libs/mzf/mzf_tools.h"
#include "libs/tmz/tmz_mzt.h"

/** @brief Verze programu tmz2mzf (z @version v hlavicce souboru). */
#define TMZ2MZF_VERSION  "1.5.0"


/**
 * @brief Maximalni delka cesty k vystupnimu souboru.
 */
#define MAX_PATH_LENGTH  1024


/**
 * @brief Rezim zapisu vystupniho souboru.
 *
 * Urcuje chovani pri kolizi s existujicim souborem.
 */
typedef enum en_WRITE_MODE {
    WRITE_MODE_DEFAULT,     /**< odmitne prepsat existujici soubor */
    WRITE_MODE_OVERWRITE,   /**< prepise existujici soubor */
    WRITE_MODE_APPEND,      /**< pripoji na konec existujiciho souboru (multi-MZF) */
} en_WRITE_MODE;


/** @brief Znakova sada pro zobrazeni nazvu souboru (nastaveno z --charset). */
static en_MZF_NAME_ENCODING name_encoding = MZF_NAME_ASCII_EU;


/**
 * @brief Vrati textovy nazev typu MZF souboru.
 * @param ftype Hodnota MZF ftype pole.
 * @return Staticky retezec s nazvem typu.
 */
static const char* mzf_ftype_name ( uint8_t ftype ) {
    switch ( ftype ) {
        case 0x01: return "OBJ (machine code)";
        case 0x02: return "BTX (BASIC text)";
        case 0x03: return "BSD (BASIC data)";
        case 0x04: return "BRD (BASIC data, WOPEN#)";   /* zapisuje WOPEN# BASICu 1Z-016 */
        case 0x05: return "RB (read and branch)";
        default:   return "Unknown";
    }
}


/**
 * @brief Overi, zda blok obsahuje extrahovatelna MZF data.
 *
 * Extrahovatelne jsou bloky 0x40 (MZ Standard Data), 0x41 (MZ Turbo Data)
 * a 0x46 (MZ File, TMZ v1.1), ktere obsahuji kompletni MZF hlavicku a datove telo.
 *
 * @param block_id Identifikator bloku.
 * @return true pokud blok obsahuje MZF data, false jinak.
 */
static bool is_extractable ( uint8_t block_id ) {
    return block_id == TMZ_BLOCK_ID_MZ_STANDARD_DATA ||
           block_id == TMZ_BLOCK_ID_MZ_TURBO_DATA ||
           block_id == TMZ_BLOCK_ID_MZ_FILE;
}


/**
 * @brief Extrahuje bazovy nazev souboru z cesty (bez adresare a pripony).
 *
 * Z cesty "path/to/file.tmz" vrati "file". Vysledek se zapise do bufferu
 * o velikosti buf_size. Pokud cesta neobsahuje priponu, pouzije se cely
 * nazev souboru. Pokud cesta neobsahuje adresar, pouzije se cely vstup.
 *
 * @param path Vstupni cesta k souboru.
 * @param[out] buf Vystupni buffer pro bazovy nazev.
 * @param buf_size Velikost vystupniho bufferu.
 *
 * @pre path != NULL, buf != NULL, buf_size > 0.
 * @post buf obsahuje nulou ukonceny retezec s bazovym nazvem.
 */
static void extract_basename ( const char *path, char *buf, size_t buf_size ) {
    /* najit posledni oddelovac adresare */
    const char *name = path;
    const char *p;
    for ( p = path; *p; p++ ) {
        if ( *p == '/' || *p == '\\' ) name = p + 1;
    }
    /* kopirovat do bufferu */
    strncpy ( buf, name, buf_size - 1 );
    buf[buf_size - 1] = '\0';
    /* odriznout priponu */
    char *dot = strrchr ( buf, '.' );
    if ( dot && dot != buf ) {
        *dot = '\0';
    }
}


/**
 * @brief Zjisti, zda soubor na dane ceste existuje.
 *
 * Pouziva fopen("rb") pro platformne nezavisly test.
 *
 * @param path Cesta k souboru.
 * @return true pokud soubor existuje, false pokud ne.
 *
 * @pre path != NULL.
 */
static bool file_exists ( const char *path ) {
    FILE *f = fopen ( path, "rb" );
    if ( f ) {
        fclose ( f );
        return true;
    }
    return false;
}


/** @brief Jeden výstup MZF včetně všech připojovaných bloků.
 * Dokud je pending.stream nenulový, proud vlastní pending a odkazuje na něj
 * handler s ovladačem driver. Struktura se nesmí přemístit během zápisu.
 * Před prvním použitím musí být vynulovaná. */
typedef struct {
    CliOutput pending; /**< Výstup ve stabilním adresáři, vlastní pracovní soubor. */
    st_HANDLER handler; /**< Vypůjčený proud pro zápis hlavičky a těla. */
    st_DRIVER driver; /**< Souborový ovladač pro jediný výstup. */
    uint32_t offset; /**< Počet úspěšně připravených bajtů včetně původního obsahu. */
} MzfWriter;

/** @brief Přenese dosavadní obsah cíle do pracovního souboru před připojením.
 * @param writer Vypůjčený otevřený prázdný výstup s existujícím cílem.
 * @pre Stabilní původní soubor bez souběžných změn.
 * @post Posune offset o zkopírované bajty, při chybě musí volající výstup zrušit.
 * @return True po úplném přečtení i zavření, jinak false včetně přetečení pozice. */
static bool copy_prefix ( MzfWriter *writer ) {
    FILE *old = fopen ( writer->pending.target, "rb" );
    if ( !old ) return false;
    uint8_t bytes[32768];
    size_t n;
    bool ok = true;
    while ( ( n = fread ( bytes, 1, sizeof bytes, old ) ) != 0 ) {
        if ( n > UINT32_MAX - writer->offset || fwrite ( bytes, 1, n, writer->pending.stream ) != n ) {
            ok = false;
            break;
        }
        writer->offset += (uint32_t) n;
    }
    ok = ok && feof ( old ) && !ferror ( old );
    return fclose ( old ) == 0 && ok;
}


/**
 * @brief Vytvori kopii TMZ bloku pro bezpecne parsovani.
 *
 * Parse funkce (tmz_block_parse_mz_standard, tmz_block_parse_mz_turbo)
 * modifikuji data bloku (konverze endianity), takze pro opakovane cteni
 * je nutne pracovat s kopii.
 *
 * @param block Zdrojovy blok (nesmi byt NULL).
 * @param[out] copy Vystupni struktura kopie bloku.
 * @param[out] data_copy Alokovany buffer s kopii dat.
 * @return true pri uspechu, false pri chybe alokace.
 *
 * @pre block != NULL, copy != NULL, data_copy != NULL.
 * @post Pri uspechu data_copy ukazuje na novy buffer, ktery musi volajici uvolnit.
 */
static bool copy_block ( const st_TZX_BLOCK *block, st_TZX_BLOCK *copy, uint8_t **data_copy ) {
    *data_copy = malloc ( block->length );
    if ( !*data_copy ) return false;
    memcpy ( *data_copy, block->data, block->length );
    *copy = *block;
    copy->data = *data_copy;
    return true;
}


/**
 * @brief Připraví MZF z bloku v pracovním souboru, případně za původním obsahem.
 * @param writer Vypůjčený výstup pro jednu cestu, v režimu připojení společný pro celou skupinu.
 * @param input_file Cesta zdrojového kontejneru, který nesmí být cílem.
 * @param block Vypůjčený extrahovatelný blok.
 * @param block_index Index v kontejneru pro diagnostiku.
 * @param output_path Cesta k cíli, platná až do zveřejnění.
 * @param write_mode Přepis, připojení nebo ochrana existujícího cíle.
 * @pre Platné argumenty a stabilní cílový adresář bez souběžných změn.
 * @post Při úspěchu zvýší offset. Volající musí každý otevřený výstup dokončit
 * přes cli_output_finish(), při chybě bez zveřejnění.
 * @return EXIT_SUCCESS po zápisu, EXIT_FAILURE při kolizi, chybě dat či zápisu.
 */
static int extract_and_save ( MzfWriter *writer, const char *input_file,
                              const st_TZX_BLOCK *block, uint32_t block_index,
                              const char *output_path, en_WRITE_MODE write_mode ) {

    /* kopie bloku pro bezpecne parsovani */
    st_TZX_BLOCK copy;
    uint8_t *data_copy;
    if ( !copy_block ( block, &copy, &data_copy ) ) {
        fprintf ( stderr, "Error: memory allocation failed for block [%u]\n", block_index );
        return EXIT_FAILURE;
    }

    /* extrakce MZF */
    en_TZX_ERROR err;
    st_MZF *mzf = tmz_block_to_mzf ( &copy, &err );
    free ( data_copy );

    if ( !mzf ) {
        fprintf ( stderr, "Error: failed to extract MZF from block [%u]: %s\n",
                  block_index, tzx_error_string ( err ) );
        return EXIT_FAILURE;
    }

    if ( !writer->pending.stream ) {
        generic_driver_file_init ( &writer->driver );
        if ( !cli_driver_begin ( &writer->pending, &writer->handler, &writer->driver, input_file, output_path ) ) {
            fprintf ( stderr, "Error: cannot open output file '%s'\n", output_path );
            mzf_free ( mzf );
            return EXIT_FAILURE;
        }
        if ( writer->pending.exists && write_mode == WRITE_MODE_DEFAULT ) {
            fprintf ( stderr, "Error: output file '%s' already exists (use --overwrite or --append)\n", output_path );
            mzf_free ( mzf );
            return EXIT_FAILURE;
        }
        if ( writer->pending.exists && write_mode == WRITE_MODE_APPEND && !copy_prefix ( writer ) ) {
            fprintf ( stderr, "Error: cannot copy previous output '%s'\n", output_path );
            mzf_free ( mzf );
            return EXIT_FAILURE;
        }
    }
    st_HANDLER *h_out = &writer->handler;
    const uint32_t write_offset = writer->offset;
    if ( UINT32_MAX - write_offset < MZF_HEADER_SIZE + (uint32_t) mzf->body_size ) {
        fprintf ( stderr, "Error: output exceeds the MZF offset range\n" );
        mzf_free ( mzf );
        return EXIT_FAILURE;
    }

    /* délka těla musí sedět s fsize, jinak by se četlo mimo tělo nebo tělo useklo */
    if ( mzf->header.fsize != mzf->body_size ) {
        fprintf ( stderr, "Error: block [%u]: MZF header size %u differs from body size %u\n",
                  block_index, mzf->header.fsize, mzf->body_size );
        mzf_free ( mzf );
        return EXIT_FAILURE;
    }

    /* zapis hlavicky a tela na urceny offset */
    en_MZF_ERROR mzf_err = MZF_OK;

    if ( mzf_write_header_on_offset ( h_out, write_offset, &mzf->header ) != EXIT_SUCCESS ) {
        mzf_err = MZF_ERROR_IO;
    } else if ( mzf->body != NULL && mzf->header.fsize > 0 ) {
        if ( mzf_write_body_on_offset ( h_out, write_offset + MZF_HEADER_SIZE,
                                         mzf->body, mzf->header.fsize ) != EXIT_SUCCESS ) {
            mzf_err = MZF_ERROR_IO;
        }
    }


    if ( mzf_err != MZF_OK ) {
        fprintf ( stderr, "Error: failed to write MZF file '%s': %s\n",
                  output_path, mzf_error_string ( mzf_err ) );
        mzf_free ( mzf );
        return EXIT_FAILURE;
    }

    writer->offset += MZF_HEADER_SIZE + mzf->body_size;
    char fname[MZF_FNAME_UTF8_BUF_SIZE];
    mzf_tools_get_fname_ex ( &mzf->header, fname, sizeof ( fname ), name_encoding );

    printf ( "  Block [%u] -> %s%s\n", block_index, output_path,
             ( write_mode == WRITE_MODE_APPEND && write_offset > 0 ) ? " (append)" : "" );
    printf ( "    Filename : \"%s\"\n", fname );
    printf ( "    Type     : 0x%02X (%s)\n", mzf->header.ftype, mzf_ftype_name ( mzf->header.ftype ) );
    printf ( "    Size     : %u bytes\n", mzf->header.fsize );
    printf ( "    Load addr: 0x%04X\n", mzf->header.fstrt );
    printf ( "    Exec addr: 0x%04X\n", mzf->header.fexec );
    printf ( "    MZF file : %u bytes (offset 0x%04X)\n",
             (unsigned) ( MZF_HEADER_SIZE + mzf->header.fsize ), write_offset );

    mzf_free ( mzf );
    return EXIT_SUCCESS;
}


/**
 * @brief Vypise verze vsech pouzitych knihoven na stdout.
 */
static void print_lib_versions ( void ) {
    printf ( "Library versions:\n" );
    printf ( "  tmz            %s (TMZ format v%s)\n", tmz_version (), tmz_format_version () );
    printf ( "  tzx            %s (TZX format v%s)\n", tzx_version (), tzx_format_version () );
    printf ( "  mzf            %s\n", mzf_version () );
}


/**
 * @brief Vypise napovedu programu.
 * @param prog_name Nazev spusteneho programu (argv[0]).
 */
static void print_usage ( const char *prog_name ) {
    fprintf ( stderr, "Usage: %s <input.tmz|input.tzx> [options]\n\n", prog_name );
    fprintf ( stderr, "Extracts MZF files from TMZ/TZX tape archives.\n\n" );
    fprintf ( stderr, "Options:\n" );
    fprintf ( stderr, "  --output <file>       Output filename (default: derived from input)\n" );
    fprintf ( stderr, "  --index <N>           Extract only block at index N (0-based)\n" );
    fprintf ( stderr, "  --list                List extractable blocks without extracting\n" );
    fprintf ( stderr, "  --overwrite           Overwrite existing output file(s)\n" );
    fprintf ( stderr, "  --append              Append to existing output file (multi-MZF)\n" );
    fprintf ( stderr, "  --mzt                 Write all MZF files into one classic MZT (timing is lost)\n" );
    fprintf ( stderr, "                        Default when --output ends with .mzt\n" );
    fprintf ( stderr, "  --mzt-unicmt          Write MZT with UniCMT CMTSPEED headers where the speed changes\n" );
    fprintf ( stderr, "  --charset <mode>        Character set: eu (default), jp, utf8-eu, utf8-jp\n" );
    fprintf ( stderr, "  --version             Show program version\n" );
    fprintf ( stderr, "  --lib-versions        Show library versions\n" );
}


/**
 * @brief Zjistí, zda cesta končí danou příponou (bez ohledu na velikost písmen).
 * @param path Cesta. @param ext Přípona včetně tečky.
 * @return true při shodě.
 */
static bool has_extension ( const char *path, const char *ext ) {
    size_t n = strlen ( path ), e = strlen ( ext );
    if ( n < e ) return false;
    for ( size_t i = 0; i < e; i++ ) {
        char c = path[n - e + i];
        if ( c >= 'A' && c <= 'Z' ) c = ( char ) ( c - 'A' + 'a' );
        if ( c != ext[i] ) return false;
    }
    return true;
}


/**
 * @brief Vypíše varování exportu MZT (callback tmz_mzt_export).
 * @param user Nepoužito. @param block_index Index bloku. @param text Text varování.
 */
static void mzt_warn ( void *user, uint32_t block_index, const char *text ) {
    ( void ) user;
    fprintf ( stderr, "Warning: block [%u]: %s\n", block_index, text );
}


/**
 * @brief Zapíše bloky s MZF jako jeden soubor MZT (spec 10.3, tmz_mzt_export).
 * @pre Platné vypůjčené argumenty a stabilní adresář po dobu převodu.
 * @post Zdroj nelze přepsat. Výstup se zveřejní až po kontrole zápisu a zavření.
 *
 * @param file Načtený soubor.
 * @param input_file Vstupní cesta (pro odvození výstupu).
 * @param output_file Výstupní cesta, nebo NULL: pak jméno vstupu bez adresáře a přípony + ".mzt".
 * @param mode Klasické MZT nebo UniCMT.
 * @param write_mode Přepis existujícího souboru jen s WRITE_MODE_OVERWRITE.
 * @param conflict Zadáno --index nebo --list (s MZT nelze).
 * @return EXIT_SUCCESS, nebo EXIT_FAILURE (konflikt voleb, existující výstup,
 *         chyba exportu, chyba zápisu).
 */
static int export_mzt ( const st_TZX_FILE *file, const char *input_file, const char *output_file,
                        en_TMZ_MZT_MODE mode, en_WRITE_MODE write_mode, bool conflict ) {
    if ( conflict || write_mode == WRITE_MODE_APPEND ) {
        fprintf ( stderr, "Error: --mzt/--mzt-unicmt cannot be combined with --index, --list or --append\n" );
        return EXIT_FAILURE;
    }
    char path[1024];
    if ( output_file ) {
        snprintf ( path, sizeof ( path ), "%s", output_file );
    } else {
        char base[1000];
        extract_basename ( input_file, base, sizeof ( base ) );
        snprintf ( path, sizeof ( path ), "%s.mzt", base );
    }
    if ( file_exists ( path ) && write_mode != WRITE_MODE_OVERWRITE ) {
        fprintf ( stderr, "Error: output file '%s' already exists (use --overwrite)\n", path );
        return EXIT_FAILURE;
    }
    uint8_t *data = NULL;
    uint32_t size = 0;
    if ( tmz_mzt_export ( file, mode, &data, &size, mzt_warn, NULL ) != EXIT_SUCCESS ) {
        fprintf ( stderr, "Error: cannot write %s MZT (no MZF blocks, damaged block or UniCMT rule violated)\n",
                  mode == TMZ_MZT_UNICMT ? "UniCMT" : "classic" );
        return EXIT_FAILURE;
    }
    CliOutput pending;
    FILE *fp = cli_output_begin ( &pending, input_file, path );
    int ok = fp && ( !pending.exists || write_mode == WRITE_MODE_OVERWRITE ) &&
             size && fwrite ( data, 1, size, fp ) == size;
    if ( !fp || cli_output_finish ( &pending, ok ) != EXIT_SUCCESS ) {
        fprintf ( stderr, "Error: cannot write output file '%s'\n", path );
        free ( data );
        return EXIT_FAILURE;
    }
    st_TMZ_MZT m;
    uint32_t files = 0, headers = 0;
    if ( tmz_mzt_parse ( data, size, &m ) == EXIT_SUCCESS ) {
        files = m.count - m.cmtspeed_count;
        headers = m.cmtspeed_count;
        tmz_mzt_free ( &m );
    }
    printf ( "Written: %s (%s MZT, %u file(s), %u CMTSPEED header(s), %u bytes)\n", path,
             mode == TMZ_MZT_UNICMT ? "UniCMT" : "classic", files, headers, size );
    free ( data );
    return EXIT_SUCCESS;
}


/**
 * @brief Hlavni funkce - extrakce MZF z TMZ/TZX.
 *
 * Zpracuje argumenty prikazove radky, nacte TMZ/TZX soubor,
 * najde bloky s MZF daty a extrahuje je do souboru.
 *
 * Rezim --list pouze vypise prehled extrahovatelnych bloku.
 * Rezim --index extrahuje konkretni blok. Bez --index extrahuje vsechny.
 *
 * Ve vychozim rezimu odmitne prepsat existujici soubor.
 * --overwrite povoli prepis, --append pripoji na konec existujiciho souboru.
 *
 * V rezimu --append se vsechny bloky zapisuji do jednoho souboru
 * (multi-MZF/MZT format - zretezene MZF zaznamy).
 *
 * Vystupy se pojmenovavaji takto:
 * - Jeden blok s --output: pouzije se presny nazev.
 * - Jeden blok bez --output: odvozeno ze vstupu (input.tmz -> input.mzf).
 * - Vice bloku s --output: output_001.mzf, output_002.mzf, ...
 * - Vice bloku bez --output: input_001.mzf, input_002.mzf, ...
 * - --append: vsechny bloky do jednoho souboru (--output nebo odvozeno).
 *
 * @param argc Počet argumentů.
 * @param argv Pole argumentů vypůjčené od systému.
 * @pre Stabilní adresář a cesty po dobu převodu.
 * @post K původnímu obsahu připojí všechny vybrané bloky najednou. Při exportu
 * do více souborů zůstanou již dokončené výstupy zachované.
 * @return EXIT_SUCCESS při úspěchu, EXIT_FAILURE při chybě včetně zavření souboru.
 */
int main ( int argc, char *argv[] ) {

    if ( argc < 2 ) {
        print_usage ( argv[0] );
        return EXIT_FAILURE;
    }

    /* vychozi parametry */
    const char *input_file = NULL;
    const char *output_file = NULL;
    int selected_index = -1;   /* -1 = vsechny */
    bool list_only = false;
    en_WRITE_MODE write_mode = WRITE_MODE_DEFAULT;
    int mzt_mode = -1;   /* -1 = samostatné MZF, jinak en_TMZ_MZT_MODE */

    /* parsovani argumentu */
    int positional = 0;
    for ( int i = 1; i < argc; i++ ) {
        if ( strcmp ( argv[i], "--version" ) == 0 ) {
            printf ( "tmz2mzf %s\n", TMZ2MZF_VERSION );
            return EXIT_SUCCESS;
        } else if ( strcmp ( argv[i], "--lib-versions" ) == 0 ) {
            print_lib_versions ();
            return EXIT_SUCCESS;
        } else if ( strcmp ( argv[i], "--output" ) == 0 ) {
            if ( ++i >= argc ) {
                fprintf ( stderr, "Error: --output requires a value\n" );
                return EXIT_FAILURE;
            }
            output_file = argv[i];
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
        } else if ( strcmp ( argv[i], "--overwrite" ) == 0 ) {
            write_mode = WRITE_MODE_OVERWRITE;
        } else if ( strcmp ( argv[i], "--append" ) == 0 ) {
            write_mode = WRITE_MODE_APPEND;
        } else if ( strcmp ( argv[i], "--mzt" ) == 0 ) {
            mzt_mode = TMZ_MZT_CLASSIC;
        } else if ( strcmp ( argv[i], "--mzt-unicmt" ) == 0 ) {
            mzt_mode = TMZ_MZT_UNICMT;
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

    en_TZX_ERROR err;
    st_TZX_FILE *file = tzx_load ( h_in, &err );
    generic_driver_close ( h_in );

    if ( !file ) {
        fprintf ( stderr, "Error: %s\n", tzx_error_string ( err ) );
        return EXIT_FAILURE;
    }

    /* MZT (spec 10.3): jeden výstupní soubor z bloků s MZF */
    if ( output_file && strlen ( output_file ) >= MAX_PATH_LENGTH ) {
        fprintf ( stderr, "Error: output path too long\n" );
        tzx_free ( file );
        return EXIT_FAILURE;
    }
    if ( mzt_mode < 0 && output_file && has_extension ( output_file, ".mzt" ) ) mzt_mode = TMZ_MZT_CLASSIC;
    if ( mzt_mode >= 0 ) {
        int rc = export_mzt ( file, input_file, output_file, ( en_TMZ_MZT_MODE ) mzt_mode, write_mode,
                              selected_index >= 0 || list_only );
        tzx_free ( file );
        return rc;
    }

    /* spocitat extrahovatelne bloky */
    uint32_t extractable_count = 0;
    for ( uint32_t i = 0; i < file->block_count; i++ ) {
        if ( is_extractable ( file->blocks[i].id ) ) {
            extractable_count++;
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
        if ( !is_extractable ( file->blocks[selected_index].id ) ) {
            fprintf ( stderr, "Error: block [%d] is 0x%02X (%s), not an extractable MZF block\n",
                      selected_index, file->blocks[selected_index].id,
                      tmz_block_id_name ( file->blocks[selected_index].id ) );
            tzx_free ( file );
            return EXIT_FAILURE;
        }
    }

    /* rezim --list */
    if ( list_only ) {
        printf ( "=== %s ===\n\n", input_file );
        printf ( "File type: %s, Version: %u.%u, Blocks: %u\n\n",
                 file->is_tmz ? "TMZ" : "TZX",
                 file->header.ver_major, file->header.ver_minor,
                 file->block_count );

        if ( extractable_count == 0 ) {
            printf ( "No extractable MZF blocks found.\n" );
        } else {
            printf ( "Extractable blocks (%u):\n\n", extractable_count );
            for ( uint32_t i = 0; i < file->block_count; i++ ) {
                if ( !is_extractable ( file->blocks[i].id ) ) continue;

                /* kopie bloku pro bezpecne parsovani */
                st_TZX_BLOCK copy;
                uint8_t *data_copy;
                if ( !copy_block ( &file->blocks[i], &copy, &data_copy ) ) continue;

                /* parsovani pro ziskani MZF hlavicky */
                en_TZX_ERROR parse_err;
                const st_MZF_HEADER *hdr = NULL;
                uint16_t body_size = 0;
                st_MZF *mzf46 = NULL;   /* blok 0x46: MZF přes tmz_block_to_mzf */

                if ( copy.id == TMZ_BLOCK_ID_MZ_STANDARD_DATA ) {
                    uint8_t *body;
                    st_TMZ_MZ_STANDARD_DATA *d = tmz_block_parse_mz_standard ( &copy, &body, &parse_err );
                    if ( d ) {
                        hdr = &d->mzf_header;
                        body_size = d->body_size;
                    }
                } else if ( copy.id == TMZ_BLOCK_ID_MZ_TURBO_DATA ) {
                    uint8_t *body;
                    st_TMZ_MZ_TURBO_DATA *d = tmz_block_parse_mz_turbo ( &copy, &body, &parse_err );
                    if ( d ) {
                        hdr = &d->mzf_header;
                        body_size = d->body_size;
                    }
                } else if ( copy.id == TMZ_BLOCK_ID_MZ_FILE ) {
                    mzf46 = tmz_block_to_mzf ( &copy, &parse_err );
                    if ( mzf46 ) {
                        hdr = &mzf46->header;
                        body_size = ( uint16_t ) mzf46->body_size;
                    }
                }

                if ( hdr ) {
                    char fname[MZF_FNAME_UTF8_BUF_SIZE];
                    mzf_tools_get_fname_ex ( hdr, fname, sizeof ( fname ), name_encoding );

                    printf ( "  [%3u] 0x%02X %-22s  \"%s\"  type=0x%02X  size=%u  load=0x%04X  exec=0x%04X\n",
                             i, file->blocks[i].id,
                             tmz_block_id_name ( file->blocks[i].id ),
                             fname, hdr->ftype, body_size, hdr->fstrt, hdr->fexec );
                }

                if ( mzf46 ) mzf_free ( mzf46 );
                free ( data_copy );
            }
        }

        tzx_free ( file );
        return EXIT_SUCCESS;
    }

    /* extrakce */
    if ( extractable_count == 0 && selected_index < 0 ) {
        fprintf ( stderr, "Error: no extractable MZF blocks found in '%s'\n", input_file );
        tzx_free ( file );
        return EXIT_FAILURE;
    }

    /* bazovy nazev pro vystup */
    char basename[MAX_PATH_LENGTH / 2];
    if ( output_file ) {
        extract_basename ( output_file, basename, sizeof ( basename ) - 16 );
    } else {
        extract_basename ( input_file, basename, sizeof ( basename ) - 16 );
    }

    printf ( "Extracting from: %s\n", input_file );
    if ( write_mode == WRITE_MODE_APPEND ) {
        printf ( "Mode: append (multi-MZF)\n" );
    } else if ( write_mode == WRITE_MODE_OVERWRITE ) {
        printf ( "Mode: overwrite\n" );
    }
    printf ( "\n" );

    int result = EXIT_SUCCESS;

    /* pocet bloku k extrakci (pro rozhodnuti o cislovani) */
    uint32_t target_count = ( selected_index >= 0 ) ? 1 : extractable_count;

    /*
     * V append rezimu vsechny bloky jdou do jednoho souboru.
     * V ostatnich rezimech kazdy blok do samostatneho souboru (s cisly pri vice blocich).
     */
    bool single_output = ( write_mode == WRITE_MODE_APPEND ) ||
                          ( target_count == 1 );

    MzfWriter writer = { 0 };
    char output_path[MAX_PATH_LENGTH];
    uint32_t processed = 0;   /* zpracované bloky (i neúspěšné); číslování výstupních souborů jde podle nich */
    uint32_t failed = 0;   /* bloky, které nešlo extrahovat */
    for ( uint32_t i = 0; i < file->block_count; i++ ) {

        if ( selected_index >= 0 ) {
            /* extrakce konkretniho bloku */
            if ( (uint32_t) selected_index != i ) continue;
        } else {
            /* extrakce vsech extrahovatelnych bloku */
            if ( !is_extractable ( file->blocks[i].id ) ) continue;
        }

        /* sestavit vystupni cestu */
        if ( single_output ) {
            /* jediny soubor - pouzit presny nazev nebo odvozit ze vstupu */
            if ( output_file ) {
                strncpy ( output_path, output_file, sizeof ( output_path ) - 1 );
                output_path[sizeof ( output_path ) - 1] = '\0';
            } else {
                snprintf ( output_path, sizeof ( output_path ), "%s.mzf", basename );
            }
        } else {
            /* vice bloku do samostatnych souboru - pridavat cisla */
            snprintf ( output_path, sizeof ( output_path ), "%s_%03u.mzf",
                       basename, processed + 1 );
        }

        int ok = extract_and_save ( &writer, input_file, &file->blocks[i], i, output_path, write_mode ) == EXIT_SUCCESS;
        processed++;
        if ( write_mode != WRITE_MODE_APPEND && writer.pending.stream ) {
            if ( cli_output_finish ( &writer.pending, ok ) != EXIT_SUCCESS && ok ) {
                fprintf ( stderr, "Error: cannot finish '%s'\n", output_path );
                ok = 0;
            }
            writer.offset = 0;
        }
        if ( !ok ) {
            result = EXIT_FAILURE;
            failed++;
            if ( write_mode == WRITE_MODE_APPEND ) break;
        }
        if ( selected_index >= 0 ) break;
    }
    if ( writer.pending.stream && cli_output_finish ( &writer.pending, !failed ) != EXIT_SUCCESS ) {
        fprintf ( stderr, "Error: append cancelled for '%s'\n", output_path );
        result = EXIT_FAILURE;
        failed = processed;
    }

    if ( failed ) printf ( "\nExtracted %u MZF file(s), %u failed.\n", processed - failed, failed );
    else printf ( "\nExtracted %u MZF file(s).\n", processed );

    tzx_free ( file );
    return result;
}

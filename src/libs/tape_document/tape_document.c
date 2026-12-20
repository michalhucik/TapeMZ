/**
 * @file tape_document.c
 * @brief Indexace pásek nad vypůjčeným zdrojem bez kopírování těl.
 */
#include "tape_document.h"
#include "libs/mzf/mzf_tools.h"
#include "libs/tmz/tmz_blocks.h"
#include "libs/tmz/tmz_mzfile.h"
#include "libs/tmz/tmz_mzt.h"
#include "libs/tmz/tmz_tlv.h"
#include "libs/wav/wav.h"
#include <stddef.h>
#include <string.h>

/** @brief Horní mez počtu položek chrání paměť před dlouhou řadou prázdných bloků. */
#define MAX_ENTRIES 262144u

int tape_document_issue ( const TapeDocument *doc, const uint8_t *data, uint32_t size,
                          uint32_t index, TapeIssue *issue ) {
    if ( !doc || !data || !issue || index >= doc->count ) return 0;
    const TapeEntry *e = doc->entries + index;
    if ( e->status == TAPE_OK || !e->size || e->offset >= size || e->size > size - e->offset ) return 0;
    TapeIssue result = { index, e->status, TAPE_ISSUE_ENTRY, e->offset, e->size, 0, 0 };
    if ( e->status == TAPE_XOR && doc->format == TAPE_TAP && e->size >= 4 ) {
        result.kind = TAPE_ISSUE_CHECKSUM;
        result.offset += 2;
        result.size -= 2;
    } else if ( e->header && ( e->status == TAPE_SIZE || e->status == TAPE_SHORT ||
                               e->status == TAPE_END_ADDRESS ) ) {
        result.kind = e->status == TAPE_END_ADDRESS ? TAPE_ISSUE_ADDRESS : TAPE_ISSUE_LENGTH;
        result.offset = ( uint32_t ) ( e->header - data ) + 18;
        result.size = 2;
        result.expected = tmz_rd16 ( e->header + 18 );
        result.actual = e->body_size;
    } else if ( e->status == TAPE_SHORT ) {
        uint32_t header = 0;
        if ( doc->format == TAPE_MZF ) header = TMZ_MZT_HEADER_SIZE;
        else if ( doc->format == TAPE_TAP ) header = 2;
        else if ( doc->format == TAPE_TZX || doc->format == TAPE_TMZ ) {
            if ( !e->offset ) header = 10;
            else if ( ( doc->format == TAPE_TZX && e->id == 0x40 ) ||
                      ( doc->format == TAPE_TMZ && tmz_block_is_mz_extension ( e->id ) ) ) header = 5;
        }
        if ( header && e->size < header ) {
            result.kind = TAPE_ISSUE_HEADER;
            result.expected = header;
            result.actual = e->size;
        } else if ( header == 2 || header == 5 ) {
            result.kind = TAPE_ISSUE_LENGTH;
            result.size = header == 2 ? 2 : doc->format == TAPE_TZX ? 3 : 4;
            result.offset += header - result.size;
            result.actual = e->size - header;
            for ( uint32_t i = 0; i < result.size; ++i )
                result.expected |= ( uint32_t ) data[result.offset + i] << ( 8 * i );
        }
    }
    *issue = result;
    return 1;
}

void tape_document_free ( TapeDocument *doc ) {
    if ( doc ) free ( doc->entries );
    free ( doc );
}

void tape_entry_name ( const TapeEntry *entry, int jp, char name[69] ) {
    st_MZF_HEADER header;
    name[0] = 0;
    if ( !entry->header ) return;
    memcpy ( &header, entry->header, sizeof header );
    mzf_tools_get_fname_ex ( &header, name, 69, jp ? MZF_NAME_UTF8_JP : MZF_NAME_UTF8_EU );
}

const char *tape_block_name ( uint8_t id ) {
    return tmz_block_id_name ( id );
}

/** @brief Označí statický anglický název pro extrakci gettext bez závislosti na překladu.
 * @param text Řetězcový literál, ve výrazu použit jednou bez vedlejších účinků. */
#define N_(text) text

const char *tape_format_block_name ( TapeFormat format, uint8_t id ) {
    if ( format == TAPE_TZX ) return id == 0x40 ? N_("Snapshot (legacy)") : tzx_block_id_name ( id );
    return tape_block_name ( id );
}
#undef N_

uint32_t tape_entry_mzf ( const TapeEntry *entry, uint8_t *out, uint32_t capacity ) {
    if ( !entry || !entry->header || entry->speed || entry->chunks || entry->status != TAPE_OK ||
         entry->body_size != tmz_rd16 ( entry->header + 18 ) ) return 0;
    uint32_t size = TMZ_MZT_HEADER_SIZE + entry->body_size;
    if ( !out ) return size;
    if ( capacity < size ) return 0;
    memcpy ( out, entry->header, TMZ_MZT_HEADER_SIZE );
    if ( entry->body_size ) memcpy ( out + TMZ_MZT_HEADER_SIZE, entry->body, entry->body_size );
    return size;
}

/**
 * @brief Určí hranici souboru v MZT a účinnou rychlost podle UniCMT.
 * @param e Nová nulovaná položka s platným offsetem, po návratu vyplněná.
 * @param p Vypůjčené bajty od začátku položky.
 * @param left Počet dostupných bajtů, alespoň jeden.
 * @param[in,out] current Pulzy pro následující soubory.
 * @post Neúplný konec spotřebuje celý zbytek a dostane diagnostiku.
 * @note U kratšího strojového programu na začátku zdroje testuje rovnost
 * pole délky s poslední adresou dostupných dat. Shoda ponechá hlavičku beze změny
 * a je pouze diagnostikou, neopravňuje k automatické extrakci.
 */
static void read_mzf ( TapeEntry *e, const uint8_t *p, uint32_t left, uint16_t current[4] ) {
    e->size = left;
    if ( left < TMZ_MZT_HEADER_SIZE ) {
        e->status = e->offset ? TAPE_TAIL : TAPE_SHORT;
        return;
    }
    e->header = p;
    e->id = p[0];
    e->speed = tmz_mzt_is_cmtspeed ( p, e->pulses );
    if ( !e->speed ) memcpy ( e->pulses, current, sizeof e->pulses );
    else if ( e->offset ) memcpy ( current, e->pulses, sizeof e->pulses );
    e->body = p + TMZ_MZT_HEADER_SIZE;
    e->body_size = tmz_rd16 ( p + 18 );
    if ( e->body_size > left - TMZ_MZT_HEADER_SIZE ) {
        e->body_size = left - TMZ_MZT_HEADER_SIZE;
        e->status = TAPE_SHORT;
        /* Nezaměnit délku a koncovou adresu u vícesouborového MZT ani při přetečení. */
        if ( !e->offset && !e->speed && e->id == 1 && e->body_size &&
             ( uint32_t ) tmz_rd16 ( p + 20 ) + e->body_size - 1 == tmz_rd16 ( p + 18 ) )
            e->status = TAPE_END_ADDRESS;
    }
    e->size = TMZ_MZT_HEADER_SIZE + e->body_size;
}

/**
 * @brief Určí hranici ZX TAP a ověří XOR včetně příznaku i kontrolního bajtu.
 * @param e Nová nulovaná položka, po návratu vyplněná.
 * @param p Vypůjčený začátek bloku s délkou.
 * @param left Počet dostupných bajtů, alespoň jeden.
 * @post Chyba je ve status, neúplný blok zabere zbytek zdroje.
 */
static void read_tap ( TapeEntry *e, const uint8_t *p, uint32_t left ) {
    if ( left < 2 || tmz_rd16 ( p ) > left - 2 ) {
        e->size = left;
        e->status = TAPE_SHORT;
        return;
    }
    e->size = 2u + tmz_rd16 ( p );
    if ( e->size < 4 ) {
        e->status = TAPE_INVALID;
        return;
    }
    e->id = p[2];
    uint8_t sum = 0;
    for ( uint32_t i = 2; i < e->size; ++i ) sum ^= p[i];
    if ( sum ) e->status = TAPE_XOR;
}

/**
 * @brief Získá rozsahy MZF a počet kusů BSD bez převodu endianity ve zdroji.
 * @param e Položka s ověřeným rozsahem včetně ID a délkového pole.
 * @param p Vypůjčený začátek bloku včetně ID.
 * @post Poškozený obsah označí v položce. Parser 46h pouze čte data.
 */
static void inspect_block ( TapeEntry *e, const uint8_t *p ) {
    if ( e->id == TMZ_BLOCK_ID_MZ_FILE ) {
        st_TZX_BLOCK b = { e->id, e->size - 1, ( uint8_t * ) ( p + 1 ) };
        st_TMZ_MZFILE mf;
        if ( tmz_mzfile_parse ( &b, &mf ) != TZX_OK ) {
            e->status = TAPE_INVALID;
            return;
        }
        e->header = mf.header;
        e->body = mf.body;
        e->body_size = mf.body_size;
        e->parts = mf.part_count;
        for ( unsigned k = 0; k < mf.part_count; ++k ) {
            if ( mf.parts[k].role != TMZ_PART_ROLE_BSD_CHUNK ) continue;
            uint32_t size = 0;
            if ( !tmz_mzfile_part_data ( &mf, &mf.parts[k], &size, NULL ) || size != TMZ_BASIC_CHUNK_SIZE )
                e->status = TAPE_INVALID;
            ++e->chunks;
        }
        memcpy ( e->profile, mf.profile_id, sizeof mf.profile_id );
        tmz_mzfile_free ( &mf );
    } else if ( e->id == TMZ_BLOCK_ID_MZ_BASIC_DATA ) {
        size_t fixed = 5 + sizeof ( st_TMZ_MZ_BASIC_DATA );
        if ( fixed > e->size ) {
            e->status = TAPE_INVALID;
            return;
        }
        e->header = p + 5 + offsetof ( st_TMZ_MZ_BASIC_DATA, mzf_header );
        e->chunks = tmz_rd16 ( p + 5 + offsetof ( st_TMZ_MZ_BASIC_DATA, chunk_count ) );
        if ( !e->chunks || ( size_t ) e->chunks * TMZ_BASIC_CHUNK_SIZE > e->size - fixed )
            e->status = TAPE_INVALID;
    } else if ( e->id == TMZ_BLOCK_ID_MZ_STANDARD_DATA || e->id == TMZ_BLOCK_ID_MZ_TURBO_DATA ) {
        int standard = e->id == TMZ_BLOCK_ID_MZ_STANDARD_DATA;
        size_t fixed = 5 + ( standard ? sizeof ( st_TMZ_MZ_STANDARD_DATA ) : sizeof ( st_TMZ_MZ_TURBO_DATA ) );
        if ( fixed > e->size ) {
            e->status = TAPE_INVALID;
            return;
        }
        e->header = p + 5 + ( standard ? offsetof ( st_TMZ_MZ_STANDARD_DATA, mzf_header )
                                       : offsetof ( st_TMZ_MZ_TURBO_DATA, mzf_header ) );
        e->body = p + fixed;
        e->body_size = e->size - fixed;
        if ( tmz_rd16 ( p + fixed - 2 ) != e->body_size ) e->status = TAPE_INVALID;
    }
    if ( e->header && !e->chunks && e->status == TAPE_OK && tmz_rd16 ( e->header + 18 ) != e->body_size )
        e->status = TAPE_SIZE;
}

TapeDocument *tape_document_open ( const uint8_t *data, uint32_t size, TapeFormat hint ) {
    return tape_document_scan ( data, size, hint, NULL, NULL );
}

TapeDocument *tape_document_scan ( const uint8_t *data, uint32_t size, TapeFormat hint,
                                   TapeScanProgress progress, void *context ) {
    if ( !data || !size ) return NULL;
    TapeDocument *doc = calloc ( 1, sizeof *doc );
    if ( !doc ) return NULL;
    uint32_t pos = 0, capacity = 0;
    uint16_t current[4] = TMZ_MZT_CMTSPEED_PULSES_1X;
    st_HANDLER h;
    st_DRIVER driver;
    doc->format = hint == TAPE_MZF || hint == TAPE_TAP ? hint : TAPE_RAW;
    if ( size >= 12 && !memcmp ( data, "RIFF", 4 ) && !memcmp ( data + 8, "WAVE", 4 ) ) {
        doc->format = TAPE_WAV;
    } else if ( size >= 8 && ( !memcmp ( data, "TapeMZ!\x1a", 8 ) || !memcmp ( data, "ZXTape!\x1a", 8 ) ) ) {
        doc->format = data[0] == 'T' ? TAPE_TMZ : TAPE_TZX;
        if ( size >= 10 ) pos = 10;
    }
    if ( doc->format == TAPE_TZX || doc->format == TAPE_TMZ || doc->format == TAPE_WAV ) {
        /* Vypůjčený buffer nesmí převzít zavírací callback paměťového driveru. */
        generic_driver_register_handler ( &h, HANDLER_TYPE_MEMORY );
        h.driver = generic_driver_memory_init ( &driver );
        h.spec.memspec.ptr = ( uint8_t * ) data;
        h.spec.memspec.open_size = h.spec.memspec.size = size;
        h.status = HANDLER_STATUS_READY | HANDLER_STATUS_READ_ONLY;
    }
    while ( pos < size ) {
        if ( progress && progress ( context, pos ) ) goto fail;
        if ( capacity == doc->count ) {
            if ( capacity >= MAX_ENTRIES ) goto fail;
            capacity = capacity ? 2 * capacity : 16;
            TapeEntry *entries = realloc ( doc->entries, capacity * sizeof *entries );
            if ( !entries ) goto fail;
            doc->entries = entries;
        }
        TapeEntry *e = &doc->entries[doc->count++];
        *e = ( TapeEntry ) { .offset = pos, .size = size - pos };
        const uint8_t *p = data + pos;
        switch ( doc->format ) {
            case TAPE_MZF: read_mzf ( e, p, size - pos, current ); break;
            case TAPE_TAP: read_tap ( e, p, size - pos ); break;
            case TAPE_RAW: e->status = TAPE_UNPARSED; break;
            case TAPE_WAV: {
                en_WAV_ERROR err;
                st_WAV_SIMPLE_HEADER *wav = wav_simple_header_new_from_handler ( &h, &err );
                if ( !wav ) { e->status = TAPE_INVALID; break; }
                doc->rate = wav->sample_rate;
                doc->channels = wav->channels;
                doc->bits = wav->bits_per_sample;
                doc->frames = wav->blocks;
                if ( wav->real_data_offset > size || wav->data_size > size - wav->real_data_offset )
                    e->status = TAPE_SHORT;
                else if ( !doc->rate || !doc->channels || !doc->frames ||
                          wav->block_size != doc->channels * ( doc->bits / 8u ) ||
                          wav->data_size % wav->block_size != 0 )
                    e->status = TAPE_INVALID;
                else {
                    e->body = data + wav->real_data_offset;
                    e->body_size = wav->data_size;
                }
                wav_simple_header_destroy ( wav );
                break;
            }
            default:
                e->id = *p;
                if ( !pos ) e->status = TAPE_SHORT;
                else if ( doc->format == TAPE_TZX && e->id == 0x40 ) {
                    /* Historický Snapshot má typ a 24bitovou délku místo délky DWORD. */
                    if ( e->size < 5 ) e->status = TAPE_SHORT;
                    else {
                        uint32_t n = tmz_rd16 ( p + 2 ) | ( ( uint32_t ) p[4] << 16 );
                        if ( n > e->size - 5 ) e->status = TAPE_SHORT;
                        else {
                            e->size = n + 5;
                            if ( p[1] > 1 || !n ) e->status = TAPE_INVALID;
                        }
                    }
                } else if ( tzx_block_span ( &h, pos, size, &e->size ) != TZX_OK )
                    e->status = TAPE_SHORT;
                else if ( doc->format == TAPE_TMZ ) inspect_block ( e, p );
                else if ( tmz_block_is_mz_extension ( e->id ) ) e->status = TAPE_UNPARSED;
                break;
        }
        pos += e->size;
    }
    return doc;
fail:
    tape_document_free ( doc );
    return NULL;
}

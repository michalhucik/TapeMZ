/**
 * @file wav_import.c
 * @brief Sdílená volba formátu a sestavení jednoho bloku pro wav2tmz a GUI.
 * @copyright Copyright (C) 2026 Michal Hucik. GNU GPL verze 3 nebo novější.
 */
#include "wav_import.h"
#include "libs/tmz/tmz_profile.h"
#include "libs/endianity/endianity.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/** @brief Pauza v ms za dekódovaným záznamem bez údaje o skutečné mezeře. */
#define DEFAULT_PAUSE_MS 1000
/** @brief Počet datových bajtů jednoho kusu BSD. */
#define BSD_CHUNK_DATA_SIZE 256
/** @brief Počet bajtů kusu BSD včetně dvoubajtového ID. */
#define BSD_CHUNK_SIZE 258

/**
 * @brief Zjistí, zda se má do bloku zapsat checksum jiný než vypočtený.
 *
 * Platí pro záznam s chybou CRC a pro obnovený soubor, jehož tělo je doplněné nulami:
 * přehrání TMZ se pak chová jako poškozená páska a ROM ohlásí chybu.
 *
 * @param fr Výsledek souboru. Nesmí být NULL.
 * @return 1 = aspoň jedna část má poškozený checksum, 0 = ne.
 */
static int has_damaged_checksum ( const st_WAV_ANALYZER_FILE_RESULT *fr ) {
    return fr->header_crc_stored_valid || fr->body_crc_stored_valid
           || ( fr->recovery_status & ( WAV_RECOVERY_PARTIAL_BODY | WAV_RECOVERY_HEADER_ONLY ) );
}


/**
 * @brief Nastaví v argumentech profilu bajty checksumu poškozených částí.
 *
 * Checksum přečtený z pásky se zapíše beze změny. U neúplného těla checksum na
 * pásce není: zapíše se počet jedniček v těle zvýšený o 1, tedy záměrně neplatná hodnota.
 *
 * @param fr Výsledek souboru. Nesmí být NULL.
 * @param[in,out] a Argumenty profilu; ukazatele míří do ck_h a ck_b.
 * @param[out] ck_h Buffer 2 B pro hlavičku, musí žít do volání tmz_profile_build_block().
 * @param[out] ck_b Buffer 2 B pro tělo, totéž.
 */
static void set_tape_checksums ( const st_WAV_ANALYZER_FILE_RESULT *fr, st_TMZ_PROFILE_ARGS *a, uint8_t *ck_h, uint8_t *ck_b ) {
    if ( fr->header_crc_stored_valid ) {
        ck_h[0] = ( uint8_t ) ( fr->header_crc_stored >> 8 );
        ck_h[1] = ( uint8_t ) fr->header_crc_stored;
        a->ck_header = ck_h;
    }
    uint16_t body_ck = fr->body_crc_stored;
    if ( !fr->body_crc_stored_valid ) {
        if ( !( fr->recovery_status & ( WAV_RECOVERY_PARTIAL_BODY | WAV_RECOVERY_HEADER_ONLY ) ) || !fr->mzf ) return;
        body_ck = 1;
        for ( uint32_t i = 0; i < fr->mzf->body_size; i++ ) {
            for ( uint8_t v = fr->mzf->body[i]; v; v &= ( uint8_t ) ( v - 1 ) ) body_ck++;
        }
    }
    ck_b[0] = ( uint8_t ) ( body_ck >> 8 );
    ck_b[1] = ( uint8_t ) body_ck;
    a->ck_body = ck_b;
}


/**
 * @brief Blok 0x46 ROM-800-NOMINAL pro poškozený záznam NORMAL 1:1.
 *
 * @param fr Výsledek souboru s MZF. Nesmí být NULL.
 * @return Nový blok pro tmz_block_free(), při chybě NULL.
 * @param[out] message Platný buffer případné chyby profilu.
 */
static st_TZX_BLOCK* create_block_damaged ( const st_WAV_ANALYZER_FILE_RESULT *fr, char *message ) {
    st_TMZ_PROFILE_ARGS a;
    uint8_t ck_h[2], ck_b[2];
    en_TMZ_PROFILE_ERROR pe;
    tmz_profile_args_init ( &a );
    a.pause_ms = DEFAULT_PAUSE_MS;
    set_tape_checksums ( fr, &a, ck_h, ck_b );
    st_TZX_BLOCK *b = tmz_profile_build_block ( "ROM-800-NOMINAL", &a, &fr->mzf->header, fr->mzf->body, fr->mzf->body_size, &pe );
    if ( !b ) snprintf ( message, WAV_IMPORT_MESSAGE_SIZE, "Error: profile ROM-800-NOMINAL: %s\n", tmz_profile_error_string ( pe ) );
    return b;
}


/**
 * @brief Zvolí model pro dekódovaný záznam.
 * @param fmt Výsledek klasifikace analyzéru.
 * @return MZ-80B pro jeho vlastní formát, jinak MZ-800. Bez chyb a vedlejších účinků.
 */
static en_TMZ_MACHINE wav_format_to_machine ( en_WAV_TAPE_FORMAT fmt ) {
    if ( fmt == WAV_TAPE_FORMAT_MZ80B ) return TMZ_MACHINE_MZ80B;
    return TMZ_MACHINE_MZ800;
}

/**
 * @brief Zvolí sadu pulzů podle formátu.
 * @param fmt Výsledek klasifikace analyzéru.
 * @return Sadu MZ-80B pro jeho vlastní formát, jinak MZ-800. Bez chyb a vedlejších účinků.
 */
static en_TMZ_PULSESET wav_format_to_pulseset ( en_WAV_TAPE_FORMAT fmt ) {
    if ( fmt == WAV_TAPE_FORMAT_MZ80B ) return TMZ_PULSESET_80B;
    return TMZ_PULSESET_800;
}

/**
 * @brief Určí variantu záznamu 41h.
 * @param fmt Výsledek klasifikace analyzéru.
 * @return Příslušnou variantu, pro CPM-CMT a neznámý formát NORMAL. Bez chyb a vedlejších účinků.
 */
static en_TMZ_FORMAT wav_format_to_tmz_format ( en_WAV_TAPE_FORMAT fmt ) {
    switch ( fmt ) {
        case WAV_TAPE_FORMAT_NORMAL:    return TMZ_FORMAT_NORMAL;
        case WAV_TAPE_FORMAT_MZ80B:     return TMZ_FORMAT_NORMAL;
        case WAV_TAPE_FORMAT_CPM_CMT:   return TMZ_FORMAT_NORMAL;
        case WAV_TAPE_FORMAT_TURBO:     return TMZ_FORMAT_TURBO;
        case WAV_TAPE_FORMAT_FASTIPL:   return TMZ_FORMAT_FASTIPL;
        case WAV_TAPE_FORMAT_SINCLAIR:  return TMZ_FORMAT_SINCLAIR;
        case WAV_TAPE_FORMAT_FSK:       return TMZ_FORMAT_FSK;
        case WAV_TAPE_FORMAT_SLOW:      return TMZ_FORMAT_SLOW;
        case WAV_TAPE_FORMAT_DIRECT:    return TMZ_FORMAT_DIRECT;
        case WAV_TAPE_FORMAT_CPM_TAPE:  return TMZ_FORMAT_CPM_TAPE;
        default:                        return TMZ_FORMAT_NORMAL;
    }
}

/**
 * @brief Určí pevnou rychlost záznamu.
 * @param fmt Výsledek klasifikace analyzéru.
 * @return Rychlost CPM-CMT nebo CMTSPEED_NONE pro ostatní formáty. Bez chyb a vedlejších účinků.
 */
static en_CMTSPEED wav_format_to_speed ( en_WAV_TAPE_FORMAT fmt ) {
    if ( fmt == WAV_TAPE_FORMAT_CPM_CMT ) return CMTSPEED_2_1_CPM;
    return CMTSPEED_NONE;
}

/** @brief Referenční délka krátké půlvlny pro odhad poměru při 1200 Bd v µs. */
#define NORMAL_1200BD_SHORT_US  249.0

/** @brief Relativní tolerance pro zařazení do rychlosti 1:1. */
#define SPEED_1_1_TOLERANCE     0.15

/** @brief Nejmenší relativní odchylka pro varování o zaokrouhlení rychlosti. Zohlední se i rozlišení zdroje. */
#define SPEED_APPROX_WARN       0.05

/**
 * @brief Určí nejbližší tabulkovou rychlost s tolerancí pro základní rychlost.
 * @param leader_avg_us Průměrná délka půlvlny tónu v µs.
 * @return Odhad poměru, pro nekladnou hodnotu 1:1. Bez vedlejších účinků.
 */
static en_CMTSPEED estimate_speed_from_leader ( double leader_avg_us ) {
    if ( leader_avg_us <= 0.0 ) return CMTSPEED_1_1;

    double ratio = NORMAL_1200BD_SHORT_US / leader_avg_us;

    if ( ratio >= ( 1.0 - SPEED_1_1_TOLERANCE ) &&
         ratio <= ( 1.0 + SPEED_1_1_TOLERANCE ) ) {
        return CMTSPEED_1_1;
    }

    en_CMTSPEED best = CMTSPEED_2_1;
    double best_diff = 1e9;

    for ( int s = CMTSPEED_1_1; s < CMTSPEED_COUNT; s++ ) {
        double divisor = cmtspeed_get_divisor ( ( en_CMTSPEED ) s );
        if ( divisor <= 0.0 ) continue;
        double diff = fabs ( ratio - divisor );
        if ( diff < best_diff ) {
            best_diff = diff;
            best = ( en_CMTSPEED ) s;
        }
    }

    return best;
}

/**
 * @brief Vytvoří blok 40h pro NORMAL nebo MZ-80B ve výchozí rychlosti.
 * @param file_result Platný vypůjčený výsledek analyzéru pro tento formát.
 * @return Nový blok pro tmz_block_free(), při neplatných datech či selhání alokace NULL.
 */
static st_TZX_BLOCK* create_block_standard ( const st_WAV_ANALYZER_FILE_RESULT *file_result ) {
    return tmz_block_from_mzf (
        file_result->mzf,
        wav_format_to_machine ( file_result->format ),
        wav_format_to_pulseset ( file_result->format ),
        DEFAULT_PAUSE_MS
    );
}

/**
 * @brief Vytvoří 41h. U FM odhadne rychlost z tónu, u FSK a SLOW použije úroveň z prodlevy zavaděče.
 * @param file_result Platný vypůjčený výsledek analyzéru pro tento formát.
 * @param exact Nenulové pro uložení měřených délek FM místo tabulkových hodnot.
 * @param[out] message Platný buffer diagnostiky pro varování nebo chybu profilu.
 * @return Nový blok pro tmz_block_free(), při neplatných datech či selhání alokace NULL.
 */
static st_TZX_BLOCK* create_block_turbo ( const st_WAV_ANALYZER_FILE_RESULT *file_result, int exact, char *message ) {
    const st_MZF *mzf = file_result->mzf;

    st_TMZ_MZ_TURBO_DATA params;
    memset ( &params, 0, sizeof ( params ) );

    params.machine = ( uint8_t ) wav_format_to_machine ( file_result->format );
    params.pulseset = ( uint8_t ) wav_format_to_pulseset ( file_result->format );
    params.format = ( uint8_t ) wav_format_to_tmz_format ( file_result->format );

    if ( file_result->format == WAV_TAPE_FORMAT_NORMAL ||
         file_result->format == WAV_TAPE_FORMAT_MZ80B ||
         file_result->format == WAV_TAPE_FORMAT_TURBO ||
         file_result->format == WAV_TAPE_FORMAT_FASTIPL ) {

        params.speed = ( uint8_t ) estimate_speed_from_leader (
                                       file_result->leader.avg_period_us );
    } else if ( file_result->format == WAV_TAPE_FORMAT_FSK || file_result->format == WAV_TAPE_FORMAT_SLOW ) {

        if ( file_result->fsl_speed >= 0 ) {
            params.speed = ( uint8_t ) file_result->fsl_speed;
        } else {
            params.speed = 0;
            snprintf ( message, WAV_IMPORT_MESSAGE_SIZE, "Warning: %s speed level not recognized from the loader, level 0 written\n",
                      wav_tape_format_name ( file_result->format ) );
        }
    } else {
        params.speed = ( uint8_t ) wav_format_to_speed ( file_result->format );
    }

    params.pause_ms = DEFAULT_PAUSE_MS;

    if ( exact &&
         file_result->short_pulse_us > 0.0 && file_result->long_pulse_us > 0.0 &&
         ( file_result->format == WAV_TAPE_FORMAT_NORMAL ||
           file_result->format == WAV_TAPE_FORMAT_MZ80B ) ) {
        params.speed = ( uint8_t ) CMTSPEED_NONE;

        uint16_t short_val = ( uint16_t ) round ( file_result->short_pulse_us * 10.0 );
        uint16_t long_val = ( uint16_t ) round ( file_result->long_pulse_us * 10.0 );
        params.long_high = long_val;
        params.long_low = long_val;
        params.short_high = short_val;
        params.short_low = short_val;
    }

    params.flags = 0;
    memcpy ( &params.mzf_header, &mzf->header, sizeof ( st_MZF_HEADER ) );
    params.body_size = ( uint16_t ) mzf->body_size;

    return tmz_block_create_mz_turbo ( &params, mzf->body, ( uint16_t ) mzf->body_size );
}

/**
 * @brief Rozdělí tělo BSD na kusy včetně zakončení a sestaví profil BASIC-1Z016.
 * @param file_result Platný vypůjčený výsledek analyzéru pro tento formát.
 * @param[out] message Platný buffer diagnostiky pro varování nebo chybu profilu.
 * @return Nový blok pro tmz_block_free(), při neplatných datech či selhání alokace NULL.
 */
static st_TZX_BLOCK* create_block_bsd ( const st_WAV_ANALYZER_FILE_RESULT *file_result, char *message ) {
    const st_MZF *mzf = file_result->mzf;

    uint16_t total_chunks;
    if ( mzf->body_size == 0 ) {
        total_chunks = 1;
    } else {
        total_chunks = ( uint16_t ) ( ( mzf->body_size + BSD_CHUNK_DATA_SIZE - 1 ) / BSD_CHUNK_DATA_SIZE );
    }

    uint32_t chunks_size = ( uint32_t ) total_chunks * BSD_CHUNK_SIZE;
    uint8_t *chunks = ( uint8_t* ) calloc ( 1, chunks_size );
    if ( !chunks ) return NULL;

    for ( uint32_t i = 0; i < total_chunks; i++ ) {
        uint8_t *chunk = &chunks[i * BSD_CHUNK_SIZE];

        uint16_t chunk_id = ( i == ( uint32_t ) ( total_chunks - 1 ) )
                            ? 0xFFFF
                            : ( uint16_t ) i;

        chunk[0] = ( uint8_t ) ( chunk_id & 0xFF );
        chunk[1] = ( uint8_t ) ( chunk_id >> 8 );

        if ( mzf->body && mzf->body_size > 0 ) {
            uint32_t offset = i * BSD_CHUNK_DATA_SIZE;
            if ( offset < mzf->body_size ) {
                uint32_t remaining = mzf->body_size - offset;
                uint32_t copy_size = remaining < BSD_CHUNK_DATA_SIZE ? remaining : BSD_CHUNK_DATA_SIZE;
                memcpy ( &chunk[2], &mzf->body[offset], copy_size );
            }
        }
    }

    st_MZF_HEADER bsd_header;
    memcpy ( &bsd_header, &mzf->header, sizeof ( st_MZF_HEADER ) );
    bsd_header.fsize = 0;
    bsd_header.fstrt = 0;
    bsd_header.fexec = 0;

    st_TMZ_PROFILE_ARGS a;
    tmz_profile_args_init ( &a );
    a.pause_ms = DEFAULT_PAUSE_MS;
    en_TMZ_PROFILE_ERROR pe;
    st_TZX_BLOCK *block = tmz_profile_build_block ( "BASIC-1Z016", &a, &bsd_header, chunks,
                                                    chunks_size, &pe );
    if ( !block ) {
        if ( total_chunks > 254 ) {
            snprintf ( message, WAV_IMPORT_MESSAGE_SIZE, "Error: BSD file with %u chunks cannot be stored (BASIC-1Z016 allows 254)\n",
                      ( unsigned ) total_chunks );
        } else {
            snprintf ( message, WAV_IMPORT_MESSAGE_SIZE, "Error: profile BASIC-1Z016: %s\n", tmz_profile_error_string ( pe ) );
        }
    }

    free ( chunks );
    return block;
}

/**
 * @brief Přenese příznak, data a kontrolní součet ZX do bloku 10h.
 * @param file_result Platný vypůjčený výsledek analyzéru pro tento formát.
 * @return Nový blok pro tmz_block_free(), při neplatných datech či selhání alokace NULL.
 */
static st_TZX_BLOCK* create_block_zx ( const st_WAV_ANALYZER_FILE_RESULT *file_result ) {
    if ( !file_result->tap_data || file_result->tap_data_size == 0 ) return NULL;

    uint16_t pause_ms = DEFAULT_PAUSE_MS;
    uint16_t data_len = ( uint16_t ) file_result->tap_data_size;
    uint32_t total = 4 + data_len;

    st_TZX_BLOCK *block = ( st_TZX_BLOCK* ) calloc ( 1, sizeof ( st_TZX_BLOCK ) );
    if ( !block ) return NULL;

    block->id = TZX_BLOCK_ID_STANDARD_SPEED;
    block->length = total;
    block->data = ( uint8_t* ) calloc ( 1, total );
    if ( !block->data ) {
        free ( block );
        return NULL;
    }

    block->data[0] = ( uint8_t ) ( pause_ms & 0xFF );
    block->data[1] = ( uint8_t ) ( ( pause_ms >> 8 ) & 0xFF );

    block->data[2] = ( uint8_t ) ( data_len & 0xFF );
    block->data[3] = ( uint8_t ) ( ( data_len >> 8 ) & 0xFF );

    memcpy ( block->data + 4, file_result->tap_data, data_len );

    return block;
}

/** @brief Délka pilotního pulzu ZX v taktech. */
#define ZX_PILOT_TSTATES    2168

/** @brief Délka prvního synchronizačního pulzu ZX v taktech. */
#define ZX_SYNC1_TSTATES    667

/** @brief Délka druhého synchronizačního pulzu ZX v taktech. */
#define ZX_SYNC2_TSTATES    735

/** @brief Délka pulzu nulového bitu ZX v taktech. */
#define ZX_ZERO_TSTATES     855

/** @brief Délka pulzu jedničkového bitu ZX v taktech. */
#define ZX_ONE_TSTATES      1710


/**
 * @brief Přepočítá délky pulzů ZX podle změřeného úvodního tónu a sestaví blok 11h.
 * @param file_result Platný vypůjčený výsledek analyzéru pro tento formát.
 * @return Nový blok pro tmz_block_free(), při neplatných datech či selhání alokace NULL.
 */
static st_TZX_BLOCK* create_block_sinclair ( const st_WAV_ANALYZER_FILE_RESULT *file_result ) {
    if ( !file_result->tap_data || file_result->tap_data_size == 0 ) return NULL;

    double ratio = file_result->leader.avg_period_us / WAV_IMPORT_ZX_PILOT_US;

    uint16_t pilot_pulse = ( uint16_t ) round ( ZX_PILOT_TSTATES * ratio );
    uint16_t sync1_pulse = ( uint16_t ) round ( ZX_SYNC1_TSTATES * ratio );
    uint16_t sync2_pulse = ( uint16_t ) round ( ZX_SYNC2_TSTATES * ratio );
    uint16_t zero_pulse  = ( uint16_t ) round ( ZX_ZERO_TSTATES * ratio );
    uint16_t one_pulse   = ( uint16_t ) round ( ZX_ONE_TSTATES * ratio );
    uint16_t pilot_count = ( uint16_t ) file_result->leader.pulse_count;
    uint16_t pause_ms    = DEFAULT_PAUSE_MS;
    uint32_t data_len    = file_result->tap_data_size;

    uint32_t header_size = 18;
    uint32_t total = header_size + data_len;

    st_TZX_BLOCK *block = ( st_TZX_BLOCK* ) calloc ( 1, sizeof ( st_TZX_BLOCK ) );
    if ( !block ) return NULL;

    block->id = TZX_BLOCK_ID_TURBO_SPEED;
    block->length = total;
    block->data = ( uint8_t* ) calloc ( 1, total );
    if ( !block->data ) {
        free ( block );
        return NULL;
    }

    uint8_t *d = block->data;

    d[0] = ( uint8_t ) ( pilot_pulse & 0xFF );
    d[1] = ( uint8_t ) ( pilot_pulse >> 8 );

    d[2] = ( uint8_t ) ( sync1_pulse & 0xFF );
    d[3] = ( uint8_t ) ( sync1_pulse >> 8 );

    d[4] = ( uint8_t ) ( sync2_pulse & 0xFF );
    d[5] = ( uint8_t ) ( sync2_pulse >> 8 );

    d[6] = ( uint8_t ) ( zero_pulse & 0xFF );
    d[7] = ( uint8_t ) ( zero_pulse >> 8 );

    d[8] = ( uint8_t ) ( one_pulse & 0xFF );
    d[9] = ( uint8_t ) ( one_pulse >> 8 );

    d[10] = ( uint8_t ) ( pilot_count & 0xFF );
    d[11] = ( uint8_t ) ( pilot_count >> 8 );

    d[12] = 8;

    d[13] = ( uint8_t ) ( pause_ms & 0xFF );
    d[14] = ( uint8_t ) ( pause_ms >> 8 );

    d[15] = ( uint8_t ) ( data_len & 0xFF );
    d[16] = ( uint8_t ) ( ( data_len >> 8 ) & 0xFF );
    d[17] = ( uint8_t ) ( ( data_len >> 16 ) & 0xFF );

    memcpy ( &d[18], file_result->tap_data, data_len );

    return block;
}

/**
 * @brief Sestaví profil PEZIK-2.0A nebo IC-10.2-CPM podle zjištěného zapisovače a rychlosti.
 * @param file_result Platný vypůjčený výsledek analyzéru pro tento formát.
 * @param[out] message Platný buffer diagnostiky pro varování nebo chybu profilu.
 * @return Nový blok pro tmz_block_free(), při neplatných datech či selhání alokace NULL.
 */
static st_TZX_BLOCK* create_block_cpmtape ( const st_WAV_ANALYZER_FILE_RESULT *file_result, char *message ) {
    st_TMZ_PROFILE_ARGS a;
    tmz_profile_args_init ( &a );
    const char *id = ( file_result->cpmtape_variant == WAV_CPMTAPE_INTERCOPY ) ? "IC-10.2-CPM" : "PEZIK-2.0A";
    a.bd = file_result->cpmtape_bd ? file_result->cpmtape_bd : 2400;
    en_TMZ_PROFILE_ERROR pe;
    const st_MZF *m = file_result->mzf;
    st_TZX_BLOCK *b = tmz_profile_build_block ( id, &a, &m->header, m->body, m->body_size, &pe );
    if ( !b ) snprintf ( message, WAV_IMPORT_MESSAGE_SIZE, "Error: profile %s: %s\n", id, tmz_profile_error_string ( pe ) );
    return b;
}

/**
 * @brief Upřednostní rozpoznaný profil TurboCopy nebo Intercopy před odhadem.
 * @param file_result Platný výsledek analyzéru. U známého zapisovače musí obsahovat MZF.
 * @param[out] out_block Při návratu 1 nově vlastněný blok pro tmz_block_free(), při chybě NULL.
 * @param[out] message Platný buffer diagnostiky pro chybu profilu.
 * @return Jedna pro známý profil včetně jeho chyby, nula pro ostatní případy.
 */
static int create_block_writer ( const st_WAV_ANALYZER_FILE_RESULT *file_result, st_TZX_BLOCK **out_block, char *message ) {
    const char *id = NULL;
    st_TMZ_PROFILE_ARGS a;
    uint8_t ck_h[2], ck_b[2];
    tmz_profile_args_init ( &a );
    a.pause_ms = DEFAULT_PAUSE_MS;
    set_tape_checksums ( file_result, &a, ck_h, ck_b );
    en_WAV_TAPE_FORMAT f = file_result->format;
    if ( file_result->writer == WAV_WRITER_TURBOCOPY && ( f == WAV_TAPE_FORMAT_NORMAL || f == WAV_TAPE_FORMAT_TURBO ) ) {
        id = "TC-1.21";
        a.tc_a = file_result->tc_a;
        a.tc_b = file_result->tc_b;
        a.loader = ( f == WAV_TAPE_FORMAT_TURBO );
    } else if ( file_result->writer == WAV_WRITER_INTERCOPY ) {
        if ( f == WAV_TAPE_FORMAT_NORMAL ) id = "IC-10.2-NORMAL";
        else if ( f == WAV_TAPE_FORMAT_TURBO ) id = "IC-10.2-TURBO";
        else if ( f == WAV_TAPE_FORMAT_FASTIPL ) id = "IC-10.2-FASTIPL";
        a.bd = file_result->ic_bd;
    }
    if ( !id ) return 0;
    en_TMZ_PROFILE_ERROR pe;
    const st_MZF *m = file_result->mzf;
    *out_block = tmz_profile_build_block ( id, &a, &m->header, m->body, m->body_size, &pe );
    if ( !*out_block ) snprintf ( message, WAV_IMPORT_MESSAGE_SIZE, "Error: profile %s: %s\n", id, tmz_profile_error_string ( pe ) );
    return 1;
}

/** @copydoc wav_import_block */
st_TZX_BLOCK *wav_import_block ( const st_WAV_ANALYZER_FILE_RESULT *file_result,
                                 uint32_t sample_rate, int exact, char *message ) {
    char scratch[WAV_IMPORT_MESSAGE_SIZE];
    if ( !message ) message = scratch;
    message[0] = 0;
    if ( !file_result ) return NULL;
    if ( file_result->format == WAV_TAPE_FORMAT_ZX_SPECTRUM || file_result->format == WAV_TAPE_FORMAT_SINCLAIR ) {
        if ( !file_result->tap_data || !file_result->tap_data_size || file_result->tap_data_size > 65535 ) return NULL;
    } else if ( !file_result->mzf ) return NULL;
    st_TZX_BLOCK *pb = NULL;
    if ( create_block_writer ( file_result, &pb, message ) ) return pb;
    switch ( file_result->format ) {

        case WAV_TAPE_FORMAT_ZX_SPECTRUM:
            return create_block_zx ( file_result );

        case WAV_TAPE_FORMAT_SINCLAIR:
            return create_block_sinclair ( file_result );

        case WAV_TAPE_FORMAT_NORMAL:
        case WAV_TAPE_FORMAT_MZ80B:
        {

            if ( exact &&
                 file_result->short_pulse_us > 0.0 &&
                 file_result->long_pulse_us > 0.0 ) {
                return create_block_turbo ( file_result, exact, message );
            }

            en_CMTSPEED speed = estimate_speed_from_leader (
                                    file_result->leader.avg_period_us );

            if ( speed != CMTSPEED_1_1 && file_result->leader.avg_period_us > 0.0 ) {
                double ratio = NORMAL_1200BD_SHORT_US / file_result->leader.avg_period_us;
                double div = cmtspeed_get_divisor ( speed );
                double tol = SPEED_APPROX_WARN;
                if ( sample_rate > 0 ) {
                    double res = 1e6 / ( sample_rate * file_result->leader.avg_period_us );
                    if ( res > tol ) tol = res;
                }
                if ( div > 0.0 && fabs ( ratio / div - 1.0 ) > tol ) {
                    snprintf ( message, WAV_IMPORT_MESSAGE_SIZE, "Warning: NORMAL speed estimate %.2fx differs from nearest %s by %.0f %%, %s written\n",
                              ratio, cmtspeed_get_ratiotxt ( speed ), fabs ( ratio / div - 1.0 ) * 100.0,
                              cmtspeed_get_ratiotxt ( speed ) );
                }
            }
            if ( speed == CMTSPEED_1_1 ) {

                if ( file_result->format == WAV_TAPE_FORMAT_NORMAL && has_damaged_checksum ( file_result ) ) {
                    return create_block_damaged ( file_result, message );
                }

                return create_block_standard ( file_result );
            } else {

                return create_block_turbo ( file_result, exact, message );
            }
        }

        case WAV_TAPE_FORMAT_BSD:
            return create_block_bsd ( file_result, message );

        case WAV_TAPE_FORMAT_CPM_TAPE:
            return create_block_cpmtape ( file_result, message );

        case WAV_TAPE_FORMAT_TURBO:
        case WAV_TAPE_FORMAT_FASTIPL:
        case WAV_TAPE_FORMAT_CPM_CMT:
        case WAV_TAPE_FORMAT_FSK:
        case WAV_TAPE_FORMAT_SLOW:
        case WAV_TAPE_FORMAT_DIRECT:
            return create_block_turbo ( file_result, exact, message );

        default:

            return create_block_standard ( file_result );
    }
}

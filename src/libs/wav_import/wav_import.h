/**
 * @file wav_import.h
 * @brief Převod jednoho dekódovaného záznamu WAV na samostatný blok TMZ.
 * @copyright Copyright (C) 2026 Michal Hucik. GNU GPL verze 3 nebo novější.
 */
#pragma once
#include "libs/tmz/tmz_blocks.h"
#include "libs/wav_analyzer/wav_analyzer.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Kapacita diagnostiky včetně ukončovací nuly. */
#define WAV_IMPORT_MESSAGE_SIZE 256

/** @brief Referenční délka půlvlny pilotního tónu ZX v µs pro převod i výpis. */
#define WAV_IMPORT_ZX_PILOT_US 619.4

/**
 * @brief Zvolí zapisovač podle analyzéru a zkopíruje data do nového bloku.
 * @param file_result Platný výsledek wav_analyzer_analyze() nebo NULL.
 * U MZ obsahuje mzf, u ZX a SINCLAIR tap_data. Výsledek se nemění.
 * @param sample_rate Frekvence zdroje v Hz pro toleranci rychlosti, nula pro neznámou.
 * @param exact Nenulové pro uložení naměřených pulzů FM do 41h, pokud chybí známý zapisovač.
 * @param[out] message Buffer WAV_IMPORT_MESSAGE_SIZE pro varování nebo chybu, případně NULL.
 * Je-li předán, po návratu vždy obsahuje ukončený text, bez zprávy prázdný.
 * @return Nový blok nezávislý na vstupu, který volající uvolní přes tmz_block_free(),
 * nebo NULL při neplatných datech, odmítnutí profilem či chybě alokace.
 * @pre Použít standardní alokátory, během převodu neměnit nastavení knihoven.
 * @post Záznam s poškozeným součtem u podporovaných profilů uchovává součet z pásky.
 */
st_TZX_BLOCK *wav_import_block ( const st_WAV_ANALYZER_FILE_RESULT *file_result,
                                 uint32_t sample_rate, int exact, char *message );

#ifdef __cplusplus
}
#endif

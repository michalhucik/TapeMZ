/** @file profile_ui.hpp
 * @brief Společné nastavení zápisu MZF a dekódování zvuku v jednotlivém i dávkovém režimu. */
#pragma once
#include "libs/tape_ops/tape_ops.hpp"

/** @brief Nabídne parametry použitelné pro vybraný profil.
 * @param o Vypůjčené nastavení, změny se zapíší ihned.
 * @param automatic Zda povolit automatickou volbu profilu podle vstupu.
 * @pre Aktivní okno ImGui ve vlákně GUI a platné meze o.validTiming().
 * @post Šířka vstupů se přizpůsobí překladu popisku.
 * @return True po změně. Chyby sestavení bloku hlásí až převod. */
bool profileSettings(tape::Options &o,bool automatic);

/**
 * @brief Zobrazí parametry předzpracování zvuku, detekce a záchrany poškozených dat.
 * @param options Vypůjčené volby dekodéru. Bez uložení odkazů po návratu.
 * @param batch V dávce je zachování neznámých úseků mimo tuto sekci.
 * @pre Aktivní snímek GUI, výhradní přístup k návrhu a platné meze prahu a tolerance.
 * @post Změní jen návrh, bez spuštění dekodéru a bez zápisu souborů. Nehlásí chyby.
 */
void detectorSettings(tape::Options &options,bool batch);

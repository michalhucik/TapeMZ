/**
 * @file tape_colors.hpp
 * @brief Barvy průběhu signálu, polohy v souboru a histogramu, které společné tokeny uikitu nemají.
 * @details Obecné barvy ber z ui_tokens.h. Sem patří jen význam vázaný na pásku, aby stejná věc měla ve všech
 * panelech stejnou barvu. Hodnoty jsou neprůhledné, pokud popis neříká jinak.
 */
#ifndef TAPE_COLORS_HPP
#define TAPE_COLORS_HPP

#include "imgui.h"
#include "uikit/ui_tokens.h"

#define TAPE_COL_GRAPH IM_COL32(16,17,20,255) /**< Pozadí průběhu a histogramu. */
#define TAPE_COL_GRID IM_COL32(50,53,60,255) /**< Svislé dílky časové osy. */
#define TAPE_COL_AXIS IM_COL32(88,92,100,255) /**< Vodorovná osa nulové úrovně. */
#define TAPE_COL_AXIS_TEXT UI_COL_TEXT_SECONDARY /**< Popisky časové osy. */
#define TAPE_COL_WAVE IM_COL32(226,176,101,255) /**< Křivka signálu. */
#define TAPE_COL_ENTRY IM_COL32(100,115,130,220) /**< Hranice záznamu v signálu, poloprůhledná. */
#define TAPE_COL_STOP UI_COL_RED_TEXT /**< Místo zastavení pásky. */
#define TAPE_COL_RANGE IM_COL32(80,130,180,90) /**< Výplň vybraného úseku, průhledná. */
#define TAPE_COL_RANGE_EDGE IM_COL32(135,194,249,255) /**< Táhla vybraného úseku a prahy histogramu. */
#define TAPE_COL_CUE IM_COL32(92,214,186,255) /**< Značky a jejich názvy. */
#define TAPE_COL_CUE_RANGE IM_COL32(92,214,186,32) /**< Výplň značky s délkou, průhledná. */
#define TAPE_COL_HEAD UI_COL_TEXT /**< Poloha přehrávací hlavy. */
#define TAPE_COL_MAP IM_COL32(66,69,74,255) /**< Pruh celého souboru v liště polohy. */
#define TAPE_COL_MAP_EDGE IM_COL32(20,20,20,255) /**< Předěl mezi záznamy v liště polohy. */
#define TAPE_COL_LEFT IM_COL32(107,230,186,255) /**< Levý kanál v přehledu nahrávky. */
#define TAPE_COL_RIGHT IM_COL32(140,193,252,255) /**< Pravý kanál v přehledu nahrávky. */
#define TAPE_COL_VIEW IM_COL32(115,79,20,255) /**< Zobrazený výřez v přehledu nahrávky. */

#endif

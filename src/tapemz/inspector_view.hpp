/**
 * @file inspector_view.hpp
 * @brief Inspektor: podrobnosti k vybranému záznamu vedle panelu nebo v samostatném okně.
 */
#pragma once
#include "tape_session.hpp"
#include <SDL3/SDL.h>

/**
 * @brief Zobrazí stálou identitu položky v dokumentu, dostupné délky při chybě a přechod na související bajty.
 * @param window Rodič dialogu exportu DAT platný po dobu výběru cesty.
 * @param t Živá relace v rámci snímku ImGui. Prázdný výběr vykreslí jako zprávu.
 * @details V Hexdumpu začíná bajtem pod kurzorem a znakovou sadou. Po přípravě signálu zobrazí čas a délku prvního průchodu, počet opakování a rozsah ve vzorcích.
 * @post U BSD se data drží pro aktuální výběr. Při exportu DAT nebo ZX předá kopii do dialogu.
 */
void inspector(SDL_Window *window,Tape &t);

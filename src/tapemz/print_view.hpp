/**
 * @file print_view.hpp
 * @brief Dialog Cassette labels pro tisk štítků kazety.
 */
#pragma once
#include "tape_session.hpp"
#include <SDL3/SDL.h>
#include <memory>
#include <vector>

/**
 * @brief Nabídne tiskové HTML pro živé revize jedné nebo dvou otevřených pásek.
 * @param window Hlavní okno, platné po dobu výběru cesty.
 * @param t Dokument, který vyvolal dialog. Vlastní rozpracované nastavení.
 * @param tapes Otevřené pásky na hlavním vlákně, odkazy zůstávají platné po dobu volání.
 * @param request Požadavek na zobrazení z nabídky nebo klávesnice.
 * @pre Aktivní snímek ImGui ve viewportu vlastníka.
 * @post Při úspěchu předá snímek do dialogu uložení. Chyba zůstane v sheetError.
 * Zrušení ani vývoz nemění obsah pásek a nespouštějí prohlížeč.
 */
void printSheet(SDL_Window *window,Tape &t,const std::vector<std::unique_ptr<Tape>> &tapes,bool request);

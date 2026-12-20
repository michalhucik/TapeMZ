/**
 * @file compare_view.hpp
 * @brief Panel Compare: porovnání dvou pásek a hledání opakovaných záznamů.
 */
#pragma once
#include "tape_session.hpp"
#include <memory>
#include <vector>

/**
 * @brief Zobrazí porovnání revizí nebo opakované položky v jedné pásce.
 * @param t Živá aktuální páska.
 * @param tapes Otevřené dokumenty včetně t, nemění se během vykreslení.
 * @post Kliknutí na levý záznam upraví výběr, dvojklik otevře Hex.
 * Po změně zdroje, cíle nebo jejich verzí se staré indexy zahodí.
 */
void comparison(Tape &t,const std::vector<std::unique_ptr<Tape>> &tapes);

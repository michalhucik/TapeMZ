/**
 * @file workspace.hpp
 * @brief Rozvržení okna pásky: navigace, vybraný panel, inspektor a spodní lišta.
 */
#pragma once
#include "preferences.hpp"
#include "tape_session.hpp"
#include <SDL3/SDL.h>
#include <memory>
#include <string>
#include <vector>

/** @brief Zjistí, zda na obsah okna zbývá tak málo výšky, že ustoupí vše postradatelné.
 * @pre Aktivní okno, kurzor pod lištou. @return True při méně než 310 logických pixelech. */
bool lowWindow();

/**
 * @brief Rozvrhne navigaci, pohled a inspektor do zbývající plochy.
 * @param window Živé hlavní okno pro dialog exportu.
 * @param t Živá relace v rámci hlavního okna, při převodu se čte z neměnných dat.
 * @param tapes Otevřené dokumenty, seznam se při vykreslování nemění.
 * @param prefs Vypůjčené nastavení šířek, při přetažení se aktualizuje.
 * @param display Pořadí displeje od nuly, při neznámém displeji nula.
 * @param foot Výška v pixelech, která zůstane dole volná pro stavový řádek, nebo nula.
 * @param profile Složka profilu v UTF-8 pro kopie předané emulátoru, prázdná při běhu bez profilu.
 * @param line Zvuková linka procesu, přehrávač pásky si na ni uloží ukazatel. Musí pásku přežít.
 * @post Změna jazyka nemění data. M v připravené nahrávce přidá bod
 * na hlavu a zvýší číslo verze, pokud zbývá kapacita značek.
 * @details Signálu předává typ dokumentu pro popisky osy a rozlišení zdroje od syntézy.
 * V Záznamech přiděluje prostor popiskům podle šířky překladu.
 * Po přechodu klávesou na Records, Report a Hexdump směruje šipky na řádky nebo bajty i po návratu z dialogu.
 * Přednost mají Get MZF a Put MZF. Počet výsledků filtru se kreslí jen do volné části pole.
 */
void workspace(SDL_Window *window, Tape &t,const std::vector<std::unique_ptr<Tape>> &tapes,
               Preferences &prefs,unsigned display,float foot,const std::string &profile,audio::Session &line);

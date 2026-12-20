/**
 * @file welcome.hpp
 * @brief Úvod okna bez pásky: otevření, nová páska, nahrávání a nedávné soubory.
 */
#pragma once
#include "preferences.hpp"
#include <functional>
#include <string>

/** @brief Co uživatel na úvodu v tomto snímku vybral. */
struct WelcomeRequest {
    bool open=false; /**< Otevřít výběr souboru. */
    bool record=false; /**< Otevřít panel nahrávání. */
    std::string locate; /**< Položka historie, kterou má uživatel dohledat, jinak prázdná. */
    std::string file; /**< Nedávný soubor k otevření, jinak prázdný. Nové okno znamená držený Shift. */
};

/** @brief Nakreslí úvod a seznam nedávných souborů.
 * @param prefs Předvolby, mění se jen odebráním položky z historie.
 * @param foot Výška v pixelech vyhrazená dole pro stavový řádek, nebo nula.
 * @param newTape Nakreslí položky nabídky New Tape v otevřeném vyskakovacím okně.
 * @return Výběr uživatele, provede ho volající. @pre Hlavní vlákno v okně bez pásky, kurzor pod lištou. */
WelcomeRequest welcome(Preferences &prefs,float foot,const std::function<void()> &newTape);

/**
 * @file audio_settings.hpp
 * @brief Oddíl Audio v dialogu nastavení: výběr zařízení linky a poslechu, úroveň, polarita, měřidlo vstupu,
 * zkušební tón a příposlech.
 *
 * Měřidlo, tón i příposlech pracují s ještě neuloženým konceptem. Dokud běží měřidlo nebo tón, drží oddíl linku.
 */
#pragma once
#include "audio_line.hpp"

namespace audio {

/** @brief Nakreslí oddíl Audio nad konceptem a obslouží jeho měřidlo, zkušební tón a příposlech.
 *
 * Při prvním volání po leaveSettings() načte seznamy zařízení. Neúspěch zvuku SDL ukáže v oddílu, seznamy pak
 * zůstanou prázdné a uložená zařízení jsou označená jako nedostupná. Linku drženou někým jiným nechá být.
 * @param draft Koncept nastavení. Zařízení pro poslech shodné s výstupem linky vrátí na výchozí zařízení systému.
 * @param session Relace linky. Její uložené nastavení line se nečte ani nemění.
 * @return True, když se koncept změnil.
 * @pre Hlavní vlákno uvnitř okna dialogu, volá se každý snímek. Dialog je v procesu nejvýš jeden.
 * @note Inicializuje zvukový subsystém SDL, není-li inicializovaný.
 * @throws std::bad_alloc Při nedostatku paměti. */
bool drawSettings(Line &draft,Session &session);

/** @brief Po odpojení výstupu, na kterém hraje zkušební tón, tón ukončí, uvolní linku a znovu načte seznamy zařízení.
 *
 * Bez toho by se fronta tónu nemusela vyprázdnit a oddíl by linku držel dál. Běžící měřidlo si linku ponechá.
 * @param event Událost SDL, pouze vypůjčená. Ostatní události ignoruje.
 * @param session Relace předaná drawSettings().
 * @pre Hlavní vlákno.
 * @throws std::bad_alloc Při nedostatku paměti. */
void handleSettingsEvent(const SDL_Event &event,Session &session);

/** @brief Zavře měřidlo, tón a příposlech spuštěné z dialogu a uvolní jeho linku.
 *
 * Volat při každém zavření Settings a před SDL_Quit(). Cizího držitele linky se nedotkne, smí se volat opakovaně.
 * @param session Relace předaná drawSettings().
 * @pre Hlavní vlákno. */
void leaveSettings(Session &session);

}

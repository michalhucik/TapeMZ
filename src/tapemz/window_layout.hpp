/**
 * @file window_layout.hpp
 * @brief Pracovní plochy monitorů a rozmístění oken TapeMZ!.
 * @details Výpočty nad obdélníky dělá WindowRect, zde jsou dotazy na SDL a pravidla oken dokumentů.
 */
#ifndef WINDOW_LAYOUT_HPP
#define WINDOW_LAYOUT_HPP

#include "preferences.hpp"
#include <SDL3/SDL.h>
#include <map>
#include <vector>

/**
 * @brief Nechá nad hlavním oknem místo pro záhlaví systému.
 * @param area Pracovní plocha monitoru bez systémových panelů.
 * @return Plocha snížená shora o 40 bodů, při výšce do 608 bodů beze změny. Nemá vedlejší účinky.
 */
WindowRect belowTitle(WindowRect area);

/**
 * @brief Vrátí aktuální pracovní plochy bez systémových panelů.
 * @param primary U hlavního okna ponechat místo pro záhlaví systému.
 * @return Vlastní seznam obdélníků SDL, první je hlavní monitor.
 * Při nedostupných údajích vadný monitor vynechá, seznam může být prázdný.
 * @pre Inicializované SDL, hlavní vlákno.
 */
std::vector<WindowRect> workAreas(bool primary);

/**
 * @brief Po změně monitorů vrátí nedostupná okna, na příkaz rozmístí všechna na zvolené ploše.
 * @param panes Vypůjčená mapa stabilních klíčů na okna SDL v pořadí otevření, nula označuje hlavní.
 * @param arrangeDisplay Monitor pro ruční uspořádání, nula pro automatickou kontrolu.
 * @param reset Při ručním uspořádání vynutí výchozí velikost a vystředění oken.
 * @param simulateRemoval Pouze při skrytém testu nahradí geometrii vedlejších oken a plochy.
 * @pre Hlavní vlákno SDL před zahájením snímku. Mapa se během volání nemění.
 * @return Nové polohy vedlejších viewportů pro příští Begin. Nedostupná okna vynechá.
 * @post Hlavní okno se upravuje přímo přes SDL. Správce oken může změnu odmítnout.
 * Ruční příkaz obnoví i minimalizovaná a maximalizovaná okna, automatická kontrola je přeskočí.
 */
std::map<uint64_t,WindowRect> placeWindows(const std::map<uint64_t,SDL_WindowID> &panes,
                                                 SDL_DisplayID arrangeDisplay,bool reset,bool simulateRemoval);

/**
 * @brief Umístí vnitřní dokument v hlavním viewportu bez samostatného okna SDL.
 * @param area Dostupná plocha v souřadnicích ImGui s kladnými rozměry.
 * @param offset Požadovaná vzdálenost od levého i horního okraje, nezáporná.
 * @return Obdélník uvnitř plochy. V menším okně upřednostní prostor pro tabulku,
 * při 800 × 560 ponechá pruh 28 bodů pro přístup k dokumentu v pozadí.
 * @pre Souřadnice odpovídají běžnému rozsahu ploch SDL, volání nemá vedlejší účinky.
 * @throws std::bad_alloc Při nedostatku paměti na pomocný seznam ploch.
 */
WindowRect innerRect(WindowRect area,int offset);

#endif

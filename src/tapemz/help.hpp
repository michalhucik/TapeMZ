/**
 * @file help.hpp
 * @brief Nápověda pro pracovní postupy a zkratky desktopové aplikace.
 */
#pragma once
#include <string>

/** @brief Označení vývojové verze GUI, nezávislé na verzi kontejneru TMZ a nástrojů CLI. */
inline constexpr char desktopVersion[] = "0.1.0-dev";

/**
 * @brief Obslouží modální okno nápovědy na hlavním vlákně.
 * @param open Jednorázová žádost o otevření z nabídky nebo při nedostupné příručce.
 * @param topic Vypůjčený identifikátor oddílu pro první snímek, prázdný pro začátek.
 * @pre Aktivní snímek ImGui v hlavním okně. Volat každý snímek se stejnou identitou.
 * @post Okno lze uzavřít tlačítkem nebo Escape, aktivní dokument se nezmění.
 */
void showHelp(bool open,const char *topic="");

/**
 * @brief Obslouží okno se zkratkami po skupinách. Řádky bere ze stejného zdroje jako příručka.
 * @param open Jednorázová žádost o otevření z nabídky nebo klávesou Shift+F1.
 * @pre Aktivní snímek ImGui v hlavním okně. Volat každý snímek se stejnou identitou.
 * @post Okno zavře tlačítko, křížek nebo Escape, dokument se nezmění.
 */
void showShortcuts(bool open);

/** @brief Otevře stránku projektu ve výchozím prohlížeči.
 * @param issues True pro hlášení chyb, false pro úvod projektu.
 * @return False při chybě systému, důvod vrátí SDL_GetError(). @pre Hlavní vlákno SDL. */
bool openProject(bool issues);

/** @brief Požádá systém o otevření místního souboru nebo složky.
 * @param path Absolutní vypůjčená cesta v UTF-8. Volat na hlavním vlákně SDL.
 * @return True po přijetí žádosti, při neplatné cestě či selhání false s chybou SDL.
 * @post Systém vybírá aplikaci, relativní cesta se nepředává.
 * @throws std::bad_alloc Při nedostatku paměti. */
bool openLocalPath(const std::string &path);

/** @brief Najde přibalenou příručku ve zvoleném jazyce bez spuštění prohlížeče.
 * @param language Vypůjčený kód aktivního katalogu po vyhodnocení auto. Češtině náleží složka cz.
 * @pre Hlavní vlákno po inicializaci SDL.
 * @return Vlastněná absolutní cesta UTF-8. Při neznámém jazyce, nedostupné cestě
 * nebo chybějícím souboru vrací prázdný řetězec. Systémové soubory nemění.
 * @throws std::bad_alloc Při nedostatku paměti na cestu. */
std::string manualPath(const std::string &language);

/** @brief Sestaví místní URI přibalené příručky s volitelným odkazem.
 * @param language Podporovaný kód aktivního katalogu po vyhodnocení auto.
 * @param topic Identifikátor z guide.inc tvořený malými písmeny ASCII nebo prázdný.
 * @pre Volá hlavní vlákno po inicializaci SDL, oba řetězce jsou vypůjčené.
 * @return Vlastněné URI bez spuštění prohlížeče, prázdné při neplatném vstupu či chybějícím HTML.
 * @throws std::bad_alloc Při nedostatku paměti. */
std::string manualUri(const std::string &language,const std::string &topic);

/** @brief Otevře příručku přibalenou k programu ve výchozím prohlížeči.
 * @param language Kód aktivního katalogu po vyhodnocení auto. Chybějící překlad obslouží vestavěná nápověda.
 * @param topic Vypůjčený název oddílu jako u manualUri, prázdný pro úvod.
 * @return False při chybě nebo chybějícím HTML, volající zobrazí vestavěnou pomoc.
 * @pre Volá hlavní vlákno po inicializaci SDL, argument zůstává u volajícího. */
bool openManual(const std::string &language,const std::string &topic="");

/** @brief Zobrazí verze knihoven, licenci a diagnostiku aktuální instance.
 * @param open Jednorázová žádost o otevření.
 * @pre Hlavní vlákno s aktivním snímkem ImGui, každý snímek pod stejným kořenem.
 * @param trace Po otevření vypíše diagnostiku na stderr, chybu výpisu nehlásí.
 * @pre Aktivní kontext OpenGL hlavního okna.
 * @post Na žádost předá odkaz systému nebo vloží verze a údaje o grafice bez cest do schránky.
 * Zpráva o výsledku zůstane nad tlačítky i při posunu obsahu, celý text
 * zobrazí po najetí myší. Esc, křížek i tlačítko dialog zavřou. */
void showAbout(bool open,bool trace=false);

/** @file settings.hpp
 * @brief Transakční dialog nastavení a jazyk desktopového rozhraní. */
#pragma once
#include "audio_line.hpp"
#include "preferences.hpp"
#include <imgui.h>

/** @brief Aktivuje jazyk gettext pro proces a obnoví mezipaměť překladů.
 * @param prefs Ověřená nastavení, použijí se jen po dobu volání.
 * @pre Volá hlavní vlákno po inicializaci SDL při startu nebo mezi úlohami.
 * @return Kód aktivního katalogu pro příručku, platný po celou dobu procesu.
 * @post Nastaví proměnné prostředí překladu. Chybějící překlad se zobrazí anglicky.
 * Volba auto se vyhodnotí podle seznamu preferovaných jazyků při spuštění. */
const char *applyLanguage(const Preferences &prefs);

/** @brief Pracovní kopie dialogu žije mezi snímky v hlavním vlákně.
 * Při otevření se vždy plní platným nastavením. */
struct SettingsDialog {
    Preferences draft; /**< Vlastní upravované předvolby do potvrzení. */
    bool reset=false; /**< Rozložení na disku se obnoví až při úspěšném uložení návrhu. */
    ImVec2 lastSize{}; /**< Velikost dialogu v pixelech při posledním umístění po otevření nebo změně měřítka. */
    ImGuiID owner=0; /**< Viewport okna, ze kterého uživatel dialog otevřel. Zaniklé okno nahradí hlavní. */
    int preview=0; /**< Měřítko pro příští snímek všech oken. Nula ponechá uloženou hodnotu. */
    double previewAt=0; /**< Čas ImGui, do kterého první klepnutí čeká na dvojklik. Nula umožní okamžitý náhled. */
    bool holdDefault=false; /**< Při dvojkliku drží 100 % do uvolnění myši. */
    bool failed=false; /**< Předchozí pokus o zápis selhal. */
    /** @brief Nakreslí posuvník měřítka s číselným vstupem, krokováním a dvojklikem.
     * @pre Aktivní formulář ImGui na hlavním vlákně s nastavenou šířkou pole.
     * @post Během tahu mění draft.zoom, po puštění nebo potvrzení čísla i preview.
     * Šipky přejdou na první krok v daném směru i u nekrokované hodnoty profilu.
     * Samostatné klepnutí odloží změnu rozměrů o interval dvojkliku.
     * Neplatný vstup ImGui zahodí, hodnoty mimo meze se omezí. Na disk nezapisuje. */
    void scaleControl();
    /** @brief Obslouží modální okno s výběrem jazyka a kódování a při potvrzení uloží nastavení.
     * @details Dialog patří oknu, ze kterého ho uživatel otevřel (nabídka nebo zkratka v odpojeném okně), jako ostatní
     * modální okna. Kreslí se v jeho okně systému, aby ho to okno nezakrylo. Při otevření a změně měřítka umístí
     * formulář do horní části tohoto okna.
     * Značky jazyků jsou součástí výběru. Na úzké ploše se pole přesunou
     * pod popisky a zaškrtávací volby se zarovnají k levému okraji.
     * @param open Požadavek na otevření v tomto snímku.
     * @param prefs Živá nastavení. Změní se pouze po úspěšném zápisu.
     * @param path Platný soubor nastavení nebo prázdná cesta pro režim čtení.
     * @param workers Odložit sloučení předvoleb během úloh využívajících překlady.
     * @param sync Stav sloučení s jinými instancemi, vlastněný hlavním oknem.
     * @param session Zvuková linka. Oddíl Audio s ní zkouší neuložené zařízení, při zavření dialogu ji uvolní.
     * Uložené nastavení do ní převede volající.
     * @return True po uložení. Chybu zobrazuje v dialogu, zrušení zahodí změny.
     * @pre Aktivní hlavní okno ImGui, argumenty vlastní volající. */
    bool draw(bool open,Preferences &prefs,const std::string &path,bool workers,PreferenceSync &sync,
              audio::Session &session);
};

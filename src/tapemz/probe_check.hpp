/**
 * @file probe_check.hpp
 * @brief Kontroly výsledku scénářů sondy po každém snímku, jen v sestavení se sondou.
 */
#pragma once
#include "basic_import.hpp"
#include "batch.hpp"
#include "preferences.hpp"
#include "selection.hpp"
#include "session_picker.hpp"
#include "settings.hpp"
#include "tape_manager.hpp"
#include "tape_session.hpp"
#include "tape_switcher.hpp"
#include "transfer.hpp"
#include <SDL3/SDL.h>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

/** @brief Zkrácený název v posledním snímku sondy zachoval příponu i hranice oblasti. */
extern bool mediaFits;
/** @brief Všechna tři pojmenovaná tlačítka úvodního panelu leží uvnitř viditelné oblasti. */
extern bool welcomeFits;
/** @brief Bity 0 až 2 značí dosažení lišty, akcí a historie pomocí Tab. */
extern unsigned welcomeFocus;

/** @brief Přístup scénářů ke stavu hlavní smyčky.
 * @invariant Odkazy patří lokálním proměnným main() a platí po celou dobu smyčky.
 * Struktura nic nevlastní a používá se jen na hlavním vlákně. */
struct ProbeContext {
    SDL_Window *const &window; /**< Hlavní okno. */
    std::vector<std::unique_ptr<Tape>> &tapes; /**< Otevřené pásky. */
    size_t &active; /**< Index aktivní pásky. */
    std::map<uint64_t,SDL_WindowID> &panes; /**< Okna podle stabilního klíče, nula je hlavní. */
    uint64_t &focus; /**< Klíč aktivního okna. */
    std::deque<OpenRequest> &requests; /**< Soubory čekající na otevření. */
    Transfer &reader; /**< Probíhající nebo dokončené čtení. */
    Transfer &writer; /**< Probíhající nebo dokončený zápis. */
    uint64_t &readerHost; /**< Cílové okno čtení. */
    std::unique_ptr<SessionPicker> &linking; /**< Relace čekající na zvukovou nahrávku. */
    Selection &selection; /**< Náhled spojení nebo vložení souborů. */
    BasicImport &basicImport; /**< Dialog převodu datového souboru BASIC. */
    Batch &batch; /**< Souborová dávka. */
    std::unique_ptr<Batch> &markedBatch; /**< Dávka z označených záznamů. */
    bool &batchPanel; /**< Panel dávky je otevřený. */
    TapeSwitcher &switcher; /**< Dialog Switch tape. */
    Preferences &prefs; /**< Živé předvolby. */
    const std::string &settings; /**< Soubor předvoleb. */
    PreferenceSync &syncPrefs; /**< Slučování předvoleb s jinou instancí. */
    SettingsDialog &dialogSettings; /**< Dialog Nastavení. */
    audio::Session &audioSession; /**< Zvuková linka, scénář ji nastaví přímo. */
    bool &popupActive; /**< V posledním snímku byl otevřený modál. */
    float &scale; /**< Měřítko hlavního okna. */
    float &appliedScale; /**< Měřítko naposledy použité pro styl. */
    int &frame; /**< Číslo snímku, posouvá ho scénář. */
    bool &running; /**< False ukončí hlavní smyčku. */
    std::string &error; /**< Neprázdný text znamená neúspěch běhu. */
    std::function<void(const std::string &,uint64_t)> open; /**< Zařadí soubor do fronty daného okna. */
    std::function<uint64_t()> newPane; /**< Založí prázdné okno a vrátí jeho klíč. */
    std::function<size_t(uint64_t)> indexFor; /**< Najde zobrazenou pásku okna. */
    std::function<void(bool)> pumpInput; /**< Převezme dokončené čtení a spustí další, true čeká. */
    std::function<void(Tape &,const Batch::Location &)> locateEntry; /**< Přejde na záznam z dávky nebo sbírky. */
    const bool closeReadTest; /**< TAPEMZ_CLOSE_READ s TAPEMZ_KEEP_READ. */
    const bool switchTest; /**< TAPEMZ_SWITCH. */
    const bool pickTest; /**< TAPEMZ_PICK. */
    const bool dragTest; /**< TAPEMZ_DRAG. */
    const bool watchTest; /**< TAPEMZ_WATCH. */
    const bool groupTest; /**< TAPEMZ_GROUP při tažení. */
    const bool clipboardTest; /**< TAPEMZ_CLIPBOARD při skupinovém tažení. */
    const bool testing; /**< TAPEMZ_PROBE, podmínka všech scénářů z tabulky. */
    const bool innerDrop; /**< TAPEMZ_INNER_DROP při TAPEMZ_PROBE. */
};

/** @brief Vyhodnotí snímek scénáře vybraného proměnnou prostředí.
 * @param context Stav hlavní smyčky po vykreslení a předání snímku.
 * @param batchBusy Dávka v tomto snímku ještě pracuje.
 * @return True, pokud některý scénář běží, jinak false beze změny stavu.
 * @post Scénář posune frame, při neshodě nastaví error a na konci vypne running.
 * @pre Hlavní vlákno mimo snímek ImGui. */
bool probeScenario(const ProbeContext &context,bool batchBusy);

/** @file session_picker.hpp
 * @brief Přiřazení původní nahrávky k samostatně otevřené relaci podle SHA-256. */
#pragma once
#include "transfer.hpp"
#include "libs/tape_ops/session.hpp"
#include "preferences.hpp"
#include <SDL3/SDL.h>

/** @brief Načte malý textový soubor relace nebo značek do paměti.
 * @param path Uživatelem zvolená cesta UTF-8.
 * @param[out] data Výstup přepsaný pouze po přečtení celého souboru.
 * @return Prázdný text po úspěchu, jinak chyba SDL nebo překročení limitu 2 MiB.
 * @throws std::bad_alloc Při nedostatku paměti. Cestu ani obsah neuchovává. */
std::string sessionBytes(const std::string &path,tape::Bytes &data);

/** @brief Samostatný výběr nahrávky před vytvořením dokumentu.
 * @invariant Objekt má stabilní adresu od otevření po uzavření prohlížeče.
 * Pouze hlavní vlákno mění stav dialogu. Mezi spuštěním a převzetím ověření
 * patří obsah source a original pracovnímu vláknu. Zdroj i relace zůstávají na disku beze změny. */
struct SessionPicker {
    tape::SessionFile file; /**< Vlastní snímek manifestu. Jméno slouží pouze jako návrh pro dialog, čtení vyžaduje potvrzení. */
    uint64_t host=0; /**< Cílové okno, UINT64_MAX žádá nové okno. */
    Transfer source; /**< Ověřená pracovní kopie WAV, po úspěchu přebírá volající. */
    tape::Bytes original; /**< Původní kontejner při převodu do WAV, jinak prázdný. */
    std::string path; /**< Uživatelská cesta k manifestu, zobrazí se v dialogu. */
    std::string error; /**< Chyba posledního výběru, platná na hlavním vlákně. */
    bool accepted=false; /**< Pravda pouze po ověření metadat a otisku nahrávky. */

    /** @brief Odvolá případné čtení i převod a vyčká na konec používání členů. */
    ~SessionPicker();
    /** @brief Přečte a ověří relaci bez přístupu ke zvuku. Název z verze 3 ponechá pro dialog.
     * @param name Vypůjčená cesta k manifestu UTF-8.
     * @param owner Stabilní klíč okna pro výsledek.
     * @return Prázdný řetězec při úspěchu, jinak popis chyby.
     * @pre Nová instance na hlavním vlákně. Při chybě dialog nezobrazovat.
     * @throws std::bad_alloc Při nedostatku paměti. */
    std::string open(const std::string &name,uint64_t owner);
    /** @brief Obslouží dialog a čekající úlohy včetně výběru souboru.
     * @param window Živé okno vlastníka.
     * @param prefs Předvolby, prohlížeč může změnit záložky a složky.
     * @param cancel Požadavek ukončit práci i při zániku vlastníka.
     * @return True po ukončení. Jen při accepted lze převzít výsledek. Po chybě nabízí jiný soubor.
     * @pre Hlavní vlákno, aktivní okno ImGui. Volat do ukončení dialogu. */
    bool draw(SDL_Window *window,Preferences &prefs,bool cancel);
private:
    tape::Progress progress; /**< Atomické zrušení dekodéru. */
    std::future<std::string> checking; /**< Výsledek importu a kontroly SHA-256. */
    bool stopped=false; /**< Požadavek ukončit dialog po uvolnění zdrojů. */
    /** @brief Dekóduje případný jiný kontejner a porovná celou pracovní kopii.
     * @pre Pracovní vlákno po úspěšném přenosu. Žádné souběžné přístupy ke zdroji.
     * @return Prázdný text jen při shodě WAV, jinak chyba importu nebo otisku.
     * @post Při úspěchu je v source pracovní WAV. Vstup jiného typu vlastní original.
     * @throws std::exception Chybu alokace nebo dekodéru převezme draw. */
    std::string verify();
};

/**
 * @file tape_switcher.hpp
 * @brief Dialog Switch tape pro přechod mezi otevřenými páskami.
 */
#pragma once
#include "tape_session.hpp"
#include "imgui.h"
#include <cstdint>
#include <memory>
#include <vector>

/** @brief Vyhledávání mezi otevřenými páskami jedné instance na hlavním vlákně.
 * @invariant Dotaz je ukončen nulou, vybraná identita neuchovává ukazatel do seznamu.
 * Při opětovném otevření se filtr zahodí a vybere se páska volajícího okna. */
struct TapeSwitcher {
    char query[512]={}; /**< Dočasný filtr absolutní cesty v UTF-8. */
    uint64_t selected=0; /**< Stabilní identita aktuální shody, nula při prázdném seznamu. */
    bool refocus=false; /**< Po přepnutí zaškrtávátka znovu aktivovat pole filtru. */
    bool modified=false; /**< Omezit výpis na neuložené pásky. */

    /** @brief Přesměruje šipky z jednořádkového filtru na seznam.
     * @param data Událost historie ImGui s vypůjčeným ukazatelem na posun typu int.
     * @pre Platný kontext během InputTextWithHint, UserData ukazuje na lokální posun.
     * @return Vždy nula. Zapíše směr kroku, text nemění. */
    static int arrows(ImGuiInputTextCallbackData *data) {
        *static_cast<int *>(data->UserData)=data->EventKey==ImGuiKey_UpArrow ? -1 : 1;
        return 0;
    }

    /** @brief Vykreslí přepínač na kořeni vlastníka, bez zásahu do dat nebo historie.
     * @param open Jednorázová žádost o otevření.
     * @param current Index zobrazené pásky nebo velikost seznamu v prázdném okně.
     * @param tapes Vypůjčené dokumenty se stabilními identitami po dobu volání.
     * @pre Hlavní vlákno uvnitř snímku ImGui.
     * @return Index potvrzené pásky, jinak velikost seznamu i při zrušení nebo chybějící shodě. */
    size_t draw(bool open,size_t current,const std::vector<std::unique_ptr<Tape>> &tapes);
};

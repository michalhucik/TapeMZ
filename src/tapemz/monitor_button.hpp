/**
 * @file monitor_button.hpp
 * @brief Společné ovládání příposlechu pro přehrávač, záznam a nastavení: tlačítko, stav a hlasitost.
 */
#pragma once
#include "audio_line.hpp"
#include "uikit/IconsLucide.h"
#include "uikit/toolbar.hpp"
#include "uikit/ui_widgets.h"
#include <imgui.h>
#include <libintl.h>

namespace audio {
/** @brief Popíše skutečný stav příposlechu, protože tlačítko ukazuje jen přání.
 * @param session Relace linky, pouze vypůjčená. @return Vypůjčený překlad platný do změny jazyka. */
inline const char *monitorStatus(const Session &session) {
    return !session.monitorOn() ? gettext("Monitoring is off.") : session.monitor.active() ?
        gettext("Monitoring is on.") : gettext("Monitoring is on, but nothing is playing.");
}

/** @brief Nakreslí tlačítko Monitor. Stav nemění, stisk předá volající své obsluze příposlechu.
 * Svítí podle Session::monitorOn() a zapnuté jde vypnout vždy, v bublině je pak i monitorStatus().
 * @param session Relace linky, pouze vypůjčená.
 * @param owner Identifikátor volajícího z claim().
 * @param compact Zobrazit pouze ikonu.
 * @param blocked Přeložený důvod, proč teď nejde zapnout, nebo NULL. Obsazenou linku pozná tlačítko samo.
 * @return True po stisku, žádaný stav je pak opačný k Session::monitorOn(). Poslední položkou je tlačítko.
 * @pre Hlavní vlákno uvnitř okna. */
inline bool monitorButton(const Session &session,const void *owner,bool compact,const char *blocked=nullptr) {
    const bool on=session.monitorOn();
    if (!blocked && !session.mayMonitor(owner)) blocked=gettext("The line to the computer is already in use.");
    if (on) ImGui::PushStyleColor(ImGuiCol_Text,UI_COL_ACCENT_TEXT);
    const bool pressed=tapeui::tool(ICON_LC_EAR,gettext("Monitor"),on || !blocked,compact,nullptr,blocked);
    if (on) ImGui::PopStyleColor();
    if (on && ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s",gettext("Monitor"),monitorStatus(session));
    return pressed;
}

/** @brief Nejmenší logická šířka posuvníku hlasitosti příposlechu, užší by přetekl. */
constexpr float monitorVolumeWidth=UI_SLIDER_TRACK_MIN_W+UI_SLIDER_VALUE_GAP+UI_SLIDER_VALUE_MIN_W;

/** @brief Nakreslí posuvník hlasitosti příposlechu a změnu hned uplatní. Hodnota se neukládá.
 * @param session Relace linky, pouze vypůjčená.
 * @param width Šířka v pixelech, -1 pro zbytek řádku. Posuvník je poslední položkou.
 * @pre Hlavní vlákno uvnitř okna. */
inline void monitorVolume(Session &session,float width) {
    float level=session.monitorGain*100;
    ImGui::SetNextItemWidth(width);
    if (ui_slider_float("##monitorVolume",&level,0,100,"%.0f %%",25)) session.setMonitorGain(level/100);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",gettext("Monitoring volume"));
}
}

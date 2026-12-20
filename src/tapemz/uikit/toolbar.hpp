/** @file toolbar.hpp
 * @brief Společné prvky pro nástrojové lišty a ovládání kazety. */
#pragma once
#include "ui_scale.h"
#include "ui_tokens.h"
#include <cmath>

namespace tapeui {
/** @brief Přepočítá logickou délku na zaokrouhlené pixely aktivního okna.
 * @param value Délka při měřítku 100 %.
 * @return Délka z ui_px(), tedy stejně zaokrouhlená jako v uikitu. Volat během snímku. */
inline float px(float value) {
    return ui_px(value);
}

/** @brief Změří tlačítko nástrojové lišty pro rozhodnutí o zalomení řádku.
 * @param label Platný vypůjčený popisek.
 * @param compact Zobrazit pouze ikonu.
 * @return Šířka tlačítka v pixelech při aktuálním písmu a měřítku.
 * @pre Aktivní snímek ImGui se stejným písmem jako při volání tool(). */
inline float toolWidth(const char *label,bool compact=false) {
    return compact ? px(UI_CONTROL_H) : px(48)+ImGui::CalcTextSize(label).x;
}

/** @brief Vykreslí ovládací prvek lišty se symbolem Lucide a přístupným popisem.
 * @param icon Vypůjčený glyf ikony, v rámci řádku jednoznačný.
 * @param label Text tlačítka a nápovědy, platný po dobu volání.
 * @param enabled Zda povolit aktivaci.
 * @param compact Zobrazit pouze ikonu.
 * @param keys Zkratka do závorky v bublině, například "Ctrl+S", nebo NULL.
 * @param why Přeložený důvod, proč je tlačítko zakázané, nebo NULL. U povoleného se nepoužije.
 * @return True při aktivaci myší nebo klávesnicí. Neaktivní prvek zůstává čitelný.
 * @pre Aktivní okno ImGui ve vlákně rozhraní. */
inline bool tool(const char *icon,const char *label,bool enabled=true,bool compact=false,
                 const char *keys=nullptr,const char *why=nullptr) {
    const float h=px(UI_CONTROL_H);
    const auto at=ImGui::GetCursorScreenPos();
    const float width=toolWidth(label,compact);
    ImGui::PushID(icon);
    ImGui::BeginDisabled(!enabled);
    bool pressed=ImGui::Button("##action",{width,h});
    auto dl=ImGui::GetWindowDrawList();
    ImGui::PushFont(nullptr,19);
    auto size=ImGui::CalcTextSize(icon);
    dl->AddText({at.x+std::round(((compact ? h : px(40))-size.x)*.5f),
                 at.y+px(2)+std::round((h-size.y)*.5f)},ImGui::GetColorU32(ImGuiCol_Text),icon);
    ImGui::PopFont();
    if (!compact) dl->AddText({at.x+px(36),at.y+std::round((h-ImGui::GetFontSize())*.5f)},
                              ImGui::GetColorU32(ImGuiCol_Text),label);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s%s%s%s%s%s",label,keys ? " (" : "",keys ? keys : "",keys ? ")" : "",
                          !enabled && why ? "\n" : "",!enabled && why ? why : "");
    ImGui::PopID();
    return pressed;
}

} // namespace tapeui

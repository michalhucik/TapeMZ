/**
 * @file literal.hpp
 * @brief Výběr názvů souborů a míst, které mohou obsahovat oddělovače identifikátorů ImGui.
 */
#pragma once
#include <imgui.h>
#include <cstring>

namespace tapeui {
/**
 * @brief Tlačítko s doslovným názvem adresáře včetně znaků ## a procent.
 * @param label Platný vypůjčený popisek UTF-8. Nemění se.
 * @param width Maximální šířka v pixelech, alespoň jeden pixel.
 * @return True při aktivaci. Příliš dlouhý text se ořízne a ukáže celý v nápovědě.
 * @pre Aktivní okno ImGui s jedinečným zásobníkem ID v hlavním vlákně.
 * @post Posledním prvkem je tlačítko, je možné vyhodnotit i pravé tlačítko myši.
 */
inline bool pathButton(const char *label,float width) {
    auto padding=ImGui::GetStyle().FramePadding;
    float desired=ImGui::CalcTextSize(label).x+padding.x*2;
    float actual=desired<width ? desired : width;
    const bool pressed=ImGui::Button("##pathPart",{actual,ImGui::GetFrameHeight()});
    if (ImGui::IsItemVisible()) {
        auto a=ImGui::GetItemRectMin(), b=ImGui::GetItemRectMax();
        auto draw=ImGui::GetWindowDrawList();
        draw->PushClipRect(a,b,true);
        draw->AddText({a.x+padding.x,a.y+padding.y},ImGui::GetColorU32(ImGuiCol_Text),label);
        draw->PopClipRect();
        if (desired>actual && ImGui::IsItemHovered()) ImGui::SetTooltip("%s",label);
    }
    return pressed;
}

/**
 * @brief Vykreslí volbu včetně dvojic a trojic znaků # v uživatelském názvu.
 * @param label Platný vypůjčený popisek UTF-8 zakončený nulou.
 * @param selected Příznak zvýraznění aktuální položky.
 * @param flags Příznaky předávané ImGui::Selectable.
 * @param size Rozměry řádku, výchozí využijí volnou šířku.
 * @return True při aktivaci řádku, jinak false. Text ani výběr nemění.
 * @pre Aktivní snímek na hlavním vlákně a vlastní zásobník ID pro daný řádek.
 * @post Posledním prvkem zůstane volba včetně možnosti dotazu na stav ukazatele.
 */
inline bool literalChoice(const char *label,bool selected=false,ImGuiSelectableFlags flags=0,
                          ImVec2 size=ImVec2(0,0)) {
    if (!std::strstr(label,"##")) return ImGui::Selectable(label,selected,flags,size);
    const auto at=ImGui::GetCursorScreenPos();
    if (size.y==0) size.y=ImGui::GetTextLineHeight();
    const bool pressed=ImGui::Selectable("##literal",selected,flags,size);
    if (ImGui::IsItemVisible())
        ImGui::GetWindowDrawList()->AddText(at,ImGui::GetColorU32(ImGuiCol_Text),label);
    return pressed;
}
}

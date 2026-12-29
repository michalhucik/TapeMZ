/**
 * @file settings_controls.cpp
 * @brief Kreslení společných prvků dialogu nastavení a rozvržení podle dostupné šířky.
 */
#include "settings_controls.hpp"
#include "preferences.hpp"
#include "uikit/toolbar.hpp"
#include "uikit/ui_form.h"
#include <SDL3/SDL.h>
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <libintl.h>
#include <string>
#include <string_view>
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
/** @brief Přeloží text jedním voláním gettext. */
#define _(s) gettext(s)
namespace ui=ImGui;
using tapeui::px;

/** @brief Šířka společného sloupce popisků všech oddílů dialogu.
 * @pre Hlavní vlákno uvnitř okna s písmem dialogu. @return Šířka v pixelech včetně mezery před polem. */
static float labelWidth() {
    float width=px(88);
    for (auto label:{_("Language"),_("UI scale"),_("Encoding"),_("Output to computer"),_("Output level"),
                     _("Input from computer"),_("Left"),_("Right"),_("Listening device")})
        width=std::max(width,ui::CalcTextSize(label).x+px(12));
    return width;
}

void settingsRow(const char *label) {
    const float width=labelWidth();
    ui::PushStyleVar(ImGuiStyleVar_FramePadding,{px(8),(px(UI_CONTROL_H)-ui::GetFontSize())*.5f});
    ui::AlignTextToFramePadding();
    ui::PopStyleVar();
    ui::TextUnformatted(label);
    if (ui::GetContentRegionAvail().x>=width+px(140)) ui::SameLine(width);
    ui::SetNextItemWidth(-1);
}

float settingsIndent() {
    const float width=labelWidth();
    return ui::GetContentRegionAvail().x>width+px(300) ? width : 0;
}

void settingsOption(const char *label,bool &value,bool hint) {
    ui::PushStyleVar(ImGuiStyleVar_FramePadding,{px(4),std::max(0.f,(px(18)-ui::GetFontSize())*.5f)});
    ui::PushStyleVar(ImGuiStyleVar_FrameRounding,px(4));
    ui::PushStyleVar(ImGuiStyleVar_ItemInnerSpacing,{px(8),px(4)});
    const auto width=ui::GetContentRegionAvail().x-ui::GetFrameHeight()-ui::GetStyle().ItemInnerSpacing.x-(hint ? px(26) : 0);
    std::string wrapped;
    const auto end=label+SDL_strlen(label);
    for (auto line=label;line<end;) {
        const auto next=ui::GetFont()->CalcWordWrapPosition(ui::GetFontSize(),line,end,std::max(width,ui::GetFontSize()));
        if (next<=line) { wrapped+=line; break; }
        wrapped.append(line,next);
        line=next;
        while (line<end && *line==' ') ++line;
        if (line<end) wrapped+='\n';
    }
    wrapped+="###";
    wrapped+=label;
    ui::Checkbox(wrapped.c_str(),&value);
    ui::PopStyleVar(3);
}

/**
 * @brief Nakreslí drobnou značku jazyka do obdélníku 14 × 9 jednotek rozhraní.
 * @param draw Seznam příkazů aktivního okna, platný po dobu volání.
 * @param p Levý horní roh značky v souřadnicích obrazovky.
 * @param code Kód katalogu podle Preferences::languages. Neznámý kód ponechá místo prázdné.
 * @pre Aktivní snímek ImGui na vlákně GUI, aktuální měřítko společné s textem.
 * @post Přidá pouze vektorové příkazy. Nepotřebuje texturu a nemění kurzor ani ořez po návratu.
 */
static void languageFlag(ImDrawList &draw,ImVec2 p,std::string_view code) {
    const float w=px(14),h=px(9);
    const auto at=[&](float x,float y){return ImVec2{p.x+w*x,p.y+h*y};};
    const auto rect=[&](float x,float y,float a,float b,ImU32 c){draw.AddRectFilled(at(x,y),at(a,b),c);};
    constexpr ImU32 white=IM_COL32_WHITE,red=IM_COL32(213,28,44,255),blue=IM_COL32(0,59,132,255);
    const auto stripes=[&](ImU32 a,ImU32 b,ImU32 c) {
        rect(0,0,1,1,a);
        rect(0,1.f/3,1,1,b);
        rect(0,2.f/3,1,1,c);
    };
    if (code=="auto") {
        const auto center=at(.5f,.5f);
        const auto ink=UI_COL_TEXT_SECONDARY;
        draw.AddCircle(center,h*.5f,ink,0,px(1));
        draw.AddEllipse(center,{h*.21f,h*.5f},ink,0,0,px(1));
        draw.AddLine({center.x-h*.5f,center.y},{center.x+h*.5f,center.y},ink,px(1));
    } else if (code=="cs" || code=="pl") {
        rect(0,0,1,1,red);
        rect(0,0,1,.5f,white);
        if (code=="cs") draw.AddTriangleFilled(p,at(.5f,.5f),at(0,1),blue);
    } else if (code=="de") stripes(IM_COL32_BLACK,red,IM_COL32(255,204,0,255));
    else if (code=="es") {
        rect(0,0,1,1,red);
        rect(0,.25f,1,.75f,IM_COL32(255,196,0,255));
        rect(.24f,.4f,.33f,.63f,red);
    } else if (code=="fr" || code=="it") {
        rect(0,0,1,1,white);
        rect(0,0,1.f/3,1,code=="fr" ? blue : IM_COL32(0,146,70,255));
        rect(2.f/3,0,1,1,red);
    } else if (code=="ja") {
        rect(0,0,1,1,white);
        draw.AddCircleFilled(at(.5f,.5f),h*.3f,red);
    } else if (code=="nl") stripes(red,white,blue);
    else if (code=="sk") {
        stripes(white,blue,red);
        rect(.19f,.22f,.48f,.65f,white);
        rect(.24f,.27f,.43f,.62f,red);
        draw.AddTriangleFilled(at(.19f,.6f),at(.48f,.6f),at(.33f,.8f),blue);
    } else if (code=="uk") {
        rect(0,0,1,1,IM_COL32(255,215,0,255));
        rect(0,0,1,.5f,IM_COL32(0,87,183,255));
    } else if (code=="en") {
        draw.PushClipRect(p,at(1,1),true);
        rect(0,0,1,1,blue);
        for (auto color:{white,red}) {
            float t=color==red ? .1f : .23f;
            draw.AddLine(p,at(1,1),color,h*t);
            draw.AddLine(at(0,1),at(1,0),color,h*t);
            rect(0,.5f-t,1,.5f+t,color);
            rect(.5f-t*h/w,0,.5f+t*h/w,1,color);
        }
        draw.PopClipRect();
    }
}

int settingsChoice(const char *id,const char *const *names,int count,int selected,bool languages) {
    auto &draw=*ui::GetWindowDrawList();
    const auto p=ui::GetCursorScreenPos();
    const float w=ui::CalcItemWidth(),h=px(UI_CONTROL_H),text=ui::GetFontSize();
    ui::PushStyleVar(ImGuiStyleVar_FramePadding,{px(8),(h-text)*.5f});
    ui::PushStyleColor(ImGuiCol_FrameBg,UI_COL_CARD);
    bool open=ui::BeginCombo(id,"",ImGuiComboFlags_NoArrowButton|ImGuiComboFlags_HeightLarge);
    float x=p.x+px(8);
    const float y=p.y+h*.5f;
    if (languages) {
        languageFlag(draw,{x,std::floor(y-px(9)*.5f)},Preferences::languages[selected]);
        x+=px(22);
    }
    const float arrow=p.x+w-px(14);
    draw.PushClipRect(p,{arrow-px(7),p.y+h},true);
    draw.AddText({x,std::floor(y-text*.5f)},UI_COL_TEXT,names[selected]);
    draw.PopClipRect();
    draw.AddLine({arrow-px(4),y-px(2)},{arrow,y+px(2)},UI_COL_TEXT_SECONDARY,px(1.5f));
    draw.AddLine({arrow,y+px(2)},{arrow+px(4),y-px(2)},UI_COL_TEXT_SECONDARY,px(1.5f));
    if (open) {
        const int original=selected;
        for (int i=0;i<count;++i) {
            auto pos=ui::GetCursorScreenPos();
            ui::PushID(i);
            if (ui::Selectable("##choice",i==original,0,{0,text})) selected=i;
            if (languages) {
                languageFlag(*ui::GetWindowDrawList(),{pos.x,pos.y+std::floor((text-px(9))*.5f)},Preferences::languages[i]);
                pos.x+=px(22);
            }
            ui::GetWindowDrawList()->AddText(pos,UI_COL_TEXT,names[i]);
            ui::PopID();
            if (i==original) ui::SetItemDefaultFocus();
#ifdef TAPEMZ_UI_PROBE
            const char *wanted=SDL_getenv("TAPEMZ_CHOOSE");
            if (languages && wanted && !SDL_strcmp(wanted,Preferences::languages[i])) probeItem("choice");
            if (!languages && i==1) probeItem("choiceSecond");
#endif
        }
        ui::EndCombo();
    }
#ifdef TAPEMZ_UI_PROBE
    else if (languages) probeItem("language");
#endif
    ui::PopStyleColor();
    ui::PopStyleVar();
    return selected;
}

void settingsSection(const char *label) {
    ui::PushFont(nullptr,ui::GetStyle().FontSizeBase*.85f);
    ui::PushStyleColor(ImGuiCol_Text,UI_COL_TEXT_SECONDARY);
    ui::PushStyleVar(ImGuiStyleVar_SeparatorTextPadding,{px(0),px(3)});
    ui::PushStyleVar(ImGuiStyleVar_SeparatorTextBorderSize,px(1));
    ui::SeparatorText(label);
    ui::PopStyleVar(2);
    ui::PopStyleColor();
    ui::PopFont();
}

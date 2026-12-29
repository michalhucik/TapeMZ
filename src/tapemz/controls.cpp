/** @file controls.cpp
 * @brief Prvky pracovních panelů složené z uikitu: formulář, tlačítko, zaškrtávátko a rozbalovací oddíl. */
#include <cstdarg>
#include "controls.hpp"
#include "uikit/IconsLucide.h"
#include "uikit/ui_table_tool.h"
#include "uikit/ui_widgets.h"
#include <imgui_internal.h>
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace controls {
using tapeui::px;

/** @brief Nejdelší popisek jednoho formuláře a snímek, ve kterém se kreslil. */
struct Remembered {
    std::string label; /**< Nejdelší popisek minulého snímku. */
    int frame=-1; /**< Pořadí snímku podle ImGui. */
};
static std::unordered_map<ImGuiID,Remembered> remembered; /**< Podle identity formuláře, jen hlavní vlákno. */
static Form *opened=nullptr; /**< Otevřený formulář, uikit je nevnořuje. */

/** @brief Vrátí delší ze dvou popisků podle šířky současným písmem. @param a První. @param b Druhý. @return a nebo b. */
static const char *longer(const char *a,const char *b) {
    return ui::CalcTextSize(a).x<ui::CalcTextSize(b).x ? b : a;
}

Form::Form(const char *name,std::initializer_list<const char *> labels) : id(ui::GetID(name)) {
    const char *longest="";
    for (auto label:labels) longest=longer(longest,label);
    const auto &last=remembered[id];
    if (last.frame>=ui::GetFrameCount()-1) longest=longer(longest,last.label.c_str());
    // Bez zkušenosti z minulého snímku a bez popisků se sloupec odhadne, jinak by popisky v prvním snímku chyběly.
    if (!*longest) longest="MMMMMMMMMMMM";
    open=ui_form_begin(name,&longest,1);
    if (open) opened=this;
}

Form::~Form() {
    if (!open) return;
    remembered[id]={std::move(widest),ui::GetFrameCount()};
    ui_form_end();
    opened=nullptr;
}

Scope::Scope(const char *name) { ui::PushID(name); }

Scope::~Scope() { ui::PopID(); }

void row(const char *label) {
    if (!opened) {
        // Mimo formulář zůstane popisek nad prvkem, aby se pole poznalo.
        ui::TextUnformatted(label);
        ui::SetNextItemWidth(std::min(ui::GetContentRegionAvail().x,px(fieldWidth)));
        return;
    }
    if (ui::CalcTextSize(opened->widest.c_str()).x<ui::CalcTextSize(label).x) opened->widest=label;
    ui_form_row(label);
    ui::SetNextItemWidth(std::min(ui_form_control_width(),px(fieldWidth)));
}

void line() {
    if (opened) ui_form_row_wide();
}

void commands() {
    ui_gap(UI_ROW_GAP);
    line();
}

void section(const char *caption) {
    if (opened) {
        ui_form_section(caption);
        return;
    }
    ui_gap(UI_GROUP_GAP);
    if (!ui_form_begin("section",nullptr,0)) return;
    ui_form_section(caption);
    ui_form_end();
}

void hint(const char *text) {
    if (opened) ui_form_hint(text);
    else note(text);
}

void note(const char *text) {
    line();
    ui::PushStyleColor(ImGuiCol_Text,UI_COL_TEXT_SECONDARY);
    ui::TextWrapped("%s",text);
    ui::PopStyleColor();
}

void secondary(const char *format,...) {
    va_list args;
    va_start(args,format);
    ui::TextColoredV(ui::ColorConvertU32ToFloat4(UI_COL_TEXT_SECONDARY),format,args);
    va_end(args);
}

void problem(const char *text) {
    line();
    ui::PushStyleColor(ImGuiCol_Text,UI_COL_RED_TEXT);
    ui::TextWrapped("%s",text);
    ui::PopStyleColor();
}

bool beside(const char *label,bool box) {
    const auto &style=ui::GetStyle();
    const float extra=box ? px(UI_CHECKBOX_SIZE)+px(UI_ROW_GAP) : 2*px(UI_BUTTON_PAD_X);
    const float edge=ui::GetCursorScreenPos().x+ui::GetContentRegionAvail().x;
    if (ui::GetItemRectMax().x+style.ItemSpacing.x+ui::CalcTextSize(label,nullptr,true).x+extra>edge) return false;
    ui::SameLine();
    return true;
}

bool action(const char *label,en_UI_BUTTON kind) {
    const float width=ui::GetContentRegionAvail().x;
    const float wrap=width-2*px(UI_BUTTON_PAD_X);
    if (wrap<=0 || ui::CalcTextSize(label,nullptr,true).x<=wrap) return ui_button(label,kind);
    const auto size=ui::CalcTextSize(label,nullptr,true,wrap);
    ui::PushID(label);
    const bool pressed=ui_button_ex("##action",kind,{width,size.y+px(UI_ROW_GAP)},0);
    ui::PopID();
    const auto pos=ui::GetItemRectMin();
    const auto color=kind==UI_BUTTON_PRIMARY || kind==UI_BUTTON_DANGER ? UI_COL_ON_ACCENT : UI_COL_TEXT;
    ui::GetWindowDrawList()->AddText(ui::GetFont(),ui::GetFontSize(),{pos.x+px(UI_BUTTON_PAD_X),pos.y+px(UI_ROW_GAP)*.5f},
                                     ui::GetColorU32(ImU32(color)),label,ui::FindRenderedTextEnd(label),wrap);
    return pressed;
}

bool check(const char *label,bool *value) {
    const float side=px(UI_CHECKBOX_SIZE)+px(UI_ROW_GAP);
    const float width=ui::GetContentRegionAvail().x-side;
    if (width<=0 || ui::CalcTextSize(label).x<=width) return ui_checkbox(label,value);
    const auto size=ui::CalcTextSize(label,nullptr,false,width);
    ui::PushID(label);
    ui::BeginGroup();
    bool pressed=ui_checkbox("##box",value);
    ui::SameLine(0,px(UI_ROW_GAP));
    const auto pos=ui::GetCursorScreenPos();
    const float top=std::floor((px(UI_CONTROL_H)-ui::GetFontSize())*.5f);
    // Text je druhá plocha téhož pole, klávesnice má jednu zastávku na čtverečku.
    ui::PushItemFlag(ImGuiItemFlags_NoNav|ImGuiItemFlags_NoTabStop,true);
    if (ui::InvisibleButton("##text",{width,std::max(px(UI_CONTROL_H),size.y+2*top)})) {
        *value=!*value;
        pressed=true;
    }
    ui::PopItemFlag();
    ui::GetWindowDrawList()->AddText(ui::GetFont(),ui::GetFontSize(),{pos.x,pos.y+top},
                                     ui::GetColorU32(ImGuiCol_Text),label,nullptr,width);
    ui::EndGroup();
    ui::PopID();
    return pressed;
}

bool option(const char *label,bool *value) {
    if (opened) ui_form_row_nolabel();
    return check(label,value);
}

bool also(const char *label,bool *value) {
    return beside(label,true) ? check(label,value) : option(label,value);
}

bool choice(const char *label,int *value,const char *const *names,int count) {
    row(label);
    ui::PushID(label);
    const bool changed=ui_combo("##choice",value,names,count);
    ui::PopID();
    return changed;
}

bool stepper(const char *label,int *value,int min,int max,int step,const char *range) {
    row(label);
    ui::PushID(label);
    const bool changed=ui_stepper_int("##stepper",value,min,max,step,range);
    ui::PopID();
    return changed;
}

bool number(const char *label,unsigned *value,unsigned max) {
    row(label);
    ui::PushID(label);
    const bool changed=ui_dec_field("##number",value,max);
    ui::PopID();
    return changed;
}

bool pair(const char *label,int *first,int *second,int min,int max) {
    row(label);
    ui::PushID(label);
    bool changed=false;
    for (auto value:{first,second}) {
        if (value!=first) ui::SameLine();
        ui::PushID(value==first ? 0 : 1);
        auto next=(unsigned)std::max(*value,0);
        if (ui_dec_field("##number",&next,(unsigned)max)) {
            *value=std::max((int)next,min);
            changed=true;
        }
        ui::PopID();
    }
    ui::PopID();
    return changed;
}

bool slider(const char *label,float *value,float min,float max,const char *format,float reset) {
    row(label);
    ui::PushID(label);
    const bool changed=ui_slider_float("##slider",value,min,max,format,reset);
    ui::PopID();
    return changed;
}

bool hex(const char *label,unsigned *value,int digits) {
    row(label);
    ui::PushID(label);
    const bool changed=ui_hex_field("##hex",value,digits);
    ui::PopID();
    return changed;
}

bool text(const char *label,char *buffer,size_t size,const char *placeholder) {
    row(label);
    // Skrytý popisek v identitě pole, aby ho našlo i proklikávání.
    return ui::InputTextWithHint((std::string("##")+label).c_str(),placeholder ? placeholder : "",buffer,size);
}

void level(const char *label,float peak,float hold) {
    row(label);
    levelBar(peak,hold);
}

void levelBar(float peak,float hold) {
    ui::ProgressBar(peak,{0,0},"");
    if (hold<=0) return;
    const auto lo=ui::GetItemRectMin(),hi=ui::GetItemRectMax();
    const float width=std::max(1.f,px(2)),x=lo.x+std::floor((hi.x-lo.x-width)*std::min(hold,1.f));
    // Kladná mez S16 je 32767 z 32768.
    const auto color=hold>=32767/32768.f ? UI_COL_RED : UI_COL_TEXT;
    ui::GetWindowDrawList()->AddRectFilled({x,lo.y},{x+width,hi.y},ui::GetColorU32(ImU32(color)));
}

bool fold(const char *label,bool unfolded) {
    line();
    const float height=px(UI_CONTROL_H);
    ui::PushStyleVar(ImGuiStyleVar_FramePadding,{0,std::floor((height-ui::GetFontSize())*.5f)});
    // Stav, klávesy a identitu drží uzel ImGui, kreslí se jen vlastní vzhled.
    for (auto color:{ImGuiCol_Text,ImGuiCol_Header,ImGuiCol_HeaderHovered,ImGuiCol_HeaderActive}) ui::PushStyleColor(color,0);
    const bool expanded=ui::TreeNodeEx(label,ImGuiTreeNodeFlags_SpanAvailWidth|ImGuiTreeNodeFlags_FramePadding|
        ImGuiTreeNodeFlags_NoTreePushOnOpen|(unfolded ? ImGuiTreeNodeFlags_DefaultOpen : 0));
    ui::PopStyleColor(4);
    ui::PopStyleVar();
    const auto lo=ui::GetItemRectMin(),hi=ui::GetItemRectMax();
    const auto draw=ui::GetWindowDrawList();
    if (ui::IsItemHovered()) draw->AddRectFilled(lo,hi,ui::GetColorU32(ImU32(UI_COL_RAISED)),px(UI_RADIUS_CONTROL));
    const float icon=px(16),middle=std::floor((lo.y+hi.y)*.5f);
    ui_draw_icon(draw,{lo.x,middle-icon*.5f},icon,expanded ? ICON_LC_CHEVRON_DOWN : ICON_LC_CHEVRON_RIGHT,
                 ui::GetColorU32(ImU32(UI_COL_TEXT_SECONDARY)));
    const char *end=ui::FindRenderedTextEnd(label);
    const float left=lo.x+icon+px(UI_ROW_GAP);
    draw->PushClipRect(lo,hi,true);
    draw->AddText({left,std::floor(middle-ui::GetFontSize()*.5f)},ui::GetColorU32(ImGuiCol_Text),label,end);
    draw->PopClipRect();
    const float from=left+ui::CalcTextSize(label,end).x+px(UI_FORM_SECTION_LINE_GAP);
    if (from<hi.x) draw->AddLine({from,middle},{hi.x,middle},ui::GetColorU32(ImU32(UI_COL_BORDER)),std::max(1.f,px(UI_BORDER_W)));
    return expanded;
}
}

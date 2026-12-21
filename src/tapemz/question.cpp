/** @file question.cpp
 * @brief Dotazy TapeMZ! a poloha a klávesy ostatních modálních oken. */
#include "question.hpp"
#include "dialogs/dialogs_imgui.h"
#include "uikit/toolbar.hpp"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <imgui.h>
#include <imgui_internal.h>
#include "uikit/i18n.h"
#include "uikit/ui_fonts.h"
#include "uikit/ui_form.h"
#include "uikit/ui_scale.h"
#include "uikit/ui_tokens.h"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#include <SDL3/SDL_stdinc.h>
#endif

namespace question {
namespace ui = ImGui;
using tapeui::px;

static ImGuiWindow *top=nullptr; /**< Nejvyšší otevřené okno na konci předchozího snímku, jen k porovnání. */
static bool editing=false; /**< Na konci předchozího snímku bylo aktivní pole nebo jiný prvek. */
static bool asked=false; /**< Kurzor klávesnice zapnul dotaz a po jeho zavření se má vrátit. */
static bool before=false; /**< Viditelnost kurzoru klávesnice, dokud nebylo otevřené žádné okno. */

void beforeFrame() {
    auto &g=*ui::GetCurrentContext();
    top=g.OpenPopupStack.empty() ? nullptr : g.OpenPopupStack.back().Window;
    editing=g.ActiveId!=0;
    if (!g.OpenPopupStack.empty()) return;
    if (std::exchange(asked,false)) ui::SetNavCursorVisible(before);
    else before=g.NavCursorVisible;
}

bool escape() {
    return !editing && top && top==ui::GetCurrentWindow()->RootWindow && ui::IsKeyPressed(ImGuiKey_Escape,false);
}

void open(const char *title) {
    mzdisk_dlg_focus_host();
    ui::OpenPopup(title);
}

void place(float width) {
    const auto owner=ui::GetCurrentWindow()->RootWindow;
    ui::SetNextWindowViewport(owner->ViewportId);
    ui::SetNextWindowPos({owner->Pos.x+std::floor(owner->Size.x*.5f),owner->Pos.y+std::floor(owner->Size.y*.5f)},
                         ImGuiCond_Appearing,{.5f,.5f});
    if (width>0) {
        width=std::min(width,owner->Size.x*.94f);
        ui::SetNextWindowSizeConstraints({width,0},{width,FLT_MAX});
    }
}

void defaultChoice() {
    asked=true;
    ui::SetItemDefaultFocus();
    ui::SetNavCursorVisible(true);
}

float footerHeight(const char *accept,const char *cancel) {
    const float gap=ui_px(UI_ROW_GAP);
    float width=ui::CalcTextSize(cancel ? cancel : _("Cancel")).x+ui_px(UI_FOOTER_BUTTON_PAD_W);
    if (accept) width+=gap+ui::CalcTextSize(accept).x+ui_px(UI_FOOTER_BUTTON_PAD_W);
    // Stejné pravidlo jako v patičce: popisky, které se nevejdou vedle sebe, jdou pod sebe.
    const int rows=accept && width>ui::GetContentRegionAvail().x ? 2 : 1;
    return 2*ui_px(UI_GROUP_GAP)+ui_px(UI_BORDER_W)+rows*ui_px(UI_CONTROL_H)+(rows-1)*gap+1;
}

void beginBody(const char *accept) {
    // Výška obsahu je známá až v dalším snímku a výška okna o snímek později. Do té doby zůstane okno skryté,
    // jinak by se vystředilo podle neúplné výšky.
    const auto window=ui::GetCurrentWindow();
    if (window->Appearing) window->HiddenFramesCannotSkipItems=std::max<int>(window->HiddenFramesCannotSkipItems,2);
    const float around=ui::GetCursorPosY()+ui::GetStyle().WindowPadding.y; // Titulek a oba okraje okna.
    const float room=ui::GetWindowViewport()->Size.y*.93f-around-footerHeight(accept);
    ui::SetNextWindowSizeConstraints({0,0},{FLT_MAX,std::max(room,ui::GetFrameHeight())});
    ui::BeginChild("##body",{0,0},ImGuiChildFlags_AutoResizeY|ImGuiChildFlags_AlwaysAutoResize);
}

/** @brief Hlavní volba patičky podle okna v minulém snímku: klíčem je ID okna, hodnotou ID tlačítka.
 * @details Okno se změnou popisku hlavní volby (Preview combined tape -> Insert at) dostane nové ID tlačítka.
 * Fokus klávesnice by zůstal na ID, které už nikde není, a Tab ani Enter by nic neudělaly. */
static ImGuiStorage acceptIds;

Footer footer(const char *accept,bool enabled,const char *cancel,bool enter) {
    const bool close=!accept && cancel;
    const char *labels[]={cancel ? cancel : _("Cancel"),accept};
    auto result=Footer::Wait;
    ui_dialog_footer_set_next_fit_width(ui::GetContentRegionAvail().x);
    ui_dialog_footer_begin(nullptr,labels,accept ? 2 : 1);
    if (ui_dialog_footer_button_ex(labels[0],close ? UI_BUTTON_PRIMARY : UI_BUTTON_DEFAULT,close && enter)) result=Footer::Cancel;
#ifdef TAPEMZ_UI_PROBE
    probeItem("footerCancel");
#endif
    if (accept) {
        ui::BeginDisabled(!enabled);
        auto *window=ui::GetCurrentWindow();
        const ImGuiID id=window->GetID(accept),last=acceptIds.GetInt(window->ID,0);
        if (ui_dialog_footer_button_ex(accept,UI_BUTTON_PRIMARY,enter)) result=Footer::Accept;
        // Fokus na hlavní volbě přejde na její nový popisek.
        if (last && last!=id && GImGui->NavWindow==window && GImGui->NavId==last) ui::SetFocusID(id,window);
        acceptIds.SetInt(window->ID,int(id));
        ui::EndDisabled();
    }
    ui_dialog_footer_end();
    return escape() ? Footer::Cancel : result;
}

/** @brief Vytvoří ukazatele na řádky seznamu pro vrstvu dialogů.
 * @param items Řádky, které musí přežít použití výsledku.
 * @return Ukazatele ve stejném pořadí. */
static std::vector<const char *> pointers(const std::vector<std::string> &items) {
    std::vector<const char *> list;
    for (const auto &item:items) list.push_back(item.c_str());
    return list;
}

bool remove(bool &open,const std::vector<std::string> &items) {
    asked|=open;
    std::string title=_("Remove selected entries?");
    if (items.size()>1) title+=" ("+std::to_string(items.size())+")";
    return mzdisk_dlg_confirm_list("remove",&open,title.c_str(),pointers(items).data(),int(items.size()),_L("Remove"))==1;
}

/** @brief Potvrzení s textem a řádkem se souborem.
 * @param id Stálé ID dotazu.
 * @param open Dotaz je otevřený, po odpovědi false.
 * @param title Přeložený titulek. @param text Přeložený text. @param path Cesta v UTF-8.
 * @param label Popisek potvrzení z _L(). @param destructive Červená volba, výchozí je pak Cancel.
 * @return True ve snímku potvrzení. */
static bool confirm(const char *id,bool &open,const char *title,const char *text,const std::string &path,
                    const char *label,bool destructive) {
    asked|=open;
    const st_MZDISK_DLG_ROW row{_("File"),path.c_str(),true};
    st_MZDISK_DLG_CONFIRM spec{};
    spec.title=title;
    spec.text=text;
    spec.rows=&row;
    spec.row_count=1;
    spec.confirm_label=label;
    spec.destructive=destructive;
    return mzdisk_dlg_confirm(id,&open,&spec)==1;
}

bool rename(bool &open,const std::string &current,char *name,size_t size,const std::string &error,const std::string &warning) {
    asked|=open;
    const char *labels[]={_("Current name"),_("Name (16 bytes)")};
    ui::PushFont(ui_font_mono());
    const float width=std::max(px(260),ui::CalcTextSize(current.c_str()).x+px(16));
    ui::PopFont();
    if (!mzdisk_dlg_form_begin("rename",&open,_("Rename"),labels,2,width)) return false;
    ui_form_row(labels[0]);
    ui::PushFont(ui_font_mono());
    ui::PushStyleColor(ImGuiCol_Text,UI_COL_TEXT_SECONDARY);
    ui::TextUnformatted(current.c_str());
    ui::PopStyleColor();
    ui::PopFont();
    ui_form_row(labels[1]);
    ui::PushFont(ui_font_mono());
    if (ui::IsWindowAppearing()) ui::SetKeyboardFocusHere();
    const bool submit=ui::InputText("##renameText",name,size,
                                    ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_AutoSelectAll);
    ui::PopFont();
    const bool ready=*name && error.empty();
    // Enter, který nic nepotvrdí, nesmí ukončit psaní, další znaky by se ztratily.
    if (submit && (!ready || !warning.empty())) ui::SetKeyboardFocusHere(-1);
#ifdef TAPEMZ_UI_PROBE
    if (!SDL_strcmp(name,"AX")) probeItem("typedAX");
    probeDialog("renameDialog");
#endif
    return (warning.empty() ? mzdisk_dlg_form_end(error.c_str(),_L("Rename"),ready,submit) :
            mzdisk_dlg_form_end_danger(error.c_str(),warning.c_str(),_L("Rename"),ready))==1;
}

bool reload(bool &open,const std::string &path) {
    return confirm("reload",open,_("Reload from disk?"),
                   _("Reloading discards edits and undo history. The file on disk will not be changed."),path,_L("Reload"),true);
}

Changed changed(bool &open,const std::string &path) {
    asked|=open;
    switch (mzdisk_dlg_file_changed("changed",&open,path.c_str(),false)) {
        case MZDISK_DLG_CHANGED_CANCEL: return Changed::Cancel;
        case MZDISK_DLG_CHANGED_SAVE_AS: return Changed::SaveAs;
        case MZDISK_DLG_CHANGED_OVERWRITE: return Changed::Overwrite;
        default: return Changed::Wait;
    }
}

/** @brief Dotaz se třemi volbami, který se po každé odpovědi hned zavře.
 * @details Vrstva nechává dialog po Save otevřený pro opakování po chybě. Tady uložení běží na pozadí a chybu hlásí samo.
 * @param id Stálé ID dotazu. @param open False dotaz zavře. @param title Přeložený titulek.
 * @param text Přeložený text. @param items Řádky seznamu, smí být prázdné.
 * @param discard Popisek červené volby z _L(). @param save Popisek výchozí volby z _L().
 * @return Odpověď uživatele. */
static Unsaved choose(const char *id,bool open,const char *title,const char *text,const std::vector<std::string> &items,
                      const char *discard,const char *save) {
    asked|=open;
    const auto list=pointers(items);
    auto draw=[&]() {
        return mzdisk_dlg_unsaved(id,&open,title,text,list.data(),nullptr,int(list.size()),discard,save,nullptr);
    };
    switch (draw()) {
        case MZDISK_DLG_UNSAVED_CANCEL: return Unsaved::Cancel;
        case MZDISK_DLG_UNSAVED_DISCARD: return Unsaved::Discard;
        case MZDISK_DLG_UNSAVED_SAVE:
            open=false;
            draw();
            return Unsaved::Save;
        default: return Unsaved::Wait;
    }
}

Unsaved exit(bool open,const std::vector<std::string> &tapes) {
    return choose("exit",open,_("Unsaved changes"),_("These tapes have unsaved changes:"),tapes,_L("Discard All"),_L("Save All"));
}

Unsaved close(bool open,const std::string &text) {
    return choose("unsaved",open,_("Unsaved changes"),text.c_str(),{},_L("Don't Save"),_L("Save"));
}

/** @brief Společný dotaz na rozepsané hodnoty panelu.
 * @param title Přeložený titulek. @param text Přeložený text.
 * @param apply Popisek volby, která hodnoty použije, z _L(). NULL ji nenabídne a výchozí je Cancel.
 * @return Odpověď uživatele. */
static Draft draft(const char *title,const char *text,const char *apply) {
    if (apply) switch (choose("draft",true,title,text,{},_L("Discard"),apply)) {
        case Unsaved::Cancel: return Draft::Cancel;
        case Unsaved::Discard: return Draft::Discard;
        case Unsaved::Save: return Draft::Apply;
        default: return Draft::Wait;
    }
    bool open=asked=true;
    st_MZDISK_DLG_CONFIRM spec{};
    spec.title=title;
    spec.text=text;
    spec.confirm_label=_L("Discard");
    spec.destructive=true;
    const int answer=mzdisk_dlg_confirm("draft",&open,&spec);
    return answer<0 ? Draft::Wait : answer ? Draft::Discard : Draft::Cancel;
}

Draft unapplied(const char *text,bool apply) {
    return draft(_("Unapplied values"),text,apply ? _L("Apply") : nullptr);
}

Draft unwritten(const char *text,bool write) {
    return draft(_("Unwritten bytes"),text,write ? _L("Write") : nullptr);
}
}

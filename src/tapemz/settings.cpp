/** @file settings.cpp
 * @brief Změna předvoleb a jazyka, včetně ověření dostupnosti voleb při změnách DPI. */
#include "name_encoding.hpp"
#include "audio_settings.hpp"
#include "settings.hpp"
#include "settings_controls.hpp"
#include "question.hpp"
#include "help.hpp"
#include <imgui_internal.h>
#include "uikit/toolbar.hpp"
#include "uikit/ui_form.h"
#include <libintl.h>
#include <cstdlib>
#include <algorithm>
#include <filesystem>
#include <string_view>
#include <SDL3/SDL.h>
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
/** @brief Přeloží text jedním voláním gettext. */
#define _(s) gettext(s)
namespace ui=ImGui;
using tapeui::px;

/**
 * @brief Zjistí první podporovaný jazyk původního prostředí před úpravou gettext.
 * @pre Po inicializaci SDL na hlavním vlákně, poprvé při startu před změnou jazyka.
 * @return Index běžného katalogu, při chybě nebo bez shody nula pro angličtinu.
 * @post Uvolní seznam SDL. Index zůstane uložen do ukončení procesu.
 */
static int systemLanguage() {
    static const int cached=[] {
        int count=0,match=-1;
        auto list=SDL_GetPreferredLocales(&count);
        for (int i=0;list && i<count && match<0;++i) {
            const auto code=list[i]->language;
            if (!code) continue;
            for (int j=0;j<IM_ARRAYSIZE(Preferences::languages)-1;++j)
                if (!SDL_strcasecmp(code,Preferences::languages[j])) { match=j; break; }
        }
        SDL_free(list);
        return std::max(0,match);
    }();
    return cached;
}

const char *applyLanguage(const Preferences &prefs) {
    const int system=systemLanguage();
    const int index=prefs.language=="auto" ? system : prefs.languageIndex();
    const auto code=Preferences::languages[index];
#ifdef _WIN32
    // LC_ALL=C.UTF-8 z terminálu potlačuje i explicitní LANGUAGE v libintl.
    _putenv_s("LC_ALL","");
    _putenv_s("LC_MESSAGES",code);
    _putenv_s("LANGUAGE",code);
#else
    setenv("LANGUAGE",code,1);
#endif
    const char *locales[]={"en_US.UTF-8","cs_CZ.UTF-8","de_DE.UTF-8","es_ES.UTF-8","fr_FR.UTF-8",
                           "it_IT.UTF-8","ja_JP.UTF-8","nl_NL.UTF-8","pl_PL.UTF-8","sk_SK.UTF-8","uk_UA.UTF-8"};
    static_assert(IM_ARRAYSIZE(locales)+1==IM_ARRAYSIZE(Preferences::languages));
#ifdef _WIN32
    libintl_setlocale(LC_MESSAGES,locales[index]);
#else
    if (!setlocale(LC_MESSAGES,locales[index])) setlocale(LC_MESSAGES,"en_US.UTF-8");
#endif
    textdomain("tapemz");
    return code;
}

/** @brief Přidá otazník k předchozí volbě a zobrazí zalomené vysvětlení.
 * @param text Vypůjčený překlad platný do návratu, bez formátovacích argumentů.
 * @pre Hlavní vlákno uvnitř formuláře po volání settingsOption() s rezervou pro nápovědu.
 * @post Otazník nepřepíná volbu. Nápovědu zobrazí najetí na něj nebo fokus
 * klávesnice na políčku. Nemění předvolby ani pořadí klávesové navigace. */
static void optionHelp(const char *text) {
    const bool focused=ui::IsItemFocused() && ui::GetCurrentContext()->NavCursorVisible;
    ui::SameLine(0,px(6));
    ui::Dummy({px(18),px(18)});
    const auto middle=ui::GetItemRectMin();
    const ImVec2 center{middle.x+px(9),middle.y+px(9)};
    const bool hovered=ui::IsItemHovered();
    const auto color=hovered || focused ? UI_COL_ACCENT_TEXT : UI_COL_TEXT_SECONDARY;
    auto draw=ui::GetWindowDrawList();
    draw->AddCircle(center,px(7.5f),color,0,px(1.5f));
    const auto extent=ui::CalcTextSize("?");
    draw->AddText({std::floor(center.x-extent.x/2),std::floor(center.y-extent.y/2)},color,"?");
    if ((hovered || focused) && ui::BeginTooltip()) {
        ui::PushTextWrapPos(ui::GetCursorPosX()+std::min(px(325),ui::GetMainViewport()->Size.x*.8f));
        ui::TextUnformatted(text);
#ifdef TAPEMZ_UI_PROBE
        probeItem("optionExplanation");
#endif
        ui::PopTextWrapPos();
        ui::EndTooltip();
    }
}

/** @brief Ponechá místo vedle předchozího tlačítka jen při dostatečné šířce formuláře.
 * @param label Vypůjčený přeložený text následujícího tlačítka.
 * @pre Hlavní vlákno uvnitř okna ihned po prvním tlačítku.
 * @post Nastaví kurzor pro další tlačítko na stejném nebo následujícím řádku. */
static void nextButton(const char *label) {
    const auto right=ui::GetCursorScreenPos().x+ui::GetContentRegionAvail().x;
    const auto &style=ui::GetStyle();
    if (ui::GetItemRectMax().x+style.ItemSpacing.x+ui::CalcTextSize(label).x+2*style.FramePadding.x<=right)
        ui::SameLine();
}

void SettingsDialog::scaleControl() {
    constexpr int low=Preferences::zoomMin,high=Preferences::zoomMax,step=Preferences::zoomStep;
    const auto snap=[=](int v) { return std::clamp(((std::clamp(v,low,high)+step/2)/step)*step,low,high); };
    const float h=px(UI_CONTROL_H),r=px(7),gap=px(12);
    const float field=std::max(px(52),ui::CalcTextSize("150 %").x+px(12));
    const float track=std::max(2*r+px(12),ui::CalcItemWidth()-gap-field);
    ui::InvisibleButton("##zoom",{track,h},ImGuiButtonFlags_EnableNav);
#ifdef TAPEMZ_UI_PROBE
    probeItem("scaleTrack");
#endif
    const auto a=ui::GetItemRectMin();
    const float y=a.y+h*.5f,x=a.x+r,length=track-2*r;
    const bool held=ui::IsItemActive() && ui::IsMouseDown(0);
    if (!held) holdDefault=false;
    if (held) {
        if (ui::IsItemClicked(0)) previewAt=ui::GetTime()+ui::GetIO().MouseDoubleClickTime;
        if (ui::IsMouseDoubleClicked(0)) holdDefault=true;
        if (holdDefault || ui::IsMouseDragging(0)) previewAt=0;
        const float fraction=std::clamp((ui::GetIO().MousePos.x-x)/length,0.f,1.f);
        draft.zoom=holdDefault ? 100 : low+step*int(std::round(fraction*((high-low)/step)));
    } else if (ui::IsItemFocused()) {
        const auto id=ui::GetItemID();
        for (auto key:{ImGuiKey_LeftArrow,ImGuiKey_RightArrow,ImGuiKey_Home,ImGuiKey_End}) {
            ui::SetKeyOwner(key,id);
            if (!ui::IsKeyPressed(key,ImGuiInputFlags_Repeat,id)) continue;
            previewAt=0;
            if (key==ImGuiKey_Home || key==ImGuiKey_End) draft.zoom=key==ImGuiKey_Home ? low : high;
            else draft.zoom=Preferences::adjacentZoom(draft.zoom,key==ImGuiKey_RightArrow);
        }
    }
    const float thumb=x+length*(draft.zoom-low)/(high-low),half=px(4)*.5f;
    auto list=ui::GetWindowDrawList();
    list->AddRectFilled({a.x,y-half},{a.x+track,y+half},UI_COL_MUTED,half);
    list->AddRectFilled({a.x,y-half},{thumb,y+half},UI_COL_ACCENT,half);
    list->AddCircleFilled({thumb,y},r,UI_COL_KNOB);
    if (held || ui::IsItemHovered() || ui::IsItemFocused())
        list->AddCircle({thumb,y},r+px(1),UI_COL_ACCENT,0,px(2));
    ui::SameLine(0,gap);
    ui::SetNextItemWidth(field);
    ui::PushStyleColor(ImGuiCol_FrameBg,UI_COL_CARD);
    ui::PushStyleVar(ImGuiStyleVar_FrameRounding,px(UI_RADIUS_CONTROL));
    ui::PushStyleVar(ImGuiStyleVar_FramePadding,{px(6),std::max(0.f,(h-ui::GetFontSize())*.5f)});
    int number=draft.zoom;
    if (ui::InputScalar("##scaleValue",ImGuiDataType_S32,&number,nullptr,nullptr,"%d %%",ImGuiInputTextFlags_AutoSelectAll)) {
        draft.zoom=snap(number);
        previewAt=0;
    }
#ifdef TAPEMZ_UI_PROBE
    probeItem("scaleNumber");
#endif
    ui::PopStyleVar(2);
    ui::PopStyleColor();
    if (!held && ui::GetTime()>=previewAt) preview=draft.zoom;
}

/** @brief Zjistí okno, ze kterého uživatel právě otevřel dialog.
 * @details Nabídka je popup a její okno systému může být vlastní, rozhoduje okno, ze kterého se otevřela.
 * @pre Hlavní vlákno uvnitř snímku ImGui.
 * @return ID viewportu okna s fokusem, bez fokusu hlavního viewportu. */
static ImGuiID focusedViewport() {
    const ImGuiWindow *window=GImGui->NavWindow;
    while (window && (window->Flags&ImGuiWindowFlags_Popup) && window->ParentWindow) window=window->ParentWindow;
    if (window) window=window->RootWindow;
    return window && window->Viewport ? window->Viewport->ID : ui::GetMainViewport()->ID;
}

bool SettingsDialog::draw(bool open,Preferences &prefs,const std::string &path,bool workers,PreferenceSync &sync,
                          audio::Session &session) {
    const std::string title=std::string(_("Settings"))+"###settings";
    if (open) {
        draft=prefs;
        holdDefault=reset=failed=false;
        previewAt=0;
        preview=prefs.zoom;
        owner=focusedViewport();
        ui::OpenPopup(title.c_str());
    }
    ImGuiViewport *viewport=ui::FindViewportByID(owner);
    if (!viewport) viewport=ui::GetMainViewport();
    // Okno systému vlastníka, jinak by ImGui dialog vložilo do okna, které ho po kliknutí jinam zakryje.
    ui::SetNextWindowViewport(viewport->ID);
    const auto size=viewport->Size;
    const ImVec2 box{std::min(px(560),size.x-px(16)),std::min(px(472),size.y-px(16))};
    if (open || (preview && (box.x!=lastSize.x || box.y!=lastSize.y))) {
        // Stejně jako mzdisk zakotvíme formulář ve 12 % výšky vlastního okna.
        const float gap=std::min(size.y*.12f,(size.y-box.y)*.5f);
        ui::SetNextWindowPos({viewport->GetCenter().x,viewport->Pos.y+std::floor(gap)},ImGuiCond_Always,{.5f,0});
        lastSize=box;
    }
    ui::SetNextWindowSize(box);
    bool keep=true,saved=false,confirming=false;
    ui::PushStyleVar(ImGuiStyleVar_WindowPadding,{px(16),px(16)});
    ui::PushStyleColor(ImGuiCol_PopupBg,UI_COL_PANEL);
    bool visible=ui::BeginPopupModal(title.c_str(),&keep,ImGuiWindowFlags_NoResize);
    ui::PopStyleColor();
    ui::PopStyleVar();
    if (!visible) {
        // Sem vede i zavření křížkem.
        audio::leaveSettings(session);
        preview=0;
        return false;
    }
    ui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{px(8),px(8)});
    if (open) ui::SetNextWindowScroll({0,0}); // Obsah je delší než okno, posun z minula by skryl začátek.
    ui::BeginChild("##options",{0,-px(48)});
    const char *names[]={"English","Čeština","Deutsch","Español","Français","Italiano","日本語","Nederlands","Polski","Slovenčina","Українська",nullptr};
    const auto automatic=std::string(_("System language"))+" ("+names[systemLanguage()]+")";
    names[IM_ARRAYSIZE(names)-1]=automatic.c_str();
    static_assert(IM_ARRAYSIZE(names)==IM_ARRAYSIZE(Preferences::languages));
    const float indent=settingsIndent();
    settingsRow(_("Language"));
    int lang=settingsChoice("##language",names,IM_ARRAYSIZE(names),draft.languageIndex(),true);
    draft.language=Preferences::languages[lang];
    settingsRow(_("UI scale"));
    scaleControl();
    settingsSection(_("Tape"));
    settingsRow(_("Encoding"));
    const int encoding=tapeui::nameEncoding(draft.japanese,draft.style);
    const int picked=settingsChoice("##names",tapeui::nameEncodings,tapeui::nameEncodingCount(),encoding,false);
    if (picked!=encoding) tapeui::setNameEncoding(picked,draft.japanese,draft.style);
#ifdef TAPEMZ_UI_PROBE
    probeItem("settingsEncoding");
#endif
    if (indent) ui::Indent(indent);
    settingsOption(_("Inspector"),draft.inspector);
#ifdef TAPEMZ_UI_PROBE
    probeItem("inspector");
#endif
    settingsOption(_("Open tapes in new windows"),draft.newWindow,true);
#ifdef TAPEMZ_UI_PROBE
    probeItem("settingsNewWindow");
#endif
    optionHelp(_("When the main window already has a tape, Open and Open Recent use a new window. To do this just once, hold Shift when choosing a recent tape."));
#ifdef TAPEMZ_UI_PROBE
    probeItem("windowHint");
#endif
    settingsOption(_("Remember recent paths after exit"),draft.persist,true);
#ifdef TAPEMZ_UI_PROBE
    probeItem("settingsPersist");
#endif
    optionHelp(_("Recent files and folders are remembered after exit. Turn off the history option to keep them only until TapeMZ! closes. Clear the list in File > Open Recent."));
#ifdef TAPEMZ_UI_PROBE
    probeItem("historyHint");
#endif
    if (indent) ui::Unindent(indent);
    audio::drawSettings(draft.audio,session);
    settingsSection(_("Settings folder"));
    if (indent) ui::Indent(indent);
    if (!path.empty()) {
        auto dir=std::filesystem::u8path(path).parent_path().u8string();
        ui::PushStyleColor(ImGuiCol_Text,UI_COL_TEXT_SECONDARY);
        ui::TextWrapped("%s",dir.c_str());
        ui::PopStyleColor();
        ui::PushStyleVar(ImGuiStyleVar_FramePadding,{px(12),std::max(0.f,(px(UI_CONTROL_H)-ui::GetFontSize())*.5f)});
        if (ui::Button(_("Open Folder")) && !openLocalPath(dir)) ui::OpenPopup("##folderError");
        if (ui::BeginPopup("##folderError")) {
            ui::TextUnformatted(_("Cannot open folder."));
            ui::EndPopup();
        }
        nextButton(_("Reset Settings..."));
        const auto title=_("Reset Settings");
        if (ui::Button(_("Reset Settings..."))) ui::OpenPopup(title);
#ifdef TAPEMZ_UI_PROBE
        probeItem("resetSettings");
#endif
        ui::PopStyleVar();
        question::place();
        ui::SetNextWindowSize({std::min(px(420),size.x-px(32)),0});
        if (ui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
            confirming=true;
            ui::TextWrapped("%s",_("Restore defaults? The audio devices will be reset too. Recent files, remembered folders and bookmarks will be kept. Save to reset the window layout on the next start."));
            const char *labels[]={_("Cancel"),_("Restore defaults")};
            ui_dialog_footer_set_next_fit_width(ui::GetContentRegionAvail().x);
            ui_dialog_footer_begin(nullptr,labels,2);
            if (ui_dialog_footer_button_ex(labels[0],UI_BUTTON_DEFAULT,true) || question::escape()) ui::CloseCurrentPopup();
            question::defaultChoice();
            const bool restore=ui_dialog_footer_button_ex(labels[1],UI_BUTTON_DANGER,false);
#ifdef TAPEMZ_UI_PROBE
            probeItem("confirmDefaults");
#endif
            ui_dialog_footer_end();
            if (restore) {
                draft=Preferences{};
                preview=draft.zoom;
                draft.persist=prefs.persist;
                reset=true;
                ui::CloseCurrentPopup();
            }
            ui::EndPopup();
        }
        if (reset) ui::TextWrapped("%s",_("Save to restore the default window layout on the next start."));
    } else ui::TextWrapped("%s",_("Settings are read-only."));
    if (indent) ui::Unindent(indent);
    ui::EndChild();
    ui::Separator();
    if (failed) {
        ui::TextColored(ui::ColorConvertU32ToFloat4(UI_COL_RED_TEXT),"%s",_("Save failed"));
        ui::SameLine();
    }
    float w=std::max(px(88),std::max(ui::CalcTextSize(_("Cancel")).x,ui::CalcTextSize(_("Save")).x)+px(20));
    ui::SetCursorPosX(ui::GetWindowWidth()-2*w-px(24));
    if (ui::Button(_("Cancel"),{w,px(28)}) || (!confirming && question::escape())) {
        keep=false;
        ui::CloseCurrentPopup();
    }
#ifdef TAPEMZ_UI_PROBE
    probeItem("cancel");
#endif
    ui::SameLine();
    bool waiting=workers;
    ui::BeginDisabled(path.empty() || waiting);
    ui::PushStyleColor(ImGuiCol_Button,UI_COL_ACCENT_FILL);
    if (ui::Button(_("Save"),{w,px(28)})) {
        draft.layout=prefs.layout;
        draft.width=prefs.width;
        draft.height=prefs.height;
        draft.maximized=prefs.maximized;
        draft.recent=prefs.recent;
        draft.folders=prefs.folders;
        draft.bookmarks=prefs.bookmarks;
        draft.openDir=prefs.openDir;
        draft.saveDir=prefs.saveDir;
        failed=!sync.exchange(path,draft,true,reset);
        if (!failed) {
            prefs=draft;
            saved=true;
            ui::CloseCurrentPopup();
        }
    }
#ifdef TAPEMZ_UI_PROBE
    probeItem("save");
#endif
    if (waiting && ui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ui::SetTooltip("%s",_("Wait for pending operations to finish."));
    ui::PopStyleColor();
    ui::EndDisabled();
    ui::PopStyleVar();
    ui::EndPopup();
    if (!keep || saved) {
        audio::leaveSettings(session);
        preview=0;
    }
    return saved;
}

/**
 * @file help.cpp
 * @brief Průvodce desktopovou aplikací, diagnostika grafiky a přehled ovládání.
 */
#include "help.hpp"
#include "controls.hpp"
#include "desktop_input.hpp"
#include "question.hpp"
#include "local_uri.hpp"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
#include "preferences.hpp"
#include "uikit/ui_tokens.h"
#include "libs/tape_ops/codec.hpp"
#include "imgui.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <cstdio>
#include "libs/mzf/mzf.h"
#include "libs/mztape/mztape.h"
#include "libs/tmz/tmz.h"
#include "libs/tzx/tzx.h"
#include "libs/wav/wav.h"
#include "libs/zxtape/zxtape.h"
#include "libs/sharpmz_ascii/sharpmz_ascii.h"
#include "igfd/ImGuiFileDialog.h"
#include <utility>
#include <algorithm>
#include <libintl.h>

/** @brief Přeloží text nápovědy, argument se vyhodnotí jednou. */
#ifndef _
#define _(s) gettext(s)
#endif
namespace ui = ImGui;

bool openLocalPath(const std::string &path) {
    const auto uri=localUri(path);
    if (uri.empty()) return SDL_SetError("Invalid local path");
    return SDL_OpenURL(uri.c_str());
}

std::string manualPath(const std::string &language) {
    auto root=SDL_GetBasePath();
    if (!root) return {};
    for (auto code : Preferences::languages) {
        if (language!=code) continue;
        auto path=std::string(root)+"docs/"+(language=="cs" ? "cz" : code)+"/guide.html";
        SDL_PathInfo info{};
        if (SDL_GetPathInfo(path.c_str(),&info) && info.type==SDL_PATHTYPE_FILE) return path;
        break;
    }
    return {};
}

std::string manualUri(const std::string &language,const std::string &topic) {
    if (topic.find_first_not_of("abcdefghijklmnopqrstuvwxyz")!=std::string::npos) return {};
    const auto path=manualPath(language);
    auto uri=localUri(path);
    if (!uri.empty() && !topic.empty()) uri+="#"+topic;
    return uri;
}

bool openManual(const std::string &language,const std::string &topic) {
    const auto uri=manualUri(language,topic);
    return !uri.empty() && SDL_OpenURL(uri.c_str());
}

bool openProject(bool issues) {
    return SDL_OpenURL(issues ? "https://github.com/michalhucik/TapeMZ/issues" : "https://github.com/michalhucik/TapeMZ");
}

/** @brief Rezervuje místo pro oddělovací čáru a tlačítka pod posuvnou částí.
 * @pre Aktivní snímek ImGui se stejným písmem jako při kreslení patičky.
 * @return Výška tlačítek, tří mezer a rezervy pro oddělovač a zaokrouhlení
 * v souřadnicích okna. Nemění stav rozhraní. */
static float footerHeight() {
    return UI_CONTROL_H*ui::GetFontSize()/16.f+ui::GetStyle().ItemSpacing.y*3+2;
}

/** @brief Zarovná zavření a případné kopírování doprava podle šířky překladu.
 * @param closeLabel Vypůjčený popisek hlavního tlačítka, platný do návratu.
 * @param status Při nenulovém ukazateli zobrazí výsledek a nabídne kopírování.
 * @param report Vypůjčený výpis pro schránku. Musí být platný při nenulovém status.
 * @pre Hlavní vlákno uvnitř modálního dialogu s vyhrazenou výškou patičky.
 * @post Aktivace kopírování změní schránku a zprávu, při chybě uloží text SDL.
 * Hlavní tlačítko a Escape zavírají dialog. Styly se vrátí do původního stavu.
 * @throws std::bad_alloc Při nedostatku paměti na zprávu. */
static void helpFooter(const char *closeLabel,std::string *status=nullptr,const char *report=nullptr) {
    ui::Separator();
    if (status && !status->empty()) {
        ui::TextUnformatted(status->c_str());
        if (ui::IsItemHovered()) ui::SetTooltip("%s",status->c_str());
    }
    const float unit=ui::GetFontSize()/16.f;
    const auto copyLabel=_("Copy diagnostics");
    const auto measure=[unit](const char *label) {
        return std::max(88*unit,ui::CalcTextSize(label).x+20*unit);
    };
    float closeWidth=measure(closeLabel),copyWidth=0;
    const float gap=status ? UI_ROW_GAP*unit : 0;
    const float width=ui::GetContentRegionAvail().x;
    if (status) {
        copyWidth=measure(copyLabel);
        float common=std::max(copyWidth,closeWidth);
        if (common*2+gap<=width) copyWidth=closeWidth=common;
    }
    ui::SetCursorPosX(ui::GetCursorPosX()+std::max(0.f,width-closeWidth-copyWidth-gap));
    if (status) {
        if (ui::Button(copyLabel,{copyWidth,UI_CONTROL_H*unit}))
            *status=SDL_SetClipboardText(report) ? _("Diagnostics copied.") : SDL_GetError();
        ui::SameLine(0,gap);
    }
    ui::PushStyleColor(ImGuiCol_Button,UI_COL_ACCENT_FILL);
    ui::PushStyleColor(ImGuiCol_ButtonHovered,UI_COL_ACCENT_FILL_HOVER);
    ui::PushStyleColor(ImGuiCol_Text,UI_COL_ON_ACCENT);
    if (ui::Button(closeLabel,{closeWidth,UI_CONTROL_H*unit}) || question::escape())
        ui::CloseCurrentPopup();
    ui::PopStyleColor(3);
}

/** @brief Otevře tělo okna nápovědy s okrajem podle uikitu a pevnou velikostí.
 * @param title Titulek s identitou. @param keep Stav křížku, NULL okno bez něj.
 * @return True, když se okno kreslí a volající ho uzavře přes EndPopup(). Styl se vrátí do původního stavu. */
static bool beginDialog(const char *title,bool *keep) {
    const float pad=UI_WINDOW_PAD*ui::GetFontSize()/16.f;
    ui::PushStyleVar(ImGuiStyleVar_WindowPadding,{pad,pad});
    const bool shown=ui::BeginPopupModal(title,keep,ImGuiWindowFlags_NoResize);
    ui::PopStyleVar();
    return shown;
}

/** @brief Popisek klávesy v tabulce zkratek příručky.
 * @param kind Klávesa z guide.inc, například "Ctrl+S" nebo "Space". Vypůjčený řetězec.
 * @return Přeložené "Space", jinak text klávesy, na macOS s ⌘ místo Ctrl (desktop::shortcutText()).
 * @pre Aktuální kontext ImGui. @throws std::bad_alloc Nedostatek paměti. */
static std::string keyLabel(const char *kind) {
    return !SDL_strcmp(kind,"Space") ? std::string(_("Space")) : desktop::shortcutText(kind);
}

void showHelp(bool open,const char *topic) {
    auto title = _("TapeMZ! help");
    if (open) question::open(title);
    auto screen = ui::GetWindowViewport()->Size;
    auto u = ui::GetFontSize();
    question::place();
    ui::SetNextWindowSize({std::min(screen.x*.89f,52*u),std::min(screen.y*.88f,35*u)},ImGuiCond_Always);
    if (!beginDialog(title,nullptr)) return;
    if (ui::BeginChild("guide",{0,-footerHeight()})) {
        ui::TextColored(ui::ColorConvertU32ToFloat4(UI_COL_ACCENT_TEXT),"\uE4CA   TapeMZ!   %s",desktopVersion);
        const std::pair<const char *,const char *> lines[]={
#include "guide.inc"
        };
        if (open && !*topic) ui::SetScrollY(0);
        bool visible=true,table=false;
        for (auto [kind,text] : lines) {
            if (!SDL_strncmp(kind,"section:",8)) {
                if (table) { ui::EndTable(); table=false; }
                const bool target=open && !SDL_strcmp(kind+8,topic);
                if (target) ui::SetNextItemOpen(true);
                visible=ui::CollapsingHeader(text,ImGuiTreeNodeFlags_DefaultOpen);
                if (target) ui::SetScrollHereY(0.f);
#ifdef TAPEMZ_UI_PROBE
                if (visible && ui::IsItemVisible() && SDL_getenv("TAPEMZ_FAR_HEX")) {
                    if (!SDL_strcmp(kind+8,"hex")) probeItem("manualHex");
                }
#endif
            } else if (visible && !SDL_strcmp(kind,"group:")) {
                if (table) { ui::EndTable(); table=false; }
                controls::section(text);
            } else if (visible && !*kind) {
                if (table) { ui::EndTable(); table=false; }
                ui::TextWrapped("%s",text);
            } else if (visible) {
                if (!table) {
                    table=ui::BeginTable("keys",2,ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp);
                    if (!table) { visible=false; continue; }
                    ui::TableSetupColumn("##key",ImGuiTableColumnFlags_WidthFixed,u*13);
                    ui::TableSetupColumn("##action",ImGuiTableColumnFlags_WidthStretch);
                }
                ui::TableNextRow();
                ui::TableNextColumn(); ui::TextUnformatted(keyLabel(kind).c_str());
                ui::TableNextColumn(); ui::TextWrapped("%s",text);
            }
        }
        if (table) ui::EndTable();
        if (visible) ui::TextWrapped("%s",tape::codecs() ? _("Additional audio codecs enabled through libsndfile.") :
                                                           _("Additional audio codecs unavailable in this build."));
    }
    ui::EndChild();
    helpFooter(_("Close help"));
    ui::EndPopup();
}

void showShortcuts(bool open) {
    const auto title=std::string(_("Keyboard shortcuts"))+"###shortcuts";
    if (open) question::open(title.c_str());
    if (!ui::IsPopupOpen(title.c_str())) return;
    const auto screen=ui::GetWindowViewport()->Size;
    const float u=ui::GetFontSize();
    bool keep=true;
    question::place();
    ui::SetNextWindowSize({std::min(screen.x*.93f,44*u),std::min(screen.y*.88f,40*u)},ImGuiCond_Always);
    if (!beginDialog(title.c_str(),&keep)) return;
    if (ui::BeginChild("keys",{0,-footerHeight()})) {
        const std::pair<const char *,const char *> lines[]={
#include "guide.inc"
        };
        float column=0;
        bool inside=false,table=false;
        for (auto [kind,text]:lines) {
            if (!SDL_strncmp(kind,"section:",8)) inside=!SDL_strcmp(kind+8,"keys");
            else if (inside && *kind) column=std::max(column,ui::CalcTextSize(keyLabel(kind).c_str()).x);
        }
        inside=false;
        for (auto [kind,text]:lines) {
            if (!SDL_strncmp(kind,"section:",8)) { inside=!SDL_strcmp(kind+8,"keys"); continue; }
            if (!inside) continue;
            if (!*kind || !SDL_strcmp(kind,"group:")) {
                if (table) { ui::EndTable(); table=false; }
                if (*kind) controls::section(text);
                else ui::TextWrapped("%s",text);
#ifdef TAPEMZ_UI_PROBE
                if (!*kind && ui::IsItemVisible()) probeItem("manualKeys");
#endif
                continue;
            }
            if (!table) {
                table=ui::BeginTable("keys",2,ImGuiTableFlags_SizingStretchProp);
                if (!table) continue;
                ui::TableSetupColumn("##key",ImGuiTableColumnFlags_WidthFixed,column+u);
                ui::TableSetupColumn("##action",ImGuiTableColumnFlags_WidthStretch);
            }
            ui::TableNextColumn(); ui::TextUnformatted(keyLabel(kind).c_str());
            ui::TableNextColumn(); ui::TextWrapped("%s",text);
        }
        if (table) ui::EndTable();
    }
    ui::EndChild();
    helpFooter(_("Close"));
    ui::EndPopup();
}

/**
 * @brief Sestaví technické údaje o vykreslování hlavního okna bez cest a názvů pásek.
 * @pre Hlavní vlákno s aktivním kontextem OpenGL hlavního okna a snímkem ImGui.
 * @return Vlastní text pro dialog, schránku a automatický test. Chybějící údaje
 * ovladače vypíše jako otazník, nedostupné rozměry jako nulu.
 * @throws std::bad_alloc Při nedostatku paměti. Nemění okno ani grafický kontext.
 */
static std::string graphicsInfo() {
    auto field=[](GLenum key) {
        const auto text=reinterpret_cast<const char *>(glGetString(key));
        return text ? text : "?";
    };
    SDL_Window *window=SDL_GL_GetCurrentWindow();
    int width=0,height=0,pixelsX=0,pixelsY=0;
    float scale=0;
    if (window) {
        SDL_GetWindowSize(window,&width,&height);
        SDL_GetWindowSizeInPixels(window,&pixelsX,&pixelsY);
        scale=SDL_GetWindowDisplayScale(window);
    }
    char info[192];
    SDL_snprintf(info,sizeof info,"SDL_Window: %d x %d (%d x %d px)\nSDL_GetWindowDisplayScale: %.3f\nImGuiConfigFlags_ViewportsEnable: %d\n",
                 width,height,pixelsX,pixelsY,scale,(ui::GetIO().ConfigFlags&ImGuiConfigFlags_ViewportsEnable)!=0);
    return std::string("GL_VENDOR: ")+field(GL_VENDOR)+"\nGL_RENDERER: "+field(GL_RENDERER)+
           "\nGL_VERSION: "+field(GL_VERSION)+"\n"+info;
}

void showAbout(bool open,bool trace) {
    const auto title=std::string(_("About TapeMZ!"))+"###about";
    static std::string status;
    if (open) {
        status.clear();
        question::open(title.c_str());
    }
    if (!ui::IsPopupOpen(title.c_str())) return;
    bool keep=true;
    const auto screen=ui::GetWindowViewport()->Size;
    const float u=ui::GetFontSize();
    question::place();
    ui::SetNextWindowSize({std::min(screen.x*.93f,36*u),std::min(screen.y*.92f,38*u)});
    if (!beginDialog(title.c_str(),&keep)) return;
    const int v=SDL_GetVersion();
    char sdl[64];
    SDL_snprintf(sdl,sizeof sdl,"%d.%d.%d",SDL_VERSIONNUM_MAJOR(v),SDL_VERSIONNUM_MINOR(v),SDL_VERSIONNUM_MICRO(v));
    const std::pair<const char *,const char *> libs[]={
        {"SDL",sdl},{"Dear ImGui",IMGUI_VERSION},{"ImGuiFileDialog",IGFD_VERSION},
        {"mzf",MZF_VERSION},{"mztape",MZTAPE_VERSION},{"tmz",TMZ_VERSION},
        {"tzx",TZX_VERSION},{"zxtape",ZXTAPE_VERSION},{"wav",WAV_VERSION},
        {"sharpmz_ascii",SHARPMZ_ASCII_VERSION}
    };
    const char *video=SDL_GetCurrentVideoDriver();
    std::string report=std::string("TapeMZ! ")+desktopVersion+"\n"+SDL_GetPlatform()+" / "+(video ? video : "?")+"\n";
    for (auto [name,version]:libs) report+=std::string(name)+" "+version+"\n";
    report+=tape::codecs() ? "libsndfile: enabled\n" : "libsndfile: disabled\n";
    const auto graphics=graphicsInfo();
    report+=graphics;
    if (trace) std::fputs(report.c_str(),stderr);
    const float footer=footerHeight()+(status.empty() ? 0.f : ui::GetTextLineHeightWithSpacing());
    if (ui::BeginChild("aboutBody",{0,-footer})) {
        ui::PushFont(nullptr,26);
        ui::TextColored(ui::ColorConvertU32ToFloat4(UI_COL_ACCENT_TEXT),"\uE4CA   TapeMZ!");
        ui::PopFont();
        ui::SameLine();
        controls::secondary("v%s",desktopVersion);
        ui::TextWrapped("%s",_("Tape images and recordings for Sharp MZ computers"));
        ui::Spacing();
        ui::TextUnformatted("Copyright (C) 2017-2026 Michal Hucik");
        ui::TextUnformatted("GNU General Public License v3 (GPLv3)");
        if (ui::TextLink(_("Project website")) && !openProject(false))
            status=SDL_GetError();
        auto licenses=std::string(SDL_GetBasePath())+"licenses";
        SDL_PathInfo info{};
        if (SDL_GetPathInfo(licenses.c_str(),&info) && info.type==SDL_PATHTYPE_DIRECTORY) {
            ui::SameLine(0,u);
            if (ui::TextLink(_("Third-party licenses")) && !openLocalPath(licenses)) status=SDL_GetError();
        }
        controls::section(_("Libraries"));
        if (ui::BeginTable("versions",2,ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchSame)) {
            for (auto [name,version]:libs) {
                ui::TableNextColumn();
                ui::TextUnformatted(name);
                ui::TableNextColumn();
                ui::TextUnformatted(version);
            }
            ui::EndTable();
        }
        ui::Spacing();
        ui::Text("%s / %s",SDL_GetPlatform(),video ? video : "?");
        ui::TextWrapped("%s",tape::codecs() ? _("Additional audio codecs enabled through libsndfile.") :
                                               _("Additional audio codecs unavailable in this build."));
        controls::section("OpenGL");
        ui::TextWrapped("%s",graphics.c_str());
    }
    ui::EndChild();
    helpFooter(_("Close"),&status,report.c_str());
    ui::EndPopup();
}

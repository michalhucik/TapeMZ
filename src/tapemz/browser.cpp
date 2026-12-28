/** @file browser.cpp
 * @brief Prohlížeč IGFD se záložkami, historií složek a společnými filtry pro výběr a zvýraznění. */
#include "igfd/ImGuiFileDialog.h"
#include "browser.hpp"
#include "save_target.hpp"
#include "imgui_internal.h"
#include "libs/tape_ops/session.hpp"
#include "libs/tape_ops/codec.hpp"
#include "uikit/toolbar.hpp"
#include <algorithm>
#include <filesystem>
namespace fs=std::filesystem;
using tapeui::px;

namespace {
/** @brief Aktivní dialog hlavního vlákna. Nenulový callback znamená živou žádost.
 * Kontext je zapůjčen do vrácení výsledku, ostatní parametry vlastní objekt. */
struct Request {
    PathMode mode=PathMode::Read; /**< Účel otevření. */
    SDL_DialogFileCallback done=nullptr; /**< Adresát výběru. */
    void *context=nullptr; /**< Kontext adresáta. */
    std::string filters; /**< Filtry přípon prohlížeče. */
    std::string name; /**< Navržený název souboru. */
    std::string folder; /**< Výchozí složka pro jedinou žádost. */
    std::string recent; /**< Klíč skupiny historie. */
    bool many=false; /**< Vícenásobný výběr. */
    ImVec2 minimum{}; /**< Minimální rozměry omezené při otevření pracovní plochou vlastníka. */
    bool started=false; /**< Dialog již načetl seznam míst. */
};
/** @brief Přípony v syntaxi SDL pro výběr i zvýraznění souborů. Bez úvodních teček. */
constexpr const char *sharp="mzf;m12;mzt";
/** @brief Kontejnery s fyzickými bloky. */
constexpr const char *containers="tmz;tzx";
/** @brief Zjistí dostupné přípony zvuku bez vedlejších účinků.
 * @return Statický seznam pro tuto sestavu. Bez rozšířených kodeků obsahuje jen WAV. */
const char *audioExtensions() {
    return tape::codecs() ? "wav;flac;aiff;aif;aifc;au;ogg;oga;opus;mp3;rf64;w64;caf" : "wav";
}
/** @brief Sestaví vlastněnou masku všech formátů příkazu Otevřít.
 * @return Přípony bez teček oddělené středníkem. Bez vedlejších účinků.
 * @throws std::bad_alloc Při nedostatku paměti. */
std::string supported() {
    return std::string(sharp)+";"+containers+";tap;tmzsession;zip;bin;"+audioExtensions();
}

Request request; /**< Jediný čekající požadavek sdílený panely. */
std::function<bool(const std::string &)> guard; /**< Kontrola otevřených souborů, smí být prázdná. */

/** @brief Posoudí cíl, který uživatel v dialogu potvrdil.
 * @param suggested Jméno navržené při otevření dialogu.
 * @param path Absolutní cesta v UTF-8.
 * @return Přeložený důvod odmítnutí, nebo prázdný řetězec. */
std::string refusal(const std::string &suggested,const std::string &path) {
    if (const auto wanted=saving::wantedExtension(suggested,path); !wanted.empty()) {
        char text[512];
        SDL_snprintf(text,sizeof text,_("This file needs the extension %s. With another one it would open as a different format."),
                     wanted.c_str());
        return text;
    }
    if (guard && guard(path)) return _("This file is open in a window of this program. Close it there first, or choose another name.");
    return {};
}

/** @brief Náhradní počáteční složka dialogu podle pracovního adresáře a složek uživatele z SDL.
 * @return Výsledek Preferences::fallbackFolder(). Chybějící údaj SDL se předá jako prázdný řetězec.
 * @pre Hlavní vlákno. @throws std::bad_alloc Nedostatek paměti. */
std::string dialogFallback() {
    std::string current;
    if (char *dir=SDL_GetCurrentDirectory()) {
        current=dir;
        SDL_free(dir);
    }
    const char *documents=SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS),*home=SDL_GetUserFolder(SDL_FOLDER_HOME);
    return Preferences::fallbackFolder(current,documents ? documents : "",home ? home : "");
}
}

void guardBrowser(std::function<bool(const std::string &)> opened) { guard=std::move(opened); }

bool browserActive() { return request.done!=nullptr; }

void choosePath(PathMode mode,SDL_DialogFileCallback done,void *context,SDL_Window *,
                const SDL_DialogFileFilter *filters,int count,const char *name,bool many,const char *folder) {
    if (browserActive()) {
        const char *empty[]={nullptr};
        done(context,empty,-1);
        return;
    }
    request.mode=mode;
    request.done=done;
    request.context=context;
    request.many=many;
    if (name) request.name=name;
    if (folder) request.folder=folder;
    for (int i=0;i<count;++i) {
        if (!request.filters.empty()) request.filters+=",";
        std::string extensions=filters[i].pattern;
        request.filters+=filters[i].name;
        request.filters+="{";
        if (extensions=="*") request.filters+="((.*))";
        else {
            request.filters+=".";
            for (char c : extensions) {
                if (c==';') request.filters+=",.";
                else request.filters+=c;
            }
        }
        request.filters+="}";
    }
    if (request.filters.empty()) {
        auto ext=fs::u8path(request.name).extension().u8string();
        request.filters=ext.empty() ? std::string(_("All files"))+"{((.*))}" : ext;
    }
}

void chooseTape(SDL_DialogFileCallback done,SDL_Window *parent,const char *name,bool many) {
    auto all=supported();
    const SDL_DialogFileFilter filters[]{
        {_("Tape images"),all.c_str()},{"MZF / M12 / MZT",sharp},{"TMZ / TZX",containers},
        {"ZX TAP","tap"},{_("Audio"),audioExtensions()},{"ZIP","zip"},{"BIN","bin"},
        {"TMZSESSION","tmzsession"},{_("All files"),"*"}
    };
    choosePath(PathMode::Read,done,nullptr,parent,filters,int(std::size(filters)),name,many);
}

void drawBrowser(Preferences &prefs,bool cancel) {
    if (!browserActive()) return;
    auto d=ImGuiFileDialog::Instance();
    const bool output=request.mode!=PathMode::Read;
    if (!request.started && !cancel) {
        request.started=true;
        request.recent=std::string(ICON_IGFD_FOLDER_OPEN " ")+_("Recent");
        d->AddPlacesGroup(request.recent,5,false,true);
        auto marks=d->GetPlacesGroupPtr(placesBookmarksGroupName);
        marks->places.clear();
        marks->selectedPlaceForEdition=-1;
        for (auto &mark:prefs.bookmarks) marks->AddPlace(mark.first,mark.second,true);
        auto recent=d->GetPlacesGroupPtr(request.recent);
        for (size_t i=0;i<prefs.folders.size();++i)
            recent->AddPlace(prefs.folderLabel(i),prefs.folders[i],false);
        marks->opened=prefs.placesOpen&1;
        recent->opened=prefs.placesOpen&2;
        d->GetPlacesGroupPtr(placesDevicesGroupName)->opened=prefs.placesOpen&4;
        d->SetPlacesPaneShown(!(prefs.placesOpen&8));
        d->SetPlacesPaneWidth(px(prefs.placesWidth));
        IGFD::FileDialogConfig config;
        config.path=prefs.dialogFolder(output,request.folder,dialogFallback());
        config.fileName=request.name;
        config.countSelectionMax=request.many ? 0 : 1;
        config.flags=ImGuiFileDialogFlags_Modal|ImGuiFileDialogFlags_DontShowHiddenFiles|
                     ImGuiFileDialogFlags_CaseInsensitiveExtentionFiltering;
        if (request.mode==PathMode::Write) config.flags|=ImGuiFileDialogFlags_ConfirmOverwrite;
        const auto all=supported();
        const auto color=ImGui::ColorConvertU32ToFloat4(UI_COL_ACCENT_TEXT);
        for (size_t first=0;first<all.size();) {
            const size_t end=all.find(';',first);
            const auto ext="."+all.substr(first,end-first);
            d->SetFileStyle(IGFD_FileStyleByExtention,ext.c_str(),color,"\uE4CA");
            if (end==std::string::npos) break;
            first=end+1;
        }
        bool folder=request.mode==PathMode::Folder;
        auto title=folder ? _("Select folder") : output ? _("Save As") : _("Open");
        d->OpenDialog("tapePaths",title,folder ? nullptr : request.filters.c_str(),config);
        auto vp=ImGui::GetWindowViewport();
        auto origin=vp->WorkPos,available=vp->WorkSize;
        if (ImGui::GetIO().ConfigFlags&ImGuiConfigFlags_ViewportsEnable) {
            const auto monitor=ImGui::GetViewportPlatformMonitor(vp);
            if (monitor->WorkSize.x>0 && monitor->WorkSize.y>0) {
                origin=monitor->WorkPos;
                available=monitor->WorkSize;
            }
        }
        const auto pos=ImGui::GetWindowPos(),size=ImGui::GetWindowSize();
        const WindowRect owner{int(pos.x),int(pos.y),int(size.x),int(size.y)};
        const WindowRect area{int(origin.x),int(origin.y),std::max(1,int(available.x)),std::max(1,int(available.y))};
        const auto rect=owner.dialog(area,int(std::clamp(vp->Size.x*.93f,px(380),px(960))),
                                        int(std::clamp(vp->Size.y*.9f,px(240),px(620))));
        ImGui::SetNextWindowPos({float(rect.x),float(rect.y)},ImGuiCond_Appearing);
        ImGui::SetNextWindowSize({float(rect.w),float(rect.h)},ImGuiCond_Appearing);
        request.minimum={std::min(px(380),float(rect.w)),std::min(px(240),float(rect.h))};
    }
    bool finished=cancel;
    if (!cancel) {
        ImGuiWindowClass dialog;
        dialog.ParentViewportId=ImGui::GetWindowViewport()->ID;
        ImGui::SetNextWindowClass(&dialog);
        finished=d->Display("tapePaths",ImGuiWindowFlags_NoCollapse,request.minimum);
    }
    std::vector<std::string> paths;
    int answer=-1;
    std::string refused;
    if (request.started) {
        auto marks=d->GetPlacesGroupPtr(placesBookmarksGroupName);
        if (!finished) {
            if (marks->selectedPlaceForEdition>=0) return;
            const auto &stored=prefs.bookmarks;
            if (stored.size()==marks->places.size() && std::equal(stored.begin(),stored.end(),marks->places.begin(),
                [](const auto &item,const auto &mark){return item.first==mark.name && item.second==mark.path;})) return;
        }
        prefs.bookmarks.clear();
        for (auto &mark:marks->places) {
            if (prefs.bookmarks.size()>=128) break;
            if (tape::singleLine(mark.name,1024) && tape::singleLine(mark.path,32768) &&
                !mark.name.empty() && fs::u8path(mark.path).is_absolute())
                prefs.bookmarks.emplace_back(mark.name,mark.path);
        }
        if (!finished) return;
        prefs.placesOpen=(!d->IsPlacesPaneShown()<<3) | marks->opened | (d->GetPlacesGroupPtr(request.recent)->opened<<1) |
                        (d->GetPlacesGroupPtr(placesDevicesGroupName)->opened<<2);
        prefs.placesWidth=std::clamp(int(d->GetPlacesPaneWidth()/ui_scale_get()+.5f),80,1200);
        if (!cancel && d->IsOk()) {
            auto directory=fs::u8path(d->GetCurrentPath());
            if (request.mode==PathMode::Folder) paths.push_back(directory.u8string());
            else {
                if (!output) paths=d->GetSelectionOrdered(IGFD_ResultMode_KeepInputFile);
                if (paths.empty()) {
                    // Ručně zadaná cesta může používat obě lomítka a nový soubor dosud neexistuje.
                    auto mode=output ? IGFD_ResultMode_AddIfNoFileExt : IGFD_ResultMode_KeepInputFile;
                    auto name=fs::u8path(d->GetCurrentFileName(mode));
                    if (!name.empty()) {
                        auto path=name.is_absolute() ? name : directory/name;
                        paths.push_back(path.make_preferred().u8string());
                        directory=path.parent_path();
                    }
                }
            }
            auto dir=Preferences::absolutePath(directory.u8string());
            if (!paths.empty() && tape::singleLine(dir,32768) && fs::u8path(dir).is_absolute()) {
                (output ? prefs.saveDir : prefs.openDir)=dir;
                prefs.rememberFolder(dir);
            }
            if (!paths.empty() && (request.mode==PathMode::Write || request.mode==PathMode::Create)) {
                const auto target=Preferences::absolutePath(paths.front());
                // Dialog se ptal na cestu, kterou složil sám. Jinak zapsanou cestu zápis bez souhlasu odmítne.
                std::error_code ec;
                const auto asked=fs::u8path(d->GetFilePathName());
                if (request.mode==PathMode::Write && fs::is_regular_file(asked,ec) &&
                    saving::sameFile(Preferences::absolutePath(asked.u8string()),target)) answer=browserOverwrite;
                refused=refusal(request.name,target);
                if (!refused.empty()) paths.clear();
            }
        }
        d->Close();
        d->RemovePlacesGroup(request.recent);
    }
    std::vector<const char *> result;
    for (auto &path:paths) if (!path.empty()) result.push_back(path.c_str());
    result.push_back(nullptr);
    auto previous=std::move(request);
    request={};
    if (!refused.empty()) SDL_SetError("%s",refused.c_str());
    previous.done(previous.context,refused.empty() ? result.data() : nullptr,answer);
}

bool panelShortcut(int chord) {
    namespace ui=ImGui;
    return !browserActive() && ui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows|ImGuiFocusedFlags_NoPopupHierarchy) &&
           ui::Shortcut(chord,ImGuiInputFlags_RouteGlobal);
}

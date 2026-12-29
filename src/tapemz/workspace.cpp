/**
 * @file workspace.cpp
 * @brief Kreslení okna pásky kromě lišty a nabídek. Kontrakt je v hlavičce.
 */
#include "workspace.hpp"
#include "browser.hpp"
#include "compare_view.hpp"
#include "controls.hpp"
#include "desktop_input.hpp"
#include "flow_ui.hpp"
#include "hex_view.hpp"
#include "imgui_internal.h"
#include "inspector_view.hpp"
#include "name_encoding.hpp"
#include "recorder.hpp"
#include "records_view.hpp"
#include "save_flow.hpp"
#include "uikit/toolbar.hpp"
#include "uikit/ui_fonts.h"
#include "uikit/ui_scale.h"
#include "uikit/ui_tokens.h"
#include "uikit/ui_widgets.h"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#include "probe_check.hpp"
#endif
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <libintl.h>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

/** @brief Přeloží text rozhraní v aktuálním katalogu. Argument vyhodnotí jednou. */
#define _(s) gettext(s)

namespace ui = ImGui;
using tapeui::px;
using tapeui::tool;
using controls::captionText;
using controls::property;

/** @brief Barva výběru a symbolu kazety na tmavém pozadí. */
static const ImVec4 amber=ui::ColorConvertU32ToFloat4(UI_COL_ACCENT_TEXT);
/** @brief Barva upozornění doplněného slovní diagnózou. */
static const ImVec4 warning=ui::ColorConvertU32ToFloat4(UI_COL_RED_TEXT);

/** @brief Zobrazí název pásky v šířce aktivní oblasti. Zachová koncovku a celé znaky UTF-8.
 * @param name Název souboru bez cesty, vypůjčený do návratu.
 * @param path Úplná cesta pro nápovědu, vypůjčená do návratu.
 * @param inset Rezerva vpravo ve fyzických pixelech.
 * @pre Aktivní okno ImGui na hlavním vlákně po ui_fonts_load().
 * @post Obnoví použité písmo. Pokud není místo ani na výpustku, nic nevykreslí.
 * @throws std::bad_alloc Při nedostatku paměti na zkrácený text.
 */
static void mediaName(const char *name,const std::string &path,float inset=0) {
    const float room=ui::GetContentRegionAvail().x-inset;
    ui::PushFont(ui_font_mono(),16);
    const auto dots=ui::CalcTextSize("...").x;
    if (room>=dots) {
        if (ui::CalcTextSize(name).x<=room) ui::TextUnformatted(name);
        else {
            auto suffix=std::strrchr(name,'.');
            if (!suffix || suffix==name || dots+ui::CalcTextSize(suffix).x+px(20)>room) suffix="";
            const char *end=name;
            ui::GetFont()->CalcTextSizeA(ui::GetFontSize(),room-dots-ui::CalcTextSize(suffix).x,0,name,nullptr,&end);
            auto text=std::string(name,end)+(*suffix ? ".." : "...")+suffix;
            ui::TextUnformatted(text.c_str());
#ifdef TAPEMZ_UI_PROBE
            if (SDL_getenv("TAPEMZ_MEDIA") || SDL_getenv("TAPEMZ_NAV_DPI")) {
                auto bounds=ui::GetWindowDrawList()->GetClipRectMax();
                auto endPos=ui::GetItemRectMax();
                mediaFits=ui::IsItemVisible() && endPos.x<=bounds.x+1 && endPos.y<=bounds.y+1 &&
                          tape::singleLine(text) && text.size()>6 && text.substr(text.size()-6)=="...mzt";
            }
#endif
        }
        if (ui::IsItemHovered()) ui::SetTooltip("%s",path.c_str());
    }
    ui::PopFont();
}

/** @brief Zobrazí řádek navigace se svislým pruhem ve stylu mzdisku.
 * @param panel Index do tabulky ikon.
 * @param name Název panelu, platný do návratu.
 * @param current Aktuální výběr.
 * @return True při aktivaci řádku. Vykresluje pouze v aktivním sloupci ImGui. */
static bool navRow(int panel,const char *name,bool current) {
    const char *icons[]={"\uE0F9","\uE2F9","\uE1F2","\uE193","\uE55A","\uE19E","\uE55B","\uE29A","\uE11D","\uE24A","\uE0E2"};
    const auto a=ui::GetCursorScreenPos();
    const float h=px(28),w=ui::GetContentRegionAvail().x;
    ui::PushID(panel);
    bool click=ui::InvisibleButton("##nav",{w,h},ImGuiButtonFlags_EnableNav);
    auto dl=ui::GetWindowDrawList();
    ImVec2 b{a.x+w,a.y+h};
    if (current || ui::IsItemHovered()) dl->AddRectFilled(a,b,current ? UI_COL_SELECTED : UI_COL_RAISED);
    if (current) dl->AddRectFilled(a,{a.x+px(3),b.y},UI_COL_ACCENT);
    auto color=current ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY;
    ui::PushFont(nullptr,19);
    dl->AddText({a.x+px(9),a.y+px(2)+std::round((h-ui::GetFontSize())*.5f)},color,icons[panel]);
    ui::PopFont();
    dl->AddText({a.x+px(34),a.y+std::round((h-ui::GetFontSize())*.5f)},color,name);
    if (ui::IsItemFocused() && ui::GetIO().NavVisible) dl->AddRect(a,b,UI_COL_ACCENT);
    ui::PopID();
    return click;
}

/**
 * @brief Zpracuje svislý rozdělovač v mezeře mezi obsahem a inspektorem.
 * @param prefs Nastavení instance, mění se až tahem nebo dvojklikem.
 * @param key Pozice displeje a panelu v Preferences::inspectorWidths.
 * @param current Vykreslená šířka v logických bodech po omezení na velikost okna.
 * @param maximum Největší šířka v logických bodech při zachování prostoru pro data.
 * @param gap Šířka mezery v pixelech.
 * @param height Výška obou sousedních panelů v pixelech.
 * @pre Hlavní vlákno v kontejneru bezprostředně po ukončení levého panelu.
 * @post Připraví kreslení inspektoru na stejném řádku. Změna se projeví v dalším snímku.
 */
static void inspectorDivider(Preferences &prefs,unsigned key,int current,int maximum,float gap,float height) {
    ui::SameLine(0,0);
    ui::PushID((int)key);
    ui::InvisibleButton("##resizeInspector",{gap,height});
#ifdef TAPEMZ_UI_PROBE
    probeItem("resizeInspector");
#endif
    const auto lo=ui::GetItemRectMin();
    const float x=lo.x+gap*.5f, y=lo.y+height*.5f;
    const bool hot=ui::IsItemHovered() || ui::IsItemActive();
    if (hot) ui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    ui::GetWindowDrawList()->AddLine({x,y-px(18)},{x,y+px(18)},hot ? UI_COL_ACCENT : UI_COL_BORDER_CONTROL,px(2));
    ui::SetItemTooltip("%s",_("Drag to resize the inspector. Double-click to restore automatic width."));
    auto storage=ui::GetStateStorage();
    auto start=ui::GetID("dragStart");
    if (ui::IsItemActivated()) storage->SetInt(start,current);
    if (ui::IsItemHovered() && ui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        prefs.inspectorWidths.erase(key);
        storage->SetInt(start,0);
    }
    const auto initial=storage->GetInt(start);
    if (initial && ui::IsItemActive() && ui::IsMouseDragging(ImGuiMouseButton_Left)) {
        const auto delta=ui::GetMouseDragDelta(ImGuiMouseButton_Left).x/ui_scale_get();
        prefs.inspectorWidths[key]=std::clamp(initial-(int)std::round(delta),180,maximum);
    }
    ui::PopID();
    ui::SameLine(0,0);
}

bool lowWindow() { return ui::GetContentRegionAvail().y<px(310); }

void workspace(SDL_Window *window, Tape &t,const std::vector<std::unique_ptr<Tape>> &tapes,
               Preferences &prefs,unsigned display,float foot,const std::string &profile,audio::Session &line) {
    auto &tools = t.tools;
    const auto &d = *t.doc;
    const bool blocks = d.format == TAPE_TMZ || d.format == TAPE_TZX;
    const char *formats[] = { _("Raw"), "MZF / MZT", "ZX TAP", "TMZ", "TZX", "WAV" };
    auto &deck = tools.deck;
    deck.session = &line;
    const char *panels[] = { _("Info"), blocks ? _("Blocks") : _("Records"), _("Hexdump"), _("Report"),
                             _("Signal"), _("Export"), _("Recovery"), _("Edit"), _("Emulator"), _("Compare"), _("Control flow") };
    const float u = ui::GetFontSize();
    const bool compact = ui::GetContentRegionAvail().x < 65*u;
    // Šířka spodní lišty bez okrajů, stejná mez jako v Deck::controls(). Jinak by hlasitost nebyla nikde.
    const bool smallTransport = ui::GetContentRegionAvail().x-px(20) < 49*u;
    const bool folded=ui::GetContentRegionAvail().x<px(600);
    const bool popupDetails=ui::GetContentRegionAvail().x<px(916);
    const bool low=lowWindow();
    auto visible = [&](int i) {
        return !(i==Flow && !blocks) && !(i==Recovery && d.format!=TAPE_WAV) && !(i==Edit && d.format==TAPE_WAV) &&
               !(i==Machine && d.format==TAPE_RAW);
    };
    for (const auto &[i,key,label]:panelKeys)
        if (visible(i) && panelShortcut(ImGuiMod_Ctrl | key)) {
            t.show(i);
            if (i==Records || i==Report || i==Hex) ui::SetNavCursorVisible(false);
        }
    if (folded) {
        ui::SetCursorPosX(px(10));
        ui::SetNextItemWidth(8*u);
        if (ui_combo_begin("##panel",panels[t.panel])) {
            for (const auto &item:panelKeys)
                if (visible(item.panel) && ui::Selectable(panels[item.panel],t.panel==item.panel)) t.show(item.panel);
            ui_combo_end();
        }
        ui::SameLine();
        if (tool("\uE431",_("Details"),true,true)) ui::OpenPopup("details");
#ifdef TAPEMZ_UI_PROBE
        probeItem("hexDetails");
#endif
        ui::SetNextWindowSize({std::min(21*u,ui::GetWindowViewport()->Size.x*.9f),ui::GetWindowViewport()->Size.y*.72f});
        if (ui::BeginPopup("details")) {
            auto old=t.panel;
            inspector(window,t);
            if (t.panel!=old) ui::CloseCurrentPopup();
            ui::EndPopup();
        }
        if (t.issues) {
            ui::SameLine();
            if (tool("\uE193",_("Issues"),true,true)) t.show(Report);
        }
        ui::SameLine(0,px(14));
        ui::AlignTextToFramePadding();
        ui::TextColored(amber,"\uE4CA");
        ui::SameLine(0,px(6));
        mediaName(t.filename(),t.path,px(10));
    }
    const float gap=px(low ? 7 : compact ? 10 : UI_GROUP_GAP);
    const float height=std::max(px(80),ui::GetContentRegionAvail().y-px(46)-foot);
    const char *media=d.format==TAPE_MZF ? (d.count>1 ? "MZT" : "MZF") : formats[d.format];
    if (!folded) {
        ui::PushStyleColor(ImGuiCol_ChildBg,UI_COL_CARD);
        ui::PushStyleVar(ImGuiStyleVar_WindowPadding,{px(8),px(8)});
        ui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{px(8),0});
        ui::BeginChild("navigation",{px(compact ? 166 : 200),height},ImGuiChildFlags_AlwaysUseWindowPadding);
        ui::PopStyleColor();
        auto a=ui::GetWindowPos();
        auto dl=ui::GetWindowDrawList();
        const float right=a.x+ui::GetWindowWidth()-1;
        dl->AddLine({right,a.y},{right,a.y+height},UI_COL_BORDER);
        ui::PushStyleColor(ImGuiCol_ChildBg,UI_COL_PANEL);
        ui::PushStyleColor(ImGuiCol_Border,UI_COL_BORDER);
        ui::PushStyleVar(ImGuiStyleVar_ChildRounding,px(UI_RADIUS_CARD));
        ui::BeginChild("media",{0,px(52)},ImGuiChildFlags_Borders,ImGuiWindowFlags_NoScrollbar);
        const auto corner=ui::GetCursorScreenPos();
        const float nameWidth=ui::GetContentRegionAvail().x;
        mediaName(t.filename(),t.path,t.unsaved() ? px(12) : 0);
        if (t.unsaved()) {
            const ImVec2 dot{corner.x+nameWidth-px(4),corner.y+px(8)};
            ui::GetWindowDrawList()->AddCircleFilled(dot,px(4),UI_COL_ACCENT);
            if (ui::IsMouseHoveringRect({dot.x-px(6),dot.y-px(6)},{dot.x+px(6),dot.y+px(6)})) ui::SetTooltip("%s",_("Unsaved changes"));
        }
        ui::Dummy({0,px(3)});
        ui::TextColored(amber,"\uE4CA");
        ui::SameLine();
        captionText(media);
        ui::SameLine();
        ui::PushFont(nullptr,UI_FONT_SMALL);
        ui::TextColored(ui::ColorConvertU32ToFloat4(UI_COL_TEXT_SECONDARY),"%zu KB",(t.bytes.size()+1023)/1024);
        ui::PopFont();
        ui::EndChild();
        ui::PopStyleVar();
        ui::PopStyleColor(2);
        for (const auto &item:panelKeys) {
            const auto i=item.panel;
            if (height>=px(425) && (i==Info || i==Hex || i==Edit)) {
                ui::Dummy({0,px(15)});
                ui::SetCursorPosX(px(18));
                captionText(i==Info ? _("TAPE") : i==Hex ? _("DATA") : _("TOOLS"));
                ui::Dummy({0,px(7)});
            }
            if (visible(i) && navRow(i,panels[i],t.panel==i)) t.show(i);
        }
        ui::EndChild();
        ui::PopStyleVar(2);
        ui::SameLine(0,0);
    }
    ui::PushStyleVar(ImGuiStyleVar_WindowPadding,{gap,gap});
    ui::BeginChild("workspace",{0,height},ImGuiChildFlags_AlwaysUseWindowPadding);
    ui::PopStyleVar();
    const float width=ui::GetContentRegionAvail().x;
    if (popupDetails && !folded && t.panel==Report) {
        if (tool("\uE431",_("Details"))) ui::OpenPopup("sideDetails");
    }
    if (t.panel==Records) {
        const auto *entry=d.count ? &d.entries[t.selected] : nullptr;
        bool filtered=*t.filter && !std::binary_search(t.rows.begin(),t.rows.end(),t.selected);
        const bool mz=d.format==TAPE_MZF || d.format==TAPE_TMZ;
        const bool removable=d.format!=TAPE_WAV && d.format!=TAPE_RAW;
        const bool rename=mz && width>=px(480);
        const bool group=t.marked.size()>1;
        const char *waiting=_("Wait for the current operation before editing.");
        const char *getLabel=group ? _("Extract each MZF") : _("Get MZF");
        const auto spacing=ui::GetStyle().ItemSpacing.x;
        const float square=tapeui::toolWidth("",true);
        const float icons=(3+2*int(mz)+int(removable)+int(rename))*(square+spacing);
        ui::PushFont(nullptr,UI_FONT_SMALL);
        const float encodingWidth=ui::CalcTextSize(_("Encoding")).x+px(212)+2*spacing;
        ui::PopFont();
        const bool fullEncoding=mz && icons+encodingWidth+px(170)<=width;
        const float right=fullEncoding ? std::max(px(474),encodingWidth+px(170)) :
            (mz ? square+spacing : 0)+px(folded ? 108 : 170);
        float freeWidth=width-right-icons;
        auto compactLabel=[&](const char *text) {
            const float need=tapeui::toolWidth(text)-square;
            if (need>freeWidth) return true;
            freeWidth-=need;
            return false;
        };
        // Stejně jako v adresáři mzdisku mají výměna souborů a úpravy přednost před dalšími pohledy.
        const bool shortGet=mz && compactLabel(getLabel);
        const bool shortPut=mz && compactLabel(_("Put MZF"));
        const bool shortRemove=removable && compactLabel(_("Remove"));
        const bool shortRename=rename && compactLabel(_("Rename"));
        const bool shortEdit=compactLabel(_("Edit"));
        const bool shortHex=compactLabel(_("Hexdump"));
        const bool shortExport=compactLabel(_("Export"));
        if (mz) {
            const bool ready=!t.unmarked && !filtered && entry && !t.tools.future.valid() &&
                (group || tape_entry_mzf(entry,nullptr,0));
            if (tool("\uE0C8",getLabel,ready,shortGet,desktop::shortcutText("Ctrl+E").c_str(),t.tools.future.valid() ? waiting : _("Select a program first."))) {
                if (group) t.extractMarked=true;
                else extract(window,*entry,t.jp);
            }
            ui::SameLine();
            if (tool("\uE0C5",_("Put MZF"),!t.tools.future.valid(),shortPut,"Insert",waiting)) t.putPrograms=true;
#ifdef TAPEMZ_UI_PROBE
            probeItem("putPrograms");
#endif
            if (!t.tools.future.valid() && !ui::IsAnyItemActive() && !ui::GetIO().WantTextInput &&
                panelShortcut(ImGuiKey_Insert)) t.putPrograms=true;
            ui::SameLine();
        }
        if (removable) {
            if (tool("\uE18E",_("Remove"),entry && !filtered && !t.unmarked && !t.tools.future.valid(),shortRemove,"Del",
                     t.tools.future.valid() ? waiting : _("Select entries first.")))
                t.askRemove=true;
#ifdef TAPEMZ_UI_PROBE
            probeItem("removeTool");
#endif
            ui::SameLine();
        }
        if (rename) {
            const bool enabled=entry && !filtered && !t.unmarked && !group && !t.tools.future.valid() &&
                tape_entry_mzf(entry,nullptr,0);
            if (tool("\uE1F9",_("Rename"),enabled,shortRename,"F2",t.tools.future.valid() ? waiting : _("Select one program first."))) t.renaming.ask=true;
            ui::SameLine();
        }
        if (tool("\uE29A",_("Edit"),visible(Edit),shortEdit,desktop::shortcutText("Ctrl+6").c_str(),_("Not available for this tape format."))) t.show(Edit);
        ui::SameLine();
        if (tool("\uE1F2",_("Hexdump"),entry!=nullptr,shortHex,desktop::shortcutText("Ctrl+5").c_str(),_("No matching entries."))) t.show(Hex);
        ui::SameLine();
        if (tool("\uE19E",_("Export"),true,shortExport,desktop::shortcutText("Ctrl+8").c_str())) t.show(Export);
        ui::SameLine();
        ui::PushStyleVar(ImGuiStyleVar_FramePadding,{px(8),px(6)});
        // Stejný seznam v široké i úzké liště, znaková sada a podoba jména se volí najednou.
        const int encodingCount=tapeui::nameEncodingCount();
        int code=tapeui::nameEncoding(t.jp,t.nameStyle);
        const auto encode=[&](int choice) {
            tapeui::setNameEncoding(choice,t.jp,t.nameStyle);
            t.refresh=true;
        };
        if (mz && !fullEncoding) {
            if (tool("\uE0FE",_("Name encoding"),true,true)) ui::OpenPopup("names");
            if (ui::BeginPopup("names")) {
                for (int i=0;i<encodingCount;++i)
                    if (ui::MenuItem(tapeui::nameEncodings[i],nullptr,code==i)) encode(i);
                ui::EndPopup();
            }
            ui::SameLine();
        }
        if (fullEncoding) {
            ui::SetCursorPosX(std::max(ui::GetCursorPosX(),ui::GetWindowWidth()-gap-right));
            ui::AlignTextToFramePadding();
            captionText(_("Encoding"));
            ui::SameLine();
            ui::SetNextItemWidth(px(212));
            if (ui_combo("##encoding",&code,tapeui::nameEncodings,encodingCount)) encode(code);
            ui::SameLine();
        }
        if (panelShortcut(ImGuiMod_Ctrl|ImGuiKey_F)) ui::SetKeyboardFocusHere();
        ui::SetNextItemWidth(folded ? -1 : -px(36));
        std::string hint=std::string("\uE151  ")+_("Filter");
        if (ui::InputTextWithHint("##filter",hint.c_str(),t.filter,sizeof t.filter)) t.refresh=true;
        // Po potvrzení textu vrátíme šipky seznamu. Tab zůstává standardní navigací ImGui.
        if (ui::IsItemDeactivated() && (ui::IsKeyPressed(ImGuiKey_Enter,false) ||
            ui::IsKeyPressed(ImGuiKey_KeypadEnter,false))) ui::SetNavCursorVisible(false);
        if (!t.refresh && !ui::IsItemActive()) {
            const auto lo=ui::GetItemRectMin(), hi=ui::GetItemRectMax();
            const auto textWidth=ui::CalcTextSize(*t.filter ? t.filter : hint.c_str(),nullptr,false).x;
            const auto count=std::to_string(t.rows.size())+" / "+std::to_string(d.count);
            ui::PushFont(nullptr,UI_FONT_SMALL);
            const auto size=ui::CalcTextSize(count.c_str());
            if (hi.x-lo.x>=textWidth+size.x+px(28))
                ui::GetWindowDrawList()->AddText({hi.x-size.x-px(8),lo.y+std::round((hi.y-lo.y-size.y)/2)},
                                                 UI_COL_TEXT_SECONDARY,count.c_str());
            ui::PopFont();
        }
        ui::PopStyleVar();
        if (!folded) {
            ui::SameLine();
            if (tool("\uE431",_("Toggle inspector"),true,true)) {
                if (popupDetails) ui::OpenPopup("sideDetails");
                else t.showInspector=!t.showInspector;
            }
        }
        if (!low) ui::Dummy({0,gap-px(7)});
    }
    if (std::exchange(t.openDetails,false)) ui::OpenPopup("sideDetails");
    if (ui::IsPopupOpen("sideDetails")) {
        ui::SetNextWindowSize({std::min(px(325),width),ui::GetWindowViewport()->Size.y*.72f});
        if (ui::BeginPopup("sideDetails")) {
            auto old=t.panel;
            inspector(window,t);
            if (t.panel!=old) ui::CloseCurrentPopup();
            ui::EndPopup();
        }
    }
    hexGuard(t);
    const bool detail=!popupDetails && t.showInspector && (t.panel==Records || t.panel==Report || t.panel==Hex);
    const unsigned key=3*display+(t.panel==Hex ? 1u : t.panel==Report ? 2u : 0u);
    const auto savedWidth=prefs.inspectorWidths.find(key);
    const int maximum=std::clamp((int)((width-gap-px(420))/ui_scale_get()),180,640);
    const int points=std::min(maximum,savedWidth==prefs.inspectorWidths.end() ? (compact ? 198 : 240) : savedWidth->second);
    const float inspectorWidth=px((float)points);
    const float available=std::max(px(50),ui::GetContentRegionAvail().y-(t.panel==Records && !low ? px(24) : 0));
    ui::PushID((int)t.panel);
    ui::BeginChild("view",{detail ? -inspectorWidth-gap : 0,available});
    if (!low && (t.panel>=Signal || t.panel==Report)) {
        ui::AlignTextToFramePadding();
        ui::TextUnformatted(panels[t.panel]);
        ui::Separator();
        ui::Dummy({0,px(6)});
    }
    if (t.panel!=Records) {
        ui::PushStyleColor(ImGuiCol_Header,UI_COL_RAISED);
        ui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{px(8),px(6)});
        ui::PushStyleVar(ImGuiStyleVar_FramePadding,{px(8),px(5)});
    }
    const bool panelSpacing=t.panel!=Records;
    for (auto &notice : t.notices) ui::TextWrapped("%s",notice.c_str());
    switch (t.panel) {
        case Info: {
            ui::TextUnformatted(media);
            ui::SameLine(0,px(16));
            ui::TextColored(ui::ColorConvertU32ToFloat4(UI_COL_TEXT_SECONDARY),_("%u entries"),d.count);
            ui::SameLine(0,px(16));
            ui::Text("%zu B",t.bytes.size());
            ui::Dummy({0,px(8)});
            const bool pair=width>px(645);
            const float cardWidth=pair ? std::floor((width-gap)/2) : width;
            ui::PushStyleVar(ImGuiStyleVar_WindowPadding,{px(16),px(16)});
            ui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{px(8),px(8)});
            ui::PushStyleColor(ImGuiCol_ChildBg,UI_COL_CARD);
            ui::PushStyleColor(ImGuiCol_Border,UI_COL_BORDER);
            ui::BeginGroup();
            ui::BeginChild("source",{cardWidth,0},ImGuiChildFlags_Borders|ImGuiChildFlags_AutoResizeY);
            captionText(_("SOURCE"));
            ui::Separator();
            ui::TextWrapped("%s",t.path.c_str());
            property(_("Format"),media);
            if (blocks && t.bytes.size()>=10) property(_("Version"),std::to_string(t.bytes[8])+"."+std::to_string(t.bytes[9]));
            property(_("Source size"),std::to_string(t.original.empty() ? t.bytes.size() : t.original.size())+" B");
            if (!t.original.empty()) ui::TextWrapped("%s",_("The WAV is a decoded working copy. Hexdump also shows the original container."));
            if (d.format==TAPE_WAV && d.rate) {
                property(_("Sample rate"),std::to_string(d.rate)+" Hz");
                property(_("Channels"),std::to_string(d.channels));
                property(_("Bit depth"),std::to_string(d.bits));
                property(_("Frames"),std::to_string(d.frames));
                ui::Text(_("Duration: %.3f s"),double(d.frames)/d.rate);
            }
            if (d.format == TAPE_WAV && t.original.empty()) {
                if (auto frames = Recorder::recover(t.bytes)) {
                    ui::TextWrapped(_("Possible interrupted recording: %u complete frames. Use only for PCM16 recordings without trailing metadata. Extra chunks would be treated as sound."),frames);
                    if (controls::action(_("Save recovered WAV..."))) {
                        tape::Bytes recovered;
                        if (Recorder::recover(t.bytes,&recovered)) save_as(window,"recovered.wav",recovered);
                    }
                }
            }
            ui::EndChild();
            ui::BeginChild("validation",{cardWidth,0},ImGuiChildFlags_Borders|ImGuiChildFlags_AutoResizeY);
            captionText(_("TAPE STRUCTURE"));
            ui::Separator();
            property(_("Entries"),std::to_string(d.count));
            property(_("Issues"),std::to_string(t.issues));
            ui::TextWrapped("%s",_("Structural checks do not verify playback. Save changes to a new file."));
            if (tool("\uE193",_("Show report"))) t.show(Report);
            ui::EndChild();
            ui::EndGroup();
            if (pair) ui::SameLine(0,gap);
            ui::BeginChild("entryInfo",{cardWidth,0},ImGuiChildFlags_Borders|ImGuiChildFlags_AutoResizeY);
            inspector(window,t);
            ui::EndChild();
            ui::PopStyleColor(2);
            ui::PopStyleVar(2);
            break;
        }
        case Hex: hexdump(t,folded ? HexDetails::None : popupDetails ? HexDetails::Popup : HexDetails::Side); break;
        case Flow: {
            auto next=t.flow.draw(t,deck,tools.future.valid());
            if (next>=0) t.select((unsigned)next,!t.flow.playback);
            break;
        }
        case Compare:
            comparison(t,tapes);
            break;
        case Report: {
            ui::Text(_("%u entries"),d.count);
            ui::SameLine(0,px(16));
            if (t.issues) ui::TextColored(warning,_("%u issues"),t.issues);
            else ui::TextColored(ui::ColorConvertU32ToFloat4(UI_COL_GREEN_TEXT),"%s",_("No issues"));
            ui::SameLine(0,px(16));
            controls::secondary(_("Checked at %s"),t.checkedAt().c_str());
            const char *names[]{_("Text"),"CSV","JSON"};
            const char *files[]{"report.txt","report.csv","report.json"};
            ui::SetNextItemWidth(ui::GetFontSize()*6);
            ui_combo("##reportType",&t.reportType,names,3);
            ui::SameLine();
            if (controls::action(_("Save report..."))) {
                try {
                    auto data = tape::catalog(t,&tools.scan,(tape::ReportType)t.reportType,t.jp);
                    save_as(window,files[t.reportType],data);
                } catch (const std::exception &e) {
                    t.problem = e.what();
                }
            }
            if (!t.problem.empty()) ui::TextWrapped("%s",t.problem.c_str());
            records(t);
            break;
        }
        case Machine:
            t.emulator.draw(t,profile);
            break;
        case Edit:
            if (tools.future.valid()) {
                t.editor.abort();
                ui::TextWrapped("%s",_("Wait for the current operation before editing."));
            } else {
                auto selected = t.selected;
                bool jp = t.jp;
                t.editor.draw(t,t.jp,t.tools.options.choices);
                if (t.editor.inspectTag) {
                    t.show(Hex);
                    t.whole=false;
                    t.revealTag=std::move(t.editor.inspectTag);
                    t.editor.inspectTag.reset();
                }
                if (jp != t.jp) t.refresh = true;
                if (selected != t.selected) t.select(t.selected);
            }
            break;
        case Recovery:
            if (auto name = tools.recovery(d,t.bytes)) save_as(window,name,tools.output);
            break;
        case Signal:
        case Export: {
            if (tools.pending.target == tape::Target::Import && d.format == TAPE_RAW) {
                if (tools.future.valid()) {
                    ui::Text(_("Decoded frames: %u"),tools.progress.samples.load());
                    if (controls::action(_("Cancel import"))) tools.progress.cancel = true;
                } else {
                    controls::problem(tools.result.error.c_str());
                    if (controls::action(_("Retry import"),UI_BUTTON_PRIMARY)) tools.begin(d,t.bytes,tape::Target::Import,0);
                }
                break;
            }
            bool audio = t.panel == Signal;
            bool prepared = audio && !deck.signal.data.empty();
            if (!prepared || tools.future.valid() || !tools.result.error.empty() ||
                controls::fold(_("Recording settings"))) {
                const bool exportKeys=!audio && !tools.future.valid() && !ui::GetIO().WantTextInput &&
                    !ui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup);
                const bool previewKey=exportKeys && d.format!=TAPE_WAV && panelShortcut(ImGuiMod_Ctrl|ImGuiKey_Enter);
                const bool saveKey=exportKeys && panelShortcut(ImGuiMod_Ctrl|ImGuiMod_Shift|ImGuiKey_Enter);
                if (auto name = tools.draw(d,t.bytes,t.selected,audio,previewKey,saveKey))
                    save_as(window,name,tools.result.data,nullptr,false,&t);
            }
            if (!audio && !tools.future.valid() && !tools.result.exportJson.empty()) {
                const bool saveReport=controls::action(_("Save export report (JSON)...")) ||
                    (!ui::GetIO().WantTextInput && !ui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup) &&
                     panelShortcut(ImGuiMod_Ctrl|ImGuiKey_J));
#ifdef TAPEMZ_UI_PROBE
                probeItem("saveExportReport");
#endif
                if (saveReport) try {
                    auto report=tools.result.exportJson;
                    save_as(window,"export.json",report);
                } catch (const std::bad_alloc &) {
                    tools.result.error=_("Not enough memory to copy the export report.");
                }
            }
            if (d.format == TAPE_WAV && !audio && controls::action(_("Analyze and recover..."))) t.show(Recovery);
            if (audio) {
                if (d.format==TAPE_WAV && prepared && !tools.future.valid() && !ui::GetIO().WantTextInput &&
                    panelShortcut(ImGuiKey_M)) {
                    if (deck.cues.size()<4096) {
                        auto name=std::string(_("Marker"))+" "+std::to_string(deck.cues.size()+1);
                        auto next=deck.cues;
                        next.push_back({deck.head,deck.head,std::move(name)});
                        deck.replaceCues(std::move(next),t.version);
                    } else tools.result.error=_("The recording already has 4096 markers.");
                }
                if (d.format == TAPE_WAV && prepared && !tools.future.valid() &&
                    controls::fold(_("Session and markers"))) {
                    ui::PushID("session");
                    if (t.saved && tape::recordingName(t.filename()))
                        controls::check(_("Include the recording filename in the session"),&t.nameInSession);
                    if (controls::action(t.saved ? _("Save session...") : _("Save WAV first..."))) save_revision(window,t);
                    controls::beside(_("Open session..."));
                    if (controls::action(_("Open session..."))) browse(window,t.host);
                    controls::beside(_("Import markers..."));
                    if (controls::action(_("Import markers..."))) browse_labels(window,t);
                    if (!deck.cues.empty()) {
                        controls::beside(_("Export markers..."));
                        if (controls::action(_("Export markers..."))) {
                            auto labels = tape::cueLabels(deck.cues,d.rate);
                            save_as(window,"markers.txt",labels);
                        }
                    }
                    deck.annotations(t.version);
                    ui::PopID();
                }
                if (d.format != TAPE_WAV && prepared && !tools.future.valid() &&
                    controls::fold(_("Use prepared sound"))) {
                    controls::note(_("Uses the current mono signal before monitor gain. Tape stops become continuous audio. Prepare again to apply changed settings."));
                    bool all = controls::action(_("Open full WAV"));
                    controls::beside(_("Open selection as WAV"));
                    ui::BeginDisabled(deck.left >= deck.right);
                    bool part = controls::action(_("Open selection as WAV"));
                    controls::beside(_("Save selection..."));
                    bool save = controls::action(_("Save selection..."));
                    ui::EndDisabled();
                    if (all || part || save) {
                        try {
                            unsigned first = all ? 0 : deck.left;
                            unsigned last = all ? (unsigned)deck.signal.data.size() : deck.right;
                            if (!save && 44u+last-first > 128u*1024*1024)
                                throw std::runtime_error(_("Select a smaller range to open in the editor (128 MiB)."));
                            auto data = tape::waveClip(deck.signal,first,last);
                            if (save) save_as(window,"selection.wav",data);
                            else tools.rendered = std::move(data);
                        } catch (const std::exception &e) {
                            tools.result.error = e.what();
                        }
                    }
                }
                int idx = deck.draw(smallTransport,d.format);
                if (idx >= 0) t.select((unsigned)idx,false);
            }
            break;
        }
        default: records(t); break;
    }
    if (panelSpacing) { ui::PopStyleVar(2); ui::PopStyleColor(); }
    ui::EndChild();
    ui::PopID();
    if (detail) {
        inspectorDivider(prefs,key,points,maximum,gap,available);
        ui::PushStyleVar(ImGuiStyleVar_WindowPadding,{px(15),px(14)});
        ui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{px(8),px(7)});
        ui::PushStyleColor(ImGuiCol_ChildBg,UI_COL_CARD);
        ui::PushStyleColor(ImGuiCol_Border,UI_COL_BORDER);
        ui::BeginChild("inspector",{0,available},ImGuiChildFlags_Borders);
        ui::PopStyleColor(2);
        inspector(window,t);
        ui::EndChild();
        ui::PopStyleVar(2);
    }
    if (std::exchange(t.editor.askRemove,false)) {
        t.markActive();
        t.askRemove=true;
    }
    confirmRemoval(t);
    if (t.panel==Records && !low) {
        ui::SetCursorPosY(ui::GetCursorPosY()+px(4));
        ui::PushFont(nullptr,UI_FONT_SMALL);
        ui::TextColored(ui::ColorConvertU32ToFloat4(UI_COL_TEXT_SECONDARY),_("%zu / %u entries"),t.rows.size(),d.count);
        ui::SameLine();
        if (t.marked.size()>1) {
            ui::TextColored(amber,_("%zu selected"),t.marked.size());
            ui::SameLine();
        }
        if (t.issues) {
            ui::TextColored(warning,_("%u issues"),t.issues);
            if (ui::IsItemClicked()) t.show(Report);
        } else ui::TextColored(ui::ColorConvertU32ToFloat4(UI_COL_TEXT_SECONDARY),"%s",_("No issues"));
        ui::PopFont();
    }
    ui::EndChild();
    ui::Separator();
    ui::SetCursorPos({px(10),ui::GetCursorPosY()+px(4)});
    ui::BeginChild("transport",{-px(10),px(36)},0,ImGuiWindowFlags_NoScrollbar);
    auto drag=ui::GetDragDropPayload();
    DragEntry dragged{};
    if (drag && drag->IsDataType("TapeMZ.entry") && drag->DataSize==sizeof(dragged))
        SDL_memcpy(&dragged,drag->Data,sizeof(dragged));
    if (dragged.source && (dragged.source!=t.identity || t.reorderable()) && !tools.future.valid() &&
        d.format!=TAPE_RAW && d.format!=TAPE_WAV) {
        ui::Button(_("Drop here to append to the end of the tape"),{-1,px(30)});
#ifdef TAPEMZ_UI_PROBE
        if (!t.host) probeItem("append");
#endif
        entryTarget(t,d.count);
    } else if (!deck.signal.data.empty()) {
        ui::PushStyleVar(ImGuiStyleVar_FramePadding,{px(7),px(6)});
        int idx = deck.controls();
        ui::PopStyleVar();
        if (idx >= 0) t.select((unsigned)idx,false);
    } else if (tools.future.valid()) {
        ui::Text(_("Processing source index %u"), tools.progress.entry.load());
        ui::SameLine();
        if (controls::action(_("Cancel"))) tools.progress.cancel = true;
    } else if (t.panel == Signal || t.panel == Export) {
        controls::secondary("%s", _("The source file remains unchanged."));
    } else {
        ui::BeginDisabled(!d.count || d.format == TAPE_RAW);
        if (tool("\uE080",_("Play"),true,folded) || (!ui::GetIO().WantTextInput &&
            !(t.panel==Export && ui::GetCurrentContext()->NavCursorVisible) && panelShortcut(ImGuiKey_Space))) {
            tools.begin(d,t.bytes,tape::Target::Audio,t.selected,true);
            t.show(Signal);
        }
        ui::EndDisabled();
        ui::SameLine();
        ui::BeginGroup();
        position_bar(t);
        ui::EndGroup();
    }
    ui::EndChild();
}

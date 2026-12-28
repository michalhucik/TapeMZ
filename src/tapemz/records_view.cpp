/**
 * @file records_view.cpp
 * @brief Kreslení a klávesy seznamu záznamů. Kontrakt je v hlavičce.
 */
#include "records_view.hpp"
#include "browser.hpp"
#include "controls.hpp"
#include "desktop_input.hpp"
#include "imgui_internal.h"
#include "libs/mzf/mzf.h"
#include "libs/sharpmz_ascii/sharpmz_ascii.h"
#include "question.hpp"
#include "tape_colors.hpp"
#include "uikit/mz_vcode.h"
#include "uikit/mzglyphs.h"
#include "uikit/toolbar.hpp"
#include "uikit/ui_fonts.h"
#include "uikit/ui_tokens.h"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <libintl.h>
#include <string>
#include <utility>
#include <vector>

/** @brief Přeloží text rozhraní v aktuálním katalogu. Argument vyhodnotí jednou. */
#define _(s) gettext(s)

namespace ui = ImGui;
using tapeui::px;
using tapeui::tool;
using controls::captionText;

/** @brief Barva výběru a symbolu kazety na tmavém pozadí. */
static const ImVec4 amber=ui::ColorConvertU32ToFloat4(UI_COL_ACCENT_TEXT);
/** @brief Barva upozornění doplněného slovní diagnózou. */
static const ImVec4 warning=ui::ColorConvertU32ToFloat4(UI_COL_RED_TEXT);

/**
 * @brief Zobrazí název podle sady Sharp MZ stejně jako v adresáři mzdisku.
 * @param t Živý dokument s nastavením zobrazení, jehož bajty se nemění.
 * @param e Ověřená položka dokumentu. Bez hlavičky se použije běžný popis.
 * Textové režimy zobrazují nejvýše 16 znaků. Surový náhled zobrazí navíc i pozici terminátoru.
 * @pre Aktivní buňka tabulky. Při chybějícím písmu CG zůstává čitelný text UTF-8.
 * @post Vrátí původní písmo, neukládá odkazy. Vyhledávání používá textové jméno.
 */
static void entryName(const Tape &t,const TapeEntry &e) {
    if (!e.header || e.speed || !t.nameStyle || (t.nameStyle>=2 && !ui_font_sharp())) {
        ui::TextUnformatted(t.label(e).c_str());
        return;
    }
    std::string name;
    for (unsigned i=1;i<=MZF_FILE_NAME_LENGTH && e.header[i]!=MZF_FNAME_TERMINATOR && e.header[i];++i) {
        auto c=e.header[i];
        if (t.nameStyle==1) {
            auto a=t.jp ? sharpmz_jp_cnv_from(c) : sharpmz_cnv_from(c);
            name+=a>=32 && a<127 ? (char)a : '?';
        } else {
            auto code=mz_vcode_from_ascii_dump(c,t.jp ? MZ_VCODE_JP : MZ_VCODE_EU);
            auto set=t.jp ? (t.nameStyle==2 ? MZGLYPHS_JP1 : MZGLYPHS_JP2) :
                            (t.nameStyle==2 ? MZGLYPHS_EU1 : MZGLYPHS_EU2);
            char buf[8];
            mzglyphs_to_utf8_buf(code,set,buf);
            name+=buf;
        }
    }
    if (name.empty()) { ui::TextUnformatted(t.label(e).c_str()); return; }
    if (t.nameStyle>=2) {
        const auto start=ui::GetCursorScreenPos();
        const float cell=ui::CalcTextSize("W").x;
        const float h=ui::GetTextLineHeight();
        ui::PushFont(ui_font_sharp(),13);
        /* Převod mzglyphs vydává pro každý znak právě tři bajty UTF-8. */
        for (size_t i=0;i<name.size();i+=3) {
            const char *c=name.data()+i;
            auto size=ui::CalcTextSize(c,c+3);
            ImVec2 at{start.x+cell*(i/3)+std::round((cell-size.x)*.5f),start.y+std::round((h-size.y)*.5f)};
            ui::GetWindowDrawList()->AddText(at,ui::GetColorU32(ImGuiCol_Text),c,c+3);
        }
        ui::PopFont();
        ui::Dummy({cell*(name.size()/3),h});
    } else ui::TextUnformatted(name.c_str());
    if (ui::IsItemHovered()) ui::SetTooltip("%s",t.label(e).c_str());
}

void entryTarget(Tape &t,unsigned after) {
    if (t.tools.future.valid() || t.doc->format==TAPE_RAW || t.doc->format==TAPE_WAV) return;
    auto payload=ui::GetDragDropPayload();
    if (!payload || !payload->IsDataType("TapeMZ.entry") || payload->DataSize!=sizeof(DragEntry)) return;
    DragEntry item;
    SDL_memcpy(&item,payload->Data,sizeof(item));
    const bool move=item.source==t.identity;
    if (move && !t.reorderable()) return;
    if (!ui::BeginDragDropTarget()) return;
    const auto flags=move ? ImGuiDragDropFlags_AcceptBeforeDelivery|ImGuiDragDropFlags_AcceptNoDrawDefaultRect : 0;
    if (auto accepted=ui::AcceptDragDropPayload("TapeMZ.entry",flags)) {
        if (move) {
            const auto lo=ui::GetItemRectMin(),hi=ui::GetItemRectMax();
            const bool below=after<t.doc->count && ui::GetIO().MousePos.y>=(lo.y+hi.y)*.5f;
            const float edge=below ? hi.y-px(1) : lo.y+px(1);
            ui::GetWindowDrawList()->AddLine({lo.x,edge},{hi.x,edge},UI_COL_ACCENT,px(2));
            if (below) ++after;
            t.orderFrame=ui::GetFrameCount();
        }
        if (accepted->IsDelivery()) {
            t.incoming=item;
            t.incomingMove=!move && ui::GetIO().KeyCtrl;
            t.after=after;
        }
    }
    ui::EndDragDropTarget();
}

/** @brief Posune kurzor tak, aby text skončil u pravého okraje buňky. Delší text nechá vlevo.
 * @param text Vypůjčený text příštího prvku. @pre Aktivní buňka tabulky a písmo, kterým se text nakreslí. */
static void alignRight(const char *text) {
    ui::SetCursorPosX(ui::GetCursorPosX()+std::max(0.f,ui::GetContentRegionAvail().x-ui::CalcTextSize(text).x));
}

/**
 * @brief Vykreslí zaškrtávací pole v řádku nebo třípolohovém záhlaví jako v adresáři mzdisku.
 * @param id Unikátní klíč v aktuálním rozsahu ImGui.
 * @param checked Počet označených položek v rozsahu od nuly do total.
 * @param total Počet viditelných položek, u řádku jedna.
 * @pre Aktivní buňka tabulky na hlavním vlákně s nenulovým total.
 * @return True po stisku myší nebo klávesnicí. Výběr mění volající.
 */
static bool rowCheck(const char *id,size_t checked,size_t total) {
    const auto p=ui::GetCursorScreenPos();
    const float h=px(16),box=px(18);
    const bool pressed=ui::InvisibleButton(id,{box,h},ImGuiButtonFlags_EnableNav);
    auto dl=ui::GetWindowDrawList();
    const float y=p.y+std::floor((h-box)*.5f);
    const ImVec2 a{p.x,y},b{p.x+box,y+box};
    const bool hover=ui::IsItemHovered();
    if (checked) {
        dl->AddRectFilled(a,b,UI_COL_ACCENT,px(4));
        const auto ink=UI_COL_CARD;
        if (checked<total) dl->AddLine({p.x+px(4),y+box*.5f},{p.x+box-px(4),y+box*.5f},ink,px(2));
        else {
            const ImVec2 points[]={{p.x+px(4),y+px(9)},{p.x+px(8),y+px(13)},{p.x+px(14),y+px(5)}};
            dl->AddPolyline(points,3,ink,px(2),ImDrawFlags_None);
        }
    } else dl->AddRectFilled(a,b,hover ? UI_COL_PRESSED : UI_COL_RAISED,px(4));
    if (!checked || hover) dl->AddRect(a,b,hover ? UI_COL_TEXT : UI_COL_BORDER_CONTROL,px(4));
    return pressed;
}

void confirmRemoval(Tape &t) {
    if (t.unmarked) t.askRemove=false;
    if (!t.askRemove) return;
    const bool blocks=t.doc->format==TAPE_TMZ || t.doc->format==TAPE_TZX;
    std::vector<std::string> items;
    auto add=[&](unsigned i) {
        const auto &e=t.doc->entries[i];
        char head[64];
        snprintf(head,sizeof head,"#%u   %08Xh   %u B   ",blocks ? i : i+1,e.offset,e.size);
        items.push_back(head+t.label(e));
    };
    for (unsigned i:t.chosen(t.selected)) add(i);
    if (question::remove(t.askRemove,items)) t.confirmRemove=true;
#ifdef TAPEMZ_UI_PROBE
    if (t.askRemove) probeDialog("confirmRemoval");
#endif
}

/**
 * @brief Ovládá kurzor seznamu bez přesunu fokusu na jednotlivé ovládací prvky.
 * @param t Aktivní dokument s aktuálním filtrem a pořadím zobrazení.
 * @param multi True pro upravitelné záznamy, kde Shift rozšiřuje výběr od kotvy.
 * @pre Na vlákně GUI po záhlaví tabulky uvnitř posuvného okna, s písmem datových řádků.
 * @return True pro otevření detailu aktivního řádku, jinak false i při prázdném seznamu.
 * @post Pohyb vybere viditelnou položku a vyžádá její zobrazení. Při psaní, v nabídce
 * nebo při navigaci mezi ovládacími prvky ponechá klávesy běžné obsluze ImGui.
 */
static bool recordKeys(Tape &t,bool multi) {
    auto &io=ui::GetIO();
    if (t.rows.empty() || io.WantTextInput || io.KeyCtrl || io.KeyAlt || io.KeySuper ||
        ui::IsAnyItemActive() || browserActive() || ui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup) ||
        !ui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || ui::GetCurrentContext()->NavCursorVisible)
        return false;
    auto owner=ui::GetID("##recordKeys");
    for (auto k:{ImGuiKey_UpArrow,ImGuiKey_DownArrow,ImGuiKey_Home,ImGuiKey_End,
                 ImGuiKey_PageUp,ImGuiKey_PageDown,ImGuiKey_Enter,ImGuiKey_KeypadEnter})
        ui::SetKeyOwner(k,owner);
    if (!io.KeyShift && (ui::IsKeyPressed(ImGuiKey_Enter,false) || ui::IsKeyPressed(ImGuiKey_KeypadEnter,false)))
        return true;
    const auto height=std::max(px(28),ui::GetTextLineHeight()+2*ui::GetStyle().CellPadding.y);
    const int page=std::max(1,int(ui::GetWindowHeight()/height)-2);
    const std::pair<ImGuiKey,RecordStep> steps[]={{ImGuiKey_DownArrow,RecordStep::Down},{ImGuiKey_UpArrow,RecordStep::Up},
        {ImGuiKey_Home,RecordStep::First},{ImGuiKey_End,RecordStep::Last},
        {ImGuiKey_PageUp,RecordStep::PageUp},{ImGuiKey_PageDown,RecordStep::PageDown}};
    for (const auto &[key,step]:steps) if (ui::IsKeyPressed(key)) {
        if (const auto next=t.target(step,t.selected,page)) t.mark(*next,false,multi && io.KeyShift);
        break;
    }
    return false;
}

void records(Tape &t) {
    const bool rebuild=t.refresh;
    if (t.refresh) t.refilterRows();
    bool editable=t.doc->format!=TAPE_WAV && t.doc->format!=TAPE_RAW && !t.tools.future.valid();
    const bool checks=editable && t.panel==Records;
    auto canRename=[&]() {
        return (t.doc->format==TAPE_MZF || t.doc->format==TAPE_TMZ) && !t.unmarked && t.marked.size()<=1 && !t.rows.empty() &&
            tape_entry_mzf(&t.doc->entries[t.selected],nullptr,0);
    };
    auto publishGroup=[&]() {
        auto ok=Editor::publish(t,t.chosen(t.selected));
        t.copyResult={ok,ok ? _("Copied to the system clipboard. Keep this instance open until you paste.") : t.problem};
    };
    auto copyGroup=[&]() {
        auto ok=Editor::copyRows(t,t.chosen(t.selected));
        t.copyResult={ok,ok ? _("Copied to the tape clipboard.") : t.problem};
    };
    if (editable && t.panel==Records && !ui::GetIO().WantTextInput && !ui::GetDragDropPayload()) {
        if (!t.unmarked && !t.rows.empty() && panelShortcut(ImGuiMod_Ctrl|ImGuiMod_Shift|ImGuiKey_C)) publishGroup();
        if (panelShortcut(ImGuiMod_Ctrl|ImGuiMod_Shift|ImGuiKey_Insert)) {
            t.systemPaste=true;
            t.pasteRequested=tape::Action::Append;
        }
        if (!t.rows.empty() && panelShortcut(ImGuiMod_Ctrl|ImGuiKey_A)) t.markAll(t.selected);
        if (canRename() && panelShortcut(ImGuiKey_F2)) t.renaming.ask=true;
        if (!t.rows.empty() && !t.unmarked && panelShortcut(ImGuiKey_Delete)) t.askRemove=true;
        if (!t.unmarked && !t.rows.empty() && panelShortcut(ImGuiMod_Ctrl|ImGuiKey_C)) copyGroup();
        if ((!t.rows.empty() || !t.doc->count) && panelShortcut(ImGuiMod_Ctrl|ImGuiKey_V))
            t.pasteRequested=tape::Action::Insert;
        if (panelShortcut(ImGuiMod_Ctrl|ImGuiMod_Shift|ImGuiKey_V))
            t.pasteRequested=tape::Action::Append;
    }
    if (t.rows.empty()) {
        controls::secondary("%s", t.panel == Report ? _("No issues found.") : _("No matching entries."));
        return;
    }
    const float u = ui::GetFontSize();
    const bool wide = ui::GetContentRegionAvail().x > 39*u;
    const bool blocks = t.doc->format == TAPE_TZX || t.doc->format == TAPE_TMZ;
    const bool addresses=t.doc->format==TAPE_MZF && wide;
    const auto &deck=t.tools.deck;
    const bool times=!deck.signal.route.empty() && ui::GetContentRegionAvail().x>(addresses ? 54 : 45)*u;
    ui::PushStyleVar(ImGuiStyleVar_CellPadding,{px(8),px(6)});
    ui::PushStyleColor(ImGuiCol_Header,UI_COL_SELECTED);
    if (!ui::BeginTable(checks ? "records" : "entries",(addresses ? 8 : wide ? 6 : 4)+int(checks)+int(times),ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                        ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable | ImGuiTableFlags_Sortable | ImGuiTableFlags_SortTristate)) {
        ui::PopStyleColor();
        ui::PopStyleVar();
        return;
    }
    ui::TableSetupScrollFreeze(0,1);
    if (checks) ui::TableSetupColumn("##marks",ImGuiTableColumnFlags_WidthFixed|ImGuiTableColumnFlags_NoResize|ImGuiTableColumnFlags_NoSort,px(18));
    ui::TableSetupColumn("#",ImGuiTableColumnFlags_WidthFixed,t.doc->count>999 ? px(54) : px(24),Physical);
    if (wide) ui::TableSetupColumn(blocks ? _("ID") : _("TYPE"),ImGuiTableColumnFlags_WidthFixed,px(36),Kind);
    ui::TableSetupColumn(_("NAME"),ImGuiTableColumnFlags_WidthStretch,0,Title);
    ui::TableSetupColumn(_("BYTES"),ImGuiTableColumnFlags_WidthFixed,px(58),Length);
    if (addresses) {
        ui::TableSetupColumn(_("START"),ImGuiTableColumnFlags_WidthFixed,px(48),LoadAddress);
        ui::TableSetupColumn(_("EXEC"),ImGuiTableColumnFlags_WidthFixed,px(48),RunAddress);
    }
    if (wide) ui::TableSetupColumn(_("OFFSET"),ImGuiTableColumnFlags_WidthFixed,px(76),FileOffset);
    if (times) ui::TableSetupColumn(_("Start (s)"),ImGuiTableColumnFlags_WidthFixed,px(99),FirstTime);
    ui::TableSetupColumn(_("STATUS"),ImGuiTableColumnFlags_WidthFixed,px(86),Condition);
    ui::PushFont(nullptr,UI_FONT_SMALL);
    ui::PushStyleColor(ImGuiCol_Text,UI_COL_TEXT_SECONDARY);
    ui::TableNextRow(ImGuiTableRowFlags_Headers,px(28));
    for (int col=0;col<ui::TableGetColumnCount();++col) {
        ui::TableNextColumn();
        if (checks && !col) {
            const size_t count=t.chosen(t.selected).size();
            const bool all=count==t.rows.size();
            if (rowCheck("##checkAll",count,t.rows.size())) {
                if (all) t.markNone();
                else t.markAll(t.selected);
            }
#ifdef TAPEMZ_UI_PROBE
            if (t.host) probeItem("markAll");
#endif
            if (ui::IsItemHovered()) ui::SetTooltip("%s",all ? _("Clear selection") : _("Select all visible"));
        } else {
            ui::TableHeader(ui::TableGetColumnName(col));
#ifdef TAPEMZ_UI_PROBE
            if (times && col==ui::TableGetColumnCount()-2) probeItem("sortTime");
            if (col==int(checks)+1+int(wide)) probeItem("sortName");
            if (col==int(checks)+2+int(wide)) probeItem("sortBytes");
#endif
        }
    }
    ui::PopStyleColor();
    ui::PopFont();
    auto specs=ui::TableGetSortSpecs();
    if (rebuild || t.sortedSignal!=deck.generation || (specs && specs->SpecsDirty)) {
        t.sortedSignal=deck.generation;
        if (specs && specs->SpecsCount)
            t.sortRows(RecordColumn(specs->Specs[0].ColumnUserID),specs->Specs[0].SortDirection==ImGuiSortDirection_Descending);
        else t.sortRows({},false);
        if (specs) specs->SpecsDirty=false;
    }
    ui::PushFont(ui_font_mono(),16);
    auto openDetail=[&]() {
        const auto &entry=t.doc->entries[t.selected];
        const bool issue=t.panel==Report && t.original.empty();
        t.show(Hex,!issue && entry.header && !entry.speed);
        t.revealIssue=issue;
    };
    bool detail=recordKeys(t,checks);
    auto &targets=t.fileRows;
    targets.visible.clear();
    targets.highlight.reset();
    targets.version=t.version;
    targets.frame=ui::GetFrameCount();
    const bool canDrop=checks && t.reorderable() && (t.doc->format==TAPE_MZF || t.doc->format==TAPE_TMZ);
    ImGuiListClipper clip;
    clip.Begin((int)t.rows.size());
#ifdef TAPEMZ_UI_PROBE
    // Žádané řádky musí mít i mimo výřez souřadnice pro posun před kliknutím.
    if (SDL_getenv("TAPEMZ_REMOVE") && t.rows.size()>=4) clip.IncludeItemByIndex(3);
#endif
    if (t.reveal) {
        auto pos=t.position(t.selected);
        if (pos<t.rows.size()) clip.IncludeItemByIndex((int)pos);
    }
    while (clip.Step()) for (int j = clip.DisplayStart; j < clip.DisplayEnd; ++j) {
        unsigned i = t.displayRows()[j];
        const auto &e = t.doc->entries[i];
        ui::TableNextRow(0,px(28));
        ui::TableNextColumn();
        const bool marked=t.isMarked(i,t.selected);
        if (marked) ui::TableSetBgColor(ImGuiTableBgTarget_RowBg0,UI_COL_SELECTED);
        ui::PushID((int)i);
        auto number = std::to_string(blocks ? i : i+1);
        const auto cell=ui::GetCursorScreenPos();
        if (t.selected==i) {
            const float edge=cell.x-ui::GetStyle().CellPadding.x+px(1);
            ui::GetWindowDrawList()->AddRectFilled({edge,cell.y-px(1)},
                {edge+px(3),cell.y+ui::GetTextLineHeight()+px(1)},UI_COL_ACCENT);
        }
        if (checks) {
            if (rowCheck("##mark",marked,1)) {
                t.doublePress.reset();
                t.mark(i,true,false);
                t.reveal=false;
            }
#ifdef TAPEMZ_UI_PROBE
            if ((t.host || SDL_getenv("TAPEMZ_EXTRACT_ROWS")) && j<5) probeItem(("mark"+std::to_string(j)).c_str());
#endif
            ui::TableNextColumn();
        }
        alignRight(number.c_str());
        // Selectable přesahuje o půl mezery na každou stranu, takhle pokryje i okraje buňky a řádky na sebe navážou.
        ui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{ui::GetStyle().ItemSpacing.x,2*ui::GetStyle().CellPadding.y});
        const bool activated=ui::Selectable(number.c_str(),marked,ImGuiSelectableFlags_SpanAllColumns);
        ui::PopStyleVar();
        if (canDrop) targets.add(i);
        if (t.reveal && t.selected==i) {
            if (!j) ui::SetScrollY(0);
            else ui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
        }
#ifdef TAPEMZ_UI_PROBE
        if (SDL_getenv("TAPEMZ_KEYS") && t.selected==i) probeItem("activeRecord");
#endif
        if (ui::IsItemClicked(0)) {
            t.doublePress.reset();
            if (ui::IsMouseDoubleClicked(0) && !ui::GetIO().KeyCtrl && !ui::GetIO().KeyShift) t.doublePress=i;
        }
        if (activated) {
            bool multi=editable && t.panel==Records;
            t.mark(i,multi && ui::GetIO().KeyCtrl,multi && ui::GetIO().KeyShift);
            if (t.doublePress==i && ui::IsMouseReleased(0) && !ui::IsMouseDragging(0)) {
                t.doublePress.reset();
                // Řádek MZF a MZT je soubor, dvojklik ho uloží jako v adresáři mzdisku. Blok otevře výpis.
                if (checks && t.doc->format==TAPE_MZF && tape_entry_mzf(&e,nullptr,0)) t.extractSelected=true;
                else detail=true;
            }
        }
#ifdef TAPEMZ_UI_PROBE
        // Střed celého řádku může ležet na úchytu pro změnu šířky sloupce.
        if ((t.host || SDL_getenv("TAPEMZ_REORDER") || SDL_getenv("TAPEMZ_SORT") || SDL_getenv("TAPEMZ_SIDES") ||
             SDL_getenv("TAPEMZ_REMOVE")) && j<5)
            probeItem(("row"+std::to_string(j)).c_str(),SDL_getenv("TAPEMZ_SORT") ? px(106) : 0);
        if (!j) {
            probeItem("record");
            probeItem(t.host ? "source" : "destination");
        }
#endif
        if (e.status==TAPE_OK && t.doc->format!=TAPE_WAV && t.doc->format!=TAPE_RAW &&
            ui::BeginDragDropSource(ImGuiDragDropFlags_PayloadAutoExpire)) {
            t.doublePress.reset();
            const auto payload=ui::GetDragDropPayload();
            if (!payload || !payload->IsDataType("TapeMZ.entry")) {
                if (marked && !t.marked.empty()) t.dragRows=t.marked;
                else t.dragRows.assign(1,i);
            }
            const DragEntry item{t.identity,t.version,t.dragRows.size()};
            ui::SetDragDropPayload("TapeMZ.entry",&item,sizeof(item),ImGuiCond_Once);
            char what[512];
            if (item.count>1) ImFormatString(what,sizeof what,_("%zu selected"),item.count);
            else ImFormatString(what,sizeof what,"%s  /  %s",t.filename(),t.label(e).c_str());
            const bool ctrl=ui::GetIO().KeyCtrl;
            // Cíl se kreslí až po zdroji, proto platí i předchozí snímek.
            if (t.orderFrame>=ui::GetFrameCount()-1) {
                ui::TextUnformatted(what);
                ui::TextUnformatted(_("Drop at the line to move on this tape."));
                ui::TextUnformatted(_("Drop on another tape to copy after a row or on the bottom bar to append."));
            } else {
                ui::Text(ctrl ? _("Move: %s") : _("Copy: %s"),what);
                if (!ctrl) ui::TextUnformatted(_("Hold Ctrl to move to the other tape instead of copying."));
            }
            ui::EndDragDropSource();
        }
        entryTarget(t,i);
        if (editable && t.panel==Records && ui::BeginPopupContextItem("entryActions")) {
            if (!marked) t.mark(i,false,false);
            if (ui::MenuItem(_("Select all visible"),desktop::shortcutText("Ctrl+A").c_str())) t.markAll(t.selected);
            if (ui::MenuItem(_("Clear selection"))) t.markNone();
            ui::Separator();
            if (t.doc->format==TAPE_MZF || t.doc->format==TAPE_TMZ) {
                const bool group=t.marked.size()>1;
                if (ui::MenuItem(group ? _("Extract each MZF") : _("Get MZF"),desktop::shortcutText("Ctrl+E").c_str(),false,group || tape_entry_mzf(&e,nullptr,0))) {
                    if (group) t.extractMarked=true;
                    else t.extractSelected=true;
                }
                if (ui::MenuItem(_("Put MZF"),"Insert")) t.putPrograms=true;
                if (ui::MenuItem(_("Rename"),"F2",false,canRename())) t.renaming.ask=true;
            }
            if (ui::MenuItem(_("Remove"),"Del")) t.askRemove=true;
            ui::Separator();
            for (const auto &[panel,name]:{std::pair{Edit,_("Edit")},{Hex,_("Hexdump")},{Export,_("Export")}}) {
                const auto key=std::find_if(std::begin(panelKeys),std::end(panelKeys),[p=panel](const auto &k) { return k.panel==p; });
                if (ui::MenuItem(name,desktop::shortcutText(key->label).c_str())) t.show(panel);
            }
            ui::Separator();
            if (ui::MenuItem(_("Copy selection"),desktop::shortcutText("Ctrl+C").c_str())) copyGroup();
#ifdef TAPEMZ_UI_PROBE
            probeItem("copyRows");
#endif
            if (ui::MenuItem(_("Paste after this row"),desktop::shortcutText("Ctrl+V").c_str(),false,Editor::hasEntries())) {
                t.select(i);
                t.pasteRequested=tape::Action::Insert;
            }
#ifdef TAPEMZ_UI_PROBE
            probeItem("insertRows");
#endif
            if (ui::MenuItem(_("Paste at end"),desktop::shortcutText("Ctrl+Shift+V").c_str(),false,Editor::hasEntries()))
                t.pasteRequested=tape::Action::Append;
#ifdef TAPEMZ_UI_PROBE
            probeItem("appendRows");
#endif
            ui::Separator();
            if (ui::MenuItem(_("Copy to system clipboard"),desktop::shortcutText("Ctrl+Shift+C").c_str())) publishGroup();
            if (ui::MenuItem(_("Insert from system clipboard"))) {
                t.select(i);
                t.systemPaste=true;
                t.pasteRequested=tape::Action::Insert;
            }
            if (ui::MenuItem(_("Append from system clipboard"),desktop::shortcutText("Ctrl+Shift+Insert").c_str())) {
                t.systemPaste=true;
                t.pasteRequested=tape::Action::Append;
            }
            ui::EndPopup();
        }

        ui::PopID();
        if (wide) {
            ui::TableNextColumn();
            if (e.speed) ui::TextUnformatted("SPD");
            else ui::Text("%02Xh",e.header && !blocks ? e.header[0] : e.id);
        }
        ui::TableNextColumn();
        entryName(t,e);
        if (e.header && !e.speed && ui::IsItemHovered(ImGuiHoveredFlags_AllowWhenOverlappedByItem |
                                                      ImGuiHoveredFlags_DelayNormal)) {
            ui::BeginTooltip();
            ui::TextUnformatted(_("Name bytes"));
            for (unsigned k=1;k<=MZF_FNAME_FULL_LENGTH;++k) {
                if (k!=1 && k!=9) ui::SameLine(0,px(6));
                ui::Text("%02X",e.header[k]);
            }
            ui::EndTooltip();
        }
        ui::TableNextColumn();
        const auto bytes=std::to_string(e.size);
        alignRight(bytes.c_str());
        ui::TextUnformatted(bytes.c_str());
        if (addresses) for (auto off:{20,22}) {
            ui::TableNextColumn();
            if (e.header && !e.speed) ui::Text("%04Xh",e.header[off]+256*e.header[off+1]);
        }
        if (wide) { ui::TableNextColumn(); ui::Text("%08X",e.offset); }
        if (times) {
            ui::TableNextColumn();
            unsigned count=0;
            auto visit=deck.firstVisit(i,&count);
            if (visit) ui::Text("%.3f",double(visit->begin)/deck.signal.rate);
            else ui::TextDisabled("-");
            if (ui::IsItemHovered(ImGuiHoveredFlags_AllowWhenOverlappedByItem)) {
                if (visit) ui::SetTooltip("%s   %.6f s   (x%u)",_("First occurrence"),
                                          double(visit->begin)/deck.signal.rate,count);
                else ui::SetTooltip("%s",_("Unavailable"));
            }
        }
        ui::TableNextColumn();
        ui::PushFont(nullptr,14);
        ui::TextColored(e.status==TAPE_OK ? ui::ColorConvertU32ToFloat4(UI_COL_TEXT_SECONDARY) : warning,
                        "%s",tape::status_text(e.status));
        ui::PopFont();
    }
    ui::PopFont();
    ui::EndTable();
    ui::PopStyleColor();
    ui::PopStyleVar();
    if (detail) openDetail();
    if (checks) t.renaming.draw(t,t.jp);
    if (t.panel != Hex) t.reveal = false;
}

void position_bar(Tape &t) {
    auto &doc = *t.doc;
    const bool filtered = t.panel == Records || t.panel == Report;
    const auto &view=t.displayRows();
    const auto pos=t.position(t.selected);
    ui::BeginDisabled(filtered ? !pos || pos>=view.size() : !t.selected);
    if (tool("\uE3E9",_("Previous entry"),true,true)) t.select(filtered ? view[pos-1] : t.selected - 1);
    ui::EndDisabled();
    ui::SameLine();
    ui::BeginDisabled(filtered ? pos+1>=view.size() : t.selected + 1 >= doc.count);
    if (tool("\uE3EA",_("Next entry"),true,true)) t.select(filtered ? view[pos+1] : t.selected + 1);
    ui::EndDisabled();
    ui::SameLine();
    ui::AlignTextToFramePadding();
    ui::Text(_("Entry %u / %u"), doc.count ? t.selected + 1 : 0, doc.count);
    ui::SameLine();
    if (ui::GetContentRegionAvail().x>px(300)) { captionText(_("FILE POSITION")); ui::SameLine(); }
    const float w = std::max(40.f, ui::GetContentRegionAvail().x);
    const ImVec2 p = ui::GetCursorScreenPos();
    ui::InvisibleButton("##map", {w, ui::GetFrameHeight()});
    const float ratio = w / t.bytes.size();
    auto draw = ui::GetWindowDrawList();
    const float y = p.y + ui::GetFrameHeight()*.25f;
    const float bottom = y + ui::GetFrameHeight()*.5f;
    draw->AddRectFilled({p.x,y}, {p.x+w,bottom}, TAPE_COL_MAP, 3);
    if (!doc.count) return;
    if (ui::IsItemActive()) {
        float byte = std::max(0.f, (ui::GetIO().MousePos.x - p.x)/ratio);
        auto entry = std::upper_bound(doc.entries, doc.entries + doc.count, byte,
            [](float pos, const TapeEntry &e) { return pos < e.offset; });
        if (filtered) { t.filter[0] = 0; t.show(Records); }
        t.select(entry == doc.entries ? 0 : (unsigned)(entry-doc.entries-1));
    }
    const auto &e = doc.entries[t.selected];
    const float x = p.x + ratio*e.offset;
    draw->AddRectFilled({x,y}, {x + std::max(2.f, ratio*e.size),bottom}, ui::GetColorU32(amber), 2);
    if (doc.count < w/3) for (unsigned i = 1; i < doc.count; ++i) {
        float edge = p.x + ratio*doc.entries[i].offset;
        draw->AddLine({edge,y}, {edge,bottom}, TAPE_COL_MAP_EDGE, 2);
    }
}

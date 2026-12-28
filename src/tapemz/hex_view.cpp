/**
 * @file hex_view.cpp
 * @brief Kreslení a ovládání panelu Hexdump. Kontrakt je v hlavičce.
 */
#include "hex_view.hpp"
#include "browser.hpp"
#include "controls.hpp"
#include "desktop_input.hpp"
#include "imgui_internal.h"
#include "libs/mzf/mzf.h"
#include "libs/tape_ops/codec.hpp"
#include "libs/tape_ops/find.hpp"
#include "question.hpp"
#include "uikit/IconsLucide.h"
#include "uikit/toolbar.hpp"
#include "uikit/ui_fonts.h"
#include "uikit/ui_form.h"
#include "uikit/ui_table_tool.h"
#include "uikit/ui_tokens.h"
#include "uikit/ui_widgets.h"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <libintl.h>

/** @brief Přeloží text rozhraní v aktuálním katalogu. Argument vyhodnotí jednou. */
#define _(s) gettext(s)

namespace ui = ImGui;
using tapeui::px;

static bool wantsText=false; /**< Některý výpis v tomto snímku přijímá znaky. */

/** @brief Změní výběr bajtů a ponechá kurzor na aktivním konci.
 * @param t Živý dokument se zvýrazněním uvnitř výřezu nebo bez výběru.
 * @param pos Absolutní index bajtu v aktuálním výřezu.
 * @param extend Zachovat začátek rozsahu při tažení nebo výběru se Shift.
 * @pre Hlavní vlákno GUI, platný index i případná kotva výběru.
 * @post Aktualizuje adresu, kotvu, první bajt a počet označených bajtů. Data nemění. */
static void hexSelect(Tape &t,unsigned pos,bool extend) {
    if (!extend) t.hexAnchor=pos;
    else if (!t.hexAnchor) t.hexAnchor=t.match ? unsigned(*t.match) : pos;
    t.address=pos;
    t.match=std::min(*t.hexAnchor,pos);
    t.span=std::max(*t.hexAnchor,pos)-unsigned(*t.match)+1;
    t.findError.clear();
}

/** @brief Zjistí, zda klávesy patří výpisu, a ne poli, dialogu nebo navigaci mezi ovládacími prvky.
 * @pre Hlavní vlákno uvnitř posuvného okna výpisu.
 * @return True, když výpis smí klávesy převzít. Nic nemění. */
static bool hexFocused() {
    const auto &io=ui::GetIO();
    return !io.WantTextInput && !io.KeySuper && !ui::IsAnyItemActive() && !browserActive() &&
        !ui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup) && !ui::GetCurrentContext()->NavCursorVisible &&
        ui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
}

/** @brief Určí bajt pod kurzorem.
 * @param t Relace s výběrem nebo bez něj. @param start První bajt výřezu. @param length Délka výřezu, kladná.
 * @return Aktivní konec výběru, bez kotvy začátek výběru a bez výběru start. Nic nemění. */
static unsigned hexCaret(const Tape &t,unsigned start,unsigned length) {
    const bool held=t.hexAnchor && t.address>=start && t.address-start<length;
    return t.match ? (held ? t.address : unsigned(*t.match)) : start;
}

/** @brief Přesměruje navigační klávesy na právě zobrazené bajty.
 * @param t Relace s platnou adresou nebo bez kurzoru.
 * @param start První absolutní index výřezu.
 * @param length Délka výřezu v bajtech.
 * @param cols Počet bajtů v řádku, alespoň jeden.
 * @param height Výška jednoho řádku v pixelech, kladná. Stránka zahrnuje celé řádky nad posuvníkem.
 * @pre Hlavní vlákno uvnitř posuvného okna výpisu. Velikost zdroje nejvýše 128 MiB.
 * @return True po výběru nebo přesunu. Při psaní, mimo fokus, bez dat či klávesy false.
 * @post Zachová data i historii, nemění fokus aktivních textových polí a dialogů. */
static bool hexKeys(Tape &t,unsigned start,unsigned length,unsigned cols,float height) {
    const auto &io=ui::GetIO();
    if (!length || io.KeyAlt || !hexFocused()) return false;
    const auto owner=ui::GetID("##hexKeys");
    const std::pair<ImGuiKey,HexStep> steps[]={{ImGuiKey_Home,io.KeyCtrl ? HexStep::Start : HexStep::RowStart},
        {ImGuiKey_End,io.KeyCtrl ? HexStep::End : HexStep::RowEnd},{ImGuiKey_LeftArrow,HexStep::Left},
        {ImGuiKey_RightArrow,HexStep::Right},{ImGuiKey_UpArrow,HexStep::Up},{ImGuiKey_DownArrow,HexStep::Down},
        {ImGuiKey_PageUp,HexStep::PageUp},{ImGuiKey_PageDown,HexStep::PageDown}};
    std::optional<HexStep> step;
    // S Ctrl patří výpisu jen Home a End, Ctrl+PgUp a Ctrl+PgDn přecházejí mezi záznamy.
    for (int i=0;i<(io.KeyCtrl ? 2 : 8);++i) {
        ui::SetKeyOwner(steps[i].first,owner);
        if (!step && ui::IsKeyPressed(steps[i].first)) step=steps[i].second;
    }
    if (!step) return false;
    const auto rows=unsigned(std::max(1,int(ui::GetCurrentWindow()->InnerRect.GetHeight()/height)));
    const auto target=start+hexTarget(*step,hexCaret(t,start,length)-start,length,cols,rows);
    if (!t.match && io.KeyShift) t.hexAnchor=start;
    hexSelect(t,target,io.KeyShift);
    t.hexEdit.moved();
    return true;
}

/** @brief Zpracuje psaní do výpisu v režimu úprav.
 * @details Číslice se berou z kláves včetně numerických, znaky z textového vstupu, aby platilo rozložení klávesnice
 * i AltGr. Mezerník, Tab, Enter a Esc patří výpisu, jinak by spustily přehrávání nebo přesun fokusu.
 * @param t Relace v režimu úprav. @param start První bajt výřezu. @param length Délka výřezu.
 * @pre Hlavní vlákno uvnitř posuvného okna výpisu, před hexKeys().
 * @return True po změně kurzoru nebo bajtu. Zápis a ukončení jen vyžádá v hexEdit.requested a hexLeave. */
static bool hexTyping(Tape &t,unsigned start,unsigned length) {
    auto &edit=t.hexEdit;
    if (!edit.active || !length || !hexFocused()) return false;
    const auto &io=ui::GetIO();
    const auto owner=ui::GetID("##hexKeys");
    for (auto key:{ImGuiKey_Space,ImGuiKey_Enter,ImGuiKey_KeypadEnter,ImGuiKey_Escape}) ui::SetKeyOwner(key,owner);
    if (!io.KeyCtrl) ui::SetKeyOwner(ImGuiKey_Tab,owner);
    wantsText|=edit.text;
    const auto caret=hexCaret(t,start,length);
    const auto advance=[&](bool next) {
        // Posun kurzoru nesmí smazat vysvětlení, proč poslední znak neprošel.
        hexSelect(t,next ? std::min(caret+1,start+length-1) : caret,false);
        return true;
    };
    if (io.KeyCtrl && !io.KeyAlt) {
        if (edit.dirty() && !t.tools.future.valid() &&
            (ui::IsKeyPressed(ImGuiKey_Enter,false) || ui::IsKeyPressed(ImGuiKey_KeypadEnter,false))) edit.requested=true;
        return false;
    }
    if (!io.KeyAlt) {
        if (ui::IsKeyPressed(ImGuiKey_Escape,false)) {
            t.hexLeave=Hex;
            return false;
        }
        if (ui::IsKeyPressed(ImGuiKey_Tab,false)) {
            edit.text=!edit.text;
            edit.moved();
            return advance(false);
        }
        if (!edit.text) {
            for (unsigned digit=0;digit<16;++digit)
                if (ui::IsKeyPressed(digit<10 ? ImGuiKey(ImGuiKey_0+digit) : ImGuiKey(ImGuiKey_A+digit-10)) ||
                    (digit<10 && ui::IsKeyPressed(ImGuiKey(ImGuiKey_Keypad0+digit))))
                    return advance(edit.nibble(t,caret,digit));
            return false;
        }
    }
    if (edit.text) for (const auto code:io.InputQueueCharacters)
        if (code>=32 && code!=127) return advance(edit.character(t,caret,code,t.hexCharset));
    return false;
}

bool hexTextWanted() { return std::exchange(wantsText,false); }

void hexGuard(Tape &t) {
    auto &edit=t.hexEdit;
    if (t.panel!=Hex) {
        if (!edit.dirty()) {
            edit.active=false;
            t.hexLeave.reset();
            return;
        }
        if (!t.hexLeave) t.hexLeave=t.panel;
        t.panel=Hex;
        t.reveal=false;
    }
    if (!t.hexLeave || t.heldHistory) return;
    if (edit.dirty()) {
        if (edit.requested) return; // Zápis proběhne po vykreslení, pokračuje se v dalším snímku.
        const auto answer=question::unwritten(_("The changed bytes are not on the tape yet. Write them first?"),true);
        if (answer==question::Draft::Apply) edit.requested=true;
        if (answer==question::Draft::Cancel) t.hexLeave.reset();
        if (answer!=question::Draft::Discard) return;
        edit.revert();
    }
    const auto next=*std::exchange(t.hexLeave,std::nullopt);
    edit.active=false;
    if (next!=Hex) t.show(next);
}

/** @brief Názvy znakových sad v pořadí HexCharset. */
static const char *const charsets[]={"Raw","SharpMZ-EU -> UTF-8","SharpMZ-JP -> UTF-8",
    "SharpMZ-EU -> ASCII","SharpMZ-JP -> ASCII","SharpMZ-EU -> MZ-CG1","SharpMZ-EU -> MZ-CG2",
    "SharpMZ-JP -> MZ-CG1","SharpMZ-JP -> MZ-CG2"};

void hexInspector(Tape &t) {
    const bool tape=t.original.empty() || !t.sourceHex;
    const auto &bytes=tape ? t.bytes : t.original;
    const auto byte=[&](size_t at) -> unsigned { return tape ? t.hexEdit.value(t,at) : bytes[at]; };
    if (t.match && *t.match<bytes.size()) {
        const size_t pos=t.hexAnchor && t.address>=*t.match && t.address-*t.match<t.span ? t.address : *t.match;
        const unsigned value=byte(pos);
        controls::captionText(_("CURSOR"));
        controls::property(_("Offset"),controls::hexNumber(unsigned(pos),8));
        controls::property(_("Byte"),controls::hexNumber(value,2)+" / "+std::to_string(value));
        std::string bits;
        for (int bit=7;bit>=0;--bit) bits+=(value>>bit)&1 ? '1' : '0';
        controls::property(_("Binary"),bits);
        char printed[8];
        hexCharacter(t.hexCharset,uint8_t(value),printed);
        const auto x=ui::GetCursorPosX();
        const char *label=_("Character");
        ui::TextColored(ui::ColorConvertU32ToFloat4(UI_COL_TEXT_SECONDARY),"%s",label);
        ui::SameLine(x+std::max(px(92),ui::CalcTextSize(label).x+ui::GetStyle().ItemSpacing.x));
        ui::PushFont(t.hexCharset>=HexCharset::EuCg1 ? ui_font_sharp() : ui_font_mono(),16);
        ui::TextUnformatted(printed);
        ui::PopFont();
        if (pos+1<bytes.size()) {
            const unsigned word=value+256*byte(pos+1);
            controls::property(_("Word LE"),controls::hexNumber(word,4)+" / "+std::to_string(word));
        }
        ui::Separator();
    }
    controls::captionText(_("DISPLAY"));
    ui::TextColored(ui::ColorConvertU32ToFloat4(UI_COL_TEXT_SECONDARY),"%s",_("Encoding"));
    ui::SetNextItemWidth(-1);
    const bool opened=ui::BeginCombo("##hexCharset",charsets[int(t.hexCharset)],ImGuiComboFlags_HeightLarge);
#ifdef TAPEMZ_UI_PROBE
    if (!opened) probeItem("hexEncoding");
#endif
    if (opened) {
        for (int i=0;i<(ui_font_sharp() ? 9 : 5);++i) {
            if (ui::Selectable(charsets[i],i==int(t.hexCharset))) {
                t.hexCharset=HexCharset(i);
                t.showHexMatch=true;
            }
#ifdef TAPEMZ_UI_PROBE
            if (i==int(HexCharset::JpCg1)) probeItem("jpCg");
#endif
        }
        ui::EndCombo();
    }
    ui::Separator();
}

/** @brief Prvek lišty Hexdumpu, který při nedostatku místa ztratí popisek. */
struct HexTool {
    const char *icon; /**< Ikona Lucide. */
    const char *label; /**< Přeložený popisek. */
    const char *tip; /**< Přeložená nápověda. */
    bool full=true; /**< Kreslit i popisek. */

    /** @brief Změří tlačítko. @return Šířka v pixelech podle full. */
    float width() const { return full ? ui_button_icon_fit_width(label,icon) : px(UI_CONTROL_H); }

    /** @brief Nakreslí tlačítko s nápovědou i v zakázaném stavu.
     * @param enabled Tlačítko jde stisknout. @param primary Hlavní akce lišty. @param state Stav přepínače, NULL pro tlačítko.
     * @return True po stisku. @pre Hlavní vlákno uvnitř okna, stejné písmo jako při width(). */
    bool draw(bool enabled=true,bool primary=false,bool *state=nullptr) const {
        const auto name=(full ? std::string(label) : std::string())+"###"+icon;
        const float w=width(),h=px(UI_CONTROL_H);
        ui::BeginDisabled(!enabled);
        const bool pressed=state ? ui_toggle_button_sized(name.c_str(),icon,state,nullptr,w,h) :
            ui_button_icon_sized(name.c_str(),icon,primary ? UI_BUTTON_PRIMARY : UI_BUTTON_DEFAULT,{w,h});
        ui::EndDisabled();
        if (ui::IsItemHovered(ImGuiHoveredFlags_ForTooltip|ImGuiHoveredFlags_AllowWhenDisabled))
            ui_tooltip_show(full || !std::strcmp(tip,label) ? tip : (std::string(label)+"\n"+tip).c_str());
        return pressed;
    }
};

void hexdump(Tape &t,HexDetails details) {
    if (t.selected && panelShortcut(ImGuiMod_Ctrl|ImGuiKey_PageUp)) t.select(t.selected-1);
    if (t.selected+1<t.doc->count && panelShortcut(ImGuiMod_Ctrl|ImGuiKey_PageDown)) t.select(t.selected+1);
    auto &edit=t.hexEdit;
    edit.sync(t);
    bool &all=t.original.empty() ? t.whole : t.sourceHex;
    static const char *const headings[]={"ASCII","EU","JP","ASCII","ASCII","EU1","EU2","JP1","JP2"};
    const auto &bytes = t.sourceHex && !t.original.empty() ? t.original : t.bytes;
    unsigned start = 0, length = (unsigned)bytes.size();
    if (t.original.empty() && !t.whole && t.doc->count) {
        start = t.doc->entries[t.selected].offset;
        length = t.doc->entries[t.selected].size;
    }
    if (t.reveal || (t.match && (*t.match<start || *t.match-start>=length || t.span>length-(*t.match-start)))) {
        // Nový pohled, nebo rozsah, do kterého kurzor po změně pásky už nepatří.
        t.match.reset();
        t.address = start;
        t.findError.clear();
    }
    const float u=ui::GetFontSize();
    const float right=ui::GetCursorScreenPos().x+ui::GetContentRegionAvail().x;
    const float gap=px(UI_ROW_GAP);
    /* Pole v liště má výšku tlačítek. Volat těsně před polem, potom ui::PopStyleVar(). */
    const auto fieldHeight=[&]() {
        ui::PushStyleVar(ImGuiStyleVar_FramePadding,{px(8),std::floor((px(UI_CONTROL_H)-ui::GetFontSize())*.5f)});
    };
    /* Pokračuje na řádku, když se vejde prvek dané šířky. */
    const auto flow=[&](float width) {
        if (ui::GetItemRectMax().x+gap+width<=right) ui::SameLine(0,gap);
    };
    const bool tape=t.original.empty() && t.doc->format!=TAPE_WAV && t.doc->format!=TAPE_RAW;
    const bool busy=t.tools.future.valid();
    const bool drafted=!edit.active && t.editor.pending(t);
    const bool editable=tape && length && !busy && !drafted;
    const char *editTip=!tape ? _("This file has no entries whose bytes can be edited.") :
        busy ? _("Wait for the current operation before editing.") :
        drafted ? _("Apply or discard the values entered in Edit first.") : _("Change bytes directly in the listing.");
    std::optional<size_t> name;
    if (t.original.empty() && t.doc->count) {
        const auto &entry=t.doc->entries[t.selected];
        if (entry.header && !entry.speed) {
            const size_t offset=size_t(entry.header-bytes.data())+1;
            if (offset>=start && offset+MZF_FNAME_FULL_LENGTH<=size_t(start)+length) name=offset;
        }
    }
    // Tipy se zkratkou ukazují na macOS ⌘ místo Ctrl, texty musí žít do konce kreslení lišty.
    const auto findTip=desktop::shortcutText(_("Find bytes or text (Ctrl+F)"));
    const auto writeTip=desktop::shortcutText(_("Write the changed bytes to the tape (Ctrl+Enter)."));
    HexTool pencil{ICON_LC_PENCIL,_("Edit"),editTip},find{ICON_LC_SEARCH,_("Find"),findTip.c_str()},
        tag{ICON_LC_TAG,_("Name bytes"),_("Name bytes")},copyHex{ICON_LC_COPY,_("Copy hex"),_("Copy hex")},
        go{ICON_LC_CORNER_DOWN_RIGHT,_("Go to offset"),_("Go to offset"),false},
        undo{ICON_LC_ROTATE_CCW,_("Revert"),edit.dirty() ? _("Discard the changed bytes.") : _("No changes.")},
        write{ICON_LC_CHECK,_("Write"),busy ? _("Wait for the current operation before editing.") :
            edit.dirty() ? writeTip.c_str() : _("No changes.")},
        side{ICON_LC_PANEL_RIGHT,_("Toggle inspector"),_("Toggle inspector"),false};
    const char *scopes[]={t.original.empty() ? _("Selection") : _("Working WAV"),
                          t.original.empty() ? _("Entire file") : _("Original container")};
    const bool scoped=t.doc->count || !t.original.empty();
    const float room=right-ui::GetCursorScreenPos().x;
    const float scopeWidth=std::min(ui_segmented_fit_width(scopes,2),room);
    const float addressWidth=std::ceil(ui::CalcTextSize("00000000").x*1.15f)+px(18);
    ui::PushFont(nullptr,UI_FONT_SMALL);
    const float modifiedWidth=ui::CalcTextSize(_("Modified")).x+px(14);
    ui::PopFont();
    // Místo pro zápis se počítá i mimo úpravy, aby jejich zapnutí neposunulo výpis.
    const auto actionsWidth=[&]() { return modifiedWidth+undo.width()+write.width()+2*gap; };
    const float sideWidth=details==HexDetails::None ? 0 : side.width()+gap;
    const auto needed=[&]() {
        return (scoped ? scopeWidth+gap : 0)+pencil.width()+gap+find.width()+gap+(name ? tag.width()+gap : 0)+
            copyHex.width()+gap+addressWidth+go.width()+px(UI_GROUP_GAP)+actionsWidth()+sideWidth;
    };
    for (auto item:{&tag,&copyHex,&find,&undo,&pencil,&write}) if (needed()>room) item->full=false;
    const bool single=needed()<=room;
    if (scoped) {
        int scope=all;
        ui::SetNextItemWidth(scopeWidth);
        if (ui_segmented("##hexScope",scopes,2,&scope)) {
            all=scope!=0;
            // V úpravách kurzor zůstane nad stejným bajtem, jinak se výpis ukáže od začátku.
            if (edit.active) t.showHexMatch=true;
            else t.reveal=true;
        }
        flow(pencil.width());
    }
    bool editing=edit.active;
    if (pencil.draw(edit.active || editable,false,&editing)) {
        if (!editing) t.hexLeave=Hex;
        else {
            edit.active=true;
            edit.text=false;
            edit.moved();
            if (!t.match) {
                hexSelect(t,unsigned(edit.first(t,start,length)),false);
                t.showHexMatch=true;
            }
        }
        ui::SetNavCursorVisible(false);
    }
    flow(find.width());
    bool focusFind=find.draw(true,false,&t.hexFind) && t.hexFind;
    if (panelShortcut(ImGuiMod_Ctrl|ImGuiKey_F)) focusFind=t.hexFind=true;
    bool jump=false;
    if (name) {
        flow(tag.width());
        if (tag.draw() || t.revealName) {
            t.address=unsigned(*name);
            t.match=*name;
            t.span=MZF_FNAME_FULL_LENGTH;
            t.findError.clear();
            jump=true;
        }
#ifdef TAPEMZ_UI_PROBE
        probeItem("nameBytes");
#endif
    }
    flow(copyHex.width());
    const bool copy=copyHex.draw(t.match.has_value());
    flow(addressWidth+go.width());
    ui::SetNextItemWidth(addressWidth);
    const bool focusAddress=panelShortcut(ImGuiMod_Ctrl|ImGuiKey_G);
    if (focusAddress) ui::SetKeyboardFocusHere();
    fieldHeight();
    bool moveTo=ui::InputScalar("##address",ImGuiDataType_U32,&t.address,nullptr,nullptr,"%08X",
                                ImGuiInputTextFlags_CharsHexadecimal|ImGuiInputTextFlags_EnterReturnsTrue);
    ui::PopStyleVar();
    const bool leftAddress=ui::IsItemDeactivatedAfterEdit() && !ui::IsKeyPressed(ImGuiKey_Escape,false);
    if (ui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) && !ui::IsItemActive())
        ui_tooltip_show((std::string(_("Go to offset"))+" ("+desktop::shortcutText("Ctrl+G")+")").c_str());
    moveTo|=leftAddress;
    if (focusAddress) ui::SetScrollHereY(.25f);
    ui::SameLine(0,0);
    moveTo|=go.draw();
    if (moveTo) {
        jump=true;
        t.match.reset();
        t.findError.clear();
        if (t.address<start || t.address-start>=length) t.copyResult={false,_("Offset outside this range.")};
        else {
            t.match=t.address;
            t.span=1;
        }
        edit.moved();
    }
    if (edit.active) {
        if (single) {
            ui::SameLine(0,0);
            ui::SetCursorScreenPos({right-sideWidth-actionsWidth(),ui::GetCursorScreenPos().y});
        } else flow(actionsWidth());
        const auto at=ui::GetCursorScreenPos();
        ui::Dummy({modifiedWidth,px(UI_CONTROL_H)});
        if (edit.dirty()) {
            const auto draw=ui::GetWindowDrawList();
            const float middle=at.y+px(UI_CONTROL_H)*.5f;
            draw->AddCircleFilled({at.x+px(4),middle},px(4),UI_COL_AMBER);
            ui::PushFont(nullptr,UI_FONT_SMALL);
            draw->AddText({at.x+px(14),std::floor(middle-ui::GetFontSize()*.5f)},UI_COL_TEXT_SECONDARY,_("Modified"));
            ui::PopFont();
        }
        ui::SameLine(0,gap);
        if (undo.draw(edit.dirty())) edit.revert();
        ui::SameLine(0,gap);
        if (write.draw(edit.dirty() && !busy,true)) edit.requested=true;
    }
    if (details!=HexDetails::None) {
        flow(side.width());
        const auto at=ui::GetCursorScreenPos();
        if (at.x<right-side.width()) ui::SetCursorScreenPos({right-side.width(),at.y});
        bool shown=details==HexDetails::Side && t.showInspector;
        if (side.draw(true,false,&shown)) {
            if (details==HexDetails::Popup) t.openDetails=true;
            else t.showInspector=shown;
        }
#ifdef TAPEMZ_UI_PROBE
        probeItem("hexDetails");
#endif
    }
    bool back=panelShortcut(ImGuiMod_Shift|ImGuiKey_F3),next=panelShortcut(ImGuiKey_F3);
    if ((back || next) && !t.hexFind) {
        t.hexFind=true;
        if (!*t.needle) {
            // Bez vzoru není co hledat, řádek se otevře rovnou k psaní.
            focusFind=true;
            back=next=false;
        }
    }
    if (t.hexFind) {
        const char *modes[]={"Hex","UTF-8","Sharp EU","Sharp JP"};
        HexTool up{ICON_LC_CHEVRON_UP,_("Previous"),_("Previous match (Shift+F3)"),false},
            down{ICON_LC_CHEVRON_DOWN,_("Next"),_("Next match (F3)"),false};
        fieldHeight();
        ui::SetNextItemWidth(std::min(8*u,room));
        const bool changed=ui::Combo("##encoding",&t.encoding,modes,4);
        const float buttons=up.width()+down.width()+2*gap;
        flow(5*u+buttons);
        ui::SetNextItemWidth(std::max(4*u,std::min(22*u,right-ui::GetCursorScreenPos().x-buttons)));
        if (focusFind) ui::SetKeyboardFocusHere();
        const std::string typed=t.needle;
        next|=ui::InputTextWithHint("##find",t.encoding ? _("Find text") : _("Hex bytes"),
                                    t.needle,sizeof t.needle,ImGuiInputTextFlags_EnterReturnsTrue);
        ui::PopStyleVar();
        if (ui::IsItemDeactivated() && ui::IsKeyPressed(ImGuiKey_Escape,false)) {
            // Esc řádek zavře, rozepsaný vzor zůstane pro F3.
            SDL_strlcpy(t.needle,typed.c_str(),sizeof t.needle);
            t.hexFind=false;
            ui::SetNavCursorVisible(false);
        } else if (changed || ui::IsItemEdited()) {
            t.match.reset();
            t.findError.clear();
        }
        if (focusFind) ui::SetScrollHereY(.25f);
        if (!t.encoding && ui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) && !ui::IsItemActive()) ui_tooltip_show("A? ?? ?F");
        flow(up.width()+gap+down.width());
        back|=up.draw();
        ui::SameLine(0,gap);
        next|=down.draw();
        if (back || next) {
            t.findError.clear();
            tape::Bytes key,mask,shown;
            if (edit.dirty()) {
                shown=bytes;
                for (const auto &[at,value]:edit.pending()) shown[at]=value;
            }
            const auto &data=edit.dirty() ? shown : bytes;
            if (!t.encoding) key=tape::hexPattern(t.needle,&mask);
            else if (t.encoding==1) key.assign(t.needle,t.needle+SDL_strlen(t.needle));
            else key=tape::sharpText(t.needle,t.encoding==3,255,t.findError);
            if (!t.encoding && std::strchr(t.needle,'?'))
                t.match=tape::findMasked(data,start,length,key,mask,t.match,back);
            else t.match=tape::findBytes(data,start,length,key,t.match,back);
            t.span=(unsigned)key.size();
            if (t.match) t.address=(unsigned)*t.match;
            else if (t.findError.empty()) t.findError=key.empty() ? _("Enter a valid pattern.") : _("No match in this range.");
            edit.moved();
        }
        if (!t.findError.empty()) {
            flow(ui::CalcTextSize(t.findError.c_str()).x);
            ui::AlignTextToFramePadding();
            ui::TextWrapped("%s",t.findError.c_str());
        }
    }
    if (t.revealIssue) {
        TapeIssue issue{};
        if (t.original.empty() && tape_document_issue(t.doc.get(),bytes.data(),(uint32_t)bytes.size(),t.selected,&issue) &&
            issue.offset>=start && issue.size<=length && issue.offset-start<=length-issue.size) {
            t.address=issue.offset;
            t.match=issue.offset;
            t.span=issue.size;
            t.findError.clear();
            jump=true;
        }
        t.revealIssue=false;
    }
    if (t.code.jump) {
        const auto pos=*t.code.jump;
        if (pos>=start && t.code.span<=length && pos-start<=length-t.code.span) {
            t.address=pos;
            t.match=pos;
            t.span=t.code.span;
            t.findError.clear();
            jump=true;
        }
        t.code.jump.reset();
    }
    if (t.revealTag) {
        const auto &tag=*t.revealTag;
        if (tag.offset>=start && tag.size>=4 && tag.size<=length && tag.offset-start<=length-tag.size) {
            t.address=tag.offset;
            t.match=tag.offset;
            t.span=tag.size;
            t.findError.clear();
            jump=true;
        }
        t.revealTag.reset();
    }
    t.revealName=false;
    if (back || next || jump || t.reveal || !t.match) {
        t.hexAnchor.reset();
        t.hexDrag=false;
    }
    if (t.match && (copy || (!ui::GetIO().WantTextInput && !ui::IsAnyItemActive() && panelShortcut(ImGuiMod_Ctrl|ImGuiKey_C)))) {
        if (t.span>64u*1024*1024/3) t.copyResult={false,_("The system clipboard transfer limit is 64 MiB.")};
        else if (*t.match<bytes.size() && t.span && t.span<=bytes.size()-*t.match) try {
            std::string hex(t.span*3-1,' ');
            constexpr auto digits="0123456789ABCDEF";
            for (unsigned i=0;i<t.span;++i) {
                const auto at=*t.match+i;
                const unsigned b=tape ? edit.value(t,at) : bytes[at];
                hex[3*i]=digits[b>>4];
                hex[3*i+1]=digits[b&15];
            }
            if (!SDL_SetClipboardText(hex.c_str())) t.copyResult={false,SDL_GetError()};
        } catch (const std::bad_alloc &e) { t.copyResult={false,e.what()}; }
    }
    if (edit.active) {
        // Řádek má stálou výšku, aby se bajty při psaní neposouvaly.
        const auto reason=length ? edit.lock(t,hexCaret(t,start,length)) : tape::ByteLock::Structure;
        const std::string note=!edit.error.empty() ? edit.error : reason!=tape::ByteLock::None ? tape::byteLockText(reason) :
            desktop::shortcutText(_("Type hex digits, or characters after Tab. Ctrl+Enter writes the changes, Esc ends editing."));
        ui::PushFont(nullptr,UI_FONT_SMALL);
        const auto at=ui::GetCursorScreenPos();
        const bool cut=ui::CalcTextSize(note.c_str()).x>right-at.x;
        ui::PushClipRect(at,{right,at.y+ui::GetTextLineHeight()},true);
        ui::TextColored(ui::ColorConvertU32ToFloat4(edit.error.empty() ? UI_COL_TEXT_SECONDARY : UI_COL_AMBER),"%s",note.c_str());
        ui::PopClipRect();
        if (cut && ui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ui_tooltip_show(note.c_str());
        ui::PopFont();
    }
    // I při čtyřech bajtech v řádku a 200 % zůstane výška pod 2,4 milionu pixelů.
    constexpr unsigned pageSize=256u*1024;
    const unsigned pages=length ? (length-1)/pageSize+1 : 1;
    if (t.reveal || t.hexPage>=pages) t.hexPage=0;
    if ((back || next || jump) && t.match) t.hexPage=unsigned(*t.match-start)/pageSize;
    if (pages>1) {
        ui::TextUnformatted(_("Page"));
        ui::SameLine();
        const float side=ui::GetFrameHeight()+ui::GetStyle().ItemSpacing.x;
        ui::BeginDisabled(!t.hexPage);
        const bool prevPage=ui::ArrowButton("##hexPrev",ImGuiDir_Left);
        ui::EndDisabled();
        ui::SameLine();
        ui::SetNextItemWidth(std::min(px(300),std::max(px(64),ui::GetContentRegionAvail().x-side)));
        const auto format="%d / "+std::to_string(pages);
        int page=int(t.hexPage)+1;
        ui::SliderInt("##hexPage",&page,1,int(pages),format.c_str(),ImGuiSliderFlags_AlwaysClamp);
        ui::SameLine();
        ui::BeginDisabled(t.hexPage+1>=pages);
        const bool nextPage=ui::ArrowButton("##hexNext",ImGuiDir_Right);
        ui::EndDisabled();
        const auto requested=unsigned(std::clamp(page-int(prevPage)+int(nextPage),1,int(pages))-1);
        if (requested!=t.hexPage) {
            t.hexPage=requested;
            hexSelect(t,start+requested*pageSize,false);
            jump=true;
        }
    }
    ui::PushFont(ui_font_mono(),0);
    ui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{0,0});
    const float w=ui::CalcTextSize("0").x, h=px(18);
    float width=ui::GetContentRegionAvail().x;
#ifdef TAPEMZ_UI_PROBE
    if (SDL_getenv("TAPEMZ_NARROW_HEX")) width=19*w;
#endif
    const bool cg=t.hexCharset>=HexCharset::EuCg1;
    const bool wide=cg || t.hexCharset==HexCharset::EuUtf || t.hexCharset==HexCharset::JpUtf;
    const float charWidth=wide ? std::max(w,ui::GetFontSize()) : w;
    const float cells=(width-ui::GetStyle().ScrollbarSize-13*w)/(3*w+charWidth);
    // Šestnáct bajtů dělí uprostřed mezera o šířce znaku, zabere místo navíc.
    const unsigned cols=cells-w/(3*w+charWidth)>=16 ? 16 : cells>=8 ? 8 : 4;
    const auto column=[&](unsigned i) { return float(11+3*i+(i>=8 ? 1 : 0))*w; };
    const float ascii=column(cols-1)+4*w;
    const auto top=ui::GetCursorScreenPos();
    auto header=ui::GetWindowDrawList();
    ui::Dummy({width,px(28)});
    const bool result=(back || next || jump) && t.match;
    if (result && !leftAddress) ui::SetNavCursorVisible(false);
    const float content=ascii+std::max(cols*charWidth,5*w)+w;
    ui::SetNextWindowContentSize({content,0});
    const bool show=ui::BeginChild("bytes",{width,std::max(h*4,ui::GetContentRegionAvail().y)},
                                  ImGuiChildFlags_None,ImGuiWindowFlags_HorizontalScrollbar);
    const auto visible=ui::GetCurrentWindow()->InnerRect.GetSize();
    const float origin=ui::GetCursorScreenPos().x;
    header->PushClipRect(top,{top.x+visible.x,top.y+px(28)},true);
    header->AddRectFilled(top,{origin+width,top.y+px(28)},UI_COL_RAISED);
    float y=top.y+px(6);
    header->AddText({origin+w,y},UI_COL_TEXT_SECONDARY,_("OFFSET"));
    header->AddText({origin+ascii,y},UI_COL_TEXT_SECONDARY,headings[int(t.hexCharset)]);
    char text[12];
    const bool moved=!result && (hexTyping(t,start,length) || hexKeys(t,start,length,cols,h));
    const auto caret=t.match ? std::optional<unsigned>(hexCaret(t,start,length)) : std::nullopt;
    for (unsigned i=0;i<cols;i++) {
        std::snprintf(text,sizeof text,"%02X",i);
        // Délka stránky je násobkem řádku, sloupec proto nezávisí na stránce.
        header->AddText({origin+column(i),y},caret && (*caret-start)%cols==i ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY,text);
    }
    header->PopClipRect();
    const bool expose=t.reveal || result || moved || t.showHexMatch;
    if (t.reveal) ui::SetScrollY(0);
    t.reveal=false;
    const bool crossed=moved && (t.address-start)/pageSize!=t.hexPage;
    if (crossed) t.hexPage=(t.address-start)/pageSize;
    const unsigned pageStart=start+t.hexPage*pageSize;
    const unsigned pageLength=std::min(pageSize,length-t.hexPage*pageSize);
    if ((result || t.showHexMatch || crossed) && t.match) {
        const auto cursor=t.hexAnchor && t.address>=pageStart && t.address-pageStart<pageLength ?
            t.address : unsigned(*t.match);
        if (cursor>=pageStart && cursor-pageStart<pageLength)
            ui::SetScrollY(std::max(0.f,((cursor-pageStart)/cols)*h-0.35f*visible.y));
    }
    // Ruční posun držíme i po kliknutí do textu. Odkrytí bajtu řídí klávesy a hledání.
    if ((moved || result || t.showHexMatch) && t.match && t.address>=pageStart && t.address-pageStart<pageLength) {
        const auto at=(t.address-pageStart)%cols;
        const float left=edit.active && edit.text ? ascii+at*charWidth : column(at);
        if (left<ui::GetScrollX()) ui::SetScrollX(std::max(0.f,left-w));
        else if (left+2*w>ui::GetScrollX()+visible.x)
            ui::SetScrollX(left+3*w-visible.x);
    }
    if (moved && !crossed) {
        const auto rowY=((t.address-pageStart)/cols)*h;
        if (rowY<ui::GetScrollY()) ui::SetScrollY(rowY);
        else if (rowY+h>ui::GetScrollY()+visible.y)
            ui::SetScrollY(rowY+h-visible.y);
    }
    t.showHexMatch=result || crossed || (t.showHexMatch && !show);
    if (!ui::IsMouseDown(0)) t.hexDrag=false;
    ImGuiListClipper clip;
    clip.Begin((int)((pageLength+cols-1)/cols),h);
    auto dl=ui::GetWindowDrawList();
    while (clip.Step()) for (int row=clip.DisplayStart;row<clip.DisplayEnd;++row) {
        const unsigned off=row*cols, base=pageStart+off;
        const auto p=ui::GetCursorScreenPos();
        ui::PushID(row);
        ui::InvisibleButton("##byteRow",{std::max(content,visible.x),h});
        ui::PopID();
        if (row%2) dl->AddRectFilled(p,{p.x+std::max(content,visible.x),p.y+h},UI_COL_CARD);
        std::snprintf(text,sizeof text,"%08X",base);
        const bool current=caret && *caret>=base && *caret-base<cols;
        dl->AddText({p.x+w,p.y+px(1)},current ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY,text);
        dl->AddLine({p.x+ascii-w,p.y},{p.x+ascii-w,p.y+h},UI_COL_BORDER);
        const float mouse=ui::GetMousePos().x-p.x;
        for (unsigned i=0;i<cols && off+i<pageLength;++i) {
            const unsigned pos=base+i, value=tape ? edit.value(t,pos) : bytes[pos];
            const float x=column(i), a=ascii+i*charWidth;
            bool hover=ui::IsItemHovered(t.hexDrag ? ImGuiHoveredFlags_AllowWhenBlockedByActiveItem : 0) &&
                       ((mouse>=x && mouse<x+2*w) || (mouse>=a && mouse<a+charWidth));
            if (hover && ui::IsMouseClicked(ImGuiMouseButton_Left)) {
                t.hexDrag=true;
                hexSelect(t,pos,ui::GetIO().KeyShift);
                edit.text=mouse>=a;
                edit.moved();
            } else if (hover && t.hexDrag && ui::IsMouseDragging(0)) hexSelect(t,pos,true);
#ifdef TAPEMZ_UI_PROBE
            if (SDL_getenv("TAPEMZ_MASK")) {
                if (pos==128) probePoint("firstHex",p.x+x+w,p.y+h/2);
                if (pos==132) probePoint("lastAscii",p.x+a+charWidth/2,p.y+h/2);
            }
#endif
            bool selected=t.match && pos>=*t.match && pos-*t.match<t.span;
#ifdef TAPEMZ_UI_PROBE
            if ((SDL_getenv("TAPEMZ_MASK") || SDL_getenv("TAPEMZ_FAR_HEX")) && selected && p.y>=dl->GetClipRectMin().y &&
                p.y+h<=dl->GetClipRectMax().y && p.x+x>=dl->GetClipRectMin().x && p.x+x+2*w<=dl->GetClipRectMax().x)
                probeItem(("hit"+std::to_string(pos-*t.match)).c_str());
#endif
            // V úpravách patří výplň jen delšímu výběru, jediný bajt ukazuje obrys kurzoru.
            const bool filled=selected && (!edit.active || t.span>1);
            if (hover || filled) {
                auto bg=filled ? UI_COL_ACCENT_FILL : UI_COL_PRESSED;
                dl->AddRectFilled({p.x+x,p.y},{p.x+x+2*w,p.y+h},bg);
                dl->AddRectFilled({p.x+a,p.y},{p.x+a+charWidth,p.y+h},bg);
            }
            const float line=std::max(1.f,px(1));
            if (edit.active && caret==pos) {
                // Obrys v obou sloupcích, výplň má znak nebo číslice, kterou přepíše další klávesa.
                const float from=p.x+(edit.text ? a : x+(edit.low ? w : 0));
                dl->AddRectFilled({from,p.y+2*line},{from+(edit.text ? charWidth : w),p.y+h-2*line},UI_COL_ACCENT_FILL);
                dl->AddRect({p.x+x-2*line,p.y},{p.x+x+2*w+2*line,p.y+h},edit.text ? UI_COL_BORDER_STRONG : UI_COL_ACCENT,0,line);
                dl->AddRect({p.x+a-line,p.y},{p.x+a+charWidth+line,p.y+h},edit.text ? UI_COL_ACCENT : UI_COL_BORDER_STRONG,0,line);
            }
            const bool fresh=tape && edit.changed(pos);
            auto color=filled ? UI_COL_ON_ACCENT : fresh ? UI_COL_AMBER :
                edit.active && edit.lock(t,pos)!=tape::ByteLock::None ? UI_COL_TEXT_DISABLED : value ? UI_COL_TEXT : UI_COL_MUTED;
            if (fresh) {
                dl->AddRectFilled({p.x+x,p.y+h-2*line},{p.x+x+2*w,p.y+h-line},color);
                dl->AddRectFilled({p.x+a,p.y+h-2*line},{p.x+a+charWidth,p.y+h-line},color);
            }
            std::snprintf(text,sizeof text,"%02X",value);
            dl->AddText({p.x+x,p.y+px(1)},color,text);
            char printed[8];
            hexCharacter(t.hexCharset,uint8_t(value),printed);
            if (cg) ui::PushFont(ui_font_sharp(),13);
            const auto extent=ui::CalcTextSize(printed);
            dl->AddText({p.x+a+(charWidth-extent.x)/2,p.y+(h-extent.y)/2},color,printed);
            if (cg) ui::PopFont();
        }
    }
    ui::PopStyleVar();
    ui::PopFont();
    ui::EndChild();
    if (expose && !focusFind && !focusAddress && ui::GetWindowHeight()<px(300))
        ui::SetScrollHereY(1.f);
}

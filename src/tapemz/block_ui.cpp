/**
 * @file block_ui.cpp
 * @brief Typované ovládání časování, vkládání větví, úprava voleb 28h s popisky do 255 bajtů a editace údajů 32h a 33h.
 */
#include "controls.hpp"
#include "editor.hpp"
#include "libs/tmz/tmz_blocks.h"
#include "libs/mzcmt_fm/mzcmt_fm.h"
#include "libs/cmtspeed/cmtspeed.h"
#include "uikit/ui_widgets.h"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#endif
#include "imgui.h"
#include "uikit/IconsLucide.h"
#include <libintl.h>
#include <algorithm>
#include <cstring>
#include <cstdio>

/** @brief Přeloží textový argument, vyhodnotí se jednou. */
#define _(s) gettext(s)
namespace ui = ImGui;
namespace {

/**
 * @brief Zkontroluje, zda lze hodnotu beze ztrát zobrazit v poli ASCII.
 * @param value Vypůjčená posloupnost bajtů.
 * @return true pro tisknutelné znaky 20h až 7Eh včetně, bez vedlejších účinků.
 */
bool printable(const std::string &value) {
    return std::all_of(value.begin(),value.end(),[](unsigned char c) { return c >= 32 && c <= 126; });
}

/**
 * @brief Uloží číslo do bloku TZX ve formátu WORD.
 * @param data Výstupní blok, na konec se přidají dva bajty.
 * @param value Hodnota nejvýše 65535.
 * @throws std::bad_alloc Nedostatek paměti.
 */
void append(tape::Bytes &data,unsigned value) {
    data.push_back((uint8_t)value);
    data.push_back((uint8_t)(value>>8));
}
/** @brief Zobrazí přepočtenou frekvenci a rezervy čtení v pořadí před a po změně.
 * @param before Ověřené aktuální hodnoty vypůjčené jen do návratu.
 * @param after Ověřený návrh se stejnou frekvencí modelu čtečky.
 * @pre Hlavní vlákno uvnitř snímku ImGui. Oba výpočty proběhly bez chyby.
 * @post Neznámá rutina nemá číselné rezervy. Dokument ani vstupy se nemění. */
void readerComparison(const tape::Detail &before,const tape::Detail &after) {
    ui::TextWrapped(_("Before: %u Hz   After: %u Hz"),before.clock,after.clock);
    if (before.reader<0 && after.reader<0) return;
    ui::TextWrapped("%s",_("Reader margins in us: short, long, period"));
    for (const auto *v:{&before,&after}) {
        const auto label=v==&before ? _("Current") : _("Proposed");
        if (v->reader<0) ui::TextWrapped("%s: %s",label,_("Unknown"));
        else {
            const auto status=v->reader==0 ? _("Unreadable") : v->reader==1 ? _("Low margin") : _("OK");
            ui::TextWrapped("%s: %s   %.2f / %.2f / %.2f",label,status,v->margins[0],v->margins[1],v->margins[2]);
        }
    }
}
} // namespace

void Editor::loadBlock(const tape::Revision &r) {
    timing = tape::timingFields(r);
    confirmClock = false;
    clockFiles.clear();
    clockFile=0;
    clockPart=1;
    impact.reset();
    newClock=MZCMT_FM_DEFAULT_TIMEBASE;
    newMachine=0;
    newRom=0;
    rangeReady=false;
    clockEnd = r.selected+1;
    if (!timing.empty() && r.doc->entries[r.selected].id == 0x43) {
        while (clockEnd < r.doc->count && r.doc->entries[clockEnd].id != 0x43) {
            const auto &e=r.doc->entries[clockEnd];
            if (e.id==0x46 && e.parts) clockFiles.push_back(clockEnd);
            ++clockEnd;
        }
    }
    part = 0;
    blockPage=partPage=1;
    inspectTag.reset();
    detail = {};
    proposed.reset();
    custom = false;
    loadedKind = -1;
    archive.clear();
    hardware.clear();
    hardwareRow=0;
    archiveType = 0;
    archiveRow = -1;
    unitLength=r.moveSpan();
    wrapLast=r.selected+(unitLength ? unitLength-1 : 0);
    repeats=2;
    wrapName[0]=0;
    editMenu=false;
    menuBranch=false;
    jumpTarget=std::min(r.selected+1,r.doc->count ? r.doc->count-1 : 0u);
    destinations.clear();
    editableGroup=false;
    groupName[0]=0;
    legacyFormat = -1;
    clearPulses = manualPulses = false;
    widths={};
    placement = 0;
    kind = 0;
    duration = pulses = 1000;
    text[0] = 0;
    if (!r.doc->count) return;
    auto &e = r.doc->entries[r.selected];
    if (e.status != TAPE_OK) return;
    auto p = r.bytes.data()+e.offset;
    if (e.id==0x21 && e.size>=2 && e.size-2==p[1] && printable(std::string((const char *)p+2,p[1]))) {
        std::memcpy(groupName,p+2,p[1]);
        groupName[p[1]]=0;
        editableGroup=true;
    }
    if (r.doc->format==TAPE_TMZ && (e.id==0x40 || e.id==0x41)) {
        legacyFormat=e.id==0x40 ? (int)TMZ_FORMAT_NORMAL : p[7];
        legacySpeed=e.id==0x40 ? (int)CMTSPEED_1_1 : legacyFormat==TMZ_FORMAT_DIRECT ? 0 : p[8];
    }
    auto word = [&](unsigned i) { return p[i]+256u*p[i+1]; };
    if (legacyFormat>=0 && legacyFormat<=TMZ_FORMAT_FASTIPL && e.id==0x41) {
        for (unsigned i=0;i<4;++i) widths[i]=(int)word(15+2*i);
        manualPulses=!legacySpeed && std::any_of(widths.begin(),widths.end(),[](int n){return n!=0;});
    }
    if (e.id == 0x46 && e.parts) {
        detail = tape::detail(r,part,rate);
        return;
    }
    if (e.id == 0x20 && e.size == 3) {
        duration = word(1);
        kind = duration ? 0 : 1;
    } else if (e.id == 0x12 && e.size == 5) {
        kind = 5;
        duration = word(1);
        pulses = word(3);
    } else if (e.id == 0x30 || e.id == 0x31) {
        unsigned n = e.id == 0x30 ? 2 : 3;
        if (e.size < n || p[n-1] != e.size-n || !printable(std::string((const char *)p+n,e.size-n))) return;
        kind = e.id == 0x30 ? 2 : 3;
        std::memcpy(text,p+n,e.size-n);
        text[e.size-n] = 0;
        if (kind == 3) duration = p[1];
    } else if (e.id == 0x32 && tape::readArchive({p,p+e.size},archive)) kind = 4;
    else if (e.id==0x33 && tape::readHardware({p,p+e.size},hardware)) kind=6;
    else return;
    loadedKind = kind;
}

void Editor::drawPart(tape::Revision &r) {
    const controls::Scope scope("part");
    auto &entry = r.doc->entries[r.selected];
    int i = (int)part+1;
    bool reset = controls::stepper(_("Part"),&i,1,entry.parts,1);
    controls::row(_("Reader Hz"));
    if (ui_combo_begin("##rate",rate ? std::to_string(rate).c_str() : _("Nominal"))) {
        for (auto hz : {0u,44100u,48000u,96000u})
            if (ui::Selectable(hz ? std::to_string(hz).c_str() : _("Nominal"),hz == rate)) {
                rate = hz;
                reset = true;
            }
        ui_combo_end();
    }
    if (reset) {
        if (part!=(unsigned)i-1) partPage=1;
        part = (unsigned)i-1;
        detail = tape::detail(r,part,rate);
        proposed.reset();
        custom = false;
    }
    controls::line();
    ui::TextWrapped("%s / %s / %s   %u B   %u Hz",detail.role.c_str(),detail.family.c_str(),
                    detail.source.c_str(),detail.bytes,detail.clock);
    if (entry.profile[0]) ui::Text(_("Profile: %s"),entry.profile);
    const bool expanded=controls::fold(_("TLV entries (* required)"));
#ifdef TAPEMZ_UI_PROBE
    probeItem("tagTree");
#endif
    if (expanded) {
        // Po rozbalení musí být vidět stránkování i první odkaz do Hexdumpu.
        if (ui::IsItemToggledOpen() && ui::GetContentRegionAvail().y<5*ui::GetFrameHeightWithSpacing())
            ui::SetScrollHereY(.15f);
        auto rows=[&](const char *name,const tape::TagIndex &index,int &page) {
            if (index.pages.empty()) return;
            ui::PushID(&page);
            controls::section(name);
            const int pages=(int)index.pages.size();
            if (pages>1) {
                ui::TextUnformatted(_("Page"));
                ui::SameLine();
                ui::BeginDisabled(page<=1);
                if (ui_button_icon("##previous",ICON_LC_CHEVRON_LEFT,UI_BUTTON_DEFAULT,ui_px(UI_CONTROL_H))) --page;
                ui::EndDisabled();
                ui::SameLine();
                auto chosen=(unsigned)page;
                if (ui_dec_field("##page",&chosen,(unsigned)pages)) page=(int)chosen;
#ifdef TAPEMZ_UI_PROBE
                if (&page==&blockPage) probeItem("tagPage");
#endif
                page=std::clamp(page,1,pages);
                ui::SameLine();
                ui::Text("/ %d",pages);
                ui::SameLine();
                ui::BeginDisabled(page>=pages);
                if (ui_button_icon("##next",ICON_LC_CHEVRON_RIGHT,UI_BUTTON_DEFAULT,ui_px(UI_CONTROL_H))) ++page;
                ui::EndDisabled();
            } else page=1;
            for (const auto &tag:tape::tagPage(r.bytes,index,(unsigned)page-1)) {
                ui::PushID((int)tag.offset);
                char label[16];
                std::snprintf(label,sizeof label,"%08X",tag.offset);
                if (controls::action(label)) inspectTag=tag;
#ifdef TAPEMZ_UI_PROBE
                if (&page==&blockPage && page==pages) probeItem("lastTag");
#endif
                if (ui::IsItemHovered()) ui::SetTooltip("%s",_("View bytes"));
                ui::SameLine();
                ui::TextWrapped("%s",tag.text.c_str());
                ui::PopID();
            }
            ui::PopID();
        };
        rows(_("Block"),detail.blockIndex,blockPage);
        rows(_("Part"),detail.partIndex,partPage);
    }
    if (!detail.error.empty()) { controls::problem(detail.error.c_str()); return; }
    if (detail.reader >= 0) {
        auto check = detail.reader == 0 ? _("Unreadable") : detail.reader == 1 ? _("Low margin") : _("OK");
        ui::TextWrapped(_("Current reader: %s. Short, long and period margins: %.2f / %.2f / %.2f us"),
                        check,detail.margins[0],detail.margins[1],detail.margins[2]);
    }
    unfold(Form::Part);
    const bool editTiming=controls::fold(_("Edit timing"));
#ifdef TAPEMZ_UI_PROBE
    probeItem("partTree");
#endif
    if (editTiming) {
        controls::note(_("Only existing fields can be changed. Switching part or reader rate resets pending edits."));
        for (auto &field : detail.fields) {
            ui::PushID(&field);
            if (controls::number(field.name.c_str(),&field.value)) {
                custom=false;
                proposed=tape::previewPart(r,part,detail.fields,rate);
            }
#ifdef TAPEMZ_UI_PROBE
            if (field.name==_("Timebase (Hz)")) probeItem("partTimebase");
#endif
            ui::PopID();
        }
        controls::note(_("Manual timing clears the block profile and its arguments. Other tags are preserved. Check playback after the edit."));
        if (proposed) {
            if (proposed->error.empty()) readerComparison(detail,*proposed);
            else controls::problem(proposed->error.c_str());
#ifdef TAPEMZ_UI_PROBE
            probeItem(proposed->error.empty() ? "partCompared" : "partInvalid");
#endif
        }
        const bool valid=proposed && proposed->error.empty();
        ui::BeginDisabled(!valid);
        controls::check(_("Use custom timing"),&custom);
#ifdef TAPEMZ_UI_PROBE
        probeItem("partConsent");
#endif
        ui::EndDisabled();
        ui::BeginDisabled(!valid || !custom);
        if (submit(_("Apply part changes"),Form::Part)) {
            payload = tape::modifyPart(r,part,detail.fields,r.problem);
            if (!payload.empty()) command = tape::Action::Replace;
        }
#ifdef TAPEMZ_UI_PROBE
        probeItem(valid && custom ? "partApply" : "partLocked");
#endif
        ui::EndDisabled();
        controls::beside(_("Reset fields"));
        if (controls::action(_("Reset fields"))) {
            detail=tape::detail(r,part,rate);
            proposed.reset();
            custom=false;
        }
    }
}

void Editor::drawLegacy(tape::Revision &r) {
    const controls::Scope scope("legacy");
    unfold(Form::Recording);
    if (!controls::fold(_("Recording format and speed"))) return;
    const char *names[]{"Normal","Turbo","Fast IPL",nullptr,"FSK","Slow","Direct"};
    const char *current=legacyFormat>=0 && legacyFormat<=TMZ_FORMAT_DIRECT ? names[legacyFormat] : nullptr;
    controls::row(_("Recording format"));
    if (ui_combo_begin("##format",current ? current : "?")) {
        for (int i=0;i<=TMZ_FORMAT_DIRECT;++i) {
            if (!names[i] || !ui::Selectable(names[i],legacyFormat==i) || legacyFormat==i) continue;
            legacyFormat=i;
            if (i>TMZ_FORMAT_FASTIPL) manualPulses=false;
            legacySpeed=0;
            while (legacySpeed<CMTSPEED_CUSTOM && !tape::legacySpeedAllowed(i,legacySpeed)) ++legacySpeed;
        }
        ui_combo_end();
    }
    auto label=[&](int n)->std::string {
        if (!tape::legacySpeedAllowed(legacyFormat,n)) return "?";
        if (legacyFormat>=TMZ_FORMAT_FSK) return std::to_string(n);
        return cmtspeed_get_ratiotxt((en_CMTSPEED)n);
    };
    if (legacyFormat<=TMZ_FORMAT_FASTIPL && controls::option(_("Custom pulses"),&manualPulses) &&
        !manualPulses && !tape::legacySpeedAllowed(legacyFormat,legacySpeed)) {
        legacySpeed=1;
        while (legacySpeed<CMTSPEED_CUSTOM && !tape::legacySpeedAllowed(legacyFormat,legacySpeed)) ++legacySpeed;
    }
    if (manualPulses) {
        const char *labels[]={_("Long high (0.1 us)"),_("Long low (0.1 us)"),
                              _("Short high (0.1 us)"),_("Short low (0.1 us)")};
        ui::PushID("recordingWidths");
        for (unsigned i=0;i<4;++i) {
            auto value=(unsigned)std::max(widths[i],0);
            if (controls::number(labels[i],&value,65535)) widths[i]=(int)value;
        }
        ui::PopID();
        controls::note(_("All four lengths are required. The speed byte will be set to zero."));
    }
    const bool speeds=!manualPulses && legacyFormat!=TMZ_FORMAT_DIRECT;
    if (speeds) controls::row(_("Speed"));
    if (speeds && ui_combo_begin("##speed",label(legacySpeed).c_str())) {
        for (int i=0;i<CMTSPEED_CUSTOM;++i) {
            if (!tape::legacySpeedAllowed(legacyFormat,i)) continue;
            ui::PushID(i);
            if (ui::Selectable(label(i).c_str(),legacySpeed==i)) legacySpeed=i;
            ui::PopID();
        }
        ui_combo_end();
    }
    controls::note(_("Changing the recording does not install a loader. Apply any pending timing edits first."));
    const auto &e=r.doc->entries[r.selected];
    auto p=r.bytes.data()+e.offset;
    const bool custom=e.id==0x41 && std::any_of(p+15,p+23,[](uint8_t c){ return c!=0; });
    if (custom) controls::option(_("Replace custom pulses"),&clearPulses);
    controls::commands();
    ui::BeginDisabled((custom && !clearPulses) || (!manualPulses && !tape::legacySpeedAllowed(legacyFormat,legacySpeed)));
    if (submit(_("Apply recording format"),Form::Recording)) {
        payload=tape::legacyRecording(r,legacyFormat,manualPulses ? 0 : legacySpeed,clearPulses,r.problem,
                                      manualPulses ? &widths : nullptr);
        if (!payload.empty()) command=tape::Action::Replace;
    }
    ui::EndDisabled();
}

void Editor::drawClock(const tape::Revision &r,bool inserting) {
    if (clockFiles.empty()) return;
    const bool expanded=controls::fold(_("Preview MZ file clocks"));
#ifdef TAPEMZ_UI_PROBE
    probeItem("clockPreview");
#endif
    if (!expanded) return;
    if (ui::IsItemToggledOpen()) ui::SetScrollHereY(.2f);
    ui::PushID("region");
    controls::row(_("Block index"));
    if (ui_combo_begin("##file",std::to_string(clockFiles[clockFile]).c_str())) {
        ImGuiListClipper clip;
        clip.Begin((int)clockFiles.size());
        clip.IncludeItemByIndex(clockFile);
        while (clip.Step()) for (int i=clip.DisplayStart;i<clip.DisplayEnd;++i) {
            if (ui::Selectable(std::to_string(clockFiles[i]).c_str(),i==clockFile)) {
                clockFile=i;
                clockPart=1;
                impact.reset();
            }
#ifdef TAPEMZ_UI_PROBE
            if (i==1) probeItem("secondClockFile");
#endif
            if (i==clockFile) ui::SetItemDefaultFocus();
        }
        ui_combo_end();
    }
#ifdef TAPEMZ_UI_PROBE
    else probeItem("clockFiles");
#endif
    const auto block=clockFiles[clockFile];
    if (controls::stepper(_("Part"),&clockPart,1,r.doc->entries[block].parts,1))
        impact.reset();
    controls::row(_("Reader Hz"));
    if (ui_combo_begin("##rate",rate ? std::to_string(rate).c_str() : _("Nominal"))) {
        for (auto hz:{0u,44100u,48000u,96000u})
            if (ui::Selectable(hz ? std::to_string(hz).c_str() : _("Nominal"),hz==rate)) {
                rate=hz;
                impact.reset();
            }
        ui_combo_end();
    }
    if (!impact) impact=tape::clockImpact(r,block,clockPart-1,inserting ? newClock : timing[1].value,rate,inserting);
    if (!impact->error.empty()) controls::problem(impact->error.c_str());
    else {
        ui::TextWrapped("%s",impact->fixed ? _("Fixed by TIMEBASE") : _("Inherited from Machine Info"));
        readerComparison(impact->before,impact->after);
#ifdef TAPEMZ_UI_PROBE
        probeItem(impact->fixed ? "fixedClock" : "inheritedClock");
#endif
    }
    ui::PopID();
}

void Editor::drawBranch(const tape::Revision &r) {
    const controls::Scope scope("branch");
    unfold(Form::Menu);
    const bool opened=controls::fold(_("Jump or selection menu"));
#ifdef TAPEMZ_UI_PROBE
    probeItem("branchTree");
#endif
    if (!opened) return;
    if (ui::IsItemToggledOpen()) ui::SetScrollHereY(.12f);
    const auto id=r.doc->entries[r.selected].id;
    if (id==0x23 || id==0x28) {
        if (controls::action(_("Remove this branch block"))) command=tape::Action::RemoveBranch;
#ifdef TAPEMZ_UI_PROBE
        probeItem("branchRemove");
#endif
    }
    if (id==0x28) {
        if (controls::option(_("Edit current menu"),&editMenu)) {
            destinations=editMenu ? r.menuTargets() : std::vector<tape::BranchTarget>{};
            menuBranch=editMenu;
            loaded[size_t(Form::Menu)]=state(Form::Menu);
        }
#ifdef TAPEMZ_UI_PROBE
        probeItem("branchEdit");
#endif
        if (editMenu && destinations.empty()) {
            controls::problem(_("Editing requires valid targets and non-empty ASCII labels."));
            return;
        }
    }
    if (!editMenu) {
        ui::TextWrapped(_("Insert before #%u. Enter current block indices. Existing links keep their targets."),r.selected);
        const char *types[]{_("Jump"),_("Select")};
        int choice=menuBranch ? 1 : 0;
        controls::row(_("Type"));
        if (ui_segmented("##branchType",types,2,&choice)) menuBranch=choice!=0;
#ifdef TAPEMZ_UI_PROBE
        probeItem("branchMenu");
        const auto lo=ui::GetItemRectMin(),hi=ui::GetItemRectMax();
        probePoint("branchMenu",lo.x+(hi.x-lo.x)*.75f,(lo.y+hi.y)*.5f);
#endif
    }
    bool valid=true;
    auto target=[&](unsigned &index) {
        controls::number(_("Block index"),&index);
#ifdef TAPEMZ_UI_PROBE
        if (!menuBranch) probeItem("jumpIndex");
#endif
        if (index>=r.doc->count) {
            valid=false;
            controls::problem(_("Target outside the tape"));
            return;
        }
        if (editMenu && index==r.selected) {
            valid=false;
            controls::problem(_("Select a different target on this tape."));
        }
        const unsigned shifted=index+(!editMenu && index>=r.selected);
        const int distance=int(shifted)-int(r.selected);
        ui::TextWrapped("#%u (%02Xh) -> #%u  (%+d)",index,unsigned(r.doc->entries[index].id),shifted,distance);
        if (distance< -32768 || distance>32767) {
            valid=false;
            controls::problem(_("Target beyond the signed 16-bit range."));
        }
    };
    if (!menuBranch) target(jumpTarget);
    else {
        if (destinations.empty()) destinations={{r.selected,"A"},{jumpTarget,"B"}};
        unsigned remove=unsigned(destinations.size());
        for (unsigned j=0;j<destinations.size();++j) {
            auto &item=destinations[j];
            ui::PushID(int(j));
            controls::section((std::to_string(j+1)+".").c_str());
            char label[256];
            std::snprintf(label,sizeof label,"%s",item.label.c_str());
            if (controls::text(_("Name (ASCII)"),label,sizeof label)) item.label=label;
#ifdef TAPEMZ_UI_PROBE
            if (editMenu && !j) probeItem("branchLabel",ui::GetFontSize()*3);
#endif
            if (item.label.empty() || !printable(item.label)) {
                controls::problem(_("Check the duration, count and ASCII text."));
                valid=false;
            }
            target(item.index);
            ui::BeginDisabled(destinations.size()==1);
            if (controls::action(_("Remove field"))) remove=j;
            ui::EndDisabled();
            ui::PopID();
        }
        if (remove<destinations.size()) destinations.erase(destinations.begin()+remove);
        ui::BeginDisabled(destinations.size()>=255);
        if (controls::action(_("Add field"))) {
            destinations.push_back({jumpTarget,std::to_string(destinations.size()+1)});
            ui::SetScrollHereY(.8f);
        }
        ui::EndDisabled();
    }
    controls::commands();
    ui::BeginDisabled(!valid);
    if (editMenu ? submit(_("Apply menu changes"),Form::Menu) : controls::action(_("Insert block"))) command=tape::Action::InsertBranch;
#ifdef TAPEMZ_UI_PROBE
    probeItem("branchInsert");
#endif
    ui::EndDisabled();
}

bool Editor::drawHardware() {
    const char *states[]={_("Runs"),_("Uses hardware"),_("Runs without using hardware"),_("Incompatible")};
    ui::PushID("hw33");
    controls::line();
    if (!hardware.empty() && ui::BeginListBox("##rows",{-1,ui::GetTextLineHeightWithSpacing()*3.5f})) {
        for (unsigned i=0;i<hardware.size();++i) {
            const auto &row=hardware[i];
            char label[512];
            std::snprintf(label,sizeof label,"%u.   %02X  %02X  %02X   %s",i+1,row.type,row.id,row.info,
                          row.info<4 ? states[row.info] : _("Unknown"));
            ui::PushID(int(i));
            if (ui::Selectable(label,hardwareRow==i)) hardwareRow=i;
            if (ui::IsItemHovered()) ui::SetTooltip("%s",label);
            ui::PopID();
        }
        ui::EndListBox();
    }
    ui::BeginDisabled(hardware.size()>=255);
    if (controls::action(_("Add field"))) {
        hardwareRow=unsigned(hardware.size());
        hardware.emplace_back();
    }
    ui::EndDisabled();
    if (!hardware.empty()) {
        controls::beside(_("Remove field"));
        if (controls::action(_("Remove field"))) {
            hardware.erase(hardware.begin()+hardwareRow);
            if (hardwareRow && hardwareRow==hardware.size()) --hardwareRow;
        }
    }
    if (!hardware.empty()) {
        auto &row=hardware[hardwareRow];
        ui::Text("%u / %u",hardwareRow+1,unsigned(hardware.size()));
        ui::PushID(int(hardwareRow));
        controls::hex(_("Hardware Type"),&row.type,2);
        controls::hex(_("ID"),&row.id,2);
#ifdef TAPEMZ_UI_PROBE
        probeItem("hardwareID");
#endif
        if (row.info<4) {
            int state=int(row.info);
            if (controls::choice(_("Status"),&state,states,4)) row.info=unsigned(state);
        } else ui::Text("%02Xh   %s",row.info,_("Preserved binary field"));
        ui::PopID();
    }
    ui::PopID();
    bool valid=!hardware.empty() && std::all_of(hardware.begin(),hardware.end(),[](const auto &row) {
        return row.type<256 && row.id<256;
    });
    if (!valid) controls::note(_("Add 1 to 255 entries. Type and ID must be hexadecimal bytes (00-FF)."));
    return valid;
}

void Editor::drawBlock(tape::Revision &r) {
    auto e = r.doc->count ? &r.doc->entries[r.selected] : nullptr;
    const char *machines[]{_("Generic"),"MZ-700 / MZ-80K / MZ-80A","MZ-800","MZ-1500","MZ-80B"};
    if (r.doc->format==TAPE_TMZ && (!e || e->id!=0x43)) {
        const bool insert=controls::fold(_("Insert Machine Info before selection"));
#ifdef TAPEMZ_UI_PROBE
        probeItem("addClockTree");
#endif
        if (insert) {
            const controls::Scope scope("clock");
            if (!rangeReady) {
                clockEnd=r.selected;
                while (clockEnd<r.doc->count && r.doc->entries[clockEnd].id!=0x43) {
                    const auto &item=r.doc->entries[clockEnd];
                    if (item.id==0x46 && item.parts) clockFiles.push_back(clockEnd);
                    ++clockEnd;
                }
                rangeReady=true;
            }
            bool changed=controls::choice(_("Machine"),&newMachine,machines,IM_ARRAYSIZE(machines));
            changed|=controls::number(_("CPU clock (Hz)"),&newClock);
#ifdef TAPEMZ_UI_PROBE
            probeItem("addClockHz");
#endif
            changed|=controls::number(_("ROM version"),&newRom,255);
            if (changed) {
                confirmClock=false;
                impact.reset();
            }
            if (clockEnd>r.selected) {
                ui::TextWrapped(_("Default clock for indices %u to %u in physical order. Explicit part timebases take priority. Branches may change the playback order."),
                                r.selected,clockEnd-1);
                drawClock(r,true);
                controls::check(_("Apply to this clock region"),&confirmClock);
#ifdef TAPEMZ_UI_PROBE
                probeItem("addClockConsent");
#endif
            }
            ui::BeginDisabled(!newClock || newRom>255 || (clockEnd>r.selected && !confirmClock));
            if (controls::action(_("Insert block"))) {
                payload={0x43,6,0,0,0,uint8_t(newMachine),uint8_t(newClock),uint8_t(newClock>>8),
                         uint8_t(newClock>>16),uint8_t(newClock>>24),uint8_t(newRom)};
                command=tape::Action::InsertClock;
            }
#ifdef TAPEMZ_UI_PROBE
            probeItem(confirmClock ? "addClockReady" : "addClockLocked");
#endif
            ui::EndDisabled();
        }
    }
    if (e && e->id == 0x46 && e->parts) {
        controls::section(_("MZ file parts"));
        drawPart(r);
    }
    if (e) {
        drawBranch(r);
        const bool opened=controls::fold(_("Group or loop"));
#ifdef TAPEMZ_UI_PROBE
        probeItem("wrapTree");
#endif
        if (opened) {
            const controls::Scope scope("wrap");
            ui::Text("%s   #%u",_("First block index"),r.selected);
            controls::number(_("Last block index (inclusive)"),&wrapLast);
#ifdef TAPEMZ_UI_PROBE
            probeItem("wrapLast");
#endif
            const bool valid=wrapLast>=r.selected && wrapLast<r.doc->count;
            if (valid) ui::Text("#%u ... #%u   (%u)",r.selected,wrapLast,wrapLast-r.selected+1);
            else controls::problem(_("Invalid selection or destination."));
            controls::text(_("Group name (ASCII)"),wrapName,sizeof wrapName);
#ifdef TAPEMZ_UI_PROBE
            probeItem("wrapName");
#endif
            controls::beside(_("Create group"));
            ui::BeginDisabled(!valid || !*wrapName || !printable(wrapName));
            if (controls::action(_("Create group"))) {
                const auto n=std::strlen(wrapName);
                payload={0x21,uint8_t(n)};
                payload.insert(payload.end(),wrapName,wrapName+n);
                command=tape::Action::Wrap;
            }
#ifdef TAPEMZ_UI_PROBE
            probeItem("wrapGroup");
#endif
            ui::EndDisabled();
            controls::number(_("Loop repetitions"),&repeats,65535);
            controls::beside(_("Create loop"));
            ui::BeginDisabled(!valid || !repeats || repeats>65535);
            if (controls::action(_("Create loop"))) {
                payload={0x24,uint8_t(repeats),uint8_t(repeats>>8)};
                command=tape::Action::Wrap;
            }
#ifdef TAPEMZ_UI_PROBE
            probeItem("wrapLoop");
#endif
            ui::EndDisabled();
        }
    }
    if (editableGroup && e) {
        const controls::Scope scope("group");
        controls::text(_("Group name (ASCII)"),groupName,sizeof groupName);
#ifdef TAPEMZ_UI_PROBE
        probeItem("groupText");
#endif
        const size_t n=std::strlen(groupName);
        controls::beside(_("Rename"));
        ui::BeginDisabled(!n || !printable(groupName) ||
            (e->size==n+2 && !std::memcmp(groupName,r.bytes.data()+e->offset+2,n)));
        if (submit(_("Rename"),Form::Group)) {
            payload={0x21,uint8_t(n)};
            payload.insert(payload.end(),groupName,groupName+n);
            command=tape::Action::Replace;
        }
#ifdef TAPEMZ_UI_PROBE
        probeItem("groupSave");
#endif
        ui::EndDisabled();
    }
    if (legacyFormat>=0 && e) drawLegacy(r);
    if (e && !timing.empty()) {
        const controls::Scope scope("timing");
        controls::section(_("Block timing"));
        const char *pulsesets[]{"MZ-700 / MZ-80K / MZ-80A","MZ-800 / MZ-1500","MZ-80B"};
        bool clock = e->id == 0x43;
        if (e->id==0x11) {
            controls::row(_("Sinclair speed"));
            if (ui_combo_begin("##sinclair",_("Set pulse lengths..."))) {
                for (auto rate:tape::sinclairRates) {
                    const auto name=std::to_string(rate)+" Bd";
                    if (ui::Selectable(name.c_str())) tape::sinclairTiming(timing,rate);
                }
                ui_combo_end();
            }
            ui::SetItemTooltip("%s",_("Recalculate the pilot, sync and data pulses at 3.5 MHz. Review the values before applying."));
        }
        if (e->id == 0x41) controls::note(_("Zero gap and pulse values use the format defaults."));
        for (auto &field : timing) {
            const auto old=field.value;
            ui::PushID(&field);
            if (e->id >= 0x40 && (field.offset == 5 || (!clock && field.offset == 6))) {
                int value = field.value <= field.high ? (int)field.value : -1;
                if (controls::choice(field.name.c_str(),&value,field.offset == 5 ? machines : pulsesets,(int)field.high+1))
                    field.value = value;
            } else {
                controls::number(field.name.c_str(),&field.value,field.high);
#ifdef TAPEMZ_UI_PROBE
                if (clock && field.offset==6) probeItem("cpuClock");
#endif
                if (ui::IsItemHovered()) ui::SetTooltip("%u - %u",field.low,field.high);
            }
            if (clock && old!=field.value) {
                confirmClock=false;
                impact.reset();
            }
            ui::PopID();
        }
        if (clock && clockEnd > r.selected+1) {
            ui::TextWrapped(_("Default clock for indices %u to %u in physical order. Explicit part timebases take priority. Branches may change the playback order."),
                            r.selected+1,clockEnd-1);
            drawClock(r);
            controls::check(_("Apply to this clock region"),&confirmClock);
#ifdef TAPEMZ_UI_PROBE
            probeItem("confirmClock");
#endif
        }
        controls::commands();
        ui::BeginDisabled(clock && clockEnd > r.selected+1 && !confirmClock);
        if (submit(_("Apply block timing"),Form::Timing)) {
            payload = tape::modifyTiming(r,timing,r.problem);
            if (!payload.empty()) command = tape::Action::Replace;
        }
#ifdef TAPEMZ_UI_PROBE
        if (clock) probeItem(confirmClock ? "clockAllowed" : "clockLocked");
#endif
        ui::EndDisabled();
        controls::beside(_("Reset timing"));
        if (controls::action(_("Reset timing"))) { timing = tape::timingFields(r); confirmClock = false; impact.reset(); }
    }
    const char *kinds[]{_("Pause"),_("Stop"),_("Text"),_("Message"),_("Archive info"),_("Pure tone"),_("Hardware Type")};
    const controls::Scope scope("insert"); // Až do konce funkce, vkládání bloku je poslední oddíl.
    controls::section(_("Insert block"));
    if (controls::choice(_("Block type"),&kind,kinds,7)) {
        duration = kind == 3 ? 5 : 1000;
        archiveRow = -1;
        text[0] = 0;
    }
    bool changeBlock = loadedKind == kind || (loadedKind >= 0 && loadedKind <= 1 && kind <= 1);
    if (!kind || kind == 3 || kind == 5) {
        controls::number(!kind ? _("Milliseconds") : kind == 3 ? _("Seconds") : _("Pulse length (T-states)"),
                         &duration,kind==3 ? 255 : 65535);
        if (kind == 5) controls::number(_("Pulse count"),&pulses,65535);
    }
    if (kind == 4) {
        const char *fields[]{_("Title"),_("Publisher"),_("Author"),_("Year"),_("Language"),_("Type"),
                             _("Price"),_("Protection"),_("Origin"),_("Comment")};
        controls::line();
        if (!archive.empty() && ui::BeginListBox("##archive",{-1,ui::GetTextLineHeightWithSpacing()*4})) {
            for (int j=0; j<(int)archive.size(); ++j) {
                auto &record = archive[j];
                int category = record.first == 255 ? 9 : record.first <= 8 ? record.first : -1;
                auto label = (category < 0 ? std::to_string(record.first) : std::string(fields[category]))+"   ";
                bool editable = category >= 0 && printable(record.second);
                label += editable ? record.second : _("Preserved binary field");
                ui::PushID(j);
                ui::BeginDisabled(!editable);
                if (ui::Selectable(label.c_str(),j == archiveRow)) {
                    archiveRow = j;
                    archiveType = category;
                    std::memcpy(text,record.second.c_str(),record.second.size()+1);
                }
                ui::EndDisabled();
                ui::PopID();
            }
            ui::EndListBox();
        }
        controls::choice(_("Field"),&archiveType,fields,10);
    }
    if (kind >= 2 && kind <= 4) controls::text(_("Text (ASCII)"),text,sizeof text);
    if (kind == 4) {
        ui::BeginDisabled(!*text || !printable(text));
        if (controls::action(archiveRow < 0 ? _("Add field") : _("Update field"))) {
            auto record = std::make_pair((uint8_t)(archiveType == 9 ? 255 : archiveType),std::string(text));
            if (archiveRow < 0) archive.push_back(record);
            else archive[archiveRow] = record;
            archiveRow = -1;
            text[0] = 0;
        }
        ui::EndDisabled();
        if (archiveRow >= 0) {
            controls::beside(_("Remove field"));
            if (controls::action(_("Remove field"))) {
                archive.erase(archive.begin()+archiveRow);
                archiveRow = -1;
                text[0] = 0;
            }
            controls::beside(_("Deselect"));
            if (controls::action(_("Deselect"))) { archiveRow = -1; text[0] = 0; }
        }
    }
    const bool ready=kind!=6 || drawHardware();
    const char *positions[]{_("After selection"),_("Start of tape"),_("End of tape")};
    controls::choice(_("Insert at"),&placement,positions,3);
    controls::commands();
    ui::BeginDisabled(!ready);
    bool insert = controls::action(_("Insert block"));
    if (changeBlock) controls::beside(_("Replace block"));
    bool apply = changeBlock && submit(_("Replace block"),Form::Block);
#ifdef TAPEMZ_UI_PROBE
    if (changeBlock && kind==6) probeItem("hardwareApply");
#endif
    ui::EndDisabled();
    if (!insert && !apply) return;
    auto n = std::strlen(text);
    if ((kind == 0 && (!duration || duration > 65535)) || (kind == 3 && duration > 255) ||
        (kind == 5 && (!duration || duration > 65535 || !pulses || pulses > 65535)) ||
        ((kind == 2 || kind == 3) && (!n || !printable(text)))) {
        r.problem = _("Check the duration, count and ASCII text.");
        return;
    }
    if (kind == 4) {
        if (*text && (archiveRow < 0 || archive[archiveRow].second != text)) {
            r.problem = _("Add or update the field before saving the block.");
            return;
        }
        payload = tape::archiveBlock(archive);
        if (payload.empty()) { r.problem = _("Add 1 to 255 valid archive fields."); return; }
    } else if (kind==6) {
        payload=tape::hardwareBlock(hardware);
        if (payload.empty()) return;
    } else if (kind == 5) {
        payload = {0x12};
        append(payload,duration);
        append(payload,pulses);
    } else if (kind < 2) {
        payload = {0x20};
        append(payload,kind ? 0 : duration);
    } else {
        if (kind == 3) payload = {0x31,(uint8_t)duration};
        else payload = {0x30};
        payload.push_back((uint8_t)n);
        payload.insert(payload.end(),text,text+n);
    }
    command = apply ? tape::Action::Replace : placement==1 ? tape::Action::Prepend :
              placement==2 ? tape::Action::Append : tape::Action::Insert;
}

/** @file profile_ui.cpp
 * @brief Výběr zapisovače a přípustných parametrů podle registru TMZ. */
#include "controls.hpp"
#include "profile_ui.hpp"
#include "uikit/ui_widgets.h"
#include "libs/tmz/tmz_profile.h"
#include "imgui.h"
#include <algorithm>
#include <libintl.h>

/** @brief Přeloží text jedním voláním katalogu. */
#define _(s) gettext(s)
namespace ui=ImGui;

bool profileSettings(tape::Options &o,bool automatic) {
    bool changed=false;
    static const auto ids=tape::profiles();
    controls::row(_("MZF profile"));
    if (ui_combo_begin("##profile",o.profile.empty() ? _("Automatic") : o.profile.c_str())) {
        if (automatic && ui::Selectable(_("Automatic"),o.profile.empty())) {
            o.profile.clear();
            changed=true;
        }
        for (auto &id:ids) {
            if (id=="TAPEMZ-V1-LEGACY") continue;
            if (ui::Selectable(id.c_str(),o.profile==id) && o.profile!=id) {
                o.profile=id;
                changed=true;
            }
        }
        ui_combo_end();
        if (changed) {
            o.bd=0;
            o.loader=true;
            o.numerator=2;
            o.denominator=1;
            o.speed=0;
            o.gap=-1;
            o.pulses=tape::Options{}.pulses;
        }
    }
    if (ui::IsItemHovered()) {
        ui::BeginTooltip();
        ui::PushTextWrapPos(24*ui::GetFontSize());
        if (auto p=tmz_profile_find(o.profile.c_str())) {
            ui::TextUnformatted(_(p->description));
            ui::Text(_("Evidence: %s"),_(p->confidence));
        } else ui::TextUnformatted(_("ROM-800-NOMINAL for single programs, UNICMT for multi-record tapes."));
        ui::PopTextWrapPos();
        ui::EndTooltip();
    }
    if (o.profile=="TC-1.21") {
        std::string ratio=std::to_string(o.numerator)+":"+std::to_string(o.denominator);
        controls::row(_("TurboCopy ratio"));
        if (ui_combo_begin("##ratio",ratio.c_str())) {
            for (int a=1;a<=9;++a) for (int b=1;b<=9;++b) {
                if (2*a<b || a>3*b) continue;
                auto label=std::to_string(a)+":"+std::to_string(b);
                if (ui::Selectable(label.c_str(),label==ratio)) {
                    o.numerator=a;
                    o.denominator=b;
                    changed=true;
                }
            }
            ui_combo_end();
        }
        changed|=controls::option(_("Include preloader"),&o.loader);
    }
    if (o.profile.find("IC-")==0 || o.profile=="PEZIK-2.0A") {
        const auto current=o.bd ? std::to_string(o.bd) : _("Default");
        controls::row(_("Baud"));
        if (ui_combo_begin("##baud",current.c_str())) {
            const bool cpm=o.profile=="IC-10.2-CPM";
            const bool pezik=o.profile=="PEZIK-2.0A";
            for (unsigned n:{0,600,1200,1500,2400,2800,3200,3600}) {
                if (pezik ? (n && n!=2400 && n!=3200) :
                    cpm ? (n==600 || n==1200) : (n==1500 || n==3600)) continue;
                if (ui::Selectable(n ? std::to_string(n).c_str() : _("Default"),n==o.bd)) {
                    o.bd=n;
                    changed=true;
                }
            }
            ui_combo_end();
        }
    }
    if (o.profile.find("ROM-")==0 || o.profile=="UNICMT") {
        const char *names[]={_("Profile default"),_("Short (11000 / 5500)"),_("ROM (22000 / 11000)")};
        int gap=o.gap+1;
        if (controls::choice(_("Leader pulses"),&gap,names,3)) { o.gap=gap-1; changed=true; }
    }
    if (o.profile==TMZ_PROFILE_ID_MZ800EMU_CMT) {
        auto label=[](int n) {
            return n==0 ? _("Default (1:1)") : n==CMTSPEED_CUSTOM ? _("Custom") :
                   cmtspeed_get_ratiotxt(static_cast<en_CMTSPEED>(n));
        };
        controls::row(_("Speed"));
        if (ui_combo_begin("##speed",label(o.speed))) {
            for (int i=0;i<=CMTSPEED_CUSTOM;++i)
                if (ui::Selectable(label(i),i==o.speed)) { o.speed=i; changed=true; }
            ui_combo_end();
        }
        if (o.speed==CMTSPEED_CUSTOM) {
            changed|=controls::pair(_("Long H/L (us)"),&o.pulses[0],&o.pulses[1],1,65535);
            changed|=controls::pair(_("Short H/L (us)"),&o.pulses[2],&o.pulses[3],1,65535);
        }
    }
    const char *models[]={_("Omit"),_("Generic"),"MZ-700","MZ-800","MZ-1500","MZ-80B"};
    int machine=o.machine+1;
    if (controls::choice(_("Machine tag"),&machine,models,6)) { o.machine=machine-1; changed=true; }
    ui::SetItemTooltip("%s",_("Metadata only. This tag has no effect on timing."));
    return changed;
}

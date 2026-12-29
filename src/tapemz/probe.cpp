/** @file probe.cpp
 * @brief Ovládání nastavení, dokumentu a prohlížeče souborů bez pohybu systémového kurzoru. */
#include "probe.hpp"
#include "editor.hpp"
#include "libs/tape_ops/session.hpp"
#include "uikit/ui_scale.h"
#include "uikit/ui_tokens.h"
#include "uikit/ui_form.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <libintl.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <string_view>
#include <SDL3/SDL.h>

/** @brief Středy prvků z posledního snímku, platné pouze v hlavním vlákně. */
static std::map<std::string,ImVec2> targets;
/** @brief Identifikátory viewportů posledních viditelných prvků na hlavním vlákně. */
static std::map<std::string,ImGuiID> viewports;
/** @brief Počet stisknutí nad skutečně nalezeným prvkem dialogu. */
static int clicks=0;

/** @brief Vypůjčený klíč cíle, který má sonda před kliknutím posunout do viditelné části panelu. */
static const char *reveal=nullptr;

void probeItem(const char *name,float inputWidth) {
    auto lo=ImGui::GetItemRectMin(), hi=ImGui::GetItemRectMax();
    if (inputWidth>0 && hi.x>lo.x+inputWidth) hi.x=lo.x+inputWidth;
    if (reveal && std::string_view(name)==reveal) {
        auto draw=ImGui::GetWindowDrawList();
        if (lo.y<draw->GetClipRectMin().y || hi.y>draw->GetClipRectMax().y) ImGui::SetScrollHereY();
    }
    if (ImGui::IsItemVisible()) viewports[name]=ImGui::GetWindowViewport()->ID;
    if (ImGui::IsItemVisible()) targets[name]={(lo.x+hi.x)/2,(lo.y+hi.y)/2};
}

void probeDialog(const char *name) {
    auto window=ImGui::GetCurrentWindow()->RootWindow;
    if (!(window->Flags&ImGuiWindowFlags_Modal)) window=ImGui::GetTopMostPopupModal();
    if (!window || !window->Active || window->Hidden) return;
    viewports[name]=window->ViewportId;
    targets[name]={window->Pos.x+window->Size.x-ui_px(UI_WINDOW_PAD+12),
                   window->Pos.y+window->Size.y-ui_px(UI_WINDOW_PAD+UI_CONTROL_H/2)};
}

void probePoint(const char *name,float x,float y) {
    auto draw=ImGui::GetWindowDrawList();
    const auto lo=draw->GetClipRectMin(),hi=draw->GetClipRectMax();
    if (x>=lo.x && x<hi.x && y>=lo.y && y<hi.y) targets[name]={x,y};
}

bool probeVisible(const char *name) {
    return targets.count(name)!=0;
}

void probeFrame(int frame) {
    if (SDL_getenv("TAPEMZ_KEY_UP")) return;
    if (SDL_getenv("TAPEMZ_TAB")) {
        if (frame>=3 && frame<53) ImGui::GetIO().AddKeyEvent(ImGuiKey_Tab,frame%2!=0);
        return;
    }
    if (SDL_getenv("TAPEMZ_HEX_TAB")) {
        auto &keys=ImGui::GetIO();
        for (int tick:{4,10,29}) if (frame==tick || frame==tick+1) {
            keys.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            keys.AddKeyEvent(tick==4 ? ImGuiKey_5 : ImGuiKey_G,frame==tick);
        }
        if (frame==15) keys.AddInputCharactersUTF8("1F");
        if (frame==34) keys.AddInputCharactersUTF8("2A");
        if (frame==38 || frame==39) keys.AddKeyEvent(ImGuiKey_Escape,frame==38);
        if (frame==19 || frame==20) keys.AddKeyEvent(ImGuiKey_Tab,frame==19);
        return;
    }
    reveal=nullptr;
    const bool compact=SDL_getenv("TAPEMZ_COMPACT") || SDL_getenv("TAPEMZ_EXPORT_JSON") ||
                       SDL_getenv("TAPEMZ_SETTINGS_DPI");
    auto &io=ImGui::GetIO();
    io.DeltaTime=1.f/60;
    if (const auto *path=SDL_getenv("TAPEMZ_NAV_DPI")) {
        auto key=[&](int n,ImGuiKey code,ImGuiKey mod=ImGuiKey_None) {
            if (frame!=n && frame!=n+1) return;
            if (mod!=ImGuiKey_None) io.AddKeyEvent(mod,frame==n);
            io.AddKeyEvent(code,frame==n);
        };
        key(7,ImGuiKey_O,ImGuiMod_Ctrl);
        key(14,ImGuiKey_L,ImGuiMod_Ctrl);
        key(18,ImGuiKey_A,ImGuiMod_Ctrl);
        if (frame==22) io.AddInputCharactersUTF8(path);
        key(26,ImGuiKey_Enter);
        key(36,ImGuiKey_2,ImGuiMod_Ctrl);
        key(40,ImGuiKey_Home);
        key(44,ImGuiKey_DownArrow,ImGuiMod_Shift);
        key(49,ImGuiKey_4,ImGuiMod_Ctrl);
        key(54,ImGuiKey_Enter);
        key(61,ImGuiKey_Comma,ImGuiMod_Ctrl);
        key(69,ImGuiKey_Escape);
        key(76,ImGuiKey_W,ImGuiMod_Ctrl);
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_MEDIA")) {
        if (frame==3 || frame==4) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==3);
            io.AddKeyEvent(ImGuiKey_2,frame==3);
        }
        return;
    }
    auto tapButton=[&](int at,const char *label) {
        if (frame==at-4) reveal=label;
        auto it=targets.find(label);
        if (it==targets.end() || frame<at-3 || frame>at+1) return;
        io.AddMousePosEvent(it->second.x,it->second.y);
        if (frame>=at) io.AddMouseButtonEvent(0,frame==at);
    };
    const char *listing=SDL_getenv("TAPEMZ_LIST");
    if (const char *path=listing ? listing : SDL_getenv("TAPEMZ_Z80")) {
        for (int tick:{3,26,45}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            if (tick!=45) io.AddKeyEvent(ImGuiMod_Shift,frame==tick);
            io.AddKeyEvent(tick==45 ? ImGuiKey_A : listing ? ImGuiKey_L : ImGuiKey_D,frame==tick);
        }
        tapButton(11,"z80Exec");
        tapButton(18,listing ? "listFirst" : "z80First");
        tapButton(34,listing ? "listSave" : "z80Save");
        tapButton(42,"fileName");
        if (frame==48) io.AddInputCharactersUTF8(path);
        if (frame==50 || frame==51) io.AddKeyEvent(ImGuiKey_Enter,frame==50);
        targets.clear();
        return;
    }
    if (const char *html=SDL_getenv("TAPEMZ_SHEET")) {
        for (int tick:{3,37}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            if (tick==3) io.AddKeyEvent(ImGuiMod_Shift,frame==tick);
            io.AddKeyEvent(tick==3 ? ImGuiKey_P : ImGuiKey_A,frame==tick);
        }
        tapButton(11,"sheetCombo");
        tapButton(18,"sheetOther");
        tapButton(26,"sheetSave");
        tapButton(34,"fileName");
        if (frame==40) io.AddInputCharactersUTF8(html);
        if (frame==42 || frame==43) io.AddKeyEvent(ImGuiKey_Enter,frame==42);
        targets.clear();
        return;
    }
    if (const char *csv=SDL_getenv("TAPEMZ_COLLECTION_OUT")) {
        for (int tick:{3,44,79}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==44 ? ImGuiKey_A : ImGuiKey_B,frame==tick);
        }
        tapButton(11,"catalogScan");
        tapButton(23,"catalogSearch");
        if (frame==27) io.AddInputCharactersUTF8("unique");
        tapButton(34,"catalogSave");
        tapButton(41,"fileName");
        if (frame==47) io.AddInputCharactersUTF8(csv);
        if (frame==49 || frame==50) io.AddKeyEvent(ImGuiKey_Enter,frame==49);
        tapButton(65,"catalogFirst");
        targets.clear();
        return;
    }
    if (const auto *basic=SDL_getenv("TAPEMZ_BASIC")) {
        if (frame==3 || frame==4) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==3);
            io.AddKeyEvent(ImGuiMod_Shift,frame==3);
            io.AddKeyEvent(ImGuiKey_T,frame==3);
        }
        tapButton(10,"importBasic");
        tapButton(19,"fileName");
        if (frame==22 || frame==23) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==22);
            io.AddKeyEvent(ImGuiKey_A,frame==22);
        }
        if (frame==25) io.AddInputCharactersUTF8(basic);
        if (frame==27 || frame==28) io.AddKeyEvent(ImGuiKey_Enter,frame==27);
        tapButton(40,"createBasic");
        targets.clear();
        return;
    }
    if (const char *report=SDL_getenv("TAPEMZ_EXPORT_JSON")) {
        const auto *wav=SDL_getenv("TAPEMZ_EXPORT_WAV");
        if (!wav) return;
        if (frame==3 || frame==4) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==3);
            io.AddKeyEvent(ImGuiKey_8,frame==3);
        }
        const int start=frame<46 ? 30 : 83;
        if (SDL_getenv("TAPEMZ_EXPORT_KEYS")) {
            for (int tick:{11,18,22,49,59,75,start}) if (frame==tick || frame==tick+1) {
                io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
                if (tick!=11 && tick!=22 && tick!=start) io.AddKeyEvent(ImGuiMod_Shift,frame==tick);
                io.AddKeyEvent(tick==22 ? ImGuiKey_J : tick==start ? ImGuiKey_L : ImGuiKey_Enter,frame==tick);
            }
            if (frame==53 || frame==54) io.AddKeyEvent(ImGuiKey_Space,frame==53);
        } else {
            tapButton(11,"previewExport");
            tapButton(18,"saveResult");
            tapButton(22,"saveExportReport");
            tapButton(51,"acceptLoss");
            tapButton(59,"saveResult");
            tapButton(75,"saveResult");
            tapButton(start,"fileName");
        }
        if (frame==65 || frame==66) io.AddKeyEvent(ImGuiKey_Escape,frame==65);
        const auto n=frame-start;
        if (n==3 || n==4) {
            io.AddKeyEvent(ImGuiMod_Ctrl,n==3);
            io.AddKeyEvent(ImGuiKey_A,n==3);
        }
        if (n==6) io.AddInputCharactersUTF8(frame<46 ? report : wav);
        if (n==8 || n==9) io.AddKeyEvent(ImGuiKey_Enter,n==8);
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_HYSTERESIS")) {
        if (frame==3 || frame==4) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==3);
            io.AddKeyEvent(ImGuiKey_7,frame==3);
        }
        tapButton(11,"analyzeAll");
        tapButton(24,"trySchmitt");
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_CANCEL_LINK")) {
        tapButton(9,"sessionAudio");
        for (int tick:{14,22}) if (frame==tick || frame==tick+1) io.AddKeyEvent(ImGuiKey_Escape,frame==tick);
        targets.clear();
        return;
    }
    if (const char *good=SDL_getenv("TAPEMZ_LINK_GOOD")) {
        if (frame<50) {
            const int tick=frame%25;
            tapButton(frame<25 ? 6 : 31,"sessionAudio");
            for (int press:{11,14}) if (tick==press || tick==press+1) {
                io.AddKeyEvent(ImGuiMod_Ctrl,tick==press);
                io.AddKeyEvent(press==11 ? ImGuiKey_L : ImGuiKey_A,tick==press);
            }
            if (tick==17 && (frame<25 || !SDL_getenv("TAPEMZ_SUGGEST")))
                io.AddInputCharactersUTF8(frame<25 ? SDL_getenv("TAPEMZ_LINK_BAD") : good);
            if (tick==19 || tick==20) io.AddKeyEvent(ImGuiKey_Enter,tick==19);
            targets.clear();
            return;
        }
        frame-=50;
    }
    if (SDL_getenv("TAPEMZ_REPLAY")) {
        if (frame==3 || frame==4) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==3);
            io.AddKeyEvent(ImGuiKey_7,frame==3);
        }
        auto it=targets.find("repeatAnalysis");
        if (it!=targets.end()) {
            io.AddMousePosEvent(it->second.x,it->second.y);
            if (frame==11 || frame==12) io.AddMouseButtonEvent(0,frame==11);
        }
        targets.clear();
        return;
    }
    if (auto mode=SDL_getenv("TAPEMZ_WIDTHS")) {
        bool reset=!SDL_strcmp(mode,"reset");
        for (int tick:{3,24}) {
            if (frame!=tick && frame!=tick+1) continue;
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==3 ? ImGuiKey_2 : ImGuiKey_5,frame==tick);
        }
        if (reset) {
            tapButton(11,"resizeInspector");
            tapButton(16,"resizeInspector");
        } else {
            static ImVec2 origin;
            const int tick=frame<24 ? 11 : 32;
            auto at=targets.find("resizeInspector");
            if (at!=targets.end() && frame>=tick-3 && frame<=tick) origin=at->second;
            if (frame>=tick-3 && frame<=tick+6) {
                io.AddMousePosEvent(origin.x+(frame>=tick+2 ? (tick==11 ? -80 : -32) : 0),origin.y);
                if (frame==tick || frame==tick+5) io.AddMouseButtonEvent(0,frame==tick);
            }
        }
        targets.clear();
        return;
    }
    if (const auto *kind=SDL_getenv("TAPEMZ_ZX_CREATE")) {
        const bool raw=!SDL_strcmp(kind,"bin");
        if (!raw) {
            for (int tick:{3,57,66}) if (frame==tick || frame==tick+1) {
                io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
                io.AddKeyEvent(tick==3 ? ImGuiKey_6 : tick==57 ? ImGuiKey_Z : ImGuiKey_Y,frame==tick);
            }
            tapButton(20,"zxBytes");
            if (frame==24) io.AddInputCharactersUTF8("01 02 AB");
        }
        tapButton(11,"zxTree");
        tapButton(32,"zxCode");
        tapButton(44,"zxApply");
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_PART_PREVIEW")) {
        for (int tick:{3,98,106}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==3 ? ImGuiKey_6 : tick==98 ? ImGuiKey_Z : ImGuiKey_Y,frame==tick);
        }
        tapButton(11,"partTree");
        for (int tick:{20,39,65}) {
            tapButton(tick,"partTimebase");
            if (frame==tick+3 || frame==tick+4) {
                io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick+3);
                io.AddKeyEvent(ImGuiKey_A,frame==tick+3);
            }
            if (frame==tick+6) io.AddInputCharactersUTF8(tick==20 ? "0" : tick==39 ? "3500000" : "2500000");
            if (frame==tick+8 || frame==tick+9) io.AddKeyEvent(ImGuiKey_Enter,frame==tick+8);
        }
        if (frame==30) reveal="partInvalid";
        if (frame==49) reveal="partCompared";
        if (frame==75) reveal="partLocked";
        tapButton(56,"partConsent");
        tapButton(83,"partConsent");
        tapButton(91,"partApply");
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_INSERT_CLOCK")) {
        for (int tick:{3,27,60,68}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==3 ? ImGuiKey_6 : tick==27 ? ImGuiKey_A : tick==60 ? ImGuiKey_Z : ImGuiKey_Y,frame==tick);
        }
        tapButton(10,"addClockTree");
        tapButton(17,"addClockConsent");
        tapButton(24,"addClockHz");
        if (frame==30) io.AddInputCharactersUTF8("2500000");
        if (frame==32 || frame==33) io.AddKeyEvent(ImGuiKey_Enter,frame==32);
        tapButton(38,"addClockLocked");
        tapButton(45,"addClockConsent");
        tapButton(52,"addClockReady");
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_CLOCK")) {
        for (int tick:{3,18,46,54}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==3 ? ImGuiKey_6 : tick==18 ? ImGuiKey_A : tick==46 ? ImGuiKey_Z : ImGuiKey_Y,frame==tick);
        }
        tapButton(9,"confirmClock");
        tapButton(15,"cpuClock");
        if (frame==21) io.AddInputCharactersUTF8("2500000");
        if (frame==23 || frame==24) io.AddKeyEvent(ImGuiKey_Enter,frame==23);
        tapButton(28,"clockLocked");
        tapButton(34,"confirmClock");
        tapButton(40,"clockAllowed");
        tapButton(64,"clockPreview");
        tapButton(72,"clockFiles");
        tapButton(79,"secondClockFile");
        if (compact) {
            if (frame==10 || frame==35) reveal="clockAllowed";
            if (frame==66) reveal="fixedClock";
            if (frame==82) reveal="inheritedClock";
        }
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_ROUTE")) {
        for (int tick:{5,22}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==5 ? ImGuiKey_3 : ImGuiKey_2,frame==tick);
        }
        tapButton(12,"prepareAudio");
        tapButton(29,"sortTime");
        // První stisk vybere aktivní řádek, druhý postoupí.
        for (int tick:{35,37}) if (frame==tick || frame==tick+1) io.AddKeyEvent(ImGuiKey_DownArrow,frame==tick);
        tapButton(42,"sortTime");
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_FAR_HEX")) {
        for (int tick:{4,12,34}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==4 ? ImGuiKey_5 : tick==12 ? ImGuiKey_End : ImGuiKey_Home,frame==tick);
        }
        if (frame==23 || frame==24) io.AddKeyEvent(ImGuiKey_UpArrow,frame==23);
        if (frame==55 || frame==56) io.AddKeyEvent(ImGuiKey_Escape,frame==55);
        for (int tick:{46,60}) if (frame==tick || frame==tick+1) {
            if (tick==60) io.AddKeyEvent(ImGuiMod_Shift,frame==tick);
            io.AddKeyEvent(ImGuiKey_F1,frame==tick);
        }
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_MASK")) {
        for (int tick:{4,9}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==4 ? ImGuiKey_5 : ImGuiKey_F,frame==tick);
        }
        if (frame==14) io.AddInputCharactersUTF8("A? ?? ?F");
        if (frame==18 || frame==19) io.AddKeyEvent(ImGuiKey_Enter,frame==18);
        for (int tick:{24,30,36}) if (frame==tick || frame==tick+1) {
            if (tick==36) io.AddKeyEvent(ImGuiMod_Shift,frame==tick);
            io.AddKeyEvent(ImGuiKey_F3,frame==tick);
        }
        for (int tick:{43,63,79}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==63 ? ImGuiKey_Home : ImGuiKey_End,frame==tick);
        }
        if (frame==47 || frame==60) io.AddKeyEvent(ImGuiMod_Shift,frame==47);
        for (int tick:{48,52,57}) if (frame==tick || frame==tick+1)
            io.AddKeyEvent(tick==57 ? ImGuiKey_RightArrow : ImGuiKey_LeftArrow,frame==tick);
        for (int tick:{68,74}) if (frame==tick || frame==tick+1)
            io.AddKeyEvent(tick==68 ? ImGuiKey_PageDown : ImGuiKey_PageUp,frame==tick);
        // Znaková sada je v inspektoru, v úzkém okně ho nejdřív otevře tlačítko Details.
        static bool narrow=false;
        if (frame==97) narrow=!targets.count("hexEncoding");
        if (narrow) tapButton(98,"hexDetails");
        tapButton(108,"hexEncoding");
        tapButton(119,"jpCg");
        if (frame>=84 && frame<=93) {
            auto pos=targets.find(frame<89 ? "firstHex" : "lastAscii");
            if (pos!=targets.end()) io.AddMousePosEvent(pos->second.x,pos->second.y);
            if (frame==86 || frame==92) io.AddMouseButtonEvent(0,frame==86);
        }
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_KEYS")) {
        tapButton(6,"sortName");
        auto key=[&](int n,ImGuiKey code) {
            if (frame==n || frame==n+1) io.AddKeyEvent(code,frame==n);
        };
        key(11,ImGuiKey_Home);
        key(15,ImGuiKey_PageDown);
        key(19,ImGuiKey_PageUp);
        key(23,ImGuiKey_End);
        key(27,ImGuiKey_UpArrow);
        if (frame==30 || frame==38) io.AddKeyEvent(ImGuiMod_Shift,frame==30);
        key(31,ImGuiKey_UpArrow);
        key(35,ImGuiKey_DownArrow);
        key(41,ImGuiMod_Ctrl);
        key(41,ImGuiKey_F);
        key(45,ImGuiKey_Home);
        if (frame==49) io.AddInputCharactersUTF8("R00");
        key(53,ImGuiKey_Enter);
        key(58,ImGuiKey_Home);
        key(62,ImGuiKey_DownArrow);
        key(66,ImGuiKey_Enter);
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_SORT")) {
        tapButton(6,"sortName");
        tapButton(13,"row0");
        if (frame==17 || frame==22) io.AddKeyEvent(ImGuiMod_Shift,frame==17);
        tapButton(20,"row1");
        tapButton(27,"sortName");
        tapButton(35,"sortName");
        tapButton(43,"sortBytes");
        for (int tick:{51,61}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==51 ? ImGuiKey_A : ImGuiKey_F,frame==tick);
        }
        if (frame==65) io.AddInputCharactersUTF8("B");
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_SIDES")) {
        tapButton(6,"row1");
        for (int tick:{11,39}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==11 ? ImGuiKey_6 : ImGuiKey_A,frame==tick);
        }
        tapButton(18,"splitTree");
        if (SDL_getenv("TAPEMZ_BALANCE")) {
            tapButton(26,"splitSuggest");
            tapButton(50,"splitOpen");
            targets.clear();
            return;
        }
        tapButton(26,"splitCheck");
        tapButton(34,"splitMinutes");
        if (frame==42) io.AddInputCharactersUTF8("1");
        if (frame==44 || frame==45) io.AddKeyEvent(ImGuiKey_Enter,frame==44);
        tapButton(51,"splitMeasure");
        if (frame==60) reveal="splitOver";
        if (frame==66) reveal="splitExact";
        tapButton(76,"splitOpen");
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_SETTINGS_DPI")) {
        if (frame==3 || frame==4) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==3);
            io.AddKeyEvent(ImGuiKey_Comma,frame==3);
        }
        tapButton(11,"language");
        tapButton(19,"choice");
        tapButton(28,"settingsEncoding");
        tapButton(37,"choiceSecond");
        tapButton(46,"inspector");
        tapButton(55,"settingsNewWindow");
        tapButton(64,"settingsPersist");
        if ((frame>=57 && frame<=59) || (frame>=66 && frame<=68)) {
            const auto hint=targets.find(frame<64 ? "windowHint" : "historyHint");
            if (hint!=targets.end()) io.AddMousePosEvent(hint->second.x,hint->second.y);
        }
        tapButton(74,"save");
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_AUDIO_SETTINGS")) {
        for (int tick:{3,76}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(ImGuiKey_Comma,frame==tick);
        }
        tapButton(12,"audioOut");
        tapButton(21,"choiceSecond");
        if (frame>=24 && frame<=29) reveal="audioNote";
        tapButton(36,"audioIn");
        tapButton(45,"choiceSecond");
        if (frame>=48 && frame<=53) reveal="audioMeter";
        tapButton(60,"audioTone");
        tapButton(68,"save");
        if (frame==86 || frame==87) io.AddKeyEvent(ImGuiKey_Escape,frame==86);
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_GRAPH")) {
        if (frame==3 || frame==4) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==3);
            io.AddKeyEvent(ImGuiKey_L,frame==3);
        }
        tapButton(11,"diagram");
        tapButton(22,"diagramTo");
        tapButton(33,"diagramFrom");
        tapButton(43,"diagramFilter");
        tapButton(51,"diagramWarnings");
        if (frame==56 || frame==57) io.AddKeyEvent(ImGuiKey_Escape,frame==56);
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_HARDWARE")) {
        for (int tick:{3,17,41,50}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==3 ? ImGuiKey_6 : tick==17 ? ImGuiKey_A : tick==41 ? ImGuiKey_Z : ImGuiKey_Y,frame==tick);
        }
        tapButton(13,"hardwareID");
        if (frame==21) io.AddInputCharactersUTF8("0A");
        tapButton(31,"hardwareApply");
        targets.clear();
        return;
    }
    if (const char *kind=SDL_getenv("TAPEMZ_BRANCH")) {
        if (*kind=='E') {
            for (int tick:{3,34,59,68}) if (frame==tick || frame==tick+1) {
                io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
                io.AddKeyEvent(tick==3 ? ImGuiKey_6 : tick==34 ? ImGuiKey_A : tick==59 ? ImGuiKey_Z : ImGuiKey_Y,frame==tick);
            }
            tapButton(11,"branchTree");
            tapButton(20,"branchEdit");
            tapButton(30,"branchLabel");
            if (frame==38) io.AddInputCharactersUTF8("Game");
            tapButton(49,"branchInsert");
            targets.clear();
            return;
        }
        const bool menu=*kind=='M';
        for (int tick:{3,23,48,57}) if ((tick!=23 || !menu) && (frame==tick || frame==tick+1)) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==3 ? ImGuiKey_6 : tick==23 ? ImGuiKey_A : tick==48 ? ImGuiKey_Z : ImGuiKey_Y,frame==tick);
        }
        tapButton(11,"branchTree");
        tapButton(20,menu ? "branchMenu" : "jumpIndex");
        if (!menu && frame==26) io.AddInputCharactersUTF8("2");
        if (!menu && (frame==28 || frame==29)) io.AddKeyEvent(ImGuiKey_Enter,frame==28);
        tapButton(37,"branchInsert");
        tapButton(69,"branchRemove");
        targets.clear();
        return;
    }
    if (const char *wrap=SDL_getenv("TAPEMZ_WRAP")) {
        tapButton(76,"unwrap");
        for (int tick:{3,24,55,63}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==3 ? ImGuiKey_6 : tick==24 ? ImGuiKey_A : tick==55 ? ImGuiKey_Z : ImGuiKey_Y,frame==tick);
        }
        tapButton(12,"wrapTree");
        tapButton(20,"wrapLast");
        if (frame==27) io.AddInputCharactersUTF8("1");
        if (*wrap=='G') {
            tapButton(34,"wrapName");
            if (frame==38) io.AddInputCharactersUTF8("AB");
            tapButton(46,"wrapGroup");
        } else tapButton(46,"wrapLoop");
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_MOVE_UNIT")) {
        for (int tick:{3,18,26}) {
            if (frame!=tick && frame!=tick+1) continue;
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==3 ? ImGuiKey_6 : tick==18 ? ImGuiKey_Z : ImGuiKey_Y,frame==tick);
        }
        tapButton(11,"moveUnit");
        tapButton(38,"groupText");
        for (int tick:{42,58,66}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==42 ? ImGuiKey_A : tick==58 ? ImGuiKey_Z : ImGuiKey_Y,frame==tick);
        }
        if (frame==45) io.AddInputCharactersUTF8("SIDE ## A");
        tapButton(51,"groupSave");
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_RENAME") && !SDL_getenv("TAPEMZ_RENAME_MOUSE")) {
        // Poprvé se rozepsané jméno zruší, podruhé potvrdí tlačítkem, Enter nevratnou volbu potvrdit nesmí.
        for (int tick:{5,40}) if (frame==tick || frame==tick+1) io.AddKeyEvent(ImGuiKey_F2,frame==tick);
        for (int tick:{30,34}) if (frame==tick || frame==tick+1) io.AddKeyEvent(ImGuiKey_Escape,frame==tick);
        if (frame==20 || frame==48) io.AddInputCharactersUTF8(frame==20 ? "AX" : "AY");
        if (frame==50 || frame==51) io.AddKeyEvent(ImGuiKey_Enter,frame==50);
        tapButton(58,"renameDialog");
        if (frame==64 || frame==65) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==64);
            io.AddKeyEvent(ImGuiKey_Z,frame==64);
        }
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_RENAME")) {
        for (int tick:{3,20,40,64}) {
            if (frame!=tick && frame!=tick+1) continue;
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==3 ? ImGuiKey_6 : tick==64 ? ImGuiKey_Z : ImGuiKey_A,frame==tick);
        }
        tapButton(10,"rename");
        tapButton(16,"renameText");
        tapButton(30,"renameConfirm");
        tapButton(36,"renameText");
        if (frame==23 || frame==43) io.AddInputCharactersUTF8(frame==23 ? "AX" : "AY");
        tapButton(48,"renameApply");
        tapButton(54,"renameConfirm");
        tapButton(60,"renameApply");
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_BYTE")) {
        for (int tick:{3,21,38,46}) {
            if (frame!=tick && frame!=tick+1) continue;
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==3 ? ImGuiKey_6 : tick==21 ? ImGuiKey_A :
                           tick==38 ? ImGuiKey_Z : ImGuiKey_Y,frame==tick);
        }
        const char *target=frame<14 ? "bodyTree" : frame<28 ? "bodyValue" : "bodyApply";
        if (compact && (frame==6 || frame==14 || frame==28)) reveal=target;
        auto pos=targets.find(target);
        if (pos!=targets.end()) {
            io.AddMousePosEvent(pos->second.x,pos->second.y);
            for (int tick:{10,18,31})
                if (frame==tick || frame==tick+1) io.AddMouseButtonEvent(0,frame==tick);
        }
        if (frame==24) io.AddInputCharactersUTF8("AB");
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_TAGS")) {
        if (frame==3 || frame==4 || frame==21 || frame==22 || frame==44 || frame==45) {
            const bool down=frame==3 || frame==21 || frame==44;
            io.AddKeyEvent(ImGuiMod_Ctrl,down);
            io.AddKeyEvent(frame<10 ? ImGuiKey_6 : frame<30 ? ImGuiKey_A : ImGuiKey_4,down);
        }
        const char *label=frame<14 ? "tagTree" : frame<28 ? "tagPage" : frame<44 ? "lastTag" : "record";
        if (frame==6) reveal="tagTree";
        if (frame==15) reveal="tagPage";
        if (frame==30) reveal="lastTag";
        auto pos=targets.find(label);
        if (pos!=targets.end()) {
            io.AddMousePosEvent(pos->second.x,pos->second.y);
            for (int tick:{10,18,35,51,53})
                if (frame==tick || frame==tick+1) io.AddMouseButtonEvent(0,frame==tick);
        }
        if (frame==24) io.AddInputCharactersUTF8("33");
        if (frame==26 || frame==27) io.AddKeyEvent(ImGuiKey_Enter,frame==26);
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_WAVE_TAIL")) {
        tapButton(11,"pcmTail");
        tapButton(20,"pcmTail");
        tapButton(29,"pcmTail");
        tapButton(40,"lastMinute");
        tapButton(51,"rangeOpen");
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_WAVE_SCAN")) {
        tapButton(8,"scanWave");
        if (frame==14) reveal="waveChannels";
        const auto it=targets.find("waveChannels");
        if (frame>=17 && frame<=23 && it!=targets.end()) {
            io.AddMousePosEvent(it->second.x+(frame>=20 ? 30.f : -12.f),it->second.y);
            if (frame==18 || frame==22) io.AddMouseButtonEvent(0,frame==18);
        }
        tapButton(28,"rangeZoom");
        tapButton(36,"rangeOpen");
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_HANDLES")) {
        if (frame==3) reveal="waveDrag";
        auto it=targets.find("waveDrag");
        if (frame>=6 && frame<=43 && it!=targets.end()) {
            float x=frame<12 ? -65.f : frame<16 ? -62.f : frame<24 ? 75.f :
                    frame<32 ? 36.f : frame<35 ? -65.f : -25.f;
            io.AddMousePosEvent(it->second.x+x,it->second.y);
            for (int tick:{8,14,22,33}) if (frame==tick) io.AddMouseButtonEvent(0,true);
            for (int tick:{9,18,26,40}) if (frame==tick) io.AddMouseButtonEvent(0,false);
        }
        if (frame==10 || frame==11) io.AddKeyEvent(ImGuiKey_M,frame==10);
        if (frame==37 || frame==38) io.AddKeyEvent(ImGuiKey_Escape,frame==37);
        tapButton(49,"exactRange");
        tapButton(57,"exactFirst");
        tapButton(68,"exactEnd");
        for (int at:{60,71}) {
            if (frame==at || frame==at+1) {
                io.AddKeyEvent(ImGuiMod_Ctrl,frame==at);
                io.AddKeyEvent(ImGuiKey_A,frame==at);
            }
            if (frame==at+3) io.AddInputCharactersUTF8(at==60 ? "38000" : "46000");
        }
        tapButton(80,"exactDone");
        tapButton(91,"viewBack");
        tapButton(99,"viewPlus");
        tapButton(107,"unitCombo");
        tapButton(115,"unitMicros");
        tapButton(125,"toggleMute");
        tapButton(133,"toggleMute");
        tapButton(141,"prevInterval");
        tapButton(148,"prevInterval");
        tapButton(155,"nextInterval");
        tapButton(162,"viewBack");
        tapButton(170,"waveDrag");
        tapButton(176,"waveDrag");
        tapButton(187,"barSend");
        if (frame==197 || frame==198) io.AddKeyEvent(ImGuiKey_Escape,frame==197);
        tapButton(209,"barSend");
        tapButton(221,"monitorSend");
        tapButton(231,"monitorSend");
        // Klik na zvolený cíl jen vrátí liště fokus pro mezerník.
        tapButton(243,"barSend");
        if (frame==250 || frame==251) io.AddKeyEvent(ImGuiKey_Space,frame==250);
        if (frame==263 || frame==264) io.AddKeyEvent(ImGuiKey_Escape,frame==263);
        tapButton(274,"panelListen");
        for (int tick:{282,290}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==282 ? ImGuiKey_Z : ImGuiKey_Y,frame==tick);
        }
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_REMOVE")) {
        tapButton(7,"row1");
        if (frame==11 || frame==16) io.AddKeyEvent(ImGuiMod_Ctrl,frame==11);
        tapButton(14,"row3");
        if (frame==18 || frame==19) io.AddKeyEvent(ImGuiKey_Delete,frame==18);
        if (frame==23 || frame==24) io.AddKeyEvent(ImGuiKey_Escape,frame==23);
        tapButton(30,"removeTool");
        tapButton(37,"confirmRemoval");
        for (int at:{43,51}) if (frame==at || frame==at+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==at);
            io.AddKeyEvent(at==43 ? ImGuiKey_Z : ImGuiKey_Y,frame==at);
        }
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_REORDER")) {
        tapButton(7,"row1");
        if (frame==11 || frame==16) io.AddKeyEvent(ImGuiMod_Ctrl,frame==11);
        tapButton(14,"row3");
        const auto it=targets.find(frame<24 ? "row3" : "row0");
        if (frame>=19 && frame<=29 && it!=targets.end()) {
            io.AddMousePosEvent(it->second.x+(frame>=22 ? 18 : 0),it->second.y-(frame>=24 ? 4 : 0));
            if (frame==20 || frame==28) io.AddMouseButtonEvent(0,frame==20);
        }
        for (int tick:{35,44}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==35 ? ImGuiKey_Z : ImGuiKey_Y,frame==tick);
        }
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_FORMAT_FILTER")) {
        if (frame==3 || frame==4) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==3);
            io.AddKeyEvent(ImGuiKey_O,frame==3);
        }
        tapButton(11,"sourceFile");
        tapButton(20,"formatChoice");
        tapButton(30,"audioFilter");
        if (frame==39 || frame==40) io.AddKeyEvent(ImGuiKey_Escape,frame==39);
        targets.clear();
        return;
    }
    if (const char *mode=SDL_getenv("TAPEMZ_PICK_FILES")) {
        const bool all=!SDL_strcmp(mode,"all");
        const bool single=!SDL_strcmp(mode,"single");
        const bool reverse=!SDL_strcmp(mode,"reverse");
        if (frame==3 || frame==4) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==3);
            io.AddKeyEvent(ImGuiKey_O,frame==3);
        }
        if (all) {
            if (frame==11 || frame==12) {
                io.AddKeyEvent(ImGuiMod_Ctrl,frame==11);
                io.AddKeyEvent(ImGuiKey_A,frame==11);
            }
        } else {
            if (!single) tapButton(11,"pickC");
            if (frame==16 || frame==21)
                io.AddKeyEvent(reverse || single ? ImGuiMod_Shift : ImGuiMod_Ctrl,frame==16);
            tapButton(19,"pickA");
        }
        tapButton(28,"pickOk");
        if (!single) tapButton(38,"pickOpen");
        targets.clear();
        return;
    }
    if (const auto *zip=SDL_getenv("TAPEMZ_ZIP")) {
        if (!SDL_strcmp(zip,"cancel")) {
            if (frame==9 || frame==10) io.AddKeyEvent(ImGuiKey_Escape,frame==9);
        } else {
            if (const auto *dest=SDL_getenv("TAPEMZ_ZIP_SAVE")) {
                tapButton(9,"zipSecond");
                for (int tick:{32,45}) if (frame==tick || frame==tick+1) {
                    io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
                    io.AddKeyEvent(tick==32 ? ImGuiKey_S : ImGuiKey_A,frame==tick);
                }
                tapButton(41,"fileName");
                if (frame==48) io.AddInputCharactersUTF8(dest);
                if (frame==51 || frame==52) io.AddKeyEvent(ImGuiKey_Enter,frame==51);
            } else {
                tapButton(9,"zipFilter");
                if (frame==13) io.AddInputCharactersUTF8("AB##");
            }
            tapButton(18,"zipOpen");
        }
        targets.clear();
        return;
    }
    if (const auto *path=SDL_getenv("TAPEMZ_LOCATE")) {
        tapButton(5,"locateRecent");
        if (frame==14 || frame==15) io.AddKeyEvent(ImGuiKey_Escape,frame==14);
        tapButton(26,"locateRecent");
        for (int tick:{36,40,48}) if (frame==tick || frame==tick+1) {
            if (tick!=48) io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==36 ? ImGuiKey_L : tick==40 ? ImGuiKey_A : ImGuiKey_Enter,frame==tick);
        }
        if (frame==44) io.AddInputCharactersUTF8(path);
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_JOIN")) {
        tapButton(31,"putPreview");
        tapButton(43,"putAppend");
        targets.clear();
        return;
    }
    if (const char *input=SDL_getenv("TAPEMZ_PUT")) {
        bool drop=SDL_getenv("TAPEMZ_PUT_DROP")!=nullptr;
        if (drop) {
            if (frame==14 || frame==15) io.AddKeyEvent(ImGuiKey_Escape,frame==14);
        } else if (SDL_getenv("TAPEMZ_PUT_KEY")) {
            if (frame==5 || frame==6) io.AddKeyEvent(ImGuiKey_Insert,frame==5);
        } else tapButton(5,"putPrograms");
        for (int tick:{13,17,51,58}) if ((!drop || tick>=51) && (frame==tick || frame==tick+1)) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==13 ? ImGuiKey_L : tick==17 ? ImGuiKey_A : tick==51 ? ImGuiKey_Z : ImGuiKey_Y,frame==tick);
        }
        if (!drop && frame==20) io.AddInputCharactersUTF8(input);
        if (!drop && (frame==23 || frame==24)) io.AddKeyEvent(ImGuiKey_Enter,frame==23);
        tapButton(31,"putPreview");
        tapButton(43,"putAppend");
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_EXTRACT_ONE")) {
        if (frame==2 || frame==3) io.AddKeyEvent(ImGuiKey_DownArrow,frame==2);
        for (int tick:{4,13,19}) if (frame==tick || frame==tick+1) {
            if (tick!=19) io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==4 ? ImGuiKey_E : tick==13 ? ImGuiKey_L : ImGuiKey_Enter,frame==tick);
        }
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_EXTRACT_ROWS")) {
        for (int tick:{4,16}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==4 ? ImGuiKey_A : ImGuiKey_E,frame==tick);
        }
        tapButton(10,"mark1");
        tapButton(23,"batchPreview");
        tapButton(35,"batchConsent");
        tapButton(43,"batchWrite");
        if (frame==54 || frame==55) io.AddKeyEvent(ImGuiKey_Escape,frame==54);
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_BATCH_SIDE")) {
        if (frame==3 || frame==4) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==3);
            io.AddKeyEvent(ImGuiKey_B,frame==3);
        }
        if (frame==7) reveal="batchInputs";
        tapButton(14,"batchSide");
        for (int tick:{21,26,31}) if (frame==tick || frame==tick+1)
            io.AddKeyEvent(tick==31 ? ImGuiKey_Enter : ImGuiKey_DownArrow,frame==tick);
        tapButton(42,"batchPreview");
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_BATCH_WRITE")) {
        if (frame==3 || frame==4) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==3);
            io.AddKeyEvent(ImGuiKey_B,frame==3);
        }
        if (SDL_getenv("TAPEMZ_BATCH_DECODE")) {
            tapButton(17,"batchDetection");
            tapButton(30,"batchThreshold");
            tapButton(44,"batchPreview");
            tapButton(61,"batchConsent");
            tapButton(73,"batchWrite");
            targets.clear();
            return;
        }
        tapButton(12,"batchPreview");
        if (const char *path=SDL_getenv("TAPEMZ_BATCH_CSV")) {
            if (SDL_getenv("TAPEMZ_BATCH_PUBLISH")) {
                tapButton(25,"batchConsent");
                tapButton(34,"batchWrite");
            }
            tapButton(51,"batchCsv");
            tapButton(63,"fileName");
            if (frame==66 || frame==67) {
                io.AddKeyEvent(ImGuiMod_Ctrl,frame==66);
                io.AddKeyEvent(ImGuiKey_A,frame==66);
            }
            if (frame==70) io.AddInputCharactersUTF8(path);
            if (frame==73 || frame==74) io.AddKeyEvent(ImGuiKey_Enter,frame==73);
            targets.clear();
            return;
        }
        if (const char *detail=SDL_getenv("TAPEMZ_BATCH_DETAIL")) {
            bool output=*detail=='O';
            if (output) {
                tapButton(25,"batchConsent");
                tapButton(34,"batchWrite");
            }
            int at=output ? 54 : 31;
            if (frame==at-9) reveal="batchResults";
            tapButton(at,"batchDetails");
            tapButton(at+13,output ? "batchResult" : "batchSource");
            targets.clear();
            return;
        }
        tapButton(23,"batchLocked");
        tapButton(30,"batchConsent");
        tapButton(37,"batchBack");
        tapButton(45,"batchPreview");
        tapButton(56,"batchLocked");
        tapButton(63,"batchConsent");
        tapButton(70,"batchWrite");
        targets.clear();
        return;
    }
    if (const char *folder=SDL_getenv("TAPEMZ_INPUT_FOLDER")) {
        for (int tick:{3,28,32}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==3 ? ImGuiKey_B : tick==28 ? ImGuiKey_L : ImGuiKey_A,frame==tick);
        }
        if (SDL_getenv("TAPEMZ_RECURSE")) tapButton(11,"scanSubfolders");
        tapButton(20,"addDirectory");
        if (frame==36) io.AddInputCharactersUTF8(folder);
        if (frame==39 || frame==40) io.AddKeyEvent(ImGuiKey_Enter,frame==39);
        targets.clear();
        return;
    }
    if (const char *folder=SDL_getenv("TAPEMZ_FOLDER")) {
        for (int tick:{3,17,21,32,36}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(tick==3 ? ImGuiKey_B : (tick==17 || tick==32) ? ImGuiKey_L : ImGuiKey_A,frame==tick);
        }
        tapButton(10,"chooseFolder");
        if (frame==24) io.AddInputCharactersUTF8("missing-folder-123");
        if (frame==39) io.AddInputCharactersUTF8(folder);
        for (int tick:{26,41}) if (frame==tick || frame==tick+1) io.AddKeyEvent(ImGuiKey_Enter,frame==tick);
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_LITERAL")) {
        if (frame==3 || frame==4) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==3);
            io.AddKeyEvent(ImGuiKey_O,frame==3);
        }
        if (SDL_getenv("TAPEMZ_VISITS")) {
            for (int tick:{11,23,29,62}) if (frame==tick || frame==tick+1) {
                io.AddKeyEvent(ImGuiMod_Alt,frame==tick);
                io.AddKeyEvent((tick==11 || tick==62) ? ImGuiKey_UpArrow : tick==23 ? ImGuiKey_LeftArrow : ImGuiKey_RightArrow,frame==tick);
            }
            if (frame==17 || frame==18) {
                io.AddKeyEvent(ImGuiMod_Ctrl,frame==17);
                io.AddKeyEvent(ImGuiKey_H,frame==17);
            }
            if (frame==43 || frame==44) io.AddKeyEvent(ImGuiKey_F5,frame==43);
            tapButton(37,"literalRow");
            tapButton(52,"visitFolder");
            // Druhý klik zůstane na původním místě i po přechodu do složky.
            if (frame==54 || frame==55) io.AddMouseButtonEvent(0,frame==54);
            tapButton(74,"literalRow");
            tapButton(76,"literalRow");
            targets.clear();
            return;
        }
        if (const char *typed=SDL_getenv("TAPEMZ_TYPED")) {
            for (int tick:{8,19,23}) if (frame==tick || frame==tick+1) {
                io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
                io.AddKeyEvent(tick==8 ? ImGuiKey_F : tick==19 ? ImGuiKey_L : ImGuiKey_A,frame==tick);
            }
            if (frame==11 && targets.count("filterActive")) io.AddInputCharactersUTF8("100");
            tapButton(15,"literalRow");
            if (frame==26 && targets.count("selectedFiltered")) io.AddInputCharactersUTF8(typed);
            if (frame==29 || frame==30) io.AddKeyEvent(ImGuiKey_Enter,frame==29);
            targets.clear();
            return;
        }
        const bool parent=SDL_getenv("TAPEMZ_PARENT")!=nullptr;
        auto it=targets.find(parent && frame<14 ? "ancestorMenu" : parent && frame<22 ? "ancestorRow" : "literalRow");
        if (it!=targets.end()) {
            io.AddMousePosEvent(it->second.x,it->second.y);
            const int start=parent ? 27 : 13;
            if (parent && (frame==10 || frame==11 || frame==18 || frame==19))
                io.AddMouseButtonEvent(0,frame==10 || frame==18);
            if (frame>=start && frame<=start+3) io.AddMouseButtonEvent(0,frame==start || frame==start+2);
        }
        targets.clear();
        return;
    }
    if (const char *action=SDL_getenv("TAPEMZ_PLACES")) {
        if (frame==3 || frame==4) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==3);
            io.AddKeyEvent(ImGuiKey_O,frame==3);
        }
        const bool adding=SDL_strcmp(action,"add")==0;
        const bool rename=SDL_strcmp(action,"rename")==0;
        const auto control=frame<16 ? (adding ? "addBookmark" : "editBookmark") :
                           rename ? "bookmarkName" : "removeBookmark";
        auto it=targets.find(control);
        if (it!=targets.end() && frame<24) {
            io.AddMousePosEvent(it->second.x,it->second.y);
            if (frame==11 || frame==12 || (!adding && (frame==20 || frame==21)))
                io.AddMouseButtonEvent(0,frame==11 || frame==20);
        }
        if (rename) {
            if (frame==25 || frame==26) {
                io.AddKeyEvent(ImGuiMod_Ctrl,frame==25);
                io.AddKeyEvent(ImGuiKey_A,frame==25);
            }
            if (frame==28) io.AddInputCharactersUTF8("Pásky ## 1");
            if (frame==31 || frame==32) io.AddKeyEvent(ImGuiKey_Enter,frame==31);
        }
        if (frame==37 || frame==38) io.AddKeyEvent(ImGuiKey_Escape,frame==37);
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_ZOOM")) {
        for (int tick:{2,58}) if (frame==tick || frame==tick+1) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==tick);
            io.AddKeyEvent(ImGuiKey_Comma,frame==tick);
        }
        auto track=targets.find("scaleTrack");
        if (track!=targets.end() && frame>=7 && frame<17) {
            io.AddMousePosEvent(track->second.x+(frame>=11 ? 400 : 0),track->second.y);
            if (frame==9 || frame==14) io.AddMouseButtonEvent(0,frame==9);
        }
        for (int tick:{19,22,25}) if (frame==tick || frame==tick+1)
            io.AddKeyEvent(tick==19 ? ImGuiKey_LeftArrow : tick==22 ? ImGuiKey_Home : ImGuiKey_End,frame==tick);
        tapButton(30,"scaleTrack");
        tapButton(36,"scaleTrack");
        tapButton(43,"scaleNumber");
        if (frame==46) io.AddInputCharactersUTF8("128");
        if (frame==48 || frame==49) io.AddKeyEvent(ImGuiKey_Enter,frame==48);
        tapButton(54,"cancel");
        tapButton(65,"scaleNumber");
        if (frame==68) io.AddInputCharactersUTF8("60");
        if (frame==70 || frame==71) io.AddKeyEvent(ImGuiKey_Enter,frame==70);
        tapButton(77,"save");
        targets.clear();
        return;
    }
    if (SDL_getenv("TAPEMZ_RESET")) {
        const int tick=frame%36;
        if (tick==2 || tick==3) {
            io.AddKeyEvent(ImGuiMod_Ctrl,tick==2);
            io.AddKeyEvent(ImGuiKey_Comma,tick==2);
        }
        const char *target=tick<12 || (tick>=17 && tick<24) ? "resetSettings" :
                           tick<29 ? "confirmDefaults" : frame<36 ? "cancel" : "save";
        if (tick>=5 && tick<=7) reveal="resetSettings";
        auto it=targets.find(target);
        if (it!=targets.end()) {
            io.AddMousePosEvent(it->second.x,it->second.y);
            if (tick==9 || tick==20 || tick==26 || tick==32) io.AddMouseButtonEvent(0,true);
            if (tick==10 || tick==21 || tick==27 || tick==33) io.AddMouseButtonEvent(0,false);
        }
        if (tick==14 || tick==15) io.AddKeyEvent(ImGuiKey_Escape,tick==14);
        targets.clear();
        return;
    }
    if (frame>=60) {
        if (frame==61 || frame==62 || frame==66 || frame==67 || frame==89 || frame==90) {
            bool down=frame==61 || frame==66 || frame==89;
            io.AddKeyEvent(ImGuiMod_Ctrl,down);
            io.AddKeyEvent(frame<66 ? ImGuiKey_2 : ImGuiKey_F,down);
        }
        if (frame==71) io.AddInputCharactersUTF8("SECOND!");
        if (frame==75 || frame==76) io.AddKeyEvent(ImGuiKey_Backspace,frame==75);
        auto row=targets.find("record");
        if (frame>=79 && frame<85 && row!=targets.end()) {
            io.AddMousePosEvent(row->second.x,row->second.y);
            if (frame==81 || frame==82) io.AddMouseButtonEvent(0,frame==81);
        }
        // Dvojklik na program v MZT ho ukládá do souboru, výpis bajtů se jménem otevře Enter.
        if (frame==84 || frame==85) io.AddKeyEvent(ImGuiKey_Enter,frame==84);
        if (frame==104 || frame==105) {
            io.AddKeyEvent(ImGuiMod_Ctrl,frame==104);
            io.AddKeyEvent(ImGuiKey_O,frame==104);
        }
        if (frame==111 || frame==112) io.AddKeyEvent(ImGuiKey_Escape,frame==111);
        auto name=targets.find("nameBytes");
        if (frame>=116 && name!=targets.end()) {
            io.AddMousePosEvent(name->second.x,name->second.y);
            if (frame==119 || frame==120) io.AddMouseButtonEvent(0,frame==119);
        }
        if (frame==94) io.AddInputCharactersUTF8("53 45");
        if (frame==97 || frame==98) io.AddKeyEvent(ImGuiKey_Enter,frame==97);
        targets.clear();
        return;
    }
    if (frame>=40) {
        // Přechod do výpisu bajtů a zadání absolutní adresy v šestnáctkové soustavě.
        if (frame==41 || frame==42 || frame==46 || frame==47) {
            bool down=frame==41 || frame==46;
            io.AddKeyEvent(ImGuiMod_Ctrl,down);
            io.AddKeyEvent(frame<46 ? ImGuiKey_5 : ImGuiKey_G,down);
        }
        if (frame==51) io.AddInputCharactersUTF8("10");
        if (frame==54 || frame==55) io.AddKeyEvent(ImGuiKey_Enter,frame==54);
        return;
    }
    int tick=frame%20;
    if (tick==2 || tick==3) {
        io.AddKeyEvent(ImGuiMod_Ctrl,tick==2);
        io.AddKeyEvent(ImGuiKey_Comma,tick==2);
    }
    const char *target=frame<12 ? "inspector" : frame<20 ? "cancel" : frame<27 ? "language" :
                       frame<31 ? "choice" : frame<35 ? "inspector" : "save";
    auto it=targets.find(target);
    if (it!=targets.end()) {
        io.AddMousePosEvent(it->second.x,it->second.y);
        if (frame==8 || frame==14 || frame==25 || frame==29 || frame==33 || frame==37) { io.AddMouseButtonEvent(0,true); ++clicks; }
        if (frame==9 || frame==15 || frame==26 || frame==30 || frame==34 || frame==38) io.AddMouseButtonEvent(0,false);
    }
    targets.clear();
}

bool probeCheck(const Preferences &prefs,const std::string &path) {
    Preferences restored;
    const char *expected=SDL_getenv("TAPEMZ_EXPECT");
    if (clicks==6 && !prefs.inspector && restored.read(path) && !restored.inspector &&
        restored.language==prefs.language && expected && !SDL_strcmp(gettext("Settings"),expected))
        return true;
    std::fprintf(stderr,"Probe: clicks=%d inspector=%d language=%s title=%s\n",
                 clicks,prefs.inspector,prefs.language.c_str(),gettext("Settings"));
    return false;
}

void probeDrag(int frame) {
    auto &io=ImGui::GetIO();
    const bool group=SDL_getenv("TAPEMZ_GROUP")!=nullptr;
    const bool menu=group && SDL_getenv("TAPEMZ_ROW_MENU");
    const bool clipboard=group && SDL_getenv("TAPEMZ_CLIPBOARD");
    // Opačný rozsah přes Shift, pak odebrání prostřední položky přes Ctrl.
    const char *name=frame<12 ? "source" : SDL_getenv("TAPEMZ_APPEND") ? "append" : "destination";
    if (group) {
        name=frame<10 ? "row3" : frame<16 ? "row0" : frame<22 ? "row1" :
             frame<34 ? "source" : !clipboard && SDL_getenv("TAPEMZ_APPEND") ? "append" : "destination";
        if (SDL_getenv("TAPEMZ_CHECKS")) {
            if (frame<22) name=frame<10 ? "mark0" : frame<16 ? "markAll" : "mark1";
        } else {
            if (frame==11 || frame==15) io.AddKeyEvent(ImGuiMod_Shift,frame==11);
            if (frame==17 || frame==21) io.AddKeyEvent(ImGuiMod_Ctrl,frame==17);
        }
        if (frame==6 || frame==7 || frame==12 || frame==13 || frame==18 || frame==19)
            io.AddMouseButtonEvent(0,frame%2==0);
        if (menu && frame>=23) {
            name=frame<27 ? "source" : frame<34 ? "copyRows" : frame<39 ? "destination" :
                 SDL_getenv("TAPEMZ_APPEND") ? "appendRows" : "insertRows";
            if (frame==24 || frame==25 || frame==36 || frame==37)
                io.AddMouseButtonEvent(1,frame%2==0);
            if (frame==30 || frame==31 || frame==42 || frame==43)
                io.AddMouseButtonEvent(0,frame%2==0);
        } else if (clipboard) {
            if (frame==24 || frame==25 || frame==29 || frame==30 || frame==41 || frame==42) {
                bool down=frame==24 || frame==29 || frame==41;
                io.AddKeyEvent(ImGuiMod_Ctrl,down);
                if (frame>=41 && SDL_getenv("TAPEMZ_APPEND")) io.AddKeyEvent(ImGuiMod_Shift,down);
                io.AddKeyEvent(frame<29 ? ImGuiKey_A : frame<41 ? ImGuiKey_C : ImGuiKey_V,down);
            }
            if (frame==36 || frame==37) io.AddMouseButtonEvent(0,frame==36);
        }
        frame-=22;
    }
    auto it=targets.find(name);
    if (it==targets.end()) return;
    io.BackendFlags|=ImGuiBackendFlags_HasMouseHoveredViewport;
    io.AddMouseViewportEvent(viewports[name]);
    io.AddMousePosEvent(it->second.x+(!clipboard && !menu && frame>=9 && frame<12 ? 18.f : 0.f),it->second.y);
    if (!clipboard && !menu && (frame==6 || frame==16)) io.AddMouseButtonEvent(0,frame==6);
}

bool probeCopyKeys(int frame,unsigned window) {
    if (frame!=94 && frame!=95 && frame!=102 && frame!=103) return true;
    if (!window) return false;
    const bool right=frame<100;
    const bool down=frame%2==0;
    const auto alt=right ? SDLK_RALT : SDLK_LALT;
    const auto scan=right ? SDL_SCANCODE_RALT : SDL_SCANCODE_LALT;
    const SDL_Keymod both=SDL_KMOD_LCTRL | (right ? SDL_KMOD_RALT : SDL_KMOD_LALT);
    auto send=[&](SDL_Keycode key,SDL_Scancode code,SDL_Keymod mod) {
        SDL_Event event{};
        event.type=down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.windowID=window;
        event.key.key=key;
        event.key.scancode=code;
        event.key.mod=mod;
        event.key.down=down;
        return SDL_PushEvent(&event);
    };
    if (down) return send(SDLK_LCTRL,SDL_SCANCODE_LCTRL,SDL_KMOD_LCTRL) &&
                     send(alt,scan,both) && send(SDLK_S,SDL_SCANCODE_S,both);
    return send(SDLK_S,SDL_SCANCODE_S,both) && send(alt,scan,SDL_KMOD_LCTRL) &&
           send(SDLK_LCTRL,SDL_SCANCODE_LCTRL,SDL_KMOD_NONE);
}

void probePick(int frame) {
    auto &io=ImGui::GetIO();
    if (frame>=180) {
        if (frame==184 || frame==185) io.AddKeyEvent(ImGuiKey_F5,frame==184);
        if (frame==190 || frame==191) io.AddKeyEvent(ImGuiKey_Escape,frame==190);
        if (frame>=195 && frame<=208) {
            const bool confirm=frame>=202;
            auto key=confirm ? "confirmReload" : "reloadButton";
            if (targets.count(key)) {
                const auto point=targets.at(key);
                io.BackendFlags|=ImGuiBackendFlags_HasMouseHoveredViewport;
                io.AddMouseViewportEvent(viewports.at(key));
                io.AddMousePosEvent(point.x,point.y);
                if (frame==198 || frame==199 || frame==205 || frame==206)
                    io.AddMouseButtonEvent(0,frame==198 || frame==205);
            }
        }
        return;
    }
    bool saving=frame>=45,copy=frame>=90,direct=frame>=135;
    frame%=45;
    if ((!saving && (frame==4 || frame==5)) || ((!copy || direct) && (frame==12 || frame==13))) {
        io.AddKeyEvent(ImGuiMod_Ctrl,frame%2==0);
        if (saving && !direct) io.AddKeyEvent(ImGuiMod_Shift,frame%2==0);
        io.AddKeyEvent(saving ? ImGuiKey_S : frame<10 ? ImGuiKey_N : ImGuiKey_O,frame%2==0);
    }
    auto field="fileName";
    auto it=targets.find(field);
    if (!direct && frame>=19 && frame<=24 && it!=targets.end()) {
        io.BackendFlags|=ImGuiBackendFlags_HasMouseHoveredViewport;
        io.AddMouseViewportEvent(viewports[field]);
        io.AddMousePosEvent(it->second.x,it->second.y);
        if (frame==22 || frame==23) io.AddMouseButtonEvent(0,frame==22);
    }
    if (direct) return;
    if (saving && (frame==25 || frame==26)) {
        io.AddKeyEvent(ImGuiMod_Ctrl,frame==25);
        io.AddKeyEvent(ImGuiKey_A,frame==25);
    }
    if (frame==27) io.AddInputCharactersUTF8(SDL_getenv(copy ? "TAPEMZ_PICK_COPY" : saving ? "TAPEMZ_PICK_SAVE" : "TAPEMZ_PICK"));
    if (frame==29 || frame==30) io.AddKeyEvent(ImGuiKey_Enter,frame==29);
}

/** @brief Nabídne úplný blok pauzy TZX s úmyslně chybným CRC přenosu.
 * @param data Nepoužitý kontext testu.
 * @param type Jediný nabízený typ SDL, nemusí se rozlišovat.
 * @param[out] size Délka statické zprávy v bajtech.
 * @return Vypůjčená zpráva platná až do ukončení procesu. Volá SDL na hlavním vlákně. */
static const void *SDLCALL brokenOffer(void *data,const char *type,size_t *size) {
    (void)data;
    (void)type;
    static const Uint8 message[]={'T','Z','X','1',3,0,0,0,0,0,0,0,0x20,1,0};
    *size=sizeof message;
    return message;
}

/** @brief Zpřístupní zprávu testu do odvolání izolované nabídky.
 * @param data Ukazatel na stálý vektor z vadné nabídky, neměnný po dobu čtení.
 * @param type Jediný typ nabídky SDL, při zkoušce se ignoruje.
 * @param[out] size Délka dat ve vlastnictví zkoušky.
 * @return Vypůjčená zpráva na hlavním vlákně. */
static const void *SDLCALL speedOffer(void *data,const char *type,size_t *size) {
    (void)type;
    const auto &bytes=*static_cast<const tape::Bytes *>(data);
    *size=bytes.size();
    return bytes.data();
}

/** @brief Ověří vnitřní meze, počty a časování MZP1 nezávisle na CRC.
 * @param src Vypůjčený vzorek speed_2x.mzt, čtyři položky včetně CMTSPEED.
 * @param dst Prázdný obraz TMZ na hlavním vlákně, bez dřívějších úprav k vrácení.
 * @pre Izolovaná schránka SDL dummy. Obě revize mají platný index po celou dobu volání.
 * @post Přepíše izolovanou schránku. Při úspěchu nezmění bajty ani revizi cíle.
 * @return True při zachování původního formátu u úplného výběru a odmítnutí všech vad.
 * @throws std::bad_alloc Při nedostatku paměti na vzorky. */
static bool malformedSpeeds(tape::Revision &src,tape::Revision &dst) {
    const char *types[]={"application/x-tapemz-entries-v1"};
    if (!Editor::publish(src,{0,1,2,3})) return false;
    size_t size=0;
    std::unique_ptr<Uint8,decltype(&SDL_free)> legacy(
        static_cast<Uint8 *>(SDL_GetClipboardData(types[0],&size)),SDL_free);
    if (!legacy || size!=12+src.bytes.size() || std::memcmp(legacy.get(),"MZF1",4) ||
        std::memcmp(legacy.get()+12,src.bytes.data(),src.bytes.size())) return false;
    if (!Editor::publish(src,{1,2})) return false;
    std::unique_ptr<Uint8,decltype(&SDL_free)> original(
        static_cast<Uint8 *>(SDL_GetClipboardData(types[0],&size)),SDL_free);
    if (!original || size!=16+128+8128+16 || std::memcmp(original.get(),"MZP1",4)) return false;
    const auto before=dst.bytes;
    const auto version=dst.version;
    // Paměť zůstane platná až do SDL_Quit i při neúspěšném odvolání nabídky.
    static tape::Bytes bad;
    for (unsigned i=0;i<6;++i) {
        bad.assign(original.get(),original.get()+size);
        if (!i) bad.resize(17);
        if (i==1) std::fill_n(bad.begin()+12,4,0xff);
        if (i==2) bad.pop_back();
        if (i==3) bad.resize(size-8);
        if (i==4) bad[size-16]^=1;
        if (i==5) std::fill(bad.end()-8,bad.end(),0);
        const auto n=SDL_Swap32LE(Uint32(bad.size()-12));
        std::memcpy(bad.data()+4,&n,4);
        const auto crc=SDL_Swap32LE(SDL_crc32(SDL_crc32(0,bad.data(),8),bad.data()+12,bad.size()-12));
        std::memcpy(bad.data()+8,&crc,4);
        if (!SDL_SetClipboardData(speedOffer,nullptr,&bad,types,1) || Editor::receive(dst,true) ||
            !SDL_ClearClipboardData() || dst.bytes!=before || dst.version!=version || dst.undoable()) return false;
    }
    return true;
}

/**
 * @brief Změří zachování pulzů při přenosu programu odděleného od CMTSPEED.
 * @param mode Režim jako u probeClipboard, zapůjčený do návratu.
 * @param marker Cesta pro synchronizaci odděleného odesílatele X11.
 * @pre Hlavní vlákno s izolovanou schránkou SDL. TAPEMZ_SPEED_SOURCE ukazuje
 * na speed_2x.mzt. Zkouška čte vstup, neukládá žádnou změnu na pásku.
 * @return Nula po potvrzení dat a historie, jinak jedna.
 * @post Ve schránce může zůstat výběr. Režim send zapisuje pouze marker.
 * @throws std::bad_alloc Při nedostatku paměti na testovací revize.
 */
static int speedClipboard(const char *mode,const char *marker) {
    auto path=SDL_getenv("TAPEMZ_SPEED_SOURCE");
    if (!path) return 1;
    size_t size=0;
    auto raw=static_cast<uint8_t *>(SDL_LoadFile(path,&size));
    if (!raw) return 1;
    tape::Revision src;
    src.bytes.assign(raw,raw+size);
    SDL_free(raw);
    src.doc.reset(tape_document_open(src.bytes.data(),Uint32(size),TAPE_MZF));
    if (!src.doc || src.doc->count!=4 || !src.doc->entries[1].speed ||
        !src.bindSource(path,tape::fingerprint(src.bytes))) return 1;
    const auto &fast=src.doc->entries[2];
    if (fast.pulses[0]!=235 || fast.pulses[1]!=247 || fast.pulses[2]!=120 || fast.pulses[3]!=139) return 1;
    const std::string action=mode;
    if (action=="local" || action=="send") {
        if (!Editor::publish(src,{2})) return 1;
        if (action=="send") {
            if (!SDL_SaveFile(marker,"1",1)) return 1;
            const auto deadline=SDL_GetTicks()+20000;
            while (SDL_GetTicks()<deadline) {
                SDL_PumpEvents();
                if (!SDL_GetPathInfo(marker,nullptr)) return 0;
                SDL_Delay(5);
            }
            return 1;
        }
    }
    const auto before=src.bytes;
    src.selected=0;
    if (Editor::receive(src,false) || src.bytes!=before || src.undoable() || src.dirty()) return 1;
    if (!Editor::receive(src,true) || src.doc->count!=5 || src.doc->entries[4].pulses[0]!=235 ||
        !src.travel(false) || src.bytes!=before) return 1;
    tape::Progress progress;
    tape::Options recipe{tape::Target::Tmz};
    recipe.single=2;
    auto expected=tape::convert(*src.doc,src.bytes,recipe,progress);
    if (!expected.error.empty() || expected.data.size()<11) return 1;
    tape::Revision dst;
    dst.bytes.assign(expected.data.begin(),expected.data.begin()+10);
    dst.doc.reset(tape_document_open(dst.bytes.data(),10,TAPE_TMZ));
    if (!dst.doc || !Editor::receive(dst,action=="append") || dst.bytes!=expected.data ||
        dst.origin(0).valid() || !dst.travel(false) || dst.bytes.size()!=10) return 1;
    if (action!="local") return 0;
    if (!Editor::copyRows(src,{2}) || !Editor::pasteRows(dst,true) || dst.bytes!=expected.data ||
        !dst.origin(0).valid() || dst.origin(0).offset!=1154 || !dst.travel(false)) return 1;
    if (!Editor::copyAfter(dst,src,{2},0) || dst.bytes!=expected.data || !dst.travel(false)) return 1;
    // Výběr ze dvou různých rychlostí neobsahuje jejich mezilehlou řídicí hlavičku.
    recipe.single=0;
    auto both=tape::convert(*src.doc,src.bytes,recipe,progress);
    if (!both.error.empty()) return 1;
    both.data.insert(both.data.end(),expected.data.begin()+10,expected.data.end());
    if (!Editor::copyRows(src,{0,2}) || !Editor::pasteRows(dst,true) || dst.bytes!=both.data ||
        !dst.travel(false) || !Editor::publish(src,{0,2}) || !Editor::receive(dst,true) ||
        dst.bytes!=both.data || !dst.travel(false)) return 1;
    return malformedSpeeds(src,dst) ? 0 : 1;
}

/** @brief Počká, až SDL zjistí typy nabízené vlastníkem schránky X11.
 * SDL 3.4 vydá jen data typu, který už zná. Po startu na typy teprve čeká ve frontě událostí,
 * bez jejího zpracování by SDL_GetClipboardData() vrátila NULL i při platné nabídce.
 * @pre Hlavní vlákno s inicializovaným obrazem a oknem SDL.
 * @post Zpracuje události SDL, obsah schránky nemění.
 * @return True po nalezení typu položek TapeMZ!, false po pěti sekundách. */
static bool waitForOffer() {
    const auto deadline=SDL_GetTicks()+5000;
    while (SDL_GetTicks()<deadline) {
        SDL_PumpEvents();
        size_t count=0;
        std::unique_ptr<char *,decltype(&SDL_free)> types(SDL_GetClipboardMimeTypes(&count),SDL_free);
        for (size_t i=0;types && i<count;++i)
            if (!SDL_strcmp(types.get()[i],"application/x-tapemz-entries-v1")) return true;
        SDL_Delay(5);
    }
    SDL_Log("Clipboard probe: no TapeMZ! entries offered");
    return false;
}

int probeClipboard(const char *mode,const char *marker) {
    const bool local=std::string(mode)=="local";
    const char *driver=SDL_GetCurrentVideoDriver();
    if (!driver || SDL_strcmp(driver,local ? "dummy" : "x11")) return 1;
    if (!SDL_CreateWindow("TapeMZ! clipboard test",64,64,SDL_WINDOW_HIDDEN)) return 1;
    if (!local && SDL_strcmp(mode,"send") && !waitForOffer()) return 1;
    const std::string kind=SDL_getenv("TAPEMZ_ISOLATED_CLIPBOARD");
    if (kind=="MZT") return speedClipboard(mode,marker);
    const auto format=kind=="MZF" ? TAPE_MZF : kind=="TAP" ? TAPE_TAP : kind=="TZX" ? TAPE_TZX : TAPE_TMZ;
    tape::Revision r;
    if (format==TAPE_TMZ || format==TAPE_TZX) {
        const char *header=format==TAPE_TMZ ? "TapeMZ!\x1a\x02\x00" : "ZXTape!\x1a\x01\x14";
        r.bytes.assign(header,header+10);
    }
    const size_t start=r.bytes.size();
    for (Uint8 i=1;i<=3;++i) {
        if (format==TAPE_MZF) {
            auto pos=r.bytes.size();
            r.bytes.resize(pos+129);
            r.bytes[pos]=1;
            r.bytes[pos+1]='A'+i;
            r.bytes[pos+2]=13;
            r.bytes[pos+18]=1;
            r.bytes.back()=i;
        } else if (format==TAPE_TAP) r.bytes.insert(r.bytes.end(),{3,0,255,i,Uint8(i^255)});
        else r.bytes.insert(r.bytes.end(),{0x20,i,0});
    }
    r.doc.reset(tape_document_open(r.bytes.data(),(Uint32)r.bytes.size(),format));
    if (!r.doc || r.doc->count!=3) return 1;
    if (local) {
        const auto initial=r.bytes;
        const char *types[]={"application/x-tapemz-entries-v1"};
        if (!SDL_SetClipboardData(brokenOffer,nullptr,nullptr,types,1) || Editor::receive(r,false) ||
            r.undoable() || r.dirty() || r.bytes!=initial) return 1;
        if (!SDL_SetClipboardText("not a tape") || Editor::receive(r,false) || r.dirty() || r.bytes!=initial ||
            !Editor::publish(r,{1}) || !Editor::publish(r,{0,2}) || Editor::publish(r,{2,0})) return 1;
    }
    if (std::string(mode)=="send") {
        if (!Editor::publish(r,{1}) || !Editor::publish(r,{0,2}) || !SDL_SaveFile(marker,"1",1)) return 1;
        Uint64 deadline=SDL_GetTicks()+20000;
        while (SDL_GetTicks()<deadline) {
            SDL_PumpEvents();
            if (!SDL_GetPathInfo(marker,nullptr)) return 0;
            SDL_Delay(5);
        }
        return 1;
    }
    const bool append=std::string(mode)=="append";
    const auto saved=r.bytes;
    auto expected=saved;
    const size_t width=(saved.size()-start)/3;
    tape::Bytes rows(saved.begin()+start,saved.begin()+start+width);
    rows.insert(rows.end(),saved.end()-width,saved.end());
    expected.insert(append ? expected.end() : expected.begin()+start+width,rows.begin(),rows.end());
    if (!Editor::receive(r,append)) { SDL_Log("%s",r.problem.c_str()); return 1; }
    return r.bytes==expected && r.doc->count==5 && r.travel(false) && r.bytes==saved && !r.dirty() ? 0 : 1;
}

void probeSwitch(int frame) {
    auto &io=ImGui::GetIO();
    if (frame==4 || frame==5 || frame==19 || frame==20 || frame==36 || frame==37) {
        const bool down=frame==4 || frame==19 || frame==36;
        io.AddKeyEvent(ImGuiMod_Ctrl,down);
        io.AddKeyEvent(ImGuiKey_P,down);
    }
    if (frame>=39 && frame<=43 && targets.count("unsavedTapes")) {
        const auto point=targets.at("unsavedTapes");
        io.BackendFlags|=ImGuiBackendFlags_HasMouseHoveredViewport;
        io.AddMouseViewportEvent(viewports.at("unsavedTapes"));
        io.AddMousePosEvent(point.x,point.y);
        if (frame==41 || frame==42) io.AddMouseButtonEvent(0,frame==41);
    }
    if (frame==9 || frame==46) io.AddInputCharactersUTF8(frame==9 ? "ALPHA" : "no-such-tape!");
    if (frame==12 || frame==13 || frame==28 || frame==29)
        io.AddKeyEvent(ImGuiKey_Enter,frame==12 || frame==28);
    if (frame==24 || frame==25) io.AddKeyEvent(ImGuiKey_DownArrow,frame==24);
    if (frame==50 || frame==51) io.AddKeyEvent(ImGuiKey_Escape,frame==50);
}

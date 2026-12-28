/**
 * @file test_window_layout.cpp
 * @brief Test rozmístění oken, volby ovladače obrazu a textu zkratek bez SDL_Init a bez okna.
 */
#include "tapemz/desktop_input.hpp"
#include "tapemz/window_layout.hpp"
#include <cstdio>
#include <string>

/** @brief Při neplatné podmínce vypíše řádek a ukončí test. @param x Podmínka bez vedlejších účinků. */
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"Window layout check failed at %d: %s\n",__LINE__,#x); return 1; } } while (0)

/** @brief Zkrátí zápis volby ovladače. @param v Nalezené nastavení. @return Text výsledku, "default" bez volby. */
static std::string picked(const desktop::VideoChoice &v) {
    const char *name=desktop::pickVideo(v);
    return name ? name : "default";
}

/** @brief Ověří plochy, vnitřní okna, odpojený monitor, pořadí pravidel pro ovladač a text zkratek.
 * @return 0 při shodě, jinak 1. */
int main() {
    CHECK(belowTitle({0,0,1920,1080})==(WindowRect{0,40,1920,1040}));
    CHECK(belowTitle({-1280,100,1280,608})==(WindowRect{-1280,100,1280,608}));

    // V okně 800 x 560 zůstane pruh 28 bodů k dokumentu v pozadí, větší okno dostane 85 % plochy.
    CHECK(innerRect({0,0,800,560},0)==(WindowRect{0,0,772,532}));
    CHECK(innerRect({10,20,2000,1000},50)==(WindowRect{60,70,1700,850}));
    for (int offset:{0,30,500}) {
        const auto r=innerRect({100,50,800,560},offset);
        CHECK(r.x>=100 && r.y>=50 && r.x+r.w<=900 && r.y+r.h<=610);
    }

    // Okno na odpojeném monitoru se vrátí na zbývající plochu, dosažitelné zůstane.
    const std::vector<WindowRect> left{{0,0,1920,1080}};
    const WindowRect lost{2500,200,900,600},kept{300,200,900,600};
    const auto back=lost.recover(left);
    CHECK(back.x>=0 && back.y>=0 && back.x+back.w<=1920 && back.y+back.h<=1080);
    CHECK(kept.recover(left)==kept && lost.recover({})==lost);

    CHECK(picked({})=="default" && picked({"","","",""})=="default");
    CHECK(picked({"wayland","x11","x11",":0"})=="wayland");
    CHECK(picked({"auto",nullptr,nullptr,":0"})=="x11,wayland");
    CHECK(picked({nullptr,"wayland","x11",":0"})=="default");
    CHECK(picked({nullptr,nullptr,"offscreen",":0"})=="offscreen");
    // Na macOS ImGui hlásí Cmd jako Ctrl, popisky zkratek proto ukazují ⌘. Jinde se text nemění.
    using desktop::shortcutText;
    CHECK(shortcutText("Ctrl+Shift+S",true)=="\u2318+Shift+S" && shortcutText("Ctrl+Shift+S",false)=="Ctrl+Shift+S");
    CHECK(shortcutText("Ctrl+Z / Y / Shift+Z",true)=="\u2318+Z / Y / Shift+Z");
    CHECK(shortcutText("Write the changed bytes to the tape (Ctrl+Enter).",true)==
          "Write the changed bytes to the tape (\u2318+Enter).");
    CHECK(shortcutText("Strg+F, Ctrl+G",true)=="\u2318+F, \u2318+G");
    CHECK(shortcutText("Hold Ctrl to move",true)=="Hold Ctrl to move" && shortcutText("LCtrl+A",true)=="LCtrl+A");
    // Cmd+H na macOS skrývá program, dialog tam má jinou klávesu. Delší slovo za Ctrl+ se nemění.
    CHECK(shortcutText("Show (Ctrl+H)",true)=="Show (\u2318+Shift+.)" && shortcutText("Strg+H",true)=="\u2318+Shift+.");
    CHECK(shortcutText("Show (Ctrl+H)",false)=="Show (Ctrl+H)" && shortcutText("Ctrl+Home",true)=="\u2318+Home");
    CHECK(desktop::dotFilesChord(false)==(ImGuiMod_Ctrl|ImGuiKey_H));
    CHECK(desktop::dotFilesChord(true)==(ImGuiMod_Ctrl|ImGuiMod_Shift|ImGuiKey_Period));
    CHECK(shortcutText("",true).empty() && shortcutText("Ctrl+",true)=="\u2318+");
    std::puts("Window layout: work areas, inner windows, lost display, video driver and shortcut text passed");
    return 0;
}

/**
 * @file test_window_layout.cpp
 * @brief Test rozmístění oken a volby ovladače obrazu bez SDL_Init a bez okna.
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

/** @brief Ověří plochy, vnitřní okna, odpojený monitor a pořadí pravidel pro ovladač. @return 0 při shodě, jinak 1. */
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
    std::puts("Window layout: work areas, inner windows, lost display and video driver passed");
    return 0;
}

/**
 * @file test_panels_imgui.cpp
 * @brief Panely Records a Compare v ImGui bez okna a rendereru: kurzor, výběr, filtr a shody dvou pásek.
 */
#include "tapemz/compare_view.hpp"
#include "tapemz/records_view.hpp"
#include "uikit/ui_fonts.h"
#include "uikit/ui_scale.h"
#include "imgui.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

/** @brief Vyhodnotí podmínku právě jednou a při chybě ukončí funkci s číslem řádku. */
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"Panels check failed at %d: %s\n",__LINE__,#x); return false; } } while (0)

/** @brief Seznam fyzických indexů pro porovnání výběru. */
using Rows=std::vector<unsigned>;

/** @brief Sestaví MZT z programů se čtyřmi bajty. @param names Jména v ASCII do 16 znaků. @return Obsah souboru. */
static tape::Bytes tapeOf(std::initializer_list<const char*> names) {
    tape::Bytes all;
    for (const char *name:names) {
        tape::Bytes data(132,0x55);
        std::fill(data.begin(),data.begin()+128,uint8_t(0));
        data[0]=1;
        std::memset(&data[1],0x0d,17);
        std::memcpy(&data[1],name,std::strlen(name));
        data[0x12]=4;
        all.insert(all.end(),data.begin(),data.end());
    }
    return all;
}

/** @brief Otevře obsah jako pásku. @param path Jméno s příponou. @param bytes Obsah. @return Páska, NULL při chybě. */
static std::unique_ptr<Tape> opened(const char *path,tape::Bytes bytes) {
    auto item=std::make_unique<Tape>();
    item->path=path;
    item->diskHash=tape::fingerprint(bytes);
    item->bytes=std::move(bytes);
    std::string error;
    return indexed(std::move(item),error);
}

/** @brief Vykreslí snímek s jedním oknem, ve kterém je panel.
 * @param draw Kreslení panelu. @param key Klávesa stisknutá v tomto snímku. @param shift Držet Shift. */
template <typename F> static void frame(F draw,ImGuiKey key=ImGuiKey_None,bool shift=false) {
    auto &io=ImGui::GetIO();
    io.DeltaTime=1.f/60;
    io.AddKeyEvent(ImGuiMod_Shift,shift);
    if (key!=ImGuiKey_None) io.AddKeyEvent(key,true);
    ImGui::NewFrame();
    ImGui::SetNextWindowPos({0,0});
    ImGui::SetNextWindowSize({1000,600});
    ImGui::Begin("panel",nullptr,ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoDecoration);
    draw();
    ImGui::End();
    ImGui::Render();
    if (key!=ImGuiKey_None) io.AddKeyEvent(key,false);
    io.AddKeyEvent(ImGuiMod_Shift,false);
}

/** @brief Ověří pohyb klávesami, rozšíření výběru, filtr a Enter v seznamu. @return True při shodě. */
static bool list() {
    auto t=opened("list.mzt",tapeOf({"ALFA","BETA","GAMA","DELTA"}));
    CHECK(t && t->doc->count==4);
    t->show(Records);
    const auto draw=[&] { records(*t); };
    for (int i=0;i<3;++i) frame(draw);
    CHECK(t->selected==0 && t->unmarked && t->rows==(Rows{0,1,2,3}));
    frame(draw,ImGuiKey_DownArrow);
    frame(draw);
    CHECK(t->selected==0 && t->chosen(t->selected)==(Rows{0})); // První šipka jen vybere aktivní řádek.
    frame(draw,ImGuiKey_DownArrow);
    frame(draw);
    CHECK(t->selected==1 && t->chosen(t->selected)==(Rows{1}));
    frame(draw,ImGuiKey_DownArrow,true);
    frame(draw);
    CHECK(t->selected==2 && t->chosen(t->selected)==(Rows{1,2}));
    frame(draw,ImGuiKey_End);
    frame(draw);
    CHECK(t->selected==3 && t->chosen(t->selected)==(Rows{3}));
    SDL_strlcpy(t->filter,"eta",sizeof t->filter);
    t->refresh=true; // Nastavuje pole filtru na liště.
    for (int i=0;i<2;++i) frame(draw);
    CHECK(t->rows==(Rows{1}));
    t->filter[0]=0;
    t->refresh=true;
    for (int i=0;i<2;++i) frame(draw);
    CHECK(t->rows.size()==4 && t->panel==Records);
    frame(draw,ImGuiKey_Home);
    frame(draw);
    frame(draw,ImGuiKey_Enter);
    frame(draw);
    CHECK(t->selected==0 && t->panel==Hex);
    return true;
}

/** @brief Ověří hledání duplicit a porovnání dvou pásek včetně skrytí shod. @return True při shodě. */
static bool pairs() {
    std::vector<std::unique_ptr<Tape>> tapes;
    tapes.push_back(opened("left.mzt",tapeOf({"SAME","LEFT","SAME"})));
    tapes.push_back(opened("right.mzt",tapeOf({"SAME","RIGHT"})));
    CHECK(tapes[0] && tapes[1]);
    auto &t=*tapes[0];
    tapes[0]->identity=1;
    tapes[1]->identity=2;
    const auto draw=[&] { comparison(t,tapes); };
    const auto matches=[&](tape::Match kind) {
        return std::count_if(t.visiblePairs.begin(),t.visiblePairs.end(),[&](unsigned i) { return t.pairs[i].match==kind; });
    };
    for (int i=0;i<2;++i) frame(draw);
    CHECK(t.compared==t.version && matches(tape::Match::Exact)==1 && matches(tape::Match::First)==0);
    t.other=2;
    t.compared=0;
    t.differences=false;
    for (int i=0;i<2;++i) frame(draw);
    const auto all=t.visiblePairs.size();
    CHECK(matches(tape::Match::Exact)==1 && t.mismatch==132+1);
    t.differences=true;
    t.compared=0;
    for (int i=0;i<2;++i) frame(draw);
    CHECK(t.visiblePairs.size()+1==all && matches(tape::Match::Exact)==0);
    // Zavřená páska se z porovnání ztratí a panel se vrátí k duplicitám.
    tapes.pop_back();
    for (int i=0;i<2;++i) frame(draw);
    CHECK(t.other==0 && matches(tape::Match::Exact)==1);
    return true;
}

/** @brief Připraví ImGui s písmy programu a spustí kontroly. @return 0 při shodě, jinak 1. */
int main() {
    ImGui::CreateContext();
    auto &io=ImGui::GetIO();
    io.DisplaySize={1000,600};
    io.IniFilename=nullptr;
    io.ConfigMacOSXBehaviors=false;
    ui_fonts_load(io.Fonts,TAPEMZ_TEST_FONTS);
    ui_scale_set_monitor(1);
    ui_scale_set_user_percent(100);
    ui_scale_apply_to_imgui();
    unsigned char *pixels=nullptr;
    int w=0,h=0;
    io.Fonts->GetTexDataAsRGBA32(&pixels,&w,&h);
    const bool ok=list() && pairs();
    ImGui::DestroyContext();
    if (!ok) return 1;
    std::puts("Panels: record list and comparison passed");
    return 0;
}

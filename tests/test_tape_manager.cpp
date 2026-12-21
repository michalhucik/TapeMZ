/**
 * @file test_tape_manager.cpp
 * @brief Okna, fronta souborů a zavírání pásek bez SDL_Init a bez okna, soubory v dočasné složce.
 */
#include "tapemz/tape_manager.hpp"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace fs=std::filesystem;

/** @brief Vyhodnotí podmínku právě jednou a při chybě ukončí funkci s číslem řádku. */
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"Tape manager check failed at %d: %s\n",__LINE__,#x); return false; } } while (0)

/** @brief Zapíše program MZF se čtyřmi bajty. @param file Cíl. @param name Jméno v ASCII do 16 znaků. @return Cesta v UTF-8. */
static std::string program(const fs::path &file,const char *name) {
    std::string data(132,'\0');
    data[0]=1;
    std::memset(&data[1],0x0d,17);
    std::memcpy(&data[1],name,std::strlen(name));
    data[0x12]=4;
    std::ofstream(file,std::ios::binary)<<data;
    return file.u8string();
}

/** @brief Správce se zaznamenanými chybami místo chybových oken. */
struct Rig {
    Preferences prefs; /**< Výchozí předvolby, nic se neukládá. */
    Feedback feedback; /**< Skutečné výsledky operací. */
    std::vector<std::string> failures; /**< Neprázdné důvody v pořadí vzniku. */
    TapeManager manager{prefs,feedback,0}; /**< Zkoušený správce. */
    /** @brief Připojí funkce, které jinak dodá hlavní smyčka. */
    Rig() {
        manager.fail=[this](uint64_t,Operation,const std::string &reason,const std::string &) {
            if (!reason.empty()) failures.push_back(reason);
        };
        manager.session=[](const std::string &,uint64_t,Tape *) { return std::string("no session"); };
    }
};

/** @brief Ověří čísla oken a volbu cíle. @param dir Složka vzorků. @return True při shodě. */
static bool windows(const fs::path &dir) {
    Rig rig;
    auto &m=rig.manager;
    rig.prefs.newWindow=true;
    CHECK(m.destination(0)==0 && m.destination(77)==0);
    m.open(program(dir/"one.mzf","ONE"),0);
    m.pump(true);
    CHECK(rig.failures.empty() && m.state.tapes.size()==1 && m.indexFor(0)==0 && m.indexFor(5)==1);
    // Obsazené hlavní okno dostane novou pásku do vedlejšího, číslo okna je nejnižší volné.
    const auto a=m.destination(0),b=m.newPane();
    CHECK(a==1 && b==2 && m.state.slots.at(a)==1 && m.state.slots.at(b)==2 && m.state.focus==b && m.state.raise==b);
    m.retirePane(a);
    const auto c=m.newPane();
    CHECK(c==3 && m.state.slots.at(c)==1 && !m.state.panes.count(a));
    m.retirePane(c);
    CHECK(m.state.focus==0 && m.state.raise==UINT64_MAX && m.state.panes.size()==2);
    // Křížek se zapamatuje, jen dokud se rozhoduje o jiné pásce, a provede se jednou.
    CHECK(m.closeDue(b,true,false) && !m.closeDue(b,false,false));
    CHECK(!m.closeDue(b,true,true) && !m.closeDue(b,false,true) && m.closeDue(b,false,false) && !m.closeDue(b,false,false));
    const auto gone=m.newPane();
    CHECK(!m.closeDue(gone,true,true));
    m.retirePane(gone);
    CHECK(m.state.leaving.empty());
    rig.prefs.newWindow=false;
    CHECK(m.destination(0)==0 && m.destination(b)==b && m.destination(UINT64_MAX)==5);
    return true;
}

/** @brief Ověří frontu, už otevřený soubor a chybu čtení. @param dir Složka vzorků. @return True při shodě. */
static bool queue(const fs::path &dir) {
    Rig rig;
    auto &m=rig.manager;
    rig.prefs.newWindow=false;
    const auto one=program(dir/"one.mzf","ONE"),two=program(dir/"two.mzf","TWO");
    m.open(one,99);
    CHECK(m.state.requests.empty());
    for (const auto &path:{one,two,one}) m.open(path,0);
    m.pump(true);
    CHECK(rig.failures.empty() && m.state.requests.empty() && m.state.tapes.size()==2 && m.state.active==0);
    CHECK(m.state.primary==m.state.tapes[0]->identity && m.indexFor(0)==0);
    m.open((dir/"missing.mzf").u8string(),0);
    m.pump(true);
    CHECK(rig.failures.size()==1 && m.state.tapes.size()==2);
    m.open((dir/"rec.tmzsession").u8string(),0);
    m.pump(true);
    CHECK(rig.failures.size()==2 && rig.failures.back()=="no session");
    // Nezodpovězený dotaz frontu pozastaví.
    bool wait=true;
    m.held=[&] { return wait; };
    m.open(program(dir/"three.mzf","THREE"),0);
    m.pump(true);
    CHECK(m.state.requests.size()==1 && m.state.tapes.size()==2);
    wait=false;
    m.pump(true);
    CHECK(m.state.requests.empty() && m.state.tapes.size()==3 && m.state.active==2);
    return true;
}

/** @brief Ověří cíl a zvednutí okna u požadavků zvenku. @param dir Složka vzorků. @return True při shodě. */
static bool received(const fs::path &dir) {
    Rig rig;
    auto &m=rig.manager;
    rig.prefs.newWindow=false;
    // Prázdné okno s fokusem se zvedne, i když fokus už má: program mohl být pod jiným programem.
    m.receive(program(dir/"one.mzf","ONE"));
    CHECK(m.state.raise==0 && m.state.focus==0 && m.state.requests.size()==1 && m.state.requests[0].host==0);
    m.state.raise=UINT64_MAX;
    m.pump(true);
    CHECK(rig.failures.empty() && m.state.tapes.size()==1 && m.indexFor(0)==0);
    // Obsazené okno s fokusem: soubor jde do prvního prázdného okna a to se zvedne.
    const auto side=m.newPane();
    m.state.focus=0;
    m.state.raise=UINT64_MAX;
    m.receive(program(dir/"two.mzf","TWO"));
    CHECK(m.state.raise==side && m.state.focus==side && m.state.requests.back().host==side);
    m.pump(true);
    CHECK(rig.failures.empty() && m.state.tapes.size()==2 && m.indexFor(side)==1);
    // Bez prázdného okna vznikne nové až po přečtení, po chybě čtení žádné nezůstane.
    const auto panes=m.state.panes.size();
    m.state.raise=UINT64_MAX;
    m.receive((dir/"missing.mzf").u8string());
    CHECK(m.state.raise==UINT64_MAX && m.state.panes.size()==panes);
    m.pump(true);
    CHECK(rig.failures.size()==1 && m.state.panes.size()==panes);
    m.receive(program(dir/"three.mzf","THREE"));
    m.pump(true);
    CHECK(m.state.panes.size()==panes+1 && m.state.raise==m.state.focus && m.indexFor(m.state.focus)==2);
    // Bez cesty: nové prázdné okno, pak už existující prázdné okno.
    m.receive("");
    const auto empty=m.state.focus;
    CHECK(m.state.panes.size()==panes+2 && m.state.raise==empty && m.indexFor(empty)==m.state.tapes.size());
    m.state.focus=0;
    m.state.raise=UINT64_MAX;
    m.receive("");
    CHECK(m.state.panes.size()==panes+2 && m.state.raise==empty && m.state.focus==empty);
    // Relace patří oknu s fokusem, i když je obsazené.
    m.state.focus=0;
    m.receive((dir/"rec.tmzsession").u8string());
    CHECK(m.state.raise==0 && m.state.requests.back().host==0);
    m.pump(true);
    CHECK(rig.failures.size()==2 && rig.failures.back()=="no session");
    return true;
}

/** @brief Ověří zavření okna během čtení a posun aktivní pásky. @param dir Složka vzorků. @return True při shodě. */
static bool closing(const fs::path &dir) {
    Rig rig;
    auto &m=rig.manager;
    const auto side=m.newPane();
    m.open(program(dir/"one.mzf","ONE"),side);
    m.open(program(dir/"two.mzf","TWO"),side);
    m.open(program(dir/"three.mzf","THREE"),0);
    m.pump(false);
    CHECK(m.state.readerHost==side && m.reader.busy() && m.state.requests.size()==2);
    m.retirePane(side);
    CHECK(m.reader.cancel && m.state.requests.size()==1);
    m.pump(true);
    CHECK(rig.failures.empty() && m.state.tapes.size()==1 && m.state.tapes[0]->host==0);
    m.create({'T','a','p','e','M','Z','!',0x1a,1,1},".tmz");
    CHECK(m.state.tapes.size()==2 && m.state.active==1 && m.state.tapes[1]->unsaved() && m.state.tapes[1]->panel==Edit);
    m.close(0);
    CHECK(m.state.tapes.size()==1 && m.state.active==0 && m.state.tapes[0]->doc->format==TAPE_TMZ);
    m.close(0);
    CHECK(m.state.tapes.empty() && m.state.active==0 && m.indexFor(0)==0);
    return true;
}

/** @brief Spustí kontroly ve vlastní dočasné složce a uklidí ji. @return 0 při shodě, jinak 1. */
int main() {
    const auto dir=fs::temp_directory_path()/("tapemz-manager-"+std::to_string(SDL_GetPerformanceCounter()));
    fs::create_directory(dir);
    const bool ok=windows(dir) && queue(dir) && received(dir) && closing(dir);
    std::error_code ignored;
    fs::remove_all(dir,ignored);
    if (!ok) return 1;
    std::puts("Tape manager: windows, queue, received and closing passed");
    return 0;
}

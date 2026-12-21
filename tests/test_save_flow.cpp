/**
 * @file test_save_flow.cpp
 * @brief Zápis pásky, cizí změna na disku a ukončení s neuloženými páskami bez okna, soubory v dočasné složce.
 */
#include "tapemz/browser.hpp"
#include "tapemz/save_flow.hpp"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>

namespace fs=std::filesystem;
using Leave=SaveFlow::Leave;

/** @brief Vyhodnotí podmínku právě jednou a při chybě ukončí funkci s číslem řádku. */
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"Save flow check failed at %d: %s\n",__LINE__,#x); return false; } } while (0)

/** @brief Sestaví program MZF se čtyřmi bajty. @param name Jméno v ASCII do 16 znaků. @return 132 bajtů. */
static tape::Bytes program(const char *name) {
    tape::Bytes data(132,0);
    data[0]=1;
    std::memset(&data[1],0x0d,17);
    std::memcpy(&data[1],name,std::strlen(name));
    data[0x12]=4;
    return data;
}

/** @brief Zapíše soubor najednou. @param file Cíl. @param data Obsah. */
static void put(const fs::path &file,const tape::Bytes &data) {
    std::ofstream(file,std::ios::binary).write(reinterpret_cast<const char*>(data.data()),std::streamsize(data.size()));
}

/** @brief Přečte celý soubor. @param file Cesta. @return Obsah, u chybějícího souboru prázdný. */
static tape::Bytes get(const fs::path &file) {
    std::ifstream in(file,std::ios::binary);
    return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}

/** @brief Pásky se správcem a zápisem, chyby se jen zaznamenají. */
struct Rig {
    Preferences prefs; /**< Výchozí předvolby. */
    Feedback feedback; /**< Skutečné výsledky operací. */
    std::vector<std::string> failures; /**< Neprázdné důvody. */
    bool exiting=false; /**< Příznak ukončování. */
    TapeManager manager{prefs,feedback,0}; /**< Okna a pásky. */
    SaveFlow flow{manager,exiting}; /**< Zkoušený zápis. */
    /** @brief Připojí funkce hlavní smyčky. */
    Rig() {
        prefs.newWindow=false;
        manager.fail=[this](uint64_t,Operation,const std::string &reason,const std::string &) {
            if (!reason.empty()) failures.push_back(reason);
        };
        manager.session=[](const std::string &,uint64_t,Tape *) { return std::string(); };
    }
    /** @brief Otevře soubor a přejmenuje v něm program, aby byl neuložený. @param file Zdroj. @param name Nové jméno.
     * @return Páska, NULL při chybě. */
    Tape *changed(const fs::path &file,const char *name) {
        manager.open(file.u8string(),0);
        manager.pump(true);
        if (manager.state.tapes.empty()) return nullptr;
        auto &t=*manager.state.tapes.back();
        return t.edit(tape::Action::Replace,program(name)) && t.dirty() ? &t : nullptr;
    }
    /** @brief Odpoví na výběr jména místo uživatele a uvolní prohlížeč, který se v testu nekreslí.
     * @param file Cesta, prázdná znamená zrušení. */
    void choose(const fs::path &file) {
        const auto name=file.u8string();
        const char *files[]={name.empty() ? nullptr : name.c_str(),nullptr};
        pathChosen(nullptr,files,-1);
        drawBrowser(prefs,true);
    }
    /** @brief Převezme cestu, zapíše ji a počká na konec. @return True, když zápis proběhl do převzetí výsledku. */
    bool settle() {
        auto picked=flow.take();
        if (picked.path.empty() || picked.output.empty()) return false;
        flow.write(std::move(picked));
        for (int i=0;flow.writer.busy() && i<2000;++i) {
            flow.finish();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return !flow.writer.busy();
    }
};

/** @brief Ověří uložení do původního souboru a odmítnutí cizí změny. @param dir Složka vzorků. @return True při shodě. */
static bool original(const fs::path &dir) {
    Rig rig;
    const auto file=dir/"one.mzf";
    put(file,program("ONE"));
    auto t=rig.changed(file,"TWO");
    CHECK(t && saveOriginal(*t) && savingOwner()==0 && rig.settle());
    CHECK(rig.failures.empty() && !t->dirty() && get(file)==program("TWO") && t->diskHash==tape::fingerprint(program("TWO")));
    CHECK(!saveOriginal(*t) && rig.flow.take().path.empty());

    // Soubor mezitím změnil jiný program. Ukončení se zastaví a páska dostane dotaz místo chyby.
    CHECK(t->edit(tape::Action::Replace,program("MINE")));
    put(file,program("OTHER"));
    rig.exiting=true;
    CHECK(saveOriginal(*t,true) && rig.settle());
    CHECK(rig.failures.empty() && !rig.exiting && t->dirty() && get(file)==program("OTHER"));
    CHECK(t->changedOnDisk.ask && t->changedOnDisk.close && t->changedOnDisk.exit);
    // Po souhlasu se přepíše a páska se zavře.
    CHECK(saveOriginal(*t,true,true) && rig.settle());
    CHECK(rig.failures.empty() && rig.manager.state.tapes.empty() && get(file)==program("MINE"));
    return true;
}

/** @brief Ověří kroky ukončení se dvěma známými soubory a novou páskou. @param dir Složka vzorků. @return True při shodě. */
static bool leaving(const fs::path &dir) {
    Rig rig;
    CHECK(rig.flow.leave(nullptr)==Leave::Quit);
    const auto a=dir/"a.mzf",b=dir/"b.mzf",fresh=dir/"new.mzf";
    put(a,program("A"));
    put(b,program("B"));
    CHECK(rig.changed(a,"A2") && rig.changed(b,"B2"));
    rig.exiting=true;
    CHECK(rig.flow.leave(nullptr)==Leave::Ask && rig.exiting);
    rig.flow.exit.all=true;
    CHECK(rig.flow.leave(nullptr)==Leave::Wait && rig.settle() && get(a)==program("A2") && get(b)==program("B"));
    CHECK(rig.flow.leave(nullptr)==Leave::Wait && rig.settle() && get(b)==program("B2"));
    CHECK(rig.flow.leave(nullptr)==Leave::Quit && rig.exiting && rig.failures.empty());

    // Nová páska nemá soubor, zeptá se na jméno. Přípona cíle je podle formátu.
    rig.manager.create(program("NEW"),".mzf");
    CHECK(rig.flow.leave(nullptr)==Leave::Wait && savingOwner()==rig.manager.state.tapes.back()->identity);
    rig.choose(fresh);
    CHECK(rig.settle() && get(fresh)==program("NEW") && rig.manager.state.tapes.back()->path==fresh.u8string());
    CHECK(rig.flow.leave(nullptr)==Leave::Quit);

    // Zrušený výběr jména zruší celé ukončení a páska zůstane neuložená.
    rig.manager.create(program("LAST"),".mzf");
    CHECK(rig.flow.leave(nullptr)==Leave::Wait);
    rig.choose({});
    const auto picked=rig.flow.take();
    CHECK(picked.path.empty() && !picked.busy && rig.exiting);
    CHECK(rig.flow.leave(nullptr)==Leave::Wait && !rig.exiting && rig.manager.state.tapes.back()->dirty());
    return true;
}

/** @brief Ověří ukončení, které zastavil cizí zápis, a pokračování po Save As. @param dir Složka vzorků.
 * @return True při shodě. */
static bool resumed(const fs::path &dir) {
    Rig rig;
    const auto a=dir/"ra.mzf",b=dir/"rb.mzf",other=dir/"ra-other.mzf";
    put(a,program("A"));
    put(b,program("B"));
    auto first=rig.changed(a,"A2");
    CHECK(first && rig.changed(b,"B2"));
    put(a,program("FOREIGN"));
    rig.exiting=true;
    rig.flow.exit.all=true;
    CHECK(rig.flow.leave(nullptr)==Leave::Wait && rig.settle());
    CHECK(!rig.exiting && first->changedOnDisk.exit && first->dirty() && get(a)==program("FOREIGN"));
    // Save As v dotazu: po uložení jinam ukončení uloží i druhou pásku a skončí.
    save_revision(nullptr,*first,first->changedOnDisk.close);
    rig.flow.resumeExit(*first);
    rig.choose(other);
    CHECK(rig.settle() && rig.exiting && get(other)==program("A2") && get(a)==program("FOREIGN") && !first->dirty());
    CHECK(rig.flow.leave(nullptr)==Leave::Wait && rig.settle() && get(b)==program("B2"));
    CHECK(rig.flow.leave(nullptr)==Leave::Quit && rig.exiting && rig.failures.empty());
    // Zrušený výběr jména po Save As ukončení zruší a páska zůstane neuložená.
    CHECK(first->edit(tape::Action::Replace,program("A3")));
    rig.flow.resumeExit(*first);
    save_revision(nullptr,*first);
    rig.choose({});
    CHECK(rig.flow.take().path.empty() && rig.flow.leave(nullptr)==Leave::Wait && !rig.exiting && first->dirty());
    return true;
}

/** @brief Ověří Save As na vlastní soubor, který mezitím zmizel. @param dir Složka vzorků. @return True při shodě. */
static bool vanished(const fs::path &dir) {
    Rig rig;
    const auto file=dir/"gone.mzf";
    put(file,program("GONE"));
    auto t=rig.changed(file,"BACK");
    CHECK(t);
    fs::remove(file);
    // Uložení na původní místo chybějící soubor nevytvoří a radí Save As.
    CHECK(saveOriginal(*t) && rig.settle() && rig.failures.size()==1 && !fs::exists(file) && t->dirty());
    // Save As pod stejným jménem soubor založí.
    save_revision(nullptr,*t);
    rig.choose(file);
    CHECK(rig.settle());
    CHECK(rig.failures.size()==1 && get(file)==program("BACK") && !t->dirty());
    return true;
}

/** @brief Ověří, že změněný náhled exportu se nezapíše. @param dir Složka vzorků. @return True při shodě. */
static bool preview(const fs::path &dir) {
    Rig rig;
    put(dir/"p.mzf",program("P"));
    auto t=rig.changed(dir/"p.mzf","P2");
    CHECK(t);
    t->tools.result.data={1,2,3};
    save_as(nullptr,"p.wav",t->tools.result.data,nullptr,false,t);
    rig.choose(dir/"p.wav");
    CHECK(rig.settle() && rig.failures.empty() && get(dir/"p.wav")==(tape::Bytes{1,2,3}) && t->tools.result.data.empty());
    t->tools.result.data={4,5,6};
    save_as(nullptr,"q.wav",t->tools.result.data,nullptr,false,t);
    rig.choose(dir/"q.wav");
    ++t->tools.generation;
    CHECK(rig.flow.take().path.empty() && rig.failures.size()==1 && !fs::exists(dir/"q.wav") && t->tools.result.data.size()==3);
    return true;
}

/** @brief Spustí kontroly ve vlastní dočasné složce a uklidí ji. @return 0 při shodě, jinak 1. */
int main() {
    const auto dir=fs::temp_directory_path()/("tapemz-save-"+std::to_string(SDL_GetPerformanceCounter()));
    fs::create_directory(dir);
    const bool ok=original(dir) && leaving(dir) && resumed(dir) && vanished(dir) && preview(dir);
    std::error_code ignored;
    fs::remove_all(dir,ignored);
    if (!ok) return 1;
    std::puts("Save flow: original file, outside change, exit, resumed exit, vanished file and export preview passed");
    return 0;
}

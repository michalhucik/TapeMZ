/**
 * @file preferences.cpp
 * @brief Čtení a zápis soukromého nastavení TapeMZ! mimo adresář pásek.
 */
#include "preferences.hpp"
#include "export.hpp"
#include "libs/tape_ops/session.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#ifdef _WIN32
#ifndef NOMINMAX
/** @brief Zamezí kolizi maker Windows s funkcemi standardní knihovny. */
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif
namespace fs=std::filesystem;

bool WindowRect::valid() const {
    return x>=-1000000 && x<=1000000 && y>=-1000000 && y<=1000000 &&
           w>=640 && w<=32768 && h>=440 && h<=32768;
}

bool WindowRect::operator==(const WindowRect &other) const {
    return x==other.x && y==other.y && w==other.w && h==other.h;
}

WindowRect WindowRect::fit(const std::vector<WindowRect> &screens) const {
    if (screens.empty()) return *this;
    auto best=&screens.front();
    int64_t overlap=0;
    for (auto &area:screens) {
        int64_t width=std::max(0,std::min(x+w,area.x+area.w)-std::max(x,area.x));
        int height=std::max(0,std::min(y+h,area.y+area.h)-std::max(y,area.y));
        if (width*height>overlap) {
            overlap=width*height;
            best=&area;
        }
    }
    int width=std::min(w,best->w),height=std::min(h,best->h);
    return {overlap ? std::clamp(x,best->x,best->x+best->w-width) : best->x+(best->w-width)/2,
            overlap ? std::clamp(y,best->y,best->y+best->h-height) : best->y+(best->h-height)/2,
            width,height};
}

WindowRect WindowRect::dialog(WindowRect area,int width,int height) const noexcept {
    width=std::min(width,area.w);
    height=std::min(height,area.h);
    return {std::clamp(x+(w-width)/2,area.x,area.x+area.w-width),
            std::clamp(y+(h-height)/2,area.y,area.y+area.h-height),width,height};
}

WindowRect WindowRect::recover(const std::vector<WindowRect> &screens) const {
    for (const auto &screen:screens) {
        const int visible=std::min(x+w,screen.x+screen.w)-std::max(x,screen.x);
        if (visible>=160 && y>=screen.y && y+32<=screen.y+screen.h) return *this;
    }
    return fit(screens);
}

std::vector<WindowRect> WindowRect::arrange(size_t count,bool reset) const {
    std::vector<WindowRect> result;
    if (!count) return result;
    result.reserve(count);
    constexpr int gap=8;
    // Hlavní okno zabírá první buňku a má minimum 800 x 560, ostatní 640 x 440.
    const int columns=std::min<size_t>(count,w<800 ? 0 : 1+(w-800)/(640+gap));
    const int rows=h<560 ? 0 : 1+(h-560)/(440+gap);
    if (!reset && columns && count<=size_t(columns)*rows) {
        const int lines=int((count+columns-1)/columns);
        const int firstHeight=std::max(560,(h+gap)/lines-gap);
        const int otherHeight=lines==1 ? 0 : (h-firstHeight)/(lines-1)-gap;
        for (size_t i=0;i<count;++i) {
            const int row=int(i)/columns,col=int(i)%columns;
            const int cells=std::min(columns,int(count)-row*columns);
            const int firstWidth=std::max(row ? 640 : 800,(w+gap)/cells-gap);
            const int otherWidth=cells==1 ? 0 : (w-firstWidth)/(cells-1)-gap;
            const int left=col ? firstWidth+gap+(col-1)*(otherWidth+gap) : 0;
            const int top=row ? firstHeight+gap+(row-1)*(otherHeight+gap) : 0;
            result.push_back({x+left,y+top,col ? otherWidth : firstWidth,row ? otherHeight : firstHeight});
        }
    } else {
        const int steps=std::min<size_t>(count-1,8);
        const int offset=std::max(0,std::min({32,(w-800)/std::max(steps,1),(h-560)/std::max(steps,1)}));
        const int width=std::min(w-steps*offset,1280);
        const int height=std::min(h-steps*offset,800);
        const int left=x+(reset ? (w-width-steps*offset)/2 : 0);
        const int top=y+(reset ? (h-height-steps*offset)/2 : 0);
        for (size_t i=0;i<count;++i) {
            int shift=int(i%(steps+1))*offset;
            result.push_back({left+shift,top+shift,width,height});
        }
    }
    return result;
}

std::string Preferences::absolutePath(const std::string &path) {
    try {
        auto absolute=fs::absolute(fs::u8path(path));
        for (const auto &part : absolute)
            if (part=="..") return absolute.u8string();
        return absolute.lexically_normal().u8string();
    } catch (const fs::filesystem_error &) { return path; }
}

/** @brief Zjistí, zda cesta vede na existující složku.
 * @param path Cesta v UTF-8, prázdná znamená ne. @return True pro složku. Chybu souborového systému bere jako ne. */
static bool isFolder(const std::string &path) {
    std::error_code ec;
    return !path.empty() && fs::is_directory(fs::u8path(path),ec);
}

/** @brief Absolutní tvar složky bez koncového oddělovače, kořen disku zůstává celý.
 * @param path Cesta v UTF-8. @return Výsledek absolutePath() bez koncového oddělovače. */
static std::string folderPath(const std::string &path) {
    auto absolute=fs::u8path(Preferences::absolutePath(path));
    if (!absolute.has_filename() && absolute.has_relative_path()) absolute=absolute.parent_path();
    return absolute.u8string();
}

std::string Preferences::dialogFolder(bool output,const std::string &requested,const std::string &fallback) const {
    for (const auto *dir:{&requested,output ? &saveDir : &openDir,&openDir})
        if (isFolder(*dir)) return *dir;
    return fallback;
}

std::string Preferences::fallbackFolder(const std::string &current,const std::string &documents,const std::string &home) {
    if (isFolder(current)) {
        const auto path=folderPath(current);
        if (fs::u8path(path).has_relative_path()) return path;
    }
    for (const auto *dir:{&documents,&home})
        if (isFolder(*dir)) return folderPath(*dir);
    return folderPath(current.empty() ? "." : current);
}

/** @brief Zkrátí položku historie při zachování rozlišitelnosti shodných jmen.
 * @param recent Vypůjčené absolutní cesty v UTF-8 bez duplicit.
 * @param index Pozice od začátku seznamu.
 * @return Samostatný popisek nebo prázdný text mimo rozsah. Nemění cesty ani nečte disk. */
static std::string pathLabel(const std::vector<std::string> &recent,size_t index) {
    if (index>=recent.size()) return {};
    auto file=fs::u8path(recent[index]);
    auto name=file.filename().u8string();
    if (name.empty()) return file.u8string();
    auto parent=file.parent_path().generic_u8string();
    size_t start=parent.size();
    bool duplicate=false;
    for (size_t i=0;i<recent.size();++i) {
        if (i==index) continue;
        auto other=fs::u8path(recent[i]);
        if (other.filename()!=file.filename()) continue;
        duplicate=true;
        const auto dir=other.parent_path().generic_u8string();
        auto mismatch=std::mismatch(parent.rbegin(),parent.rend(),dir.rbegin(),dir.rend());
        size_t common=mismatch.first-parent.rbegin();
        if (common==parent.size()) { start=0; break; }
        // Zahrneme celou první odlišnou složku, aby se nerozdělil znak UTF-8.
        auto end=parent.size()-common-1;
        if (parent[end]=='/' && end) --end;
        auto sep=parent.rfind('/',end);
        start=std::min(start,sep==std::string::npos ? size_t(0) : sep+1);
    }
    if (!duplicate) return name;
    if (start==parent.size() || parent.back()=='/') start=0;
    return name+"  ("+parent.substr(start)+")";
}

std::string Preferences::recentLabel(size_t index) const {
    return pathLabel(recent,index);
}

std::string Preferences::folderLabel(size_t index) const {
    return pathLabel(folders,index);
}

bool Preferences::samePath(const std::string &a,const std::string &b) {
    if (a==b) return true;
#ifdef _WIN32
    try {
        auto left=fs::u8path(a),right=fs::u8path(b);
        return CompareStringOrdinal(left.make_preferred().c_str(),-1,
                                    right.make_preferred().c_str(),-1,TRUE)==CSTR_EQUAL;
    } catch (const fs::filesystem_error &) {}
#endif
    return false;
}

void Preferences::rememberFolder(const std::string &path) {
    if (!tape::singleLine(path,32768)) return;
    try {
        auto folder=fs::u8path(path);
        if (!folder.is_absolute()) return;
        folder.make_preferred();
        while (!folder.has_filename() && folder!=folder.root_path()) folder=folder.parent_path();
        auto value=folder.u8string();
        auto same=[&](const std::string &old) { return samePath(old,value); };
        folders.erase(std::remove_if(folders.begin(),folders.end(),same),folders.end());
        folders.insert(folders.begin(),std::move(value));
        if (folders.size()>10) folders.resize(10);
    } catch (const fs::filesystem_error &) {}
}

void Preferences::remember(const std::string &path) {
    rememberLocated(path,{});
}

void Preferences::rememberLocated(const std::string &path,const std::string &previous) {
    if (!tape::singleLine(path,32768)) return;
    try {
        auto absolute=absolutePath(path);
        if (!fs::u8path(absolute).is_absolute()) return;
        if (!tape::singleLine(absolute,32768)) return;
        // Vstup může být odkazem přímo do seznamu, před přesuny potřebujeme vlastní kopii.
        const auto old=previous;
        recent.erase(std::remove_if(recent.begin(),recent.end(),[&](const std::string &file) {
            return samePath(file,absolute) || (!old.empty() && samePath(file,old));
        }),recent.end());
        recent.insert(recent.begin(),absolute);
        if (recent.size()>10) recent.resize(10);
    } catch (const fs::filesystem_error &) {}
}

int Preferences::languageIndex() const {
    int index=0;
    for (auto code : languages) {
        if (language==code) return index;
        ++index;
    }
    return -1;
}

namespace {
/** @brief Největší velikost profilu v bajtech při čtení i zápisu. */
constexpr std::streamoff profileMax=1024*1024;
/** @brief Nejvyšší počet záložek v profilu. */
constexpr size_t bookmarkMax=128;

/** @brief Převede celý text na číslo v daných mezích.
 * @param text Desítkový zápis bez mezer. @param low Nejmenší hodnota. @param high Největší hodnota.
 * @param value Převezme číslo, při neúspěchu zůstane beze změny.
 * @return True jen pro úplný a přípustný zápis. */
bool number(const std::string &text,int low,int high,int &value) {
    int parsed=0;
    const auto end=text.data()+text.size();
    const auto result=std::from_chars(text.data(),end,parsed);
    if (result.ec!=std::errc{} || result.ptr!=end || parsed<low || parsed>high) return false;
    value=parsed;
    return true;
}

/** @brief Ověří uloženou cestu bez přístupu na disk.
 * @param path Text v UTF-8. @return True pro absolutní cestu bez řídicích znaků. */
bool storedPath(const std::string &path) {
    return tape::singleLine(path,32768) && fs::u8path(path).is_absolute();
}

/** @brief Použije jeden řádek profilu. Chybná hodnota nechá v next dosavadní, tedy výchozí stav.
 * @param next Doplňované předvolby. @param key Text před rovnítkem. @param value Text za rovnítkem.
 * @return True pro známý klíč i s chybnou hodnotou, false pro neznámý. */
bool applyLine(Preferences &next,const std::string &key,const std::string &value) {
    const struct { const char *key; int &value; int low,high; } numbers[]={
        {"width",next.width,800,32768},
        {"height",next.height,560,32768},
        {"zoom",next.zoom,Preferences::zoomMin,Preferences::zoomMax},
        {"name_style",next.style,0,3},
        {"places_width",next.placesWidth,80,1200},
        {"places_open",next.placesOpen,0,15},
        {"audio_out_level",next.audio.outLevel,0,100},
    };
    for (auto &item:numbers) if (key==item.key) { number(value,item.low,item.high,item.value); return true; }
    const struct { const char *key; bool &value; } flags[]={
        {"maximized",next.maximized},
        {"inspector",next.inspector},
        {"japanese_names",next.japanese},
        {"new_window",next.newWindow},
        {"remember_recent",next.persist},
        {"audio_out_invert",next.audio.outInvert},
        {"audio_in_invert",next.audio.inInvert},
    };
    for (auto &item:flags) if (key==item.key) {
        if (value=="0" || value=="1") item.value=value=="1";
        return true;
    }
    const struct { const char *key; audio::Endpoint &value; } devices[]={
        {"audio_out",next.audio.out},
        {"audio_in",next.audio.in},
        {"audio_listen",next.audio.listen},
    };
    for (auto &item:devices) if (key==item.key) { audio::decode(value,item.value); return true; }
    if (key=="language") {
        for (auto code:Preferences::languages) if (value==code) next.language=value;
        return true;
    }
    if (key=="open_folder" || key=="save_folder") {
        if (storedPath(value)) (key=="open_folder" ? next.openDir : next.saveDir)=value;
        return true;
    }
    if (key=="recent") {
        auto same=[&](const std::string &old) { return Preferences::samePath(old,value); };
        if (next.recent.size()<10 && storedPath(value) && std::none_of(next.recent.begin(),next.recent.end(),same))
            next.recent.push_back(value);
        return true;
    }
    if (key=="recent_folder") {
        if (next.folders.size()<10 && storedPath(value)) next.folders.push_back(value);
        return true;
    }
    if (key=="bookmark") {
        const auto tab=value.find('\t');
        if (tab==std::string::npos || next.bookmarks.size()>=bookmarkMax) return true;
        auto name=value.substr(0,tab),folder=value.substr(tab+1);
        if (tape::singleLine(name,1024) && storedPath(folder)) next.bookmarks.emplace_back(std::move(name),std::move(folder));
        return true;
    }
    int slot=0;
    if (key.rfind("window.",0)==0) {
        WindowRect rect{};
        std::istringstream s(value);
        s.imbue(std::locale::classic());
        if (number(key.substr(7),0,32,slot) && s>>rect.x>>rect.y>>rect.w>>rect.h && (s>>std::ws).eof() && rect.valid())
            next.layout[slot]=rect;
        return true;
    }
    if (key.rfind("inspector_width.",0)==0) {
        int width=0;
        if (number(key.substr(16),0,95,slot) && number(value,180,640,width)) next.inspectorWidths[slot]=width;
        return true;
    }
    return false;
}
}

Preferences::Load Preferences::load(const std::string &path) {
    try {
        if (path.empty()) return Load::Failed;
        auto file=fs::u8path(path);
        if (!fs::exists(file)) return Load::Ready;
        if (!fs::is_regular_file(file)) return Load::Failed;
        std::ifstream in(file,std::ios::binary|std::ios::ate);
        const auto n=(std::streamoff)in.tellg();
        if (!in || n<0) return Load::Failed;
        if (n>profileMax) return Load::Damaged;
        std::string data((size_t)n,0);
        in.seekg(0);
        if (n && !in.read(data.data(),n)) return Load::Failed;
        Preferences next;
        bool known=false;
        std::istringstream s(data);
        for (std::string line;std::getline(s,line);) {
            if (!line.empty() && line.back()=='\r') line.pop_back();
            const auto split=line.find('=');
            if (split!=std::string::npos && applyLine(next,line.substr(0,split),line.substr(split+1))) known=true;
        }
        // Prázdný soubor, nuly po výpadku napájení nebo cizí obsah neobsahují jediný náš klíč.
        if (!known) return Load::Damaged;
        std::vector<std::string> folders;
        folders.swap(next.folders);
        for (auto it=folders.rbegin();it!=folders.rend();++it) next.rememberFolder(*it);
        if (!next.persist) {
            next.recent.clear();
            next.folders.clear();
            next.openDir.clear();
            next.saveDir.clear();
        }
        *this=std::move(next);
        return Load::Ready;
    } catch (const std::exception &) { return Load::Failed; }
}

bool Preferences::write(const std::string &path) const {
    if (path.empty() || zoom<zoomMin || zoom>zoomMax || languageIndex()<0 || style<0 || style>3 ||
        bookmarks.size()>bookmarkMax || audio.outLevel<0 || audio.outLevel>100) return false;
    try {
        std::ostringstream s;
        s.imbue(std::locale::classic());
        s<<"# TapeMZ! settings\n"
         <<"language="<<language<<"\nzoom="<<zoom
         <<"\nwidth="<<width<<"\nheight="<<height<<"\nmaximized="<<maximized
         <<"\ninspector="<<inspector<<"\nname_style="<<style<<"\njapanese_names="<<japanese
         <<"\nnew_window="<<newWindow<<"\nplaces_width="<<placesWidth<<"\nplaces_open="<<placesOpen
         <<"\nremember_recent="<<persist
         <<"\naudio_out="<<audio::encode(audio.out)<<"\naudio_out_level="<<audio.outLevel
         <<"\naudio_out_invert="<<audio.outInvert<<"\naudio_in="<<audio::encode(audio.in)
         <<"\naudio_in_invert="<<audio.inInvert<<"\naudio_listen="<<audio::encode(audio.listen)<<'\n';
        for (auto &[slot,rect]:layout) {
            if (slot>32 || !rect.valid()) return false;
            s<<"window."<<slot<<'='<<rect.x<<' '<<rect.y<<' '<<rect.w<<' '<<rect.h<<'\n';
        }
        for (auto [key,value]:inspectorWidths) {
            if (key>=96 || value<180 || value>640) return false;
            s<<"inspector_width."<<key<<'='<<value<<'\n';
        }
        for (auto &[name,folder]:bookmarks) {
            if (!tape::singleLine(name,1024) || !storedPath(folder)) return false;
            s<<"bookmark="<<name<<'\t'<<folder<<'\n';
        }
        if (persist) {
            auto add=[&](const char *key,const std::string &value) {
                if (storedPath(value)) s<<key<<'='<<value<<'\n';
            };
            add("open_folder",openDir);
            add("save_folder",saveDir);
            for (auto &file:recent) add("recent",file);
            for (auto &folder:folders) add("recent_folder",folder);
        }
        auto text=s.str();
        if ((std::streamoff)text.size()>profileMax) return false;
        auto tmp=path+"."+std::to_string(SDL_GetPerformanceCounter())+".new";
        if (!s || !save_new_file(tmp,tape::Bytes(text.begin(),text.end()))) return false;
        if (SDL_RenamePath(tmp.c_str(),path.c_str())) return true;
        SDL_RemovePath(tmp.c_str());
        return false;
    } catch (const std::exception &) { return false; }
}

namespace {
/** @brief Záložky v pořadí z prohlížeče, možné jsou i různé názvy pro tutéž cestu. */
using Bookmarks=std::vector<std::pair<std::string,std::string>>;

/**
 * @brief Přenese na diskový seznam pouze změny místních záložek od poslední výměny.
 * @param disk Vlastní pracovní kopie ze souboru, nahradí se sloučeným seznamem.
 * @param base Původní záložky instance, vypůjčené po dobu volání.
 * @param live Místní stav po uzavření dialogu, vypůjčený po dobu volání.
 * @pre Vstupy se nepřekrývají, volající drží zámek profilu.
 * @post Cizí změny jiných cest zůstanou v jejich pořadí. Při kolizi úprav
 * dřívější cesty rozhodne místní seznam názvů, nové různé názvy se sloučí.
 * Případné překročení limitu 128 položek odmítne zápis bez zkrácení seznamu.
 * @throws std::bad_alloc Při nedostatku paměti. Funkce sama nezapisuje na disk.
 */
void mergeBookmarks(Bookmarks &disk,const Bookmarks &base,const Bookmarks &live) {
    if (live==base || live==disk) return;
    if (disk==base) { disk=live; return; }
    // Cesty porovnáváme v uloženém tvaru i pro právě nepřipojená média.
    auto names=[](const Bookmarks &marks) {
        std::map<std::string,std::vector<std::string>> result;
        for (const auto &[name,path]:marks) result[path].push_back(name);
        return result;
    };
    auto old=names(base);
    auto local=names(live);
    auto remote=names(disk);
    std::map<std::string,size_t> used;
    Bookmarks merged;
    for (const auto &mark:disk) {
        const auto &path=mark.second;
        if (!old.count(path) || old.at(path)==local[path]) {
            merged.push_back(mark);
            continue;
        }
        auto &i=used[path];
        if (i<local[path].size()) merged.emplace_back(local[path][i++],path);
    }
    std::map<std::string,size_t> seen;
    for (const auto &mark:live) {
        const auto &path=mark.second;
        if (old.count(path)) {
            if (old.at(path)!=local.at(path) && seen[path]++>=used[path]) merged.push_back(mark);
        } else {
            auto &added=remote[path];
            auto match=std::find(added.begin(),added.end(),mark.first);
            if (match==added.end()) merged.push_back(mark);
            else added.erase(match);
        }
    }
    disk.swap(merged);
}

/** @brief Výhradní zámek profilu na dobu čtení, sloučení a nahrazení souboru.
 * Popisovač vlastní pouze tato instance. Soubor se neodstraňuje kvůli čekajícím procesům. */
struct ProfileLock {
#ifdef _WIN32
    HANDLE file=INVALID_HANDLE_VALUE; /**< Platný handle znamená získaný zámek. */
#else
    int file=-1; /**< Otevřený soubor pro flock, -1 před prvním pokusem. */
#endif
    /** @brief Pokusí se získat zámek bez čekání.
     * @param path Stálá cesta zámku. Musí být stejná při opakování pokusu.
     * @return True po získání, jinak false. Může vytvořit soubor.
     * @pre Objekt dosud zámek nezískal. */
    bool acquire(const fs::path &path) {
#ifdef _WIN32
        file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        return file!=INVALID_HANDLE_VALUE;
#else
        if (file<0) file=::open(path.c_str(),O_CREAT|O_RDWR|O_CLOEXEC,0600);
        return file>=0 && flock(file,LOCK_EX|LOCK_NB)==0;
#endif
    }
    /** @brief Uvolní případný zámek zavřením popisovače. Chyby při úklidu ignoruje. */
    ~ProfileLock() {
#ifdef _WIN32
        if (file!=INVALID_HANDLE_VALUE) CloseHandle(file);
#else
        if (file>=0) ::close(file);
#endif
    }
    /** @brief Získá zámek profilu.
     * @param path Cesta k profilu. @param wait Krátce počkat na jiný proces, nejvýš čtvrt sekundy.
     * @return True po získání. @pre Objekt dosud zámek nezískal. */
    bool take(const std::string &path,bool wait) {
        const auto name=fs::u8path(path+".lock");
        for (int attempt=0;!acquire(name);++attempt) {
            if (!wait || attempt>=50) return false;
            SDL_Delay(5);
        }
        return true;
    }
};

/** @brief Počet odložených poškozených profilů, které se uchovají (.bad a .bad.2 až .bad.10). */
constexpr int keptDamaged=10;

/** @brief Odloží poškozený profil jako .bad, dříve odložené posune na .bad.2 až .bad.10.
 * @details Nejnovější je vždy .bad, jak říká hláška ve stavovém řádku. Při plném počtu zanikne nejstarší.
 * @param path Cesta k profilu. @return True po přejmenování profilu. Při chybě posunu staršího souboru profil
 * nepřejmenuje a vrátí false, starší soubory zůstanou, některý může mít o číslo vyšší jméno.
 * @pre Volající drží zámek a soubor znovu přečetl. */
bool setAside(const std::string &path) {
    auto name=[&](int n) { return path+".bad"+(n>1 ? "."+std::to_string(n) : std::string()); };
    int free=1;
    SDL_PathInfo info;
    while (free<keptDamaged && SDL_GetPathInfo(name(free).c_str(),&info)) ++free;
    for (int n=free;n>1;--n)
        if (SDL_GetPathInfo(name(n-1).c_str(),&info) && !SDL_RenamePath(name(n-1).c_str(),name(n).c_str())) return false;
    return SDL_RenamePath(path.c_str(),name(1).c_str());
}
}

bool PreferenceSync::start(const std::string &path,Preferences &live) {
    auto state=live.load(path);
    if (state==Preferences::Load::Damaged) {
        ProfileLock lock;
        // Jiný proces mohl mezitím soubor odložit a zapsat nový.
        if (lock.take(path,true)) {
            state=live.load(path);
            if (state==Preferences::Load::Damaged && setAside(path)) {
                damaged=true;
                state=Preferences::Load::Ready;
            }
        }
    }
    base=live;
    return state==Preferences::Load::Ready;
}

bool PreferenceSync::flushBookmarks(const std::string &path,const Preferences &live) {
    if (base.bookmarks==live.bookmarks) return true;
    try {
        auto copy=*this;
        auto draft=base;
        draft.bookmarks=live.bookmarks;
        const bool done=copy.exchange(path,draft,false);
        damaged=copy.damaged;
        if (!done) return false;
        base.bookmarks=live.bookmarks;
        return true;
    } catch (...) {
        return false;
    }
}

bool PreferenceSync::exchange(const std::string &path,Preferences &live,bool save,bool reset) {
    if (path.empty() || (reset && !save)) return false;
    try {
        bool changed=live.inspectorWidths!=base.inspectorWidths || live.zoom!=base.zoom || live.language!=base.language ||
            live.japanese!=base.japanese || live.style!=base.style ||
            live.inspector!=base.inspector || live.persist!=base.persist ||
            live.bookmarks!=base.bookmarks || live.placesOpen!=base.placesOpen ||
            live.newWindow!=base.newWindow || live.placesWidth!=base.placesWidth || !(live.audio==base.audio) ||
            (live.persist && (live.recent!=base.recent || live.folders!=base.folders || live.openDir!=base.openDir || live.saveDir!=base.saveDir));
        const auto target=fs::u8path(path);
        if (!save && !changed && !fs::exists(target)) return true;
        ProfileLock lock;
        if (!lock.take(path,save)) return false;
        Preferences next;
        const auto state=next.load(path);
        // Bez vlastní změny počkáme, soubor může právě přepisovat textový editor.
        if (state==Preferences::Load::Failed || (state==Preferences::Load::Damaged && !save && !changed)) return false;
        if (state==Preferences::Load::Damaged) {
            if (!setAside(path)) return false;
            damaged=true;
        }
        const bool first=!fs::exists(target);
        if (first) next=live;
        if (live.newWindow!=base.newWindow) next.newWindow=live.newWindow;
        if (live.placesWidth!=base.placesWidth) next.placesWidth=live.placesWidth;
        if (live.placesOpen!=base.placesOpen) next.placesOpen=live.placesOpen;
        for (const auto &old:base.inspectorWidths)
            if (!live.inspectorWidths.count(old.first)) next.inspectorWidths.erase(old.first);
        for (auto [key,value]:live.inspectorWidths) {
            auto last=base.inspectorWidths.find(key);
            if (last==base.inspectorWidths.end() || last->second!=value) next.inspectorWidths[key]=value;
        }
        mergeBookmarks(next.bookmarks,base.bookmarks,live.bookmarks);
        if (live.persist==next.persist || live.persist!=base.persist) {
            if (!live.persist || !base.persist || live.openDir!=base.openDir) next.openDir=live.openDir;
            if (!live.persist || !base.persist || live.saveDir!=base.saveDir) next.saveDir=live.saveDir;
        }
        if (live.zoom!=base.zoom) next.zoom=live.zoom;
        if (live.language!=base.language) next.language=live.language;
        if (live.inspector!=base.inspector) next.inspector=live.inspector;
        if (live.japanese!=base.japanese) next.japanese=live.japanese;
        if (live.style!=base.style) next.style=live.style;
        auto pick=[&](auto member) {
            if (!(live.audio.*member==base.audio.*member)) next.audio.*member=live.audio.*member;
        };
        pick(&audio::Line::out);
        pick(&audio::Line::outLevel);
        pick(&audio::Line::outInvert);
        pick(&audio::Line::in);
        pick(&audio::Line::inInvert);
        pick(&audio::Line::listen);
        if (live.persist!=base.persist) next.persist=live.persist;
        // Při vzdáleném zapnutí nesmí být zveřejněna dřívější soukromá historie.
        if (!next.persist || !base.persist) {
            if (live.persist==next.persist) {
                next.recent=live.recent;
                next.folders=live.folders;
            }
        } else {
            // Zachovat vzdálené přírůstky. Místní změny pořadí tvoří novou přední část seznamu.
            auto merge=[&](auto &out,const auto &before,const auto &now,auto add) {
                if (now==before) return;
                for (const auto &old:before)
                    if (std::find(now.begin(),now.end(),old)==now.end())
                        out.erase(std::remove(out.begin(),out.end(),old),out.end());
                size_t prefix=now.size();
                auto limit=before.end();
                while (prefix) {
                    auto pos=std::find(before.begin(),limit,now[prefix-1]);
                    if (pos==limit) break;
                    limit=pos;
                    --prefix;
                }
                while (prefix) (next.*add)(now[--prefix]);
            };
            merge(next.recent,base.recent,live.recent,&Preferences::remember);
            merge(next.folders,base.folders,live.folders,&Preferences::rememberFolder);
        }
        if (reset) {
            const Preferences defaults;
            next.layout.clear();
            next.inspectorWidths.clear();
            next.width=defaults.width;
            next.height=defaults.height;
            next.maximized=defaults.maximized;
        } else if (!layoutReset) {
            if (live.width!=base.width || live.height!=base.height || live.maximized!=base.maximized) {
                next.width=live.width;
                next.height=live.height;
                next.maximized=live.maximized;
            }
            for (const auto &old:base.layout)
                if (!live.layout.count(old.first)) next.layout.erase(old.first);
            for (auto &[slot,rect]:live.layout) {
                auto old=base.layout.find(slot);
                if (old==base.layout.end() || !(rect==old->second)) next.layout[slot]=rect;
            }
        }
        if ((changed || save) && !next.write(path)) return false;
        next.layout=live.layout;
        next.width=live.width;
        next.height=live.height;
        next.maximized=live.maximized;
        auto snapshot=next;
        if (!changed && !save) {
            snapshot.layout=base.layout;
            snapshot.width=base.width;
            snapshot.height=base.height;
            snapshot.maximized=base.maximized;
        }
        if (reset) layoutReset=true;
        base=std::move(snapshot);
        live=std::move(next);
        return true;
    } catch (const std::exception &) { return false; }
}

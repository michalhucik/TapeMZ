/**
 * @file desktop_input.hpp
 * @brief Převod vstupu správce oken a správce souborů pro TapeMZ! a měřítko okna
 */
#pragma once
#include <SDL3/SDL.h>
#include "imgui_internal.h"
#include <map>
#include <string>
#include <string_view>

namespace desktop {
/** @brief Textový vstup SDL pro psaní mimo textová pole ImGui.
 * @details SDL posílá znaky jen se zapnutým textovým vstupem a ImGui ho zapíná jen pro svá pole. Přes ImGui to nejde,
 * nastavilo by io.WantTextInput a vypnulo zkratky programu. Pravidla jsou stejná jako v mzdisku.
 * @invariant Vstup, který zapnulo ImGui, se nevypíná. Používá ho jen hlavní vlákno. */
class TextInput {
public:
    /** @brief Zapne nebo vypne vstup okna s klávesnicí.
     * @param want V tomto snímku někdo přijímá znaky mimo textové pole.
     * @pre Jednou za snímek po vykreslení všech oken. */
    void sync(bool want) {
        const auto focus=SDL_GetKeyboardFocus();
        if (owner && (owner!=focus || (!want && !ImGui::GetIO().WantTextInput))) {
            SDL_StopTextInput(owner); // Zaniklé okno SDL odmítne chybou.
            owner=nullptr;
        } else if (want && focus && !SDL_TextInputActive(focus) && SDL_StartTextInput(focus)) owner=focus;
    }

private:
    SDL_Window *owner=nullptr; /**< Okno, kterému vstup zapnula tato třída. */
};

/**
 * @brief Měřítko rozhraní bez hustoty pixelů, nejméně 1.
 * Měřítko okna podle SDL hustotu obsahuje (Retina 2,0), rozměry rozhraní jsou ale v souřadnicích okna
 * a hustotu přidá až ImGui při kreslení. Bez dělení by bylo rozhraní dvakrát větší.
 * @param scale Výsledek SDL_GetWindowDisplayScale(), 0 při chybě SDL.
 * @param density Výsledek SDL_GetWindowPixelDensity(), 0 při chybě SDL. Pak se nedělí.
 * @return Měřítko 1 nebo větší. Horní mez neomezuje.
 */
constexpr float uiScale(float scale,float density) {
    if (density>0) scale/=density;
    return scale>1 ? scale : 1;
}

/**
 * @brief Měřítko rozhraní pro okno podle uiScale().
 * @param window Platné okno SDL.
 * @pre Hlavní vlákno.
 * @return Měřítko 1 nebo větší, při chybě SDL 1.
 */
inline float windowScale(SDL_Window *window) {
    return uiScale(SDL_GetWindowDisplayScale(window),SDL_GetWindowPixelDensity(window));
}

/**
 * @brief Pauza po snímku, když tempo neurčí výměna bufferů minimalizovaného hlavního okna.
 * Snímky běžet musí, kreslí se v nich ostatní okna, plní se zvuk a přebírají skončené úlohy.
 * @param minimized Hlavní okno je minimalizované.
 * @param visible Některé další okno programu je vidět.
 * @return Milisekundy, 0 při viditelném hlavním okně.
 */
constexpr Uint32 idleDelay(bool minimized,bool visible) { return !minimized ? 0 : visible ? 16 : 100; }

/**
 * @brief Ukáže hotový snímek hlavního okna, u minimalizovaného místo toho počká podle idleDelay().
 * @param window Platné hlavní okno s kontextem OpenGL tohoto vlákna.
 * @pre Hlavní vlákno po vykreslení všech oken ImGui.
 */
inline void present(SDL_Window *window);

/**
 * @brief Ukáže okno, ve kterém čeká modální dotaz, když by ho uživatel neviděl.
 * @details Modální dotaz blokuje všechna okna programu. V minimalizovaném okně by ho uživatel neviděl a ostatní okna
 * by vypadala zamrzle. Okno se obnoví a vynese, když se v něm dotaz právě objevil, a při každém kliknutí do jiného
 * okna programu. Minimalizovat okno s dotazem tedy jde, klik kamkoli ho vrátí.
 * Klik do jiného okna programu vynese okno s dotazem i neminimalizované: v Linuxu může odpojené okno s dotazem
 * zapadnout pod hlavní okno, které pak nereaguje a dotaz zakrývá. Rozbalené seznamy a nabídky dotazu se nepočítají.
 * Soubor zvenku (další spuštění, Finder, Dock) pod dotazem čeká. S @p arrived se okno s dotazem vynese i tehdy, když
 * minimalizované není, aby uživatel viděl, na co soubor čeká.
 * @param arrived Právě přišel požadavek zvenku (LaunchInbox::arrived()). Bez otevřeného dotazu nemá vliv.
 * @pre Hlavní vlákno uvnitř snímku ImGui, po vykreslení všech oken a před ImGui::Render().
 * @post Může obnovit a vynést okno systému. Pamatuje si poslední viděný dotaz, jiný stav nemění.
 */
void revealModal(bool arrived=false);

/**
 * @brief Upraví text se zkratkami podle platformy.
 * @details Na macOS ImGui prohazuje Cmd a Ctrl (io.ConfigMacOSXBehaviors), zkratky programu se tam tedy mačkají
 * s Cmd. Popisky v nabídkách, tipech a přehledu kláves proto místo "Ctrl+" ukazují "⌘+". Mění se každé "Ctrl+"
 * a německé "Strg+" (překlad tipů), před kterým není písmeno, takže "LCtrl+" ani samotné slovo "Ctrl" v souvislém
 * textu se nemění. Zdrojové texty a překlady zůstávají s "Ctrl".
 * Jediná jiná klávesa je Ctrl+H, na macOS se ukáže jako "⌘+Shift+.", viz dotFilesChord().
 * @param text Text v UTF-8, například "Ctrl+Shift+S" nebo přeložený tip s více zkratkami.
 * @param mac Platí chování macOS.
 * @return Při @p mac upravená kopie, jinak kopie beze změny.
 * @throws std::bad_alloc Nedostatek paměti.
 * @note Bez vedlejších účinků, volat jde z kteréhokoli vlákna.
 */
inline std::string shortcutText(std::string_view text,bool mac) {
    std::string out;
    out.reserve(text.size()+8);
    for (size_t i=0;i<text.size();) {
        const bool word=i==0 || !((text[i-1]>='A' && text[i-1]<='Z') || (text[i-1]>='a' && text[i-1]<='z'));
        const auto rest=text.substr(i);
        if (mac && word && (rest.substr(0,5)=="Ctrl+" || rest.substr(0,5)=="Strg+")) {
            const bool hide=rest.size()>5 && rest[5]=='H' &&
                (rest.size()==6 || !((rest[6]>='A' && rest[6]<='Z') || (rest[6]>='a' && rest[6]<='z')));
            out+=hide ? "\u2318+Shift+." : "\u2318+";
            i+=hide ? 6 : 5;
        } else out+=text[i++];
    }
    return out;
}

/**
 * @brief Upraví text se zkratkami podle nastavení aktuálního kontextu ImGui.
 * @param text Text v UTF-8 jako u shortcutText(std::string_view,bool).
 * @return Výsledek shortcutText() s io.ConfigMacOSXBehaviors. Sonda ho při testech vypíná, popisky pak zůstanou
 * s "Ctrl" na všech systémech.
 * @pre Existuje aktuální kontext ImGui, hlavní vlákno.
 * @throws std::bad_alloc Nedostatek paměti.
 */
inline std::string shortcutText(std::string_view text) {
    return shortcutText(text,ImGui::GetIO().ConfigMacOSXBehaviors);
}

/**
 * @brief Zkratka souborového dialogu pro názvy začínající tečkou.
 * @details Na macOS Cmd+H skrývá program (položka Hide v nabídce SDL), proto tam platí Shift+Cmd+tečka jako
 * ve Finderu. ImGuiMod_Ctrl tam znamená Cmd, viz shortcutText().
 * @param mac Platí chování macOS (io.ConfigMacOSXBehaviors).
 * @return Kombinace pro ImGui::Shortcut(). Bez vedlejších účinků.
 */
constexpr ImGuiKeyChord dotFilesChord(bool mac) {
    return mac ? ImGuiMod_Ctrl|ImGuiMod_Shift|ImGuiKey_Period : ImGuiMod_Ctrl|ImGuiKey_H;
}

inline void present(SDL_Window *window) {
    if (!(SDL_GetWindowFlags(window)&SDL_WINDOW_MINIMIZED)) {
        SDL_GL_SwapWindow(window);
        return;
    }
    const auto &viewports=ImGui::GetPlatformIO().Viewports;
    bool visible=false;
    for (int i=1;i<viewports.Size;++i)
        visible|=viewports[i]->PlatformWindowCreated && !(viewports[i]->Flags&ImGuiViewportFlags_IsMinimized);
    SDL_Delay(idleDelay(true,visible));
}

/**
 * @brief Rozpozná absolutní místní cestu nebo URI file v jednom řádku puštěného textu.
 * @param line Vypůjčený řádek UTF-8 bez oddělovače, platný po dobu volání.
 * @return Vlastní cesta k běžnému souboru, jinak prázdný řetězec. Chyba dotazu SDL
 * může změnit SDL_GetError(). Neotevírá soubor, nevyvolává síťový dotaz na autoritu URI.
 * @pre Živá SDL. Při nedostatku paměti může alokace řetězce vyhodit výjimku.
 */
inline std::string droppedPath(std::string_view line) {
    auto first=line.find_first_not_of(" \t");
    if (first==line.npos) return {};
    line=line.substr(first,line.find_last_not_of(" \t")-first+1);
    const bool uri=line.size()>=5 && !SDL_strncasecmp(line.data(),"file:",5);
    if (uri) {
        line.remove_prefix(5);
        if (line.substr(0,2)=="//") {
            line.remove_prefix(2);
            auto end=line.find('/');
            if (end!=0 && (end!=9 || SDL_strncasecmp(line.data(),"localhost",9))) return {};
            line.remove_prefix(end);
        }
        if (line.empty() || line.front()!='/' || line.find_first_of("?#")!=line.npos) return {};
    }
    std::string path;
    for (size_t i=0;i<line.size();++i) {
        unsigned char ch=line[i];
        if (uri && ch=='%') {
            if (line.size()-i<3 || !SDL_isxdigit(line[i+1]) || !SDL_isxdigit(line[i+2])) return {};
            const char hex[]={line[i+1],line[i+2],0};
            ch=static_cast<unsigned char>(SDL_strtol(hex,nullptr,16));
            i+=2;
        }
        if (ch<32 || ch==127) return {};
        path+=static_cast<char>(ch);
    }
#ifdef _WIN32
    if (uri) path.erase(0,1);
    if (path.size()<3 || !SDL_isalpha(path[0]) || path[1]!=':' || (path[2]!='/' && path[2]!='\\')) return {};
#else
    if (path.empty() || path.front()!='/' || path[1]=='/') return {};
#endif
    SDL_PathInfo info{};
    return SDL_GetPathInfo(path.c_str(),&info) && info.type==SDL_PATHTYPE_FILE ? path : std::string{};
}

/** @brief Stav oprav X11 jedné relace. Vlastní jen čísla, neuchovává odkazy na okna. */
class X11Input {
    SDL_Keymod held=0; /**< Stisknuté strany modifikátorů podle přijatých událostí. */
    /** @brief Stejnou odchylku požadované a skutečné polohy potvrzují tři snímky v řadě. */
    struct Watch {
        ImVec2 wanted; /**< Poslední poloha požadovaná ImGui v souřadnicích plochy. */
        ImVec2 actual; /**< Současně zjištěná poloha okna podle SDL. */
        int frames=0; /**< Počet shodných pozorování před převzetím polohy. */
    };
    std::map<ImGuiID,Watch> watches; /**< Pouze viewporty s dosud nepotvrzenou odchylkou. */
public:
    /** @brief Při uvolnění opraví přebývající bity téže dvojice modifikátorů z X11.
     * @param key Vypůjčená událost stisku nebo uvolnění, upraví pouze mod.
     * @pre Volat v pořadí příjmu v hlavním vlákně před předáním ImGui.
     * @post Zachová druhou drženou stranu i ostatní modifikátory. Bez chyb. */
    void modifiers(SDL_KeyboardEvent &key) {
        constexpr SDL_Keymod sides[]={SDL_KMOD_LCTRL,SDL_KMOD_LSHIFT,SDL_KMOD_LALT,SDL_KMOD_LGUI,
                                      SDL_KMOD_RCTRL,SDL_KMOD_RSHIFT,SDL_KMOD_RALT,SDL_KMOD_RGUI};
        if (key.scancode<SDL_SCANCODE_LCTRL || key.scancode>SDL_SCANCODE_RGUI) return;
        auto i=key.scancode-SDL_SCANCODE_LCTRL;
        if (key.down) held|=sides[i];
        else {
            held&=~sides[i];
            key.mod&=~((sides[i]|sides[i^4])&~held);
        }
    }

    /** @brief Po ustálení polohy vynucené správcem oken vyžádá její převzetí v ImGui.
     * @pre Hlavní vlákno s kontextem ImGui a SDL před NewFrame().
     * @post Přeskočená, zavřená a nedostupná okna ztratí historii. Při chybě SDL
     * se okno přeskočí, při nedostatku paměti může mapa vyhodit výjimku. */
    void positions() {
        std::map<ImGuiID,Watch> next;
        for (auto *vp:GImGui->Viewports) {
            if (vp==ImGui::GetMainViewport() || !vp->PlatformWindowCreated || !vp->PlatformHandle ||
                vp->LastPlatformPos.x==FLT_MAX || vp->PlatformRequestMove ||
                (vp->Flags&ImGuiViewportFlags_IsMinimized)) continue;
            auto win=SDL_GetWindowFromID((SDL_WindowID)(uintptr_t)vp->PlatformHandle);
            int x,y;
            if (!win || (SDL_GetWindowFlags(win)&(SDL_WINDOW_HIDDEN|SDL_WINDOW_MINIMIZED)) ||
                !SDL_GetWindowPosition(win,&x,&y)) continue;
            ImVec2 actual{float(x),float(y)},wanted=vp->LastPlatformPos;
            if (actual.x==wanted.x && actual.y==wanted.y) continue;
            auto old=watches.find(vp->ID);
            int frames=1;
            if (old!=watches.end()) {
                const auto &w=old->second;
                if (w.wanted.x==wanted.x && w.wanted.y==wanted.y &&
                    w.actual.x==actual.x && w.actual.y==actual.y) frames+=w.frames;
            }
            if (frames>=3) vp->PlatformRequestMove=true;
            else next.emplace(vp->ID,Watch{wanted,actual,frames});
        }
        watches.swap(next);
    }
};

/**
 * @brief Sleduje tlačítka fyzické myši zpracovaná backendem SDL na X11.
 * @details Maska held obsahuje pouze tlačítka s doručeným stiskem bez odpovídajícího
 * uvolnění. Žije v hlavním vlákně po dobu obsluhy jednoho kontextu ImGui.
 */
struct X11Drag {
    SDL_MouseButtonFlags held=0; /**< Bity SDL_BUTTON_MASK pro pět tlačítek podporovaných ImGui. */

    /** @brief Aktualizuje masku, ignoruje jiné události a emulaci myši dotykem či perem.
     * @param event Zapůjčená událost přijatá backendem v hlavním vlákně, neuchovává se.
     * @pre Platná událost SDL. Operace nemůže selhat. */
    void track(const SDL_Event &event) noexcept {
        if (event.type!=SDL_EVENT_MOUSE_BUTTON_DOWN && event.type!=SDL_EVENT_MOUSE_BUTTON_UP) return;
        const auto &b=event.button;
        if (b.which==SDL_TOUCH_MOUSEID || b.which==SDL_PEN_MOUSEID ||
            b.button<SDL_BUTTON_LEFT || b.button>SDL_BUTTON_X2) return;
        if (b.down) held|=SDL_BUTTON_MASK(b.button);
        else held&=~SDL_BUTTON_MASK(b.button);
    }

    /** @brief Doplní držené modifikátory, polohu a ztracená uvolnění během tahu na X11.
     * @param window Živé hlavní okno SDL vypůjčené na dobu volání.
     * @pre Hlavní vlákno po přípravě backendu SDL před ImGui::NewFrame().
     * @post Události jdou pouze do ImGui. Bez samostatných viewportů, v relativním
     * režimu se nic nemění. Při chybě polohy zůstane jen doplnění modifikátorů.
     * Příznaky se zde neruší, o uvolnění kláves rozhodují události klávesnice.
     * Nepřijaté uvolnění tlačítka myši se zkusí znovu.
     */
    void reconcile(SDL_Window *window);
};

/** @brief Nastavení ovladače obrazu, jak ho program našel před spuštěním SDL. Ukazatele jsou vypůjčené, smí být NULL. */
struct VideoChoice {
    const char *requested=nullptr; /**< Volba --video-driver. */
    const char *hint=nullptr; /**< Platné SDL_VIDEO_DRIVER. */
    const char *legacy=nullptr; /**< Starší SDL_VIDEODRIVER. */
    const char *display=nullptr; /**< Adresa displeje X11 z DISPLAY. */
};

/** @brief Vybere ovladač obrazu pro Unix podle pravidel mzdisku.
 * @param from Nalezené nastavení. Prázdný řetězec znamená totéž co NULL, u volby také auto.
 * @return Hodnota k nastavení, NULL ponechá výchozí volbu SDL. Vrácený text patří volajícímu nebo je stálý.
 * Nemá vedlejší účinky. */
const char *pickVideo(const VideoChoice &from);

/**
 * @brief Nastaví před inicializací SDL pořadí ovladačů podle pravidel mzdisku.
 * @param requested Vypůjčená hodnota --video-driver, prázdný řetězec, auto nebo nullptr pro automatiku.
 * @pre Hlavní vlákno před SDL_Init. Zadané jméno platí po dobu volání.
 * @return True při úspěchu nebo zachování výchozí volby, false s chybou SDL při selhání nastavení.
 * @post Výslovná volba přepíše prostředí pouze v procesu. Automatika respektuje obě
 * varianty proměnné SDL a na Unixu s DISPLAY upřednostní samostatná okna X11.
 */
bool chooseVideo(const char *requested);
}

/**
 * @file main.cpp
 * @brief Prohlížeč pásek TapeMZ! nad SDL3 a Dear ImGui.
 */
#include <map>
#include <cmath>
#include "libs/tape_document/tape_document.h"
#include "export.hpp"
#include "launch.hpp"
#include "help.hpp"
#include "controls.hpp"
#include "uikit/ui_widgets.h"
#include "workbench.hpp"
#include "editor.hpp"
#include "basic_import.hpp"
#include "batch.hpp"
#include "selection.hpp"
#include "audio_settings.hpp"
#include "settings.hpp"
#ifdef TAPEMZ_UI_PROBE
#include "probe.hpp"
#include "probe_check.hpp"
#endif
#include <filesystem>
#include "flow_ui.hpp"
#include "transfer.hpp"
#include "session_picker.hpp"
#include "tape_manager.hpp"
#include "tape_session.hpp"
#include "tape_switcher.hpp"
#include "recorder.hpp"
#include "emulator.hpp"
#include "libs/tape_ops/codec.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_opengl.h>
#include "imgui.h"
#include "imgui_internal.h"
#include "browser.hpp"
#include "desktop_input.hpp"
#include "mac_menu.hpp"
#include "welcome.hpp"
#include "window_layout.hpp"
#include "feedback.hpp"
#include "hex_view.hpp"
#include "print_view.hpp"
#include "source_choice.hpp"
#include "workspace.hpp"
#include "question.hpp"
#include "save_flow.hpp"
#include "save_target.hpp"
#include "click_probe.h"
#include "uikit/ui_fonts.h"
#include "uikit/ui_scale.h"
#include "uikit/ui_tokens.h"
#include "uikit/toolbar.hpp"
#include "uikit/literal.hpp"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_sdl3.h"
#include <libintl.h>
#include <algorithm>
#include <clocale>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

/** @brief Přeloží text rozhraní v aktuálním katalogu. Argument vyhodnotí jednou. */
#define _(s) gettext(s)

namespace ui = ImGui;
using tapeui::px;
using tapeui::tool;

/** @brief Barva upozornění doplněného slovní diagnózou. */
static const ImVec4 warning=ui::ColorConvertU32ToFloat4(UI_COL_RED_TEXT);

/** @brief Zvolí jazykově nezávislý odkaz na nápovědu panelu.
 * @param panel Platný identifikátor pohledu.
 * @return Statický identifikátor z guide.inc, pro neznámou hodnotu úvod. Bez vedlejších účinků. */
static const char *manualTopic(Panel panel) {
    switch (panel) {
    case Info: return "formats";
    case Records: return "records";
    case Hex: return "hex";
    case Report: return "report";
    case Signal: return "signal";
    case Export: return "export";
    case Recovery: return "recovery";
    case Edit: return "edit";
    case Machine: return "emulator";
    case Compare: return "compare";
    case Flow: return "flow";
    }
    return "";
}

/** @brief Sestaví text dotazu před zavřením neuložené pásky.
 * @param t Živý dokument s neuloženou změnou nebo rozepsanými hodnotami.
 * @return Přeložený text, na dalších řádcích upozornění na rozepsané hodnoty nebo bajty a cesta původního souboru.
 * @throws std::bad_alloc Při nedostatku paměti. */
static std::string unsavedText(const Tape &t) {
    char line[1200];
    snprintf(line,sizeof line,t.doc->format==TAPE_WAV && t.saved ? _("Save markers for %s in a session?") :
             _("Save changes to %s?"),t.filename());
    std::string text=line;
    if (t.hexEdit.dirty()) text+=std::string("\n")+_("Bytes changed in Hexdump were not written yet. Saving writes them first.");
    else if (t.editor.pending(t)) text+=std::string("\n")+_("Values entered in Edit were not applied yet. Saving applies them first.");
    if (!t.diskHash.empty()) text+="\n"+t.path;
    return text;
}

/** @brief Vyjmenuje neuložené pásky pro dotaz při ukončení.
 * @param tapes Otevřené pásky na hlavním vlákně.
 * @return Jména souborů v UTF-8, u pásek se stejným jménem celé cesty, aby šly rozlišit.
 * @throws std::bad_alloc Při nedostatku paměti. */
static std::vector<std::string> unsavedNames(const std::vector<std::unique_ptr<Tape>> &tapes) {
    std::map<std::string,int> count;
    for (const auto &item:tapes) if (item->unsaved()) ++count[item->filename()];
    std::vector<std::string> names;
    for (const auto &item:tapes) if (item->unsaved())
        names.push_back(count[item->filename()]>1 ? item->path : std::string(item->filename()));
    return names;
}

/**
 * @brief Vrátí aktuální pořadí nejvýše 32 displejů pro ukládání šířek.
 * @return Vlastní mapa z ID SDL na pořadí od nuly, při chybě prázdná.
 * @pre Inicializované video SDL na hlavním vlákně. Obnovit po změně displejů.
 * @post Uvolní seznam SDL. Do profilu se nezapisuje hardwarový identifikátor.
 */
static std::map<SDL_DisplayID,unsigned> displaySlots() {
    int count=0;
    std::unique_ptr<SDL_DisplayID,decltype(&SDL_free)> ids(SDL_GetDisplays(&count),SDL_free);
    std::map<SDL_DisplayID,unsigned> result;
    if (ids) for (int i=0;i<std::min(32,count);++i) result[ids.get()[i]]=(unsigned)i;
    return result;
}

/**
 * @brief Nastaví klávesnici, písma a tmavé téma před prvním snímkem.
 * @details Písma čte ze složky fonts vedle programu, bez nich použije vestavěné.
 * @pre Aktivní kontext ImGui s prázdným atlasem, hlavní vlákno.
 * @post Atlas vlastní načtená písma do zrušení kontextu, měřítko je 100 %.
 * @param check True zapíše na stderr, že písmo rozhraní nemá japonské znaky. Hledá to CI ve zkušebním běhu.
 */
static void theme(bool check) {
    auto &io = ui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ui_fonts_load(io.Fonts,(std::string(SDL_GetBasePath())+"fonts/").c_str());
    ui_scale_apply_to_imgui();
    if (check && !ui_font_text()->IsGlyphInFont(0x65E5)) std::fputs("No font with Japanese characters found\n",stderr);
}

/**
 * @brief Spustí další nezávislou instanci ze stejné instalace s --new-process bez předání vedoucímu procesu.
 * @param driver Vypůjčená volba --video-driver předaná potomkovi, nullptr bez volby.
 * @pre SDL je inicializované, balík obsahuje spustitelný soubor s původním názvem.
 * @return True po spuštění, false při chybě SDL. Nečeká na ukončení procesu.
 * @post Uvolní lokální vlastnosti i popisovač potomka.
 */
static bool duplicateProcess(const char *driver) {
    const auto path=programPath();
    if (path.empty()) return false;
    const char *args[]={path.c_str(),"--new-process",driver ? "--video-driver" : nullptr,driver,nullptr};
    auto props=SDL_CreateProperties();
    if (!props) return false;
    bool ok=SDL_SetPointerProperty(props,SDL_PROP_PROCESS_CREATE_ARGS_POINTER,args) &&
            SDL_SetBooleanProperty(props,SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN,true);
    auto child=ok ? SDL_CreateProcessWithProperties(props) : nullptr;
    SDL_DestroyProperties(props);
    if (!child) return false;
    SDL_DestroyProcess(child);
    return true;
}

/**
 * @brief Spustí prohlížeč. V režimu --smoke s TAPEMZ_BENCHMARK změří 120 posunů tabulky nebo otevření dialogu výřezu WAV. Vlastní okno, kontext OpenGL a všechny relace.
 * Při opakovaném spuštění předá cesty procesu se stejnou složkou nastavení.
 * Bez cesty požádá o prázdné okno. --new-process i --smoke předání vynechají.
 * Při nedostupném příjemci pokračuje v samostatném procesu.
 * @param argc Počet argumentů včetně názvu programu.
 * @param argv Měnitelné pole ukazatelů na argumenty UTF-8 platné po dobu běhu.
 * Volba --video-driver s hodnotou určuje přednost ovladačů SDL, -- ukončí zpracování voleb.
 * Přepínače --help a --version vypisují informace. --smoke spustí skrytý test, zvuk v něm jde vždy jen do ovladače SDL dummy.
 * @post Pole argv obsahuje od druhé pozice pouze zbývající argumenty, ukazatele na text neuvolňuje.
 * TAPEMZ_EXPECT_VIDEO v režimu --smoke vyžaduje konkrétní skutečný ovladač SDL.
 * @par Vedlejší účinky
 * Mimo test průběžně synchronizuje uživatelské nastavení, historii cest pouze po zapnutí.
 * Scénáře sondy a jejich proměnné popisuje probe_check.cpp.
 * Sonda přijímá TAPEMZ_FRAME od 0 do 10000, musí jít o existující snímek scénáře.
 * V testu lze přes TAPEMZ_SCREENSHOT určit výstupní BMP s editorem nebo analýzou. TAPEMZ_SIGNAL vybere časovou osu, TAPEMZ_COMPARE porovnání, TAPEMZ_BATCH panel dávky a TAPEMZ_HELP nápovědu.
 * TAPEMZ_CONFIG_DIR určí existující složku předvoleb. Ve skrytém běhu TAPEMZ_LANG zvolí katalog a TAPEMZ_SETTINGS otevře dialog.
 * Pouze sestavení se sondou může při TAPEMZ_PROBE načíst a zapsat nastavení v TAPEMZ_CONFIG_DIR.
 * TAPEMZ_GLYPHS obsahuje řetězec znaků katalogu pro kontrolu hlavního písma a názvů souborů.
 * TAPEMZ_MANUAL ověří cestu k HTML příručce aktivního katalogu včetně volby auto.
 * TAPEMZ_EXPECT při této zkoušce navíc ověří překlad názvu dialogu Settings.
 * Při odebrání výstupu SDL předá událost také přehrávačům v neaktivních oknech.
 * Události SDL při odpojení vstupu předává Recorder::handleEvent až do ukončení záznamu.
 * TAPEMZ_PRIVATE_KEY přiřadí klávesám bez cíle na neaktivní ploše ID hlavního okna
 * a přes dočasný profil hlásí výsledek příkazu kopie pro obě varianty Altu
 * i přechody viditelnosti Nastavení nezávisle na typu jeho viewportu.
 * TAPEMZ_TEST_LOST_RELEASE ve zkušebním sestavení na X11 s vlastním profilem
 * vynechá první uvolnění levého tlačítka a zaznamená je vedle desktop.conf.
 * Při sdíleném viewportu se cíl přetažení určuje i podle překrytí oken v posledním snímku.
 * Vnitřní okna se přizpůsobí dostupnému prostoru, obnovení jejich velikosti nemění okno SDL.
 * Ve Windows u vedlejšího okna dokumentu povolí změnu velikosti přes SDL,
 * aby i vnější změnu bezrámového okna zachytilo ukládání geometrie.
 * TAPEMZ_WINDOWS ověří vytvoření, návrat po simulovaném odebrání monitoru, uspořádání, obnovu rozvržení a zavření vedlejšího okna SDL.
 * TAPEMZ_ISOLATED_CLIPBOARD v sondě se dvěma parametry spustí test přenosu na odděleném displeji.
 * TAPEMZ_ABOUT zobrazí informace o sestavení a vypíše diagnostiku grafiky na stderr.
 * TAPEMZ_BROWSER otevře prohlížeč pro snímek.
 * V testu nastaví TAPEMZ_COMPACT rozměr 800 x 560, TAPEMZ_SCALE měřítko v procentech
 * TAPEMZ_SELECTION otevře náhled více souborů z argumentů příkazové řádky
 * a TAPEMZ_FRAME v běžném režimu bez sondy vybírá snímek 0 až 17 (dva snímky na panel).
 * @return Nula po řádném ukončení, jedna při chybě inicializace nebo testu.
 * @post Při normálním ukončení jsou grafické prostředky uvolněny.
 * U uložených pásek sjednotí rozpoznání otevřené cesty s historií podle Preferences::samePath().
 * Při běžném startu před navázáním spojení vytvoří i chybějící složky
 * TAPEMZ_CONFIG_DIR. Při chybě běží bez zápisu nastavení a předávání cest.
 * Testovací režim žádné složky profilu automaticky nezakládá.
 */
int main(int argc, char **argv) {
    std::setlocale(LC_ALL, "");
    const auto catalogs=std::filesystem::u8path(std::string(SDL_GetBasePath())+"locale");
#ifdef _WIN32
    // bindtextdomain() čte cestu ve znakové sadě systému, složku s diakritikou by nenašla.
    wbindtextdomain("tapemz",catalogs.c_str());
#else
    bindtextdomain("tapemz",catalogs.c_str());
#endif
    bind_textdomain_codeset("tapemz", "UTF-8");
    textdomain("tapemz");
    const char *driver=nullptr;
    int kept=1;
    bool options=true,firstOption=false,independent=false;
    for (int i=1;i<argc;++i) {
        if (options && !SDL_strcmp(argv[i],"--")) { options=false; continue; }
        if (options && !SDL_strcmp(argv[i],"--new-process")) { independent=true; continue; }
        if (options && !SDL_strcmp(argv[i],"--video-driver")) {
            if (++i==argc || !SDL_strncmp(argv[i],"--",2)) {
                std::fprintf(stderr,"%s\n",_("Usage: tapemz [--new-process] [--video-driver auto|windows|x11|wayland] [file ...]"));
                return 1;
            }
            driver=argv[i];
            continue;
        }
        if (kept==1) firstOption=options;
        argv[kept++]=argv[i];
    }
    argc=kept;
    argv[argc]=nullptr;
    if (firstOption && argc == 2 && (!SDL_strcmp(argv[1],"--version") || !SDL_strcmp(argv[1],"--help"))) {
        std::printf("TapeMZ! %s\n",desktopVersion);
        if (!SDL_strcmp(argv[1],"--help")) {
            std::puts(_("Usage: tapemz [--new-process] [--video-driver auto|windows|x11|wayland] [file ...]"));
            std::puts(_("Open a .tmzsession file and choose its recording, or pass the recording first. Use F1 for the manual or Shift+F1 for shortcuts."));
        }
        return 0;
    }
    if (!desktop::chooseVideo(driver) || !SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("SDL --video-driver %s: %s",driver ? driver : "auto",SDL_GetError());
        return 1;
    }
    desktop::releaseCloseShortcut(); // Cmd+W patří pásce, ne položce Close z nabídky SDL.
    bool smoke=firstOption && argc>1 && !SDL_strcmp(argv[1],"--smoke");
    // Skrytý běh a proklikávání nesmí otevřít skutečná zvuková zařízení. Ověření tady platí pro všechny scénáře.
    bool automated=smoke;
#ifdef TAPEMZ_CLICK_PROBE
    const char *clicked=SDL_getenv("TAPEMZ_CLICK_PROBE_FILE");
    automated|=clicked && *clicked;
#endif
    if (automated && !audio::useVirtualDriver()) {
        SDL_Log("Automated run: no virtual audio driver");
        SDL_Quit();
        return 1;
    }
    if (const char *expected=SDL_getenv("TAPEMZ_EXPECT_VIDEO"); smoke && expected &&
        SDL_strcmp(SDL_GetCurrentVideoDriver(),expected)) {
        SDL_Log("SDL video driver: %s, expected %s",SDL_GetCurrentVideoDriver(),expected);
        SDL_Quit();
        return 1;
    }
#ifdef TAPEMZ_UI_PROBE
    if (smoke && SDL_getenv("TAPEMZ_ISOLATED_CLIPBOARD") && argc==4) {
        int result=probeClipboard(argv[2],argv[3]);
        SDL_Quit();
        return result;
    }
#endif
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    Preferences prefs;
    std::string settings;
    bool exiting=false;
    LaunchInbox inbox;
    bool settingsValid=false;
    SettingsDialog dialogSettings;
    PreferenceSync syncPrefs;
    Uint64 nextSync=0,nextBookmarkRetry=0;
    bool testing=false,watchTest=false,dragTest=false,pickTest=false,switchTest=false,closeReadTest=false;
#ifdef TAPEMZ_UI_PROBE
    closeReadTest=smoke && SDL_getenv("TAPEMZ_CLOSE_READ") && SDL_getenv("TAPEMZ_KEEP_READ");
    switchTest=smoke && SDL_getenv("TAPEMZ_SWITCH");
    pickTest=smoke && SDL_getenv("TAPEMZ_PICK");
    dragTest=smoke && SDL_getenv("TAPEMZ_DRAG");
    testing=smoke && SDL_getenv("TAPEMZ_PROBE");
    watchTest=testing && SDL_getenv("TAPEMZ_WATCH");
#endif
    std::optional<WindowRect> initial;
    if (!smoke || testing) {
        const char *dir=SDL_getenv("TAPEMZ_CONFIG_DIR");
        if (dir && *dir) {
            if (smoke || SDL_CreateDirectory(dir))
                settings=Preferences::absolutePath(std::string(dir)+"/desktop.conf");
        } else if (!testing) {
            std::unique_ptr<char,decltype(&SDL_free)> folder(SDL_GetPrefPath("SharpMZ","TapeMZ"),SDL_free);
            if (folder) settings=std::string(folder.get())+"desktop.conf";
        }
        if (!smoke && inbox.forward(settings,independent,argc-1,argv+1,exiting)) {
            SDL_Quit();
            return 0;
        }
        settingsValid=syncPrefs.start(settings,prefs);
        SDL_PathInfo fileInfo{};
        if (!smoke && !settings.empty() && !SDL_GetPathInfo(settings.c_str(),&fileInfo)) {
            const float factor=std::clamp(SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay()),1.f,2.f);
            prefs.width=(int)std::round(prefs.width*factor);
            prefs.height=(int)std::round(prefs.height*factor);
        }
        SDL_Rect area{};
        if (prefs.layout.count(0) && !smoke) {
            auto rect=prefs.layout.at(0);
            rect.w=prefs.width;
            rect.h=prefs.height;
            initial=rect.fit(workAreas(true));
            prefs.width=std::max(800,initial->w);
            prefs.height=std::max(560,initial->h);
        } else if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(),&area)) {
            prefs.width=std::max(800,std::min(prefs.width,area.w));
            prefs.height=std::max(560,std::min(prefs.height,area.h-48));
        }
    }
    if (testing && (!settingsValid || settings.empty())) { SDL_Quit(); return 1; }
    // Kopie pro emulátor patří ke stejnému profilu jako předvolby, i když je jeho složka zadaná zvenku.
    const std::string profile=settings.substr(0,settings.find_last_of("/\\")+1);
    if (smoke && SDL_getenv("TAPEMZ_LANG")) {
        prefs.language=SDL_getenv("TAPEMZ_LANG");
        if (prefs.languageIndex()<0) { SDL_Quit(); return 1; }
    }
    auto catalog=applyLanguage(prefs);
    bool compactTest = smoke && SDL_getenv("TAPEMZ_COMPACT");
    auto window = SDL_CreateWindow("TapeMZ!", compactTest ? 800 : prefs.width, compactTest ? 560 : prefs.height, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE |
                                   SDL_WINDOW_HIGH_PIXEL_DENSITY | (smoke ? SDL_WINDOW_HIDDEN : 0));
    auto gl = window ? SDL_GL_CreateContext(window) : nullptr;
    if (!gl) {
        if (smoke) SDL_Log("%s",SDL_GetError());
        else SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "TapeMZ!", SDL_GetError(), window);
        SDL_Quit();
        return 1;
    }
    SDL_SetWindowMinimumSize(window, 800, 560);
    if (initial) SDL_SetWindowPosition(window,initial->x,initial->y);
    if (prefs.maximized) SDL_MaximizeWindow(window);
    auto icon = SDL_LoadBMP((std::string(SDL_GetBasePath())+"tapemz.bmp").c_str());
    if (icon) {
        SDL_SetWindowIcon(window,icon);
        SDL_DestroySurface(icon);
    }
    std::string caption = "TapeMZ!";
    SDL_GL_SetSwapInterval(1);
    IMGUI_CHECKVERSION();
    ui::CreateContext();
#ifdef TAPEMZ_CLICK_PROBE
    click_probe_init();
#endif
#ifdef TAPEMZ_UI_PROBE
    // Sonda posílá fyzické Ctrl i na macOS, běžné rozhraní zachovává volbu ImGui.
    if (testing) ui::GetIO().ConfigMacOSXBehaviors=false;
#endif
    float scale=desktop::windowScale(window);
    if (smoke && SDL_getenv("TAPEMZ_SCALE"))
        scale=std::clamp(SDL_atoi(SDL_getenv("TAPEMZ_SCALE")),100,200)/100.f;
    const bool windowsTest=smoke && SDL_getenv("TAPEMZ_WINDOWS");
    if (windowsTest || dragTest || switchTest) prefs.newWindow=true;
#ifdef TAPEMZ_UI_PROBE
    const bool innerDrop=testing && SDL_getenv("TAPEMZ_INNER_DROP");
    if (innerDrop) prefs.newWindow=true;
#endif
    if (!smoke || windowsTest || dragTest || pickTest || switchTest || closeReadTest) {
        ui::GetIO().ConfigFlags|=ImGuiConfigFlags_ViewportsEnable;
    }
    theme(smoke);
    float appliedScale=0;
    /* Nastaví rozměry stylu a písma pro další kořen mimo rozsah lokálních stylů. */
    auto applyScale=[&](float dpi) {
        const int percent=dialogSettings.preview ? dialogSettings.preview : prefs.zoom;
        const float requested=ui_scale_compute(dpi,percent);
        if (requested!=appliedScale) {
            ui_scale_set_user_percent(percent);
            ui_scale_set_monitor(dpi);
            ui_scale_apply_to_imgui();
            appliedScale=requested;
        }
    };
    int capture=SDL_getenv("TAPEMZ_SIGNAL") ? 9 : SDL_getenv("TAPEMZ_COMPARE") ? 17 : 13;
    if (smoke && SDL_getenv("TAPEMZ_FRAME"))
        capture=std::clamp(SDL_atoi(SDL_getenv("TAPEMZ_FRAME")),0,(testing || switchTest || pickTest || dragTest || closeReadTest || SDL_getenv("TAPEMZ_FOLDER")) ? 10000 : 17);
    if (!ImGui_ImplSDL3_InitForOpenGL(window, gl) || !ImGui_ImplOpenGL3_Init("#version 330")) return 1;
    Feedback feedback;
    audio::Session audioSession; // Přehrávače pásek na ni ukazují, musí je přežít.
    audioSession.apply(prefs.audio);
    TapeManager manager(prefs,feedback,SDL_GetWindowID(window));
    // Zbytek smyčky pracuje se stavem správce přímo.
    auto &tapes=manager.state.tapes;
    auto &active=manager.state.active;
    auto &panes=manager.state.panes;
    auto &slots=manager.state.slots;
    auto &focus=manager.state.focus;
    auto &raise=manager.state.raise;
    auto &readerHost=manager.state.readerHost;
    auto &requests=manager.state.requests;
    if (windowsTest || dragTest || pickTest || switchTest || closeReadTest) ui::GetPlatformIO().Platform_ShowWindow=[](ImGuiViewport*) {};
    // Otevřenou pásku smí přepsat jen Save As z jejího vlastního okna.
    guardBrowser([&tapes](const std::string &path) {
        const auto own=savingOwner();
        return std::any_of(tapes.begin(),tapes.end(),[&](auto &item) {
            return item->identity!=own && saving::sameFile(item->path,path);
        });
    });
    std::string error; // Jen neúspěch skrytého běhu, uživateli hlásí chyby feedback.
    /* Ohlásí chybu oknu, kterého se týká. Zaniklé nebo dosud nevytvořené okno nahradí to, se kterým uživatel pracuje.
     * Skrytý běh nemá komu chybu ukázat, skončí s ní jako neúspěšný. */
    auto fail=[&](uint64_t host,Operation operation,const std::string &reason,const std::string &file={}) {
        if (smoke) { if (!reason.empty()) error=reason; }
        else feedback.fail(panes.count(host) ? host : panes.count(focus) ? focus : 0,operation,reason,file);
    };
    if (!smoke && !settingsValid)
        fail(0,Operation::Settings,_("Cannot read desktop settings. This session will not overwrite them."),settings);
    auto &reader=manager.reader;
    SaveFlow flow(manager,exiting);
    auto &writer=flow.writer;
    ZipChoice zipChoice;
    std::unique_ptr<SessionPicker> linking;
    // Při neshodě nabídne jiný zdroj bez zásahu do otevřeného dokumentu.
    auto openSession=[&](const std::string &path,uint64_t host,Tape *target) -> std::string {
        if (linking) return _("A session is already waiting for this recording.");
        auto picker=std::make_unique<SessionPicker>();
        auto problem=picker->open(path,host);
        if (!problem.empty()) return problem;
        if (target && target->doc->format==TAPE_WAV && !target->issues &&
            picker->file.matches(*target->doc,tape::fingerprint(target->bytes)))
            return applySession(*target,std::move(picker->file.state));
        linking=std::move(picker);
        return {};
    };
    manager.fail=fail;
    manager.session=openSession;
    manager.held=[&] { return linking!=nullptr; };
    for (int i = smoke ? 2 : 1; i < argc; ++i) manager.open(argv[i],0,true);
    const bool benchmark=smoke && SDL_getenv("TAPEMZ_BENCHMARK");
    const auto loadStart=SDL_GetTicksNS();
    if (smoke) manager.pump(true);
#ifdef TAPEMZ_UI_PROBE
    if (switchTest && tapes.size()==2) tapes[0]->saved=0;
    const bool groupTest=dragTest && SDL_getenv("TAPEMZ_GROUP");
    const bool clipboardTest=groupTest && SDL_getenv("TAPEMZ_CLIPBOARD");
    if (dragTest || innerDrop) for (auto &item:tapes) {
        if (groupTest && item->host) SDL_strlcpy(item->filter,"KEEP",sizeof item->filter);
        item->show(Records);
    }
#endif
    const auto loadDone=SDL_GetTicksNS();
    const bool rangeBenchmark=benchmark && reader.choose;
    std::vector<double> timings;
    Recorder recorder;
    recorder.session=&audioSession;
    Batch batch;
    std::unique_ptr<Batch> markedBatch;
#ifdef TAPEMZ_UI_PROBE
    if (testing && SDL_getenv("TAPEMZ_BATCH_WRITE") && SDL_getenv("TAPEMZ_BATCH_DIR")) {
        batch.paths.emplace_back(SDL_getenv("TAPEMZ_BATCH_WRITE"));
        if (SDL_getenv("TAPEMZ_BATCH_DECODE")) batch.setFormat(7);
        if (SDL_getenv("TAPEMZ_BATCH_SIDE")) SDL_strlcpy(batch.pattern,"{index}-{side}-{stem}",sizeof batch.pattern);
        batch.folder=SDL_getenv("TAPEMZ_BATCH_DIR");
    }
    if (testing && SDL_getenv("TAPEMZ_EXTRACT_ONE")) prefs.saveDir=SDL_getenv("TAPEMZ_EXTRACT_ONE");
    if (testing && SDL_getenv("TAPEMZ_EXTRACT_ROWS")) {
        batch.folder=SDL_getenv("TAPEMZ_EXTRACT_ROWS");
        batch.paths={"retained.mzf"};
    }
    if (testing && SDL_getenv("TAPEMZ_COLLECTION")) batch.paths.push_back(SDL_getenv("TAPEMZ_COLLECTION"));
#endif
    Selection selection;
    BasicImport basicImport;
    std::vector<std::string> dropped;
    uint64_t selectionHost=0,dropHost=0;
    // Převod kořenových oken z posledního vykresleného snímku na živé dokumenty.
    std::map<ImGuiID,uint64_t> paneRoots;
    // ID SDL rozlišuje samostatné viewporty. Ve společném okně, například
    // na Waylandu, má přednost nejvýše vykreslený dokument pod bodem přetažení.
    auto dropTarget=[&](const SDL_DropEvent &drop) {
        if (drop.windowID==SDL_GetWindowID(window) && panes.size()>1 &&
            !(ui::GetIO().ConfigFlags&ImGuiConfigFlags_ViewportsEnable)) {
            const auto &order=ui::GetCurrentContext()->Windows;
            const ImVec2 point(drop.x,drop.y);
            for (int i=order.Size-1;i>=0;--i) {
                const auto *root=order[i];
                if (!root->Active || root->Hidden || !root->OuterRectClipped.Contains(point)) continue;
                auto found=paneRoots.find(root->ID);
                if (found!=paneRoots.end() && panes.count(found->second)) return found->second;
            }
        }
        for (auto [host,id]:panes) if (id==drop.windowID) return host;
        return focus;
    };
    auto preparePut=[&](Tape &dst,unsigned before,bool fromDrop) {
        selectionHost=dst.host;
        selection.owner=dst.identity;
        selection.version=dst.version;
        selection.destination=dst.filename();
        selection.format=dst.doc->format;
        selection.put.capture(*dst.doc,before);
        selection.atEnd=before==dst.doc->count;
        selection.fromDrop=fromDrop;
    };
    auto receive=[&](std::vector<std::string> files,uint64_t host) {
        if (files.empty()) return;
        if (files.size()==1) manager.open(files.front(),host);
        else {
            if (!tapes.empty()) {
                tapes[active]->tools.autoplay=false;
                tapes[active]->tools.deck.pause();
            }
            selectionHost=host;
            selection.files.swap(files);
        }
    };
    batch.options.profile.clear();
    if (smoke && SDL_getenv("TAPEMZ_SELECTION") && argc>3) selection.files.assign(argv+2,argv+argc);
#ifdef TAPEMZ_UI_PROBE
    if (testing && SDL_getenv("TAPEMZ_JOIN") && !SDL_strcmp(SDL_getenv("TAPEMZ_JOIN"),"MZT"))
        selection.format=TAPE_MZF;
#endif
    bool batchPanel = false;
    bool running = true, closing = false, recordPanel = false;
    bool farewell=false; // Předvolby uložit nešlo, program skončí po potvrzení chyby.
    /* Uloží předvolby těsně před ukončením. Vrátí true, když program může hned skončit.
     * Při neúspěchu ohlásí chybu hlavnímu oknu a ukončení dokončí až potvrzení. Podruhé už neukládá. */
    auto savePrefs=[&]() {
        if (smoke || farewell || !settingsValid || syncPrefs.exchange(settings,prefs,true)) return true;
        farewell=true;
        exiting=closing=false;
        fail(0,Operation::Settings,_("Cannot save desktop settings."),settings);
        return false;
    };
    TapeSwitcher switcher;
    bool popupActive=false;
    int frame = 0;
    uint64_t originalSaved=0;
    SDL_DisplayID arrangeDisplay=0;
    bool resetLayout=false;
    auto displays=displaySlots();
    Uint64 checkDisplaysAt=0;
    bool testRemoval=false;
    const bool x11=!SDL_strcmp(SDL_GetCurrentVideoDriver(),"x11");
    desktop::X11Drag mouseDrag;
    desktop::X11Input x11Input;
    desktop::TextInput textInput;
    bool correctMods=x11;
#ifdef TAPEMZ_UI_PROBE
    if (testing && SDL_getenv("TAPEMZ_KEY_UP")) correctMods=true;
#endif
    SDL_WindowID dragWindow=0;
    bool dragPayload=false;
    ImVec2 dragPoint;
#ifdef TAPEMZ_UI_PROBE
    bool privateSettingsVisible=false;
    bool skipRelease=!smoke && SDL_getenv("TAPEMZ_TEST_LOST_RELEASE") && SDL_getenv("TAPEMZ_CONFIG_DIR") &&
                     *SDL_getenv("TAPEMZ_CONFIG_DIR") && x11;
#endif
#ifdef TAPEMZ_UI_PROBE
    const ProbeContext probe{window, tapes, active, panes, focus, requests, reader, writer, readerHost, linking, selection,
        basicImport, batch, markedBatch, batchPanel, switcher, prefs, settings, syncPrefs, dialogSettings, audioSession,
        popupActive, scale, appliedScale, frame, running, error,
        [&](const std::string &path,uint64_t host) { manager.open(path,host); }, [&] { return manager.newPane(); },
        [&](uint64_t host) { return manager.indexFor(host); }, [&](bool wait) { manager.pump(wait); },
        [&](Tape &t,const Batch::Location &location) { manager.locate(t,location); },
        closeReadTest, switchTest, pickTest, dragTest, watchTest, groupTest, clipboardTest, testing, innerDrop};
#endif
    while (running) {
        inbox.poll();
        const auto frameStart=benchmark ? SDL_GetTicksNS() : 0;
        bool paneCloseRequested=false;
        SDL_Event event;
#ifdef TAPEMZ_UI_PROBE
        if (testing && SDL_getenv("TAPEMZ_KEY_UP") && (frame==3 || frame==7 || frame==11)) {
            SDL_Event key{};
            key.type=frame==7 ? SDL_EVENT_KEY_UP : SDL_EVENT_KEY_DOWN;
            key.key.windowID=frame==3 ? SDL_GetWindowID(window) : UINT32_MAX;
            key.key.key=SDLK_LCTRL;
            key.key.scancode=SDL_SCANCODE_LCTRL;
            key.key.down=frame!=7;
            // GNOME při uvolnění někdy hlásí obě strany Ctrl jako stále držené.
            key.key.mod=key.key.down ? SDL_KMOD_LCTRL : SDL_KMOD_CTRL;
            if (!SDL_PushEvent(&key)) { error="GUI probe: cannot queue Ctrl"; break; }
        }
        if (pickTest && frame>=94 && frame<=103 && !probeCopyKeys(frame,panes.count(1) ? panes.at(1) : 0)) {
            error="GUI probe: cannot send copy shortcut to the secondary window";
            break;
        }
#endif
        audioSession.monitor.checkDefault(); // Změnu výchozího výstupu systému SDL událostí nehlásí.
        while (SDL_PollEvent(&event)) {
#ifdef TAPEMZ_UI_PROBE
            // Neaktivní plocha Win32 nemá okno v popředí. Test míří jen do hlavního okna.
            if (SDL_getenv("TAPEMZ_PRIVATE_KEY") && (event.type==SDL_EVENT_KEY_DOWN || event.type==SDL_EVENT_KEY_UP) &&
                !event.key.windowID) event.key.windowID=SDL_GetWindowID(window);
            if (skipRelease && event.type==SDL_EVENT_MOUSE_BUTTON_UP && event.button.button==SDL_BUTTON_LEFT) {
                skipRelease=false;
                SDL_SaveFile((settings+".skipped").c_str(),"1",1);
                continue;
            }
#endif
            // Backend zahodí událost z již zrušeného viewportu. Uvolnění patří celé
            // instanci, nový stisk z neznámého okna naopak nikdy nepřebíráme.
            if (correctMods && (event.type==SDL_EVENT_KEY_UP || event.type==SDL_EVENT_KEY_DOWN) &&
                (event.type==SDL_EVENT_KEY_UP || ui::FindViewportByPlatformHandle((void*)(uintptr_t)event.key.windowID)))
                x11Input.modifiers(event.key);
            if (ImGui_ImplSDL3_ProcessEvent(&event)) {
                if (x11) mouseDrag.track(event);
            } else if (event.type==SDL_EVENT_KEY_UP) {
                event.key.windowID=SDL_GetWindowID(window);
                ImGui_ImplSDL3_ProcessEvent(&event);
            }
            // Systém může při jediné změně topologie postupně přihlásit několik výstupů.
            if ((event.type>=SDL_EVENT_DISPLAY_FIRST && event.type<=SDL_EVENT_DISPLAY_LAST) ||
                event.type==SDL_EVENT_WINDOW_RESTORED)
                checkDisplaysAt=SDL_GetTicks()+(windowsTest ? 0 : 180);
            if (event.type == SDL_EVENT_QUIT || (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
                event.window.windowID==SDL_GetWindowID(window))) exiting = true;
            if (event.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID!=SDL_GetWindowID(window))
                paneCloseRequested=true;
            recorder.handleEvent(event);
            audioSession.probe.handleEvent(event);
            audioSession.monitor.handleEvent(event);
            audio::handleSettingsEvent(event,audioSession);
            if (event.type==SDL_EVENT_AUDIO_DEVICE_REMOVED && !event.adevice.recording)
                for (auto &t:tapes) t->tools.deck.handleEvent(event);
            // Puštění bez okna posílá macOS pro soubory na ikoně, každý s vlastním začátkem a koncem.
            // Čekají ve frontě i pod dotazem, puštění do okna se pod ním naopak zahodí.
            if (event.type>=SDL_EVENT_DROP_FILE && event.type<=SDL_EVENT_DROP_POSITION && !event.drop.windowID) {
                if (event.type==SDL_EVENT_DROP_FILE && !inbox.add(event.drop.data))
                    fail(focus,Operation::Open,_("Cannot open the data file."));
                continue;
            }
            // Most GNOME může ukončit tah prázdnou dávkou a teprve pak poslat cestu bez polohy.
            if (event.type==SDL_EVENT_DROP_POSITION) {
                dragWindow=event.drop.windowID;
                dragPoint={event.drop.x,event.drop.y};
            } else if (event.type==SDL_EVENT_DROP_FILE || event.type==SDL_EVENT_DROP_TEXT ||
                       event.type==SDL_EVENT_DROP_COMPLETE) {
                if (event.type!=SDL_EVENT_DROP_COMPLETE) {
                    dragPayload=true;
                    if (event.drop.x || event.drop.y) {
                        dragWindow=event.drop.windowID;
                        dragPoint={event.drop.x,event.drop.y};
                    }
                } else {
                    if (dragWindow && event.drop.windowID==dragWindow && !event.drop.x && !event.drop.y) {
                        event.drop.x=dragPoint.x;
                        event.drop.y=dragPoint.y;
                    }
                    if (dragPayload) dragWindow=0;
                    dragPayload=false;
                }
            }
            if (event.type==SDL_EVENT_DROP_BEGIN) {
                dropped.clear();
                for (auto &t:tapes) t->fileRows.hover.reset();
                dropHost=focus;
            }
            if ((event.type==SDL_EVENT_DROP_BEGIN || event.type==SDL_EVENT_DROP_POSITION ||
                 event.type==SDL_EVENT_DROP_COMPLETE) && !closing && !popupActive && !browserActive()) {
                auto host=dropTarget(event.drop);
                if (host!=dropHost) {
                    auto previous=manager.indexFor(dropHost);
                    if (previous<tapes.size()) tapes[previous]->fileRows.hover.reset();
                }
                dropHost=focus=host;
            }
            if (event.type==SDL_EVENT_DROP_POSITION && !popupActive && !browserActive() && !closing &&
                panes.count(dropHost) && panes.at(dropHost)==event.drop.windowID) {
                auto i=manager.indexFor(dropHost);
                if (i<tapes.size()) tapes[i]->fileRows.hover=ImVec2(event.drop.x,event.drop.y);
            }
            if ((!popupActive || batchPanel) && !browserActive() && !recordPanel && !closing && !exiting && selection.files.empty() &&
                (event.type==SDL_EVENT_DROP_FILE || event.type==SDL_EVENT_DROP_TEXT) && event.drop.data) {
                auto accept=[&](std::string path) {
                    if (!batchPanel) dropped.emplace_back(std::move(path));
                    else if (!markedBatch && !batch.update() && batch.items.empty() && batch.collection.files.empty())
                        batch.paths.emplace_back(std::move(path));
                };
                if (event.type==SDL_EVENT_DROP_FILE) accept(event.drop.data);
                else {
                    std::string_view text(event.drop.data);
                    while (!text.empty()) {
                        auto end=text.find_first_of("\r\n");
                        auto path=desktop::droppedPath(text.substr(0,end));
                        if (!path.empty()) accept(std::move(path));
                        if (end==text.npos) break;
                        text.remove_prefix(end+1);
                    }
                }
            }
            if (event.type==SDL_EVENT_DROP_COMPLETE) {
                for (auto &t:tapes) t->fileRows.hover.reset();
                if (selection.files.empty() && !exiting && !dropped.empty()) {
                    auto i=manager.indexFor(dropHost);
                    const bool programs=std::all_of(dropped.begin(),dropped.end(),[](auto &path) {
                        auto ext=std::strrchr(path.c_str(),'.');
                        return ext && (!SDL_strcasecmp(ext,".mzf") || !SDL_strcasecmp(ext,".m12") ||
                                       !SDL_strcasecmp(ext,".mzt"));
                    });
                    if (programs && i<tapes.size() && panes.count(dropHost) && panes.at(dropHost)==event.drop.windowID) {
                        auto &dst=*tapes[i];
                        auto before=dst.fileRows.hit({event.drop.x,event.drop.y},dst.version);
                        if (before && dst.reorderable() && !dst.tools.future.valid()) {
                            preparePut(dst,*before,true);
                            selection.files.swap(dropped);
                        }
                    }
                    if (!dropped.empty()) receive(std::move(dropped),dropHost);
                }
                dropped.clear();
            }
        }
        auto picked=flow.take();
        bool busy=picked.busy;
        if (!picked.path.empty()) {
            if (picked.record) {
                if (!exiting) recorder.begin(picked.path);
            } else if (!picked.output.empty()) flow.write(std::move(picked));
            else if (picked.owner) {
                for (auto &item : tapes) if (item->identity == picked.owner) {
                    const auto problem=loadLabels(picked.path,*item);
                    fail(item->host,Operation::Labels,problem,picked.path);
                    if (problem.empty()) feedback.ok(item->host,Operation::Labels);
                    break;
                }
            } else if (!picked.more.empty()) {
                picked.more.insert(picked.more.begin(),picked.path);
                if (selection.files.empty()) receive(std::move(picked.more),picked.host);
                else fail(picked.host,Operation::Open,_("Finish the current file selection first."));
            } else manager.open(picked.path,picked.host,false,std::move(picked.previous));
        }
        flow.finish();
        busy=busy || writer.busy() || browserActive() || bool(linking);
        if (!exiting) flow.exit={};
        if (exiting && !flow.exit.all && browserActive() && !batchPanel && !recordPanel) exiting=false;
        if (exiting) {
            requests.clear();
            reader.cancel=true;
        }
        // Zavření přes SDL vyhodnotí až Begin příslušného viewportu. Pozdní výsledek převezmeme potom.
        if (exiting || (!paneCloseRequested && !popupActive && !closing && !recordPanel && !batchPanel && selection.files.empty() && !busy)) {
            std::string forwarded;
            if (!exiting && !reader.busy() && !reader.choose && requests.empty() && inbox.take(forwarded))
                manager.receive(forwarded);
            manager.pump(false);
        }
        if (exiting && recorder.job.valid()) recorder.stop = true;
        if (recorder.poll()) {
            recordPanel = false;
            if (!exiting && recorder.frames) manager.open(recorder.path,focus);
            if (!recorder.error.empty()) {
                fail(focus,Operation::Record,recorder.error,recorder.path);
                recorder.error.clear();
                exiting = false;
            }
        }
        if (!batchPanel) markedBatch.reset();
        auto &activeBatch=markedBatch ? *markedBatch : batch;
        bool batchBusy = activeBatch.update();
        if (exiting && batchBusy) activeBatch.progress.cancel = true;
        if (exiting && !reader.busy() && selection.files.empty() && !busy && !closing && !recorder.job.valid() && !batchBusy) {
            batchPanel = false;
            recordPanel = false;
            recorder.closeDialog();
            const auto step=flow.leave(window);
            if (step==SaveFlow::Leave::Quit) {
                if (savePrefs()) break;
            } else if (step==SaveFlow::Leave::Ask) closing=true;
        }
        // Polohu hlavního okna řídí SDL, polohu dalších viewportů zadáme před Begin.
        std::map<uint64_t,WindowRect> placement;
        if (arrangeDisplay || (checkDisplaysAt && SDL_GetTicks()>=checkDisplaysAt &&
                               (windowsTest || !(SDL_GetMouseState(nullptr,nullptr)&SDL_BUTTON_LMASK)))) {
            checkDisplaysAt=0;
            displays=displaySlots();
            if (resetLayout && arrangeDisplay) {
                prefs.layout.clear();
                prefs.inspectorWidths.clear();
                prefs.inspector=true;
                for (auto &item:tapes) item->showInspector=true;
            }
            if (ui::GetIO().ConfigFlags&ImGuiConfigFlags_ViewportsEnable)
                placement=placeWindows(panes,arrangeDisplay,resetLayout,testRemoval);
            else if (arrangeDisplay) {
                // Bez dalších oken SDL patří souřadnice pracovní ploše hlavního viewportu.
                const auto vp=ui::GetMainViewport();
                WindowRect area{int(vp->WorkPos.x),int(vp->WorkPos.y),int(vp->WorkSize.x),int(vp->WorkSize.y)};
                unsigned rank=0;
                for (auto [host,id]:panes) if (host) {
                    const int offset=28*(1+rank++%5);
                    placement.emplace(host,innerRect(area,offset));
                }
            }
            resetLayout=false;
            arrangeDisplay=0;
            testRemoval=false;
        }
        if (!smoke) {
            scale=desktop::windowScale(window);
            auto flags=SDL_GetWindowFlags(window);
            if (!(flags&SDL_WINDOW_MINIMIZED)) {
                prefs.maximized=(flags&SDL_WINDOW_MAXIMIZED)!=0;
                if (!prefs.maximized) {
                    int width=0,height=0;
                    if (SDL_GetWindowSize(window,&width,&height) && width>=800 && height>=560) {
                        prefs.width=width;
                        prefs.height=height;
                        WindowRect rect{0,0,width,height};
                        if (SDL_GetWindowPosition(window,&rect.x,&rect.y) && rect.valid())
                            prefs.layout[0]=rect;
                    }
                }
            }
        }
        applyScale(scale);
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        if (x11) {
            mouseDrag.reconcile(window);
            x11Input.positions();
        }
#ifdef TAPEMZ_UI_PROBE
        if (testing && !watchTest) probeFrame(frame);
        if (switchTest) probeSwitch(frame);
        if (dragTest) probeDrag(frame);
        if (pickTest) probePick(frame);
#endif
        if (windowsTest && (frame==9 || frame==10))
            ui::GetIO().AddKeyEvent(ImGuiKey_Escape,frame==9);
        question::beforeFrame();
        ui::NewFrame();
#ifdef TAPEMZ_UI_PROBE
        const bool probeTitle=testing && frame==2 && SDL_getenv("TAPEMZ_KEY_UP");
        if (probeTitle) {
            ui::FocusWindow(nullptr);
            ui::GetMainViewport()->Flags|=ImGuiViewportFlags_IsFocused;
        }
#endif
        // Klik na systémový titulek či Alt+Tab může nechat ImGui bez cíle klávesnice.
        if (!GImGui->NavWindow && GImGui->OpenPopupStack.empty() && !browserActive() &&
            (ui::GetMainViewport()->Flags&ImGuiViewportFlags_IsFocused)) {
            if (auto mainPane=ui::FindWindowByName("TapeMZ!"))
                ui::FocusWindow(mainPane,ImGuiFocusRequestFlags_RestoreFocusedChild);
        }
#ifdef TAPEMZ_UI_PROBE
        if (probeTitle && (!GImGui->NavWindow || GImGui->NavWindow->RootWindow!=ui::FindWindowByName("TapeMZ!")))
            error="GUI probe: no keyboard focus after title activation";
        if (testing && !frame) {
            if (const char *folder=SDL_getenv("TAPEMZ_MANUAL")) {
                const auto path=manualPath(catalog);
                const auto expected=std::string("docs/")+folder+"/guide.html";
                if (path.size()<expected.size() || path.compare(path.size()-expected.size(),expected.size(),expected)!=0 ||
                    !manualPath("../en").empty() || !manualUri(catalog,"#fake").empty() ||
                    manualUri(catalog,manualTopic(Hex)).find(expected+"#hex")==std::string::npos)
                    error="GUI probe: wrong manual path";
                const char *expectedTitle=SDL_getenv("TAPEMZ_EXPECT");
                if (expectedTitle && SDL_strcmp(_("Settings"),expectedTitle))
                    error="GUI probe: manual and application language differ";
            }
            const char *check=SDL_getenv("TAPEMZ_GLYPHS");
            while (check && *check) {
                const auto c=SDL_StepUTF8(&check,nullptr);
                if (c>IM_UNICODE_CODEPOINT_MAX || !ui::GetFont()->IsGlyphInFont((ImWchar)c) ||
                    !ui_font_mono() || !ui_font_mono()->IsGlyphInFont((ImWchar)c)) {
                    error="GUI probe: missing catalog glyph, code point "+std::to_string(c);
                    break;
                }
            }
        }
#endif
        // Hotový výsledek převezmeme i u skryté pásky, jinak by dál vypadala zaneprázdněná.
        for (auto &item:tapes) item->collect();
        bool wantSwitcher=false;
        const char *helpTopic="";
        bool manual=false,help=false,keys=false,wantSettings=false,about=smoke && !frame && SDL_getenv("TAPEMZ_ABOUT");
        std::map<uint64_t,std::string> titles;
        // Snímek identifikátorů dovolí vytvořit a zavřít okno i uvnitř obsluhy nabídky.
        const auto snapshot=panes;
        const bool sharedViewport=!(ui::GetIO().ConfigFlags&ImGuiConfigFlags_ViewportsEnable);
        paneRoots.clear();
        std::map<uint64_t,float> scales;
        for (auto [host,native]:snapshot) {
            bool hadBrowser=browserActive();
            auto shownIndex=manager.indexFor(host);
            auto target=host && native ? SDL_GetWindowFromID(native) : window;
            int paneWidth=0,paneHeight=0;
            if (!target || !SDL_GetWindowSize(target,&paneWidth,&paneHeight)) target=window;
            if (sharedViewport && host) {
                if (auto inner=ui::FindWindowByName(("###tapemz-"+std::to_string(host)).c_str())) {
                    paneWidth=int(inner->Size.x);
                    paneHeight=int(inner->Size.y);
                }
            }
            const auto monitor=displays.find(SDL_GetDisplayForWindow(target));
            const unsigned displaySlot=monitor==displays.end() ? 0u : monitor->second;
            const auto slot=slots.at(host);
            if (!smoke && host && slot<=32 && target!=window &&
                !(SDL_GetWindowFlags(target)&(SDL_WINDOW_MINIMIZED|SDL_WINDOW_MAXIMIZED))) {
                WindowRect rect{0,0,paneWidth,paneHeight};
                if (SDL_GetWindowPosition(target,&rect.x,&rect.y) && rect.valid())
                    prefs.layout[slot]=rect;
            }
            float paneScale=target==window ? scale : desktop::windowScale(target);
            if (dragTest && host) paneScale=1.25f;
            scales[host]=paneScale;
            applyScale(paneScale);
            ui::PushFont(nullptr,UI_FONT_BASE);
            bool dense=paneWidth<48*ui::GetFontSize() || paneHeight<25*ui::GetFontSize();
            if (dense) {
                float u=ui::GetFontSize();
                ui::PushStyleVar(ImGuiStyleVar_FramePadding,{.45f*u,.24f*u});
                ui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{.4f*u,.25f*u});
                ui::PushStyleVar(ImGuiStyleVar_WindowPadding,{.5f*u,.5f*u});
                ui::PushStyleVar(ImGuiStyleVar_CellPadding,{.27f*u,.25f*u});
            }
            auto vp=ui::GetMainViewport();
            bool keep=true;
            auto flags=ImGuiWindowFlags_MenuBar|ImGuiWindowFlags_NoSavedSettings;
            std::string title="TapeMZ!";
            if (!host) {
                ui::SetNextWindowViewport(vp->ID);
                ui::SetNextWindowPos(vp->WorkPos);
                ui::SetNextWindowSize(vp->WorkSize);
                flags|=ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove;
                if (sharedViewport) flags|=ImGuiWindowFlags_NoBringToFrontOnFocus;
            } else {
                // Samostatný viewport vyžaduje jen dokument. Dialog v hlavním okně
                // může zůstat v jeho ploše a při zavření neztratí klávesnicový fokus.
                ImGuiWindowClass detached;
                detached.ViewportFlagsOverrideSet=ImGuiViewportFlags_NoAutoMerge;
                ui::SetNextWindowClass(&detached);
                if (shownIndex<tapes.size()) {
                    title+=" - ";
                    title+=tapes[shownIndex]->filename();
                    if (tapes[shownIndex]->unsaved()) title+=" *";
                }
                title+="###tapemz-"+std::to_string(host);
                float offset=px(28)*(1+(host-1)%5);
                if (placement.count(host)) {
                    const auto &rect=placement.at(host);
                    ui::SetNextWindowPos({float(rect.x),float(rect.y)});
                    ui::SetNextWindowSize({float(rect.w),float(rect.h)});
                } else if (!native) {
                    WindowRect rect{int(vp->WorkPos.x+offset),int(vp->WorkPos.y+offset),
                                    std::max(800,int(vp->WorkSize.x*.85f)),std::max(560,int(vp->WorkSize.y*.85f))};
                    if (!sharedViewport) {
                        if (prefs.layout.count(slot)) rect=prefs.layout.at(slot);
                        rect=rect.fit(workAreas(false));
                    } else {
                        // Ve sdíleném viewportu ponecháme dosažitelný titulek i spodní lištu.
                        rect=innerRect({int(vp->WorkPos.x),int(vp->WorkPos.y),
                                        int(vp->WorkSize.x),int(vp->WorkSize.y)},int(offset));
                    }
                    ui::SetNextWindowPos({float(rect.x),float(rect.y)},ImGuiCond_Once);
                    ui::SetNextWindowSize({float(rect.w),float(rect.h)},ImGuiCond_Once);
                }
                ui::SetNextWindowSizeConstraints({640,440},sharedViewport ?
                    ImVec2(std::max(640.f,vp->WorkSize.x),std::max(440.f,vp->WorkSize.y)) : ImVec2(FLT_MAX,FLT_MAX));
                flags|=ImGuiWindowFlags_NoCollapse;
            }
            if (raise==host) {
                // Fokus ImGui sám neobnoví minimalizované systémové okno.
                if (!smoke && native && target && SDL_GetWindowID(target)==native) {
                    if (SDL_GetWindowFlags(target)&SDL_WINDOW_MINIMIZED) SDL_RestoreWindow(target);
                    SDL_RaiseWindow(target);
                }
                ui::SetNextWindowFocus();
                raise=UINT64_MAX;
            }
            titles[host]=title;
            ui::PushStyleVar(ImGuiStyleVar_WindowPadding,{0,0});
            ui::Begin(title.c_str(),host ? &keep : nullptr,flags);
            if (sharedViewport && snapshot.size()>1) paneRoots.emplace(ui::GetCurrentWindow()->ID,host);
            if (host) {
                auto id=(SDL_WindowID)(uintptr_t)ui::GetWindowViewport()->PlatformHandle;
                if (id && id!=native && id!=SDL_GetWindowID(window)) {
#ifdef _WIN32
                    // Backend ImGui vytváří bezrámový viewport bez SDL_WINDOW_RESIZABLE.
                    // SDL pak při vnější změně rozměrů vrací původní velikost.
                    if (auto detached=SDL_GetWindowFromID(id)) {
                        SDL_SetWindowResizable(detached,true);
                        SDL_SetWindowMinimumSize(detached,640,440);
                    }
#endif
                    if (auto surface=SDL_LoadBMP((std::string(SDL_GetBasePath())+"tapemz.bmp").c_str())) {
                        SDL_SetWindowIcon(SDL_GetWindowFromID(id),surface);
                        SDL_DestroySurface(surface);
                    }
                }
                panes[host]=id;
            }
            if (!closing && !browserActive() && !ui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup) &&
                raise==UINT64_MAX && ui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
                focus=host;
                if (shownIndex<tapes.size()) active=shownIndex;
            }
            ui::PopStyleVar();
            std::vector<Feedback::Job> jobs;
            for (auto transfer : {&reader,&writer}) if (transfer->busy()) {
                bool writing=transfer==&writer;
                // Ukazatel čtení i jeho zrušení patří pouze oknu žadatele.
                if (!writing) {
                    if (reader.cancel) continue;
                    auto ownerHost=readerHost==UINT64_MAX ? uint64_t(0) : readerHost;
                    if (reader.owner) {
                        auto found=std::find_if(tapes.begin(),tapes.end(),[&](const auto &item) {
                            return item->identity==reader.owner;
                        });
                        if (found==tapes.end()) continue;
                        ownerHost=(*found)->host;
                    }
                    if (ownerHost!=host) continue;
                }
                const auto total=transfer->total.load();
                const auto done=std::min(transfer->done.load(),total);
                jobs.push_back({writing ? _("Writing and verifying") : _("Reading and indexing"),
                                writing ? _("Cancel save") : _("Cancel opening"),transfer->path,
                                total ? int(done*100.0/total) : -1,[&,transfer,writing]() {
                    transfer->cancel=true;
                    if (!writing && !reader.owner) manager.discardQueued(readerHost);
                }});
            }
            if (ui::Shortcut(ImGuiKey_F1)) {
                manual=true;
                if (shownIndex<tapes.size()) helpTopic=manualTopic(tapes[shownIndex]->panel);
            }
            if (ui::Shortcut(ImGuiMod_Shift|ImGuiKey_F1)) keys=true;
            help|=smoke && !frame && SDL_getenv("TAPEMZ_HELP");
            if (ui::Shortcut(ImGuiMod_Ctrl|ImGuiKey_Q)) exiting=true;
            if (ui::Shortcut(ImGuiMod_Ctrl|ImGuiKey_B)) batchPanel=true;
            wantSettings|=ui::Shortcut(ImGuiMod_Ctrl|ImGuiKey_Comma) ||
                              (smoke && !frame && SDL_getenv("TAPEMZ_SETTINGS"));
            if (!tapes.empty() && ui::Shortcut(ImGuiMod_Ctrl|ImGuiKey_P)) wantSwitcher=true;
            bool duplicate=ui::Shortcut(ImGuiMod_Ctrl|ImGuiMod_Shift|ImGuiKey_N);
            bool wantWindow=ui::Shortcut(ImGuiMod_Ctrl|ImGuiKey_N);
            bool wantNew=ui::Shortcut(ImGuiMod_Ctrl|ImGuiMod_Shift|ImGuiKey_T);
            bool wantClose=ui::Shortcut(ImGuiMod_Ctrl|ImGuiKey_W);
            bool wantOpen=ui::Shortcut(ImGuiMod_Ctrl|ImGuiKey_O);
            Tape *doc=shownIndex>=tapes.size() ? nullptr : tapes[shownIndex].get();
            bool canEdit=doc && !doc->tools.future.valid() && doc->doc->format!=TAPE_RAW;
            const bool reloading=doc && reader.owner==doc->identity;
            bool canReload=canEdit && !busy && !reader.busy() && !reader.choose && requests.empty() &&
                           !closing && !exiting && !doc->diskHash.empty() && doc->doc->format!=TAPE_WAV;
            bool wantReload=canReload && ui::Shortcut(ImGuiKey_F5);
            bool canSave=!busy && !reloading && canEdit && (doc->doc->format!=TAPE_WAV || !doc->tools.deck.signal.data.empty());
            bool original=canSave && !doc->diskHash.empty() && doc->doc->format!=TAPE_WAV;
            bool saveEnabled=canSave && (!original || doc->unsaved());
            bool wantSave=ui::Shortcut(ImGuiMod_Ctrl|ImGuiKey_S);
            bool wantSaveAs=ui::Shortcut(ImGuiMod_Ctrl|ImGuiMod_Shift|ImGuiKey_S);
            // Windows hlásí AltGr jako Ctrl s pravým Altem. Znak nesmí otevřít prohlížeč.
            bool wantCopy=ui::Shortcut(ImGuiMod_Ctrl|ImGuiMod_Alt|ImGuiKey_S) &&
                          ui::IsKeyDown(ImGuiKey_LeftAlt) && !ui::IsKeyDown(ImGuiKey_RightAlt);
            if (doc && doc->deferred!=Tape::Deferred::None && !doc->editor.committing()) {
                const auto next=std::exchange(doc->deferred,Tape::Deferred::None);
                if (!doc->pending()) {
                    wantSave|=next==Tape::Deferred::Save;
                    wantSaveAs|=next==Tape::Deferred::SaveAs;
                    wantCopy|=next==Tape::Deferred::Copy;
                    if (next==Tape::Deferred::CloseOriginal) saveOriginal(*doc,true);
                    if (next==Tape::Deferred::CloseAs) save_revision(window,*doc,true);
                }
            }
            const bool canPrint=doc && doc->doc->count && doc->doc->format!=TAPE_WAV && doc->doc->format!=TAPE_RAW && !busy;
            const bool canDisassemble=doc && doc->doc->format!=TAPE_WAV && !busy;
            bool listBasic=canDisassemble && ui::Shortcut(ImGuiMod_Ctrl|ImGuiMod_Shift|ImGuiKey_L);
            bool disassemble=canDisassemble && ui::Shortcut(ImGuiMod_Ctrl|ImGuiMod_Shift|ImGuiKey_D);
            bool print=canPrint && ui::Shortcut(ImGuiMod_Ctrl|ImGuiMod_Shift|ImGuiKey_P);
            int toolbarHistory=0;
            if (ui::BeginMenuBar()) {
                if (ui::BeginMenu(_("File"))) {
                    wantWindow|=ui::MenuItem(_("New Window"),desktop::shortcutText("Ctrl+N").c_str());
                    wantNew|=ui::MenuItem(_("New Tape..."),desktop::shortcutText("Ctrl+Shift+T").c_str());
                    wantOpen|=ui::MenuItem(_("Open Tape..."),desktop::shortcutText("Ctrl+O").c_str());
                    if (ui::BeginMenu(_("Open Recent"))) {
                        std::string selected;
                        for (size_t i=0;i<prefs.recent.size();++i) {
                            ui::PushID((int)i);
                            auto &file=prefs.recent[i];
                            if (ui::SmallButton("...")) {
                                browse(window,host,file);
                                ui::CloseCurrentPopup();
                            }
                            if (ui::IsItemHovered()) ui::SetTooltip("%s\n%s",_("Locate file..."),file.c_str());
                            ui::SameLine();
                            if (tapeui::literalChoice(prefs.recentLabel(i).c_str())) selected=file;
                            if (ui::IsItemHovered()) ui::SetTooltip("%s\n%s",file.c_str(),_("Shift+click to open in a new window"));
                            ui::PopID();
                        }
                        if (!selected.empty()) manager.open(selected,ui::GetIO().KeyShift ? UINT64_MAX : host);
                        if (prefs.recent.empty()) controls::secondary("%s",_("No recent files"));
                        if (!prefs.recent.empty() || !prefs.folders.empty()) ui::Separator();
                        if (!prefs.recent.empty() && ui::MenuItem(_("Clear recent files"))) prefs.recent.clear();
                        if ((!prefs.folders.empty() || !prefs.openDir.empty() || !prefs.saveDir.empty()) &&
                            ui::MenuItem(_("Clear recent folders"))) {
                            prefs.folders.clear();
                            prefs.openDir.clear();
                            prefs.saveDir.clear();
                        }
                        ui::EndMenu();
                    }
                    wantReload|=ui::MenuItem(_("Reload from disk"),"F5",false,canReload);
                    if (ui::MenuItem(_("Record audio..."),desktop::shortcutText("Ctrl+R").c_str())) recordPanel=true;
                    ui::Separator();
                    wantSave|=ui::MenuItem(_("Save"),desktop::shortcutText("Ctrl+S").c_str(),false,saveEnabled);
                    wantSaveAs|=ui::MenuItem(_("Save As..."),desktop::shortcutText("Ctrl+Shift+S").c_str(),false,canSave);
                    wantCopy|=ui::MenuItem(_("Save Copy As..."),desktop::shortcutText("Ctrl+LAlt+S").c_str(),false,canSave);
                    ui::Separator();
                    if (ui::MenuItem(_("Export..."),desktop::shortcutText("Ctrl+8").c_str(),false,doc!=nullptr)) doc->show(Export);
                    print|=ui::MenuItem(_("Cassette labels..."),desktop::shortcutText("Ctrl+Shift+P").c_str(),false,canPrint);
                    if (ui::MenuItem(_("Batch conversion..."),desktop::shortcutText("Ctrl+B").c_str())) batchPanel=true;
                    ui::Separator();
                    wantClose|=ui::MenuItem(_("Close Tape"),desktop::shortcutText("Ctrl+W").c_str(),false,doc!=nullptr);
                    ui::Separator();
                    wantSettings|=ui::MenuItem(_("Settings..."),desktop::shortcutText("Ctrl+,").c_str());
                    ui::Separator();
                    duplicate|=ui::MenuItem(_("Duplicate Process"),desktop::shortcutText("Ctrl+Shift+N").c_str());
                    if (ui::MenuItem(_("Exit"),desktop::shortcutText("Ctrl+Q").c_str())) exiting=true;
                    ui::EndMenu();
                }
                if (ui::BeginMenu(_("View"))) {
                    wantSwitcher|=ui::MenuItem(_("Switch tape"),desktop::shortcutText("Ctrl+P").c_str(),false,!tapes.empty());
                    if (doc && ui::MenuItem(host ? _("Return to Main Window") : _("Move to New Window"))) {
                        doc->host=host ? 0 : manager.newPane();
                        if (host) {
                            manager.retirePane(host);
                            raise=0;
                        }
                        manager.activate(shownIndex);
                    }
                    if (doc) {
                        const char *names[]={_("Info"),_("Records / Blocks"),_("Hexdump"),_("Report"),_("Signal"),
                            _("Export"),_("Recovery"),_("Edit"),_("Emulator"),_("Compare"),_("Control flow")};
                        auto f=doc->doc->format;
                        for (const auto &[i,key,label]:panelKeys) {
                            const bool usable=!((i==Flow && f!=TAPE_TZX && f!=TAPE_TMZ) || (i==Machine && f==TAPE_RAW) ||
                                                (i==Recovery && f!=TAPE_WAV) || (i==Edit && f==TAPE_WAV));
                            if (ui::MenuItem(names[i],desktop::shortcutText(label).c_str(),doc->panel==i,usable)) doc->show(i);
                        }
                        ui::Separator();
                        listBasic|=ui::MenuItem(_("BASIC listing (1Z-016)"),desktop::shortcutText("Ctrl+Shift+L").c_str(),false,canDisassemble);
                        disassemble|=ui::MenuItem(_("Z80 disassembly"),desktop::shortcutText("Ctrl+Shift+D").c_str(),false,canDisassemble);
                        if (paneWidth>=px(916) && ui::MenuItem(_("Inspector"),nullptr,&doc->showInspector))
                            prefs.inspector=doc->showInspector;
                        if (ui::MenuItem(_("Reset inspector widths on this display")))
                            for (unsigned i=0;i<3;++i) prefs.inspectorWidths.erase(3*displaySlot+i);
                        ui::Separator();
                    }
                    if (ui::MenuItem(_("Arrange windows on this display"),nullptr,false,panes.size()>1 &&
                                     (ui::GetIO().ConfigFlags&ImGuiConfigFlags_ViewportsEnable)))
                        arrangeDisplay=SDL_GetDisplayForWindow(target);
                    if (ui::MenuItem(_("Reset layout"))) {
                        arrangeDisplay=SDL_GetDisplayForWindow(target);
                        resetLayout=true;
                    }
                    if (ui::MenuItem(_("Reset window size and scale"))) {
                        prefs.zoom=100;
                        if (sharedViewport && host) {
                            const auto rect=innerRect({int(vp->WorkPos.x),int(vp->WorkPos.y),
                                                       int(vp->WorkSize.x),int(vp->WorkSize.y)},28);
                            ui::SetWindowSize(title.c_str(),{float(rect.w),float(rect.h)});
                            ui::SetWindowPos(title.c_str(),{float(rect.x),float(rect.y)});
                        } else {
                            SDL_RestoreWindow(target);
                            SDL_Rect area{};
                            if (SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(target),&area))
                                SDL_SetWindowSize(target,std::min(area.w,(int)(1280*paneScale)),std::min(area.h-48,(int)(800*paneScale)));
                        }
                    }
                    ui::EndMenu();
                }
                if (ui::BeginMenu(_("Help"))) {
                    if (ui::MenuItem(_("User Manual"),"F1")) {
                        manual=true;
                        if (doc) helpTopic=manualTopic(doc->panel);
                    }
                    keys|=ui::MenuItem(_("Keyboard Shortcuts..."),"Shift+F1");
                    ui::Separator();
                    for (const bool issues:{false,true})
                        if (ui::MenuItem(issues ? _("Report a Bug") : _("Project Website")) && !openProject(issues))
                            feedback.note(host,Tone::Failed,SDL_GetError());
                    ui::Separator();
                    about|=ui::MenuItem(_("About TapeMZ!..."));
                    ui::EndMenu();
                }
                ui::EndMenuBar();
            }
            if (doc) {
                printSheet(window,*doc,tapes,print);
                doc->code.draw(*doc,disassemble,listBasic,ui_font_mono());
                if (doc->code.jump) {
                    const auto pos=doc->code.jump;
                    doc->show(Hex);
                    doc->whole=false;
                    doc->code.jump=pos;
                }
                if (!doc->code.output.empty()) {
                    save_as(window,doc->code.basic ? "basic.txt" : "z80.txt",doc->code.output);
                    doc->code.output.clear();
                }
            }
            const float barY=ui::GetCursorPosY();
            const float barWidth=ui::GetWindowWidth();
            const bool mini=barWidth<px(660);
            const auto bar=ui::GetCursorScreenPos();
            auto dl=ui::GetWindowDrawList();
            dl->AddRectFilled(bar,{bar.x+barWidth,bar.y+px(40)},UI_COL_CARD);
            dl->AddLine({bar.x,bar.y+px(39)},{bar.x+barWidth,bar.y+px(39)},UI_COL_BORDER);
            ui::SetCursorPos({px(12),barY+px(6)});
            wantOpen|=tool("\uE247",_("Open"),true,mini,desktop::shortcutText("Ctrl+O").c_str());
#ifdef TAPEMZ_UI_PROBE
            if (ui::IsItemFocused()) welcomeFocus|=1;
#endif
            ui::SameLine();
            wantSave|=tool("\uE14D",_("Save"),saveEnabled,mini,desktop::shortcutText("Ctrl+S").c_str(),canSave ? _("No unsaved changes.") : nullptr);
            ui::SameLine();
            wantReload|=tool("\uE148",_("Reload from disk"),canReload,true,"F5");
#ifdef TAPEMZ_UI_PROBE
            probeItem("reloadButton");
#endif
            if (doc) {
                bool startReload=wantReload;
                if (wantReload && (doc->unsaved() || doc->canTravel(false) || doc->canTravel(true) ||
                                   doc->panel==Edit || doc->panel==Flow)) {
                    doc->askReload=true;
                    startReload=false;
                }
                if (question::reload(doc->askReload,doc->path)) {
                    startReload=canReload;
                    doc->askReload=!canReload; // Souběžná práce ještě neskončila, souhlas by se ztratil.
                }
#ifdef TAPEMZ_UI_PROBE
                if (doc->askReload) probeDialog("confirmReload");
#endif
                if (startReload && canReload) {
                    reader.owner=doc->identity;
                    reader.version=doc->version;
                    if (!reader.start(doc->path)) {
                        reader.owner=reader.version=0;
                        fail(host,Operation::Reload,reader.error,doc->path);
                    }
                }
            }
            if (canSave && (wantSave || wantSaveAs || wantCopy) && doc->pending()) {
                doc->applyDraft(wantSaveAs ? Tape::Deferred::SaveAs : wantCopy ? Tape::Deferred::Copy : Tape::Deferred::Save);
                wantSave=wantSaveAs=wantCopy=false;
            }
            if (canSave && (wantSaveAs || wantCopy || (wantSave && !original)))
                save_revision(window,*doc,false,wantCopy);
#ifdef TAPEMZ_UI_PROBE
            // Sonda potvrzuje obě větve pouze pro aktivní dokument schopný zápisu.
            if (SDL_getenv("TAPEMZ_PRIVATE_KEY") && canSave && ui::IsKeyPressed(ImGuiKey_S)) {
                if (ui::IsKeyDown(ImGuiKey_RightAlt) && !wantCopy && !browserActive())
                    SDL_SaveFile((settings+".altgr").c_str(),"1",1);
                if (ui::IsKeyDown(ImGuiKey_LeftAlt) && wantCopy && browserActive())
                    SDL_SaveFile((settings+".copy").c_str(),"1",1);
            }
#endif
            if (doc) {
                if (wantSave && original && saveEnabled) saveOriginal(*doc);
                auto &changed=doc->changedOnDisk;
                const auto answer=question::changed(changed.ask,doc->path);
                if (answer==question::Changed::SaveAs) {
                    save_revision(window,*doc,changed.close);
                    if (changed.exit) flow.resumeExit(*doc);
                }
                if (answer==question::Changed::Overwrite && saveOriginal(*doc,changed.close,true) && changed.exit)
                    flow.resumeExit(*doc);
            }
            ui::SameLine();
            if (tool("\uE2A1",_("Undo"),canEdit && doc->canTravel(false),true,desktop::shortcutText("Ctrl+Z").c_str(),_("Nothing to undo."))) toolbarHistory=-1;
            if (!mini) {
                ui::SameLine();
                if (tool("\uE2A0",_("Redo"),canEdit && doc->canTravel(true),true,desktop::shortcutText("Ctrl+Y").c_str(),_("Nothing to redo."))) toolbarHistory=1;
            }
            ui::SameLine(0,px(18));
            auto sep=ui::GetCursorScreenPos();
            dl->AddLine({sep.x-px(9),sep.y+px(3)},{sep.x-px(9),sep.y+px(25)},UI_COL_BORDER);
            wantNew|=tool("\uE0C9",_("New Tape"),true,mini,desktop::shortcutText("Ctrl+Shift+T").c_str());
            ui::SameLine();
            if (tool("\uE118",_("Record audio"),true,true,desktop::shortcutText("Ctrl+R").c_str())) recordPanel=true;
            if (!mini) {
                ui::SameLine();
                if (tool("\uE0CF",_("Batch conversion"),true,true,desktop::shortcutText("Ctrl+B").c_str())) batchPanel=true;
            }
            ui::SameLine();
            wantWindow|=tool("\uE426",_("New Window"),true,true,desktop::shortcutText("Ctrl+N").c_str());
            if (duplicate && !smoke && !duplicateProcess(driver)) fail(host,Operation::Window,SDL_GetError());
            if (wantWindow) manager.newPane();
            if (wantOpen || (smoke && !frame && SDL_getenv("TAPEMZ_BROWSER"))) browse(window,host);
            if (wantNew) ui::OpenPopup("newTape");
            if (ui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_R)) recordPanel = true;
            /* Nabídka založení pásky sdílená lištou a úvodní obrazovkou.
             * Volat jen v otevřené nabídce. Volba založí dokument nebo otevře výběr souboru. */
            auto newTapeMenu=[&,host=host]() {
                if (ui::MenuItem("TMZ 1.1")) manager.create({'T','a','p','e','M','Z','!',0x1a,1,1},".tmz");
                if (ui::MenuItem("TZX 1.20")) manager.create({'Z','X','T','a','p','e','!',0x1a,1,20},".tzx");
                if (ui::MenuItem(_("MZF from binary..."))) browse(window,host);
                if (ui::MenuItem(_("BASIC data from file..."))) {
                    const SDL_DialogFileFilter filters[]={{_("Binary data"),"dat;bin"},{_("All files"),"*"}};
                    choosePath(PathMode::Read,BasicImport::chosen,&basicImport,window,filters,2,nullptr);
                }
#ifdef TAPEMZ_UI_PROBE
                probeItem("importBasic");
#endif
            };
            if (ui::BeginPopup("newTape")) {
                newTapeMenu();
                ui::EndPopup();
            }
            // Pásku založenou v prázdném okně ukáže až příští snímek, do té doby nemá tento průchod dokument.
            if (!doc) shownIndex=tapes.size();
            if (shownIndex<tapes.size() && tapes.size()>1) {
                ui::SameLine();
                float width=std::min(px(300),ui::GetContentRegionAvail().x-px(50));
                ui::SetNextItemWidth(std::max(px(40),width));
                ui::PushStyleVar(ImGuiStyleVar_FramePadding,{px(8),px(6)});
                if (ui_combo_begin("##documents",doc->filename())) {
                    for (size_t i=0;i<tapes.size();++i) {
                        ui::PushID(tapes[i].get());
                        auto title=std::string(tapes[i]->unsaved() ? "* " : "")+tapes[i]->path;
                        if (tapeui::literalChoice(title.c_str(),i==shownIndex)) { manager.activate(i); toolbarHistory=0; }
                        ui::PopID();
                    }
                    ui_combo_end();
                }
                ui::PopStyleVar();
            }
            const bool asking=ui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup);
            wantClose|=manager.closeDue(host,!keep && !asking,closing || asking);
            if (host && !doc && wantClose) manager.retirePane(host);
            if (shownIndex<tapes.size()) {
                ui::SameLine();
                wantClose|=tool("\uE1B2",_("Close"),true,true,desktop::shortcutText("Ctrl+W").c_str());
                if (wantClose) {
                    toolbarHistory=0;
                    if (tapes[shownIndex]->unsaved()) {
                        manager.activate(shownIndex);
                        raise=host; // I minimalizované okno musí dotaz ukázat.
                        closing=true;
                        tapes[shownIndex]->tools.deck.pause();
                    }
                    else { manager.close(shownIndex); shownIndex=tapes.size(); }
                }
            }
            ui::SetCursorPos({0,barY+px(40)});
            // V nízkém okně patří místo obsahu, řádek se ukáže jen s tlačítkem pro přerušení přenosu.
            const float foot=lowWindow() && jobs.empty() ? 0 : Feedback::height();
            if (shownIndex<tapes.size()) {
                auto &tape=*tapes[shownIndex];
                auto entry=tape.doc->count ? &tape.doc->entries[tape.selected] : nullptr;
                bool visible=(tape.panel!=Records && tape.panel!=Report) ||
                             std::binary_search(tape.rows.begin(),tape.rows.end(),tape.selected);
                if (visible && entry && !ui::GetIO().WantTextInput && !tape.tools.future.valid() &&
                    (tape.panel!=Records || !tape.unmarked) && ui::Shortcut(ImGuiMod_Ctrl|ImGuiKey_E)) {
                    if (tape.panel==Records && tape.marked.size()>1 &&
                        (tape.doc->format==TAPE_MZF || tape.doc->format==TAPE_TMZ)) tape.extractMarked=true;
                    else if (tape_entry_mzf(entry,nullptr,0)) extract(window,*entry,tape.jp);
                }
                if (benchmark && tapes.front()->doc->count) {
                    manager.activate(0);
                    auto &item=*tapes.front();
                    if (!frame) item.show(Records);
                    item.select((unsigned)((uint64_t)(item.doc->count-1)*frame/120));
                } else if (smoke && !testing && !windowsTest && !dragTest && !pickTest && !switchTest && !closeReadTest) {
                    manager.activate((frame/18) % tapes.size());
                    shownIndex=active;
                    auto &item = *tapes[shownIndex];
                    if (frame%2 == 0) {
                        auto panel = (Panel)((frame%18)/2);
                        if (frame%18 >= 16) {
                            panel = Compare;
                            if (tapes.size() > 1) item.other = tapes[(shownIndex+1)%tapes.size()]->identity;
                        }
                        else if (frame%18 >= 14) panel = item.doc->format != TAPE_RAW ? Machine : Info;
                        if (panel == Signal && item.doc->format == TAPE_WAV && item.tools.future.valid())
                            item.tools.future.wait();
                        if (panel == Recovery) {
                            if (item.doc->format != TAPE_WAV) panel = Edit;
                            else if (item.issues) panel = Report;
                            else {
                                if (item.tools.future.valid()) item.tools.future.wait();
                                item.tools.update();
                                item.tools.options.to = item.doc->frames;
                                item.tools.begin(*item.doc,item.bytes,tape::Target::Decode,0);
                                if (item.tools.future.valid()) item.tools.future.wait();
                            }
                        }
                        if (frame%18==16 && (item.doc->format==TAPE_TZX || item.doc->format==TAPE_TMZ) &&
                            !SDL_getenv("TAPEMZ_COMPARE")) panel=Flow;
                        item.show(panel);
                    }
                }
                ui::PushID(tapes[shownIndex].get());
                auto &shown=*tapes[shownIndex];
                const bool oldJP=shown.jp,oldInspector=shown.showInspector;
                const int oldStyle=shown.nameStyle;
                workspace(window,shown,tapes,prefs,displaySlot,foot,profile,audioSession);
                wantSettings|=std::exchange(shown.tools.deck.settingsRequested,false);
                if (shown.jp!=oldJP || shown.nameStyle!=oldStyle) {
                    prefs.japanese=shown.jp;
                    prefs.style=shown.nameStyle;
                }
                if (shown.showInspector!=oldInspector) prefs.inspector=shown.showInspector;
                ui::PopID();
                auto &current = *tapes[shownIndex];
                if (!current.copyResult.second.empty()) {
                    const auto [copiedOk,text]=std::exchange(current.copyResult,{});
                    feedback.note(current.host,copiedOk ? Tone::Ok : Tone::Failed,text);
                }
                if (!current.sessionPath.empty() && !current.tools.future.valid()) {
                    std::string path;
                    path.swap(current.sessionPath);
                    fail(current.host,Operation::Session,openSession(path,current.host,&current),path);
                }
                if (current.putPrograms) {
                    current.putPrograms=false;
                    if (selection.files.empty() && !browserActive() && !exiting && !closing && !batchPanel && !recordPanel) {
                        preparePut(current,current.doc->count,false);
                        const SDL_DialogFileFilter filter={_("MZF program"),"mzf;m12;mzt"};
                        choosePath(PathMode::Read,Selection::chosen,&selection,window,&filter,1,nullptr,true);
                    }
                }
                if (std::exchange(current.extractSelected,false) && current.selected<current.doc->count)
                    extract(window,current.doc->entries[current.selected],current.jp);
                if (current.extractMarked) {
                    current.extractMarked=false;
                    if (!batchPanel && !batchBusy && current.marked.size()>1) {
                        try {
                            markedBatch=std::make_unique<Batch>(*current.doc,current.filename(),current.marked);
                            markedBatch->folder=batch.folder;
                            batchPanel=true;
                        } catch (const std::exception &e) {
                            markedBatch.reset();
                            fail(current.host,Operation::Extract,e.what());
                        }
                    }
                }
                auto &editor = current.editor;
                int history=toolbarHistory;
                if (!current.tools.future.valid() && !ui::GetIO().WantTextInput) {
                    if (current.canTravel(false) && ui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z)) history=-1;
                    if (current.canTravel(true) && (ui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y) ||
                        ui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z))) history=1;
                }
                if (!current.tools.future.valid() && current.doc->format==TAPE_WAV) {
                    if (history) current.tools.deck.travelCues(history>0,current.version);
                } else if (!current.tools.future.valid()) {
                    bool copied=false,held=false;
                    auto operation=history<0 ? Operation::Undo : history>0 ? Operation::Redo : Operation::Edit;
                    if (current.hexEdit.requested) {
                        if (current.writeBytes()) feedback.ok(current.host,Operation::Edit);
                        else current.hexLeave.reset();
                    }
                    if (current.heldHistory) history=current.heldHistory;
                    if ((history || current.confirmRemove || current.renaming.field || current.pasteRequested || current.incoming || current.flow.change ||
                         editor.queued()) && !editor.committing() && (current.hexEdit.dirty() || editor.conflicts(current))) {
                        // Každá změna pásky načte pole editoru znovu, rozepsané hodnoty a bajty by zmizely.
                        current.heldHistory=history;
                        const auto answer=current.hexEdit.dirty() ?
                            question::unwritten(_("This command would discard the bytes changed in Hexdump that were not written yet."),false) :
                            question::unapplied(_("This command would discard the values entered in Edit that were not applied yet."),false);
                        held=answer!=question::Draft::Discard;
                        if (answer==question::Draft::Discard) {
                            if (current.hexEdit.dirty()) current.hexEdit.revert();
                            else editor.discard();
                        }
                        if (answer==question::Draft::Cancel) {
                            history=0;
                            current.confirmRemove=current.systemPaste=current.flow.change=false;
                            current.pasteRequested.reset();
                            current.renaming.field.reset();
                            current.incoming.reset();
                            editor.dropCommand();
                        }
                        if (answer!=question::Draft::Wait) current.heldHistory=0;
                    }
                    if (held) {
                        // Příkaz čeká na odpověď nebo ho uživatel zrušil.
                    } else if (current.confirmRemove) {
                        current.confirmRemove=false;
                        operation=Operation::Remove;
                        copied=current.removeRows(current.chosen(current.selected));
                        if (!copied) fail(current.host,operation,current.problem);
                    } else if (current.renaming.field) {
                        const auto field=*std::exchange(current.renaming.field,std::nullopt);
                        operation=Operation::Rename;
                        copied=current.rename(field);
                        if (!copied) fail(current.host,operation,current.problem);
                    } else if (current.pasteRequested) {
                        operation=Operation::Paste;
                        const bool append=*current.pasteRequested==tape::Action::Append;
                        copied=current.systemPaste ? Editor::receive(current,append) : Editor::pasteRows(current,append);
                        current.systemPaste=false;
                        current.pasteRequested.reset();
                        if (!copied) feedback.note(current.host,Tone::Failed,current.problem);
                    } else if (current.incoming) {
                        auto item=*current.incoming;
                        current.incoming.reset();
                        operation=Operation::Drag;
                        auto src=std::find_if(tapes.begin(),tapes.end(),[&](const auto &other) {
                            return other->identity==item.source && other->version==item.version && other->dragRows.size()==item.count;
                        });
                        if (src==tapes.end()) fail(current.host,operation,_("The source tape changed. Drag the entry again."));
                        else {
                            const bool own=src->get()==&current;
                            copied=own ? current.moveRows(current.dragRows,current.after) :
                                   current.incomingMove ? takeRows(current,**src,current.after) :
                                   Editor::copyAfter(current,**src,(*src)->dragRows,current.after);
                            if (copied && !own && current.incomingMove) feedback.ok((*src)->host,operation);
                            if (copied) current.show(Records);
                            else fail(current.host,operation,current.problem);
                        }
                    }
                    if (!held && (copied || current.flow.apply(current) || editor.apply(current,history))) {
                        refreshAfterEdit(current);
                        // Druhý stisk Delete nesmí nabídnout odebrání sousedního záznamu.
                        if (operation==Operation::Remove) current.markNone();
                        feedback.ok(current.host,operation);
                    }
                }
                if (current.switchTo) {
                    for (size_t i=0; i<tapes.size(); ++i)
                        if (tapes[i]->identity == current.switchTo) { manager.activate(i); break; }
                    current.switchTo = 0;
                }
                if (editor.openSides) {
                    editor.openSides = false;
                    auto format = current.doc->format;
                    auto suffix = format == TAPE_TMZ ? ".tmz" : format == TAPE_TZX ? ".tzx" :
                                  format == TAPE_TAP ? ".tap" : ".mzt";
                    manager.create(std::move(editor.sides.a),(std::string(" A")+suffix).c_str(),editor.sides.originsA);
                    manager.create(std::move(editor.sides.b),(std::string(" B")+suffix).c_str(),editor.sides.originsB);
                    editor.sides = {};
                } else if (!current.tools.rendered.empty()) {
                    tape::Bytes data;
                    data.swap(current.tools.rendered);
                    manager.create(std::move(data),".wav");
                } else if (!current.tools.derived.empty()) {
                    tape::Bytes source;
                    source.swap(current.tools.derived);
                    manager.create(std::move(source),".tmz");
                } else if (!editor.created.empty()) {
                    tape::Bytes source;
                    source.swap(editor.created);
                    std::vector<tape::Slice> origins;
                    origins.swap(editor.createdOrigins);
                    const bool tap=editor.createdTap;
                    editor.createdTap=false;
                    manager.create(std::move(source),tap ? ".tap" : ".mzf",origins);
                }
            } else {
                const auto ask=welcome(prefs,foot,newTapeMenu);
                if (ask.open || !ask.locate.empty()) browse(window,host,ask.locate);
                if (ask.record) recordPanel=true;
                if (!ask.file.empty()) manager.open(ask.file,ui::GetIO().KeyShift ? UINT64_MAX : host);
            }
            if (foot>0) feedback.drawLine(host,shownIndex<tapes.size() ? tapes[shownIndex]->doc.get() : nullptr,jobs);
            ui::End();
            if (!hadBrowser && browserActive()) focus=host;
            if (dense) ui::PopStyleVar(4);
            ui::PopFont();
        }
        // Modální dialogy obsluhuje právě jednou kořen okna, ze kterého byly vyvolány.
        auto modalHost=titles.count(focus) ? focus : 0;
        if (linking && titles.count(linking->host)) modalHost=linking->host;
        // Výběr puštěných souborů a výběr ze ZIPu nebo WAV patří oknu, do kterého se soubor otevírá,
        // i když fokus má jiné okno.
        if (!selection.files.empty() && titles.count(selectionHost)) modalHost=selectionHost;
        else if (reader.choose && titles.count(readerHost)) modalHost=readerHost;
        applyScale(scales.at(modalHost));
        ui::PushFont(nullptr,UI_FONT_BASE);
        ui::Begin(titles.at(modalHost).c_str());
        if (!closing && !exiting && !browserActive() && !batchPanel && !recordPanel && selection.files.empty()) {
            auto chosenTape=switcher.draw(wantSwitcher,manager.indexFor(modalHost),tapes);
            if (chosenTape<tapes.size()) manager.activate(chosenTape);
        }
        if (!selection.files.empty()) {
            auto action=selection.draw(exiting);
            if (action!=Selection::Action::Wait) {
                if (action==Selection::Action::Open)
                    for (auto &file : selection.files) manager.open(file,selectionHost,true);
                if (action==Selection::Action::Batch) {
                    batch.collection={};
                    batch.visible.clear();
                    batch.paths.insert(batch.paths.end(),selection.files.begin(),selection.files.end());
                    batchPanel=true;
                }
                if (action==Selection::Action::Create)
                    manager.create(std::move(selection.preview.data),selection.format==TAPE_TMZ ? ".tmz" : ".mzt",selection.put.origins);
                if (action==Selection::Action::Append) {
                    auto found=std::find_if(tapes.begin(),tapes.end(),[&](const auto &t) {
                        return t->identity==selection.owner && t->version==selection.version &&
                            t->doc->format==selection.format && !t->tools.future.valid();
                    });
                    if (found==tapes.end())
                        fail(selectionHost,Operation::Put,_("The target tape changed. Select the programs again."));
                    else {
                        auto &dst=**found;
                        auto &bytes=selection.preview.data;
                        if (selection.format==TAPE_TMZ && bytes.size()>=10) bytes.erase(bytes.begin(),bytes.begin()+10);
                        if (!dst.insertAt(selection.put.boundary,bytes,selection.put.origins))
                            fail(dst.host,Operation::Put,dst.problem);
                        else {
                            refreshAfterEdit(dst);
                            feedback.ok(dst.host,Operation::Put);
                            dst.show(Records);
                        }
                    }
                }
                if (selection.owner) {
                    selection.owner=0;
                    selection.destination.clear();
                    selection.format=TAPE_TMZ;
                }
                selection.put.origins.clear();
                selection.files.clear();
                selection.preview={};
            }
        }
        if (!exiting && !closing && !browserActive() && !basicImport.path.empty()) {
            auto image=basicImport.draw();
            if (!image.empty()) manager.create(std::move(image),".tmz");
        }
        std::string nextCaption = "TapeMZ!";
        if (auto mainIndex=manager.indexFor(0); mainIndex<tapes.size()) {
            nextCaption += " - ";
            nextCaption += tapes[mainIndex]->filename();
            if (tapes[mainIndex]->unsaved()) nextCaption += " *";
        }
        if (nextCaption != caption && SDL_SetWindowTitle(window,nextCaption.c_str())) caption = nextCaption;
        if (!exiting && !closing && !recordPanel && !batchPanel && selection.files.empty() && !reader.busy() && reader.choose) {
            std::string problem;
            if (reader.archive) zipChoice.draw(reader,problem);
            else chooseRange(reader,problem);
            fail(readerHost,Operation::Open,problem,reader.path);
        }
        const auto previousLanguage=prefs.language;
        const bool previousInspector=prefs.inspector,previousJP=prefs.japanese;
        const int previousStyle=prefs.style;
        const bool workers=linking || basicImport.read.valid() || reader.busy() || writer.busy() || batchBusy || recorder.job.valid() ||
            std::any_of(tapes.begin(),tapes.end(),[](const auto &item){ return item->tools.future.valid(); });
        bool updated=dialogSettings.draw(wantSettings,prefs,settingsValid ? settings : "",workers,syncPrefs,audioSession);
#ifdef TAPEMZ_UI_PROBE
        if (SDL_getenv("TAPEMZ_PRIVATE_KEY") && settingsValid) {
            const bool visible=dialogSettings.preview>0;
            if (visible!=privateSettingsVisible) {
                privateSettingsVisible=visible;
                SDL_SaveFile((settings+(visible ? ".settings-open" : ".settings-closed")).c_str(),"1",1);
            }
        }
#endif
        // Uživatelův rozpracovaný výběr ani texty otevřených nabídek během čtení neměníme.
        if (!updated && (!smoke || watchTest) && settingsValid && !workers && !browserActive() && SDL_GetTicks()>=nextSync &&
            !ui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup)) {
            nextSync=SDL_GetTicks()+750;
            updated=syncPrefs.exchange(settings,prefs,false);
        }
        // Čekáme na konec čtení, jinak by oznámení hned přepsal výsledek otevření pásky z příkazové řádky.
        if (syncPrefs.damaged && requests.empty() && !reader.busy()) {
            syncPrefs.damaged=false;
            feedback.note(0,Tone::Failed,_("Damaged settings file renamed to desktop.conf.bad, a new one will be used."));
        }
        if (updated) {
            audioSession.apply(prefs.audio);
            if (previousLanguage!=prefs.language) catalog=applyLanguage(prefs);
            for (auto &item : tapes) {
                if (previousInspector!=prefs.inspector) item->showInspector=prefs.inspector;
                if (previousStyle!=prefs.style || previousJP!=prefs.japanese) {
                    item->nameStyle=prefs.style;
                    item->jp=prefs.japanese;
                    item->refresh=true;
                }
            }
        }
        if (manual && (smoke || !openManual(catalog,helpTopic))) help=true;
        showAbout(about && !exiting && !closing && !recordPanel && !batchPanel,smoke && about);
        showShortcuts(keys && !exiting && !closing && !recordPanel && !batchPanel);
        showHelp(help && !exiting && !closing && !recordPanel && !batchPanel,helpTopic);
        if (smoke && SDL_getenv("TAPEMZ_BATCH")) batchPanel = true;
        if (batchPanel && !ui::IsPopupOpen(_("Batch conversion"))) {
            if (!tapes.empty()) {
                tapes[active]->tools.autoplay = false;
                tapes[active]->tools.deck.pause();
            }
            batch.japanese=prefs.japanese;
            question::open(_("Batch conversion"));
        }
        question::place();
        ui::SetNextWindowSize({ui::GetWindowViewport()->Size.x*.9f,ui::GetWindowViewport()->Size.y*.91f},ImGuiCond_Always);
        if (ui::BeginPopupModal(_("Batch conversion"),nullptr,ImGuiWindowFlags_NoResize)) {
            auto &dialogBatch=markedBatch ? *markedBatch : batch;
            if (!batchPanel || dialogBatch.draw(window)) {
                if (!dialogBatch.jump.path.empty()) {
                    auto source=Preferences::absolutePath(dialogBatch.jump.path);
                    requests.push_back({source,prefs.newWindow ? UINT64_MAX : 0,std::move(dialogBatch.jump),false});
                    dialogBatch.jump={};
                }
                batchPanel = false;
                ui::CloseCurrentPopup();
            }
            drawBrowser(prefs,exiting);
            ui::EndPopup();
        }
        if (recordPanel && !ui::IsPopupOpen(_("Record audio"))) {
            if (!tapes.empty()) {
                tapes[active]->tools.autoplay = false;
                tapes[active]->tools.deck.pause();
            }
            question::open(_("Record audio"));
        }
        question::place();
        ui::SetNextWindowSize({std::min(ui::GetWindowViewport()->Size.x*.9f,ui::GetFontSize()*32),0},ImGuiCond_Always);
        if (ui::BeginPopupModal(_("Record audio"),nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
            if (!recordPanel) ui::CloseCurrentPopup();
            else {
                ui::BeginDisabled(busy);
                question::beginBody(nullptr);
                const bool record=recorder.draw();
                ui::EndChild();
                if (record) recording_path(window);
                if (!recorder.job.valid() && question::footer(nullptr)==question::Footer::Cancel && !busy) {
                    recordPanel = false;
                    recorder.closeDialog();
                    ui::CloseCurrentPopup();
                }
                ui::EndDisabled();
            }
            drawBrowser(prefs,exiting);
            ui::EndPopup();
        }
        if (linking) {
            const bool lost=linking->host!=UINT64_MAX && !panes.count(linking->host);
            auto owner=modalHost && panes.count(modalHost) ? SDL_GetWindowFromID(panes.at(modalHost)) : window;
            if (linking->draw(owner,prefs,exiting || lost)) {
                if (linking->accepted && !lost && !exiting) {
                    std::string problem;
                    auto &source=linking->source;
                    auto &file=linking->file;
                    auto opened=std::find_if(tapes.begin(),tapes.end(),[&](const auto &t) {
                        return saving::sameFile(t->path,source.path);
                    });
                    if (opened!=tapes.end()) {
                        auto &t=**opened;
                        if (!file.matches(*t.doc,tape::fingerprint(t.bytes)))
                            problem=_("The open recording differs from the selected file. Reopen it before loading the session.");
                        else {
                            problem=applySession(t,std::move(file.state));
                            if (problem.empty()) {
                                manager.activate(size_t(opened-tapes.begin()));
                                feedback.ok(t.host,Operation::Session);
                            }
                        }
                    } else {
                        auto t=std::make_unique<Tape>();
                        t->path=source.path;
                        t->bytes.swap(source.bytes);
                        t->original.swap(linking->original);
                        t->doc.swap(source.index);
                        t->jp=prefs.japanese;
                        t->nameStyle=prefs.style;
                        t->showInspector=prefs.inspector;
                        t->tools.options=file.state.recipe;
                        if (auto next=indexed(std::move(t),problem)) {
                            if (!next->tools.future.valid()) problem=next->tools.result.error;
                            else {
                                next->tools.restoring=std::make_unique<tape::Session>(std::move(file.state));
                                next->host=manager.destination(linking->host);
                                feedback.ok(next->host,Operation::Session);
                                prefs.remember(next->path);
                                tapes.push_back(std::move(next));
                                manager.activate(tapes.size()-1);
                            }
                        }
                    }
                    fail(linking->host,Operation::Session,problem,source.path);
                }
                linking.reset();
            }
        } else if (!batchPanel && !recordPanel) drawBrowser(prefs,false);
        if (browserActive() && settingsValid && (!smoke || (testing && SDL_getenv("TAPEMZ_PLACES"))) &&
            SDL_GetTicks()>=nextBookmarkRetry && !syncPrefs.flushBookmarks(settings,prefs))
            nextBookmarkRetry=SDL_GetTicks()+750;
        const bool askExit=closing && exiting;
        const auto leave=question::exit(askExit,askExit ? unsavedNames(tapes) : std::vector<std::string>());
        if (leave!=question::Unsaved::Wait) closing=false;
        if (leave==question::Unsaved::Cancel) exiting=false;
        if (leave==question::Unsaved::Discard) running=!savePrefs();
        if (leave==question::Unsaved::Save) flow.exit.all=true;
        if (closing && tapes.empty()) closing=false;
        if (closing && !exiting && !busy && !tapes[active]->unsaved()) {
            // Zápis, na který zavření čekalo, pásku mezitím uložil.
            closing=false;
            manager.close(active);
        }
        const bool askClose=closing && !exiting && !busy;
        const auto left=question::close(askClose,askClose ? unsavedText(*tapes[active]) : std::string());
        if (left!=question::Unsaved::Wait) {
            auto &tape=*tapes[active];
            const bool draft=tape.pending();
            closing=false;
            if (left==question::Unsaved::Discard) manager.close(active);
            else if (left==question::Unsaved::Save) {
                if (!tape.diskHash.empty()) {
                    if (draft) tape.applyDraft(Tape::Deferred::CloseOriginal);
                    else closing=!saveOriginal(tape,true);
                } else if (draft) tape.applyDraft(Tape::Deferred::CloseAs);
                else save_revision(window,tape,true);
            }
        }
        if (!popupActive && feedback.announce()) {
            // Okno zvedneme napřed, chybu ukáže až snímek, ve kterém má fokus.
            const auto at=feedback.host();
            if (const auto shown=manager.indexFor(at); shown<tapes.size()) manager.activate(shown);
            raise=focus=at;
        } else if (raise==UINT64_MAX) feedback.draw();
        if (farewell && !feedback.waiting()) running=false;
        popupActive=ui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup);
        textInput.sync(hexTextWanted());
        ui::End();
        ui::PopFont();
        desktop::revealModal(inbox.arrived());
        applyScale(scale);
        ui::Render();
        int w,h;
        SDL_GetWindowSizeInPixels(window, &w, &h);
        glViewport(0,0,w,h);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ui::GetDrawData());
        if (smoke && frame == capture && SDL_getenv("TAPEMZ_SCREENSHOT")) {
            SDL_Surface *image = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
            if (image) {
                glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, image->pixels);
                if (!SDL_FlipSurface(image, SDL_FLIP_VERTICAL) ||
                    !SDL_SaveBMP(image, SDL_getenv("TAPEMZ_SCREENSHOT"))) error = SDL_GetError();
                SDL_DestroySurface(image);
            } else error = SDL_GetError();
        }
        if (ui::GetIO().ConfigFlags&ImGuiConfigFlags_ViewportsEnable) {
            auto previous=SDL_GL_GetCurrentWindow();
            auto context=SDL_GL_GetCurrentContext();
            ui::UpdatePlatformWindows();
            ui::RenderPlatformWindowsDefault();
            SDL_GL_MakeCurrent(previous,context);
        }
#ifdef TAPEMZ_CLICK_PROBE
        click_probe_frame_end(); // po UpdatePlatformWindows, kdy platí polohy a čísla oken systému
#endif
        if (smoke && frame==5 && SDL_getenv("TAPEMZ_BROWSER") && !browserActive())
            error="File browser did not stay open";
        if (windowsTest && frame==2 && tapes.size()==2) {
            originalSaved=tapes[1]->saved;
            tapes[1]->saved=0;
            SDL_Event removed{};
            removed.type=SDL_EVENT_DISPLAY_REMOVED;
            testRemoval=true;
            if (!SDL_PushEvent(&removed)) error=SDL_GetError();
        }
        if (windowsTest && frame==10) arrangeDisplay=SDL_GetPrimaryDisplay();
        if (windowsTest && frame==8 && (!closing || active!=1 || tapes.size()!=2))
            error="Unsaved changes were not bound to the second document";
        if (windowsTest && (frame==6 || frame==13 || frame==17)) {
            auto id=panes.rbegin()->second;
            if (tapes.size()!=2 || closing || panes.size()!=2 || !SDL_GetWindowFromID(id) || id==SDL_GetWindowID(window))
                error="Expected two separate SDL windows";
            else {
                if (frame==6) {
                    int width=0,height=0;
                    if (testRemoval || !SDL_GetWindowSize(SDL_GetWindowFromID(id),&width,&height) ||
                        width!=701 || height!=481) error="Viewport not recovered after display removal";
                } else {
                    int width=0,height=0;
                    const auto areas=workAreas(true);
                    if (areas.empty() || !SDL_GetWindowSize(SDL_GetWindowFromID(id),&width,&height))
                        error="Cannot measure arranged viewport";
                    else {
                        const auto expected=areas.front().arrange(2,frame==17).back();
                        if (width!=std::max(640,expected.w) || height!=std::max(440,expected.h) || !tapes[1]->dirty())
                            error="Unexpected viewport after arranging windows";
                    }
                    if (frame==13) {
                        prefs.layout[8]={0,0,810,610};
                        prefs.inspectorWidths[0]=310;
                        prefs.inspector=tapes[0]->showInspector=tapes[1]->showInspector=false;
                        arrangeDisplay=SDL_GetPrimaryDisplay();
                        resetLayout=true;
                    } else {
                        if (!prefs.layout.empty() || !prefs.inspectorWidths.empty() || !prefs.inspector ||
                            !tapes[0]->showInspector || !tapes[1]->showInspector)
                            error="Reset layout did not restore inspectors and window slots";
                        tapes[1]->saved=originalSaved;
                    }
                }
                if (frame!=13) {
                    SDL_Event close{};
                    close.type=SDL_EVENT_WINDOW_CLOSE_REQUESTED;
                    close.window.windowID=id;
                    if (!SDL_PushEvent(&close)) error=SDL_GetError();
                }
            }
        }
        if (windowsTest && frame==21 && (panes.size()!=1 || tapes.size()!=1 || manager.indexFor(0)!=0))
            error="Unexpected document after closing a viewport";
        desktop::present(window);
        if (rangeBenchmark) {
            // První snímek ImGui slouží k určení velikosti nového modálního okna.
            if (++frame==2) {
                if (!reader.choose || !popupActive) error="Expected the recording range dialog";
                else std::fprintf(stderr,"Range dialog: %u frames, load: %.3f ms, second frame from load start: %.3f ms\n",
                                  reader.range.frames,(loadDone-loadStart)/1e6,(SDL_GetTicksNS()-loadStart)/1e6);
                running=false;
            }
        }
        else if (benchmark) {
            const auto now=SDL_GetTicksNS();
            if (!frame) std::fprintf(stderr,"Entries: %u, load: %.3f ms, first frame from load start: %.3f ms\n",
                                    tapes.empty() ? 0u : tapes.front()->doc->count,
                                    (loadDone-loadStart)/1e6,(now-loadStart)/1e6);
            else timings.push_back((now-frameStart)/1e6);
            if (++frame==121) {
                std::sort(timings.begin(),timings.end());
                std::fprintf(stderr,"Scroll (120 frames): median %.3f ms, p95 %.3f ms, max %.3f ms\n",
                             (timings[59]+timings[60])/2,timings[113],timings.back());
                running=false;
            }
        }
#ifdef TAPEMZ_UI_PROBE
        else if (probeScenario(probe,batchBusy)) {}
#endif
        else if (smoke && ++frame >= (windowsTest ? 22 : 18*(int)std::max<size_t>(1,tapes.size()))) running = false;
        if (!smoke) SDL_Delay(8);
    }
    if (windowsTest && frame<22) error="Main window closed prematurely";
    if (basicImport.read.valid()) basicImport.read.wait();
    tapes.clear();
    audio::leaveSettings(audioSession);
    audioSession.probe.close();
    audioSession.monitor.stop();
    ui::DestroyPlatformWindows();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ui::DestroyContext();
    SDL_GL_DestroyContext(gl);
    SDL_DestroyWindow(window);
    SDL_Quit();
    if (!error.empty()) { std::fprintf(stderr, "%s\n", error.c_str()); return 1; }
    return 0;
}

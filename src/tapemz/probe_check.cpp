/**
 * @file probe_check.cpp
 * @brief Scénáře sondy: co má platit v jednotlivých snímcích. Vstup posílá probe.cpp, spouští je tests/gui-harness.
 */
#include "probe_check.hpp"
#include "browser.hpp"
#include "hex_model.hpp"
#include "probe.hpp"
#include "libs/tape_ops/blocks.hpp"
#include "libs/tape_ops/catalog.hpp"
#include "libs/tape_ops/codec.hpp"
#include "libs/tmz/tmz_tlv.h"
#include "uikit/mz_vcode.h"
#include "uikit/mzglyphs.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <libintl.h>

/** @brief Přeloží text rozhraní v aktuálním katalogu. Argument vyhodnotí jednou. */
#define _(s) gettext(s)

namespace ui = ImGui;

bool mediaFits=false;
bool welcomeFits=false;
unsigned welcomeFocus=0;

/** @brief Scénáře se stejnými jmény stavu jako v main(). Každá metoda vyhodnotí jeden snímek.
 * @invariant Instance žije jen po dobu jednoho volání probeScenario(). */
struct Scenarios : ProbeContext {
    /** @brief Převezme odkazy na stav hlavní smyčky.
     * @param context Platný kontext volajícího.
     * @param busy Dávka v tomto snímku ještě pracuje. */
    Scenarios(const ProbeContext &context,bool busy) : ProbeContext(context),batchBusy(busy) {}
    const bool batchBusy; /**< Stav dávky v tomto snímku. */
    /** @brief Vybere scénář podle příznaků a tabulky.
     * @return True, pokud některý běžel. */
    bool run();
    /** @brief Rozliší úpravu původního 28h od vložení nových bloků podle hodnoty TAPEMZ_BRANCH. */
    void branch();
    /** @brief TAPEMZ_CLOSE_READ v sondě zavře vedlejší okno s aktivním čtením a ověří frontu hlavního okna. */
    void closeRead();
    /** @brief TAPEMZ_SWITCH v sondě ověří přepnutí dvou stejnojmenných pásek přes Ctrl+P. */
    void switchTape();
    /** @brief TAPEMZ_PICK v sondě zadá absolutní cestu v novém okně a ověří cílový dokument.
     * Při TAPEMZ_PICK_SAVE následně uloží nový soubor přes dialog Uložit jako.
     * TAPEMZ_PICK_FOLDERS vyžaduje odlišnou výstupní složku a ověří pořadí použitých míst.
     * TAPEMZ_PICK_COPY navíc přes SDL rozliší AltGr od levého Altu a ověří uložení kopie, náhradu souboru a nové načtení po další úpravě. */
    void pick();
    /** @brief TAPEMZ_DRAG v sondě přetáhne první záznam z druhého okna na první řádek hlavní pásky,
     * s TAPEMZ_APPEND na její spodní lištu. Ověří původ, vložená data a historii i pro
     * převody MZF do TMZ a TAP do TZX nebo TMZ. TAPEMZ_CHECKS zkouší pole řádků a záhlaví.
     * TAPEMZ_GROUP testuje filtrovanou skupinu
     * s TAPEMZ_CLIPBOARD přes klávesnici nebo s TAPEMZ_ROW_MENU přes nabídky obou oken. */
    void drag();
    /** @brief TAPEMZ_WATCH čeká na české rozhraní a skrytí inspektoru uložené druhou instancí. */
    void watch();
    /** @brief TAPEMZ_NAV_DPI zadá japonskou cestu, zkontroluje označení chyby v Hexdumpu a projde Nastavení bez myši. */
    void navDpi();
    /** @brief TAPEMZ_ZIP ověří zrušení nebo výběr druhé položky ZIP, stav nové kopie a její původ.
     * TAPEMZ_ZIP_SAVE poté ověří uložení do samostatného souboru. */
    void zip();
    /** @brief TAPEMZ_LOCATE ověří zrušení, dohledání prvního souboru přes IGFD a zápis testovací historie. */
    void locate();
    /** @brief TAPEMZ_WELCOME ověří viditelnost akcí nad seznamem obrazů, relací, archivů a zvuku v aktuálním jazyce. */
    void welcome();
    /** @brief TAPEMZ_MEDIA ověří meze zkráceného názvu MZT včetně celé přípony a znaků UTF-8. */
    void media();
    /** @brief TAPEMZ_Z80 ověří navigaci na začátek kódu a export výpisu.
     * TAPEMZ_LIST ověří výběr řádku a uložení textu BASICu. */
    void listing();
    /** @brief TAPEMZ_SHEET ověří tisk obou stran přes výběr otevřené pásky a cíle HTML. */
    void sheet();
    /** @brief TAPEMZ_ROUTE ověřuje čas prvního průchodu, nedostupné řádky a řazení bez změny trasy. */
    void route();
    /** @brief TAPEMZ_NARROW_HEX omezí šířku na 19 znaků a vynutí vodorovný posuv.
     * TAPEMZ_FAR_HEX prověří poslední a sousední řádek dlouhého souboru, návrat na začátek a oba cíle nápovědy. */
    void farHex();
    /** @brief TAPEMZ_MASK ověří shody s oběhem, pohyb po stránkách, Shift, tažení z hex do ASCII a změnu znakové ROM. */
    void mask();
    /** @brief TAPEMZ_TAB ověřuje lištu, akce a historii, TAPEMZ_HEX_TAB text pole i výběr po Tab a Escape. */
    void tab();
    /** @brief TAPEMZ_HEX_TAB potvrdí rozepsanou adresu přes Tab a zruší ji přes Escape beze změny výběru. */
    void hexTab();
    /** @brief TAPEMZ_KEY_UP testuje aktivaci titulkem, uvolnění Ctrl se zastaralou maskou X11 po zániku okna a odmítnutí cizího stisku. */
    void keyUp();
    /** @brief TAPEMZ_KEYS kontroluje výběr z klávesnice i po změně řazení a filtrování. */
    void keys();
    /** @brief TAPEMZ_SORT zkontroluje fyzické indexy výběru při změně řazení i filtru. */
    void sort();
    /** @brief TAPEMZ_BALANCE s TAPEMZ_SIDES ověří návrh střihu čtyř stejně dlouhých programů. */
    void balance();
    /** @brief TAPEMZ_SIDES zkontroluje kapacitu jedné minuty a oba samostatné dokumenty po řezu
     * včetně vazby na původní záznamy. Nové dokumenty sdílejí pouze neměnné popisy zdrojů. */
    void sides();
    /** @brief TAPEMZ_JOIN ověří přenos zdrojů obou vstupů do nové pásky při volbě MZT i TMZ.
     * Čeká na dokončení náhledu, ověří viditelnost akcí i zrušení. */
    void join();
    /** @brief TAPEMZ_PUT_TEXT předává seznam cest či URI jako text bez konečné polohy tahu.
     * TAPEMZ_PUT_DROP simuluje přetažení nad řádek přes frontu událostí SDL a kontroluje zvýraznění i zrušení.
     * TAPEMZ_INNER_DROP zvolí druhý dokument ve vnitřním okně téhož viewportu.
     * TAPEMZ_PUT přidá program do otevřeného MZT nebo TMZ, zkontroluje vazbu na zdrojový
     * záznam včetně otisku TAPEMZ_PUT_SHA i po opakování. TAPEMZ_PUT_KEY použije Insert.
     * U přetažení na řádek ověří pozici v posledním snímku, u TMZ přesnou polohu obou pauz. */
    void put();
    /** @brief TAPEMZ_EXTRACT_ONE ověřuje nabídnutý název a zápis jednoho MZF do testovací složky. */
    void extractOne();
    /** @brief TAPEMZ_EXTRACT_ROWS ověřuje Ctrl+E nad nesouvislým výběrem a zachování souborové dávky. */
    void extractRows();
    /** @brief TAPEMZ_BATCH_SIDE navíc zvolí stranu B a ověří náhled výstupního jména. */
    void batchSide();
    /** @brief TAPEMZ_BATCH_DECODE zapne dekódování WAV a prověří nastavení hystereze i zápis TMZ. */
    void batchDecode();
    /** @brief TAPEMZ_BATCH_CSV zadá cestu nového CSV, TAPEMZ_BATCH_PUBLISH předtím potvrdí výstupy. */
    void batchCsv();
    /** @brief TAPEMZ_BATCH_DETAIL přejde na zprávu zdroje nebo zapsanou pásku přímo z detailu. */
    void batchDetail();
    /** @brief TAPEMZ_BATCH_WRITE předá cestu ke zdroji, TAPEMZ_BATCH_DIR určí výstupní složku.
     * Zkusí zápis bez souhlasu, zruší první návrh a potvrdí až druhý. */
    void batchWrite();
    /** @brief TAPEMZ_COLLECTION ověří filtr, uložení CSV a přechod na položku v MZT. */
    void collection();
    /** @brief TAPEMZ_BASIC otevře DAT a ověří nový dokument včetně doplnění na násobek 256. */
    void basic();
    /** @brief TAPEMZ_EXPORT_JSON a TAPEMZ_EXPORT_WAV ověří dva dialogy nad jedním náhledem exportu.
     * TAPEMZ_EXPORT_KEYS projde tentýž export bez myši, včetně aktivního souhlasu mezerníkem. */
    void exportJson();
    /** @brief TAPEMZ_HYSTERESIS ověří obnovu programu ze zašuměného sterea po přepnutí detekce. */
    void hysteresis();
    /** @brief TAPEMZ_CANCEL_LINK ověří zrušení vnořeného prohlížeče a následně výběru zdroje.
     * TAPEMZ_LINK_GOOD a TAPEMZ_LINK_BAD prověří opakovaný výběr původní nahrávky. */
    void cancelLink();
    /** @brief TAPEMZ_REPLAY ověří opakování dvou uložených průchodů nad původním WAV. */
    void replay();
    /** @brief TAPEMZ_WIDTHS ověří změny šířek inspektoru včetně obnovy po restartu. */
    void widths();
    /** @brief TAPEMZ_ZX_CREATE ověří sestavení CODE, původ dat BIN a historii vložení z hexadecimálního vstupu. */
    void zxCreate();
    /** @brief TAPEMZ_PART_PREVIEW ověří průběžnou validaci časování, nový souhlas a historii 46h. */
    void partPreview();
    /** @brief TAPEMZ_INSERT_CLOCK vloží nový takt do TMZ a ověří účinné časování, původ a historii. */
    void insertClock();
    /** @brief TAPEMZ_CLOCK ověří časové základny částí a nový souhlas po změně 43h. */
    void clock();
    /** @brief TAPEMZ_SETTINGS_DPI kontroluje jazyk, přepínače, obě nápovědy a uložený profil. */
    void settingsDpi();
    /** @brief TAPEMZ_AUDIO_SETTINGS ověří oddíl Audio nad ovladačem SDL dummy: poznámku o výchozím výstupu, měřidlo a tón
     * nad konceptem, uvolnění linky po Save i Escape, uložený profil a shodné hodnoty po novém otevření. */
    void audioSettings();
    /** @brief TAPEMZ_GRAPH ověří viditelnou výšku, obousměrnou navigaci a izolaci chybného skoku ve schématu. */
    void graph();
    /** @brief TAPEMZ_HARDWARE ověří opravu ID 33h včetně historie a zachování neznámého kódu. */
    void hardware();
    /** @brief V režimu Edit kontroluje úpravu popisku původního 28h a její historii. */
    void editBranch();
    /** @brief TAPEMZ_BRANCH kontroluje vložení 23h a 28h, výměnu popisku, původ záznamů, historii a odebrání. */
    void insertBranch();
    /** @brief TAPEMZ_WRAP ověří obě značky, ID uvnitř i vně, Undo, Redo a zrušení skupiny nebo smyčky. */
    void wrap();
    /** @brief TAPEMZ_MOVE_UNIT ověří přesun a přejmenování skupiny se smyčkou včetně identit všech bloků. */
    void moveUnit();
    /** @brief TAPEMZ_RENAME ověří okno z F2 (Esc, Enter bez účinku u nevratné volby, potvrzení), nebo s TAPEMZ_RENAME_MOUSE
     * souhlas v panelu Edit, v obou případech změnu skrytých bajtů názvu a návrat původní hlavičky. */
    void rename();
    /** @brief TAPEMZ_BYTE ověří změnu bajtu TAP s XOR a dat 15h či 35h včetně obou směrů historie. */
    void byte();
    /** @brief TAPEMZ_TAGS ověří přechod z 33. stránky TLV do Hexdumpu a dvojklik na zkrácený blok v Report. */
    void tags();
    /** @brief TAPEMZ_WAVE_TAIL ověří souhlas s obnovou PCM16, přesnou poslední minutu i neúplný koncový rámec. */
    void waveTail();
    /** @brief TAPEMZ_WAVE_SCAN ověří přehled sterea, výběr myší, zvětšení a otevření výřezu. */
    void waveScan();
    /** @brief TAPEMZ_HANDLES přepíná cíl přehrávání na linku nad výstupem SDL dummy: odmítnutí bez nastavené linky,
     * úroveň, příposlech, vlastnictví linky a samostatné ohlášení ztráty zařízení bez chyby převodu.
     * TAPEMZ_HANDLES ověří značku, tažení okraje výběru, Escape, meze vzorků, historii výřezu, jednotky, ztlumení, přechody mezi značkami a historii značek. */
    void handles();
    /** @brief TAPEMZ_REMOVE ověří zrušení, potvrzení odebrání výběru a oba směry historie. */
    void remove();
    /** @brief TAPEMZ_REORDER ověří přesun nesouvislého výběru myší i návrat historie. */
    void reorder();
    /** @brief TAPEMZ_FORMAT_FILTER vybere MZF, ověří viditelnost poslední volby, přepne na zvuk a zruší dialog. */
    void formatFilter();
    /** @brief TAPEMZ_PICK_FILES ověří množinu i pořadí otevřených souborů z IGFD. */
    void pickFiles();
    /** @brief TAPEMZ_INPUT_FOLDER ověří doplnění dávky podle přípon, TAPEMZ_RECURSE zahrne podsložku. */
    void inputFolder();
    /** @brief TAPEMZ_FOLDER ověří odmítnutí chybné složky, TAPEMZ_TYPED přepsání výběru z klávesnice. */
    void folder();
    /** @brief TAPEMZ_VISITS ověří nadřazenou složku, obě větve historie, tečkové soubory, F5 a dvojklik na složku v IGFD.
     * TAPEMZ_LITERAL ověřuje otevření souboru se speciálními znaky i zachování šířky míst. */
    void literal();
    /** @brief TAPEMZ_PLACES_WAIT pozastaví sondu záložek v otevřeném dialogu do změny profilu druhou instancí.
     * TAPEMZ_PLACES kontroluje zápis až po potvrzení změny, ještě před zavřením dialogu i po zrušení výběru. */
    void places();
    /** @brief TAPEMZ_ZOOM ověří tažení, krokování, číselný vstup, zrušení a restart. */
    void zoom();
    /** @brief TAPEMZ_RESET ověří zrušení vnitřního potvrzení, zrušení návrhu a uložení výchozích hodnot. */
    void reset();
    /** @brief Základní průchod: Nastavení, přechod na adresu, filtr, Enter na záznamu, hledání bajtů a výběr celého jména MZF. */
    void basics();
};

/** @brief Scénář zapnutý přítomností proměnné prostředí při TAPEMZ_PROBE. */
struct Scenario {
    const char *variable; /**< Jméno proměnné, na hodnotě nezáleží. */
    void (Scenarios::*check)(); /**< Vyhodnocení jednoho snímku. */
};

/** @brief Pořadí rozhoduje, když je nastavených proměnných víc: platí první nalezená. */
static const Scenario table[]={
    {"TAPEMZ_NAV_DPI",&Scenarios::navDpi},
    {"TAPEMZ_ZIP",&Scenarios::zip},
    {"TAPEMZ_LOCATE",&Scenarios::locate},
    {"TAPEMZ_WELCOME",&Scenarios::welcome},
    {"TAPEMZ_MEDIA",&Scenarios::media},
    {"TAPEMZ_Z80",&Scenarios::listing},
    {"TAPEMZ_LIST",&Scenarios::listing},
    {"TAPEMZ_SHEET",&Scenarios::sheet},
    {"TAPEMZ_ROUTE",&Scenarios::route},
    {"TAPEMZ_FAR_HEX",&Scenarios::farHex},
    {"TAPEMZ_MASK",&Scenarios::mask},
    {"TAPEMZ_TAB",&Scenarios::tab},
    {"TAPEMZ_HEX_TAB",&Scenarios::hexTab},
    {"TAPEMZ_KEY_UP",&Scenarios::keyUp},
    {"TAPEMZ_KEYS",&Scenarios::keys},
    {"TAPEMZ_SORT",&Scenarios::sort},
    {"TAPEMZ_BALANCE",&Scenarios::balance},
    {"TAPEMZ_SIDES",&Scenarios::sides},
    {"TAPEMZ_JOIN",&Scenarios::join},
    {"TAPEMZ_PUT",&Scenarios::put},
    {"TAPEMZ_EXTRACT_ONE",&Scenarios::extractOne},
    {"TAPEMZ_EXTRACT_ROWS",&Scenarios::extractRows},
    {"TAPEMZ_BATCH_SIDE",&Scenarios::batchSide},
    {"TAPEMZ_BATCH_DECODE",&Scenarios::batchDecode},
    {"TAPEMZ_BATCH_CSV",&Scenarios::batchCsv},
    {"TAPEMZ_BATCH_DETAIL",&Scenarios::batchDetail},
    {"TAPEMZ_BATCH_WRITE",&Scenarios::batchWrite},
    {"TAPEMZ_COLLECTION",&Scenarios::collection},
    {"TAPEMZ_BASIC",&Scenarios::basic},
    {"TAPEMZ_EXPORT_JSON",&Scenarios::exportJson},
    {"TAPEMZ_HYSTERESIS",&Scenarios::hysteresis},
    {"TAPEMZ_CANCEL_LINK",&Scenarios::cancelLink},
    {"TAPEMZ_REPLAY",&Scenarios::replay},
    {"TAPEMZ_WIDTHS",&Scenarios::widths},
    {"TAPEMZ_ZX_CREATE",&Scenarios::zxCreate},
    {"TAPEMZ_PART_PREVIEW",&Scenarios::partPreview},
    {"TAPEMZ_INSERT_CLOCK",&Scenarios::insertClock},
    {"TAPEMZ_CLOCK",&Scenarios::clock},
    {"TAPEMZ_SETTINGS_DPI",&Scenarios::settingsDpi},
    {"TAPEMZ_AUDIO_SETTINGS",&Scenarios::audioSettings},
    {"TAPEMZ_GRAPH",&Scenarios::graph},
    {"TAPEMZ_HARDWARE",&Scenarios::hardware},
    {"TAPEMZ_BRANCH",&Scenarios::branch},
    {"TAPEMZ_WRAP",&Scenarios::wrap},
    {"TAPEMZ_MOVE_UNIT",&Scenarios::moveUnit},
    {"TAPEMZ_RENAME",&Scenarios::rename},
    {"TAPEMZ_BYTE",&Scenarios::byte},
    {"TAPEMZ_TAGS",&Scenarios::tags},
    {"TAPEMZ_WAVE_TAIL",&Scenarios::waveTail},
    {"TAPEMZ_WAVE_SCAN",&Scenarios::waveScan},
    {"TAPEMZ_HANDLES",&Scenarios::handles},
    {"TAPEMZ_REMOVE",&Scenarios::remove},
    {"TAPEMZ_REORDER",&Scenarios::reorder},
    {"TAPEMZ_FORMAT_FILTER",&Scenarios::formatFilter},
    {"TAPEMZ_PICK_FILES",&Scenarios::pickFiles},
    {"TAPEMZ_INPUT_FOLDER",&Scenarios::inputFolder},
    {"TAPEMZ_FOLDER",&Scenarios::folder},
    {"TAPEMZ_LITERAL",&Scenarios::literal},
    {"TAPEMZ_PLACES",&Scenarios::places},
    {"TAPEMZ_ZOOM",&Scenarios::zoom},
    {"TAPEMZ_RESET",&Scenarios::reset},
};

bool Scenarios::run() {
    if (closeReadTest) { closeRead(); return true; }
    if (switchTest) { switchTape(); return true; }
    if (pickTest) { pick(); return true; }
    if (dragTest) { drag(); return true; }
    if (watchTest) { watch(); return true; }
    if (!testing) return false;
    for (const auto &item:table) if (SDL_getenv(item.variable)) {
        (this->*item.check)();
        return true;
    }
    basics();
    return true;
}

bool probeScenario(const ProbeContext &context,bool batchBusy) {
    return Scenarios(context,batchBusy).run();
}

void Scenarios::branch() {
    if (*SDL_getenv("TAPEMZ_BRANCH")=='E') editBranch();
    else insertBranch();
}

void Scenarios::closeRead() {
    if (frame==1) newPane();
    if (frame==5) {
        // První požadavek už má pracovní vlákno, další dva čekají ve frontě.
        const auto host=panes.rbegin()->first;
        const auto id=panes.rbegin()->second;
        if (!host || !id || id==SDL_GetWindowID(window) || tapes.size()!=1)
            error="GUI probe: no secondary viewport for pending input";
        else {
            open(SDL_getenv("TAPEMZ_CLOSE_READ"),host);
            open(SDL_getenv("TAPEMZ_CLOSE_READ"),host);
            open(SDL_getenv("TAPEMZ_KEEP_READ"),0);
            pumpInput(false);
            if (!reader.busy() || readerHost!=host || requests.size()!=2)
                error="GUI probe: read was not queued";
            SDL_Event close{};
            close.type=SDL_EVENT_WINDOW_CLOSE_REQUESTED;
            close.window.windowID=id;
            if (!SDL_PushEvent(&close)) error=SDL_GetError();
        }
    }
    if (frame==6 && (panes.size()!=1 || !reader.cancel || requests.size()!=1 || requests.front().host))
        error="GUI probe: closing the owner did not isolate its queued requests";
    if (frame==20) {
        pumpInput(true);
        if (panes.size()!=1 || tapes.size()!=2 || tapes[0]->host || tapes[1]->host ||
            tapes[1]->path!=Preferences::absolutePath(SDL_getenv("TAPEMZ_KEEP_READ")) ||
            prefs.recent.size()!=2 || !requests.empty())
            error="GUI probe: unexpected tape after closing the read owner";
        running=false;
    }
    ++frame;
    if (!error.empty()) running=false;
}

void Scenarios::switchTape() {
    if (tapes.size()!=2 || panes.size()!=2) error="Expected two tapes in separate windows";
    else if (frame==11 && (!popupActive || switcher.selected!=tapes[0]->identity))
        error="Tape path filter did not select the first document";
    else if (frame==16 && (popupActive || active!=0 || focus!=tapes[0]->host))
        error="Tape switch to the main window failed";
    else if (frame==33 && (popupActive || active!=1 || focus!=tapes[1]->host))
        error="Arrow selection did not restore the second document";
    else if (frame==44 && (!popupActive || !switcher.modified || switcher.selected!=tapes[0]->identity))
        error="Unsaved tape filter did not select the modified tape";
    else if (frame==48 && (!popupActive || switcher.selected))
        error="Unmatched tape filter did not clear selection";
    else if (frame==54 && (popupActive || active!=1 || focus!=tapes[1]->host))
        error="Cancelling the tape switch changed the active document";
    if (++frame==55 || !error.empty()) running=false;
}

void Scenarios::pick() {
    // Sonda čeká na výsledek úlohy v daném okně. Časový limit hlídá spouštěč.
    if (((frame==44 || frame==224) && reader.busy()) ||
        ((frame==89 || frame==134 || frame==179) && writer.busy())) SDL_Delay(2);
    else ++frame;
    if (frame==20 && (!browserActive() || panes.size()!=2 || !focus))
        error="GUI probe: open dialog in a new window failed";
    if (frame==30) focus=0;
    const auto savePath=SDL_getenv("TAPEMZ_PICK_SAVE");
    if (frame==45) {
        if (error.empty() && (browserActive() || tapes.size()!=1 || indexFor(0)!=1 ||
            indexFor(1)!=0 || tapes[0]->path!=Preferences::absolutePath(SDL_getenv("TAPEMZ_PICK"))))
            error="GUI probe: unexpected file or target window";
        if (SDL_getenv("TAPEMZ_PICK_FOLDERS") && (prefs.folders.size()!=1 ||
            prefs.openDir.empty() || prefs.folders.front()!=prefs.openDir || !prefs.saveDir.empty()))
            error="GUI probe: open folder not remembered";
        if (!savePath || !error.empty()) running=false;
    }
    if (frame==90) {
        if (error.empty() && (browserActive() || writer.busy() || !writer.success ||
            tapes[0]->path!=Preferences::absolutePath(savePath) || tapes[0]->diskHash.empty()))
            error="GUI probe: save in the second window failed";
        if (SDL_getenv("TAPEMZ_PICK_FOLDERS") && (prefs.folders.size()!=2 ||
            prefs.folders.front()!=prefs.saveDir || prefs.folders.back()!=prefs.openDir))
            error="GUI probe: expected a separate export folder";
        if (!SDL_getenv("TAPEMZ_PICK_COPY") || !error.empty()) running=false;
        else {
            auto &dst=*tapes[0];
            auto changed=dst.bytes;
            if (changed.size()>128) changed[1]='Q';
            if (!dst.edit(tape::Action::Replace,changed) || !dst.dirty()) {
                error="GUI probe: cannot prepare edited tape";
                running=false;
            }
            dst.refresh=true;
        }
    }
    if ((frame==95 && (!ui::IsKeyDown(ImGuiKey_RightAlt) || !ui::IsKeyDown(ImGuiKey_S) ||
                       !ui::GetIO().KeyCtrl || !ui::GetIO().KeyAlt)) ||
        (frame>=95 && frame<=102 && (browserActive() || !tapes[0]->dirty())) ||
        (frame==109 && !browserActive())) {
        error=frame==109 ? "GUI probe: left Alt did not open Save Copy As" :
              frame==95 && !browserActive() ? "GUI probe: missing AltGr key event" :
              "GUI probe: AltGr triggered Save Copy As";
        running=false;
    }
    if (frame==135 && SDL_getenv("TAPEMZ_PICK_FOLDERS") &&
        (prefs.folders.size()!=2 || prefs.folders.front()!=prefs.openDir || prefs.openDir!=prefs.saveDir)) {
        error="GUI probe: returning to the input folder created a duplicate";
        running=false;
    }
    if (frame==135 && (browserActive() || writer.busy() || !writer.success ||
        writer.owner || !tapes[0]->dirty() || tapes[0]->path!=Preferences::absolutePath(savePath))) {
        error="GUI probe: Save Copy As changed the active document";
        running=false;
    }
    if (frame==180) {
        if (writer.busy() || !writer.success || tapes[0]->dirty() ||
            writer.owner!=tapes[0]->identity || tapes[0]->path!=Preferences::absolutePath(savePath))
            error="GUI probe: confirmed Save failed";
        if (error.empty()) {
            auto &dst=*tapes[0];
            auto changed=dst.bytes;
            if (changed.size()>128) changed[1]='R';
            if (!dst.edit(tape::Action::Replace,changed) || !dst.dirty())
                error="GUI probe: cannot prepare reload";
            dst.show(Hex);
        }
    }
    if (frame==180 && !error.empty()) running=false;
    if (frame==188 && !popupActive) error="GUI probe: F5 did not request confirmation";
    if (frame==194 && (popupActive || !tapes[0]->dirty() || tapes[0]->bytes.at(1)!='R' ||
                      !tapes[0]->undoable() || reader.busy()))
        error="GUI probe: cancelling reload changed the tape";
    if (frame==225) {
        if (reader.busy() || reader.owner || tapes.size()!=1 || indexFor(1)!=0 || tapes[0]->dirty() ||
            tapes[0]->diskHash!=writer.digest || tapes[0]->path!=Preferences::absolutePath(savePath) ||
            tapes[0]->panel!=Hex || tapes[0]->undoable() || tapes[0]->bytes.at(1)!='Q' || tapes[0]->identity==writer.owner)
            error="GUI probe: confirmed reload did not restore saved data and window";
        running=false;
    }
}

void Scenarios::drag() {
    ++frame;
    if (groupTest && SDL_getenv("TAPEMZ_CHECKS") && tapes.size()==2) {
        const auto &t=*tapes[1];
        if (frame==9 && (t.unmarked || !t.marked.empty() || t.selected!=0))
            error="GUI probe: the check did not select the row";
        if (frame==15 && (t.unmarked || t.marked!=std::vector<unsigned>{0,2,3,4}))
            error="GUI probe: header did not select the filtered rows";
    }
    if (groupTest && frame==23 && (tapes.size()!=2 || tapes[1]->marked!=std::vector<unsigned>{0,3,4}))
        error="GUI probe: filtered Ctrl/Shift selection failed";
    if (!error.empty() || frame==(groupTest ? 50 : 22)) {
        running=false;
        std::vector<unsigned> rows{0};
        if (groupTest) rows=clipboardTest ? std::vector<unsigned>{0,2,3,4} : std::vector<unsigned>{0,3,4};
        if (!error.empty()) return;
        if (tapes.size()!=2 || tapes[0]->doc->count!=4+rows.size() || tapes[1]->doc->count!=(groupTest ? 5u : 1u) ||
            !tapes[0]->dirty() || tapes[1]->dirty() || !panes.rbegin()->second ||
            panes.rbegin()->second==SDL_GetWindowID(window))
            error="GUI probe: transfer between tape windows failed";
        else {
            auto &dst=*tapes[0];
            auto &src=*tapes[1];
            unsigned at=SDL_getenv("TAPEMZ_APPEND") ? 4 : 1;
            for (auto row:rows) {
                auto source=dst.origin(at);
                auto &out=dst.doc->entries[at++];
                auto &in=src.doc->entries[row];
                if (!source.valid() || source.source->digest!=src.diskHash || source.offset!=in.offset ||
                    source.size!=in.size || source.source->path!=src.path)
                    error="GUI probe: missing origin after transfer";
                if (src.doc->format==TAPE_MZF && dst.doc->format==TAPE_TMZ) {
                    tape::Bytes rebuilt(in.size);
                    if (out.id!=0x46 || tape_entry_mzf(&out,rebuilt.data(),in.size)!=in.size ||
                        !std::equal(rebuilt.begin(),rebuilt.end(),src.bytes.begin()+in.offset))
                        error="GUI probe: converted MZF mismatch";
                } else {
                    const unsigned prefix=src.doc->format==TAPE_TAP && dst.doc->format!=TAPE_TAP ? 3 : 0;
                    if ((prefix && out.id!=0x10) || out.size!=in.size+prefix ||
                        !std::equal(src.bytes.begin()+in.offset,src.bytes.begin()+in.offset+in.size,
                                    dst.bytes.begin()+out.offset+prefix))
                        error="GUI probe: unexpected copied bytes or order";
                }
            }
            if (!dst.travel(false) || dst.dirty() || dst.doc->count!=4 ||
                !dst.travel(true) || dst.doc->count!=4+rows.size()) {
                error="GUI probe: group undo or redo failed";
            } else {
                at-=unsigned(rows.size());
                for (auto row:rows) {
                    auto source=dst.origin(at++);
                    if (!source.valid() || source.source->digest!=src.diskHash ||
                        source.offset!=src.doc->entries[row].offset || source.size!=src.doc->entries[row].size)
                        error="GUI probe: missing origin after redo";
                }
            }
        }
    }
}

void Scenarios::watch() {
    if (!frame++ && !SDL_SaveFile((settings+".ready").c_str(),"1",1)) {
        error=SDL_GetError();
        running=false;
    }
    if (prefs.language=="cs" && !prefs.inspector && !tapes.empty() &&
        !tapes[active]->showInspector && SDL_getenv("TAPEMZ_EXPECT") &&
        !SDL_strcmp(_("Settings"),SDL_getenv("TAPEMZ_EXPECT"))) running=false;
    if (SDL_GetTicks()>45000) { error="Settings sync timed out"; running=false; }
    SDL_Delay(20);
}

void Scenarios::navDpi() {
    if (frame==31 && reader.busy()) SDL_Delay(2);
    else ++frame;
    if (frame==6 && (!welcomeFits || !tapes.empty())) error="GUI probe: no initial welcome actions";
    if (frame==12 && !browserActive()) error="GUI probe: Ctrl+O missed file browser";
    if (frame>=35 && frame<=75 && tapes.size()!=1) error="GUI probe: failed to open Japanese path";
    if (tapes.size()==1) {
        const auto &t=*tapes.front();
        if (frame==39 && (t.panel!=Records || !mediaFits || t.doc->count!=2 || t.issues!=1))
            error="GUI probe: missing title or issue count "+std::to_string(t.issues);
        if (frame==48 && (t.selected!=1 || t.marked!=std::vector<unsigned>{0,1}))
            error="GUI probe: Shift+Down missed damaged program";
        if (frame==53 && (t.panel!=Report || t.rows!=std::vector<unsigned>{1}))
            error="GUI probe: no damaged program in report";
        if (frame==59 && (t.panel!=Hex || t.match!=147u || t.address!=147u || t.span!=2))
            error="GUI probe: diagnostic did not select header length";
        if (frame==66 && !popupActive) error="GUI probe: keyboard missed Settings";
        if (frame==74 && (popupActive || t.panel!=Hex || t.dirty()))
            error="GUI probe: Escape did not return to unchanged detail";
    }
    if (frame==84 && (!tapes.empty() || !welcomeFits)) error="GUI probe: Ctrl+W missed welcome";
    mediaFits=welcomeFits=false;
    if (!error.empty() || frame==84) running=false;
}

void Scenarios::zip() {
    ++frame;
    const auto digest=SDL_getenv("TAPEMZ_ZIP");
    const bool dismiss=!SDL_strcmp(digest,"cancel");
    if (frame==5 && (reader.busy() || !reader.archive || !reader.choose ||
        !probeVisible("zipSecond") || !probeVisible("zipOpen")))
        error="GUI probe: no ZIP selection";
    if (frame==27) {
        pumpInput(true);
        if (reader.busy() || reader.choose || reader.archive || tapes.size()!=(dismiss ? 0u : 1u))
            error="GUI probe: wrong ZIP result "+error;
        else if (!dismiss) {
            auto &t=*tapes.front();
            auto source=t.origin(0);
            if (t.doc->format!=TAPE_MZF || !t.dirty() || t.saved || !t.diskHash.empty() ||
                !source.valid() || source.source->digest!=digest || source.source->path!=t.path ||
                t.path.find("!/sub/AB##CD.mzf")==std::string::npos ||
                tape::fingerprint(t.bytes)!=digest || prefs.recent.empty() || prefs.recent.front()!=reader.path)
                error="GUI probe: wrong ZIP member or history";
        }
    }
    const auto dest=SDL_getenv("TAPEMZ_ZIP_SAVE");
    if (frame==72 && dest && (browserActive() || writer.busy() || !writer.success ||
        tapes.empty() || tapes.front()->dirty() || tapes.front()->diskHash!=digest ||
        tapes.front()->path!=Preferences::absolutePath(dest)))
        error="GUI probe: ZIP member save failed "+error;
    if (!error.empty() || frame==(dest ? 72 : 27)) running=false;
}

void Scenarios::locate() {
    ++frame;
    if ((frame==12 || frame==34) && !browserActive()) error="GUI probe: no recent file picker";
    if (frame==22 && (browserActive() || !tapes.empty() || prefs.recent.size()!=2 ||
        prefs.recent.front().find("original.mzf")==std::string::npos))
        error="GUI probe: changed history after cancelling";
    if (frame==63) {
        auto path=Preferences::absolutePath(SDL_getenv("TAPEMZ_LOCATE"));
        if (browserActive() || tapes.size()!=1 || tapes.front()->path!=path ||
            prefs.recent.size()!=2 || prefs.recent.front()!=path ||
            prefs.recent.back().find("other.mzf")==std::string::npos)
            error="GUI probe: failed to replace a recent path";
        else if (!syncPrefs.exchange(settings,prefs,true))
            error="GUI probe: failed to save the located file";
    }
    if (!error.empty() || frame==63) running=false;
}

void Scenarios::welcome() {
    if (++frame==7) {
        if (!welcomeFits || !tapes.empty()) error="GUI probe: welcome actions clipped";
        running=false;
    }
    welcomeFits=false;
}

void Scenarios::media() {
    if (++frame==10) {
        if (!mediaFits || tapes.size()!=1 || tapes.front()->panel!=Records)
            error="GUI probe: missing or clipped MZT title";
        running=false;
    }
    mediaFits=false;
}

void Scenarios::listing() {
    const bool listing=SDL_getenv("TAPEMZ_LIST")!=nullptr;
    const unsigned address=listing ? 128 : 129;
    if (frame==56 && writer.busy()) SDL_Delay(2);
    else ++frame;
    if (tapes.size()!=1) error="GUI probe: no program";
    else {
        const auto &t=*tapes[0];
        if (frame==23 && (t.panel!=Hex || t.match!=size_t(address) || t.address!=address || t.span!=(listing ? 13u : 4u)))
            error="GUI probe: source line not selected in Hexdump";
        if (frame==38 && !browserActive()) error="GUI probe: no listing output dialog";
        if (frame==60 && (browserActive() || !writer.success || t.dirty()))
            error="GUI probe: program listing not saved";
    }
    if (!error.empty() || frame==60) running=false;
}

void Scenarios::sheet() {
    if (frame==48 && writer.busy()) SDL_Delay(2);
    else ++frame;
    if (frame==23 && (tapes.size()!=2 || !tapes[active]->sheetB || !popupActive))
        error="GUI probe: no second side selected";
    if (frame==30 && !browserActive()) error="GUI probe: no HTML path dialog";
    if (frame==51 && (browserActive() || !writer.success || tapes[0]->dirty() || tapes[1]->dirty()))
        error="GUI probe: cannot save cassette labels";
    if (!error.empty() || frame==51) running=false;
}

void Scenarios::route() {
    if (tapes.size()!=1) error="GUI probe: no route input";
    else {
        const auto &t=*tapes.front();
        const auto &deck=t.tools.deck;
        if (frame==17 && t.tools.future.valid()) SDL_Delay(2);
        else ++frame;
        using Order=std::vector<unsigned>;
        if (frame==18 && deck.signal.route.size()!=4)
            error="GUI probe: missing route "+t.tools.result.error;
        if (frame==27 && (t.panel!=Records || !probeVisible("sortTime")))
            error="GUI probe: no time column";
        if (frame==33 && t.sorted!=Order{0,2,4,1,3})
            error="GUI probe: wrong first visit order";
        if (frame==41) {
            unsigned count=0;
            auto hit=deck.firstVisit(2,&count);
            if (t.selected!=2 || !hit || count!=2 || hit->begin!=4410 || hit->end!=6615 ||
                deck.head!=4410 || deck.firstVisit(3)) error="GUI probe: first visit missed";
        }
        if (frame==47 && (t.sorted!=Order{4,2,0,1,3} || deck.head!=4410 || t.dirty()))
            error="GUI probe: wrong descending time order";
    }
    if (!error.empty() || frame==47) running=false;
}

void Scenarios::farHex() {
    ++frame;
    if (tapes.size()!=1) error="GUI probe: no large file";
    else if (frame==20 || frame==30 || frame==42) {
        const auto &t=*tapes.front();
        const unsigned last=unsigned(t.bytes.size()-1);
        const bool valid=frame==20 ? t.address==last : frame==30 ?
            (t.address<last && last-t.address<=16) : !t.address;
        if (t.panel!=Hex || !valid || t.match!=t.address || !probeVisible("hit0") || t.dirty())
            error="GUI probe: invisible byte at "+std::to_string(t.address)+" frame "+std::to_string(frame);
    }
    if (frame==53 && (!popupActive || !probeVisible("manualHex"))) error="GUI probe: wrong F1 topic";
    if (frame==65 && (!popupActive || !probeVisible("manualKeys"))) error="GUI probe: wrong shortcut topic";
    if (!error.empty() || frame==65) running=false;
}

void Scenarios::mask() {
    ++frame;
    if (tapes.size()!=1) error="GUI probe: no hex search input";
    else if (frame==22 || frame==28 || frame==34 || frame==40) {
        const auto &t=*tapes.front();
        const unsigned expected=frame==22 || frame==34 ? 128 : 130;
        if (t.panel!=Hex || t.match!=expected || t.span!=3 || t.address!=expected || t.dirty())
            error="GUI probe: wrong masked result at frame "+std::to_string(frame)+" "+t.findError;
        if (!probeVisible("hit0") || !probeVisible("hit1") || !probeVisible("hit2"))
            error="GUI probe: masked match not visible at frame "+std::to_string(frame);
    }
    if (tapes.size()==1 && frame>40) {
        const auto &t=*tapes.front();
        if (frame==46 && (t.address!=132 || t.span!=1)) error="GUI probe: no last byte";
        if (frame==55 && (t.address!=130 || t.span!=3 || t.match!=130)) error="GUI probe: no reverse hex range";
        if (frame==61 && (t.address!=131 || t.span!=2 || t.match!=131)) error="GUI probe: wrong shortened range";
        if ((frame==67 || frame==77) && (t.address || t.match!=0)) error="GUI probe: missed first byte";
        if (frame==72 && (!t.address || t.span!=1)) error="GUI probe: no page movement";
        if (frame==96 && (t.address!=132 || t.span!=5 || t.match!=128 || t.dirty()))
            error="GUI probe: wrong text drag "+std::to_string(t.address)+"/"+std::to_string(t.span);
    }
    if (frame==125 && tapes.size()==1) {
        const auto &t=*tapes.front();
        char glyph[8];
        hexCharacter(t.hexCharset,0x41,glyph);
        char expected[8];
        mzglyphs_to_utf8_buf(mz_vcode_from_ascii_dump(0x41,MZ_VCODE_JP),MZGLYPHS_JP1,expected);
        if (t.hexCharset!=HexCharset::JpCg1 || SDL_strcmp(glyph,expected) || t.match!=128 ||
            t.span!=5 || t.address!=132 || t.dirty() || !probeVisible("hit4"))
            error="GUI probe: wrong CG conversion or selection "+std::to_string(int(t.hexCharset));
    }
    if (!error.empty() || frame==125) running=false;
}

void Scenarios::tab() {
    if (++frame==56) {
        if (welcomeFocus!=7 || !tapes.empty() || prefs.recent.empty())
            error="GUI probe: missing welcome tab stops, visited mask "+std::to_string(welcomeFocus);
        running=false;
    }
}

void Scenarios::hexTab() {
    ++frame;
    if (frame==27 || frame==37 || frame==45) {
        // InputScalar drží rozepsané znaky odděleně až do potvrzení.
        const auto edit=ui::GetInputTextState(ui::GetActiveID());
        const bool valid=frame!=37 || (edit && edit->TextA.Data && !SDL_strcmp(edit->TextA.Data,"2A"));
        if (!valid || tapes.size()!=1 || tapes.front()->panel!=Hex || tapes.front()->address!=31 ||
            tapes.front()->match!=31 || tapes.front()->span!=1 || tapes.front()->dirty())
            error="GUI probe: unexpected hex offset at frame "+std::to_string(frame)+
                (tapes.empty() ? " no tape" : " address "+std::to_string(tapes.front()->address)+
                " selected "+std::to_string(tapes.front()->match.value_or(UINT32_MAX))+
                " editing "+std::to_string(ui::GetIO().WantTextInput));
        if (frame==45 || !error.empty()) running=false;
    }
}

void Scenarios::keyUp() {
    ++frame;
    if (frame==6 || frame==10 || frame==14) {
        const bool down=frame==6;
        if (ui::GetIO().KeyCtrl!=down || ui::IsKeyDown(ImGuiKey_LeftCtrl)!=down)
            error="GUI probe: unexpected Ctrl state at frame "+std::to_string(frame);
    }
    if (!error.empty() || frame==14) running=false;
}

void Scenarios::keys() {
    ++frame;
    if (tapes.size()!=1) error="GUI probe: no keyboard input";
    else {
        const auto &t=*tapes[0];
        using Order=std::vector<unsigned>;
        if (frame==14 && t.selected!=99) error="GUI probe: Home missed sorted start";
        if (frame==18 && (t.selected>=99 || t.selected<50)) error="GUI probe: wrong Page Down distance";
        if (frame==22 && t.selected!=99) error="GUI probe: Page Up missed start";
        if (frame==26 && (t.selected || !probeVisible("activeRecord"))) error="GUI probe: End missed last row";
        if (frame==30 && t.selected!=1) error="GUI probe: Up missed sorted row";
        if (frame==34 && (t.marked!=Order{1,2} || t.selected!=2)) error="GUI probe: wrong Shift+Up range";
        if (frame==40 && (!t.marked.empty() || t.selected!=1)) error="GUI probe: wrong Shift+Down range";
        if (frame==48 && t.selected!=1) error="GUI probe: Home escaped filter";
        if (frame==57 && (t.panel!=Records || t.rows.size()!=10)) error="GUI probe: Enter escaped filter";
        if (frame==65 && t.selected!=98) error="GUI probe: filtered Down missed row "+std::to_string(t.selected);
        if (frame==70 && (t.panel!=Hex || t.selected!=98 || t.dirty())) error="GUI probe: Enter missed detail";
    }
    if (!error.empty() || frame==70) running=false;
}

void Scenarios::sort() {
    ++frame;
    if (tapes.size()!=1) error="GUI probe: no sort input";
    else {
        const auto &t=*tapes[0];
        using Order=std::vector<unsigned>;
        if (frame==10 && (t.sorted!=Order{1,3,0,2} || t.reorderable() || t.selected!=0))
            error="GUI probe: wrong name order";
        if (frame==24 && (t.marked!=Order{1,3} || t.selected!=3))
            error="GUI probe: wrong sorted range";
        if (frame==31 && (t.sorted!=Order{2,0,3,1} || t.marked!=Order{1,3} || t.position(3)!=2))
            error="GUI probe: wrong descending order";
        if (frame==39 && (!t.reorderable() || t.displayRows()!=Order{0,1,2,3}))
            error="GUI probe: sorting did not reset";
        if (frame==48 && t.sorted!=Order{1,2,0,3}) error="GUI probe: unstable byte order";
        if (frame==55 && t.marked!=Order{0,1,2,3}) error="GUI probe: wrong physical order of selected group";
        if (frame==70 && (t.displayRows()!=Order{3} || t.position(3)!=0 || t.position(0)!=1 || t.reorderable()))
            error="GUI probe: filter lost sorted rows";
        if (t.dirty() || t.undoable()) error="GUI probe: sorting modified the tape";
    }
    if (!error.empty() || frame==70) running=false;
}

void Scenarios::balance() {
    if (frame==37 && tapes.size()==1 && tapes.front()->editor.sides.a.empty() &&
        tapes.front()->editor.sides.error.empty()) SDL_Delay(2);
    else ++frame;
    if (frame==10 && (tapes.size()!=1 || tapes.front()->selected!=1))
        error="GUI probe: no initial split position";
    if (frame==41 && (tapes.size()!=1 || tapes.front()->selected!=2 ||
        tapes.front()->dirty() || tapes.front()->editor.sides.originsA.size()!=2 ||
        tapes.front()->editor.sides.originsB.size()!=2))
        error="GUI probe: wrong proposed split";
    if (frame==56 && (tapes.size()!=3 || tapes[0]->dirty() || !tapes[1]->dirty() || !tapes[2]->dirty() ||
        tapes[1]->doc->count!=2 || tapes[2]->doc->count!=2 || tapes[1]->origin(0).offset ||
        tapes[2]->origin(0).offset!=258 || tapes[1]->bytes!=tapes[2]->bytes))
        error="GUI probe: wrong balanced sides";
    if (!error.empty() || frame==56) running=false;
}

void Scenarios::sides() {
    ++frame;
    if (frame==10 && (tapes.size()!=1 || tapes[0]->selected!=1)) error="GUI probe: no split position";
    if (frame==64 && !probeVisible("splitOver")) error="GUI probe: missing side A overrun";
    if (frame==70 && !probeVisible("splitExact")) error="GUI probe: wrong side B remaining time";
    if (frame==82 && (tapes.size()!=3 || tapes[0]->dirty() || !tapes[1]->dirty() || !tapes[2]->dirty() ||
        tapes[1]->bytes.size()!=13 || tapes[2]->bytes.size()!=13 ||
        tapes[1]->bytes[11]!=0x61 || tapes[2]->bytes[11]!=0x60))
        error="GUI probe: wrong split documents";
    if (frame==82 && tapes.size()==3) for (unsigned i=0;i<2;++i) {
        auto source=tapes[i+1]->origin(0);
        if (!source.valid() || source.source!=tapes[0]->origin(i).source ||
            source.offset!=10+3*i || source.size!=3)
            error="GUI probe: wrong split source";
    }
    if (!error.empty() || frame==82) running=false;
}

void Scenarios::join() {
    if (frame==36 && probeVisible("putBusy")) SDL_Delay(2);
    else ++frame;
    if (!selection.preview.error.empty()) error=selection.preview.error;
    if ((frame==25 || frame==42) && (!probeVisible("footerCancel") ||
        !probeVisible(frame==25 ? "putPreview" : "putAppend")))
        error="GUI probe: missing assembly action or cancel button";
    if (frame==49) {
        const bool mzt=!SDL_strcmp(SDL_getenv("TAPEMZ_JOIN"),"MZT");
        if (tapes.size()!=3 || !tapes.back()->dirty() || tapes.back()->doc->count!=2 ||
            tapes.back()->doc->format!=(mzt ? TAPE_MZF : TAPE_TMZ))
            error="GUI probe: missing combined tape";
        else for (unsigned i=0;i<2;++i) {
            auto source=tapes.back()->origin(i);
            if (!source.valid() || source.source->path!=tapes[i]->path ||
                source.source->digest!=tapes[i]->diskHash || source.offset ||
                source.size!=tapes[i]->bytes.size() || tapes[i]->dirty())
                error="GUI probe: wrong combined tape origin "+std::to_string(i)+" "+
                      (source.valid() ? source.source->path : "(invalid)")+" / "+tapes[i]->path;
        }
    }
    if (!error.empty() || frame==49) running=false;
}

void Scenarios::put() {
    if (frame==36 && probeVisible("putBusy")) SDL_Delay(2);
    else ++frame;
    auto drop=SDL_getenv("TAPEMZ_PUT_DROP");
    unsigned boundary=drop ? unsigned(SDL_atoi(drop)) : 1;
    const unsigned expectedCount=innerDrop ? 2 : 1;
    if (innerDrop && frame==5 && (tapes.size()!=2 || panes.size()!=2 || !tapes.back()->host ||
        panes.rbegin()->second!=SDL_GetWindowID(window)))
        error="GUI probe: expected a secondary document in the shared viewport";
    if (drop && tapes.size()==expectedCount) {
        auto &t=*tapes.back();
        auto &map=t.fileRows;
        if (frame==6 || frame==10 || frame==18 || frame==22) {
            if (map.visible.empty() || map.visible.front().index) error="GUI probe: missing drop row";
            else {
                const auto &area=map.visible.front().area;
                auto send=[&](SDL_EventType kind) {
                    SDL_Event e{};
                    e.type=kind;
                    e.drop.windowID=SDL_GetWindowID(window);
                    e.drop.x=area.GetCenter().x;
                    e.drop.y=area.Min.y+area.GetHeight()*(boundary ? .75f : .25f);
                    if (kind==SDL_EVENT_DROP_FILE) e.drop.data=SDL_getenv("TAPEMZ_PUT");
                    if (auto text=SDL_getenv("TAPEMZ_PUT_TEXT")) {
                        if (kind==SDL_EVENT_DROP_FILE) {
                            e.type=SDL_EVENT_DROP_TEXT;
                            e.drop.data=text;
                        }
                        if (kind!=SDL_EVENT_DROP_POSITION) e.drop.x=e.drop.y=0;
                    }
                    if (!SDL_PushEvent(&e)) error=SDL_GetError();
                };
                if (frame==6 || frame==18) {
                    send(SDL_EVENT_DROP_BEGIN);
                    send(SDL_EVENT_DROP_POSITION);
                } else {
                    send(SDL_EVENT_DROP_FILE);
                    send(SDL_EVENT_DROP_COMPLETE);
                }
            }
        }
        if ((frame==9 || frame==21) && map.highlight!=boundary) error="GUI probe: wrong drop highlight";
        if ((frame==13 || frame==28) && (!selection.fromDrop || selection.put.boundary!=boundary ||
            selection.owner!=t.identity || t.dirty())) error="GUI probe: wrong drop target";
        if (frame==17 && (!selection.files.empty() || selection.owner || t.dirty() || t.undoable()))
            error="GUI probe: cancelled drop changed the tape";
    }
    if (!drop && frame==11 && !browserActive()) error="GUI probe: no Put MZF browser";
    if (frame==28 && (browserActive() || selection.files.size()!=1 || !selection.owner))
        error="GUI probe: no Put MZF input";
    if (frame==35 && !probeVisible("putAppend") && !probeVisible("putBusy") && selection.preview.data.empty())
        error="GUI probe: no Put MZF preview "+selection.preview.error;
    if (frame==40 || frame==48 || frame==55 || frame==63) {
        if (tapes.size()!=expectedCount || (innerDrop && (tapes.front()->dirty() || tapes.front()->undoable())))
            error="GUI probe: wrong Put MZF destination";
        else {
            auto &dst=*tapes.back();
            const bool added=frame==48 || frame==63;
            const bool mzt=dst.doc->format==TAPE_MZF;
            const auto *digest=SDL_getenv(added ? "TAPEMZ_PUT_AFTER" : "TAPEMZ_PUT_BEFORE");
            auto measured=tape::fingerprint(dst.bytes);
            if (drop && added && !mzt) {
                auto parts=dst.bytes;
                // Před prvním řádkem zůstávají obě pauzy za programem.
                const auto first=boundary ? 10 : parts.size()-6;
                if (dst.doc->count!=3 || parts.size()<16 || parts[first]!=0x20 || parts[first+1]!=100 || parts[first+2] ||
                    parts[parts.size()-3]!=0x20 || parts[parts.size()-2]!=200 || parts.back())
                    error="GUI probe: dropped program replaced adjacent pauses";
                else {
                    parts.resize(parts.size()-3);
                    parts.erase(parts.begin()+first,parts.begin()+first+3);
                    measured=tape::fingerprint(parts);
                }
            }
            auto origin=dst.origin(drop || mzt ? boundary : 0);
            const auto *sha=SDL_getenv("TAPEMZ_PUT_SHA");
            if (!digest || measured!=digest || dst.dirty()!=added ||
                (added && (!origin.valid() || origin.offset || origin.size!=origin.source->length ||
                           !sha || origin.source->digest!=sha)) ||
                (drop && dst.selected!=(added ? boundary : 0)) ||
                (frame==40 && selection.preview.data.empty()))
                error="GUI probe: unexpected Put MZF result at frame "+std::to_string(frame)+" "+dst.problem;
        }
    }
    if (!error.empty() || frame==63) running=false;
}

void Scenarios::extractOne() {
    ++frame;
    if (frame==10 && !browserActive()) error="GUI probe: no extraction dialog";
    if (frame==36 && (browserActive() || tapes.size()!=1 || tapes[0]->dirty()))
        error="GUI probe: single MZF extraction did not finish cleanly";
    if (!error.empty() || frame==36) running=false;
}

void Scenarios::extractRows() {
    if ((frame==27 || frame==47) && batchBusy) SDL_Delay(2);
    else ++frame;
    if (frame==14 && (tapes.size()!=1 || tapes[0]->marked!=std::vector<unsigned>{0,2}))
        error="GUI probe: wrong MZT selection";
    if (frame==32 || frame==51) {
        if (!batchPanel || !markedBatch || batchBusy || markedBatch->items.size()!=2 ||
            markedBatch->items[0].saved!=(frame==51) || markedBatch->items[1].saved!=(frame==51))
            error="GUI probe: wrong MZF extraction at frame "+std::to_string(frame);
    }
    if (frame==60 && (batchPanel || markedBatch || batch.paths!=std::vector<std::string>{"retained.mzf"} ||
        !batch.items.empty() || tapes[0]->dirty() || tapes[0]->marked!=std::vector<unsigned>{0,2}))
        error="GUI probe: extraction changed the document or previous batch";
    if (!error.empty() || frame==60) running=false;
}

void Scenarios::batchSide() {
    if (frame==48 && batchBusy) SDL_Delay(2);
    else ++frame;
    if (frame==56) {
        if (!batchPanel || batchBusy || batch.side(0)!='B' || batch.items.size()!=1 ||
            !batch.items[0].size || batch.items[0].name!="1-B-Čtení.tmz" || batch.items[0].saved)
            error=std::string("GUI probe: wrong batch side ")+batch.side(0)+" "+batch.error;
        running=false;
    }
}

void Scenarios::batchDecode() {
    if ((frame==49 || frame==78) && batchBusy) SDL_Delay(2);
    else ++frame;
    if (frame==36 && (!batch.options.schmitt || batch.options.threshold!=.25f))
        error="GUI probe: no Schmitt threshold in batch";
    if ((frame==54 || frame==83) && (batchBusy || !batchPanel || batch.items.size()!=1 ||
        batch.items[0].saved!=(frame==83) || !batch.items[0].error.empty() || !batch.items[0].size))
        error="GUI probe: unexpected batch decode at frame "+std::to_string(frame);
    if (!error.empty() || frame==83) running=false;
}

void Scenarios::batchCsv() {
    if ((frame==16 || frame==38 || frame==81) && batchBusy) SDL_Delay(2);
    else ++frame;
    if (frame==85) {
        if (batchBusy || !batchPanel || batch.items.size()!=1 || !batch.error.empty() ||
            batch.items[0].saved!=(SDL_getenv("TAPEMZ_BATCH_PUBLISH")!=nullptr))
            error="GUI probe: unexpected status after CSV export";
        running=false;
    }
}

void Scenarios::batchDetail() {
    const bool output=*SDL_getenv("TAPEMZ_BATCH_DETAIL")=='O';
    int at=output ? 54 : 31;
    if (((frame==16 || (output && frame==38)) && batchBusy) ||
        (frame==at+20 && (reader.busy() || !requests.empty()))) SDL_Delay(2);
    else ++frame;
    if (frame==at+7 && (batchBusy || batch.items.size()!=1 || batch.items[0].saved!=output ||
        batch.items[0].detected!=TAPE_MZF || batch.items[0].renamed!=output))
        error="GUI probe: wrong batch details";
    if (frame==at+26) {
        if (batchPanel || !batch.items.empty() || tapes.size()!=1 || tapes[0]->dirty() ||
            (output ? tapes[0]->doc->format!=TAPE_TMZ : tapes[0]->panel!=Report || !tapes[0]->issues))
            error="GUI probe: batch detail did not open the requested document";
        running=false;
    }
    if (!error.empty()) running=false;
}

void Scenarios::batchWrite() {
    if ((frame==16 || frame==49 || frame==74) && batchBusy) SDL_Delay(2);
    else ++frame;
    if (frame==26 || frame==59 || frame==78) {
        if (batchBusy || !batchPanel || batch.items.size()!=1 || !batch.items[0].size ||
            !batch.items[0].error.empty() || batch.items[0].saved!=(frame==78) ||
            (frame!=78 && !probeVisible("batchLocked")))
            error="GUI probe: unexpected batch status at frame "+std::to_string(frame)+": busy "+std::to_string(batchBusy)+
                  ", panel "+std::to_string(batchPanel)+", items "+std::to_string(batch.items.size())+
                  ", saved "+std::to_string(!batch.items.empty() && batch.items[0].saved)+
                  ", locked "+std::to_string(probeVisible("batchLocked"))+
                  ", error "+(batch.items.empty() ? batch.error : batch.items[0].error);
    }
    if ((frame==33 || frame==66) && !probeVisible("batchWrite"))
        error="GUI probe: missing batch consent at frame "+std::to_string(frame);
    if (frame==41 && (batchBusy || !batch.items.empty()))
        error="GUI probe: batch preview was not discarded";
    if (!error.empty() || frame==78) running=false;
}

void Scenarios::collection() {
    if (((frame==18 || frame==57) && batchBusy) || (frame==71 && reader.busy())) SDL_Delay(2);
    else ++frame;
    if (frame==20 && (!batchPanel || batchBusy || batch.visible.size()!=2))
        error="GUI probe: no collection rows";
    if (frame==31 && (batchBusy || batch.visible.size()!=1 || batch.visible.front()!=1))
        error="GUI probe: wrong collection filter";
    if (frame==59 && (batchBusy || browserActive() || !batch.error.empty()))
        error="GUI probe: collection export failed";
    if (frame==76 && (batchPanel || tapes.size()!=1 || tapes[0]->panel!=Records ||
                     tapes[0]->selected!=1 || tapes[0]->dirty()))
        error="GUI probe: collection did not locate the second program";
    if (frame==76 && error.empty()) {
        auto &t=*tapes[0];
        t.select(0);
        const Batch::Location stale{t.path,"stale",1};
        locateEntry(t,stale);
        if (error.empty() || t.selected!=0) error="GUI probe: stale catalog selected a different entry";
        else error.clear();
    }
    if (frame==85 && (!batchPanel || batch.visible.size()!=1 || batch.visible.front()!=1))
        error="GUI probe: collection was not retained";
    if (!error.empty() || frame==85) running=false;
}

void Scenarios::basic() {
    if (frame==32 && basicImport.read.valid()) SDL_Delay(2);
    else ++frame;
    if (frame==14 && !browserActive()) error="GUI probe: no BASIC input browser";
    if (frame==34 && (basicImport.source.data.size()!=257 || SDL_strcmp(basicImport.name,"DATA")))
        error="GUI probe: BASIC data or name missing";
    if (frame==46) {
        if (!basicImport.path.empty() || tapes.size()!=1 || !tapes[0]->dirty() ||
            tapes[0]->doc->format!=TAPE_TMZ || tapes[0]->doc->count!=1)
            error="GUI probe: no new BASIC tape";
        else {
            auto data=tape::basicData(*tapes[0]);
            auto &e=tapes[0]->doc->entries[0];
            if (e.id!=0x46 || !e.header || e.header[0]!=4 || data.unusual || data.data.size()!=512 ||
                SDL_memcmp(data.data.data(),"TapeMZ!",7) || data.data[256]!=123 ||
                std::any_of(data.data.begin()+257,data.data.end(),[](uint8_t b){return b!=0;}))
                error="GUI probe: wrong BASIC data or padding";
        }
    }
    if (!error.empty() || frame==46) running=false;
}

void Scenarios::exportJson() {
    if (tapes.size()!=1) error="GUI probe: no tape to export";
    else {
        const auto &t=*tapes.front();
        const auto &work=t.tools;
        const bool wait=(frame==16 && work.future.valid()) ||
                        ((frame==44 || frame==101) && writer.busy());
        if (wait) SDL_Delay(2);
        else ++frame;
        if (frame==18 && (t.panel!=Export || work.result.data.empty() ||
                          work.result.exportJson.empty() || work.accepted))
            error="GUI probe: no export preview or premature consent";
        if (frame==46 && (browserActive() || !writer.success || work.result.data.empty() ||
                          work.accepted || work.result.exportJson.empty()))
            error="GUI probe: saving the report changed the preview";
        if (frame==21 && (browserActive() || work.accepted)) error="GUI probe: saving enabled before consent";
        if (SDL_getenv("TAPEMZ_EXPORT_KEYS") && frame==52 && (browserActive() || work.accepted))
            error="GUI probe: save shortcut bypassed consent";
        if (SDL_getenv("TAPEMZ_EXPORT_KEYS") && frame==57 && !work.accepted)
            error="GUI probe: Space did not confirm the focused conversion";
        if (frame==63 && !browserActive()) error="GUI probe: no WAV dialog to cancel";
        if (frame==71 && (browserActive() || work.result.data.empty() || !work.accepted || work.generation!=1))
            error="GUI probe: cancelling the WAV dialog lost the preview";
        if (frame==103 && (browserActive() || !writer.success || t.dirty() || t.undoable()))
            error="GUI probe: saving the rendered WAV changed the tape";
    }
    if (SDL_GetTicks()>25000) error="GUI probe: export timed out";
    if (!error.empty() || frame==103) running=false;
}

void Scenarios::hysteresis() {
    if (tapes.size()!=1) error="GUI probe: no noisy recording";
    else {
        const auto &t=*tapes.front();
        const auto &work=t.tools;
        if ((frame==2 || frame==15 || frame==28) && work.future.valid()) SDL_Delay(5);
        else ++frame;
        if (frame==18 && (!work.scan.rate || work.scanned.schmitt || !work.scan.findings.empty()))
            error="GUI probe: expected an empty first scan";
        if (frame==32 && (t.panel!=Recovery || work.scan.findings.size()!=1 ||
            !work.scanned.schmitt || work.scanned.threshold!=.25f || work.scan.scanFirst ||
            work.scan.scanLast!=t.doc->frames || work.scan.passes.size()!=1 ||
            tape::fingerprint(work.scan.data)!=SDL_getenv("TAPEMZ_HYSTERESIS") ||
            work.reviewed || t.dirty()))
            error="GUI probe: unexpected Schmitt result "+work.result.error;
    }
    if (SDL_GetTicks()>25000) error="GUI probe: Schmitt retry timed out";
    if (!error.empty() || frame==32) running=false;
}

void Scenarios::cancelLink() {
    if (tapes.size()!=1) error="GUI probe: replaced existing recording";
    else {
        const auto &t=*tapes.front();
        if (frame==2 && (t.tools.future.valid() || !t.sessionPath.empty())) SDL_Delay(5);
        else ++frame;
        if (frame==13 && (!linking || !browserActive())) error="GUI probe: recording browser not open";
        if (frame==19 && (!linking || browserActive())) error="GUI probe: wrong dialog cancelled";
        if (frame==28 && (linking || popupActive || t.dirty() || !t.tools.deck.cues.empty() ||
            !t.tools.scan.passes.empty() || tape::fingerprint(t.bytes)!=SDL_getenv("TAPEMZ_CANCEL_LINK")))
            error="GUI probe: cancelled session affected existing audio";
    }
    if (!error.empty() || frame==28) running=false;
}

void Scenarios::replay() {
    const int start=SDL_getenv("TAPEMZ_LINK_GOOD") ? 50 : 0;
    if (frame<start) {
        if (frame<25 && (!linking || !tapes.empty())) error="GUI probe: accepted mismatched audio";
        else if (frame==24 && linking->error.empty()) SDL_Delay(5);
        else if (frame==49 && linking) {
            if (!linking->error.empty()) error="GUI probe: cannot link session: "+linking->error;
            SDL_Delay(5);
        } else ++frame;
    } else if (tapes.size()!=1) error="GUI probe: no WAV for session";
    else {
        const auto &t=*tapes.front();
        const auto &work=t.tools;
        if ((frame==start+2 || frame==start+15) && (work.future.valid() || !t.sessionPath.empty())) SDL_Delay(5);
        else ++frame;
        if (frame==start+3 && (bool(SDL_getenv("TAPEMZ_LINK_COMPRESSED"))!=!t.original.empty() ||
            work.scan.rate || work.scan.passes.size()!=2 || work.deck.cues.size()!=1))
            error="GUI probe: missing saved passes or premature decode";
        if (frame==start+18 && (t.panel!=Recovery || work.scan.findings.size()!=3 || work.scan.retries!=1 ||
            work.scan.findings[1].pass!=2 || tape::fingerprint(work.scan.data)!=SDL_getenv("TAPEMZ_REPLAY") ||
            work.reviewed || t.dirty()))
            error="GUI probe: unexpected replayed data "+work.result.error;
    }
    if (SDL_GetTicks()>25000) error="GUI probe: session replay timed out at frame "+std::to_string(frame);
    if (!error.empty() || frame==start+18) running=false;
}

void Scenarios::widths() {
    ++frame;
    const bool reset=!SDL_strcmp(SDL_getenv("TAPEMZ_WIDTHS"),"reset");
    const auto &widths=prefs.inspectorWidths;
    if (reset && frame==7 && (widths.size()!=2 || widths.begin()->second!=320))
        error="GUI probe: inspector widths not restored";
    if (frame==42) {
        if (widths.size()!=(reset ? 1u : 2u) || widths.rbegin()->second!=272 ||
            widths.rbegin()->first%3!=1 || (!reset && widths.begin()->second!=320))
            error="GUI probe: unexpected inspector widths";
        for (auto [key,value]:widths) if (!error.empty())
            error+=" "+std::to_string(key)+"="+std::to_string(value);
        if (error.empty() && !syncPrefs.exchange(settings,prefs,true))
            error="GUI probe: cannot save inspector widths";
    }
    if (!error.empty() || frame==42) running=false;
}

void Scenarios::zxCreate() {
    ++frame;
    const bool raw=!SDL_strcmp(SDL_getenv("TAPEMZ_ZX_CREATE"),"bin");
    if (frame==51 || frame==74) {
        if (tapes.size()!=(raw ? 2u : 1u)) error="GUI probe: no ZX copy";
        else {
            auto &dst=*tapes.back();
            const unsigned first=raw ? 0 : 1;
            auto h=tape::zxRecord(*dst.doc,dst.bytes,first);
            auto b=tape::zxRecord(*dst.doc,dst.bytes,first+1);
            if (dst.doc->count!=first+2 || !dst.dirty() || !h.header || h.type!=3 ||
                h.name!="CODE      " || h.length!=3 || h.first!=32768 || h.stored!=h.expected ||
                !b.valid || b.size!=3 || b.flag!=255 || b.stored!=b.expected || b.stored!=(255^1^2^171) ||
                dst.bytes[b.offset]!=1 || dst.bytes[b.offset+1]!=2 || dst.bytes[b.offset+2]!=171)
                error="GUI probe: invalid ZX data "+dst.problem;
            else if (raw && (dst.doc->format!=TAPE_TAP || dst.origin(0).valid() || !dst.origin(1).valid() ||
                dst.origin(1).source->digest!=tape::fingerprint(tapes.front()->bytes)))
                error="GUI probe: wrong ZX source";
        }
    }
    if (frame==62 && !raw && (tapes.empty() || tapes.front()->doc->count!=1 || tapes.front()->dirty()))
        error="GUI probe: CODE insertion undo failed";
    if (!error.empty() || frame==(raw ? 51 : 74)) running=false;
}

void Scenarios::partPreview() {
    ++frame;
    if (tapes.size()!=1) error="GUI probe: no timing document";
    else {
        const auto &t=*tapes.front();
        if (frame==33 && !probeVisible("partInvalid")) error="GUI probe: no timing error";
        if (frame==52 && !probeVisible("partCompared")) error="GUI probe: no part comparison";
        if (frame==78 && !probeVisible("partLocked")) error="GUI probe: stale timing consent";
        if ((frame<91 || frame==103) && (t.dirty() || !t.doc->entries[0].profile[0]))
            error="GUI probe: preview changed the original";
        if (frame==95 || frame==111) {
            auto updated=tape::detail(t,0,44100);
            if (!t.dirty() || updated.clock!=2500000 || t.doc->entries[0].profile[0])
                error="GUI probe: timing edit failed "+t.problem;
        }
    }
    if (frame==111 || !error.empty()) running=false;
}

void Scenarios::insertClock() {
    ++frame;
    if (tapes.size()!=1) error="GUI probe: no clock input";
    else if (frame==41 || frame==56 || frame==65 || frame==75) {
        const auto &t=*tapes.front();
        const bool added=frame==56 || frame==75;
        auto result=tape::clockImpact(t,added ? 1 : 0,0,2500000,44100,!added);
        if (t.panel!=Edit || t.doc->count!=(added ? 2u : 1u) || t.dirty()!=added ||
            t.origin(added ? 1 : 0).offset!=10 || t.entryId(added ? 1 : 0)!=1 ||
            !result.error.empty() || result.fixed || result.after.clock!=2500000 ||
            (result.before.clock==2500000)!=added || (frame==41 && t.undoable()))
            error="GUI probe: wrong clock insertion at "+std::to_string(frame)+" "+t.problem+" "+result.error;
    }
    if (!error.empty() || frame==75) running=false;
}

void Scenarios::clock() {
    ++frame;
    if (tapes.size()!=1) error="GUI probe: no clock input";
    else if (frame==12 || frame==31 || frame==43 || frame==51 || frame==59) {
        const auto &t=*tapes.front();
        const bool changed=frame==43 || frame==59;
        const auto fixed=tape::clockImpact(t,1,0,2500000,44100);
        const auto inherited=tape::clockImpact(t,2,0,2500000,44100);
        if (t.panel!=Edit || !fixed.error.empty() || !inherited.error.empty() ||
            !fixed.fixed || fixed.before.clock!=fixed.after.clock || inherited.fixed ||
            inherited.before.clock!=(changed ? 2500000u : 4000000u) || inherited.after.clock!=2500000 ||
            t.dirty()!=changed || (frame==31 && t.undoable()))
            error="GUI probe: incorrect clock preview or history at frame "+std::to_string(frame)+" "+
                fixed.error+" "+inherited.error+" "+std::to_string(inherited.before.clock)+" "+t.problem;
    }
    if ((frame==12 || frame==37) && !probeVisible("clockAllowed")) error="GUI probe: no clock consent";
    if (frame==31 && !probeVisible("clockLocked")) error="GUI probe: stale clock consent";
    if (frame==69 && !probeVisible("fixedClock")) error="GUI probe: missing fixed clock preview";
    if (frame==85 && !probeVisible("inheritedClock")) error="GUI probe: missing inherited clock preview";
    if (!error.empty() || frame==85) running=false;
}

void Scenarios::settingsDpi() {
    ++frame;
    if ((frame==60 || frame==69) && !probeVisible("optionExplanation"))
        error="GUI probe: no settings tip at frame "+std::to_string(frame);
    if (frame==81) {
        Preferences restored;
        if (popupActive || prefs.language!="auto" || !prefs.japanese || prefs.inspector ||
            !prefs.newWindow || prefs.persist || !restored.read(settings) ||
            restored.language!=prefs.language || !restored.japanese || restored.inspector ||
            !restored.newWindow || restored.persist)
            error="GUI probe: wrong settings "+prefs.language+" "+std::to_string(prefs.japanese)+
                std::to_string(prefs.inspector)+std::to_string(prefs.newWindow)+std::to_string(prefs.persist);
        running=false;
    }
}

void Scenarios::audioSettings() {
    ++frame;
    const auto &draft=dialogSettings.draft.audio;
    const bool released=!audioSession.owner() && !audioSession.probe.active() && !audioSession.monitor.active();
    if (frame==10 && (!popupActive || draft.out.set() || !released)) error="GUI probe: Settings did not start without a line";
    if (frame==30 && (!draft.out.set() || prefs.audio.out.set() || !probeVisible("audioNote")))
        error="GUI probe: no note about the system default output";
    if (frame==54 && (!draft.in.set() || !audioSession.probe.active() || !audioSession.owner() ||
        !probeVisible("audioMeter") || audioSession.line.in.set())) error="GUI probe: the input meter does not run over the draft";
    if (frame==74) {
        Preferences restored;
        if (popupActive || !released || !prefs.audio.out.set() || !prefs.audio.in.set() || !(audioSession.line==prefs.audio) ||
            !restored.read(settings) || !(restored.audio==prefs.audio)) error="GUI probe: audio settings were not saved or applied";
    }
    if (frame==84 && (!popupActive || !(draft==prefs.audio) || !audioSession.probe.active()))
        error="GUI probe: reopened Settings differ";
    if (frame==92) {
        if (popupActive || !released) error="GUI probe: Escape left the line open";
        running=false;
    }
    if (!error.empty()) running=false;
}

void Scenarios::graph() {
    ++frame;
    if (frame==29 || frame==40 || frame==61) {
        if (tapes.size()!=1) error="GUI probe: no graph document";
        else {
            const auto &t=*tapes.front();
            if (t.panel!=Flow || !t.flow.diagram || !probeVisible("diagramHeight") || t.flow.warnings!=1 || t.dirty() ||
                t.selected!=(frame==29 ? 2u : 0u) || t.flow.rows.size()!=(frame==61 ? 1u : 3u) ||
                (frame==61 && (t.flow.rows.front()!=2 || probeVisible("diagramTo"))))
                error="GUI probe: wrong graph at frame "+std::to_string(frame)+" selection "+
                    std::to_string(t.selected)+" links "+std::to_string(t.flow.rows.size());
        }
    }
    if (!error.empty() || frame==61) running=false;
}

void Scenarios::hardware() {
    ++frame;
    if (frame==37 || frame==46 || frame==56) {
        bool changed=frame!=46;
        const tape::Bytes expected{0x33,2,0,uint8_t(changed ? 10 : 1),0,0xfe,0x88,0xdb,0x20,1,0};
        if (tapes.size()!=1 || tapes[0]->dirty()!=changed || tapes[0]->bytes.size()!=10+expected.size() ||
            !std::equal(expected.begin(),expected.end(),tapes[0]->bytes.begin()+10) ||
            tapes[0]->entryId(0)!=1 || tapes[0]->entryId(1)!=2)
            error="GUI probe: hardware block mismatch at frame "+std::to_string(frame);
    }
    if (!error.empty() || frame==56) running=false;
}

void Scenarios::editBranch() {
    ++frame;
    if (frame==55 || frame==64 || frame==74) {
        const bool changed=frame!=64;
        if (tapes.size()!=1) error="GUI probe: no menu to edit";
        else {
            auto &t=*tapes.front();
            auto menu=t.menuTargets();
            if (t.doc->count!=4 || t.entryId(0)!=1 || t.entryId(1)!=2 ||
                t.origin(0).offset!=10 || t.origin(1).offset!=22 ||
                t.dirty()!=changed || (tape::fingerprint(t.bytes)==t.diskHash)==changed ||
                menu.size()!=2 || menu[0].index!=1 || menu[1].index!=3 ||
                menu[0].label!=(changed ? "Game" : "A") || menu[1].label!="B")
                error="GUI probe: wrong menu at frame "+std::to_string(frame)+" "+t.problem;
        }
    }
    if (!error.empty() || frame==74) running=false;
}

void Scenarios::insertBranch() {
    ++frame;
    if (frame==44 || frame==53 || frame==62 || frame==76) {
        const bool added=frame==44 || frame==62;
        const bool menu=*SDL_getenv("TAPEMZ_BRANCH")=='M';
        const auto block=menu ? tape::Bytes{0x28,9,0,2,1,0,1,'A',2,0,1,'B'} : tape::Bytes{0x23,3,0};
        if (tapes.size()!=1) error="GUI probe: no branching tape";
        else {
            auto &t=*tapes.front();
            if (t.doc->count!=(added ? 4u : 3u) || t.entryId(added ? 1 : 0)!=1 ||
                t.origin(added ? 2 : 1).offset!=13 || t.entryId(added ? 3 : 2)!=3 ||
                (added && (t.entryId(0)!=4 || t.origin(0).valid() || !t.dirty() ||
                 t.bytes.size()<10+block.size() || !std::equal(block.begin(),block.end(),t.bytes.begin()+10))) ||
                (!added && tape::fingerprint(t.bytes)!=t.diskHash))
                error="GUI probe: wrong branch at frame "+std::to_string(frame)+" "+t.problem;
        }
    }
    if (!error.empty() || frame==76) running=false;
}

void Scenarios::wrap() {
    ++frame;
    if (frame==52 || frame==60 || frame==70) {
        const bool added=frame!=60;
        const bool group=*SDL_getenv("TAPEMZ_WRAP")=='G';
        if (tapes.size()!=1) error="GUI probe: missing tape";
        else {
            auto &t=*tapes.front();
            const auto e=t.doc->entries;
            if (t.doc->count!=(added ? 5u : 3u) || t.dirty()!=added ||
                t.entryId(added ? 1 : 0)!=1 || t.entryId(added ? 2 : 1)!=2 ||
                t.entryId(added ? 4 : 2)!=3 || t.origin(added ? 2 : 1).offset!=13 ||
                (added && (t.entryId(0)!=4 || t.entryId(3)!=5 || e[0].id!=(group ? 0x21 : 0x24) ||
                 e[3].id!=(group ? 0x22 : 0x25) || t.bytes[11]!=2 ||
                 (group && (t.bytes[12]!='A' || t.bytes[13]!='B')))))
                error="GUI probe: wrong wrapped blocks at frame "+std::to_string(frame)+" "+t.problem;
        }
    }
    if (frame==83 && (tapes.size()!=1 || tapes.front()->doc->count!=3 ||
        tapes.front()->entryId(0)!=1 || tapes.front()->entryId(1)!=2 || tapes.front()->entryId(2)!=3 ||
        tape::fingerprint(tapes.front()->bytes)!=tapes.front()->diskHash))
        error="GUI probe: removing markers changed the original blocks";
    if (!error.empty() || frame==83) running=false;
}

void Scenarios::moveUnit() {
    ++frame;
    if (tapes.size()!=1) error="GUI probe: no group input";
    else if (frame==16 || frame==24 || frame==32) {
        const auto &t=*tapes.front();
        const bool changed=frame!=24;
        const unsigned start=changed ? 3 : 0;
        if (t.panel!=Edit || t.selected!=start || t.moveSpan()!=5 || t.dirty()!=changed ||
            !t.problem.empty() || t.doc->count!=8 || t.bytes[t.doc->entries[start].offset+2]!='A')
            error="GUI probe: wrong group move at frame "+std::to_string(frame)+" "+t.problem;
        for (unsigned i=0;i<8;++i) if (t.entryId(i)!=(changed ? (i+5)%8+1 : i+1))
            error="GUI probe: group identity mismatch at frame "+std::to_string(frame);
    }
    if (tapes.size()==1 && (frame==56 || frame==64 || frame==72)) {
        const auto &t=*tapes.front();
        const std::string name=frame==64 ? "A" : "SIDE ## A";
        if (t.doc->count!=8 || t.selected!=3 || t.moveSpan()!=5 || t.entryId(3)!=1 ||
            t.label(t.doc->entries[3]).find("  "+name)==std::string::npos ||
            t.label(t.doc->entries[4]).find("  x2")==std::string::npos ||
            t.doc->entries[3].size!=2+name.size() ||
            std::memcmp(t.bytes.data()+t.doc->entries[3].offset+2,name.data(),name.size()))
            error="GUI probe: wrong group name at frame "+std::to_string(frame)+" "+t.problem;
    }
    if (!error.empty() || frame==72) running=false;
}

void Scenarios::rename() {
    ++frame;
    if (tapes.size()!=1) error="GUI probe: no MZF input";
    else if (frame==26 && !probeVisible("typedAX")) error="GUI probe: name field did not replace selected text";
    else if (frame==51 || frame==63 || frame==69) {
        const auto &t=*tapes.front();
        const bool changed=frame==63;
        if (t.panel!=(SDL_getenv("TAPEMZ_RENAME_MOUSE") ? Edit : Records) || t.bytes.size()!=129 ||
            t.bytes[1]!='A' || t.bytes[2]!=(changed ? 'Y' : 13) ||
            t.bytes[3]!=(changed ? 13 : 0xe8) || t.bytes[4]!=0xa9 || t.bytes[17]!=0xfe ||
            t.dirty()!=changed || !t.problem.empty())
            error="GUI probe: wrong name bytes or consent at frame "+std::to_string(frame)+" "+t.problem;
    }
    if (!error.empty() || frame==69) running=false;
}

void Scenarios::byte() {
    ++frame;
    if (tapes.size()!=1) error="GUI probe: no TAP input";
    else if (frame==36 || frame==44 || frame==52) {
        const auto &t=*tapes.front();
        const bool changed=frame!=44;
        tape::Bytes expected=changed ? tape::Bytes{4,0,255,0xab,2,0x56} : tape::Bytes{4,0,255,1,2,252};
        if (SDL_getenv("TAPEMZ_BITS"))
            expected={'Z','X','T','a','p','e','!',0x1a,1,20,0x15,80,0,10,0,4,1,0,0,uint8_t(changed ? 0xab : 0x0b)};
        if (SDL_getenv("TAPEMZ_CUSTOM")) {
            expected={'Z','X','T','a','p','e','!',0x1a,1,20,0x35};
            expected.resize(27,'X');
            expected.insert(expected.end(),{2,0,0,0,uint8_t(changed ? 0xab : 0),0xff});
        }
        if (t.panel!=Edit || t.bytes!=expected || t.dirty()!=changed || !t.problem.empty())
            error="GUI probe: Body byte, checksum or undo mismatch at frame "+std::to_string(frame)+" "+t.problem;
    }
    if (!error.empty() || frame==52) running=false;
}

void Scenarios::tags() {
    ++frame;
    if (tapes.size()!=1) error="GUI probe: no TMZ test input";
    else {
        const auto &t=*tapes.front();
        if (frame==40 && (t.panel!=Hex || t.match!=size_t(170+512*7) || t.span!=7 ||
            t.address!=170+512*7 || t.selected!=0))
            error="GUI probe: last tag not selected in Hexdump";
        if (frame==49 && (t.panel!=Report || t.rows.size()!=1 || t.selected!=1))
            error="GUI probe: expected a single truncated block in Report";
        if (frame==59 && (t.panel!=Hex || t.selected!=1 || t.address+4!=t.bytes.size() || t.match!=t.address || t.span!=4 || t.dirty()))
            error="GUI probe: double-click in Report did not locate the tail";
    }
    if (!error.empty() || frame==59) running=false;
}

void Scenarios::waveTail() {
    ++frame;
    auto &w=reader.range;
    if (frame==6 || frame==15 || frame==24 || frame==33) {
        const bool extra=frame==15 || frame==33;
        if (!reader.choose || !w.declared || w.physical!=w.declared+1000 ||
            w.frames!=(extra ? w.physical : w.declared))
            error="GUI probe: interrupted recording consent at frame "+std::to_string(frame);
    }
    if (frame==45 && (w.last!=w.physical || w.last-w.first!=60*w.rate))
        error="GUI probe: last minute of recovery";
    if (frame==58) {
        pumpInput(true);
        if (tapes.size()!=1 || !tapes.front()->dirty() || tapes.front()->doc->frames!=60*96000 ||
            tapes.front()->bytes.size()!=44+60*96000*4 ||
            tmz_rd32(tapes.front()->bytes.data()+60*96000*4+40)!=0x1234abcd)
            error="GUI probe: incorrect final PCM frame "+error;
        running=false;
    }
    if (!error.empty()) running=false;
}

void Scenarios::waveScan() {
    ++frame;
    if (frame==12 || frame==41) pumpInput(true);
    if (frame==15 && (!reader.choose || reader.overview.tree.empty() || !probeVisible("waveChannels")))
        error="Missing stereo overview";
    if (frame==31 && (reader.range.first<14000000 || reader.range.first>17500000 ||
        reader.range.last<=17500000 || reader.range.last>21000000 ||
        reader.overview.begin!=reader.range.first || reader.overview.end!=reader.range.last))
        error="Unexpected zoom or selection";
    if (frame==43 && (tapes.size()!=1 || !tapes[0]->dirty() ||
        tapes[0]->doc->frames!=reader.range.last-reader.range.first || tapes[0]->doc->channels!=2 ||
        tmz_rd32(tapes[0]->bytes.data()+44+4*(17500000-reader.range.first))!=0x1234abcd))
        error="Unexpected recording excerpt";
    if (frame>=43 || !error.empty()) running=false;
}

void Scenarios::handles() {
    static unsigned before=0,after=0;
    static bool sent=false;
    if (tapes.size()!=1) error="GUI probe: no signal input";
    else {
        const auto &t=*tapes.front();
        const auto &deck=t.tools.deck;
        if (frame==2 && t.tools.future.valid()) SDL_Delay(2);
        else ++frame;
        if (frame==20) {
            if (!t.dirty() || deck.cues.size()!=1 || !deck.left || deck.left!=deck.cues.front().first ||
                deck.right<=deck.left) error="GUI probe: selection did not snap to marker";
            before=deck.right;
        }
        if (frame==29) {
            if (deck.left!=deck.cues.front().first || deck.right>=before || deck.right<=deck.left)
                error="GUI probe: unexpected right handle";
            after=deck.right;
        }
        if ((frame==43 || frame==66 || frame==77) &&
            (deck.left!=deck.cues.front().first || deck.right!=after || deck.head!=deck.left))
            error="GUI probe: input changed before confirmation at frame "+std::to_string(frame);
        if (frame==84 && (deck.left!=38000 || deck.right!=46000 || deck.head!=38000 || popupActive))
            error="GUI probe: invalid exact range "+std::to_string(deck.left)+".."+std::to_string(deck.right);
        if (frame==95 && (deck.view().factor!=1 || deck.view().first || deck.left!=38000 || deck.right!=46000))
            error="GUI probe: Back changed the selection or failed to restore the previous view";
        if (frame==103 && deck.view().factor!=2) error="GUI probe: zoom button failed";
        if (frame==120 && deck.unit!=Deck::Unit::Micros) error="GUI probe: time units not changed";
        if ((frame==129 || frame==137) && (deck.muted!=(frame==129) || deck.gain!=.25f ||
            deck.volume()!=(frame==129 ? 0.f : .25f) || deck.head!=38000))
            error="GUI probe: mute changed the monitor setting or position";
        if ((frame==145 || frame==159) && deck.head!=deck.cues.front().first)
            error="GUI probe: transport missed marker";
        if (frame==152 && deck.head) error="GUI probe: transport missed start";
        if (frame==180 && (deck.left!=deck.cues.front().first || deck.right!=48000 || deck.head!=deck.left))
            error="GUI probe: wrong interval after double click "+std::to_string(deck.left)+".."+std::to_string(deck.right);
        if (frame==195 && (!popupActive || deck.error.empty() || deck.target()!=Deck::Target::Listen))
            error="GUI probe: sending without a line was not refused";
        if (frame==203) {
            if (popupActive || !deck.error.empty()) error="GUI probe: stale message about the missing line";
            const auto outputs=audio::devices(false);
            if (outputs.empty()) error="GUI probe: no virtual output";
            else audioSession.line.out=audio::endpoint(outputs.front());
            audioSession.line.outLevel=40;
        }
        if (frame==215 && (deck.target()!=Deck::Target::Send || deck.muted || deck.gain!=.25f ||
            deck.volume()!=.4f || deck.playing || audioSession.owner())) error="GUI probe: the tape was not switched to the line";
        if ((frame==227 || frame==237) && (audioSession.monitorWanted!=(frame==227) || audioSession.monitor.active()))
            error="GUI probe: the Monitor button did not switch";
        // Úsek je krátký, na pomalém počítači může do kontroly dohrát.
        if (frame>245 && frame<=255 && deck.playing) sent=audioSession.owner()==&deck && deck.volume()==.4f;
        if (frame==255 && !sent) error="GUI probe: the tape was not sent to the line";
        if (frame==255 && error.empty()) {
            const auto line=audio::resolve(audioSession.line.out,false);
            SDL_Event event{};
            event.type=SDL_EVENT_AUDIO_DEVICE_REMOVED;
            event.adevice.which=line.id;
            if (!SDL_PushEvent(&event)) error=SDL_GetError();
        }
        if (frame==260 && (!popupActive || deck.error.empty() || !t.tools.result.error.empty() ||
            deck.target()!=Deck::Target::Send || deck.playing || audioSession.owner()))
            error="GUI probe: no separate playback device error";
        if (frame==269 && (popupActive || !deck.error.empty() || t.panel!=Signal))
            error="GUI probe: stale playback device error";
        if (frame==279 && (deck.target()!=Deck::Target::Listen || deck.muted ||
            deck.volume()!=.25f || deck.playing)) error="GUI probe: monitor settings were not restored";
        if (frame==287 && (t.dirty() || !deck.cues.empty() || !t.canTravel(true) || t.canTravel(false)))
            error="GUI probe: marker undo did not restore clean recording";
        if (frame==287) after=deck.head; // Po přehrávání už hlava nestojí na začátku výběru.
        if (frame==295 && (!t.dirty() || deck.cues.size()!=1 || t.canTravel(true) ||
            !t.canTravel(false) || deck.cues.front().first!=deck.left || deck.head!=after))
            error="GUI probe: marker redo changed the selection or head";
    }
    if (!error.empty() || frame==295) running=false;
}

void Scenarios::remove() {
    ++frame;
    if (tapes.size()!=1) error="GUI probe: no removal input";
    else {
        const auto &t=*tapes.front();
        if (frame==22 && (!probeVisible("confirmRemoval") || t.marked!=std::vector<unsigned>{1,3})) error="GUI probe: Delete did not open the list";
        if (frame==27 && (popupActive || t.dirty() || t.marked!=std::vector<unsigned>{1,3}))
            error="GUI probe: cancelled deletion changed the selection";
        if (frame==40 || frame==47 || frame==55) {
            const bool removed=frame!=47;
            if (t.dirty()!=removed || t.doc->count!=(removed ? 3u : 5u))
                error="GUI probe: unexpected count after deletion at frame "+std::to_string(frame);
            for (unsigned i=0;i<t.doc->count;++i) {
                const unsigned expected=1+i*(removed ? 2 : 1);
                if (t.entryId(i)!=expected || t.bytes[11+i*3]!=expected)
                    error="GUI probe: unexpected entry after deletion";
            }
        }
    }
    if (!error.empty() || frame==55) running=false;
}

void Scenarios::reorder() {
    ++frame;
    if (tapes.size()!=1) error="GUI probe: no drag input";
    else if (frame==19 || frame==32 || frame==41 || frame==49) {
        const auto &t=*tapes.front();
        const bool changed=frame==32 || frame==49;
        const unsigned expected[]={2,4,1,3,5};
        if (frame==19 && t.marked!=std::vector<unsigned>{1,3}) error="GUI probe: Ctrl selection failed";
        if (t.dirty()!=changed || (changed && t.selected!=0) || t.doc->count!=5)
            error="GUI probe: drag state mismatch at frame "+std::to_string(frame)+
                  ", panel "+std::to_string(int(t.panel))+", selection "+std::to_string(t.selected)+
                  ", dragged "+std::to_string(t.dragRows.size())+", dirty "+std::to_string(t.dirty())+" "+t.problem;
        else for (unsigned i=0;i<5;++i) if (t.entryId(i)!=(changed ? expected[i] : i+1))
            error="GUI probe: wrong drag order at frame "+std::to_string(frame);
    }
    if (!error.empty() || frame==49) running=false;
}

void Scenarios::formatFilter() {
    ++frame;
    if (frame==9 && (!probeVisible("sourceFile") || !probeVisible("waveFile") || !probeVisible("zipFile")))
        error="GUI probe: missing supported file types or incorrect mixed-case style";
    if (frame==17 && !probeVisible("sourceSelected")) error="GUI probe: missing initial selection";
    if (frame==27 && (!probeVisible("audioFilter") || !probeVisible("lastFilter"))) error="GUI probe: missing format groups";
    if (frame==36 && (!probeVisible("cleanFilter") || probeVisible("sourceFile") ||
        probeVisible("sourceSelected") || probeVisible("zipFile")))
        error="GUI probe: filter retained hidden files or selection";
    if (frame==46 && (browserActive() || !tapes.empty() || !prefs.recent.empty() || !prefs.folders.empty()))
        error="GUI probe: filter changed documents or history";
    if (!error.empty() || frame==46) running=false;
}

void Scenarios::pickFiles() {
    if (++frame==51) {
        pumpInput(true);
        std::string files;
        for (auto &t:tapes) files+=t->filename()[0];
        const std::string mode=SDL_getenv("TAPEMZ_PICK_FILES");
        if (browserActive() || files!=(mode=="single" ? "A" : mode=="ctrl" ? "CA" : "ABC") ||
            prefs.recent.size()!=files.size())
            error="GUI probe: wrong set or order of file browser results";
        running=false;
    }
}

void Scenarios::inputFolder() {
    if (frame==45 && batchBusy) SDL_Delay(2);
    else ++frame;
    if (frame==54) {
        const bool recursive=SDL_getenv("TAPEMZ_RECURSE")!=nullptr;
        if (browserActive() || !batchPanel || batchBusy || !batch.error.empty() ||
            batch.paths.size()!=(recursive ? 2u : 1u) || !batch.folder.empty() ||
            std::filesystem::u8path(batch.paths.front()).filename()!="A.MZF" ||
            (recursive && std::filesystem::u8path(batch.paths.back()).filename()!="B.tzx"))
            error="GUI probe: input folder selection failed";
        running=false;
    }
}

void Scenarios::folder() {
    ++frame;
    if (frame==30 && (!browserActive() || !batch.folder.empty() || !prefs.folders.empty()))
        error="GUI probe: invalid folder accepted";
    if (frame==48) {
        std::error_code ec;
        if (browserActive() || batch.folder.empty() || prefs.folders.size()!=1 || !SDL_getenv("TAPEMZ_EXPECT_FOLDER") ||
            !std::filesystem::equivalent(std::filesystem::u8path(batch.folder),
                  std::filesystem::u8path(SDL_getenv("TAPEMZ_EXPECT_FOLDER")),ec))
            error=browserActive() ? "GUI probe: typed folder not accepted" : batch.folder.empty() ? "GUI probe: no selected folder" :
                  prefs.folders.size()!=1 ? "GUI probe: wrong folder history" : "GUI probe: wrong output folder";
        running=false;
    }
    if (!error.empty()) running=false;
}

void Scenarios::literal() {
    ++frame;
    const bool visits=SDL_getenv("TAPEMZ_VISITS")!=nullptr;
    if (visits) {
        const bool parent=probeVisible("parentRow"),child=probeVisible("childRow"),dot=probeVisible("literalRow");
        if (((frame==9 || frame==27 || frame==59) && (!child || parent || dot)) ||
            (frame==15 && (!parent || child || dot)) ||
            ((frame==21 || frame==33 || frame==49 || frame==69) && (child || !parent || !dot)) ||
            (frame==41 && !probeVisible("selectedDot")) || (frame==49 && probeVisible("selectedDot"))) {
            error="GUI probe: wrong folder or selection at frame "+std::to_string(frame);
            running=false;
        }
    }
    if (frame==(visits ? 88 : 40)) {
        pumpInput(true);
        const char *typed=SDL_getenv("TAPEMZ_TYPED");
        if (browserActive() || tapes.size()!=1 || SDL_strcmp(tapes.front()->filename(),typed ? typed : SDL_getenv("TAPEMZ_LITERAL")) ||
            prefs.folders.size()!=1 || prefs.recent.size()!=1)
            error="GUI probe: literal file name was not opened";
        else if (prefs.placesWidth!=syncPrefs.base.placesWidth || !syncPrefs.exchange(settings,prefs,true))
            error="GUI probe: file browser changed the preferred places width";
        running=false;
    }
}

void Scenarios::places() {
    ++frame;
    if (frame==9 && !browserActive()) error="GUI probe: no browser for bookmarks";
    const bool waiting=SDL_getenv("TAPEMZ_PLACES_WAIT")!=nullptr;
    const bool pair=SDL_getenv("TAPEMZ_PLACES_PAIR")!=nullptr;
    if (frame==30 || frame==35) {
        Preferences disk;
        auto expected=prefs.bookmarks;
        if (waiting && frame==35 && expected.size()==2) {
            // Druhý proces mezitím uložil změnu, otevřený editor si nechává svou kopii.
            if (expected.front().first!="Kazety") error="GUI probe: replaced a live bookmark";
            expected.front().first="Pásky ## 1";
        }
        if (!browserActive() || !disk.read(settings) || disk.bookmarks!=expected ||
            (!SDL_strcmp(SDL_getenv("TAPEMZ_PLACES"),"rename") &&
             (disk.bookmarks.empty() || (disk.bookmarks.front().first=="Pásky ## 1")!=(frame==35))))
            error="GUI probe: wrong bookmark state while browsing at frame "+std::to_string(frame);
    }
    if (waiting && frame==33 && !SDL_SaveFile((settings+".ready").c_str(),"1",1)) error=SDL_GetError();
    if (waiting && frame==34) {
        SDL_PathInfo info{};
        if (!SDL_GetPathInfo((settings+".resume").c_str(),&info)) {
            if (SDL_GetTicks()>45000) error="GUI probe: timeout waiting for the second browser";
            --frame;
            SDL_Delay(20);
        }
    }
    if (frame==43) {
        const auto action=SDL_getenv("TAPEMZ_PLACES");
        const bool remove=!SDL_strcmp(action,"remove");
        if (browserActive() || !tapes.empty() || !prefs.folders.empty() ||
            prefs.bookmarks.size()!=(remove ? (pair ? 1u : 0u) : waiting || pair ? 2u : 1u) ||
            (!SDL_strcmp(action,"rename") && prefs.bookmarks.front().first!="Pásky ## 1") ||
            !syncPrefs.exchange(settings,prefs,true))
            error="GUI probe: unexpected bookmark or folder after cancelling file selection";
        running=false;
    }
    if (!error.empty()) running=false;
}

void Scenarios::zoom() {
    ++frame;
    const bool restart=!SDL_strcmp(SDL_getenv("TAPEMZ_ZOOM"),"restart");
    if (restart) {
        if (frame==7) {
            if (prefs.zoom!=75 || dialogSettings.draft.zoom!=75 || !popupActive || appliedScale!=scale*.75f)
                error="GUI probe: scale after restart";
            running=false;
        }
    } else {
        const int expected=frame==13 || frame==17 || frame==28 ? 150 : frame==21 ? 145 :
            frame==24 || frame==74 || frame==81 ? 75 : frame==39 || frame==57 ? 100 : frame==51 ? 130 : 0;
        if (expected && ((frame!=57 && dialogSettings.draft.zoom!=expected) ||
            prefs.zoom!=(frame==81 ? 75 : 100) || std::abs(appliedScale*100-scale*(frame==13 ? 100 : expected))>.01f))
            error="GUI probe: scale mismatch at frame "+std::to_string(frame)+" draft "+
                std::to_string(dialogSettings.draft.zoom)+" applied "+std::to_string(appliedScale)+
                " saved "+std::to_string(prefs.zoom);
        if (frame==81) running=false;
    }
    if (!error.empty()) running=false;
}

void Scenarios::reset() {
    ++frame;
    if ((frame==17 || frame==53) && (!popupActive || dialogSettings.reset))
        error="GUI probe: cancelling reset closed Settings";
    if ((frame==29 || frame==65) && (!popupActive || !dialogSettings.reset))
        error="GUI probe: reset confirmation failed";
    if (frame==36 && (popupActive || syncPrefs.layoutReset || prefs.inspector))
        error="GUI probe: cancelled defaults changed settings";
    if (frame==72) {
        if (popupActive || !syncPrefs.layoutReset || !prefs.inspector || prefs.language!="en" ||
            !syncPrefs.exchange(settings,prefs,true)) error="GUI probe: saving defaults failed";
        running=false;
    }
    if (!error.empty()) running=false;
}

void Scenarios::basics() {
    ++frame;
    if (tapes.empty()) error="GUI probe: no tape";
    else {
        const auto &item=*tapes[active];
        if (frame==60 && (!probeCheck(prefs,settings) || item.panel!=Hex || item.match!=size_t(0x10)))
            error="GUI probe: Settings or Go to offset failed";
        if (frame==74 && (item.panel!=Records || !item.rows.empty() || SDL_strcmp(item.filter,"SECOND!")))
            error="GUI probe: expected an empty filter result";
        if (frame==79 && (item.rows.size()!=1 || item.selected!=1))
            error="GUI probe: expected the second record";
        if (frame==88 && (item.panel!=Hex || item.selected!=1 || item.match!=size_t(0x82) || item.span!=17))
            error="GUI probe: Enter did not open the name bytes";
        if ((frame==109 && !browserActive()) || (frame==116 && (browserActive() || !prefs.folders.empty())))
            error="GUI probe: open or dismiss file browser failed";
        if (frame==102 && (item.match!=size_t(0x82) || item.span!=2))
            error="GUI probe: byte search failed";
        if (frame==123 && (item.panel!=Hex || item.selected!=1 || item.match!=size_t(0x82) ||
            item.span!=17 || item.address!=0x82 || item.bytes.size()<0x82+17 ||
            SDL_memcmp(item.bytes.data()+0x82,"SECOND0123456789Z",17)))
            error="GUI probe: full MZF name selection failed";
    }
    if (!error.empty() || frame>=123) running=false;
}

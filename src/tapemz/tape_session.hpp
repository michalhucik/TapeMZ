/**
 * @file tape_session.hpp
 * @brief Otevřená páska, stav jejího zobrazení a životní cyklus dokumentu bez kreslení oken.
 */
#pragma once
#include "libs/tape_document/tape_document.h"
#include "libs/tape_ops/basic_listing.hpp"
#include "libs/tape_ops/blocks.hpp"
#include "libs/tape_ops/catalog.hpp"
#include "libs/tape_ops/codec.hpp"
#include "libs/tape_ops/print.hpp"
#include "code_view.hpp"
#include "editor.hpp"
#include "emulator.hpp"
#include "flow_ui.hpp"
#include "hex_edit.hpp"
#include "records_model.hpp"
#include "rename.hpp"
#include "transfer.hpp"
#include "workbench.hpp"
#include "imgui.h"
#include "imgui_internal.h"
#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

/** @brief Pohledy sdílejí index vybrané položky. */
enum Panel {
    Info,    /**< Vlastnosti zdroje. */
    Records, /**< Přehled s volitelným řazením pohledu. */
    Hex,     /**< Původní bajty. */
    Report,  /**< Položky s diagnostikou. */
    Signal,  /**< Poslech a výběr vzorků. */
    Export,  /**< Příprava a kontrola převodů. */
    Recovery, /**< Dekódování zvukového záznamu. */
    Edit, /**< Editace a sestavování nové pásky. */
    Machine, /**< Kontrola vložení do emulátoru. */
    Compare, /**< Porovnání položek dvou revizí a hledání duplicit. */
    Flow /**< Statické odkazy řízení TZX a TMZ. */
};

/** @brief Pořadí panelů v navigaci i v nabídce View a jejich klávesy.
 * @details Ctrl s číslicí jde shora dolů podle navigace. Panely mimo číslování mají vlastní písmeno. */
struct PanelKey {
    Panel panel; /**< Panel. */
    ImGuiKey key; /**< Klávesa společně s Ctrl. */
    const char *label; /**< Zkratka v nabídce, nepřekládá se. */
};
/** @brief Všechny panely v pořadí zobrazení. */
inline constexpr PanelKey panelKeys[]={
    {Info,ImGuiKey_1,"Ctrl+1"},{Records,ImGuiKey_2,"Ctrl+2"},{Signal,ImGuiKey_3,"Ctrl+3"},{Report,ImGuiKey_4,"Ctrl+4"},
    {Hex,ImGuiKey_5,"Ctrl+5"},{Flow,ImGuiKey_L,"Ctrl+L"},{Edit,ImGuiKey_6,"Ctrl+6"},{Recovery,ImGuiKey_7,"Ctrl+7"},
    {Export,ImGuiKey_8,"Ctrl+8"},{Machine,ImGuiKey_9,"Ctrl+9"},{Compare,ImGuiKey_D,"Ctrl+D"}};

/** @brief Identita přetahované skupiny bez ukazatelů do zdrojové pásky.
 * @invariant Nenulová identita označuje právě jednu relaci, snímek výběru platí jen v dané verzi. */
struct DragEntry {
    uint64_t source; /**< Zdrojová páska při zahájení tahu. */
    uint64_t version; /**< Revize zdroje při zahájení tahu. */
    size_t count; /**< Počet fyzických řádků ve snímku zdrojové relace. */
};

/** @brief Viditelná část jediného cíle přetažení ze správce souborů.
 * @invariant Souřadnice jsou místní vůči oknu SDL. Střed před oříznutím
 * rozlišuje vložení před řádek a za něj i u částečně viditelných položek. */
struct FileRow {
    ImRect area; /**< Oříznutý řádek bez záhlaví. */
    float middle; /**< Svislá poloha středu celého řádku. */
    unsigned index; /**< Původní fyzický index. */
};

/** @brief Převod souřadnic vnějšího přetažení na hranici mezi programy.
 * @invariant Mapa patří jedinému dokumentu a lze ji číst pouze pro poslední
 * dokončený snímek stejné revize. Nedrží ukazatele do tabulky ani do SDL. */
struct FileRows {
    std::vector<FileRow> visible; /**< Oříznuté oblasti v pořadí pásky. */
    int frame=-1; /**< Snímek ImGui, pro který byla mapa vytvořena. */
    uint64_t version=0; /**< Revize v době sestavení mapy. */
    std::optional<ImVec2> hover; /**< Poslední oznámená poloha před puštěním. */
    std::optional<unsigned> highlight; /**< Právě vykreslená hranice nebo žádná. */

    /** @brief Zahrne viditelnou část řádku a případně vyznačí místo vložení.
     * @param index Fyzický index v aktuálním dokumentu.
     * @pre Na vlákně GUI ihned po prvku Selectable přes celý řádek tabulky.
     * @post Uloží pouze skutečně viditelný cíl. Oříznuté řádky přeskočí. */
    void add(unsigned index);

    /** @brief Ověří cíl z události dokončení přetažení.
     * @param at Souřadnice uvnitř okna příslušného dokumentu.
     * @param revision Současná verze dokumentu.
     * @pre Hlavní vlákno při zpracování SDL před dalším snímkem ImGui.
     * @return Hranice včetně nuly a konce, mimo seznam či při změně žádná. */
    std::optional<unsigned> hit(ImVec2 at,uint64_t revision) const {
        if (frame==ImGui::GetFrameCount() && revision==version)
            for (auto &row:visible) if (row.area.Contains(at))
                return row.index+unsigned(at.y>=row.middle);
        return {};
    }
};

/**
 * @brief Jedna otevřená páska a stav jejího zobrazení na hlavním vlákně.
 * @invariant Index se uvolní před daty. Výběr je nulový u prázdné pásky,
 * jinak leží uvnitř indexu. Zobrazené řádky odkazují na původní pořadí.
 */
struct Tape : tape::Revision, RecordsModel {
    /** @brief Ověří dostupnost historie podle druhu média.
     * @param forward True pro opakování, false pro návrat.
     * @pre Platný index dokumentu v hlavním vlákně.
     * @return True pro dosažitelný sousední stav. Nemění historii ani přehrávání. */
    bool canTravel(bool forward) const {
        return doc->format==TAPE_WAV ? tools.deck.canTravelCues(forward) : (forward ? redoable() : undoable());
    }

    /** @brief Krok odložený do doby, než panel Edit použije rozepsané hodnoty. */
    enum class Deferred {
        None, /**< Nic nečeká. */
        Save, /**< Uložit do původního souboru. */
        SaveAs, /**< Uložit do nového souboru. */
        Copy, /**< Uložit samostatnou kopii. */
        CloseOriginal, /**< Uložit do původního souboru a zavřít. */
        CloseAs /**< Uložit do nového souboru a zavřít. */
    };
    Deferred deferred=Deferred::None; /**< Provede se, jen když se hodnoty podaří použít, jinak zanikne. */
    int heldHistory=0; /**< Krok historie čekající na rozhodnutí o rozepsaných hodnotách, jinak nula. */

    /** @brief Zjistí, zda má panel Edit nebo Hexdump hodnoty, které ještě nejsou v pásce.
     * @return True pro rozepsané hodnoty. Nic nemění. */
    bool pending() const { return hexEdit.dirty() || editor.pending(*this); }

    /** @brief Zjistí neuložené změny včetně hodnot rozepsaných v panelech.
     * @return True, pokud by se zavřením pásky něco ztratilo. Nic nemění. */
    bool unsaved() const { return dirty() || pending(); }

    /** @brief Použije rozepsané hodnoty a potom provede odložený krok.
     * @details Bajty z Hexdumpu zapíše hned. Pro hodnoty z Edit otevře panel, který je použije při vykreslení.
     * @param next Krok po úspěchu, None při ukončení programu, které si pořadí řídí samo.
     * @pre Hlavní vlákno mimo vykreslování panelu, páska je ve svém okně zobrazená.
     * @post Při neúspěchu zůstane otevřený panel s důvodem, Edit ho má v problem a Hexdump v hexEdit.error. */
    void applyDraft(Deferred next);

    /** @brief Zapíše bajty změněné v Hexdumpu jako jeden krok historie.
     * @pre Hlavní vlákno mimo vykreslování panelu, index a ukazatele do něj přestanou platit.
     * @return True po zápisu, výpis zůstane na stejném místě. Při chybě nebo běžící práci false,
     * změny zůstanou a důvod je v hexEdit.error. */
    bool writeBytes();

    /** @brief Převezme dokončenou práci na pozadí a otevře panel s výsledkem nebo chybou.
     * @details U dekódované nahrávky nahradí zdroj zvukem WAV, původní soubor nechá v original a hned připraví signál.
     * @pre Hlavní vlákno mimo vykreslování panelu, jednou za snímek i u pásky, kterou žádné okno nezobrazuje.
     * @post Dokončená práce neblokuje úpravy ani uložení Nastavení. Index a ukazatele do něj mohou přestat platit. */
    void collect();

    uint64_t host=0; /**< Nula pro hlavní okno, jinak klíč samostatného okna. */
    tape::Bytes original; /**< Původní zvukový kontejner při práci nad dekódovaným WAV. */
    std::vector<std::string> notices; /**< Upozornění o zdroji pracovní kopie nebo způsobu pořízení PCM. */
    tape::BasicData basic; /**< Načtená data BSD do změny revize nebo výběru. */
    uint64_t basicVersion = 0; /**< Revize naposledy rozebraného bloku. */
    unsigned basicRow = 0; /**< Fyzický index bloku BASIC. */
    unsigned chunk = 0; /**< Pořadí části od nuly. */
    bool sourceHex = true; /**< Zobrazit u dekódovaného zvuku původní bajty. */
    FlowView flow; /**< Statické skoky a změna cílů. */
    Emulator emulator; /**< Oddělená kontrola kopie revize. */
    uint64_t other = 0; /**< Identita druhé pásky. */
    uint64_t compared = 0; /**< Poslední porovnaná revize vlastní pásky. */
    uint64_t otherVersion = 0; /**< Poslední porovnaná revize druhé pásky. */
    std::vector<tape::Pair> pairs; /**< Výsledky pouze pro danou dvojici revizí. */
    std::vector<unsigned> visiblePairs; /**< Řádky po filtraci shod. */
    bool differences = false; /**< Vynechat shodné řádky ve stejném pořadí. */
    size_t mismatch = 0; /**< Délka shodného začátku obou dokumentů. */
    uint64_t sortedSignal=0; /**< Generace signálu použitá při řazení časů výskytů. */
    uint64_t leftSignal = 0; /**< Porovnaná generace levého poslechového PCM. */
    uint64_t rightSignal = 0; /**< Porovnaná generace pravého poslechového PCM. */
    size_t audioDifference = 0; /**< První odlišný vzorek nebo společná délka. */
    uint64_t switchTo = 0; /**< Požadavek na aktivaci po vykreslení porovnání. */
    CodeView code; /**< Náhled Z80 nebo BASICu a jednorázový požadavek na výběr řádku. */
    tape::PrintOptions sheet; /**< Poslední rozměry štítků a nadpis této kazety. */
    char sheetTitle[257]{}; /**< Editovatelný název pro tisk, nikdy adresářová cesta. */
    uint64_t sheetB=0; /**< Identita druhé strany nebo nula pro jedinou stranu. */
    std::string sheetError; /**< Chyba vytvoření tiskového HTML. */
    int reportType = 0; /**< Výběr textu, CSV nebo JSON. */
    std::optional<DragEntry> incoming; /**< Převzatá položka, spotřebuje se po vykreslení. */
    bool incomingMove=false; /**< Převzatou položku z jiné pásky tam odebrat, uživatel při puštění držel Ctrl. */
    int orderFrame=-2; /**< Snímek, kdy tah naposled mířil na vlastní pásku a znamenal změnu pořadí. */
    unsigned after=0; /**< Hranice přesunu nebo řádek, za který se vkládá kopie. Počet položek znamená konec. */
    Editor editor; /**< Návrhy polí a příkazy z panelu. */
    uint64_t identity = 0; /**< Jedinečný klíč relace pro asynchronní uložení. */
    std::string diskHash; /**< Otisk původního obrazu. Prázdný vylučuje přímé nahrazení. */
    std::string path; /**< Úplná cesta UTF-8. */
    bool nameInSession=false; /**< Výslovný souhlas s uložením jména zvuku bez složky v této kartě. */
    std::string sessionPath; /**< Relace předaná při souběžném načítání nahrávky. */
    /** @brief Vrátí true jen při zobrazení všech řádků v původním pořadí.
     * @return Povolení přesunu uvnitř pásky. Kopie mezi dokumenty na něm nezávisí. */
    bool reorderable() const { return panel==Records && !*filter && sorted.empty(); }
    std::vector<unsigned> dragRows; /**< Snímek fyzického pořadí po dobu tahu, vlastněný zdrojem. */
    std::optional<unsigned> doublePress; /**< Druhý stisk nad řádkem, potvrzený až uvolněním bez tahu. */
    std::pair<bool,std::string> copyResult; /**< Úspěch a věta po kopírování do schránky, převezme ji stavový řádek okna. */
    bool systemPaste=false; /**< Příští vložení použije systémovou schránku pouze na výslovný příkaz. */
    FileRows fileRows; /**< Viditelné cíle pro přetažení MZF do tohoto okna. */
    bool putPrograms=false; /**< Požadavek na výběr programů pro přidání na konec otevřené revize. */
    bool extractSelected=false; /**< Požadavek na uložení vybraného programu do MZF po vykreslení dokumentu. */
    RenameDialog renaming; /**< Okno pro přejmenování vybraného programu. */
    bool extractMarked=false; /**< Požadavek na snímek označených programů po vykreslení dokumentu. */
    bool askRemove=false; /**< Je otevřený dotaz se seznamem záznamů k odebrání. */
    bool askReload=false; /**< Je otevřený dotaz, zda načíst soubor znovu a zahodit úpravy. */
    /** @brief Uložení, které čeká na odpověď, protože soubor na disku mezitím změnil jiný program.
     * @invariant close a exit platí jen při ask. */
    struct ChangedOnDisk {
        bool ask=false; /**< Je otevřený dotaz Cancel, Save As, Overwrite. */
        bool close=false; /**< Po uložení zavřít pásku. */
        bool exit=false; /**< Po přepsání pokračovat v ukončování programu. */
    } changedOnDisk; /**< Nastaví ho neúspěšný zápis, zruší odpověď uživatele. */
    bool confirmRemove=false; /**< Souhlas pro právě zobrazený výběr ve stejném snímku. */
    std::optional<tape::Action> pasteRequested; /**< Jen Insert nebo Append, spotřebuje se po vykreslení. */
    unsigned issues = 0; /**< Počet diagnostik, nastavuje recheck(). */
    SDL_Time checked=0; /**< Čas poslední kontroly struktury, 0 před první. */
    Panel panel = Records; /**< Aktivní pohled. */
    char filter[96]{}; /**< Filtr názvu, typu a profilu. */
    int nameStyle=2; /**< Zobrazení jména v seznamu, 0 UTF-8, 1 ASCII, 2 CG1, 3 CG2. */
    bool showInspector=true; /**< Zapnutí detailu na pravé straně tohoto dokumentu. */
    bool jp = false; /**< Použít japonskou znakovou sadu. */
    bool refresh = true; /**< Přepočítat řádky zobrazení. */
    bool reveal = true; /**< Posunout pohled na výběr. */
    std::optional<unsigned> hexAnchor; /**< Pevný konec rozsahu voleného myší nebo klávesnicí. */
    bool hexDrag=false; /**< Tažení začalo nad skutečným bajtem v tomto dokumentu. */
    unsigned hexPage=0; /**< Číslo stránky od nuly vzhledem k začátku aktivního rozsahu. */
    bool showHexMatch=false; /**< Po odkrytí panelu bajtů znovu nastaví svislou polohu shody. */
    char needle[256]{}; /**< Vzor pro hledání v zobrazeném rozsahu. */
    HexCharset hexCharset=HexCharset::Raw; /**< Převod znaků pouze pro pravou část výpisu. */
    HexEdit hexEdit; /**< Režim úprav a bajty, které ještě nejsou v pásce. */
    std::optional<Panel> hexLeave; /**< Kam pokračovat, až uživatel rozhodne o nezapsaných bajtech. Hex znamená jen ukončit úpravy. */
    bool hexFind=false; /**< Je otevřený řádek pro hledání. */
    bool openDetails=false; /**< Požadavek na okno s podrobnostmi, když se inspektor vedle výpisu nevejde. */
    int encoding = 0; /**< Režim zadávání vzoru podle pořadí nabídky. */
    unsigned address = 0; /**< Absolutní adresa pro přechod ve výpisu. */
    std::optional<size_t> match; /**< Absolutní začátek zvýraznění, jen v platném rozsahu. */
    std::optional<tape::TagRow> revealTag; /**< Přechod z editoru na úplné TLV v nejbližším snímku Hexdumpu. */
    bool revealIssue = false; /**< Po otevření přehledu chyb vyhledat související bajty ve zvolené položce. */
    bool revealName = false; /**< Jednorázový požadavek na výběr názvu po dvojkliku v seznamu. */
    unsigned span = 0; /**< Délka zvýraznění v bajtech. */
    std::string findError; /**< Diagnostika posledního dotazu. */
    bool whole = false; /**< Hex výpis celého souboru místo výběru. */
    Workbench tools; /**< Zaniká před indexem i zdrojovými daty. */

    /** @brief Vrátí název bez cesty vypůjčený do změny path. Nemůže selhat.
     * @return Vypůjčený ukazatel na název souboru. */
    const char *filename() const {
        return path.c_str() + (path.find_last_of("/\\") + 1);
    }

    /**
     * @brief Změní výběr a vyžádá jeho zobrazení.
     * @param index Požadované pořadí, ořízne se na rozsah otevřeného dokumentu.
     * @param locate Při výběru ze seznamu vyhledat první výskyt v signálu.
     * @post Nová navigace zruší skupinu. U prázdného dokumentu zůstává nulový výběr. Chybu zařízení eviduje deck.
     */
    void select(unsigned index, bool locate = true) {
        markActive();
        navigate(index,locate);
    }

    /**
     * @brief Přesune aktivní řádek a vyžádá jeho zobrazení, výběr nechá být.
     * @param index Požadované pořadí, ořízne se na rozsah otevřeného dokumentu.
     * @param locate Vyhledat první výskyt v signálu.
     * @post Zruší jednorázové požadavky pro Hexdump a výpis kódu. Chybu zařízení eviduje deck.
     */
    void navigate(unsigned index,bool locate=true) {
        selected = doc->count ? std::min(index, doc->count - 1) : 0;
        if (locate) tools.deck.locate(selected);
        code.jump.reset();
        revealTag.reset();
        revealIssue=false;
        revealName = false;
        reveal = true;
        whole = false;
    }

    /** @brief Změní výběr podle modifikátorů bez zahrnutí skrytých položek.
     * @param index Viditelný fyzický index.
     * @param ctrl Přidat rozsah nebo změnit členství jediného řádku.
     * @param shift Vybrat rozsah od kotvy v pořadí seřazeného výřezu. Výsledek se uloží ve fyzickém pořadí.
     * @pre Na vlákně GUI, rows je aktuální a obsahuje index i aktivní položku.
     * @post Aktivní řádek patří do neprázdného výběru. Odznačení poslední
     * položky ponechá aktivní pozici pro inspektor a přehrávání.
     * Navigace může změnit pozici přehrávače. */
    void mark(unsigned index,bool ctrl,bool shift);

    /** @brief Spočítá nálezy v platném indexu a zapíše čas kontroly. @post Index ani výběr se nemění. */
    void recheck();
    /** @brief Zapíše místní čas poslední kontroly. @return HH:MM:SS, pomlčka když čas není známý. */
    std::string checkedAt() const;

    /** @brief Přepočítá viditelné řádky podle pohledu a filtru, vybrané a stále viditelné zůstanou vybrané.
     * @pre Hlavní vlákno s platným indexem.
     * @post refresh je false. Skrytý aktivní řádek nahradí první vybraný nebo viditelný, bez výsledků zůstane.
     * @throws std::bad_alloc Při nedostatku paměti. */
    void refilterRows();

    /** @brief Seřadí viditelné řádky a vyžádá odhalení aktivního. Výběr, bajty ani historie se nemění.
     * @param column Sloupec, bez hodnoty původní pořadí. @param descending Sestupně.
     * @details Časy se řadí podle rámce prvního průchodu, vynechané bloky jsou v obou směrech poslední.
     * @pre Hlavní vlákno s platným indexem a přepočtenými řádky.
     * @throws std::bad_alloc Při nedostatku paměti na pomocné klíče a indexy. */
    void sortRows(std::optional<RecordColumn> column,bool descending);

    /**
     * @brief Přepne pohled a přepočítá zobrazené řádky v příštím snímku.
     * @param next Platný pohled. Nemůže selhat.
     * @param name V Hexdumpu označit bajty názvu MZF, jinde bez účinku.
     */
    void show(Panel next,bool name=false) {
        code.jump.reset();
        revealTag.reset();
        revealIssue=false;
        revealName = next==Hex && name;
        panel = next;
        refresh = reveal = true;
    }

    /**
     * @brief Sestaví text pro řádek a inspektor bez interpretace značek ImGui.
     * U úplných bloků 21h, 30h a 31h připojí text s netisknutelnými bajty ve tvaru {XX}.
     * U 24h připojí počet průchodů. Stejná podoba slouží filtru a řazení.
     * @param e Platná položka tohoto dokumentu.
     * @return Vlastní řetězec s názvem nebo náhradním označením typu.
     */
    std::string label(const TapeEntry &e) const;
};

/** @brief Zneplatní odvozená data po změně revize a přepočítá počty chyb.
 * @param current Živá páska s aktualizovaným indexem a výběrem.
 * @pre Hlavní vlákno mimo činnost pracovníka převodu.
 * @post Zruší filtr, zvuk, volby trasy a náhledy. Pro MZT zapne profil UniCMT. Otevřený Hexdump zůstane na stejném
 * místě, kurzor mimo nový rozsah si opraví sám.
 * Nemění historii ani bajty programu. */
void refreshAfterEdit(Tape &current);

/** @brief Přesune tažené záznamy z jiné otevřené pásky, zdrojová ztratí řádky z dragRows.
 * @param dst Cílová páska, po úspěchu ji překreslí volající přes refreshAfterEdit().
 * @param src Zdrojová páska, po úspěchu je už připravená k překreslení.
 * @param after Cílový řádek, počet položek znamená připojení na konec.
 * @return True po změně obou pásek. Při chybě, běžící práci nebo rozepsaných hodnotách zdroje false,
 * obě pásky zůstanou beze změny a důvod je v dst.problem.
 * @pre Hlavní vlákno mimo vykreslování tabulek, dst není src. */
bool takeRows(Tape &dst,Tape &src,unsigned after);

/**
 * @brief Vytvoří index načtené nebo nově sestavené pásky a připraví náhled WAV.
 * @details U fyzických záznamů s otiskem při otevření uchová cestu a otisk původního zdroje.
 * Pro BIN do 65533 bajtů vypočítá původ i pro odvozenou pásku ZX.
 * @param t Vlastněná relace s cestou a nejvýše 128 MiB dat, bez běžící úlohy. Existující index musí odpovídat datům.
 * @param[out] error Popis chyby indexování nebo velikosti.
 * @return Relace s indexem, při chybě prázdný ukazatel.
 * @details Prázdná TMZ začíná seznamem s akcí Put MZF pro přidání prvního programu.
 */
std::unique_ptr<Tape> indexed(std::unique_ptr<Tape> t, std::string &error);

/**
 * @brief Připraví náhradu původního obrazu z dokončeného čtení bez změny živé pásky.
 * @param old Původní páska se stabilním indexem, vlastněná oknem volajícího.
 * @param reader Dokončený přenos s identitou a revizí původní pásky. Při zpracování předá data.
 * @param[out] error Lokalizovaná příčina odmítnutí, při úspěchu se nemění.
 * @pre Hlavní vlákno mimo vykreslování, po úspěšném poll bez zrušení.
 * @return Nový vlastněný dokument se samostatnou identitou a prázdnou historií.
 * Ponechá původní panel i při nulovém počtu položek. U neprázdné pásky
 * omezí původní výběr poslední platnou položkou.
 * Při změně revize, typu nebo neúplných záznamech vrátí nullptr, původní obsah zůstane dostupný.
 */
std::unique_ptr<Tape> reloaded(const Tape &old,Transfer &reader,std::string &error);

/**
 * @brief Připraví poslech a předání již ověřené relace do otevřeného dokumentu.
 * @param t Živý dokument WAV patřící k ověřenému otisku.
 * @param settings Ověřené parametry převzaté hodnotou.
 * @return Prázdný text po předání úlohy, jinak diagnostika. Chybný manifest nemění relaci.
 * @pre Hlavní vlákno. Dokument musí přežít přípravu poslechu.
 * @post Po úspěchu přípravy poslechu převezme Workbench ověřené značky a pozici.
 * @throws std::bad_alloc Při nedostatku paměti.
 */
std::string applySession(Tape &t,tape::Session settings);

/** @brief Přidá textové značky do již otevřeného WAV.
 * @param path Uživatelem vybraná cesta UTF-8.
 * @param t Živý dokument WAV bez rozpracované úlohy.
 * @return Prázdný text po úspěchu, jinak diagnostika beze změny dokumentu.
 * @post Při úspěchu vznikne jediný krok historie značek s novou verzí. Volat v hlavním vlákně.
 * @throws std::bad_alloc Při nedostatku paměti. */
std::string loadLabels(const std::string &path,Tape &t);

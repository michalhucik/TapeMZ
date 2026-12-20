/**
 * @file editor.hpp
 * @brief Rozpracovaná pole editoru a předání příkazů do historie pásky.
 */
#pragma once
#include "libs/tape_ops/blocks.hpp"
#include <optional>
#include <array>
#include <future>

/**
 * @brief Editor vlastní pole jedné rozpracované změny na hlavním vlákně.
 * @invariant Odkazy na zdroj se neukládají. Příkaz se uplatní až po vykreslení.
 */
struct Editor {
    /** @brief Vyžádá konec měření stran a před uvolněním průběhu počká na pracovníka. */
    ~Editor();
    std::optional<tape::TagRow> inspectTag; /**< Jednorázový požadavek na zobrazení TLV, převezme jej vlastník po vykreslení. */
    tape::Sides sides; /**< Ověřený návrh obou stran svázaný s výběrem a revizí. */
    bool askRemove=false; /**< Žádost o společný dotaz na odebrání vybrané položky, převezme ji vlastník po vykreslení. */
    bool openSides = false; /**< Po potvrzení předat oba snímky novým dokumentům. */
    tape::Bytes created; /**< Nový MZF nebo ZX TAP pro samostatnou relaci. */
    std::vector<tape::Slice> createdOrigins; /**< Odkazy pro nový ZX TAP, jinak prázdné. */
    bool createdTap=false; /**< Při převzetí created použít příponu .tap místo .mzf. */

    /**
     * @brief Zobrazí editor včetně rozsahu skupinového přesunu a připraví nejvýše jednu operaci.
     * U 11h, 14h a 15h dovolí upravit jen platné bity, u 35h pouze data za identifikátorem a délkou.
     * @param r Živá aktuální revize.
     * @details Dlouhé překlady zalamuje podle šířky panelu. Ovládací prvky pod dolním okrajem jsou dostupné svislým posuvem.
     * @param[in,out] jp Volba japonské sady pro výpis a přepis znaků.
     * @param choices Volby 28h původní pásky pro měření stran, před spuštěním se zkopírují.
     * @post Chyba je v r.problem. Místní schránka přenáší vedle kopií i původ záznamů.
     * Po přijetí návrhu střihu stejné revize vybere začátek strany B a ověří oba obrazy.
     * Samotné rozdělení vyžaduje samostatné potvrzení uživatelem.
     */
    void draw(tape::Revision &r, bool &jp,const std::map<unsigned,unsigned> &choices={});

    /**
     * @brief Zpracuje jednorázový příkaz po vykreslení včetně historie, větvení, výměny nabídky a párových značek.
     * @param r Tatáž revize bez probíhající práce na pozadí.
     * @param history Zkratka -1 zpět, 1 vpřed nebo 0 pro příkaz panelu.
     * @return true při změně dokumentu, jinak false. Chyba je v r.problem.
     * @post Spotřebuje příkaz i připravené odkazy na zdroje, včetně případu chyby.
     */
    bool apply(tape::Revision &r, int history);

    /**
     * @brief Zkopíruje fyzické záznamy mezi páskami bez změny schránky. Zachová původ včetně vstupních programů po převodu do bloků.
     * @param dst Cílová revize bez aktivního pracovníka, přebírá vlastní kopii.
     * @param src Vypůjčená jiná páska se stabilním indexem do návratu.
     * @param rows Vypůjčené fyzické indexy od nuly, neprázdné a přísně rostoucí.
     * @param after Cílový řádek, počet položek znamená připojení na konec.
     * @return True po zápisu jednoho kroku historie. Při chybě zůstanou data
     * i výběr beze změny, dst.problem obsahuje důvod.
     * @pre Volá hlavní vlákno mimo vykreslování tabulky.
     */
    static bool copyAfter(tape::Revision &dst,const tape::Revision &src,const std::vector<unsigned> &rows,unsigned after);

    /** @brief Přesune fyzické záznamy do jiné pásky: ověří odebrání, zkopíruje a teprve potom odebere.
     * @param dst Cílová revize bez aktivního pracovníka. @param src Jiná zdrojová revize, také bez pracovníka.
     * @param rows Vypůjčené fyzické indexy zdroje od nuly, neprázdné a přísně rostoucí.
     * @param after Cílový řádek, počet položek znamená připojení na konec.
     * @return True po změně obou pásek, každá má vlastní krok historie.
     * Při chybě zůstanou obě beze změny a dst.problem obsahuje důvod.
     * @pre Volá hlavní vlákno mimo vykreslování tabulek. Rozepsané hodnoty zdroje posoudí volající. */
    static bool moveAfter(tape::Revision &dst,tape::Revision &src,const std::vector<unsigned> &rows,unsigned after);

    /** @brief Zkopíruje celé položky ve fyzickém pořadí do sdílené schránky.
     * @param src Vypůjčená otevřená páska se stabilním indexem.
     * @param rows Vypůjčené přísně rostoucí fyzické indexy.
     * @pre Volá hlavní vlákno. Schránka vlastní snímek včetně účinných pulzů UniCMT i po zavření zdroje.
     * @return True po nahrazení schránky, jinak false a popis v src.problem.
     * Při chybě zůstane dřívější obsah schránky beze změny. */
    static bool copyRows(tape::Revision &src,const std::vector<unsigned> &rows);

    /** @brief Nabídne kopii výběru ostatním procesům přes systémovou schránku.
     * @param src Vypůjčená otevřená páska se stabilním indexem.
     * @param rows Neprázdné rostoucí fyzické indexy bez duplicit.
     * @pre Hlavní vlákno s inicializovaným SDL. Nabídka vlastní bajty do odvolání SDL.
     * @return True po nahrazení systémové schránky, při chybě false a popis v src.problem.
     * Interní schránku ani historii nemění. U výběru s časováním UniCMT zděděným mimo výběr použije MZP1
     * včetně tabulky půlvln, do celkového limitu 64 MiB těla nabídky. */
    static bool publish(tape::Revision &src,const std::vector<unsigned> &rows);

    /** @brief Vloží ověřený obsah systémové schránky jako jeden vratný krok.
     * @param dst Vypůjčená upravitelná páska bez souběžného přístupu.
     * @param append Při true vloží na konec, jinak za vybraný řádek.
     * @pre Hlavní vlákno SDL po vykreslení. Obě schránky zůstanou beze změny.
     * @return True po změně, jinak false s popisem v dst.problem a bez zásahu do historie.
     * Zahrnuje odmítnutí neslučitelného časování MZT, při převodu do TMZ přebírá pulzy z nabídky. */
    static bool receive(tape::Revision &dst,bool append);

    /** @brief Ověří, zda má schránka položky určené k vložení.
     * @return True pro fyzické položky, false pro prázdnou schránku nebo surová data.
     * @pre Hlavní vlákno. Formát cíle se kontroluje až při vložení. */
    static bool hasEntries();

    /** @brief Vloží obsah sdílené schránky v jednom kroku historie.
     * @param append Při true vloží na konec, jinak za aktivní položku.
     * @param dst Vypůjčená upravitelná páska bez aktivního pracovníka.
     * @pre Volá hlavní vlákno po vykreslení.
     * @return True po změně. Při odmítnutí false a popis v dst.problem.
     * Obsah schránky se nemění. I po převodu do bloků se přenesou odkazy na zdrojové záznamy a časování UniCMT. */
    static bool pasteRows(tape::Revision &dst,bool append);

    /** @brief Formuláře s vlastním tlačítkem, které jejich hodnoty přenese do pásky. */
    enum class Form {
        Header, /**< Jméno, typ, adresy, komentář a tělo programu MZF. */
        Byte, /**< Jeden bajt těla. */
        Part, /**< Časování části bloku 46h. */
        Recording, /**< Modulace a rychlost bloku 40h nebo 41h. */
        Timing, /**< Pole časování bloku TZX nebo 43h. */
        Block, /**< Obsah vybraného bloku, který jde nahradit. Nový blok k vložení se nepočítá. */
        Group, /**< Jméno skupiny 21h. */
        Menu, /**< Volby nabídky 28h. */
        None /**< Žádný formulář, zároveň počet předchozích. */
    };

    /** @brief Zjistí, zda formuláře obsahují hodnoty, které ještě nejsou v pásce.
     * @param r Revize, které editor patří.
     * @return False i po změně revize, rozepsané hodnoty k ní už nepatří. Nic nemění.
     * Nepočítá formuláře pro vkládání nových záznamů, ty žádný stávající záznam nemění. */
    bool pending(const tape::Revision &r) const { return pending(r,Form::None); }

    /** @brief Zjistí, zda připravený příkaz panelu zahodí hodnoty z jiného formuláře.
     * @param r Revize, které editor patří.
     * @return True, pokud vedle formuláře, ze kterého příkaz pochází, zůstává rozepsaný další. */
    bool conflicts(const tape::Revision &r) const { return pending(r,queued() ? sending : Form::None); }

    /** @brief Vrátí true, pokud panel připravil příkaz pro apply(). Nic nemění. */
    bool queued() const { return command || patch; }

    /** @brief Požádá o použití rozepsaných hodnot při nejbližším vykreslení panelu.
     * @param[in,out] r Revize, které editor patří. Vybere rozepsanou položku.
     * @pre Hlavní vlákno. Volající zobrazí panel Edit této pásky.
     * @post Během čekání je committing() true. Vyřídí ho draw() a apply(), při neúspěchu zůstanou hodnoty rozepsané
     * a důvod je v r.problem. Více rozepsaných formulářů najednou použít nejde, požadavek se odmítne hned. */
    void commit(tape::Revision &r);
    /** @brief Vrátí true, dokud požadavek commit() čeká na vyřízení. Nic nemění. */
    bool committing() const { return confirming!=Form::None; }
    /** @brief Zruší čekající požadavek commit(), hodnoty nechá rozepsané. */
    void abort() { confirming=Form::None; nextRow.reset(); }
    /** @brief Zahodí rozepsané hodnoty. Připravený příkaz zůstane, pole se načtou znovu při dalším vykreslení. */
    void discard();
    /** @brief Zruší připravený příkaz včetně jeho dat, rozepsané hodnoty nechá. */
    void dropCommand();

private:
    /** @brief Vlastněný výsledek měření. Do převzetí náleží obě strany pouze pracovníkovi. */
    struct Measurement {
        tape::Sides images; /**< Nezměněné kopie stran, vrátí se i po zrušení. */
        unsigned cut=0; /**< Nenulová pozice při hledání vyváženého řezu místo měření hotových stran. */
        std::array<tape::Result,2> times; /**< Výsledky syntézy bez PCM v pořadí A, B. */
    };
    tape::Progress sideProgress; /**< Pouze atomická komunikace, platí do připojení pracovníka. */
    bool revealLengths=false; /**< Při prvním vykreslení měření posune výřez k údajům o kapacitě. */
    bool discardSides=false; /**< Při změně revize či výběru nelze převzít ani původní obrazy. */
    std::future<Measurement> measuring; /**< Úloha s přesunutými obrazy a vlastní kopií voleb. */
    std::map<unsigned,unsigned> measuredChoices; /**< Volby 28h použité při měření, změna ruší platnost výsledku. */
    std::array<tape::Result,2> lengths; /**< Poslední dokončené časové mapy stejného řezu a revize. */
    int minutes=30; /**< Kapacita jedné strany v minutách, výchozí pro C60. */

    /** @brief Nabídne návrh vyváženého střihu a nezávislé měření obou stran s vybranými větvemi.
     * @param r Stabilní zdroj s platným indexem, nezmění se.
     * @param choices Volby 28h v původním číslování.
     * @pre Vlákno GUI, platný snímek ImGui, alespoň dvě položky a platné row.
     * @post Panel ukáže zaplnění, rezervu nebo chybu. Po měření odhalí výsledky posunem výřezu. Dokud měření běží,
     * obrazy nelze převzít. Zrušení nezasáhne původní dokument. */
    void drawSides(const tape::Revision &r,const std::map<unsigned,unsigned> &choices);
    std::array<std::string,size_t(Form::None)> loaded; /**< Podoba formulářů po načtení, od ní se pozná rozepsaná hodnota. */
    std::string shownName; /**< Jméno MZF naposledy převzaté z pásky. */
    unsigned shownByte=0; /**< Bajt pásky na pozici offset při jejím zadání. */
    bool headerForm=false; /**< Vybraná položka má hlavičku MZF, kterou jde přepsat. */
    bool stale=false; /**< Hodnoty byly zahozeny, při vykreslení načíst pole znovu. */
    bool drawn=false; /**< Panel se od požadavku commit() vykreslil. */
    Form sending=Form::None; /**< Formulář, ze kterého pochází připravený příkaz. */
    Form confirming=Form::None; /**< Formulář, jehož tlačítko má commit() stisknout. */
    std::optional<unsigned> nextRow; /**< Položka, na kterou se přejde po rozhodnutí o rozepsaných hodnotách. */

    /** @brief Převede hodnoty jednoho formuláře na text k porovnání.
     * @param form Formulář mimo None.
     * @return Stejný text pro stejné hodnoty, prázdný pro nedostupný formulář. Nic nemění. */
    std::string state(Form form) const;
    /** @brief Společná kontrola pending() a conflicts().
     * @param r Revize, které editor patří.
     * @param except Formulář, který se nepočítá.
     * @return True při rozepsané hodnotě v jiném formuláři. */
    bool pending(const tape::Revision &r,Form except) const;
    /** @brief Vykreslí tlačítko formuláře a zapamatuje si, odkud příkaz pochází.
     * @param label Přeložený popisek.
     * @param form Formulář, jehož hodnoty tlačítko použije.
     * @pre Hlavní vlákno. Zakázání přes BeginDisabled() platí i pro požadavek commit().
     * @return True po stisku nebo při vyřízení commit(). */
    bool submit(const char *label,Form form);
    /** @brief Rozbalí následující oddíl, pokud je v něm tlačítko, které má stisknout commit().
     * @param form Formulář uvnitř oddílu. */
    void unfold(Form form) const;

    uint64_t version = 0; /**< Revize naposledy načtených polí. */
    unsigned row = 0; /**< Položka naposledy načtených polí. */
    unsigned type = 1; /**< Typ programu MZF. */
    unsigned start = 0x1200; /**< Adresa zavedení. */
    unsigned exec = 0x1200; /**< Adresa spuštění. */
    char name[69] = "PROGRAM"; /**< Pracovní jméno UTF-8 pro přepis nejvýše 16 znaků. */
    char comment[417]{}; /**< Nový komentář UTF-8 pro pole 104 bajtů. */
    bool replaceComment = false; /**< Výslovný souhlas s přepsáním původního komentáře. */
    bool confirmSize = false; /**< Souhlas s použitím fyzické délky těla na samostatné kopii. */
    tape::Bytes acceptedName; /**< Potvrzený obsah celého rizikového pole pro právě vybranou položku. */
    bool rename = false; /**< Přepsat název. */
    bool replace = false; /**< Nahradit datové tělo programu. */
    bool zxCode=false; /**< Generovat před daty hlavičku CODE, příznak dat bude FFh. */
    bool zxFromClip=false; /**< Místo ručního zápisu použít tělo v místní schránce. */
    unsigned zxFlag=255; /**< Příznak bloku bez hlavičky, platí 00h až FFh. */
    unsigned zxAddress=32768; /**< Počátek CODE, poslední bajt se musí vejít do FFFFh. */
    int zxPause=1000; /**< Pauza za každým blokem 10h v ms, v TAP se nepoužije. */
    char zxLabel[64]="CODE"; /**< Návrh názvu, při potvrzení nejvýše deset znaků ASCII. */
    char zxHex[4096]={}; /**< Ruční zadání bajtů bez příznaku a XOR. Plný buffer se odmítá. */

    /** @brief Sestaví návrh nového ZX TAP nebo vložení záznamů do otevřeného obrazu.
     * @param r Vypůjčená revize s platným indexem, případně zdroj BIN.
     * @pre Hlavní vlákno uvnitř editoru. Přípustné jsou BIN, TAP, TZX a TMZ.
     * @post Dokument se nemění. Platné potvrzení naplní created nebo připraví příkaz pro apply().
     * Neplatná data blokují potvrzení, u příznaku a pauzy ukáže přípustné meze. Vlastníkem snímků je editor až do převzetí.
     * @throws std::bad_alloc Při nedostatku paměti. */
    void drawZx(const tape::Revision &r);

    bool updateXor = false; /**< Přepočet kontrolního bajtu při editaci dat ZX. */
    bool patch = false; /**< Přenést změnu bajtu po vykreslení do téže revize a výběru. */
    unsigned offset = 0; /**< Pozice bajtu v těle programu nebo v bitových datech. */
    unsigned byte = 0; /**< Nová hodnota bajtu. */
    bool editMenu=false; /**< Rozpracovaná náhrada voleb vybraného 28h bez posunu cílů. */
    bool menuBranch=false; /**< Návrh nabídky 28h místo přímého skoku 23h. */
    unsigned jumpTarget=0; /**< Cíl přímého skoku před vložením. */
    std::vector<tape::BranchTarget> destinations; /**< Vlastní návrhy voleb 28h v pořadí přehrávače. */
    unsigned wrapLast=0; /**< Poslední fyzický index pro novou dvojici značek včetně. */
    unsigned repeats=2; /**< Počet průchodů nově zakládané smyčky v rozsahu 1 až 65535 při potvrzení. */
    char wrapName[256]{}; /**< Nový název skupiny, nejvýše 255 tisknutelných znaků ASCII a ukončovací nula. */
    char groupName[256]{}; /**< Návrh tisknutelného názvu 21h do 255 bajtů a ukončovací nula. */
    bool editableGroup=false; /**< Původní jméno lze beze ztrát zobrazit v poli ASCII. */
    unsigned unitLength=0; /**< Počet položek přesouvané skupiny či smyčky, jinak nula. */
    int legacyFormat = -1; /**< Modulace 40h nebo 41h, mimo tyto bloky -1. */
    int legacySpeed = 1; /**< Index poměru nebo stupeň podle modulace. */
    std::array<int,4> widths{}; /**< Návrh dlouhého a krátkého pulzu H/L v desetinách mikrosekundy. */
    bool manualPulses = false; /**< Použít čtveřici délek místo tabulkové rychlosti. */
    bool clearPulses = false; /**< Výslovný souhlas s nahrazením vlastních pulzů daného bloku. */
    int placement = 0; /**< Kam vložit nový blok, postupně za výběr, na začátek či konec. */
    int kind = 0; /**< Typ přidávaného bloku. */
    unsigned duration = 1000; /**< Délka pauzy v ms nebo zprávy v sekundách. */
    char text[256]{}; /**< Obsah nového textového bloku. */
    unsigned pulses = 1000; /**< Počet pulzů tónu 12h. */
    unsigned part = 0; /**< Index části bloku 46h. */
    unsigned rate = 44100; /**< Frekvence kontroly čtecího bodu v Hz. */
    bool custom = false; /**< Souhlas s odpojením profilu. */
    int loadedKind = -1; /**< Typ úspěšně načteného bloku, -1 dovolí pouze vložení. */
    int archiveType = 0; /**< Kategorie Archive Info. */
    int archiveRow = -1; /**< Index položky Archive Info, -1 bez výběru. */
    std::vector<tape::HardwareRow> hardware; /**< Návrh bloku 33h, pořadí odpovídá pásce. */
    unsigned hardwareRow=0; /**< U neprázdného návrhu platný index zobrazené trojice od nuly. */
    tape::Archive archive; /**< Vlastní záznamy včetně neznámých položek. */
    std::vector<tape::Parameter> timing; /**< Pole časování původního bloku s mezemi hodnot. */
    unsigned newClock=0; /**< Navržený nenulový počet Hz při vložení 43h. */
    unsigned newRom=0; /**< Verze ROM nového bloku, při potvrzení nejvýše 255. */
    int newMachine=0; /**< Index stroje pro nový blok podle en_TMZ_MACHINE. */
    bool rangeReady=false; /**< Rozsah vložení je načten pro aktuální výběr a revizi. */
    unsigned clockEnd = 0; /**< Index za poslední položkou ve fyzické působnosti 43h. */
    std::vector<unsigned> clockFiles; /**< Fyzické indexy 46h s částmi uvnitř aktuálního úseku 43h. */
    int clockFile=0; /**< Pozice kontrolovaného bloku v clockFiles od nuly, mimo náhled nula. */
    int clockPart=1; /**< Číslo prohlížené části od jedné. */
    std::optional<tape::ClockImpact> impact; /**< Poslední výpočet pro zvolený blok, část, frekvenci a návrh. */
    bool confirmClock = false; /**< Souhlas se změnou časové základny tohoto úseku. */
    int blockPage=1; /**< Stránka metadat aktuálního bloku od jedné. */
    int partPage=1; /**< Stránka značek zvolené části od jedné. */
    tape::Detail detail; /**< Pracovní kopie polí vybrané části, rezervy vždy podle uloženého stavu. */
    std::optional<tape::Detail> proposed; /**< Číselný výsledek nebo chyba poslední úpravy. Zaniká spolu s návrhem. */
    std::optional<tape::Action> command; /**< Příkaz čekající na konec snímku. */
    std::vector<tape::Slice> payloadSources; /**< Odkazy v pořadí položek připravených pro vložení bez převodu. */
    tape::Bytes payload; /**< Data pro náhradu nebo vložení. */

    /**
     * @brief Zahodí návrh nabídky a načte hardware, rozsah přesunu, jméno skupiny, pole bloku a vlastní délky pulzů.
     * @param r Revize kontejneru s případným výběrem.
     * @post U nepodporované položky nabídne nový blok, chybu části uchová v detail.
     */
    void loadBlock(const tape::Revision &r);

    /** @brief Porovná účinný takt a rezervu čtečky vybrané části před změnou a po ní.
     * @param r Vypůjčená revize s vybraným blokem 43h nebo místem vložení.
     * @param inserting Při vložení použije newClock, jinak druhé pole timing.
     * @pre Aktivní panel hlavního vlákna s načteným rozsahem působnosti 43h.
     * @post Po změně bloku, části nebo frekvence obnoví náhled. Prázdný úsek přeskočí.
     * Chybu dekódování pouze zobrazí. Obsah pásky se nemění. */
    void drawClock(const tape::Revision &r,bool inserting=false);

    /**
     * @brief Nabídne modulaci, rychlost nebo vlastní pulzy a připraví náhradu bloku.
     * @param r Vypůjčená revize, případné chyby uloží do jejího pole problem.
     * @pre Vláknu GUI patří aktivní okno s načteným úplným blokem 40h nebo 41h.
     * @post Zdrojové bajty jsou beze změny, návrh čeká na běžné potvrzení editoru.
     */
    void drawLegacy(tape::Revision &r);
    /**
     * @brief Zobrazí seznam zařízení 33h a umožní změnu typu, ID i kompatibility.
     * @pre Aktivní panel Edit ve vlákně GUI, hardwareRow v rozsahu neprázdného návrhu.
     * @return True pro neprázdný návrh tvořený výhradně bajty, jinak false.
     * @post Upraví jen vlastní návrh a výběr, neznámou kompatibilitu nepřepíše.
     * @throws std::bad_alloc Při nedostatku paměti na nový řádek.
     */
    bool drawHardware();
    /**
     * @brief Nabídne změny fyzického bloku nebo vkládání nových záznamů.
     * U bloku 11h lze před potvrzením přepočítat pět délek podle rychlosti Sinclair.
     * U 21h zpřístupní pouze původně tisknutelné jméno, u 24h nenulový počet opakování.
     * @param r Zobrazený dokument. Případná chyba je v r.problem.
     * @pre Aktivní panel Edit se stavem načteným přes loadBlock.
     * @details Při nedostatku místa přesouvá další tlačítka na nový řádek.
     * Pro 33h nepovolí vložení ani náhradu s neplatným polem.
     * Pro nový 43h v TMZ vyžaduje souhlas s dopadem na následující bloky.
     * Pro novou skupinu nebo smyčku zobrazí počátek a poslední zahrnutý fyzický index.
     * @post Potvrzenou operaci uloží do command a payload do konce snímku.
     */
    void drawBlock(tape::Revision &r);

    /**
     * @brief Zobrazí typované parametry části a porovná čtecí bod s návrhem.
     * @details Každá změna hodnoty zruší souhlas s odpojením profilu a obnoví náhled.
     * Změna části, čtečky nebo revize a reset polí zahodí celý návrh.
     * @param r Dokument se zvoleným blokem 46h a platným počtem částí.
     * @post Při úspěchu přípravy čeká command na výměnu, chyba je v r.problem.
     * Při nedostatku šířky přesune volbu frekvence čtečky na nový řádek.
     * Při rozbalení TLV na konci okna posune obsah k první stránce.
     * Zvolenou položku TLV lze předat Hexdumpu přes inspectTag beze změny revize.
     */
    void drawPart(tape::Revision &r);

    /** @brief Připraví vložení 23h či 28h nebo náhradu voleb 28h a ukáže posuny cílů.
     * @param r Vypůjčená revize s platným výběrem TZX nebo TMZ po celou dobu volání.
     * @pre Hlavní vlákno uvnitř snímku ImGui.
     * @post Po potvrzení předá požadavek přes command do apply(). Dokument zůstane beze změny.
     * @throws std::bad_alloc Při nedostatku paměti na nový řádek či jeho text. */
    void drawBranch(const tape::Revision &r);
};

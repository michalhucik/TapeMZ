/**
 * @file batch.hpp
 * @brief Dávkové převody s náhledem, odděleným zveřejněním a přehledem výsledků CSV.
 */
#pragma once
#include "libs/tape_ops/catalog.hpp"
#include <SDL3/SDL.h>
#include <cstdio>
#include <array>
#include <future>
#include <mutex>

/**
 * @brief Dávka nad cestami nebo vlastním snímkem označených programů otevřeného dokumentu.
 * @invariant V době práce může GUI číst pouze atomické počítadlo a nastavit cancel.
 * Výsledek každého převodu zůstává až do potvrzení v soukromém dočasném souboru.
 */
struct Batch {
    /** @brief Vytvoří prázdnou souborovou dávku bez spuštění úloh. */
    Batch()=default;

    /** @brief Zkopíruje programy z otevřené revize včetně neuložených úprav.
     * @param doc Vypůjčený dokument s živými daty do návratu.
     * @param name Název pro výstupní šablonu. Nepoužívá se pro čtení.
     * @param rows Neprázdný vzestupný výběr fyzických indexů od nuly.
     * @pre Dokument se během kopie nemění. Výhradní přístup na vlákně GUI.
     * @post Neúplné a řídicí položky se v náhledu označí chybou. Snímek nelze uložit jako souborový plán.
     * @throws std::invalid_argument Při prázdném, neuspořádaném nebo neplatném výběru.
     * @throws std::bad_alloc Při nedostatku paměti. Nezapisuje na disk. */
    Batch(const TapeDocument &doc,const std::string &name,const std::vector<unsigned> &rows);

    /** @brief Požadavek na otevření výsledku, aktuální zprávu nebo výběr ve shodném obrazu. Vlastní cestu i otisk. */
    struct Location {
        std::string path; /**< Cesta ke zdroji nebo uloženému výsledku. */
        std::string digest; /**< SHA-256 před otevřením, prázdný vypíná výběr. */
        unsigned index=0; /**< Fyzický index od nuly. */
        bool report=false; /**< Otevřít zprávu aktuálního dokumentu bez přenosu starého indexu. */
    };
    Location jump; /**< Hlavní smyčka spotřebuje cestu při zavření katalogu nebo detailu dávky. */
    tape::Collection collection; /**< Snímek vstupů bez vzorků a bez ukládání na disk. */
    std::vector<unsigned> visible; /**< Indexy po filtraci kolekce. */
    bool japanese=false; /**< Volba znakové sady při sestavení kolekce. */

    /** @brief Sestaví katalog postupným načítáním souborů bez převodu programů.
     * @pre Výhradní přístup k dávce kromě příznaku cancel a čítače done, žádný náhled.
     * @post Chyba souboru je na jeho řádku. Při celkové chybě nebo zrušení
     * zůstane prázdný katalog a zpráva v error. Nikam nezapisuje. */
    void scanCollection();

    /** @brief Vyfiltruje katalog podle názvu, souboru, formátu nebo otisku.
     * @param query Vypůjčený text UTF-8, prázdný ponechá všechny řádky. Předpona mzf: nebo body: omezí hledání na určený otisk.
     * @param mode 0 vše, 1 shoda MZF, 2 shoda těla, 3 chyby vstupů a záznamů.
     * @pre Hotový katalog, výhradní přístup.
     * @post Přepíše visible, četnosti v celé sadě zůstanou zachovány.
     * @throws std::bad_alloc Při nedostatku paměti. */
    void filterCollection(const char *query,int mode);

    /** @brief Plán jednoho výstupu, nebo chyba vstupu bez výstupu. */
    struct Item {
        std::string source; /**< Vstupní cesta. */
        std::string name; /**< Název výstupu bez adresáře. */
        std::string warning; /**< Upozornění na ztráty při převodu. */
        std::string error; /**< Chyba bránící dokončení položky. */
        uint64_t offset = 0; /**< Pozice v dočasném souboru od začátku. */
        unsigned size = 0; /**< Počet připravených bajtů, nula při chybě přípravy. */
        bool saved = false; /**< Již úspěšně publikovaný výsledek se neopakuje. */
        size_t input=0; /**< Pořadí zdroje od nuly, platné do zavření náhledu i pro shodné cesty. */
        TapeFormat detected=TAPE_RAW; /**< Rozpoznaná rodina zpracovávaného vstupu, po dekódování zvuku WAV. */
        std::string profile{}; /**< Skutečná volba převodníku MZF. Prázdná pro extrakci nebo jiný vstup. */
        bool renamed=false; /**< Obsazený nebo rezervovaný název vyžadoval číselnou příponu. */
    };
    /** @brief Volby 28h jedné pásky, indexy se vztahují k přesnému obsahu podle SHA-256. */
    struct Route {
        std::string source; /**< První zdroj pro titulek. */
        std::map<unsigned,std::vector<tape::Branch>> menus; /**< Rozebrané nabídky podle fyzických indexů. */
        std::map<unsigned,unsigned> choices; /**< Vybrané větve od nuly, absence znamená nerozhodnuto. */
        unsigned count = 0; /**< Počet bloků pro ověření cíle. */
    };
    std::map<std::string,Route> routes; /**< Otisk souboru na nabídky a rozhodnutí. */
    bool resume = false; /**< Přeskočit již existující shodné výstupy po porovnání bajtů. */
    std::vector<std::string> paths; /**< Vlastněné vstupní cesty v pořadí uživatele, u snímku jediný název pro šablonu. */
    /** @brief Strany jednotlivých výskytů paths. Chybějící konec i znak '-' znamenají bez přiřazení.
     * @invariant Nejvýše paths.size() prvků. Povoleno jen A, B a -. Při přesunu a odstranění postupuje s cestou. */
    std::vector<char> sides;
    std::string folder; /**< Adresář výstupů, zadává se před náhledem. */
    tape::Options options; /**< Volby stejného převodníku jako u jednotlivé pásky. */
    char pattern[128] = "{stem}"; /**< Název bez přípony, podporuje {stem}, {index} a {side}. */
    bool normalizeEnd = false; /**< Přepsat možnou koncovou adresu na délku pouze v pracovní kopii. */
    bool extract = false; /**< Vyjmout jednotlivé MZF místo převodu celé pásky. */
    std::vector<Item> items; /**< Náhled celé dávky, platný po dokončení přípravy. */
    tape::Progress progress; /**< Sdílený příznak zrušení a průběh uvnitř položky. */
    std::string error; /**< Chyba celé operace, chyby jednotlivých souborů jsou u položek. */

    /**
     * @brief Přidá pravidelné soubory páskových a zvukových formátů podle přípon.
     * @param root Vypůjčená cesta UTF-8 k existujícímu adresáři.
     * @param recursive Zahrnout také podadresáře. Vnořené odkazy a body změny zpracování Win32 vynechá.
     * @pre Souborová dávka bez náhledu a katalogu, výhradní přístup kromě progress a done.
     * @post Připojí seřazené cesty jako jeden celek, původní pořadí a strany zůstanou.
     * Při chybě čtení, prázdném výběru, překročení limitu nebo zrušení nastaví error
     * a nepřidá nic. Obsah souborů nečte, přípona sama nezaručuje platný záznam.
     * @throws std::bad_alloc Při nedostatku paměti na samotnou diagnostiku.
     */
    void addDirectory(const std::string &root,bool recursive);

    /**
     * @brief Sestaví CSV aktuálního náhledu včetně neúspěšných vstupů a již uložených výstupů.
     * @pre Výhradní přístup k hotové dávce, jiné vlákno smí nastavit progress.cancel.
     * @return Vlastněné bajty UTF-8 se záhlavím. Sloupce s názvy neobsahují složky.
     * @post Nemění dávku ani soubory, nepřebírá dočasné výstupy.
     * @throws std::runtime_error Při přerušení, překročení 64 MiB nebo selhání proudu.
     * @throws std::bad_alloc Při nedostatku paměti.
     */
    tape::Bytes resultsCsv() const;

    /**
     * @brief Zjistí stranu kazety podle pořadí vstupu, i při shodě cest.
     * @param index Pořadí od nuly.
     * @pre Vstupy se během dotazu nemění.
     * @return A nebo B, bez přiřazení či mimo rozsah vrátí -.
     */
    char side(size_t index) const;

    /**
     * @brief Zamění dva vstupy i jejich označení stran před přípravou dávky.
     * @param a První pořadí od nuly.
     * @param b Druhé pořadí od nuly.
     * @pre Výhradní přístup bez aktivního náhledu, úlohy nebo indexu sbírky.
     * @post Neplatné pořadí ignoruje. Volby tras vázané na obsah zůstávají platné.
     * @throws std::bad_alloc Při nedostatku paměti zůstane pořadí nezměněné.
     */
    void swapInputs(size_t a,size_t b);

    /**
     * @brief Odebere jeden výskyt zdroje a jeho přiřazení strany.
     * @param index Pořadí od nuly. Neplatné pořadí ignoruje.
     * @pre Výhradní přístup k souborové dávce před přípravou náhledu a indexu.
     * @post Ostatní přiřazení zůstávají u svých vstupů. Soubor na disku se nemění.
     */
    void eraseInput(size_t index);

    /**
     * @brief Vrátí do vstupního seznamu chyby přípravy včetně přiřazených stran.
     * @pre Dokončená souborová dávka bez čekajících zápisů. Výhradní přístup.
     * @post Uvolní náhled a pracovní soubor, zruší souhlas. Nemění uložené výstupy.
     * @throws std::bad_alloc Při nedostatku paměti zůstane původní plán platný.
     */
    void retryFailedInputs();

    /**
     * @brief Uloží vstupní seznam, šablonu, strany, parametry obnovy a volby tras do souboru.
     * @details Nestandardní parametry detekce nebo obnovy vyžadují formát 5.
     * Jinak zachová formát 3 bez stran nebo 4 pro přiřazení či šablonu se stranou.
     * @param path Cesta UTF-8. Dávka musí být v klidu.
     * @param overwrite Uživatel potvrdil přepsání existujícího souboru, jinak se existující soubor odmítne.
     * @return true při úspěchu, jinak false a popis v error.
     * @post Snímek označených programů odmítne bez zápisu. Soubor obsahuje soukromé cesty, žádná data připravených převodů.
     */
    bool savePlan(const std::string &path,bool overwrite=false);

    /**
     * @brief Obnoví plán verzí 1 až 5 bez čtení uvedených souborů. Před verzí 4 chybí strany, před 5 rozšířená detekce.
     * @param path Existující soubor UTF-8 do 16 MiB.
     * @pre Jen souborová dávka. Snímek označených programů odmítne bez čtení.
     * Žádný rozpracovaný náhled ani aktivní úloha.
     * @return true po načtení voleb, false při chybě bez změny plánu, popis v error.
     * @post Žádný převod se nespustí, je třeba znovu připravit a schválit náhled.
     */
    bool loadPlan(const std::string &path);

    /**
     * @brief Nastaví typ převodu včetně kontejneru a režimu extrakce.
     * @param kind Platný index cíle z nabídky 0 až 10.
     * @pre Výhradní přístup při úpravě plánu. Nemůže selhat.
     */
    void setFormat(int kind);

    /** @brief Vyžádá zastavení a uzavře pracovní soubor až po dokončení úlohy. */
    ~Batch();

    /**
     * @brief Připraví nové výstupy a nahradí předchozí náhled.
     * @pre Platné paths, folder a options, u snímku neměnný název a cíl MZF, výhradní přístup mimo progress.
     * Obsazený cíl nebo pracovní soubor .tapemz-part vyžaduje další volné jméno.
     * Při obnově uzná za hotový jen bajtově shodný běžný soubor bez symlinku.
     * @post Cíle nevytvoří. Zachová index zdroje položky pro opakování. Chyby uloží k položkám nebo do error.
     */
    void prepare();

    /**
     * @brief Zveřejní dosud neuložené připravené soubory se zákazem přepisu.
     * @pre Potvrzený náhled, stejný adresář, žádný souběžný přístup mimo progress.
     * @post Kolize nepoškodí existující soubor. Úspěšné položky mají saved.
     */
    void publish();

    /**
     * @brief Převezme hotovou práci a výsledek dialogu, pro vstupní adresář spustí průchod na pozadí.
     * @pre Volat ve smyčce GUI. Žádné otevřené dialogy nesmějí přežít instanci.
     * @return true, pokud se stále čeká na dialog nebo pracovní vlákno.
     */
    bool update();

    /**
     * @brief Vykreslí modalitu, přijme volby a případně spustí práci mimo GUI.
     * @param window Hlavní okno žijící po dobu všech vyvolaných dialogů.
     * @return true při žádosti o zavření, jen pokud žádná práce neprobíhá.
     * @pre Volat po update() v rámci otevřeného modálního panelu.
     * @details Detail výsledku dovolí otevřít aktuální zprávu zdroje nebo zapsaný soubor přes jump.
     * Nad snímkem výběru nelze změnit zdroj, recept ani ukládat plán. Dialog složky i zápis pracují se stejnou kopií.
     * @post Šířka panelu určuje zalomení přeložených voleb. Návrat ze seznamu
     * výstupů zruší souhlas se zápisem i soubor připravených dat.
     */
    bool draw(SDL_Window *window);

private:
    /** @brief Snímek v pořadí pásky. Dvojice obsahuje fyzický index a vlastní MZF včetně hlavičky.
     * Prázdné bajty označují neexportovatelnou položku. Prázdný seznam označuje dávku z disku. */
    std::vector<std::pair<unsigned,tape::Bytes>> programs;
    std::unique_ptr<FILE,int (*)(FILE *)> spool{nullptr,std::fclose}; /**< Vlastní dočasný soubor, fclose ho po dokončení úlohy uzavře a odstraní. */
    std::future<void> job; /**< Úloha s výhradním přístupem k seznamu a datům. */
    std::atomic<unsigned> done{0}; /**< Hotové položky aktivní operace. */
    unsigned total = 0; /**< Počet vstupů nebo výstupů aktivní operace. */
    bool recursiveInputs=false; /**< Při příštím přidání složky projít i podadresáře. */
    bool scanningInputs=false; /**< Aktivní úloha hledá cesty, done obsahuje počet shod. */
    bool collecting=false; /**< Aktivní úloha připravuje katalog, nastavuje hlavní vlákno. */
    bool listSaved=false; /**< Poslední pokus o zápis CSV uspěl. */
    int detail=-1; /**< Index otevřeného detailu výsledku. Platný jen po dobu modálního dialogu. */
    int matchMode=0; /**< Režim filtru zobrazení katalogu. */
    char search[160]{}; /**< Text filtru kolekce v UTF-8. */
    bool saving = false; /**< Zapisuje připravené výstupy. */
    bool accepted = false; /**< Uživatel potvrdil náhled. */
    int format = 0; /**< Volba receptu. */
    std::mutex lock; /**< Synchronizuje callback výběru cest. */
    /** @brief Určení výsledku dialogu před jeho otevřením. */
    enum class Pick {
        Inputs, /**< Přidání vstupních souborů. */
        InputFolder, /**< Výběr adresáře pro jednorázové doplnění seznamu cest. */
        Folder, /**< Výstupní adresář. */
        Load, /**< Obnova uloženého plánu. */
        Results, /**< Uložení aktuálního stavu výstupů do nového CSV. */
        Csv, /**< Uložení viditelných řádků katalogu do nového CSV. */
        Save /**< Uložení do nového plánu. */
    };
    bool picker = false; /**< Probíhá výběr cesty. */
    Pick request = Pick::Inputs; /**< Druh právě vyvolaného dialogu. */
    bool overwrite=false; /**< Uživatel v dialogu potvrdil přepsání cíle. Chrání lock. */
    std::vector<std::string> chosen; /**< Cesty předávané do smyčky GUI. */
    std::string dialogError; /**< Chyba dialogu SDL. */

    /**
     * @brief Přenese výsledek systémového dialogu bez přístupu k ImGui.
     * @param context Živá instance Batch.
     * @param files Vypůjčené cesty do návratu, NULL při chybě.
     * @param filter Nevyužitý index filtru.
     * @post Výsledek je připraven k převzetí pod zámkem.
     */
    static void SDLCALL picked(void *context,const char *const *files,int filter);
};

/**
 * @brief Kontext přidání programů MZF, M12 a MZT na zvolenou hranici otevřené pásky.
 * @invariant Neobsahuje odkaz do indexu ani dat cíle. Od předání pracovníku
 * do převzetí výsledku vlastní výhradní přístup pracovní vlákno.
 */
struct ProgramImport {
    std::array<uint16_t,4> pulses{}; /**< Rychlost v místě vložení do cílového MZT, pro TMZ se nepoužívá. */
    std::vector<tape::Slice> origins; /**< Po úspěchu jeden odkaz na zdrojový program pro každý vložený záznam MZT či blok TMZ, bez samostatného odkazu na nastavení rychlosti. */

    unsigned boundary=0; /**< Počet řádků před novými daty. Na začátku pásky se první CMTSPEED ignoruje. */

    /** @brief Přečte účinnou rychlost pro další program, bez změny cíle.
     * @param doc Živý dokument s platným indexem do návratu.
     * @param before Index řádku, před který se vkládá. Hodnoty od počtu řádků výše znamenají konec.
     * @pre Hlavní vlákno před spuštěním úlohy.
     * @post Vyčistí původ předchozího výsledku. První CMTSPEED se jako při čtení ignoruje. */
    void capture(const TapeDocument &doc,unsigned before=UINT32_MAX);
};

/**
 * @brief Sestaví nový obraz v paměti z uspořádaných cest bez zásahu do zdrojů.
 * @param paths Neprázdný seznam vstupů UTF-8 beze změny do návratu.
 * @param format TAPE_MZF pro spojení MZF do MZT, TAPE_TMZ pro převod celých pásek.
 * @param progress Sdílený příznak zrušení. Po dobu běhu smí GUI zapisovat pouze cancel.
 * @param put Pro vložení do pásky omezí vstupy na programy Sharp a ověří
 * zděděné časování. Při převodu do TMZ přiřadí původ každému vydanému bloku. Při chybě smaže původy. NULL zachová běžné spojování pásek.
 * @param combined Volitelný výhradně zapůjčený výstup pro novou pásku bez cíle put.
 * Při úspěchu obdrží rozsahy v pořadí výstupu, při chybě zůstane prázdný.
 * Pokud je zadáno put, používá se výhradně put->origins a combined se ignoruje.
 * @return Hotová data a upozornění, nebo pouze popis chyby včetně problematického vstupu.
 * @post Nezapisuje na disk. Vstupy se uvolňují průběžně.
 */
tape::Result assemble(const std::vector<std::string> &paths,TapeFormat format,tape::Progress &progress,ProgramImport *put=nullptr,
                      std::vector<tape::Slice> *combined=nullptr);

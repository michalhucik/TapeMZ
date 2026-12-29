/**
 * @file preferences.hpp
 * @brief Uživatelské nastavení okna a omezená historie souborů.
 */
#pragma once
#include "audio_config.hpp"
#include <map>
#include <string>
#include <vector>

/** @brief Obdélník okna nebo pracovní plochy v souřadnicích SDL.
 * @invariant Kladná šířka i výška, počátek může ležet vlevo nebo nad hlavním displejem.
 * Neobsahuje odkaz na monitor ani název dokumentu. */
struct WindowRect {
    int x; /**< Vodorovná souřadnice levého horního rohu klientské plochy. */
    int y; /**< Svislá souřadnice levého horního rohu klientské plochy. */
    int w; /**< Šířka okna bez rámu. */
    int h; /**< Výška okna bez rámu. */
    /** @brief Ověří bezpečný rozsah údajů načtených z profilu.
     * @return True pro použitelný obdélník okna bez ohledu na dostupnost monitoru. */
    bool valid() const;
    /** @brief Porovná polohu i rozměry bez vedlejších účinků.
     * @param other Druhý obdélník, pouze vypůjčený.
     * @return True při přesné shodě všech čtyř souřadnic. */
    bool operator==(const WindowRect &other) const;
    /** @brief Přizpůsobí okno pracovní ploše s největším překryvem.
     * @param screens Vypůjčené pracovní plochy SDL, první je výchozí.
     * @return Obdélník uvnitř plochy, při ztrátě monitoru vycentrovaný.
     * Prázdný seznam vrací původní hodnoty.
     * @pre Platné rozměry, souřadnice v rozsahu desktopu SDL. */
    WindowRect fit(const std::vector<WindowRect> &screens) const;

    /** @brief Umístí dialog nad střed vlastníka do pracovní plochy jeho monitoru.
     * @param area Dostupná plocha bez systémového panelu nebo sdílený viewport.
     * @param width Požadovaná šířka dialogu po škálování.
     * @param height Požadovaná výška dialogu po škálování.
     * @pre Kladné rozměry a souřadnice v rozsahu desktopu SDL.
     * @return Vlastní obdélník uvnitř plochy. Příliš velký dialog se zmenší.
     * Bez přístupu k systému oken, nemění stav a nemůže selhat. */
    WindowRect dialog(WindowRect area,int width,int height) const noexcept;

    /** @brief Po změně monitorů zachová dosažitelné okno i přes hranici obrazovek.
     * @param screens Vypůjčené pracovní plochy bez systémových panelů.
     * @pre Platné rozměry v rozsahu SDL.
     * @return Původní umístění při dostupném horním okraji nebo chybějících údajích,
     * jinak výsledek fit. Nemění uložené rozložení. */
    WindowRect recover(const std::vector<WindowRect> &screens) const;

    /** @brief Rozvrhne okna na této pracovní ploše do mřížky, při nedostatku místa do kaskády.
     * @param count Počet oken včetně hlavního. Nula vrátí prázdný seznam.
     * @param reset Vynutí vystředěnou kaskádu výchozích rozměrů i pro jediné okno.
     * @pre Kladné rozměry plochy v souřadnicích SDL po odečtení místa pro titulek systému.
     * @return Vlastní obdélníky v pořadí otevření, první pro hlavní okno.
     * Při rozměrech pod minimem okna má přednost dostupnost jeho levého horního rohu.
     * @throws std::bad_alloc Při nedostatku paměti. */
    std::vector<WindowRect> arrange(size_t count,bool reset=false) const;
};

/**
 * @brief Nastavení jedné instance s cestami UTF-8 v pořadí od nejnovější.
 * @invariant Nejvýše deset jedinečných cest, bez automatického otevírání.
 * Instanci používá pouze hlavní vlákno. Sonda pracuje s odděleným souborem.
 */
struct Preferences {
    int width=1280; /**< Obnovená šířka okna v souřadnicích SDL. */
    int height=800; /**< Obnovená výška okna v souřadnicích SDL. */
    static constexpr int zoomMin=75; /**< Nejmenší měřítko rozhraní v procentech DPI. */
    static constexpr int zoomMax=150; /**< Největší uživatelské měřítko v procentech DPI. */
    static constexpr int zoomStep=5; /**< Krok posuvníku v procentních bodech, starší hodnoty se čtou přesně. */
    /** @brief Vrátí sousední polohu posuvníku ve zvoleném směru i pro starší profily.
     * @param value Platné měřítko včetně mezí zoomMin a zoomMax.
     * @param right True pro zvýšení, false pro snížení.
     * @return Nejbližší krok v daném směru nebo krajní hodnotu při pokusu o překročení.
     * @pre Rozdíl mezí je násobkem zoomStep. Funkce nemění stav a nemůže selhat. */
    static constexpr int adjacentZoom(int value,bool right) noexcept {
        const int offset=value-zoomMin;
        if (right) return value==zoomMax ? zoomMax : zoomMin+(offset/zoomStep+1)*zoomStep;
        return value==zoomMin ? zoomMin : zoomMin+((offset-1)/zoomStep)*zoomStep;
    }
    int zoom=100; /**< Zvětšení rozhraní vzhledem k DPI v rozsahu zoomMin až zoomMax. */
    std::map<unsigned,WindowRect> layout; /**< Pozice hlavního okna (0) a až 32 dalších podle pořadí otevření. */
    /** @brief Šířky inspektorů v logických bodech, chybějící klíč volí automatickou.
     * Klíč tvoří trojnásobek pořadí displeje SDL od nuly plus 0 pro záznamy,
     * 1 pro Hexdump nebo 2 pro zprávu. Prvních 32 displejů, rozsah 180 až 640. */
    std::map<unsigned,int> inspectorWidths;
    bool maximized=false; /**< Při spuštění maximalizovat po vytvoření okna. */
    bool persist=true; /**< Při uložení připojit poslední cesty. Bez této volby platí jen do ukončení programu. */
    std::string language="en"; /**< Kód katalogu nebo auto pro jazyk systému. Angličtina používá původní řetězce. */
    bool inspector=true; /**< Výchozí zobrazení podrobností v širokém okně. */
    int style=2; /**< Zobrazení jmen 0 UTF-8, 1 ASCII, 2 CG1, 3 CG2. */
    /** @brief Kódy nabídky Settings. První je výchozí angličtina, poslední auto vybírá při spuštění podle SDL. */
    inline static constexpr const char *languages[]={"en","cs","de","es","fr","it","ja","nl","pl","sk","uk","auto"};
    /** @brief Zjistí index jazyka pro výběr katalogu.
     * @return Index do languages nebo -1 pro neznámou hodnotu. Nemění stav. */
    int languageIndex() const;
    bool newWindow=false; /**< Při otvírání další pásky vytvořit samostatné okno. */
    int placesWidth=210; /**< Šířka levého sloupce prohlížeče v logických bodech. */
    int placesOpen=7; /**< Bity rozbalení záložek, nedávných složek a zařízení, bit 3 skrývá celý panel. */
    std::vector<std::pair<std::string,std::string>> bookmarks; /**< Vlastní názvy a absolutní cesty záložek. */
    std::string openDir; /**< Vstupní složka ukládaná jen s historií. */
    std::string saveDir; /**< Výstupní složka ukládaná jen s historií. */
    std::vector<std::string> folders; /**< Nejvýše deset potvrzených složek IGFD, nejnovější první, odděleně od dokumentů. */
    /** @brief Přesune potvrzenou složku prohlížeče na začátek historie.
     * @param path Vypůjčená absolutní cesta v UTF-8 bez řídicích znaků.
     * @pre Volá hlavní vlákno mimo průchod seznamem. Cesta nemusí existovat.
     * @post Ignoruje neplatný vstup, odstraní duplicity a ořízne seznam na deset položek.
     * Ve Windows sjednotí lomítka a při srovnání ignoruje velikost písmen podle samePath().
     * @throws std::bad_alloc Při nedostatku paměti. Funkce nepřistupuje na disk. */
    void rememberFolder(const std::string &path);
    /** @brief Vrátí název složky s rozlišením stejných názvů podle nadřazené cesty.
     * @param index Pořadí od nuly v historii složek.
     * @return Vlastní text v UTF-8, pro kořen celá cesta, mimo rozsah prázdný řetězec.
     * @pre Platné absolutní cesty. Nečte disk ani nemění historii. */
    std::string folderLabel(size_t index) const;
    /** @brief Určí počáteční složku souborového dialogu.
     * @details Bere první existující složku v pořadí: složka od volajícího, zapamatovaná složka stejného směru
     * (saveDir pro zápis, openDir pro čtení), u zápisu ještě openDir, nakonec @p fallback.
     * @param output Dialog vybírá cíl zápisu.
     * @param requested Složka od volajícího, například složka otevřené pásky, nebo prázdný řetězec.
     * @param fallback Náhradní složka, obvykle z fallbackFolder().
     * @return Vybraná složka v UTF-8. Když žádná z předchozích neexistuje, @p fallback beze změny.
     * @pre Hlavní vlákno. Zjišťuje jen existenci složek na disku, stav nemění.
     * @throws std::bad_alloc Nedostatek paměti. */
    std::string dialogFolder(bool output,const std::string &requested,const std::string &fallback) const;
    /** @brief Náhradní počáteční složka dialogu, když si program žádnou nepamatuje.
     * @details Pracovní adresář, pokud existuje a není kořenem disku. Program otevřený z Finderu na macOS má
     * pracovní adresář "/", dialog pak začne v Dokumentech, případně v domovské složce.
     * @param current Pracovní adresář (SDL_GetCurrentDirectory()), smí být prázdný.
     * @param documents Složka Dokumenty (SDL_GetUserFolder()), smí být prázdná.
     * @param home Domovská složka, smí být prázdná.
     * @return Absolutní cesta první vyhovující existující složky bez koncového oddělovače. Když žádná nevyhoví,
     * absolutní tvar @p current, při prázdném pracovního adresáře procesu.
     * @pre Zjišťuje jen existenci složek na disku, stav nemění.
     * @throws std::bad_alloc Nedostatek paměti. */
    static std::string fallbackFolder(const std::string &current,const std::string &documents,const std::string &home);
    bool japanese=false; /**< Výchozí zobrazení názvů nově otevíraných dokumentů. */
    audio::Line audio; /**< Zvuková linka mezi PC a počítačem. */
    std::vector<std::string> recent; /**< Vlastní absolutní cesty pouze k dokumentům na disku. */

    /**
     * @brief Určí absolutní cestu bez požadavku na existenci souboru.
     * @param path Vypůjčená cesta v UTF-8.
     * @return Absolutní cesta nebo původní řetězec při chybě souborového systému.
     * @throws std::bad_alloc Nedostatek paměti.
     */
    static std::string absolutePath(const std::string &path);

    /** @brief Porovná cesty pro historii a opětovné otevření dokumentu.
     * @param a První vypůjčená cesta v UTF-8 bez nulových bajtů.
     * @param b Druhá cesta ve stejném tvaru.
     * @pre Platné řetězce po dobu volání. Nevyžaduje zámek ani existenci souborů.
     * @return Na Windows shoda po sjednocení oddělovačů bez rozlišení velikosti
     * písmen přes CompareStringOrdinal. Jinde a při chybě převodu shoda bajtů.
     * Nekontroluje odkazy ani identitu objektů na disku. Nemění stav aplikace.
     * @throws std::bad_alloc Při nedostatku paměti. */
    static bool samePath(const std::string &a,const std::string &b);

    /** @brief Sestaví krátký popisek historie včetně rozlišení shodných jmen.
     * @param index Pořadí od nejnovější cesty, číslováno od nuly.
     * @return Vlastní jméno s nejkratším rozlišujícím koncem nadřazené cesty.
     * Mimo historii vrátí prázdný text. Nečte disk ani nemění pořadí.
     * @pre Historie obsahuje platné absolutní cesty v UTF-8. */
    std::string recentLabel(size_t index) const;

    /**
     * @brief Vloží cestu na začátek historie a odstraní opakované výskyty podle samePath().
     * @param path Cesta otevřeného nebo uloženého dokumentu, může být relativní.
     * @post Neplatná cesta se ignoruje. Funkce soubor neotvírá.
     * @throws std::bad_alloc Nedostatek paměti.
     */
    void remember(const std::string &path);

    /**
     * @brief Nahradí po úspěšném otevření původní cestu v historii novou.
     * @param path Cesta otevřeného dokumentu, může být relativní.
     * @param previous Původní položka při dohledání přesunutého dokumentu, jinak prázdná.
     * @pre Výhradní přístup k historii, obě cesty jsou vypůjčené jen na dobu volání.
     * @post Neplatná cesta se ignoruje včetně náhrady. Funkce soubor neotvírá.
     * Starou cestu podle samePath() odstraní před omezením počtu položek, aby nevypadl jiný soubor.
     * @throws std::bad_alloc Nedostatek paměti.
     */
    void rememberLocated(const std::string &path,const std::string &previous);

    /** @brief Výsledek načtení profilu. */
    enum class Load {
        Ready, /**< Načteno nebo soubor neexistuje. */
        Damaged, /**< Soubor jde přečíst, ale není v něm jediný známý klíč, nebo přesahuje 1 MiB. */
        Failed /**< Soubor nejde otevřít ani přečíst nebo to není běžný soubor. */
    };

    /**
     * @brief Načte profil bez návštěvy cest uvedených v souboru.
     * @details Každý řádek má tvar klíč=hodnota bez mezer kolem rovnítka, seznamy klíč opakují. Řádek bez rovnítka
     * a neznámý klíč se přeskočí, chybná hodnota ponechá výchozí a chybná nebo opakovaná položka seznamu se vynechá.
     * Při vypnutém persist se historie ze souboru zahodí.
     * @param path Umístění souboru nastavení v UTF-8.
     * @return Load::Ready po nahrazení všech hodnot, u chybějícího souboru beze změny. Jinak se hodnoty nemění.
     */
    Load load(const std::string &path);

    /** @brief Načte profil stejně jako load(). @param path Umístění souboru v UTF-8.
     * @return True při úspěchu nebo chybějícím souboru, jinak false bez změny hodnot. */
    bool read(const std::string &path) { return load(path)==Load::Ready; }

    /**
     * @brief Zapíše nastavení přes dočasnou kopii ve stejné složce.
     * @param path Umístění souboru ve složce aplikace, existující nastavení se nahradí.
     * @return true po úspěšném zápisu, false při chybě souborového systému nebo dat.
     * @pre Platné hodnoty, výhradní přístup k instanci.
     * @post Neplatná cesta v historii se vynechá, neplatná záložka, rozměr nebo úroveň linky zápis odmítne.
     * Zařízení linky, které nejde uložit (viz audio::encode()), se zapíše jako nenastavené.
     */
    bool write(const std::string &path) const;
};

/** @brief Sloučení předvoleb jedné instance s ostatními procesy.
 * Vlastní poslední místní stav. Instanci i její předvolby obsluhuje hlavní vlákno.
 * Přístup k souboru mezi procesy chrání zámek vedle desktop.conf. */
struct PreferenceSync {
    Preferences base; /**< Stav po načtení nebo poslední úspěšné výměně. */
    bool damaged=false; /**< Poškozený soubor byl právě odložen jako .bad (dřívější jsou .bad.2 až .bad.10).
                            Příznak maže volající po oznámení. */
    /** @brief Načte profil při spuštění a nastaví base.
     * @param path Cesta UTF-8 k souboru, prázdná znamená běh bez ukládání.
     * @param live Předvolby s výchozími hodnotami, převezmou obsah souboru.
     * @return True, když lze soubor dál používat. Nečitelný soubor se nemění a nemá se přepisovat.
     * @post Poškozený soubor se pod zámkem přejmenuje na .bad, dříve odložené se posunou na .bad.2 až .bad.10,
     * live zůstane výchozí a damaged je true. */
    bool start(const std::string &path,Preferences &live);
    bool layoutReset=false; /**< Po potvrzeném resetu tato instance až do ukončení nepřepisuje rozložení na disku. */
    /** @brief Synchronizuje změněné volby, přitom nepřesouvá živá okna.
     * @param path Neprázdná cesta UTF-8 k souboru, stejná po celou dobu práce.
     * @param live Místní stav aktualizovaný pouze při úspěchu.
     * @param save Vynutit zápis při potvrzení nebo ukončení a krátce počkat na zámek.
     * @param reset Při výslovném uložení obnoví výchozí rozložení na disku. Živá okna nemění.
     * @return True po výměně. Při kolizi, chybě čtení nebo zápisu vrací false
     * a ponechá oba stavy beze změny. Chybějící soubor při pouhém čtení nevytváří.
     * Poškozený soubor odloží jako .bad (dřívější posune), nastaví damaged a zapíše místní stav, jen když je co zapsat.
     * @pre base odpovídá původním hodnotám live. Uživatel právě neupravuje dialog.
     * @post U stejných položek má přednost poslední místní změna. Ostatní se převezmou.
     * Položky zvukové linky se slučují každá zvlášť, zařízení jako jeden celek.
     * Vynechání dříve známé pozice odstraní tento záznam při nejbližším zápisu.
     * Šířky inspektoru se slučují zvlášť pro každý panel a displej. Obnovení je zruší.
     * Záložky se slučují podle uložených cest. Souběžné různé názvy nové cesty
     * se zachovají. Nad 128 záložek se odmítne celá výměna vyžadující zápis.
     * Vedle souboru může zůstat prázdný soubor .lock, vlastnictví zámku drží jádro. */
    bool exchange(const std::string &path,Preferences &live,bool save,bool reset=false);
    /** @brief Zapíše potvrzené změny záložek bez výměny jazyka či historie otevřeného dialogu.
     * @param path Vypůjčená cesta k profilu v UTF-8.
     * @param live Místní stav prohlížeče, zůstává beze změny.
     * @pre Hlavní vlákno mimo úpravu názvu, stejné podmínky jako exchange().
     * @return True po zápisu nebo při shodě, false při chybě či obsazeném zámku.
     * @post Při úspěchu si base pamatuje místní podobu záložek. Souběžné změny
     * jiných procesů převezme až úplná výměna po zavření prohlížeče. */
    bool flushBookmarks(const std::string &path,const Preferences &live);
};

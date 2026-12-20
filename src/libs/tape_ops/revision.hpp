/**
 * @file revision.hpp
 * @brief Transakční úpravy pásky a historie rozdílů mezi revizemi.
 */
#pragma once
#include "tape_ops.hpp"
#include <deque>
#include <map>
#include <memory>
#include <optional>

namespace tape {

/** @brief Vlastněný index, zdroj jeho rozsahů musí žít alespoň stejně dlouho. */
using Index = std::unique_ptr<TapeDocument, decltype(&tape_document_free)>;

/**
 * @brief Zkontroluje samostatnost skupin, smyček a relativních cílů jedné pásky.
 * @param data Vlastní snímek TMZ nebo TZX bez souběžných čtenářů.
 * @param format Očekávaný formát kontejneru.
 * @return Počet fyzických bloků. Platná data zůstanou bitově shodná.
 * @throws std::runtime_error Při vadě struktury nebo odkazu mimo snímek.
 * @throws std::bad_alloc Nedostatek paměti.
 */
unsigned validatePart(Bytes &data,TapeFormat format);

/** @brief Umístění dat 11h, 14h, 15h nebo 35h bez domněnek o příznaku a XOR.
 * @invariant Nenulová délka označuje přesně ohraničená data se 1 až 8 platnými
 * horními bity posledního bajtu. Neobsahuje odkaz na zdroj. */
struct BitPayload {
    unsigned offset=0; /**< Absolutní index prvního bajtu dat v souboru. */
    unsigned size=0; /**< Počet bajtů včetně případného neúplného posledního. */
    unsigned used=0; /**< Počet platných bitů v posledním bajtu, u 35h vždy osm. */

    /** @brief Ověří zachování nehraných spodních bitů koncového bajtu.
     * @param pos Relativní index od začátku dat.
     * @param before Původní bajt.
     * @param after Navrhovaný bajt.
     * @return True pro platný index a hodnoty do 255 se shodnou výplní. Bez vedlejších účinků. */
    bool accepts(unsigned pos,unsigned before,unsigned after) const noexcept {
        return pos<size && used>=1 && used<=8 && before<256 && after<256 &&
               (pos+1!=size || !((before^after)&((1u<<(8-used))-1)));
    }
};

/** @brief Ověří hlavičku a 24bitovou délku bitových dat nebo 32bitovou délku 35h v TMZ či TZX.
 * U 35h vyloučí ID, identifikátor i délku. TZX před verzí 1.01 se pro 35h nepovolí.
 * @param doc Platný index odpovídající bytes.
 * @param bytes Vypůjčený neměnný obsah kontejneru.
 * @param row Fyzický index od nuly.
 * @pre Žádný souběžný zápis. Zdroj odpovídá mezím TapeDocument.
 * @return Ověřený rozsah, při vadě, prázdném těle či jiném typu nulová délka. Bez vedlejších účinků. */
BitPayload bitPayload(const TapeDocument &doc,const Bytes &bytes,unsigned row) noexcept;

/** @brief Důvod, proč bajt pásky nejde měnit jednotlivě. */
enum class ByteLock {
    None, /**< Bajt je součástí dat programu nebo bloku a měnit jde. */
    Structure, /**< Hlavička kontejneru nebo délka mimo rozsah záznamů. */
    Header, /**< Hlavička programu, příznak či parametry bloku. */
    Checksum, /**< XOR záznamu ZX, po změně dat se přepočítá. */
    WrongChecksum, /**< XOR bloku 10h, který nesouhlasí už teď. Při změně dat zůstane. */
    Block /**< Neúplný záznam nebo druh, jehož data se po bajtech nemění. */
};

/** @brief Jeden záznam pásky rozdělený na data k úpravě a zamčený zbytek.
 * @invariant Rozsah dat leží uvnitř záznamu. Nulová délka size znamená, že záznam měnit nejde.
 * Platí jen pro revizi, ze které vznikl. */
struct EntryBytes {
    unsigned row=0; /**< Fyzický index záznamu. */
    size_t begin=0; /**< První bajt záznamu v souboru. */
    size_t end=0; /**< Konec záznamu, sám do něj nepatří. */
    size_t offset=0; /**< První měnitelný bajt. */
    size_t size=0; /**< Počet měnitelných bajtů. */
    uint8_t fixed=0; /**< Bity posledního bajtu, které se nehrají a musí zůstat. */
    size_t checksum=0; /**< Poloha XOR záznamu ZX, nula u záznamu bez něj. */
    bool recalculate=false; /**< XOR se po změně dat přepočítá. */
    uint8_t expected=0; /**< XOR vypočtený ze současných dat, platí s checksum. */

    /** @brief Zjistí, zda je bajt uvnitř záznamu.
     * @param at Absolutní poloha v souboru.
     * @return True pro polohu od begin do end. */
    bool holds(size_t at) const noexcept { return at>=begin && at<end; }

    /** @brief Určí důvod zámku.
     * @param at Absolutní poloha v souboru.
     * @return None pro měnitelný bajt, jinak důvod. Bez vedlejších účinků. */
    ByteLock lock(size_t at) const noexcept;

    /** @brief Ověří, že nová hodnota nemění nehrané bity konce dat.
     * @param at Poloha, pro kterou lock() vrací None.
     * @param before Současný bajt.
     * @param after Navržený bajt.
     * @return True, když jde hodnotu zapsat. */
    bool accepts(size_t at,uint8_t before,uint8_t after) const noexcept {
        return at+1!=offset+size || !((before^after)&fixed);
    }
};

/** @brief Najde záznam, do kterého bajt patří, a určí jeho měnitelná data.
 * @details Měnit jde tělo úplného programu MZ, data záznamu ZX mezi příznakem a XOR a data bloků 11h, 14h, 15h a 35h.
 * XOR se přepočítá u TAP vždy a u 10h jen tehdy, když souhlasí už před změnou. Blok 10h s jiným součtem
 * může být záměr, opravu nabízí panel Edit.
 * @param doc Platný index odpovídající bytes.
 * @param bytes Vypůjčený obsah souboru, nemění se.
 * @param at Absolutní poloha v souboru.
 * @return Rozdělený záznam, bez hodnoty pro bajt mimo záznamy.
 * @throws std::bad_alloc Při nedostatku paměti.
 * @note U záznamu ZX projde všechna jeho data kvůli XOR. */
std::optional<EntryBytes> entryBytes(const TapeDocument &doc,const Bytes &bytes,size_t at);

/** @brief Vysvětlí zámek uživateli.
 * @param lock Důvod z EntryBytes::lock().
 * @return Přeložená věta, pro None prázdný text. Ukazatel patří katalogu. */
const char *byteLockText(ByteLock lock);

/**
 * @brief Interpretace standardního bloku jako záznamu ZX bez změny zdroje.
 * @invariant size je délka dat mezi příznakem a XOR. Pokud není valid, ostatní pole se nepoužijí.
 */
struct ZxRecord {
    bool valid=false; /**< Blok je úplný. */
    bool header=false; /**< Rozpoznaná hlavička ZX. */
    unsigned offset=0; /**< Absolutní pozice užitečných dat. */
    unsigned size=0; /**< Délka užitečných dat v bajtech. */
    unsigned flag=0; /**< Příznak bloku. */
    unsigned stored=0; /**< Uložený kontrolní bajt. */
    unsigned expected=0; /**< Vypočtený kontrolní bajt. */
    unsigned type=0; /**< Typ položky hlavičky. */
    unsigned length=0; /**< Délka navazujících dat. */
    unsigned first=0; /**< První parametr hlavičky. */
    unsigned second=0; /**< Druhý parametr hlavičky. */
    std::string name; /**< Vlastní desetiznaková podoba názvu, netisknutelné znaky jako tečky. */
};

/**
 * @brief Vyhodnotí ZX TAP nebo blok 10h jako příznak, data a XOR.
 * @param doc Index nad nezměněnými bajty.
 * @param bytes Vypůjčená data včetně kontejneru.
 * @param i Fyzický index od nuly.
 * @return Samostatná pole. Při chybě nebo neznámém formátu je valid nepravdivé.
 * @throws std::bad_alloc Nedostatek paměti. Interpretace 10h je hypotéza, nikoli detekce platformy.
 */
ZxRecord zxRecord(const TapeDocument &doc,const Bytes &bytes,unsigned i);

/**
 * @brief Zabalí binární tělo do jednoho záznamu ZX nebo dvojice CODE a dat.
 * @param format TAPE_TAP pro délky TAP, TAPE_TMZ nebo TAPE_TZX pro bloky 10h bez signatury.
 * @param data Vypůjčené tělo bez příznaku a kontrolního součtu, 1 až 65533 bajtů.
 * @param flag Příznak dat 0 až 255, s hlavičkou CODE musí být FFh.
 * @param pause Pauza za každým blokem 10h v ms, 0 až 65535. TAP ji neukládá.
 * @param name Prázdný řetězec vynechá hlavičku, jinak 1 až 10 tisknutelných znaků ASCII.
 * @param address Počátek CODE, celý obsah se musí vejít do 16bitového prostoru. Bez hlavičky se ignoruje.
 * @return Vlastní kopie včetně XOR každého záznamu. Při neplatném zadání prázdný vektor.
 * @throws std::bad_alloc Při nedostatku paměti. Vstupy zůstanou beze změny.
 */
Bytes zxData(TapeFormat format,const Bytes &data,unsigned flag,unsigned pause,
             const std::string &name,unsigned address);

/**
 * @brief Vrátí název rozpoznané hlavičky ZX bez koncových výplňových mezer.
 * @param doc Index nad nezměněnými bajty.
 * @param bytes Vypůjčená data včetně kontejneru.
 * @param i Fyzický index od nuly.
 * @return Vlastní text nebo prázdný řetězec u jiných dat. Nepřepočítává XOR velkých bloků.
 * @throws std::bad_alloc Nedostatek paměti.
 */
std::string zxName(const TapeDocument &doc,const Bytes &bytes,unsigned i);

/** @brief Požadovaná změna fyzického pořadí položek. */
enum class Action {
    Up, /**< Přesun položky nebo celé skupiny či smyčky před předchozí celek. */
    Down, /**< Přesun položky nebo celé skupiny či smyčky za následující celek. */
    Remove, /**< Odstranění vybrané položky. */
    Duplicate, /**< Vložení kopie za výběr. */
    Insert, /**< Vložení dalších položek za výběr. */
    Append, /**< Připojení dalších položek na konec. */
    Checksum, /**< Přepočet pouze posledního bajtu vybraného ZX TAP nebo 10h. */
    Prepend, /**< Vložení položek před první záznam, bez hlavičky kontejneru. */
    Replace, /**< Náhrada jedné položky jednou novou. */
    Reorder, /**< Přesun vybraných řádků v původním pořadí, pouze přes moveRows(). */
    Wrap, /**< Dvě nové značky kolem původního rozsahu, pouze přes wrap(). */
    Unwrap, /**< Odstranění obou značek vybrané skupiny či smyčky bez odstranění obsahu. */
    InsertBranch, /**< Vložení 23h nebo 28h před původní výběr, pouze přes insertBranch(). */
    RemoveBranch, /**< Výslovné odebrání jednoho skoku nebo nabídky s kontrolou příchozích odkazů. */
    InsertClock /**< Vložení jediného 43h před výběr v TMZ nebo na prázdnou pásku. */
};

/** @brief Jeden cíl připravovaného skoku nebo volby před přečíslováním.
 * @invariant index je fyzická pozice od nuly v původním dokumentu.
 * Popisek vlastní tato položka. Jediná položka bez popisku označuje skok. */
struct BranchTarget {
    unsigned index=0; /**< Cílový blok před vložením. */
    std::string label; /**< U nabídky 1 až 255 tisknutelných znaků ASCII. */
};

/**
 * @brief Neměnný popis původního obrazu sdílený napříč dokumenty.
 * @invariant Otisk je SHA-256 původní posloupnosti v malých hexadecimálních číslicích.
 * Životnost zajišťuje poslední odkaz ze záznamu, schránky nebo historie.
 * Cesta je informativní, totožnost dat se ověřuje podle obsahu.
 */
struct Source {
    std::string path; /**< Původní cesta UTF-8. Nezapisuje se do katalogu. */
    std::string digest; /**< Otisk úplného zdroje, slouží jako jeho identita. */
    uint64_t length; /**< Počet bajtů při otevření obrazu. */
};

/**
 * @brief Odkaz na původní bajty záznamu, které se od nynějších mohou lišit.
 * @invariant Bez zdroje znamená neznámý původ. Jinak je rozsah neprázdný
 * a nepřekračuje délku zdroje. Nikdy nedrží ukazatel do přemístitelné revize.
 */
struct Slice {
    std::shared_ptr<const Source> source; /**< Sdílený popis nezávislý na okně původu. */
    uint64_t offset=0; /**< První zdrojový bajt od nuly. */
    uint64_t size=0; /**< Celá původní položka včetně vlastní hlavičky. */

    /** @brief Ověří meze bez sčítání pozice a délky.
     * @return True pro neprázdný rozsah uvnitř známého zdroje. Nic nemění. */
    bool valid() const noexcept {
        return source && size && offset<source->length && size<=source->length-offset;
    }

    /**
     * @brief Zpřístupní původní záznam po ověření úplného zdroje.
     * @param data Vypůjčený obraz nejvýše 128 MiB, během volání neměnný.
     * @return Vlastní kopie rozsahu. Při chybné délce, otisku nebo rozsahu prázdné pole.
     * @post Nemění obraz ani rozsah a neotevírá soubor podle uložené cesty.
     * @throws std::bad_alloc Při nedostatku paměti.
     */
    Bytes read(const Bytes &data) const;
};

/**
 * @brief Stav dokumentu používaný z jednoho vlákna.
 * @invariant Po prvním načtení index odkazuje do bytes, změny provádí pouze
 * edit a travel. Při prázdném obsahu je selected nula. Revize se neopakují
 * ani při vytvoření nové větve historie. Pracující čtenář vylučuje zápis.
 */
struct Revision {
    Bytes bytes; /**< Vlastněný aktuální obsah. */
    Index doc{nullptr,tape_document_free}; /**< Index nad aktuálním obsahem. */
    unsigned selected = 0; /**< Fyzická položka počítaná od nuly. */
    uint64_t version = 1; /**< Aktuální revize. */
    uint64_t saved = 1; /**< Naposledy uložená revize, nula pro dosud neuloženou. */
    std::string problem; /**< Vysvětlení poslední neúspěšné změny. */

    /**
     * @brief Vrátí stabilní identitu položky v tomto dokumentu bez alokace.
     * @param row Fyzický index v aktuální revizi od nuly.
     * @return Nenulové ID nebo nula mimo index a před načtením.
     * @pre Po dobu volání se revize nesmí měnit.
     * @post Beze změny stavu. Přesun i úprava na místě zachovají ID, nová kopie
     * dostane vlastní ID. Historie používá původní ID i po návratu odstraněné položky.
     */
    uint64_t entryId(unsigned row) const noexcept {
        if (!doc || row>=doc->count) return 0;
        return ids.empty() ? uint64_t(row)+1 : ids[row].id;
    }

    /**
     * @brief Připojí jednou popis při načtení indexu.
     * @param path Původní cesta, zkopíruje se.
     * @param digest SHA-256 spočtený čtečkou pro aktuální bytes.
     * @pre Platný neměnný index před první úpravou, výhradní přístup.
     * @return True po připojení. Při chybě formátu otisku, již připojeném původu nebo založené historii false beze změny.
     * @throws std::bad_alloc Při nedostatku paměti.
     */
    bool bindSource(const std::string &path,const std::string &digest);

    /**
     * @brief Připojí původ fyzických řádků v nově sestavené pásce bez změny jejich ID.
     * @param sources Zapůjčený seznam v pořadí indexu. Prázdný rozsah bez zdroje označuje
     * ručně vytvořený záznam. Platné rozsahy mohou sdílet stejný zdroj.
     * @pre Výhradní přístup před první úpravou indexované neprázdné pásky.
     * @return True po převzetí sdílených odkazů. Při vadném rozsahu, jiném počtu položek,
     * připojeném původu nebo založené historii false beze změny.
     * @throws std::bad_alloc Při nedostatku paměti zůstane revize beze změny.
     */
    bool bindOrigins(const std::vector<Slice> &sources);

    /**
     * @brief Zjistí původ záznamu před úpravami včetně přenosu mezi páskami.
     * @param row Fyzický index od nuly.
     * @return Samostatný odkaz nebo prázdný rozsah mimo index a pro neznámý původ.
     * @pre Po dobu volání se revize nesmí měnit. Bez vedlejších účinků.
     */
    Slice origin(unsigned row) const noexcept;

    /** @brief Vrátí bez vedlejších účinků dostupnost kroku zpět.
     * @return True, pokud lze poslední změnu vrátit. */
    bool undoable() const { return cursor != 0; }
    /** @brief Vrátí bez vedlejších účinků dostupnost kroku vpřed.
     * @return True, pokud lze vrácenou změnu zopakovat. */
    bool redoable() const { return cursor < changes.size(); }
    /** @brief Vrátí bez vedlejších účinků příznak neuložené revize.
     * @return True při odlišné revizi od posledního uložení. */
    bool dirty() const { return version != saved; }

    /**
     * @brief Zjistí počet řádků od vybraného začátku skupiny či smyčky po její konec.
     * @return Rozsah včetně značek, nula při jiném výběru nebo chybějícím konci.
     * @pre Při čtení se dokument nemění.
     * @post Nemění výběr. Pouze pro náhled, úplné vnoření a cíle ověří edit().
     */
    unsigned moveSpan() const;

    /**
     * @brief Ověří, přepočte relativní odkazy a atomicky aplikuje změnu.
     * @param action Požadovaná operace nad selected. Pro Up a Down na 21h a 24h
     * se přesune celý uzavřený úsek. Nesmí překročit nadřazený rozsah ani změnit časovou základnu.
     * @param payload Celé položky stejného formátu bez souborové signatury,
     * vyžadované pro Insert, Prepend, Append a Replace. Pro InsertClock přesně jeden
     * základní 43h s nenulovým taktem, po kontrole dopadu v GUI. U ostatních prázdné.
     * @param sources Volitelné původní rozsahy v pořadí vkládaných položek.
     * Při náhradě na místě zůstává původ dosavadního záznamu.
     * U 21h lze nahradit jen tisknutelný název ASCII jiným o 1 až 255 znacích,
     * u 24h jen počet průchodů v rozsahu 1 až 65535. Párování musí zůstat platné.
     * @pre Platný index a výběr, žádný souběžný přístup k dokumentu.
     * @return true při změně, jinak false a příčina v problem.
     * @post Po úspěchu zaniká starý index a větev Redo, při chybě zůstanou.
     * @details U Unwrap musí výběr ukazovat na úvodní značku. Odkaz na odstraňovanou
     * značku změnu zablokuje. Obě značky se uloží do historie jediným krokem.
     */
    bool edit(Action action,const Bytes &payload={},const std::vector<Slice> &sources={});

    /**
     * @brief Uzavře vybraný blok a jeho následníky do skupiny nebo smyčky jedním krokem historie.
     * @param last Poslední fyzický index včetně, od selected po count minus jedna.
     * @param opening Vypůjčená úplná značka 21h s neprázdným tisknutelným názvem ASCII nebo
     * 24h s nenulovým počtem opakování. Odpovídající koncovou značku vytvoří funkce.
     * @pre Výhradní přístup k revizi s platným indexem TMZ nebo TZX.
     * @return True po vložení a výběru začátku. False při chybě struktury, odkazů, překročení
     * mezí či selhání alokace. Při chybě se změní pouze problem.
     * @post Původní bloky si zachovají ID, původ i cíle skoků. Ověří se statický tok celé pásky.
     */
    bool wrap(unsigned last,const Bytes &opening);

    /**
     * @brief Vloží 23h nebo 28h před výběr, zachová cíle původních odkazů a vybere vložený blok.
     * @param targets Jeden nepojmenovaný skok nebo 1 až 255 pojmenovaných větví nabídky.
     * Indexy se vztahují k původnímu stavu. Vypůjčený seznam se nemění.
     * @pre Platný index TZX nebo TMZ, žádné souběžné změny revize.
     * @return True po vložení, false při neplatné struktuře, vzdálenosti, názvu nebo nedostatku paměti.
     * @post Jediný krok historie. Při chybě se změní pouze problem.
     * @details Ověří dosah všech odkazů a zákaz větvení přes hranici smyčky.
     * Nekontroluje konečnost každé možné trasy přehrávání.
     */
    bool insertBranch(const std::vector<BranchTarget> &targets);

    /**
     * @brief Vrátí vlastní kopii voleb vybraného 28h s fyzickými indexy cílů od nuly.
     * @pre Žádný souběžný zápis do revize.
     * @return Prázdný vektor při jiném bloku, neplatné nabídce, cíli mimo pásku nebo
     * pokud některý název nelze beze ztráty upravit jako neprázdný tisknutelný text ASCII.
     * @post Nemění revizi ani problem.
     * @throws std::bad_alloc Při nedostatku paměti.
     */
    std::vector<BranchTarget> menuTargets() const;

    /**
     * @brief Nahradí všechny volby označeného 28h se zachováním ID, původu a ostatních bloků.
     * @param targets Vypůjčených 1 až 255 cílů s neprázdnými názvy ASCII, indexy se neposouvají.
     * @pre Výhradní přístup k revizi. Původní nabídka musí být čitelná přes menuTargets().
     * @return True po zápisu jednoho kroku historie. False při chybě struktury, odkazu,
     * názvu, překročení limitu, shodném obsahu nebo nedostatku paměti.
     * @post Při chybě se změní pouze problem. Úspěch ověří statické odkazy celé pásky.
     */
    bool replaceMenu(const std::vector<BranchTarget> &targets);

    /** @brief Vloží záznamy na konkrétní hranici bez pomocné změny výběru.
     * @param boundary Počet původních řádků před vkládanými daty, včetně nuly a konce.
     * @param payload Vypůjčené úplné položky ve formátu cíle bez signatury souboru.
     * @param sources Volitelné původní rozsahy ve stejném pořadí, kopírují se do revize.
     * @pre Živý dokument s indexem, výhradní přístup do návratu.
     * @return True po vložení. Při chybě false a popis v problem bez zásahu do dat či výběru.
     * @post Po úspěchu je vybrána první vložená položka, Undo obnoví i původní kurzor. */
    bool insertAt(unsigned boundary,const Bytes &payload,const std::vector<Slice> &sources={});

    /** @brief Přesune fyzické řádky v rámci jedné pásky jako jedinou změnu.
     * @param rows Vypůjčený neprázdný výběr bez duplicit. Pořadí určuje původní páska.
     * @param boundary Původní číslo řádku, před který vložit výběr. Počet řádků znamená konec.
     * @pre Platný index a výběr, výhradní přístup do návratu.
     * @return True po změně. Při chybě nebo nezměněných datech false s popisem v problem.
     * @post Úspěch vybírá první přesunutou položku, zachová původ a ID, přepočte odkazy.
     * Chyba ponechá původní data, index, výběr a historii. Řídicí značky lze přesouvat
     * jen uvnitř plně vybrané skupiny nebo smyčky. */
    bool moveRows(const std::vector<unsigned> &rows,unsigned boundary);

    /** @brief Odebere označené záznamy jako jedinou vratnou úpravu.
     * @param rows Neprázdný vypůjčený seznam různých fyzických indexů v libovolném pořadí.
     * @pre Platný index dokumentu a výhradní přístup do návratu.
     * @return True po potvrzení. False ponechá původní revizi a uloží důvod do problem.
     * @post Vybere první zbývající položku za první mezerou, případně poslední nebo nulu.
     * Kontroluje cíle odkazů, úplnost skupin, časování i minimální velikost kontejneru. */
    bool removeRows(const std::vector<unsigned> &rows);

    /** @brief Ověří, že removeRows() se stejným výběrem uspěje, a nic nezmění.
     * @param rows Neprázdný vypůjčený seznam různých fyzických indexů v libovolném pořadí.
     * @pre Platný index dokumentu a výhradní přístup do návratu.
     * @return True, když jde výběr odebrat. Jinak false a důvod v problem.
     * @details Sestaví celý výsledek jako při odebrání, removeRows() pak může odmítnout už jen limit historie
     * nebo nedostatek paměti. */
    bool removable(const std::vector<unsigned> &rows);

    /** @brief Zjistí, proč nejde změnit jméno vybraného programu.
     * @return Přeložený důvod, nebo prázdný řetězec, když rename() smí jméno změnit.
     * @pre Žádný souběžný zápis do revize. Nic nemění.
     * @details Blok 46h odmítne, pokud má část s vlastními daty (zavaděč s druhou kopií jména) nebo uložené bajty
     * kontrolního součtu hlavičky. Změna jména v hlavičce by s nimi nesouhlasila.
     * @throws std::bad_alloc Při nedostatku paměti. */
    std::string renameBlocker() const;

    /** @brief Změní 17 bajtů jména v hlavičce vybraného programu, u MZF i bloků 40h, 41h a 46h.
     * @param field Celé pole včetně ukončení z nameField().
     * @pre Platný index dokumentu a výhradní přístup do návratu.
     * @return True po zápisu jednoho kroku historie. Při chybě nebo shodném jménu false a důvod v problem,
     * bajty ani historie se nemění.
     * @post Délka, pořadí, ID a původ záznamů zůstanou. */
    bool rename(const Bytes &field);

    /**
     * @brief Změní jediný bajt těla MZ, dat ZX nebo dat 11h, 14h, 15h či 35h bez změny délky.
     * @param offset Pozice od nuly za hlavičkou MZ, za příznakem ZX nebo od začátku bitových či vlastních dat.
     * @param value Nová hodnota 0 až 255, musí se lišit od původní.
     * @param updateXor Přepočítat i poslední bajt ZX. U TAP povinné, u MZ, bitových dat a 35h zakázané.
     * @pre Index odpovídá bytes, žádný souběžný přístup.
     * @return Při úspěchu true, při chybě false a popis v problem.
     * @post Po úspěchu je přepočten index a vytvořen jediný krok historie.
     * Chyba nemění bajty ani historii. Cizí chybné XOR v TAP i nevyužité spodní bity dat zůstanou nedotčeny.
     */
    bool patchByte(unsigned offset,unsigned value,bool updateXor);

    /** @brief Zapíše více bajtů jako jediný krok historie, i když patří různým záznamům.
     * @param values Absolutní polohy a nové hodnoty. Shodná hodnota nevadí, aspoň jedna se musí lišit.
     * @pre Index odpovídá bytes, žádný souběžný přístup.
     * @return True po zápisu. Při chybě false a důvod v problem, bajty ani historie se nemění.
     * @post XOR dotčených záznamů ZX se přepočítá podle entryBytes(). Délky, pořadí, výběr, ID i původ záznamů zůstanou. */
    bool patchBytes(const std::map<size_t,uint8_t> &values);


    /**
     * @brief Změní jediný relativní cíl ve vybraném bloku Jump, Call nebo Select.
     * @param number Pro Jump nula, jinak pořadí volání nebo volby od jedné.
     * @param destination Fyzický cílový index od nuly.
     * @pre Platný index a výběr, žádný souběžný přístup.
     * @return true při uložení do historie, jinak false a příčina v problem.
     * @post Ostatní odkazy i texty zůstanou beze změny. Nejde o volbu větve při hraní.
     */
    bool retarget(unsigned number,unsigned destination);

    /**
     * @brief Přehraje rozdíl z historie včetně výběru a indexu.
     * @param forward true pro krok vpřed, false pro krok zpět.
     * @pre Platný dokument bez souběžných čtenářů.
     * @return true při změně, jinak false a příčina v problem.
     * @post Jen při úspěchu zaniká starý index.
     */
    bool travel(bool forward);

private:
    /** @brief Sestaví a ověří nový obraz s vloženou řídicí konstrukcí.
     * @param last Poslední původní blok uvnitř páru, u samostatného odkazu rovný selected.
     * @param opening Vypůjčená úplná značka nebo nový blok větvení se spočítanými posuny.
     * @param closing Koncová značka páru, nula u samostatného bloku.
     * @pre Platný výběr a index, správné typy značek. Volá pouze wrap nebo insertBranch.
     * @post Přepočítá původní odkazy, ověří obraz a přidá jeden krok historie.
     * @throws std::runtime_error Neplatná struktura nebo překročení limitu.
     * @throws std::bad_alloc Nedostatek paměti. Při výjimce se dokument nemění. */
    void insertControl(unsigned last,const Bytes &opening,uint8_t closing);
    /** @brief Společné provedení editace nebo přesunu před potvrzením revize.
     * @param action Požadovaná operace.
     * @param payload Nová data předaná přes edit(), jinak prázdná.
     * @param sources Původ vkládaných položek nebo prázdný seznam.
     * @param rows Výběr pro Reorder nebo hromadné Remove, jinak prázdný.
     * @param boundary Hranice v původním indexu pro Reorder a Insert, jinak ignorovaná.
     * @param dry Jen ověřit, výsledek zahodit a revizi nechat beze změny.
     * @pre Platný index, vypůjčené vstupy po dobu volání, výhradní přístup.
     * @return True při potvrzení nebo úspěšném ověření, false při zachování původní revize a nastavení problem. */
    bool transact(Action action,const Bytes &payload,const std::vector<Slice> &sources,
                  const std::vector<unsigned> &rows,unsigned boundary,bool dry=false);

    /**
     * @brief Zařadí ověřený snímek do historie, omezí její velikost a předá jej revizi.
     * @param next Vlastní upravené bajty.
     * @param index Index ukazující do next.
     * @param row Pozice výběru v nové revizi.
     * @param sources Vypůjčené rozsahy pro skupinu nových identit nebo prázdné pole.
     * @param span Počet přesouvaných identit včetně značek pro Up a Down, jinak jedna.
     * @param moved Původní pozice pro Reorder nebo Remove vzestupně, jinak prázdné pole. Přebírá historie.
     * @param action Druh operace určující změnu identit. Výchozí úprava pořadí nemění.
     * @pre Výhradní přístup a předem ověřená změna.
     * @post Původní index zanikne a revize dostane nové číslo.
     * @throws std::bad_alloc Nedostatek paměti před přepnutím revize.
     */
    void commitChange(Bytes next,Index index,unsigned row,Action action=Action::Replace,
                      const std::vector<Slice> &sources={},unsigned span=1,std::vector<unsigned> moved={});

    /** @brief Dvojice, která při změně pořadí vždy cestuje společně. */
    struct Identity {
        uint64_t id; /**< Nenulové ID v rámci otevřeného dokumentu. */
        Slice origin; /**< Původ nebo prázdný rozsah pro nově vytvořená data. */
    };

    /** @brief Souvislý změněný rozsah, vlastní obě varianty bez shodných okrajů. */
    struct Change {
        size_t offset; /**< Společný začátek obou variant. */
        Bytes before; /**< Původní data. */
        Bytes after; /**< Výsledná data. */
        unsigned oldRow; /**< Výběr před operací. */
        unsigned newRow; /**< Výběr po operaci. */
        uint64_t from; /**< Výchozí revize. */
        uint64_t to; /**< Výsledná revize. */
        Action action; /**< Změna pořadí, vložení, odebrání nebo úprava na místě. */
        uint64_t firstId; /**< První ID vložené skupiny. */
        unsigned amount; /**< Počet nových identit při vložení. */
        unsigned span; /**< Délka přesouvaného úseku nebo počet obalených původních řádků u Wrap. */
        std::vector<Slice> origins; /**< Rozsahy přidané skupiny, prázdné při neznámém původu. */

        std::vector<unsigned> moved; /**< Původní indexy pro Reorder či Remove ve vzestupném pořadí. */
        std::vector<Identity> removed; /**< Při Remove odebrané identity ve stejném pořadí jako moved. */

        /** @brief Spočítá náklady historie bez sdílených popisů zdrojů.
         * @return Počet bajtů datových rozdílů a rozsahů. Nemění stav. */
        size_t memory() const noexcept { return before.size()+after.size()+origins.size()*sizeof(Slice)+moved.size()*sizeof(unsigned)+removed.size()*sizeof(Identity); }
    };
    /**
     * @brief Připraví nové pořadí identit bez zásahu do aktuální revize.
     * @param change Ověřená změna odpovídající výchozímu indexu a směru.
     * @param forward True pro nový krok nebo Redo, false pro Undo.
     * @return Vlastní pole po provedení operace, prázdné při odstranění poslední položky.
     * @pre Platný index a výhradní přístup. Nemění dokument.
     * @throws std::bad_alloc Při nedostatku paměti.
     */
    std::vector<Identity> nextIds(const Change &change,bool forward) const;
    std::shared_ptr<const Source> initial; /**< Původ před první změnou nebo prázdný odkaz. */
    std::vector<Identity> ids; /**< Pořadí ID. Prázdné pole před první změnou znamená index plus jedna. */
    uint64_t lastId=0; /**< Horní mez přidělených ID od první úpravy. Undo ji nesnižuje. */
    std::deque<Change> changes; /**< Lineární historie, nejvýše 512 kroků a 256 MiB rozdílů. */
    size_t cursor = 0; /**< Počet aplikovaných operací. */
    size_t cost = 0; /**< Součet velikostí rozdílů v historii. */
    uint64_t serial = 1; /**< Poslední přidělená identita revize. */
};

/**
 * @brief Dvě nově sestavené strany nezávislé na původní revizi.
 * @invariant Buď jsou obě strany platné a error je prázdný, nebo jsou obě prázdné.
 */
struct Sides {
    Bytes a; /**< První úplný soubor včetně případné signatury. */
    Bytes b; /**< Druhý úplný soubor včetně případné signatury. */
    bool clock = false; /**< Na začátek B byla přenesena poslední časová základna 43h. */
    std::string error; /**< Důvod odmítnutí střihu. */
    std::vector<Slice> originsA; /**< Původ podle pořadí fyzických řádků A, sdílené popisy zdrojů. */
    std::vector<Slice> originsB; /**< Původ v pořadí B včetně přeneseného bloku 43h, pokud je clock. */
};

/**
 * @brief Rozdělí dokument před vybraným fyzickým záznamem.
 * @param r Vypůjčená revize s platným indexem, beze změny i při selhání.
 * @param cut Počet položek na straně A, nejméně jedna položka musí zbýt na B.
 * @return Samostatné strany nebo diagnostika při ztrátě odkazu, kontextu či chybě dat.
 * @pre Zdroj se během čtení nesmí měnit. Výsledek sdílí popisy zdrojů, nepotřebuje původní revizi.
 */
Sides split(const Revision &r,unsigned cut);

/**
 * @brief Navrhne hranici minimalizující delší dobu přehrávání z obou stran.
 * @param data Výhradní pracovní kopie platného obrazu do 128 MiB, nepřebírá se.
 * @param format MZT, ZX TAP nebo lineární TMZ či TZX s bloky 10h a 20h, u TMZ také 40h, 41h, 43h a 46h.
 * U kontejnerů vyžaduje na obou stranách data, samotná pauza nebo časová základna nestačí.
 * @param progress Sdílený průběh měření, z jiného vlákna lze nastavit cancel.
 * @return Počet položek A od jedné do počtu záznamů minus jedna. Při shodě první řez.
 * @pre Platný formát a inicializovaný průběh. Nepoužívá okna ani soubory.
 * @post Hranice vychází z měření 44100 Hz. Před vytvořením stran vyžaduje kontrolu split().
 * @throws std::runtime_error Neplatný vstup, nejednoznačná trasa, zrušení či chybějící hranice.
 * @throws std::bad_alloc Při nedostatku paměti.
 */
unsigned balancedCut(Bytes &data,TapeFormat format,Progress &progress);

/**
 * @brief Připraví samostatnou kopii MZF s délkou skutečně dostupných dat.
 * @param entry Vybraná položka s úplnou hlavičkou a nesouladem délky.
 * @param onlyEnd Povolit pouze přesnou shodu s koncovou adresou u typu 01h.
 * @return Kopie s přepsanými bajty 12h a 13h nebo prázdný vektor při nesplnění podmínek.
 * @pre Zdroj žije po dobu volání. Vyžaduje se výslovná volba uživatele.
 * @post Obsah těla zůstane beze změny. Nesyntetizuje chybějící bajty.
 * @throws std::bad_alloc Nedostatek paměti.
 */
Bytes measuredProgram(const TapeEntry &entry,bool onlyEnd);

/**
 * @brief Zakóduje text do pole Sharp s kontrolou každého znaku zpětným převodem.
 * @param text Vypůjčený řetězec UTF-8 bez řídicích znaků.
 * @param jp true pro japonskou znakovou sadu, jinak evropskou.
 * @param limit Kapacita bez terminátoru v bajtech, 16 pro název a 104 pro komentář.
 * @param[out] error Důvod odmítnutí včetně pozice, prázdný při úspěchu.
 * @return Samostatné bajty bez terminátoru, prázdné při chybě nebo prázdném vstupu.
 * @throws std::bad_alloc Nedostatek paměti. Funkce nikdy nemění zdroj.
 */
Bytes sharpText(const std::string &text,bool jp,unsigned limit,std::string &error);

/**
 * @brief Připraví celé pole názvu MZF, za novým 0Dh vždy zachová původní bajty.
 * @param original Vypůjčených 17 bajtů od prvního znaku, NULL pro výplň nového pole 0Dh.
 * @param encoded Až 16 kódů Sharp bez terminátoru, prázdné jméno je přípustné.
 * @param[out] risk Při změně dat za starým 0Dh nebo chybějícím terminátoru true.
 * @return Samostatné pole 17 bajtů. Při neplatném vstupu prázdný vektor a risk=false.
 * @pre Vstupy se během výpočtu nemění. Funkce je nemodifikuje.
 * @throws std::bad_alloc Při nedostatku paměti.
 */
Bytes nameField(const uint8_t *original,const Bytes &encoded,bool &risk);

/**
 * @brief Připraví MZF s novými daty nebo změnou hlavičky.
 * @param original Úplný původní záznam MZF nebo NULL pro nový program.
 * @param name Název ASCII do 16 znaků, NULL ponechá původní bajty. Za novým 0Dh se původní výplň nemění.
 * @param type Typ v rozsahu 0 až 255.
 * @param start Počáteční adresa v rozsahu 0 až 65535.
 * @param exec Spouštěcí adresa v rozsahu 0 až 65535.
 * @param data Volitelná náhrada těla do 65535 bajtů, u nového povinná.
 * @return Samostatné MZF s přepočtenou velikostí, při chybě prázdné.
 * @pre Původní záznam i vypůjčené parametry platí po dobu volání.
 */
Bytes program(const TapeEntry *original, const char *name, unsigned type, unsigned start,
              unsigned exec, const Bytes *data);

} // namespace tape

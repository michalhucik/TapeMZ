/**
 * @file blocks.hpp
 * @brief Typované parametry bloků TZX a TMZ a úpravy záznamů Archive Info a Hardware Type.
 */
#pragma once
#include "revision.hpp"
#include <array>

namespace tape {

/**
 * @brief Obsah jednoho záznamu BSD nebo BRD bez doplňování mezer.
 * @invariant Na každé ID připadá právě 256 vlastněných bajtů v pořadí na pásce.
 */
struct BasicData {
    std::vector<uint16_t> ids; /**< Čísla kusů včetně závěrečného FFFFh. */
    Bytes data; /**< Data po odebrání ID, včetně výplně posledního kusu. */
    bool unusual=false; /**< Předčasné nebo chybějící FFFFh, duplicita či nesouvislá řada ID. */
};

/**
 * @brief Získá fyzické kusy vybraného záznamu BSD nebo BRD.
 * @param r Revize se stabilním indexem a výběrem po dobu čtení.
 * @return Samostatná data nebo prázdný výsledek při neplatné položce či chybě parseru.
 * @throws std::bad_alloc Nedostatek paměti. Původní páska se nemění.
 */
BasicData basicData(const Revision &r);


/** @brief Jedno stávající číselné pole bloku nebo TLV. Pozice je relativní k ID bloku. */
struct Parameter {
    std::string name; /**< Popis včetně jednotek podle katalogu. */
    unsigned offset; /**< Začátek pole v bajtech. */
    unsigned width; /**< Šířka pole 1, 2 nebo 4 bajty. */
    unsigned value; /**< Hodnota uživatelského návrhu před ověřením. */
    unsigned low = 0; /**< Dolní mez včetně. */
    unsigned high = UINT32_MAX; /**< Horní mez včetně, šířka pole může rozsah dále omezit. */
};

/**
 * @brief Ověří volbu rychlosti pro zápis staršího souborového bloku TMZ.
 * @param format Kód modulace TMZ, i neznámý.
 * @param speed Index CMTSPEED nebo úroveň modulace.
 * @return Pravda pro podporovanou kombinaci. Bez vedlejších účinků.
 */
bool legacySpeedAllowed(int format,int speed);

/**
 * @brief Změní způsob záznamu 40h nebo 41h podle tabulky nebo vlastní čtveřice pulzů.
 * @param r Stabilní revize TMZ s vybraným úplným programem.
 * @param format Hodnota en_TMZ_FORMAT pro NORMAL, TURBO, FASTIPL, FSK, SLOW nebo DIRECT.
 * @param speed Pro první tři formáty poměr en_CMTSPEED, pro FSK úroveň 0 až 6,
 * pro SLOW úroveň 0 až 4, u DIRECT nula (v záznamu zůstane původní bajt rychlosti, u 40h implicitní 1).
 * @param replacePulses Výslovný souhlas s přepsáním existujících vlastních délek pulzů.
 * @param widths Volitelná čtveřice dlouhý H/L a krátký H/L v desetinách mikrosekundy.
 * Pro NORMAL, TURBO a FASTIPL lze místo rychlosti předat čtyři kladné hodnoty do 65535.
 * V takovém případě musí být speed nula. Pole se pouze čte během volání.
 * @param[out] error Při úspěchu prázdný text, jinak důvod odmítnutí.
 * @return Vlastní blok s ID pro Action::Replace, prázdný při chybě nebo bez změny.
 * @pre Vstup se souběžně nemění. Nevkládat výsledek do jiné revize.
 * @post Zachová hlavičku, tělo, stroj, sadu pulzů a pauzu. Při nestandardních
 * délkách zaváděcích tónů či příznacích ponechá rozšířený blok i pro NORMAL 1:1.
 * @throws std::bad_alloc Při nedostatku paměti. Původní páska se nemění.
 */
Bytes legacyRecording(const Revision &r,int format,int speed,bool replacePulses,std::string &error,
                      const std::array<int,4> *widths=nullptr);

/**
 * @brief Načte pevná pole časování TZX nebo staršího TMZ včetně počtu průchodů smyčkou 24h.
 * @param r Revize se stabilním výběrem po dobu čtení.
 * @return Samostatné hodnoty v pořadí bajtů, prázdné při neplatném nebo nepodporovaném bloku.
 * @throws std::bad_alloc Nedostatek paměti.
 */
std::vector<Parameter> timingFields(const Revision &r);

/** @brief Rychlosti Sinclair v Bd podporované příkazem tmzedit set pro blok 11h. */
inline constexpr std::array<unsigned,4> sinclairRates{1381,1772,2074,2487};

/**
 * @brief Přepočítá délky pěti pulzů při referenčním taktu ZX 3,5 MHz.
 * @param[in,out] fields Návrh z timingFields() pro úplný blok 11h.
 * @param baud Jedna z hodnot sinclairRates v Bd.
 * @return True po přepočtu, false při neznámé rychlosti či jiném rozložení polí.
 * @pre Návrh patří volajícímu a během volání se jinde nemění.
 * @post Chyba ponechá návrh beze změny. Úspěch zachová počet pulzů pilotu,
 * platné bity i pauzu. Výsledek se na pásku zapíše až přes modifyTiming a Replace.
 */
bool sinclairTiming(std::vector<Parameter> &fields,unsigned baud);

/**
 * @brief Změní jen povolená pole a zachová délku, obsah dat i neznámé přípony.
 * @param r Původní neměnná revize s vybraným blokem.
 * @param fields Úplný seznam z timingFields() s upravenými hodnotami.
 * @param[out] error Důvod odmítnutí, nebo prázdný text při úspěchu.
 * @return Samostatný blok pro Replace, při chybě prázdný vektor.
 * @pre Před výměnou základny 43h musí uživatel potvrdit vliv na následující bloky.
 */
Bytes modifyTiming(const Revision &r,const std::vector<Parameter> &fields,std::string &error);

/** @brief Řídký index TLV jedné oblasti bez ukazatelů do zdroje.
 * @invariant Na každou započatou stránku připadá právě jeden absolutní offset.
 * Pole jsou platná pouze pro nezměněné bajty revize, z níž index vznikl. */
struct TagIndex {
    static constexpr unsigned pageSize=16; /**< Počet položek na celé stránce. */
    unsigned count=0; /**< Počet všech úplných položek včetně prázdných hodnot. */
    unsigned end=0; /**< Pozice za poslední úplnou položkou, nula pro prázdnou oblast. */
    std::vector<unsigned> pages; /**< Vlastní absolutní začátky stránek v pořadí na pásce. */
};

/** @brief Náhled jedné položky včetně přesného rozsahu pro Hexdump.
 * @invariant Rozsah začíná značkou, obsahuje čtyřbajtovou hlavičku i původní hodnotu. */
struct TagRow {
    unsigned offset; /**< Absolutní pozice značky v souboru. */
    unsigned size; /**< Délka celé položky v bajtech. */
    std::string text; /**< Vlastní popis s náhledem hodnoty a příznakem povinnosti. */
};

/** @brief Přečte jedinou stránku TLV bez opakovaného průchodu předchozích položek.
 * @param bytes Vypůjčený obraz pásky, ze které byl sestaven index.
 * @param index Index bloku nebo vybrané části, oba vstupy musí být během čtení stabilní.
 * @param page Číslo stránky od nuly.
 * @return Samostatné řádky v původním pořadí. Při neplatném rozsahu či neúplné stránce prázdný vektor.
 * @throws std::bad_alloc Při nedostatku paměti. Funkce nemění dokument ani index. */
std::vector<TagRow> tagPage(const Bytes &bytes,const TagIndex &index,size_t page);

/** @brief Vlastněný snímek jedné části 46h nezávislý na alokátoru parseru. */
struct Detail {
    std::string role; /**< Úloha části. */
    std::string family; /**< Rodina modulace. */
    std::string source; /**< Zdroj dat části. */
    unsigned bytes = 0; /**< Počet zdrojových bajtů. */
    unsigned clock = 0; /**< Časová základna v Hz. */
    int reader = -1; /**< Výsledek modelu čtecího bodu, -1 pro neznámou rutinu. */
    double margins[3]{}; /**< Rezervy obou půlvln a krátké periody v mikrosekundách. */
    std::vector<Parameter> fields; /**< Známá pole v pořadí zdroje, bez vkládání výchozích hodnot. */
    TagIndex blockIndex; /**< Všechny položky metadat bloku 46h. */
    TagIndex partIndex; /**< Všechny položky aktuální části bloku 46h. */
    std::vector<std::string> metadata; /**< Popis TLV bloku včetně receptu, nejvýše 512 položek. */
    std::vector<std::string> tags; /**< Stručný seznam prvních 512 položek části včetně neznámých a příznaku povinnosti. */
    std::string error; /**< Chyba parseru nebo parametrů části. */
};

/**
 * @brief Zkontroluje a popíše část blokové položky 46h.
 * @param r Revize se zvolenou položkou.
 * @param part Číslo části od nuly.
 * @param rate Frekvence modelu čtení v Hz, nula pro nominální délky.
 * @return Samostatné údaje pro inspekci a editaci, při chybě popis v error.
 * @pre Neměnit dokument během volání. Časová základna se odvodí z fyzického pořadí.
 */
Detail detail(const Revision &r,unsigned part,unsigned rate);

/** @brief Dopad úpravy Machine Info na jednu část bloku 46h ve fyzickém pořadí.
 * @invariant Při prázdném error mají oba výsledky platnou frekvenci a případné rezervy.
 * Popisy polí a TLV se nevytvářejí. Objekt nepřebírá odkazy do revize. */
struct ClockImpact {
    bool fixed=false; /**< Vlastní TIMEBASE v části má přednost před 43h. */
    Detail before; /**< Původní účinný takt, počet bajtů a stav čtečky. */
    Detail after; /**< Totéž při navrženém taktu, bez přepisu pásky. */
    std::string error; /**< Chyba rozsahu, struktury nebo dekódování, jinak prázdná. */
};

/** @brief Spočítá účinek taktu na konkrétní část do následujícího 43h.
 * @param r Platná revize TMZ s vybraným blokem Machine Info nebo místem vložení.
 * @param block Fyzický index následujícího bloku 46h.
 * @param part Číslo části od nuly.
 * @param hz Navržený nenulový takt v Hz.
 * @param rate Vzorkovací frekvence pro model FM, nula pro nominální hodnoty.
 * @param inserting Při vložení před výběr začíná úsek již vybraným blokem a původní
 * takt se převezme z předchozího 43h nebo z výchozí základny FM.
 * @return Vlastní snímek obou stavů, při chybě pouze diagnostika.
 * @pre Revize se po dobu výpočtu nemění. Nevyhodnocuje skoky ani volby trasy.
 * @post Vstup i výběr zůstávají beze změny. */
ClockImpact clockImpact(const Revision &r,unsigned block,unsigned part,unsigned hz,unsigned rate,bool inserting=false);

/**
 * @brief Přepočítá čitelnost a účinný takt navržené části bez výměny bloku.
 * @param r Vypůjčená revize s vybraným blokem 46h.
 * @param part Číslo části od nuly.
 * @param fields Úplný seznam polí podle detail() s navrženými hodnotami.
 * @param rate Vzorkovací frekvence čtečky v Hz, nula pro nominální délky.
 * @return Samostatné číselné výsledky bez výpisu TLV. Při chybě nebo bez změny je vyplněno error.
 * @pre Vstupy se během výpočtu nemění.
 * @post Obsah pásky i historie zůstávají beze změny. Tělo programu se nekopíruje.
 * @throws std::bad_alloc Při nedostatku paměti na samotné chybové hlášení.
 */
Detail previewPart(const Revision &r,unsigned part,const std::vector<Parameter> &fields,unsigned rate);

/**
 * @brief Připraví upravený blok s validovanými poli jedné části.
 * @param r Živá revize se stejnou zvolenou položkou jako při detail().
 * @param part Číslo části od nuly.
 * @param fields Úplný seznam stávajících polí s upravenými hodnotami.
 * @param[out] error Důvod odmítnutí, prázdný při úspěchu.
 * @return Kopie bloku s ID, bez původní identifikace profilu a jeho argumentů.
 * Při chybě prázdný vektor. Ostatní TLV i pořadí zůstávají beze změny.
 * @pre Výsledek vložit pouze do původní revize a na původní pozici.
 */
Bytes modifyPart(const Revision &r,unsigned part,const std::vector<Parameter> &fields,std::string &error);

/**
 * @brief Jedna položka bloku Hardware Type (33h), bez vazby na model hostitele.
 * @invariant Na pásce tvoří každá hodnota bajt. Návrh v editoru smí přesáhnout 255
 * do validace před zápisem, aby se čísla neořízla. Položka nevlastní žádné odkazy.
 */
struct HardwareRow {
    unsigned type=0; /**< Typ hardwaru, např. 00h pro počítač. */
    unsigned id=0; /**< Číslo zařízení v rámci daného typu. */
    unsigned info=0; /**< 0 funguje, 1 používá, 2 nepoužívá, 3 nefunguje. Vyšší kódy jsou neprůhledné. */
};

/**
 * @brief Načte pořadí a všechny hodnoty bloku 33h včetně neznámých kódů.
 * @param block Vypůjčené úplné bajty bloku od ID.
 * @param[out] rows Výhradní výstup s vlastními hodnotami, při chybě se nemění.
 * @return True při shodě ID, počtu a délky i pro prázdný seznam. Jinak false.
 * @throws std::bad_alloc Při nedostatku paměti.
 */
bool readHardware(const Bytes &block,std::vector<HardwareRow> &rows);

/**
 * @brief Sestaví celý blok 33h v původním pořadí bez normalizace cizích kódů.
 * @param rows Vypůjčený seznam, platný a stálý do návratu.
 * @return Nový blok nebo prázdná data pro počet mimo 1 až 255 nebo hodnoty nad 255.
 * @post Nemění vstup ani soubory.
 * @throws std::bad_alloc Při nedostatku paměti.
 */
Bytes hardwareBlock(const std::vector<HardwareRow> &rows);

/** @brief Vlastněné hodnoty záznamů 32h v původním pořadí, bez konverze znaků. */
using Archive = std::vector<std::pair<uint8_t,std::string>>;

/**
 * @brief Rozebere úplný blok Archive Info.
 * @param block Bajty včetně ID a délky.
 * @param[out] entries Při úspěchu položky s původními ID, při chybě nezměněny.
 * @return true při shodě celkové délky, počtu i všech polí.
 */
bool readArchive(const Bytes &block,Archive &entries);

/**
 * @brief Sestaví blok Archive Info.
 * @param entries Nejvýše 255 polí o délce do 255 bajtů, součet musí vejít do WORD.
 * @return Úplný blok 32h, při překročení limitu nebo prázdném seznamu prázdné pole.
 */
Bytes archiveBlock(const Archive &entries);
} // namespace tape

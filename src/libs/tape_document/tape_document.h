/**
 * @file tape_document.h
 * @brief Neměnný index fyzických záznamů pásky pro prohlížeč.
 */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Rodina vstupu. U formátů bez signatury ji určuje volající. */
typedef enum {
    TAPE_RAW, /**< Bez známé struktury. */
    TAPE_MZF, /**< MZF, M12 nebo posloupnost MZF. */
    TAPE_TAP, /**< ZX TAP s dvoubajtovou délkou. */
    TAPE_TMZ, /**< TapeMZ! se signaturou. */
    TAPE_TZX, /**< ZXTape! se signaturou. */
    TAPE_WAV  /**< RIFF WAVE se vzorky zvuku. */
} TapeFormat;

/** @brief Výsledek kontroly rozsahu, nikoli ověření spustitelnosti. */
typedef enum {
    TAPE_OK,        /**< Kontroly struktury neodhalily problém. */
    TAPE_SHORT,     /**< Chybí část hlavičky nebo dat. */
    TAPE_TAIL,      /**< Koncové bajty mimo záznamy. */
    TAPE_INVALID,   /**< Neplatná vnitřní struktura. */
    TAPE_XOR,       /**< Nesouhlasí XOR bloku ZX. */
    TAPE_SIZE,      /**< Délka dat neodpovídá hlavičce MZF. */
    TAPE_UNPARSED,  /**< Neinterpretovaná data. */
    TAPE_END_ADDRESS /**< U samostatného MZF typu 01h je místo délky možná poslední adresa včetně. */
} TapeStatus;

/**
 * @brief Jeden neprázdný rozsah uvnitř zdroje, bez vlastních alokací.
 * @invariant Je-li header nenulový, leží všech 128 B hlavičky ve zdroji.
 * Ukazatele platí po dobu života zdrojových bajtů.
 */
typedef struct {
    uint32_t offset; /**< Pozice začátku v souboru. */
    uint32_t size; /**< Skutečný počet bajtů včetně hlavičky. */
    TapeStatus status; /**< Diagnostika rozsahu. */
    uint8_t id; /**< Typ bloku, typ MZF nebo příznak ZX. */
    const uint8_t *header; /**< Vypůjčená hlavička MZF nebo NULL. */
    const uint8_t *body; /**< Vypůjčené tělo MZF nebo NULL. */
    uint32_t body_size; /**< Skutečná délka těla. */
    uint16_t pulses[4]; /**< Délky UniCMT v µs v pořadí LH, LL, SH, SL. */
    int speed; /**< Nenulové pouze pro řídicí hlavičku CMTSPEED. */
    uint16_t chunks; /**< Počet kusů BSD nebo BRD, nula u ostatních položek. Vylučuje export jako běžný MZF. */
    uint8_t parts; /**< Počet částí bloku 46h. */
    char profile[33]; /**< ID profilu 46h ukončené nulou. */
} TapeEntry;

/**
 * @brief Vlastník pole záznamů v pořadí na pásce.
 * @invariant Položky se nepřekrývají a pokrývají zdroj za případnou
 * desetibajtovou hlavičkou TZX/TMZ. Index položky je stabilní v rámci dokumentu.
 */
typedef struct {
    TapeFormat format; /**< Zjištěný nebo zadaný formát. */
    TapeEntry *entries; /**< Vlastní pole, u prázdného kontejneru NULL. */
    uint32_t count; /**< Počet položek. */
    uint32_t rate; /**< Frekvence WAV v Hz, u jiných formátů nula. */
    uint32_t frames; /**< Počet časových rámců WAV přes všechny kanály. */
    uint16_t channels; /**< Počet kanálů WAV. */
    uint16_t bits; /**< Velikost vzorku jednoho kanálu WAV v bitech. */
} TapeDocument;

/** @brief Význam rozsahu a číselných údajů jedné diagnostiky. */
typedef enum {
    TAPE_ISSUE_ENTRY, /**< Celá dostupná položka, původ chyby nelze blíže určit. */
    TAPE_ISSUE_LENGTH, /**< Pole délky, porovnává se požadovaný a dostupný počet bajtů dat. */
    TAPE_ISSUE_HEADER, /**< Zbytek neúplné hlavičky, počty bajtů se týkají hlavičky. */
    TAPE_ISSUE_CHECKSUM, /**< Rozsah od příznaku po XOR včetně, bez určení vadného bajtu. */
    TAPE_ISSUE_ADDRESS /**< Možná koncová adresa místo délky. Údaj nelze považovat za počet bajtů. */
} TapeIssueKind;

/**
 * @brief Diagnostika jedné fyzické položky v konkrétním indexu pásky.
 * @invariant Rozsah je neprázdný a leží v dostupných bajtech dané položky.
 * Hodnoty neobsahují odkazy na zdroj. Po úpravě pásky je nutné je znovu zjistit.
 */
typedef struct {
    uint32_t index; /**< Index záznamu od nuly, shodný s pořadím v dokumentu. */
    TapeStatus status; /**< Původní stav položky kromě TAPE_OK. */
    TapeIssueKind kind; /**< Výklad obou hodnot a označeného rozsahu. */
    uint32_t offset; /**< Absolutní pozice prvního dostupného souvisejícího bajtu. */
    uint32_t size; /**< Délka označení v bajtech. Nezahrnuje chybějící data. */
    uint32_t expected; /**< Délka u LENGTH a HEADER, adresa u ADDRESS, jinak nula. */
    uint32_t actual; /**< Dostupné bajty u LENGTH, HEADER a ADDRESS, jinak nula. */
} TapeIssue;

/**
 * @brief Určí nejpřesnější doložitelnou pozici problému bez dalších alokací.
 * @param doc Živý dokument z tape_document_open nebo tape_document_scan.
 * @param data Začátek původních nezměněných dat stejného dokumentu.
 * @param size Velikost zdroje v bajtech.
 * @param index Index položky od nuly.
 * @param[out] issue Výstup ve vlastnictví volajícího mimo dokument a jeho data.
 * @return Jedna při předání diagnostiky. Pro NULL, neplatný rozsah, index mimo
 * dokument nebo položku bez potíží vrátí nulu a výstup se nezmění.
 * @pre Dokument ani zdroj se po dobu čtení nesmí měnit. Souběžné čtení je možné.
 * @post Zdroj i dokument zůstávají beze změny. Výsledek nevyžaduje uvolnění.
 */
int tape_document_issue ( const TapeDocument *doc, const uint8_t *data, uint32_t size,
                          uint32_t index, TapeIssue *issue );

/**
 * @brief Sestaví index bez úprav zdroje. Signatura má přednost před nápovědou.
 * @details ID 40h v TZX je historický Snapshot s 24bitovou délkou. Rozsah
 * 41h až 4Fh v TZX zůstane nerozebraný. Rozšíření Sharp MZ vyžadují TMZ.
 * @param data Neměnný zdroj platný až do tape_document_free().
 * @param size Počet bajtů.
 * @param hint TAPE_MZF nebo TAPE_TAP pro vstupy bez signatury, jinak TAPE_RAW.
 * @return Nový vlastněný index včetně diagnostiky poškození. NULL pro prázdný
 * vstup, nedostatek paměti nebo překročení limitu 262144 položek.
 * @pre Během čtení neměnit globální alokátory knihoven.
 */
TapeDocument *tape_document_open ( const uint8_t *data, uint32_t size, TapeFormat hint );

/**
 * @brief Průběh indexování před čtením další položky ve vlákně volajícího.
 * @param context Ukazatel platný do návratu funkce tape_document_scan().
 * @param offset Počet již zpracovaných bajtů od začátku zdroje.
 * @return Nenulová hodnota přeruší indexování a uvolní částečný výsledek.
 * @pre Neměnit zdroj ani nastavení knihoven. Sdílený stav synchronizuje volající.
 */
typedef int ( *TapeScanProgress ) ( void *context, uint32_t offset );

/**
 * @brief Vytvoří přerušitelný index se stejnou detekcí jako tape_document_open().
 * @param data Neměnný zdroj platný až do tape_document_free().
 * @param size Délka zdroje v bajtech.
 * @param hint Nápověda pro typ bez signatury, jinak TAPE_RAW.
 * @param progress Volitelná kontrola před každou položkou. NULL vypíná přerušení.
 * @param context Vypůjčená data předávaná callbacku, mohou být NULL.
 * @return Vlastněný index, NULL při přerušení či chybě jako u tape_document_open().
 * @pre Neměnit globální alokátory. Funkce nedrží zámek při volání callbacku.
 * @post Zdroj je nezměněný. Při chybě nezůstávají částečné alokace.
 */
TapeDocument *tape_document_scan ( const uint8_t *data, uint32_t size, TapeFormat hint,
                                   TapeScanProgress progress, void *context );

/**
 * @brief Uvolní index i jeho pole bez uvolnění zdroje. Nemůže selhat.
 * @param doc Výhradně vlastněný index, po návratu neplatný, nebo NULL.
 */
void tape_document_free ( TapeDocument *doc );

/**
 * @brief Převede název Sharp do UTF-8 bez úprav zdroje.
 * @param entry Platná položka indexu.
 * @param jp Nenulové pro japonskou znakovou sadu.
 * @param[out] name Alespoň 69 B. Výsledkem je ukončený řetězec,
 * u položky bez hlavičky prázdný. Funkce nehlásí chyby.
 */
void tape_entry_name ( const TapeEntry *entry, int jp, char name[69] );

/**
 * @brief Vrátí název typu bloku podle TMZ včetně společných typů TZX.
 * @param id Identifikátor bloku.
 * @return Vypůjčený statický text knihovny, případně název neznámého typu.
 */
const char *tape_block_name ( uint8_t id );

/**
 * @brief Rozliší jména sdílených a konfliktních identifikátorů podle signatury.
 * @param format Formát dokumentu TAPE_TZX nebo TAPE_TMZ.
 * @param id Identifikátor bloku bez délky.
 * @return Vypůjčený statický anglický klíč pro překlad v rozhraní, u neznámých bloků obecný popis.
 * @post Nemění dokument, nevyžaduje synchronizaci ani uvolnění výsledku.
 */
const char *tape_format_block_name ( TapeFormat format, uint8_t id );

/**
 * @brief Sestaví samostatný MZF z úplného záznamu bez regenerace hlavičky.
 * @param entry Položka živého dokumentu, případně NULL.
 * @param[out] out Výstupní buffer mimo zdroj, NULL pro dotaz na velikost.
 * @param capacity Kapacita out v bajtech, při dotazu se ignoruje.
 * @return Počet bajtů MZF, nebo nula při neúplných datech, kusech BSD, řídicí hlavičce,
 * jiném formátu či malé kapacitě. Při chybě zůstává výstup nezměněn.
 */
uint32_t tape_entry_mzf ( const TapeEntry *entry, uint8_t *out, uint32_t capacity );

#ifdef __cplusplus
}
#endif

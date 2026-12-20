/**
 * @file selection.hpp
 * @brief Volba akce pro skupinu otevřených nebo přetažených souborů.
 */
#pragma once
#include "batch.hpp"

/**
 * @brief Dočasný seznam před otevřením, sestavením či předáním do dávky.
 * @invariant Po dobu práce jsou vstupy neměnné a cancel je jediným zapisovaným polem průběhu.
 */
struct Selection {
    /** @brief Výsledek dialogu pro hlavní smyčku. */
    enum class Action {
        Wait, /**< Dialog ještě nemá potvrzenou volbu. */
        Dismiss, /**< Zahodit pouze pracovní seznam. */
        Open, /**< Otevřít položky samostatně v daném pořadí. */
        Batch, /**< Přidat cesty do dávky bez spuštění. */
        Append, /**< Přidat náhled na zvolenou hranici původní revize v jediném kroku. */
        Create /**< Převzít pracovní obraz jako neuložený dokument. */
    };
    std::vector<std::string> files; /**< Vlastní cesty v uživatelem zvoleném pořadí. */
    tape::Result preview; /**< Připravená kombinace nebo chyba převodu. */
    TapeFormat format=TAPE_TMZ; /**< Výsledný typ, TAPE_MZF znamená posloupnost MZT. */
    uint64_t owner=0; /**< ID pásky pro Put MZF, nula pro běžné otevření. */
    uint64_t version=0; /**< Revize v okamžiku otevření prohlížeče, před zápisem se ověří znovu. */
    std::string destination; /**< Jméno cílové pásky pro potvrzení bez odkazu do dokumentu. */
    ProgramImport put; /**< Původ výstupních řádků náhledu, při vkládání také hranice a rychlost MZT. Přístup GUI až po převzetí výsledku. */
    bool fromDrop=false; /**< Při přetažení nabídnout i samostatné otevření a dávku. */
    bool atEnd=true; /**< Rozlišuje připojení od vložení před existující řádek. */

    /** @brief Převezme cesty z prohlížeče Put MZF v pořadí uživatele.
     * @param context Živý Selection s nastaveným cílem a prázdným seznamem.
     * @param paths Vypůjčené cesty do návratu, NULL nebo prázdný seznam při zrušení.
     * @param filter Nepoužitý index filtru.
     * @pre Hlavní vlákno mimo činnost pracovníka.
     * @post Zrušení uvolní vazbu na cíl. Nespouští čtení ani zápis. */
    static void SDLCALL chosen(void *context,const char *const *paths,int filter);

    /** @brief Před uvolněním seznamu ukončí případnou úlohu, nezapisuje na disk. */
    ~Selection();
    /**
     * @brief Zobrazí modalitu s možností úprav pořadí a náhledu. Cestu zobrazí za názvem a při najetí na něj.
     * @param exiting Probíhá ukončení aplikace, vyžádat zrušení.
     * @pre Volat ve vlákně GUI s neprázdným seznamem.
     * @return Další akce. Mimo Wait lze již bezpečně převzít a vyčistit výsledek.
     * @details Pro Put MZF ukáže cíl, zamkne cílový formát a vyžádá potvrzení přidání po zobrazení náhledu.
     * Přípravu, potvrzení a zrušení ponechá v pevném zápatí. Po výpočtu posune obsah k výsledku.
     * Během výpočtu Escape vyžádá zrušení, dialog se smí zavřít až po ukončení pracovníka.
     * Seznam má vlastní posun a výšku pro nejméně dva řádky včetně prostoru pro posuvník.
     * @post Před přípravou náhledu sjednotí cesty stejně jako při otevření dokumentu.
     * Chyba se zobrazí v dialogu, bez dílčího výsledku.
     */
    Action draw(bool exiting);
private:
    tape::Progress progress; /**< Sdílený příznak zrušení. */
    std::future<tape::Result> job; /**< Čte neměnný seznam jen do ukončení výpočtu. */
};

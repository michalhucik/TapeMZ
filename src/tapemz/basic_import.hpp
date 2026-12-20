/**
 * @file basic_import.hpp
 * @brief Dialog pro založení pásky BASIC-1Z016 z datového souboru.
 */
#pragma once
#include "libs/tape_ops/tape_ops.hpp"
#include <SDL3/SDL_stdinc.h>
#include <future>
#include <string>

/**
 * @brief Výběr vstupu a příprava jedné nové pásky BASIC-1Z016.
 * @invariant Pouze hlavní vlákno mění stav dialogu. Pracovní vlákno vlastní kopii
 * cesty a předává data jednou přes future. Platná cesta drží dialog otevřený.
 */
struct BasicImport {
    std::string path; /**< Zdroj z prohlížeče, prázdný mimo import. */
    std::future<tape::Result> read; /**< Čtení nejvýše 65 024 bajtů před nabídkou vytvoření. */
    tape::Result source; /**< Vlastní přečtené bajty včetně přípustného prázdného vstupu. */
    char name[64]{}; /**< Návrh jména před kontrolou délky a znaků ASCII. */
    int type=1; /**< Nula pro BSD, jedna pro BRD. */
    int machine=2; /**< Značka cílového počítače podle en_TMZ_MACHINE. */
    int pause=1000; /**< Pauza za záznamem v milisekundách. */
    std::string problem; /**< Poslední chyba zadání, nezahazuje načtená data. */

    /**
     * @brief Přečte běžný soubor jako data bez rozpoznávání páskových signatur.
     * @param file Vlastní kopie cesty UTF-8.
     * @return Bajty nebo diagnostika při chybě čtení, změně délky či překročení limitu.
     * @pre SDL je inicializováno do návratu funkce.
     * @post Soubor zůstává uzavřený a beze změny. Bez přístupu ke stavu GUI.
     */
    static tape::Result load(std::string file);

    /**
     * @brief Přijme cestu z prohlížeče, odvodí název a spustí čtení.
     * @param context Živý BasicImport bez probíhajícího čtení.
     * @param paths Vypůjčené cesty do návratu, NULL nebo prázdný seznam při zrušení.
     * @param filter Nepoužitý index filtru.
     * @pre Volá prohlížeč na hlavním vlákně.
     * @post Při zrušení nic nezmění, chybu spuštění zobrazí v dialogu.
     */
    static void SDLCALL chosen(void *context,const char *const *paths,int filter);

    /**
     * @brief Zobrazí velikost, doplnění nulami a parametry záznamu.
     * @return Nový obraz pouze po úspěšném potvrzení, jinak prázdné pole.
     * @pre Aktivní snímek ImGui ve viewportu vlastníka.
     * @post Potvrzení nebo zrušení uvolní data. Chyba převodu dovolí opravu.
     */
    tape::Bytes draw();
};

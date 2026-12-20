/**
 * @file cli_output.h
 * @brief Zápis úplného výsledku převodu před nahrazením cíle.
 */
#ifndef TAPEMZ_CLI_OUTPUT_H
/** @brief Zabraňuje opakovanému vložení deklarací do překladové jednotky. */
#define TAPEMZ_CLI_OUTPUT_H

#include <stdio.h>

/** @brief Rozpracovaný výstup jednoho převodu v adresáři cíle.
 * Po úspěšném otevření má jediného vlastníka, nekopíruje se a vždy vyžaduje
 * cli_output_finish(). Proud zůstává otevřený až do tohoto volání. */
typedef struct {
    FILE *stream; /**< Vlastní proud k zápisu. Volající smí zapisovat, nesmí zavírat. */
    const char *target; /**< Vypůjčená cesta cíle platná do ukončení zápisu. */
    char *part; /**< Vlastní cesta výhradně založeného pracovního souboru. */
    int exists; /**< Před zahájením existoval zapisovatelný běžný soubor bez dalších odkazů. */
} CliOutput;

/** @brief Připraví samostatný soubor pro zápis bez otevření původního cíle v režimu přepisu.
 * @param out Volná struktura ve vlastnictví volajícího.
 * @param source Cesta ke vstupu, který převod nesmí nahradit. NULL jen pro záměrnou editaci.
 * @param target Neprázdná cesta cíle, půjčená až do cli_output_finish().
 * @pre Platné argumenty v kódování používaném fopen(), stabilní adresář i cílový soubor.
 * @return Otevřený proud z out nebo NULL při kolizi, nedostupném cíli nebo chybě alokace.
 * @post Při chybě nezůstávají otevřené prostředky. errno není součástí kontraktu. */
FILE *cli_output_begin ( CliOutput *out, const char *source, const char *target );

/** @brief Uzavře proud a zveřejní jen úspěšně dokončený převod.
 * @param out Výstup po úspěšném cli_output_begin(), bez souběžného přístupu.
 * @param complete Nenulové při dokončeném převodu, nula při zrušení nebo chybě.
 * @return EXIT_SUCCESS po zveřejnění, jinak EXIT_FAILURE. errno se nezachovává.
 * @post Proud je zavřený a struktura vynulovaná. Nepoužitý pracovní soubor se
 * pokusí odstranit. Nekontroluje odolnost proti výpadku napájení. */
int cli_output_finish ( CliOutput *out, int complete );

#endif

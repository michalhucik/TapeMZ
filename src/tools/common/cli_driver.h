/**
 * @file cli_driver.h
 * @brief Zpřístupnění pracovního souboru knihovnám pro páskové formáty.
 */
#ifndef TAPEMZ_CLI_DRIVER_H
/** @brief Zabraňuje opakovanému vložení definice adaptéru. */
#define TAPEMZ_CLI_DRIVER_H

#include "cli_output.h"
#include "libs/generic_driver/generic_driver.h"
#include "libs/tzx/tzx.h"
#include <stdlib.h>

/** @brief Připojí souborový ovladač k výhradně založenému výstupu CLI.
 * @param out Volný výstup ve vlastnictví volajícího.
 * @param h Volný popisovač s životností alespoň do dokončení zápisu.
 * @param driver Inicializovaný souborový ovladač platný po celou dobu zápisu.
 * @param source Cesta ke vstupu, při záměrné editaci lze uvést NULL.
 * @param target Vypůjčená cesta cíle platná do ukončení zápisu.
 * @pre Platné argumenty jako u cli_output_begin(), bez souběžného přístupu.
 * @return h nebo NULL při chybě otevření. errno se nezachovává.
 * @post Při úspěchu popisovač pouze vypůjčuje proud od out. Zavře ho výhradně
 * cli_output_finish(), po jehož návratu se h nesmí používat bez nové inicializace. */
static inline st_HANDLER *cli_driver_begin ( CliOutput *out, st_HANDLER *h, st_DRIVER *driver,
                                            const char *source, const char *target ) {
    FILE *stream = cli_output_begin ( out, source, target );
    if ( !stream ) return NULL;
    generic_driver_register_handler ( h, HANDLER_TYPE_FILE );
    h->driver = driver;
    h->spec.filespec.filename = out->part;
    h->spec.filespec.open_mode = FILE_DRIVER_OPMODE_W;
    h->spec.filespec.fh = stream;
    h->status = HANDLER_STATUS_READY;
    return h;
}

/** @brief Dokončí zápis kontejneru a rozliší chybu formátu od pozdní chyby zápisu.
 * @param out Výstup z úspěšného cli_driver_begin() bez souběžného přístupu.
 * @param result Výsledek tzx_save().
 * @return Původní chyba převodu, TZX_ERROR_IO při chybě zveřejnění, jinak TZX_OK.
 * @post Uvolní prostředky jako cli_output_finish(), zneplatní vypůjčený proud. */
static inline en_TZX_ERROR cli_tzx_finish ( CliOutput *out, en_TZX_ERROR result ) {
    int status = cli_output_finish ( out, result == TZX_OK );
    return result == TZX_OK && status != EXIT_SUCCESS ? TZX_ERROR_IO : result;
}

#endif

/**
 * @file   tstdata_skip.h
 * @brief  Přeskočení testu bez testovacích dat.
 *
 * Veřejná kopie repozitáře (GitHub) nemá adresář tstdata/. Test, který
 * z něj čte, tam vypíše SKIP a skončí 0; plné pokrytí se ověřuje jen
 * v soukromém repozitáři. Přítomnost dat se pozná podle souboru
 * TSTDATA_MARKER v cestě odvozené od adresáře sestavení.
 */

#ifndef TSTDATA_SKIP_H
#define TSTDATA_SKIP_H

#include <stdio.h>

#ifndef TSTDATA_DIR
/** @brief Kořen vstupů jako řetězcový literál bez koncového lomítka.
 * CMake předá cestu z adresáře sestavení. Pro ruční překlad platí původní
 * rozložení se složkou build přímo v kořeni projektu. Makro nemá vedlejší účinky. */
#define TSTDATA_DIR "../tstdata"
#endif

/** @brief Cesta k souboru pro kontrolu dostupnosti referenčních dat, bez vedlejších účinků. */
#define TSTDATA_MARKER TSTDATA_DIR "/popis.txt"


/**
 * @brief Zjistí, zda chybí testovací data; když ano, vypíše SKIP.
 * @param test_name Jméno testu do výpisu.
 * @return 1 = data chybí (volající skončí s návratem 0), 0 = data jsou.
 */
static inline int tstdata_skip ( const char *test_name ) {
    FILE *f = fopen ( TSTDATA_MARKER, "rb" );
    if ( f ) {
        fclose ( f );
        return 0;
    }
    printf ( "SKIP: %s needs %s (test data are not in the public repository)\n", test_name, TSTDATA_MARKER );
    return 1;
}

#endif /* TSTDATA_SKIP_H */

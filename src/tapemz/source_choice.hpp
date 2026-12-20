/**
 * @file source_choice.hpp
 * @brief Výběr souboru ze ZIPu a výřezu velké nahrávky WAV před otevřením.
 */
#pragma once
#include "transfer.hpp"
#include <string>

/**
 * @brief Stav jediného modálního výběru ze ZIPu v hlavním vlákně.
 * @invariant selected je index do nezměněného archivu nebo -1. Filtr nemění pořadí ani názvy.
 */
struct ZipChoice {
    int selected=-1; /**< Index otevřitelné položky od nuly, po změně filtru první shoda. */
    char query[256]{}; /**< Vlastní filtr cesty v UTF-8 včetně koncové nuly. */

    /** @brief Zobrazí seznam, zruší jej nebo zadá rozbalení jedné pracovní kopie.
     * @param reader Vypůjčený neaktivní přenos s vybraným archivem, platný po dobu asynchronní úlohy.
     * @param error Převezme chybu spuštění úlohy, jinak zůstane beze změny.
     * @pre Aktivní snímek ImGui po načtení indexu ZIP.
     * @post Po zahájení úlohy se seznam již nečte. Při zrušení se snímek uvolní bez zápisu.
     * @throws std::bad_alloc Při nedostatku paměti na pomocný seznam. */
    void draw(Transfer &reader,std::string &error);
};

/**
 * @brief Nabídne přesné hranice nové pracovní kopie velkého WAV.
 * @details Při změně souhlasu s obnovou konce PCM16 zahodí odvozený přehled
 * a omezí výběr na dostupná data. Úsek za RIFF není ve výchozím stavu přístupný.
 * @param reader Dokončená sonda souboru, při potvrzení zahájí druhé čtení.
 * @param error Převezme chybu spuštění úlohy.
 * @pre Aktivní snímek ImGui, před voláním musí být převzat výsledek sondy.
 * @post Zrušení zahodí jen požadavek. Zdroj zůstane beze změny.
 */
void chooseRange(Transfer &reader,std::string &error);

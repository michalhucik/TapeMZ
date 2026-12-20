/** @file save_target.hpp
 * @brief Pravidla pro cíl ukládání: navržené jméno, dovolená přípona a totožnost souborů. Bez rozhraní a bez stavu. */
#pragma once
#include <string>
#include "libs/tape_document/tape_document.h"

namespace saving {
/** @brief Navrhne jméno pro Save As podle otevřeného dokumentu.
 * @param current Jméno dokumentu bez cesty v UTF-8, smí být prázdné.
 * @param format Formát ukládaných dat. TAPE_WAV znamená vyrenderovaný zvuk.
 * @param entries Počet položek pásky. Víc programů MZF dostane příponu .mzt.
 * @param copy Přidá před příponu "-copy", aby kopie nemířila na otevřený soubor.
 * @return Neprázdné jméno s příponou, kterou program při otevření pozná jako tentýž formát.
 * @throws std::bad_alloc Při nedostatku paměti. */
std::string suggestedName(const std::string &current,TapeFormat format,unsigned entries,bool copy);

/** @brief Ověří příponu zvoleného cíle proti navržené, protože MZT a TAP se poznají jen podle ní.
 * @param suggested Navržené jméno, jeho přípona určuje druh ukládaných dat.
 * @param chosen Jméno nebo cesta od uživatele v UTF-8.
 * @return Prázdný řetězec při shodě druhu, jinak dovolené přípony k zobrazení, například ".mzf, .m12, .mzt".
 * U výstupů, které nejsou páska ani zvuk, vrátí navrženou příponu jen při střetu s příponou pásky nebo zvuku. */
std::string wantedExtension(const std::string &suggested,const std::string &chosen);

/** @brief Zjistí, zda dvě cesty vedou k témuž souboru.
 * @param a První cesta v UTF-8. @param b Druhá cesta v UTF-8.
 * @details Porovná text podle Preferences::samePath() a u absolutních cest i soubor na disku, takže pozná odkazy,
 * jména 8.3 a připojené jednotky. Chyba čtení znamená neshodu.
 * @return True při shodě. Nic nemění. */
bool sameFile(const std::string &a,const std::string &b);
}

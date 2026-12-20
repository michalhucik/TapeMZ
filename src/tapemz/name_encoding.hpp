/**
 * @file name_encoding.hpp
 * @brief Jediný seznam kódování názvů pro lištu záznamů a Nastavení.
 * @details Volba spojuje znakovou sadu EU nebo JP s podobou jména 0 UTF-8, 1 ASCII, 2 MZ-CG1, 3 MZ-CG2.
 */
#ifndef NAME_ENCODING_HPP
#define NAME_ENCODING_HPP

#include "uikit/ui_fonts.h"

namespace tapeui {

/** @brief Nepřekládané názvy voleb ve stejném pořadí jako v mzdisku. Poslední čtyři potřebují písmo Sharp. */
inline const char *const nameEncodings[]={"SharpMZ-EU -> UTF-8","SharpMZ-JP -> UTF-8","SharpMZ-EU -> ASCII","SharpMZ-JP -> ASCII",
    "SharpMZ-EU -> MZ-CG1","SharpMZ-EU -> MZ-CG2","SharpMZ-JP -> MZ-CG1","SharpMZ-JP -> MZ-CG2"};

/** @brief Zjistí počet použitelných voleb. @return 8, bez písma Sharp 4. @pre Písma už jsou načtená. */
inline int nameEncodingCount() { return ui_font_sharp() ? 8 : 4; }

/** @brief Převede uložené hodnoty na pořadí v seznamu.
 * @param japanese Znaková sada JP. @param style Podoba jména 0 až 3.
 * @return Platný index do nameEncodings. Bez písma Sharp se MZ-CG ukáže jako UTF-8, uložené hodnoty se nemění. */
inline int nameEncoding(bool japanese,int style) {
    if (ui_font_sharp() && style>=2) return 2+style+2*japanese;
    return (style==1 ? 2 : 0)+japanese;
}

/** @brief Zapíše volbu ze seznamu. @param choice Index 0 až 7.
 * @param japanese Výsledná znaková sada. @param style Výsledná podoba jména. */
inline void setNameEncoding(int choice,bool &japanese,int &style) {
    japanese=choice<4 ? choice%2 : choice>=6;
    style=choice<4 ? choice/2 : 2+choice%2;
}

}

#endif

/**
 * @file mac_menu.hpp
 * @brief Úprava systémové nabídky, kterou SDL zakládá na macOS.
 */
#pragma once

namespace desktop {
#ifdef __APPLE__
/**
 * @brief Odebere položce Close v nabídce SDL zkratku Cmd+W.
 *
 * SDL předá klávesu programu a potom ji zpracuje ještě nabídka. Cmd+W by tak kromě pásky zavřelo i okno,
 * u hlavního okna celý program. Položka v nabídce zůstává a myší okno zavře dál.
 * @return Počet položek, kterým zkratku odebrala. Nula, když nabídka není nebo už je upravená.
 * @pre Hlavní vlákno po SDL_Init(SDL_INIT_VIDEO), které nabídku zakládá.
 * @post Žádná položka první úrovně podnabídek s akcí performClose: nemá klávesovou zkratku.
 */
int releaseCloseShortcut();
#else
/** @brief Jinde než na macOS SDL nabídku nezakládá. @return Vždy nula, bez vedlejších účinků. */
inline int releaseCloseShortcut() { return 0; }
#endif
}

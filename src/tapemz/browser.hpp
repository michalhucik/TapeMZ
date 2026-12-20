/** @file browser.hpp
 * @brief Společný výběr cest a filtrů formátů pro dokumenty, záznam a dávky. */
#pragma once
#include "preferences.hpp"
#include <SDL3/SDL.h>
#include <functional>

/** @brief Účel výběru určuje filtry a výchozí složku. */
enum class PathMode {
    Read, /**< Jeden nebo více zdrojů. */
    Write, /**< Výstupní soubor. Na přepsání existujícího se dialog zeptá. */
    Create, /**< Jen nový soubor, existující odmítne až zápis. Pro nahrávání, kde by přepsání nešlo vrátit. */
    Folder /**< Existující výstupní adresář. */
};

/** @brief Naplánuje modální výběr na hlavním vlákně.
 * @param mode Druh výběru.
 * @param done Funkce zavolaná právě jednou s vypůjčeným seznamem ukončeným nulou. Argument filter je browserOverwrite,
 * když uživatel potvrdil přepsání existujícího souboru, jinak -1. Zápis bez potvrzení nesmí nic přepsat. Místo seznamu
 * dostane NULL a důvod v SDL_GetError(), když je cíl otevřený v okně nebo má příponu jiného formátu než name.
 * @param context Vlastní volající do provedení done.
 * @param parent Okno vlastníka platné při zadání.
 * @param filters Popisy filtrů SDL, kopírují se při volání. Může být nullptr.
 * @param count Počet filtrů.
 * @param name Výchozí jméno pro čtení či zápis, jinak nullptr.
 * @param folder Počáteční složka mimo historii nebo nullptr pro poslední složku. Řetězec se kopíruje.
 * @param many Povolit výběr více souborů při čtení.
 * @post Obsazený dialog vrátí prázdný výběr. Soubory se nezapisují. */
void choosePath(PathMode mode,SDL_DialogFileCallback done,void *context,SDL_Window *parent,
                const SDL_DialogFileFilter *filters,int count,const char *name,bool many=false,const char *folder=nullptr);

/** @brief Hodnota argumentu filter po potvrzeném přepsání. */
inline constexpr int browserOverwrite=1;

/** @brief Nastaví kontrolu, zda je cíl zápisu otevřený v některém okně. Takový soubor dialog nikdy nevydá.
 * @param opened Dostane absolutní cestu v UTF-8. Prázdná funkce kontrolu vypne.
 * @pre Hlavní vlákno. Objekty zachycené funkcí musí přežít poslední drawBrowser(). */
void guardBrowser(std::function<bool(const std::string &)> opened);

/**
 * @brief Nabídne všechny otvírané formáty i samostatné skupiny podle přípon.
 * @param done Příjemce vypůjčeného seznamu jako u choosePath(), bez uživatelského kontextu.
 * @param parent Vypůjčené okno vlastníka.
 * @param name Výchozí název pro dohledání souboru, jinak prázdný řetězec.
 * @param many Zda přijmout více souborů.
 * @pre Hlavní vlákno GUI, platný příjemce a jméno do návratu.
 * @post Zkopíruje filtry včetně zvukových formátů dostupných v sestavení.
 * Při obsazeném prohlížeči předá ihned prázdný výběr. Soubory nečte.
 * @throws std::bad_alloc Při nedostatku paměti.
 */
void chooseTape(SDL_DialogFileCallback done,SDL_Window *parent,const char *name,bool many);

/** @brief Zpracuje požadavek a předá výsledek na hlavním vlákně uvnitř okna vlastníka.
 * Při otevření se dialog vystředí nad volajícím oknem a omezí podle pracovní plochy
 * jeho monitoru. V režimu jediného viewportu zůstává uvnitř společného okna.
 * Při dalším přesunu zůstává systémovým rodičem viewport vlastníka.
 * Ručně zadaný absolutní název se použije přímo. Relativní název se vyhodnotí vůči otevřené složce.
 * @param prefs Vypůjčené nastavení, přebírá změny záložek po ukončení úpravy jména.
 * Při zavření převezme záložky a polohu rozdělovače i při zrušení.
 * @param cancel Ukončit dialog bez výběru.
 * @post Jen potvrzený neprázdný výběr aktualizuje pracovní složku a historii deseti míst.
 * Zrušení ponechá obě historie i pracovní složky beze změny.
 * @pre Aktivní snímek ImGui. Při zrušení obdrží volající prázdný seznam. */
void drawBrowser(Preferences &prefs,bool cancel);

/** @brief Vrátí true během čekání na výsledek. Volá pouze hlavní vlákno.
 * @return True při aktivním dialogu, jinak false. */
bool browserActive();

/** @brief Zpracuje zkratku i při zaměření jiného panelu stejného dokumentu.
 * @param chord Klávesa včetně modifikátorů ve tvaru ImGuiKeyChord.
 * @pre Aktivní snímek ImGui na hlavním vlákně uvnitř panelu dokumentu.
 * @return True při vyvolání. Neaktivní kořen ani panel pod dotazem či prohlížečem souborů zkratku neregistruje,
 * mezerník a Enter tak zůstanou tlačítkům dotazu.
 * Ctrl+L a Ctrl+F tak zůstanou dostupné pro zadání názvu a filtru v IGFD. */
bool panelShortcut(int chord);

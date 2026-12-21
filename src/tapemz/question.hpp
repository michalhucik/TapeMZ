/** @file question.hpp
 * @brief Dotazy TapeMZ! nad převzatou vrstvou dialogů a společné chování ostatních modálních oken.
 * @details Tlačítka jsou vpravo v pořadí Cancel, vedlejší volba, hlavní volba. Esc je vždy Cancel, Enter platí pro
 * tlačítko s fokusem a červenou volbu sám nikdy nepotvrdí. */
#pragma once
#include <string>
#include <utility>
#include <vector>

namespace question {
/** @brief Zapamatuje stav, ve kterém uživatel stiskl klávesy následujícího snímku.
 * @details ImGui v NewFrame() zpracuje Esc dřív než dialog: zavře rozbalený seznam nebo opustí pole. Bez stavu
 * z předchozího snímku by dialog tentýž stisk vzal také. Po zavření dotazu vrátí viditelnost kurzoru klávesnice,
 * kterou dotaz zapnul, aby šipky patřily zase seznamu. Po výběru souboru a jiných oknech ji nechá být.
 * @pre Hlavní vlákno, existující kontext ImGui, jednou za snímek bezprostředně před ui::NewFrame(). */
void beforeFrame();

/** @brief Zjistí, zda má Esc zavřít právě kreslený dialog.
 * @pre Hlavní vlákno uvnitř modálního okna po beforeFrame().
 * @return True při novém stisku Esc, pokud byl tento dialog nejvýš a nebylo rozepsané pole ani rozbalený seznam.
 * Opakování držené klávesy ani stisk, který dialog otevřel, se nepočítají. */
bool escape();

/** @brief Otevře vlastní modální okno nad oknem, ze kterého se volá, a předá tomu oknu fokus.
 * @details ImGui po zavření modálního okna vrátí fokus oknu, které ho mělo při otevření. Bez předání by to bylo okno,
 * se kterým uživatel pracoval předtím (například zdroj puštěných souborů), a Ctrl+S by po odpovědi mířilo jinam,
 * než kde byl dotaz. Je-li aktivní jiné okno programu, aktivuje i okno systému volajícího, jiné aplikaci popředí
 * nebere (`mzdisk_dlg_focus_host()`).
 * @param title Jméno modálního okna, jako u ImGui::OpenPopup().
 * @pre Hlavní vlákno uvnitř okna, které se ptá. Příští Begin v tomto snímku musí být otevírané modální okno.
 * @post Modální okno je otevřené, fokus ImGui má okno volajícího nebo jeho potomek. */
void open(const char *title);

/** @brief Umístí následující modální okno doprostřed okna, ze kterého se volá.
 * @param width Pevná šířka v pixelech pro okna s výškou podle obsahu, nula ponechá velikost na volajícím.
 * @details Dlouhá cesta se bez pevné šířky v prvním snímku zalomí do úzkého sloupce a okno se vystředí podle jeho výšky.
 * @pre Hlavní vlákno uvnitř okna, které se ptá, těsně před BeginPopupModal().
 * @post Polohu nastaví jen při objevení, uživatel může okno přesunout. */
void place(float width=0);

/** @brief Dá předchozímu tlačítku výchozí fokus a ukáže ho, aby na něj platil Enter i po otevření dialogu myší.
 * @pre Hlavní vlákno uvnitř modálního okna bezprostředně po tlačítku.
 * @post beforeFrame() po zavření všech oken vrátí viditelnost kurzoru klávesnice. */
void defaultChoice();

/** @brief Co uživatel zvolil v patičce okna. */
enum class Footer {
    Wait, /**< Nic. */
    Cancel, /**< Levé tlačítko nebo Esc. */
    Accept /**< Hlavní volba vpravo. */
};

/** @brief Spočítá výšku, kterou si má vnitřní oblast okna nechat pro footer().
 * @param accept Popisek hlavní volby, NULL pro patičku s jediným tlačítkem.
 * @param cancel Popisek levého tlačítka, NULL znamená Cancel.
 * @pre Hlavní vlákno uvnitř okna, s písmem okna a před vnitřní oblastí.
 * @return Výška v pixelech včetně linky, mezer a případného druhého řádku tlačítek. */
float footerHeight(const char *accept,const char *cancel=nullptr);

/** @brief Otevře obsah okna s výškou podle obsahu, aby patička zůstala vidět i v malém okně.
 * @param accept Popisek hlavní volby pro footerHeight().
 * @details Obsah, který se s patičkou do 93 % výšky viewportu nevejde, se posouvá sám.
 * @pre Hlavní vlákno uvnitř modálního okna s pevnou šířkou, před jeho prvním prvkem.
 * @post Volající zavolá ui::EndChild() a potom footer(). */
void beginBody(const char *accept);

/** @brief Nakreslí patičku modálního okna: linka a vpravo tlačítka, hlavní volba poslední.
 * @param accept Přeložený popisek hlavní volby, NULL pro patičku s jediným tlačítkem.
 * @param enabled Hlavní volbu lze použít.
 * @param cancel Přeložený popisek levého tlačítka, NULL znamená Cancel.
 * @param enter Hlavní volbu potvrdí i Enter z textového pole okna.
 * @details Jediné tlačítko s vlastním popiskem (Close, OK) je hlavní volbou a platí pro ně Enter. Jediné
 * tlačítko Cancel přerušuje práci, proto na Enter nereaguje.
 * Když se popisek hlavní volby změní a fokus klávesnice byl na ní, přejde fokus na tlačítko s novým popiskem.
 * @pre Hlavní vlákno uvnitř modálního okna po jeho obsahu. Okno zavírá volající.
 * @return Volba uživatele, Esc podle escape() znamená Cancel. */
Footer footer(const char *accept,bool enabled=true,const char *cancel=nullptr,bool enter=true);

/** @brief Zeptá se před odebráním záznamů, ukáže jejich seznam.
 * @param open Dotaz je otevřený, po odpovědi false.
 * @param items Řádky seznamu v UTF-8.
 * @pre Hlavní vlákno uvnitř okna, které se ptá. Volat každý snímek, dokud je open true.
 * @return True jen ve snímku, kdy uživatel zvolil Remove. Výchozí volba je Cancel. */
bool remove(bool &open,const std::vector<std::string> &items);

/** @brief Zeptá se před novým načtením souboru, které zahodí úpravy a historii.
 * @param open Dotaz je otevřený, po odpovědi false.
 * @param path Cesta k souboru v UTF-8.
 * @pre Hlavní vlákno uvnitř okna, které se ptá. Volat každý snímek, i s open false.
 * @return True jen ve snímku, kdy uživatel zvolil Reload. Výchozí volba je Cancel. */
bool reload(bool &open,const std::string &path);

/** @brief Okno pro přejmenování se současným a novým jménem.
 * @param open Okno je otevřené, po odpovědi false.
 * @param current Současné jméno v UTF-8.
 * @param[in,out] name Editovaný text v UTF-8. @param size Velikost pole name v bajtech, kladná.
 * @param error Přeložený důvod, proč jméno nejde použít, nebo prázdný text.
 * @param warning Přeložené upozornění na přepsaná data, nebo prázdný text. S ním je potvrzení červené a Enter neplatí.
 * @pre Hlavní vlákno uvnitř okna, které se ptá. Volat každý snímek, i s open false.
 * @return True jen ve snímku potvrzení. Enter v poli potvrzuje, a když nesmí, zůstane pole aktivní. Esc mimo rozepsané pole ruší. */
bool rename(bool &open,const std::string &current,char *name,size_t size,const std::string &error,const std::string &warning);

/** @brief Odpověď na dotaz, co s původním souborem, který mezitím změnil jiný program. */
enum class Changed {
    Wait, /**< Uživatel ještě nerozhodl, nebo dotaz není otevřený. */
    Cancel, /**< Neukládat, úpravy zůstanou v okně. */
    SaveAs, /**< Uložit pod jiným jménem. */
    Overwrite /**< Zahodit cizí změnu a přepsat soubor. */
};

/** @brief Zeptá se, co se souborem změněným na disku.
 * @param open Dotaz je otevřený, po odpovědi false.
 * @param path Cesta k souboru v UTF-8.
 * @pre Hlavní vlákno uvnitř okna, které se ptá. Volat každý snímek, i s open false.
 * @return Odpověď uživatele. Enter i Esc znamenají Cancel, Overwrite jde zvolit až po krátké pauze. */
Changed changed(bool &open,const std::string &path);

/** @brief Odpověď na dotaz, co s neuloženými změnami. */
enum class Unsaved {
    Wait, /**< Uživatel ještě nerozhodl. */
    Cancel, /**< Pokračovat v práci, nic se nemění. */
    Discard, /**< Pokračovat bez uložení. */
    Save /**< Nejdřív uložit. */
};

/** @brief Vykreslí jediný dotaz na všechny neuložené pásky při ukončení programu.
 * @param open False dotaz zavře bez odpovědi.
 * @param tapes Jména pásek v UTF-8, s open true neprázdný seznam.
 * @pre Hlavní vlákno uvnitř okna, které se ptá. Volat každý snímek, i s open false.
 * @post Po rozhodnutí je dialog zavřený. Pásky nemění, rozhodnutí provádí volající.
 * @return Odpověď uživatele, Enter znamená Save a Esc Cancel. */
Unsaved exit(bool open,const std::vector<std::string> &tapes);

/** @brief Zeptá se na neuložené změny před zavřením jedné pásky.
 * @param open False dotaz zavře bez odpovědi.
 * @param text Přeložený text dotazu, nové řádky jsou dovolené.
 * @pre Hlavní vlákno uvnitř okna, které se ptá. Volat každý snímek, i s open false.
 * @post Po rozhodnutí je dialog zavřený, uložení provádí volající.
 * @return Odpověď uživatele, Enter znamená Save a Esc Cancel. */
Unsaved close(bool open,const std::string &text);

/** @brief Odpověď na dotaz, co s hodnotami rozepsanými v panelu Edit nebo Hexdump. */
enum class Draft {
    Wait, /**< Uživatel ještě nerozhodl. */
    Cancel, /**< Nechat hodnoty rozepsané a příkaz neprovést. */
    Discard, /**< Hodnoty zahodit a pokračovat. */
    Apply /**< Hodnoty nejdřív použít. */
};

/** @brief Zeptá se, než příkaz zahodí hodnoty rozepsané v panelu Edit.
 * @param text Přeložené vysvětlení, proč se program ptá.
 * @param apply Nabídnout i použití hodnot, je pak výchozí volbou. Jinak je výchozí Cancel.
 * @pre Hlavní vlákno uvnitř okna, které se ptá. Volat každý snímek, dokud se vrací Wait.
 * @post Po rozhodnutí je dialog zavřený. Hodnoty ani pásku nemění.
 * @return Odpověď uživatele, Esc znamená Cancel. */
Draft unapplied(const char *text,bool apply);

/** @brief Zeptá se, co s bajty změněnými v Hexdumpu, které ještě nejsou v pásce.
 * @param text Přeložené vysvětlení, proč se program ptá.
 * @param write Nabídnout i zápis do pásky, je pak výchozí volbou. Jinak je výchozí Cancel.
 * @pre Hlavní vlákno uvnitř okna, které se ptá. Volat každý snímek, dokud se vrací Wait.
 * @post Po rozhodnutí je dialog zavřený. Bajty ani pásku nemění.
 * @return Odpověď uživatele, Apply znamená zapsat a Esc Cancel. */
Draft unwritten(const char *text,bool write);
}

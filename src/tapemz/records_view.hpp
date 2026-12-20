/**
 * @file records_view.hpp
 * @brief Panel Records: seznam záznamů, přetahování, dotaz na odebrání a lišta polohy v souboru.
 */
#pragma once
#include "tape_session.hpp"

/** @brief Přijme přetažení na řádek nebo spodní lištu. Na stejné pásce vyznačí hranici přesunu.
 * @param t Cílová relace, zůstává živá do konce snímku.
 * @param after Fyzický řádek nebo počet položek pro připojení.
 * @pre Hlavní vlákno v aktivním okně. Během převodu a u zvuku či binárních dat cíl odmítne.
 * @post Jen doručená položka vyplní požadavek. Ctrl při puštění z jiné pásky znamená přesun,
 * na vlastní pásce nic. Index pásky se zatím nemění. */
void entryTarget(Tape &t,unsigned after);

/**
 * @brief Před odebráním ukáže fyzické pořadí, popis a velikost označených záznamů.
 * @param t Živý dokument s filtrovaným neprázdným seznamem a aktuálním výběrem.
 * @pre Hlavní vlákno po obsahu panelu Records nebo Edit, mimo tabulku.
 * @post Potvrzení nastaví confirmRemove pro zpracování po vykreslení dokumentu.
 * Escape ani zrušení nemění výběr či historii. Dialog nezapisuje na disk.
 */
void confirmRemoval(Tape &t);

/**
 * @brief Vykreslí filtrovaný a volitelně seřazený seznam. U upravitelných záznamů obslouží skupiny, schránku a kontextové nabídky.
 * @param t Živá relace v aktivním snímku ImGui na hlavním vlákně. Klik mění výběr, Enter otevře Hex.
 * Dvojklik bez modifikátorů uloží program z MZF a MZT do souboru, u bloků a v přehledu potíží otevře Hex.
 * @details V přehledu potíží dvojklik označí diagnostický rozsah místo názvu.
 * Při dostatku místa ukáže i první průchod blokem na připravené trase.
 * Upravitelné řádky lze přepnout jednotlivě nebo přes záhlaví pro všechny viditelné záznamy.
 * Pruh vlevo značí aktivní řádek, pozadí a zaškrtnutí výběr. Po otevření pásky není vybráno nic.
 * @post Po změně filtru zůstane vybrané jen to, co je dál vidět. Vložení se odloží, chybu kopie uloží relace.
 */
void records(Tape &t);

/**
 * @brief Zobrazí polohu v souboru, navigaci podle seřazeného výřezu a počty položek.
 * @param t Živý dokument. Kliknutí do mapy vybere položku podle bajtu.
 * @post U prázdného kontejneru jsou navigační tlačítka vypnutá.
 */
void position_bar(Tape &t);

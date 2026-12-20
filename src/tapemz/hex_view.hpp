/**
 * @file hex_view.hpp
 * @brief Panel Hexdump: výpis bajtů, hledání, výběr a kopírování.
 */
#pragma once
#include "tape_session.hpp"

/** @brief Kde jsou podrobnosti k výpisu. */
enum class HexDetails {
    None, /**< Otevírá je lišta okna, vlastní tlačítko výpis nemá. */
    Popup, /**< Vedle výpisu se nevejdou, tlačítko vyžádá samostatné okno v Tape::openDetails. */
    Side /**< Inspektor vedle výpisu, tlačítko ho přepíná. */
};

/**
 * @brief Zobrazí bajty v hex a ASCII. Kliknutí v obou polích nastaví kurzor a výběr ke kopírování.
 * Výpis vykresluje nejvýše 256 KiB najednou kvůli přesnosti souřadnic. Hledání, výběr
 * i klávesový kurzor pracují přes hranice stránek s absolutními adresami.
 * V nízkém okně se při přechodu na výsledek odhalí i vnořený posuvný výpis.
 * Enter nebo odchod z upraveného pole potvrdí adresu. Escape úpravu zruší.
 * Vodorovný posuv dat sdílí také záhlaví. Klepnutí do ASCII zachová polohu výřezu.
 * Šipky a tažení dovolují označit souvislý rozsah. Ctrl+C přenese nejvýše 64 MiB hex textu.
 * V hex režimu jeden otazník zastupuje jedinou čtveřici bitů. Textové režimy jej hledají doslova.
 * Po přechodu z editoru ověří meze TLV a označí celou položku včetně značky a délky.
 * U položky s hlavičkou MZF lze označit všech 17 bajtů názvu včetně výplně bez převodu znakové sady.
 * Ctrl+PgUp a Ctrl+PgDn přejdou na předchozí a další položku pásky, filtr seznamu na to nemá vliv.
 * Po stisku Edit jde data záznamů přepisovat číslicemi nebo po Tab znaky zvolené sady. Změněné bajty jsou
 * podtržené, zamčené šedé s důvodem nad výpisem. Do pásky se dostanou až po Write jako jeden krok historie.
 * @param t Otevřený dokument. Volba rozsahu obnoví počátek výpisu, v úpravách kurzor zůstane.
 * @param details Umístění inspektoru určené šířkou okna.
 * @pre Hlavní vlákno ImGui, hlavičky dokumentu odkazují do aktuálního pole bajtů.
 * @post Zápis ani ukončení úprav neprovede, vyžádá je v hexEdit.requested a hexLeave.
 * Prázdný kontejner vždy zobrazí vlastní hlavičku. Při přechodu z přehledu
 * potíží se rozsah určí vždy z aktuální revize, pouze uvnitř zvoleného výřezu.
 */
void hexdump(Tape &t,HexDetails details);

/** @brief Ohlídá bajty změněné v Hexdumpu před odchodem z panelu a před ukončením úprav.
 * @details Když mezitím něco přepnulo panel, vrátí Hexdump a zeptá se. Po zápisu nebo zahození změn přejde na
 * požadovaný panel. Režim úprav mimo Hexdump vždy skončí.
 * @param t Otevřený dokument.
 * @pre Hlavní vlákno uvnitř okna pásky, každý snímek těsně před výběrem kresleného panelu. */
void hexGuard(Tape &t);

/** @brief Nakreslí do inspektoru hodnoty bajtu pod kurzorem a volbu znakové sady výpisu.
 * @details U výběru ukazuje jeho aktivní konec, změněný bajt ještě před zápisem.
 * @param t Dokument s otevřeným Hexdumpem.
 * @pre Hlavní vlákno uvnitř inspektoru. */
void hexInspector(Tape &t);

/** @brief Zjistí, zda některý výpis v tomto snímku přijímá znaky, a příznak vynuluje.
 * @pre Hlavní vlákno po vykreslení všech oken.
 * @return True, když má být zapnutý textový vstup SDL. */
bool hexTextWanted();

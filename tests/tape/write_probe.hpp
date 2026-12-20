/**
 * @file write_probe.hpp
 * @brief Kontrolní bod zápisu určený výhradně testovacím programům.
 */
#pragma once
#include <cstdio>
#include <filesystem>
#include <string>

/**
 * @brief Po dokončení úseku umožní testu zastavit zápis před zveřejněním.
 * @param path Vypůjčená cesta cíle v UTF-8 bez přípony dočasného souboru.
 * @param file Vypůjčený otevřený proud pracovního souboru. Test jej nezavírá.
 * @param written Počet dosud předaných bajtů od začátku souboru.
 * @pre Synchronní běh testu, jediný zapisovatel. Vypnutá sonda nemá účinky.
 * @post Aktivní sonda může pozastavit test nebo navodit chybu dalšího zápisu.
 * Při selhání synchronizace musí test skončit neúspěchem.
 */
void tapeWriteCheckpoint(const std::string &path,std::FILE *file,std::size_t written);

#ifdef TAPEMZ_TEST_PUBLISH
/** @brief Zastaví testovací zápis těsně před zveřejněním ověřeného souboru.
 * @pre Synchronní běh testu, pracovní soubor je uzavřen a porovnán.
 * @post Aktivní sonda nastaví příznak zrušení volajícího, vypnutá nemění stav.
 * Neotevírá soubory a neselhává. */
void tapePublishCheckpoint() noexcept;

/** @brief Nahradí systémové zveřejnění souboru vynucenou chybou.
 * @param target Vypůjčená cesta cíle.
 * @param attempt Nula pro první operaci, jedna pro náhradní cestu po jejím selhání.
 * @pre Synchronní běh testu, pracovní soubor je uzavřen a porovnán.
 * @post Aktivní sonda smí cíl odstranit, aby napodobila přerušenou výměnu. Pracovní soubor nemění.
 * @return Nula pro skutečnou operaci, jinak číslo chyby systému (Win32, jinde errno). */
int tapePublishFault(const std::filesystem::path &target,int attempt) noexcept;
#endif

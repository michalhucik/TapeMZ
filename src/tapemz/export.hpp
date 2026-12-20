/**
 * @file export.hpp
 * @brief Ověřené vytvoření souboru, uložení změn do původního obrazu a potvrzené přepsání.
 */
#pragma once
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

/** @brief Důvod neúspěšného zápisu pro srozumitelnou hlášku. */
struct WriteFailure {
    /** @brief Co zápisu zabránilo. */
    enum class Reason {
        None, /**< Zápis uspěl, nebo byl vstup prázdný. */
        Cancelled, /**< Zrušeno volajícím. */
        Occupied, /**< Pracovní soubor už existuje: zbytek přerušeného zápisu, nebo souběžný zápis jiné instance. */
        Exists, /**< Nový cíl už existuje. */
        Missing, /**< Nahrazovaný originál na disku není. */
        Changed, /**< Originál má jiný obsah než při posledním načtení nebo uložení. */
        Linked, /**< Originál je odkaz, má další pevné odkazy nebo není běžný soubor. */
        System, /**< Chyba systému, popis je v system. */
        Detached /**< Originál při výměně zmizel, nový obsah zůstal v souboru file. */
    };
    Reason reason=Reason::None; /**< Druh chyby. */
    std::string file; /**< Soubor v UTF-8, kterého se důvod týká. Vyplněný u Occupied a Detached. */
    std::string system; /**< Popis chyby od systému v UTF-8, může být prázdný. */
};

/**
 * @brief Zapíše do sousedního pracovního souboru, porovná bajty a zveřejní výsledek.
 * @param path Nová cílová cesta v UTF-8.
 * @param data Již ověřená data výstupu, po dobu volání se nesmí měnit.
 * @param cancel Volitelná žádost o zrušení, kontrolovaná mezi úseky a před zveřejněním.
 * @param done Volitelný počet zapsaných a ověřených bajtů dohromady, až dvojnásobek velikosti.
 * @param[out] failure Volitelný důvod neúspěchu, při úspěchu None.
 * @return true po vytvoření cíle, false při kolizi, zrušení, prázdném vstupu či chybě I/O.
 * @post Existující cíl se nemění. Při chybě úklidu může zbýt soubor .tapemz-part. Cizí soubor toho jména se nemaže.
 * @pre Volající zajistí stabilní adresář a platné UTF-8.
 * Na POSIX bez pevných odkazů (FAT, exFAT) se cíl nejdřív výhradně založí prázdný a pak nahradí. Pád mezi oběma kroky
 * může nechat prázdný cíl vedle úplného pracovního souboru.
 */
bool save_new_file(const std::string &path, const std::vector<uint8_t> &data,
                   const std::atomic<bool> *cancel=nullptr,std::atomic<size_t> *done=nullptr,
                   WriteFailure *failure=nullptr);

/**
 * @brief Po ověření zápisu nahradí běžný soubor se shodným otiskem SHA-256.
 * @param path Existující cesta UTF-8 bez symbolických nebo dalších pevných odkazů.
 * @param data Nový obsah vypůjčený do návratu.
 * @param expected Neprázdný otisk poslední načtené nebo uložené verze.
 * @param cancel Volitelná žádost o zrušení před zveřejněním.
 * @param done Volitelný součet zapsaných a ověřených bajtů.
 * @pre Volající zajistí stabilní adresář a vyloučí souběžný zápis mezi
 * poslední kontrolou a přejmenováním. Ověření otisku není zámek.
 * @param[out] failure Volitelný důvod neúspěchu, při úspěchu None.
 * @return True po nahrazení, false při neshodě, zrušení nebo chybě I/O.
 * @post Nový obsah je před výměnou zapsaný na disk. Při neúspěchu se pokusí odstranit vlastní pracovní soubor.
 * Výjimkou je Detached: originál už neexistuje, pracovní soubor proto zůstane.
 * Pracovní soubor má pevné jméno, aby se dvě instance nemohly při náhradě téhož originálu překrýt.
 */
bool replace_tape_file(const std::string &path,const std::vector<uint8_t> &data,
                       const std::string &expected,const std::atomic<bool> *cancel=nullptr,
                       std::atomic<size_t> *done=nullptr,WriteFailure *failure=nullptr);

/**
 * @brief Po ověření zápisu nahradí soubor bez ohledu na jeho obsah, chybějící založí.
 * @param path Cesta UTF-8 ve stabilním adresáři, bez symbolických nebo dalších pevných odkazů.
 * @param data Nový obsah vypůjčený do návratu.
 * @param cancel Volitelná žádost o zrušení před zveřejněním.
 * @param done Volitelný součet zapsaných a ověřených bajtů.
 * @param[out] failure Volitelný důvod neúspěchu, při úspěchu None.
 * @pre Uživatel přepsání právě potvrdil a soubor není otevřený jako jiný dokument. Ani jedno se tu neověřuje.
 * @return True po nahrazení nebo založení, jinak false a původní soubor beze změny.
 * @post Pracovní soubor a důvod Detached jako u replace_tape_file().
 */
bool overwrite_file(const std::string &path,const std::vector<uint8_t> &data,
                    const std::atomic<bool> *cancel=nullptr,std::atomic<size_t> *done=nullptr,
                    WriteFailure *failure=nullptr);

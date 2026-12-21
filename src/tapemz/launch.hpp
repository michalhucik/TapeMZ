/**
 * @file launch.hpp
 * @brief Předání cest mezi procesy TapeMZ! se stejnou složkou nastavení a cesta ke spuštěnému programu.
 */
#pragma once
#include "instance_link.h"
#include <deque>
#include <string>
#include <vector>

/**
 * @brief Cesta ke spuštěnému programu pro další instanci.
 * V balíku .app na macOS vrací SDL_GetBasePath() složku se zdroji, program proto určí systém.
 * Jinde je to soubor tapemz (ve Windows s příponou .exe) ve složce SDL_GetBasePath().
 * @pre Hlavní vlákno.
 * @return Vlastní cesta v UTF-8, prázdný řetězec při chybě. Existenci souboru neověřuje.
 * @throws std::bad_alloc Při nedostatku paměti.
 */
std::string programPath();

/**
 * @brief Vlastník spojení a fronty převzatých požadavků v hlavním vlákně.
 * Identita objektu se za běhu nemění. Zpětné volání může přijít i v obsluze
 * okenní zprávy. Pouze zařazuje data, nesmí volat GUI ani otevírat soubory.
 * Fronta drží nejvýše 1024 požadavků a 4 MiB zpráv. Prázdná cesta znamená okno.
 */
class LaunchInbox {
    st_TAPEMZ_INSTANCE *link=nullptr; /**< Vlastní spojení vedoucího, jinak nullptr. */
    std::deque<std::vector<std::string>> batches; /**< Zprávy v pořadí přijetí, každá obsahuje alespoň jeden požadavek. */
    size_t cursor=0; /**< Pořadí další položky první zprávy nebo nula pro prázdnou frontu. */
    size_t pending=0; /**< Počet dosud nepřevzatých položek. */
    size_t bytes=0; /**< Zbývající bajty cest a značky dosud nedokončených zpráv. */
    bool fresh=false; /**< Od posledního arrived() přibyl požadavek. */
    const bool *exiting=nullptr; /**< Vypůjčený příznak ukončení platný po dobu spojení. */

    /** @brief Ověří celou zprávu a vloží ji do fronty jediným krokem.
     * @param data Vypůjčená zpráva se značkou verze a nulou ukončenými absolutními cestami UTF-8.
     * @param size Velikost zprávy v bajtech.
     * @param user Živý objekt LaunchInbox, předaný při otevření spojení.
     * @pre Hlavní vlákno, data jsou přístupná po dobu volání.
     * @return True po zařazení. Při ukončování, chybě formátu, limitu nebo nedostatku paměti
     * vrací false a fronta se nemění. */
    static bool receive(const void *data,size_t size,void *user) noexcept;
public:
    /** @brief Vytvoří prázdnou frontu bez spojení. Nevyžaduje SDL. */
    LaunchInbox()=default;
    /** @brief Kopie není přípustná, vazba na obsluhu zpráv používá adresu objektu. */
    LaunchInbox(const LaunchInbox &)=delete;
    /** @brief Vlastnictví aktivního spojení nelze přepsat přiřazením. */
    LaunchInbox &operator=(const LaunchInbox &)=delete;
    /** @brief Uvolní spojení i frontu v hlavním vlákně. Nehlásí chyby úklidu. */
    ~LaunchInbox() { tapemz_instance_close(link); }

    /** @brief Zkusí převzít roli příjemce nebo předat cesty běžícímu procesu.
     * @param profile Absolutní cesta k souboru nastavení v UTF-8.
     * @param independent Zákaz předání, i když už jiný proces přijímá zprávy.
     * @param count Počet cest, nula žádá otevření prázdného okna.
     * @param paths Vypůjčené cesty UTF-8, platné do návratu.
     * @param stopping Stav ukončení hlavní smyčky, musí přežít tento objekt.
     * @pre Volá se jednou v hlavním vlákně před vytvořením hlavního okna.
     * @return True po potvrzení příjemcem. Při false má proces pokračovat místně,
     * a to i při nedostupném spojení, překročení limitu nebo chybě převodu cest. */
    bool forward(const std::string &profile,bool independent,int count,char **paths,const bool &stopping);

    /** @brief Na POSIX obslouží čekající spojení. Na Windows ponechá WM_COPYDATA smyčce SDL.
     * Filtrovaný PeekMessage pro skryté okno před SDL vede po několika sekundách
     * nečinnosti k tomu, že Windows označí i viditelná okna za neodpovídající.
     * @pre Hlavní vlákno, které v každém snímku volá SDL_PollEvent až do vyčerpání událostí.
     * @post Na POSIX může přibýt platná zpráva, chybná se zahodí. Na Windows bez účinku. */
    void poll() {
#ifndef _WIN32
        tapemz_instance_poll(link);
#endif
    }

    /** @brief Zařadí soubor, který systém předal programu bez okna (v macOS puštěný na ikonu).
     * Čeká ve stejné frontě jako soubory od dalších instancí, tedy i pod otevřeným dotazem.
     * Na rozdíl od nich se přijme i během dotazu při ukončení, po jeho zrušení se otevře.
     * @param path Vypůjčená absolutní cesta v UTF-8.
     * @pre Hlavní vlákno. Spojení s jinou instancí není potřeba.
     * @return True po zařazení. False pro nullptr, neplatnou cestu, překročený limit fronty
     * nebo nedostatek paměti, fronta se pak nemění. */
    bool add(const char *path) noexcept;

    /** @brief Vyjme nejstarší požadavek bez otevření souboru.
     * @param path Při úspěchu získá vlastní cestu nebo prázdný řetězec pro nové okno.
     * @pre Hlavní vlákno mimo obsluhu zpráv.
     * @return True po převzetí. Při prázdné frontě vrátí false a výstup nemění. */
    bool take(std::string &path);

    /** @brief Zjistí, zda od posledního volání přibyl požadavek zvenku, a příznak smaže.
     * @details Slouží k jednorázovému upozornění: požadavek pod otevřeným dotazem čeká a okno s dotazem se má ukázat.
     * @pre Hlavní vlákno mimo obsluhu zpráv.
     * @return True právě jednou po každé přijaté zprávě nebo add(), jinak false. */
    bool arrived() noexcept {
        const bool was=fresh;
        fresh=false;
        return was;
    }
};

/**
 * @file instance_link.h
 * @brief Jeden běžící program na adresář nastavení: volba vedoucího procesu a předání zprávy.
 *
 * Vedoucí je první proces nad daným adresářem nastavení; drží zámek, který
 * systém uvolní i po pádu, a přijímá zprávy ostatních. Bez SDL a ImGui, bez
 * vláken.
 *
 * - Windows: pojmenovaný mutex a skryté okno, zpráva `WM_COPYDATA`.
 * - Jinde: `tapemz.lock` (flock()) a soket `tapemz.sock` v adresáři nastavení.
 *
 * @details Převzato z mzdisku, změna 189b2a45. TapeMZ! používá vlastní jména i značku zprávy.
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#ifndef TAPEMZ_INSTANCE_LINK_H
/** @brief Brání opakovanému vložení rozhraní v jedné jednotce překladu. */
#define TAPEMZ_INSTANCE_LINK_H

/** @brief Horní mez délky jedné zprávy včetně signatury a oddělovačů. */
#define TAPEMZ_LAUNCH_MSG_MAX (4u * 1024u * 1024u)

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif


/** @brief Jak dlouho spouštěný proces čeká na odpověď běžícího programu (ms). */
#define TAPEMZ_INSTANCE_TIMEOUT_MS 8000

/** @brief Jak dlouho odesílatel hledá příjem vedoucího, který právě vzniká nebo končí (ms). */
#define TAPEMZ_INSTANCE_FIND_MS 1000


/** @brief Spojení vedoucího procesu (neprůhledné, vlastní ho volající). */
typedef struct st_TAPEMZ_INSTANCE st_TAPEMZ_INSTANCE;


/** @brief Výsledek tapemz_instance_open(). */
typedef enum en_TAPEMZ_INSTANCE_ROLE {
    TAPEMZ_INSTANCE_LEADER = 0,     /**< Tento proces je vedoucí a přijímá zprávy. */
    TAPEMZ_INSTANCE_OTHER,          /**< Vedoucí už běží jinde. */
    TAPEMZ_INSTANCE_UNAVAILABLE     /**< Zámek nebo příjem nejde založit: procesy o sobě nevědí. */
} en_TAPEMZ_INSTANCE_ROLE;


/**
 * @brief Příjem zprávy ve vedoucím procesu.
 *
 * Volá se z tapemz_instance_poll(), na Windows i při výběru zpráv okna, vždy
 * ve vlákně, které spojení založilo. Nesmí otevírat dialog ani čekat:
 * odesílatel na návrat čeká.
 *
 * @param data Zpráva (platí jen během volání).
 * @param size Délka v bajtech.
 * @param user Ukazatel z tapemz_instance_open().
 * @return true = zpráva přijatá (odesílatel skončí), false = odmítnutá.
 */
typedef bool ( *tapemz_instance_message_cb_t ) ( const void *data, size_t size, void *user );


/**
 * @brief Pokusí se stát vedoucím procesem adresáře nastavení.
 * @param config_dir Absolutní cesta adresáře (UTF-8).
 * @param cb         Příjem zpráv.
 * @param user       Ukazatel pro @p cb; musí žít do tapemz_instance_close().
 * @param link       Spojení, jen při TAPEMZ_INSTANCE_LEADER, jinak NULL; zavírá tapemz_instance_close().
 * @return en_TAPEMZ_INSTANCE_ROLE.
 * @pre Na Windows vlákno, které pak vybírá zprávy oken.
 */
extern en_TAPEMZ_INSTANCE_ROLE tapemz_instance_open ( const char *config_dir, tapemz_instance_message_cb_t cb, void *user,
                                                      st_TAPEMZ_INSTANCE **link );

/**
 * @brief Pošle zprávu vedoucímu procesu a počká na přijetí.
 *
 * Když příjem vedoucího do TAPEMZ_INSTANCE_FIND_MS nenajde (vedoucí mezitím
 * skončil), vrátí false a volající má zkusit tapemz_instance_open() znovu. Na
 * Windows předá vedoucímu právo přenést své okno do popředí.
 *
 * @param config_dir Absolutní cesta adresáře (UTF-8), stejná jako u vedoucího.
 * @param data       Zpráva.
 * @param size       Délka v bajtech (> 0).
 * @param timeout_ms Nejdelší čekání na odpověď v ms.
 * @return true, když ji vedoucí přijal. Po false vypršením času ji vedoucí může zpracovat později.
 */
extern bool tapemz_instance_send ( const char *config_dir, const void *data, size_t size, int timeout_ms );

/**
 * @brief Vyřídí čekající zprávy; volá se každý průchod hlavní smyčkou.
 * @param link Spojení; NULL = nic.
 * @note Na POSIX vyřídí nejvýš jedno spojení a na zprávu, kterou odesílatel nedopoví, čeká nejvýš 0,25 s.
 */
extern void tapemz_instance_poll ( st_TAPEMZ_INSTANCE *link );

/**
 * @brief Zruší spojení; další spuštěný proces se stane vedoucím.
 * @param link Spojení; NULL = nic.
 */
extern void tapemz_instance_close ( st_TAPEMZ_INSTANCE *link );


#ifdef __cplusplus
}
#endif

#endif /* TAPEMZ_INSTANCE_LINK_H */

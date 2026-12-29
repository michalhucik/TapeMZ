/**
 * @file recorder.hpp
 * @brief Digitalizace kazety přes vybrané nahrávací zařízení SDL3, s linkou od počítače jako výchozím vstupem.
 */
#pragma once
#include "audio_line.hpp"
#include <SDL3/SDL.h>
#include <atomic>
#include <future>
#include <cstdio>
#include <string>
#include <vector>

/**
 * @brief Stav jediného záznamu PCM16.
 * @invariant Konfigurace je neměnná po dobu práce vlákna. Zařízení vlastní
 * pouze pracovní vlákno. GUI čte počítadla atomicky a výsledek až po dokončení.
 * S relací drží linku od otevření dialogu do jeho zavření a od begin() do poll(). Sonda a pracovní vlákno
 * neplní měřidlo zároveň. Bez relace záznam funguje, dialog jen nemá měřidlo, příposlech ani vstup linky.
 */
struct Recorder {
#ifdef TAPEMZ_RECORDER_TEST
    /** @brief Pouze testovací náhrada fwrite pro vzorky. NULL zachová skutečný zápis.
     * Funkce se nastaví před begin(), musí zůstat platná do poll() a dodržet kontrakt fwrite.
     * Hlavičky i oprava konce souboru nadále používají standardní knihovnu. */
    decltype(&std::fwrite) testWrite=nullptr;
    /** @brief Volitelná příprava řídkého souboru v testu. Synchronně převezme vypůjčený
     * proud a mez rámců. Vrátí počet simulovaných rámců menší než mez, při chybě mez.
     * Funkce zůstane platná od begin() do poll(), soubor nezavře. */
    unsigned (*testPrefix)(FILE *,unsigned)=nullptr;
#endif
    audio::Session *session = nullptr; /**< Vypůjčená relace linky nebo NULL. Musí přežít rekordér. */
    SDL_AudioDeviceID device = SDL_AUDIO_DEVICE_DEFAULT_RECORDING; /**< Požadovaný vstup, 0 pro vybraný a nedostupný. */
    bool invert = false; /**< Obrátit polaritu ukládaných vzorků. Otevření dialogu nastaví podle linky, za záznamu se nemění. */
    unsigned rate = 48000; /**< Vzorkovací frekvence výstupního PCM v Hz. */
    unsigned channels = 1; /**< Počet kanálů zapisovaného PCM. */
    std::atomic<unsigned> frames{0}; /**< Počet uložených rámců. */
    std::atomic<uint64_t> available{0}; /**< Poslední známé volné místo na disku, nula při nedostupnosti. */
    std::atomic<unsigned> actualRate{0}; /**< Vzorkovací frekvence zařízení před převodem v Hz. */
    std::atomic<unsigned> actualChannels{0}; /**< Počet kanálů zařízení před převodem. */
    std::atomic<SDL_AudioDeviceID> logical{0}; /**< ID otevřeného proudu pro události odpojení. */
    std::atomic<bool> stop{false}; /**< Žádost o ukončení záznamu. */
    std::atomic<bool> disconnected{false}; /**< Zjištěné odpojení zařízení. */
    std::string path; /**< Vybraná cesta UTF-8, nemění se při záznamu. */
    std::string error; /**< Chyba spuštění nebo dokončeného záznamu. */
    std::future<std::string> job; /**< Prázdné mimo aktivní nebo dokončovaný záznam. */

    /**
     * @brief Zjistí počet úplných rámců v neuzavřeném WAV s jednoduchou hlavičkou PCM16.
     * @details Odmítá úplný RIFF s dalšími chunky za daty. U větších souborů se používá výběr rozsahu.
     * @param data Původní neměnný soubor do 128 MiB.
     * @param[out] copy Pokud není NULL, obdrží při úspěchu opravenou kopii bez neúplného rámce.
     * @return Počet použitelných rámců, nula při jiném formátu, správných délkách či neplatné hlavičce.
     * @pre Použít jen pro soubory bez dodatečných chunků za daty. Zdroj zůstává nezměněný.
     */
    static unsigned recover(const std::vector<uint8_t> &data,std::vector<uint8_t> *copy=nullptr);

    /** @brief Požádá o zastavení, počká na uzavření souboru a uvolní linku. Běžící záznam musí skončit před SDL_Quit(). */
    ~Recorder();

    /**
     * @brief Předá odpojení vybraného vstupu pracovnímu vláknu.
     * @param event Vypůjčená událost z fronty SDL platná během volání.
     * @pre Volá hlavní vlákno mimo změnu konfigurace a před ukončením SDL.
     * @post U běžící úlohy nastaví disconnected při odebrání jejího logického
     * vstupu nebo vybraného fyzického zařízení. Ostatní události ignoruje.
     * Nečeká na ukončení zápisu, výsledek převezme poll().
     */
    void handleEvent(const SDL_Event &event);

    /**
     * @brief Spustí záznam až po výslovném výběru zařízení a nového souboru.
     * @param filename Neobsazená cílová cesta UTF-8.
     * @pre Na vlákně GUI po inicializaci SDL_AUDIO.
     * @post Aktivní úlohu nepřeruší. Při chybě spuštění je popis v error, soubor nevznikne a linka nezůstane zabraná.
     * Po spuštění drží linku tento objekt, sonda je zavřená, měřidlo vynulované a příposlech podle
     * session->monitorWanted běží ve formátu záznamu. Obsazenou linku odmítne a cizí sondu nechá být.
     */
    void begin(const std::string &filename);

    /**
     * @brief Zavře sondu a příposlech dialogu, uvolní linku a zahodí hlášení.
     * @pre Volá hlavní vlákno při každém zavření dialogu bez záznamu.
     * @post Příští draw() znovu předvolí vstup a polaritu linky. Bez nastaveného vstupu linky
     * zůstane poslední zdroj. Běžící záznam a cizího vlastníka linky neovlivní.
     */
    void closeDialog();

    /**
     * @brief Zapne nebo vypne příposlech vstupu.
     * @param wanted Požadovaný stav, zapamatuje se v relaci pro celý program.
     * @details Nad linkou jiného vlastníka jde příposlech jen vypnout. Odmítnuté zapnutí záznam nezastaví,
     * důvod ukáže dialog. Bez otevřeného vstupu se jen zapamatuje přání. Bez relace nedělá nic.
     * @pre Volá hlavní vlákno.
     */
    void setMonitoring(bool wanted);

    /**
     * @brief Převezme dokončené vlákno bez čekání.
     * @return true právě jednou po dokončení, včetně chyb v error.
     * @pre Volat na vlákně GUI. Při úspěchu je soubor uzavřen a připraven ke čtení.
     * @post S návratem true je příposlech zastavený, linka volná a dialog se bere jako zavřený.
     */
    bool poll();

    /**
     * @brief Zobrazí konfiguraci a měřidla uvnitř modálního panelu ImGui.
     * @return true při žádosti o dialog s cílem nové nahrávky.
     * @pre Volat každý snímek otevřeného dialogu na vlákně GUI. Každé zavření bez záznamu oznamuje closeDialog().
     * @details První volání načte zdroje a předvolí vstup a polaritu linky. S relací a volnou linkou otevře
     * sondu vybraného zdroje. Chybějící zdroj zůstane vybraný a záznam nejde spustit.
     */
    bool draw();

private:
    std::vector<audio::Device> inputs; /**< Naposledy nalezená zařízení, první je výchozí vstup systému. */
    audio::Endpoint source; /**< Zdroj vybraný v dialogu, nenastaveno znamená výchozí vstup systému. */
    bool lineSource = false; /**< Zdroj se při posledním otevření dialogu předvolil podle linky. */
    std::string notice; /**< Přeložená potíž sondy nebo příposlechu. Záznam nezastavuje. */
    bool refused = false; /**< V error je odmítnutí obsazené linky, po jejím uvolnění zmizí. */
    bool shown = false; /**< Dialog je otevřený. */
    bool watched = false; /**< Sonda se pro watchedDevice a watchedInvert už otevírala, i neúspěšně. */
    SDL_AudioDeviceID watchedDevice = 0; /**< Vstup posledního pokusu o otevření sondy. */
    bool watchedInvert = false; /**< Polarita posledního pokusu o otevření sondy. */

    /** @brief Načte seznam vstupů a dohledá v něm vybraný zdroj. Jiný zdroj nedosadí, chybu dá do error. */
    void refresh();
    /** @brief Zabere volnou linku a udržuje sondu nad vybraným zdrojem. @pre Hlavní vlákno, otevřený dialog bez záznamu. */
    void watch();
    /** @brief Spustí příposlech ve formátu záznamu nebo sondy. Neúspěch dá do notice a přání vypne.
     * @param recording True pro formát záznamu, false pro formát sondy. @pre Linka patří tomuto objektu. */
    void startMonitor(bool recording);
    /** @brief Zavře sondu, zastaví příposlech, vynuluje měřidlo a uvolní linku, pokud patří tomuto objektu.
     * @pre Hlavní vlákno, pracovní vlákno neběží. */
    void releaseLine();
    /** @brief Nakreslí měřidlo vstupu. @param count Počet kanálů, 1 nebo 2. @pre session není NULL. */
    void levels(unsigned count);
    /** @brief Nakreslí volbu polarity a příposlech s hlasitostí, bez otevřeného vstupu jde příposlech jen vypnout.
     * @param recording Za záznamu se polarita jen ukazuje.
     * @pre session není NULL. */
    void lineOptions(bool recording);

    /**
     * @brief Odečítá dávky z proudu, zapisuje až 2000 MiB včetně hlavičky a aktualizuje délky.
     * @pre Volá pouze pracovní vlákno, bez přístupu k ImGui.
     * @return Prázdný text po uzavření platného WAV nebo příčina předčasného konce.
     * @post Zařízení i soubor jsou uzavřené. Při krátkém zápisu zachová
     * úplné rámce podle délky souboru a pokusí se o opravu obou délek WAV.
     * Obrácení polarity předchází měřidlu, příposlechu i zápisu.
     * Chybu oznámí i po úspěšné opravě. Při selhání opravy ponechá soubor k obnově.
     */
    std::string capture();
};

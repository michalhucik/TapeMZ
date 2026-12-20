/**
 * @file recorder.hpp
 * @brief Digitalizace kazety přes vybrané nahrávací zařízení SDL3.
 */
#pragma once
#include <SDL3/SDL.h>
#include <atomic>
#include <future>
#include <cstdio>
#include <string>
#include <vector>

/**
 * @brief Stav jediného záznamu PCM16.
 * @invariant Konfigurace je neměnná po dobu práce vlákna. Zařízení vlastní
 * pouze pracovní vlákno. GUI čte měřidla atomicky a výsledek až po dokončení.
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
    SDL_AudioDeviceID device = SDL_AUDIO_DEVICE_DEFAULT_RECORDING; /**< Požadovaný vstup. */
    unsigned rate = 48000; /**< Vzorkovací frekvence výstupního PCM v Hz. */
    unsigned channels = 1; /**< Počet kanálů zapisovaného PCM. */
    std::atomic<unsigned> frames{0}; /**< Počet uložených rámců. */
    std::atomic<unsigned> clipped{0}; /**< Počet vzorků na hranici rozsahu. */
    std::atomic<unsigned> peak[2]{}; /**< Špičky obou kanálů za poslední dávku, do 32768. */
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

    /** @brief Požádá o zastavení a počká na uzavření souboru před zánikem SDL. */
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
     * @post Aktivní úlohu nepřeruší. Při chybě spuštění je popis v error.
     */
    void begin(const std::string &filename);

    /**
     * @brief Převezme dokončené vlákno bez čekání.
     * @return true právě jednou po dokončení, včetně chyb v error.
     * @pre Volat na vlákně GUI. Při úspěchu je soubor uzavřen a připraven ke čtení.
     */
    bool poll();

    /**
     * @brief Zobrazí konfiguraci a měřidla uvnitř modálního panelu ImGui.
     * @return true při žádosti o dialog s cílem nové nahrávky.
     * @pre Volat ve snímku GUI. Přístup k zařízení zahajuje až begin().
     */
    bool draw();

private:
    /** @brief Vlastněná dvojice ID zařízení a zkopírovaného jména. */
    struct Input {
        SDL_AudioDeviceID id; /**< Identita při posledním načtení seznamu. */
        std::string name; /**< Kopie názvu, nezávislá na životnosti zařízení. */
    };
    std::vector<Input> inputs; /**< Naposledy nalezená zařízení. */

    /**
     * @brief Odečítá dávky z proudu, zapisuje až 2000 MiB včetně hlavičky a aktualizuje délky.
     * @pre Volá pouze pracovní vlákno, bez přístupu k ImGui.
     * @return Prázdný text po uzavření platného WAV nebo příčina předčasného konce.
     * @post Zařízení i soubor jsou uzavřené. Při krátkém zápisu zachová
     * úplné rámce podle délky souboru a pokusí se o opravu obou délek WAV.
     * Chybu oznámí i po úspěšné opravě. Při selhání opravy ponechá soubor k obnově.
     */
    std::string capture();
};

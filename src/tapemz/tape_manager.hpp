/**
 * @file tape_manager.hpp
 * @brief Okna, otevřené pásky a fronta souborů čekajících na otevření.
 * @details Rozhoduje, do kterého okna soubor patří, a převádí dokončené čtení na pásku. Kreslení, dialogy a zápis
 * zůstávají v hlavní smyčce, správce jí chyby a relace předává přes tři funkce nastavené po vytvoření.
 */
#pragma once
#include "batch.hpp"
#include "feedback.hpp"
#include "preferences.hpp"
#include "tape_session.hpp"
#include "transfer.hpp"
#include <SDL3/SDL_video.h>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

/** @brief Čekající vstup vlastní cestu a klíč okna. U skupiny může relace
 * navazovat na právě otevřený zvuk i v nově vytvořeném okně. */
struct OpenRequest {
    std::string path; /**< Absolutní cesta k souboru. */
    uint64_t host; /**< Cílové okno, UINT64_MAX žádá nové okno. */
    Batch::Location location; /**< Cíl v aktuální zprávě nebo záznam katalogu podmíněný shodou otisku. */
    bool follow; /**< Relaci ve skupině přiřadit předchozímu dokumentu. */
    std::string previous{}; /**< Jediná nahrazovaná položka historie, vázaná na tento požadavek. */
};

/** @brief Stav oken a pásek, který hlavní smyčka čte i mění přímo.
 * @invariant V hlavním okně s klíčem 0 může být více pásek, jinde nejvýše jedna. Klíče oken se nerecyklují.
 * Každý klíč v panes má číslo okna ve slots. */
struct TapeState {
    std::vector<std::unique_ptr<Tape>> tapes; /**< Otevřené pásky v pořadí otevření. */
    size_t active=0; /**< Index aktivní pásky, platný jen u neprázdného seznamu. */
    std::map<uint64_t,SDL_WindowID> panes; /**< Okna podle klíče, hodnota 0 čeká na vytvoření okna SDL. */
    std::map<uint64_t,unsigned> slots; /**< Nejnižší volné číslo okna pro titulek a uložené rozmístění. */
    uint64_t focus=0; /**< Klíč okna, se kterým uživatel pracuje. */
    uint64_t primary=0; /**< Identita pásky zobrazené v hlavním okně. */
    uint64_t raise=UINT64_MAX; /**< Klíč okna k zvednutí v příštím snímku, UINT64_MAX žádné. */
    std::deque<OpenRequest> requests; /**< Soubory čekající na otevření. */
    uint64_t readerHost=0; /**< Cílové okno probíhajícího čtení. */
    std::set<uint64_t> leaving; /**< Vedlejší okna, jejichž křížek čeká na rozhodnutí o jiné pásce. */
};

/** @brief Správce oken a příjmu souborů. Patří hlavnímu vláknu a nekopíruje se, aktivní čtení ukončí destruktor. */
class TapeManager {
public:
    /** @brief Založí stav s jediným hlavním oknem.
     * @param preferences Živé předvolby a @param messages výsledky operací, obojí musí správce přežít.
     * @param window ID hlavního okna SDL, 0 v testu bez okna. */
    TapeManager(Preferences &preferences,Feedback &messages,SDL_WindowID window);

    TapeState state; /**< Sdílený stav pro hlavní smyčku. */
    Transfer reader; /**< Jediné čtení souboru, čeká-li na volbu ze ZIPu nebo WAV, obsluhuje ho smyčka. */
    std::function<void(uint64_t,Operation,const std::string &,const std::string &)> fail; /**< Ohlásí chybu oknu. Povinné před pump(). */
    std::function<std::string(const std::string &,uint64_t,Tape *)> session; /**< Načte relaci pro okno a pásku nebo NULL, vrátí chybu. Povinné před pump(). */
    std::function<bool()> held; /**< True pozastaví frontu, dokud uživatel neodpoví. Nepovinné. */

    /** @brief Najde pásku zobrazenou v okně. @param host Klíč okna. @return Index, u prázdného okna počet pásek. */
    size_t indexFor(uint64_t host) const;
    /** @brief Rezervuje prázdné okno pro příští snímek a přejde na něj. @return Nový klíč. */
    uint64_t newPane();
    /** @brief Určí okno pro novou pásku podle předvoleb a obsazenosti.
     * @param host Požadované okno, UINT64_MAX nové. Zaniklé okno nahradí hlavní.
     * @return Klíč existujícího nebo právě založeného okna. */
    uint64_t destination(uint64_t host);
    /** @brief Přejde na pásku a pozastaví přehrávání předchozí. @param index Platný index. */
    void activate(size_t index);
    /** @brief Přejde na první nález nebo na záznam sbírky. @param t Otevřená páska.
     * @param location Odkaz z dávky. Při jiném otisku souboru ohlásí chybu a polohu nezmění. */
    void locate(Tape &t,const Batch::Location &location);
    /** @brief Vyřadí čekající vstupy jednoho okna, pořadí ostatních zůstane.
     * @param host Klíč okna nebo UINT64_MAX pro vstupy do nových oken. Běžící čtení nechává být. */
    void discardQueued(uint64_t host);
    /** @brief Odstraní vedlejší okno a odvolá jeho nedokončené otevírání.
     * @param host Nenulový klíč. @pre Mimo průchod mapou oken.
     * @post Opětovné načtení existující pásky pokračuje i po přesunu do jiného okna. */
    void retirePane(uint64_t host);
    /** @brief Zapamatuje křížek vedlejšího okna a určí, kdy ho provést. Zápis jiné pásky na něj vliv nemá.
     * @param host Klíč okna. @param pressed Uživatel ho v tomto snímku stiskl. @param held Právě se rozhoduje o zavření jiné pásky.
     * @return True právě jednou, jakmile už nic nebrání. */
    bool closeDue(uint64_t host,bool pressed,bool held);
    /** @brief Zařadí soubor do fronty. @param path Cesta, uloží se absolutní. @param host Cíl, zaniklé okno požadavek zruší.
     * @param follow Relaci přiřadit předchozí pásce. @param previous Položka historie, kterou nová cesta nahradí. */
    void open(const std::string &path,uint64_t host,bool follow=false,std::string previous={});
    /** @brief Zařadí požadavek zvenku (další spuštění, Finder, Dock) a ukáže okno, kam patří.
     * @details Soubor jde do okna s fokusem, je-li prázdné, jinak do prvního prázdného, jinak do nového. Relace patří
     * oknu s fokusem, k naposledy otevřenému zvuku. Okno se zvedne i tehdy, když už fokus má: program mohl být
     * schovaný pod jiným programem.
     * @param path Cesta UTF-8, prázdná žádá prázdné okno.
     * @post Existující cílové okno je v state.raise a state.focus. Prázdné okno bez cesty je rezervované pro příští
     * snímek, nové okno pro soubor vznikne a zvedne se až po přečtení. */
    void receive(const std::string &path);
    /** @brief Převezme dokončené čtení a spustí další z fronty. @param wait Počkat na vyprázdnění fronty, jen ve skrytém běhu.
     * @post Už otevřený soubor se neotevře znovu, jen se aktivuje. Chyby jdou přes fail. */
    void pump(bool wait);
    /** @brief Zavře pásku bez dotazu, vedlejší okno zanikne s ní. @param index Platný index. */
    void close(size_t index);
    /** @brief Založí neuloženou pásku v okně podle destination(). @param bytes Obsah. @param suffix Přípona s tečkou.
     * @param origins Zdroje vložených záznamů nebo prázdný seznam. Při neplatných zdrojích ohlásí chybu a nic nezaloží. */
    void create(tape::Bytes bytes,const char *suffix,const std::vector<tape::Slice> &origins={});

    Preferences &prefs; /**< Vypůjčené předvolby, zapisuje se jen historie. */
    Feedback &feedback; /**< Vypůjčené výsledky operací. */

private:
    /** @brief Předá relaci, aktivuje už otevřený soubor, nebo spustí čtení.
     * @param path Absolutní cesta. @param follow Viz OpenRequest. @param location Cíl po otevření. */
    void start(const std::string &path,bool follow,Batch::Location location);

    uint64_t serial=0; /**< Poslední přidělený klíč okna. */
    Batch::Location readerLocation; /**< Cíl po dokončení běžícího čtení. */
    std::string readerPrevious; /**< Nahrazovaná položka historie běžícího požadavku. */
};

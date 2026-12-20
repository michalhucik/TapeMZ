/**
 * @file workbench.hpp
 * @brief Stav renderu, voleb a kontroly exportu jedné pásky.
 */
#pragma once
#include "deck.hpp"
#include <future>

/**
 * @brief Převody jedné otevřené pásky.
 * @invariant Nejvýše jedna běžící operace. Index a zdroj v nadřazené relaci
 * se nesmějí změnit ani zaniknout do skončení výpočtu. GUI vlastní výsledky.
 */
struct Workbench {
    /** @brief Volba zdroje a rozsahu opakované analýzy WAV. */
    enum class ScanMode {
        New, /**< Nahradit dosavadní seznam nálezů. */
        Retry, /**< Začlenit výřez do dosavadního seznamu. */
        Replay /**< Zopakovat uložené průchody nad stejným WAV. */
    };
    Deck deck; /**< Připravený signál a přehrávač. */
    std::unique_ptr<tape::Session> restoring; /**< Ověřená relace do dokončení přípravy zvuku. */
    tape::Options options; /**< Aktuální volby v panelu. */
    tape::Options pending; /**< Parametry rozpracovaného nebo dokončeného výsledku. */
    tape::Progress progress; /**< Jediná část přístupná souběžně z obou vláken. */
    uint64_t generation=0; /**< Pořadí posledního výpočtu. Chrání před převzetím jiného náhledu po výběru cesty. */
    tape::Result result; /**< Náhled souboru čekající na kontrolu uživatelem. */
    std::future<tape::Result> future; /**< Prázdný mimo dobu výpočtu. */
    tape::Result scan; /**< Poslední dokončená analýza v absolutních rámcích WAV. */
    tape::Options scanned; /**< Skutečné parametry poslední analýzy. */
    tape::Bytes rendered; /**< Vlastní WAV pro přímou kontrolu syntetizovaného zvuku. */
    tape::Bytes output; /**< Data předávaná ukládacímu dialogu. */
    tape::Bytes derived; /**< Data předávaná nové relaci. */
    int finding = -1; /**< Zvolený nález, záporné číslo pro žádný. */
    bool reviewed = false; /**< Potvrzení ztrát poslední analýzy. */
    bool single = false; /**< Pracovat pouze s vybranou fyzickou položkou. */
    bool autoplay = false; /**< Po přípravě spustit poslech, jen z výslovného požadavku. */
    bool showResult = false; /**< První vykreslení dokončeného exportu má odkrýt výsledek nebo chybu. */
    bool accepted = false; /**< Uživatel potvrdil konkrétní ztráty náhledu. */
    int format = 0; /**< Pozice cíle exportu ve výběru. */

    /** @brief Zruší probíhající výpočet a vyčká před zánikem zdroje, chyby zahodí. */
    ~Workbench();

    /**
     * @brief Vykreslí výběr analýzy, výsledky a obnovu do nového dokumentu.
     * Po neúspěšném průchodu nabídne nový výpočet stejného intervalu s hysterezí ±0,25.
     * @param doc Platný index WAV.
     * @param source Původní neměnný soubor žijící až do zániku instance.
     * @return Statický název pro uložení output, jinak NULL.
     * @pre Aktivní snímek GUI v hlavním vlákně bez souběžné změny dokumentu.
     * @post Opakování změní práh a nastavení hystereze. Po žádosti o otevření je nový TMZ v derived. Chyby vypíše v panelu.
     */
    const char *recovery(const TapeDocument &doc, const tape::Bytes &source);

    /**
     * @brief Zadá úlohu se snímkem voleb, za běhu další odmítne.
     * @param doc Index platný až do zániku této instance.
     * @param source Původní neměnná data odpovídající doc.
     * @param target Cílový formát.
     * @param selected Fyzická položka při single.
     * @param play Spustit poslech po úspěšném renderu.
     * @param mode Při dekódování zahájit nový výpočet, začlenit výřez nebo přehrát historii.
     * Při opakování se scan nesmí měnit do skončení výpočtu.
     * @post Při zahájení zruší požadavek na posun ke starému náhledu a změní generation. Chyba spuštění je v result.error. Volat na hlavním vlákně.
     * U výstupů do souboru sestaví pracovní vlákno ze stejných voleb i JSON s otisky.
     * Při nedostatku paměti pro JSON nebo chybě otisku zůstane soubor dostupný bez zprávy.
     */
    void begin(const TapeDocument &doc, const tape::Bytes &source, tape::Target target,
               unsigned selected, bool play = false, ScanMode mode = ScanMode::New);

    /**
     * @brief Převezme hotový výpočet, průběžně doplní zvukový proud.
     * @details Při chybě indexu trasy zachová předchozí signál a zruší obnovu relace.
     * @return True po chybě výpočtu s podrobnostmi v result.error. Chyby výstupu ponechá v deck.error pro transport.
     * @pre Volat ve smyčce hlavního vlákna před vykreslením.
     * @post Po dokončení nezrušeného exportu vyžádá zobrazení výsledku v panelu.
     */
    bool update();

    /**
     * @brief Zobrazí panel převodů, průběh a konkrétní ztráty.
     * @param doc Platný index dokumentu.
     * @param source Neměnný zdroj platný po dobu práce.
     * @param selected Index výběru.
     * @param audio true pro přípravu signálu místo exportu.
     * @param previewKey Jednorázová žádost klávesnicí o náhled z obrazu pásky.
     * @param saveKey Žádost klávesnicí o uložení hotového výsledku. Chybí-li souhlas,
     * pouze zaměří odpovídající pole bez změny jeho hodnoty.
     * @details Sestavení se sondou zpřístupňuje polohu náhledu, souhlasu
     * se ztrátami a tlačítka uložení pro kontrolu skutečného průchodu GUI.
     * @return Navržený název při žádosti uložit result.data, jinak NULL.
     * @post Při změně voleb se potvrdí až nově připravený výstup.
     * Po dokončení exportu se jednou posune výřez k začátku výsledku či chyby.
     * Změna šířky přizpůsobí popisky bez změny uložených parametrů. Sonda sleduje i tlačítko přípravy signálu.
     */
    const char *draw(const TapeDocument &doc, const tape::Bytes &source, unsigned selected, bool audio,
                     bool previewKey=false,bool saveKey=false);
};

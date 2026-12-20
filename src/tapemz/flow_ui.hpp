/**
 * @file flow_ui.hpp
 * @brief Navigace po skocích a změna relativních cílů pásek.
 */
#pragma once
#include "libs/tape_ops/flow.hpp"
#include "deck.hpp"

/**
 * @brief Pohled na statické řízení přehrávání jedné revize.
 * @invariant Tabulku a návrh lze použít jen pro stejnou revizi. Stav patří vláknu GUI.
 */
struct FlowView {
    uint64_t version=0; /**< Revize seznamu odkazů. */
    std::vector<tape::Link> links; /**< Vlastněná data řádků. */
    std::vector<unsigned> rows; /**< Indexy po filtrování. */
    bool playback=false; /**< Při připraveném signálu ukázat skutečné výskyty místo odkazů. */
    bool diagram=false; /**< Rozvětvené schéma se společným zdrojem místo tabulky. */
    bool related=false; /**< Filtrovat sousední bloky. */
    bool issues=false; /**< Filtrovat upozornění. */
    unsigned selected=0; /**< Poslední výběr použitý pro filtr. */
    unsigned warnings=0; /**< Počet varování. */
    int editing=-1; /**< Odkaz ve formuláři, -1 mimo úpravu. */
    int target=0; /**< Nový index cíle. */
    bool change=false; /**< Žádost o změnu po dokončení snímku. */

    /**
     * @brief Zobrazí vztahy s odkazy na zdroj a cíl.
     * @param r Stabilní zobrazená revize.
     * @param deck Přehrávač stejné revize. Klik na výskyt pozastaví přehrávání a přesune hlavu.
     * @param locked Probíhá výpočet nad dokumentem, nepovolit změny.
     * @return Index pro přechod nebo -1. Při chybě zobrazí problem revize.
     * @post Potvrzenou změnu uloží do change, dokument se ještě nemění.
     */
    int draw(const tape::Revision &r,Deck &deck,bool locked);

    /**
     * @brief Vykreslí viditelné větve s přímým výběrem obou konců.
     * @param count Počet fyzických bloků pro kontrolu cílů.
     * @param locked Probíhá výpočet, zakázat zahájení úprav.
     * @pre Aktivní panel na vlákně GUI, rows obsahuje platné indexy do links.
     * @return Index vybraného bloku, jinak -1. Chybný cíl nelze vybrat.
     * @post Tlačítko úprav připraví editing a target pro formulář dalšího snímku.
     */
    int drawDiagram(unsigned count,bool locked);

    /**
     * @brief Aplikuje potvrzený návrh výhradně v původní revizi.
     * @param r Dokument bez aktivního čtenáře.
     * @return true při úspěšné změně, jinak false. Chyba je v r.problem.
     * @post Požadavek je spotřebován i při odmítnutí.
     */
    bool apply(tape::Revision &r);
};

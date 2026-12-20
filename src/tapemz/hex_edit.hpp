/**
 * @file hex_edit.hpp
 * @brief Rozepsané změny bajtů v Hexdumpu bez kreslení a bez ImGui.
 */
#pragma once
#include "hex_model.hpp"
#include "libs/tape_ops/revision.hpp"
#include <map>
#include <optional>
#include <string>

/** @brief Změny bajtů zapsané ve výpisu, které ještě nejsou v pásce.
 * @details Drží jen rozdíly proti revizi, do pásky se dostanou najednou přes write().
 * @invariant Každá zapamatovaná hodnota se liší od bajtu pásky a leží v měnitelných datech záznamu.
 * Po změně revize mimo write() změny neplatí a zahodí se. Používá ho jen hlavní vlákno. */
class HexEdit {
public:
    bool active=false; /**< Výpis je v režimu úprav. */
    bool text=false; /**< Píše se do znakové části, jinak do šestnáctkové. */
    bool low=false; /**< Další číslice patří do dolní čtveřice bitů. */
    bool requested=false; /**< Zapsat změny po vykreslení, požadavek převezme hlavní okno. */
    std::string error; /**< Proč poslední znak nebo zápis neprošel, do dalšího pohybu kurzoru. */

    /** @brief Zjistí, zda čekají změny. @return True při aspoň jednom změněném bajtu. */
    bool dirty() const noexcept { return !changes.empty(); }
    /** @brief Vrátí čekající změny. @return Absolutní polohy a nové hodnoty, odkaz platí do další úpravy. */
    const std::map<size_t,uint8_t> &pending() const noexcept { return changes; }
    /** @brief Zjistí, zda je bajt změněný. @param at Absolutní poloha. @return True před zápisem změny. */
    bool changed(size_t at) const { return changes.count(at)!=0; }
    /** @brief Vrátí bajt tak, jak ho má výpis ukázat.
     * @param r Páska, které změny patří. @param at Absolutní poloha uvnitř dat.
     * @return Změněná hodnota, jinak bajt pásky. */
    uint8_t value(const tape::Revision &r,size_t at) const;

    /** @brief Určí, proč bajt nejde změnit.
     * @param r Páska s platným indexem. @param at Absolutní poloha.
     * @return None pro měnitelný bajt. Záznam si pamatuje do změny revize, součet ZX se znovu nepočítá. */
    tape::ByteLock lock(const tape::Revision &r,size_t at);
    /** @brief Najde první měnitelný bajt v rozsahu výpisu, nejdřív v záznamu na jeho začátku.
     * @param r Páska s platným indexem. @param start Začátek rozsahu. @param length Jeho délka.
     * @return Absolutní poloha, start pro rozsah bez měnitelných dat. */
    size_t first(const tape::Revision &r,size_t start,size_t length);

    /** @brief Zapíše šestnáctkovou číslici pod kurzor.
     * @param r Páska s platným indexem. @param at Absolutní poloha kurzoru. @param digit Hodnota 0 až 15.
     * @return True po dolní číslici, kurzor se má posunout. Po horní číslici, pro zamčený bajt a pro číslici,
     * která mění nehrané bity, false. Odmítnutí vysvětlí error. */
    bool nibble(const tape::Revision &r,size_t at,unsigned digit);
    /** @brief Zapíše znak pod kurzor podle zobrazené znakové sady.
     * @param r Páska s platným indexem. @param at Absolutní poloha kurzoru.
     * @param code Znak v Unicode. @param mode Znaková sada výpisu.
     * @return True po zápisu, kurzor se má posunout. Zamčený bajt a znak mimo sadu nechá být a vysvětlí je error. */
    bool character(const tape::Revision &r,size_t at,uint32_t code,HexCharset mode);

    /** @brief Připraví kurzor po pohybu: další číslice je horní a chyba zmizí. */
    void moved() { low=false; error.clear(); }
    /** @brief Zahodí změny, režim úprav nechá zapnutý. */
    void revert();
    /** @brief Zahodí změny, které patří jiné revizi. @param r Současná páska. */
    void sync(const tape::Revision &r);
    /** @brief Zapíše změny do pásky jako jeden krok historie.
     * @param[in,out] r Páska bez souběžného čtení.
     * @return True po zápisu, změny jsou prázdné. Při chybě false, změny zůstanou a důvod je v error. */
    bool write(tape::Revision &r);

private:
    std::map<size_t,uint8_t> changes; /**< Absolutní poloha a nová hodnota. */
    uint64_t version=0; /**< Revize, ke které patří changes. */
    std::optional<tape::EntryBytes> part; /**< Naposledy hledaný záznam. */
    uint64_t partVersion=0; /**< Revize, ke které patří part. */

    /** @brief Najde záznam bajtu a zapamatuje ho. @param r Páska. @param at Absolutní poloha.
     * @return Záznam, bez hodnoty pro bajt mimo záznamy. */
    const std::optional<tape::EntryBytes> &entry(const tape::Revision &r,size_t at);
    /** @brief Uloží změnu, shodnou s páskou naopak zapomene.
     * @param r Páska. @param at Absolutní poloha. @param byte Nová hodnota.
     * @return False pro zamčený bajt nebo nehrané bity, důvod je v error. */
    bool put(const tape::Revision &r,size_t at,uint8_t byte);
};

/** @brief Převede znak na bajt podle znakové sady výpisu.
 * @param mode Platný režim znakové části.
 * @param code Znak v Unicode.
 * @return Bajt, který výpis zobrazí stejným znakem, jinak bez hodnoty. Znaková ROM používá písmena své sady v Unicode. */
std::optional<uint8_t> hexByte(HexCharset mode,uint32_t code);

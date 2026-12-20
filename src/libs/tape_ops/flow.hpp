/**
 * @file flow.hpp
 * @brief Statické odkazy řízení TZX a TMZ bez vykonávání pásky.
 */
#pragma once
#include "revision.hpp"

namespace tape {
/** @brief Druh vztahu dvou fyzických položek nebo události bez pevného cíle. */
enum class LinkKind {
    Jump, /**< Nepodmíněný relativní skok. */
    Call, /**< Jedna položka sekvence volání. */
    Select, /**< Jedna možnost nabídky. */
    Loop, /**< Návrat z konce smyčky na první blok těla. */
    Return, /**< Návrat řízený zásobníkem přehrávače. */
    Stop, /**< Čekání na pokračování za pauzou nulové délky. */
    Issue /**< Chyba struktury bez rozpoznaného cíle. */
};

/**
 * @brief Odkaz s případným vysvětlením rizika, bez ukazatelů do zdroje.
 * @invariant Záporný nebo příliš vysoký cíl se nesmí použít jako index.
 * U dynamického návratu, zastavení a samostatného problému je cíl -1.
 */
struct Link {
    unsigned from; /**< Fyzický zdroj od nuly. */
    int to; /**< Vypočtený fyzický cíl včetně neplatných hodnot. */
    LinkKind kind; /**< Význam odkazu. */
    unsigned number; /**< Pořadí volby nebo volání od jedné, u smyčky počet průchodů. */
    std::string label; /**< Název volby. */
    std::string warning; /**< Případná diagnostika volby. */
};

/**
 * @brief Rozebere skoky, volání, smyčky, volby a zastavení dané revize.
 * @param r Stabilní zdroj s odpovídajícím indexem.
 * @return Vlastní přehled ve fyzickém pořadí, bez běžných přechodů na další blok.
 * Při překročení limitu 262144 vztahů je poslední položkou upozornění na zkrácení.
 * @throws std::bad_alloc Nedostatek paměti. Funkce nemění zdroj ani přehrávač.
 */
std::vector<Link> controlFlow(const Revision &r);
} // namespace tape

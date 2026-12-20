/**
 * @file codec.hpp
 * @brief Volitelný přenos celých zvukových rámců mezi kontejnery.
 */
#pragma once
#include "tape_ops.hpp"

namespace tape {

/** @brief Vrátí bez vedlejších účinků dostupnost rozšířených kodeků sestavení.
 * @return True při sestavení s knihovnou libsndfile. */
bool codecs();

/**
 * @brief Ověří hlavičku nebo příponu možného zvuku bez dekódování.
 * @param data Obsah souboru.
 * @param ext Přípona s tečkou nebo prázdný řetězec.
 * @return true pro podporovaného kandidáta kromě RIFF WAV. Nemůže selhat.
 */
bool audio_candidate(const Bytes &data, const std::string &ext);

/**
 * @brief Ověří, že se rámce i zarovnání vejdou do jednoduchého WAV a rozpočtu aplikace.
 * @param frames Počet rámců, může být i nulový.
 * @param align Počet bajtů celého rámce napříč kanály.
 * @param capacity Největší povolená délka souboru včetně záhlaví.
 * @return False pro nulové zarovnání a při překročení kterékoli meze RIFF.
 * @pre Minimální délka hlavičky je 44 bajtů. Další chunky hlídá výstupní proud.
 * @post Bez alokace a vedlejších účinků. Bezpečné i při souběžném volání.
 */
constexpr bool waveFits(uint64_t frames,unsigned align,uint64_t capacity) {
    // RIFF uvádí délku bez prvních osmi bajtů. Data se zarovnávají na sudou délku.
    constexpr uint64_t maxFile=uint64_t(UINT32_MAX)+8;
    const auto available=capacity<maxFile ? capacity : maxFile;
    return align && available>=44 && frames<=((available-44)&~uint64_t(1))/align;
}

/**
 * @brief Přenese všechny kanály bez převzorkování přes paměťové proudy.
 * @param source Vypůjčený zdroj platný po dobu volání.
 * @param target Cílový kontejner.
 * @param progress Stav pro zrušení mezi dávkami, ve vzorcích na kanál.
 * @return Samostatný výstup s diagnostikou, při chybě pouze error.
 * @pre Zdroj do 256 MiB. Každé volání používá vlastní stav kodeku.
 * @details Známou délku WAV kontroluje před otevřením výstupu, všechny jeho zápisy
 * včetně dodatečných chunků a finalizace omezí na 128 MiB.
 * @post Zdroj je nezměněný, pomocná metadata nejsou součástí výstupu.
 */
Result transcode(const Bytes &source, Container target, Progress &progress);
} // namespace tape

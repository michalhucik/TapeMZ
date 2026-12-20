/**
 * @file find.hpp
 * @brief Přesné a maskované vyhledávání v zadaném rozsahu bajtů.
 */
#pragma once
#include "revision.hpp"
#include <optional>
#include <algorithm>
#include <array>

namespace tape {
/**
 * @brief Převede dvojice číslic na bajty, ignoruje mezery a tabulátory.
 * @param text Platný řetězec zakončený nulou, vypůjčený do návratu.
 * @param mask Vlastní výstup volajícího, nulové bity označí číslice nahrazené otazníkem.
 * Při NULL je každý otazník chybou. Výstup nesmí vlastnit vstupní text.
 * @return Vlastní vzorek nebo prázdný vektor pro prázdný, neúplný či neplatný zápis.
 * @post Vyplněná maska má stejnou velikost jako výsledek, i při chybě zápisu.
 * @throws std::bad_alloc Při nedostatku paměti.
 */
inline Bytes hexPattern(const char *text,Bytes *mask) {
    Bytes out,bits;
    if (mask) mask->clear();
    int high = -1,upper=0;
    for (; *text; ++text) {
        char c = *text;
        if (c == ' ' || c == '\t') continue;
        int n = c >= '0' && c <= '9' ? c-'0' :
                c >= 'a' && c <= 'f' ? c-'a'+10 :
                c >= 'A' && c <= 'F' ? c-'A'+10 : -1;
        if (n<0 && !(mask && c=='?')) return {};
        const auto digit=n<0 ? 0 : n;
        const auto known=n<0 ? 0 : 15;
        if (high<0) { high=digit; upper=known; }
        else {
            out.push_back(uint8_t(high*16+digit));
            if (mask) bits.push_back(uint8_t(upper*16+known));
            high=-1;
        }
    }
    if (high>=0) return {};
    if (mask) mask->swap(bits);
    return out;
}

/** @brief Převede přesný zápis hexadecimálních dvojic bez zástupných znaků.
 * @param text Řetězec ukončený nulou, platný do návratu.
 * @return Vlastní bajty, při chybném nebo prázdném vstupu prázdný vektor.
 * @throws std::bad_alloc Při nedostatku paměti. Vstup se nemění. */
inline Bytes hexPattern(const char *text) {
    return hexPattern(text,nullptr);
}

/**
 * @brief Vyhledá nejbližší výskyt včetně překryvů v lineárním čase.
 * @param data Vypůjčený zdroj platný po dobu volání.
 * @param start První prohledávaný bajt.
 * @param length Délka výřezu v bajtech.
 * @param key Neprázdný vzorek.
 * @param current Absolutní index dosavadní shody, kterou lze zopakovat až po oběhu.
 * @param back Hledat od konce k začátku.
 * @return Absolutní pozice s oběhem na opačný kraj, při chybě rozsahu či nenalezení nic.
 */
inline std::optional<size_t> findBytes(const Bytes &data,size_t start,size_t length,
                                       const Bytes &key,std::optional<size_t> current,bool back) {
    if (start > data.size() || length > data.size()-start || key.empty() || key.size()>length) return {};
    Bytes pattern(key);
    if (back) std::reverse(pattern.begin(),pattern.end());
    std::vector<size_t> prefix(pattern.size());
    for (size_t i=1,j=0; i<pattern.size(); ++i) {
        while (j && pattern[i]!=pattern[j]) j=prefix[j-1];
        if (pattern[i]==pattern[j]) ++j;
        prefix[i]=j;
    }
    size_t pivot=0;
    if (current && *current>=start && *current<=start+length-key.size())
        pivot = 1+(back ? start+length-key.size()-*current : *current-start);
    for (unsigned pass=0; pass<2; ++pass) {
        if (pass && !pivot) break;
        size_t end = pass ? pivot+key.size()-1 : length;
        for (size_t i=pass ? 0 : pivot,j=0; i<end; ++i) {
            uint8_t c=data[back ? start+length-1-i : start+i];
            while (j && pattern[j]!=c) j=prefix[j-1];
            if (pattern[j]==c && ++j==pattern.size())
                return back ? start+length-1-i : start+i+1-key.size();
        }
    }
    return {};
}
/**
 * @brief Vyhledá bajty s libovolnou bitovou maskou v obou směrech včetně překryvů.
 * @param data Zdrojový soubor.
 * @param start První bajt prohledávaného intervalu.
 * @param length Délka intervalu bez přechodu přes okraje.
 * @param key Vzor jednoho až 128 bajtů.
 * @param mask Stejně dlouhá maska, jednička vyžaduje shodu příslušného bitu.
 * @param current Absolutní index dosavadní shody, kterou lze zopakovat až po oběhu.
 * @param back True při hledání směrem k začátku.
 * @pre Všechny vektory jsou vypůjčené, neměnné a živé do návratu.
 * @return Absolutní pozice s oběhem, při chybě rozsahu či nenalezení nic.
 * @details Shift-And sleduje platné délky prefixů ve dvou slovech. Po oběhu
 * začne s prázdným stavem, takže nespojí konec a začátek výřezu. Nemá vedlejší účinky.
 */
inline std::optional<size_t> findMasked(const Bytes &data,size_t start,size_t length,const Bytes &key,
                                        const Bytes &mask,std::optional<size_t> current,bool back) {
    const auto n=key.size();
    if (!n || n>128 || n!=mask.size() || start>data.size() || length>data.size()-start || n>length) return {};
    std::array<std::array<uint64_t,2>,256> accept{};
    for (size_t j=0;j<n;++j) {
        auto i=back ? n-1-j : j;
        for (unsigned c=0;c<256;++c) if (!((c^key[i])&mask[i]))
            accept[c][j/64]|=uint64_t{1}<<(j%64);
    }
    const auto hit=uint64_t{1}<<((n-1)%64);
    size_t pivot=0;
    if (current && *current>=start && *current<=start+length-n)
        pivot=1+(back ? start+length-n-*current : *current-start);
    for (unsigned pass=0;pass<(pivot ? 2u : 1u);++pass) {
        uint64_t low=0,high=0;
        size_t end=pass ? pivot+n-1 : length;
        for (size_t i=pass ? 0 : pivot;i<end;++i) {
            const auto &bits=accept[data[back ? start+length-1-i : start+i]];
            high=((high<<1)|(low>>63))&bits[1];
            low=((low<<1)|1)&bits[0];
            if ((n>64 ? high : low)&hit)
                return back ? start+length-1-i : start+i+1-n;
        }
    }
    return {};
}
} // namespace tape

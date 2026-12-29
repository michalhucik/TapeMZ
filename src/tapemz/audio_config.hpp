/**
 * @file audio_config.hpp
 * @brief Uložené nastavení zvukové linky mezi PC a počítačem, bez závislosti na SDL a oknech.
 */
#pragma once
#include <string>
#include <string_view>

/** @brief Zvuková linka mezi PC a počítačem. */
namespace audio {

/** @brief Zařízení zapamatované podle názvu, identifikátory SDL se mezi běhy mění.
 * @invariant U nastaveného zařízení je 0 <= ordinal < count. Prázdný name znamená nenastaveno.
 * Instance vlastní své údaje, neodkazuje na otevřené zařízení. */
struct Endpoint {
    std::string name; /**< Název v UTF-8 z SDL_GetAudioDeviceName. */
    int ordinal=0; /**< Pořadí mezi stejně pojmenovanými zařízeními, od 0. */
    int count=1; /**< Počet stejně pojmenovaných zařízení v době uložení. */
    /** @brief Zjistí, zda je zařízení vybrané.
     * @return True pro neprázdný název. Nezjišťuje, zda je zařízení dostupné. */
    bool set() const;
    /** @brief Porovná název, pořadí i počet.
     * @param other Druhé zařízení, pouze vypůjčené.
     * @return True při shodě všech tří údajů. */
    bool operator==(const Endpoint &other) const;
};

/** @brief Nastavení linky společné pro všechny pásky.
 * @invariant outLevel je v rozsahu 0 až 100. */
struct Line {
    Endpoint out; /**< Výstup do počítače. */
    int outLevel=100; /**< Úroveň výstupu do počítače v procentech. */
    bool outInvert=false; /**< Obrácená polarita výstupu do počítače. */
    Endpoint in; /**< Vstup z počítače. */
    bool inInvert=false; /**< Obrácená polarita vstupu z počítače. */
    Endpoint listen; /**< Zařízení pro poslech, nenastaveno znamená výchozí zařízení systému. */
    /** @brief Porovná všechny položky linky.
     * @param other Druhé nastavení, pouze vypůjčené.
     * @return True při úplné shodě. */
    bool operator==(const Line &other) const;
};

/** @brief Převede zařízení na text uložený v profilu.
 * @param device Zařízení, pouze vypůjčené.
 * @return Vlastní text tvaru "<ordinal>/<count>/<name>". Prázdný pro nenastavené zařízení a pro údaje,
 * které by decode() odmítl (pořadí mimo počet, znak menší než 20h v názvu).
 * @throws std::bad_alloc Při nedostatku paměti. */
std::string encode(const Endpoint &device);

/** @brief Načte zařízení z textu vytvořeného encode().
 * @param text Uložený tvar v UTF-8, prázdný znamená nenastaveno. Název smí obsahovat cokoli
 * kromě znaků menších než 20h.
 * @param device Převezme zařízení, při neúspěchu zůstane beze změny.
 * @return True při platném vstupu, false při chybném tvaru, pořadí mimo počet nebo nepřípustném názvu.
 * @throws std::bad_alloc Při nedostatku paměti. */
bool decode(std::string_view text,Endpoint &device);

}

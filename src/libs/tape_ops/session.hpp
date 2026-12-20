/**
 * @file session.hpp
 * @brief Přenosný popis práce s nahrávkou a časových značek.
 */
#pragma once
#include "tape_ops.hpp"

namespace tape {
/**
 * @brief Ověří jeden řádek UTF-8 bez řídicích znaků ASCII.
 * @param name Vypůjčená posloupnost bajtů.
 * @param maxBytes Maximální počet bajtů včetně všech znaků bez koncové nuly.
 * @return true pro platný neprázdný text v limitu, bez vedlejších účinků.
 */
bool singleLine(const std::string &name,size_t maxBytes=255);

/**
 * @brief Vypočítá SHA-256 bez změny zdrojového bufferu.
 * @param data Vypůjčená neprázdná posloupnost bajtů o velikosti do 128 MiB.
 * @return Malá hexadecimální čísla nebo prázdný řetězec při chybě knihovny.
 * @throws std::bad_alloc Nedostatek paměti.
 */
std::string fingerprint(const Bytes &data);

/** @brief Spočítá SHA-256 hotového binárního výstupu včetně případné hlavičky.
 * @param data Vypůjčená neměnná data do UINT32_MAX bajtů.
 * @return Otisk malými hexadecimálními číslicemi, při chybě knihovny, prázdném či příliš dlouhém vstupu prázdný text.
 * @throws std::bad_alloc Při nedostatku paměti. Funkce nemění vstup ani stav relace. */
std::string outputFingerprint(const Bytes &data);

/**
 * @brief Bod nebo interval zvuku se jménem v UTF-8.
 * @invariant První rámec nepřevyšuje konec, shoda znamená jediný bod.
 * Jméno vlastní položka a nesmí obsahovat řídicí znaky.
 */
struct Cue {
    unsigned first = 0; /**< První rámec od nuly. */
    unsigned last = 0; /**< Pozice za posledním rámcem. */
    std::string name; /**< Jednořádkový popis do 255 bajtů. */
};

/**
 * @brief Uložitelný stav obnovy jednoho WAV, bez zapůjčených dat.
 * @invariant Souřadnice jsou v rozsahu stejné nahrávky, nejvýše 4096 značek a 4096 průchodů.
 */
struct Session {
    Options recipe; /**< Volby filtrace, kanálu a dekodéru. */
    unsigned head = 0; /**< Pozice v rámcích WAV. */
    unsigned left = 0; /**< Začátek výběru v rámcích. */
    unsigned right = 0; /**< Konec výběru v rámcích. */
    std::vector<Cue> cues; /**< Body a oblasti v pořadí uživatele. */
    std::vector<Options> passes; /**< Nepovinná historie dekódování, první průchod vymezuje oblast všech dalších. */
};

/**
 * @brief Ověřený obsah souboru relace čekající na přiřazení původní nahrávky.
 * @invariant Po úspěšném readSession jsou údaje nenulové, otisk má 64 malých
 * šestnáctkových číslic a značky leží uvnitř deklarovaných mezí. Objekt vlastní
 * všechna data. Skutečná shoda se zvukem se vždy ověřuje samostatně.
 */
struct SessionFile {
    std::string hash; /**< Očekávaný SHA-256 pracovní kopie WAV včetně hlavičky. */
    unsigned rate=0; /**< Rámce za sekundu. */
    unsigned frames=0; /**< Celkový počet rámců ve všech kanálech. */
    unsigned channels=0; /**< Počet souběžných kanálů. */
    std::string recording; /**< Volitelné jméno pro předvyplnění prohlížeče, bez adresáře. */
    Session state; /**< Ověřené nastavení, historie, pozice a značky. */

    /** @brief Porovná parametry a otisk skutečného snímku s údaji relace.
     * @param doc Vypůjčený index stejné pracovní kopie jako digest.
     * @param digest SHA-256 celé pracovní kopie, spočítaný volajícím.
     * @return True při shodě WAV s načtenou relací. Žádné vedlejší účinky. */
    bool matches(const TapeDocument &doc,const std::string &digest) const;
};

/** @brief Načte strukturu relace bez otevření nahrávky nebo použití externích cest.
 * @param data Vypůjčený manifest verze 1 až 3 do 2 MiB.
 * @param[out] file Obsah přepsaný pouze po ověření všech polí.
 * @return Prázdný text při úspěchu, jinak diagnostika. Shodu otisku kontroluje volající.
 * @throws std::bad_alloc Při nedostatku paměti. */
std::string readSession(const Bytes &data,SessionFile &file);

/** @brief Zkontroluje přenositelnost jednoho názvu souboru nahrávky.
 * @param name Název UTF-8 bez cesty, nejvýše 255 bajtů.
 * @return True pro použitelný návrh názvu s příponou. Nezjišťuje existenci souboru.
 * Neotevírá soubor a neověřuje typ obsahu ani cíle odkazů. */
bool recordingName(const std::string &name);

/**
 * @brief Vytvoří textový manifest s otiskem SHA-256 pracovní kopie WAV.
 * @param doc Platný index zvuku.
 * @param wav Vypůjčené bajty příslušného WAV včetně hlavičky.
 * @param state Relace se správnými mezemi a platnými parametry. Bez historie
 * vytvoří verzi 1, s historií verzi 2, se jménem nahrávky vždy verzi 3.
 * @param recording Volitelné jméno bez složky podle recordingName(). Neukládá se cesta ani zvuk.
 * @return Samostatné bajty k uložení nebo prázdný vektor při chybě.
 * @throws std::bad_alloc Nedostatek paměti.
 */
Bytes manifest(const TapeDocument &doc,const Bytes &wav,const Session &state,const std::string &recording={});

/**
 * @brief Ověří verze 1 až 3, otisk zdroje, rozsahy a volby relace včetně všech průchodů.
 * @param doc Platný index pracovní kopie.
 * @param wav Příslušný WAV v paměti, čte se pouze během volání.
 * @param data Obsah souboru relace do 2 MiB.
 * @param[out] state Přepsán pouze při úspěchu.
 * @return Prázdný text při úspěchu, jinak diagnostika.
 * @throws std::bad_alloc Nedostatek paměti.
 */
std::string restore(const TapeDocument &doc,const Bytes &wav,const Bytes &data,Session &state);

/**
 * @brief Převede značky do tří sloupců pro Audacity v sekundách.
 * @param cues Platné body nebo intervaly, pořadí se zachová.
 * @param rate Počet rámců za sekundu.
 * @return Vlastní text UTF-8, prázdný pro prázdný vstup nebo nulovou frekvenci.
 * @throws std::bad_alloc Nedostatek paměti.
 */
Bytes cueLabels(const std::vector<Cue> &cues,unsigned rate);

/**
 * @brief Načte jednoduché textové značky Audacity v sekundách do rámců WAV.
 * @param data Text oddělený tabulátory s desetinnou tečkou, nejvýše 2 MiB.
 * @param doc Index WAV určující časové meze.
 * @param[in,out] cues Při úspěchu přidá všechny značky, při chybě ponechá seznam.
 * @return Prázdný text při úspěchu, jinak diagnostika s číslem vadného řádku.
 * @throws std::bad_alloc Nedostatek paměti.
 */
std::string importLabels(const Bytes &data,const TapeDocument &doc,std::vector<Cue> &cues);
} // namespace tape

/**
 * @file audio_source.hpp
 * @brief Zpracování zvukového zdroje uvnitř společné fronty převodů.
 */
#pragma once
#include "tape_ops.hpp"

namespace tape {
/**
 * @brief Připraví poslech, přesný výřez WAV nebo analýzu jednoho intervalu.
 * @param doc Platný index WAV.
 * @param source Původní WAV odpovídající indexu, vlastnictví zůstává volajícímu.
 * @param o Parametry kanálu, mezí a dekódování.
 * @param progress Stav a zrušení mezi fázemi.
 * @return Vlastněná data a diagnostika.
 * @throws std::runtime_error Neplatný vstup, neúspěšná analýza nebo zrušení.
 * @pre Voláno v serializovaném kontextu convert(), bez změn alokátorů.
 */
Result audio_source(const TapeDocument &doc, const Bytes &source, const Options &o, Progress &progress);

/**
 * @brief Nahradí celé nálezy uvnitř výřezu novou analýzou stejného WAV.
 * @param previous Původní neměnný výsledek, může už obsahovat dříve opakované výřezy.
 * @param section Vlastní nový výsledek samostatného dekódování výběru v absolutních rámcích.
 * @pre Obě analýzy patří téže neměnné nahrávce. Volající do previous nezapisuje.
 * @return Nový souhrn včetně TMZ a úplné mapy pokrytí. Diagnostika patří výřezu.
 * Chyba v error při překročení hranic, rozdělení nálezu, poklesu počtu
 * rozpoznaných či nepoškozených programů nebo neuložitelném výřezu.
 * @post Původní analýza zůstává beze změny. Upozornění obou běhů se zachovají.
 * @throws std::bad_alloc Při nedostatku paměti.
 */
Result retryScan(const Result &previous,Result section);

/**
 * @brief Znovu provede analýzu a následné výřezy z ověřené relace.
 * @param doc Index WAV odpovídající zdroji.
 * @param source Původní neměnný WAV platný po celé volání.
 * @param passes Ověřené parametry z relace se shodným otiskem WAV.
 * @param progress Sdílený stav a žádost o zrušení mezi fázemi.
 * @pre Volá pracovní vlákno mimo zámek převodu. Vstupy se nemění.
 * @return Celý výsledek nebo chyba v error bez částečně sestaveného výstupu.
 * @throws std::bad_alloc Při nedostatku paměti.
 */
Result replayScan(const TapeDocument &doc,const Bytes &source,const std::vector<Options> &passes,Progress &progress);

/**
 * @brief Sestaví TMZ z výsledků dekódování se zprávami o opravách.
 * @param findings Výsledky v časovém pořadí, nemění se.
 * @param single Index jedné položky nebo -1 pro všechny.
 * @return Vlastněný soubor, prázdný při chybějícím či neúplném bloku.
 */
Bytes decoded_tape(const std::vector<Finding> &findings, int single = -1);
}

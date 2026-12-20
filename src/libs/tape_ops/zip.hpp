/**
 * @file zip.hpp
 * @brief Výběr páskových položek z neměnného snímku běžného ZIPu.
 */
#pragma once
#include "tape_ops.hpp"

namespace tape {
/**
 * @brief Vlastník obrazu ZIP a seznamu jeho otevřitelných položek.
 * @invariant Adresář po vytvoření nelze měnit. Položky obsahují pouze ověřené rozsahy
 * v soukromém obrazu, názvy se nikdy nepoužívají jako cesta k zápisu.
 */
class Zip {
public:
    /** @brief Názvy a velikosti v pořadí centrálního adresáře. Bez odkazů do externích dat. */
    struct Member {
        std::string name; /**< Relativní jméno v UTF-8 včetně podadresářů. */
        unsigned size; /**< Počet bajtů po rozbalení. */
        unsigned offset; /**< Pozice prvního komprimovaného bajtu v obrazu. */
        unsigned packed; /**< Délka dat před rozbalením, bez lokální hlavičky. */
        unsigned method; /**< Nula pro přímé uložení, osm pro Deflate. */
        uint32_t crc; /**< Očekávané CRC-32 rozbalených dat. */
    };

    /** @brief Ověří centrální a místní hlavičky a vybere známé přípony.
     * @param data Přebíraný obraz jediného svazku do 128 MiB.
     * @pre Nevyžaduje soubory ani inicializaci GUI. Objekt se nezveřejní před dokončením.
     * @post Obsah zůstává komprimovaný. Bez zápisu na disk.
     * @throws std::runtime_error Neplatná struktura, nepodporované rozšíření, nebezpečná
     * cesta, překročení limitu nebo prázdný výběr.
     * @throws std::bad_alloc Při nedostatku paměti.
     */
    explicit Zip(Bytes data);

    /** @brief Poskytne neměnný index bez čtení a bez alokace.
     * @return Vypůjčený seznam platný do přesunu či zániku objektu. */
    const std::vector<Member> &members() const noexcept { return list; }

    /** @brief Rozbalí jednu položku do paměti a ověří velikost, konec proudu a CRC.
     * @param index Index do members() od nuly.
     * @param cancel Vypůjčený příznak zrušení. Lze měnit z jiného vlákna.
     * @return Vlastní úplný snímek jediného souboru, bez změny archivu.
     * @pre Objekt nesmí být během čtení přesunut. Současné čtení je přípustné.
     * @throws std::runtime_error Neplatný výběr, zrušení nebo chyba dat.
     * @throws std::bad_alloc Při nedostatku paměti.
     */
    Bytes extract(size_t index,const std::atomic<bool> &cancel) const;

private:
    Bytes image; /**< Úplný zdroj bez závislosti na pozdějších změnách na disku. */
    std::vector<Member> list; /**< Podmnožina vhodná pro páskový editor. */
};
}

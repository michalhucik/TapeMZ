# Vzorky pro testy GUI

Malé pásky pro testy, které musí běžet i v kopii repozitáře bez adresáře `tstdata/`. Žádná neobsahuje cizí program.

| Soubor | Obsah |
| --- | --- |
| `emutest.mzf` | Jeden program, hlavička a 1024 bajtů. Tělo je skok na sebe a řada 0 až 255. |
| `speed_2x.mzt` | Čtyři záznamy: program, záznam CMTSPEED pro dvojnásobnou rychlost a dvě části typu 11h. Těla jsou opakovatelná směs bajtů. |
| `rom-800-nominal.tmz` | Blok 46h s profilem ROM-800-NOMINAL bez volby profilu, tělo má 4 bajty. |
| `rom-800-exact.tmz` | Blok 46h s profilem ROM-800-EXACT a programem z `emutest.mzf`. |

První dva soubory vyrábí `make_samples.py`, `make test` hlídá, že se od něj neliší. Bloky TMZ jsou ručně sestavené
testovací vektory formátu TMZ v1.1.

Testy spoléhají na velikosti záznamů, počet položek i otisky, při změně vzorku je pusť všechny (`make test-gui`).

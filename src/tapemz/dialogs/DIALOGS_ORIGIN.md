# Původ vrstvy dialogů

Převzato z projektu mzdisk, commit `f7f6ebcc` (2026-12-19). Vrstvu vede zatím
mzdisk, druhá vlastní vrstva se nezakládá. Jména `mzdisk_dlg_*` a `MZDISK_*`
zůstala, aby šly obě kopie porovnat.

| Soubor | Zdroj v mzdisku | Úpravy |
|---|---|---|
| `dialogs_imgui.h/.cpp` | `src/mzdisk/dialogs_imgui.h/.cpp` | jen cesty include a vynechaná čísla chyb v komentářích |
| `dialogs.h/.c` | `src/mzdisk/dialogs.h/.c` | navíc vynechané části pro disky |
| `tests/gui/test_dialogs_imgui.cpp` | `tests/gui/test_dialogs_imgui.cpp` | cesty include, složka písem, chyba zadaná textem místo kódu disku |
| `tests/gui/test_framework.h` | `tests/test_framework.h` | bez dočasných adresářů |

Vynechané části `dialogs.h/.c`: důvody chyb pro kódy `en_MZDSK_RES`
a `en_MZDSK_QD_RES`, `mzdisk_dlg_target_reason()`, `mzdisk_dlg_open_failure_note()`,
`mzdisk_dlg_error_set_res()`, `mzdisk_dlg_dup_to_mode()`,
`mzdisk_dlg_save_failure_text()` a `mzdisk_dlg_append_file_error()`.
Délka cesty `MZDISK_CONFIG_PATH_MAX` je v `dialogs.h`, mzdisk ji má v `config.h`.

Dotazy TapeMZ! nad touto vrstvou jsou v `question.hpp/.cpp`.

Vrstva dialogy nevnořuje: dotaz čeká, dokud je otevřené jiné modální okno.
Potvrzení uvnitř Nastavení se proto kreslí samostatně.

# Detekce platformy: MSYS2/MinGW vs Linux/POSIX
# Pozn: MSYS2 make neimportuje promennou OS, pouzijeme MSYSTEM (nastavuje MSYS2)
ifneq ($(MSYSTEM),)
    # MSYS2/MinGW: GCC linker (collect2) vyzaduje zapisovatelny TEMP adresar
    export TEMP := $(shell cygpath -w /tmp)
    export TMP  := $(TEMP)
    CMAKE_CONFIGURE = cmake --preset default -B "$(BUILD_DIR)"
    EXE_SUFFIX := .exe
else
    CMAKE_CONFIGURE = cmake -B "$(BUILD_DIR)"
    EXE_SUFFIX :=
endif

BUILD_DIR := build
HTML_BUILD = $(BUILD_DIR)/html-docs
GUI_ENV = TAPEMZ_PACKAGE_BUILD="$(BUILD_DIR)/desktop" TAPEMZ_PACKAGE_HTML="$(HTML_BUILD)"
JOBS      := $(shell nproc)

# Seznam testu spoustenych prikazem "make test".
# test_ic_wav neni zahrnut - vyzaduje povinne argumenty (je pro rucni pouziti).
TESTS := \
    test_tape_document \
    test_cpm_roundtrip \
    test_fm_header_only \
    test_fm_copy2 \
    test_fm_recovery \
    test_wav_formats \
    test_tmz_blocks_parse \
    test_tmz_tlv \
    test_cmtspeed \
    test_mztape_pulses \
    test_tmz_mzfile \
    test_tmz_fuzz \
    test_tzx_level \
    test_tzx_csw \
    test_tmz_player_level \
    test_mzcmt_fm \
    test_mzcmt_manchester \
    test_tmz_part_manchester \
    test_tmz_part_fm \
    test_tmz_v2_ref \
    test_tmz_profile \
    test_tmz_player_mzfile \
    test_tmz_v1legacy \
    test_mzf_terminator \
    test_tmz_v1conv \
    test_tmz_mzt \
    test_tzx_load \
    test_turbo_readpoint \
    test_turbo_roundtrip \
    test_tmz_player_turbo \
    test_mz80b_roundtrip \
    test_cpmtape_roundtrip \
    test_fsk_roundtrip \
    test_slow_roundtrip \
    test_direct_roundtrip \
    test_fsk_tape_roundtrip \
    test_slow_tape_roundtrip \
    test_direct_tape_roundtrip \
    test_tape_body_crc \
    test_direct_tape_wav \
    test_bsd_wav \
    test_bsd_incomplete \
    test_zx_roundtrip \
    test_ic_normal \
    test_ic_turbo_files \
    test_tc_normal \
    test_wav_analyzer_pulses \
    test_tc_loader_all \
    test_ic_loader_all \
    test_ic_sinclair_all

.PHONY: all clean configure rebuild test html-docs portable portable-clean release release-clean \
        install uninstall gui gui-test gui-package

# Python pro CLI testy a skripty; přednost má python3
# (některé distribuce Linuxu příkaz python nemají)
PYTHON ?= $(shell command -v python3 >/dev/null 2>&1 && echo python3 || echo python)


all: cli

# Oddělená konfigurace ponechá sestavení nástrojů bez závislosti na SDL3.
GUI_PROBE_DIR ?= build-gui-probe
GUI_CLICK_DIR := $(BUILD_DIR)/desktop-click
# Soukromé vzorky tstdata/ se přidají, jen když v repozitáři jsou.
GUI_TEST_FILES ?= $(wildcard tests/data/speed_2x.mzt tests/data/*.tmz tstdata/tmz-v2/*.tmz tests/data/emutest.mzf)

# Stejné cíle jako v mzdisku, běžné sestavení neobsahuje sondu.
.PHONY: gui-probe gui-probe-clean test-gui gui-harness locale locale-clean gui-clean gui-rebuild
PO_FILES := $(wildcard src/locale/*/LC_MESSAGES/tapemz.po)
MO_DIST := $(patsubst src/locale/%,locale/%,$(PO_FILES:.po=.mo))
locale: $(MO_DIST)

# Popisy typů bloků se překládají až v rozhraní. Knihovny vracejí stabilní klíče.
GUI_MESSAGES := src/tapemz/*.cpp src/tapemz/uikit/*.cpp src/tapemz/dialogs/dialogs.c src/tapemz/dialogs/dialogs_imgui.cpp src/tapemz/vendor/igfd/ImGuiFileDialogConfig.h \
    src/tapemz/vendor/igfd/ImGuiFileDialog.cpp src/tapemz/guide.inc src/libs/tape_ops/*.cpp \
    src/libs/wav_analyzer/wav_analyzer_types.c src/libs/tzx/tzx.c src/libs/tmz/tmz.c \
    src/libs/tape_document/tape_document.c

.PHONY: locale-pot locale-test
# Při kontrole neaktualizovat verzovanou šablonu, jinak by se skrylo její zastarání.
locale-test: locale
	@mkdir -p $(BUILD_DIR)
	xgettext --language=C++ --from-code=UTF-8 --keyword=_ --keyword=_L --keyword=N_ --no-wrap \
	    -o $(BUILD_DIR)/gui-messages.pot $(GUI_MESSAGES)
	msgcmp src/locale/cs/LC_MESSAGES/tapemz.po $(BUILD_DIR)/gui-messages.pot
	msgcmp --use-untranslated src/locale/tapemz.pot $(BUILD_DIR)/gui-messages.pot
	msgcmp --use-untranslated $(BUILD_DIR)/gui-messages.pot src/locale/tapemz.pot
	$(PYTHON) tests/gui-harness/catalogs.py $(BUILD_DIR)/gui-messages.pot

locale-pot:
	xgettext --language=C++ --from-code=UTF-8 --keyword=_ --keyword=_L --keyword=N_ --sort-output --no-wrap \
	    --package-name=TapeMZ --package-version=$(GUI_VERSION) -o src/locale/tapemz.pot \
	    $(GUI_MESSAGES)

locale/%/LC_MESSAGES/tapemz.mo: src/locale/%/LC_MESSAGES/tapemz.po
	@mkdir -p $(@D)
	msgfmt --check -o $@ $<

locale-clean:
	$(RM) $(MO_DIST) $(addprefix $(BUILD_DIR)/desktop/,$(MO_DIST))

gui-probe: locale
	cmake -S . -B $(GUI_PROBE_DIR) -G Ninja -DBUILD_GUI=ON -DTAPEMZ_UI_PROBE=ON
	cmake --build $(GUI_PROBE_DIR) --target tapemz test_tape_ops -j$(JOBS)
	$(PYTHON) scripts/gui_manual.py $(GUI_PROBE_DIR)

# Běžná aplikace, která navíc na vyžádání vypíše prvky okna pro tests/gui-click/. Nedistribuuje se.
.PHONY: gui-click-probe gui-click-probe-clean
gui-click-probe: locale
	cmake -S . -B $(GUI_CLICK_DIR) -G Ninja -DBUILD_GUI=ON -DTAPEMZ_UI_PROBE=OFF -DTAPEMZ_CLICK_PROBE=ON
	cmake --build $(GUI_CLICK_DIR) --target tapemz -j$(JOBS)
	$(PYTHON) scripts/gui_manual.py $(GUI_CLICK_DIR)

gui-click-probe-clean:
	$(RM) -r "$(GUI_CLICK_DIR)"

# Souběžné kroky zkrátí běh, např. GUI_HARNESS_JOBS=6. Okna pod jednou plochou X11 si berou fokus, tam ponechat 1.
GUI_HARNESS_JOBS ?= 1
gui-harness: gui-probe
	$(PYTHON) -B tests/gui-harness/runner.py $(GUI_PROBE_DIR)/tapemz$(EXE_SUFFIX) --jobs $(GUI_HARNESS_JOBS)

test-gui: locale-test gui-test gui-harness

# Záznam známého programu přes souborový ovladač SDL bez přístupu k mikrofonu.
.PHONY: test-gui-audio
test-gui-audio: gui
	cmake --build $(BUILD_DIR)/desktop --target test_tape_deck -j$(JOBS)
	$(PYTHON) -B tests/tape/record_signal.py "$(BUILD_DIR)/desktop/test_tape_deck$(EXE_SUFFIX)"

# Řídké soubory umožní dosáhnout meze rekordéru a zkontrolovat poslední minutu kazety.
.PHONY: test-gui-long
test-gui-long: locale-test gui-probe
	cmake --build $(GUI_PROBE_DIR) --target test_tape_deck test_tape_batch -j$(JOBS)
	TAPEMZ_TEST_LONG=1 $(GUI_PROBE_DIR)/test_tape_deck$(EXE_SUFFIX)
	$(PYTHON) -B tests/gui-harness/long_wave.py $(GUI_PROBE_DIR)/test_tape_batch$(EXE_SUFFIX) $(GUI_PROBE_DIR)/tapemz$(EXE_SUFFIX)
	$(PYTHON) -B tests/gui-harness/runner.py $(GUI_PROBE_DIR)/tapemz$(EXE_SUFFIX) --long-recording

# Patičky nápovědy a informací o aplikaci přímo z vykreslených pixelů ve skrytém okně.
.PHONY: test-gui-footer-dpi
test-gui-footer-dpi: locale-test gui
	$(PYTHON) -B tests/gui-harness/footer.py "$(BUILD_DIR)/desktop/tapemz$(EXE_SUFFIX)"

# Všechna měřítka a jazyky v obou velikostech okna. Zkouška zapisuje jen do dočasných složek.
.PHONY: test-gui-export-dpi
test-gui-export-dpi: locale-test gui-probe
	$(PYTHON) tests/gui-harness/runner.py $(GUI_PROBE_DIR)/tapemz$(EXE_SUFFIX) --export-dpi

# Tentýž náhled, souhlas a výběr cíle bez událostí myši.
.PHONY: test-gui-export-keys-dpi
test-gui-export-keys-dpi: locale-test gui-probe
	$(PYTHON) tests/gui-harness/runner.py $(GUI_PROBE_DIR)/tapemz$(EXE_SUFFIX) --export-keys-dpi

# Cesta klávesnicí z úvodu do chybného programu a zpět pro všechny velikosti, jazyky a měřítka.
.PHONY: test-gui-navigation-dpi
test-gui-navigation-dpi: locale-test gui-probe
	$(PYTHON) tests/gui-harness/runner.py $(GUI_PROBE_DIR)/tapemz$(EXE_SUFFIX) --navigation-dpi

# Rušená stereofonní nahrávka, ruční obnova i dávka s hysterezí ve všech jazycích.
.PHONY: test-gui-recovery-dpi
test-gui-recovery-dpi: locale-test gui-probe
	$(PYTHON) -B tests/gui-harness/runner.py $(GUI_PROBE_DIR)/tapemz$(EXE_SUFFIX) --recovery-dpi

# Kontrola příruček ve skutečném prohlížeči s odděleným profilem.
.PHONY: test-gui-manual
test-gui-manual: gui
	$(PYTHON) -B tests/gui-harness/manual_browser.py $(BUILD_DIR)/desktop

# Prohlížeč, výběr více souborů a ruční zadání cest v obou velikostech okna.
.PHONY: test-gui-browser-dpi
test-gui-browser-dpi: locale-test gui-probe
	$(PYTHON) -B tests/gui-harness/runner.py $(GUI_PROBE_DIR)/tapemz$(EXE_SUFFIX) --browser-dpi

# Jazyk systému a přepínače nastavení včetně uložení pro obě velikosti oken.
.PHONY: test-gui-settings-dpi
test-gui-settings-dpi: locale-test gui-probe
	$(PYTHON) tests/gui-harness/runner.py $(GUI_PROBE_DIR)/tapemz$(EXE_SUFFIX) --settings-dpi

# Spojování po dvojicích v MZT i TMZ, všechna rozložení a jazyky.
.PHONY: test-gui-join-dpi
test-gui-join-dpi: locale-test gui-probe
	$(PYTHON) tests/gui-harness/runner.py $(GUI_PROBE_DIR)/tapemz$(EXE_SUFFIX) --join-dpi

# Na neaktivní ploše Windows se zkouší běžná aplikace a zvlášť klávesy s náhradním fokusem.
.PHONY: test-gui-win32
test-gui-win32: gui gui-probe
	$(PYTHON) -B tests/gui-harness/launch.py "$(BUILD_DIR)/desktop/tapemz$(EXE_SUFFIX)"
	$(PYTHON) -B tests/gui-harness/windows_desktop.py "$(BUILD_DIR)/desktop/tapemz$(EXE_SUFFIX)"
	$(PYTHON) -B tests/gui-harness/windows_desktop.py "$(GUI_PROBE_DIR)/tapemz$(EXE_SUFFIX)" --keys

# Samostatné Xvfb pro vstup XKB i výměnu dat mezi procesy. Žádné události na ploše uživatele.
.PHONY: test-gui-x11
test-gui-x11: gui gui-probe
	$(PYTHON) -B tests/gui-harness/launch.py "$(BUILD_DIR)/desktop/tapemz$(EXE_SUFFIX)"
	$(PYTHON) -B tests/gui-harness/keyboard_x11.py $(BUILD_DIR)/desktop/tapemz
	$(PYTHON) -B tests/gui-harness/keyboard_x11.py $(GUI_PROBE_DIR)/tapemz --lost-release
	SDL_VIDEO_DRIVER=x11 LIBGL_ALWAYS_SOFTWARE=1 xvfb-run -a $(PYTHON) -B tests/gui-harness/clipboard.py $(GUI_PROBE_DIR)/tapemz --replace-test-clipboard

# Porovnání dávkového a přímého převodu s CLI, volitelně také nad kopiemi místní sbírky a sadou wavsrc.
.PHONY: test-integration
test-integration: cli gui
	cmake --build $(BUILD_DIR)/desktop --target test_tape_ops test_tape_batch test_tape_revision -j$(JOBS)
	$(BUILD_DIR)/desktop/test_tape_ops$(EXE_SUFFIX) --signals
	$(PYTHON) -B tests/tape/integration.py --cli "$(BUILD_DIR)" --gui "$(BUILD_DIR)/desktop" --suffix="$(EXE_SUFFIX)" $(if $(TAPE_CORPUS),--corpus "$(TAPE_CORPUS)") $(if $(TAPE_WAV_PROJECT),--wave-library "$(TAPE_WAV_PROJECT)")

gui-probe-clean:
	$(RM) -r "$(GUI_PROBE_DIR)"

gui-clean:
	$(RM) -r $(BUILD_DIR)/desktop

gui-rebuild: gui-clean
	$(MAKE) gui

gui: locale
	cmake -S . -B $(BUILD_DIR)/desktop -G Ninja -DBUILD_GUI=ON -DTAPEMZ_UI_PROBE=OFF
	cmake --build $(BUILD_DIR)/desktop --target tapemz -j$(JOBS)
	$(PYTHON) scripts/gui_manual.py $(BUILD_DIR)/desktop

# Vývojový ZIP pro Windows vzniká samostatně, bez nástrojů CLI a lokálních dat.
gui-package: gui
	$(GUI_ENV) $(PYTHON) scripts/package_gui.py

# Ověření přednosti ovladačů na ploše, která poskytuje Wayland i X11.
.PHONY: test-gui-video
test-gui-video: gui
	$(PYTHON) -B tests/gui-harness/video.py "$(BUILD_DIR)/desktop/tapemz$(EXE_SUFFIX)" --dual

gui-test: gui
	$(PYTHON) -B tests/gui-harness/video.py "$(BUILD_DIR)/desktop/tapemz$(EXE_SUFFIX)"
	cmake --build $(BUILD_DIR)/desktop --target test_tape_document test_tape_export test_tape_ops test_tape_deck test_tape_revision test_tape_session test_tape_batch test_records_model test_tape_manager test_emulator_cancel test_panels_imgui test_save_flow test_window_layout test_hex_edit test_feedback test_dialogs_imgui -j$(JOBS)
	$(BUILD_DIR)/desktop/test_tape_document$(EXE_SUFFIX)
	$(BUILD_DIR)/desktop/test_tape_export$(EXE_SUFFIX)
	$(PYTHON) tests/tape/concurrent.py $(BUILD_DIR)/desktop/test_tape_export$(EXE_SUFFIX)
	$(BUILD_DIR)/desktop/test_tape_ops$(EXE_SUFFIX)
	$(BUILD_DIR)/desktop/test_tape_revision$(EXE_SUFFIX)
	$(BUILD_DIR)/desktop/test_tape_batch$(EXE_SUFFIX)
	$(PYTHON) -B tests/tape/batch_matrix.py $(BUILD_DIR)/desktop/test_tape_batch$(EXE_SUFFIX)
	$(PYTHON) tests/tape/interrupted.py $(BUILD_DIR)/desktop/test_tape_batch$(EXE_SUFFIX)
	$(PYTHON) -B tests/tape/zip_import.py $(BUILD_DIR)/desktop/test_tape_batch$(EXE_SUFFIX)
	$(BUILD_DIR)/desktop/test_tape_deck$(EXE_SUFFIX)
	$(BUILD_DIR)/desktop/test_tape_session$(EXE_SUFFIX)
	$(BUILD_DIR)/desktop/test_records_model$(EXE_SUFFIX)
	$(BUILD_DIR)/desktop/test_tape_manager$(EXE_SUFFIX)
	$(BUILD_DIR)/desktop/test_emulator_cancel$(EXE_SUFFIX)
	$(BUILD_DIR)/desktop/test_panels_imgui$(EXE_SUFFIX)
	$(BUILD_DIR)/desktop/test_save_flow$(EXE_SUFFIX)
	$(BUILD_DIR)/desktop/test_window_layout$(EXE_SUFFIX)
	$(BUILD_DIR)/desktop/test_hex_edit$(EXE_SUFFIX)
	$(BUILD_DIR)/desktop/test_feedback$(EXE_SUFFIX)
	$(BUILD_DIR)/desktop/test_dialogs_imgui$(EXE_SUFFIX)
	$(BUILD_DIR)/desktop/tapemz$(EXE_SUFFIX) --smoke $(GUI_TEST_FILES)
	TAPEMZ_BROWSER=1 $(BUILD_DIR)/desktop/tapemz$(EXE_SUFFIX) --smoke
ifneq (,$(filter Windows_NT x11,$(OS) $(SDL_VIDEO_DRIVER)))
	TAPEMZ_WINDOWS=1 $(BUILD_DIR)/desktop/tapemz$(EXE_SUFFIX) --smoke tests/data/speed_2x.mzt tests/data/emutest.mzf
endif

# Zachování cest pro starší skripty, společné cíle s mzdiskem.
.PHONY: cli libs libs-clean libs-rebuild cli-clean cli-rebuild test-libs test-cli test-cli-refdata docs-html \
        portable-cli portable-gui portable-full portable-cli-clean portable-gui-clean release-cli release-gui

libs: configure
	cmake --build $(BUILD_DIR) --target tapemz_libs -j$(JOBS)

cli: configure
	cmake --build $(BUILD_DIR) --target tapemz_cli -j$(JOBS)

# CMake uklízí objekty i binární výstupy pouze zvolené skupiny.
.PHONY: tests-clean docs-html-clean test-make
libs-clean cli-clean tests-clean:
	@if [ -f "$(BUILD_DIR)/Makefile" ]; then \
	    $(MAKE) configure && cmake -E chdir "$(BUILD_DIR)" cmake -P "$@.cmake"; \
	fi

test-make:
	$(PYTHON) -B tests/tape/build_targets.py $(TOOLS)

libs-rebuild: libs-clean
	$(MAKE) libs
cli-rebuild: cli-clean
	$(MAKE) cli

configure: $(BUILD_DIR)/Makefile

$(BUILD_DIR)/Makefile: CMakeLists.txt
	$(CMAKE_CONFIGURE)

# Zachováme konfiguraci a starší vydání. Úklidy nad společným stromem spouštíme postupně.
.NOTPARALLEL: clean
clean: libs-clean cli-clean tests-clean gui-clean gui-probe-clean locale-clean portable-clean release-clean docs-html-clean

rebuild: clean
	$(MAKE) cli
	$(MAKE) gui

DOCS_SRC := docs

# Veřejné HTML v repozitáři obnovuje jen původní explicitní cíl html-docs.
docs-html: docs-html-deps
	$(PYTHON) scripts/md2html.py $(DOCS_SRC) "$(HTML_BUILD)"

docs-html-clean:
	$(RM) -r "$(HTML_BUILD)"

.PHONY: docs-html-deps
docs-html-deps:
	@$(PYTHON) -c "import markdown" || { echo "HTML documentation requires Python Markdown."; exit 1; }

html-docs: docs-html-deps
	@echo "=== Generating HTML docs from $(DOCS_SRC)/ ==="
	@$(PYTHON) scripts/md2html.py $(DOCS_SRC)
	@echo "=== Done ==="

# --- Portable distribuce a archiv vydání ---
#
# Verze vydání celé sady nástrojů (tag vX.Y.Z ve veřejném repozitáři).
# Nezávisí na verzi formátu TMZ ani na verzích jednotlivých nástrojů.
RELEASE_VERSION := 1.3.0

# Nástroje, které jdou do balíku (ty, které mají uživatelský manuál).
TOOLS := tmzinfo mzf2tmz tmz2mzf tmz2wav wav2tmz tap2tmz tmz2tap tmzconv tmzedit \
         dat2bsd bsd2dat

PORTABLE_NAME := tapemz-cli-$(RELEASE_VERSION)
PORTABLE_DIR  := portable/$(PORTABLE_NAME)
PORTABLE_ZIP  := portable/$(PORTABLE_NAME).zip

# `make portable` sestaví balík do adresáře s verzí v názvu:
#   portable/tapemz-cli-X.Y.Z/
#     bin/               - nástroje
#     docs/cz/, docs/en/ - dokumentace v Markdownu a čerstvě sestaveném HTML
#     README.md, README_cz.md, LICENSE (pokud v kořeni existuje)
#
# Binárky z MSYS2 UCRT64 závisejí jen na KERNEL32.dll a api-ms-win-crt-*.dll
# (součást Windows 10/11), proto se k nim žádné DLL nepřibalují. Cíl to na
# Windows kontroluje přes objdump a při jiné závislosti skončí chybou.
GUI_VERSION := 0.1.0-dev
GUI_NAME := tapemz-gui-$(GUI_VERSION)

# Balíček GUI s přibalenými DLL je určen pro MSYS2 UCRT64.
portable: portable-cli portable-gui
portable-full: portable
release: release-cli release-gui

portable-gui: gui docs-html
	$(GUI_ENV) $(PYTHON) scripts/package_gui.py --portable $(GUI_NAME)

portable-gui-clean:
	$(RM) -r portable/$(GUI_NAME)

release-gui: portable-gui
	$(GUI_ENV) $(PYTHON) scripts/package_gui.py --release $(GUI_NAME)

# Aplikace TapeMZ.app s přibalenými knihovnami, jen na macOS. Na rozdíl od portable-gui ji jde otevřít
# z Finderu, pustit na ni soubor a nepotřebuje Homebrew. Stavbu popisuje scripts/macos_app.py.
.PHONY: portable-mac portable-mac-clean
portable-mac: gui docs-html
	$(GUI_ENV) $(PYTHON) scripts/macos_app.py $(GUI_VERSION)

portable-mac-clean:
	$(RM) -r portable/$(GUI_NAME)-macos-*

# Kontrola používá výhradně místně sestavené archivy a běžný profil bez sond.
# Volitelná kontrola obou ZIPů včetně přesunu oken a restartu na neveřejné ploše.
.PHONY: test-gui-package-win32
test-gui-package-win32: release-gui $(if $(EXE_SUFFIX),gui-package)
	$(GUI_ENV) $(PYTHON) -B tests/gui-harness/packaged.py "$(GUI_NAME)" --win32

.PHONY: test-gui-package
test-gui-package: release-gui $(if $(EXE_SUFFIX),gui-package)
	$(GUI_ENV) $(PYTHON) -B tests/gui-harness/packaged.py "$(GUI_NAME)"

portable-cli: cli docs-html
	@echo "=== Building portable package in $(PORTABLE_DIR)/ ==="
	@rm -rf $(PORTABLE_DIR)
	@mkdir -p $(PORTABLE_DIR)/bin $(PORTABLE_DIR)/docs/cz/ $(PORTABLE_DIR)/docs/en/
	@for t in $(TOOLS); do cp $(BUILD_DIR)/$$t$(EXE_SUFFIX) $(PORTABLE_DIR)/bin/ || exit 1; done
	@cp $(DOCS_SRC)/cz/*.md $(PORTABLE_DIR)/docs/cz/
	@cp $(DOCS_SRC)/en/*.md $(PORTABLE_DIR)/docs/en/
	@cp -R $(DOCS_SRC)/cz/img $(PORTABLE_DIR)/docs/cz/
	@cp -R $(DOCS_SRC)/en/img $(PORTABLE_DIR)/docs/en/
	@cp $(DOCS_SRC)/en/TapeMZ.md $(PORTABLE_DIR)/README.md
	@cp $(DOCS_SRC)/cz/TapeMZ.md $(PORTABLE_DIR)/README_cz.md
	@if [ -f LICENSE ]; then cp LICENSE $(PORTABLE_DIR)/; else echo "--- LICENSE not present, skipped ---"; fi
	@for lang in cz en; do \
	    for src in $(DOCS_SRC)/$$lang/*.md; do \
	        name=$${src##*/}; \
	        cp "$(HTML_BUILD)/$$lang/$${name%.md}.html" "$(PORTABLE_DIR)/docs/$$lang/" || exit 1; \
	    done; \
	done
	@if [ -n "$(EXE_SUFFIX)" ]; then \
	    extra=$$(for f in $(PORTABLE_DIR)/bin/*$(EXE_SUFFIX); do objdump -p $$f | grep 'DLL Name'; done \
	        | grep -v -i -E 'KERNEL32\.dll|api-ms-win-crt-' | sort -u); \
	    if [ -n "$$extra" ]; then \
	        echo "ERROR: tools depend on DLLs that are not part of Windows:"; echo "$$extra"; exit 1; \
	    fi; \
	    echo "--- DLL check: only KERNEL32.dll and api-ms-win-crt-*.dll ---"; \
	fi
	@echo "=== Done: $(PORTABLE_DIR)/ ==="

portable-clean: portable-cli-clean portable-gui-clean portable-mac-clean

portable-cli-clean:
	@rm -rf $(PORTABLE_DIR)
	@if [ -d portable ] && [ -z "$$(ls -A portable 2>/dev/null)" ]; then rmdir portable; fi

# `make release` zabalí portable/tapemz-cli-X.Y.Z/ do portable/tapemz-cli-X.Y.Z.zip.
# Archiv obsahuje adresář s verzí v názvu. Vyžaduje příkaz zip.
release-cli: portable-cli
	@echo "=== Creating $(PORTABLE_ZIP) ==="
	@rm -f $(PORTABLE_ZIP)
	@cd portable && zip -rq $(PORTABLE_NAME).zip $(PORTABLE_NAME)
	@echo "=== Done: $(PORTABLE_ZIP) ==="

# Kontrola binárek a návodů i spuštění CLI z rozbaleného archivu mimo pracovní strom.
.PHONY: test-cli-package test-package
test-cli-package: release-cli
	$(PYTHON) -B tests/tape/packaged_cli.py "$(PORTABLE_ZIP)" "$(BUILD_DIR)" "$(DOCS_SRC)" $(TOOLS)

test-package: test-cli-package test-gui-package

release-clean:
	$(RM) portable/$(GUI_NAME).zip $(PORTABLE_ZIP)
	@if [ -d portable ] && [ -z "$$(ls -A portable 2>/dev/null)" ]; then rmdir portable; fi

# --- Instalace (nástroje a dokumentace) ---
#
# Umístění:
#   $(BINDIR)/      - nástroje ze seznamu TOOLS
#   $(DOCDIR)/cz/   - česká dokumentace (.md)
#   $(DOCDIR)/en/   - anglická dokumentace (.md)
#   $(DOCDIR)/      - README.md, README_cz.md, LICENSE (pokud v kořeni existuje)
#
# Výchozí PREFIX je /usr/local. Příklady:
#   make install PREFIX=$$HOME/.local
#   make install DESTDIR=/tmp/stage     (pro balíčkování: /tmp/stage/usr/local/...)
#
# `make uninstall` odebere jen soubory, které `make install` vytvořil;
# adresáře maže, jen když zůstanou prázdné. Volá se se stejnými proměnnými.
PREFIX  ?= /usr/local
BINDIR  ?= $(PREFIX)/bin
DOCDIR  ?= $(PREFIX)/share/doc/tapemz
DESTDIR ?=

# Jednotlivé části lze nasadit samostatně stejně jako v mzdisku.
.PHONY: install-cli install-cli-docs uninstall-cli uninstall-cli-docs
install: install-cli install-cli-docs
uninstall: uninstall-cli uninstall-cli-docs

install-cli: cli
	@echo "=== Installing TapeMZ tools $(RELEASE_VERSION) into $(DESTDIR)$(PREFIX) ==="
	@install -d "$(DESTDIR)$(BINDIR)"
	@for t in $(TOOLS); do \
	    install -m 0755 $(BUILD_DIR)/$$t$(EXE_SUFFIX) "$(DESTDIR)$(BINDIR)/" || exit 1; \
	done

install-cli-docs:
	@echo "=== Installing CLI documentation into $(DESTDIR)$(DOCDIR) ==="
	@install -d "$(DESTDIR)$(DOCDIR)/cz/img/" "$(DESTDIR)$(DOCDIR)/en/img/"
	@install -m 0644 $(DOCS_SRC)/cz/*.md "$(DESTDIR)$(DOCDIR)/cz/"
	@install -m 0644 $(DOCS_SRC)/en/*.md "$(DESTDIR)$(DOCDIR)/en/"
	@install -m 0644 $(DOCS_SRC)/cz/img/*.png "$(DESTDIR)$(DOCDIR)/cz/img/"
	@install -m 0644 $(DOCS_SRC)/en/img/*.png "$(DESTDIR)$(DOCDIR)/en/img/"
	@install -m 0644 $(DOCS_SRC)/en/TapeMZ.md "$(DESTDIR)$(DOCDIR)/README.md"
	@install -m 0644 $(DOCS_SRC)/cz/TapeMZ.md "$(DESTDIR)$(DOCDIR)/README_cz.md"
	@if [ -f LICENSE ]; then install -m 0644 LICENSE "$(DESTDIR)$(DOCDIR)/"; fi

uninstall-cli:
	@echo "=== Uninstalling TapeMZ tools from $(DESTDIR)$(PREFIX) ==="
	@for t in $(TOOLS); do rm -f "$(DESTDIR)$(BINDIR)/$$t$(EXE_SUFFIX)" || exit 1; done

uninstall-cli-docs:
	@echo "=== Uninstalling CLI documentation from $(DESTDIR)$(DOCDIR) ==="
	@for l in cz en; do \
	    for f in $(DOCS_SRC)/$$l/*.md; do rm -f "$(DESTDIR)$(DOCDIR)/$$l/$$(basename $$f)"; done; \
	    for f in $(DOCS_SRC)/$$l/img/*.png; do rm -f "$(DESTDIR)$(DOCDIR)/$$l/img/$$(basename $$f)"; done; \
	    rmdir "$(DESTDIR)$(DOCDIR)/$$l/img" 2>/dev/null || true; \
	    rmdir "$(DESTDIR)$(DOCDIR)/$$l" 2>/dev/null || true; \
	done
	@rm -f "$(DESTDIR)$(DOCDIR)/README.md" "$(DESTDIR)$(DOCDIR)/README_cz.md"
	@if [ -f LICENSE ] && cmp -s LICENSE "$(DESTDIR)$(DOCDIR)/LICENSE"; then rm -f "$(DESTDIR)$(DOCDIR)/LICENSE"; fi
	@rmdir "$(DESTDIR)$(DOCDIR)" 2>/dev/null || true
	@echo "=== Done ==="

# Testy v C ze seznamu TESTS, pak kontroly CLI (tests/cli/test_cli.py)
# a kontrola veřejných textů bez interních odkazů (tests/check_public_text.py).
# Python skripty potřebují Python; bez něj se přeskočí s výpisem SKIP.
test: test-libs test-cli
	@echo "=== All tests passed ==="
.NOTPARALLEL: test

test-libs: configure
	cmake --build $(BUILD_DIR) -j$(JOBS)
	@echo "=== Running tests ==="
	@cd $(BUILD_DIR) && for t in $(TESTS); do \
	    echo "--- $$t ---"; \
	    ./$$t$(EXE_SUFFIX) || exit 1; \
	done

# Syntetická referenční sada nepotřebuje soukromý atlas ani grafické knihovny.
test-cli-refdata: cli
	cmake --build $(BUILD_DIR) --target test_tape_document extract_preloader -j$(JOBS)
	@if command -v $(PYTHON) >/dev/null 2>&1; then \
	    $(PYTHON) tests/tape/reference.py --build "$(CURDIR)/$(BUILD_DIR)" --suffix="$(EXE_SUFFIX)"; \
	else \
	    echo "SKIP: $(PYTHON) not found, reference data tests not run"; \
	fi

test-cli: test-cli-refdata
	@echo "--- CLI tests ---"
	@if command -v $(PYTHON) >/dev/null 2>&1; then \
	    $(PYTHON) -B "$(CURDIR)/tests/data/make_samples.py" --check || exit 1; \
	    $(PYTHON) -B "$(CURDIR)/tests/cli/test_cli.py" "$(EXE_SUFFIX)" "$(CURDIR)/$(BUILD_DIR)" || exit 1; \
	    $(PYTHON) "$(CURDIR)/tests/cli/test_check_public_text.py" || exit 1; \
	    $(PYTHON) "$(CURDIR)/tests/check_public_text.py" || exit 1; \
	else \
	    echo "SKIP: $(PYTHON) not found, CLI tests not run"; \
	fi

# Volitelné cíle vývojového prostředí (soubor nemusí existovat).
-include devtools/emu-verify/emu-verify.mk

# Technická dokumentace TapeMZ! se generuje odděleně od uživatelských příruček.
.PHONY: docs-doxygen
docs-doxygen:
	mkdir -p build/doxygen
	doxygen Doxyfile.tapemz || { cat build/doxygen/warnings.log; exit 1; }

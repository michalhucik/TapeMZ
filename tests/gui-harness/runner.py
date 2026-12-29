"""Ověří nastavení, překlady, filtr dvou záznamů a vyhledávání v izolovaném GUI."""
from concurrent.futures import ThreadPoolExecutor
import csv
import gettext
import hashlib
import html
import json
import os
from pathlib import Path
import struct
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile

ROOT = Path(__file__).resolve().parents[2]


def write_profile(path, **values):
    """Zapíše desktop.conf: české malé okno se zapnutou historií, volby ho mění. Seznam zapíše klíč vícekrát."""
    data = dict(width=980, height=650, language="cs", places_width=245) | values
    rows = [f"{key}={item}\n" for key, value in data.items()
            for item in (value if isinstance(value, (list, tuple)) else [value])]
    path.write_text("# TapeMZ! settings\n" + "".join(rows), encoding="utf-8")


def read_profile(path):
    """Přečte desktop.conf jako slovník, každý klíč má seznam hodnot v pořadí ze souboru."""
    values = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        key, sep, value = line.partition("=")
        if sep:
            values.setdefault(key, []).append(value)
    return values


def history(values):
    """Vybere z read_profile() jen klíče historie."""
    return {key: value for key, value in values.items() if key in ("recent", "recent_folder", "open_folder", "save_folder")}


def check_sync(command, env):
    """Otevře dvě okna nad jedním dočasným profilem a ověří přenos bez restartu."""
    print("Testing cross-process settings sync", flush=True)
    ready = Path(env["TAPEMZ_CONFIG_DIR"]) / "desktop.conf.ready"
    with subprocess.Popen(command, env=dict(env, TAPEMZ_WATCH="1")) as peer:
        try:
            deadline = time.monotonic() + 30
            while not ready.exists():
                if peer.poll() is not None or time.monotonic() >= deadline:
                    raise RuntimeError("Settings listener did not start")
                time.sleep(0.05)
            subprocess.run(command, env=env, check=True, timeout=30)
            if peer.wait(timeout=15):
                raise RuntimeError("Settings did not propagate")
        finally:
            if peer.poll() is None:
                peer.terminate()


def check_manual(exe, lang):
    """Zkontroluje jazyk a překlad všech odstavců v obou formátech příručky."""
    folder = "cz" if lang == "cs" else lang
    docs = exe.parent / "docs" / folder
    page = (docs / "guide.html").read_text(encoding="utf-8")
    markdown = (docs / "guide.md").read_text(encoding="utf-8")
    for target in "formats records hex report signal export recovery edit emulator compare flow keys settings batch".split():
        if page.count(f'<h2 id="{target}">')!=1 or page.count(f'href="#{target}"')!=1:
            raise ValueError(f"Missing manual section or link: {target} ({lang})")
    if f'<html lang="{lang}">' not in page:
        raise ValueError(f"Wrong manual language: {lang}")
    catalog = gettext.NullTranslations()
    if lang != "en":
        with (exe.parent / "locale" / lang / "LC_MESSAGES/tapemz.mo").open("rb") as stream:
            catalog = gettext.GNUTranslations(stream)
    for line in (ROOT / "src/tapemz/guide.inc").read_text(encoding="utf-8").splitlines():
        if line.startswith("{"):
            key = json.loads(line.split(",_(", 1)[1].removesuffix(")},"))
            text = catalog.gettext(key)
            if html.escape(text) not in page or text not in markdown:
                raise ValueError(f"Missing manual text ({lang}): {key}")
    return folder


def check_batch_csv(exe):
    """Uloží CSV přes prohlížeč souborů a porovná stav se soubory v dočasné složce."""
    print("Testing batch CSV after input failure, preview and publication", flush=True)
    data = (ROOT / "tests/data/emutest.mzf").read_bytes()
    for state, scale in (("saved", "200"), ("input_error", "100"), ("pending", "200")):
        with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
            base = Path(tmp).resolve()
            source = base / "Růst.mzf"
            original = data[:-1] if state == "input_error" else data
            source.write_bytes(original)
            target = base / "result"
            target.mkdir()
            busy = target / "Růst.tmz"
            busy.write_bytes(b"reserved")
            report = base / "Přehled.csv"
            env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
            env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_LANG="cs", TAPEMZ_COMPACT="1",
                       TAPEMZ_SCALE=scale, TAPEMZ_BATCH_WRITE=str(source), TAPEMZ_BATCH_DIR=str(target),
                       TAPEMZ_BATCH_CSV=str(report))
            if state == "saved":
                env["TAPEMZ_BATCH_PUBLISH"] = "1"
            subprocess.run([exe, "--smoke"], env=env, check=True, timeout=30)
            with report.open(encoding="utf-8", newline="") as stream:
                row, = csv.DictReader(stream)
            output = target / "Růst-2.tmz"
            if (row["state"] != state or row["source"] != source.name or row["input"] != "1" or
                    row["format"] != "MZF/MZT" or bool(row["error"]) != (state == "input_error") or
                    output.exists() != (state == "saved") or busy.read_bytes() != b"reserved" or
                    source.read_bytes() != original):
                raise ValueError(f"Incorrect batch CSV: {row}")
            if state != "input_error" and (row["renamed"] != "1" or row["output"] != output.name or
                                           row["profile"] != "ROM-800-NOMINAL" or int(row["bytes"]) <= 0):
                raise ValueError(f"Incorrect batch CSV output: {row}")
            if state == "saved" and int(row["bytes"]) != output.stat().st_size:
                raise ValueError("CSV size differs from the saved file")


def check_batch_details(exe):
    """Otevře zprávu vadného MZF a výsledek po kolizi, ověří zachování původního cíle."""
    print("Testing batch issue and output links", flush=True)
    data = (ROOT / "tests/data/emutest.mzf").read_bytes()
    for scale in ("100", "200"):
        for mode in ("Source", "Output"):
            with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
                base = Path(tmp).resolve()
                source = base / "Růst.mzf"
                original = data if mode == "Output" else data[:-1]
                source.write_bytes(original)
                target = base / "result"
                target.mkdir()
                busy = target / "Růst.tmz"
                busy.write_bytes(b"reserved")
                env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
                env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_LANG="cs", TAPEMZ_COMPACT="1",
                           TAPEMZ_SCALE=scale, TAPEMZ_BATCH_WRITE=str(source), TAPEMZ_BATCH_DIR=str(target),
                           TAPEMZ_BATCH_DETAIL=mode)
                subprocess.run([exe, "--smoke"], env=env, check=True, timeout=30)
                if busy.read_bytes()!=b"reserved" or source.read_bytes()!=original:
                    raise ValueError("Batch detail modified the original files")
                if (target / "Růst-2.tmz").is_file() != (mode == "Output"):
                    raise ValueError("Unexpected batch output after collision")


def check_batch_directory(exe):
    """Přidá složku bez potomků i s nimi, ověří vynechání odkazu a původní obsah souborů."""
    print("Testing batch input folder and subfolders", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        base = Path(tmp).resolve()
        source = base / "Čtení ## 1"
        sub = source / "Pásky"
        sub.mkdir(parents=True)
        for file in (source / "A.MZF", source / "program.txt", sub / "B.tzx"):
            file.write_bytes(b"fixture")
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_INPUT_FOLDER=source.as_posix(),
                   TAPEMZ_COMPACT="1", TAPEMZ_LANG="cs")
        # Odkaz vede do sourozenecké složky v témže dočasném profilu.
        outside = base / "Další pásky"
        outside.mkdir()
        extra = outside / "C.mzf"
        extra.write_bytes(b"outside")
        link = sub / "Odkaz"
        if os.name == "nt":
            import _winapi
            _winapi.CreateJunction(str(outside), str(link))
        else:
            link.symlink_to(outside, target_is_directory=True)
        try:
            for scale in ("100", "200"):
                for options in ({}, {"TAPEMZ_RECURSE": "1"}):
                    subprocess.run([exe, "--smoke"], env=dict(env, TAPEMZ_SCALE=scale, **options),
                                   check=True, timeout=30)
            if not link.samefile(outside) or extra.read_bytes() != b"outside":
                raise ValueError("Adding a directory changed a linked folder")
        finally:
            if os.name == "nt":
                link.rmdir()
            else:
                link.unlink()
        if [p.read_bytes() for p in source.rglob("*") if p.is_file()] != [b"fixture"] * 3:
            raise ValueError("Adding a directory changed the source files")


def check_settings_dpi(exe, lang, scale, compact):
    """Ověří dosažitelnost poslední volby jazyka a všech přepínačů včetně uložení."""
    print(f"Testing Settings ({lang}, {scale}%, compact={compact})", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_SCALE=scale, TAPEMZ_LANG=lang,
                   TAPEMZ_SETTINGS_DPI="1", TAPEMZ_CHOOSE="auto", SDL_PREFERRED_LOCALES="en_US")
        if compact:
            env["TAPEMZ_COMPACT"] = "1"
        subprocess.run([exe, "--smoke"], env=env, check=True, timeout=30)


def check_audio_settings(exe, lang, scale, compact):
    """Vybere v Nastavení výstup a vstup linky, uloží je a oddíl vyfotí. Zvuk zajišťuje ovladač SDL dummy."""
    print(f"Testing audio settings ({lang}, {scale}%, compact={compact})", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        shot = Path(tmp) / "audio.bmp"
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_SCALE=scale, TAPEMZ_LANG=lang,
                   TAPEMZ_AUDIO_SETTINGS="1", TAPEMZ_FRAME="54", TAPEMZ_SCREENSHOT=str(shot),
                   SDL_AUDIO_DRIVER="dummy")
        if compact:
            env["TAPEMZ_COMPACT"] = "1"
        subprocess.run([exe, "--smoke"], env=env, check=True, timeout=30)
        saved = read_profile(Path(tmp) / "desktop.conf")
        if any(not saved.get(key, [""])[0].startswith("0/1/") for key in ("audio_out", "audio_in")):
            raise ValueError(f"The audio line was not saved: {saved}")
        if not shot.is_file() or shot.read_bytes()[:2] != b"BM":
            raise ValueError("No picture of the audio settings")


def check_system_language(exe):
    """Uloží volbu systému a ověří nový výběr katalogu i F1 po restartu."""
    print("Testing system language order, fallback and localized manual", flush=True)

    def title(lang):
        if lang == "en":
            return "Settings"
        with (exe.parent / "locale" / lang / "LC_MESSAGES/tapemz.mo").open("rb") as stream:
            return gettext.GNUTranslations(stream).gettext("Settings")

    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        base = Path(tmp)
        tape = base / "probe.mzt"
        tape.write_bytes(b"".join(b"\x01" + name.ljust(17, b"\r") + b"\x01\x00" +
                                  bytes(108) + b"\xc9" for name in (b"PROBE", b"SECOND0123456789Z")))
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_SCALE="100")
        initial = dict(env, SDL_PREFERRED_LOCALES="fi_FI,cs_CZ,en_US", TAPEMZ_CHOOSE="auto",
                       TAPEMZ_EXPECT=title("cs"))
        subprocess.run([exe, "--smoke", tape], env=initial, check=True, timeout=60)
        profile = base / "desktop.conf"
        for locales, lang in (("sk_SK,cs_CZ", "sk"), ("fi_FI,ja_JP", "ja"), ("fi_FI", "en"),
                              ("en_GB,de_DE", "en"), ("cs_CZ", "cs")):
            current = dict(env, SDL_PREFERRED_LOCALES=locales, TAPEMZ_WELCOME="1",
                           TAPEMZ_MANUAL=check_manual(exe, lang), TAPEMZ_EXPECT=title(lang))
            subprocess.run([exe, "--smoke"], env=current, check=True, timeout=30)
            saved = read_profile(profile)
            if (saved["language"], saved["inspector"]) != (["auto"], ["0"]):
                raise ValueError("The system language setting was replaced with a specific language")


def check_accented_folder(exe):
    """Spustí kopii programu ze složky mimo znakovou sadu systému a bez LANG, jako z Průzkumníka. Překlad musí platit."""
    print("Testing translations in a folder with accented characters", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        folder = Path(tmp) / "Stažené 日本"
        folder.mkdir()
        for item in exe.parent.iterdir():
            if item.is_dir() and item.name in ("locale", "docs", "fonts"):
                shutil.copytree(item, folder / item.name)
            elif item.name == exe.name or item.suffix == ".dll":
                shutil.copy2(item, folder)
        env = {k: v for k, v in os.environ.items()
               if not k.startswith(("TAPEMZ_", "LC_")) and k not in ("LANG", "LANGUAGE")}
        copy = folder / exe.name
        for lang in ("cs", "ja"):
            with (exe.parent / "locale" / lang / "LC_MESSAGES/tapemz.mo").open("rb") as stream:
                title = gettext.GNUTranslations(stream).gettext("Settings")
            current = dict(env, TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_SCALE="100", TAPEMZ_LANG=lang,
                           TAPEMZ_WELCOME="1", TAPEMZ_MANUAL=check_manual(copy, lang), TAPEMZ_EXPECT=title)
            subprocess.run([copy, "--smoke"], env=current, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)


def check_zx_create(exe):
    """Vytvoří ZX TAP z BIN a vloží CODE do tří formátů s ověřením obou směrů historie."""
    print("Testing ZX data and CODE header creation", flush=True)
    for ext, data in [("bin", bytes.fromhex("01 02 ab")), ("tap", bytes.fromhex("03 00 ff 01 fe")),
                      ("tzx", b"ZXTape!\x1a\x01\x14\x20\x64\x00"), ("tmz", b"TapeMZ!\x1a\x01\x01\x20\x64\x00")]:
        with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
            path = Path(tmp) / ("code." + ext)
            path.write_bytes(data)
            for scale in ("100", "200"):
                env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
                env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_ZX_CREATE=ext, TAPEMZ_LANG="cs",
                           TAPEMZ_COMPACT="1", TAPEMZ_SCALE=scale)
                subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
                if path.read_bytes() != data:
                    raise ValueError("ZX editor changed the source on disk")


def check_zip(exe):
    """Zruší nabídku, otevře druhou položku jako pracovní kopii a ověří nedotčený ZIP."""
    print("Testing ZIP selection, cancellation and source identity", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp).resolve() / "Archív.zip"
        data = (ROOT / "tests/data/emutest.mzf").read_bytes()
        with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as z:
            z.writestr("a.tap", bytes.fromhex("03 00 ff 01 fe"))
            z.writestr("readme.txt", b"Notes")
            z.writestr("sub/AB##CD.mzf", data)
        original = path.read_bytes()
        for scale, value in [("100", "cancel"), ("100", hashlib.sha256(data).hexdigest()),
                             ("200", hashlib.sha256(data).hexdigest())]:
            env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
            env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_LANG="cs", TAPEMZ_ZIP=value,
                       TAPEMZ_COMPACT="1", TAPEMZ_SCALE=scale)
            copy = path.parent / "Kopie.mzf"
            if scale == "100" and value != "cancel":
                env["TAPEMZ_ZIP_SAVE"] = str(copy)
            subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
            if "TAPEMZ_ZIP_SAVE" in env and copy.read_bytes() != data:
                raise ValueError("ZIP member save mismatch")
            if path.read_bytes() != original or (path.parent / "sub").exists():
                raise ValueError("ZIP selection wrote files to disk")


def check_locate(exe):
    """Dohledá přesunutý dokument po zrušeném výběru a ověří uloženou historii po restartu."""
    print("Testing recent file relocation and cancellation", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        base = Path(tmp).resolve()
        target = base / "Nová cesta.mzf"
        data = (ROOT / "tests/data/emutest.mzf").read_bytes()
        target.write_bytes(data)
        folder = base.as_posix()
        profile = base / "desktop.conf"
        write_profile(profile, width=1280, height=800, recent=[folder + "/original.mzf", folder + "/other.mzf"],
                      open_folder=folder)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_LANG="cs", TAPEMZ_LOCATE=str(target))
        subprocess.run([exe, "--smoke"], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
        del env["TAPEMZ_LOCATE"]
        env["TAPEMZ_WELCOME"] = "1"
        subprocess.run([exe, "--smoke"], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
        paths = read_profile(profile)["recent"]
        if len(paths) != 2 or not paths[0].endswith("Nová cesta.mzf") or not paths[1].endswith("other.mzf"):
            raise ValueError(f"Incorrect recent files after restart: {paths}")
        if target.read_bytes() != data or (base / "original.mzf").exists():
            raise ValueError("Locating a recent file changed the files on disk")


def check_join(exe, lang="cs", scale="100", compact=False):
    """Spojí dva rozlišitelné soubory a zkontroluje vazbu každého řádku na zdroj."""
    print(f"Testing MZT and TMZ assembly {lang} {scale}% compact={compact}", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        files = [Path(tmp).resolve() / name for name in ("První.mzf", "Druhý.m12")]
        data = [bytes([1, name, 13]) + bytes(15) + bytes([1]) + bytes(109) + bytes([name]) for name in b"AB"]
        for path, content in zip(files, data):
            path.write_bytes(content)
        for fmt in ("MZT", "TMZ"):
            env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
            env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_LANG=lang, TAPEMZ_SCALE=scale,
                       TAPEMZ_SELECTION="1", TAPEMZ_JOIN=fmt)
            if compact:
                env["TAPEMZ_COMPACT"] = "1"
            subprocess.run([exe, "--smoke", *files], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
            if [path.read_bytes() for path in files] != data:
                raise ValueError("Combining files changed the originals")


def check_balance(exe):
    """Z jiného výběru navrhne rozdělení čtyř programů podle časování a otevře dvě strany."""
    print("Testing balanced split and both new tapes", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp).resolve() / "Návrh.mzt"
        data = (bytes([1, 65, 13]) + bytes(15) + bytes([1]) + bytes(109) + b"A") * 4
        path.write_bytes(data)
        for scale in ("100", "200"):
            env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
            env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_LANG="cs", TAPEMZ_SIDES="1",
                       TAPEMZ_BALANCE="1", TAPEMZ_COMPACT="1", TAPEMZ_SCALE=scale)
            subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
            if path.read_bytes() != data:
                raise ValueError("Balanced split modified the source")


def check_sides(exe, lang="cs"):
    """Rozdělí dvě pauzy a ověří překročení o 1 ms i přesné zaplnění strany."""
    print("Testing side capacity and splitting a TZX", flush=True)
    for scale in ("100", "200"):
        with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
            source = Path(tmp).resolve() / "Strany.tzx"
            data = b"ZXTape!\x1a\x01\x14\x20\x61\xea\x20\x60\xea"
            source.write_bytes(data)
            env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
            env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_LANG=lang, TAPEMZ_SIDES="1",
                       TAPEMZ_COMPACT="1", TAPEMZ_SCALE=scale)
            subprocess.run([exe, "--smoke", source], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
            if source.read_bytes() != data:
                raise ValueError("Splitting a TZX changed the original")


def check_drop(exe):
    """Přetáhne soubor přes SDL nad a pod první program a ověří návrat historie."""
    print("Testing file drop, insertion boundaries, cancel and history", flush=True)
    for boundary, tmz, inner in ((0, False, False), (1, False, False), (1, True, False),
                                 (1, False, True), (0, True, True), (1, True, True)):
        with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
            base = Path(tmp).resolve()
            source = base / "Čtení 100%.M12"
            target = base / ("Páska.tmz" if tmz else "Páska.mzt")
            data = (ROOT / "tests/data/emutest.mzf").read_bytes()
            source.write_bytes(data)
            rows = [bytes([1, name, 13]) + bytes(15) + bytes([1]) + bytes(109) + bytes([name]) for name in b"AB"]
            original = b"TapeMZ!\x1a\x01\x01\x20\x64\x00\x20\xc8\x00" if tmz else b"".join(rows)
            target.write_bytes(original)
            rows.insert(boundary, data)
            env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
            env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_LANG="cs", TAPEMZ_PUT=str(source),
                       TAPEMZ_PUT_SHA=hashlib.sha256(data).hexdigest(),
                       TAPEMZ_PUT_DROP=str(boundary), TAPEMZ_PUT_BEFORE=hashlib.sha256(original).hexdigest(),
                       TAPEMZ_PUT_AFTER=hashlib.sha256(b"".join(rows)).hexdigest())
            if tmz:
                env["TAPEMZ_PUT_AFTER"] = "d579fcf274cea179b0495f1edbf4bbb474aa3590ad4ce45cf3f65117b644c08c"
            elif boundary:
                env.update(TAPEMZ_COMPACT="1", TAPEMZ_SCALE="200")
            if tmz or inner:
                # Neplatné položky nesmějí změnit počet programů ani cíl vložení.
                path = source.as_uri() if tmz else str(source)
                if inner and tmz:
                    path = path.replace("file:///", "file://localhost/")
                env["TAPEMZ_PUT_TEXT"] = ("copy\r\nfile://server/test\nrelative.mzf\n" +
                                           source.as_uri() + "%00\n" + base.as_uri() + "\n " + path + " \r\n")
            behind = base / "Pozadí.mzt"
            args = [exe, "--smoke"]
            if inner:
                env["TAPEMZ_INNER_DROP"] = "1"
                behind.write_bytes(data)
                args.append(behind)
            subprocess.run([*args, target], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
            if source.read_bytes() != data or target.read_bytes() != original or (inner and behind.read_bytes() != data):
                raise ValueError("File drop changed a file on disk")


def check_converted_transfer(exe):
    """Mezi dvěma viewporty ověří převod, rozsahy původu, návrat a opakování."""
    print("Testing MZF and TAP origins after cross-window conversion", flush=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
    env.update(TAPEMZ_DRAG="1", TAPEMZ_SCALE="100")
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        base = Path(tmp).resolve()
        env["TAPEMZ_CONFIG_DIR"] = tmp
        group = b"".join(b"\x01" + name.ljust(17, b"\r") + b"\x01\x00" +
                         bytes(108) + bytes([i]) for i, name in enumerate(
                             [b"KEEP0", b"OTHER", b"KEEP2", b"KEEP3", b"KEEP4"]))
        for ext, kind, data, flags in (
                ("tmz", "mzf", (ROOT / "tests/data/emutest.mzf").read_bytes(), {}),
                ("tmz", "mzt", group, {"TAPEMZ_GROUP": "1", "TAPEMZ_CLIPBOARD": "1"}),
                ("tmz", "tap", bytes.fromhex("0300 ff 01 fe"), {}),
                ("tzx", "tap", bytes.fromhex("0300 ff 01 fe"), {"TAPEMZ_APPEND": "1"})):
            target = base / ("Páska." + ext)
            source = base / ("Přenos." + kind)
            header = b"TapeMZ!\x1a\x01\x01" if ext == "tmz" else b"ZXTape!\x1a\x01\x14"
            original = header + b"\x20\x64\x00" * 4
            target.write_bytes(original)
            source.write_bytes(data)
            subprocess.run([exe, "--smoke", target, source], env=dict(env, **flags), check=True, timeout=40)
            if source.read_bytes() != data or target.read_bytes() != original:
                raise ValueError("Cross-window conversion touched the input files")


def check_put(exe):
    """Přidá MZF do obou typů pásky a ověří bajty po změně, Undo a Redo."""
    print("Testing Put MZF, preview and history", flush=True)
    for tmz in (False, True):
        with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
            base = Path(tmp).resolve()
            source = base / "Čtení.mzf"
            target = base / ("Páska.tmz" if tmz else "Páska.mzt")
            data = (ROOT / "tests/data/emutest.mzf").read_bytes()
            source.write_bytes(data)
            original = b"TapeMZ!\x1a\x01\x01" if tmz else bytes([1, 65, 13]) + bytes(15) + bytes([1]) + bytes(109) + b"A"
            target.write_bytes(original)
            after = ("d579fcf274cea179b0495f1edbf4bbb474aa3590ad4ce45cf3f65117b644c08c"
                     if tmz else hashlib.sha256(original + data).hexdigest())
            env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
            env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_LANG="cs", TAPEMZ_PUT=str(source),
                       TAPEMZ_PUT_SHA=hashlib.sha256(data).hexdigest(),
                       TAPEMZ_PUT_BEFORE=hashlib.sha256(original).hexdigest(), TAPEMZ_PUT_AFTER=after)
            if tmz:
                env.update(TAPEMZ_PUT_KEY="1", TAPEMZ_COMPACT="1", TAPEMZ_SCALE="200")
            subprocess.run([exe, "--smoke", target], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
            if source.read_bytes() != data or target.read_bytes() != original:
                raise ValueError("Put MZF changed a file on disk")


def check_extract_one(exe):
    """Potvrdí navržené jméno programu beze změny jediné hlavičky nebo dat."""
    print("Testing MZF names from tape headers", flush=True)
    for name, expected in ((b"TEST", "TEST.mzf"), (b"CON", "_CON.mzf"), (b"  ", "program.mzf"),
                           (b"TEST/1", "TEST_1.mzf"), (b"A##B", "A##B.mzf"), (b"TEST.MZF", "TEST.MZF"),
                           (b"\xa1", "a.mzf"), (b"\xa1\x91", "チア.mzf")):
        with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
            base = Path(tmp).resolve()
            source = base / "Čtení.mzt"
            target = base / "Cíl"
            target.mkdir()
            if expected == "チア.mzf":
                write_profile(base / "desktop.conf", japanese_names=1, remember_recent=0)
            program = bytes([1]) + name.ljust(17, b"\r") + bytes([1]) + bytes(109) + b"X"
            source.write_bytes(program + program)
            env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
            env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_COMPACT="1", TAPEMZ_LANG="cs",
                       TAPEMZ_SCALE="200" if name == b"CON" else "100", TAPEMZ_EXTRACT_ONE=str(target))
            subprocess.run([exe, "--smoke", source], env=env, check=True, timeout=30, cwd=base)
            if (source.read_bytes() != program + program or
                    {f.name: f.read_bytes() for f in target.iterdir()} != {expected: program}):
                raise ValueError(f"Unexpected MZF extraction for {name}: {os.listdir(target)!a}")


def check_extract_rows(exe):
    """Vybere první a třetí program a ověří úplné bajty i číslování při kolizi."""
    print("Testing MZF extraction from selected MZT rows", flush=True)
    for scale in ("100", "200"):
        with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
            base = Path(tmp).resolve()
            source = base / "Čtení.mzt"
            target = base / "Cíl"
            target.mkdir()
            rows = [bytes([1, i, 13]) + bytes(15) + bytes([1]) + bytes(109) + bytes([i]) for i in b"ABC"]
            source.write_bytes(b"".join(rows))
            (target / "Čtení-1.mzf").write_bytes(b"existing")
            env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
            env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_COMPACT="1", TAPEMZ_LANG="cs",
                       TAPEMZ_SCALE=scale, TAPEMZ_EXTRACT_ROWS=str(target))
            subprocess.run([exe, "--smoke", source], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
            expected = {"Čtení-1.mzf": b"existing", "Čtení-2-1.mzf": rows[0], "Čtení-3.mzf": rows[2]}
            if {p.name: p.read_bytes() for p in target.iterdir()} != expected or source.read_bytes() != b"".join(rows):
                raise ValueError(f"Unexpected extraction or modified source: {os.listdir(target)!a}")


def check_batch_write(exe, lang):
    """Potvrdí až druhý náhled a ověří obsah jediného výstupu i původní MZF."""
    print(f"Testing batch preview, consent reset and publication ({lang})", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        base = Path(tmp).resolve()
        source = base / "Čtení.mzf"
        target = base / "Cíl"
        target.mkdir()
        data = (ROOT / "tests/data/emutest.mzf").read_bytes()
        source.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_COMPACT="1", TAPEMZ_LANG=lang,
                   TAPEMZ_SCALE="200", TAPEMZ_BATCH_WRITE=str(source), TAPEMZ_BATCH_DIR=str(target))
        if lang == "cs":
            for scale in ("100", "200"):
                subprocess.run([exe, "--smoke"], env=dict(env, TAPEMZ_BATCH_SIDE="1", TAPEMZ_SCALE=scale),
                               check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
                if os.listdir(target) or source.read_bytes() != data:
                    raise ValueError("Batch side preview wrote to disk")
        subprocess.run([exe, "--smoke"], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
        output = target / "Čtení.tmz"
        if os.listdir(target) != [output.name] or source.read_bytes() != data:
            raise ValueError(f"Unexpected batch files or modified source: {os.listdir(target)!a}")
        result = output.read_bytes()
        # Otisk výstupu mzf2tmz pro emutest.mzf, ROM-800-NOMINAL a pauzu 1000 ms.
        digest = hashlib.sha256(result).hexdigest()
        if digest != "d579fcf274cea179b0495f1edbf4bbb474aa3590ad4ce45cf3f65117b644c08c":
            raise ValueError(f"Unexpected batch output: {digest}")


def check_visits(exe):
    """Ověří historii dialogu, zobrazení tečkových souborů, F5 a výběr bez staré kotvy."""
    print("Testing folder navigation, dotfiles and refresh", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        base=Path(tmp).resolve()
        source=base / "Pásky"
        child=source / "Složka ## 1"
        child.mkdir(parents=True)
        payload=(ROOT / "tests/data/emutest.mzf").read_bytes()
        files=(child / "child.mzf", source / "parent.mzf", source / ".test.mzf")
        for path in files:
            path.write_bytes(payload)
        env={k:v for k,v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp,TAPEMZ_PROBE="1",TAPEMZ_LITERAL=files[-1].name,TAPEMZ_VISITS="1")
        for scale in ("100","200"):
            write_profile(base / "desktop.conf", open_folder=child.as_posix())
            subprocess.run([exe,"--smoke"],env=dict(env,TAPEMZ_COMPACT="1",TAPEMZ_SCALE=scale),
                           check=True,timeout=30,stdout=sys.stdout,stderr=sys.stderr)
        if any(path.read_bytes()!=payload for path in files):
            raise ValueError("Navigation changed a source file")


def check_format_filter(exe, lang="cs", scale="200", compact=True):
    """Ověří skupiny přípon včetně velikosti písmen a zrušení skrytého výběru."""
    print(f"Testing browser format filters ({lang}, {scale}%, compact={compact})", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        base = Path(tmp).resolve()
        source = base / "Filtry"
        source.mkdir()
        for name in ("A.mZf", "B.WaV", "C.zip"):
            (source / name).write_bytes(b"fixture")
        write_profile(base / "desktop.conf", open_folder=source.as_posix())
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_SCALE=scale, TAPEMZ_LANG=lang,
                   TAPEMZ_FORMAT_FILTER="1")
        if compact:
            env["TAPEMZ_COMPACT"] = "1"
        subprocess.run([exe, "--smoke"], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
        if sorted(p.name for p in source.iterdir()) != ["A.mZf", "B.WaV", "C.zip"] or any(
                path.read_bytes() != b"fixture" for path in source.iterdir()):
            raise ValueError("Format filtering changed the source files")


def check_typed(exe, lang="cs", scale="100", compact=False):
    """Ověří ruční změnu výběru souboru, chybnou složku a obě podoby cesty."""
    print(f"Testing browser filter, typed file and folders ({lang}, {scale}%, compact={compact})", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        base = Path(tmp).resolve()
        source = base / "Archiv"
        target = source / "Cíl ## 1"
        target.mkdir(parents=True)
        profile = base / "desktop.conf"
        initial = dict(open_folder=source.as_posix(), save_folder=source.as_posix())
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_SCALE=scale, TAPEMZ_LANG=lang)
        if compact:
            env["TAPEMZ_COMPACT"] = "1"
        for path in (target.name, target.as_posix()):
            write_profile(profile, **initial)
            subprocess.run([exe, "--smoke"], env=dict(env, TAPEMZ_FOLDER=path, TAPEMZ_EXPECT_FOLDER=target.as_posix()),
                           check=True, timeout=30)
        write_profile(profile, **initial)
        payload = (ROOT / "tests/data/emutest.mzf").read_bytes()
        files = [source / name for name in ("Výběr 100 ##.mzf", "Zadání.mzf")]
        for path in files:
            path.write_bytes(payload)
        subprocess.run([exe, "--smoke"], env=dict(env, TAPEMZ_LITERAL=files[0].name, TAPEMZ_TYPED=files[1].name),
                       check=True, timeout=30)
        if any(path.read_bytes() != payload for path in files):
            raise ValueError("File selection changed the original")
        picks = base / "Výběr"
        picks.mkdir()
        (picks / "B0").mkdir()
        for letter in "ABC":
            (picks / (letter + ".mzf")).write_bytes(payload)
        for mode in ("all", "single", "reverse", "ctrl"):
            print(f"Testing browser selection order ({mode})", flush=True)
            write_profile(profile, open_folder=picks.as_posix(), save_folder=picks.as_posix())
            subprocess.run([exe, "--smoke"], env=dict(env, TAPEMZ_PICK_FILES=mode), check=True, timeout=30)


def check_places(exe):
    """Po každé změně záložky ukončí proces. Escape nesmí přidat složku do historie."""
    print("Testing bookmarks after cancel and restart", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        base = Path(tmp).resolve()
        source = base / "Archiv"
        source.mkdir()
        profile = base / "desktop.conf"
        write_profile(profile, open_folder=source.as_posix())
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_SCALE="100")
        for action, name in (("add", "Archiv"), ("rename", "Pásky ## 1"), ("remove", "")):
            subprocess.run([exe, "--smoke"], env=dict(env, TAPEMZ_PLACES=action), check=True, timeout=30)
            saved = read_profile(profile)
            marks = [line.split("\t") for line in saved.get("bookmark", [])]
            if list(history(saved)) != ["open_folder"] or len(marks) != bool(name):
                raise ValueError(f"Unexpected profile after bookmark action {action}")
            if name and (marks[0][0] != name or not source.samefile(marks[0][1])):
                raise ValueError(f"Unexpected bookmark after {action}")
        fixture = source / "Páska 100%% ## A.mzf"
        payload = (ROOT / "tests/data/emutest.mzf").read_bytes()
        fixture.write_bytes(payload)
        subprocess.run([exe, "--smoke"], env=dict(env, TAPEMZ_LITERAL=fixture.name), check=True, timeout=30)
        # Stejný dialog nad úzkou plochou musí zachovat prostor pro název i původní šířku míst.
        child = source / "Složka ## 100%"
        child.mkdir()
        write_profile(profile, open_folder=child.as_posix())
        subprocess.run([exe, "--smoke"], env=dict(env, TAPEMZ_LITERAL=fixture.name, TAPEMZ_COMPACT="1", TAPEMZ_PARENT="1",
                                                  TAPEMZ_SCALE="200"), check=True, timeout=30)
        saved = read_profile(profile)
        if len(saved["recent"]) != 1 or not fixture.samefile(saved["recent"][0]):
            raise ValueError("Unexpected history after navigating to the parent folder")
        if saved["places_width"] != ["245"]:
            raise ValueError("Compact view changed the saved places width")
        if fixture.read_bytes() != payload:
            raise ValueError("Opening the literal file name changed the input")


def check_parallel_places(exe):
    """První prohlížeč přidá složku a čeká, zatímco druhý přejmenuje starší záložku."""
    print("Testing concurrent bookmark changes in two file browsers", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        base = Path(tmp).resolve()
        source, other = base / "Archiv", base / "Kazety"
        source.mkdir()
        other.mkdir()
        profile = base / "desktop.conf"
        write_profile(profile, open_folder=source.as_posix(), bookmark=f"Kazety\t{other.as_posix()}")
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_SCALE="100")
        command = [exe, "--smoke"]
        with subprocess.Popen(command, env=dict(env, TAPEMZ_PLACES="add", TAPEMZ_PLACES_WAIT="1")) as peer:
            try:
                deadline = time.monotonic() + 30
                while not (base / "desktop.conf.ready").exists():
                    if peer.poll() is not None or time.monotonic() >= deadline:
                        raise RuntimeError("First browser did not open")
                    time.sleep(0.05)
                subprocess.run(command, env=dict(env, TAPEMZ_PLACES="rename", TAPEMZ_PLACES_PAIR="1"), check=True, timeout=30)
                (base / "desktop.conf.resume").touch()
                if peer.wait(timeout=15):
                    raise RuntimeError("First browser did not save its bookmarks")
            finally:
                if peer.poll() is None:
                    peer.terminate()
        saved = read_profile(profile)
        marks = [line.split("\t") for line in saved["bookmark"]]
        if len(marks) != 2 or list(history(saved)) != ["open_folder"]:
            raise ValueError("Unexpected history or bookmark count")
        for mark, name, path in zip(marks, ("Pásky ## 1", "Archiv"), (other, source)):
            if mark[0] != name or not path.samefile(mark[1]):
                raise ValueError("Concurrent edit lost a bookmark")
        subprocess.run(command, env=dict(env, TAPEMZ_PLACES="remove", TAPEMZ_PLACES_PAIR="1"), check=True, timeout=30)
        remaining = read_profile(profile)
        if remaining["bookmark"] != saved["bookmark"][1:] or history(remaining) != history(saved):
            raise ValueError("Removing the first bookmark modified its neighbour")


def check_contrast(exe):
    """Změří jasové odlišení kazety, navigace, výběru a posuvu bez závislosti na odstínu."""
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "records.bmp"
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_SCREENSHOT=str(path), TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_COMPACT="1",
                   TAPEMZ_SCALE="100", TAPEMZ_LANG="cs", TAPEMZ_FRAME="3")
        subprocess.run([exe, "--smoke", ROOT / "tests/data/speed_2x.mzt"], env=env, check=True, timeout=30)
        bmp = path.read_bytes()
    start = struct.unpack_from("<I", bmp, 10)[0]
    width, height, planes, depth = struct.unpack_from("<iiHH", bmp, 18)
    if bmp[:2] != b"BM" or (width, height, planes, depth) != (800, 560, 1, 32):
        raise ValueError(f"Unexpected SDL screenshot: {width} x {height}, {depth} bpp")

    def linear(channel):
        v = channel / 255
        return v / 12.92 if v <= .04045 else ((v + .055) / 1.055) ** 2.4

    def light(x, y):
        pos = start + ((height - 1 - y) * width + x) * 4
        b, g, r = map(linear, bmp[pos:pos + 3])
        return .2126 * r + .7152 * g + .0722 * b

    # Malé oblasti snesou rozdíly v rasterizaci. Oproti pozadí musí být vidět
    # i několik plných pixelů uvnitř značky, pouhý světlý bod nestačí.
    def check(name, left, top, right, bottom, background, pixels):
        base = light(*background)
        values = sorted(((light(x, y) + .05) / (base + .05)
                         for x in range(left, right) for y in range(top, bottom)), reverse=True)
        ratio = values[pixels - 1]
        if ratio < 3:
            raise ValueError(f"Insufficient contrast for {name}: {ratio:.2f}")
        return f"{name}={ratio:.2f}"

    print("Luminance contrast", check("cassette", 14, 92, 33, 113, (13, 103), 16),
          check("navigation", 7, 151, 13, 177, (14, 158), 40),
          check("selection", 177, 140, 184, 164, (208, 150), 25),
          check("position", 380, 498, 394, 514, (410, 504), 25), flush=True)


def check_navigation(exe, lang, scale, compact):
    """Projde chybu v MZT od úvodních akcí až po Hexdump a zavření jen klávesnicí."""
    print(f"Testing keyboard, Japanese path and issue detail ({lang}, {scale}%, compact={compact})", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp).resolve() / ("データレコーダー" * 6 + " ## 1.mzt")
        data = b"".join(bytes([1, 65+i, 13]) + bytes(15) + bytes([i+1]) + bytes(109) +
                        bytes([42]) for i in range(2))
        path.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_SCALE=scale, TAPEMZ_LANG=lang,
                   TAPEMZ_NAV_DPI=str(path))
        if compact:
            env["TAPEMZ_COMPACT"] = "1"
        subprocess.run([exe, "--smoke"], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
        if path.read_bytes() != data:
            raise ValueError("Issue inspection changed the source on disk")


def check_media(exe):
    """Ověří meze názvu v boční kartě i při přechodu na úzkou navigaci."""
    print("Testing compact media titles at 100, 125, 150 and 200 percent", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / ("Páska ## 1 " + "žluťoučký" * 6 + ".mzt")
        path.write_bytes((ROOT / "tests/data/speed_2x.mzt").read_bytes())
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_MEDIA="1", TAPEMZ_COMPACT="1")
        for scale, language in (("100", "en"), ("125", "de"), ("150", "cs"), ("200", "ja")):
            subprocess.run([exe, "--smoke", path], env=dict(env, TAPEMZ_SCALE=scale, TAPEMZ_LANG=language),
                           check=True, timeout=30)


def check_inspector(exe):
    """Táhne hranici inspektoru ve dvou panelech a po restartu zruší jednu z uložených šířek."""
    print("Testing inspector resize, restart and individual reset", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_SCALE="100")
        for mode, count in (("drag", 2), ("reset", 1)):
            subprocess.run([exe, "--smoke", ROOT / "tests/data/emutest.mzf"],
                           env=dict(env, TAPEMZ_WIDTHS=mode), check=True, timeout=30)
            saved = read_profile(Path(tmp) / "desktop.conf")
            widths = [saved[key] for key in sorted(saved) if key.startswith("inspector_width.")]
            if len(widths) != count or widths[-1] != ["272"]:
                raise ValueError(f"Unexpected inspector widths after {mode}: {widths}")


def check_zoom(exe, scale="100"):
    """Prověří náhled měřítka myší, klávesnicí i po zrušení a restartu."""
    print(f"Testing scale preview, double click, keyboard, cancel and restart ({scale}%)", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_SCALE=scale, TAPEMZ_COMPACT="1")
        for mode in ("change", "restart"):
            subprocess.run([exe, "--smoke"], env=dict(env, TAPEMZ_ZOOM=mode), check=True,
                           timeout=30, stdout=sys.stdout, stderr=sys.stderr)


def check_handles(exe):
    """Ověří tažení, přesné meze, návrat výřezu a mikrosekundy na časové ose."""
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "handles.wav"
        data = struct.pack("<4sI4s4sIHHIIHH4sI", b"RIFF", 48036, b"WAVE", b"fmt ", 16,
                           1, 1, 48000, 48000, 1, 8, b"data", 48000) + bytes([128])*48000
        path.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        for scale in ("100","200"):
            print(f"Testing marker snapping, range handles and exact samples ({scale}%)", flush=True)
            env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_HANDLES="1", TAPEMZ_SCALE=scale,
                       TAPEMZ_COMPACT="1", TAPEMZ_LANG="cs")
            subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
        if path.read_bytes() != data:
            raise ValueError("Editing the selection changed the recording")


def check_wave_tail(exe, scale="100", minutes=7):
    """Zpřístupní posledních tisíc rámců až se souhlasem, vynechá tři neúplné bajty."""
    print(f"Testing interrupted stereo recording ({minutes} minutes, {scale}%)", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "Záznam.wav"
        frames = minutes * 60 * 96000
        declared = (frames - 1000) * 4
        with path.open("wb") as stream:
            if minutes > 7:
                from long_wave import sparse
                sparse(stream)
            stream.write(struct.pack("<4sI4s4sIHHIIHH4sI", b"RIFF", declared+36, b"WAVE", b"fmt ", 16,
                                     1, 2, 96000, 384000, 4, 16, b"data", declared))
            stream.seek(44 + frames*4 - 4)
            stream.write(bytes.fromhex("cd ab 34 12 55 66 77"))
        before = path.stat()
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_WAVE_TAIL="1", TAPEMZ_SCALE=scale,
                   TAPEMZ_COMPACT="1", TAPEMZ_LANG="cs")
        subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=60, stdout=sys.stdout, stderr=sys.stderr)
        if path.stat().st_size != before.st_size or path.stat().st_mtime_ns != before.st_mtime_ns:
            raise ValueError("Recovery changed the source on disk")


def check_wave_scan(exe, scale="100"):
    """Vytvoří stereo se známým impulzem pro výběr výřezu myší."""
    print(f"Testing stereo waveform overview and range selection ({scale}%)", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "Strana A.wav"
        size = 35000000 * 4
        with path.open("wb") as stream:
            stream.write(struct.pack("<4sI4s4sIHHIIHH4sI", b"RIFF", size+36, b"WAVE", b"fmt ", 16,
                                     1, 2, 96000, 384000, 4, 16, b"data", size))
            stream.seek(44 + size//2)
            stream.write(struct.pack("<I", 0x1234abcd))
            stream.truncate(44 + size)
        before = path.stat()
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_WAVE_SCAN="1", TAPEMZ_SCALE=scale,
                   TAPEMZ_COMPACT="1", TAPEMZ_LANG="cs")
        subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=60, stdout=sys.stdout, stderr=sys.stderr)
        if path.stat().st_mtime_ns != before.st_mtime_ns or path.stat().st_size != size + 44:
            raise ValueError("Reading the waveform changed the recording")


def check_route(exe):
    """Ověří čas prvního ze dvou průchodů smyčkou a nedostupné časy řídicích bloků."""
    print("Testing first occurrence, time order and seek after rendering", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "route.tzx"
        data = b"ZXTape!\x1a\x01\x14" + bytes([32,100,0, 36,2,0, 32,50,0, 37, 32,70,0])
        path.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_SCALE="100", TAPEMZ_ROUTE="1")
        subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
        if path.read_bytes() != data:
            raise ValueError("Time navigation changed the source on disk")


def check_mask(exe):
    """Ověří masku, překryvy, výběr, znakovou ROM a vzdálené řádky přes hranice stránek."""
    print("Testing masked search, overlaps and wraparound", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "mask.mzf"
        data = bytes([1, 65, 13]) + bytes(15) + bytes([5]) + bytes(109) + bytes.fromhex("AB 11 AF 42 0F")
        path.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_MASK="1")
        for scale in ("100", "200"):
            subprocess.run([exe, "--smoke", path], env=dict(env, TAPEMZ_SCALE=scale, TAPEMZ_COMPACT="1"),
                           check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
        if path.read_bytes() != data:
            raise ValueError("Hex search changed the source on disk")
        print("Testing distant byte selection in a 32 MiB file", flush=True)
        path=Path(tmp) / "distant.bin"
        with path.open("wb") as stream:
            stream.seek(32*1024*1024)
            stream.write(b"Z")
        del env["TAPEMZ_MASK"]
        env["TAPEMZ_FAR_HEX"]="1"
        for scale in ("100","200"):
            subprocess.run([exe, "--smoke", path], env=dict(env,TAPEMZ_SCALE=scale,TAPEMZ_COMPACT="1"),
                           check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
        with path.open("ab") as stream:
            stream.write(b"XYZ")
        for scale in ("100","200"):
            subprocess.run([exe, "--smoke", path], env=dict(env,TAPEMZ_SCALE=scale,TAPEMZ_COMPACT="1",
                           TAPEMZ_NARROW_HEX="1"), check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)


def check_tab(exe, address=False):
    """Projede dostupné prvky prázdného okna nebo potvrdí hexadecimální adresu."""
    print("Testing Tab in " + ("Hexdump" if address else "empty window"), flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        base = Path(tmp).resolve()
        source = base / "recent.mzf"
        source.write_bytes((ROOT / "tests/data/emutest.mzf").read_bytes())
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1")
        env["TAPEMZ_HEX_TAB" if address else "TAPEMZ_TAB"] = "1"
        for scale in ("100", "200"):
            write_profile(base / "desktop.conf", width=1280, height=800, recent=source.as_posix(), open_folder=base.as_posix())
            subprocess.run([exe, "--smoke"] + ([source] if address else []),
                           env=dict(env, TAPEMZ_SCALE=scale, TAPEMZ_COMPACT="1"), check=True, timeout=30)


def check_key_release(exe):
    """Ověří uvolnění Ctrl přes SDL s neplatným ID okna a oběma bity Ctrl v masce X11."""
    print("Testing stale X11 Ctrl mask after viewport destruction", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_KEY_UP="1")
        subprocess.run([exe, "--smoke"], env=env, check=True, timeout=30)


def check_keys(exe):
    """Ověří navigaci po dlouhé seřazené tabulce, Shift, filtr a otevření detailu."""
    print("Testing table navigation, range, filter and Enter", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "keys.mzt"
        data = b"".join(bytes([1]) + f"R{i:03d}".encode() + bytes([13]) + bytes(12) + bytes([1]) +
                        bytes(109) + bytes([i]) for i in reversed(range(100)))
        path.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_KEYS="1")
        for scale in ("100", "200"):
            subprocess.run([exe, "--smoke", path], env=dict(env, TAPEMZ_SCALE=scale), check=True, timeout=30,
                           stdout=sys.stdout, stderr=sys.stderr)
            if path.read_bytes() != data:
                raise ValueError("Keyboard navigation changed the source on disk")


def check_sort(exe):
    """Ověří stabilní řazení, Shift a fyzické indexy po filtraci MZT."""
    print("Testing table order, stable ties and selection", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "sort.mzt"
        data = b"".join(bytes([1, name, 13]) + bytes(15) + bytes([n]) + bytes(109+n)
                        for name, n in zip(b"CADB", [3, 2, 2, 4]))
        path.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_SORT="1")
        for scale in ("100", "200"):
            subprocess.run([exe, "--smoke", path], env=dict(env, TAPEMZ_SCALE=scale), check=True, timeout=30,
                           stdout=sys.stdout, stderr=sys.stderr)
            if path.read_bytes() != data:
                raise ValueError("Sorting changed the source on disk")


def check_reorder(exe):
    """Přetáhne nebo odebere dva oddělené řádky a projde historii."""
    print("Testing non-contiguous drag within one tape, undo and redo", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "rows.tzx"
        data = bytes.fromhex("5a 58 54 61 70 65 21 1a 01 14 20 01 00 20 02 00 20 03 00 20 04 00 20 05 00")
        path.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_REORDER="1", TAPEMZ_SCALE="100")
        subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
        if path.read_bytes() != data:
            raise ValueError("Reordering changed the source on disk")
        print("Testing Delete, cancel and atomic removal from the toolbar", flush=True)
        del env["TAPEMZ_REORDER"]
        for scale in ("100","200"):
            env.update(TAPEMZ_REMOVE="1", TAPEMZ_SCALE=scale, TAPEMZ_COMPACT="1")
            subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
            if path.read_bytes() != data:
                raise ValueError("Removing entries changed the source on disk")


def check_part_preview(exe, lang="cs", scale="100"):
    """Porovná rozpracované časování, souhlas a výměnu profilu včetně vrácení a opakování."""
    print(f"Testing part timing preview ({lang}, {scale}%)", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "preview.tmz"
        data = (ROOT / "tests/data/rom-800-nominal.tmz").read_bytes()
        path.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_PART_PREVIEW="1", TAPEMZ_LANG=lang,
                   TAPEMZ_COMPACT="1", TAPEMZ_SCALE=scale)
        subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
        if path.read_bytes() != data:
            raise ValueError("Timing preview changed the source on disk")


def check_insert_clock(exe):
    """Přidá před 46h časovou základnu 43h, ověří potvrzení, historii a nedotčený vstup."""
    print("Testing Machine Info insertion", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "clock.tmz"
        data = (ROOT / "tests/data/rom-800-exact.tmz").read_bytes()
        path.write_bytes(data)
        for scale in ("100", "200"):
            env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
            env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_INSERT_CLOCK="1", TAPEMZ_LANG="cs",
                       TAPEMZ_COMPACT="1", TAPEMZ_SCALE=scale)
            subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
            if path.read_bytes() != data:
                raise ValueError("Clock insertion changed the source on disk")


def check_clock(exe, lang="en", scale="100"):
    """Ověří rozsah 43h s pevným a zděděným taktem, opakovaný souhlas i historii."""
    print("Testing Machine Info changes, consent and inherited clocks", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "clock.tmz"
        fixed = (ROOT / "tests/data/rom-800-nominal.tmz").read_bytes()
        inherited = (ROOT / "tests/data/rom-800-exact.tmz").read_bytes()
        clock = bytes.fromhex("43 06 00 00 00 02") + (4000000).to_bytes(4, "little") + bytes(1)
        data = fixed[:10] + clock + fixed[10:] + inherited[10:]
        path.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_CLOCK="1", TAPEMZ_SCALE=scale, TAPEMZ_LANG=lang)
        if scale == "200":
            env["TAPEMZ_COMPACT"] = "1"
        subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
        if path.read_bytes() != data:
            raise ValueError("Editing clock changed the source on disk")


def check_graph(exe):
    """Projde dvěma směry první větev a izoluje neplatný odkaz bez aktivního cíle."""
    print("Testing control flow diagram", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "links.tzx"
        data = b"ZXTape!\x1a\x01\x14" + bytes.fromhex("28 09 00 02 02 00 01 41 01 00 01 42 20 10 00 23 10 00")
        path.write_bytes(data)
        for scale in ("100", "200"):
            env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
            env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_GRAPH="1", TAPEMZ_LANG="cs",
                       TAPEMZ_COMPACT="1", TAPEMZ_SCALE=scale)
            subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
            if path.read_bytes() != data:
                raise ValueError("Diagram navigation changed the source on disk")


def check_hardware(exe):
    """Upraví šestnáctkové ID přes editor 33h, vedlejší neznámá položka musí přežít."""
    print("Testing hardware type editing and unknown code preservation", flush=True)
    data = b"ZXTape!\x1a\x01\x14" + bytes.fromhex("33 02 00 01 00 FE 88 DB 20 01 00")
    for scale in ("100", "200"):
        with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
            path = Path(tmp) / "hardware.tzx"
            path.write_bytes(data)
            env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
            env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_HARDWARE="1",
                       TAPEMZ_LANG="cs", TAPEMZ_COMPACT="1", TAPEMZ_SCALE=scale)
            subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30)
            if path.read_bytes() != data:
                raise ValueError("Hardware editor changed the source on disk")


def check_branch(exe):
    """Vloží skok nebo nabídku, změní popisek, ověří historii i odebrání bez změny cílů."""
    print("Testing jump and menu insertion and label editing", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        for kind in ("Jump", "Menu", "Edit"):
            for scale in ("100", "200"):
                path = Path(tmp) / ("jump.tzx" if kind == "Jump" else "select.tmz")
                signature = b"ZXTape!\x1a\x01\x14" if kind == "Jump" else b"TapeMZ!\x1a\x01\x01"
                menu = bytes.fromhex("28 09 00 02 01 00 01 41 03 00 01 42") if kind == "Edit" else b""
                data = signature + menu + bytes.fromhex("20 10 00 20 20 00 20 30 00")
                path.write_bytes(data)
                env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
                env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_BRANCH=kind, TAPEMZ_LANG="cs",
                           TAPEMZ_COMPACT="1", TAPEMZ_SCALE=scale)
                subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
                if path.read_bytes() != data:
                    raise ValueError("Adding a branch changed the source on disk")


def check_wrap(exe):
    """Vytvoří kolem dvou pauz skupinu a smyčku, ověří historii i odebrání značek."""
    print("Testing group and loop creation", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        for kind in ("Group", "Loop"):
            for scale in ("100", "200"):
                path = Path(tmp) / ("group.tzx" if kind == "Group" else "loop.tmz")
                signature = b"ZXTape!\x1a\x01\x14" if kind == "Group" else b"TapeMZ!\x1a\x01\x01"
                data = signature + bytes.fromhex("20 10 00 20 20 00 20 30 00")
                path.write_bytes(data)
                env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
                env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_WRAP=kind, TAPEMZ_LANG="cs",
                           TAPEMZ_COMPACT="1", TAPEMZ_SCALE=scale)
                subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30, stdout=sys.stdout, stderr=sys.stderr)
                if path.read_bytes() != data:
                    raise ValueError("Wrapping blocks changed the source on disk")


def check_group_move(exe):
    """Přesune a přejmenuje skupinu se smyčkou, ověří historii a zachování původního souboru."""
    print("Testing group move, undo and redo in the block editor", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "groups.tzx"
        data = bytes.fromhex("5a 58 54 61 70 65 21 1a 01 14 21 01 41 24 02 00 20 4d 00 25 22 21 01 42 20 58 00 22")
        path.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_MOVE_UNIT="1", TAPEMZ_SCALE="100")
        subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30)
        if path.read_bytes() != data:
            raise ValueError("Moving a group changed the TZX source on disk")


def check_basic(exe):
    """Založí nový dokument BRD z dat s klamnou signaturou TMZ a posledním neúplným kusem."""
    print("Testing BASIC import through New Tape and the file browser", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        base = Path(tmp).resolve() / "Pásky"
        base.mkdir()
        src = base / "DATA.dat"
        data = b"TapeMZ!" + bytes([26, 1, 1]) + bytes(246) + bytes([123])
        if len(data) != 257:
            raise ValueError("Invalid BASIC fixture size")
        src.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_SCALE="100", TAPEMZ_LANG="cs",
                   TAPEMZ_BASIC=src.as_posix())
        subprocess.run([exe, "--smoke"], env=env, check=True, timeout=35)
        entries = list(base.iterdir())
        if src.read_bytes() != data or len(entries) != 1 or not entries[0].samefile(src):
            raise ValueError(f"Unexpected write during BASIC import: {entries}, changed: {src.read_bytes()!=data}")


def check_export(exe, lang="cs", scale="100", compact=False, keys=False):
    """Myší nebo jen klávesnicí uloží JSON i WAV z téhož náhledu se zastavením mezi pauzami."""
    print(f"Testing export preview, consent and saved JSON against the WAV ({lang}, {scale}%, compact={compact}, keys={keys})", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        base = Path(tmp).resolve()
        src, report, wav = base / "Vstup.tzx", base / "Přehled.json", base / "Zvuk.wav"
        data = bytes.fromhex("5a 58 54 61 70 65 21 1a 01 14 20 64 00 20 00 00 20 32 00")
        src.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_SCALE=scale, TAPEMZ_LANG=lang,
                   TAPEMZ_EXPORT_JSON=report.as_posix(), TAPEMZ_EXPORT_WAV=wav.as_posix())
        if keys:
            env["TAPEMZ_EXPORT_KEYS"]="1"
        if compact:
            env["TAPEMZ_COMPACT"] = "1"
        subprocess.run([exe, "--smoke", src], env=env, check=True, timeout=35,
                       stdout=sys.stdout, stderr=sys.stderr)
        saved = json.loads(report.read_bytes())
        if saved["schema"] != "TapeMZ-Export-1" or src.read_bytes() != data:
            raise ValueError("Unexpected report schema or changed input")
        for key, path in (("source", src), ("output", wav)):
            payload = path.read_bytes()
            if (saved[key]["sha256"] != hashlib.sha256(payload).hexdigest()
                    or saved[key]["bytes"] != len(payload)):
                raise ValueError(f"Incorrect {key} digest or length in the saved report")
        expected = [(0, 0, 4410, False), (1, 4410, 4410, True), (2, 4410, 6615, False)]
        route = [(i["index"], i["begin"], i["end"], i["stop"]) for i in saved["route"]]
        if route != expected or saved["output"]["frames"] != 6615 or saved["options"]["rate_hz"] != 44100:
            raise ValueError(f"Unexpected playback route: {route}")


def check_hysteresis(exe, lang="en", scale="100", compact=None):
    """Ověří opakování analýzy rušeného IC Turbo s hysterezí i shodu s výsledkem dávky."""
    batch = compact is not None or lang in ("cs", "en")
    if compact is None:
        compact = scale == "200"
    print(f"Testing noisy stereo and Schmitt retry ({lang}, {scale}%, compact={compact})", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        base = Path(tmp).resolve()
        source = base / "noisy.wav"
        tool = exe.with_name("test_tape_ops" + exe.suffix)
        subprocess.run([tool, "--signal-fixture"], cwd=base, check=True, timeout=30)
        expected = hashlib.sha256((base / "clean.tmz").read_bytes()).hexdigest()
        original = source.read_bytes()
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_HYSTERESIS=expected, TAPEMZ_SCALE=scale, TAPEMZ_LANG=lang)
        if compact:
            env["TAPEMZ_COMPACT"] = "1"
        subprocess.run([exe, "--smoke", source], env=env, check=True, timeout=35)
        if batch:
            print(f"Testing batch Schmitt decoding ({lang}, {scale}%)", flush=True)
            out = base / "outputs"
            out.mkdir()
            env.pop("TAPEMZ_HYSTERESIS")
            env.update(TAPEMZ_BATCH_WRITE=str(source), TAPEMZ_BATCH_DIR=str(out), TAPEMZ_BATCH_DECODE="1")
            subprocess.run([exe, "--smoke"], env=env, check=True, timeout=35, stdout=sys.stdout, stderr=sys.stderr)
            if hashlib.sha256((out / "noisy.tmz").read_bytes()).hexdigest() != expected:
                raise ValueError("Batch and individual Schmitt decoding differ")
        if source.read_bytes() != original:
            raise ValueError("Schmitt retry changed the input WAV")


def check_replay(exe, fixtures=None):
    """Ověří přiřazení a opakování průchodů nad vlastní sadou nebo kopií z jiného sestavení."""
    print("Testing session replay with two scan passes", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        base = Path(tmp).resolve()
        source = base / "triple.wav"
        session = base / "repeat.tmzsession"
        tool = exe.with_name("test_tape_ops" + exe.suffix)
        if fixtures is None:
            subprocess.run([tool, "--session-fixture"], cwd=base, check=True, timeout=30)
        else:
            # Zkoušíme pouze datové soubory. Program i prostředí sondy patří místnímu sestavení.
            for name in ("triple.wav", "repeat.tmzsession", "expected.tmz", "portable.tmzsession",
                         "archive.flac", "archive.tmzsession"):
                (base / name).write_bytes((fixtures / name).read_bytes())
        expected = hashlib.sha256((base / "expected.tmz").read_bytes()).hexdigest()
        originals = source.read_bytes(), session.read_bytes()
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_REPLAY=expected, TAPEMZ_SCALE="100")
        subprocess.run([exe, "--smoke", source, session], env=env, check=True, timeout=35)
        print("Testing standalone session, wrong checksum and relocated recording", flush=True)
        other = base / "other.wav"
        altered = bytearray(originals[0])
        altered[-2] ^= 1
        other.write_bytes(altered)
        moved = base / "Archiv" / "Nahrávka.wav"
        moved.parent.mkdir()
        moved.write_bytes(originals[0])
        link = dict(env, TAPEMZ_LINK_BAD=other.as_posix(), TAPEMZ_LINK_GOOD=moved.as_posix(), TAPEMZ_COMPACT="1")
        subprocess.run([exe, "--smoke", session], env=link, check=True, timeout=35,
                       stdout=sys.stdout, stderr=sys.stderr)
        print("Testing a portable session with a suggested recording name", flush=True)
        pair = moved.parent / "Relace.tmzsession"
        pair.write_bytes((base / "portable.tmzsession").read_bytes())
        subprocess.run([exe, "--smoke", pair], env=dict(link, TAPEMZ_SUGGEST="1"), check=True,
                       timeout=35, stdout=sys.stdout, stderr=sys.stderr)
        print("Testing cancelled audio selection in an unrelated recording", flush=True)
        cancel = dict(env, TAPEMZ_CANCEL_LINK=hashlib.sha256(altered).hexdigest(),
                      TAPEMZ_COMPACT="1", TAPEMZ_SCALE="200")
        subprocess.run([exe, "--smoke", other, session], env=cancel, check=True, timeout=35,
                       stdout=sys.stdout, stderr=sys.stderr)
        archive = base / "archive.flac"
        if archive.exists():
            print("Testing standalone session with a FLAC recording", flush=True)
            data = archive.read_bytes()
            portable = dict(link, TAPEMZ_LINK_GOOD=archive.as_posix(), TAPEMZ_LINK_COMPRESSED="1")
            subprocess.run([exe, "--smoke", base / "archive.tmzsession"], env=portable, check=True,
                           timeout=35, stdout=sys.stdout, stderr=sys.stderr)
            if archive.read_bytes() != data:
                raise ValueError("Restoring a session changed its FLAC recording")
        else:
            print("SKIP: FLAC session requires audio codecs")
        if other.read_bytes() != altered or moved.read_bytes() != originals[0]:
            raise ValueError("Linking changed the source or the rejected recording")
        if originals != (source.read_bytes(), session.read_bytes()):
            raise ValueError("Replaying a scan changed the session or source")


def check_listing(exe):
    """Ověří výběr řádku 1Z-016 a text programu se čtyřmi řádky z měření v emulátoru."""
    print("Testing BASIC source lines, Hexdump and listing export", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "Zdroj.mzf"
        out = Path(tmp) / "Řádky.txt"
        data = bytearray(128)
        data[0:3] = bytes([5, 65, 13])
        data.extend(bytes.fromhex("0d 00 0a 00 97 20 54 41 50 45 4d 5a 00 "
                                  "18 00 14 00 8d 20 49 f4 15 81 00 00 00 00 20 e0 20 15 84 20 00 00 00 00 "
                                  "0c 00 1e 00 8f 20 49 2c 49 fc 49 00 08 00 28 00 8e 20 49 00 00 00"))
        data[18] = len(data) - 128
        path.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_LIST=out.as_posix(), TAPEMZ_SCALE="100")
        subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30)
        rows = out.read_text(encoding="ascii").splitlines()
        if rows != ["10 REM TAPEMZ", "20 FOR I=1 TO 10", "30 PRINT I,I*I", "40 NEXT I"] or path.read_bytes() != data:
            raise ValueError(f"Unexpected BASIC listing or modified input: {rows}")


def check_z80(exe):
    """Ověří výběr instrukce přes Exec a porovná čtyři řádky včetně neúplného konce."""
    print("Testing Z80 entry point, Hexdump and listing export", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "Kód.mzf"
        out = Path(tmp) / "Výpis.txt"
        data = bytearray(128)
        data[0:3] = bytes([1, 65, 13])
        data[18:24] = struct.pack("<HHH", 8, 0x2100, 0x2101)
        data.extend(bytes.fromhex("00 DD 36 FE 05 18 FA ED"))
        path.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_Z80=out.as_posix(), TAPEMZ_SCALE="100")
        subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30)
        rows = [" ".join(line.split()) for line in out.read_text(encoding="ascii").splitlines()]
        if rows != ["2100 00 NOP", "2101 DD 36 FE 05 LD (IX-#02),#05", "2105 18 FA JR #2101",
                    "2107 ED DB #ED"] or path.read_bytes() != data:
            raise ValueError(f"Unexpected Z80 listing or modified input: {rows}")


def check_sheet(exe, compact=False):
    """Vybere dvě otevřené pásky a ověří archivní seznam i výstup názvu bez cesty."""
    print("Testing printable labels and both cassette sides", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        first = Path(tmp) / "Vstup & 1.mzf"
        second = Path(tmp) / "Kazeta & 2.mzf"
        out = Path(tmp) / "Štítky.html"
        data = bytearray(129)
        data[0] = data[18] = 1
        data[1:7] = b"ALPHA" + bytes([13])
        first.write_bytes(data)
        data[1:7] = b"BRAVO" + bytes([13])
        second.write_bytes(data)
        originals = first.read_bytes(), second.read_bytes()
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_SHEET=out.as_posix(), TAPEMZ_SCALE="100")
        if compact:
            env.update(TAPEMZ_COMPACT="1", TAPEMZ_LANG="cs", TAPEMZ_SCALE="200")
        subprocess.run([exe, "--smoke", first, second], env=env, check=True, timeout=30)
        html = out.read_text(encoding="utf-8")
        if (html.count("<table>") != 2 or html.count('class="label"') != 2 or "&amp;" not in html or
                "ALPHA" not in html or "BRAVO" not in html or "<script" in html or Path(tmp).name in html or
                originals != (first.read_bytes(), second.read_bytes())):
            raise ValueError("Invalid cassette print output")
        return html


def check_collection(exe, lang="en", scale="100"):
    """Ověří výběr programu v MZT a nezávisle přečte výstupní CSV s filtrem."""
    print("Testing collection search, CSV export and selection", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "Sada ## 1.mzt"
        out = Path(tmp) / "Výběr.csv"
        first = bytearray(129)
        first[0:5] = bytes([1, 65, 13, 13, 13])
        first[18] = 1
        second = bytearray(first)
        second[1:8] = b"UNIQUE" + bytes([13])
        data = first + second
        path.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_COLLECTION=path.as_posix(),
                   TAPEMZ_COLLECTION_OUT=out.as_posix(), TAPEMZ_SCALE=scale, TAPEMZ_LANG=lang)
        if lang != "en":
            env["TAPEMZ_COMPACT"] = "1"
        subprocess.run([exe, "--smoke"], env=env, check=True, timeout=30)
        with out.open(encoding="utf-8", newline="") as stream:
            rows = list(csv.DictReader(stream))
        if (path.read_bytes() != data or len(rows) != 1 or rows[0]["file"] != path.name or
                rows[0]["name"] != "UNIQUE" or rows[0]["index"] != "1" or rows[0]["body_count"] != "2" or
                rows[0]["mzf_sha256"] != hashlib.sha256(second).hexdigest()):
            raise ValueError("Wrong filtered collection data")


def check_rename(exe, lang="en", scale="100"):
    """Změní návrh po souhlasu, zkusí zápis bez nového potvrzení a poté vrátí uloženou změnu."""
    print("Testing MZF name padding, consent and undo", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "name.mzf"
        data = bytearray(129)
        data[:5] = bytes([1, 65, 13, 0xe8, 0xa9])
        data[17:19] = bytes([0xfe, 1])
        path.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_RENAME="1", TAPEMZ_SCALE=scale, TAPEMZ_LANG=lang)
        if scale == "200":
            env["TAPEMZ_COMPACT"] = "1"
        subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30)
        if scale == "100":
            subprocess.run([exe, "--smoke", path], env=dict(env, TAPEMZ_RENAME_MOUSE="1"), check=True, timeout=30)
        if path.read_bytes() != data:
            raise ValueError("Renaming an MZF changed the source on disk")


def check_byte(exe, lang="en", scale="100"):
    """Změní datový bajt přes skutečný panel Edit, zkontroluje historii i nezměněný soubor."""
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "data.tap"
        data = bytes([4, 0, 255, 1, 2, 252])
        path.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_BYTE="1", TAPEMZ_SCALE=scale, TAPEMZ_LANG=lang)
        if scale == "200":
            env["TAPEMZ_COMPACT"] = "1"
        subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30)
        if path.read_bytes() != data:
            raise ValueError("Editing a TAP changed the source on disk")
        if lang in ("cs","en"):
            path=Path(tmp) / "direct.tzx"
            data=b"ZXTape!"+bytes([0x1a,1,20,0x15,80,0,10,0,4,1,0,0,0x0b])
            path.write_bytes(data)
            subprocess.run([exe,"--smoke",path],env=dict(env,TAPEMZ_BITS="1",TAPEMZ_COMPACT="1"),
                           check=True,timeout=30,stdout=sys.stdout,stderr=sys.stderr)
            if path.read_bytes()!=data:
                raise ValueError("Editing bit data changed the source on disk")
            path = Path(tmp) / "custom.tzx"
            data = b"ZXTape!" + bytes([0x1a, 1, 20, 0x35]) + b"X" * 16 + bytes([2, 0, 0, 0, 0, 255])
            path.write_bytes(data)
            subprocess.run([exe, "--smoke", path], env=dict(env, TAPEMZ_CUSTOM="1", TAPEMZ_COMPACT="1"),
                           check=True, timeout=30)
            if path.read_bytes() != data:
                raise ValueError("Editing custom data changed the source on disk")


def check_tags(exe):
    """Vybere poslední neznámou značku a z přehledu přejde na useknutý blok."""
    print("Testing TLV page selection and Report navigation", flush=True)
    data = bytearray((ROOT / "tests/data/rom-800-nominal.tmz").read_bytes())
    if data[10] != 0x46 or data[168:170] != bytes(2) or len(data) != 321:
        raise ValueError("Unexpected layout of the reference TMZ")
    tags = b"".join(b"\x76\x71\x03\x00" + i.to_bytes(3, "little") for i in range(513))
    data[11:15] = (len(data) - 15 + len(tags)).to_bytes(4, "little")
    data[168:170] = len(tags).to_bytes(2, "little") + tags
    # Neúplný další blok s plným čtyřbajtovým polem délky.
    data.extend(b"\x46\xff\xff\xff\xff")
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        path = Path(tmp) / "tags.tmz"
        path.write_bytes(data)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_TAGS="1", TAPEMZ_COMPACT="1", TAPEMZ_SCALE="100")
        subprocess.run([exe, "--smoke", path], env=env, check=True, timeout=30)
        if path.read_bytes() != data:
            raise ValueError("Inspecting metadata changed the source")


def check_base(exe):
    """Ověří soukromou schránku a obnovení výchozího rozložení bez ztráty historie."""
    print("Testing private SDL clipboard, invalid data and undo", flush=True)
    for kind in ("MZF", "MZT", "TAP", "TZX", "TMZ"):
        env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", TAPEMZ_ISOLATED_CLIPBOARD=kind,
                   TAPEMZ_SPEED_SOURCE=str(ROOT / "tests/data/speed_2x.mzt"))
        subprocess.run([exe, "--smoke", "local", "test"], env=env, check=True, timeout=15)
    print("Testing reset, cancel, saved layout and retained history", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        base = Path(tmp).resolve()
        path = base / "desktop.conf"
        folder = base.as_posix()
        sample = (base / "Páska.mzt").as_posix()
        kept = dict(recent=sample, recent_folder=folder, open_folder=folder, save_folder=folder, bookmark=f"Archiv\t{folder}")
        write_profile(path, japanese_names=1, inspector=0, name_style=3, new_window=1, places_open=5, **kept,
                      **{"window.1": "20 20 960 600", "inspector_width.0": 300})
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_RESET="1", TAPEMZ_SCALE="100")
        subprocess.run([exe, "--smoke"], env=env, check=True, timeout=30)
        kept["recent_folder"] = folder.replace("/", chr(92)) if sys.platform == "win32" else folder
        defaults = dict(language="en", zoom=100, width=1280, height=800, maximized=0, inspector=1, name_style=2,
                        japanese_names=0, new_window=0, places_width=210, places_open=7, remember_recent=1,
                        audio_out="", audio_out_level=100, audio_out_invert=0, audio_in="", audio_in_invert=0, audio_listen="")
        if read_profile(path) != {key: [str(value)] for key, value in (defaults | kept).items()}:
            raise ValueError(f"Reset changed recent paths or failed to reset the layout: {read_profile(path)}")


def check_language(exe, lang):
    """Projde jeden jazyk: úvodní obrazovku, export, editory v 200 %, dávku a předvolby."""
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_COMPACT="1",
                   TAPEMZ_LANG=lang, TAPEMZ_WELCOME="1", TAPEMZ_MANUAL=check_manual(exe, lang))
        print(f"Testing compact welcome actions ({lang})", flush=True)
        for scale in ("100", "200"):
            subprocess.run([exe, "--smoke"], env=dict(env, TAPEMZ_SCALE=scale), check=True, timeout=30)
    check_export(exe, lang)
    if lang in ("fr", "ja"):
        check_export(exe, lang, "200", True)
        check_export(exe, lang, "200", False)
    check_hysteresis(exe, lang, "200")
    print(f"Testing compact editors at 200% ({lang})", flush=True)
    check_rename(exe, lang, "200")
    check_byte(exe, lang, "200")
    check_clock(exe, lang, "200")
    check_part_preview(exe, lang, "200")
    check_batch_write(exe, lang)
    expected = "Settings"
    glyphs = ""
    if lang != "en":
        with (exe.parent / "locale" / lang / "LC_MESSAGES/tapemz.mo").open("rb") as f:
            catalog = gettext.GNUTranslations(f)
            expected = catalog.gettext("Settings")
            glyphs = "".join(sorted({c for key, value in catalog._catalog.items() if key
                                     for c in value if c.isprintable() and not c.isspace()}))
        if expected == "Settings":
            raise ValueError(f"Missing Settings translation for {lang}")
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        samples = Path(tmp) / "probe.mzt"
        # Dva úplné záznamy po 129 bajtech. Druhé jméno nemá terminátor a začíná na 82h.
        samples.write_bytes(b"".join(b"\x01" + name.ljust(17, b"\r") + b"\x01\x00" +
                                     bytes(108) + b"\xc9" for name in (b"PROBE", b"SECOND0123456789Z")))
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_PROBE="1", TAPEMZ_SCALE="100",
                   TAPEMZ_CHOOSE=lang, TAPEMZ_EXPECT=expected, TAPEMZ_GLYPHS=glyphs)
        print(f"Testing Settings, Records and Hexdump ({lang})", flush=True)
        command = [exe, "--smoke", samples]
        if lang == "cs":
            check_sync(command, env)
        else:
            subprocess.run(command, env=env, check=True, timeout=60)
        data = read_profile(Path(tmp) / "desktop.conf")
        if (data["language"] != [lang] or data["inspector"] != ["0"] or data["name_style"] != ["2"] or
                list(history(data)) != ["recent"] or [Path(name).name for name in data["recent"]] != [samples.name]):
            raise ValueError(f"Invalid saved preferences for {lang}: {data}")


def check_windows(exe):
    """Ověří přenosy, zavírání a výběr souborů mezi více okny. Bez systému oken neudělá nic."""
    if sys.platform=="win32" or os.environ.get("SDL_VIDEO_DRIVER")=="x11":
        check_converted_transfer(exe)
        print("Testing cross-window insert, append and undo", flush=True)
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        env.update(TAPEMZ_DRAG="1", TAPEMZ_SCALE="100")
        command = [exe, "--smoke", ROOT / "tests/data/speed_2x.mzt", ROOT / "tests/data/emutest.mzf"]
        subprocess.run(command, env=env, check=True, timeout=30)
        subprocess.run(command, env=dict(env, TAPEMZ_APPEND="1"), check=True, timeout=30)
        print("Testing filtered groups, reverse ranges, clipboard, context menus and undo", flush=True)
        with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
            group = Path(tmp) / "group.mzt"
            group.write_bytes(b"".join(b"\x01" + name.ljust(17, b"\r") + b"\x01\x00" +
                                       bytes(108) + bytes([i]) for i, name in enumerate(
                                           [b"KEEP0", b"OTHER", b"KEEP2", b"KEEP3", b"KEEP4"])))
            for options in ({}, {"TAPEMZ_APPEND": "1"}, {"TAPEMZ_CHECKS": "1"}, {"TAPEMZ_CLIPBOARD": "1"},
                            {"TAPEMZ_CLIPBOARD": "1", "TAPEMZ_APPEND": "1"},
                            {"TAPEMZ_ROW_MENU": "1"}, {"TAPEMZ_ROW_MENU": "1", "TAPEMZ_APPEND": "1"}):
                subprocess.run(command[:-1] + [group], env=dict(env, TAPEMZ_GROUP="1", **options),
                               check=True, timeout=30)
        print("Testing viewport close during queued reads", flush=True)
        with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
            sources = [Path(tmp) / name for name in ("first.mzf", "cancel.mzf", "keep.mzf")]
            content = (ROOT / "tests/data/emutest.mzf").read_bytes()
            for source in sources:
                source.write_bytes(content)
            pending = dict(env, TAPEMZ_CLOSE_READ=str(sources[1]), TAPEMZ_KEEP_READ=str(sources[2]))
            pending.pop("TAPEMZ_DRAG")
            subprocess.run([exe, "--smoke", sources[0]], env=pending, check=True, timeout=30)
            if any(path.read_bytes() != content for path in sources):
                raise ValueError("Closing a viewport changed an input file")
        print("Testing tape switcher across windows with identical names", flush=True)
        with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
            copies = [Path(tmp) / folder / "Páska.mzf" for folder in ("alpha", "beta")]
            for path in copies:
                path.parent.mkdir()
                path.write_bytes((ROOT / "tests/data/emutest.mzf").read_bytes())
            switch = dict(env, TAPEMZ_SWITCH="1", TAPEMZ_LANG="cs")
            switch.pop("TAPEMZ_DRAG")
            subprocess.run([exe, "--smoke", *copies], env=switch, check=True, timeout=30)
        print("Testing file browser ownership, save, cancelled and confirmed reload", flush=True)
        with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
            sample = Path(tmp).resolve() / "Česká páska.mzf"
            original = (ROOT / "tests/data/emutest.mzf").read_bytes()
            sample.write_bytes(original)
            env.pop("TAPEMZ_DRAG")
            paths = [sample.as_posix()]
            if sys.platform=="win32":
                paths.append(paths[0].replace("/", "\\"))
            output = sample.parent / "Výstup"
            output.mkdir()
            for i, path in enumerate(paths):
                copy = output / f"Kopie pásky {i}.mzf"
                target = copy.as_posix().replace("/", "\\") if i else copy.as_posix()
                export = sample.with_name(f"Záloha {i}.mzf")
                env_save = dict(env, TAPEMZ_PICK_FOLDERS="1", TAPEMZ_PICK=path, TAPEMZ_PICK_SAVE=target,
                                TAPEMZ_PICK_COPY=path.replace(sample.name, export.name))
                subprocess.run([exe, "--smoke"], env=env_save, check=True, timeout=60)
                changed = original[:1] + b"Q" + original[2:]
                if sample.read_bytes() != original or copy.read_bytes() != changed or export.read_bytes() != changed:
                    raise ValueError("Save, Save As or Save Copy As wrote unexpected bytes")


def run_parts(exe, steps, jobs):
    """Spustí každý krok ve vlastním procesu, nejvýše jobs souběžně. Výpis kroku ukáže celý až po jeho konci.

    Při selhání kroku doběhnou i ostatní a program skončí kódem 1.
    """
    def run(number):
        command = [sys.executable, "-B", __file__, sys.argv[1], "--step", str(number)]
        result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        sys.stdout.buffer.write(result.stdout)
        sys.stdout.buffer.flush()
        return result.returncode

    with ThreadPoolExecutor(jobs) as pool:
        codes = list(pool.map(run, range(len(steps))))
    failed = [f"{step[0].__name__}{step[2:]}" for step, code in zip(steps, codes) if code]
    if failed:
        sys.exit("GUI interaction tests failed: " + ", ".join(failed))


def main():
    """Ověří izolovanou schránku a spustí každou jazykovou variantu s vlastním adresářem bez uživatelských dat."""
    exe = ROOT / sys.argv[1]
    locales = sorted((ROOT / "src/locale").glob("*/LC_MESSAGES/tapemz.po"))
    languages = ["en"] + [p.parents[1].name for p in locales]
    if sys.argv[2:3] == ["--replay-from"]:
        if len(sys.argv) != 4:
            raise SystemExit("Expected a directory containing the session fixtures")
        check_replay(exe, Path(sys.argv[3]))
        return
    if sys.argv[2:] == ["--long-recording"]:
        for scale in ("100", "200"):
            check_wave_tail(exe, scale, 90)
        return
    if sys.argv[2:] == ["--browser-dpi"]:
        for lang in languages:
            for scale in ("100", "125", "150", "200"):
                for compact in (True, False):
                    check_typed(exe, lang, scale, compact)
                    check_format_filter(exe, lang, scale, compact)
        print(f"Browser tests passed in {len(languages) * 8} configurations")
        return
    matrices = {
        "--settings-dpi": ("Settings", check_settings_dpi),
        "--navigation-dpi": ("Navigation", check_navigation),
        "--join-dpi": ("Assembly", check_join),
        "--recovery-dpi": ("Recovery", check_hysteresis),
    }
    if len(sys.argv) == 3 and sys.argv[2] in matrices:
        name, check = matrices[sys.argv[2]]
        for lang in languages:
            for scale in ("100", "125", "150", "200"):
                for compact in (True, False):
                    check(exe, lang, scale, compact)
        print(f"{name} tests passed in {len(languages) * 8} configurations")
        return
    if sys.argv[2:] in (["--export-dpi"], ["--export-keys-dpi"]):
        keys = sys.argv[2] == "--export-keys-dpi"
        for lang in languages:
            for scale in ("100", "125", "150", "200"):
                for compact in (True, False):
                    check_export(exe, lang, scale, compact, keys)
        print(f"Export tests passed in {len(languages) * 8} configurations")
        return
    # Kroky mají vlastní dočasné složky a na pořadí nezáleží. Dlouhé jazykové kroky jdou první, aby souběžný běh nečekal na konec.
    steps = [(check_language, exe, lang) for lang in languages] + [
        (check_base, exe),
        (check_zoom, exe),
        (check_zoom, exe, "200"),
        (check_visits, exe),
        (check_export, exe, "cs", "200", True, True),
        (check_typed, exe),
        (check_typed, exe, "de", "200", True),
        (check_format_filter, exe),
        (check_format_filter, exe, "en", "100", False),
        (check_places, exe),
        (check_parallel_places, exe),
        (check_tags, exe),
        (check_listing, exe),
        (check_z80, exe),
        (check_sheet, exe),
        (check_sheet, exe, True),
        (check_collection, exe),
        (check_collection, exe, "cs", "200"),
        (check_sides, exe),
        (check_balance, exe),
        (check_join, exe),
        (check_locate, exe),
        (check_zx_create, exe),
        (check_zip, exe),
        (check_drop, exe),
        (check_put, exe),
        (check_extract_one, exe),
        (check_extract_rows, exe),
        (check_rename, exe),
        (check_byte, exe),
        (check_inspector, exe),
        (check_clock, exe),
        (check_insert_clock, exe),
        (check_part_preview, exe),
        (check_group_move, exe),
        (check_wrap, exe),
        (check_graph, exe),
        (check_branch, exe),
        (check_hardware, exe),
        (check_handles, exe),
        (check_wave_tail, exe),
        (check_wave_tail, exe, "200"),
        (check_wave_scan, exe),
        (check_wave_scan, exe, "200"),
        (check_route, exe),
        (check_mask, exe),
        (check_tab, exe),
        (check_tab, exe, True),
        (check_key_release, exe),
        (check_keys, exe),
        (check_sort, exe),
        (check_reorder, exe),
        (check_basic, exe),
        (check_hysteresis, exe),
        (check_replay, exe),
        (check_navigation, exe, "ja", "200", True),
        (check_media, exe),
        (check_contrast, exe),
        (check_batch_directory, exe),
        (check_batch_details, exe),
        (check_batch_csv, exe),
        (check_system_language, exe),
        (check_accented_folder, exe),
        (check_settings_dpi, exe, "cs", "200", True),
        (check_audio_settings, exe, "en", "100", False),
        (check_audio_settings, exe, "de", "200", True),
        (check_windows, exe),
    ]
    if len(sys.argv) == 4 and sys.argv[2] == "--step":
        check, *arguments = steps[int(sys.argv[3])]
        check(*arguments)
        return
    if len(sys.argv) == 4 and sys.argv[2] == "--jobs":
        run_parts(exe, steps, int(sys.argv[3]))
    elif sys.argv[2:]:
        sys.exit("Usage: runner.py EXECUTABLE [--jobs N|--step N|--export-dpi|--export-keys-dpi|--navigation-dpi|--settings-dpi|--join-dpi|--long-recording]")
    else:
        for check, *arguments in steps:
            check(*arguments)
    print("GUI interaction tests passed")


def check_ids():
    """Spustí main() a skončí chybou, když měly dva prvky jednoho snímku stejné ID ImGui.

    Kolize zapisuje sonda (src/tapemz/click_probe.cpp) do souboru GUI_ID_LOG. Kroky spuštěné přes --step ho zdědí
    a vyhodnocuje ho jen první proces.
    """
    os.environ["SDL_AUDIO_DRIVER"] = "dummy"  # platí pro všechna spuštění programu, skutečná zařízení nikdy
    if os.environ.get("GUI_ID_LOG"):
        main()
        return
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        log = Path(tmp) / "ids.log"
        os.environ["GUI_ID_LOG"] = str(log)
        try:
            main()
        finally:
            lines = sorted(set(log.read_text(encoding="utf-8", errors="replace").splitlines())) if log.exists() else []
            for line in lines:
                print("Duplicate ImGui ID:", line, flush=True)
    if lines:
        sys.exit("GUI interaction tests found duplicate ImGui IDs")


if __name__ == "__main__":
    check_ids()

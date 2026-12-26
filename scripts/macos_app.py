"""Sestaví z přeloženého GUI aplikaci pro macOS (TapeMZ.app) a zabalí ji do ZIPu. Volá ho `make portable-mac`.

Samotný build/desktop/tapemz potřebuje knihovny z Homebrew a nejde na něj pustit soubor z Finderu ani Docku.
Postup je převzatý z programu mzdisk. Aplikace má tuto stavbu:

    TapeMZ.app/Contents/Info.plist       jméno, verze, typy souborů
    TapeMZ.app/Contents/MacOS/tapemz     program
    TapeMZ.app/Contents/Frameworks/      přibalené knihovny
    TapeMZ.app/Contents/Resources/       písma, překlady, příručka, licence, ikona

Program hledá písma, překlady a příručku ve složce, kterou vrátí SDL_GetBasePath(). To je v aplikaci .app složka
Resources. Seznam těchto souborů je společný s balíky pro Windows a Linux (package_gui.py).

Skript používá jen nástroje systému a Xcode Command Line Tools: otool, install_name_tool, codesign, sips, iconutil
a ditto. Aplikace je podepsaná jen místně (ad hoc), bez účtu vývojáře Apple. Staženou aplikaci proto macOS napoprvé
zablokuje, návod je v přiloženém README-macOS.txt.

Na konci se zkontroluje, že všechny odkazy na knihovny míří do systému nebo do Frameworks a že podpis platí.
"""
from pathlib import Path
import platform
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile
from package_gui import BUILD, GUI, ROOT, collect, documents

BUNDLE_ID = "io.github.michalhucik.tapemz"
FRAMEWORKS = "@executable_path/../Frameworks/"
# Knihovny, které má každý macOS, se nepřibalují.
SYSTEM = ("/usr/lib/", "/System/")
# Přípona a popis souborů, které jde otevřít dvojklikem a puštěním na ikonu. WAV má vlastní typ v systému.
DOCUMENTS = (("tmz", "TapeMZ tape image"), ("tzx", "TZX tape image"), ("tap", "ZX Spectrum tape image"),
             ("mzf", "Sharp MZ program"), ("mzt", "Sharp MZ tape image"), ("m12", "Sharp MZ program, M12"))
WAVE = "com.microsoft.waveform-audio"
# Soubory s licencí v kořeni balíku Homebrew.
NOTICES = re.compile(r"(?:LICEN[CS]E|COPYING|COPYRIGHT|NOTICE)(?:[._-].*)?", re.I)
# Knihovny pod LGPL, k nimž Homebrew v kořeni balíku text LGPL nepřikládá: balík -> jméno souboru v licencích.
# Kořen balíku gettext má jen COPYING s GPLv3, LGPL 2.1 pro libintl je ve zdrojích gettextu v intl/COPYING.LIB.
# Doplní se text LGPL 2.1 ze scripts/notices/ (převzatý beze změny ze stejného souboru v MSYS2).
LGPL = {"gettext": "intl/COPYING.LIB"}
LGPL_TEXT = ROOT / "scripts" / "notices" / "LGPL-2.1.txt"

README = """TapeMZ! {version} for macOS ({arch})

Requires macOS {minos} or newer.

First start
-----------
The application is not signed with an Apple developer certificate, so macOS
blocks it after download:

1. Move TapeMZ.app to the Applications folder and open it. macOS refuses.
2. Open System Settings > Privacy & Security, scroll down and click
   "Open Anyway" next to TapeMZ. Confirm.

Or remove the download mark in Terminal:

    xattr -dr com.apple.quarantine /Applications/TapeMZ.app

This is needed only once.

Opening files
-------------
Drop a TMZ, TZX, TAP, MZF, MZT, M12 or WAV file onto the window or onto the
icon in Finder or the Dock, or use Open With. If no window is empty, a file
dropped onto the icon opens in a new one. In shortcuts use Cmd wherever the
menus say Ctrl.

https://github.com/michalhucik/TapeMZ
"""


def run(*cmd):
    """Spustí příkaz a vrátí jeho výstup, při chybě vyvolá ValueError s textem chyby."""
    cmd = [str(part) for part in cmd]
    result = subprocess.run(cmd, capture_output=True, text=True)
    if result.returncode:
        raise ValueError(f"{' '.join(cmd)} failed:\n{result.stdout}{result.stderr}")
    return result.stdout


def libraries(path):
    """Odkazy na knihovny v souboru Mach-O bez vlastního jména knihovny."""
    refs = re.findall(r"^\t(\S.*?) \(compatibility version", run("otool", "-L", path), re.M)
    own = run("otool", "-D", path).splitlines()[1:] if path.suffix == ".dylib" else []
    return [ref for ref in refs if ref not in own]


def load_commands(path):
    """Vrátí cesty rpath a nejnižší verzi macOS jako dvojici čísel."""
    out = run("otool", "-l", path)
    rpaths = re.findall(r"cmd LC_RPATH\n\s*cmdsize \d+\n\s*path (.+?) \(offset", out)
    found = re.search(r"^\s*minos (\d+)\.(\d+)", out, re.M) or \
        re.search(r"LC_VERSION_MIN_MACOSX\n.*\n\s*version (\d+)\.(\d+)", out)
    return rpaths, tuple(map(int, found.groups())) if found else (0, 0)


def locate(ref, source, rpaths):
    """Najde skutečný soubor odkazu z knihovny nebo programu source."""
    here = str(source.resolve().parent)

    def expand(text):
        """Dosadí složku zdrojového souboru, program sám leží mimo aplikaci."""
        return Path(text.replace("@loader_path", here).replace("@executable_path", here))

    if ref.startswith("@rpath/"):
        places = [expand(p) / ref[len("@rpath/"):] for p in [*rpaths, here]]
    else:
        places = [expand(ref)]
    for place in places:
        if place.is_file():
            return place.resolve()
    raise ValueError(f"Library {ref} needed by {source} not found")


def bundle_libraries(program, frameworks):
    """Přibalí nesystémové knihovny a přepíše odkazy na ně.

    Vrátí slovník soubor v aplikaci -> původní soubor."""
    frameworks.mkdir()
    done = {}
    queue = [(program, program)]        # soubor v aplikaci a odkud se hledají jeho knihovny
    while queue:
        target, source = queue.pop()
        rpaths, _ = load_commands(source)
        changes = []
        for ref in libraries(source):
            if ref.startswith(SYSTEM):
                continue
            real = locate(ref, source, rpaths)
            copy = frameworks / Path(ref).name
            if copy not in done:
                done[copy] = real
                shutil.copy(real, copy)
                copy.chmod(0o755)
                queue.append((copy, real))
            elif done[copy] != real:
                raise ValueError(f"Two different libraries named {copy.name}: {done[copy]} and {real}")
            changes += ["-change", ref, FRAMEWORKS + copy.name]
        for rpath in dict.fromkeys(rpaths):
            changes += ["-delete_rpath", rpath]
        if target != program:
            changes += ["-id", FRAMEWORKS + target.name]
        if changes:
            # Úprava zneplatní podpis, na konci se podepíše všechno znovu.
            run("install_name_tool", *changes, target)
    return done


def library_notices(sources):
    """Najde licence přibalených knihoven v jejich balících Homebrew.

    Vrátí slovník cesta v Resources -> soubor. Knihovna bez nalezené licence je chyba (ValueError).
    Přibalené knihovně ze seznamu LGPL, jejíž licence text LGPL neobsahují, se přidá LGPL_TEXT."""
    files = {}
    missing = []
    for source in sources:
        parts = source.parts
        if "Cellar" not in parts or len(parts) < parts.index("Cellar") + 4:
            missing.append(str(source))
            continue
        keg = Path(*parts[:parts.index("Cellar") + 3])
        found = [p for p in sorted(keg.iterdir()) if p.is_file() and NOTICES.fullmatch(p.name)]
        if not found:
            missing.append(str(source))
        for notice in found:
            files[f"licenses/{keg.parent.name}/{notice.name}"] = notice
    if missing:
        raise ValueError("Missing library notices: " + ", ".join(missing))
    for package, name in LGPL.items():
        own = [source for target, source in files.items() if target.startswith(f"licenses/{package}/")]
        if own and not any(b"GNU LESSER GENERAL PUBLIC LICENSE" in source.read_bytes() for source in own):
            files[f"licenses/{package}/{name}"] = LGPL_TEXT
            print(f"Added the LGPL text to licenses/{package}/{name}", flush=True)
    return files


def make_icon(logo, out):
    """Ze čtvercového PNG vyrobí ikonu .icns se všemi velikostmi."""
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp) / "tapemz.iconset"
        folder.mkdir()
        for size in (16, 32, 128, 256, 512):
            for scale in (1, 2):
                name = f"icon_{size}x{size}{'@2x' if scale == 2 else ''}.png"
                run("sips", "-z", size * scale, size * scale, logo, "--out", folder / name)
        run("iconutil", "-c", "icns", folder, "-o", out)


def info_plist(version, minos, languages):
    """Obsah Info.plist. Verze aplikace smí mít jen čísla, přípona jako -dev se vynechá."""
    number = re.match(r"\d+(?:\.\d+)*", version)[0]
    types = [(f"{BUNDLE_ID}.{ext}", ext, text) for ext, text in DOCUMENTS]
    documents = [{"CFBundleTypeName": text, "CFBundleTypeRole": "Editor", "LSHandlerRank": "Alternate",
                  "LSItemContentTypes": [uti], "CFBundleTypeExtensions": [ext]} for uti, ext, text in types]
    documents.append({"CFBundleTypeName": "Tape recording", "CFBundleTypeRole": "Viewer",
                      "LSHandlerRank": "Alternate", "LSItemContentTypes": [WAVE]})
    return {
        "CFBundleDevelopmentRegion": "en",
        "CFBundleDisplayName": "TapeMZ!",
        "CFBundleDocumentTypes": documents,
        "CFBundleExecutable": "tapemz",
        "CFBundleIconFile": "tapemz",
        "CFBundleIdentifier": BUNDLE_ID,
        "CFBundleInfoDictionaryVersion": "6.0",
        "CFBundleLocalizations": ["en", *languages],
        "CFBundleName": "TapeMZ!",
        "CFBundlePackageType": "APPL",
        "CFBundleShortVersionString": number,
        "CFBundleVersion": number,
        "LSApplicationCategoryType": "public.app-category.utilities",
        "LSMinimumSystemVersion": minos,
        "NSHighResolutionCapable": True,
        "NSMicrophoneUsageDescription": "TapeMZ! records tapes from the selected audio input.",
        "NSPrincipalClass": "NSApplication",
        "UTImportedTypeDeclarations": [
            {"UTTypeIdentifier": uti, "UTTypeDescription": text, "UTTypeConformsTo": ["public.data"],
             "UTTypeTagSpecification": {"public.filename-extension": [ext]}} for uti, ext, text in types],
    }


def verify(app, files):
    """Ověří, že aplikace nepotřebuje nic mimo systém a že podpis platí."""
    frameworks = app / "Contents" / "Frameworks"
    for path in files:
        for ref in libraries(path):
            inside = ref.startswith(FRAMEWORKS) and (frameworks / ref[len(FRAMEWORKS):]).is_file()
            if not inside and not ref.startswith(SYSTEM):
                raise ValueError(f"{path} still depends on {ref}")
        if load_commands(path)[0]:
            raise ValueError(f"{path} still has an rpath")
    run("codesign", "--verify", "--deep", "--strict", app)


def build(version):
    """Sestaví složku a ZIP v portable/, předchozí výsledek stejného jména nahradí."""
    arch = platform.machine()
    name = f"tapemz-gui-{version}-macos-{arch}"
    folder = ROOT / "portable" / name
    app = folder / "TapeMZ.app"
    contents = app / "Contents"
    resources = contents / "Resources"
    files = {**collect(), **documents()}
    shutil.rmtree(folder, ignore_errors=True)
    (contents / "MacOS").mkdir(parents=True)
    resources.mkdir()

    binary = contents / "MacOS" / "tapemz"
    shutil.copy(files.pop("tapemz"), binary)
    bundled = bundle_libraries(binary, contents / "Frameworks")
    files.update(library_notices(bundled.values()))
    for target, source in files.items():
        path = resources / target
        path.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(source, path)
    make_icon(GUI / "resources" / "tapemz.png", resources / "tapemz.icns")

    code = [binary, *sorted(bundled)]
    minos = "{}.{}".format(*max(load_commands(path)[1] for path in code))
    languages = sorted(path.name for path in (BUILD / "locale").iterdir())
    with (contents / "Info.plist").open("wb") as stream:
        plistlib.dump(info_plist(version, minos, languages), stream)
    (folder / "README-macOS.txt").write_text(README.format(version=version, arch=arch, minos=minos), encoding="utf-8")

    for path in [*sorted(bundled), app]:        # nejdřív knihovny, pak celek
        run("codesign", "--force", "--sign", "-", path)
    verify(app, code)

    archive = folder.with_name(name + ".zip")
    archive.unlink(missing_ok=True)
    run("ditto", "-c", "-k", "--keepParent", folder, archive)       # zachová práva a podpis
    print("Bundled libraries: " + ", ".join(path.name for path in sorted(bundled)))
    print(f"Requires macOS {minos} or newer ({arch})")
    print(f"=== Done: {archive} ===")


if __name__ == "__main__":
    if len(sys.argv) != 2 or not re.fullmatch(r"[0-9][a-zA-Z0-9.-]*", sys.argv[1]):
        sys.exit("Usage: macos_app.py VERSION")
    if sys.platform != "darwin":
        sys.exit("TapeMZ.app can be built only on macOS")
    try:
        build(sys.argv[1])
    except (OSError, ValueError) as error:
        sys.exit(f"Packaging failed: {error}")

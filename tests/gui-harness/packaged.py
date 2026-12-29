"""Ověří obsah lokálních ZIPů proti sestavení a spuštění z čisté dočasné složky."""
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import zipfile
from unittest.mock import patch

from runner import ROOT, check_manual

sys.path.insert(0, str(ROOT / "scripts"))
import package_gui


def check_msys_prefix():
    """Odmítne chybné prostředí ještě před generováním příruček a zápisem balíku."""
    tool, _ = package_gui.find_tools()
    with patch.dict(os.environ):
        for value in (None, "", "/", ".", "ucrt64", str(tool.parent), str(tool)):
            if value is None:
                os.environ.pop("MSYSTEM_PREFIX", None)
            else:
                os.environ["MSYSTEM_PREFIX"] = value
            try:
                package_gui.collect()
            except ValueError as error:
                if "MSYSTEM_PREFIX" not in str(error):
                    raise
            else:
                raise ValueError(f"Unexpectedly accepted MSYSTEM_PREFIX={value!r}")
        os.environ["MSYSTEM_PREFIX"] = str(tool.parent.parent)
        package_gui.find_tools()
    print("MSYS2 package prefix checks passed")


def check_notices(files):
    """Ověří, že balík nese celé složky licencí přibalených knihoven MSYS2 včetně podsložek.

    Text LGPL pro libintl je ve složce gettext-runtime jen v podsložce intl/, kořenový COPYING na něj
    pouze odkazuje. Proto se navíc vyžaduje, aby licence libintl obsahovaly text LGPL.
    Chybějící soubor je chyba (ValueError)."""
    tool, _ = package_gui.find_tools()
    root = (tool.parent.parent / "share" / "licenses").resolve()
    packages = {key.split("/")[1] for key, source in files.items()
                if key.startswith("licenses/") and Path(source).resolve().is_relative_to(root)}
    for package in sorted(packages):
        folder = root / package
        expected = {f"licenses/{package}/{p.relative_to(folder).as_posix()}" for p in folder.rglob("*") if p.is_file()}
        missing = sorted(expected - set(files))
        if missing:
            raise ValueError("Missing library notices: " + ", ".join(missing))
    if "libintl-8.dll" in files and not any(
            key.startswith("licenses/gettext-runtime/") and b"GNU LESSER GENERAL PUBLIC LICENSE" in source.read_bytes()
            for key, source in files.items()):
        raise ValueError("Missing the LGPL text for libintl-8.dll")
    print(f"Library notices of {len(packages)} MSYS2 packages verified", flush=True)


def verify_archive(path, prefix, files, directory):
    """Ověří přesný seznam a bajty proti sestavení. Cílové cesty určuje jen seznam místních vstupů."""
    sums = []
    with zipfile.ZipFile(path) as archive:
        names = {prefix + "/" + key for key in [*files, "SHA256SUMS"]}
        if len(archive.infolist()) != len(names) or set(archive.namelist()) != names:
            raise ValueError(f"Missing, duplicate or unexpected archive entry in {path.name}")
        for key, source in sorted(files.items()):
            member = prefix + "/" + key
            expected = source.read_bytes()
            if key.endswith("/notice.txt"):
                expected = expected.split(b"*/", 1)[0] + b"*/\n"
            if archive.getinfo(member).file_size != len(expected):
                raise ValueError(f"File size mismatch: {member}")
            content = archive.read(member)
            if content != expected:
                raise ValueError(f"Archive differs from local build: {member}")
            sums.append(hashlib.sha256(content).hexdigest() + "  " + key)
            dest = directory / key
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(content)
            if key == "tapemz":
                if not (archive.getinfo(member).external_attr >> 16) & 0o100:
                    raise ValueError("Missing executable permission in Linux ZIP")
                dest.chmod(0o755)
        if archive.read(prefix + "/SHA256SUMS") != ("\n".join(sums) + "\n").encode():
            raise ValueError("Invalid archive checksum list")
    print(f"Verified {len(files)} local files and checksums in {path.name}", flush=True)


def smoke(root):
    """Otevře syntetický TZX a ověří sestavení okna, jazykové příručky a neporušenost zdroje."""
    exe = root / ("tapemz.exe" if os.name == "nt" else "tapemz")
    for lang in ["en", *sorted(p.parents[1].name for p in (root / "locale").glob("*/LC_MESSAGES/tapemz.mo"))]:
        check_manual(exe, lang)
    source = root.parent / "Páska ## 1.tzx"
    sample = b"ZXTape!" + bytes.fromhex("1a 01 14 21 01 41 20 6400 22")
    source.write_bytes(sample)
    image = root.parent / "okno.bmp"
    config = root.parent / "profil"
    config.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
    env.update(SDL_AUDIO_DRIVER="dummy", TAPEMZ_LANG="cs", TAPEMZ_CONFIG_DIR=str(config), TAPEMZ_ABOUT="1",
               TAPEMZ_SCALE="100", TAPEMZ_SCREENSHOT=str(image))
    startup = None
    if os.name == "nt":
        system = Path(env["WINDIR"])
        env["PATH"] = os.pathsep.join(map(str, (system / "System32", system)))
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = subprocess.SW_HIDE
    else:
        env.pop("LD_LIBRARY_PATH", None)
        env["PATH"] = os.defpath
    subprocess.run([exe, "--smoke", source], cwd=root, env=env, startupinfo=startup, timeout=45, check=True)
    with image.open("rb") as stream:
        if stream.read(2) != b"BM" or image.stat().st_size < 4096 or source.read_bytes() != sample:
            raise ValueError("Expected a rendered BMP and unchanged input tape")
    print("Clean package launch and localized manuals verified", flush=True)


def main():
    """Použije běžné sestavení a tytéž vstupy jako balicí skript. Nepřijímá cizí archivy."""
    desktop = sys.argv[2:] == ["--win32"]
    if desktop and os.name != "nt":
        raise RuntimeError("The private Win32 desktop requires Windows")
    if (len(sys.argv) != 2 and not desktop) or not re.fullmatch(r"tapemz-gui-[0-9][a-zA-Z0-9.-]*", sys.argv[1]):
        raise ValueError("Expected a versioned GUI package name")
    name = sys.argv[1]
    if os.name == "nt":
        check_msys_prefix()
    files = package_gui.collect()
    if os.name == "nt":
        check_notices(files)
    release = dict(files)
    docs = ROOT / "docs"
    for lang in ("cz", "en"):
        for stem in ("TapeMZ", "gui-tapemz", "tmz-specification", "tmz-v1.1-specification"):
            for ext, folder in (("md", docs), ("html", package_gui.HTML)):
                release[f"docs/{lang}/{stem}.{ext}"] = folder / lang / f"{stem}.{ext}"
        for image in re.findall(r"\]\((img/[a-z-]+\.png)\)", (docs / lang / "gui-tapemz.md").read_text(encoding="utf-8")):
            release[f"docs/{lang}/{image}"] = docs / lang / image
    if (ROOT / "LICENSE").is_file():
        release["LICENSE"] = ROOT / "LICENSE"
    packages = [(name, name, release)]
    if os.name == "nt":
        packages.append(("TapeMZ-win64-dev", "TapeMZ", files))
    for zip_name, prefix, sources in packages:
        with tempfile.TemporaryDirectory(prefix="TapeMZ ověření ") as tmp:
            directory = Path(tmp).resolve() / prefix
            verify_archive(ROOT / "portable" / (zip_name + ".zip"), prefix, sources, directory)
            smoke(directory)
            if desktop:
                import windows_desktop
                windows_desktop.run(directory / "tapemz.exe", system_path=True)


if __name__ == "__main__":
    main()

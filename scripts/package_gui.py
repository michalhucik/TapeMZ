"""Sestavení lokálního vývojového balíku TapeMZ! pro Windows a Linux z ověřených vstupů."""

import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import zipfile
from gui_manual import generate


ROOT = Path(__file__).resolve().parents[1]
GUI = ROOT / "src" / "tapemz"
BUILD = ROOT / os.environ.get("TAPEMZ_PACKAGE_BUILD", "build/desktop")
HTML = ROOT / os.environ.get("TAPEMZ_PACKAGE_HTML", "html-docs")
SYSTEM = set("""
advapi32 bcrypt gdi32 imm32 kernel32 ole32 oleaut32 opengl32 setupapi
shell32 shlwapi user32 version winmm
""".split())
PACKAGES = {
    "libgcc_s_seh-1": "libgcc", "libstdc++-6": "libstdc++",
    "libwinpthread-1": "libwinpthread", "libiconv-2": "libiconv",
    "libintl-8": "gettext-runtime", "sdl3": "SDL3",
    "zlib1": "zlib", "libz-1": "zlib", "libsndfile-1": "libsndfile", "libflac": "flac", "libogg-0": "libogg",
    "libopus-0": "opus", "libmpg123-0": "mpg123", "libmp3lame-0": "lame",
    "libvorbis-0": "libvorbis", "libvorbisenc-2": "libvorbis",
}


def check_prefix(tool):
    """Ověří, že MSYS2 i CMake používají stejný kořen pro nástroje a licence."""
    raw = os.environ.get("MSYSTEM_PREFIX", "")
    message = ("Invalid MSYSTEM_PREFIX. Run make in the matching MSYS2 shell "
               "or set MSYSTEM_PREFIX=/ucrt64 for a UCRT64 build.")
    if raw.startswith("/") and not raw.startswith("//"):
        # Nativní Python obvykle dostane cestu již převedenou při spuštění z MSYS2.
        try:
            raw = subprocess.check_output(["cygpath", "-am", raw], text=True).strip()
        except (OSError, subprocess.CalledProcessError) as error:
            raise ValueError(message) from error
    prefix = Path(raw)
    if not prefix.is_absolute() or prefix == prefix.parent or not prefix.is_dir():
        raise ValueError(message)
    if not prefix.samefile(tool.parent.parent):
        raise ValueError(f"MSYSTEM_PREFIX {prefix} does not match the CMake toolchain at {tool.parent.parent}.")


def find_tools():
    """Použije stejnou sadu nástrojů jako sestavení CMake, i pod MSYS Pythonem."""
    cache = (BUILD / "CMakeCache.txt").read_text(encoding="utf-8")
    match = re.search(r"^CMAKE_OBJDUMP:FILEPATH=(.+)$", cache, re.M)
    if not match:
        raise ValueError("Configure the Windows desktop build with objdump first.")
    path = match[1]
    if os.name != "nt" and re.match("^[A-Za-z]:", path):
        path = subprocess.check_output(["cygpath", "-u", path], text=True).strip()
    tool = Path(path)
    if not tool.is_file():
        raise ValueError("Missing objdump: " + path)
    check_prefix(tool)
    return tool, "TAPEMZ_RAPIDJSON_INCLUDE:PATH=" in cache and \
        "TAPEMZ_RAPIDJSON_INCLUDE:PATH=TAPEMZ_RAPIDJSON_INCLUDE-NOTFOUND" not in cache


def collect():
    """Odvodí tranzitivní uzávěr závislostí bez kopírování cizích souborů z build/."""
    cache = (BUILD / "CMakeCache.txt").read_text(encoding="utf-8")
    if "TAPEMZ_UI_PROBE:BOOL=OFF" not in cache.splitlines() or "TAPEMZ_CLICK_PROBE:BOOL=ON" in cache.splitlines():
        raise ValueError("A regular build without the GUI probe is required")
    if os.name == "nt":
        tool, rapid = find_tools()
    binary = "tapemz.exe" if os.name == "nt" else "tapemz"
    files = {binary: BUILD / binary, "tapemz.bmp": BUILD / "tapemz.bmp",
             "licenses/imgui/LICENSE.txt": GUI / "vendor" / "imgui" / "LICENSE.txt"}
    files["licenses/dasm-z80/LICENSE"] = ROOT / "src/libs/tape_ops/z80/LICENSE"
    for folder in ("igfd", "igfd/dirent", "imwidgets"):
        files[f"licenses/{folder}/LICENSE"] = GUI / "vendor" / folder / "LICENSE"
    for source in sorted((ROOT / "src" / "locale").glob("*/LC_MESSAGES/tapemz.po")):
        name = "locale/" + source.parents[1].name + "/LC_MESSAGES/tapemz.mo"
        files[name] = BUILD / name
    for name in ("Inter-Regular.ttf", "Inter-SemiBold.ttf", "JetBrainsMono-Regular.ttf", "lucide.ttf", "mzglyphs.ttf",
                 "Inter-LICENSE.txt", "JetBrainsMono-OFL.txt", "lucide-LICENSE.txt", "mzglyphs-LICENSE.txt"):
        files["fonts/" + name] = GUI / "fonts" / name
    files.update(generate(BUILD))
    if os.name != "nt":
        return files
    prefix = tool.parent.parent
    packages = {"rapidjson"} if rapid else set()
    queue = [files["tapemz.exe"]]
    seen = set()
    while queue:
        path = queue.pop()
        info = subprocess.check_output([str(tool), "-p", str(path)], encoding="utf-8",
                                       errors="replace", env={**os.environ, "LC_ALL": "C"})
        imports = re.findall(r"DLL Name:\s*(\S+)", info)
        if "pei-x86-64" not in info or not imports:
            raise ValueError(f"Expected a 64-bit Windows binary: {path}")
        for name in imports:
            base = name.lower().removesuffix(".dll")
            if base.startswith("api-ms-win-") or base in SYSTEM or base in seen:
                continue
            if base not in PACKAGES:
                raise ValueError("Unreviewed desktop dependency: " + name)
            seen.add(base)
            package = PACKAGES[base]
            # Starší MSYS2 distribuovalo obě běhové knihovny ve společném balíku.
            if package in ("libgcc", "libstdc++") and not (prefix / "share" / "licenses" / package).is_dir():
                package = "gcc-libs"
            packages.add(package)
            files[name] = BUILD / name
            queue.append(files[name])

    for package in sorted(packages):
        folder = prefix / "share" / "licenses" / package
        # Celá složka i s podsložkami: text LGPL pro libintl je v gettext-runtime/intl/COPYING.LIB
        # a kořenový COPYING na něj jen odkazuje. Jména podsložek se zachovají, soubory se v nich opakují.
        notices = sorted(p for p in folder.rglob("*") if p.is_file())
        if not notices and package in ("lame", "libvorbis"):
            # Některé sestavy MSYS2 mají oznámení pouze v hlavičkách knihoven.
            header = "lame/lame.h" if package == "lame" else "vorbis/codec.h"
            files[f"licenses/{package}/notice.txt"] = prefix / "include" / header
            continue
        if not notices:
            raise ValueError("Missing package notices: " + package)
        for notice in notices:
            files[f"licenses/{package}/{notice.relative_to(folder).as_posix()}"] = notice
    return files


def documents():
    """Uživatelská dokumentace verzovaného balíku v Markdownu a HTML a licence projektu, pokud v kořeni je."""
    files = {}
    for lang in ("cz", "en"):
        for name in ("TapeMZ", "gui-tapemz", "tmz-specification", "tmz-v1.1-specification"):
            files[f"docs/{lang}/{name}.md"] = ROOT / "docs" / lang / (name + ".md")
            files[f"docs/{lang}/{name}.html"] = HTML / lang / (name + ".html")
        for image in sorted((ROOT / "docs" / lang / "img").glob("*.png")):
            files[f"docs/{lang}/img/{image.name}"] = image
    if (ROOT / "LICENSE").is_file():
        files["LICENSE"] = ROOT / "LICENSE"
    return files


def main():
    """Sestaví adresář nebo ZIP z ověřených vstupů a zkontroluje shodu včetně CRC."""
    files = collect()
    if len(sys.argv) == 1 and os.name != "nt":
        raise ValueError("Use make release-gui for a native Linux package")
    prefix = "TapeMZ"
    output = ROOT / "portable" / "TapeMZ-win64-dev.zip"
    if len(sys.argv) > 1:
        if len(sys.argv) != 3 or sys.argv[1] not in ("--portable", "--release") or not re.fullmatch(
                r"tapemz-gui-[0-9][a-zA-Z0-9.-]*", sys.argv[2]):
            raise ValueError("Expected --portable or --release and a versioned GUI name")
        prefix = sys.argv[2]
        output = output.parent / (prefix + ".zip")
        files.update(documents())

    output.parent.mkdir(exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as handle:
        temp = Path(handle.name)
    try:
        with zipfile.ZipFile(temp, "w", zipfile.ZIP_DEFLATED) as archive:
            hashes = []
            for name, path in sorted(files.items()):
                data = path.read_bytes()
                if name.endswith("/notice.txt"):
                    data = data.split(b"*/", 1)[0] + b"*/\n"
                if name == "tapemz":
                    archive.write(path, prefix + "/" + name)
                else:
                    archive.writestr(prefix + "/" + name, data)
                hashes.append(hashlib.sha256(data).hexdigest() + "  " + name)
            archive.writestr(prefix + "/SHA256SUMS", "\n".join(hashes) + "\n")
        with zipfile.ZipFile(temp) as archive:
            if archive.testzip() is not None:
                raise ValueError("Archive verification failed.")
            if len(sys.argv) > 1:
                for member in archive.namelist():
                    target = output.parent / member
                    if sys.argv[1] == "--portable":
                        if target.resolve() != target.absolute():
                            raise ValueError(f"Unexpected link: {target}")
                        target.parent.mkdir(parents=True, exist_ok=True)
                        target.write_bytes(archive.read(member))
                        if target.name == "tapemz":
                            target.chmod(0o755)
                    elif target.read_bytes() != archive.read(member):
                        raise ValueError(f"Portable file differs: {member}")
                if sys.argv[1] == "--portable":
                    print(f"Portable directory: {output.parent / prefix}")
                    return
        temp.replace(output)
    finally:
        if temp.exists():
            temp.unlink()
    print(f"Local development package: {output} ({len(files)} files plus checksums)")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"Packaging failed: {error}")

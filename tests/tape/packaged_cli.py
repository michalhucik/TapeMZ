"""Prověří obsah distribuce CLI a obě cesty převodu mimo zdrojový strom."""
import argparse
import os
from pathlib import Path
import stat
import subprocess
import tempfile
import zipfile

import reference


def expected_files(build, docs, tools, suffix):
    """Sestaví nezávislý seznam binárek, zdrojů návodů a vygenerovaného HTML."""
    files = {f"bin/{name}{suffix}": build / (name + suffix) for name in tools}
    for lang in ("cz", "en"):
        for source in (docs / lang).glob("*.md"):
            files[f"docs/{lang}/{source.name}"] = source
            html = source.with_suffix(".html").name
            files[f"docs/{lang}/{html}"] = build / "html-docs" / lang / html
        for image in (docs / lang / "img").glob("*.png"):
            files[f"docs/{lang}/img/{image.name}"] = image
    files["README.md"] = docs / "en/TapeMZ.md"
    files["README_cz.md"] = docs / "cz/TapeMZ.md"
    if Path("LICENSE").is_file():
        files["LICENSE"] = Path("LICENSE")
    return files


def unpack(archive, files, root):
    """Přijme jen přesné kopie očekávaných souborů. Cesty na disku tvoří podle manifestu."""
    prefix = archive.stem + "/"
    with zipfile.ZipFile(archive) as package:
        members = [entry for entry in package.infolist() if not entry.is_dir()]
        wanted = {prefix + name for name in files}
        actual = {entry.filename for entry in members}
        if len(members) != len(wanted) or actual != wanted:
            raise ValueError(f"Unexpected or duplicate archive entries: {actual ^ wanted}")
        for relative, source in files.items():
            entry = package.getinfo(prefix + relative)
            if entry.file_size != source.stat().st_size or stat.S_ISLNK(entry.external_attr >> 16):
                raise ValueError(f"Incorrect size or file type: {relative}")
            data = package.read(entry)
            if data != source.read_bytes():
                raise ValueError(f"Package differs from build: {relative}")
            target = root / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
            if os.name != "nt" and relative.startswith("bin/"):
                if not ((entry.external_attr >> 16) & stat.S_IXUSR):
                    raise ValueError(f"Not executable in archive: {relative}")
                target.chmod(0o700)


def roundtrip(root, work, suffix):
    """Spustí pět extrahovaných nástrojů v novém adresáři s omezenými cestami knihoven."""
    env = os.environ.copy()
    for key in ("LD_LIBRARY_PATH", "LD_PRELOAD", "DYLD_LIBRARY_PATH"):
        env.pop(key, None)
    if os.name == "nt":
        env["PATH"] = str(Path(env["SYSTEMROOT"]) / "System32") + os.pathsep + env["SYSTEMROOT"]
    else:
        env["PATH"] = os.defpath

    def run(name, *args):
        """Selhání nástroje i překročení limitu ukončí test."""
        subprocess.run([root / "bin" / (name + suffix), *args], cwd=work, env=env,
                       check=True, timeout=30, stdout=subprocess.DEVNULL)

    samples = reference.samples()
    for name in ("program.mzf", "data.tap"):
        (work / name).write_bytes(samples[name][0])
    run("mzf2tmz", "program.mzf", "image.tmz", "--profile", "ROM-800-NOMINAL")
    run("tmzinfo", "image.tmz")
    run("tmz2mzf", "image.tmz", "--output", "again.mzf")
    run("tap2tmz", "data.tap", "image.tzx")
    run("tmz2tap", "image.tzx", "again.tap")
    for original, result in (("program.mzf", "again.mzf"), ("data.tap", "again.tap")):
        for name in (original, result):
            if (work / name).read_bytes() != samples[original][0]:
                raise ValueError(f"Unexpected content: {name}")


def main():
    """Ověří předaný ZIP podle obsahu aktuálního sestavení a návodů."""
    parser = argparse.ArgumentParser(description="Verify the CLI release ZIP and run two round trips.")
    parser.add_argument("archive", type=Path)
    parser.add_argument("build", type=Path)
    parser.add_argument("docs", type=Path)
    parser.add_argument("tools", nargs="+")
    args = parser.parse_args()
    if any(not name.isascii() or not name.isalnum() for name in args.tools):
        raise ValueError("Invalid tool name")
    suffix = ".exe" if os.name == "nt" else ""
    files = expected_files(args.build, args.docs, args.tools, suffix)
    with tempfile.TemporaryDirectory(prefix="TapeMZ zkouška ") as tmp:
        work = Path(tmp).resolve()
        root = work / args.archive.stem
        unpack(args.archive, files, root)
        roundtrip(root, work, suffix)
    print(f"Verified CLI package {args.archive.name}: {len(files)} files and two round trips")


if __name__ == "__main__":
    main()

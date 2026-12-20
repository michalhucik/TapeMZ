"""Ověření oddělených skupin Make nad dočasným sestavením bez zásahu do běžných výstupů."""

import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def snapshot():
    """Vrátí seznam verzovaných příruček a jejich otisků nezávisle na koncích řádků v Git."""
    return {f.as_posix(): hashlib.sha256(f.read_bytes()).digest()
            for f in Path("html-docs").glob("*/*.html")}


def check_install(folder, run, cli):
    """Odděleně i společně nasadí nástroje a návody do dočasného stromu s cizími soubory."""
    stage = folder / "stage with spaces"
    prefix = stage / "test"
    tools = prefix / "bin"
    docs = prefix / "docs"
    args = ["DESTDIR=" + stage.as_posix(), "PREFIX=/test", "BINDIR=/test/bin", "DOCDIR=/test/docs"]
    files = [tools / "keep", docs / "en/keep.md"]
    license_file = Path("LICENSE")
    if not license_file.is_file():
        files.append(docs / "LICENSE")
    for path in files:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"keep")
    guarded = {path: b"keep" for path in files}
    guides = Path("docs")
    manuals = {docs / f.relative_to(guides): f.read_bytes()
               for lang in ("cz", "en") for mask in ("*.md", "img/*.png") for f in (guides / lang).glob(mask)}
    manuals[docs / "README.md"] = manuals[docs / "en/TapeMZ.md"]
    manuals[docs / "README_cz.md"] = manuals[docs / "cz/TapeMZ.md"]
    if license_file.is_file():
        manuals[docs / "LICENSE"] = license_file.read_bytes()

    def verify(expected):
        """Porovná přesnou množinu cest i obsah dočasné instalace."""
        actual = {f: f.read_bytes() for f in stage.rglob("*") if f.is_file()}
        if actual != expected:
            changed = [str(f) for f in actual.keys() | expected.keys() if actual.get(f) != expected.get(f)]
            raise RuntimeError(f"Unexpected staged files: {changed}")

    run(*args, "install-cli-docs")
    verify({**guarded, **manuals})
    run(*args, "uninstall-cli-docs")
    verify(guarded)
    run(*args, "install")
    suffix = cli.suffix
    names = sys.argv[1:] or "tmzinfo mzf2tmz tmz2mzf tmz2wav wav2tmz tap2tmz tmz2tap tmzconv tmzedit dat2bsd bsd2dat".split()
    binaries = {tools / (name + suffix): (folder / (name + suffix)).read_bytes() for name in names}
    if tools / cli.name not in binaries or len(binaries) != len(names):
        raise RuntimeError(f"Unexpected CLI installation: {list(binaries)}")
    verify({**guarded, **manuals, **binaries})
    run(*args, "uninstall-cli")
    verify({**guarded, **manuals})
    run(*args, "install-cli")
    verify({**guarded, **manuals, **binaries})
    run(*args, "uninstall")
    verify(guarded)
    print("Staged install, uninstall and unrelated files verified")


def check():
    """Vytvoří skutečný strom Makefiles a zkontroluje nezávislost všech čtyř úklidů."""
    root = Path("build")
    root.mkdir(exist_ok=True)
    suffix = ".exe" if os.name == "nt" else ""
    with tempfile.TemporaryDirectory(prefix="make-test-", dir=root) as tmp:
        folder = Path(tmp).resolve().relative_to(Path.cwd().resolve())
        config = ["make", "--no-print-directory", "JOBS=8", "BUILD_DIR=" + folder.as_posix()]

        def run(*targets):
            """Spustí cíle v kořeni projektu s vyhrazeným BUILD_DIR."""
            subprocess.run([*config, *targets], check=True)

        def expect(present, absent):
            """Porovná přítomnost cílových souborů po úklidu."""
            for path in present:
                if not path.is_file():
                    raise RuntimeError(f"Missing output: {path}")
            for path in absent:
                if path.exists():
                    raise RuntimeError(f"Unexpected output: {path}")

        cli = folder / ("tmzinfo" + suffix)
        lib = folder / "libtmz.a"
        test = folder / ("test_tape_document" + suffix)
        html = folder / "html-docs" / "en" / "TapeMZ.html"
        guard = folder / "keep.txt"
        guard.write_text("unchanged", encoding="utf-8")
        original = snapshot()
        run("libs-clean", "cli-clean", "tests-clean", "docs-html-clean")
        run("all", "docs-html")
        expect([cli, lib, html, guard], [test])
        subprocess.run(["cmake", "--build", folder, "--target", "test_tape_document", "-j8"], check=True)
        check_install(folder, run, cli)
        run("cli-clean")
        expect([lib, test, html, guard], [cli])
        run("cli")
        run("libs-clean")
        expect([cli, test, html, guard], [lib])
        run("libs")
        run("tests-clean")
        expect([cli, lib, html, guard], [test])
        run("docs-html-clean")
        expect([cli, lib, guard], [html])
        if original != snapshot() or guard.read_text(encoding="utf-8") != "unchanged":
            raise RuntimeError("Unrelated files changed during the build")
    print("Make targets: isolated libraries, CLI, tests and HTML verified")


if __name__ == "__main__":
    check()

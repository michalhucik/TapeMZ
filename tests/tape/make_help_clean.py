"""Kontrola cílů make help a make clean bez zásahu do pracovního stromu.

Nápověda: každý cíl z .PHONY v Makefile má popis "## @skupina" a nápověda ho vypíše.
Úklid: běží nad kopií Makefile v dočasné složce s nastraženými výstupy. Smaže stromy sestavení,
katalogy a balíky aktuální verze. Starší vydání, kořen projektu a cizí složku bez CMakeCache.txt nechá.
"""

import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def make(*args, cwd):
    """Spustí make bez výpisu adresářů a vrátí jeho standardní výstup; při chybě skončí výjimkou."""
    return subprocess.run([MAKE, "--no-print-directory", *args], cwd=cwd, check=True,
                          capture_output=True, text=True).stdout


def phony(text):
    """Vrátí jména cílů z řádků .PHONY včetně pokračovacích řádků."""
    names = set()
    for line in re.sub(r"\\\r?\n", " ", text).splitlines():
        if line.startswith(".PHONY:"):
            names.update(line.split(":", 1)[1].split())
    return names


def check_help():
    """Ověří, že nápověda vypíše každý cíl z .PHONY a každý popsaný cíl patří do známé skupiny."""
    text = (ROOT / "Makefile").read_text(encoding="utf-8")
    listed = re.findall(r"^  (\S+)\s", make("help", cwd=ROOT), re.M)
    described = re.findall(r"^([a-z][a-zA-Z0-9_.-]*):.*## @[a-z]+ ", text, re.M)
    missing = sorted(phony(text) - set(listed))
    if missing:
        raise RuntimeError("Targets without help text: " + " ".join(missing))
    if sorted(described) != sorted(listed):
        raise RuntimeError("Help lists other targets than the Makefile describes (unknown group?)")
    print(f"make help: {len(listed)} targets described")


def check_clean():
    """Nastraží výstupy do kopie projektu a ověří, co make clean smaže a co nechá."""
    text = (ROOT / "Makefile").read_text(encoding="utf-8")
    cli = re.search(r"^RELEASE_VERSION := (\S+)", text, re.M).group(1)
    gui = re.search(r"^GUI_VERSION := (\S+)", text, re.M).group(1)
    with tempfile.TemporaryDirectory(prefix="make-clean-") as tmp:
        base = Path(tmp)
        work = base / "project"
        work.mkdir()
        shutil.copy(ROOT / "Makefile", work / "Makefile")
        removed = ["build/desktop/tapemz", "build/temp/out.wav", "build/doxygen/index.html", "build-gui-probe/tapemz",
                   "build-clang/CMakeCache.txt", "locale/cs/LC_MESSAGES/tapemz.mo",
                   f"portable/tapemz-cli-{cli}/README.md", f"portable/tapemz-cli-{cli}.zip",
                   f"portable/tapemz-gui-{gui}/tapemz", f"portable/tapemz-gui-{gui}.zip",
                   "portable/TapeMZ-win64-dev.zip"]
        kept = ["portable/tapemz-cli-0.9.0.zip", "portable/tapemz-cli-0.9.0/README.md"]
        for name in removed + kept:
            path = work / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("x", encoding="utf-8")
        make("clean", cwd=work)
        left = [name for name in removed if (work / name).exists()]
        lost = [name for name in kept if not (work / name).exists()]
        if left or lost or (work / "build").exists():
            raise RuntimeError(f"make clean left {left}, removed {lost}")

        # Pojistky: kořen projektu ani cizí složka bez CMakeCache.txt se nesmažou, cizí strom CMake ano.
        foreign = base / "foreign"
        foreign.mkdir()
        (foreign / "keep.txt").write_text("x", encoding="utf-8")
        cmake = base / "cmake-tree"
        cmake.mkdir()
        (cmake / "CMakeCache.txt").write_text("x", encoding="utf-8")
        make("clean", "BUILD_DIR=../project", "GUI_PROBE_DIR=../foreign", cwd=work)
        make("clean", "BUILD_DIR=../cmake-tree", cwd=work)
        if not (work / "Makefile").exists() or not (foreign / "keep.txt").exists() or cmake.exists():
            raise RuntimeError("make clean safety checks failed")
    print("make clean: build trees, translations and current packages removed, older releases kept")


if __name__ == "__main__":
    MAKE = sys.argv[1] if len(sys.argv) > 1 else os.environ.get("MAKE", "make")
    check_help()
    check_clean()

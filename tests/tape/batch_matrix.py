"""Prověří očekávané kombinace převodů nad syntetickými páskami bez soukromých dat."""
import argparse
import csv
from pathlib import Path
import subprocess
import tempfile


TARGETS = "tmz mzt unicmt tzx tap wav mzf decode flac aiff au".split()
SHARP = {"tmz", "mzt", "unicmt", "mzf"}
ZX = {"tmz", "tzx", "tap"}
AUDIO = {"wav", "flac", "aiff", "au"}


def expected(name, target):
    """Vrátí očekávaný počet souborů nezávisle na výpisu testu."""
    if name == "short.mzf":
        return 0
    if name.startswith("recording."):
        return int(target in AUDIO or target == "decode")
    if name == "speed.mzt" and target == "mzf":
        return 2
    return int(target in AUDIO or target in (ZX if name.startswith("data.") else SHARP))


def verify(folder, source, target, count):
    """Zkontroluje adresář, příponu, signaturu a u přímé extrakce i všechny bajty."""
    outputs = list((folder / f"{source}-{target}").iterdir())
    if len(outputs) != count:
        raise ValueError(f"{source} -> {target}: unexpected files {outputs}")
    suffix = {"decode": "tmz", "unicmt": "mzt"}.get(target, target)
    signatures = {"tmz": b"TapeMZ!\x1a", "tzx": b"ZXTape!\x1a", "wav": b"RIFF",
                  "aiff": b"FORM", "au": b".snd", "flac": b"fLaC"}
    for path in outputs:
        data = path.read_bytes()
        if path.suffix != "." + suffix or not data or not data.startswith(signatures.get(suffix, b"")):
            raise ValueError(f"{source} -> {target}: incorrect type {path.name}")
        if suffix == "wav" and data[8:12] != b"WAVE":
            raise ValueError("Invalid WAVE signature")
        if suffix in ("mzf", "tap", "mzt"):
            reference = (folder / ("data.tap" if suffix == "tap" else "program.mzf")).read_bytes()
            if suffix == "mzt" and target == "unicmt":
                if not data.endswith(reference):
                    raise ValueError(f"{source}: changed final UniCMT program")
            elif data != reference * (2 if suffix == "mzt" and source == "speed.mzt" else 1):
                raise ValueError(f"{source} -> {target}: changed program bytes")


def run(executable, report):
    """Vyžádá celou matici, zkontroluje ji a volitelně uloží CSV s počty výstupů."""
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        folder = Path(tmp)
        result = subprocess.run([executable.resolve(), "--matrix"], cwd=folder, check=True,
                                stdout=subprocess.PIPE, text=True, errors="replace", timeout=180)
        rows = {}
        for line in result.stdout.splitlines():
            if line.startswith("Matrix "):
                _, source, target, number = line.split()
                if (source, target) in rows:
                    raise ValueError(f"Duplicate result: {line}")
                rows[source, target] = int(number)
        sources = ["program.mzf", "program.m12", "speed.mzt", "program.tmz", "data.tap",
                   "data.tzx", "short.mzf", "recording.wav"]
        targets = TARGETS[:8]
        if ("recording.flac", "wav") in rows:
            sources.extend(["recording.flac", "recording.aiff", "recording.au"])
            targets = TARGETS
        matrix = { (src, dst): expected(src, dst) for src in sources for dst in targets }
        if rows != matrix:
            raise ValueError(f"Unexpected combinations: {rows.items() ^ matrix.items()}")
        for (src, dst), count in matrix.items():
            verify(folder, src, dst, count)
        if report:
            with report.open("x", encoding="utf-8", newline="") as stream:
                writer = csv.writer(stream)
                writer.writerow(["source", *targets])
                for src in sources:
                    writer.writerow([src, *(rows[src, dst] for dst in targets)])
        print(f"Batch matrix: {len(rows)} cases, {sum(rows.values())} files, "
              f"{list(rows.values()).count(0)} rejected conversions")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Check individual and batch conversion results.")
    parser.add_argument("executable", type=Path)
    parser.add_argument("--csv", type=Path, help="Save output counts in a new CSV file.")
    args = parser.parse_args()
    run(args.executable, args.csv)

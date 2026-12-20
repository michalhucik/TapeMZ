"""Nezávislé malé obrazy pásek a ověření proti verzovanému manifestu bez použití atlasu."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile

MANIFEST = Path(__file__).with_name("manifest.json")


def mzf(name, body):
    """Sestaví hlavičku a data podle rozložení MZF, včetně všech 17 bajtů jména."""
    if len(name) != 17:
        raise ValueError("Expected 17 bytes in the file name field")
    return b"\x01" + name + struct.pack("<HHH", len(body), 0x1200, 0x1200) + bytes(104) + body


def split_blocks():
    """Vrátí celé fyzické bloky bez použití čtečky projektu nebo její tabulky délek."""
    return [bytes.fromhex(line) for line in (
        "21 03 412323",
        "24 0200",
        "10 0100 0400 ff1122cc",
        "11 7808 9b02 df02 5703 ae06 3310 04 0100 020000 ab5b",
        "12 0100 0200",
        "13 02 0100 0200",
        "14 5703 ae06 04 0100 020000 ab5b",
        "15 5000 0a00 04 010000 ab",
        "25",
        "22",
        "20 0000",
        "2b 01000000 01",
        "30 03 412323",
        "31 02 03 412323",
        "32 0600 01 00 03 412323",
        "35 000102030405060708090a0b0c0d0e0f 03000000 414243",
    )]


def block_prefixes(header, kind):
    """Odvodí výpis po každém dalším bajtu z hranic zadaných jednotlivými bloky."""
    data = header
    rows = [f"{kind} 0 0 0 0"]
    for block in split_blocks():
        for size in range(1, len(block) + 1):
            status = "OK" if size == len(block) else "SHORT"
            row = f"{len(data)} {size} {status} {block[0]:02x} 0 0 0 0 0 0"
            yield data + block[:size], "RAW", rows + [row]
        data += block
        rows.append(row)


def samples():
    """Vrátí zdroje, nápovědu formátu a očekávaný výpis odvozený z konstrukce vzorků."""
    name = b"ABCDEFGHIJKLMNOP\r"
    full = b"1234567890ABCDEFG"
    first = mzf(name, bytes([0x00, 0x7f, 0xff, 0x00]))
    empty = mzf(full, b"")
    speed = b"\x00CMTSPEED\r" + bytes(38) + struct.pack("<4H", 235, 247, 120, 139) + bytes(72)
    normal = "470 494 240 278"
    fast = "235 247 120 139"
    h1 = f"0 132 OK 01 4 0 {normal} {name.hex()}"
    control = f"132 128 OK 00 0 1 {fast} " + b"CMTSPEED\r".ljust(17, b"\x00").hex()
    h2 = f"260 128 OK 01 0 0 {fast} {full.hex()}"
    tmz = b"TapeMZ!\x1a\x01\x01"
    tzx = b"ZXTape!\x1a\x01\x14"
    tap = bytes.fromhex("0400 ff 11 22 cc")
    # Dva rámce stereo PCM16 s obrácenou polaritou a krajními hodnotami.
    wave = (b"RIFF" + struct.pack("<I", 44) + b"WAVEfmt " +
            struct.pack("<IHHIIHH", 16, 1, 2, 48000, 192000, 4, 16) +
            b"data" + struct.pack("<Ihhhh", 8, 32767, -32768, -1, 1))
    return {
        "program.mzf": (first, "MZF", ["MZF 0 0 0 0", h1]),
        "long-name.m12": (empty, "MZF", ["MZF 0 0 0 0", f"0 128 OK 01 0 0 {normal} {full.hex()}"]),
        "speed.mzt": (first + speed + empty, "MZF", ["MZF 0 0 0 0", h1, control, h2]),
        "tail.mzt": (first + b"xyz", "MZF", ["MZF 0 0 0 0", h1, "132 3 TAIL 00 0 0 0 0 0 0"]),
        "short-header.mzf": (first[:127], "MZF", ["MZF 0 0 0 0", "0 127 SHORT 00 0 0 0 0 0 0"]),
        "short-body.mzf": (first[:-2], "MZF", ["MZF 0 0 0 0", f"0 130 SHORT 01 2 0 {normal} {name.hex()}"]),
        "empty.tmz": (tmz, "RAW", ["TMZ 0 0 0 0"]),
        "boundaries.tmz": list(block_prefixes(tmz, "TMZ"))[-1],
        "boundaries.tzx": list(block_prefixes(tzx, "TZX"))[-1],
        "mixed.tmz": (tmz + b"\x30\x03ABC\x12\x10\x00\x02\x00\x20\x00\x00", "RAW",
                      ["TMZ 0 0 0 0", "10 5 OK 30 0 0 0 0 0 0", "15 5 OK 12 0 0 0 0 0 0",
                       "20 3 OK 20 0 0 0 0 0 0"]),
        "huge.tmz": (tmz + bytes.fromhex("46 ffffffff"), "RAW", ["TMZ 0 0 0 0", "10 5 SHORT 46 0 0 0 0 0 0"]),
        "loop.tzx": (tzx + bytes.fromhex("24 0200 20 0100 25"), "RAW",
                     ["TZX 0 0 0 0", "10 3 OK 24 0 0 0 0 0 0", "13 3 OK 20 0 0 0 0 0 0",
                      "16 1 OK 25 0 0 0 0 0 0"]),
        "signature.mzf": (tzx + bytes.fromhex("20 0100"), "MZF", ["TZX 0 0 0 0", "10 3 OK 20 0 0 0 0 0 0"]),
        "data.tap": (tap, "TAP", ["TAP 0 0 0 0", "0 6 OK ff 0 0 0 0 0 0"]),
        "xor.tap": (tap[:-1] + b"\x00", "TAP", ["TAP 0 0 0 0", "0 6 XOR ff 0 0 0 0 0 0"]),
        "truncated.tap": (tap[:-1], "TAP", ["TAP 0 0 0 0", "0 5 SHORT 00 0 0 0 0 0 0"]),
        "stereo.wav": (wave, "RAW", ["WAV 48000 2 16 2", "0 52 OK 00 8 0 0 0 0 0"]),
    }


def description(data):
    """Vytvoří kontrolní manifest ze zadání a bajtů, nezávisle na výstupu programu."""
    return {
        "origin": "Syntetické vstupy definované v tests/tape/reference.py bez souborů z atlasu.",
        "use": "Regresní zkoušky projektu. Vzorky neobsahují uživatelská data.",
        "samples": {
            name: dict(size=len(content), sha256=hashlib.sha256(content).hexdigest(),
                       hint=hint, expected=expected)
            for name, (content, hint, expected) in data.items()
        }
    }


def verify(build, suffix, data, folder):
    """Spustí sondu a skutečné nástroje ve vlastní dočasné složce, vstupy zkontroluje i po běhu."""
    def run(tool, *args):
        """Vrátí řádky stdout úspěšného nástroje, při chybě ohlásí příkaz a diagnostiku."""
        result = subprocess.run([build / (tool + suffix), *args], cwd=folder, capture_output=True,
                                text=True, errors="replace", timeout=30)
        if result.returncode:
            raise RuntimeError(f"{tool} {args} failed: {result.stderr} {result.stdout}")
        return result.stdout.splitlines()

    for name, (content, hint, expected) in data.items():
        (folder / name).write_bytes(content)
        actual = run("test_tape_document", "--inspect", name, hint)
        if actual != expected:
            raise ValueError(f"{name}: expected {expected}, got {actual}")
    prefixes = 0
    for kind in ("TZX", "TMZ"):
        complete = data["boundaries." + kind.lower()][0]
        path = folder / ("prefix." + kind.lower())
        for content, hint, expected in block_prefixes(complete[:10], kind):
            if content == complete:
                continue
            if not complete.startswith(content):
                raise ValueError(f"{kind}: invalid prefix generator")
            path.write_bytes(content)
            actual = run("test_tape_document", "--inspect", path.name, hint)
            if actual != expected or path.read_bytes() != content:
                raise ValueError(f"{kind} at {len(content)} bytes: expected {expected}, got {actual}")
            prefixes += 1
    run("mzf2tmz", "program.mzf", "program.tmz", "--profile", "ROM-800-NOMINAL")
    run("tmzinfo", "program.tmz")
    run("tmz2mzf", "program.tmz", "--output", "again.mzf")
    run("tap2tmz", "data.tap", "data.tzx")
    run("tmz2tap", "data.tzx", "again.tap")
    for src, out in (("program.mzf", "again.mzf"), ("data.tap", "again.tap")):
        if (folder / out).read_bytes() != data[src][0]:
            raise ValueError(f"{src}: round trip changed the input bytes")
    for name, (content, _, _) in data.items():
        if (folder / name).read_bytes() != content:
            raise ValueError(f"Input was modified: {name}")
    print(f"Reference data: {len(data)} samples, {prefixes} block prefixes, two CLI round trips, all inputs unchanged")


def main():
    """Ověří verzi dat před spuštěním. Volitelný výpis manifestu nepřepisuje soubory."""
    parser = argparse.ArgumentParser(description="Verify generated tape fixtures and CLI round trips.")
    parser.add_argument("--build", type=Path, default=Path("build"))
    parser.add_argument("--suffix", default="")
    parser.add_argument("--print-manifest", action="store_true")
    args = parser.parse_args()
    data = samples()
    manifest = description(data)
    if args.print_manifest:
        print(json.dumps(manifest, ensure_ascii=False, indent=2))
        return
    if manifest != json.loads(MANIFEST.read_text(encoding="utf-8")):
        raise ValueError("Reference data differ from the committed manifest")
    with tempfile.TemporaryDirectory(prefix="tapemz-reference-") as tmp:
        verify(args.build.resolve(), args.suffix, data, Path(tmp))


if __name__ == "__main__":
    main()

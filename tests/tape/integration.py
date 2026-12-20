"""Porovná převody aplikační knihovny s CLI. Volitelně prověří soukromou sbírku bez zveřejnění cest."""
import argparse
import csv
from collections import Counter
import hashlib
import json
import math
import random
import wave
from pathlib import Path
import subprocess
import tempfile

import reference


def execute(exe, work, *args):
    """Spustí nástroj pouze nad pracovními kopiemi a ověří návratový kód."""
    result = subprocess.run([exe, *args], cwd=work, text=True, errors="replace", timeout=180,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if result.returncode:
        raise RuntimeError(f"{exe.name} {args} failed: {result.stdout}")
    return result.stdout.strip()


def compare(cli, ops, suffix, work):
    """Porovná tři nezávislé vstupy a včetně hlavičky ověří shodu vytvořených WAV."""
    cases = reference.samples()
    for i, key in enumerate(("program.mzf", "long-name.m12", "speed.mzt")):
        data = cases[key][0]
        if i == 1:
            # Prázdné tělo doplníme jedním bajtem, sedmnáctý znak názvu zůstane zachován.
            data = data[:18] + b"\x01" + data[19:] + b"\xc9"
        if i == 2:
            data = data[:-128] + cases["program.mzf"][0]
        (work / key).write_bytes(data)
        if i == 2:
            print(execute(ops, work, "--mzt-check", key))
            continue
        direct = f"direct{i}.tmz"
        gui = f"gui{i}.tmz"
        execute(cli / ("mzf2tmz" + suffix), work, key, direct, "--profile", "ROM-800-NOMINAL")
        execute(ops, work, "--nominal", key, gui)
        if (work / gui).read_bytes() != (work / direct).read_bytes():
            raise ValueError(f"{key}: different TMZ bytes")
        execute(cli / ("tmz2wav" + suffix), work, direct, direct + ".wav")
        execute(ops, work, "--report", gui, gui + ".wav")
        report = json.loads((work / (gui + ".wav.json")).read_text(encoding="utf-8"))
        if report["schema"] != "TapeMZ-Export-1" or report["options"]["rate_hz"] != 44100:
            raise ValueError("Unexpected export options")
        for field, filename in (("source", gui), ("output", gui + ".wav")):
            content = (work / filename).read_bytes()
            info = report[field]
            if info["bytes"] != len(content) or info["sha256"] != hashlib.sha256(content).hexdigest():
                raise ValueError(f"Incorrect {field} checksum or size")
        if report["block_sources"] or report["route"][-1]["end"] != report["output"]["frames"] or report["route"][0]["begin"]:
            raise ValueError("Unexpected render route")
        if (work / (gui + ".wav")).read_bytes() != (work / (direct + ".wav")).read_bytes():
            raise ValueError(f"{key}: different WAV bytes")
    print("CLI and application library: identical TMZ and WAV bytes for MZF and M12")


def report_formats(ops, work):
    """Ověří skutečné výstupní bajty a původ položek pěti druhů páskových obrazů."""
    pause = bytes.fromhex("20 64 00")
    first = bytes.fromhex("03 00 ff 01 fe")
    last = bytes.fromhex("04 00 ff 01 02 fc")
    block = bytes.fromhex("10 e8 03")
    zx = block + first + pause + block + last
    tzx = b"ZXTape!\x1a\x01\x14" + zx
    tmz = (work / "gui0.tmz").read_bytes()
    mz = (work / "program.mzf").read_bytes()
    source = tmz + pause + tmz[10:]
    for target, raw, expected, origins, skipped in [
        ("tap", tzx, first + last, [0, 2], [1]),
        ("tzx", tzx, tzx, [0, 1, 2], []),
        ("tmz", tzx, b"TapeMZ!\x1a\x01\x01" + zx, [0, 1, 2], []),
        ("mzt", source, mz * 2, [0, 2], [1]),
        ("unicmt", source, mz * 2, [0, 2], [1]),
    ]:
        path = work / "report-source.bin"
        out = work / ("report." + target)
        path.write_bytes(raw)
        execute(ops, work, "--report", path.name, out.name, target)
        report = json.loads((work / (out.name + ".json")).read_bytes())
        if out.read_bytes() != expected or path.read_bytes() != raw:
            raise ValueError(f"{target}: unexpected export bytes")
        if report["block_sources"] != origins or report["omitted"] != skipped or report["route"]:
            raise ValueError(f"{target}: incorrect source mapping")
        if report["output"]["format"] != target or report["source"]["entries"] != 3:
            raise ValueError(f"{target}: incorrect format or entry count")
        for field, data in [("source", raw), ("output", expected)]:
            if report[field]["bytes"] != len(data) or report[field]["sha256"] != hashlib.sha256(data).hexdigest():
                raise ValueError(f"{target}: incorrect {field} checksum or size")
    print("Export reports: five tape formats, source indices, omissions and checksums verified")


def controls(ops, work):
    """Generuje bez převodníků projektu zvuky bez programů a měří falešná přijetí."""
    rate = 44100
    count = 3 * rate
    rng = random.Random(800)
    signals = {
        "quiet": bytes([128]) * count,
        "noise": rng.randbytes(count),
        "clicks": bytes(250 if i % 1271 == 0 else 128 for i in range(count)),
        "hum": bytes(round(128 + 80 * math.sin(2 * math.pi * 50 * i / rate)) for i in range(count)),
        "sweep": bytes(round(128 + 80 * math.sin(2 * math.pi * (110 + i / 80) * i / rate)) for i in range(count)),
    }
    for width in (6, 8, 10, 11, 12, 14, 16, 20, 24, 32):
        signals[f"tone-{width}"] = bytes(220 if i // width % 2 else 36 for i in range(count))
    metrics = {"--scan-control": [0, 0], "--scan-schmitt": [0, 0]}
    for name, pcm in signals.items():
        path = work / (name + ".wav")
        with wave.open(str(path), "wb") as stream:
            stream.setparams((1, 1, rate, count, "NONE", "NONE"))
            stream.writeframes(pcm)
        for mode, counts in metrics.items():
            total, denied, accepted, records = map(int, execute(ops, work, mode, path.name).split())
            if records or accepted:
                raise ValueError(f"{mode} {name}: unexpected {records} records, {accepted} accepted candidates")
            counts[0] += total
            counts[1] += denied
    for mode, (tones, rejected) in metrics.items():
        if not rejected:
            raise ValueError(f"{mode}: no rejected leaders in the control set")
        print(f"Audio controls {mode}: {len(signals)} signals, {tones} leaders, {rejected} rejected, no false positives")


def profiles(cli, ops, suffix, work):
    """Porovná profily programu MZF včetně rychlostí, zaváděcích tónů, pauz a přehrání."""
    source = "program.mzf"
    original = (work / source).read_bytes()
    options = ("ROM-800-EXACT", "TC-1.21", "UNICMT", "IC-10.2-NORMAL", "IC-10.2-TURBO",
               "IC-10.2-FASTIPL", "PEZIK-2.0A", "IC-10.2-CPM", "MZ800EMU-CMT")
    variants = [
        ("ROM-800-EXACT", "short", ["--gap", "short"]),
        ("ROM-800-NOMINAL", "rom", ["--gap", "rom"]),
        ("UNICMT", "short", ["--gap", "short"]),
        ("TC-1.21", "ratio", ["--speed", "7:3", "--loader", "n"]),
        ("IC-10.2-CPM", "3600", ["--bd", "3600"]),
        *((name, "3200", ["--bd", "3200"]) for name in
          ("IC-10.2-NORMAL", "IC-10.2-TURBO", "IC-10.2-FASTIPL", "PEZIK-2.0A")),
    ]
    for profile, variant, args in [(item, "", []) for item in options] + variants:
        direct = profile + variant + "-cli.tmz"
        gui = profile + variant + "-gui.tmz"
        if variant:
            args = [*args, "--pause", "321"]
        execute(cli / ("mzf2tmz" + suffix), work, source, direct, "--profile", profile, *args)
        execute(ops, work, "--profile", profile, *([variant] if variant else []), source, gui)
        if (work / gui).read_bytes() != (work / direct).read_bytes():
            raise ValueError(f"{profile} {variant}: different TMZ bytes")
        execute(cli / ("tmz2wav" + suffix), work, direct, direct + ".wav")
        execute(ops, work, gui, gui + ".wav")
        if (work / (gui + ".wav")).read_bytes() != (work / (direct + ".wav")).read_bytes():
            raise ValueError(f"{profile} {variant}: different WAV bytes")
        if (work / source).read_bytes() != original:
            raise ValueError(f"{profile}: changed input")
    print(f"Identical TMZ and WAV output for {len(options)} additional profiles and {len(variants)} timing variants")


def basic_files(cli, ops, suffix, work):
    """Porovná extrakci DAT pro oba typy BASICu a obě reprezentace TMZ včetně výplně."""
    def check(name, data, expected, block_id):
        if data[10] != block_id:
            raise ValueError(f"{name}: wrong BASIC container")
        path = work / (name + ".tmz")
        path.write_bytes(data)
        execute(cli / ("bsd2dat" + suffix), work, path.name, "--output", name + ".cli")
        execute(ops, work, "--dat", path.name, name + ".gui")
        if (path.read_bytes() != data or (work / (name + ".cli")).read_bytes() != expected
                or (work / (name + ".gui")).read_bytes() != expected):
            raise ValueError(f"{name}: unexpected BASIC data, padding or changed input")

    for kind, number in (("bsd", 3), ("brd", 4)):
        for length in (0, 1, 255, 256, 257, 512, 65024):
            name = f"{kind}-{length}"
            raw = bytes((i * 13 + (i >> 8) * 7 + 1) & 255 for i in range(length))
            count = max(1, (length + 255) // 256)
            expected = raw.ljust(count * 256, bytes(1))
            (work / (name + ".dat")).write_bytes(raw)
            execute(cli / ("dat2bsd" + suffix), work, name + ".dat", name + ".tmz", "--ftype", kind)
            execute(ops, work, "--pack", kind, name, name + ".dat", name + ".gui.tmz")
            if (work / (name + ".gui.tmz")).read_bytes() != (work / (name + ".tmz")).read_bytes():
                raise ValueError(f"{name}: DAT import differs from dat2bsd")
            check(name, (work / (name + ".tmz")).read_bytes(), expected, 0x46)
            if (work / (name + ".dat")).read_bytes() != raw:
                raise ValueError(f"{name}: changed DAT input")
            # Nezávislá hlavička a kusy bloku 45h, bez použití kodéru aplikace.
            header = bytes([number, 65, 13]) + bytes(125)
            body = bytes([2, 1, 232, 3]) + header + count.to_bytes(2, "little")
            body += b"".join((65535 if i + 1 == count else i).to_bytes(2, "little")
                             + expected[i * 256:(i + 1) * 256] for i in range(count))
            data = b"TapeMZ!\x1a\x01\x00\x45" + len(body).to_bytes(4, "little") + body
            check(name + "-old", data, expected, 0x45)
    print("BASIC import: 14 identical TMZ files. BASIC extraction: 28 BSD/BRD cases, identical DAT bytes including padding")


def editor(cli, revision, work):
    """Ověří diagnostiku v JSON i bajtovou shodu změn modulace včetně převodu na kratší blok."""
    samples = {name: bytes.fromhex(data) for name, data in
               (row.split() for row in execute(revision, work, "--editor-cases").splitlines())}
    good, xor, short = json.loads(samples["issues"])["entries"]
    raw = bytes([2, 0, 255, 255, 2, 0, 255, 0, 7, 0, 255, 1])
    if (b"PrivatePath" in samples["issues"] or short["origin"] !=
            {"sha256": hashlib.sha256(raw).hexdigest(), "bytes": len(raw), "offset": 8, "length": 4}):
        raise ValueError("Unexpected source range or leaked path in the tape catalog")
    if [row["entry_id"] for row in (good, xor, short)] != [1, 2, 3]:
        raise ValueError("Unexpected initial entry identifiers")
    if ("issue" in good or xor["issue"] != {"code": "xor", "area": "checksum", "offset": 6, "length": 2}
            or short["issue"] != {"code": "short", "area": "length", "offset": 8, "length": 2,
                                   "expected_bytes": 7, "available_bytes": 2}):
        raise ValueError("Unexpected diagnostic ranges in the tape catalog")
    for name, args in (("fastipl", ["--speed", "2:1"]), ("fsk", ["--fsk-speed", "5"]),
                       ("slow", ["--slow-speed", "2"]), ("direct", []), ("direct41", []),
                       ("turbo", ["--speed", "2:1"]), ("normal", ["--speed", "1:1"])):
        source = "turbo" if name in ("normal", "direct41") else "original"
        path = work / "source.tmz"
        path.write_bytes(samples[source])
        output = name + ".tmz"
        execute(cli, work, "set", path.name, "0", "--format", name.removesuffix("41"), *args, "-o", output)
        if path.read_bytes() != samples[source] or (work / output).read_bytes() != samples[name]:
            raise ValueError(f"tmzedit set mismatch for {name}")
        execute(cli, work, "validate", output)
        execute(cli, work, "list", output)
        execute(cli, work, "dump", output, "0")
    for index, source in enumerate(("original", "turbo")):
        path.write_bytes(samples[source])
        variants = [(f"pulse{index}{i}", fmt, "--pulse", "4981/4982,2493/2494")
                    for i, fmt in enumerate(("normal", "turbo", "fastipl"))]
        variants += [(f"ratio{index}{i}", "normal", "--speed", ratio) for i, ratio in
                     enumerate(("2:1", "2:1cpm", "3:1", "3:2", "7:3", "8:3", "9:7", "25:14"), 2)]
        for name, fmt, option, value in variants:
            output = name + ".tmz"
            execute(cli, work, "set", path.name, "0", "--format", fmt, option, value, "-o", output)
            if path.read_bytes() != samples[source] or (work / output).read_bytes() != samples[name]:
                raise ValueError(f"tmzedit set mismatch for {name}")
            execute(cli, work, "validate", output)
    for suffix in ("tmz", "tzx"):
        prefix = suffix + "11"
        path = work / ("source." + suffix)
        path.write_bytes(samples[prefix])
        for baud in ("1381", "1772", "2074", "2487"):
            output = prefix + baud + "." + suffix
            execute(cli, work, "set", path.name, "0", "--sinclair-speed", baud, "-o", output)
            if path.read_bytes() != samples[prefix] or (work / output).read_bytes() != samples[prefix + baud]:
                raise ValueError(f"tmzedit set mismatch for {prefix} at {baud} Bd")
            execute(cli, work, "validate", output)
    print("All six recording formats and 30 timing variants match tmzedit set")
    (work / "original.tmz").write_bytes(samples["original"])
    for name, source, args in (
            ("merge", "original", ["turbo.tmz"]),
            ("move", "merge", ["1", "0"]),
            ("remove", "move", ["0"]),
            ("add-text", "remove", ["--text", "MZ!"]),
            ("add-message", "add-text", ["--text", "RUN", "--time", "7"]),
            ("archive-info", "add-message", ["--title", "Program", "--author", "Author"]),
            ("update", "archive-info", ["--title", "New"])):
        verb = "archive-info" if name == "update" else name
        output = name + ".tmz"
        execute(cli, work, verb, source + ".tmz", *args, "-o", output)
        if (work / output).read_bytes() != samples[name]:
            raise ValueError(f"tmzedit {name} mismatch")
        execute(cli, work, "validate", output)
    execute(cli, work, "split", "merge.tmz", "-o", "side")
    if [part.read_bytes() for part in sorted(work.glob("side_*.tmz"))] != [samples["first"], samples["second"]]:
        raise ValueError("tmzedit split mismatch")
    for name in ("original", "turbo", "merge", "move", "remove", "add-text", "add-message", "archive-info"):
        if (work / (name + ".tmz")).read_bytes() != samples[name]:
            raise ValueError(f"tmzedit changed input {name}")
    print("Structural edits and metadata match tmzedit")


def collection(batch, work, inputs, name):
    """Ověří samostatně otisky úplných MZF a všechna seskupení v CSV podle obsahu."""
    report = work / (name + ".csv")
    execute(batch, work, "--collection", name, report.name)
    with report.open(encoding="utf-8", newline="") as stream:
        rows = list(csv.DictReader(stream))
    actual = {row["file"] for row in rows}
    if set(inputs) != actual:
        raise ValueError("Missing or unexpected collection files")
    programs = Counter(r["mzf_sha256"] for r in rows if r["mzf_sha256"])
    bodies = Counter(r["body_sha256"] for r in rows if r["body_sha256"])
    checked = 0
    for row in rows:
        if int(row["mzf_count"]) != programs[row["mzf_sha256"]] or int(row["body_count"]) != bodies[row["body_sha256"]]:
            raise ValueError("Invalid collection counts")
        path = inputs[row["file"]]
        if path.suffix != ".mzf":
            continue
        data = path.read_bytes()
        valid = len(data) >= 128 and int.from_bytes(data[18:20], "little") == len(data) - 128
        if valid:
            checked += 1
            if row["mzf_sha256"] != hashlib.sha256(data).hexdigest():
                raise ValueError("Invalid MZF fingerprint")
            if row["body_sha256"] != (hashlib.sha256(data[128:]).hexdigest() if data[128:] else ""):
                raise ValueError("Invalid body fingerprint")
        elif row["mzf_sha256"] or row["body_sha256"]:
            raise ValueError("Invalid MZF included in duplicate detection")
    print(f"Collection: {len(actual)} files, {len(rows)} entries, {checked} MZF hashes checked, "
          f"{sum(n > 1 for n in programs.values())} duplicate MZF groups, "
          f"{sum(n > 1 for n in bodies.values())} duplicate body groups")
    return rows


def sample_collection(batch, work):
    """Připraví dva stejné programy, rozdílnou hlavičku, krátké tělo a prázdný soubor."""
    root = work / "collection"
    root.mkdir()
    data = reference.samples()["program.mzf"][0]
    files = {}
    for filename, payload in (("1.mzf", data), ("2.mzf", data), ("3.mzf", data[:1] + b"X" + data[2:]),
                              ("4.mzf", data[:-1]), ("empty.tap", b"")):
        files[filename] = root / filename
        files[filename].write_bytes(payload)
    rows = collection(batch, work, files, root.name)
    if [r["mzf_count"] for r in rows] != ["2", "2", "1", "0", "0"] or rows[0]["body_count"] != "3":
        raise ValueError("Wrong grouping of identical programs and bodies")


def basic_listings(revision, inputs):
    """Porovná rozsahy, čísla a počty řádků s nezávislým průchodem po slovech délky."""
    def numbers(raw):
        if len(raw) != 128 + int.from_bytes(raw[18:20], "little"):
            return []
        rows = []
        i = 128
        while raw[i:i+2] != b"\0\0":
            length = int.from_bytes(raw[i:i+2], "little")
            if length < 5 or length > len(raw)-i or raw[i+length-1]:
                return []
            rows.append(str(int.from_bytes(raw[i+2:i+4], "little")))
            i += length
        return rows if i+2 == len(raw) else []

    images = []
    accepted = total = 0
    for _, path, _ in inputs:
        if path.suffix == ".mzf":
            raw = path.read_bytes()
            if raw[:1] == b"\x05" and len(raw) >= 128:
                images.append(raw)
    for start in range(0, len(images), 32):
        group = images[start:start+32]
        data = "".join(raw.hex()+"\n" for raw in group)
        result = subprocess.run([revision, "--basic"], input=data, text=True, capture_output=True,
                                check=True, timeout=30).stdout.splitlines()
        if len(result) != len(group):
            raise ValueError("Missing BASIC listing")
        for raw, listing in zip(group, result):
            rows = numbers(raw)
            text = bytes.fromhex(listing.removeprefix("basic ")).decode("ascii")
            if rows != [line.partition(" ")[0] for line in text.splitlines()]:
                raise ValueError("Wrong BASIC line count or numbering")
            accepted += bool(rows)
            total += len(rows)
    print(f"BASIC: {accepted}/{len(images)} structured programs, {total} lines")


def corpus(root, ops, batch, revision, work):
    """Kopíruje data do izolované složky, po převodu zopakuje kontrolu otisků zdrojů."""
    copies = work / "inputs"
    copies.mkdir()
    inputs = []
    hashes = []
    for path in root.rglob("*"):
        ext = path.suffix.lower()
        if ext not in (".mzf", ".mzt", ".tap") or not path.is_file() or path.is_symlink():
            continue
        data = path.read_bytes()
        dest = copies / f"{len(inputs)}{ext}"
        dest.write_bytes(data)
        digest = hashlib.sha256(data).digest()
        inputs.append((path, dest, digest))
        hashes.append(ext.encode("ascii") + digest)
    if not inputs:
        raise ValueError("No compatible files")
    print(f"Corpus: {len(inputs)} files, SHA-256 {hashlib.sha256(b''.join(sorted(hashes))).hexdigest()}")
    basic_listings(revision, inputs)
    collection(batch, work, {p.name: p for _, p, _ in inputs}, copies.name)
    if any(p.suffix == ".mzf" for _, p, _ in inputs):
        for mode in ("--preview", "--preview-end"):
            print(mode, execute(batch, work, mode, "inputs"))
    for source, dest, digest in inputs:
        if dest.suffix != ".mzf":
            option = "--tap-check" if dest.suffix == ".tap" else "--mzt-check"
            print(execute(ops, work, option, "inputs/" + dest.name))
        if any(hashlib.sha256(p.read_bytes()).digest() != digest for p in (dest, source)):
            raise ValueError(f"Source or working copy changed at {dest.name}")
    print("All corpus inputs unchanged")


def wave_library(root, ops, revision, work):
    """Ověří známou sadu 121 WAV z původního projektu, bez zápisu do referenčních adresářů."""
    def checksum(files):
        h = hashlib.sha256()
        for path in sorted(files, key=lambda p: p.as_posix()):
            name = (path.parent.name + "/" + path.name).encode("ascii")
            h.update(name + b"\0" + hashlib.sha256(path.read_bytes()).digest())
        return h.hexdigest()

    waves = list((root / "wavsrc").glob("*/*.wav"))
    images = list((root / "wavsrc-tmz").glob("*/*.tmz"))
    reference_mzf = (root / "tests/data/emutest.mzf").read_bytes()
    if (checksum(waves) != "936b7903b7a85703751883aecf2ddaa27090f900e224fff406063d6d3b719b08"
            or checksum(images) != "8804268cddbf81da88624e3ad84f89007370045a72e633df1317bbc1d6ace3bf"
            or hashlib.sha256(reference_mzf).hexdigest() != "0b87b97f574873f609d133a104cef474a895daef06906a0be09ab50d74023a5d"):
        raise ValueError("Unexpected wave library revision")
    headers = bodies = warnings = 0
    source = work / "sample.wav"
    for path in waves:
        name = path.stem
        source.write_bytes(path.read_bytes())
        rate, frames, damaged, blocks = execute(ops, work, "--wave-library", source.name).split()
        with wave.open(str(source), "rb") as stream:
            if int(rate) != stream.getframerate() or int(frames) != stream.getnframes():
                raise ValueError(f"{name}: wrong frame range")
        body = bytes.fromhex(blocks)
        expected = (root / "wavsrc-tmz" / path.parent.name / (name + ".tmz")).read_bytes()
        # Vynecháme jen úvodní textové bloky 30h přidané příkazovým nástrojem.
        pos = 10
        while expected[pos] == 0x30:
            pos += 2 + expected[pos+1]
        if body != expected[pos:]:
            raise ValueError(f"{name}: decoded blocks differ from the reference")
        broken = name == "mzftools-direct-48k"
        if int(damaged) != int(broken):
            raise ValueError(f"{name}: unexpected damage report")
        warnings += int(damaged)
        if path.parent.name != "basic":
            if (reference_mzf[128:] in body) == broken:
                raise ValueError(f"{name}: unexpected EMUTEST payload")
            headers += reference_mzf[:128] in body
            bodies += not broken
        elif name == "basic1z016-program":
            # Program má blok 40h s devítibajtovým úvodem, za hlavičkou je délka těla.
            if body[0] != 0x40:
                raise ValueError("Unexpected BASIC block type")
            head = 9
            length = int.from_bytes(body[head+18:head+20], "little")
            size = int.from_bytes(body[head+128:head+130], "little")
            if size != length or head+130+size != len(body):
                raise ValueError("Unexpected BASIC program size")
            image = body[head:head+128] + body[head+130:]
            listing = subprocess.run([revision, "--basic"], input=image.hex()+"\n", text=True,
                                     capture_output=True, check=True, timeout=30).stdout
            rows = bytes.fromhex(listing.removeprefix("basic ")).decode("ascii").splitlines()
            if rows != ["10 REM TAPEMZ", "20 FOR I=1 TO 10", "30 PRINT I,I*I", "40 NEXT I"]:
                raise ValueError("Unexpected BASIC program decoded from WAV")
    if (len(waves), headers, bodies, warnings) != (121, 113, 117, 1):
        raise ValueError("Unexpected wave library coverage")
    print("Wave library: 121 matching recordings, 113 EMUTEST headers, 117 matching bodies, "
          "DIRECT 48 kHz damage detected, BASIC listing OK")


def main():
    """Bez zadání místní sbírky používá výhradně generovaná data."""
    parser = argparse.ArgumentParser(description="Compare CLI and tape operations.")
    parser.add_argument("--cli", type=Path, default=Path("build"))
    parser.add_argument("--gui", type=Path, default=Path("build/desktop"))
    parser.add_argument("--suffix", default="")
    parser.add_argument("--corpus", type=Path)
    parser.add_argument("--wave-library", type=Path)
    args = parser.parse_args()
    ops = args.gui.resolve() / ("test_tape_ops" + args.suffix)
    batch = args.gui.resolve() / ("test_tape_batch" + args.suffix)
    with tempfile.TemporaryDirectory(prefix="tapemz-integration-") as tmp:
        work = Path(tmp)
        compare(args.cli.resolve(), ops, args.suffix, work)
        report_formats(ops, work)
        basic_files(args.cli.resolve(), ops, args.suffix, work)
        sample_collection(batch, work)
        controls(ops, work)
        profiles(args.cli.resolve(), ops, args.suffix, work)
        editor(args.cli.resolve() / ("tmzedit" + args.suffix),
               args.gui.resolve() / ("test_tape_revision" + args.suffix), work)
        if args.wave_library:
            wave_library(args.wave_library, ops, args.gui.resolve() / ("test_tape_revision" + args.suffix), work)
        if args.corpus:
            corpus(args.corpus, ops, batch, args.gui.resolve() / ("test_tape_revision" + args.suffix), work)


if __name__ == "__main__":
    main()

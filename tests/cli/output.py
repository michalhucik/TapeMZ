"""Kontroly převodu se shodnou cestou, obsazeným pracovním souborem a chybou zápisu."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile


def check_output(exe, image):
    """Pracuje pouze se soukromými kopiemi vstupů a předem vytvořenými cíli."""
    with tempfile.TemporaryDirectory(prefix="tapemz-write-") as tmp:
        root = Path(tmp)
        tap = b"\x04\x00\xff\x11\x22\xcc"
        tzx = b"ZXTape!\x1a\x01\x14\x10\xe8\x03" + tap
        for program, binary, flags, expected in (
                ("tmz2tap", tzx, [], tap),
                ("bsd2dat", Path(image).read_bytes(), ["--output"], None)):
            print("Testing protected output of", program, flush=True)
            source = root / (program + ".tzx")
            source.write_bytes(binary)
            target = root / (program + ".out")
            staged = Path(str(target) + ".tapemz-part")
            command = [exe(program), str(source), *flags]

            def convert(dest, success, **kwargs):
                """Ověří výsledek, stav vstupu a nepřítomnost falešného hlášení úspěchu."""
                run = subprocess.run([*command, str(dest)], cwd=root, capture_output=True, timeout=20, **kwargs)
                if (success and run.returncode != 0) or (not success and
                        (run.returncode != 1 or b"Extracted " in run.stdout)):
                    raise RuntimeError(f"{program} returned {run.returncode}: {run.stdout!r} {run.stderr!r}")
                if source.read_bytes() != binary:
                    raise RuntimeError(f"{program} changed the input")

            convert(source, False)
            convert(str(root) + "/./" + source.name, False)
            alias = root / (program + ".alias")
            os.link(source, alias)
            convert(alias, False)
            if not alias.samefile(source):
                raise RuntimeError("Replaced a hard link")
            convert(target, True)
            result = target.read_bytes()
            if not result or (expected is not None and result != expected):
                raise RuntimeError("Invalid output data")
            original = b"previous file" * 1000
            target.write_bytes(original)
            staged.write_bytes(b"busy")
            convert(target, False)
            if target.read_bytes() != original or staged.read_bytes() != b"busy":
                raise RuntimeError("Existing output or pending write modified")
            staged.unlink()
            if sys.platform.startswith("linux"):
                import resource
                import signal

                def limit():
                    """V potomkovi vrátí zápis přes třetí bajt chybu místo ukončení signálem."""
                    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
                    resource.setrlimit(resource.RLIMIT_FSIZE, (3, 3))

                convert(target, False, preexec_fn=limit)
                if target.read_bytes() != original or staged.exists():
                    raise RuntimeError("Failed write changed the previous file")
                link = root / (program + ".sym")
                link.symlink_to(target)
                convert(link, False)
                if not link.is_symlink() or target.read_bytes() != original:
                    raise RuntimeError("Symbolic link or target replaced")
            convert(target, True)
            if target.read_bytes() != result or staged.exists():
                raise RuntimeError("Replacement or cleanup failed")

        parts = root / "parts"
        split = [exe("bsd2dat"), str(image), "--chunks", "--output", str(parts)]
        subprocess.run(split, check=True, capture_output=True, timeout=20)
        chunks = sorted(parts.glob("*.dat"))
        if not chunks or b"".join(path.read_bytes() for path in chunks) != result:
            raise RuntimeError("Unexpected split data")
        block = chunks[0]
        block.write_bytes(original)
        pending = Path(str(block) + ".tapemz-part")
        pending.write_bytes(b"busy")
        failed = subprocess.run(split, capture_output=True, timeout=20)
        if failed.returncode != 1 or block.read_bytes() != original or pending.read_bytes() != b"busy":
            raise RuntimeError("Partial export replaced a busy chunk")


def check_no_links(exe):
    """V Linuxu ověří nový výstup na svazku bez pevných odkazů (FAT, exFAT), které zastoupí předřazená knihovna."""
    if not sys.platform.startswith("linux") or not shutil.which("cc"):
        return
    print("Testing new output on a volume without hard links", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-write-") as tmp:
        root = Path(tmp)
        (root / "nolink.c").write_text("#include <errno.h>\nint link(const char *a, const char *b) "
                                       "{ (void)a; (void)b; errno = EPERM; return -1; }\n")
        subprocess.run(["cc", "-shared", "-fPIC", "-o", "nolink.so", "nolink.c"], cwd=root, check=True, timeout=30)
        (root / "data.tap").write_bytes(b"\x04\x00\xff\x11\x22\xcc")
        env = dict(os.environ, LD_PRELOAD=str(root / "nolink.so"))
        for attempt in ("new", "replaced"):
            run = subprocess.run([exe("tap2tmz"), "data.tap", "image.tzx"], cwd=root, env=env,
                                 capture_output=True, timeout=20)
            data = (root / "image.tzx").read_bytes() if (root / "image.tzx").exists() else b""
            if run.returncode != 0 or not data.startswith(b"ZXTape!") or (root / "image.tzx.tapemz-part").exists():
                raise RuntimeError(f"No hard links, {attempt} output: {run.returncode} {run.stderr!r}")


def check_conversions(exe, mzf):
    """Ověří kolize cest a zachování původního souboru při nedokončeném převodu."""
    print("Testing protected container writes and in-place editing", flush=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-write-") as tmp:
        root = Path(tmp)
        (root / "data.tap").write_bytes(b"\x04\x00\xff\x11\x22\xcc")
        (root / "data.mzf").write_bytes(mzf)
        (root / "data.dat").write_bytes(bytes(range(256)))

        def run(program, *args, fail=False):
            """Spustí převod v izolované složce a očekává řízený návratový kód."""
            proc = subprocess.run([exe(program), *args], cwd=root, capture_output=True, timeout=30)
            if proc.returncode != int(fail):
                raise RuntimeError(f"{program} {args} returned {proc.returncode}: {proc.stderr!r}")

        loader = bytearray(mzf[:218])
        loader[18:22] = b"\x5a\x00\x00\xd4"
        (root / "loader.mzf").write_bytes(loader)
        run("mzf2tmz", "loader.mzf", "loader.tmz")
        run("tmz2wav", "loader.tmz", "loader.wav")
        wave = (root / "loader.wav").read_bytes()
        run("extract_preloader", "loader.wav", "loader.bin")
        body = root / "loader.bin"
        header = root / "loader.bin.hdr"
        if body.read_bytes() != loader[128:] or header.read_bytes() != loader[:128]:
            raise RuntimeError("Preloader extraction changed the header or data")
        run("extract_preloader", "loader.wav", "loader.wav", fail=True)
        body.write_bytes(b"keep")
        pending = root / "loader.bin.hdr.tapemz-part"
        pending.write_bytes(b"busy")
        run("extract_preloader", "loader.wav", "loader.bin", fail=True)
        if (body.read_bytes() != b"keep" or pending.read_bytes() != b"busy"
                or (root / "loader.wav").read_bytes() != wave or (root / "loader.bin.tapemz-part").exists()):
            raise RuntimeError("Failed preloader extraction modified other data")

        run("mzf2tmz", "data.mzf", "record.tmz")
        run("tmz2wav", "record.tmz", "record.wav")
        run("tap2tmz", "data.tap", "image.tzx")
        for program, source, flags, target in (
                ("tmz2wav", "record.tmz", [], "copy.wav"),
                ("tmz2mzf", "record.tmz", ["--overwrite", "--output"], "plain.mzf"),
                ("tmz2mzf", "record.tmz", ["--mzt", "--overwrite", "--output"], "plain.mzt"),
                ("tap2tmz", "data.tap", [], "another.tzx"),
                ("tmzconv", "image.tzx", [], "converted.tmz"),
                ("dat2bsd", "data.dat", [], "data.tmz"),
                ("mzf2tmz", "data.mzf", [], "another.tmz"),
                ("wav2tmz", "record.wav", ["-o"], "copy.mzf"),
                ("wav2tmz", "record.wav", ["--output-format", "tmz", "-o"], "copy.tmz")):
            original = (root / source).read_bytes()
            run(program, source, *flags, target)
            previous = (root / target).read_bytes()
            run(program, source, *flags, source, fail=True)
            staged = root / (target + ".tapemz-part")
            staged.write_bytes(b"busy")
            run(program, source, *flags, target, fail=True)
            if (not previous or (root / target).read_bytes() != previous or staged.read_bytes() != b"busy"
                    or (root / source).read_bytes() != original):
                raise RuntimeError(f"Conversion changed protected data: {program}")
            staged.unlink()

        if (root / "copy.wav").read_bytes() != (root / "record.wav").read_bytes():
            raise RuntimeError("WAV conversion is not repeatable")
        first = (root / "plain.mzf").read_bytes()
        if first != mzf or (root / "plain.mzt").read_bytes() != first:
            raise RuntimeError("A single recording did not survive the round trip")
        (root / "pair.mzt").write_bytes(first * 2)
        run("mzf2tmz", "pair.mzt", "pair.tmz")
        group = root / "group.mzf"
        group.write_bytes(first)
        append = ("pair.tmz", "--append", "--output", group.name)
        run("tmz2mzf", *append)
        if group.read_bytes() != first * 3:
            raise RuntimeError("Append did not retain the prefix and both records")
        run("tmz2mzf", "record.tmz", "--output", group.name, fail=True)
        if group.read_bytes() != first * 3:
            raise RuntimeError("Default extraction replaced an existing file")
        if sys.platform.startswith("linux"):
            import resource
            import signal

            def limit_second_record():
                """Povolí zkopírování cíle a připsání prvního z dvojice záznamů."""
                signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
                cap = len(first) * 4 + 8
                resource.setrlimit(resource.RLIMIT_FSIZE, (cap, cap))

            for program, args, dest in (("tmz2mzf", append, group),
                                         ("tmz2wav", ("record.tmz", "copy.wav"), root / "copy.wav")):
                before = dest.read_bytes()
                run_limited = subprocess.run([exe(program), *args], cwd=root, capture_output=True,
                                             timeout=30, preexec_fn=limit_second_record)
                if (run_limited.returncode != 1 or dest.read_bytes() != before
                        or Path(str(dest) + ".tapemz-part").exists()):
                    raise RuntimeError(f"{program} did not roll back a short write")
        original = (root / "record.tmz").read_bytes()
        args = ("set", "record.tmz", "0", "--speed", "2:1", "-o", "record.tmz")
        staged = root / "record.tmz.tapemz-part"
        staged.write_bytes(b"busy")
        run("tmzedit", *args, fail=True)
        if (root / "record.tmz").read_bytes() != original:
            raise RuntimeError("Failed edit changed the original file")
        staged.unlink()
        run("tmzedit", *args)
        if (root / "record.tmz").read_bytes() == original:
            raise RuntimeError("Intentional edit did not replace the original")

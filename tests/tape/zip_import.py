"""Porovná čtečku ZIP s knihovnou Pythonu a ověří odmítnutí poškozených archivů."""
import argparse
import hashlib
import io
from pathlib import Path
import struct
import subprocess
import tempfile
import zipfile


class Stream(io.BytesIO):
    """Simuluje zápis ZIP bez možnosti návratu k místní hlavičce."""

    def seekable(self):
        return False

    def seek(self, *args):
        raise io.UnsupportedOperation("sequential output")


def make_zip(name="kazeta/Čtení.MZF", method=zipfile.ZIP_DEFLATED, streaming=False):
    """Připraví dva různé soubory včetně dlouhého proudu a jednu nepáskovou položku."""
    target = Stream() if streaming else io.BytesIO()
    with zipfile.ZipFile(target, "w", compression=method) as z:
        z.writestr(name, bytes(range(256)) * 769)
        z.writestr("a.txt", b"notes")
        z.writestr("b.tap", bytes.fromhex("03 00 ff 01 fe"))
        z.comment = b"Archive comment"
    return target.getvalue()


def main():
    """Ověří obsah všech položek v pořadí adresáře a nezměněný archiv."""
    parser = argparse.ArgumentParser(description="Check ZIP import against the Python reference reader.")
    parser.add_argument("executable", type=Path)
    parser.add_argument("--local", nargs="+", type=Path, default=[], metavar="ZIP")
    args = parser.parse_args()
    exe = args.executable.resolve()
    with tempfile.TemporaryDirectory(prefix="tapemz-zip-") as folder:
        path = Path(folder) / "sample.zip"

        def check(data, valid=True):
            path.write_bytes(data)
            result = subprocess.run([exe, "--zip", path], capture_output=True, timeout=20)
            if result.returncode != (0 if valid else 2) or path.read_bytes() != data:
                raise ValueError(f"ZIP check failed: expected valid={valid}, got {result}")
            if not valid:
                return
            with zipfile.ZipFile(io.BytesIO(data)) as z:
                expected = []
                for item in z.infolist():
                    if item.file_size and item.filename.lower().endswith((
                            ".mzf", ".m12", ".mzt", ".tmz", ".tzx", ".tap", ".wav", ".aiff", ".aif", ".aifc",
                            ".au", ".flac", ".mp3", ".ogg", ".oga", ".opus", ".caf", ".w64", ".rf64")):
                        payload = z.read(item)
                        expected.append(f"{len(payload)} {hashlib.sha256(payload).hexdigest()}")
                if not expected or result.stdout.decode("ascii").splitlines() != expected:
                    raise ValueError("ZIP data differs from the reference reader")

        for method in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
            for streaming in (False, True):
                check(make_zip(method=method, streaming=streaming))
        for name in ("/a.mzf", "../a.mzf", "a/../b.mzf", "C:/bad.mzf",
                     "a//b.mzf", "a/" * 16 + "b.mzf", "a\nb.mzf"):
            check(make_zip(name), False)
        # ZipInfo na Windows převádí zpětná lomítka. Přepiš obě jména až po zabalení.
        check(make_zip("sub/a.mzf").replace(b"sub/a.mzf", b"sub\\a.mzf"), False)
        stream = make_zip(streaming=True)
        descriptor = stream.index(b"PK\x07\x08")
        for offset in (0, 4, 8, 12):
            broken = bytearray(stream)
            broken[descriptor + offset] ^= 1
            check(broken, False)
        check(make_zip("a.tap").replace(b"a.tap", b"b.tap"), False)
        excess = io.BytesIO()
        with zipfile.ZipFile(excess, "w") as archive:
            for index in range(4097):
                archive.writestr(f"{index}.tap", b"x")
        check(excess.getvalue(), False)
        data = make_zip()
        cd = data.index(b"PK\x01\x02")
        end = data.index(b"PK\x05\x06")
        link = bytearray(data)
        struct.pack_into("<I", link, cd + 38, 0o120777 << 16)
        check(link, False)
        for size in (0, 3, 21, 22, cd - 1, cd + 1, end + 19, len(data) - 1):
            check(data[:size], False)
        for offset in (0, 6, 8, 14, 18, 22, 26, 30, cd + 8, cd + 10, cd + 16,
                       cd + 20, cd + 24, cd + 42, end + 4, end + 12, end + 16):
            broken = bytearray(data)
            broken[offset] ^= 1
            check(broken, False)
        for length in (1, 196863, 196865, 134217729, 0xffffffff):
            broken = bytearray(data)
            for offset in (22, cd + 24):
                struct.pack_into("<I", broken, offset, length)
            check(broken, False)
        for method in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
            broken = bytearray(make_zip(method=method))
            broken[30 + struct.unpack_from("<H", broken, 26)[0] + 8] ^= 1
            check(broken, False)
        for source in args.local:
            check(source.read_bytes())
            print("Verified:", source.name)
    print("ZIP contents, checksums, bounds and invalid paths verified")


if __name__ == "__main__":
    main()

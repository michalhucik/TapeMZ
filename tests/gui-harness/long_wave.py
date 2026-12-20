"""Ověří výběr poslední sekundy dlouhého WAV bez uložení dvou GB vzorků na Linuxu a ve Windows."""

from pathlib import Path
import struct
import sys
import tempfile

from measure_process import measure


def sparse(wav):
    """Ve Windows vyžádá řídký soubor ještě před zápisem, v Linuxu stačí posun."""
    if sys.platform != "win32":
        return
    import ctypes
    import msvcrt
    control = ctypes.WinDLL("kernel32", use_last_error=True).DeviceIoControl
    control.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_void_p, ctypes.c_uint32,
                        ctypes.c_void_p, ctypes.c_uint32, ctypes.POINTER(ctypes.c_uint32), ctypes.c_void_p]
    control.restype = ctypes.c_int
    returned = ctypes.c_uint32()
    # FSCTL_SET_SPARSE platí výhradně pro právě vytvořený dočasný WAV.
    if not control(msvcrt.get_osfhandle(wav.fileno()), 0x900C4, None, 0, None, 0, ctypes.byref(returned), None):
        raise ctypes.WinError(ctypes.get_last_error())


def main():
    """Vytvoří dočasný řídký soubor s kontrolními vzorky a spustí zadaný test."""
    rate = 96000
    size = 90 * 60 * rate * 4
    with tempfile.TemporaryDirectory() as work:
        path = Path(work) / "Kazeta 90.wav"
        with path.open("xb") as wav:
            sparse(wav)
            wav.write(struct.pack("<4sI8sIHHIIHH4sI", b"RIFF", size + 36, b"WAVEfmt ",
                                  16, 1, 2, rate, rate * 4, 4, 16, b"data", size))
            wav.seek(44 + size - rate * 4)
            wav.write(struct.pack("<I", 0x1234ABCD))
            wav.seek(44 + size - 4)
            wav.write(struct.pack("<I", 0x76543210))
        out = measure("Range reader", [sys.argv[1], "--long-wave", path])
        if b"Cancel" not in out or b"518400000 frames" not in out:
            raise RuntimeError("Missing range benchmark results")
        if len(sys.argv) > 2:
            out = measure("Range dialog", [sys.argv[2], "--smoke", path], TAPEMZ_BENCHMARK="1")
            if b"Range dialog: 518400000 frames" not in out:
                raise RuntimeError("The range dialog was not measured")


if __name__ == "__main__":
    main()

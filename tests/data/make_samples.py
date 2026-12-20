"""Vyrobí vzorky MZF a MZT pro testy GUI, s --check jen porovná soubory v této složce. Původ popisuje README.md."""
from pathlib import Path
import struct
import sys

HERE = Path(__file__).resolve().parent


def entry(kind, name, size, load=0, start=0, comment=b""):
    """Hlavička MZF o 128 bajtech. Jméno ukončí CR, zbytek pole i komentáře jsou nuly."""
    return (bytes([kind]) + (name + b"\r").ljust(17, b"\0") +
            struct.pack("<HHH", size, load, start) + comment.ljust(104, b"\0"))


def body(size, seed):
    """Opakovatelná směs bajtů. Začíná skokem na sebe, program po spuštění jen stojí."""
    data = bytearray(b"\x18\xfe")
    while len(data) < size:
        seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF
        data.append(seed >> 16 & 0xFF)
    return bytes(data)


def samples():
    """Vrátí slovník jméno souboru -> obsah."""
    ramp = b"\x18\xfe" + bytes(i & 0xFF for i in range(1022))
    # Stavba pásky s dvojnásobnou rychlostí: zavaděč, CMTSPEED a dvě části typu 11h s malými písmeny Sharp.
    # CMTSPEED: bajt 20h = 1, od 30h délky pulzů v mikrosekundách (dlouhý L, H, krátký L, H).
    fast = bytes(8) + b"\x01" + bytes(15) + struct.pack("<4H", 235, 247, 120, 139)
    speed = b"".join((
        entry(0x01, b"SAMPLE TAPE+", 898, 0x1200, 0x1200), body(898, 1),
        entry(0x00, b"CMTSPEED", 0, comment=fast),
        entry(0x11, b"PART.\xa4\x9f\x9d$", 8000), body(8000, 2),
        entry(0x11, b"PART.\x9e\x9d\xb7\x97     \x0b", 46142), body(46142, 3)))
    return {"emutest.mzf": entry(0x01, b"EMUTEST", 1024, 0x1200, 0x1200) + ramp, "speed_2x.mzt": speed}


def main():
    """Zapíše vzorky, nebo při --check skončí chybou u prvního rozdílu."""
    if sys.argv[1:] not in ([], ["--check"]):
        sys.exit("Usage: make_samples.py [--check]")
    for name, data in samples().items():
        path = HERE / name
        if sys.argv[1:]:
            if not path.is_file() or path.read_bytes() != data:
                sys.exit(f"Sample differs from its generator: {name}")
        else:
            path.write_bytes(data)
    print("Test samples match their generator" if sys.argv[1:] else "Test samples written")


if __name__ == "__main__":
    main()

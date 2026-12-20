"""Syntetické pásky pro scénáře. Nic se nečte z repozitáře, každý scénář má vlastní kopii."""
import hashlib
import os
import struct
import wave


def mzf(name, size=300, seed=1, ftype=1, load=0x1200, start=0x1200):
    """Bajty jednoho MZF: hlavička 128 B a tělo s předvídatelným obsahem."""
    raw = name.encode("ascii")[:16] + b"\r"
    body = bytes((i * 7 + seed) & 0xFF for i in range(size))
    return bytes([ftype]) + raw.ljust(17, b"\r") + struct.pack("<HHH", size, load, start) + bytes(104) + body


def write(path, *programs):
    """Zapíše MZF (jeden program) nebo MZT (víc programů) a vrátí absolutní cestu."""
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "wb") as f:
        f.write(b"".join(programs))
    return os.path.abspath(path)


def tmz(path, *programs):
    """Zapíše TMZ s bloky 40h (stroj 0, pauza 1000 ms) z bajtů funkce mzf() a vrátí absolutní cestu."""
    data = b"TapeMZ!\x1a\x01\x01"
    for p in programs:
        size = len(p) - 128
        block = struct.pack("<BBH", 0, 0, 1000) + p[:128] + struct.pack("<H", size) + p[128:]
        data += b"\x40" + struct.pack("<I", len(block)) + block
    return write(path, data)


def recording(path, seconds=1, rate=8000):
    """Zapíše mono PCM16 s obdélníkem 1 kHz a vrátí absolutní cestu."""
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with wave.open(path, "wb") as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(rate)
        f.writeframes(b"".join(struct.pack("<h", 12000 if i // (rate // 2000) % 2 else -12000) for i in range(seconds * rate)))
    return os.path.abspath(path)


def names(path):
    """Jména programů v souboru MZF nebo MZT (nezávislé na kódu TapeMZ)."""
    out, pos = [], 0
    with open(path, "rb") as f:
        data = f.read()
    while pos + 128 <= len(data):
        out.append(data[pos + 1:pos + 18].split(b"\r")[0].decode("ascii", "replace"))
        pos += 128 + struct.unpack_from("<H", data, pos + 18)[0]
    return out


def digest(path):
    """Otisk souboru."""
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()

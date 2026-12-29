"""Kontroluje vykreslené hlavní tlačítko a prostor pro posuvník v patičkách nápovědy."""
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile


def measure(bitmap, panel, size, scale):
    """Ověří skutečný obdélník jantarové výplně včetně pravého okraje a spodní rezervy."""
    start = struct.unpack_from("<I", bitmap, 10)[0]
    width, height, planes, depth = struct.unpack_from("<iiHH", bitmap, 18)
    if bitmap[:2] != b"BM" or (width, height) != size or (planes, depth) != (1, 32):
        raise ValueError(f"Unexpected SDL screenshot: {width} x {height}, {depth} bpp")
    # BMP ukládá řádky odspodu v pořadí BGRA. Zapnuté pozadí za dialogem je ztlumené.
    fill = re.compile(re.escape(bytes([12, 82, 148, 255])))
    points = [divmod((p.start() - start) // 4, width)
              for p in fill.finditer(bitmap, start, start + width * height)]
    if not points:
        raise ValueError("Primary button not visible")
    left, right = min(x for y, x in points), max(x for y, x in points)
    bottom, top = min(y for y, x in points), max(y for y, x in points)
    unit = scale / 100
    horizontal, vertical, columns, rows = (.93, .92, 36, 38) if panel == "ABOUT" else (.89, .88, 52, 35)
    target = (width + min(width * horizontal, columns * 16 * unit)) / 2 - 16 * unit
    margin = (height - min(height * vertical, rows * 16 * unit)) / 2
    # Druhý svislý posuvník kolem celého dialogu posunul tlačítko zhruba o 12 bodů vlevo.
    if (abs(right - target) > 5 * unit or not 13 * unit <= bottom - margin <= 28 * unit
            or not 22 * unit <= top - bottom <= 29 * unit or right - left < 80 * unit):
        raise ValueError(f"Unexpected button geometry: {left}..{right}, {bottom}..{top} from bottom, "
                         f"expected right edge {target:g} and margin {margin:g}")


def run(exe):
    """Spustí obě okna pro každý katalog v běžné i nejmenší velikosti a všech měřítkách."""
    exe = Path(exe).resolve(strict=True)
    tape = Path(__file__).resolve().parents[2] / "tests/data/speed_2x.mzt"
    env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
    env["SDL_AUDIO_DRIVER"] = "dummy"
    count = 0
    with tempfile.TemporaryDirectory(prefix="tapemz-footer-") as tmp:
        path = Path(tmp) / "dialog.bmp"
        env.update(TAPEMZ_SCREENSHOT=str(path), TAPEMZ_CONFIG_DIR=tmp, TAPEMZ_FRAME="3")
        for lang in "en cs de es fr it ja nl pl sk uk".split():
            for scale in (100, 125, 150, 200):
                for size in ((800, 560), (1280, 800)):
                    for panel in ("ABOUT", "HELP"):
                        options = dict(env, TAPEMZ_LANG=lang, TAPEMZ_SCALE=str(scale))
                        options["TAPEMZ_" + panel] = "1"
                        if size[0] == 800:
                            options["TAPEMZ_COMPACT"] = "1"
                        print(f"Testing {panel} footer ({lang}, {scale}%, {size})", flush=True)
                        path.unlink(missing_ok=True)
                        result = subprocess.run([exe, "--smoke", tape], env=options, timeout=30,
                                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
                        if result.returncode:
                            raise RuntimeError(f"Dialog failed: {result.stdout!r}")
                        measure(path.read_bytes(), panel, size, scale)
                        count += 1
    print(f"Dialog footers passed in {count} cases")


if __name__ == "__main__":
    run(sys.argv[1])

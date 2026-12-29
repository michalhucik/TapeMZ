"""Ověří skutečnou volbu ovladače SDL na Windows, X11 a Waylandu bez viditelného okna."""
import os
import re
from pathlib import Path
import subprocess
import sys
import tempfile


def video_cases(exe, dual=False):
    """Projde explicitní volbu, prostředí, automatiku a chybové případy s vlastním profilem."""
    exe = Path(exe).resolve(strict=True)
    tape = Path(__file__).resolve().parents[2] / "tests/data/emutest.mzf"
    original = tape.read_bytes()
    base = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")
            and k not in ("SDL_VIDEO_DRIVER", "SDL_VIDEODRIVER")}
    base["SDL_AUDIO_DRIVER"] = "dummy"
    driver = "windows" if os.name == "nt" else os.environ.get("SDL_VIDEO_DRIVER")
    if dual:
        if not base.get("DISPLAY") or not base.get("WAYLAND_DISPLAY"):
            raise RuntimeError("Both DISPLAY and WAYLAND_DISPLAY must be available")
        driver = "x11"
    with tempfile.TemporaryDirectory(prefix="tapemz-video-") as tmp:
        base["TAPEMZ_CONFIG_DIR"] = tmp

        def check(name, expected, *args, **changes):
            """Spuštěná aplikace ověří výsledek po SDL_Init a zpracuje pásku."""
            env = dict(base, **changes)
            if expected:
                env["TAPEMZ_EXPECT_VIDEO"] = expected
            print(f"Testing SDL video: {name}", flush=True)
            result = subprocess.run([exe, "--smoke", *args, tape], env=env, timeout=30, cwd=tmp,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            if (expected and result.returncode) or (not expected and result.returncode != 1):
                raise RuntimeError(f"{name}: status {result.returncode} {result.stdout!r}")

            if changes.get("TAPEMZ_ABOUT"):
                values = {}
                for key in (b"GL_VENDOR", b"GL_RENDERER", b"GL_VERSION", b"SDL_Window", b"SDL_GetWindowDisplayScale"):
                    field = next((line.split(b": ", 1)[1] for line in result.stdout.splitlines()
                                  if line.startswith(key + b": ")), b"")
                    if not field or field == b"?":
                        raise RuntimeError(f"Missing graphics information: {key!r}")
                    values[key] = field
                # Desetinný oddělovač odpovídá aktuálnímu národnímu prostředí.
                scale = float(values[b"SDL_GetWindowDisplayScale"].replace(b",", b"."))
                size = values[b"SDL_Window"]
                if not 0 < scale < float("inf") or not re.fullmatch(
                        rb"[1-9]\d* x [1-9]\d* \([1-9]\d* x [1-9]\d* px\)", size):
                    raise RuntimeError("Invalid graphics dimensions or scale")
                if os.fsencode(tmp) in result.stdout or tape.name.encode() in result.stdout:
                    raise RuntimeError("Graphics diagnostics disclosed a profile or tape name")
                renderer = values[b"GL_RENDERER"].decode("utf-8", errors="replace")
                print(f"Graphics ({expected}): {renderer}, {size.decode('ascii')}, scale {scale:g}", flush=True)

        invalid = "tapemz-unavailable"
        check("unavailable driver", None, "--video-driver", invalid)
        check("honor environment", None, "--video-driver", "auto", SDL_VIDEO_DRIVER=invalid)
        # Chybějící hodnota se hodnotí před inicializací grafiky i na serveru bez obrazovky.
        missing = subprocess.run([exe, "--smoke", "--video-driver"], cwd=tmp, env=base, timeout=15,
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if missing.returncode != 1 or b"--video-driver" not in missing.stdout:
            raise RuntimeError("Missing video driver was not diagnosed")
        if driver in ("windows", "x11", "wayland"):
            check("command line before environment", driver, "--video-driver", driver, SDL_VIDEO_DRIVER=invalid)
            check("SDL driver list", driver, "--video-driver", invalid + "," + driver)
            check("auto with current driver", driver, "--video-driver", "auto", SDL_VIDEO_DRIVER=driver, TAPEMZ_ABOUT="1")
        if dual:
            check("automatic XWayland preference", "x11", TAPEMZ_ABOUT="1")
            other = Path(__file__).resolve().parents[2] / "tests/data/speed_2x.mzt"
            check("native viewports with automatic driver", "x11", other, TAPEMZ_WINDOWS="1")
            check("Wayland from environment", "wayland", SDL_VIDEO_DRIVER="wayland", TAPEMZ_ABOUT="1")
            check("legacy environment", "wayland", SDL_VIDEODRIVER="wayland")
            check("new variable before legacy", "x11", SDL_VIDEO_DRIVER="x11", SDL_VIDEODRIVER="wayland")
            check("explicit Wayland", "wayland", "--video-driver", "wayland", SDL_VIDEO_DRIVER="x11")
            check("unavailable X11 fallback", "wayland", DISPLAY=":not-a-display")
            check("no X11 display", "wayland", DISPLAY="")
        if tape.read_bytes() != original:
            raise RuntimeError("Video tests modified the source tape")


if __name__ == "__main__":
    if len(sys.argv) not in (2, 3) or sys.argv[2:] not in ([], ["--dual"]):
        sys.exit("Usage: video.py EXECUTABLE [--dual]")
    video_cases(sys.argv[1], bool(sys.argv[2:]))

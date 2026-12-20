"""Zkouška skutečného předání příkazové řádky na soukromé ploše Windows nebo Xvfb."""
from contextlib import contextmanager
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

if os.name == "nt":
    import windows_desktop as win
else:
    import keyboard_x11 as x11


@contextmanager
def private_display():
    """Ve Windows vytvoří neaktivní plochu, na Linuxu používá displej spuštěný přes xvfb-run."""
    if os.name != "nt":
        yield None
        return
    label = "TapeMZ-" + win.uuid.uuid4().hex
    handle = win.checked(win.create_desktop(label, None, None, 0, 0x0043, None))
    try:
        yield (label, handle)
    finally:
        win.close_desktop(handle)


@contextmanager
def launch(display, exe, cwd, profile, *args):
    """Spustí proces s vlastním profilem a poskytne funkce pro čtení titulků a čekání na konec."""
    env = {k:v for k,v in os.environ.items() if not k.startswith(("SDL_", "TAPEMZ_"))}
    env.update(TAPEMZ_CONFIG_DIR=str(profile), SDL_AUDIO_DRIVER="dummy")
    if os.name != "nt":
        env.update(SDL_VIDEO_DRIVER="x11", LIBGL_ALWAYS_SOFTWARE="1", HOME=str(cwd))
        with subprocess.Popen([exe, *args], env=env, cwd=cwd) as app:
            def titles():
                """Vybere jen okna právě spuštěného procesu."""
                result = {}
                for window, owner in x11.tape_windows():
                    if owner == app.pid:
                        prop = subprocess.run(["xprop", "-id", hex(window), "_NET_WM_NAME"],
                                              text=True, capture_output=True)
                        if not prop.returncode:
                            result[window] = prop.stdout.strip()
                return result
            try:
                yield titles, lambda: app.wait(timeout=14)
            finally:
                if app.poll() is None:
                    app.kill()
                    app.wait(timeout=5)
        return
    label, handle = display
    startup = win.Startup(cb=win.c.sizeof(win.Startup), desktop=label)
    block = win.c.create_unicode_buffer("".join(f"{k}={env[k]}\0" for k in sorted(env, key=str.upper)))
    cmd = win.c.create_unicode_buffer(subprocess.list2cmdline([str(exe), *args]))
    app = win.Process()
    win.checked(win.create(str(exe), cmd, None, None, False, 0x400, block, str(cwd),
                           win.c.byref(startup), win.c.byref(app)))
    win.close(app.thread)

    def finish():
        """Vrátí kód potomka po předání, časový limit odhalí omylem otevřené další GUI."""
        if win.wait(app.handle, 14000):
            raise RuntimeError("The second process did not exit")
        code = win.w.DWORD()
        win.checked(win.exit_code(app.handle, win.c.byref(code)))
        return code.value

    try:
        yield lambda: win.windows(handle, app.pid), finish
    finally:
        if win.wait(app.handle, 0) == 258:
            win.terminate(app.handle, 1)
            win.wait(app.handle, 5000)
        win.close(app.handle)


def expect(read, count, *files):
    """Počká na počet oken a názvy všech vyžádaných souborů."""
    until = time.monotonic() + 14
    while True:
        rows = read()
        if len(rows) == count and all(any(name in title for title in rows.values()) for name in files):
            return rows
        if time.monotonic() >= until:
            raise RuntimeError(f"Expected {count} windows for {files!a}, got {rows!a}")
        time.sleep(.08)


def exercise(exe):
    """Ověří správný proces, relativní cesty, prázdné okno, duplicitu, oddělení profilů a převzetí po pádu."""
    with tempfile.TemporaryDirectory(prefix="tape-") as tmp, private_display() as display:
        base = Path(tmp).resolve()
        source, profile, other = (base / name for name in ("Pásky #1", "Profil A", "Profil B"))
        source.mkdir()
        profile = profile / "Nový"
        data = (Path(__file__).resolve().parents[2] / "tests/data/emutest.mzf").read_bytes()
        first, second, third, fourth = ("První.mzf", "Druhý TEST.mzf", "--Třetí.mzf", "Last.mzf")
        for name in (first, second, third, fourth):
            (source / name).write_bytes(data)

        def send(*args):
            """Použije odlišnou pracovní složku, aby odesílatel musel převést relativní cesty."""
            with launch(display, exe, source, profile, *args) as (_, finish):
                if finish() != 0:
                    raise RuntimeError("The sender failed")

        with launch(display, exe, base, profile, str(source / first)) as (read, _):
            initial = expect(read, 1, first)
            if not profile.is_dir():
                raise RuntimeError("The initial launch did not create its configuration directory")
            send()
            empty = expect(read, 2, first)
            send()
            send(second)
            filled = expect(read, 2, first, second)
            if set(empty) != set(filled) or not set(initial).issubset(filled):
                raise RuntimeError("The empty window was not reused")
            send("--", third, fourth, first)
            all_files = expect(read, 4, first, second, third, fourth)
            send(first)
            with launch(display, exe, source, profile, "--new-process", second) as (separate, _):
                expect(separate, 1, second)
                with launch(display, exe, source, other, fourth) as (peer, _):
                    expect(peer, 1, fourth)
                    if read() != all_files:
                        raise RuntimeError("A duplicate or another profile changed the original windows")
        # Vlastníka jsme ukončili bez úklidu. Systém musí uvolnit zámek a nový proces převzít spojení.
        with launch(display, exe, base, profile) as (read, _):
            expect(read, 1)
            send(first)
            expect(read, 1, first)
        if os.name != "nt":
            # Vlastní soubor uživatele ve složce profilu se při pokusu o převzetí nesmí smazat.
            occupied = base / "Occupied"
            occupied.mkdir()
            marker = occupied / "tapemz.sock"
            marker.write_bytes(data)
            with launch(display, exe, base, occupied, str(source / first)) as (read, _):
                expect(read, 1, first)
                if marker.read_bytes() != data:
                    raise RuntimeError("A regular file at the socket path was changed")
        if any((source / name).read_bytes() != data for name in (first, second, third, fourth)):
            raise RuntimeError("A source tape was modified")
    print("Launch: new profile, forwarding, Unicode, --, empty window, duplicates, separate profiles and crash recovery passed")


if __name__ == "__main__":
    if os.name == "nt" or sys.argv[2:] == ["--xvfb"]:
        exercise(Path(sys.argv[1]).resolve(strict=True))
    else:
        subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1440x900x24 -noreset -nolisten tcp",
                        sys.executable, "-B", __file__, sys.argv[1], "--xvfb"], check=True, timeout=160)

"""Ověření vstupů XKB a myši přes vlastní Xvfb a běžné sestavení aplikace."""

import ctypes as c
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time


def wait_for(app, check, message):
    """Čeká na výsledek od právě spuštěné aplikace, nejvýše osm sekund."""
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        if app.poll() is not None:
            raise RuntimeError(f"Application exited with status {app.returncode}")
        value = check()
        if value:
            return value
        time.sleep(0.05)
    raise RuntimeError(message)


def window_tree():
    """Vrátí výpis stromu oken displeje.

    Okno, které zanikne během průchodu stromem, ukončí xwininfo chybou BadWindow. Dotaz se proto
    při chybě zopakuje, nejvýše pětkrát po 0,1 s. Trvalá chyba skončí výjimkou CalledProcessError.
    """
    for attempt in range(5):
        tree = subprocess.run(["xwininfo", "-root", "-tree"], text=True, capture_output=True)
        if not tree.returncode:
            return tree.stdout
        time.sleep(0.1)
    raise subprocess.CalledProcessError(tree.returncode, tree.args, tree.stdout, tree.stderr)


def tape_windows():
    """Vrátí dvojice ID oken a procesů TapeMZ! na soukromém displeji zkoušky."""
    tree = window_tree()
    for window in re.findall(r'\b(0x[0-9a-f]+) "TapeMZ!', tree):
        prop = subprocess.run(["xprop", "-id", window, "_NET_WM_PID"], text=True, capture_output=True)
        match = re.search(r" = (\d+)$", prop.stdout.strip())
        if not prop.returncode and match:
            yield int(window, 16), int(match.group(1))


def own_window(pid, exclude=0):
    """Najde okno podle PID vlastního procesu s možností vyloučit hlavní okno."""
    return next((w for w, owner in tape_windows() if owner == pid and w != exclude), 0)


def duplicate_window(pid):
    """Najde nové okno stejného programu v jiném procesu pouze na vlastním Xvfb."""
    for window, owner in tape_windows():
        if owner == pid:
            continue
        try:
            if Path(f"/proc/{owner}/exe").samefile(f"/proc/{pid}/exe"):
                return window, owner
        except FileNotFoundError:
            continue
    return None


def drag_viewport(app, x, test, display, secondary):
    """Táhne záhlaví vlastního okna, pustí tlačítko a ověří zastavení okna na Xvfb."""
    test.XTestFakeMotionEvent.argtypes = [c.c_void_p, c.c_int, c.c_int, c.c_int, c.c_ulong]
    test.XTestFakeButtonEvent.argtypes = [c.c_void_p, c.c_uint, c.c_int, c.c_ulong]

    def position():
        """Získá skutečné souřadnice okna nezávisle na hlášení ImGui."""
        info = subprocess.check_output(["xwininfo", "-id", hex(secondary)], text=True,
                                       env=dict(os.environ, LC_ALL="C"))
        return tuple(int(re.search(r"Absolute upper-left " + axis + r":\s*(-?\d+)", info)[1])
                     for axis in ("X", "Y"))

    def move(px, py):
        if not test.XTestFakeMotionEvent(display, 0, px, py, 0):
            raise RuntimeError("Cannot move the pointer")
        x.XSync(display, 0)
        time.sleep(0.1)

    start = position()
    left, top = start
    move(left + 180, top + 10)
    if not test.XTestFakeButtonEvent(display, 1, 1, 0):
        raise RuntimeError("Cannot press the mouse button")
    x.XSync(display, 0)
    try:
        time.sleep(0.2)
        for step in (1, 3, 5, 8):
            move(left + 180 + step * 16, top + 10 + step * 7)
    finally:
        test.XTestFakeButtonEvent(display, 1, 0, 0)
        x.XSync(display, 0)
    expected = (left + 128, top + 56)
    try:
        wait_for(app, lambda: position() == expected, "No viewport movement")
    except RuntimeError as err:
        raise RuntimeError(f"Expected window at {expected}, got {position()}, start {start}") from err
    time.sleep(0.2)
    move(8, 8)
    time.sleep(0.2)
    if position() != expected:
        raise RuntimeError("Viewport followed the pointer after mouse release")


def exercise(app):
    """Pošle fyzické kódy české klávesnice přepínači dokumentů i prohlížeči a ověří titulky."""
    window = wait_for(app, lambda: own_window(app.pid), "No window with the test process ID")
    x = c.CDLL("libX11.so.6")
    test = c.CDLL("libXtst.so.6")
    x.XOpenDisplay.argtypes = [c.c_char_p]
    x.XOpenDisplay.restype = c.c_void_p
    x.XSetInputFocus.argtypes = [c.c_void_p, c.c_ulong, c.c_int, c.c_ulong]
    x.XSync.argtypes = [c.c_void_p, c.c_int]
    x.XCloseDisplay.argtypes = [c.c_void_p]
    test.XTestFakeKeyEvent.argtypes = [c.c_void_p, c.c_uint, c.c_int, c.c_ulong]
    display = x.XOpenDisplay(None)
    if not display:
        raise RuntimeError("Cannot connect to the test display")

    def chord(*keys):
        """Stiskne klávesy ve zvoleném pořadí a uvolní je v opačném."""
        for down, sequence in ((1, keys), (0, reversed(keys))):
            for key in sequence:
                if not test.XTestFakeKeyEvent(display, key, down, 0):
                    raise RuntimeError(f"Cannot send key {key}")
                x.XSync(display, 0)
                time.sleep(0.045)
        time.sleep(0.16)

    def title(name):
        """Počká na změnu jména v titulku hlavního okna mimo interní stav GUI."""
        def read():
            return subprocess.check_output(["xprop", "-id", hex(window), "_NET_WM_NAME"], text=True)
        try:
            wait_for(app, lambda: name in read(), "Unexpected title")
        except RuntimeError as err:
            raise RuntimeError(f"Expected {name}, got {read().strip()}") from err

    try:
        title("start.mzf")
        x.XSetInputFocus(display, window, 2, 0)
        x.XSync(display, 0)
        time.sleep(0.2)
        chord(37, 57)  # Ctrl+N
        secondary = wait_for(app, lambda: own_window(app.pid, window), "No secondary viewport")
        x.XSetInputFocus(display, secondary, 2, 0)
        x.XSync(display, 0)
        time.sleep(0.2)
        drag_viewport(app, x, test, display, secondary)
        # Z vedlejšího okna vybereme soubor v hlavním. Přesný název
        # start odlišíme i od náhodného písmene s v dočasné cestě.
        for keys, name in ((((12,),), "š.mzf"), (((108, 39),), "đ.mzf"),
                           (((39,), (28,), (38,), (27,), (28,)), "start.mzf")):
            chord(37, 33)  # Ctrl+P
            for key in keys:
                chord(*key)
            chord(36)  # Enter
            title(name)
            x.XSetInputFocus(display, window, 2, 0)
            x.XSync(display, 0)
            time.sleep(0.12)
        # Ctrl+Shift+N z vedlejšího okna spouští samostatnou instanci.
        x.XSetInputFocus(display, secondary, 2, 0)
        x.XSync(display, 0)
        time.sleep(0.2)
        chord(37, 50, 57)
        child, pid = wait_for(app, lambda: duplicate_window(app.pid), "No duplicate process")
        if child in (window, secondary) or pid == app.pid:
            raise RuntimeError("Duplicate Process created another viewport")
        x.XSetInputFocus(display, child, 2, 0)
        x.XSync(display, 0)
        time.sleep(0.3)
        chord(37, 24)
        wait_for(app, lambda: not own_window(pid), "Duplicate window remained open")
        if set(w for w, owner in tape_windows() if owner == app.pid) != {window, secondary}:
            raise RuntimeError("Closing the duplicate affected the original windows")
        x.XSetInputFocus(display, secondary, 2, 0)
        x.XSync(display, 0)
        time.sleep(0.2)
        chord(37, 25)  # Ctrl+W
        wait_for(app, lambda: not own_window(app.pid, window), "Secondary viewport remained open")
        title("start.mzf")
        x.XSetInputFocus(display, window, 2, 0)
        x.XSync(display, 0)
        time.sleep(0.2)
        # Do prohlížeče v hlavním okně zadáme název podle českého rozložení.
        chord(37, 32)  # Ctrl+O
        chord(37, 46)  # Ctrl+L
        chord(37, 38)  # Ctrl+A
        for key in (12, 41, 60, 58, 29, 41):  # šf.mzf
            chord(key)
        chord(36)
        title("šf.mzf")
        x.XGetInputFocus.argtypes = [c.c_void_p, c.POINTER(c.c_ulong), c.POINTER(c.c_int)]
        actual, revert = c.c_ulong(), c.c_int()
        x.XGetInputFocus(display, c.byref(actual), c.byref(revert))
        if actual.value != window:
            raise RuntimeError(f"Focus after file browser: {actual.value:#x}, expected {window:#x}")
        chord(37, 24)  # Ctrl+Q
        if app.wait(timeout=6):
            raise RuntimeError("Application did not close normally")
    finally:
        x.XCloseDisplay(display)


def isolated(binary, lost=False):
    """V prostředí xvfb-run nastaví české rozložení a otevře tři kopie MZF při startu a čtvrtou z dialogu."""
    subprocess.run(["setxkbmap", "-layout", "cz", "-variant", "basic"], check=True)
    with tempfile.TemporaryDirectory(prefix="tapemz-key-") as tmp:
        data = Path("tests/data/emutest.mzf").read_bytes()
        files = [Path(tmp) / name for name in ("š.mzf", "đ.mzf", "start.mzf")]
        for path in files:
            path.write_bytes(data)
        extra = Path(tmp) / "šf.mzf"
        extra.write_bytes(data)
        profile = Path(tmp) / "desktop.conf"
        profile.write_text(f"width=980\nheight=650\nlanguage=cs\nplaces_width=245\nopen_folder={tmp}\n", encoding="utf-8")
        env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
        # IBus uživatelské plochy na izolovaném Xvfb neběží.
        env.pop("XMODIFIERS", None)
        env.update(TAPEMZ_CONFIG_DIR=tmp, HOME=tmp, XDG_CONFIG_HOME=tmp, SDL_VIDEO_DRIVER="tapemz-unavailable",
                   LIBGL_ALWAYS_SOFTWARE="1", SDL_AUDIO_DRIVER="dummy")
        if lost:
            env["TAPEMZ_TEST_LOST_RELEASE"] = "1"
        # Ani potomek se nesmí nechat zmást nepoužitelným ovladačem v prostředí.
        with subprocess.Popen([binary, "--video-driver", "x11", *files], env=env) as app:
            try:
                exercise(app)
            finally:
                if app.poll() is None:
                    app.terminate()
                    try:
                        app.wait(timeout=3)
                    except subprocess.TimeoutExpired:
                        app.kill()
        if lost and (Path(tmp) / "desktop.conf.skipped").read_bytes() != b"1":
            raise RuntimeError("The test did not skip a button release")
        if any(path.read_bytes() != data for path in [*files, extra]):
            raise RuntimeError("Unexpected change to a keyboard fixture")
        if str(extra) not in profile.read_text(encoding="utf-8"):
            raise RuntimeError("File browser ignored the typed name")
    print("X11: Czech keyboard, AltGr, viewport drag and release, duplicate process with inherited driver, document switcher, file browser and clean exit verified")


if __name__ == "__main__":
    if len(sys.argv) != 2 and sys.argv[2:] != ["--lost-release"]:
        sys.exit("Usage: keyboard_x11.py PATH_TO_TAPEMZ [--lost-release]")
    # Nepoužíváme displej uživatele ani v případě selhání startu Xvfb.
    child = "import sys; sys.path.insert(0,sys.argv[1]); import keyboard_x11; keyboard_x11.isolated(sys.argv[2], len(sys.argv) == 4)"
    subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1440x900x24 -noreset -nolisten tcp",
                    sys.executable, "-B", "-c", child, str(Path(__file__).resolve().parent),
                    str(Path(sys.argv[1]).resolve()), *sys.argv[2:]], check=True, timeout=45)

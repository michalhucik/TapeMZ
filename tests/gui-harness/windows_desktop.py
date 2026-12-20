"""Zkouška skutečných oken Win32 bez přepnutí plochy nebo vstupu do aplikací uživatele."""
import ctypes as c
from ctypes import wintypes as w
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import uuid

if sys.platform != "win32":
    sys.exit("This test requires Windows")

user = c.WinDLL("user32", use_last_error=True)
kernel = c.WinDLL("kernel32", use_last_error=True)


class Startup(c.Structure):
    """Rozložení STARTUPINFOW včetně jména soukromé plochy."""
    _fields_ = [("cb", w.DWORD), ("reserved", w.LPWSTR), ("desktop", w.LPWSTR),
                ("title", w.LPWSTR), ("geometry", w.DWORD * 7), ("show", w.WORD),
                ("size", w.WORD), ("data", c.c_void_p), ("streams", w.HANDLE * 3)]


class Process(c.Structure):
    """Proces vytvořený testem a jeho počáteční vlákno."""
    _fields_ = [("handle", w.HANDLE), ("thread", w.HANDLE), ("pid", w.DWORD), ("tid", w.DWORD)]


def bind(lib, name, result, *args):
    """Zachová plnou šířku ukazatelů a popisovačů Win32."""
    call = getattr(lib, name)
    call.argtypes = args
    call.restype = result
    return call


callback = c.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
create_desktop = bind(user, "CreateDesktopW", w.HANDLE, w.LPCWSTR, w.LPCWSTR, c.c_void_p,
                      w.DWORD, w.DWORD, c.c_void_p)
close_desktop = bind(user, "CloseDesktop", w.BOOL, w.HANDLE)
create = bind(kernel, "CreateProcessW", w.BOOL, w.LPCWSTR, w.LPWSTR, c.c_void_p, c.c_void_p,
              w.BOOL, w.DWORD, c.c_void_p, w.LPCWSTR, c.POINTER(Startup), c.POINTER(Process))
close = bind(kernel, "CloseHandle", w.BOOL, w.HANDLE)
wait = bind(kernel, "WaitForSingleObject", w.DWORD, w.HANDLE, w.DWORD)
terminate = bind(kernel, "TerminateProcess", w.BOOL, w.HANDLE, w.UINT)
exit_code = bind(kernel, "GetExitCodeProcess", w.BOOL, w.HANDLE, c.POINTER(w.DWORD))
enumerate_windows = bind(user, "EnumDesktopWindows", w.BOOL, w.HANDLE, callback, w.LPARAM)
owner = bind(user, "GetWindowThreadProcessId", w.DWORD, w.HWND, c.POINTER(w.DWORD))
visible = bind(user, "IsWindowVisible", w.BOOL, w.HWND)
title = bind(user, "GetWindowTextW", c.c_int, w.HWND, w.LPWSTR, c.c_int)
minimized = bind(user, "IsIconic", w.BOOL, w.HWND)
hung = bind(user, "IsHungAppWindow", w.BOOL, w.HWND)


class Monitor(c.Structure):
    """Pracovní plocha monitoru bez panelu úloh, ve stejných jednotkách jako rám."""
    _fields_ = [("size", w.DWORD), ("bounds", w.RECT), ("work", w.RECT), ("flags", w.DWORD)]


nearest = bind(user, "MonitorFromWindow", w.HANDLE, w.HWND, w.DWORD)
info = bind(user, "GetMonitorInfoW", w.BOOL, w.HANDLE, c.POINTER(Monitor))
move = bind(user, "SetWindowPos", w.BOOL, w.HWND, w.HWND, c.c_int, c.c_int, c.c_int, c.c_int, w.UINT)
rect = bind(user, "GetWindowRect", w.BOOL, w.HWND, c.POINTER(w.RECT))
post = bind(user, "PostMessageW", w.BOOL, w.HWND, w.UINT, w.WPARAM, w.LPARAM)


def checked(value):
    """Ukončí zkoušku s poslední chybou volání Win32."""
    if not value:
        raise c.WinError(c.get_last_error())
    return value


def windows(desktop, pid):
    """Čte pouze viditelná okna testovaného procesu na vlastní ploše."""
    result = {}

    @callback
    def visit(hwnd, _):
        current = w.DWORD()
        owner(hwnd, c.byref(current))
        if current.value == pid and visible(hwnd):
            text = c.create_unicode_buffer(2048)
            if title(hwnd, text, len(text)):
                result[hwnd] = text.value
        return True

    # Během startu ještě na nové ploše nemusí existovat žádné okno.
    c.set_last_error(0)
    if not enumerate_windows(desktop, visit, 0) and c.get_last_error():
        raise c.WinError(c.get_last_error())
    return result


def exercise(desktop, app, reposition, key_profile=None):
    """Ověří odezvu po nečinnosti, geometrii, minimalizaci, obnovení a obě pořadí zavření oken."""
    def until(check, reason):
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline:
            if wait(app.handle, 0) != 258:
                raise RuntimeError("The test process exited early")
            current = windows(desktop, app.pid)
            if check(current):
                return current
            time.sleep(.05)
        raise RuntimeError(f"{reason}: {windows(desktop, app.pid)!a}")

    def verify_owner(hwnd):
        sender = w.DWORD()
        if not owner(hwnd, c.byref(sender)) or sender.value != app.pid or hwnd not in windows(desktop, app.pid):
            raise RuntimeError("Window no longer belongs to the test process")

    def command(hwnd, code):
        verify_owner(hwnd)
        checked(post(hwnd, 0x0112, code, 0))  # WM_SYSCOMMAND

    names = ("První.mzf", "Druhá.mzf")
    initial = until(lambda rows: all(any(name in t for t in rows.values()) for name in names),
                    "Expected both tape windows")
    main, secondary = [next(h for h, t in initial.items() if name in t) for name in names]
    if main == secondary:
        raise RuntimeError("Expected distinct native handles")

    def geometry():
        """Porovná vnější rámy oken ve stejném souřadném systému volajícího."""
        result = []
        for handle in (main, secondary):
            box = w.RECT()
            checked(rect(handle, c.byref(box)))
            result.append((box.left, box.top, box.right, box.bottom))
        return result

    time.sleep(.4)
    if not reposition and not key_profile:
        # Zpráva zaslaná před kontrolou by na několik sekund zakryla chybu
        # filtrovaného PeekMessage. Necháme obě okna po restartu bez vstupu.
        time.sleep(8)
        for hwnd in (main, secondary):
            verify_owner(hwnd)
            if hung(hwnd):
                raise RuntimeError("Windows marked the idle GUI as hung after restart")
    if reposition:
        # Na druhý start ponecháme v profilu odlišnou polohu i rozměry obou oken.
        initial_boxes = geometry()
        expected = []
        for i, hwnd in enumerate((main, secondary)):
            verify_owner(hwnd)
            x, y, right, bottom = initial_boxes[i]
            dx, dy = 15 + i * 7, 13 + i * 9
            checked(move(hwnd, None, x + dx, y + dy, right - x - dx, bottom - y - dy, 0x14))
            expected.append((x + dx, y + dy, right, bottom))
        until(lambda rows: geometry() == expected, "Move and resize failed")
        time.sleep(.35)
        if geometry() != expected:
            raise RuntimeError(f"Geometry did not persist: {geometry()} vs {expected}")
    before = geometry()
    command(secondary, 0xf020)  # SC_MINIMIZE
    until(lambda rows: main in rows and secondary in rows and minimized(secondary) and not minimized(main),
          "Independent minimize failed")
    command(secondary, 0xf120)  # SC_RESTORE
    until(lambda rows: secondary in rows and not minimized(secondary), "Restore failed")
    until(lambda rows: secondary in rows and geometry() == before, "Restored window position differs")
    time.sleep(.2)
    if geometry() != before:
        raise RuntimeError("The restored window moved unexpectedly")
    if key_profile and not reposition:
        # Zprávy patří výhradně hlavnímu oknu testu. Plocha uživatele nedostává žádný vstup.
        def chord(*keys):
            """Pošle dvojice virtuálních kláves a skenovacích kódů včetně příznaku E0."""
            verify_owner(main)
            for key, scan in keys:
                checked(post(main, 0x100, key, (scan << 16) | 1))
            time.sleep(.09)
            verify_owner(main)
            for key, scan in reversed(keys):
                checked(post(main, 0x101, key, (scan << 16) | 0xc0000001))
            time.sleep(.25)

        ctrl, escape, letter_s = (17, 29), (27, 1), (83, 31)
        chord(ctrl, (18, 0x138), letter_s)
        until(lambda rows: (key_profile / "desktop.conf.altgr").is_file(), "AltGr+S was not handled")
        chord(ctrl, (18, 56), letter_s)
        until(lambda rows: (key_profile / "desktop.conf.copy").is_file(), "Save Copy As did not open")
        chord(escape)
        until(lambda rows: rows == initial, "Save Copy As remained open")
        command(secondary, 0xf020)
        until(lambda rows: minimized(secondary), "Could not minimize the other tape")
        chord(ctrl, (188, 51))  # Ctrl+,
        until(lambda rows: (key_profile / "desktop.conf.settings-open").is_file(), "Settings did not open")
        chord(escape)
        until(lambda rows: rows == initial and (key_profile / "desktop.conf.settings-closed").is_file(),
              "Settings remained open")
        time.sleep(.25)
        if not minimized(secondary):
            raise RuntimeError("Closing Settings restored an unrelated tape")
        command(secondary, 0xf120)
        until(lambda rows: not minimized(secondary) and geometry() == before, "Other tape position changed")
        chord(ctrl, (78, 49))  # Ctrl+N
        panes = until(lambda rows: len(rows) == 3 and "TapeMZ!" in rows.values(), "New window missing")
        # Posuneme pouze novou testovací pásku. Systémové okno může přesahovat pracovní plochu.
        pane = next(h for h in panes if h not in initial)
        verify_owner(pane)
        monitor = Monitor()
        monitor.size = c.sizeof(monitor)
        checked(info(nearest(pane, 2), c.byref(monitor)))
        area = monitor.work
        checked(move(pane, None, area.left - 300, area.top - 170, 920, 660, 0x14))
        time.sleep(.35)
        chord(ctrl, (79, 24))  # Ctrl+O
        dialogs = until(lambda rows: len(rows) == 4 and "Otevřít" in rows.values(), "File browser missing")
        dialog = next(h for h in dialogs if h not in panes)
        box = w.RECT()
        checked(rect(dialog, c.byref(box)))
        if (box.left < area.left - 16 or box.top < area.top - 16
                or box.right > area.right + 16 or box.bottom > area.bottom + 16):
            raise RuntimeError(f"File browser extends beyond the desktop: {box.left}, {box.top}")
        chord(escape)
        until(lambda rows: rows == panes, "File browser remained open")
        chord(ctrl, (87, 17))  # Ctrl+W
        until(lambda rows: rows == initial, "Closing the new pane changed the original windows")
        if geometry() != before:
            raise RuntimeError("Keyboard shortcuts changed the original window geometry")
    if reposition:
        command(secondary, 0xf060)  # SC_CLOSE
        until(lambda rows: secondary not in rows and names[0] in rows.get(main, ""), "Secondary close failed")
    else:
        verify_owner(secondary)
    command(main, 0xf060)
    if wait(app.handle, 10000) != 0:
        raise RuntimeError("Main window did not close")
    code = w.DWORD()
    checked(exit_code(app.handle, c.byref(code)))
    if code.value:
        raise RuntimeError(f"TapeMZ exited with status {code.value}")
    return before


def run(binary, keys=False, system_path=False):
    """Spustí dvě relace s vlastním profilem, u distribuce omezí PATH potomka na systém."""
    # Stejně jako SDL měříme ve fyzických pixelech, bez přepočtu na 96 DPI.
    checked(bind(user, "SetThreadDpiAwarenessContext", w.HANDLE, w.HANDLE)(-4))
    with tempfile.TemporaryDirectory(prefix="tapemz-") as tmp:
        base = Path(tmp).resolve()
        source = (Path(__file__).resolve().parents[2] / "tests/data/emutest.mzf").read_bytes()
        files = [base / name for name in ("První.mzf", "Druhá.mzf")]
        for path in files:
            path.write_bytes(source)
        prefs = base / "desktop.conf"
        prefs.write_text("width=980\nheight=650\nlanguage=cs\nnew_window=1\nplaces_width=245\n", encoding="utf-8")
        env = {k: v for k, v in os.environ.items() if not k.startswith(("TAPEMZ_", "SDL_"))}
        env.update(TAPEMZ_CONFIG_DIR=str(base), SDL_AUDIO_DRIVER="dummy")
        if system_path:
            system = Path(env["WINDIR"])
            env["PATH"] = os.pathsep.join(map(str, (system / "System32", system)))
        if keys:
            env.update(TAPEMZ_PRIVATE_KEY="1")
        block = c.create_unicode_buffer("".join(f"{k}={env[k]}\0" for k in sorted(env, key=str.upper)))
        label = "TapeMZ-" + uuid.uuid4().hex
        desktop = checked(create_desktop(label, None, None, 0, 0x0043, None))
        try:
            positions = []
            for _ in range(2):
                startup = Startup(cb=c.sizeof(Startup), desktop=label)
                app = Process()
                args = c.create_unicode_buffer(subprocess.list2cmdline([str(binary), *map(str, files)]))
                checked(create(str(binary), args, None, None, False, 0x400, block, str(base),
                               c.byref(startup), c.byref(app)))
                close(app.thread)
                try:
                    positions.append(exercise(desktop, app, not positions, base if keys else None))
                finally:
                    if wait(app.handle, 0) == 258:
                        terminate(app.handle, 1)
                        wait(app.handle, 3000)
                    close(app.handle)
            if positions[0] != positions[1]:
                raise RuntimeError(f"Geometry changed after restart: {positions}")
        finally:
            close_desktop(desktop)
        if any(path.read_bytes() != source for path in files):
            raise RuntimeError("A tape fixture was modified")
        if not all(path.name in prefs.read_text(encoding="utf-8") for path in files):
            raise RuntimeError("The test profile was not saved")
    if keys:
        print("Win32: key messages with simulated focus, AltGr, Save Copy As, minimized tape during Settings and browser placement verified")
    print("Win32: private desktop, move, resize, minimize, restore, restart and both close orders verified")


if __name__ == "__main__":
    run(Path(sys.argv[1]).resolve(strict=True), "--keys" in sys.argv[2:])

"""Vstup, okna a snímky obrazovky na Windows (Win32): vrstva systému pro clickapp.App.

Totéž rozhraní má input_x11.py. Vstup jde do celého systému (SendInput), proto ho smí volat jen metody
clickapp.App za stráží App.guard(). Hlídá to selfcheck.py.
"""

import ctypes
import ctypes.wintypes as wt
import os
import time

from PIL import ImageGrab

user32 = ctypes.WinDLL("user32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)

# DPI: fyzické pixely všude (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = -4)
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))

#: Přípona spustitelných souborů.
EXE_SUFFIX = ".exe"
UCRT_BIN = "C:/msys64/ucrt64/bin"


class InputError(Exception):
    """Systém vstup odmítl."""


def env_path(env):
    """PATH pro spouštěné programy: knihovny MSYS2 a systém Windows."""
    return UCRT_BIN + os.pathsep + "C:/Windows/System32" + os.pathsep + env.get("PATH", "")


# --- SendInput -------------------------------------------------------------

INPUT_MOUSE, INPUT_KEYBOARD = 0, 1
MOUSEEVENTF_MOVE = 0x0001
MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_LEFTUP = 0x0002, 0x0004
MOUSEEVENTF_RIGHTDOWN, MOUSEEVENTF_RIGHTUP = 0x0008, 0x0010
MOUSEEVENTF_WHEEL = 0x0800
MOUSEEVENTF_ABSOLUTE, MOUSEEVENTF_VIRTUALDESK = 0x8000, 0x4000
KEYEVENTF_EXTENDEDKEY, KEYEVENTF_KEYUP = 0x0001, 0x0002
KEYEVENTF_UNICODE, KEYEVENTF_SCANCODE = 0x0004, 0x0008
ULONG_PTR = ctypes.c_size_t


class MOUSEINPUT(ctypes.Structure):
    _fields_ = [("dx", wt.LONG), ("dy", wt.LONG), ("mouseData", wt.DWORD), ("dwFlags", wt.DWORD),
                ("time", wt.DWORD), ("dwExtraInfo", ULONG_PTR)]


class KEYBDINPUT(ctypes.Structure):
    _fields_ = [("wVk", wt.WORD), ("wScan", wt.WORD), ("dwFlags", wt.DWORD), ("time", wt.DWORD),
                ("dwExtraInfo", ULONG_PTR)]


class HARDWAREINPUT(ctypes.Structure):
    _fields_ = [("uMsg", wt.DWORD), ("wParamL", wt.WORD), ("wParamH", wt.WORD)]


class _INPUTUNION(ctypes.Union):
    _fields_ = [("mi", MOUSEINPUT), ("ki", KEYBDINPUT), ("hi", HARDWAREINPUT)]


class INPUT(ctypes.Structure):
    _fields_ = [("type", wt.DWORD), ("u", _INPUTUNION)]


user32.SendInput.argtypes = (wt.UINT, ctypes.POINTER(INPUT), ctypes.c_int)
user32.GetWindowThreadProcessId.argtypes = (wt.HWND, ctypes.POINTER(wt.DWORD))
user32.GetForegroundWindow.restype = wt.HWND
user32.GetAncestor.restype = wt.HWND
user32.GetAncestor.argtypes = (wt.HWND, wt.UINT)
user32.WindowFromPoint.restype = wt.HWND
user32.WindowFromPoint.argtypes = (wt.POINT,)

# Skenkódy (sada 1) a příznak rozšířené klávesy
SC = {
    "esc": 0x01, "1": 0x02, "2": 0x03, "3": 0x04, "4": 0x05, "5": 0x06, "6": 0x07, "7": 0x08,
    "8": 0x09, "9": 0x0A, "0": 0x0B, "backspace": 0x0E, "tab": 0x0F, "q": 0x10, "w": 0x11,
    "e": 0x12, "r": 0x13, "t": 0x14, "y": 0x15, "u": 0x16, "i": 0x17, "o": 0x18, "p": 0x19,
    "enter": 0x1C, "ctrl": 0x1D, "a": 0x1E, "s": 0x1F, "d": 0x20, "f": 0x21, "g": 0x22,
    "h": 0x23, "j": 0x24, "k": 0x25, "l": 0x26, "shift": 0x2A, "z": 0x2C, "x": 0x2D, "c": 0x2E,
    "v": 0x2F, "b": 0x30, "n": 0x31, "m": 0x32, "alt": 0x38, "space": 0x39, "num7": 0x47,
    "f1": 0x3B, "f2": 0x3C, "f3": 0x3D, "f4": 0x3E, "f5": 0x3F, "f6": 0x40, "f7": 0x41,
    "f8": 0x42, "f9": 0x43, "f10": 0x44, "f11": 0x57, "f12": 0x58,
    # rozšířené, prefix E0h
    "rctrl": (0x1D, True), "altgr": (0x38, True), "home": (0x47, True), "up": (0x48, True),
    "pgup": (0x49, True), "left": (0x4B, True), "right": (0x4D, True), "end": (0x4F, True),
    "down": (0x50, True), "pgdn": (0x51, True), "insert": (0x52, True), "delete": (0x53, True),
}


def _send(inputs):
    arr = (INPUT * len(inputs))(*inputs)
    n = user32.SendInput(len(inputs), arr, ctypes.sizeof(INPUT))
    if n != len(inputs):
        raise InputError("SendInput sent %d of %d (err %d)" % (n, len(inputs), ctypes.get_last_error()))


user32.GetKeyboardLayout.restype = ctypes.c_void_p
user32.MapVirtualKeyExW.restype = wt.UINT
user32.MapVirtualKeyExW.argtypes = (wt.UINT, wt.UINT, ctypes.c_void_p)


def _letter_scancode(name):
    """Skenkód klávesy, která v rozložení okna v popředí píše písmeno `name`, nebo 0.

    Skenkódy v SC jsou polohy americké klávesnice. V české QWERTZ jsou Z a Y prohozené, Ctrl+Z by tak program
    dostal jako Ctrl+Y. Scénáře myslí písmeno, jako v Xvfb s americkým rozložením.
    """
    tid = user32.GetWindowThreadProcessId(user32.GetForegroundWindow(), None)
    return user32.MapVirtualKeyExW(ord(name.upper()), 0, user32.GetKeyboardLayout(tid))  # 0 = MAPVK_VK_TO_VSC


def _key_input(name, up):
    v = SC[name]
    sc, ext = (v if isinstance(v, tuple) else (v, False))
    if len(name) == 1 and "a" <= name <= "z":
        sc = _letter_scancode(name) or sc
    flags = KEYEVENTF_SCANCODE | (KEYEVENTF_EXTENDEDKEY if ext else 0) | (KEYEVENTF_KEYUP if up else 0)
    i = INPUT(type=INPUT_KEYBOARD)
    i.u.ki = KEYBDINPUT(0, sc, flags, 0, 0)
    return i


def _virtual_screen():
    # SM_XVIRTUALSCREEN 76, SM_YVIRTUALSCREEN 77, SM_CXVIRTUALSCREEN 78, SM_CYVIRTUALSCREEN 79
    return (user32.GetSystemMetrics(76), user32.GetSystemMetrics(77),
            user32.GetSystemMetrics(78), user32.GetSystemMetrics(79))


def _mouse_input(x, y, flags, data=0):
    vx, vy, vw, vh = _virtual_screen()
    nx = int(round((x - vx) * 65535 / (vw - 1)))
    ny = int(round((y - vy) * 65535 / (vh - 1)))
    i = INPUT(type=INPUT_MOUSE)
    i.u.mi = MOUSEINPUT(nx, ny, data, flags | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK | MOUSEEVENTF_MOVE, 0, 0)
    return i


def cursor_pos():
    p = wt.POINT()
    user32.GetCursorPos(ctypes.byref(p))
    return p.x, p.y


def any_key_down():
    """Vrátí jméno drženého modifikátoru (Ctrl, Shift, Alt, Win), nebo None."""
    for vk, name in ((0x11, "ctrl"), (0x10, "shift"), (0x12, "alt"), (0x5B, "lwin"), (0x5C, "rwin")):
        if user32.GetAsyncKeyState(vk) & 0x8000:
            return name
    return None


def _char_inputs(ch):
    """Události pro zápis jednoho znaku nezávisle na rozložení (KEYEVENTF_UNICODE, i mimo BMP)."""
    out = []
    raw = ch.encode("utf-16-le")
    for k in range(0, len(raw), 2):
        for up in (False, True):
            i = INPUT(type=INPUT_KEYBOARD)
            i.u.ki = KEYBDINPUT(0, int.from_bytes(raw[k:k + 2], "little"),
                                KEYEVENTF_UNICODE | (KEYEVENTF_KEYUP if up else 0), 0, 0)
            out.append(i)
    return out


def _wheel_input(x, y, clicks):
    return _mouse_input(x, y, MOUSEEVENTF_WHEEL, ctypes.c_uint32(120 * clicks).value)


# --- okna --------------------------------------------------------------------

def foreground():
    """HWND okna v popředí, nebo 0."""
    return user32.GetForegroundWindow() or 0


def window_pid(hwnd):
    """PID procesu, kterému okno patří."""
    pid = wt.DWORD()
    user32.GetWindowThreadProcessId(wt.HWND(hwnd), ctypes.byref(pid))
    return pid.value


def czech_layout(hwnd):
    """Okno má české rozložení klávesnice."""
    user32.GetKeyboardLayout.restype = ctypes.c_void_p
    tid = user32.GetWindowThreadProcessId(wt.HWND(hwnd), None)
    return (user32.GetKeyboardLayout(tid) or 0) & 0xFFFF0000 == 0x04050000


def numlock_on():
    """Num Lock svítí."""
    return bool(user32.GetKeyState(0x90) & 1)


def window_title(hwnd):
    """Titulek okna."""
    buf = ctypes.create_unicode_buffer(512)
    user32.GetWindowTextW(wt.HWND(hwnd), buf, 512)
    return buf.value


def close_window(hwnd):
    """Požádá okno o zavření (WM_CLOSE); jen pro okna, která otevřel sám scénář."""
    user32.PostMessageW(wt.HWND(hwnd), 0x0010, 0, 0)


def window_at(x, y):
    """Nejvyšší okno pod bodem obrazovky, nebo 0."""
    return user32.WindowFromPoint(wt.POINT(x, y)) or 0


def set_foreground(hwnd):
    """Přenese popředí na okno (s připojením ke vstupu vlákna, které ho má teď)."""
    fg = foreground()
    cur_thread = kernel32.GetCurrentThreadId()
    fg_thread = user32.GetWindowThreadProcessId(fg, None) if fg else 0
    if fg_thread:
        user32.AttachThreadInput(cur_thread, fg_thread, True)
    user32.BringWindowToTop(wt.HWND(hwnd))
    user32.SetForegroundWindow(wt.HWND(hwnd))
    if fg_thread:
        user32.AttachThreadInput(cur_thread, fg_thread, False)


def client_rect(hwnd):
    """(x, y, šířka, výška) klientské oblasti okna ve fyzických pixelech plochy."""
    r = wt.RECT()
    user32.GetClientRect(wt.HWND(hwnd), ctypes.byref(r))
    p = wt.POINT(0, 0)
    user32.ClientToScreen(wt.HWND(hwnd), ctypes.byref(p))
    return p.x, p.y, r.right - r.left, r.bottom - r.top


def outer_rect(hwnd):
    """(x, y, šířka, výška) viditelného okna i s rámem a titulkem (bez neviditelného okraje pro tah) ve fyzických pixelech."""
    r = wt.RECT()
    # DWMWA_EXTENDED_FRAME_BOUNDS = 9
    if ctypes.WinDLL("dwmapi").DwmGetWindowAttribute(wt.HWND(hwnd), 9, ctypes.byref(r), ctypes.sizeof(r)) != 0:
        user32.GetWindowRect(wt.HWND(hwnd), ctypes.byref(r))
    return r.left, r.top, r.right - r.left, r.bottom - r.top


def display_scale(hwnd):
    """Měřítko displeje, na kterém okno leží (1.0 = 96 DPI)."""
    return user32.GetDpiForWindow(wt.HWND(hwnd)) / 96.0


def work_area():
    """(x, y, šířka, výška) plochy hlavního monitoru bez hlavního panelu ve fyzických pixelech."""
    r = wt.RECT()
    user32.SystemParametersInfoW(0x0030, 0, ctypes.byref(r), 0)  # SPI_GETWORKAREA
    return r.left, r.top, r.right - r.left, r.bottom - r.top


def move_resize(hwnd, x, y, w, h):
    """Obnoví, přesune a zvětší okno (vnější rozměr)."""
    user32.ShowWindow(wt.HWND(hwnd), 9)  # SW_RESTORE
    user32.SetWindowPos(wt.HWND(hwnd), None, x, y, w, h, 0x0004 | 0x0010)  # NOZORDER|NOACTIVATE


def minimize(hwnd):
    """Minimalizuje okno."""
    user32.ShowWindow(wt.HWND(hwnd), 6)  # SW_MINIMIZE


def is_minimized(hwnd):
    """Okno je minimalizované."""
    return bool(user32.IsIconic(wt.HWND(hwnd)))


def grab(x, y, w, h):
    """Snímek oblasti plochy (PIL.Image)."""
    return ImageGrab.grab(bbox=(x, y, x + w, y + h), all_screens=True)

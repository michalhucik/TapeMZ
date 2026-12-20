"""Vstup, okna a snímky obrazovky pod X11 (XTest): vrstva systému pro clickapp.App.

Totéž rozhraní má input_win32.py. Určeno pro virtuální X server (Xvfb) se správcem oken, viz xrun.sh:
vstup jde do plochy, kterou nikdo nevidí, a nebere myš ani klávesnici uživatele. Displej je v proměnné
DISPLAY; bez CLICK_VIRTUAL=1, kterou nastavuje xrun.sh, modul skončí, aby vstup nešel do skutečné plochy.

Potřebuje libX11, libXtst a Pillow s podporou XCB. Znaky, které rozložení "us" nemá, se píšou přes dočasně
přemapovanou klávesu.
"""

import ctypes as C
import os
import subprocess
import time

from PIL import ImageGrab

if os.environ.get("CLICK_VIRTUAL") != "1":
    raise SystemExit("not a virtual X server (run the harness through xrun.sh)")

#: Přípona spustitelných souborů.
EXE_SUFFIX = ""

MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_LEFTUP = ("b", 1, True), ("b", 1, False)
MOUSEEVENTF_RIGHTDOWN, MOUSEEVENTF_RIGHTUP = ("b", 3, True), ("b", 3, False)

_x = C.CDLL("libX11.so.6")
_t = C.CDLL("libXtst.so.6")
Win, Atom, P = C.c_ulong, C.c_ulong, C.c_void_p


class _XErrorEvent(C.Structure):
    _fields_ = [("type", C.c_int), ("display", P), ("resourceid", C.c_ulong), ("serial", C.c_ulong),
                ("error_code", C.c_ubyte), ("request_code", C.c_ubyte), ("minor_code", C.c_ubyte)]


class _XClientMessage(C.Structure):
    _fields_ = [("type", C.c_int), ("serial", C.c_ulong), ("send_event", C.c_int), ("display", P), ("window", Win),
                ("message_type", Atom), ("format", C.c_int), ("data", C.c_long * 5), ("pad", C.c_long * 24)]


for _n, _r, _a in (
        ("XOpenDisplay", P, (C.c_char_p,)), ("XDefaultRootWindow", Win, (P,)), ("XSync", C.c_int, (P, C.c_int)),
        ("XInternAtom", Atom, (P, C.c_char_p, C.c_int)), ("XFree", C.c_int, (P,)),
        ("XGetWindowProperty", C.c_int, (P, Win, Atom, C.c_long, C.c_long, C.c_int, Atom, P, P, P, P, P)),
        ("XQueryTree", C.c_int, (P, Win, P, P, P, P)), ("XQueryPointer", C.c_int, (P, Win, P, P, P, P, P, P, P)),
        ("XTranslateCoordinates", C.c_int, (P, Win, Win, C.c_int, C.c_int, P, P, P)),
        ("XGetGeometry", C.c_int, (P, Win, P, P, P, P, P, P, P)),
        ("XMoveResizeWindow", C.c_int, (P, Win, C.c_int, C.c_int, C.c_uint, C.c_uint)),
        ("XIconifyWindow", C.c_int, (P, Win, C.c_int)), ("XSendEvent", C.c_int, (P, Win, C.c_int, C.c_long, P)),
        ("XKeysymToKeycode", C.c_ubyte, (P, C.c_ulong)),
        ("XkbKeycodeToKeysym", C.c_ulong, (P, C.c_ubyte, C.c_int, C.c_int)),
        ("XChangeKeyboardMapping", C.c_int, (P, C.c_int, C.c_int, P, C.c_int)), ("XQueryKeymap", C.c_int, (P, P))):
    _f = getattr(_x, _n)
    _f.restype, _f.argtypes = _r, _a
_t.XTestFakeMotionEvent.argtypes = (P, C.c_int, C.c_int, C.c_int, C.c_ulong)
_t.XTestFakeButtonEvent.argtypes = (P, C.c_uint, C.c_int, C.c_ulong)
_t.XTestFakeKeyEvent.argtypes = (P, C.c_uint, C.c_int, C.c_ulong)

_ERR = C.CFUNCTYPE(C.c_int, P, C.POINTER(_XErrorEvent))(lambda d, e: 0)  # okno mezitím zaniklo: není chyba
_x.XSetErrorHandler.argtypes = (P,)
_x.XSetErrorHandler(C.cast(_ERR, P))

_d = _x.XOpenDisplay(None)
if not _d:
    raise SystemExit("cannot open X display %r" % os.environ.get("DISPLAY"))
_root = _x.XDefaultRootWindow(_d)

#: Jména rozšířených a zvláštních kláves harnessu -> kód klávesy X11 (evdev); ostatní viz _keycode().
KEYCODE = {"rctrl": 105, "altgr": 108, "home": 110, "up": 111, "pgup": 112, "left": 113, "right": 114, "end": 115,
           "down": 116, "pgdn": 117, "insert": 118, "delete": 119, "f11": 95, "f12": 96}
#: Skenkódy (sada 1) fyzických kláves podle rozložení US, stejné jako v input_win32.py.
SCAN = {"esc": 0x01, "backspace": 0x0E, "tab": 0x0F, "enter": 0x1C, "ctrl": 0x1D, "shift": 0x2A, "alt": 0x38,
        "space": 0x39, "num7": 0x47}
for _row, _first in (("1234567890", 0x02), ("qwertyuiop", 0x10), ("asdfghjkl", 0x1E), ("zxcvbnm", 0x2C)):
    SCAN.update({_c: _first + _i for _i, _c in enumerate(_row)})
SCAN.update({"f%d" % _i: 0x3A + _i for _i in range(1, 11)})


class InputError(Exception):
    """Systém vstup odmítl."""


def env_path(env):
    """PATH pro spouštěné programy (beze změny)."""
    return env.get("PATH", "")


def _sync():
    _x.XSync(_d, 0)


def _keycode(name):
    """Kód fyzické klávesy (nezávisle na rozložení): evdev = skenkód + 8."""
    if name in KEYCODE:
        return KEYCODE[name]
    if name in SCAN:
        return SCAN[name] + 8
    raise InputError("unknown key %r" % name)


def _key_input(name, up):
    return ("k", _keycode(name), not up)


def _mouse_input(x, y, flags, data=0):
    return ("m", x, y, flags or None)


def _wheel_input(x, y, clicks):
    return ("w", x, y, clicks)


_SPARE = [kc for kc in range(255, 8, -1) if not _x.XkbKeycodeToKeysym(_d, kc, 0, 0)][:8]
_spare_no = 0


def _char_inputs(ch):
    """Události pro zápis jednoho znaku; chybějící znak se namapuje na volnou klávesu."""
    global _spare_no
    sym = ord(ch) if ord(ch) < 0x100 else 0x01000000 | ord(ch)
    kc = _x.XKeysymToKeycode(_d, sym)
    if kc:
        if _x.XkbKeycodeToKeysym(_d, kc, 0, 0) == sym:
            return [("k", kc, True), ("k", kc, False)]
        if _x.XkbKeycodeToKeysym(_d, kc, 0, 1) == sym:
            sh = _keycode("shift")
            return [("k", sh, True), ("k", kc, True), ("k", kc, False), ("k", sh, False)]
    kc = _SPARE[_spare_no % len(_SPARE)]
    _spare_no += 1
    syms = (C.c_ulong * 2)(sym, sym)
    _x.XChangeKeyboardMapping(_d, kc, 2, syms, 1)
    _sync()
    time.sleep(0.15)  # aplikace musí nové rozložení převzít dřív, než klávesa přijde
    return [("k", kc, True), ("k", kc, False)]


CLICK_HOLD = 0.08   # s, jak dlouho klik drží tlačítko (člověk)
CLICK_GAP = 0.05    # s, mezera po puštění, u dvojkliku před druhým stiskem


def _send(events):
    """Pošle události X serveru (myš, tlačítka, kolečko, klávesy).

    Klik nesmí mít nulovou délku. Správce oken, který klikem aktivuje okno (openbox), tlačítko zachytí a stisk předá
    dál se zpožděním (naměřeno 5 až 30 ms). SDL 3.4 bere stisk i ze zařízení, kde zachycený není, a opožděnou kopii
    pozná jen podle toho, že je tlačítko pořád stisknuté. Po puštění ji má za druhý klik.
    """
    for e in events:
        if e[0] == "k":
            _t.XTestFakeKeyEvent(_d, e[1], int(e[2]), 0)
        elif e[0] == "m":
            _t.XTestFakeMotionEvent(_d, -1, int(e[1]), int(e[2]), 0)
            if e[3]:
                _t.XTestFakeButtonEvent(_d, e[3][1], int(e[3][2]), 0)
                _sync()
                time.sleep(CLICK_HOLD if e[3][2] else CLICK_GAP)
        elif e[0] == "w":
            _t.XTestFakeMotionEvent(_d, -1, int(e[1]), int(e[2]), 0)
            for _ in range(abs(e[3])):
                for down in (1, 0):
                    _t.XTestFakeButtonEvent(_d, 4 if e[3] > 0 else 5, down, 0)
    _sync()


def _pointer(win):
    r, c = Win(), Win()
    rx, ry, wx, wy, m = C.c_int(), C.c_int(), C.c_int(), C.c_int(), C.c_uint()
    _x.XQueryPointer(_d, win, C.byref(r), C.byref(c), C.byref(rx), C.byref(ry), C.byref(wx), C.byref(wy), C.byref(m))
    return c.value, rx.value, ry.value


def cursor_pos():
    return _pointer(_root)[1:]


def any_key_down():
    """Vrátí jméno drženého modifikátoru (Ctrl, Shift, Alt), nebo None."""
    keys = (C.c_char * 32)()
    _x.XQueryKeymap(_d, keys)
    for name in ("ctrl", "rctrl", "shift", "alt"):
        kc = _keycode(name)
        if ord(keys[kc // 8]) & (1 << (kc % 8)):
            return name
    return None


# --- okna --------------------------------------------------------------------

def _prop(win, name):
    """Vlastnost okna: seznam čísel (formát 32) nebo bajty (formát 8), [] když chybí."""
    at, fmt, n, after, data = Atom(), C.c_int(), C.c_ulong(), C.c_ulong(), P()
    if _x.XGetWindowProperty(_d, win, _x.XInternAtom(_d, name.encode(), 0), 0, 4096, 0, 0, C.byref(at), C.byref(fmt),
                             C.byref(n), C.byref(after), C.byref(data)) != 0 or not data.value:
        return []
    out = (C.string_at(data, n.value) if fmt.value == 8 else
           [v & 0xFFFFFFFF for v in C.cast(data, C.POINTER(C.c_ulong))[:n.value]])
    _x.XFree(data)
    return out


def _children(win):
    r, p, ch, n = Win(), Win(), P(), C.c_uint()
    if not _x.XQueryTree(_d, win, C.byref(r), C.byref(p), C.byref(ch), C.byref(n)) or not ch.value:
        return []
    out = list(C.cast(ch, C.POINTER(Win))[:n.value])
    _x.XFree(ch)
    return out


def foreground():
    """Okno v popředí (_NET_ACTIVE_WINDOW), nebo 0."""
    v = _prop(_root, "_NET_ACTIVE_WINDOW")
    return v[0] if v else 0


def window_pid(win):
    """PID procesu, kterému okno patří (u rámu správce oken podle okna uvnitř), nebo 0."""
    v = _prop(win, "_NET_WM_PID")
    if v:
        return v[0]
    for c in _children(win):
        pid = window_pid(c)
        if pid:
            return pid
    return 0


def czech_layout(win):
    """Přepne server na české rozložení klávesnice (plocha je virtuální); vrací True, když se to povedlo."""
    global _d, _root
    env = dict(os.environ, LD_LIBRARY_PATH=os.environ.get("CLICK_XLIB", ""))
    subprocess.run(["setxkbmap", "cz"], env=env, check=False)
    _d = _x.XOpenDisplay(None)  # nové spojení: Xlib si rozložení pamatuje po dobu spojení
    _root = _x.XDefaultRootWindow(_d)
    return _x.XkbKeycodeToKeysym(_d, 11, 0, 0) == 0x1EC  # klávesa 2 píše "ě"


def numlock_on():
    """Num Lock svítí (virtuální server ho má vždy vypnutý)."""
    return False


def window_title(win):
    """Titulek okna."""
    v = _prop(win, "_NET_WM_NAME") or _prop(win, "WM_NAME")
    return v.decode("utf-8", "replace") if isinstance(v, bytes) else ""


def window_at(x, y):
    """Nejvyšší okno pod kurzorem, nebo 0 (kurzor už na (x, y) stojí)."""
    return _pointer(_root)[0]


def _message(win, name, *data):
    e = _XClientMessage()
    e.type, e.window, e.message_type, e.format = 33, win, _x.XInternAtom(_d, name.encode(), 0), 32
    for i, v in enumerate(data):
        e.data[i] = v
    _x.XSendEvent(_d, _root, 0, 0x180000, C.byref(e))  # SubstructureRedirect | SubstructureNotify
    _sync()


def set_foreground(win):
    """Aktivuje okno (_NET_ACTIVE_WINDOW přes správce oken) a počká na něj nejvýš 2 s."""
    _message(win, "_NET_ACTIVE_WINDOW", 2, 0, 0)
    end = time.time() + 2
    while foreground() != win and time.time() < end:
        time.sleep(0.02)


def close_window(win):
    """Požádá okno o zavření."""
    _message(win, "_NET_CLOSE_WINDOW", 0, 2)


def client_rect(win):
    """(x, y, šířka, výška) okna bez rámu správce oken."""
    r, ch = Win(), Win()
    x, y, w, h, b, dep = C.c_int(), C.c_int(), C.c_uint(), C.c_uint(), C.c_uint(), C.c_uint()
    _x.XGetGeometry(_d, win, C.byref(r), C.byref(x), C.byref(y), C.byref(w), C.byref(h), C.byref(b), C.byref(dep))
    _x.XTranslateCoordinates(_d, win, _root, 0, 0, C.byref(x), C.byref(y), C.byref(ch))
    return x.value, y.value, w.value, h.value


def outer_rect(win):
    """Virtuální plocha nemá rámy oken, které by scénáře zajímaly: totéž co client_rect()."""
    return client_rect(win)


def display_scale(_win):
    """Měřítko virtuální plochy dává harness sám (CLICK_SCALE, --ui-dpi-scale); X11 ho nehlásí."""
    return 1.0


def work_area():
    """(x, y, šířka, výška) virtuální plochy."""
    im = ImageGrab.grab(xdisplay=os.environ["DISPLAY"])
    return 0, 0, im.width, im.height


def move_resize(win, x, y, w, h):
    """Obnoví, přesune a zvětší okno; rozměr je vnější jako ve Windows (rám podle _NET_FRAME_EXTENTS)."""
    if is_minimized(win):
        set_foreground(win)
    ext = _prop(win, "_NET_FRAME_EXTENTS") or [0, 0, 0, 0]
    _x.XMoveResizeWindow(_d, win, x, y, w - ext[0] - ext[1], h - ext[2] - ext[3])
    _sync()
    time.sleep(0.1)


def minimize(win):
    """Minimalizuje okno."""
    _x.XIconifyWindow(_d, win, 0)
    _sync()


def is_minimized(win):
    """Okno je minimalizované (WM_STATE Iconic)."""
    v = _prop(win, "WM_STATE")
    return bool(v) and v[0] == 3


def grab(x, y, w, h):
    """Snímek oblasti plochy (PIL.Image)."""
    return ImageGrab.grab(bbox=(x, y, x + w, y + h), xdisplay=os.environ["DISPLAY"])

"""Harness GUI TapeMZ: skutečný vstup systému a sonda UI.

Spouští `build/desktop-click/tapemz` (``make gui-click-probe``) s nastavením v pomocném
adresáři (TAPEMZ_CONFIG_DIR) a se sondou UI (TAPEMZ_CLICK_PROBE_FILE, viz
``src/tapemz/click_probe.cpp``). Prvky hledá podle popisku ze sondy a kliká na ně
skutečnými událostmi myši a klávesnice, takže prochází celou cestou
systém -> SDL3 -> ImGui (včetně AltGr a tahu mezi okny).

Vstup, okna a snímky obrazovky dodává vrstva systému: input_win32.py (SendInput, bere myš
celému počítači) a input_x11.py (XTest, v Linuxu pod virtuálním X serverem bez obrazovky, xrun.sh).

Bezpečnost (vstup jde do celého systému, ne do okna):
- Každá akce se pošle jen tehdy, když je v popředí okno procesu TapeMZ.
- Před akcí se ověří, že kurzor stojí tam, kde ho harness nechal; pohne-li
  uživatel myší, harness skončí výjimkou ``UserActivity`` a nic dalšího nepošle.
- Těsně před stiskem tlačítka myši a otočením kolečka se ověří, že okno pod kurzorem
  patří procesu TapeMZ (``App.check_under_cursor``), a kurzor znovu.
- Snímky obsahují jen okna TapeMZ.

Souřadnice: proces je DPI aware (per monitor v2), vše je ve fyzických pixelech
plochy. Souřadnice ImGui se převádí přes klientskou oblast HWND viewportu.
"""

import atexit
import json
import os
import re
import subprocess
import sys
import time

if sys.platform == "win32":
    import input_win32 as system
else:
    import input_x11 as system

_send = system._send
_key_input = system._key_input
_mouse_input = system._mouse_input
cursor_pos = system.cursor_pos
any_key_down = system.any_key_down
MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_LEFTUP = system.MOUSEEVENTF_LEFTDOWN, system.MOUSEEVENTF_LEFTUP
MOUSEEVENTF_RIGHTDOWN, MOUSEEVENTF_RIGHTUP = system.MOUSEEVENTF_RIGHTDOWN, system.MOUSEEVENTF_RIGHTUP

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
EXE = os.environ.get("CLICK_EXE") or os.path.join(REPO, "build", "desktop-click", "tapemz" + system.EXE_SUFFIX)


class HarnessError(Exception):
    """Chyba harnessu (prvek nenalezen, časový limit, okno nejde do popředí)."""


class UserActivity(HarnessError):
    """Uživatel pohnul myší nebo přepnul okno: harness se zastavuje."""


def native(path):
    """Cesta tak, jak ji píše aplikace: ve Windows zpětná lomítka (Python z MSYS2 používá obyčejná), bez koncového."""
    path = os.path.normpath(path)
    return path.replace("/", "\\").rstrip("\\") if sys.platform == "win32" else path


def opened_urls():
    """Odkazy a složky, které aplikace dosud otevřela (jen pod xrun.sh), jinak None: ve Windows je
    otevře systém."""
    path = os.environ.get("CLICK_URL_LOG")
    if not path:
        return None
    with open(path, encoding="utf-8") as f:
        return f.read().splitlines()


# --- Aplikace ----------------------------------------------------------------

def strip_id(label):
    """Viditelný text popisku ImGui: bez části za '##' (a '###')."""
    return label.split("##", 1)[0]


def belongs(win, name):
    """Okno ImGui `name` patří oknu aplikace `win` (část jména). "TapeMZ!" znamená jen hlavní okno: samostatná okna
    mají v titulku totéž slovo, ale poznají se podle "###tapemz-N"."""
    return win in name and not (win == "TapeMZ!" and "###tapemz-" in name)


class App:
    """Jedna běžící instance TapeMZ se sondou UI.

    Atributy:
        work: pomocný adresář (nastavení, sonda, snímky, kopie disků).
        proc: subprocess.Popen procesu.

    Argumenty:
        ini_text: obsah desktop.conf, None = soubor nezapisovat (restart nad stejným nastavením, první start).
        cfg_dir: adresář nastavení, výchozí <work>/cfg (dvě instance nad jedním nastavením, diakritika).
        tag: odliší sondu, stderr a snímky další instance ve stejném pracovním adresáři.
        exe, cwd, args: program, pracovní adresář (výchozí kořen repozitáře) a argumenty. Přidá se --new-process,
            jinak by se druhá instance nad týmž nastavením předala první; první z nich zprávy přijímá tak jako tak.
    """

    def __init__(self, work, ini_text=None, extra_env=None, lang="en", cfg_dir=None, tag="", exe=None, cwd=None,
                 args=()):
        self.work = os.path.abspath(work)
        self.tag = tag
        self.cfg_dir = cfg_dir or os.path.join(self.work, "cfg")
        self.probe_file = os.path.join(self.work, "probe%s.json" % tag)
        self.shots = os.path.join(self.work, "shots")
        os.makedirs(self.shots, exist_ok=True)
        if ini_text is not None:
            os.makedirs(self.cfg_dir, exist_ok=True)
            with open(os.path.join(self.cfg_dir, "desktop.conf"), "w", encoding="utf-8", newline="\n") as f:
                f.write(ini_text)
        self.lang = lang
        self.extra_env = extra_env or {}
        self.exe, self.cwd, self.args = exe or EXE, cwd or REPO, ["--new-process"] + list(args)
        self.proc = None
        self.killed = False
        self.last_cursor = None
        self.state = None
        self.shot_no = 0
        self.log_lines = []

    # -- životní cyklus --
    def start(self, timeout=12, take_foreground=True):
        """Spustí aplikaci a počká na první snímky. Po skončení procesu jde volat znovu (restart nad stejným ini).

        take_foreground=False: popředí si harness nevezme; scénář tak zjistí, jestli okno vynesla aplikace sama
        (pak musí popředí ověřit sám, stráž jinak zastaví první vstup).
        """
        if os.path.exists(self.probe_file):
            os.remove(self.probe_file)
        env = dict(os.environ)
        env["PATH"] = system.env_path(env)
        env["TAPEMZ_CONFIG_DIR"] = self.cfg_dir
        env["TAPEMZ_CLICK_PROBE_FILE"] = self.probe_file
        env["GUI_ID_LOG"] = os.path.join(self.work, "ids.log")  # duplicitní ID prvků, vyhodnotí runner.py
        env["SDL_AUDIO_DRIVER"] = "dummy"  # skutečná zvuková zařízení nikdy, jiný ovladač jen výslovně v extra_env
        env.update(self.extra_env)
        self.state = None
        self.killed = False
        while self.system_box():  # okna předchozích scénářů
            pass
        self.stderr_path = os.path.join(self.work, "stderr%s.log" % self.tag)
        with open(self.stderr_path, "w", encoding="utf-8") as err:
            self.proc = subprocess.Popen([self.exe] + self.args, cwd=self.cwd, env=env, stdout=err, stderr=err)
        atexit.register(self.kill)  # aplikace nikdy nepřežije skript harnessu
        self.wait(lambda s: s["frame"] > 3 and self.main_hwnd(s), timeout, "first frames")
        # jediné místo, kde si harness popředí bere sám (nově spuštěná aplikace); dál ho jen hlídá
        if take_foreground:
            self.ensure_foreground()
        return self

    def stderr_text(self):
        """Dosavadní výstup programu (stdout i stderr)."""
        with open(self.stderr_path, encoding="utf-8", errors="replace") as f:
            return f.read()

    def alive(self):
        return self.proc is not None and self.proc.poll() is None

    def kill(self):
        """Ukončí proces (harness sám, ne pád aplikace; viz atribut killed)."""
        if self.alive():
            self.killed = True
            self.proc.kill()
            self.proc.wait(10)

    def system_box(self):
        """Text dalšího systémového chybového okna (SDL_ShowSimpleMessageBox), nebo None. Jen pod xrun.sh.

        Takové okno není v ImGui a program po dobu zobrazení stojí. SDL ho v Linuxu kreslí programem zenity; xrun.sh
        podstrčí vlastní, který text zapíše do CLICK_BOX_LOG a hned "stiskne" OK."""
        path = os.environ.get("CLICK_BOX_LOG")
        if not path:
            return None
        with open(path, encoding="utf-8") as f:
            lines = f.read().split("\0")[:-1]
        n = getattr(self, "boxes_read", 0)
        if len(lines) <= n:
            return None
        self.boxes_read = n + 1
        return lines[n]

    # -- sonda --
    def read(self, timeout=12):
        """Vyžádá si nový stav sondy (soubor .req) a počká na snímek novější než předchozí."""
        prev = self.state["frame"] if self.state else -1
        with open(self.probe_file + ".req", "w") as f:
            f.write("1")
        end = time.time() + timeout
        while time.time() < end:
            if self.proc is not None and not self.alive():
                raise HarnessError("app exited (rc %s)" % self.proc.returncode)
            try:
                with open(self.probe_file, "r", encoding="utf-8") as f:
                    st = json.load(f)
                if st["frame"] > prev:
                    self.state = st
                    return st
            except (OSError, ValueError):
                pass
            time.sleep(0.03)
        raise HarnessError("probe did not answer (prev frame %s)" % prev)

    def responds(self, timeout=3):
        """Program kreslí snímky: sonda odpoví do `timeout` sekund. False třeba pod systémovým chybovým oknem."""
        try:
            self.read(timeout)
            return True
        except HarnessError:
            return False

    def wait(self, pred, timeout=10.0, what="condition"):
        """Čeká, až predikát nad stavem sondy vrátí pravdu; vrací stav."""
        end = time.time() + timeout
        last = None
        while time.time() < end:
            if self.proc is not None and not self.alive():
                raise HarnessError("app exited (rc %s) while waiting for %s" % (self.proc.returncode, what))
            try:
                s = self.read()
            except HarnessError:
                time.sleep(0.05)
                continue
            last = s
            if pred(s):
                return s
            time.sleep(0.05)
        raise HarnessError("timeout waiting for %s (frame %s)" % (what, last and last.get("frame")))

    def settle(self, frames=4, timeout=10.0):
        """Počká na několik dalších snímků (výsledek vstupu se projeví za 2-3 snímky)."""
        f0 = self.read()["frame"]
        return self.wait(lambda s: s["frame"] >= f0 + frames, timeout, "%d frames" % frames)

    def drop(self, win_name, *paths, at=(0.5, 0.5)):
        """Pustí soubory do místa `at` (podíl rozměru) okna ImGui; události SDL posílá sonda, myš se nehýbe."""
        s = self.read()
        w = next(w for w in s["windows"] if not w["child"] and win_name in w["name"])
        vp = next(v for v in s["viewports"] if v["id"] == w["viewport"])
        x = w["pos"][0] + w["size"][0] * at[0] - vp["pos"][0]
        y = w["pos"][1] + w["size"][1] * at[1] - vp["pos"][1]
        self.send_drop(vp["id"], x, y, paths)

    def drop_icon(self, *paths):
        """Soubory puštěné na ikonu programu (macOS): události SDL bez okna, každý soubor zvlášť."""
        self.send_drop(0, 0, 0, paths)

    def send_drop(self, viewport, x, y, paths):
        """Předá sondě puštění souborů a počká na jeho zpracování."""
        tmp = self.probe_file + ".drop-tmp"
        with open(tmp, "w", encoding="utf-8", newline="\n") as f:
            f.write("%d %d %d\n" % (viewport, x, y) + "".join(p + "\n" for p in paths))
        os.replace(tmp, self.probe_file + ".drop")
        self.settle(6)

    # -- okna a viewporty --
    def main_hwnd(self, s=None):
        s = s or self.state
        vps = [v for v in s["viewports"] if v["hwnd"]]
        return vps[0]["hwnd"] if vps else 0

    @staticmethod
    def _foreground(timeout=1.0):
        """Okno v popředí; po zavření okna ho systém na okamžik nemá žádné, proto krátce počká."""
        end = time.time() + timeout
        fg = system.foreground()
        while not fg and time.time() < end:
            time.sleep(0.02)
            fg = system.foreground()
        return fg

    def our_hwnd(self, hwnd):
        return self.proc is not None and system.window_pid(hwnd) == self.proc.pid

    def viewport_of_window(self, win_name, s=None):
        s = s or self.state
        root = win_name.split("/", 1)[0]
        for w in s["windows"]:
            # přesná shoda, nebo stálá část jména (titulek okna session se mění s diskem: "###tapemz-session-N")
            if w["name"] == root or w["name"] == win_name or (not w["child"] and root and root in w["name"]):
                for v in s["viewports"]:
                    if v["id"] == w["viewport"]:
                        return v
        return s["viewports"][0]

    def client_origin(self, hwnd):
        return system.client_rect(hwnd)

    def to_screen(self, x, y, vp):
        cx, cy, cw, ch = self.client_origin(vp["hwnd"])
        sx = cw / vp["size"][0] if vp["size"][0] else 1.0
        sy = ch / vp["size"][1] if vp["size"][1] else 1.0
        return int(round(cx + (x - vp["pos"][0]) * sx)), int(round(cy + (y - vp["pos"][1]) * sy))

    def place_main(self, x, y, w, h):
        """Přesune a zvětší hlavní okno (vnější rozměr ve fyzických pixelech)."""
        self.place_hwnd(self.main_hwnd(self.read()), x, y, w, h)

    def place_hwnd(self, hwnd, x, y, w, h):
        """Přesune a zvětší okno systému (i odpojený viewport ImGui; ImGui převezme velikost z platformy)."""
        system.move_resize(hwnd, x, y, w, h)
        self.settle(6)

    # -- popředí a bezpečnost --
    def ensure_foreground(self, hwnd=None):
        """Přenese popředí na okno TapeMZ; volá se jen po startu aplikace (jinak check_foreground())."""
        fg = system.foreground()
        if fg and self.our_hwnd(fg):
            return
        system.set_foreground(hwnd or self.main_hwnd(self.read()))
        time.sleep(0.15)
        fg = system.foreground()
        if not (fg and self.our_hwnd(fg)):
            raise UserActivity("foreground is not tapemz (hwnd %s)" % fg)

    def check_foreground(self):
        """Popředí musí patřit oknu TapeMZ; jinak uživatel přepnul aplikaci (Alt+Tab) a harness končí.

        Na rozdíl od ensure_foreground() si popředí nebere: to se smí jen při startu aplikace.
        """
        fg = self._foreground()
        if not (fg and self.our_hwnd(fg)):
            raise UserActivity("foreground is not tapemz (hwnd %s): user switched windows" % fg)

    def activate(self, win_name):
        """Aktivuje okno Windows viewportu okna ImGui (jako by na něj uživatel předtím klikl).

        Slouží k určení okna, které dostane klávesnici a do kterého míří akce aktivního okna
        (klávesy, Delete, zkratky). Klik do neaktivního okna ho nepotřebuje: backend ImGui
        nastavuje SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH na "1", takže SDL aplikaci doručí i klik,
        kterým se okno aktivuje (bug 2026-12-14-012 ve wontfix).
        Přepíná jen mezi okny TapeMZ: když popředí patří jiné aplikaci, skončí UserActivity.
        """
        self.check_foreground()
        hwnd = self.viewport_of_window(win_name, self.read())["hwnd"]
        if system.foreground() == hwnd:
            return
        system.set_foreground(hwnd)
        self.settle(4)
        if system.foreground() != hwnd:
            raise HarnessError("cannot activate window %r" % win_name)

    def foreign_window(self, timeout=15.0):
        """Počká, až popředí převezme jiný program (Průzkumník, prohlížeč), a vrátí (okno, titulek), nebo (0, "").

        Vstup se pak už posílat nedá (stráž by běh zastavila), scénář má jen přečíst stav a skončit.
        """
        end = time.time() + timeout
        while time.time() < end:
            fg = system.foreground()
            if fg and not self.our_hwnd(fg):
                time.sleep(1.0)  # titulek se doplní až po načtení
                fg = system.foreground()
                return fg, system.window_title(fg)
            time.sleep(0.1)
        return 0, ""

    @staticmethod
    def _check_cursor(expected):
        """Kurzor musí být nejvýš 3 px od místa, kam ho naposledy poslal harness; jinak jím pohnul uživatel.

        @raise UserActivity kurzor je jinde
        """
        cx, cy = cursor_pos()
        if abs(cx - expected[0]) > 3 or abs(cy - expected[1]) > 3:
            raise UserActivity("cursor moved by user (%d,%d) -> (%d,%d)" % (tuple(expected) + (cx, cy)))

    def guard(self):
        """Před každou akcí: popředí patří TapeMZ (nebere si ho), kurzor nepohnul uživatel, nic není drženo.

        Obyčejnou klávesu stisknutou uživatelem nepozná (jen modifikátory Ctrl, Shift, Alt a Win).
        """
        if self.last_cursor is not None:
            self._check_cursor(self.last_cursor)
        held = any_key_down()
        if held:
            raise UserActivity("modifier held: %s" % held)
        self.check_foreground()

    def check_under_cursor(self, x, y):
        """Těsně před stiskem: kurzor je na (x, y) a nejvyšší okno pod ním patří procesu TapeMZ.

        Popředí samo nestačí: část okna TapeMZ může překrývat cizí okno (oznámení, okno vždy nahoře)
        a klik by šel do něj.

        @raise UserActivity kurzor mezitím pohnul uživatel, nebo nad cílem leží cizí okno
        """
        self._check_cursor((x, y))
        hwnd = system.window_at(x, y)
        if not (hwnd and self.our_hwnd(hwnd)):
            raise UserActivity("window under (%d,%d) is not tapemz (hwnd %s)" % (x, y, hwnd))

    def wait_exit(self, timeout=15.0):
        """Počká, až aplikace sama skončí; vrací návratový kód, nebo None (běží dál)."""
        try:
            return self.proc.wait(timeout)
        except subprocess.TimeoutExpired:
            return None

    # -- hledání prvků --
    def items(self, label=None, win=None, regex=None, visible=True, s=None):
        s = s or self.read()
        out = []
        for it in s["items"]:
            if visible and not it["vis"]:
                continue
            if win is not None and not belongs(win, it["win"]):
                continue
            lab = it["label"]
            if label is not None and strip_id(lab) != label and lab != label:
                continue
            if regex is not None and not re.search(regex, lab):
                continue
            out.append(it)
        return out

    def find(self, label=None, win=None, regex=None, index=0, timeout=5.0, enabled=None):
        """Najde prvek podle popisku (viditelný text nebo syrový popisek s ##)."""
        end = time.time() + timeout
        while True:
            found = self.items(label, win, regex)
            if enabled is not None:
                found = [i for i in found if i["disabled"] != enabled]
            # sonda může jeden prvek hlásit dvakrát (ItemAdd i ItemInfo v obou cestách)
            uniq, seen = [], set()
            for i in found:
                if i["id"] not in seen and i["rect"][2] > i["rect"][0]:
                    seen.add(i["id"])
                    uniq.append(i)
            if len(uniq) > index:
                return uniq[index]
            if time.time() > end:
                raise HarnessError("item not found: label=%r win=%r regex=%r" % (label, win, regex))
            time.sleep(0.1)

    def texts(self, text=None, win=None, regex=None, visible=True, s=None):
        """Vykreslené texty (přesná shoda `text` nebo `regex`), volitelně jen v okně, jehož jméno obsahuje `win`."""
        s = s or self.read()
        out = []
        for t in s["texts"]:
            if visible and not t["vis"]:
                continue
            if win is not None and not belongs(win, t["win"]):
                continue
            if text is not None and t["t"] != text:
                continue
            if regex is not None and not re.search(regex, t["t"]):
                continue
            out.append(t)
        return out

    def find_text(self, text=None, win=None, regex=None, index=0, timeout=5.0):
        end = time.time() + timeout
        while True:
            found = self.texts(text, win, regex)
            if len(found) > index:
                return found[index]
            if time.time() > end:
                raise HarnessError("text not found: %r win=%r regex=%r" % (text, win, regex))
            time.sleep(0.1)

    def text_window(self, t):
        """Jméno okna pro převod souřadnic textu (popředí viewportu -> hlavní okno viewportu)."""
        w = t["win"]
        if w.startswith("##fg_") or w.startswith("##bg_"):
            vid = int(w[5:])
            for win in self.state["windows"]:
                if win["viewport"] == vid and not win["child"]:
                    return win["name"]
        return w

    def click_text(self, text=None, win=None, regex=None, index=0, button="left", double=False, mods=(),
                   settle=4, dx=0.5, dy=0.5):
        """Klikne na vykreslený text (jak ho vidí uživatel)."""
        t = self.find_text(text, win, regex, index)
        r = t["rect"]
        vp = self.viewport_of_window(self.text_window(t))
        x, y = self.to_screen(r[0] + (r[2] - r[0]) * dx, r[1] + (r[3] - r[1]) * dy, vp)
        self.click_xy(x, y, button, double, mods)
        if settle:
            self.settle(settle)
        return t

    def center_text(self, t, dx=0.5, dy=0.5):
        """Bod obrazovky uvnitř vykresleného textu."""
        r = t["rect"]
        vp = self.viewport_of_window(self.text_window(t))
        return self.to_screen(r[0] + (r[2] - r[0]) * dx, r[1] + (r[3] - r[1]) * dy, vp)

    def has_text(self, text=None, win=None, regex=None, s=None):
        return bool(self.texts(text, win, regex, s=s))

    def exists(self, label=None, win=None, regex=None):
        return bool(self.items(label, win, regex))

    def center(self, it, dx=0.5, dy=0.5):
        r = it["rect"]
        vp = self.viewport_of_window(it["win"])
        return self.to_screen(r[0] + (r[2] - r[0]) * dx, r[1] + (r[3] - r[1]) * dy, vp)

    # -- myš --
    def move(self, x, y, steps=8):
        """Plynulý přesun kurzoru (po krocích jako skutečná myš) a dorovnání o 1 px na cíli.

        Jeden skok přes hranici oken nestačí: ImGui (SDL3) přepne viewport pod myší až
        v dalším snímku a stisk ve stejném snímku by netrefil žádný prvek.
        """
        sx, sy = self.last_cursor if self.last_cursor else cursor_pos()
        for k in range(1, steps + 1):
            _send([_mouse_input(int(sx + (x - sx) * k / steps), int(sy + (y - sy) * k / steps), 0)])
            time.sleep(0.01)
        _send([_mouse_input(x + 1, y, 0)])
        time.sleep(0.02)
        _send([_mouse_input(x, y, 0)])
        self.last_cursor = (x, y)
        time.sleep(0.05)

    @staticmethod
    def _release(mods=(), mouse=False):
        """Pustí modifikátory (a levé tlačítko myši); volá se ve finally, aby po výjimce nic nezůstalo stisknuté."""
        try:
            seq = [_key_input(m, True) for m in reversed(mods)]
            if mouse:
                seq.append(_mouse_input(*cursor_pos(), MOUSEEVENTF_LEFTUP))  # na místě kurzoru, bez skoku
            if seq:
                _send(seq)
        except Exception:  # noqa: BLE001 - úklid nesmí zakrýt původní výjimku
            pass

    def click_xy(self, x, y, button="left", double=False, mods=()):
        self.guard()
        self.move(x, y)
        time.sleep(0.08)
        self.check_foreground()
        self.check_under_cursor(x, y)
        down, up = ((MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_LEFTUP) if button == "left"
                    else (MOUSEEVENTF_RIGHTDOWN, MOUSEEVENTF_RIGHTUP))
        seq = [_key_input(m, False) for m in mods]
        seq += [_mouse_input(x, y, down), _mouse_input(x, y, up)]
        if double:
            seq += [_mouse_input(x, y, down), _mouse_input(x, y, up)]
        seq += [_key_input(m, True) for m in reversed(mods)]
        try:
            if mods:
                _send(seq[:len(mods)])
                time.sleep(0.05)
                _send(seq[len(mods):-len(mods)])
                time.sleep(0.05)
                _send(seq[-len(mods):])
            else:
                _send(seq)
        except BaseException:
            self._release(mods)
            raise
        self.last_cursor = (x, y)

    def double_click_slow(self, x, y, gap=0.15):
        """Dva samostatné kliky na místě s prodlevou `gap` s (dvojklik člověka, mezi kliky proběhnou snímky).

        click_xy(double=True) pošle oba kliky naráz, aplikace mezi nimi nic nenakreslí. Před druhým stiskem
        se znovu kontroluje kurzor, popředí i okno pod kurzorem. Nečeká na snímky: první klik smí okno zavřít.
        """
        self.click_xy(x, y)
        time.sleep(gap)
        self.check_foreground()
        self.check_under_cursor(x, y)
        _send([_mouse_input(x, y, MOUSEEVENTF_LEFTDOWN), _mouse_input(x, y, MOUSEEVENTF_LEFTUP)])

    def click(self, label=None, win=None, regex=None, index=0, button="left", double=False, mods=(),
              settle=4, dx=0.5, dy=0.5):
        it = self.find(label, win, regex, index)
        if it["disabled"]:
            raise HarnessError("item disabled: %r" % it["label"])
        x, y = self.center(it, dx, dy)
        self.click_xy(x, y, button, double, mods)
        if settle:
            self.settle(settle)
        return it

    def drag_xy(self, x0, y0, x1, y1, mods=(), steps=20, hold=0.25, before_drop=None):
        """Tah levým tlačítkem z (x0, y0) do (x1, y1) s volitelně drženými modifikátory.

        `before_drop` je funkce bez parametrů, zavolá se nad cílem před puštěním tlačítka. Kurzorem hýbat nesmí.

        Během tahu se po stisku a po každém kroku kontroluje kurzor: pohne-li jím uživatel, tah se přeruší
        (UserActivity). Tlačítko a modifikátory se pak pustí na místě kurzoru, takže puštění
        může skončit v cizím místě okna; je to menší zlo než nechat tlačítko stisknuté.
        """
        self.guard()
        self.move(x0, y0)
        time.sleep(0.1)
        self.check_foreground()
        self.check_under_cursor(x0, y0)
        done = False
        try:
            if mods:
                _send([_key_input(m, False) for m in mods])
            _send([_mouse_input(x0, y0, MOUSEEVENTF_LEFTDOWN)])
            time.sleep(hold)
            self._check_cursor((x0, y0))  # pohyb během prodlevy po stisku by první krok přepsal
            for k in range(1, steps + 1):
                x = int(x0 + (x1 - x0) * k / steps)
                y = int(y0 + (y1 - y0) * k / steps)
                _send([_mouse_input(x, y, 0)])
                time.sleep(0.03)
                self._check_cursor((x, y))
            time.sleep(hold)
            if before_drop:
                before_drop()
            self._check_cursor((x1, y1))
            _send([_mouse_input(x1, y1, MOUSEEVENTF_LEFTUP)])
            if mods:
                time.sleep(0.05)
                _send([_key_input(m, True) for m in reversed(mods)])
            done = True
        finally:
            if not done:
                self._release(mods, mouse=True)
        self.last_cursor = (x1, y1)

    def wheel(self, x, y, clicks):
        self.guard()
        self.move(x, y)
        self.check_foreground()
        self.check_under_cursor(x, y)
        _send([system._wheel_input(x, y, clicks)])
        self.last_cursor = (x, y)

    # -- klávesnice --
    def key(self, name, mods=(), settle=3):
        """Stisk klávesy se modifikátory (jména z SC: 'ctrl', 'shift', 'alt', 'altgr', ...)."""
        self.guard()
        seq = [_key_input(m, False) for m in mods] + [_key_input(name, False), _key_input(name, True)]
        seq += [_key_input(m, True) for m in reversed(mods)]
        try:
            for i in seq:
                _send([i])
                time.sleep(0.03)
        except BaseException:
            self._release(mods)
            raise
        if settle:
            self.settle(settle)

    def type_text(self, text, settle=3):
        """Napíše text jako znaky Unicode, nezávisle na rozložení klávesnice.

        Stráž se volá před každým znakem: po přepnutí okna nebo pohybu myší psaní skončí
        (UserActivity) a zbytek textu nejde do cizí aplikace.
        """
        for ch in text:
            self.guard()
            for i in system._char_inputs(ch):
                _send([i])
            time.sleep(0.02)
        if settle:
            self.settle(settle)

    def input_text(self):
        """Rozepsaný text aktivního textového pole, nebo None."""
        return self.read()["io"]["input_text"]

    def tooltip(self, x, y, timeout=3.0):
        """Najede kurzorem na bod, počká na bublinu a vrátí její texty ([] = bublina se neukázala). Neklikne."""
        self.guard()
        self.move(x, y)
        end = time.time() + timeout
        while time.time() < end:
            s = self.read()
            tip = [w["name"] for w in s["windows"] if w["name"].startswith("##Tooltip")]
            t = [t["t"] for t in s["texts"] if t["win"] in tip and t["vis"]]
            if t:
                return t
            time.sleep(0.1)
        return []

    # -- snímky --
    def shot(self, name, win=None):
        """Snímek okna (viewportu) TapeMZ; vrací cestu k PNG."""
        s = self.read()
        vp = self.viewport_of_window(win, s) if win else s["viewports"][0]
        cx, cy, cw, ch = self.client_origin(vp["hwnd"])
        img = system.grab(cx, cy, cw, ch)
        self.shot_no += 1
        path = os.path.join(self.shots, self.tag + "%03d-%s.png" % (self.shot_no, name))
        img.save(path)
        return path

    def shot_all(self, name):
        """Snímky všech viewportů s HWND (hlavní i odpojená okna)."""
        s = self.read()
        out = []
        for i, vp in enumerate(v for v in s["viewports"] if v["hwnd"]):
            cx, cy, cw, ch = self.client_origin(vp["hwnd"])
            if cw <= 0 or ch <= 0:
                continue
            img = system.grab(cx, cy, cw, ch)
            self.shot_no += 1
            path = os.path.join(self.shots, self.tag + "%03d-%s-vp%d.png" % (self.shot_no, name, i))
            img.save(path)
            out.append(path)
        return out

    def log(self, msg):
        line = time.strftime("%H:%M:%S ") + msg
        self.log_lines.append(line)
        with open(os.path.join(self.work, "harness.log"), "a", encoding="utf-8") as f:
            f.write(line + "\n")

"""Společné kroky scénářů: tlačítka, dialogy, nabídky, záznamy a prohlížeč souborů.

Vstup jde vždy přes metody clickapp.App, které před každou akcí kontrolují kurzor a okno v popředí.
"""
import re
import time

import clickapp
import tapes

MAIN = "TapeMZ!"
RECORDS = "/records_"


# --- tlačítka ----------------------------------------------------------------

def _inside(text, item):
    """Střed textu leží v obdélníku prvku (popisek tlačítka uikit sonda u prvku nemá, jen jako text)."""
    t, r = text["rect"], item["rect"]
    x, y = (t[0] + t[2]) / 2, (t[1] + t[3]) / 2
    return r[0] <= x <= r[2] and r[1] <= y <= r[3]


def _item_under(s, text):
    """Nejmenší prvek okna textu, ve kterém text leží, nebo None."""
    it = [i for i in s["items"] if i["win"] == text["win"] and i["rect"][2] > i["rect"][0] and _inside(text, i)]
    return min(it, key=lambda i: (i["rect"][2] - i["rect"][0]) * (i["rect"][3] - i["rect"][1])) if it else None


def button(a, label, win, s=None):
    """(text, prvek) tlačítka s popiskem `label` v okně `win`, nebo (None, None)."""
    s = s or a.read()
    for t in a.texts(label, win=win, s=s):
        it = _item_under(s, t)
        if it:
            return t, it
    return None, None


def enabled(a, label, win):
    """Tlačítko je vidět a není zakázané."""
    _, it = button(a, label, win)
    return it is not None and not it["disabled"]


def press(ctx, label, win, timeout=3.0, settle=6):
    """Počká, až bude tlačítko povolené, a klikne na něj. settle=0, když klik může ukončit aplikaci."""
    a = ctx.app
    end = time.time() + timeout
    while not enabled(a, label, win):
        if time.time() > end:
            raise clickapp.HarnessError("button %r in %r is missing or disabled" % (label, win))
        time.sleep(0.05)
    t, _ = button(a, label, win)
    a.click_xy(*a.center_text(t))
    if settle:
        a.settle(settle)


def focused(a, win):
    """Popisek tlačítka okna `win`, na kterém stojí fokus klávesnice, nebo None."""
    s = a.read()
    nav = s["io"]["nav_id"]
    it = next((i for i in s["items"] if i["id"] == nav and win in i["win"]), None) if nav else None
    if it is None:
        return None
    t = [x["t"] for x in s["texts"] if x["win"] == it["win"] and _inside(x, it)]
    return t[0] if t else None


def focus_button(ctx, label, win, key="right", limit=4):
    """Přesune fokus klávesou `key` na tlačítko; vrací počet stisků, nebo None, když tam fokus nedojde."""
    a = ctx.app
    for n in range(limit + 1):
        if focused(a, win) == label:
            return n
        if n < limit:
            a.key(key, settle=3)
    return None


# --- dialogy -----------------------------------------------------------------

def modals(a, s=None):
    """[(jméno okna, texty)] otevřených modálů."""
    s = s or a.read()
    return [(w["name"], [t["t"] for t in s["texts"] if w["name"] in t["win"] and t["vis"]])
            for w in s["windows"] if w["modal"]]


def wait_modal(ctx, part, timeout=6.0):
    """Počká na modál, jehož jméno obsahuje `part` (stálé ID za "###"); vrací (jméno, texty), nebo (None, [])."""
    a = ctx.app
    end = time.time() + timeout
    while True:
        m = next((x for x in modals(a) if part in x[0]), None)
        if m and m[1]:
            a.settle(3)  # fokus výchozího tlačítka a konečná poloha
            return next((x for x in modals(a) if part in x[0]), m)
        if time.time() > end:
            return None, []
        time.sleep(0.05)


def wait_names(path, expected, timeout=5.0):
    """Počká, až bude mít soubor pásky očekávaná jména (zápis běží na pozadí); vrací poslední přečtená."""
    end = time.time() + timeout
    while True:
        got = tapes.names(path)
        if got == expected or time.time() > end:
            return got
        time.sleep(0.05)


def failure(ctx, title, timeout=6.0):
    """Počká na chybové okno programu s daným titulkem; vrací jeho texty, nebo prázdný seznam."""
    return wait_modal(ctx, title, timeout)[1]


def status(a, text, win=MAIN, timeout=5.0):
    """Počká, až stavový řádek okna ukáže `text`; vrací True, když ho ukázal."""
    end = time.time() + timeout
    while True:
        if any(text in x["t"] and "/status" in x["win"] for x in a.texts(win=win)):
            return True
        if time.time() > end:
            return False
        time.sleep(0.05)


def no_modal(ctx, what):
    """PASS, když není otevřený žádný modál."""
    m = modals(ctx.app)
    return ctx.check(not m, "%s: no dialog is open (%s)" % (what, [x[0] for x in m]))


def wait_gone(ctx, part, timeout=5.0):
    """Počká, až modál zmizí; vrací True, když zmizel."""
    end = time.time() + timeout
    while any(part in x[0] for x in modals(ctx.app)):
        if time.time() > end:
            return False
        time.sleep(0.05)
    return True


# --- okna a nabídky ----------------------------------------------------------

def menu(ctx, win, *path, settle=6):
    """Nabídka okna: menu(ctx, MAIN, "File", "Save As...")."""
    a = ctx.app
    a.click_text(path[0], win=win)
    for p in path[1:-1]:
        a.click_text(p, win="###Menu")
    a.click_text(path[-1], win="###Menu", settle=settle)


def window_open(a, win):
    """Okno ImGui (bez podoken) s danou částí jména existuje."""
    return any(win in w["name"] and not w["child"] for w in a.read()["windows"])


def close_x(ctx, win, settle=6):
    """Křížek v titulku odpojeného pásky (ImGui, bez popisku): prvek okna v pravém horním rohu."""
    a = ctx.app
    s = a.read()
    w = next(x for x in s["windows"] if win in x["name"] and not x["child"])
    right, top = w["pos"][0] + w["size"][0], w["pos"][1]
    it = [i for i in s["items"] if i["win"] == w["name"] and i["rect"][0] > right - 90 and i["rect"][1] < top + 60
          and 0 < i["rect"][2] - i["rect"][0] < 60]
    if not it:
        raise clickapp.HarnessError("close button of %r not found" % win)
    a.click_xy(*a.center(min(it, key=lambda i: i["rect"][1])))
    if settle:
        a.settle(settle)



def detached(a, s=None):
    """Jména samostatných oken (bez hlavního), seřazená podle čísla okna."""
    s = s or a.read()
    out = {w["name"] for w in s["windows"] if "###tapemz-" in w["name"] and not w["child"]}
    return sorted((re.search(r"###tapemz-\d+", n).group(0) for n in out), key=lambda n: int(n.rsplit("-", 1)[1]))


def new_window(ctx):
    """Ctrl+N; vrací stálou část jména nového okna."""
    a = ctx.app
    before = set(detached(a))
    a.key("n", mods=("ctrl",), settle=12)
    return next(w for w in detached(a) if w not in before)


# --- záznamy -----------------------------------------------------------------

def rows(a, win=MAIN, s=None):
    """Řádky tabulky záznamů okna shora dolů (prvky Selectable s číslem záznamu)."""
    s = s or a.read()
    out = [i for i in s["items"] if clickapp.belongs(win, i["win"]) and RECORDS in i["win"] and i["vis"] and
           re.fullmatch(r"\d+", clickapp.strip_id(i["label"])) and i["rect"][2] - i["rect"][0] > 200]
    return sorted(out, key=lambda i: i["rect"][1])


def click_row(ctx, number, win=MAIN, dx=0.25, dy=0.5, **kw):
    """Klikne na řádek záznamu (od 1)."""
    a = ctx.app
    r = rows(a, win)[number - 1]
    a.click_xy(*a.center(r, dx, dy), **kw)
    a.settle(5)


def selected(a, win=MAIN):
    """Nadpis detailu vybraného záznamu ("ENTRY 2"), nebo None."""
    t = a.texts(win=win, regex=r"^ENTRY \d+$")
    return t[0]["t"] if t else None


def dirty(a, win=MAIN):
    """Okno má neuložené změny: tlačítko Save v liště je povolené."""
    return enabled(a, "Save", win)


# --- prohlížeč souborů -------------------------------------------------------

def browser(a, timeout=3.0):
    """Jméno okna prohlížeče souborů (bez dotazu na přepis), nebo None."""
    end = time.time() + timeout
    while True:
        w = next((x[0] for x in modals(a) if "##tape" in x[0] and "OverWrite" not in x[0]), None)
        if w or time.time() > end:
            return w
        time.sleep(0.05)

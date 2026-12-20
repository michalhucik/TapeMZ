"""Úpravy bajtů přímo v Hexdumpu: psaní číslic a znaků, zámky, zápis, dotazy a hledání.

Páska je MZT se třemi programy, první má hlavičku na 0 a tělo na 128 (hodnoty 00 07 0E 15 ...).
"""
import sys

import runner
import tapes
from scen_core import UNSAVED, start
from steps import *

VIEW = "/view"          # okno panelu; popisek Edit má i navigace vlevo
BYTES = "Unwritten bytes"
HINT = "Type hex digits"
BODY = 128
PENCIL, CHECK = "\ue1f9", "\ue06c"  # ikony tlačítek Edit a Write


def content(ctx):
    """Bajty souboru pásky na disku."""
    with open(ctx.tape, "rb") as f:
        return f.read()


def wait_bytes(ctx, at, expected, timeout=5.0):
    """Počká, až soubor na pozici `at` obsahuje `expected`; vrací, co v něm je."""
    end = time.time() + timeout
    while True:
        got = content(ctx)[at:at + len(expected)]
        if got == expected or time.time() > end:
            return got
        time.sleep(0.05)


def cell(a, offset, index):
    """Text bajtu v řádku s daným offsetem: index od nuly v šestnáctkové části."""
    s = a.read()
    row = a.texts("%08X" % offset, win=VIEW, s=s)[0]
    line = [t for t in a.texts(win=VIEW, regex=r"^[0-9A-F]{2}$", s=s) if abs(t["rect"][1] - row["rect"][1]) < 4]
    return sorted(line, key=lambda t: t["rect"][0])[index]


def goto(ctx, offset):
    """Přesune kurzor na absolutní offset přes Ctrl+G."""
    a = ctx.app
    a.key("g", mods=("ctrl",), settle=4)
    a.type_text("%X" % offset)
    a.key("enter", settle=6)


def edit(ctx, offset=BODY, **kw):
    """Otevře Hexdump, postaví kurzor na offset a tlačítkem Edit zapne úpravy; vrací App."""
    a = start(ctx, **kw)
    a.key("5", mods=("ctrl",), settle=8)
    goto(ctx, offset)
    press(ctx, "Edit", VIEW)
    ctx.check(enabled(a, "Revert", VIEW) is False and a.has_text("Revert", win=VIEW), "Edit turns editing on")
    return a


def scen_hex_write(ctx):
    """Číslice přepíšou bajty ve výpisu, do pásky je dá až Ctrl+Enter jako jeden krok, uloží je Ctrl+S."""
    a = edit(ctx)
    before = content(ctx)
    ctx.check(not enabled(a, "Write", VIEW) and not a.has_text("Modified"), "nothing to write yet")
    a.type_text("a5B6")
    ctx.check(cell(a, 0x80, 0)["t"] == "A5" and cell(a, 0x80, 1)["t"] == "B6", "the listing shows the typed bytes")
    ctx.check(a.has_text("Modified") and enabled(a, "Write", VIEW), "the change is announced")
    a.shot_all("typed")
    a.key("enter", mods=("ctrl",), settle=10)
    ctx.check(not a.has_text("Modified") and a.has_text(regex=HINT), "Ctrl+Enter writes and keeps editing")
    ctx.check(status(a, "Edit"), "the status bar reports the edit")
    ctx.check(dirty(a) and content(ctx) == before, "the tape is changed, the file is not")
    a.type_text("77")
    ctx.check(cell(a, 0x80, 2)["t"] == "77", "the cursor stays behind the last typed byte")
    press(ctx, "Revert", VIEW)
    ctx.check(cell(a, 0x80, 2)["t"] == "0E" and not a.has_text("Modified"), "Revert returns the byte")
    a.key("s", mods=("ctrl",), settle=10)
    got = wait_bytes(ctx, BODY, b"\xa5\xb6\x0e")
    ctx.check(got == b"\xa5\xb6\x0e" and len(content(ctx)) == len(before), "Ctrl+S saves the bytes (%s)" % got.hex())
    a.key("z", mods=("ctrl",), settle=10)
    ctx.check(cell(a, 0x80, 0)["t"] == "00" and cell(a, 0x80, 1)["t"] == "07", "one Undo returns both bytes")
    a.key("esc", settle=6)
    ctx.check(not a.has_text(regex=HINT), "Esc ends editing")


def scen_hex_text(ctx):
    """Po Tab se píší znaky i s mezerou, kterou si nevezme Play; znak mimo sadu program vysvětlí."""
    a = edit(ctx)
    a.key("tab", settle=6)
    a.type_text("Hi b")
    ctx.check([cell(a, 0x80, i)["t"] for i in range(4)] == ["48", "69", "20", "62"], "characters are written")
    ctx.check(not a.has_text("Signal analysis") and a.has_text(regex=HINT), "space does not leave the listing")
    a.shot_all("text")
    a.type_text("\u00e9")
    ctx.check(a.has_text(regex=r"is not in the ASCII set"), "an unknown character is explained")
    ctx.check(cell(a, 0x80, 4)["t"] == "1C", "and nothing is written")
    a.key("tab", settle=6)
    a.type_text("41")
    ctx.check(cell(a, 0x80, 4)["t"] == "41", "Tab returns to hex digits")
    press(ctx, "Write", VIEW, settle=10)
    a.key("s", mods=("ctrl",), settle=10)
    got = wait_bytes(ctx, BODY, b"Hi bA")
    ctx.check(got == b"Hi bA", "Write and Ctrl+S save them (%s)" % got)


def scen_hex_locked(ctx):
    """Hlavička programu je zamčená s důvodem, klik do znaků přepne sloupec, psaní přejde přes konec řádku."""
    a = edit(ctx, offset=1)
    a.type_text("5")
    ctx.check(a.has_text(regex="Headers and block parameters are changed in Edit"), "typing into the header explains why not")
    ctx.check(not a.has_text("Modified"), "the header is not changed")
    a.shot_all("locked")
    t = cell(a, 0x80, 15)
    a.click_xy(*a.center_text(t))
    a.settle(5)
    a.type_text("1234")
    ctx.check(cell(a, 0x80, 15)["t"] == "12" and cell(a, 0x90, 0)["t"] == "34", "typing continues on the next row")
    a.key("left", settle=4)
    a.type_text("9")
    ctx.check(cell(a, 0x90, 0)["t"] == "94", "an arrow returns to the first digit")


def scen_hex_leave(ctx):
    """Odchod z Hexdumpu i Esc se ptají: Cancel zůstane, Discard zahodí, Write zapíše a pokračuje."""
    a = edit(ctx)
    for choice, left in (("Cancel", False), ("Discard", True), ("Write", True)):
        if not a.has_text(regex=HINT):
            a.key("5", mods=("ctrl",), settle=8)
            goto(ctx, BODY)
            press(ctx, "Edit", VIEW)
        if not a.has_text("Modified"):
            a.type_text("EE")
        a.key("2", mods=("ctrl",), settle=6)
        m, t = wait_modal(ctx, BYTES)
        ctx.check(m is not None, "leaving asks (%s)" % t)
        if m is None:
            return
        a.shot_all("leave-" + choice)
        press(ctx, choice, BYTES, settle=12)
        ctx.check((len(rows(a)) == 3) == left, "%s %s" % (choice, "opens Records" if left else "stays in Hexdump"))
        if not left:
            ctx.check(a.has_text("Modified") and cell(a, 0x80, 0)["t"] == "EE", "Cancel keeps the bytes")
        else:
            ctx.check(dirty(a) == (choice == "Write"), "%s: the tape is %s" % (choice, "changed" if choice == "Write" else "unchanged"))
    a.key("5", mods=("ctrl",), settle=8)
    goto(ctx, BODY + 1)
    press(ctx, "Edit", VIEW)
    a.type_text("DD")
    a.key("esc", settle=6)
    m, t = wait_modal(ctx, BYTES)
    ctx.check(m is not None, "Esc with changes asks (%s)" % t)
    press(ctx, "Discard", BYTES, settle=10)
    ctx.check(not a.has_text(regex=HINT) and cell(a, 0x80, 1)["t"] == "07", "Discard ends editing")


def scen_hex_unwritten(ctx):
    """Ctrl+S a ukončení změněné bajty nejdřív zapíšou, Undo se zeptá, než je zahodí."""
    a = edit(ctx)
    a.type_text("11")
    a.key("s", mods=("ctrl",), settle=10)
    no_modal(ctx, "Ctrl+S")
    got = wait_bytes(ctx, BODY, b"\x11\x07")
    ctx.check(got == b"\x11\x07", "Ctrl+S writes and saves (%s)" % got.hex())
    ctx.check(a.has_text(regex=HINT) and not dirty(a), "editing continues on a saved tape")
    a.type_text("22")
    a.key("z", mods=("ctrl",), settle=8)
    m, t = wait_modal(ctx, BYTES)
    ctx.check(m is not None, "Undo asks (%s)" % t)
    a.key("esc", settle=8)
    ctx.check(cell(a, 0x80, 1)["t"] == "22" and cell(a, 0x80, 0)["t"] == "11", "Cancel keeps the bytes and the tape")
    a.key("q", mods=("ctrl",), settle=0)
    m, t = wait_modal(ctx, UNSAVED)
    ctx.check(m is not None and "demo.mzt" in " ".join(t), "exit lists the tape (%s)" % t)
    press(ctx, "Save All", UNSAVED, settle=0)
    ctx.check(a.wait_exit() == 0, "Save All exits")
    got = wait_bytes(ctx, BODY, b"\x11\x22")
    ctx.check(got == b"\x11\x22", "the bytes are saved (%s)" % got.hex())


def scen_hex_close(ctx):
    """Ctrl+W se změněnými bajty: dotaz je zmíní, Save je zapíše, uloží a pásku zavře."""
    a = edit(ctx)
    a.type_text("C3")
    a.key("w", mods=("ctrl",), settle=8)
    m, t = wait_modal(ctx, UNSAVED)
    ctx.check(m is not None and "Hexdump" in " ".join(t), "the question mentions the bytes (%s)" % t)
    press(ctx, "Save", UNSAVED, settle=15)
    got = wait_bytes(ctx, BODY, b"\xc3\x07")
    ctx.check(got == b"\xc3\x07" and not modals(a), "Save writes, saves and closes (%s)" % got.hex())


def scen_hex_find(ctx):
    """Ctrl+F otevře řádek hledání, F3 pokračuje, Esc ho zavře a vzor nechá; hledá se i ve změněných bajtech."""
    a = edit(ctx)
    a.type_text("FEED")
    a.key("f", mods=("ctrl",), settle=6)
    a.type_text("FE ED")
    a.key("enter", settle=8)
    ctx.check(not a.has_text("No match in this range."), "changed bytes are found")
    a.shot_all("find")
    a.key("f", mods=("ctrl",), settle=6)
    a.key("esc", settle=6)
    ctx.check(not a.has_text("Sharp EU") and a.has_text("Modified") and not modals(a), "Esc closes only the search row")
    a.key("f3", settle=6)
    ctx.check(not a.has_text("No match in this range."), "F3 uses the kept pattern")


def scen_hex_narrow(ctx):
    """Úzké německé okno: lišta se zalomí, zápis zůstane dostupný myší a délka řádku se přizpůsobí."""
    a = start(ctx, conf="language=de\n")
    a.place_main(40, 40, 760, 620)
    a.key("5", mods=("ctrl",), settle=10)
    goto(ctx, BODY)
    ctx.check(a.has_text("Auswahl", win=VIEW), "the interface is German")
    a.shot_all("narrow")
    press(ctx, PENCIL, VIEW)  # bez místa mají tlačítka jen ikonu
    a.type_text("A5")
    ctx.check(cell(a, 0x80, 0)["t"] == "A5", "typing works in a narrow window")
    a.shot_all("narrow-edit")
    s = a.read()
    view = next(w for w in s["windows"] if w["name"].split("/")[-1].startswith("view_"))
    right = view["pos"][0] + view["size"][0]
    wide = [i["label"] for i in a.items(win=VIEW, s=s) if i["rect"][2] > right + 1]
    ctx.check(not wide, "nothing sticks out on the right (%s)" % wide)
    press(ctx, CHECK, VIEW, settle=10)
    a.key("s", mods=("ctrl",), settle=10)
    got = wait_bytes(ctx, BODY, b"\xa5\x07")
    ctx.check(got == b"\xa5\x07", "Write and Ctrl+S save the byte (%s)" % got.hex())


if __name__ == "__main__":
    L = [(k[5:], v) for k, v in list(globals().items()) if k.startswith("scen_") and callable(v)]
    runner.run(L, sys.argv[1], sys.argv[2:])

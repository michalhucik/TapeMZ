"""Rozepsané hodnoty v panelu Edit: zavření, ukončení, uložení, výběr jiné položky a vrácení změn je nesmí tiše zahodit."""
import os
import sys

import runner
import tapes
from scen_core import UNSAVED, start, two
from steps import *

DRAFT = "Unapplied values"  # název dotazu i upozornění v panelu Edit; obsah vstupních polí sonda nehlásí


def type_name(ctx, number, name, win=MAIN):
    """Vybere řádek, v panelu Edit zapne Replace name a přepíše jméno bez stisku Apply."""
    a = ctx.app
    a.key("2", mods=("ctrl",), settle=6)
    click_row(ctx, number, win)
    a.key("6", mods=("ctrl",), settle=10)
    if not a.has_text("Original name bytes", win=win):
        a.click_text("Replace name", win=win, settle=8)
    a.click("##Name (16 bytes)", win=win, settle=4)
    a.key("a", mods=("ctrl",))
    a.type_text(name)
    a.settle(4)


def draft(ctx, number=2, name="NOVE"):
    """Spustí program a rozepíše nové jméno jedné položky; vrací App."""
    a = start(ctx)
    type_name(ctx, number, name)
    return a


def scen_unapplied_close(ctx):
    """Ctrl+W s rozepsaným jménem se zeptá, Save ho použije a uloží."""
    a = draft(ctx)
    a.key("w", mods=("ctrl",), settle=8)
    m, t = wait_modal(ctx, UNSAVED)
    ctx.check(m is not None, "Ctrl+W with an unapplied name asks (%s)" % t)
    ctx.check("not applied" in " ".join(t), "the question mentions the unapplied values (%s)" % t)
    a.key("esc", settle=8)
    ctx.check(a.has_text(DRAFT) and tapes.names(ctx.tape) == ["ALFA", "BETA", "GAMA"], "Cancel keeps the draft")
    a.key("w", mods=("ctrl",), settle=8)
    wait_modal(ctx, UNSAVED)
    press(ctx, "Save", UNSAVED, settle=15)
    names = wait_names(ctx.tape, ["ALFA", "NOVE", "GAMA"])
    ctx.check(names == ["ALFA", "NOVE", "GAMA"], "Save applies and saves (%s)" % names)
    ctx.check(not rows(a) and not modals(a), "the tape is closed")


def scen_unapplied_exit(ctx):
    """Ctrl+Q: páska s rozepsaným jménem je v seznamu, Cancel nic nezahodí, Save All ji uloží i s ním."""
    a = draft(ctx)
    a.key("q", mods=("ctrl",), settle=0)
    m, t = wait_modal(ctx, UNSAVED)
    ctx.check(m is not None and "demo.mzt" in " ".join(t), "exit lists the tape (%s)" % t)
    a.key("esc", settle=10)
    ctx.check(a.alive() and a.has_text(DRAFT), "Cancel keeps the draft")
    a.key("q", mods=("ctrl",), settle=0)
    wait_modal(ctx, UNSAVED)
    press(ctx, "Save All", UNSAVED, settle=0)
    ctx.check(a.wait_exit() == 0, "Save All exits")
    names = wait_names(ctx.tape, ["ALFA", "NOVE", "GAMA"])
    ctx.check(names == ["ALFA", "NOVE", "GAMA"], "the typed name is saved (%s)" % names)


def scen_unapplied_invalid(ctx):
    """Hodnotu, kterou nejde použít, Save All neuloží ani nezahodí: ukončení se zruší a Edit ukáže důvod."""
    a = draft(ctx, name="TOOLONGNAMEFORTHISFIELD")
    a.key("q", mods=("ctrl",), settle=0)
    wait_modal(ctx, UNSAVED)
    press(ctx, "Save All", UNSAVED, settle=15)
    ctx.check(a.alive() and not modals(a), "the exit is cancelled (%s)" % [m[0] for m in modals(a)])
    ctx.check(a.has_text(DRAFT), "the typed name is still there")
    ctx.check(a.has_text(regex="cannot be applied"), "Edit explains why")
    a.shot_all("invalid")
    ctx.check(tapes.names(ctx.tape) == ["ALFA", "BETA", "GAMA"], "the file is unchanged")


def scen_unapplied_save(ctx):
    """Ctrl+S rozepsané jméno použije a uloží, ne že ho tiše vynechá."""
    a = draft(ctx)
    a.key("s", mods=("ctrl",), settle=10)
    no_modal(ctx, "Ctrl+S")
    names = wait_names(ctx.tape, ["ALFA", "NOVE", "GAMA"])
    ctx.check(names == ["ALFA", "NOVE", "GAMA"], "the typed name is saved (%s)" % names)


def scen_unapplied_select(ctx):
    """Otevření jiné položky v Edit se zeptá; Cancel se vrátí k rozepsané, Discard ji zahodí, Apply použije."""
    a = draft(ctx)
    for choice in ("Cancel", "Discard", "Apply"):
        if choice == "Apply":
            type_name(ctx, 2, "NOVE")
        a.key("2", mods=("ctrl",), settle=6)
        click_row(ctx, 3)
        a.key("6", mods=("ctrl",), settle=10)
        m, t = wait_modal(ctx, DRAFT)
        ctx.check(m is not None, "opening another entry asks (%s)" % t)
        if m is None:
            return
        press(ctx, choice, DRAFT, settle=12)
        a.key("2", mods=("ctrl",), settle=6)
        want = "ENTRY 2" if choice == "Cancel" else "ENTRY 3"
        ctx.check(selected(a) == want, "%s selects %s (%s)" % (choice, want, selected(a)))
        ctx.check(dirty(a) == (choice != "Discard"), "%s: the tape is marked as %s" % (choice, "changed" if choice != "Discard" else "unchanged"))
    a.key("s", mods=("ctrl",), settle=10)
    names = wait_names(ctx.tape, ["ALFA", "NOVE", "GAMA"])
    ctx.check(names == ["ALFA", "NOVE", "GAMA"], "Apply changed the edited entry (%s)" % names)


def scen_unapplied_undo(ctx):
    """Odebrání a vrácení změny se zeptá, než rozepsané jméno zahodí."""
    a = start(ctx)
    click_row(ctx, 3)
    a.key("delete", settle=8)
    focus_button(ctx, "Remove", "Remove selected entries?")
    a.key("enter", settle=10)
    type_name(ctx, 1, "NOVE")
    a.key("2", mods=("ctrl",), settle=8)
    a.key("z", mods=("ctrl",), settle=10)
    m, t = wait_modal(ctx, DRAFT)
    ctx.check(m is not None, "Undo asks (%s)" % t)
    if m is None:
        return
    a.key("esc", settle=8)
    ctx.check(len(rows(a)) == 2, "Cancel does not undo (%d entries)" % len(rows(a)))
    a.key("z", mods=("ctrl",), settle=10)
    wait_modal(ctx, DRAFT)
    press(ctx, "Discard", DRAFT, settle=12)
    ctx.check(len(rows(a)) == 3, "Discard continues with Undo (%d entries)" % len(rows(a)))
    ctx.check(not dirty(a), "nothing unsaved is left")



def scroll_to(a, text, win=MAIN):
    """Otáčí kolečkem nad panelem Edit, dokud není celý text vidět (nejdřív dolů, pak nahoru)."""
    panel = a.find_text("Discard", win=win)["win"] if a.has_text("Discard", win=win) else None
    for clicks in [-2] * 25 + [2] * 50:
        if a.has_text(text, win=win):
            return
        w = [w for w in a.state["windows"] if w["name"] == (panel or w["name"]) and "/view_" in w["name"]][0]
        panel = w["name"]
        x, y = a.to_screen(w["pos"][0] + w["size"][0] * 0.95, w["pos"][1] + w["size"][1] * 0.5, a.viewport_of_window(panel))
        a.wheel(x, y, clicks)
        a.settle(3)
    raise AssertionError("text not found by scrolling: " + text)


def scen_edit_same_labels(ctx):
    """Všechny oddíly panelu Edit najednou: stejně pojmenovaná tlačítka a pole musí mít vlastní ID.

    Kolizi hlásí sonda (GUI_ID_LOG) a do výsledku ji dá runner.py. ImGui by ji ukázal až při najetí myší.
    """
    tape = tapes.tmz(os.path.join(ctx.work, "ids.tmz"), tapes.mzf("ALFA"), tapes.mzf("BETA"))
    a = ctx.start(tape)
    a.key("2", mods=("ctrl",), settle=6)
    click_row(ctx, 1)
    a.key("6", mods=("ctrl",), settle=10)
    a.click_text("Copy entry", win=MAIN, settle=8)  # se schránkou přibudou Insert after a Append
    for title, inside in (("ZX block (10h)", "Flag byte"), ("Group or loop", "Create loop"),
                          ("Jump or selection menu", "Block index"),
                          ("Insert Machine Info before selection", "CPU clock (Hz)")):
        scroll_to(a, title)
        a.click_text(title, win=MAIN, settle=10)
        ctx.check(a.has_text(inside, win=MAIN) or a.exists(regex=inside), "%s is open" % title)
    s = a.read()
    inserts = [t for t in s["texts"] if t["t"] == "Insert block" and "/view_" in t["win"]]
    ctx.check(len(inserts) >= 1, "Insert block is drawn (%d times on screen)" % len(inserts))


if __name__ == "__main__":
    L = [(k[5:], v) for k, v in list(globals().items()) if k.startswith("scen_") and callable(v)]
    runner.run(L, sys.argv[1], sys.argv[2:])

"""Základní scénáře: záznamy, dotazy, uložení, víc oken a prohlížeč souborů skutečnou myší a klávesnicí.

Očekávání odpovídají chování mzdisku. Výsledek se ověřuje čtením souborů na disku (tapes.names()), ne stavem aplikace.
"""
import os
import sys
import time

import clickapp
import runner
import tapes
from steps import *

CHANGED, UNSAVED, REMOVE = "File changed on disk", "Unsaved changes", "Remove selected entries?"
OVERWRITE = "OverWriteDialog"


def start(ctx, names=("ALFA", "BETA", "GAMA"), file="demo.mzt", **kw):
    """Páska `file` otevřená v hlavním okně na panelu Records."""
    ctx.tape = tapes.write(os.path.join(ctx.work, file), *[tapes.mzf(n, 300 + 10 * i, i) for i, n in enumerate(names)])
    a = ctx.start(ctx.tape, **kw)
    a.key("2", mods=("ctrl",), settle=8)
    return a


def remove(ctx, number, win=MAIN):
    """Odebere záznam myší (Delete, Remove v dotazu)."""
    click_row(ctx, number, win)
    ctx.app.key("delete", settle=8)
    press(ctx, "Remove", REMOVE)


def save(ctx, win=MAIN):
    """Ctrl+S uloží rovnou, dotaz se objeví jen u souboru změněného jiným programem."""
    ctx.app.key("s", mods=("ctrl",), settle=8)


def blocked(ctx, what):
    """Zapíše nález, když aplikaci blokuje systémové chybové okno, a vrátí jeho text, jinak None.

    Text je známý jen u okna kresleného programem zenity (SDL 3.4.22). SDL, která okno kreslí sama, harnessu nic nepředá;
    pozná se podle toho, že sonda přestala odpovídat. Bez této kontroly by scénář falešně prošel."""
    end = time.time() + 1.5
    t = ctx.app.system_box()
    while not t and time.time() < end:
        time.sleep(0.1)
        t = ctx.app.system_box()
    if not t and not ctx.app.responds():
        t = "(no text, the program does not respond)"
    if t:
        ctx.finding("%s: error shown as a blocking system message box: %r" % (what, t))
    return t


def scen_row_edges(ctx):
    """Klik těsně u horní a dolní hrany řádku vybere tento řádek (bug mzdisku 2026-12-17-025)."""
    a = start(ctx)
    r = rows(a)
    pitch = r[1]["rect"][1] - r[0]["rect"][1]
    mid = (r[1]["rect"][1] + r[1]["rect"][3]) / 2
    ctx.note("row pitch %d, clickable %d" % (pitch, r[1]["rect"][3] - r[1]["rect"][1]))
    vp = a.viewport_of_window(r[1]["win"])
    for name, y in (("top", mid - pitch / 2 + 2), ("bottom", mid + pitch / 2 - 2)):
        click_row(ctx, 3)
        a.click_xy(*a.to_screen(r[1]["rect"][0] + 300, y, vp))
        a.settle(5)
        ctx.check(selected(a) == "ENTRY 2", "click 2 px inside the %s edge selects the row (%s)" % (name, selected(a)))


def scen_remove_keys(ctx):
    """Dotaz na odebrání: Enter a Esc = Cancel, Remove jen výslovně; Ctrl+Z vrátí."""
    a = start(ctx)
    for key in ("enter", "esc"):
        click_row(ctx, 2)
        a.key("delete", settle=8)
        ctx.check(any(REMOVE in m[0] for m in modals(a)), "Delete asks")
        ctx.check(focused(a, REMOVE) == "Cancel", "Cancel has the keyboard focus (%s)" % focused(a, REMOVE))
        a.key(key, settle=8)
        ctx.check(not modals(a) and len(rows(a)) == 3, "%s = Cancel" % key)
        if modals(a):
            a.key("esc", settle=8)
    remove(ctx, 2)
    ctx.check(len(rows(a)) == 2 and dirty(a), "Remove removes the entry")
    a.key("z", mods=("ctrl",), settle=8)
    ctx.check(len(rows(a)) == 3 and not dirty(a), "Ctrl+Z restores it and the tape is clean again")


def scen_nothing_selected(ctx):
    """Po otevření a po odebrání není vybráno nic, Delete nic nenabídne. Aktivní řádek vybere až klávesa nebo klik."""
    a = start(ctx)
    ctx.check(selected(a) == "ENTRY 1" and not enabled(a, "Remove", "/workspace"), "the first entry is current but not selected")
    a.key("delete", settle=8)
    ctx.check(not modals(a) and len(rows(a)) == 3, "Delete does nothing")
    a.key("down", settle=6)
    ctx.check(selected(a) == "ENTRY 1" and enabled(a, "Remove", "/workspace"), "the first Down selects the current entry")
    a.key("down", settle=6)
    ctx.check(selected(a) == "ENTRY 2", "the next Down moves (%s)" % selected(a))
    remove(ctx, 2)
    a.key("delete", settle=8)
    ctx.check(not modals(a) and len(rows(a)) == 2, "a second Delete does not touch the next entry")


def scen_filter_keeps(ctx):
    """Filtr nechá vybrané jen to, co zůstalo vidět, a po zrušení nic nepřidá."""
    a = start(ctx, names=("ALFA", "BETA", "GAMA", "DELTA"))
    click_row(ctx, 1)
    click_row(ctx, 4, mods=("ctrl",))
    ctx.check(a.has_text("2 selected"), "two entries are selected")
    a.key("f", mods=("ctrl",), settle=4)
    a.type_text("DEL")
    a.settle(6)
    ctx.check(len(rows(a)) == 1 and selected(a) == "ENTRY 4", "the visible selected entry stays (%s)" % selected(a))
    a.key("backspace", settle=3)
    a.key("backspace", settle=3)
    a.key("backspace", settle=6)
    ctx.check(len(rows(a)) == 4 and not a.has_text("2 selected"), "hidden entries do not come back selected")


def scen_remove_in_edit(ctx):
    """Remove v panelu Edit se ptá stejně jako Delete v seznamu."""
    a = start(ctx)
    click_row(ctx, 2)
    a.key("6", mods=("ctrl",), settle=10)
    press(ctx, "Remove", "/view")
    m, t = wait_modal(ctx, REMOVE)
    ctx.check(m is not None and "BETA" in " ".join(t), "the same question opens (%s)" % t)
    a.key("esc", settle=8)
    ctx.check(not modals(a) and not dirty(a), "Esc keeps the entry")
    press(ctx, "Remove", "/view")
    press(ctx, "Remove", REMOVE)
    ctx.check(dirty(a), "Remove removes it")


def scen_context_menu(ctx):
    """Kontextová nabídka řádku má stejné akce jako lišta nad seznamem."""
    a = start(ctx)
    click_row(ctx, 2, button="right")
    missing = [t for t in ("Get MZF", "Put MZF", "Rename", "Remove", "Edit", "Hexdump", "Export") if not a.has_text(t, win="##Popup")]
    ctx.check(not missing, "all toolbar actions are there (missing %s)" % missing)
    ctx.check(selected(a) == "ENTRY 2", "the right click selects the row")
    a.click_text("Hexdump", win="##Popup", settle=10)
    ctx.check(a.has_text("Entire file"), "Hexdump opens")


def scen_save(ctx):
    """Odebrání a Ctrl+S zapíše do původního souboru."""
    a = start(ctx)
    remove(ctx, 2)
    save(ctx)
    no_modal(ctx, "Ctrl+S")
    names = wait_names(ctx.tape, ["ALFA", "GAMA"])
    ctx.check(names == ["ALFA", "GAMA"], "the file has the change (%s)" % names)
    ctx.check(not dirty(a), "the window is clean after saving")


def scen_changed_outside(ctx):
    """Soubor mezitím změnil jiný program: Save ho nesmí tiše přepsat a musí nabídnout, co dál."""
    a = start(ctx)
    remove(ctx, 2)
    tapes.write(ctx.tape, tapes.mzf("CIZI"))
    h = tapes.digest(ctx.tape)
    for key in ("enter", "esc"):
        save(ctx)
        m, t = wait_modal(ctx, CHANGED)
        ctx.check("Overwrite" in t and "Save As..." in t, "offers Overwrite and Save As (%s)" % t)
        ctx.check(focused(a, CHANGED) == "Cancel", "Cancel has the keyboard focus (%s)" % focused(a, CHANGED))
        a.key(key, settle=8)
        no_modal(ctx, "after %s" % key)
        ctx.check(tapes.digest(ctx.tape) == h and dirty(a), "%s keeps the foreign change and the edit" % key)
    save(ctx)
    wait_modal(ctx, CHANGED)
    press(ctx, "Save As...", CHANGED)
    other = os.path.join(ctx.work, "jiny.mzt")
    confirm_name(ctx, other)
    ctx.check(wait_names(other, ["ALFA", "GAMA"]) == ["ALFA", "GAMA"], "Save As writes the edit to another file")
    ctx.check(tapes.digest(ctx.tape) == h and not dirty(a), "the changed file stays, the tape is saved")


def scen_changed_overwrite(ctx):
    """Cizí změna: Overwrite ji zahodí, i po Ctrl+W a při ukončení programu."""
    a = start(ctx)
    remove(ctx, 2)
    tapes.write(ctx.tape, tapes.mzf("CIZI"))
    save(ctx)
    wait_modal(ctx, CHANGED)
    press(ctx, "Overwrite", CHANGED)
    ctx.check(wait_names(ctx.tape, ["ALFA", "GAMA"]) == ["ALFA", "GAMA"], "Overwrite writes the edit")
    ctx.check(not dirty(a) and status(a, "Save - OK"), "the tape is saved")
    remove(ctx, 1)
    tapes.write(ctx.tape, tapes.mzf("CIZI"))
    a.key("q", mods=("ctrl",), settle=8)
    wait_modal(ctx, UNSAVED)
    press(ctx, "Save All", UNSAVED)
    m, t = wait_modal(ctx, CHANGED)
    ctx.check(m is not None and tapes.names(ctx.tape) == ["CIZI"], "quitting asks about the changed file (%s)" % t)
    press(ctx, "Overwrite", CHANGED, settle=0)
    ctx.check(wait_names(ctx.tape, ["GAMA"]) == ["GAMA"], "Overwrite saves")
    ctx.check(a.wait_exit(6) == 0, "and the program quits")


def scen_leftover_part(ctx):
    """Vedle pásky zůstal pracovní soubor přerušeného zápisu: Save ho nesmaže a řekne jeho jméno."""
    a = start(ctx)
    remove(ctx, 2)
    part = ctx.tape + ".tapemz-part"
    tapes.write(part, b"unfinished")
    h = tapes.digest(ctx.tape)
    save(ctx)
    blocked(ctx, "save next to a leftover")
    t = " ".join(failure(ctx, "Save failed"))
    ctx.check(os.path.basename(part) in t, "the message names the leftover (%s)" % t)
    a.key("enter", settle=8)
    no_modal(ctx, "after Enter")
    ctx.check(os.path.exists(part) and tapes.digest(ctx.tape) == h, "neither file is touched")
    ctx.check(dirty(a), "the edit is still in the window")
    os.remove(part)
    save(ctx)
    blocked(ctx, "save after the cleanup")
    ctx.check(tapes.digest(ctx.tape) != h, "saves once the leftover is gone")


def scen_close_unsaved(ctx):
    """Ctrl+W s neuloženou páskou: dotaz, výchozí fokus, Esc, Don't Save."""
    a = start(ctx)
    remove(ctx, 2)
    h = tapes.digest(ctx.tape)
    a.key("w", mods=("ctrl",), settle=8)
    m, t = wait_modal(ctx, UNSAVED)
    ctx.check(m is not None, "asks (%s)" % t)
    ctx.check(focused(a, UNSAVED) is not None, "a button has the keyboard focus (%s)" % focused(a, UNSAVED))
    a.shot("unsaved")
    a.key("esc", settle=8)
    ctx.check(not modals(a) and dirty(a), "Esc = Cancel")
    a.key("w", mods=("ctrl",), settle=8)
    press(ctx, "Don't Save", UNSAVED)
    ctx.check(not rows(a) and tapes.digest(ctx.tape) == h, "Don't Save closes the tape, file unchanged")


def two(ctx):
    """Druhá páska v samostatném okně; vrací jeho jméno."""
    a = start(ctx)
    other = tapes.write(os.path.join(ctx.work, "second.mzt"), *[tapes.mzf(n, 200, 7) for n in ("JEDNA", "DVA", "TRI")])
    ctx.other = other
    w = new_window(ctx)
    a.drop(w, other)
    a.wait(lambda s: any("second.mzt" in x["name"] for x in s["windows"]), 4, "second.mzt in the new window")
    a.activate(w)
    a.key("2", mods=("ctrl",), settle=8)
    return w


def scen_two_windows(ctx):
    """Zkratky a dotazy patří oknu, ve kterém uživatel pracuje."""
    w = two(ctx)
    a = ctx.app
    ctx.check(len(rows(a, w)) == 3, "the second tape is in its window")
    remove(ctx, 1, w)
    ctx.check(dirty(a, w), "the second window is unsaved")
    save(ctx, w)
    blocked(ctx, "save in the second window")
    ctx.check(wait_names(ctx.other, ["DVA", "TRI"]) == ["DVA", "TRI"] and len(tapes.names(ctx.tape)) == 3, "Ctrl+S saved the second tape only")


def scen_close_while_saving(ctx):
    """Křížek druhého okna během zápisu jiné pásky: okno se zavře a zápis doběhne."""
    big = tapes.write(os.path.join(ctx.work, "velka.mzt"), *[tapes.mzf("P%04d" % i, 60000, i) for i in range(2000)])
    a = ctx.start(big)
    a.key("2", mods=("ctrl",), settle=8)
    remove(ctx, 1)
    w = new_window(ctx)
    hwnd = a.viewport_of_window(w, a.read())["hwnd"]
    a.activate(MAIN)
    a.key("s", mods=("ctrl",), settle=0)
    end = time.time() + 5
    writing = False
    while time.time() < end and not writing:
        writing = bool(a.texts("Writing and verifying", win=MAIN))
    clickapp.system.close_window(hwnd)
    ctx.check(writing and bool(a.texts("Writing and verifying", win=MAIN)), "the window is closed during the write")
    ctx.check(status(a, "Save - OK", timeout=20), "the write finished")
    end = time.time() + 3
    while time.time() < end and window_open(a, w):
        time.sleep(0.05)
    ctx.check(not window_open(a, w), "the second window is closed")
    ctx.check(tapes.names(big)[0] == "P0001", "the change is saved")


def scen_close_saved_window(ctx):
    """Křížek okna během zápisu jeho vlastní pásky: po zápisu se zavře bez dotazu a změna je na disku."""
    big = tapes.write(os.path.join(ctx.work, "velka.mzt"), *[tapes.mzf("P%04d" % i, 60000, i) for i in range(2000)])
    start(ctx)
    a = ctx.app
    w = new_window(ctx)
    a.drop(w, big)
    a.wait(lambda s: any("velka.mzt" in x["name"] for x in s["windows"]), 15, "velka.mzt in the new window")
    a.activate(w)
    a.key("2", mods=("ctrl",), settle=8)
    remove(ctx, 1, w)
    hwnd = a.viewport_of_window(w, a.read())["hwnd"]
    a.key("s", mods=("ctrl",), settle=0)
    a.wait(lambda s: a.texts("Writing and verifying", win=w, s=s), 5, "the write")
    clickapp.system.close_window(hwnd)
    end = time.time() + 20
    while time.time() < end and window_open(a, w) and not modals(a):
        time.sleep(0.05)
    ctx.check(not modals(a) and not window_open(a, w), "the window closes without a question (%s)" % [x[0] for x in modals(a)])
    ctx.check(tapes.names(big)[0] == "P0001", "the change is saved")


def scen_modal_in_window(ctx):
    """Dotaz odpojeného okna je v tomto okně, i když překrývá hlavní (bug mzdisku 2026-12-17-027)."""
    w = two(ctx)
    a = ctx.app
    vp = a.viewport_of_window(w, a.read())["id"]
    click_row(ctx, 1, w)
    a.key("delete", settle=10)
    s = a.read()
    d = next((x for x in s["windows"] if REMOVE in x["name"]), None)
    ctx.check(d is not None and d["viewport"] != s["viewports"][0]["id"], "the question is not hidden in the main window")
    a.shot_all("question")
    a.key("esc", settle=8)
    ctx.check(w in a.read()["io"]["nav_window"], "the keyboard returns to the second window (%s)" % a.read()["io"]["nav_window"])
    remove(ctx, 1, w)
    close_x(ctx, w)
    m, t = wait_modal(ctx, UNSAVED)
    s = a.read()
    d = next((x for x in s["windows"] if UNSAVED in x["name"]), None)
    ctx.check(m is not None and "second.mzt" in " ".join(t), "close button asks about second.mzt (%s)" % t)
    if d:
        v = next(v for v in s["viewports"] if v["id"] == d["viewport"])
        ctx.note("unsaved question viewport %s, window viewport %s, main %s" % (v["id"], vp, s["viewports"][0]["id"]))
        ctx.check(d["viewport"] != s["viewports"][0]["id"], "the unsaved question belongs to the second window")
    a.shot_all("unsaved")


def scen_exit_two(ctx):
    """Ctrl+Q se dvěma neuloženými páskami: jeden seznam jako v mzdisku. Cancel nic nezahodí, Discard All skončí bez zápisu."""
    w = two(ctx)
    a = ctx.app
    remove(ctx, 1, w)
    a.activate(MAIN)
    remove(ctx, 1, MAIN)
    h = tapes.digest(ctx.tape), tapes.digest(ctx.other)
    a.key("q", mods=("ctrl",), settle=0)
    m, t = wait_modal(ctx, UNSAVED)
    ctx.check(m is not None, "exit asks (%s)" % t)
    ctx.check("demo.mzt" in " ".join(t) and "second.mzt" in " ".join(t), "exit lists both unsaved tapes (%s)" % t)
    a.shot_all("exit")
    a.key("esc", settle=10)
    ctx.check(a.alive(), "Cancel keeps the program running")
    left = len(rows(a, MAIN)) + len(rows(a, w) if w in detached(a) else [])
    ctx.check(left == 4, "Cancel keeps both edited tapes (%d entries left of 4)" % left)
    a.key("q", mods=("ctrl",), settle=0)
    wait_modal(ctx, UNSAVED)
    press(ctx, "Discard All", UNSAVED, settle=0)
    ctx.check(a.wait_exit() == 0, "Discard All exits")
    ctx.check((tapes.digest(ctx.tape), tapes.digest(ctx.other)) == h, "files unchanged")


def name_field(ctx):
    """Klikne do pole se jménem souboru; vrací jméno okna prohlížeče."""
    a = ctx.app
    b = browser(a)
    r = a.find_text("File Name:", win=b)["rect"]
    a.click_xy(*a.to_screen(r[2] + 150, (r[1] + r[3]) / 2, a.viewport_of_window(b)))
    a.settle(4)
    return b


def confirm_name(ctx, name):
    """Přepíše jméno v prohlížeči souborů a potvrdí OK."""
    a = ctx.app
    b = name_field(ctx)
    a.key("a", mods=("ctrl",))
    a.type_text(name)
    # Pomalý stroj (CI bez grafické karty) zpracuje napsané znaky až po několika sekundách. OK až nad celým jménem,
    # jinak scénář hledá soubor dřív, než program dostal klik.
    a.wait(lambda s: s["io"]["input_text"] == name, 30, "the typed file name")
    a.click_text(regex=r"\sOK$", win=b, settle=0)
    time.sleep(0.6)


def suggested(ctx):
    """Navržené jméno v otevřeném prohlížeči souborů. Obsah pole vidí sonda jen při editaci, proto do něj klikne."""
    name_field(ctx)
    return ctx.app.input_text()


def scen_get_existing(ctx):
    """Get do existujícího souboru: zeptá se a bez souhlasu nic nepřepíše."""
    a = start(ctx)
    target = tapes.write(os.path.join(ctx.work, "cil.mzf"), tapes.mzf("PUVODNI"))
    h = tapes.digest(target)
    click_row(ctx, 2)
    press(ctx, "Get MZF", MAIN)
    confirm_name(ctx, target)
    m, t = wait_modal(ctx, OVERWRITE)
    ctx.check(m is not None, "asks whether to overwrite (%s)" % [x[0] for x in modals(a)])
    a.key("enter", settle=8)
    ctx.check(tapes.digest(target) == h, "Enter does not overwrite")
    ctx.check(browser(a) is not None, "and returns to the file dialog")
    a.key("enter", settle=8)
    wait_modal(ctx, OVERWRITE)
    press(ctx, "Confirm", OVERWRITE)
    ctx.check(wait_names(target, ["BETA"]) == ["BETA"], "Confirm overwrites (%s)" % tapes.names(target))
    no_modal(ctx, "after the export")


def scen_save_as_open_file(ctx):
    """Save As na soubor otevřený v jiném okně se odmítne srozumitelně (bug mzdisku 2026-12-16-007)."""
    w = two(ctx)
    a = ctx.app
    h = tapes.digest(ctx.tape)
    a.key("s", mods=("ctrl", "shift"), settle=10)
    confirm_name(ctx, ctx.tape)
    wait_modal(ctx, OVERWRITE)
    press(ctx, "Confirm", OVERWRITE)
    t = " ".join(failure(ctx, "Save failed"))
    ctx.check("is open in a window" in t, "the refusal says why (%s)" % t)
    ctx.check(tapes.digest(ctx.tape) == h, "the file of the other window is not overwritten")


def scen_save_names(ctx):
    """Save As navrhne jméno pásky, kopie jiné; vlastní soubor se uloží, cizí přípona se odmítne."""
    a = start(ctx)
    a.key("s", mods=("ctrl", "shift"), settle=10)
    ctx.check(suggested(ctx) == "demo.mzt", "Save As suggests the name of the tape")
    a.click_text(regex=r"\sCancel$", win=browser(a), settle=8)
    a.key("s", mods=("ctrl", "alt"), settle=10)
    ctx.check(suggested(ctx) == "demo-copy.mzt", "Save Copy As suggests another name")
    confirm_name(ctx, ctx.tape)
    wait_modal(ctx, OVERWRITE)
    press(ctx, "Confirm", OVERWRITE)
    t = " ".join(failure(ctx, "failed"))
    ctx.check("is open in a window" in t, "a copy cannot replace the open tape (%s)" % t)
    a.key("esc", settle=8)
    remove(ctx, 2)
    wrong = os.path.join(ctx.work, "demo.tap")
    a.key("s", mods=("ctrl", "shift"), settle=10)
    confirm_name(ctx, wrong)
    t = " ".join(failure(ctx, "Save failed"))
    ctx.check(".mzf, .m12, .mzt" in t and not os.path.exists(wrong), "a foreign extension is refused (%s)" % t)
    a.key("esc", settle=8)
    a.key("s", mods=("ctrl", "shift"), settle=10)
    confirm_name(ctx, ctx.tape)
    wait_modal(ctx, OVERWRITE)
    press(ctx, "Confirm", OVERWRITE)
    ctx.check(wait_names(ctx.tape, ["ALFA", "GAMA"]) == ["ALFA", "GAMA"], "Save As to its own file saves the tape")
    ctx.check(not dirty(a), "and the tape is clean")
    a.key("s", mods=("ctrl", "shift"), settle=10)
    confirm_name(ctx, os.path.join(ctx.work, "bezpripony"))
    plain = os.path.join(ctx.work, "bezpripony.mzt")
    ctx.check(wait_names(plain, ["ALFA", "GAMA"]) == ["ALFA", "GAMA"], "a name without an extension gets it")


def scen_same_file_twice(ctx):
    """Tentýž soubor přes odkaz se neotevře podruhé a nejde přes něj přepsat."""
    a = start(ctx)
    link = os.path.join(ctx.work, "odkaz.mzt")
    os.symlink(ctx.tape, link)
    remove(ctx, 2)
    a.drop_icon(link)
    time.sleep(0.6)
    ctx.check(len(rows(a)) == 2 and dirty(a), "the open tape with its edit stays shown")
    a.key("p", mods=("ctrl",), settle=8)
    ctx.check(not a.has_text("odkaz.mzt"), "the link did not open a second copy")
    a.key("esc", settle=8)


def scen_export_kept(ctx):
    """Neúspěšné uložení exportu ponechá připravený náhled, druhý pokus ho zapíše."""
    a = start(ctx)
    a.key("8", mods=("ctrl",), settle=8)
    a.key("enter", mods=("ctrl",), settle=10)
    a.click_text("Accept conversion and listed losses", settle=8)
    a.wait(lambda s: enabled(a, "Save as new file...", MAIN), 6, "the preview")
    target = os.path.join(ctx.work, "vystup.wav")
    part = tapes.write(target + ".tapemz-part", b"unfinished")
    for name in (target, target):
        press(ctx, "Save as new file...", MAIN)
        confirm_name(ctx, name)
        if os.path.exists(part):
            t = " ".join(failure(ctx, "failed"))
            ctx.check("tapemz-part" in t, "the first attempt fails (%s)" % t)
            a.key("esc", settle=8)
            ctx.check(enabled(a, "Save as new file...", MAIN), "the preview is still there")
            os.remove(part)
    end = time.time() + 5
    while time.time() < end and not os.path.exists(target):
        time.sleep(0.05)
    ctx.check(os.path.exists(target), "the second attempt writes it")


def scen_icon_files(ctx):
    """Soubory puštěné na ikonu programu počkají pod dotazem a otevřou se po něm všechny."""
    a = start(ctx)
    files = [tapes.write(os.path.join(ctx.work, n + ".mzt"), tapes.mzf(n, 200, 7)) for n in ("prvni", "druha", "treti", "ctvrta")]

    def shown(name):
        return any(name + ".mzt" in w["name"] for w in a.read()["windows"]) or a.has_text(name + ".mzt")

    remove(ctx, 2)
    a.key("w", mods=("ctrl",), settle=8)
    m, t = wait_modal(ctx, UNSAVED)
    ctx.check(m is not None, "the question is open (%s)" % t)
    a.drop_icon(*files[:2])
    ctx.check(bool(modals(a)) and not shown("prvni"), "the files wait while the question is open")
    a.key("esc", settle=8)
    end = time.time() + 4
    while time.time() < end and not (shown("prvni") and shown("druha")):
        time.sleep(0.1)
    ctx.check(shown("prvni") and shown("druha"), "both files open after the question")
    a.drop_icon(files[2])
    end = time.time() + 4
    while time.time() < end and not shown("treti"):
        time.sleep(0.1)
    ctx.check(shown("treti"), "a file opens at once without a question")
    a.key("q", mods=("ctrl",), settle=8)
    m, t = wait_modal(ctx, UNSAVED)
    ctx.check(m is not None, "quitting asks (%s)" % t)
    a.drop_icon(files[3])
    ctx.check(bool(modals(a)) and not shown("ctvrta"), "the file waits for the quit question")
    a.key("esc", settle=8)
    end = time.time() + 4
    while time.time() < end and not shown("ctvrta"):
        time.sleep(0.1)
    ctx.check(shown("ctvrta"), "the file opens after Cancel")
    a.shot("after")


def scen_bad_file(ctx):
    """Soubor, který nejde otevřít: chyba je v okně aplikace a program běží dál."""
    a = start(ctx)
    open(os.path.join(ctx.work, "empty.mzt"), "wb").close()
    try:
        a.drop(MAIN, os.path.join(ctx.work, "empty.mzt"))
    except clickapp.HarnessError:
        pass
    t = blocked(ctx, "open an empty file")
    ctx.check(t is None, "errors do not block the program")
    t = " ".join(failure(ctx, "Open failed"))
    ctx.check("empty.mzt" in t, "the dialog names the file (%s)" % t)
    ctx.check(status(a, "Open - FAILED"), "the status line shows the failure")
    a.key("esc", settle=8)
    no_modal(ctx, "after Esc")
    ctx.check(len(rows(a)) == 3, "the open tape is untouched")


def scen_error_in_window(ctx):
    """Chyba je v okně, které ji způsobilo, a zkratky po ní platí dál pro toto okno."""
    w = two(ctx)
    a = ctx.app
    vp = a.viewport_of_window(w, a.read())
    a.place_hwnd(vp["hwnd"], 1500, 120, 1300, 850)
    remove(ctx, 1, w)
    tapes.write(ctx.other + ".tapemz-part", b"unfinished")
    save(ctx, w)
    t = " ".join(failure(ctx, "Save failed"))
    ctx.check("second.mzt" in t, "the dialog names the file (%s)" % t)
    s = a.read()
    d = next((x for x in s["windows"] if x["modal"]), None)
    o = next(x for x in s["windows"] if clickapp.belongs(w, x["name"]) and not x["child"])
    ctx.check(bool(d) and d["viewport"] != s["viewports"][0]["id"] and
              all(o["pos"][k] <= d["pos"][k] and d["pos"][k] + d["size"][k] <= o["pos"][k] + o["size"][k] for k in (0, 1)),
              "the error is inside the second window")
    a.shot_all("error")
    ctx.check(status(a, "Save - FAILED", w) and not status(a, "FAILED", MAIN, 0), "only its status line shows it")
    press(ctx, "OK", "Save failed", settle=8)
    a.key("w", mods=("ctrl",), settle=8)
    m, t = wait_modal(ctx, UNSAVED)
    ctx.check("second.mzt" in " ".join(t), "Ctrl+W still belongs to the second window (%s)" % t)


def scen_error_queue(ctx):
    """Dvě chyby za sebou: druhá počká na potvrzení první, žádná se neztratí."""
    a = start(ctx)
    files = [os.path.join(ctx.work, n) for n in ("prazdny1.mzt", "prazdny2.mzt")]
    for f in files:
        open(f, "wb").close()
    a.drop_icon(*files)
    for f in files:
        t = " ".join(failure(ctx, "Open failed"))
        ctx.check(os.path.basename(f) in t, "%s is reported (%s)" % (os.path.basename(f), t))
        a.key("enter", settle=10)
    no_modal(ctx, "after both errors")


def scen_panel_keys(ctx):
    """Ctrl s číslicí jde podle pořadí v navigaci, v Hexdumpu Ctrl+PgUp a PgDn mění záznam."""
    a = start(ctx)
    nav = [t["t"] for t in sorted((t for t in a.read()["texts"] if "/navigation" in t["win"]), key=lambda t: t["rect"][1])]
    order = [t for t in nav if t in ("Info", "Records", "Signal", "Report", "Hexdump", "Edit", "Export", "Emulator", "Compare")]
    if order:  # Řádky navigace kreslí program sám, sonda jejich popisky nemusí vidět.
        ctx.check(order == ["Info", "Records", "Signal", "Report", "Hexdump", "Edit", "Export", "Emulator", "Compare"],
                  "navigation order (%s)" % order)
    else:
        ctx.note("navigation texts are not visible to the probe")
    for key, text in (("4", "No issues found."), ("5", "Entire file"), ("6", "Copy entry"), ("8", "The source file remains unchanged.")):
        a.key(key, mods=("ctrl",), settle=8)
        ctx.check(a.has_text(text), "Ctrl+%s shows %s" % (key, text))
    a.key("2", mods=("ctrl",), settle=8)
    ctx.check(len(rows(a)) == 3, "Ctrl+2 shows the records")
    click_row(ctx, 1)
    a.key("pgdn", mods=("ctrl",), settle=8)
    ctx.check(selected(a) == "ENTRY 1", "outside Hexdump the key changes nothing (%s)" % selected(a))
    a.key("5", mods=("ctrl",), settle=8)
    for key, entry in (("pgdn", 2), ("pgdn", 3), ("pgdn", 3), ("pgup", 2)):
        a.key(key, mods=("ctrl",), settle=8)
        ctx.check(selected(a) == "ENTRY %d" % entry, "Ctrl+%s selects entry %d (%s)" % (key, entry, selected(a)))


def scen_status_line(ctx):
    """Stavový řádek: otevření, odebrání, kopírování a uložení, bez posunu tabulky."""
    a = start(ctx)
    ctx.check(status(a, "Open - OK"), "opening is reported")
    ctx.check(status(a, "MZT, "), "the right side describes the tape")
    top = rows(a)[0]["rect"][1]
    click_row(ctx, 1)
    a.key("c", mods=("ctrl",), settle=8)
    ctx.check(status(a, "Copied to the tape clipboard."), "copying is reported")
    ctx.check(rows(a)[0]["rect"][1] == top, "the list does not move")
    remove(ctx, 2)
    ctx.check(status(a, "Remove - OK"), "removing is reported")
    save(ctx)
    ctx.check(status(a, "Save - OK"), "saving is reported")
    a.shot("status")
    a.key("w", mods=("ctrl",), settle=8)
    ctx.check(status(a, "No tape loaded"), "an empty window says so")


def scen_two_programs(ctx):
    """Systémová schránka mezi dvěma běžícími programy: kopie před startem druhého i za jeho běhu."""
    a = start(ctx)
    click_row(ctx, 1)
    a.key("c", mods=("ctrl", "shift"), settle=8)
    ctx.check(status(a, "Copied to the system clipboard."), "copying to the system clipboard is reported")
    target = tapes.write(os.path.join(ctx.work, "target.mzt"), tapes.mzf("CIL", 200))
    b = ctx.launch(tag="b", cfg_dir=os.path.join(ctx.work, "cfgb"), args=[target])
    b.key("2", mods=("ctrl",), settle=8)
    b.key("insert", mods=("ctrl", "shift"), settle=8)
    ctx.check(len(rows(b)) == 2, "a program started later pastes the entry (%d rows)" % len(rows(b)))
    a.ensure_foreground()
    click_row(ctx, 3)
    a.key("c", mods=("ctrl", "shift"), settle=8)
    b.ensure_foreground()
    b.key("insert", mods=("ctrl", "shift"), settle=8)
    ctx.check(len(rows(b)) == 3, "a running program pastes the next entry (%d rows)" % len(rows(b)))
    b.key("s", mods=("ctrl",), settle=8)
    ctx.check(tapes.names(target) == ["CIL", "ALFA", "GAMA"], "the saved tape has both entries (%s)" % tapes.names(target))


def scen_settings_exit(ctx):
    """Předvolby při ukončení nejde uložit: program to řekne a skončí až po potvrzení."""
    a = start(ctx)
    # Práva složky nestačí, v jmenném prostoru harnessu je program root. Složka místo souboru nejde přečíst ani přepsat.
    conf = os.path.join(a.cfg_dir, "desktop.conf")
    if os.path.exists(conf):
        os.remove(conf)
    os.mkdir(conf)
    a.key("q", mods=("ctrl",), settle=0)
    t = " ".join(failure(ctx, "Settings error"))
    ctx.check("Cannot save desktop settings." in t, "the failure is shown (%s)" % t)
    a.shot("settings")
    try:
        a.key("enter", settle=0)
    except clickapp.HarnessError:
        pass  # Program smí skončit dřív, než sonda odpoví.
    end = time.time() + 5
    while a.alive() and time.time() < end:
        time.sleep(0.05)
    ctx.check(not a.alive() and a.proc.returncode == 0, "the program ends after OK")


RENAME = "Rename###rename"


def scen_rename(ctx):
    """F2 otevře okno se jménem: Enter přejmenuje, Esc nechá jméno být, příliš dlouhé jméno nejde potvrdit."""
    a = start(ctx)
    click_row(ctx, 2)
    for name, key in (("ZRUSENO", "esc"), ("BETA", "enter")):
        a.key("f2", settle=10)
        ctx.check(any("rename" in m[0] for m in modals(a)), "F2 opens the dialog (%s)" % [m[0] for m in modals(a)])
        a.type_text(name)
        a.key(key, settle=6)
        if modals(a):
            a.key(key, settle=8)  # První Esc opouští textové pole.
        no_modal(ctx, "after %s" % key)
        ctx.check(not dirty(a), "%s with the name %s changes nothing" % (key, name))
    a.key("f2", settle=10)
    a.type_text("12345678901234567")
    a.shot("long")
    a.key("enter", settle=8)
    ctx.check(a.has_text("Maximum field length in bytes: 16"), "17 characters cannot be confirmed")
    a.key("a", mods=("ctrl",))
    a.type_text("NOVE")
    a.shot("typed")
    a.key("enter", settle=10)
    no_modal(ctx, "after renaming")
    ctx.check(dirty(a) and status(a, "Rename - OK"), "Enter applies the new name")
    save(ctx)
    blocked(ctx, "save")
    names = wait_names(ctx.tape, ["ALFA", "NOVE", "GAMA"])
    ctx.check(names == ["ALFA", "NOVE", "GAMA"], "saved name (%s)" % names)


def scen_rename_hidden(ctx):
    """Delší jméno přepíše data za ukončením původního: upozornění, Enter nic, potvrdí jen tlačítko."""
    data = bytearray(tapes.mzf("AB", 20))
    data[4:6] = b"\xe8\xa9"
    ctx.tape = tapes.write(os.path.join(ctx.work, "skryte.mzf"), bytes(data))
    a = ctx.start(ctx.tape)
    a.key("2", mods=("ctrl",), settle=8)
    click_row(ctx, 1)
    a.key("f2", settle=10)
    a.type_text("DELSI")
    a.settle(8)
    a.shot("warning")
    ctx.check(a.has_text(regex="^The unused bytes of the name"), "the dialog warns")
    a.key("enter", settle=8)
    ctx.check(modals(a) and not dirty(a), "Enter does not confirm the overwrite")
    t = a.texts("Rename", win=RENAME)[-1]
    a.click_xy(*a.center_text(t))
    a.settle(10)
    no_modal(ctx, "after the button")
    save(ctx)
    ctx.check(wait_names(ctx.tape, ["DELSI"]) == ["DELSI"], "the button renames")


def scen_rename_tmz(ctx):
    """Program v bloku TMZ jde přejmenovat stejně jako v MZF a Ctrl+Z jméno vrátí."""
    ctx.tape = tapes.tmz(os.path.join(ctx.work, "demo.tmz"), tapes.mzf("ALFA"), tapes.mzf("BETA", 20))
    original = open(ctx.tape, "rb").read()
    a = ctx.start(ctx.tape)
    a.key("2", mods=("ctrl",), settle=8)
    it = rows(a)[1]
    a.click_xy(*a.center(it, 0.25), button="right")
    a.settle(8)
    a.click_text("Rename", win="##Popup", settle=10)
    a.type_text("NOVE")
    a.key("enter", settle=10)
    no_modal(ctx, "after renaming")
    save(ctx)
    expected = original.replace(b"BETA\r", b"NOVE\r")
    end = time.time() + 5
    while open(ctx.tape, "rb").read() != expected and time.time() < end:
        time.sleep(0.05)
    ctx.check(open(ctx.tape, "rb").read() == expected, "only the name in the block changes")
    a.key("z", mods=("ctrl",), settle=8)
    ctx.check(dirty(a), "Ctrl+Z returns the old name")


def scen_double_click(ctx):
    """Dvojklik na program v MZT ho uloží do souboru, na blok TMZ otevře Hexdump."""
    a = start(ctx)
    a.click_xy(*a.center(rows(a)[1], 0.25), double=True)
    a.settle(10)
    target = os.path.join(ctx.work, "vystup.mzf")
    ctx.check(browser(a) is not None, "double-click on a program opens the file dialog")
    confirm_name(ctx, target)
    ctx.check(wait_names(target, ["BETA"]) == ["BETA"], "the program is saved")
    ctx.check(not dirty(a) and len(rows(a)) == 3, "the tape stays as it was")
    other = tapes.tmz(os.path.join(ctx.work, "bloky.tmz"), tapes.mzf("ALFA"), tapes.mzf("BETA", 20))
    a.drop(MAIN, other)
    a.settle(20)
    a.key("2", mods=("ctrl",), settle=8)
    a.click_xy(*a.center(rows(a)[1], 0.25), double=True)
    a.settle(10)
    ctx.check(browser(a) is None and not rows(a), "double-click on a block leaves the list")
    a.shot("block")


def scen_drag(ctx):
    """Tah záznamu do druhého okna ho zkopíruje, s Ctrl ho přesune, Ctrl+Z vrací každou pásku zvlášť."""
    w = two(ctx)
    a = ctx.app
    vp = a.viewport_of_window(w, a.read())
    a.place_hwnd(vp["hwnd"], 1700, 80, 1400, 900)
    for mods, what in (((), "copy"), (("ctrl",), "move")):
        n = len(rows(a, w)), len(rows(a, MAIN))
        src, dst = rows(a, MAIN)[0], rows(a, w)[-1]

        def over_target():
            label = {"copy": "Copy: ", "move": "Move: "}[what]
            ctx.check(a.has_text(regex="^" + label), "the cursor shows %r" % label)
            a.shot_all(what)

        a.drag_xy(*a.center(src, 0.25), *a.center(dst, 0.25), mods=mods, before_drop=over_target)
        a.settle(12)
        no_modal(ctx, what)
        got = len(rows(a, w)), len(rows(a, MAIN))
        ctx.check(got == (n[0] + 1, n[1] - (what == "move")), "%s: target %d -> %d, source %d -> %d" % (
            what, n[0], got[0], n[1], got[1]))
    a.shot_all("drag")
    n = len(rows(a, w)), len(rows(a, MAIN))
    click_row(ctx, 1)
    a.key("z", mods=("ctrl",), settle=10)
    ctx.check((len(rows(a, w)), len(rows(a, MAIN))) == (n[0], n[1] + 1), "Ctrl+Z restores only the source")
    click_row(ctx, 1, w)
    a.key("z", mods=("ctrl",), settle=10)
    ctx.check((len(rows(a, w)), len(rows(a, MAIN))) == (n[0] - 1, n[1] + 1), "Ctrl+Z in the other window restores the target")


def scen_drag_all(ctx):
    """Z MZT nejde přesunout všechno, zůstal by prázdný soubor: chyba a obě pásky beze změny."""
    w = two(ctx)
    a = ctx.app
    vp = a.viewport_of_window(w, a.read())
    a.place_hwnd(vp["hwnd"], 1700, 80, 1400, 900)
    click_row(ctx, 1)
    a.key("a", mods=("ctrl",), settle=8)
    a.drag_xy(*a.center(rows(a, MAIN)[0], 0.25), *a.center(rows(a, w)[-1], 0.25), mods=("ctrl",))
    t = " ".join(failure(ctx, "failed"))
    ctx.check("would stay empty" in t, "the refused move is explained (%s)" % t)
    a.key("esc", settle=8)
    ctx.check((len(rows(a, w)), len(rows(a, MAIN))) == (3, 3) and not dirty(a) and not dirty(a, w), "both tapes stay as they were")


def profile(a):
    """Obsah desktop.conf jako slovník, opakovaný klíč drží seznam hodnot v pořadí ze souboru."""
    values = {}
    with open(os.path.join(a.cfg_dir, "desktop.conf"), encoding="utf-8") as f:
        for line in f.read().splitlines():
            key, sep, value = line.partition("=")
            if sep:
                values.setdefault(key, []).append(value)
    return values


def quit_app(ctx):
    """Ctrl+Q a nové spuštění nad týmž nastavením."""
    ctx.app.key("q", mods=("ctrl",), settle=0)
    return ctx.restart()


def scen_settings_damaged(ctx):
    """Prázdný nebo nečitelný desktop.conf se odloží jako .bad, program to řekne a předvolby dál ukládá."""
    for n, data in enumerate((b"", b"\x00" * 300, b"TapeMZ-Desktop 5\n1280 800 0 100 0 0 0\n")):
        cfg = os.path.join(ctx.work, "cfg%d" % n)
        os.makedirs(cfg)
        conf = os.path.join(cfg, "desktop.conf")
        with open(conf, "wb") as f:
            f.write(data)
        a = ctx.start(cfg_dir=cfg, tag=str(n))
        ctx.check(not blocked(ctx, "damaged settings"), "no system message box (%d)" % n)
        no_modal(ctx, "start with damaged settings")
        ctx.check(status(a, "desktop.conf.bad"), "the status line names the saved copy (%d)" % n)
        a.shot("damaged%d" % n)
        with open(conf + ".bad", "rb") as f:
            ctx.check(f.read() == data, "the damaged file is kept unchanged (%d)" % n)
        a = quit_app(ctx)
        ctx.check(profile(a)["zoom"] == ["100"], "settings are saved again (%d)" % n)
        ctx.check(not status(a, "desktop.conf.bad", timeout=0.5), "the next start is quiet (%d)" % n)
        a.key("q", mods=("ctrl",), settle=0)
        a.wait_exit()


def scen_settings_value(ctx):
    """Chybná hodnota se nahradí výchozí, neznámý klíč a poškozený řádek se přeskočí, ostatní platí dál."""
    a = start(ctx, conf="# TapeMZ! settings\nlanguage=cs\nzoom=9000\nfuture_option=1\nbroken line\nplaces_width=300\n")
    ctx.check(a.has_text("Soubor"), "the language from the file is used")
    a = quit_app(ctx)
    got = profile(a)
    ctx.check((got["language"], got["zoom"], got["places_width"]) == (["cs"], ["100"], ["300"]),
              "good values stay, the bad one is the default (%s)" % {k: got[k] for k in ("language", "zoom", "places_width")})
    ctx.check(not os.path.exists(os.path.join(a.cfg_dir, "desktop.conf.bad")), "the file is not set aside")


def scen_recent_restart(ctx):
    """Nedávné soubory se ve výchozím stavu pamatují i po novém spuštění."""
    a = start(ctx)
    a.key("q", mods=("ctrl",), settle=0)
    a.wait_exit()
    a.args = ["--new-process"]
    a.start()
    a.settle(8)
    ctx.check(a.has_text("demo.mzt"), "the start screen offers the last tape")
    a.shot("recent")


if __name__ == "__main__":
    L = [(k[5:], v) for k, v in list(globals().items()) if k.startswith("scen_") and callable(v)]
    runner.run(L, sys.argv[1], sys.argv[2:])

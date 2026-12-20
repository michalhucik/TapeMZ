"""Dotazy a klávesnice: poloha dotazu, ukončení, Esc v otevřeném seznamu, minimalizované okno, mezerník v dotazu."""
import os
import sys
import time

import clickapp
import runner
import tapes
from scen_core import REMOVE, UNSAVED, confirm_name, remove, start, two
from steps import *

system = clickapp.system


def scen_covered_question(ctx):
    """Dotaz na neuložené změny nesmí zůstat schovaný pod oknem, které se ptá (bug mzdisku 2026-12-17-027)."""
    w = two(ctx)
    a = ctx.app
    a.activate(MAIN)
    remove(ctx, 1, MAIN)
    a.key("w", mods=("ctrl",), settle=8)
    wait_modal(ctx, UNSAVED)
    a.key("esc", settle=8)
    a.activate(w)
    remove(ctx, 1, w)
    close_x(ctx, w)
    m, t = wait_modal(ctx, UNSAVED)
    ctx.check(m is not None and "second.mzt" in " ".join(t), "the close button asks about second.mzt (%s)" % t)
    s = a.read()
    d = next(x for x in s["windows"] if UNSAVED in x["name"])
    vp = next(v for v in s["viewports"] if v["id"] == d["viewport"])
    x, y = a.to_screen(d["pos"][0] + d["size"][0] / 2, d["pos"][1] + d["size"][1] / 2, vp)
    a.move(x, y)
    top = system.window_at(x, y)
    a.settle(4)
    s = a.read()
    ctx.check(s["io"]["mouse_viewport"] == d["viewport"],
              "the question is on top, not covered by its own window (question in viewport %s, mouse over %s, main %s, window %s)"
              % (d["viewport"], s["io"]["mouse_viewport"], s["viewports"][0]["id"], top))
    img = system.grab(0, 0, 1700, 1100)
    img.save(os.path.join(a.shots, "screen.png"))


def scen_new_in_empty_window(ctx):
    """Založení pásky v druhém, prázdném okně nesmí program shodit."""
    a = start(ctx)
    w = new_window(ctx)
    a.activate(w)
    a.key("t", mods=("ctrl", "shift"), settle=8)
    a.click_text("TMZ 1.1")
    a.settle(10)
    ctx.check(a.alive() and w in detached(a), "the program runs and the second window is open")
    ctx.check(len(rows(a, MAIN)) == 3, "the first tape is untouched")


def unsaved_pair(ctx):
    """Změněná páska se souborem v hlavním okně a nová nepojmenovaná páska v druhém; vrací jméno druhého okna."""
    a = start(ctx)
    remove(ctx, 1)
    w = new_window(ctx)
    a.activate(w)
    a.key("t", mods=("ctrl", "shift"), settle=8)
    a.click_text("TMZ 1.1")
    a.settle(10)
    return w


def scen_exit_save_all(ctx):
    """Ctrl+Q, Save All: změněnou pásku uloží na místo, u nové se zeptá na jméno a potom skončí."""
    unsaved_pair(ctx)
    a = ctx.app
    a.key("q", mods=("ctrl",), settle=0)
    m, t = wait_modal(ctx, UNSAVED)
    ctx.check(m is not None and "demo.mzt" in " ".join(t), "exit asks (%s)" % t)
    ctx.check(focused(a, UNSAVED) == "Save All", "Save All has the keyboard focus (%s)" % focused(a, UNSAVED))
    press(ctx, "Save All", UNSAVED, settle=10)
    new = os.path.join(ctx.work, "novy.tmz")
    confirm_name(ctx, new)
    ctx.check(a.wait_exit() == 0, "the program exits after saving")
    names = wait_names(ctx.tape, ["BETA", "GAMA"])
    ctx.check(names == ["BETA", "GAMA"], "the changed tape is saved in place (%s)" % names)
    ctx.check(os.path.exists(new), "the new tape is saved under the chosen name")


def scen_exit_save_cancel(ctx):
    """Ctrl+Q, Save All a Esc ve výběru jména: ukončení se zruší celé a nová páska zůstane neuložená."""
    w = unsaved_pair(ctx)
    a = ctx.app
    a.key("q", mods=("ctrl",), settle=0)
    wait_modal(ctx, UNSAVED)
    press(ctx, "Save All", UNSAVED, settle=10)
    ctx.check(browser(a) is not None, "asks for the name of the new tape")
    a.key("esc", settle=15)
    ctx.check(a.alive() and not modals(a), "Esc cancels the exit (%s)" % [m[0] for m in modals(a)])
    ctx.check(w in detached(a) and dirty(a, w), "the new tape is still open and unsaved")


def scen_list_keys(ctx):
    """Po dotazu obslouženém klávesnicí patří šipky zase seznamu, ne liště."""
    a = start(ctx, names=("ALFA", "BETA", "GAMA", "DELTA"))
    click_row(ctx, 2)
    a.key("delete", settle=8)
    ctx.check(focus_button(ctx, "Remove", REMOVE) is not None, "Right reaches Remove")
    a.key("enter", settle=10)
    ctx.check(len(rows(a)) == 3, "Enter confirms Remove (%d entries)" % len(rows(a)))
    before = selected(a)
    a.key("up", settle=6)
    ctx.check(selected(a) == before and enabled(a, "Remove", "/workspace"), "the first Up selects the current row")
    a.key("up", settle=6)
    ctx.check(selected(a) != before, "Up moves the selection (%s -> %s)" % (before, selected(a)))
    before = selected(a)
    a.key("delete", settle=8)
    a.key("enter", settle=8)
    ctx.check(not modals(a) and len(rows(a)) == 3, "Enter = Cancel")
    a.key("down", settle=6)
    ctx.check(selected(a) != before, "Down moves the selection after Cancel (%s -> %s)" % (before, selected(a)))


def scen_esc_in_field(ctx):
    """Esc v rozepsaném poli opustí jen pole, druhý Esc zavře dialog."""
    a = start(ctx)
    menu(ctx, MAIN, "File", "Cassette labels...")
    m, t = wait_modal(ctx, "Cassette labels")
    ctx.check(m is not None, "the dialog is open (%s)" % t[:4])
    s = a.read()
    f = next(i for i in s["items"] if "Cassette labels" in i["win"] and i["label"]=="##Cassette title")
    a.click_xy(*a.center(f, 0.2))
    a.settle(4)
    a.type_text("X")
    ctx.check(a.read()["io"]["input_text"] is not None, "the field is being edited")
    a.key("esc", settle=8)
    ctx.check(any("Cassette labels" in x[0] for x in modals(a)), "the first Esc only leaves the field")
    a.key("esc", settle=8)
    ctx.check(not modals(a), "the second Esc closes the dialog")


def scen_esc_in_combo(ctx):
    """Esc v rozbaleném seznamu zavře seznam, ne celé Nastavení s rozpracovanými volbami."""
    a = start(ctx)
    a.key("o", mods=("ctrl",), settle=6)
    a.key("esc", settle=8)
    menu(ctx, MAIN, "File", "Settings...")
    ctx.check(any("Settings" in m[0] for m in modals(a)), "Settings is open")
    a.click_text("Open tapes in new windows")
    a.click_text("SharpMZ-EU -> MZ-CG1", win="Settings")
    a.settle(8)
    a.shot("combo")
    ctx.check(bool([p for p in a.read()["popups"] if "Combo" in p]), "the list is open (%s)" % a.read()["popups"])
    a.key("esc", settle=8)
    ctx.check(any("Settings" in m[0] for m in modals(a)), "Esc closes only the list, Settings stays open")


def scen_minimized_exit(ctx):
    """Zavření minimalizovaného okna s neuloženou páskou: okno se obnoví, aby byl dotaz vidět."""
    a = start(ctx)
    remove(ctx, 1)
    h = a.main_hwnd(a.read())
    system.minimize(h)
    time.sleep(0.5)
    ctx.check(system.is_minimized(h), "the window is minimized")
    system.close_window(h)
    time.sleep(1.5)
    ctx.check(a.alive(), "the program is still running")
    ctx.check(not system.is_minimized(h), "the window is restored so the question can be seen (open dialogs %s)" % [m[0] for m in modals(a)])


def scen_minimized_main(ctx):
    """Minimalizované hlavní okno: druhé okno dál pracuje a program nekreslí naplno, když není co ukázat."""
    w = two(ctx)
    a = ctx.app

    def rate():
        """Snímky za sekundu."""
        first, begin = a.read()["frame"], time.time()
        time.sleep(1.5)
        return (a.read()["frame"] - first) / (time.time() - begin)
    s = a.read()
    main, other = a.main_hwnd(s), a.viewport_of_window(w, s)["hwnd"]
    system.minimize(main)
    time.sleep(0.5)
    ctx.check(system.is_minimized(main), "the main window is minimized")
    ctx.note("%.0f frames/s with the second window visible" % rate())
    a.activate(w)
    remove(ctx, 1, w)
    ctx.check(len(rows(a, w)) == 2 and dirty(a, w), "the second window removes an entry")
    a.key("w", mods=("ctrl",), settle=8)
    m, t = wait_modal(ctx, UNSAVED)
    ctx.check(m is not None, "the second window asks before closing (%s)" % t)
    a.key("esc", settle=8)
    system.minimize(other)
    time.sleep(0.5)
    hidden = rate()
    ctx.check(hidden < 20, "%.0f frames/s with all windows minimized" % hidden)


def scen_space_in_question(ctx):
    """Mezerník v dotazu stiskne tlačítko s fokusem, ne zkratku přehrávání v okně pod dotazem."""
    a = start(ctx)
    click_row(ctx, 1)
    a.key("delete", settle=8)
    ctx.check(focus_button(ctx, "Remove", REMOVE) is not None, "Right reaches Remove")
    a.key("space", settle=10)
    ctx.check(len(rows(a)) == 2, "Space confirms Remove (%d entries left)" % len(rows(a)))
    ctx.check(not a.texts("Set in", win=MAIN), "the panel did not switch to Signal")


def scen_question_position(ctx):
    """Dotaz je celý uvnitř okna, které se ptá, a přibližně uprostřed jeho šířky."""
    w = two(ctx)
    a = ctx.app
    for win in (MAIN, w):
        a.activate(win)
        remove(ctx, 1, win)
        a.key("w", mods=("ctrl",), settle=8)
        wait_modal(ctx, UNSAVED)
        s = a.read()
        d = next(x for x in s["windows"] if UNSAVED in x["name"])
        o = next(x for x in s["windows"] if clickapp.belongs(win, x["name"]) and not x["child"])
        inside = all(o["pos"][k] <= d["pos"][k] and d["pos"][k] + d["size"][k] <= o["pos"][k] + o["size"][k] for k in (0, 1))
        ctx.check(inside, "question %s %s is inside its window %s %s" % (d["pos"], d["size"], o["pos"], o["size"]))
        a.key("esc", settle=8)


def scen_modal_minimized_main(ctx):
    """Dotaz v minimalizovaném hlavním okně blokuje všechna okna: klik do druhého okna ho musí ukázat."""
    w = two(ctx)
    a = ctx.app
    a.activate(MAIN)
    click_row(ctx, 1, MAIN)
    a.key("delete", settle=8)
    m, t = wait_modal(ctx, REMOVE)
    ctx.check(m is not None, "the main window asks before removing (%s)" % t)
    main = a.main_hwnd(a.read())
    system.minimize(main)
    time.sleep(0.8)
    ctx.check(system.is_minimized(main), "the main window is minimized with the question open")
    a.activate(w)
    before = selected(a, w)
    click_row(ctx, 3, w)
    time.sleep(1.0)
    ctx.check(not system.is_minimized(main), "a click in the second window shows the open question")
    ctx.check(selected(a, w) == before, "the question still blocks the second window (%s, %s)" % (before, selected(a, w)))
    press(ctx, "Cancel", REMOVE)
    ctx.check(len(rows(a, MAIN)) == 3, "Cancel keeps the entry")


def scen_session_same_wav(ctx):
    """Relace nad nahrávkou otevřenou pod jiným zápisem cesty se načte do otevřené pásky."""
    wav = tapes.recording(os.path.join(ctx.work, "nahravka.wav"))
    if os.name == "nt":
        alias = wav[:-len("nahravka.wav")] + "NAHRAVKA.WAV"
    else:
        alias = os.path.join(ctx.work, "odkaz.wav")
        os.symlink(wav, alias)
    session = os.path.join(ctx.work, "prace.tmzsession")
    a = ctx.start(wav)
    a.click_text("Signal", win=MAIN, settle=10)
    a.key("m", settle=8)
    a.key("s", mods=("ctrl",), settle=10)
    confirm_name(ctx, session)
    a.settle(10)
    ctx.check(os.path.exists(session), "the session is saved")
    w = new_window(ctx)
    a.drop(w, session)
    m, t = wait_modal(ctx, "Locate session recording")
    ctx.check(m is not None, "the session asks for the recording (%s)" % t)
    press(ctx, "Choose recording...", m, settle=10)
    confirm_name(ctx, alias)
    wait_gone(ctx, "Locate session recording", timeout=10)
    a.settle(10)
    names = [x["name"] for x in a.read()["windows"] if "wav" in x["name"].lower()]
    ctx.check(not any("odkaz" in n or n.count("NAHRAVKA") for n in names) and len(rows(a, w)) == 0,
              "the session goes to the open recording, not to a second copy (%s)" % names)
    ctx.check(status(a, "Load session - OK", win=MAIN), "the open recording reports the loaded session")


def scen_wav_close_save(ctx):
    """Nahrávka s novou značkou: Save v dotazu před zavřením nabídne soubor relace, WAV zůstane beze změny."""
    a = start(ctx)
    wav = tapes.recording(os.path.join(ctx.work, "nahravka.wav"))
    before = tapes.digest(wav)
    a.drop_icon(wav)
    end = time.time() + 5
    while time.time() < end and not detached(a):
        time.sleep(0.1)
    a.settle(8)
    w = (detached(a) or [MAIN])[0]
    a.click_text("Signal", win=w, settle=10)
    a.key("m", settle=8)
    a.key("w", mods=("ctrl",), settle=8)
    m, t = wait_modal(ctx, UNSAVED)
    ctx.check(m is not None and "nahravka.wav" in " ".join(t), "a new marker asks before closing (%s)" % t)
    press(ctx, "Save", UNSAVED, settle=10)
    b = browser(a)
    ctx.check(b is not None, "Save asks for a session file (%s)" % [x[0] for x in modals(a)])
    a.shot("save")
    ctx.check(tapes.digest(wav) == before, "the recording is unchanged")


def scen_save_then_close(ctx):
    """Ctrl+S a hned Ctrl+W: zavření počká na konec zápisu a na uloženou pásku se neptá."""
    big = tapes.write(os.path.join(ctx.work, "velka.mzt"), *[tapes.mzf("P%03d" % i, 60000, i) for i in range(600)])
    a = ctx.start(big)
    a.key("2", mods=("ctrl",), settle=8)
    remove(ctx, 1)
    a.key("s", mods=("ctrl",), settle=0)
    a.key("w", mods=("ctrl",), settle=0)
    end = time.time() + 10
    while time.time() < end and rows(a) and not modals(a):
        time.sleep(0.05)
    ctx.check(not modals(a), "no question about a saved tape (%s)" % [x[0] for x in modals(a)])
    ctx.check(not rows(a), "the tape is closed")
    ctx.check(tapes.names(big)[0] == "P001", "the change is saved")


def scen_exit_changed_save_as(ctx):
    """Ctrl+Q, Save All, soubor změnil jiný program, Save As: po uložení pokračuje ukončení."""
    from scen_core import CHANGED
    w = two(ctx)
    a = ctx.app
    remove(ctx, 1, w)
    a.activate(MAIN)
    remove(ctx, 1, MAIN)
    tapes.write(ctx.tape, tapes.mzf("CIZI"))
    a.key("q", mods=("ctrl",), settle=0)
    wait_modal(ctx, UNSAVED)
    press(ctx, "Save All", UNSAVED, settle=0)
    m, t = wait_modal(ctx, CHANGED)
    ctx.check(m is not None, "a foreign change asks (%s)" % t)
    press(ctx, "Save As...", CHANGED, settle=6)
    other = os.path.join(ctx.work, "jinam.mzt")
    confirm_name(ctx, other)
    ctx.check(wait_names(other, ["BETA", "GAMA"]) == ["BETA", "GAMA"], "Save As writes the edited tape")
    ctx.check(a.wait_exit() == 0, "the program then finishes exiting (open dialogs %s)" % (
        [x[0] for x in modals(a)] if a.alive() else "-"))
    ctx.check(tapes.names(ctx.other) == ["DVA", "TRI"], "the second tape is saved too (%s)" % tapes.names(ctx.other))


def scen_exit_same_names(ctx):
    """Seznam při ukončení rozliší dvě pásky stejného jména z různých složek."""
    a = start(ctx)
    other = tapes.write(os.path.join(ctx.work, "jinde", "demo.mzt"), tapes.mzf("JEDNA", 200, 7), tapes.mzf("DVA", 200, 8))
    remove(ctx, 1)
    a.drop_icon(other)
    end = time.time() + 5
    while time.time() < end and not a.has_text("JEDNA"):
        time.sleep(0.1)
    a.settle(8)
    remove(ctx, 1, detached(a)[0])  # puštění na ikonu otevřelo druhé okno
    a.key("q", mods=("ctrl",), settle=0)
    m, t = wait_modal(ctx, UNSAVED)
    text = " ".join(t).replace("\\", "/")
    ctx.check(m is not None and text.count("demo.mzt") == 2 and "jinde" in text, "the list tells the two tapes apart (%s)" % t)
    a.shot("list")


if __name__ == "__main__":
    L = [(k[5:], v) for k, v in list(globals().items()) if k.startswith("scen_") and callable(v)]
    runner.run(L, sys.argv[1], sys.argv[2:])

"""Dotazy a klávesnice: poloha dotazu, ukončení, Esc v otevřeném seznamu, minimalizované okno, mezerník v dotazu."""
import os
import subprocess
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



def _on_top(ctx, part, what):
    """Ověří, že modál `part` je vidět: myš nad jeho středem je v jeho okně systému. Vrací jeho viewport."""
    a = ctx.app
    s = a.read()
    d = next(x for x in s["windows"] if part in x["name"])
    vp = next(v for v in s["viewports"] if v["id"] == d["viewport"])
    x, y = a.to_screen(d["pos"][0] + d["size"][0] / 2, d["pos"][1] + d["size"][1] / 2, vp)
    a.move(x, y)
    a.settle(4)
    s = a.read()
    ctx.check(s["io"]["mouse_viewport"] == d["viewport"],
              "%s is on top (modal in viewport %s, mouse over %s, main %s, window %s)"
              % (what, d["viewport"], s["io"]["mouse_viewport"], s["viewports"][0]["id"], system.window_at(x, y)))
    return d["viewport"]


def scen_settings_from_detached(ctx):
    """Nastavení otevřené z odpojeného okna je vidět a po zavření má klávesnici zase toto okno."""
    w = two(ctx)
    a = ctx.app
    a.activate(w)
    menu(ctx, w, "File", "Settings...")
    m, _ = wait_modal(ctx, "###settings")
    ctx.check(m is not None, "Settings opens from the second window")
    if m is None:
        return
    _on_top(ctx, "###settings", "Settings")
    a.shot("settings")
    # Klik do hlavního okna a zpět: Nastavení se nesmí vložit do hlavního okna a schovat pod odpojené.
    s = a.read()
    main = s["viewports"][0]
    a.click_xy(*a.to_screen(main["pos"][0] + 8, main["pos"][1] + main["size"][1] - 12, main))
    a.settle(8)
    s = a.read()
    vw = a.viewport_of_window(w, s)
    a.click_xy(*a.to_screen(vw["pos"][0] + 12, vw["pos"][1] + vw["size"][1] - 12, vw))
    a.settle(10)
    _on_top(ctx, "###settings", "Settings after a click into the main window and back")
    a.shot("settings-back")
    a.key("esc", settle=10)
    ctx.check(not modals(a), "Esc closes Settings")
    nav = a.read()["io"]["nav_window"]
    ctx.check(w in nav, "the keyboard returns to the second window (%s)" % nav)
    a.key("2", mods=("ctrl",), settle=8)
    ctx.check(len(rows(a, w)) == 3 and len(rows(a, MAIN)) == 3, "Ctrl+2 still belongs to the second window")



def scen_question_after_click_main(ctx):
    """Dotaz v odpojeném okně: klik do hlavního okna ho nesmí schovat, okno s dotazem se vrátí do popředí."""
    w = two(ctx)
    a = ctx.app
    a.activate(w)
    click_row(ctx, 1, w)
    a.key("delete", settle=8)
    m, _ = wait_modal(ctx, REMOVE)
    ctx.check(m is not None, "Delete asks in the second window")
    s = a.read()
    main = s["viewports"][0]
    a.click_xy(*a.to_screen(main["pos"][0] + 8, main["pos"][1] + main["size"][1] - 12, main))
    a.settle(10)
    _on_top(ctx, REMOVE, "the question after a click into the main window")
    a.key("esc", settle=8)
    ctx.check(not modals(a) and len(rows(a, w)) == 3, "Esc cancels the question")



def scen_drop_into_other_window(ctx):
    """MZF puštěný na řádek neaktivního okna: Vložit MZF je v tom okně a po odpovědi mu patří klávesnice i Ctrl+S."""
    w = two(ctx)
    a = ctx.app
    a.activate(MAIN)
    a.settle(6)
    novy = tapes.write(os.path.join(ctx.work, "novy.mzf"), tapes.mzf("NOVY", 120, 9))
    s = a.read()
    r = rows(a, w, s)[0]["rect"]
    win = next(x for x in s["windows"] if not x["child"] and w in x["name"])
    a.drop(w, novy, at=(((r[0] + r[2]) / 2 - win["pos"][0]) / win["size"][0],
                        ((r[1] + r[3]) / 2 - win["pos"][1]) / win["size"][1]))
    m, _ = wait_modal(ctx, "Put MZF")
    ctx.check(m is not None, "a dropped MZF opens Put MZF (%s)" % [x[0] for x in modals(a)])
    if m is None:
        return
    s = a.read()
    d = next(x for x in s["windows"] if "Put MZF" in x["name"])
    ctx.check(d["viewport"] == a.viewport_of_window(w, s)["id"], "Put MZF belongs to the window it was dropped into")
    _on_top(ctx, "Put MZF", "Put MZF")
    press(ctx, "Preview combined tape", "Put MZF", settle=10)
    a.wait(lambda s: any(t["t"] == "Insert at" for t in s["texts"] if "Put MZF" in t["win"] and t["vis"]), 8,
           "the preview is ready")
    press(ctx, "Insert at", "Put MZF", settle=12)
    ctx.check(not modals(a) and len(rows(a, w)) == 4, "Insert at inserts the program (%d rows, %s)" % (
        len(rows(a, w)), [x[0] for x in modals(a)]))
    nav = a.read()["io"]["nav_window"]
    ctx.check(w in nav, "the keyboard belongs to the window with the new program (%s)" % nav)
    a.key("s", mods=("ctrl",), settle=10)
    end = time.time() + 5
    while time.time() < end and "NOVY" not in tapes.names(ctx.other):
        time.sleep(0.1)
    ctx.check(sorted(tapes.names(ctx.other)) == ["DVA", "JEDNA", "NOVY", "TRI"],
              "Ctrl+S saves the tape with the new program (%s)" % tapes.names(ctx.other))
    ctx.check(tapes.names(ctx.tape) == ["ALFA", "BETA", "GAMA"], "the first tape is untouched")



def scen_put_by_keyboard(ctx):
    """Put MZF jde dokončit klávesnicí: po náhledu zůstane fokus na hlavní volbě s novým popiskem."""
    a = start(ctx)
    novy = tapes.write(os.path.join(ctx.work, "novy.mzf"), tapes.mzf("NOVY", 120, 9))
    s = a.read()
    r = rows(a, MAIN, s)[0]["rect"]
    win = next(x for x in s["windows"] if not x["child"] and x["name"].startswith(MAIN))
    a.drop(MAIN, novy, at=(((r[0] + r[2]) / 2 - win["pos"][0]) / win["size"][0],
                           ((r[1] + r[3]) / 2 - win["pos"][1]) / win["size"][1]))
    m, _ = wait_modal(ctx, "Put MZF")
    ctx.check(m is not None, "a dropped MZF opens Put MZF")
    if m is None:
        return
    ctx.check(focus_button(ctx, "Preview combined tape", "Put MZF", key="tab", limit=12) is not None,
              "Tab reaches Preview combined tape")
    a.key("enter", settle=6)
    a.wait(lambda s: any(t["t"] == "Insert at" for t in s["texts"] if "Put MZF" in t["win"] and t["vis"]), 8,
           "the preview is ready")
    a.settle(4)
    ctx.check(focused(a, "Put MZF") == "Insert at", "the keyboard stays on the main choice (%s)" % focused(a, "Put MZF"))
    a.key("enter", settle=12)
    ctx.check(not modals(a) and len(rows(a)) == 4, "Enter inserts the program (%d rows)" % len(rows(a)))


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



def _quiet_under(ctx, title, keys, extra=None):
    """Stiskne zkratky pod dotazem `title` a ověří, že žádná nic neudělala.

    Dotaz musí zůstat jediným modálem, okna a počet záznamů se nesmí změnit a aplikace nesmí nic otevřít
    v systému. `extra(s)` může přidat vlastní podmínku nad stavem okna.
    """
    a = ctx.app
    s0 = a.read()
    names0 = {w["name"] for w in s0["windows"] if not w["child"]}
    count0 = len(rows(a, s=s0))
    urls0 = len(clickapp.opened_urls() or [])
    for k, mods in keys:
        a.key(k, mods=mods, settle=6)
        s = a.read()
        top = [w["name"] for w in s["windows"] if w["modal"]]
        names = {w["name"] for w in s["windows"] if not w["child"]}
        ok = len(top) == 1 and title in top[0] and names == names0 and len(rows(a, s=s)) == count0
        if extra:
            ok = ok and extra(s)
        ctx.check(ok, "%s does nothing under the question (%s, %s)" %
                  ("+".join(mods + (k,)), top, sorted(names ^ names0)))
    ctx.check(len(clickapp.opened_urls() or []) == urls0, "nothing was opened in the system (%s)" % (clickapp.opened_urls() or [])[urls0:])


def scen_shortcuts_under_question(ctx):
    """Globální zkratky a zkratky panelů pod otevřeným dotazem nic neprovedou a dotaz zůstane nahoře."""
    a = start(ctx)
    remove(ctx, 1)
    a.settle(6)
    click_row(ctx, 1)
    a.key("delete", settle=8)
    m, _ = wait_modal(ctx, REMOVE)
    ctx.check(m is not None, "Delete asks before removing")
    _quiet_under(ctx, REMOVE, [("z", ("ctrl",)), ("y", ("ctrl",)), ("z", ("ctrl", "shift")), ("e", ("ctrl",)),
                               ("o", ("ctrl",)), ("s", ("ctrl",)), ("s", ("ctrl", "shift")), ("b", ("ctrl",)),
                               ("p", ("ctrl",)), ("n", ("ctrl",)), ("n", ("ctrl", "shift")), ("t", ("ctrl", "shift")),
                               ("w", ("ctrl",)), ("r", ("ctrl",)), ("f5", ()), ("f1", ()), ("f1", ("shift",)),
                               ("q", ("ctrl",))])
    a.key("esc", settle=10)
    ctx.check(not modals(a), "after Esc no other question follows (%s)" % [m[0] for m in modals(a)])
    ctx.check(a.alive() and len(rows(a)) == 2, "the program runs on with the removal kept (%d)" % len(rows(a)))
    # Totéž pod ostatními druhy modálních oken: Nastavení, dávka a prohlížeč souborů.
    short = [("z", ("ctrl",)), ("e", ("ctrl",)), ("s", ("ctrl",)), ("w", ("ctrl",)), ("n", ("ctrl",)), ("f5", ()),
             ("q", ("ctrl",))]
    for what, part, open_it in (("Settings", "###settings", lambda: menu(ctx, MAIN, "File", "Settings...")),
                                ("Batch", "Batch conversion", lambda: a.key("b", mods=("ctrl",), settle=10)),
                                ("Open", "##tape", lambda: a.key("o", mods=("ctrl",), settle=10))):
        open_it()
        m, _ = wait_modal(ctx, part)
        ctx.check(m is not None, "%s opens as a modal window (%s)" % (what, [x[0] for x in modals(a)]))
        if m:
            _quiet_under(ctx, part, short)
        a.key("esc", settle=10)
        ctx.check(not modals(a), "Esc closes %s (%s)" % (what, [x[0] for x in modals(a)]))
    a.key("z", mods=("ctrl",), settle=8)
    ctx.check(len(rows(a)) == 3, "without the question Ctrl+Z undoes the removal (%d)" % len(rows(a)))
    a.key("y", mods=("ctrl",), settle=8)


def scen_player_keys_under_question(ctx):
    """Klávesy přehrávače (mezerník, I, O) v panelu Signal pod dotazem nic neprovedou, bez dotazu ano."""
    wav = tapes.recording(os.path.join(ctx.work, "nahravka.wav"))
    a = ctx.start(wav)
    a.click_text("Signal", win=MAIN, settle=10)
    end = time.time() + 10
    while time.time() < end and not a.texts("Set in", win=MAIN):
        time.sleep(0.1)
    ctx.check(bool(a.texts("Set in", win=MAIN)), "Signal shows the player")
    a.click_text("Click to seek. Drag to select. Ctrl + wheel to zoom.", win=MAIN, settle=6)  # fokus do přehrávače, jinak jeho zkratky neplatí ani bez dotazu
    a.key("m", settle=8)
    a.key("w", mods=("ctrl",), settle=8)
    m, _ = wait_modal(ctx, UNSAVED)
    ctx.check(m is not None, "Ctrl+W asks about the new marker")

    def idle(s):
        """Přehrávač nehraje a nemá vybraný úsek."""
        playing = any("Pause" in clickapp.strip_id(i["label"]) for i in s["items"] if i["vis"])
        marked = any(t["t"].startswith("Selected:") for t in s["texts"] if t["vis"])
        return not playing and not marked

    _quiet_under(ctx, UNSAVED, [("space", ()), ("i", ()), ("o", ())], idle)
    a.key("esc", settle=8)
    a.key("i", settle=8)
    s = a.read()
    ctx.check(not idle(s), "without the question I marks the start of a selection (%s)" %
              [t["t"] for t in s["texts"] if t["vis"] and ("Selected" in t["t"] or "Click to" in t["t"])])



def _forward(ctx, a, *files):
    """Spustí program podruhé nad nastavením `a` (bez --new-process) a počká, až soubory předá a skončí."""
    env = dict(os.environ)
    env["PATH"] = system.env_path(env)
    env["TAPEMZ_CONFIG_DIR"] = a.cfg_dir
    env["SDL_AUDIO_DRIVER"] = "dummy"
    env.pop("TAPEMZ_CLICK_PROBE_FILE", None)
    p = subprocess.Popen([a.exe] + [os.path.abspath(f) for f in files], cwd=a.cwd, env=env,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        rc = p.wait(10)
    except subprocess.TimeoutExpired:
        p.kill()
        p.wait(5)
        rc = None
    ctx.check(rc == 0, "the second launch hands the files over and exits (rc %s)" % rc)


def _cover(ctx):
    """Spustí jiný program (samostatnou instanci s vlastním nastavením) přes okna `ctx.app`; vrací ho."""
    b = ctx.launch(tag="b", cfg_dir=os.path.join(ctx.work, "cfgb"))
    b.place_main(*ctx.main_rect)
    b.ensure_foreground()
    a = ctx.app
    fg = system.foreground()
    ctx.check(fg and not a.our_hwnd(fg), "another program covers the window")
    return b


def _ours_on_top(a, timeout=5.0):
    """Počká, až popředí patří oknu `a`; vrací hwnd popředí, nebo None."""
    end = time.time() + timeout
    while True:
        fg = system.foreground()
        if fg and a.our_hwnd(fg):
            return fg
        if time.time() > end:
            return None
        time.sleep(0.1)


def _opened(s, name="zvenku.mzt"):
    """Páska je otevřená: jméno souboru je v hlavičce okna. Jména záznamů kreslí seznam glyfy MZ-CG (sonda je nevidí)
    a inspektor s textovým jménem se v malém okně nevykreslí."""
    return any(t["t"] == name for t in s["texts"])


def scen_launch_raises_window(ctx):
    """Soubor od druhého spuštění se otevře do prázdného okna a to okno přijde do popředí, i když ho kryje jiný program."""
    a = ctx.start()
    a.settle(6)
    _cover(ctx)
    other = tapes.write(os.path.join(ctx.work, "zvenku.mzt"), tapes.mzf("ZVENKU", 200, 3))
    _forward(ctx, a, other)
    a.wait(_opened, 6, "zvenku.mzt is open")
    ctx.check(len(rows(a)) == 1, "the empty window shows the tape (%d rows)" % len(rows(a)))
    ctx.check(_ours_on_top(a) is not None, "the window with the tape comes to the front (%s)" % system.foreground())


def scen_launch_under_question(ctx):
    """Soubor od druhého spuštění pod otevřeným dotazem: okno s dotazem přijde do popředí, soubor se otevře po dotazu."""
    a = start(ctx)
    remove(ctx, 1)
    a.key("w", mods=("ctrl",), settle=8)
    m, _ = wait_modal(ctx, UNSAVED)
    ctx.check(m is not None, "Ctrl+W asks about unsaved changes")
    _cover(ctx)
    other = tapes.write(os.path.join(ctx.work, "zvenku.mzt"), tapes.mzf("ZVENKU", 200, 3))
    _forward(ctx, a, other)
    fg = _ours_on_top(a)
    ctx.check(fg is not None, "the window with the question comes to the front (%s)" % system.foreground())
    ctx.check(any(UNSAVED in x[0] for x in modals(a)), "the question is still open")
    ctx.check(not _opened(a.read()), "the file waits for the question")
    if fg is None:
        return
    a.key("esc", settle=10)
    a.wait(_opened, 6, "zvenku.mzt opens after the question")
    ctx.check(_ours_on_top(a) is not None, "the window with the tape is in front (%s)" % system.foreground())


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

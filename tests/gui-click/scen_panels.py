"""Pracovní panely ze společných prvků: formulář Exportu, jeho náhled a čitelnost v úzkém okně."""
import os
import sys
import time

import runner
import tapes
from scen_core import start
from steps import *

VIEW = "/view"  # okno panelu; stejné popisky má i navigace vlevo


def edges(a):
    """Pravý okraj panelu a prvky, které přes něj přečnívají."""
    s = a.read()
    view = next(w for w in s["windows"] if w["name"].split("/")[-1].startswith("view_"))
    right = view["pos"][0] + view["size"][0]
    return [i["label"] for i in a.items(win=VIEW, s=s) if i["rect"][2] > right + 1]


def scen_export_form(ctx):
    """Popisky jsou vlevo od polí, volba cíle změní formulář, náhled nabídne uložení až po souhlasu."""
    a = start(ctx)
    a.key("8", mods=("ctrl",), settle=10)
    label = a.find_text("Target", win=VIEW)
    field = a.find_text("Audio / mono", win=VIEW)
    ctx.check(label["rect"][2] < field["rect"][0] and abs(label["rect"][1] - field["rect"][1]) < 8,
              "the label is left of its field (%s, %s)" % (label["rect"], field["rect"]))
    a.click_text("Audio / mono", win=VIEW, settle=6)
    a.click_text("MZT", win="##Combo", settle=8)
    ctx.check(not a.has_text("Sample rate", win=VIEW), "MZT hides the audio settings")
    press(ctx, "Preview export", VIEW, settle=20)
    a.wait(lambda s: a.has_text("Accept conversion and listed losses", win=VIEW, s=s), what="preview")
    ctx.check(enabled(a, "Save as new file...", VIEW) is False, "saving waits for the consent")
    a.click_text("Accept conversion and listed losses", win=VIEW, settle=8)
    ctx.check(enabled(a, "Save as new file...", VIEW) is True, "the consent allows saving")
    a.shot_all("export")


def scen_panels_narrow(ctx):
    """Úzké německé okno: formulář Exportu i Úprav se vejde na šířku a dlouhé popisky se zalomí."""
    a = start(ctx, conf="language=de\n")
    a.place_main(40, 40, 700, 620)
    for key in ("8", "6"):
        a.key(key, mods=("ctrl",), settle=10)
        a.shot_all("narrow-" + key)
        wide = edges(a)
        ctx.check(not wide, "Ctrl+%s: nothing sticks out on the right (%s)" % (key, wide))


def scen_hidden_task(ctx):
    """Export dokončený ve skryté pásce neblokuje Nastavení a po návratu ukáže svůj náhled."""
    big = tapes.write(os.path.join(ctx.work, "velka.mzt"), *[tapes.mzf("P%03d" % i, 60000, i) for i in range(6)])
    small = tapes.write(os.path.join(ctx.work, "mala.mzt"), tapes.mzf("MALA"))
    a = ctx.start(small, big)
    a.wait(lambda s: len(a.texts("velka.mzt", win=MAIN, s=s)) > 0, what="the second tape")
    a.key("8", mods=("ctrl",), settle=8)
    press(ctx, "Preview export", VIEW, settle=0)
    a.wait(lambda s: a.texts("Cancel", win=VIEW, s=s), what="the running export")
    a.key("p", mods=("ctrl",), settle=6)
    a.type_text("mala")
    a.key("enter", settle=6)
    ctx.check(not a.has_text("Rendered:", win=MAIN) and a.texts("mala.mzt", win=MAIN), "the other tape is shown")
    time.sleep(8)
    menu(ctx, MAIN, "File", "Settings...", settle=10)
    ctx.check(enabled(a, "Save", "Settings"), "Settings can be saved when the hidden export is done")
    a.key("esc", settle=8)
    a.key("p", mods=("ctrl",), settle=6)
    a.type_text("velka")
    a.key("enter", settle=10)
    ctx.check(a.has_text("Accept conversion and listed losses", win=VIEW), "the first tape shows its preview")


def scen_emulator_profile(ctx):
    """Kopie pro emulátor patří do složky profilu z TAPEMZ_CONFIG_DIR, ne do skutečného profilu uživatele."""
    folder = os.path.join(ctx.work, "emu")
    os.makedirs(folder)
    exe = os.path.join(folder, "mz800emu")
    with open(exe, "w", newline="\n") as f:
        f.write("#!/bin/sh\nexit 0\n")
    os.chmod(exe, 0o755)
    home = os.path.join(ctx.work, "home")
    a = start(ctx, extra_env={"XDG_DATA_HOME": home})
    a.key("9", mods=("ctrl",), settle=10)
    label = a.find_text("Emulator folder", win=VIEW)
    fields = [i for i in a.items(win=VIEW) if abs(i["rect"][1] - label["rect"][1]) < 12 and i["rect"][0] > label["rect"][2]]
    a.click_xy(*a.center(fields[0]))
    a.key("a", mods=("ctrl",))
    a.type_text(folder)
    a.key("enter", settle=6)
    press(ctx, "Open in emulator", VIEW, settle=10)
    ctx.check(a.wait(lambda s: a.has_text("Emulator started.", win=VIEW, s=s), what="the emulator") is not None, "the emulator started")

    def copies(root):
        return [os.path.join(d, n) for d, _, names in os.walk(root) for n in names if n.startswith("tape.")]
    ctx.check(len(copies(a.cfg_dir)) == 1, "the copy is in the selected profile (%s)" % copies(a.cfg_dir))
    ctx.check(not copies(home), "nothing is written to the real profile (%s)" % copies(home))


def scen_report_fix(ctx):
    """Zpráva ukáže počet nálezů a z vybraného nálezu vede k jeho opravě v Edit."""
    path = os.path.join(ctx.work, "bad.tap")
    with open(path, "wb") as out:
        out.write(bytes([3, 0, 0xFF, 1, 0xFE, 3, 0, 0xFF, 1, 0]))
    a = ctx.start(path)
    a.key("4", mods=("ctrl",), settle=10)
    ctx.check(a.has_text("2 entries", win=VIEW) and a.has_text("1 issues", win=VIEW), "the summary counts entries and issues")
    ctx.check(a.has_text(regex="^Checked at [0-9:]{8}$", win=VIEW), "the time of the check is shown")
    a.shot("report")
    a.click_text("Review XOR", settle=10)
    press(ctx, "Replace ZX checksum only", VIEW, settle=10)
    a.key("4", mods=("ctrl",), settle=10)
    ctx.check(a.has_text("No issues", win=VIEW), "the repaired tape has no issues")
    a.key("s", mods=("ctrl",), settle=10)
    data = open(path, "rb").read()
    ctx.check(data == bytes([3, 0, 0xFF, 1, 0xFE, 3, 0, 0xFF, 1, 0xFE]), "only the checksum changed (%s)" % data.hex())


if __name__ == "__main__":
    L = [(k[5:], v) for k, v in list(globals().items()) if k.startswith("scen_") and callable(v)]
    runner.run(L, sys.argv[1], sys.argv[2:])

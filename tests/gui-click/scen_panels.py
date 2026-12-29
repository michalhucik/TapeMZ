"""Pracovní panely ze společných prvků: formulář Exportu, jeho náhled a čitelnost v úzkém okně."""
import os
import struct
import sys
import time

import runner
import tapes
from scen_core import confirm_name, start
from steps import *

RECORD = "Record audio"
SETTINGS = "###settings"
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


def _player(ctx, conf):
    """Otevře nahrávku v panelu Signal s ovladačem zvuku dummy a daným nastavením linky, vrátí aplikaci."""
    wav = tapes.recording(os.path.join(ctx.work, "nahravka.wav"), seconds=20)
    a = ctx.start(wav, conf=conf, extra_env={"SDL_AUDIO_DRIVER": "dummy"})
    a.key("3", mods=("ctrl",), settle=10)
    a.wait(lambda s: a.texts("Send to computer", win=MAIN, s=s), what="the target switch in the bar")
    return a


def scen_send_refused(ctx):
    """Bez linky a s chybějícím zařízením odesílání nejde zvolit, důvod je v dotazu a poslech zůstane."""
    for conf, reason in (("", "Set the output to the computer in Settings first."),
                         ("audio_out=0/1/No such output\n", "Output to the computer is not available.")):
        a = _player(ctx, conf)
        a.click_text("Send to computer", win=MAIN, settle=10)
        m, _ = wait_modal(ctx, "Playback output")
        ctx.check(m is not None and a.has_text(reason), "the refusal says: %s" % reason)
        a.key("esc", settle=8)
        ctx.check(not a.has_text(regex="^Sending at"), "the tape stays on Listen")
        a.click_text("Send to computer", win=MAIN, settle=10)
        wait_modal(ctx, "Playback output")
        press(ctx, "Open Settings", "Playback output", settle=10)
        m, _ = wait_modal(ctx, SETTINGS)
        ctx.check(m is not None and len(modals(a)) == 1, "Open Settings leads to the Settings dialog")
        a.key("esc", settle=8)
        ctx.check(not modals(a), "Esc closes Settings and the refusal does not return")
        a.kill()


def scen_send_to_computer(ctx):
    """Cíl v panelu i v liště je týž. Odesílání ukáže úroveň linky, přepnutí zpět na poslech ho zastaví."""
    a = _player(ctx, "audio_out=0/1/System audio playback device\naudio_out_level=40\n")
    a.click_text("Send to computer", win=MAIN, settle=10)
    ctx.check(a.has_text("Sending at 40 %", win=MAIN) and enabled(a, "Monitor", MAIN), "the bar shows the level and Monitor")
    press(ctx, "Play", MAIN, settle=10)
    ctx.check(enabled(a, "Pause", MAIN), "the tape plays to the line")
    ctx.check(a.has_text("25 %", win=MAIN), "the bar has the monitoring volume")
    a.shot("sending")
    a.click_text("Monitor", win=MAIN, settle=10)
    m, _ = wait_modal(ctx, "Playback output")
    ctx.check(m is not None and a.has_text("Monitoring needs a listening device other than the line to the computer."),
              "monitoring to the line itself is refused")
    a.key("esc", settle=8)
    ctx.check(enabled(a, "Pause", MAIN), "the refusal does not stop sending")
    # Přepínač v panelu je pod průběhem signálu, dojde se k němu kolečkem.
    x, y = a.center_text(a.find_text(regex="^Selected:|^Click to seek", win=VIEW))
    a.wheel(x, y, -20)
    a.settle(10)
    ctx.check(a.has_text("Playback output", win=VIEW), "the panel has the same switch")
    ctx.check(a.has_text("Monitoring volume", win=VIEW), "the panel has the monitoring volume")
    a.shot("sending-panel")
    a.click_text("Listen", win=VIEW, settle=10)
    ctx.check(enabled(a, "Play", MAIN) and not a.has_text(regex="^Sending at"), "Listen stops sending")
    press(ctx, "Play", MAIN, settle=10)
    m, _ = wait_modal(ctx, "Playback output")
    ctx.check(m is not None and a.has_text("Listening would play to the line to the computer. "
                                           "Choose a listening device in Settings."), "listening on the line is refused")
    press(ctx, "Open Settings", "Playback output", settle=10)
    m, _ = wait_modal(ctx, SETTINGS)
    ctx.check(m is not None, "the refusal leads to Settings")


def _pick(ctx, current, wanted):
    """Zvolí položku ve výběru oddílu Audio, který teď ukazuje `current`."""
    ctx.app.click_text(current, win=SETTINGS, settle=6)
    ctx.app.click_text(wanted, win="##Combo", settle=8)


def scen_settings_audio(ctx):
    """Oddíl Audio: zařízení linky, měřidlo, tón a příposlech nad konceptem, Cancel nic neuloží, Save ano."""
    out, inp = "System audio playback device", "System audio recording device"
    note = "The system default output is the line to the computer. Sounds of other programs will reach it."
    a = start(ctx, extra_env={"SDL_AUDIO_DRIVER": "dummy"})
    conf = os.path.join(a.cfg_dir, "desktop.conf")

    def saved(key):
        with open(conf, encoding="utf-8") as f:
            return next((line.rstrip("\n").split("=", 1)[1] for line in f if line.startswith(key + "=")), None)

    def opened():
        menu(ctx, MAIN, "File", "Settings...")
        m, _ = wait_modal(ctx, SETTINGS)
        ctx.check(m is not None, "File > Settings opens the dialog")
        x, y = a.center_text(a.find_text("Inspector", win=SETTINGS))
        a.wheel(x, y, -3)
        a.settle(10)

    def bottom():
        w = next(w for w in a.read()["windows"] if "##options" in w["name"])
        a.wheel(w["pos"][0] + w["size"][0] / 2, w["pos"][1] + w["size"][1] / 2, -3)
        a.settle(10)

    opened()
    ctx.check(not a.has_text(note, win=SETTINGS), "no warning without a line")
    ctx.check(not enabled(a, "Test tone", SETTINGS), "no test tone without an output")
    _pick(ctx, "Not set", out)
    ctx.check(enabled(a, "Test tone", SETTINGS), "the output allows the test tone")
    press(ctx, "Test tone", SETTINGS)
    _pick(ctx, "Not set", inp)
    bottom()
    ctx.check(a.has_text(note, win=SETTINGS), "the warning about the system default output is shown")
    ctx.check(a.has_text(regex="^Samples at limits", win=SETTINGS) and enabled(a, "Monitor", SETTINGS), "the input meter runs")
    a.shot("settings-audio")
    press(ctx, "Monitor", SETTINGS)
    ctx.check(a.has_text("Monitoring needs a listening device other than the line to the computer.", win=SETTINGS) and
              a.has_text("Monitoring is off.", win=SETTINGS), "the line itself is not used for listening")
    a.key("esc", settle=10)
    ctx.check(not modals(a) and not (os.path.exists(conf) and saved("audio_out")), "Esc saves nothing")
    opened()
    _pick(ctx, "Not set", out)
    _pick(ctx, "Not set", inp)
    press(ctx, "Save", SETTINGS, settle=10)
    ctx.check(not modals(a) and saved("audio_out") == "0/1/" + out and saved("audio_in") == "0/1/" + inp,
              "Save stores both devices (%s, %s)" % (saved("audio_out"), saved("audio_in")))
    opened()
    ctx.check(a.has_text(out, win=SETTINGS) and a.has_text(inp, win=SETTINGS), "the saved devices are shown again")
    a.key("esc", settle=8)
    a.key("r", mods=("ctrl",), settle=10)
    wait_modal(ctx, RECORD)
    ctx.check(a.has_text(inp, win=RECORD) and a.has_text("Left", win=RECORD),
              "the recorder uses the new line without a restart")


def scen_settings_audio_missing(ctx):
    """Chybějící zařízení zůstane vybrané a dialog funguje dál.

    Sestavení pro proklikávání si samo vynutí ovladač dummy, i když mu prostředí řekne o jiný. Neexistující ovladač
    to ukáže bezpečně: bez pojistky by nebyla žádná zařízení, skutečné se neotevře v žádném případě."""
    conf = "audio_out=0/1/No such output\naudio_in=0/1/No such input\n"
    for driver in ("dummy", "missing-driver"):
        a = start(ctx, conf=conf, extra_env={"SDL_AUDIO_DRIVER": driver})
        menu(ctx, MAIN, "File", "Settings...")
        wait_modal(ctx, SETTINGS)
        x, y = a.center_text(a.find_text("Inspector", win=SETTINGS))
        a.wheel(x, y, -3)
        a.settle(10)
        ctx.check(a.has_text("No such output (unavailable)", win=SETTINGS) and a.has_text("No such input (unavailable)", win=SETTINGS),
                  "%s: missing devices stay selected" % driver)
        ctx.check(not enabled(a, "Test tone", SETTINGS), "%s: no test tone" % driver)
        a.shot("missing-" + driver)
        a.click_text("No such output (unavailable)", win=SETTINGS, settle=6)
        ctx.check(a.has_text("System audio playback device", win="##Combo"), "%s: only virtual devices are offered" % driver)
        a.key("esc", settle=6)
        a.key("esc", settle=8)
        ctx.check(not modals(a), "%s: Esc closes Settings" % driver)
        a.kill()


def _record(ctx, conf):
    """Otevře dialog záznamu s ovladačem zvuku dummy a daným nastavením linky, vrátí aplikaci."""
    a = start(ctx, conf=conf, extra_env={"SDL_AUDIO_DRIVER": "dummy"})
    a.key("r", mods=("ctrl",), settle=10)
    m, _ = wait_modal(ctx, RECORD)
    ctx.check(m is not None, "Ctrl+R opens the recorder")
    return a


def scen_record_line(ctx):
    """Dialog záznamu předvolí linku, měří a nabízí polaritu i příposlech už před záznamem a za záznamu."""
    a = _record(ctx, "audio_in=0/1/System audio recording device\naudio_in_invert=1\n")
    ctx.check(a.has_text("System audio recording device", win=RECORD), "the line input is preselected")
    ctx.check(all(a.has_text(t, win=RECORD) for t in ("Left", "Right", "Samples at limits: 0")),
              "the level meter runs before recording")
    ctx.check(enabled(a, "Invert polarity", RECORD) and enabled(a, "Monitor", RECORD), "polarity and Monitor are available")
    ctx.check(a.has_text("Monitoring is off.", win=RECORD) and a.has_text("Monitoring is delayed and not exact.", win=RECORD),
              "monitoring starts switched off")
    press(ctx, "Monitor", RECORD)
    ctx.check(a.has_text("Monitoring is on.", win=RECORD), "Monitor switches monitoring on")
    ctx.check(a.has_text("25 %", win=RECORD), "the monitoring volume starts at 25 %")
    x, y = a.center_text(a.find_text("25 %", win=RECORD))
    a.click_xy(x - 60, y)  # drážka posuvníku vlevo od hodnoty
    a.settle(6)
    ctx.check(not a.has_text("25 %", win=RECORD) and a.has_text(regex="^[1-9][0-9] %$", win=RECORD),
              "the slider changes the monitoring volume")
    a.shot("record-ready")
    press(ctx, "Choose file and record...", RECORD, settle=10)
    path = os.path.join(ctx.work, "zaznam.wav")
    confirm_name(ctx, path)
    a.find_text("Stop and open WAV", win=RECORD)
    ctx.check(a.has_text("Mono", win=RECORD) and a.has_text(regex="^Samples at limits", win=RECORD), "the meter runs while recording")
    ctx.check(not enabled(a, "Invert polarity", RECORD) and a.has_text("Invert polarity", win=RECORD),
              "the polarity of a running recording is fixed")
    ctx.check(a.has_text("Monitoring is on.", win=RECORD), "monitoring continues while recording")
    press(ctx, "Monitor", RECORD)
    ctx.check(a.has_text("Monitoring is off.", win=RECORD), "Monitor switches monitoring off while recording")
    a.shot("recording")
    press(ctx, "Stop and open WAV", RECORD, settle=10)
    ctx.check(wait_gone(ctx, RECORD) and os.path.getsize(path) > 44, "the recording is saved and the dialog closes")


def scen_record_meter(ctx):
    """Signál na vstupu je na měřidle a v počtu vzorků na mezi vidět ještě před záznamem."""
    raw = os.path.join(ctx.work, "vstup.raw")
    with open(raw, "wb") as out:  # S16LE stereo 48 kHz, 60 s: vlevo obdélník na mezi rozsahu, vpravo ticho
        out.write((struct.pack("<hh", 32767, 0) * 24 + struct.pack("<hh", -32768, 0) * 24) * 60000)
    a = start(ctx, extra_env={"SDL_AUDIO_DRIVER": "disk", "SDL_AUDIO_DISK_INPUT_FILE": raw,
                              "SDL_AUDIO_DISK_OUTPUT_FILE": os.path.join(ctx.work, "vystup.raw")})
    a.key("r", mods=("ctrl",), settle=10)
    wait_modal(ctx, RECORD)
    ctx.check(a.wait(lambda s: a.has_text(regex="^Samples at limits: [1-9]", win=RECORD, s=s), 8, "samples at limits")
              is not None, "samples at limits are counted before recording")
    a.shot("record-meter")
    a.key("esc", settle=8)
    os.remove(raw)


def scen_record_missing(ctx):
    """Chybějící vstup linky zůstane vybraný a nejde nahrávat, dokud uživatel nezvolí jiný. Esc dialog zavře."""
    a = _record(ctx, "audio_in=0/1/No such input\n")
    ctx.check(a.has_text("No such input (unavailable)", win=RECORD), "the missing input stays selected")
    ctx.check(not enabled(a, "Choose file and record...", RECORD), "recording is disabled")
    ctx.check(not a.has_text("Left", win=RECORD) and not enabled(a, "Monitor", RECORD), "nothing is measured or monitored")
    a.click_text("No such input (unavailable)", win=RECORD, settle=6)
    a.click_text("Default recording device", win="##Combo", settle=8)
    ctx.check(enabled(a, "Choose file and record...", RECORD), "another source allows recording")
    ctx.check(a.has_text("Left", win=RECORD) and enabled(a, "Monitor", RECORD), "the meter runs on the other source")
    a.key("esc", settle=8)
    ctx.check(not modals(a), "Esc closes the recorder")
    a.key("r", mods=("ctrl",), settle=10)
    ctx.check(a.has_text("No such input (unavailable)", win=RECORD), "the other source was valid for one recording only")


def scen_record_narrow(ctx):
    """V nejmenším německém okně zůstane patička dialogu záznamu vidět."""
    a = start(ctx, conf="language=de\n", extra_env={"SDL_AUDIO_DRIVER": "dummy"})
    a.place_main(40, 40, 800, 560)
    a.key("r", mods=("ctrl",), settle=12)
    s = a.read()
    w = next((w for w in s["windows"] if w["modal"]), None)
    vp = next(v for v in s["viewports"] if w and v["id"] == w["viewport"])
    ctx.check(w["pos"][1] >= vp["pos"][1] and w["pos"][1] + w["size"][1] <= vp["pos"][1] + vp["size"][1],
              "the dialog fits the window (%s, %s)" % (w["size"], vp["size"]))
    ctx.check(enabled(a, "Abbrechen", w["name"]), "Cancel is visible")
    a.shot("record-narrow")


if __name__ == "__main__":
    L = [(k[5:], v) for k, v in list(globals().items()) if k.startswith("scen_") and callable(v)]
    runner.run(L, sys.argv[1], sys.argv[2:])

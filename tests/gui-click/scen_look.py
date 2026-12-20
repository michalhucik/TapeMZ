"""Prohlídka: vypíše okna, texty a snímky všech panelů. Slouží k psaní dalších scénářů."""
import os
import sys

import runner
import tapes

MAIN = "TapeMZ!"


def dump(a, name):
    a.shot(name)
    s = a.read()
    with open(os.path.join(a.shots, name + ".txt"), "w", encoding="utf-8") as f:
        for w in s["windows"]:
            f.write("W %s %s %s%s\n" % (w["name"], w["pos"], w["size"], " MODAL" if w["modal"] else ""))
        for t in s["texts"]:
            if t["vis"]:
                f.write("T %-40s %s %s\n" % (t["t"], t["rect"], t["win"]))
        for i in s["items"]:
            if i["vis"]:
                f.write("I %-40s %s %s%s\n" % (i["label"], i["rect"], i["win"], " DIS" if i["disabled"] else ""))


def scen_panels(ctx):
    tape = tapes.write(os.path.join(ctx.work, "demo.mzt"), tapes.mzf("ALFA"), tapes.mzf("BETA", 500, 3), tapes.mzf("GAMA", 40, 9))
    a = ctx.start(tape)
    a.settle(10)
    for k in "1234568":
        a.key(k, mods=("ctrl",), settle=8)
        dump(a, "panel" + k)
    a.key("comma" if False else "o", mods=("ctrl",), settle=10)
    dump(a, "browser")


def scen_empty(ctx):
    a = ctx.start()
    dump(a, "empty")


if __name__ == "__main__":
    runner.run([("panels", scen_panels), ("empty", scen_empty)], sys.argv[1], sys.argv[2:])

"""Průzkum dialogů (pomůcka při psaní scénářů)."""
import os
import sys

import runner
import tapes
from scen_look import dump
from steps import *


def start(ctx, *names):
    ctx.tape = tapes.write(os.path.join(ctx.work, "demo.mzt"), *[tapes.mzf(n, 300 + 10 * i, i) for i, n in enumerate(names or ("ALFA", "BETA", "GAMA"))])
    a = ctx.start(ctx.tape)
    a.key("2", mods=("ctrl",), settle=8)
    return a


def scen_rename(ctx):
    a = start(ctx)
    click_row(ctx, 2)
    print("selected", selected(a))
    a.key("f2", settle=8)
    dump(a, "f2")
    print(modals(a))


def scen_save(ctx):
    a = start(ctx)
    click_row(ctx, 2)
    a.key("delete", settle=8)
    dump(a, "delete")
    print(modals(a))
    a.key("enter", settle=8)
    print("after enter", modals(a), len(rows(a)))
    dump(a, "after-delete")


def scen_getput(ctx):
    a = start(ctx)
    click_row(ctx, 2)
    press(ctx, "Get MZF", MAIN)
    dump(a, "get")
    print(modals(a)[:1])


def scen_window(ctx):
    a = start(ctx)
    w = new_window(ctx)
    print(w, a.read()["viewports"], a.read()["io"]["nav_window"])
    a.shot_all("two")


def scen_hex(ctx):
    a = start(ctx)
    a.key("5", mods=("ctrl",), settle=8)
    dump(a, "hex")


def scen_settings(ctx):
    a = start(ctx)
    a.key("f1", mods=("shift",), settle=10)
    dump(a, "help")
    a.key("esc", settle=8)
    menu(ctx, MAIN, "File", "Settings...")
    dump(a, "settings")


if __name__ == "__main__":
    L = [(k[5:], v) for k, v in list(globals().items()) if k.startswith("scen_") and callable(v)]
    runner.run(L, sys.argv[1], sys.argv[2:])

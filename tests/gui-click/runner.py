"""Společný běh scénářů harnessu: záznam výsledků a snímky.

Každý scénář je funkce ``fn(ctx)``; ``ctx.check(cond, msg)`` zapíše výsledek,
``ctx.finding(msg)`` zapíše nález (možný bug) bez přerušení scénáře.
Výsledky jdou do ``<work>/results.jsonl`` a souhrn na stdout.

Návratový kód procesu: 0 = běh doběhl (i s FAIL a nálezy),
3 = běh zastavil zásah uživatele (``EXIT_USER_ACTIVITY``). Dávka skriptů za sebou musí
při nenulovém kódu skončit: bez domluvy s uživatelem se běh znovu nespouští.
"""

import json
import os
import shutil
import sys
import time
import traceback

import clickapp

#: Návratový kód procesu po zastavení běhu zásahem uživatele (pohyb myši, klávesa, přepnutí okna).
EXIT_USER_ACTIVITY = 3


class Ctx:
    """Kontext jednoho scénáře: aplikace a záznam výsledků."""

    def __init__(self, work, name):
        self.work = work
        self.name = name
        self.app = None
        self.apps = []
        self.results = []
        self.export = os.path.join(work, "export")
        os.makedirs(self.export, exist_ok=True)
        self.main_rect = (60, 60, 1500, 950)  # hlavní okno po start() v pixelech systému (scénář smí změnit)

    def start(self, *files, conf="", extra_env=None, **kw):
        """Spustí aplikaci nad vlastním adresářem nastavení a otevře `files` (cesty) jako parametry."""
        self.app = self.launch(ini_text=conf or None, extra_env=extra_env, args=[os.path.abspath(f) for f in files], **kw)
        self.app.place_main(*self.main_rect)
        return self.app

    def launch(self, **kw):
        """Spustí další instanci (argumenty clickapp.App; odlišit ji musí `tag`). Runner ji na konci scénáře ukončí."""
        a = clickapp.App(self.work, **kw)
        self.apps.append(a)
        return a.start()

    def restart(self, rc=0):
        """Po ukončení aplikace (Ctrl+Q poslal scénář s settle=0) ověří návratový kód a spustí ji nad týmž nastavením."""
        got = self.app.wait_exit()
        self.check(got == rc, "the application exits (rc %s)" % got)
        self.app.start()
        self.app.settle(4)
        return self.app

    def check(self, cond, msg):
        self.results.append({"kind": "PASS" if cond else "FAIL", "msg": msg})
        self.app and self.app.log(("PASS " if cond else "FAIL ") + msg)
        return cond

    def finding(self, msg, shot=None):
        self.results.append({"kind": "FINDING", "msg": msg, "shot": shot})
        self.app and self.app.log("FINDING " + msg)

    def note(self, msg):
        self.results.append({"kind": "NOTE", "msg": msg})


def run(scenarios, root, only=None):
    """Spustí scénáře; každý v čistém pracovním adresáři root/<jméno> (relativní root se převede na absolutní).

    Po zásahu uživatele (clickapp.UserActivity) zastaví i zbylé scénáře
    a ukončí proces kódem EXIT_USER_ACTIVITY. Jinak vrátí souhrn [(jméno, stav, výsledky)].
    """
    # Scénáře píšou cesty do dialogu souborů a posílají je programu, ten přijme jen absolutní.
    root = os.path.abspath(root)
    summary = []
    stopped = False
    for name, fn in scenarios:
        if only and name not in only:
            continue
        work = os.path.join(root, name)
        shutil.rmtree(work, ignore_errors=True)
        os.makedirs(work)
        ctx = Ctx(work, name)
        t0 = time.time()
        status = "ok"
        try:
            fn(ctx)
        except clickapp.UserActivity as e:
            status = "STOPPED (user activity): %s" % e
            ctx.results.append({"kind": "ERROR", "msg": status})
            for a in ctx.apps:
                a.kill()
            summary.append((name, status, ctx.results))
            with open(os.path.join(root, "results.jsonl"), "a", encoding="utf-8") as f:
                f.write(json.dumps({"scenario": name, "status": status, "secs": round(time.time() - t0, 1),
                                    "results": ctx.results}, ensure_ascii=False) + "\n")
            print("!!! stopped:", e)
            stopped = True
            break
        except Exception as e:  # noqa: BLE001 - zaznamenat a pokračovat
            status = "ERROR %s: %s" % (type(e).__name__, e)
            ctx.results.append({"kind": "ERROR", "msg": status, "tb": traceback.format_exc()})
            try:
                if ctx.app and ctx.app.alive():
                    ctx.app.shot_all("error")
            except Exception:  # noqa: BLE001
                pass
        finally:
            for a in ctx.apps:
                alive = a.alive()
                rc = a.proc.poll() if a.proc else None
                a.kill()
                if not alive and not a.killed and rc not in (0, None):
                    ctx.results.append({"kind": "FINDING", "msg": "app%s exited with rc %s" % (a.tag, rc)})
            ids = os.path.join(work, "ids.log")
            if os.path.exists(ids):
                with open(ids, encoding="utf-8", errors="replace") as f:
                    for line in sorted(set(f.read().splitlines())):
                        ctx.results.append({"kind": "FAIL", "msg": "duplicate ImGui ID: " + line})
        dt = time.time() - t0
        with open(os.path.join(root, "results.jsonl"), "a", encoding="utf-8") as f:
            f.write(json.dumps({"scenario": name, "status": status, "secs": round(dt, 1),
                                "results": ctx.results}, ensure_ascii=False) + "\n")
        summary.append((name, status, ctx.results))
        n = {k: sum(1 for r in ctx.results if r["kind"] == k) for k in ("PASS", "FAIL", "FINDING", "ERROR")}
        print("%-28s %5.1fs %s  pass %d fail %d finding %d" % (name, dt, status[:60], n["PASS"], n["FAIL"], n["FINDING"]))
        for r in ctx.results:
            if r["kind"] in ("FAIL", "FINDING", "ERROR"):
                print("    %s %s" % (r["kind"], r["msg"][:300]))
        sys.stdout.flush()
    if stopped:
        print("!!! run stopped by user activity, exit code %d; do not restart without agreement" % EXIT_USER_ACTIVITY)
        sys.exit(EXIT_USER_ACTIVITY)
    return summary

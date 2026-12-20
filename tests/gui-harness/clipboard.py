"""Přenos mezi dvěma procesy na vyhrazeném testovacím displeji. Přepíše schránku."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

if len(sys.argv) != 3 or sys.argv[2] != "--replace-test-clipboard":
    sys.exit("Use clipboard.py EXE --replace-test-clipboard on an isolated display.")
if os.environ.get("SDL_VIDEO_DRIVER") != "x11":
    sys.exit("Use a dedicated X11 display with SDL_VIDEO_DRIVER=x11.")

with tempfile.TemporaryDirectory() as tmp:
    marker = Path(tmp) / "ready"
    for kind in ("MZF", "MZT", "TAP", "TZX", "TMZ"):
        print("Testing system clipboard", kind, flush=True)
        env = dict(os.environ, TAPEMZ_ISOLATED_CLIPBOARD=kind,
                   TAPEMZ_SPEED_SOURCE=str(Path(__file__).resolve().parents[2] / "tests/data/speed_2x.mzt"))
        command = [sys.argv[1], "--smoke"]
        with subprocess.Popen(command + ["send", marker], env=env) as sender:
            try:
                deadline = time.monotonic() + 10
                while not marker.exists():
                    if sender.poll() is not None or time.monotonic() > deadline:
                        raise RuntimeError("Clipboard owner did not start")
                    time.sleep(0.02)
                for mode in ("insert", "append"):
                    subprocess.run(command + [mode, marker], env=env, check=True, timeout=8)
            finally:
                marker.unlink(missing_ok=True)
            if sender.wait(timeout=5):
                raise RuntimeError("Clipboard owner failed")

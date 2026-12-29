"""Záznam ze souborového vstupu SDL v oddělené složce bez přístupu ke zvukové kartě."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile


def run(exe, mode):
    """Při úspěchu vynechá dvě provozní zprávy SDL, při chybě předá celý protokol."""
    with tempfile.TemporaryDirectory(prefix="TapeMZ zvuk ") as tmp:
        env = dict(os.environ, TAPEMZ_TEST_SIGNAL=mode)
        result = subprocess.run([exe], cwd=tmp, env=env, timeout=50, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT)
        for line in result.stdout.splitlines():
            if result.returncode == 0 and (
                    line == b"ERROR: You are using the SDL disk i/o audio driver!"
                    or re.fullmatch(rb"ERROR:  Reading from file \[.*[/\\]input.raw\], format=S16LE channels=2 freq=48000\.", line)):
                continue
            print(line.decode("utf-8", errors="replace"), flush=True)
        if result.returncode:
            sys.exit(result.returncode)
        if b"stereo frames verified" not in result.stdout or list(Path(tmp).iterdir()):
            raise RuntimeError("The recorder did not verify both channels or left temporary files")


if __name__ == "__main__":
    for scenario in ("stop", "unplug", "inverted"):
        run(Path(sys.argv[1]).resolve(strict=True), scenario)

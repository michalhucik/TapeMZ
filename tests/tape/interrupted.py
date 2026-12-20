"""Ověří obnovu dávky po násilném ukončení vlastního testovacího potomka."""
from pathlib import Path
import subprocess
import sys
import tempfile
import time


def main():
    """Ukončí proces během druhého výstupu, zachová první soubor i nedokončený zápis."""
    exe = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="tapemz-crash-") as tmp:
        folder = Path(tmp)
        with subprocess.Popen([exe, "--crash"], cwd=folder, stdin=subprocess.PIPE) as writer:
            try:
                deadline = time.monotonic() + 30
                while not (folder / "paused").exists():
                    if writer.poll() is not None or time.monotonic() >= deadline:
                        raise RuntimeError("Batch did not reach the second output")
                    time.sleep(0.02)
            finally:
                if writer.poll() is None:
                    writer.kill()
                writer.wait(timeout=10)
        first = folder / "part-1.wav"
        unfinished = folder / "part-2.wav.tapemz-part"
        target = folder / "part-2.wav"
        if target.exists() or unfinished.stat().st_size != 262144:
            raise ValueError("Unexpected partial file size or premature publication")
        paths = [first, unfinished, folder / "job.tmzbatch", folder / "0.mzf", folder / "1.mzf"]
        snapshot = [(p.read_bytes(), p.stat().st_mtime_ns) for p in paths]
        subprocess.run([exe, "--resume"], cwd=folder, check=True, timeout=30)
        if target.exists() or snapshot != [(p.read_bytes(), p.stat().st_mtime_ns) for p in paths]:
            raise ValueError("Recovery changed a protected file")
        final = (folder / "part-2-2.wav").read_bytes()
        if not final.startswith(snapshot[1][0]) or len(final) <= len(snapshot[1][0]) or final == snapshot[0][0]:
            raise ValueError("Recovered output does not match the interrupted batch")
        print("Batch resumed after process termination during the second WAV")


if __name__ == "__main__":
    main()

"""Ověří souběh zapisovatelů, ochranu cíle a chyby zápisu v izolovaných adresářích."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile


def collision(exe, action, limited=False):
    """Uvolní dva procesy přes roury a ověří každý bajt cíle i úklid pracovních souborů."""
    with tempfile.TemporaryDirectory(prefix="tapemz-write-") as tmp:
        folder = Path(tmp)
        target = folder / "race.mzf"
        replacing = action == "--replace"
        if replacing:
            target.write_bytes(b"base")
        children = []
        try:
            for variant in "AB":
                children.append(subprocess.Popen(
                    [exe, action, variant], cwd=folder, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                    preexec_fn=limit_file if limited else None))
            if any(child.stdout.readline().strip() != b"Ready" for child in children):
                raise RuntimeError("Writer did not reach the start barrier")
            for child in children:
                child.stdin.write(b"!")
                child.stdin.close()
            results = [child.wait(timeout=20) for child in children]
        finally:
            for child in children:
                if child.poll() is None:
                    child.kill()
                child.wait()
                child.stdout.close()
                child.stdin.close()
        if limited:
            expected = b"base" if replacing else None
            if results != [2, 2]:
                raise RuntimeError(f"Expected two write failures: {results}")
        else:
            if sorted(results) != [0, 2]:
                raise RuntimeError(f"Expected one successful writer for {action}: {results}")
            expected = (b"A", b"B")[results.index(0)] * (1024 * 1024)
        actual = target.read_bytes() if target.exists() else None
        names = os.listdir(folder)
        if actual != expected or names != (["race.mzf"] if expected else []):
            raise RuntimeError(f"Unexpected output for {action}: {results}, {names}, "
                               f"length={len(actual or b'')}, equal={actual == expected}")


def protected_target(exe, mode):
    """Zkusí nahradit chráněný cíl a porovná obsah, identitu, čas i stav pracovního souboru."""
    with tempfile.TemporaryDirectory(prefix="tapemz-protected-") as tmp:
        folder = Path(tmp)
        target = folder / "race.mzf"
        alias = folder / "original.mzf"
        if mode == "symlink":
            alias.write_bytes(b"base")
            target.symlink_to(alias.name)
        else:
            target.write_bytes(b"base")
            if mode == "hardlink":
                os.link(target, alias)
            if mode == "readonly":
                target.chmod(0o444)
        before = target.lstat()
        try:
            result = subprocess.run([exe, "--replace", "A"], cwd=folder, input=b"!", capture_output=True, timeout=20)
            after = target.lstat()
            unchanged = (before.st_ino, before.st_mode, before.st_mtime_ns) == (
                after.st_ino, after.st_mode, after.st_mtime_ns)
            if (result.returncode != 2 or result.stdout.strip() != b"Ready" or not unchanged or
                    target.read_bytes() != b"base" or (mode != "readonly" and not target.samefile(alias)) or
                    set(os.listdir(folder)) != ({"race.mzf"} if mode == "readonly" else {"original.mzf", "race.mzf"})):
                raise RuntimeError(f"Protection failed for {mode}, result={result.returncode}")
        finally:
            if mode == "readonly":
                target.chmod(0o600)
        print(f"Protected target passed: {mode}", flush=True)


def limit_file():
    """Pouze v potomkovi na Linuxu omezí délku výstupu, zápis má vrátit chybu EFBIG."""
    import resource
    import signal
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (4096, 4096))


def main():
    """Spustí obě varianty publikování se stejnou cestou a původním otiskem."""
    exe = Path(sys.argv[1]).resolve()
    protected_target(exe, "readonly")
    protected_target(exe, "hardlink")
    if os.name == "posix":
        protected_target(exe, "symlink")
    else:
        print("SKIP: symlink test uses POSIX")
    for action in ("--create", "--replace"):
        collision(exe, action)
        if sys.platform.startswith("linux"):
            collision(exe, action, limited=True)
    print("Concurrent file creation and replacement passed")
    print("File size limit passed" if sys.platform.startswith("linux") else
          "SKIP: file size limit requires Linux")


if __name__ == "__main__":
    main()

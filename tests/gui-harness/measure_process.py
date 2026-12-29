"""Měření špičky rezidentní paměti jednotlivých testů TapeMZ! ve Windows a Linuxu."""

import ctypes
import os
import subprocess
import sys
import tempfile


def peak_windows(process):
    """Vrátí nejvyšší pracovní sadu ukončeného procesu z dosud otevřeného popisovače."""
    class Counters(ctypes.Structure):
        """Rozložení PROCESS_MEMORY_COUNTERS pro příslušnou šířku ukazatele."""
        _fields_ = [("size", ctypes.c_uint32), ("faults", ctypes.c_uint32),
                    ("peak", ctypes.c_size_t), ("rest", ctypes.c_size_t * 7)]

    counters = Counters()
    counters.size = ctypes.sizeof(counters)
    query = ctypes.WinDLL("psapi", use_last_error=True).GetProcessMemoryInfo
    query.argtypes = [ctypes.c_void_p, ctypes.POINTER(Counters), ctypes.c_uint32]
    query.restype = ctypes.c_int
    if not query(int(process._handle), ctypes.byref(counters), counters.size):
        raise ctypes.WinError(ctypes.get_last_error())
    return counters.peak


def measure(label, args, **extra):
    """Spustí jednu úlohu bez profilu uživatele a změří ji včetně inicializace procesu."""
    env = {k: v for k, v in os.environ.items() if not k.startswith("TAPEMZ_")}
    env["SDL_AUDIO_DRIVER"] = "dummy"
    env.update(extra)
    with tempfile.TemporaryFile() as log:
        with subprocess.Popen(args, env=env, stdout=log, stderr=subprocess.STDOUT) as process:
            try:
                if sys.platform.startswith("linux"):
                    import time
                    deadline = time.monotonic() + 90
                    while True:
                        pid, status, usage = os.wait4(process.pid, os.WNOHANG)
                        if pid:
                            process.returncode = os.waitstatus_to_exitcode(status)
                            peak = usage.ru_maxrss * 1024
                            break
                        if time.monotonic() >= deadline:
                            raise subprocess.TimeoutExpired(args, 90)
                        time.sleep(0.01)
                else:
                    process.wait(timeout=90)
                    peak = peak_windows(process) if sys.platform == "win32" else None
            except subprocess.TimeoutExpired:
                process.kill()
                raise
            log.seek(0)
            output = log.read()
            sys.stdout.buffer.write(output)
            if process.returncode:
                raise subprocess.CalledProcessError(process.returncode, args)
            if peak:
                print(f"{label} peak resident memory: {peak / 1048576:.2f} MiB", flush=True)
            else:
                print(f"{label} peak resident memory: unavailable", flush=True)
            return output

"""Which cores the premap opens (src/rikugame_cores.c), through the socket.

Copies of the battery core (test/batterycore.c) stand for a folder of three.
It skips when there is no desktop build, as test/proto.py does.

    python3 test/cores.py
"""
import os, shutil, socket, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN  = f"{ROOT}/build/desktop/diatom"
CORE = f"{ROOT}/build/desktop/batterycore.so"
SOCK = "/tmp/diatom-cores-check.sock"
NAMES = ("fbneo", "nestopia", "snes9x")

if not (os.path.exists(BIN) and os.path.exists(CORE)):
    print("skip: no desktop build (make PORT=desktop build/desktop/diatom build/desktop/batterycore.so)")
    sys.exit(0)

def premapped(lines, wait, **env):
    """The cores opened after these lines: from the log, once it says premapped."""
    with tempfile.TemporaryDirectory() as cores, tempfile.TemporaryFile() as log:
        for n in NAMES: shutil.copy(CORE, f"{cores}/{n}_libretro.so")
        if os.path.exists(SOCK): os.unlink(SOCK)
        p = subprocess.Popen([BIN, "--socket", SOCK, "--cores", cores], stdout=log, stderr=log,
                             env=dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy", **env))
        try:
            for _ in range(100):
                if os.path.exists(SOCK): break
                time.sleep(0.05)
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); s.connect(SOCK)
            for l in lines: s.sendall((l + "\n").encode())
            end, text = time.time() + wait, b""
            while b"premapped" not in text and time.time() < end:
                time.sleep(0.05); log.seek(0); text = log.read()
            s.close()
        finally:
            p.kill(); p.wait()
            if os.path.exists(SOCK): os.unlink(SOCK)
        if b"premapped" not in text: return "never premapped"
        return [n for n in NAMES if f"dlopen {n}_libretro.so".encode() in text]

fails = 0
for what, got, want in (
    ("PREMAP opens the cores it names, no others",
     premapped(["PREMAP\tcores=snes9x,fbneo"], 4), ["fbneo", "snes9x"]),
    ("a name is whole, not the start of one",
     premapped(["PREMAP\tcores=snes,nestopia2,fbneo"], 4), ["fbneo"]),
    ("every core when it names none", premapped(["PREMAP"], 4), list(NAMES)),
    ("none without a PREMAP, for a launcher that names them",
     premapped([], 9, DIATOM_CORES_NAMED="1"), []),
):
    ok = got == want
    print(("  ok    " if ok else "  FAIL  ") + what + ("" if ok else f": {got}"))
    fails += not ok
print("FAILED" if fails else "ALL PASS")
sys.exit(1 if fails else 0)

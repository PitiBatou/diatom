"""The player's saves, end to end against the battery core (test/batterycore.c).

Three things the desktop diatom is run for, in one process as on a device:

  - every game's battery save reaches its .srm, not the first game's only;
  - a save whose write failed is written by a later tick, or at the game's end;
  - a replay, through the real frame loop, takes nothing of the player's and
    leaves nothing: with every path a launcher could send and SAVE, LOAD and
    SETOPT sent during it, the save folder is byte for byte what it was, and
    the recording's folder gains only the replay's copy of the core.

It skips when there is no desktop build, as test/proto.py does.

    python3 test/saves.py
"""
import hashlib, os, shutil, socket, subprocess, sys, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN  = f"{ROOT}/build/desktop/diatom"
CORE = f"{ROOT}/build/desktop/batterycore.so"
WORK = f"{ROOT}/build/desktop/saves-test"
SAVE, REC, ROMS = f"{WORK}/save", f"{WORK}/rec", f"{WORK}/roms"
SOCK = "/tmp/diatom-saves.sock"
ENV  = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")

if not (os.path.exists(BIN) and os.path.exists(CORE)):
    print("skip: no desktop build (make PORT=desktop build/desktop/diatom build/desktop/batterycore.so)")
    sys.exit(0)

shutil.rmtree(WORK, ignore_errors=True)
for d in (SAVE, REC, ROMS): os.makedirs(d)
for r in "abcde": open(f"{ROMS}/{r}.rom", "wb").write(b"rom " + r.encode())
open(f"{ROMS}/rec.rom", "wb").write(b"rom rec")

fails = []
def check(name, cond, got=""):
    print(("  ok   " if cond else "  FAIL ") + name + (f"\n         got  {got}" if got != "" and not cond else ""))
    if not cond: fails.append(name)

def srm(name):
    try: return open(f"{SAVE}/{name}.srm", "rb").read()
    except OSError: return None

def tree(*dirs):
    """Every file under the folders: its bytes' hash and when it was written."""
    out = {}
    for top in dirs:
        for base, _, files in os.walk(top):
            for f in files:
                p = os.path.join(base, f)
                out[p] = (hashlib.md5(open(p, "rb").read()).hexdigest(), os.stat(p).st_mtime_ns)
    return out

# ---- a recording, made without a launcher -------------------------------------
# RIGHT held over frames 10 to 50, so the picture depends on the buttons
rec = subprocess.run([BIN, "--core", CORE, "--rom", f"{ROMS}/rec.rom", "--save", SAVE, "--frames", "130"],
                     env=dict(ENV, DIATOM_REPLAY_RECORD=f"{REC}/r", DIATOM_REPLAY_PRESS="0080@10-50"),
                     capture_output=True, text=True, timeout=60)
check("a recording was made", os.path.exists(f"{REC}/r.input") and os.path.exists(f"{REC}/r.state"),
      rec.stdout[-400:] + rec.stderr[-400:])

# ---- one diatom for the rest, as a device has -----------------------------------
if os.path.exists(SOCK): os.unlink(SOCK)
log = open(f"{WORK}/diatom.log", "w")
p = subprocess.Popen([BIN, "--socket", SOCK, "--save", SAVE], stdout=log, stderr=log, env=ENV)
for _ in range(100):
    if os.path.exists(SOCK): break
    time.sleep(0.05)
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); s.connect(SOCK)
buf = b""
def send(m): s.sendall((m + "\n").encode())
def wait_for(word, timeout=8.0):
    """Lines up to the one that starts with `word`; all of them when it never comes."""
    global buf
    got, end = [], time.time() + timeout
    while time.time() < end:
        while b"\n" in buf:
            l, buf = buf.split(b"\n", 1)
            got.append(l.decode())
            if got[-1].startswith(word): return got
        s.settimeout(max(0.05, end - time.time()))
        try: d = s.recv(65536)
        except socket.timeout: break
        if not d: break
        buf += d
    return got
def run(rom, extra="", answer="RUNNING"):
    send(f"RUN\tcore={CORE}\trom={ROMS}/{rom}.rom{extra}")
    return wait_for(answer)
def stop():
    send("STOP")
    return wait_for("EXIT")

wait_for("READY", 3.0)

# Each game changes its battery RAM at frame 30: the mark, and which game of
# this process it is. The tick hands it to the writer a second into the game.
print("battery saves, three games in a row")
for n, rom in enumerate("abc", 1):
    run(rom); time.sleep(1.6); stop()
    got = srm(rom)
    check(f"game {n}'s save is on the card, and is its own", got is not None and got[:2] == bytes([0x5A, n]),
          got[:8].hex() if got else "no file")

# A folder where write_atomic makes its temporary file: the write fails
print("a save whose write fails")
os.mkdir(f"{SAVE}/d.srm.tmp")
run("d"); time.sleep(1.6)
check("the write failed", srm("d") is None)
os.rmdir(f"{SAVE}/d.srm.tmp")
time.sleep(1.4)
got = srm("d")
check("and was tried again while the game ran", got is not None and got[:2] == bytes([0x5A, 4]),
      got[:8].hex() if got else "no file")
stop()
os.mkdir(f"{SAVE}/e.srm.tmp")
run("e"); time.sleep(1.6)
os.rmdir(f"{SAVE}/e.srm.tmp")
stop()
got = srm("e")
check("or at the game's end", got is not None and got[:2] == bytes([0x5A, 5]), got[:8].hex() if got else "no file")

# ---- a replay ------------------------------------------------------------------
print("a replay leaves the player's files alone")
before, rec_before = tree(SAVE, ROMS), tree(REC)
mine = "\t".join(f"{k}={SAVE}/{v}" for k, v in (("resume", "rec.auto.state"), ("exit_state", "rec.exit.state"),
                                                 ("preview", "rec.bmp"), ("cheevos", "rec.set")))
got = run("rec", f"\treplay={REC}/r\t{mine}")
check("the replay started", any(l == "RUNNING" for l in got), got)
send(f"SAVE\tpath={SAVE}/quick.state"); send("SETOPT\tkey=some_option\tvalue=1"); send(f"LOAD\tpath={REC}/r.state")
send("PAUSE")
got = wait_for("PAUSED")
check("SAVE, SETOPT and LOAD refused during it",
      [l.split("\t")[1] for l in got if l.startswith("ERROR")] == ["code=save_failed", "code=bad_option", "code=state_rejected"], got)
send(f"SAVE\tpath={SAVE}/menu.state")
got = wait_for("ERROR")
check("and SAVE from its menu", any("code=save_failed" in l for l in got), got)
send("RESUME")
got = wait_for("EXIT")
check("it ended by itself, at the recording's end", any(l.startswith("EXIT") for l in got), got)
after = tree(SAVE, ROMS)
check("the save folder and the games are what they were", after == before,
      sorted(set(after.items()) ^ set(before.items())))
rec_after = {k: v for k, v in tree(REC).items() if "/.cores/" not in k}
check("the recording's folder gained only the copy of the core", rec_after == rec_before,
      sorted(set(rec_after.items()) ^ set(rec_before.items())))
check("the core's copy is beside the recording", os.path.exists(f"{REC}/.cores/batterycore.so"))

got = run("a", f"\treplay={REC}/r", "ERROR")
check("another game's recording is refused", any("code=replay_unreadable" in l for l in got), got)
check("and wrote nothing either", tree(SAVE, ROMS) == before)

send("QUIT"); time.sleep(0.3)
p.kill(); p.wait(); log.close()
if os.path.exists(SOCK): os.unlink(SOCK)
text = open(f"{WORK}/diatom.log").read()
check("the replay played every frame and every picture was the recording's",
      "replay of r: 130 of 130 frames, 2 pictures compared, all the same" in text,
      [l for l in text.splitlines() if "replay" in l])

print("\nFAILED: " + ", ".join(fails) if fails else "\nALL PASS")
sys.exit(1 if fails else 0)

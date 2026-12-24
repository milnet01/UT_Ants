"""A fake ut-ants for ut_tour_test.py (UTA-0065): reads console lines on stdin and replies
with canned lines, as UTA-0067's INV-1 says the game does. Usage: fake_ut_ants.py [mode]
Modes: ok (default); crash (exits 1 after two replies, no quit); segv (replies error to
the third line, then ok to quit, then dies of SIGSEGV); error (the same, but exits 1,
EXIT_FAILED); hang (stops replying after two replies, and outlives its stdin); chatty (as hang,
but prints lines that are not replies). `help` replies twice, as a command each.
With FAKE_PID_FILE set, writes its pid there first."""

import os
import signal
import sys
import time

mode = sys.argv[1] if len(sys.argv) > 1 else "ok"
if os.environ.get("FAKE_PID_FILE"):
    with open(os.environ["FAKE_PID_FILE"], "w", encoding="utf-8") as fh:
        fh.write(str(os.getpid()))
print("frames 12 ms 3.4", flush=True)  # a summary line that is not a reply
replies = 0
for raw in sys.stdin:
    line = raw.strip()
    if not line or line.startswith("#"):
        continue
    name = line.split()[0].lower()
    if name == "starts":
        text = "ok starts: 2 of 2; 1.0 2.0 3.0 100; 4.0 5.0 6.0 200"
    elif name == "status":
        text = "ok status: walking speed 0 health 100 deaths 0 ms 9.8"
    else:
        text = f"ok {name}: done"
    if mode in ("segv", "error") and replies == 2:
        text = f"error {name}: no such command"
    if mode == "hang" and replies >= 2:
        continue
    if mode == "chatty" and replies >= 2:
        for _ in range(100):  # ten seconds, well past the test's timeout
            print("frames 12 ms 3.4", flush=True)
            time.sleep(0.1)
        break
    if name == "help":
        print("ok help: walk (world)", flush=True)
    print(text, flush=True)
    replies += 1
    if mode == "crash" and replies == 2:
        sys.exit(1)
    if name == "quit":
        if mode == "segv":
            os.kill(os.getpid(), signal.SIGSEGV)
        if mode == "error":
            sys.exit(1)
        break
if mode == "hang":
    time.sleep(60)

"""A fake ut-ants for ut_tour_test.py (UTA-0065): reads console lines on stdin and replies
with canned lines, as UTA-0067's INV-1 says the game does. Usage: fake_ut_ants.py [mode]
Modes: ok (default); crash (exits 1 after two replies, no quit)."""

import sys

mode = sys.argv[1] if len(sys.argv) > 1 else "ok"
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
    print(text, flush=True)
    replies += 1
    if mode == "crash" and replies == 2:
        sys.exit(1)
    if name == "quit":
        break

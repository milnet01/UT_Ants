"""Route reading and the default route for ut-tour (UTA-0065 section 4.4)."""

import re

# One spawn's lines, in order. `{i}` is the spawn index. checks.py's check_landed reads the
# first three: it tests a `status` that follows `wait` that follows `spawn`.
_SPAWN_LINES = (
    "spawn {i}", "wait 60", "status", "where", "capture",
    "hold forward 120", "wait 120", "status", "where", "capture",
)


def read_route(text):
    """Route text -> list of lines. Blank lines and comments are dropped; `check <name>`
    lines are kept, since the driver (not the game) reads them."""
    lines = []
    for raw in text.splitlines():
        line = raw.strip()
        if line and not line.startswith("#"):
            lines.append(line)
    return lines


def is_check(line):
    return line.split(None, 1)[0].lower() == "check" if line.split() else False


def check_name(line):
    parts = line.split()
    return parts[1] if len(parts) > 1 else ""


def parse_starts(detail):
    """`<n> of <m>; <x> <y> <z> <yaw>; ...` -> (n, m, [spawn text, ...]) or None."""
    segments = [s.strip() for s in detail.split(";")]
    match = re.fullmatch(r"(\d+) of (\d+)", segments[0]) if segments else None
    if not match:
        return None
    return int(match.group(1)), int(match.group(2)), [s for s in segments[1:] if s]


def default_route(starts_reply):
    """The default route for a `starts` reply (a record dict with `ok` and `detail`).
    The same reply always gives the same lines, in the reply's order. An error reply
    or a map with no spawns gives an empty route."""
    if not starts_reply.get("ok"):
        return []
    parsed = parse_starts(starts_reply.get("detail", ""))
    if parsed is None:
        return []
    count = len(parsed[2])
    lines = []
    for i in range(count):
        lines.extend(step.format(i=i) for step in _SPAWN_LINES)
    return lines

"""The checks of ut-tour (UTA-0065 section 4.7).

A check is `(replies) -> list[str]`: its findings, each a sentence naming the step.
`replies` is the record's entries: dicts with step, sent, ok, name, detail, seconds.
A new check is a new function and a new CHECKS entry; nothing else changes.
"""

import re

from route import parse_starts


def check_replies(replies):
    return [f"step {r['step']}: `{r['sent']}` replied error: {r['detail']}"
            for r in replies if not r["ok"]]


def check_starts(replies):
    findings = []
    for r in replies:
        if r["name"] != "starts" or not r["ok"]:
            continue
        parsed = parse_starts(r["detail"])
        if parsed is None:
            findings.append(f"step {r['step']}: unreadable starts reply: {r['detail']}")
        elif parsed[0] < parsed[1]:
            findings.append(f"step {r['step']}: {parsed[1] - parsed[0]} of {parsed[1]} "
                            f"starts cannot be spawned at")
    return findings


def _deaths(detail):
    match = re.search(r"\bdeaths (\d+)", detail)
    return int(match.group(1)) if match else None


def check_deaths(replies):
    findings, last = [], 0
    for r in replies:
        if r["name"] != "status" or not r["ok"]:
            continue
        deaths = _deaths(r["detail"])
        if deaths is None:
            continue
        if deaths > last:
            findings.append(f"step {r['step']}: deaths rose from {last} to {deaths}")
        last = deaths
    return findings


def check_landed(replies):
    # A landing is a `status` replied right after `wait` right after `spawn`: the order of
    # route.py's _SPAWN_LINES. A route that reorders those lines turns this check off.
    findings = []
    for i in range(2, len(replies)):
        r = replies[i]
        if r["name"] != "status" or not r["ok"]:
            continue
        if replies[i - 1]["name"] != "wait" or replies[i - 2]["name"] != "spawn":
            continue
        physics = r["detail"].split(None, 1)[0] if r["detail"] else ""
        if physics != "walking":
            findings.append(f"step {r['step']}: not walking after the spawn at step "
                            f"{replies[i - 2]['step']}: {r['detail']}")
    return findings


CHECKS = {
    "replies": check_replies,
    "starts": check_starts,
    "deaths": check_deaths,
    "landed": check_landed,
}

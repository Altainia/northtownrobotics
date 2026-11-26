#!/usr/bin/env python3
"""A pretend attendance kiosk: the door terminal, in a terminal window.

It speaks docs/attendance-terminal-protocol.md the way the real Raspberry Pi will: it greets from
its own list of numbers, stores every entry in a local queue first, sends the queue oldest first,
keeps the list current from each reply's roster, and resends with the same ids after a failure.
Standard library only (Python 3.9+).

    ./scripts/pretend-kiosk.py --site http://localhost:8080 --key-file ~/kiosk.key

Register the kiosk first on /attendance/terminals (signed in as an administrator) and save the key
it shows into the key file. Type a number and press Enter to sign in or out; type "help" for the
rest, including "offline" to pretend the network is down and "at" to type an entry in the past.
"""

from __future__ import annotations

import argparse
import datetime as dt
import json
import os
import random
import sqlite3
import sys
import threading
import urllib.error
import urllib.request
import uuid
from pathlib import Path
from zoneinfo import ZoneInfo

DOUBLE_PRESS = 60          # seconds, inclusive (protocol section 8)
BATCH = 500                # entries per request (section 12)
POLL = 60                  # seconds between check-ins (section 6)
BACKOFF_START, BACKOFF_CAP = 5.0, 300.0

SCHEMA = """
create table if not exists queue (
  id text primary key, number text not null, at text not null, seq integer not null);
create table if not exists roster (number text primary key, name text not null);
create table if not exists meta (k text primary key, v text not null);
create table if not exists today (
  id text primary key, number text not null, at text not null, counted integer not null);
"""


def utc_now() -> dt.datetime:
    return dt.datetime.now(dt.timezone.utc).replace(microsecond=0)


def iso(t: dt.datetime) -> str:
    return t.astimezone(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def parse_iso(s: str) -> dt.datetime:
    return dt.datetime.strptime(s, "%Y-%m-%dT%H:%M:%SZ").replace(tzinfo=dt.timezone.utc)


class Kiosk:
    def __init__(self, site: str, key: str, zone: ZoneInfo, state: Path, quiet: bool) -> None:
        self.url = site.rstrip("/") + "/attendance/terminal"
        self.key = key
        self.zone = zone
        self.quiet = quiet
        self.offline = False
        self.key_rejected = False
        self.lock = threading.RLock()
        # One request at a time, so "sync" and the background sender never send the same batch.
        self.send_lock = threading.Lock()
        self.wake = threading.Event()
        self.stop = threading.Event()
        state.parent.mkdir(parents=True, exist_ok=True)
        self.db = sqlite3.connect(state, check_same_thread=False, isolation_level=None)
        self.db.executescript(SCHEMA)

    # -- local state ---------------------------------------------------------------------------

    def meta(self, k: str, default: str = "") -> str:
        row = self.db.execute("select v from meta where k=?", (k,)).fetchone()
        return row[0] if row else default

    def set_meta(self, k: str, v: str) -> None:
        self.db.execute("insert into meta(k,v) values(?,?) on conflict(k) do update set v=excluded.v",
                        (k, v))

    def name_for(self, number: str) -> str | None:
        row = self.db.execute("select name from roster where number=?", (number,)).fetchone()
        return row[0] if row else None

    # -- a key press (sections 8 and 9) --------------------------------------------------------

    def press(self, number: str, at: dt.datetime) -> str:
        if not (1 <= len(number) <= 8 and number.isdigit()):
            return "A number is 1 to 8 digits. Type it again."
        with self.lock:
            entry_id = str(uuid.uuid4())
            seq = int(self.meta("next_seq", "1"))
            self.db.execute("begin")
            self.db.execute("insert into queue(id,number,at,seq) values(?,?,?,?)",
                            (entry_id, number, iso(at), seq))
            self.set_meta("next_seq", str(seq + 1))
            greeting = self._greet(entry_id, number, at)
            self.db.execute("commit")
        self.wake.set()
        return greeting

    def _greet(self, entry_id: str, number: str, at: dt.datetime) -> str:
        name = self.name_for(number)
        day = at.astimezone(self.zone).date()
        rows = [(parse_iso(a), c) for a, c in self.db.execute(
            "select at, counted from today where number=? order by at", (number,))]
        rows = [(a, c) for a, c in rows if a.astimezone(self.zone).date() == day and a <= at]
        counted = [a for a, c in rows if c]
        double = bool(counted) and (at - counted[-1]).total_seconds() <= DOUBLE_PRESS
        cutoff = iso(at - dt.timedelta(days=2))
        self.db.execute("delete from today where at < ?", (cutoff,))
        self.db.execute("insert into today(id,number,at,counted) values(?,?,?,?)",
                        (entry_id, number, iso(at), 0 if double else 1))
        if name is None:
            return "Number not recognised. Check it and type it again, or ask a coach."
        if double:
            return f"Got it, {name}."
        return f"Welcome, {name}!" if (len(counted) + 1) % 2 == 1 else f"Goodbye, {name}!"

    # -- sending (sections 4 to 7) -------------------------------------------------------------

    def send_once(self) -> str:
        """One request. Returns a one-line summary; raises nothing."""
        with self.send_lock:
            return self._send_once()

    def _send_once(self) -> str:
        with self.lock:
            batch = self.db.execute(
                "select id, number, at from queue order by seq limit ?", (BATCH,)).fetchall()
            roster_after = int(self.meta("through", "0"))
        body = json.dumps({"roster_after": roster_after,
                           "entries": [{"id": i, "number": n, "at": a} for i, n, a in batch]})
        req = urllib.request.Request(self.url, data=body.encode(), method="POST", headers={
            "Authorization": f"Bearer {self.key}", "Content-Type": "application/json"})
        try:
            with urllib.request.urlopen(req, timeout=30) as resp:
                reply = json.loads(resp.read().decode())
        except urllib.error.HTTPError as e:
            if e.code == 401:
                self.key_rejected = True
                return "401: terminal key rejected — ask an administrator. Entries stay queued."
            detail = e.read().decode(errors="replace")[:200]
            return f"{e.code}: {detail} — entries stay queued, will retry."
        except (urllib.error.URLError, OSError, ValueError) as e:
            return f"no answer ({e}) — entries stay queued, will retry."
        self.key_rejected = False

        results = reply.get("results") if isinstance(reply, dict) else None
        roster = reply.get("roster") if isinstance(reply, dict) else None
        if not isinstance(results, list) or len(results) != len(batch) or not isinstance(roster, dict):
            return "a 200 that does not parse as the protocol's reply — treated as no answer."

        lines = []
        with self.lock:
            self.db.execute("begin")
            for (entry_id, number, at), r in zip(batch, results):
                self.db.execute("delete from queue where id=?", (entry_id,))
                status = r.get("status")
                who = r.get("name") or number
                if status == "refused":
                    lines.append(f"  {number} at {self.local(at)}: refused ({r.get('reason')})")
                elif not self.quiet or status != "duplicate":
                    lines.append(f"  {number} at {self.local(at)}: {status} ({who})")
            if roster.get("full"):
                self.db.execute("delete from roster")
            for c in roster.get("changes", []):
                if c.get("kind") == "upsert":
                    self.db.execute(
                        "insert into roster(number,name) values(?,?) "
                        "on conflict(number) do update set name=excluded.name",
                        (c["number"], c.get("name", "")))
                elif c.get("kind") == "remove":
                    self.db.execute("delete from roster where number=?", (c["number"],))
            self.set_meta("through", str(roster.get("through", roster_after)))
            self.db.execute("commit")
        changes = len(roster.get("changes", []))
        head = (f"sent {len(batch)}, roster {'full list' if roster.get('full') else 'changes'}: "
                f"{changes}, through {roster.get('through')}")
        return "\n".join([head] + lines)

    def drain(self) -> list[str]:
        out = []
        while True:
            msg = self.send_once()
            out.append(msg)
            with self.lock:
                left = self.db.execute("select count(*) from queue").fetchone()[0]
            if not msg.startswith("sent") or left == 0:
                return out

    def local(self, at: str) -> str:
        return parse_iso(at).astimezone(self.zone).strftime("%a %d %b %H:%M:%S")

    # -- the background sender ----------------------------------------------------------------

    def run_sender(self) -> None:
        wait = BACKOFF_START
        while not self.stop.is_set():
            if self.offline:
                self.wake.wait(POLL)
                self.wake.clear()
                continue
            msgs = self.drain()
            ok = msgs[-1].startswith("sent")
            # An empty check-in with no roster changes is not worth printing.
            worth = [m for m in msgs if not (m.startswith("sent 0,") and "changes: 0," in m)]
            if worth and (not self.quiet or not ok or any("\n" in m for m in worth)):
                for m in worth:
                    print(f"\n[sync] {m}", flush=True)
                print("> ", end="", flush=True)
            if ok:
                wait = BACKOFF_START
                delay = POLL
            else:
                delay = min(wait, BACKOFF_CAP) * (1 + random.uniform(0, 0.2))
                wait = min(wait * 2, BACKOFF_CAP)
                if self.key_rejected:
                    delay = 3600
            self.wake.wait(delay)
            self.wake.clear()


HELP = """\
  <digits>              sign in or out with that number
  at <when> <digits>    an entry typed in the past, e.g.  at "yesterday 15:30" 1234
                        or  at 2026-11-20T17:29:50 1234  (local time; or a UTC time ending in Z)
  offline / online      pretend the network is down / back (entries queue meanwhile)
  sync                  send the queue now and show each result
  queue                 what is waiting to be sent
  roster                the kiosk's list of numbers and names
  reset-roster          forget the list (the next reply sends the whole list)
  status                online/offline, queue length, roster position
  help, quit
"""


def parse_when(text: str, zone: ZoneInfo) -> dt.datetime:
    text = text.strip().strip('"')
    if text.endswith("Z"):
        return parse_iso(text[:19] + "Z")
    today = dt.datetime.now(zone).date()
    for word, delta in (("yesterday", 1), ("today", 0)):
        if text.startswith(word):
            hm = text[len(word):].strip() or "12:00"
            t = dt.time.fromisoformat(hm)
            return dt.datetime.combine(today - dt.timedelta(days=delta), t, zone)
    return dt.datetime.fromisoformat(text).replace(tzinfo=zone)


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--site", default=os.environ.get("KIOSK_SITE", "http://localhost:8080"))
    p.add_argument("--key-file", default=os.environ.get("KIOSK_KEY_FILE", "~/.pretend-kiosk/key"))
    p.add_argument("--zone", default=os.environ.get("KIOSK_ZONE", "America/Chicago"),
                   help="the team's time zone, the same as the site's NORTHTOWN_TIMEZONE")
    p.add_argument("--state", default=os.environ.get("KIOSK_STATE", "~/.pretend-kiosk/state.sqlite"),
                   help="the kiosk's local queue and list (delete it to start over)")
    p.add_argument("--quiet", action="store_true", help="only print sync results that matter")
    args = p.parse_args()

    key_path = Path(args.key_file).expanduser()
    try:
        key = key_path.read_text().strip()
    except OSError:
        print(f"No key at {key_path}. Register a terminal on /attendance/terminals and save its "
              f"key there (chmod 600).", file=sys.stderr)
        return 2
    kiosk = Kiosk(args.site, key, ZoneInfo(args.zone), Path(args.state).expanduser(), args.quiet)
    print(f"Pretend kiosk for {kiosk.url} ({args.zone}). Type a number, or 'help'.")
    sender = threading.Thread(target=kiosk.run_sender, daemon=True)
    sender.start()

    while True:
        try:
            line = input("> ").strip()
        except (EOFError, KeyboardInterrupt):
            print()
            break
        if not line:
            continue
        cmd, _, rest = line.partition(" ")
        if line.isdigit():
            print(kiosk.press(line, utc_now()) + (" (offline — saved)" if kiosk.offline else ""))
        elif cmd == "at":
            when, _, number = rest.rpartition(" ")
            try:
                at = parse_when(when, kiosk.zone)
            except ValueError as e:
                print(f"Could not read the time: {e}")
                continue
            print(f"[{at.astimezone(kiosk.zone):%a %d %b %H:%M:%S}] " + kiosk.press(number.strip(), at))
        elif cmd == "offline":
            kiosk.offline = True
            print("Offline: entries will queue until 'online'.")
        elif cmd == "online":
            kiosk.offline = False
            kiosk.wake.set()
            print("Online.")
        elif cmd == "sync":
            if kiosk.offline:
                print("Offline — say 'online' first.")
            else:
                # No kiosk.lock here: send_once takes send_lock then kiosk.lock, and holding
                # kiosk.lock first would deadlock against the background sender.
                for m in kiosk.drain():
                    print(m)
        elif cmd == "queue":
            rows = kiosk.db.execute("select number, at, id from queue order by seq").fetchall()
            print(f"{len(rows)} waiting.")
            for n, a, i in rows:
                print(f"  {n:>8}  {kiosk.local(a)}  {i}")
        elif cmd == "roster":
            rows = kiosk.db.execute("select number, name from roster order by number").fetchall()
            print(f"{len(rows)} numbers, through {kiosk.meta('through', '0')}.")
            for n, name in rows:
                print(f"  {n:>8}  {name}")
        elif cmd == "reset-roster":
            with kiosk.lock:
                kiosk.db.execute("delete from roster")
                kiosk.set_meta("through", "0")
            kiosk.wake.set()
            print("List forgotten; the next reply sends the whole list.")
        elif cmd == "status":
            q = kiosk.db.execute("select count(*) from queue").fetchone()[0]
            state = "OFFLINE" if kiosk.offline else ("KEY REJECTED" if kiosk.key_rejected else "online")
            print(f"{state}; {q} queued; roster through {kiosk.meta('through', '0')}.")
        elif cmd in ("help", "?"):
            print(HELP)
        elif cmd in ("quit", "exit"):
            break
        else:
            print("Not a number or a command. Type 'help'.")
    kiosk.stop.set()
    kiosk.wake.set()
    return 0


if __name__ == "__main__":
    sys.exit(main())

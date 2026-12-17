# The door terminal protocol

This document is for whoever builds the attendance terminal: the Raspberry Pi with a numpad that
sits by the team's door. It describes everything the terminal must do to record attendance with the
Northtown Robotics site. You should not need the site's source code or any other document to build
a terminal that works.

The site's side of this exchange is built and tested. If this document and the site ever disagree,
that is a bug in one of them; report it rather than coding around it.

## Contents

1. [What the terminal does](#1-what-the-terminal-does)
2. [Registration and the key](#2-registration-and-the-key)
3. [The request](#3-the-request)
4. [The reply](#4-the-reply)
5. [Statuses and refusals, and what to do with each](#5-statuses-and-refusals-and-what-to-do-with-each)
6. [HTTP status codes, retries and backoff](#6-http-status-codes-retries-and-backoff)
7. [The terminal's local list of numbers](#7-the-terminals-local-list-of-numbers)
8. [What the terminal shows a student](#8-what-the-terminal-shows-a-student)
9. [The offline queue](#9-the-offline-queue)
10. [The clock](#10-the-clock)
11. [The midnight rule](#11-the-midnight-rule)
12. [Limits and batching](#12-limits-and-batching)
13. [A worked example: an outage from Friday to Monday](#13-a-worked-example-an-outage-from-friday-to-monday)
14. [Rotating and revoking a key](#14-rotating-and-revoking-a-key)
15. [A checklist for the builder](#15-a-checklist-for-the-builder)

## 1. What the terminal does

Each student has an **attendance number**: the student's school ID, **exactly six digits**. A student types it on arriving and
again on leaving. The terminal:

- **answers at once**, from its own list of numbers and names. It never waits for the network to
  greet a student;
- **stores every entry** (the number, the time it was typed, and an id of its own) in a local
  queue;
- **sends the queue** to the site, oldest first, and removes an entry only once the site has
  answered for it;
- **keeps its list of numbers current** from the changes the site sends back with every reply.

The site works out visits (arrival to departure), hours and forgotten sign-outs from the raw
entries. The terminal never computes hours, and never edits or deletes an entry once it is typed.

Nothing may be lost. An outage of a weekend or longer must deliver every entry when the network
comes back, and a reply lost on the way back must never make an entry count twice. Everything below
exists to make that true.

## 2. Registration and the key

A site **administrator** registers the terminal on the site:

1. Sign in, open **Site administration**, and choose **Manage attendance terminals** (the page is
   `/attendance/terminals`).
2. Press **Register terminal**, type a name, such as `Front door`, and press **Register**. (In a
   browser without JavaScript the name field and its **Register terminal** button are on the page
   itself.)
3. The site shows the terminal's **key** once, in the same popup, with a **Copy** button; closing
   the popup removes it from the page. It is 43 characters of letters, digits, `-` and
   `_`, for example `q3V1bWJlcnMtYXJlLW5vdC1rZXlzLWJ1dC10aGlzLWl`. The site keeps only a SHA-256
   fingerprint of it and can never show it again.
4. Put the key on the terminal by hand (typed, or copied over SSH onto the device). If it is lost
   before it reaches the terminal, register again and revoke the unused one.

**How the terminal stores the key:**

- in a file of its own, readable only by the user the terminal's service runs as (`chmod 600`);
- never in the software's source, its image, a log line, or an error message;
- never sent anywhere but the `Authorization` header of a request to the site, over HTTPS.

The registration time matters: the site refuses any entry typed before the terminal was registered
(see `before_terminal_registered`). Register the terminal before it is put into use, not after.

## 3. The request

**One endpoint, one method.**

```
POST https://<site>/attendance/terminal
Authorization: Bearer <key>
Content-Type: application/json
```

`<site>` is the site's host, for example `northtownrobotics.com`. Always use HTTPS. Send a
`Content-Length` (any ordinary HTTP client does). The body is UTF-8 JSON, at most 256 KB
(262,144 bytes).

**The body.**

```json
{ "roster_after": 57,
  "entries": [ { "id": "6f1c2a9e-3b4d-4e5f-8a7b-9c0d1e2f3a4b",
                 "number": "001234",
                 "at": "2026-11-21T22:14:03Z" } ] }
```

| Field | Type | Required | Meaning |
|---|---|---|---|
| `roster_after` | integer, 0 or more | no | The `through` value from the last reply whose roster the terminal applied (section 7). Omitted, `null` or `0` asks for the whole list. |
| `entries` | array | **yes** | The entries being sent, oldest first, at most 500. May be empty (`[]`): the terminal still checks in to fetch roster changes. |
| `entries[].id` | string | yes | The terminal's own id for this entry: a UUID in its 36-character text form, `xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx`, hex digits. Generate it (a random version 4 UUID) **once**, when the key is pressed, store it with the entry, and send **exactly the same string** every time the entry is sent. Use lowercase. (The site compares ids ignoring letter case, so a resend whose hex digits changed case is still the same entry, but the reply echoes the id exactly as this request sent it.) |
| `entries[].number` | string | yes | The number exactly as typed: the student's school ID, **exactly six digits** (`0`–`9`), nothing else. A string, not a JSON number, so that leading zeros survive: `"004211"` is not `4211`. |
| `entries[].at` | string | yes | The moment the student pressed Enter, in **UTC**, as `YYYY-MM-DDTHH:MM:SSZ`. A fraction of a second (`2026-11-21T22:14:03.250Z`) is accepted and dropped. A time with an offset (`+00:00`, `-06:00`) or without the `Z` is not accepted. |

Any other field is ignored.

## 4. The reply

A request the site accepted gets **`200`** with a JSON body:

```json
{ "results": [ { "id": "6f1c2a9e-3b4d-4e5f-8a7b-9c0d1e2f3a4b",
                 "status": "arrived",
                 "name": "Sam" } ],
  "roster": { "full": false,
              "through": 63,
              "changes": [ { "seq": 58, "kind": "upsert", "number": "001234", "name": "Sam" },
                           { "seq": 59, "kind": "remove", "number": "000088" } ] } }
```

| Field | Type | Meaning |
|---|---|---|
| `results` | array | **One result per entry, in the same order as the request's `entries`.** `results[i]` answers `entries[i]`. An empty `entries` gives an empty `results`. |
| `results[].id` | string | The entry's `id`, echoed. Use it to check you are matching the right entry. It is `""` when the entry sent no `id` string at all. |
| `results[].status` | string | One of `arrived`, `left`, `duplicate`, `refused` (section 5). |
| `results[].name` | string | Present for `arrived`, `left` and `duplicate`: the name the student is credited under (treat it as optional all the same). Absent for `refused`. For your log; the roster, not this, is what updates the terminal's list. |
| `results[].reason` | string | Present **only** for `refused`: one of `unknown_number`, `before_terminal_registered`, `in_future`, `malformed` (section 5). |
| `roster` | object | Changes to the terminal's list of numbers (section 7). Always present. |
| `roster.full` | boolean | `true`: replace your whole list with `changes`. `false`: apply `changes` to the list you have. |
| `roster.through` | integer | The latest change the site has. Store it, and send it as `roster_after` next time. |
| `roster.changes` | array | Oldest first. Empty when nothing has changed since `roster_after`. |
| `roster.changes[].seq` | integer | This change's sequence number. Strictly increasing, never reused. |
| `roster.changes[].kind` | string | `upsert` (this number now belongs to this name) or `remove` (this number belongs to nobody). |
| `roster.changes[].number` | string | The number, as a string of digits. |
| `roster.changes[].name` | string | Present for `upsert` only: the name to greet the student by. |

Every other answer (`400`, `401`, `405`, `500`, `503`) is described in section 6. None of them
answers any entry: every entry in a request that did not get a parsed `200` stays in the queue and
is sent again later, with the same id.

## 5. Statuses and refusals, and what to do with each

Every result, of every status, **answers its entry for good**. Once a `200` reply has been received
and parsed, remove every entry it covers from the queue, refusals included. Never resend an entry
that got a `200` result. (Resending one is harmless, as below, but pointless.)

| Status | Meaning | What the terminal does |
|---|---|---|
| `arrived` | Recorded. By the site's reckoning this entry starts a visit. | Remove from the queue. Log it. |
| `left` | Recorded. This entry ends a visit. | Remove from the queue. Log it. |
| `duplicate` | Either the site already has this entry (the same `id` was sent before, under this key or any other: a resend after a lost reply), or it is a **double press** — the same student, on the same local day, within 60 seconds of their previous entry **that counted** (a press that was itself a double press does not restart the 60 seconds), which is kept but never counted. Either way nothing is counted twice. | Remove from the queue. Nothing else. |
| `refused` | The site would not record it. The reason says why. It is kept, with its reason, on the site's terminals page for an administrator to see. | Remove from the queue. Log the reason. **Do not resend it**: a resend gets the same refusal and adds nothing. |

The `arrived` / `left` the site sends is its own derivation, made with every entry it has. It can
disagree with what the terminal showed the student (section 8) — for example, when an entry from
the queue lands before one the site already had. That is expected, and the site's view is the one
that counts. The terminal only logs it.

**Refusal reasons:**

| Reason | Meaning | What the terminal does |
|---|---|---|
| `unknown_number` | Nobody held that number at the time it was typed. Usually a mistyped number. | Remove from the queue. If it happens for a number the terminal's own list knew, the list was stale; it will be corrected by the roster. |
| `before_terminal_registered` | The entry's time is earlier than the moment this terminal was registered. Almost always a clock that reset, for example to 1970. | Remove from the queue. **Fix the clock** (section 10): every entry typed until it is fixed is refused the same way. |
| `in_future` | The entry's time is more than 5 minutes ahead of the site's clock. The terminal's clock is fast. | Remove from the queue. **Fix the clock.** |
| `malformed` | The site could not read the entry: a missing or invalid `id`, a `number` that is not exactly six digits, or an `at` that is not a UTC time in the form above, or the entry was not a JSON object. | Remove from the queue, and treat it as a bug in the terminal software: the site has no way to record it. |

A refused entry is not lost: the site lists it, with what was typed and when, so a coach can add the
entry by hand on the student's record if it was real.

## 6. HTTP status codes, retries and backoff

| Code | Body | Meaning | What the terminal does |
|---|---|---|---|
| `200` | the reply (section 4) | Accepted. | Apply it: remove the answered entries, apply the roster, store `through`. |
| `400` | `{"error": "malformed_body", "detail": "…"}` | The request as a whole could not be read: not JSON, not an object, `entries` missing or not an array, more than 500 entries, `roster_after` not a whole number of 0 or more, or a body over 256 KB. Nothing was recorded. | **Keep every entry.** This is a bug in the terminal software. Log `detail`, and retry with backoff (below); a software update fixes it. Never drop entries over a `400`. |
| `401` | none (a `WWW-Authenticate: Bearer` header only) | The key is wrong, missing, or has been revoked. Nothing was recorded. | **Stop sending.** Keep the queue. Keep greeting students from the local list and queueing their entries. Show a clear **"terminal key rejected — ask an administrator"** state. Try again when a new key is installed (section 14), and otherwise at most once an hour (a site restored from a backup may know the key again). |
| `405` | `{"error": "method_not_allowed", …}` | Not a `POST`. | A bug; fix the software. |
| `503` | `{"error": "time_zone_not_configured", "detail": "…"}` | The site has not been told its time zone, so it cannot tell which day an entry belongs to. Nothing was recorded. | Keep everything. Retry with backoff. An administrator has to fix the site. |
| `500`, any other `5xx` | `{"error": "server_error", …}` or anything | The site failed. Something may or may not have been recorded. | Keep everything. Retry the **same entries with the same ids** with backoff: anything already recorded comes back `duplicate`. |
| no answer | — | Network down, DNS failure, timeout, connection reset, a reply cut off part way. Something may or may not have been recorded. | Keep everything. Retry the same entries with backoff. |

**A reply that cannot be parsed as the JSON above is "no answer"**, even with a `200`: keep the
entries and retry. Only a reply that parsed, with exactly one result per entry sent, removes
anything from the queue.

**Backoff.** After a failure, wait before trying again, and double the wait each time: start at
5 seconds, cap it at 5 minutes, and add up to 20% random jitter so that several terminals do not
retry in step. Reset the wait after the first `200`. Use a request timeout of about 30 seconds.

**When to send.** Send at once after a key press when the terminal believes it is online. Otherwise
check in every 60 seconds, with `"entries": []` when the queue is empty, so that roster changes
reach the terminal within about a minute.

**Never retry by sending entries under new ids.** The id is the only thing that makes a resend
safe. A new id for an old entry is a second entry.

## 7. The terminal's local list of numbers

The terminal keeps a list of **number → name**, and the last `through` it applied. Both are stored
on the device, so they survive a restart.

**Applying a reply's roster:**

- If `full` is `true`: **replace** the whole list with `changes` (every one of them is an
  `upsert`), then store `through`. A number that is not among them belongs to nobody.
- If `full` is `false`: apply `changes` **in order**. An `upsert` sets the number's name (adding the
  number if it is new). A `remove` deletes the number from the list. Then store `through`.
- Apply the list change and store `through` together, in one local transaction. If the terminal
  crashes between them, it must not believe it is newer than it is.

**What to send as `roster_after`:**

- `0` (or nothing) the very first time, or whenever the local list is lost or suspect.
- After that, the `through` from the last reply applied.

The site answers `full: true` whenever `roster_after` is 0, and also whenever `roster_after` is
**greater** than the latest change it has. That is how a terminal whose stored `through` came from
somewhere else (a restored backup, a copied SD card, a site database restored from backup) recovers:
it is simply sent the whole list again.

**Why removals matter.** When a student leaves the team, changes role, or has their number taken
away or changed, the site sends a `remove` for that number. The terminal must stop greeting that
number at once. A number changed from `001234` to `005678` arrives as a `remove` of `001234` followed by
an `upsert` of `005678`.

The list exists only to greet students quickly. It never decides whether an entry is recorded:
the terminal sends every entry, whatever its list says (section 8), and the site decides.

## 8. What the terminal shows a student

The terminal answers from its own list and its own record of today's entries, immediately, online
or not.

**A number in the list.** Decide "Welcome" or "Goodbye" from the terminal's own record of **that
student's entries today**, where "today" is the calendar date in the team's time zone (the same IANA
zone the site uses, for example `America/Chicago`), not UTC:

- Ignore an entry typed within 60 seconds (60 seconds included) of the same student's previous
  entry **that counted** — not merely their previous entry: that is a double press. A press that
  was itself ignored does not restart the 60 seconds. So for presses at 0 s, 50 s and 100 s, the
  one at 50 s is a double press and the one at 100 s counts (100 s after the 0 s press that
  counted): "Welcome", "Got it", "Goodbye". Show the same greeting as before for a double press
  (for example "Got it, Sam") and queue the entry anyway; the site will answer `duplicate`. This
  is the site's own rule, so the terminal and the site agree. (The site also leaves out entries a
  coach has set aside and entries a coach added, which the terminal never sees; where those make
  the two disagree, the site's view is the one that counts, as in section 5.)
- Otherwise count this student's entries today that counted (double presses left out), this one
  included. An odd count is an arrival: **"Welcome, Sam"**. An even count is a departure:
  **"Goodbye, Sam"**.
- Start every student's count again at local midnight.

**A number not in the list.** Show **"Number not recognised. Check it and type it again, or ask a
coach."** Queue and send the entry anyway: the list may be a minute out of date (a number given to
a new student just now), and the site decides. If nobody held the number, the site refuses it as
`unknown_number` and lists it for an administrator.

**Offline.** Exactly the same, from the local list. A small "offline — saved" note on screen is
helpful; the student does not need to do anything differently.

**A rejected key** (`401`). Keep greeting and queueing as normal, and show the "terminal key
rejected" state where staff will see it.

**A clock that is not set** (section 10). Do not accept entries; show "Clock not set — please
wait" until it is.

## 9. The offline queue

**Each entry is stored the moment Enter is pressed**, before the greeting is shown, durably (written
and synced to storage, for example in SQLite), with:

- its `id` (a new random UUID, generated now and never changed);
- the `number` exactly as typed;
- `at`, the current UTC time, to the second.

**Sending:**

- Send the oldest entries first, at most 500 in one request.
- When a `200` reply has been parsed, remove the entries it answered, in one local transaction, and
  send the next batch straight away until the queue is empty.
- On any other answer, keep everything and retry with backoff (section 6).
- If a request is under way when new entries are typed, they wait for the next request.

**There is no age limit.** An entry typed last month is still sent and still recorded (its student
is the one who held the number at the time it was typed, not whoever holds it now). Never drop an
entry because it is old, because the queue is long, or because sending has failed many times. The
only things that remove an entry are a `200` result for it, or a person deliberately wiping the
device.

**Idempotent resends.** Because every entry keeps the same id for life, sending it twice is always
safe: the second time it comes back `duplicate`, and the site counts it once. This is what makes a
lost reply harmless — the terminal cannot tell "the request never arrived" from "the reply never
came back", and it does not need to.

## 10. The clock

The time typed is the whole record, so the terminal's clock must be right.

- **Synchronise it with NTP** (`systemd-timesyncd` or `chrony`), against the school's or a public
  time server.
- **A Raspberry Pi has no battery-backed clock.** After a power cut it boots with a wrong time —
  1970, or the last time it shut down — until NTP answers, and during an internet outage NTP never
  answers. Fit a real-time clock module (a DS3231 board, for example) so the time survives a power
  cut, and do not accept entries until the clock is known to be set (for example,
  `timedatectl show -p NTPSynchronized` reporting `yes`, or an RTC that has been set at least
  once).
- Keep the system clock in UTC, and send UTC. Use the team's time zone only for "today" (section 8)
  and for what is shown on screen.

**What the site refuses:**

- a time **more than 5 minutes ahead** of the site's clock: `in_future`;
- a time **before the terminal was registered**: `before_terminal_registered`.

Both are listed on the site's terminals page, so a run of them is how an administrator learns the
clock is wrong. Every entry refused this way has to be re-entered by a coach by hand.

## 11. The midnight rule

District policy says no student stays past midnight. So:

- a day is a calendar date in the team's time zone;
- if a student's last entry of a day is an arrival with no departure before **local midnight**,
  that visit is a **forgotten sign-out**: the site knows when they came, but not how long they
  stayed. It counts as a day attended with **unknown hours**, and adds no hours at all — the site
  never guesses. The student is told in their notifications that they "forgot to sign out" and to
  ask a coach to add their departure time;
- an entry after midnight starts the new day's count. A student who forgot to sign out last night
  is greeted "Welcome" this morning, which is right.

For the terminal this means one thing: reset everyone's Welcome/Goodbye count at local midnight
(section 8).

## 12. Limits and batching

| Limit | Value | What happens over it |
|---|---|---|
| Entries per request | 500 | `400`, nothing recorded |
| Body size | 256 KB (262,144 bytes) | `400`, nothing recorded |
| Number | exactly 6 digits | that entry `refused`, `malformed` |
| Clock ahead of the site | 5 minutes | that entry `refused`, `in_future` |
| Age of an entry | none | always sent and recorded |

An entry is under 100 bytes of JSON, so 500 of them fit comfortably in 256 KB. A team of forty
signing in and out every day of a week-long outage is about 400 entries: one request. Send in
batches of 500, oldest first, one after another, each as soon as the previous one's reply has been
applied.

## 13. A worked example: an outage from Friday to Monday

The team's time zone is `America/Chicago` (UTC−6 in November). The terminal last applied the
site's list on Friday afternoon, at `through` 57. Its list holds, among others:

| Number | Name |
|---|---|
| `001234` | Sam |
| `008800` | Ria |

**Friday 20 November.** Sam arrived at 15:45 local; the terminal sent that entry at once and the
site answered `arrived`. At **17:29:50** Sam types `001234` again to leave. The terminal shows
"Goodbye, Sam", queues the entry and sends it. The site records it — and at that moment the
school's internet connection goes down, so the reply never arrives. The terminal cannot tell
whether the site got the entry, so the entry stays in the queue.

From then on the site itself is still up, but the door terminal cannot reach it. The terminal
keeps working from its own list.

**What is in the queue by Monday:**

| # | Local time | Number | The terminal showed | `at` (UTC) | `id` |
|---|---|---|---|---|---|
| 1 | Fri 17:29:50 | `001234` | Goodbye, Sam | `2026-11-20T23:29:50Z` | `0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a01` |
| 2 | Fri 18:15 | `008800` | Welcome, Ria | `2026-11-21T00:15:00Z` | `0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a02` |
| 3 | Sat 09:00 | `001234` | Welcome, Sam | `2026-11-21T15:00:00Z` | `0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a03` |
| 4 | Sat 09:01 | `005555` | Number not recognised… | `2026-11-21T15:01:00Z` | `0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a04` |
| 5 | Sat 12:00 | `001234` | Goodbye, Sam | `2026-11-21T18:00:00Z` | `0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a05` |
| 6 | Sat 12:00:20 | `001234` | Got it, Sam (a double press) | `2026-11-21T18:00:20Z` | `0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a06` |

Entry 2 is on **Saturday** in UTC but **Friday** in Chicago. The day is the local one: it is Ria's
Friday arrival. Ria never signs out on Friday.

**Saturday 14:00 local**, from home, a coach moves number `008800` from Ria to a new student, Max.
The site writes two roster changes: seq 58 removes `008800` (from Ria), and seq 59 gives `008800` to
Max. The terminal does not hear of this yet.

**Sunday**: nothing is typed.

**Monday 23 November, 07:50 local**: the connection comes back. The terminal's next attempt sends
its whole queue, oldest first — six entries, well under 500, so one request:

```http
POST /attendance/terminal HTTP/1.1
Host: northtownrobotics.com
Authorization: Bearer q3V1bWJlcnMtYXJlLW5vdC1rZXlzLWJ1dC10aGlzLWl
Content-Type: application/json
```

```json
{ "roster_after": 57,
  "entries": [
    { "id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a01", "number": "001234", "at": "2026-11-20T23:29:50Z" },
    { "id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a02", "number": "008800", "at": "2026-11-21T00:15:00Z" },
    { "id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a03", "number": "001234", "at": "2026-11-21T15:00:00Z" },
    { "id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a04", "number": "005555", "at": "2026-11-21T15:01:00Z" },
    { "id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a05", "number": "001234", "at": "2026-11-21T18:00:00Z" },
    { "id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a06", "number": "001234", "at": "2026-11-21T18:00:20Z" }
  ] }
```

The site answers `200`:

```json
{ "results": [
    { "id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a01", "status": "duplicate", "name": "Sam" },
    { "id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a02", "status": "arrived", "name": "Ria" },
    { "id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a03", "status": "arrived", "name": "Sam" },
    { "id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a04", "status": "refused", "reason": "unknown_number" },
    { "id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a05", "status": "left", "name": "Sam" },
    { "id": "0b6f0a6e-6c1c-4d2a-9a51-0f0c3c9e1a06", "status": "duplicate", "name": "Sam" }
  ],
  "roster": { "full": false, "through": 59,
              "changes": [ { "seq": 58, "kind": "remove", "number": "008800" },
                           { "seq": 59, "kind": "upsert", "number": "008800", "name": "Max" } ] } }
```

Reading it:

- **1** is `duplicate`: the site recorded it on Friday, and the lost reply cost nothing. Sam's
  Friday visit is 15:45 to 17:29, as it was before the outage.
- **2** is credited to **Ria**, although `008800` is Max's by Monday. An entry belongs to whoever held
  the number when it was typed, however late it arrives.
- **3** and **5** are Sam's Saturday visit, 09:00 to 12:00.
- **4** is refused, `unknown_number`: nobody held `005555` on Saturday. It appears on the site's
  terminals page.
- **6** is `duplicate`: a double press, 20 seconds after entry 5, which counted. It is recorded
  and never counted.
- Ria's Friday has an arrival and no departure, and Friday's midnight has passed: a **forgotten
  sign-out**, with unknown hours, until a coach adds her departure.

The terminal now, in one local transaction: removes all six entries from its queue; applies the
roster (removes `008800`, then adds `008800` = Max); stores `through` = 59.

**Monday 08:10**: Max types `008800`. The terminal greets **"Welcome, Max"**, from the list it
updated twenty minutes ago.

**If Monday's reply had been lost too**, the terminal would have kept all six entries and sent the
identical request again after its backoff. The second reply would say `duplicate` for 1, 2, 3, 5
and 6, and `refused` / `unknown_number` again for 4 — the site stores that refusal once — and the
roster part would be the same. Nothing would be counted twice.

## 14. Rotating and revoking a key

A key has no expiry. Replace it when the terminal is rebuilt, when the key may have been seen by
someone who should not have it, or on whatever schedule the team likes.

**Rotating** (the terminal is working, and you want it on a new key):

1. Register a **new** terminal on the site (it can have the same name). Note the new key.
2. On the terminal, let the queue **empty**: wait until every entry has had a `200` reply. The
   site matches a resend by its `id` alone, under any key, so an entry the old key sent whose reply
   was lost is safe to resend under the new key: it comes back `duplicate` (or its stored refusal)
   and is never counted twice. But an entry **typed** before the new registration and never yet
   answered is judged against the new terminal's registration time, and refused as
   `before_terminal_registered`. Emptying the queue first is what avoids that.
3. Install the new key, and send `roster_after: 0` once, to fetch the whole list.
4. **Revoke** the old terminal on the site (press **Revoke**, then **Revoke now**). Its key stops
   working at once.

**Revoking** (the terminal was lost, stolen, or given away): revoke it on the site at once. Every
request with that key gets `401` from then on. Anything still queued on that device can no longer
be delivered; if the device comes back, its entries are listed nowhere, so read them off the device
and have a coach enter them by hand.

**A terminal whose key was revoked by mistake** shows "terminal key rejected". A revoked key cannot
be restored. Register a new terminal and install its key; but the entries the old key had queued
were typed before the new registration, so the site refuses them as `before_terminal_registered`.
They are listed on the terminals page, with their numbers and times, for a coach to enter by hand.
So: **revoke a working terminal only after its queue has emptied.**

The terminals page shows each terminal's registration time, when it was **last heard from** (any
request with its key, even one that was refused or was only fetching the list), and whether its
key still works.

## 15. A checklist for the builder

- [ ] The key is in a file only the terminal's service can read, and in no log.
- [ ] Every request is `POST https://<site>/attendance/terminal` with `Authorization: Bearer <key>`
      and `Content-Type: application/json`.
- [ ] An entry is written durably, with a new UUID and the UTC time, before the greeting is shown.
- [ ] The UUID never changes, and every resend uses it.
- [ ] The number is sent as a string, exactly as typed: the student's school ID, exactly six digits.
- [ ] `at` is UTC, `YYYY-MM-DDTHH:MM:SSZ`.
- [ ] The queue is sent oldest first, at most 500 per request.
- [ ] An entry is removed only after a parsed `200` reply with its result, whatever the status.
- [ ] A `400`, `5xx`, `503`, timeout or unparseable reply keeps everything and retries with
      backoff. A `401` stops sending and shows "terminal key rejected".
- [ ] No entry is ever dropped for its age.
- [ ] The roster is applied (`full` replaces, otherwise in order; `remove` deletes) together with
      storing `through`, and `through` is sent back as `roster_after`.
- [ ] A number not in the list is still queued and sent.
- [ ] Welcome / Goodbye comes from today's entries in the team's time zone, ignoring a press within
      60 seconds of that student's previous press that counted, and resets at local midnight.
- [ ] The clock is synchronised by NTP, survives a power cut (RTC), and entries are refused locally
      until it is set.
- [ ] With an empty queue the terminal still checks in about once a minute.

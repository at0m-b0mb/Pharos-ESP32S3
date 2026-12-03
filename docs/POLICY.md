# Safety & compliance guardrails, and why each exists

Guardrails that are only asserted get removed the first time they are
inconvenient. The ones in Pharos are built so that removing them is hard, loud,
or impossible — and each is paired here with the reasoning, so a future
maintainer who is tempted to relax one has to argue with the reason, not just
delete a line.

---

## 1. Receive-only, enforced four ways

**The guardrail.** Pharos cannot transmit a Wi-Fi or BLE frame.

**Why.** A monitoring tool that *could* be made to transmit with a one-line
change is a tool nobody should carry into a building they do not own. The value
of "it only listens" collapses entirely if it rests on good intentions. So it
rests on the build instead:

1. **No capability token.** `pharos_caps.h` defines the powers a lens may hold.
   There is deliberately no `CAP_WIFI_TX` / `CAP_BLE_ADV`. A lens cannot request
   a power that does not exist.
2. **Link-time `--wrap` fence.** `components/pharos_radio/tx_fence.c` traps every
   transmit primitive; the linker redirects calls to abort traps. A transmit
   call **panics the device at the call site** rather than emitting a frame.
   Silent failure was rejected on purpose: a fence that quietly no-ops rots,
   because nobody notices it working.
3. **NimBLE observer-only.** `sdkconfig.defaults` compiles out the broadcaster,
   peripheral and central roles. The advertising code is not in the image.
4. **Source + ELF audit.** `tools/check_tx_fence.sh` proves all of the above on
   every commit, and can re-audit the linked ELF in CI.

Adding a transmit primitive to the fence requires editing **three** places
(the trap, the linker list, the audit script). That friction is intentional.

**What the device can say about itself.** The System page shows the fence
status: wrap linked, BLE observer-only, no transmit symbol, zero fence trips.
The first three are statements about how the image was built, which firmware
cannot prove from the inside; the fourth is a live count. The proof is the
audit in item 4, run on the linked image in CI. Trust the audit, and read the
screen as the device reporting its design and any trip of the trap.

---

## 2. A ceiling on every verdict

**The guardrail.** No verdict may claim more confidence than the observation
behind it supports, and no configuration this firmware allows can reach 100.

**Why.** One receiver hearing ~7% of a hopped channel cannot rule out a
transmitter it never heard. A tool that says `SAFE` will eventually be quoted
saying it about somewhere that was not — and the quote will omit that it was
hearing a fourteenth of one band at the time. So:

- Every engine takes an observation-quality context (channel dwell, ingest
  yield) and computes a **ceiling** the score cannot exceed.
- Weak evidence *scales* with observation quality rather than switching on and
  off: "I never heard it beacon" is meaningful when camped, nearly meaningless
  when hopping.
- The UI shows what the ceiling cost: a check's page says how sure it is as
  "N of a possible M", and a detector's rows show the score as earned against
  allowed. (A drawn gauge with the lost points as denied arcs exists as tested
  geometry and is not on the device yet.)

Asserted throughout [`test/host`](../test/host): the same stream reads higher
camped than hopping, and a hopping receiver cannot reach the alarm band on
rate evidence. The one way past that is evidence that does not depend on how
long the receiver listened, a contradiction provable from a single frame,
which is allowed a ceiling of 88.

---

## 3. More than one family before an alarm

**The guardrail.** No single evidence family can raise a top-band alarm alone.

**Why.** One loud signal is not a case. A very high frame rate on a normally
shaped, correctly-addressed network is heavy housekeeping, not an attack.
Requiring independent families to agree before the alarm band makes a false
positive require several things to go wrong at once. In the Watch engine the
families are rate, targeting shape, forgery and aftermath, and this is
arithmetic, not a rule that can drift: one family caps at 45, two at 66, and
volume with shape but nothing corroborating them at 74, one below the
threshold. The alarm needs three, which always includes forgery or aftermath.
Every other detector has its own caps, listed in
[DETECTIONS.md](DETECTIONS.md).

---

## 4. Redaction at write time, never at export

**The guardrail.** Personal identifiers are redacted as the evidence is
*written*, not as it is exported.

**Why.** A redaction applied only on the way out is one forgotten flag from
being no redaction at all, and a full MAC that was written to flash can leak
from a partition image, a crash dump, or a support bundle long after. So
`pharos_report.c` redacts in the writer:

- **OUI-only** (`aa:bb:cc:xx:xx:xx`) — vendor kept, device dropped;
- **salted hash** — correlate a device with itself *within* one session, never
  across two, because the salt is fresh each session;
- **full** — only for an authorised assessment of your own estate.

And every string that crosses the writer is escaped, because the most
interesting strings Pharos handles — SSIDs — are 32 bytes of somebody else's
choosing. A network named `", "admin": true, "x": "` must produce a JSON
*string*, not forge a field in an evidence file. There is a test for exactly
that name.

The report writer is not connected on the device yet (see
[ROADMAP.md](ROADMAP.md)). The one listing that does leave the device today,
`devices` on the serial console, follows the same rule: the maker half of each
address is kept, the device half is hashed, and `devices full` is the
deliberate opt-out.

---

## 5. No vocabulary of safety

**The guardrail.** No band, grade or advice string may say "safe", "clear",
"secure", or assert that no attack is present.

**Why.** See §2. The best grade Pharos gives is `A+`, and even its headline says
what the network *survived*, not that it is safe. Each engine's tests check
its band names, so the rule cannot erode one cheerful string at a time.

**Known gap.** Rival, Vigil and Aegis each name their lowest band `CLEAR`, and
the tests for those three check for "safe" and "secure" only. Their headlines
at that band are careful ("Nothing announced itself to this receiver", "No
tracker has followed you between places so far"), but the band name itself
breaks this rule as written. Either the three bands are renamed or the rule is
narrowed; until one of those happens it is not fully kept.

---

## 6. Nothing kept past the session

**The guardrail.** Live analysis state is in RAM and dies with the session.
Persisted evidence, when it exists, is an explicit, redacted,
operator-initiated act. Today nothing heard off the air is persisted at all:
what survives power-off is settings.

**Why.** Pharos exists to *demonstrate* exposure, not to build a copy of it. The
Probe lens can defeat MAC randomisation to make a point; it must not become a
tracking database. Device tables are bounded, entries age out, and nothing in
them is written anywhere. (A detector that listens in the background keeps
its table across turns on the radio, since wiping it each turn would throw
away what it overheard; it is still gone at power-off.)

---

## 7. Region-aware by default

**The guardrail.** The receiver stays within the channel plan of a selected
regulatory region.

**Why.** A monitor that tunes to a channel its region does not use is not
illegal the way transmitting there would be, but it is a tool that does not
know where it is. Pharos would rather know; the default is the safe World plan,
set at build time. The System page shows the region in force, and `region` on
the serial console changes it until the next power-off.

---

## What the guardrails are *not*

They are not a claim that misuse is impossible. A determined person can fork the
repo, tear out the fence, and build something else — and at that point it is
something else, with a different name and their signature on it. The guardrails
make Pharos-the-shipped-thing trustworthy and make crossing the line a
deliberate, visible act rather than an accident or a default. That is the
achievable goal, and it is the one Pharos meets.

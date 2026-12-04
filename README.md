<p align="center">
  <img src="assets/branding/banner_alive.gif" alt="Pharos — the lighthouse that listens" width="100%">
</p>

<h1 align="center">Pharos</h1>

<p align="center">
  <b>A defensive, receive-only RF observatory for the Waveshare ESP32-S3-Touch-AMOLED-1.75C.</b><br>
  A lighthouse that listens: it watches the 2.4&nbsp;GHz air, tells you what is happening in plain words,<br>
  shows its working when you ask - and is honest about what it cannot hear.
</p>

<p align="center">
  <a href="https://at0m-b0mb.github.io/Pharos-ESP32S3/"><img alt="flash from browser" src="https://img.shields.io/badge/⚡_flash-from_your_browser-1FB6C9"></a>
  <a href="#the-transmit-fence"><img alt="posture: receive-only" src="https://img.shields.io/badge/posture-receive--only-3DDC84"></a>
  <img alt="host checks" src="https://img.shields.io/badge/host_checks-4180104_passing-C9973F">
  <img alt="platform" src="https://img.shields.io/badge/platform-ESP32--S3-2A6C82">
  <img alt="idf" src="https://img.shields.io/badge/ESP--IDF-5.5%20%7C%206.0-444">
  <img alt="license" src="https://img.shields.io/badge/license-MIT-blue">
</p>

---

## What it is

Pharos turns a £40 round-screen dev board into a **touch-first instrument for lawful wireless defence and training**. It is built for the two people who should own a tool like this:

- **the blue-teamer** walking a site, who needs to know if somebody is knocking clients off the Wi-Fi, whether the access points are configured the way policy says, and what the room is leaking; and
- **the learner** — red or blue — who needs to *understand* those attacks on real instrumentation without a lab full of gear, and without ever transmitting a frame.

It is inspired by the usability and extensibility of the Evil-M5Project, and deliberately takes the opposite stance on one thing: **Pharos cannot transmit.** Not "does not by default" — *cannot*. That is enforced by the build, checked in CI, and provable on the device's own screen. See [the transmit fence](#the-transmit-fence).

> [!IMPORTANT]
> **Authorisation first.** Even passive monitoring is regulated in some places, and *acting* on what you find is your responsibility. Use Pharos only on networks and in engagements you are authorised to assess. Read [docs/SAFETY.md](docs/SAFETY.md) before you switch it on.

## Meet the keeper

<p align="center">
  <img src="assets/branding/keeper_alive.gif" width="300" alt="The keeper's day: quiet, listening, tea, reading, radar - then worth a look, a real finding, act on this, all clear, not watching">
  &nbsp;&nbsp;
  <img src="assets/branding/pharos_tour.gif" width="300" alt="A tour of the device, photographed off the glass: home, Watch, Follow, Find, every detector, What I found, one finding">
</p>

Pharos is a lighthouse, so it has a lighthouse to look after you. **The keeper** is a little one - a striped tower with a door and a porthole, a balcony, a lantern room with a face in the glass, and a lamp on top lit in the colour of the room. It lives on the screen and tells you, before you read a word, how things are: it smiles when the air is quiet, points when something is worth a look, fidgets at a real finding, throws its arms up with its lamp flaring red when something is being done to the air, and dozes with its lamp out when nothing is listening.

**Left:** the keeper's day. The frames are the device's own, and so is the timing - [`tools/avatar/make_gif.py`](tools/avatar/make_gif.py) compiles the firmware's animation code and asks it which frame to show every tenth of a second. **Right:** a tour photographed off a running device.

<p align="center">
  <img src="assets/screens/keeper_tour.png" width="100%" alt="Five screens photographed off the device: home, What I found, one finding, a sensor face, Find">
</p>

<p align="center">
  <img src="assets/branding/keeper_moods.png" width="88%" alt="The keeper's five moods">
</p>

**The face can never say more than the words.** The mood is not picked anywhere near the drawing code - it is derived from the same verdict the headline uses, and the host suite walks every combination: the keeper is never calmer than the word under it, and every animation frame keeps the level of the mood it came from. A smiling keeper over *act on this* would be a lie, so it cannot be drawn.

When the room is quiet it gets on with its day - it listens on headphones, has a cup of tea, reads, sweeps its beam, sends out a radar pulse - and it celebrates for a moment when a finding clears:

<p align="center">
  <img src="assets/branding/keeper_scenes.png" width="88%" alt="Idle scenes: listening, tea, reading, sweeping, radar, all clear">
</p>

**Two keepers ship.** The lighthouse is the default; the original round lantern is still there - *Settings → keeper* switches between them, and the choice is remembered.

### Using it

| Do this | And you get |
|---|---|
| **Look at it** | The keeper, one word (*all quiet* / *worth a look* / *take care* / *act on this*), what is happening and what to do about it |
| **Swipe, or tap an edge** | The places in a row, each a question - **The Room, Attacked?, Followed?, This place, Find it, More** - with dots on the rim to say where you are. A question's page lists its watches: a row opens one, the middle opens the one with the most to say, and back climbs one level |
| **Tap the keeper** | **What I found**: every finding by name, most serious first, and every detector that has something to say |
| **Tap a finding** | Its card - what it is, how long, how sure, what to do - and tap again for **technical details**: which detector saw it, its address and maker, score against ceiling, first and last seen |
| **Press and hold anywhere** | Home |

If something is being **done** to the air - a deauthentication flood, an evil twin - or a tracker has stayed with you, the keeper comes to the front on its own and the speaker sounds. Only for findings the detector is *sure* of: a possible attack is shown as one, in orange, and waits on the front page instead of interrupting.

Both keepers are built in Blender from source ([`tools/avatar/`](tools/avatar)): every mood, scene and pose is rendered from one script (`KEEPER_STYLE=v2` for the lighthouse) and converted to flash images. They cost flash and, because the whole app image is copied into PSRAM at boot, the same bytes of PSRAM - never the internal RAM the radio lives in, which is the one budget the screen may never outbid.

**The things it finds are modelled too.** A finding's card shows the thing itself at the keeper's side - a security camera, a body camera, a plate reader on its pole, camera glasses, a drone, a tracker tag, the orange handheld, the pocket sniffer with its face, a box with antennas, a transmitting mast, a phone leaking names - each built in Blender in the keeper's own studio ([`tools/avatar/build_props.py`](tools/avatar/build_props.py)), so the card says what it is talking about before you read a word. None is a brand's logo: a body camera is the shape of a body camera, not any company's.

## Why it is different

Most hobby RF tools answer "is there an attack?" with a confident yes/no. Pharos will not, because the hardware will not let it be honest that way:

> The ESP32-S3 has **one receiver**. To cover 2.4 GHz it hops, so it hears roughly **7% of any one channel** at a time. Multiplying an observed count by fourteen gives an *estimate*, not a *measurement*.

So every verdict Pharos produces carries a **confidence ceiling** derived from how much of the channel it actually heard. A deauth flood reads `FLOOD LIKELY` when you camp on its channel and only `SUSPICIOUS` when you keep hopping — the same traffic, a different honesty. There is no band named "safe". Absence of evidence on a receiver that hears 7% of the air is not evidence of absence, and the firmware never pretends otherwise.

But the ceiling has to punish the **right** thing, and that distinction is the heart of the Watch engine. Hopping weakens an *extrapolated rate* — you heard 7% of a second and multiplied by fourteen. It does not weaken a **contradiction**. If a network advertises that its management frames are cryptographically protected (802.11w), then an *unprotected* deauthentication frame claiming to come from it is forged, and hearing it during a 200 ms visit makes it no less forged. Evidence like that is dwell-independent, and Pharos says so: such a verdict raises its own ceiling to 88 and may alarm while hopping. Nothing ever reaches 100.

This honesty is not a disclaimer bolted on. It is arithmetic, and it is [tested](test/host): 4,180,104 host checks assert, among much else, that volume and targeting shape **together** can never reach the alarm band — a busy network is not an attack — and that every forgery test has a benign twin it must refuse to fire on.

## What it looks like

Every screenshot below is **generated from the firmware's own code** — the real
`pharos_round`/`pharos_style` geometry, driven by the real detection engines, fed
by the real training scenarios. Nothing here is a mock-up drawn in a design tool.

<p align="center">
  <img src="assets/screens/watch_camped.png" width="31%" alt="Watch, camped: FLOOD LIKELY at 88">
  <img src="assets/screens/watch_hopping.png" width="31%" alt="Watch, hopping: SUSPICIOUS at 60">
  <img src="assets/screens/watch_proven.png" width="31%" alt="Watch, hopping, proven forgery: FLOOD LIKELY at 88">
</p>

**These three are the whole argument.** The first two are the *identical event
stream*. Camped on the channel the Watch engine reaches `FLOOD LIKELY` at 88;
hopping across 1–13 the same evidence tops out at `SUSPICIOUS` at 60, with the
red ceiling tick sitting right on the score — you are not entitled to claim
more.
That attacker rode the access point's own sequence counter and gave away only
its position, which is a *measurement*, and measurements are what hopping ruins.

The third is a different attack against a network that **requires** protected
management frames. The unprotected disconnects are then a contradiction rather
than an estimate, so the same hopping receiver alarms at 88.

Around the top of each face, sixteen bars are the last sixteen seconds of
disconnect traffic — because a steady trickle and one violent burst produce the
same ten-second average and are not the same event. The four **named chips** say
what the evidence actually was: `RATE`, `SHAPE`, `FORGE`, `AFTER`. "Why does it
think so" is answerable from the glass, not from the manual.

### It teaches itself

A device with twenty-one tools, four verdict colours and a touch surface with
no visible buttons cannot be learned by poking at it. The console banner
explained the controls, which is no help at all to somebody holding the device
and looking at the *glass*.

So on first boot the glass explains itself — seven steps, once, remembered in
NVS, replayable forever with `guide` on the console.

<p align="center">
  <img src="assets/screens/guide_sides.png" width="31%" alt="Guide: change tool">
  <img src="assets/screens/guide_verdict.png" width="31%" alt="Guide: the colour key">
  <img src="assets/screens/guide_ring.png" width="31%" alt="Guide: the home ring">
</p>

Each step **shows the gesture rather than describing it** — the outline of a
zone appears and a fingertip pulses inside it, travelling between the two side
zones for the one that has two. You copy what you just watched instead of
skimming a sentence about it. The order is controls first (you cannot explore
without them), then the colour key (it is the key to every other screen), then
the two pieces of vocabulary that are genuinely unusual: the ring of dots and
the evidence chips.

Anyone who already knows the device leaves in one press.

### Touch, in full

|  | Ordinary pages | Detail page |
|---|---|---|
| **left edge** | previous tool | page up |
| **right edge** | next tool | page down |
| **centre** | start the tool | open the focused row |
| **bottom strip** | show the evidence | — |
| **anywhere, held** | stop and step back | stop and step back |

On **Home**, tapping a watch dot jumps straight to that watch and tapping the
middle opens the Survey. The physical BOOT button mirrors the essentials:
short press steps, hold stops.

### The reading order

Every screen in Pharos is built from one design system, **LUMEN**
(`components/pharos_ui/pharos_style.h`), and every screen puts its content in
the same order:

> **colour → word → number → evidence → action**

The soft aura behind the centre carries the verdict *before you have read a
single glyph* — you can take the answer from across a room and stop there. The
word confirms it. The number is **support, and is deliberately set smaller than
the word it explains**; the face this replaced had that backwards, at 48 px of
score above 26 px of meaning, which is why it read as a number generator rather
than as a judgement.

Nothing on the glass is smaller than 14 px. At 466 px across a 1.75 inch circle
this panel is 266 ppi, so the old face's 12 px body text was about 1.1 mm of cap
height — legible in a screenshot, mush in a hand.

<p align="center">
  <img src="assets/branding/gallery.png" width="100%" alt="Pharos screen gallery">
</p>

Regenerate them yourself — and note that the generator **bounds-checks every
primitive against the panel's safe radius**, so "does the UI fit on a circle" is
a CI result rather than an opinion:

```bash
make -C tools/render        # writes assets/screens/*.png
make -C tools/render check  # asserts nothing escapes the glass
```

### And the panel will send back what it actually drew

The renderer proves the *simulation* fits the circle. It cannot know that a real
font is wider than the 0.6em the layout was solved with, or that an engine
produced a string only live air can produce. So the device renders its own
widget tree with `lv_snapshot` and streams it back over the console:

```bash
python3 tools/screen/grab.py shot.png            # one face
python3 tools/screen/grab.py shot.png --lens wifi.watch
python3 tools/screen/sweep.py                    # every lens + a contact sheet
python3 tools/screen/sweep.py --detail           # ...and each advice page and row list
```

The sweep runs the **same safe-radius check against the real capture** that
`tools/render check` runs against the simulation, and fails if any lit pixel
escapes the glass.

Every payload line is marked and the stream is checksummed, because the first
version of this was not: the logger shares that console, and a log line landing
mid-transfer was spliced into the payload and every pixel after it invented. The
host now **refuses to write a file it cannot verify** rather than showing you a
picture that is not what the panel drew.

> Needs `pyserial` and `pillow`. Run it from a shell where ESP-IDF's
> `export.sh` has **not** been sourced — that swaps the interpreter for one
> without them.

### And the parsers are fuzzed under sanitizers

Every 802.11 frame and BLE advertisement this firmware reads is a buffer
somebody else chose. The engines are pure C11 with no allocation, so that
entire surface is reachable from the host:

```bash
make -C test/fuzz                          # ~200k inputs + 50k streams
make -C test/fuzz long                     # a million
make -C test/fuzz replay SEED=12345        # one input, to reproduce a failure
make -C test/fuzz replay-state SEED=12345  # one verdict stream, likewise
```

It builds with **ASan and UBSan on by default** — without them it would only
prove the parsers return — and each input is handed to the targets in a
heap block of exactly its own length, so a walker that steps one byte past
its limit is caught rather than landing harmlessly in a larger buffer.

### And the verdicts are fuzzed too

Surviving hostile bytes is the smaller half of the promise. What this device
actually claims is about what it *says*: that a number on the glass never
exceeds the ceiling its evidence earned, that it never reaches certainty, and
that a headline is never richer than what was observed. Those live in
sequences of observations over time, so a buffer fuzzer cannot reach them.

The second harness drives the scoring engines with random event **streams**
and checks the invariants after every step — with time deliberately
misbehaving, because the Wi-Fi driver callback, the NimBLE host task and the
dwell ring are three producers with their own clocks reaching one consumer.
Timestamps arrive out of order, repeat, and jump by an hour.

It also reports which guarded states it actually reached, and fails if one was
never exercised — an invariant behind an `if` proves nothing when the condition
never holds, and a fuzzer that never reaches the interesting state passes
silently and looks like evidence.

It has already paid for itself four times:

- **Twin's verdict depended on the order the scan filled its table.** Three
  tie-breaks resolved to whichever access point sat earlier in the array, so
  one unchanged room could score 78 on one sweep and 88 on the next. Ties are
  broken on the lowest address now, which makes the verdict a function of the
  group rather than of the scan order.
- **Aegis would publish certainty if a contributing engine regressed.** It
  takes each detector's own score and ceiling on trust, and the overall
  ceiling is a *minimum* — so an impossibly high contributor never lowered it
  and went straight to the glass. The numbers are clamped at the door now, and
  the aggregate ceiling is bounded by `PA_CEILING_MAX`, which is 99 and not
  100 on purpose.
- **Flood treated an unmeasured window as a ten-second one.** A `window_ms`
  of 0 means the caller never timed the sweep, and it was being substituted
  with ten seconds and then used as the denominator of a churn rate — so the
  engine published SUSPICIOUS off a window nobody had timed. The clearest
  statement of it is in the test: the same 24 networks scored **58 blind and
  51 timed**, so failing to measure made the detector *more* confident.
- **Two of its own first invariants were wrong**, which is worth recording:
  one assumed Census's four component scores were ceilings, and one assumed a
  uniformly badly configured roaming group must score zero. Both were my
  misreading rather than the firmware's error, and both were caught by
  checking the engine instead of believing the test. A new failing assertion
  is a hypothesis.

The sequence is seeded rather than coverage-guided. That trades some reach for
something worth more in CI: the same seed gives the same bytes on every machine
forever, so a failure is replayable with one number instead of a corpus.

Beyond crashes it asserts post-conditions the sanitizers cannot see — that a
walker terminates, that an output never exceeds the buffer it was given, that
cleaning already-clean text changes nothing, and that a parser's answer about a
*truncated* frame is never richer than its answer about the whole one.

## The lenses

A **lens** is one tool. The device is built from whatever lenses are compiled in; adding one is adding a folder with one `.c` file. Every lens declares its hardware powers at compile time, and the radio layer refuses to receive, tune or scan for a lens that did not declare it.

| Lens | Team | What it does |
|------|------|--------------|
| **Spectrum** | 🔵 recon | 2.4 GHz channel load, one row a channel — the map you read the others against. States, permanently, that it is deaf above 2.4 GHz. |
| **Watch** | 🔵 detect | Grades deauthentication / disassociation floods across four evidence families — rate, targeting shape, forgery, and whether the clients actually came back — with a confidence ceiling. The headliner. |
| **Census** | 🔵 audit | Grades every nearby network A+…F on what it would take to break in — auth, 802.11w, cipher, WPS. |
| **Twin** | 🔵 detect | Finds the rogue AP wearing a name that belongs to someone else — and scores BSSID multiplicity at *zero*, because roaming is not an attack. |
| **Karma** | 🔵 detect | Catches the rogue AP that answers to *any* name a passing phone asks for — while scoring a legitimate multi-SSID deployment at zero. |
| **Mirage** | 🔵 detect | Detects the beacon/SSID-spam flood that fills every phone's network list — the exact attack the ESP32 world is famous for — while scoring a dense city as *busy, not hostile*. |
| **Locate** | 🔵 hunt | Once a source is flagged, walk toward it: a smoothed RSSI *hotter / colder / here* game. Finds a transmitter without becoming one. |
| **Aegis** | 🔵 command | **The one screen that tells the story.** Every other lens forgets; Aegis remembers. It latches each finding with the time it happened, so a burst that fired while you were looking at another lens is still there ten minutes later — and it scores a *sequence* (recon → twin → disruption → collection) far above the same alarms in a jumble, because that ordering is an operation rather than a noisy afternoon. |
| **Vigil** | 🟢 personal | **Is an item tracker travelling with you?** The first lens to use the Bluetooth radio. Seeing an AirTag means nothing — a café has a dozen. What matters is whether one is still with you *after you have moved*, so Vigil infers movement from the Wi-Fi landscape turning over and only counts a tag that survives it. Never claims intent, never says you are safe. |
| **Squall** | 🔵 triage | **"The Wi-Fi is down — is it broken, busy, or jammed?"** Three problems with three completely different responses, identical to the user. Squall separates them on the one measure that works: *energy versus decodability*. Loud **and** productive is a busy building. Loud and **barren** — fewer frames per second than a single AP's beacons — is the shape of a jam. A busy office is never called an attack. |
| **Harvest** | 🔵 detect | Catches somebody collecting your handshakes to crack offline — the attack where nothing breaks and nobody complains. Separates the **forced** cycle (knock a client off, catch it reconnecting) from the **clientless PMKID** solicitation, and knows a rebooting router looks identical to one forced cycle. |
| **Sentinel** | 🔵 audit | Answers the question that starts incidents: *what changed since I last swept this site?* Adopt a baseline while the estate is clean, then it diffs every later sweep — new radios, a network that quietly dropped its 802.11w, an AP gone missing — and scores a **downgrade** far above ordinary churn. |
| **Probe** | 🟣 recon | Shows a room what its phones broadcast about their owners, and defeats MAC randomisation to prove the point. Awareness-session gold. |
| **Ward** | 🔵 detect | Guards one network you choose: camps on its channel and runs Watch's engine on that network's frames alone, and asks Twin about anything else wearing its name. |
| **Roster** | 🔵 audit | Every device in the room, by maker and kind, with the single worst thing each one exposes. An inventory, never an accusation. |
| **Rival** | 🔵 detect | Attack hardware that announces itself — a Flipper, a Pineapple, a Pwnagotchi, a deauther board — and Bluetooth pairing-popup spam. Presence is capped; only a tool being *used* reads as in use. |
| **Whisper** | 🟢 personal | Inaudible 18–21 kHz tracking tones, on the microphone. Keeps no audio. |
| **Survey** | 🔵 audit | Running counts for the session: networks, open ones, ones without 802.11w, devices naming networks, tools seen. |
| **Ring** | ⚙️ setup | Which detectors take a turn on the radio, and the lap time that results. |
| **Footprint** | 🔴 train | The red team's mirror: grades how *detectable* an attack is, names the family that gives it away, and tells you whether a hopping defender would even notice. Receive-only OPSEC. |
| **System** | ⚙️ audit | Battery, region, settings, and the transmit fence's own status. |

Red, blue, and purple all run on the **same engines**. A drill (`drill N` on the console, or Footprint's button) doesn't simulate a detector — it drives the actual one, so what you learn on it is exactly what you see in the field. **Everything the device can warn about, the exact words it uses and what it cannot see is in [docs/DETECTIONS.md](docs/DETECTIONS.md).** See [docs/REDBLUE.md](docs/REDBLUE.md) for how Pharos serves each side.

### For red teams: know your own signature

Pharos will not transmit — that's the whole point, and it's why it can go into rooms offensive tools can't. What it gives a red-teamer instead is arguably more valuable: **OPSEC insight**. The **Footprint** lens grades any attack from the defender's side of the glass, against a camped defender *and* a hopping one:

<p align="center">
  <img src="assets/screens/footprint.png" width="46%" alt="Footprint: OPSEC detectability">
  <img src="assets/screens/mirage.png" width="46%" alt="Mirage: beacon-flood detection">
</p>

Left: a broadcast deauth flood reads **BLARING** to a camped defender (88) but only 60 to a hopping one — the dominant tell is *frame rate*, and the takeaway is stated plainly: *loud when watched, a hopping defender misses it*. Right: **Mirage** catching a 300-name beacon flood at **FLOOD LIKELY**, while a dense-city rooftop of 60 real networks scores *busy, not hostile*.

## The transmit fence

Receive-only is the product, so it is enforced four ways, and CI checks all four:

1. **Capability tokens.** Every lens declares its powers at compile time. There is no `CAP_WIFI_TX` token to hold — you cannot request what does not exist.
2. **Link-time wrap fence.** Every Espressif/NimBLE transmit primitive (`esp_wifi_80211_tx`, `esp_wifi_deauth_sta`, `esp_now_send`, AP-mode `esp_wifi_set_mode`, …) is redirected by `-Wl,--wrap` to an abort trap. Call one and the firmware halts at the call site rather than emitting a frame.
3. **Build-time role fence.** NimBLE is compiled **observer-only**; the advertising and connection code is not in the image. The BLE scan is additionally **passive** — an *active* scan answers every advertisement with a `SCAN_REQ`, which is a transmission, so `passive = 1` is audited in CI like every other mechanism.
4. **Source audit.** [`tools/check_tx_fence.sh`](tools/check_tx_fence.sh) greps the tree for transmit primitives and verifies all four mechanisms, on every commit.

The **System** lens shows the fence's status on screen: how the image was built, and a live count of trapped transmit attempts, which must be zero. The proof is the audit below, which CI runs against the linked image. A device that asks to be trusted in a building it does not own should be able to show its working, and this one can.

```bash
./tools/check_tx_fence.sh        # → FENCE INTACT - receive-only posture verified.
```

## Evidence you can defend

> [!NOTE]
> **Built and tested, not yet connected.** The record chain and the report
> writer below are engines with their own tests. Nothing on the device calls
> them yet: Pharos keeps no record of what it hears and cannot write a report
> today. [docs/ROADMAP.md](docs/ROADMAP.md) says where this is going.

A report anyone can edit afterwards is a note, not evidence. Every record the
chain commits is hash-linked to the one before it:

```
H(n) = SHA-256( H(n-1) || seq || t_us || kind || payload )
```

Modification, deletion, insertion and reordering are all caught by
`phc_verify` — each has a test. Addresses are redacted **at write time** (OUI-only
or salted-hash), never at export, so a full MAC that was never written cannot
leak from a partition image or a crash dump.

What it deliberately does *not* claim: this is **integrity, not authorship**. A
device you can disassemble cannot keep a signing key from its owner. Publish the
head digest somewhere you don't control — a ticket, a message to the client at
the end of the walk — and you have a timestamp someone else witnessed. That is
the honest version of the guarantee, and it is the one Pharos makes.

## Build & run

**The engines and UI geometry build and test with no board at all** — do this first, it is fast and catches the most:

```bash
make -C test/host                # 4180104 checks, 0 failures
```

> [!TIP]
> **⚡ Flash it from your browser — no toolchain.** Open **[at0m-b0mb.github.io/Pharos-ESP32S3](https://at0m-b0mb.github.io/Pharos-ESP32S3/)** in Chrome or Edge, plug the board in over USB-C, and click Install. The newest release is chosen for you and every earlier one is in the list. The page serves the same audited binary as each release, can check the file against the release's published checksum before you install it, and flashes over Web Serial — nothing is uploaded anywhere.

**Prebuilt firmware** is attached to each [release](https://github.com/at0m-b0mb/Pharos-ESP32S3/releases) — a single flashable image built and audited in CI:

```bash
esptool.py --chip esp32s3 erase_flash        # once, if the board ran v4.3.0 or older: the app partition grew to 7 MB
esptool.py --chip esp32s3 write_flash 0x0 pharos-v4.6.1-esp32s3.bin
```

**Build it yourself**, with [ESP-IDF](https://docs.espressif.com/projects/esp-idf/) 5.5 or newer:

```bash
idf.py set-target esp32s3
idf.py build flash monitor
```

The pin map, the panel and touch drivers and LVGL come from Waveshare's managed BSP component (pinned in [`main/idf_component.yml`](main/idf_component.yml)). Pharos starts the panel itself from those pieces, so that it never shows an undrawn screen, and has its own small drivers for the battery chip and the motion sensor.

## Architecture at a glance

Two cores, split by role. The receive callback has a hard real-time budget and does the minimum; every frame it summarises is handed to the detectors on the other core, and the engines that *reason* are pure C working on copied data — which is why all of it is testable on a laptop.

```mermaid
flowchart LR
  subgraph C0["core 0 · protocol / RX"]
    direction TB
    RX["Wi-Fi promiscuous RX<br/>· BLE observer ·"]
    FENCE{{"transmit fence<br/>❌ cannot transmit"}}
    CAP["capability gate<br/>(lens declares its powers)"]
    RX --> CAP
    FENCE -. guards .- RX
  end

  RING["lock-free ingest ring<br/>drop-count → confidence ceiling"]

  subgraph C1["core 1 · analytics — pure C, host-tested"]
    direction TB
    ENG["detection engines<br/>watch · census · twin · karma · mirage<br/>probe · locate · sentinel · harvest<br/>aegis · opsec · flood · range · power"]
    EVID["evidence (built, not yet connected)<br/>report · redact-at-write<br/>sha256 + tamper-evident chain"]
    ENG --> EVID
  end

  UI["round-screen HUD<br/>keeper · home ring · What I found<br/>built from the lens registry"]
  AUDIT(["CI audits<br/>fence · lenses · display · sources · host tests · fuzzing"])

  CAP -->|"frame summaries"| RING --> ENG
  ENG -->|"verdict snapshot"| UI
  AUDIT -. verifies .-> FENCE
  AUDIT -. verifies .-> ENG
```

- **`components/pharos_engine/`** — the judgement. Pure C11, no ESP-IDF, no allocation, no floating point in scored paths. Every detector, the evidence chain, and the round-screen maths live here, and every line of it is host-tested.
- **`components/pharos_radio/`** — the only component that touches the radio, and the four-mechanism [transmit fence](#the-transmit-fence) around it.
- **`components/pharos_ui/`** — everything on the glass. `pharos_ui.c` is the run loop and `ui/` holds it split by topic (state, the watchtower, findings and alerts, navigation, one file per kind of page - see [`ui/README.md`](components/pharos_ui/ui/README.md)); `pharos_hud.c` owns the LVGL widgets; `pharos_halo.c`, `pharos_style.c` and `pharos_round.c` are the design system, tested as maths before a pixel is drawn; `img/` is the keeper and the pictures, generated from Blender.
- **`components/pharos_core/`**, **`pharos_bsp/`**, **`pharos_audio/`**, **`pharos_sense/`** — the lens registry and event bus, the board, the speaker and the sensors.
- **`lenses/pharos_lens_*/`** — one detector or tool per folder, self-registering via a constructor; `main.c` names none of them. Adding a detector is adding a folder here.
- **`main/`** — start-up and the serial console. **`tools/`** — the audits CI runs, the Blender pipeline (`avatar/`), the screen photographer (`screen/`) and the bench helpers (`bench/`). **`test/host/`** — the host test suite.

Full detail in [docs/DESIGN.md](docs/DESIGN.md).

## Documentation

| | |
|--|--|
| [docs/DESIGN.md](docs/DESIGN.md) | Architecture, the honesty model, and how to add a lens. |
| [docs/REDBLUE.md](docs/REDBLUE.md) | How Pharos serves red, blue and purple teams — lawfully. |
| [docs/POLICY.md](docs/POLICY.md) | The safety guardrails, and *why* each one exists. |
| [docs/DETECTIONS.md](docs/DETECTIONS.md) | Everything the device can warn about, in its own words, and what it cannot see. |
| [docs/HARDWARE.md](docs/HARDWARE.md) | The board, the pin map, and what is settled versus still open. |
| [docs/SAFETY.md](docs/SAFETY.md) | Legal & ethical use. Read before switching on. |
| [docs/ROADMAP.md](docs/ROADMAP.md) | What is on the device, what is built but not connected, and what comes next. |
| [CONTRIBUTING.md](CONTRIBUTING.md) | The four rules that are the product, not style. |
| [⚡ Web flasher](https://at0m-b0mb.github.io/Pharos-ESP32S3/) | Flash any release from Chrome/Edge over USB — no toolchain. Built by [`tools/site/`](tools/site). |

## Status

**v4.6.1 — the page swap, as it was:** changing page is a cut and a quick fade again; the 90 ms fade-out v4.6.0 added read as a blink on the glass and is gone. **v4.6.0 — read against the attack:** every detector read line by line against the attack it is for, forty-five findings each written as a failing test first; missed attacks caught and false alarms gone; the keeper plays through its gestures, and 2.2 MB of flash came back. On **v4.5.0 — the whole ring listens:** every detector that can overhears under every other and is judged in the background; Bluetooth is heard all the time; a detector opens as a card, the splash is seen, pages change in the dark, and 5 MB of memory came back. On **v4.4.0 — always listening:** Watch hears every frame whichever detector holds the radio, is judged in the background and asks for the radio itself; an attack is named, held and declared over; the device can play a drill to itself; the keeper speaks and the things it finds are modelled. On **v4.3.0 — four questions on the ring:** Attacked? Followed? This place? Find it, each a page of its watches, and every screen reviewed by eye. On **v4.2.1 — the drills drill:** every Footprint drill reachable and judged by its own watch. On **v4.2.0 — every detector tested on real air:** about forty engine faults fixed; quiet in a cafe, an office and at home, still loud when it matters. On **v4.1.1 — tested on real air:** every screen photographed and its log read; false twin, false site-change and false flood alarms fixed. On **v4.1.0 — easier to live with:** quick settings, a screen saver, the drawer as a list, labelled actions and a guided follow check, on top of **v4.0.0 — a face, five places, and claims it can back.** The keeper, the front row, What I found and its technical details; a false flood alarm and a radio the screen had starved, both fixed and measured on the device. See [CHANGELOG.md](CHANGELOG.md).

| Layer | State | Detail |
|---|---|---|
| **Detection & evidence engines** | ✅ complete, **4,180,104 host checks, 0 failures** | 30 engines, every one pure C11 with no ESP-IDF, no float and no allocation, so the whole analysis surface runs and is tested on a laptop |
| **Hostile-input fuzzing** | ✅ **515,084,483 parser post-conditions**, **50,704,513 verdict invariants** | two seeded harnesses under ASan + UBSan, in CI on every push; the second drives the scoring engines with time deliberately out of order |
| **Round-screen geometry & HUD** | ✅ complete & tested | layout maths host-tested; all 21 lenses photographed off the real panel each release, checked for anything outside the glass |
| **Transmit fence** | ✅ enforced & audited | 4 mechanisms, verified against the linked ELF on every build — receive-only is enforced at link time, not promised in a comment |
| **Firmware build** | ✅ green on ESP-IDF v5.5 + v6.0 | a **flashable binary is attached to each [release](https://github.com/at0m-b0mb/Pharos-ESP32S3/releases)** |
| **Board bring-up** | ✅ running on hardware | CO5300 AMOLED + CST9217 touch, IMU and PMU telemetry live; 9-minute soak with **zero heap drift and zero fence trips** |
| **Watchtower rotation** | ✅ verified on hardware | all 9 armed watches visited across 8 rotations, radio handed over on schedule |

> [!NOTE]
> **The honesty rules are the product.** Nothing here reaches certainty: a
> hopping receiver caps at 60 and a camped one at 96, every verdict names the
> evidence it used, and no string anywhere says a network is safe. Where the
> device cannot tell, it says so instead of guessing — and the test suite
> asserts that in both directions.

**21 lenses** · **30 engines** · a receive-only serial console · MIT.

## License

[MIT](LICENSE) © at0m-b0mb. Built for people who defend networks and the people learning to.

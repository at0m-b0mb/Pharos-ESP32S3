<p align="center">
  <img src="assets/branding/banner_alive.gif" alt="Pharos, the lighthouse that listens" width="100%">
</p>

<h1 align="center">Pharos</h1>

<p align="center">
  <b>A pocket instrument that listens to the air around you and tells you, in plain words, what is happening in it.</b><br>
  Wi-Fi attacks, impostor networks, trackers that travel with you, cameras and test hardware nearby.<br>
  It only ever receives. It cannot transmit, and it can prove it.
</p>

<p align="center">
  <a href="https://at0m-b0mb.github.io/Pharos-ESP32S3/"><img alt="install from your browser" src="https://img.shields.io/badge/install-from_your_browser-1FB6C9"></a>
  <a href="#receive-only-and-provably-so"><img alt="posture: receive-only" src="https://img.shields.io/badge/posture-receive--only-3DDC84"></a>
  <a href="https://github.com/at0m-b0mb/Pharos-ESP32S3/actions/workflows/ci.yml"><img alt="ci" src="https://github.com/at0m-b0mb/Pharos-ESP32S3/actions/workflows/ci.yml/badge.svg"></a>
  <a href="https://github.com/at0m-b0mb/Pharos-ESP32S3/releases/latest"><img alt="latest release" src="https://img.shields.io/github/v/release/at0m-b0mb/Pharos-ESP32S3?color=C9973F"></a>
  <img alt="license" src="https://img.shields.io/badge/license-MIT-blue">
</p>

---

<p align="center">
  <img src="assets/screens/tour.png" width="100%" alt="Five pages photographed off the device: home, Attacked?, Followed?, What I found, quick settings">
</p>

## What it is

Pharos is firmware for a round 1.75-inch AMOLED board with an ESP32-S3 inside. Switched on, it watches the 2.4&nbsp;GHz air and the Bluetooth around it and answers four questions:

| | |
|---|---|
| **Attacked?** | Is somebody knocking devices off the Wi-Fi, flooding the air with fake networks, baiting phones, or collecting handshakes to crack later? |
| **Followed?** | Is a tracker tag still with you after you have moved? |
| **Hack tools?** | Is test hardware announcing itself nearby, or spamming Bluetooth pairing pop-ups? |
| **This place** | How well are the networks here set up, what is in the room, and what has changed since last time? |

It answers on the glass, in one word and one sentence, with what to do about it. Everything it can warn about, in the exact words it uses, is in [docs/DETECTIONS.md](docs/DETECTIONS.md).

> [!IMPORTANT]
> **Authorisation first.** Even passive monitoring is regulated in some places, and acting on what you find is your responsibility. Use Pharos only where you are entitled to. Read [docs/SAFETY.md](docs/SAFETY.md) before you switch it on.

## Install

Open **[at0m-b0mb.github.io/Pharos-ESP32S3](https://at0m-b0mb.github.io/Pharos-ESP32S3/)** in Chrome or Edge, plug the board in over USB-C and click Install. The newest release is chosen for you and every earlier one is in the list. The page serves the same audited image as each release, can check it against the release's published checksum first, and writes it over Web Serial. Nothing is uploaded anywhere.

The board is the Waveshare ESP32-S3-Touch-AMOLED-1.75C; [docs/HARDWARE.md](docs/HARDWARE.md) has the details. To flash by hand or build from source, see [Building](#building).

## Meet the keeper

<p align="center">
  <img src="assets/branding/keeper_alive.webp" width="300" alt="The keeper's day: quiet, listening, tea, sweeping the beam, reading, radar, dancing, juggling, then worth a look, a real finding, act on this, all clear, not watching">
  &nbsp;&nbsp;
  <img src="assets/branding/pharos_tour.gif" width="300" alt="A tour of the device, photographed off the glass">
</p>

Pharos is a lighthouse, so it has a lighthouse to look after you. **The keeper** lives on the screen and tells you how things are before you read a word: it smiles when the air is quiet, points when something is worth a look, fidgets at a real finding, and throws its arms up with its lamp flaring red when something is being done to the air. When the room is quiet it gets on with its day, with headphones, a cup of tea, a book.

<p align="center">
  <img src="assets/branding/lantern_alive.webp" width="300" alt="The lantern keeper doing the same: listening, dancing, juggling, searching with a magnifying glass, worried, alarmed, asleep">
</p>

There is a second keeper, the original lantern, with the same moods. Tap **KEEPER** in the settings to swap them.

<p align="center">
  <img src="assets/branding/keeper_moods.png" width="88%" alt="The keeper's moods">
</p>

**The face can never say more than the words.** The keeper's mood is derived from the same verdict as the headline, and the test suite walks every combination: it is never calmer than the word under it. A smiling keeper over *act on this* cannot be drawn.

<p align="center">
  <img src="assets/branding/keeper_scenes.png" width="88%" alt="Idle scenes: listening, tea, reading, sweeping, radar, all clear">
</p>

The things it finds are modelled too. A finding's card shows the thing itself at the keeper's side: a security camera, a body camera, camera glasses, a drone, a tracker tag, a handheld test tool. Each is an original model built in Blender ([`tools/avatar/`](tools/avatar)); none is any company's logo or artwork.

## Using it

| Do this | And you get |
|---|---|
| **Look at it** | The keeper, one word (*all quiet*, *worth a look*, *take care*, *act on this*), what is happening and what to do about it |
| **Swipe, or tap an edge** | The places in a row: **The Room, Attacked?, Followed?, Hack tools?, This place, More**. Dots on the rim say where you are |
| **Tap an arc** | Four arcs stand round the rim, one for each question: **Attack, Follow, Tools, Place**. Every check that is switched on has a mark on its question's arc, in the colour of what it last heard, and the long mark is the one listening now. A check that could not hear is a pale stub, never green. Tap an arc, or its name, for that question's page |
| **Tap a row** | That detector's own page: what it is listening for and what it has heard |
| **Tap the keeper** | **What I found**: every finding by name, most serious first |
| **Tap a finding** | Its card (what it is, how long, how sure, what to do), and again for who and what |
| **Swipe down** | Quick settings: brightness, alert sound, screen saver, which keeper |
| **Swipe up or down, on a page with more than one** | The next page, or the one before |
| **Swipe right, from a page you opened** | Back to where you opened it |
| **Press and hold anywhere** | Home, from any page. A ring of dots fills while you hold; let go to call it off |

If something is being done to the air, or a tracker has stayed with you, the keeper comes to the front on its own and the speaker sounds. Only for findings the detector is sure of, and for Bluetooth spam: any other possible attack is shown as one, in orange, and waits on the front page instead of interrupting. A short tour runs the first time the device starts.

## Why you can believe it

Most small radio tools answer "is there an attack?" with a confident yes or no. Pharos will not, because the hardware does not allow that to be honest:

> The ESP32-S3 has **one receiver**. To cover 2.4 GHz it hops between channels, so it hears a fraction of any one channel at a time. Multiplying what it heard gives an *estimate*, not a *measurement*.

So every verdict carries a **confidence ceiling** set by how much of the channel was actually heard. The same deauthentication flood reads `FLOOD LIKELY` when the receiver sits on its channel and only `SUSPICIOUS` while it keeps hopping. Nothing ever reaches 100, and no band anywhere is named *safe*: absence of evidence, on a receiver that hears part of the air, is not evidence of absence.

The ceiling punishes only what hopping really weakens. An extrapolated rate is weakened. A **contradiction** is not: if a network requires protected management frames, an unprotected disconnect claiming to come from it is forged, and hearing it during a 200 ms visit makes it no less forged. Evidence like that raises its own ceiling and may alarm while hopping.

None of this is a disclaimer. It is arithmetic in the detection engines, and the engines are plain C that builds and runs on a laptop, where the [test suite](docs/TESTING.md) asserts it: a busy network can never score as an attack on volume alone, and every forgery test has a harmless look-alike it must refuse to fire on.

## Receive-only, and provably so

Receiving only is the product, so it is enforced four ways and CI checks all four:

1. **Capability tokens.** Every detector declares its powers at compile time. There is no transmit token to hold.
2. **Link-time fence.** Every Wi-Fi and Bluetooth transmit primitive in the SDK is redirected at link time to a trap. Call one and the firmware halts at the call site rather than emitting a frame.
3. **Build-time role.** The Bluetooth stack is compiled observer-only; the advertising and connection code is not in the image. Scans are passive, because an active scan answers each advertisement and that answer is a transmission.
4. **Source and image audit.** [`tools/check_tx_fence.sh`](tools/check_tx_fence.sh) checks the source, the configuration and the linked image on every commit.

```bash
./tools/check_tx_fence.sh        # FENCE INTACT - receive-only posture verified.
```

The **System** page shows the fence's status on the device: how the image was built, and a live count of trapped transmit attempts, which must be zero.

## The detectors

The detectors live under [`lenses/`](lenses), one to a folder. They take turns on the one radio, and those that can also listen in the background whichever one holds it.

| Detector | Question | What it does |
|---|---|---|
| **Watch** | Attacked? | Deauthentication and disassociation floods, judged on four kinds of evidence: rate, targeting, forgery, and whether the clients came back |
| **Twin** | Attacked? | A rogue access point wearing a name that belongs to someone else. Roaming between real access points scores zero |
| **Karma** | Attacked? | An access point that answers to any name a passing phone asks for |
| **Mirage** | Attacked? | A flood of fake network names. A dense city reads as busy, not hostile |
| **Harvest** | Attacked? | Somebody collecting handshakes to crack offline, the attack where nothing breaks and nobody complains |
| **Squall** | Attacked? | "The Wi-Fi is down": broken, busy, or jammed? Told apart by energy against decodable traffic |
| **Vigil** | Followed? | A tracker tag that is still with you after you have moved. Never claims intent |
| **Rival** | Hack tools? | Test hardware that announces itself nearby, and Bluetooth pairing-popup spam |
| **Whisper** | Followed? | Inaudible 18 to 21 kHz tracking tones, on the microphone. Keeps no audio |
| **Census** | This place | Grades every nearby network A+ to F on how it is set up |
| **Roster** | This place | Every device in the room by maker and kind, with the worst thing each exposes |
| **Sentinel** | This place | What changed since you last swept this site |
| **Ward** | Attacked? | Guards one network you choose |
| **Probe** | This place | What the phones in a room broadcast about their owners |
| **Spectrum** | This place | Channel load across 2.4 GHz |
| **Report** | This place | What this place is like, in plain sentences, then the running counts for the session |
| **Locate** | More | Walk toward a flagged transmitter: warmer, colder, here |
| **Aegis** | This place, from Report | The one page that remembers: every finding with the time it happened, and whether they form a sequence |
| **Footprint** | More | Training: how detectable an attack is from the defender's side, played through the real detectors |
| **Ring** | More, from System | Which detectors take a turn, and the lap time that results |
| **System** | More | Battery, region, settings and the transmit fence's status |

A drill (`drill N` on the console, or Footprint's button) does not simulate a detector. It feeds a recorded attack to the real one with nothing transmitted, so what you learn on it is what you would see in the field. [docs/REDBLUE.md](docs/REDBLUE.md) says how the device serves defenders, testers and learners.

## Building

**Prebuilt images** are attached to each [release](https://github.com/at0m-b0mb/Pharos-ESP32S3/releases), built and audited in CI:

```bash
esptool.py --chip esp32s3 erase_flash        # once, if the board ran v4.3.0 or older
esptool.py --chip esp32s3 write_flash 0x0 pharos-<version>-esp32s3.bin
```

**From source**, with [ESP-IDF](https://docs.espressif.com/projects/esp-idf/) 5.5 or newer:

```bash
make -C test/host                # the engines and the layout, on your laptop, no board needed
idf.py set-target esp32s3
idf.py build flash monitor
```

The pin map, the panel and touch drivers and LVGL come from managed components pinned in [`main/idf_component.yml`](main/idf_component.yml).

## How it is put together

Two cores, split by role. The receive callback has a hard real-time budget and does the minimum; every frame it summarises is handed to the detectors on the other core, and the engines that reason are pure C working on copied data, which is why all of it is testable on a laptop.

```mermaid
flowchart LR
  subgraph C0["core 0 · radio"]
    direction TB
    RX["Wi-Fi monitor · Bluetooth observer"]
    FENCE{{"transmit fence<br/>cannot transmit"}}
    CAP["capability gate"]
    RX --> CAP
    FENCE -. guards .- RX
  end

  RING["lock-free ring<br/>what was missed lowers the ceiling"]

  subgraph C1["core 1 · judgement, pure C"]
    direction TB
    ENG["detection engines"]
  end

  UI["the glass<br/>keeper · places · What I found"]
  AUDIT(["CI<br/>fence · detectors · sources · tests · fuzzing"])

  CAP -->|"frame summaries"| RING --> ENG
  ENG -->|"verdicts"| UI
  AUDIT -. verifies .-> FENCE
  AUDIT -. verifies .-> ENG
```

| Folder | What is in it |
|---|---|
| [`components/pharos_engine/`](components/pharos_engine) | The judgement: every detection engine, in C11 with no SDK, no allocation and no floating point in a scored path |
| [`components/pharos_radio/`](components/pharos_radio) | The only code that touches the radio, and the transmit fence around it |
| [`components/pharos_ui/`](components/pharos_ui) | Everything on the glass: the pages, the design system, the typeface and the keeper |
| [`components/pharos_core/`](components/pharos_core), `pharos_bsp/`, `pharos_audio/`, `pharos_sense/` | The detector registry and event bus, the board, the speaker and the sensors |
| [`lenses/`](lenses) | One detector per folder, self-registering |
| [`main/`](main) | Start-up and the serial console |
| [`tools/`](tools) | The audits CI runs, the font, picture and website builders, and the screen photographer |
| [`test/`](test) | The host suite and the fuzzers |

## Documentation

| | |
|--|--|
| [docs/DETECTIONS.md](docs/DETECTIONS.md) | Everything the device can warn about, in its own words, and what it cannot see |
| [docs/SAFETY.md](docs/SAFETY.md) | Legal and ethical use. Read before switching on |
| [docs/DESIGN.md](docs/DESIGN.md) | Architecture, the honesty model, and how to add a detector |
| [docs/TESTING.md](docs/TESTING.md) | The test suite, the fuzzers, drills, and photographing the glass |
| [docs/POLICY.md](docs/POLICY.md) | The guardrails, and why each one exists |
| [docs/REDBLUE.md](docs/REDBLUE.md) | How Pharos serves defenders, testers and learners, lawfully |
| [docs/HARDWARE.md](docs/HARDWARE.md) | The board and the pin map |
| [docs/ROADMAP.md](docs/ROADMAP.md) | What is on the device and what comes next |
| [CHANGELOG.md](CHANGELOG.md) | Every release |
| [CONTRIBUTING.md](CONTRIBUTING.md) | The four rules that are the product, not style |

## License

[MIT](LICENSE) © at0m-b0mb. The open-source work Pharos is built on is credited in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

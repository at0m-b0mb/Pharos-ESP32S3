# Roadmap

Where Pharos is, what is built but not connected, and what comes next.

This page is written from the source, not from the plan. [CHANGELOG.md](../CHANGELOG.md) is the record of what each release did, and [DETECTIONS.md](DETECTIONS.md) is the full list of what the device can warn about today.

## Legend

- **On the device.** It runs on the board and has been exercised there.
- **Built, not connected.** The code exists and is tested on a laptop, and nothing on the device calls it. Treat it as absent until it moves up a section.
- **Not started.**

## On the device

| Area | What there is |
|---|---|
| Transmit fence | Four mechanisms. The source is audited on every commit and the linked image is audited in CI (`tools/check_tx_fence.sh build/pharos.elf`). |
| Radio | 2.4 GHz promiscuous receive. The receive callback reads the header and the elements a detector needs (name, security, WPS, channel, the sign-in handshake's message number) into one fixed-size event. A passive Bluetooth Low Energy observer runs in the background for 10 ms in every 100. Both are measured on the board; the figures are in `pharos_radio.h`. |
| The watchtower | Sixteen detectors take five-second turns on the one receiver. Nine are armed at first boot. The choice and each detector's cadence are saved. |
| Always-on listening | Every frame is handed to each armed detector that asked for that kind of frame, whichever one holds the radio, and those detectors are judged four times a second. A detector that overhears something may ask for the radio out of turn, on a budget. |
| Detectors | Watch, Twin, Mirage, Karma, Harvest, Rival, Roster, Census, Vigil, Ward, Probe, Squall, Whisper, Sentinel, Spectrum and Footprint on the ring; Locate, Aegis, Survey, System and Ring as pages. |
| The front page | The keeper, **What I found**, three levels of warning, one rule for what may interrupt, and an attack that is named, held and declared over. |
| Naming things | A camera and surveillance catalogue checked row by row against the IEEE registry (`tools/check_catalogue.py`), attack hardware that announces itself, deauthentication tool signatures, tracker tags, and beacon clock skew. |
| Drills | Eleven scripted attacks the device plays to its own detectors (`drill N` on the console). Footprint's button reaches the first six. Nothing is transmitted. |
| The round screen | LVGL 9 on the 466 px AMOLED: touch (tap zones, four swipes, hold for home), a splash, page changes drawn in the dark, a screen saver, themes, rotation. |
| The board | Battery level and charging from the AXP2101, stillness and steps from the QMI8658, chimes on the speaker, 18-21 kHz band levels from the microphone. |
| Serial console | A receive-only REPL over USB: status, lens control, `drill`, `air`, `devices`, `screen dump` and the rest. |
| Tests | The host suite (`make -C test/host` prints the count), two seeded fuzz harnesses under ASan and UBSan, and a CI firmware build on two ESP-IDF versions. |

Since v4.4.0 and not yet released: Bluetooth heard all the time instead of only on a Bluetooth detector's turn; Harvest and Rival listening under every other watch; a custom splash and the dissolve into the first page; a home page drawn in well under half the time it took; and 5 MB of PSRAM returned to the heap by leaving read-only data in flash.

## Built, not connected

Each of these has code and tests. None of them does anything on the device today.

| What | Where | State |
|---|---|---|
| Session reports | `pharos_report.c`, and a `*_report()` function in eleven lenses | Nothing calls them. The console `report` command answers "not wired on this build". |
| Tamper-evident record chain | `pharos_chain.c` | Tested. Nothing commits a record. |
| The `evidence` partition | `partitions.csv` | Reserved (8.9 MB). Never mounted, never written. |
| Runtime estimate | `pharos_power.c`, each lens's `budget_ma` | The planner has no caller and the budgets are read by nothing. Battery level and charging state on the glass are live readings; there is no "hours left". |
| Evidence gauge with denied arcs | `pd_gauge_layout` in `pharos_dial.c` | Tested as geometry, never drawn. The same information is shown as text: see [DESIGN.md](DESIGN.md) §5. |
| Dial hit-testing, zones, burn-in walk | `pd_dial_hit`, `pr_zone_of`, `pr_burnin_offset` | Tested, unused. The screen saver (dim at one minute, dark at five) is what protects the panel. |
| A site baseline for Twin | `pharos_lens_twin_adopt_profile` | Never called, so Twin's ceiling of 95 "with a baseline" cannot be reached. Sentinel's baseline does work, in memory. |
| Drill narration | `pr_range_beats` | The beats exist; the device shows one line per scenario in the console listing and nothing on the glass. |
| The Spectrum waterfall | `lens_spectrum.c` | The history is recorded. The page shows channel load as rows. |
| Orientation | `pharos_bsp_orientation` | A stub. Stillness and steps work; wrist-raise does not exist. |
| Capability tokens beyond the radio | `pharos_caps.h` | Receive, channel control and Bluetooth scan are refused to a lens that did not declare them. The microphone, motion, speaker, storage and battery tokens are declared and checked nowhere, and there is no card that shows them. |
| Drones | the `DRONE` card and tally | A Remote ID decoder is being written and is not in the firmware. Nothing can raise a drone finding. |

One known thin spot that is connected: Probe's device fingerprint is built from the frame header (flags and rate), not from the order of the frame's elements, so it corroborates a link between two addresses and cannot make one alone.

## Next

In this order.

1. **Release v4.5.0** with what the section above lists as unreleased.
2. **Wi-Fi checks that need one frame.** A receiver passing through a channel hears a few frames and moves on. Signatures that can be read from a single frame suit that; rates and patterns do not.
3. **More things it can name**, including aircraft broadcasting Remote ID.
4. **Kept lists and an event log.** This is where the report writer, the record chain and the `evidence` partition get connected. It has to honour [POLICY.md](POLICY.md) §6: a deliberate act by the owner, addresses redacted when written, never a tracking database.
5. **Photographs of the interface** for the README, taken off the panel.

## Later, undecided

- A runtime estimate from the measured current, once the baseline draw is measured and not assumed.
- A choice of redaction level on the device.
- An element-order fingerprint for Probe.
- Replaying the owner's own captures through the engines.
- An export format for review on a desktop.

## Non-goals, permanently

Not "later". Never. See [REDBLUE.md](REDBLUE.md) and [POLICY.md](POLICY.md).

- Any transmit, injection, soft-AP or deauthentication capability.
- Capturing handshakes or PMKIDs for cracking. Harvest detects other people doing this; it reads one message number and one flag from each sign-in frame and keeps none of the material.
- Credential or captive-portal harvesting.
- Storage built to follow a device across sessions.
- Features for evading detection.

And one that is silicon, not policy: the ESP32-S3 hears 2.4 GHz only. 5 GHz and 6 GHz are out of reach for this board.

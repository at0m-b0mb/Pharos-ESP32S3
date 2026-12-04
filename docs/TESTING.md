# Testing Pharos

Everything the device claims is checked somewhere a person can run it. This
page says where, and how to run each part.

| What | Where it runs | Command |
|---|---|---|
| Detection engines and layout maths | A laptop, no board | `make -C test/host` |
| Parsers, against hostile input | A laptop, under ASan and UBSan | `make -C test/fuzz` |
| Verdicts, against hostile sequences | A laptop | `make -C test/fuzz` |
| The transmit fence | The source and the linked image | `tools/check_tx_fence.sh build/pharos.elf` |
| Every detector is in the image | The linked image | `tools/check_lenses.sh` |
| What the panel actually drew | The board | `python3 tools/screen/sweep.py --detail --port <port>` |
| Each detector against its attack | The board, with nothing transmitted | `drill <n>` on the console |

CI runs the first five on every push.

## The host suite

The engines that judge are pure C11: no ESP-IDF, no allocation, no floating
point in a scored path. So the whole of the device's judgement builds and
runs on a laptop.

```bash
make -C test/host
```

Among much else it asserts that volume and targeting shape together can never
reach the alarm band (a busy network is not an attack), that every forgery
test has a benign twin it must refuse to fire on, that no band, grade or
state anywhere is named *safe*, *clear* or *secure*, and that every string
the interface can show fits where it is drawn.

## Fuzzing the parsers

Every 802.11 frame and Bluetooth advertisement the firmware reads is a buffer
somebody else chose.

```bash
make -C test/fuzz                          # about 200k inputs and 50k streams
make -C test/fuzz long                     # a million
make -C test/fuzz replay SEED=12345        # one input, to reproduce a failure
make -C test/fuzz replay-state SEED=12345  # one verdict stream, likewise
```

It builds with ASan and UBSan on, and each input is handed to the targets in
a heap block of exactly its own length, so a walker that steps one byte past
its limit is caught rather than landing in a larger buffer. Beyond crashes it
asserts what the sanitizers cannot see: that a walker terminates, that an
output never exceeds the buffer it was given, that cleaning already-clean
text changes nothing, and that a parser's answer about a truncated frame is
never richer than its answer about the whole one.

The sequence is seeded rather than coverage-guided. The same seed gives the
same bytes on every machine, so a failure is replayable with one number.

## Fuzzing the verdicts

Surviving hostile bytes is the smaller half of the promise. What the device
claims is about what it *says*: that a number on the glass never exceeds the
ceiling its evidence earned, that it never reaches certainty, and that a
headline is never richer than what was observed. Those live in sequences of
observations over time, which a buffer fuzzer cannot reach.

The second harness drives the scoring engines with random event streams and
checks the invariants after every step, with time deliberately misbehaving:
timestamps arrive out of order, repeat, and jump by an hour. It reports which
guarded states it reached and fails if one was never exercised, because an
invariant behind a condition that never held has proved nothing.

## Photographing the glass

The host suite proves the layout maths. Only the panel can say what was
actually drawn, in the real font, from real radio data. The device renders
its own widget tree and streams it back over the console:

```bash
python3 tools/screen/grab.py shot.png --port <port>           # one page
python3 tools/screen/grab.py shot.png --port <port> --lens wifi.watch
python3 tools/screen/sweep.py --port <port>                   # every detector, and a contact sheet
python3 tools/screen/sweep.py --port <port> --detail          # ...and each one's second page and rows
```

The sweep checks every capture against the safe radius of the round panel and
fails if a lit pixel escapes the glass. Each payload line is marked and the
stream is checksummed; the host refuses to write a picture it cannot verify.

Needs `pyserial` and `pillow`, from a shell where ESP-IDF's `export.sh` has
not been sourced. Always pass `--port`: every ESP32-S3 on a bench looks the
same over USB.

## Drills

The device can play a recorded attack to its own detectors, with nothing
transmitted. Everything a drill raises is marked as a drill on the glass.

```
drill            list the scenarios
drill 2          play one (a deauthentication flood)
drill stop
```

A drill does not simulate a detector. It feeds frames to the real one, so the
alert, the sound, the card and the all-clear are the ones the field would
produce. Give each drill its quiet tail before starting the next.

## The simulator

`tools/render` links the real geometry and engines, plays a scenario and
checks every primitive it would draw against the safe radius.

```bash
make -C tools/render check     # the bounds check CI runs
make -C tools/render           # pictures, into build/render
```

## Regenerated assets

Three sets of files under `components/pharos_ui/` are generated and never
edited by hand. Each has a script that rebuilds it:

| Files | Script |
|---|---|
| `font/pharos_font_*.c` | `python3 tools/fonts/build_fonts.py` |
| `img/pharos_keeper_img_*.c`, `img/pharos_prop_img.c` | `make -C tools/avatar` (needs Blender) |
| `img/pharos_aura_img.c` | `python3 tools/aura/gen_aura.py` |

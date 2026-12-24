# Testing Pharos

Everything the device claims is checked somewhere a person can run it. This
page says where, and how to run each part.

| What | Where it runs | Command |
|---|---|---|
| Detection engines and layout maths | A laptop, no board | `make -C test/host` |
| Parsers, against hostile input | A laptop, under ASan and UBSan | `make -C test/fuzz` |
| Verdicts, against hostile sequences | A laptop | `make -C test/fuzz` |
| Every other engine that listens | A laptop | `make -C test/fuzz` |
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
make -C test/fuzz                          # 200k inputs, 50k streams, 20k streams
make -C test/fuzz long                     # a million, 250k and 250k
make -C test/fuzz replay SEED=12345        # one input, to reproduce a failure
make -C test/fuzz replay-state SEED=12345  # one verdict stream, likewise
make -C test/fuzz replay-listen SEED=12345 # one stream to the listeners, likewise
```

It builds with ASan and UBSan on, and each input is handed to the targets in
a heap block of exactly its own length, so a walker that steps one byte past
its limit is caught rather than landing in a larger buffer. Beyond crashes it
asserts what the sanitizers cannot see: that a walker terminates, that an
output never exceeds the buffer it was given, that cleaning already-clean
text changes nothing, and that a parser's answer about a truncated frame is
never richer than its answer about the whole one.

The frame reader, `pfr_read()`, is what the radio's callback hands every
frame to, so it is driven hardest: with frames built to be right far enough
in to reach every branch (a real header, the elements this firmware reads,
lengths that lie, a check sequence that is sometimes missing), cut short at
random places, and - for as long as `test/host/frame_as_it_was.inc` is kept -
side by side with the reading as the callback did it before it moved, which
must give the same event byte for byte. The run prints how often each branch
was reached and fails if one never was.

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

It also drives the decisions that used to sit in a lens, where no test could
build them. Vigil's are in `pharos_vigil_page.c` and are handed every band,
with and without movement, on the same misbehaving clock: a countdown may
never take the face from a live FOLLOWING, a walk's answer is never quieter
than the room, a person who has not moved is never told a tag is following
them, a short walk does not unsee a follower, and "you moved lately" is never
measured over more than half an hour.

## Fuzzing everything else that listens

Those two harnesses cover nine of the engines. The third,
`test/fuzz/fuzz_listen.c`, covers the rest of what is handed something this
device did not choose:

| Fed by | Engines |
|---|---|
| Frames a stranger transmits | Watch, Ward's checks, Tamper, Karma, Probe, Skew, Locate, the attribution, Rival, Sentinel, the red-team mirror |
| The air itself | Squall, the channel ledger, the pulse |
| The board's own senses | the microphone, the motion sensor |
| What was kept | the survey, the sightings book, the ring's saved choice |
| Names and addresses going out | the report writer |
| The cable | the console |

Every frame is one the radio could hand over, so a failure is a fault and
not an argument about the contract; the contents and the order are hostile.
Half the streams keep honest time and half do not, because an engine that
needs twenty seconds of one transmitter's beacons never reaches a verdict
under a clock that jumps, and a verdict that was never reached had nothing
checked. After every step it asks what the earlier harness asks - no score
above its ceiling, none at 100, the same answer twice - and what belongs to
each engine: a name is a string inside its field, a count is no larger than
its table, a lead names exactly one radio heard at least three times and
never the address that was forged, saved bytes that are refused change
nothing, a ring is never left watching nothing, and a report that is called
whole parses as JSON with exactly as many values as were asked for, whatever
the network was called.

It prints how often each engine spoke and fails a run in which one never
did. The harness was itself checked by planting faults in the engines and
confirming a run reports each.

What no harness drives: the drill generator, the battery arithmetic,
SHA-256 and the custody chain. Nothing a stranger chooses reaches them.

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
| `img/pharos_rim_img.c` | `python3 tools/rim/gen_rim.py` (`--check` fails if the file is stale) |

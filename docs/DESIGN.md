# Pharos: architecture and the honesty model

This is the how and, more importantly, the why. The mechanics are in the code; this document is for the decisions a reader cannot recover from a diff. What each detector says and how much evidence it needs is in [DETECTIONS.md](DETECTIONS.md). What is built but not yet connected is in [ROADMAP.md](ROADMAP.md).

## 1. The shape of the thing

```
              core 0                                   core 1
 ┌──────────────────────────────────┐    ┌──────────────────────────────────┐
 │ Wi-Fi receive callback           │    │ analytics task                   │
 │   read the header and the few    │    │   drain every ring               │
 │   elements a detector needs      │───▶│   hand each event to             │
 │   into one fixed-size event      │    │     the lens holding the radio   │
 │   (no malloc, no mutex, no UI)   │    │     every armed lens that asked  │
 │ hop task: what each visit heard  │───▶│       for that kind of frame     │
 │ Bluetooth host: passive scan     │───▶│   judge the listeners, 4 x / s   │
 │                                  │    └──────────────────────────────────┘
 │ UI task                          │
 │   tick the lens holding the      │         the transmit fence sits
 │     radio, about 20 times a s    │         around both radios
 │   the watchtower: whose turn     │
 │   findings, pages, the screen    │
 └──────────────────────────────────┘
   one Wi-Fi receiver, 2.4 GHz · a passive Bluetooth observer · a microphone
```

Two rules hold the picture together.

**The receive callback has the only hard time budget.** It runs in the Wi-Fi driver's context, so it copies what a detector could need out of the frame (addresses, type, signal, and from the body: the network name, the security it asks for, WPS, the channel it claims, the sign-in handshake's message number) into one fixed-size event, pushes it to a ring and returns. It never allocates, never takes a lock and never touches the screen. The frame itself is not kept. There is no capture buffer anywhere in the firmware.

**The callback does not read the frame itself.** It hands the bytes to one function, `pfr_read()` in `components/pharos_engine/pharos_frame.c`, and keeps what is the radio's own: what the driver said about the frame (level, channel, whether it arrived broken), the counters, and the ring. The reading is the first code to touch bytes a stranger chose, and it used to be four hundred lines inside the callback, in a file that only builds for the board. It now builds on the laptop like every other engine, with a test for each thing the air has taught it and a place in the fuzzer.

**An engine has one writer.** Every `on_event`, whether the lens holds the radio or is only overhearing, runs on the analytics task. So does the background judging of the listeners. The UI task ticks the one lens that holds the radio and reads everyone else's verdict through a snapshot taken under the lens's own lock.

The other tasks are small: a motion sampler, the speaker, the microphone reader while Whisper has its turn, and LVGL's own drawing task.

## 2. One radio, many detectors

There is one Wi-Fi receiver and seventeen detectors that want it. Three mechanisms share it out.

**Turns.** The watchtower (`pharos_tower.c`, driven from `ui/ui_tower.inc`) gives each armed detector a five-second turn. Some take one every lap and some every second, third or fourth lap. While a detector holds the radio it chooses the channels.

**Overhearing.** A turn used to be the only time a detector heard anything, which left each one deaf for most of every lap. Now a lens sets `wants` to the kinds of frame it cares about, and `pharos_fan_deliver` (`pharos_fan.c`) hands every event to the lens holding the radio and then to every armed lens that asked for that kind. A listening lens is armed once and keeps its engine across turns. Four times a second the analytics task calls its `on_judge`, so its verdict stays current while another lens is on the glass.

**Asking for the radio.** What is overheard on a channel the radio was only passing through is thin. Evidence made of something that did not happen (a join that was never used, a request never answered) is worth nothing unless the receiver stayed to hear the silence. So a detector with a lead may be handed the radio out of turn, and one at alarm may hold it for up to four turns. Requests are limited to one every 15 seconds and three a minute, so a noisy room cannot starve the rotation. A hand-over is an interruption: the ring remembers whose turn it broke into and goes back there, so a trickle of triggers cannot keep restarting the rota from one place. A lens that asks to keep the radio may do so for twelve slices (a minute at the default), and after the cap cuts it the ring is owed three slices during which that lens cannot take the radio out of turn; any other lens still can.

Bluetooth has its own radio time. A passive observer listens for 10 ms in every 87 in the background, which measurement on the board showed still leaves the Wi-Fi side hearing nine beacons in ten. A Bluetooth detector's own turn scans at full rate.

## 3. The ingest rings

Events cross from core 0 to core 1 through single-producer, single-consumer lock-free rings (`pharos_bus.c`). The producer cannot block or take a mutex. The memory-ordering argument (two release/acquire fences are enough) is written out at the top of that file.

**One producer per ring is not a style rule.** `push()` reads the head, writes the slot and advances the head with no atomic step. Three lenses once handed the same ring to the Wi-Fi callback and to the Bluetooth host, two producers on one ring. Because the event payload is a union, the result could be an event whose type said Bluetooth and whose length byte came from an 802.11 frame an attacker chose. So a lens that hears both radios owns two rings (`ingest` and `ingest_aux`), the radio owns one for the hop task's dwell reports and one for the background Bluetooth observer, and the drill has its own. The analytics task drains all of them in one pass under one budget.

**Overflow is drop-newest and count.** The count is not a debug statistic. It is evidence: the moment a detector matters most (a flood) is exactly when a ring overflows, so the share of events that got through feeds the confidence ceiling. A detector that quietly under-reported during a flood would be worse than useless. This one widens its uncertainty.

## 4. Why the engines are pure C

Everything in `components/pharos_engine/` is C11 with no ESP-IDF, no FreeRTOS, no allocation and no floating point: the detectors (`pharos_watch`, `pharos_twin`, `pharos_karma`, `pharos_harvest` and the rest), the things they share (`pharos_dot11`, `pharos_frame`, `pharos_catalogue`, `pharos_skew`, `pharos_attrib`), the findings book (`pharos_sight`), the watchtower's scheduler (`pharos_tower`), the drill generator (`pharos_range`) and the console's command parser.

That constraint buys three things:

1. **Testability.** The whole suite runs on a laptop with a plain `cc` (`make -C test/host` prints the count). A scoring bug is caught there, not with a logic analyser.
2. **Determinism.** No floats in the score means the same input gives the same byte on every target.
3. **Auditability.** The judgement is separable from the plumbing. You can read exactly how a verdict is formed without wading through driver glue.

The rule for contributors follows: **if a lens contains an `if` that decides whether something is an attack, it is in the wrong file.** Lenses are plumbing; judgement lives in an engine, behind a test.

That rule covers more than the score. A lens also chooses how loud the ring is, which words go on the face, what colour a row is, and when to hold a verdict back, and those are judgements a person acts on. Where a lens had grown them, they move to a `_page` file beside the engine: `pharos_vigil_page.c` holds Vigil's stillness gate, its "you moved lately" baseline, the place window, the guided walk and every word of its page, as functions of plain values that fill the same `pharos_lens_display` and `pharos_lens_row` the lens used to fill by hand. The lens keeps the lock, the clock, the sensors and the radio.

Two honest exceptions, so nobody is surprised by them:

- The screen geometry (`pharos_round.c`, `pharos_dial.c`) lives in `components/pharos_ui` and uses floats. It is host-tested too, and it scores nothing.
- One piece of judgement is in UI code: `tower_state_of` in `ui/ui_tower.inc` turns a lens's score into the ring's five states. A lens may state its own severity, and most do. The two that do not (Watch and Ward) are read off the score at 70, 45 and 20, while Watch's own top band starts at 75. DETECTIONS.md documents the consequence: an interrupt can arrive while Watch's page still reads `SUSPICIOUS`.

## 5. The honesty model

This is the heart of Pharos, and it is three separate ideas that are easy to conflate. The numbers below are Watch's; every detector has its own, listed in DETECTIONS.md.

**Duty correction** recovers a true rate from a thin sample. If you heard 71 deauths while listening to 7% of the channel, the real rate is about 1000 a second. The engine computes this.

**The confidence ceiling** caps how much that recovered estimate is allowed to claim. An extrapolation from 7% is not a measurement, so a hopping receiver's ceiling sits around 60, below the alarm band, however alarming the extrapolated rate. Camp on the channel and the ceiling rises toward 96. Never 100: one receiver cannot rule out a transmitter it never heard.

Doing only one of these is a bug in either direction. Correct the estimate, and cap the confidence. They are separate on purpose.

There is one deliberate way past the hopping ceiling. Some evidence does not depend on how long the receiver stayed: an unprotected disconnect on a network that requires protected management frames, or a sequence counter that runs backwards. A contradiction like that is as true heard once as heard for a minute, so it is allowed a ceiling of 88 even while hopping.

**Evidence families.** A verdict is built from independent families with their own point limits. Watch has four: rate, targeting shape, forgery, and aftermath (whether the clients came back). One family alone caps at 45 and two at 66. Rate and shape together, with nothing to corroborate them, cap at 74, one point under the alarm band. The alarm needs three families, and since two of the four are volume and shape, three necessarily includes forgery or aftermath: somebody is lying about who they are, or devices really were knocked off. A busy network is not an attack, and that is arithmetic, not a threshold someone tuned.

**Made visible.** The owner should be able to see what the observation quality cost them. Today that is text. A check's **WHO AND WHAT** page says "HOW SURE" as a band and "N of a possible M", and a detector's own rows show what each family earned and the score "earned / allowed". A drawn gauge that renders the points lost to the ceiling as denied arcs exists as tested geometry (`pd_gauge_layout`) and is not on the device.

**No word for safe.** No band, string or state anywhere means "safe". The best a detector can say is a word like QUIET, UNCHANGED or CONSISTENT, which describes the absence of a finding in the part of the air that was heard. One function in the test support header (`band_word_forbidden`) holds every engine's band names to the same list of words they may not use.

## 6. From a verdict to a warning

A detector's verdict is a number with a ceiling. What reaches a person goes through three more steps, each in one place.

1. **The ring.** Each armed detector reports one of five states. A reading ages after one missed lap and expires after three; a peak is latched until acknowledged, so a burst that fired while nobody was looking is still there.
2. **The findings book** (`pharos_sight.c`). Attacks, trackers, cameras, tools and leaks are filed as entries with a confidence. The front page and **What I found** are views of it.
3. **The interrupt rule.** Only an attack at high confidence, Bluetooth spam its detector has confirmed on its own scan, or a tracker judged to be following may bring its card to the front, wake the screen and sound the speaker. Everything else waits to be looked at. The rule is short and lives in `ui/ui_findings.inc`; DETECTIONS.md §1 states it in full.

A device that shouts all day is one nobody looks at when it matters. Most of the false-alarm work in this project has been about what is *not* allowed to interrupt.

## 7. The round screen

466 by 466, and actually a circle. The corners do not exist.

- **The chord-width guard.** A line of text `dy` pixels off centre may only be as wide as the circle is there. `pr_chord_halfwidth` and `pr_text_fits` answer that, and the style layer uses them to decide what fits on a line. `tools/check_lenses.sh` and the host tests hold every shipped name and purpose line to the width it is drawn at.
- **The home ring.** `pd_ring_layout` places a dot and a label for each armed detector and solves the label positions so none runs over the headline.
- **Bounding boxes for arcs.** LVGL's software renderer masks every row of the whole circle an arc belongs to, so three pixels of battery rim cost more than a page of text. `pr_sector_box` gives the smallest box that holds a sector, the arc becomes a child of an object that size, and the renderer clips the rest away.
- **Page changes happen in the dark.** A full page takes longer to draw than one refresh, and a half-drawn page on an AMOLED looks like a fault. So the light goes out on the frame that carries the change, the new page is drawn with the panel dark, and it fades up over 120 ms, fastest at the start (`pharos_bsp_dip`). Nothing is held back: a touch wakes the interface at once and is painted in the same pass, where it used to wait for the next tick and the next repaint. v4.6.0 dimmed the old page out over 90 ms first and squared both fades; on the glass that was a blink, and it was taken out again. The splash, which is in no hurry, does dim away before the first page is drawn.
- **Motion is brightness and small rectangles.** Fading or scaling anything large means redrawing it for every step, and a full page is over 100 ms of drawing. What moves is therefore cheap: the panel's own brightness (the page fades, and a single "breath" when the home verdict changes in place), and the keeper, which is one small picture that is swapped, hopped or shivered but never scaled.
- **The keeper is a flip-book.** Each pose is a still rendered in Blender (`tools/avatar/`), 145 for the lighthouse and 141 for the lantern (138 and 134 of them moods, the rest its pictures for the detector families), plus ten larger ones each for the splash. Runs of in-between frames (`pharos_halo.c`) play the wave, the sip of tea, the beam sweeping round, a crouch before a cheer, a flinch before an alarm, a magnifying glass while something is worth a look. The sequencing is plain C and host-tested: every frame of a run must say the same thing as the mood it belongs to. The frames are stored deflated and unpacked into PSRAM one at a time by the ROM's inflater (about 5 ms each), which is what makes room for them: the app is 6.2 MB where raw frames would not fit in 7.
- **The keeper has its own clock.** A page says which mood its keeper is in; which picture to show is decided every 20 ms on the display's task, and not by the page's repaint, which is slower than some pictures last. A picture that leans or crouches differently from the last is turned and stretched about its foot to where that one stood, then let go (`ph_sprite_pose()`), so a lean glides and costs no pictures. `diag` prints how evenly, on its `glide` line.
- **The hold's comets are drawn, not built.** They are one transparent pane painted by hand, and only the stretch of rim behind each head is repainted. As forty-two widgets they ran at twenty to thirty frames a second with stalls near 0.2 s. While they climb, the page under them stands still (`pharos_hud_holding()`, limited by the clock to one hold). On the board that is 41 steps in 600 ms, the longest 16 ms.
- **Code runs from PSRAM, read-only data stays in flash.** Copying the whole image into PSRAM left about 600 KB of heap, because the keeper's frames were most of the image. Leaving read-only data in flash returned 5 MB. The cost is the ordinary one: a flash write briefly pauses code that reads from flash. The reasoning is in `sdkconfig.defaults`.

Some geometry is tested and unused: the wedge dial's hit-testing, the three zones, and a burn-in walk. ROADMAP.md lists them. What protects the panel today is the screen saver: dim after one minute, dark after five.

## 8. Adding a lens

A lens is a folder under `lenses/` holding one `.c` file and a `CMakeLists.txt`. The registry (`pharos_lens.c`) is filled by constructors, so nothing else names it. `lenses/pharos_lens_spectrum/` is the shortest real one to copy from.

```c
#define MINE_RING 256
static pharos_bus_t s_bus;
EXT_RAM_BSS_ATTR static pharos_event_t s_slots[MINE_RING];
EXT_RAM_BSS_ATTR static my_engine_t s_eng;   /* never on the stack */

static bool my_mount(void) { return pharos_bus_init(&s_bus, s_slots, MINE_RING); }
static bool my_start(void)
{
    pharos_scan_plan_t plan = pharos_scan_plan_survey();
    plan.want_mgmt = true;
    return pharos_radio_rx_start(&plan, &s_bus);
}
static void my_stop(void) { pharos_radio_rx_stop(); }
static void my_event(const pharos_event_t *ev) { my_engine_observe(&s_eng, ev); }
static void my_tick(uint32_t dt_ms) { /* evaluate; snapshot under your lock */ }
static struct pharos_bus *my_ingest(void) { return &s_bus; }
static bool my_display(struct pharos_lens_display *out) { /* fill from the snapshot */ return true; }

static const pharos_lens_t k_mine = {
    .id = "wifi.mine", .name = "Mine",
    .purpose = "what it does, plainly",          /* 22 characters at most */
    .summary = "one line for the list",
    .glyph = "waves",
    .kind = PHAROS_LENS_OBSERVE,
    .caps = PHAROS_CAP_WIFI_RX | PHAROS_CAP_WIFI_CHAN,
    .on_mount = my_mount, .on_start = my_start, .on_stop = my_stop,
    .on_event = my_event, .on_tick = my_tick,
    .ingest = my_ingest, .display = my_display,
};
PHAROS_LENS_REGISTER(&k_mine);
```

Then:

1. In the lens's `CMakeLists.txt`, pass `WHOLE_ARCHIVE` to `idf_component_register`. Nothing references a self-registering object, so without it the linker discards the lens and the device boots with it simply absent. `tools/check_lenses.sh build/pharos.elf` looks inside the linked image for every lens id for exactly this reason.
2. Add the component to the `REQUIRES` list in `main/CMakeLists.txt`.
3. That is enough for it to appear in the list under **More** and to open with `lens wifi.mine` on the console.
4. To put it on the ring, add a row to `k_ring` in `ui/ui_tower.inc` and to one of the place families in `ui/ui_state.inc`, and give it page words and a picture in `k_checks` in `pharos_halo.c`. If its score is not a measure of threat, set `has_alert` in `display()` so the ring does not read a survey as an alarm.
5. To have it listen between turns, set `.wants`, provide `.on_arm` and `.on_judge`, and keep the engine across mounts.

Without `.display` the page has nothing to show and says so. A large engine on the stack overflows the main task; `tools/check_sources.sh` fails the build for it.

### What the capability declaration does

`.caps` is checked where it matters most: the radio layer refuses receive, channel control and Bluetooth scanning to a lens that did not declare them, and there is no transmit token to ask for. The other tokens (microphone, motion, speaker, storage, battery) are declarations only today. Nothing checks them, and they are printed on the serial boot banner and by `status`, not on the glass. Treat them as documentation until that changes.

## 9. Where the honesty is tested

- `test_watch_ceiling` and `test_range_flood`: the same flood reaches `FLOOD LIKELY` camped and no higher than `SUSPICIOUS` hopping.
- `test_watch_hard_evidence_survives_hopping` and `test_range_proven`: a provable forgery is the one thing allowed past the hopping ceiling.
- `test_watch_one_and_two_family_caps`, `test_watch_volume_alone_never_alarms`, `test_watch_no_corroboration_invariant`: the family arithmetic, asserted as a guarantee and not as a magic number.
- `test_watch_ceiling_is_never_exceeded`: no input pushes a score past its ceiling.
- The Twin tests in `test_engines.c`: several radios on one name score zero, because roaming is not an attack.
- `test_range_hs_grab` and `test_range_pmkid`: each drill, through the real engine, ends in the verdict its lesson claims.
- `test_report`: a hostile network name cannot forge fields in a report, truncation never overruns, and redaction happens at write.
- `test/fuzz`: three seeded harnesses. One feeds hostile frames to every parser. The second drives six scoring engines with random event streams, time deliberately out of order, and checks the invariants after every step. The third does the same for every other engine that is handed something the device did not choose: frames, the air, its own sensors, what it saved, the names it writes into a report, and lines typed at the cable.

If you change scoring, a failing test comes first. That is not process for its own sake. It is how the honesty model stays true across refactors.

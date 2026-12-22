# The UI runtime, by topic

`pharos_ui.c` used to be one 5,500-line file. It is still **one translation
unit** - it includes the files below in this order - so every helper stays
`static`, shares the same state, and the compiled image is the same. What
changed is that each file is one topic you can read on its own.

| file | what is in it |
|---|---|
| `ui_state.inc` | Every variable, type and constant the runtime shares, each with the note that says why it exists. Read this first. |
| `ui_proto.inc` | Every static function declared once, so the topic files can be read in any order. Generated from the signatures; add a line when you add a function. |
| `ui_screen.inc` | Sound and screen: the chimes, dimming, waking, the battery mark, theme changes. |
| `ui_lens.inc` | One lens at a time: starting and stopping a detector, and the pump that hands every radio event to the detectors that asked for it. |
| `ui_tower.inc` | The watchtower: the ring of checks that take turns on the one radio, what each last said, attack live/over, the ring's own settings. |
| `ui_findings.inc` | What I found: the sightings book, the hooks that write to it, and the alert that pushes a new attack or tracker to the front. |
| `ui_drill.inc` | The drill: the device plays a recorded attack through its own detectors, so alerts can be tested with no attack hardware. |
| `ui_page_home.inc` | The home page. |
| `ui_page_lists.inc` | The list pages: place sheets, the drawer, what I found, quick settings, while you were away, a detector's own rows. |
| `ui_page_card.inc` | The card pages: a finding explained, a check's own page, and WHO AND WHAT behind both. |
| `ui_guide.inc` | The first-run tour. |
| `ui_nav.inc` | Navigation: every tap, swipe, hold and button press, and where each one goes. One `nav_*()` handler per page; `nav_apply()` is only the order they are asked in. |

What stays in `pharos_ui.c`: the includes, `paint()` (which page to draw),
`build_dial()` and `pharos_ui_run()` (the main loop).

## Where does X go?

- A new page: its painter in the matching `ui_page_*.inc`, one line in
  `paint()`, its own `nav_*()` handler in `ui_nav.inc` and a line for it in
  `nav_apply()`.
- A new shared variable: `ui_state.inc`, with a sentence saying why.
- Anything that draws LVGL widgets: not here - that is `../hud/`
  (see its README).
  This layer decides *what* to say; the HUD decides how it looks.
- Words and pictures for a detector's page: the `k_checks` table in
  `../pharos_halo.c` (host-tested to fit the page).

## Checking a change here

```
make -C test/host                       # the host suite
idf.py build && tools/check_tx_fence.sh build/pharos.elf
tools/check_lenses.sh && tools/check_display.sh build/pharos.elf
python3 tools/screen/sweep.py --detail --port <the Pharos port> --out <dir>
```

The sweep photographs every detector's page, second page and rows on the
board; compare its contact sheet with the last one before merging.

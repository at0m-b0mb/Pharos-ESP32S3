# The face, by topic

`pharos_hud.c` used to be one 4,285-line file. It is still **one translation
unit** - it includes the files below in this order - so every helper stays
`static` and shares the same widgets. What changed is that each file is one
topic you can read on its own.

| file | what is in it |
|---|---|
| `hud_state.inc` | Every widget and what was last drawn on it, each with the note that says why it exists. Read this first. |
| `hud_proto.inc` | Every static function declared once, so the topic files can be read in any order. Add a line when you add a function. |
| `hud_widgets.inc` | The small tools: setters that write only on a change, the makers of a label, a box, a card and an arc, and fitting text to round glass. |
| `hud_chrome.inc` | On every page, owned by none: the aura, the page dots, the charge, the toast. |
| `hud_keeper.inc` | The keeper, moving: float, hop, pop, shiver, and the clock that turns a mood into frames. |
| `hud_home.inc` | Home: the four arcs with a tick for every armed check, the beam, the sentence in the middle. |
| `hud_lists.inc` | The list pages, and the quick settings, which are the same four cards as tiles. |
| `hud_card.inc` | The card: one finding, said properly. |
| `hud_browse.inc` | The drawer: one detector at a time. |
| `hud_touch.inc` | The finger: zones, taps, swipes, holds, the lit row, the comets of a hold. |
| `hud_guide.inc` | The first-run tour. |
| `hud_splash.inc` | The opening, and the colour bars. |

What stays in `pharos_hud.c`: the lessons at the top, `page_show()` (which
page is up; nothing else may decide it), `pharos_hud_create()` (calls each
page's own `*_build()`, in the order they stack) and `pharos_hud_rebuild()` (a theme change), and the empty versions the
build without a panel uses.

## Where does X go?

- Something drawn on one page: that page's file, its widgets in
  `hud_state.inc`, made in that file's `*_build()`.
- A new entry point: `../include/pharos_hud.h`, the real one here, and an empty
  one at the foot of `pharos_hud.c`. `tools/check_sources.sh` counts them.
- **What** to say, rather than how it looks: `../ui/`.
- Geometry and wording that can be tested without a screen: `../pharos_halo.c`
  or `../pharos_dial.c`, which the host suite covers.

A topic file is not in `CMakeLists.txt`; it is compiled by being included.

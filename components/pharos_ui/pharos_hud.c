/* Pharos - the on-device face. LUMEN.
 *
 * Written from scratch against pharos_style.h. The face this replaces was an
 * aircraft-instrument pastiche - a 24-tick bezel, hairline arcs, text down to
 * 12 px - and it had three problems that were structural rather than
 * cosmetic. They are worth writing down, because every one of them is easy to
 * reintroduce:
 *
 *   TYPE TOO SMALL. 266 ppi means 12 px is about 1.1 mm of cap height. Half
 *   the supporting text was set in it. Nothing here is under 14, and 14 is
 *   used for page counters and nothing else.
 *
 *   NO READING ORDER. Six strings and four pips at similar weight, so the eye
 *   had to hunt for the answer. Here it is always the same, on every screen:
 *
 *       COLOUR -> WORD -> NUMBER -> EVIDENCE -> ACTION
 *
 *   The aura carries the verdict before a single glyph is read. Then the word.
 *   The number is support, set SMALLER than the word it explains - which is
 *   the one thing the old face had exactly backwards, at 48 px against 26.
 *
 *   DECORATION IN THE INVALIDATION PATH. Twenty-four bezel ticks that meant
 *   nothing, redrawn under everything that did. The field log read
 *   painted=257 missed=20 - about 7% of frames dropped while the device drew
 *   furniture. There is no furniture here.
 *
 * ---------------------------------------------------------------------------
 * WHAT WAS KEPT, AND WHY IT IS NOT NEGOTIABLE
 *
 * Four hard-won lessons survive the rewrite unchanged. Each one shipped as a
 * bug once:
 *
 *   1. SCROLLABLE IS REMOVED FROM EVERYTHING. lv_obj_create() sets it, and
 *      content here is deliberately laid out past the screen's bounds. A
 *      smeared tap - which on round glass is most of them - scrolled the whole
 *      face away permanently. That was the "it breaks".
 *
 *   2. EVERY WRITE IS DIRTY-CHECKED. lv_label_set_text() marks a label dirty
 *      even when the string is identical. Ten repaints a second of unchanged
 *      text under an opaque disc is the flicker. In the steady state a repaint
 *      here invalidates nothing at all.
 *
 *   3. NOTHING WRAPS. A LONG_WRAP label's height changes with its text, so it
 *      re-lays-out, so the invalidated region moves. Callers truncate against
 *      the real chord instead - ps_capacity() gives them the number.
 *
 *   4. ONE CALL PER REPAINT PER PAGE. The old API was live() then ceiling()
 *      then advice(), and live() hid a label that advice() showed again, every
 *      frame, forever. A single entry point cannot disagree with itself.
 */
#include "pharos_hud.h"

#include <stdio.h>
#include <string.h>

#include "pharos_dial.h"
#include "pharos_halo.h"
#include "pharos_style.h"
#include "pharos_theme.h"

#ifdef ESP_PLATFORM

/* Before any ESP header. ESP-IDF does not force-include this, so a CONFIG_
 * test without it silently evaluates false and a whole branch disappears from
 * the build with no diagnostic - which is exactly how the panel was once never
 * touched while sdkconfig said it should be. tools/check_display.sh enforces
 * the ordering; this file has no CONFIG_ test today, and will be correct on
 * the day somebody adds one. */
#include "sdkconfig.h"

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "pharos_bsp.h"
#include "pharos_keeper.h"

static const char *TAG = "hud";

/* ---- chrome, from the theme ------------------------------------------ */

#define C_RIM    (pharos_theme()->rim)
#define C_TRACK  (pharos_theme()->track)
#define C_TRACK2 (pharos_theme()->track2)
#define C_TEXT   (pharos_theme()->text)
#define C_DIM    (pharos_theme()->dim)
#define C_DIMMER (pharos_theme()->dimmer)
#define C_GHOST  (pharos_theme()->ghost)
#define C_ACCENT (pharos_theme()->accent)

/* ---- the widget tree -------------------------------------------------- */

typedef enum {
    PAGE_SPLASH = 0,
    PAGE_HOME,
    PAGE_BROWSE,
    PAGE_GUIDE,
    PAGE_BARS,
    PAGE_CARD,   /* one thing, explained: the alert and the found-item page */
    PAGE_STORY,  /* WHAT I FOUND: every sighting as a card                  */
    PAGE_N,
} hud_page_t;

static lv_obj_t *s_page[PAGE_N];
static hud_page_t s_current = PAGE_SPLASH;
static bool s_built;

/* Shared chrome */
static lv_obj_t *s_tell;
/* THE CHARGE ARC, AND WHY THE READING IS NOT BESIDE IT.
 *
 * The arc lives outside the score ring so the two can never be confused for
 * one instrument. That leaves a band ELEVEN PIXELS deep between the score
 * ring's outer edge and the glass, which is the whole reason the percentage
 * used to look wrong there: the smallest face on this device is fourteen
 * pixels tall, so any reading written in that band overlapped the score ring
 * below it and its own arc above it. It was not badly positioned, it was
 * unpositionable.
 *
 * So the arc carries the level on the rim - that is what an arc is for - and
 * the number sits in the clear band INSIDE the ring, where there is room for
 * it to be read. */
#define BATT_R   446 /* outer, clear of the score ring at 412          */
#define BATT_W_  3   /* thin, so the reading fits inside it on the rim  */
static lv_obj_t *s_batt_track, *s_batt_fill, *s_batt_txt;
/* What the charge reading WANTS to do, decided by the battery mode, kept so a
 * page change can overrule it. See batt_place(). */
static bool s_batt_want;
static int s_batt_last = -2;
static pharos_batt_mode_t s_batt_mode = PHAROS_BATT_AUTO;   /* the permanent receive-only pip */
static lv_obj_t *s_toast;

/* The aura: one picture of a glow, in flash, whose COLOUR is the verdict.
 * See aura_build() for the seven discs it used to be and what they cost. */
extern const lv_image_dsc_t pharos_aura_img; /* img/pharos_aura_img.c */
static lv_obj_t *s_aura;
static uint32_t s_aura_rgb = 0xFFFFFFFFu;

/* The card's one button: its touch target (the pill itself is s_c_act). */
static lv_obj_t *s_zone_act;

/* ---- the glyph beside the keeper ----
 *
 * Up to PH_GLYPH_MAX strokes, each its OWN lv_line. One line carrying ten
 * segments would get a bounding box spanning the whole mark and, worse, the
 * whole screen if any coordinate were absolute - which is lesson 4 in this
 * file and cost 7% of the device's frames once already. Each stroke is
 * anchored at its own box with points relative to it.
 *
 * lv_line_set_points() keeps the ARRAY BY POINTER in LVGL 9. A points array
 * on the stack is read after the function returns, so these are static and
 * live as long as the widget does. */
/* The card's picture of what was found, drawn at the keeper's side. */
static lv_obj_t *s_c_glyph[PH_GLYPH_MAX];
static lv_point_precise_t s_c_glyph_pts[PH_GLYPH_MAX][2];

/* HOME */
static lv_obj_t *s_h_dot[PHAROS_HUD_HOME_MAX];
static lv_obj_t *s_h_name[PHAROS_HUD_HOME_MAX];
/* The keeper, and the mood it is currently showing (PH_MOOD_N = none yet).
 * Compared before every set_src: an image source change invalidates the
 * whole sprite, and at 20 Hz that is lesson 3 of this file all over again. */
static lv_obj_t *s_h_keeper;
static lv_obj_t *s_h_clock, *s_h_word, *s_h_sub, *s_h_active, *s_h_ring, *s_h_track;
static unsigned s_h_n;

/* THE LAMP. Six annular bands of falling tint, swept to the watch holding
 * the radio. An lv_arc with a large width IS an annular sector, so the beam
 * costs six arcs and no custom drawing - and because each is its own widget
 * with its own bounding box, moving the beam invalidates the beam. */
/* TEN BANDS, NOT SIX, AND MUCH FAINTER.
 *
 * Six bands running 150 down to 40 drew a solid brown trapezoid - the steps
 * between them were visible as hard edges and the whole thing read as a
 * rectangle somebody had left on the screen, not as light. Light has no
 * edges. Ten bands falling from 64 to nearly nothing is below the point the
 * eye resolves a band, and faint enough that it suggests the lamp rather
 * than competing with the headline it passes. */
/* THREE BANDS, AND THE REASON IS MEMORY, NOT TASTE.
 *
 * Ten bands made the prettiest beam and an lv_arc is an expensive object:
 * three style parts, each with its own property array. Ten of them, plus the
 * six-cell tally, took internal DMA-capable RAM from 40 KB to 14 KB - and at
 * 14 KB the Wi-Fi driver cannot initialise at all. The device sat there
 * drawing a beautiful picture of a room it had stopped listening to, which
 * is the worst failure this product can have, because it looks like success.
 *
 * Three bands with a steeper falloff read almost identically at arm's length
 * and cost a third of the memory. The screen is not allowed to outbid the
 * radio: nothing on this glass is worth more than the thing it is reporting
 * on. */
/* FOUR, AND THEY ARE NESTED BY ANGLE RATHER THAN BY RADIUS.
 *
 * The beam was three annular bands stacked outward, each dimmer than the
 * last, and it read as a flat brown wedge rather than as light. The reason
 * is that it was softening along the wrong axis: light does not band with
 * distance, and three steps of opacity across 80 px put two visible seams
 * straight across the middle of the beam.
 *
 * What the eye reads as light is a soft EDGE. So all four spans now run the
 * full length and differ only in how wide an angle they cover - 34, 24, 15
 * and 8 degrees - each brighter than the one outside it. The result is a
 * bright core fading sideways into nothing, with no seam anywhere along it,
 * for one more object than before. */
#define HOME_BEAM_BANDS 4

/* Angular half-widths and opacities, outermost first. Kept as a table
 * because they were tuned against a photograph of the glass and the next
 * person to change them should be able to see what they are changing. */
/* EVEN, ALL FOUR. Each span is drawn from (bearing - width/2) in whole
 * degrees, and half of 25 or of 13 is not a whole degree: the two brightest
 * spans sat half a degree - a pixel and a half at this radius - to one side
 * of the dot they were lighting. */
static const uint8_t k_beam_deg[HOME_BEAM_BANDS] = { 52, 38, 26, 14 };
/* THE OUTER TWO ARE NEARLY INVISIBLE ON PURPOSE.
 *
 * At 16 and 34 over true black they still read as two distinct brown
 * blocks - an AMOLED's black is so black that even a faint fill has a hard
 * visible edge, which is the opposite of the usual assumption that low
 * opacity hides a boundary. The outermost spans exist only to take the step
 * out of the one inside them, so they are set below where that edge
 * resolves and the beam ends in a gradient rather than a line. */
static const uint8_t k_beam_opa[HOME_BEAM_BANDS] = { 7, 18, 45, 115 };

/* THE BEAM LIVES ON THE RIM, NOT ACROSS THE FACE.
 *
 * A searchlight drawn from the lamp out to r=186 sweeps over everything in
 * the lower half of the circle, and the lower half of this circle is where
 * the six counters are. Photographed, the beam was drawn straight through
 * CAMERAS and SKIMMERS. There is no opacity at which that is acceptable: a
 * decoration that makes the content behind it harder to read has inverted
 * its own priority.
 *
 * So it became the band the dots already live in - r=172 to 196, with the
 * dots at 178 sitting inside it, which is also what it MEANS: the lamp is
 * lighting that part of the rim, and the watch standing there is the one
 * holding the radio. The tally's worst corner is at 170, so it clears by
 * two pixels, and the dot arc deliberately skips the bottom notch, so the
 * beam can never point at the sentence or the clock either.
 *
 * An annulus from r0 to r1 is an arc of width r1-r0 on an object 2*r1
 * across. Getting that wrong is silent - the arc just lands somewhere else. */
/* CENTRED ON THE DOTS, which is the one thing the paragraph above says and
 * the numbers did not do: the band ran from 172 to 196, its middle at 184,
 * with the dots at PD_RING_DOT_R = 178 - six pixels inside the middle of
 * their own light, the listening dot hanging out of the inner edge. Reported
 * from the glass on 2026-12-03, the day the beam first moved and somebody
 * looked at where it landed. Fifteen either side of the dots' own radius
 * holds the listening dot (22 px, 25 at the top of its pop) with room over. */
#define HOME_BEAM_HALF 15
#define HOME_BEAM_R0 (PD_RING_DOT_R - HOME_BEAM_HALF)
#define HOME_BEAM_R1 (PD_RING_DOT_R + HOME_BEAM_HALF)
static lv_obj_t *s_h_beam[HOME_BEAM_BANDS];
/* THE BEAM LIVES IN A BOX THAT FOLLOWS IT.
 *
 * An arc is drawn by masking every row of the circle it is part of: the
 * four spans of the beam light a few degrees of the rim and were each paid
 * for as a ring 386 px across - 111 ms of the home page's 327, measured on
 * the board with the beam hidden and shown. A child is clipped to its
 * parent, so each span is the child of a box kept just big enough to hold
 * it (pr_sector_box), and stays where it always was by being placed at
 * minus the box's own position. The rounded ends reach half the band's
 * width past the span, which is what the pad is for.
 *
 * A BOX EACH, NOT ONE BETWEEN THEM. One box round the widest span took the
 * beam to 29 ms, and three of the four spans were still being masked across
 * a box they fill a quarter of: the brightest is 14 degrees wide and was
 * paid for as 52. With its own box each, 20 ms - about 5 a span whatever
 * its size, which is what an arc costs to set up, strip after strip. */
#define HOME_BEAM_PAD (HOME_BEAM_HALF + 2)
static lv_obj_t *s_h_beam_box[HOME_BEAM_BANDS];
static pr_rect_t s_h_beam_rect[HOME_BEAM_BANDS];
static int s_h_beam_at = -1;
static unsigned s_h_beam_n; /* the ring size the beam was aimed for */
/* THE HAND-OVER, AS A MOVEMENT.
 *
 * s_h_beam_from is the watch the beam is leaving; while a sweep runs the
 * beam is somewhere between that and s_h_beam_at. s_h_beam_tick is when the
 * last sweep began, for the keeper's glance. HOME_DOT_PX/HOME_DOT_LIVE_PX are
 * a watch's dot at rest and while it holds the radio; s_h_dot_px is the
 * listening dot's size right now, because it grows as the beam lands. */
#define HOME_DOT_PX      13
#define HOME_DOT_LIVE_PX 22
static int s_h_beam_from = -1;
static uint32_t s_h_beam_tick;
/* Effects switched off from the console (`screen fx`), one bit each, so what
 * each costs can be measured on the board instead of argued about. Zero in
 * normal use. */
static volatile uint32_t s_fx_off;
static bool s_h_beam_swept;
static int s_h_dot_px = HOME_DOT_LIVE_PX;

/* The tally: three plain counts, and the sentence above them. */
/* ONE LABEL PER CELL, NOT TWO.
 *
 * The count and its caption were separate widgets, which is twelve objects
 * for six numbers on a device that had just run out of the memory its radio
 * needs. They are one two-line label now ("0\nCAMERAS"), which halves it.
 *
 * Safe because the height is CONSTANT: it is always exactly two lines, so
 * the label never re-lays-out and the invalidated region never moves - which
 * is the trap that makes wrapping labels forbidden elsewhere in this file.
 * The two lines are set in one font; the number reads large because it is
 * short and alone on its line, not because it is styled. */
static lv_obj_t *s_h_tally_n[6];
static lv_obj_t *s_h_plain;
/* One quiet line of counts, replacing the six-cell tally: six zeros on the
 * front page were the most-read thing on it and said the least. */
static lv_obj_t *s_h_count;

/* THE CARD: one finding, said properly. The keeper, what kind of thing it
 * is, its name, when, and what to do - the page the alert opens on and the
 * page a row of WHAT I FOUND opens. */
#define CARD_LINES 4
#define CARD_CAP   26
#define CARD_STEP  24
#define CARD_PAGES 3      /* twelve lines hold the longest advice written */
#define CARD_PAGE_MS 7000u
static lv_obj_t *s_c_keeper, *s_c_kicker, *s_c_title, *s_c_when, *s_c_pill;
static lv_obj_t *s_c_prop;          /* the modelled thing, at the keeper's side */
static uint8_t s_c_prop_kind;       /* ph_prop_t currently shown             */
static lv_obj_t *s_c_line[CARD_LINES], *s_c_hint;
static lv_obj_t *s_c_act, *s_c_act_txt; /* the card's one button, when it has one */
static int16_t s_st_txt_w[PHAROS_HUD_ROWS], s_st_full_w[PHAROS_HUD_ROWS];
/* Where a row's text starts inside its card (the shared column: see
 * story_layout). */
static int16_t s_st_in[PHAROS_HUD_ROWS];

/* HOW A ROW WAS LAST ARRANGED, so that a repaint which says the same thing
 * writes nothing. A row is two lines (its kind over its name), one line set
 * in the middle of its card, or a label with its value at the right edge.
 * The layout puts every row back to two lines; the painter changes a row
 * only when it turns from one kind into another. */
enum { ST_ROW_TWO = 0, ST_ROW_SOLO, ST_ROW_PAIR };
static struct {
    int8_t mode;      /* ST_ROW_*                                         */
    int8_t label_ty;  /* a pair: the faces its two halves are set in...   */
    int8_t value_ty;
    int16_t label_w;  /* ...the room each was given...                    */
    int16_t value_w;
    int16_t column;   /* ...the column they were fitted to...             */
    int16_t edge;     /* ...and how far the value stops from the card's
                       * right edge                                       */
} s_st_row[PHAROS_HUD_ROWS];
/* What a pair says, kept here because LVGL cannot be asked. A label that is
 * shortened has its dots written into its own text, so what it answers is
 * not what it was given, and a comparison against that would set the label
 * again on every paint. In external memory: nothing reads these in a hurry. */
EXT_RAM_BSS_ATTR static char s_st_pair_label[PHAROS_HUD_ROWS][PH_ROW_LABEL_MAX];
EXT_RAM_BSS_ATTR static char s_st_pair_value[PHAROS_HUD_ROWS][16];
/* A value longer than its copy would never compare equal, and its row would
 * be set again on every paint. */
_Static_assert(sizeof(((struct pharos_lens_row *)0)->right) <= 16,
               "a lens' value no longer fits the copy the list keeps of it");
/* A row a press leaves where it is does not light under the finger. */
static bool s_st_still[PHAROS_HUD_ROWS];

/* WHAT I FOUND, as a page of its own rather than a borrowed table.
 *
 * It was the sensor detail page with "WHAT / LAST SEEN" column heads - an
 * engineer's spreadsheet of the one list a person actually reads. Each find
 * is a card now: tinted by how much it matters, its kind on top in its own
 * colour, its name, how long ago, and a chevron saying it opens. The cards
 * sit exactly on the row zones that page had, so the touch targets are the
 * ones the device already has. Empty, the keeper reads and says it is
 * listening - a blank black page reads as broken. */
static lv_obj_t *s_st_title, *s_st_sum, *s_st_foot, *s_st_hint;
static lv_obj_t *s_st_card[PHAROS_HUD_ROWS], *s_st_bar[PHAROS_HUD_ROWS];
static lv_obj_t *s_st_kick[PHAROS_HUD_ROWS], *s_st_name[PHAROS_HUD_ROWS];
static lv_obj_t *s_st_age[PHAROS_HUD_ROWS], *s_st_chev[PHAROS_HUD_ROWS];
static lv_obj_t *s_st_val[PHAROS_HUD_ROWS]; /* a reading, large, at the right edge */
static lv_obj_t *s_st_keeper, *s_st_e1, *s_st_e2, *s_st_e3;

/* THE PAGER: where you are among the swipeable places. Five dots on the
 * bottom rim, and the live one IS the receive-only tell - it moves to the
 * dot for the page you are on, so the one permanent mark on the glass also
 * answers "where am I". */
#define PAGER_N   5
#define PAGER_DX  16
static lv_obj_t *s_pg[PAGER_N];
static int s_pg_at = -2;

/* BROWSE */
static lv_obj_t *s_b_kind, *s_b_kind_txt, *s_b_name, *s_b_l1, *s_b_l2;
static lv_obj_t *s_b_pos, *s_b_go, *s_b_go_txt, *s_b_rim;
/* The drawer card's picture: the keeper with the kit of the detector's
 * family. Drawn at 5/8 size - lv_image scales from flash at paint time, and
 * the browse card only repaints when the cursor moves. */
static lv_obj_t *s_b_pic;
static int s_b_dom = -1;

/* A DETECTOR'S OWN ROWS HAD A PAGE OF THEIR OWN HERE, AND IT IS GONE.
 *
 * It was a table - a small title, two column headings, one line a row - and
 * it was the one page on the device that still looked like the face before
 * this one. Its rows are drawn on the story page's cards now (the UI layer
 * turns each into a kicker, a name and a reading with ph_row_face), so there
 * is one list page to learn and twenty-five fewer objects to build. */

/* GUIDE */
static lv_obj_t *s_g_ghost;                 /* outline of the zone taught  */
static lv_obj_t *s_g_finger;                /* the pulsing fingertip       */
static lv_obj_t *s_g_title, *s_g_l1, *s_g_l2, *s_g_hint;
/* The keeper narrates the steps that have no demonstration of their own. */
static lv_obj_t *s_g_keeper;
static lv_obj_t *s_g_pip[10];               /* progress                    */
static lv_obj_t *s_g_swatch[4], *s_g_sw_txt[4];
static lv_obj_t *s_g_dot[8];                /* the mini home ring          */
static lv_obj_t *s_g_chip[4], *s_g_chip_txt[4];
static int s_g_step = -1;                   /* what is on screen now       */

/* SPLASH */
static lv_obj_t *s_s_name, *s_s_ver, *s_s_fence, *s_s_ring;
static lv_obj_t *s_s_keeper;
static unsigned s_s_step = 99;

/* BARS */
static lv_obj_t *s_bar_patch[6], *s_bar_name[6];

/* Touch zones */
static lv_obj_t *s_zone_main[4];
static lv_obj_t *s_zone_row[PHAROS_HUD_ROWS];
static lv_obj_t *s_zone_page[2];
static lv_obj_t *s_zone_start;
static int s_zones_detail = -1;

static pharos_hud_nav_cb_t s_nav_cb;
static pharos_hud_row_cb_t s_row_cb;
static pharos_hud_home_cb_t s_home_cb;
static uint32_t s_toast_until_ms;

/* ---- dirty-checked setters -------------------------------------------
 *
 * Lesson 2. Every one of these compares before it writes. */

static void set_text(lv_obj_t *o, const char *s)
{
    if (!o) return;
    if (!s) s = "";
    const char *cur = lv_label_get_text(o);
    if (cur && strcmp(cur, s) == 0) return;
    lv_label_set_text(o, s);
}

/* A line the DEVICE wrote, set with real punctuation. Never a name: see
 * ps_typeset(). The comparison in set_text() is against the typeset string,
 * so a repaint that says the same thing still writes nothing. */
static void set_text_ours(lv_obj_t *o, const char *s)
{
    char buf[160];
    ps_typeset(s ? s : "", buf, sizeof buf);
    set_text(o, buf);
}

/* WRITE A STRING THAT MIGHT NOT FIT.
 *
 * The display contract carries up to 96 characters of advice, and the chord
 * at PS_Y_ACTION is 282 px - about 28 characters at PS_TYPE_LABEL. The
 * remainder does not wrap (lesson 3) and it does not shrink; it runs off the
 * side of a circle, where the glass curvature makes it unreadable before the
 * pixels even stop.
 *
 * So every variable-length string goes through here, which truncates against
 * the REAL chord at the offset it is drawn at and marks the cut with an
 * ellipsis. The bounds checker in tools/render is what found this: five
 * primitives escaped the safe radius on the first LUMEN render, four of them
 * advice lines from the actual engines.
 *
 * Truncating is a last resort, not a licence - an engine whose advice needs
 * cutting should shorten its advice. This stops it looking broken. */
static void set_text_fit_r(lv_obj_t *o, ps_type_t t, int16_t dy, int16_t r,
                           const char *s)
{
    if (!o) return;
    if (!s || !*s) { set_text(o, ""); return; }

    const unsigned cap = ps_capacity(t, dy, r);
    const unsigned len = (unsigned)strlen(s);
    if (cap == 0u) { set_text(o, ""); return; }
    if (len <= cap) { set_text(o, s); return; }

    char buf[128];
    unsigned n = cap < sizeof(buf) - 1u ? cap : (unsigned)sizeof(buf) - 1u;
    if (n > 1u) n -= 1u; /* room for the ellipsis */
    /* Cut on a word boundary when one is close, so the tail is not a
     * fragment of a word - "Preserve the l..." reads as damage. */
    unsigned cut = n;
    while (cut > 0u && cut + 6u > n && s[cut] != ' ') cut--;
    if (cut == 0u) cut = ps_utf8_floor(s, n);
    memcpy(buf, s, cut);
    /* One dot, not three: an ellipsis costs three characters of the very
     * width we are already short of. */
    buf[cut] = '.';
    buf[cut + 1u] = '\0';
    set_text(o, buf);
}

/* The common case: a page with no gauge, so the glass is the only limit. */
static void set_text_fit(lv_obj_t *o, ps_type_t t, int16_t dy, const char *s)
{
    set_text_fit_r(o, t, dy, PR_SAFE_R, s);
}

static void set_fg(lv_obj_t *o, uint32_t rgb)
{
    if (!o) return;
    const lv_color_t want = lv_color_hex(rgb);
    if (lv_color_eq(lv_obj_get_style_text_color(o, LV_PART_MAIN), want)) return;
    lv_obj_set_style_text_color(o, want, 0);
}

static void set_bg(lv_obj_t *o, uint32_t rgb)
{
    if (!o) return;
    /* A card under a finger is wearing its pressed colour (row_press): the
     * comparison below would read that back and undo it on the next paint. */
    if (lv_obj_has_state(o, LV_STATE_PRESSED)) return;
    const lv_color_t want = lv_color_hex(rgb);
    if (lv_color_eq(lv_obj_get_style_bg_color(o, LV_PART_MAIN), want)) return;
    lv_obj_set_style_bg_color(o, want, 0);
}

static void set_arc_rgb(lv_obj_t *o, uint32_t rgb)
{
    if (!o) return;
    const lv_color_t want = lv_color_hex(rgb);
    if (lv_color_eq(lv_obj_get_style_arc_color(o, LV_PART_INDICATOR), want)) return;
    lv_obj_set_style_arc_color(o, want, LV_PART_INDICATOR);
}

static void show(lv_obj_t *o, bool on)
{
    if (!o) return;
    const bool hidden = lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN);
    if (on == !hidden) return;
    if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

/* THE NEEDLE GLIDES.
 *
 * The UI loop hands over a reading ten times a second; setting the arc
 * directly makes it step ten times a second, which is what "not smooth" looks
 * like. LVGL is already awake at the panel's refresh rate, so let it
 * interpolate. The duration is capped: an arc that took a leisurely second to
 * swing up to an alarm would be prettier and later. */
static void arc_anim_cb(void *obj, int32_t v) { lv_arc_set_value((lv_obj_t *)obj, v); }

/* Shared by the breath and by the guide's fingertip. */
static void opa_anim_cb(void *obj, int32_t v)
{
    lv_obj_set_style_bg_opa((lv_obj_t *)obj, (lv_opa_t)v, 0);
}

static void text_opa_anim_cb(void *obj, int32_t v)
{
    lv_obj_set_style_text_opa((lv_obj_t *)obj, (lv_opa_t)v, 0);
}

/* Letter spacing, for the splash's name. One label, once per boot. */
static void track_anim_cb(void *obj, int32_t v)
{
    lv_obj_set_style_text_letter_space((lv_obj_t *)obj, v, 0);
}

/* A PAGE ARRIVES BY FADING ITS OWN HEADLINE UP, AND NOT BY ANY OTHER MEANS.
 *
 * The obvious implementation - animate the page container's opacity - is a
 * trap on this board. LVGL renders any object with opa < COVER into a LAYER,
 * and a layer for a full-screen container is 466*466*2 = 434 KB. There are 49
 * KB of internal DMA RAM free. It would either spill to PSRAM and crawl, or
 * fail outright as ESP_ERR_NO_MEM - which is exactly the "Draw bitmap failed"
 * this project has already been bitten by once.
 *
 * text_opa needs no layer: glyphs are blended straight into the frame with
 * their own alpha. So the transition is carried by two or three labels per
 * page rather than by the whole surface, which is also all the eye follows. */
static void fade_in(lv_obj_t *const *objs, unsigned n)
{
    /* A PAGE THAT ARRIVES IN THE DARK ARRIVES COMPLETE. The panel's own
     * brightness fades it in (pharos_bsp_dip), all of it at once, and a
     * headline fading up behind that is the same job done twice - at the
     * price of heavier frames exactly when the brightness fade needs LVGL
     * free to run it. */
    const bool dark = !(s_fx_off & PHAROS_HUD_FX_DIP);
    for (unsigned i = 0; i < n; i++) {
        if (!objs[i]) continue;
        lv_anim_delete(objs[i], text_opa_anim_cb);
        if (dark) {
            if (lv_obj_get_style_text_opa(objs[i], LV_PART_MAIN) != LV_OPA_COVER) {
                lv_obj_set_style_text_opa(objs[i], LV_OPA_COVER, 0);
            }
            continue;
        }
        lv_obj_set_style_text_opa(objs[i], 0, 0);

        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, objs[i]);
        lv_anim_set_exec_cb(&a, text_opa_anim_cb);
        lv_anim_set_values(&a, 0, 255);
        lv_anim_set_duration(&a, PS_MS_PAGE);
        /* Staggered, so it reads as one movement rather than a flash - but
         * only just: 45 ms each stretched a 260 ms fade to 395 ms of
         * continuous invalidation, and every frame of that competes with the
         * repaint of the page underneath it. */
        lv_anim_set_delay(&a, i * 25u);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_start(&a);
    }
}

static void set_arc_value(lv_obj_t *o, int v)
{
    if (!o) return;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    const int cur = (int)lv_arc_get_value(o);
    if (cur == v) return;

    lv_anim_delete(o, arc_anim_cb);
    int delta = v - cur;
    if (delta < 0) delta = -delta;
    if (delta <= 2) { lv_arc_set_value(o, v); return; }

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, arc_anim_cb);
    lv_anim_set_values(&a, cur, v);
    lv_anim_set_duration(&a, (uint32_t)(delta * PS_MS_MOVE / 100) + 60u);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

/* THE TYPE IS INTER, AND IT IS BUILT HERE RATHER THAN BORROWED.
 *
 * Six sizes made by tools/fonts/build_fonts.py from the two cuts in
 * assets/fonts/inter: the text cut at Medium for everything that is read,
 * the display cut at SemiBold from the title up, where the tighter spacing
 * of a display cut is what makes a large word look set rather than typed.
 * The digits are tabular, so a clock or a percentage does not shuffle
 * sideways as it counts, and each face carries the punctuation a typeset
 * line uses (the middle dot, the dashes, the chevrons) and the three LVGL
 * symbols this file prints.
 *
 * The sizes are the ones the layout has always used and Inter's baseline
 * sits within a pixel of the face it replaced, so no offset in this file
 * moved. It is also narrower at every size, which the fit functions never
 * needed to know: PS_EM_W stays the over-estimate it was written to be. */
LV_FONT_DECLARE(pharos_font_14)
LV_FONT_DECLARE(pharos_font_16)
LV_FONT_DECLARE(pharos_font_20)
LV_FONT_DECLARE(pharos_font_28)
LV_FONT_DECLARE(pharos_font_36)
LV_FONT_DECLARE(pharos_font_48)

static const lv_font_t *font_of(ps_type_t t)
{
    switch (t) {
    case PS_TYPE_MICRO:  return &pharos_font_14;
    case PS_TYPE_LABEL:  return &pharos_font_16;
    case PS_TYPE_BODY:   return &pharos_font_20;
    case PS_TYPE_TITLE:  return &pharos_font_28;
    case PS_TYPE_HERO:   return &pharos_font_36;
    case PS_TYPE_METRIC: return &pharos_font_48;
    default:             return &pharos_font_16;
    }
}

/* ---- builders --------------------------------------------------------- */

/* lv_obj_create() hands back something scrollable, clickable and bordered.
 * Every one of those defaults is wrong here, and the scrollable one is
 * lesson 1. */
static lv_obj_t *mk_box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_scrollbar_mode(o, LV_SCROLLBAR_MODE_OFF);
    return o;
}

static lv_obj_t *mk_label(lv_obj_t *parent, ps_type_t t, uint32_t rgb,
                          int dx, int dy, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_text_font(l, font_of(t), 0);
    lv_obj_set_style_text_color(l, lv_color_hex(rgb), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP); /* lesson 3 */
    lv_label_set_text(l, text ? text : "");
    lv_obj_align(l, LV_ALIGN_CENTER, dx, dy);
    return l;
}

/* A rounded surface that lifts off the true-black field. This is the one
 * shape LUMEN uses for everything that is a THING - a card, a chip, a
 * button - so the operator learns one affordance instead of five. */
static lv_obj_t *mk_surface(lv_obj_t *parent, int w, int h, int dx, int dy,
                            uint32_t rgb, uint8_t opa, int radius)
{
    lv_obj_t *o = mk_box(parent);
    lv_obj_set_size(o, w, h);
    lv_obj_align(o, LV_ALIGN_CENTER, dx, dy);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(rgb), 0);
    lv_obj_set_style_bg_opa(o, opa, 0);
    return o;
}

/* THE ROWS FOLLOW THE GLASS.
 *
 * A row can be as wide as the circle is at its own height, and the circle is
 * widest in the middle. Every row was once given its own chord, and the
 * stack sits eight pixels low, so four rows were four widths and it read as
 * a mistake. Then they were all given the narrowest row's width, which lined
 * them up and left the widest part of the panel empty.
 *
 * Now each row takes its chord and shares it with the row opposite, so the
 * list is a barrel: two widths, the same above the middle as below it. That
 * is the shape of the glass, and it reads as meant.
 *
 * The chord is taken at the centre of the card's rounded corner, not at its
 * square one: the corner is cut away exactly where the circle would have
 * clipped it, which is worth some twenty pixels of width. */
/* A ROW CARD: WHERE IT SITS AND HOW WIDE IT IS.
 *
 * Worked out in the design system (ph_list_dy, ph_list_w in pharos_halo.c),
 * where the host suite pins the numbers and checks that everything a lens
 * may put in a row fits the card. This file only draws what it is told. */
#define ROW_R       PH_LIST_R      /* corner radius of a row card */
#define ROW_W_MAX   PH_LIST_W_MAX  /* the middle rows stop short of the edge */
_Static_assert(PH_ROW_H == PS_CARD_H && PH_ROW_GAP == PS_CARD_GAP &&
               PH_ROWS == PHAROS_HUD_ROWS,
               "the design system and the HUD disagree about a row");

static int row_dy_n(unsigned i, unsigned n)
{
    return ph_list_dy(i, n);
}

static int row_w_n(unsigned i, unsigned n)
{
    return ph_list_w(i, n);
}

static int row_w(unsigned i)
{
    return ph_list_w(i, PHAROS_HUD_ROWS);
}

/* The mark that says a row opens something: a single guillemet, which is
 * what a chevron is when a typeface draws it. */
#define HUD_CHEVRON "\xE2\x80\xBA"

/* A gauge arc. Emphatically NOT an input: lv_arc is a slider by default and
 * this one reports a confidence score, so being draggable would let a
 * fingertip overwrite a measurement. */
static lv_obj_t *mk_arc(lv_obj_t *parent, int size, int width, uint32_t rgb,
                        int value, int rotation, int span)
{
    lv_obj_t *a = lv_arc_create(parent);
    lv_obj_set_size(a, size, size);
    lv_obj_center(a);
    lv_arc_set_rotation(a, rotation);
    lv_arc_set_bg_angles(a, 0, span);
    lv_arc_set_range(a, 0, 100);
    lv_arc_set_value(a, value);
    lv_arc_set_change_rate(a, 0);
    lv_obj_remove_style(a, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_style_arc_opa(a, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, lv_color_hex(rgb), LV_PART_INDICATOR);
    return a;
}

/* ---- the aura ---------------------------------------------------------
 *
 * The instant read. Three nested discs of the verdict colour, mixed hard
 * towards black and stacked so the opacity compounds into a soft falloff.
 *
 * This is the single biggest usability change in LUMEN: the operator knows
 * the answer from across a room, before reading anything. Every other element
 * on the screen exists to explain a conclusion the colour already delivered. */
/* Write a line at the largest step that holds it WHOLE, stepping down the
 * type scale before anything is cut. See ph_fit_line: the alternative is the
 * silent truncation that turned "Broad, spoofed deauth. Preserve the log."
 * into its first sentence and threw away the half that says what to do. */
static void set_line_fit(lv_obj_t *o, int16_t dy, ps_type_t max,
                         ps_type_t min, const char *src)
{
    if (!o) {
        return;
    }
    char buf[96];
    bool whole = false;
    const ps_type_t t = ph_fit_line(src ? src : "", dy, PH_BAND, max, min,
                                    buf, sizeof(buf), &whole);
    /* DIRTY-CHECK THE FONT, WHICH IS LESSON 3 IN THIS FILE AND I BROKE IT.
     *
     * lv_obj_set_style_text_font() invalidates the object whether or not the
     * font is the one already set, exactly as lv_label_set_text() does with
     * an identical string. This ran unconditionally on five labels of every
     * live face, twenty times a second, so a reading that had not changed
     * invalidated five text blocks a frame - and the device went from
     * missing almost no frames to missing a fifth of them.
     *
     * The rule this file already states is that EVERY write is compared
     * against what is there. A new setter is not an exception to it. */
    const lv_font_t *want = font_of(t);
    if (lv_obj_get_style_text_font(o, LV_PART_MAIN) != want) {
        lv_obj_set_style_text_font(o, want, 0);
    }
    set_text(o, buf);
}

/* A PAGE TITLE IS FITTED BY ITS OWN WIDTH, NOT BY A COUNT OF ITS LETTERS.
 *
 * The fit functions allow every character the width of the widest, which is
 * the safe assumption for a line nobody has read in advance. A page's title
 * is three words this file can measure: "Quick settings" is fourteen
 * letters and was set at 16 px under a rule that had room for thirteen at
 * 28, on a page where "What I found" beside it was 28 - and it fits at 28
 * with room to spare, because half its letters are i, t and c.
 *
 * So the title is measured in the real font against the chord at its far
 * edge, at TITLE and then BODY; only if neither holds it does the counting
 * rule take over and cut. A title that has not changed is not measured
 * again: this runs on every repaint. */
#define TITLE_AIR 8
static void set_title_fit(lv_obj_t *o, int16_t dy, const char *src)
{
    if (!o) {
        return;
    }
    if (!src) {
        src = "";
    }
    const char *cur = lv_label_get_text(o);
    if (cur && strcmp(cur, src) == 0) {
        return;
    }
    const int32_t sp = lv_obj_get_style_text_letter_space(o, LV_PART_MAIN);
    for (int t = (int)PS_TYPE_TITLE; t >= (int)PS_TYPE_BODY; t--) {
        const lv_font_t *f = font_of((ps_type_t)t);
        const int16_t px = PS_TYPE_PX[t];
        const int16_t far = (int16_t)((dy < 0) ? dy - px / 2 : dy + px / 2);
        const int32_t room = 2 * ((int32_t)pr_chord_halfwidth(PR_SAFE_R, far) - TITLE_AIR);
        lv_point_t sz;
        lv_text_get_size(&sz, src, f, sp, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (sz.x <= room) {
            if (lv_obj_get_style_text_font(o, LV_PART_MAIN) != f) {
                lv_obj_set_style_text_font(o, f, 0);
            }
            set_text(o, src);
            return;
        }
    }
    set_line_fit(o, dy, PS_TYPE_LABEL, PS_TYPE_LABEL, src);
}

/* The same, for a line the device wrote: fitted in ASCII, where the fit
 * functions count, and set with real punctuation afterwards (which is never
 * wider - see ps_typeset). */
static void set_line_fit_ours(lv_obj_t *o, int16_t dy, ps_type_t max,
                              ps_type_t min, const char *src)
{
    if (!o) {
        return;
    }
    char buf[96];
    bool whole = false;
    const ps_type_t t = ph_fit_line(src ? src : "", dy, PH_BAND, max, min,
                                    buf, sizeof(buf), &whole);
    const lv_font_t *want = font_of(t);
    if (lv_obj_get_style_text_font(o, LV_PART_MAIN) != want) {
        lv_obj_set_style_text_font(o, want, 0);
    }
    set_text_ours(o, buf);
}

/* A LINE TOO LONG FOR ITS PLACE SCROLLS; IT IS NOT CUT.
 *
 * A network name runs to thirty-two characters and the title of a card
 * holds about twenty. Cutting it showed "Deauth: MyVeryLongNetw." - and the
 * part that was cut is the part that tells two networks apart. The line
 * still steps down the type scale first (see set_line_fit); only a string
 * that does not fit at the smallest step is handed to LVGL's own circular
 * scroll, in a box as wide as the glass allows at that height.
 *
 * The box is pinned in both directions for the reason every fixed label in
 * this file is: a label whose size follows its text moves the invalidated
 * region. set_text() compares before it writes, so the scroll is not
 * restarted by a repaint that says the same thing. */
static void set_line_scroll(lv_obj_t *o, int16_t dy, ps_type_t max,
                            ps_type_t min, const char *src)
{
    if (!o) {
        return;
    }
    if (!src) {
        src = "";
    }
    char buf[96];
    bool whole = false;
    const ps_type_t t = ph_fit_line(src, dy, PH_BAND, max, min, buf,
                                    sizeof(buf), &whole);
    const lv_font_t *want = font_of(t);
    if (lv_obj_get_style_text_font(o, LV_PART_MAIN) != want) {
        lv_obj_set_style_text_font(o, want, 0);
    }
    const bool scrolling =
        lv_label_get_long_mode(o) == LV_LABEL_LONG_SCROLL_CIRCULAR;
    if (whole) {
        if (scrolling) {
            lv_label_set_long_mode(o, LV_LABEL_LONG_CLIP);
            lv_obj_set_size(o, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        }
        set_text(o, buf);
        return;
    }
    if (!scrolling) {
        const unsigned cap = ps_capacity(t, dy, PR_SAFE_R);
        lv_obj_set_size(o, ps_text_w(t, cap ? cap : 1u),
                        lv_font_get_line_height(want));
        lv_label_set_long_mode(o, LV_LABEL_LONG_SCROLL_CIRCULAR);
    }
    set_text(o, src);
}

/* ---- HALO components --------------------------------------------------- */





static void aura_build(lv_obj_t *parent)
{
    /* IT WAS SEVEN DISCS, AND THEY WERE A THIRD OF THE HOME PAGE.
     *
     * Three translucent discs showed as three rings, five still stepped, and
     * seven at 20 px apart was below what the eye resolves - so seven it was,
     * each one a rounded fill LVGL masks row by row, stacked so that the
     * middle of the glass was painted seven times over. Measured on the
     * board, with each part of the home page hidden in turn: 109 ms of a
     * 327 ms redraw was this glow. That redraw is the dark moment at every
     * arrival on the home page, and the owner saw it.
     *
     * The seven composited over black come to one number per radius - the
     * same hue at 24% in the middle falling to 2% at the edge - and a number
     * per pixel is a picture. So it is one: an alpha map made by
     * tools/aura/gen_aura.py from those same seven levels (joined up, so
     * there are no bands left to resolve), drawn in a single pass in
     * whatever colour the verdict is.
     *
     * AT THE SIZE IT IS DRAWN, because a plain alpha map is a masked fill
     * and an enlarged one goes through LVGL's transform: 13 ms against 40,
     * measured. It is 90 KB, and that is only affordable because read-only
     * data stays in flash now (see sdkconfig.defaults) - while the app was
     * copied into PSRAM at boot the same 90 KB broke the screenshot tool.
     * The scale is still worked out from the picture, so the script can
     * store it smaller again without this line changing. */
    s_aura = lv_image_create(parent);
    lv_obj_remove_flag(s_aura, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_aura, LV_OBJ_FLAG_CLICKABLE);
    lv_image_set_src(s_aura, &pharos_aura_img);
    lv_image_set_scale(s_aura, (uint32_t)(256 * 2 * PS_AURA_R) / pharos_aura_img.header.w);
    lv_obj_set_style_image_recolor(s_aura, lv_color_hex(PS_GOOD), 0);
    lv_obj_center(s_aura);
}

static void aura_set(uint32_t rgb)
{
    if (rgb == s_aura_rgb) return; /* the whole point: verdicts change rarely */
    /* A verdict that changes while it is being looked at is marked by a
     * breath of the panel, not by fading the colour: see
     * pharos_bsp_breath(). Not the first colour a page is given, and not
     * while the aura is hidden. */
    if (s_aura_rgb != 0xFFFFFFFFu && s_aura &&
        !lv_obj_has_flag(s_aura, LV_OBJ_FLAG_HIDDEN) &&
        !(s_fx_off & PHAROS_HUD_FX_DIP)) {
        pharos_bsp_breath();
    }
    s_aura_rgb = rgb;
    /* The picture holds how strong; this is only which colour. It never
     * comes near full strength, so the hero text stays the brightest thing
     * inside it - an aura at full strength turns the word into a
     * silhouette. */
    lv_obj_set_style_image_recolor(s_aura, lv_color_hex(rgb), 0);
}

static void split_two(const char *s, unsigned cap_a, unsigned cap_b,
                      char *a, unsigned an, char *b, unsigned bn);

/* WHERE THE CHARGE READING GOES, PAGE BY PAGE - AND WHEN IT GIVES WAY.
 *
 * It is chrome: present on every page, owned by none. That is only tolerable
 * while it does not fight the page it is sitting on, and the band it uses is
 * contested. The watch ring writes a name across the top of Home. The detail
 * page puts its column headers there. Both collided with it.
 *
 * So chrome yields. On Home it moves to the bottom notch, which the gauge's
 * 270 degrees leaves open and where the clock already is - time and charge
 * together is what a watch face does anyway. On the pages that are a dense
 * list, it stands down entirely: the arc on the rim still shows the level, and
 * somebody reading a table of networks is not reading their battery.
 *
 * The arc itself never moves. It lives outside everything and collides with
 * nothing, which was the point of putting it there. */
static void batt_place(hud_page_t page)
{
    /* Home only, beside the clock. See PS_Y_BATT_HOME for why nowhere else
     * on this face works. */
    /* The notch holds the clock and the charge, one either side of the
     * centre line. At PS_Y_BATT_HOME it landed on the plain-English line
     * the Survey now writes there. */
    /* THE PAIR IS CENTRED, AND SO IS THE CLOCK ALONE. The comment on the
     * battery said "the group stays centred either way" and only the battery
     * moved: with no reading the clock sat 46 px left of centre, on its own,
     * looking misplaced (reported from the glass, 2026-11-30). */
    const bool pair = s_batt_want && page == PAGE_HOME;
    /* 194, not 200: at 200 the pair sat on top of the page dots. */
    lv_obj_align(s_batt_txt, LV_ALIGN_CENTER, 46, 194);
    show(s_batt_txt, pair);
    if (s_h_clock) {
        lv_obj_align(s_h_clock, LV_ALIGN_CENTER, pair ? -46 : 0, 194);
    }
}

/* ---- the keeper's float ------------------------------------------------ */

/* The splash intro. The animation's value is milliseconds since it began;
 * which frame that is, is ph_splash_frame(). Asking for the frame already
 * showing costs nothing (the view knows what it holds). */
static void splash_step_cb(void *obj, int32_t v)
{
    const unsigned step = (unsigned)ph_splash_frame(v > 0 ? (uint32_t)v : 0u);
    if (step == s_s_step) return;
    s_s_step = step;
    pharos_keeper_show_splash((lv_obj_t *)obj, (ph_splash_t)step);
}

/* WHERE A KEEPER STANDS, UP AND DOWN. Two things move it and neither may
 * undo the other: the slow float, and a hop (a leap in the drawing, or the
 * step it takes to settle onto a page that has just arrived). Each keeps
 * its own offset here and the sum is what is set, only when it changes. */
typedef struct {
    lv_obj_t *o;
    int16_t   floating, hop;
    uint8_t   frame;       /* the last frame shown, for ph_mood_hop() */
} keeper_stand_t;
static keeper_stand_t s_stand[6];

static keeper_stand_t *stand_of(lv_obj_t *o)
{
    keeper_stand_t *spare = NULL;
    for (unsigned i = 0; i < sizeof(s_stand) / sizeof(s_stand[0]); i++) {
        if (s_stand[i].o == o) return &s_stand[i];
        if (!s_stand[i].o && !spare) spare = &s_stand[i];
    }
    if (spare) {
        spare->o = o;
        spare->floating = spare->hop = 0;
        spare->frame = (uint8_t)PH_MOOD_N;
    }
    return spare;
}

static void stand_apply(lv_obj_t *o, const keeper_stand_t *st)
{
    const int32_t y = (int32_t)st->floating + (int32_t)st->hop;
    if (lv_obj_get_style_translate_y(o, LV_PART_MAIN) == y) return;
    lv_obj_set_style_translate_y(o, y, 0);
}

static void float_cb(void *obj, int32_t v)
{
    if (s_fx_off & PHAROS_HUD_FX_FLOAT) v = 0;
    else if (pharos_hud_holding()) return; /* see there */
    keeper_stand_t *st = stand_of((lv_obj_t *)obj);
    if (!st) {
        if (lv_obj_get_style_translate_y((lv_obj_t *)obj, LV_PART_MAIN) == v) return;
        lv_obj_set_style_translate_y((lv_obj_t *)obj, v, 0);
        return;
    }
    st->floating = (int16_t)v;
    stand_apply((lv_obj_t *)obj, st);
}

static void hop_cb(void *obj, int32_t v)
{
    keeper_stand_t *st = stand_of((lv_obj_t *)obj);
    if (!st) return;
    st->hop = (int16_t)v;
    stand_apply((lv_obj_t *)obj, st);
}

/* Up by `px` and down again, once. */
static void keeper_hop(lv_obj_t *o, int px)
{
    if (!o || px <= 0 || (s_fx_off & PHAROS_HUD_FX_FLOAT)) return;
    lv_anim_delete(o, hop_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, hop_cb);
    lv_anim_set_values(&a, 0, -px);
    lv_anim_set_duration(&a, PH_HOP_UP_MS);
    lv_anim_set_reverse_duration(&a, PH_HOP_DOWN_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

/* The frame a keeper is about to be shown: hop if it is a leap. */
static void keeper_frame(lv_obj_t *o, ph_mood_t now)
{
    keeper_stand_t *st = o ? stand_of(o) : NULL;
    if (!st) return;
    const ph_mood_t prev = (ph_mood_t)st->frame;
    st->frame = (uint8_t)now;
    if (prev < PH_MOOD_N) keeper_hop(o, ph_mood_hop(prev, now));
}

/* Arriving with a page: it comes up the last few pixels as the panel
 * lights, and stands. The page is drawn in the dark first (pharos_bsp_dip),
 * so the step waits out that much before it starts; started at once it
 * would be over before there was light to see it by. */
#define PH_SETTLE_PX    7
#define PH_SETTLE_WAIT  210u
#define PH_SETTLE_MS    300u
static void keeper_settle(lv_obj_t *o)
{
    if (!o || (s_fx_off & PHAROS_HUD_FX_FLOAT)) return;
    lv_anim_delete(o, hop_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, hop_cb);
    lv_anim_set_values(&a, PH_SETTLE_PX, 0);
    lv_anim_set_delay(&a, PH_SETTLE_WAIT);
    lv_anim_set_duration(&a, PH_SETTLE_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_early_apply(&a, true);
    lv_anim_start(&a);
}

/* A slow float, up and down, forever. LVGL owns the animation; it only
 * repaints when the whole-pixel offset changes, and not at all while the
 * page is hidden, so this costs a few small repaints a second on the page
 * that shows it and nothing anywhere else. */
static void float_start(lv_obj_t *o)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, float_cb);
    lv_anim_set_values(&a, -PH_KEEPER_FLOAT, PH_KEEPER_FLOAT);
    lv_anim_set_duration(&a, PH_KEEPER_BREATH_MS / 2);
    lv_anim_set_reverse_duration(&a, PH_KEEPER_BREATH_MS / 2);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

/* POP-IN. The keeper springs onto a page rather than being there already:
 * 70% to full size with a little overshoot, a quarter of a second. Scaling
 * an image is a transform per frame, so it runs only on arrival. */
static void scale_cb(void *obj, int32_t v)
{
    lv_image_set_scale((lv_obj_t *)obj, (uint32_t)v);
}

static void keeper_pop(lv_obj_t *o, int32_t full)
{
    if (!o) return;
    lv_anim_delete(o, scale_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, scale_cb);
    lv_anim_set_values(&a, full * 7 / 10, full);
    lv_anim_set_duration(&a, 260);
    lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
    lv_anim_start(&a);
}

/* THE SHIVER. An alarmed keeper trembles - two pixels either way, fast - and
 * stops the moment it is not alarmed. Started and stopped on the change, not
 * every frame, so a calm screen runs no animation for it at all. */
static void shake_cb(void *obj, int32_t v)
{
    lv_obj_set_style_translate_x((lv_obj_t *)obj, v, 0);
}

static void keeper_shiver(lv_obj_t *o, bool on)
{
    if (!o) return;
    const bool running = lv_anim_get(o, shake_cb) != NULL;
    if (on == running) return;
    if (!on) {
        lv_anim_delete(o, shake_cb);
        lv_obj_set_style_translate_x(o, 0, 0);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, shake_cb);
    lv_anim_set_values(&a, -2, 2);
    lv_anim_set_duration(&a, 70);
    lv_anim_set_reverse_duration(&a, 70);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}


/* ---- the keeper's own clock --------------------------------------------
 *
 * A page says which MOOD its keeper is in and nothing else. Which frame of
 * it to show, and when, is decided here on LVGL's task every
 * PH_KEEPER_TICK_MS (pharos_halo.h says why not by the page's paint). */
typedef struct {
    lv_obj_t *o;
    ph_keeper_view_t view;
    hud_page_t page;
    uint8_t  base;            /* ph_mood_t the page asked for */
    bool     known;
    uint32_t began;
    int32_t  lean, wide, tall; /* what is left to undo, as the pack counts */
    int32_t  from_lean, from_wide, from_tall;
} player_t;
static player_t s_play[4];

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void lean_cb(void *var, int32_t v)
{
    player_t *p = var;
    if (!p->o) return;
    p->lean = p->from_lean * v / 256;
    p->wide = 1000 + (p->from_wide - 1000) * v / 256;
    p->tall = 1000 + (p->from_tall - 1000) * v / 256;
    pharos_keeper_pose(p->o, p->view, (int)p->lean, (int)p->wide, (int)p->tall);
}

static float home_dot_deg(unsigned i, unsigned n); /* with the home page, below */

static void player_step(player_t *p)
{
    if (!p->o || !p->known) return;
    const uint32_t t = now_ms();
    ph_mood_t face = ph_mood_play((ph_mood_t)p->base, t, t - p->began);
    if (p->page == PAGE_HOME && s_h_beam_swept && s_h_beam_at >= 0 && s_h_n > 0 &&
        !(s_fx_off & PHAROS_HUD_FX_GLANCE)) {
        /* It looks the way the beam just went; see ph_mood_glance(). */
        face = ph_mood_glance(face, (int)home_dot_deg((unsigned)s_h_beam_at, s_h_n),
                              lv_tick_elaps(s_h_beam_tick));
    }
    const ph_keeper_pack_t *was = pharos_keeper_held(p->view);
    /* Every time: the view knows what it holds, and the other keeper chosen
     * in Settings is a different frame. */
    pharos_keeper_show(p->o, p->view, face);
    keeper_frame(p->o, face);
    const ph_keeper_pack_t *is = pharos_keeper_held(p->view);
    if (is == was || !is) return;
    if (!was || was->w != is->w || (s_fx_off & PHAROS_HUD_FX_FLOAT)) return;
    /* From where the glass has it, which may be part of the way through. */
    p->from_lean = was->lean + p->lean - is->lean;
    p->from_wide = (int32_t)was->wide * p->wide / is->wide;
    p->from_tall = (int32_t)was->tall * p->tall / is->tall;
    const bool still = !p->from_lean && p->from_wide == 1000 && p->from_tall == 1000;
    lv_anim_delete(p, lean_cb);
    if (still) {
        p->lean = 0;
        p->wide = p->tall = 1000;
        return; /* the frame as it was unpacked is already right */
    }
    lean_cb(p, 256);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, p);
    lv_anim_set_exec_cb(&a, lean_cb);
    lv_anim_set_values(&a, 256, 0);
    lv_anim_set_duration(&a, ph_mood_level((ph_mood_t)p->base) >= 3u ? PH_KEEPER_LEAN_FAST_MS
                                                                     : PH_KEEPER_LEAN_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

static void player_tick(lv_timer_t *timer)
{
    (void)timer;
    if (!s_built || pharos_hud_holding()) return;
    for (unsigned i = 0; i < sizeof(s_play) / sizeof(s_play[0]); i++) {
        player_t *p = &s_play[i];
        if (p->o && p->page == s_current && !lv_obj_has_flag(p->o, LV_OBJ_FLAG_HIDDEN)) {
            player_step(p);
        }
    }
}

/* The page's paint: this keeper is in this mood. */
static void keeper_mood(lv_obj_t *o, ph_keeper_view_t view, hud_page_t page, ph_mood_t base)
{
    if (!o || (unsigned)view >= sizeof(s_play) / sizeof(s_play[0])) return;
    static lv_timer_t *s_timer;
    if (!s_timer) s_timer = lv_timer_create(player_tick, PH_KEEPER_TICK_MS, NULL);
    player_t *p = &s_play[view];
    if (!p->known || p->o != o) {
        p->lean = 0;
        p->wide = p->tall = 1000;
    }
    p->o = o;
    p->view = view;
    p->page = page;
    if (!p->known || p->base != (uint8_t)base) {
        p->known = true;
        p->base = (uint8_t)base;
        p->began = now_ms();
        keeper_shiver(o, base == PH_MOOD_ALARM);
    }
    player_step(p); /* a page arriving in the dark arrives complete */
}

/* ---- the beam, moving --------------------------------------------------
 *
 * All three of these hang off the HOME page object, so tearing the face down
 * for a theme change takes them with it; each is told apart by its callback.
 * None of them changes a style on anything large: the sweep moves arc ends,
 * which repaints the slivers they pass through, and the other two touch one
 * dot. See ph_beam_width() for why that is the rule. */

/* MOVING AN ARC BACKWARDS, WITHOUT REPAINTING THE WORLD.
 *
 * lv_arc_set_angles() sets the end and then the start. Going forwards that
 * is right: the arc grows at the front, then lets go at the back, and LVGL
 * repaints the two slivers. Going BACKWARDS the same order leaves the end
 * behind the start for the moment between the two calls - an arc that runs
 * nearly all the way round - and LVGL, seeing the length change by more than
 * half a turn, gives up and invalidates the whole object. For these arcs
 * that is the whole screen.
 *
 * The beam goes backwards once a lap, from the last watch over the top to
 * the first, and the frame gauge showed it: one frame of about 315 ms every
 * lap, on every one of the sweep's steps, and five paints missed while it
 * was drawn (measured 2026-12-03; with every effect off it was still there,
 * as a single jump). So the end that leads is moved first, whichever it is,
 * and the arc is never inside-out. A jump of more than half a turn still
 * repaints everything; nothing here makes one except the first placement. */
static void arc_move(lv_obj_t *arc, int a0, int w)
{
    int d = a0 - (int)lv_arc_get_angle_start(arc);
    while (d > 180) d -= 360;
    while (d < -180) d += 360;
    if (d < 0) {
        lv_arc_set_start_angle(arc, a0);
        lv_arc_set_end_angle(arc, a0 + w);
    } else {
        lv_arc_set_end_angle(arc, a0 + w);
        lv_arc_set_start_angle(arc, a0);
    }
}

static void beam_place(unsigned from, unsigned to, unsigned n, uint32_t t_ms)
{
    const int deg = (int)(ph_beam_deg(from, to, n, t_ms) + 0.5f);
    /* The boxes first, so that everything the spans then invalidate is
     * measured from where they now are. */
    bool moved = false;
    for (unsigned i = 0; i < HOME_BEAM_BANDS; i++) {
        if (!s_h_beam_box[i] || !s_h_beam[i]) continue;
        const int w = (int)ph_beam_width(k_beam_deg[i], from, to, t_ms);
        const pr_rect_t r = pr_sector_box(HOME_BEAM_R0, HOME_BEAM_R1,
                                          (float)(deg - w / 2), (float)w,
                                          HOME_BEAM_PAD);
        if (r.x == s_h_beam_rect[i].x && r.y == s_h_beam_rect[i].y &&
            r.w == s_h_beam_rect[i].w && r.h == s_h_beam_rect[i].h) {
            continue;
        }
        s_h_beam_rect[i] = r;
        lv_obj_set_pos(s_h_beam_box[i], r.x, r.y);
        lv_obj_set_size(s_h_beam_box[i], r.w, r.h);
        lv_obj_set_pos(s_h_beam[i], PR_CX - HOME_BEAM_R1 - r.x,
                       PR_CY - HOME_BEAM_R1 - r.y);
        moved = true;
    }
    if (moved) {
        lv_obj_update_layout(s_page[PAGE_HOME]);
    }
    for (unsigned i = 0; i < HOME_BEAM_BANDS; i++) {
        if (!s_h_beam[i]) continue;
        /* lv_arc angles run from 3 o'clock; pharos bearings run from 12.
         * Ninety degrees between two conventions is the single easiest
         * mistake to make on this panel and it has been made twice. */
        /* Each span is centred on the same bearing and differs only in how
         * wide it is, so they nest and the overlap is what makes the core
         * bright. */
        const int w = (int)ph_beam_width(k_beam_deg[i], from, to, t_ms);
        int a0 = (deg - 90 - w / 2) % 360;
        if (a0 < 0) a0 += 360;
        arc_move(s_h_beam[i], a0, w);
    }
}

static void beam_sweep_cb(void *obj, int32_t v)
{
    (void)obj;
    if (s_h_beam_at < 0 || s_h_beam_from < 0 || s_h_beam_n == 0) return;
    beam_place((unsigned)s_h_beam_from, (unsigned)s_h_beam_at, s_h_beam_n,
               (uint32_t)v);
}

/* The dot of the watch that has just been handed the radio grows as the beam
 * reaches it, a little past its size and back. */
static void dot_pop_cb(void *obj, int32_t v)
{
    (void)obj;
    s_h_dot_px = (int)v;
    if (s_h_beam_at >= 0 && s_h_beam_at < PHAROS_HUD_HOME_MAX &&
        s_h_dot[s_h_beam_at]) {
        lv_obj_set_size(s_h_dot[s_h_beam_at], v, v);
    }
}

static void ping_cb(void *obj, int32_t v)
{
    if (s_h_beam_at < 0 || s_h_beam_at >= PHAROS_HUD_HOME_MAX) return;
    lv_obj_t *d = s_h_dot[s_h_beam_at];
    if (!d) return;
    /* Not while the beam is in transit: the ring would leave a dot the beam
     * has not reached yet. */
    const bool moving = lv_anim_get(obj, beam_sweep_cb) != NULL ||
                        (s_fx_off & PHAROS_HUD_FX_PING) != 0u;
    const lv_opa_t opa = moving ? 0 : (lv_opa_t)ph_ping_opa((uint32_t)v);
    const int32_t pad = moving ? 0 : (int32_t)ph_ping_pad((uint32_t)v);
    if (lv_obj_get_style_outline_opa(d, LV_PART_MAIN) != opa) {
        lv_obj_set_style_outline_opa(d, opa, 0);
    }
    if (lv_obj_get_style_outline_pad(d, LV_PART_MAIN) != pad) {
        lv_obj_set_style_outline_pad(d, pad, 0);
    }
}

static void ping_start(lv_obj_t *page)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, page);
    lv_anim_set_exec_cb(&a, ping_cb);
    lv_anim_set_values(&a, 0, (int32_t)PH_PING_MS);
    lv_anim_set_duration(&a, PH_PING_MS);
    lv_anim_set_repeat_delay(&a, PH_PING_REST_MS);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}

/* Aim the beam at watch `to`. With somewhere to come from it sweeps there;
 * with nowhere (first paint, a rebuilt face, a ring that changed size) it is
 * simply put there, at rest. */
static void beam_aim(lv_obj_t *page, int from, int to, unsigned n)
{
    lv_anim_delete(page, beam_sweep_cb);
    lv_anim_delete(page, dot_pop_cb);
    if (from < 0 || from == to || (unsigned)from >= n ||
        (s_fx_off & PHAROS_HUD_FX_SWEEP) != 0u) {
        s_h_beam_from = to;
        s_h_dot_px = HOME_DOT_LIVE_PX;
        beam_place((unsigned)to, (unsigned)to, n, 0);
        return;
    }
    s_h_beam_from = from;
    s_h_beam_tick = lv_tick_get();
    s_h_beam_swept = true;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, page);
    lv_anim_set_exec_cb(&a, beam_sweep_cb);
    /* Linear in time: ph_beam_deg() does the easing itself, and is the
     * function the host suite holds to the dots. */
    lv_anim_set_values(&a, 0, (int32_t)PH_BEAM_SWEEP_MS);
    lv_anim_set_duration(&a, PH_BEAM_SWEEP_MS);
    lv_anim_start(&a);

    if (s_fx_off & PHAROS_HUD_FX_POP) {
        s_h_dot_px = HOME_DOT_LIVE_PX;
        return;
    }
    lv_anim_init(&a);
    lv_anim_set_var(&a, page);
    lv_anim_set_exec_cb(&a, dot_pop_cb);
    lv_anim_set_values(&a, HOME_DOT_PX, HOME_DOT_LIVE_PX);
    lv_anim_set_delay(&a, PH_BEAM_SWEEP_MS - 140u);
    lv_anim_set_duration(&a, 300);
    lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
    lv_anim_start(&a);
}

/* ---- pages ------------------------------------------------------------ */

static void zones_mode(bool detail);

/* The keeper springing onto a page - or simply being there, when the page
 * arrives in the dark. A spring is a scaled image redrawn every frame; the
 * dark frame is the one that must be short, and the ones after it must be
 * light. See fade_in(). */
static void page_pop(lv_obj_t *o, int32_t full)
{
    if (!o) return;
    if (s_fx_off & PHAROS_HUD_FX_DIP) {
        keeper_pop(o, full);
        return;
    }
    lv_anim_delete(o, scale_cb);
    if ((int32_t)lv_image_get_scale(o) != full) {
        lv_image_set_scale(o, (uint32_t)full);
    }
    keeper_settle(o);
}

/* THE STORY PAGE HAS TWO SHAPES: A LIST AND A GRID.
 *
 * The quick settings are four tiles in a square (see pharos_hud_tiles). They
 * are the story page's own four cards and the row zones under them, laid out
 * again, rather than a second set of widgets: this device has about 15 KB of
 * internal memory to spare and a page of objects is not a small thing to ask
 * of it. Nothing here runs unless the shape changes, so a page that repaints
 * twenty times a second pays for one comparison. */
#define TILE_W    182
#define TILE_H    114
#define TILE_GAP  10
#define TILE_Y0   10    /* the grid's centre, under the title and its line */
#define STORY_KICK_OY (-13) /* a list row: its kind, above...  */
#define STORY_NAME_OY 9     /* ...its name                      */
/* The columns inside a card are the design system's (pharos_halo.h), which
 * checks on the host that a lens' longest row fits them. */
#define STORY_PAD     PH_LIST_PAD     /* from the card's edge to its text */
#define STORY_AGE_W   PH_LIST_ASIDE_W /* "2m ago", "start", "c11 -75"     */
#define STORY_CHEV_W  PH_LIST_CHEV_W
#define TILE_PAD  16
#define TILE_R    26
_Static_assert(PHAROS_HUD_ROWS == PHAROS_HUD_TILES, "the tiles are the rows");

#define TILE_LIT  56    /* of 255: the fill, over the tile's own colour */
/* The story page's shape: STORY_TILES, or how many rows its list is laid
 * out for. Four is the list as it was built. */
#define STORY_TILES (-1)
static int8_t s_st_shape = PHAROS_HUD_ROWS;
static void row_press(lv_obj_t *card, bool on);

/* A SHORT LIST SITS IN THE MIDDLE OF THE GLASS.
 *
 * A list of one finding was drawn in the first of four slots, at the top,
 * with the lower half of the panel empty under it: the page looked as if
 * the rest had failed to load. A list that is all on one page is laid out
 * for the rows it has - one row across the middle, two either side of it,
 * three about it - and each row takes the width the circle has there. A
 * list that runs to a second page keeps its four slots, so a row does not
 * move when the page turns.
 *
 * The row zones move with the cards, and a zone with no row is hidden: left
 * where it was built it would lie over the rows that moved and answer for
 * them. */
/* A row that was a label and its value becomes an ordinary row again: its
 * name scrolls when it is long, as a name does, in the colour of a line
 * that is read, and the value's own label is put away. The caller sizes and
 * places the name. */
static void story_unpair(unsigned i)
{
    lv_obj_t *const name = s_st_name[i];
    show(s_st_val[i], false);
    if (name && lv_label_get_long_mode(name) != LV_LABEL_LONG_SCROLL_CIRCULAR) {
        lv_label_set_long_mode(name, LV_LABEL_LONG_SCROLL_CIRCULAR);
    }
    set_fg(name, C_TEXT);
    s_st_pair_label[i][0] = '\0';
    s_st_pair_value[i][0] = '\0';
}

/* Two lines, or one in the middle: a row of the list as it always was. */
static void story_row_lines(unsigned i, int8_t mode)
{
    if (s_st_row[i].mode == mode) return;
    lv_obj_t *const name = s_st_name[i];
    if (s_st_row[i].mode == ST_ROW_PAIR) {
        const lv_font_t *const f = font_of(PS_TYPE_BODY);
        story_unpair(i);
        if (lv_obj_get_style_text_font(name, LV_PART_MAIN) != f) {
            lv_obj_set_style_text_font(name, f, 0);
        }
        lv_obj_set_size(name, s_st_txt_w[i], lv_font_get_line_height(f));
    }
    s_st_row[i].mode = mode;
    lv_obj_align(name, LV_ALIGN_LEFT_MID, STORY_PAD + s_st_in[i],
                 mode == ST_ROW_SOLO ? 0 : STORY_NAME_OY);
}

static int16_t story_text_w(const char *s, ps_type_t t)
{
    lv_point_t sz;
    lv_text_get_size(&sz, s, font_of(t), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return (int16_t)sz.x;
}

/* A LABEL AT THE LEFT, ITS VALUE LARGE AT THE RIGHT EDGE.
 *
 * What a detector measured, or what a setting is set to. How the two share
 * the line is the design system's rule (ph_pair_fit), given the widths as
 * these faces draw them. Nothing is measured, and nothing is written, on a
 * paint that says what the last one said: a row of readings is repainted
 * twenty times a second and changes about once.
 *
 * `column` is the room the two have between them and `edge` is how far the
 * value stops from the card's right edge - further on a page with chevrons,
 * so that every value on the page ends in one place. */
static void story_pair(unsigned i, const char *label, const char *value,
                       int16_t column, int16_t edge, uint32_t rgb)
{
    lv_obj_t *const lab = s_st_name[i], *const val = s_st_val[i];
    if (!lab || !val) return;
    const bool fresh = (s_st_row[i].mode != ST_ROW_PAIR);
    const bool new_label = fresh || strcmp(s_st_pair_label[i], label) != 0;
    const bool new_value = fresh || strcmp(s_st_pair_value[i], value) != 0;
    if (new_label || new_value || s_st_row[i].column != column ||
        s_st_row[i].edge != edge) {
        const int16_t lw[2] = { story_text_w(label, PS_TYPE_BODY),
                                story_text_w(label, PS_TYPE_LABEL) };
        const int16_t vw[2] = { story_text_w(value, PS_TYPE_TITLE),
                                story_text_w(value, PS_TYPE_BODY) };
        ph_pair_fit_t fit;
        ph_pair_fit(column, lw, vw, &fit);
        const lv_font_t *const lf = font_of(fit.label_type);
        const lv_font_t *const vf = font_of(fit.value_type);

        if (fresh) {
            /* A caption is ours and is shortened with dots if it must be;
             * it never crawls across the card the way a name may. */
            if (lv_label_get_long_mode(lab) != LV_LABEL_LONG_DOT) {
                lv_label_set_long_mode(lab, LV_LABEL_LONG_DOT);
            }
            lv_obj_align(lab, LV_ALIGN_LEFT_MID, STORY_PAD + s_st_in[i], 0);
            show(val, true);
        }
        if (fresh || s_st_row[i].label_ty != (int8_t)fit.label_type ||
            s_st_row[i].label_w != fit.label_w) {
            if (lv_obj_get_style_text_font(lab, LV_PART_MAIN) != lf) {
                lv_obj_set_style_text_font(lab, lf, 0);
            }
            /* Both ways, always: a label free to grow downwards wraps
             * instead of shortening (see the build of these labels). */
            lv_obj_set_size(lab, fit.label_w, lv_font_get_line_height(lf));
        }
        if (new_label) {
            lv_label_set_text(lab, label);
            snprintf(s_st_pair_label[i], sizeof s_st_pair_label[i], "%s", label);
        }
        if (fresh || s_st_row[i].value_ty != (int8_t)fit.value_type ||
            s_st_row[i].value_w != fit.value_w) {
            if (lv_obj_get_style_text_font(val, LV_PART_MAIN) != vf) {
                lv_obj_set_style_text_font(val, vf, 0);
            }
            lv_obj_set_size(val, fit.value_w, lv_font_get_line_height(vf));
        }
        if (fresh || s_st_row[i].edge != edge) {
            lv_obj_align(val, LV_ALIGN_RIGHT_MID, -(edge + s_st_in[i]), 0);
        }
        if (new_value) {
            lv_label_set_text(val, value);
            snprintf(s_st_pair_value[i], sizeof s_st_pair_value[i], "%s", value);
        }
        s_st_row[i].mode = ST_ROW_PAIR;
        s_st_row[i].label_ty = (int8_t)fit.label_type;
        s_st_row[i].value_ty = (int8_t)fit.value_type;
        s_st_row[i].label_w = fit.label_w;
        s_st_row[i].value_w = fit.value_w;
        s_st_row[i].column = column;
        s_st_row[i].edge = edge;
    }
    /* WHITE IS WHAT IS READ; ITS CAPTION IS SOFTER.
     *
     * On every other row of these cards the white line is the content: a
     * name, a sentence. Here the content is the value, so the label beside
     * it is set in the colour of supporting text - otherwise two white
     * phrases a few pixels apart read as one ("Battery on screen when
     * low"). Every paint, so a change of theme is followed. */
    set_fg(lab, C_DIM);
    set_fg(val, rgb);
}

static void story_layout(int shape)
{
    if (shape != STORY_TILES && (shape < 1 || shape > PHAROS_HUD_ROWS)) {
        shape = PHAROS_HUD_ROWS;
    }
    if (s_st_shape == shape || !s_st_card[0]) return;
    s_st_shape = (int8_t)shape;
    const bool tiles = (shape == STORY_TILES);
    const unsigned n = tiles ? PHAROS_HUD_ROWS : (unsigned)shape;
    const int inner = TILE_W - 2 * TILE_PAD;
    for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) {
        lv_obj_t *const card = s_st_card[i];
        row_press(card, false);
        show(s_zone_row[i], s_zones_detail == 1 && i < n);
        /* Whatever the row was, it is laid out afresh as two lines; the
         * painter makes it one line, or a label and its value, again. */
        story_unpair(i);
        s_st_row[i].mode = ST_ROW_TWO;
        if (tiles) {
            const int dx = ((i & 1u) ? 1 : -1) * (TILE_W + TILE_GAP) / 2;
            const int dy = TILE_Y0 + ((i >> 1) ? 1 : -1) * (TILE_H + TILE_GAP) / 2;
            lv_obj_set_size(card, TILE_W, TILE_H);
            lv_obj_align(card, LV_ALIGN_CENTER, dx, dy);
            lv_obj_set_style_radius(card, TILE_R, 0);
            /* The bar becomes the fill: it is sized by pharos_hud_tiles. */
            lv_obj_set_style_radius(s_st_bar[i], TILE_R, 0);
            /* Laid over the tile, not painted instead of it: the tile's own
             * colour shows through the fill. */
            lv_obj_set_style_bg_opa(s_st_bar[i], TILE_LIT, 0);
            lv_obj_set_size(s_st_bar[i], TILE_W, TILE_H);
            lv_obj_align(s_st_bar[i], LV_ALIGN_LEFT_MID, 0, 0);

            lv_obj_set_width(s_st_kick[i], inner);
            lv_obj_align(s_st_kick[i], LV_ALIGN_TOP_LEFT, TILE_PAD, 15);
            lv_obj_set_style_text_font(s_st_name[i], font_of(PS_TYPE_TITLE), 0);
            lv_obj_set_size(s_st_name[i], inner,
                            lv_font_get_line_height(font_of(PS_TYPE_TITLE)));
            lv_obj_align(s_st_name[i], LV_ALIGN_TOP_LEFT, TILE_PAD, 37);
            /* A tile places its value itself: no list rule moves it. */
            s_st_in[i] = 0;
            lv_obj_set_width(s_st_age[i], inner);
            lv_obj_set_style_text_align(s_st_age[i], LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_align(s_st_age[i], LV_ALIGN_BOTTOM_LEFT, TILE_PAD, -15);
            show(s_st_chev[i], false);

            lv_obj_set_size(s_zone_row[i], TILE_W + TILE_GAP, TILE_H + TILE_GAP);
            lv_obj_align(s_zone_row[i], LV_ALIGN_CENTER, dx, dy);
        } else {
            /* A slot past the end of a short list keeps its place in the
             * full stack: it is hidden, and has to be somewhere. */
            const bool used = (i < n);
            const int dy = used ? row_dy_n(i, n) : row_dy_n(i, PHAROS_HUD_ROWS);
            const int w = used ? row_w_n(i, n) : row_w(i);
            /* THE CARDS FOLLOW THE GLASS; WHAT IS IN THEM DOES NOT.
             *
             * A wider card with its text at its own edge starts that text
             * thirty pixels left of the row above, and a list whose lines
             * start in two places reads as two lists. Every row's bar, text
             * and chevron sit where the narrowest row's would: the card
             * grows outwards past them. */
            const int wmin = used ? row_w_n(0, n) : w;
            const int in = (w - wmin) / 2;
            /* The same sums as ph_list_text_w(), which the host suite holds
             * a lens' longest row against. */
            s_st_txt_w[i] = (int16_t)(wmin - STORY_PAD - STORY_AGE_W - STORY_CHEV_W - 16);
            /* A fact has no age and no chevron: its text starts in the
             * shared column and may run on to its own card's edge. */
            s_st_full_w[i] = (int16_t)(wmin + in - STORY_PAD - 14);
            /* The name goes back under its kicker; the painter lifts it to
             * the middle again for a row that has none. */
            s_st_in[i] = (int16_t)in;
            lv_obj_set_size(card, w, PS_CARD_H);
            lv_obj_align(card, LV_ALIGN_CENTER, 0, dy);
            lv_obj_set_style_radius(card, ROW_R, 0);
            lv_obj_set_style_radius(s_st_bar[i], 3, 0);
            lv_obj_set_style_bg_opa(s_st_bar[i], LV_OPA_COVER, 0);
            /* A tile that was not lit hid it; a row always wears it. */
            show(s_st_bar[i], true);
            lv_obj_set_size(s_st_bar[i], 5, PS_CARD_H - 16);
            lv_obj_align(s_st_bar[i], LV_ALIGN_LEFT_MID, 8 + in, 0);

            lv_obj_set_width(s_st_kick[i], s_st_txt_w[i]);
            lv_obj_align(s_st_kick[i], LV_ALIGN_LEFT_MID, STORY_PAD + in, STORY_KICK_OY);
            lv_obj_set_style_text_font(s_st_name[i], font_of(PS_TYPE_BODY), 0);
            lv_obj_set_size(s_st_name[i], s_st_txt_w[i],
                            lv_font_get_line_height(font_of(PS_TYPE_BODY)));
            lv_obj_align(s_st_name[i], LV_ALIGN_LEFT_MID, STORY_PAD + in, STORY_NAME_OY);
            lv_obj_set_width(s_st_age[i], STORY_AGE_W);
            lv_obj_set_style_text_align(s_st_age[i], LV_TEXT_ALIGN_RIGHT, 0);
            lv_obj_align(s_st_age[i], LV_ALIGN_RIGHT_MID, -(STORY_CHEV_W + 10) - in, 0);
            lv_obj_align(s_st_chev[i], LV_ALIGN_RIGHT_MID, -10 - in, 0);

            lv_obj_set_size(s_zone_row[i], ROW_W_MAX + 12, PS_CARD_H + PS_CARD_GAP);
            lv_obj_align(s_zone_row[i], LV_ALIGN_CENTER, 0, dy);
        }
    }
}

static void page_show(hud_page_t want)
{
    /* No page but the tiles' own may find the row zones laid out as a
     * square. */
    if (want != PAGE_STORY) story_layout(PHAROS_HUD_ROWS);
    if (want == s_current) return;
    for (unsigned i = 0; i < PAGE_N; i++) {
        show(s_page[i], i == (unsigned)want);
    }
    /* The aura belongs to HOME and LIVE. On BROWSE and on a list it would
     * be colour with nothing to say. */
    const bool aura_on = (want == PAGE_HOME || want == PAGE_CARD);
    show(s_aura, aura_on);
    show(s_tell, want != PAGE_SPLASH && want != PAGE_BARS);
    batt_place(want);
    zones_mode(want == PAGE_STORY);
    show(s_zone_start, want == PAGE_BROWSE);
    if (want != PAGE_CARD) show(s_zone_act, false);
    /* The splash's wave runs for as long as the splash is up. Left running
     * behind another page it would go on unpacking a picture nobody sees. */
    if (s_current == PAGE_SPLASH && s_s_keeper) {
        lv_anim_delete(s_s_keeper, splash_step_cb);
    }
    s_current = want;
    /* A whole page takes a third of a second to reach the glass and used to
     * be watched doing it, top to bottom. It is changed in the dark. */
    if (!(s_fx_off & PHAROS_HUD_FX_DIP)) pharos_bsp_dip();

    /* Whichever labels carry this page's meaning. Deliberately few. */
    switch (want) {
    case PAGE_HOME: {
        lv_obj_t *const o[] = { s_h_word, s_h_sub };
        fade_in(o, 2);
        page_pop(s_h_keeper, 256);
        break;
    }
    case PAGE_BROWSE: {
        lv_obj_t *const o[] = { s_b_name, s_b_l1, s_b_l2 };
        fade_in(o, 3);
        break;
    }
    case PAGE_GUIDE: {
        lv_obj_t *const o[] = { s_g_title, s_g_l1, s_g_l2 };
        fade_in(o, 3);
        break;
    }
    case PAGE_STORY: {
        lv_obj_t *const o[] = { s_st_title, s_st_sum };
        fade_in(o, 2);
        page_pop(s_st_keeper, 256);
        break;
    }
    case PAGE_CARD: {
        lv_obj_t *const o[] = { s_c_kicker, s_c_title, s_c_line[0] };
        fade_in(o, 3);
        page_pop(s_c_keeper, 256);
        break;
    }
    default:
        break;
    }
}

/* ---- touch ------------------------------------------------------------ */

static void log_touch(const char *what, unsigned tag)
{
    ESP_LOGI(TAG, "touch: %s %u", what, tag);
}

/* PRESS AND HOLD IS THE WAY OUT, AND UNTIL NOW IT DID NOT EXIST.
 *
 * Only LV_EVENT_CLICKED was ever registered, so PHAROS_NAV_HOME could not be
 * raised by touch at all - it was reachable only from the console. That left
 * no way off a page with the finger, and the two that toggle (the bottom
 * strip swaps LIVE and DETAIL) oscillated forever instead of escaping. A user
 * who opened the ring's settings was simply trapped there.
 *
 * Worse, the guide taught this gesture. Step five said "press and hold to
 * stop and step back out" - a tutorial teaching a control that was never
 * implemented, which is how somebody ends up certain the hardware is broken.
 *
 * LVGL still delivers CLICKED on release after a long press, so the hold sets
 * a flag that the next click consumes; otherwise one gesture would fire two
 * actions - leave the page, then immediately act on whatever it landed on. */
static bool s_long_fired;

/* THE HOLD COUNTS WHERE IT CAN BE SEEN. See ph_hold_head() in pharos_halo.h.
 * Drawn only where a hold does something: not on home, which is already
 * home, and in the tour only on the steps that answer one. */
static lv_obj_t *s_hold; /* one pane over the glass, drawn on by hand */
static bool s_g_hold; /* the tour's step on the glass answers a hold */

static bool hold_means_something(void)
{
    switch (s_current) {
    case PAGE_HOME:
    case PAGE_SPLASH:
    case PAGE_BARS:
        return false;
    case PAGE_GUIDE:
        return s_g_hold;
    default:
        return true;
    }
}

#define HUD_LONG_PRESS_MS 800
static int32_t s_hold_v; /* where the glass is; see ph_hold_head() */
static volatile uint32_t s_hold_since; /* tick it was first drawn at; 0, not */

/* WHILE THE COMETS CLIMB, THE PAGE STANDS STILL. A page repainting under
 * them - the keeper's next frame unpacked, a line of text - took the glass
 * for 70 ms at a time, and that is the stall the eye finds. It is asked by
 * the clock and never for longer than a hold can last, so nothing that goes
 * wrong here can leave a page that has stopped. */
bool pharos_hud_holding(void)
{
    const uint32_t since = s_hold_since;
    return since != 0u && lv_tick_elaps(since) < HUD_LONG_PRESS_MS;
}

static void hold_disc(lv_layer_t *layer, unsigned side, ph_hold_dot_t d)
{
    if (!d.px || !d.opa) return;
    const pr_point_t at = pr_polar(PH_HOLD_R, ph_hold_bearing(side, d.up));
    const int32_t r = d.px / 2;
    const lv_area_t a = { at.x - r, at.y - r, at.x + r - 1, at.y + r - 1 };
    const lv_area_t *c = &layer->_clip_area;
    if (a.x2 < c->x1 || a.x1 > c->x2 || a.y2 < c->y1 || a.y1 > c->y2) return;
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_color = lv_color_mix(lv_color_white(), lv_color_hex(C_ACCENT), d.white);
    dsc.bg_opa = d.opa;
    lv_draw_rect(layer, &dsc, &a);
}

static void hold_paint(lv_event_t *e)
{
    if (s_hold_v <= 0) return;
    lv_layer_t *layer = lv_event_get_layer(e);
    for (unsigned side = 0; side < 2; side++) {
        for (unsigned k = 0; k < PH_HOLD_SIDE; k++) {
            hold_disc(layer, side, ph_hold_rest(k, (int)s_hold_v));
        }
        ph_hold_dot_t halo = ph_hold_bead(0, (int)s_hold_v);
        halo.px = PH_HOLD_HALO_PX;
        halo.opa = (uint8_t)(halo.opa / 3u);
        halo.white = 0;
        hold_disc(layer, side, halo);
        for (unsigned j = PH_HOLD_BEADS; j-- > 0;) { /* the head on top */
            hold_disc(layer, side, ph_hold_bead(j, (int)s_hold_v));
        }
    }
}

/* Repaint the rim between two heights, in short stretches: the box round a
 * long one is mostly page. */
static void hold_dirty(float lo, float hi)
{
    const float step = 12.0f;
    const int32_t m = PH_HOLD_HALO_PX / 2 + 2;
    if (lo < 0.0f) lo = 0.0f;
    if (hi > PH_HOLD_SPAN_DEG) hi = PH_HOLD_SPAN_DEG;
    for (unsigned side = 0; side < 2; side++) {
        for (float a = lo; a <= hi; a += step) {
            const float b = (a + step < hi) ? a + step : hi;
            const pr_point_t p = pr_polar(PH_HOLD_R, ph_hold_bearing(side, a));
            const pr_point_t q = pr_polar(PH_HOLD_R, ph_hold_bearing(side, b));
            const lv_area_t box = { LV_MIN(p.x, q.x) - m, LV_MIN(p.y, q.y) - m,
                                    LV_MAX(p.x, q.x) + m, LV_MAX(p.y, q.y) + m };
            lv_obj_invalidate_area(s_hold, &box);
        }
    }
}

static void hold_draw_cb(void *o, int32_t v)
{
    (void)o;
    if (!s_hold) return;
    if (v > 0 && !hold_means_something()) v = 0; /* the page went home under it */
    if (v == s_hold_v) return;
    /* How evenly it was drawn, said once it is there: the only way to know
     * whether it is smooth without somebody's eye on the glass. */
    static uint32_t s_n, s_worst, s_t, s_t0;
    const uint32_t t = lv_tick_get();
    if (s_hold_v <= 0) {
        s_n = 0; s_worst = 0; s_t0 = t;
        if (s_toast) show(s_toast, false); /* it sits where the comets start */
    } else if (t - s_t > s_worst) {
        s_worst = t - s_t;
    }
    s_n++;
    s_t = t;
    if (v == PH_HOLD_FULL) {
        ESP_LOGI(TAG, "hold: %u frames in %u ms, longest %u ms", (unsigned)s_n,
                 (unsigned)(t - s_t0), (unsigned)s_worst);
    }
    if (v > 0 && s_hold_v <= 0) s_hold_since = t;
    if (v <= 0) s_hold_since = 0;
    const float was = ph_hold_head((int)s_hold_v), now = ph_hold_head((int)v);
    s_hold_v = v;
    if (v <= 0) hold_dirty(0.0f, was);
    else        hold_dirty(LV_MIN(was, now) - PH_HOLD_TAIL_DEG, LV_MAX(was, now));
}

static void hold_play(int32_t to, uint32_t delay, uint32_t ms, lv_anim_path_cb_t path)
{
    lv_anim_delete(s_hold, hold_draw_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_hold);
    lv_anim_set_exec_cb(&a, hold_draw_cb);
    lv_anim_set_values(&a, s_hold_v, to);
    lv_anim_set_delay(&a, delay);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, path);
    lv_anim_start(&a);
}

/* Let go before the end: they fall back the way they came. */
static void hold_cancel(void)
{
    if (!s_hold) return;
    if (s_hold_v <= 0) {
        lv_anim_delete(s_hold, hold_draw_cb); /* it had not begun */
        return;
    }
    hold_play(0, 0, 80u + (uint32_t)s_hold_v * PH_HOLD_BACK_MS / PH_HOLD_FULL,
              lv_anim_path_ease_in);
}

/* The hold fired: the page is about to change, and the ring goes with it. */
static void hold_finish(void)
{
    if (!s_hold) return;
    lv_anim_delete(s_hold, hold_draw_cb);
    hold_draw_cb(NULL, 0);
}

static void hold_begin(void);

/* The pressed look, for whichever control the finger is actually on. Only
 * the START pill has a drawn body to light; everywhere else the zone is
 * invisible and there is nothing to show, which is correct - a quadrant of
 * the screen is not a button and must not flash like one. */
/* A ROW ANSWERS THE FINGER BEFORE IT ANSWERS THE TAP.
 *
 * The rows are the one place on this glass where the thing under the finger
 * IS a drawn object, and they said nothing until the page behind them had
 * been built and shown - a tenth of a second on a quick page, most of a
 * second when the tap starts a detector. A row that lights the instant it is
 * touched is what tells the hand it found the row.
 *
 * The lit colour is the card's own, lifted towards white, so a tinted
 * finding stays the colour of its verdict. It is worn as the card's PRESSED
 * state rather than written over its colour: the page repaints twenty times
 * a second and would put the old colour straight back (see set_bg). */
#define HUD_PRESS_LIFT 44 /* of 255 towards white */

static lv_obj_t *row_card(const lv_obj_t *zone)
{
    for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) {
        if (zone != s_zone_row[i]) continue;
        /* A row the press leaves where it is has no card to light. */
        if (s_current == PAGE_STORY && !s_st_still[i]) return s_st_card[i];
        return NULL;
    }
    return NULL;
}

static void row_press(lv_obj_t *card, bool on)
{
    if (!card) return;
    if (!on) {
        if (lv_obj_has_state(card, LV_STATE_PRESSED)) {
            lv_obj_remove_state(card, LV_STATE_PRESSED);
        }
        return;
    }
    if (lv_obj_has_flag(card, LV_OBJ_FLAG_HIDDEN) ||
        lv_obj_has_state(card, LV_STATE_PRESSED)) {
        return;
    }
    const lv_color_t base = lv_obj_get_style_bg_color(card, LV_PART_MAIN);
    lv_obj_set_style_bg_color(card,
                              lv_color_mix(lv_color_white(), base, HUD_PRESS_LIFT),
                              LV_STATE_PRESSED);
    lv_obj_add_state(card, LV_STATE_PRESSED);
}

/* Every row, not only the one the press began on: the page may have changed
 * under the finger, and no card may be left lit. */
static void rows_unpress(void)
{
    for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) {
        row_press(s_st_card[i], false);
    }
}

static void press_event(lv_event_t *e)
{
    /* A hold whose release never came (the finger was swiped away, or the
     * page changed under it) must not eat this press. */
    s_long_fired = false;
    hold_begin();
    if (s_b_go && !lv_obj_has_flag(s_b_go, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_set_style_bg_opa(s_b_go, 180, 0);
    }
    /* A TILE DOES NOT LIGHT UNDER THE FINGER. A ROW DOES.
     *
     * A row that is touched opens a page, and that page is drawn in the
     * dark: the lit row is the only thing redrawn while the light is on. A
     * tile stays where it is. Lighting it meant three redraws of the same
     * 182 x 114 in a tenth of a second - lit, unlit, then the new setting -
     * and this panel is written a strip at a time with nothing to hold a
     * strip back until the scan has passed: each redraw is on the glass for
     * a frame or two as old and new strips with a line between them. Three
     * of those in a row is what the owner saw as glitch lines across the
     * tile on every tap (2026-12-04; the drawing itself, captured from the
     * device, was clean). The setting changing under the finger is the
     * tile's answer, and since a touch is acted on at once it is there in
     * about 25 ms: one redraw, not three. */
    if (s_current == PAGE_STORY && s_st_shape == STORY_TILES) return;
    row_press(row_card(lv_event_get_target_obj(e)), true);
}

static void release_event(lv_event_t *e)
{
    (void)e;
    hold_cancel();
    if (s_b_go) {
        lv_obj_set_style_bg_opa(s_b_go, LV_OPA_COVER, 0);
    }
    rows_unpress();
}

static void long_event(lv_event_t *e)
{
    (void)e;
    s_long_fired = true;
    hold_finish();
    log_touch("hold", (unsigned)PHAROS_NAV_HOME);
    if (s_nav_cb) s_nav_cb(PHAROS_NAV_HOME);
}

/* THE RING'S TOP DOTS WERE UNTOUCHABLE.
 *
 * The zones cover the sides to 150 px from the centre, the middle and the
 * bottom strip - and the dots at the top of the ring sit at r=178, above all
 * of them, so a finger on a red dot up there pressed the screen itself, which
 * nobody was listening to. The screen now listens too, for the dot test
 * only. */
#define HUD_NAV_DOTS_ONLY 0xFFu

static void nav_event(lv_event_t *e)
{
    if (s_long_fired) { s_long_fired = false; return; }
    const unsigned which = (unsigned)(uintptr_t)lv_event_get_user_data(e);
    log_touch("nav", which);
    if (!s_nav_cb) return;

    /* On HOME a press near a dot means that watch, not "next". The hit test
     * lives here because the ring's geometry is the HUD's; asking the UI
     * layer to reach into LVGL for a touch point would put the coordinate
     * system in two places and they would drift. */
    if (s_current == PAGE_HOME && s_home_cb) {
        lv_indev_t *indev = lv_indev_active();
        if (indev) {
            lv_point_t p;
            lv_indev_get_point(indev, &p);
            /* THE DOTS ARE STATUS, NOT BUTTONS. They sit inside the two
             * edge zones, so a tap meant as "next place" landed on a dot
             * about half the time, opened that raw detector and paused all
             * the others - with only a log line to say so. Detectors are
             * opened by name from their place's sheet. (Found in the
             * 2026-12-01 interface review; pharos_hud_home_hit stays for
             * the console and the tests.) */
            if (pr_radius_of((int16_t)p.x, (int16_t)p.y) < PR_CORE_R) {
                s_home_cb(PHAROS_HUD_HOME_CORE); return;
            }
        }
    }
    /* A tap that landed on bare glass outside every zone: only the dot test
     * above applies, nothing else means anything there. */
    if (which == HUD_NAV_DOTS_ONLY) {
        /* ...except on a card, whose keeper stands higher than the middle
         * zone reaches. The hint says "tap me", and a tap on its head was
         * a tap on nothing. */
        if (s_current == PAGE_CARD) s_nav_cb(PHAROS_NAV_SELECT);
        return;
    }
    s_nav_cb((pharos_nav_t)which);
}


static void gesture_event(lv_event_t *e)
{
    (void)e;
    lv_indev_t *indev = lv_indev_active();
    if (!indev || !s_nav_cb) return;
    const lv_dir_t d = lv_indev_get_gesture_dir(indev);
    /* The finger travels LEFT to bring the NEXT page in from the right. */
    pharos_nav_t n;
    switch (d) {
    case LV_DIR_LEFT:   n = PHAROS_NAV_SWIPE_NEXT; break;
    case LV_DIR_RIGHT:  n = PHAROS_NAV_SWIPE_PREV; break;
    /* Down pulls the quick settings in from the top, like a phone's shade;
     * up puts them away. */
    case LV_DIR_BOTTOM: n = PHAROS_NAV_PULL_DOWN; break;
    case LV_DIR_TOP:    n = PHAROS_NAV_PUSH_UP; break;
    default: return;
    }
    log_touch("swipe", (unsigned)n);
    /* A swipe that began on a row lit it. It is not a press on that row any
     * more, and the page under the finger is about to be another one. */
    rows_unpress();
    hold_cancel();
    s_nav_cb(n);
    /* Without this the release after a swipe ALSO lands as a tap on
     * whichever zone the finger lifted from: one gesture, two actions. */
    lv_indev_wait_release(indev);
}

static void row_event(lv_event_t *e)
{
    if (s_long_fired) { s_long_fired = false; return; }
    const unsigned row = (unsigned)(uintptr_t)lv_event_get_user_data(e);
    log_touch("row", row);
    if (s_row_cb) s_row_cb(row);
}

static lv_obj_t *mk_zone(lv_obj_t *parent, int w, int h, int dx, int dy,
                         lv_event_cb_t cb, unsigned tag)
{
    lv_obj_t *z = lv_obj_create(parent);
    lv_obj_remove_style_all(z);
    lv_obj_remove_flag(z, LV_OBJ_FLAG_SCROLLABLE); /* lesson 1 */
    lv_obj_set_scrollbar_mode(z, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_size(z, w, h);
    lv_obj_align(z, LV_ALIGN_CENTER, dx, dy);
    lv_obj_add_flag(z, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(z, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(z, cb, LV_EVENT_CLICKED, (void *)(uintptr_t)tag);
    /* ACKNOWLEDGE THE TOUCH THE INSTANT IT LANDS.
     *
     * Nothing on this glass reacted to a finger until the action completed,
     * and starting a lens tears down and restarts the radio - so the gap
     * between pressing and seeing anything was long enough to be read as
     * "it did not register", which is what makes somebody press again, and
     * hold longer, and trip the long press. Feedback is not decoration
     * here; it is what stops the operator fighting the device. */
    lv_obj_add_event_cb(z, press_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(z, release_event, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(z, release_event, LV_EVENT_PRESS_LOST, NULL);
    /* Every zone is also a way out. Whichever one the finger happens to be
     * over, holding it means "back" - so escaping never depends on having
     * found the right part of the glass first. */
    lv_obj_add_event_cb(z, long_event, LV_EVENT_LONG_PRESSED, NULL);
    return z;
}

static void zones_mode(bool detail)
{
    const int want = detail ? 1 : 0;
    if (s_zones_detail == want) return;
    s_zones_detail = want;
    for (unsigned i = 0; i < 4; i++) show(s_zone_main[i], !detail);
    for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) show(s_zone_row[i], detail);
    for (unsigned i = 0; i < 2; i++) show(s_zone_page[i], detail);
    /* The START target is owned by page_show, which knows whether BROWSE is
     * up; zones_mode only knows detail-or-not and would clobber it. */
}

/* ---- build ------------------------------------------------------------ */

/* HOW LONG A PRESS HAS TO BE BEFORE IT MEANS "BACK".
 *
 * LVGL ships 400 ms, and every zone on this device treats a long press as
 * back - so any tap held a fraction too long did not do the thing it was
 * aimed at, it left the page. Four hundred milliseconds is a short press.
 * A deliberate, aimed press on a small round screen held one-handed is
 * routinely longer than that, and so is any press by somebody who is not
 * sure the device heard them - which, because the previous press had
 * silently gone back, was everybody.
 *
 * That is the "the button doesn't work" report, and it is not the button:
 * the button was fine and the gesture underneath it was eating the press.
 *
 * 800 ms is long enough that holding is clearly deliberate and short enough
 * that nobody waits for it. */

static void hold_begin(void)
{
    if (!s_hold || !hold_means_something()) return;
    if (s_hold_v) hold_draw_cb(NULL, 0); /* the last one, still falling */
    hold_play(PH_HOLD_FULL, PH_HOLD_QUIET_MS, HUD_LONG_PRESS_MS - PH_HOLD_QUIET_MS,
              lv_anim_path_linear);
}

/* For the bench: a press cannot be made from the console, and the ring has
 * to be looked at. A height stays there; below zero plays a hold let go at
 * the last moment. Not on home, where a finger does not draw it either. */
void pharos_hud_hold_show(int v)
{
    if (!s_hold) return;
    hold_finish();
    if (v >= 0) {
        hold_draw_cb(NULL, v > PH_HOLD_FULL ? PH_HOLD_FULL : v);
        return;
    }
    if (!hold_means_something()) return;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_hold);
    lv_anim_set_exec_cb(&a, hold_draw_cb);
    lv_anim_set_values(&a, 0, PH_HOLD_FULL);
    lv_anim_set_duration(&a, HUD_LONG_PRESS_MS - PH_HOLD_QUIET_MS);
    lv_anim_set_reverse_duration(&a, 80u + PH_HOLD_BACK_MS);
    lv_anim_start(&a);
}

static void long_press_time_apply(void)
{
    for (lv_indev_t *d = lv_indev_get_next(NULL); d; d = lv_indev_get_next(d)) {
        lv_indev_set_long_press_time(d, HUD_LONG_PRESS_MS);
    }
}

/* COLD PAGES LIVE IN PSRAM.
 *
 * The face cost 68 KB of internal RAM - every page built up front, each
 * widget and style a small malloc, and on this chip every malloc under
 * CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL lands in the internal heap the Wi-Fi
 * driver restarts from on every lens switch. It left 19 KB in 9 KB crumbs and
 * the radio stopped starting within thirty seconds of boot, while the glass
 * looked perfect (2026-11-30).
 *
 * Every page is built with the external-memory threshold dropped to almost
 * nothing, so its objects and styles go to PSRAM. Only the chrome built
 * before the pages (aura, page containers, tell, pager, battery) and the
 * touch zones after them stay internal. Measured on the glass: the face went
 * from 68 KB of internal RAM to 20 KB, internal free from 2 KB to 56 KB, and
 * frames missed on home and live stayed at 1% or under. */
static void cold_begin(void)
{
    heap_caps_malloc_extmem_enable(16);
}

static void cold_end(void)
{
    heap_caps_malloc_extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL);
}

bool pharos_hud_create(void)
{
    if (s_built) return true;
    lv_obj_t *scr = lv_screen_active();
    if (!scr) return false;
    /* What the face costs in the RAM the radio needs. Logged, because the
     * one way this device has ever been broken by its own screen is the
     * widget tree eating the Wi-Fi driver's receive buffers - silently. */
    const size_t s_int_before =
        heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);

    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE); /* lesson 1 */
    lv_obj_set_scrollbar_mode(scr, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_bg_color(scr, lv_color_hex(PS_VOID), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_pad_all(scr, 0, LV_PART_MAIN);

    /* The aura sits under every page, built first so it composites beneath. */
    aura_build(scr);
    show(s_aura, false);

    for (unsigned i = 0; i < PAGE_N; i++) {
        s_page[i] = mk_box(scr);
        lv_obj_set_size(s_page[i], PR_W, PR_H);
        lv_obj_center(s_page[i]);
        lv_obj_add_flag(s_page[i], LV_OBJ_FLAG_HIDDEN);
    }

    /* The permanent receive-only tell, on the rim where it is always true.
     * Green, small, and never animated - it is a fact, not an alert. */
    /* CHARGE, ON THE RIM, OUTSIDE EVERYTHING ELSE.
     *
     * A handheld that goes flat mid-sweep with no warning is a tool nobody
     * trusts, and until now the only way to ask was over the console - which
     * is exactly where somebody holding the device is not looking.
     *
     * It sits at r=220, outside the score arc's 206 and the browse rim's 212,
     * so it cannot collide with any page's content, and it spans only the 60
     * degrees at the top where no page draws. Persistent chrome, like the
     * receive-only pip at the bottom: present on every page, owned by none. */
    /* AND INSIDE A BOX NO BIGGER THAN THOSE 60 DEGREES.
     *
     * Three pixels of arc across the top of the glass were the dearest thing
     * on every page: 33 to 37 ms of each full redraw, measured on the board,
     * against 47 for painting the whole panel black. An arc is drawn by
     * masking every row of the circle it is part of (see s_h_beam_box), and
     * these two belong to a circle 446 px across. Clipped to the strip they
     * occupy they are paid for as that strip. */
    {
        const int r1 = BATT_R / 2;
        const pr_rect_t b = pr_sector_box((int16_t)(r1 - BATT_W_), (int16_t)r1,
                                          330.0f, 60.0f, BATT_W_ + 2);
        lv_obj_t *box = mk_box(scr);
        lv_obj_set_pos(box, b.x, b.y);
        lv_obj_set_size(box, b.w, b.h);
        s_batt_track = mk_arc(box, BATT_R, BATT_W_, C_TRACK, 100, 240, 60);
        s_batt_fill  = mk_arc(box, BATT_R, BATT_W_, C_DIM,   100, 240, 60);
        lv_obj_set_align(s_batt_track, LV_ALIGN_TOP_LEFT);
        lv_obj_set_align(s_batt_fill, LV_ALIGN_TOP_LEFT);
        lv_obj_set_pos(s_batt_track, PR_CX - r1 - b.x, PR_CY - r1 - b.y);
        lv_obj_set_pos(s_batt_fill, PR_CX - r1 - b.x, PR_CY - r1 - b.y);
    }
    lv_obj_set_style_arc_rounded(s_batt_track, true, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(s_batt_fill, true, LV_PART_INDICATOR);
    show(s_batt_track, false);
    show(s_batt_fill, false);

    /* The reading, in the clear band inside the ring. Small, dim, and silent
     * unless the mode asks or the charge is worth mentioning - see
     * pharos_batt_mode_t. An explicit width because an auto-sized label
     * aligned by its centre grows symmetrically, which is how the first
     * version of this ran over its own arc. */
    s_batt_txt = mk_label(scr, PS_TYPE_MICRO, C_DIM, 0, PS_Y_BATT_HOME, "");
    lv_obj_set_width(s_batt_txt, 120);
    lv_obj_set_style_text_align(s_batt_txt, LV_TEXT_ALIGN_CENTER, 0);
    show(s_batt_txt, false);

    for (unsigned i = 0; i < PAGER_N; i++) {
        const int dx = ((int)i - (PAGER_N / 2)) * PAGER_DX;
        s_pg[i] = mk_surface(scr, 6, 6, dx, PS_Y_TELL, C_DIMMER, LV_OPA_COVER,
                             LV_RADIUS_CIRCLE);
        show(s_pg[i], false);
    }
    s_tell = mk_surface(scr, 10, 10, 0, PS_Y_TELL, PS_GOOD, LV_OPA_COVER,
                        LV_RADIUS_CIRCLE);
    show(s_tell, false);

    /* SWIPES. A sideways swipe anywhere is the same as tapping that side -
     * the one gesture every phone owner already knows. Delivered to the
     * screen because every zone bubbles gestures up to it. */
    lv_obj_add_event_cb(scr, gesture_event, LV_EVENT_GESTURE, NULL);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, nav_event, LV_EVENT_CLICKED,
                        (void *)(uintptr_t)HUD_NAV_DOTS_ONLY);
    /* "Hold anywhere" includes the glass between the zones. */
    lv_obj_add_event_cb(scr, press_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(scr, release_event, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(scr, release_event, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(scr, long_event, LV_EVENT_LONG_PRESSED, NULL);

    /* THE ONE THING ON THE GLASS THAT NEVER STOPS MOVING.
     *
     * "Is it frozen?" was a real question asked of the old face, because a
     * quiet room produces a completely static screen and a crashed device
     * looks identical to a calm one. This is the answer: a slow breath on the
     * receive-only pip, which is already the one element present on every
     * page. Ten pixels, four seconds, and it never touches the reading - so
     * it costs a rounding error of the frame budget rather than the
     * full-screen shimmer an animated aura would have been. */
    {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, s_tell);
        lv_anim_set_exec_cb(&a, opa_anim_cb);
        lv_anim_set_values(&a, 255, 90);
        lv_anim_set_duration(&a, PS_MS_BREATH / 2);
        lv_anim_set_reverse_duration(&a, PS_MS_BREATH / 2);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
        lv_anim_start(&a);
    }

    cold_begin();
    /* ---- SPLASH ---- */
    {
        lv_obj_t *p = s_page[PAGE_SPLASH];
        /* The boot screen is up for a second and a half whatever happens, so
         * it may as well do something. The ring sweeping closed is the
         * lighthouse turning: it is the identity, and it also tells somebody
         * watching that the device is running rather than stuck. */
        s_s_ring  = mk_arc(p, PS_RING_R * 2, 4, C_ACCENT, 0, 270, 360);
        /* The keeper says hello, big, above the name. */
        lv_obj_t *k = lv_image_create(p);
        lv_obj_remove_flag(k, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(k, LV_OBJ_FLAG_CLICKABLE);
        pharos_keeper_show_splash(k, PH_SPLASH_WAKE);
        lv_obj_align(k, LV_ALIGN_CENTER, 0, PH_SPLASH_KEEPER_Y);
        float_start(k);
        s_s_keeper = k;
        /* The three lines sit where the ring leaves them room; see
         * PH_SPLASH_FENCE_Y for what happened when they did not. */
        s_s_name  = mk_label(p, PS_TYPE_METRIC, C_TEXT, 0, PH_SPLASH_NAME_Y, "PHAROS");
        s_s_fence = mk_label(p, PS_TYPE_LABEL, PS_GOOD, 0, PH_SPLASH_FENCE_Y, "");
        s_s_ver   = mk_label(p, PS_TYPE_LABEL, C_DIM, 0, PH_SPLASH_VER_Y, "");
    }

    /* HOME AND LIVE ARE COLD TOO. Measured: home 12 KB and live 12 KB of
     * internal RAM, and the radio needed the room. Both are drawn every frame,
     * so this was measured on the glass before it was kept: home 12 missed of
     * 983 painted, live 5 of 901 - no worse than internal - with internal
     * free going from 2 KB to 56 KB (2026-11-30). The note above about
     * PSRAM dropping half the frames was the WHOLE tree including chrome. */
    /* ---- HOME ----
     *
     * THE LABELS ARE GONE, AND THAT IS THE FIX.
     *
     * The old ring wrote a name beside every dot. Fourteen names do not fit
     * on a 466 px circle at any radius - the capacity function said twelve -
     * so names were being drawn through the headline, and the workaround was
     * a rule about which ones were "worth naming". Twenty-one lenses made
     * that worse.
     *
     * The names were never the point. The question HOME answers is "is
     * anything wrong", and for that a ring of coloured dots is complete: you
     * count the ones that are not green. Which watch is which matters only
     * once you have decided to look, and then it is one name in the middle -
     * always legible, never clipped, because there is only ever one.
     *
     * Removing the labels removed the clipping bug, the capacity rule and the
     * staggered-radius machinery all at once. */
    {
        lv_obj_t *p = s_page[PAGE_HOME];
        /* THE TRACK IS THE SAME WEIGHT AS THE SCORE.
         *
         * It was 6 px of near-black under a 14 px bright arc, so a low
         * reading - QUIET at 12 - drew a lone stub at the bottom left with
         * nothing behind it, and read as a rendering fault rather than as a
         * small number. A gauge needs a visible channel for the needle to
         * fill; that is what makes 12 look like 12 out of 100. */
        /* NO SCORE ARC ON HOME.
         *
         * It was a gauge of the worst watch's number, on a screen whose job
         * is "what is around me". A ring of dots already says how many
         * things have something to report and the headline already says how
         * bad; a third encoding of the same fact, in the most prominent
         * position on the panel, bought nothing and took the whole rim.
         * Home is the one page with no gauge. */
        s_h_track = NULL;
        s_h_ring  = NULL;

        /* The beam, UNDER everything, so the dots sit in it. */
        for (unsigned i = 0; i < HOME_BEAM_BANDS; i++) {
            s_h_beam_box[i] = mk_box(p);
            s_h_beam_rect[i] = (pr_rect_t){ 0, 0, 0, 0 };
            lv_obj_set_size(s_h_beam_box[i], 0, 0);
            /* All four spans share the rim band; see HOME_BEAM_R0. */
            const int a = HOME_BEAM_R0;
            const int b = HOME_BEAM_R1;
            /* VALUE 100, NOT 0. mk_arc() ends with lv_arc_set_value(), and
             * a value of zero gives the indicator no extent - so the beam
             * was built, positioned, coloured and completely invisible.
             * lv_arc_set_angles() sets the sweep explicitly at paint; the
             * value only has to be non-zero for there to be an indicator
             * at all. */
            s_h_beam[i] = mk_arc(s_h_beam_box[i], b * 2, b - a, C_ACCENT, 100, 0,
                                 k_beam_deg[i]);
            /* Placed, not centred: see s_h_beam_box. */
            lv_obj_set_align(s_h_beam[i], LV_ALIGN_TOP_LEFT);
            /* ROUNDED ENDS, NOW THAT THE BANDS NEST BY ANGLE.
             *
             * Square ends were right while the bands were stacked radially
             * and abutted each other - a rounded cap bulged past its
             * neighbour and the beam read as a stack of lozenges. Nested by
             * angle they do not abut, they overlap, and square ends draw
             * four hard-edged rectangles one inside the next: the steps are
             * the first thing the eye finds. Rounded caps let each span
             * fade into the one below it, which is the whole point of
             * nesting them. */
            lv_obj_set_style_arc_rounded(s_h_beam[i], true, LV_PART_INDICATOR);
            show(s_h_beam[i], false);
        }
        /* A DOT AND, WHEN THERE IS ROOM, ITS NAME.
         *
         * The ring used to be bare dots, with a comment pointing at a note
         * that does not exist. Meanwhile pharos_ui.c was still running forty
         * lines of capacity-aware, worst-first label selection whose result
         * nothing consumed - the LUMEN rewrite dropped the labels and left
         * the machinery that chose them.
         *
         * The cost of that was the whole point of the screen: twelve dots,
         * two of them amber, and no way to tell WHICH watch wanted attention
         * without stepping through every one. A ring that can show you
         * something is wrong but not what is wrong makes you walk the list
         * anyway, which is the work the ring exists to save.
         *
         * Not every dot is named - fourteen names do not fit on a 466 px
         * circle at any radius, which is what pd_ring_capacity() measures.
         * The caller names the ones that matter (whichever holds the radio,
         * whatever has something to report, worst first) and the rest stay
         * bare. An instrument does not number every tick. */
        for (unsigned i = 0; i < PHAROS_HUD_HOME_MAX; i++) {
            s_h_dot[i] = mk_surface(p, 14, 14, 0, 0, C_TRACK, LV_OPA_COVER,
                                    LV_RADIUS_CIRCLE);
            /* The ping's ring. Present on every dot and invisible on all
             * but the one listening; see ping_cb(). */
            lv_obj_set_style_outline_width(s_h_dot[i], 2, 0);
            lv_obj_set_style_outline_opa(s_h_dot[i], LV_OPA_TRANSP, 0);
            lv_obj_set_style_outline_pad(s_h_dot[i], 0, 0);
            show(s_h_dot[i], false);
            s_h_name[i] = mk_label(p, PS_TYPE_LABEL, C_DIMMER, 0, 0, "");
            show(s_h_name[i], false);
        }
        /* THE KEEPER, in the space above the verdict that the ring leaves
         * empty. Built before the words so they draw over it if they ever
         * meet - they are not supposed to, see PH_KEEPER_* and its test. An
         * lv_image from a const descriptor reads its pixels straight out of
         * flash, so this widget costs the radio nothing but the object. */
        s_h_keeper = lv_image_create(p);
        lv_obj_remove_flag(s_h_keeper, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(s_h_keeper, LV_OBJ_FLAG_CLICKABLE);
        pharos_keeper_show(s_h_keeper, PH_KEEPER_VIEW_HOME, PH_MOOD_CALM);
        lv_obj_align(s_h_keeper, LV_ALIGN_CENTER, 0, PH_KEEPER_Y);
        float_start(s_h_keeper);
        ping_start(p);

        s_h_clock  = mk_label(p, PS_TYPE_LABEL, C_DIMMER, -46, 200, "");
        s_h_word   = mk_label(p, PS_TYPE_HERO,  C_TEXT,   0, PH_HOME_WORD_Y, "");
        s_h_sub    = mk_label(p, PS_TYPE_LABEL, C_DIM,    0, PH_HOME_SAY2_Y, "");
        /* NO LENS NAME ON THIS SCREEN.
         *
         * It sat beside the clock and overlapped it. More to the point it
         * was the third thing saying the same fact: the beam points at the
         * live watch and the sub line names what that watch is looking for.
         * A fourteen-pixel abbreviation of a word already on the glass is
         * not worth a collision. */
        s_h_active = NULL;

        /* THE TALLY. Three counts across the widest part of the lower
         * circle: the number big enough to read at a glance, the label
         * small and quiet under it. Plain things, plain words. */
        /* Two rows of three, 84 px apart.
         *
         * It was 96, and 96 put the outer labels under the watch dots: at
         * the second row's depth a dot sits at x=135 and a 96 px cell
         * reaches 144, so CAMERAS and SKIMMERS were drawn through the ring.
         * Photographed off the glass, not predicted - the dots come from
         * pd_ring_layout on a radius this page does not own, so no test
         * here could have known where they would land.
         *
         * 84 clears them by nine pixels and still holds "TRACKERS", which
         * is the longest label, at PS_TYPE_MICRO. */
        for (unsigned i = 0; i < 6; i++) {
            const int dx = -84 + (int)(i % 3) * 84;
            /* 52 and 100, not 64 and 116: the beam is a rim band from 172
             * and the lower row's outer corners reached 181 where they were.
             * Two pixels of clearance, measured rather than eyeballed. */
            const int dy = (i < 3) ? 52 : 100;
            s_h_tally_n[i] = mk_label(p, PS_TYPE_MICRO, C_DIMMER, dx,
                                      dy + 12, "");
            lv_obj_set_style_text_align(s_h_tally_n[i], LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_text_line_space(s_h_tally_n[i], 6, 0);
            show(s_h_tally_n[i], false);
        }
        s_h_plain = mk_label(p, PS_TYPE_LABEL, C_TEXT, 0, PH_HOME_SAY1_Y, "");
        s_h_count = mk_label(p, PS_TYPE_MICRO, C_DIMMER, 0, PH_HOME_COUNT_Y, "");
    }

    cold_begin();
    /* ---- BROWSE ----
     *
     * The answer to "I don't know what this device does". You read what a
     * tool is for BEFORE you start it, so this page leads with plain English
     * and keeps the evocative name subordinate to it. KARMA, SQUALL and
     * MIRAGE tell a newcomer nothing; "is a rogue AP answering for networks
     * it does not have" tells them everything. */
    {
        lv_obj_t *p = s_page[PAGE_BROWSE];
        /* A full rim in the tool's own colour. The browse card was a lot of
         * black around a little text; this gives each of the twenty-one an
         * identity you register before reading the name, and costs one arc. */
        s_b_rim      = mk_arc(p, PS_RING_R * 2 + 12, 3, C_ACCENT, 100, 135, 270);
        /* A PICTURE, A NAME, WHAT IT DOES, START.
         *
         * The card was a coloured pill reading "watch", a name nobody knew,
         * and two lines. It leads with a picture now - the keeper holding
         * the kit of this detector's family - so the drawer reads at a
         * glance: the antenna ones listen to Wi-Fi, the headphones to
         * Bluetooth, the ear trumpet to sound. Two fixed lines rather than a
         * wrapping block: lesson 3. */
        s_b_pic = lv_image_create(p);
        lv_obj_remove_flag(s_b_pic, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(s_b_pic, LV_OBJ_FLAG_CLICKABLE);
        pharos_keeper_show_family(s_b_pic, PH_KEEPER_VIEW_BROWSE, PH_DOM_SYSTEM);
        lv_image_set_scale(s_b_pic, 160); /* 256 = 1:1 */
        lv_obj_align(s_b_pic, LV_ALIGN_CENTER, 0, PH_DRAWER_PIC_Y);
        s_b_kind     = mk_surface(p, 132, 32, 0, -150, C_TRACK, LV_OPA_COVER, 16);
        show(s_b_kind, false);
        s_b_kind_txt = mk_label(p, PS_TYPE_MICRO, C_DIMMER, 0, PH_DRAWER_POS_Y, "");
        show(s_b_kind_txt, false);
        s_b_name     = mk_label(p, PS_TYPE_TITLE, C_TEXT, 0, PH_DRAWER_NAME_Y, "");
        s_b_l1 = mk_label(p, PS_TYPE_LABEL, C_DIM, 0, PH_DRAWER_L1_Y, "");
        s_b_l2 = mk_label(p, PS_TYPE_LABEL, C_DIM, 0, PH_DRAWER_L2_Y, "");
        s_b_pos      = mk_label(p, PS_TYPE_MICRO, C_DIMMER, 0, PH_DRAWER_POS_Y, "");
        s_b_go       = mk_surface(p, 190, 56, 0, 130, C_ACCENT, LV_OPA_COVER, 28);
        s_b_go_txt   = mk_label(p, PS_TYPE_BODY, PS_VOID, 0, 130, "START");
    }

    cold_begin();
    /* ---- CARD ---- */
    {
        lv_obj_t *p = s_page[PAGE_CARD];
        s_c_keeper = lv_image_create(p);
        lv_obj_remove_flag(s_c_keeper, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(s_c_keeper, LV_OBJ_FLAG_CLICKABLE);
        pharos_keeper_show(s_c_keeper, PH_KEEPER_VIEW_CARD, PH_MOOD_ALARM);
        lv_obj_align(s_c_keeper, LV_ALIGN_CENTER, 0, PH_CARD_KEEPER_Y);
        float_start(s_c_keeper);
        /* The kind of thing, on a tinted pill - the same chip the list's
         * cards use, so a card and its row read as the same object. */
        s_c_pill   = mk_surface(p, 120, 26, 0, PH_CARD_KICKER_Y, C_TRACK2,
                                LV_OPA_COVER, 13);
        s_c_kicker = mk_label(p, PS_TYPE_LABEL, PS_BAD, 0, PH_CARD_KICKER_Y, "");
        s_c_title  = mk_label(p, PS_TYPE_TITLE, C_TEXT, 0, PH_CARD_TITLE_Y, "");
        s_c_when   = mk_label(p, PS_TYPE_MICRO, C_DIM,  0, PH_CARD_WHEN_Y, "");
        for (unsigned i = 0; i < CARD_LINES; i++) {
            s_c_line[i] = mk_label(p, PS_TYPE_LABEL, C_TEXT, 0,
                                   PH_CARD_TEXT_Y + (int)i * CARD_STEP, "");
        }
        s_c_hint = mk_label(p, PS_TYPE_MICRO, C_DIMMER, 0, PH_CARD_HINT_Y, "");
        /* The one thing you can DO from a card, as a drawn button in the
         * hint's place - a control is a pill, a hint is a line of text, and
         * the two never share the spot. The touch zone is the live face's
         * own (s_zone_act), so the press arrives as PHAROS_NAV_ACTION. */
        s_c_act = mk_surface(p, 190, 34, 0, PH_CARD_HINT_Y - 4, C_ACCENT,
                             LV_OPA_COVER, 17);
        s_c_act_txt = mk_label(p, PS_TYPE_LABEL, PS_VOID, 0, PH_CARD_HINT_Y - 4, "");
        show(s_c_act, false);
        show(s_c_act_txt, false);
        /* The thing itself, rendered: an image beside the keeper, floating
         * with it. Hidden until a card names a kind that has a prop. */
        s_c_prop = lv_image_create(p);
        lv_obj_remove_flag(s_c_prop, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(s_c_prop, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(s_c_prop, PH_PROP_W, PH_PROP_H);
        lv_obj_align(s_c_prop, LV_ALIGN_CENTER, PH_CARD_PROP_X, PH_CARD_PROP_Y);
        show(s_c_prop, false);
        s_c_prop_kind = 0;
        for (unsigned i = 0; i < PH_GLYPH_MAX; i++) {
            lv_obj_t *o = lv_line_create(p);
            lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_line_width(o, 3, 0);
            lv_obj_set_style_line_rounded(o, true, 0);
            s_c_glyph_pts[i][0].x = 0; s_c_glyph_pts[i][0].y = 0;
            s_c_glyph_pts[i][1].x = 0; s_c_glyph_pts[i][1].y = 0;
            lv_line_set_points(o, s_c_glyph_pts[i], 2);
            show(o, false);
            s_c_glyph[i] = o;
        }
    }

    /* ---- STORY ---- */
    {
        lv_obj_t *p = s_page[PAGE_STORY];
        s_st_title = mk_label(p, PS_TYPE_TITLE, C_ACCENT, 0, PH_STORY_TITLE_Y, "What I found");
        s_st_sum   = mk_label(p, PS_TYPE_MICRO, C_DIM, 0, PH_STORY_SUM_Y, "");
        const int stack = PHAROS_HUD_ROWS * PS_CARD_H + (PHAROS_HUD_ROWS - 1) * PS_CARD_GAP;
        for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) {
            /* The full page of four - the row zones' own geometry, see
             * s_zone_row. story_layout() moves them for a shorter list. */
            const int dy = -stack / 2 + (int)i * (PS_CARD_H + PS_CARD_GAP)
                         + PS_CARD_H / 2 + 8;
            const int w = row_w(i);
            s_st_card[i] = mk_surface(p, w, PS_CARD_H, 0, dy, C_TRACK2,
                                      LV_OPA_COVER, 18);
            s_st_bar[i] = mk_surface(s_st_card[i], 5, PS_CARD_H - 16, 0, 0,
                                     C_ACCENT, LV_OPA_COVER, 3);
            lv_obj_align(s_st_bar[i], LV_ALIGN_LEFT_MID, 8, 0);

            const int age_w = PH_LIST_ASIDE_W, pad = PH_LIST_PAD,
                      chev_w = PH_LIST_CHEV_W;
            const int txt_w = w - pad - age_w - chev_w - 16;
            /* A fact has no age and no chevron, so its value gets the
             * whole card: more of a long name shows before it scrolls. */
            s_st_txt_w[i] = (int16_t)txt_w;
            s_st_full_w[i] = (int16_t)(w - pad - 14);
            lv_obj_t *const lab[2] = { NULL, NULL };
            (void)lab;
            s_st_kick[i] = lv_label_create(s_st_card[i]);
            s_st_name[i] = lv_label_create(s_st_card[i]);
            lv_obj_t *const two[2] = { s_st_kick[i], s_st_name[i] };
            /* The name is what the row is for, and is set a step larger
             * than everything around it. */
            const ps_type_t ty[2] = { PS_TYPE_MICRO, PS_TYPE_BODY };
            const int oy[2] = { STORY_KICK_OY, STORY_NAME_OY };
            for (unsigned k = 0; k < 2; k++) {
                lv_obj_remove_flag(two[k], LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_remove_flag(two[k], LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_text_font(two[k], font_of(ty[k]), 0);
                lv_obj_set_style_text_color(two[k], lv_color_hex(C_TEXT), 0);
                /* WIDTH ALONE IS NOT ENOUGH - SET THE HEIGHT TOO.
                 *
                 * LV_LABEL_LONG_DOT is documented as "break the text and
                 * write dots in the last line". BREAK means wrap: with an
                 * auto height the label grows to two lines and dots the
                 * second, which is how "unclassified" once appeared on a
                 * PROBE row as "unclassifi" with a stray "e" floating out
                 * of the card. A height pinned to one line leaves it no
                 * room to wrap into, so it is cut horizontally; and a cell
                 * whose height cannot change never moves the invalidated
                 * region (lesson 3). */
                lv_obj_set_size(two[k], txt_w, lv_font_get_line_height(font_of(ty[k])));
                /* The kicker is ours and short; the name is the world's
                 * (a network, a device) and scrolls when it is long. */
                lv_label_set_long_mode(two[k], k ? LV_LABEL_LONG_SCROLL_CIRCULAR
                                                 : LV_LABEL_LONG_DOT);
                lv_obj_set_style_text_align(two[k], LV_TEXT_ALIGN_LEFT, 0);
                lv_label_set_text(two[k], "");
                lv_obj_align(two[k], LV_ALIGN_LEFT_MID, pad, oy[k]);
            }
            s_st_age[i] = lv_label_create(s_st_card[i]);
            lv_obj_remove_flag(s_st_age[i], LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(s_st_age[i], LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_text_font(s_st_age[i], font_of(PS_TYPE_MICRO), 0);
            lv_obj_set_style_text_color(s_st_age[i], lv_color_hex(C_DIM), 0);
            lv_obj_set_size(s_st_age[i], age_w,
                            lv_font_get_line_height(font_of(PS_TYPE_MICRO)));
            lv_label_set_long_mode(s_st_age[i], LV_LABEL_LONG_DOT);
            lv_obj_set_style_text_align(s_st_age[i], LV_TEXT_ALIGN_RIGHT, 0);
            lv_label_set_text(s_st_age[i], "");
            lv_obj_align(s_st_age[i], LV_ALIGN_RIGHT_MID, -(chev_w + 10), 0);
            s_st_chev[i] = lv_label_create(s_st_card[i]);
            lv_obj_remove_flag(s_st_chev[i], LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_text_font(s_st_chev[i], font_of(PS_TYPE_BODY), 0);
            lv_obj_set_style_text_color(s_st_chev[i], lv_color_hex(C_DIMMER), 0);
            lv_label_set_text(s_st_chev[i], HUD_CHEVRON);
            lv_obj_align(s_st_chev[i], LV_ALIGN_RIGHT_MID, -10, 0);
            /* A reading, when the row is a label and its value. Every style
             * it will ever change is given here, while the page is being
             * built into external memory: a style first set at paint time
             * is a small allocation from the heap the radio needs. */
            s_st_val[i] = lv_label_create(s_st_card[i]);
            lv_obj_remove_flag(s_st_val[i], LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(s_st_val[i], LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_text_font(s_st_val[i], font_of(PS_TYPE_TITLE), 0);
            lv_obj_set_style_text_color(s_st_val[i], lv_color_hex(C_TEXT), 0);
            lv_obj_set_style_text_align(s_st_val[i], LV_TEXT_ALIGN_RIGHT, 0);
            lv_label_set_long_mode(s_st_val[i], LV_LABEL_LONG_CLIP);
            lv_obj_set_size(s_st_val[i], 40,
                            lv_font_get_line_height(font_of(PS_TYPE_TITLE)));
            lv_label_set_text(s_st_val[i], "");
            lv_obj_align(s_st_val[i], LV_ALIGN_RIGHT_MID, -PH_PAIR_EDGE, 0);
            show(s_st_val[i], false);
            show(s_st_card[i], false);
        }
        s_st_foot = mk_label(p, PS_TYPE_MICRO, C_DIMMER, 0, PH_STORY_FOOT_Y, "");
        s_st_hint = mk_label(p, PS_TYPE_MICRO, C_ACCENT, 0, PH_STORY_HINT_Y, "");

        s_st_keeper = lv_image_create(p);
        lv_obj_remove_flag(s_st_keeper, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(s_st_keeper, LV_OBJ_FLAG_CLICKABLE);
        pharos_keeper_show(s_st_keeper, PH_KEEPER_VIEW_STORY, PH_MOOD_READ_A);
        lv_obj_align(s_st_keeper, LV_ALIGN_CENTER, 0, PH_STORY_KEEPER_Y);
        float_start(s_st_keeper);
        s_st_e1 = mk_label(p, PS_TYPE_TITLE, C_TEXT, 0, PH_STORY_E1_Y, "Nothing yet");
        s_st_e2 = mk_label(p, PS_TYPE_LABEL, C_DIM, 0, PH_STORY_E2_Y,
                           "I\xE2\x80\x99m listening, and I\xE2\x80\x99ll");
        s_st_e3 = mk_label(p, PS_TYPE_LABEL, C_DIM, 0, PH_STORY_E2_Y + 24,
                           "tell you the moment I do.");
    }

    /* ---- GUIDE ----
     *
     * Built once and re-pointed per step rather than rebuilt, because a
     * rebuild inside an animation callback is how you free an object LVGL is
     * still walking. Everything that a given step does not use is hidden. */
    {
        lv_obj_t *p = s_page[PAGE_GUIDE];

        /* The zone outline: a hollow rounded rect that says WHERE. Drawn
         * first so the fingertip pulses on top of it. */
        s_g_ghost = mk_box(p);
        lv_obj_set_style_radius(s_g_ghost, 24, 0);
        lv_obj_set_style_bg_opa(s_g_ghost, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_color(s_g_ghost, lv_color_hex(C_ACCENT), 0);
        lv_obj_set_style_border_width(s_g_ghost, 3, 0);
        lv_obj_set_style_border_opa(s_g_ghost, 160, 0);
        lv_obj_set_size(s_g_ghost, 120, 120);
        lv_obj_center(s_g_ghost);
        show(s_g_ghost, false);

        s_g_finger = mk_surface(p, 54, 54, 0, 0, C_ACCENT, 150, LV_RADIUS_CIRCLE);
        show(s_g_finger, false);

        for (unsigned i = 0; i < 10; i++) {
            s_g_pip[i] = mk_surface(p, 8, 8, 0, PS_Y_GUIDE_PIPS, C_TRACK, LV_OPA_COVER,
                                    LV_RADIUS_CIRCLE);
            show(s_g_pip[i], false);
        }

        s_g_keeper = lv_image_create(p);
        lv_obj_remove_flag(s_g_keeper, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(s_g_keeper, LV_OBJ_FLAG_CLICKABLE);
        pharos_keeper_show(s_g_keeper, PH_KEEPER_VIEW_GUIDE, PH_MOOD_HAPPY);
        lv_obj_align(s_g_keeper, LV_ALIGN_CENTER, 0, PH_GUIDE_KEEPER_Y);
        float_start(s_g_keeper);
        show(s_g_keeper, false);
        s_g_title = mk_label(p, PS_TYPE_TITLE, C_TEXT,   0, PS_Y_GUIDE_TITLE, "");
        s_g_l1    = mk_label(p, PS_TYPE_BODY,  C_DIM,    0, PS_Y_GUIDE_L1, "");
        s_g_l2    = mk_label(p, PS_TYPE_BODY,  C_DIM,    0, PS_Y_GUIDE_L2, "");
        s_g_hint  = mk_label(p, PS_TYPE_LABEL, C_ACCENT, 0, PS_Y_GUIDE_HINT, "");

        /* The four verdict colours, named. This is the single most valuable
         * screen in the guide: it is the key to every other screen. */
        {
            const uint32_t v[4] = { PS_GOOD, PS_WARN, PS_HIGH, PS_BAD };
            /* THE KEY SITS IN THE MIDDLE OF ITS SPACE, BOTH WAYS.
             *
             * It began at -58 with a pitch of 46, so its last row ended five
             * pixels above the sentence beneath it and sixty below the
             * title; and its swatches stood at -112 with the words running
             * right from -72, so the block was forty pixels left of centre
             * with nothing to its right. The longest meaning is about 125 px
             * at LABEL: swatch, gap and words are 187 px together, and that
             * is what is centred. The rows share the room between the title
             * and the first line evenly. */
            for (unsigned i = 0; i < 4; i++) {
                const int dy = -84 + (int)i * 44;
                s_g_swatch[i] = mk_surface(p, 44, 34, -72, dy, v[i],
                                           LV_OPA_COVER, 10);
                s_g_sw_txt[i] = mk_label(p, PS_TYPE_LABEL, C_TEXT, 43, dy, "");
                lv_obj_set_width(s_g_sw_txt[i], 150);
                lv_label_set_long_mode(s_g_sw_txt[i], LV_LABEL_LONG_DOT);
                lv_obj_set_style_text_align(s_g_sw_txt[i], LV_TEXT_ALIGN_LEFT, 0);
                show(s_g_swatch[i], false);
                show(s_g_sw_txt[i], false);
            }
        }

        /* A miniature home ring, so the dots are explained with dots. */
        for (unsigned i = 0; i < 8; i++) {
            s_g_dot[i] = mk_surface(p, 16, 16, 0, 0, PS_GOOD, LV_OPA_COVER,
                                    LV_RADIUS_CIRCLE);
            show(s_g_dot[i], false);
        }

        /* And the evidence chips, explained with chips. */
        {
            static const char *k_names[4] = { "RATE", "SHAPE", "FORGE", "AFTER" };
            const int cw = 84, gap = 6;
            const int total = cw * 4 + gap * 3;
            for (unsigned i = 0; i < 4; i++) {
                const int dx = -total / 2 + (int)i * (cw + gap) + cw / 2;
                s_g_chip[i] = mk_surface(p, cw, 34, dx, 0, C_TRACK2,
                                         LV_OPA_COVER, 17);
                s_g_chip_txt[i] = mk_label(p, PS_TYPE_LABEL, C_DIMMER, dx, 0,
                                           k_names[i]);
                show(s_g_chip[i], false);
                show(s_g_chip_txt[i], false);
            }
        }
    }

    /* ---- BARS (the `screen test` command) ---- */
    {
        lv_obj_t *p = s_page[PAGE_BARS];
        static const uint32_t rgb[6] = { 0xFF0000, 0x00FF00, 0x0000FF,
                                         0xFFFFFF, 0xFFC34A, 0x000000 };
        static const char *nm[6] = { "RED", "GREEN", "BLUE", "WHITE", "AMBER", "BLACK" };
        for (unsigned i = 0; i < 6; i++) {
            const int dy = -190 + (int)i * 76;
            s_bar_patch[i] = mk_surface(p, 300, 72, 0, dy, rgb[i], LV_OPA_COVER, 8);
            s_bar_name[i]  = mk_label(p, PS_TYPE_LABEL,
                                      (i == 3 || i == 4) ? 0x000000u : 0xFFFFFFu,
                                      0, dy, nm[i]);
        }
    }

    /* ---- the hold ring: over every page, hidden until a press lasts ---- */
    /* Never hidden: showing or hiding it would repaint all of the glass. */
    s_hold = mk_box(scr);
    lv_obj_set_size(s_hold, 2 * PR_CX, 2 * PR_CX);
    lv_obj_align(s_hold, LV_ALIGN_CENTER, 0, 0);
    lv_obj_remove_flag(s_hold, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_hold, hold_paint, LV_EVENT_DRAW_MAIN, NULL);

    cold_end();
    /* ---- toast ---- */
    s_toast = mk_label(scr, PS_TYPE_LABEL, PS_VOID, 0, 150, "");
    lv_obj_set_style_bg_color(s_toast, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_bg_opa(s_toast, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(s_toast, 10, 0);
    lv_obj_set_style_radius(s_toast, 16, 0);
    lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);

    /* ---- touch zones ----
     *
     * Four quadrant-ish zones on the ordinary pages, swapped for row targets
     * on a list. Every one is well over a fingertip; see ps_touchable(). */
    s_zone_main[0] = mk_zone(scr, 150, 300, -158,  0, nav_event, PHAROS_NAV_PREV);
    s_zone_main[1] = mk_zone(scr, 150, 300,  158,  0, nav_event, PHAROS_NAV_NEXT);
    s_zone_main[2] = mk_zone(scr, 190, 190,    0,  0, nav_event, PHAROS_NAV_SELECT);
    s_zone_main[3] = mk_zone(scr, 300,  84,    0, 176, nav_event, PHAROS_NAV_DETAIL);
    for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) {
        const int stack = PHAROS_HUD_ROWS * PS_CARD_H + (PHAROS_HUD_ROWS - 1) * PS_CARD_GAP;
        const int dy = -stack / 2 + (int)i * (PS_CARD_H + PS_CARD_GAP) + PS_CARD_H / 2 + 8;
        s_zone_row[i] = mk_zone(scr, ROW_W_MAX + 12, PS_CARD_H + PS_CARD_GAP, 0, dy, row_event, i);
        show(s_zone_row[i], false);
    }
    /* The story page was built as four plain rows; lay it out once, now
     * that the zones it moves exist, so its columns are set by the same
     * code that will set them every time its shape changes. */
    s_st_shape = 0;
    story_layout(PHAROS_HUD_ROWS);
    /* THE BUTTON THAT COULD NOT BE PRESSED.
     *
     * START is drawn at dy +130 and is 56 tall, so it occupies +102..+158.
     * The SELECT zone - the one that actually launches a lens - is 190x190 at
     * the centre, so it stops at +95. The two never overlapped. Pressing the
     * only thing on the page that looks like a button therefore did nothing,
     * or, in its lower half, hit the bottom strip and opened the detail page
     * instead. The centre of the screen worked, which is what the guide
     * teaches, but nothing on the glass said so and the button said otherwise.
     *
     * A drawn control that is not a target where it is drawn is worse than no
     * control at all: it teaches the operator the device is broken. So the
     * button gets a zone of its own, created after the others so it sits above
     * the bottom strip it overlaps, and shown only where the button is. The
     * centre still works too - it is the larger target, and one-handed that
     * matters. */
    s_zone_start = mk_zone(scr, 210, 72, 0, 130, nav_event, PHAROS_NAV_SELECT);
    show(s_zone_start, false);
    /* The live face's action button - above the bottom strip's zone. */
    s_zone_act = mk_zone(scr, 220, 52, 0, PH_LIVE_ACT_Y, nav_event, PHAROS_NAV_ACTION);
    show(s_zone_act, false);

    long_press_time_apply();

    s_zone_page[0] = mk_zone(scr, 300, 74, 0, -186, nav_event, PHAROS_NAV_PREV);
    s_zone_page[1] = mk_zone(scr, 300, 74, 0,  186, nav_event, PHAROS_NAV_NEXT);
    show(s_zone_page[0], false);
    show(s_zone_page[1], false);
    s_zones_detail = 0;

    s_built = true;
    s_current = PAGE_N; /* force the first page_show through */
    page_show(PAGE_SPLASH);
    ESP_LOGI(TAG, "face built: %u KB of internal RAM (%u -> %u KB free)",
             (unsigned)((s_int_before - heap_caps_get_free_size(
                 MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)) / 1024),
             (unsigned)(s_int_before / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL |
                                                MALLOC_CAP_DMA) / 1024));
    return true;
}

/* A theme change is a rebuild rather than a walk over the widgets: the walk
 * has to know which of forty objects took which of twelve colours, and that
 * knowledge would then exist in two places and drift. Deleting and rebuilding
 * cannot drift. */
void pharos_hud_rebuild(void)
{
    if (!s_built) return;
    lv_obj_t *scr = lv_screen_active();
    if (!scr) return;
    const hud_page_t was = s_current;
    /* lv_obj_clean deletes the screen's children but not the screen's own
     * callbacks, and pharos_hud_create adds them again - so every theme or
     * keeper change stacked one more pair, and a hold's "already handled"
     * flag was cleared by one copy and acted on by the next. */
    lv_obj_remove_event_cb(scr, gesture_event);
    lv_obj_remove_event_cb(scr, nav_event);
    lv_obj_remove_event_cb(scr, press_event);
    while (lv_obj_remove_event_cb(scr, release_event)) { }
    lv_obj_remove_event_cb(scr, long_event);
    if (s_hold) lv_anim_delete(s_hold, hold_draw_cb);
    s_hold = NULL;
    s_hold_v = 0;
    lv_obj_clean(scr);
    /* The keepers went with it; so does where each was standing. */
    memset(s_stand, 0, sizeof(s_stand));
    for (unsigned i = 0; i < sizeof(s_play) / sizeof(s_play[0]); i++) {
        lv_anim_delete(&s_play[i], lean_cb);
    }
    memset(s_play, 0, sizeof(s_play));
    s_built = false;
    s_aura_rgb = 0xFFFFFFFFu;
    s_zones_detail = -1;
    s_pg_at = -2;
    s_b_dom = -1;
    s_s_step = 99;
    /* EVERY DIRTY-CHECK CACHE, NOT SOME OF THEM.
     *
     * A rebuild destroys the widgets and makes new ones, so any cache that
     * remembers "this is already showing X" is now describing objects that no
     * longer exist - and the value will be skipped as unchanged against a
     * widget that was never written. Two of these were reset and the rest were
     * not, so changing the theme silently blanked the charge readout and the
     * ring's names until something else happened to move them. */
    s_batt_last = -2;
    s_g_step = -1;
    s_h_n = 0;
    s_h_beam_at = -2; /* the new arcs start hidden: re-aim on the next paint */
    s_h_beam_from = -1;
    s_h_beam_swept = false;
    s_h_dot_px = HOME_DOT_LIVE_PX;
    if (pharos_hud_create() && was < PAGE_N) {
        page_show(was);
    }
}

bool pharos_hud_present(void) { return s_built; }
void pharos_hud_set_nav_cb(pharos_hud_nav_cb_t cb) { s_nav_cb = cb; }
void pharos_hud_set_row_cb(pharos_hud_row_cb_t cb) { s_row_cb = cb; }
void pharos_hud_set_home_cb(pharos_hud_home_cb_t cb) { s_home_cb = cb; }

/* ---- toast ------------------------------------------------------------ */

void pharos_hud_toast(const char *msg)
{
    if (!s_built || !msg) return;
    set_text(s_toast, msg);
    show(s_toast, true);
    s_toast_until_ms = (uint32_t)(esp_timer_get_time() / 1000) + 1600u;
}

static void toast_tick(void)
{
    if (!s_toast_until_ms) return;
    if ((uint32_t)(esp_timer_get_time() / 1000) >= s_toast_until_ms) {
        show(s_toast, false);
        s_toast_until_ms = 0;
    }
}

void pharos_hud_fx_off(uint32_t mask)
{
    s_fx_off = mask;
}

void pharos_hud_tick(void)
{
    toast_tick();
}

/* ---- SPLASH ----------------------------------------------------------- */

void pharos_hud_splash(const char *version, bool fence_clean)
{
    if (!s_built) return;
    page_show(PAGE_SPLASH);
    /* The battery arc lives on the screen, over every page, and it runs
     * along the top of this ring: at boot it has no reading and is not
     * there, on a replay it has. Off, and the next reading puts it back. */
    show(s_batt_track, false);
    show(s_batt_fill, false);
    s_batt_last = -2;
    /* The same for the pager's dots under the name: never there at boot,
     * there on a replay. The next page to say where it is puts them back. */
    pharos_hud_pager(-1);

    /* Sweep the ring closed once. Not repeated: a boot screen that loops
     * looks like a boot that has not finished. */
    lv_anim_delete(s_s_ring, arc_anim_cb);
    lv_arc_set_value(s_s_ring, 0);
    {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, s_s_ring);
        lv_anim_set_exec_cb(&a, arc_anim_cb);
        lv_anim_set_values(&a, 0, 100);
        lv_anim_set_duration(&a, 1100);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_start(&a);
    }
    set_arc_rgb(s_s_ring, fence_clean ? PS_GOOD : PS_BAD);

    /* THE INTRO. The keeper is asleep with its lamp out; the lamp catches,
     * its eyes come half open, it is awake, its arm comes up and it waves -
     * while the ring sweeps closed and the name, then the version and the
     * fence, fade in under it. The wave goes on for as long as the splash
     * is held, so a replay held for ten seconds is still alive at nine. */
    s_s_step = 99;
    lv_anim_delete(s_s_keeper, splash_step_cb);
    {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, s_s_keeper);
        lv_anim_set_exec_cb(&a, splash_step_cb);
        lv_anim_set_values(&a, 0, 60000);
        lv_anim_set_duration(&a, 60000);
        lv_anim_start(&a);
    }
    {
        /* THE TEXT'S OWN OPACITY. This set the whole label transparent and
         * then animated its BACKGROUND, which a label does not have - so the
         * three lines were hidden and never came back. Nobody saw it,
         * because nobody saw the splash; see pharos_ui_run(). */
        lv_obj_t *const o[] = { s_s_name, s_s_fence, s_s_ver };
        for (unsigned i = 0; i < 3; i++) {
            lv_anim_delete(o[i], text_opa_anim_cb);
            lv_obj_set_style_text_opa(o[i], LV_OPA_TRANSP, 0);
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, o[i]);
            lv_anim_set_exec_cb(&a, text_opa_anim_cb);
            lv_anim_set_values(&a, 0, 255);
            lv_anim_set_delay(&a, 450 + i * 250);
            lv_anim_set_duration(&a, 400);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
            lv_anim_start(&a);
        }
        /* The name arrives spread out and closes up as it fades in. */
        lv_anim_delete(s_s_name, track_anim_cb);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, s_s_name);
        lv_anim_set_exec_cb(&a, track_anim_cb);
        lv_anim_set_values(&a, 16, 3);
        lv_anim_set_delay(&a, 450);
        lv_anim_set_duration(&a, 650);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_start(&a);
    }
    keeper_pop(s_s_keeper, 256);
    set_text(s_s_ver, version ? version : "");
    set_text(s_s_fence, fence_clean ? PH_SPLASH_FENCE_OK : PH_SPLASH_FENCE_BAD);
    set_fg(s_s_fence, fence_clean ? PS_GOOD : PS_BAD);
}

/* ---- HOME ------------------------------------------------------------- */

/* WHERE WATCH i SITS ON THE RING.
 *
 * Along the same 270 degrees the score arc covers, not all the way round.
 * Spreading them over the full circle put a dot in the gauge's bottom notch,
 * on top of the clock - and that notch is the one piece of rim the reading
 * never uses, which is exactly why the clock was moved there. Sharing the
 * arc's own span also makes the dots read as part of the instrument rather
 * than as a second, unrelated ring.
 *
 * Degrees clockwise from 12 o'clock, matching pr_polar(). */
/* WHERE A WATCH DOT SITS. ONE ANSWER, NOT TWO.
 *
 * This used to compute its own 225 + 270*i/(n-1) while ph_beam_deg()
 * computed the same ring in pharos_halo.c, host-tested, from its own
 * constants. Two copies of one geometry is a bug waiting for somebody to
 * edit one of them - and somebody did: narrowing the dot arc to 200 degrees
 * so the end dots stopped landing on the tally moved the BEAM and left the
 * DOTS where they were, so the lamp pointed at empty rim and a dot still
 * sat on the "S" of SKIMMERS. The host suite passed, because the host suite
 * can only see the copy that lives in the engine.
 *
 * The beam and the dots describe the same ring, so they ask the same
 * function. ph_beam_deg(i, i, ...) is its steady state. */
static float home_dot_deg(unsigned i, unsigned n)
{
    return ph_beam_deg(i, i, n, 0);
}

static uint32_t home_dot_colour(uint8_t st)
{
    /* The face's own four levels, mapped by the caller from the ring's
     * states (which also have "not listened yet"): 0 quiet, 1 noted,
     * 2 finding, 3 alarm, anything else = no reading, drawn as bare track. */
    switch (st) {
    case 0:  return PS_GOOD;
    case 1:  return PS_WARN;
    case 2:  return PS_HIGH;
    case 3:  return PS_BAD;
    default: return C_TRACK;
    }
}

void pharos_hud_home(const struct pharos_hud_home *h)
{
    if (!s_built || !h) return;
    page_show(PAGE_HOME);
    toast_tick();

    unsigned n = h->n;
    if (n > PHAROS_HUD_HOME_MAX) n = PHAROS_HUD_HOME_MAX;
    s_h_n = n;

    /* THE RING'S OWN GEOMETRY, not a guess.
     *
     * pd_ring_layout() is pure maths with host tests asserting that no two
     * label boxes overlap and none escapes the safe radius, for EVERY count
     * the ring can carry. Where one radius will not do it staggers adjacent
     * labels between two, so a pair that is horizontally close is vertically
     * apart. Using it here is what keeps the names off each other and off the
     * headline. */
    pd_ring_t ring;
    pd_ring_layout(n, h->label_w ? h->label_w : 74,
                   (int16_t)PS_TYPE_PX[PS_TYPE_LABEL], 12, &ring);

    /* One dot per watch, evenly round the rim. The dot's colour is what it
     * last found; its OPACITY is
     * how long ago, because there is one radio and the watches take turns. A
     * ring that drew a forty-second-old reading in the same ink as a live one
     * would be claiming sixteen receivers this device does not have. */
    for (unsigned i = 0; i < PHAROS_HUD_HOME_MAX; i++) {
        if (i >= n) { show(s_h_dot[i], false); show(s_h_name[i], false); continue; }
        /* The layout's own dot radius, not a second copy of it. These were
         * 168 and PS_RING_R - 28 = 178, so every clearance pd_ring_layout()
         * proved was proved about a ring ten pixels from the drawn one. */
        const pr_point_t pt = pr_polar(ring.r_dot, home_dot_deg(i, n));
        /* The live watch is BIGGER as well as lit. The beam says which one
         * is listening; the dot should say the same thing on its own, for
         * the glance that lands on the rim rather than the middle. */
        const bool active = ((int)i == h->active);
        /* The watch being handed the radio stays small until the beam gets
         * there, then grows: s_h_dot_px is that, and the beam's business. A
         * hand-over this paint has not been told about yet (the beam is
         * aimed further down) draws one frame at rest size, never at the
         * last watch's. */
        const int size = (active && h->active == s_h_beam_at) ? s_h_dot_px
                                                              : HOME_DOT_PX;
        if (lv_obj_get_width(s_h_dot[i]) != size) {
            lv_obj_set_size(s_h_dot[i], size, size);
        }
        lv_obj_align(s_h_dot[i], LV_ALIGN_CENTER, pt.x - PR_CX, pt.y - PR_CY);
        set_bg(s_h_dot[i], home_dot_colour(h->state[i]));
        /* The ping is drawn in the dot's own colour, and only the listening
         * dot has one. */
        if (active) {
            const lv_color_t want = lv_color_hex(home_dot_colour(h->state[i]));
            if (!lv_color_eq(lv_obj_get_style_outline_color(s_h_dot[i], LV_PART_MAIN), want)) {
                lv_obj_set_style_outline_color(s_h_dot[i], want, 0);
            }
        } else if (lv_obj_get_style_outline_opa(s_h_dot[i], LV_PART_MAIN) != 0) {
            lv_obj_set_style_outline_opa(s_h_dot[i], LV_OPA_TRANSP, 0);
        }
        /* fade 0 = fresh. Never below 25%: a dot that faded to nothing would
         * read as "this watch is gone" rather than "not looked at lately". */
        const uint8_t f = h->fade[i];
        uint8_t opa = (f >= 3u) ? 64u : (uint8_t)(255u - f * 60u);
        if (active) opa = 255u;
        /* Asked first: a style set is a repaint whether or not it changed
         * anything, and this ran for every dot on every paint. */
        if (lv_obj_get_style_bg_opa(s_h_dot[i], LV_PART_MAIN) != opa) {
            lv_obj_set_style_bg_opa(s_h_dot[i], opa, 0);
        }
        show(s_h_dot[i], true);

        /* The name, for the ones the caller chose to name. Placed on the ring
         * layout's own radius for this index, which is what makes the stagger
         * work; faded with the dot, because a name drawn at full strength
         * beside a forty-second-old reading would claim the reading is live. */
        /* Chosen by the caller AND placeable at this position. See
         * pd_ring_label_fits(): capacity answers a different question. */
        /* MEASURED, NOT ASSUMED.
         *
         * This asked whether the WIDEST possible name would fit, for every
         * name - so "WARD" was refused wherever "SENTINEL" would not go. At
         * the sides of the ring that is the difference between a name and a
         * bare dot: a label there needs half its own width in radial
         * clearance from the dot, and half of forty is a great deal less than
         * half of seventy-four. The layout still CHOOSES its radii against the
         * widest, which stays conservative; only the question "does this
         * particular name fit here" uses this particular name. */
        unsigned nlen = 0;
        if (h->label[i]) {
            while (nlen < PD_RING_NAME_MAX && h->label[i][nlen]) {
                nlen++;
            }
        }
        const int16_t this_w = ps_text_w(PS_TYPE_LABEL, nlen);
        const bool named = h->label_on[i] && h->label[i] && h->label[i][0] &&
                           pd_ring_label_fits(&ring, i, n, this_w,
                                              (int16_t)PS_TYPE_PX[PS_TYPE_LABEL]);
        /* THE NAMES COME OFF THE RING, AND THAT IS THE FIX.
         *
         * Sixteen watch names do not fit on a 466 px circle - the layout
         * knows it, which is why there is capacity-aware, worst-first
         * selection machinery to choose a few. The real answer is that
         * none of them belong here. Photographed with the tally in place,
         * ROSTER sat on top of CENSUS and WATCH sat on top of NETWORKS:
         * two different things competing for the same ring, and the one
         * that lost was the one somebody actually wanted.
         *
         * You answer "is anything wrong" by counting the dots that are not
         * green. WHICH watch matters only once you have decided to look,
         * and then it is one name, in the middle, where there is room for
         * it. The previous design system reached the same conclusion and
         * the labels crept back.
         *
         * The selection machinery above is left intact and unused on
         * purpose: it is what the TOOLS drawer will need. */
        const bool draw_name = false;
        (void)named;
        show(s_h_name[i], draw_name);
        if (draw_name) {
            const int16_t lr = pd_ring_label_r(&ring, i);
            const pr_point_t lp = pr_polar(lr, home_dot_deg(i, n));
            /* Truncated to what the geometry can place; the full name is on
             * the browse card and the live face. See PD_RING_NAME_MAX. */
            char nm[PD_RING_NAME_MAX + 1];
            unsigned k = 0;
            while (k < PD_RING_NAME_MAX && h->label[i][k]) {
                nm[k] = h->label[i][k];
                k++;
            }
            nm[k] = '\0';
            set_text(s_h_name[i], nm);
            lv_obj_align(s_h_name[i], LV_ALIGN_CENTER, lp.x - PR_CX, lp.y - PR_CY);
            set_fg(s_h_name[i], active ? C_ACCENT : C_DIMMER);
            lv_obj_set_style_text_opa(s_h_name[i], opa, 0);
        }
    }

    const uint32_t rgb = ps_alert_colour(h->worst_state);
    aura_set(rgb);

    /* THE BEAM, swept to the watch holding the radio.
     *
     * The dots say what each watch last found; only this says which one is
     * listening NOW. Repositioned just when the active watch changes - the
     * arcs are otherwise untouched, so a steady screen invalidates nothing.
     *
     * It stops short of the dots on purpose. An earlier version reached past
     * them and lit every watch it crossed, which reads as six detectors
     * reporting at once - the exact claim the faded-dot scheme exists to
     * avoid making. */
    /* The bearing depends on how many dots share the ring as well as which
     * one is active: arming a watch moves every dot, and the beam with it. */
    if (h->active != s_h_beam_at || n != s_h_beam_n) {
        /* IT SWEEPS THERE. It used to be put there: ph_beam_deg() has eased
         * between two watches since it was written, and this called it with
         * the same watch twice, so the beam jumped. A ring that changed size
         * has moved every dot, and a beam that was off has nowhere to come
         * from; those two are still simply placed. */
        const int from = (n == s_h_beam_n && s_h_beam_at >= 0) ? s_h_beam_at : -1;
        s_h_beam_at = h->active;
        s_h_beam_n = n;
        const bool on = (h->active >= 0 && n > 0 && (unsigned)h->active < n);
        for (unsigned i = 0; i < HOME_BEAM_BANDS; i++) {
            show(s_h_beam[i], on);
        }
        if (on) {
            beam_aim(s_page[PAGE_HOME], from, h->active, n);
        } else {
            lv_anim_delete(s_page[PAGE_HOME], beam_sweep_cb);
            lv_anim_delete(s_page[PAGE_HOME], dot_pop_cb);
        }
    }
    for (unsigned i = 0; i < HOME_BEAM_BANDS; i++) {
        /* Bright at the lamp, almost gone at the rim. Same rule as above:
         * the colour is dirty-checked inside set_arc_rgb and the opacity
         * has to be, or three arcs invalidate themselves every frame for a
         * value that only changes when the verdict does. */
        set_arc_rgb(s_h_beam[i], rgb);
        if (lv_obj_get_style_arc_opa(s_h_beam[i], LV_PART_INDICATOR) !=
            (lv_opa_t)k_beam_opa[i]) {
            lv_obj_set_style_arc_opa(s_h_beam[i], (lv_opa_t)k_beam_opa[i],
                                     LV_PART_INDICATOR);
        }
    }

    set_text(s_h_clock, h->clock);
    if (h->mood < PH_MOOD_N) {
        keeper_mood(s_h_keeper, PH_KEEPER_VIEW_HOME, PAGE_HOME, (ph_mood_t)h->mood);
    }

    set_line_fit(s_h_word, PH_HOME_WORD_Y, PS_TYPE_HERO, PS_TYPE_BODY, h->headline);
    set_fg(s_h_word, (h->worst_state == 0) ? C_TEXT : rgb);
    /* WHAT THE KEEPER SAYS: what is going on, then what to do about it. */
    set_line_fit(s_h_plain, PH_HOME_SAY1_Y, PS_TYPE_LABEL, PS_TYPE_MICRO,
                 h->plain ? h->plain : "");
    set_line_fit(s_h_sub, PH_HOME_SAY2_Y, PS_TYPE_LABEL, PS_TYPE_MICRO,
                 h->sub ? h->sub : "");
    set_fg(s_h_sub, (h->worst_state == 0) ? C_DIM : rgb);
    for (unsigned i = 0; i < 6; i++) {
        show(s_h_tally_n[i], false);
    }
    set_line_fit(s_h_count, PH_HOME_COUNT_Y, PS_TYPE_MICRO, PS_TYPE_MICRO,
                 h->counts ? h->counts : "");

}

int pharos_hud_home_hit(int16_t x, int16_t y)
{
    if (!s_built || s_h_n == 0) return -1;
    /* Same layout the paint used, so the thing you press is the thing you
     * saw. A separate hit-test table is a second source of truth. */
    for (unsigned i = 0; i < s_h_n; i++) {
        /* PD_RING_DOT_R, not PS_RING_R - 28. They happen to be the same
         * number today and that is luck: this file has already shipped a
         * layout that proved its clearances about r=168 while the HUD drew
         * at 178, and the hit test is the half nobody photographs. The
         * thing you press must be derived from the thing you saw. */
        const pr_point_t pt = pr_polar(PD_RING_DOT_R, home_dot_deg(i, s_h_n));
        const int dx = (int)x - pt.x, dy = (int)y - pt.y;
        /* 30 px of slop, not 7: the dot is the TARGET, not the button. A
         * fingertip is ~9 mm and the dots are 14 px apart from nothing. */
        if (dx * dx + dy * dy <= 30 * 30) return (int)i;
    }
    return -1;
}

/* ---- BROWSE ----------------------------------------------------------- */

void pharos_hud_browse_family(int dom)
{
    if (!s_built) return;
    s_b_dom = dom;
    pharos_keeper_show_family(s_b_pic, PH_KEEPER_VIEW_BROWSE, (ph_domain_t)dom);
}

/* Split a summary onto two fixed lines at a word boundary. Fixed lines rather
 * than wrapping is lesson 3; splitting on a space rather than mid-word is
 * because "detec / tor" reads as a rendering fault. */
/* TWO LINES, EACH BUDGETED FOR WHERE IT IS ACTUALLY DRAWN.
 *
 * This took ONE cap and used it for both lines, and the caller measured it at
 * the first line's height. On a round panel the second line sits lower, where
 * the chord is shorter: 27 characters at PS_Y_ACTION against 20 at
 * PS_Y_ACTION2. So any second line between 21 and 27 characters was budgeted
 * as if it fitted and then silently ellipsized by the renderer underneath.
 *
 * Photographed on the Vigil face: "Trackers nearby, which is ordinary in a
 * public place" came out as "Trackers nearby, which is" over "ordinary in
 * a." - cut once by the splitter and again by the label, landing on a
 * sentence that reads as a broken screen rather than as advice.
 *
 * Each line now carries its own cap, and the break is chosen in proportion
 * to them rather than at the middle, so the wider line takes the larger
 * share. */
static void split_two(const char *s, unsigned cap_a, unsigned cap_b,
                      char *a, unsigned an, char *b, unsigned bn)
{
    a[0] = b[0] = '\0';
    if (!s || !*s) return;
    if (cap_a == 0u || cap_b == 0u) return;
    const unsigned len = (unsigned)strlen(s);
    if (len <= cap_a) { snprintf(a, an, "%s", s); return; }

    unsigned cut = cap_a;
    while (cut > 0 && s[cut] != ' ') cut--;
    if (cut == 0) cut = cap_a; /* one very long word: hard-cut it */

    /* Break at the space nearest the point that fills both lines equally,
     * among those where each side fits the line it will be drawn on.
     * Filling the first line to the brim instead stranded a single word
     * underneath it - "access point - tap for the" over "list". */
    {
        const unsigned mid =
            (unsigned)(((uint32_t)len * cap_a) / (cap_a + cap_b));
        unsigned best = 0;
        unsigned best_d = (unsigned)-1;
        for (unsigned i = 1; i < len; i++) {
            if (s[i] != ' ') continue;
            const unsigned first = i;             /* characters before it */
            const unsigned second = len - i - 1u; /* characters after it  */
            if (first > cap_a || second > cap_b) continue;
            const unsigned d = (i > mid) ? (i - mid) : (mid - i);
            if (d < best_d) { best_d = d; best = i; }
        }
        if (best) cut = best;
    }

    unsigned na = cut < an - 1 ? cut : an - 1;
    memcpy(a, s, na); a[na] = '\0';

    const char *rest = s + cut + (s[cut] == ' ' ? 1 : 0);
    snprintf(b, bn, "%.*s", (int)(bn - 1), rest);
    /* If the tail still will not fit, ellipsize rather than clip mid-glyph.
     * It is measured against the line it is DRAWN on, so the ellipsis lands
     * where the reader can see it was cut. */
    if (strlen(b) > cap_b && cap_b + 1u < bn) {
        b[cap_b - 1] = '.'; b[cap_b] = '.'; b[cap_b + 1] = '\0';
    }
}

void pharos_hud_browse(const char *name, const char *summary, const char *team,
                       unsigned index, unsigned total, uint32_t rgb)
{
    if (!s_built) return;
    page_show(PAGE_BROWSE);
    toast_tick();

    set_text_fit_r(s_b_name, PS_TYPE_TITLE, PH_DRAWER_NAME_Y, PS_INNER_R, name);
    set_fg(s_b_name, C_TEXT);

    char l1[40], l2[40];
    unsigned cap = ps_capacity(PS_TYPE_LABEL, PH_DRAWER_L2_Y + 8, PS_INNER_R);
    if (cap > 39u) cap = 39u;
    split_two(summary, cap, cap, l1, sizeof l1, l2, sizeof l2);
    set_text(s_b_l1, l1);
    set_text(s_b_l2, l2);

    char pos[40];
    snprintf(pos, sizeof pos, "%s \xC2\xB7 %u of %u", team ? team : "",
             index + 1u, total);
    set_text(s_b_pos, pos);

    set_bg(s_b_go, rgb ? rgb : C_ACCENT);
    set_arc_rgb(s_b_rim, rgb ? rgb : C_ACCENT);
    set_text(s_b_go_txt, "START");
}

/* ---- LIVE ------------------------------------------------------------- */

/* ---- STORY ------------------------------------------------------------ */

void pharos_hud_story(const char *title, const char *summary,
                      const struct pharos_hud_story_row *rows, unsigned n,
                      unsigned page, unsigned pages, uint8_t mood,
                      const char *hint)
{
    if (!s_built) return;
    page_show(PAGE_STORY);
    if (n > PHAROS_HUD_ROWS) n = PHAROS_HUD_ROWS;
    story_layout((pages <= 1u && n >= 1u) ? (int)n : PHAROS_HUD_ROWS);
    toast_tick();
    const bool empty = (n == 0 && page == 0);
    /* The same page serves WHAT I FOUND, the quick settings and the
     * detector list - one card design, one set of touch targets. */
    set_title_fit(s_st_title, PH_STORY_TITLE_Y, title ? title : "What I found");

    /* Not through the typesetter: on WHO AND WHAT this line is the name of
     * the thing, which is drawn as it was heard. */
    set_line_fit(s_st_sum, PH_STORY_SUM_Y, PS_TYPE_MICRO, PS_TYPE_MICRO,
                 summary ? summary : "");
    show(s_st_sum, !empty);
    /* Where a value ends: short of the chevrons if any row on the page has
     * one, so a page of settings and a reading among them still line up. */
    bool doors = false;
    for (unsigned i = 0; i < n; i++) {
        doors = doors || !rows[i].plain;
    }
    const int16_t pair_edge = doors ? PH_PAIR_EDGE_DOOR : PH_PAIR_EDGE;
    const int16_t pair_w = ph_list_pair_w((unsigned)s_st_shape, doors);
    for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) {
        const bool have = (i < n);
        show(s_st_card[i], have);
        s_st_still[i] = have && rows[i].still;
        if (!have) continue;
        const uint32_t c = rows[i].rgb;
        set_bg(s_st_card[i], ps_tint(c, 16));
        set_bg(s_st_bar[i], c);
        show(s_st_chev[i], !rows[i].plain);
        if (rows[i].value && rows[i].value[0]) {
            /* A label and its value: one line, and nothing over or beside
             * it but the chevron. */
            set_text(s_st_kick[i], "");
            set_text(s_st_age[i], "");
            story_pair(i, rows[i].name ? rows[i].name : "", rows[i].value,
                       pair_w, pair_edge, rows[i].value_rgb);
            continue;
        }
        const bool kicked = rows[i].kicker && rows[i].kicker[0];
        const bool aside = rows[i].age && rows[i].age[0];
        /* A ROW WITH ONE LINE HAS IT IN THE MIDDLE.
         *
         * A detector's row can be a whole sentence with no label over it
         * ("4 drop clients if hit"). Left where a name sits under its
         * kicker it hung in the lower half of an otherwise empty card. */
        story_row_lines(i, kicked ? ST_ROW_TWO : ST_ROW_SOLO);
        set_text(s_st_kick[i], kicked ? rows[i].kicker : "");
        set_fg(s_st_kick[i], c);
        set_text(s_st_name[i], rows[i].name ? rows[i].name : "");
        set_text(s_st_age[i], aside ? rows[i].age : "");
        {
            /* Only a row with nothing at its right edge may run on to it:
             * a fact with a reading beside it stops short of the reading.
             * Both lines, so a detector's long label is not cut where a
             * reading would have been. */
            const int16_t want = (rows[i].plain && !aside) ? s_st_full_w[i]
                                                           : s_st_txt_w[i];
            if (lv_obj_get_width(s_st_name[i]) != want) {
                lv_obj_set_width(s_st_name[i], want);
            }
            if (lv_obj_get_width(s_st_kick[i]) != want) {
                lv_obj_set_width(s_st_kick[i], want);
            }
        }
    }
    char foot[24];
    if (pages > 1) {
        snprintf(foot, sizeof foot, "page %u of %u", page + 1u, pages);
    } else {
        foot[0] = '\0';
    }
    set_text(s_st_foot, foot);
    set_text_ours(s_st_hint, hint ? hint
                        : empty ? "hold to go back" : "tap one for the full story");
    lv_obj_align(s_st_hint, LV_ALIGN_CENTER, 0,
                 empty ? PH_STORY_HINT_Y : PH_STORY_HINT_Y);

    show(s_st_keeper, empty);
    show(s_st_e1, empty);
    show(s_st_e2, empty);
    show(s_st_e3, empty);
    show(s_st_foot, !empty);
    if (empty) {
        const ph_mood_t m = (mood < PH_MOOD_N) ? (ph_mood_t)mood : PH_MOOD_READ_A;
        keeper_mood(s_st_keeper, PH_KEEPER_VIEW_STORY, s_current, m);
    }
}

/* ---- QUICK SETTINGS ---------------------------------------------------- */

void pharos_hud_tiles(const char *title, const char *summary,
                      const struct pharos_hud_tile tiles[PHAROS_HUD_TILES],
                      const char *hint)
{
    if (!s_built || !tiles) return;
    page_show(PAGE_STORY);
    story_layout(STORY_TILES);
    toast_tick();
    set_title_fit(s_st_title, PH_STORY_TITLE_Y, title ? title : "");
    set_line_fit_ours(s_st_sum, PH_STORY_SUM_Y, PS_TYPE_MICRO, PS_TYPE_MICRO,
                      summary ? summary : "");
    show(s_st_sum, true);
    for (unsigned i = 0; i < PHAROS_HUD_TILES; i++) {
        const struct pharos_hud_tile *t = &tiles[i];
        const uint32_t c = t->rgb;
        const unsigned lit = t->lit > 100u ? 100u : t->lit;
        show(s_st_card[i], true);
        set_bg(s_st_card[i], ps_tint(c, 13));
        /* THE FILL. A level reads as a level: the lit part of the tile is
         * as wide as the setting is high. It is never narrower than its own
         * rounded ends, or a low level would be drawn as a sliver. */
        show(s_st_bar[i], lit > 0u);
        if (lit > 0u) {
            int w = (int)(TILE_W * lit / 100u);
            if (w < 2 * TILE_R) w = 2 * TILE_R;
            if (lv_obj_get_width(s_st_bar[i]) != w) {
                lv_obj_set_width(s_st_bar[i], w);
            }
            set_bg(s_st_bar[i], c);
        }
        set_text(s_st_kick[i], t->label ? t->label : "");
        set_fg(s_st_kick[i], c);
        set_text_ours(s_st_name[i], t->value ? t->value : "");
        set_text_ours(s_st_age[i], t->note ? t->note : "");
    }
    set_text(s_st_foot, "");
    set_text_ours(s_st_hint, hint ? hint : "");
    show(s_st_keeper, false);
    show(s_st_e1, false);
    show(s_st_e2, false);
    show(s_st_e3, false);
    show(s_st_foot, false);
}

/* ---- CARD ------------------------------------------------------------- */

void pharos_hud_card(const struct pharos_hud_card *c)
{
    if (!s_built || !c) return;
    page_show(PAGE_CARD);
    toast_tick();
    aura_set(c->rgb);

    const ph_mood_t m = (c->mood < PH_MOOD_N) ? (ph_mood_t)c->mood : PH_MOOD_CALM;
    keeper_mood(s_c_keeper, PH_KEEPER_VIEW_CARD, PAGE_CARD, m);
    set_line_fit(s_c_kicker, PH_CARD_KICKER_Y, PS_TYPE_LABEL, PS_TYPE_MICRO,
                 c->kicker ? c->kicker : "");
    set_fg(s_c_kicker, c->rgb);
    {
        unsigned len = 0;
        while (c->kicker && c->kicker[len]) len++;
        const int w = ps_text_w(PS_TYPE_LABEL, len) + 28;
        if (lv_obj_get_width(s_c_pill) != w) {
            lv_obj_set_width(s_c_pill, w);
            lv_obj_align(s_c_pill, LV_ALIGN_CENTER, 0, PH_CARD_KICKER_Y);
        }
        set_bg(s_c_pill, ps_tint(c->rgb, 22));
    }
    set_line_scroll(s_c_title, PH_CARD_TITLE_Y, PS_TYPE_TITLE, PS_TYPE_LABEL,
                    c->title ? c->title : "");
    /* This line is the device's own words, except when it is "on <network>,
     * channel 6": a name is drawn as it was heard, and a network called
     * "Bob's - 5G" is not ours to give a better apostrophe. The page that
     * composed the line knows which it is. */
    if (c->when_heard) {
        set_line_fit(s_c_when, PH_CARD_WHEN_Y, PS_TYPE_MICRO, PS_TYPE_MICRO,
                     c->when ? c->when : "");
    } else {
        set_line_fit_ours(s_c_when, PH_CARD_WHEN_Y, PS_TYPE_MICRO, PS_TYPE_MICRO,
                          c->when ? c->when : "");
    }

    /* MORE TO SAY THAN FOUR LINES HOLD: THE TEXT TURNS ITS OWN PAGE.
     *
     * The engines write advice up to 256 characters and the card has room
     * for about a hundred. The rest used to be cut with a dot, and the page
     * that held the whole of it was a second screen nobody knew was there.
     * The block now wraps the whole sentence and shows it four lines at a
     * time, seven seconds a page - long enough to read a full page twice -
     * with "..." closing a page that has another behind it. */
    static char lines[CARD_PAGES * CARD_LINES][CARD_CAP + 4];
    const unsigned n = ps_wrap_even(c->explain ? c->explain : "", CARD_CAP,
                                    &lines[0][0], CARD_PAGES * CARD_LINES,
                                    (unsigned)sizeof lines[0]);
    const unsigned pages = n ? (n + CARD_LINES - 1u) / CARD_LINES : 1u;
    /* The pages share the lines evenly. Five lines used to turn as four and
     * one, and the second page was "manage it." alone on the glass, which
     * reads as a broken screen; three and two reads as a sentence. */
    const unsigned per = n ? (n + pages - 1u) / pages : CARD_LINES;
    const unsigned page = (pages > 1u)
        ? (unsigned)((lv_tick_get() / CARD_PAGE_MS) % pages) : 0u;
    for (unsigned i = 0; i < CARD_LINES; i++) {
        const unsigned at = page * per + i;
        if (i >= per || at >= n) {
            set_text(s_c_line[i], "");
            continue;
        }
        if (i == per - 1u && page + 1u < pages) {
            /* A page that ends on a full stop and has another behind it
             * was drawn "radio...." - the sentence's own stop and then the
             * mark for more. The mark replaces the stop. */
            char more[CARD_CAP + 8];
            size_t ln = strlen(lines[at]);
            while (ln && (lines[at][ln - 1] == '.' || lines[at][ln - 1] == ' ')) ln--;
            snprintf(more, sizeof more, "%.*s\xE2\x80\xA6", (int)ln, lines[at]);
            set_text(s_c_line[i], more);
        } else {
            set_text(s_c_line[i], lines[at]);
        }
    }
    const bool act = c->action && c->action[0];
    set_line_fit_ours(s_c_hint, PH_CARD_HINT_Y, PS_TYPE_MICRO, PS_TYPE_MICRO,
                      (!act && c->hint) ? c->hint : "");
    show(s_c_act, act);
    show(s_c_act_txt, act);
    show(s_zone_act, act);
    if (act) {
        set_text(s_c_act_txt, c->action);
        set_bg(s_c_act, C_ACCENT);
    }

    /* THE THING ITSELF, at the keeper's side: a camera, glasses, a drone, a
     * tag, hacking hardware - the Blender prop when the kind has one, else
     * the stroke glyph, drawn by the live face's identity renderer with the
     * same anchoring (see that note). Never both. */
    const lv_image_dsc_t *prop = pharos_prop_image((ph_prop_t)c->prop);
    if (prop) {
        if (c->prop != s_c_prop_kind) {
            s_c_prop_kind = c->prop;
            lv_image_set_src(s_c_prop, prop);
        }
        show(s_c_prop, true);
    } else {
        show(s_c_prop, false);
    }
    const ph_glyph_t *g = prop ? NULL : (const ph_glyph_t *)c->glyph;
    for (unsigned i = 0; i < PH_GLYPH_MAX; i++) {
        int16_t x0, y0, x1, y1;
        if (!g || !ph_glyph_stroke(g, i, 98, (int16_t)(PH_CARD_KEEPER_Y + 30),
                                   PH_GLYPH_SIZE + 10, &x0, &y0, &x1, &y1)) {
            show(s_c_glyph[i], false);
            continue;
        }
        const int16_t ax = (int16_t)(x0 < x1 ? x0 : x1);
        const int16_t ay = (int16_t)(y0 < y1 ? y0 : y1);
        const int16_t bw = (int16_t)(x0 < x1 ? x1 - x0 : x0 - x1);
        const int16_t bh = (int16_t)(y0 < y1 ? y1 - y0 : y0 - y1);
        s_c_glyph_pts[i][0].x = x0 - ax;
        s_c_glyph_pts[i][0].y = y0 - ay;
        s_c_glyph_pts[i][1].x = x1 - ax;
        s_c_glyph_pts[i][1].y = y1 - ay;
        lv_line_set_points(s_c_glyph[i], s_c_glyph_pts[i], 2);
        lv_obj_set_style_line_color(s_c_glyph[i], lv_color_hex(c->rgb), 0);
        lv_obj_set_size(s_c_glyph[i], (int16_t)(bw + 1), (int16_t)(bh + 1));
        lv_obj_align(s_c_glyph[i], LV_ALIGN_CENTER,
                     (int16_t)(ax + bw / 2), (int16_t)(ay + bh / 2));
        show(s_c_glyph[i], true);
    }
}

void pharos_hud_pager(int at)
{
    if (!s_built || at == s_pg_at) return;
    s_pg_at = at;
    const bool on = (at >= 0 && at < PAGER_N);
    for (unsigned i = 0; i < PAGER_N; i++) {
        show(s_pg[i], on && (int)i != at);
    }
    const int dx = on ? (at - (PAGER_N / 2)) * PAGER_DX : 0;
    lv_obj_align(s_tell, LV_ALIGN_CENTER, dx, PS_Y_TELL);
}

/* ---- charge ---------------------------------------------------------- */

void pharos_hud_battery_mode(pharos_batt_mode_t m)
{
    if (m < PHAROS_BATT_MODE_N && m != s_batt_mode) {
        s_batt_mode = m;
        s_batt_last = -2; /* force the next reading to repaint */
    }
}

void pharos_hud_battery(uint8_t pct, bool charging, bool present, bool approx,
                        bool external)
{
    if (!s_built) return;

    if (!present) {
        if (s_batt_last != -1) {
            show(s_batt_track, false);
            show(s_batt_fill, false);
            s_batt_want = false;
            show(s_batt_txt, false);
            s_batt_last = -1;
        }
        return;
    }
    if (pct > 100u) pct = 100u;

    /* Charging is a state, not a level, so it gets its own key rather than
     * sharing the level's. Packed into the dirty check so a steady battery
     * costs nothing per frame. */
    /* PLUGGED IN IS WORTH SAYING TOO. AUTO used to speak only while charging,
     * and a full pack on USB stops charging - so the reading vanished the
     * moment the battery was full and the operator read it as broken. */
    /* AUTO NOW MEANS "ON THE FRONT PAGE".
     *
     * It used to speak only when charging, plugged in or low, which left a
     * handheld with no answer to "how much battery is left?" most of the
     * time - the user asked for the percentage to simply be there. OFF still
     * hides it; AUTO and ALWAYS both show it on home. */
    const bool show_txt = (s_batt_mode != PHAROS_BATT_OFF);
    const int key = (int)pct + (charging ? 1000 : 0) + (approx ? 2000 : 0)
                  + (show_txt ? 4000 : 0) + (external ? 8000 : 0);
    if (key == s_batt_last) return;
    s_batt_last = key;

    show(s_batt_track, true);
    show(s_batt_fill, true);
    set_arc_value(s_batt_fill, pct);

    /* Green while it fills, then the ordinary chrome colour, and the warning
     * hues only when they are earned - the same contract every other reading
     * on this device follows. */
    const uint32_t rgb = (charging || external) ? PS_GOOD
                       : (pct <= 10u) ? PS_BAD
                       : (pct <= 25u) ? PS_WARN
                       : C_DIM;
    set_arc_rgb(s_batt_fill, rgb);

    /* THE TWO QUESTIONS THE CELL CANNOT ANSWER: what percentage, and is it
     * going up. AUTO speaks only when there is something to say.
     *
     * THE GROUP STAYS CENTRED EITHER WAY. With a reading beside it the cell
     * slides left so the pair is balanced about the vertical axis; alone, the
     * cell is the only thing there and sits on the axis itself. A chrome
     * element that jumps off-centre whenever it has something to say looks
     * like a layout fault rather than a design. */
    s_batt_want = show_txt;
    batt_place(s_current);
    const bool want = show_txt;
    if (want) {
        char b[24];
        /* A tilde is the whole apology: the pack voltage disagrees with the
         * gauge, so this is the gauge's opinion and not a measurement.
         *
         * The bolt is LVGL's own symbol, which tools/fonts/build_fonts.py
         * merges into every face. It was checked ON THE GLASS before being trusted, because a
         * glyph the font does not have renders as an empty box and "is it
         * charging" is exactly the question that must not be answered by a
         * box - which is why this used to spell out "CHG". */
        if (charging) {
            snprintf(b, sizeof b, LV_SYMBOL_CHARGE " %s%u%%", approx ? "~" : "",
                     (unsigned)pct);
        } else if (external) {
            /* On USB, charger idle: usually because it is full. The number
             * stays - "full" alone did not answer "how much". */
            snprintf(b, sizeof b, LV_SYMBOL_USB " %s%u%%", approx ? "~" : "",
                     (unsigned)pct);
        } else {
            snprintf(b, sizeof b, "%s%u%%", approx ? "~" : "", (unsigned)pct);
        }
        set_text(s_batt_txt, b);
        set_fg(s_batt_txt, rgb);
    }
}

/* ---- the guide -------------------------------------------------------
 *
 * The animations are the content. A sentence that says "press and hold to go
 * back" is a sentence somebody skims; an outline of the bottom strip with a
 * fingertip swelling inside it is a gesture somebody copies. So each step
 * points the same two objects - an outline and a fingertip - at the zone it is
 * teaching, and lets LVGL run the motion.
 *
 * All of it is LVGL-owned. Nothing here is driven from the UI loop, so a step
 * that is already on screen costs exactly nothing to "redraw". */

static void g_finger_size_cb(void *o, int32_t v)
{
    lv_obj_set_size((lv_obj_t *)o, v, v);
    lv_obj_set_style_radius((lv_obj_t *)o, LV_RADIUS_CIRCLE, 0);
}

static void g_x_cb(void *o, int32_t v)
{
    lv_obj_set_x((lv_obj_t *)o, v);
}

/* A tap: the fingertip swells and fades, forever, at one spot. */
static void g_pulse_at(int dx, int dy, int base, int peak, uint32_t period)
{
    lv_anim_delete(s_g_finger, NULL);
    lv_obj_align(s_g_finger, LV_ALIGN_CENTER, dx, dy);
    lv_obj_set_size(s_g_finger, base, base);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_g_finger);
    lv_anim_set_exec_cb(&a, g_finger_size_cb);
    lv_anim_set_values(&a, base, peak);
    lv_anim_set_duration(&a, period);
    lv_anim_set_reverse_duration(&a, period);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);

    lv_anim_t o;
    lv_anim_init(&o);
    lv_anim_set_var(&o, s_g_finger);
    lv_anim_set_exec_cb(&o, opa_anim_cb);
    lv_anim_set_values(&o, 200, 40);
    lv_anim_set_duration(&o, period);
    lv_anim_set_reverse_duration(&o, period);
    lv_anim_set_repeat_count(&o, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&o);
}

/* The two side zones, taught by moving the fingertip between them - because
 * the thing being explained is that there are TWO of them and they do
 * opposite things. A pulse on one side alone teaches half the gesture. */
static void g_sweep_sides(int dy)
{
    lv_anim_delete(s_g_finger, NULL);
    lv_obj_align(s_g_finger, LV_ALIGN_CENTER, -140, dy);
    lv_obj_set_size(s_g_finger, 54, 54);
    lv_obj_set_style_bg_opa(s_g_finger, 170, 0);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_g_finger);
    lv_anim_set_exec_cb(&a, g_x_cb);
    lv_anim_set_values(&a, -140, 140);
    lv_anim_set_duration(&a, 1100);
    lv_anim_set_reverse_duration(&a, 1100);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

static void g_y_cb(void *o, int32_t v)
{
    lv_obj_set_y((lv_obj_t *)o, v);
}

/* A pull: down, and down again. It never travels back up, because the
 * gesture does not. */
static void g_pull_down(void)
{
    lv_anim_delete(s_g_finger, NULL);
    lv_obj_align(s_g_finger, LV_ALIGN_CENTER, 0, -80);
    lv_obj_set_size(s_g_finger, 54, 54);
    lv_obj_set_style_bg_opa(s_g_finger, 170, 0);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_g_finger);
    lv_anim_set_exec_cb(&a, g_y_cb);
    lv_anim_set_values(&a, -80, 60);
    lv_anim_set_duration(&a, 900);
    lv_anim_set_repeat_delay(&a, 500);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

static void g_hide_all(void)
{
    show(s_g_ghost, false);
    show(s_g_finger, false);
    for (unsigned i = 0; i < 4; i++) {
        show(s_g_swatch[i], false);
        show(s_g_sw_txt[i], false);
        show(s_g_chip[i], false);
        show(s_g_chip_txt[i], false);
    }
    for (unsigned i = 0; i < 8; i++) show(s_g_dot[i], false);
}

static void g_ghost(int w, int h, int dx, int dy)
{
    lv_obj_set_size(s_g_ghost, w, h);
    lv_obj_align(s_g_ghost, LV_ALIGN_CENTER, dx, dy);
    show(s_g_ghost, true);
}

void pharos_hud_guide(const struct pharos_hud_guide *g)
{
    if (!s_built || !g) return;
    page_show(PAGE_GUIDE);
    toast_tick();
    s_g_hold = (g->step == 0u) || (g->teaches == (uint8_t)PH_TOUR_HOLD);

    set_text_fit(s_g_title, PS_TYPE_TITLE, PS_Y_GUIDE_TITLE, g->title);
    /* The keeper narrates the steps with no demonstration of their own. */
    {
        const bool k = (g->anim == PHAROS_GUIDE_ANIM_NONE);
        show(s_g_keeper, k);
        const ph_mood_t m = (g->mood < PH_MOOD_N) ? (ph_mood_t)g->mood : PH_MOOD_CALM;
        if (k) {
            keeper_mood(s_g_keeper, PH_KEEPER_VIEW_GUIDE, PAGE_GUIDE, m);
        }
    }
    /* The guide is the device talking, so its apostrophes are real ones.
     * Typeset first and fitted second: nothing here is near its limit, and
     * the fit must see the string that is drawn. */
    {
        char l1[96], l2[96];
        ps_typeset(g->line1 ? g->line1 : "", l1, sizeof l1);
        ps_typeset(g->line2 ? g->line2 : "", l2, sizeof l2);
        set_text_fit(s_g_l1, PS_TYPE_BODY, PS_Y_GUIDE_L1, l1);
        set_text_fit(s_g_l2, PS_TYPE_BODY, PS_Y_GUIDE_L2, l2);
    }
    set_text_fit(s_g_hint, PS_TYPE_LABEL, PS_Y_GUIDE_HINT, g->hint);

    /* Progress. Ten is the most the strip can hold at a legible spacing; a
     * longer guide would need a bar, and a guide longer than ten steps is a
     * manual nobody finishes anyway. */
    unsigned total = g->total > 10u ? 10u : g->total;
    for (unsigned i = 0; i < 10u; i++) {
        const bool on = i < total;
        show(s_g_pip[i], on);
        if (!on) continue;
        const int pitch = 18;
        const int dx = -(int)(total - 1u) * pitch / 2 + (int)i * pitch;
        lv_obj_align(s_g_pip[i], LV_ALIGN_CENTER, dx, PS_Y_GUIDE_PIPS);
        const bool here = (i == g->step);
        set_bg(s_g_pip[i], here ? C_ACCENT : C_TRACK);
        lv_obj_set_size(s_g_pip[i], here ? 12 : 8, here ? 12 : 8);
        lv_obj_set_style_radius(s_g_pip[i], LV_RADIUS_CIRCLE, 0);
    }

    /* Restarting an infinite animation every repaint would reset it to its
     * first frame ten times a second, which looks exactly like a stutter. */
    if ((int)g->step == s_g_step) return;
    s_g_step = (int)g->step;

    g_hide_all();

    switch (g->anim) {
    case PHAROS_GUIDE_ANIM_SIDES:
        /* No outline: it marked an edge to tap, and this step teaches a
         * swipe, which starts anywhere. */
        show(s_g_finger, true);
        g_sweep_sides(0);
        break;

    case PHAROS_GUIDE_ANIM_CENTRE:
        g_ghost(190, 190, 0, 0);
        show(s_g_finger, true);
        g_pulse_at(0, 0, 44, 96, 700);
        break;

    case PHAROS_GUIDE_ANIM_PULL:
        show(s_g_finger, true);
        g_pull_down();
        break;

    case PHAROS_GUIDE_ANIM_BOTTOM:
        g_ghost(280, 84, 0, 60);
        show(s_g_finger, true);
        g_pulse_at(0, 60, 40, 84, 700);
        break;

    case PHAROS_GUIDE_ANIM_HOLD:
        /* Slower and bigger than a tap, which is the entire difference being
         * taught. */
        g_ghost(190, 190, 0, 0);
        show(s_g_finger, true);
        g_pulse_at(0, 0, 40, 150, 1500);
        break;

    case PHAROS_GUIDE_ANIM_VERDICT: {
        static const char *k_meaning[4] = {
            /* The four words the front page uses, so the key names what the
             * reader is about to see. */
            "all quiet",
            "worth a look",
            "take care",
            "act on this",
        };
        for (unsigned i = 0; i < 4; i++) {
            show(s_g_swatch[i], true);
            show(s_g_sw_txt[i], true);
            set_text(s_g_sw_txt[i], k_meaning[i]);
        }
        break;
    }

    case PHAROS_GUIDE_ANIM_RING: {
        /* One dot per watch, and the point of the picture is that you count
         * the ones that are not green. */
        static const uint8_t k_state[8] = { 0, 0, 0, 1, 0, 0, 3, 0 };
        for (unsigned i = 0; i < 8; i++) {
            const float deg = 225.0f + 270.0f * (float)i / 7.0f;
            const pr_point_t pt = pr_polar(96, deg);
            lv_obj_align(s_g_dot[i], LV_ALIGN_CENTER,
                         pt.x - PR_CX, pt.y - PR_CY);
            set_bg(s_g_dot[i], home_dot_colour(k_state[i]));
            lv_obj_set_size(s_g_dot[i], k_state[i] ? 22 : 16,
                            k_state[i] ? 22 : 16);
            lv_obj_set_style_radius(s_g_dot[i], LV_RADIUS_CIRCLE, 0);
            show(s_g_dot[i], true);
        }
        break;
    }

    case PHAROS_GUIDE_ANIM_CHIPS: {
        /* Two lit, two not - so the difference is visible rather than
         * asserted. */
        static const bool k_lit[4] = { true, true, false, false };
        for (unsigned i = 0; i < 4; i++) {
            show(s_g_chip[i], true);
            show(s_g_chip_txt[i], true);
            set_bg(s_g_chip[i], k_lit[i] ? ps_tint(PS_BAD, 40) : C_TRACK2);
            set_fg(s_g_chip_txt[i], k_lit[i] ? PS_BAD : C_DIMMER);
        }
        break;
    }

    case PHAROS_GUIDE_ANIM_NONE:
    default:
        break;
    }
}

/* ---- colour bars ------------------------------------------------------ */

void pharos_hud_colourbars(void)
{
    if (!s_built) return;
    page_show(PAGE_BARS);
}

#else /* !ESP_PLATFORM - the host build has no panel */

bool pharos_hud_create(void) { return false; }
void pharos_hud_rebuild(void) {}
bool pharos_hud_present(void) { return false; }
void pharos_hud_set_nav_cb(pharos_hud_nav_cb_t cb) { (void)cb; }
void pharos_hud_set_row_cb(pharos_hud_row_cb_t cb) { (void)cb; }
void pharos_hud_set_home_cb(pharos_hud_home_cb_t cb) { (void)cb; }
bool pharos_hud_holding(void) { return false; }
void pharos_hud_toast(const char *msg) { (void)msg; }
void pharos_hud_tick(void) {}
void pharos_hud_home(const struct pharos_hud_home *h) { (void)h; }
int pharos_hud_home_hit(int16_t x, int16_t y) { (void)x; (void)y; return -1; }
void pharos_hud_browse(const char *name, const char *summary, const char *team,
                       unsigned index, unsigned total, uint32_t rgb)
{
    (void)name; (void)summary; (void)team; (void)index; (void)total; (void)rgb;
}
void pharos_hud_fx_off(uint32_t mask) { (void)mask; }
void pharos_hud_hold_show(int v) { (void)v; }
void pharos_hud_splash(const char *version, bool fence_clean)
{
    (void)version; (void)fence_clean;
}
void pharos_hud_colourbars(void) {}
void pharos_hud_battery(uint8_t p, bool c, bool q, bool a, bool e)
{ (void)p; (void)c; (void)q; (void)a; (void)e; }
/* The no-panel build needs one of these for every entry point the real build
 * has, which is what check_sources.sh stage 6 exists to prove. This one was
 * missing from the moment the battery gained a mode, and CI has been red on it
 * since. */
void pharos_hud_battery_mode(pharos_batt_mode_t m) { (void)m; }
void pharos_hud_guide(const struct pharos_hud_guide *g) { (void)g; }
void pharos_hud_card(const struct pharos_hud_card *c) { (void)c; }
void pharos_hud_pager(int at) { (void)at; }
void pharos_hud_browse_family(int dom) { (void)dom; }
void pharos_hud_story(const char *t, const char *s,
                      const struct pharos_hud_story_row *r, unsigned n,
                      unsigned p, unsigned ps, uint8_t m, const char *h)
{ (void)t; (void)s; (void)r; (void)n; (void)p; (void)ps; (void)m; (void)h; }
void pharos_hud_tiles(const char *t, const char *s,
                      const struct pharos_hud_tile tl[PHAROS_HUD_TILES],
                      const char *h)
{ (void)t; (void)s; (void)tl; (void)h; }

#endif /* ESP_PLATFORM */

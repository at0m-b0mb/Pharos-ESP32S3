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

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"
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
    PAGE_LIVE,
    PAGE_DETAIL,
    PAGE_GUIDE,
    PAGE_ADVICE,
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

/* The aura: three nested discs whose COLOUR is the verdict. Opacity is fixed
 * at build time and never touched, so changing the verdict invalidates three
 * fills and nothing else. A radial gradient would be one object and would
 * recompute every frame; this is the cheap way to get a soft falloff. */
#define AURA_N 7
static lv_obj_t *s_aura[AURA_N];
static uint32_t s_aura_rgb = 0xFFFFFFFFu;

/* LIVE */
static lv_obj_t *s_l_ctx, *s_l_sim, *s_l_word, *s_l_score, *s_l_detail;
static lv_obj_t *s_l_why, *s_l_action, *s_l_action2;
/* THE FULL SENTENCE, NOT THE FIRST TWENTY CHARACTERS OF IT.
 *
 * The face ended in one line in the narrow bottom notch, so the one thing a
 * person needs - what to do - arrived as "Trackers nearby - ord...". The rows
 * from PH_Y_EVIDENCE down have been empty since the evidence bar moved to the
 * detail page; the advice is wrapped into them now, under one line naming
 * what this face is FOR. */
#define LIVE_SAY_N 3
/* THE KEEPER ON EVERY SENSOR FACE. On a gauge or a state face it takes the
 * number's place - the arc already draws the score, and the score moves into
 * the caption - and wears the face's own verdict, animated like home. A count
 * face keeps its number: there the number IS the answer. */
static lv_obj_t *s_l_keeper;
static ph_mood_t s_l_mood = PH_MOOD_N;
/* The action button, its touch target, and what it says. */
static lv_obj_t *s_l_act, *s_l_act_txt, *s_zone_act;
static const char *s_l_act_label;
static lv_obj_t *s_l_say[LIVE_SAY_N];
static lv_obj_t *s_l_purpose;
static const char *s_l_purpose_txt;

/* THE ADVICE PAGE.
 *
 * The face can show two lines of advice and the engines write a hundred
 * characters. The wide middle of the circle holds forty characters a line, so
 * the whole sentence lives here instead of being cut at the bottom of the
 * glass where there is no room for it. */
#define HUD_ADVICE_LINES 7
#define HUD_ADVICE_CAP   40
#define HUD_ADVICE_STEP  28
static lv_obj_t *s_a_title, *s_a_band, *s_a_line[HUD_ADVICE_LINES], *s_a_hint;
static lv_obj_t *s_l_ring, *s_l_track, *s_l_ceil;
static uint8_t s_ribbon_level[PHAROS_DISP_HISTORY];

/* ---- HALO: the identity row ----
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
static lv_obj_t *s_l_glyph[PH_GLYPH_MAX];
static lv_point_precise_t s_l_glyph_pts[PH_GLYPH_MAX][2];
/* The card's picture of what was found, drawn at the keeper's side. */
static lv_obj_t *s_c_glyph[PH_GLYPH_MAX];
static lv_point_precise_t s_c_glyph_pts[PH_GLYPH_MAX][2];
static lv_obj_t *s_l_name;
static int s_l_glyph_dom = -1;   /* what is drawn now, so a repaint is free */
/* ...and the name length it was placed against. The mark's x depends on how
 * wide the NAME is, so keying the cache on the domain alone left SURVEY's
 * mark where AUDIT's shorter name had put it - both are SYSTEM - and the
 * glyph sat on the S. Photographed in the 2026-11-30 sweep. */
static int s_l_glyph_len = -1;

/* ---- HALO: the pulse and the evidence bar ---- */
static lv_obj_t *s_l_pulse[PHAROS_DISP_HISTORY];
static lv_obj_t *s_l_base;
static lv_obj_t *s_l_ev[PH_EV_MAX], *s_l_ev_txt[PH_EV_MAX];
static int16_t s_l_ev_x[PH_EV_MAX], s_l_ev_w[PH_EV_MAX];
static lv_obj_t *s_l_stop[3];

/* HOME */
static lv_obj_t *s_h_dot[PHAROS_HUD_HOME_MAX];
static lv_obj_t *s_h_name[PHAROS_HUD_HOME_MAX];
/* The keeper, and the mood it is currently showing (PH_MOOD_N = none yet).
 * Compared before every set_src: an image source change invalidates the
 * whole sprite, and at 20 Hz that is lesson 3 of this file all over again. */
static lv_obj_t *s_h_keeper;
static ph_mood_t s_h_keeper_mood = PH_MOOD_N;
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
static const uint8_t k_beam_deg[HOME_BEAM_BANDS] = { 52, 38, 25, 13 };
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
#define HOME_BEAM_R0 172
#define HOME_BEAM_R1 196
static lv_obj_t *s_h_beam[HOME_BEAM_BANDS];
static int s_h_beam_at = -1;
static unsigned s_h_beam_n; /* the ring size the beam was aimed for */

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
static ph_mood_t s_c_mood = PH_MOOD_N;
static int16_t s_st_txt_w[PHAROS_HUD_ROWS], s_st_full_w[PHAROS_HUD_ROWS];

/* WHAT I FOUND, as a page of its own rather than a borrowed table.
 *
 * It was the sensor detail page with "WHAT / LAST SEEN" column heads - an
 * engineer's spreadsheet of the one list a person actually reads. Each find
 * is a card now: tinted by how much it matters, its kind on top in its own
 * colour, its name, how long ago, and a chevron saying it opens. The cards
 * sit exactly on the detail page's row zones, so the touch targets are the
 * ones the device already has. Empty, the keeper reads and says it is
 * listening - a blank black page reads as broken. */
static lv_obj_t *s_st_title, *s_st_sum, *s_st_foot, *s_st_hint;
static lv_obj_t *s_st_card[PHAROS_HUD_ROWS], *s_st_bar[PHAROS_HUD_ROWS];
static lv_obj_t *s_st_kick[PHAROS_HUD_ROWS], *s_st_name[PHAROS_HUD_ROWS];
static lv_obj_t *s_st_age[PHAROS_HUD_ROWS], *s_st_chev[PHAROS_HUD_ROWS];
static lv_obj_t *s_st_keeper, *s_st_e1, *s_st_e2, *s_st_e3;
static ph_mood_t s_st_mood = PH_MOOD_N;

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

/* DETAIL */
static lv_obj_t *s_d_title, *s_d_hl, *s_d_hr, *s_d_page, *s_d_empty;
static lv_obj_t *s_d_card[PHAROS_HUD_ROWS];
static lv_obj_t *s_d_left[PHAROS_HUD_ROWS], *s_d_right[PHAROS_HUD_ROWS];
static lv_obj_t *s_d_chev[PHAROS_HUD_ROWS], *s_d_stripe[PHAROS_HUD_ROWS];

/* GUIDE */
static lv_obj_t *s_g_ghost;                 /* outline of the zone taught  */
static lv_obj_t *s_g_finger;                /* the pulsing fingertip       */
static lv_obj_t *s_g_title, *s_g_l1, *s_g_l2, *s_g_hint;
/* The keeper narrates the steps that have no demonstration of their own. */
static lv_obj_t *s_g_keeper;
static ph_mood_t s_g_mood = PH_MOOD_N;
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
    if (cut == 0u) cut = n;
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

/* FOR A LABEL THAT IS NOT ON THE VERTICAL AXIS.
 *
 * set_text_fit() measures the chord at dx = 0, which is the right question
 * only for text centred on the axis. The detail page's column headers sit at
 * -72 and +72 and were fitted with the on-axis version, so a header long
 * enough to use its full allowance reached 72 px further left than the chord
 * had room for and ran off the glass. See ps_capacity_at(). */
static void set_text_fit_off(lv_obj_t *o, ps_type_t t, int16_t dx, int16_t dy,
                             const char *s)
{
    if (!o) return;
    if (!s || !*s) { set_text(o, ""); return; }

    const unsigned cap = ps_capacity_at(t, dx, dy, PR_SAFE_R);
    const unsigned len = (unsigned)strlen(s);
    if (cap == 0u) { set_text(o, ""); return; }
    if (len <= cap) { set_text(o, s); return; }

    char buf[64];
    unsigned n = cap < sizeof(buf) - 2u ? cap : (unsigned)sizeof(buf) - 2u;
    /* TWO dots, not one: a single full stop at the end of a truncated header
     * reads as the end of a sentence rather than as "there was more". */
    if (n > 2u) n -= 2u;
    memcpy(buf, s, n);
    buf[n] = '.';
    buf[n + 1u] = '.';
    buf[n + 2u] = '\0';
    set_text(o, buf);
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
    for (unsigned i = 0; i < n; i++) {
        if (!objs[i]) continue;
        lv_anim_delete(objs[i], text_opa_anim_cb);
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

static const lv_font_t *font_of(ps_type_t t)
{
    switch (t) {
    case PS_TYPE_MICRO:  return &lv_font_montserrat_14;
    case PS_TYPE_LABEL:  return &lv_font_montserrat_16;
    case PS_TYPE_BODY:   return &lv_font_montserrat_20;
    case PS_TYPE_TITLE:  return &lv_font_montserrat_28;
    case PS_TYPE_HERO:   return &lv_font_montserrat_36;
    case PS_TYPE_METRIC: return &lv_font_montserrat_48;
    default:             return &lv_font_montserrat_16;
    }
}

/* The one place a lens' stated tone becomes a colour, so red means the same
 * thing on every page in the product. */
static uint32_t tone_colour(pharos_tone_t t)
{
    switch (t) {
    case PHAROS_TONE_GOOD: return PS_GOOD;
    case PHAROS_TONE_WARN: return PS_WARN;
    case PHAROS_TONE_BAD:  return PS_BAD;
    case PHAROS_TONE_DIM:  return C_DIMMER;
    /* The instrument talking about itself. See PHAROS_TONE_LIMIT. */
    case PHAROS_TONE_LIMIT: return C_ACCENT;
    case PHAROS_TONE_NEUTRAL:
    default:               return C_TEXT;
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

/* One stroke of a glyph, anchored at its OWN bounding box.
 *
 * The points are relative to the object's position, so the box is the
 * stroke's own extent and not the panel's. Giving an lv_line absolute
 * coordinates gives it a screen-sized box, and then redrawing one 9 px mark
 * invalidates the whole face - which is the mechanism behind the frame drop
 * this design system was built to fix. */
static lv_obj_t *mk_stroke(lv_obj_t *parent, unsigned slot)
{
    lv_obj_t *o = lv_line_create(parent);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_line_width(o, 2, 0);
    lv_obj_set_style_line_rounded(o, true, 0);
    s_l_glyph_pts[slot][0].x = 0;
    s_l_glyph_pts[slot][0].y = 0;
    s_l_glyph_pts[slot][1].x = 0;
    s_l_glyph_pts[slot][1].y = 0;
    lv_line_set_points(o, s_l_glyph_pts[slot], 2);
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    return o;
}

/* Draw the identity row for a lens: the domain's mark, then the lens name.
 *
 * Does nothing at all when the domain has not changed, which is the common
 * case - the row is identical for every frame a lens is up, and for every
 * other lens in the same family. */
static void ident_set(const char *lens_id, const char *name)
{
    const ph_domain_t dom = ph_domain_of(lens_id);
    const uint32_t rgb = ph_domain_colour(dom);

    const int nlen = (int)(name ? strlen(name) : 0);
    if ((int)dom != s_l_glyph_dom || nlen != s_l_glyph_len) {
        s_l_glyph_dom = (int)dom;
        s_l_glyph_len = nlen;
        const ph_glyph_t *g = ph_glyph_of_domain(dom);

        /* The whole group is centred, so the mark's x depends on how wide
         * the NAME is. Measured with ps_text_w, which is the same estimate
         * the host test proved the band against. */
        const int tw = ps_text_w(PS_TYPE_TITLE,
                                 (unsigned)(name ? strlen(name) : 0));
        const int total = PH_GLYPH_SIZE + PH_IDENT_GAP + tw;
        const int gx = -total / 2 + PH_GLYPH_SIZE / 2;

        for (unsigned i = 0; i < PH_GLYPH_MAX; i++) {
            int16_t x0, y0, x1, y1;
            if (!s_l_glyph[i]) {
                continue;
            }
            if (!ph_glyph_stroke(g, i, (int16_t)gx, (int16_t)PH_Y_IDENT,
                                 PH_GLYPH_SIZE, &x0, &y0, &x1, &y1)) {
                show(s_l_glyph[i], false);
                continue;
            }
            /* ANCHOR AT THE STROKE'S OWN BOX, AND MIND WHICH CORNER EACH
             * COORDINATE SYSTEM MEANS.
             *
             * The points are relative to the object's TOP-LEFT, while
             * lv_obj_align(LV_ALIGN_CENTER, dx, dy) places the object's
             * CENTRE. Passing the top-left corner to a centre-aligning call
             * shifts every stroke by half its own length - and because each
             * stroke of a glyph has a different length, they shift by
             * different amounts and the mark comes apart. Photographed off
             * the glass, the Wi-Fi arcs drew as a row of unrelated vertical
             * bars. The render could not show it: the display list has no
             * widget origin, so this is purely an LVGL mistake. */
            const int16_t ax = (int16_t)(x0 < x1 ? x0 : x1);
            const int16_t ay = (int16_t)(y0 < y1 ? y0 : y1);
            const int16_t bw = (int16_t)(x0 < x1 ? x1 - x0 : x0 - x1);
            const int16_t bh = (int16_t)(y0 < y1 ? y1 - y0 : y0 - y1);
            s_l_glyph_pts[i][0].x = x0 - ax;
            s_l_glyph_pts[i][0].y = y0 - ay;
            s_l_glyph_pts[i][1].x = x1 - ax;
            s_l_glyph_pts[i][1].y = y1 - ay;
            lv_line_set_points(s_l_glyph[i], s_l_glyph_pts[i], 2);
            lv_obj_set_style_line_color(s_l_glyph[i], lv_color_hex(rgb), 0);
            /* An explicit size rather than LV_SIZE_CONTENT: a zero-length
             * stroke is a dot, and a content-sized box around two identical
             * points is zero by zero, which draws nothing at all. */
            lv_obj_set_size(s_l_glyph[i], (int16_t)(bw + 1), (int16_t)(bh + 1));
            lv_obj_align(s_l_glyph[i], LV_ALIGN_CENTER,
                         (int16_t)(ax + bw / 2), (int16_t)(ay + bh / 2));
            show(s_l_glyph[i], true);
        }
        lv_obj_align(s_l_name, LV_ALIGN_CENTER,
                     gx + PH_GLYPH_SIZE / 2 + PH_IDENT_GAP + tw / 2,
                     PH_Y_IDENT);
        set_fg(s_l_name, rgb);
    }
    set_text(s_l_name, name ? name : "");
}

/* One bar of the pulse. Dirty-checked on its own level, because sixteen bars
 * written every frame with the value they already hold is sixteen pointless
 * invalidations - which is lesson 3 in this file. */
static void pulse_set(unsigned i, uint8_t level, uint32_t rgb)
{
    if (!s_l_pulse[i] || s_ribbon_level[i] == level) {
        return;
    }
    s_ribbon_level[i] = level;

    int16_t x, y, w, h;
    if (!ph_pulse_bar(i, PHAROS_DISP_HISTORY, level, 0, PH_Y_PULSE,
                      &x, &y, &w, &h)) {
        show(s_l_pulse[i], false);
        return;
    }
    /* Older is dimmer, so the pulse reads as time flowing toward now. A flat
     * intensity made it read as a static pattern rather than as history. */
    const uint8_t age = (uint8_t)(90u + (165u * i) / (PHAROS_DISP_HISTORY - 1u));
    /* A quiet second is a faint tick on the baseline. At the old opacity a
     * quiet minute drew a row of dashes that read as a broken element over
     * the headline on every calm face. */
    lv_obj_set_style_bg_opa(s_l_pulse[i], level ? age : 28u, 0);
    lv_obj_set_size(s_l_pulse[i], w, h);
    /* Bars grow upward from a common baseline, so the ANCHOR is the bar's
     * own centre - which moves as it grows. */
    lv_obj_align(s_l_pulse[i], LV_ALIGN_CENTER, x + w / 2, y + h / 2);
    set_bg(s_l_pulse[i], level ? rgb : C_TRACK);
}

/* The evidence bar: width is contribution, fill is confidence.
 *
 * Laid out by ph_ev_layout, which is host-tested, and applied here with a
 * dirty check on each segment's geometry - a segment whose weight has not
 * moved must not be re-laid-out, or the bar invalidates its whole row five
 * times a second for no change. */
static void evidence_set(const struct pharos_lens_display *d, uint32_t rgb)
{
    const int16_t avail = (int16_t)(ph_band_halfwidth(PH_Y_EVIDENCE, PH_EV_H) * 2);

    uint8_t w[PHAROS_DISP_FAMILIES];
    ph_conf_t conf[PHAROS_DISP_FAMILIES];
    unsigned nfam = 0;
    for (unsigned i = 0; i < PHAROS_DISP_FAMILIES; i++) {
        const bool lit = ((d->families >> i) & 1u) != 0u;
        /* The engines do not publish per-family point totals yet, so a lit
         * family is worth its share of the raw score and an unlit one
         * nothing. That is strictly more than the four on/off chips said,
         * and when the engines do publish weights this is the only line
         * that changes. */
        w[i] = (uint8_t)(lit ? (d->raw_score ? d->raw_score : 20u) : 0u);
        conf[i] = lit ? PH_CONF_HIGH : PH_CONF_MED;
        if (d->fam_label[i]) {
            nfam = i + 1;
        }
    }

    ph_ev_seg_t seg[PH_EV_MAX];
    unsigned dropped = 0;
    const unsigned n = nfam ? ph_ev_layout(w, nfam, d->families, conf, avail,
                                           seg, PH_EV_MAX, &dropped)
                            : 0;

    for (unsigned i = 0; i < PH_EV_MAX; i++) {
        if (i >= n) {
            show(s_l_ev[i], false);
            show(s_l_ev_txt[i], false);
            s_l_ev_w[i] = 0;
            continue;
        }
        const ph_ev_seg_t *g = &seg[i];
        /* ph_ev_layout works in screen coordinates; the widgets are centred,
         * so take the offset from the middle. */
        const int16_t dx = (int16_t)(g->x + g->w / 2 - PR_CX);
        if (s_l_ev_x[i] != dx || s_l_ev_w[i] != g->w) {
            s_l_ev_x[i] = dx;
            s_l_ev_w[i] = g->w;
            lv_obj_set_size(s_l_ev[i], g->w, PH_EV_H);
            lv_obj_set_style_radius(s_l_ev[i], PH_EV_H / 2, 0);
            lv_obj_align(s_l_ev[i], LV_ALIGN_CENTER, dx, PH_Y_EVIDENCE);
            lv_obj_align(s_l_ev_txt[i], LV_ALIGN_CENTER, dx, PH_Y_EVLABEL);
        }
        show(s_l_ev[i], true);
        show(s_l_ev_txt[i], true);

        if (!g->lit) {
            /* A family that did not fire is a GROOVE, not a gap. "Shape
             * never fired" is most of why a verdict stayed low. */
            set_bg(s_l_ev[i], C_TRACK2);
            lv_obj_set_style_bg_opa(s_l_ev[i], LV_OPA_COVER, 0);
            lv_obj_set_style_border_opa(s_l_ev[i], LV_OPA_TRANSP, 0);
        } else if (ph_conf_outline_only(g->conf)) {
            /* LOW is a different KIND of mark, not a fainter one: two greys
             * cannot be told apart at arm's length on this panel. */
            lv_obj_set_style_bg_opa(s_l_ev[i], LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(s_l_ev[i], 2, 0);
            lv_obj_set_style_border_color(s_l_ev[i], lv_color_hex(rgb), 0);
            lv_obj_set_style_border_opa(s_l_ev[i], 200, 0);
        } else {
            set_bg(s_l_ev[i], rgb);
            lv_obj_set_style_bg_opa(s_l_ev[i],
                (lv_opa_t)(ph_conf_fill_pct(g->conf) * 255 / 100), 0);
            lv_obj_set_style_border_opa(s_l_ev[i], LV_OPA_TRANSP, 0);
        }

        const char *lab = d->fam_label[g->family];
        set_text(s_l_ev_txt[i], lab ? lab : "");
        set_fg(s_l_ev_txt[i], g->lit ? rgb : C_DIMMER);
    }
}

static void aura_build(lv_obj_t *parent)
{
    /* FIVE LAYERS, NOT THREE. Three showed as three visible rings on the
     * first render - a 66 px step between discs is a hard edge, not a
     * falloff. Five at ~33 px with gentler opacity reads as a glow. */
    /* SEVEN LAYERS. Three showed as three rings; five still stepped
     * visibly on a 300 px disc. Seven at ~20 px with a shallow opacity ramp
     * is below the point the eye resolves a band. */
    const int r[AURA_N] = { PS_AURA_R, 134, 118, 102, 86, 70, 54 };
    const uint8_t opa[AURA_N] = { 28, 32, 36, 40, 44, 48, 52 };
    for (unsigned i = 0; i < AURA_N; i++) {
        s_aura[i] = mk_surface(parent, r[i] * 2, r[i] * 2, 0, 0,
                               ps_tint(PS_GOOD, 42), opa[i], LV_RADIUS_CIRCLE);
    }
}

static void aura_set(uint32_t rgb)
{
    if (rgb == s_aura_rgb) return; /* the whole point: verdicts change rarely */
    s_aura_rgb = rgb;
    /* Mixed towards black so the hero text stays the brightest thing inside
     * it. An aura at full strength turns the word into a silhouette. */
    const uint8_t mix[AURA_N] = { 16, 20, 24, 28, 33, 38, 44 };
    for (unsigned i = 0; i < AURA_N; i++) {
        set_bg(s_aura[i], ps_tint(rgb, mix[i]));
    }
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

/* The splash intro: 0 asleep, 1 lit and smiling, 2 sparkling, 3 smiling.
 * Dirty-checked - the anim calls this every frame and a set_src invalidates
 * a 168x220 image each time. */
static void splash_step_cb(void *obj, int32_t v)
{
    const unsigned step = (v <= 0) ? 0u : (v == 1) ? 1u : (v == 2) ? 2u : 1u;
    if (step == s_s_step) return;
    s_s_step = step;
    lv_image_set_src((lv_obj_t *)obj, pharos_keeper_splash(step));
}

static void float_cb(void *obj, int32_t v)
{
    lv_obj_set_style_translate_y((lv_obj_t *)obj, v, 0);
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

static bool mood_is_alarm(ph_mood_t m)
{
    return m == PH_MOOD_ALARM || m == PH_MOOD_ALARM_FLASH;
}

/* ---- pages ------------------------------------------------------------ */

static void zones_mode(bool detail);

static void page_show(hud_page_t want)
{
    if (want == s_current) return;
    for (unsigned i = 0; i < PAGE_N; i++) {
        show(s_page[i], i == (unsigned)want);
    }
    /* The aura belongs to HOME and LIVE. On BROWSE and DETAIL it would be
     * colour with nothing to say. */
    const bool aura_on = (want == PAGE_HOME || want == PAGE_LIVE ||
                          want == PAGE_CARD);
    for (unsigned i = 0; i < AURA_N; i++) show(s_aura[i], aura_on);
    show(s_tell, want != PAGE_SPLASH && want != PAGE_BARS);
    batt_place(want);
    zones_mode(want == PAGE_DETAIL || want == PAGE_STORY);
    show(s_zone_start, want == PAGE_BROWSE);
    if (want != PAGE_LIVE) show(s_zone_act, false);
    s_current = want;

    /* Whichever labels carry this page's meaning. Deliberately few. */
    switch (want) {
    case PAGE_HOME: {
        lv_obj_t *const o[] = { s_h_word, s_h_sub };
        fade_in(o, 2);
        keeper_pop(s_h_keeper, 256);
        break;
    }
    case PAGE_BROWSE: {
        lv_obj_t *const o[] = { s_b_name, s_b_l1, s_b_l2 };
        fade_in(o, 3);
        break;
    }
    case PAGE_LIVE: {
        lv_obj_t *const o[] = { s_l_word, s_l_score };
        fade_in(o, 2);
        keeper_pop(s_l_keeper, PH_LIVE_KEEPER_SCALE);
        break;
    }
    case PAGE_DETAIL: {
        lv_obj_t *const o[] = { s_d_title, s_d_hl, s_d_hr };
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
        keeper_pop(s_st_keeper, 256);
        break;
    }
    case PAGE_CARD: {
        lv_obj_t *const o[] = { s_c_kicker, s_c_title, s_c_line[0] };
        fade_in(o, 3);
        keeper_pop(s_c_keeper, 256);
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

/* The pressed look, for whichever control the finger is actually on. Only
 * the START pill has a drawn body to light; everywhere else the zone is
 * invisible and there is nothing to show, which is correct - a quadrant of
 * the screen is not a button and must not flash like one. */
static void press_event(lv_event_t *e)
{
    (void)e;
    if (s_b_go && !lv_obj_has_flag(s_b_go, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_set_style_bg_opa(s_b_go, 180, 0);
    }
}

static void release_event(lv_event_t *e)
{
    (void)e;
    if (s_b_go) {
        lv_obj_set_style_bg_opa(s_b_go, LV_OPA_COVER, 0);
    }
}

static void long_event(lv_event_t *e)
{
    (void)e;
    s_long_fired = true;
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
    if (which == HUD_NAV_DOTS_ONLY) return;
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
#define HUD_LONG_PRESS_MS 800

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
    for (unsigned i = 0; i < AURA_N; i++) show(s_aura[i], false);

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
    s_batt_track = mk_arc(scr, BATT_R, BATT_W_, C_TRACK, 100, 240, 60);
    s_batt_fill  = mk_arc(scr, BATT_R, BATT_W_, C_DIM,   100, 240, 60);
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
        lv_image_set_src(k, pharos_keeper_splash(0));
        lv_obj_align(k, LV_ALIGN_CENTER, 0, PH_SPLASH_KEEPER_Y);
        float_start(k);
        s_s_keeper = k;
        s_s_name  = mk_label(p, PS_TYPE_METRIC, C_TEXT, 0, 82, "PHAROS");
        s_s_ver   = mk_label(p, PS_TYPE_BODY, C_DIM, 0, 126, "");
        s_s_fence = mk_label(p, PS_TYPE_LABEL, PS_GOOD, 0, 160, "");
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
            /* All four spans share the rim band; see HOME_BEAM_R0. */
            const int a = HOME_BEAM_R0;
            const int b = HOME_BEAM_R1;
            /* VALUE 100, NOT 0. mk_arc() ends with lv_arc_set_value(), and
             * a value of zero gives the indicator no extent - so the beam
             * was built, positioned, coloured and completely invisible.
             * lv_arc_set_angles() sets the sweep explicitly at paint; the
             * value only has to be non-zero for there to be an indicator
             * at all. */
            s_h_beam[i] = mk_arc(p, b * 2, b - a, C_ACCENT, 100, 0,
                                 k_beam_deg[i]);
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
        lv_image_set_src(s_h_keeper, pharos_keeper_image(PH_MOOD_CALM));
        s_h_keeper_mood = PH_MOOD_CALM;
        lv_obj_align(s_h_keeper, LV_ALIGN_CENTER, 0, PH_KEEPER_Y);
        float_start(s_h_keeper);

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
        lv_image_set_src(s_b_pic, pharos_keeper_family(PH_DOM_SYSTEM));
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

    /* ---- LIVE: the HALO face ----
     *
     * Four archetypes share one set of widgets. What changes between them is
     * which widgets are SHOWN, which is cheap, and never which widgets
     * exist - a page that rebuilds its tree when the lens changes drops
     * frames at exactly the moment somebody is looking at it. */
    {
        lv_obj_t *p = s_page[PAGE_LIVE];

        s_l_track = mk_arc(p, PH_RING_R * 2, PH_RING_W, C_TRACK, 100,
                           PS_GAUGE_START, PS_GAUGE_SWEEP);
        s_l_ring  = mk_arc(p, PH_RING_R * 2, PH_RING_W, PS_GOOD, 0,
                           PS_GAUGE_START, PS_GAUGE_SWEEP);

        /* THE CEILING IS AN ARC, NOT A TICK, AND IT IS INSIDE THE TRACK.
         *
         * LUMEN drew it as a tick across the score arc and three separate
         * people read it as "the score should be here". It is a RANGE -
         * everything past it was unreachable by this observation - so it is
         * drawn as one, on its own hairline inside the track. A second mark
         * of the same weight on the same track reads as a fault. */
        /* THE CEILING IS NOT AN ALARM, SO IT IS NOT A VERDICT COLOUR.
         *
         * Drawn in PS_BAD it was the brightest thing on a QUIET face - a
         * long red arc down one side of a screen whose answer was "nothing
         * here" - and it read as the finding. It is a LIMIT OF THE
         * INSTRUMENT: "this observation could not have got past here". The
         * tone contract already has a value for exactly that distinction and
         * the point of it is that limits do not spend verdict colours. */
        s_l_ceil = mk_arc(p, PH_CEIL_R * 2, PH_CEIL_W, pharos_theme()->denied, 0,
                          PS_GAUGE_START, PS_GAUGE_SWEEP);
        lv_obj_set_style_arc_rounded(s_l_ceil, false, LV_PART_INDICATOR);
        lv_arc_set_angles(s_l_ceil, 0, 0);

        /* THE IDENTITY ROW. The fix for twenty-one lenses drawing twenty-one
         * identical screens, and the first thing on the glass. */
        for (unsigned i = 0; i < PH_GLYPH_MAX; i++) {
            s_l_glyph[i] = mk_stroke(p, i);
        }
        s_l_name = mk_label(p, PS_TYPE_TITLE, C_ACCENT, 0, PH_Y_IDENT, "");

        /* THE PULSE. Straight bars on a baseline - straight because sixteen
         * curved lv_lines each had a panel-sized bounding box and cost 7% of
         * this device's frames. The baseline is not decoration: sixteen
         * seconds of nothing drawn as nothing cannot be told from a
         * component that failed to render. */
        s_l_base = mk_surface(p, PH_PULSE_W - 4, 1, 0,
                              PH_Y_PULSE + PH_PULSE_H / 2 + 2, C_TRACK2,
                              LV_OPA_COVER, 0);
        for (unsigned i = 0; i < PHAROS_DISP_HISTORY; i++) {
            s_l_pulse[i] = mk_surface(p, PH_PULSE_BAR_W, PH_PULSE_MIN_H, 0,
                                      PH_Y_PULSE, C_TRACK, LV_OPA_COVER, 3);
            s_ribbon_level[i] = 0xFF;
        }

        /* THE DRILL BANNER, in its own reserved band and the loudest colour
         * in the system. A training lens showing FLOOD LIKELY was read once
         * as a real attack on a real building; that must not be possible to
         * repeat, so this never shares a band with anything. */
        s_l_sim = mk_label(p, PS_TYPE_LABEL, PS_WARN, 0, PH_Y_SIM,
                           "DRILL - NOT THE ROOM");
        lv_obj_add_flag(s_l_sim, LV_OBJ_FLAG_HIDDEN);
        s_l_ctx = mk_label(p, PS_TYPE_LABEL, C_DIMMER, 0, PH_Y_SIM, "");

        /* The word leads and the number supports it. */
        s_l_word   = mk_label(p, PS_TYPE_HERO,  C_TEXT, 0, PH_Y_HERO, "");
        s_l_score  = mk_label(p, PS_TYPE_TITLE, C_TEXT, 0, PH_Y_METRIC, "");
        s_l_detail = mk_label(p, PS_TYPE_LABEL, C_DIM,  0, PH_Y_DETAIL, "");

        /* THE EVIDENCE BAR replaces four fixed chips whose only information
         * was on/off. Segment width is that family's contribution and the
         * fill is how confident the signature behind it is. */
        for (unsigned i = 0; i < PH_EV_MAX; i++) {
            s_l_ev[i] = mk_surface(p, PH_EV_MIN_W, PH_EV_H, 0, PH_Y_EVIDENCE,
                                   C_TRACK2, LV_OPA_COVER, PH_EV_H / 2);
            lv_obj_set_style_border_width(s_l_ev[i], 2, 0);
            lv_obj_set_style_border_opa(s_l_ev[i], LV_OPA_TRANSP, 0);
            s_l_ev_txt[i] = mk_label(p, PS_TYPE_LABEL, C_DIMMER, 0,
                                     PH_Y_EVLABEL, "");
            show(s_l_ev[i], false);
            show(s_l_ev_txt[i], false);
            s_l_ev_x[i] = 0;
            s_l_ev_w[i] = 0;
        }

        s_l_why    = mk_label(p, PS_TYPE_LABEL, C_TEXT,   0, PH_Y_WHY, "");
        s_l_action = mk_label(p, PS_TYPE_LABEL, C_ACCENT, 0, PH_Y_ACTION, "");
        s_l_keeper = lv_image_create(p);
        lv_obj_remove_flag(s_l_keeper, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(s_l_keeper, LV_OBJ_FLAG_CLICKABLE);
        lv_image_set_src(s_l_keeper, pharos_keeper_image(PH_MOOD_CALM));
        s_l_mood = PH_MOOD_CALM;
        lv_image_set_scale(s_l_keeper, PH_LIVE_KEEPER_SCALE);
        lv_obj_align(s_l_keeper, LV_ALIGN_CENTER, 0, PH_LIVE_KEEPER_Y);
        float_start(s_l_keeper);
        show(s_l_keeper, false);
        s_l_purpose = mk_label(p, PS_TYPE_MICRO, C_DIMMER, 0, PH_LIVE_PURPOSE_Y, "");
        s_l_act = mk_surface(p, 180, 36, 0, PH_LIVE_ACT_Y, C_ACCENT, LV_OPA_COVER, 18);
        s_l_act_txt = mk_label(p, PS_TYPE_LABEL, PS_VOID, 0, PH_LIVE_ACT_Y, "");
        show(s_l_act, false);
        show(s_l_act_txt, false);
        for (unsigned i = 0; i < LIVE_SAY_N; i++) {
            s_l_say[i] = mk_label(p, PS_TYPE_LABEL, C_TEXT, 0,
                                  PH_LIVE_SAY_Y + (int)i * PH_LIVE_SAY_STEP, "");
        }
        /* HALO gives the action ONE line and a size that steps down, rather
         * than two fixed rows at two different widths. The two-row split
         * budgeted both rows at the first row's capacity, so a second line of
         * 21 to 27 characters was cut twice and arrived as "ordinary in a."
         * One line, measured where it is drawn, is both simpler and wider:
         * the action band holds 23 characters by the band rule against 9 by
         * the radius the old one used. */
        s_l_action2 = NULL;

        /* THE BOTTOM STRIP HAS THREE STOPS, SO IT GETS THREE PIPS.
         *
         * Every face used to carry the sentence "tap for the whole story",
         * which says the same thing twenty-one times and takes the room the
         * advice needed. */
        /* Only the one that says WHERE YOU ARE. Three pips cost three
         * objects on a page that is already the heaviest on the device, and
         * two of them were always the same colour. */
        s_l_stop[0] = mk_surface(p, 6, 6, 0, PH_Y_FOOT, C_DIM, LV_OPA_COVER, 3);
        /* ...and now not even that one: the row's page dots sit 12 px below
         * it and say where you are for every page, so this pip read as a
         * stray sixth dot. Built (nothing else changes) and hidden. */
        show(s_l_stop[0], false);
        s_l_stop[1] = NULL;
        s_l_stop[2] = NULL;
    }

    cold_begin();
    /* ---- ADVICE ----
     *
     * Seven lines down the middle of the circle, where the chord is widest.
     * Fixed labels at fixed offsets, never a wrapping one - see lesson 4. */
    {
        lv_obj_t *p = s_page[PAGE_ADVICE];
        /* The page's name in the accent, like every other page's header -
         * dim grey read as a footnote on a page that is otherwise empty. */
        s_a_title = mk_label(p, PS_TYPE_TITLE, C_ACCENT, 0, -150, "");
        /* The verdict word the face showed, so the page is the face's own
         * explanation and not one sentence floating in an empty circle. */
        s_a_band = mk_label(p, PS_TYPE_LABEL, C_DIMMER, 0, -116, "");
        for (unsigned i = 0; i < HUD_ADVICE_LINES; i++) {
            const int dy = (int)i * HUD_ADVICE_STEP;
            s_a_line[i] = mk_label(p, PS_TYPE_LABEL, C_TEXT, 0, dy, "");
        }
        s_a_hint = mk_label(p, PS_TYPE_MICRO, C_DIMMER, 0, 150, "");
    }

    /* ---- CARD ---- */
    {
        lv_obj_t *p = s_page[PAGE_CARD];
        s_c_keeper = lv_image_create(p);
        lv_obj_remove_flag(s_c_keeper, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(s_c_keeper, LV_OBJ_FLAG_CLICKABLE);
        lv_image_set_src(s_c_keeper, pharos_keeper_image(PH_MOOD_ALARM));
        s_c_mood = PH_MOOD_ALARM;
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
            /* The detail page's own row geometry - see s_zone_row. */
            const int dy = -stack / 2 + (int)i * (PS_CARD_H + PS_CARD_GAP)
                         + PS_CARD_H / 2 + 8;
            const int16_t half = pr_chord_halfwidth(PR_SAFE_R,
                (int16_t)(dy >= 0 ? dy + PS_CARD_H / 2 : dy - PS_CARD_H / 2));
            const int w = (half - 6) * 2;
            s_st_card[i] = mk_surface(p, w, PS_CARD_H, 0, dy, C_TRACK2,
                                      LV_OPA_COVER, 16);
            s_st_bar[i] = mk_surface(s_st_card[i], 5, PS_CARD_H - 16, 0, 0,
                                     C_ACCENT, LV_OPA_COVER, 3);
            lv_obj_align(s_st_bar[i], LV_ALIGN_LEFT_MID, 8, 0);

            const int age_w = 74, pad = 22, chev_w = 16;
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
            const ps_type_t ty[2] = { PS_TYPE_MICRO, PS_TYPE_LABEL };
            const int oy[2] = { -11, 10 };
            for (unsigned k = 0; k < 2; k++) {
                lv_obj_remove_flag(two[k], LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_remove_flag(two[k], LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_text_font(two[k], font_of(ty[k]), 0);
                lv_obj_set_style_text_color(two[k], lv_color_hex(C_TEXT), 0);
                /* One line, pinned - see the LONG_DOT note on the detail
                 * page: a free height lets it wrap out of the card. */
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
            lv_obj_set_style_text_font(s_st_chev[i], font_of(PS_TYPE_LABEL), 0);
            lv_obj_set_style_text_color(s_st_chev[i], lv_color_hex(C_DIMMER), 0);
            lv_label_set_text(s_st_chev[i], ">");
            lv_obj_align(s_st_chev[i], LV_ALIGN_RIGHT_MID, -10, 0);
            show(s_st_card[i], false);
        }
        s_st_foot = mk_label(p, PS_TYPE_MICRO, C_DIMMER, 0, PH_STORY_FOOT_Y, "");
        s_st_hint = mk_label(p, PS_TYPE_MICRO, C_ACCENT, 0, PH_STORY_HINT_Y, "");

        s_st_keeper = lv_image_create(p);
        lv_obj_remove_flag(s_st_keeper, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(s_st_keeper, LV_OBJ_FLAG_CLICKABLE);
        lv_image_set_src(s_st_keeper, pharos_keeper_image(PH_MOOD_READ_A));
        s_st_mood = PH_MOOD_READ_A;
        lv_obj_align(s_st_keeper, LV_ALIGN_CENTER, 0, PH_STORY_KEEPER_Y);
        float_start(s_st_keeper);
        s_st_e1 = mk_label(p, PS_TYPE_TITLE, C_TEXT, 0, PH_STORY_E1_Y, "Nothing yet");
        s_st_e2 = mk_label(p, PS_TYPE_LABEL, C_DIM, 0, PH_STORY_E2_Y,
                           "I'm listening, and I'll");
        s_st_e3 = mk_label(p, PS_TYPE_LABEL, C_DIM, 0, PH_STORY_E2_Y + 24,
                           "tell you the moment I do.");
    }

    /* ---- DETAIL ---- */
    {
        lv_obj_t *p = s_page[PAGE_DETAIL];
        /* The page's name, in the house gold: it is the one thing that says
         * where you are, and dim grey on the rim read as a footnote. */
        s_d_title = mk_label(p, PS_TYPE_LABEL, C_ACCENT, 0, -196, "");
        /* Pulled in from +/-110. At dy=-166 the chord is narrow and two
         * headers have to share it; the outer corner of each was landing
         * outside the safe radius, which the render bounds check caught. */
        s_d_hl    = mk_label(p, PS_TYPE_MICRO, C_DIMMER, -72, -164, "");
        s_d_hr    = mk_label(p, PS_TYPE_MICRO, C_DIMMER,  72, -164, "");

        const int stack = PHAROS_HUD_ROWS * PS_CARD_H + (PHAROS_HUD_ROWS - 1) * PS_CARD_GAP;
        for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) {
            const int dy = -stack / 2 + (int)i * (PS_CARD_H + PS_CARD_GAP)
                         + PS_CARD_H / 2 + 8;
            /* The card is as wide as the circle allows at ITS OWN offset -
             * not the screen width. Sizing every card the same is how the
             * top and bottom ones end up with their corners off the glass. */
            const int16_t half = pr_chord_halfwidth(PR_SAFE_R,
                (int16_t)(dy >= 0 ? dy + PS_CARD_H / 2 : dy - PS_CARD_H / 2));
            const int w = (half - 6) * 2;
            s_d_card[i]  = mk_surface(p, w, PS_CARD_H, 0, dy, C_TRACK2, LV_OPA_COVER, 14);

            /* THE TEXT IS A CHILD OF ITS CARD, AND THAT IS THE WHOLE FIX.
             *
             * These were children of the PAGE, positioned with
             * lv_obj_align(LV_ALIGN_CENTER, -w/2 + 18, dy). That aligns the
             * label's BOUNDING BOX centre at that x - and an auto-sized label
             * grows symmetrically about it, so half of a long string extended
             * further left, off the card and off the glass. Every row on
             * every sensor page lost its first few characters: "Top models"
             * rendered as "p models".
             *
             * LV_TEXT_ALIGN_LEFT did not save it, because that aligns lines
             * WITHIN the box; it says nothing about where the box sits.
             *
             * Parented to the card and given an explicit width, the text is
             * clipped by its own card and can no longer reach the edge of the
             * panel however long it gets. LONG_DOT then ellipsises the few
             * labels that genuinely do not fit, which is a legible failure
             * instead of a silent amputation. */
            /* Sized against the NARROWEST card, which is the bottom one:
             * the chord shrinks toward the rim, and a budget taken from
             * the middle rows leaves the last row two characters short.
             * 104 px still holds eight characters of value at
             * PS_TYPE_BODY, which covers every grade and count the row
             * contract can carry. */
            const int pad = 12;
            const int val_w = 104;
            const int lab_w = w - val_w - pad * 2 - 8;

            s_d_left[i] = lv_label_create(s_d_card[i]);
            lv_obj_remove_flag(s_d_left[i], LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(s_d_left[i], LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_text_font(s_d_left[i], font_of(PS_TYPE_LABEL), 0);
            lv_obj_set_style_text_color(s_d_left[i], lv_color_hex(C_TEXT), 0);
            /* WIDTH ALONE IS NOT ENOUGH - SET THE HEIGHT TOO.
             *
             * LV_LABEL_LONG_DOT is documented as "break the text and write
             * dots in the last line". BREAK means wrap: with an auto height
             * the label simply grows to two lines and dots the second one,
             * which is how "unclassified" appeared on a PROBE row as
             * "unclassifi" with a stray "e" floating out of the card.
             *
             * Pinning the height to a single line leaves LONG_DOT no room to
             * wrap into, so it truncates horizontally, which is what was
             * wanted. It also restores lesson 3: a cell whose height cannot
             * change can never move the invalidated region. */
            lv_obj_set_size(s_d_left[i], lab_w,
                            lv_font_get_line_height(font_of(PS_TYPE_LABEL)));
            /* ...and a name that is too long for the row scrolls there
             * rather than ending in dots: the tail of an address or a
             * network name is the half that tells two of them apart. */
            lv_label_set_long_mode(s_d_left[i], LV_LABEL_LONG_SCROLL_CIRCULAR);
            lv_obj_set_style_text_align(s_d_left[i], LV_TEXT_ALIGN_LEFT, 0);
            lv_label_set_text(s_d_left[i], "");
            lv_obj_align(s_d_left[i], LV_ALIGN_LEFT_MID, pad, 0);

            /* A control announces itself twice: an accent stripe down the
             * leading edge, and a chevron where a value that can change
             * lives. Both are children of the card, so neither can drift. */
            s_d_stripe[i] = mk_surface(s_d_card[i], 4, PS_CARD_H - 18, 0, 0,
                                       C_ACCENT, LV_OPA_COVER, 2);
            lv_obj_align(s_d_stripe[i], LV_ALIGN_LEFT_MID, 5, 0);
            show(s_d_stripe[i], false);

            s_d_chev[i] = mk_label(s_d_card[i], PS_TYPE_LABEL, C_ACCENT, 0, 0, ">");
            lv_obj_align(s_d_chev[i], LV_ALIGN_RIGHT_MID, -12, 0);
            show(s_d_chev[i], false);

            s_d_right[i] = lv_label_create(s_d_card[i]);
            lv_obj_remove_flag(s_d_right[i], LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(s_d_right[i], LV_OBJ_FLAG_CLICKABLE);
            /* The VALUE is the judgement - the thing somebody is scanning
             * the page for - so it is the column that must never be cut. At
             * PS_TYPE_LABEL the full 11 characters right[] can carry fit in
             * val_w exactly; at PS_TYPE_BODY they did not, and the overflow
             * became a wrap. */
            lv_obj_set_style_text_font(s_d_right[i], font_of(PS_TYPE_LABEL), 0);
            lv_obj_set_style_text_color(s_d_right[i], lv_color_hex(C_DIM), 0);
            lv_obj_set_size(s_d_right[i], val_w,
                            lv_font_get_line_height(font_of(PS_TYPE_LABEL)));
            lv_label_set_long_mode(s_d_right[i], LV_LABEL_LONG_DOT);
            lv_obj_set_style_text_align(s_d_right[i], LV_TEXT_ALIGN_RIGHT, 0);
            lv_label_set_text(s_d_right[i], "");
            /* Clear of the chevron, not merely beside it: at -12 the
             * value and the chevron rendered as one token, "Beacon>". */
            lv_obj_align(s_d_right[i], LV_ALIGN_RIGHT_MID, -pad - 20, 0);
        }
        s_d_page  = mk_label(p, PS_TYPE_MICRO, C_DIMMER, 0, PS_Y_PAGE, "");
        s_d_empty = mk_label(p, PS_TYPE_BODY, C_DIMMER, 0, 0, "Nothing found yet");
        show(s_d_empty, false);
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
        lv_image_set_src(s_g_keeper, pharos_keeper_image(PH_MOOD_HAPPY));
        s_g_mood = PH_MOOD_HAPPY;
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
            for (unsigned i = 0; i < 4; i++) {
                const int dy = -58 + (int)i * 46;
                s_g_swatch[i] = mk_surface(p, 44, 34, -112, dy, v[i],
                                           LV_OPA_COVER, 10);
                s_g_sw_txt[i] = mk_label(p, PS_TYPE_LABEL, C_TEXT, 26, dy, "");
                lv_obj_set_width(s_g_sw_txt[i], 196);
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
     * on DETAIL. Every one is well over a fingertip; see ps_touchable(). */
    s_zone_main[0] = mk_zone(scr, 150, 300, -158,  0, nav_event, PHAROS_NAV_PREV);
    s_zone_main[1] = mk_zone(scr, 150, 300,  158,  0, nav_event, PHAROS_NAV_NEXT);
    s_zone_main[2] = mk_zone(scr, 190, 190,    0,  0, nav_event, PHAROS_NAV_SELECT);
    s_zone_main[3] = mk_zone(scr, 300,  84,    0, 176, nav_event, PHAROS_NAV_DETAIL);
    for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) {
        const int stack = PHAROS_HUD_ROWS * PS_CARD_H + (PHAROS_HUD_ROWS - 1) * PS_CARD_GAP;
        const int dy = -stack / 2 + (int)i * (PS_CARD_H + PS_CARD_GAP) + PS_CARD_H / 2 + 8;
        s_zone_row[i] = mk_zone(scr, 380, PS_CARD_H + PS_CARD_GAP, 0, dy, row_event, i);
        show(s_zone_row[i], false);
    }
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
    lv_obj_clean(scr);
    s_built = false;
    s_aura_rgb = 0xFFFFFFFFu;
    s_zones_detail = -1;
    s_pg_at = -2;
    s_c_mood = PH_MOOD_N;
    s_g_mood = PH_MOOD_N;
    s_st_mood = PH_MOOD_N;
    s_l_mood = PH_MOOD_N;
    s_b_dom = -1;
    s_l_glyph_dom = -1;
    s_l_glyph_len = -1;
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
    for (unsigned i = 0; i < PHAROS_DISP_HISTORY; i++) {
        s_ribbon_level[i] = 0xFFu;
    }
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

void pharos_hud_tick(void)
{
    toast_tick();
}

/* ---- SPLASH ----------------------------------------------------------- */

void pharos_hud_splash(const char *version, bool fence_clean)
{
    if (!s_built) return;
    page_show(PAGE_SPLASH);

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

    /* THE INTRO. The keeper is asleep with its lamp out; it wakes, the lamp
     * lights, it smiles, it sparkles - while the ring sweeps closed and the
     * name, then the version and the fence, fade in under it. A second and a
     * half, run once, which is how long the splash is up anyway. */
    s_s_step = 99;
    lv_anim_delete(s_s_keeper, splash_step_cb);
    {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, s_s_keeper);
        lv_anim_set_exec_cb(&a, splash_step_cb);
        lv_anim_set_values(&a, 0, 3);
        lv_anim_set_duration(&a, 1300);
        lv_anim_start(&a);
    }
    {
        lv_obj_t *const o[] = { s_s_name, s_s_ver, s_s_fence };
        for (unsigned i = 0; i < 3; i++) {
            lv_anim_delete(o[i], opa_anim_cb);
            lv_obj_set_style_opa(o[i], LV_OPA_TRANSP, 0);
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, o[i]);
            lv_anim_set_exec_cb(&a, opa_anim_cb);
            lv_anim_set_values(&a, 0, 255);
            lv_anim_set_delay(&a, 450 + i * 250);
            lv_anim_set_duration(&a, 400);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
            lv_anim_start(&a);
        }
    }
    set_text(s_s_ver, version ? version : "");
    set_text(s_s_fence, fence_clean ? "RECEIVE ONLY - FENCE CLEAN"
                                    : "FENCE NOT PROVEN");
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
        const int size = active ? 22 : 13;
        lv_obj_set_size(s_h_dot[i], size, size);
        lv_obj_align(s_h_dot[i], LV_ALIGN_CENTER, pt.x - PR_CX, pt.y - PR_CY);
        set_bg(s_h_dot[i], home_dot_colour(h->state[i]));
        /* fade 0 = fresh. Never below 25%: a dot that faded to nothing would
         * read as "this watch is gone" rather than "not looked at lately". */
        const uint8_t f = h->fade[i];
        uint8_t opa = (f >= 3u) ? 64u : (uint8_t)(255u - f * 60u);
        if (active) opa = 255u;
        lv_obj_set_style_bg_opa(s_h_dot[i], opa, 0);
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
        s_h_beam_at = h->active;
        s_h_beam_n = n;
        const bool on = (h->active >= 0 && n > 0);
        for (unsigned i = 0; i < HOME_BEAM_BANDS; i++) {
            show(s_h_beam[i], on);
            if (!on) {
                continue;
            }
            const float deg = ph_beam_deg((unsigned)h->active,
                                          (unsigned)h->active, n, 0);
            /* lv_arc angles run from 3 o'clock; pharos bearings run from 12.
             * Ninety degrees between two conventions is the single easiest
             * mistake to make on this panel and it has been made twice. */
            /* Each span is centred on the same bearing and differs only in
             * how wide it is, so they nest and the overlap is what makes
             * the core bright. */
            const float w = (float)k_beam_deg[i];
            const float a0 = deg - 90.0f - w / 2.0f;
            lv_arc_set_angles(s_h_beam[i], (int32_t)a0, (int32_t)(a0 + w));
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
    if (s_h_keeper && h->mood < PH_MOOD_N && h->mood != s_h_keeper_mood) {
        s_h_keeper_mood = h->mood;
        lv_image_set_src(s_h_keeper, pharos_keeper_image(h->mood));
        keeper_shiver(s_h_keeper, mood_is_alarm(h->mood));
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
    if (!s_built || dom == s_b_dom) return;
    s_b_dom = dom;
    lv_image_set_src(s_b_pic, pharos_keeper_family((ph_domain_t)dom));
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
    snprintf(pos, sizeof pos, "%s - %u of %u", team ? team : "",
             index + 1u, total);
    set_text(s_b_pos, pos);

    set_bg(s_b_go, rgb ? rgb : C_ACCENT);
    set_arc_rgb(s_b_rim, rgb ? rgb : C_ACCENT);
    set_text(s_b_go_txt, "START");
}

/* ---- LIVE ------------------------------------------------------------- */

void pharos_hud_live_purpose(const char *purpose)
{
    s_l_purpose_txt = purpose;
}

void pharos_hud_live_action(const char *label)
{
    s_l_act_label = label;
}

void pharos_hud_live(const char *lens, const struct pharos_lens_display *d,
                     uint32_t rgb_override)
{
    if (!s_built) return;
    page_show(PAGE_LIVE);
    toast_tick();

    /* The lens NAME, for the identity row. The id is dotted (`wifi.watch`)
     * and the row wants the part a person says out loud. */
    char name[16];
    {
        const char *dot = lens ? strchr(lens, '.') : NULL;
        const char *n = dot ? dot + 1 : (lens ? lens : "");
        unsigned k = 0;
        for (; n[k] && k + 1 < sizeof(name); k++) {
            name[k] = (char)((n[k] >= 'a' && n[k] <= 'z') ? n[k] - 32 : n[k]);
        }
        name[k] = '\0';
    }
    ident_set(lens, name);

    if (!d) {
        aura_set(ps_tint(C_ACCENT, 60));
        set_text(s_l_word, "STARTING");
        set_fg(s_l_word, C_DIM);
        set_text(s_l_score, "");
        set_text(s_l_detail, "");
        set_text(s_l_why, "");
        set_line_fit(s_l_action, PH_Y_ACTION, PS_TYPE_LABEL, PS_TYPE_MICRO,
                     "listening");
        set_arc_value(s_l_ring, 0);
        show(s_l_track, true);
        show(s_l_ring, true);
        show(s_l_ceil, false);
        for (unsigned i = 0; i < PH_EV_MAX; i++) {
            show(s_l_ev[i], false);
            show(s_l_ev_txt[i], false);
        }
        show(s_l_sim, false);
        return;
    }

    /* THE ARCHETYPE DECIDES THE SHAPE AND WHERE THE COLOUR COMES FROM.
     *
     * A lens does not choose this and cannot get it wrong - it is derived
     * from the two flags the display contract already carried. That is what
     * stops a count being drawn under a threat gauge, and what stops a face
     * deriving alarm from a number that is not alarm: Locate going red as
     * you walk toward your own target, sys.audit going red at a full
     * battery. Both of those shipped. */
    const ph_domain_t dom = ph_domain_of(lens);
    const ph_face_t face = ph_archetype_of(d);
    const uint32_t rgb = rgb_override ? rgb_override
                                      : ph_face_colour(face, d, dom);
    const bool gauge = ph_face_has_gauge(face);

    aura_set(rgb);
    show(s_l_track, gauge);
    show(s_l_ring, gauge);
    if (gauge) {
        set_arc_rgb(s_l_ring, rgb);
        set_arc_value(s_l_ring, d->score);
    }

    /* The ceiling, as the range it is: from the ceiling to the end of the
     * scale, on its own hairline inside the track. */
    if (gauge && d->ceiling > 0 && d->ceiling < 100) {
        const int32_t at = ps_gauge_tick((uint8_t)d->ceiling);
        lv_arc_set_angles(s_l_ceil, at, PS_GAUGE_SWEEP);
        show(s_l_ceil, true);
    } else {
        show(s_l_ceil, false);
    }

    /* WORD. The biggest thing on the glass, and it steps down rather than
     * being cut - "BUSY AIRSPACE" is thirteen characters and the hero band
     * does not hold it at 36 px. */
    set_line_fit(s_l_word, PH_Y_HERO, PS_TYPE_HERO, PS_TYPE_BODY, d->band);
    set_fg(s_l_word, rgb);

    /* NUMBER.
     *
     * THE "85 / 96" IS GONE, AND THAT IS THE POINT OF THE ARCHETYPE.
     *
     * The old face printed score-over-ceiling in the same slot where Survey
     * printed a count of networks and Ring printed "11 of 16" - three
     * different kinds of quantity in one place, under a gauge that was
     * measuring only one of them. The ceiling is on the arc now, where it is
     * a range rather than a denominator, so the number is just the number.
     * A STATE has none at all. */
    /* The keeper, or the number. */
    const bool keeper = (face != PH_FACE_COUNT);
    show(s_l_keeper, keeper);
    if (keeper) {
        uint8_t lv;
        if (d->has_alert) {
            lv = d->alert > 3u ? 3u : d->alert;
        } else {
            lv = (rgb == PS_BAD) ? 3u : (rgb == PS_HIGH) ? 2u
               : (rgb == PS_WARN) ? 1u : 0u;
        }
        /* up_ms past the hello, so a face never says hello. */
        const ph_mood_t m = ph_mood_frame(ph_mood_of(true, true, lv, UINT32_MAX),
                                          lv_tick_get());
        if (m != s_l_mood) {
            s_l_mood = m;
            lv_image_set_src(s_l_keeper, pharos_keeper_image(m));
        }
    }
    if (face == PH_FACE_STATE || keeper) {
        set_text(s_l_score, "");
    } else {
        char num[24];
        if (d->has_score) {
            snprintf(num, sizeof num, "%u", d->score);
        } else {
            snprintf(num, sizeof num, "%s", d->big);
        }
        const lv_font_t *nf =
            font_of(face == PH_FACE_COUNT ? PS_TYPE_METRIC : PS_TYPE_TITLE);
        if (lv_obj_get_style_text_font(s_l_score, LV_PART_MAIN) != nf) {
            lv_obj_set_style_text_font(s_l_score, nf, 0);
        }
        set_text(s_l_score, num);
    }

    /* THE SUPPORTING FIGURES ARE NOT FOR THE FRONT OF A LENS.
     *
     * "CH 1 HOPPING", "est 93.6/s peak 795", "score 58 caps 0x10" - every
     * one of those is true, useful to somebody who already knows what this
     * device does, and noise to everybody else. They were the second thing
     * the eye landed on, directly under the verdict, so the face read as an
     * instrument panel that happened to contain an answer rather than an
     * answer with an instrument panel behind it.
     *
     * They are one tap away, on the detail page, which is where somebody
     * goes when the verdict is not enough. Nothing is lost; it is ordered. */
    show(s_l_detail, false);

    /* The drill banner owns its band outright; the context line only gets it
     * when no drill is running. */
    show(s_l_sim, d->simulated);
    show(s_l_ctx, !d->simulated);
    if (!d->simulated) {
        set_text(s_l_ctx, "");
    }

    /* EVIDENCE IS THE SAME CALL, AND IT GOES WITH THEM.
     *
     * The bar is a good component and RATE / SHAPE / FORGE / AFTER is the
     * vocabulary of the engine that produced it. A person who has not read
     * the Watch design notes cannot tell what a lit FORGE means, and a bar
     * whose segments cannot be named is a mystery with a colour. It belongs
     * on the page that explains itself.
     *
     * What stays on the face is the shape of the thing over time - the
     * pulse - which needs no vocabulary at all. */
    for (unsigned i = 0; i < PH_EV_MAX; i++) {
        show(s_l_ev[i], false);
        show(s_l_ev_txt[i], false);
    }
    (void)evidence_set;

    /* THE PULSE. */
    for (unsigned i = 0; i < PHAROS_DISP_HISTORY; i++) {
        pulse_set(i, d->has_history ? d->history[i] : 0, rgb);
    }

    /* ACTION: the one specific finding, then what to do about it. */
    /* WHAT IT FOUND, THEN WHAT TO DO, IN FULL. The specific finding (if
     * any) on the first row, the advice wrapped into the rest, each row cut
     * to what the circle holds at its own depth. The old two single lines
     * are kept empty so nothing else on the face moves. */
    set_text(s_l_why, "");
    set_text(s_l_action, "");
    {
        /* A gauge face's score moved here when the keeper took its place. */
        char cap[64];
        const char *pt = s_l_purpose_txt ? s_l_purpose_txt : "";
        /* Only when it fits: "about trackers following you - ..." cut the
         * number off and kept the dots. */
        if (keeper && d->has_score && face != PH_FACE_STATE && strlen(pt) <= 22u) {
            snprintf(cap, sizeof cap, "%s - score %u", pt, (unsigned)d->score);
        } else {
            snprintf(cap, sizeof cap, "%s", s_l_purpose_txt ? s_l_purpose_txt : "");
        }
        set_line_fit(s_l_purpose, PH_LIVE_PURPOSE_Y, PS_TYPE_MICRO, PS_TYPE_MICRO, cap);
    }
    {
        unsigned row = 0;
        if (d->why[0]) {
            set_line_fit(s_l_say[0], PH_LIVE_SAY_Y, PS_TYPE_LABEL,
                         PS_TYPE_MICRO, d->why);
            set_fg(s_l_say[0], C_TEXT);
            row = 1;
        }
        /* A button takes the third row. */
        const unsigned say_n = s_l_act_label ? LIVE_SAY_N - 1u : LIVE_SAY_N;
        show(s_l_act, s_l_act_label != NULL);
        show(s_l_act_txt, s_l_act_label != NULL);
        show(s_zone_act, s_l_act_label != NULL);
        if (s_l_act_label) {
            set_text(s_l_act_txt, s_l_act_label);
            set_bg(s_l_act, C_ACCENT);
        }
        unsigned cap = 99;
        for (unsigned i = row; i < say_n; i++) {
            const int16_t dy = (int16_t)(PH_LIVE_SAY_Y + (int)i * PH_LIVE_SAY_STEP);
            const int16_t hw = ph_band_halfwidth(dy, PS_TYPE_PX[PS_TYPE_LABEL]);
            const unsigned c = (unsigned)(2 * hw) / PS_EM_W(PS_TYPE_PX[PS_TYPE_LABEL]);
            if (c < cap) cap = c;
        }
        if (cap > 30u) cap = 30u;
        if (cap < 8u) cap = 8u;
        /* Wrapped one line deeper than there is room for, to learn whether
         * it fits. If it does not, the last row says so in words instead of
         * cutting a word in half with dots - the full text is one tap away
         * on the advice page. */
        char lines[LIVE_SAY_N + 1][34];
        const unsigned want = (say_n > row) ? say_n - row : 0u;
        const unsigned n = ps_wrap(d->advice, cap, &lines[0][0], want + 1u,
                                   (unsigned)sizeof lines[0]);
        const bool more = (n > want);
        for (unsigned i = row; i < LIVE_SAY_N; i++) {
            if (i >= say_n) {
                set_text(s_l_say[i], "");
                continue;
            }
            const unsigned k = i - row;
            const int16_t dy = (int16_t)(PH_LIVE_SAY_Y + (int)i * PH_LIVE_SAY_STEP);
            const bool last = (i == say_n - 1u);
            const char *t = (more && last) ? "tap to read the rest"
                          : (k < n) ? lines[k] : "";
            set_line_fit(s_l_say[i], dy, PS_TYPE_LABEL, PS_TYPE_MICRO, t);
            set_fg(s_l_say[i], (more && last) ? C_ACCENT : ps_tint(rgb, 85));
        }
    }


}

/* ---- ADVICE ----------------------------------------------------------- */

void pharos_hud_advice_page(const char *lens, const char *band, const char *advice)
{
    if (!s_built) {
        return;
    }
    page_show(PAGE_ADVICE);
    toast_tick();

    set_text_fit(s_a_title, PS_TYPE_TITLE, -150, lens ? lens : "");
    set_text_fit(s_a_band, PS_TYPE_LABEL, -116, band ? band : "");

    char lines[HUD_ADVICE_LINES][HUD_ADVICE_CAP + 4];
    const unsigned n = ps_wrap(advice, HUD_ADVICE_CAP, &lines[0][0],
                               HUD_ADVICE_LINES, (unsigned)sizeof lines[0]);

    /* CENTRE THE BLOCK ON WHAT IT ACTUALLY USES.
     *
     * Seven fixed offsets made a three-line answer sit against the top of the
     * circle with a hand's width of nothing under it, which reads as a page
     * that failed to finish rather than one that was short. Only re-aligned
     * when the line COUNT changes: moving a label invalidates both the region
     * it left and the one it arrives at, and a steady reading must not. */
    static unsigned s_shown = (unsigned)-1;
    if (n != s_shown) {
        for (unsigned i = 0; i < HUD_ADVICE_LINES; i++) {
            const int dy = (int)(i * HUD_ADVICE_STEP)
                         - (int)((n ? n - 1u : 0u) * HUD_ADVICE_STEP) / 2;
            lv_obj_align(s_a_line[i], LV_ALIGN_CENTER, 0, dy);
        }
        s_shown = n;
    }
    for (unsigned i = 0; i < HUD_ADVICE_LINES; i++) {
        set_text(s_a_line[i], (i < n) ? lines[i] : "");
    }
    set_text(s_a_hint, n ? "tap again for the numbers"
                         : "nothing to add yet");
}

/* ---- STORY ------------------------------------------------------------ */

void pharos_hud_story(const char *title, const char *summary,
                      const struct pharos_hud_story_row *rows, unsigned n,
                      unsigned page, unsigned pages, uint8_t mood,
                      const char *hint)
{
    if (!s_built) return;
    page_show(PAGE_STORY);
    toast_tick();
    if (n > PHAROS_HUD_ROWS) n = PHAROS_HUD_ROWS;
    const bool empty = (n == 0 && page == 0);
    /* The same page serves WHAT I FOUND, the quick settings and the
     * detector list - one card design, one set of touch targets. */
    set_line_fit(s_st_title, PH_STORY_TITLE_Y, PS_TYPE_TITLE, PS_TYPE_LABEL,
                 title ? title : "What I found");

    set_line_fit(s_st_sum, PH_STORY_SUM_Y, PS_TYPE_MICRO, PS_TYPE_MICRO,
                 summary ? summary : "");
    show(s_st_sum, !empty);
    for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) {
        const bool have = (i < n);
        show(s_st_card[i], have);
        if (!have) continue;
        const uint32_t c = rows[i].rgb;
        set_bg(s_st_card[i], ps_tint(c, 16));
        set_bg(s_st_bar[i], c);
        set_text(s_st_kick[i], rows[i].kicker ? rows[i].kicker : "");
        set_fg(s_st_kick[i], c);
        set_text(s_st_name[i], rows[i].name ? rows[i].name : "");
        set_text(s_st_age[i], rows[i].age ? rows[i].age : "");
        show(s_st_chev[i], !rows[i].plain);
        {
            const int16_t want = rows[i].plain ? s_st_full_w[i] : s_st_txt_w[i];
            if (lv_obj_get_width(s_st_name[i]) != want) {
                lv_obj_set_width(s_st_name[i], want);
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
    set_text(s_st_hint, hint ? hint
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
        if (m != s_st_mood) {
            s_st_mood = m;
            lv_image_set_src(s_st_keeper, pharos_keeper_image(m));
        }
    }
}

/* ---- CARD ------------------------------------------------------------- */

void pharos_hud_card(const struct pharos_hud_card *c)
{
    if (!s_built || !c) return;
    page_show(PAGE_CARD);
    toast_tick();
    aura_set(c->rgb);

    const ph_mood_t m = (c->mood < PH_MOOD_N) ? (ph_mood_t)c->mood : PH_MOOD_CALM;
    if (m != s_c_mood) {
        s_c_mood = m;
        lv_image_set_src(s_c_keeper, pharos_keeper_image(m));
        keeper_shiver(s_c_keeper, mood_is_alarm(m));
    }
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
    set_line_fit(s_c_when, PH_CARD_WHEN_Y, PS_TYPE_MICRO, PS_TYPE_MICRO,
                 c->when ? c->when : "");

    /* MORE TO SAY THAN FOUR LINES HOLD: THE TEXT TURNS ITS OWN PAGE.
     *
     * The engines write advice up to 256 characters and the card has room
     * for about a hundred. The rest used to be cut with a dot, and the page
     * that held the whole of it was a second screen nobody knew was there.
     * The block now wraps the whole sentence and shows it four lines at a
     * time, seven seconds a page - long enough to read a full page twice -
     * with "..." closing a page that has another behind it. */
    static char lines[CARD_PAGES * CARD_LINES][CARD_CAP + 4];
    const unsigned n = ps_wrap(c->explain ? c->explain : "", CARD_CAP,
                               &lines[0][0], CARD_PAGES * CARD_LINES,
                               (unsigned)sizeof lines[0]);
    const unsigned pages = n ? (n + CARD_LINES - 1u) / CARD_LINES : 1u;
    const unsigned page = (pages > 1u)
        ? (unsigned)((lv_tick_get() / CARD_PAGE_MS) % pages) : 0u;
    for (unsigned i = 0; i < CARD_LINES; i++) {
        const unsigned at = page * CARD_LINES + i;
        if (at >= n) {
            set_text(s_c_line[i], "");
            continue;
        }
        if (i == CARD_LINES - 1u && page + 1u < pages) {
            char more[CARD_CAP + 8];
            snprintf(more, sizeof more, "%s...", lines[at]);
            set_text(s_c_line[i], more);
        } else {
            set_text(s_c_line[i], lines[at]);
        }
    }
    const bool act = c->action && c->action[0];
    set_line_fit(s_c_hint, PH_CARD_HINT_Y, PS_TYPE_MICRO, PS_TYPE_MICRO,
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

/* ---- DETAIL ----------------------------------------------------------- */

void pharos_hud_detail(const char *lens, const char *head_left,
                       const char *head_right,
                       const struct pharos_lens_row *rows, unsigned n,
                       unsigned page, unsigned pages, int focus, bool openable)
{
    if (!s_built) return;
    page_show(PAGE_DETAIL);
    toast_tick();

    set_text_fit(s_d_title, PS_TYPE_LABEL, -196, lens);
    /* Fitted where they are DRAWN, not where the axis is. */
    set_text_fit_off(s_d_hl, PS_TYPE_MICRO, -72, -164, head_left);
    set_text_fit_off(s_d_hr, PS_TYPE_MICRO,  72, -164, head_right);

    if (n > PHAROS_HUD_ROWS) n = PHAROS_HUD_ROWS;
    show(s_d_empty, n == 0);

    for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) {
        const bool have = (i < n);
        show(s_d_card[i], have);
        show(s_d_left[i], have);
        show(s_d_right[i], have);
        if (!have) continue;
        set_text(s_d_left[i], rows[i].left);
        set_text(s_d_right[i], rows[i].right);
        set_fg(s_d_left[i], C_TEXT);

        /* A control's VALUE is drawn in the accent, because the accent is
         * what this device uses for "you can act on this" everywhere else. A
         * reading keeps its tone, which is the verdict contract and is not a
         * theme's to borrow. */
        const bool act = rows[i].tappable;
        /* THE SAME LOOK AS WHAT I FOUND. A row that reports something worth
         * knowing is tinted with its verdict colour and carries an edge in
         * it, so the rows that matter stand out of a page of readings
         * before a single word is read. A control keeps the accent edge. */
        const uint32_t tc = tone_colour(rows[i].tone);
        const bool finding = (rows[i].tone == PHAROS_TONE_WARN ||
                              rows[i].tone == PHAROS_TONE_BAD);
        show(s_d_stripe[i], act || finding);
        set_bg(s_d_stripe[i], act ? C_ACCENT : tc);
        show(s_d_chev[i], act);
        set_fg(s_d_right[i],
               (act && rows[i].tone == PHAROS_TONE_NEUTRAL) ? C_ACCENT : tc);
        /* The focused row lifts rather than outlines: a border on a rounded
         * card at this size reads as a rendering artefact. */
        const bool hot = ((int)i == focus);
        set_bg(s_d_card[i], hot ? ps_tint(C_ACCENT, 30)
                          : finding ? ps_tint(tc, 16) : C_TRACK2);
    }

    char pg[24];
    if (pages > 1u) snprintf(pg, sizeof pg, "%u / %u", page + 1u, pages);
    else            pg[0] = '\0';
    set_text(s_d_page, pg);
    (void)openable;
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
         * The bolt is LVGL's own symbol, which the built-in Montserrat faces
         * carry. It was checked ON THE GLASS before being trusted, because a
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

    set_text_fit(s_g_title, PS_TYPE_TITLE, PS_Y_GUIDE_TITLE, g->title);
    /* The keeper narrates the steps with no demonstration of their own. */
    {
        const bool k = (g->anim == PHAROS_GUIDE_ANIM_NONE);
        show(s_g_keeper, k);
        const ph_mood_t m = (g->mood < PH_MOOD_N) ? (ph_mood_t)g->mood : PH_MOOD_CALM;
        if (k && m != s_g_mood) {
            s_g_mood = m;
            lv_image_set_src(s_g_keeper, pharos_keeper_image(m));
        }
    }
    set_text_fit(s_g_l1, PS_TYPE_BODY, PS_Y_GUIDE_L1, g->line1);
    set_text_fit(s_g_l2, PS_TYPE_BODY, PS_Y_GUIDE_L2, g->line2);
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
        /* 110x200 at dx=-140: the corners land at r=219, inside the
         * 224 safe radius. A 150x250 zone outline did not. */
        g_ghost(110, 200, -140, 0);
        show(s_g_finger, true);
        g_sweep_sides(0);
        break;

    case PHAROS_GUIDE_ANIM_CENTRE:
        g_ghost(190, 190, 0, 0);
        show(s_g_finger, true);
        g_pulse_at(0, 0, 44, 96, 700);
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
            "nothing to do",
            "worth knowing",
            "one real finding",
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
void pharos_hud_toast(const char *msg) { (void)msg; }
void pharos_hud_tick(void) {}
void pharos_hud_home(const struct pharos_hud_home *h) { (void)h; }
int pharos_hud_home_hit(int16_t x, int16_t y) { (void)x; (void)y; return -1; }
void pharos_hud_browse(const char *name, const char *summary, const char *team,
                       unsigned index, unsigned total, uint32_t rgb)
{
    (void)name; (void)summary; (void)team; (void)index; (void)total; (void)rgb;
}
void pharos_hud_live(const char *lens, const struct pharos_lens_display *d,
                     uint32_t rgb_override)
{
    (void)lens; (void)d; (void)rgb_override;
}
void pharos_hud_detail(const char *lens, const char *head_left,
                       const char *head_right,
                       const struct pharos_lens_row *rows, unsigned n,
                       unsigned page, unsigned pages, int focus, bool openable)
{
    (void)lens; (void)head_left; (void)head_right; (void)rows; (void)n;
    (void)page; (void)pages; (void)focus; (void)openable;
}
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
void pharos_hud_advice_page(const char *l, const char *a) { (void)l; (void)a; }
void pharos_hud_guide(const struct pharos_hud_guide *g) { (void)g; }
void pharos_hud_card(const struct pharos_hud_card *c) { (void)c; }
void pharos_hud_pager(int at) { (void)at; }
void pharos_hud_browse_family(int dom) { (void)dom; }
void pharos_hud_story(const char *t, const char *s,
                      const struct pharos_hud_story_row *r, unsigned n,
                      unsigned p, unsigned ps, uint8_t m, const char *h)
{ (void)t; (void)s; (void)r; (void)n; (void)p; (void)ps; (void)m; (void)h; }
void pharos_hud_live_purpose(const char *p) { (void)p; }
void pharos_hud_live_action(const char *l) { (void)l; }

#endif /* ESP_PLATFORM */

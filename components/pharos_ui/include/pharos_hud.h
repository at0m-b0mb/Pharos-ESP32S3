/* Pharos - the on-device screen.
 *
 * This header began with two views and has more pages now: HOME (the keeper
 * and the ring), a finding's CARD and its STORY, the list pages, the
 * first-run GUIDE and the splash. Each is described at its function below.
 * The two it started with are still how a single check is shown, and the
 * reasoning for them still holds: a 466 px circle cannot show a list and a
 * reading at the same time and should not try:
 *
 *   BROWSE - one lens at a time, with its NAME, what it actually DOES in plain
 *            words, and where you are in the list. Nothing is running. This is
 *            the answer to "I don't know what this device is doing": you read
 *            what a tool does before you start it, not after.
 *
 *   LIVE   - that lens running: the activity ribbon, the score arc with its
 *            ceiling, the headline number, the band word, the evidence pips
 *            and one line of what to do.
 *
 * ---------------------------------------------------------------------------
 * THE FLICKER, AND WHY THE API CHANGED
 *
 * The previous HUD was one flat pile of widgets on the screen object, and the
 * repaint pushed every value into every widget five times a second whether or
 * not anything had changed. Four things followed from that, and together they
 * are the "it flickers and breaks" the device was reported with:
 *
 *   1. Neither the screen nor the touch zones ever had LV_OBJ_FLAG_SCROLLABLE
 *      removed, and lv_obj_create() sets it. The content is laid out well
 *      past the screen's own bounds (labels at -122, zones 466 px tall), so a
 *      drag - or a slightly smeared tap, which on a round glass is most of
 *      them - SCROLLED THE WHOLE FACE and it never came back. That is the
 *      "breaks" half, and it is one flag.
 *
 *   2. pharos_hud_live() hid the summary label and pharos_hud_advice(), called
 *      immediately after it in the same repaint, showed it again. Every frame.
 *      Two full invalidations of a wide text block, forever.
 *
 *   3. lv_label_set_text() marks the label dirty even when the string is
 *      identical, so five labels and three arcs were redrawn 5 times a second
 *      with the same content, under a 210 px opaque disc that then had to be
 *      recomposited along with everything above it.
 *
 *   4. The advice label was LV_LABEL_LONG_WRAP with a size that changed as the
 *      text did, so its height changed, so it re-laid-out, so the invalidated
 *      region moved around underneath the arc.
 *
 * So this version: two page containers, shown and hidden only when the view
 * actually changes; every widget written through a dirty check that compares
 * against what is already there; no wrapping text anywhere; and scrolling
 * removed from the screen and from every object that is created. In the steady
 * state - a score that has not moved - a repaint now invalidates nothing at
 * all.
 *
 * Touch moves between them; see pharos_nav_t. The whole surface is LVGL, so it
 * follows the panel rotation without any geometry of ours.
 */
#ifndef PHAROS_HUD_H
#define PHAROS_HUD_H

#include <stdbool.h>
#include <stdint.h>

#include "pharos_lens.h"

#ifdef __cplusplus
extern "C" {
#endif

bool pharos_hud_create(void);

/* Build the face again from scratch, which is how a theme change is applied.
 * Caller holds the display lock. Safe to call before create(); it does
 * nothing. See the comment on the definition for why this is a rebuild rather
 * than a walk over the widgets. */
void pharos_hud_rebuild(void);

/* Have the widgets actually been built? Reported by the `diag` command: a
 * panel that is up with no HUD on it is a different fault from a dark one. */
bool pharos_hud_present(void);

/* Navigation intents, raised by touch or the BOOT button.
 *
 *   BROWSE view:  tap left/right = previous/next lens, tap centre = START it
 *   LIVE view:    tap left/right = previous/next lens, long-press = BACK
 */
typedef enum {
    PHAROS_NAV_PREV = 0,
    PHAROS_NAV_NEXT,
    PHAROS_NAV_SELECT,
    PHAROS_NAV_HOME,
    PHAROS_NAV_DETAIL, /* the bottom strip: "show me what you actually found" */
    PHAROS_NAV_SWIPE_PREV, /* a swipe to the right: the place before this  */
    PHAROS_NAV_SWIPE_NEXT, /* a swipe to the left: the place after this    */
    PHAROS_NAV_PULL_DOWN,  /* a swipe down: quick settings                  */
    PHAROS_NAV_PUSH_UP,    /* a swipe up: put quick settings away           */
    PHAROS_NAV_ACTION,     /* the labelled button on a sensor face          */
} pharos_nav_t;

/* The callback is invoked from LVGL's task, so implementations MUST only
 * record the intent and return. Doing the work here - activating a lens, which
 * restarts the radio - overflows LVGL's stack and reboots the device. That is
 * not hypothetical; it shipped in v1.8.0. */
typedef void (*pharos_hud_nav_cb_t)(pharos_nav_t what);
void pharos_hud_set_nav_cb(pharos_hud_nav_cb_t cb);

/* A row on the detail page was touched directly.
 *
 * Stepping a cursor with the side zones and then pressing the centre is three
 * or four presses to reach one setting, on a device somebody is holding up
 * one-handed. Touching the row itself is one. `row_on_page` is 0..ROWS-1; the
 * caller adds its own page offset, because the HUD does not know what it is
 * showing.
 *
 * Same rule as the nav callback: this runs on LVGL's task, so record the
 * intent and return. */
typedef void (*pharos_hud_row_cb_t)(unsigned row_on_page);
void pharos_hud_set_row_cb(pharos_hud_row_cb_t cb);

/* A dot on the home ring was touched. The HUD does the hit test itself,
 * because the ring's geometry is the HUD's and asking the UI layer to reach
 * into LVGL to find the touch point would put the coordinate system in two
 * places. A press that lands near no dot is NOT reported here - it falls
 * through to the ordinary nav meaning, so the bottom strip still works.
 *
 * Same rule as the others: this runs on LVGL's task, so record and return. */
/* The CORE of the ring - the disc in the middle carrying the headline - is a
 * target too, and the largest one on the device. Touching it means "tell me
 * more about all of this", which is the Survey. Reported as this value rather
 * than a dot index. */
#define PHAROS_HUD_HOME_CORE 0xFFFFu

typedef void (*pharos_hud_home_cb_t)(unsigned dot);
void pharos_hud_set_home_cb(pharos_hud_home_cb_t cb);

/* HOME: every armed watch at once, around the rim.
 *
 * The answer to "I should not have to be sitting inside the right lens at the
 * moment the attack happens". One dot per watch, positioned round the circle,
 * coloured by what that watch last found and FADED by how long ago it found
 * it - because there is one radio and the watches take turns, and a ring that
 * drew a forty-second-old reading in the same ink as a live one would be
 * claiming six receivers this device does not have.
 *
 * `dots` is the state per watch (a ptw_state_t), `fade` the freshness
 * (a ptw_freshness_t), both carried as plain bytes so this header does not
 * have to depend on the engine's. Tapping a dot activates that watch: see
 * pharos_hud_home_hit(). */
#define PHAROS_HUD_HOME_MAX 16
/* PH_TICK_MAX, held equal to it where both are in sight (pharos_hud.c). */
#define PHAROS_HUD_TICK_MAX 20
struct pharos_hud_home {
    unsigned n;
    const char *label[PHAROS_HUD_HOME_MAX];
    uint8_t state[PHAROS_HUD_HOME_MAX];
    uint8_t fade[PHAROS_HUD_HOME_MAX];
    uint8_t score[PHAROS_HUD_HOME_MAX];
    /* WHICH DOTS GET A NAME.
     *
     * Fourteen names do not fit on this dial: twelve do,
     * and the two that would not fit were being drawn through the headline.
     * So the caller decides which are worth naming (whichever holds the radio,
     * anything with something to report, and whatever is selected) and the
     * rest stay as bare dots. An instrument does not number every tick. */
    bool label_on[PHAROS_HUD_HOME_MAX];

    /* THE WIDTH THE CALLER SIZED ITS CHOICE AGAINST.
     *
     * Which labels to show is decided from how many fit, and how many fit is
     * decided from how wide the widest one is. That number was being worked
     * out twice - once by the caller over every armed watch, once here over
     * only the ones it had chosen - and two measurements of one quantity
     * disagree the moment the sets differ. A layout sized for a narrower
     * label than the capacity assumed puts a name somewhere there is not
     * room for it.
     *
     * The caller measures; the HUD uses what it was given. Zero means "work
     * it out yourself", for callers that do not care. */
    int16_t label_w;
    int active;          /* which watch holds the radio, or -1     */

    /* ---- THE TICKS: ONE PER ARMED CHECK, ON ITS QUESTION'S ARC ----
     *
     * The four entries above are the four questions and their names. These
     * are the checks behind them, in ring order: every check of the first
     * question, then of the second, and so on. `tick_group` is which
     * question (a ph_group_t), `tick_state` what the check itself says (a
     * ph_tick_t, from ph_tick_of), `tick_fade` how old that is (a
     * ptw_freshness_t). `tick_live` is the one holding the radio, or -1:
     * the beam points at it. Carried as plain bytes, as above. */
    unsigned ticks;
    uint8_t tick_group[PHAROS_HUD_TICK_MAX];
    uint8_t tick_state[PHAROS_HUD_TICK_MAX];
    uint8_t tick_fade[PHAROS_HUD_TICK_MAX];
    int tick_live;
    const char *headline;/* "all quiet", "ALERT", ...              */
    /* The keeper's face, from ph_mood_of()/ph_mood_frame(). Never chosen
     * here: see pharos_halo.h for why the face is derived, not picked. */
    uint8_t mood;        /* ph_mood_t                               */
    /* "1 attack . 1 tool" - only what was actually found. Empty hides it. */
    const char *counts;
    const char *sub;     /* "6 watches armed"                      */

    /* ---- THE TALLY: WHAT IS ACTUALLY AROUND YOU, WITHOUT ASKING ----
     *
     * The thing this device was worst at, and it was not a drawing problem.
     * Twenty-one detectors ran continuously, accumulated real findings into
     * the Survey, and then made somebody NAVIGATE to a lens to learn any of
     * it. The answer to "what is in this room" was four presses away on a
     * device whose entire purpose is to answer it.
     *
     * So the counts come to the front page and stay there. Three of them,
     * because three is what fits across the circle at a size worth reading,
     * and because the fourth thing anybody wants is already in the sentence
     * above them.
     *
     * They are counted in PLAIN THINGS - networks, devices, how many are
     * exposed - and never in the vocabulary of the engine that counted them.
     * Nobody holding this device is asking how many BSSIDs lack 802.11w
     * management frame protection. They are asking how many of these could
     * be knocked over, and that is what the label says. */
    /* SIX, IN TWO ROWS OF THREE, AND THE ZEROES STAY.
     *
     * Three was the circle's comfortable width and it was the wrong answer:
     * with only CAMERAS, TRACKERS and ATTACKS on the glass, the device found
     * a Flipper Zero in the room, said so in the sentence, and moved no
     * counter at all. A tally that silently omits a category it can detect
     * is worse than no tally - the operator learns the list is the whole
     * list.
     *
     * So all six, always, including the ones reading zero. A zero is the
     * device saying it looked, and the full set teaches what this thing can
     * find without anybody reading a manual. That is the one idea worth
     * taking wholesale from the comparable project: their twelve-counter
     * strip is on screen permanently and it is why their device feels
     * knowable. */
    struct {
        const char *label; /* "CAMERAS", "TRACKERS", ...         */
        uint16_t count;
    } tally[6];
    unsigned n_tally;

    /* ONE SENTENCE, IN WORDS A PERSON USES.
     *
     * psv_line() has been writing these all along - "23 networks here. 6
     * would fall to a deauthentication flood." - and they were only ever
     * visible inside the Survey lens. This is where they belong. */
    const char *plain;
    const char *clock;   /* wall time, or uptime if never set      */
    uint8_t worst_state; /* drives the centre colour               */
    uint8_t worst_score; /* drives the rim arc                     */
};
void pharos_hud_home(const struct pharos_hud_home *h);

/* Which home dot is under the last touch, or -1. Uses the same layout the
 * paint used, so the thing you press is the thing you saw. */
int pharos_hud_home_hit(int16_t x, int16_t y);

/* BROWSE: show one lens and what it is for. */
void pharos_hud_browse(const char *name, const char *summary, const char *team,
                       unsigned index, unsigned total, uint32_t rgb);

/* A LENS' OWN ROWS HAVE NO PAGE OF THEIR OWN ANY MORE.
 *
 * They were a table with column headings (pharos_hud_detail), the last page
 * that looked like the face before this one. The UI layer now turns each
 * row into a story row with ph_row_face() and draws it with
 * pharos_hud_story(), on the cards WHO AND WHAT uses one tap earlier. */
/* FOUR ROWS, NOT SIX, AND WHY THE NUMBER WENT DOWN.
 *
 * Six rows fitted the glass at a 36 px pitch. This panel is 466 px across a
 * 1.75 inch circle - 266 ppi - so 36 px is 3.4 mm, and a fingertip contact
 * patch is around 9 mm. The rows were legible and untappable, which is how
 * "sometimes I am not able to click them correctly" happens: not a calibration
 * fault, a target a finger physically cannot resolve.
 *
 * Four rows at 58 px is 5.5 mm, and each row's touch target spans the full
 * width of the glass, so only the vertical dimension has to be got right. The
 * cost is more paging, which is why the page controls are the two largest
 * targets on the screen. */
#define PHAROS_HUD_ROWS 4
#define PHAROS_HUD_ROW_PITCH 58


/* ---- the first-run guide ---------------------------------------------
 *
 * A device with twenty-one tools, four verdict colours and a touch surface
 * with no visible buttons cannot be learned by poking at it. The console
 * banner explained the controls, but the console is exactly where a new user
 * is NOT looking - they are looking at the glass.
 *
 * So the glass explains itself, once, on first boot: what this thing is, where
 * to press, what the colours mean, and how to read a verdict. It is the tour a
 * new phone gives you, and for the same reason.
 *
 * It is shown once (a flag in NVS) and can be replayed forever from the
 * console with `guide`, or from Settings. Nothing about it is modal beyond
 * that first run - somebody who knows the device skips it in one press.
 *
 * Each step names an ANIMATION rather than describing one, because the whole
 * point is to show the gesture rather than write a sentence about it: the
 * outline of the zone appears and a fingertip pulses inside it. You copy what
 * you just watched. */
typedef enum {
    PHAROS_GUIDE_ANIM_NONE = 0,
    PHAROS_GUIDE_ANIM_SIDES,   /* the two side zones, alternating   */
    PHAROS_GUIDE_ANIM_CENTRE,  /* the centre disc                   */
    PHAROS_GUIDE_ANIM_BOTTOM,  /* the bottom strip                  */
    PHAROS_GUIDE_ANIM_HOLD,    /* a press that expands: long-press  */
    PHAROS_GUIDE_ANIM_VERDICT, /* the four colours, named           */
    PHAROS_GUIDE_ANIM_RING,    /* the home ring of watch dots       */
    PHAROS_GUIDE_ANIM_PULL,    /* a fingertip drawn down the glass  */
    PHAROS_GUIDE_ANIM_CHIPS,   /* the evidence chips lighting       */
} pharos_guide_anim_t;

struct pharos_hud_guide {
    unsigned step;    /* 0-based                                    */
    unsigned total;
    const char *title;
    const char *line1; /* kept as two short lines rather than one    */
    const char *line2; /* wrapping block - see lesson 3 in the .c    */
    const char *hint;  /* what to do to move on                      */
    pharos_guide_anim_t anim;
    uint8_t mood;     /* ph_mood_t of the narrating keeper, on the steps
                       * with no demonstration (anim NONE)          */
    uint8_t teaches;  /* ph_tour_do_t: the gesture that finishes it  */
};

/* Draw one step. Safe to call every repaint: the animations are owned by LVGL
 * and are only restarted when the step actually changes. */
void pharos_hud_guide(const struct pharos_hud_guide *g);

/* ---- the card: one finding, explained --------------------------------
 *
 * The page an alert opens on, and the page a row of WHAT I FOUND opens. The
 * keeper wears `mood`; the kicker says what KIND of thing ("NEW ATTACK"),
 * the title names it, `when` says how long ago and how sure, `explain` is
 * the two or three sentences of what to do, wrapped to the circle here. */
struct pharos_hud_card {
    const char *kicker;
    uint32_t rgb;        /* the state colour: kicker, aura          */
    const char *title;
    const char *when;
    uint8_t when_heard;  /* `when` carries a name from the air: draw
                          * it as it was heard, with no typesetting   */
    const char *explain;
    const char *hint;    /* what a press does from here             */
    uint8_t mood;        /* ph_mood_t                               */
    const void *glyph;   /* ph_glyph_t of the thing found, or NULL  */
    uint8_t prop;        /* ph_prop_t: the modelled thing, over glyph */
    const char *action;  /* a drawn button in the hint's place, or NULL;
                          * its press arrives as PHAROS_NAV_ACTION       */
};
void pharos_hud_card(const struct pharos_hud_card *c);

/* Where you are among the swipeable places, 0..4, or -1 for "not among
 * them" (detail pages, the guide). The receive-only tell moves to the dot. */
void pharos_hud_pager(int at);

/* ---- WHAT I FOUND, AND EVERY OTHER LIST ------------------------------ */
struct pharos_hud_story_row {
    const char *kicker;  /* "ATTACK", "HACKING TOOL"; empty for a row
                          * that is one line, which is then set in the
                          * middle of its card                        */
    const char *name;    /* "someone is deauthing"                   */
    const char *age;     /* "2m ago", or a short reading: "c11 -75"  */
    uint32_t rgb;        /* the state colour of its kind            */
    bool plain;          /* a fact, not a door: no chevron. With no
                          * age either, its name runs to the edge    */
    /* A READING, SET LARGE AT THE RIGHT EDGE. With one, `name` is its label
     * on the same line and the row has no kicker or age: what a detector
     * measured, or what a setting is set to. The label gives ground before
     * the value does and is the only half ever cut (ph_pair_fit). NULL or
     * empty for every other row. */
    const char *value;
    uint32_t value_rgb;  /* the reading's colour                    */
    bool still;          /* a press leaves the page where it is, so the
                          * card does not light under the finger     */
};
/* One page of rows on the row zones: finds newest first, a place's watches,
 * the facts behind a find, or a detector's own rows. A list that is all on
 * one page is laid out for the rows it has. With nothing to list (n 0 on
 * page 0) the keeper reads, wearing `mood`. */
void pharos_hud_story(const char *title, const char *summary,
                      const struct pharos_hud_story_row *rows, unsigned n,
                      unsigned page, unsigned pages, uint8_t mood,
                      const char *hint);

/* ---- QUICK SETTINGS -------------------------------------------------- */
/* Four tiles, two by two, in the middle of the glass where the circle is
 * widest. A list of four rows is as wide as its narrowest row, which on a
 * round panel leaves the widest part of it empty; a square of tiles fits a
 * circle the way a list never will.
 *
 * `lit` is how much of the tile is filled, 0..100: a level (brightness), or
 * all of it for a thing that is on and none for a thing that is off. The
 * tiles sit on the row zones, so a tap reports rows 0..3 reading across and
 * then down. */
#define PHAROS_HUD_TILES 4
struct pharos_hud_tile {
    const char *label;   /* "BRIGHTNESS"                              */
    const char *value;   /* "50%", "On": short, it is set large       */
    const char *note;    /* "tap for 75%": what a tap does, or why    */
    uint32_t rgb;
    uint8_t lit;         /* 0..100                                    */
};
void pharos_hud_tiles(const char *title, const char *summary,
                      const struct pharos_hud_tile tiles[PHAROS_HUD_TILES],
                      const char *hint);

/* The drawer card's picture: the detector's family (ph_domain_t). Set before
 * pharos_hud_browse(). */
void pharos_hud_browse_family(int dom);

/* Charge, drawn on the rim above every page. `present` false hides it, which
 * is the honest answer on a board running from USB with no pack fitted. */
/* HOW MUCH OF THE BATTERY THE OPERATOR WANTS ON THE GLASS.
 *
 * The rim arc alone could not answer either question somebody actually asks:
 * what percentage, and is it going up. A thin coloured arc says "roughly this
 * full" and says nothing at all about charging, so the only way to find out
 * was the console - which is exactly where a person holding the device is not
 * looking.
 *
 * ALWAYS is not the default. The screen is the loudest thing about this
 * device in a dark room, and a permanent readout costs both attention and a
 * little power, so the default reports itself only when there is something to
 * say: charging, or low enough to matter. Somebody who wants it all the time
 * says so once. */
/* Below this, AUTO speaks up. Chosen so there is time to do something about
 * it rather than as a round number: a sweep is minutes, not seconds. */
#define PHAROS_BATT_LOW_PCT 25

typedef enum {
    PHAROS_BATT_OFF = 0,  /* the rim arc only, as before        */
    PHAROS_BATT_AUTO,     /* when charging, or when it is low   */
    PHAROS_BATT_ALWAYS,
    PHAROS_BATT_MODE_N,
} pharos_batt_mode_t;

void pharos_hud_battery_mode(pharos_batt_mode_t m);
void pharos_hud_battery(uint8_t pct, bool charging, bool present, bool approx,
                        bool external);

/* The boot splash and the `screen test` command. */
void pharos_hud_splash(const char *version, bool fence_clean);

/* Switch home-page effects off, one bit each (0 = all on, which is normal).
 * A bench control: `screen fx <mask>` on the console, so the cost of each
 * effect to the frame time and to the radio can be measured one at a time. */
#define PHAROS_HUD_FX_PING   0x01u /* the ring leaving the listening dot  */
#define PHAROS_HUD_FX_SWEEP  0x02u /* the beam travelling between watches */
#define PHAROS_HUD_FX_POP    0x04u /* the dot growing as the beam lands   */
#define PHAROS_HUD_FX_GLANCE 0x08u /* the keeper looking where it went    */
#define PHAROS_HUD_FX_FLOAT  0x10u /* the keeper's slow float             */
#define PHAROS_HUD_FX_DIP    0x20u /* pages changing in the dark          */
#define PHAROS_HUD_FX_GLIDE  0x40u /* a page's heading settling in        */
#define PHAROS_HUD_FX_ARCS   0x80u /* the home rim's four arcs             */
#define PHAROS_HUD_FX_TICKS  0x100u /* the home rim's ticks                */
void pharos_hud_fx_off(uint32_t mask);

/* Which way the page change about to be painted went: below zero is back
 * (out of a page, or to the place before), above zero is on (into a page,
 * or to the place after), zero is nowhere. The next page painted lets its
 * heading settle in from that side (ph_glide_at) and the note is used up.
 * Touches no widget, so it needs no display lock. An alert that puts itself
 * in front says nothing here, and cuts in. */
void pharos_hud_travel(int dir);
/* The hold ring, to look at: a height (ph_hold_head), or below
 * zero to play it through. The caller holds the display lock. */
void pharos_hud_hold_show(int v);
/* The hold's comets are climbing: do not repaint the page under them. */
bool pharos_hud_holding(void);
void pharos_hud_toast(const char *msg);
/* Housekeeping for a page nobody is repainting (the drawer): times out the
 * toast. Call with the display lock held. */
void pharos_hud_tick(void);

/* Paint six full-screen colour patches with their names.
 *
 * A panel driven with the wrong channel order still shows black as black and
 * white as white - only the mid-tones move - so a photograph of a normal screen
 * cannot tell you what is wrong. Naming each patch can: if the patch labelled
 * RED is blue, the red and blue channels are swapped; if everything is shifted,
 * the byte order is. It turns a guess into a reading. */
void pharos_hud_colourbars(void);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_HUD_H */

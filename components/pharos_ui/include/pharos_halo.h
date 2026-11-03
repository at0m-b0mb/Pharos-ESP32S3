/* Pharos - HALO: the second design system
 *
 * HALO replaces LUMEN. LUMEN was right about the things it set out to fix -
 * the type floor, the reading order, the cost of decoration - and every one
 * of those survives here unchanged, because they were measurements of this
 * panel rather than opinions about it. What LUMEN got wrong is visible the
 * moment you photograph all twenty-one lenses side by side, which is a thing
 * nobody did until tools/screen/sweep.py existed:
 *
 *   1. TWENTY-ONE LENSES DRAW TWENTY-ONE IDENTICAL FACES. The only thing
 *      separating Watch from Census from Roster on the glass is a 16 px word
 *      at the top of the circle and the text in the middle. An operator
 *      turning the dial has no idea where they are until they stop and read.
 *      A contact sheet of the whole product looks like one screenshot
 *      repeated, and that is not a style - it is a wayfinding failure.
 *
 *   2. THE BIG NUMBER MEANS A DIFFERENT THING ON EVERY FACE. Watch shows
 *      `0 / 60` (a score against its ceiling). Survey shows `4` (a count of
 *      networks). Ring shows `11 of 16` (a selection). Census shows
 *      `worst of 5` with `58` underneath (a grade). All four were drawn in
 *      the same slot, in the same type, inside the same gauge - so the gauge
 *      was claiming to measure a count, and the operator learned to distrust
 *      the one component whose whole job is to be trusted at a glance.
 *
 *   3. THE EVIDENCE WAS UNREADABLE. Four chips, dim grey on true black, at
 *      16 px, carrying nothing but a four-letter family name. They say WHICH
 *      families fired and nothing about how much each one contributed, which
 *      is the question the score raises and then refuses to answer.
 *
 *   4. HALF THE GLASS WAS EMPTY. The annulus between the aura at r=150 and
 *      the gauge at r=206 carries nothing on any face. That is 40% of the
 *      panel's area, on the most expensive component in the bill of
 *      materials.
 *
 * ---------------------------------------------------------------------------
 * WHAT HALO CHANGES
 *
 *   IDENTITY.  Every lens belongs to a DOMAIN (Wi-Fi, BLE, sub-GHz, audio,
 *              system, training, air) and carries a GLYPH drawn from the
 *              domain's own vocabulary. Both are on the glass at all times,
 *              at the top, in the domain's colour. You know where you are
 *              before you read a word. See ph_domain_of() - it is derived
 *              from the lens id, so a lens added tomorrow gets this for free
 *              and nobody has to remember to register it.
 *
 *   ARCHETYPE. A face is one of four shapes, and the shape is DERIVED from
 *              the display contract rather than chosen by a lens author. A
 *              count never gets a threat gauge again; a verdict always does.
 *              See ph_archetype_of().
 *
 *   EVIDENCE.  One weighted bar instead of four chips. A segment's WIDTH is
 *              that family's contribution to the raw score and its FILL is
 *              how confident the signature behind it is. You can see which
 *              family is carrying the verdict without reading anything.
 *
 *   THE BEAM.  Home becomes what the product is named after. One radio
 *              serves every armed watch in turn, so a beam sweeps to the
 *              watch currently holding it. It is the only looping animation
 *              on the device and it is not decoration: it answers "which of
 *              these dots is live right now", which the old faded-dot scheme
 *              could only answer in the past tense.
 *
 * ---------------------------------------------------------------------------
 * WHAT HALO MAY NOT CHANGE - the measured laws
 *
 * These are not style. Each one is a number taken off this panel, usually
 * after it shipped wrong, and HALO inherits every one of them:
 *
 *   - PR_SAFE_R 224. Where the glass stops.
 *   - The type floor is 14 px. 12 px at 266 ppi is 1.1 mm of cap height.
 *   - A touch row is PH_ROW_H and a touch target is PR_TOUCH_MIN.
 *   - GOOD / WARN / HIGH / BAD are frozen and asserted byte-for-byte.
 *   - Text is budgeted where it is DRAWN (ps_capacity_at), never on-axis
 *     for an off-axis box.
 *   - No wrapping labels, no curved lv_line, per-bbox anchors, dirty-check
 *     every write. Those four are why the frame drop is 0%.
 */
#ifndef PHAROS_HALO_H
#define PHAROS_HALO_H

#include <stdbool.h>
#include <stdint.h>

#include "pharos_lens.h"
#include "pharos_round.h"
#include "pharos_style.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- domains ---------------------------------------------------------
 *
 * The seven families a lens can belong to, and the thing that makes a
 * twenty-one item list navigable: you are never choosing from twenty-one
 * things, you are choosing a family and then one of four.
 *
 * The domain is read off the lens id's prefix (`wifi.watch` -> WIFI). That is
 * deliberate: the alternative is a table mapping lens ids to domains, which
 * is a second list to keep in step with the first, and the first is already
 * self-registering. A lens whose prefix is not known lands in SYSTEM, which
 * is the honest answer - it is a tool, we do not know what kind.
 */
typedef enum {
    PH_DOM_WIFI = 0, /* 802.11                                       */
    PH_DOM_BLE,      /* Bluetooth Low Energy                         */
    PH_DOM_RF,       /* sub-GHz and everything else on an antenna    */
    PH_DOM_AUDIO,    /* the microphone                               */
    PH_DOM_NET,      /* inventory across radios                      */
    PH_DOM_AIR,      /* airspace: drones and their operators         */
    PH_DOM_TRAIN,    /* simulations. Never the room.                 */
    PH_DOM_SYSTEM,   /* the device talking about itself              */
    PH_DOM_N,
} ph_domain_t;

ph_domain_t ph_domain_of(const char *lens_id);

/* The domain's name, as it is drawn on the glass. Four to six characters,
 * because this is set at PS_TYPE_LABEL beside a glyph and the pair has to
 * clear the chord at PH_Y_IDENT. */
const char *ph_domain_name(ph_domain_t d);

/* The domain's accent. NOT a verdict colour - see the contract note in
 * pharos_style.h. These are chrome: they say what KIND of instrument this
 * is, never how alarmed to be, and nothing here may collide with the four
 * frozen verdict colours. test_halo.c asserts that separation. */
uint32_t ph_domain_colour(ph_domain_t d);

/* ---- glyphs ----------------------------------------------------------
 *
 * A glyph is drawn, not typed. The alternative is an icon font, which means
 * shipping a second typeface for twenty-one pictures, and a bitmap atlas,
 * which means somebody maintaining PNGs that cannot be bounds-checked.
 *
 * So a glyph is up to PH_GLYPH_MAX strokes in a 32x32 box whose origin is its
 * centre, in tenths of a box unit (-160..+160). Scaling is integer and the
 * renderer is four lines long. Arcs are expressed as strokes too - at this
 * size the eye cannot tell a three-segment polyline from a curve, and a
 * polyline needs no trigonometry on the device.
 */
#define PH_GLYPH_MAX 10

typedef struct {
    int16_t x0, y0, x1, y1; /* tenths of a box unit, origin at centre */
} ph_stroke_t;

typedef struct {
    uint8_t n;
    ph_stroke_t s[PH_GLYPH_MAX];
} ph_glyph_t;

/* The glyph for a lens. Every lens has one; an unknown id gets the domain's
 * generic mark rather than nothing, because a blank where an identity should
 * be reads as a rendering fault. */
const ph_glyph_t *ph_glyph_of(const char *lens_id);

/* The same mark, asked for by domain. The tally and the logbook draw one per
 * FAMILY rather than per lens, and routing that through a synthesised lens id
 * would be a string round-trip to answer a question that is already a
 * domain. */
const ph_glyph_t *ph_glyph_of_domain(ph_domain_t d);

/* Place stroke `i` of a glyph at centre (cx, cy) scaled to `size` pixels
 * across. Returns false when i is past the end, so the caller loops on it. */
bool ph_glyph_stroke(const ph_glyph_t *g, unsigned i, int16_t cx, int16_t cy,
                     int16_t size, int16_t *x0, int16_t *y0,
                     int16_t *x1, int16_t *y1);

/* ---- face archetypes -------------------------------------------------
 *
 * THE FIX FOR "THE BIG NUMBER MEANS SOMETHING DIFFERENT EVERY TIME".
 *
 * A lens does not choose its archetype and cannot get it wrong. It is
 * derived from the two flags the display contract already carries, which
 * were already saying exactly this and were only ever read by the home ring:
 *
 *   has_score false                 -> COUNT or STATE. There is no score, so
 *                                      there is no gauge. Drawing one was the
 *                                      lie.  Which of the two depends on
 *                                      whether `big` is a number.
 *   has_score, has_alert false      -> VERDICT. The score IS a threat scale
 *                                      (that is what leaving has_alert false
 *                                      means), so the gauge is honest.
 *   has_score, has_alert true       -> GRADED. There is a number and it is
 *                                      not alarm: Census grading the
 *                                      neighbours' routers, Audit showing
 *                                      charge. The arc is drawn in CHROME,
 *                                      not in a verdict colour, and the
 *                                      alert level drives the aura instead.
 *
 * That last distinction is the one that cost real bugs twice - Locate painted
 * closeness on the threat palette and went red as you walked towards your own
 * target, and sys.audit painted alarm red at 100% battery. Both were a face
 * deriving threat from a number that was not threat. Here it cannot: the
 * archetype decides where the colour comes from.
 */
typedef enum {
    PH_FACE_VERDICT = 0, /* a graded judgement. Gauge in verdict colour  */
    PH_FACE_GRADED,      /* a number that is not alarm. Gauge in chrome  */
    PH_FACE_COUNT,       /* an inventory. No gauge at all                */
    PH_FACE_STATE,       /* a mode or a choice. No gauge, no number      */
    PH_FACE_N,
} ph_face_t;

ph_face_t ph_archetype_of(const struct pharos_lens_display *d);

/* Does this archetype draw the score arc? Kept as a function rather than a
 * comparison at each call site, because "COUNT and STATE have no gauge" is a
 * rule and rules that are spelled out in six places drift. */
bool ph_face_has_gauge(ph_face_t f);

/* Where the face takes its colour from. The whole point of the archetype. */
uint32_t ph_face_colour(ph_face_t f, const struct pharos_lens_display *d,
                        ph_domain_t dom);

/* ---- confidence ------------------------------------------------------
 *
 * MOVED TO pharos_core/include/pharos_conf.h.
 *
 * It started here because the evidence bar was the first thing that needed
 * it. It belongs in core: the catalogue grades its signatures with it, and
 * an engine that had to include a UI header to say how sure it was would be
 * the wrong dependency in the wrong direction. The rules and the reasoning
 * are all in that file. */
#include "pharos_conf.h"

/* ---- the vertical rhythm ---------------------------------------------
 *
 * Named bands in dy from centre. Same discipline as LUMEN - content goes at
 * these offsets and nowhere else - but the bands themselves moved, because
 * LUMEN's were laid out around a gauge-with-text-inside and HALO has an
 * identity row at the top and a weighted bar in the middle.
 *
 * The chord at each band, at PR_SAFE_R 224, is what decides whether a line
 * fits. Quoted here so nobody has to re-derive it, and asserted in
 * test_halo.c so the comment cannot rot:
 *
 *      dy      chord      characters at PS_TYPE_BODY (20 px, 12 px/char)
 *    -196       216              18
 *    -150       333              27
 *    -112       388              32
 *     -72       424              35
 *       0       448              37
 *     +64       429              35
 *    +112       388              32
 *    +152       329              27
 *    +192       230              19
 */
/* THESE THREE MOVED DOWN AFTER THE TRACK TEST, NOT BEFORE IT.
 *
 * The first draft had them at -168 / -118 / -78, every one of which clears
 * the GLASS and two of which are inside the gauge track. The identity group
 * is 206 px wide once the glyph is counted, and at dy=-168 its top corners
 * sit at radius 201 against a track whose inner edge is 199; the pulse is
 * 288 wide and fouled it by more. Both passed a chord test and failed a
 * corner test, which is the whole reason ph_box_clears_gauge() exists.
 *
 * The present values leave 10 px between the identity row and the pulse,
 * 14 between the pulse and the drill banner, and 26 before the hero - and
 * every band's worst corner is at most 194 against the track's 199. */
#define PH_Y_IDENT   (-144) /* glyph + lens name. ALWAYS.               */
#define PH_Y_PULSE    (-98) /* activity over time, as straight bars     */
#define PH_Y_SIM      (-52) /* THIS IS A DRILL. Reserved; never shared. */
#define PH_Y_HERO      (-8) /* the verdict word. The centre of gravity. */
#define PH_Y_METRIC    (46) /* the number, when there is one            */
/* THE SUPPORTING FIGURES NEED A BAND OF THEIR OWN.
 *
 * The first draft drew them at PH_Y_METRIC + 46, which is 92, which is
 * PH_Y_EVIDENCE - so the detail line and the evidence bar were written to
 * the same row and the glass showed one through the other. Neither the host
 * tests nor the renderer caught it, because both were checking that each
 * band fits the CIRCLE and neither was checking that two bands are not the
 * same number. A band that is computed from another band is not a band. */
#define PH_Y_DETAIL    (82) /* the supporting figures                   */
#define PH_Y_EVIDENCE (100) /* the weighted bar                         */
#define PH_Y_EVLABEL  (124) /* its labels, directly under their segment */
#define PH_Y_WHY      (152) /* the ONE specific finding                 */
#define PH_Y_ACTION   (180) /* what to do about it                      */
#define PH_Y_FOOT     (202) /* page pips, clock, the receive-only tell  */

/* CHARGE GOES IN THE NOTCH, AND ONLY ON HOME.
 *
 * It has now been in four places and three of them were wrong. Inside the
 * dial it was in the working area and landed on the ring's top label. On the
 * rim it was pressed against its own arc, because the band between the track
 * and the glass is eleven pixels and the smallest face here is fourteen. At
 * the arc's ENDS a horizontal box 30 degrees off top has its far corner at
 * radius 228-232 against a safe radius of 224, and pulling it in until the
 * corner fits puts its near edge at 195, inside the track at 199.
 *
 * HALO's first draft repeated the second of those: a rail at dy=-200 which
 * clears the GLASS by chord and sits at radius 208, square inside the track.
 * The host test passed, because it was checking text against the glass and
 * the glass is not the only thing up there. The test checks the track now.
 *
 * So it goes where a watch face puts it - the bottom notch the gauge's 270
 * degrees deliberately leaves open - and it goes there only on HOME. Every
 * working face shows the arc alone: colour already says charging, fill
 * already says how much, and a lens face has better uses for the glass than
 * a figure nobody is reading. The exact value is a row in sys.audit. */
#define PH_Y_CHARGE   (186)

/* ---- the notch -------------------------------------------------------
 *
 * The gauge sweeps 270 degrees and leaves 90 open at the bottom. That gap is
 * the ONLY place content may cross the track's radius, and knowing where it
 * is turns "will this collide" from a judgement into arithmetic.
 *
 * Bearings are degrees clockwise from 12 o'clock, matching pharos_round. The
 * notch is centred on straight down. */
#define PH_NOTCH_LO   135
#define PH_NOTCH_HI   225

/* ---- where the watch dots sit ----------------------------------------
 *
 * TWO HUNDRED DEGREES, NOT THE GAUGE'S TWO HUNDRED AND SEVENTY.
 *
 * The dots followed the gauge's arc, which ends at 135 and 225 - and at
 * r=178 those two bearings land at dy=+126, dx=+-126, which is exactly
 * where the lower row of the tally's outer cells are. Photographed, a watch
 * dot sat on the "S" of SKIMMERS. Moving the tally up only postpones it,
 * because the collision is between two things both reaching for the widest
 * part of the circle.
 *
 * The dots do not need the full sweep. 200 degrees centred on the top
 * leaves the whole lower third of the rim to the counters, the sentence and
 * the clock, and it reads better besides: a row of watches across the top
 * of the face, with the lamp turning among them. */
#define PH_DOT_START  260
#define PH_DOT_SWEEP  200

/* Is this bearing inside the gauge's opening? */
bool ph_in_notch(float deg);

/* Would a text box of `w` x `h`, centred at (dx, dy) from screen centre,
 * collide with the gauge track or escape the glass?
 *
 * Checks all four CORNERS, not the centre and not the edge midpoints. A
 * horizontal box 30 degrees off the top of this panel clears on its near
 * edge and fouls on its far corner, which is exactly how the charge readout
 * came to be drawn through its own arc. Returns true when the box is safe. */
bool ph_box_clears_gauge(int16_t dx, int16_t dy, int16_t w, int16_t h);

/* THE WIDEST A CENTRED BAND OF HEIGHT `h` MAY BE AT OFFSET `dy`.
 *
 * This replaces the judgement every caller used to have to make, and get
 * wrong: budget against PR_SAFE_R and your text runs under the gauge track;
 * budget against PH_INNER_R and you throw away most of the bottom of the
 * panel, where the gauge is not drawn at all.
 *
 * Both answers are right somewhere. The track is in the way for 270 degrees
 * and absent for 90, so the honest width depends on WHERE the band is, and
 * the action line - which sits in the notch - loses more than half its room
 * to a rule that exists for the three quarters of the circle it is not in.
 * Measured: 9 characters against PH_INNER_R, 23 against the real boundary.
 *
 * So ask. The answer accounts for the glass, the track and the notch
 * together, by testing the box's own corners, which is the only test that
 * catches the case where a box clears on its near edge and fouls on its far
 * corner. */
int16_t ph_band_halfwidth(int16_t dy, int16_t h);

/* The same answer, computed rather than remembered. Only the tests want
 * this: they assert the cache and the scan agree, which is the one way a
 * memoisation can be wrong. */
int16_t ph_band_halfwidth_uncached(int16_t dy, int16_t h);

/* How many characters of `t` fit a centred band of that height at that
 * offset. The thing nearly every caller actually wants. */
unsigned ph_band_capacity(ps_type_t t, int16_t dy);

/* The gauge. Same radius and weight as LUMEN's, because that was measured
 * against the bezel and has not changed, but HALO draws a second hairline
 * inside it carrying the ceiling as an ARC rather than a tick - "everything
 * past here was unreachable" is a range, and a range drawn as a point was
 * read by three different people as "the score should be here". */
#define PH_RING_R     206
#define PH_RING_W      14
#define PH_CEIL_R     192
#define PH_CEIL_W       3

/* Working radius on a page that has a gauge.
 *
 * THIS IS DERIVED FROM THE CEILING HAIRLINE, NOT FROM THE TRACK, AND THAT
 * DISTINCTION COST A PIXEL. Fitted against the track's inner edge it came
 * out at 189 against a hairline at 188, so the widest content on the page
 * would have been drawn one pixel over the mark that says what the
 * observation could not have earned. Nothing on a gauge page may use
 * PR_SAFE_R for a horizontal budget either - content fitted against the
 * glass runs underneath the track, which shipped once with two evidence
 * chips sitting on top of the arc.
 *
 * So it is derived from the innermost thing the gauge draws, less a margin,
 * and the three numbers stay in step because two of them are computed from
 * the first rather than typed in again. */
#define PH_INNER_R    (PH_CEIL_R - PH_CEIL_W / 2 - 8)

/* The identity glyph, and the row it sits in. */
#define PH_GLYPH_SIZE  26
#define PH_IDENT_GAP   10

/* A list row. 58 px because a fingertip contact patch is about 9 mm and this
 * panel is 266 ppi; inherited from LUMEN unchanged, which inherited it from
 * the face before that. Four of them, not six. */
#define PH_ROW_H       58
#define PH_ROW_GAP      8
#define PH_ROWS         4

/* ---- fitting a line ---------------------------------------------------
 *
 * THE MECHANISM THAT SHOULD HAVE EXISTED BEFORE ANY BAND HAD A FIXED SIZE.
 *
 * The layout used to ask "does this string fit this band at this size", and
 * when the answer was no the string was cut. That is the wrong question in
 * both halves. A round panel's chord changes with every row, the engines
 * write sentences whose length they cannot know in advance, and the type
 * scale has six steps precisely so that a line can be set smaller rather
 * than said less completely.
 *
 * So: try the largest step the caller allows, and keep stepping down until
 * the whole string fits. Only if even the smallest step will not hold it is
 * anything cut - and then it is cut with an ellipsis, which is visible, and
 * at the END, where the reader can tell. Cutting a sentence silently is how
 * "Broad, spoofed deauth. Preserve the log." became "Broad, spoofed deauth."
 * and the operator lost the half that says what to do.
 *
 * Fixing PS_EM_W to the measured width of the real typeface showed this was
 * needed in twenty-three places across the shipping engines: every one of
 * them was a string that had never fitted and had been quietly clipped on
 * the glass for four releases.
 *
 * Writes the text to draw into `out` and returns the step to draw it at.
 * `fitted` receives whether the whole string survived. */
ps_type_t ph_fit_line(const char *s, int16_t dy, int16_t r, ps_type_t max,
                      ps_type_t min, char *out, unsigned cap, bool *fitted);
/* Pass r = PH_BAND to measure against the glass, the track and the notch
 * together - which is what a line on the face wants. A caller with its own
 * boundary, such as a card column, passes that radius instead. */
#define PH_BAND 0

/* ---- the evidence bar ------------------------------------------------
 *
 * One bar, split into one segment per family that fired, each as wide as
 * that family contributed. Replaces four fixed chips whose only information
 * was on/off.
 *
 * WIDTH IS CONTRIBUTION, AND THAT HAS TO BE GUARDED. A family contributing
 * 2 points of 90 earns 2% of the bar, which at PH_INNER_R*2 is 7 px - too
 * narrow to carry a label, too narrow to see, and too narrow to touch. So a
 * segment has a floor, the floor is taken out of the segments that can
 * afford it, and if there are more families than the bar can show at the
 * floor then the WEAKEST ARE DROPPED and the bar says so. It does not shrink
 * everything until nothing is legible, which is what a naive proportional
 * layout does and is how instrument panels become unreadable.
 */
#define PH_EV_MAX      PHAROS_DISP_FAMILIES
#define PH_EV_H        14   /* the bar's height                        */
#define PH_EV_GAP      4

/* THE FLOOR IS A FINGERTIP, NOT A LEGIBILITY GUESS.
 *
 * The first draft put this at 40 px on the reasoning that a four-letter
 * family label needs about that much. It is the wrong question. A segment is
 * TOUCHABLE - tapping one opens that family's evidence on the detail page,
 * which is the shortest path from "why does it think that" to the answer -
 * and the moment it is touchable the floor is PR_TOUCH_MIN or it is a
 * control a thumb cannot hit. 40 is below 44 and the host test said so.
 *
 * In practice the floor almost never binds: four families on the bar's real
 * track get about 79 px each, which carries seven characters. It bites only
 * when the track is already too narrow for everything, and that is exactly
 * the case where dropping the weakest beats shrinking them all. */
#define PH_EV_MIN_W    PR_TOUCH_MIN

typedef struct {
    int16_t x, w;      /* left edge and width, screen coordinates      */
    uint8_t family;    /* which family index this segment is           */
    ph_conf_t conf;    /* how it is filled                             */
    bool lit;          /* did it actually fire                         */
} ph_ev_seg_t;

/* Lay out the evidence bar.
 *
 * `weight[i]` is family i's contribution in score points; `lit` is the bitmask
 * the display contract already carries. Families that did not fire are laid
 * out too, at the minimum width and unlit, because an evidence display that
 * shows only what fired cannot show what DIDN'T - and "shape never fired" is
 * most of why a verdict stayed low. That was the one genuinely good thing
 * about the four fixed chips and it is kept.
 *
 * Writes up to `cap` segments, returns how many it wrote. `dropped` receives
 * the number it could not fit. */
unsigned ph_ev_layout(const uint8_t *weight, unsigned n, uint8_t lit,
                      const ph_conf_t *conf, int16_t avail_w,
                      ph_ev_seg_t *out, unsigned cap, unsigned *dropped);

/* ---- the beam --------------------------------------------------------
 *
 * One radio, several armed watches, taking turns. The beam points at whoever
 * is holding it.
 *
 * It is the only thing on this device that animates continuously, and it
 * earns that by carrying information the static face cannot: the old home
 * ring faded a dot by age, which says when a watch last reported but not
 * which one is listening NOW. An operator watching the beam knows the next
 * reading is forty seconds away and from which detector, without reading a
 * word.
 *
 * ph_beam_deg() is a pure function of (which watch, how far through its lap,
 * how many watches) so it is host-tested rather than eyeballed, and it does
 * NOT simply snap to the active dot: it eases across the gap over
 * PH_BEAM_SWEEP_MS so the eye follows the handover. A beam that teleports
 * reads as a glitch.
 */
#define PH_BEAM_SWEEP_MS  600
#define PH_BEAM_WIDTH_DEG 26
#define PH_BEAM_R0        96
#define PH_BEAM_R1        196

/* Bearing of the beam, degrees clockwise from 12. `from` and `to` are dot
 * indices, `t_ms` is how long since the handover began, `n` the dot count.
 * With from == to this is just the dot's own bearing, which is the steady
 * state and the common case. */
float ph_beam_deg(unsigned from, unsigned to, unsigned n, uint32_t t_ms);

/* The beam's opacity as it sweeps: it dims through the handover and comes
 * back up on arrival, so the transit does not read as the beam ILLUMINATING
 * the watches it crosses. That was the first version and it was actively
 * misleading - it looked like six detectors reporting at once, which is the
 * exact claim the fading-dot scheme existed to avoid making. */
uint8_t ph_beam_opa(unsigned from, unsigned to, uint32_t t_ms);

/* ---- the pulse -------------------------------------------------------
 *
 * PHAROS_DISP_HISTORY seconds of activity as straight vertical bars.
 *
 * Straight, not curved, and that is not a style choice: LUMEN's first ribbon
 * was sixteen CURVED lv_line segments, each of whose bounding boxes spanned
 * most of the panel, and the device dropped 7% of its frames redrawing the
 * whole face whenever one bar moved. Straight bars anchored at their own
 * bounding box invalidate 9 px each. That measurement is in pharos_app.md
 * and it is why this is spelled out here.
 *
 * HALO's pulse is wider and taller than LUMEN's ribbon (which was 60 px of a
 * 466 px panel) and it has a baseline, so a quiet room reads as a flat line
 * rather than as an absence of drawing. "Is it frozen?" was a real question
 * asked of a face that drew nothing when nothing was happening.
 */
/* Sixteen bars at a pitch of 18 span 284, which is why the band is 288 and
 * not a round number: it is the smallest width that holds the history the
 * display contract actually carries, plus two pixels of air at each end. The
 * chord at PH_Y_PULSE is 388, so this clears the glass with room to spare -
 * and the clearance is checked rather than assumed, in test_halo.c. */
#define PH_PULSE_W      288
#define PH_PULSE_H       44
#define PH_PULSE_BAR_W   14
#define PH_PULSE_GAP      4

/* The stub a quiet second draws. See ph_pulse_bar(): nothing is not an
 * acceptable rendering of nothing. */
#define PH_PULSE_MIN_H    3

/* Geometry of bar `i` of `n`, for a history value 0..255. Returns false for
 * a bar that would fall outside the width, which is the caller's cue to stop
 * rather than to clamp - a clamped bar stacks on its neighbour and reads as
 * one tall event that never happened. */
bool ph_pulse_bar(unsigned i, unsigned n, uint8_t value, int16_t cx,
                  int16_t cy, int16_t *x, int16_t *y, int16_t *w, int16_t *h);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_HALO_H */

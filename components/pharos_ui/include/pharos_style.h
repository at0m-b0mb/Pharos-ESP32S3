/* Pharos - LUMEN: the design system
 *
 * Every screen on this device is built from the tokens and the five
 * components in this file. That is the whole point of it existing: twenty-one
 * lenses drawn by twenty-one hands look like twenty-one products, and the
 * operator has to relearn the glass each time they turn the dial.
 *
 * ---------------------------------------------------------------------------
 * WHY THE OLD FACE WAS REPLACED
 *
 * The face this replaces was an aircraft-instrument pastiche: a 24-tick bezel,
 * hairline arcs, and text down to 12 px. It photographed well. It did not read
 * well in a hand, which is the only place it is ever used, and three specific
 * things were wrong with it:
 *
 *   1. TYPE TOO SMALL. This panel is 466 px across a 1.75 inch circle - 266
 *      ppi. 12 px is about 1.1 mm of cap height. That is below what a person
 *      resolves at arm's length, and half the supporting text on the old face
 *      was set in it. LUMEN's smallest size is 14 and it is used for page
 *      counters and nothing else.
 *
 *   2. NO READING ORDER. Score, band, detail, why, advice and four pips were
 *      all on the glass at similar weight, so the eye had to search for the
 *      answer instead of landing on it. LUMEN fixes one order everywhere:
 *
 *          COLOUR -> WORD -> NUMBER -> EVIDENCE -> ACTION
 *
 *      You learn the verdict from the colour before you have read anything,
 *      the word confirms it, and the number is support - not the headline. An
 *      operator glancing at the device mid-corridor gets the answer from the
 *      first of those and can stop.
 *
 *   3. DECORATION THAT COST FRAMES. Those 24 bezel ticks carried no
 *      information and sat in the invalidation path of everything else. The
 *      device was dropping ~7% of frames (painted=257 missed=20 in the field
 *      log) while redrawing furniture. LUMEN draws nothing that does not mean
 *      something.
 *
 * ---------------------------------------------------------------------------
 * WHAT LUMEN MAY NOT CHANGE
 *
 * The four verdict colours. GOOD / WARN / HIGH / BAD are a contract with the
 * operator that outranks any visual refresh: a red on Census means what a red
 * on Watch means. They are reproduced here byte-identical to the face this
 * replaces, and test_style.c fails the build if they drift. Everything else -
 * chrome, spacing, type, motion - is ours to change.
 */
#ifndef PHAROS_STYLE_H
#define PHAROS_STYLE_H

#include <stdbool.h>
#include <stdint.h>

#include "pharos_lens.h" /* pharos_tone_t: the tone contract lives here */

#include "pharos_round.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- the type scale -------------------------------------------------
 *
 * Six sizes, and a screen may use at most four of them. More than that and
 * the hierarchy stops being a hierarchy - everything is "sort of important".
 *
 * The bottom of the scale is 14, not 12. See note 1 above; this is the single
 * change that did most for legibility, and it is why 28/32/36 were added to
 * the build - the old scale jumped 26 -> 48 with nothing usable between, so
 * every verdict WORD had to be set at 26 to fit, which made words look
 * subordinate to numbers set at 48. In LUMEN the word leads.
 */
typedef enum {
    PS_TYPE_MICRO = 0, /* 14 - page counters. Nothing else.        */
    PS_TYPE_LABEL,     /* 16 - chips, units, secondary             */
    PS_TYPE_BODY,      /* 20 - anything meant to be READ           */
    PS_TYPE_TITLE,     /* 28 - lens names, screen titles           */
    PS_TYPE_HERO,      /* 36 - the verdict word                    */
    PS_TYPE_METRIC,    /* 48 - a bare number, when it IS the point */
    PS_TYPE_N,
} ps_type_t;

/* THE TONE CONTRACT, WHERE IT CAN BE TESTED.
 *
 * The rule that matters most about tones - "a verdict colour means the same
 * thing on every page, and nothing else may borrow one" - lived only as a
 * switch inside ESP-only code, enforced by reading it.
 *
 * The mapping itself cannot move here, because half of it resolves to THEME
 * colours which are chosen on the device and deliberately mutable, while the
 * four below are frozen. So what moves is the part that carries the rule: the
 * frozen colour a tone is entitled to, or 0 for a tone that is not a verdict
 * and must therefore be drawn from the chrome. */
uint32_t ps_tone_verdict_colour(pharos_tone_t t);

/* Point size of each step, for layout maths on the host. */
extern const int16_t PS_TYPE_PX[PS_TYPE_N];

/* THE AVERAGE CHARACTER WIDTH, AND WHY IT IS 0.66 AND NOT 0.62.
 *
 * This is what the whole layout uses to decide whether a string fits, so it
 * has to be an OVER-estimate: guessing narrow puts text through the edge of
 * the glass, guessing wide only wastes a few pixels. That was always the
 * stated intent. It was wrong for four releases.
 *
 * MEASURED, against the shipping typeface rather than recalled, over mixed
 * case and digits at every size in the scale:
 *
 *     Montserrat-Regular    0.628 - 0.630 em
 *     Montserrat-Medium     0.634 - 0.639 em
 *     Montserrat-SemiBold   0.644 - 0.650 em
 *     Montserrat-Bold       0.652 - 0.658 em
 *
 * Every one of those is ABOVE 0.62, so the "deliberate over-estimate" was an
 * under-estimate for every weight the device draws - by one to two pixels a
 * character, which is twenty to thirty-five pixels over a thirty-character
 * line. That is the whole margin, and it is why long headlines were observed
 * to spill and the spill was written down as a quirk of the renderer rather
 * than fixed here. A fit function that answers "yes" to a line that does not
 * fit is worse than no fit function: everything downstream trusts it.
 *
 * 0.66 clears the heaviest weight with a hair to spare. Rounding is up, for
 * the same reason the constant is. */
#define PS_EM_W(px) (((px) * 66 + 99) / 100)

/* Width in px of an n-character run at a type step. */
int16_t ps_text_w(ps_type_t t, unsigned chars);

/* The largest step at which `chars` characters fit on ONE line, centred at
 * vertical offset dy, inside radius r. Returns PS_TYPE_N when nothing fits -
 * which means SHORTEN THE STRING, never "draw it and hope". */
ps_type_t ps_fit(unsigned chars, int16_t dy, int16_t r);

/* How many characters fit at a step and offset. Use to truncate with care. */
/* HOW MANY CHARACTERS FIT IN A BOX CENTRED AT (dx, dy) INSIDE RADIUS r.
 *
 * ps_capacity() below answers this for dx = 0, and answering it for dx = 0 is
 * only right when the text IS on the vertical axis. The detail page's two
 * column headers are drawn at -72 and +72, and were fitted against the on-axis
 * chord: at dy = -164 that chord allows a string spanning -143..+143, which
 * centred at -72 reaches -215 - a radius of 275 on a panel that stops at 224.
 * Measured on the glass: "WHAT THIS PLACE IS LIKE" ran off the left edge on
 * four different detail pages.
 *
 * A box at dx has only (half - |dx|) of room on its tight side, so that is
 * what it gets. */
unsigned ps_capacity_at(ps_type_t t, int16_t dx, int16_t dy, int16_t r);

unsigned ps_capacity(ps_type_t t, int16_t dy, int16_t r);

/* ---- the verdict palette --------------------------------------------
 *
 * FROZEN. See the contract note at the top. */
#define PS_GOOD  0x39DB84u /* nothing to do here          */
#define PS_WARN  0xFFC34Au /* worth knowing               */
#define PS_HIGH  0xEF9239u /* one real finding            */
#define PS_BAD   0xE75142u /* act on this                 */
/* A rehearsal. Not on the verdict scale: a drill's card says the real words -
 * that is what is being tested - and must not also wear the real colour. */
#define PS_DRILL 0x7CC4FFu

/* The ground. AMOLED: an unlit pixel costs no power AND is a true black, so
 * the field is 0x000000 rather than a dark grey. Cards lift off it instead of
 * the field sinking behind them. */
#define PS_VOID  0x000000u

/* A verdict colour at aura strength - the same hue, mixed hard towards black,
 * for the glow behind the hero and the fill behind a card. Computed rather
 * than tabulated so a theme cannot get them out of step with the four above. */
uint32_t ps_tint(uint32_t rgb, uint8_t pct);

/* The verdict colour for a 0..100 threat score, and for an alert level. The
 * two exist separately because a score is not always a threat scale - see the
 * `alert` field on pharos_lens_display and the home ring shouting ALERT at a
 * neighbour's WPS. */
uint32_t ps_score_colour(int score);
uint32_t ps_alert_colour(uint8_t alert);

/* ---- the vertical rhythm --------------------------------------------
 *
 * Named bands, in dy from centre, so that a "context line" is in the same
 * place on the Watch face as on the Census face. Screens place content at
 * these offsets and nowhere else; that consistency is most of what makes
 * twenty-one lenses feel like one instrument.
 *
 * The bands are asymmetric on purpose. There is more room below the hero than
 * above it because the top of the circle carries the activity ribbon on every
 * live screen, and a ribbon that moves needs clear air above the text or the
 * eye reads the motion as the text flickering.
 */
#define PS_Y_RIBBON  (-150) /* activity over time                      */
/* THE DRILL BANNER NEEDS ITS OWN BAND.
 *
 * It was sitting at PS_Y_CONTEXT-30, which is inside the ribbon: a full-height
 * activity bar reaches -127 and the banner's top edge was -130. They touched
 * on the Footprint render. This banner is the one thing on the device that
 * must never be ambiguous - a training lens showing FLOOD LIKELY was once read
 * as a real attack on a real building - so it gets a reserved band, not the
 * gap under another one. */
#define PS_Y_SIM     (-116)
#define PS_Y_CONTEXT (-92)  /* channel, network, the lens name          */
#define PS_Y_HERO    (-18)  /* the verdict word. The centre of gravity */
#define PS_Y_METRIC  (30)   /* the number that supports it             */
#define PS_Y_DETAIL  (66)   /* supporting figures                      */
#define PS_Y_CHIPS   (104)  /* labelled evidence                       */
#define PS_Y_WHY     (140)  /* the ONE specific finding                */
#define PS_Y_ACTION  (170)  /* what to do...                           */
#define PS_Y_ACTION2 (192)  /* ...on two lines, because one was a lie  */

/* THE BOTTOM OF THE GAUGE IS EMPTY, SO PUT SOMETHING THERE.
 *
 * The score arc spans 270 degrees opening at the bottom, which leaves a clean
 * 90-degree notch at 6 o'clock that no reading ever occupies. The clock lived
 * at the TOP until a render showed it sitting on the watch dots - the ring is
 * crowded up there and empty down here. */
#define PS_Y_CLOCK   (192)
#define PS_Y_PAGE    (188)  /* the detail page counter                 */
#define PS_Y_TELL    (214)  /* the permanent receive-only pip          */

/* CHARGE, ABOVE EVERYTHING ELSE.
 *
 * The topmost slot on the face, chosen because it is the only offset free on
 * every page: the ribbon starts at -150, the guide's pips and the detail
 * title sit at -196, and nothing else goes above that. At this offset the
 * chord is 144 px wide, which is fourteen characters at PS_TYPE_LABEL - far
 * more than "100%" needs. */
#define PS_Y_BATT    (-212)

/* THE READING SITS WITH THE CLOCK, AND ONLY ON HOME.
 *
 * It has been three places and two of them were wrong. Inside the dial it was
 * in the working area and landed on the watch ring's top label. On the rim it
 * was pressed against its own arc, because the band between the score ring and
 * the glass is eleven pixels deep and the smallest face here is fourteen -
 * there is no version of "beside the arc" that is not touching it.
 *
 * The arc's ENDS do not work either, and that is geometry rather than taste: a
 * horizontal text box 30 degrees off the top has its far CORNER at radius 228
 * to 232 against a safe radius of 224, so it hangs off the glass, and pulling
 * it in until the corner fits puts its near edge at 195, inside the score ring
 * at 206. Measured on this panel, not guessed.
 *
 * So the number goes where a watch face puts it: the bottom notch, beside the
 * clock, which the gauge's 270 degrees deliberately leaves open. And it goes
 * there only on HOME. Every working face shows the arc alone - colour already
 * says charging, fill already says how much, and a lens face has better uses
 * for the glass than a figure the operator is not reading. The exact value is
 * a row in sys.audit for anyone who wants it. */
#define PS_Y_BATT_HOME (160)


/* THE GUIDE'S OWN BANDS.
 *
 * The first draft put its body text at +132/+162 and its hint at +198, which
 * are fine offsets on a rectangle and hopeless on a circle: the chord at +198
 * is 210 px, about thirteen characters. Ten primitives escaped the glass.
 * These are the bands where the text actually fits, with the animation living
 * in the clear space between the title and the first line. */
#define PS_Y_GUIDE_PIPS  (-196)
#define PS_Y_GUIDE_TITLE (-152)
#define PS_Y_GUIDE_L1    (112)
#define PS_Y_GUIDE_L2    (142)
#define PS_Y_GUIDE_HINT  (176)

/* WHY ADVICE GETS TWO LINES.
 *
 * The display contract carries 96 characters of advice and the chord at
 * PS_Y_ACTION holds about 30. The first LUMEN render truncated a real engine
 * string to "Broad, spoofed deauth." and threw away "Preserve the log." -
 * which is the half that tells the operator what to DO. Losing the verb
 * defeats the entire point of the line. Two fixed labels (never a wrapping
 * one - see lesson 3 in pharos_hud.c) hold about 54 characters between them,
 * which covers every advice string the engines currently produce. */

/* ---- motion ----------------------------------------------------------
 *
 * Three durations and one easing, because motion on this device has exactly
 * one job: to show that a value CHANGED, so a glance that arrives late still
 * knows something happened. It is never decoration - a device held in a dark
 * corridor by somebody who does not want to be noticed should not be
 * animating for fun.
 *
 * Nothing loops forever except the breath, and the breath is 4 s and ±6% of
 * opacity, which is under the threshold at which peripheral vision reports
 * motion. It exists so a quiet screen still looks alive rather than crashed -
 * "is it frozen?" was a real question asked of the old face.
 */
#define PS_MS_FAST   180 /* a chip lighting, a row highlighting     */
#define PS_MS_MOVE   420 /* an arc travelling to a new value        */
#define PS_MS_PAGE   200 /* a page fading in over another           */
#define PS_MS_BREATH 4000

/* ---- component geometry ---------------------------------------------- */

#define PS_AURA_R    150 /* the glow behind the hero                */
#define PS_RING_R    206 /* the score arc's radius                  */
#define PS_RING_W    14  /* ...and its weight                       */

/* THE GAUGE'S ANGLE SPACE, AND WHY IT IS A FUNCTION AND NOT A SUM.
 *
 * The score arc opens at the bottom: it starts at PS_GAUGE_START and sweeps
 * PS_GAUGE_SWEEP degrees clockwise from there. The start is applied ONCE, as
 * the LVGL arc's ROTATION, so every angle handed to that arc afterwards is
 * already relative to it.
 *
 * The ceiling tick added PS_GAUGE_START a second time. That put it 135 degrees
 * from where it belonged - and because the arc's own opening is at the bottom,
 * a mid-range ceiling landed in that opening, on top of the advice line. A
 * marker that says "this observation could not have got past here" pointing at
 * the wrong place is worse than no marker, so the conversion lives here, gets
 * host-tested, and is never written out as an addition again. */
#define PS_GAUGE_START 135
#define PS_GAUGE_SWEEP 270

/* Where a tick for pct of full scale sits, in the arc's OWN angle space.
 * Relative to the rotation, never absolute. */
int16_t ps_gauge_tick(uint8_t pct);

/* WRAP A SENTENCE ACROSS SEVERAL LINES, BREAKING ON WORDS.
 *
 * The bottom of a round face is narrow - two lines there hold about fifty
 * characters and the advice strings average a hundred - so the full text gets
 * a page of its own across the WIDE middle, where a line holds forty. This is
 * what fills it. Fixed lines, never an LVGL wrapping label: a label whose
 * height changes with its text moves the region that was invalidated, which is
 * lesson 4 in pharos_hud.c.
 *
 * Writes up to `nlines` strings of `linesz` bytes each into `out`, laid out
 * end to end, and returns how many it used. If the text does not fit, the last
 * line it wrote is marked - silently dropping the tail is how the face came to
 * show half a sentence in the first place. */
unsigned ps_wrap(const char *s, unsigned cap, char *out, unsigned nlines,
                 unsigned linesz);

/* The same lines, shared out evenly: as many as ps_wrap() would use and no
 * more, each as near the same length as the words allow. Filling every line
 * to the brim leaves whatever is over on the last one, and a sentence whose
 * last line is "it." reads as a mistake. Text that would be cut, or that
 * has a word longer than a line, is wrapped exactly as ps_wrap() does. */
unsigned ps_wrap_even(const char *s, unsigned cap, char *out, unsigned nlines,
                      unsigned linesz);

/* A CUT MAY NOT LAND INSIDE A CHARACTER.
 *
 * Every fit and wrap in this interface counts bytes, which is the right
 * over-estimate for width (a two-byte letter is still one glyph wide) and
 * the wrong place to cut: a network called "Caf\xC3\xA9 du Nord" cut after
 * the 0xC3 hands the font half a letter. Returns the largest length <= n
 * that ends on a whole UTF-8 character of s. */
unsigned ps_utf8_floor(const char *s, unsigned n);

/* SET THE DEVICE'S OWN LINES THE WAY A TYPESETTER WOULD.
 *
 * The engines and this interface write plain ASCII, which is what a serial
 * console, a host test and a log all want. The glass is not a console. On
 * the way to it, a line the DEVICE wrote has its typewriter marks replaced:
 *
 *     " - "  between two phrases   ->  a middle dot
 *     "..."                        ->  an ellipsis
 *     an apostrophe inside a word  ->  a typographic one
 *
 * ONLY FOR TEXT THE DEVICE WROTE. A network or a device name is somebody
 * else's and is drawn exactly as it was heard: "Guest - 5G" with its hyphen
 * changed is a different name. Callers that carry a name do not come here.
 *
 * Nothing it writes is wider than what it replaces, so a line that was
 * fitted in ASCII still fits. `out` holds at most outsz - 1 bytes and is
 * always terminated; a line too long for it is cut on a whole character. */
void ps_typeset(const char *in, char *out, unsigned outsz);

/* THE WORKING RADIUS ON A PAGE THAT HAS A GAUGE.
 *
 * PR_SAFE_R is where the GLASS stops. On the live and home faces the score
 * arc stops sooner, and content fitted against the glass runs underneath it:
 * the four evidence chips were laid out to +/-190 while the arc crosses their
 * row at +/-178, so the outer two sat on top of the gauge.
 *
 * Nothing on a gauge page may use PR_SAFE_R for a horizontal budget. It uses
 * this instead - the inner edge of the track, less a margin - and the two
 * numbers stay in step because this one is derived from the other two rather
 * than typed in again. */
#define PS_INNER_R   (PS_RING_R - PS_RING_W / 2 - 8)

/* A card is the list row, and it is 58 px tall because a fingertip contact
 * patch is about 9 mm and this panel is 266 ppi. 36 px rows were legible and
 * untappable, which is exactly how "I can't click them correctly" happens.
 * Four of them, not six. That trade - fewer rows, reachable ones - is the
 * same call the face this replaces got right, and it is kept. */
#define PS_CARD_H     58
#define PS_CARD_GAP   8
#define PS_CARDS      4

/* Smallest thing a finger can reliably hit here. Anything CLICKABLE that is
 * smaller than this is a bug, and test_style.c is where that gets caught. */
#define PS_TOUCH_MIN  PR_TOUCH_MIN

/* Is this rect a legal touch target? */
bool ps_touchable(int16_t w, int16_t h);

/* Widest a chip may be when n of them share the width available at PS_Y_CHIPS,
 * measured against PS_INNER_R because the gauge is in the way.
 * Returns 0 when n chips cannot be drawn at a legible size, which means draw
 * fewer - the caller shows the strongest and drops the rest, the way an
 * instrument does not number every tick. */
int16_t ps_chip_w(unsigned n);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_STYLE_H */

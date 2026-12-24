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
#include <stddef.h>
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

/* THE THING THAT WAS FOUND, DRAWN. A camera, glasses with a camera, a drone,
 * a tracker tag, hacking hardware, a phone leaking names, or an attack - so
 * the card shows what it is talking about and not only a word. `cat` is a
 * pcat_cat_t and `name` its catalogue line ("Meta device - glasses?"). */
const ph_glyph_t *ph_glyph_of_category(unsigned cat, const char *name);

/* THE THING THAT WAS FOUND, MODELLED. The item card shows a rendered prop at
 * the keeper's side - a camera, a body camera, a plate reader on its pole,
 * camera glasses, a drone, a tracker tag, the orange handheld, the pocket
 * sniffer with its face, a box with antennas, a transmitting mast, a phone
 * leaking names. Built in Blender by tools/avatar/build_props.py in the
 * keeper's own studio, so the two sit in one picture. This is the choice;
 * the pixels are device-only (pharos_prop_image in pharos_keeper.h). The
 * stroke glyph above stays as the fallback for a kind with no prop. */
typedef enum {
    PH_PROP_NONE = 0,
    PH_PROP_CAMERA,
    PH_PROP_BODYCAM,
    PH_PROP_PLATECAM,
    PH_PROP_GLASSES,
    PH_PROP_DRONE,
    PH_PROP_TAG,
    PH_PROP_FLIPPER,
    PH_PROP_PWNAGOTCHI,
    PH_PROP_TOOLBOX,
    PH_PROP_ATTACK,
    PH_PROP_LEAK,
    /* One per kind of attack, so the card shows WHICH (see ph_prop_of). */
    PH_PROP_DEAUTH,   /* kicked off Wi-Fi: a phone, its signal refused   */
    PH_PROP_TWIN,     /* a copycat network: the real AP and one with horns */
    PH_PROP_FLOOD,    /* a heap of fake networks                         */
    PH_PROP_KARMA,    /* a fake hotspot fishing for phones               */
    PH_PROP_JAM,      /* a mast throwing noise                           */
    PH_PROP_HARVEST,  /* a padlock and its key being lifted              */
    PH_PROP_CHANGED,  /* an access point with a warning triangle         */
    PH_PROP_WHISPER,  /* a speaker and a tone nobody hears               */
    PH_PROP_TAMPER,   /* forged frames at a network: an AP and a spanner */
    PH_PROP_SPAM,     /* Bluetooth spam: a phone buried in popups        */
    /* One per check that finds no one thing - a grade, a guard, a list, a
     * load, a direction - so its page has a picture too (see k_checks).
     * None is an attack: ph_prop_of never returns these and
     * ph_attack_advice has nothing to say about them. */
    PH_PROP_CENSUS,   /* weak networks: an access point, a padlock open  */
    PH_PROP_WARD,     /* guard one network: an access point and a shield */
    PH_PROP_ROSTER,   /* devices around you: laptop, phone, speaker      */
    PH_PROP_SPECTRUM, /* how busy the air is: a row of bars              */
    PH_PROP_LOCATE,   /* find a transmitter: a handheld finder, a needle */
    /* One per tool page - the lenses that are not checks (ph_tool_prop_of). */
    PH_PROP_SYSTEM,   /* System: two cogs in mesh                        */
    PH_PROP_SURVEY,   /* Survey: a folded map and a pin                  */
    PH_PROP_RING,     /* Ring: a dial of eight places, some carried      */
    PH_PROP_AEGIS,    /* Aegis: the findings on a clipboard, summed      */
    PH_PROP_FOOTPRINT,/* Footprint: a boot print and how far it carries  */
    PH_PROP_N
} ph_prop_t;
ph_prop_t ph_prop_of(unsigned cat, const char *name);

/* WHAT TO DO ABOUT THIS KIND OF ATTACK, in the card's four lines.
 *
 * Every attack used to carry the same sentence ("Someone is attacking
 * Wi-Fi here..."), which is right for a disconnect flood and wrong for most
 * of the others: nobody needs mobile data because the Wi-Fi list is full of
 * fakes. Keyed by the picture, so the words and the picture cannot
 * disagree. NULL for a kind with no instruction of its own - the caller
 * keeps the general one. Each is asserted to fit four lines of 26. */
const char *ph_attack_advice(ph_prop_t kind);

/* MAY THIS ATTACK INTERRUPT: its card to the front, the screen woken, the
 * speaker sounded? One its watch is sure of may. Bluetooth spam may too,
 * though it is only ever graded possible (it is popups, not a break-in):
 * the owner asked for it, and the detector files it only after its own scan
 * has confirmed what was overheard. `src` is the watch that filed it. */
bool ph_attack_interrupts(int conf, const char *src);

/* A PRESS THAT ARRIVES WITH THE ALERT IS NOT FOR THE ALERT. True while the
 * card has been up for less than PH_ALERT_GUARD_US: the caller drops any
 * press it holds. */
#define PH_ALERT_GUARD_US 700000ull
bool ph_alert_swallows(uint64_t now_us, uint64_t alert_at_us);

/* Which page of a card's text is showing `elapsed_ms` after the card went
 * up. The pages used to turn on a clock running since boot, so a card could
 * open on its second page or turn after half a second. */
unsigned ph_card_page(uint32_t elapsed_ms, uint32_t page_ms, unsigned pages);

/* What the card says once an attack has stopped. */
const char *ph_attack_stopped(const char *src);

/* THE CHECKS WHOSE ALARM IS AN ATTACK, AND THE PLAIN WORDS FOR EACH. NULL
 * for a check that is not one (it finds devices, grades a place or draws a
 * picture) and for anything that is not a check. Every check in the table
 * answers one way or the other; the host suite holds it to that. */
const char *ph_attack_say(const char *watch_id);

/* WHICH CHIME A LIVE FACE EARNS: 0 none, 1 background (also none), 2 notice,
 * 3 suspect, 4 alarm - the argument of pharos_audio_alert_for_band(). From
 * the lens's own severity when its score is not a threat scale, from the
 * score only when it is. */
uint8_t ph_chime_band(const struct pharos_lens_display *d);

/* THE ATTACK'S NAME, WITH ITS VICTIM. "Deauth: Home-WiFi ch6" when the
 * watch knows the network under attack, "Deauth: unnamed net ch6" when it
 * knows only the address and channel, else the watch's own plain words
 * (`say`). Fits PSG_NAME (27 usable) for any SSID: the name is cut at 14
 * characters, which is what the card's title step holds beside "ch13". */
void ph_attack_name(const char *watch_id, const char *say, const char *ssid,
                    unsigned channel, char *out, size_t cap);

/* ---- A CHECK, IN WORDS SOMEBODY WHO DID NOT WRITE IT WOULD USE --------
 *
 * The detectors have evocative names - Watch, Mirage, Karma - and their own
 * page used to be a gauge, a number and a code word under that name. A
 * person who opens one wants three things: what is this looking for, is it
 * finding it, and what do I do. So every check has a plain title, one
 * sentence of what it looks for, and the picture of the thing it finds;
 * the page is built from these and from the verdict, and the numbers move
 * one step further in (who is doing it, what they are aiming at), then one
 * more (the detector's own figures).
 *
 * `title` is held to PH_CHECK_TITLE_MAX so it draws at the card's title
 * step without shrinking; `looks_for` to PH_CHECK_TEXT_MAX, which is four
 * card lines. Both are asserted over the whole table in test_halo.c. */
#define PH_CHECK_TITLE_MAX 22
#define PH_CHECK_TEXT_MAX  96
typedef struct {
    const char *id;        /* the lens id: "wifi.watch"                   */
    const char *title;     /* "Kicked off Wi-Fi"                          */
    const char *looks_for; /* one sentence, in the keeper's voice         */
    uint8_t prop;          /* ph_prop_t, PH_PROP_NONE to use the glyph    */
} ph_check_t;
/* NULL for a lens that is a tool rather than a check (settings, the ring
 * editor, the trainers): those keep their own name and summary. */
const ph_check_t *ph_check_of(const char *lens_id);

/* ---- FOUR QUESTIONS, NOT SIXTEEN DOTS ---------------------------------
 *
 * A person asks four things of this device: is someone attacking the Wi-Fi,
 * is something following me, is hacking gear nearby, how safe is this place.
 * Every check answers exactly one of them (wifi.locate answers none: it is a
 * tool you walk with). The front page shows one named light per question,
 * lit by the worst of the checks behind it, and the family page a light
 * opens lists those same checks - one table for both, so they cannot drift.
 *
 * Nothing is merged underneath. Each check keeps its own evidence, ceiling
 * and tests, and a finding still names the check that raised it. This is
 * only what the glass shows. */
typedef enum {
    PH_GROUP_ATTACK = 0, /* is someone attacking the Wi-Fi   */
    PH_GROUP_FOLLOW,     /* is something following me        */
    PH_GROUP_TOOLS,      /* is hacking gear nearby           */
    PH_GROUP_PLACE,      /* how safe is this place           */
    PH_GROUP_N,
} ph_group_t;
#define PH_GROUP_NONE 0xFFu
/* What is behind a question, NULL-terminated, in the order its page lists
 * them. Checks, and for THIS PLACE the report page. NULL past the last. */
const char *const *ph_group_members(ph_group_t g);
extern const char *const ph_group_attack[];
extern const char *const ph_group_follow[];
extern const char *const ph_group_tools[];
extern const char *const ph_group_place[];
/* Which question a lens is behind, or PH_GROUP_NONE. */
uint8_t ph_group_of(const char *lens_id);
/* The light's name on the ring: at most seven letters, which is what the
 * ring holds (PD_RING_NAME_MAX). The page a light opens has its own title
 * and caption, on the row of places in ui_state.inc. */
const char *ph_group_light(ph_group_t g);
/* The worse of two dot states (0 quiet, 1 noted, 2 finding, 3 alarm, 4 not
 * listened yet, which is the least). Anything else counts as 4. */
uint8_t ph_light_fold(uint8_t have, uint8_t add);
unsigned ph_check_count(void);
const ph_check_t *ph_check_at(unsigned i);

/* THE TOOLS HAVE A PICTURE TOO. A lens ph_check_of() has no row for - the
 * settings, the survey, the ring editor, the ledger, the trainer - paints
 * the same card as a check, and showed the domain's line glyph where every
 * check shows a model. This is the picture for such a page, by lens id.
 * PH_PROP_NONE for a check (its row carries its own), for a lens with no
 * model yet and for NULL: the caller falls back to the glyph, as before. */
ph_prop_t ph_tool_prop_of(const char *lens_id);

/* THE ONE LADDER OF WORDS. Level 0..3 as the ring counts it; anything else
 * is "LISTENING", which is what a check that has not had a turn yet says
 * instead of claiming a calm it has not earned. */
const char *ph_verdict_word(unsigned level);

/* The prop image on the card: its size and where it sits (relative to the
 * centre of the glass), to the right of the keeper's lamp. */
#define PH_PROP_W      84
#define PH_PROP_H      84
#define PH_CARD_PROP_X  108
#define PH_CARD_PROP_Y  (-104)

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

/* ---- which way a page change went, and how its heading settles --------
 *
 * Every page change looked the same: the light goes out, the page is drawn
 * in the dark, the light comes back. Going down into a page and coming back
 * out of it were one blink, and nothing on the glass said which had just
 * happened.
 *
 * The page cannot slide - a full frame is a tenth of a second of drawing -
 * so its HEADING does, a short way, as the light comes up: from the left
 * when you came back (the way a swipe right pushes things), from the right
 * when you went deeper or on to the next place. Two or three labels on a
 * black ground, which is a few milliseconds a frame.
 *
 * ph_travel() is which way: -1 back, +1 on, 0 nowhere. `before` and `after`
 * are how deep the pages are below the home page; `along` is the direction
 * of a move between two pages of the same depth (the row of places), or 0.
 * ph_glide_at() is the heading's offset in pixels `t_ms` after the light
 * starts to come back: PH_GLIDE_PX to begin with, on the side it comes
 * from, easing out to exactly nothing at PH_GLIDE_MS and never past it. */
#define PH_GLIDE_PX       18
#define PH_GLIDE_MS       240u
/* How long the heading waits, offset, on a page that arrives in the dark:
 * about the time the dark lasts, so the movement is seen and not spent
 * before the light is back. */
#define PH_GLIDE_DARK_MS  90u
int ph_travel(int before, int after, int along);
int16_t ph_glide_at(int dir, uint32_t t_ms);

/* ---- where the four question lights sit, and their names --------------
 *
 * The ring carries the four questions now (ph_group_t), each with its name
 * written inside it, and four named lights are not spread like sixteen bare
 * dots. Spread evenly, the end pair sat level with the verdict word and
 * ATTACK and PLACE were written through the ends of "WORTH A LOOK"
 * (photographed, 2026-12-22); pulled into a half circle, the middle pair's
 * names sat where the keeper throws its arms when it cheers (measured over
 * all 138 frames: the picture reaches 57 px either side of the middle up
 * there, the whole width of its box).
 *
 * So they sit in two pairs, one on each shoulder of the keeper, at fixed
 * bearings: nine and three o'clock, and fifty degrees either side of the
 * top. A light never moves, whatever is armed - a question is always in the
 * same place.
 *
 * A name is centred on its light's own bearing, PH_LIGHT_NAME_R out. One
 * radius for all four. It is fixed by what a name must clear - its own
 * light at the size of a listening one, the keeper's whole box, the verdict
 * word, the edge of the glass - and test_halo.c asserts every one of those
 * at the width the type scale allows a name, which is wider than it draws. */
#define PH_LIGHT_DEG_0  270
#define PH_LIGHT_DEG_1  310
#define PH_LIGHT_DEG_2  410
#define PH_LIGHT_DEG_3  450
#define PH_LIGHT_NAME_R 126
void ph_light_name_at(unsigned i, unsigned n, int16_t *dx, int16_t *dy);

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

/* HOW WIDE ONE SPAN OF THE BEAM IS, PART-WAY THROUGH A SWEEP.
 *
 * The dimming above was written for an opacity, and on this panel an opacity
 * is the expensive way to say it: changing a style on an arc 392 px across
 * repaints all 392 px of it, forty times in a sweep, and the radio shares
 * that processor. Moving an arc's two ends repaints only the slivers they
 * moved through. So the beam narrows instead - to a third of its width at
 * the middle of the crossing, back to full as it arrives - which the eye
 * reads the same way: a thin streak in transit is not lighting the watches
 * it passes, and a beam opening on arrival is one settling on its target.
 * Never under three degrees, or the brightest span vanishes mid-sweep. */
uint8_t ph_beam_width(uint8_t full_deg, unsigned from, unsigned to,
                      uint32_t t_ms);

/* ---- THE HOME RIM: FOUR ARCS, AND A TICK FOR EVERY ARMED CHECK ---------
 *
 * Four lights on a bare rim said four things and left the rest of the glass
 * empty. The rim is the gauge's own track now, cut into one arc per
 * question, and every armed check has a tick on its question's arc:
 *
 *   - a tick takes its OWN check's reading. One check that noted something
 *     is one amber tick among green ones, not a whole amber light;
 *   - the tick of the check that has the radio now is the long one, and the
 *     beam points at it (ph_beam_between);
 *   - a check that had its turn and could not hear is PH_TICK_DEAF, drawn
 *     as a stub. It is never the colour of "looked and found nothing";
 *   - pressing an arc opens its question (ph_arc_hit).
 *
 * Nothing is merged and nothing new is heard: this is only what is drawn.
 *
 * WHERE: an arc IS the gauge's track as a lens page draws it (PH_RING_R,
 * PH_RING_W), and a tick is a lit bar across it. Every fitted line on the
 * glass is already kept off that track (ph_box_clears_gauge), so neither
 * can be written through. The arcs keep three degrees off the notch, which
 * is the clock's.
 *
 * HOW HEAVY: the first drawing had a 4 px line and 5 px ticks, and rendered
 * at the panel's size they were hairs - fifteen of them said less than the
 * four dots they replaced. The arc is the track's full width and a tick is
 * seven across, ten with the radio.
 *
 * Bearings are degrees clockwise from 12 o'clock and RUN ON past 360, from
 * PH_ARC_LO_DEG over the top to PH_ARC_HI_DEG, so that going from any tick
 * to any other never crosses the bottom of the glass. */
#define PH_ARC_LO_DEG    228
#define PH_ARC_HI_DEG    492
/* Eight, so each arc is a whole sixty degrees: the panel draws an arc's
 * ends on whole degrees, and a half would make the left unlike the right. */
#define PH_ARC_GAP_DEG   8
#define PH_ARC_W         PH_RING_W
#define PH_TICK_R0       (PH_RING_R - PH_RING_W / 2)
#define PH_TICK_R1       (PH_RING_R + PH_RING_W / 2)
/* The tick with the radio reaches this far out and no further: the charge
 * arc runs over the top of the glass from radius 220 (pharos_hud.c holds
 * the two apart at build time). */
#define PH_TICK_LIVE_R1  218
#define PH_TICK_W        7
#define PH_TICK_LIVE_W   10
/* Every check the ring can hold has a tick: none is left off the rim. */
#define PH_TICK_MAX      20
/* A press this far in from the ticks still means the arc; a fingertip is
 * wider than a tick is long. Further in is the page's own. */
#define PH_ARC_HIT_R0    (PH_TICK_R0 - 16)

typedef enum {
    PH_TICK_QUIET = 0, /* looked, found nothing              */
    PH_TICK_NOTED,     /* something worth knowing            */
    PH_TICK_FINDING,   /* one real finding                   */
    PH_TICK_ALARM,     /* act on this                        */
    PH_TICK_WAITING,   /* armed, has not had its turn yet    */
    PH_TICK_DEAF,      /* had its turn and could not hear    */
    PH_TICK_N,
} ph_tick_t;

/* The piece of rim question g owns. lo < hi, both in PH_ARC_LO..HI_DEG.
 * A question that is not one of the four gets lo == hi == 0. */
void ph_arc_span(ph_group_t g, float *lo, float *hi);
/* The bearing of tick k of n on question g's arc: n even cells, a tick in
 * the middle of each. n == 0 or k >= n is answered as the nearest real tick
 * (the arc's middle, the last tick) rather than a bearing off the arc. */
float ph_tick_deg(ph_group_t g, unsigned k, unsigned n);
/* What one check's tick says. `reported` is whether it has given a reading
 * at all, `deaf` whether that reading was "I cannot hear", `level` the
 * page's own 0..3 (quiet, noted, finding, alarm). A level that is none of
 * those is no reading: it is never drawn as quiet. */
uint8_t ph_tick_of(bool reported, bool deaf, uint8_t level);
/* What a tick adds to its question's light (ph_light_fold): its level, or 4
 * for one with no opinion - waiting and deaf alike. */
uint8_t ph_tick_light(uint8_t tick);
/* The ink of one tick: from radius r0 out to r1, w wide, round ends
 * included. `grown` is how far the check holding the radio has grown into
 * its long shape, 0 (at rest) to 255. A deaf check is a stub. */
void ph_tick_bar(uint8_t tick, uint8_t grown, int16_t *r0, int16_t *r1,
                 uint8_t *w);
/* Which question a press at (dx, dy) from the middle of the glass is on,
 * or -1. On the arc or outside it, to the edge of the glass; half a gap
 * past an arc's end still counts, the notch never does. */
int ph_arc_hit(int16_t dx, int16_t dy);
/* The beam on its way from one bearing to another, eased, t_ms into the
 * sweep. ph_beam_deg() is this between two dots. */
float ph_beam_between(float from_deg, float to_deg, uint32_t t_ms);

/* THE PING: a ring that leaves the listening watch's dot and fades.
 *
 * Between hand-overs nothing on the rim moved, and five seconds of a still
 * picture reads as a device that has stopped. The ping is the smallest thing
 * that says "this one is listening, now": an outline that grows PH_PING_REACH
 * pixels out of the dot over PH_PING_MS and is gone by the time it gets
 * there, then rests. It repaints a patch about fifty pixels square, a few
 * dozen times every two seconds. */
#define PH_PING_MS      1100u
#define PH_PING_REST_MS  900u
#define PH_PING_REACH     11
#define PH_PING_OPA      150
/* How far out the ring is, in pixels, and how strong, at t_ms into a ping.
 * Opacity comes in steps of eight so the patch is not repainted for a
 * difference nobody can see. Both are zero from PH_PING_MS on. */
uint8_t ph_ping_pad(uint32_t t_ms);
uint8_t ph_ping_opa(uint32_t t_ms);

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

/* ---- the keeper ------------------------------------------------------
 *
 * A small lighthouse that lives at the top of THE ROOM and wears the room's
 * verdict on its face. It is built in Blender from tools/avatar/ and linked
 * in as flash images (pharos_keeper_img.c, generated).
 *
 * IT MAY NEVER SAY SOMETHING THE HEADLINE DOES NOT. A friendly face is a
 * persuasive one: a smiling keeper over ACT ON THIS would undo the word under
 * it. So the mood is not chosen anywhere near the drawing code, and it is not
 * chosen from what was SEEN either - the first draft keyed it off the
 * sightings book, and the tower can raise the verdict with the book empty,
 * which would have put a smile beside WORTH A LOOK. It is derived from the
 * verdict itself, the 0..3 that colours the headline, the aura and the beam.
 *
 * The rule test_halo.c holds it to: the keeper is never CALMER than the
 * verdict, and it is more worried than the verdict in exactly one case - a
 * transmit fence the device cannot vouch for, which the sub-line names.
 *
 * The lamp on its head is lit in the state colour (PS_GOOD..PS_BAD), never in
 * the house gold: gold is what the keeper is made of, not what it is saying.
 */
typedef enum {
    PH_MOOD_CALM = 0,  /* all quiet: eyes open, a small smile, green lamp     */
    PH_MOOD_BLINK,     /* calm, between two frames of calm                    */
    PH_MOOD_HAPPY,     /* the hello, for the first seconds of a quiet room    */
    PH_MOOD_CURIOUS,   /* verdict 1, WORTH A LOOK                             */
    PH_MOOD_WARY,      /* verdict 2, or a fence the device cannot vouch for   */
    PH_MOOD_ALARM,     /* verdict 3, ACT ON THIS                              */
    PH_MOOD_SLEEPY,    /* NOT WATCHING: lamp out, eyes shut                   */
    /* Animation frames, never returned by ph_mood_of(): ph_mood_frame()
     * cuts to them for a beat so the keeper looks alive. */
    PH_MOOD_LOOK_L,    /* calm, glancing left                                 */
    PH_MOOD_LOOK_R,    /* calm, glancing right                                */
    PH_MOOD_ALARM_FLASH, /* alarm, the lamp flaring                           */
    /* Idle scenes, calm only: the keeper doing small things on its own. */
    PH_MOOD_LISTEN_A,  /* headphones on, eyes shut, listening to the air      */
    PH_MOOD_LISTEN_B,  /* headphones on, eyes open                            */
    PH_MOOD_BEAM_L,    /* the lamp throwing its beam left                     */
    PH_MOOD_BEAM_R,    /* ...and right                                        */
    PH_MOOD_SPARKLE,   /* the hello, with sparkles                            */
    PH_MOOD_TEA_A,     /* calm scene: a sip of tea                            */
    PH_MOOD_TEA_B,
    PH_MOOD_READ_A,    /* calm scene: reading                                 */
    PH_MOOD_READ_B,
    PH_MOOD_RADAR_A,   /* calm scene: a radar pulse from the base             */
    PH_MOOD_RADAR_B,
    PH_MOOD_CHEER_A,   /* RELIEF: the room just went quiet after a real
                        * finding. A base mood of its own, level 0, set by
                        * the caller for a few seconds after the all-clear.  */
    PH_MOOD_CHEER_B,
    PH_MOOD_SLEEPY_Z1, /* asleep, with a z                                    */
    PH_MOOD_SLEEPY_Z2, /* ...and a Z                                          */
    PH_MOOD_WARY_B,    /* wary, eyes darting                                  */
    PH_MOOD_CURIOUS_B, /* curious, with a question mark                       */
    PH_MOOD_LOOK_UP,   /* calm, glancing up: the beam is overhead             */
    /* IN-BETWEENS. The frames above move by cutting between two poses.
     * These are what lies between: an arm on its way up, a cup half raised,
     * the beam at each bearing as it comes round. Each belongs to one of the
     * moods above and carries its level (ph_mood_level), so a run of them
     * can never change what the face is saying. */
    PH_MOOD_HELLO_1,   /* the hello: the arm leaves the side                  */
    PH_MOOD_HELLO_2,   /* ...and is nearly up, the smile arriving             */
    PH_MOOD_WAVE_A,    /* waving: the hand at the top of its swing            */
    PH_MOOD_WAVE_C,    /* ...and at the bottom                                */
    PH_MOOD_SPARKLE_B, /* the other set of sparkles, so they twinkle          */
    PH_MOOD_BLINK_HALF,/* calm, the lids half way: the blink opening          */
    PH_MOOD_TEA_LO,    /* tea: the cup held low                               */
    PH_MOOD_TEA_MID,   /* ...on its way up, or down                           */
    PH_MOOD_TEA_AHH,   /* ...and the moment after the sip                     */
    PH_MOOD_BEAM_FL,   /* the beam coming round the front, from the left      */
    PH_MOOD_BEAM_F,    /* ...straight out                                     */
    PH_MOOD_BEAM_FR,   /* ...and on to the right                              */
    PH_MOOD_RADAR_0,   /* the radar ring just leaving the foot                */
    PH_MOOD_RADAR_C,   /* ...and at its widest, fading                        */
    PH_MOOD_READ_L,    /* reading: eyes at the start of the line              */
    PH_MOOD_READ_R,    /* ...and at the end of it                             */
    PH_MOOD_READ_TURN, /* a page going over                                   */
    PH_MOOD_LISTEN_L,  /* nodding to the headphones, one way                  */
    PH_MOOD_LISTEN_R,  /* ...and the other                                    */
    PH_MOOD_CHEER_DN,  /* the crouch before the arms go up                    */
    PH_MOOD_ALARM_IN,  /* the flinch an alarm starts with                     */
    PH_MOOD_ALARM_MID, /* the lamp half way to its flare                      */
    PH_MOOD_WARY_C,    /* wary, eyes the other way, hands not still           */
    PH_MOOD_SLEEPY_Z3, /* asleep, the z's drifting off                        */
    PH_MOOD_YAWN,      /* falling asleep                                      */
    /* MORE OF THE QUIET ROOM. Five more scenes, each a run of frames with
     * the motion in it, and the bearings between the beam's five. Calm, every
     * one: see ph_mood_level(). */
    PH_MOOD_SHIP_1,    /* a ship goes by: coming out from behind the foot     */
    PH_MOOD_SHIP_2,
    PH_MOOD_SHIP_3,
    PH_MOOD_SHIP_4,    /* ...dead ahead                                       */
    PH_MOOD_SHIP_5,
    PH_MOOD_SHIP_6,
    PH_MOOD_SHIP_7,
    PH_MOOD_SHIP_8,    /* ...and away behind the other side                   */
    PH_MOOD_MOTH_1,    /* a moth going round the lamp, six places round it    */
    PH_MOOD_MOTH_2,
    PH_MOOD_MOTH_3,
    PH_MOOD_MOTH_4,
    PH_MOOD_MOTH_5,
    PH_MOOD_MOTH_6,
    PH_MOOD_BUB_1,     /* blowing a bubble                                    */
    PH_MOOD_BUB_2,     /* ...it rises                                         */
    PH_MOOD_BUB_3,
    PH_MOOD_BUB_4,
    PH_MOOD_BUB_5,
    PH_MOOD_BUB_6,     /* ...and the first one goes pop                       */
    PH_MOOD_SNEEZE_1,  /* a sneeze coming                                     */
    PH_MOOD_SNEEZE_2,  /* ...the sneeze, and the lamp jumps                   */
    PH_MOOD_SNEEZE_3,  /* ...and the moment after                             */
    PH_MOOD_BEAM_L2,   /* the beam between left and front-left                */
    PH_MOOD_BEAM_FL2,  /* ...between front-left and straight out              */
    PH_MOOD_BEAM_FR2,  /* ...between straight out and front-right             */
    PH_MOOD_BEAM_R2,   /* ...between front-right and right                    */
    PH_MOOD_FLAG_A,    /* signal flags: both out                              */
    PH_MOOD_FLAG_B,    /* ...one up, one down                                 */
    PH_MOOD_FLAG_C,    /* ...the other way                                    */
    PH_MOOD_FLAG_D,    /* ...both up                                          */
    /* LIFE IN EVERY MOOD, not only the quiet one. Each carries the level of
     * the mood it is a frame of, like every other in-between. */
    PH_MOOD_CUR_L,    /* curious, looking left */
    PH_MOOD_CUR_R,    /* ...and right */
    PH_MOOD_CUR_BLINK, /* ...a blink */
    PH_MOOD_CUR_Q1,   /* the question mark popping up */
    PH_MOOD_CUR_Q3,   /* ...and at the top of its bob */
    PH_MOOD_SEARCH_1, /* a magnifying glass, held low */
    PH_MOOD_SEARCH_2, /* ...on its way up */
    PH_MOOD_SEARCH_3, /* ...at the eye, which is huge */
    PH_MOOD_SEARCH_4, /* ...and searching the other way */
    PH_MOOD_WARY_UP,  /* wary, a look overhead */
    PH_MOOD_WARY_SH1, /* ...a shiver */
    PH_MOOD_WARY_SH2, /* ...the other way */
    PH_MOOD_WARY_BLINK, /* ...a hard blink */
    PH_MOOD_ALARM_L,  /* alarm, waving one arm over the other */
    PH_MOOD_ALARM_R,  /* ...and back */
    PH_MOOD_ALARM_EX, /* alarm, with an exclamation mark */
    PH_MOOD_ALARM_EX2, /* ...a bigger one */
    PH_MOOD_SLEEPY_OUT, /* asleep, breathing out */
    PH_MOOD_SLEEPY_NOD, /* ...the head going */
    PH_MOOD_SNORE_1,  /* ...a bubble at the nose */
    PH_MOOD_SNORE_2,  /* ...growing */
    PH_MOOD_SNORE_3,  /* ...grown */
    PH_MOOD_CHEER_L,  /* the cheer, swaying */
    PH_MOOD_CHEER_R,  /* ...and back */
    PH_MOOD_DANCE_1,  /* calm scene: dancing */
    PH_MOOD_DANCE_2,  /* ...down */
    PH_MOOD_DANCE_3,  /* ...the other way */
    PH_MOOD_DANCE_4,  /* ...and down again */
    PH_MOOD_JUGGLE_1, /* calm scene: juggling three balls */
    PH_MOOD_JUGGLE_2,
    PH_MOOD_JUGGLE_3,
    PH_MOOD_JUGGLE_4,
    PH_MOOD_STAR_1,   /* calm scene: a shooting star */
    PH_MOOD_STAR_2,   /* ...over the lamp */
    PH_MOOD_STAR_3,
    PH_MOOD_STAR_4,   /* ...and away */
    /* Halfway places, for the things that travel. */
    PH_MOOD_JUGGLE_1B,
    PH_MOOD_JUGGLE_2B,
    PH_MOOD_JUGGLE_3B,
    PH_MOOD_JUGGLE_4B,
    PH_MOOD_STAR_1B,
    PH_MOOD_STAR_2B,
    PH_MOOD_STAR_3B,
    PH_MOOD_SEARCH_2B,
    PH_MOOD_SNORE_1B,
    PH_MOOD_SNORE_2B,
    PH_MOOD_JUGGLE_1A,
    PH_MOOD_JUGGLE_1C,
    PH_MOOD_JUGGLE_2A,
    PH_MOOD_JUGGLE_2C,
    PH_MOOD_JUGGLE_3A,
    PH_MOOD_JUGGLE_3C,
    PH_MOOD_JUGGLE_4A,
    PH_MOOD_JUGGLE_4C,
    PH_MOOD_N,
} ph_mood_t;

/* How long the keeper celebrates after the room goes quiet again. */
#define PH_MOOD_RELIEF_MS 5000u

/* How long the hello lasts after boot, while the room is quiet. */
#define PH_MOOD_HELLO_MS 6000u

/* The verdict a mood carries, on the 0..3 scale the dots and the aura use,
 * so the two can be compared. SLEEPY returns 2: NOT WATCHING is amber. */
uint8_t ph_mood_level(ph_mood_t m);

/* The keeper's mood. `verdict` is the home face's worst_state (0..3) after
 * every override the headline applies; `up_ms` is time since boot, for the
 * hello. Precedence is the headline's: a device that is not listening beats
 * everything, an alarm beats a doubt about the fence, the fence beats the
 * rest. */
ph_mood_t ph_mood_of(bool watching, bool fence_ok, uint8_t verdict,
                     uint32_t up_ms);

/* The frame to draw at time t. A calm keeper blinks about every four
 * seconds (now and then twice) and every so often glances left and right,
 * as if checking the room - which is its job. An alarmed keeper's lamp
 * flares twice a second. Every other mood is returned unchanged: a keeper
 * that blinks through an alarm looks bored by it.
 *
 * Every frame returned carries the same ph_mood_level() as the mood it came
 * from, so animation can never change what the face is saying. */
ph_mood_t ph_mood_frame(ph_mood_t m, uint32_t t_ms);

/* THE SAME, FOR A FACE THAT KNOWS WHEN ITS MOOD BEGAN.
 *
 * Some motion happens once, at the start: the arm comes up before it waves,
 * an alarm begins with a flinch, the keeper yawns before it sleeps. A clock
 * alone cannot say where the start was, so the page that owns the face
 * passes how long this mood has been showing, and gets the way in for the
 * first few hundred milliseconds and ph_mood_frame() after that. A caller
 * that does not know passes UINT32_MAX and gets ph_mood_frame().
 *
 * The same rule holds: every frame returned carries the level of `m`. */
#define PH_MOOD_ENTRY_MS 320u /* no way in is longer than this */
ph_mood_t ph_mood_play(ph_mood_t m, uint32_t t_ms, uint32_t since_ms);

/* THE SPLASH, AS A RUN OF FRAMES. Asleep with the lamp out; the lamp
 * catches and the eyes come half open; awake; the arm comes up; and it
 * waves, with sparkles, for as long as the splash is held. to_lvgl.py
 * writes the big pictures in this order, by these names. */
typedef enum {
    PH_SPLASH_WAKE = 0,
    PH_SPLASH_WAKE_1,
    PH_SPLASH_WAKE_2,
    PH_SPLASH_HELLO_1,
    PH_SPLASH_HELLO_2,
    PH_SPLASH_WAVE_A,
    PH_SPLASH_HAPPY,
    PH_SPLASH_WAVE_C,
    PH_SPLASH_SPARKLE_B,
    PH_SPLASH_SPARKLE,
    PH_SPLASH_N,
} ph_splash_t;
/* The frame t_ms into the splash. Never goes back to sleep: after the way
 * in it is waving for good. */
ph_splash_t ph_splash_frame(uint32_t t_ms);

/* A HOP. Some frames are the top of a jump, and a jump drawn in one place
 * is a costume change. When the keeper's frame goes from `prev` to `now`,
 * this says how many pixels it leaves the ground by (0: it does not). It
 * is moved, never scaled: moving repaints one small rectangle.
 *
 * Only the frames that are a leap in the drawing: the cheer after its
 * crouch and the hello after its wind-up. Never an alarm (the shiver is
 * the alarm's movement, and a hop would read as glee), and never for a
 * frame that is simply shown again. */
#define PH_HOP_UP_MS   110u
#define PH_HOP_DOWN_MS 190u
int ph_mood_hop(ph_mood_t prev, ph_mood_t now);

/* A SPRITE, TURNED AND STRETCHED ABOUT ITS FOOT. `src` and `dst` are w*h
 * RGB565 (little-endian) followed by w*h of alpha, and must not overlap.
 * lean is tenths of a degree clockwise, wide and tall are thousandths. What
 * falls outside the box is lost, what comes in from outside is clear.
 *
 * Done here, once a step, because the display draws in strips: a rotation
 * left to LVGL is worked out again for every strip and layer it touches, and
 * took the home page from 46 frames a second to 28. */
void ph_sprite_pose(uint8_t *dst, const uint8_t *src, int w, int h,
                    int foot_x, int foot_y, int lean, int wide, int tall);
/* When the keeper is first awake and the arm starts up (the name is timed
 * to this), and when the wave begins. */
#define PH_SPLASH_AWAKE_MS 450u
#define PH_SPLASH_WAVE_MS  900u

/* THE GLANCE AT A HAND-OVER.
 *
 * When the radio passes to another watch the beam swings to it, and for
 * PH_GLANCE_MS the keeper looks the way the beam went. Only a keeper that is
 * simply calm does this: `frame` comes back unchanged unless it is
 * PH_MOOD_CALM, so a blink, a scene, a hello and every mood that carries a
 * verdict are left exactly as they were, and the glance - being one of the
 * calm frames - can never change what the face is saying. A watch nearly
 * straight overhead (inside PH_GLANCE_DEAD_DEG of 12 o'clock) is looked UP
 * at: the beam passes over the keeper's own head there, and left or right
 * would be the wrong answer.
 *
 * bearing_deg is the watch's bearing, clockwise from 12, any multiple of a
 * turn; since_ms is how long ago the hand-over began. */
#define PH_GLANCE_MS       900u
#define PH_GLANCE_DEAD_DEG 20
ph_mood_t ph_mood_glance(ph_mood_t frame, int bearing_deg, uint32_t since_ms);

/* HOW LONG THE SPLASH IS HELD, and what it calls the firmware.
 *
 * The intro (ring, keeper waking, name, version, fence) runs for about a
 * second and a half; the rest is time to read it.
 *
 * ph_version_short() turns what the build system knows - "v4.4.0", or
 * "v4.4.0-20-g7274cdf-dirty" for a build twenty commits past its tag - into
 * what fits under the name: "v4.4.0", "v4.4.0+20". A build that is past its
 * tag says so; a bare "+" means changed but not counted (a dirty tree on the
 * tag itself). The splash used to carry a version typed into the source, and
 * it was eleven releases stale. */
#define PH_SPLASH_HOLD_MS 1900u
/* ...and how long it takes to dim away before the first page is drawn. */
#define PH_SPLASH_FADE_MS 240u
void ph_version_short(const char *full, char *out, size_t cap);

/* "calm", "alarm"... for the console and the screen sweep. */
const char *ph_mood_name(ph_mood_t m);

/* The sprite, and where it sits on THE ROOM: centred horizontally, its
 * centre PH_KEEPER_Y above the middle of the glass. These numbers are read
 * by tools/avatar/to_lvgl.py, so the sprite cannot drift from the layout.
 *
 * Fixed by geometry, not taste. The top has to clear the watch dot at twelve
 * o'clock (PD_RING_DOT_R, an active dot 22 px wide) and the beam band inside
 * it; the bottom has to clear the verdict word at PH_HOME_WORD_Y. Asserted
 * in test_halo.c, corners and all. */
#define PH_KEEPER_W    116
#define PH_KEEPER_H    152
#define PH_KEEPER_Y    (-62)

/* How far the keeper floats, up and down, over one breath. Whole pixels on
 * purpose: LVGL only repaints when the position actually changes.
 *
 * "Small repaints" is what this said, at 3 px over 2.8 s, and measured on
 * the board (2026-12-03, one effect at a time) it was the dearest thing on
 * the home page by a long way: the keeper is the largest object there, each
 * repaint of it ran past fifty milliseconds, and with the float alone on,
 * 12% of all frames were that slow against 3% with it off. Eased motion
 * bunches the steps in the middle of the swing, so they came faster than
 * they could be drawn. 2 px over 3.6 s is under half the repaints and
 * spreads them out; on the glass it still breathes. */
/* A frame that leans or crouches differently from the last one is turned
 * and stretched to where that one stood, and let go: the lean glides, and
 * costs no pictures. A lean in the art is a turn about the foot, so a turn
 * about the foot undoes it exactly. */
#define PH_KEEPER_LEAN_MS 220u
#define PH_KEEPER_LEAN_FAST_MS 130u /* in an alarm */
/* How often the keeper looks at its own clock. The page's repaint is every
 * 105 to 130 ms and never even, and a run of 100 ms frames sampled by it
 * dropped some and held others: that was the choppiness. */
#define PH_KEEPER_TICK_MS 20u
#define PH_KEEPER_FLOAT   2
#define PH_KEEPER_BREATH_MS 3600u

/* The boot splash: the hello, big. */
#define PH_KEEPER_BIG_W 168
#define PH_KEEPER_BIG_H 220
#define PH_SPLASH_KEEPER_Y (-66)
/* Under the keeper: the name, whether the device could show it is
 * receive-only, and what build this is. The long line has the wider row and
 * the short one the narrow row near the bottom of the ring; they were the
 * other way round, and the fence line ran into the ring at both ends. The
 * host suite holds each line inside the ring with room to spare, for both
 * things the fence line can say. */
#define PH_SPLASH_NAME_Y   78
#define PH_SPLASH_FENCE_Y  118
#define PH_SPLASH_VER_Y    148
#define PH_SPLASH_RING_GAP 12
#define PH_SPLASH_FENCE_OK  "RECEIVE-ONLY FENCE CLEAN"
#define PH_SPLASH_FENCE_BAD "FENCE NOT PROVEN"

/* THE ROOM, laid out round the keeper: the verdict word under it, then two
 * lines the keeper "says" - what is happening, and what to do about it - then
 * one quiet line of counts. Named so the clearance test reads the same
 * numbers the HUD draws. */
#define PH_HOME_WORD_Y   42
#define PH_HOME_SAY1_Y   82
#define PH_HOME_SAY2_Y  106
#define PH_HOME_COUNT_Y 140
/* The widest a said line may be. Below the side dots the glass is wide, but
 * the beam sweeps the rim there; see test_the_keeper_fits_the_room. */
#define PH_HOME_SAY_W   250
/* THE LINES THAT SAY "TAP ME" ARE A PLACE TO TAP. The centre zone stops at
 * +95 and the bottom strip starts at +134; the two lines under the verdict
 * sit at +82 and +106, so "tap me to clear it" was drawn across a band where
 * a tap did nothing in the middle and changed page at either end. This zone
 * covers both lines and is the same press as the centre. */
#define PH_HOME_SAY_ZONE_Y 100
#define PH_HOME_SAY_ZONE_H  60
#define PH_HOME_SAY_ZONE_W (PH_HOME_SAY_W + 10)

/* THE DRAWER CARD: a 5/8-size picture high, then name, two lines of what
 * it does, its family and place in the list, and START at dy 130. */
#define PH_DRAWER_PIC_Y  (-118)
#define PH_DRAWER_NAME_Y  (-36)
#define PH_DRAWER_L1_Y      2
#define PH_DRAWER_L2_Y     24
#define PH_DRAWER_POS_Y    62

/* THE LIVE FACE's lower half: what the face is for, small, under the
 * reading; then up to three rows of what it found and what to do. */
#define PH_LIVE_PURPOSE_Y  100
#define PH_LIVE_SAY_Y      122
#define PH_LIVE_SAY_STEP    22
/* The keeper on a sensor face: half scale (58 x 76), where the number was.
 * At 0.4 it read as an afterthought squeezed between the word and the text. */
#define PH_LIVE_KEEPER_Y    53
/* The action button, in the third advice row's place. */
#define PH_LIVE_ACT_Y      172
#define PH_LIVE_KEEPER_SCALE 128

/* The guide's narrator, between the title and the two lines. */
#define PH_GUIDE_KEEPER_Y  (-20)

/* WHAT I FOUND: a gold title and a summary above the four row cards (which
 * sit on the detail page's row zones, centred at -91, -25, 41, 107), a page
 * line and a hint under them. Empty: the keeper reading, and a promise. */
#define PH_STORY_TITLE_Y (-170)
#define PH_STORY_SUM_Y   (-141)
#define PH_STORY_FOOT_Y    152
#define PH_STORY_HINT_Y    176
#define PH_STORY_KEEPER_Y  (-62)
#define PH_STORY_E1_Y       42
#define PH_STORY_E2_Y       78

/* A SHORT LIST OF FINDS SAYS MORE ABOUT EACH.
 *
 * One find on a page of four rows was one row and an empty glass, with what
 * is known about it (who, at what, from which address, since when) two taps
 * away. So the rows a short list does not need carry those facts: with one
 * find it has all four rows, with two each has a pair, and from three up a
 * find is one row, as a list should be.
 *
 * `finds` is how many there are in all and `rows` how many a page holds.
 * Never 0, never more than `rows`. */
unsigned ph_story_rows_per_find(unsigned finds, unsigned rows);

/* WHICH FACT GOES UNDER A FIND FIRST. Lower is sooner; negative is a fact
 * that has no place there, because the row above it already says it.
 *
 * Who is doing it and what it is aimed at come first: they are what a person
 * asks. Then the address, then when, then which check heard it, then how
 * sure. `label` is a fact's label as WHO AND WHAT draws it; `real_addr` is
 * false when the address row would only say there is none to give, which is
 * worth a row only after everything that is a fact. An unknown label comes
 * last and is still shown: a new fact must not vanish by not being listed. */
int ph_story_fact_rank(const char *label, bool real_addr);

/* ---- THE LIST PAGE'S CARDS --------------------------------------------
 *
 * WHAT I FOUND, WHO AND WHAT, a place's watches and a detector's own rows
 * are one page: a title, a line under it, and up to PH_ROWS cards that
 * follow the glass. Where a card sits and how wide it is used to be worked
 * out inside the HUD, where no test could reach it. It is here so that what
 * a lens may put in a row can be checked against the card it is drawn on.
 *
 * A list that is all on one page is laid out for the rows it has (`n` of 1
 * to PH_ROWS); a paged list keeps PH_ROWS slots. The cards follow the chord
 * and what is IN them does not: every row's text sits in the columns of the
 * narrowest card, so the lines start in one place. */
#define PH_LIST_R        18  /* a card's corner radius                    */
#define PH_LIST_AIR       6  /* between a card and the safe edge          */
#define PH_LIST_W_MAX   420  /* the middle cards stop short of the edge   */
#define PH_LIST_PAD      22  /* from a card's edge to its text            */
#define PH_LIST_ASIDE_W  74  /* the short reading at the right: "2m ago"  */
#define PH_LIST_CHEV_W   16  /* the mark that says a row opens something  */

/* The centre of card `i` of `n`, from the centre of the glass. */
int16_t ph_list_dy(unsigned i, unsigned n);
/* Its width: the chord at its far corners, the same for a card and the one
 * mirrored about the middle of the stack, and never past PH_LIST_W_MAX. */
int16_t ph_list_w(unsigned i, unsigned n);
/* The width the two lines of a row may use, in the narrowest card of a list
 * of `n`. A row with a reading at its right edge or a chevron (`aside`)
 * stops short of them; a row with neither runs to the card's edge. */
int16_t ph_list_text_w(unsigned n, bool aside);

/* A DETECTOR'S ROW, AS THE LIST PAGE DRAWS IT.
 *
 * A lens fills a row with a left, a right and sometimes a reading between
 * them. They used to be drawn as a table - label, column, value - on a page
 * of its own that looked like nothing else on the device. They are drawn on
 * the list page's cards now, and a row is one of three things:
 *
 *   a label and its value    the label at the left, the value set large at
 *                            the right edge, where a column of them lines up
 *   a thing (row->thing)     its name, under what was concluded about it
 *   a sentence (no right)    the only line
 *
 * A value used to sit under its label, both at the left, and two thirds of
 * every card was empty: the row was read for a figure that was the smallest
 * thing on it. The reading between a thing's two halves goes to its right
 * edge; a pair's right edge is the value's, so its reading follows the label
 * ("Ch 6, peak" and "3 ap"). A row that a press acts on - a control, or any
 * row of a lens that can open one - is a door and gets the chevron. The
 * colour is the row's stated tone; a control with nothing to warn about
 * wears the accent, as every other "you can act on this" does, and so does
 * the device talking about its own limits. */
/* A LIST THAT ANSWERS SHORT FOR A MOMENT HAS NOT SHRUNK.
 *
 * A lens fills its rows under a lock it will not wait for: the screen must
 * never stall the task that is listening. So now and then it answers "no
 * more rows" early - at row 9 of 26, or at row 0. Believed at once, that is
 * a page of devices blinking to "Nothing yet" and coming back on its first
 * page, and an opened row closing by itself (Roster did both, 2026-12-06).
 *
 * A count that falls is held for PH_LIST_HOLD paints before it is believed;
 * one that holds or rises is believed at once. A list nothing has been drawn
 * of yet is believed empty after PH_LIST_HOLD_EMPTY paints: a tap must not
 * wait half a second to be told there is nothing there. */
#define PH_LIST_HOLD        10 /* paints: half a second at twenty a second */
#define PH_LIST_HOLD_EMPTY   2

typedef struct {
    unsigned shown;  /* the rows the page was last drawn with          */
    uint8_t misses;  /* paints in a row that answered with fewer       */
    bool drawn;      /* something of this list is on the glass         */
} ph_list_hold_t;

void ph_list_hold_reset(ph_list_hold_t *h);
/* True when `got` rows are to be drawn, false to leave the glass as it is.
 * `whole` is false when a row that was counted could not then be read: the
 * lens went busy part-way down the page, and that is never believed at
 * once, whatever the count. */
bool ph_list_hold_take(ph_list_hold_t *h, unsigned got, bool whole);

typedef enum {
    PH_ROW_INK_QUIET = 0, /* a reading with nothing to act on         */
    PH_ROW_INK_GOOD,
    PH_ROW_INK_WARN,
    PH_ROW_INK_BAD,
    PH_ROW_INK_OURS,      /* a control, or the device on itself       */
} ph_row_ink_t;

typedef enum {
    PH_ROW_LINE = 0, /* a sentence: the only line                       */
    PH_ROW_PAIR,     /* a label, and its value at the right edge        */
    PH_ROW_THING,    /* a network or device, under what was concluded   */
} ph_row_shape_t;

typedef struct {
    ph_row_shape_t shape;
    const char *kicker; /* a thing's conclusion, small, in its colour; else "" */
    const char *name;   /* a thing's name, a sentence, or a pair's label       */
    const char *value;  /* a pair's value; "" for the other two                */
    const char *aside;  /* a short reading: at the right edge of a thing or a
                         * sentence, after the label of a pair; "" for none    */
    ph_row_ink_t ink;
    bool door;          /* a press does something: draw the chevron            */
    bool stays;         /* a press leaves the page where it is: see below      */
} ph_row_face_t;

/* `opens` is true when a press on this row opens a page about it; `edits`
 * when the lens changes its controls in place (System, Ring). The strings in
 * `out` point into `row`, which must outlive them.
 *
 * `stays` is for the finger. A row that opens a page may light when it is
 * touched: the page that follows is drawn in the dark, so the lit row is the
 * only thing redrawn while the light is on. A row that stays where it is -
 * a reading, or a control that changes under the finger - would be drawn
 * lit, unlit and then changed inside a tenth of a second, which this panel
 * shows as lines across the card (the quick settings tiles did, 2026-12-04);
 * and a reading that lights and then does nothing says the glass is broken. */
void ph_row_face(const struct pharos_lens_row *row, bool opens, bool edits,
                 ph_row_face_t *out);

/* A CAPTION, AS A CARD SETS IT.
 *
 * A lens writes its labels the way the column of a table wanted them: lower
 * case, with two spaces where a gap was meant ("model  (it says)"). On a
 * card the label is the first thing read on its row, so its first letter is
 * raised - the first only, and only a plain a to z: "sub-GHz", "dBm" and
 * "802.11w" are spelt the way they are - and a run of spaces is one space.
 * Never for a name heard from the air, which is drawn as it was heard.
 * Returns the bytes written, not counting the terminator. */
size_t ph_caption(const char *src, char *out, size_t cap);

/* What a row says at its left edge: a thing's name exactly as the lens gave
 * it; a sentence or a label as a caption; and a pair's short reading after
 * its label and a middle dot, because the right edge is the value's. */
#define PH_ROW_LABEL_MAX 44 /* 25 of label, a spaced dot, 11 of reading, the end */
size_t ph_row_label(const ph_row_face_t *f, char *out, size_t cap);

/* A LABEL AND ITS VALUE SHARE ONE LINE.
 *
 * The value is the figure the row is read for and is set at PS_TYPE_TITLE;
 * its label is set at PS_TYPE_BODY, the size of every other line that is
 * read on these cards, in the softer colour of a caption. Most pairs fit
 * that way. One that does not gives
 * ground in the order that costs least: the label drops to PS_TYPE_LABEL
 * first, then the value to PS_TYPE_BODY, and only then is anything cut -
 * and what is cut is the label. The value is never the half that is cut.
 *
 * The widths are the HUD's, measured in the faces themselves; the host suite
 * holds the rule against the widest a face can be (ps_text_w), for every
 * length the row contract allows. */
#define PH_PAIR_GAP        12 /* between a label and its value                  */
#define PH_PAIR_EDGE       16 /* from a value to its card's edge                */
#define PH_PAIR_EDGE_DOOR  30 /* ...on a page with chevrons at that edge        */

/* The width a label and its value share in the narrowest card of a list of
 * `n`. `door` is true when any row of the page has a chevron: every value on
 * the page then stops short of that column, so the figures line up. */
int16_t ph_list_pair_w(unsigned n, bool door);

typedef struct {
    ps_type_t label_type; /* PS_TYPE_BODY, or PS_TYPE_LABEL for a long pair  */
    ps_type_t value_type; /* PS_TYPE_TITLE, or PS_TYPE_BODY for a longer one */
    int16_t value_w;      /* the value's width as it is drawn                */
    int16_t label_w;      /* the room its label has, and is cut to           */
    bool whole;           /* the label is drawn in full                      */
} ph_pair_fit_t;

/* `label_w[0]` and `[1]` are the label's widths at PS_TYPE_BODY and at
 * PS_TYPE_LABEL; `value_w[0]` and `[1]` the value's at PS_TYPE_TITLE and at
 * PS_TYPE_BODY. */
void ph_pair_fit(int16_t column, const int16_t label_w[2],
                 const int16_t value_w[2], ph_pair_fit_t *out);

/* WHOSE FIND IS IT: THE DRILL'S, OR THE ROOM'S.
 *
 * Everything noted while a drill plays used to be the drill's. That is right
 * for what the drill raises and wrong for what was already there: a Flipper
 * that had been in the room for five minutes was heard again during a drill,
 * read "DRILL - this is only a drill" on its card, and was cleared from the
 * front page with the drill's findings when it ended. A real device called
 * a rehearsal is the same mistake as a rehearsal called real, the other way
 * round.
 *
 *   outside a drill      the room's, always: a note there clears the mark
 *   an attack            the drill's. A verdict reached while the drill's
 *                        frames are in the engines' windows cannot be told
 *                        from one they caused, and an alarm that might be
 *                        the drill's must never read as the room's.
 *   first heard now      the drill's, for the same reason. If it is real it
 *                        is heard again after the drill and noted as real.
 *   already in the book  whatever it was before: the room's stays the
 *                        room's, the drill's stays the drill's.
 *
 * `was_drills` is the entry's mark before this note; `fresh` is true when
 * this note created the entry. */
/*   an attack on ANOTHER the room's. `other_net` is true when the attack
 *   network             names a network that is not one of the drill's
 *                       (ph_attack_names_other_net) and the drill playing
 *                       is one whose networks are all called DRILL-NET. */
bool ph_drill_owns(bool in_drill, bool was_drills, bool fresh, bool attack,
                   bool other_net);
/* Does an attack's entry name a victim network that is not a drill's?
 * "Deauth: Home-WiFi ch6" does; the drill's own, an unnamed network, and an
 * attack with no victim in its name do not. */
bool ph_attack_names_other_net(const char *name);

/* THE CARD: the keeper high, then kind, name, when, and up to four lines
 * of what to do (wrapped at 26 characters, 24 px apart), then a hint. */
#define PH_CARD_KEEPER_Y (-112)
#define PH_CARD_KICKER_Y  (-18)
#define PH_CARD_TITLE_Y     12
#define PH_CARD_WHEN_Y      42
#define PH_CARD_TEXT_Y      72
#define PH_CARD_HINT_Y     178

/* WHAT TO DO, ONE LINE, PER KIND OF THING FOUND.
 *
 * The front page said WHAT was found and never what to do about it, which
 * leaves somebody holding a device that has just told them "an evil twin"
 * with no idea whether to run. `cat` is a pcat_cat_t; anything unknown gets
 * the honest generic answer. Every string fits PH_HOME_SAY_W at
 * PS_TYPE_LABEL - test_halo.c measures them. */
const char *ph_todo_for(int cat);

/* THE SAME, FOR ONE FIND - because a category is wider than its advice.
 *
 * Everything the attack watches raise is filed under ATTACK, and the line
 * for ATTACK is "stay off Wi-Fi here". Under a tone in the air that is the
 * wrong thing to do about it and reads as the device not knowing what it
 * found. Where the find's own picture (ph_prop_of) says the category's line
 * does not apply, this gives the line that does; otherwise it is
 * ph_todo_for(). Held to the same width by the same test. */
const char *ph_todo_for_find(int cat, const char *name);
/* The same, said at length for the alert card and the detail page: two or
 * three short sentences a person can act on. */
const char *ph_explain_for(int cat);

/* How loud a kind of finding is, on the 0..3 verdict scale: an attack is 3,
 * a tracker - about the person, not the place - is 2, the rest are 1. The
 * card and the list colour by it, and the keeper's face follows it through
 * ph_mood_of(), so the face on a card agrees with its colour. */
uint8_t ph_cat_level(int cat);

/* "ATTACK", "TRACKER", "HACKING TOOL"... for the card's kicker. */
const char *ph_cat_kicker(int cat);

/* THE SAME, FOR ONE SIGHTING, WHICH KNOWS HOW SURE IT IS.
 *
 * An attack below HIGH confidence is a POSSIBLE attack: level 2 (orange),
 * kicker "POSSIBLE ATTACK", and advice that says the evidence is not
 * conclusive. Everything else is its category. `conf` is a ph_conf_t. */
uint8_t ph_item_level(int cat, int conf);
const char *ph_item_kicker(int cat, int conf);
const char *ph_item_explain(int cat, int conf);

/* "1 attack", "3 cameras" - a count in words, into buf. */
void ph_cat_count(int cat, unsigned n, char *buf, unsigned cap);

/* ---- the hold, counting ----------------------------------------------
 *
 * A press becomes a hold after 800 ms, and nothing on the glass said it was
 * counting: a hold let go at 700 did nothing and looked ignored. Now two
 * comets leave the foot of the rim, one up each side, laying a row of small
 * lights behind them, and reach the top as the hold fires. Let go early and
 * they fall back the way they came.
 *
 * It is never drawn on home: there is nowhere to go back to from there, and
 * a ring filling round the keeper promised something (the owner, 2026-12-22).
 *
 * IT IS DRAWN, NOT BUILT. As forty-odd widgets it ran at twenty to thirty
 * frames a second with stalls of 0.2 s: each one that changed was an area or
 * two of its own, LVGL keeps 32, and past that it redraws the whole glass.
 * Now everything that moves is within PH_HOLD_TAIL_DEG of a head, so a frame
 * repaints one short stretch of rim a side.
 *
 * `v` runs from 0, nothing, to PH_HOLD_FULL, there. */
#define PH_HOLD_SIDE     21u  /* resting lights up each side */
#define PH_HOLD_R       213   /* from the middle of the glass */
#define PH_HOLD_BEADS    10u  /* what a comet is made of, head first */
#define PH_HOLD_HALO_PX  20   /* the soft light round a head */
#define PH_HOLD_TAIL_DEG 24.0f
#define PH_HOLD_SPAN_DEG 112.0f /* how far each comet climbs */
#define PH_HOLD_QUIET_MS 200u /* a tap never flickers */
#define PH_HOLD_FULL    1000
#define PH_HOLD_BACK_MS  260u /* all the way back down; less for less */

typedef struct {
    float up;      /* degrees up from the foot of the rim */
    uint8_t px;    /* across; 0 is not drawn */
    uint8_t opa;
    uint8_t white; /* from the accent towards white */
} ph_hold_dot_t;

/* How far up the heads are, in degrees. */
float ph_hold_head(int v);
/* Resting light k, and bead j of the comet (0 is the head). */
ph_hold_dot_t ph_hold_rest(unsigned k, int v);
ph_hold_dot_t ph_hold_bead(unsigned j, int v);
/* Degrees up from the foot as a bearing, clockwise from twelve. Side 0 is
 * the right. It keeps off the battery's arc and home's clock. */
float ph_hold_bearing(unsigned side, float up);

/* ---- the tour ---------------------------------------------------------
 *
 * A step that teaches a gesture is finished by that gesture. Anything that
 * is not an answer leaves the step where it is; the right edge always goes
 * on and the left edge back, so nobody is ever held on a step, and a stray
 * tap no longer ends the tour for good. */
typedef enum {
    PH_TOUR_TAP = 0, /* the middle            */
    PH_TOUR_SIDE,    /* a swipe, either way   */
    PH_TOUR_HOLD,    /* a press that is held  */
    PH_TOUR_PULL,    /* a swipe down          */
    PH_TOUR_ON,      /* the right edge        */
    PH_TOUR_BACK,    /* the left edge         */
    PH_TOUR_OTHER,
} ph_tour_do_t;
/* The words of each step. Here and not beside the page, so that the host
 * suite holds every line to the glass it is drawn on: "I'll tell you at
 * once." shipped as "I'll tell you at." in every release that had it. */
#define PH_TOUR_STEPS 8u
typedef struct {
    const char *title, *line1, *line2, *hint;
    ph_tour_do_t teaches;
} ph_tour_step_t;
const ph_tour_step_t *ph_tour_step(unsigned step);
/* The step to show next: `n` when the tour is over. `forward` says which way
 * a sideways swipe went, for the steps that are not about swiping. */
unsigned ph_tour_next(unsigned step, unsigned n, ph_tour_do_t teaches,
                      ph_tour_do_t did, bool forward);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_HALO_H */

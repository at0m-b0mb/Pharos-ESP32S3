/* Pharos - the lens registry
 *
 * A "lens" is one tool. Adding a tool to Pharos means adding one .c file that
 * ends with PHAROS_LENS_REGISTER(&my_lens); - no menu table to edit, no
 * central switch statement, no header to touch. That is the extensibility
 * lesson taken from Evil-M5Project's app list, made compile-time safe.
 *
 * Registration happens through constructor attributes rather than a custom
 * linker section so that the identical code registers lenses in the host
 * simulator build, where there is no ESP-IDF linker script.
 */
#ifndef PHAROS_LENS_H
#define PHAROS_LENS_H

#include <stdbool.h>
#include <stdint.h>

#include "pharos_caps.h"

#ifdef __cplusplus
extern "C" {
#endif

struct pharos_event;
struct pharos_bus;

typedef enum {
    PHAROS_LENS_OBSERVE = 0, /* passive sensing of the environment */
    PHAROS_LENS_ANALYSE,     /* works on already-captured material */
    PHAROS_LENS_TRAIN,       /* teaching / simulation, no radio      */
    PHAROS_LENS_SYSTEM,      /* settings, self-audit, storage        */
} pharos_lens_kind_t;

/* A display-ready verdict. Fixed-size and self-contained: the UI must never
 * hold a pointer into a lens' state, which changes on another core. */
/* How many evidence families the face can draw, and how many seconds of
 * activity history the ribbon holds. Both are UI capacities, not engine ones:
 * a lens with more families than this shows its strongest four. */
#define PHAROS_DISP_FAMILIES 4
#define PHAROS_DISP_HISTORY 16

/* "1 device", not "1 devices".
 *
 * A plural that does not agree is the cheapest possible tell that nobody read
 * the screen, and it undermines the numbers beside it - a reader who catches
 * the device getting English wrong starts wondering what else it got wrong. */
static inline const char *pharos_plural(unsigned n)
{
    return (n == 1u) ? "" : "s";
}

struct pharos_lens_display {
    char big[16];     /* the headline: a score, a grade, a word     */
    char band[24];    /* what that headline MEANS                   */
    char detail[48];  /* the supporting numbers                     */
    /* WHAT TO DO ABOUT IT, AT THE LENGTH THE ENGINES ACTUALLY WRITE.
     *
     * This was 96 characters, which truncated 48 of the 101 advice strings in
     * the engine tree - the median is 93 and the long ones run past 500. The
     * face can only ever show two lines of it, so the rest was cut here and
     * never missed. Now there is a page that shows the whole thing, the field
     * has to be able to hold it: at 256 only 5 of the 101 are still cut. */
    char advice[256]; /* what to do about it                        */
    uint8_t score;    /* 0..100, drives the gauge and its colour    */
    uint8_t raw_score;/* what the evidence earned BEFORE the caps   */
    uint8_t ceiling;  /* the most this observation could have earned*/
    bool has_score;   /* false when the headline is not a score     */
    /* THIS IS NOT A READING: THE LENS CANNOT HEAR. Set by
     * pharos_lens_radio_down(). The face is drawn in the colour of something
     * to notice; the ring files it as "no opinion", never as a finding - a
     * receiver that would not restart used to reach the ring as an elevated
     * state, which the front page reads as an attack under way. */
    bool deaf;

    /* WHY it thinks so, drawn as labelled pips rather than as anonymous dots.
     * Bit i of `families` lights pip i; fam_label[i] names it and must point
     * at storage that outlives the call - a string literal, in practice, never
     * a buffer on the lens' stack. Leave the labels NULL to draw no pips. */
    uint8_t families;
    const char *fam_label[PHAROS_DISP_FAMILIES];

    /* The last PHAROS_DISP_HISTORY seconds of activity, oldest first, each
     * normalised to 0..255 by the lens against its own peak. A score says
     * whether something is happening; this says what shape it is, which is
     * the question an operator asks next. All zero draws a quiet timeline,
     * which is itself information. */
    uint8_t history[PHAROS_DISP_HISTORY];
    bool has_history;

    /* The one specific finding worth a line of glass - "sequence counter went
     * backwards" rather than "the shape looks wrong". Empty when the lens has
     * nothing more specific than its band advice to offer. */
    char why[48];

    /* THIS READING IS A SIMULATION, NOT THE ROOM.
     *
     * The training lenses play synthesised attacks through the real engines,
     * which is the point of them - a learner sees the same arithmetic the
     * field uses. But they therefore produce the same words: Range shows
     * "FLOOD LIKELY 77" and Footprint "BLARING 77", and an operator who
     * glances at one has no way to know the building is fine. That happened,
     * and it is the worst failure this project can have: a drill mistaken for
     * an incident.
     *
     * A lens that is not measuring the actual air sets this, and the HUD marks
     * it unmistakably on every frame. */
    bool simulated;

    /* WHAT THIS READING MEANS ON THE HOME RING.
     *
     * The ring puts every watch on one scale, and the scores do not share one.
     * Watch's score says an attack is probably happening. Census' score says
     * the networks AROUND you are badly configured - which is worth knowing
     * and is not an attack, and it is somebody else's network besides. Reading
     * both as "how alarmed should I be" produced a home screen shouting ALERT
     * because a neighbour had WPS switched on.
     *
     * So a lens whose score is not a threat scale says so here, and the ring
     * uses this instead of guessing from the number. Leave has_alert false and
     * the ring derives it from the score, which is right for the lenses whose
     * score genuinely does measure threat.
     *
     * 0 = nothing, 1 = worth knowing, 2 = one real finding, 3 = act on this. */
    uint8_t alert;
    bool has_alert;

    /* THE THING UNDER ATTACK, when the lens knows it: the victim network's
     * name, its address and its channel. The ring carries these into the
     * sightings book, so the alert can say "Deauth: Home-WiFi ch6" instead
     * of "someone is deauthing" - a Watch verdict has known all three for a
     * long time and the glass never showed them. Leave has_subject false
     * when there is nothing to name. */
    bool has_subject;
    char subject[33];
    uint8_t subject_addr[6];
    uint8_t subject_channel;

    /* WHO IS DOING IT, AND WHAT THEY ARE AIMING AT, in a sentence each.
     *
     * The page one step behind the verdict answers the two questions a
     * person asks next. A lens fills these only from what it measured: "A
     * sender posing as this network" is an honest `actor` for a forged
     * disconnect, where an address would be the victim's own; "Everyone on
     * Home-WiFi" is an honest `target` when the frames are broadcast. Left
     * empty, the page simply has no such row - it never guesses. Long is
     * fine: the row scrolls a line that does not fit. */
    char actor[56];
    char target[56];
    /* When this lens last heard a hostile frame; 0 = never, or a lens that
     * does not count them. The ring keeps the newest, and the glass turns
     * ACT ON THIS into ATTACK STOPPED from it rather than waiting for the
     * score to age out of its window. */
    uint64_t hostile_us;

    /* The lens asks to keep the radio past its slice: evidence is arriving
     * NOW and the confidence ceiling needs the airtime. Unlike the ring's
     * own ALARM hold this one is not capped by slices - it lasts exactly as
     * long as the lens keeps asking, which for Watch is while frames keep
     * coming - so a watch that holds forever on a standing fact (the
     * microphone's 19 kHz) must not set it. */
    bool hold;
};

/* The event classes a lens may ask to overhear (pharos_lens_t.wants). */
#define PHAROS_WANT_BEACON   0x001u /* beacon, probe response               */
#define PHAROS_WANT_PROBE    0x002u /* probe request                        */
#define PHAROS_WANT_JOIN     0x004u /* auth, assoc/reassoc request/response */
#define PHAROS_WANT_DISC     0x008u /* deauth, disassoc                     */
#define PHAROS_WANT_MGMT     0x010u /* any other management frame           */
#define PHAROS_WANT_DATA     0x020u
#define PHAROS_WANT_EAPOL    0x040u
#define PHAROS_WANT_CTRL     0x080u
#define PHAROS_WANT_BLE      0x100u
#define PHAROS_WANT_DWELL    0x200u
#define PHAROS_WANT_WPS      0x400u
#define PHAROS_WANT_MGMT_ALL 0x01Fu

/* A CHANNEL HINT FOR THE NEXT LENS. The ring can pre-empt the rotation when
 * the radio reports disconnects on a channel; the lens it hands the radio to
 * takes this hint at start and camps there at once instead of surveying
 * for a sweep first. Taken once, then cleared. */
void pharos_lens_hint_channel(uint8_t channel);
uint8_t pharos_lens_take_channel_hint(void);

/* ---- the detail page -------------------------------------------------
 *
 * The live face answers "is something wrong, and how sure are you". That is
 * the right thing to lead with, and it is deliberately one number.
 *
 * It is not the whole answer. A Census that grades the air around you and
 * cannot then tell you WHICH networks it graded is asking to be taken on
 * trust, which is the one thing this project refuses to do anywhere else. So
 * a lens may also offer rows: its own evidence, in its own words, reachable
 * from the live view.
 *
 * A row has two columns because nearly every useful line is a thing and a
 * judgement about it - a network and its grade, a family and its score, a
 * device and how many names it leaked.
 *
 * The lens does not choose colours. It states a TONE and the HUD maps it onto
 * the one palette, so that red means the same thing on every page. */
typedef enum {
    PHAROS_TONE_NEUTRAL = 0, /* ordinary text                    */
    PHAROS_TONE_DIM,         /* context, units, secondary detail */
    PHAROS_TONE_GOOD,        /* nothing to do here               */
    PHAROS_TONE_WARN,        /* worth knowing                    */
    PHAROS_TONE_BAD,         /* act on this                      */

    /* A LIMIT OF THE INSTRUMENT, NOT A FINDING ABOUT THE ROOM.
     *
     * "This device cannot hear classic Bluetooth" is a permanent fact about
     * the hardware. It was drawn in amber, and the reasoning was sound as far
     * as it went: somebody who forgets the device is deaf to a band will read
     * a quiet screen as a quiet building, and that is the most dangerous
     * mistake this project can invite.
     *
     * But amber is the verdict palette. It means "worth knowing" about the
     * AIR, and it is the same amber Census uses for a weak network and Watch
     * for a suspicious burst. Spending it on a condition that can never change
     * has a cost that compounds: every Rival page has shown the same two
     * ambers in every session since the lens existed, and a warning that is
     * always present is a warning nobody reads. The colour meant to prevent
     * over-confidence was quietly training people out of reading warnings at
     * all.
     *
     * So the limit keeps its visibility and gives up the verdict colour. It is
     * drawn in the chrome accent - the ink this device already uses for
     * statements about ITSELF rather than about what it heard - which leaves
     * amber meaning one thing everywhere.
     *
     * This is not a quieter warning. It is a warning about a different
     * subject, drawn so you can tell which subject it is. */
    PHAROS_TONE_LIMIT,
} pharos_tone_t;

struct pharos_lens_row {
    char left[26];  /* the thing          */
    char right[12]; /* the judgement      */
    /* A reading that belongs between the two: a channel and a level, a
     * count. It is drawn in a column of its own, flush right, so the same
     * reading on the next row sits under it. Padding `left` with spaces to
     * make a column does not work: the typeface is proportional, and the
     * column lands wherever the name before it happens to end. Empty on
     * most rows. A row that can be pressed shows its chevron instead. */
    char mid[12];
    pharos_tone_t tone;

    /* DOES PRESSING THIS DO ANYTHING?
     *
     * The settings page and a sensor's evidence page are the same component,
     * and every row was drawn identically - so a control the operator can
     * change looked exactly like a number the device is reporting about
     * itself. On a page that mixes both, which Settings does, there was no way
     * to tell by looking which five of eighteen rows would respond.
     *
     * The lens says; the HUD draws the affordance. Left false, a row is a
     * reading, which is the right default for the sensor pages where nothing
     * is editable. */
    bool tappable;

    /* WHICH HALF IS THE ROW READ FOR?
     *
     * A row is drawn as two lines: a small one in the row's colour and,
     * under it, the line somebody is scanning the page for. On most rows
     * `left` is a label the lens wrote and `right` is its value ("following
     * you", "0"), and the value is what the page is read for.
     *
     * A row that lists a THING heard on the air - a network, a tracker, a
     * radio - is the other way round: its name is what a person looks for,
     * and `right` is what was concluded about it. The lens says which; left
     * false, a row is a label and its value. See ph_row_face(). */
    bool thing;
};

typedef struct pharos_lens {
    const char *id;      /* stable slug, used in logs: "wifi.census" */
    const char *name;    /* shown on the dial: "Census"              */
    const char *summary; /* one line shown in the list of checks     */

    /* WHAT IT DOES, IN WORDS SOMEBODY WHO DID NOT WRITE IT WOULD USE.
     *
     * The names on this device are evocative and, on their own, opaque: KARMA,
     * SQUALL and MIRAGE tell a person nothing about what they will see if they
     * press one. That was fine while there were six lenses and a browse card
     * explaining each; it stopped being fine when fourteen of them became dots
     * on a dial with room for a name and nothing else.
     *
     * This is the plain-English half, short enough for the middle of the ring
     * (22 characters), shown for whichever watch currently holds the radio. The
     * name stays on the rim and the meaning appears in the centre, so the dial
     * teaches its own vocabulary while it runs rather than requiring the
     * operator to have learned it first. */
    const char *purpose;
    const char *glyph;   /* icon name in the built-in atlas          */

    pharos_lens_kind_t kind;
    pharos_caps_t caps; /* exhaustive; the radio enforces its three */

    /* Worst-case current draw in mA at 100% duty. Declared for the power
     * planner (pharos_power.c), which nothing calls yet, so today this
     * number is read by nobody. */
    uint16_t budget_ma;

    /* Lifecycle. Any may be NULL. mount/unmount bracket allocation;
     * start/stop bracket radio and sensor use; tick runs on the UI core at
     * roughly 20 Hz; on_event runs on the analytics core, once per bus
     * event, and must not touch LVGL. */
    bool (*on_mount)(void);
    void (*on_unmount)(void);
    bool (*on_start)(void);
    void (*on_stop)(void);
    void (*on_tick)(uint32_t dt_ms);
    void (*on_event)(const struct pharos_event *ev);

    /* OVERHEARING: WHAT THIS LENS WANTS TO HEAR WHEN IT IS NOT THE ONE
     * HOLDING THE RADIO.
     *
     * A frame used to reach exactly one lens, the active one, so a detector
     * was deaf for five turns in six and anything shorter than its absence
     * was simply never heard - by the detector, although the receiver had it.
     * A lens that sets `wants` is ARMED ONCE (on_arm, which must create its
     * lock and prime its engine, and is never called twice) and from then on
     * its on_event receives every event of the classes named here, whichever
     * lens holds the radio. Such a lens must keep its engine across mounts:
     * a mount that wipes the engine throws away what it overheard.
     *
     * Every on_event - active or overheard - still runs on the one analytics
     * task, so an engine keeps a single writer. Overhearing must never
     * retune the radio; only the active lens does that, from its tick.
     *
     * Left 0, a lens hears only while active, exactly as before. */
    uint16_t wants;
    bool (*on_arm)(void);
    /* Judge what was overheard. Called on the analytics task, a few times a
     * second, for a listening lens that is NOT holding the radio; the lens
     * updates the verdict its display() returns. It must never touch the
     * radio - a background lens that retunes pulls the receiver out from
     * under whoever holds it. NULL: the lens is judged only on its own turn. */
    void (*on_judge)(uint64_t now_us);
    /* FILE WHAT WAS FOUND. Called on the UI task, a few times a second, for
     * a listening lens that is NOT holding the radio.
     *
     * on_judge runs on the analytics task and may not touch the sightings
     * book or the survey - they belong to the UI task, which is where a
     * lens's own tick has always filed its findings. A lens that files
     * things by name (a tracker, a tool) and now listens in the background
     * does that filing here; without it the lens would know and the front
     * page would not. NULL: the lens has nothing to file by hand - the ring
     * reads its display(), which is enough for an attack. */
    void (*on_notes)(void);

    /* The ingest ring the analytics loop should drain for this lens, calling
     * on_event once per popped event, or NULL for a lens with no radio (the
     * training and system lenses). Kept as an accessor rather than a pointer
     * so a lens can allocate its bus lazily in on_mount. */
    struct pharos_bus *(*ingest)(void);

    /* A SECOND RING, FOR A LENS THAT LISTENS TO TWO RADIOS AT ONCE.
     *
     * The bus is single-producer by contract AND by implementation: push()
     * reads head, writes the slot, then writes head+1, with no atomic step
     * anywhere. Three lenses - rival, roster and vigil - handed the SAME ring
     * to pharos_radio_rx_start() and pharos_radio_ble_scan_start(), so the
     * Wi-Fi driver callback and the NimBLE host task pushed to it from two
     * tasks on two cores. Two producers that read the same head write the same
     * slot, and because the event payload is a UNION, the result is an event
     * whose type says BLE while its length byte came from an 802.11 frame an
     * attacker chose. Every BLE advertisement walker then trusts that length
     * against a 31-byte buffer.
     *
     * The fix is one producer per ring, which is what the bus always said it
     * needed. Both rings are drained by the SAME analytics loop, one after the
     * other, so this adds no core-crossing of its own - draining the second
     * one from on_tick would have moved BLE events onto the UI core and raced
     * the engine state against on_event instead.
     *
     * NULL for the lenses that listen to one radio, which is most of them. */
    struct pharos_bus *(*ingest_aux)(void);

    /* Optional: report this lens' current finding to the Aegis correlator.
     *
     * Only one lens runs at a time, so no lens can see another's verdict. This
     * is how the picture is assembled anyway: while a lens is active the UI
     * loop asks it, roughly once a second, "what are you seeing, and how sure
     * are you?" and forwards the answer to the latch. Findings therefore
     * accumulate as the operator moves between lenses, and survive long after
     * the lens that saw them has been swapped out.
     *
     * `stage` is a pa_stage_t value, carried as a plain integer so that this
     * header - which every component includes - does not have to depend on the
     * engine's. Return false when there is nothing worth reporting. */
    bool (*stage_report)(uint8_t *stage, uint8_t *score, uint8_t *ceiling);

    /* What this lens wants on the glass, right now.
     *
     * Until v1.11.0 the screen showed a running frame counter and the LOGARITHM
     * of that counter as a "score" - for every lens, identically. It went up
     * forever and meant nothing, which is exactly how it was reported: "the
     * number just increases, how do I know the data is correct?" It wasn't.
     * The engines were computing real verdicts and the UI was ignoring them.
     *
     * A lens fills this from its own verdict, so the panel shows the same
     * numbers the reports and the console do. Returning false means "I have
     * nothing to say yet", and the UI says THAT rather than inventing a value. */
    bool (*display)(struct pharos_lens_display *out);

    /* The centre tap, while this lens is RUNNING.
     *
     * In BROWSE the centre starts a lens; in LIVE it used to do nothing at
     * all, and that hole had a real cost. The Watch engine's confidence
     * ceiling is set by how much of the channel the receiver hears, so the
     * single most useful thing an operator can do about a suspicious reading
     * is stop hopping and stand still - and there was no control on the glass
     * that did it. The only way to camp was a console command over USB, which
     * is not a thing you do while holding the device up in a corridor.
     *
     * Called on the UI task, never on LVGL's, so it may do real work. NULL
     * means the centre stays inert for this lens. */
    void (*on_select)(void);
    /* THE BUTTON THAT RUNS on_select. The centre tap used to run on_select
     * where a lens had one and open the advice where it did not, so the same
     * gesture camped a channel on one face and turned a page on the next.
     * The centre now always opens what the lens found; on_select gets a
     * labelled button instead, and this says what it says right now
     * ("CAMP HERE", "STOP CAMPING"). NULL with an on_select = no button. */
    const char *(*action)(void);

    /* The detail page: this lens' own evidence, one row at a time.
     *
     * Fill row `index` (0-based across the whole list; the HUD does its own
     * paging) and return true, or return false when there are no more. A lens
     * with nothing to list leaves this NULL and the detail page is not offered
     * for it.
     *
     * Runs on the UI task and must not block: take the snapshot lock with a
     * zero or tiny timeout and give up rather than stalling the repaint. */
    bool (*row)(unsigned index, struct pharos_lens_row *out);

    /* Column headings for that page, e.g. "NETWORK" and "GRADE". Either may
     * be NULL. */
    const char *row_head_left;
    const char *row_head_right;

    /* OPENING A ROW.
     *
     * A list of networks with a grade against each answers "which is worst".
     * It does not answer "why", and a grade nobody can interrogate is a claim
     * rather than a finding - the thing this project refuses everywhere else.
     *
     * A lens that can say more about one of its rows fills this: `row` selects
     * which row was opened, `sub` walks the lines of its expansion, same
     * two-column shape. Return false to end the expansion. NULL means this
     * lens' rows do not open, and the UI then leaves the centre tap alone. */
    bool (*row_expand)(unsigned row, unsigned sub, struct pharos_lens_row *out);

    /* CHANGING A ROW.
     *
     * The System page listed the alarm, the region and the screen rotation and
     * let you change exactly one of them, by tapping the centre of the LIVE
     * face and cycling blind through four volumes. Everything else was a
     * console command over USB - which is not a thing anybody does while
     * holding a round screen in a corridor.
     *
     * So a row may be editable: put the cursor on it and the centre tap
     * advances that setting, in place, with the row itself as the readout.
     * Return true when something changed, false when this row is not editable
     * - the UI then falls through to row_expand, so a lens can have some rows
     * that open and others that change. */
    bool (*row_edit)(unsigned row);
} pharos_lens_t;

/* Upper bound on registered lenses. Defined here (not just in the .c) because
 * the UI sizes its dial-order array with it. */
#ifndef PHAROS_MAX_LENSES
#define PHAROS_MAX_LENSES 32
#endif

/* Registration ------------------------------------------------------- */

/* The listeners: lenses that overhear. Changed only by the UI task while it
 * holds the lens mutex the analytics pump also takes, so the pump never sees
 * a half-written table. listen(on) arms the lens on first use (on_arm, once
 * ever) and refuses a lens with no `wants`, no on_event, or a failing arm. */
#define PHAROS_LISTEN_MAX 12u
bool pharos_lens_listen(const pharos_lens_t *l, bool on);
unsigned pharos_lens_listeners(const pharos_lens_t **out, unsigned max);
bool pharos_lens_is_listening(const pharos_lens_t *l);

void pharos_lens_register(const pharos_lens_t *lens);

#define PHAROS__CAT2(a, b) a##b
#define PHAROS__CAT(a, b) PHAROS__CAT2(a, b)

#define PHAROS_LENS_REGISTER(lens_ptr)                                    \
    static void __attribute__((constructor))                              \
    PHAROS__CAT(pharos_lens_autoreg_, __LINE__)(void)                     \
    {                                                                     \
        pharos_lens_register(lens_ptr);                                   \
    }

/* Introspection ------------------------------------------------------ */

unsigned pharos_lens_count(void);
const pharos_lens_t *pharos_lens_at(unsigned index);
const pharos_lens_t *pharos_lens_find(const char *id);

/* Activation. Exactly one lens is active at a time; the previous one is
 * stopped and unmounted before the next mounts, so two lenses can never
 * contend for the radio. */
bool pharos_lens_activate(const char *id);
void pharos_lens_deactivate(void);
const pharos_lens_t *pharos_lens_active(void);

/* The capability set the HAL will honour right now. Zero when idle. */
pharos_caps_t pharos_lens_active_caps(void);

/* Test seam: drop every registration. Host tests only. */
void pharos_lens_reset_for_test(void);

/* THE RECEIVER DID NOT COME BACK. A lens that retunes (camps on a channel,
 * adopts a target) stops the radio and starts it again; when the start fails
 * the lens is still "running" with nothing coming in, and its last verdict -
 * often QUIET - sat on the glass for ever. The most dangerous thing
 * a guard can say is "all clear" while deaf, so those lenses paint this
 * instead. */
void pharos_lens_radio_down(struct pharos_lens_display *out);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_LENS_H */

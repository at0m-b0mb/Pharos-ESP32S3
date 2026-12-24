/* Pharos - the Watchtower: every sensor at once, honestly
 *
 * Pure C. The rotation policy and the freshness rules live here so they can be
 * host-tested, because this is the part of the device most able to tell a
 * comfortable lie.
 *
 * ---------------------------------------------------------------------------
 * ONE RADIO, SIX WATCHES
 *
 * The request was reasonable and the naive reading of it is impossible: show
 * every sensor at once so nobody has to be sitting inside the right lens at
 * the moment an attack happens. There is one 2.4 GHz receiver and one BLE
 * controller in this device. Six detectors cannot listen simultaneously, and a
 * home screen with six green dots on it would be claiming they do.
 *
 * What IS possible is a rotation: each armed watch takes the radio in turn,
 * reports, and hands it on. That is strictly better than the operator doing it
 * by hand - it never forgets, it never gets bored - and it is the whole reason
 * the screen can say anything about a lens nobody is looking at.
 *
 * It is also a duty cycle, and a duty cycle has consequences that must be
 * visible rather than smoothed over:
 *
 *   1. A READING HAS AN AGE. A watch that last held the radio forty seconds
 *      ago knows nothing about now. Its dot therefore FADES with age and goes
 *      hollow once expired, and the ring never shows a stale reading in the
 *      same ink as a live one. `ptw_freshness` is that rule and the UI has no
 *      say in it.
 *
 *   2. QUIET IS NOT THE SAME AS CLEAR. A watch that has never held the radio
 *      has no opinion, which is a different thing from having looked and found
 *      nothing. The two get different states - PTW_UNKNOWN and PTW_QUIET - and
 *      the summary counts them separately, so "all quiet" is only ever said
 *      about watches that have actually looked.
 *
 *   3. THE CEILING ALREADY KNOWS. Every engine here scores against a
 *      confidence ceiling derived from how much of the channel it actually
 *      heard (see pharos_watch.h). A lens running one sixth of the time earns
 *      a low ceiling and says SUSPICIOUS where a camped one would say FLOOD
 *      LIKELY. That is not a defect of the rotation - it is the rotation being
 *      reported honestly, by machinery that already existed.
 *
 * The other half of the ask - "if there is an alert it is there in one go" -
 * is why anything alarming is LATCHED rather than left to the rotation. The
 * air can go quiet between two visits from the same watch; the finding does
 * not evaporate because the radio walked away. Aegis already does exactly this
 * across lens switches (see pharos_aegis.h), and the tower defers to it for
 * anything that reaches an alarm.
 */
#ifndef PHAROS_TOWER_H
#define PHAROS_TOWER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PTW_MAX_WATCHES 20
#define PTW_NAME_MAX 11 /* what fits a rim label on a 466 px circle */
#define PTW_ID_MAX 23

/* How a watch is doing, as the ring draws it. Deliberately NOT a copy of any
 * one engine's band enum: the ring has to put a Wi-Fi flood, a BLE spam burst
 * and a rogue-AP appliance on the same dial, and the only thing they share is
 * how much they should worry somebody. */
typedef enum {
    PTW_UNKNOWN = 0, /* has not held the radio yet - no opinion   */
    PTW_QUIET,       /* looked, found nothing                     */
    PTW_NOTED,       /* something worth knowing                   */
    PTW_ELEVATED,    /* one real finding                          */
    PTW_ALARM,       /* act on this                               */
    PTW_STATE_COUNT,
} ptw_state_t;

/* How much a reading can still be trusted, purely as a function of its age.
 * Drawn as opacity, so an old reading literally fades. */
typedef enum {
    PTW_FRESH = 0, /* taken within its own dwell - this is now      */
    PTW_AGEING,    /* still the best we have, visibly older         */
    PTW_EXPIRED,   /* too old to stand behind; drawn hollow         */
    PTW_FRESHNESS_COUNT,
} ptw_freshness_t;

/* A reading is fresh until it has missed a full rotation, and expired once it
 * has missed three. Both are expressed in rotations rather than seconds so
 * that arming another watch - which necessarily slows every other watch down -
 * cannot silently turn honest dots into lying ones. */
#define PTW_AGEING_ROTATIONS 1u
#define PTW_EXPIRED_ROTATIONS 3u
#define PTW_MAX_PERIOD 4u

/* HOW LONG A WATCH MAY HOLD THE RADIO BECAUSE IT IS HEARING SOMETHING.
 *
 * Holding is right: walking away from an attack in progress to keep a rota
 * tidy would be the worst possible moment to leave, and the confidence ceiling
 * needs the airtime precisely then. But an UNBOUNDED hold is a starvation bug,
 * and it fired on the first run: the microphone watch sits at ELEVATED in any
 * ordinary room - there is always something at 19 kHz - so it took the radio
 * and never gave it back. Eleven of twelve watches had never run, the ring was
 * eleven hollow dots, and the one feature the ring exists to provide was gone.
 *
 * A hold may extend a slice, never abolish it. After this many consecutive
 * slices the watch hands on regardless, and gets its turn again next time
 * round - by which point anything real is still there to be found. */
#define PTW_MAX_HOLD_SLICES 4u

/* A LENS HOLD IS LONGER, AND IT ENDS TOO.
 *
 * A watch that counts hostile frames may ask to keep the radio while they
 * keep coming (struct pharos_lens_display.hold). That hold had no cap, on
 * the reasoning that it "ends by itself when the frames stop". Whoever is
 * sending the frames decides when that is: a slow flood on one channel held
 * the whole device there, deaf to twelve channels and to every other
 * watch's turn, for as long as the sender liked. Not walking away from an
 * attack is right. Being nailed to one is how a distraction works.
 *
 * So: this many held slices (a minute at the default five-second slice),
 * and then the ring is OWED some turns - see PTW_HOLD_REST_SLICES. */
#define PTW_MAX_LENS_HOLD_SLICES 12u

/* WHAT THE RING IS OWED AFTER A HOLD IS CUT.
 *
 * A cap alone did nothing. The moment the ring moved on, the same evidence
 * that earned the hold asked for the radio back out of turn (ptw_grab), got
 * it, and held for another minute: the others had a quarter of a second in
 * every sixty. So for this many slices after a hold is cut BY THE CAP, the
 * watch that was cut cannot take the radio out of turn. Any other watch
 * still can - a different attack is a different matter, and this is not a
 * general deafness. A hold that ended because the evidence stopped owes
 * nothing. Under one unending attack that leaves it about four fifths of
 * the radio and gives the ring three turns in every cycle. */
#define PTW_HOLD_REST_SLICES 3u

typedef struct {
    char id[PTW_ID_MAX + 1];     /* lens id, for activation      */
    char name[PTW_NAME_MAX + 1]; /* rim label                    */
    ptw_state_t state;
    uint8_t score;    /* 0..100, for the ring arc                */
    uint8_t ceiling;  /* what the duty cycle allowed it to earn  */
    uint64_t seen_us; /* when this reading was taken, 0 = never  */
    uint32_t visits;  /* how many times it has held the radio    */
    uint8_t period;   /* take a turn every Nth lap; 1 = every lap */
    bool armed;       /* in the rotation at all                  */

    /* THE WORST THING THIS WATCH HAS EVER SEEN, AND WHEN.
     *
     * The whole reason the rotation exists is that nobody can sit inside the
     * right lens at the moment an attack happens. But a watch reports what it
     * sees DURING its slice, and a deauthentication burst lasts less than one
     * - so the finding would show on the dial for five seconds, be overwritten
     * at the next visit, and be gone before anybody looked. The rotation would
     * have caught the attack and then quietly discarded it.
     *
     * So each watch keeps its high-water mark. A later quiet reading never
     * lowers it; only ptw_acknowledge() clears it. And it is always reported
     * WITH ITS AGE, because "four minutes ago" and "right now" are different
     * operational facts and the device has to say which. */
    ptw_state_t peak_state;
    uint8_t peak_score;
    uint64_t peak_us;

    /* THE NEWEST HOSTILE FRAME THIS WATCH HEARD, if it counts them. The
     * latch says something happened; this says whether it is still
     * happening, which is the question somebody looking at a red screen
     * asks next. Only ever moves forward; never cleared by acknowledge. */
    uint64_t hostile_us;

    /* THE EPISODE NOW IN PROGRESS, WHICH IS NOT THE WORST EVER.
     *
     * The mark above only moves when a reading beats it, and scores
     * saturate at the ceiling: so the second attack on a network read
     * exactly what the first had, moved nothing, and was never announced.
     * Nobody had pressed anything, the air had been quiet for an hour, and
     * the device watched the same network taken down again in silence.
     *
     * An episode is what is announced. It ends when the watch's own frame
     * clock has been quiet for PTW_EPISODE_QUIET_US AND its reading has
     * come back down below ELEVATED; the next reading at ELEVATED or worse
     * with frames arriving again begins a new one, with its own mark,
     * starting from nothing. Inside one episode the mark only rises,
     * exactly as the high-water mark does, so an attack that is simply
     * still going on is one episode however its score wobbles - and so is
     * a finding that stands while the radio is away from its channel. A
     * watch with no frame clock has one episode until it is acknowledged:
     * there is nothing to say it ended.
     *
     * ep_us is when this episode began or last rose (0: none), ep_began_us
     * when it began. */
    ptw_state_t ep_state;
    uint8_t ep_score;
    uint64_t ep_us;
    uint64_t ep_began_us;
    bool ep_over; /* ended: the next evidence with frames is a new episode */

    /* WHEN ITS READING CAME BACK DOWN. The time of the first reading below
     * ELEVATED since the last one at or above it; 0 while it is asserting,
     * and before it ever has. See ptw_standing_over(). */
    uint64_t calm_us;
} ptw_watch_t;

typedef struct {
    ptw_watch_t w[PTW_MAX_WATCHES];
    unsigned n;
    unsigned cursor;      /* whose turn it is                    */
    uint64_t handover_us; /* when the current watch took over    */
    uint32_t dwell_ms;    /* the base slice, per watch           */
    uint32_t rotations;   /* completed passes round the ring     */
    uint32_t held;        /* consecutive slices the turn was held */
    bool advance;         /* the current watch left: move on now  */
    /* The live lens itself asks for the hold (struct pharos_lens_display
     * .hold): evidence is arriving now. Such a hold outlives
     * PTW_MAX_HOLD_SLICES and is capped by PTW_MAX_LENS_HOLD_SLICES. */
    bool lens_hold;
    /* WHERE THE RING WAS when a watch took the radio out of turn
     * (ptw_preempt), so that it can go back there. `resume_again` says the
     * interrupted watch had less than half its slice and is owed the turn;
     * otherwise the ring takes the one after it. */
    bool resume_set;
    bool resume_again;
    unsigned resume;
    /* The watch whose hold the cap cut, and until when it may not take the
     * radio out of turn (PTW_HOLD_REST_SLICES). 0 = nobody is resting. */
    unsigned rest_who;
    uint64_t rest_until_us;
    /* The slice (named by when it began) whose watch has already been asked
     * to start - see ptw_start_due. */
    uint64_t asked_us;
} ptw_state_st;

/* The one-line answer the middle of the dial shows. */
typedef struct {
    ptw_state_t worst;
    unsigned armed;     /* watches in the rotation                */
    unsigned reporting; /* armed AND holding a non-expired reading */
    unsigned quiet;     /* looked and found nothing               */
    unsigned unknown;   /* not yet looked                         */
    unsigned alarms;    /* at PTW_ALARM                           */
    int worst_index;    /* which watch, or -1                     */

    /* THE WORST THING ANY WATCH HAS SEEN SINCE THE LAST ACKNOWLEDGEMENT, even
     * if the air has gone quiet since - see ptw_watch_t::peak_state. -1 when
     * nothing has ever been raised. */
    int latched_index;
    ptw_state_t latched_state;
    uint32_t latched_age_s;

    const char *headline;
} ptw_summary_t;

void ptw_reset(ptw_state_st *s, uint32_t dwell_ms);

/* Put a lens in the rotation. Returns its index, or -1 if the table is full
 * or the id is already present. */
int ptw_arm(ptw_state_st *s, const char *id, const char *name);

/* NOT EVERY WATCH NEEDS THE RADIO EQUALLY OFTEN.
 *
 * A deauthentication flood is an EVENT: it lasts seconds and is missed
 * entirely if the receiver is elsewhere. A census of the networks around you
 * is a STANDING FACT: it changes over minutes, and looking at it every lap
 * buys nothing while costing the event detectors airtime they cannot spare.
 *
 * Arming every observer uniformly made that trade-off badly - thirteen watches
 * at five seconds is a sixty-five second lap, so the flood detector was deaf
 * for a minute at a time in order to keep re-counting the same access points.
 *
 * `period` is how many laps pass between this watch's turns. Event detectors
 * take 1 and stay fast however many surveys are added beside them; surveys
 * take 2 or more and are none the worse for it. Freshness scales with it, so a
 * watch that is only due every third lap is not called stale for being on
 * time - see ptw_freshness. */
int ptw_arm_every(ptw_state_st *s, const char *id, const char *name,
                  uint8_t period);

/* A watch just reported. `score` and `ceiling` are the engine's own numbers;
 * `state` is what the lens makes of them. When the same reading carries a
 * hostile-frame time, give that to ptw_hostile FIRST: the episode is decided
 * from the frame clock, and a reading judged against the previous reading's
 * clock is one reading late. */
void ptw_report(ptw_state_st *s, const char *id, ptw_state_t state,
                uint8_t score, uint8_t ceiling, uint64_t now_us);

/* How old is watch i's reading, in rotations-relative terms. */
ptw_freshness_t ptw_freshness(const ptw_state_st *s, unsigned i, uint64_t now_us);

/* Whose turn is it now? Returns the index whose lens should be holding the
 * radio, or -1 when nothing is armed. Advances on its own schedule; call it
 * every tick. `*changed` is set when the turn just passed to somebody new,
 * which is the caller's cue to actually switch lens.
 *
 * `hold` asks the tower to leave the current watch where it is - the caller
 * passes true when the active lens is reporting something above background,
 * because walking away from an attack in progress to keep a rota tidy is the
 * one thing a rotation must never do. */
int ptw_turn(ptw_state_st *s, uint64_t now_us, bool hold, bool *changed);

/* WHICH WATCH MUST BE STARTED NOW, or NULL when the right one already has
 * the radio (or has been asked once this slice and did not start).
 *
 * `who` and `changed` are what ptw_turn just returned; `live_id` is the lens
 * holding the radio, NULL when nobody is.
 *
 * The caller used to start a lens only when the turn CHANGED hands. A ring
 * of one never changes hands, so once anything had stopped its only watch -
 * a check opened by hand and closed again, the idle return, a console stop -
 * nothing ever started it again: the glass said "watching" and the radio
 * was off until the next boot. And with several watches, a ring resumed in
 * the middle of a slice sat deaf until that slice ran out.
 *
 * So the question is not "did the turn change" but "is the watch whose turn
 * it is the one on the radio". If it is not, it is started - once per slice,
 * so a watch that cannot start is not hammered twenty times a second; the
 * next slice asks again. */
const char *ptw_start_due(ptw_state_st *s, int who, bool changed,
                          const char *live_id);

/* A CHECK OPENED BY HAND AND THEN LEFT. Opening one pauses the ring, and a
 * device left on one detector's pages for the afternoon watches for one
 * thing. After `limit_us` without a touch it goes back on guard - from
 * whichever of that check's pages was left showing; the rule used to name
 * three of them and the fourth never came back.
 *
 * PTW_IDLE_BUSY is the two things somebody is DOING rather than has left
 * open - walking toward a transmitter, running a drill - and the caller
 * waits another `limit_us` before asking again. A ring that is running, a
 * ring its owner paused from its own labelled row, and a ring with no lens
 * open at all are none of this function's business: PTW_IDLE_NO. */
typedef enum {
    PTW_IDLE_NO = 0,
    PTW_IDLE_BUSY,
    PTW_IDLE_RETURN,
} ptw_idle_t;
/* The same, when a watch that overheard something is asking for the radio
 * (`lead_waiting`): a page nobody has touched for PTW_LEAD_IDLE_US is given
 * up for it, instead of after the whole `limit_us`. The two things somebody
 * is doing keep the excuse ptw_left_open gives them. */
#define PTW_LEAD_IDLE_US 15000000ull
ptw_idle_t ptw_left_open_lead(bool ring_on, bool paused_by_hand, const char *open_id,
                              uint64_t idle_us, uint64_t limit_us, bool lead_waiting);
ptw_idle_t ptw_left_open(bool ring_on, bool paused_by_hand, const char *open_id,
                         uint64_t idle_us, uint64_t limit_us);
/* How many limits "busy" is good for. The exemption had no end: the caller
 * forgave another limit each time, so FIND IT left open stopped the ring for
 * good. `idle_us` is now the true time since a touch, and past this many
 * limits even a busy page is a page somebody left. */
#define PTW_BUSY_LIMITS 5u

/* A CHECK WITH NO FRAME CLOCK, SEEN TO HAVE STOPPED.
 *
 * Squall, Whisper and Sentinel count no hostile frames, so the front page
 * had nothing to tell "still happening" from "happened": their finding read
 * ACT ON THIS until somebody cleared it. ptw_calm_for() is how long the
 * watch's reading has stayed below ELEVATED since it last was not (0 while
 * it asserts, before it ever did, and once acknowledged); ptw_standing_over()
 * is true when that has lasted PTW_STANDING_QUIET_US and the watch has no
 * frame clock of its own.
 *
 * Two minutes, not the fifteen seconds a frame clock gets: these checks
 * speak only on their turn, so this is "it looked again and found nothing",
 * and a reading judged from thin evidence that dips for a minute and comes
 * back has not stopped. It is a thing to SHOW. It does not end the episode:
 * a standing fact is still announced once, until it is acknowledged. */
#define PTW_STANDING_QUIET_US 120000000ull
uint64_t ptw_calm_for(const ptw_state_st *s, unsigned i, uint64_t now_us);
bool ptw_standing_over(const ptw_state_st *s, unsigned i, uint64_t now_us);

/* CHOOSING WHAT THE RING WATCHES.
 *
 * Not everybody wants all thirteen. Somebody working a Wi-Fi engagement does
 * not need the microphone; somebody sweeping a room for trackers does not need
 * the handshake collector; and every watch left on is airtime the ones you
 * care about do not get. Disarming is therefore not just tidying the display -
 * it makes the remaining watches faster, which the lap time reflects.
 *
 * Disarming the watch currently holding the radio is allowed: the rotation
 * moves on at the next turn rather than being left pointing at something that
 * is no longer running.
 *
 * Returns false if the index is out of range, or if this would leave the ring
 * with nothing on it - a watchtower watching nothing is a state with no way
 * back from the ring's own controls, so the last one cannot be switched off. */
bool ptw_set_armed(ptw_state_st *s, unsigned i, bool armed);

/* How often watch i takes a turn, 1..PTW_MAX_PERIOD. Out-of-range is clamped
 * rather than refused; see ptw_arm_every for what a period means. */
bool ptw_set_period(ptw_state_st *s, unsigned i, uint8_t period);

/* How long one full lap takes at the current arming, in milliseconds. This is
 * the number that tells somebody what disarming a watch actually bought them. */
uint32_t ptw_lap_ms(const ptw_state_st *s);

void ptw_summarise(const ptw_state_st *s, uint64_t now_us, ptw_summary_t *out);

/* Clear every latched finding. The operator saying "I have seen it" - the only
 * thing that clears a high-water mark, because time passing is not the same as
 * somebody having looked. The episode in progress is cleared with it, so
 * whatever is heard next is announced as new. */
void ptw_acknowledge(ptw_state_st *s);
/* The same, for one watch. A drill clearing up after itself acknowledged
 * every watch, so a real finding latched on another check during the drill
 * lost its mark on the ring with the rehearsal's. */
void ptw_acknowledge_one(ptw_state_st *s, const char *id);

/* A watch heard a hostile frame at `us`; the newest is kept. */
void ptw_hostile(ptw_state_st *s, const char *id, uint64_t us);

/* How long a watch's frame clock must be silent before its episode can be
 * over. The same fifteen seconds after which the glass says the attack
 * stopped: what the owner was told had ended is announced when it starts
 * again. */
#define PTW_EPISODE_QUIET_US 15000000ull

/* Did watch i's current episode begin after `noted_us`? Whoever keeps a
 * record of an attack asks this with the time the record was last written:
 * true means the record belongs to an earlier episode and this one is to be
 * announced and dated afresh. */
bool ptw_episode_since(const ptw_state_st *s, unsigned i, uint64_t noted_us);

/* The newest hostile frame any watch heard within `within_us` of now, or
 * -1: "is an attack live right now", for the glass and the acknowledge. */
int ptw_live_hostile(const ptw_state_st *s, uint64_t now_us, uint64_t within_us);

/* IS THIS A BURST WORTH HANDING THE RADIO OVER FOR? Four disconnect frames
 * in the radio's two-second tally, the newest under two seconds old, and not
 * within fifteen seconds of the last hand-over. Four is Watch's own lock-on
 * rule (four in one second); it was six while Watch arrived to an empty
 * engine, and can be four now that Watch has already heard the frames. */
#define PTW_TRIG_FRAMES 4u
#define PTW_TRIG_FRESH_US 2000000ull
#define PTW_TRIG_COOLDOWN_US 15000000ull
bool ptw_disconnect_trigger(uint32_t recent, uint64_t last_us, uint64_t now_us,
                            uint64_t last_fire_us);

/* THE RADIO MAY BE TAKEN OUT OF TURN ONLY SO OFTEN. A hand-over costs every
 * other watch a slice, and anything that can trigger one can be baited by
 * somebody who wants the device to stare at one channel: so at most one in
 * fifteen seconds and three in any minute, whatever asked. */
#define PTW_GRAB_MAX 3u
#define PTW_GRAB_WINDOW_US 60000000ull
typedef struct {
    uint64_t t[PTW_GRAB_MAX]; /* the last grabs, 0 = unused */
} ptw_grabs_t;
bool ptw_grab_allowed(const ptw_grabs_t *g, uint64_t now_us);
void ptw_grab_note(ptw_grabs_t *g, uint64_t now_us);
uint64_t ptw_grab_last(const ptw_grabs_t *g);

/* HAND THE RADIO TO `id` NOW, out of turn: the radio reported disconnects
 * and the watch that judges them is not listening. A fresh slice starts.
 * Returns true when the watch is armed (whether or not the cursor moved:
 * the caller switches lenses by the LIVE lens, which may differ).
 *
 * THIS IS AN INTERRUPTION, NOT A NEW PLACE IN THE ROTA. The ring remembers
 * whose turn it broke into and ptw_turn goes back there when the slice
 * (and anything it holds) is over. It used to carry on from the watch that
 * took the radio, so a trickle of disconnects every fifteen seconds
 * restarted the ring from the same place every fifteen seconds, and on a
 * sixteen-watch ring ten watches never ran. A second hand-over during the
 * first does not move the bookmark. */
bool ptw_preempt(ptw_state_st *s, const char *id, uint64_t now_us);

/* Is `id` resting after its hold was cut by the cap? While it is, ptw_grab
 * refuses it and charges nothing. */
bool ptw_resting(const ptw_state_st *s, const char *id, uint64_t now_us);

/* TAKE THE RADIO OUT OF TURN FOR `id`, WITHIN THE BUDGET. True when the
 * hand-over happened, and only then is it charged: a grab for a watch that
 * is switched off hands nothing over, and charging for it spent the budget
 * the armed watches needed - with Watch off, a deauthentication flood used
 * four hand-overs in five on nobody, and refused Harvest the radio during
 * the one attack it exists to confirm. */
bool ptw_grab(ptw_state_st *s, ptw_grabs_t *g, const char *id, uint64_t now_us);

const char *ptw_state_name(ptw_state_t st);

/* Index of the watch with this id, or -1. */
int ptw_find(const ptw_state_st *s, const char *id);

/* ---- THE OWNER'S CHOICE, KEPT BY NAME --------------------------------
 *
 * Which watches are armed and how often each takes a turn is somebody's
 * minute of tuning, and it has to outlive a firmware that adds a watch.
 * It used to be saved by POSITION in the ring: a bitmap of sixteen and a
 * byte of period each. Adding a seventeenth watch then did two things at
 * once - the new watch had no bit to be saved in, and a ring of a different
 * length threw the whole saved choice away, so an update quietly put every
 * owner back on the shipped defaults.
 *
 * So the choice is saved by the watch's id. A watch the save has never
 * heard of keeps what it shipped with; a name in the save that is not on
 * the ring is ignored, and carried into the next save so that a watch
 * missing for one boot does not lose its setting.
 *
 * The bytes: version, record count, then for each record a length, the id,
 * a flags byte (bit 0 = armed) and the period. */
#define PTW_SAVE_VERSION 3u
#define PTW_SAVE_RECORDS 32u /* the ring's own, plus names kept for later */
#define PTW_SAVE_MAX (2u + PTW_SAVE_RECORDS * (1u + PTW_ID_MAX + 2u))

/* Write the ring's choice into `out`. `prev` is the save being replaced, or
 * NULL: records in it for watches that are not on the ring are kept, as
 * many as fit. `out` must not overlap `prev`. Returns the bytes written, or
 * 0 when there is nothing to save or the ring's own records do not fit. */
size_t ptw_save(const ptw_state_st *s, const uint8_t *prev, size_t prev_len,
                uint8_t *out, size_t cap);

/* Apply a save to a ring that already holds its shipped settings. Returns
 * how many watches took a saved choice, or -1 if these bytes are not a save
 * this code wrote - in which case NOTHING is changed. A save that would
 * leave no watch armed keeps the shipped arming and applies the periods. */
int ptw_load(ptw_state_st *s, const uint8_t *buf, size_t len);

/* The save as it was kept by position (version 2, a ring of sixteen):
 * `armed` is the bitmap and `period` a byte a position, or NULL. Each
 * position is taken to mean the watch that stood there in that firmware.
 * Same return as ptw_load; any other length of ring is refused. */
int ptw_load_v2(ptw_state_st *s, unsigned n, uint16_t armed,
                const uint8_t *period, size_t n_period);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_TOWER_H */

/* Pharos - clock skew: which physical radio is behind a name
 *
 * Twin decides whether an access point is an impostor from what it SAYS: the
 * security posture it advertises, how many radios claim one name, whether it
 * behaves like a roaming cell. Those are good heuristics and they are all
 * heuristics, because every field an attacker has to fill in is a field an
 * attacker can fill in correctly.
 *
 * This is not that. Every 802.11 beacon carries a 64-bit TSF timestamp - the
 * microseconds the access point has been running, counted by its own crystal.
 * No two crystals run at exactly the same rate: manufacturing tolerance puts
 * them tens of parts per million apart, and that drift is a property of the
 * silicon rather than of the frame. An attacker writes the BSSID, the SSID and
 * the capability bits. They do not write their oscillator.
 *
 * So: measure how fast a BSSID's clock runs against ours. If the answer
 * CHANGES, the radio behind that name changed - and a real access point's
 * crystal does not suddenly start running at a different rate. That is the
 * closest thing to proof this device can obtain about an evil twin, and it is
 * the same argument used against a spoofed source MAC in pharos_attrib.h.
 *
 * ---------------------------------------------------------------------------
 * WHY THE MINIMUM AND NOT THE MEAN
 *
 * The measurement is (their clock) minus (our clock) over time, and the slope
 * of that is the skew. Both numbers are microseconds, and the difference of
 * two of them tens of seconds apart is what carries the signal - so the noise
 * in each one matters enormously.
 *
 * Our timestamp is taken when the driver hands us the frame, which is after
 * reception, after interrupt latency, after whatever else the CPU was doing.
 * That delay is always POSITIVE and highly variable: hundreds of microseconds
 * on a busy channel. Averaging it does not remove it, because it is not
 * symmetric noise - it is a one-sided tax.
 *
 * The MINIMUM offset seen in a window is therefore much closer to the truth
 * than the mean, because the smallest delay is the one where least got in the
 * way. This is the standard estimator for clock offset over a jittery path,
 * and using it is the difference between measuring a crystal and measuring
 * how busy the CPU was.
 *
 * ---------------------------------------------------------------------------
 * WHICH END THAT IS, because the engine had it backwards until 2026-12-23.
 * What is stored is (their clock) minus (ours). A late stamp makes OURS
 * larger, so the sample that was delayed least is the LARGEST of those
 * differences, not the smallest. The code kept the smallest - the most
 * delayed frame in every bucket, which is the one number in it that says
 * most about the processor and least about the crystal. Through a receiver
 * that stalls for a few milliseconds four times in a hundred, one steady
 * crystal was accused of changing in 4 sessions of 20, 328 readings of 400
 * were more than 6 ppm out, and a radio that really was swapped was caught
 * in 6 of 20. "Minimum" above means the minimum DELAY.
 *
 * ---------------------------------------------------------------------------
 * WHAT IT CANNOT DO, STATED UP FRONT
 *
 * A determined attacker can read the real AP's TSF and synchronise to it; the
 * literature documents exactly this as the way around clock-skew detection.
 * So a match is NOT proof of innocence, and this engine never reports one as
 * such. It reports only the positive finding - a skew that changed - and says
 * nothing at all when the skew is stable.
 *
 * It also needs TIME. Ten parts per million over ten seconds is a hundred
 * microseconds, which is inside the reception jitter; over a minute it is six
 * hundred, which is not. So a verdict before PSK_MIN_SPAN_US is refused
 * rather than guessed, and the caller is told it is still measuring.
 */
#ifndef PHAROS_SKEW_H
#define PHAROS_SKEW_H

#include <stdbool.h>
#include <stdint.h>

#include "pharos_dot11.h"
#include "pharos_event.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PSK_MAX_APS 16

/* Beacons are bucketed and the minimum offset in each bucket is what the fit
 * uses.
 *
 * THE BUCKET IS FOUR SECONDS WIDE, NOT ONE. Sixteen one-second buckets hold
 * fifteen seconds of history, and the header note above says plainly that ten
 * ppm over ten seconds is inside the reception jitter - so a ring that could
 * only ever offer a fifteen-second span could not satisfy its own minimum. A
 * first version shipped exactly that contradiction and the tests caught it.
 *
 * Four-second buckets give a full minute of memory in the same sixteen slots.
 * Ten ppm across that is six hundred microseconds, which is comfortably
 * outside the jitter - which is the whole reason the span matters. */
#define PSK_SLOTS 16
#define PSK_BUCKET_S 4

/* How long a baseline must be before any skew is reported. See the note
 * above: shorter than this and the answer is reception jitter. */
#define PSK_MIN_SPAN_US 20000000ull

/* How many bucketed samples the fit needs. */
#define PSK_MIN_SAMPLES 6

/* A change bigger than this means a different crystal, in parts per million.
 *
 * Crystals used in consumer access points are specified at +/-20 ppm or so
 * and drift by a couple of ppm with temperature over minutes. Twenty-five is
 * comfortably outside thermal drift and comfortably inside the spread between
 * two independent parts. */
#define PSK_CHANGE_PPM 25

/* THE BASELINE IS THE MOST PRECISE READING, NOT THE FIRST ONE.
 *
 * It used to be fixed by the first fit that cleared PSK_MIN_SPAN_US - twenty
 * seconds, the noisiest reading the engine will ever accept - and every later
 * reading was compared against it. On the device, hopping and in the
 * watchtower, a router is heard a couple of times per sweep and stamped
 * after the callback, so a single late beacon at either end moved that first
 * slope by tens of ppm. 9 of 40 steady routers in the host replay were
 * accused of being swapped within fifteen minutes, and the accusation
 * latches. So the baseline waits for a longer span... */
#define PSK_BASE_SPAN_US 36000000ull

/* ...and a change has to be seen AGAIN on a window that shares no data with
 * the one that first showed it. One unlucky bucket sits at the end of every
 * fit for a minute; a different crystal is still different a minute later. */

/* A JUMP IN THE CLOCK STARTS THE MEASUREMENT OVER. A clone that does not
 * copy the real AP's TSF starts from its own boot, so the offset jumps by
 * seconds or days - but so does a router that reboots. The samples before
 * the jump are dropped (they describe another clock), the baseline RATE is
 * kept, and whatever beacons next is measured against it: a rebooted
 * router has the same crystal and is never accused; a clone has its own
 * and is, once its rate has been seen twice. */
#define PSK_JUMP_US 250000ll

/* TWO CLOCKS AT ONCE IS NOT A REBOOT. A clone beaconing BESIDE the access
 * point it copies puts two timelines behind one address, and the receiver
 * hears them in turns: every turn is a jump, every jump starts the
 * measurement over, and so no rate was ever measured and the one case
 * this engine exists for read as a router that keeps restarting.
 *
 * What tells them apart is where the jump LANDS. A restart lands somewhere
 * new each time. Two radios land back on the timeline that was just left:
 * away, back, away again. Two such returns in a row, each within
 * PSK_RETURN_US of the one before, and the address has two clocks.
 *
 * Two in a row and not one, because one beacon with a timestamp from
 * nowhere is "away and back" as well, and it must stay nothing. A return
 * is not counted after PSK_RETURN_US: by then a timeline has drifted too
 * far for "the same place" to mean anything.
 *
 * NOT caught: a clone that copies the real timestamp to within
 * PSK_JUMP_US never jumps at all. See the note on synchronisation above. */
#define PSK_RETURN_US 60000000ull

/* THE TABLE IS SMALL AND THE PLACE CHANGES. It used to keep the first
 * sixteen addresses heard since power-on for ever, so whatever was in view
 * at the door was all that was ever measured. A row that has been silent
 * this long gives way to a newcomer - the same two minutes the census
 * table waits before it lets a network go. A row still being heard never
 * does, however many are waiting: a measurement needs most of a minute and
 * a table that turned over on every newcomer would finish none. A row
 * with a finding is given up last of all, only once every row has one. */
#define PSK_STALE_US 120000000ull

/* THE TSF IS A NUMBER A STRANGER CHOSE, AND IT IS SIXTY-FOUR BITS WIDE.
 *
 * The offset this engine stores is (the AP's timestamp) minus (our uptime),
 * lifted straight out of a beacon body with no range check. A beacon is
 * unauthenticated, so anyone in range writes that field - and the fit then
 * subtracts two offsets and multiplies by a million, both signed. With a TSF
 * near the top of its range that is signed overflow, which is undefined
 * behaviour, and the fabricated result is a "the clock changed" finding
 * against whichever BSSID the sender named.
 *
 * A TSF is microseconds since the radio came up. Twelve years is already far
 * past anything that will be seen in the field, and a value beyond it is not a
 * crystal to be measured - it is a reset, a different network, or a lie. Those
 * samples are dropped rather than clamped: a clamped lie still reads as data.
 *
 * Bounding at ingest is only half of it. Two offsets a bucket apart cannot
 * differ by more than twice this, but twice this still exceeds what can be
 * multiplied by a million inside int64, so fit_ppm() guards the multiply as
 * well. Both, because either alone leaves the arithmetic reachable. */
#define PSK_MAX_OFF_US 400000000000000ll /* ~12.7 years, in microseconds */

typedef struct {
    uint8_t bssid[6];
    bool used;

    /* One per bucket: the LEAST DELAYED sample seen in it, which is the
     * LARGEST (tsf - local). See "which end that is" above. */
    int64_t best_off[PSK_SLOTS];
    uint64_t slot_local[PSK_SLOTS];
    bool slot_used[PSK_SLOTS];
    uint8_t slot_n;

    /* The skew established the first time there was enough evidence, kept so
     * a later measurement has something to disagree with. */
    int32_t base_ppm;
    bool have_base;

    int32_t last_ppm;
    bool have_last;

    /* A change seen once, waiting for an independent window to agree. */
    bool cand;
    uint64_t cand_after_us; /* the newest sample that showed it */
    int32_t cand_to;

    /* Set once and never cleared: a radio swap is a fact about the session,
     * not a condition that goes away when the impostor stops beaconing. */
    bool changed;
    int32_t change_from, change_to;

    /* The timeline that was left at the last jump, and how many jumps in a
     * row have landed back on the one before. See PSK_RETURN_US. */
    int64_t left_off;
    uint64_t left_us;
    bool have_left;
    uint8_t returns;
    bool two_clocks;       /* latched, like `changed`                   */

    uint64_t heard_us;     /* last beacon, for PSK_STALE_US             */
} psk_ap_t;

typedef struct {
    psk_ap_t ap[PSK_MAX_APS];
    unsigned n;
} psk_engine_t;

typedef struct {
    bool measuring;    /* seen beacons, not yet a long enough baseline */
    bool have_skew;
    int32_t ppm;

    bool changed;      /* the crystal behind this name changed          */
    int32_t from_ppm, to_ppm;
    bool two_clocks;   /* two timelines at once behind this address:
                        * no rates to show, see PSK_RETURN_US           */
    uint32_t span_s;   /* how long the baseline actually is             */
    unsigned samples;
} psk_verdict_t;

void psk_reset(psk_engine_t *e);

/* ONLY A BEACON IS A CLOCK READING.
 *
 * A probe response carries a timestamp in the same place, and the lens used
 * to hand over anything that had one. On a great many access points a
 * beacon is stamped by the hardware as it leaves and a probe response is
 * stamped when it is QUEUED - then waits for the air, and is sent again
 * with the same stamp if nobody acknowledges it. A reply that waited 400 ms
 * is a second timeline behind the same address: two of them inside a
 * minute read "two at once", in red, against a router doing nothing wrong,
 * and every one of them threw the samples away so the crystal was never
 * measured at all.
 *
 * This is the door frames come in by. It takes the frame summary, measures
 * a beacon, and ignores everything else. */
void psk_observe_frame(psk_engine_t *e, const pharos_ev_dot11_t *f, uint64_t local_us);

/* One beacon. `tsf` is the 64-bit timestamp from the frame body, `local_us`
 * the receiver's own clock when it was handed over. */
void psk_observe(psk_engine_t *e, const uint8_t bssid[6], uint64_t tsf,
                 uint64_t local_us);

/* What is known about one BSSID. Never claims a match means anything; see the
 * note on synchronisation above. */
void psk_evaluate(const psk_engine_t *e, const uint8_t bssid[6],
                  psk_verdict_t *out);

/* Has ANY access point in view changed its crystal, or shown two clocks at
 * once? The cheap question for a lens that wants one bit for its evidence
 * family. */
bool psk_any_changed(const psk_engine_t *e);

/* The first access point with either finding, for a caller that wants to
 * report the detail rather than the bit. Returns false when none has. */
bool psk_first_changed(const psk_engine_t *e, psk_verdict_t *out,
                       uint8_t bssid[6]);

/* How many BSSIDs currently have a usable baseline, and how many are still
 * measuring - so a screen can say "measuring" instead of "nothing found",
 * which are different answers. */
void psk_progress(const psk_engine_t *e, unsigned *ready, unsigned *measuring);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_SKEW_H */

/* Pharos - Squall: is the air busy, broken, or being denied?
 *
 * Pure C. Every other lens in Pharos reasons about frames somebody sent. This
 * one reasons about the frames that are NOT arriving, which is a different
 * discipline and answers the question a defender actually asks in a crisis:
 *
 *     "The Wi-Fi is down. Is it broken, is it just busy, or is somebody
 *      jamming us?"
 *
 * Those three have completely different responses - call the ISP, add capacity,
 * or start a physical search - and to the user they look identical.
 *
 * THE DISCRIMINATOR, and the reason this is worth an engine rather than a
 * threshold on a noise meter:
 *
 *     energy is high AND decodable frames are high  -> CONGESTED. A busy
 *         building. Loud, and entirely healthy. The most common false alarm
 *         in every naive "high noise = jamming" detector ever shipped.
 *
 *     energy is high AND decodable frames are LOW   -> DENIAL. The band is
 *         full of power that will not resolve into frames. That is what a
 *         jammer looks like from a receiver: it does not have to send valid
 *         802.11, it only has to make everybody else's unreadable.
 *
 *     energy low, frames low                        -> QUIET. Nothing here.
 *         Which is also what a dead radio looks like, and Squall says so
 *         rather than implying the air is fine.
 *
 * A second, independent family: RETRIES. When a channel is contended but
 * usable, senders retransmit and the retry fraction climbs. Under real denial
 * the retry fraction climbs *and then the frame count collapses* - the senders
 * give up. Retry pressure without an energy explanation is corroboration, not
 * proof, which is exactly how it is weighted.
 *
 * The honesty rules, as everywhere:
 *
 *   - DENIAL needs BOTH families. Energy alone is a microwave oven, a video
 *     sender, a neighbour's outdoor bridge, or a badly-sited camera. None of
 *     those are attacks, and a tool that calls them attacks gets ignored.
 *   - Nothing is graded from a single dwell. A jammer is a sustained condition;
 *     one bad 300 ms visit to a channel is a sample, not a finding.
 *   - A hopping receiver sees each channel for a fraction of the time, so its
 *     ceiling is lower - and unlike the frame-counting lenses, this one cannot
 *     even extrapolate, because "no frames arrived" is exactly what a channel
 *     you were not listening to also looks like.
 *   - There is no band named "safe". The best available is HEALTHY, which is a
 *     statement about the last few seconds on the channels actually visited.
 *
 * Squall never transmits, and could not clear a jam if it wanted to. It tells
 * a defender which of three very different problems they have.
 */
#ifndef PHAROS_SQUALL_H
#define PHAROS_SQUALL_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PQ_MAX_CHANNELS 14
/* Dwells remembered per channel. Every figure a channel is graded on is
 * taken over these and nothing older - see pq_state_table_t. */
#define PQ_HISTORY 8

/* A channel must be visited at least this many times before it may be graded.
 * One bad visit is a sample, not a finding. */
#define PQ_MIN_SAMPLES 3

typedef enum {
    PQ_STATE_UNKNOWN = 0, /* not yet visited enough to say anything      */
    PQ_STATE_QUIET,       /* little energy, few frames                   */
    PQ_STATE_HEALTHY,     /* energy and frames in proportion             */
    PQ_STATE_CONGESTED,   /* loud AND productive: a busy building        */
    PQ_STATE_DEGRADED,    /* frames are suffering; cause not established */
    PQ_STATE_DENIAL,      /* loud and unproductive: the shape of a jam   */
    PQ_STATE_COUNT,
} pq_state_t;

/* Evidence families. DENIAL requires both - see the header note. */
#define PQ_FAM_ENERGY  (1u << 0) /* power present that does not decode   */
#define PQ_FAM_RETRIES (1u << 1) /* senders retransmitting, then failing */
#define PQ_FAM_SPREAD  (1u << 2) /* the condition covers several channels*/
/* FRAMES ARRIVED AND WERE BROKEN.
 *
 * The other three families are inferences from what is MISSING: energy with
 * no frames under it, senders retrying and then giving up, the same silence
 * across several channels. All of them are shaped like an absence, and an
 * absence is what a receiver that was somewhere else also reports.
 *
 * A failed checksum is not an absence. The radio heard a transmission, tried
 * to resolve it, and could not - which is the direct physical signature of
 * interference rather than a deduction from quiet. A congested channel is
 * loud and its frames DECODE; a jammed one is loud and its frames SHATTER.
 * That is the distinction this engine exists to make, and until now it was
 * being made without the one measurement that shows it happening. */
#define PQ_FAM_BROKEN  (1u << 3)

#define PQ_NOTE_THIN     (1u << 0) /* hopping: cannot distinguish absent  */
#define PQ_NOTE_FEW      (1u << 1) /* not enough dwells yet to grade      */
#define PQ_NOTE_NARROW   (1u << 2) /* one channel only: could be a device */
#define PQ_NOTE_NOFLOOR  (1u << 3) /* no noise-floor estimate available   */
#define PQ_NOTE_OVERLAP  (1u << 4) /* unresolvable frames beside a busy ch */

/* FAINT IS NOT JAMMED.
 *
 * A jam is "most of what arrives is broken and almost nothing decodes" - and
 * so is a house at the edge of its neighbours' range, where the only signals
 * are faint ones and faint frames break. That read as a jam at 90, with
 * advice to walk to it.
 *
 * What tells them apart is the strongest frame that DID decode, over the
 * visits still remembered. Through a jam the frames that survive are the
 * nearest transmitter's, and they are strong. Where the strongest thing
 * heard is fainter than this, breakage is distance and the channel is
 * QUIET, with this note. Where nothing decodes at all there is no level to
 * read, and the rate of breakage is asked instead: under
 * PQ_BROKEN_STORM_PER_S a second is a far-off network, and more than that
 * is not something distance does.
 *
 * It has a cost, and it is written down: a jam of a place whose only
 * network is itself this faint reads as a fringe site. */
#define PQ_NOTE_FRINGE   (1u << 5)
#define PQ_FAINT_DBM          (-78)
#define PQ_BROKEN_STORM_PER_S  10u

/* THE BAND WENT SILENT.
 *
 * A jammer that sends plain noise sends nothing a radio can try to decode:
 * every station hears the channel busy and waits. No frames arrive and none
 * arrive broken, which to every test above is an empty channel - the most
 * complete denial there is, reported as the calmest air.
 *
 * This radio has no noise meter (see PQ_NOTE_NOFLOOR), so the noise cannot
 * be seen. What can be seen is channels that WERE carrying traffic all
 * decoding nothing, three visits running, with nothing else in view still
 * carrying any. Each channel keeps a slow average of how busy it usually
 * is for exactly this and nothing else; it follows the silence down, so a
 * band that has been silent for a while is simply a quiet band again.
 *
 * It is also what a router being switched off looks like where it is the
 * only one in range. So it is said as DEGRADED at PQ_SCORE_WENT_SILENT,
 * under the denial line, and the headline names both. */
#define PQ_NOTE_WENT_SILENT (1u << 6)
#define PQ_SCORE_WENT_SILENT 58u
#define PQ_SILENT_MIN_MS 200u /* a shorter visit proves nothing about silence */

typedef struct {
    uint16_t dwell_permil; /* share of time on the channel being judged */
    bool camped;
} pq_context_t;

/* One channel visit, as the radio reports it. */
typedef struct {
    uint8_t channel;
    uint16_t dwell_ms;
    uint16_t frames;      /* frames that actually decoded         */
    uint16_t retries;     /* of those, how many were retransmits  */
    int8_t noise_floor;   /* dBm, quartile estimate; 0 = unknown  */
    int8_t peak_rssi;
    uint16_t busy_permil; /* airtime the radio judged occupied    */
    /* Frames that arrived and failed their checksum. Zero when the caller
     * did not ask the radio for them, which is not the same as none having
     * occurred - so a zero here never counts as evidence of health. */
    uint16_t fcs_fail;
} pq_dwell_t;

/* A channel's figures, summed over the visits still remembered (at most
 * PQ_HISTORY of them): `visits` is how many that is. */
typedef struct {
    bool in_use;
    uint8_t channel;
    uint32_t visits;
    uint32_t frames_total;
    uint32_t retries_total;
    uint32_t fcs_fail_total; /* frames heard but not resolvable */
    uint32_t dwell_ms_total;
    int32_t floor_sum;   /* for a mean noise floor    */
    uint32_t floor_n;
    uint32_t busy_sum;
    pq_state_t state;
    uint8_t severity;    /* 0..100 for this channel   */
    int8_t peak_best;    /* strongest decoded frame remembered; 0 = none */
    uint8_t silent_run;  /* latest visits running with nothing decoded   */
    uint32_t usual_x16;  /* slow average of frames a second, times 16    */
    bool fringe;         /* PQ_NOTE_FRINGE, for this channel             */
    bool went_silent;    /* was busy, and has stopped                    */
} pq_channel_t;

/* One remembered visit: what it added to the sums, so that it can be taken
 * out again when a newer one replaces it. */
typedef struct {
    uint16_t dwell_ms;
    uint16_t frames;
    uint16_t retries;
    uint16_t fcs_fail;
    uint16_t busy_permil;
    int8_t noise_floor;
    int8_t peak_rssi; /* strongest decoded frame; 0 = none decoded */
} pq_visit_t;

/* THE TABLE REMEMBERS THE LAST PQ_HISTORY VISITS TO A CHANNEL AND NO MORE.
 *
 * It used to add every visit to sums that were never taken down, and it is
 * primed once per boot. A jam is "almost nothing decodes and most of what
 * arrives is broken", so after an hour of ordinary air a total jam had to
 * outweigh that whole hour before either became true - about five hours -
 * and after it ended the channel went on reading as jammed until healthy
 * traffic had outvoted it in turn. The device got slower to see a jam every
 * minute it had been switched on.
 *
 * A jam is a condition of the air NOW. So a channel is graded on its last
 * few visits: how long it takes to see one no longer depends on how long
 * the device has been running, and one that has stopped is gone within the
 * same few visits. */
typedef struct {
    pq_channel_t ch[PQ_MAX_CHANNELS + 1];
    unsigned n_seen;
    pq_visit_t hist[PQ_MAX_CHANNELS + 1][PQ_HISTORY];
    uint8_t hist_at[PQ_MAX_CHANNELS + 1]; /* where the next visit goes */
} pq_state_table_t;

typedef struct {
    uint8_t score;
    uint8_t raw_score;
    uint8_t ceiling;
    uint8_t families;
    uint8_t notes;
    pq_state_t worst;      /* the worst state on any graded channel */
    uint8_t worst_channel;

    uint8_t n_graded;      /* channels with enough samples to judge */
    uint8_t n_denial;      /* channels showing the denial shape     */
    uint8_t n_congested;
    uint16_t retry_permil;
    uint16_t broken_permil;   /* of everything heard, how much would not decode */
    uint32_t fcs_fail_total; /* across everything graded              */

    const char *headline;
} pq_verdict_t;

void pq_reset(pq_state_table_t *t);

/* Feed one completed channel visit. It replaces the oldest one remembered
 * for that channel once PQ_HISTORY are held. */
void pq_observe(pq_state_table_t *t, const pq_dwell_t *d);

void pq_evaluate(const pq_state_table_t *t, const pq_context_t *ctx, pq_verdict_t *out);

uint8_t pq_ceiling(const pq_context_t *ctx);
const char *pq_state_name(pq_state_t s);
const char *pq_state_advice(pq_state_t s);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_SQUALL_H */

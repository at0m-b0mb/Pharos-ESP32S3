/* Pharos - Motion: has the person holding this actually moved?
 *
 * Pure C, host-tested. The board carries a QMI8658 six-axis IMU that this
 * firmware has never touched, and there is one question it answers that
 * nothing else on the device can.
 *
 * ---------------------------------------------------------------------------
 * WHY THIS EXISTS, AND IT IS NOT "BECAUSE THERE IS A SENSOR"
 *
 * Vigil asks whether a tracker is travelling WITH YOU. Seeing a tracker means
 * nothing - a cafe at lunchtime has a dozen, all minding their own business in
 * other people's bags. The finding only exists if you moved and it came too.
 *
 * With no GPS, Vigil infers movement from Wi-Fi locale turnover: when the set
 * of audible access points changes over, you are somewhere else. That is a
 * good idea and it has a hole in it, in both directions:
 *
 *   - It reports movement you did not make. Access points switch off at night,
 *     a neighbour reboots a router, you turn around in a large building and
 *     the far half of the estate drops out. The locale turns over while you
 *     sat still, and a tracker that was simply nearby the whole time starts
 *     looking like one that followed you.
 *
 *   - It misses movement you did make. A car park, a rural lay-by, a stairwell
 *     - the places where a planted tracker matters most are frequently the
 *     places with no Wi-Fi to turn over at all. Vigil goes quiet exactly where
 *     it should be loudest.
 *
 * An accelerometer measures the second thing directly and is wrong in
 * completely different circumstances, which is what makes it worth having:
 * two families that fail independently. Same pattern as everywhere else here.
 *
 * ---------------------------------------------------------------------------
 * WHAT IT MAY AND MAY NOT CONCLUDE
 *
 * An IMU measures MOTION, not DISPLACEMENT. Fidgeting in a chair, a phone
 * buzzing on a desk and being handed round a table are all motion and none of
 * them is travel. Double-integrating acceleration to get position is a
 * well-known way to produce confident nonsense - the error grows with the
 * square of time and there is nothing to correct it against.
 *
 * So this engine reports only what the signal can carry:
 *
 *   STILL    - it has not moved. This is the strongest thing here, because it
 *              is the one that can REFUSE a finding: if you did not move,
 *              "it followed you" cannot be concluded at all, whatever the
 *              Wi-Fi locales did.
 *   WALKING  - sustained periodic acceleration in the gait band. Steps are
 *              counted, and steps are the closest thing to displacement that
 *              can be had honestly.
 *   VEHICLE  - sustained motion without a gait rhythm.
 *   UNKNOWN  - not enough samples, or no IMU on this board.
 *
 * There is deliberately no "distance". A step count is offered instead, and
 * the caller is expected to treat it as ordinal - more steps means further -
 * rather than converting it to metres it cannot support.
 */
#ifndef PHAROS_MOTION_H
#define PHAROS_MOTION_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PM_UNKNOWN = 0, /* too few samples, or no IMU fitted        */
    PM_STILL,       /* it has not moved                         */
    PM_WALKING,     /* periodic gait, steps countable           */
    PM_VEHICLE,     /* sustained motion with no gait rhythm     */
    PM_STATE_COUNT,
} pm_state_t;

/* Acceleration is taken in milli-g, which is what the QMI8658 reports at its
 * default range and avoids a float conversion in the hot path. One g is
 * PM_ONE_G; at rest the magnitude sits there whatever the orientation. */
#define PM_ONE_G 1000

/* A window of this many samples decides the state. At the 50 Hz the driver
 * runs, that is a little over two seconds - long enough for two or three
 * steps, short enough that stopping is noticed promptly. */
#define PM_WINDOW 128

/* Gait lives between roughly 1.2 and 2.6 steps a second. Anything faster is
 * a vibration, anything slower is not a walk. */
#define PM_STEP_MIN_MS 380
#define PM_STEP_MAX_MS 830

/* How far the filtered magnitude must swing to count as a step, in milli-g.
 *
 * THE BAR FOLLOWS THE WALK. It was fixed at 180, which is a device in a
 * pocket or on a belt. Held in front of you while you read its screen - how
 * the walk test is used, with its step count on the glass - the arm takes
 * the shock out of each footfall and a normal walk swings 100 to 200: the
 * count stayed at nought for somebody doing exactly what the screen asked.
 *
 * So the bar is half of what the recent swings have been reaching, kept
 * between PM_STEP_FLOOR and PM_STEP_THRESHOLD. A firm walk is judged as it
 * always was; a gentle one is judged against itself; and the second, smaller
 * bump inside one footfall stays under the bar either way. What keeps a
 * lower bar from counting a hand is what always did: steps count only inside
 * a steady rhythm at a walking pace. */
#define PM_STEP_THRESHOLD 180
#define PM_STEP_FLOOR     90
/* With no swing for this long the bar forgets the last walk. */
#define PM_STEP_ENV_US    2000000ull

/* Stillness: the band the filtered magnitude must stay inside. A device on a
 * desk sits well under this; one held in a hand does not. */
#define PM_STILL_BAND 60

/* How many consecutive in-band intervals make a walk, and how much they may
 * vary and still be one. Four steps at a steady rhythm is a walk; four spread
 * over a range of two is somebody being jostled. */
#define PM_GAIT_RUN 6
#define PM_GAIT_MIN_RUN 4
#define PM_GAIT_SPREAD_PCT 45

/* The trace: twelve stretches of five seconds. */
#define PM_TRACE_N     12
#define PM_TRACE_US    5000000ull
/* Five bins each. Swing strength in mg: under 120, 150, 180, 250, and over.
 * Gap between swings in ms: under PM_STEP_MIN_MS (too fast), up to
 * PM_STEP_MAX_MS (a walking pace), up to 1200, up to 2000, and over. */
#define PM_TRACE_BINS  5

typedef struct {
    /* Running gravity estimate, so the engine works at any orientation and
     * survives the device being turned over. */
    int32_t gravity_mg;
    int32_t gravity_acc; /* the same estimate in 1/64 mg; see pm_observe */
    bool gravity_seeded;

    int32_t recent[PM_WINDOW]; /* filtered magnitude, most recent last */
    unsigned n;                /* samples in `recent`                 */
    unsigned head;

    /* Step detection state. */
    bool above;
    int32_t step_env;     /* how high recent swings have been reaching */
    int32_t step_peak;    /* the top of the swing now in progress      */
    int32_t step_bar;     /* the bar that swing was judged against     */
    uint64_t last_step_us;
    uint32_t steps;
    uint32_t step_intervals_ms; /* running total, for cadence          */
    uint32_t step_interval_n;

    /* THE LAST FEW INTERVALS, BECAUSE A WALK IS PERIODIC.
     *
     * Accepting any interval that lands in the gait band counts road vibration
     * as walking: random crossings occasionally fall 400-800 ms apart, the mean
     * looks like a cadence, and a car ride reads as a stroll. Gait is regular,
     * and regularity is a property of a SEQUENCE of intervals, not of one. */
    uint16_t recent_ms[PM_GAIT_RUN];
    uint8_t recent_n;
    uint8_t recent_head;

    uint64_t last_move_us; /* when it was last anything but STILL   */
    uint64_t move_start_us;/* when this stretch of real motion began */
    uint64_t strong_move_us;/* last sample at or above the still band */
    bool in_gait;          /* the recent intervals are a walk       */
    uint64_t last_us;
    bool present; /* an IMU actually answered */

    /* WHAT THE LAST MINUTE LOOKED LIKE, for a walk that was not counted.
     *
     * "It told me to walk and the steps stayed at nought" cannot be
     * answered from a count of nought. It can be answered from how hard
     * the device was actually being moved, so that much is kept: the
     * strongest upward swing in each of the last twelve five-second
     * stretches, and how many swings cleared the step threshold, cleared
     * half of it, and arrived at a walking pace. Nothing here decides
     * anything; it is read on the console (`motion`). */
    int16_t  trace_peak[PM_TRACE_N];
    uint8_t  trace_head;      /* the stretch being filled */
    uint64_t trace_us;        /* when it began            */
    uint32_t crossings;       /* swings over the bar                  */
    uint32_t soft_crossings;  /* swings over PM_STEP_FLOOR            */
    uint32_t paced;           /* crossings a walking pace apart       */
    bool     soft_above;
    int32_t  soft_peak;
    uint64_t soft_us;
    /* Since boot: how strong each swing over the floor was, and how far
     * apart they came. See PM_TRACE_PEAK_EDGES and PM_TRACE_GAP_EDGES. */
    uint16_t peak_hist[PM_TRACE_BINS];
    uint16_t gap_hist[PM_TRACE_BINS];
} pm_engine_t;

typedef struct {
    int16_t  peak_mg[PM_TRACE_N]; /* oldest first, newest last */
    uint32_t crossings, soft_crossings, paced;
    int32_t  gravity_mg;
    int32_t  bar_mg;              /* the step bar now */
    uint16_t peak_hist[PM_TRACE_BINS];
    uint16_t gap_hist[PM_TRACE_BINS];
} pm_trace_t;

typedef struct {
    pm_state_t state;
    uint32_t steps;         /* since reset                            */
    uint16_t cadence_ppm;   /* steps per minute, 0 when not walking   */
    uint32_t still_for_s;   /* how long it has been STILL, 0 if moving*/
    int32_t swing_mg;       /* peak-to-peak in the window             */
    bool present;           /* false when there is no IMU to ask      */
    const char *headline;
} pm_verdict_t;

void pm_reset(pm_engine_t *e);

/* Tell the engine whether an IMU answered. Without this it reports UNKNOWN
 * forever rather than STILL, because "nothing is moving" and "nothing is
 * measuring" must never be the same answer. */
void pm_set_present(pm_engine_t *e, bool present);

/* One accelerometer sample, in milli-g on each axis. */
void pm_observe(pm_engine_t *e, int32_t x_mg, int32_t y_mg, int32_t z_mg,
                uint64_t t_us);

void pm_evaluate(const pm_engine_t *e, uint64_t now_us, pm_verdict_t *out);

const char *pm_state_name(pm_state_t s);

/* HAS THIS PERSON MOVED ENOUGH FOR "IT FOLLOWED ME" TO MEAN ANYTHING?
 *
 * The gate Vigil needs. True once enough steps have been taken, or once
 * vehicle motion has been sustained, since the reference point. A caller that
 * gets false here should not be concluding anybody is being followed - not
 * scoring it lower, refusing it. */
bool pm_has_travelled(const pm_engine_t *e, uint32_t since_steps);

/* The last minute, for the console. See pm_engine_t. */
void pm_trace(const pm_engine_t *e, pm_trace_t *out);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_MOTION_H */

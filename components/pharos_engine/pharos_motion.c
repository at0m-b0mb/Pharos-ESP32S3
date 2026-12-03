/* Pharos - Motion. See pharos_motion.h for what this may and may not conclude;
 * the short version is that it reports motion, never displacement. */
#include "pharos_motion.h"

#include <string.h>

/* Integer square root, so the hot path has no float and the host and the
 * device agree bit for bit. */
static uint32_t isqrt32(uint32_t v)
{
    uint32_t rem = 0, root = 0;
    for (int i = 0; i < 16; i++) {
        root <<= 1;
        rem = (rem << 2) | (v >> 30);
        v <<= 2;
        if (root < rem) {
            rem -= ++root;
            root++;
        }
    }
    return root >> 1;
}

void pm_reset(pm_engine_t *e)
{
    if (!e) {
        return;
    }
    const bool present = e->present;
    memset(e, 0, sizeof(*e));
    e->present = present;
}

void pm_set_present(pm_engine_t *e, bool present)
{
    if (e) {
        e->present = present;
    }
}

void pm_observe(pm_engine_t *e, int32_t x_mg, int32_t y_mg, int32_t z_mg,
                uint64_t t_us)
{
    if (!e || !e->present) {
        return;
    }
    e->last_us = t_us;

    /* Magnitude, so orientation does not matter. A device face up, face down
     * or on its edge all read one g at rest, and the whole engine works the
     * same in a pocket as on a desk. */
    const int64_t sq = (int64_t)x_mg * x_mg + (int64_t)y_mg * y_mg +
                       (int64_t)z_mg * z_mg;
    const int32_t mag = (int32_t)isqrt32((uint32_t)(sq > 0xFFFFFFFFll
                                                        ? 0xFFFFFFFFll
                                                        : sq));

    /* GRAVITY IS ESTIMATED, NOT ASSUMED.
     *
     * Subtracting a hard-coded 1000 mg would work until the part's zero-g
     * offset, temperature or a slightly-off scale factor moved it - and then
     * a stationary device would read a permanent bias and never be STILL
     * again. A slow leak towards the current magnitude tracks all of that
     * while being far too slow to follow a step.
     *
     * THE LEAK HAS TO BE ABLE TO FINISH. Done in whole milli-g it could not:
     * a sixty-fourth of any gap under 64 mg is nothing, so the estimate
     * stopped up to 63 mg short of the truth and stayed there. The device
     * is switched on in a hand and then set down, the seed is whatever the
     * hand was doing, and a bias that size is wider than the whole of the
     * stillness band - a device lying on a desk read as moving for as long
     * as it lay there. So the estimate is kept in sixty-fourths of a
     * milli-g, where the same sum always arrives. The magnitude is at most
     * 65535, so sixty-four of them sit easily in 32 bits. */
    if (!e->gravity_seeded) {
        e->gravity_acc = mag * 64;
        e->gravity_seeded = true;
    } else {
        e->gravity_acc += mag - e->gravity_acc / 64;
    }
    e->gravity_mg = e->gravity_acc / 64;
    const int32_t filtered = mag - e->gravity_mg;

    /* When stillness ended, for still_for_s. Tracked here rather than derived
     * in evaluate() because the answer is "since when", which only the sample
     * stream knows. */
    const int32_t swing = (filtered < 0) ? -filtered : filtered;
    e->last_us = t_us;
    if (swing > PM_STILL_BAND / 2 || !e->last_move_us) {
        e->last_move_us = t_us;
    }
    /* The vehicle clause keeps its own clock, at the state's own threshold:
     * a parked car's idle shake sits above half the band and kept "a
     * stretch of motion" alive for as long as the engine ran. */
    if (swing >= PM_STILL_BAND) {
        if (!e->strong_move_us || t_us - e->strong_move_us > 2000000ull) {
            e->move_start_us = t_us;
        }
        e->strong_move_us = t_us;
    }

    /* The trace. A new stretch every five seconds; a gap (the task was not
     * running) starts again from here without filling in the silence. */
    if (!e->trace_us || t_us < e->trace_us) {
        e->trace_us = t_us;
    }
    while (t_us - e->trace_us >= PM_TRACE_US) {
        e->trace_us += PM_TRACE_US;
        e->trace_head = (uint8_t)((e->trace_head + 1u) % PM_TRACE_N);
        e->trace_peak[e->trace_head] = 0;
        if (t_us - e->trace_us >= PM_TRACE_US * PM_TRACE_N) {
            memset(e->trace_peak, 0, sizeof(e->trace_peak));
            e->trace_us = t_us;
        }
    }
    if (filtered > e->trace_peak[e->trace_head]) {
        e->trace_peak[e->trace_head] = (int16_t)(filtered > 32767 ? 32767 : filtered);
    }
    if (!e->soft_above && filtered > PM_STEP_FLOOR) {
        e->soft_above = true;
        e->soft_crossings++;
        e->soft_peak = filtered;
        if (e->soft_us) {
            const uint64_t gap_ms = (t_us - e->soft_us) / 1000ull;
            const unsigned b = gap_ms < PM_STEP_MIN_MS    ? 0u
                             : gap_ms <= PM_STEP_MAX_MS   ? 1u
                             : gap_ms <= 1200u            ? 2u
                             : gap_ms <= 2000u            ? 3u
                                                          : 4u;
            if (e->gap_hist[b] < 0xFFFFu) {
                e->gap_hist[b]++;
            }
        }
        e->soft_us = t_us;
    } else if (e->soft_above) {
        if (filtered > e->soft_peak) {
            e->soft_peak = filtered;
        }
        if (filtered < PM_STEP_FLOOR / 3) {
            e->soft_above = false;
            const int32_t p = e->soft_peak;
            const unsigned b = p < 120 ? 0u : p < 150 ? 1u : p < 180 ? 2u : p < 250 ? 3u : 4u;
            if (e->peak_hist[b] < 0xFFFFu) {
                e->peak_hist[b]++;
            }
        }
    }

    e->recent[e->head] = filtered;
    e->head = (e->head + 1u) % PM_WINDOW;
    if (e->n < PM_WINDOW) {
        e->n++;
    }

    /* STEPS: a threshold crossing with a refractory period.
     *
     * Counting every peak would count the shock of setting the device down,
     * and counting zero crossings would count noise. Requiring the swing to
     * exceed a body-sized threshold AND arrive in the gait band rejects both -
     * a hand waving is too fast, a slow sway too slow. */
    /* The bar: half of what recent swings have reached, between the floor
     * and the old fixed threshold. Two seconds with no swing and the last
     * walk is forgotten. */
    if (e->step_env && e->last_step_us && t_us - e->last_step_us > PM_STEP_ENV_US &&
        !e->above) {
        e->step_env = 0;
    }
    int32_t bar = e->step_env / 2;
    if (bar < PM_STEP_FLOOR) bar = PM_STEP_FLOOR;
    if (bar > PM_STEP_THRESHOLD) bar = PM_STEP_THRESHOLD;

    if (e->above && filtered > e->step_peak) {
        e->step_peak = filtered;
    }
    if (!e->above && filtered > bar) {
        e->above = true;
        e->step_peak = filtered;
        e->step_bar = bar;
        e->crossings++;
        if (e->last_step_us) {
            const uint64_t dt_us = t_us - e->last_step_us;
            const uint32_t dt_ms = (uint32_t)(dt_us / 1000ull);
            if (dt_ms >= PM_STEP_MIN_MS && dt_ms <= PM_STEP_MAX_MS) {
                e->paced++;
                e->step_intervals_ms += dt_ms;
                e->step_interval_n++;
                e->recent_ms[e->recent_head] = (uint16_t)dt_ms;
                e->recent_head = (uint8_t)((e->recent_head + 1u) % PM_GAIT_RUN);
                if (e->recent_n < PM_GAIT_RUN) {
                    e->recent_n++;
                }
                /* A STEP IS COUNTED ONLY INSIDE A RHYTHM. Any crossing whose
                 * interval fell in the gait band used to count, so a car on
                 * a B-road "walked" 900 steps in twenty minutes and the gate
                 * that asks "has this person gone anywhere" opened on how
                 * bumpy the road was. The intervals have to run even, as
                 * the state test already demands; the first few of a walk
                 * are credited when the run is established. */
                uint16_t lo = 0xFFFFu, hi = 0;
                for (uint8_t k = 0; k < e->recent_n; k++) {
                    if (e->recent_ms[k] < lo) lo = e->recent_ms[k];
                    if (e->recent_ms[k] > hi) hi = e->recent_ms[k];
                }
                const bool even = (uint32_t)hi * 100u <=
                                  (uint32_t)lo * (100u + PM_GAIT_SPREAD_PCT);
                if (e->recent_n >= PM_GAIT_MIN_RUN && even) {
                    e->steps += e->in_gait ? 1u : e->recent_n;
                    e->in_gait = true;
                } else {
                    e->in_gait = false;
                }
            } else {
                /* Out of band breaks the rhythm, and a broken rhythm is the
                 * whole difference between a walk and a series of jolts. */
                e->recent_n = 0;
                e->recent_head = 0;
                e->in_gait = false;
            }
            /* Either way this is the new reference - two fast jolts must not
             * later combine into one plausible interval. */
            e->last_step_us = t_us;
        } else {
            e->last_step_us = t_us;
        }
    } else if (e->above && filtered < e->step_bar / 3) {
        /* Hysteresis on the way down, so one peak is one crossing. And the
         * swing that just ended moves the bar: a quarter of the way towards
         * its height, or straight to it for the first of a walk. */
        e->above = false;
        e->step_env = e->step_env ? (3 * e->step_env + e->step_peak) / 4 : e->step_peak;
    }
}

void pm_evaluate(const pm_engine_t *e, uint64_t now_us, pm_verdict_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->state = PM_UNKNOWN;
    out->headline = "no motion sensor";
    if (!e) {
        return;
    }
    out->present = e->present;
    out->steps = e->steps;
    if (!e->present) {
        return;
    }
    if (e->n < PM_WINDOW / 4u) {
        out->headline = "settling";
        return;
    }

    /* Peak-to-peak over the window: the one number that separates a device on
     * a table from one being carried. */
    int32_t lo = e->recent[0], hi = e->recent[0];
    for (unsigned i = 1; i < e->n; i++) {
        if (e->recent[i] < lo) lo = e->recent[i];
        if (e->recent[i] > hi) hi = e->recent[i];
    }
    out->swing_mg = hi - lo;

    /* Cadence from the intervals actually accepted as steps. */
    if (e->step_interval_n) {
        const uint32_t mean_ms = e->step_intervals_ms / e->step_interval_n;
        if (mean_ms) {
            out->cadence_ppm = (uint16_t)(60000u / mean_ms);
        }
    }

    /* Recent steps are what make it a walk. A step counted a minute ago says
     * nothing about now. */
    const bool stepping =
        e->last_step_us && (now_us > e->last_step_us) &&
        ((now_us - e->last_step_us) < 3000000ull);

    /* AND THE RHYTHM HAS TO BE STEADY.
     *
     * This is what separates a walk from a car. Road vibration throws
     * threshold crossings that occasionally land 400-800 ms apart; average
     * them and you get a plausible cadence from a vehicle sitting on a
     * motorway. Gait is regular, so the test is on the SPREAD of consecutive
     * intervals, not on their mean. */
    bool rhythmic = false;
    if (e->recent_n >= PM_GAIT_MIN_RUN) {
        uint16_t lo_ms = e->recent_ms[0], hi_ms = e->recent_ms[0];
        for (unsigned i = 1; i < e->recent_n; i++) {
            if (e->recent_ms[i] < lo_ms) lo_ms = e->recent_ms[i];
            if (e->recent_ms[i] > hi_ms) hi_ms = e->recent_ms[i];
        }
        rhythmic = lo_ms &&
                   ((uint32_t)(hi_ms - lo_ms) * 100u <=
                    (uint32_t)lo_ms * PM_GAIT_SPREAD_PCT);
    }

    if (out->swing_mg < PM_STILL_BAND) {
        out->state = PM_STILL;
        out->headline = "not moving";
        if (e->last_move_us && now_us > e->last_move_us) {
            out->still_for_s = (uint32_t)((now_us - e->last_move_us) / 1000000ull);
        }
    } else if (stepping && rhythmic && out->cadence_ppm >= 72u &&
               out->cadence_ppm <= 158u) {
        out->state = PM_WALKING;
        out->headline = "walking";
    } else {
        /* Moving, with no gait in it. A vehicle, a lift, or somebody turning
         * the thing over in their hands - the engine does not pretend to tell
         * those apart, and says the honest thing. */
        out->state = PM_VEHICLE;
        out->headline = "moving, no gait";
    }
}

const char *pm_state_name(pm_state_t s)
{
    switch (s) {
    case PM_STILL:   return "still";
    case PM_WALKING: return "walking";
    case PM_VEHICLE: return "moving";
    case PM_UNKNOWN:
    default:         return "unknown";
    }
}

bool pm_has_travelled(const pm_engine_t *e, uint32_t since_steps)
{
    if (!e || !e->present) {
        /* NO SENSOR IS NOT NO MOVEMENT.
         *
         * A board without an IMU must not have every "did you move" question
         * answered "no" - that would silently disable the callers that use
         * this as a gate. Absent means unknown, and unknown must not block. */
        return true;
    }
    /* The vehicle clause the header promises: a stretch of motion without
     * a gait, still going, that has lasted a minute. */
    if (e->strong_move_us && e->last_us >= e->strong_move_us &&
        e->last_us - e->strong_move_us < 2000000ull &&
        e->strong_move_us > e->move_start_us &&
        e->strong_move_us - e->move_start_us >= 60000000ull) {
        return true;
    }
    if (e->steps < since_steps) {
        return false;
    }
    /* At least twenty steps beyond the reference: enough that somebody has
     * genuinely gone somewhere rather than shifted in a chair. */
    return (e->steps - since_steps) >= 20u;
}

void pm_trace(const pm_engine_t *e, pm_trace_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (!e) {
        return;
    }
    for (unsigned i = 0; i < PM_TRACE_N; i++) {
        out->peak_mg[i] = e->trace_peak[(e->trace_head + 1u + i) % PM_TRACE_N];
    }
    out->crossings = e->crossings;
    out->soft_crossings = e->soft_crossings;
    out->paced = e->paced;
    out->gravity_mg = e->gravity_mg;
    int32_t bar = e->step_env / 2;
    if (bar < PM_STEP_FLOOR) bar = PM_STEP_FLOOR;
    if (bar > PM_STEP_THRESHOLD) bar = PM_STEP_THRESHOLD;
    out->bar_mg = bar;
    memcpy(out->peak_hist, e->peak_hist, sizeof(out->peak_hist));
    memcpy(out->gap_hist, e->gap_hist, sizeof(out->gap_hist));
}

/* Pharos - clock skew. See pharos_skew.h for why an oscillator cannot be
 * forged the way a BSSID can, and for what this deliberately refuses to claim.
 *
 * Integer only, like every other engine here: the fit is a two-point slope in
 * parts per million over int64 microseconds, which needs no float and cannot
 * drift with one.
 */
#include <stdint.h>
#include "pharos_skew.h"

#include <string.h>

void psk_reset(psk_engine_t *e)
{
    if (e) {
        memset(e, 0, sizeof(*e));
    }
}

static bool has_finding(const psk_ap_t *a)
{
    return a->changed || a->two_clocks;
}

/* The row a newcomer may take when the table is full: the one silent
 * longest, if it has been silent for PSK_STALE_US. See the note there. */
static psk_ap_t *stale_row(psk_engine_t *e, uint64_t now_us)
{
    psk_ap_t *plain = 0, *found = 0;
    bool any_plain = false;
    for (unsigned i = 0; i < e->n; i++) {
        psk_ap_t *a = &e->ap[i];
        const bool finding = has_finding(a);
        any_plain = any_plain || !finding;
        if (now_us < a->heard_us || now_us - a->heard_us < PSK_STALE_US) {
            continue;
        }
        psk_ap_t **best = finding ? &found : &plain;
        if (!*best || a->heard_us < (*best)->heard_us) {
            *best = a;
        }
    }
    return any_plain ? plain : found;
}

static psk_ap_t *find(psk_engine_t *e, const uint8_t bssid[6], uint64_t now_us)
{
    for (unsigned i = 0; i < e->n; i++) {
        if (e->ap[i].used && memcmp(e->ap[i].bssid, bssid, 6) == 0) {
            return &e->ap[i];
        }
    }
    psk_ap_t *a = (e->n < PSK_MAX_APS) ? &e->ap[e->n++] : stale_row(e, now_us);
    if (!a) {
        return 0;
    }
    memset(a, 0, sizeof(*a));
    memcpy(a->bssid, bssid, 6);
    a->used = true;
    return a;
}

static const psk_ap_t *find_const(const psk_engine_t *e, const uint8_t bssid[6])
{
    for (unsigned i = 0; i < e->n; i++) {
        if (e->ap[i].used && memcmp(e->ap[i].bssid, bssid, 6) == 0) {
            return &e->ap[i];
        }
    }
    return 0;
}

/* Slope of (tsf - local) against local, in parts per million.
 *
 * Uses the OLDEST and NEWEST buckets rather than a least-squares fit over all
 * of them. That is not laziness: each bucket already holds the least delayed
 * sample of its seconds, so the endpoints are the two most reliable numbers available, and a
 * regression would pull them back toward the jittery middle. The span is what
 * buys the resolution, so the two furthest-apart points are exactly the ones
 * worth using.
 */
static bool fit_ppm_ex(const psk_ap_t *a, int32_t *ppm, uint64_t *span_us,
                       unsigned *samples, uint64_t *old_local,
                       uint64_t *new_local)
{
    int oldest = -1, newest = -1;
    unsigned n = 0;
    for (unsigned i = 0; i < PSK_SLOTS; i++) {
        if (!a->slot_used[i]) {
            continue;
        }
        n++;
        if (oldest < 0 || a->slot_local[i] < a->slot_local[oldest]) {
            oldest = (int)i;
        }
        if (newest < 0 || a->slot_local[i] > a->slot_local[newest]) {
            newest = (int)i;
        }
    }
    if (samples) {
        *samples = n;
    }
    if (oldest < 0 || newest < 0 || oldest == newest) {
        return false;
    }

    const uint64_t span = a->slot_local[newest] - a->slot_local[oldest];
    if (span_us) {
        *span_us = span;
    }
    if (old_local) {
        *old_local = a->slot_local[oldest];
    }
    if (new_local) {
        *new_local = a->slot_local[newest];
    }
    if (n < PSK_MIN_SAMPLES || span < PSK_MIN_SPAN_US) {
        return false;
    }

    const int64_t d_off = a->best_off[newest] - a->best_off[oldest];
    /* ppm = drift / elapsed * 1e6. Span is at least twenty seconds so this
     * cannot divide by zero.
     *
     * IT COULD OVERFLOW, THOUGH, AND THE COMMENT THAT USED TO BE HERE SAID IT
     * COULD NOT. It reasoned about "any plausible window", and the drift is
     * not plausible when the other end picked it: a beacon's TSF is
     * unauthenticated. Offsets are bounded at ingest now (PSK_MAX_OFF_US), but
     * two of them can still differ by more than int64 can carry through a
     * multiply by a million - so the multiply is only performed when it fits.
     *
     * Beyond that the answer is not in doubt: a drift that large is not a
     * crystal under any span this engine accepts, so it goes straight to the
     * clamp it would have hit anyway. */
    const int64_t SAFE = INT64_MAX / 1000000;
    int64_t p;
    if (d_off > SAFE || d_off < -SAFE) {
        p = (d_off > 0) ? 100000 : -100000;
    } else {
        p = (d_off * 1000000) / (int64_t)span;
    }
    if (ppm) {
        /* A number outside this range is not a crystal, it is a clock that
         * was reset or a frame from a different network entirely. Clamped so
         * one bad sample cannot masquerade as a dramatic finding. */
        int64_t c = p;
        if (c > 100000) c = 100000;
        if (c < -100000) c = -100000;
        *ppm = (int32_t)c;
    }
    return true;
}

static bool fit_ppm(const psk_ap_t *a, int32_t *ppm, uint64_t *span_us,
                    unsigned *samples)
{
    return fit_ppm_ex(a, ppm, span_us, samples, 0, 0);
}

void psk_observe(psk_engine_t *e, const uint8_t bssid[6], uint64_t tsf,
                 uint64_t local_us)
{
    if (!e || !bssid || tsf == 0u || local_us == 0u) {
        return;
    }
    psk_ap_t *a = find(e, bssid, local_us);
    if (!a) {
        return;
    }
    a->heard_us = local_us;

    const uint64_t bucket = local_us / (1000000ull * PSK_BUCKET_S);
    const unsigned idx = (unsigned)(bucket % PSK_SLOTS);
    /* THE DIFFERENCE IS TAKEN UNSIGNED, THEN BOUNDED, THEN NARROWED.
     *
     * Both sides are uint64. Casting them to int64 first and subtracting is
     * the obvious way and it is undefined: a TSF above INT64_MAX becomes a
     * large negative, and subtracting our uptime from it overflows. UBSan
     * reports it as "-9223372036854775808 - 17000000 cannot be represented",
     * which is exactly what a beacon claiming 2^63 microseconds produces.
     *
     * Unsigned subtraction wraps by definition, so the magnitude is computed
     * there and only narrowed once PSK_MAX_OFF_US says it fits. Dropped rather
     * than clamped: a clamped lie still reads as data, and this engine's whole
     * output is "did this radio's clock change". */
    int64_t off;
    if (tsf >= local_us) {
        const uint64_t d = tsf - local_us;
        if (d > (uint64_t)PSK_MAX_OFF_US) {
            return;
        }
        off = (int64_t)d;
    } else {
        const uint64_t d = local_us - tsf;
        if (d > (uint64_t)PSK_MAX_OFF_US) {
            return;
        }
        off = -(int64_t)d;
    }

    /* A different clock outright: see PSK_JUMP_US. Compared against the
     * newest sample held, so drift over the ring (well under 10 ms at any
     * crystal's rate) never comes near the threshold. */
    {
        int newest = -1;
        for (unsigned i = 0; i < PSK_SLOTS; i++) {
            if (a->slot_used[i] &&
                (newest < 0 || a->slot_local[i] > a->slot_local[newest])) {
                newest = (int)i;
            }
        }
        if (newest >= 0) {
            const int64_t jump = off - a->best_off[newest];
            if (jump > PSK_JUMP_US || jump < -PSK_JUMP_US) {
                /* A router rebooting jumps its clock too, so the jump alone
                 * accuses nobody: the samples start over, the baseline rate
                 * stays, and the radio now beaconing is measured against it
                 * like any other change. On the bench a reboot read "clock
                 * behind name 49>20" in red under a CONSISTENT verdict.
                 *
                 * Landing back on the timeline left at the jump before is
                 * another matter: see PSK_RETURN_US. */
                const int64_t back = off - a->left_off;
                const bool returned = a->have_left && local_us >= a->left_us &&
                                      local_us - a->left_us <= PSK_RETURN_US &&
                                      back <= PSK_JUMP_US && back >= -PSK_JUMP_US;
                a->returns = returned ? (uint8_t)(a->returns + 1u) : 0u;
                if (a->returns >= 2u) {
                    a->two_clocks = true;
                    a->returns = 2u;
                }
                a->left_off = a->best_off[newest];
                a->left_us = local_us;
                a->have_left = true;
                memset(a->slot_used, 0, sizeof(a->slot_used));
                a->slot_n = 0;
                a->cand = false;
            }
        }
    }

    /* A new bucket takes the slot over; within one bucket the LEAST DELAYED
     * sample wins, which is the largest offset. See the header: "which end
     * that is". */
    const uint64_t held = a->slot_local[idx] / (1000000ull * PSK_BUCKET_S);
    if (!a->slot_used[idx] || held != bucket) {
        a->slot_used[idx] = true;
        a->slot_local[idx] = local_us;
        a->best_off[idx] = off;
        if (a->slot_n < PSK_SLOTS) {
            a->slot_n++;
        }
    } else if (off > a->best_off[idx]) {
        a->best_off[idx] = off;
        a->slot_local[idx] = local_us;
    }

    int32_t ppm = 0;
    uint64_t span = 0, old_local = 0, new_local = 0;
    if (!fit_ppm_ex(a, &ppm, &span, 0, &old_local, &new_local)) {
        return;
    }
    a->last_ppm = ppm;
    a->have_last = true;

    if (!a->have_base) {
        /* See PSK_BASE_SPAN_US: the first reading is the noisiest. */
        if (span >= PSK_BASE_SPAN_US) {
            a->base_ppm = ppm;
            a->have_base = true;
        }
        return;
    }
    if (a->changed) {
        return;
    }

    int32_t d = ppm - a->base_ppm;
    if (d < 0) {
        d = -d;
    }
    if (d < PSK_CHANGE_PPM) {
        /* Back within the crystal's own rate: whatever the candidate was,
         * it did not persist. */
        a->cand = false;
        return;
    }
    if (!a->cand) {
        a->cand = true;
        a->cand_after_us = new_local;
        a->cand_to = ppm;
        return;
    }
    /* Confirmed only by a window that begins after the one that raised it,
     * so not one sample is shared between the two readings. */
    if (old_local > a->cand_after_us) {
        /* THE FINDING. A crystal does not change rate; a radio does. */
        a->changed = true;
        a->change_from = a->base_ppm;
        a->change_to = a->cand_to;
    }
}

void psk_observe_frame(psk_engine_t *e, const pharos_ev_dot11_t *f, uint64_t local_us)
{
    if (!e || !f || f->type != PHAROS_FT_MGMT || f->subtype != PHAROS_ST_BEACON) {
        return;
    }
    psk_observe(e, f->a3, f->tsf, local_us);
}

void psk_evaluate(const psk_engine_t *e, const uint8_t bssid[6],
                  psk_verdict_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (!e || !bssid) {
        return;
    }
    const psk_ap_t *a = find_const(e, bssid);
    if (!a) {
        return;
    }

    int32_t ppm = 0;
    uint64_t span = 0;
    unsigned n = 0;
    const bool ok = fit_ppm(a, &ppm, &span, &n);

    out->samples = n;
    out->span_s = (uint32_t)(span / 1000000ull);
    /* Seen, but not for long enough to say anything. Reported as measuring
     * rather than as "no finding", because those are different and only one
     * of them invites you to wait. */
    out->measuring = (n > 0) && !ok;
    out->have_skew = ok;
    if (ok) {
        out->ppm = ppm;
    }
    out->changed = a->changed;
    out->from_ppm = a->change_from;
    out->to_ppm = a->change_to;
    out->two_clocks = a->two_clocks;
}

bool psk_any_changed(const psk_engine_t *e)
{
    if (!e) {
        return false;
    }
    for (unsigned i = 0; i < e->n; i++) {
        if (e->ap[i].used && has_finding(&e->ap[i])) {
            return true;
        }
    }
    return false;
}

bool psk_first_changed(const psk_engine_t *e, psk_verdict_t *out,
                       uint8_t bssid[6])
{
    if (!e) {
        return false;
    }
    for (unsigned i = 0; i < e->n; i++) {
        if (!e->ap[i].used || !has_finding(&e->ap[i])) {
            continue;
        }
        if (bssid) {
            memcpy(bssid, e->ap[i].bssid, 6);
        }
        if (out) {
            psk_evaluate(e, e->ap[i].bssid, out);
        }
        return true;
    }
    return false;
}

void psk_progress(const psk_engine_t *e, unsigned *ready, unsigned *measuring)
{
    unsigned r = 0, m = 0;
    if (e) {
        for (unsigned i = 0; i < e->n; i++) {
            if (!e->ap[i].used) {
                continue;
            }
            psk_verdict_t v;
            psk_evaluate(e, e->ap[i].bssid, &v);
            if (v.have_skew) r++;
            else if (v.measuring) m++;
        }
    }
    if (ready) *ready = r;
    if (measuring) *measuring = m;
}

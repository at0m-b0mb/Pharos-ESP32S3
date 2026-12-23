#include "pharos_squall.h"

#include <string.h>

static uint32_t clamp_u32(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

void pq_reset(pq_state_table_t *t)
{
    if (t) {
        memset(t, 0, sizeof(*t));
    }
}

void pq_observe(pq_state_table_t *t, const pq_dwell_t *d)
{
    if (!t || !d || d->channel == 0 || d->channel > PQ_MAX_CHANNELS) {
        return;
    }
    pq_channel_t *c = &t->ch[d->channel];
    if (!c->in_use) {
        c->in_use = true;
        c->channel = d->channel;
        t->n_seen++;
    }
    /* The oldest remembered visit makes way: out of the sums it goes, and
     * the new one is written where it was. See pq_state_table_t for why
     * nothing older than PQ_HISTORY visits may have a say. */
    pq_visit_t *h = &t->hist[d->channel][t->hist_at[d->channel]];
    if (c->visits >= PQ_HISTORY) {
        c->frames_total -= h->frames;
        c->retries_total -= h->retries;
        c->fcs_fail_total -= h->fcs_fail;
        c->dwell_ms_total -= h->dwell_ms;
        c->busy_sum -= h->busy_permil;
        if (h->noise_floor != 0) {
            c->floor_sum -= h->noise_floor;
            c->floor_n--;
        }
    } else {
        c->visits++;
    }
    h->dwell_ms = d->dwell_ms;
    h->frames = d->frames;
    h->retries = d->retries;
    h->fcs_fail = d->fcs_fail;
    h->busy_permil = d->busy_permil;
    h->noise_floor = d->noise_floor;
    h->peak_rssi = d->frames ? d->peak_rssi : 0;
    t->hist_at[d->channel] = (uint8_t)((t->hist_at[d->channel] + 1u) % PQ_HISTORY);

    /* The strongest frame that decoded, over the visits still remembered:
     * see PQ_FAINT_DBM. */
    {
        const unsigned held = c->visits < PQ_HISTORY ? (unsigned)c->visits : PQ_HISTORY;
        int8_t best = 0;
        for (unsigned k = 0; k < held; k++) {
            const int8_t p = t->hist[d->channel][k].peak_rssi;
            if (p != 0 && (best == 0 || p > best)) {
                best = p;
            }
        }
        c->peak_best = best;
    }

    /* How busy this channel usually is, and for how many visits running
     * nothing on it has decoded: see PQ_NOTE_WENT_SILENT. A visit too short
     * to have heard a busy channel says nothing either way - one frame in
     * five milliseconds is not two hundred a second, and none in five is
     * not silence. Broken frames do not end the run: noise sets off the odd
     * false start, and a channel that only breaks is not carrying traffic. */
    if (d->frames) {
        c->silent_run = 0;
    }
    if (d->dwell_ms >= PQ_SILENT_MIN_MS) {
        const uint32_t fps = (uint32_t)(((uint64_t)d->frames * 1000ull) / d->dwell_ms);
        c->usual_x16 = c->usual_x16 - c->usual_x16 / 16u + fps;
        if (d->frames == 0u && c->silent_run < 255u) {
            c->silent_run++;
        }
    }

    c->frames_total += d->frames;
    c->retries_total += d->retries;
    c->fcs_fail_total += d->fcs_fail;
    c->dwell_ms_total += d->dwell_ms;
    c->busy_sum += d->busy_permil;
    if (d->noise_floor != 0) {
        c->floor_sum += d->noise_floor;
        c->floor_n++;
    }
}

uint8_t pq_ceiling(const pq_context_t *ctx)
{
    if (!ctx) {
        return 55;
    }
    const uint32_t dwell = clamp_u32(ctx->dwell_permil, 1, 1000);

    /* Deliberately the harshest ceiling curve in Pharos. Every other engine
     * reasons about frames that ARRIVED, and can extrapolate a rate from a
     * sample. This one reasons about frames that did NOT arrive - and "no
     * frames on channel 11" is indistinguishable from "we were not listening
     * to channel 11". A hopping receiver therefore cannot honestly claim much
     * about denial at all. */
    uint32_t c = 45u + (45u * dwell) / 1000u;
    if (!ctx->camped) {
        c = c > 12u ? c - 12u : 1u;
    }
    return (uint8_t)clamp_u32(c, 30u, 92u);
}

/* Classify one channel from the visits it still remembers. */
static void classify(pq_channel_t *c)
{
    if (c->visits < PQ_MIN_SAMPLES) {
        c->state = PQ_STATE_UNKNOWN;
        c->severity = 0;
        return;
    }

    const uint32_t busy = c->busy_sum / c->visits;                 /* per mille */
    const uint32_t secs = c->dwell_ms_total ? c->dwell_ms_total : 1;
    /* Frames per second of actual listening.
     *
     * THE MULTIPLY MUST BE 64-BIT. When these sums were never taken down,
     * frames_total climbed without bound on a camped sweep: `frames_total *
     * 1000u` is an unsigned int product and wraps once frames_total passes
     * 4,294,967, which on a dense but perfectly healthy channel at 2000
     * frames a second was about half an hour of camping. The sums are over
     * PQ_HISTORY visits now and cannot get there, and the arithmetic stays
     * wide all the same: it costs nothing and does not depend on that.
     *
     * The wrapped value lands in `fps`, which decides `barren` just below, and
     * a loud channel reading barren is DENIAL - "the band is loud and nothing
     * is decoding - this is what a jam looks like". So a busy working building
     * accused itself of being jammed, after half an hour, with nothing in the
     * air having changed. Ratios do not drift with repetition; only the wrap
     * does. */
    const uint32_t fps = (uint32_t)(((uint64_t)c->frames_total * 1000ull) / secs);
    const uint32_t retry_permil =
        c->frames_total
            ? (uint32_t)(((uint64_t)c->retries_total * 1000ull) / c->frames_total)
            : 0;

    /* "Loud" is judged from the airtime the radio reported busy, which is the
     * measure that does not depend on anything decoding. */
    const bool loud = busy >= 400;
    const bool very_loud = busy >= 650;
    const bool productive = fps >= 20;

    /* "Barren" is anchored to something physical rather than picked: a single
     * access point beacons roughly ten times a second. Hearing fewer than ten
     * frames a second therefore means we cannot decode even ONE beaconing AP -
     * which, on a channel the radio reports as busy, is precisely the
     * condition worth naming. */
    const bool barren = fps < 10;

    /* ENERGY THAT WILL NOT RESOLVE, MEASURED FROM WHAT WILL NOT RESOLVE.
     *
     * The denial test used to be `very_loud && barren` - busy airtime with
     * nothing decoding - and on this radio that could never both be true.
     * There is no airtime register on the ESP32-S3, so pharos_radio
     * ESTIMATES busy by adding a nominal 400 us per DECODED frame, which
     * makes busy_permil exactly 0.4 x fps. `very_loud` therefore means fps
     * >= 1625 and `barren` means fps < 10: the jam branch was arithmetically
     * unreachable, and Squall could not report a jam on real hardware at all.
     *
     * The signature was being collected and ignored. A jammed channel is one
     * the radio HEARS and cannot decode, and frames that arrive and fail
     * their checksum are exactly that - fcs_fail_total, "frames heard but not
     * resolvable", already accumulated per channel because the lens asks the
     * driver for FCS failures.
     *
     * So denial is now: a channel where most of what arrived did not resolve,
     * and almost nothing did. The old `loud` branches remain for the airtime
     * reading they can still support, which is congestion. */
    const uint32_t heard = c->frames_total + c->fcs_fail_total;
    const uint32_t broken =
        heard ? (uint32_t)(((uint64_t)c->fcs_fail_total * 1000ull) / heard) : 0u;
    /* Enough arrivals to say anything at all. A handful of corrupt frames is
     * ordinary radio, not an attack. */
    const bool measurable = heard >= 40u;
    const bool unresolvable = broken >= 500u;

    /* FAINT IS NOT JAMMED: see PQ_FAINT_DBM. With something decoding, ask
     * how strong the strongest of it was. With nothing decoding there is no
     * level to ask about, so ask how fast the breakage is arriving: a far
     * network breaks a few frames a second, and nobody is far enough away
     * to break a hundred. */
    const uint32_t broken_per_s =
        (uint32_t)(((uint64_t)c->fcs_fail_total * 1000ull) / secs);
    const bool faint = c->peak_best != 0 ? c->peak_best < PQ_FAINT_DBM
                                         : broken_per_s < PQ_BROKEN_STORM_PER_S;
    c->fringe = false;
    c->went_silent = c->silent_run >= PQ_MIN_SAMPLES && (c->usual_x16 / 16u) >= 20u;

    if (measurable && unresolvable && barren && faint) {
        /* Heard, would not resolve, and nothing here is strong enough that
         * it should have. Distance. */
        c->state = PQ_STATE_QUIET;
        c->severity = 0;
        c->fringe = true;
    } else if (measurable && unresolvable && barren) {
        /* Heard, and would not resolve. */
        c->state = PQ_STATE_DENIAL;
        c->severity = (uint8_t)clamp_u32(70u + (broken - 500u) / 25u, 70, 95);
    } else if (very_loud && barren) {
        /* Kept for a radio that can report true airtime. On this one the
         * condition cannot arise; it is not reachable arithmetic, and it
         * costs nothing to leave correct. */
        c->state = PQ_STATE_DENIAL;
        c->severity = (uint8_t)clamp_u32(70u + (busy - 650u) / 12u, 70, 95);
    } else if (loud && productive) {
        c->state = PQ_STATE_CONGESTED;
        c->severity = (uint8_t)clamp_u32(25u + (busy - 400u) / 20u, 25, 45);
    } else if (loud && barren) {
        c->state = PQ_STATE_DENIAL;
        c->severity = (uint8_t)clamp_u32(55u + (busy - 400u) / 10u, 55, 75);
    } else if (retry_permil >= 400 && !barren) {
        /* Usable but fighting for airtime. */
        c->state = PQ_STATE_DEGRADED;
        c->severity = (uint8_t)clamp_u32(30u + (retry_permil - 400u) / 20u, 30, 55);
    } else if (barren && !loud) {
        c->state = PQ_STATE_QUIET;
        c->severity = 0;
    } else {
        c->state = PQ_STATE_HEALTHY;
        c->severity = 0;
    }
}

void pq_evaluate(const pq_state_table_t *t, const pq_context_t *ctx, pq_verdict_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->headline = "";
    out->worst = PQ_STATE_UNKNOWN;
    if (!t || !ctx) {
        return;
    }
    out->ceiling = pq_ceiling(ctx);
    if (ctx->dwell_permil < 500) {
        out->notes |= PQ_NOTE_THIN;
    }

    /* Work on a local copy so the table itself stays const to the caller. */
    pq_channel_t local[PQ_MAX_CHANNELS + 1];
    memcpy(local, t->ch, sizeof(local));

    uint32_t frames = 0, retries = 0;
    unsigned n_silent = 0, n_alive = 0;
    uint8_t silent_channel = 0;
    uint8_t worst_sev = 0;
    bool any_floor = false;

    for (unsigned i = 1; i <= PQ_MAX_CHANNELS; i++) {
        if (local[i].in_use) {
            classify(&local[i]);
        }
    }

    /* OVERLAP IS NOT A JAM. 2.4 GHz channels are 22 MHz wide on 5 MHz
     * centres: a channel 10-15 MHz off two busy neighbours hears their
     * preambles and resolves almost none of them, which is exactly the
     * "heard, would not decode" shape DENIAL looks for. On an ordinary
     * 1/6/11 street every in-between channel read as jammed, with advice to
     * walk to the jammer. A barren channel whose near neighbour is decoding
     * plenty is being overheard, not denied. */
    for (unsigned i = 1; i <= PQ_MAX_CHANNELS; i++) {
        pq_channel_t *c = &local[i];
        if (!c->in_use || c->state != PQ_STATE_DENIAL) {
            continue;
        }
        const uint32_t my_secs = c->dwell_ms_total ? c->dwell_ms_total : 1;
        const uint32_t my_fps = (uint32_t)(((uint64_t)c->frames_total * 1000ull) / my_secs);
        for (unsigned j = (i > 4u) ? i - 4u : 1u; j <= i + 4u && j <= PQ_MAX_CHANNELS; j++) {
            const pq_channel_t *n = &local[j];
            if (j == i || !n->in_use || n->state == PQ_STATE_UNKNOWN) {
                continue;
            }
            const uint32_t secs = n->dwell_ms_total ? n->dwell_ms_total : 1;
            const uint32_t fps = (uint32_t)(((uint64_t)n->frames_total * 1000ull) / secs);
            if (fps >= 20u && fps >= 8u * (my_fps ? my_fps : 1u)) {
                c->state = PQ_STATE_DEGRADED;
                c->severity = (uint8_t)(c->severity > 30u ? 30u : c->severity);
                out->notes |= PQ_NOTE_OVERLAP;
                break;
            }
        }
    }

    for (unsigned i = 1; i <= PQ_MAX_CHANNELS; i++) {
        pq_channel_t *c = &local[i];
        if (!c->in_use) {
            continue;
        }
        if (c->floor_n) {
            any_floor = true;
        }
        if (c->state == PQ_STATE_UNKNOWN) {
            continue;
        }
        out->n_graded++;
        if (c->fringe) {
            out->notes |= PQ_NOTE_FRINGE;
        }
        if (c->went_silent) {
            n_silent++;
            if (!silent_channel) {
                silent_channel = c->channel;
            }
        } else if (c->dwell_ms_total &&
                   ((uint64_t)c->frames_total * 1000ull) / c->dwell_ms_total >= 10u) {
            n_alive++; /* still carrying traffic */
        }
        frames += c->frames_total;
        retries += c->retries_total;
        if (c->state == PQ_STATE_DENIAL) {
            out->n_denial++;
        }
        if (c->state == PQ_STATE_CONGESTED) {
            out->n_congested++;
        }
        if (c->severity > worst_sev) {
            worst_sev = c->severity;
            out->worst = c->state;
            out->worst_channel = c->channel;
        }
    }

    if (out->n_graded == 0) {
        out->notes |= PQ_NOTE_FEW;
        out->headline = "Not enough dwells yet to judge the air";
        return;
    }
    if (!any_floor) {
        out->notes |= PQ_NOTE_NOFLOOR;
    }
    /* Summed across every channel, so this wraps sooner than any single one. */
    out->retry_permil =
        (uint16_t)(frames ? (uint32_t)(((uint64_t)retries * 1000ull) / frames) : 0);

    /* If nothing was graded worse than healthy, the worst state may still be
     * QUIET/HEALTHY - report it rather than leaving it UNKNOWN. */
    if (out->worst == PQ_STATE_UNKNOWN) {
        for (unsigned i = 1; i <= PQ_MAX_CHANNELS; i++) {
            if (local[i].in_use && local[i].state != PQ_STATE_UNKNOWN) {
                out->worst = local[i].state;
                out->worst_channel = local[i].channel;
                break;
            }
        }
    }

    /* --- how much of what we heard was broken? -------------------------
     *
     * Against frames + failures, not frames alone: on a badly jammed channel
     * almost nothing decodes, so a ratio against decoded frames would divide
     * by something approaching zero and read as infinite corruption on two
     * bad packets. Against everything HEARD, the number stays a fraction of
     * reality and behaves sensibly at both ends. */
    {
        uint32_t bad = 0, heard = 0;
        for (unsigned i = 1; i <= PQ_MAX_CHANNELS; i++) {
            if (!t->ch[i].in_use) {
                continue;
            }
            bad += t->ch[i].fcs_fail_total;
            heard += t->ch[i].fcs_fail_total + t->ch[i].frames_total;
        }
        out->fcs_fail_total = bad;
        out->broken_permil =
            heard ? (uint16_t)(((uint64_t)bad * 1000ull) / heard) : 0u;
    }

    uint32_t score = worst_sev;

    /* --- THE BAND WENT SILENT: see PQ_NOTE_WENT_SILENT ------------------
     *
     * Two or more channels that were carrying traffic have given nothing
     * for three visits running, and nothing else in view is still carrying
     * any. Said as DEGRADED and held below the denial line: this radio
     * cannot see the noise, only that everything stopped together. */
    if (n_silent >= 2u && n_alive == 0u && score < PQ_SCORE_WENT_SILENT) {
        score = PQ_SCORE_WENT_SILENT;
        out->worst = PQ_STATE_DEGRADED;
        out->worst_channel = silent_channel;
        out->families |= PQ_FAM_SPREAD;
        out->notes |= PQ_NOTE_WENT_SILENT;
    }

    /* --- families ------------------------------------------------------ */
    if (out->n_denial) {
        out->families |= PQ_FAM_ENERGY;
    }
    if (out->retry_permil >= 350) {
        out->families |= PQ_FAM_RETRIES;
        score += clamp_u32((out->retry_permil - 350u) / 25u, 0, 14);
    }
    /* --- BROKEN: frames arrived and would not resolve -------------------
     *
     * The one family here that is not an inference from absence. Needs a real
     * sample as well as a ratio: three corrupt frames out of five is a
     * fraction, not a finding, and the ordinary background of a busy channel
     * already carries some corruption. */
    if (out->broken_permil >= 250u && out->fcs_fail_total >= 40u) {
        out->families |= PQ_FAM_BROKEN;
        score += clamp_u32((out->broken_permil - 250u) / 30u, 0, 18);
    }

    if (out->n_denial >= 3) {
        /* A jammer usually covers a band, not one channel. A single bad
         * channel is far more likely to be one noisy device. */
        out->families |= PQ_FAM_SPREAD;
        score += 10;
    } else if (out->n_denial == 1) {
        out->notes |= PQ_NOTE_NARROW;
    }

    /* --- honesty caps --------------------------------------------------- */

    /* THE cap. Energy alone is a microwave oven, a video sender, a neighbour's
     * outdoor bridge. DENIAL is only claimable when the senders are visibly
     * suffering too, or when it spans the band. One family is a strong hint
     * and is reported as DEGRADED-grade suspicion, never as denial. */
    /* Energy plus corruption is no longer energy alone: a microwave oven
     * raises the floor, but the frames underneath it still decode. Power that
     * SHATTERS traffic is a different observation, and it is the one this
     * engine was missing. */
    const bool energy_only = (out->families == PQ_FAM_ENERGY);
    if (energy_only && score > 62) {
        score = 62;
    }
    if (out->families == 0 && score > 45) {
        score = 45;
    }

    /* A single suspicious channel could be one piece of equipment. Real denial
     * is rarely that tidy. */
    if ((out->notes & PQ_NOTE_NARROW) && score > 74) {
        score = 74;
    }

    /* Hopping cannot tell "no frames" from "not listening". */
    if ((out->notes & PQ_NOTE_THIN) && score > 66) {
        score = 66;
    }

    score = clamp_u32(score, 0, 100);
    out->raw_score = (uint8_t)score;
    if (score > out->ceiling) {
        score = out->ceiling;
    }
    out->score = (uint8_t)score;

    /* Downgrade the reported state if the caps stopped us short of claiming
     * denial - the word and the number must never disagree. */
    if (out->worst == PQ_STATE_DENIAL && out->score < 70) {
        out->worst = PQ_STATE_DEGRADED;
    }

    switch (out->worst) {
    case PQ_STATE_DENIAL:
        out->headline = "The band is loud and nothing is decoding: this is what a jam looks like";
        break;
    case PQ_STATE_DEGRADED:
        out->headline = (out->notes & PQ_NOTE_WENT_SILENT)
                            ? "Everything on the air here stopped at once: the router is off, "
                              "or noise is drowning the band"
                        : energy_only
                            ? "Energy here that will not decode: could be a device, not an attack"
                            : "Frames are suffering; the cause is not established";
        break;
    case PQ_STATE_CONGESTED:
        out->headline = "Busy, and working: a loud building rather than a problem";
        break;
    case PQ_STATE_QUIET:
        out->headline = (out->notes & PQ_NOTE_FRINGE)
                            ? "Only faint signals here, breaking up with distance"
                            : "Very little here: quiet air, or a radio hearing nothing";
        break;
    case PQ_STATE_HEALTHY:
    default:
        out->headline = "Energy and traffic in proportion on what was visited";
        break;
    }
}

const char *pq_state_name(pq_state_t s)
{
    switch (s) {
    case PQ_STATE_UNKNOWN:   return "UNKNOWN";
    case PQ_STATE_QUIET:     return "QUIET";
    case PQ_STATE_HEALTHY:   return "HEALTHY";
    case PQ_STATE_CONGESTED: return "CONGESTED";
    case PQ_STATE_DEGRADED:  return "DEGRADED";
    case PQ_STATE_DENIAL:    return "DENIAL";
    default:                 return "?";
    }
}

const char *pq_state_advice(pq_state_t s)
{
    switch (s) {
    case PQ_STATE_UNKNOWN:
        return "Not enough visits to this channel to say anything. Camp on it "
               "if you want an answer about it specifically.";
    case PQ_STATE_QUIET:
        return "Almost nothing is arriving and the air is not loud. That is an "
               "empty channel, or a receiver that is not hearing. Check the "
               "other channels read differently before trusting it.";
    case PQ_STATE_HEALTHY:
        return "Energy and decoded traffic are in proportion. Normal air, on "
               "the channels actually visited in the last few seconds.";
    case PQ_STATE_CONGESTED:
        return "Loud AND productive: a busy building, not an attack. Users "
               "will feel this as slowness. The fix is capacity and channel "
               "planning, not a security response.";
    case PQ_STATE_DEGRADED:
        return "Traffic is suffering here. Common innocent causes first: a "
               "microwave oven, a video sender, a neighbour's outdoor bridge, "
               "a failing radio. Camp on the channel to raise confidence, and "
               "use Locate to walk toward whatever is loudest.";
    case PQ_STATE_DENIAL:
        return "The band is full of power that will not resolve into frames, "
               "and the senders are suffering with it. That is the shape of "
               "jamming. Treat it as a physical problem: it has a location and "
               "somebody has to walk to it. Capture a report now: this is a "
               "condition that stops the moment the source is switched off.";
    default:
        return "";
    }
}

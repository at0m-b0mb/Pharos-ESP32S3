/* Pharos - the deauthentication watch engine (v2). See pharos_watch.h for
 * the design and for why v1 was replaced rather than tuned. */
#include "pharos_watch.h"

#include <string.h>

/* ---- small helpers -------------------------------------------------- */

static bool mac_eq(const uint8_t *a, const uint8_t *b)
{
    return memcmp(a, b, 6) == 0;
}

static bool mac_is_broadcast(const uint8_t *a)
{
    return a[0] == 0xFF && a[1] == 0xFF && a[2] == 0xFF &&
           a[3] == 0xFF && a[4] == 0xFF && a[5] == 0xFF;
}

static bool mac_is_zero(const uint8_t *a)
{
    for (int i = 0; i < 6; i++) {
        if (a[i]) {
            return false;
        }
    }
    return true;
}

static uint32_t clamp_u32(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static int32_t iabs32(int32_t v) { return v < 0 ? -v : v; }

/* Piecewise-linear ramp over an ascending xs[] table. */
static uint32_t interp(uint32_t x, const uint32_t *xs, const uint32_t *ys, unsigned n)
{
    if (x <= xs[0]) {
        return ys[0];
    }
    for (unsigned i = 1; i < n; i++) {
        if (x <= xs[i]) {
            const uint32_t span = xs[i] - xs[i - 1];
            const uint32_t rise = ys[i] - ys[i - 1];
            return ys[i - 1] + (span ? ((x - xs[i - 1]) * rise) / span : 0);
        }
    }
    return ys[n - 1];
}

/* ---- 802.11 sequence arithmetic -------------------------------------
 *
 * The counter is 12 bits and wraps. ahead(a, b) is how far b sits in front of
 * a going forwards, 0..4095; a value above 2048 is more sensibly read as b
 * sitting BEHIND a. Everything below works in this space so that a wrap is
 * never mistaken for a jump. */
static uint16_t seq_ahead(uint16_t a, uint16_t b)
{
    return (uint16_t)((b - a) & 0x0FFFu);
}

/* Could a transmitter whose counter was at `base` legitimately have reached
 * `value` after advancing at most `bound` steps?
 *
 * The test is ORDER, not gap size. Frames this receiver never heard widen the
 * gap between what we saw and what the transmitter actually sent - so a large
 * forward gap proves nothing and is not treated as evidence. What missed
 * frames can never do is make the counter go BACKWARDS. That asymmetry is the
 * whole test, and it is why this does not inherit the false-positive rate that
 * threshold-on-gap-size schemes are documented to have.
 *
 * `bound` must stay well clear of a full wrap or the question is meaningless:
 * once a transmitter could plausibly have advanced 4096 steps, every value is
 * reachable and the caller must not ask. */
static bool seq_plausible(uint16_t base, uint16_t value, uint32_t bound)
{
    if (bound >= 3000u) {
        return true; /* uninformative: refuse to draw a conclusion */
    }
    return (uint32_t)seq_ahead(base, value) <= bound;
}

/* ---- AP table ------------------------------------------------------- */

static pw_ap_t *ap_lookup(const pw_engine_t *e, const uint8_t *bssid)
{
    for (unsigned i = 0; i < PW_MAX_AP; i++) {
        if (e->aps[i].in_use && mac_eq(e->aps[i].bssid, bssid)) {
            return (pw_ap_t *)&e->aps[i];
        }
    }
    return NULL;
}

/* An access point this receiver has actually heard introduce itself. */
static const pw_ap_t *ap_known(const pw_engine_t *e, const uint8_t *bssid)
{
    const pw_ap_t *ap = ap_lookup(e, bssid);
    return (ap && ap->beacons > 0) ? ap : NULL;
}

/* ---- networks a disconnect has named lately: see PW_MAX_NAMED --------- */

static bool named_lately(const pw_engine_t *e, const uint8_t *addr, uint64_t t_us)
{
    for (unsigned i = 0; i < PW_MAX_NAMED; i++) {
        const pw_named_t *n = &e->named[i];
        if (n->last_us && mac_eq(n->addr, addr)) {
            return t_us < n->last_us ||
                   (t_us - n->last_us) < (uint64_t)PW_WINDOW_SLOTS * 1000000ull;
        }
    }
    return false;
}

static void named_note(pw_engine_t *e, const uint8_t *addr, uint64_t t_us)
{
    if (mac_is_zero(addr) || mac_is_broadcast(addr)) {
        return;
    }
    pw_named_t *at = &e->named[0];
    for (unsigned i = 0; i < PW_MAX_NAMED; i++) {
        pw_named_t *n = &e->named[i];
        if (n->last_us && mac_eq(n->addr, addr)) {
            at = n;
            break;
        }
        if (n->last_us < at->last_us) {
            at = n; /* an empty place, or the one named longest ago */
        }
    }
    memcpy(at->addr, addr, 6);
    at->last_us = t_us ? t_us : 1u;
}

static pw_ap_t *ap_admit(pw_engine_t *e, const uint8_t *bssid, uint64_t t_us)
{
    pw_ap_t *slot = ap_lookup(e, bssid);
    if (slot) {
        return slot;
    }
    for (unsigned i = 0; i < PW_MAX_AP; i++) {
        if (!e->aps[i].in_use) {
            slot = &e->aps[i];
            break;
        }
    }
    if (!slot) {
        /* Evict the least recently heard - of the ones nobody is being
         * disconnected in the name of. Losing an AP weakens every forgery
         * test for that BSSID, which is why the count is surfaced rather
         * than swallowed, and why the rows those tests are being run on
         * right now are the last to go: see PW_MAX_NAMED. */
        pw_ap_t *oldest = NULL, *oldest_named = NULL;
        for (unsigned i = 0; i < PW_MAX_AP; i++) {
            pw_ap_t *a = &e->aps[i];
            pw_ap_t **which = named_lately(e, a->bssid, t_us) ? &oldest_named : &oldest;
            if (!*which || a->last_beacon_us < (*which)->last_beacon_us) {
                *which = a;
            }
        }
        slot = oldest ? oldest : oldest_named;
        e->evicted_aps++;
    }
    memset(slot, 0, sizeof(*slot));
    memcpy(slot->bssid, bssid, 6);
    slot->in_use = true;
    slot->last_beacon_us = t_us;
    return slot;
}

/* ---- per-second slots ----------------------------------------------- */

static pw_slot_t *slot_for(pw_engine_t *e, uint32_t sec)
{
    pw_slot_t *s = &e->slots[sec % PW_WINDOW_SLOTS];
    if (s->sec != sec) {
        s->sec = sec;
        s->disconnects = 0;
        s->rejoins = 0;
    }
    return s;
}

/* ---- ingest --------------------------------------------------------- */

void pw_reset(pw_engine_t *e)
{
    if (e) {
        memset(e, 0, sizeof(*e));
    }
}

/* The AP's counter rate, in steps per second, held as a decaying peak. A peak
 * rather than a mean because it is used to build an upper bound: an access
 * point that was briefly busy can still be briefly busy again. */
static void ap_note_seq_rate(pw_ap_t *ap, uint16_t new_seq, uint64_t t_us)
{
    if (ap->beacons < 1 || ap->last_beacon_us == 0 || t_us <= ap->last_beacon_us) {
        return;
    }
    const uint32_t dt_ms = (uint32_t)((t_us - ap->last_beacon_us) / 1000ull);
    if (dt_ms < 10u || dt_ms > 5000u) {
        return; /* too short to measure, or too long to attribute */
    }
    const uint16_t adv = seq_ahead(ap->last_beacon_seq, new_seq);
    if (adv > 2048u) {
        return; /* the AP's own counter went backwards: not a rate sample */
    }
    uint32_t per_s = ((uint32_t)adv * 1000u) / dt_ms;
    if (per_s > 4000u) {
        per_s = 4000u;
    }
    /* Peak-hold with a slow decay. A peak rather than a mean because this feeds
     * an UPPER bound: an access point that was busy a moment ago can be busy
     * again, and a bound that tracked the mean would accuse it of forgery the
     * next time it had traffic to carry.
     *
     * THE RISE IS SLEW-LIMITED, AND THAT IS A DETECTION-SUPPRESSION FIX.
     *
     * Both numbers here come from two frames the SENDER emits, and the AP slot
     * is keyed on BSSID alone - so somebody wearing the victim's BSSID feeds
     * this directly. A single pair let one sample set the peak outright:
     * advancing the counter 400 steps across a 100 ms gap, an ordinary beacon
     * interval, reads as 4000 a second and pins the peak at its ceiling.
     *
     * ap_seq_bound() multiplies that peak, and seq_plausible() REFUSES TO
     * CONCLUDE ANYTHING once the bound reaches 3000 - which it then does after
     * 182 ms. Both halves of the order test are gated on that call, so the
     * strongest accusation this lens can make went silent, on demand, for the
     * cost of two frames. A detector somebody else can switch off is worse
     * than one that is merely wrong.
     *
     * Letting the peak rise by half again plus a floor means it reflects
     * something sustained across many measured intervals instead of one chosen
     * pair. A genuinely busy access point still gets there, over several
     * samples; a forger cannot get there in two. The decay is untouched. */
    if (per_s > ap->seq_rate_peak) {
        const uint32_t ceiling =
            (uint32_t)ap->seq_rate_peak + (ap->seq_rate_peak / 2u) + 32u;
        ap->seq_rate_peak = (uint16_t)(per_s < ceiling ? per_s : ceiling);
    } else {
        ap->seq_rate_peak = (uint16_t)(ap->seq_rate_peak - ap->seq_rate_peak / 8u);
    }
}

/* A VIOLATION OLDER THAN THE RING CANNOT STILL BE THE PRESENT.
 *
 * Called before either counter is incremented. If the last violation fell
 * outside the window the ring can represent, the run is finished and a new
 * one starts - the same rule the disconnect slots already follow, and the one
 * Rival was fixed for. Without it an AP that was forged against once kept its
 * forgery flag for as long as it stayed in the table. */
static void ap_age_violations(pw_ap_t *ap, uint64_t t_us)
{
    const uint32_t sec = (uint32_t)(t_us / 1000000ull);
    if (ap->viol_sec != 0u &&
        (sec < ap->viol_sec || (sec - ap->viol_sec) >= PW_WINDOW_SLOTS)) {
        ap->seq_back = 0;
        ap->seq_fwd = 0;
    }
    ap->viol_sec = sec;
}

/* Did the bound put the question out of reach? Shared by both halves of the
 * order test so the refusal is recorded wherever it happens. */
static bool seq_unjudgeable(uint32_t bound)
{
    return bound >= 3000u;
}

static uint32_t ap_seq_bound(const pw_ap_t *ap, uint32_t elapsed_ms)
{
    /* Four times the observed peak, plus a fixed allowance so that an idle AP
     * (peak 0) still gets room for the handful of frames it can emit between a
     * beacon and a disconnect. */
    const uint32_t rate = ap->seq_rate_peak;
    return ((rate * elapsed_ms) / 1000u) * 4u + 96u;
}

/* HOW FAR BEHIND THE NEWEST BEACON A RETRY MAY HONESTLY SIT.
 *
 * A retransmission keeps the number its first attempt was given - that is
 * what the retry bit is for - and beacons go out on schedule whatever is
 * being retried. So a disconnect to a client that has gone, first sent just
 * before a beacon, has every later retry "behind a beacon we already heard",
 * and three of those were hard evidence against a healthy access point.
 *
 * The allowance is what the counter can move while one frame is still being
 * retried. The standard's seven attempts, with the contention window
 * doubling to its limit, come to some 50 ms of backoff and airtime: half a
 * beacon interval, so in clean air ONE beacon can fall inside a train.
 * Drivers that try sixteen times, and air busy enough to freeze the backoff,
 * stretch that over a second. Two beacon intervals, then: the two beacons
 * themselves, plus whatever else the access point numbered in that time, at
 * the same four-times-the-peak rate ap_seq_bound() allows it.
 *
 * It is NOT an exemption. The sender writes the retry bit, so a frame that
 * carries it is still judged - only against a counter a few steps older. An
 * injector on its own counter is nowhere near that and gains nothing by
 * setting the bit. */
#define PW_RETRY_TRAIN_MS 205u /* two beacon intervals of 102.4 ms */

static uint32_t ap_retry_slack(const pw_ap_t *ap)
{
    const uint32_t rate = ap->seq_rate_peak;
    return ((rate * PW_RETRY_TRAIN_MS) / 1000u) * 4u + 2u;
}

/* DID THIS CLIENT JUST COME BACK? See pw_back_t.
 *
 * Asked as the frame arrives, of the disconnects heard in the three seconds
 * before it, because that is when the ring still holds them: a flood that
 * overruns the ring keeps its most recent frames, and those are the ones a
 * rejoin follows.
 *
 * It came back if it was TOLD to go - a disconnect addressed to it, or to
 * everybody on the network it is now joining - or if a goodbye was sent in
 * its name to the network it is now joining (the other half of a two-way
 * flood, and all of a one-way one aimed at the access point). A goodbye
 * followed by a join somewhere ELSE is a phone roaming, and is not this. */
static void note_if_back(pw_engine_t *e, const pharos_ev_dot11_t *f, uint64_t t_us)
{
    /* The access point's answer names the client as its destination. */
    const uint8_t *sta = mac_eq(f->a2, f->a3) ? f->a1 : f->a2;
    const uint8_t *net = f->a3;
    for (unsigned i = 0; i < e->hit_count; i++) {
        const pw_hit_t *h =
            &e->hits[(unsigned)((e->hit_head + PW_MAX_HITS - 1 - i) % PW_MAX_HITS)];
        if (h->t_us > t_us) {
            continue;
        }
        if ((t_us - h->t_us) > PW_BACK_WITHIN_US) {
            break; /* the ring is time-ordered */
        }
        const uint8_t *told_by = NULL;
        if (mac_eq(h->dst, sta) || (mac_is_broadcast(h->dst) && mac_eq(h->src, net))) {
            told_by = h->src;
        } else if (mac_eq(h->src, sta) && mac_eq(h->dst, net)) {
            told_by = h->dst;
        }
        if (told_by) {
            pw_back_t *b = &e->back[e->back_head];
            b->t_us = t_us;
            memcpy(b->told_by, told_by, 6);
            e->back_head = (uint8_t)((e->back_head + 1u) % PW_MAX_BACK);
            if (e->back_count < PW_MAX_BACK) {
                e->back_count++;
            }
            return;
        }
    }
}

void pw_observe(pw_engine_t *e, const pharos_ev_dot11_t *f, uint64_t t_us)
{
    if (!e || !f || f->type != PHAROS_FT_MGMT) {
        return;
    }
    if (e->total_frames == 0) {
        e->first_us = t_us;
    }
    e->total_frames++;
    e->last_us = t_us;

    const uint32_t sec = (uint32_t)(t_us / 1000000ull);

    /* --- beacons and probe responses: this is how we learn who is real --- */
    if (f->subtype == PHAROS_ST_BEACON || f->subtype == PHAROS_ST_PROBE_RESP) {
        if (mac_is_zero(f->a2) || mac_is_broadcast(f->a2)) {
            return;
        }
        pw_ap_t *ap = ap_admit(e, f->a2, t_us);

        /* THE FORWARD HALF OF THE ORDER TEST.
         *
         * If disconnect frames claiming this BSSID arrived since its last
         * beacon, the AP's counter must by now have caught up with the
         * furthest of them - it is the same counter. A beacon that arrives
         * BEHIND a disconnect we already attributed to this AP means the
         * disconnect was never on this counter at all. */
        if (ap->pending_valid && ap->beacons > 0) {
            const uint32_t elapsed_ms =
                (uint32_t)((t_us - ap->last_beacon_us) / 1000ull);
            const uint32_t bound = ap_seq_bound(ap, elapsed_ms);
            if (seq_unjudgeable(bound)) {
                ap->unjudged_sec = (uint32_t)(t_us / 1000000ull);
            }
            if (!seq_plausible(ap->pending_seq, f->seq, bound) &&
                seq_ahead(ap->pending_seq, f->seq) > 2048u) {
                ap_age_violations(ap, t_us);
                if (ap->seq_fwd < 0xFFFFu) {
                    ap->seq_fwd++;
                }
            }
        }
        ap->pending_valid = false;

        ap_note_seq_rate(ap, f->seq, t_us);

        /* The network's OWN channel, from its DS element, when the frame
         * carried one: a beacon is heard two channels away, and a lock-on
         * at the receiver's channel landed beside the attack, not on it. */
        ap->channel = f->ap_channel ? f->ap_channel : f->channel;
        ap->last_beacon_us = t_us;
        ap->last_beacon_seq = f->seq;
        ap->rsn_flags |= f->rsn_flags;
        if (f->ssid_len && ap->ssid_len == 0) {
            const uint8_t n = f->ssid_len > PHAROS_EV_SSID_MAX
                                  ? PHAROS_EV_SSID_MAX : f->ssid_len;
            memcpy(ap->ssid, f->ssid, n);
            ap->ssid_len = n;
        }

        /* Level, and how much it normally moves. The deviation matters as much
         * as the mean: a flat threshold calls a fading distant AP a forgery
         * and lets a stable near one off. Both in quarter-dBm. */
        const int16_t sample_x4 = (int16_t)((int16_t)f->rssi * 4);
        if (ap->beacons == 0) {
            ap->rssi_ewma_x4 = sample_x4;
            ap->rssi_dev_x4 = 0;
        } else {
            const int16_t err = (int16_t)(sample_x4 - ap->rssi_ewma_x4);
            ap->rssi_ewma_x4 = (int16_t)(ap->rssi_ewma_x4 + err / 4);
            const int16_t aerr = (int16_t)(err < 0 ? -err : err);
            ap->rssi_dev_x4 = (int16_t)(ap->rssi_dev_x4 + (aerr - ap->rssi_dev_x4) / 4);
        }
        if (ap->beacons < 0xFFFFu) {
            ap->beacons++;
        }
        return;
    }

    /* --- the rejoin stampede: did anybody actually get knocked off? ---- */
    if (f->subtype == PHAROS_ST_AUTH || f->subtype == PHAROS_ST_ASSOC_REQ ||
        f->subtype == PHAROS_ST_REASSOC_REQ) {
        slot_for(e, sec)->rejoins++;
        note_if_back(e, f, t_us);
        return;
    }

    if (f->subtype != PHAROS_ST_DEAUTH && f->subtype != PHAROS_ST_DISASSOC) {
        return;
    }

    /* --- a disconnect frame -------------------------------------------- */

    /* Counted in per-second slots rather than by walking the hit ring, so a
     * flood large enough to overflow the ring still produces a truthful rate.
     * The ring only ever answers "what shape". */
    {
        slot_for(e, sec)->disconnects++;
    }
    e->hit_total++;

    /* Whichever network this names keeps its row while it is being named:
     * the frame's BSSID, and either end that is a network we know. */
    named_note(e, f->a3, t_us);
    if (!mac_eq(f->a2, f->a3) && ap_lookup(e, f->a2)) {
        named_note(e, f->a2, t_us);
    }
    if (!mac_eq(f->a1, f->a3) && ap_lookup(e, f->a1)) {
        named_note(e, f->a1, t_us);
    }

    /* THE BACKWARD HALF OF THE ORDER TEST. A frame claiming this BSSID whose
     * counter sits behind a beacon we already heard from it did not come from
     * that transmitter. Guarded by ap_seq_bound so a busy AP - whose counter
     * runs fast on data frames we never see - is never accused.
     *
     * BEHIND, AND ONLY BEHIND. "Not within the bound ahead of the beacon" is
     * true of a frame far ahead of it too, and that is not a contradiction:
     * the access point was busier than its beacons let on. Whether a frame
     * that far ahead was its own is the forward half's question, and the
     * next beacon answers it - caught up, or behind a frame it supposedly
     * sent. */
    pw_ap_t *claimed = ap_lookup(e, f->a2);
    if (claimed && claimed->beacons >= 2 && t_us > claimed->last_beacon_us) {
        const uint32_t elapsed_ms =
            (uint32_t)((t_us - claimed->last_beacon_us) / 1000ull);
        const uint32_t bound = ap_seq_bound(claimed, elapsed_ms);
        if (seq_unjudgeable(bound)) {
            claimed->unjudged_sec = (uint32_t)(t_us / 1000000ull);
        }
        bool out_of_order =
            !seq_plausible(claimed->last_beacon_seq, f->seq, bound) &&
            seq_ahead(claimed->last_beacon_seq, f->seq) > 2048u;
        if (out_of_order && (f->flags & PHAROS_DOT11_F_RETRY) &&
            (uint32_t)seq_ahead(f->seq, claimed->last_beacon_seq) <=
                ap_retry_slack(claimed)) {
            out_of_order = false; /* a retry, first sent a beacon or two ago */
        }
        if (out_of_order) {
            ap_age_violations(claimed, t_us);
            if (claimed->seq_back < 0xFFFFu) {
                claimed->seq_back++;
            }
        }
        /* Remember the furthest-ahead claim for the forward half above. */
        if (!claimed->pending_valid ||
            seq_ahead(claimed->pending_seq, f->seq) < 2048u) {
            claimed->pending_seq = f->seq;
            claimed->pending_valid = true;
        }
    }

    e->last_hostile_us = t_us;
    pw_hit_t *h = &e->hits[e->hit_head];
    h->t_us = t_us;
    memcpy(h->src, f->a2, 6);
    memcpy(h->dst, f->a1, 6);
    h->reason = f->reason_or_status;
    h->seq = f->seq;
    h->rssi = f->rssi;
    h->channel = f->channel;
    h->flags = f->flags;
    /* Addressed to the network it names, by somebody else: a station
     * speaking to its access point. See PW_HIT_TO_BSSID. */
    h->form = (mac_eq(f->a3, f->a1) && !mac_eq(f->a3, f->a2) &&
               !mac_is_broadcast(f->a1))
                  ? PW_HIT_TO_BSSID : 0u;

    e->hit_head = (uint16_t)((e->hit_head + 1) % PW_MAX_HITS);
    if (e->hit_count < PW_MAX_HITS) {
        e->hit_count++;
    }
}

/* ---- ceiling -------------------------------------------------------- */

uint8_t pw_ceiling(const pw_context_t *ctx)
{
    const uint32_t dwell = clamp_u32(ctx ? ctx->dwell_permil : 1000, 1, 1000);
    const uint32_t yield = clamp_u32(ctx ? ctx->bus_yield_permil : 1000, 1, 1000);

    /* 58 when the channel is barely visited, 96 when camped. Nothing this
     * device observes earns more than 96: one antenna, one receiver, and no
     * way to rule out a transmitter it simply did not hear. */
    uint32_t c = 58u + (38u * dwell) / 1000u;

    uint32_t pen = (yield >= 900u) ? 0u : (900u - yield) / 40u;
    if (pen > 15u) {
        pen = 15u;
    }
    c = (c > pen) ? c - pen : 0u;
    return (uint8_t)clamp_u32(c, 45u, PW_CEILING_MAX);
}

static pw_band_t band_of(uint8_t score)
{
    if (score >= 75) return PW_BAND_LIKELY;
    if (score >= 60) return PW_BAND_SUSPICIOUS;
    if (score >= 40) return PW_BAND_ELEVATED;
    if (score >= 20) return PW_BAND_BACKGROUND;
    return PW_BAND_QUIET;
}

/* ---- pressure channel ------------------------------------------------ */

uint8_t pw_pressure_channel(const pw_engine_t *e, uint64_t now_us,
                            uint32_t window_ms)
{
    if (!e || e->hit_count == 0) {
        return 0;
    }
    const uint64_t window_us = (uint64_t)(window_ms ? window_ms : 10000u) * 1000ull;
    const uint64_t start_us = (now_us > window_us) ? (now_us - window_us) : 0ull;

    uint16_t per_chan[PW_MAX_AP > 15 ? 15 : 15] = { 0 };
    for (unsigned i = 0; i < e->hit_count; i++) {
        const unsigned idx =
            (unsigned)((e->hit_head + PW_MAX_HITS - 1 - i) % PW_MAX_HITS);
        const pw_hit_t *h = &e->hits[idx];
        if (h->t_us < start_us) {
            break;
        }
        if (h->channel >= 1 && h->channel <= 14) {
            per_chan[h->channel]++;
        }
    }
    uint8_t best = 0;
    uint16_t best_n = 0;
    for (uint8_t c = 1; c <= 14; c++) {
        if (per_chan[c] > best_n) {
            best_n = per_chan[c];
            best = c;
        }
    }
    return best_n ? best : 0;
}

void pw_history(const pw_engine_t *e, uint64_t now_us,
                uint16_t out[PW_WINDOW_SLOTS])
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(uint16_t) * PW_WINDOW_SLOTS);
    if (!e) {
        return;
    }
    const uint32_t now_sec = (uint32_t)(now_us / 1000000ull);
    for (unsigned i = 0; i < PW_WINDOW_SLOTS; i++) {
        /* out[0] is the oldest second in the window, out[n-1] is now. A slot
         * whose stamp does not match the second it would represent was never
         * written in this window and is genuinely zero, not missing. */
        const uint32_t want = now_sec + 1u + i - PW_WINDOW_SLOTS;
        if (want > now_sec) {
            continue; /* the device has not been up this long */
        }
        const pw_slot_t *s = &e->slots[want % PW_WINDOW_SLOTS];
        if (s->sec == want) {
            out[i] = (uint16_t)(s->disconnects > 0xFFFFu ? 0xFFFFu : s->disconnects);
        }
    }
}

/* ---- scoring -------------------------------------------------------- */

/* IS THIS A DISCONNECT THAT IS SENT IN THE CLEAR ON EVERY NETWORK?
 *
 * Management frame protection needs a key, and some disconnects are about
 * there not being one. Reasons 6 and 7 ("class 2/3 frame from a station that
 * is not authenticated / associated") go to a station the access point has
 * no key for: a WPA3 router answering a phone's stale association. And a join
 * that fails BEFORE the keys exist ends the same way: the access point gives
 * up on the handshake (15), on 802.1X (23), or drops the half-made
 * association with the code it falls back to when it has no better one (2).
 * One device with an old password made a healthy router that requires
 * protection produce an "impossible" frame every few seconds.
 *
 * Only a UNICAST one. A broadcast disconnect has no such excuse - the group
 * key protects it - so the caller never asks this about one. */
static bool reason_needs_no_key(uint16_t reason)
{
    return reason == 2u || reason == 6u || reason == 7u || reason == 15u ||
           reason == 23u;
}

/* What one transmitter's disconnects look like inside the window. */
typedef struct {
    uint32_t hits;
    int32_t rssi_sum;
    uint32_t unprotected;
    uint32_t unexcused;  /* ...of those, the ones a key should have covered */
    uint32_t nonretry;
    uint32_t as_network; /* frames NOT in the station-to-access-point form */
    unsigned n_seqs;     /* distinct sequence values, retries left out     */
} pw_tally_t;

static void tally_source(const pw_engine_t *e, uint64_t start_us,
                         const uint8_t *src, pw_tally_t *t)
{
    uint16_t seqs[16];
    memset(t, 0, sizeof(*t));
    for (unsigned i = 0; i < e->hit_count; i++) {
        const unsigned idx =
            (unsigned)((e->hit_head + PW_MAX_HITS - 1 - i) % PW_MAX_HITS);
        const pw_hit_t *h = &e->hits[idx];
        if (h->t_us < start_us) break;
        if (!mac_eq(h->src, src)) continue;
        t->hits++;
        t->rssi_sum += h->rssi;
        if (!(h->form & PW_HIT_TO_BSSID)) {
            t->as_network++;
        }
        /* PROTECTED, OR CARRYING THE PROOF THAT IT IS.
         *
         * 802.11w encrypts unicast robust management frames (Protected
         * bit set) but protects GROUP-ADDRESSED ones with BIP: integrity
         * only, no encryption, Protected bit deliberately 0, and the
         * protection appended as a Management MIC element. Counting the
         * clear bit alone made every honest broadcast deauth from an
         * 802.11w network look impossible - and this counter feeds
         * PW_FORGE_MFP_PROOF, the one finding this engine calls a
         * contradiction rather than an estimate. */
        if (!(h->flags & PHAROS_DOT11_F_PROTECTED) &&
            !(h->flags & PHAROS_DOT11_F_MFP_SEEN)) {
            t->unprotected++;
            /* THE EXCUSE BELONGS TO THE FRAME THAT HAS IT. This was judged
             * on the commonest reason in the whole sample, and only when
             * four frames in five shared it: so the same three failed joins
             * stopped being excused the moment anything else on the network
             * - a protected goodbye, a different reason - disconnected in
             * the same window, and a flood needed only one reason code to
             * excuse every frame in it, including the ones that had none. */
            if (mac_is_broadcast(h->dst) || !reason_needs_no_key(h->reason)) {
                t->unexcused++;
            }
        }
        /* RETRANSMISSIONS REUSE THE SEQUENCE NUMBER. That is not a
         * forgery, it is 802.11 working: a frame the sender did not get
         * acked is sent again with the retry bit set and the SAME counter
         * value, precisely so the receiver can discard the duplicate.
         *
         * Counting them made an access point retrying one disconnect look
         * exactly like a tool blasting a hand-built frame - and it did,
         * on the first real air this engine ever saw: ambient traffic read
         * SUSPICIOUS with SEQ_FROZEN lit. Retries are excluded from the
         * distinct-value tally for that reason. */
        if (h->flags & PHAROS_DOT11_F_RETRY) {
            continue;
        }
        t->nonretry++;
        bool seen = false;
        for (unsigned q = 0; q < t->n_seqs; q++) {
            if (seqs[q] == h->seq) { seen = true; break; }
        }
        if (!seen && t->n_seqs < 16) {
            seqs[t->n_seqs++] = h->seq;
        }
    }
}

/* THE ACCESS POINT A STATION'S DISCONNECTS ARE ABOUT.
 *
 * Who a disconnect claims to be from is only half of what it says. The
 * other half is who it is addressed to, and when the sender is a station
 * that is its access point: either one this receiver has heard beacon, or
 * the one the frame itself names as its BSSID. */
static bool station_peer(const pw_engine_t *e, uint64_t start_us,
                         const uint8_t *src, uint8_t peer[6])
{
    const uint8_t *tried = NULL;
    for (unsigned i = 0; i < e->hit_count; i++) {
        const unsigned idx =
            (unsigned)((e->hit_head + PW_MAX_HITS - 1 - i) % PW_MAX_HITS);
        const pw_hit_t *h = &e->hits[idx];
        if (h->t_us < start_us) break;
        if (!mac_eq(h->src, src) || mac_is_broadcast(h->dst)) continue;
        if (tried && mac_eq(tried, h->dst)) continue; /* asked a moment ago */
        tried = h->dst;
        if ((h->form & PW_HIT_TO_BSSID) || ap_known(e, h->dst)) {
            memcpy(peer, h->dst, 6);
            return true;
        }
    }
    return false;
}

/* THE WINDOW BEING JUDGED, and how much of it was really heard. Worked out
 * once, and shared by every question below. */
typedef struct {
    const pw_engine_t *e;
    uint64_t now_us;
    uint64_t start_us;  /* the oldest moment that still counts        */
    uint32_t window_ms;
    uint32_t win_s;     /* the same window, in whole one-second slots */
    uint32_t now_sec;
    uint32_t dwell;     /* per mille of it spent on this channel      */
    uint32_t yield;     /* per mille of the frames the bus kept       */
} pw_window_t;

static pw_window_t window_open(const pw_engine_t *e, uint64_t now_us,
                               const pw_context_t *ctx)
{
    pw_window_t w = { .e = e, .now_us = now_us };

    w.window_ms = ctx->window_ms ? ctx->window_ms : 10000u;
    if (w.window_ms > PW_WINDOW_SLOTS * 1000u) {
        w.window_ms = PW_WINDOW_SLOTS * 1000u;
    }
    const uint64_t window_us = (uint64_t)w.window_ms * 1000ull;
    w.start_us = (now_us > window_us) ? (now_us - window_us) : 0ull;

    w.now_sec = (uint32_t)(now_us / 1000000ull);
    w.win_s = (w.window_ms + 999u) / 1000u;
    if (w.win_s == 0) w.win_s = 1;
    if (w.win_s > PW_WINDOW_SLOTS) w.win_s = PW_WINDOW_SLOTS;

    w.dwell = clamp_u32(ctx->dwell_permil, 1, 1000);
    w.yield = clamp_u32(ctx->bus_yield_permil, 1, 1000);
    return w;
}

static bool in_window(const pw_window_t *w, const pw_slot_t *s)
{
    return s->sec <= w->now_sec && (w->now_sec - s->sec) < w->win_s;
}

/* How many, from the per-second slots: the totals stay true however large the
 * flood, because nothing here depends on the hit ring. */
static void count_seconds(const pw_window_t *w, pw_verdict_t *out)
{
    for (unsigned i = 0; i < PW_WINDOW_SLOTS; i++) {
        const pw_slot_t *s = &w->e->slots[i];
        if (!in_window(w, s)) continue;
        out->observed += s->disconnects;
        out->rejoins += s->rejoins;
        if (s->disconnects > out->peak_second) {
            out->peak_second = s->disconnects;
        }
    }
}

/* Burst shape: the longest run of consecutive disconnects aimed at one
 * destination inside half a second. Every deauth tool emits in tight runs
 * (aireplay-ng defaults to 64 per burst); an access point disconnecting a
 * client that timed out sends one or two.
 *
 * AND A DIRECTED FLOOD IS SENT BOTH WAYS. Aimed at one client, the same
 * tools alternate: a frame to the client in the access point's name,
 * then one to the access point in the client's. The destination changes
 * on every frame and the two radios being spoken for do not, so sixty-
 * four pairs read as a run of one.
 *
 * A frame going back the other way between the same two radios therefore
 * does not END a run. It does not lengthen it either: each direction is
 * counted on its own and the run is the longer of the two, so a goodbye
 * and the answer to it are still two short runs and not one long one. */
typedef struct {
    uint8_t dst[6];
    uint8_t src[6];
    uint32_t len;  /* frames this way                 */
    uint32_t back; /* frames the other way            */
    uint32_t best; /* the longest of either, so far   */
    uint64_t last_us;
    bool open;
} pw_run_t;

static void run_add(pw_run_t *r, const pw_hit_t *h)
{
    /* Walking backwards in time, so a "run" is contiguous here too. */
    const bool near = r->open && (r->last_us - h->t_us) <= 500000ull;
    if (near && mac_eq(r->dst, h->dst)) {
        r->len++;
    } else if (near && mac_eq(r->dst, h->src) && mac_eq(r->src, h->dst)) {
        r->back++;
    } else {
        memcpy(r->dst, h->dst, 6);
        memcpy(r->src, h->src, 6);
        r->len = 1;
        r->back = 0;
        r->open = true;
    }
    r->last_us = h->t_us;
    if (r->len > r->best) {
        r->best = r->len;
    }
    if (r->back > r->best) {
        r->best = r->back;
    }
}

/* Add an address to a list of different ones, while there is room. */
static void mac_add(uint8_t list[][6], unsigned *n, unsigned max,
                    const uint8_t *mac)
{
    for (unsigned i = 0; i < *n; i++) {
        if (mac_eq(list[i], mac)) {
            return;
        }
    }
    if (*n < max) {
        memcpy(list[(*n)++], mac, 6);
    }
}

/* The reason codes given, and how often each. */
typedef struct {
    uint16_t code[8];
    uint16_t hits[8];
    unsigned n;
} pw_reasons_t;

static void reason_add(pw_reasons_t *r, uint16_t reason)
{
    for (unsigned i = 0; i < r->n; i++) {
        if (r->code[i] == reason) {
            r->hits[i]++;
            return;
        }
    }
    if (r->n < 8) {
        r->code[r->n] = reason;
        r->hits[r->n] = 1;
        r->n++;
    }
}

static void reason_dominant(const pw_reasons_t *r, pw_verdict_t *out)
{
    uint16_t best = 0;
    for (unsigned i = 0; i < r->n; i++) {
        if (r->hits[i] > best) {
            best = r->hits[i];
            out->dominant_reason = r->code[i];
        }
    }
    const uint32_t sample = out->shape_sample;
    out->dominant_reason_pct =
        sample ? (uint8_t)clamp_u32((uint32_t)best * 100u / sample, 0, 100) : 0;
}

/* What shape: who was hit, by whom, in what runs and with what reason, from
 * the most recent frames in the window. The senders are left in sources[] and
 * counted in distinct_sources. */
static void read_shape(const pw_window_t *w, uint8_t sources[PW_MAX_SOURCES][6],
                       pw_verdict_t *out)
{
    uint8_t victims[PW_MAX_VICTIMS][6];
    unsigned n_victims = 0, n_sources = 0;
    uint32_t sample = 0, broadcast = 0, protectedf = 0;
    pw_run_t run;
    pw_reasons_t reasons;
    memset(&run, 0, sizeof(run));
    memset(&reasons, 0, sizeof(reasons));

    for (unsigned i = 0; i < w->e->hit_count; i++) {
        const unsigned idx =
            (unsigned)((w->e->hit_head + PW_MAX_HITS - 1 - i) % PW_MAX_HITS);
        const pw_hit_t *h = &w->e->hits[idx];
        if (h->t_us < w->start_us) {
            break; /* the ring is time-ordered; everything past here is older */
        }
        sample++;
        if (mac_is_broadcast(h->dst)) {
            broadcast++;
        } else {
            mac_add(victims, &n_victims, PW_MAX_VICTIMS, h->dst);
        }
        run_add(&run, h);
        mac_add(sources, &n_sources, PW_MAX_SOURCES, h->src);

        /* An encrypted disconnect's reason is ciphertext: the parser gives
         * none, and the nothing it gives is not a reason code that twenty
         * frames can be said to share. */
        if (h->flags & PHAROS_DOT11_F_PROTECTED) {
            protectedf++;
        } else {
            reason_add(&reasons, h->reason);
        }
    }

    out->shape_sample = sample;
    out->distinct_victims = (uint8_t)n_victims;
    out->distinct_sources = (uint8_t)n_sources;
    out->max_burst = (uint8_t)clamp_u32(run.best, 0, 255);
    out->broadcast_permil = sample ? (uint16_t)((broadcast * 1000u) / sample) : 0u;
    if (protectedf) {
        out->notes |= PW_NOTE_PROTECTED;
    }
    if (out->observed > sample) {
        out->notes |= PW_NOTE_SAMPLED;
    }
    reason_dominant(&reasons, out);
}

/* WHICH NETWORK IS THIS ABOUT?
 *
 * Usually the dominant transmitter IS the answer: the frames wear an
 * access point's address and that access point's row is what they are
 * tested against. But half of a two-way flood, and every frame of a
 * phone saying goodbye, has a STATION as its transmitter - and judging
 * those by their sender alone asked a phone why it had never beaconed,
 * while the access point's own row, with the order violations already
 * counted on it, went unread.
 *
 * So when the dominant transmitter is not an access point we know, look
 * at who it is talking to. If that address is sending disconnects in
 * this window too, those are the frames to judge - they are the ones
 * that claim to be the network - and the verdict is the same whichever
 * direction happened to have one frame more. If it is not, the station
 * is only leaving: the network is named and nothing is held against
 * frames nobody sent in its name. */
typedef struct {
    const pw_ap_t *ap; /* the network, or NULL if it never beaconed here */
    pw_tally_t dom;    /* the frames to judge                            */
    bool worn;         /* do those frames wear ap's own address?         */
} pw_suspect_t;

static pw_suspect_t find_suspect(const pw_window_t *w,
                                 uint8_t sources[PW_MAX_SOURCES][6],
                                 pw_verdict_t *out)
{
    pw_suspect_t s;
    memset(&s, 0, sizeof(s));
    for (unsigned i = 0; i < out->distinct_sources; i++) {
        pw_tally_t t;
        tally_source(w->e, w->start_us, sources[i], &t);
        if (t.hits > s.dom.hits) {
            s.dom = t;
            memcpy(out->src, sources[i], 6);
        }
    }

    s.ap = ap_known(w->e, out->src);
    uint8_t peer[6];
    if (!s.ap && station_peer(w->e, w->start_us, out->src, peer)) {
        pw_tally_t ap_side;
        tally_source(w->e, w->start_us, peer, &ap_side);
        s.ap = ap_known(w->e, peer);
        if (ap_side.hits) {
            s.dom = ap_side;
            memcpy(out->src, peer, 6);
        }
    }
    s.worn = s.ap && mac_eq(s.ap->bssid, out->src);
    out->seq_distinct = (uint8_t)s.dom.n_seqs;
    return s;
}

/* How long we have really been listening, and the rate that implies. */
static void estimate_rate(const pw_window_t *w, pw_verdict_t *out)
{
    uint32_t elapsed_ms = w->window_ms;
    if (w->e->last_us > w->e->first_us) {
        const uint64_t span_ms = (w->e->last_us - w->e->first_us) / 1000ull;
        if (span_ms < (uint64_t)elapsed_ms) {
            elapsed_ms = (uint32_t)(span_ms ? span_ms : 1u);
        }
    }
    if (elapsed_ms < 2000u) {
        out->notes |= PW_NOTE_SHORT_WINDOW;
    }

    /* Duty correction: scale what we heard by the share of the channel we were
     * listening to and the share of frames the bus kept. This is an
     * extrapolation, and it is the ONLY part of the score that hopping is
     * allowed to inflate - which is why the ceiling exists to hold it back.
     *
     * But it needs a denominator that was actually observed. See
     * PW_MIN_CHANNEL_MS: below that much time on the channel there is nothing
     * to divide by and the quotient is noise wearing a number's clothes. */
    const uint32_t heard_ms = (uint32_t)(((uint64_t)elapsed_ms * w->dwell) / 1000ull);
    if (heard_ms < PW_MIN_CHANNEL_MS) {
        out->notes |= PW_NOTE_NO_RATE;
        out->est_per_s_x100 = 0;
    } else {
        const uint64_t num =
            (uint64_t)out->observed * 100ull * 1000ull * 1000ull * 1000ull;
        const uint64_t den =
            (uint64_t)elapsed_ms * (uint64_t)w->dwell * (uint64_t)w->yield;
        out->est_per_s_x100 = (uint32_t)(den ? (num / den) : 0ull);
    }
}

/* --- FAMILY 1: rate ---------------------------------------------------- */
static void score_rate(pw_verdict_t *out)
{
    /* Anchored on Kismet's DEAUTHFLOOD defaults so the words mean what a WIDS
     * operator expects: ~0.08/s (5/min) is where "notable" starts and 2/s is a
     * burst worth an alert. Above that we are into tool territory. */
    static const uint32_t rate_x[] = { 8, 50, 200, 800, 3000, 10000 };
    static const uint32_t rate_y[] = { 0,  7,  15,  23,   30,    34 };
    uint32_t c_rate = (out->notes & PW_NOTE_NO_RATE)
                          ? 0u
                          : interp(out->est_per_s_x100, rate_x, rate_y, 6);
    /* The peak second is a measurement, not an extrapolation - it needs no
     * duty correction and it catches short bursts a ten-second mean flattens
     * into nothing. Take whichever reading is stronger. */
    if (out->peak_second >= 2u) {
        static const uint32_t peak_x[] = { 2, 5, 15, 40, 120 };
        static const uint32_t peak_y[] = { 8, 15, 22, 28, 34 };
        const uint32_t c_peak = interp(out->peak_second, peak_x, peak_y, 5);
        if (c_peak > c_rate) {
            c_rate = c_peak;
        }
    }
    out->c_rate = (uint8_t)clamp_u32(c_rate, 0, 34);
}

/* --- FAMILY 2: targeting shape ----------------------------------------- */
static void score_shape(pw_verdict_t *out)
{
    uint32_t shape = ((uint32_t)out->broadcast_permil * 10u) / 1000u; /* 0..10 */
    if (out->distinct_victims >= 5) {
        shape += 6;
    } else if (out->distinct_victims >= 2) {
        shape += 3;
    }
    /* The burst signature. A run of eight at one address inside half a second
     * is not something a healthy access point does. */
    if (out->max_burst >= 16) {
        shape += 8;
    } else if (out->max_burst >= 8) {
        shape += 5;
    } else if (out->max_burst >= 4) {
        shape += 2;
    }
    out->c_shape = (uint8_t)clamp_u32(shape, 0, 22);
}

/* --- FAMILY 3: forgery -------------------------------------------------
 *
 * Each test below asks one question about the suspect's frames, marks what it
 * found in out->forgery and returns the points it is worth. A finding that is
 * a contradiction and not an estimate also sets PW_NOTE_HARD. */

/* It presents itself as a network and we never heard that network
 * beacon. Suggestive of a forged source, but while hopping we very
 * plausibly just missed the beacons, so the points are scaled by how
 * much of the channel we actually heard.
 *
 * Asked only of a sender that claims to BE the network. A frame
 * addressed to the BSSID it names is a station's, and a station that
 * never beaconed is every station there is: eight phones leaving a
 * meeting lit this, and with it the corroboration the alarm band
 * depends on, on frames nobody forged. */
static uint32_t forged_ghost(const pw_window_t *w, const pw_suspect_t *s,
                             pw_verdict_t *out)
{
    if (s->worn || s->dom.as_network == 0u) {
        return 0;
    }
    const uint32_t ghost = (14u * w->dwell) / 1000u;
    if (ghost) {
        out->forgery |= PW_FORGE_GHOST;
    }
    return ghost;
}

/* 802.11w contradiction. This is the strongest thing a passive
 * receiver can find, and it is a contradiction rather than an
 * estimate: if the network REQUIRES protected management frames, an
 * unprotected disconnect claiming that BSSID cannot have come from
 * it. Hearing it during a short visit makes it no less impossible.
 *
 * Unless it is one of the disconnects no network can protect - see
 * reason_needs_no_key(). Those are housekeeping, and only a hint. */
static uint32_t forged_unprotected(const pw_suspect_t *s, pw_verdict_t *out)
{
    const uint8_t rsn = s->ap->rsn_flags;
    if (rsn & (PHAROS_RSN_F_MFP_REQUIRED | PHAROS_RSN_F_MFP_CAPABLE)) {
        out->notes |= PW_NOTE_MFP_TARGET;
    }
    if (!s->worn) {
        return 0;
    }
    if ((rsn & PHAROS_RSN_F_MFP_REQUIRED) && s->dom.unexcused >= 2) {
        out->forgery |= PW_FORGE_MFP_PROOF;
        out->notes |= PW_NOTE_HARD;
        return 24;
    }
    if ((rsn & PHAROS_RSN_F_MFP_CAPABLE) && s->dom.unprotected >= 4) {
        /* Capable but not required: a client that never negotiated
         * protection can legitimately be disconnected in the clear, so
         * this is a hint and it is not hard evidence. */
        out->forgery |= PW_FORGE_MFP_HINT;
        return 10;
    }
    return 0;
}

/* Did this second fall inside the ring of slots? 0 is "never happened". */
static bool sec_is_fresh(uint32_t sec, uint32_t now_sec)
{
    return sec != 0u && now_sec >= sec && (now_sec - sec) < PW_WINDOW_SLOTS;
}

/* Sequence order. Needs beacons either side to mean anything, which is
 * why it wants two of them before it will speak.
 *
 * AND THE FRESHNESS RULE IS APPLIED HERE, ON THE READ PATH. Ageing
 * the counters only where they are written would clear them only when
 * a NEW violation arrives - and what follows an attack being switched
 * off is silence, so the flag would stand for as long as the access
 * point kept its slot. That is the fault Rival was fixed for in
 * v3.5.1, in a table one file over.
 *
 * They still survive HOPPING, which is what the note below means: a
 * violation is a contradiction, not a rate, so it is never divided by
 * a dwell. It just stops being the present once it is older than the
 * window the rest of this verdict is computed over. */
static uint32_t forged_order(const pw_window_t *w, const pw_ap_t *ap,
                             pw_verdict_t *out)
{
    const uint32_t viol = sec_is_fresh(ap->viol_sec, w->now_sec)
                              ? ((uint32_t)ap->seq_back + ap->seq_fwd) : 0u;
    out->seq_violations = (uint16_t)clamp_u32(viol, 0, 0xFFFF);
    /* And say so when the question could not be asked. An attacker who
     * drives the bound out of range can take the conclusion away; they
     * cannot take away the fact that it was taken away. */
    if (sec_is_fresh(ap->unjudged_sec, w->now_sec)) {
        out->notes |= PW_NOTE_UNJUDGED;
    }
    if (ap->beacons < 3 || viol < 3) {
        return 0;
    }
    out->forgery |= PW_FORGE_SEQ_ORDER;
    /* order violations survive hopping: they are not rates */
    out->notes |= PW_NOTE_HARD;
    return 12 + clamp_u32(viol - 3u, 0, 8);
}

/* Level. Compared against the beacon's own spread rather than a flat
 * threshold: three times the deviation, floored at 8 dB so a very
 * stable beacon does not make the test hair-trigger. Only frames
 * that wear the access point's address have a level to compare: a
 * station is supposed to be heard somewhere else. */
static uint32_t forged_level(const pw_suspect_t *s, pw_verdict_t *out)
{
    const uint32_t hits = s->worn ? s->dom.hits : 0u;
    const int32_t beacon_rssi = s->ap->rssi_ewma_x4 / 4;
    const int32_t spread = s->ap->rssi_dev_x4 / 4;
    const int32_t delta =
        hits ? iabs32(beacon_rssi - s->dom.rssi_sum / (int32_t)hits) : 0;
    out->rssi_delta = (int8_t)clamp_u32((uint32_t)delta, 0, 127);
    out->rssi_spread = (int8_t)clamp_u32((uint32_t)spread, 0, 127);
    int32_t threshold = spread * 3;
    if (threshold < 8) threshold = 8;
    if (s->ap->beacons < 4 || hits < 3 || delta < threshold) {
        return 0;
    }
    out->forgery |= PW_FORGE_RSSI_SPLIT;
    return 10u + clamp_u32((uint32_t)(delta - threshold), 0, 6);
}

/* A frozen counter is a property of the sender, so it is tested whether or
 * not we ever heard the claimed AP beacon. Judged on NON-RETRY frames
 * only - see the note where they are counted. */
static uint32_t forged_frozen(const pw_suspect_t *s, pw_verdict_t *out)
{
    if (s->dom.nonretry < 8 || s->dom.n_seqs > 2) {
        return 0;
    }
    out->forgery |= PW_FORGE_SEQ_FROZEN;
    return 12;
}

static void score_forgery(const pw_window_t *w, const pw_suspect_t *s,
                          pw_verdict_t *out)
{
    uint32_t forge = forged_ghost(w, s, out);
    if (s->ap) {
        forge += forged_unprotected(s, out);
        forge += forged_order(w, s->ap, out);
        forge += forged_level(s, out);
    }
    forge += forged_frozen(s, out);
    out->c_forgery = (uint8_t)clamp_u32(forge, 0, 30);
}

/* --- FAMILY 4: aftermath ----------------------------------------------- */

/* THE CLIENTS THAT CAME BACK, of the ones this network's name was used to
 * send away. Each frame of a rejoin is counted once, where it was heard, and
 * only if it followed a disconnect that concerned the client sending it:
 * see note_if_back().
 *
 * This used to be every rejoin on the channel inside three seconds of a
 * second holding two disconnects or more. So next door's joins were this
 * network's aftermath; and one forged disconnect a second - all it takes to
 * keep a camera off its network - had no aftermath at all, because no
 * second held two. */
static uint32_t rejoins_after(const pw_window_t *w, const pw_suspect_t *s,
                              const pw_verdict_t *out)
{
    uint32_t n = 0;
    for (unsigned i = 0; i < w->e->back_count; i++) {
        const pw_back_t *b = &w->e->back[i];
        const uint32_t sec = (uint32_t)(b->t_us / 1000000ull);
        if (sec > w->now_sec || (w->now_sec - sec) >= w->win_s) {
            continue; /* the same window the slots are read over */
        }
        if (mac_eq(b->told_by, out->src) || (s->ap && mac_eq(b->told_by, s->ap->bssid))) {
            n++;
        }
    }
    return n;
}

/* Did it work? Clients that are knocked off come straight back, so a real
 * disconnection event is followed within a couple of seconds by a spike of
 * authentication and association requests. Correlating the stampede with
 * the burst that caused it is the one test that still works on the
 * low-volume TARGETED attacks that volume thresholds miss. */
static void score_aftermath(const pw_window_t *w, const pw_suspect_t *s,
                            pw_verdict_t *out)
{
    out->rejoins_after = clamp_u32(rejoins_after(w, s, out), 0, out->rejoins);
    uint32_t after = 0;
    if (out->rejoins_after >= 3u) {
        /* Both the size of the stampede and how much of ALL the rejoin traffic
         * in the window it accounts for. A network where clients associate all
         * day scores nothing here; one that went quiet and then all came back
         * at once scores the maximum. */
        static const uint32_t re_x[] = { 3, 6, 12, 30 };
        static const uint32_t re_y[] = { 5, 9, 13, 15 };
        after = interp(out->rejoins_after, re_x, re_y, 4);
        const uint32_t share =
            out->rejoins ? (out->rejoins_after * 100u) / out->rejoins : 0u;
        if (share >= 75u) {
            after += 3;
        }
    }
    out->c_aftermath = (uint8_t)clamp_u32(after, 0, 18);
}

/* --- reason-code monoculture (a modifier, never a family) --------------
 *
 * Deliberately small and deliberately strict. Kismet retired its own
 * invalid-reason-code alert because modern access points emit odd codes
 * routinely; monoculture across a large sample is a hint that one hand
 * built every frame, and nothing more. */
static void score_reason(pw_verdict_t *out)
{
    uint32_t reason_pts = 0;
    if (out->shape_sample >= 12 && out->dominant_reason_pct >= 92) {
        reason_pts = 6;
        if (out->dominant_reason == 7 || out->dominant_reason == 1) {
            reason_pts += 4; /* class-3-frame / unspecified: the tool defaults */
        }
    }
    out->c_reason = (uint8_t)clamp_u32(reason_pts, 0, 10);
}

/* Which families are actually speaking. */
static unsigned find_families(pw_verdict_t *out)
{
    if (out->c_rate >= 12)      out->families |= PW_FAM_RATE;
    if (out->c_shape >= 8)      out->families |= PW_FAM_SHAPE;
    if (out->c_forgery >= 10)   out->families |= PW_FAM_FORGERY;
    if (out->c_aftermath >= 8)  out->families |= PW_FAM_AFTERMATH;

    unsigned n = 0;
    for (unsigned b = 0; b < 4; b++) {
        if (out->families & (1u << b)) n++;
    }
    return n;
}

static uint32_t at_most(uint32_t score, uint32_t cap)
{
    return score > cap ? cap : score;
}

/* The families added up, then held down by everything that says "not so
 * fast": too few of them, no corroboration, too short a look, and last the
 * ceiling on what this much listening could ever prove. */
static void settle_score(pw_verdict_t *out)
{
    const unsigned families = find_families(out);
    uint32_t score = (uint32_t)out->c_rate + out->c_shape + out->c_forgery +
                     out->c_aftermath + out->c_reason;
    score = clamp_u32(score, 0, 100);
    out->raw_score = (uint8_t)score;

    if (families < 2) {
        score = at_most(score, PW_CAP_ONE_FAMILY); /* one loud signal is not a case */
    }
    if (families < 3) {
        score = at_most(score, PW_CAP_TWO_FAMILIES); /* a lead, not a conclusion */
    }
    /* THE COROLLARY OF THE WHOLE DESIGN. Volume and targeting shape describe
     * how much traffic there is and where it is pointed - both of which a busy,
     * healthy, badly-behaved network can produce. Neither says anybody lied
     * about who they are, and neither says a single client was actually
     * knocked off. Without one of those two, this never alarms.
     *
     * With four families this is already implied by the three-family cap
     * above: only two families are volume-shaped, so any three of them
     * contain a corroborating one, and this branch never binds today. It is
     * written out anyway because it is the PROMISE, and the three-family rule
     * is only the current arithmetic that happens to deliver it. Add a fifth
     * volume-shaped family and the arithmetic stops being sufficient while
     * this line keeps the promise intact. */
    if (!(out->families & (PW_FAM_FORGERY | PW_FAM_AFTERMATH))) {
        score = at_most(score, PW_CAP_NO_CORROBORATION);
    }
    if (out->notes & PW_NOTE_SHORT_WINDOW) {
        score = at_most(score, PW_CAP_SHORT_WINDOW);
    } else if ((out->notes & PW_NOTE_HARD) && (out->families & PW_FAM_FORGERY) &&
               (out->families & PW_FAM_AFTERMATH) && score < PW_FLOOR_PROVEN_WORKING) {
        /* PROVEN, AND WORKING: see PW_FLOOR_PROVEN_WORKING. The two things
         * the corollary above asks for, both at once - somebody lied about
         * who they are, by a contradiction and not an estimate, and the
         * client they named was knocked off and came back. How MANY frames
         * it took is the one thing that does not matter. */
        score = PW_FLOOR_PROVEN_WORKING;
        if (out->raw_score < score) {
            out->raw_score = (uint8_t)score; /* never published above raw */
        }
    }

    /* The confidence ceiling. A dwell-independent contradiction - a frame that
     * could not have come from the device it names - raises it, because the
     * thing that made it true does not depend on how long we listened. It is
     * still capped below 100: there is no posture in which this firmware
     * claims certainty. */
    if ((out->notes & PW_NOTE_HARD) && out->ceiling < PW_CEILING_HARD_EVIDENCE) {
        out->ceiling = PW_CEILING_HARD_EVIDENCE;
    }
    out->score = (uint8_t)at_most(score, out->ceiling);
    out->band = band_of(out->score);
}

/* Name the network under pressure, if we ever heard it introduce itself, and
 * say where to camp. */
static void name_network(const pw_ap_t *ap, pw_verdict_t *out)
{
    /* Camp where the network IS, not where its frames leaked to: the
     * pressure channel is the receiver's, the claimed AP's is its own. */
    if (ap->channel) {
        out->channel = ap->channel;
    }
    const uint8_t n = ap->ssid_len > PHAROS_EV_SSID_MAX
                          ? PHAROS_EV_SSID_MAX : ap->ssid_len;
    memcpy(out->ssid, ap->ssid, n);
    out->ssid[n] = '\0';
}

/* THE VERDICT. Four families of evidence, each scored on its own by the
 * functions above, then settled together. This is only the order they are
 * asked in. */
void pw_evaluate(const pw_engine_t *e, uint64_t now_us, const pw_context_t *ctx,
                 pw_verdict_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (!e || !ctx) {
        return;
    }

    const pw_window_t w = window_open(e, now_us, ctx);
    out->ceiling = pw_ceiling(ctx);
    if (w.dwell < 500) out->notes |= PW_NOTE_THIN_DWELL;
    if (w.yield < 950) out->notes |= PW_NOTE_LOSSY;
    out->last_hostile_us = e->last_hostile_us;

    uint8_t sources[PW_MAX_SOURCES][6];
    count_seconds(&w, out);
    read_shape(&w, sources, out);
    if (out->observed == 0 && out->shape_sample == 0) {
        out->band = PW_BAND_QUIET;
        return;
    }

    out->channel = pw_pressure_channel(e, now_us, w.window_ms);
    const pw_suspect_t suspect = find_suspect(&w, sources, out);
    estimate_rate(&w, out);

    score_rate(out);
    score_shape(out);
    score_forgery(&w, &suspect, out);
    score_aftermath(&w, &suspect, out);
    score_reason(out);
    settle_score(out);

    if (suspect.ap) {
        name_network(suspect.ap, out);
    }
}

/* ---- words ----------------------------------------------------------- */

const char *pw_band_name(pw_band_t band)
{
    switch (band) {
    case PW_BAND_QUIET:      return "QUIET";
    case PW_BAND_BACKGROUND: return "BACKGROUND";
    case PW_BAND_ELEVATED:   return "ELEVATED";
    case PW_BAND_SUSPICIOUS: return "SUSPICIOUS";
    case PW_BAND_LIKELY:     return "FLOOD LIKELY";
    default:                 return "?";
    }
}

const char *pw_band_advice(pw_band_t band)
{
    switch (band) {
    case PW_BAND_QUIET:
        return "No disconnect traffic in view. This receiver hears one "
               "channel at a time.";
    case PW_BAND_BACKGROUND:
        return "Deauthentication at levels healthy networks produce.";
    case PW_BAND_ELEVATED:
        return "More disconnect traffic than housekeeping explains.";
    case PW_BAND_SUSPICIOUS:
        return "The shape looks wrong but nothing proves a forgery yet.";
    case PW_BAND_LIKELY:
        return "Sustained disconnects that do not add up. Preserve the log.";
    default:
        return "";
    }
}

const char *pw_band_hint(pw_band_t band)
{
    /* Kept under PW_HINT_MAX_CHARS. Count before you edit. */
    switch (band) {
    case PW_BAND_QUIET:      return "Nothing in view yet.";
    case PW_BAND_BACKGROUND: return "Normal roaming and timeouts.";
    case PW_BAND_ELEVATED:   return "More than housekeeping.";
    case PW_BAND_SUSPICIOUS: return "Shape is wrong. Camp to confirm.";
    case PW_BAND_LIKELY:     return "Forged disconnects. Keep the log.";
    default:                 return "";
    }
}

/* THESE LAND ON THE GLASS, AND THE GLASS IS 26 CHARACTERS WIDE.
 *
 * pw_forgery_name() is what the live face shows as its "why" line - the one
 * specific finding worth a line of screen. The band at PS_Y_WHY holds about
 * 26 characters inside the gauge, and these were 28 to 31, so the most
 * valuable string on the page was being cut at exactly the word that carried
 * the meaning: "sequence counter went backwards" became "sequence counter
 * went." test_style.c asserts the whole table. */
const char *pw_forgery_name(uint8_t forgery_mask)
{
    /* Strongest first: the operator should be told the best reason, not the
     * first one that happened to be tested. */
    if (forgery_mask & PW_FORGE_MFP_PROOF)  return "unprotected on MFP net";
    if (forgery_mask & PW_FORGE_SEQ_ORDER)  return "counter went backwards";
    if (forgery_mask & PW_FORGE_SEQ_FROZEN) return "counter never moves";
    if (forgery_mask & PW_FORGE_RSSI_SPLIT) return "signal level is wrong";
    if (forgery_mask & PW_FORGE_MFP_HINT)   return "unprotected, MFP offered";
    if (forgery_mask & PW_FORGE_GHOST)      return "source never beaconed";
    return (const char *)0;
}

const char *pw_reason_name(uint16_t reason)
{
    switch (reason) {
    case 1:  return "unspecified";
    case 2:  return "auth no longer valid";
    case 3:  return "leaving";
    case 4:  return "inactivity";
    case 5:  return "AP overloaded";
    case 6:  return "class 2 frame";
    case 7:  return "class 3 frame";
    case 8:  return "leaving BSS";
    case 9:  return "not authenticated";
    case 15: return "4-way timeout";
    default: return "other";
    }
}

#include "pharos_flood.h"

#include <string.h>

static uint32_t clamp_u32(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static uint32_t interp(uint32_t x, const uint32_t *xs, const uint32_t *ys, unsigned n)
{
    if (x <= xs[0]) return ys[0];
    for (unsigned i = 1; i < n; i++) {
        if (x <= xs[i]) {
            const uint32_t span = xs[i] - xs[i - 1];
            const uint32_t rise = ys[i] - ys[i - 1];
            return ys[i - 1] + (span ? ((x - xs[i - 1]) * rise) / span : 0);
        }
    }
    return ys[n - 1];
}

void pf_reset(pf_engine_t *e)
{
    if (e) {
        memset(e, 0, sizeof(*e));
    }
}

static pf_oui_t *oui_admit(pf_engine_t *e, const uint8_t bssid[6])
{
    for (unsigned i = 0; i < e->n_ouis; i++) {
        if (e->ouis[i].in_use && memcmp(e->ouis[i].oui, bssid, 3) == 0) {
            return &e->ouis[i];
        }
    }
    if (e->n_ouis >= PF_MAX_OUI) {
        return NULL;
    }
    pf_oui_t *o = &e->ouis[e->n_ouis++];
    memset(o, 0, sizeof(*o));
    memcpy(o->oui, bssid, 3);
    o->local = (bssid[0] & 0x02) != 0;
    o->in_use = true;
    return o;
}

static pf_ssid_t *ssid_find(pf_engine_t *e, const char *ssid, uint8_t len)
{
    for (unsigned i = 0; i < e->n_ssids; i++) {
        if (e->ssids[i].in_use && e->ssids[i].len == len &&
            memcmp(e->ssids[i].name, ssid, len) == 0) {
            return &e->ssids[i];
        }
    }
    return NULL;
}

/* ---- names the table has let go: see PF_SEEN -------------------------- */

static uint32_t name_hash(const char *name, uint8_t len)
{
    uint32_t h = 2166136261u; /* FNV-1a */
    for (uint8_t i = 0; i < len; i++) {
        h = (h ^ (uint8_t)name[i]) * 16777619u;
    }
    return h ? h : 1u;
}

/* Remember that `h` was heard `beacons` times, last at `t_us`. A full set
 * of ways gives up the one heard longest ago. */
static void seen_put(pf_engine_t *e, uint32_t h, uint16_t beacons, uint64_t t_us)
{
    pf_seen_t *row = &e->seen[(h % (PF_SEEN / PF_SEEN_WAYS)) * PF_SEEN_WAYS];
    pf_seen_t *at = &row[0];
    for (unsigned i = 0; i < PF_SEEN_WAYS; i++) {
        if (row[i].hash == h) {
            at = &row[i];
            break;
        }
        if (row[i].last_us < at->last_us) {
            at = &row[i];
        }
    }
    at->hash = h;
    at->beacons = beacons;
    at->last_us = t_us;
}

/* Was `h` heard here lately? If so it is taken back out (the table is about
 * to hold it again) and *beacons is how often it had been heard. */
static bool seen_take(pf_engine_t *e, uint32_t h, uint64_t t_us, uint16_t *beacons)
{
    pf_seen_t *row = &e->seen[(h % (PF_SEEN / PF_SEEN_WAYS)) * PF_SEEN_WAYS];
    for (unsigned i = 0; i < PF_SEEN_WAYS; i++) {
        if (row[i].hash == h) {
            const bool fresh = t_us < row[i].last_us || t_us - row[i].last_us <= PF_SEEN_US;
            *beacons = row[i].beacons;
            memset(&row[i], 0, sizeof(row[i]));
            return fresh;
        }
    }
    return false;
}

void pf_observe(pf_engine_t *e, const uint8_t bssid[6], const char *ssid,
                uint8_t len, uint64_t t_us)
{
    pf_observe_ies(e, bssid, ssid, len, 0, t_us);
}

void pf_observe_ies(pf_engine_t *e, const uint8_t bssid[6], const char *ssid,
                    uint8_t len, uint8_t ie_count, uint64_t t_us)
{
    if (!e) {
        return;
    }
    /* Tallied over beacons we could actually measure, so a caller that never
     * counts elements contributes nothing either way. */
    if (ie_count) {
        e->ie_measured++;
        if (ie_count < PF_IE_POOR) {
            e->ie_poor++;
        }
    }
    if (!e || !bssid || !ssid || len == 0 || len > PF_SSID_MAX) {
        return; /* a hidden/empty SSID tells us nothing about a name flood */
    }
    if (e->total_beacons == 0) {
        e->first_us = t_us;
    }
    e->total_beacons++;
    e->last_us = t_us;
    if (e->turns) {
        if (!e->turn_first_us) e->turn_first_us = t_us;
        e->turn_last_us = t_us;
    }

    pf_ssid_t *s = ssid_find(e, ssid, len);
    if (s) {
        s->beacons++;
        s->last_us = t_us;
        /* Where it is coming from NOW, and how it is dressed now: the table
         * as it stands is judged on these (PF_NOTE_STANDING), and a tool
         * that redraws its addresses every second is still one block. */
        memcpy(s->bssid, bssid, 6);
        if (ie_count) {
            s->bare = ie_count < PF_IE_POOR;
        }
        return;
    }

    /* A new name - or one the table had to let go and is hearing again.
     * See PF_SEEN: that one is not new, and is not counted as if it were. */
    uint16_t heard_before = 0;
    const bool back = seen_take(e, name_hash(ssid, len), t_us, &heard_before);
    if (!back) {
        /* Its arrival rate is the whole VOLUME family, so novelty is
         * counted even when the table is full - we just cannot keep the
         * detail. */
        e->distinct_created++;
        e->turn_created++;
        if (bssid[0] & 0x02u) {
            e->local_created++;
        }

        pf_oui_t *o = oui_admit(e, bssid);
        if (o) {
            o->names++;
        }
    }

    if (e->n_ssids >= PF_MAX_SSIDS) {
        /* Evict the least recently heard. A flood fills this instantly, which
         * is itself a signal, so it is recorded rather than hidden. */
        e->overflow = true;
        pf_ssid_t *oldest = &e->ssids[0];
        for (unsigned i = 1; i < PF_MAX_SSIDS; i++) {
            if (e->ssids[i].last_us < oldest->last_us) {
                oldest = &e->ssids[i];
            }
        }
        s = oldest;
        e->evictions++;
        seen_put(e, name_hash(s->name, s->len), s->beacons, s->last_us);
    } else {
        s = &e->ssids[e->n_ssids++];
    }
    memset(s, 0, sizeof(*s));
    memcpy(s->name, ssid, len);
    s->name[len] = '\0';
    s->len = len;
    memcpy(s->bssid, bssid, 6);
    /* Back again: it has been heard as often as it had been, and once more.
     * A name that keeps coming back is the opposite of one that vanished. */
    s->beacons = (back && heard_before < 0xFFFFu) ? (uint16_t)(heard_before + 1u) : 1;
    s->first_us = t_us;
    s->last_us = t_us;
    s->in_use = true;
    s->bare = ie_count && ie_count < PF_IE_POOR;
}

void pf_turn_begin(pf_engine_t *e)
{
    if (!e) return;
    if (e->turn_last_us > e->turn_first_us) {
        e->learned_us += e->turn_last_us - e->turn_first_us;
    }
    if (e->turns < 0xFFFFu) e->turns++;
    e->turn_created = 0;
    e->turn_first_us = 0;
    e->turn_last_us = 0;

    /* DECAY, so the composition families describe the recent air and not
     * the whole session. They are ratios over lifetime totals; held for
     * hours of an ordinary street those totals dilute a flood's software
     * prefixes and bare beacons to nothing, and the 32-prefix table fills
     * with the street and refuses the flood's own prefixes. Halving every
     * turn keeps the ratios, forgets the old evidence, and lets a prefix
     * nobody has used lately leave the table. */
    e->distinct_created /= 2u;
    e->local_created /= 2u;
    e->ie_measured /= 2u;
    e->ie_poor /= 2u;
    unsigned keep = 0;
    for (unsigned i = 0; i < e->n_ouis; i++) {
        pf_oui_t o = e->ouis[i];
        o.names /= 2u;
        if (o.in_use && o.names) {
            e->ouis[keep++] = o;
        }
    }
    for (unsigned i = keep; i < e->n_ouis; i++) {
        memset(&e->ouis[i], 0, sizeof(e->ouis[i]));
    }
    e->n_ouis = keep;
}

void pf_window_note(pf_window_t *w, uint8_t channel, bool was_new, uint64_t t_us)
{
    if (!w) return;
    if (!w->start_us) {
        w->start_us = t_us ? t_us : 1u;
    }
    if (channel < PF_WINDOW_CHANNELS && w->heard[channel] < 0xFFFFu) {
        w->heard[channel]++;
    }
    if (was_new) {
        w->last_new_us = t_us;
    }
}

bool pf_window_live(const pf_window_t *w, uint64_t now_us)
{
    return w && w->last_new_us && now_us >= w->last_new_us &&
           now_us - w->last_new_us <= PF_WINDOW_LIVE_US;
}

bool pf_window_due(const pf_window_t *w, uint64_t now_us, bool finding)
{
    if (!w || !w->start_us || now_us < w->start_us) {
        return false;
    }
    const uint64_t age = now_us - w->start_us;
    if (age < PF_WINDOW_US) {
        return false;
    }
    if (age >= PF_WINDOW_MAX_US) {
        return true;
    }
    /* Held open only for a flood that is a finding AND still arriving. */
    return !(finding && pf_window_live(w, now_us));
}

void pf_window_roll(pf_window_t *w, uint64_t now_us)
{
    if (!w) return;
    const uint64_t keep = w->last_new_us; /* "when did it stop" outlives a window */
    memset(w, 0, sizeof(*w));
    w->start_us = now_us ? now_us : 1u;
    w->last_new_us = keep;
}

uint8_t pf_window_channel(const pf_window_t *w)
{
    uint8_t best = 0;
    uint16_t most = 0;
    for (uint8_t c = 1; w && c < PF_WINDOW_CHANNELS; c++) {
        if (w->heard[c] > most) {
            most = w->heard[c];
            best = c;
        }
    }
    return best;
}

uint32_t pf_new_names(const pf_engine_t *e)
{
    /* distinct_created is halved at each turn, but between two calls that
     * do not straddle pf_turn_begin it rises by exactly one per never-met
     * name, which is all the caller needs. */
    return e ? e->distinct_created : 0u;
}

uint8_t pf_ceiling(const pf_context_t *ctx)
{
    const uint32_t dwell = clamp_u32(ctx ? ctx->dwell_permil : 1000, 1, 1000);
    const uint32_t yield = clamp_u32(ctx ? ctx->bus_yield_permil : 1000, 1, 1000);
    uint32_t c = 56u + (38u * dwell) / 1000u;
    uint32_t pen = (yield >= 900u) ? 0u : (900u - yield) / 40u;
    if (pen > 15u) pen = 15u;
    c = (c > pen) ? c - pen : 0u;
    return (uint8_t)clamp_u32(c, 45u, 95u);
}

/* Still on the air: heard inside PF_LIVE_US of the judgement. */
static bool name_live(const pf_ssid_t *s, uint64_t now_us)
{
    return s->in_use && (now_us <= s->last_us || now_us - s->last_us <= PF_LIVE_US);
}

/* The table as it stands - see PF_NOTE_STANDING. Counts the live names, and
 * of those the ones in a bare beacon from an address that is locally
 * administered or shares five bytes with another such name's. */
static void standing_count(const pf_engine_t *e, uint64_t now_us, unsigned *live,
                           unsigned *standing, uint64_t *last_us)
{
    *live = 0;
    *standing = 0;
    *last_us = 0;
    for (unsigned i = 0; i < e->n_ssids; i++) {
        const pf_ssid_t *a = &e->ssids[i];
        if (!name_live(a, now_us)) {
            continue;
        }
        (*live)++;
        if (!a->bare) {
            continue;
        }
        bool made_up = (a->bssid[0] & 0x02u) != 0;
        for (unsigned j = 0; !made_up && j < e->n_ssids; j++) {
            const pf_ssid_t *b = &e->ssids[j];
            made_up = j != i && b->bare && name_live(b, now_us) &&
                      memcmp(a->bssid, b->bssid, 5) == 0;
        }
        if (made_up) {
            (*standing)++;
            if (a->last_us > *last_us) {
                *last_us = a->last_us;
            }
        }
    }
}

static pf_band_t band_of(uint8_t score)
{
    if (score >= 70) return PF_BAND_FLOOD_LIKELY;
    if (score >= 45) return PF_BAND_SUSPICIOUS;
    if (score >= 20) return PF_BAND_BUSY;
    return PF_BAND_QUIET;
}

void pf_evaluate(const pf_engine_t *e, const pf_context_t *ctx, pf_verdict_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->headline = "";
    if (!e || !ctx) {
        return;
    }
    out->ceiling = pf_ceiling(ctx);

    const uint32_t dwell = clamp_u32(ctx->dwell_permil, 1, 1000);
    const uint32_t yield = clamp_u32(ctx->bus_yield_permil, 1, 1000);
    if (dwell < 500) out->notes |= PF_NOTE_THIN_DWELL;
    if (e->overflow) out->notes |= PF_NOTE_TABLE_FULL;

    out->distinct_ssids = (uint16_t)(e->n_ssids > 0xFFFF ? 0xFFFF : e->n_ssids);

    unsigned live = 0, standing = 0;
    standing_count(e, ctx->now_us ? ctx->now_us : e->last_us, &live, &standing,
                   &out->standing_last_us);
    out->live_names = (uint16_t)live;
    out->standing_names = (uint16_t)standing;

    /* Nothing new lately AND nothing still on the air. The count of new
     * names halves at every turn, so on its own it reaches nought under any
     * list of names that has stopped changing - which is not an empty sky. */
    if (e->distinct_created == 0 && live == 0) {
        out->band = PF_BAND_QUIET;
        out->headline = "No network names in view";
        return;
    }

    /* --- VOLUME: how fast do brand-new names appear? --------------------
     * Corrected for dwell and yield so a hopping receiver's thin sample is
     * extrapolated to a true rate, then held honest by the ceiling. */
    /* A WINDOW OF ZERO IS NOT A WINDOW.
     *
     * window_ms of 0 means the caller never measured one - the same "not
     * measured" convention pf_observe_ies uses for ie_count, where the header
     * is explicit that a detector must not read its own missing
     * instrumentation as a finding. Substituting ten seconds and dividing by
     * it does precisely that: the rate below becomes "new names per ten
     * seconds nobody timed", and it published 65 and 68 - SUSPICIOUS - off a
     * denominator it invented, with nothing in the verdict to say so.
     *
     * The substitution stays, because some denominator is needed to produce
     * any reading at all. What it may not do is produce a confident one, so
     * the window is marked short: that is what PF_NOTE_SHORT means, and it
     * is what holds the score to 49 below. */
    const bool window_measured = ctx->window_ms != 0u;
    uint32_t elapsed_ms = window_measured ? ctx->window_ms : 10000u;
    /* THE DENOMINATOR HAS TO COVER THE SAME PERIOD AS THE NUMERATOR.
     *
     * distinct_created is a LIFETIME count: a new name increments it and
     * nothing ever decays it, and eviction reclaims table slots without
     * touching it. So the time it must be divided by is the time over which
     * those names appeared - the span from the first to the last - and not the
     * caller's analysis window.
     *
     * This used to take the smaller of the two, which is right while the span
     * is short and badly wrong once it is long: forty names appearing steadily
     * over ten minutes were divided by a twelve-second window and reported as
     * a flood on an ordinary street. The span may now govern whenever one
     * exists, in both directions; window_ms is the fallback for when no span
     * has been observed yet.
     *
     * The thin-sample floor immediately below is what still stops a short span
     * inventing a rate, so nothing is lost at the other end. */
    if (e->last_us > e->first_us) {
        const uint64_t span = (e->last_us - e->first_us) / 1000ull;
        if (span > 0) {
            elapsed_ms = (span > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)span;
        }
    }
    /* A RATE NEEDS A REAL DENOMINATOR.
     *
     * Narrowing the time base to the span between the first and last name
     * heard is right for catching a burst inside a long window, and wrong the
     * moment the sample is thin: three names that happened to arrive within
     * 800 ms became "227.2 new names a minute" on a quiet street, which is a
     * number built almost entirely out of division. The same shape of bug put
     * "33600 frames a second" on the Watch face.
     *
     * So the span may sharpen the reading, never invent one. Below the floor
     * the window is what gets used, and the verdict says the window was
     * short. */
    if (elapsed_ms < PF_MIN_WINDOW_MS) {
        elapsed_ms = (ctx->window_ms > PF_MIN_WINDOW_MS) ? ctx->window_ms
                                                         : PF_MIN_WINDOW_MS;
        out->notes |= PF_NOTE_SHORT;
    }
    if (!window_measured) {
        out->notes |= PF_NOTE_SHORT;
    }

    /* And the duty correction has the same failure. dwell_permil is clamped
     * to 1 above, so a receiver reporting a near-zero dwell would multiply
     * everything it saw by a thousand. This one hops thirteen channels, so
     * roughly 77 permil is the floor an honest measurement can reach, and
     * anything under it is a measurement fault rather than a thin sample. */
    const uint32_t duty = (dwell < PF_MIN_DWELL_PERMIL) ? PF_MIN_DWELL_PERMIL
                                                        : dwell;
    if (dwell < PF_MIN_DWELL_PERMIL) {
        out->notes |= PF_NOTE_SHORT;
    }

    /* Marked turns: count only names new in THIS turn, over THIS turn. */
    uint32_t created = e->distinct_created;
    if (e->turns) {
        created = e->turn_created;
        elapsed_ms = PF_MIN_WINDOW_MS;
        if (e->turn_last_us > e->turn_first_us) {
            const uint64_t span = (e->turn_last_us - e->turn_first_us) / 1000ull;
            if (span > PF_MIN_WINDOW_MS) {
                elapsed_ms = (span > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)span;
            }
        }
        /* Learning ends with LISTENING TIME, summed over turns. Not the
         * first turn: a hopping receiver hears a home a piece at a time, and
         * the second and third five-second turns met names nobody had heard
         * yet and called it a flood. Not for ever either: someone who opens
         * Mirage straight after boot and stays on it must still be able to
         * see a flood pass BUSY once PF_LEARN_MS has gone by. */
        const uint64_t heard_ms = e->learned_us / 1000ull +
            ((e->turn_last_us > e->turn_first_us)
                 ? (e->turn_last_us - e->turn_first_us) / 1000ull : 0u);
        if (heard_ms < PF_LEARN_MS) {
            out->notes |= PF_NOTE_LEARNING;
        }
    }

    /* new names per minute, x10, duty-corrected */
    {
        const uint64_t num = (uint64_t)created * 600ull * 1000ull * 1000ull;
        const uint64_t den = (uint64_t)elapsed_ms * (uint64_t)duty * (uint64_t)yield / 1000ull;
        uint32_t rate = den ? (uint32_t)(num / den) : 0u;

        /* Last guard, on the extrapolation itself. Multiplying four names by
         * thirteen is arithmetic, not evidence; until enough distinct names
         * have actually been created the reading is held to what a
         * hop-corrected reading of THIS sample can support. */
        if (created < PF_MIN_NAMES_TO_EXTRAPOLATE) {
            const uint32_t plain =
                (uint32_t)(((uint64_t)created * 600ull * 1000ull) /
                           (uint64_t)elapsed_ms);
            const uint32_t bound = plain * PF_THIN_SAMPLE_FACTOR;
            if (rate > bound) {
                rate = bound;
            }
            out->notes |= PF_NOTE_SHORT;
        }
        out->new_per_min_x10 = (uint16_t)clamp_u32(rate, 0, 0xFFFF);
    }
    static const uint32_t vx[] = { 30, 120, 300, 900, 3000, 12000 };
    static const uint32_t vy[] = { 0, 8, 16, 26, 34, 40 };
    out->c_volume = (uint8_t)interp(out->new_per_min_x10, vx, vy, 6);

    /* --- EPHEMERAL: share of names heard once or twice ------------------ */
    const uint64_t at = ctx->now_us ? ctx->now_us : e->last_us;
    unsigned ephemeral = 0, considered = 0;
    for (unsigned i = 0; i < e->n_ssids; i++) {
        if (!e->ssids[i].in_use) continue;
        if (e->ssids[i].beacons <= 2) {
            if (at > e->ssids[i].last_us &&
                at - e->ssids[i].last_us > PF_EPHEMERAL_US) {
                continue; /* it came and went too long ago to say anything */
            }
            ephemeral++;
        }
        considered++;
    }
    out->ephemeral_permil = considered ? (uint16_t)((ephemeral * 1000u) / considered) : 0;
    /* Only meaningful once we have seen a few names; two ephemeral names out
     * of two is noise, not a flood. */
    if (considered >= 8) {
        static const uint32_t ex[] = { 300, 500, 700, 850, 1000 };
        static const uint32_t ey[] = { 0, 6, 16, 24, 30 };
        out->c_ephemeral = (uint8_t)interp(out->ephemeral_permil, ex, ey, 5);
    }

    /* --- SYNTHETIC: software BSSIDs and prefix reuse -------------------- */
    unsigned local_names = 0;
    uint8_t widest = 0;
    for (unsigned i = 0; i < e->n_ouis; i++) {
        if (!e->ouis[i].in_use) continue;
        if (e->ouis[i].local) local_names += e->ouis[i].names;
        if (e->ouis[i].names > widest) widest = (uint8_t)clamp_u32(e->ouis[i].names, 0, 255);
    }
    out->widest_oui_names = widest;
    /* The engine's own count wins when it is larger: the prefix table can
     * only speak for the prefixes it had room for (see local_created). */
    if (e->local_created > local_names) {
        local_names = e->local_created;
    }
    if (local_names > e->distinct_created) {
        local_names = e->distinct_created;
    }
    out->synthetic_permil = e->distinct_created
                                ? (uint16_t)((local_names * 1000u) / e->distinct_created)
                                : 0;
    {
        uint32_t synth = 0;
        static const uint32_t sx[] = { 200, 400, 700, 1000 };
        static const uint32_t sy[] = { 0, 8, 18, 24 };
        synth = interp(out->synthetic_permil, sx, sy, 4);
        /* Many distinct names under one prefix is the signature of a single
         * flooding tool cycling its list. */
        if (widest >= 8) synth += 6;
        /* The same question asked of the table as it stands, on the same
         * curve, so a list that has stopped changing is still weighed. The
         * larger reading is the one reported. See PF_NOTE_STANDING. */
        if (standing >= PF_STANDING_NAMES && live) {
            const uint32_t share = (standing * 1000u) / live;
            const uint32_t stood = interp(share, sx, sy, 4) + 6u;
            if (stood > synth) {
                synth = stood;
                out->synthetic_permil = (uint16_t)share;
                out->notes |= PF_NOTE_STANDING;
            }
        }
        out->c_synthetic = (uint8_t)clamp_u32(synth, 0, 30);
    }

    /* --- POVERTY: the beacons themselves are bare ----------------------
     *
     * Needs a real sample as well as a share: two terse frames out of three
     * is a fraction, not a finding. Reported over MEASURED beacons only, so a
     * caller that never counts elements contributes nothing. */
    {
        out->ie_measured = e->ie_measured;
        out->poverty_permil = e->ie_measured
            ? (uint16_t)((e->ie_poor * 1000u) / e->ie_measured) : 0u;
        uint32_t poor = 0;
        if (e->ie_measured >= 8u && out->poverty_permil >= 600u) {
            static const uint32_t px[] = { 600, 800, 950, 1000 };
            static const uint32_t py[] = { 10, 18, 24, 28 };
            poor = interp(out->poverty_permil, px, py, 4);
        }
        out->c_poverty = (uint8_t)clamp_u32(poor, 0, 28);
    }

    /* --- families ------------------------------------------------------- */
    if (out->c_volume >= 12) out->families |= PF_FAM_VOLUME;
    if (out->c_ephemeral >= 10) out->families |= PF_FAM_EPHEMERAL;
    if (out->c_synthetic >= 10) out->families |= PF_FAM_SYNTHETIC;
    if (out->c_poverty >= 10) out->families |= PF_FAM_POVERTY;

    uint32_t raw = (uint32_t)out->c_volume + out->c_ephemeral +
                   out->c_synthetic + out->c_poverty;
    raw = clamp_u32(raw, 0, 100);
    out->raw_score = (uint8_t)raw;
    uint32_t score = raw;

    unsigned family_count = 0;
    for (unsigned b = 0; b < 4; b++) {
        if (out->families & (1u << b)) family_count++;
    }

    /* The urban guard: a lot of persistent, real-vendor networks is a city,
     * not an attack. VOLUME on its own cannot pass BUSY. */
    if (family_count < 2) {
        if (out->families == PF_FAM_VOLUME) {
            out->notes |= PF_NOTE_URBAN;
        }
        if (score > 44) score = 44;
    }
    if ((out->notes & PF_NOTE_SHORT) && score > 49) {
        /* a burst in half a second is not a rate - but names that are
         * standing there are not a rate either, so what they and their bare
         * beacons earned is not taken away with it. */
        const uint32_t stood = (out->notes & PF_NOTE_STANDING)
                                   ? (uint32_t)out->c_synthetic + out->c_poverty : 0u;
        const uint32_t cap = stood > 49u ? stood : 49u;
        if (score > cap) {
            score = cap;
        }
    }
    /* The first turn has heard every network for the first time, by
     * definition. That is learning the room, not a flood of it. */
    if ((out->notes & PF_NOTE_LEARNING) && score > 44) {
        score = 44;
    }
    if (score > out->ceiling) {
        score = out->ceiling;
    }

    out->score = (uint8_t)score;
    out->band = band_of(out->score);

    switch (out->band) {
    case PF_BAND_FLOOD_LIKELY:
        out->headline = "Fabricated network names appearing faster than any real place";
        break;
    case PF_BAND_SUSPICIOUS:
        /* Churn is only the word when new names are what carried it. */
        out->headline = ((out->notes & PF_NOTE_STANDING) &&
                         !(out->families & (PF_FAM_VOLUME | PF_FAM_EPHEMERAL)))
                            ? "A fixed list of made-up network names is on the air"
                            : "Network names are churning: stay on this screen to confirm";
        break;
    case PF_BAND_BUSY:
        out->headline = (out->notes & PF_NOTE_URBAN)
                            ? "Many networks, but they persist: a busy place, not a flood"
                            : "More names than usual, nothing yet that says attack";
        break;
    case PF_BAND_QUIET:
    default:
        out->headline = "Network names appear at an ordinary pace";
        break;
    }
}

const char *pf_band_name(pf_band_t band)
{
    switch (band) {
    case PF_BAND_QUIET:        return "QUIET";
    case PF_BAND_BUSY:         return "BUSY AIRSPACE";
    case PF_BAND_SUSPICIOUS:   return "SUSPICIOUS";
    case PF_BAND_FLOOD_LIKELY: return "FLOOD LIKELY";
    default:                   return "?";
    }
}

const char *pf_band_advice(pf_band_t band)
{
    switch (band) {
    case PF_BAND_QUIET:
        return "New network names appear at the pace a real environment sets. "
               "Nothing here is spamming the air.";
    case PF_BAND_BUSY:
        return "A lot of networks, but they persist and come from real vendors. "
               "Density is not an attack.";
    case PF_BAND_SUSPICIOUS:
        return "Names are appearing and vanishing. Stay on this screen a "
               "minute to be sure they never beacon again: that is what a "
               "flood does.";
    case PF_BAND_FLOOD_LIKELY:
        return "One radio is inventing network names faster than any place "
               "gains them, and they do not persist. A beacon flood. Locate it.";
    default:
        return "";
    }
}

const char *pf_advice(const pf_verdict_t *v)
{
    if (!v) {
        return "";
    }
    if (v->band == PF_BAND_SUSPICIOUS && (v->notes & PF_NOTE_STANDING) &&
        !(v->families & (PF_FAM_VOLUME | PF_FAM_EPHEMERAL))) {
        return "These names are not coming and going, but their beacons carry "
               "almost nothing and their addresses are made up or run in one "
               "block. That is a tool repeating a fixed list. Locate it.";
    }
    return pf_band_advice(v->band);
}

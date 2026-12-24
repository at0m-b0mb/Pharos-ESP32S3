#include "pharos_ward11.h"

#include <string.h>

static bool mac_eq(const uint8_t *a, const uint8_t *b)
{
    return memcmp(a, b, 6) == 0;
}

static uint32_t sec_of(uint64_t t_us)
{
    return (uint32_t)(t_us / 1000000ull);
}

void pw11_reset(pw11_engine_t *e)
{
    memset(e, 0, sizeof(*e));
}

/* ---- counts that forget: see PW11_FORGET_S ----------------------------- */

static bool still_news(uint64_t last_us, uint64_t now_us)
{
    return last_us != 0 &&
           (now_us < last_us || (now_us - last_us) < (uint64_t)PW11_FORGET_S * 1000000ull);
}

/* One more of something: the first of a new count if the last one is no
 * longer news. */
static void count_one(uint16_t *count, uint64_t *last_us, uint64_t t_us)
{
    if (!still_news(*last_us, t_us)) {
        *count = 0;
    }
    if (*count < UINT16_MAX) {
        (*count)++;
    }
    *last_us = t_us ? t_us : 1u;
}

static void add_sat(uint16_t *v)
{
    if (*v < UINT16_MAX) {
        (*v)++;
    }
}

/* ---- AP table ---------------------------------------------------------- */

static pw11_ap_t *ap_find(pw11_engine_t *e, const uint8_t bssid[6])
{
    for (unsigned i = 0; i < PW11_MAX_AP; i++) {
        if (e->aps[i].in_use && mac_eq(e->aps[i].bssid, bssid)) {
            return &e->aps[i];
        }
    }
    return NULL;
}

static pw11_ap_t *ap_insert(pw11_engine_t *e, const uint8_t bssid[6],
                            uint64_t t_us)
{
    pw11_ap_t *oldest = NULL;
    for (unsigned i = 0; i < PW11_MAX_AP; i++) {
        if (!e->aps[i].in_use) {
            oldest = &e->aps[i];
            break;
        }
        if (!oldest || e->aps[i].last_beacon_us < oldest->last_beacon_us) {
            oldest = &e->aps[i];
        }
    }
    if (!oldest) return NULL;
    memset(oldest, 0, sizeof(*oldest));
    memcpy(oldest->bssid, bssid, 6);
    oldest->last_beacon_us = t_us;
    oldest->in_use = true;
    return oldest;
}

/* Bits that represent security strength — losing one is a downgrade. */
#define RSN_STRENGTH_MASK (PHAROS_RSN_F_PRESENT     | \
                           PHAROS_RSN_F_MFP_CAPABLE | \
                           PHAROS_RSN_F_MFP_REQUIRED| \
                           PHAROS_RSN_F_SAE)

static void ap_learn(pw11_engine_t *e, const pharos_ev_dot11_t *f, uint64_t t_us)
{
    pw11_ap_t *ap = ap_find(e, f->a3);
    if (!ap) {
        ap = ap_insert(e, f->a3, t_us);
    }
    if (!ap) return;
    ap->channel = f->ap_channel ? f->ap_channel : f->channel;
    ap->rsn_flags = f->rsn_flags;
    ap->rsn_high |= f->rsn_flags;
    if (ap->beacons < UINT16_MAX) ap->beacons++;
    ap->last_beacon_us = t_us;

    /* Downgrade: a strength bit in the high-water mark is absent now.
     * Require ≥ 3 beacons so the baseline is real, not a single spoof. */
    if (ap->beacons >= 3) {
        uint8_t lost = (ap->rsn_high & RSN_STRENGTH_MASK) &
                       ~(f->rsn_flags & RSN_STRENGTH_MASK);
        if (lost) {
            if (ap->downgrades < UINT16_MAX) ap->downgrades++;
            count_one(&e->downgrade_total, &e->downgrade_us, t_us);
            memcpy(e->downgrade_bssid, f->a3, 6);
            e->last_anomaly_us = t_us;
        }
    }
}

/* ---- auth tracking ----------------------------------------------------- */

static pw11_auth_slot_t *auth_slot(pw11_engine_t *e, uint32_t sec)
{
    unsigned idx = sec % PW11_AUTH_WINDOW_S;
    pw11_auth_slot_t *s = &e->auth_slots[idx];
    if (s->sec != sec) {
        memset(s, 0, sizeof(*s));
        s->sec = sec;
    }
    return s;
}

/* The row for one sender of authentication frames, and whether it is new
 * to the window: never seen, or last seen longer ago than the window is. */
static pw11_auth_src_t *auth_src(pw11_engine_t *e, const uint8_t addr[6], uint32_t sec,
                                 bool *is_new)
{
    pw11_auth_src_t *oldest = &e->auth_srcs[0];
    for (unsigned i = 0; i < PW11_MAX_AUTH_SRCS; i++) {
        pw11_auth_src_t *a = &e->auth_srcs[i];
        if (a->in_use && mac_eq(a->addr, addr)) {
            *is_new = sec < a->sec || (sec - a->sec) >= PW11_AUTH_WINDOW_S;
            if (*is_new) {
                a->sae = false;
            }
            a->sec = sec;
            return a;
        }
        if (!a->in_use) {
            if (oldest->in_use) {
                oldest = a;
            }
        } else if (oldest->in_use && a->sec < oldest->sec) {
            oldest = a;
        }
    }
    memset(oldest, 0, sizeof(*oldest));
    memcpy(oldest->addr, addr, 6);
    oldest->sec = sec;
    oldest->in_use = true;
    *is_new = true;
    return oldest;
}

/* ---- observe ----------------------------------------------------------- */

void pw11_observe(pw11_engine_t *e, const pharos_ev_dot11_t *f, uint64_t t_us)
{
    if (!e || !f || f->type != PHAROS_FT_MGMT) return;

    if (e->first_us == 0) e->first_us = t_us;
    e->last_us = t_us;

    if (f->subtype == PHAROS_ST_BEACON || f->subtype == PHAROS_ST_PROBE_RESP) {
        ap_learn(e, f, t_us);
    }

    /* CSA — in beacon, probe response, or action frame. */
    if (f->sec_flags & PHAROS_SEC_F_CSA) {
        add_sat(&e->csa_total);
        bool bad = false;

        if (f->csa_channel == 0 || f->csa_channel > 233u) {
            bad = true;
        }

        if (f->subtype == PHAROS_ST_BEACON ||
            f->subtype == PHAROS_ST_PROBE_RESP) {
            /* A BEACON IS NEVER ENCRYPTED, on any network: that it is
             * "unprotected on a network that requires protection" is true
             * of every beacon such a network sends, switch or no switch. */
            const pw11_ap_t *ap = ap_find(e, f->a3);
            if (!ap || ap->beacons < 2) {
                bad = true;
            }
        } else if (f->subtype == PHAROS_ST_ACTION) {
            /* AS AN ACTION FRAME it is what an access point also sends, so
             * arriving that way is not by itself wrong. It is wrong from an
             * address that has not been heard beaconing; and on a network
             * that requires protected management frames, where this frame
             * is one of the protected kind: encrypted to one client, or
             * carrying the integrity element when sent to everybody.
             *
             * This used to end "bad = true", whatever the lines above it
             * had found. */
            const pw11_ap_t *ap = ap_find(e, f->a2);
            if (!ap || ap->beacons < 2) {
                bad = true;
            } else if ((ap->rsn_high & PHAROS_RSN_F_MFP_REQUIRED) &&
                       !(f->flags & (PHAROS_DOT11_F_PROTECTED | PHAROS_DOT11_F_MFP_SEEN))) {
                bad = true;
            }
        }

        if (bad) {
            count_one(&e->csa_bad, &e->csa_bad_us, t_us);
            e->last_anomaly_us = t_us;
        }
    }

    /* Malformed IE chain. */
    if (f->sec_flags & PHAROS_SEC_F_IE_BAD) {
        count_one(&e->malformed_total, &e->malformed_us, t_us);
        e->last_anomaly_us = t_us;
    }

    /* Authentication frames — flood and SAE commit tracking. */
    /* ONLY WHAT IS SENT TO THE NETWORK, AND EACH FRAME AS ONE THING.
     *
     * The access point answers every authentication, so its own address was
     * a "source" and its own commits were counted against it: three phones
     * joining a WPA3 network came to four sources and six commits, and lit
     * both families. And a commit IS an authentication frame, so one flood
     * of them was two families of evidence for one thing happening.
     *
     * So: frames from the network's own address are not counted, and a WPA3
     * commit counts as a commit and not as an authentication as well.
     *
     * The confirm that follows it carries no flag of its own and IS counted
     * as an authentication frame - from a sender that is already known, so
     * it adds nothing to the count of senders, and twenty of them are
     * twenty frames. Leaving out "whatever else a sender of a commit sends"
     * would have been an excuse the sender writes for itself: one commit,
     * then the flood. */
    if (f->subtype == PHAROS_ST_AUTH) {
        add_sat(&e->auth_total);
        if (!mac_eq(f->a2, f->a3)) {
            const uint32_t sec = sec_of(t_us);
            pw11_auth_slot_t *s = auth_slot(e, sec);
            bool is_new = false;
            pw11_auth_src_t *src = auth_src(e, f->a2, sec, &is_new);
            if (f->sec_flags & PHAROS_SEC_F_SAE_COMMIT) {
                add_sat(&e->sae_total);
                add_sat(&s->sae_commits);
                if (!src->sae) {
                    src->sae = true;
                    add_sat(&s->sae_sources);
                }
            } else {
                add_sat(&s->auths);
                if (is_new) {
                    add_sat(&s->distinct_sources);
                }
            }
        }
    }
}

/* ---- evaluate ---------------------------------------------------------- */

static uint8_t score_csa(uint16_t bad)
{
    if (bad == 0) return 0;
    if (bad >= 5) return 50;
    if (bad >= 2) return 40;
    return 30;
}

static uint8_t score_malformed(uint16_t malformed)
{
    if (malformed == 0) return 0;
    if (malformed >= 5) return 50;
    if (malformed >= 2) return 40;
    return 30;
}

/* A FLOOD IS MANY SENDERS, OR MANY FRAMES. Different addresses is how the
 * tools that invent a client per frame look; three addresses sending three
 * hundred a second is the same attack from a tool that does not bother, and
 * counted by its senders it scored nothing. Fewer than eight senders in
 * five seconds is people arriving. */
static uint8_t score_auth(const pw11_engine_t *e, uint64_t now_us,
                          uint16_t *out_burst)
{
    const uint32_t now_sec = sec_of(now_us);
    uint32_t distinct = 0, frames = 0;
    for (unsigned i = 0; i < PW11_AUTH_WINDOW_S; i++) {
        const pw11_auth_slot_t *s = &e->auth_slots[i];
        if (s->sec != 0 && now_sec - s->sec < PW11_AUTH_WINDOW_S) {
            distinct += s->distinct_sources;
            frames += s->auths;
        }
    }
    *out_burst = (uint16_t)(distinct > UINT16_MAX ? UINT16_MAX : distinct);
    const uint8_t by_senders = distinct < 8 ? 0 : distinct < 16 ? 15 : distinct < 32 ? 35 : 55;
    const uint8_t by_frames = frames < 150 ? 0 : frames < 500 ? 35 : 55;
    return by_senders > by_frames ? by_senders : by_frames;
}

/* GUESSING, OR CLOGGING. A join needs one commit, two when the access point
 * asks for it again with a token, so three a sender is allowed for; what is
 * left over is somebody trying passwords. And sheer number, whoever sends
 * them, is the flood that makes the access point do the expensive half of
 * the exchange for nobody. */
static uint8_t score_sae(const pw11_engine_t *e, uint64_t now_us,
                         uint16_t *out_commits)
{
    const uint32_t now_sec = sec_of(now_us);
    uint32_t total = 0, senders = 0;
    for (unsigned i = 0; i < PW11_AUTH_WINDOW_S; i++) {
        const pw11_auth_slot_t *s = &e->auth_slots[i];
        if (s->sec != 0 && now_sec - s->sec < PW11_AUTH_WINDOW_S) {
            total += s->sae_commits;
            senders += s->sae_sources;
        }
    }
    *out_commits = (uint16_t)(total > UINT16_MAX ? UINT16_MAX : total);
    const uint32_t over = total > 3u * senders ? total - 3u * senders : 0u;
    const uint8_t by_guesses = over < 6 ? 0 : over < 16 ? 20 : over < 31 ? 40 : 55;
    const uint8_t by_number = total < 16 ? 0 : total < 48 ? 20 : total < 128 ? 40 : 55;
    return by_guesses > by_number ? by_guesses : by_number;
}

static uint8_t score_downgrade(uint16_t downgrades)
{
    if (downgrades == 0) return 0;
    if (downgrades >= 5) return 55;
    if (downgrades >= 2) return 45;
    return 35;
}

static unsigned popcount8(uint8_t v)
{
    unsigned n = 0;
    while (v) { n += v & 1u; v >>= 1; }
    return n;
}

uint8_t pw11_ceiling(uint16_t dwell_permil)
{
    if (dwell_permil >= 900u) return PW11_CEILING_MAX;
    if (dwell_permil >= 600u) return PW11_CEILING_HARD_EVIDENCE;
    return 60;
}

static pw11_band_t band_of(uint8_t score)
{
    if (score >= 70) return PW11_BAND_ATTACK_LIKELY;
    if (score >= 40) return PW11_BAND_SUSPICIOUS;
    if (score >= 20) return PW11_BAND_NOTED;
    return PW11_BAND_QUIET;
}

void pw11_evaluate(const pw11_engine_t *e, uint64_t now_us,
                   uint16_t dwell_permil, pw11_verdict_t *out)
{
    if (!e || !out) return;
    memset(out, 0, sizeof(*out));

    /* What is no longer news is not said: see PW11_FORGET_S. */
    out->csa_count = still_news(e->csa_bad_us, now_us) ? e->csa_bad : 0;
    out->malformed_count = still_news(e->malformed_us, now_us) ? e->malformed_total : 0;
    out->downgrade_count = still_news(e->downgrade_us, now_us) ? e->downgrade_total : 0;

    out->c_csa = score_csa(out->csa_count);
    out->c_malformed = score_malformed(out->malformed_count);
    out->c_auth = score_auth(e, now_us, &out->auth_burst);
    out->c_sae = score_sae(e, now_us, &out->sae_commits);
    out->c_downgrade = score_downgrade(out->downgrade_count);
    memcpy(out->downgrade_src, e->downgrade_bssid, 6);
    out->last_anomaly_us = e->last_anomaly_us;

    uint8_t families = 0;
    if (out->c_csa > 0)       families |= PW11_FAM_CSA;
    if (out->c_malformed > 0)  families |= PW11_FAM_MALFORMED;
    if (out->c_auth > 0)      families |= PW11_FAM_AUTH;
    if (out->c_sae > 0)       families |= PW11_FAM_SAE;
    if (out->c_downgrade > 0)  families |= PW11_FAM_DOWNGRADE;
    out->families = families;

    uint16_t raw = (uint16_t)out->c_csa + out->c_malformed +
                   out->c_auth + out->c_sae + out->c_downgrade;
    if (raw > 255u) raw = 255u;
    out->raw_score = (uint8_t)raw;

    unsigned nfam = popcount8(families);
    uint8_t cap;
    if (nfam <= 1) {
        cap = PW11_CAP_ONE_FAMILY;
    } else if (nfam == 2) {
        cap = PW11_CAP_TWO_FAMILIES;
    } else {
        cap = PW11_CEILING_MAX;
    }

    out->ceiling = pw11_ceiling(dwell_permil);
    uint8_t score = (raw > cap) ? cap : (uint8_t)raw;
    if (score > out->ceiling) score = out->ceiling;
    out->score = score;
    out->band = band_of(score);
}

const char *pw11_band_name(pw11_band_t band)
{
    switch (band) {
    case PW11_BAND_QUIET:        return "QUIET";
    case PW11_BAND_NOTED:        return "NOTED";
    case PW11_BAND_SUSPICIOUS:   return "SUSPICIOUS";
    case PW11_BAND_ATTACK_LIKELY: return "ATTACK LIKELY";
    }
    return "UNKNOWN";
}

const char *pw11_band_hint(pw11_band_t band)
{
    switch (band) {
    case PW11_BAND_QUIET:        return "No anomalies detected";
    case PW11_BAND_NOTED:        return "Minor oddity observed";
    case PW11_BAND_SUSPICIOUS:   return "Anomalous frame structure";
    case PW11_BAND_ATTACK_LIKELY: return "Strong evidence of frame injection";
    }
    return "";
}

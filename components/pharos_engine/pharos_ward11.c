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
            if (e->downgrade_total < UINT16_MAX) e->downgrade_total++;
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

static bool auth_src_known(pw11_engine_t *e, const uint8_t addr[6], uint32_t sec)
{
    for (unsigned i = 0; i < PW11_MAX_AUTH_SRCS; i++) {
        if (e->auth_srcs[i].in_use && mac_eq(e->auth_srcs[i].addr, addr)) {
            e->auth_srcs[i].sec = sec;
            return true;
        }
    }
    return false;
}

static void auth_src_add(pw11_engine_t *e, const uint8_t addr[6], uint32_t sec)
{
    pw11_auth_src_t *oldest = NULL;
    for (unsigned i = 0; i < PW11_MAX_AUTH_SRCS; i++) {
        if (!e->auth_srcs[i].in_use) {
            oldest = &e->auth_srcs[i];
            break;
        }
        if (!oldest || e->auth_srcs[i].sec < oldest->sec) {
            oldest = &e->auth_srcs[i];
        }
    }
    if (!oldest) return;
    memcpy(oldest->addr, addr, 6);
    oldest->sec = sec;
    oldest->in_use = true;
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
        e->csa_total++;
        bool bad = false;

        if (f->csa_channel == 0 || f->csa_channel > 233u) {
            bad = true;
        }

        if (f->subtype == PHAROS_ST_BEACON ||
            f->subtype == PHAROS_ST_PROBE_RESP) {
            pw11_ap_t *ap = ap_find(e, f->a3);
            if (!ap || ap->beacons < 2) {
                bad = true;
            }
            if (ap && (ap->rsn_flags & PHAROS_RSN_F_MFP_REQUIRED) &&
                !(f->flags & PHAROS_DOT11_F_PROTECTED)) {
                bad = true;
            }
        } else if (f->subtype == PHAROS_ST_ACTION) {
            if (!ap_find(e, f->a2)) {
                bad = true;
            }
            bad = true;
        }

        if (bad) {
            e->csa_bad++;
            e->last_anomaly_us = t_us;
        }
    }

    /* Malformed IE chain. */
    if (f->sec_flags & PHAROS_SEC_F_IE_BAD) {
        e->malformed_total++;
        e->last_anomaly_us = t_us;
    }

    /* Authentication frames — flood and SAE commit tracking. */
    if (f->subtype == PHAROS_ST_AUTH) {
        e->auth_total++;
        const uint32_t sec = sec_of(t_us);
        pw11_auth_slot_t *s = auth_slot(e, sec);
        s->auths++;

        if (!auth_src_known(e, f->a2, sec)) {
            auth_src_add(e, f->a2, sec);
            s->distinct_sources++;
        }

        if (f->sec_flags & PHAROS_SEC_F_SAE_COMMIT) {
            e->sae_total++;
            s->sae_commits++;
        }
    }
}

/* ---- evaluate ---------------------------------------------------------- */

static uint8_t score_csa(const pw11_engine_t *e)
{
    if (e->csa_bad == 0) return 0;
    if (e->csa_bad >= 5) return 50;
    if (e->csa_bad >= 2) return 40;
    return 30;
}

static uint8_t score_malformed(const pw11_engine_t *e)
{
    if (e->malformed_total == 0) return 0;
    if (e->malformed_total >= 5) return 50;
    if (e->malformed_total >= 2) return 40;
    return 30;
}

static uint8_t score_auth(const pw11_engine_t *e, uint64_t now_us,
                          uint16_t *out_burst, uint8_t target[6])
{
    const uint32_t now_sec = sec_of(now_us);
    uint16_t distinct = 0;
    for (unsigned i = 0; i < PW11_AUTH_WINDOW_S; i++) {
        const pw11_auth_slot_t *s = &e->auth_slots[i];
        if (s->sec != 0 && now_sec - s->sec < PW11_AUTH_WINDOW_S) {
            distinct += s->distinct_sources;
        }
    }
    *out_burst = distinct;
    (void)target;
    if (distinct < 4) return 0;
    if (distinct < 8) return 15;
    if (distinct < 16) return 35;
    return 55;
}

static uint8_t score_sae(const pw11_engine_t *e, uint64_t now_us,
                         uint16_t *out_commits)
{
    const uint32_t now_sec = sec_of(now_us);
    uint16_t total = 0;
    for (unsigned i = 0; i < PW11_AUTH_WINDOW_S; i++) {
        const pw11_auth_slot_t *s = &e->auth_slots[i];
        if (s->sec != 0 && now_sec - s->sec < PW11_AUTH_WINDOW_S) {
            total += s->sae_commits;
        }
    }
    *out_commits = total;
    if (total < 6) return 0;
    if (total < 16) return 20;
    if (total < 31) return 40;
    return 55;
}

static uint8_t score_downgrade(const pw11_engine_t *e)
{
    if (e->downgrade_total == 0) return 0;
    if (e->downgrade_total >= 5) return 55;
    if (e->downgrade_total >= 2) return 45;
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

    out->c_csa = score_csa(e);
    out->c_malformed = score_malformed(e);
    out->c_auth = score_auth(e, now_us, &out->auth_burst, out->auth_target);
    out->c_sae = score_sae(e, now_us, &out->sae_commits);
    out->c_downgrade = score_downgrade(e);

    out->csa_count = e->csa_bad;
    out->malformed_count = e->malformed_total;
    out->downgrade_count = e->downgrade_total;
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

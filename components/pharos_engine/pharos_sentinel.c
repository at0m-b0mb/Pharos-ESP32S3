#include "pharos_sentinel.h"

#include <string.h>

static uint32_t clamp_u32(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static bool mac_eq(const uint8_t *a, const uint8_t *b)
{
    return memcmp(a, b, 6) == 0;
}

static bool ssid_eq(const char *a, uint8_t alen, const char *b, uint8_t blen)
{
    return alen == blen && alen > 0 && memcmp(a, b, alen) == 0;
}

void ps_reset(ps_baseline_t *b)
{
    if (b) {
        memset(b, 0, sizeof(*b));
    }
}

/* The grade of what a network asks for, WPS left out. See ps_record_t. */
static uint8_t posture_score(const pc_ap_t *ap)
{
    pc_ap_t asks = *ap;
    asks.wps_present = false;
    asks.wps_pin = false;
    pc_verdict_t v;
    pc_grade(&asks, &v);
    return v.score;
}

/* Snapshot one observed AP into a baseline record, grading it as we go so the
 * comparison later is against a number rather than a re-derivation. */
static void record_of(ps_record_t *r, const pc_ap_t *ap)
{
    memset(r, 0, sizeof(*r));
    memcpy(r->bssid, ap->bssid, 6);
    r->ssid_len = ap->ssid_len > PC_SSID_MAX ? PC_SSID_MAX : ap->ssid_len;
    memcpy(r->ssid, ap->ssid, r->ssid_len);
    r->ssid[r->ssid_len] = '\0';
    r->channel = ap->channel;

    pc_verdict_t v;
    pc_grade(ap, &v);
    r->grade_score = v.score;
    r->posture_score = posture_score(ap);
    r->wps = ap->wps_present || ap->wps_pin;
    r->mfp = ap->rsn.mfp_capable || ap->rsn.mfp_required;
    r->open = (v.caps_applied & (PC_CAP_OPEN | PC_CAP_WEP)) != 0;
    r->graded = (v.grade != PC_GRADE_UNGRADED);
    r->in_use = true;
}

unsigned ps_adopt(ps_baseline_t *b, const pc_ap_t *aps, unsigned n, uint64_t t_us)
{
    if (!b || !aps) {
        return 0;
    }
    memset(b, 0, sizeof(*b));
    for (unsigned i = 0; i < n && b->n < PS_MAX_BASELINE; i++) {
        record_of(&b->aps[b->n++], &aps[i]);
    }
    b->truncated = n > PS_MAX_BASELINE;
    b->adopted = b->n > 0;
    b->adopted_us = t_us;
    return b->n;
}

unsigned ps_learn(ps_baseline_t *b, const pc_ap_t *aps, unsigned n)
{
    if (!b || !aps || !b->adopted) {
        return 0;
    }
    unsigned added = 0;
    for (unsigned i = 0; i < n; i++) {
        bool held = false;
        for (unsigned k = 0; k < b->n; k++) {
            if (memcmp(b->aps[k].bssid, aps[i].bssid, 6) == 0) {
                held = true;
                /* Remembered before it could be graded: now it can be, so
                 * this is the first time its posture is known at all. */
                if (!b->aps[k].graded) {
                    record_of(&b->aps[k], &aps[i]);
                }
                break;
            }
        }
        if (held) {
            continue;
        }
        if (b->n >= PS_MAX_BASELINE) {
            b->truncated = true; /* here, and not remembered: say so */
            continue;
        }
        record_of(&b->aps[b->n++], &aps[i]);
        added++;
    }
    return added;
}

uint8_t ps_ceiling(const ps_context_t *ctx)
{
    const uint32_t dwell = clamp_u32(ctx ? ctx->dwell_permil : 1000, 1, 1000);
    uint32_t c = 55u + (40u * dwell) / 1000u;
    return (uint8_t)clamp_u32(c, 45u, 95u);
}

static ps_band_t band_of(uint8_t score)
{
    if (score >= 70) return PS_BAND_INVESTIGATE;
    if (score >= 40) return PS_BAND_NOTABLE;
    if (score >= 15) return PS_BAND_DRIFT;
    return PS_BAND_UNCHANGED;
}

static ps_finding_t *add_finding(ps_verdict_t *out, ps_change_t c,
                                 const uint8_t bssid[6], const char *ssid,
                                 uint8_t ssid_len)
{
    if (out->n_findings >= PS_MAX_FINDINGS) {
        out->notes |= PS_NOTE_FULL;
        return NULL;
    }
    ps_finding_t *f = &out->findings[out->n_findings++];
    memset(f, 0, sizeof(*f));
    f->change = c;
    memcpy(f->bssid, bssid, 6);
    const uint8_t n = ssid_len > PC_SSID_MAX ? PC_SSID_MAX : ssid_len;
    if (ssid && n) {
        memcpy(f->ssid, ssid, n);
    }
    f->ssid[n] = '\0';
    return f;
}

void ps_compare(const ps_baseline_t *b, const pc_ap_t *aps, unsigned n,
                const ps_context_t *ctx, ps_verdict_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->headline = "";
    if (!ctx) {
        return;
    }
    out->ceiling = ps_ceiling(ctx);

    const uint32_t dwell = clamp_u32(ctx->dwell_permil, 1, 1000);
    if (dwell < 500) {
        out->notes |= PS_NOTE_THIN_SWEEP;
    }

    if (!b || !b->adopted) {
        out->notes |= PS_NOTE_NO_BASELINE;
        out->band = PS_BAND_UNCHANGED;
        out->headline = "No baseline adopted: nothing to compare against";
        return;
    }
    if (!aps) {
        n = 0;
    }

    uint32_t worst = 0;

    /* --- things present now: NEW, or changed since the baseline ---------- */
    for (unsigned i = 0; i < n; i++) {
        const pc_ap_t *ap = &aps[i];
        const ps_record_t *was = NULL;
        for (unsigned k = 0; k < b->n; k++) {
            if (b->aps[k].in_use && mac_eq(b->aps[k].bssid, ap->bssid)) {
                was = &b->aps[k];
                break;
            }
        }

        pc_verdict_t v;
        pc_grade(ap, &v);
        const bool now_open = (v.caps_applied & (PC_CAP_OPEN | PC_CAP_WEP)) != 0;
        const bool now_mfp = ap->rsn.mfp_capable || ap->rsn.mfp_required;
        const uint8_t now_posture = posture_score(ap);

        if (!was && b->truncated) {
            /* Not in a baseline that could not hold everything: it may be
             * new, it may be one of the radios left out. Nothing is claimed
             * either way, and the verdict says why.
             *
             * WITH ONE EXCEPTION, because passing over every radio made
             * this lens silent in exactly the places with the most to
             * watch. A radio that needs no key, wearing a name whose every
             * remembered radio needed one, is not a sibling that was left
             * out: siblings of one network ask for the same thing. That is
             * the shape of an impostor whatever the baseline could hold,
             * and it goes on to be judged as a newcomer below. */
            bool keyed = false, unkeyed = false;
            for (unsigned k = 0; k < b->n && ap->ssid_len; k++) {
                const ps_record_t *r = &b->aps[k];
                if (!r->in_use || !r->graded ||
                    !ssid_eq(r->ssid, r->ssid_len, ap->ssid, ap->ssid_len)) {
                    continue;
                }
                if (r->open) {
                    unkeyed = true;
                } else {
                    keyed = true;
                }
            }
            if (!(keyed && !unkeyed && now_open && v.grade != PC_GRADE_UNGRADED)) {
                out->notes |= PS_NOTE_BASELINE_CUT;
                continue;
            }
        }
        if (!was) {
            /* A radio we have not seen here before. Ordinary on its own -
             * estates grow, neighbours move in - so it scores low unless it is
             * also weak, or wearing an SSID the baseline already owns, which is
             * the shape of an impersonator rather than a newcomer. */
            uint32_t sev = 15;
            bool reuse = false;
            for (unsigned k = 0; k < b->n; k++) {
                if (!b->aps[k].in_use ||
                    !ssid_eq(b->aps[k].ssid, b->aps[k].ssid_len,
                             ap->ssid, ap->ssid_len)) {
                    continue;
                }
                reuse = true;
                break;
            }
            if (reuse) {
                /* WHOSE RADIO IS WEARING THE NAME?
                 *
                 * A flat penalty here treated two very different events
                 * identically. An estate that adds a second access point to
                 * its mesh produces exactly this shape - same SSID, new
                 * BSSID - and the header says plainly that a new AP should
                 * score low unless it looks like an impersonator. Charging
                 * ordinary growth the full impersonation penalty is the
                 * false positive that teaches an operator to ignore the
                 * finding.
                 *
                 * The manufacturer prefix separates them. A mesh grows with
                 * more of the same hardware; an impersonator brings whatever
                 * they own, and a locally-administered address means the
                 * radio is not even claiming to be a manufactured device -
                 * it is software wearing your network's name. */
                sev += 30;
                out->notes |= PS_NOTE_SSID_REUSE;

                /* A SOFTWARE RADIO WEARING THE ESTATE'S NAME.
                 *
                 * Only ever ADDED, never subtracted, and that asymmetry is
                 * the whole point. A first attempt here also DISCOUNTED a
                 * newcomer that shared a baseline AP's manufacturer prefix,
                 * on the reasoning that a mesh grows with more of the same
                 * hardware. The test refused it, and the test was right: an
                 * OUI is three bytes an attacker types in. Treating a match
                 * as reassurance would have handed the lowest score to the
                 * impersonator who bothered to clone the prefix - rewarding
                 * exactly the more careful adversary.
                 *
                 * A locally-administered address is different in kind. It is
                 * not a claim about a manufacturer that might be false; it is
                 * the radio declining to make one, which is what software
                 * does. That is evidence, so it adds. */
                if ((ap->bssid[0] & 0x02u) != 0) {
                    sev += 8;
                }
            }
            if (now_open) {
                sev += 25;
            }
            sev = clamp_u32(sev, 0, 100);

            ps_finding_t *f = add_finding(out, PS_CHANGE_NEW, ap->bssid,
                                          ap->ssid, ap->ssid_len);
            if (f) {
                f->severity = (uint8_t)sev;
                f->now = v.score;
                f->channel_now = ap->channel;
            }
            out->n_new++;
            if (sev > worst) worst = sev;
            continue;
        }

        /* Same radio as the baseline. What moved? Posture only when BOTH
         * sides were actually graded - see ps_record_t.graded. */
        const bool comparable = was->graded && v.grade != PC_GRADE_UNGRADED;
        if (!comparable) {
            /* fall through to the channel and name checks below */
        } else if (was->posture_score > now_posture || (was->mfp && !now_mfp) ||
            (!was->open && now_open)) {
            /* THE finding that matters. An AP that dropped protection is
             * either a misconfiguration or somebody wearing its address, and
             * both need a human today. Decided on what the network asks
             * for, not on the whole grade: see ps_record_t.posture_score. */
            uint32_t sev;
            if (!was->open && now_open) {
                sev = 90; /* was protected, now needs no key at all */
            } else if (was->mfp && !now_mfp) {
                sev = 75; /* lost 802.11w: deauth attacks work again */
            } else {
                sev = 40u + clamp_u32((uint32_t)(was->posture_score - now_posture), 0, 40);
            }
            ps_finding_t *f = add_finding(out, PS_CHANGE_DOWNGRADE, ap->bssid,
                                          ap->ssid, ap->ssid_len);
            if (f) {
                f->severity = (uint8_t)sev;
                f->was = was->grade_score;
                f->now = v.score;
                f->channel_was = was->channel;
                f->channel_now = ap->channel;
            }
            out->n_downgrade++;
            if (sev > worst) worst = sev;
        } else if (now_posture > was->posture_score) {
            ps_finding_t *f = add_finding(out, PS_CHANGE_UPGRADE, ap->bssid,
                                          ap->ssid, ap->ssid_len);
            if (f) {
                f->severity = 5;
                f->was = was->grade_score;
                f->now = v.score;
            }
            out->n_upgrade++;
            if (worst < 5) worst = 5;
        }

        if (!was->wps && (ap->wps_present || ap->wps_pin)) {
            out->notes |= PS_NOTE_WPS_HEARD;
        }

        if (was->channel != ap->channel && ap->channel) {
            ps_finding_t *f = add_finding(out, PS_CHANGE_MOVED, ap->bssid,
                                          ap->ssid, ap->ssid_len);
            if (f) {
                f->severity = 12;
                f->channel_was = was->channel;
                f->channel_now = ap->channel;
            }
            out->n_moved++;
            if (worst < 12) worst = 12;
        }
        /* A hidden network that later says its name (probe responses carry
         * it) has not been renamed - it has been heard properly. Both sides
         * must have named it for a difference to be a rename. */
        if (!ssid_eq(was->ssid, was->ssid_len, ap->ssid, ap->ssid_len) &&
            was->ssid_len && ap->ssid_len) {
            ps_finding_t *f = add_finding(out, PS_CHANGE_RENAMED, ap->bssid,
                                          ap->ssid, ap->ssid_len);
            if (f) {
                f->severity = 25;
            }
            out->n_renamed++;
            if (worst < 25) worst = 25;
        }
    }

    /* --- baseline entries not heard this sweep: MISSING ------------------ */
    for (unsigned k = 0; k < b->n; k++) {
        if (!b->aps[k].in_use) {
            continue;
        }
        bool seen = false;
        for (unsigned i = 0; i < n; i++) {
            if (mac_eq(aps[i].bssid, b->aps[k].bssid)) {
                seen = true;
                break;
            }
        }
        if (seen) {
            continue;
        }
        /* Scored lowest of everything, and scaled DOWN by how little of the
         * band this sweep heard: on a hopping receiver an AP you did not hear
         * is far more likely to have been missed than removed. */
        uint32_t sev = (8u * dwell) / 1000u;
        ps_finding_t *f = add_finding(out, PS_CHANGE_MISSING, b->aps[k].bssid,
                                      b->aps[k].ssid, b->aps[k].ssid_len);
        if (f) {
            f->severity = (uint8_t)sev;
            f->was = b->aps[k].grade_score;
            f->channel_was = b->aps[k].channel;
        }
        out->n_missing++;
        if (sev > worst) worst = sev;
    }

    /* The estate's score is its worst finding, nudged by how many there are -
     * ten small changes at once is itself worth a look. */
    uint32_t score = worst;
    if (out->n_findings > 3) {
        score += clamp_u32(out->n_findings - 3u, 0, 10);
    }
    score = clamp_u32(score, 0, 100);
    out->raw_score = (uint8_t)score;
    if (score > out->ceiling) {
        score = out->ceiling;
    }
    out->score = (uint8_t)score;
    out->band = band_of(out->score);

    switch (out->band) {
    case PS_BAND_INVESTIGATE:
        out->headline = out->n_downgrade
                            ? "A network is weaker than when you adopted the baseline"
                            : "A new radio here looks wrong";
        break;
    case PS_BAND_NOTABLE:
        out->headline = "Something changed that is worth a look";
        break;
    case PS_BAND_DRIFT:
        out->headline = "Ordinary churn since the baseline";
        break;
    case PS_BAND_UNCHANGED:
    default:
        out->headline = (out->notes & PS_NOTE_BASELINE_CUT)
                            ? "More radios here than the baseline holds: a new one would not show"
                            : "The estate looks as you left it";
        break;
    }
}

const char *ps_change_name(ps_change_t c)
{
    switch (c) {
    case PS_CHANGE_MISSING:   return "MISSING";
    case PS_CHANGE_NEW:       return "NEW";
    case PS_CHANGE_MOVED:     return "MOVED";
    case PS_CHANGE_RENAMED:   return "RENAMED";
    case PS_CHANGE_UPGRADE:   return "UPGRADE";
    case PS_CHANGE_DOWNGRADE: return "DOWNGRADE";
    case PS_CHANGE_NONE:
    default:                  return "-";
    }
}

const char *ps_band_name(ps_band_t band)
{
    switch (band) {
    case PS_BAND_UNCHANGED:   return "UNCHANGED";
    case PS_BAND_DRIFT:       return "DRIFT";
    case PS_BAND_NOTABLE:     return "NOTABLE";
    case PS_BAND_INVESTIGATE: return "INVESTIGATE";
    default:                  return "?";
    }
}

const char *ps_band_advice(ps_band_t band)
{
    switch (band) {
    case PS_BAND_UNCHANGED:
        return "Every radio in the baseline is still here and still configured "
               "the way it was. This receiver hears one channel at a time, so "
               "that is a good sign rather than a guarantee.";
    case PS_BAND_DRIFT:
        return "Small changes only: a radio moved channel, or something new "
               "appeared. Normal for a live estate; worth skimming.";
    case PS_BAND_NOTABLE:
        return "Something changed that a defender should look at: a rename, a "
               "cluster of new radios, or a small drop in posture.";
    case PS_BAND_INVESTIGATE:
        return "A network is materially weaker than your baseline, or a new "
               "radio is wearing a name that belongs to the estate. Treat as a "
               "misconfiguration or an impersonation until you know which.";
    default:
        return "";
    }
}

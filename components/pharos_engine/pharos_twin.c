#include "pharos_twin.h"

#include <string.h>

static uint32_t clamp_u32(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

void pt_profile_reset(pt_profile_t *p)
{
    if (p) {
        memset(p, 0, sizeof(*p));
    }
}

bool pt_profile_add(pt_profile_t *p, const uint8_t bssid[6])
{
    if (!p || !bssid || p->n >= PT_MAX_PROFILE) {
        return false;
    }
    if (pt_profile_contains(p, bssid)) {
        return true;
    }
    memcpy(p->bssid[p->n++], bssid, 6);
    p->loaded = true;
    return true;
}

bool pt_profile_contains(const pt_profile_t *p, const uint8_t bssid[6])
{
    if (!p || !bssid) {
        return false;
    }
    for (unsigned i = 0; i < p->n; i++) {
        if (memcmp(p->bssid[i], bssid, 6) == 0) {
            return true;
        }
    }
    return false;
}

uint8_t pt_ceiling(const pt_context_t *ctx, const pt_profile_t *profile)
{
    const uint32_t dwell = clamp_u32(ctx ? ctx->dwell_permil : 1000, 1, 1000);
    uint32_t c = 55u + (35u * dwell) / 1000u; /* 55..90 */
    if (profile && profile->loaded) {
        /* Knowing which BSSIDs are supposed to be here is real evidence, not
         * an assumption, so it genuinely raises what a verdict may claim. */
        c += 8u;
    }
    return (uint8_t)clamp_u32(c, 45u, 95u);
}

static pt_band_t band_of(uint8_t score)
{
    if (score >= 70) return PT_BAND_TWIN_LIKELY;
    if (score >= 45) return PT_BAND_ANOMALOUS;
    if (score >= 20) return PT_BAND_MIXED;
    return PT_BAND_CONSISTENT;
}

static bool is_locally_administered(const uint8_t bssid[6])
{
    /* Bit 1 of the first octet. Set by software access points - hostapd on a
     * laptop, a phone hotspot - and almost never by shipped infrastructure. */
    return (bssid[0] & 0x02) != 0;
}

/* WHICH ONE, WHEN TWO ARE EQUALLY BAD.
 *
 * Three decisions below pick a single member out of the group: the majority
 * OUI, the most suspicious address, and the weakest member. Each was a strict
 * comparison, so a tie was resolved by whichever happened to sit earlier in
 * the array - and that array is filled in whatever order the scan found
 * things, which is arbitrary and changes between sweeps.
 *
 * The consequence was a verdict that moved while the room did not. The same
 * unchanged environment could score 78 on one sweep and 88 on the next,
 * because a two-way tie for the majority vendor fell the other way and a
 * different member was therefore wearing "a different vendor's address".
 * Crossing a band boundary, that changes the headline word itself - and a
 * detector that changes its mind about a static room teaches an operator to
 * stop believing it.
 *
 * So ties are broken on the data instead: the lowest address wins. It is
 * arbitrary too, but it is arbitrary in the same direction every time, which
 * makes the verdict a function of the group rather than of the scan order. */
static bool addr_lower(const uint8_t *a, const uint8_t *b, unsigned len)
{
    return memcmp(a, b, len) < 0;
}

/* The median level of the suspect's SIBLINGS - everyone in the group but
 * the suspect itself.
 *
 * It used to be the median of the whole group, suspect included. With the
 * commonest evil twin there is - one genuine access point and one copy -
 * the "median" of two was the louder of the two, which is the copy: it was
 * being compared with itself, its excess was always zero, and the family
 * that says "it shouts where its siblings do not" could not fire for the
 * very case it was written for. A two-radio twin therefore stopped at 58
 * however long it was camped on. Found by feeding the drill's twin through
 * the table the way the lens does. */
static int8_t median_rssi_others(const pc_ap_t *aps, unsigned n, unsigned suspect)
{
    int8_t v[PT_MAX_GROUP];
    unsigned m = 0;
    for (unsigned i = 0; i < n; i++) {
        if (i != suspect) {
            v[m++] = aps[i].rssi;
        }
    }
    if (m == 0) {
        return aps[suspect].rssi; /* alone: no excess */
    }
    for (unsigned i = 1; i < m; i++) { /* insertion sort; n <= 16 */
        const int8_t k = v[i];
        unsigned j = i;
        while (j > 0 && v[j - 1] > k) { v[j] = v[j - 1]; j--; }
        v[j] = k;
    }
    return v[m / 2];
}

void pt_evaluate(const pc_ap_t *aps, unsigned n, const pt_profile_t *profile,
                 const pt_context_t *ctx, pt_verdict_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (!aps || !ctx || n == 0) {
        return;
    }
    if (n > PT_MAX_GROUP) {
        n = PT_MAX_GROUP;
    }

    out->members = (uint8_t)n;
    out->ceiling = pt_ceiling(ctx, profile);
    if (!profile || !profile->loaded) {
        out->notes |= PT_NOTE_NO_PROFILE;
    }

    if (n == 1) {
        /* One access point cannot impersonate itself. */
        out->notes |= PT_NOTE_SINGLE;
        out->band = PT_BAND_CONSISTENT;
        return;
    }

    /* ---- grade every member ------------------------------------------ */
    pc_verdict_t grades[PT_MAX_GROUP];
    unsigned graded = 0;
    uint8_t best = 0, worst = 100;
    bool any_open = false, any_protected = false;
    bool any_mfp = false, any_no_mfp = false;
    bool any_sae = false, any_no_sae = false;

    for (unsigned i = 0; i < n; i++) {
        pc_grade(&aps[i], &grades[i]);
        if (grades[i].grade == PC_GRADE_UNGRADED) {
            out->notes |= PT_NOTE_THIN;
            continue;
        }
        graded++;
        if (grades[i].score > best) best = grades[i].score;
        if (grades[i].score < worst) worst = grades[i].score;

        if (grades[i].caps_applied & (PC_CAP_OPEN | PC_CAP_WEP)) {
            any_open = true;
            out->notes |= PT_NOTE_OPEN_MEMBER;
        } else {
            any_protected = true;
        }
        if (aps[i].rsn.mfp_capable || aps[i].rsn.mfp_required) any_mfp = true; else any_no_mfp = true;
        if (aps[i].rsn.has_sae) any_sae = true; else any_no_sae = true;
    }
    if (graded < 2) {
        /* Not enough graded members to compare. Say so rather than scoring. */
        out->notes |= PT_NOTE_THIN;
        out->band = PT_BAND_CONSISTENT;
        return;
    }
    out->best_grade_score = best;
    out->worst_grade_score = worst;

    /* ---- posture: does one member ask for less than its siblings? ----- */
    uint32_t posture = 0;
    if (any_open && any_protected) {
        /* The classic. An unprotected member of a protected SSID is not a
         * configuration nuance; it is the shape of the attack. */
        posture = 40;
    } else {
        const uint32_t gap = (uint32_t)(best - worst);
        posture = (gap * 34u) / 40u;
        if (any_mfp && any_no_mfp) posture += 12; /* one sibling can be deauthed */
        if (any_sae && any_no_sae) posture += 12; /* one sibling accepts WPA2   */
    }
    out->c_posture = (uint8_t)clamp_u32(posture, 0, 40);

    /* ---- identity: does one member wear an address it should not? ----- */
    /* Majority OUI. Multiplicity itself is ignored entirely - a roaming
     * deployment has many BSSIDs and that is not evidence of anything. */
    unsigned best_oui_count = 0;
    uint8_t majority_oui[3] = { 0, 0, 0 };
    for (unsigned i = 0; i < n; i++) {
        unsigned c = 0;
        for (unsigned j = 0; j < n; j++) {
            if (memcmp(aps[i].bssid, aps[j].bssid, 3) == 0) c++;
        }
        if (c > best_oui_count ||
            (c == best_oui_count && best_oui_count > 0 &&
             addr_lower(aps[i].bssid, majority_oui, 3))) {
            best_oui_count = c;
            memcpy(majority_oui, aps[i].bssid, 3);
        }
    }

    unsigned suspect = 0;
    uint32_t suspect_weight = 0;

    for (unsigned i = 0; i < n; i++) {
        uint32_t w = 0;
        if (memcmp(aps[i].bssid, majority_oui, 3) != 0 && best_oui_count > 1) {
            w += 16; /* a different vendor carrying the same name */
        }
        if (is_locally_administered(aps[i].bssid)) {
            w += 18;
            out->notes |= PT_NOTE_LOCAL_MAC;
        }
        if (profile && profile->loaded && !pt_profile_contains(profile, aps[i].bssid)) {
            w += 14; /* the baseline says this radio should not be here */
        }
        if (w > suspect_weight ||
            (w == suspect_weight && w > 0 &&
             addr_lower(aps[i].bssid, aps[suspect].bssid, 6))) {
            suspect_weight = w;
            suspect = i;
        }
    }
    /* With nothing suspicious about any address, the natural suspect is the
     * weakest member - the one an attacker would be impersonating towards.
     * Choosing a suspect first and then measuring its behaviour matters: on
     * a group where every member sits on its own channel, "alone on this
     * channel" is true of everybody and therefore evidence about nobody. */
    if (suspect_weight == 0) {
        uint8_t weakest = 255;
        for (unsigned i = 0; i < n; i++) {
            if (grades[i].grade == PC_GRADE_UNGRADED) continue;
            if (grades[i].score < weakest ||
                (grades[i].score == weakest &&
                 addr_lower(aps[i].bssid, aps[suspect].bssid, 6))) {
                weakest = grades[i].score;
                suspect = i;
            }
        }
    }
    out->c_identity = (uint8_t)clamp_u32(suspect_weight, 0, 30);

    /* ---- behaviour: where the suspect sits, and how loud it is --------- */
    const int8_t med = median_rssi_others(aps, n, suspect);
    uint32_t behaviour = 0;

    /* Alone on a channel none of its siblings use.
     *
     * A SIGNAL TRUE OF EVERYBODY IS EVIDENCE ABOUT NOBODY. On a group where
     * every member sits on its own channel - which is the ordinary 5 and 6
     * GHz plan, and exactly the case the note above the suspect choice
     * warns about - "alone on this channel" is true of whoever was picked,
     * by construction. It scored twelve points for a fact about the band
     * plan rather than about the device, so a normal multi-channel
     * deployment carried a standing twin suspicion.
     *
     * So somebody in the group has to actually share a channel with somebody
     * before being alone on one means anything. That is the same guard shape
     * the identity and clock signals already use: best_oui_count > 1 above,
     * and a minimum of two measured members below. */
    if (n > 2) {
        unsigned same_channel = 0;
        unsigned most_shared = 0;
        for (unsigned i = 0; i < n; i++) {
            unsigned c = 0;
            for (unsigned j = 0; j < n; j++) {
                if (aps[j].channel == aps[i].channel) c++;
            }
            if (c > most_shared) { most_shared = c; }
            if (i == suspect) { same_channel = c; }
        }
        if (same_channel == 1 && most_shared > 1) {
            behaviour += 12;
        }
    }

    /* Signal excess: an evil twin is usually in the room with you, while the
     * real infrastructure is in a ceiling two walls away. */
    const int rssi_excess = (int)aps[suspect].rssi - (int)med;
    out->rssi_excess = (int8_t)clamp_u32((uint32_t)(rssi_excess > 0 ? rssi_excess : 0), 0, 127);
    if (rssi_excess >= 18) {
        behaviour += clamp_u32(12u + (uint32_t)(rssi_excess - 18) / 2u, 12, 18);
    }

    /* Beacon interval divergence: infrastructure from one vendor is set the
     * same everywhere; a laptop's soft AP usually is not. */
    if (aps[suspect].beacon_ms) {
        unsigned differing = 0;
        for (unsigned i = 0; i < n; i++) {
            if (aps[i].beacon_ms && aps[i].beacon_ms != aps[suspect].beacon_ms) {
                differing++;
            }
        }
        if (differing == n - 1) {
            behaviour += 8;
        }
    }

    /* STRUCTURAL DIVERGENCE: the beacon is BUILT differently.
     *
     * The beacon interval above is one configured number. This is the shape of
     * the whole frame. A roaming group is the same hardware running the same
     * configuration, so its members advertise the same feature set - the same
     * HT and VHT elements, the same vendor and WMM blocks, the same extended
     * capabilities - and therefore the same number of elements, frame after
     * frame. Real deployments are boringly consistent in a way that is hard to
     * imitate without meaning to.
     *
     * A member built by other software is not. hostapd and the soft APs that
     * impersonate a network advertise what THEY support, which is rarely what
     * a ceiling-mounted enterprise radio supports.
     *
     * Compared WITHIN the group rather than against an absolute, so it needs
     * no threshold about what a "rich" beacon is and cannot be wrong about an
     * unusual but genuine deployment: every sibling is the control. Only the
     * suspect standing apart from ALL of them counts, and only when there are
     * enough siblings for "all of them" to mean something. */
    /* BUILT DIFFERENTLY. A roaming group is one configuration pushed to
     * every radio, so its beacons carry the same elements; a copy stood up
     * on other hardware or software does not.
     *
     * This used to need three or more members (the suspect against at
     * least two measured siblings), which left out the commonest evil twin
     * there is: ONE genuine access point and ONE copy. With a pair there is
     * exactly one comparison to make, and it is made. It is worth 12 - a
     * family of its own - because it is the third independent thing a
     * two-radio twin can be caught on (after asking for less, and wearing
     * an address no vendor issued), and three families agreeing is what
     * this engine means by "likely". It cannot alarm by itself: without
     * the posture gap the score is capped below, as before. */
    if (aps[suspect].ie_count) {
        unsigned measured = 0, differing = 0;
        for (unsigned i = 0; i < n; i++) {
            if (i == suspect || !aps[i].ie_count) {
                continue;
            }
            measured++;
            const int d = (int)aps[i].ie_count - (int)aps[suspect].ie_count;
            if (d > 3 || d < -3) {
                differing++;
            }
        }
        const unsigned need = (n > 2) ? 2u : 1u;
        if (measured >= need && differing == measured) {
            behaviour += 12;
        }
    }
    out->c_behaviour = (uint8_t)clamp_u32(behaviour, 0, 30);

    out->suspect_index = (uint8_t)suspect;
    memcpy(out->suspect, aps[suspect].bssid, 6);

    /* ---- families and caps --------------------------------------------- */
    if (out->c_posture >= 14) out->families |= PT_FAM_POSTURE;
    if (out->c_identity >= 14) out->families |= PT_FAM_IDENTITY;
    if (out->c_behaviour >= 12) out->families |= PT_FAM_BEHAVIOUR;

    uint32_t raw = (uint32_t)out->c_posture + out->c_identity + out->c_behaviour;
    out->raw_score = (uint8_t)clamp_u32(raw, 0, 100);
    uint32_t score = raw;

    unsigned family_count = 0;
    for (unsigned b = 0; b < 3; b++) {
        if (out->families & (1u << b)) family_count++;
    }

    /* The roaming guard. Same vendor, same posture, nobody using a software
     * address: this is one deployment with many radios, and no number of
     * BSSIDs changes that. */
    if (family_count == 0) {
        out->notes |= PT_NOTE_ROAMING;
        if (score > 19) score = 19;
    }
    if (family_count < 2 && score > 44) {
        score = 44;
    }
    /* An alarm requires the posture family specifically. A different vendor
     * on an odd channel is a different vendor on an odd channel; it becomes
     * impersonation when it also asks for less than its siblings. */
    if (!(out->families & PT_FAM_POSTURE) && score > 59) {
        score = 59;
    }
    if ((out->notes & PT_NOTE_THIN) && score > 59) {
        score = 59;
    }
    if (score > out->ceiling) {
        score = out->ceiling;
    }

    out->score = (uint8_t)score;
    out->band = band_of(out->score);
}

const char *pt_band_name(pt_band_t band)
{
    switch (band) {
    case PT_BAND_CONSISTENT:  return "CONSISTENT";
    case PT_BAND_MIXED:       return "MIXED ESTATE";
    case PT_BAND_ANOMALOUS:   return "ANOMALOUS";
    case PT_BAND_TWIN_LIKELY: return "TWIN LIKELY";
    default:                  return "?";
    }
}

const char *pt_band_advice(pt_band_t band)
{
    switch (band) {
    case PT_BAND_CONSISTENT:
        return "Every radio carrying this name looks like part of the same "
               "deployment. Many BSSIDs on one SSID is roaming, not an attack.";
    case PT_BAND_MIXED:
        return "The radios carrying this name are not identical. Usually a "
               "mixed estate or a migration in progress - worth confirming.";
    case PT_BAND_ANOMALOUS:
        return "One radio does not belong with the others. It is not asking "
               "for less than they do, so this is odd rather than hostile.";
    case PT_BAND_TWIN_LIKELY:
        return "One radio carries this name while asking for materially less "
               "security than its siblings. Do not join it. Preserve the log.";
    default:
        return "";
    }
}

/* ---- the whole table; see pharos_twin.h -------------------------------- */

static bool same_name(const pc_ap_t *a, const pc_ap_t *b)
{
    return a->ssid_len == b->ssid_len && memcmp(a->ssid, b->ssid, a->ssid_len) == 0;
}

static bool is_here(const uint64_t *last_us, unsigned i, uint64_t now_us,
                    uint64_t fresh_us)
{
    return !last_us || now_us <= last_us[i] || now_us - last_us[i] <= fresh_us;
}

bool pt_worst(const pc_ap_t *aps, unsigned n, const pt_profile_t *profile,
              pt_dwell_fn dwell, void *arg, pt_verdict_t *out,
              unsigned *first, unsigned *genuine, unsigned *suspect_at)
{
    return pt_worst_heard(aps, NULL, n, 0, 0, profile, dwell, arg, out, first,
                          genuine, suspect_at);
}

bool pt_worst_heard(const pc_ap_t *aps, const uint64_t *last_us, unsigned n,
                    uint64_t now_us, uint64_t fresh_us, const pt_profile_t *profile,
                    pt_dwell_fn dwell, void *arg, pt_verdict_t *out,
                    unsigned *first, unsigned *genuine, unsigned *suspect_at)
{
    pt_verdict_t worst;
    memset(&worst, 0, sizeof(worst));
    unsigned w_first = 0, w_gen = 0, w_sus = 0;
    bool any = false;
    for (unsigned i = 0; aps && i < n; i++) {
        if (aps[i].ssid_len == 0 || !is_here(last_us, i, now_us, fresh_us)) {
            continue; /* hidden networks cannot be grouped by name */
        }
        bool seen = false;
        for (unsigned k = 0; k < i && !seen; k++) {
            seen = aps[k].ssid_len && is_here(last_us, k, now_us, fresh_us) &&
                   same_name(&aps[k], &aps[i]);
        }
        if (seen) {
            continue;
        }
        pc_ap_t group[PT_MAX_GROUP];
        unsigned at[PT_MAX_GROUP];
        unsigned g = 0;
        for (unsigned j = i; j < n && g < PT_MAX_GROUP; j++) {
            if (aps[j].ssid_len && is_here(last_us, j, now_us, fresh_us) &&
                same_name(&aps[j], &aps[i])) {
                at[g] = j;
                group[g++] = aps[j];
            }
        }
        if (g < 2) {
            continue;
        }
        /* Who the suspect is does not depend on the dwell - only how much
         * may be claimed about it does. So: find it, then judge again with
         * the share of ITS channel. */
        pt_context_t ctx = { .dwell_permil = 1000 };
        pt_verdict_t v;
        pt_evaluate(group, g, profile, &ctx, &v);
        const unsigned si = (v.suspect_index < g) ? v.suspect_index : 0u;
        if (dwell) {
            ctx.dwell_permil = dwell(group[si].channel, arg);
            pt_evaluate(group, g, profile, &ctx, &v);
        }
        if (!any || v.score > worst.score) {
            any = true;
            worst = v;
            w_first = i;
            w_sus = at[(v.suspect_index < g) ? v.suspect_index : si];
            w_gen = i;
            for (unsigned k = 0; k < g; k++) {
                if (at[k] != w_sus) {
                    w_gen = at[k];
                    break;
                }
            }
        }
    }
    if (out) *out = worst;
    if (first) *first = w_first;
    if (genuine) *genuine = w_gen;
    if (suspect_at) *suspect_at = w_sus;
    return any;
}

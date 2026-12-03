#include "pharos_census.h"

#include <string.h>

static uint8_t clamp8(int v, int lo, int hi)
{
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    return (uint8_t)v;
}

/* How many times a network must be heard before it is graded at all. The
 * table uses the same number to tell a row that has been established from
 * one that has only been glimpsed. */
#define GATE_BEACONS 3u

static pc_grade_t grade_of(uint8_t score)
{
    if (score >= 95) return PC_GRADE_A_PLUS;
    if (score >= 88) return PC_GRADE_A;
    if (score >= 78) return PC_GRADE_B;
    if (score >= 68) return PC_GRADE_C;
    if (score >= 58) return PC_GRADE_D;
    if (score >= 48) return PC_GRADE_E;
    return PC_GRADE_F;
}

void pc_grade(const pc_ap_t *ap, pc_verdict_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->headline = "";
    if (!ap) {
        return;
    }

    /* Honesty gate. One beacon is a glimpse: element chains get truncated,
     * a transition-mode network may have been heard on its weaker half, and
     * a hidden network says almost nothing on its first frame. Below three
     * beacons the engine declines to grade rather than guessing. */
    if (ap->beacons < GATE_BEACONS) {
        out->notes |= PC_NOTE_THIN;
        out->grade = PC_GRADE_UNGRADED;
        out->headline = "Heard too briefly to grade - stay in range";
        return;
    }

    if (ap->hidden) {
        out->notes |= PC_NOTE_HIDDEN;
    }
    if (ap->dropped && ap->two_way >= 2u) {
        /* The stronger posture keeps coming back and keeps being
         * contradicted: see pc_ap_observe(). */
        out->notes |= PC_NOTE_TWO_SENDERS;
    }

    const bool has_rsn = ap->rsn.has_rsn;
    const bool open = !ap->privacy && !has_rsn && !ap->wpa1_ie;
    const bool wep = ap->privacy && !has_rsn && !ap->wpa1_ie;
    const bool wpa1_only = ap->wpa1_ie && !has_rsn;

    /* ---- authentication: what it takes to get on (45) ---------------- */
    int auth = 0;
    if (open) {
        auth = 0;
        out->caps_applied |= PC_CAP_OPEN;
        out->headline = "Open network - no key, no protection, anyone within range";
    } else if (wep) {
        auth = 2;
        out->caps_applied |= PC_CAP_WEP;
        out->headline = "WEP - broken since 2001 and crackable in minutes";
    } else if (wpa1_only) {
        auth = 8;
        out->caps_applied |= PC_CAP_WPA1;
        out->headline = "Original WPA only - superseded twice over";
    } else if (ap->rsn.has_owe) {
        auth = 18;
        out->notes |= PC_NOTE_OWE;
        out->headline = "Encrypted but unauthenticated - anyone may still join";
    } else if (ap->akm_8021x) {
        auth = 38;
        out->notes |= PC_NOTE_ENTERPRISE;
        out->headline = "Enterprise authentication - per-user credentials";
    } else if (ap->rsn.has_sae && ap->rsn.has_psk) {
        auth = 36;
        out->notes |= PC_NOTE_TRANSITION;
        /* Not merely a deduction: a ceiling. See PC_CAP_TRANSITION - the WPA2
         * path is still open, so the handshake is still capturable, and a
         * network that graded A while an attack this device can SEE would
         * land on it was overstating its own safety. */
        out->caps_applied |= PC_CAP_TRANSITION;
        out->headline = "WPA3 transition mode - a client can still be pushed to WPA2";
    } else if (ap->rsn.has_sae) {
        auth = 45;
        out->headline = "WPA3-Personal - offline password guessing does not work here";
    } else if (ap->rsn.has_psk) {
        auth = 28;
        out->headline = "WPA2-Personal - the handshake can be captured and attacked offline";
    } else {
        /* RSN present but no AKM we recognise. Do not invent a grade. */
        out->notes |= PC_NOTE_THIN;
        out->grade = PC_GRADE_UNGRADED;
        out->headline = "Unrecognised authentication - not graded";
        return;
    }
    out->c_auth = clamp8(auth, 0, 45);

    /* ---- management frame protection (25) ---------------------------- */
    int mfp = 0;
    if (ap->rsn.mfp_required) {
        mfp = 25;
    } else if (ap->rsn.mfp_capable) {
        mfp = 12;
    } else {
        mfp = 0;
        if (!open && !wep) {
            /* The tie to pharos_watch: without 802.11w, the deauthentication
             * flood the Watch lens grades will actually disconnect clients
             * here. That is a hard limit on how good this network can be. */
            out->caps_applied |= PC_CAP_NO_MFP;
        }
    }
    out->c_mfp = clamp8(mfp, 0, 25);

    /* ---- cipher (15) -------------------------------------------------- */
    int cipher = 0;
    if (ap->ccmp_pairwise && ap->tkip_pairwise) {
        cipher = 6;
        out->caps_applied |= PC_CAP_TKIP;
    } else if (ap->ccmp_pairwise) {
        cipher = 15;
    } else if (ap->tkip_pairwise) {
        cipher = 0;
        out->caps_applied |= PC_CAP_TKIP;
    } else if (open) {
        cipher = 0;
    }
    out->c_cipher = clamp8(cipher, 0, 15);

    /* ---- exposure (15) ------------------------------------------------ */
    int exposure = 15;
    if (ap->wps_pin) {
        exposure = 0;
        out->caps_applied |= PC_CAP_WPS_PIN;
    } else if (ap->wps_present) {
        exposure = 8;
    }
    out->c_exposure = clamp8(exposure, 0, 15);

    int score = out->c_auth + out->c_mfp + out->c_cipher + out->c_exposure;
    out->raw_score = clamp8(score, 0, 100);

    /* ---- ceilings ------------------------------------------------------
     * Some weaknesses are not gradual. A network with no authentication is
     * not a C with points off; the first person to walk past is inside. */
    if (out->caps_applied & (PC_CAP_OPEN | PC_CAP_WEP)) {
        if (score > 20) score = 20;
    }
    if (out->caps_applied & PC_CAP_WPA1) {
        if (score > 47) score = 47; /* top of F */
    }
    if (out->caps_applied & PC_CAP_TKIP) {
        if (score > 57) score = 57; /* top of E */
    }
    if (out->caps_applied & PC_CAP_WPS_PIN) {
        if (score > 67) score = 67; /* top of D: a known eight-digit bypass */
    }
    if (out->caps_applied & PC_CAP_NO_MFP) {
        if (score > 77) score = 77; /* top of C: deauth floods work here */
    }
    if (out->caps_applied & PC_CAP_TRANSITION) {
        /* Top of B: the handshake is still capturable on the WPA2 path. */
        if (score > 87) score = 87;
    }

    out->score = clamp8(score, 0, 100);
    out->grade = grade_of(out->score);

    if (out->grade == PC_GRADE_A_PLUS) {
        out->headline = "WPA3 with protected management frames - the attacks this "
                        "device can see would not land";
    }
}

const char *pc_grade_name(pc_grade_t g)
{
    switch (g) {
    case PC_GRADE_A_PLUS:  return "A+";
    case PC_GRADE_A:       return "A";
    case PC_GRADE_B:       return "B";
    case PC_GRADE_C:       return "C";
    case PC_GRADE_D:       return "D";
    case PC_GRADE_E:       return "E";
    case PC_GRADE_F:       return "F";
    case PC_GRADE_UNGRADED:
    default:               return "--";
    }
}

const char *pc_grade_advice(const pc_verdict_t *v)
{
    if (!v) {
        return "";
    }
    if (v->grade == PC_GRADE_UNGRADED) {
        return "Stay in range long enough to hear three beacons.";
    }
    /* Report the ceiling that actually bound the score, worst first: one
     * thing to fix beats a list nobody works through. */
    if (v->caps_applied & PC_CAP_OPEN) {
        return "Anything sent here is readable by anyone in range. Add WPA3, "
               "or WPA2 if the clients cannot manage it.";
    }
    if (v->caps_applied & PC_CAP_WEP) {
        return "WEP is not a weak key, it is a broken design. Replace it today.";
    }
    if (v->caps_applied & PC_CAP_WPA1) {
        return "Original WPA. Move to WPA2-CCMP at minimum, WPA3 if the "
               "hardware allows.";
    }
    if (v->caps_applied & PC_CAP_TKIP) {
        return "TKIP is offered. Disable it - mixed mode drags the whole "
               "network down to its weakest cipher.";
    }
    if (v->caps_applied & PC_CAP_WPS_PIN) {
        return "WPS PIN is advertised. It is an eight-digit bypass of whatever "
               "passphrase you chose. Turn it off.";
    }
    if (v->caps_applied & PC_CAP_TRANSITION) {
        return "WPA2 is still accepted here, so the handshake is still catchable";
    }
    if (v->caps_applied & PC_CAP_NO_MFP) {
        return "No 802.11w. Clients here can be disconnected by anyone with a "
               "radio. Enable protected management frames.";
    }
    if (v->notes & PC_NOTE_TRANSITION) {
        return "WPA3 transition mode still accepts WPA2. Once every client "
               "supports SAE, turn the transition off.";
    }
    return "Nothing this device can see would improve the posture further. "
           "That is not the same as no exposure.";
}

int pc_compare(const pc_ap_t *a, const pc_verdict_t *va,
               const pc_ap_t *b, const pc_verdict_t *vb)
{
    if (!a || !b || !va || !vb) {
        return 0;
    }
    /* Ungraded networks sort last: they are not "good", they are unknown,
     * and putting them at the top would bury the real findings. */
    const bool a_un = va->grade == PC_GRADE_UNGRADED;
    const bool b_un = vb->grade == PC_GRADE_UNGRADED;
    if (a_un != b_un) {
        return a_un ? 1 : -1;
    }
    if (va->grade != vb->grade) {
        return (int)va->grade - (int)vb->grade; /* worst grade first */
    }
    if (a->rssi != b->rssi) {
        return (int)b->rssi - (int)a->rssi; /* strongest first */
    }
    return memcmp(a->bssid, b->bssid, 6);
}

/* ---- the table; see pharos_census.h ----------------------------------- */

/* Write a posture into the row, given as the frame flags that describe it. */
static void posture_set(pc_ap_t *ap, uint8_t rf, uint8_t sf)
{
    const bool has_rsn = (rf & PHAROS_RSN_F_PRESENT) != 0;
    const bool wpa1 = (sf & PHAROS_SEC_F_WPA1_IE) != 0;
    const bool tkip = (sf & PHAROS_SEC_F_TKIP) != 0;
    const bool ccmp = (sf & PHAROS_SEC_F_CCMP) != 0;

    ap->privacy = (rf & PHAROS_RSN_F_PRIVACY) != 0; /* the capability bit */
    ap->rsn.has_rsn = has_rsn;
    ap->rsn.mfp_capable  = has_rsn && (rf & PHAROS_RSN_F_MFP_CAPABLE) != 0;
    ap->rsn.mfp_required = has_rsn && (rf & PHAROS_RSN_F_MFP_REQUIRED) != 0;
    ap->rsn.has_sae = has_rsn && (rf & PHAROS_RSN_F_SAE) != 0;
    ap->rsn.has_psk = has_rsn && (rf & PHAROS_RSN_F_PSK) != 0;
    ap->rsn.has_owe = has_rsn && (rf & PHAROS_RSN_F_OWE) != 0;
    ap->akm_8021x = has_rsn && (sf & PHAROS_SEC_F_AKM_8021X) != 0;
    ap->wpa1_ie = wpa1;
    /* The ciphers, from whichever element offers them. WPA/WPA2 mixed mode
     * is an RSN element with CCMP and a legacy WPA element with TKIP: a
     * client may still join under the second, so TKIP there is TKIP on
     * offer. An RSN element whose list was not read is taken as CCMP, as
     * before; a legacy element alone is not given the benefit. */
    ap->tkip_pairwise = (has_rsn || wpa1) && tkip;
    ap->ccmp_pairwise = (has_rsn && (ccmp || !tkip)) || (wpa1 && ccmp);

    ap->pos_rsn = rf;
    ap->pos_sec = sf;
    ap->pos_known = true;
    ap->alt_n = 0;
}

/* The kind of protection a posture is: none, WEP, original WPA, RSN. */
static unsigned posture_kind(uint8_t rf, uint8_t sf)
{
    if (rf & PHAROS_RSN_F_PRESENT) return 3;
    if (sf & PHAROS_SEC_F_WPA1_IE) return 2;
    if (rf & PHAROS_RSN_F_PRIVACY) return 1;
    return 0;
}

/* Does this posture ask for less than the one the row holds? The kind of
 * protection decides first. Within one kind it is the grade - the same one
 * the operator is shown, so "weaker" here cannot disagree with the list.
 * A posture that cannot be graded is never called weaker: not knowing is
 * not a reason to take protection away. */
static bool posture_weaker(const pc_ap_t *ap, uint8_t rf, uint8_t sf)
{
    const unsigned held = posture_kind(ap->pos_rsn, ap->pos_sec);
    const unsigned heard = posture_kind(rf, sf);
    if (held != heard) {
        return heard < held;
    }
    pc_ap_t a = *ap, b = *ap;
    posture_set(&a, ap->pos_rsn, ap->pos_sec);
    posture_set(&b, rf, sf);
    a.beacons = b.beacons = GATE_BEACONS;
    pc_verdict_t va, vb;
    pc_grade(&a, &va);
    pc_grade(&b, &vb);
    return va.grade != PC_GRADE_UNGRADED && vb.grade != PC_GRADE_UNGRADED &&
           vb.score < va.score;
}

/* What one weaker beacon weighs against the beacons that still agree with
 * the row: each of those takes one back. So three weaker beacons in a row
 * are believed at once, one in five within a couple of seconds, and fewer
 * than one in sixteen never - which is what keeps a single damaged frame,
 * or one every few minutes, from mattering. */
#define POSTURE_STEP 16u

/* One frame's posture against the row's. See the note in pharos_census.h. */
static void posture_hear(pc_ap_t *ap, uint8_t rf, uint8_t sf, bool probe_resp)
{
    if (!ap->pos_known) {
        posture_set(ap, rf, sf);
        return;
    }
    if (rf == ap->pos_rsn && sf == ap->pos_sec) {
        if (!ap->alt_n) {
            return;
        }
        if (ap->alt_weaker) {
            ap->alt_n--;
        } else {
            /* A run of something stronger, broken by the row's own posture.
             * After a drop that is the old posture still on the air beside
             * the new one: two transmitters, not one that changed. */
            ap->alt_n = 0;
            if (ap->dropped && ap->two_way < 0xFFu) {
                ap->two_way++;
            }
        }
        return;
    }

    const bool weaker = posture_weaker(ap, rf, sf);
    if (weaker && probe_resp) {
        return;
    }
    if (!ap->alt_n || rf != ap->alt_rsn || sf != ap->alt_sec || weaker != ap->alt_weaker) {
        ap->alt_rsn = rf;
        ap->alt_sec = sf;
        ap->alt_weaker = weaker;
        ap->alt_n = 0;
    }
    if (weaker) {
        ap->alt_n = (uint8_t)(ap->alt_n + POSTURE_STEP);
        if (ap->alt_n >= PC_POSTURE_BEACONS * POSTURE_STEP) {
            posture_set(ap, rf, sf);
            ap->dropped = true;
            ap->two_way = 0;
        }
    } else {
        ap->alt_n++;
        if (ap->alt_n >= (ap->dropped ? PC_REGAIN_BEACONS : PC_POSTURE_BEACONS)) {
            posture_set(ap, rf, sf);
            ap->dropped = false;
            ap->two_way = 0;
        }
    }
}

void pc_ap_observe(pc_ap_t *ap, const pharos_ev_dot11_t *f)
{
    if (!ap || !f) {
        return;
    }
    if (ap->beacons < 0xFFFFu) {
        ap->beacons++; /* a table that lives for hours must not wrap to zero */
    }
    ap->rssi = f->rssi;
    ap->channel = f->ap_channel ? f->ap_channel : f->channel; /* the AP's own */
    if (f->ie_count) {
        ap->ie_count = f->ie_count;
    }
    if (f->ssid_len) {
        const uint8_t n = f->ssid_len > PC_SSID_MAX ? PC_SSID_MAX : f->ssid_len;
        memcpy(ap->ssid, f->ssid, n);
        ap->ssid[n] = '\0';
        ap->ssid_len = n;
        ap->hidden = false;
    } else if (ap->ssid_len == 0) {
        ap->hidden = true; /* beaconing without a name */
    }
    posture_hear(ap, (uint8_t)(f->rsn_flags & (uint8_t)~PHAROS_RSN_F_WPS), f->sec_flags,
                 f->subtype == PHAROS_ST_PROBE_RESP);
    /* Sticky: some routers put WPS in their probe responses and not their
     * beacons (or the reverse), so its absence from one frame says nothing. */
    if (f->rsn_flags & PHAROS_RSN_F_WPS) {
        ap->wps_present = true;
    }
    if (f->flags & PHAROS_DOT11_F_MFP_SEEN) {
        ap->rsn.mfp_capable = true;
    }
}

unsigned pc_table_find(const pc_ap_t *aps, unsigned n, const uint8_t bssid[6])
{
    for (unsigned i = 0; aps && bssid && i < n; i++) {
        if (memcmp(aps[i].bssid, bssid, 6) == 0) {
            return i;
        }
    }
    return n;
}

/* Does another graded row carry this row's name? */
static bool shares_a_name(const pc_ap_t *aps, unsigned n, unsigned i)
{
    if (!aps[i].ssid_len) {
        return false;
    }
    for (unsigned k = 0; k < n; k++) {
        if (k != i && aps[k].beacons >= GATE_BEACONS &&
            aps[k].ssid_len == aps[i].ssid_len &&
            memcmp(aps[k].ssid, aps[i].ssid, aps[i].ssid_len) == 0) {
            return true;
        }
    }
    return false;
}

/* The row a full table gives up. The order, and why, is in the note on
 * pc_table_admit() in the header. */
static unsigned table_victim(const pc_ap_t *aps, const uint64_t *last_us, unsigned n,
                             unsigned cap)
{
    unsigned thin = 0, thin_at = n;
    for (unsigned i = 0; i < n; i++) {
        if (aps[i].beacons < GATE_BEACONS) {
            thin++;
            if (thin_at == n || last_us[i] < last_us[thin_at]) {
                thin_at = i;
            }
        }
    }
    if (thin > cap / 4u) {
        return thin_at;
    }
    unsigned single_at = n, group_at = n;
    for (unsigned i = 0; i < n; i++) {
        if (aps[i].beacons < GATE_BEACONS) {
            continue;
        }
        unsigned *at = shares_a_name(aps, n, i) ? &group_at : &single_at;
        if (*at == n || last_us[i] < last_us[*at]) {
            *at = i;
        }
    }
    const unsigned graded_at = (single_at < n) ? single_at : group_at;
    if (graded_at == n) {
        return (thin_at < n) ? thin_at : 0u;
    }
    /* A glimpsed row that has waited longer than the graded one is not
     * still arriving: it goes, as it always did. */
    if (thin_at < n && last_us[thin_at] < last_us[graded_at]) {
        return thin_at;
    }
    return graded_at;
}

unsigned pc_table_admit(pc_ap_t *aps, uint64_t *last_us, unsigned *n, unsigned cap,
                        const uint8_t bssid[6], uint64_t now_us)
{
    if (!aps || !last_us || !n || !cap || !bssid) {
        return 0;
    }
    unsigned i = pc_table_find(aps, *n, bssid);
    if (i == *n) {
        if (*n < cap) {
            i = (*n)++;
        } else {
            i = table_victim(aps, last_us, *n, cap);
        }
        memset(&aps[i], 0, sizeof(aps[i]));
        memcpy(aps[i].bssid, bssid, 6);
    }
    last_us[i] = now_us;
    return i;
}

unsigned pc_table_age(pc_ap_t *aps, uint64_t *last_us, unsigned n,
                      uint64_t now_us, uint64_t max_age_us)
{
    if (!aps || !last_us) {
        return 0;
    }
    unsigned keep = 0;
    for (unsigned i = 0; i < n; i++) {
        if (now_us > last_us[i] && now_us - last_us[i] > max_age_us) {
            continue;
        }
        if (keep != i) {
            aps[keep] = aps[i];
            last_us[keep] = last_us[i];
        }
        keep++;
    }
    for (unsigned i = keep; i < n; i++) {
        memset(&aps[i], 0, sizeof(aps[i]));
        last_us[i] = 0;
    }
    return keep;
}

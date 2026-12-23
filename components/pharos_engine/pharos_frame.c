/*
 * pharos_frame - one received 802.11 frame, read into an event.
 * See pharos_frame.h for what this is and where it came from.
 *
 * The comments below were written in the radio callback, each when
 * something on the air had been read wrongly. They moved here with the
 * code they explain; test/host/test_frame.c holds a frame for each.
 */
#include "pharos_frame.h"

#include <stdio.h>
#include <string.h>

#include "pharos_dot11.h"

pfr_result_t pfr_read(const pfr_ctx_t *ctx, const uint8_t *frame, size_t sig_len,
                      uint64_t t_us, pfr_frame_t *out)
{
    if (!frame || !out) {
        return PFR_NOTHING;
    }
    pair_talk_t *const talk = ctx ? ctx->talk : NULL;
    pwps_seen_t *const seen = ctx ? ctx->wps_seen : NULL;

    memset(&out->ev, 0, sizeof(out->ev));
    out->has_wps = false;
    out->has_beacon_tu = false;
    out->beacon_tu = 0;

    const uint8_t *payload = frame;
    /* THE LAST FOUR BYTES ARE NOT THE FRAME.
     *
     * sig_len counts the frame check sequence, and every walk below took
     * those four bytes for one more information element. Mostly that was
     * an element nobody asked about. But a tail that began 30 00 was read
     * as an RSN element on an open network, DE as the vendor marker Rival
     * looks for, 4C with the right length as a management MIC - on about
     * one beacon in eighty-five the element count was one too high, and
     * a few times an hour something was "seen" that no access point sent.
     *
     * Measured on this board, not taken from the header: of 480 beacons
     * and probe responses in a row, the element chain ended exactly four
     * bytes short of sig_len on all 480 and filled it on none. (The four
     * bytes handed over are not a checksum that verifies, so they are of
     * no use for anything else either.) */
    if (sig_len < 4u) {
        return PFR_NOTHING;
    }
    const size_t len = sig_len - 4u;

    pharos_ev_dot11_t *const d = &out->ev.u.dot11;
    out->ev.t_us = t_us;
    out->ev.type = PHAROS_EV_DOT11;

    if (!pharos_dot11_parse_header(payload, len, d)) {
        return PFR_NOTHING;
    }

    /* DATA FRAMES NOBODY HOLDING THE RADIO ASKED FOR. They are here for the
     * detectors that overhear, and those need two things from them: every
     * handshake message, and one frame now and then to say that a radio is
     * talking at all. The rest are dropped here, before the element walks -
     * and before the caller's meters and its ring: under a lens that asked
     * for management frames only, its dwell figures and its ring must look
     * as they always did. */
    if (talk && d->type == PHAROS_FT_DATA) {
        pharos_eapol_t eap;
        if (!pharos_dot11_eapol(payload, len, &eap) &&
            !pair_talk_due(talk, d->a1, d->a2, (uint32_t)(t_us / 1000ull))) {
            return PFR_THINNED;
        }
    }

    uint16_t reason = 0;
    if (pharos_dot11_reason(payload, len, d, &reason)) {
        d->reason_or_status = reason;
    }

    /* Name and security posture, for the three subtypes that carry them.
     *
     * This is the frame body, so it belongs in a hot path only because the
     * alternative was worse: without it EVERY name-dependent lens was inert -
     * Census graded nothing (pc_grade declines without an RSN element) and Twin
     * grouped nothing (every SSID it was handed was empty). Both walks are
     * bounds-checked and stop at the first malformed element, and only three
     * subtypes pay for them. */
    if (d->type == PHAROS_FT_MGMT && len > 24u) {
        const uint8_t *body = payload + 24;
        const size_t blen = len - 24u;
        const uint8_t st = d->subtype;
        /* HAS_FIXED MEANS THE FIXED PARAMETERS ARE ACTUALLY THERE.
         *
         * This used to mean only "this subtype carries a 12-byte fixed block",
         * which is a statement about the STANDARD rather than about the frame
         * in hand. Every element walk below takes its start offset into a
         * function that guards itself - pharos_dot11_find_ie_from() and
         * _ie_count() both open with `if (!body || len < start) return` - so a
         * body shorter than 12 stopped them cleanly. One call did the
         * arithmetic itself, and `blen - 12u` is unsigned.
         *
         * A 28-byte beacon gives blen = 4, so blen - 12u wraps, truncates to
         * 65528, and pwps_parse walks up to 64 KB past the driver's receive
         * buffer from inside the promiscuous callback. That is one frame, sent
         * by anyone, against a detector whose entire job is to keep listening
         * while somebody is attacking the air - and reading adjacent RAM into
         * a vendor string that is then drawn on the glass and written into a
         * report.
         *
         * Folding the length check into has_fixed fixes it for the call that
         * was wrong and for any future one: inside this block the fixed
         * parameters are now guaranteed present, so `blen - 12` cannot
         * underflow. A runt beacon simply carries no elements, which is the
         * correct reading of it. */
        /* Two separate facts, because conflating them is what went wrong.
         *
         * WHICH OFFSET the elements start at is a property of the SUBTYPE: a
         * beacon and a probe response carry 12 bytes of fixed parameters
         * first; a probe request does not. WHETHER they are reachable is a
         * property of THIS FRAME.
         *
         * Folding the length test into has_fixed closes the underflow but
         * quietly answers the first question wrongly for a runt beacon - the
         * walk would start at 0 and read timestamp bytes as an SSID. Keeping
         * them apart means a short frame parses no elements, which is the only
         * honest reading of it. */
        size_t ie_off = 0, ie_len = 0;
        const bool has_fixed =
            pharos_dot11_ie_window(st, blen, &ie_off, &ie_len);
        const bool subtype_fixed = pharos_dot11_body_is_ie_chain(st);

        /* IS THIS DISCONNECT ACTUALLY PROTECTED?
         *
         * 802.11w protects UNICAST robust management frames with CCMP, which
         * sets the Protected Frame bit. It protects GROUP-ADDRESSED ones with
         * BIP, which does not: the body is never encrypted, the bit stays 0,
         * and the protection is an appended Management MIC element (ID 76).
         *
         * Nothing here parsed that element, so PHAROS_DOT11_F_MFP_SEEN was
         * only ever set by the synthetic scenario generator - three lenses
         * read a flag that is always zero on real air. Watch then read a clear
         * Protected bit as PROOF of forgery, which made every legitimate
         * broadcast deauth an 802.11w access point sends while rebooting or
         * steering a band into the single strongest claim this device can
         * make, with the confidence ceiling raised to match.
         *
         * A detector must not read its own missing instrumentation as a
         * finding. The element is two bytes past the reason code and the walk
         * is the same bounds-checked one every other element uses. */
        if (st == PHAROS_ST_DEAUTH || st == PHAROS_ST_DISASSOC) {
            uint8_t mlen = 0;
            const uint8_t *mmie =
                pharos_dot11_find_ie_from(body, blen, 2u, 76u, &mlen);
            /* 16 for BIP-CMAC-128, 24 for the GMAC variants. A length this
             * element cannot legitimately have is not an MMIE. */
            if (mmie && (mlen == 16u || mlen == 24u)) {
                d->flags |= PHAROS_DOT11_F_MFP_SEEN;
            }
        }

        if (blen >= ie_off && (subtype_fixed || st == PHAROS_ST_PROBE_REQ)) {
            /* Probe REQUESTS carry no fixed parameters; starting the walk 12
             * bytes in would skip their first element, which is the SSID - the
             * only one that matters. */
            /* How richly dressed the frame is, from the same walk. A real
             * access point carries a dozen elements or more; a hand-built
             * flood frame carries the three that make a phone list the name. */
            d->ie_count = pharos_dot11_ie_count(body, blen, ie_off);

            uint8_t ie_len = 0;
            const uint8_t *ssid = pharos_dot11_find_ie_from(
                body, blen, ie_off, PHAROS_IE_SSID, &ie_len);
            if (ssid && ie_len) {
                /* Somebody else's text, cleaned at the one door it comes in
                 * through. See pharos_copy_printable(). */
                d->ssid_len = (uint8_t)pharos_copy_printable(
                    d->ssid, (unsigned)sizeof d->ssid, ssid,
                    ie_len);
            }
        }
        /* BEACONS AND PROBE RESPONSES ONLY, AND IT MATTERS WHICH TEST SAYS SO.
         *
         * has_fixed comes from pharos_dot11_ie_window(), which answers "is
         * this body long enough to hold its fixed parameters". For every
         * subtype that HAS no fixed parameters the offset is zero, so the
         * length test cannot fail and the answer is unconditionally true. It
         * is not a test of whether the body is an element chain.
         *
         * Everything below assumes it is one, and two of the parses here are
         * hard-coded to the beacon's offset of 12. Run against a deauth, the
         * two-byte reason code IS the first tag/len pair - so a single frame
         * from anyone in range could name any BSSID it liked and have the
         * roster assert that router's make, model and an exposed WPS PIN
         * against it. Worse, the BSSID was then marked as already announced,
         * which suppressed the real model from the AP's own beacons.
         *
         * subtype_fixed is the test that was wanted, and the SSID walk twenty
         * lines above was already using it. */
        if (subtype_fixed && has_fixed) {
            /* THE MODEL NUMBER, WHICH THE ACCESS POINT VOLUNTEERS.
             *
             * Emitted ONCE per BSSID. Beacons arrive about ten times a second
             * per access point and a model never changes, so re-announcing it
             * would spend real ring-buffer capacity repeating itself - and the
             * ring matters most exactly when the air is busy. The seen-set is
             * small and fixed: missing a late newcomer's model is a lost
             * nicety, while an unbounded table in a hot path is a fault. */
            const bool is_beacon = d->subtype == PHAROS_ST_BEACON;
            if (seen && pwps_seen_want(seen, d->a3, is_beacon)) {
                pwps_info_t wi;
                /* "Once" is decided by what the element said, not by its
                 * being there: see pwps_seen_t. */
                if (pwps_parse(body + ie_off, (uint16_t)ie_len, &wi) &&
                    pwps_seen_note(seen, d->a3, &wi)) {
                    char model[32];
                    const char *m = pwps_model(&wi, model, sizeof(model));
                    pharos_ev_wps_t *const we = &out->wps;
                    memset(we, 0, sizeof(*we));
                    memcpy(we->bssid, d->a3, 6);
                    snprintf(we->vendor, sizeof(we->vendor),
                             "%.23s", wi.manufacturer);
                    snprintf(we->model, sizeof(we->model),
                             "%.31s", (m && m[0]) ? m : "");
                    we->pin_exposed = pwps_pin_exposed(&wi);
                    out->has_wps = true;
                }
            }

            /* PWNAGOTCHI. A beacon with no SSID and information elements in
             * the 222/224-226 range is the "whisper" advertisement a
             * Pwnagotchi sends to find its peers - a real protocol riding on
             * a beacon, which is why ordinary survey tools show nothing.
             *
             * Cheap to test: one bounded element walk on beacons only, and
             * only after the SSID walk has already failed to find a name.
             * The JSON payload carries the unit's chosen name, and since
             * these beacons have no SSID the field is free to hold it - so
             * every screen that already prints an SSID prints the
             * Pwnagotchi's name instead of nothing. */
            uint8_t w_len = 0;
            const uint8_t *w = pharos_dot11_find_ie_from(body, blen, 12u, 222, &w_len);
            if (!w) {
                w = pharos_dot11_find_ie_from(body, blen, 12u, 224, &w_len);
            }
            if (w) {
                d->flags |= PHAROS_DOT11_F_WHISPER;
                if (d->ssid_len == 0 && w_len > 8u) {
                    /* Pull "name":"..." out of the first payload chunk. A
                     * scan rather than a parser: this is a hot path, the
                     * payload is attacker-controlled, and a wrong answer here
                     * costs a label rather than a verdict. */
                    for (uint8_t k = 0; k + 8u < w_len; k++) {
                        if (w[k] == '"' && w[k + 1] == 'n' && w[k + 2] == 'a' &&
                            w[k + 3] == 'm' && w[k + 4] == 'e' && w[k + 5] == '"' &&
                            w[k + 6] == ':' && w[k + 7] == '"') {
                            uint8_t j = (uint8_t)(k + 8u);
                            uint8_t n = 0;
                            uint8_t raw[PHAROS_EV_SSID_MAX];
                            while (j < w_len && w[j] != '"' &&
                                   n < PHAROS_EV_SSID_MAX) {
                                raw[n++] = w[j++];
                            }
                            /* THROUGH THE SAME DOOR AS AN SSID. This wrote the
                             * bytes straight into the field, which is the one
                             * path into d->ssid that skipped the
                             * sanitiser - and this name is JSON an attacker
                             * wrote, so it can carry the ESC byte that drives
                             * the operator's terminal. */
                            d->ssid_len = (uint8_t)pharos_copy_printable(
                                d->ssid,
                                (unsigned)sizeof d->ssid, raw, n);
                            break;
                        }
                    }
                }
            }

            pharos_rsn_t rsn;
            memset(&rsn, 0, sizeof(rsn));
            if (pharos_dot11_rsn(body, blen, &rsn) && rsn.has_rsn) {
                uint8_t f = PHAROS_RSN_F_PRESENT;
                if (rsn.mfp_capable)  f |= PHAROS_RSN_F_MFP_CAPABLE;
                if (rsn.mfp_required) f |= PHAROS_RSN_F_MFP_REQUIRED;
                if (rsn.has_sae)      f |= PHAROS_RSN_F_SAE;
                if (rsn.has_psk)      f |= PHAROS_RSN_F_PSK;
                if (rsn.has_owe)      f |= PHAROS_RSN_F_OWE;
                d->rsn_flags = f;
                uint8_t sf = 0;
                if (rsn.tkip_pairwise) sf |= PHAROS_SEC_F_TKIP;
                if (rsn.ccmp_pairwise) sf |= PHAROS_SEC_F_CCMP;
                if (rsn.has_8021x)     sf |= PHAROS_SEC_F_AKM_8021X;
                if (rsn.has_other_akm) sf |= PHAROS_SEC_F_AKM_OTHER;
                d->sec_flags = sf;
            }
            {
                /* Legacy WPA (pre-RSN) announces itself in a Microsoft
                 * vendor element of type 1. What it offers is read as
                 * well: mixed mode keeps CCMP in the RSN element and TKIP
                 * here, and a client may still join under the TKIP. */
                bool w_tkip = false, w_ccmp = false;
                if (pharos_dot11_wpa1_pairwise(body, blen, 12u, &w_tkip, &w_ccmp)) {
                    d->sec_flags |= PHAROS_SEC_F_WPA1_IE;
                    if (w_tkip) d->sec_flags |= PHAROS_SEC_F_TKIP;
                    if (w_ccmp) d->sec_flags |= PHAROS_SEC_F_CCMP;
                }
            }
            /* WPS advertises itself in a vendor element; its presence is a
             * posture fact Census grades, so note it while we are here. */
            if (pharos_dot11_privacy(body, blen)) {
                d->rsn_flags |= PHAROS_RSN_F_PRIVACY;
            }
            {
                uint8_t ds_len = 0;
                const uint8_t *ds = pharos_dot11_find_ie_from(body, blen, 12u,
                                                              PHAROS_IE_DS_PARAM, &ds_len);
                if (ds && ds_len == 1u && ds[0] >= 1u && ds[0] <= 14u) {
                    d->ap_channel = ds[0];
                }
            }
            static const uint8_t k_msft[3] = { 0x00, 0x50, 0xF2 };
            if (pharos_dot11_has_vendor_ie(body, blen, 12u, k_msft, 0x04)) {
                d->rsn_flags |= PHAROS_RSN_F_WPS;
            }
            {
                uint8_t csa_len = 0;
                const uint8_t *csa = pharos_dot11_find_ie_from(
                    body, blen, 12u, PHAROS_IE_CSA, &csa_len);
                if (csa && csa_len >= 3u) {
                    d->sec_flags |= PHAROS_SEC_F_CSA;
                    d->csa_channel = csa[1];
                }
            }
            if (!pharos_dot11_ie_well_formed(body, blen, ie_off)) {
                d->sec_flags |= PHAROS_SEC_F_IE_BAD;
            }
        }

        if (st == PHAROS_ST_ACTION && blen >= 7u &&
            body[0] == 0u && body[1] == 4u &&
            body[2] == PHAROS_IE_CSA && body[3] >= 3u) {
            d->sec_flags |= PHAROS_SEC_F_CSA;
            d->csa_channel = body[5];
        }

        if (st == PHAROS_ST_AUTH && blen >= 6u &&
            !(d->flags & PHAROS_DOT11_F_PROTECTED)) {
            const uint16_t alg = (uint16_t)(body[0] | ((uint16_t)body[1] << 8));
            const uint16_t trans = (uint16_t)(body[2] | ((uint16_t)body[3] << 8));
            const uint16_t status = (uint16_t)(body[4] | ((uint16_t)body[5] << 8));
            d->reason_or_status = status;
            if (alg == 3u && trans == 1u) {
                d->sec_flags |= PHAROS_SEC_F_SAE_COMMIT;
            }
        }
    }
    /* Everything a detector will ever know about this frame's body has been
     * read into the event above. Nothing walks the body later: it is gone
     * when this callback returns. */

    /* One fixed-offset check on data frames: is this an unprotected EAPOL-Key?
     * It is a handful of byte compares - affordable in the hot path - and it
     * is what lets the Harvest lens see that somebody is collecting 4-way
     * handshakes. No nonce, MIC or key material is copied; only which message
     * it was, and whether message 1 carried a PMKID. */
    if (d->type == PHAROS_FT_DATA) {
        /* The envelope's size - see pharos_ev_dot11_t::frame_len. Clamped
         * rather than truncated: a frame longer than this is still "large",
         * and wrapping the value would make the biggest frames look tiny. */
        d->frame_len = (len > 0xFFFF) ? 0xFFFFu : (uint16_t)len;

        pharos_eapol_t eap;
        if (pharos_dot11_eapol(payload, len, &eap)) {
            d->eapol = eap.msg;
            if (eap.has_pmkid) {
                d->flags |= PHAROS_DOT11_F_PMKID;
            }
        }
    }

    /* The beacon interval: two bytes after the eight-byte timestamp that
     * follows the 24-byte header. Read here so that the caller, which keeps
     * a count of one transmitter's beacons per channel to measure its own
     * yield, touches no byte of the frame itself. */
    if (d->type == PHAROS_FT_MGMT && d->subtype == PHAROS_ST_BEACON && len >= 36u) {
        out->has_beacon_tu = true;
        out->beacon_tu = (uint16_t)(payload[32] | (payload[33] << 8));
    }

    return PFR_READ;
}

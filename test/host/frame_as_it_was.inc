/* THE RADIO CALLBACK'S FRAME READING, AS IT WAS BEFORE IT MOVED.
 *
 * Cut from promisc_cb in pharos_radio.c at commit 2c68167: the same
 * statements in the same order, with the comments taken out and three
 * things changed because they have to be - the disconnect tally is gone (it
 * reads nothing from the frame), the set of access points already announced
 * is a parameter, and the WPS event is handed back where it used to be
 * pushed onto the ring.
 *
 * It exists for one comparison: pfr_read() must give what this gives, for
 * every frame anybody can build. test_frame.c and test/fuzz/fuzz.c both run
 * the two side by side.
 *
 * DO NOT MEND THIS FILE. The day pfr_read() is changed on purpose - a fault
 * found, a field added - this copy has done its job: delete it and the two
 * comparisons with it. It is the proof of a move, not a second
 * implementation to keep in step. */

/* 0: not a frame. 1: a data frame thinned away. 2: read. */
static int frame_as_it_was(pair_talk_t *talk, pwps_seen_t *seen, const uint8_t *payload,
                           size_t sig_len, uint64_t t_us, pharos_event_t *ev_out,
                           pharos_event_t *wps_out, bool *has_wps, bool *has_tu,
                           uint16_t *tu)
{
    *has_wps = false;
    *has_tu = false;
    *tu = 0;
    if (sig_len < 4) {
        return 0;
    }
    const int len = (int)sig_len - 4;
    pharos_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.t_us = t_us;
    ev.type = PHAROS_EV_DOT11;
    if (!pharos_dot11_parse_header(payload, (size_t)len, &ev.u.dot11)) {
        return 0;
    }
    if (talk && ev.u.dot11.type == PHAROS_FT_DATA) {
        pharos_eapol_t eap;
        if (!pharos_dot11_eapol(payload, (size_t)len, &eap) &&
            !pair_talk_due(talk, ev.u.dot11.a1, ev.u.dot11.a2,
                           (uint32_t)(ev.t_us / 1000ull))) {
            return 1;
        }
    }
    uint16_t reason = 0;
    if (pharos_dot11_reason(payload, (size_t)len, &ev.u.dot11, &reason)) {
        ev.u.dot11.reason_or_status = reason;
    }
    if (ev.u.dot11.type == PHAROS_FT_MGMT && (size_t)len > 24u) {
        const uint8_t *body = payload + 24;
        const size_t blen = (size_t)len - 24u;
        const uint8_t st = ev.u.dot11.subtype;
        size_t ie_off = 0, ie_len = 0;
        const bool has_fixed =
            pharos_dot11_ie_window(st, blen, &ie_off, &ie_len);
        const bool subtype_fixed = pharos_dot11_body_is_ie_chain(st);
        if (st == PHAROS_ST_DEAUTH || st == PHAROS_ST_DISASSOC) {
            uint8_t mlen = 0;
            const uint8_t *mmie =
                pharos_dot11_find_ie_from(body, blen, 2u, 76u, &mlen);
            if (mmie && (mlen == 16u || mlen == 24u)) {
                ev.u.dot11.flags |= PHAROS_DOT11_F_MFP_SEEN;
            }
        }
        if (blen >= ie_off && (subtype_fixed || st == PHAROS_ST_PROBE_REQ)) {
            ev.u.dot11.ie_count = pharos_dot11_ie_count(body, blen, ie_off);
            uint8_t ie_len = 0;
            const uint8_t *ssid = pharos_dot11_find_ie_from(
                body, blen, ie_off, PHAROS_IE_SSID, &ie_len);
            if (ssid && ie_len) {
                ev.u.dot11.ssid_len = (uint8_t)pharos_copy_printable(
                    ev.u.dot11.ssid, (unsigned)sizeof ev.u.dot11.ssid, ssid,
                    ie_len);
            }
        }
        if (subtype_fixed && has_fixed) {
            const bool is_beacon = ev.u.dot11.subtype == PHAROS_ST_BEACON;
            if (pwps_seen_want(seen, ev.u.dot11.a3, is_beacon)) {
                pwps_info_t wi;
                if (pwps_parse(body + ie_off, (uint16_t)ie_len, &wi) &&
                    pwps_seen_note(seen, ev.u.dot11.a3, &wi)) {
                    char model[32];
                    const char *m = pwps_model(&wi, model, sizeof(model));
                    pharos_event_t we;
                    memset(&we, 0, sizeof(we));
                    we.t_us = ev.t_us;
                    we.type = PHAROS_EV_WPS;
                    we.src = ev.src;
                    memcpy(we.u.wps.bssid, ev.u.dot11.a3, 6);
                    snprintf(we.u.wps.vendor, sizeof(we.u.wps.vendor),
                             "%.23s", wi.manufacturer);
                    snprintf(we.u.wps.model, sizeof(we.u.wps.model),
                             "%.31s", (m && m[0]) ? m : "");
                    we.u.wps.pin_exposed = pwps_pin_exposed(&wi);
                    *wps_out = we;
                    *has_wps = true;
                }
            }
            uint8_t w_len = 0;
            const uint8_t *w = pharos_dot11_find_ie_from(body, blen, 12u, 222, &w_len);
            if (!w) {
                w = pharos_dot11_find_ie_from(body, blen, 12u, 224, &w_len);
            }
            if (w) {
                ev.u.dot11.flags |= PHAROS_DOT11_F_WHISPER;
                if (ev.u.dot11.ssid_len == 0 && w_len > 8u) {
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
                            ev.u.dot11.ssid_len = (uint8_t)pharos_copy_printable(
                                ev.u.dot11.ssid,
                                (unsigned)sizeof ev.u.dot11.ssid, raw, n);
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
                ev.u.dot11.rsn_flags = f;
                uint8_t sf = 0;
                if (rsn.tkip_pairwise) sf |= PHAROS_SEC_F_TKIP;
                if (rsn.ccmp_pairwise) sf |= PHAROS_SEC_F_CCMP;
                if (rsn.has_8021x)     sf |= PHAROS_SEC_F_AKM_8021X;
                if (rsn.has_other_akm) sf |= PHAROS_SEC_F_AKM_OTHER;
                ev.u.dot11.sec_flags = sf;
            }
            {
                bool w_tkip = false, w_ccmp = false;
                if (pharos_dot11_wpa1_pairwise(body, blen, 12u, &w_tkip, &w_ccmp)) {
                    ev.u.dot11.sec_flags |= PHAROS_SEC_F_WPA1_IE;
                    if (w_tkip) ev.u.dot11.sec_flags |= PHAROS_SEC_F_TKIP;
                    if (w_ccmp) ev.u.dot11.sec_flags |= PHAROS_SEC_F_CCMP;
                }
            }
            if (pharos_dot11_privacy(body, blen)) {
                ev.u.dot11.rsn_flags |= PHAROS_RSN_F_PRIVACY;
            }
            {
                uint8_t ds_len = 0;
                const uint8_t *ds = pharos_dot11_find_ie_from(body, blen, 12u,
                                                              PHAROS_IE_DS_PARAM, &ds_len);
                if (ds && ds_len == 1u && ds[0] >= 1u && ds[0] <= 14u) {
                    ev.u.dot11.ap_channel = ds[0];
                }
            }
            static const uint8_t k_msft[3] = { 0x00, 0x50, 0xF2 };
            if (pharos_dot11_has_vendor_ie(body, blen, 12u, k_msft, 0x04)) {
                ev.u.dot11.rsn_flags |= PHAROS_RSN_F_WPS;
            }
            {
                uint8_t csa_len = 0;
                const uint8_t *csa = pharos_dot11_find_ie_from(
                    body, blen, 12u, PHAROS_IE_CSA, &csa_len);
                if (csa && csa_len >= 3u) {
                    ev.u.dot11.sec_flags |= PHAROS_SEC_F_CSA;
                    ev.u.dot11.csa_channel = csa[1];
                }
            }
            if (!pharos_dot11_ie_well_formed(body, blen, ie_off)) {
                ev.u.dot11.sec_flags |= PHAROS_SEC_F_IE_BAD;
            }
        }
        if (st == PHAROS_ST_ACTION && blen >= 7u &&
            body[0] == 0u && body[1] == 4u &&
            body[2] == PHAROS_IE_CSA && body[3] >= 3u) {
            ev.u.dot11.sec_flags |= PHAROS_SEC_F_CSA;
            ev.u.dot11.csa_channel = body[5];
        }
        if (st == PHAROS_ST_AUTH && blen >= 6u &&
            !(ev.u.dot11.flags & PHAROS_DOT11_F_PROTECTED)) {
            const uint16_t alg = (uint16_t)(body[0] | ((uint16_t)body[1] << 8));
            const uint16_t trans = (uint16_t)(body[2] | ((uint16_t)body[3] << 8));
            const uint16_t status = (uint16_t)(body[4] | ((uint16_t)body[5] << 8));
            ev.u.dot11.reason_or_status = status;
            if (alg == 3u && trans == 1u) {
                ev.u.dot11.sec_flags |= PHAROS_SEC_F_SAE_COMMIT;
            }
        }
    }
    if (ev.u.dot11.type == PHAROS_FT_DATA) {
        ev.u.dot11.frame_len = (len > 0xFFFF) ? 0xFFFFu : (uint16_t)len;
        pharos_eapol_t eap;
        if (pharos_dot11_eapol(payload, (size_t)len, &eap)) {
            ev.u.dot11.eapol = eap.msg;
            if (eap.has_pmkid) {
                ev.u.dot11.flags |= PHAROS_DOT11_F_PMKID;
            }
        }
    }
    if (ev.u.dot11.type == PHAROS_FT_MGMT && ev.u.dot11.subtype == PHAROS_ST_BEACON &&
        len >= 36) {
        *has_tu = true;
        *tu = (uint16_t)(payload[32] | (payload[33] << 8));
    }
    *ev_out = ev;
    return 2;
}

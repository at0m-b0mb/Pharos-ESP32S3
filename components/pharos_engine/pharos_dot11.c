#include "pharos_dot11.h"

#include <string.h>

#define DOT11_HDR_MIN 24
#define BEACON_FIXED  12 /* timestamp 8 + beacon interval 2 + capability 2 */

/* HOW RICHLY DRESSED IS THIS BEACON?
 *
 * A real access point's beacon is crowded: supported rates, DS parameter set,
 * TIM, country, ERP, extended rates, RSN, HT capabilities, HT operation,
 * extended capabilities, often VHT, WMM and a WPS vendor element. Twelve to
 * twenty elements is ordinary.
 *
 * A beacon synthesised by a flooding tool is not. Those frames are assembled
 * by hand, and the hand assembles the minimum that makes a phone list the
 * name: an SSID, some rates, a channel.
 *
 * That is a POSITIVE observation about a frame that arrived, which is what
 * makes it worth having. Mirage's other evidence for a fabricated network is
 * that its names are never heard again - an absence, and the claim a hopping
 * receiver is least entitled to make. This one needs a single beacon.
 *
 * Bounds-checked exactly as the element search is: a truncated or hostile
 * frame stops the walk and we count only what could be verified. */
bool pharos_dot11_body_is_ie_chain(uint8_t subtype)
{
    return subtype == PHAROS_ST_BEACON || subtype == PHAROS_ST_PROBE_RESP;
}

bool pharos_dot11_ie_window(uint8_t subtype, size_t body_len,
                            size_t *out_off, size_t *out_len)
{
    const bool fixed = (subtype == PHAROS_ST_BEACON ||
                        subtype == PHAROS_ST_PROBE_RESP);
    const size_t off = fixed ? 12u : 0u;
    if (out_off) {
        *out_off = off;
    }
    if (body_len < off) {
        /* Too short to contain the fixed parameters, so there is nothing
         * after them. Reported as zero rather than computed, because the
         * subtraction that would compute it is the bug. */
        if (out_len) {
            *out_len = 0u;
        }
        return false;
    }
    if (out_len) {
        *out_len = body_len - off;
    }
    return true;
}

uint8_t pharos_dot11_ie_count(const uint8_t *body, size_t len, size_t start)
{
    if (!body || len < start) {
        return 0;
    }
    size_t off = start;
    unsigned n = 0;
    while (off + 2u <= len) {
        const uint8_t elen = body[off + 1];
        if (off + 2u + elen > len) {
            break;
        }
        n++;
        if (n >= 255u) {
            break;
        }
        off += 2u + elen;
    }
    return (uint8_t)n;
}

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

/* 802.11 fields are little-endian, but everything riding ON them - the SNAP
 * ethertype, and every field of EAPOL - is network byte order. Mixing the two
 * up silently reads the wrong bits and still "parses", so they are two
 * clearly-named readers rather than one. */
static uint16_t rd16be(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint64_t rd64(const uint8_t *p)
{
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) {
        v = (v << 8) | p[i];
    }
    return v;
}

bool pharos_dot11_parse_header(const uint8_t *buf, size_t len, pharos_ev_dot11_t *out)
{
    if (!buf || !out || len < DOT11_HDR_MIN) {
        return false;
    }
    memset(out, 0, sizeof(*out));

    const uint16_t fc = rd16(buf);
    out->type = (uint8_t)((fc >> 2) & 0x3);
    out->subtype = (uint8_t)((fc >> 4) & 0xF);

    const bool to_ds = (fc & (1u << 8)) != 0;
    const bool from_ds = (fc & (1u << 9)) != 0;
    if (to_ds) out->flags |= PHAROS_DOT11_F_TO_DS;
    if (from_ds) out->flags |= PHAROS_DOT11_F_FROM_DS;
    if (fc & (1u << 11)) out->flags |= PHAROS_DOT11_F_RETRY;
    if (fc & (1u << 14)) out->flags |= PHAROS_DOT11_F_PROTECTED;

    /* Bytes 2-3, straight off the header. See the note in pharos_event.h:
     * a real AP varies this, a template does not. */
    out->duration = rd16(buf + 2);

    memcpy(out->a1, buf + 4, 6);
    memcpy(out->a2, buf + 10, 6);
    memcpy(out->a3, buf + 16, 6);
    out->seq = (uint16_t)(rd16(buf + 22) >> 4);

    bool bcast = true;
    for (int i = 0; i < 6; i++) {
        if (out->a1[i] != 0xFF) { bcast = false; break; }
    }
    if (bcast) {
        out->flags |= PHAROS_DOT11_F_BROADCAST;
    }

    /* The beacon body opens with the AP's own clock. Bounds-checked like
     * everything else that reads past the header: a truncated frame leaves it
     * zero, and zero means "not measured" to every consumer. */
    if (out->type == PHAROS_FT_MGMT &&
        (out->subtype == PHAROS_ST_BEACON ||
         out->subtype == PHAROS_ST_PROBE_RESP) &&
        len >= DOT11_HDR_MIN + 8u) {
        out->tsf = rd64(buf + DOT11_HDR_MIN);
    }
    return true;
}

bool pharos_dot11_reason(const uint8_t *buf, size_t len, const pharos_ev_dot11_t *hdr,
                         uint16_t *out_reason)
{
    if (!buf || !hdr || !out_reason || hdr->type != PHAROS_FT_MGMT) {
        return false;
    }
    const bool carries =
        hdr->subtype == PHAROS_ST_DEAUTH || hdr->subtype == PHAROS_ST_DISASSOC;
    if (!carries || len < DOT11_HDR_MIN + 2u) {
        return false;
    }
    /* A protected disconnect has no readable reason. The eight bytes after
     * the header are the cipher's own (packet number, key id) and the reason
     * code lies encrypted behind them, so the two bytes at this offset are
     * the low end of a counter: frame number 7 read as "reason 7", the most
     * common code in every flood, and the next frame as reason 8. */
    if (hdr->flags & PHAROS_DOT11_F_PROTECTED) {
        return false;
    }
    *out_reason = rd16(buf + DOT11_HDR_MIN);
    return true;
}

bool pharos_dot11_ie_well_formed(const uint8_t *body, size_t len, size_t start)
{
    if (!body || len < start) {
        return true;
    }
    size_t off = start;
    while (off + 2u <= len) {
        const uint8_t elen = body[off + 1];
        if (off + 2u + elen > len) {
            return false;
        }
        off += 2u + elen;
    }
    return true;
}

const uint8_t *pharos_dot11_find_ie(const uint8_t *body, size_t len, uint8_t id,
                                    uint8_t *out_len)
{
    return pharos_dot11_find_ie_from(body, len, BEACON_FIXED, id, out_len);
}

const uint8_t *pharos_dot11_find_ie_from(const uint8_t *body, size_t len,
                                         size_t start, uint8_t id,
                                         uint8_t *out_len)
{
    if (!body || len < start) {
        return NULL;
    }
    size_t off = start;
    /* Walk the element chain. Every step is bounds-checked against the
     * buffer the radio actually gave us: a truncated or hostile beacon must
     * stop the walk, never read past the end. */
    while (off + 2u <= len) {
        const uint8_t eid = body[off];
        const uint8_t elen = body[off + 1];
        if (off + 2u + elen > len) {
            return NULL; /* element claims more than the frame holds */
        }
        if (eid == id) {
            if (out_len) {
                *out_len = elen;
            }
            return body + off + 2;
        }
        off += 2u + elen;
    }
    return NULL;
}

bool pharos_dot11_privacy(const uint8_t *body, size_t len)
{
    /* timestamp 8 + interval 2, then capability, little-endian. */
    return body && len >= BEACON_FIXED && (body[10] & 0x10u) != 0;
}

bool pharos_dot11_has_vendor_ie(const uint8_t *body, size_t len, size_t start,
                                const uint8_t oui[3], uint8_t type)
{
    if (!body || !oui) {
        return false;
    }
    size_t off = start;
    for (;;) {
        uint8_t vlen = 0;
        const uint8_t *v = pharos_dot11_find_ie_from(body, len, off, 221u, &vlen);
        if (!v) {
            return false;
        }
        if (vlen >= 4u && v[0] == oui[0] && v[1] == oui[1] && v[2] == oui[2] &&
            v[3] == type) {
            return true;
        }
        /* Carry on after this element: its payload ends vlen bytes on. */
        off = (size_t)(v - body) + vlen;
    }
}

bool pharos_dot11_wpa1_pairwise(const uint8_t *body, size_t len, size_t start,
                                bool *tkip, bool *ccmp)
{
    if (tkip) *tkip = false;
    if (ccmp) *ccmp = false;
    if (!body) {
        return false;
    }
    size_t off = start;
    for (;;) {
        uint8_t vlen = 0;
        const uint8_t *v = pharos_dot11_find_ie_from(body, len, off, 221u, &vlen);
        if (!v) {
            return false;
        }
        if (vlen >= 4u && v[0] == 0x00 && v[1] == 0x50 && v[2] == 0xF2 && v[3] == 0x01) {
            /* OUI and type 4, version 2, group cipher 4, pairwise count 2,
             * then that many four-byte suites. */
            if (vlen == 6u || vlen == 10u) {
                if (tkip) *tkip = true; /* nothing listed: the default */
                return true;
            }
            if (vlen < 12u) {
                return true; /* cut short */
            }
            unsigned n = (unsigned)v[10] | ((unsigned)v[11] << 8);
            const unsigned room = ((unsigned)vlen - 12u) / 4u;
            if (n > room) {
                n = room; /* believe the bytes, not the count */
            }
            for (unsigned i = 0; i < n; i++) {
                const uint8_t *s = v + 12u + 4u * i;
                if (s[0] != 0x00 || s[1] != 0x50 || s[2] != 0xF2) {
                    continue;
                }
                if (s[3] == 0x02 && tkip) *tkip = true;
                if (s[3] == 0x04 && ccmp) *ccmp = true;
            }
            return true;
        }
        off = (size_t)(v - body) + vlen;
    }
}

bool pharos_dot11_rsn(const uint8_t *body, size_t len, pharos_rsn_t *out)
{
    if (!out) {
        return false;
    }
    memset(out, 0, sizeof(*out));

    uint8_t ie_len = 0;
    const uint8_t *rsn = pharos_dot11_find_ie(body, len, PHAROS_IE_RSN, &ie_len);
    if (!rsn) {
        return false;
    }
    out->has_rsn = true;

    /* RSN element layout:
     *   version              2
     *   group cipher suite   4
     *   pairwise count       2   then 4 * count
     *   AKM count            2   then 4 * count
     *   RSN capabilities     2   (optional)
     * Each length is validated before it is used. */
    size_t off = 0;
    if (ie_len < 2u) return true;
    off += 2; /* version */

    if (off + 4u > ie_len) return true;
    off += 4; /* group cipher */

    if (off + 2u > ie_len) return true;
    const uint16_t pw_count = rd16(rsn + off);
    off += 2;
    if (pw_count > 16u || off + (size_t)pw_count * 4u > ie_len) return true;
    for (uint16_t i = 0; i < pw_count; i++) {
        const uint8_t *s = rsn + off + (size_t)i * 4u;
        /* 00-0F-AC cipher suites: 2 = TKIP, 4 = CCMP-128, 8/9 = GCMP,
         * 10 = CCMP-256. Census grades mixed mode and TKIP-only from this. */
        if (s[0] == 0x00 && s[1] == 0x0F && s[2] == 0xAC) {
            if (s[3] == 2) out->tkip_pairwise = true;
            if (s[3] == 4 || s[3] == 8 || s[3] == 9 || s[3] == 10) out->ccmp_pairwise = true;
        }
    }
    off += (size_t)pw_count * 4u;

    if (off + 2u > ie_len) return true;
    const uint16_t akm_count = rd16(rsn + off);
    off += 2;
    if (akm_count > 16u || off + (size_t)akm_count * 4u > ie_len) return true;
    for (uint16_t i = 0; i < akm_count; i++) {
        const uint8_t *s = rsn + off + (size_t)i * 4u;
        /* 00-0F-AC AKM selectors. PSK and its FT / SHA-256 variants are
         * one posture; so are SAE and FT-SAE; 802.1X and its variants are
         * enterprise. Every corporate SSID and every FT-PSK mesh read as
         * "unrecognised authentication - not graded" before this.
         *
         * 24 and 25 are SAE again, with the key length following the group
         * (SAE-EXT-KEY and its FT form): what a WPA3 network that has moved
         * past the 2018 suites advertises, sometimes as its only one. */
        if (s[0] == 0x00 && s[1] == 0x0F && s[2] == 0xAC) {
            switch (s[3]) {
            case 2: case 4: case 6:            out->has_psk = true;   break;
            case 8: case 9: case 24: case 25:  out->has_sae = true;   break;
            case 18:                           out->has_owe = true;   break;
            case 1: case 3: case 5: case 11: case 12: case 13:
                                               out->has_8021x = true; break;
            default:                           out->has_other_akm = true; break;
            }
        } else {
            out->has_other_akm = true;
        }
    }
    off += (size_t)akm_count * 4u;

    if (off + 2u > ie_len) return true; /* capabilities are optional */
    const uint16_t caps = rd16(rsn + off);
    out->mfp_required = (caps & (1u << 6)) != 0;
    out->mfp_capable = (caps & (1u << 7)) != 0;
    if (out->mfp_required) {
        /* The standard forbids required-without-capable, but a beacon is
         * whatever somebody chose to transmit. Normalise rather than trust. */
        out->mfp_capable = true;
    }
    return true;
}

/* ---- WPA 4-way handshake ------------------------------------------------
 *
 * See the header for why messages 1 and 2 are visible to a passive listener
 * and why that matters. The walk below is deliberately paranoid about length:
 * this runs against frames chosen by whoever is transmitting.
 */
bool pharos_dot11_eapol(const uint8_t *buf, size_t len, pharos_eapol_t *out)
{
    if (!buf || !out) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    if (len < 24u) {
        return false;
    }

    const uint8_t fc0 = buf[0];
    const uint8_t fc1 = buf[1];
    const uint8_t type = (uint8_t)((fc0 >> 2) & 0x3u);
    const uint8_t subtype = (uint8_t)((fc0 >> 4) & 0xFu);
    if (type != PHAROS_FT_DATA) {
        return false;
    }
    /* A protected frame is CCMP/TKIP ciphertext from here on. Parsing it would
     * be reading noise and calling it evidence. */
    if (fc1 & 0x40u) {
        return false;
    }

    /* Header length: 24, plus 6 for the 4-address (WDS) form, plus 2 for the
     * QoS control field that the QoS data subtypes carry.
     *
     * Plus 4 more when a QoS frame has frame-control bit 15 set. On a QoS
     * data frame that bit is "+HTC": an HT Control field follows the QoS
     * control field, and the LLC header starts four bytes later than this
     * walk used to look. On a frame WITHOUT QoS control the same bit is the
     * old strictly-ordered flag and nothing follows it, so it is only ever
     * honoured together with the QoS subtype bit. A frame that sets it and
     * carries no such field is not one the standard describes; it fails the
     * LLC test below and is ignored, as any frame that does not parse is. */
    size_t off = 24u;
    const bool to_ds = (fc1 & 0x01u) != 0;
    const bool from_ds = (fc1 & 0x02u) != 0;
    if (to_ds && from_ds) {
        off += 6u;
    }
    if (subtype & 0x08u) {
        off += 2u;
        if (fc1 & 0x80u) {
            off += 4u;
        }
    }

    /* LLC/SNAP: AA AA 03 00 00 00, then the ethertype. 0x888E is EAPOL. */
    if (off + 8u > len) {
        return false;
    }
    if (!(buf[off] == 0xAAu && buf[off + 1] == 0xAAu && buf[off + 2] == 0x03u &&
          buf[off + 3] == 0x00u && buf[off + 4] == 0x00u && buf[off + 5] == 0x00u)) {
        return false;
    }
    if (rd16be(buf + off + 6) != 0x888Eu) {
        return false;
    }
    off += 8u;

    /* EAPOL header: version, packet type, body length. Type 3 = EAPOL-Key. */
    if (off + 4u > len) {
        return false;
    }
    if (buf[off + 1] != 0x03u) {
        return false;
    }
    off += 4u;

    /* EAPOL-Key: descriptor type, then the 2-byte key information field. */
    if (off + 3u > len) {
        return false;
    }
    const uint8_t desc = buf[off];
    if (desc != 2u && desc != 254u) { /* RSN, or the legacy WPA descriptor */
        return false;
    }
    const uint16_t info = rd16be(buf + off + 1);

    const bool pairwise = (info & 0x0008u) != 0; /* key type: 1 = pairwise */
    const bool install  = (info & 0x0040u) != 0;
    const bool ack      = (info & 0x0080u) != 0;
    const bool mic      = (info & 0x0100u) != 0;
    const bool secure   = (info & 0x0200u) != 0;
    out->is_pairwise = pairwise;
    if (!pairwise) {
        /* A group-key rekey. Routine housekeeping, not a handshake capture. */
        return true;
    }

    /* The four messages are told apart by ACK/MIC/Secure/Install, which is the
     * standard's own way of distinguishing them. */
    if (ack && !mic) {
        out->msg = 1;
    } else if (!ack && mic && !secure) {
        out->msg = 2;
    } else if (ack && mic && install) {
        out->msg = 3;
    } else if (!ack && mic && secure) {
        out->msg = 4;
    }

    /* Key data follows the fixed part: descriptor(1) + info(2) + key_len(2) +
     * replay(8) + nonce(32) + iv(16) + rsc(8) + reserved(8) + mic(16), then a
     * 2-byte key-data length. A PMKID rides in message 1 as a KDE:
     *   DD <len> 00 0F AC 04 <16 bytes>
     * Its presence is the clientless attack's signature. */
    if (out->msg == 1) {
        const size_t kd_len_off = off + 1u + 2u + 2u + 8u + 32u + 16u + 8u + 8u + 16u;
        if (kd_len_off + 2u <= len) {
            const uint16_t kd_len = rd16be(buf + kd_len_off);
            const size_t kd = kd_len_off + 2u;
            if (kd_len >= 22u && kd + kd_len <= len) {
                /* WALK THE KDEs, DO NOT SCAN FOR THE PATTERN.
                 *
                 * This used to slide a six-byte comparison along the whole
                 * key-data field at every offset, and it never read the KDE's
                 * own length byte at all - so it was a five-of-six wildcard
                 * match anywhere in the blob, including straight through the
                 * middle of a nonce or an MIC, and including a KDE far too
                 * short to carry the sixteen bytes a PMKID is.
                 *
                 * has_pmkid is what Harvest reports as somebody soliciting a
                 * key to crack offline, so a coincidence in a field full of
                 * random bytes became an accusation against an ordinary
                 * network. The layout is right there in the comment above;
                 * this now enforces it, the same way the element walk earlier
                 * in this file does. */
                for (size_t o = 0; o + 2u <= (size_t)kd_len; ) {
                    const uint8_t id = buf[kd + o];
                    const uint8_t dlen = buf[kd + o + 1u];
                    if (o + 2u + (size_t)dlen > (size_t)kd_len) {
                        break; /* claims more than the key data holds */
                    }
                    /* Vendor-specific, and long enough to hold the OUI, the
                     * data type and a 16-byte PMKID. */
                    if (id == 0xDDu && dlen >= 20u) {
                        const uint8_t *d = buf + kd + o + 2u;
                        if (d[0] == 0x00u && d[1] == 0x0Fu && d[2] == 0xACu &&
                            d[3] == 0x04u) {
                            out->has_pmkid = true;
                            break;
                        }
                    }
                    if (dlen == 0u) {
                        break; /* a zero-length KDE would not advance */
                    }
                    o += 2u + (size_t)dlen;
                }
            }
        }
    }
    return true;
}

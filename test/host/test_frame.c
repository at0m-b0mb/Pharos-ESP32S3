/* The frame reader: the first code to touch bytes a stranger chose.
 *
 * It was the body of the radio's promiscuous callback, in a file no test
 * could build. Every fact below was a comment in that callback, written when
 * something had gone wrong on the air; here each is a frame and an answer.
 *
 * Frames are handed over in a heap block of exactly their length, so a walk
 * one byte past the end is caught under ASan rather than landing in padding.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "pharos_air.h"
#include "pharos_dot11.h"
#include "pharos_event.h"
#include "pharos_frame.h"
#include "pharos_wps.h"
#include "test_support.h"

#include "frame_as_it_was.inc"
#include "frame_any.inc"

/* ---- building a frame --------------------------------------------------- */

typedef struct {
    uint8_t b[700];
    size_t n;
} fr_t;

static const uint8_t k_bcast[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
static const uint8_t k_ap[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
static const uint8_t k_sta[6] = { 0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0xee };

static void fr_put(fr_t *f, const void *p, size_t n)
{
    memcpy(f->b + f->n, p, n);
    f->n += n;
}

/* A 24-byte header: frame control, duration, three addresses, sequence. */
static void fr_head(fr_t *f, uint8_t fc0, uint8_t fc1, const uint8_t a1[6],
                    const uint8_t a2[6], const uint8_t a3[6])
{
    memset(f, 0, sizeof(*f));
    const uint8_t fc[4] = { fc0, fc1, 0x3a, 0x01 };
    fr_put(f, fc, 4);
    fr_put(f, a1, 6);
    fr_put(f, a2, 6);
    fr_put(f, a3, 6);
    const uint8_t seq[2] = { 0x10, 0x20 };
    fr_put(f, seq, 2);
}

static void fr_mgmt(fr_t *f, uint8_t subtype, const uint8_t a1[6], const uint8_t a2[6])
{
    fr_head(f, (uint8_t)(subtype << 4), 0, a1, a2, a2);
}

/* Timestamp, beacon interval, capabilities. */
static void fr_fixed(fr_t *f, uint16_t interval_tu, uint16_t caps)
{
    const uint8_t fx[12] = { 1, 2, 3, 4, 5, 6, 7, 8, (uint8_t)interval_tu,
                             (uint8_t)(interval_tu >> 8), (uint8_t)caps,
                             (uint8_t)(caps >> 8) };
    fr_put(f, fx, 12);
}

static void fr_ie(fr_t *f, uint8_t id, const void *v, uint8_t len)
{
    const uint8_t h[2] = { id, len };
    fr_put(f, h, 2);
    if (len) {
        fr_put(f, v, len);
    }
}

/* The four bytes the driver counts in sig_len and that are not the frame. */
static void fr_fcs(fr_t *f, uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
    const uint8_t t[4] = { a, b, c, d };
    fr_put(f, t, 4);
}

static void fr_beacon(fr_t *f, const char *ssid)
{
    fr_mgmt(f, PHAROS_ST_BEACON, k_bcast, k_ap);
    fr_fixed(f, 100, 0x0011);
    fr_ie(f, PHAROS_IE_SSID, ssid, (uint8_t)strlen(ssid));
    static const uint8_t rates[4] = { 0x82, 0x84, 0x8b, 0x96 };
    fr_ie(f, 1, rates, 4);
}

static pfr_result_t rd_ctx(const pfr_ctx_t *ctx, const fr_t *f, uint64_t t_us,
                           pfr_frame_t *out)
{
    uint8_t *exact = malloc(f->n ? f->n : 1u);
    memcpy(exact, f->b, f->n);
    memset(out, 0xA5, sizeof(*out)); /* nothing may be left as it was found */
    const pfr_result_t r = pfr_read(ctx, exact, f->n, t_us, out);
    free(exact);
    return r;
}

static pfr_result_t rd(const fr_t *f, pfr_frame_t *out)
{
    static pwps_seen_t seen;
    pwps_seen_reset(&seen);
    const pfr_ctx_t ctx = { .talk = NULL, .wps_seen = &seen };
    return rd_ctx(&ctx, f, 5000000ull, out);
}

#define D11(o) ((o).ev.u.dot11)

/* ---- the tests ---------------------------------------------------------- */

static void test_frame_what_is_not_a_frame(void)
{
    banner("frame: too short for its checksum or its header is not a frame");
    fr_t f;
    pfr_frame_t o;

    memset(&f, 0, sizeof(f));
    for (size_t n = 0; n < 4; n++) {
        f.n = n;
        CHECK(rd(&f, &o) == PFR_NOTHING, "%zu bytes is not a frame", n);
    }
    /* A whole header and no checksum: 24 bytes counted, 20 that are frame. */
    fr_mgmt(&f, PHAROS_ST_BEACON, k_bcast, k_ap);
    CHECK(rd(&f, &o) == PFR_NOTHING, "a header with its last four bytes missing");
    fr_fcs(&f, 0, 0, 0, 0);
    CHECK(rd(&f, &o) == PFR_READ, "the same header with them is a frame");
    CHECK(o.ev.type == PHAROS_EV_DOT11 && o.ev.t_us == 5000000ull, "stamped and typed");
    CHECK(D11(o).type == PHAROS_FT_MGMT && D11(o).subtype == PHAROS_ST_BEACON, "a beacon");
    CHECK(memcmp(D11(o).a2, k_ap, 6) == 0, "from the access point");
    CHECK(D11(o).rssi == 0 && D11(o).channel == 0, "level and channel are the radio's to say");
    CHECK(!o.has_wps && !o.has_beacon_tu, "and nothing was read that is not there");
    CHECK(o.ev.src == 0 && o.ev.serial == 0, "nothing of whatever was in the block before");

    CHECK(pfr_read(NULL, NULL, 40, 1, &o) == PFR_NOTHING, "no bytes");
    CHECK(pfr_read(NULL, f.b, f.n, 1, NULL) == PFR_NOTHING, "nowhere to put the answer");
    CHECK(pfr_read(NULL, f.b, f.n, 1, &o) == PFR_READ, "no context is a context");
}

static void test_frame_the_last_four_bytes_are_not_the_frame(void)
{
    banner("frame: the checksum is not one more element");
    /* A tail that began 30 00 was read as an RSN element on an open network;
     * on about one beacon in eighty-five the element count was one too high. */
    fr_t f;
    pfr_frame_t o;
    fr_beacon(&f, "Cafe");
    fr_fcs(&f, 0x30, 0x02, 0x01, 0x00); /* "RSN, two bytes long" */
    CHECK(rd(&f, &o) == PFR_READ, "read");
    CHECK(D11(o).ie_count == 2, "two elements, not three (%u)", D11(o).ie_count);
    CHECK(!(D11(o).rsn_flags & PHAROS_RSN_F_PRESENT), "no RSN element was sent (%02x)",
          D11(o).rsn_flags);
    CHECK(!(D11(o).sec_flags & PHAROS_SEC_F_IE_BAD), "and its elements are well formed");

    /* The twin: the same four bytes inside the frame are an element. */
    fr_beacon(&f, "Cafe");
    static const uint8_t two[2] = { 0x01, 0x00 };
    fr_ie(&f, 0x30, two, 2);
    fr_fcs(&f, 0, 0, 0, 0);
    CHECK(rd(&f, &o) == PFR_READ, "read");
    CHECK(D11(o).ie_count == 3, "three elements (%u)", D11(o).ie_count);
}

static void test_frame_a_runt_beacon_reads_no_elements(void)
{
    banner("frame: a beacon too short for its fixed part has no elements");
    /* A 28-byte beacon gave a body of four, and four minus twelve is a very
     * large number when it is unsigned: 64 KB past the receive buffer. */
    fr_t f;
    pfr_frame_t o;
    for (unsigned extra = 0; extra < 12; extra++) {
        fr_mgmt(&f, PHAROS_ST_BEACON, k_bcast, k_ap);
        /* Bytes that would be a name if the walk began at the wrong place. */
        static const uint8_t lure[12] = { 0x00, 0x04, 'E', 'v', 'i', 'l', 0xdd, 0x04,
                                          0x00, 0x50, 0xf2, 0x04 };
        fr_put(&f, lure, extra);
        fr_fcs(&f, 0, 0, 0, 0);
        CHECK(rd(&f, &o) == PFR_READ, "a runt is still a frame");
        CHECK(D11(o).ssid_len == 0 && D11(o).ssid[0] == '\0',
              "%u bytes of body: no name is read out of the timestamp", extra);
        CHECK(D11(o).ie_count == 0 && D11(o).rsn_flags == 0 && !o.has_wps,
              "%u bytes of body: nothing else either", extra);
        CHECK(D11(o).sec_flags == 0 && D11(o).ap_channel == 0 &&
                  !(D11(o).flags & PHAROS_DOT11_F_WHISPER),
              "%u bytes of body: no posture, no channel, no whisper (%02x)", extra,
              D11(o).sec_flags);
    }
}

static void test_frame_names(void)
{
    banner("frame: the name, from where each kind of frame keeps it");
    fr_t f;
    pfr_frame_t o;

    fr_beacon(&f, "Harbour");
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(strcmp(D11(o).ssid, "Harbour") == 0 && D11(o).ssid_len == 7, "a beacon's, after twelve");

    /* A probe request has no fixed part: twelve bytes in would skip the name. */
    fr_mgmt(&f, PHAROS_ST_PROBE_REQ, k_bcast, k_sta);
    fr_ie(&f, PHAROS_IE_SSID, "Harbour", 7);
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(strcmp(D11(o).ssid, "Harbour") == 0, "a probe request's, at the start");
    CHECK(D11(o).ie_count == 1, "one element");
    CHECK(D11(o).rsn_flags == 0 && D11(o).ap_channel == 0,
          "and a probe request is not asked what a beacon is asked");

    /* Somebody else's text is cleaned at the one door it comes in through. */
    fr_mgmt(&f, PHAROS_ST_BEACON, k_bcast, k_ap);
    fr_fixed(&f, 100, 0);
    static const uint8_t dirty[6] = { 'a', 0x1b, '[', '2', 'J', 'b' };
    fr_ie(&f, PHAROS_IE_SSID, dirty, 6);
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(memchr(D11(o).ssid, 0x1b, sizeof(D11(o).ssid)) == NULL, "no escape byte survives");
    CHECK(D11(o).ssid_len == strlen(D11(o).ssid), "and the length is the cleaned length");

    /* A hidden network: an element with no bytes is no name. */
    fr_mgmt(&f, PHAROS_ST_BEACON, k_bcast, k_ap);
    fr_fixed(&f, 100, 0);
    fr_ie(&f, PHAROS_IE_SSID, "", 0);
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(D11(o).ssid_len == 0, "hidden");

    /* The longest name there is, and one that claims to be longer. */
    char longest[33];
    memset(longest, 'n', 32);
    longest[32] = '\0';
    fr_beacon(&f, longest);
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(D11(o).ssid_len == 32 && D11(o).ssid[32] == '\0', "thirty-two, ended");
    fr_mgmt(&f, PHAROS_ST_BEACON, k_bcast, k_ap);
    fr_fixed(&f, 100, 0);
    uint8_t big[200];
    memset(big, 'x', sizeof(big));
    fr_ie(&f, PHAROS_IE_SSID, big, 200);
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(D11(o).ssid_len <= PHAROS_EV_SSID_MAX && D11(o).ssid[D11(o).ssid_len] == '\0',
          "two hundred bytes of name still fit the field (%u)", D11(o).ssid_len);
}

static void test_frame_posture(void)
{
    banner("frame: what a beacon says about its security");
    fr_t f;
    pfr_frame_t o;

    /* WPA2-PSK and SAE, CCMP, management-frame protection capable. */
    static const uint8_t rsn[] = { 0x01, 0x00, 0x00, 0x0f, 0xac, 0x04, 0x01, 0x00, 0x00,
                                   0x0f, 0xac, 0x04, 0x02, 0x00, 0x00, 0x0f, 0xac, 0x02,
                                   0x00, 0x0f, 0xac, 0x08, 0x80, 0x00 };
    fr_mgmt(&f, PHAROS_ST_BEACON, k_bcast, k_ap);
    fr_fixed(&f, 100, 0x0011); /* privacy bit */
    fr_ie(&f, PHAROS_IE_SSID, "Office", 6);
    static const uint8_t ch[1] = { 11 };
    fr_ie(&f, PHAROS_IE_DS_PARAM, ch, 1);
    fr_ie(&f, PHAROS_IE_RSN, rsn, sizeof(rsn));
    fr_fcs(&f, 0, 0, 0, 0);
    CHECK(rd(&f, &o) == PFR_READ, "read");
    CHECK(D11(o).rsn_flags & PHAROS_RSN_F_PRESENT, "an RSN element");
    CHECK(D11(o).rsn_flags & PHAROS_RSN_F_PSK, "a shared key");
    CHECK(D11(o).rsn_flags & PHAROS_RSN_F_SAE, "and SAE");
    CHECK(D11(o).rsn_flags & PHAROS_RSN_F_MFP_CAPABLE, "protection offered");
    CHECK(!(D11(o).rsn_flags & PHAROS_RSN_F_MFP_REQUIRED), "not required");
    CHECK(D11(o).rsn_flags & PHAROS_RSN_F_PRIVACY, "the privacy bit");
    CHECK(D11(o).sec_flags & PHAROS_SEC_F_CCMP, "CCMP");
    CHECK(!(D11(o).sec_flags & PHAROS_SEC_F_TKIP), "no TKIP");
    CHECK(D11(o).ap_channel == 11, "its own channel (%u)", D11(o).ap_channel);
    CHECK(D11(o).ie_count == 3, "three elements");
    CHECK(o.has_beacon_tu && o.beacon_tu == 100, "and its interval (%u)", o.beacon_tu);

    /* Legacy WPA in a Microsoft element, TKIP; and the WPS element. */
    static const uint8_t wpa1[] = { 0x00, 0x50, 0xf2, 0x01, 0x01, 0x00, 0x00, 0x50, 0xf2,
                                    0x02, 0x01, 0x00, 0x00, 0x50, 0xf2, 0x02, 0x01, 0x00,
                                    0x00, 0x50, 0xf2, 0x02 };
    static const uint8_t wps[] = { 0x00, 0x50, 0xf2, 0x04, 0x10, 0x4a, 0x00, 0x01, 0x10 };
    fr_mgmt(&f, PHAROS_ST_PROBE_RESP, k_sta, k_ap);
    fr_fixed(&f, 100, 0x0010);
    fr_ie(&f, PHAROS_IE_SSID, "Old", 3);
    fr_ie(&f, 221, wpa1, sizeof(wpa1));
    fr_ie(&f, 221, wps, sizeof(wps));
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(D11(o).sec_flags & PHAROS_SEC_F_WPA1_IE, "the old WPA element");
    CHECK(D11(o).sec_flags & PHAROS_SEC_F_TKIP, "offering TKIP");
    CHECK(D11(o).rsn_flags & PHAROS_RSN_F_WPS, "WPS announced");
    CHECK(!(D11(o).rsn_flags & PHAROS_RSN_F_PRESENT), "no RSN element");
    CHECK(!o.has_beacon_tu, "a probe response is not a beacon");

    /* Protection required, not merely offered; and old WPA offering CCMP. */
    static const uint8_t rsn_req[] = { 0x01, 0x00, 0x00, 0x0f, 0xac, 0x04, 0x01, 0x00, 0x00,
                                       0x0f, 0xac, 0x04, 0x01, 0x00, 0x00, 0x0f, 0xac, 0x08,
                                       0xc0, 0x00 };
    fr_beacon(&f, "Strict");
    fr_ie(&f, PHAROS_IE_RSN, rsn_req, sizeof(rsn_req));
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK((D11(o).rsn_flags & PHAROS_RSN_F_MFP_REQUIRED) &&
              (D11(o).rsn_flags & PHAROS_RSN_F_MFP_CAPABLE),
          "protection required (%02x)", D11(o).rsn_flags);
    CHECK((D11(o).rsn_flags & PHAROS_RSN_F_SAE) && !(D11(o).rsn_flags & PHAROS_RSN_F_PSK),
          "SAE only");
    static const uint8_t wpa1_ccmp[] = { 0x00, 0x50, 0xf2, 0x01, 0x01, 0x00, 0x00, 0x50, 0xf2,
                                         0x04, 0x01, 0x00, 0x00, 0x50, 0xf2, 0x04, 0x01, 0x00,
                                         0x00, 0x50, 0xf2, 0x02 };
    fr_beacon(&f, "Odd");
    fr_ie(&f, 221, wpa1_ccmp, sizeof(wpa1_ccmp));
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK((D11(o).sec_flags & PHAROS_SEC_F_WPA1_IE) && (D11(o).sec_flags & PHAROS_SEC_F_CCMP) &&
              !(D11(o).sec_flags & PHAROS_SEC_F_TKIP),
          "old WPA offering CCMP and not TKIP (%02x)", D11(o).sec_flags);

    /* A channel no 2.4 GHz access point is on is not taken. */
    for (unsigned c = 0; c < 20; c++) {
        fr_mgmt(&f, PHAROS_ST_BEACON, k_bcast, k_ap);
        fr_fixed(&f, 100, 0);
        fr_ie(&f, PHAROS_IE_SSID, "x", 1);
        const uint8_t cc[1] = { (uint8_t)c };
        fr_ie(&f, PHAROS_IE_DS_PARAM, cc, 1);
        fr_fcs(&f, 0, 0, 0, 0);
        rd(&f, &o);
        CHECK(D11(o).ap_channel == ((c >= 1 && c <= 14) ? c : 0u), "channel %u reads %u", c,
              D11(o).ap_channel);
    }

    /* A channel move announced in a beacon. */
    fr_beacon(&f, "Mover");
    static const uint8_t csa[3] = { 1, 6, 3 }; /* mode, new channel, count */
    fr_ie(&f, PHAROS_IE_CSA, csa, 3);
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK((D11(o).sec_flags & PHAROS_SEC_F_CSA) && D11(o).csa_channel == 6, "a move to 6");
    fr_beacon(&f, "Mover");
    fr_ie(&f, PHAROS_IE_CSA, csa, 2); /* too short to be one */
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(!(D11(o).sec_flags & PHAROS_SEC_F_CSA), "two bytes are not an announcement");

    /* An element that runs past the end of the frame. */
    fr_beacon(&f, "Broken");
    static const uint8_t lie[2] = { 0x2a, 0x40 };
    fr_put(&f, lie, 2);
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(D11(o).sec_flags & PHAROS_SEC_F_IE_BAD, "a length that lies is noted");
    CHECK(strcmp(D11(o).ssid, "Broken") == 0, "and what came before it still stands");
}

static void test_frame_a_disconnect_is_not_a_beacon(void)
{
    banner("frame: a deauth's reason code is not the start of an element chain");
    /* Run against a deauth, the two-byte reason IS the first tag and length:
     * one frame could name any access point and have its make, its model
     * and an exposed PIN asserted against it. */
    static const uint8_t wps_body[] = {
        0x00, 0x50, 0xf2, 0x04, 0x10, 0x4a, 0x00, 0x01, 0x10, 0x10, 0x44, 0x00, 0x01, 0x02,
        0x10, 0x21, 0x00, 0x04, 'E', 'v', 'i', 'l', 0x10, 0x23, 0x00, 0x03, 'B', 'o', 'x',
    };
    static const uint8_t rsn[] = { 0x01, 0x00, 0x00, 0x0f, 0xac, 0x04, 0x01, 0x00, 0x00,
                                   0x0f, 0xac, 0x04, 0x01, 0x00, 0x00, 0x0f, 0xac, 0x02,
                                   0x00, 0x00 };
    for (unsigned which = 0; which < 2; which++) {
        fr_t f;
        pfr_frame_t o;
        fr_mgmt(&f, which ? PHAROS_ST_DISASSOC : PHAROS_ST_DEAUTH, k_sta, k_ap);
        /* Twelve bytes that a beacon would skip, shaped so that what follows
         * is a perfect element chain at a beacon's offset. */
        static const uint8_t lead[12] = { 0x07, 0x00, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
        fr_put(&f, lead, 12);
        fr_ie(&f, PHAROS_IE_SSID, "Forged", 6);
        fr_ie(&f, PHAROS_IE_RSN, rsn, sizeof(rsn));
        fr_ie(&f, 221, wps_body, sizeof(wps_body));
        fr_fcs(&f, 0, 0, 0, 0);
        CHECK(rd(&f, &o) == PFR_READ, "read");
        CHECK(D11(o).reason_or_status == 7, "its reason is read (%u)", D11(o).reason_or_status);
        CHECK(!o.has_wps, "no make and model out of a disconnect");
        CHECK(D11(o).rsn_flags == 0 && D11(o).sec_flags == 0, "no posture");
        CHECK(D11(o).ssid_len == 0 && D11(o).ie_count == 0, "no name, no elements");
        CHECK(D11(o).ap_channel == 0, "no channel");
    }
}

static void test_frame_a_protected_disconnect(void)
{
    banner("frame: a group disconnect is protected by an element, not by a bit");
    /* 802.11w protects group-addressed management frames with BIP: the
     * Protected bit stays 0 and a Management MIC element (76) is appended.
     * Nothing read it, and a clear bit was taken as proof of forgery. */
    uint8_t mic[24];
    memset(mic, 0x5a, sizeof(mic));
    static const struct { uint8_t len; bool seen; } k[] = {
        { 16, true }, { 24, true }, { 15, false }, { 17, false }, { 0, false }, { 23, false },
    };
    for (unsigned i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        fr_t f;
        pfr_frame_t o;
        fr_mgmt(&f, PHAROS_ST_DEAUTH, k_bcast, k_ap);
        static const uint8_t reason[2] = { 0x03, 0x00 };
        fr_put(&f, reason, 2);
        fr_ie(&f, 76, mic, k[i].len);
        fr_fcs(&f, 0, 0, 0, 0);
        rd(&f, &o);
        CHECK(((D11(o).flags & PHAROS_DOT11_F_MFP_SEEN) != 0) == k[i].seen,
              "a MIC element of %u bytes: %s", k[i].len, k[i].seen ? "seen" : "not one");
        CHECK(D11(o).reason_or_status == 3, "and the reason is 3");
    }
    fr_t f;
    pfr_frame_t o;
    /* The element is looked for AFTER the reason code. A reason whose two
     * bytes happen to spell "element 76, sixteen long" is not a MIC. */
    fr_mgmt(&f, PHAROS_ST_DEAUTH, k_bcast, k_ap);
    static const uint8_t sly[2] = { 76, 16 };
    fr_put(&f, sly, 2);
    fr_put(&f, mic, 16);
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(!(D11(o).flags & PHAROS_DOT11_F_MFP_SEEN), "a reason code is not a MIC element");
    CHECK(D11(o).reason_or_status == 0x104c, "it is reason 0x104c (%04x)",
          D11(o).reason_or_status);

    /* The twin: the same element on a beacon says nothing about a disconnect. */
    fr_beacon(&f, "x");
    fr_ie(&f, 76, mic, 16);
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(!(D11(o).flags & PHAROS_DOT11_F_MFP_SEEN), "a beacon is not a disconnect");
}

static void test_frame_the_plate_on_the_box(void)
{
    banner("frame: an access point's make and model, once");
    static const uint8_t wps_body[] = {
        0x00, 0x50, 0xf2, 0x04,
        0x10, 0x4a, 0x00, 0x01, 0x10,       /* version 1.0       */
        0x10, 0x44, 0x00, 0x01, 0x02,       /* state: configured */
        0x10, 0x08, 0x00, 0x02, 0x01, 0x0c, /* keypad, label     */
        0x10, 0x21, 0x00, 0x07, 'T', 'P', '-', 'L', 'I', 'N', 'K',
        0x10, 0x23, 0x00, 0x09, 'A', 'r', 'c', 'h', 'e', 'r', ' ', 'C', '7',
        0x10, 0x24, 0x00, 0x02, 'v', '2',
    };
    fr_t f;
    pfr_frame_t o;
    static pwps_seen_t seen;
    pwps_seen_reset(&seen);
    const pfr_ctx_t ctx = { .talk = NULL, .wps_seen = &seen };

    fr_mgmt(&f, PHAROS_ST_PROBE_RESP, k_sta, k_ap);
    fr_fixed(&f, 100, 0x0011);
    fr_ie(&f, PHAROS_IE_SSID, "Home", 4);
    fr_ie(&f, 221, wps_body, sizeof(wps_body));
    fr_fcs(&f, 0, 0, 0, 0);

    CHECK(rd_ctx(&ctx, &f, 77, &o) == PFR_READ, "read");
    CHECK(o.has_wps, "the plate is read");
    CHECK(memcmp(o.wps.bssid, k_ap, 6) == 0, "about this access point");
    CHECK(strcmp(o.wps.vendor, "TP-LINK") == 0, "its maker (%s)", o.wps.vendor);
    CHECK(strstr(o.wps.model, "Archer C7") != NULL, "its model (%s)", o.wps.model);
    CHECK(memchr(o.wps.vendor, 0, sizeof(o.wps.vendor)) &&
              memchr(o.wps.model, 0, sizeof(o.wps.model)),
          "both are strings");
    CHECK(D11(o).rsn_flags & PHAROS_RSN_F_WPS, "and the frame's own event says WPS too");
    CHECK(o.wps.pin_exposed, "version 1.0, a PIN method, configured, not locked: exposed");
    {
        /* The twin: the same box once it has locked its registrar out. */
        uint8_t locked[sizeof(wps_body) + 5];
        memcpy(locked, wps_body, sizeof(wps_body));
        static const uint8_t lock[5] = { 0x10, 0x57, 0x00, 0x01, 0x01 };
        memcpy(locked + sizeof(wps_body), lock, 5);
        fr_t g;
        pfr_frame_t o2;
        static pwps_seen_t seen2;
        pwps_seen_reset(&seen2);
        const pfr_ctx_t ctx2 = { .talk = NULL, .wps_seen = &seen2 };
        fr_mgmt(&g, PHAROS_ST_PROBE_RESP, k_sta, k_ap);
        fr_fixed(&g, 100, 0x0011);
        fr_ie(&g, 221, locked, sizeof(locked));
        fr_fcs(&g, 0, 0, 0, 0);
        CHECK(rd_ctx(&ctx2, &g, 77, &o2) == PFR_READ && o2.has_wps, "the locked box has a plate");
        CHECK(!o2.wps.pin_exposed, "and its PIN is not called exposed");
    }

    /* Ten times a second for ever, and a model never changes. */
    CHECK(rd_ctx(&ctx, &f, 78, &o) == PFR_READ && !o.has_wps, "said once");
    CHECK(strcmp(D11(o).ssid, "Home") == 0, "the frame itself is still read");

    /* Another access point is another plate. */
    f.b[10 + 5] ^= 0x01; /* a2 */
    f.b[16 + 5] ^= 0x01; /* a3 */
    CHECK(rd_ctx(&ctx, &f, 79, &o) == PFR_READ && o.has_wps, "a second box, a second plate");

    /* With nobody keeping the list, nothing is announced. */
    const pfr_ctx_t none = { .talk = NULL, .wps_seen = NULL };
    pwps_seen_reset(&seen);
    CHECK(rd_ctx(&none, &f, 80, &o) == PFR_READ && !o.has_wps, "no list, no announcement");

    /* A maker's name longer than the event has room for is cut, not spilled. */
    uint8_t big[4 + 4 + 60];
    static const uint8_t pre[8] = { 0x00, 0x50, 0xf2, 0x04, 0x10, 0x21, 0x00, 60 };
    memcpy(big, pre, 8);
    memset(big + 8, 'M', 60);
    fr_mgmt(&f, PHAROS_ST_PROBE_RESP, k_sta, k_sta);
    fr_fixed(&f, 100, 0);
    fr_ie(&f, 221, big, sizeof(big));
    fr_fcs(&f, 0, 0, 0, 0);
    pwps_seen_reset(&seen);
    rd_ctx(&ctx, &f, 81, &o);
    CHECK(o.has_wps, "sixty bytes of maker is still a plate");
    CHECK(o.has_wps && o.wps.vendor[0] == 'M' && strlen(o.wps.vendor) == PWPS_STR_MAX,
          "cut to the longest a maker may be (%zu)", strlen(o.wps.vendor));

    /* ONCE IS DECIDED BY WHAT THE ELEMENT SAID, not by its being there. A
     * beacon's WPS element often carries no maker at all; the probe
     * response has it. A quiet beacon must not close the door. */
    static const uint8_t quiet[] = { 0x00, 0x50, 0xf2, 0x04, 0x10, 0x4a, 0x00, 0x01, 0x10,
                                     0x10, 0x44, 0x00, 0x01, 0x02 };
    pwps_seen_reset(&seen);
    fr_mgmt(&f, PHAROS_ST_BEACON, k_bcast, k_ap);
    fr_fixed(&f, 100, 0x0011);
    fr_ie(&f, PHAROS_IE_SSID, "Home", 4);
    fr_ie(&f, 221, quiet, sizeof(quiet));
    fr_fcs(&f, 0, 0, 0, 0);
    CHECK(rd_ctx(&ctx, &f, 90, &o) == PFR_READ && !o.has_wps, "a plate with nothing on it is not read out");
    CHECK(rd_ctx(&ctx, &f, 91, &o) == PFR_READ && !o.has_wps, "however often it is sent");
    fr_mgmt(&f, PHAROS_ST_PROBE_RESP, k_sta, k_ap);
    fr_fixed(&f, 100, 0x0011);
    fr_ie(&f, PHAROS_IE_SSID, "Home", 4);
    fr_ie(&f, 221, wps_body, sizeof(wps_body));
    fr_fcs(&f, 0, 0, 0, 0);
    CHECK(rd_ctx(&ctx, &f, 92, &o) == PFR_READ && o.has_wps,
          "and the probe response that has the maker is still wanted");
}

static void test_frame_a_whisper(void)
{
    banner("frame: a Pwnagotchi's beacon carries its name where a name would be");
    fr_t f;
    pfr_frame_t o;
    static const char json[] = "{\"epoch\":3,\"name\":\"gotchi\",\"pwnd\":2}";
    fr_mgmt(&f, PHAROS_ST_BEACON, k_bcast, k_sta);
    fr_fixed(&f, 100, 0);
    fr_ie(&f, 222, json, (uint8_t)(sizeof(json) - 1));
    fr_fcs(&f, 0, 0, 0, 0);
    CHECK(rd(&f, &o) == PFR_READ, "read");
    CHECK(D11(o).flags & PHAROS_DOT11_F_WHISPER, "flagged");
    CHECK(strcmp(D11(o).ssid, "gotchi") == 0 && D11(o).ssid_len == 6, "named (%s)", D11(o).ssid);

    /* The name is JSON an attacker wrote: through the same door as an SSID. */
    static const char bad[] = "{\"name\":\"a\x1b[2Jb\"}";
    fr_mgmt(&f, PHAROS_ST_BEACON, k_bcast, k_sta);
    fr_fixed(&f, 100, 0);
    fr_ie(&f, 224, bad, (uint8_t)(sizeof(bad) - 1));
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(D11(o).flags & PHAROS_DOT11_F_WHISPER, "flagged on the other element id too");
    CHECK(memchr(D11(o).ssid, 0x1b, sizeof(D11(o).ssid)) == NULL, "no escape byte in the name");

    /* A name that never closes its quote stops at the element. */
    char runon[80];
    memset(runon, 'z', sizeof(runon));
    memcpy(runon, "\"name\":\"", 8);
    fr_mgmt(&f, PHAROS_ST_BEACON, k_bcast, k_sta);
    fr_fixed(&f, 100, 0);
    fr_ie(&f, 222, runon, sizeof(runon));
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(D11(o).ssid_len <= PHAROS_EV_SSID_MAX && D11(o).ssid[D11(o).ssid_len] == '\0',
          "an unclosed name is cut at the field (%u)", D11(o).ssid_len);

    /* And a name whose quote never closes stops at the END OF ITS ELEMENT,
     * not at whatever the next element happens to hold. */
    fr_mgmt(&f, PHAROS_ST_BEACON, k_bcast, k_sta);
    fr_fixed(&f, 100, 0);
    fr_ie(&f, 222, "\"name\":\"ab", 10);
    fr_ie(&f, 'A', "BCD", 3);
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(strcmp(D11(o).ssid, "ab") == 0, "the name ends with its element (%s)", D11(o).ssid);

    /* A beacon with a name of its own keeps it. */
    fr_beacon(&f, "Real");
    fr_ie(&f, 222, json, (uint8_t)(sizeof(json) - 1));
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(strcmp(D11(o).ssid, "Real") == 0, "an SSID is not overwritten");
    CHECK(D11(o).flags & PHAROS_DOT11_F_WHISPER, "though the whisper is still noted");

    /* The twin: a probe request with the same element is not a whisper. */
    fr_mgmt(&f, PHAROS_ST_PROBE_REQ, k_bcast, k_sta);
    fr_ie(&f, 222, json, (uint8_t)(sizeof(json) - 1));
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(!(D11(o).flags & PHAROS_DOT11_F_WHISPER), "only beacons and probe responses whisper");
}

static void test_frame_action_and_auth(void)
{
    banner("frame: a channel move sent as an action, and an SAE commit");
    fr_t f;
    pfr_frame_t o;

    /* Spectrum management, channel switch announcement. */
    static const uint8_t act[7] = { 0, 4, PHAROS_IE_CSA, 3, 1, 9, 2 };
    fr_mgmt(&f, PHAROS_ST_ACTION, k_bcast, k_ap);
    fr_put(&f, act, 7);
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK((D11(o).sec_flags & PHAROS_SEC_F_CSA) && D11(o).csa_channel == 9, "a move to 9");
    fr_mgmt(&f, PHAROS_ST_ACTION, k_bcast, k_ap);
    fr_put(&f, act, 6); /* one byte short */
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(!(D11(o).sec_flags & PHAROS_SEC_F_CSA), "six bytes are not one");
    static const uint8_t other[7] = { 5, 4, PHAROS_IE_CSA, 3, 1, 9, 2 };
    fr_mgmt(&f, PHAROS_ST_ACTION, k_bcast, k_ap);
    fr_put(&f, other, 7);
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(!(D11(o).sec_flags & PHAROS_SEC_F_CSA), "another category is not spectrum management");

    /* Authentication: algorithm 3 (SAE), transaction 1 (commit), status. */
    static const uint8_t sae[6] = { 3, 0, 1, 0, 0x4d, 0x00 };
    fr_mgmt(&f, PHAROS_ST_AUTH, k_ap, k_sta);
    fr_put(&f, sae, 6);
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(D11(o).sec_flags & PHAROS_SEC_F_SAE_COMMIT, "an SAE commit");
    CHECK(D11(o).reason_or_status == 0x4d, "its status (%u)", D11(o).reason_or_status);
    static const uint8_t confirm[6] = { 3, 0, 2, 0, 0, 0 };
    fr_mgmt(&f, PHAROS_ST_AUTH, k_ap, k_sta);
    fr_put(&f, confirm, 6);
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(!(D11(o).sec_flags & PHAROS_SEC_F_SAE_COMMIT), "an SAE confirm is not a commit");
    static const uint8_t open_auth[6] = { 0, 0, 1, 0, 0, 0 };
    fr_mgmt(&f, PHAROS_ST_AUTH, k_ap, k_sta);
    fr_put(&f, open_auth, 6);
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(!(D11(o).sec_flags & PHAROS_SEC_F_SAE_COMMIT), "open authentication is not SAE");
    fr_mgmt(&f, PHAROS_ST_AUTH, k_ap, k_sta);
    fr_put(&f, sae, 5);
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(!(D11(o).sec_flags & PHAROS_SEC_F_SAE_COMMIT), "five bytes are not a commit");
    /* An encrypted body is not read as though it were in the clear. */
    fr_head(&f, (uint8_t)(PHAROS_ST_AUTH << 4), 0x40, k_ap, k_sta, k_sta);
    fr_put(&f, sae, 6);
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(!(D11(o).sec_flags & PHAROS_SEC_F_SAE_COMMIT), "a protected frame's bytes mean nothing");
}

/* An unprotected EAPOL-Key in a data frame: message 1 or 2 of the four. */
static void fr_eapol(fr_t *f, unsigned msg, const uint8_t a1[6], const uint8_t a2[6])
{
    fr_head(f, 0x08, 0x02, a1, a2, a2); /* data, from the access point */
    static const uint8_t snap[8] = { 0xaa, 0xaa, 0x03, 0x00, 0x00, 0x00, 0x88, 0x8e };
    fr_put(f, snap, 8);
    static const uint8_t hdr[4] = { 0x02, 0x03, 0x00, 0x5f };
    fr_put(f, hdr, 4);
    uint8_t key[95];
    memset(key, 0, sizeof(key));
    key[0] = 2; /* RSN descriptor */
    const uint16_t info = (msg == 1) ? 0x008au : 0x010au; /* ack | pairwise ; mic | pairwise */
    key[1] = (uint8_t)(info >> 8);
    key[2] = (uint8_t)info;
    fr_put(f, key, sizeof(key));
}

static void test_frame_data(void)
{
    banner("frame: a data frame gives its size and whether it is a handshake");
    fr_t f;
    pfr_frame_t o;

    fr_eapol(&f, 1, k_sta, k_ap);
    fr_fcs(&f, 0, 0, 0, 0);
    CHECK(rd(&f, &o) == PFR_READ, "read");
    CHECK(D11(o).type == PHAROS_FT_DATA, "data");
    CHECK(D11(o).eapol == 1, "message 1 (%u)", D11(o).eapol);
    CHECK(D11(o).frame_len == f.n - 4, "its size, without the checksum (%u)", D11(o).frame_len);

    CHECK(!(D11(o).flags & PHAROS_DOT11_F_PMKID), "a message 1 with no key data has no PMKID");

    /* Message 1 carrying a PMKID: what somebody asking for a key to crack
     * offline is after. Only that it was there is kept, never the key. */
    fr_eapol(&f, 1, k_sta, k_ap);
    f.b[f.n - 2] = 0;
    f.b[f.n - 1] = 22; /* key data length */
    static const uint8_t kde[22] = { 0xdd, 0x14, 0x00, 0x0f, 0xac, 0x04, 1, 2, 3, 4, 5, 6,
                                     7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
    fr_put(&f, kde, sizeof(kde));
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(D11(o).eapol == 1 && (D11(o).flags & PHAROS_DOT11_F_PMKID), "message 1 with a PMKID");

    fr_eapol(&f, 2, k_ap, k_sta);
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(D11(o).eapol == 2, "message 2 (%u)", D11(o).eapol);

    /* Ordinary data: a size and nothing more. */
    fr_head(&f, 0x88, 0x41, k_ap, k_sta, k_ap); /* QoS data, protected */
    uint8_t pay[300];
    memset(pay, 0x77, sizeof(pay));
    fr_put(&f, pay, sizeof(pay));
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(D11(o).eapol == 0 && D11(o).frame_len == 324, "324 bytes of somebody's traffic");
    CHECK(D11(o).ssid_len == 0 && D11(o).ie_count == 0, "and no element is looked for in it");

    /* A management frame has no size recorded: the field is the data frames'. */
    fr_beacon(&f, "x");
    fr_fcs(&f, 0, 0, 0, 0);
    rd(&f, &o);
    CHECK(D11(o).frame_len == 0 && D11(o).eapol == 0, "a beacon carries neither");
}

static void test_frame_thinning(void)
{
    banner("frame: data nobody asked for is thinned, and a handshake never is");
    static pair_talk_t talk;
    static pwps_seen_t seen;
    memset(&talk, 0, sizeof(talk));
    pwps_seen_reset(&seen);
    const pfr_ctx_t thin = { .talk = &talk, .wps_seen = &seen };
    fr_t f;
    pfr_frame_t o;

    fr_head(&f, 0x88, 0x41, k_ap, k_sta, k_ap);
    uint8_t pay[60];
    memset(pay, 0x33, sizeof(pay));
    fr_put(&f, pay, sizeof(pay));
    fr_fcs(&f, 0, 0, 0, 0);

    /* One frame now and then says that this pair is talking at all. */
    uint64_t t = 10000000ull;
    CHECK(rd_ctx(&thin, &f, t, &o) == PFR_READ, "the first is kept");
    unsigned kept = 0, thinned = 0;
    for (unsigned i = 1; i <= 40; i++) {
        const pfr_result_t r = rd_ctx(&thin, &f, t + i * 10000ull, &o); /* 10 ms apart */
        kept += (r == PFR_READ);
        thinned += (r == PFR_THINNED);
    }
    CHECK(kept == 0 && thinned == 40, "forty more inside the half second are dropped (%u kept)",
          kept);
    CHECK(rd_ctx(&thin, &f, t + (PAIR_TALK_MS + 10u) * 1000ull, &o) == PFR_READ,
          "and one is due again after it");

    /* Every handshake message, however fast they come. */
    fr_t h;
    fr_eapol(&h, 1, k_sta, k_ap);
    fr_fcs(&h, 0, 0, 0, 0);
    for (unsigned i = 0; i < 20; i++) {
        CHECK(rd_ctx(&thin, &h, t + 2000000ull + i, &o) == PFR_READ && D11(o).eapol == 1,
              "handshake message %u is kept", i);
    }

    /* Management frames are what the lens asked for: never thinned. */
    fr_t b;
    fr_beacon(&b, "x");
    fr_fcs(&b, 0, 0, 0, 0);
    for (unsigned i = 0; i < 20; i++) {
        CHECK(rd_ctx(&thin, &b, t + 3000000ull + i, &o) == PFR_READ, "beacon %u is kept", i);
    }

    /* The twin: with nobody thinning, every data frame is read. */
    const pfr_ctx_t all = { .talk = NULL, .wps_seen = &seen };
    for (unsigned i = 0; i < 20; i++) {
        CHECK(rd_ctx(&all, &f, t + 4000000ull + i, &o) == PFR_READ, "data frame %u is read", i);
    }
}

static void test_frame_the_interval(void)
{
    banner("frame: a beacon's interval, only when the beacon is long enough to hold one");
    fr_t f;
    pfr_frame_t o;
    for (unsigned body = 0; body <= 14; body++) {
        fr_mgmt(&f, PHAROS_ST_BEACON, k_bcast, k_ap);
        static const uint8_t fx[14] = { 1, 2, 3, 4, 5, 6, 7, 8, 0xe8, 0x03, 0, 0, 0, 0 };
        fr_put(&f, fx, body);
        fr_fcs(&f, 0, 0, 0, 0);
        rd(&f, &o);
        CHECK(o.has_beacon_tu == (body >= 12), "a body of %u: %s", body,
              body >= 12 ? "an interval" : "none");
        CHECK(!o.has_beacon_tu || o.beacon_tu == 1000, "and it is 1000 (%u)", o.beacon_tu);
    }
}

/* ---- the same answers as before the move -------------------------------- */

static uint64_t s_x = 0x2545F4914F6CDD1Dull;
static uint32_t xr(void)
{
    s_x ^= s_x << 13;
    s_x ^= s_x >> 7;
    s_x ^= s_x << 17;
    return (uint32_t)(s_x >> 16);
}

static void test_frame_reads_what_the_callback_read(void)
{
    banner("frame: the same answer as the callback gave, frame for frame");
    /* Two receivers fed the same air: one reading as the callback did, one
     * with pfr_read. Their thinning and their list of plates already read
     * are their own, start alike, and must end alike. */
    static pair_talk_t talk_was, talk_now;
    static pwps_seen_t seen_was, seen_now;
    memset(&talk_was, 0, sizeof(talk_was));
    memset(&talk_now, 0, sizeof(talk_now));
    pwps_seen_reset(&seen_was);
    pwps_seen_reset(&seen_now);

    unsigned n_read = 0, n_thin = 0, n_none = 0, n_wps = 0, n_tu = 0, n_name = 0, n_rsn = 0,
             n_eapol = 0, n_whisper = 0, n_mfp = 0, n_csa = 0, n_sae = 0, n_bad = 0, differ = 0;
    uint64_t t = 1000000ull;
    uint8_t buf[420];
    for (unsigned i = 0; i < 400000u; i++) {
        const size_t n = any_frame(buf, sizeof(buf), xr);
        uint8_t *exact = malloc(n ? n : 1u);
        memcpy(exact, buf, n);
        t += xr() % 30000u;
        const bool thin = (i / 5000u) % 2u == 1u;
        if (i % 20000u == 19999u) { /* a new capture forgets the plates */
            pwps_seen_reset(&seen_was);
            pwps_seen_reset(&seen_now);
        }

        pharos_event_t ev_was, wps_was;
        bool has_wps_was, has_tu_was;
        uint16_t tu_was;
        memset(&ev_was, 0, sizeof(ev_was));
        memset(&wps_was, 0, sizeof(wps_was));
        const int was = frame_as_it_was(thin ? &talk_was : NULL, &seen_was, exact, n, t, &ev_was,
                                        &wps_was, &has_wps_was, &has_tu_was, &tu_was);

        static pfr_frame_t now;
        memset(&now, 0x5a, sizeof(now));
        const pfr_ctx_t ctx = { .talk = thin ? &talk_now : NULL, .wps_seen = &seen_now };
        const pfr_result_t r = pfr_read(&ctx, exact, n, t, &now);
        free(exact);

        bool same = ((int)r == was);
        if (same && r == PFR_READ) {
            same = memcmp(&now.ev, &ev_was, sizeof(ev_was)) == 0 &&
                   now.has_wps == has_wps_was && now.has_beacon_tu == has_tu_was &&
                   (!has_tu_was || now.beacon_tu == tu_was) &&
                   (!has_wps_was || (memcmp(&now.wps, &wps_was.u.wps, sizeof(now.wps)) == 0 &&
                                    wps_was.t_us == t && wps_was.type == PHAROS_EV_WPS &&
                                    wps_was.src == 0));
        }
        if (!same && differ++ < 5u) {
            CHECK(false, "frame %u (%zu bytes, fc %02x): was %d, now %d", i, n, buf[0], was,
                  (int)r);
        }
        if (r == PFR_READ) {
            const pharos_ev_dot11_t *d = &now.ev.u.dot11;
            n_read++;
            n_wps += now.has_wps;
            n_tu += now.has_beacon_tu;
            n_name += d->ssid_len != 0;
            n_rsn += (d->rsn_flags & PHAROS_RSN_F_PRESENT) != 0;
            n_eapol += d->eapol != 0;
            n_whisper += (d->flags & PHAROS_DOT11_F_WHISPER) != 0;
            n_mfp += (d->flags & PHAROS_DOT11_F_MFP_SEEN) != 0;
            n_csa += (d->sec_flags & PHAROS_SEC_F_CSA) != 0;
            n_sae += (d->sec_flags & PHAROS_SEC_F_SAE_COMMIT) != 0;
            n_bad += (d->sec_flags & PHAROS_SEC_F_IE_BAD) != 0;
        } else if (r == PFR_THINNED) {
            n_thin++;
        } else {
            n_none++;
        }
    }
    CHECK(differ == 0, "%u of 400000 frames read differently", differ);
    CHECK(memcmp(&talk_was, &talk_now, sizeof(talk_was)) == 0, "the thinning ended alike");
    CHECK(memcmp(&seen_was, &seen_now, sizeof(seen_was)) == 0, "the list of plates ended alike");
    /* A comparison that never reached a branch compared nothing there. */
    CHECK(n_read > 100000u && n_thin > 1000u && n_none > 1000u,
          "read %u, thinned %u, not frames %u", n_read, n_thin, n_none);
    CHECK(n_wps > 50u, "plates read: %u", n_wps);
    CHECK(n_tu > 1000u && n_name > 1000u && n_rsn > 500u, "intervals %u, names %u, RSN %u", n_tu,
          n_name, n_rsn);
    CHECK(n_eapol > 500u && n_whisper > 500u && n_mfp > 100u, "handshakes %u, whispers %u, MIC %u",
          n_eapol, n_whisper, n_mfp);
    CHECK(n_csa > 100u && n_sae > 100u && n_bad > 1000u, "moves %u, SAE %u, bad chains %u", n_csa,
          n_sae, n_bad);
}

void test_frame(void)
{
    test_frame_what_is_not_a_frame();
    test_frame_the_last_four_bytes_are_not_the_frame();
    test_frame_a_runt_beacon_reads_no_elements();
    test_frame_names();
    test_frame_posture();
    test_frame_a_disconnect_is_not_a_beacon();
    test_frame_a_protected_disconnect();
    test_frame_the_plate_on_the_box();
    test_frame_a_whisper();
    test_frame_action_and_auth();
    test_frame_data();
    test_frame_thinning();
    test_frame_the_interval();
    test_frame_reads_what_the_callback_read();
}

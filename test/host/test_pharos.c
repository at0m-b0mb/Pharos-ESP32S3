/* Pharos host test suite.
 *
 * Everything testable without a radio is tested here, on a laptop, with a
 * plain C compiler: the ingest ring's wraparound and drop accounting, the
 * lens lifecycle, the round-screen geometry that decides whether a label
 * survives the curve, and the whole deauthentication watch engine including
 * every cap and ceiling it applies to itself.
 *
 *   make -C test/host
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "pharos_bus.h"
#include "pharos_caps.h"
#include "pharos_dot11.h"
#include "pharos_lens.h"
#include "pharos_round.h"
#include "test_support.h"

unsigned g_checks, g_fails;

void banner(const char *s) { printf("\n== %s\n", s); }

/* ---------------------------------------------------- element offsets */

/* Beacons and probe RESPONSES carry 12 bytes of fixed parameters before the
 * element chain; probe REQUESTS carry none. Starting the walk at the wrong
 * offset silently skips a probe request's FIRST element - which is the SSID,
 * the only one that matters for Probe and Karma. This is the test that keeps
 * the two apart. */
static void test_ie_offsets(void)
{
    banner("802.11 element offsets: beacon vs probe request");

    /* A probe request body: SSID element immediately, no fixed params. */
    const uint8_t preq[] = {
        0x00, 0x04, 'H', 'o', 'm', 'e',      /* SSID "Home"      */
        0x01, 0x02, 0x82, 0x84,              /* supported rates  */
    };
    uint8_t len = 0;
    const uint8_t *ssid = pharos_dot11_find_ie_from(preq, sizeof(preq), 0,
                                                    PHAROS_IE_SSID, &len);
    CHECK(ssid != NULL, "probe request SSID found at offset 0");
    CHECK_EQ(len, 4);
    CHECK(ssid && memcmp(ssid, "Home", 4) == 0, "probe request SSID reads back");

    /* The same body walked as if it had fixed parameters: the SSID must NOT be
     * found where it is not, rather than a wrong element being returned. */
    const uint8_t *wrong = pharos_dot11_find_ie_from(preq, sizeof(preq), 12,
                                                     PHAROS_IE_SSID, &len);
    CHECK(wrong == NULL, "walking a probe request at offset 12 finds nothing");

    /* A beacon body: 12 fixed bytes, then the elements. */
    uint8_t beacon[32];
    memset(beacon, 0, sizeof(beacon));
    beacon[12] = 0x00; beacon[13] = 0x05;
    memcpy(&beacon[14], "Acme1", 5);
    ssid = pharos_dot11_find_ie(beacon, sizeof(beacon), PHAROS_IE_SSID, &len);
    CHECK(ssid != NULL, "beacon SSID found past the fixed parameters");
    CHECK_EQ(len, 5);
    CHECK(ssid && memcmp(ssid, "Acme1", 5) == 0, "beacon SSID reads back");

    /* Truncation and hostile lengths stop the walk rather than over-reading. */
    const uint8_t liar[] = { 0x00, 0x40, 'x' }; /* claims 64 bytes, has 1 */
    CHECK(pharos_dot11_find_ie_from(liar, sizeof(liar), 0, PHAROS_IE_SSID, &len) == NULL,
          "an element longer than the frame stops the walk");
    CHECK(pharos_dot11_find_ie_from(NULL, 10, 0, PHAROS_IE_SSID, &len) == NULL,
          "NULL body is refused");
    CHECK(pharos_dot11_find_ie_from(preq, 2, 12, PHAROS_IE_SSID, &len) == NULL,
          "a body shorter than the start offset is refused");
}

/* ------------------------------------------------------------------ bus */

static void test_bus(void)
{
    banner("ingest bus");
    pharos_bus_t bus;
    pharos_event_t storage[8];

    CHECK(!pharos_bus_init(&bus, storage, 0), "zero capacity must be rejected");
    CHECK(!pharos_bus_init(&bus, storage, 3), "non-power-of-two must be rejected");
    CHECK(pharos_bus_init(&bus, storage, 8), "power-of-two accepted");
    CHECK_EQ(pharos_bus_pending(&bus), 0);

    pharos_event_t ev;
    memset(&ev, 0, sizeof(ev));

    for (int i = 0; i < 8; i++) {
        ev.serial = (uint16_t)i;
        CHECK(pharos_bus_push(&bus, &ev), "push %d should fit", i);
    }
    CHECK_EQ(pharos_bus_pending(&bus), 8);
    CHECK(!pharos_bus_push(&bus, &ev), "ninth push must be dropped");
    CHECK_EQ(pharos_bus_dropped(&bus), 1);

    /* FIFO order preserved. */
    for (int i = 0; i < 8; i++) {
        pharos_event_t got;
        CHECK(pharos_bus_pop(&bus, &got), "pop %d", i);
        CHECK_EQ(got.serial, i);
    }
    CHECK(!pharos_bus_pop(&bus, &ev), "empty ring pops nothing");

    /* Yield reflects the single drop out of nine offered. */
    CHECK_EQ(pharos_bus_yield_permil(&bus), (8 * 1000) / 9);

    /* Many laps around the ring: indices must keep matching. */
    pharos_bus_reset(&bus);
    for (int lap = 0; lap < 500; lap++) {
        ev.serial = (uint16_t)lap;
        CHECK(pharos_bus_push(&bus, &ev), "lap push");
        pharos_event_t got;
        CHECK(pharos_bus_pop(&bus, &got), "lap pop");
        CHECK_EQ(got.serial, (uint16_t)lap);
    }
    CHECK_EQ(pharos_bus_dropped(&bus), 0);
    CHECK_EQ(pharos_bus_yield_permil(&bus), 1000);
}

/* ----------------------------------------------------------------- lens */

static int g_mount, g_unmount, g_start, g_stop;
static bool g_start_ok = true;

static bool l_mount(void) { g_mount++; return true; }
static void l_unmount(void) { g_unmount++; }
static bool l_start(void) { g_start++; return g_start_ok; }
static void l_stop(void) { g_stop++; }

static const pharos_lens_t k_lens_a = {
    .id = "test.a", .name = "A", .summary = "first", .glyph = "a",
    .kind = PHAROS_LENS_OBSERVE,
    .caps = PHAROS_CAP_WIFI_RX | PHAROS_CAP_WIFI_CHAN,
    .budget_ma = 120,
    .on_mount = l_mount, .on_unmount = l_unmount,
    .on_start = l_start, .on_stop = l_stop,
};

static const pharos_lens_t k_lens_b = {
    .id = "test.b", .name = "B", .summary = "second", .glyph = "b",
    .kind = PHAROS_LENS_TRAIN, .caps = PHAROS_CAP_NONE, .budget_ma = 40,
};

static void test_lens(void)
{
    banner("lens registry");
    pharos_lens_reset_for_test();
    g_mount = g_unmount = g_start = g_stop = 0;
    g_start_ok = true;

    pharos_lens_register(&k_lens_a);
    pharos_lens_register(&k_lens_b);
    pharos_lens_register(&k_lens_a); /* duplicate id */
    CHECK_EQ(pharos_lens_count(), 2);
    CHECK(pharos_lens_find("test.a") == &k_lens_a, "find by id");
    CHECK(pharos_lens_find("nope") == NULL, "unknown id is NULL");
    CHECK(pharos_lens_at(5) == NULL, "out of range index is NULL");

    CHECK_EQ(pharos_lens_active_caps(), PHAROS_CAP_NONE);
    CHECK(pharos_lens_activate("test.a"), "activate a");
    CHECK_EQ(g_mount, 1);
    CHECK_EQ(g_start, 1);
    CHECK(pharos_lens_active() == &k_lens_a, "a is active");
    CHECK_EQ(pharos_lens_active_caps(), PHAROS_CAP_WIFI_RX | PHAROS_CAP_WIFI_CHAN);

    /* Switching lenses must fully release the previous one before the next
     * mounts, or two lenses could contend for the radio. */
    CHECK(pharos_lens_activate("test.b"), "activate b");
    CHECK_EQ(g_stop, 1);
    CHECK_EQ(g_unmount, 1);
    CHECK_EQ(pharos_lens_active_caps(), PHAROS_CAP_NONE);

    pharos_lens_deactivate();
    CHECK(pharos_lens_active() == NULL, "nothing active");
    CHECK_EQ(pharos_lens_active_caps(), PHAROS_CAP_NONE);

    /* A lens that mounts but fails to start must not be left half-live. */
    g_start_ok = false;
    CHECK(!pharos_lens_activate("test.a"), "failed start reports failure");
    CHECK(pharos_lens_active() == NULL, "failed start leaves nothing active");
    CHECK_EQ(g_unmount, 2);
    CHECK_EQ(pharos_lens_active_caps(), PHAROS_CAP_NONE);

    char buf[96];
    pharos_caps_describe(k_lens_a.caps, buf, sizeof(buf));
    CHECK(strcmp(buf, "wifi.rx wifi.chan") == 0, "caps render: %s", buf);
    pharos_caps_describe(PHAROS_CAP_NONE, buf, sizeof(buf));
    CHECK(strcmp(buf, "none") == 0, "empty caps render: %s", buf);

    pharos_lens_reset_for_test();
}

/* ---------------------------------------------------------------- round */

static void test_round(void)
{
    banner("round-screen geometry");

    pr_point_t p = pr_polar(PR_R, 0.0f);
    CHECK_EQ(p.x, PR_CX);
    CHECK_EQ(p.y, 0);
    p = pr_polar(PR_R, 90.0f);
    CHECK_EQ(p.x, PR_CX + PR_R);
    CHECK_EQ(p.y, PR_CY);
    p = pr_polar(PR_R, 180.0f);
    CHECK_EQ(p.y, PR_CY + PR_R);
    p = pr_polar(PR_R, 270.0f);
    CHECK_EQ(p.x, PR_CX - PR_R);

    /* polar and bearing are inverses. */
    for (float a = 0.0f; a < 360.0f; a += 17.0f) {
        pr_point_t q = pr_polar(200, a);
        CHECK_NEAR(pr_bearing_of(q.x, q.y), a, 0.5);
        CHECK_NEAR(pr_radius_of(q.x, q.y), 200.0, 1.0);
    }

    CHECK_EQ(pr_zone_of(PR_CX, PR_CY), PR_ZONE_CORE);
    CHECK_EQ(pr_zone_of(PR_CX, PR_CY - 150), PR_ZONE_RING);
    CHECK_EQ(pr_zone_of(PR_CX, PR_CY - 200), PR_ZONE_RIM);
    CHECK_EQ(pr_zone_of(0, 0), PR_ZONE_OUTSIDE); /* the corner is not there */

    CHECK_EQ(pr_chord_halfwidth(PR_R, 0), PR_R);
    CHECK_EQ(pr_chord_halfwidth(PR_R, PR_R), 0);
    CHECK(pr_chord_halfwidth(PR_R, 180) < pr_chord_halfwidth(PR_R, 60),
          "the circle narrows as you leave the middle");

    /* An inscribed card must actually be inside the circle. */
    pr_rect_t card = pr_inscribe(PR_SAFE_R, 16, 9);
    CHECK(card.w > 0 && card.h > 0, "card has size");
    const double corner = sqrt((card.w / 2.0) * (card.w / 2.0) +
                               (card.h / 2.0) * (card.h / 2.0));
    CHECK(corner <= (double)PR_SAFE_R, "card corner %g within %d", corner, PR_SAFE_R);

    CHECK(pr_text_fits(180, 40, 0, PR_SAFE_R), "short label fits at centre");
    CHECK(!pr_text_fits(400, 40, 180, PR_SAFE_R),
          "wide label near the rim must be rejected, not clipped");

    /* Wedge that straddles 12 o'clock. */
    pr_point_t inside = pr_polar(200, 5.0f);
    pr_point_t outside = pr_polar(200, 40.0f);
    pr_point_t too_close = pr_polar(100, 5.0f);
    CHECK(pr_wedge_hit(inside.x, inside.y, 180, 233, 350.0f, 20.0f), "wrap wedge hit");
    CHECK(!pr_wedge_hit(outside.x, outside.y, 180, 233, 350.0f, 20.0f), "outside sweep");
    CHECK(!pr_wedge_hit(too_close.x, too_close.y, 180, 233, 350.0f, 20.0f),
          "inside the annulus radius");

    CHECK(pr_min_wedge_deg(PR_RIM_R) < pr_min_wedge_deg(PR_CORE_R),
          "targets near the rim may be angularly narrower");
    CHECK(pr_min_wedge_deg(PR_RIM_R) > 9.0f, "a thumb still needs ~11 degrees at the rim");

    CHECK_NEAR(pr_value_to_deg(50, 0, 100, 0.0f, 360.0f), 180.0, 0.01);
    CHECK_NEAR(pr_value_to_deg(-5, 0, 100, 0.0f, 360.0f), 0.0, 0.01);
    CHECK_NEAR(pr_value_to_deg(500, 0, 100, 0.0f, 360.0f), 0.0, 0.01); /* 360 wraps */

    for (uint64_t t = 0; t < 3600000ull; t += 7919) {
        int16_t dx = 0, dy = 0;
        pr_burnin_offset(t, &dx, &dy);
        CHECK(dx >= -3 && dx <= 3 && dy >= -3 && dy <= 3,
              "burn-in walk stays within 3px (%d,%d)", dx, dy);
    }

    CHECK_NEAR(pr_dial_angle(0, 8, 0.0f), 0.0, 0.01);
    CHECK_NEAR(pr_dial_angle(2, 8, 0.0f), 90.0, 0.01);
    CHECK_NEAR(pr_dial_angle(8, 8, 0.0f), 0.0, 0.01);
}

/* The watch engine has its own suite - see test_watch.c. This address is all
 * that is still needed here, by the frame-parser tests below. */

static const uint8_t AP_SPOOF[6] = { 0x02, 0xDE, 0xAD, 0x00, 0x00, 0x02 };

/* --------------------------------------------------------------- dot11 */

static void test_dot11_header(void)
{
    banner("dot11: fixed header");
    uint8_t f[26];
    memset(f, 0, sizeof(f));
    f[0] = 0xC0; /* mgmt, subtype 12 = deauth */
    f[1] = 0x00;
    memset(f + 4, 0xFF, 6);          /* addr1 broadcast */
    memcpy(f + 10, AP_SPOOF, 6);     /* addr2 transmitter */
    memcpy(f + 16, AP_SPOOF, 6);     /* addr3 bssid */
    f[22] = 0x30;                    /* seq 0x123 << 4 */
    f[23] = 0x12;
    f[24] = 0x07;                    /* reason 7 */
    f[25] = 0x00;

    pharos_ev_dot11_t ev;
    CHECK(pharos_dot11_parse_header(f, sizeof(f), &ev), "parses");
    CHECK_EQ(ev.type, PHAROS_FT_MGMT);
    CHECK_EQ(ev.subtype, PHAROS_ST_DEAUTH);
    CHECK_EQ(ev.seq, 0x123);
    CHECK(ev.flags & PHAROS_DOT11_F_BROADCAST, "broadcast recipient flagged");
    CHECK(memcmp(ev.a2, AP_SPOOF, 6) == 0, "transmitter address");

    uint16_t reason = 0;
    CHECK(pharos_dot11_reason(f, sizeof(f), &ev, &reason), "reason present");
    CHECK_EQ(reason, 7);

    /* A runt frame must be refused, not parsed out of adjacent memory. */
    CHECK(!pharos_dot11_parse_header(f, 10, &ev), "short frame rejected");
    CHECK(!pharos_dot11_reason(f, 24, &ev, &reason), "truncated reason rejected");

    ev.subtype = PHAROS_ST_BEACON;
    CHECK(!pharos_dot11_reason(f, sizeof(f), &ev, &reason),
          "beacons carry no reason code");
}

/* WPS IS NOT ALWAYS THE FIRST VENDOR ELEMENT. A beacon with WMM ahead of
 * WPS read as "no WPS", and the same router's probe response, ordered the
 * other way, read as "WPS" - a posture that blinked frame to frame. */

/* THE PRIVACY BIT IS IN THE CAPABILITY FIELD, NOT THE FRAME CONTROL. */
static void test_dot11_privacy_bit(void)
{
    banner("dot11: a WEP network needs a key, an open one does not");
    uint8_t b[16];
    memset(b, 0, sizeof(b));
    CHECK(!pharos_dot11_privacy(b, 12), "capability 0x0000: open");
    b[10] = 0x11; /* ESS + Privacy */
    CHECK(pharos_dot11_privacy(b, 12), "capability bit 4: needs a key");
    CHECK(!pharos_dot11_privacy(b, 11), "a runt body says nothing");
    CHECK(!pharos_dot11_privacy(NULL, 12), "no body says nothing");
}


/* THE POSTURES CENSUS COULD NOT SEE: enterprise AKMs, FT-PSK, TKIP in the
 * pairwise list. Every corporate SSID was "unrecognised - not graded". */
static void test_dot11_rsn_names_every_common_posture(void)
{
    banner("dot11: enterprise, FT-PSK and TKIP are read from the RSN element");
    uint8_t b[64];
    memset(b, 0, 12);
    size_t n = 12;
    b[n++] = PHAROS_IE_RSN; b[n++] = 28;
    b[n++] = 1; b[n++] = 0;                                  /* version   */
    b[n++] = 0x00; b[n++] = 0x0F; b[n++] = 0xAC; b[n++] = 2; /* group TKIP */
    b[n++] = 2; b[n++] = 0;                                  /* 2 pairwise */
    b[n++] = 0x00; b[n++] = 0x0F; b[n++] = 0xAC; b[n++] = 2; /* TKIP       */
    b[n++] = 0x00; b[n++] = 0x0F; b[n++] = 0xAC; b[n++] = 4; /* CCMP       */
    b[n++] = 2; b[n++] = 0;                                  /* 2 AKMs     */
    b[n++] = 0x00; b[n++] = 0x0F; b[n++] = 0xAC; b[n++] = 1; /* 802.1X     */
    b[n++] = 0x00; b[n++] = 0x0F; b[n++] = 0xAC; b[n++] = 4; /* FT-PSK     */
    b[n++] = 0x80; b[n++] = 0x00;                            /* MFP capable */
    pharos_rsn_t r;
    CHECK(pharos_dot11_rsn(b, n, &r) && r.has_rsn, "parsed");
    CHECK(r.has_8021x, "enterprise is named");
    CHECK(r.has_psk, "FT-PSK is PSK");
    CHECK(r.tkip_pairwise && r.ccmp_pairwise, "mixed mode is seen as mixed");
    CHECK(!r.has_other_akm, "nothing unknown in it");
    CHECK(r.mfp_capable && !r.mfp_required, "capabilities still read");
}

/* Builds a body: fixed parameters, a name, WMM, then a WPA element holding
 * `payload` after its OUI and type. */
static size_t wpa1_body(uint8_t *b, const uint8_t *payload, uint8_t plen)
{
    size_t n = 0;
    memset(b, 0, 12); n = 12;
    b[n++] = 0; b[n++] = 3; b[n++] = 'a'; b[n++] = 'b'; b[n++] = 'c';
    b[n++] = 221; b[n++] = 7;
    b[n++] = 0x00; b[n++] = 0x50; b[n++] = 0xF2; b[n++] = 0x02;
    b[n++] = 1; b[n++] = 0; b[n++] = 0;
    b[n++] = 221; b[n++] = (uint8_t)(4u + plen);
    b[n++] = 0x00; b[n++] = 0x50; b[n++] = 0xF2; b[n++] = 0x01;
    memcpy(b + n, payload, plen); n += plen;
    return n;
}

static void test_dot11_wpa_element_pairwise(void)
{
    banner("dot11: what the original WPA element offers a client");
    uint8_t b[96];
    bool tkip = true, ccmp = true;

    /* Version 1, group TKIP, two pairwise: TKIP and CCMP. */
    static const uint8_t both[] = { 1, 0, 0x00, 0x50, 0xF2, 0x02, 2, 0,
                                    0x00, 0x50, 0xF2, 0x02, 0x00, 0x50, 0xF2, 0x04 };
    size_t n = wpa1_body(b, both, sizeof both);
    CHECK(pharos_dot11_wpa1_pairwise(b, n, 12, &tkip, &ccmp) && tkip && ccmp,
          "TKIP and CCMP both read behind WMM");

    /* Group TKIP, pairwise CCMP only: the group cipher is not an offer. */
    static const uint8_t ccmp_only[] = { 1, 0, 0x00, 0x50, 0xF2, 0x02, 1, 0,
                                         0x00, 0x50, 0xF2, 0x04 };
    n = wpa1_body(b, ccmp_only, sizeof ccmp_only);
    CHECK(pharos_dot11_wpa1_pairwise(b, n, 12, &tkip, &ccmp) && !tkip && ccmp,
          "a TKIP group cipher is not TKIP on offer");

    static const uint8_t tkip_only[] = { 1, 0, 0x00, 0x50, 0xF2, 0x02, 1, 0,
                                         0x00, 0x50, 0xF2, 0x02 };
    n = wpa1_body(b, tkip_only, sizeof tkip_only);
    CHECK(pharos_dot11_wpa1_pairwise(b, n, 12, &tkip, &ccmp) && tkip && !ccmp,
          "pairwise TKIP is read");

    /* Nothing after the version: the default, which is TKIP. */
    static const uint8_t bare[] = { 1, 0 };
    n = wpa1_body(b, bare, sizeof bare);
    CHECK(pharos_dot11_wpa1_pairwise(b, n, 12, &tkip, &ccmp) && tkip && !ccmp,
          "an element that lists nothing offers the default");

    /* Cut in the middle of the count: present, and nothing claimed. */
    static const uint8_t cut[] = { 1, 0, 0x00, 0x50, 0xF2, 0x02, 1 };
    n = wpa1_body(b, cut, sizeof cut);
    CHECK(pharos_dot11_wpa1_pairwise(b, n, 12, &tkip, &ccmp) && !tkip && !ccmp,
          "a cut element is present and claims nothing");

    /* A count larger than the bytes: only the bytes are read. */
    static const uint8_t lie[] = { 1, 0, 0x00, 0x50, 0xF2, 0x02, 200, 0,
                                   0x00, 0x50, 0xF2, 0x04 };
    n = wpa1_body(b, lie, sizeof lie);
    CHECK(pharos_dot11_wpa1_pairwise(b, n, 12, &tkip, &ccmp) && !tkip && ccmp,
          "a count beyond the element reads only what is there");

    /* Another vendor's suite is not ours to name. */
    static const uint8_t other[] = { 1, 0, 0x00, 0x50, 0xF2, 0x02, 1, 0,
                                     0x00, 0x0F, 0xAC, 0x02 };
    n = wpa1_body(b, other, sizeof other);
    CHECK(pharos_dot11_wpa1_pairwise(b, n, 12, &tkip, &ccmp) && !tkip && !ccmp,
          "a suite under another OUI is not read as TKIP");

    /* No WPA element at all (WMM only). */
    n = wpa1_body(b, both, sizeof both);
    CHECK(!pharos_dot11_wpa1_pairwise(b, 12 + 5 + 9, 12, &tkip, &ccmp) && !tkip && !ccmp,
          "no WPA element, no answer");
    CHECK(!pharos_dot11_wpa1_pairwise(NULL, 0, 12, &tkip, &ccmp), "nothing to read");
    CHECK(pharos_dot11_wpa1_pairwise(b, n, 12, NULL, NULL), "the flags are optional");
}

static void test_dot11_wps_behind_another_vendor_element(void)
{
    banner("dot11: WPS found behind WMM, and not invented");
    uint8_t b[64];
    size_t n = 0;
    memset(b, 0, 12); n = 12;                      /* fixed parameters   */
    b[n++] = 0; b[n++] = 3; b[n++] = 'a'; b[n++] = 'b'; b[n++] = 'c';
    b[n++] = 221; b[n++] = 7;                      /* WMM: 00:50:F2 type 2 */
    b[n++] = 0x00; b[n++] = 0x50; b[n++] = 0xF2; b[n++] = 0x02;
    b[n++] = 1; b[n++] = 0; b[n++] = 0;
    const size_t before_wps = n;
    b[n++] = 221; b[n++] = 4;                      /* WPS: 00:50:F2 type 4 */
    b[n++] = 0x00; b[n++] = 0x50; b[n++] = 0xF2; b[n++] = 0x04;
    static const uint8_t msft[3] = { 0x00, 0x50, 0xF2 };
    CHECK(pharos_dot11_has_vendor_ie(b, n, 12, msft, 0x04), "WPS behind WMM is found");
    CHECK(pharos_dot11_has_vendor_ie(b, n, 12, msft, 0x02), "WMM is found");
    CHECK(!pharos_dot11_has_vendor_ie(b, before_wps, 12, msft, 0x04),
          "and not found when it is not there");
    CHECK(!pharos_dot11_has_vendor_ie(b, n - 1, 12, msft, 0x04),
          "a truncated element is not read past the end");
}

static void test_dot11_ies(void)
{
    banner("dot11: information elements");
    /* 12 bytes of fixed parameters, then SSID, DS param, RSN. */
    uint8_t body[128];
    memset(body, 0, sizeof(body));
    size_t n = 12;

    body[n++] = PHAROS_IE_SSID;
    body[n++] = 5;
    memcpy(body + n, "pharo", 5);
    n += 5;

    body[n++] = PHAROS_IE_DS_PARAM;
    body[n++] = 1;
    body[n++] = 6;

    const size_t rsn_at = n;
    body[n++] = PHAROS_IE_RSN;
    const size_t rsn_len_at = n++;
    const size_t rsn_start = n;
    body[n++] = 0x01; body[n++] = 0x00;                      /* version 1 */
    body[n++] = 0x00; body[n++] = 0x0F; body[n++] = 0xAC; body[n++] = 0x04; /* CCMP */
    body[n++] = 0x01; body[n++] = 0x00;                      /* 1 pairwise */
    body[n++] = 0x00; body[n++] = 0x0F; body[n++] = 0xAC; body[n++] = 0x04;
    body[n++] = 0x01; body[n++] = 0x00;                      /* 1 AKM */
    body[n++] = 0x00; body[n++] = 0x0F; body[n++] = 0xAC; body[n++] = 0x08; /* SAE */
    body[n++] = 0xC0; body[n++] = 0x00;   /* caps: MFPR|MFPC */
    body[rsn_len_at] = (uint8_t)(n - rsn_start);

    uint8_t len = 0;
    const uint8_t *ssid = pharos_dot11_find_ie(body, n, PHAROS_IE_SSID, &len);
    CHECK(ssid != NULL, "SSID element found");
    CHECK_EQ(len, 5);
    CHECK(ssid && memcmp(ssid, "pharo", 5) == 0, "SSID payload");

    const uint8_t *ds = pharos_dot11_find_ie(body, n, PHAROS_IE_DS_PARAM, &len);
    CHECK(ds != NULL && ds[0] == 6, "channel from DS parameter set");
    CHECK(pharos_dot11_find_ie(body, n, 200, &len) == NULL, "absent element");

    pharos_rsn_t rsn;
    CHECK(pharos_dot11_rsn(body, n, &rsn), "RSN parsed");
    CHECK(rsn.has_rsn && rsn.has_sae, "WPA3-Personal detected");
    CHECK(!rsn.has_psk, "no WPA2-PSK AKM in this beacon");
    CHECK(rsn.mfp_required && rsn.mfp_capable, "management frame protection required");

    /* An element that claims more bytes than the frame holds must stop the
     * walk. This is the one place a hostile beacon could reach past us. */
    uint8_t evil[32];
    memset(evil, 0, sizeof(evil));
    evil[12] = PHAROS_IE_SSID;
    evil[13] = 200; /* lies */
    CHECK(pharos_dot11_find_ie(evil, sizeof(evil), PHAROS_IE_SSID, &len) == NULL,
          "over-long element rejected");
    CHECK(pharos_dot11_find_ie(body, 4, PHAROS_IE_SSID, &len) == NULL,
          "body shorter than the fixed parameters");

    /* Truncate the RSN element mid-way at every offset: none may misparse. */
    for (size_t cut = rsn_at; cut <= n; cut++) {
        pharos_rsn_t partial;
        (void)pharos_dot11_rsn(body, cut, &partial);
        CHECK(!(partial.mfp_required && !partial.mfp_capable),
              "truncation never yields required-without-capable at %zu", cut);
    }
}

static void test_dot11_ie_window_cannot_underflow(void)
{
    banner("dot11: a runt beacon carries no elements, and cannot underflow");

    /* THE REMOTE MEMORY-SAFETY BUG THIS EXISTS TO PREVENT.
     *
     * The radio computed the element window itself as `body_len - 12`, which
     * is unsigned. A 28-byte beacon gives body_len = 4, so the subtraction
     * wrapped, truncated to 65528, and a parser walked up to 64 KB past the
     * driver's receive buffer - from inside the promiscuous callback, on one
     * frame, sent by anyone. Reproduced under AddressSanitizer against the
     * real parser before the fix.
     *
     * Two questions were being answered by one flag. WHICH offset the
     * elements start at is a property of the subtype; WHETHER they are
     * reachable is a property of this frame. */
    size_t off = 999, len = 999;

    /* Every body length a beacon can arrive with, including the ones that
     * cannot hold their own fixed parameters. */
    for (size_t blen = 0; blen <= 64u; blen++) {
        const bool ok = pharos_dot11_ie_window(PHAROS_ST_BEACON, blen,
                                               &off, &len);
        CHECK(off == 12u, "a beacon's elements always start at 12 (blen=%u)",
              (unsigned)blen);
        if (blen < 12u) {
            CHECK(!ok, "blen=%u is too short to have elements", (unsigned)blen);
            CHECK(len == 0u, "and the length is zero, not enormous (got %u)",
                  (unsigned)len);
        } else {
            CHECK(ok, "blen=%u reaches its elements", (unsigned)blen);
            CHECK(len == blen - 12u, "with the right length");
            CHECK(len <= blen, "which can never exceed the body");
        }
    }

    /* The exact frame from the report: 28 bytes total, 24 of header, so a
     * 4-byte body. Before the fix this produced 65528. */
    CHECK(!pharos_dot11_ie_window(PHAROS_ST_BEACON, 4u, &off, &len),
          "the 28-byte runt beacon is refused");
    CHECK(len == 0u, "and yields no window (got %u)", (unsigned)len);

    /* A probe request has no fixed parameters, so even an empty body is a
     * legitimate window starting at zero. */
    CHECK(pharos_dot11_ie_window(PHAROS_ST_PROBE_REQ, 0u, &off, &len),
          "a probe request needs no fixed parameters");
    CHECK(off == 0u && len == 0u, "and starts at zero");
}

static void test_dot11_ie_chain(void)
{
    banner("dot11: an element window is not a subtype test");
    {
        /* THE TRAP THIS PREDICATE EXISTS TO CLOSE.
         *
         * pharos_dot11_ie_window() answers a LENGTH question. For every
         * subtype with no fixed parameters the offset is zero, so its length
         * test cannot fail and it returns true for anything - including a
         * deauthentication frame, whose body is a two-byte reason code and not
         * an element chain at all.
         *
         * Read as "does this frame carry elements", that let a crafted deauth
         * have its reason code parsed as the first tag/len pair, and a router
         * make, model and exposed WPS PIN asserted against any BSSID the
         * sender named. */
        size_t off = 99, len = 99;
        CHECK(pharos_dot11_ie_window(PHAROS_ST_DEAUTH, 32, &off, &len),
              "the window call does answer true for a deauth - that is the trap");
        CHECK(off == 0, "a deauth's window offset should be 0, got %u",
              (unsigned)off);

        /* The predicate that actually answers the question. */
        CHECK(pharos_dot11_body_is_ie_chain(PHAROS_ST_BEACON), "beacon");
        CHECK(pharos_dot11_body_is_ie_chain(PHAROS_ST_PROBE_RESP), "probe response");
        CHECK(!pharos_dot11_body_is_ie_chain(PHAROS_ST_DEAUTH),
              "a deauth body is a reason code, not elements");
        CHECK(!pharos_dot11_body_is_ie_chain(PHAROS_ST_DISASSOC), "disassoc");
        CHECK(!pharos_dot11_body_is_ie_chain(PHAROS_ST_AUTH), "auth");
        CHECK(!pharos_dot11_body_is_ie_chain(PHAROS_ST_ASSOC_REQ), "assoc request");
        CHECK(!pharos_dot11_body_is_ie_chain(PHAROS_ST_ASSOC_RESP), "assoc response");
        /* A probe REQUEST does carry elements at offset 0, but they are the
         * client's, not an access point's - so it is not an element chain for
         * anything that attributes what it finds to a BSSID. */
        CHECK(!pharos_dot11_body_is_ie_chain(PHAROS_ST_PROBE_REQ),
              "a probe request's elements belong to the client, not an AP");
    }
}

int main(void)
{
    test_dot11_ie_window_cannot_underflow();
    test_dot11_ie_chain();
    printf("Pharos host tests\n");
    test_bus();
    test_lens();
    test_round();
    test_dot11_header();
    test_dot11_ies();
    test_dot11_wpa_element_pairwise();
    test_dot11_wps_behind_another_vendor_element();
    test_dot11_privacy_bit();
    test_dot11_rsn_names_every_common_posture();
    test_watch();
    test_rival();
    test_acoustic();
    test_attrib();
    test_pulse();
    test_skew();
    test_theme();
    test_style();
    test_halo();
    test_catalogue();
    test_tower();
    test_air();
    test_fan();
    test_fix_watch();
    test_fix_harvest();
    test_fix_tags();
    test_fix_names();
    test_fix_estate();
    test_fix_plumbing();
    test_survey();
    test_ring();
    test_motion();
    test_roster();
    test_wps();
    test_frame();
    test_census();
    test_twin();
    test_report();
    test_dial();
    test_probe_an_ambiguous_match_links_nobody();
    test_probe_classify();
    test_probe_grading();
    test_probe_link_needs_recency();
    test_power();
    test_region();
    test_range_determinism();
    test_range_flood();
    test_range_proven();
    test_range_calm_and_roaming();
    test_range_probe_leak();
    test_range_beacon_flood();
    test_range_karma();
    test_range_pair_spam();
    test_range_hs_grab();
    test_range_pmkid();
    test_range_vocabulary();
    test_sha256();
    test_chain();
    test_karma();
    test_flood();
    test_opsec();
    test_locate();
    test_console_tokenise();
    test_console_dispatch();
    test_console_help_and_safety();
    test_sentinel();
    test_harvest();
    test_aegis();
    test_squall();
    test_ie_offsets();
    test_vigil();
    test_vigil_page();
    test_ward11();
    test_tamper();

    printf("\n%u checks, %u failures\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

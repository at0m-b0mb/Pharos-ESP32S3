/* Host tests for the WPS information element parser.
 *
 * These bytes come off the air from strangers, and the failure modes are
 * asymmetric. A miss costs a finding. A MISPARSE produces a confident model
 * string assembled from somebody else's bytes - which then goes on the glass,
 * into a report, and into whatever the operator looks up next. So the tests
 * are byte-level fixtures shaped exactly like real beacons, plus a set of
 * malformed ones that must not walk off the end of the buffer.
 */
#include <stdio.h>
#include <string.h>

#include "pharos_wps.h"
#include "test_support.h"

/* A WPS vendor IE as it appears in a beacon: id 221, length, MS OUI 00:50:F2,
 * type 0x04, then attributes. */
static const uint8_t k_archer[] = {
    /* an SSID element first, so the parser has to walk past something */
    0x00, 0x04, 'H', 'o', 'm', 'e',
    /* supported rates, likewise */
    0x01, 0x04, 0x82, 0x84, 0x8B, 0x96,
    /* the WPS element */
    0xDD, 0x32, 0x00, 0x50, 0xF2, 0x04,
    0x10, 0x4A, 0x00, 0x01, 0x10,             /* version 1.0        */
    0x10, 0x44, 0x00, 0x01, 0x02,             /* state: configured  */
    0x10, 0x08, 0x00, 0x02, 0x01, 0x0C,       /* config: keypad|label|display */
    0x10, 0x21, 0x00, 0x07, 'T','P','-','L','I','N','K',
    0x10, 0x23, 0x00, 0x09, 'A','r','c','h','e','r',' ','C','7',
    0x10, 0x24, 0x00, 0x02, 'v','2',
};

static void test_wps_reads_the_plate(void)
{
    banner("wps: manufacturer, model and model number come out intact");
    pwps_info_t w;
    CHECK(pwps_parse(k_archer, (uint16_t)sizeof(k_archer), &w),
          "the element is found past the SSID and rates");
    CHECK(w.present, "and marked present");
    CHECK(strcmp(w.manufacturer, "TP-LINK") == 0, "manufacturer: %s",
          w.manufacturer);
    CHECK(strcmp(w.model, "Archer C7") == 0, "model: %s", w.model);
    CHECK(strcmp(w.model_number, "v2") == 0, "model number: %s",
          w.model_number);
    CHECK_EQ(w.version, 0x10);
    CHECK_EQ(w.state, 2);

    /* THE POINT OF ALL THIS: a string somebody can look up. */
    char d[48];
    pwps_model(&w, d, sizeof(d));
    CHECK(strcmp(d, "TP-LINK Archer C7 v2") == 0, "described as: %s", d);
}

/* THE VULNERABILITY THAT IS IN THE ELEMENT ITSELF. */
static void test_wps_pin_exposure(void)
{
    banner("wps: the PIN exposure is read from what the beacon advertises");
    pwps_info_t w;
    pwps_parse(k_archer, (uint16_t)sizeof(k_archer), &w);
    CHECK(pwps_pin_exposed(&w),
          "keypad and label offered, not locked - the flaw applies");

    /* PUSH-BUTTON ONLY is not reachable by the PIN attack, and saying it were
     * would be the false positive that teaches somebody to ignore this. */
    uint8_t pb[sizeof(k_archer)];
    memcpy(pb, k_archer, sizeof(pb));
    /* config methods -> pushbutton only (0x0080) */
    for (unsigned i = 0; i + 1 < sizeof(pb); i++) {
        if (pb[i] == 0x10 && pb[i + 1] == 0x08) {
            pb[i + 4] = 0x00;
            pb[i + 5] = 0x80;
            break;
        }
    }
    pwps_info_t p;
    pwps_parse(pb, (uint16_t)sizeof(pb), &p);
    CHECK_EQ(p.config_methods, 0x0080);
    CHECK(!pwps_pin_exposed(&p), "push-button only is not PIN-exposed");

    /* A REGISTRAR THAT HAS LOCKED ITSELF is the defence working. */
    static const uint8_t locked[] = {
        0xDD, 0x14, 0x00, 0x50, 0xF2, 0x04,
        0x10, 0x08, 0x00, 0x02, 0x01, 0x0C,   /* PIN methods offered */
        0x10, 0x57, 0x00, 0x01, 0x01,         /* AP setup LOCKED     */
        0x10, 0x4A, 0x00, 0x01, 0x10,
    };
    pwps_info_t l;
    CHECK(pwps_parse(locked, (uint16_t)sizeof(locked), &l), "parsed");
    CHECK(l.has_locked && l.locked, "the lock is read");
    CHECK(!pwps_pin_exposed(&l), "a locked registrar is not exposed");

    /* No WPS element at all is not an exposure. */
    pwps_info_t none;
    memset(&none, 0, sizeof(none));
    CHECK(!pwps_pin_exposed(&none), "absent WPS is not exposed");
    CHECK(!pwps_pin_exposed(NULL), "and NULL is survivable");
}

/* WPA1 USES THE SAME OUI. Matching on it alone would parse cipher suites as a
 * model name - a confident string of rubbish, which is the worst outcome here. */

/* WPS 2.0 SAYS SO ONLY IN THE VENDOR EXTENSION, and mandates the lockout
 * that makes the PIN attack fail - so a stock 2.0 router listing Display
 * and Keypad methods is not "brute-forceable". */
static void test_wps_two_point_oh_mandates_the_lockout(void)
{
    banner("wps: a WPS 2.0 device is not reported as PIN-exposed");
    uint8_t ie[sizeof(k_archer) + 11];
    memcpy(ie, k_archer, sizeof(k_archer));
    /* Append the WFA vendor extension: 0x1049 len 6: OUI 00:37:2A,
     * subelement 0 (Version2) len 1 value 0x20. */
    static const uint8_t v2[10] = { 0x10, 0x49, 0x00, 0x06,
                                    0x00, 0x37, 0x2A, 0x00, 0x01, 0x20 };
    memcpy(ie + sizeof(k_archer), v2, 10);
    ie[13] = (uint8_t)(ie[13] + 10u); /* the WPS element grows to hold it */
    pwps_info_t w;
    CHECK(pwps_parse(ie, (uint16_t)(sizeof(k_archer) + 10), &w), "parsed with the extension");
    CHECK_EQ(w.version2, 0x20);
    CHECK(!pwps_pin_exposed(&w), "WPS 2.0 with keypad methods: the lockout applies");
    pwps_info_t one;
    pwps_parse(k_archer, (uint16_t)sizeof(k_archer), &one);
    CHECK_EQ(one.version2, 0);
    CHECK(pwps_pin_exposed(&one), "and a 1.0 device still is");
}

static void test_wps_not_confused_by_wpa1(void)
{
    banner("wps: a WPA1 element is not mistaken for a WPS one");
    static const uint8_t wpa1[] = {
        0xDD, 0x16, 0x00, 0x50, 0xF2, 0x01,   /* type 0x01 = WPA1, not WPS */
        0x01, 0x00, 0x00, 0x50, 0xF2, 0x02,
        0x02, 0x00, 0x00, 0x50, 0xF2, 0x04,
        0x00, 0x50, 0xF2, 0x02, 0x01, 0x00,
    };
    pwps_info_t w;
    CHECK(!pwps_parse(wpa1, (uint16_t)sizeof(wpa1), &w),
          "the type byte distinguishes them");
    CHECK(!w.present, "and nothing is reported");
    CHECK(w.model[0] == '\0', "no model invented from cipher suites");
}

/* MALFORMED INPUT. Every one of these is a plausible thing to receive - a
 * truncated capture, a buggy access point, or somebody deliberately probing
 * what this does. None may read past the buffer or fail to terminate. */
static void test_wps_hostile_input(void)
{
    banner("wps: malformed elements are survived, not trusted");

    /* An attribute claiming more length than the element holds. */
    static const uint8_t overrun[] = {
        0xDD, 0x0C, 0x00, 0x50, 0xF2, 0x04,
        0x10, 0x23, 0xFF, 0xFF, 'A', 'B',     /* model name, length 65535 */
    };
    pwps_info_t w;
    pwps_parse(overrun, (uint16_t)sizeof(overrun), &w);
    CHECK(w.model[0] == '\0', "an over-long attribute is refused, not clamped");

    /* An IE claiming more length than the frame holds. */
    static const uint8_t ie_overrun[] = { 0xDD, 0x7F, 0x00, 0x50, 0xF2, 0x04 };
    CHECK(!pwps_parse(ie_overrun, (uint16_t)sizeof(ie_overrun), &w),
          "an over-long IE is refused");

    /* Zero-length everything - must terminate. */
    static const uint8_t zeros[] = {
        0xDD, 0x08, 0x00, 0x50, 0xF2, 0x04, 0x10, 0x23, 0x00, 0x00,
    };
    CHECK(pwps_parse(zeros, (uint16_t)sizeof(zeros), &w), "a zero attribute parses");
    CHECK(w.model[0] == '\0', "and yields nothing");

    /* Empty and NULL. */
    CHECK(!pwps_parse(NULL, 0, &w), "NULL input");
    CHECK(!pwps_parse(k_archer, 0, &w), "zero length");
    CHECK(!pwps_parse(k_archer, 3, &w), "a truncated first element");
    CHECK(!pwps_parse(k_archer, (uint16_t)sizeof(k_archer), NULL), "NULL output");

    /* NON-PRINTABLE bytes in a model name are dropped, not rendered. This one
     * goes straight onto the glass and into reports. */
    static const uint8_t nasty[] = {
        0xDD, 0x0E, 0x00, 0x50, 0xF2, 0x04,
        0x10, 0x23, 0x00, 0x06, 'A', 0x1B, '[', '2', 'J', 'B',
    };
    pwps_parse(nasty, (uint16_t)sizeof(nasty), &w);
    for (const char *p = w.model; *p; p++) {
        CHECK((unsigned char)*p >= 0x20 && (unsigned char)*p < 0x7F,
              "every rendered byte is printable");
    }
    CHECK(strcmp(w.model, "A[2JB") == 0, "the escape is removed: %s", w.model);
}

/* Placeholder serials are the norm, and crying wolf about them would bury the
 * models that genuinely do leak one. */
static void test_wps_serial_placeholders(void)
{
    banner("wps: a placeholder serial number is not a leak");
    struct { const char *val; bool leak; } k[] = {
        { "00000000", false }, { "12345678", false }, { "none", false },
        { "--------", false }, { "0", false },        { "A1B2C3D4", true },
    };
    for (unsigned i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        uint8_t buf[64];
        const unsigned n = (unsigned)strlen(k[i].val);
        unsigned j = 0;
        buf[j++] = 0xDD;
        buf[j++] = (uint8_t)(4u + 4u + n);
        buf[j++] = 0x00; buf[j++] = 0x50; buf[j++] = 0xF2; buf[j++] = 0x04;
        buf[j++] = 0x10; buf[j++] = 0x42;
        buf[j++] = 0x00; buf[j++] = (uint8_t)n;
        memcpy(&buf[j], k[i].val, n);
        j += n;
        pwps_info_t w;
        pwps_parse(buf, (uint16_t)j, &w);
        CHECK(w.serial_leaked == k[i].leak, "serial %s leak=%d", k[i].val,
              (int)w.serial_leaked);
    }
}

#define SEEN_OK(c) CHECK((c), "%s", #c)

/* The beacon and the probe response of one access point, as hostapd builds
 * them: the beacon says only that WPS is there and configured, the probe
 * response carries the config methods and the plate. */
static const uint8_t k_wps_beacon_only[] = {
    0x00, 0x04, 'H', 'o', 'm', 'e',
    0xDD, 0x0E, 0x00, 0x50, 0xF2, 0x04,
    0x10, 0x4A, 0x00, 0x01, 0x10,
    0x10, 0x44, 0x00, 0x01, 0x02,
};

static void test_wps_a_quiet_beacon_does_not_close_the_door(void)
{
    banner("wps: a beacon with nothing to say leaves the probe response wanted");
    static const uint8_t ap[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55 };
    pwps_seen_t t;
    pwps_seen_reset(&t);
    pwps_info_t w;

    SEEN_OK(pwps_seen_want(&t, ap, true));
    SEEN_OK(pwps_parse(k_wps_beacon_only, (uint16_t)sizeof(k_wps_beacon_only), &w));
    SEEN_OK(w.present && w.config_methods == 0);
    SEEN_OK(!pwps_seen_note(&t, ap, &w));        /* nothing to announce      */
    SEEN_OK(!pwps_seen_want(&t, ap, true));      /* its beacons: not again   */
    SEEN_OK(pwps_seen_want(&t, ap, false));      /* its probe response: yes  */

    SEEN_OK(pwps_parse(k_archer, (uint16_t)sizeof(k_archer), &w));
    SEEN_OK(pwps_pin_exposed(&w));
    SEEN_OK(pwps_seen_note(&t, ap, &w));         /* announced, with the PIN  */
    SEEN_OK(!pwps_seen_want(&t, ap, false));     /* and that is the end      */
    SEEN_OK(!pwps_seen_want(&t, ap, true));
    SEEN_OK(!pwps_seen_note(&t, ap, &w));        /* never twice              */
}

static void test_wps_a_plate_without_methods_may_be_completed_once(void)
{
    banner("wps: a model heard first is completed by the config methods, once");
    static const uint8_t ap[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x66 };
    pwps_seen_t t;
    pwps_seen_reset(&t);
    pwps_info_t partial;
    memset(&partial, 0, sizeof(partial));
    partial.present = true;
    snprintf(partial.manufacturer, sizeof(partial.manufacturer), "TP-LINK");

    SEEN_OK(pwps_seen_note(&t, ap, &partial));
    SEEN_OK(!pwps_seen_note(&t, ap, &partial));  /* the same again: no       */
    SEEN_OK(!pwps_seen_want(&t, ap, true));
    SEEN_OK(pwps_seen_want(&t, ap, false));

    pwps_info_t full;
    SEEN_OK(pwps_parse(k_archer, (uint16_t)sizeof(k_archer), &full));
    SEEN_OK(pwps_seen_note(&t, ap, &full));
    SEEN_OK(!pwps_seen_want(&t, ap, false));
}

static void test_wps_a_full_table_keeps_room_for_something_to_say(void)
{
    banner("wps: silent access points cannot fill the table against a talker");
    pwps_seen_t t;
    pwps_seen_reset(&t);
    pwps_info_t quiet, full;
    SEEN_OK(pwps_parse(k_wps_beacon_only, (uint16_t)sizeof(k_wps_beacon_only), &quiet));
    SEEN_OK(pwps_parse(k_archer, (uint16_t)sizeof(k_archer), &full));

    uint8_t a[6] = { 0x02, 0, 0, 0, 0, 0 };
    for (unsigned i = 0; i < PWPS_SEEN_N; i++) {
        a[5] = (uint8_t)i;
        SEEN_OK(!pwps_seen_note(&t, a, &quiet));
    }
    SEEN_OK(t.n == PWPS_SEEN_N);

    /* A newcomer's beacon is not worth parsing now; its probe response is. */
    uint8_t late[6] = { 0x04, 0, 0, 0, 0, 1 };
    SEEN_OK(!pwps_seen_want(&t, late, true));
    SEEN_OK(pwps_seen_want(&t, late, false));
    SEEN_OK(pwps_seen_note(&t, late, &full));
    SEEN_OK(t.n == PWPS_SEEN_N);
    SEEN_OK(!pwps_seen_want(&t, late, false));

    /* A newcomer with nothing to say does not push anybody out. */
    uint8_t mute[6] = { 0x04, 0, 0, 0, 0, 2 };
    SEEN_OK(!pwps_seen_note(&t, mute, &quiet));

    /* And when every row has spoken, a further talker is not announced on
     * every frame for ever: it is not announced at all. */
    for (unsigned i = 0; i < PWPS_SEEN_N; i++) {
        a[0] = 0x06; a[5] = (uint8_t)i;
        (void)pwps_seen_note(&t, a, &full);
    }
    uint8_t extra[6] = { 0x08, 0, 0, 0, 0, 9 };
    unsigned said = 0;
    for (unsigned i = 0; i < 50; i++) {
        if (pwps_seen_want(&t, extra, false) && pwps_seen_note(&t, extra, &full)) said++;
    }
    SEEN_OK(said == 0);
}

void test_wps(void)
{
    test_wps_a_quiet_beacon_does_not_close_the_door();
    test_wps_a_plate_without_methods_may_be_completed_once();
    test_wps_a_full_table_keeps_room_for_something_to_say();
    test_wps_two_point_oh_mandates_the_lockout();
    test_wps_reads_the_plate();
    test_wps_pin_exposure();
    test_wps_not_confused_by_wpa1();
    test_wps_hostile_input();
    test_wps_serial_placeholders();
}

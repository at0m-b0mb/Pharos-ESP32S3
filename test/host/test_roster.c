/* Host tests for the device roster.
 *
 * The failure that matters here is not a miscounted device. It is Roster
 * saying something about a device it cannot support - naming a vulnerability
 * it never tested for, or calling a randomised address a fixed one and telling
 * somebody they are trackable when they are not.
 */
#include <string.h>

#include "pharos_event.h"
#include "pharos_lens.h"
#include "pharos_roster.h"
#include "test_support.h"

#define T0 1000000000ull

static const uint8_t AP_TPLINK[6]  = { 0x14, 0xCC, 0x20, 0x11, 0x22, 0x33 };
static const uint8_t CAM_WYZE[6]   = { 0x2C, 0xAA, 0x8E, 0x01, 0x02, 0x03 };
static const uint8_t PHONE_FIX[6]  = { 0x3C, 0x06, 0x30, 0xAA, 0xBB, 0xCC };
static const uint8_t PHONE_RAND[6] = { 0x4E, 0x11, 0x22, 0x33, 0x44, 0x55 };
static const uint8_t ESP_IOT[6]    = { 0x24, 0x0A, 0xC4, 0x09, 0x08, 0x07 };

static rd_secpost_t sec_wpa2(void)
{
    rd_secpost_t s = { .privacy = true, .wpa1 = false, .tkip = false,
                       .rsn_flags = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK |
                                    PHAROS_RSN_F_MFP_CAPABLE };
    return s;
}
static rd_secpost_t sec_open(void)
{
    rd_secpost_t s = { 0 };
    return s;
}
static rd_secpost_t sec_wep(void)
{
    rd_secpost_t s = { .privacy = true };
    return s;
}

static void test_roster_identifies_by_oui(void)
{
    banner("roster: a device is named by who made it, without asking it");
    rd_roster_t r;
    rd_reset(&r);

    const rd_secpost_t w = sec_wpa2();
    rd_observe_wifi(&r, AP_TPLINK, true, "Sunset12", &w, 6, -42, NULL, T0);
    rd_observe_wifi(&r, CAM_WYZE, false, NULL, NULL, 6, -70, NULL, T0);

    CHECK_EQ(rd_count(&r), 2);
    CHECK(rd_vendor(AP_TPLINK) != NULL, "the AP's vendor is known");
    CHECK(strcmp(rd_vendor(AP_TPLINK), "TP-Link") == 0, "and it is TP-Link");
    CHECK(strcmp(rd_vendor(CAM_WYZE), "Wyze") == 0, "the camera is a Wyze");
    CHECK(rd_class_of_oui(CAM_WYZE) == RD_CAMERA, "and classed as a camera");
    CHECK(rd_vendor(PHONE_RAND) == NULL, "an unknown OUI is admitted as unknown");
}

/* BEHAVIOUR BEATS THE OUI TABLE. A vendor makes many products; a thing that
 * beacons is infrastructure whatever its prefix usually ships in. */
static void test_roster_behaviour_refines_class(void)
{
    banner("roster: beaconing means access point, whatever the OUI says");
    rd_roster_t r;
    rd_reset(&r);
    const rd_secpost_t w = sec_wpa2();

    /* An Espressif OUI normally means a small IoT board... */
    CHECK(rd_class_of_oui(ESP_IOT) == RD_IOT, "an ESP is IoT by prefix");
    /* ...but this one is beaconing, so it is acting as an access point. */
    rd_observe_wifi(&r, ESP_IOT, true, "esp-ap", &w, 1, -50, NULL, T0);
    rd_device_t d;
    CHECK(rd_at(&r, 0, &d), "it is on the roster");
    CHECK(d.klass == RD_ACCESS_POINT, "and reclassified by what it does");
    CHECK(strcmp(d.name, "esp-ap") == 0, "carrying the network name it announced");
}

/* THE EXPOSURES ARE READ OFF THE AIR, NOT GUESSED. */
static void test_roster_reads_real_weakness(void)
{
    banner("roster: weakness is read from the beacon, never inferred");
    rd_roster_t r;
    rd_reset(&r);

    const rd_secpost_t open = sec_open();
    const rd_secpost_t wep = sec_wep();
    const rd_secpost_t wpa2 = sec_wpa2();
    const uint8_t b_open[6] = { 0x50, 0xC7, 0xBF, 1, 1, 1 };
    const uint8_t b_wep[6]  = { 0x50, 0xC7, 0xBF, 2, 2, 2 };
    const uint8_t b_good[6] = { 0x50, 0xC7, 0xBF, 3, 3, 3 };

    rd_observe_wifi(&r, b_open, true, "FreeWiFi", &open, 6, -55, NULL, T0);
    rd_observe_wifi(&r, b_wep, true, "OldNet", &wep, 6, -60, NULL, T0);
    rd_observe_wifi(&r, b_good, true, "Home", &wpa2, 6, -40, NULL, T0);

    rd_device_t d;
    /* The open network sorts first: it is the worst thing in the room. */
    CHECK(rd_at(&r, 0, &d), "there is a worst device");
    CHECK((d.exposure & RD_EXP_OPEN) != 0, "the open AP is flagged open");
    CHECK(strstr(rd_exposure_headline(&d), "open") != NULL,
          "and says so in plain words");

    /* And WPA2 with MFP gets no exposure flags at all - a clean device must
     * come back clean, or the whole list becomes noise. */
    for (unsigned i = 0; rd_at(&r, i, &d); i++) {
        if (memcmp(d.mac, b_good, 6) == 0) {
            CHECK_EQ(d.exposure, 0);
            CHECK(rd_exposure_headline(&d) == NULL, "and has no headline");
        }
        if (memcmp(d.mac, b_wep, 6) == 0) {
            CHECK((d.exposure & RD_EXP_WEP) != 0, "WEP is caught");
        }
    }
}

/* MISSING 802.11w IS ONLY WORTH SAYING ABOUT A NETWORK THAT HAS ENCRYPTION.
 * Flagging it on an open AP would bury the real finding under a lesser one. */
static void test_roster_no_mfp_only_when_meaningful(void)
{
    banner("roster: no-802.11w is not flagged on a network with no crypto");
    rd_roster_t r;
    rd_reset(&r);

    rd_secpost_t nomfp = { .privacy = true,
                           .rsn_flags = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK };
    const rd_secpost_t open = sec_open();
    const uint8_t a[6] = { 0x9C, 0x3D, 0xCF, 1, 1, 1 };
    const uint8_t b[6] = { 0x9C, 0x3D, 0xCF, 2, 2, 2 };

    rd_observe_wifi(&r, a, true, "WPA2NoMFP", &nomfp, 6, -50, NULL, T0);
    rd_observe_wifi(&r, b, true, "Open", &open, 6, -50, NULL, T0);

    rd_device_t d;
    for (unsigned i = 0; rd_at(&r, i, &d); i++) {
        if (memcmp(d.mac, a, 6) == 0) {
            CHECK((d.exposure & RD_EXP_NO_MFP) != 0,
                  "an encrypted network without 11w is flagged");
        }
        if (memcmp(d.mac, b, 6) == 0) {
            CHECK((d.exposure & RD_EXP_NO_MFP) == 0,
                  "an open one is not - it has a bigger problem");
        }
    }
}

/* A RANDOMISED MAC IS A DEVICE PROTECTING ITSELF, AND MUST NOT BE CALLED
 * TRACKABLE. Getting this backwards would tell somebody to fix something that
 * is already right. */
static void test_roster_randomised_mac(void)
{
    banner("roster: randomised addresses are not reported as trackable");
    rd_roster_t r;
    rd_reset(&r);

    rd_observe_wifi(&r, PHONE_FIX, false, NULL, NULL, 6, -55, NULL, T0);
    rd_observe_wifi(&r, PHONE_RAND, false, NULL, NULL, 6, -55, NULL, T0);

    rd_device_t d;
    bool saw_fixed = false, saw_rand = false;
    for (unsigned i = 0; rd_at(&r, i, &d); i++) {
        if (memcmp(d.mac, PHONE_FIX, 6) == 0) {
            saw_fixed = true;
            CHECK(!d.randomised_mac, "a burned-in address is not randomised");
            CHECK((d.exposure & RD_EXP_FIXED_MAC) != 0, "and is trackable");
        }
        if (memcmp(d.mac, PHONE_RAND, 6) == 0) {
            saw_rand = true;
            CHECK(d.randomised_mac, "the locally-administered bit is read");
            CHECK((d.exposure & RD_EXP_FIXED_MAC) == 0,
                  "and a randomising device is NOT flagged trackable");
        }
    }
    CHECK(saw_fixed && saw_rand, "both were on the roster");
}

/* THE CWE LIST IS A CHECKLIST FOR A CLASS, NEVER A CLAIM ABOUT A UNIT. */
static void test_roster_cwes_are_per_class(void)
{
    banner("roster: CWEs are per class, and only for classes that have them");
    const char *out[8];

    const unsigned cam = rd_class_cwes(RD_CAMERA, out, 8);
    CHECK(cam >= 3, "a camera has a checklist (%u entries)", cam);
    CHECK(strstr(out[0], "CWE-") != NULL, "each entry names a CWE");

    const unsigned rtr = rd_class_cwes(RD_ROUTER, out, 8);
    CHECK(rtr >= 3, "so does a router");

    /* An unknown device gets NOTHING. Offering a generic checklist for a thing
     * we could not even identify would be filler dressed as advice. */
    CHECK_EQ(rd_class_cwes(RD_UNKNOWN, out, 8), 0);

    /* The cap is honoured - a caller with room for two must not be handed four. */
    CHECK_EQ(rd_class_cwes(RD_CAMERA, out, 2), 2);
}

static void test_roster_expiry_and_capacity(void)
{
    banner("roster: devices go stale, and a full table drops the stalest");
    rd_roster_t r;
    rd_reset(&r);
    const rd_secpost_t w = sec_wpa2();

    rd_observe_wifi(&r, AP_TPLINK, true, "Sunset12", &w, 6, -42, NULL, T0);
    CHECK_EQ(rd_count(&r), 1);
    rd_expire(&r, T0 + RD_STALE_US / 2ull);
    CHECK_EQ(rd_count(&r), 1);
    rd_expire(&r, T0 + RD_STALE_US + 1000000ull);
    CHECK_EQ(rd_count(&r), 0);

    /* Overfill: admitting more than the table holds must not corrupt it. */
    rd_reset(&r);
    for (unsigned i = 0; i < PR_ROSTER_MAX + 20u; i++) {
        uint8_t m[6] = { 0x24, 0x0A, 0xC4, (uint8_t)(i >> 8), (uint8_t)i, 0x00 };
        rd_observe_wifi(&r, m, false, NULL, NULL, 6, -60,
                        NULL, T0 + (uint64_t)i * 1000ull);
    }
    CHECK(rd_count(&r) <= PR_ROSTER_MAX, "the table stays bounded");
    CHECK(rd_count(&r) == PR_ROSTER_MAX, "and stays full");
}

/* THE EXPORT IS THE HONEST ROUTE TO CVEs: it leaves the device, and a machine
 * that is allowed to talk to the internet does the lookup. */
static void test_roster_export_redacts(void)
{
    banner("roster: the export keeps the vendor and hides the host");
    rd_roster_t r;
    rd_reset(&r);
    const rd_secpost_t w = sec_wpa2();
    rd_observe_wifi(&r, AP_TPLINK, true, "Sunset12", &w, 6, -42, NULL, T0);

    char buf[512];
    const unsigned n = rd_export(&r, buf, sizeof(buf), true);
    CHECK(n > 0, "something was written");
    buf[n < sizeof(buf) ? n : sizeof(buf) - 1] = '\0';
    CHECK(strstr(buf, "TP-Link") != NULL, "the vendor survives - it is public");
    CHECK(strstr(buf, "\t-\t") != NULL, "a device with no model says so");
    CHECK(strstr(buf, "14:cc:20") != NULL, "so does the OUI half");
    /* The host-unique half must not appear verbatim. */
    CHECK(strstr(buf, "11:22:33") == NULL, "the host half is hashed away");
    CHECK(strstr(buf, "Sunset12") == NULL, "and the SSID is not exported");

    const unsigned n2 = rd_export(&r, buf, sizeof(buf), false);
    buf[n2 < sizeof(buf) ? n2 : sizeof(buf) - 1] = '\0';
    CHECK(strstr(buf, "11:22:33") != NULL, "unredacted keeps the full address");

    /* A tiny buffer must not be overrun. */
    char small[8];
    const unsigned n3 = rd_export(&r, small, sizeof(small), true);
    CHECK(n3 < sizeof(small), "a small buffer is respected");
}

static void test_roster_degenerate(void)
{
    banner("roster: NULLs are survivable");
    rd_reset(NULL);
    rd_observe_wifi(NULL, AP_TPLINK, true, "x", NULL, 1, -1, NULL, T0);
    rd_observe_ble(NULL, AP_TPLINK, false, "x", 0, NULL, 0, -1, T0);
    rd_expire(NULL, T0);
    CHECK_EQ(rd_count(NULL), 0);
    CHECK_EQ(rd_exposed_count(NULL), 0);
    CHECK(rd_vendor(NULL) == NULL, "a NULL MAC has no vendor");
    rd_device_t d;
    CHECK(!rd_at(NULL, 0, &d), "and no device");
    CHECK(rd_exposure_headline(NULL) == NULL, "and no headline");
    CHECK_EQ(rd_export(NULL, NULL, 0, true), 0);
}

/* EVERY TAG FITS THE COLUMN IT IS DRAWN IN.
 *
 * The list's right-hand column is eleven characters. "WPS on - PIN can be
 * forced" arrived there as "WPS on - PI", which on the glass read as a broken
 * display rather than a fact about somebody's network. */
static void test_roster_tags_fit_the_row(void)
{
    banner("roster: every exposure tag fits a list row");
    const uint16_t flags[] = { RD_EXP_OPEN,      RD_EXP_WEP,
                               RD_EXP_WPA1,      RD_EXP_WPS,
                               RD_EXP_FIXED_MAC, RD_EXP_PROBES_OPEN,
                               RD_EXP_NO_MFP,    RD_EXP_NAME_LEAK };
    for (unsigned i = 0; i < sizeof(flags) / sizeof(flags[0]); i++) {
        rd_device_t d;
        memset(&d, 0, sizeof(d));
        d.exposure = flags[i];
        const char *t = rd_exposure_tag(&d);
        CHECK(t != NULL, "flag 0x%02x has a tag", (unsigned)flags[i]);
        CHECK(strlen(t) <= RD_TAG_MAX, "\"%s\" fits the column", t);
        /* And the short form must name the SAME finding as the long one, or
         * the list and the detail page would disagree about what is wrong. */
        const char *h = rd_exposure_headline(&d);
        CHECK(h != NULL, "and a full sentence for the detail page");
    }
    rd_device_t clean;
    memset(&clean, 0, sizeof(clean));
    CHECK(rd_exposure_tag(&clean) == NULL, "a clean device has no tag");
    CHECK(rd_exposure_tag(NULL) == NULL, "and NULL is survivable");
}

/* THE EXPORT CARRIES THE MODEL, because that is the column a CVE database
 * takes. Without it the export is a list of vendors, which nobody can look
 * anything up against. */
static void test_roster_export_carries_the_model(void)
{
    banner("roster: the export carries the model the AP broadcast");
    rd_roster_t r;
    rd_reset(&r);
    const uint8_t ap[6] = { 0x14, 0xCC, 0x20, 0x11, 0x22, 0x33 };
    rd_secpost_t w = { .privacy = true,
                       .rsn_flags = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK |
                                    PHAROS_RSN_F_MFP_CAPABLE };
    rd_observe_wifi(&r, ap, true, "Sunset12", &w, 6, -42, NULL, T0);
    rd_observe_wps(&r, ap, "TP-Link", "Archer C7 v2", true, T0);

    rd_device_t d;
    CHECK(rd_at(&r, 0, &d), "the AP is on the roster");
    CHECK(strcmp(d.model, "Archer C7 v2") == 0, "and carries its model");
    CHECK((d.exposure & RD_EXP_WPS_PIN) != 0, "and the PIN finding");
    CHECK(strcmp(rd_exposure_tag(&d), "WPS PIN") == 0,
          "which outranks the plain WPS tag");

    char buf[512];
    const unsigned n = rd_export(&r, buf, sizeof(buf), true);
    buf[n < sizeof(buf) ? n : sizeof(buf) - 1] = '\0';
    CHECK(strstr(buf, "Archer C7 v2") != NULL, "the model reaches the export");
    CHECK(strstr(buf, "0x0100") != NULL, "and so does the WPS-PIN bit");
    /* Still no SSID: the model is public, the network name identifies a place. */
    CHECK(strstr(buf, "Sunset12") == NULL, "the SSID still does not");
}

/* THE CAMERA THE VENDOR TABLE CANNOT NAME.
 *
 * Ring, Wyze, Axis and Hikvision are in the OUI table. The no-name camera off
 * a marketplace is not, and one with a randomised address defeats the table
 * outright - and that is the one somebody is most likely to find hidden in a
 * room they are staying in.
 *
 * What no camera can hide is that it uploads, continuously. The test is that
 * CONTINUITY and not the volume, because volume alone flags a laptop pulling
 * a large download and misses a low-bitrate camera entirely.
 */
static void test_roster_streaming_shape(void)
{
    banner("roster: continuous upload is the shape of a camera");

    const uint8_t cam[6] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66 };
    rd_roster_t r;
    rd_reset(&r);

    /* Sixty seconds of steady video: large frames, every second, upward. */
    for (unsigned sec = 0; sec < 60u; sec++) {
        for (unsigned f = 0; f < 30u; f++) {
            rd_observe_traffic(&r, cam, 1400, true,
                               (uint64_t)sec * 1000000ull + f * 30000ull);
        }
    }
    rd_device_t d;
    CHECK(rd_at(&r, 0, &d), "the device is on the roster");
    CHECK(d.exposure & RD_EXP_STREAMING, "steady upload reads as streaming");
    CHECK(rd_upload_duty(&d) >= RD_STREAM_MIN_DUTY, "duty is high (%u%%)",
          (unsigned)rd_upload_duty(&d));

    /* A BURST is not a stream. Somebody sending one large attachment uploads
     * far more in a moment and then stops - high volume, low continuity. */
    const uint8_t laptop[6] = { 0xAA, 0xBB, 0xCC, 0x00, 0x11, 0x22 };
    rd_roster_t b;
    rd_reset(&b);
    for (unsigned f = 0; f < 4000u; f++) {
        /* Two seconds of very heavy upload, then sixty seconds of silence in
         * which it is still heard. */
        rd_observe_traffic(&b, laptop, 1400, true, (uint64_t)(f * 500ull));
    }
    for (unsigned sec = 3; sec < 70u; sec++) {
        rd_observe_traffic(&b, laptop, 60, true, (uint64_t)sec * 1000000ull);
    }
    rd_device_t l;
    CHECK(rd_at(&b, 0, &l), "the laptop is on the roster");
    CHECK(l.up_bytes > 1000000ul, "it uploaded a great deal (%lu bytes)",
          (unsigned long)l.up_bytes);
    CHECK(!(l.exposure & RD_EXP_STREAMING),
          "but a burst is not a stream (duty %u%%)",
          (unsigned)rd_upload_duty(&l));

    /* DOWNLOAD is not upload. A tablet streaming a film pulls continuously and
     * is not watching anybody. */
    const uint8_t tablet[6] = { 0xDE, 0xAD, 0x00, 0x00, 0x00, 0x01 };
    rd_roster_t t;
    rd_reset(&t);
    for (unsigned sec = 0; sec < 60u; sec++) {
        for (unsigned f = 0; f < 30u; f++) {
            rd_observe_traffic(&t, tablet, 1400, false,
                               (uint64_t)sec * 1000000ull + f * 30000ull);
        }
    }
    rd_device_t td;
    CHECK(rd_at(&t, 0, &td), "the tablet is on the roster");
    CHECK(!(td.exposure & RD_EXP_STREAMING),
          "continuous DOWNLOAD is not the camera shape");
    CHECK_EQ(td.up_bytes, 0);

    /* A CHATTY SENSOR sends something every second forever - perfect
     * continuity, negligible data. Counting seconds alone would call it a
     * camera; the volume floor is what stops that. */
    const uint8_t sensor[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55 };
    rd_roster_t sn;
    rd_reset(&sn);
    for (unsigned sec = 0; sec < 300u; sec++) {
        rd_observe_traffic(&sn, sensor, 240, true, (uint64_t)sec * 1000000ull);
    }
    rd_device_t sd;
    CHECK(rd_at(&sn, 0, &sd), "the sensor is on the roster");
    CHECK(rd_upload_duty(&sd) == 100, "it is perfectly continuous");
    CHECK(!(sd.exposure & RD_EXP_STREAMING),
          "but a trickle is not video (%lu bytes)", (unsigned long)sd.up_bytes);

    /* Acknowledgements and keep-alives are upload too. A device that says
     * nothing all day must not accumulate a duty cycle out of them. */
    const uint8_t quiet[6] = { 0x02, 0x02, 0x02, 0x02, 0x02, 0x02 };
    rd_roster_t q;
    rd_reset(&q);
    for (unsigned sec = 0; sec < 300u; sec++) {
        rd_observe_traffic(&q, quiet, 64, true, (uint64_t)sec * 1000000ull);
    }
    rd_device_t qd;
    CHECK(rd_at(&q, 0, &qd), "the quiet device is on the roster");
    CHECK_EQ(qd.up_seconds, 0);
    CHECK(!(qd.exposure & RD_EXP_STREAMING), "tiny frames never count");

    /* Degenerate input. */
    rd_observe_traffic(NULL, cam, 1400, true, 0);
    rd_observe_traffic(&r, NULL, 1400, true, 0);
    CHECK_EQ(rd_upload_duty(NULL), 0);
}

static void test_roster_random_mac_has_no_vendor(void)
{
    banner("roster: a randomised address has no manufacturer to look up");

    /* THE COINCIDENCE THAT BECAME A CLAIM.
     *
     * The first three octets of a burned-in MAC are the OUI and identify who
     * made the device. The first three octets of a RANDOM one are three
     * random bytes that happen to have the locally-administered bit set.
     * The lookup was unconditional, so a random address whose prefix
     * coincided with a table entry was reported confidently as that
     * manufacturer - and given a device class derived from it, so a phone
     * protecting itself could be listed as a printer. */
    rd_roster_t r;
    rd_reset(&r);

    /* A real Apple prefix, and the same three bytes with the
     * locally-administered bit set - which is what a randomising phone
     * actually emits. */
    const uint8_t real[6]    = { 0x3C, 0x06, 0x30, 0x11, 0x22, 0x33 };
    const uint8_t random_[6] = { 0x3E, 0x06, 0x30, 0x11, 0x22, 0x33 };

    rd_observe_wifi(&r, real,    false, NULL, NULL, 6, -50, NULL, 1000000ull);
    rd_observe_wifi(&r, random_, false, NULL, NULL, 6, -50, NULL, 1000000ull);

    const rd_device_t *a = NULL, *b = NULL;
    for (unsigned i = 0; i < r.n; i++) {
        if (memcmp(r.dev[i].mac, real, 6) == 0)    a = &r.dev[i];
        if (memcmp(r.dev[i].mac, random_, 6) == 0) b = &r.dev[i];
    }
    CHECK(a && b, "both addresses were admitted");
    if (!a || !b) return;

    CHECK(!a->randomised_mac, "the burned-in address is not called random");
    CHECK(a->vendor != NULL, "and it still gets its manufacturer");

    CHECK(b->randomised_mac, "the locally-administered bit is noticed");
    CHECK(b->vendor == NULL, "and no manufacturer is invented for it");
    CHECK(b->klass == RD_UNKNOWN, "nor a device class derived from one");
}

/* The same mistake, one radio over.
 *
 * The test above proves the 802.11 path. It cannot prove the Bluetooth one,
 * because Bluetooth does not mark a privacy address with the bit that test
 * sets. These addresses are built to the Bluetooth spec instead: the top two
 * bits of the most significant octet are the address type (11 random static,
 * 01 resolvable private), and the 46 bits below them are random - including
 * the one the 802.11 test reads. */
static void test_roster_ble_random_address_has_no_vendor(void)
{
    banner("roster: a BLE privacy address has no manufacturer either");

    rd_roster_t r;
    rd_reset(&r);

    /* A RANDOM STATIC address (top bits 11) whose first three octets also
     * happen to be Hikvision's OUI, with the 802.11 random bit clear. Every
     * byte here is legal for a phone to emit. Read with the 802.11 rule this
     * looks burned-in, so a phone hiding itself was published as a
     * surveillance camera. */
    const uint8_t rand_static[6] = { 0xE0, 0x50, 0x8B, 0x44, 0x55, 0x66 };
    /* A RESOLVABLE PRIVATE address (top bits 01) colliding with Amazon. */
    const uint8_t rand_rpa[6]    = { 0x44, 0x65, 0x0D, 0x77, 0x88, 0x99 };
    /* And a genuine PUBLIC address: a real OUI, which must keep its vendor. */
    const uint8_t public_[6]     = { 0x3C, 0x06, 0x30, 0xAA, 0xBB, 0xCC };

    rd_observe_ble(&r, rand_static, true,  NULL, 0, NULL, 0, -50, T0);
    rd_observe_ble(&r, rand_rpa,    true,  NULL, 0, NULL, 0, -55, T0);
    rd_observe_ble(&r, public_,     false, NULL, 0, NULL, 0, -60, T0);

    const rd_device_t *st = NULL, *rpa = NULL, *pub = NULL;
    for (unsigned i = 0; i < r.n; i++) {
        if (memcmp(r.dev[i].mac, rand_static, 6) == 0) st  = &r.dev[i];
        if (memcmp(r.dev[i].mac, rand_rpa, 6)    == 0) rpa = &r.dev[i];
        if (memcmp(r.dev[i].mac, public_, 6)     == 0) pub = &r.dev[i];
    }
    CHECK(st && rpa && pub, "all three addresses were admitted");
    if (!st || !rpa || !pub) return;

    CHECK(st->randomised_mac, "a random static address is known to be random");
    CHECK(st->vendor == NULL, "and no vendor is read out of its random bytes");
    CHECK(st->klass != RD_CAMERA, "nor is a phone published as a camera");
    /* Random in how it was chosen, and it never changes: the top two bits
     * 11 are the static kind, which a device keeps. It is as trackable as
     * a burned-in address and is said to be. */
    CHECK((st->exposure & RD_EXP_FIXED_MAC) != 0,
          "but it does not rotate, so it is called trackable");

    CHECK(rpa->randomised_mac, "a resolvable private address likewise");
    CHECK(rpa->vendor == NULL, "with no vendor invented for it");

    /* THE OTHER DIRECTION MATTERS AS MUCH. Declining to guess must not turn
     * into refusing to report what is actually known. */
    CHECK(!pub->randomised_mac, "a public address is not called random");
    CHECK(pub->vendor != NULL && strcmp(pub->vendor, "Apple") == 0,
          "and keeps its real manufacturer, got '%s'",
          pub->vendor ? pub->vendor : "(none)");
    CHECK((pub->exposure & RD_EXP_FIXED_MAC) != 0,
          "and IS reported as trackable, because it is");

    /* A device already identified over Wi-Fi keeps what that sighting
     * established: its vendor came from a real OUI, not from this address. */
    rd_roster_t w;
    rd_reset(&w);
    const uint8_t dual[6] = { 0x3C, 0x06, 0x30, 0x01, 0x02, 0x03 };
    const rd_secpost_t sw = sec_wpa2();
    rd_observe_wifi(&w, dual, false, NULL, &sw, 6, -50, NULL, T0);
    rd_observe_ble(&w, dual, true, NULL, 0, NULL, 0, -50, T0 + 1000ull);
    rd_device_t dd;
    CHECK(rd_at(&w, 0, &dd), "the dual-radio device is on the roster");
    CHECK(dd.vendor != NULL, "a vendor proven over Wi-Fi is not discarded");
}

/* HEARING A DEVICE IS HEARING IT, WHICHEVER PATH HEARD IT.
 *
 * rd_expire() drops what has not been heard in RD_STALE_US. Every ingest
 * path stamps last_us for that to mean anything, and rd_observe_traffic did
 * not - admit() only stamps first_us. So a device known only from its traffic
 * was dropped on the next sweep, and one heard earlier aged out while it was
 * still transmitting. The device that transmits most was the one most likely
 * to vanish, which inverts the purpose of watching traffic at all: the
 * upload-duty measure exists to find a camera that streams continuously. */
static void test_roster_traffic_counts_as_hearing(void)
{
    banner("roster: a device heard only by its traffic is not expired");

    rd_roster_t r;
    rd_reset(&r);

    const uint64_t t = 10000000ull;
    static const uint8_t cam[6] = { 0x2C, 0xAA, 0x8E, 0x07, 0x08, 0x09 };
    rd_observe_traffic(&r, cam, 1400, true, t);
    CHECK_EQ(rd_count(&r), 1);

    /* One second later nothing has gone stale. */
    rd_expire(&r, t + 1000000ull);
    CHECK_EQ(rd_count(&r), 1);

    /* AND ITS OWN TRAFFIC KEEPS IT ALIVE. A camera streaming continuously
     * must not age out halfway through being watched. */
    uint64_t now = t;
    for (unsigned i = 0; i < 20u; i++) {
        now += RD_STALE_US / 2u;
        rd_observe_traffic(&r, cam, 1400, true, now);
        rd_expire(&r, now);
        CHECK(rd_count(&r) == 1,
              "the camera was expired while still transmitting (step %u)", i);
    }

    /* And it still expires once it genuinely goes quiet. The fix must not
     * turn the roster into a list that only grows. */
    rd_expire(&r, now + RD_STALE_US + 1000000ull);
    CHECK_EQ(rd_count(&r), 0);
}

/* EVERY EXPOSURE BIT HAS BOTH FORMS, AND BOTH FIT.
 *
 * The row shows rd_exposure_tag() and the expansion shows
 * rd_exposure_headline(). RD_EXP_STREAMING had a branch in the tag and none
 * in the headline, so a device the row called "UPLOADING" fell through to
 * NULL and its expansion printed "nothing exposed on air" with a green "ok"
 * beside it. One device, one screen, two opposite claims - and the missing
 * one is the finding somebody sweeps a hotel room for.
 *
 * The widths matter just as much. The expansion writes the headline with
 * "%.25s" into pharos_lens_row.left[26] - a hard cut, no ellipsis - and four
 * of the nine were longer than that. "WPS on - PIN can be forced" reached the
 * glass as "WPS on - PIN can be."
 *
 * Checking the bits somebody happened to think of is the cheap half. Walking
 * all of them is what catches the next one added. */
static void test_roster_every_exposure_has_both_forms(void)
{
    banner("roster: every exposure bit has a tag and a headline, both fitting");

    /* The expansion row's real capacity, taken from the type rather than
     * written as 25, so this follows the contract if the contract changes. */
    const size_t row_cap = sizeof(((struct pharos_lens_row *)0)->left) - 1u;

    static const struct { uint16_t bit; const char *name; } bits[] = {
        { RD_EXP_OPEN,        "OPEN" },
        { RD_EXP_WEP,         "WEP" },
        { RD_EXP_WPA1,        "WPA1" },
        { RD_EXP_WPS,         "WPS" },
        { RD_EXP_FIXED_MAC,   "FIXED_MAC" },
        { RD_EXP_PROBES_OPEN, "PROBES_OPEN" },
        { RD_EXP_NO_MFP,      "NO_MFP" },
        { RD_EXP_NAME_LEAK,   "NAME_LEAK" },
        { RD_EXP_WPS_PIN,     "WPS_PIN" },
        { RD_EXP_STREAMING,   "STREAMING" },
    };

    for (unsigned i = 0; i < sizeof(bits) / sizeof(bits[0]); i++) {
        rd_device_t d;
        memset(&d, 0, sizeof(d));
        d.in_use = true;
        d.exposure = bits[i].bit;

        const char *tag = rd_exposure_tag(&d);
        const char *head = rd_exposure_headline(&d);

        CHECK(tag != NULL, "RD_EXP_%s has no tag", bits[i].name);
        CHECK(head != NULL, "RD_EXP_%s has no headline", bits[i].name);
        if (!tag || !head) { continue; }

        CHECK(strlen(tag) <= RD_TAG_MAX,
              "RD_EXP_%s tag \"%s\" is %u, the column holds %u",
              bits[i].name, tag, (unsigned)strlen(tag), (unsigned)RD_TAG_MAX);
        CHECK(strlen(head) <= row_cap,
              "RD_EXP_%s headline \"%s\" is %u, the row holds %u",
              bits[i].name, head, (unsigned)strlen(head), (unsigned)row_cap);
    }

    /* AND THE TWO ORDERINGS AGREE. With several bits set at once the row and
     * the expansion must still be talking about the same finding, which is
     * what the comment above rd_exposure_tag() claims and what a mismatched
     * branch order would quietly break. */
    for (unsigned i = 0; i < sizeof(bits) / sizeof(bits[0]); i++) {
        for (unsigned j = 0; j < sizeof(bits) / sizeof(bits[0]); j++) {
            if (i == j) { continue; }
            rd_device_t pair, lone_i, lone_j;
            memset(&pair, 0, sizeof(pair));
            memset(&lone_i, 0, sizeof(lone_i));
            memset(&lone_j, 0, sizeof(lone_j));
            pair.in_use = lone_i.in_use = lone_j.in_use = true;
            pair.exposure = (uint16_t)(bits[i].bit | bits[j].bit);
            lone_i.exposure = bits[i].bit;
            lone_j.exposure = bits[j].bit;

            const char *pt = rd_exposure_tag(&pair);
            const char *ph = rd_exposure_headline(&pair);
            if (!pt || !ph) { continue; }

            /* Whichever bit the tag picked, the headline must have picked the
             * same one. */
            const bool tag_took_i = (strcmp(pt, rd_exposure_tag(&lone_i)) == 0);
            const char *want = tag_took_i ? rd_exposure_headline(&lone_i)
                                          : rd_exposure_headline(&lone_j);
            CHECK(want != NULL && strcmp(ph, want) == 0,
                  "RD_EXP_%s|RD_EXP_%s: the row says \"%s\" and the expansion "
                  "says \"%s\"", bits[i].name, bits[j].name, pt, ph);
        }
    }
}

/* UPLOADING CONTINUOUSLY MEANS CONTINUOUSLY.
 *
 * The three streaming thresholds are cumulative, and the duty is upload
 * seconds over seconds HEARD - so a device only ever heard in the second it
 * transmits reads a hundred per cent duty however rarely it transmits. One
 * large frame every ninety seconds reached eight upload seconds over twelve
 * minutes at 100% duty and was published as uploading continuously.
 *
 * That is the row that points somebody at a camera in a room they are
 * sleeping in. It has to mean what it says. */
static void test_roster_streaming_needs_a_continuous_run(void)
{
    banner("roster: a trickle every ninety seconds is not a stream");

    static const uint8_t dev[6] = { 0x2C, 0xAA, 0x8E, 0x11, 0x22, 0x33 };

    /* A doorbell or a sensor: one full-sized frame every ninety seconds.
     *
     * 150 of them - just under four hours - which is what it takes to clear
     * ALL THREE thresholds: 150 upload seconds against the eight required,
     * 210 kB against the 200 kB required, and a duty of 100% because the
     * device is never heard doing anything else. Forty uploads would not have
     * done it; the first version of this test used forty and passed against
     * the broken engine, proving nothing. */
    {
        rd_roster_t r;
        rd_reset(&r);
        uint64_t t = 1000000000ull;
        for (unsigned i = 0; i < 150u; i++) {
            rd_observe_traffic(&r, dev, 1400, true, t);
            t += 90000000ull; /* ninety seconds */
        }
        rd_device_t d;
        CHECK(rd_at(&r, 0, &d), "the device is on the roster");
        CHECK((d.exposure & RD_EXP_STREAMING) == 0,
              "one frame every ninety seconds was called continuous upload "
              "(up_seconds=%u duty=%u)", d.up_seconds, rd_upload_duty(&d));
    }

    /* AND A CAMERA IS STILL A CAMERA. The fix must not make the finding
     * unreachable: continuous upload, second after second, is exactly what
     * this exposure exists to name. */
    {
        rd_roster_t r;
        rd_reset(&r);
        uint64_t t = 1000000000ull;
        for (unsigned i = 0; i < 30u; i++) {
            /* Several frames a second, every second, like video. */
            for (unsigned k = 0; k < 20u; k++) {
                rd_observe_traffic(&r, dev, 1400, true, t + k * 40000ull);
            }
            t += 1000000ull;
        }
        rd_device_t d;
        CHECK(rd_at(&r, 0, &d), "the camera is on the roster");
        CHECK(d.exposure & RD_EXP_STREAMING,
              "continuous upload is still reported (up_seconds=%u duty=%u "
              "bytes=%lu)", d.up_seconds, rd_upload_duty(&d),
              (unsigned long)d.up_bytes);
    }

    /* AND A STREAM THAT STOPS STOPS BEING REPORTED. A run that has ended is
     * history, not the present - the same rule Rival was fixed for. */
    {
        rd_roster_t r;
        rd_reset(&r);
        uint64_t t = 1000000000ull;
        for (unsigned i = 0; i < 30u; i++) {
            for (unsigned k = 0; k < 20u; k++) {
                rd_observe_traffic(&r, dev, 1400, true, t + k * 40000ull);
            }
            t += 1000000ull;
        }
        rd_device_t d;
        CHECK(rd_at(&r, 0, &d), "on the roster");
        CHECK(d.exposure & RD_EXP_STREAMING, "streaming while it streams");

        /* Quiet for a minute, then one lone frame. */
        t += 60000000ull;
        rd_observe_traffic(&r, dev, 1400, true, t);
        CHECK(rd_at(&r, 0, &d), "still on the roster");
        CHECK((d.exposure & RD_EXP_STREAMING) == 0,
              "a stream that stopped a minute ago is still being reported");
    }
}

/* THE TABLE IS KEPT ALL DAY NOW.
 *
 * Roster used to wipe its table at the start of every turn, so nothing in it
 * was ever older than five seconds and nothing it latched could go wrong for
 * long. It now overhears under every other watch and is never reset. These
 * are the things that only matter to a table that lives. */
static void test_roster_a_fixed_weakness_stops_being_reported(void)
{
    banner("roster: a weakness is dropped once the access point stops stating it");
    rd_roster_t r;
    rd_reset(&r);
    const rd_secpost_t o = sec_open();
    const rd_secpost_t w = sec_wpa2();
    rd_device_t d;

    /* An open network, heard for a minute. */
    uint64_t t = T0;
    for (unsigned i = 0; i < 600u; i++, t += 100000ull) {
        rd_observe_wifi(&r, AP_TPLINK, true, "Sunset12", &o, 6, -42, NULL, t);
    }
    CHECK(rd_exposure_any(&r) & RD_EXP_OPEN, "open is reported");

    /* Its owner adds a password. One beacon is not a retraction... */
    rd_observe_wifi(&r, AP_TPLINK, true, "Sunset12", &w, 6, -42, NULL, t);
    CHECK(rd_exposure_any(&r) & RD_EXP_OPEN, "one contrary beacon does not retract it");
    /* ...nor is anything short of the stale window... */
    for (unsigned i = 0; i < 1190u; i++, t += 100000ull) {
        rd_observe_wifi(&r, AP_TPLINK, true, "Sunset12", &w, 6, -42, NULL, t);
    }
    CHECK(rd_exposure_any(&r) & RD_EXP_OPEN, "still reported inside two minutes");
    /* ...but two minutes of beacons that no longer say it is. */
    for (unsigned i = 0; i < 30u; i++, t += 100000ull) {
        rd_observe_wifi(&r, AP_TPLINK, true, "Sunset12", &w, 6, -42, NULL, t);
    }
    CHECK(!(rd_exposure_any(&r) & RD_EXP_OPEN), "the fixed network is no longer called open");
    CHECK(rd_at(&r, 0, &d) && rd_count(&r) == 1u, "and it is still on the roster");
    CHECK(!(d.exposure & (RD_EXP_OPEN | RD_EXP_WEP)), "with nothing actionable against it");

    /* A weakness that IS still there is never dropped, however long the
     * table lives and however rarely the channel is visited: an hour of one
     * beacon every 65 seconds. */
    rd_reset(&r);
    t = T0;
    bool kept = true;
    for (unsigned i = 0; i < 56u; i++, t += 65000000ull) {
        rd_observe_wifi(&r, AP_TPLINK, true, "Sunset12", &o, 6, -42, NULL, t);
        rd_expire(&r, t + 64000000ull);
        kept = kept && (rd_exposure_any(&r) & RD_EXP_OPEN);
    }
    CHECK(kept, "a network that stays open stays reported for the whole hour");

    /* A probe response and a beacon that disagree do not make it flicker:
     * WPS stated by one frame in twenty is still stated. */
    rd_reset(&r);
    rd_secpost_t wps = sec_wpa2();
    wps.rsn_flags |= PHAROS_RSN_F_WPS;
    t = T0;
    bool steady = true;
    for (unsigned i = 0; i < 6000u; i++, t += 100000ull) {
        rd_observe_wifi(&r, AP_TPLINK, true, "Sunset12", (i % 20u) ? &w : &wps, 6,
                        -42, NULL, t);
        steady = steady && (rd_exposure_any(&r) & RD_EXP_WPS);
    }
    CHECK(steady, "WPS stated now and then does not flicker");

    /* The PIN finding goes when WPS does - "turn WPS off" is the advice. */
    rd_observe_wps(&r, AP_TPLINK, "TP-Link", "Archer C7", true, t);
    CHECK(rd_exposure_any(&r) & RD_EXP_WPS_PIN, "the PIN finding is reported");
    for (unsigned i = 0; i < 1300u; i++, t += 100000ull) {
        rd_observe_wifi(&r, AP_TPLINK, true, "Sunset12", &w, 6, -42, NULL, t);
    }
    CHECK(!(rd_exposure_any(&r) & (RD_EXP_WPS | RD_EXP_WPS_PIN)),
          "WPS switched off: both findings are gone");
    CHECK(rd_at(&r, 0, &d) && d.model[0], "and the model it told us is kept");
}

static void test_roster_any_exposure_is_one_honest_pass(void)
{
    banner("roster: 'is anything actionable' agrees with the list, and forgets the gone");
    rd_roster_t r;
    rd_reset(&r);
    const rd_secpost_t o = sec_open();
    const rd_secpost_t w = sec_wpa2();
    CHECK_EQ(rd_exposure_any(NULL), 0);
    CHECK_EQ(rd_exposure_any(&r), 0);

    rd_observe_wifi(&r, AP_TPLINK, true, "Home", &w, 6, -42, NULL, T0);
    CHECK(!(rd_exposure_any(&r) & (RD_EXP_OPEN | RD_EXP_WEP | RD_EXP_WPS_PIN)),
          "a WPA2 network alone is not actionable");
    rd_observe_wifi(&r, CAM_WYZE, true, "Cafe", &o, 11, -70, NULL, T0);
    CHECK(rd_exposure_any(&r) & RD_EXP_OPEN, "an open one is");

    /* It agrees with what the list would say, device by device. */
    uint16_t walked = 0;
    rd_device_t d;
    for (unsigned i = 0; rd_at(&r, i, &d); i++) {
        walked |= d.exposure;
    }
    CHECK_EQ(rd_exposure_any(&r), walked);

    /* The open network leaves; the other stays. Its flag must leave with
     * it - a table that is never wiped still holds the expired row. */
    const uint64_t later = T0 + RD_STALE_US + 5000000ull;
    rd_observe_wifi(&r, AP_TPLINK, true, "Home", &w, 6, -42, NULL, later);
    rd_expire(&r, later);
    CHECK_EQ(rd_count(&r), 1);
    CHECK(!(rd_exposure_any(&r) & RD_EXP_OPEN), "a network that left is not still actionable");
}

static void test_roster_runs_for_hours_without_a_reset(void)
{
    banner("roster: six hours of people walking past, never reset");
    rd_roster_t r;
    rd_reset(&r);
    const rd_secpost_t w = sec_wpa2();
    uint32_t lcg = 2463534242u;
    unsigned worst = 0, home_missing = 0, checks = 0;
    /* Home is heard every 65 s (its channel's visit). A stranger's phone
     * comes into range every 4 s, advertises for 20 s, and is never heard
     * again. Six hours. */
    for (uint64_t s = 0; s < 6u * 3600u; s++) {
        const uint64_t t = T0 + s * 1000000ull;
        if ((s % 65u) == 0) {
            rd_observe_wifi(&r, AP_TPLINK, true, "Home", &w, 6, -42, NULL, t);
        }
        for (unsigned k = 0; k < 5u; k++) {
            const uint32_t id = (uint32_t)((s / 4u) - k); /* the five in range */
            if ((s / 4u) < k) {
                continue;
            }
            lcg = lcg * 1103515245u + 12345u;
            const uint8_t a[6] = { 0x42, 0x10, (uint8_t)(id >> 16), (uint8_t)(id >> 8),
                                   (uint8_t)id, 0x01 };
            rd_observe_ble(&r, a, true, NULL, 0, NULL, 0,
                           (int8_t)(-60 - (int)((lcg >> 16) % 20u)), t);
        }
        if ((s % 5u) == 0) {
            rd_expire(&r, t);
            const unsigned n = rd_count(&r);
            if (n > worst) {
                worst = n;
            }
            rd_device_t d;
            bool home = false;
            for (unsigned i = 0; rd_at(&r, i, &d); i++) {
                home = home || memcmp(d.mac, AP_TPLINK, 6) == 0;
            }
            checks++;
            home_missing += home ? 0u : 1u;
        }
    }
    /* Five in range, each lingering two minutes after it was last heard:
     * thirty-five at the outside, plus home. A count that crept up over the
     * hours would be the table failing to let go. */
    CHECK(worst <= 40u, "the count is the room, not the day");
    CHECK(worst >= 30u, "and the strangers were counted while they were here");
    CHECK(checks > 4000u, "it was looked at throughout");
    CHECK_EQ(home_missing, 0);
    CHECK(r.n <= PR_ROSTER_MAX, "the table is intact");
}

static bool roster_find(const rd_roster_t *r, const uint8_t mac[6], rd_device_t *out)
{
    for (unsigned i = 0; i < PR_ROSTER_MAX; i++) {
        rd_device_t d;
        if (rd_at(r, i, &d) && memcmp(d.mac, mac, 6) == 0) {
            if (out) {
                *out = d;
            }
            return true;
        }
    }
    return false;
}

/* Seventy private addresses, each heard once, a tenth of a second apart. */
static uint64_t roster_crowd(rd_roster_t *r, uint8_t tag, uint64_t t)
{
    for (unsigned i = 0; i < 70; i++) {
        const uint8_t m[6] = { 0x4E, 0x77, tag, (uint8_t)i, 0x01, 0x02 };
        t += 100000ull;
        rd_observe_wifi(r, m, false, NULL, NULL, 6, -70, NULL, t);
    }
    return t;
}

/* CHURN FLUSHED THE ROSTER, reproduced 2026-12-22. A full table gave the
 * newcomer the row of whoever had been silent longest, whatever it was: a
 * camera that speaks every twenty seconds, or a router on a channel the
 * receiver had hopped away from, lost its row to a crowd of phones walking
 * past - and came back as a stranger, first seen "now", its model string
 * and everything counted about it gone. */
static void test_roster_fix_churn_does_not_flush_what_matters(void)
{
    banner("roster: a crowd walking past does not flush what is here");
    rd_roster_t r;
    rd_reset(&r);
    const rd_secpost_t w = sec_wpa2();
    const uint64_t S = 1000000ull;

    rd_observe_wifi(&r, AP_TPLINK, true, "Sunset12", &w, 1, -42, NULL, T0);
    rd_observe_wps(&r, AP_TPLINK, "TP-Link", "Archer C7 v2", false, T0);
    for (unsigned k = 0; k < 10; k++) {
        rd_observe_wifi(&r, CAM_WYZE, false, NULL, NULL, 6, -60, NULL, T0 + k * 1000ull);
    }
    uint64_t t = roster_crowd(&r, 1, T0 + S);
    rd_observe_wifi(&r, CAM_WYZE, false, NULL, NULL, 6, -60, NULL, t + S);
    rd_observe_wifi(&r, AP_TPLINK, true, "Sunset12", &w, 1, -42, NULL, t + S);

    rd_device_t d;
    CHECK(roster_find(&r, CAM_WYZE, &d) && d.sightings == 11 && d.first_us == T0,
          "the camera came back as a stranger: %u sightings, first seen %us after it was",
          (unsigned)d.sightings, (unsigned)((d.first_us - T0) / S));
    CHECK(roster_find(&r, AP_TPLINK, &d) && strcmp(d.model, "Archer C7 v2") == 0,
          "the router lost the model it had stated: \"%s\"", d.model);

    /* THE TWINS. The table did not freeze: the last of the crowd is on it,
     * and it is full. */
    {
        const uint8_t m[6] = { 0x4E, 0x77, 1, 69, 0x01, 0x02 };
        CHECK(roster_find(&r, m, NULL) && rd_count(&r) == PR_ROSTER_MAX,
              "the newest passer-by is not on the roster (%u held)", rd_count(&r));
    }
    /* Something that has GONE is given up before anybody still here,
     * whatever it was: three minutes on, the camera's row goes first. */
    rd_reset(&r);
    rd_observe_wifi(&r, CAM_WYZE, false, NULL, NULL, 6, -60, NULL, T0);
    for (unsigned i = 0; i < PR_ROSTER_MAX - 1u; i++) {
        const uint8_t m[6] = { 0x4E, 0x78, 2, (uint8_t)i, 0x01, 0x02 };
        rd_observe_wifi(&r, m, false, NULL, NULL, 6, -70, NULL, T0 + 170 * S + i * 1000ull);
    }
    {
        const uint8_t m[6] = { 0x4E, 0x79, 3, 3, 0x01, 0x02 };
        rd_observe_wifi(&r, m, false, NULL, NULL, 6, -70, NULL, T0 + 180 * S);
        CHECK(!roster_find(&r, CAM_WYZE, NULL) && roster_find(&r, m, NULL),
              "a camera three minutes gone was kept over a phone that is here");
    }
    /* A table of things all worth keeping still turns over, stalest first. */
    rd_reset(&r);
    for (unsigned i = 0; i < PR_ROSTER_MAX; i++) {
        const uint8_t m[6] = { 0x2C, 0xAA, 0x8E, 0x09, 0x09, (uint8_t)i };
        rd_observe_wifi(&r, m, false, NULL, NULL, 6, -60, NULL, T0 + i * 1000ull);
    }
    {
        const uint8_t m0[6] = { 0x2C, 0xAA, 0x8E, 0x09, 0x09, 0 };
        const uint8_t m1[6] = { 0x2C, 0xAA, 0x8E, 0x09, 0x09, 1 };
        rd_observe_wifi(&r, PHONE_RAND, false, NULL, NULL, 6, -70, NULL, T0 + S);
        CHECK(roster_find(&r, PHONE_RAND, NULL) && !roster_find(&r, m0, NULL) &&
                  roster_find(&r, m1, NULL),
              "a full table of cameras did not give its stalest row to a newcomer");
    }
    /* So is one whose model was read off a probe response before any
     * beacon said it was an access point. */
    rd_reset(&r);
    {
        const uint8_t soft[6] = { 0x16, 0xCC, 0x20, 0x11, 0x22, 0x44 };
        rd_observe_wps(&r, soft, "TP-Link", "Archer C7 v2", false, T0);
        (void)roster_crowd(&r, 5, T0 + S);
        CHECK(roster_find(&r, soft, &d) && strcmp(d.model, "Archer C7 v2") == 0,
              "a device that had stated its model was flushed by the crowd");
    }
    /* A private address that SAID something about itself is not a
     * passer-by: a named Bluetooth device keeps its row through the crowd. */
    rd_reset(&r);
    {
        const uint8_t band[6] = { 0x5A, 0x01, 0x02, 0x03, 0x04, 0x05 };
        rd_observe_ble(&r, band, true, "Jo's Band", 0, NULL, 0, -60, T0);
        (void)roster_crowd(&r, 4, T0 + S);
        CHECK(roster_find(&r, band, &d) && strcmp(d.name, "Jo's Band") == 0,
              "a named device on a private address was flushed by the crowd");
    }
}

void test_roster(void)
{
    test_roster_fix_churn_does_not_flush_what_matters();
    test_roster_a_fixed_weakness_stops_being_reported();
    test_roster_any_exposure_is_one_honest_pass();
    test_roster_runs_for_hours_without_a_reset();
    test_roster_streaming_needs_a_continuous_run();
    test_roster_every_exposure_has_both_forms();
    test_roster_traffic_counts_as_hearing();
    test_roster_random_mac_has_no_vendor();
    test_roster_ble_random_address_has_no_vendor();
    test_roster_streaming_shape();
    test_roster_export_carries_the_model();
    test_roster_tags_fit_the_row();
    test_roster_identifies_by_oui();
    test_roster_behaviour_refines_class();
    test_roster_reads_real_weakness();
    test_roster_no_mfp_only_when_meaningful();
    test_roster_randomised_mac();
    test_roster_cwes_are_per_class();
    test_roster_expiry_and_capacity();
    test_roster_export_redacts();
    test_roster_degenerate();

    banner("roster: the advertisement is parsed, not thrown away");
    {
        /* THE LENS PASSED NULL AND 0 FOR BOTH OF THESE, so the name-leak
         * exposure was unreachable and class_from_appearance() was always
         * asked about zero - every BLE-only device fell through to
         * RD_WEARABLE, printers and speakers included. */
        char nm[PR_ROSTER_NAME + 1];
        uint16_t app = 0;

        /* Complete local name, AD type 0x09. */
        const uint8_t adv[] = {
            0x02, 0x01, 0x06,                               /* flags        */
            0x0D, 0x09, 'K','a','i',0x27,'s',' ','i','P','h','o','n','e'
        };
        CHECK(rd_ble_parse_adv(adv, sizeof adv, nm, sizeof nm, &app),
              "a complete local name should be found");
        CHECK(strcmp(nm, "Kai's iPhone") == 0, "got '%s'", nm);

        /* Appearance, AD type 0x19, little-endian. */
        const uint8_t printer[] = { 0x03, 0x19, 0x80, 0x00 };
        CHECK(rd_ble_parse_adv(printer, sizeof printer, nm, sizeof nm, &app),
              "an appearance should be found");
        CHECK(app == 0x0080, "appearance should be 0x0080, got 0x%04x", app);

        /* THE CATEGORY TABLE, HELD TO THE SIG'S. Each value is the generic
         * appearance of its category: the category number shifted up six. */
        CHECK(rd_class_from_appearance(0x0040) == RD_PHONE, "0x0040 phone");
        CHECK(rd_class_from_appearance(0x0080) == RD_COMPUTER, "0x0080 computer");
        CHECK(rd_class_from_appearance(0x00C0) == RD_WEARABLE, "0x00C0 watch");
        CHECK(rd_class_from_appearance(0x00C2) == RD_WEARABLE,
              "0x00C2 smartwatch - the sub-category does not change the class");
        CHECK(rd_class_from_appearance(0x01C0) == RD_WEARABLE, "0x01C0 glasses");
        CHECK(rd_class_from_appearance(0x0280) == RD_TV_MEDIA,
              "0x0280 is a media player, and was called a watch");
        CHECK(rd_class_from_appearance(0x0340) == RD_WEARABLE, "0x0340 heart rate");
        CHECK(rd_class_from_appearance(0x0941) == RD_WEARABLE, "0x0941 earbud");
        CHECK(rd_class_from_appearance(0x1000) == RD_UNKNOWN,
              "0x1000 is assigned to nothing, and was called a wearable");
        CHECK(rd_class_from_appearance(0x1040) == RD_UNKNOWN,
              "0x1040 is assigned to nothing, and was called earbuds");
        CHECK(rd_class_from_appearance(0x0000) == RD_UNKNOWN, "unknown is unknown");

        /* The Amazon block that was called a Ring camera, and a real one. */
        CHECK(strcmp(rd_vendor((const uint8_t[]){ 0x68, 0x37, 0xE9, 1, 2, 3 }),
                     "Amazon") == 0, "68:37:E9 is Amazon's");
        CHECK(strcmp(rd_vendor((const uint8_t[]){ 0x54, 0xE0, 0x19, 1, 2, 3 }),
                     "Ring") == 0, "54:E0:19 is Ring LLC's");

        /* The complete name wins over a shortened one, in either order. */
        const uint8_t both[] = {
            0x04, 0x08, 'A','B','C',
            0x07, 0x09, 'A','B','C','D','E','F'
        };
        CHECK(rd_ble_parse_adv(both, sizeof both, nm, sizeof nm, &app), "both");
        CHECK(strcmp(nm, "ABCDEF") == 0, "complete name should win, got '%s'", nm);

        /* SOMEBODY ELSE'S TEXT. A name goes to the glass and the console, so
         * control bytes must not survive the trip. */
        const uint8_t nasty[] = { 0x06, 0x09, 'a', 0x1B, '[', '2', 'J' };
        CHECK(rd_ble_parse_adv(nasty, sizeof nasty, nm, sizeof nm, &app), "nasty");
        CHECK(strchr(nm, 0x1B) == NULL, "an escape byte survived: '%s'", nm);

        /* Malformed input must stop, not over-read. */
        const uint8_t zero_len[] = { 0x00, 0x09, 'x' };
        (void)rd_ble_parse_adv(zero_len, sizeof zero_len, nm, sizeof nm, &app);
        const uint8_t overrun[] = { 0x40, 0x09, 'x' };
        (void)rd_ble_parse_adv(overrun, sizeof overrun, nm, sizeof nm, &app);
        CHECK(nm[0] == '\0', "a truncated element must yield no name");
        CHECK(!rd_ble_parse_adv(NULL, 0, nm, sizeof nm, &app), "NULL input");
        CHECK(!rd_ble_parse_adv(adv, 1, nm, sizeof nm, &app), "a 1-byte advert");
    }
}

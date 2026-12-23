/* Pharos host tests — single-frame 802.11 anomaly detection (ward11).
 *
 * Every positive test has a matching NEGATIVE twin: a benign situation that
 * would fool a naive detector. The negatives are the point.
 *
 *   CSA spoof     -> a legitimate AP doing a channel switch must NOT fire it
 *   malformed IE  -> a beacon with a short but valid chain must NOT fire it
 *   auth flood    -> three clients joining at once must NOT fire it
 *   SAE commit    -> five WPA3 clients authenticating must NOT fire it
 */
#include <stdint.h>
#include <string.h>

#include "pharos_ward11.h"
#include "pharos_dot11.h"
#include "test_support.h"

#define T0 100000000ull /* 100 s, comfortably past any epoch edge */

static const uint8_t BCAST[6]   = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static const uint8_t AP1[6]     = { 0x02, 0xAA, 0xBB, 0x00, 0x00, 0x01 };
static const uint8_t ROGUE[6]   = { 0x02, 0xDE, 0xAD, 0x00, 0x00, 0x66 };

static pharos_ev_dot11_t mk_beacon(const uint8_t bssid[6], uint8_t channel,
                                   uint8_t rsn, int8_t rssi)
{
    pharos_ev_dot11_t f;
    memset(&f, 0, sizeof(f));
    f.type = PHAROS_FT_MGMT;
    f.subtype = PHAROS_ST_BEACON;
    memcpy(f.a1, BCAST, 6);
    memcpy(f.a2, bssid, 6);
    memcpy(f.a3, bssid, 6);
    f.channel = channel;
    f.ap_channel = channel;
    f.rssi = rssi;
    f.rsn_flags = rsn;
    f.ie_count = 12;
    memcpy(f.ssid, "testnet", 7);
    f.ssid_len = 7;
    return f;
}

static pharos_ev_dot11_t mk_auth(const uint8_t src[6], const uint8_t dst[6],
                                 int8_t rssi)
{
    pharos_ev_dot11_t f;
    memset(&f, 0, sizeof(f));
    f.type = PHAROS_FT_MGMT;
    f.subtype = PHAROS_ST_AUTH;
    memcpy(f.a1, dst, 6);
    memcpy(f.a2, src, 6);
    memcpy(f.a3, dst, 6);
    f.channel = 6;
    f.rssi = rssi;
    return f;
}

static pharos_ev_dot11_t mk_sae_commit(const uint8_t src[6],
                                       const uint8_t dst[6], int8_t rssi)
{
    pharos_ev_dot11_t f = mk_auth(src, dst, rssi);
    f.sec_flags |= PHAROS_SEC_F_SAE_COMMIT;
    return f;
}

static pharos_ev_dot11_t mk_csa_beacon(const uint8_t bssid[6],
                                       uint8_t cur_chan, uint8_t new_chan,
                                       uint8_t rsn, int8_t rssi)
{
    pharos_ev_dot11_t f = mk_beacon(bssid, cur_chan, rsn, rssi);
    f.sec_flags |= PHAROS_SEC_F_CSA;
    f.csa_channel = new_chan;
    return f;
}

static pharos_ev_dot11_t mk_csa_action(const uint8_t src[6], uint8_t new_chan)
{
    pharos_ev_dot11_t f;
    memset(&f, 0, sizeof(f));
    f.type = PHAROS_FT_MGMT;
    f.subtype = PHAROS_ST_ACTION;
    memcpy(f.a1, BCAST, 6);
    memcpy(f.a2, src, 6);
    memcpy(f.a3, src, 6);
    f.channel = 6;
    f.rssi = -50;
    f.sec_flags |= PHAROS_SEC_F_CSA;
    f.csa_channel = new_chan;
    return f;
}

static pharos_ev_dot11_t mk_malformed_beacon(const uint8_t bssid[6],
                                             uint8_t channel)
{
    pharos_ev_dot11_t f = mk_beacon(bssid, channel, 0, -50);
    f.sec_flags |= PHAROS_SEC_F_IE_BAD;
    f.ie_count = 3;
    return f;
}

static void feed_beacons(pw11_engine_t *e, const uint8_t bssid[6],
                         uint8_t channel, uint8_t rsn, int n, uint64_t t0)
{
    for (int i = 0; i < n; i++) {
        pharos_ev_dot11_t b = mk_beacon(bssid, channel, rsn, -50);
        pw11_observe(e, &b, t0 + (uint64_t)i * 100000ull);
    }
}

/* ======================================================================== */
/*  Band names must never say "safe", "clear" or "secure".                  */
/* ======================================================================== */

static void test_ward11_band_names(void)
{
    banner("ward11: band names");
    for (int i = 0; i <= (int)PW11_BAND_ATTACK_LIKELY; i++) {
        const char *name = pw11_band_name((pw11_band_t)i);
        CHECK(name != NULL, "band %d has a name", i);
        CHECK_BAND_WORD(name);
    }
    for (int i = 0; i <= (int)PW11_BAND_ATTACK_LIKELY; i++) {
        const char *hint = pw11_band_hint((pw11_band_t)i);
        CHECK(hint != NULL, "band %d has a hint", i);
        CHECK_BAND_WORD(hint);
    }
}

/* ======================================================================== */
/*  CSA spoof detection.                                                    */
/* ======================================================================== */

static void test_ward11_csa_from_unknown_ap(void)
{
    banner("ward11: CSA from unknown AP fires");

    pw11_engine_t e;
    pw11_reset(&e);

    pharos_ev_dot11_t f = mk_csa_beacon(ROGUE, 6, 11, 0, -50);
    pw11_observe(&e, &f, T0);

    pw11_verdict_t v;
    pw11_evaluate(&e, T0, 1000, &v);
    CHECK(v.score >= 20, "CSA from unknown AP scores >= 20, got %u", v.score);
    CHECK(v.families & PW11_FAM_CSA, "CSA family flagged");
    CHECK(v.csa_count >= 1, "CSA count >= 1");
}

static void test_ward11_csa_bad_channel(void)
{
    banner("ward11: CSA to channel 0 fires");

    pw11_engine_t e;
    pw11_reset(&e);

    feed_beacons(&e, AP1, 6, PHAROS_RSN_F_PRESENT, 10, T0);

    pharos_ev_dot11_t f = mk_csa_beacon(AP1, 6, 0, PHAROS_RSN_F_PRESENT, -50);
    pw11_observe(&e, &f, T0 + 2000000ull);

    pw11_verdict_t v;
    pw11_evaluate(&e, T0 + 2000000ull, 1000, &v);
    CHECK(v.score >= 20, "CSA to ch 0 scores >= 20, got %u", v.score);
    CHECK(v.families & PW11_FAM_CSA, "CSA family flagged");
}

static void test_ward11_csa_action_frame(void)
{
    banner("ward11: CSA as Action frame from unknown source fires");

    pw11_engine_t e;
    pw11_reset(&e);

    pharos_ev_dot11_t f = mk_csa_action(ROGUE, 11);
    pw11_observe(&e, &f, T0);

    pw11_verdict_t v;
    pw11_evaluate(&e, T0, 1000, &v);
    CHECK(v.score >= 20, "CSA Action from unknown fires, got %u", v.score);
    CHECK(v.families & PW11_FAM_CSA, "CSA family flagged");
}

/* NEGATIVE: a legitimate AP that has been beaconing does a channel switch.
 * This is ordinary network management and must NOT fire. */
static void test_ward11_csa_legitimate(void)
{
    banner("ward11: legitimate CSA from established AP is quiet");

    pw11_engine_t e;
    pw11_reset(&e);

    feed_beacons(&e, AP1, 6, PHAROS_RSN_F_PRESENT, 20, T0);

    pharos_ev_dot11_t f = mk_csa_beacon(AP1, 6, 11,
                                        PHAROS_RSN_F_PRESENT, -50);
    pw11_observe(&e, &f, T0 + 3000000ull);

    pw11_verdict_t v;
    pw11_evaluate(&e, T0 + 3000000ull, 1000, &v);
    CHECK(v.score == 0, "legitimate CSA is quiet, got %u", v.score);
    CHECK(v.band == PW11_BAND_QUIET, "band is QUIET");
}

/* ======================================================================== */
/*  Malformed IE detection.                                                 */
/* ======================================================================== */

static void test_ward11_malformed_ie(void)
{
    banner("ward11: malformed IE fires");

    pw11_engine_t e;
    pw11_reset(&e);

    pharos_ev_dot11_t f = mk_malformed_beacon(ROGUE, 6);
    pw11_observe(&e, &f, T0);

    pw11_verdict_t v;
    pw11_evaluate(&e, T0, 1000, &v);
    CHECK(v.score >= 20, "malformed IE scores >= 20, got %u", v.score);
    CHECK(v.families & PW11_FAM_MALFORMED, "malformed family flagged");
    CHECK(v.malformed_count >= 1, "malformed count >= 1");
}

static void test_ward11_multiple_malformed(void)
{
    banner("ward11: multiple malformed IEs escalate");

    pw11_engine_t e;
    pw11_reset(&e);

    for (int i = 0; i < 5; i++) {
        pharos_ev_dot11_t f = mk_malformed_beacon(ROGUE, 6);
        pw11_observe(&e, &f, T0 + (uint64_t)i * 100000ull);
    }

    pw11_verdict_t v;
    pw11_evaluate(&e, T0 + 500000ull, 1000, &v);
    CHECK(v.c_malformed >= 40, "5 malformed frames escalate, got %u", v.c_malformed);
}

/* NEGATIVE: a beacon with a valid but short IE chain must not fire. */
static void test_ward11_short_valid_beacon(void)
{
    banner("ward11: short but valid beacon is quiet");

    pw11_engine_t e;
    pw11_reset(&e);

    pharos_ev_dot11_t f = mk_beacon(AP1, 6, 0, -50);
    f.ie_count = 4;
    pw11_observe(&e, &f, T0);

    pw11_verdict_t v;
    pw11_evaluate(&e, T0, 1000, &v);
    CHECK(v.malformed_count == 0, "valid short beacon has 0 malformed");
    CHECK(!(v.families & PW11_FAM_MALFORMED), "malformed family NOT flagged");
}

/* ======================================================================== */
/*  Auth flood detection.                                                   */
/* ======================================================================== */

static void test_ward11_auth_flood(void)
{
    banner("ward11: auth flood from many sources fires");

    pw11_engine_t e;
    pw11_reset(&e);

    feed_beacons(&e, AP1, 6, PHAROS_RSN_F_PRESENT, 5, T0);

    for (int i = 0; i < 20; i++) {
        uint8_t src[6] = { 0x02, 0xCC, 0x00, 0x00, 0x00, (uint8_t)i };
        pharos_ev_dot11_t f = mk_auth(src, AP1, -40);
        pw11_observe(&e, &f, T0 + 1000000ull + (uint64_t)i * 10000ull);
    }

    pw11_verdict_t v;
    pw11_evaluate(&e, T0 + 1200000ull, 1000, &v);
    CHECK(v.score >= 20, "auth flood scores >= 20, got %u", v.score);
    CHECK(v.families & PW11_FAM_AUTH, "auth family flagged");
    CHECK(v.auth_burst >= 16, "auth burst >= 16, got %u", v.auth_burst);
}

static void test_ward11_auth_flood_escalation(void)
{
    banner("ward11: auth flood escalates with more sources");

    pw11_engine_t e;
    pw11_reset(&e);

    for (int i = 0; i < 8; i++) {
        uint8_t src[6] = { 0x02, 0xCC, 0x00, 0x00, 0x00, (uint8_t)i };
        pharos_ev_dot11_t f = mk_auth(src, AP1, -40);
        pw11_observe(&e, &f, T0 + (uint64_t)i * 10000ull);
    }

    pw11_verdict_t v;
    pw11_evaluate(&e, T0 + 100000ull, 1000, &v);
    CHECK(v.c_auth >= 15, "8 sources score >= 15, got %u", v.c_auth);

    for (int i = 8; i < 20; i++) {
        uint8_t src[6] = { 0x02, 0xCC, 0x00, 0x00, 0x00, (uint8_t)i };
        pharos_ev_dot11_t f = mk_auth(src, AP1, -40);
        pw11_observe(&e, &f, T0 + (uint64_t)i * 10000ull);
    }

    pw11_evaluate(&e, T0 + 200000ull, 1000, &v);
    CHECK(v.c_auth >= 35, "20 sources escalate to >= 35, got %u", v.c_auth);
}

/* NEGATIVE: a handful of clients joining at once is ordinary. */
static void test_ward11_auth_normal(void)
{
    banner("ward11: three clients joining is quiet");

    pw11_engine_t e;
    pw11_reset(&e);

    feed_beacons(&e, AP1, 6, PHAROS_RSN_F_PRESENT, 5, T0);

    for (int i = 0; i < 3; i++) {
        uint8_t src[6] = { 0x02, 0xCC, 0x00, 0x00, 0x00, (uint8_t)i };
        pharos_ev_dot11_t f = mk_auth(src, AP1, -50);
        pw11_observe(&e, &f, T0 + 1000000ull + (uint64_t)i * 500000ull);
    }

    pw11_verdict_t v;
    pw11_evaluate(&e, T0 + 2500000ull, 1000, &v);
    CHECK(v.c_auth == 0, "3 clients is not a flood, got %u", v.c_auth);
    CHECK(v.band == PW11_BAND_QUIET, "band is QUIET");
}

/* ======================================================================== */
/*  SAE brute-force detection.                                              */
/* ======================================================================== */

static void test_ward11_sae_brute(void)
{
    banner("ward11: SAE commit flood fires");

    pw11_engine_t e;
    pw11_reset(&e);

    feed_beacons(&e, AP1, 6,
                 PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_SAE, 5, T0);

    for (int i = 0; i < 20; i++) {
        uint8_t src[6] = { 0x02, 0xDD, 0x00, 0x00, 0x00, (uint8_t)i };
        pharos_ev_dot11_t f = mk_sae_commit(src, AP1, -40);
        pw11_observe(&e, &f, T0 + 1000000ull + (uint64_t)i * 10000ull);
    }

    pw11_verdict_t v;
    pw11_evaluate(&e, T0 + 1200000ull, 1000, &v);
    CHECK(v.score >= 20, "SAE flood scores >= 20, got %u", v.score);
    CHECK(v.families & PW11_FAM_SAE, "SAE family flagged");
    CHECK(v.sae_commits >= 16, "sae_commits >= 16, got %u", v.sae_commits);
}

/* NEGATIVE: a few WPA3 clients authenticating is ordinary. */
static void test_ward11_sae_normal(void)
{
    banner("ward11: five SAE commits is quiet");

    pw11_engine_t e;
    pw11_reset(&e);

    feed_beacons(&e, AP1, 6,
                 PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_SAE, 5, T0);

    for (int i = 0; i < 5; i++) {
        uint8_t src[6] = { 0x02, 0xDD, 0x00, 0x00, 0x00, (uint8_t)i };
        pharos_ev_dot11_t f = mk_sae_commit(src, AP1, -50);
        pw11_observe(&e, &f, T0 + 1000000ull + (uint64_t)i * 500000ull);
    }

    pw11_verdict_t v;
    pw11_evaluate(&e, T0 + 3500000ull, 1000, &v);
    CHECK(v.c_sae == 0, "5 SAE commits is not a brute force, got %u", v.c_sae);
    CHECK(v.band == PW11_BAND_QUIET, "band is QUIET");
}

/* ======================================================================== */
/*  Corroboration: multiple families raise the ceiling.                     */
/* ======================================================================== */

static void test_ward11_corroboration(void)
{
    banner("ward11: two families reach higher than one alone");

    /* One family alone, capped at PW11_CAP_ONE_FAMILY. */
    pw11_engine_t e1;
    pw11_reset(&e1);
    for (int i = 0; i < 10; i++) {
        pharos_ev_dot11_t f = mk_malformed_beacon(ROGUE, 6);
        pw11_observe(&e1, &f, T0 + (uint64_t)i * 100000ull);
    }
    pw11_verdict_t v1;
    pw11_evaluate(&e1, T0 + 1000000ull, 1000, &v1);

    /* Two families. */
    pw11_engine_t e2;
    pw11_reset(&e2);
    for (int i = 0; i < 10; i++) {
        pharos_ev_dot11_t f = mk_malformed_beacon(ROGUE, 6);
        pw11_observe(&e2, &f, T0 + (uint64_t)i * 100000ull);
    }
    pharos_ev_dot11_t csa = mk_csa_beacon(ROGUE, 6, 0, 0, -50);
    pw11_observe(&e2, &csa, T0 + 1100000ull);

    pw11_verdict_t v2;
    pw11_evaluate(&e2, T0 + 1100000ull, 1000, &v2);

    CHECK(v1.score <= PW11_CAP_ONE_FAMILY,
          "one family capped at %u, got %u", PW11_CAP_ONE_FAMILY, v1.score);
    CHECK(v2.score > v1.score,
          "two families score higher: %u > %u", v2.score, v1.score);
}

/* ======================================================================== */
/*  Ceiling model.                                                          */
/* ======================================================================== */

static void test_ward11_ceiling(void)
{
    banner("ward11: ceiling model");

    CHECK_EQ(pw11_ceiling(1000), PW11_CEILING_MAX);
    CHECK_EQ(pw11_ceiling(900), PW11_CEILING_MAX);
    CHECK_EQ(pw11_ceiling(700), PW11_CEILING_HARD_EVIDENCE);
    CHECK_EQ(pw11_ceiling(500), 60);
    CHECK_EQ(pw11_ceiling(100), 60);
    CHECK_EQ(pw11_ceiling(0), 60);

    CHECK(PW11_CEILING_MAX < 100,
          "ceiling never reaches 100 — honesty model");
}

/* ======================================================================== */
/*  Reset clears all state.                                                 */
/* ======================================================================== */

static void test_ward11_reset(void)
{
    banner("ward11: reset clears state");

    pw11_engine_t e;
    pw11_reset(&e);

    for (int i = 0; i < 5; i++) {
        pharos_ev_dot11_t f = mk_malformed_beacon(ROGUE, 6);
        pw11_observe(&e, &f, T0 + (uint64_t)i * 100000ull);
    }
    pw11_verdict_t v;
    pw11_evaluate(&e, T0 + 500000ull, 1000, &v);
    CHECK(v.score > 0, "pre-reset has findings");

    pw11_reset(&e);
    pw11_evaluate(&e, T0 + 1000000ull, 1000, &v);
    CHECK(v.score == 0, "post-reset is clean");
    CHECK(v.band == PW11_BAND_QUIET, "post-reset band is QUIET");
}

/* ======================================================================== */
/*  802.11 parser: ie_well_formed.                                          */
/* ======================================================================== */

static void test_ward11_ie_well_formed(void)
{
    banner("ward11: IE well-formed checker");

    /* A valid chain. */
    const uint8_t good[] = {
        0x00, 0x04, 'T', 'e', 's', 't',   /* SSID "Test"  */
        0x01, 0x02, 0x82, 0x84,            /* supported rates */
        0x03, 0x01, 0x06,                  /* DS parameter: ch 6 */
    };
    CHECK(pharos_dot11_ie_well_formed(good, sizeof(good), 0),
          "valid chain is well formed");

    /* An element that claims more than the frame holds. */
    const uint8_t bad[] = {
        0x00, 0x04, 'T', 'e', 's', 't',
        0x01, 0x20, 0x82, 0x84,            /* claims 32 bytes, has 2 */
    };
    CHECK(!pharos_dot11_ie_well_formed(bad, sizeof(bad), 0),
          "overlong element is detected");

    /* Empty body. */
    CHECK(pharos_dot11_ie_well_formed(NULL, 0, 0),
          "NULL body is accepted (nothing to judge)");

    /* Single element, exactly fills the frame. */
    const uint8_t exact[] = { 0x03, 0x01, 0x06 };
    CHECK(pharos_dot11_ie_well_formed(exact, sizeof(exact), 0),
          "exact-fit element is well formed");

    /* Beacon body: skip 12-byte fixed params. */
    uint8_t beacon_body[20];
    memset(beacon_body, 0, sizeof(beacon_body));
    beacon_body[12] = 0x00; beacon_body[13] = 0x03;
    memcpy(&beacon_body[14], "Hi!", 3);
    beacon_body[17] = 0x03; beacon_body[18] = 0x01; beacon_body[19] = 0x06;
    CHECK(pharos_dot11_ie_well_formed(beacon_body, sizeof(beacon_body), 12),
          "beacon body with offset 12 is well formed");
}

/* ======================================================================== */
/*  Known-AP downgrade detection.                                           */
/* ======================================================================== */

static void test_ward11_downgrade_rsn_lost(void)
{
    banner("ward11: AP that drops RSN fires downgrade");

    pw11_engine_t e;
    pw11_reset(&e);

    uint8_t strong = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_MFP_REQUIRED |
                     PHAROS_RSN_F_MFP_CAPABLE | PHAROS_RSN_F_SAE;
    feed_beacons(&e, AP1, 6, strong, 5, T0);

    pharos_ev_dot11_t f = mk_beacon(AP1, 6, 0, -50);
    pw11_observe(&e, &f, T0 + 1000000ull);

    pw11_verdict_t v;
    pw11_evaluate(&e, T0 + 1000000ull, 1000, &v);
    CHECK(v.c_downgrade >= 30, "RSN drop scores >= 30, got %u", v.c_downgrade);
    CHECK(v.families & PW11_FAM_DOWNGRADE, "downgrade family flagged");
    CHECK(v.downgrade_count >= 1, "downgrade count >= 1");
}

static void test_ward11_downgrade_sae_lost(void)
{
    banner("ward11: AP that drops SAE (WPA3 -> WPA2) fires downgrade");

    pw11_engine_t e;
    pw11_reset(&e);

    uint8_t wpa3 = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_SAE |
                   PHAROS_RSN_F_MFP_REQUIRED | PHAROS_RSN_F_MFP_CAPABLE;
    feed_beacons(&e, AP1, 6, wpa3, 5, T0);

    uint8_t wpa2 = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK;
    pharos_ev_dot11_t f = mk_beacon(AP1, 6, wpa2, -50);
    pw11_observe(&e, &f, T0 + 1000000ull);

    pw11_verdict_t v;
    pw11_evaluate(&e, T0 + 1000000ull, 1000, &v);
    CHECK(v.c_downgrade >= 30, "SAE drop scores >= 30, got %u", v.c_downgrade);
    CHECK(v.families & PW11_FAM_DOWNGRADE, "downgrade family flagged");
}

static void test_ward11_downgrade_escalation(void)
{
    banner("ward11: repeated downgrades escalate");

    pw11_engine_t e;
    pw11_reset(&e);

    uint8_t strong = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_SAE |
                     PHAROS_RSN_F_MFP_REQUIRED | PHAROS_RSN_F_MFP_CAPABLE;
    feed_beacons(&e, AP1, 6, strong, 5, T0);

    for (int i = 0; i < 6; i++) {
        pharos_ev_dot11_t f = mk_beacon(AP1, 6, 0, -50);
        pw11_observe(&e, &f, T0 + 1000000ull + (uint64_t)i * 100000ull);
    }

    pw11_verdict_t v;
    pw11_evaluate(&e, T0 + 1600000ull, 1000, &v);
    CHECK(v.c_downgrade >= 50, "6 downgrades escalate to >= 50, got %u",
          v.c_downgrade);
}

/* NEGATIVE: an AP that always beacons the same RSN is not a downgrade. */
static void test_ward11_downgrade_stable(void)
{
    banner("ward11: stable AP security is quiet");

    pw11_engine_t e;
    pw11_reset(&e);

    uint8_t rsn = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_SAE |
                  PHAROS_RSN_F_MFP_REQUIRED | PHAROS_RSN_F_MFP_CAPABLE;
    feed_beacons(&e, AP1, 6, rsn, 20, T0);

    pw11_verdict_t v;
    pw11_evaluate(&e, T0 + 2000000ull, 1000, &v);
    CHECK(v.c_downgrade == 0, "stable AP has no downgrades, got %u",
          v.c_downgrade);
    CHECK(!(v.families & PW11_FAM_DOWNGRADE), "downgrade family NOT flagged");
}

/* NEGATIVE: an open AP that stays open is not a downgrade. */
static void test_ward11_downgrade_open_stays_open(void)
{
    banner("ward11: open AP that stays open is quiet");

    pw11_engine_t e;
    pw11_reset(&e);

    feed_beacons(&e, AP1, 6, 0, 20, T0);

    pw11_verdict_t v;
    pw11_evaluate(&e, T0 + 2000000ull, 1000, &v);
    CHECK(v.c_downgrade == 0, "open AP has no downgrades");
    CHECK(!(v.families & PW11_FAM_DOWNGRADE), "downgrade family NOT flagged");
}

/* NEGATIVE: an AP that upgrades (adds SAE) is not a downgrade. */
static void test_ward11_downgrade_upgrade_ok(void)
{
    banner("ward11: AP that gains security is quiet");

    pw11_engine_t e;
    pw11_reset(&e);

    uint8_t wpa2 = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK;
    feed_beacons(&e, AP1, 6, wpa2, 5, T0);

    uint8_t wpa3 = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_SAE |
                   PHAROS_RSN_F_MFP_REQUIRED | PHAROS_RSN_F_MFP_CAPABLE;
    for (int i = 0; i < 5; i++) {
        pharos_ev_dot11_t f = mk_beacon(AP1, 6, wpa3, -50);
        pw11_observe(&e, &f, T0 + 1000000ull + (uint64_t)i * 100000ull);
    }

    pw11_verdict_t v;
    pw11_evaluate(&e, T0 + 1500000ull, 1000, &v);
    CHECK(v.c_downgrade == 0, "upgrade is not a downgrade, got %u",
          v.c_downgrade);
}

/* ======================================================================== */
/*  Combined: CSA + malformed from the same source.                         */
/* ======================================================================== */

static void test_ward11_combined_attack(void)
{
    banner("ward11: CSA + malformed from same source escalates");

    pw11_engine_t e;
    pw11_reset(&e);

    pharos_ev_dot11_t f = mk_csa_beacon(ROGUE, 6, 0, 0, -50);
    f.sec_flags |= PHAROS_SEC_F_IE_BAD;
    pw11_observe(&e, &f, T0);

    pw11_verdict_t v;
    pw11_evaluate(&e, T0, 1000, &v);
    CHECK(v.families & PW11_FAM_CSA, "CSA family present");
    CHECK(v.families & PW11_FAM_MALFORMED, "malformed family present");
    CHECK(v.score > PW11_CAP_ONE_FAMILY,
          "two families exceed single-family cap: %u > %u",
          v.score, PW11_CAP_ONE_FAMILY);
}

/* ======================================================================== */
/*  Reproduced 2026-12-22: what honest networks do, and what floods do.     */
/* ======================================================================== */

#define W_PLAIN (PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK)
#define W_WPA3  (PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_SAE | PHAROS_RSN_F_MFP_CAPABLE | \
                 PHAROS_RSN_F_MFP_REQUIRED)

static unsigned w_families(const pw11_verdict_t *v)
{
    unsigned n = 0;
    for (unsigned b = 0; b < 8; b++) {
        if (v->families & (1u << b)) n++;
    }
    return n;
}

/* A CHANNEL SWITCH THE ACCESS POINT REALLY ANNOUNCED.
 *
 * Every switch that arrived as an Action frame was "bad" (one line set it
 * whatever the lines above had found), and so was every switch in the
 * beacon of a network that requires protected management frames - beacons
 * are never encrypted, on any network. A router changing channel, which
 * routers do by themselves, read as an attack on it. */
static void test_ward11_fix_channel_switch(void)
{
    banner("ward11: a channel switch the access point really announced");
    pw11_engine_t e;
    pw11_verdict_t v;

    pw11_reset(&e);
    feed_beacons(&e, AP1, 6, W_PLAIN, 5, T0);
    pharos_ev_dot11_t a = mk_csa_action(AP1, 11);
    pw11_observe(&e, &a, T0 + 600000ull);
    pw11_evaluate(&e, T0 + 700000ull, 1000, &v);
    CHECK(v.csa_count == 0 && v.band == PW11_BAND_QUIET,
          "an Action frame from the access point itself: %u bad, %s %u", v.csa_count,
          pw11_band_name(v.band), v.score);

    pw11_reset(&e);
    feed_beacons(&e, AP1, 6, W_WPA3, 5, T0);
    for (int i = 0; i < 3; i++) {
        pharos_ev_dot11_t b = mk_csa_beacon(AP1, 6, 11, W_WPA3, -50);
        pw11_observe(&e, &b, T0 + 600000ull + (uint64_t)i * 100000ull);
    }
    pw11_evaluate(&e, T0 + 900000ull, 1000, &v);
    CHECK(v.csa_count == 0 && v.band == PW11_BAND_QUIET,
          "in the beacon of a network that requires protection: %u bad, %s %u", v.csa_count,
          pw11_band_name(v.band), v.score);

    /* On that network the Action frame IS protected: encrypted to one
     * client, or carrying the integrity element when sent to everybody. */
    a = mk_csa_action(AP1, 11);
    a.flags |= PHAROS_DOT11_F_MFP_SEEN;
    pw11_observe(&e, &a, T0 + 1000000ull);
    a = mk_csa_action(AP1, 11);
    a.flags |= PHAROS_DOT11_F_PROTECTED;
    pw11_observe(&e, &a, T0 + 1100000ull);
    pw11_evaluate(&e, T0 + 1200000ull, 1000, &v);
    CHECK(v.csa_count == 0, "protected Action frames on that network: %u bad", v.csa_count);

    /* THE TWINS. Unprotected, on the network that requires it. */
    a = mk_csa_action(AP1, 11);
    pw11_observe(&e, &a, T0 + 1300000ull);
    pw11_evaluate(&e, T0 + 1400000ull, 1000, &v);
    CHECK(v.csa_count == 1 && (v.families & PW11_FAM_CSA),
          "an unprotected one on that network: %u bad", v.csa_count);

    /* And a weaker beacon in the network's name just before it does not
     * buy the frame an excuse: what the network requires is what it has
     * required, not what the last beacon said. */
    pw11_reset(&e);
    feed_beacons(&e, AP1, 6, W_WPA3, 5, T0);
    pharos_ev_dot11_t weak = mk_beacon(AP1, 6, W_PLAIN, -50);
    pw11_observe(&e, &weak, T0 + 600000ull);
    a = mk_csa_action(AP1, 11);
    pw11_observe(&e, &a, T0 + 650000ull);
    pw11_evaluate(&e, T0 + 700000ull, 1000, &v);
    CHECK(v.csa_count == 1, "a weaker beacon first, then the unprotected switch: %u bad",
          v.csa_count);

    /* From an address that never beaconed. */
    pw11_reset(&e);
    feed_beacons(&e, AP1, 6, W_PLAIN, 5, T0);
    a = mk_csa_action(ROGUE, 11);
    pw11_observe(&e, &a, T0 + 600000ull);
    pw11_evaluate(&e, T0 + 700000ull, 1000, &v);
    CHECK(v.csa_count == 1, "from an address that never beaconed: %u bad", v.csa_count);

    /* To a channel that does not exist. */
    pw11_reset(&e);
    feed_beacons(&e, AP1, 6, W_PLAIN, 5, T0);
    a = mk_csa_action(AP1, 0);
    pw11_observe(&e, &a, T0 + 600000ull);
    pw11_evaluate(&e, T0 + 700000ull, 1000, &v);
    CHECK(v.csa_count == 1, "to channel 0: %u bad", v.csa_count);
}

/* IT FORGETS.
 *
 * Bad switches, malformed frames and downgrades were counted from the
 * moment the network was adopted and never came down: one corrupted frame
 * on Monday was still thirty points on Friday. */
static void test_ward11_fix_it_forgets(void)
{
    banner("ward11: one bad frame is not said for ever");
    pw11_engine_t e;
    pw11_verdict_t v;

    pw11_reset(&e);
    feed_beacons(&e, AP1, 6, W_PLAIN, 5, T0);
    pharos_ev_dot11_t m = mk_malformed_beacon(AP1, 6);
    m.rsn_flags = W_PLAIN; /* broken further on: its security was still read */
    pw11_observe(&e, &m, T0 + 1000000ull);
    pharos_ev_dot11_t c = mk_csa_beacon(AP1, 6, 0, W_PLAIN, -50);
    pw11_observe(&e, &c, T0 + 1100000ull);
    pw11_evaluate(&e, T0 + 2000000ull, 1000, &v);
    CHECK(v.malformed_count == 1 && v.csa_count == 1 && w_families(&v) == 2,
          "the premise: both are said while they are news (%u, %u)", v.malformed_count,
          v.csa_count);
    pw11_evaluate(&e, T0 + 200000000ull, 1000, &v);
    CHECK(v.malformed_count == 0 && v.csa_count == 0 && v.band == PW11_BAND_QUIET,
          "three minutes later: %u malformed, %u bad switches, %s %u", v.malformed_count,
          v.csa_count, pw11_band_name(v.band), v.score);
    /* And the next one is the first of a new count, not the second. */
    pw11_observe(&e, &m, T0 + 300000000ull);
    pw11_evaluate(&e, T0 + 300100000ull, 1000, &v);
    CHECK(v.malformed_count == 1, "one more, five minutes on, is one: %u", v.malformed_count);

    /* A downgrade is a condition, not an event: it is said for as long as
     * the weaker beacons keep coming, and stops a minute after they do. */
    pw11_reset(&e);
    feed_beacons(&e, AP1, 6, W_WPA3, 5, T0);
    for (int i = 0; i < 6; i++) {
        pharos_ev_dot11_t b = mk_beacon(AP1, 6, W_PLAIN, -50);
        pw11_observe(&e, &b, T0 + 600000ull + (uint64_t)i * 200000ull);
        pharos_ev_dot11_t g = mk_beacon(AP1, 6, W_WPA3, -50);
        pw11_observe(&e, &g, T0 + 700000ull + (uint64_t)i * 200000ull);
    }
    pw11_evaluate(&e, T0 + 2000000ull, 1000, &v);
    CHECK((v.families & PW11_FAM_DOWNGRADE) && v.downgrade_count == 6,
          "the premise: a weaker copy among the real beacons (%u)", v.downgrade_count);
    feed_beacons(&e, AP1, 6, W_WPA3, 1800, T0 + 2000000ull);
    pw11_evaluate(&e, T0 + 182000000ull, 1000, &v);
    CHECK(v.downgrade_count == 0 && !(v.families & PW11_FAM_DOWNGRADE),
          "three minutes of the real thing only: %u downgrades", v.downgrade_count);
    /* THE TWIN: still going on is still said. */
    for (int i = 0; i < 1800; i++) {
        pharos_ev_dot11_t b = mk_beacon(AP1, 6, (i % 10) ? W_WPA3 : W_PLAIN, -50);
        pw11_observe(&e, &b, T0 + 182000000ull + (uint64_t)i * 100000ull);
    }
    pw11_evaluate(&e, T0 + 362000000ull, 1000, &v);
    CHECK(v.families & PW11_FAM_DOWNGRADE, "a weaker copy still on the air is still said");
}

/* An honest WPA3 join: the client's commit, the access point's, and the
 * two confirms. Only the commits carry the commit flag. */
static void w_sae_join(pw11_engine_t *e, const uint8_t sta[6], uint64_t t)
{
    pharos_ev_dot11_t f = mk_sae_commit(sta, AP1, -50);
    pw11_observe(e, &f, t);
    f = mk_sae_commit(AP1, sta, -45);
    memcpy(f.a3, AP1, 6);
    pw11_observe(e, &f, t + 20000ull);
    f = mk_auth(sta, AP1, -50);
    pw11_observe(e, &f, t + 40000ull);
    f = mk_auth(AP1, sta, -45);
    memcpy(f.a3, AP1, 6);
    pw11_observe(e, &f, t + 60000ull);
}

/* JOINS AND FLOODS.
 *
 * Three phones joining a WPA3 network lit two families: the access point's
 * own answers were counted as a fourth "source" and as three more commits,
 * and the same frames were counted once as authentications and again as
 * commits. Three addresses sending three hundred a second scored nothing,
 * because only DIFFERENT addresses were counted - in a byte, so three
 * hundred different ones read as forty-four. */
static void test_ward11_fix_joins_and_floods(void)
{
    banner("ward11: three joins are not a flood, and a flood is");
    pw11_engine_t e;
    pw11_verdict_t v;

    pw11_reset(&e);
    feed_beacons(&e, AP1, 6, W_WPA3, 5, T0);
    for (int i = 0; i < 3; i++) {
        const uint8_t sta[6] = { 0x02, 0xE0, 0, 0, 0, (uint8_t)i };
        w_sae_join(&e, sta, T0 + 1000000ull + (uint64_t)i * 700000ull);
    }
    pw11_evaluate(&e, T0 + 3500000ull, 1000, &v);
    CHECK(v.families == 0 && v.score == 0,
          "three honest WPA3 joins: families 0x%02x, score %u (auth %u, sae %u)", v.families,
          v.score, v.c_auth, v.c_sae);

    /* Eight of them inside five seconds: a family getting home. */
    pw11_reset(&e);
    feed_beacons(&e, AP1, 6, W_WPA3, 5, T0);
    for (int i = 0; i < 8; i++) {
        const uint8_t sta[6] = { 0x02, 0xE6, 0, 0, 0, (uint8_t)i };
        w_sae_join(&e, sta, T0 + 1000000ull + (uint64_t)i * 400000ull);
    }
    pw11_evaluate(&e, T0 + 4500000ull, 1000, &v);
    CHECK(v.families == 0 && v.sae_commits == 8,
          "eight WPA3 joins: families 0x%02x, %u commits counted", v.families, v.sae_commits);

    /* Six phones joining a WPA2 network. */
    pw11_reset(&e);
    feed_beacons(&e, AP1, 6, W_PLAIN, 5, T0);
    for (int i = 0; i < 6; i++) {
        const uint8_t sta[6] = { 0x02, 0xE7, 0, 0, 0, (uint8_t)i };
        pharos_ev_dot11_t f = mk_auth(sta, AP1, -50);
        pw11_observe(&e, &f, T0 + 1000000ull + (uint64_t)i * 500000ull);
        f = mk_auth(AP1, sta, -45);
        memcpy(f.a3, AP1, 6);
        pw11_observe(&e, &f, T0 + 1020000ull + (uint64_t)i * 500000ull);
    }
    pw11_evaluate(&e, T0 + 4500000ull, 1000, &v);
    CHECK(v.families == 0 && v.auth_burst == 6, "six WPA2 joins: families 0x%02x, %u senders",
          v.families, v.auth_burst);

    /* The access point came back from a restart and twenty clients with it. */
    pw11_reset(&e);
    feed_beacons(&e, AP1, 6, W_WPA3, 5, T0);
    for (int i = 0; i < 20; i++) {
        const uint8_t sta[6] = { 0x02, 0xE1, 0, 0, 0, (uint8_t)i };
        w_sae_join(&e, sta, T0 + 1000000ull + (uint64_t)i * 200000ull);
    }
    pw11_evaluate(&e, T0 + 5000000ull, 1000, &v);
    CHECK(w_families(&v) <= 1 && v.band <= PW11_BAND_NOTED,
          "twenty clients back after a restart: families 0x%02x, %s %u", v.families,
          pw11_band_name(v.band), v.score);

    /* THE FLOODS. Three hundred different addresses in one second. */
    pw11_reset(&e);
    feed_beacons(&e, AP1, 6, W_PLAIN, 5, T0);
    for (int i = 0; i < 300; i++) {
        const uint8_t src[6] = { 0x02, 0xE2, 0, 0, (uint8_t)(i >> 8), (uint8_t)i };
        pharos_ev_dot11_t f = mk_auth(src, AP1, -40);
        pw11_observe(&e, &f, T0 + 1000000ull + (uint64_t)i * 3000ull);
    }
    pw11_evaluate(&e, T0 + 2000000ull, 1000, &v);
    CHECK(v.auth_burst >= 300 && v.c_auth == 55,
          "300 addresses in a second: %u counted, %u points", v.auth_burst, v.c_auth);

    /* Three addresses, three hundred a second, for three seconds. */
    pw11_reset(&e);
    feed_beacons(&e, AP1, 6, W_PLAIN, 5, T0);
    for (int i = 0; i < 900; i++) {
        const uint8_t src[6] = { 0x02, 0xE3, 0, 0, 0, (uint8_t)(i % 3) };
        pharos_ev_dot11_t f = mk_auth(src, AP1, -40);
        pw11_observe(&e, &f, T0 + 1000000ull + (uint64_t)i * 3333ull);
    }
    pw11_evaluate(&e, T0 + 4000000ull, 1000, &v);
    CHECK((v.families & PW11_FAM_AUTH) && v.c_auth >= 35,
          "three addresses, 300 a second: %u points (families 0x%02x)", v.c_auth, v.families);

    /* And one commit first does not excuse what follows it. */
    pw11_reset(&e);
    feed_beacons(&e, AP1, 6, W_WPA3, 5, T0);
    for (int i = 0; i < 900; i++) {
        const uint8_t src[6] = { 0x02, 0xE9, 0, 0, 0, (uint8_t)(i % 3) };
        pharos_ev_dot11_t f = i < 3 ? mk_sae_commit(src, AP1, -40) : mk_auth(src, AP1, -40);
        pw11_observe(&e, &f, T0 + 1000000ull + (uint64_t)i * 3333ull);
    }
    pw11_evaluate(&e, T0 + 4000000ull, 1000, &v);
    CHECK((v.families & PW11_FAM_AUTH) && v.c_auth >= 35,
          "a commit each, then the flood: %u points (families 0x%02x)", v.c_auth, v.families);

    /* The same with WPA3 commits is ONE thing happening, not two. */
    pw11_reset(&e);
    feed_beacons(&e, AP1, 6, W_WPA3, 5, T0);
    for (int i = 0; i < 900; i++) {
        const uint8_t src[6] = { 0x02, 0xE4, 0, 0, 0, (uint8_t)(i % 3) };
        pharos_ev_dot11_t f = mk_sae_commit(src, AP1, -40);
        pw11_observe(&e, &f, T0 + 1000000ull + (uint64_t)i * 3333ull);
    }
    pw11_evaluate(&e, T0 + 4000000ull, 1000, &v);
    CHECK(v.families == PW11_FAM_SAE && v.c_sae == 55,
          "the same in WPA3 commits: families 0x%02x, %u points", v.families, v.c_sae);

    /* A flood, a quiet minute, and the same twenty addresses again: they
     * are new to THIS window, and counted in it. And having once joined
     * with WPA3 does not make an address's later frames part of a join. */
    pw11_reset(&e);
    feed_beacons(&e, AP1, 6, W_WPA3, 5, T0);
    for (int round = 0; round < 2; round++) {
        for (int i = 0; i < 20; i++) {
            const uint8_t src[6] = { 0x02, 0xE8, 0, 0, 0, (uint8_t)i };
            pharos_ev_dot11_t f = round == 0 && i < 3 ? mk_sae_commit(src, AP1, -40)
                                                      : mk_auth(src, AP1, -40);
            pw11_observe(&e, &f, T0 + 1000000ull + (uint64_t)round * 60000000ull +
                                     (uint64_t)i * 10000ull);
        }
    }
    pw11_evaluate(&e, T0 + 61500000ull, 1000, &v);
    CHECK(v.auth_burst == 20 && v.c_auth == 35,
          "the same twenty addresses a minute later: %u counted, %u points", v.auth_burst,
          v.c_auth);

    /* One address guessing: twelve commits in four seconds. */
    pw11_reset(&e);
    feed_beacons(&e, AP1, 6, W_WPA3, 5, T0);
    for (int i = 0; i < 12; i++) {
        const uint8_t src[6] = { 0x02, 0xE5, 0, 0, 0, 1 };
        pharos_ev_dot11_t f = mk_sae_commit(src, AP1, -40);
        pw11_observe(&e, &f, T0 + 1000000ull + (uint64_t)i * 330000ull);
    }
    pw11_evaluate(&e, T0 + 5000000ull, 1000, &v);
    CHECK((v.families & PW11_FAM_SAE) && v.c_sae >= 20,
          "one address, twelve guesses: %u points", v.c_sae);
}

/* ======================================================================== */
/*  Entry point.                                                            */
/* ======================================================================== */

void test_ward11(void)
{
    test_ward11_band_names();
    test_ward11_ie_well_formed();
    test_ward11_csa_from_unknown_ap();
    test_ward11_csa_bad_channel();
    test_ward11_csa_action_frame();
    test_ward11_csa_legitimate();
    test_ward11_malformed_ie();
    test_ward11_multiple_malformed();
    test_ward11_short_valid_beacon();
    test_ward11_auth_flood();
    test_ward11_auth_flood_escalation();
    test_ward11_auth_normal();
    test_ward11_sae_brute();
    test_ward11_sae_normal();
    test_ward11_downgrade_rsn_lost();
    test_ward11_downgrade_sae_lost();
    test_ward11_downgrade_escalation();
    test_ward11_downgrade_stable();
    test_ward11_downgrade_open_stays_open();
    test_ward11_downgrade_upgrade_ok();
    test_ward11_corroboration();
    test_ward11_ceiling();
    test_ward11_reset();
    test_ward11_combined_attack();
    test_ward11_fix_channel_switch();
    test_ward11_fix_it_forgets();
    test_ward11_fix_joins_and_floods();
}

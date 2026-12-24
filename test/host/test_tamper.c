/* Pharos host tests - tampering with a network, for every network in range.
 *
 * The engine under test hears a street, not one chosen network, so most of
 * what is here is a street behaving itself: every claim has the ordinary
 * situations beside it that it must stay quiet on. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "pharos_range.h"
#include "pharos_tamper.h"
#include "test_support.h"

#define T0 100000000ull
#define MS 1000ull
#define SEC 1000000ull

#define WPA2 (PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK)
#define WPA3 (PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_SAE | PHAROS_RSN_F_MFP_CAPABLE | \
              PHAROS_RSN_F_MFP_REQUIRED)

static const uint8_t TM_BCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

static ptm_engine_t s_e;

static void mac_of(uint8_t out[6], uint8_t group, unsigned n)
{
    out[0] = 0x02; out[1] = group; out[2] = 0x00;
    out[3] = (uint8_t)(n >> 16); out[4] = (uint8_t)(n >> 8); out[5] = (uint8_t)n;
}

static pharos_ev_dot11_t tm_beacon(const uint8_t bssid[6], uint8_t channel, uint8_t rsn,
                                   const char *name)
{
    pharos_ev_dot11_t f;
    memset(&f, 0, sizeof(f));
    f.type = PHAROS_FT_MGMT;
    f.subtype = PHAROS_ST_BEACON;
    memcpy(f.a1, TM_BCAST, 6);
    memcpy(f.a2, bssid, 6);
    memcpy(f.a3, bssid, 6);
    f.channel = channel;
    f.ap_channel = channel;
    f.rssi = -55;
    f.rsn_flags = rsn;
    f.ie_count = 12;
    f.ssid_len = (uint8_t)strlen(name);
    memcpy(f.ssid, name, f.ssid_len);
    return f;
}

static pharos_ev_dot11_t tm_auth(const uint8_t from[6], const uint8_t net[6], bool commit)
{
    pharos_ev_dot11_t f;
    memset(&f, 0, sizeof(f));
    f.type = PHAROS_FT_MGMT;
    f.subtype = PHAROS_ST_AUTH;
    memcpy(f.a1, net, 6);
    memcpy(f.a2, from, 6);
    memcpy(f.a3, net, 6);
    f.channel = 6;
    if (commit) {
        f.sec_flags |= PHAROS_SEC_F_SAE_COMMIT;
    }
    return f;
}

static pharos_ev_dot11_t tm_switch_action(const uint8_t from[6], const uint8_t net[6],
                                          uint8_t to)
{
    pharos_ev_dot11_t f;
    memset(&f, 0, sizeof(f));
    f.type = PHAROS_FT_MGMT;
    f.subtype = PHAROS_ST_ACTION;
    memcpy(f.a1, TM_BCAST, 6);
    memcpy(f.a2, from, 6);
    memcpy(f.a3, net, 6);
    f.channel = 6;
    f.sec_flags |= PHAROS_SEC_F_CSA;
    f.csa_channel = to;
    return f;
}

/* n beacons, a tenth of a second apart. Returns the time after the last. */
static uint64_t hear(const uint8_t bssid[6], uint8_t channel, uint8_t rsn, const char *name,
                     unsigned n, uint64_t t)
{
    for (unsigned i = 0; i < n; i++) {
        pharos_ev_dot11_t b = tm_beacon(bssid, channel, rsn, name);
        ptm_observe(&s_e, &b, t);
        t += 100 * MS;
    }
    return t;
}

static ptm_verdict_t judge(uint64_t now, uint16_t dwell)
{
    ptm_verdict_t v;
    ptm_evaluate(&s_e, now, dwell, &v);
    return v;
}

static const ptm_net_t *row_of(const uint8_t bssid[6])
{
    for (unsigned i = 0; i < PTM_MAX_NETS; i++) {
        if (s_e.nets[i].in_use && memcmp(s_e.nets[i].bssid, bssid, 6) == 0) {
            return &s_e.nets[i];
        }
    }
    return NULL;
}

/* ---- names and limits --------------------------------------------------- */

static void test_tamper_words(void)
{
    for (int b = PTM_BAND_QUIET; b <= PTM_BAND_ATTACK_LIKELY; b++) {
        CHECK_BAND_WORD(ptm_band_name((ptm_band_t)b));
        CHECK(ptm_band_hint((ptm_band_t)b)[0] != '\0', "band %d has a hint", b);
    }
    CHECK(ptm_ceiling(1000) == PTM_CEILING_MAX && PTM_CEILING_MAX < 100, "nothing reaches 100");
    CHECK(ptm_ceiling(700) == PTM_CEILING_CAMPED, "most of a channel: 88");
    CHECK(ptm_ceiling(77) == PTM_CEILING_PASSING, "passing through: 60");

    /* Nothing given, nothing claimed, nothing crashed. */
    ptm_verdict_t v;
    ptm_evaluate(NULL, T0, 1000, &v);
    CHECK(v.score == 0 && !v.has_subject, "no engine: no verdict");
    ptm_evaluate(&s_e, T0, 1000, NULL);
    ptm_observe(NULL, NULL, T0);
    ptm_observe(&s_e, NULL, T0);
    ptm_reset(NULL);
    CHECK(ptm_subject_channel(NULL, T0) == 0, "no engine: no channel");
    CHECK(ptm_what(NULL)[0] == '\0', "no verdict: no words");

    ptm_reset(&s_e);
    v = judge(T0, 1000);
    CHECK(v.score == 0 && v.band == PTM_BAND_QUIET && v.families == 0 && v.networks == 0,
          "an empty street is quiet");

    /* Advice: one for nothing, one for an oddity, one for each family, all
     * different, none empty, each short enough for the page. */
    const char *adv[7];
    ptm_verdict_t a;
    memset(&a, 0, sizeof(a));
    adv[0] = ptm_advice(&a);
    a.band = PTM_BAND_NOTED;
    adv[1] = ptm_advice(&a);
    a.band = PTM_BAND_SUSPICIOUS;
    a.c_switch = 30;    adv[2] = ptm_advice(&a); a.c_switch = 0;
    a.c_broken = 30;    adv[3] = ptm_advice(&a); a.c_broken = 0;
    a.c_flood = 30;     adv[4] = ptm_advice(&a); a.c_flood = 0;
    a.c_guess = 30;     adv[5] = ptm_advice(&a); a.c_guess = 0;
    a.c_downgrade = 30; adv[6] = ptm_advice(&a);
    for (unsigned i = 0; i < 7; i++) {
        CHECK(adv[i] && adv[i][0] && strlen(adv[i]) < 160, "advice %u fits the page", i);
        for (unsigned j = i + 1; j < 7; j++) {
            CHECK(strcmp(adv[i], adv[j]) != 0, "advice %u and %u differ", i, j);
        }
    }
    CHECK(ptm_advice(NULL)[0] != '\0', "no verdict still gets words");
}

/* ---- a channel move ------------------------------------------------------ */

static void test_tamper_switch(void)
{
    uint8_t ap[6], rogue[6], sta[6];
    mac_of(ap, 0x10, 1); mac_of(rogue, 0x66, 1); mac_of(sta, 0x20, 1);

    /* An address that is not the access point announcing its move. */
    ptm_reset(&s_e);
    uint64_t t = hear(ap, 6, WPA2, "cafe", 4, T0);
    pharos_ev_dot11_t a = tm_switch_action(rogue, ap, 11);
    ptm_observe(&s_e, &a, t);
    ptm_verdict_t v = judge(t, 1000);
    CHECK((v.families & PTM_FAM_SWITCH) && (v.switch_flags & PTM_SW_NOT_THE_AP),
          "a stranger announcing the move: fam %02x flags %02x", v.families, v.switch_flags);
    CHECK(v.score == 30 && v.band == PTM_BAND_NOTED, "once: noted (%u)", v.score);
    CHECK(v.has_subject && memcmp(v.bssid, ap, 6) == 0 && strcmp(v.ssid, "cafe") == 0 &&
          v.channel == 6 && v.switch_channel == 11,
          "and it says which network, and where to");
    CHECK(ptm_subject_channel(&s_e, t) == 6, "the channel to listen on");
    /* A beacon with its name withheld does not take the name away. */
    pharos_ev_dot11_t nameless = tm_beacon(ap, 6, WPA2, "");
    ptm_observe(&s_e, &nameless, t + MS);
    v = judge(t + MS, 1000);
    CHECK(strcmp(v.ssid, "cafe") == 0, "the name it gave is kept (%s)", v.ssid);
    CHECK(strcmp(ptm_what(&v), "a forged channel move") == 0, "in words: %s", ptm_what(&v));
    for (int i = 0; i < 4; i++) {
        ptm_observe(&s_e, &a, t + (uint64_t)(i + 1) * 50 * MS);
    }
    v = judge(t + SEC, 1000);
    CHECK(v.c_switch == 50 && v.score == PTM_CAP_ONE_FAMILY && v.band == PTM_BAND_SUSPICIOUS,
          "five of them: one family tops out at 45 (%u)", v.score);

    /* TWIN: the access point's own announcement, as an action frame. */
    ptm_reset(&s_e);
    t = hear(ap, 6, WPA2, "cafe", 4, T0);
    a = tm_switch_action(ap, ap, 11);
    ptm_observe(&s_e, &a, t);
    v = judge(t, 1000);
    CHECK(v.score == 0 && v.families == 0, "its own announcement: quiet (%u)", v.score);

    /* TWIN: a network first heard in the middle of moving. */
    ptm_reset(&s_e);
    pharos_ev_dot11_t b = tm_beacon(ap, 6, WPA2, "cafe");
    b.sec_flags |= PHAROS_SEC_F_CSA;
    b.csa_channel = 1;
    for (int i = 0; i < 5; i++) {
        ptm_observe(&s_e, &b, T0 + (uint64_t)i * 100 * MS);
    }
    v = judge(T0 + SEC, 1000);
    CHECK(v.score == 0 && v.families == 0, "first heard while moving: quiet (%u)", v.score);

    /* TWIN: an announcement heard before the network is known is counted
     * as not judged, whoever sent it. */
    ptm_reset(&s_e);
    a = tm_switch_action(rogue, ap, 11);
    ptm_observe(&s_e, &a, T0);
    hear(ap, 6, WPA2, "cafe", 2, T0 + 10 * MS);
    ptm_observe(&s_e, &a, T0 + 300 * MS);
    v = judge(T0 + SEC, 1000);
    CHECK(v.score == 0 && v.unjudged == 2 && (v.notes & PTM_NOTE_UNJUDGED),
          "not known yet: said, not scored (%u, %u unjudged)", v.score, (unsigned)v.unjudged);
    CHECK(row_of(rogue) == NULL, "and an announcement does not earn a row");

    /* TWIN: an ad-hoc network, where every station speaks for it. */
    ptm_reset(&s_e);
    pharos_ev_dot11_t ib = tm_beacon(ap, 6, 0, "adhoc");
    memcpy(ib.a2, sta, 6);
    for (int i = 0; i < 4; i++) {
        ptm_observe(&s_e, &ib, T0 + (uint64_t)i * 100 * MS);
    }
    a = tm_switch_action(sta, ap, 11);
    ptm_observe(&s_e, &a, T0 + SEC);
    v = judge(T0 + SEC, 1000);
    CHECK(v.score == 0, "an ad-hoc station announcing a move: quiet (%u)", v.score);

    /* A channel that does not exist, in the network's own beacon. */
    ptm_reset(&s_e);
    t = hear(ap, 6, WPA2, "cafe", 4, T0);
    b = tm_beacon(ap, 6, WPA2, "cafe");
    b.sec_flags |= PHAROS_SEC_F_CSA;
    b.csa_channel = 0;
    ptm_observe(&s_e, &b, t);
    b.csa_channel = 240;
    ptm_observe(&s_e, &b, t + 100 * MS);
    v = judge(t + SEC, 1000);
    CHECK(v.c_switch == 40 && (v.switch_flags & PTM_SW_NO_SUCH_CH),
          "channel 0 and channel 240: %u flags %02x", v.c_switch, v.switch_flags);
    b.csa_channel = 233;
    ptm_reset(&s_e);
    t = hear(ap, 6, WPA2, "cafe", 4, T0);
    ptm_observe(&s_e, &b, t);
    CHECK(judge(t, 1000).score == 0, "channel 233 exists");

    /* In the clear, where the network protects its management frames. */
    ptm_reset(&s_e);
    t = hear(ap, 6, WPA3, "office", 4, T0);
    a = tm_switch_action(ap, ap, 11);
    ptm_observe(&s_e, &a, t);
    v = judge(t, 1000);
    CHECK((v.switch_flags & PTM_SW_IN_CLEAR) && v.c_switch == 30,
          "unprotected on a protected network: flags %02x", v.switch_flags);
    /* TWIN: the same frame with its integrity element, and encrypted. */
    ptm_reset(&s_e);
    t = hear(ap, 6, WPA3, "office", 4, T0);
    a.flags |= PHAROS_DOT11_F_MFP_SEEN;
    ptm_observe(&s_e, &a, t);
    a.flags = PHAROS_DOT11_F_PROTECTED;
    ptm_observe(&s_e, &a, t + 100 * MS);
    CHECK(judge(t + SEC, 1000).score == 0, "protected as it should be: quiet");

    /* It forgets, and the reasons of an old count are not carried over. */
    ptm_reset(&s_e);
    t = hear(ap, 6, WPA2, "cafe", 4, T0);
    a = tm_switch_action(rogue, ap, 11);
    ptm_observe(&s_e, &a, t);
    CHECK(judge(t + 59 * SEC, 1000).score == 30, "still said after 59 s");
    v = judge(t + 61 * SEC, 1000);
    CHECK(v.score == 0 && v.families == 0 && v.switch_flags == 0, "not after 61 s (%u)", v.score);
    b = tm_beacon(ap, 6, WPA2, "cafe");
    b.sec_flags |= PHAROS_SEC_F_CSA;
    b.csa_channel = 0;
    ptm_observe(&s_e, &b, t + 120 * SEC);
    v = judge(t + 120 * SEC, 1000);
    CHECK(v.switch_count == 1 && v.switch_flags == PTM_SW_NO_SUCH_CH,
          "a new count starts at one, with its own reason (%u, %02x)",
          v.switch_count, v.switch_flags);
}

/* ---- broken frames ------------------------------------------------------- */

static void test_tamper_broken(void)
{
    uint8_t ap[6], cheap[6], sta[6];
    mac_of(ap, 0x10, 2); mac_of(cheap, 0x11, 2); mac_of(sta, 0x20, 2);

    /* A broken beacon in the name of a network whose beacons are sound. */
    ptm_reset(&s_e);
    uint64_t t = hear(ap, 1, WPA2, "home", 4, T0);
    pharos_ev_dot11_t bad = tm_beacon(ap, 1, WPA2, "home");
    bad.sec_flags |= PHAROS_SEC_F_IE_BAD;
    ptm_observe(&s_e, &bad, t);
    ptm_verdict_t v = judge(t, 1000);
    CHECK(v.families == PTM_FAM_BROKEN && v.score == 30 && v.broken_count == 1,
          "one broken beacon among sound ones: %u", v.score);
    CHECK(strcmp(ptm_what(&v), "malformed frames in its name") == 0, "in words");
    ptm_observe(&s_e, &bad, t + 100 * MS);
    CHECK(judge(t + SEC, 1000).c_broken == 40, "two: 40");

    /* TWIN: one sound beacon is not yet a network known to be sound. */
    ptm_reset(&s_e);
    t = hear(ap, 1, WPA2, "home", 2, T0);
    ptm_observe(&s_e, &bad, t);
    v = judge(t, 1000);
    CHECK(v.score == 0 && v.always_broken == 0,
          "two sound beacons, then a broken one: not enough to say (%u)", v.score);

    /* TWIN: a cheap device whose every beacon has the same flaw. */
    ptm_reset(&s_e);
    bad = tm_beacon(cheap, 1, 0, "plug");
    bad.sec_flags |= PHAROS_SEC_F_IE_BAD;
    for (int i = 0; i < 600; i++) {
        ptm_observe(&s_e, &bad, T0 + (uint64_t)i * 100 * MS);
    }
    v = judge(T0 + 60 * SEC, 1000);
    CHECK(v.score == 0 && v.families == 0, "always been like that: quiet (%u)", v.score);
    CHECK(v.always_broken == 1 && (v.notes & PTM_NOTE_ALWAYS), "and said so");

    /* TWIN: sound beacons, and probe responses that have always been
     * broken: a flaw in one code path. */
    ptm_reset(&s_e);
    t = hear(ap, 1, WPA2, "home", 6, T0);
    pharos_ev_dot11_t pr = tm_beacon(ap, 1, WPA2, "home");
    pr.subtype = PHAROS_ST_PROBE_RESP;
    memcpy(pr.a1, sta, 6);
    pr.sec_flags |= PHAROS_SEC_F_IE_BAD;
    for (int i = 0; i < 20; i++) {
        ptm_observe(&s_e, &pr, t + (uint64_t)i * 100 * MS);
    }
    v = judge(t + 3 * SEC, 1000);
    CHECK(v.score == 0, "probe responses that were never sound: quiet (%u)", v.score);
    /* ...but a broken probe response after sound ones is counted. */
    ptm_reset(&s_e);
    t = hear(ap, 1, WPA2, "home", 6, T0);
    pharos_ev_dot11_t ok = pr;
    ok.sec_flags = 0;
    for (int i = 0; i < 3; i++) {
        ptm_observe(&s_e, &ok, t + (uint64_t)i * 100 * MS);
    }
    ptm_observe(&s_e, &pr, t + SEC);
    v = judge(t + SEC, 1000);
    CHECK(v.c_broken == 30, "a broken probe response after sound ones: %u", v.c_broken);
    CHECK(row_of(ap)->beacons == 6, "probe responses are not counted as beacons");

    /* TWIN: a phone that sends a flawed frame to the network. */
    ptm_reset(&s_e);
    t = hear(ap, 1, WPA2, "home", 6, T0);
    pharos_ev_dot11_t act;
    memset(&act, 0, sizeof(act));
    act.type = PHAROS_FT_MGMT;
    act.subtype = PHAROS_ST_ACTION;
    memcpy(act.a1, sta, 6); memcpy(act.a2, ap, 6); memcpy(act.a3, ap, 6);
    for (int i = 0; i < 4; i++) {
        ptm_observe(&s_e, &act, t + (uint64_t)i * 10 * MS);
    }
    pharos_ev_dot11_t from_phone = act;
    memcpy(from_phone.a1, ap, 6); memcpy(from_phone.a2, sta, 6);
    from_phone.sec_flags |= PHAROS_SEC_F_IE_BAD;
    ptm_observe(&s_e, &from_phone, t + SEC);
    v = judge(t + SEC, 1000);
    CHECK(v.score == 0 && v.unjudged == 1, "a phone's flawed frame: not the network's (%u)",
          v.score);

    /* TWIN: a broken beacon from a network with no row costs nothing and,
     * being a beacon, is how it gets one: marked as never sound. */
    ptm_reset(&s_e);
    bad = tm_beacon(cheap, 1, 0, "plug");
    bad.sec_flags |= PHAROS_SEC_F_IE_BAD;
    ptm_observe(&s_e, &bad, T0);
    CHECK(row_of(cheap) && row_of(cheap)->always_broken, "first heard broken");
    CHECK(judge(T0, 1000).score == 0, "and quiet");
}

/* ---- sign-ins ------------------------------------------------------------ */

static void test_tamper_signins(void)
{
    uint8_t ap[6], ap2[6], c[6];
    mac_of(ap, 0x10, 3); mac_of(ap2, 0x10, 4);

    /* Forty invented clients in two seconds at one network. */
    ptm_reset(&s_e);
    uint64_t t = hear(ap, 6, WPA2, "hall", 4, T0);
    for (unsigned i = 0; i < 40; i++) {
        mac_of(c, 0x30, i);
        pharos_ev_dot11_t a = tm_auth(c, ap, false);
        ptm_observe(&s_e, &a, t + (uint64_t)i * 50 * MS);
    }
    ptm_verdict_t v = judge(t + 2 * SEC, 1000);
    CHECK(v.families == PTM_FAM_FLOOD && v.flood_senders == 40 && v.c_flood == 55,
          "forty senders: %u senders, %u", v.flood_senders, v.c_flood);
    CHECK(v.score == PTM_CAP_ONE_FAMILY, "one family: 45 (%u)", v.score);
    CHECK(strcmp(ptm_what(&v), "a flood of sign-in attempts") == 0, "in words");
    CHECK(judge(t + 8 * SEC, 1000).score == 0, "five seconds after it stops: quiet");

    /* Three addresses sending three hundred a second. */
    ptm_reset(&s_e);
    t = hear(ap, 6, WPA2, "hall", 4, T0);
    for (unsigned i = 0; i < 600; i++) {
        mac_of(c, 0x30, i % 3);
        pharos_ev_dot11_t a = tm_auth(c, ap, false);
        ptm_observe(&s_e, &a, t + (uint64_t)i * 3333ull);
    }
    v = judge(t + 2 * SEC, 1000);
    CHECK(v.flood_senders == 3 && v.flood_frames == 600 && v.c_flood == 55,
          "few senders, many frames: %u frames, %u", v.flood_frames, v.c_flood);

    /* TWIN: four networks, five people joining each, in the same five
     * seconds. Twenty senders on the air, five at any one network. */
    ptm_reset(&s_e);
    uint8_t nets[4][6];
    t = T0;
    for (unsigned k = 0; k < 4; k++) {
        mac_of(nets[k], 0x12, k);
        t = hear(nets[k], 6, WPA2, "shop", 4, t);
    }
    for (unsigned k = 0; k < 4; k++) {
        for (unsigned i = 0; i < 5; i++) {
            mac_of(c, (uint8_t)(0x40 + k), i);
            pharos_ev_dot11_t a = tm_auth(c, nets[k], false);
            ptm_observe(&s_e, &a, t + (uint64_t)(k * 5 + i) * 100 * MS);
            pharos_ev_dot11_t r = tm_auth(nets[k], c, false);
            memcpy(r.a3, nets[k], 6);
            ptm_observe(&s_e, &r, t + (uint64_t)(k * 5 + i) * 100 * MS + 2 * MS);
        }
    }
    v = judge(t + 3 * SEC, 1000);
    CHECK(v.score == 0 && v.families == 0 && v.accused == 0,
          "a street of people arriving: quiet (%u, %u accused)", v.score, v.accused);

    /* TWIN: a flood at one network does not make the three people joining
     * the one next door look like more. */
    ptm_reset(&s_e);
    t = hear(ap, 6, WPA2, "hall", 4, T0);
    t = hear(ap2, 6, WPA2, "next door", 4, t);
    for (unsigned round = 0; round < 3; round++) {
        for (unsigned i = 0; i < 3; i++) {
            mac_of(c, 0x50, i);
            pharos_ev_dot11_t a = tm_auth(c, ap2, false);
            ptm_observe(&s_e, &a, t + (uint64_t)round * SEC + i * MS);
        }
        for (unsigned i = 0; i < 100; i++) {
            mac_of(c, 0x30, round * 100 + i);
            pharos_ev_dot11_t a = tm_auth(c, ap, false);
            ptm_observe(&s_e, &a, t + (uint64_t)round * SEC + (10 + i) * MS);
        }
    }
    v = judge(t + 3 * SEC, 1000);
    CHECK(v.accused == 1 && memcmp(v.bssid, ap, 6) == 0 && v.flood_senders == 300,
          "the flood is at one network: %u accused, %u senders", v.accused, v.flood_senders);
    const ptm_net_t *n2 = row_of(ap2);
    unsigned s2 = 0;
    for (unsigned i = 0; n2 && i < PTM_WINDOW_S; i++) {
        s2 += n2->slot[i].senders;
    }
    CHECK(s2 == 3, "next door still has three people (%u)", s2);

    /* TWIN: sign-ins at a network that is not known are not counted, and
     * do not earn it a row. */
    ptm_reset(&s_e);
    for (unsigned i = 0; i < 200; i++) {
        uint8_t nobody[6];
        mac_of(nobody, 0x77, i);
        mac_of(c, 0x30, i);
        pharos_ev_dot11_t a = tm_auth(c, nobody, false);
        ptm_observe(&s_e, &a, T0 + (uint64_t)i * 5 * MS);
    }
    v = judge(T0 + SEC, 1000);
    CHECK(v.score == 0 && v.networks == 0 && v.unjudged == 200,
          "sign-ins at nobody: %u networks, %u unjudged", v.networks, (unsigned)v.unjudged);

    /* Stated, not hidden: twenty people coming back after a restart are
     * twenty senders, and that is NOTED. */
    ptm_reset(&s_e);
    t = hear(ap, 6, WPA2, "hall", 4, T0);
    for (unsigned i = 0; i < 20; i++) {
        mac_of(c, 0x30, i);
        pharos_ev_dot11_t a = tm_auth(c, ap, false);
        ptm_observe(&s_e, &a, t + (uint64_t)i * 200 * MS);
    }
    v = judge(t + 4 * SEC, 1000);
    CHECK(v.score == 35 && v.band == PTM_BAND_NOTED, "twenty rejoining: noted (%u)", v.score);

    /* WPA3: one sender, thirty commits. */
    ptm_reset(&s_e);
    t = hear(ap, 6, WPA3, "office", 4, T0);
    mac_of(c, 0x30, 1);
    for (unsigned i = 0; i < 30; i++) {
        pharos_ev_dot11_t a = tm_auth(c, ap, true);
        ptm_observe(&s_e, &a, t + (uint64_t)i * 100 * MS);
    }
    v = judge(t + 3 * SEC, 1000);
    CHECK(v.families == PTM_FAM_GUESS && v.guess_commits == 30 && v.c_guess == 40,
          "thirty commits from one sender: %u, fam %02x", v.c_guess, v.families);
    CHECK(strcmp(ptm_what(&v), "password guessing against WPA3") == 0, "in words");

    /* Forty senders, one commit each: number alone, and it is one thing
     * happening, not a flood of sign-ins as well. */
    ptm_reset(&s_e);
    t = hear(ap, 6, WPA3, "office", 4, T0);
    for (unsigned i = 0; i < 40; i++) {
        mac_of(c, 0x30, i);
        pharos_ev_dot11_t a = tm_auth(c, ap, true);
        ptm_observe(&s_e, &a, t + (uint64_t)i * 50 * MS);
    }
    v = judge(t + 2 * SEC, 1000);
    CHECK(v.families == PTM_FAM_GUESS && v.c_guess == 20 && v.flood_frames == 0,
          "forty commits are commits only: fam %02x, %u", v.families, v.c_guess);

    /* TWIN: one phone with the wrong password, trying twenty times. */
    ptm_reset(&s_e);
    t = hear(ap, 6, WPA2, "hall", 4, T0);
    mac_of(c, 0x30, 9);
    for (unsigned i = 0; i < 20; i++) {
        pharos_ev_dot11_t a = tm_auth(c, ap, false);
        ptm_observe(&s_e, &a, t + (uint64_t)i * 200 * MS);
    }
    v = judge(t + 4 * SEC, 1000);
    CHECK(v.score == 0 && v.families == 0, "one phone trying again and again: quiet (%u)",
          v.score);

    /* TWIN: five people joining a WPA3 network, the access point asking
     * each of them again, twice. */
    ptm_reset(&s_e);
    t = hear(ap, 6, WPA3, "office", 4, T0);
    for (unsigned i = 0; i < 5; i++) {
        mac_of(c, 0x30, i);
        for (unsigned k = 0; k < 3; k++) {
            pharos_ev_dot11_t a = tm_auth(c, ap, true);
            ptm_observe(&s_e, &a, t + (uint64_t)i * 300 * MS + k * 20 * MS);
            pharos_ev_dot11_t r = tm_auth(ap, c, true);
            memcpy(r.a3, ap, 6);
            ptm_observe(&s_e, &r, t + (uint64_t)i * 300 * MS + k * 20 * MS + 5 * MS);
        }
        pharos_ev_dot11_t confirm = tm_auth(c, ap, false);
        ptm_observe(&s_e, &confirm, t + (uint64_t)i * 300 * MS + 80 * MS);
    }
    v = judge(t + 3 * SEC, 1000);
    CHECK(v.score == 0 && v.families == 0, "five WPA3 joins: quiet (%u, fam %02x)", v.score,
          v.families);
}

/* ---- less security, in between more -------------------------------------- */

static void test_tamper_downgrade(void)
{
    uint8_t ap[6];
    mac_of(ap, 0x10, 5);

    /* A forger's weaker beacons in between the real ones, heard on two
     * short visits a lap apart. */
    ptm_reset(&s_e);
    uint64_t t = hear(ap, 11, WPA3, "office", 4, T0);
    for (unsigned lap = 0; lap < 2; lap++) {
        const uint64_t at = t + (uint64_t)(lap + 1) * 30 * SEC;
        hear(ap, 11, WPA3, "office", 1, at);
        hear(ap, 11, WPA2, "office", 1, at + 40 * MS);
    }
    ptm_verdict_t v = judge(t + 61 * SEC, 77);
    CHECK(v.families == PTM_FAM_DOWNGRADE && v.downgrade_count == 2 && v.c_downgrade == 45,
          "weaker in between stronger, twice: %u (count %u)", v.c_downgrade, v.downgrade_count);
    CHECK(v.score == 45 && v.band == PTM_BAND_SUSPICIOUS && v.channel == 11, "suspicious (%u)",
          v.score);
    CHECK(strcmp(ptm_what(&v), "two radios, one offering less security") == 0, "in words");

    /* The other order on the air, in one visit: weak, strong, weak. */
    ptm_reset(&s_e);
    t = hear(ap, 11, WPA3, "office", 4, T0);
    hear(ap, 11, WPA2, "office", 1, t);
    hear(ap, 11, WPA3, "office", 1, t + 50 * MS);
    hear(ap, 11, WPA2, "office", 1, t + 100 * MS);
    v = judge(t + SEC, 1000);
    CHECK(v.downgrade_count == 3 && v.c_downgrade == 45, "each meeting counted (%u)",
          v.downgrade_count);

    /* An attack already running when listening began. */
    ptm_reset(&s_e);
    for (unsigned i = 0; i < 6; i++) {
        hear(ap, 11, (i & 1u) ? WPA2 : WPA3, "office", 1, T0 + (uint64_t)i * 50 * MS);
    }
    v = judge(T0 + SEC, 1000);
    CHECK(v.c_downgrade >= 45, "running from the first beacon: still caught (%u)", v.c_downgrade);

    /* TWIN: the owner changes the network from WPA3 to WPA2. It restarts,
     * and is weaker from then on. */
    ptm_reset(&s_e);
    t = hear(ap, 11, WPA3, "office", 50, T0);
    t = hear(ap, 11, WPA2, "office", 3000, t + 40 * SEC);
    v = judge(t, 1000);
    CHECK(v.score == 0 && v.families == 0, "a changed setting: quiet (%u)", v.score);

    /* TWIN: changed without a restart, between one beacon and the next.
     * Noted once, and over a minute later. */
    ptm_reset(&s_e);
    t = hear(ap, 11, WPA3, "office", 50, T0);
    const uint64_t changed = t;
    t = hear(ap, 11, WPA2, "office", 20, t);
    v = judge(t, 1000);
    CHECK(v.downgrade_count == 1 && v.score == 20 && v.band == PTM_BAND_NOTED,
          "changed on the spot: noted once (%u, count %u)", v.score, v.downgrade_count);
    t = hear(ap, 11, WPA2, "office", 700, t);
    v = judge(changed + 61 * SEC, 1000);
    CHECK(v.score == 0, "and forgotten a minute later (%u)", v.score);

    /* TWIN: made stronger. */
    ptm_reset(&s_e);
    t = hear(ap, 11, WPA2, "office", 50, T0);
    t = hear(ap, 11, WPA3, "office", 600, t + 40 * SEC);
    CHECK(judge(t, 1000).score == 0, "made stronger: quiet");

    /* TWIN: an open network stays open; a network that never changes. */
    ptm_reset(&s_e);
    t = hear(ap, 11, 0, "guest", 600, T0);
    CHECK(judge(t, 1000).score == 0, "open and staying open: quiet");

    /* TWIN: a probe response is not a beacon. One that says less does not
     * count, and does not teach the engine what the network offers. */
    ptm_reset(&s_e);
    t = hear(ap, 11, WPA3, "office", 10, T0);
    pharos_ev_dot11_t pr = tm_beacon(ap, 11, WPA2, "office");
    pr.subtype = PHAROS_ST_PROBE_RESP;
    for (unsigned i = 0; i < 10; i++) {
        ptm_observe(&s_e, &pr, t + (uint64_t)i * 20 * MS);
        hear(ap, 11, WPA3, "office", 1, t + (uint64_t)i * 20 * MS + 10 * MS);
    }
    CHECK(judge(t + SEC, 1000).score == 0, "probe responses are not compared");
}

/* ---- one network at a time, and how much may be said --------------------- */

static void test_tamper_verdict(void)
{
    uint8_t a[6], b[6], rogue[6], c[6];
    mac_of(a, 0x10, 6); mac_of(b, 0x10, 7); mac_of(rogue, 0x66, 2);

    /* Two families at ONE network add up, past what one may say. */
    ptm_reset(&s_e);
    uint64_t t = hear(a, 1, WPA2, "one", 4, T0);
    t = hear(b, 6, WPA2, "two", 4, t);
    pharos_ev_dot11_t sw = tm_switch_action(rogue, a, 11);
    pharos_ev_dot11_t bad = tm_beacon(a, 1, WPA2, "one");
    bad.sec_flags |= PHAROS_SEC_F_IE_BAD;
    ptm_observe(&s_e, &sw, t);
    ptm_observe(&s_e, &bad, t + 10 * MS);
    ptm_verdict_t v = judge(t + SEC, 1000);
    CHECK(v.families == (PTM_FAM_SWITCH | PTM_FAM_BROKEN) && v.score == 60 && v.accused == 1,
          "two families at one network: %u", v.score);

    for (int i = 0; i < 5; i++) {
        ptm_observe(&s_e, &sw, t + 2 * SEC + (uint64_t)i * MS);
        ptm_observe(&s_e, &bad, t + 2 * SEC + (uint64_t)i * MS + 500);
    }
    v = judge(t + 3 * SEC, 1000);
    CHECK(v.raw_score == 100 && v.score == PTM_CAP_TWO_FAMILIES,
          "two families, however many frames: %u of %u", v.score, v.raw_score);

    /* TWIN: the same two things at two DIFFERENT networks are two
     * networks with one oddity each. They are not added together. */
    ptm_reset(&s_e);
    t = hear(a, 1, WPA2, "one", 4, T0);
    t = hear(b, 6, WPA2, "two", 4, t);
    ptm_observe(&s_e, &sw, t);
    bad = tm_beacon(b, 6, WPA2, "two");
    bad.sec_flags |= PHAROS_SEC_F_IE_BAD;
    ptm_observe(&s_e, &bad, t + 10 * MS);
    v = judge(t + SEC, 1000);
    CHECK(v.score == 30 && v.accused == 2, "two networks, one each: %u, %u accused", v.score,
          v.accused);
    CHECK(memcmp(v.bssid, b, 6) == 0, "equal scores: the newer one is named");

    /* The worse network is the one named. */
    ptm_observe(&s_e, &sw, t + 20 * MS);
    v = judge(t + SEC, 1000);
    CHECK(memcmp(v.bssid, a, 6) == 0 && v.score == 40 && strcmp(v.ssid, "one") == 0,
          "the worse one is named (%u, %s)", v.score, v.ssid);

    /* Three families at one network, and the receiver's share of its
     * channel decides how much of that may be said. */
    ptm_reset(&s_e);
    t = hear(a, 1, WPA2, "one", 4, T0);
    for (int i = 0; i < 5; i++) {
        ptm_observe(&s_e, &sw, t + (uint64_t)i * MS);
        bad = tm_beacon(a, 1, WPA2, "one");
        bad.sec_flags |= PHAROS_SEC_F_IE_BAD;
        ptm_observe(&s_e, &bad, t + (uint64_t)i * MS + 500);
    }
    for (unsigned i = 0; i < 40; i++) {
        mac_of(c, 0x30, i);
        pharos_ev_dot11_t au = tm_auth(c, a, false);
        ptm_observe(&s_e, &au, t + 10 * MS + (uint64_t)i * MS);
    }
    v = judge(t + SEC, 1000);
    CHECK(v.raw_score == 155 && v.score == PTM_CEILING_MAX && v.band == PTM_BAND_ATTACK_LIKELY,
          "three families, camped: %u of %u", v.score, v.raw_score);
    v = judge(t + SEC, 700);
    CHECK(v.score == PTM_CEILING_CAMPED, "most of the channel: %u", v.score);
    v = judge(t + SEC, 77);
    CHECK(v.score == PTM_CEILING_PASSING && v.band == PTM_BAND_SUSPICIOUS,
          "heard in passing: %u, and never an alarm", v.score);
    CHECK(v.ceiling == PTM_CEILING_PASSING, "and the ceiling is shown");
}

/* ---- more networks than rows --------------------------------------------- */

static void test_tamper_crowded(void)
{
    uint8_t m[6], rogue[6];
    mac_of(rogue, 0x66, 3);

    /* Forty-eight networks that live here, heard every lap. */
    ptm_reset(&s_e);
    uint64_t t = T0;
    for (unsigned lap = 0; lap < 4; lap++) {
        for (unsigned i = 0; i < PTM_MAX_NETS; i++) {
            mac_of(m, 0x15, i);
            hear(m, (uint8_t)(1 + i % 13), WPA2, "resident", 1, t + (uint64_t)i * 20 * MS);
        }
        t += 30 * SEC;
    }
    ptm_verdict_t v = judge(t, 1000);
    CHECK(v.networks == PTM_MAX_NETS && v.known == PTM_MAX_NETS, "forty-eight known (%u)",
          v.known);

    /* Three hundred more go past, each heard a few times, while the
     * residents keep beaconing. */
    for (unsigned lap = 0; lap < 4; lap++) {
        for (unsigned i = 0; i < 300; i++) {
            mac_of(m, 0x16, i);
            hear(m, 6, WPA2, "passing", 1, t + (uint64_t)i * 20 * MS);
        }
        for (unsigned i = 0; i < PTM_MAX_NETS; i++) {
            mac_of(m, 0x15, i);
            hear(m, (uint8_t)(1 + i % 13), WPA2, "resident", 1, t + 7 * SEC + (uint64_t)i * 20 * MS);
        }
        t += 30 * SEC;
    }
    unsigned kept = 0;
    for (unsigned i = 0; i < PTM_MAX_NETS; i++) {
        mac_of(m, 0x15, i);
        if (row_of(m)) {
            kept++;
        }
    }
    v = judge(t, 1000);
    CHECK(kept == PTM_MAX_NETS, "the residents kept their rows: %u of %u", kept, PTM_MAX_NETS);
    CHECK(v.refused == 1200 && (v.notes & PTM_NOTE_CROWDED) && v.score == 0,
          "the rest were turned away, counted, and it says so (%u)", (unsigned)v.refused);

    /* And a resident tampered with in the middle of that is still seen. */
    mac_of(m, 0x15, 7);
    pharos_ev_dot11_t sw = tm_switch_action(rogue, m, 11);
    ptm_observe(&s_e, &sw, t);
    v = judge(t, 1000);
    CHECK(v.c_switch == 30 && memcmp(v.bssid, m, 6) == 0, "tampering in a crowd: %u", v.c_switch);

    /* A network that has gone gives up its row; one with a finding
     * standing does not. */
    ptm_reset(&s_e);
    t = T0;
    for (unsigned i = 0; i < PTM_MAX_NETS; i++) {
        mac_of(m, 0x15, i);
        hear(m, 6, WPA2, "resident", 4, t);
    }
    mac_of(m, 0x15, 0);
    sw = tm_switch_action(rogue, m, 11);
    ptm_observe(&s_e, &sw, t + 130 * SEC);
    uint8_t fresh[6];
    for (unsigned i = 0; i < PTM_MAX_NETS + 10; i++) {
        mac_of(fresh, 0x17, i);
        hear(fresh, 6, WPA2, "new here", 1, t + 131 * SEC + (uint64_t)i * MS);
    }
    CHECK(row_of(m) != NULL, "the one with a finding kept its row");
    mac_of(fresh, 0x17, PTM_MAX_NETS + 9);
    CHECK(row_of(fresh) != NULL, "those that had gone made way");
    v = judge(t + 132 * SEC, 1000);
    CHECK(v.networks == PTM_MAX_NETS && v.c_switch == 30, "and the finding is still said (%u)",
          v.c_switch);

    /* Of those that have gone, the one unheard longest goes first. */
    ptm_reset(&s_e);
    t = T0;
    for (unsigned i = 0; i < PTM_MAX_NETS; i++) {
        mac_of(m, 0x15, i);
        hear(m, 6, WPA2, "resident", 4, t + (uint64_t)i * SEC);
    }
    mac_of(fresh, 0x17, 3);
    hear(fresh, 6, WPA2, "new here", 1, t + 400 * SEC);
    mac_of(m, 0x15, 0);
    CHECK(row_of(m) == NULL, "the one heard longest ago made way");
    mac_of(m, 0x15, PTM_MAX_NETS - 1);
    CHECK(row_of(m) != NULL, "not the one heard last");

    /* A newcomer that never became known makes way before a resident. */
    ptm_reset(&s_e);
    t = T0;
    for (unsigned i = 0; i < PTM_MAX_NETS - 1; i++) {
        mac_of(m, 0x15, i);
        hear(m, 6, WPA2, "resident", 4, t);
    }
    mac_of(fresh, 0x17, 1);
    hear(fresh, 6, WPA2, "once", 1, t + SEC);
    mac_of(fresh, 0x17, 2);
    hear(fresh, 6, WPA2, "twice", 1, t + 2 * SEC);
    CHECK(row_of(fresh) != NULL, "the newest stranger has the spare row");
    mac_of(fresh, 0x17, 1);
    CHECK(row_of(fresh) == NULL, "taken from the stranger before it");
    kept = 0;
    for (unsigned i = 0; i < PTM_MAX_NETS - 1; i++) {
        mac_of(m, 0x15, i);
        kept += row_of(m) ? 1u : 0u;
    }
    CHECK(kept == PTM_MAX_NETS - 1, "and from no resident (%u)", kept);
}

/* ---- a long ordinary evening ---------------------------------------------- */

static uint32_t tm_rng(uint32_t *s)
{
    *s = *s * 1664525u + 1013904223u;
    return *s >> 8;
}

static void test_tamper_ordinary_air(void)
{
    /* Two hours of a street heard by a receiver that keeps moving: thirty
     * networks of every kind, people joining now and then, one cheap plug
     * with a flawed beacon, one network that moves channel honestly and one
     * whose owner changes its settings. Judged four times a second, and it
     * must never say anything. */
    ptm_reset(&s_e);
    uint32_t seed = 20261223u;
    unsigned worst_score = 0, said = 0;
    uint8_t m[6], c[6];
    for (unsigned q = 0; q < 2u * 3600u * 4u; q++) {
        const uint64_t now = T0 + (uint64_t)q * 250 * MS;
        const unsigned ch = 1 + (q % 13);
        for (unsigned i = 0; i < 30; i++) {
            if (1 + i % 13 != ch) {
                continue;
            }
            mac_of(m, 0x18, i);
            const uint8_t rsn = (i % 3 == 0) ? WPA3 : (i % 3 == 1) ? WPA2 : 0;
            for (unsigned k = 0; k < 2; k++) {
                pharos_ev_dot11_t b = tm_beacon(m, (uint8_t)ch, rsn, "street");
                if (i == 4) {
                    b.sec_flags |= PHAROS_SEC_F_IE_BAD; /* the cheap plug */
                }
                if (i == 9 && q > 9000 && q < 9040) {
                    b.sec_flags |= PHAROS_SEC_F_CSA;   /* moving honestly */
                    b.csa_channel = 11;
                }
                if (i == 12 && q > 20000) {
                    b.rsn_flags = WPA2;                 /* owner's change, after a restart */
                }
                if (i == 12 && q > 19000 && q <= 20000) {
                    continue;
                }
                ptm_observe(&s_e, &b, now + k * 100 * MS);
            }
            if (tm_rng(&seed) % 40u == 0) {
                /* Somebody joins: a sign-in, the answer, and for WPA3 the
                 * commit and confirm both ways. */
                mac_of(c, 0x60, tm_rng(&seed) % 500u);
                const bool sae = rsn == WPA3;
                pharos_ev_dot11_t a = tm_auth(c, m, sae);
                pharos_ev_dot11_t r = tm_auth(m, c, sae);
                memcpy(r.a3, m, 6);
                ptm_observe(&s_e, &a, now + 20 * MS);
                ptm_observe(&s_e, &r, now + 22 * MS);
                if (sae) {
                    a = tm_auth(c, m, false);
                    ptm_observe(&s_e, &a, now + 30 * MS);
                }
            }
        }
        ptm_verdict_t v;
        ptm_evaluate(&s_e, now + 240 * MS, 77, &v);
        if (v.score > worst_score) {
            worst_score = v.score;
        }
        if (v.band != PTM_BAND_QUIET) {
            said++;
        }
    }
    CHECK(worst_score == 0 && said == 0,
          "two hours of an ordinary street: worst %u, spoke %u times", worst_score, said);
    ptm_verdict_t v = judge(T0 + 7200 * SEC, 77);
    CHECK(v.networks == 30 && v.always_broken == 1, "thirty networks, one with a flaw (%u, %u)",
          v.networks, v.always_broken);
}

/* ---- the drill ------------------------------------------------------------ */

static void test_tamper_drill(void)
{
    /* The device plays this to itself. Three seconds of an ordinary
     * network must say nothing; then three kinds of forged frame at it
     * must be called - as far as a passing receiver may, and as an attack
     * by one that stayed. */
    pr_range_t r;
    pr_config_t c;
    memset(&c, 0, sizeof(c));
    c.scenario = PR_SCENARIO_TAMPER;
    c.seed = 0x7A3Du;
    c.intensity = 750;
    c.dwell_permil = 1000;
    pr_range_init(&r, &c);
    ptm_reset(&s_e);
    pharos_event_t ev;
    uint64_t start = 0, noted_us = 0, called_us = 0, last = 0;
    unsigned calm_worst = 0;
    while (pr_range_next(&r, &ev)) {
        if (!start) {
            start = ev.t_us;
        }
        last = ev.t_us;
        ptm_observe(&s_e, &ev.u.dot11, ev.t_us);
        ptm_verdict_t v;
        ptm_evaluate(&s_e, ev.t_us, 1000, &v);
        if (ev.t_us - start < 2900 * MS && v.score > calm_worst) {
            calm_worst = v.score;
        }
        if (!noted_us && v.score >= 40) {
            noted_us = ev.t_us;
        }
        if (!called_us && v.band == PTM_BAND_ATTACK_LIKELY) {
            called_us = ev.t_us;
        }
    }
    CHECK(calm_worst == 0, "the ordinary part of the drill is quiet (%u)", calm_worst);
    CHECK(noted_us && noted_us - start < 3500 * MS, "a finding within half a second of it starting (%u ms)",
          (unsigned)((noted_us - start) / MS));
    CHECK(called_us && called_us - start < 4500 * MS, "called inside a second and a half (%u ms)",
          (unsigned)((called_us - start) / MS));
    ptm_verdict_t v = judge(last, 1000);
    CHECK(v.families == (PTM_FAM_SWITCH | PTM_FAM_BROKEN | PTM_FAM_FLOOD) &&
          v.score == PTM_CEILING_MAX && v.accused == 1,
          "three families at one network, camped: %u, fam %02x", v.score, v.families);
    CHECK(strncmp(v.ssid, "DRILL-NET", 9) == 0 && v.channel == 6, "and it is the drill's network");
    v = judge(last, 77);
    CHECK(v.score == PTM_CEILING_PASSING && v.band == PTM_BAND_SUSPICIOUS,
          "heard in passing it is a finding, not an alarm (%u)", v.score);
    CHECK(judge(last + 61 * SEC, 1000).score == 0, "and a minute after it stops, quiet");
}

void test_tamper(void)
{
    banner("tamper: every network, judged by itself");
    test_tamper_words();
    test_tamper_switch();
    test_tamper_broken();
    test_tamper_signins();
    test_tamper_downgrade();
    test_tamper_verdict();
    test_tamper_crowded();
    test_tamper_ordinary_air();
    test_tamper_drill();
}

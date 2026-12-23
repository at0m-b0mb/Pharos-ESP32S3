#include <stdbool.h>
#include <stdint.h>

#include "pharos_flood.h"
#include "pharos_karma.h"
#include "pharos_probe.h"
#include "pharos_rival.h"
#include "test_support.h"

static void set_mac(uint8_t *d, uint8_t a, uint8_t b, uint8_t c, uint8_t e,
                    uint8_t f, uint8_t g)
{
    d[0] = a; d[1] = b; d[2] = c; d[3] = e; d[4] = f; d[5] = g;
}

static uint32_t g_lcg;
static uint32_t rnd(void)
{
    g_lcg = g_lcg * 1664525u + 1013904223u;
    return g_lcg >> 8;
}

/* ------------------------------------------------------------------ probe */

static pp_place_t place_of(const char *ssid)
{
    return pp_classify(ssid, (uint8_t)strlen(ssid));
}

/* A SHORT PLACE WORD INSIDE AN ORDINARY NAME IS NOT A PLACE. "ward" ends
 * Edward, "ford" ends Stanford, "staff" opens Staffordshire: a phone that
 * remembered a friend's hotspot was graded as naming a hospital. */
static void fix_probe_short_words(void)
{
    banner("probe: a short place word must stand as a word to count");

    static const struct { const char *ssid; pp_place_t want; } k_innocent[] = {
        { "Edward's iPhone", PP_PLACE_UNKNOWN },
        /* What a phone really calls it: a curly apostrophe, three bytes. */
        { "Edward\xE2\x80\x99s iPhone", PP_PLACE_UNKNOWN },
        { "EDWARD", PP_PLACE_UNKNOWN },
        { "Howard Family", PP_PLACE_UNKNOWN },
        { "Woodward-5G", PP_PLACE_UNKNOWN },
        { "Stanford", PP_PLACE_UNKNOWN },
        { "Oxford Rd 12", PP_PLACE_UNKNOWN },
        { "Staffordshire Arms", PP_PLACE_UNKNOWN },
        { "Scorpion", PP_PLACE_UNKNOWN },
        { "Milner-2.4", PP_PLACE_UNKNOWN },
        { "Pegasus", PP_PLACE_UNKNOWN },
        { "Casablanca", PP_PLACE_UNKNOWN },
        /* A possessive is somebody's name, in either apostrophe. */
        { "Ward's iPhone", PP_PLACE_UNKNOWN },
        { "Ward\xE2\x80\x99s iPhone", PP_PLACE_UNKNOWN },
        /* An accented letter is a letter: it does not end a word. */
        { "\xC3\x85ward", PP_PLACE_UNKNOWN },
        { "Ward\xC3\xA9n", PP_PLACE_UNKNOWN },
        /* The generic word is still read once the place word is refused. */
        { "Bradford_Guest", PP_PLACE_GENERIC },
        { "Bradford Guest", PP_PLACE_GENERIC },
        { "pretty fly for a wifi", PP_PLACE_GENERIC },
        { "guestwifi", PP_PLACE_GENERIC },
    };
    for (unsigned i = 0; i < sizeof k_innocent / sizeof k_innocent[0]; i++) {
        const pp_place_t got = place_of(k_innocent[i].ssid);
        CHECK(got == k_innocent[i].want, "\"%s\" reads %s, wanted %s",
              k_innocent[i].ssid, pp_place_name(got),
              pp_place_name(k_innocent[i].want));
    }

    /* ...AND THE PLACES ARE STILL PLACES: as a word, between punctuation,
     * squashed against a capital, and after a non-ASCII letter and a space. */
    static const struct { const char *ssid; pp_place_t want; } k_place[] = {
        { "Ward 7", PP_PLACE_HEALTHCARE },
        { "St-Mary-Hospital", PP_PLACE_HEALTHCARE },
        { "NHS Guest", PP_PLACE_HEALTHCARE },
        { "NHS-WiFi", PP_PLACE_HEALTHCARE },
        { "NHSWiFi", PP_PLACE_HEALTHCARE },
        { "Staff", PP_PLACE_WORKPLACE },
        { "StaffNet", PP_PLACE_WORKPLACE },
        { "ACME-Corp", PP_PLACE_WORKPLACE },
        { "Acme Corp Guest", PP_PLACE_WORKPLACE },
        { "Corporate-5G", PP_PLACE_WORKPLACE },
        { "Ford Sync", PP_PLACE_VEHICLE },
        { "FordPass", PP_PLACE_VEHICLE },
        { "Tesla Model 3", PP_PLACE_VEHICLE },
        { "University WiFi", PP_PLACE_EDUCATION },
        { "hotel", PP_PLACE_HOSPITALITY },
        { "LNER-WiFi", PP_PLACE_TRANSIT },
        { "Pret A Manger", PP_PLACE_RETAIL },
        { "Caf\xC3\xA9 Nero", PP_PLACE_RETAIL },
        { "KFC_Free", PP_PLACE_RETAIL },
        { "Costa", PP_PLACE_RETAIL },
        { "BTHub6-K9WQ", PP_PLACE_HOME },
        { "BTHomeHub2-XK4T", PP_PLACE_HOME },
        { "HomeWiFi", PP_PLACE_HOME },
    };
    for (unsigned i = 0; i < sizeof k_place / sizeof k_place[0]; i++) {
        const pp_place_t got = place_of(k_place[i].ssid);
        CHECK(got == k_place[i].want, "\"%s\" reads %s, wanted %s",
              k_place[i].ssid, pp_place_name(got), pp_place_name(k_place[i].want));
    }

    /* The length given is the length read: "Wards" seen four bytes long is
     * the word "Ward", and nothing past it is looked at. */
    CHECK_EQ(pp_classify("Wards", 4), PP_PLACE_HEALTHCARE);
    CHECK_EQ(pp_classify("Wards", 5), PP_PLACE_UNKNOWN);
    CHECK_EQ(pp_classify("Ward's", 5), PP_PLACE_HEALTHCARE); /* "Ward'" */

    /* What it did to a grade. One friend's hotspot, probed for five times. */
    static const struct { const char *ssid; bool revealing; } k_phone[] = {
        { "Edward's iPhone", false },
        { "Ward 7", true },
    };
    for (unsigned n = 0; n < 2; n++) {
        pp_engine_t e;
        pp_reset(&e);
        pp_probe_t p;
        memset(&p, 0, sizeof p);
        set_mac(p.addr, 0x5A, 0x11, 0x22, 0x33, 0x44, 0x55);
        p.fingerprint = 0xB53Cu;
        p.rssi = -50;
        p.ssid_len = (uint8_t)strlen(k_phone[n].ssid);
        memcpy(p.ssid, k_phone[n].ssid, p.ssid_len);
        for (unsigned i = 0; i < 5; i++) {
            p.seq = (uint16_t)(100u + i);
            p.t_us = 1000000ull + (uint64_t)i * 20000ull;
            pp_observe(&e, &p);
        }
        pp_verdict_t v;
        pp_grade_device(&e.devices[0], &v);
        const bool said = strstr(v.headline, "identifies its owner") != NULL;
        CHECK(said == k_phone[n].revealing,
              "\"%s\": narrowest %s, headline \"%s\"", k_phone[n].ssid,
              pp_place_name(v.narrowest), v.headline);
        CHECK((v.narrowest == PP_PLACE_HEALTHCARE) == k_phone[n].revealing,
              "\"%s\" graded as %s", k_phone[n].ssid, pp_place_name(v.narrowest));
    }
}

/* ------------------------------------------------------------------ karma */

static const pk_context_t k_camped = { .dwell_permil = 1000, .bus_yield_permil = 1000 };
static const pk_context_t k_hopping = { .dwell_permil = 77, .bus_yield_permil = 1000 };

static const char *const k_asked[6] = { "HomeNet_5G", "Starbucks WiFi",
                                        "Marriott_Guest", "ACME-Corp", "eduroam",
                                        "Airport Free WiFi" };

static bool karma_holds(const pk_engine_t *e, const uint8_t bssid[6])
{
    for (unsigned i = 0; i < e->n_responders; i++) {
        if (e->responders[i].in_use && memcmp(e->responders[i].bssid, bssid, 6) == 0) {
            return true;
        }
    }
    return false;
}

/* THE BAIT THAT BEACONS. It stands up a real access point for each name it
 * overhears, fifteen seconds at a time, one address throughout. Every name
 * it answered for it had announced, and that scored nought. */
static void fix_karma_bait_that_beacons(void)
{
    banner("karma: one address beaconing the names it answers for is still bait");

    pk_engine_t e;
    pk_verdict_t v;
    uint8_t bait[6], real[6];
    set_mac(bait, 0x24, 0x0A, 0xC4, 0x10, 0x20, 0x31);
    set_mac(real, 0x3C, 0x84, 0x6A, 0x01, 0x02, 0x03);

    pk_reset(&e);
    uint64_t t = 1000000ull;
    for (unsigned k = 0; k < 6; k++) {
        const char *n = k_asked[k];
        const uint8_t l = (uint8_t)strlen(n);
        pk_observe_probe(&e, n, l, t); /* a phone asks; the bait hears it */
        t += 120000ull;
        for (unsigned i = 0; i < 150; i++) { /* 15 s at ten beacons a second */
            pk_observe_beacon(&e, bait, n, l, -45, 6, t);
            if (i == 0 || i == 40) {
                pk_observe_probe(&e, n, l, t);
                pk_observe_response(&e, bait, n, l, -45, 6, t + 3000ull);
            }
            if (i % 10u == 0) {
                pk_observe_beacon(&e, real, "Neighbour", 9, -70, 6, t);
            }
            t += 100000ull;
        }
        if (k == 1) {
            /* Two names so far: that much is an access point being renamed. */
            pk_evaluate(&e, &k_camped, &v);
            CHECK(v.score < 45, "two names from one address is not yet bait (%u)",
                  v.score);
            CHECK(!(v.notes & PK_NOTE_PARADE), "and is not called a parade");
        }
    }
    pk_evaluate(&e, &k_camped, &v);
    CHECK_EQ(v.band, PK_BAND_KARMA_LIKELY);
    CHECK(memcmp(v.suspect, bait, 6) == 0, "the bait is the suspect");
    CHECK(v.notes & PK_NOTE_PARADE, "said to be one address with several names");
    CHECK_EQ(v.paraded, 6);
    CHECK_EQ(v.answered_ssids, 6);
    CHECK(!(v.notes & PK_NOTE_MULTI_SSID), "not excused as a multi-network deployment");
    CHECK(strstr(v.headline, "never announces") == NULL,
          "the headline does not say it never announced them: \"%s\"", v.headline);
    CHECK(v.score <= v.ceiling, "within the ceiling");

    /* Overheard while hopping it is a finding to camp on, not an alarm. */
    pk_verdict_t vh;
    pk_evaluate(&e, &k_hopping, &vh);
    CHECK(vh.band < PK_BAND_KARMA_LIKELY, "hopping does not alarm (%s)",
          pk_band_name(vh.band));
    CHECK(vh.score >= 45, "but it is a finding (%u)", vh.score);
    CHECK(strstr(pk_advice(&vh), "never announced") == NULL,
          "advice does not claim it never announced: \"%s\"", pk_advice(&vh));

    /* INNOCENT 1: a real multi-network access point - four names, four
     * addresses, every one beaconed and answered. */
    pk_reset(&e);
    static const char *const carried[4] = { "Acme-Staff", "Acme-Guest", "Acme-IoT",
                                            "Acme-Voice" };
    t = 1000000ull;
    for (unsigned round = 0; round < 60; round++) {
        for (unsigned i = 0; i < 4; i++) {
            uint8_t b[6];
            set_mac(b, 0xAC, 0x11, 0x22, 0x00, 0x00, (uint8_t)(0x10 + i));
            const uint8_t l = (uint8_t)strlen(carried[i]);
            pk_observe_beacon(&e, b, carried[i], l, -50, 6, t);
            if (round % 10u == 5u) {
                pk_observe_probe(&e, carried[i], l, t);
                pk_observe_response(&e, b, carried[i], l, -50, 6, t + 2000ull);
            }
        }
        t += 100000ull;
    }
    pk_evaluate(&e, &k_camped, &v);
    CHECK_EQ(v.score, 0);
    CHECK_EQ(v.band, PK_BAND_NORMAL);
    CHECK(!(v.notes & PK_NOTE_PARADE), "four names on four addresses is a deployment");

    /* INNOCENT 2: an access point renamed while we listened. Two names on
     * one address, both announced, both answered. */
    pk_reset(&e);
    uint8_t ap[6];
    set_mac(ap, 0xAC, 0x11, 0x22, 0x00, 0x00, 0x40);
    t = 1000000ull;
    for (unsigned i = 0; i < 200; i++) {
        const char *n = i < 100 ? "Cafe" : "Cafe Guest";
        const uint8_t l = (uint8_t)strlen(n);
        pk_observe_beacon(&e, ap, n, l, -50, 6, t);
        if (i % 25u == 3u) {
            pk_observe_probe(&e, n, l, t);
            pk_observe_response(&e, ap, n, l, -50, 6, t + 2000ull);
        }
        t += 100000ull;
    }
    pk_evaluate(&e, &k_camped, &v);
    CHECK_EQ(v.score, 0);
    CHECK_EQ(v.unannounced, 0);
    CHECK(!(v.notes & PK_NOTE_PARADE), "a rename is not a parade");

    /* INNOCENT 3: a hidden network answering for its own name. Its beacons
     * carry no name at all, so they are no part of any count. */
    pk_reset(&e);
    t = 1000000ull;
    for (unsigned i = 0; i < 200; i++) {
        pk_observe_beacon(&e, ap, NULL, 0, -50, 6, t);
        if (i % 25u == 3u) {
            pk_observe_probe(&e, "Hidden-Home", 11, t);
            pk_observe_response(&e, ap, "Hidden-Home", 11, -50, 6, t + 2000ull);
        }
        t += 100000ull;
    }
    pk_evaluate(&e, &k_camped, &v);
    CHECK(v.score <= 44, "a hidden network stays under the finding line (%u)", v.score);
    CHECK(!(v.notes & PK_NOTE_PARADE), "and wore no names");
}

static void karma_honest_answer(pk_engine_t *e, unsigned i, uint64_t t)
{
    uint8_t b[6];
    char n[16];
    set_mac(b, 0x3C, 0x84, 0x6A, 0x00, 0x10, (uint8_t)i);
    snprintf(n, sizeof n, "Flat-%02u", i);
    for (unsigned k = 0; k < 5; k++) {
        pk_observe_beacon(e, b, n, (uint8_t)strlen(n), -70, 6, t);
    }
    pk_observe_probe(e, NULL, 0, t); /* a phone's scan: each answers for itself */
    pk_observe_response(e, b, n, (uint8_t)strlen(n), -70, 6, t + 2000ull);
}

static void karma_bait_round(pk_engine_t *e, const uint8_t bait[6], uint64_t *t)
{
    for (unsigned k = 0; k < 6; k++) {
        const uint8_t l = (uint8_t)strlen(k_asked[k]);
        pk_observe_probe(e, k_asked[k], l, *t);
        pk_observe_response(e, bait, k_asked[k], l, -40, 6, *t + 4000ull);
        *t += 300000ull;
    }
}

/* ONE ADDRESS FOR EVERY NAME, reproduced 2026-12-22. Each radio is graded
 * on its own, so a bait that answers each name from a different address
 * was six radios that had each answered once: nothing. */
static void karma_fringe(uint8_t b[6], unsigned k)
{
    set_mac(b, 0x02, 0x13, 0x37, 0xA5, 0x00, (uint8_t)(k + 1u));
}

static void karma_bait_spread(pk_engine_t *e, unsigned n, uint64_t *t)
{
    for (unsigned k = 0; k < n; k++) {
        uint8_t b[6];
        karma_fringe(b, k);
        const uint8_t l = (uint8_t)strlen(k_asked[k]);
        pk_observe_probe(e, k_asked[k], l, *t);
        pk_observe_response(e, b, k_asked[k], l, -40, 6, *t + 4000ull);
        *t += 300000ull;
    }
}

static void fix_karma_an_address_for_every_name(void)
{
    banner("karma: a bait that answers each name from its own address");
    pk_engine_t e;
    pk_verdict_t v;
    uint64_t t = 1000000ull;

    pk_reset(&e);
    for (unsigned r = 0; r < 3; r++) {
        karma_bait_spread(&e, 6, &t);
    }
    pk_evaluate(&e, &k_camped, &v);
    CHECK(v.band == PK_BAND_KARMA_LIKELY && v.lone_radios == 6,
          "six names, six addresses, none of them announcing: %s %u (%u radios)",
          pk_band_name(v.band), v.score, v.lone_radios);
    CHECK((v.families & (PK_FAM_BREADTH | PK_FAM_ABSENCE | PK_FAM_ECHO)) ==
              (PK_FAM_BREADTH | PK_FAM_ABSENCE | PK_FAM_ECHO) &&
              v.score <= v.raw_score && v.score <= v.ceiling,
          "for the reasons one radio would be: families 0x%02x, %u of %u (raw %u)", v.families,
          v.score, v.ceiling, v.raw_score);
    CHECK(strstr(v.headline, "Several radios") != NULL, "and says so: \"%s\"", v.headline);

    /* Under the ordinary ceiling, like any other claim of "never
     * announced". */
    {
        const pk_context_t part = { .dwell_permil = 600, .bus_yield_permil = 1000 };
        pk_evaluate(&e, &part, &v);
        CHECK(v.score == pk_ceiling(&part) && v.raw_score > v.score,
              "listening six tenths of the time: %u of %u (raw %u)", v.score, v.ceiling,
              v.raw_score);
    }

    /* Hopping, it is a reason to stay and listen, not an alarm. */
    pk_evaluate(&e, &k_hopping, &v);
    CHECK(v.score <= 44 && pk_worth_camping(&v), "heard in passing: %u, worth camping %d",
          v.score, (int)pk_worth_camping(&v));

    /* THE TWINS. Two such radios are two radios. */
    pk_reset(&e);
    t = 1000000ull;
    karma_bait_spread(&e, 2, &t);
    pk_evaluate(&e, &k_camped, &v);
    CHECK(v.score <= 44 && v.lone_radios == 0, "two of them: %u (%u radios)", v.score,
          v.lone_radios);

    /* Three far access points on three channels are not one transmitter,
     * and standing on one channel says nothing about the other two. */
    pk_reset(&e);
    t = 1000000ull;
    for (unsigned k = 0; k < 3; k++) {
        uint8_t b[6];
        karma_fringe(b, k);
        const uint8_t l = (uint8_t)strlen(k_asked[k]);
        pk_observe_probe(&e, k_asked[k], l, t);
        pk_observe_response(&e, b, k_asked[k], l, -80, (uint8_t)(1u + 5u * k), t + 4000ull);
        t += 300000ull;
    }
    pk_evaluate(&e, &k_camped, &v);
    CHECK(v.score <= 44 && v.lone_radios == 0, "three of them on three channels: %u (%u radios)",
          v.score, v.lone_radios);

    /* Three access points too far away for their beacons to have been heard
     * yet, each asked for by its own client... */
    pk_reset(&e);
    t = 1000000ull;
    karma_bait_spread(&e, 3, &t);
    pk_evaluate(&e, &k_camped, &v);
    CHECK(v.lone_radios == 3, "the premise: three unheard radios, three names (%u)",
          v.lone_radios);
    /* ...are access points as soon as they are heard announcing. */
    for (unsigned k = 0; k < 3; k++) {
        uint8_t b[6];
        karma_fringe(b, k);
        pk_observe_beacon(&e, b, k_asked[k], (uint8_t)strlen(k_asked[k]), -80, 6, t);
    }
    pk_evaluate(&e, &k_camped, &v);
    CHECK(v.score == 0 && v.lone_radios == 0, "once their beacons are heard: %u (%u radios)",
          v.score, v.lone_radios);

    /* The satellites of one home answering for its one name. */
    pk_reset(&e);
    t = 1000000ull;
    uint8_t home[6];
    set_mac(home, 0x3C, 0x84, 0x6A, 0x00, 0x20, 0x01);
    for (unsigned i = 0; i < 20; i++) {
        pk_observe_beacon(&e, home, "HomeNet_5G", 10, -50, 6, t);
    }
    for (unsigned k = 0; k < 5; k++) {
        uint8_t b[6];
        karma_fringe(b, k);
        pk_observe_probe(&e, "HomeNet_5G", 10, t);
        pk_observe_response(&e, b, "HomeNet_5G", 10, -85, 6, t + 4000ull);
        t += 300000ull;
    }
    pk_evaluate(&e, &k_camped, &v);
    CHECK(v.score <= 44 && v.lone_radios == 0, "five satellites of one home: %u (%u radios)",
          v.score, v.lone_radios);

    /* Printers and televisions answering to the one name they all share. */
    pk_reset(&e);
    t = 1000000ull;
    for (unsigned k = 0; k < 5; k++) {
        uint8_t b[6];
        karma_fringe(b, k);
        pk_observe_probe(&e, "DIRECT-", 7, t);
        pk_observe_response(&e, b, "DIRECT-", 7, -60, 6, t + 4000ull);
        t += 300000ull;
    }
    pk_evaluate(&e, &k_camped, &v);
    CHECK(v.score <= 44 && v.lone_radios == 0, "five devices, one shared name: %u (%u radios)",
          v.score, v.lone_radios);

    /* Far access points answering a phone's scan: nobody asked for them by
     * name, so nothing was echoed. */
    pk_reset(&e);
    t = 1000000ull;
    for (unsigned k = 0; k < 6; k++) {
        uint8_t b[6];
        karma_fringe(b, k);
        pk_observe_probe(&e, NULL, 0, t);
        pk_observe_response(&e, b, k_asked[k], (uint8_t)strlen(k_asked[k]), -85, 6,
                            t + 4000ull);
        t += 300000ull;
    }
    pk_evaluate(&e, &k_camped, &v);
    CHECK(v.score <= 44 && v.lone_radios == 0, "six far radios answering a scan: %u (%u radios)",
          v.score, v.lone_radios);

    /* And one radio answering to everything is still said to be one. */
    pk_reset(&e);
    t = 1000000ull;
    uint8_t bait[6];
    set_mac(bait, 0x00, 0x13, 0x37, 0xA5, 0x00, 0x77);
    karma_bait_round(&e, bait, &t);
    pk_evaluate(&e, &k_camped, &v);
    CHECK(v.band == PK_BAND_KARMA_LIKELY && v.lone_radios == 0 &&
              memcmp(v.suspect, bait, 6) == 0,
          "one radio, six names: %s %u (%u radios)", pk_band_name(v.band), v.score,
          v.lone_radios);
    /* Even beside three others: the stronger case is the one that is made. */
    for (unsigned k = 0; k < 3; k++) {
        uint8_t b[6];
        static const char *const k_more[3] = { "Hotel Lobby", "Gym-Members", "Conference" };
        karma_fringe(b, k);
        const uint8_t l = (uint8_t)strlen(k_more[k]);
        pk_observe_probe(&e, k_more[k], l, t);
        pk_observe_response(&e, b, k_more[k], l, -60, 6, t + 4000ull);
        t += 300000ull;
    }
    pk_evaluate(&e, &k_camped, &v);
    CHECK(v.lone_radios == 0 && memcmp(v.suspect, bait, 6) == 0 && v.score >= 90,
          "that radio beside three others: %u, %u radios", v.score, v.lone_radios);

    /* The one named is the loudest of them: it is the one to walk to. */
    pk_reset(&e);
    t = 1000000ull;
    {
        static const int8_t k_level[3] = { -70, -40, -60 };
        uint8_t loud[6];
        karma_fringe(loud, 1);
        for (unsigned k = 0; k < 3; k++) {
            uint8_t b[6];
            karma_fringe(b, k);
            const uint8_t l = (uint8_t)strlen(k_asked[k]);
            pk_observe_probe(&e, k_asked[k], l, t);
            pk_observe_response(&e, b, k_asked[k], l, k_level[k], 6, t + 4000ull);
            t += 300000ull;
        }
        pk_evaluate(&e, &k_camped, &v);
        CHECK(v.lone_radios == 3 && memcmp(v.suspect, loud, 6) == 0,
              "three at -70, -40 and -60: the suspect is ..:%02X (%u radios)", v.suspect[5],
              v.lone_radios);
    }

    /* A satellite's "answers for a name another radio announces" may pass
     * the hopping ceiling. Several radios taken as one may not borrow it. */
    pk_reset(&e);
    t = 1000000ull;
    for (unsigned i = 0; i < 20; i++) {
        pk_observe_beacon(&e, home, "HomeNet_5G", 10, -50, 6, t);
    }
    {
        uint8_t sat[6];
        set_mac(sat, 0x3C, 0x84, 0x6A, 0x00, 0x20, 0x02);
        pk_observe_probe(&e, "HomeNet_5G", 10, t);
        pk_observe_response(&e, sat, "HomeNet_5G", 10, -85, 6, t + 4000ull);
        t += 300000ull;
    }
    for (unsigned k = 0; k < 3; k++) {
        uint8_t b[6];
        karma_fringe(b, k);
        const uint8_t l = (uint8_t)strlen(k_asked[k + 1u]);
        pk_observe_probe(&e, k_asked[k + 1u], l, t);
        pk_observe_response(&e, b, k_asked[k + 1u], l, -60, 6, t + 4000ull);
        t += 300000ull;
    }
    pk_evaluate(&e, &k_hopping, &v);
    CHECK(v.lone_radios == 3 && v.ceiling == pk_ceiling(&k_hopping) && v.score <= 44,
          "a satellite and three lone radios, hopping: %u of %u (%u radios)", v.score,
          v.ceiling, v.lone_radios);
}

/* THE HIDDEN HALF OF A NETWORK, reproduced 2026-12-22. An access point
 * whose name is switched off sends beacons with no name in them and answers
 * when a client asks for it by name: "answers for a name it never
 * announces", right after being asked, and - where another radio of the
 * same network does announce it - "a name somebody else announces". 68. */
static void karma_hidden(pk_engine_t *e, const uint8_t ap[6], const char *const *names,
                         unsigned n_names, bool zeros, uint64_t *t)
{
    static const char k_zeros[11] = { 0 };
    for (unsigned i = 0; i < 200; i++) {
        pk_observe_beacon(e, ap, zeros ? k_zeros : NULL, zeros ? 11 : 0, -50, 6, *t);
        if (i % 25u == 3u) {
            const char *n = names[(i / 25u) % n_names];
            pk_observe_probe(e, n, (uint8_t)strlen(n), *t);
            pk_observe_response(e, ap, n, (uint8_t)strlen(n), -50, 6, *t + 2000ull);
        }
        *t += 100000ull;
    }
}

static void fix_karma_hidden_sibling(void)
{
    banner("karma: the hidden half of a network is not a bait radio");
    pk_engine_t e;
    pk_verdict_t v;
    uint8_t shown[6], hidden[6];
    set_mac(shown, 0xAC, 0x11, 0x22, 0x00, 0x00, 0x40);
    set_mac(hidden, 0xAC, 0x11, 0x22, 0x00, 0x00, 0x41);
    static const char *const k_one[1] = { "Office" };

    for (unsigned zeros = 0; zeros < 2; zeros++) {
        pk_reset(&e);
        uint64_t t = 1000000ull;
        for (unsigned i = 0; i < 50; i++) {
            pk_observe_beacon(&e, shown, "Office", 6, -50, 6, t);
        }
        karma_hidden(&e, hidden, k_one, 1, zeros != 0, &t);
        pk_evaluate(&e, &k_camped, &v);
        CHECK(v.score < 45 && (v.notes & PK_NOTE_HIDDEN),
              "a nameless radio answering for the name its sibling announces (%s): %s %u",
              zeros ? "name sent as zeros" : "name left out", pk_band_name(v.band), v.score);
        CHECK(!(v.families & (PK_FAM_ABSENCE | PK_FAM_ECHO)),
              "not for being hidden or for answering when asked: families 0x%02x", v.families);
        CHECK(strstr(v.headline, "nameless") != NULL, "and is described: \"%s\"", v.headline);

        /* A bait radio in the same room is not hidden behind it. */
        uint8_t bait[6];
        set_mac(bait, 0x00, 0x13, 0x37, 0xA5, 0x00, 0x77);
        karma_bait_round(&e, bait, &t);
        pk_evaluate(&e, &k_camped, &v);
        CHECK(v.band == PK_BAND_KARMA_LIKELY && !(v.notes & PK_NOTE_HIDDEN) &&
                  memcmp(v.suspect, bait, 6) == 0,
              "with a bait radio beside it: %s %u (notes 0x%02x)", pk_band_name(v.band),
              v.score, v.notes);
    }

    /* On its own it is nothing at all. */
    pk_reset(&e);
    uint64_t t = 1000000ull;
    karma_hidden(&e, hidden, k_one, 1, false, &t);
    pk_evaluate(&e, &k_camped, &v);
    CHECK(v.score < 20, "a hidden network alone: %s %u", pk_band_name(v.band), v.score);

    /* THE TWIN. A hidden network has ONE name. A nameless radio that
     * answers to whatever is asked is the attack with its name switched
     * off. */
    pk_reset(&e);
    t = 1000000ull;
    karma_hidden(&e, hidden, k_asked, 6, false, &t);
    pk_evaluate(&e, &k_camped, &v);
    CHECK(v.band == PK_BAND_KARMA_LIKELY && !(v.notes & PK_NOTE_HIDDEN),
          "a nameless radio answering to six names: %s %u", pk_band_name(v.band), v.score);
    pk_reset(&e);
    t = 1000000ull;
    karma_hidden(&e, hidden, k_asked, 2, false, &t);
    pk_evaluate(&e, &k_camped, &v);
    CHECK(v.score >= 45 && !(v.notes & PK_NOTE_HIDDEN), "and to two: %s %u",
          pk_band_name(v.band), v.score);
}

/* SIXTEEN ACCESS POINTS THAT HAVE EACH ANSWERED ONE PROBE filled the table
 * for good, and the radio answering to everything was turned away. */
static void fix_karma_full_table_of_answerers(void)
{
    banner("karma: a table full of honest answerers still admits the bait radio");

    uint8_t bait[6];
    set_mac(bait, 0x00, 0x13, 0x37, 0xA5, 0x00, 0x01);
    static const unsigned k_honest[] = { 15, 16, 30 };
    for (unsigned n = 0; n < 3; n++) {
        pk_engine_t e;
        pk_verdict_t v;
        pk_reset(&e);
        uint64_t t = 1000000ull;
        for (unsigned i = 0; i < k_honest[n]; i++) {
            karma_honest_answer(&e, i, t);
            t += 50000ull;
        }
        for (unsigned round = 0; round < 3; round++) {
            karma_bait_round(&e, bait, &t);
        }
        pk_evaluate(&e, &k_camped, &v);
        CHECK(karma_holds(&e, bait), "%u honest answerers: the bait has a row",
              k_honest[n]);
        CHECK(v.band == PK_BAND_KARMA_LIKELY && memcmp(v.suspect, bait, 6) == 0,
              "%u honest answerers: %s %u", k_honest[n], pk_band_name(v.band),
              v.score);
    }

    /* THE ROW WITH THE MOST AGAINST IT IS NEVER THE ONE GIVEN UP. The bait
     * is in the table with its evidence; forty more access points answer,
     * over and over, each needing a row. */
    {
        pk_engine_t e;
        pk_verdict_t v;
        pk_reset(&e);
        uint64_t t = 1000000ull;
        for (unsigned i = 0; i < 16; i++) {
            karma_honest_answer(&e, i, t);
            t += 50000ull;
        }
        karma_bait_round(&e, bait, &t);
        unsigned lost = 0, low = 100;
        for (unsigned round = 0; round < 5; round++) {
            for (unsigned i = 0; i < 40; i++) {
                karma_honest_answer(&e, i, t);
                t += 50000ull;
                if (!karma_holds(&e, bait)) {
                    lost++;
                }
                pk_evaluate(&e, &k_camped, &v);
                if (v.score < low) {
                    low = v.score;
                }
            }
        }
        CHECK(lost == 0, "the suspect's row was given up %u times", lost);
        CHECK(low >= 70, "and its finding never dropped (lowest %u)", low);
        CHECK(memcmp(v.suspect, bait, 6) == 0, "it is still the suspect");
    }

    /* INNOCENT: the same forty access points and no bait. Rows change hands
     * all the time now; that must not make an honest access point a finding. */
    {
        pk_engine_t e;
        pk_verdict_t v;
        pk_reset(&e);
        uint64_t t = 1000000ull;
        unsigned high = 0;
        for (unsigned round = 0; round < 8; round++) {
            for (unsigned i = 0; i < 40; i++) {
                karma_honest_answer(&e, i, t);
                t += 50000ull;
                pk_evaluate(&e, &k_camped, &v);
                if (v.score > high) {
                    high = v.score;
                }
            }
        }
        CHECK(high < 45, "forty honest answerers stay under the finding line (%u)",
              high);
    }
}

/* ----------------------------------------------------------------- mirage */

/* The engine driven as the lens drives it: every beacon noted against the
 * counting window, a judgement four times a second, the window rolled when
 * it is due. */
typedef struct {
    pf_engine_t e;
    pf_window_t w;
    pf_verdict_t v;
    uint16_t dwell;
} mirage_t;

static mirage_t g_m; /* too large for the stack on some hosts */

static void mirage_begin(uint16_t dwell)
{
    pf_reset(&g_m.e);
    pf_turn_begin(&g_m.e);
    memset(&g_m.w, 0, sizeof g_m.w);
    memset(&g_m.v, 0, sizeof g_m.v);
    g_m.dwell = dwell;
}

static void mirage_beacon(const uint8_t b[6], const char *n, uint8_t ies, uint64_t t)
{
    const uint32_t before = pf_new_names(&g_m.e);
    pf_observe_ies(&g_m.e, b, n, (uint8_t)strlen(n), ies, t);
    pf_window_note(&g_m.w, 6, pf_new_names(&g_m.e) != before, t);
}

static void mirage_judge(uint64_t now)
{
    if (!g_m.w.start_us) {
        g_m.w.start_us = now;
    }
    if (pf_window_due(&g_m.w, now, g_m.v.score >= 45u)) {
        pf_turn_begin(&g_m.e);
        pf_window_roll(&g_m.w, now);
    }
    const pf_context_t ctx = { .dwell_permil = g_m.dwell, .bus_yield_permil = 1000,
                               .window_ms = 12000, .now_us = now };
    pf_evaluate(&g_m.e, &ctx, &g_m.v);
}

/* Is the receiver on the flood's channel at this millisecond? Camped:
 * always. Hopping thirteen channels: one 350 ms dwell in every 4.55 s. */
static bool mirage_tuned(bool hop, unsigned ms)
{
    return !hop || (ms % 4550u) < 350u;
}

typedef struct {
    unsigned peak;       /* highest score while the flood ran            */
    unsigned low_late;   /* lowest from 40 s into the flood to its end   */
    unsigned after;      /* score a minute after it stopped              */
    bool no_names;       /* "No network names in view" was ever shown    */
    pf_verdict_t late;   /* the verdict two minutes into the flood       */
} mirage_out_t;

/* Three real routers throughout; from `quiet_s`, a fixed list of sixty
 * names, each sent every 100 ms from one block of addresses whose first
 * five bytes are redrawn every second - what the common tool sends - for
 * `flood_s`; then another minute of the routers alone. */
static void mirage_fixed_list(unsigned quiet_s, unsigned flood_s, bool hop,
                              mirage_out_t *o)
{
    memset(o, 0, sizeof *o);
    o->low_late = 100;
    mirage_begin(hop ? 77 : 1000);
    uint8_t base[5] = { 0x00, 0x1D, 0x7E, 0x55, 0x66 };
    const unsigned end_s = quiet_s + flood_s + 60u;
    for (unsigned ms = 0; ms < end_s * 1000u; ms += 10u) {
        const uint64_t t = 1000000ull + (uint64_t)ms * 1000ull;
        const bool flooding = ms >= quiet_s * 1000u && ms < (quiet_s + flood_s) * 1000u;
        const bool tuned = mirage_tuned(hop, ms);
        if (tuned && ms % 100u == 0) {
            for (unsigned r = 0; r < 3; r++) {
                uint8_t b[6];
                char n[12];
                set_mac(b, 0x3C, 0x84, 0x6A, 0x01, 0x02, (uint8_t)r);
                snprintf(n, sizeof n, "Home-%u", r);
                mirage_beacon(b, n, 15, t + r);
            }
        }
        if (flooding) {
            if (ms % 1000u == 0) {
                base[3] = (uint8_t)(ms / 1000u * 37u);
                base[4] = (uint8_t)(ms / 1000u * 91u);
            }
            if (tuned && ms % 100u == 0) {
                for (unsigned i = 0; i < 60; i++) {
                    uint8_t b[6];
                    char n[20];
                    memcpy(b, base, 5);
                    b[5] = (uint8_t)i;
                    snprintf(n, sizeof n, "FREE WIFI %02u", i);
                    mirage_beacon(b, n, 4, t + 10u + i);
                }
            }
        }
        if (ms % 250u == 0) {
            mirage_judge(t);
            if (strcmp(g_m.v.headline, "No network names in view") == 0) {
                o->no_names = true;
            }
            if (flooding) {
                const unsigned fs = ms / 1000u - quiet_s;
                if (g_m.v.score > o->peak) o->peak = g_m.v.score;
                if (fs >= 40u && g_m.v.score < o->low_late) o->low_late = g_m.v.score;
                if (fs == 120u && ms % 1000u == 0) o->late = g_m.v;
            }
        }
    }
    o->after = g_m.v.score;
}

static void fix_mirage_fixed_list(void)
{
    banner("mirage: a fixed list of fake names is still a finding after it stops being new");
    mirage_out_t o;

    /* A learned room, then five minutes of it, camped on its channel. */
    mirage_fixed_list(61, 300, false, &o);
    CHECK(o.low_late >= 45, "camped: a finding for as long as it ran (lowest %u)",
          o.low_late);
    CHECK(o.late.band >= PF_BAND_SUSPICIOUS, "two minutes in: %s %u",
          pf_band_name(o.late.band), o.late.score);
    CHECK(o.late.notes & PF_NOTE_STANDING, "read off the names still on the air");
    CHECK((o.late.families & (PF_FAM_SYNTHETIC | PF_FAM_POVERTY)) ==
              (PF_FAM_SYNTHETIC | PF_FAM_POVERTY),
          "by their addresses and their bare beacons (families 0x%x)", o.late.families);
    CHECK(o.late.standing_names >= 55 && o.late.live_names <= 64,
          "%u of %u live names", o.late.standing_names, o.late.live_names);
    CHECK(strstr(o.late.headline, "churning") == NULL,
          "and not described as churning: \"%s\"", o.late.headline);
    CHECK(strstr(pf_advice(&o.late), "appearing and vanishing") == NULL,
          "nor the advice: \"%s\"", pf_advice(&o.late));
    CHECK(o.late.standing_last_us != 0, "with a time it was last heard");
    CHECK(!o.no_names, "sixty-three names in view was never \"no names in view\"");
    CHECK(o.after < 20, "and it is let go once it stops (%u a minute later)", o.after);

    /* Overheard while hopping thirteen channels. */
    mirage_fixed_list(61, 300, true, &o);
    CHECK(o.low_late >= 45, "hopping: still a finding throughout (lowest %u)",
          o.low_late);
    CHECK(o.peak < 70, "and not an alarm from a thirteenth of the air (%u)", o.peak);
    CHECK(!o.no_names, "hopping: never \"no names in view\"");

    /* Switched on while it is already running: nothing was ever new. */
    mirage_fixed_list(0, 300, false, &o);
    CHECK(o.low_late >= 45, "switched on mid-flood: a finding (lowest %u)", o.low_late);
    CHECK(!o.no_names, "switched on mid-flood: never \"no names in view\"");
}

/* A place with many real networks, played the same way. `kind` picks the
 * place; returns the highest score after the first minute, and through
 * `standing` how many judgements read the table as a standing list. */
enum { PLACE_FLATS, PLACE_MESH, PLACE_VENUE, PLACE_FEW_BARE, PLACE_OLD_KIT };

static unsigned mirage_place(int kind, bool hop, unsigned *standing, bool *no_names)
{
    unsigned high = 0;
    *standing = 0;
    *no_names = false;
    mirage_begin(hop ? 77 : 1000);
    for (unsigned ms = 0; ms < 300000u; ms += 10u) {
        const uint64_t t = 1000000ull + (uint64_t)ms * 1000ull;
        if (mirage_tuned(hop, ms) && ms % 100u == 0) {
            uint8_t b[6];
            char n[24];
            switch (kind) {
            case PLACE_FLATS:
                /* Forty households, forty makers' routers, fully dressed. */
                for (unsigned i = 0; i < 40; i++) {
                    set_mac(b, (uint8_t)(0x10 + i * 4u), (uint8_t)(0x3C + i),
                            (uint8_t)(0x84 ^ i), (uint8_t)(i * 7u), (uint8_t)(i * 13u),
                            (uint8_t)(i * 29u));
                    snprintf(n, sizeof n, "Flat-%02u-WiFi", i);
                    mirage_beacon(b, n, (uint8_t)(12u + i % 7u), t + i);
                }
                break;
            case PLACE_MESH:
                /* Ten homes on mesh kits: each node's guest network is on
                 * the node's address with the locally administered bit set. */
                for (unsigned i = 0; i < 10; i++) {
                    for (unsigned node = 0; node < 3; node++) {
                        set_mac(b, 0x60, 0x32, 0xB1, (uint8_t)i, 0x40, (uint8_t)node);
                        snprintf(n, sizeof n, "Mesh-%02u", i);
                        mirage_beacon(b, n, 16, t + i * 8u + node);
                        b[0] |= 0x02u;
                        snprintf(n, sizeof n, "Mesh-%02u-Guest", i);
                        mirage_beacon(b, n, 14, t + i * 8u + node + 4u);
                    }
                }
                break;
            case PLACE_VENUE:
                /* One vendor, twelve access points, four networks each, all
                 * forty-eight addresses consecutive, plus a kiosk name per
                 * access point so the names are many as well. */
                for (unsigned ap = 0; ap < 12; ap++) {
                    static const char *const k_net[4] = { "Venue-Guest", "Venue-Staff",
                                                          "Venue-POS", "Kiosk" };
                    for (unsigned net = 0; net < 4; net++) {
                        set_mac(b, 0x70, 0x3A, 0x0E, 0xC0, 0x10, (uint8_t)(ap * 4u + net));
                        if (net == 3) {
                            snprintf(n, sizeof n, "Kiosk-%02u", ap);
                        } else {
                            snprintf(n, sizeof n, "%s", k_net[net]);
                        }
                        mirage_beacon(b, n, 17, t + ap * 4u + net);
                    }
                }
                break;
            case PLACE_FEW_BARE:
                /* Twenty ordinary networks and five gadgets in set-up mode:
                 * bare beacons from locally administered addresses, and too
                 * few of them to be a list. */
                for (unsigned i = 0; i < 20; i++) {
                    set_mac(b, (uint8_t)(0x10 + i * 4u), 0x22, 0x33, (uint8_t)i, 0x01, 0x02);
                    snprintf(n, sizeof n, "Shop-%02u", i);
                    mirage_beacon(b, n, 14, t + i);
                }
                for (unsigned i = 0; i < 5; i++) {
                    set_mac(b, 0x5E, 0xCF, 0x7F, (uint8_t)(i * 31u), 0x44, (uint8_t)(i * 3u));
                    snprintf(n, sizeof n, "Plug-setup-%02u", i);
                    mirage_beacon(b, n, 5, t + 30u + i);
                }
                break;
            default:
                /* Twelve very old access points, unrelated makers, five
                 * elements each: bare, but every address is its maker's. */
                for (unsigned i = 0; i < 12; i++) {
                    set_mac(b, (uint8_t)(0x10 + i * 4u), (uint8_t)(0x90 + i), 0x4C,
                            (uint8_t)(i * 17u), 0x20, (uint8_t)(i * 5u));
                    snprintf(n, sizeof n, "linksys-%02u", i);
                    mirage_beacon(b, n, 5, t + i);
                }
                break;
            }
        }
        if (ms % 250u == 0) {
            mirage_judge(t);
            if (strcmp(g_m.v.headline, "No network names in view") == 0) {
                *no_names = true;
            }
            if (g_m.v.notes & PF_NOTE_STANDING) (*standing)++;
            if (ms >= 60000u && g_m.v.score > high) high = g_m.v.score;
        }
    }
    return high;
}

static void fix_mirage_dense_places_stay_quiet(void)
{
    banner("mirage: a dense honest place is not a standing list of fakes");
    static const struct { int kind; const char *what; } k[] = {
        { PLACE_FLATS, "forty households" },
        { PLACE_MESH, "ten mesh homes on locally administered addresses" },
        { PLACE_VENUE, "one vendor's venue on consecutive addresses" },
        { PLACE_FEW_BARE, "five bare gadgets among twenty networks" },
        { PLACE_OLD_KIT, "twelve bare beacons on their makers' addresses" },
    };
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
        for (unsigned hop = 0; hop < 2; hop++) {
            unsigned standing = 0;
            bool no_names = false;
            const unsigned high = mirage_place(k[i].kind, hop != 0, &standing, &no_names);
            CHECK(high < 45, "%s, %s: highest %u", k[i].what,
                  hop ? "hopping" : "camped", high);
            CHECK(standing == 0, "%s, %s: read as a standing list %u times",
                  k[i].what, hop ? "hopping" : "camped", standing);
            /* A table with names in it is never an empty sky. */
            CHECK(!no_names, "%s, %s: said \"no names in view\"", k[i].what,
                  hop ? "hopping" : "camped");
        }
    }
}

/* ==== MORE NAMES THAN THE TABLE HOLDS, reproduced 2026-12-22 =============
 *
 * The table holds 128 names and gives up the one heard longest ago. In a
 * city centre, or a block of flats with a view, a hopping receiver hears
 * three hundred: by the time it comes back round to channel 1 the names it
 * met there have been pushed out by the other twelve channels', and every
 * one of them is "new" again - on every lap, for ever. New names by the
 * hundred a minute, each heard two or three times before it is pushed out
 * again: volume and churn, two families, SUSPICIOUS for as long as the
 * device stays in that street. */
static void city_name(unsigned i, uint8_t b[6], char name[24])
{
    /* Forty makers' prefixes, every address one a maker issued. */
    b[0] = (uint8_t)(0x10u + 4u * (i % 40u));
    b[1] = (uint8_t)(0x30u + (i % 40u));
    b[2] = 0x5c;
    b[3] = (uint8_t)(i >> 8);
    b[4] = (uint8_t)i;
    b[5] = 0x01;
    snprintf(name, 24, "Flat-%u-wifi", i);
}

/* `names` honest networks spread over thirteen channels, each beaconing ten
 * times a second in a full beacon, heard (four beacons in ten) by a
 * receiver hopping 350 ms a channel for `seconds`. From `flood_at` (0 = never) a tool on channel 6
 * also invents forty names a second, each sent twice, bare, from made-up
 * addresses. Returns the highest score after the first minute; *sus counts
 * judgements at SUSPICIOUS or more after it, *top is the highest band. */
static unsigned city_run(unsigned names, unsigned seconds, unsigned flood_at, unsigned *sus,
                         pf_band_t *top)
{
    unsigned high = 0, fake = 0;
    *sus = 0;
    *top = PF_BAND_QUIET;
    mirage_begin(77);
    for (unsigned ms = 0; ms < seconds * 1000u; ms += 10u) {
        const uint64_t t = 1000000ull + (uint64_t)ms * 1000ull;
        const unsigned ch = (ms / 350u) % 13u;
        for (unsigned i = ch; i < names; i += 13u) {
            /* ...of which a receiver in a crowded band catches about four
             * in ten: the rest collide, or arrive too faint to decode. */
            if ((ms / 10u + i) % 10u == 0u && ((ms / 100u) * 7u + i * 13u) % 10u < 4u) {
                uint8_t b[6];
                char nm[24];
                city_name(i, b, nm);
                mirage_beacon(b, nm, 16, t + i);
            }
        }
        if (flood_at && ms >= flood_at * 1000u && ch == 5u && ms % 50u < 20u) {
            uint8_t b[6] = { 0x02, 0x66, (uint8_t)(fake >> 16), (uint8_t)(fake >> 8),
                             (uint8_t)fake, 0x01 };
            char nm[24];
            snprintf(nm, sizeof nm, "FREE_%05u", fake);
            mirage_beacon(b, nm, 3, t + 500u);
            if (ms % 50u == 10u) {
                fake++;
            }
        }
        if (ms % 250u == 0u) {
            mirage_judge(t + 900u);
            if (ms >= 60000u) {
                if (g_m.v.score > high) high = g_m.v.score;
                if (g_m.v.band >= PF_BAND_SUSPICIOUS) (*sus)++;
                if (g_m.v.band > *top) *top = g_m.v.band;
            }
        }
    }
    return high;
}

/* A tool sending a FIXED list of `n` names round and round on channel 6,
 * each twenty times a second, bare, from made-up addresses, among forty
 * honest networks; the receiver hops. Returns the highest band in the
 * third minute: long after the list stopped being news. */
static pf_band_t list_run(unsigned n, unsigned *high)
{
    pf_band_t top = PF_BAND_QUIET;
    *high = 0;
    mirage_begin(78);
    for (unsigned ms = 0; ms < 180000u; ms += 10u) {
        const uint64_t t = 1000000ull + (uint64_t)ms * 1000ull;
        const unsigned ch = (ms / 350u) % 13u;
        for (unsigned i = ch; i < 40u; i += 13u) {
            if ((ms / 10u + i) % 10u == 0u) {
                uint8_t b[6];
                char nm[24];
                city_name(i, b, nm);
                mirage_beacon(b, nm, 16, t + i);
            }
        }
        if (ch == 5u) {
            for (unsigned k = 0; k < n / 5u + 1u; k++) {
                const unsigned i = ((ms / 10u) * (n / 5u + 1u) + k) % n;
                uint8_t b[6] = { 0x02, 0x77, 0x00, (uint8_t)(i >> 8), (uint8_t)i, 0x01 };
                char nm[24];
                snprintf(nm, sizeof nm, "Listed %03u", i);
                mirage_beacon(b, nm, 3, t + 600u + k);
            }
        }
        if (ms % 250u == 0u) {
            mirage_judge(t + 900u);
            if (ms >= 120000u) {
                if (g_m.v.band > top) top = g_m.v.band;
                if (g_m.v.score > *high) *high = g_m.v.score;
            }
        }
    }
    return top;
}

static void fix_mirage_more_names_than_the_table(void)
{
    banner("mirage: three hundred honest networks are not three hundred new ones a lap");
    unsigned sus = 0;
    pf_band_t top;

    unsigned high = city_run(300, 300, 0, &sus, &top);
    CHECK(sus == 0 && high < 45u,
          "300 networks, hopping, five minutes: SUSPICIOUS %u times after the first "
          "minute (highest %u)", sus, high);
    /* The table says it is full, and that stays said. */
    CHECK(g_m.v.notes & PF_NOTE_TABLE_FULL, "and the table still says it is full");
    /* A name that keeps coming back is not one that came and went. */
    CHECK(!(g_m.v.families & PF_FAM_EPHEMERAL) && g_m.v.ephemeral_permil < 300u,
          "nor are they names heard once and gone (%u per mille)", g_m.v.ephemeral_permil);

    /* ONE NAME, WATCHED THROUGH IT. Heard five times, pushed out by 128
     * others, heard again a minute later: not new, and it has six beacons
     * to its name. Pushed out again and heard eleven minutes later: new,
     * which is what new means. */
    {
        static pf_engine_t e;
        const uint8_t b[6] = { 0x3c, 0x84, 0x6a, 1, 2, 3 };
        uint64_t t = 1000000ull;
        pf_reset(&e);
        for (int k = 0; k < 5; k++) {
            pf_observe_ies(&e, b, "TheOne", 6, 16, t += 100000ull);
        }
        for (unsigned round = 0; round < 2u; round++) {
            for (unsigned i = 0; i < PF_MAX_SSIDS; i++) {
                uint8_t ob[6];
                char nm[24];
                city_name(1000u * (round + 1u) + i, ob, nm);
                pf_observe_ies(&e, ob, nm, (uint8_t)strlen(nm), 16, t += 1000ull);
            }
            t += round ? 660000000ull : 60000000ull;
            const uint32_t before = pf_new_names(&e);
            pf_observe_ies(&e, b, "TheOne", 6, 16, t);
            const uint32_t made = pf_new_names(&e) - before;
            unsigned beacons = 0;
            for (unsigned i = 0; i < e.n_ssids; i++) {
                if (e.ssids[i].len == 6 && memcmp(e.ssids[i].name, "TheOne", 6) == 0) {
                    beacons = e.ssids[i].beacons;
                }
            }
            if (round == 0) {
                CHECK(made == 0 && beacons == 6,
                      "pushed out and back a minute later: %u new, %u beacons to its name",
                      (unsigned)made, beacons);
            } else {
                CHECK(made == 1 && beacons == 1,
                      "pushed out and back eleven minutes later: %u new, %u beacons",
                      (unsigned)made, beacons);
            }
        }
    }

    /* What 128 could always hold is as it was. */
    high = city_run(100, 180, 0, &sus, &top);
    CHECK(sus == 0 && high < 45u, "100 networks, hopping: highest %u", high);

    /* THE TWIN: the same street, and a tool inventing forty names a second
     * on one channel from the third minute. Names nobody has heard before
     * are still new. */
    high = city_run(300, 300, 120, &sus, &top);
    CHECK(top >= PF_BAND_SUSPICIOUS && sus > 0,
          "the same street with a flood from the third minute: %s (highest %u)",
          pf_band_name(top), high);

    /* AND WHAT THE OVERFLOW USED TO CATCH BY ACCIDENT. A fixed list longer
     * than the table was new on every lap, like the street. It is not new
     * now - so it has to be seen the way a list that fits is seen. */
    unsigned h100 = 0, h200 = 0;
    const pf_band_t b100 = list_run(100, &h100);
    const pf_band_t b200 = list_run(200, &h200);
    CHECK(b100 >= PF_BAND_SUSPICIOUS, "a fixed list of 100, in its third minute: %s %u",
          pf_band_name(b100), h100);
    CHECK(b200 >= b100, "a fixed list of 200 is seen as one of 100 is: %s %u against %s %u",
          pf_band_name(b200), h200, pf_band_name(b100), h100);
}

/* ------------------------------------------------------------------ rival */

#define RT0 20000000ull

/* AirPods 2, AirPods 3, AirPods Pro, AirPods Pro 2, AirPods Max, Powerbeats
 * Pro, Beats Fit Pro, Beats Studio Buds - as the two model bytes go on the
 * air. */
static const uint8_t k_pods[8][2] = { { 0x0F, 0x20 }, { 0x13, 0x20 }, { 0x0E, 0x20 },
                                      { 0x14, 0x20 }, { 0x0A, 0x20 }, { 0x0B, 0x20 },
                                      { 0x12, 0x20 }, { 0x11, 0x20 } };

/* Proximity Pairing as headphones out of their case send it all day. */
static uint8_t pods_adv(uint8_t *adv, uint8_t m0, uint8_t m1)
{
    static const uint8_t k_head[15] = { 0x1E, 0xFF, 0x4C, 0x00, 0x07, 0x19, 0x01,
                                        0x00, 0x00, 0x2B, 0x88, 0x8F, 0x01, 0x00,
                                        0x00 };
    memcpy(adv, k_head, sizeof k_head);
    adv[7] = m0;
    adv[8] = m1;
    for (unsigned k = 15; k < 31; k++) {
        adv[k] = (uint8_t)(m0 * 17u + k);
    }
    return 31;
}

enum { TOOL_NONE, TOOL_ROTATING, TOOL_ONE_ADDRESS };

typedef struct {
    unsigned judged, spam;      /* judgements, and those called pairing spam */
    unsigned models, fakes;     /* the most of each seen in one judgement    */
    unsigned addrs, busiest;    /* likewise for the other two tests' numbers */
} rival_out_t;

/* `people` wear one model of earbud each, on an address they keep, heard
 * about once a second. From the tenth second a tool may join them:
 *   ROTATING     twenty prompts a second, a new address every 300 ms (six
 *                prompts on each, so no address is "used once or twice"),
 *                a different one of fourteen models on each address;
 *   ONE_ADDRESS  one address that never changes, ten prompts a second,
 *                walking through eight models.
 * Judged four times a second FROM THE FIRST, the start included. */
static void rival_room(unsigned people, int tool, bool turns, rival_out_t *o)
{
    static prv_state_t s; /* too large for the stack on some hosts */
    prv_verdict_t v, shown;
    memset(o, 0, sizeof *o);
    memset(&shown, 0, sizeof shown);
    prv_reset(&s);
    g_lcg = 12345u;
    if (turns) {
        prv_turn_begin(&s, RT0);
        prv_new_room(&s, RT0);
    }
    uint64_t next[8];
    for (unsigned i = 0; i < people; i++) {
        next[i] = RT0 + rnd() % 1000000u;
    }
    uint64_t tool_next = RT0 + 10000000ull;
    unsigned tool_i = 0;
    for (uint64_t t = RT0; t < RT0 + 60000000ull; t += 10000ull) {
        uint8_t adv[31];
        for (unsigned i = 0; i < people; i++) {
            if (t < next[i]) {
                continue;
            }
            const uint8_t addr[6] = { (uint8_t)(0x40u | i), 0xA0, 0xB0, 0xC0, 0xD0,
                                      (uint8_t)i };
            const uint8_t n = pods_adv(adv, k_pods[i][0], k_pods[i][1]);
            prv_observe_ble_adv(&s, addr, NULL, adv, n,
                                (int8_t)(-48 - (int)(i * 5u) + (int)(rnd() % 5u) - 2), t);
            next[i] = t + 900000u + rnd() % 300000u;
        }
        if (tool != TOOL_NONE && t >= tool_next) {
            uint8_t addr[6] = { 0x02, 0x77, 0x00, 0x00, 0x00, 0x01 };
            uint8_t model;
            if (tool == TOOL_ROTATING) {
                const unsigned a = tool_i / 6u; /* six prompts per address */
                addr[3] = (uint8_t)(a >> 8);
                addr[4] = (uint8_t)a;
                addr[5] = (uint8_t)(a * 7u);
                model = (uint8_t)(0x40u + a % 14u);
                tool_next += 50000ull;
            } else {
                model = (uint8_t)(0x40u + tool_i % 8u);
                tool_next += 100000ull;
            }
            const uint8_t n = pods_adv(adv, model, 0x20);
            prv_observe_ble_adv(&s, addr, NULL, adv, n, -44, t);
            tool_i++;
        }
        if ((t - RT0) % 250000ull == 0) {
            prv_evaluate(&s, t, &v);
            if (turns) {
                prv_settle(&s, &shown, t, &v);
            }
            shown = v;
            o->judged++;
            if (v.notes & PRV_NOTE_PAIR_SPAM) o->spam++;
            if (v.pair_models > o->models) o->models = v.pair_models;
            if (v.pair_fakes > o->fakes) o->fakes = v.pair_fakes;
            if (v.pair_addrs > o->addrs) o->addrs = v.pair_addrs;
            if (v.pair_worst_addr > o->busiest) o->busiest = v.pair_worst_addr;
        }
    }
}

static void fix_rival_a_room_of_headphones(void)
{
    banner("rival: eight people wearing eight kinds of earbud are not pairing spam");
    rival_out_t o;

    for (unsigned turns = 0; turns < 2; turns++) {
        rival_room(8, TOOL_NONE, turns != 0, &o);
        CHECK(o.spam == 0, "%s: called pairing spam on %u of %u judgements",
              turns ? "on Rival's turn" : "engine alone", o.spam, o.judged);
        CHECK(o.models >= 8, "the eight models were all seen (%u)", o.models);
        CHECK(o.fakes < PRV_SPAM_MODELS, "and at most %u read as forged", o.fakes);
    }

    /* THE TOOL IN THE SAME ROOM IS STILL CAUGHT, BY THIS TEST AND NO OTHER.
     * Rotating addresses, each used for six prompts: the address-churn count
     * wants addresses used three times or fewer, and no one address is
     * anywhere near sixty. */
    rival_room(8, TOOL_ROTATING, false, &o);
    CHECK(o.spam >= o.judged / 2u, "rotating tool: called on %u of %u", o.spam,
          o.judged);
    CHECK(o.fakes >= PRV_SPAM_MODELS, "by the models its thrown-away addresses carried (%u)",
          o.fakes);
    CHECK(o.addrs < PRV_SPAM_ADDRS && o.busiest < PRV_SPAM_PAIR_RATE,
          "not by churn (%u) or rate (%u)", o.addrs, o.busiest);

    /* One address that never changes, walking through eight models. */
    rival_room(8, TOOL_ONE_ADDRESS, false, &o);
    CHECK(o.spam >= o.judged / 2u, "one-address tool: called on %u of %u", o.spam,
          o.judged);
    CHECK(o.fakes >= PRV_SPAM_MODELS, "by the models one address carried (%u)", o.fakes);
    CHECK(o.addrs < PRV_SPAM_ADDRS && o.busiest < PRV_SPAM_PAIR_RATE,
          "not by churn (%u) or rate (%u)", o.addrs, o.busiest);
}

/* The Samsung earbuds popup: 75 00, ten fixed bytes, then the 24-bit model
 * with a fixed 01 before its last byte; then the cut-short second element
 * the tools send after it. */
static uint8_t buds_adv(uint8_t *o, uint32_t model)
{
    static const uint8_t k_head[14] = { 27, 0xFF, 0x75, 0x00, 0x42, 0x09, 0x81,
                                        0x02, 0x14, 0x15, 0x03, 0x21, 0x01, 0x09 };
    static const uint8_t k_tail[13] = { 0x06, 0x3C, 0x94, 0x8E, 0x00, 0x00, 0x00,
                                        0x00, 0xC7, 0x00, 16, 0xFF, 0x75 };
    memcpy(o, k_head, sizeof k_head);
    o[14] = (uint8_t)(model >> 16);
    o[15] = (uint8_t)(model >> 8);
    o[16] = 0x01;
    o[17] = (uint8_t)model;
    memcpy(&o[18], k_tail, sizeof k_tail);
    return 31;
}

/* The watch popup: 75 00, ten fixed bytes, one model byte. */
static uint8_t watch_adv(uint8_t *o, uint8_t model)
{
    static const uint8_t k_head[14] = { 14, 0xFF, 0x75, 0x00, 0x01, 0x00, 0x02,
                                        0x00, 0x01, 0x01, 0xFF, 0x00, 0x00, 0x43 };
    memcpy(o, k_head, sizeof k_head);
    o[14] = model;
    return 15;
}

static void fix_rival_samsung(void)
{
    banner("rival: the Samsung popup's model is read where it is, and only a popup counts");

    static const uint32_t k_buds[10] = { 0xEE7A0C, 0x9D1700, 0x39EA48, 0xA7C62C,
                                         0x850116, 0x3D8F41, 0x3B6D02, 0xAE063C,
                                         0xB8B905, 0xEAAA17 };
    static const uint8_t k_watch[10] = { 0x1A, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06,
                                         0x07, 0x08, 0x09 };
    /* A sender that keeps its address and shows a different product five
     * times a second (heard): no churn, no rate - only the model can tell. */
    for (unsigned fam = 0; fam < 2; fam++) {
        prv_state_t s;
        prv_verdict_t v;
        prv_reset(&s);
        const uint8_t addr[6] = { 0x4E, 0x10, 0x20, 0x30, 0x40, 0x50 };
        unsigned active = 0, judged = 0, models = 0;
        for (unsigned i = 0; i < 300; i++) {
            const uint64_t t = RT0 + (uint64_t)i * 200000ull;
            uint8_t adv[31];
            const uint8_t n = fam ? watch_adv(adv, k_watch[i % 10u])
                                  : buds_adv(adv, k_buds[i % 10u]);
            prv_observe_ble_adv(&s, addr, NULL, adv, n, -52, t);
            if (i % 5u == 4u) {
                prv_evaluate(&s, t, &v);
                judged++;
                if (v.band == PRV_BAND_ACTIVE && (v.notes & PRV_NOTE_PAIR_SPAM)) {
                    active++;
                }
                if (v.pair_models > models) models = v.pair_models;
            }
        }
        CHECK(models >= PRV_SPAM_MODELS, "%s: ten products are not one model (%u)",
              fam ? "watch" : "earbuds", models);
        CHECK(active >= judged - 4u, "%s: called on %u of %u judgements",
              fam ? "watch" : "earbuds", active, judged);
        CHECK(v.pair_worst_addr < PRV_SPAM_PAIR_RATE && v.pair_addrs < PRV_SPAM_ADDRS,
              "and by its models, not rate (%u) or churn (%u)",
              (unsigned)v.pair_worst_addr, v.pair_addrs);
    }

    /* SAMSUNG DATA THAT IS NOT A POPUP IS NOT A PROMPT. What televisions and
     * phones announce all day, from addresses that turn over: this was
     * counted as a pairing prompt on the company number alone, and forty
     * fresh addresses of it read as spam. */
    {
        prv_state_t s;
        prv_verdict_t v;
        prv_reset(&s);
        static const uint8_t k_other[2][14] = {
            { 0x0D, 0xFF, 0x75, 0x00, 0x42, 0x04, 0x01, 0x80, 0x60, 0x00, 0x11,
              0x22, 0x33, 0x44 },
            { 0x0D, 0xFF, 0x75, 0x00, 0x02, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00,
              0x00, 0x00, 0x00 },
        };
        unsigned spam = 0;
        for (unsigned i = 0; i < 160; i++) {
            const uint64_t t = RT0 + (uint64_t)i * 50000ull;
            const uint8_t addr[6] = { 0x52, 0x66, 0x00, 0x01, (uint8_t)(i >> 8),
                                      (uint8_t)i };
            prv_observe_ble_adv(&s, addr, NULL, k_other[i & 1u], 14, -55, t);
            if (i % 5u == 4u) {
                prv_evaluate(&s, t, &v);
                if (v.notes & PRV_NOTE_PAIR_SPAM) spam++;
            }
        }
        prv_evaluate(&s, RT0 + 8000000ull, &v);
        CHECK_EQ(v.pair_advs, 0);
        CHECK(spam == 0, "other Samsung data called pairing spam %u times", spam);
    }

    /* Cut short anywhere, a popup is either read from bytes that are there
     * or not read: nothing past the end is looked at. */
    for (uint8_t cut = 1; cut <= 31; cut++) {
        prv_state_t s;
        prv_verdict_t v;
        prv_reset(&s);
        uint8_t adv[31];
        const uint8_t addr[6] = { 0x4E, 0, 0, 0, 0, cut };
        (void)buds_adv(adv, k_buds[0]);
        adv[0] = (uint8_t)(cut - 1u); /* an honest length for what is left */
        prv_observe_ble_adv(&s, addr, NULL, adv, cut, -50, RT0);
        (void)watch_adv(adv, 0x1A);
        adv[0] = (uint8_t)(cut > 15u ? 14u : cut - 1u);
        prv_observe_ble_adv(&s, addr, NULL, adv, (uint8_t)(cut > 15u ? 15u : cut), -50,
                            RT0 + 1000ull);
        prv_evaluate(&s, RT0 + 2000ull, &v);
        /* The earbuds model ends at byte 17, the watch's at byte 14. */
        const unsigned want = (cut >= 18u ? 1u : 0u) + (cut >= 15u ? 1u : 0u);
        CHECK(v.pair_advs == want, "cut at %u: %u prompts counted, wanted %u",
              (unsigned)cut, (unsigned)v.pair_advs, want);
    }
}

static void fix_rival_flipper_as_a_keyboard(void)
{
    banner("rival: a Flipper in its remote-control profile is named by its public address");

    /* 02 01 06 | 0C 09 "Control Abc" | 03 02 12 18 | 02 0A 00 */
    static const uint8_t hid[] = { 0x02, 0x01, 0x06, 0x0C, 0x09, 'C', 'o', 'n', 't',
                                   'r', 'o', 'l', ' ', 'A', 'b', 'c', 0x03, 0x02,
                                   0x12, 0x18, 0x02, 0x0A, 0x00 };
    static const uint8_t flipper[6] = { 0x0C, 0xFA, 0x22, 0x9A, 0xBC, 0xDE };
    static const uint8_t keyboard[6] = { 0xDC, 0x2C, 0x26, 0x9A, 0xBC, 0xDE };
    prv_state_t s;
    prv_verdict_t v;

    prv_reset(&s);
    for (unsigned i = 0; i < 200; i++) {
        prv_observe_ble_adv_from(&s, flipper, true, "Control Abc", hid, sizeof hid,
                                 -50, RT0 + (uint64_t)i * 100000ull);
    }
    prv_evaluate(&s, RT0 + 20000000ull, &v);
    CHECK_EQ(v.n_flipper, 1);
    CHECK_EQ(v.worst_kind, PRV_KIND_FLIPPER);
    CHECK(strcmp(v.worst_name, "Control Abc") == 0, "shown by the name it gave: \"%s\"",
          v.worst_name);
    CHECK(v.band < PRV_BAND_ACTIVE && v.score <= 55,
          "present, not in use: %s %u", prv_band_name(v.band), v.score);

    /* THE SAME BYTES FROM A RANDOM ADDRESS PROVE NOTHING. Anybody may pick
     * those six; only an assigned address says who made the thing. */
    prv_reset(&s);
    for (unsigned i = 0; i < 200; i++) {
        prv_observe_ble_adv_from(&s, flipper, false, "Control Abc", hid, sizeof hid,
                                 -50, RT0 + (uint64_t)i * 100000ull);
    }
    prv_evaluate(&s, RT0 + 20000000ull, &v);
    CHECK_EQ(v.n_devices, 0);
    CHECK_EQ(v.band, PRV_BAND_QUIET);

    /* A caller that does not say what kind of address it is gets the same. */
    prv_reset(&s);
    for (unsigned i = 0; i < 200; i++) {
        prv_observe_ble_adv(&s, flipper, "Control Abc", hid, sizeof hid, -50,
                            RT0 + (uint64_t)i * 100000ull);
    }
    prv_evaluate(&s, RT0 + 20000000ull, &v);
    CHECK_EQ(v.n_devices, 0);

    /* And somebody's actual keyboard, public address and all, is a keyboard. */
    prv_reset(&s);
    for (unsigned i = 0; i < 200; i++) {
        prv_observe_ble_adv_from(&s, keyboard, true, "Control Abc", hid, sizeof hid,
                                 -50, RT0 + (uint64_t)i * 100000ull);
    }
    prv_evaluate(&s, RT0 + 20000000ull, &v);
    CHECK_EQ(v.n_devices, 0);
    CHECK_EQ(v.band, PRV_BAND_QUIET);
}

void test_fix_names(void)
{
    fix_mirage_more_names_than_the_table();
    fix_probe_short_words();
    fix_karma_bait_that_beacons();
    fix_karma_full_table_of_answerers();
    fix_karma_an_address_for_every_name();
    fix_karma_hidden_sibling();
    fix_mirage_fixed_list();
    fix_mirage_dense_places_stay_quiet();
    fix_rival_a_room_of_headphones();
    fix_rival_samsung();
    fix_rival_flipper_as_a_keyboard();
}

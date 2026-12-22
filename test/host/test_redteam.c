/* Pharos host tests, part seven: the red-team-facing engines.
 *
 *  - flood: detecting the beacon/SSID-spam attack the ESP32 world is known
 *    for, while refusing to cry wolf at a genuinely busy city.
 *  - opsec: the footprint scorer, driven by the REAL Watch engine, that tells
 *    an operator how detectable their attack is and what gives it away.
 */
#include "pharos_flood.h"
#include "pharos_opsec.h"
#include "pharos_range.h"
#include "pharos_watch.h"
#include "test_support.h"

/* ----------------------------------------------------------------- flood */

static void bssid_seq(uint8_t out[6], unsigned i, bool local)
{
    out[0] = local ? 0x02 : 0x3C; /* local bit set, or a real-looking OUI */
    out[1] = 0xAB;
    out[2] = 0xCD;
    out[3] = (uint8_t)(i >> 8);
    out[4] = (uint8_t)i;
    out[5] = 0x01;
}

static void real_bssid(uint8_t out[6], unsigned vendor, unsigned dev)
{
    /* A plausible globally-administered address: distinct real vendors. */
    static const uint8_t ouis[6][3] = {
        { 0x3C, 0x22, 0xFB }, { 0x00, 0x1A, 0x11 }, { 0xB8, 0x27, 0xEB },
        { 0xAC, 0xDE, 0x48 }, { 0x00, 0x50, 0x56 }, { 0xF0, 0x9F, 0xC2 },
    };
    memcpy(out, ouis[vendor % 6], 3);
    out[3] = 0x10; out[4] = (uint8_t)vendor; out[5] = (uint8_t)dev;
}

static pf_context_t fctx(uint16_t dwell)
{
    pf_context_t c = { .dwell_permil = dwell, .bus_yield_permil = 1000,
                       .window_ms = 12000 };
    return c;
}

/* THE RATE'S DENOMINATOR.
 *
 * "227.2 new names a minute" appeared on the device on a quiet street with
 * three networks in view. Nothing was wrong with the detector - it was the
 * arithmetic under the headline: the time base had been narrowed to the 800 ms
 * between the first name and the last, and the duty correction was free to
 * multiply by a thousand. The score stayed sane, so no existing test caught
 * it; the number a person reads was the only thing that lied.
 *
 * These pin the floors. Each one fails loudly if the guard is removed. */
static void test_flood_rate_needs_a_real_denominator(void)
{
    banner("flood: a rate needs a real denominator");
    pf_engine_t e;
    pf_verdict_t v;

    /* Three names, all within 800 ms, on a hopping receiver. This is the exact
     * shape that produced 227.2 - and three networks appearing at once is an
     * ordinary street, not a flood. */
    pf_reset(&e);
    pf_context_t hop = fctx(77);
    for (unsigned i = 0; i < 3; i++) {
        uint8_t b[6];
        real_bssid(b, i, 1);
        char name[16];
        snprintf(name, sizeof(name), "Street-%u", i);
        pf_observe(&e, b, name, (uint8_t)strlen(name), 400000ull * i);
    }
    pf_evaluate(&e, &hop, &v);
    CHECK(v.new_per_min_x10 <= 200,
          "three names in under a second is not 20 a minute (got %u.%u)",
          v.new_per_min_x10 / 10u, v.new_per_min_x10 % 10u);
    CHECK((v.notes & PF_NOTE_SHORT) != 0, "and it says the sample was thin");
    CHECK(v.band <= PF_BAND_BUSY, "nor is it a flood (got %s)",
          pf_band_name(v.band));

    /* A receiver reporting a dwell it cannot physically have had. The clamp is
     * to 1 permil, so without a floor this multiplies everything by 1000. */
    pf_reset(&e);
    pf_context_t broken = fctx(1);
    for (unsigned i = 0; i < 3; i++) {
        uint8_t b[6];
        real_bssid(b, i, 1);
        char name[16];
        snprintf(name, sizeof(name), "Street-%u", i);
        pf_observe(&e, b, name, (uint8_t)strlen(name), 3000000ull * i);
    }
    pf_evaluate(&e, &broken, &v);
    CHECK(v.new_per_min_x10 <= 400,
          "an impossible dwell does not become a thousandfold rate (got %u.%u)",
          v.new_per_min_x10 / 10u, v.new_per_min_x10 % 10u);

    /* And the guard must not silence a real flood: enough distinct names to
     * extrapolate from, over a real window, still reads as one. */
    pf_reset(&e);
    pf_context_t camped = fctx(1000);
    for (unsigned i = 0; i < 120; i++) {
        uint8_t b[6];
        b[0] = 0x02; b[1] = 0x11; b[2] = 0x22;
        b[3] = (uint8_t)i; b[4] = 0x00; b[5] = (uint8_t)i;
        char name[16];
        snprintf(name, sizeof(name), "FreeWiFi-%u", i);
        pf_observe(&e, b, name, (uint8_t)strlen(name), 50000ull * i);
    }
    pf_evaluate(&e, &camped, &v);
    CHECK(v.new_per_min_x10 > 3000,
          "a real flood still reads fast (got %u.%u)",
          v.new_per_min_x10 / 10u, v.new_per_min_x10 % 10u);
    CHECK(v.band >= PF_BAND_SUSPICIOUS, "and still alarms (got %s)",
          pf_band_name(v.band));
}

static void test_flood_beacon_poverty(void)
{
    banner("mirage: a hand-built beacon is underdressed");

    /* THE FAMILY THAT NEEDS ONE FRAME INSTEAD OF A MINUTE.
     *
     * Volume is a rate. Ephemerality is the observation that names never came
     * back - an absence, and the claim a hopping receiver is least entitled to
     * make. Even synthetic addressing wants several names before the pattern
     * shows. All three need TIME.
     *
     * A real access point's beacon is crowded - rates, DS, TIM, country, ERP,
     * RSN, HT capability and operation, extended capabilities, often VHT and
     * WMM. A flooding tool writes the minimum that makes a phone list the
     * name, because that is all its author had to write. */
    pf_engine_t e;
    pf_reset(&e);
    for (unsigned i = 0; i < 40u; i++) {
        uint8_t b[6] = { 0x02, 0xAA, 0xBB, 0xCC, 0x00, (uint8_t)i };
        char name[24];
        snprintf(name, sizeof name, "FreeWiFi_%02u", i);
        pf_observe_ies(&e, b, name, (uint8_t)strlen(name), 3, 200000ull * i);
    }
    pf_context_t camped = { .dwell_permil = 1000 };
    pf_verdict_t v;
    pf_evaluate(&e, &camped, &v);
    CHECK(v.families & PF_FAM_POVERTY, "bare beacons are their own family");
    CHECK(v.poverty_permil >= 900, "and measured (%u permil)", v.poverty_permil);

    /* THE NEGATIVE. A real rooftop is many networks and every one of them is a
     * properly dressed access point. Density is not an attack. */
    pf_engine_t city;
    pf_reset(&city);
    for (unsigned i = 0; i < 40u; i++) {
        uint8_t b[6] = { 0x00, 0x1A, 0x2B, 0x3C, 0x00, (uint8_t)i };
        char name[24];
        snprintf(name, sizeof name, "Apartment_%02u", i);
        pf_observe_ies(&city, b, name, (uint8_t)strlen(name), 14, 200000ull * i);
    }
    pf_verdict_t w;
    pf_evaluate(&city, &camped, &w);
    CHECK(!(w.families & PF_FAM_POVERTY),
          "a dense street of real access points is not accused");

    /* AND THE REFUSAL. A caller that cannot count elements reports zero, and a
     * detector must never read its own missing instrumentation as evidence. */
    pf_engine_t unmeasured;
    pf_reset(&unmeasured);
    for (unsigned i = 0; i < 40u; i++) {
        uint8_t b[6] = { 0x02, 0xAA, 0xBB, 0xCC, 0x00, (uint8_t)i };
        char name[24];
        snprintf(name, sizeof name, "FreeWiFi_%02u", i);
        pf_observe(&unmeasured, b, name, (uint8_t)strlen(name), 200000ull * i);
    }
    pf_verdict_t u;
    pf_evaluate(&unmeasured, &camped, &u);
    CHECK(!(u.families & PF_FAM_POVERTY),
          "not measuring is not the same as measuring zero");
    CHECK(u.ie_measured == 0, "and it says so (%u)", (unsigned)u.ie_measured);
}

/* AN UNMEASURED WINDOW IS NOT A TEN-SECOND WINDOW.
 *
 * window_ms of 0 means the caller never timed the sweep - the same "not
 * measured" convention pf_observe_ies uses for ie_count, where the header is
 * explicit that a detector must not read its own missing instrumentation as a
 * finding. Zero was being substituted with ten seconds and then used as the
 * denominator of a churn rate, so the engine published SUSPICIOUS off a
 * window nobody had timed, with nothing in the verdict to say so. */
static void test_flood_unmeasured_window_is_not_a_rate(void)
{
    banner("flood: an unmeasured window cannot produce a confident rate");

    pf_engine_t e;
    pf_verdict_t v;

    /* Enough distinct names, spread over a long span, that the rate machinery
     * would otherwise be confident - and a context that admits it never
     * measured how long it was listening. */
    pf_context_t blind = fctx(1000);
    blind.window_ms = 0;

    pf_reset(&e);
    for (unsigned i = 0; i < 24u; i++) {
        uint8_t b[6];
        real_bssid(b, i, 1);
        char name[20];
        snprintf(name, sizeof(name), "pwn-%u", i);
        pf_observe(&e, b, name, (uint8_t)strlen(name), 1000000ull * i);
    }
    pf_evaluate(&e, &blind, &v);

    CHECK((v.notes & PF_NOTE_SHORT) != 0,
          "a window of zero must be reported as unjudgeable");
    CHECK(v.score <= 49,
          "an unmeasured window scored %u, past the short-window cap",
          v.score);
    CHECK(v.band < PF_BAND_FLOOD_LIKELY,
          "and it must not call a flood likely (got %s)",
          pf_band_name(v.band));

    /* AND THE SAME EVIDENCE WITH A MEASURED WINDOW IS STILL JUDGED. The point
     * is not to make the engine timid - it is to stop it being confident
     * about arithmetic it invented. */
    pf_context_t timed = fctx(1000);
    timed.window_ms = 24000;
    pf_verdict_t t;
    pf_reset(&e);
    for (unsigned i = 0; i < 24u; i++) {
        uint8_t b[6];
        real_bssid(b, i, 1);
        char name[20];
        snprintf(name, sizeof(name), "pwn-%u", i);
        pf_observe(&e, b, name, (uint8_t)strlen(name), 1000000ull * i);
    }
    pf_evaluate(&e, &timed, &t);
    CHECK((t.notes & PF_NOTE_SHORT) == 0,
          "a 24-second window is not short");
    CHECK(t.score >= v.score,
          "the timed reading (%u) should not be lower than the blind one (%u)",
          t.score, v.score);
}

/* THE SAME NAMES OVER A LONGER TIME ARE A LOWER RATE.
 *
 * distinct_created is a LIFETIME count - a new name increments it, nothing
 * decays it, and eviction reclaims slots without touching it. The denominator
 * used to be min(window_ms, span), so once the span grew past the caller's
 * window the rate stopped falling: forty names appearing steadily over ten
 * minutes were divided by twelve seconds.
 *
 * new_per_min_x10 is the number an operator reads when deciding whether a
 * beacon flood is happening, so an ordinary street reported one. */
static void test_flood_a_rate_falls_as_the_span_grows(void)
{
    banner("flood: the same names over a longer span are a lower rate");

    const unsigned NAMES = 40u;
    /* Three sessions, identical except for how far apart the names arrive. */
    const uint64_t spacings[3] = { 250000ull, 1500000ull, 15000000ull };
    uint16_t rate[3];
    pf_band_t band[3];

    for (unsigned s_i = 0; s_i < 3u; s_i++) {
        pf_engine_t e;
        pf_verdict_t v;
        pf_reset(&e);
        for (unsigned i = 0; i < NAMES; i++) {
            uint8_t b[6];
            real_bssid(b, i, 1);
            char nm[24];
            snprintf(nm, sizeof(nm), "Apartment_%02u", i);
            const uint64_t t0 = spacings[s_i] * i;
            pf_observe_ies(&e, b, nm, (uint8_t)strlen(nm), 14, t0);
            /* It persists, the way a real access point does. */
            for (unsigned k = 1; k <= 5u; k++) {
                pf_observe_ies(&e, b, nm, (uint8_t)strlen(nm), 14,
                               t0 + (uint64_t)k * 300000ull);
            }
        }
        pf_context_t ctx = fctx(1000);
        pf_evaluate(&e, &ctx, &v);
        rate[s_i] = v.new_per_min_x10;
        band[s_i] = v.band;
    }

    CHECK(rate[1] < rate[0],
          "spreading the same %u names six times wider did not lower the rate "
          "(%u.%u then %u.%u a minute)", NAMES,
          rate[0] / 10u, rate[0] % 10u, rate[1] / 10u, rate[1] % 10u);
    CHECK(rate[2] < rate[1],
          "spreading them wider again did not lower it (%u.%u then %u.%u)",
          rate[1] / 10u, rate[1] % 10u, rate[2] / 10u, rate[2] % 10u);

    /* Forty persistent, real-vendor names over ten minutes is a block of
     * flats, not somebody inventing networks. */
    CHECK(band[2] <= PF_BAND_BUSY,
          "%u names over ten minutes was called %s at %u.%u a minute",
          NAMES, pf_band_name(band[2]), rate[2] / 10u, rate[2] % 10u);

    /* AND A REAL FLOOD IS STILL A REAL FLOOD. The same count arriving inside
     * a few seconds must still read as one - the fix must not simply make the
     * engine quieter. */
    {
        pf_engine_t e;
        pf_verdict_t v;
        pf_reset(&e);
        for (unsigned i = 0; i < NAMES; i++) {
            uint8_t b[6];
            real_bssid(b, i, 1);
            char nm[24];
            snprintf(nm, sizeof(nm), "FreeWiFi_%02u", i);
            pf_observe_ies(&e, b, nm, (uint8_t)strlen(nm), 4, 100000ull * i);
        }
        pf_context_t ctx = fctx(1000);
        pf_evaluate(&e, &ctx, &v);
        CHECK(v.new_per_min_x10 > rate[2],
          "a burst must read faster than the same names over ten minutes");
        CHECK(v.band >= PF_BAND_SUSPICIOUS,
              "%u names in four seconds is still a flood (got %s)", NAMES,
              pf_band_name(v.band));
    }
}

/* THE URBAN GUARD, WITH THE GUARD ACTUALLY LOAD-BEARING.
 *
 * "VOLUME on its own cannot pass BUSY" is the clamp to 44 in pf_evaluate, and
 * it is the single line that defeats this engine's whole false positive. The
 * existing dense-city case above asserts score <= 44 - but that rooftop only
 * ever reaches a RAW 35, so the clamp never fires and the assertion passes
 * whatever the clamp is set to. Raising it to 49 (one band up: 45 is
 * SUSPICIOUS) changed nothing anywhere in the suite.
 *
 * A busier block of flats does reach raw 46: the novelty curve tops out at 40
 * and prefix reuse adds 6, because an estate where everyone has the same ISP's
 * router really does put dozens of names behind one OUI. Every name here
 * persists, every BSSID is globally administered, every beacon is fully
 * dressed - one family, VOLUME, and nothing else. It is a city.
 *
 * So the guard is what holds it at 44, and this pins it there. */
static void test_flood_the_urban_guard_is_load_bearing(void)
{
    banner("flood: volume alone is held at the top of BUSY, clamp engaged");

    pf_engine_t e;
    pf_verdict_t v;
    pf_context_t camped = fctx(1000);

    pf_reset(&e);
    for (unsigned i = 0; i < 128u; i++) {
        uint8_t b[6];
        /* Three real vendor prefixes - an estate kitted out by one ISP. */
        real_bssid(b, i % 3u, i);
        char name[24];
        snprintf(name, sizeof(name), "Resident_%03u_5G", i);
        const uint64_t t0 = 20000ull * i;
        /* And every one of them keeps beaconing, the way a real AP does. */
        for (unsigned k = 0; k < 6u; k++) {
            pf_observe_ies(&e, b, name, (uint8_t)strlen(name), 14,
                           t0 + (uint64_t)k * 400000ull);
        }
    }
    pf_evaluate(&e, &camped, &v);

    /* The premise. If any of these stop holding the case has drifted and the
     * assertions below would pass vacuously again - which is the bug this
     * test exists to prevent, so they fail loudly instead. */
    CHECK(v.raw_score > 44,
          "premise: the clamp must actually be engaged (raw %u)", v.raw_score);
    CHECK_EQ(v.families, PF_FAM_VOLUME);
    CHECK(!(v.notes & PF_NOTE_SHORT),
          "premise: the 49 short-window clamp must not be what is holding it");
    CHECK(v.ceiling > 49,
          "premise: the ceiling must not be what is holding it (ceiling %u)",
          v.ceiling);

    /* The guard itself. 44 is the top of BUSY; 45 is SUSPICIOUS. */
    CHECK_EQ(v.score, 44);
    CHECK_EQ(v.band, PF_BAND_BUSY);
    CHECK(v.notes & PF_NOTE_URBAN, "and it is named as density, not churn");
    CHECK(strcmp(v.headline,
                 "Many networks, but they persist: a busy place, not a flood") == 0,
          "an operator must be told it is a busy place, got \"%s\"", v.headline);
}


/* THE BENCH THAT CRIED FLOOD (2026-11-30).
 *
 * In the watchtower Mirage gets about five seconds of every thirty-second
 * lap. It used to be reset at the start of each one, so an ordinary home -
 * thirteen networks, two of them mesh/guest on software addresses - met
 * every name afresh every lap: "1300 new names a minute", most heard once or
 * twice, SUSPICIOUS, and an ATTACK alert with a chime. This replays that
 * home through turns, and then a real flood through the same rotation. */
static void test_flood_a_home_in_the_rotation_is_not_a_flood(void)
{
    banner("flood: a home, heard five seconds a lap, is not a flood");
    pf_engine_t e;
    pf_verdict_t v;
    pf_context_t hop = fctx(77);
    pf_reset(&e);
    uint64_t t = 0;
    for (unsigned lap = 0; lap < 12; lap++) {
        pf_turn_begin(&e);
        /* Five seconds on the air: ~2 sweeps of 13 channels at 150 ms, so
         * each network is heard once or twice a turn. */
        for (unsigned sweep = 0; sweep < 2; sweep++) {
            for (unsigned i = 0; i < 13; i++) {
                uint8_t b[6];
                real_bssid(b, i, 1);
                if (i == 3 || i == 7) b[0] |= 0x02; /* mesh / guest: software */
                char name[16];
                snprintf(name, sizeof(name), "Home-%u", i);
                pf_observe(&e, b, name, (uint8_t)strlen(name), t);
                t += 190000ull;
            }
        }
        pf_evaluate(&e, &hop, &v);
        if (lap == 0) {
            CHECK((v.notes & PF_NOTE_LEARNING) != 0, "the first turn is learning");
        }
        CHECK(v.band <= PF_BAND_BUSY,
              "lap %u: an ordinary home read %s (%u new/min)", lap,
              pf_band_name(v.band), v.new_per_min_x10 / 10u);
        t += 25000000ull; /* the other watches' turns */
    }
    CHECK(v.new_per_min_x10 < 300, "settled, no new names: %u.%u/min",
          v.new_per_min_x10 / 10u, v.new_per_min_x10 % 10u);

    /* ...and a real flood, arriving in the middle of that rotation, is still
     * a flood: two hundred names nobody has heard, in one five-second turn. */
    pf_turn_begin(&e);
    for (unsigned i = 0; i < 200; i++) {
        uint8_t b[6] = { 0x02, 0x11, 0x22, (uint8_t)(i >> 8), (uint8_t)i, 0x01 };
        char name[16];
        snprintf(name, sizeof(name), "FreeWiFi-%u", i);
        pf_observe(&e, b, name, (uint8_t)strlen(name), t);
        t += 25000ull;
    }
    pf_evaluate(&e, &hop, &v);
    CHECK(v.band >= PF_BAND_SUSPICIOUS,
          "a real flood in the rotation still alarms (got %s, %u new/min)",
          pf_band_name(v.band), v.new_per_min_x10 / 10u);
}


/* A HOPPING RECEIVER DOES NOT HEAR THE WHOLE HOME IN ONE TURN. Five seconds
 * over thirteen channels catches some networks and misses others, so the
 * second and third turns still meet names the table has never seen - and a
 * mesh router announcing a dozen names off one software prefix is an
 * ordinary home, not a flood tool. */
static void test_flood_partial_discovery_is_not_a_flood(void)
{
    banner("flood: a home heard a piece at a time is not a flood");
    pf_engine_t e;
    pf_verdict_t v;
    pf_context_t hop = fctx(77);
    pf_reset(&e);
    uint64_t t = 0;
    unsigned worst = 0;
    for (unsigned lap = 0; lap < 12; lap++) {
        pf_turn_begin(&e);
        for (unsigned i = 0; i < 24; i++) {
            /* Each lap hears a different third of the home at first. */
            if (lap < 3 && (i % 3u) != lap) continue;
            uint8_t b[6] = { 0xBA, 0x5E, 0x71, 0xF5, 0x0F, (uint8_t)(0x30 + i) };
            if (i >= 12) real_bssid(b, i, 1);
            char name[20];
            snprintf(name, sizeof(name), "Home-%u", i);
            for (unsigned r = 0; r < 2; r++) {
                pf_observe(&e, b, name, (uint8_t)strlen(name), t);
                t += 100000ull;
            }
        }
        t += 3000000ull;
        pf_evaluate(&e, &hop, &v);
        if (v.band > worst) worst = v.band;
        t += 25000000ull;
    }
    CHECK(worst <= PF_BAND_BUSY, "a home met a third at a time peaked at %s",
          pf_band_name((pf_band_t)worst));
}

/* MIRAGE OPENED FROM BOOT (review, 2026-11-30). The engine is reset on the
 * first mount only, and a lens held open is ONE turn - so a first turn that
 * stayed LEARNING for as long as it lasted capped a flood the user was
 * standing in at BUSY, on the very screen whose advice says "stay here to
 * confirm". Learning now ends with time too. */
static void test_flood_held_open_from_boot_can_still_alarm(void)
{
    banner("flood: Mirage held open from boot learns, then judges");
    pf_engine_t e;
    pf_verdict_t v;
    pf_context_t hop = fctx(77);
    pf_reset(&e);
    pf_turn_begin(&e);
    uint64_t t = 0;
    /* Forty seconds of an ordinary home, nothing else. */
    while (t < 40000000ull) {
        for (unsigned i = 0; i < 13; i++) {
            uint8_t b[6];
            real_bssid(b, i, 1);
            char name[16];
            snprintf(name, sizeof(name), "Home-%u", i);
            pf_observe(&e, b, name, (uint8_t)strlen(name), t);
            t += 150000ull;
        }
    }
    pf_evaluate(&e, &hop, &v);
    CHECK((v.notes & PF_NOTE_LEARNING) == 0, "forty seconds in, it has learned");
    CHECK(v.band <= PF_BAND_BUSY, "and the home alone is not a flood (%s)",
          pf_band_name(v.band));
    /* ...then a flood starts while the user watches. */
    for (unsigned k = 0; k < 3; k++) {
        for (unsigned i = 0; i < 200; i++) {
            uint8_t b[6] = { 0x02, 0x11, 0x22, (uint8_t)k, (uint8_t)i, 0x01 };
            char name[20];
            snprintf(name, sizeof(name), "FreeWiFi-%u-%u", k, i);
            pf_observe(&e, b, name, (uint8_t)strlen(name), t);
            t += 25000ull;
        }
    }
    pf_evaluate(&e, &hop, &v);
    CHECK(v.band >= PF_BAND_SUSPICIOUS,
          "a flood on the screen held open from boot alarms (got %s, score %u)",
          pf_band_name(v.band), v.score);
}

/* HOURS IN THE ROTATION (review, 2026-11-30). With the table persisting,
 * the composition families were ratios over LIFETIME totals and the prefix
 * table never let anything go: a long day on a busy street filled all 32
 * prefixes and diluted a flood's software addresses to nothing. */
static void test_flood_hours_in_the_rotation_do_not_blunt_it(void)
{
    banner("flood: a long day on a busy street does not blunt the flood");
    pf_engine_t e;
    pf_verdict_t v;
    pf_context_t hop = fctx(77);
    pf_reset(&e);
    uint64_t t = 0;
    /* 600 laps (five hours) of a street whose phones and cars bring a few
     * new names from ever-new vendors each lap. */
    for (unsigned lap = 0; lap < 600; lap++) {
        pf_turn_begin(&e);
        for (unsigned i = 0; i < 4; i++) {
            const unsigned id = lap * 4u + i;
            uint8_t b[6] = { (uint8_t)(0x10 + (id % 40u) * 4u), 0x50,
                             (uint8_t)(id >> 8), (uint8_t)id, 0x33, 0x01 };
            char name[20];
            snprintf(name, sizeof(name), "Street-%u", id);
            for (unsigned r = 0; r < 4; r++) {
                pf_observe(&e, b, name, (uint8_t)strlen(name), t);
                t += 300000ull;
            }
        }
        pf_evaluate(&e, &hop, &v);
        t += 25000000ull;
    }
    CHECK(e.n_ouis < PF_MAX_OUI, "the prefix table makes room (%u in use)",
          e.n_ouis);
    pf_turn_begin(&e);
    for (unsigned i = 0; i < 200; i++) {
        uint8_t b[6] = { 0x02, 0x11, 0x22, (uint8_t)(i >> 8), (uint8_t)i, 0x01 };
        char name[16];
        snprintf(name, sizeof(name), "FreeWiFi-%u", i);
        pf_observe(&e, b, name, (uint8_t)strlen(name), t);
        t += 25000ull;
    }
    pf_evaluate(&e, &hop, &v);
    CHECK((v.families & PF_FAM_SYNTHETIC) != 0,
          "the flood's software prefix still counts (synthetic %u permil)",
          v.synthetic_permil);
    CHECK(v.band >= PF_BAND_SUSPICIOUS, "and it still alarms (got %s)",
          pf_band_name(v.band));
}


/* A FLOOD TOOL THAT RANDOMISES THE WHOLE ADDRESS.
 *
 * Every name then arrives under its own three-byte prefix, the 32-row
 * prefix table fills on the first 32, and the family that exists to catch
 * made-up addresses used to see 32 of 700. Found by the drill, which is the
 * first fixture in this suite built the way such a tool actually builds a
 * frame. */
/* A FLOOD THAT IS OVER IS NOT EVIDENCE OF THE NEXT ONE. The table keeps the
 * last 128 names whatever their age, and a flood leaves it full of names
 * heard once. From then until a restart, one new network on a made-up
 * address (a phone's hotspot) was SUSPICIOUS: seen on the device four times
 * in the ten minutes after the fake-network drill (2026-12-22). */
static void test_flood_that_is_over_is_forgotten(void)
{
    banner("mirage: names heard once, and long ago, are not a flood now");
    static pf_engine_t e;
    pf_verdict_t v;
    pf_context_t c = fctx(77);
    pf_reset(&e);
    pf_turn_begin(&e);
    char name[24];
    uint8_t b[6];
    uint64_t t = 1000000ull;
    unsigned peak = 0, after = 0, hotspots = 0;
    for (unsigned s = 0; s < 900u; s++) { /* fifteen minutes, by the second */
        if (s && s % 12u == 0u) {
            pf_turn_begin(&e);
        }
        for (unsigned i = 0; i < 6u; i++) { /* the home, all along */
            snprintf(name, sizeof name, "home-%u", i);
            real_bssid(b, i % 3u, i);
            pf_observe_ies(&e, b, name, (uint8_t)strlen(name), 14, t + i * 1000u);
        }
        if (s >= 60u && s < 80u) { /* the flood */
            for (unsigned i = 0; i < 35u; i++) {
                snprintf(name, sizeof name, "fake-%u-%u", s, i);
                bssid_seq(b, s * 35u + i, true);
                pf_observe_ies(&e, b, name, (uint8_t)strlen(name), 3,
                               t + 10000u + i * 20000u);
            }
        }
        if (s >= 240u && s % 60u == 0u) { /* somebody's phone, once */
            snprintf(name, sizeof name, "phone-%u", s);
            bssid_seq(b, 90000u + s * 300u, true);
            pf_observe_ies(&e, b, name, (uint8_t)strlen(name), 14, t + 900000u);
            hotspots++;
        }
        t += 1000000ull;
        c.now_us = t;
        pf_evaluate(&e, &c, &v);
        if (s >= 60u && s < 80u && v.score > peak) {
            peak = v.score;
        }
        if (s >= 240u && v.band >= PF_BAND_SUSPICIOUS) {
            after++;
        }
    }
    CHECK(peak >= 45u, "the flood itself is still a finding (%u)", peak);
    CHECK(hotspots >= 10u, "and the room went on meeting new names (%u)", hotspots);
    CHECK(after == 0, "three minutes later it is over: SUSPICIOUS for %u s of 660", after);
}

static void test_flood_random_prefixes_still_count_as_made_up(void)
{
    banner("flood: a made-up address counts even when its prefix is new every time");
    static pf_engine_t e;
    pf_reset(&e);
    pf_turn_begin(&e);
    uint32_t x = 0xC0FFEEu;
    uint64_t t = 1000000ull;
    for (unsigned i = 0; i < 400u; i++) {
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        const uint8_t mac[6] = { 0x02, (uint8_t)(x >> 24), (uint8_t)(x >> 16),
                                 (uint8_t)(x >> 8), (uint8_t)x, (uint8_t)i };
        char nm[16];
        snprintf(nm, sizeof nm, "net-%04u", i);
        t += 12000;
        pf_observe_ies(&e, mac, nm, (uint8_t)strlen(nm), 3, t);
    }
    e.learned_us = (uint64_t)PF_LEARN_MS * 1000ull;
    pf_context_t ctx = { .dwell_permil = 1000, .bus_yield_permil = 1000,
                         .window_ms = 12000 };
    pf_verdict_t v;
    pf_evaluate(&e, &ctx, &v);
    CHECK(e.n_ouis == PF_MAX_OUI, "the prefix table did fill (%u)", e.n_ouis);
    CHECK(v.synthetic_permil >= 900u, "yet nine in ten names read as made-up (%u)",
          v.synthetic_permil);
    CHECK(v.families & PF_FAM_SYNTHETIC, "and the family fires");

    /* The share is still a share: half real addresses, half made-up. */
    pf_reset(&e);
    pf_turn_begin(&e);
    for (unsigned i = 0; i < 200u; i++) {
        const uint8_t mac[6] = { (uint8_t)((i & 1u) ? 0x02 : 0xAC), (uint8_t)i,
                                 (uint8_t)(i >> 3), 1, 2, (uint8_t)i };
        char nm[16];
        snprintf(nm, sizeof nm, "mix-%04u", i);
        t += 12000;
        pf_observe_ies(&e, mac, nm, (uint8_t)strlen(nm), 3, t);
    }
    pf_evaluate(&e, &ctx, &v);
    CHECK(v.synthetic_permil >= 450u && v.synthetic_permil <= 550u,
          "half and half reads as half (%u)", v.synthetic_permil);
    CHECK(v.synthetic_permil <= 1000u, "never more than all of them");
}

/* THE LISTENING WINDOW (see pharos_flood.h). */
static void test_flood_listening_windows(void)
{
    banner("flood: a listening window closes on the clock, but not on a live flood");
    pf_window_t w;
    memset(&w, 0, sizeof w);
    CHECK(!pf_window_due(&w, 99000000ull, false), "a window that never started is not due");
    CHECK(pf_window_channel(&w) == 0, "and names no channel");

    const uint64_t t0 = 5000000ull;
    pf_window_note(&w, 6, false, t0);
    CHECK(w.start_us == t0, "the first beacon starts it");
    CHECK(!pf_window_due(&w, t0 + PF_WINDOW_US - 1u, false), "not before twelve seconds");
    CHECK(pf_window_due(&w, t0 + PF_WINDOW_US, false), "at twelve seconds, quiet: due");
    CHECK(pf_window_due(&w, t0 + PF_WINDOW_US, true),
          "a finding with no new name arriving does not hold it open");

    /* A flood still arriving holds the window open... */
    pf_window_note(&w, 6, true, t0 + PF_WINDOW_US - 500000ull);
    CHECK(pf_window_live(&w, t0 + PF_WINDOW_US), "a name half a second ago is live");
    CHECK(!pf_window_due(&w, t0 + PF_WINDOW_US, true), "so the window stays open");
    CHECK(pf_window_due(&w, t0 + PF_WINDOW_US, false),
          "but only when the verdict is a finding: new names on a quiet street close it");
    /* ...until it stops... */
    CHECK(!pf_window_live(&w, t0 + PF_WINDOW_US + PF_WINDOW_LIVE_US),
          "three seconds without a new name is no longer live");
    CHECK(pf_window_due(&w, t0 + PF_WINDOW_US + PF_WINDOW_LIVE_US, true),
          "and the window closes");
    /* ...or for ever, which is cut at the cap. */
    pf_window_note(&w, 6, true, t0 + PF_WINDOW_MAX_US - 1000ull);
    CHECK(pf_window_due(&w, t0 + PF_WINDOW_MAX_US, true),
          "a flood that never stops is still cut at a minute");

    /* The channel is where most beacons came from; 0 and 15+ are ignored. */
    memset(&w, 0, sizeof w);
    for (unsigned i = 0; i < 9; i++) pf_window_note(&w, 11, false, t0 + i);
    for (unsigned i = 0; i < 4; i++) pf_window_note(&w, 1, false, t0 + i);
    pf_window_note(&w, 0, false, t0);
    pf_window_note(&w, 200, false, t0);
    CHECK(pf_window_channel(&w) == 11, "the busiest channel is named (%u)",
          (unsigned)pf_window_channel(&w));

    /* Rolling forgets the counts and keeps when the last new name came, so
     * "it stopped N seconds ago" survives the boundary. */
    pf_window_note(&w, 11, true, t0 + 7000000ull);
    pf_window_roll(&w, t0 + PF_WINDOW_US);
    CHECK(w.start_us == t0 + PF_WINDOW_US, "a new window starts at the roll");
    CHECK(pf_window_channel(&w) == 0, "with no beacons yet");
    CHECK(w.last_new_us == t0 + 7000000ull, "and the last new name remembered");

    /* pf_new_names rises by exactly one per never-met name. */
    static pf_engine_t e;
    pf_reset(&e);
    pf_turn_begin(&e);
    const uint8_t mac[6] = { 0xAC, 1, 2, 3, 4, 5 };
    const uint32_t n0 = pf_new_names(&e);
    pf_observe_ies(&e, mac, "one", 3, 9, t0);
    CHECK(pf_new_names(&e) == n0 + 1u, "a new name counts once");
    pf_observe_ies(&e, mac, "one", 3, 9, t0 + 100000ull);
    CHECK(pf_new_names(&e) == n0 + 1u, "the same name again does not");
    pf_observe_ies(&e, mac, "two", 3, 9, t0 + 200000ull);
    CHECK(pf_new_names(&e) == n0 + 2u, "another new name counts");
    CHECK(pf_new_names(NULL) == 0u, "NULL is zero");
}

void test_flood(void)
{
    test_flood_that_is_over_is_forgotten();
    test_flood_random_prefixes_still_count_as_made_up();
    test_flood_listening_windows();
    test_flood_a_rate_falls_as_the_span_grows();
    test_flood_the_urban_guard_is_load_bearing();
    test_flood_a_home_in_the_rotation_is_not_a_flood();
    test_flood_held_open_from_boot_can_still_alarm();
    test_flood_partial_discovery_is_not_a_flood();
    test_flood_hours_in_the_rotation_do_not_blunt_it();
    test_flood_unmeasured_window_is_not_a_rate();
    test_flood_beacon_poverty();
    test_flood_rate_needs_a_real_denominator();

    banner("flood: beacon / SSID spam");
    pf_engine_t e;
    pf_verdict_t v;
    pf_context_t camped = fctx(1000);

    /* Quiet: a handful of persistent networks. */
    pf_reset(&e);
    for (unsigned round = 0; round < 30; round++) {
        for (unsigned i = 0; i < 4; i++) {
            uint8_t b[6];
            real_bssid(b, i, 1);
            char name[16];
            snprintf(name, sizeof(name), "Home-%u", i);
            pf_observe(&e, b, name, (uint8_t)strlen(name), 1000000ull * round + i);
        }
    }
    pf_evaluate(&e, &camped, &v);
    CHECK(v.band <= PF_BAND_BUSY, "four persistent networks are quiet (got %s)",
          pf_band_name(v.band));
    CHECK_EQ(v.distinct_ssids, 4);

    /* THE false positive: a dense city rooftop - 60 real, persistent networks
     * from many real vendors. Lots of names, but they do not churn and they
     * are not synthetic. Must not alarm. */
    pf_reset(&e);
    for (unsigned round = 0; round < 20; round++) {
        for (unsigned i = 0; i < 60; i++) {
            uint8_t b[6];
            real_bssid(b, i, i % 4);
            char name[24];
            snprintf(name, sizeof(name), "Resident_%02u_5G", i);
            pf_observe(&e, b, name, (uint8_t)strlen(name),
                       1000000ull * round + i * 1000ull);
        }
    }
    pf_evaluate(&e, &camped, &v);
    CHECK(v.band <= PF_BAND_BUSY, "a dense city is BUSY, not a flood (got %s @ %u)",
          pf_band_name(v.band), v.score);
    CHECK(v.notes & PF_NOTE_URBAN, "recognised as urban density");
    CHECK(!(v.families & PF_FAM_EPHEMERAL), "persistent names are not ephemeral");
    CHECK(v.score <= 44, "volume alone cannot pass BUSY (got %u)", v.score);

    /* The attack: hundreds of fabricated names, each beaconed once or twice,
     * from software BSSIDs sharing a prefix. */
    pf_reset(&e);
    static const char *const words[] = { "Free", "Guest", "WiFi", "Net", "Fast",
                                         "Home", "Fibre", "5G", "Café", "Pub" };
    for (unsigned i = 0; i < 300; i++) {
        uint8_t b[6];
        bssid_seq(b, i, true);
        char name[24];
        snprintf(name, sizeof(name), "%s_%s_%03u", words[i % 10], words[(i / 10) % 10], i);
        /* Each name beaconed just twice across a short, fast window. */
        pf_observe(&e, b, name, (uint8_t)strlen(name), 5000000ull + i * 20000ull);
        pf_observe(&e, b, name, (uint8_t)strlen(name), 5000000ull + i * 20000ull + 500);
    }
    pf_evaluate(&e, &camped, &v);
    CHECK_EQ(v.band, PF_BAND_FLOOD_LIKELY);
    CHECK(v.families & PF_FAM_VOLUME, "volume family");
    CHECK(v.families & PF_FAM_EPHEMERAL, "ephemeral family");
    CHECK(v.families & PF_FAM_SYNTHETIC, "synthetic family");
    CHECK(v.notes & PF_NOTE_TABLE_FULL, "the flood overran the table, and it is noted");
    CHECK(v.score <= v.ceiling, "within ceiling");
    CHECK(v.synthetic_permil > 900, "nearly all names on software BSSIDs");

    /* Same flood, hopping: the churn claim is weakened, so it must not reach
     * the alarm band on a hopping receiver. */
    pf_verdict_t vh;
    pf_context_t hopping = fctx(71);
    pf_evaluate(&e, &hopping, &vh);
    CHECK(vh.band < PF_BAND_FLOOD_LIKELY, "hopping cannot alarm a flood (got %s)",
          pf_band_name(vh.band));
    CHECK(pf_ceiling(&hopping) < pf_ceiling(&camped), "ceiling follows dwell");
    CHECK(pf_ceiling(&camped) < 100, "nothing certain");

    /* A short burst is not a rate. */
    pf_reset(&e);
    for (unsigned i = 0; i < 40; i++) {
        uint8_t b[6];
        bssid_seq(b, i, true);
        char name[16];
        snprintf(name, sizeof(name), "burst_%03u", i);
        pf_observe(&e, b, name, (uint8_t)strlen(name), 1000000ull + i * 5000ull);
    }
    pf_evaluate(&e, &camped, &v);
    CHECK(v.notes & PF_NOTE_SHORT, "a sub-second burst is disclosed as short");
    CHECK(v.score <= 49, "cannot alarm on a burst (got %u)", v.score);

    /* Hidden / empty SSIDs are ignored, not counted as names. */
    pf_reset(&e);
    uint8_t b[6];
    real_bssid(b, 0, 0);
    pf_observe(&e, b, "", 0, 1000);
    pf_observe(&e, b, NULL, 0, 2000);
    pf_evaluate(&e, &camped, &v);
    CHECK_EQ(v.distinct_ssids, 0);
    CHECK_EQ(v.band, PF_BAND_QUIET);

    /* Vocabulary. */
    for (int band = PF_BAND_QUIET; band <= PF_BAND_FLOOD_LIKELY; band++) {
        const char *nm = pf_band_name((pf_band_t)band);
        const char *ad = pf_band_advice((pf_band_t)band);
        CHECK(nm && *nm && ad && *ad, "band %d described", band);
        CHECK_BAND_WORD(nm);
    }
}

/* ----------------------------------------------------------------- opsec */

/* Grade the range's flood scenario with the real Watch engine, camped and
 * hopping, then assess the footprint - exactly as the Footprint lens will. */
static void watch_pair(pw_verdict_t *camped, pw_verdict_t *hopping, uint16_t intensity)
{
    pr_range_t r;
    pr_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.scenario = PR_SCENARIO_DEAUTH_FLOOD;
    cfg.seed = 0xABCD;
    cfg.intensity = intensity;
    pr_range_init(&r, &cfg);
    pw_engine_t eng;
    pw_reset(&eng);
    pharos_event_t ev;
    uint64_t last = 0;
    while (pr_range_next(&r, &ev)) {
        pw_observe(&eng, &ev.u.dot11, ev.t_us);
        last = ev.t_us;
    }
    pw_context_t c = { .dwell_permil = 1000, .bus_yield_permil = 1000, .window_ms = 12000 };
    pw_context_t h = { .dwell_permil = 71, .bus_yield_permil = 1000, .window_ms = 12000 };
    pw_evaluate(&eng, last, &c, camped);
    pw_evaluate(&eng, last, &h, hopping);
}

void test_opsec(void)
{
    for (int g = PO_GRADE_GHOST; g <= PO_GRADE_BLARING; g++) {
        CHECK_BAND_WORD(po_grade_name((po_grade_t)g));
    }
    banner("opsec: how detectable is this attack?");
    pw_verdict_t camped, hopping;
    po_report_t r;

    watch_pair(&camped, &hopping, 800);
    po_assess(&camped, &hopping, &r);

    /* The range flood is broadcast + spoofed + high-rate, so a camped defender
     * alarms and the footprint is loud. */
    CHECK(camped.band == PW_BAND_LIKELY, "the range flood alarms a camped defender");
    CHECK(r.grade >= PO_GRADE_LOUD, "a broadcast flood is loud (got %s)",
          po_grade_name(r.grade));
    CHECK_EQ(r.camped_score, camped.score);
    CHECK_EQ(r.hopping_score, hopping.score);

    /* The single most useful OPSEC fact: loud when watched, missed when the
     * defender is hopping. */
    CHECK(hopping.band <= PW_BAND_SUSPICIOUS, "hopping does not alarm on it");
    CHECK(r.invisible_to_hoppers, "footprint flags that hoppers miss it");
    CHECK(r.stealth_gap > 0, "camping costs the attacker real visibility");
    CHECK_EQ(r.stealth_gap, camped.score - hopping.score);

    /* The dominant tell must be one an operator can act on, and the guidance
     * must name it. */
    CHECK(r.dominant_tell != PO_TELL_NONE, "a dominant tell is identified");
    CHECK(r.tell_name && *r.tell_name, "the tell is named: %s", r.tell_name);
    CHECK(r.guidance && strlen(r.guidance) > 20, "actionable guidance present");

    /* Monotonicity: a louder attack is never assessed as quieter. */
    pw_verdict_t c2, h2;
    po_report_t r2;
    watch_pair(&c2, &h2, 200); /* gentler */
    po_assess(&c2, &h2, &r2);
    CHECK(r2.camped_score <= r.camped_score, "gentler attack scores no higher");
    CHECK(r2.grade <= r.grade, "gentler attack is no louder");

    /* A ghost: nothing observed at all grades GHOST, not an error. */
    pw_verdict_t empty;
    memset(&empty, 0, sizeof(empty));
    po_assess(&empty, &empty, &r2);
    CHECK_EQ(r2.grade, PO_GRADE_GHOST);
    CHECK(!r2.invisible_to_hoppers, "a ghost is not 'invisible to hoppers' - it is invisible to all");
    /* AND IT BLAMES NOBODY.
     *
     * Every component is zero, so there is no family to name - and the
     * Footprint lens prints tell_name in a detail row on EVERY frame, whether
     * or not anything was heard. The tie-breaks in dominant_tell() use >=, so
     * the zero guard is the only thing stopping 0 >= 0 from electing the last
     * >= branch: drop it and a silent room reports "forged identity ...
     * loudest", in red, with nothing behind it. */
    CHECK_EQ(r2.dominant_tell, PO_TELL_NONE);
    CHECK(strcmp(r2.tell_name, po_tell_name(PO_TELL_NONE)) == 0,
          "a ghost names no tell (got \"%s\")", r2.tell_name);
    CHECK(strstr(r2.guidance, "No single family dominates") != NULL,
          "ghost guidance claims no family it cannot show");

    /* Null hopping side is handled: worst-case still assessable. */
    po_assess(&camped, NULL, &r2);
    CHECK_EQ(r2.grade, r.grade);
    CHECK_EQ(r2.hopping_score, 0);
    CHECK(!r2.invisible_to_hoppers, "cannot claim hopper-invisibility without the hopping view");

    /* Null camped side is refused honestly. */
    po_assess(NULL, &hopping, &r2);
    CHECK(strstr(r2.headline, "cannot judge") != NULL, "no camped view is disclosed");

    /* Vocabulary. */
    for (int g = PO_GRADE_GHOST; g <= PO_GRADE_BLARING; g++) {
        CHECK(po_grade_name((po_grade_t)g)[0] != '?', "grade %d named", g);
    }
    for (int t = PO_TELL_NONE; t <= PO_TELL_REASON; t++) {
        CHECK(po_tell_name((po_tell_t)t)[0] != '\0', "tell %d named", t);
    }
    /* OPSEC guidance is defensive - it explains detectability, never how to
     * evade. A greppable guard against the tool's purpose drifting. */
    static const po_tell_t tells[] = { PO_TELL_RATE, PO_TELL_SHAPE,
                                       PO_TELL_FORGERY, PO_TELL_AFTERMATH,
                                       PO_TELL_REASON, PO_TELL_NONE };
    for (unsigned i = 0; i < sizeof(tells) / sizeof(tells[0]); i++) {
        pw_verdict_t fake;
        memset(&fake, 0, sizeof(fake));
        fake.score = 80;
        fake.families = 0x7;
        switch (tells[i]) {
        case PO_TELL_RATE:     fake.c_rate = 40; break;
        case PO_TELL_SHAPE:    fake.c_shape = 22; break;
        case PO_TELL_FORGERY:  fake.c_forgery = 30; break;
        case PO_TELL_AFTERMATH: fake.c_aftermath = 18; break;
        case PO_TELL_REASON:   fake.c_reason = 10; break;
        default: break;
        }
        po_assess(&fake, NULL, &r2);
        /* The loop's own premise, asserted: the family carrying the points is
         * the family named - and a verdict carrying none names none. */
        CHECK_EQ(r2.dominant_tell, tells[i]);
        CHECK(strstr(r2.guidance, "evade") == NULL, "guidance never coaches evasion");
        CHECK(strstr(r2.guidance, "avoid detection") == NULL, "guidance is defensive");
    }
}

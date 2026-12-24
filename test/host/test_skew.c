/* Clock skew: which physical radio is behind a name.
 *
 * The refusals matter as much as the findings here. This engine can accuse an
 * access point of having been replaced, and a false accusation sends somebody
 * looking for an attacker who does not exist.
 */
#include <stdint.h>
#include <string.h>

#include "pharos_skew.h"
#include "test_support.h"

#define SEC 1000000ull

static void mk(uint8_t out[6], uint8_t last)
{
    const uint8_t b[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0x00 };
    memcpy(out, b, 6);
    out[5] = last;
}

/* Feed `secs` seconds of beacons from a radio whose clock runs `ppm` fast,
 * starting at local time `t0`, with `jitter_us` of one-sided reception delay
 * on all but the first beacon of each second. */
/* Returns the local time AND the AP's own clock where it left off, through
 * `tsf_io`. Continuing a run means continuing BOTH: a first version restarted
 * the TSF from a recomputed value that was 560 us behind where the previous
 * segment actually ended, and that discontinuity read as an enormous skew.
 * The engine was right and the fixture was lying to it. */
static uint64_t feed(psk_engine_t *e, const uint8_t bssid[6], uint64_t t0,
                     unsigned secs, int ppm, uint64_t *tsf_io,
                     unsigned jitter_us)
{
    uint64_t local = t0;
    uint64_t tsf = *tsf_io;
    for (unsigned s = 0; s < secs; s++) {
        for (unsigned k = 0; k < 10u; k++) { /* ten beacons a second */
            /* The first beacon of each second arrives clean; the rest are
             * taxed, which is what reception delay actually looks like. */
            const uint64_t seen = local + (k ? jitter_us : 0u);
            psk_observe(e, bssid, tsf, seen);
            local += 100000ull; /* 100 ms */
            tsf += 100000ull + (uint64_t)(100000ll * ppm / 1000000);
        }
    }
    *tsf_io = tsf;
    return local;
}

static void test_skew_measures_a_crystal(void)
{
    banner("skew: a stable radio has a stable rate");

    psk_engine_t e;
    psk_reset(&e);
    uint8_t ap[6];
    mk(ap, 0x01);

    uint64_t tsf = 5000000ull;
    feed(&e, ap, 10 * SEC, 40, 30, &tsf, 400);

    psk_verdict_t v;
    psk_evaluate(&e, ap, &v);

    CHECK(v.have_skew, "a long enough baseline produces a reading");
    CHECK(!v.changed, "and a steady crystal is never accused");
    CHECK(v.ppm > 20 && v.ppm < 40, "the rate is about right (%d ppm)", v.ppm);
    CHECK(v.span_s >= 20, "over a real span (%us)", v.span_s);
}

static void test_skew_refuses_a_short_baseline(void)
{
    banner("skew: ten parts per million over five seconds is jitter");

    /* THE HONEST REFUSAL. Fifty microseconds of drift is well inside the
     * reception delay, so a verdict here would be a measurement of how busy
     * the CPU was. */
    psk_engine_t e;
    psk_reset(&e);
    uint8_t ap[6];
    mk(ap, 0x02);

    uint64_t tsf = 5000000ull;
    feed(&e, ap, 10 * SEC, 5, 30, &tsf, 400);

    psk_verdict_t v;
    psk_evaluate(&e, ap, &v);
    CHECK(!v.have_skew, "no reading from a short baseline");
    CHECK(v.measuring, "but it says it is still measuring");
    CHECK(!v.changed, "and accuses nobody");
}

static void test_skew_catches_a_swapped_radio(void)
{
    banner("skew: the crystal behind a name changed");

    /* THE FINDING. One BSSID, two oscillators - which is what an evil twin
     * that has cloned a BSSID actually is. */
    psk_engine_t e;
    psk_reset(&e);
    uint8_t ap[6];
    mk(ap, 0x03);

    uint64_t tsf = 5000000ull;
    uint64_t t = feed(&e, ap, 10 * SEC, 40, 12, &tsf, 300);

    psk_verdict_t before;
    psk_evaluate(&e, ap, &before);
    CHECK(before.have_skew && !before.changed, "the real AP is not accused");

    /* Now somebody else starts beaconing as it, with their own crystal. */
    psk_reset(&e);
    tsf = 5000000ull;
    t = feed(&e, ap, 10 * SEC, 40, 12, &tsf, 300);
    /* A DIFFERENT radio: its own crystal, and its own uptime, so the clock
     * jumps as well as changing rate. That is what a clone looks like. */
    uint64_t other = 900000000ull;
    /* Long enough for the new rate to be seen twice: a jump alone is what a
     * reboot looks like, so it starts the measurement over rather than
     * accusing anybody. */
    feed(&e, ap, t + SEC, 100, 70, &other, 300);

    psk_verdict_t v;
    psk_evaluate(&e, ap, &v);
    CHECK(v.changed, "a different oscillator is noticed");
    CHECK(v.to_ppm != v.from_ppm, "and both rates are reported");
}

static void test_skew_thermal_drift_is_not_an_attack(void)
{
    banner("skew: a couple of ppm of warming is not a second radio");

    /* THE NEGATIVE THIS EXISTS FOR. Crystals drift with temperature - an AP
     * that has just been switched on warms up over minutes. Accusing it would
     * mean every device in the world is an evil twin shortly after boot. */
    psk_engine_t e;
    psk_reset(&e);
    uint8_t ap[6];
    mk(ap, 0x04);

    uint64_t tsf = 5000000ull;
    uint64_t t = feed(&e, ap, 10 * SEC, 40, 14, &tsf, 300);
    /* The SAME radio, warming: the rate shifts a little, the clock does not
     * jump, because it never stopped counting. */
    feed(&e, ap, t, 40, 18, &tsf, 300);

    psk_verdict_t v;
    psk_evaluate(&e, ap, &v);
    CHECK(!v.changed, "four ppm of drift is not an accusation");
}

static void test_skew_unknown_and_empty(void)
{
    banner("skew: nothing seen, nothing claimed");

    psk_engine_t e;
    psk_reset(&e);
    uint8_t ap[6];
    mk(ap, 0x05);

    psk_verdict_t v;
    psk_evaluate(&e, ap, &v);
    CHECK(!v.have_skew, "an unseen BSSID has no skew");
    CHECK(!v.measuring, "and is not even measuring");
    CHECK(!v.changed, "and is not accused");
    CHECK(!psk_any_changed(&e), "and neither is anybody else");

    /* A zero timestamp is a frame we could not parse, not a clock at zero. */
    psk_observe(&e, ap, 0, 12345678ull);
    psk_evaluate(&e, ap, &v);
    CHECK(!v.measuring, "an unparsed timestamp is not a sample");
}

static void test_skew_table_is_bounded(void)
{
    banner("skew: a busy site does not overrun the table");

    psk_engine_t e;
    psk_reset(&e);
    for (unsigned i = 0; i < PSK_MAX_APS * 3u; i++) {
        uint8_t ap[6];
        mk(ap, (uint8_t)i);
        psk_observe(&e, ap, 5000000ull + i, 10 * SEC + i);
    }
    CHECK(e.n <= PSK_MAX_APS, "the table holds (%u)", e.n);
}

static void test_skew_survives_a_hostile_tsf(void)
{
    banner("skew: a TSF a stranger chose must not overflow the fit");
    /* A BEACON IS UNAUTHENTICATED AND ITS TIMESTAMP IS SIXTY-FOUR BITS WIDE.
     *
     * The offset stored here is (their timestamp) minus (our uptime), and the
     * fit subtracts two offsets and multiplies by a million - both signed.
     * Fed a TSF near the top of its range that is signed overflow, which is
     * undefined behaviour, and the fabricated answer is a "the clock changed"
     * finding against whichever BSSID the sender named.
     *
     * Run the suite under -fsanitize=undefined and this is the test that
     * catches it coming back. */
    const uint8_t bssid[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 };
    psk_engine_t e;
    psk_verdict_t v;

    /* The extremes, alternating, one beacon per bucket. */
    psk_reset(&e);
    uint64_t seen = 1000000ull;
    for (unsigned i = 0; i < PSK_SLOTS * 2u; i++) {
        psk_observe(&e, bssid, (i & 1u) ? (uint64_t)INT64_MAX : 1ull, seen);
        seen += 1000000ull * PSK_BUCKET_S;
    }
    psk_evaluate(&e, bssid, &v);
    CHECK(v.ppm >= -100000 && v.ppm <= 100000,
          "ppm escaped its clamp at %d", (int)v.ppm);
    CHECK(v.from_ppm >= -100000 && v.from_ppm <= 100000, "from_ppm escaped");
    CHECK(v.to_ppm >= -100000 && v.to_ppm <= 100000, "to_ppm escaped");

    /* The whole unsigned range, including values that read as negative once
     * cast to int64 - which is how the subtraction is actually done. */
    psk_reset(&e);
    seen = 1000000ull;
    const uint64_t nasty[] = {
        1ull, (uint64_t)INT64_MAX, UINT64_MAX, UINT64_MAX / 2ull,
        (uint64_t)INT64_MAX + 1ull, 2ull, UINT64_MAX - 1ull, 3ull,
        (uint64_t)INT64_MAX - 1ull, 4ull, UINT64_MAX / 4ull, 5ull,
    };
    for (unsigned i = 0; i < sizeof nasty / sizeof nasty[0]; i++) {
        psk_observe(&e, bssid, nasty[i], seen);
        seen += 1000000ull * PSK_BUCKET_S;
    }
    psk_evaluate(&e, bssid, &v);
    CHECK(v.ppm >= -100000 && v.ppm <= 100000,
          "ppm escaped its clamp at %d on the unsigned range", (int)v.ppm);

    /* AND THE BOUND MUST NOT HAVE SWALLOWED THE REAL SIGNAL. An ordinary
     * access point, whose timestamp tracks our own clock, is still measured. */
    psk_reset(&e);
    uint64_t tsf = 500000ull;
    uint64_t local = 1000000ull;
    (void)feed(&e, bssid, local, 30u, 0, &tsf, 0u);
    psk_evaluate(&e, bssid, &v);
    CHECK(v.have_skew || v.measuring,
          "a plausible access point must still be measurable");
}


/* THE BENCH THAT CRIED TWIN (2026-11-30). On the device, Twin's first row
 * read "clock behind name -9>-38" in red over an ordinary home router, and
 * the finding latches for the session. The fixtures above hear ten beacons a
 * second with one clean one in each; the device hears an access point a
 * couple of times per channel sweep, stamps it with esp_timer after the
 * callback (while the panel is being painted), and in the watchtower gets
 * five seconds of every thirty. This is that, for a steady crystal. */
static uint32_t s_lcg = 12345u;
static uint32_t lcg(void) { s_lcg = s_lcg * 1103515245u + 12345u; return s_lcg >> 8; }

static void test_skew_a_hopping_rotation_is_not_a_twin(void)
{
    banner("skew: a steady router, heard the way the device hears it");
    unsigned false_alarms = 0;
    for (unsigned trial = 0; trial < 40; trial++) {
        psk_engine_t e;
        psk_reset(&e);
        uint8_t ap[6];
        mk(ap, (uint8_t)(0x40 + trial));
        const int ppm = (int)(lcg() % 41u) - 20;      /* -20..+20 ppm */
        uint64_t tsf0 = 777000000ull + lcg();
        const uint64_t t0 = 30 * SEC;
        /* Fifteen minutes. */
        for (uint64_t t = t0; t < t0 + 900 * SEC; t += 102400ull) {
            /* The watchtower: this watch holds the radio 5 s of every 30. */
            if (((t - t0) / SEC) % 30u >= 5u) continue;
            /* Hopping 13 channels at ~200 ms: on this AP's channel about
             * one visit in thirteen. */
            if (((t / 200000ull) % 13u) != 3u) continue;
            /* Most beacons on the right channel are still missed or late. */
            if (lcg() % 3u == 0u) continue;
            const uint64_t tsf = tsf0 + (t - t0) +
                (uint64_t)((int64_t)(t - t0) * ppm / 1000000);
            /* Delivery delay: 0.2-4 ms, never zero. */
            const uint64_t seen = t + 200u + lcg() % 3800u;
            psk_observe(&e, ap, tsf, seen);
        }
        psk_verdict_t v;
        psk_evaluate(&e, ap, &v);
        if (v.changed) {
            false_alarms++;
        }
    }
    CHECK(false_alarms == 0, "%u of 40 steady routers accused of being swapped",
          false_alarms);
}


/* ...and the confirmation rule must still catch the clone that is careful
 * about its uptime: it carries on from the real AP's TSF, so nothing jumps,
 * but its crystal is its own. */
static void test_skew_a_synchronised_clone_is_still_caught(void)
{
    banner("skew: a clone that copies the clock but not the crystal");
    psk_engine_t e;
    psk_reset(&e);
    uint8_t ap[6];
    mk(ap, 0x77);
    uint64_t tsf = 5000000ull;
    uint64_t t = feed(&e, ap, 10 * SEC, 60, 8, &tsf, 300);
    psk_verdict_t v;
    psk_evaluate(&e, ap, &v);
    CHECK(v.have_skew && !v.changed, "the real AP, measured, is not accused");
    /* The clone picks up exactly where the real one left off. */
    feed(&e, ap, t, 180, 70, &tsf, 300);
    psk_evaluate(&e, ap, &v);
    CHECK(v.changed, "a second crystal under the same clock is still found");
}

/* What reception through a busy receiver looks like: every frame is stamped
 * late, by a little most of the time and by milliseconds now and then
 * (another task had the processor). Never early. */
static uint32_t skew_rng(uint32_t *s)
{
    *s ^= *s << 13;
    *s ^= *s >> 17;
    *s ^= *s << 5;
    return *s;
}

static uint64_t feed_busy(psk_engine_t *e, const uint8_t bssid[6], uint64_t t0, unsigned secs,
                          int ppm, uint64_t *tsf_io, uint32_t *rng)
{
    uint64_t local = t0;
    uint64_t tsf = *tsf_io;
    for (unsigned s = 0; s < secs; s++) {
        for (unsigned k = 0; k < 10u; k++) {
            uint64_t late = 150u + skew_rng(rng) % 200u;
            if (skew_rng(rng) % 100u < 4u) {
                late += 1000u + skew_rng(rng) % 5000u;
            }
            psk_observe(e, bssid, tsf, local + late);
            local += 100000ull;
            tsf += 100000ull + (uint64_t)(100000ll * ppm / 1000000);
        }
    }
    *tsf_io = tsf;
    return local;
}

/* THE WRONG END OF THE BUCKET, found reading the engine 2026-12-23. The
 * header argues for keeping the sample that was delayed LEAST. The offset
 * is (their clock) minus (ours), and a late stamp makes ours larger - so
 * the least delayed sample is the LARGEST offset, and the engine kept the
 * smallest: the most delayed frame in every bucket. One stall of a few
 * milliseconds at either end of the window is a hundred parts per million
 * that no crystal produced. */
static void test_skew_fix_the_least_delayed_sample(void)
{
    banner("skew: a busy receiver does not change anybody's crystal");
    psk_engine_t e;
    uint8_t ap[6];
    mk(ap, 0x21);
    unsigned accused = 0, wild = 0, read = 0;
    for (uint32_t seed = 1; seed <= 20; seed++) {
        uint32_t rng = seed * 2654435761u;
        uint64_t tsf = 5000000ull, t = 10 * SEC;
        psk_reset(&e);
        for (unsigned minute = 0; minute < 20; minute++) {
            t = feed_busy(&e, ap, t, 60, 12, &tsf, &rng);
            psk_verdict_t v;
            psk_evaluate(&e, ap, &v);
            if (v.have_skew) {
                read++;
                if (v.ppm < 12 - 6 || v.ppm > 12 + 6) {
                    wild++;
                }
            }
        }
        psk_verdict_t v;
        psk_evaluate(&e, ap, &v);
        accused += (v.changed || v.two_clocks) ? 1u : 0u;
    }
    CHECK(accused == 0, "one steady crystal, twenty minutes, twenty times: accused in %u",
          accused);
    CHECK(read >= 380 && wild == 0, "and of %u readings, %u were more than 6 ppm out", read,
          wild);

    /* THE TWIN: through the same receiver, a different radio is still a
     * different radio. */
    unsigned caught = 0;
    for (uint32_t seed = 1; seed <= 20; seed++) {
        uint32_t rng = seed * 2654435761u;
        uint64_t tsf = 5000000ull, other = 900000000ull;
        psk_reset(&e);
        uint64_t t = feed_busy(&e, ap, 10 * SEC, 300, 12, &tsf, &rng);
        (void)feed_busy(&e, ap, t + SEC, 300, 70, &other, &rng);
        psk_verdict_t v;
        psk_evaluate(&e, ap, &v);
        caught += v.changed ? 1u : 0u;
    }
    CHECK(caught == 20, "a swapped radio through a busy receiver: caught in %u of 20", caught);
}

/* ONLY A BEACON IS A CLOCK READING, seen by a reviewer 2026-12-22. The lens
 * handed over every frame that carries a timestamp, and a probe response
 * carries one too - stamped, on a great many access points, when the reply
 * was queued and not when it left. A reply that waited 400 ms is a second
 * timeline behind the same address, and two of those in a minute was "two
 * at once" in red against a router doing nothing wrong. */
static void test_skew_fix_only_beacons_are_measured(void)
{
    banner("skew: a probe response is not a clock reading");
    psk_engine_t e;
    psk_reset(&e);
    pharos_ev_dot11_t f;
    memset(&f, 0, sizeof(f));
    mk(f.a3, 0x22);
    f.type = PHAROS_FT_MGMT;
    uint64_t tsf = 5000000ull, local = 10 * SEC;
    for (unsigned s = 0; s < 240; s++) {
        for (unsigned k = 0; k < 10u; k++) {
            f.subtype = PHAROS_ST_BEACON;
            f.tsf = tsf;
            psk_observe_frame(&e, &f, local + 200u);
            if (k == 5u && s % 5u == 0u) {
                f.subtype = PHAROS_ST_PROBE_RESP;
                f.tsf = tsf - 400000ull;
                psk_observe_frame(&e, &f, local + 3000u);
            }
            local += 100000ull;
            tsf += 100000ull + 1ull; /* ten parts per million fast */
        }
    }
    psk_verdict_t v;
    psk_evaluate(&e, f.a3, &v);
    CHECK(!v.two_clocks && !v.changed, "a router answering probes: %s",
          v.two_clocks ? "two clocks at once" : v.changed ? "changed" : "steady");
    CHECK(v.have_skew && v.ppm >= 8 && v.ppm <= 12, "and its crystal is measured: %s %d ppm",
          v.have_skew ? "read" : "not read", (int)v.ppm);
    /* Nothing but probe responses is nothing to measure. */
    psk_reset(&e);
    f.subtype = PHAROS_ST_PROBE_RESP;
    for (unsigned s = 0; s < 120; s++) {
        f.tsf = 5000000ull + (uint64_t)s * SEC;
        psk_observe_frame(&e, &f, 10 * SEC + (uint64_t)s * SEC);
    }
    psk_evaluate(&e, f.a3, &v);
    CHECK(!v.have_skew && !v.measuring && v.samples == 0, "probe responses alone were measured");
    psk_observe_frame(&e, NULL, SEC);
    psk_observe_frame(NULL, &f, SEC);
}

void test_skew(void)
{
    test_skew_fix_the_least_delayed_sample();
    test_skew_fix_only_beacons_are_measured();
    test_skew_survives_a_hostile_tsf();
    test_skew_measures_a_crystal();
    test_skew_refuses_a_short_baseline();
    test_skew_catches_a_swapped_radio();
    test_skew_thermal_drift_is_not_an_attack();
    test_skew_unknown_and_empty();
    test_skew_table_is_bounded();
    test_skew_a_hopping_rotation_is_not_a_twin();
    test_skew_a_synchronised_clone_is_still_caught();
}

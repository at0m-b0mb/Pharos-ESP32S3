/* Pharos host tests - the acoustic engine.
 *
 * Written to attack it. Every positive has a benign twin that must NOT fire:
 *
 *   a loud room       -> broadband energy must not read as a beacon
 *   a one-off clatter -> a tone that does not repeat must not reach the top
 *   a dead microphone -> silence must be reported as DEAF, never as QUIET,
 *                        because "I heard nothing" and "I cannot hear" are
 *                        different answers and only one of them is reassuring
 */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "pharos_acoustic.h"
#include "test_support.h"

#define RATE 48000u
#define WIN  480u /* 10 ms */

/* A window of one pure tone at `hz`, amplitude 0..32767. */
static void tone(int16_t *buf, unsigned n, double hz, double amp, double *phase)
{
    for (unsigned i = 0; i < n; i++) {
        buf[i] = (int16_t)(amp * sin(*phase));
        *phase += 2.0 * M_PI * hz / (double)RATE;
        if (*phase > 2.0 * M_PI) *phase -= 2.0 * M_PI;
    }
}

/* Deterministic broadband noise - a room, a fan, a hand on a desk. */
static void noise(int16_t *buf, unsigned n, double amp, uint32_t *rng)
{
    for (unsigned i = 0; i < n; i++) {
        *rng ^= *rng << 13; *rng ^= *rng >> 17; *rng ^= *rng << 5;
        const double u = ((double)(*rng % 20001u) - 10000.0) / 10000.0;
        buf[i] = (int16_t)(amp * u);
    }
}

static void silence(int16_t *buf, unsigned n) { memset(buf, 0, n * sizeof(int16_t)); }

/* ---------------------------------------------------------------------- */

static void test_acoustic_quiet_room(void)
{
    banner("acoustic: a quiet room is quiet, not a finding");
    pac_engine_t e; pac_verdict_t v;
    pac_reset(&e);
    int16_t buf[WIN];
    uint32_t rng = 1;
    double ph = 0;
    /* Faint audible life, nothing ultrasonic. */
    for (int i = 0; i < 24; i++) {
        noise(buf, WIN, 300.0, &rng);
        tone(buf, WIN, 1000.0, 0.0, &ph); /* keeps phase advancing */
        pac_observe(&e, buf, WIN, RATE);
    }
    pac_evaluate(&e, &v);
    CHECK(v.band <= PAC_BAND_TRACE, "a quiet room must not alarm (got %s/%u)",
          pac_band_name(v.band), v.score);
    CHECK((v.families & PAC_FAM_PERSISTENT) == 0, "nothing persistent here");
}

/* THE ONE THAT MATTERS. A real 19 kHz beacon, repeating. */
static void test_acoustic_beacon(void)
{
    banner("acoustic: a repeating 19 kHz tone is a beacon");
    pac_engine_t e; pac_verdict_t v;
    pac_reset(&e);
    int16_t buf[WIN];
    uint32_t rng = 7;
    double ph = 0;

    /* Learn the room first, so the tone has a floor to stand out from. */
    for (int i = 0; i < 12; i++) {
        noise(buf, WIN, 200.0, &rng);
        pac_observe(&e, buf, WIN, RATE);
    }
    /* Then the beacon, present in most windows the way a repeating tone is. */
    for (int i = 0; i < 28; i++) {
        noise(buf, WIN, 200.0, &rng);
        if (i % 4 != 3) {
            int16_t t[WIN];
            tone(t, WIN, 19000.0, 6000.0, &ph);
            for (unsigned k = 0; k < WIN; k++) buf[k] = (int16_t)(buf[k] + t[k]);
        }
        pac_observe(&e, buf, WIN, RATE);
    }
    pac_evaluate(&e, &v);

    CHECK(v.strongest == PAC_BAND_19K, "the right band was picked (got %s)",
          pac_probe_name(v.strongest));
    CHECK(v.band >= PAC_BAND_PRESENT, "a real beacon must register (got %s/%u)",
          pac_band_name(v.band), v.score);
    CHECK(v.families & PAC_FAM_NARROW, "and it must read as a TONE");
    CHECK(v.duty_pct >= 40, "and as repeating (duty %u%%)", v.duty_pct);
    CHECK(v.score <= v.ceiling, "never above its own ceiling");
}

/* THE NEGATIVE THAT JUSTIFIES THE NARROW FAMILY. Broadband noise lifts every
 * probe at once. That is a room, not a beacon, and calling it one would make
 * the whole lens worthless in any real building. */

/* A STEADY OFFICE, FOR A MINUTE. The power in one 10 ms bin of ordinary
 * noise dips to nothing now and then; a floor that only ever drifted
 * quieter ratcheted to silence and every ordinary window was then "9 dB
 * above the floor": TONE PRESENT in 3.5 s, for as long as it ran. */
static void test_acoustic_a_steady_room_is_not_a_tone(void)
{
    banner("acoustic: sixty seconds of a steady room stays quiet");
    pac_engine_t e;
    pac_verdict_t v;
    pac_reset(&e);
    int16_t buf[WIN];
    uint32_t rng = 99u;
    pac_verdict_band_t worst = PAC_BAND_QUIET;
    for (int i = 0; i < 6000; i++) { /* 60 s at 100 windows a second */
        noise(buf, WIN, 300.0, &rng);
        pac_observe(&e, buf, WIN, RATE);
        if ((i % 50) == 0) {
            pac_evaluate(&e, &v);
            if (v.band > worst) worst = v.band;
        }
    }
    CHECK(worst <= PAC_BAND_TRACE, "a steady room peaked at %s", pac_band_name(worst));
    /* ...and a genuine tone over that same room is still heard. Unbroken,
     * it is a tone (see PAC_NOTE_STEADY)... */
    double ph = 0.0;
    for (int i = 0; i < 600; i++) {
        noise(buf, WIN, 300.0, &rng);
        int16_t t[WIN];
        tone(t, WIN, 19000.0, 2500.0, &ph);
        for (unsigned k = 0; k < WIN; k++) buf[k] = (int16_t)(buf[k] + t[k]);
        pac_observe(&e, buf, WIN, RATE);
    }
    pac_evaluate(&e, &v);
    CHECK(v.band == PAC_BAND_PRESENT && (v.notes & PAC_NOTE_STEADY),
          "an unbroken 19 kHz tone over it reads %s (score %u, notes 0x%02x)",
          pac_band_name(v.band), v.score, v.notes);
    /* ...and coming and going, it is a beacon. */
    for (int i = 0; i < 600; i++) {
        noise(buf, WIN, 300.0, &rng);
        if ((i % 100) < 30) {
            int16_t t[WIN];
            tone(t, WIN, 19000.0, 2500.0, &ph);
            for (unsigned k = 0; k < WIN; k++) buf[k] = (int16_t)(buf[k] + t[k]);
        }
        pac_observe(&e, buf, WIN, RATE);
        if ((i % 100) == 29) {
            pac_evaluate(&e, &v);
        }
    }
    CHECK(v.band >= PAC_BAND_PERSISTENT && !(v.notes & PAC_NOTE_STEADY),
          "a 19 kHz tone that comes and goes over it reads %s (score %u, notes 0x%02x)",
          pac_band_name(v.band), v.score, v.notes);
}

static void test_acoustic_broadband_is_not_a_beacon(void)
{
    banner("acoustic: a loud room is not an inaudible beacon");
    pac_engine_t e; pac_verdict_t v;
    pac_reset(&e);
    int16_t buf[WIN];
    uint32_t rng = 99;

    for (int i = 0; i < 12; i++) { noise(buf, WIN, 150.0, &rng); pac_observe(&e, buf, WIN, RATE); }
    for (int i = 0; i < 28; i++) { noise(buf, WIN, 9000.0, &rng); pac_observe(&e, buf, WIN, RATE); }
    pac_evaluate(&e, &v);

    CHECK(v.band < PAC_BAND_BEACON,
          "broadband noise must never reach BEACON (got %s/%u, narrow=%u)",
          pac_band_name(v.band), v.score, v.c_narrow);
}

/* A tone that happens once. Persistence is what separates a beacon from a
 * chair leg, so one burst must not reach the top band however loud it is. */
static void test_acoustic_one_shot_is_not_persistent(void)
{
    banner("acoustic: a tone that does not repeat is not a beacon");
    pac_engine_t e; pac_verdict_t v;
    pac_reset(&e);
    int16_t buf[WIN];
    uint32_t rng = 3;
    double ph = 0;

    for (int i = 0; i < 12; i++) { noise(buf, WIN, 200.0, &rng); pac_observe(&e, buf, WIN, RATE); }
    for (int i = 0; i < 28; i++) {
        noise(buf, WIN, 200.0, &rng);
        if (i == 5) { /* exactly one window carries the tone */
            int16_t t[WIN];
            tone(t, WIN, 19000.0, 12000.0, &ph);
            for (unsigned k = 0; k < WIN; k++) buf[k] = (int16_t)(buf[k] + t[k]);
        }
        pac_observe(&e, buf, WIN, RATE);
    }
    pac_evaluate(&e, &v);
    CHECK(v.band < PAC_BAND_BEACON, "one burst is not a beacon (got %s/%u)",
          pac_band_name(v.band), v.score);
    CHECK(v.duty_pct < 40, "and its duty is low (%u%%)", v.duty_pct);
}

/* A dead microphone must say DEAF. "I heard nothing" and "I cannot hear" are
 * different answers, and reporting the second as the first is the single most
 * dishonest thing a detector can do. */
static void test_acoustic_deaf_is_not_quiet(void)
{
    banner("acoustic: silence is reported as deaf, never as all-clear");
    pac_engine_t e; pac_verdict_t v;
    pac_reset(&e);
    int16_t buf[WIN];
    for (int i = 0; i < 20; i++) { silence(buf, WIN); pac_observe(&e, buf, WIN, RATE); }
    pac_evaluate(&e, &v);
    CHECK(v.notes & PAC_NOTE_DEAF, "the dead capture path is disclosed");
    CHECK_EQ(v.ceiling, 0);
    CHECK_EQ(v.score, 0);
}

/* Above Nyquist a probe cannot mean anything, and the engine must not pretend
 * otherwise - the 21 kHz probe is near the edge of what this path can hear. */
static void test_acoustic_edge_of_hearing_is_capped(void)
{
    banner("acoustic: the top probe cannot carry a verdict on its own");
    pac_engine_t e; pac_verdict_t v;
    pac_reset(&e);
    int16_t buf[WIN];
    uint32_t rng = 5;
    double ph = 0;

    for (int i = 0; i < 12; i++) { noise(buf, WIN, 200.0, &rng); pac_observe(&e, buf, WIN, RATE); }
    for (int i = 0; i < 28; i++) {
        noise(buf, WIN, 200.0, &rng);
        int16_t t[WIN];
        tone(t, WIN, 21000.0, 9000.0, &ph);
        for (unsigned k = 0; k < WIN; k++) buf[k] = (int16_t)(buf[k] + t[k]);
        pac_observe(&e, buf, WIN, RATE);
    }
    pac_evaluate(&e, &v);
    if (v.strongest == PAC_BAND_21K) {
        CHECK(v.notes & PAC_NOTE_EDGE_OF_HEARING, "the limit is disclosed");
        CHECK(v.score <= 62, "and it is capped there (got %u)", v.score);
    }
}

static void test_acoustic_vocabulary(void)
{
    banner("acoustic: the vocabulary promises nothing it cannot keep");
    for (int b = PAC_BAND_QUIET; b <= PAC_BAND_BEACON; b++) {
        const char *n = pac_band_name((pac_verdict_band_t)b);
        const char *h = pac_band_hint((pac_verdict_band_t)b);
        CHECK(n && *n, "band %d named", b);
        CHECK(h && *h, "band %d has a hint", b);
        CHECK(strlen(h) <= 34, "hint fits the glass: \"%s\" (%u)", h,
              (unsigned)strlen(h));
        CHECK_BAND_WORD(n);
    }
    for (int b = 0; b < PAC_BAND_COUNT; b++) {
        CHECK(pac_probe_hz((pac_band_t)b) > 0, "probe %d has a frequency", b);
        CHECK(pac_probe_name((pac_band_t)b)[0] != '?', "probe %d is named", b);
    }
}

/* No verdict, in any configuration, may exceed its own stated ceiling. */
static void test_acoustic_ceiling_never_exceeded(void)
{
    banner("acoustic: no verdict exceeds its own ceiling");
    uint32_t rng = 11;
    for (int amp = 0; amp <= 16000; amp += 1700) {
        for (int hz = 18000; hz <= 21000; hz += 1000) {
            pac_engine_t e; pac_verdict_t v;
            pac_reset(&e);
            int16_t buf[WIN];
            double ph = 0;
            for (int i = 0; i < 40; i++) {
                noise(buf, WIN, 200.0, &rng);
                int16_t t[WIN];
                tone(t, WIN, (double)hz, (double)amp, &ph);
                for (unsigned k = 0; k < WIN; k++) buf[k] = (int16_t)(buf[k] + t[k]);
                pac_observe(&e, buf, WIN, RATE);
            }
            pac_evaluate(&e, &v);
            CHECK(v.score <= v.ceiling, "score %u > ceiling %u at %d Hz amp %d",
                  v.score, v.ceiling, hz, amp);
            CHECK(v.score <= 100, "in range");
        }
    }
}

static void test_acoustic_verdict_is_held_still(void)
{
    banner("acoustic: a flickering verdict never reaches the glass");

    /* This is the hardware bug. On the device the raw evaluate printed QUIET,
     * TRACE, TONE PRESENT and PERSISTENT within one second, repeatedly, and
     * named a different frequency each time - because it re-decides from the
     * rolling window every tick with no memory of what it last said. */
    pac_hold_t h;
    pac_hold_reset(&h);

    /* Scores are set on every fixture: the kerb derives the band FROM the
     * score, so a verdict naming a band its score does not support is not a
     * case worth testing - it cannot occur. */
    pac_verdict_t first = { .band = PAC_BAND_QUIET, .score = 10,
                            .strongest = PAC_BAND_19K };
    CHECK(pac_hold_apply(&h, &first), "the first verdict shows at once");

    unsigned changes = 0;
    for (unsigned i = 0; i < 40u; i++) {
        pac_verdict_t f = {
            .band = (i & 1u) ? PAC_BAND_PERSISTENT : PAC_BAND_QUIET,
            .score = (uint8_t)((i & 1u) ? 65u : 10u),
            .strongest = (i & 1u) ? PAC_BAND_20K : PAC_BAND_19K,
        };
        if (pac_hold_apply(&h, &f)) changes++;
    }
    CHECK(changes == 0, "alternating noise never reaches the display");

    /* A tone that genuinely settles still gets through, once. */
    changes = 0;
    for (unsigned i = 0; i < PAC_CONFIRM + 2u; i++) {
        pac_verdict_t f = { .band = PAC_BAND_BEACON, .score = 88,
                            .strongest = PAC_BAND_19K };
        if (pac_hold_apply(&h, &f)) changes++;
    }
    CHECK(changes == 1, "a sustained verdict is adopted exactly once");

    pac_verdict_t g = { .band = PAC_BAND_BEACON, .score = 88,
                        .strongest = PAC_BAND_19K };
    pac_hold_apply(&h, &g);
    CHECK(g.band == PAC_BAND_BEACON, "and then it stays");
    CHECK(g.strongest == PAC_BAND_19K, "with the frequency it settled on");

    /* A SCORE PARKED ON A BOUNDARY.
     *
     * The confirm counter alone cannot fix this one: 38/42 straddles the
     * TRACE|PRESENT edge at 40, agrees with itself four times running, and
     * gets adopted. It is what the device actually did after the counter
     * went in. The kerb is what stops it. */
    pac_hold_t k;
    pac_hold_reset(&k);
    pac_verdict_t seed = { .band = PAC_BAND_TRACE, .score = 38,
                           .strongest = PAC_BAND_19K };
    pac_hold_apply(&k, &seed);

    unsigned straddle = 0;
    for (unsigned i = 0; i < 60u; i++) {
        pac_verdict_t f = {
            .band = (i & 1u) ? PAC_BAND_PRESENT : PAC_BAND_TRACE,
            .score = (uint8_t)((i & 1u) ? 42u : 38u),
            .strongest = PAC_BAND_19K,
        };
        if (pac_hold_apply(&k, &f)) straddle++;
    }
    CHECK(straddle == 0, "a score sitting on a band edge does not rattle");

    /* But a reading that clears the kerb is still believed. */
    unsigned rose = 0;
    for (unsigned i = 0; i < PAC_CONFIRM + 2u; i++) {
        pac_verdict_t f = { .band = PAC_BAND_PRESENT, .score = 52,
                            .strongest = PAC_BAND_19K };
        if (pac_hold_apply(&k, &f)) rose++;
    }
    CHECK(rose == 1, "a score clear of the edge is adopted");
}

/* TEN COUNTS OF TONE, COMING AND GOING, AS THE BENCH HEARD IT.
 *
 * A quiet room on the board: 1 kHz at 84, 18 kHz at 78 to 81, nothing at
 * all in the bands above it. Ten parts in 32768 that switch on and off read
 * BEACON LIKELY two times in three before PAC_RESOLVE_DB, because one count
 * against none is thirty decibels on this meter. */
static void faint_spur(pac_engine_t *e, double on_amp, pac_verdict_band_t *worst)
{
    uint32_t rng = 7u;
    double p1 = 0.0, p18 = 0.0;
    pac_verdict_t v;
    for (int i = 0; i < 6000; i++) {
        int16_t buf[WIN];
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        const bool on = ((i / 40) % 3) != 0; /* 0.8 s on, 0.4 s off */
        const double a18 = on ? on_amp + (double)(rng % 4u) : (double)(rng % 2u);
        for (unsigned k = 0; k < WIN; k++) {
            buf[k] = (int16_t)lrint(4.5 * sin(p1) + a18 * sin(p18));
            p1 += 2.0 * M_PI * 1000.0 / (double)RATE;
            p18 += 2.0 * M_PI * 18000.0 / (double)RATE;
        }
        pac_observe(e, buf, WIN, RATE);
        if ((i % 10) == 0) {
            pac_evaluate(e, &v);
            if (v.band > *worst) *worst = v.band;
        }
    }
}

static void test_acoustic_the_bottom_of_the_meter_is_not_a_tone(void)
{
    banner("acoustic: ten counts of tone is rounding, not a beacon");
    pac_engine_t e;
    pac_verdict_band_t worst = PAC_BAND_QUIET;
    pac_reset(&e);
    faint_spur(&e, 7.0, &worst);
    CHECK(worst == PAC_BAND_QUIET, "a ten-count spur peaked at %s",
          pac_band_name(worst));
    pac_verdict_t v;
    pac_evaluate(&e, &v);
    CHECK(v.hits == 0, "and was never once present (%u)", v.hits);

    /* The same pattern at an amplitude the meter can resolve is still what
     * it was: a tone that keeps coming back. The gate is a floor under the
     * measurement, not a way of being deaf to faint beacons. */
    worst = PAC_BAND_QUIET;
    pac_reset(&e);
    faint_spur(&e, 60.0, &worst);
    CHECK(worst >= PAC_BAND_PERSISTENT, "sixty counts of the same peaked at %s",
          pac_band_name(worst));
}

/* ---- feeding the engine by the window ----------------------------------- */

/* `windows` of room noise, with a tone of `amp` at `hz` on top when amp is
 * not 0. Returns the highest band any evaluation along the way reached. */
static pac_verdict_band_t wh_feed(pac_engine_t *e, unsigned windows, double hz, double amp,
                                  uint32_t *rng, double *ph)
{
    pac_verdict_band_t worst = PAC_BAND_QUIET;
    int16_t buf[WIN];
    for (unsigned i = 0; i < windows; i++) {
        noise(buf, WIN, 200.0, rng);
        if (amp > 0.0) {
            int16_t t[WIN];
            tone(t, WIN, hz, amp, ph);
            for (unsigned k = 0; k < WIN; k++) buf[k] = (int16_t)(buf[k] + t[k]);
        }
        pac_observe(e, buf, WIN, RATE);
        pac_verdict_t v;
        pac_evaluate(e, &v);
        if (v.band > worst) worst = v.band;
    }
    return worst;
}

/* A THIRD OF A SECOND IS NOT "KEEPS COMING BACK", reproduced 2026-12-22.
 *
 * Persistence was the share of the last 32 windows with the tone in them,
 * and 32 windows is 320 ms. One chirp that long was a tone present in
 * every window anybody remembered: 80, BEACON LIKELY. */
static void test_acoustic_fix_a_burst_is_not_a_beacon(void)
{
    banner("acoustic: one short burst is a tone, not a beacon");
    pac_engine_t e; pac_verdict_t v;
    uint32_t rng = 11;
    double ph = 0;

    pac_reset(&e);
    wh_feed(&e, 100, 0, 0, &rng, &ph);
    pac_verdict_band_t worst = wh_feed(&e, 30, 19000.0, 6000.0, &rng, &ph);
    pac_evaluate(&e, &v);
    CHECK(v.band >= PAC_BAND_PRESENT && v.strongest == PAC_BAND_19K,
          "the premise: 300 ms of tone is heard (%s %u at %s)", pac_band_name(v.band), v.score,
          pac_probe_name(v.strongest));
    CHECK(!(v.families & PAC_FAM_PERSISTENT), "and has not come back: families 0x%02x",
          v.families);
    const pac_verdict_band_t after = wh_feed(&e, 100, 0, 0, &rng, &ph);
    if (after > worst) worst = after;
    CHECK(worst < PAC_BAND_PERSISTENT, "300 ms of tone peaked at %s", pac_band_name(worst));

    /* A whole second of it is still one event. */
    pac_reset(&e);
    wh_feed(&e, 100, 0, 0, &rng, &ph);
    worst = wh_feed(&e, 100, 19000.0, 6000.0, &rng, &ph);
    CHECK(worst < PAC_BAND_PERSISTENT, "one second of tone peaked at %s", pac_band_name(worst));

    /* So are four chirps inside a second and three quarters: broken up,
     * but not yet two seconds of anything. */
    pac_reset(&e);
    wh_feed(&e, 100, 0, 0, &rng, &ph);
    worst = PAC_BAND_QUIET;
    for (unsigned k = 0; k < 4; k++) {
        pac_verdict_band_t w = wh_feed(&e, 15, 19000.0, 6000.0, &rng, &ph);
        if (w > worst) worst = w;
        w = wh_feed(&e, k < 3 ? 35 : 10, 0, 0, &rng, &ph);
        if (w > worst) worst = w;
    }
    {
        const pac_verdict_band_t w = wh_feed(&e, 100, 0, 0, &rng, &ph);
        if (w > worst) worst = w;
    }
    CHECK(worst < PAC_BAND_PERSISTENT, "four chirps in under two seconds peaked at %s",
          pac_band_name(worst));

    /* And two chirps a few seconds apart are two chirps. */
    pac_reset(&e);
    wh_feed(&e, 100, 0, 0, &rng, &ph);
    worst = wh_feed(&e, 20, 19000.0, 6000.0, &rng, &ph);
    {
        pac_verdict_band_t w = wh_feed(&e, 230, 0, 0, &rng, &ph);
        if (w > worst) worst = w;
        w = wh_feed(&e, 20, 19000.0, 6000.0, &rng, &ph);
        if (w > worst) worst = w;
        w = wh_feed(&e, 100, 0, 0, &rng, &ph);
        if (w > worst) worst = w;
    }
    CHECK(worst < PAC_BAND_PERSISTENT, "two chirps two and a half seconds apart peaked at %s",
          pac_band_name(worst));

    /* THE TWINS. Three seconds of it is not an event, it is a condition -
     * and one that never changes is equipment more often than a beacon. */
    pac_reset(&e);
    wh_feed(&e, 100, 0, 0, &rng, &ph);
    worst = wh_feed(&e, 300, 19000.0, 6000.0, &rng, &ph);
    pac_evaluate(&e, &v);
    CHECK((v.families & PAC_FAM_PERSISTENT) && (v.notes & PAC_NOTE_STEADY) &&
              v.band == PAC_BAND_PRESENT && worst == PAC_BAND_PRESENT,
          "three seconds of unbroken tone: %s %u, peaked at %s (families 0x%02x, notes 0x%02x)",
          pac_band_name(v.band), v.score, pac_band_name(worst), v.families, v.notes);
    worst = wh_feed(&e, 100, 0, 0, &rng, &ph);
    CHECK(worst <= PAC_BAND_PRESENT, "and when it stops: peaked at %s", pac_band_name(worst));

    /* The same stutter kept up for three seconds is there in every quarter
     * second and fills none of them: that is structure, not a hum. */
    pac_reset(&e);
    wh_feed(&e, 100, 0, 0, &rng, &ph);
    for (unsigned k = 0; k < 12; k++) {
        wh_feed(&e, 5, 19000.0, 6000.0, &rng, &ph);
        if (k == 11) {
            pac_evaluate(&e, &v);
        }
        wh_feed(&e, 20, 0, 0, &rng, &ph);
    }
    CHECK(!(v.notes & PAC_NOTE_STEADY) && (v.families & PAC_FAM_PERSISTENT) &&
              v.band >= PAC_BAND_PERSISTENT,
          "chirping four times a second for three seconds: %s %u (notes 0x%02x)",
          pac_band_name(v.band), v.score, v.notes);

    /* A fifth of a second of it every second is what "keeps coming back"
     * means, and what something being signalled looks like. */
    pac_reset(&e);
    wh_feed(&e, 100, 0, 0, &rng, &ph);
    worst = wh_feed(&e, 20, 19000.0, 6000.0, &rng, &ph);
    CHECK(worst < PAC_BAND_PERSISTENT, "the first pulse alone peaked at %s",
          pac_band_name(worst));
    for (unsigned pulse = 1; pulse < 5; pulse++) {
        wh_feed(&e, 80, 0, 0, &rng, &ph);
        wh_feed(&e, 20, 19000.0, 6000.0, &rng, &ph);
    }
    pac_evaluate(&e, &v);
    CHECK(v.band == PAC_BAND_BEACON && (v.families & PAC_FAM_PERSISTENT) &&
              !(v.notes & PAC_NOTE_STEADY),
          "the fifth pulse in five seconds: %s %u (families 0x%02x, notes 0x%02x)",
          pac_band_name(v.band), v.score, v.families, v.notes);

    /* ...and it stops being so once it has stopped. */
    wh_feed(&e, 1000, 0, 0, &rng, &ph);
    pac_evaluate(&e, &v);
    CHECK(v.band == PAC_BAND_QUIET && !(v.families & PAC_FAM_PERSISTENT),
          "ten seconds after the last pulse: %s %u", pac_band_name(v.band), v.score);
}

/* THE TONE THAT WAS ALREADY THERE, reproduced 2026-12-22.
 *
 * The engine starts afresh every time it is given the microphone, and took
 * the first window it heard as the room. A beacon that was already sounding
 * became the floor it was measured against, and never stood above itself:
 * 0, QUIET, for as long as it went on. */
static void test_acoustic_fix_a_tone_already_on(void)
{
    banner("acoustic: a tone that was on before listening began");
    pac_engine_t e; pac_verdict_t v;
    uint32_t rng = 5;
    double ph = 0;

    pac_reset(&e);
    wh_feed(&e, 50, 19000.0, 6000.0, &rng, &ph);
    pac_evaluate(&e, &v);
    CHECK(v.band >= PAC_BAND_PRESENT && v.strongest == PAC_BAND_19K,
          "half a second in: %s %u at %s", pac_band_name(v.band), v.score,
          pac_probe_name(v.strongest));
    wh_feed(&e, 250, 19000.0, 6000.0, &rng, &ph);
    pac_evaluate(&e, &v);
    CHECK(v.band == PAC_BAND_PRESENT && (v.notes & PAC_NOTE_STEADY) &&
              (v.families & PAC_FAM_PERSISTENT),
          "three seconds in, never changing: %s %u (families 0x%02x, notes 0x%02x)",
          pac_band_name(v.band), v.score, v.families, v.notes);

    /* One that was already pulsing when listening began, caught mid-pulse. */
    pac_reset(&e);
    wh_feed(&e, 12, 19000.0, 6000.0, &rng, &ph);
    for (unsigned pulse = 1; pulse < 5; pulse++) {
        wh_feed(&e, 80, 0, 0, &rng, &ph);
        wh_feed(&e, 20, 19000.0, 6000.0, &rng, &ph);
    }
    pac_evaluate(&e, &v);
    CHECK(v.band == PAC_BAND_BEACON && !(v.notes & PAC_NOTE_STEADY),
          "a pulsing one caught mid-pulse, four pulses later: %s %u (notes 0x%02x)",
          pac_band_name(v.band), v.score, v.notes);

    /* At the edge of the microphone it is still held to that ceiling. */
    pac_reset(&e);
    wh_feed(&e, 300, 21000.0, 6000.0, &rng, &ph);
    pac_evaluate(&e, &v);
    CHECK(v.strongest == PAC_BAND_21K && v.score <= 62 && v.score >= 40,
          "the same at 21 kHz: %s %u", pac_band_name(v.band), v.score);

    /* THE TWIN. Listening that begins in an ordinary room, two hundred
     * times over, read the way the lens reads it (every 50 ms, and held
     * until four readings agree): whichever band the first window happened
     * to favour is not a tone. */
    unsigned raised = 0, flickers = 0;
    for (uint32_t seed = 1; seed <= 200; seed++) {
        uint32_t r = seed * 2654435761u;
        int16_t buf[WIN];
        pac_hold_t hold;
        bool shown = false, raw = false;
        pac_reset(&e);
        pac_hold_reset(&hold);
        for (unsigned i = 0; i < 500; i++) {
            noise(buf, WIN, 200.0, &r);
            pac_observe(&e, buf, WIN, RATE);
            if (i % 5u == 4u) {
                pac_evaluate(&e, &v);
                raw = raw || v.band >= PAC_BAND_PRESENT;
                pac_hold_apply(&hold, &v);
                shown = shown || v.band >= PAC_BAND_PRESENT;
            }
        }
        raised += shown ? 1u : 0u;
        flickers += raw ? 1u : 0u;
    }
    CHECK(raised == 0, "200 beginnings in a room with no tone: %u showed one (%u flickered)",
          raised, flickers);
    CHECK(flickers <= 2, "and hardly any flicker (19 did): %u of 200", flickers);

    /* A faint one that the meter cannot resolve is not adopted either. */
    pac_reset(&e);
    pac_verdict_band_t worst = PAC_BAND_QUIET;
    {
        int16_t buf[WIN];
        for (unsigned i = 0; i < 300; i++) {
            tone(buf, WIN, 18000.0, 10.0, &ph);
            pac_observe(&e, buf, WIN, RATE);
            pac_evaluate(&e, &v);
            if (v.band > worst) worst = v.band;
        }
    }
    CHECK(worst < PAC_BAND_PRESENT, "ten counts of tone from the first window: %s",
          pac_band_name(worst));
}

/* THE LOUDEST TONE READ AS THE QUIETEST, reproduced 2026-12-22. One product
 * in the level arithmetic outgrew 64 bits for a tone near full scale at the
 * top probe; what came out was whatever the wrap left. */
static void test_acoustic_fix_full_scale(void)
{
    banner("acoustic: a full-scale tone reads as loud");
    static const double k_at[5] = { 1000.0, 18000.0, 19000.0, 20000.0, 21000.0 };
    for (unsigned b = 0; b < 5; b++) {
        /* Every window of a second of it, so every phase the arithmetic
         * can be caught at; and half the amplitude must read 6 dB down,
         * which is what a wrapped product cannot keep to. */
        unsigned lo = 255, hi = 0, half_lo = 255, half_hi = 0;
        for (unsigned half = 0; half < 2; half++) {
            pac_engine_t e; pac_verdict_t v;
            int16_t buf[WIN];
            double ph = 0.3;
            pac_reset(&e);
            for (unsigned i = 0; i < 100; i++) {
                tone(buf, WIN, k_at[b] + 7.0, half ? 16383.0 : 32767.0, &ph);
                pac_observe(&e, buf, WIN, RATE);
                pac_evaluate(&e, &v);
                const unsigned l = v.level[b];
                if (half) {
                    if (l < half_lo) half_lo = l;
                    if (l > half_hi) half_hi = l;
                } else {
                    if (l < lo) lo = l;
                    if (l > hi) hi = l;
                }
            }
        }
        CHECK(hi <= 12u && hi - lo <= 3u,
              "full scale at %.0f Hz reads %u to %u dB below full scale", k_at[b], lo, hi);
        CHECK(half_lo >= lo + 3u && half_hi <= hi + 9u,
              "and half of it %u to %u", half_lo, half_hi);
    }
}

void test_acoustic(void)
{
    test_acoustic_fix_a_burst_is_not_a_beacon();
    test_acoustic_fix_a_tone_already_on();
    test_acoustic_fix_full_scale();
    test_acoustic_the_bottom_of_the_meter_is_not_a_tone();
    test_acoustic_a_steady_room_is_not_a_tone();
    test_acoustic_quiet_room();
    test_acoustic_beacon();
    test_acoustic_broadband_is_not_a_beacon();
    test_acoustic_one_shot_is_not_persistent();
    test_acoustic_deaf_is_not_quiet();
    test_acoustic_edge_of_hearing_is_capped();
    test_acoustic_vocabulary();
    test_acoustic_ceiling_never_exceeded();
    test_acoustic_verdict_is_held_still();
}

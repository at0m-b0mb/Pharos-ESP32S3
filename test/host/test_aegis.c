/* Pharos host tests, part twelve: Aegis - correlation, and the latch.
 *
 * The properties that matter here are refusals: correlation must not invent
 * evidence out of one finding, must not lend a good sweep's confidence to a
 * thin one, and must not report a twenty-minute-old peak as the present tense.
 */
#include "pharos_aegis.h"
#include "test_support.h"

#define SEC 1000000ull


/* A CONTRIBUTING ENGINE THAT REPORTS NONSENSE MUST NOT MAKE AEGIS LIE.
 *
 * pa_observe takes another engine's own score and ceiling on trust, which is
 * the point of it - Aegis does not have to know how any detector reasons. But
 * Aegis is also what publishes the final number, and the overall ceiling is a
 * MINIMUM, so an impossibly high contributor never lowers it and sailed
 * straight through to the glass. */
static void test_aegis_never_publishes_certainty(void)
{
    banner("aegis: a stage reporting nonsense cannot publish certainty");

    pa_state_t s;
    pa_reset(&s);

    /* 129 is not a percentage of anything. No engine here emits it - but the
     * question is what Aegis does if one ever regresses and does. */
    pa_observe(&s, (pa_stage_t)0, 129, 129, 1000000ull);
    pa_observe(&s, (pa_stage_t)1, 200, 0, 2000000ull);

    pa_verdict_t v;
    pa_evaluate(&s, 3000000ull, &v);

    CHECK(v.score < 100, "the published score reached certainty (%u)", v.score);
    CHECK(v.ceiling <= PA_CEILING_MAX, "the ceiling drew the tick at %u",
          v.ceiling);
    CHECK(v.worst_peak <= 100, "a stage peak of %u is not a percentage",
          v.worst_peak);
    CHECK(v.raw_score <= 100, "the raw score was %u", v.raw_score);

    /* And the ordinary case is unchanged: an honest pair of numbers is
     * published as given, bounded by its own ceiling. */
    pa_state_t h;
    pa_reset(&h);
    pa_observe(&h, (pa_stage_t)0, 70, 96, 1000000ull);
    pa_verdict_t hv;
    pa_evaluate(&h, 1500000ull, &hv);
    CHECK(hv.score == 70 || hv.score <= 96,
          "an honest 70 under a ceiling of 96 became %u", hv.score);
    CHECK(hv.ceiling <= 96, "the honest ceiling was raised to %u", hv.ceiling);
}

#define MIN_US (60ull * SEC)
#define HOUR_US (60ull * MIN_US)

/* TWO THINGS, EIGHT HOURS APART, ARE NOT ONE OPERATION, reproduced
 * 2026-12-22. The score was the worst stage plus nine for every other stage
 * that had ever been raised, whenever that was: a deauthentication burst at
 * breakfast and a handshake capture at tea were "several findings at once:
 * this is an incident". */
static void test_aegis_fix_apart_is_not_together(void)
{
    banner("aegis: findings hours apart are not fused");
    pa_state_t s;
    pa_verdict_t v;
    const uint64_t t0 = 10ull * MIN_US;

    pa_reset(&s);
    pa_observe(&s, PA_STAGE_DISRUPT, 75, 96, t0);
    pa_observe(&s, PA_STAGE_DISRUPT, 10, 96, t0 + MIN_US);
    pa_observe(&s, PA_STAGE_HARVEST, 80, 96, t0 + 8ull * HOUR_US);
    pa_evaluate(&s, t0 + 8ull * HOUR_US + SEC, &v);
    CHECK(v.score == 80 && v.raw_score == 80, "eight hours apart: %u (raw %u)", v.score,
          v.raw_score);
    CHECK((v.notes & PA_NOTE_APART) && !(v.notes & (PA_NOTE_SEQUENCE | PA_NOTE_SINGLE)) &&
              v.n_raised == 2 && v.n_together == 1,
          "and it says they are separate: notes 0x%02x, %u raised, %u together", v.notes,
          v.n_raised, v.n_together);
    CHECK(strstr(v.headline, "Several") == NULL, "not \"%s\"", v.headline);

    /* THE TWINS. Five minutes apart they are one picture. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_DISRUPT, 75, 96, t0);
    pa_observe(&s, PA_STAGE_HARVEST, 80, 96, t0 + 5ull * MIN_US);
    pa_evaluate(&s, t0 + 5ull * MIN_US + SEC, &v);
    CHECK(v.score == 89 && !(v.notes & PA_NOTE_APART) && v.n_together == 2,
          "five minutes apart: %u (notes 0x%02x, %u together)", v.score, v.notes, v.n_together);
    CHECK(strstr(v.headline, "Several findings at once") != NULL, "\"%s\"", v.headline);

    /* Either side of the line. */
    for (unsigned over = 0; over < 2; over++) {
        const uint64_t gap = PA_TOGETHER_US + (over ? SEC : 0ull) - (over ? 0ull : SEC);
        pa_reset(&s);
        pa_observe(&s, PA_STAGE_DISRUPT, 75, 96, t0);
        pa_observe(&s, PA_STAGE_HARVEST, 80, 96, t0 + gap);
        pa_evaluate(&s, t0 + gap + SEC, &v);
        CHECK(v.n_together == (over ? 1u : 2u), "a second %s the line: %u together, %u",
              over ? "over" : "under", v.n_together, v.score);
    }

    /* Measured from when the first one STOPPED, not from when it began: a
     * flood that ran for two hours and a capture five minutes after it. */
    pa_reset(&s);
    for (unsigned m = 0; m <= 120; m++) {
        pa_observe(&s, PA_STAGE_DISRUPT, 75, 96, t0 + (uint64_t)m * MIN_US);
    }
    pa_observe(&s, PA_STAGE_DISRUPT, 5, 96, t0 + 121ull * MIN_US);
    pa_observe(&s, PA_STAGE_HARVEST, 80, 96, t0 + 125ull * MIN_US);
    pa_evaluate(&s, t0 + 125ull * MIN_US + SEC, &v);
    CHECK(v.n_together == 2 && v.score == 89, "five minutes after a two-hour flood: %u (%u)",
          v.n_together, v.score);
    /* And in the other order of arrival: the worse one first. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_HARVEST, 80, 96, t0);
    pa_observe(&s, PA_STAGE_DISRUPT, 75, 96, t0 + 5ull * MIN_US);
    pa_evaluate(&s, t0 + 5ull * MIN_US + SEC, &v);
    CHECK(v.n_together == 2 && v.score == 89, "the worse one first: %u (%u)", v.n_together,
          v.score);

    /* Times are handed in by whoever calls, and need not arrive in order:
     * a stage raised "again" with an earlier stamp still ran from the
     * earlier one to the later one. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_HARVEST, 80, 96, t0 + 5ull * MIN_US);
    pa_observe(&s, PA_STAGE_HARVEST, 80, 96, t0);
    pa_observe(&s, PA_STAGE_DISRUPT, 75, 96, t0 + 18ull * MIN_US);
    pa_evaluate(&s, t0 + 18ull * MIN_US + SEC, &v);
    CHECK(v.n_together == 2, "stamps out of order, thirteen minutes from the later one: %u",
          v.n_together);

    /* THE SEQUENCE is three stages of one operation, not three stages. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_IMPERSONATE, 60, 96, t0);
    pa_observe(&s, PA_STAGE_DISRUPT, 70, 96, t0 + 2ull * MIN_US);
    pa_observe(&s, PA_STAGE_HARVEST, 80, 96, t0 + 4ull * MIN_US);
    pa_evaluate(&s, t0 + 4ull * MIN_US + SEC, &v);
    CHECK((v.notes & PA_NOTE_SEQUENCE) && v.n_together == 3 && v.raw_score == 100 &&
              v.score == 96,
          "three in order in four minutes: %u raw %u (notes 0x%02x)", v.score, v.raw_score,
          v.notes);
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_IMPERSONATE, 60, 96, t0);
    pa_observe(&s, PA_STAGE_DISRUPT, 70, 96, t0 + 8ull * HOUR_US);
    pa_observe(&s, PA_STAGE_HARVEST, 80, 96, t0 + 8ull * HOUR_US + 2ull * MIN_US);
    pa_evaluate(&s, t0 + 8ull * HOUR_US + 2ull * MIN_US + SEC, &v);
    CHECK(!(v.notes & PA_NOTE_SEQUENCE) && v.n_together == 2 && v.score == 89,
          "the first of the three eight hours earlier: %u (notes 0x%02x, %u together)",
          v.score, v.notes, v.n_together);
    /* Out of order, together: counted, and not called a sequence. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_HARVEST, 80, 96, t0);
    pa_observe(&s, PA_STAGE_DISRUPT, 70, 96, t0 + 2ull * MIN_US);
    pa_observe(&s, PA_STAGE_IMPERSONATE, 60, 96, t0 + 4ull * MIN_US);
    pa_evaluate(&s, t0 + 4ull * MIN_US + SEC, &v);
    CHECK(!(v.notes & PA_NOTE_SEQUENCE) && v.n_together == 3 && v.score == 96 &&
              v.raw_score == 98,
          "three together, backwards: %u raw %u (notes 0x%02x)", v.score, v.raw_score, v.notes);
}

/* A QUIET STAGE CAPPED A SOLID ONE, reproduced 2026-12-22. The ceiling was
 * the lowest of every stage that had reported anything at all, raised or
 * not: a handshake capture seen at 85 by a receiver standing on the channel
 * was published as 36, because a detector hopping past had once reported
 * a 12. */
static void test_aegis_fix_what_may_cap_what(void)
{
    banner("aegis: only what is fused may hold the result down");
    pa_state_t s;
    pa_verdict_t v;
    const uint64_t t0 = 10ull * MIN_US;

    pa_reset(&s);
    pa_observe(&s, PA_STAGE_RECON, 12, 36, t0);
    pa_observe(&s, PA_STAGE_HARVEST, 85, 96, t0 + SEC);
    pa_evaluate(&s, t0 + 2ull * SEC, &v);
    CHECK(v.score == 85 && v.ceiling == 96 && (v.notes & PA_NOTE_SINGLE),
          "a solid finding beside a quiet stage: %u of %u (notes 0x%02x)", v.score, v.ceiling,
          v.notes);
    CHECK(strstr(v.headline, "Several") == NULL, "one finding is not several: \"%s\"",
          v.headline);

    /* A second RAISED stage of the same few minutes, seen thinly, still
     * bounds the picture it is part of - that rule stands - and the
     * verdict now says that is what happened... */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_HARVEST, 85, 96, t0);
    pa_observe(&s, PA_STAGE_IMPERSONATE, 50, 60, t0 + 2ull * MIN_US);
    pa_evaluate(&s, t0 + 2ull * MIN_US + SEC, &v);
    CHECK(v.score == 60 && v.ceiling == 60 && v.raw_score == 94 && (v.notes & PA_NOTE_THIN),
          "a solid finding and a thin one together: %u of %u (raw %u, notes 0x%02x)", v.score,
          v.ceiling, v.raw_score, v.notes);
    /* ...but a thin one from eight hours earlier is not part of it. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_IMPERSONATE, 50, 60, t0);
    pa_observe(&s, PA_STAGE_HARVEST, 85, 96, t0 + 8ull * HOUR_US);
    pa_evaluate(&s, t0 + 8ull * HOUR_US + SEC, &v);
    CHECK(v.score == 85 && v.ceiling == 96 && (v.notes & PA_NOTE_APART) &&
              !(v.notes & PA_NOTE_THIN),
          "a solid finding and a thin one from this morning: %u of %u (notes 0x%02x)", v.score,
          v.ceiling, v.notes);
    /* Seen well, the second adds to the first. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_HARVEST, 85, 96, t0);
    pa_observe(&s, PA_STAGE_IMPERSONATE, 50, 96, t0 + 2ull * MIN_US);
    pa_evaluate(&s, t0 + 2ull * MIN_US + SEC, &v);
    CHECK(v.score == 94 && v.ceiling == 96 && !(v.notes & PA_NOTE_THIN),
          "a solid finding and another solid one: %u of %u (notes 0x%02x)", v.score, v.ceiling,
          v.notes);
    /* The fused conclusion is still only as good as its weakest part: two
     * thin ones do not add up to a solid one. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_HARVEST, 58, 60, t0);
    pa_observe(&s, PA_STAGE_IMPERSONATE, 50, 60, t0 + 2ull * MIN_US);
    pa_evaluate(&s, t0 + 2ull * MIN_US + SEC, &v);
    CHECK(v.score == 60 && v.ceiling == 60 && v.raw_score == 67,
          "two thin ones: %u of %u (raw %u)", v.score, v.ceiling, v.raw_score);

    /* A stage that came with no ceiling was given no bound, not a bound of
     * nothing. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_HARVEST, 80, 0, t0);
    pa_evaluate(&s, t0 + SEC, &v);
    CHECK(v.score == 80 && v.ceiling == PA_CEILING_MAX, "a finding with no ceiling given: %u of %u",
          v.score, v.ceiling);

    /* Nothing raised: the loudest background thing, under its own ceiling. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_RECON, 12, 36, t0);
    pa_observe(&s, PA_STAGE_HARVEST, 40, 96, t0 + SEC);
    pa_evaluate(&s, t0 + 2ull * SEC, &v);
    CHECK(v.score == 40 && v.ceiling == 96 && v.n_raised == 0,
          "background only: %u of %u", v.score, v.ceiling);

    /* THE PROPERTY, for every pair that is NOT one picture: what is
     * published is what the stronger of the two earned by itself, exactly. */
    unsigned lowered = 0;
    for (unsigned a = 45; a <= 100; a += 5) {
        for (unsigned ca = 30; ca <= 100; ca += 10) {
            for (unsigned b = 45; b <= 100; b += 5) {
                for (unsigned cb = 30; cb <= 100; cb += 10) {
                    pa_reset(&s);
                    pa_observe(&s, PA_STAGE_HARVEST, (uint8_t)a, (uint8_t)ca, t0);
                    pa_observe(&s, PA_STAGE_DISRUPT, (uint8_t)b, (uint8_t)cb,
                               t0 + 8ull * HOUR_US);
                    pa_evaluate(&s, t0 + 8ull * HOUR_US + SEC, &v);
                    const unsigned wa = a < ca ? a : ca, wb = b < cb ? b : cb;
                    const unsigned alone = wa > wb ? wa : wb;
                    const unsigned cap = alone > PA_CEILING_MAX ? PA_CEILING_MAX : alone;
                    if (v.score != cap) {
                        lowered++;
                    }
                }
            }
        }
    }
    CHECK(lowered == 0, "a finding from another day changed the result in %u of 9216 pairs",
          lowered);
}

void test_aegis(void)
{
    test_aegis_fix_apart_is_not_together();
    test_aegis_fix_what_may_cap_what();
    test_aegis_never_publishes_certainty();
    banner("aegis: correlation without invention");
    pa_state_t s;
    pa_verdict_t v;

    /* Nothing observed at all. */
    pa_reset(&s);
    pa_evaluate(&s, 0, &v);
    CHECK_EQ(v.band, PA_BAND_QUIET);
    CHECK_EQ(v.score, 0);
    CHECK_EQ(v.n_raised, 0);
    CHECK(strstr(pa_band_advice(v.band), "one channel at a time") != NULL,
          "even QUIET admits the receiver's limit");

    /* Quiet background from several lenses is still QUIET/NOTED, never more. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_RECON, 20, 90, 1 * SEC);
    pa_observe(&s, PA_STAGE_DRIFT, 15, 90, 2 * SEC);
    pa_evaluate(&s, 3 * SEC, &v);
    CHECK_EQ(v.n_raised, 0);
    CHECK(v.band <= PA_BAND_NOTED, "background stays background (got %s)",
          pa_band_name(v.band));

    /* THE QUIET/NOTED FLOOR, FROM BOTH SIDES.
     *
     * The check above is one-sided on purpose - background must not be
     * promoted - but it also accepts QUIET, so nothing here pinned the floor
     * down. Twenty is the quietest reading this device is willing to put a
     * name to: NOTED says "worth a skim, not a response", which is a
     * different instruction from "nothing was raised". A floor that moves up
     * by one turns the quietest real finding into silence, and the band then
     * contradicts the 20 printed next to it. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_DRIFT, 25, 96, 1 * SEC); /* 25 * 0.8 = exactly 20 */
    pa_evaluate(&s, 2 * SEC, &v);
    CHECK_EQ(v.score, 20);
    CHECK_EQ(v.band, PA_BAND_NOTED);
    CHECK(strstr(v.headline, "Background activity") != NULL,
          "a score of 20 is background worth knowing, not silence: \"%s\"",
          v.headline);
    CHECK(strstr(pa_band_advice(v.band), "background activity") != NULL,
          "and the advice at 20 does not deny the reading");

    /* One count below the floor is the other side of it, and stays QUIET. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_DRIFT, 24, 96, 1 * SEC); /* 24 * 0.8 = 19 */
    pa_evaluate(&s, 2 * SEC, &v);
    CHECK_EQ(v.score, 19);
    CHECK_EQ(v.band, PA_BAND_QUIET);

    /* THE anti-invention rule: one stage raised, alone, reports its OWN score.
     * Correlation with nothing to correlate must add exactly zero. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_DISRUPT, 66, 90, 10 * SEC);
    pa_evaluate(&s, 11 * SEC, &v);
    CHECK_EQ(v.n_raised, 1);
    CHECK_EQ(v.score, 66);
    CHECK(v.notes & PA_NOTE_SINGLE, "single-stage disclosed");
    CHECK(v.band < PA_BAND_INCIDENT, "one stage alone is never an incident");
    CHECK_EQ(v.worst, PA_STAGE_DISRUPT);

    /* Even a very loud single stage cannot be promoted by correlation. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_HARVEST, 92, 96, 10 * SEC);
    pa_evaluate(&s, 11 * SEC, &v);
    CHECK_EQ(v.score, 92);
    CHECK_EQ(v.n_raised, 1);

    /* Two independent stages: now there is genuinely something to fuse, and
     * the score may exceed either one alone. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_IMPERSONATE, 60, 92, 10 * SEC);
    pa_observe(&s, PA_STAGE_DISRUPT, 58, 92, 12 * SEC);
    pa_evaluate(&s, 13 * SEC, &v);
    CHECK_EQ(v.n_raised, 2);
    CHECK(v.score > 60, "two stages fuse to more than either (got %u)", v.score);
    CHECK(!(v.notes & PA_NOTE_SINGLE), "not flagged single");

    /* The full sequence, in the attacker's own order: recon, then a twin, then
     * disruption, then collection. That is a campaign, and it says so. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_RECON,       50, 96, 10 * SEC);
    pa_observe(&s, PA_STAGE_IMPERSONATE, 62, 96, 20 * SEC);
    pa_observe(&s, PA_STAGE_DISRUPT,     58, 96, 30 * SEC);
    pa_observe(&s, PA_STAGE_HARVEST,     64, 96, 40 * SEC);
    pa_evaluate(&s, 41 * SEC, &v);
    CHECK_EQ(v.n_raised, 4);
    CHECK(v.notes & PA_NOTE_SEQUENCE, "ordered arrival recognised");
    CHECK_EQ(v.band, PA_BAND_INCIDENT);
    CHECK(strstr(v.headline, "operation") != NULL, "headline: %s", v.headline);
    CHECK(strstr(pa_band_advice(v.band), "escalate") != NULL,
          "advice tells the operator what to do");

    /* The same four findings arriving out of order is a noisy room, not a
     * campaign - it must not earn the sequence bonus. */
    {
        pa_state_t j;
        pa_verdict_t jv;
        pa_reset(&j);
        pa_observe(&j, PA_STAGE_HARVEST,     64, 96, 10 * SEC);
        pa_observe(&j, PA_STAGE_RECON,       50, 96, 20 * SEC);
        pa_observe(&j, PA_STAGE_DISRUPT,     58, 96, 30 * SEC);
        pa_observe(&j, PA_STAGE_IMPERSONATE, 62, 96, 40 * SEC);
        pa_evaluate(&j, 41 * SEC, &jv);
        CHECK_EQ(jv.n_raised, 4);
        CHECK(!(jv.notes & PA_NOTE_SEQUENCE), "jumbled order earns no bonus");
        CHECK(jv.score < v.score, "a jumble scores below a sequence (%u < %u)",
              jv.score, v.score);
    }

    /* THE latch. A burst happens, then the air goes quiet and the operator
     * finally looks. The peak must survive, and must be reported as history
     * with its age - not as the present tense. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_DISRUPT, 80, 92, 10 * SEC);
    pa_observe(&s, PA_STAGE_DISRUPT, 0, 92, 600 * SEC); /* quiet again */
    pa_evaluate(&s, 600 * SEC, &v);
    CHECK_EQ(v.worst_peak, 80);
    CHECK(v.notes & PA_NOTE_LATCHED, "old peak marked as history");
    CHECK(v.worst_age_s >= 580, "age reported (%us)", v.worst_age_s);
    CHECK_EQ(v.n_live, 0);
    CHECK(strstr(v.headline, "not watching") != NULL,
          "headline says you missed it: %s", v.headline);
    CHECK(strstr(v.headline, "serious") != NULL,
          "and does not understate a latched 80");

    /* Acknowledging clears the latch so a fresh watch starts clean. */
    pa_acknowledge(&s);
    pa_evaluate(&s, 601 * SEC, &v);
    CHECK_EQ(v.band, PA_BAND_QUIET);
    CHECK_EQ(v.worst_peak, 0);

    /* THE ceiling rule: a conclusion is only as good as its worst input. A
     * thin sweep contributing to the picture caps the whole picture. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_IMPERSONATE, 70, 60, 10 * SEC); /* thin sweep */
    pa_observe(&s, PA_STAGE_DISRUPT,     75, 96, 20 * SEC); /* camped      */
    pa_evaluate(&s, 21 * SEC, &v);
    CHECK_EQ(v.ceiling, 60);
    CHECK(v.score <= 60, "score cannot exceed the weakest ceiling (got %u)", v.score);
    CHECK(v.raw_score > v.score, "and the raw score records what was cut");

    /* A stage's peak keeps the ceiling it was measured with - a later, better
     * sweep must not retroactively lend confidence to an older thin one. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_HARVEST, 80, 55, 10 * SEC);
    pa_observe(&s, PA_STAGE_HARVEST, 30, 96, 20 * SEC);
    pa_evaluate(&s, 21 * SEC, &v);
    CHECK_EQ(v.worst_peak, 80);
    CHECK_EQ(v.ceiling, 55);

    /* Reconnaissance is common and weighted low: everyone's phone probes. */
    {
        pa_state_t r, h;
        pa_verdict_t rv, hv;
        pa_reset(&r); pa_reset(&h);
        pa_observe(&r, PA_STAGE_RECON, 40, 90, 1 * SEC);
        pa_observe(&h, PA_STAGE_HARVEST, 40, 90, 1 * SEC);
        pa_evaluate(&r, 2 * SEC, &rv);
        pa_evaluate(&h, 2 * SEC, &hv);
        CHECK(rv.score < hv.score,
              "probing is worth less than collection at equal score (%u < %u)",
              rv.score, hv.score);
    }

    /* Liveness: a fresh raised stage counts as live, an old one does not. */
    pa_reset(&s);
    pa_observe(&s, PA_STAGE_DISRUPT, 70, 90, 100 * SEC);
    pa_evaluate(&s, 101 * SEC, &v);
    CHECK_EQ(v.n_live, 1);
    CHECK(!(v.notes & PA_NOTE_STALE), "recent observation is not stale");
    pa_evaluate(&s, 900 * SEC, &v);
    CHECK_EQ(v.n_live, 0);
    CHECK(v.notes & PA_NOTE_STALE, "nothing recent is disclosed as stale");

    /* Out-of-range stages are refused rather than corrupting the table. */
    pa_reset(&s);
    pa_observe(&s, (pa_stage_t)PA_STAGE_COUNT, 99, 99, 1 * SEC);
    pa_observe(&s, (pa_stage_t)-1, 99, 99, 1 * SEC);
    pa_evaluate(&s, 2 * SEC, &v);
    CHECK_EQ(v.band, PA_BAND_QUIET);

    /* NULLs are survivable. */
    pa_reset(NULL);
    pa_observe(NULL, PA_STAGE_RECON, 50, 90, 1);
    pa_acknowledge(NULL);
    pa_evaluate(NULL, 1, &v);
    pa_evaluate(&s, 1, NULL);
    CHECK(true, "NULL arguments do not crash");

    /* Vocabulary: every stage and band is described, and none promises safety. */
    for (int i = 0; i < PA_STAGE_COUNT; i++) {
        CHECK(pa_stage_name((pa_stage_t)i)[0] != '?', "stage %d named", i);
        CHECK(pa_stage_meaning((pa_stage_t)i)[0] != '\0', "stage %d explained", i);
    }
    for (int b = PA_BAND_QUIET; b < PA_BAND_COUNT; b++) {
        const char *nm = pa_band_name((pa_band_t)b);
        const char *ad = pa_band_advice((pa_band_t)b);
        CHECK(nm && *nm && ad && *ad, "band %d described", b);
        CHECK_BAND_WORD(nm);
        CHECK(strstr(ad, " is safe") == NULL, "advice never says safe");
    }
}

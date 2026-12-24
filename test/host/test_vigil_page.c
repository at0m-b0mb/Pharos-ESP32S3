/*
 * What Vigil's lens used to decide for itself, now where a test can reach.
 *
 * Every test here has a twin: the same situation with the one fact changed
 * that should change the answer, and the answer checked both ways.
 */
#include <stdio.h>
#include <string.h>

#include "pharos_vigil_page.h"
#include "test_support.h"

#define SEC (1000000ull)
#define MIN (60ull * SEC)
#define T0 (1000ull * SEC)

static pv_verdict_t verdict(pv_band_t band, uint8_t score, uint8_t ceiling)
{
    pv_verdict_t v;
    memset(&v, 0, sizeof(v));
    v.band = band;
    v.score = score;
    v.raw_score = score;
    v.ceiling = ceiling;
    v.headline = "the engine's own words";
    return v;
}

static bool has(const char *hay, const char *needle) { return strstr(hay, needle) != NULL; }

/* ---- how loud --------------------------------------------------------- */

static void test_page_how_loud(void)
{
    banner("vigil page: how loud each band is");
    CHECK_EQ(pv_alert_of(PV_BAND_QUIET), 0);
    CHECK_EQ(pv_alert_of(PV_BAND_SEEN), 1);
    CHECK_EQ(pv_alert_of(PV_BAND_PERSISTENT), 2);
    CHECK_EQ(pv_alert_of(PV_BAND_FOLLOWING), 3);
    /* Louder never follows a weaker band. */
    for (int b = 1; b < PV_BAND_COUNT; b++) {
        CHECK(pv_alert_of((pv_band_t)b) > pv_alert_of((pv_band_t)(b - 1)),
              "band %d is not louder than band %d", b, b - 1);
    }
}

/* ---- the stillness gate ----------------------------------------------- */

static void test_page_still_people_are_not_followed(void)
{
    banner("vigil page: a person who has not moved is not told FOLLOWING");
    pv_verdict_t v = verdict(PV_BAND_FOLLOWING, 82, 90);
    CHECK(pv_hold_still(&v, false), "held back");
    CHECK_EQ(v.band, PV_BAND_PERSISTENT);
    CHECK_EQ(v.ceiling, PV_STILL_CEILING);
    CHECK_EQ(v.score, PV_STILL_CEILING);
    CHECK(has(v.headline, "you have not moved"), "headline: %s", v.headline);

    /* The twin: the same verdict, and the person did travel. */
    pv_verdict_t w = verdict(PV_BAND_FOLLOWING, 82, 90);
    const pv_verdict_t before = w;
    CHECK(!pv_hold_still(&w, true), "not held");
    CHECK(memcmp(&w, &before, sizeof(w)) == 0, "a verdict that stands is not touched");

    /* Below FOLLOWING there is nothing to refuse, moved or not. */
    for (int b = 0; b < PV_BAND_FOLLOWING; b++) {
        pv_verdict_t q = verdict((pv_band_t)b, 60, 90);
        const pv_verdict_t was = q;
        CHECK(!pv_hold_still(&q, false), "band %d held", b);
        CHECK(memcmp(&q, &was, sizeof(q)) == 0, "band %d changed", b);
    }

    /* A ceiling already lower stays where it was, and so does a score
     * already under it: the gate only ever takes away. */
    pv_verdict_t low = verdict(PV_BAND_FOLLOWING, 30, 40);
    CHECK(pv_hold_still(&low, false), "held");
    CHECK_EQ(low.ceiling, 40);
    CHECK_EQ(low.score, 30);
    pv_verdict_t over = verdict(PV_BAND_FOLLOWING, 50, 40);
    CHECK(pv_hold_still(&over, false), "held");
    CHECK_EQ(over.score, 40);
    CHECK(!pv_hold_still(NULL, false), "no verdict, nothing held");
}

/* ---- what the front page is told -------------------------------------- */

static void test_page_what_is_filed_as_following(void)
{
    banner("vigil page: which tags the front page is told are following");
    pv_verdict_t v = verdict(PV_BAND_FOLLOWING, 80, 90);
    pv_tag_t t;
    memset(&t, 0, sizeof(t));
    t.in_use = true;
    t.n_locales = 3;
    CHECK(pv_tag_filed_following(&v, &t, true), "three places, FOLLOWING, travelled");

    /* Each of the three taken away in turn. */
    CHECK(!pv_tag_filed_following(&v, &t, false), "the person did not travel");
    pv_verdict_t p = verdict(PV_BAND_PERSISTENT, 60, 90);
    CHECK(!pv_tag_filed_following(&p, &t, true), "the verdict is not at FOLLOWING");
    pv_tag_t one = t;
    one.n_locales = 1;
    CHECK(!pv_tag_filed_following(&v, &one, true), "the tag was heard in one place");
    pv_tag_t two = t;
    two.n_locales = 2;
    CHECK(pv_tag_filed_following(&v, &two, true), "two places is the engine's own line");
    /* A tag saying its owner is beside it is the operator's keys or a
     * companion's, in however many places. */
    pv_tag_t own = t;
    own.owner_near = true;
    CHECK(!pv_tag_filed_following(&v, &own, true), "with its owner");
    CHECK(!pv_tag_filed_following(NULL, &t, true) && !pv_tag_filed_following(&v, NULL, true),
          "nothing to judge");
}

/* ---- "you moved lately" ----------------------------------------------- */

static void test_page_steps_are_counted_over_half_an_hour(void)
{
    banner("vigil page: 'you moved lately' means the last half hour");
    /* A step a second for forty minutes, noted every twenty seconds as the
     * lens does. The baseline is the count about half an hour ago: the row
     * says "steps, last 30 min" and the constant says thirty. It was eight
     * minutes, because the ring took every note. */
    pv_steps_t r;
    uint64_t t = T0;
    uint32_t steps = 5000;
    pv_steps_reset(&r, t, steps);
    CHECK_EQ(r.mark, 5000);
    uint32_t mark = 0;
    for (unsigned i = 0; i < 120u; i++) { /* 40 minutes */
        t += 20ull * SEC;
        steps += 20u;
        mark = pv_steps_note(&r, t, steps);
    }
    const uint32_t since = steps - mark;
    CHECK(since >= 28u * 60u && since <= 30u * 60u, "steps counted over %u s, not about 1800",
          (unsigned)since);
    CHECK_EQ(mark, r.mark);

    /* The twin, and the reason the baseline rolls at all: one walk, then
     * sitting. Thirty-one minutes later that walk no longer counts. */
    pv_steps_t q;
    t = T0;
    steps = 100;
    pv_steps_reset(&q, t, steps);
    for (unsigned i = 0; i < 15u; i++) { /* five minutes of walking */
        t += 20ull * SEC;
        steps += 30u;
        (void)pv_steps_note(&q, t, steps);
    }
    CHECK(steps - q.mark >= 400u, "the walk counts while it is recent: %u",
          (unsigned)(steps - q.mark));
    uint32_t at25 = 0;
    for (unsigned i = 0; i < 93u; i++) { /* thirty-one minutes still */
        t += 20ull * SEC;
        (void)pv_steps_note(&q, t, steps);
        if (i == 59u) { /* twenty minutes after the walk ended */
            at25 = steps - q.mark;
        }
    }
    CHECK(at25 > 0u, "twenty minutes on, the walk is still inside the half hour");
    CHECK_EQ(steps - q.mark, 0);

    /* No two samples closer than a twenty-fourth of the window, so twenty
     * four of them span it. */
    pv_steps_t s;
    pv_steps_reset(&s, T0, 0);
    for (unsigned i = 1; i <= 10u; i++) {
        (void)pv_steps_note(&s, T0 + i * SEC, i);
    }
    CHECK_EQ(s.n, 1);
    (void)pv_steps_note(&s, T0 + PV_STEPS_EVERY_US, 99);
    CHECK_EQ(s.n, 2);
    CHECK_EQ(s.mark, 0);

    /* Twenty-four samples, and the oldest of them is the baseline: thirty
     * notes a sample apart leave samples 7 to 30. */
    pv_steps_t g;
    pv_steps_reset(&g, T0, 0);
    for (unsigned i = 1; i <= 30u; i++) {
        (void)pv_steps_note(&g, T0 + i * PV_STEPS_EVERY_US, i);
    }
    CHECK_EQ(g.n, PV_STEPS_SAMPLES);
    CHECK_EQ(g.mark, 7);

    /* A long silence: the baseline is never older than the window. */
    const uint32_t late = pv_steps_note(&s, T0 + 3ull * PV_STEPS_WINDOW_US, 700);
    CHECK_EQ(late, 700);
    CHECK_EQ(pv_steps_note(NULL, T0, 12), 12);
}

/* ---- a place, listened to for long enough ------------------------------ */

/* The picture, worked out here on its own. */
static void want_bit(uint32_t sig[PV_SIG_WORDS], const uint8_t bssid[6])
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < 6; i++) {
        h = (h ^ bssid[i]) * 16777619u;
    }
    sig[(h >> 5) % PV_SIG_WORDS] |= 1u << (h & 31u);
}

#define ROUND_THE_BAND 0x0FFEu /* channels 1 to 11 */
#define CAMPED 0x0040u         /* channel 6 and nothing else */

static void test_page_a_place_window(void)
{
    banner("vigil page: a place is what was heard in twenty seconds of looking round");
    static pv_state_t got, want;
    pv_reset(&got);
    pv_reset(&want);
    pv_window_t w;
    pv_window_reset(&w);
    uint32_t sig[PV_SIG_WORDS] = { 0 };
    for (unsigned i = 0; i < 12u; i++) {
        const uint8_t ap[6] = { 0x02, 0x10, (uint8_t)(i * 7u), 0x33, (uint8_t)(0xA0u + i), 0x01 };
        pv_window_hear(&w, ap);
        pv_window_hear(&w, ap); /* a transmitter heard twice is one transmitter */
        want_bit(sig, ap);
    }
    CHECK(memcmp(w.sig, sig, sizeof(sig)) == 0, "the picture is one bit a transmitter");

    /* Not yet twenty seconds: nothing is handed over. */
    uint64_t t = T0;
    unsigned closed = 0;
    for (unsigned i = 0; i < 79u; i++) {
        t += 250000ull;
        closed += pv_window_step(&w, &got, 250, ROUND_THE_BAND, t) ? 1u : 0u;
    }
    CHECK_EQ(closed, 0);
    CHECK(memcmp(&got, &want, sizeof(got)) == 0, "the engine was told nothing early");
    t += 250000ull;
    CHECK(pv_window_step(&w, &got, 250, ROUND_THE_BAND, t), "closes at twenty seconds");
    pv_observe_locale_swept(&want, sig, 1000, t);
    CHECK(memcmp(&got, &want, sizeof(got)) == 0, "the engine got that picture, wholly swept");
    const pv_window_t blank = { { 0 }, 0, 0 };
    CHECK(memcmp(&w, &blank, sizeof(w)) == 0, "and the next window starts blank");

    /* The twin: the same twenty seconds camped on one channel. The engine
     * is told the share that was swept, and sets the window aside. */
    static pv_state_t got2, want2;
    pv_reset(&got2);
    pv_reset(&want2);
    pv_window_reset(&w);
    uint32_t sig2[PV_SIG_WORDS] = { 0 };
    for (unsigned i = 0; i < 12u; i++) {
        const uint8_t ap[6] = { 0x06, 0x44, (uint8_t)(i * 11u), 0x09, (uint8_t)(0x50u + i), 0x02 };
        pv_window_hear(&w, ap);
        want_bit(sig2, ap);
    }
    t = T0;
    for (unsigned i = 0; i < 80u; i++) {
        t += 250000ull;
        /* a quarter of the time looking round, the rest camped */
        (void)pv_window_step(&w, &got2, 250, (i % 4u == 0u) ? ROUND_THE_BAND : CAMPED, t);
    }
    pv_observe_locale_swept(&want2, sig2, 250, t);
    CHECK(memcmp(&got2, &want2, sizeof(got2)) == 0, "a quarter swept is told as 250 in 1000");
    /* ... which is not what the engine would hold had it been told the
     * window was swept: that is a place, and this is not one. */
    static pv_state_t whole;
    pv_reset(&whole);
    pv_observe_locale_swept(&whole, sig2, 1000, t);
    CHECK(memcmp(&got2, &whole, sizeof(got2)) != 0, "a camped window is not filed as a place");

    /* Seven channels lately is looking round; six is not. */
    pv_window_reset(&w);
    (void)pv_window_step(&w, &got2, 100, 0x007Eu, t); /* channels 1 to 6 */
    CHECK_EQ(w.swept_ms, 0);
    (void)pv_window_step(&w, &got2, 100, 0x00FEu, t); /* channels 1 to 7 */
    CHECK_EQ(w.swept_ms, 100);
    CHECK_EQ(w.ms, 200);
    CHECK(!pv_window_step(NULL, &got2, 100, 0, t) && !pv_window_step(&w, NULL, 100, 0, t),
          "nothing to step");
}

/* ---- the guided walk ---------------------------------------------------- */

static pv_verdict_t following(unsigned n)
{
    pv_verdict_t v = verdict(PV_BAND_FOLLOWING, 80, 90);
    v.n_following = (uint8_t)n;
    v.n_tags = (uint8_t)n;
    return v;
}

static void test_page_the_walk(void)
{
    banner("vigil page: the guided walk and what it found");
    pv_check_t c;
    memset(&c, 0, sizeof(c));
    CHECK(strcmp(pv_check_action(&c), "CHECK ME") == 0, "idle: %s", pv_check_action(&c));
    CHECK(pv_check_tap(&c, T0, 1000), "a walk began");
    CHECK_EQ(c.until_us, T0 + PV_CHECK_US);
    CHECK(strcmp(pv_check_action(&c), "STOP CHECK") == 0, "walking: %s", pv_check_action(&c));

    /* A long enough walk on which a tracker moved too. */
    pv_verdict_t f2 = following(2), f1 = following(1);
    pv_check_observe(&c, &f1, false, true);
    pv_check_observe(&c, &f2, false, true);
    pv_check_observe(&c, &f1, false, true); /* the most seen is kept */
    CHECK(!pv_check_tick(&c, T0 + PV_CHECK_US - 1, 1300), "not over a microsecond early");
    CHECK_EQ(c.result, PV_CHECK_NONE);
    CHECK(pv_check_tick(&c, T0 + PV_CHECK_US, 1300), "over on the dot");
    CHECK_EQ(c.result, PV_CHECK_FOLLOWED);
    CHECK_EQ(c.found, 2);
    CHECK_EQ(c.steps, 300);
    CHECK_EQ(c.until_us, 0);
    CHECK(strcmp(pv_check_action(&c), "CHECK AGAIN") == 0, "answered: %s", pv_check_action(&c));

    /* The answer is shown for two minutes and then goes. */
    CHECK(!pv_check_tick(&c, T0 + PV_CHECK_US + PV_CHECK_SHOW_US, 1300), "no second ending");
    CHECK_EQ(c.result, PV_CHECK_FOLLOWED);
    (void)pv_check_tick(&c, T0 + PV_CHECK_US + PV_CHECK_SHOW_US + 1, 1300);
    CHECK_EQ(c.result, PV_CHECK_NONE);
    CHECK(strcmp(pv_check_action(&c), "CHECK ME") == 0, "idle again");

    /* The twin: the same walk and nothing moved with it. */
    memset(&c, 0, sizeof(c));
    (void)pv_check_tap(&c, T0, 1000);
    pv_verdict_t quiet = verdict(PV_BAND_SEEN, 24, 90);
    quiet.n_tags = 3;
    pv_check_observe(&c, &quiet, false, true);
    (void)pv_check_tick(&c, T0 + PV_CHECK_US, 1300);
    CHECK_EQ(c.result, PV_CHECK_NOTHING);
    CHECK_EQ(c.found, 0);

    /* Too few steps and nothing seen: it cannot tell. One step short, and
     * the twin at exactly enough. */
    memset(&c, 0, sizeof(c));
    (void)pv_check_tap(&c, T0, 1000);
    (void)pv_check_tick(&c, T0 + PV_CHECK_US, 1000 + PV_CHECK_MIN_STEPS - 1);
    CHECK_EQ(c.result, PV_CHECK_TOO_STILL);
    memset(&c, 0, sizeof(c));
    (void)pv_check_tap(&c, T0, 1000);
    (void)pv_check_tick(&c, T0 + PV_CHECK_US, 1000 + PV_CHECK_MIN_STEPS);
    CHECK_EQ(c.result, PV_CHECK_NOTHING);

    /* A step counter that started again reads as no steps, not millions. */
    memset(&c, 0, sizeof(c));
    (void)pv_check_tap(&c, T0, 1000);
    (void)pv_check_tick(&c, T0 + PV_CHECK_US, 40);
    CHECK_EQ(c.steps, 0);
    CHECK_EQ(c.result, PV_CHECK_TOO_STILL);
}

static void test_page_a_short_walk_does_not_unsee_a_follower(void)
{
    banner("vigil page: a short walk does not unsee a follower");
    /* Sixty steps, and on the way a judgement that passed every gate said a
     * tracker was moving with the person. The answer was TOO STILL, alert
     * one, with "so I can tell what moves with you": it had already told. */
    pv_check_t c;
    memset(&c, 0, sizeof(c));
    (void)pv_check_tap(&c, T0, 1000);
    pv_verdict_t f = following(1);
    pv_check_observe(&c, &f, false, true);
    (void)pv_check_tick(&c, T0 + PV_CHECK_US, 1060);
    CHECK_EQ(c.result, PV_CHECK_FOLLOWED);
    CHECK_EQ(c.found, 1);

    /* The twin: sixty steps and nothing seen is still "too still". */
    memset(&c, 0, sizeof(c));
    (void)pv_check_tap(&c, T0, 1000);
    (void)pv_check_tick(&c, T0 + PV_CHECK_US, 1060);
    CHECK_EQ(c.result, PV_CHECK_TOO_STILL);
}

static void test_page_what_counts_on_a_walk(void)
{
    banner("vigil page: what counts as 'moved with you' on a walk");
    pv_check_t c;
    pv_verdict_t f = following(1);

    /* Nothing is counted when no walk is under way. */
    memset(&c, 0, sizeof(c));
    pv_check_observe(&c, &f, false, true);
    CHECK_EQ(c.seen, 0);

    /* A judgement the stillness gate held back does not count. */
    (void)pv_check_tap(&c, T0, 0);
    pv_check_observe(&c, &f, true, false);
    CHECK_EQ(c.seen, 0);
    pv_check_observe(&c, &f, false, true);
    CHECK_EQ(c.seen, 1);

    /* Below FOLLOWING, a tag in several places counts only when the engine
     * says time is all that is missing, and the person travelled. */
    pv_verdict_t p = verdict(PV_BAND_PERSISTENT, 60, 90);
    p.n_following = 2;
    memset(&c, 0, sizeof(c));
    (void)pv_check_tap(&c, T0, 0);
    pv_check_observe(&c, &p, false, true);
    CHECK_EQ(c.seen, 0);
    p.brief = true;
    pv_check_observe(&c, &p, false, false);
    CHECK_EQ(c.seen, 0);
    pv_check_observe(&c, &p, false, true);
    CHECK_EQ(c.seen, 2);

    /* Stopping a walk throws its answer away, and a new walk starts from
     * nothing seen. */
    CHECK(!pv_check_tap(&c, T0 + SEC, 10), "a tap while walking stops it");
    CHECK_EQ(c.until_us, 0);
    CHECK_EQ(c.result, PV_CHECK_NONE);
    CHECK(pv_check_tap(&c, T0 + 2 * SEC, 500), "and the next tap starts one");
    CHECK_EQ(c.seen, 0);
    CHECK_EQ(c.steps0, 500);
    (void)pv_check_tick(&c, T0 + 2 * SEC + PV_CHECK_US, 900);
    CHECK_EQ(c.result, PV_CHECK_NOTHING);
    /* A tap on the answer starts a fresh walk. */
    CHECK(pv_check_tap(&c, T0 + 10 * MIN, 900), "check again");
    CHECK_EQ(c.result, PV_CHECK_NONE);
}

static void test_page_the_walk_on_the_glass(void)
{
    banner("vigil page: what the walk puts on the face");
    struct pharos_lens_display o, untouched;
    pv_check_t c;
    memset(&c, 0, sizeof(c));
    pv_verdict_t live = verdict(PV_BAND_SEEN, 24, 90);

    /* No walk and no answer: the live face. */
    memset(&o, 0x5A, sizeof(o));
    untouched = o;
    CHECK(!pv_check_face(&c, &live, T0, 0, &o), "nothing to show");
    CHECK(memcmp(&o, &untouched, sizeof(o)) == 0, "and the face is not written on");

    /* Walking: the countdown, the steps so far, how loud the room is. */
    (void)pv_check_tap(&c, T0, 1000);
    memset(&o, 0, sizeof(o));
    CHECK(pv_check_face(&c, &live, T0 + 61 * SEC, 1042, &o), "the walk owns the face");
    CHECK(strcmp(o.big, "1:59") == 0, "big: %s", o.big);
    CHECK(strcmp(o.band, "WALK WITH ME") == 0, "band: %s", o.band);
    CHECK(has(o.advice, "1:59 left, 42 steps"), "advice: %s", o.advice);
    CHECK(!o.has_score, "a countdown is not a score");
    CHECK(o.has_alert && o.alert == 1, "as loud as the live band: %u", o.alert);
    memset(&o, 0, sizeof(o));
    CHECK(pv_check_face(&c, &live, T0 + PV_CHECK_US + SEC, 900, &o), "past the end");
    CHECK(strcmp(o.big, "0:00") == 0, "never a negative clock: %s", o.big);
    CHECK(has(o.advice, " 0 steps"), "nor negative steps: %s", o.advice);

    /* THE WALK MAY NEVER HIDE A LIVE ALARM. */
    pv_verdict_t alarm = verdict(PV_BAND_FOLLOWING, 80, 90);
    memset(&o, 0x5A, sizeof(o));
    untouched = o;
    CHECK(!pv_check_face(&c, &alarm, T0 + SEC, 1010, &o), "FOLLOWING wins the face");
    CHECK(memcmp(&o, &untouched, sizeof(o)) == 0, "untouched");
    /* ... and the twin one band lower, where the walk keeps it but is as
     * loud as the room. */
    pv_verdict_t persistent = verdict(PV_BAND_PERSISTENT, 60, 90);
    memset(&o, 0, sizeof(o));
    CHECK(pv_check_face(&c, &persistent, T0 + SEC, 1010, &o), "PERSISTENT does not");
    CHECK_EQ(o.alert, 2);

    /* The three answers. */
    (void)pv_check_tick(&c, T0 + PV_CHECK_US, 1300); /* nothing seen */
    memset(&o, 0x5A, sizeof(o));
    CHECK(pv_check_face(&c, &live, T0 + PV_CHECK_US + SEC, 1300, &o), "an answer");
    CHECK(strcmp(o.band, "NOT FOLLOWED") == 0, "band: %s", o.band);
    CHECK(has(o.advice, "300 steps"), "advice: %s", o.advice);
    /* The limit is said in the same breath: one walk is not an all-clear. */
    CHECK(has(o.advice, "A longer walk is a stronger test"), "advice: %s", o.advice);
    CHECK(o.big[0] == '\0' && !o.has_score, "no number beside an answer");
    CHECK(o.has_alert && o.alert == 1, "never quieter than the live band: %u", o.alert);
    pv_verdict_t silent = verdict(PV_BAND_QUIET, 0, 90);
    memset(&o, 0, sizeof(o));
    (void)pv_check_face(&c, &silent, T0 + PV_CHECK_US + SEC, 1300, &o);
    CHECK_EQ(o.alert, 0);
    memset(&o, 0, sizeof(o));
    (void)pv_check_face(&c, &persistent, T0 + PV_CHECK_US + SEC, 1300, &o);
    CHECK_EQ(o.alert, 2);

    memset(&c, 0, sizeof(c));
    (void)pv_check_tap(&c, T0, 1000);
    pv_verdict_t f = following(1);
    pv_check_observe(&c, &f, false, true);
    (void)pv_check_tick(&c, T0 + PV_CHECK_US, 1300);
    memset(&o, 0, sizeof(o));
    CHECK(pv_check_face(&c, &silent, T0 + PV_CHECK_US + SEC, 1300, &o), "an answer");
    CHECK(strcmp(o.band, "FOLLOWED?") == 0, "band: %s", o.band);
    CHECK(has(o.advice, "1 tracker moved with you"), "advice: %s", o.advice);
    CHECK(has(o.advice, "Check bags, pockets, coat and car"), "advice: %s", o.advice);
    CHECK_EQ(o.alert, 3);
    c.found = 2;
    memset(&o, 0, sizeof(o));
    (void)pv_check_face(&c, &silent, T0 + PV_CHECK_US + SEC, 1300, &o);
    CHECK(has(o.advice, "2 trackers moved with you"), "advice: %s", o.advice);

    memset(&c, 0, sizeof(c));
    (void)pv_check_tap(&c, T0, 1000);
    (void)pv_check_tick(&c, T0 + PV_CHECK_US, 1030);
    memset(&o, 0, sizeof(o));
    CHECK(pv_check_face(&c, &silent, T0 + PV_CHECK_US + SEC, 1030, &o), "an answer");
    CHECK(strcmp(o.band, "TOO STILL") == 0, "band: %s", o.band);
    CHECK(has(o.advice, "Only 30 steps. Walk at least 100"), "advice: %s", o.advice);
    CHECK_EQ(o.alert, 1);
    memset(&o, 0, sizeof(o));
    (void)pv_check_face(&c, &persistent, T0 + PV_CHECK_US + SEC, 1030, &o);
    CHECK_EQ(o.alert, 2);
}

/* ---- the page ------------------------------------------------------------ */

static void test_page_the_live_face(void)
{
    banner("vigil page: the live face");
    struct pharos_lens_display o;
    memset(&o, 0, sizeof(o));
    pv_verdict_t v = verdict(PV_BAND_PERSISTENT, 52, 69);
    v.n_tags = 3;
    v.n_following = 1;
    v.n_locales = 2;
    pv_face(&v, &o);
    CHECK(strcmp(o.big, "52") == 0, "big: %s", o.big);
    CHECK(strcmp(o.band, pv_band_name(PV_BAND_PERSISTENT)) == 0, "band: %s", o.band);
    CHECK(strcmp(o.detail, "3 tags  1 following  2 places") == 0, "detail: %s", o.detail);
    CHECK(strcmp(o.advice, "the engine's own words") == 0, "advice: %s", o.advice);
    CHECK(o.has_score && o.score == 52 && o.ceiling == 69, "score %u of %u", o.score, o.ceiling);
    CHECK(o.has_alert && o.alert == 2, "alert %u", o.alert);

    /* The twin: one of each, a verdict with no headline, a quiet room. */
    memset(&o, 0x5A, sizeof(o));
    pv_verdict_t q = verdict(PV_BAND_QUIET, 0, 70);
    q.n_tags = 1;
    q.n_locales = 1;
    q.headline = NULL;
    pv_face(&q, &o);
    CHECK(strcmp(o.detail, "1 tag  0 following  1 place") == 0, "detail: %s", o.detail);
    CHECK(o.advice[0] == '\0', "no headline is no words, not a crash");
    CHECK(o.has_alert && o.alert == 0, "alert %u", o.alert);
    /* The loudness is the band's, whatever the number. */
    pv_verdict_t seen = verdict(PV_BAND_SEEN, 44, 90);
    pv_face(&seen, &o);
    CHECK_EQ(o.alert, 1);
    pv_verdict_t fol = verdict(PV_BAND_FOLLOWING, 70, 90);
    pv_face(&fol, &o);
    CHECK_EQ(o.alert, 3);
}

static pv_row_kind_t row(const pv_page_t *p, unsigned i, struct pharos_lens_row *out,
                         unsigned *tag)
{
    memset(out, 0, sizeof(*out));
    *tag = 999;
    return pv_page_row(p, i, out, tag);
}

static void test_page_the_rows(void)
{
    banner("vigil page: the rows, in order");
    struct pharos_lens_row r;
    unsigned tag;
    pv_verdict_t v = verdict(PV_BAND_SEEN, 24, 90);
    v.n_tags = 4;
    v.n_locales = 1;
    pv_page_t p = { .v = &v, .motion_present = true, .motion = PM_WALKING, .steps_since = 321 };

    CHECK_EQ(row(&p, 0, &r, &tag), PV_ROW_FILLED);
    CHECK(strcmp(r.left, "you are") == 0 && strcmp(r.right, "walking") == 0, "%s / %s", r.left,
          r.right);
    CHECK_EQ(r.tone, PHAROS_TONE_GOOD);
    p.motion = PM_STILL;
    (void)row(&p, 0, &r, &tag);
    CHECK(strcmp(r.right, "still") == 0 && r.tone == PHAROS_TONE_WARN, "%s tone %d", r.right,
          r.tone);
    p.motion_present = false; /* no sensor is unknown, whatever the state says */
    (void)row(&p, 0, &r, &tag);
    CHECK(strcmp(r.right, "unknown") == 0 && r.tone == PHAROS_TONE_DIM, "%s tone %d", r.right,
          r.tone);
    p.motion_present = true;

    CHECK_EQ(row(&p, 1, &r, &tag), PV_ROW_FILLED);
    CHECK(strcmp(r.left, "steps, last 30 min") == 0 && strcmp(r.right, "321") == 0, "%s / %s",
          r.left, r.right);
    CHECK_EQ(r.tone, PHAROS_TONE_DIM);

    /* Not held back: the summary starts at row 2. */
    CHECK_EQ(row(&p, 2, &r, &tag), PV_ROW_FILLED);
    CHECK(strcmp(r.left, "trackers seen") == 0 && strcmp(r.right, "4") == 0, "%s / %s", r.left,
          r.right);
    CHECK_EQ(row(&p, 3, &r, &tag), PV_ROW_FILLED);
    CHECK(strcmp(r.left, "following you") == 0 && strcmp(r.right, "0") == 0, "%s / %s", r.left,
          r.right);
    CHECK_EQ(r.tone, PHAROS_TONE_GOOD);
    CHECK_EQ(row(&p, 4, &r, &tag), PV_ROW_FILLED);
    CHECK(strcmp(r.left, "places visited") == 0 && strcmp(r.right, "1") == 0, "%s / %s", r.left,
          r.right);
    CHECK_EQ(r.tone, PHAROS_TONE_WARN); /* one place: nothing can have followed yet */
    CHECK_EQ(row(&p, 5, &r, &tag), PV_ROW_FILLED);
    CHECK(strcmp(r.left, "classic BT") == 0 && strcmp(r.right, "deaf") == 0, "%s / %s", r.left,
          r.right);
    CHECK_EQ(r.tone, PHAROS_TONE_LIMIT);
    /* Then the devices, from the first. */
    CHECK_EQ(row(&p, 6, &r, &tag), PV_ROW_TAG);
    CHECK_EQ(tag, 0);
    CHECK_EQ(row(&p, 9, &r, &tag), PV_ROW_TAG);
    CHECK_EQ(tag, 3);

    /* The twins of the two coloured rows. */
    v.n_following = 2;
    v.n_locales = 2;
    (void)row(&p, 3, &r, &tag);
    CHECK(strcmp(r.right, "2") == 0 && r.tone == PHAROS_TONE_BAD, "%s tone %d", r.right, r.tone);
    (void)row(&p, 4, &r, &tag);
    CHECK_EQ(r.tone, PHAROS_TONE_DIM);

    /* Held back: the refusal is said, in its own row, and all else moves
     * down one. */
    p.held = true;
    (void)row(&p, 1, &r, &tag);
    CHECK_EQ(r.tone, PHAROS_TONE_WARN);
    CHECK_EQ(row(&p, 2, &r, &tag), PV_ROW_FILLED);
    CHECK(strcmp(r.left, "held back: you have not") == 0 && strcmp(r.right, "moved") == 0,
          "%s / %s", r.left, r.right);
    CHECK_EQ(r.tone, PHAROS_TONE_WARN);
    (void)row(&p, 3, &r, &tag);
    CHECK(strcmp(r.left, "trackers seen") == 0, "%s", r.left);
    CHECK_EQ(row(&p, 7, &r, &tag), PV_ROW_TAG);
    CHECK_EQ(tag, 0);
    p.held = false;

    /* The rows that are only there when there is something to say. */
    v.n_owner_near = 2;
    CHECK_EQ(row(&p, 6, &r, &tag), PV_ROW_FILLED);
    CHECK(strcmp(r.left, "with their owner") == 0 && strcmp(r.right, "2") == 0, "%s / %s", r.left,
          r.right);
    CHECK_EQ(row(&p, 7, &r, &tag), PV_ROW_TAG);
    CHECK_EQ(tag, 0);
    v.notes = PV_NOTE_FLIPPER | PV_NOTE_SERIAL;
    CHECK_EQ(row(&p, 7, &r, &tag), PV_ROW_FILLED);
    CHECK(strcmp(r.left, pv_kind_name(PV_KIND_FLIPPER)) == 0 && strcmp(r.right, "in range") == 0,
          "%s / %s", r.left, r.right);
    CHECK(r.thing && r.tone == PHAROS_TONE_WARN, "a device, worth knowing");
    CHECK_EQ(row(&p, 8, &r, &tag), PV_ROW_FILLED);
    CHECK(strcmp(r.left, pv_kind_name(PV_KIND_SERIAL)) == 0, "%s", r.left);
    CHECK_EQ(row(&p, 9, &r, &tag), PV_ROW_TAG);
    CHECK_EQ(tag, 0);
    v.notes = PV_NOTE_SERIAL; /* the bridge alone takes the first free row */
    v.n_owner_near = 0;
    CHECK_EQ(row(&p, 6, &r, &tag), PV_ROW_FILLED);
    CHECK(strcmp(r.left, pv_kind_name(PV_KIND_SERIAL)) == 0, "%s", r.left);
    CHECK_EQ(row(&p, 7, &r, &tag), PV_ROW_TAG);
    CHECK_EQ(tag, 0);
    v.notes = PV_NOTE_ROTATION | PV_NOTE_SHORT; /* other notes add no row */
    CHECK_EQ(row(&p, 6, &r, &tag), PV_ROW_TAG);

    /* The verdict could not be read: the motion rows and nothing after. */
    p.v = NULL;
    CHECK_EQ(row(&p, 0, &r, &tag), PV_ROW_FILLED);
    CHECK_EQ(row(&p, 1, &r, &tag), PV_ROW_FILLED);
    CHECK_EQ(row(&p, 2, &r, &tag), PV_ROW_END);
    CHECK_EQ(row(NULL, 0, &r, &tag), PV_ROW_END);
}

static void test_page_a_device_row(void)
{
    banner("vigil page: one device, named");
    struct pharos_lens_row r;
    pv_tag_t t;
    memset(&t, 0, sizeof(t));
    t.in_use = true;
    t.kind = PV_KIND_UNKNOWN;
    const uint8_t addr[6] = { 0x11, 0x22, 0x33, 0xAB, 0xCD, 0xEF };
    memcpy(t.addr, addr, 6);
    t.n_locales = 3;
    t.last_us = T0;

    /* In several places and not with its owner: the one to look for. */
    memset(&r, 0, sizeof(r));
    pv_tag_row(&t, 12, T0 + MIN, &r);
    char want[40];
    snprintf(want, sizeof(want), "%.16s ab:cd:ef", pv_kind_name(t.kind));
    CHECK(strcmp(r.left, want) == 0, "left: %s", r.left);
    CHECK(strcmp(r.right, "3p 12m") == 0, "right: %s", r.right);
    CHECK(r.thing && r.tone == PHAROS_TONE_BAD, "tone %d", r.tone);

    /* The twins: with its owner; in one place; exactly two; gone. */
    pv_tag_t own = t;
    own.owner_near = true;
    memset(&r, 0, sizeof(r));
    pv_tag_row(&own, 12, T0 + MIN, &r);
    CHECK(strcmp(r.right, "3p 12m") == 0 && r.tone == PHAROS_TONE_NEUTRAL, "%s tone %d", r.right,
          r.tone);
    pv_tag_t one = t;
    one.n_locales = 1;
    memset(&r, 0, sizeof(r));
    pv_tag_row(&one, 7, T0 + MIN, &r);
    CHECK(strcmp(r.right, "7 min") == 0 && r.tone == PHAROS_TONE_NEUTRAL, "%s tone %d", r.right,
          r.tone);
    pv_tag_t two = t;
    two.n_locales = 2;
    memset(&r, 0, sizeof(r));
    pv_tag_row(&two, 7, T0 + MIN, &r);
    CHECK(strcmp(r.right, "2p 7m") == 0 && r.tone == PHAROS_TONE_BAD, "%s tone %d", r.right,
          r.tone);
    memset(&r, 0, sizeof(r));
    pv_tag_row(&t, 300, T0 + PV_TAG_LAPSE_US + 1, &r);
    CHECK(strcmp(r.right, "gone") == 0 && r.tone == PHAROS_TONE_DIM, "%s tone %d", r.right,
          r.tone);
    memset(&r, 0, sizeof(r));
    pv_tag_row(&t, 300, T0 + PV_TAG_LAPSE_US, &r);
    CHECK(strcmp(r.right, "3p 300m") == 0, "not gone on the dot: %s", r.right);

    /* Every kind's name fits beside its address, and the longest a row can
     * say fits in the column. */
    for (int k = 0; k < PV_KIND_COUNT; k++) {
        pv_tag_t any = t;
        any.kind = (pv_kind_t)k;
        memset(&r, 0, sizeof(r));
        pv_tag_row(&any, 1, T0, &r);
        const char *name = pv_kind_name(any.kind);
        CHECK(strlen(name) <= 16u, "kind %d's name is cut on the glass: %s", k, name);
        CHECK(has(r.left, " ab:cd:ef"), "kind %d lost its address: %s", k, r.left);
    }
    pv_tag_t wide = t;
    wide.n_locales = PV_MAX_LOCALES;
    memset(&r, 0, sizeof(r));
    pv_tag_row(&wide, 99999, T0, &r);
    CHECK(strcmp(r.right, "8p 99999m") == 0, "right: %s", r.right);
}

/* No word on any of it says a person is in the clear. */
static void test_page_never_an_all_clear(void)
{
    banner("vigil page: no face or row says safe, clear or secure");
    static const char *const banned[] = { "SAFE", "CLEAR", "SECURE", "safe", "clear", "secure" };
    struct pharos_lens_display o;
    pv_verdict_t quiet = verdict(PV_BAND_QUIET, 0, 90);
    for (unsigned result = 0; result <= PV_CHECK_TOO_STILL; result++) {
        for (unsigned walking = 0; walking < 2u; walking++) {
            pv_check_t c;
            memset(&c, 0, sizeof(c));
            c.result = (uint8_t)result;
            c.until_us = walking ? T0 + MIN : 0;
            c.show_until_us = T0 + 10 * MIN;
            c.steps = 400;
            c.found = 1;
            memset(&o, 0, sizeof(o));
            if (!pv_check_face(&c, &quiet, T0, 400, &o)) {
                pv_face(&quiet, &o);
            }
            for (unsigned b = 0; b < sizeof(banned) / sizeof(banned[0]); b++) {
                CHECK(!has(o.band, banned[b]) && !has(o.advice, banned[b]) &&
                          !has(o.detail, banned[b]),
                      "result %u walking %u says %s: %s / %s", result, walking, banned[b], o.band,
                      o.advice);
            }
            CHECK(o.score < 100u, "and nothing reaches 100");
        }
    }
}

void test_vigil_page(void)
{
    test_page_how_loud();
    test_page_still_people_are_not_followed();
    test_page_what_is_filed_as_following();
    test_page_steps_are_counted_over_half_an_hour();
    test_page_a_place_window();
    test_page_the_walk();
    test_page_a_short_walk_does_not_unsee_a_follower();
    test_page_what_counts_on_a_walk();
    test_page_the_walk_on_the_glass();
    test_page_the_live_face();
    test_page_the_rows();
    test_page_a_device_row();
    test_page_never_an_all_clear();
}

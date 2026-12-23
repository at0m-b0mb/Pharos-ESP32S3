/* Host tests for the Watchtower rotation.
 *
 * The interesting failures here are not crashes. They are the comfortable
 * lies a home screen can tell: six green dots implying six live receivers,
 * "all quiet" said on the strength of watches that have not looked, and a
 * reading from a minute ago drawn in the same ink as one from now. Each of
 * those is a test.
 */
#include <stdlib.h>
#include <string.h>

#include "pharos_tower.h"
#include "test_support.h"

#define T0 1000000000ull
#define SEC 1000000ull

static void arm_six(ptw_state_st *s)
{
    ptw_reset(s, 5000);
    ptw_arm(s, "wifi.watch", "WATCH");
    ptw_arm(s, "wifi.census", "CENSUS");
    ptw_arm(s, "wifi.twin", "TWIN");
    ptw_arm(s, "wifi.karma", "KARMA");
    ptw_arm(s, "wifi.mirage", "MIRAGE");
    ptw_arm(s, "ble.rival", "RIVAL");
}

static void test_tower_arming(void)
{
    banner("tower: a watch is armed once, and the table is bounded");
    ptw_state_st s;
    arm_six(&s);
    CHECK_EQ(s.n, 6);
    CHECK(ptw_find(&s, "wifi.watch") == 0, "ids resolve to slots");
    CHECK(ptw_find(&s, "nope") < 0, "and an unknown id does not");

    /* Arming the same lens twice would give it two dots on one ring and two
     * turns in one rotation. */
    CHECK(ptw_arm(&s, "wifi.watch", "WATCH") < 0, "no lens is armed twice");
    CHECK_EQ(s.n, 6);

    ptw_state_st full;
    ptw_reset(&full, 5000);
    char id[8];
    for (unsigned i = 0; i < PTW_MAX_WATCHES + 4u; i++) {
        snprintf(id, sizeof(id), "l%u", i);
        ptw_arm(&full, id, id);
    }
    CHECK_EQ(full.n, PTW_MAX_WATCHES);

    /* The dwell has a floor: a rotation faster than the engines' own windows
     * would hand every watch a slice too short to conclude anything, and six
     * lenses stuck at UNKNOWN looks exactly like six broken lenses. */
    ptw_state_st fast;
    ptw_reset(&fast, 10);
    CHECK(fast.dwell_ms >= 2000u, "the dwell cannot be set uselessly short");
}

/* NOBODY IS TOLD "ALL QUIET" ON THE STRENGTH OF A WATCH THAT NEVER LOOKED. */
static void test_tower_unknown_is_not_quiet(void)
{
    banner("tower: not having looked is not the same as having found nothing");
    ptw_state_st s;
    arm_six(&s);

    ptw_summary_t sum;
    ptw_summarise(&s, T0, &sum);
    CHECK_EQ(sum.armed, 6);
    CHECK_EQ(sum.unknown, 6);
    CHECK_EQ(sum.quiet, 0);
    CHECK_EQ(sum.reporting, 0);
    CHECK(strcmp(sum.headline, "all quiet") != 0,
          "a ring that has not looked does not claim to be clear");
    CHECK(strcmp(sum.headline, "still listening") == 0, "it says so instead");

    /* One watch reports quiet. Five still have no opinion, so the picture is
     * partial and the headline must not round it up. */
    ptw_report(&s, "wifi.watch", PTW_QUIET, 4, 60, T0);
    ptw_summarise(&s, T0, &sum);
    CHECK_EQ(sum.reporting, 1);
    CHECK_EQ(sum.quiet, 1);
    CHECK_EQ(sum.unknown, 5);
    CHECK(strcmp(sum.headline, "all quiet") != 0,
          "one quiet watch out of six is not all quiet");

    /* All six, and only now. */
    ptw_report(&s, "wifi.census", PTW_QUIET, 2, 60, T0);
    ptw_report(&s, "wifi.twin", PTW_QUIET, 0, 60, T0);
    ptw_report(&s, "wifi.karma", PTW_QUIET, 0, 60, T0);
    ptw_report(&s, "wifi.mirage", PTW_QUIET, 1, 60, T0);
    ptw_report(&s, "ble.rival", PTW_QUIET, 0, 60, T0);
    ptw_summarise(&s, T0, &sum);
    CHECK_EQ(sum.reporting, 6);
    CHECK(strcmp(sum.headline, "all quiet") == 0,
          "and when every armed watch has looked, it may say so");
}

/* A READING HAS AN AGE, AND THE RING MUST SHOW IT. */
static void test_tower_freshness_fades(void)
{
    banner("tower: an old reading is never drawn as a live one");
    ptw_state_st s;
    arm_six(&s);
    ptw_report(&s, "wifi.watch", PTW_QUIET, 3, 60, T0);

    const uint64_t rot = 6ull * 5000ull * 1000ull; /* six watches, 5 s each */

    CHECK(ptw_freshness(&s, 0, T0) == PTW_FRESH, "just taken");
    CHECK(ptw_freshness(&s, 0, T0 + rot - SEC) == PTW_FRESH,
          "still fresh inside one rotation");
    CHECK(ptw_freshness(&s, 0, T0 + rot + SEC) == PTW_AGEING,
          "ageing once a rotation has gone by");
    CHECK(ptw_freshness(&s, 0, T0 + rot * 4ull) == PTW_EXPIRED,
          "expired after three");

    /* A watch that has never reported has nothing to stand behind either. */
    CHECK(ptw_freshness(&s, 1, T0) == PTW_EXPIRED, "never looked reads as stale");

    /* AND THE ONE THAT MATTERS: an expired reading stops counting as quiet.
     * Otherwise the ring would keep saying "all quiet" forever on the strength
     * of a scan from ten minutes ago, which is the exact comfort this engine
     * exists to refuse. */
    ptw_report(&s, "wifi.census", PTW_QUIET, 0, 60, T0);
    ptw_report(&s, "wifi.twin", PTW_QUIET, 0, 60, T0);
    ptw_report(&s, "wifi.karma", PTW_QUIET, 0, 60, T0);
    ptw_report(&s, "wifi.mirage", PTW_QUIET, 0, 60, T0);
    ptw_report(&s, "ble.rival", PTW_QUIET, 0, 60, T0);
    ptw_summary_t sum;
    ptw_summarise(&s, T0, &sum);
    CHECK(strcmp(sum.headline, "all quiet") == 0, "fresh: all quiet");
    ptw_summarise(&s, T0 + rot * 4ull, &sum);
    CHECK_EQ(sum.reporting, 0);
    CHECK_EQ(sum.quiet, 0);
    CHECK(strcmp(sum.headline, "all quiet") != 0,
          "stale: it stops claiming to be clear");
}

/* ARMING ANOTHER WATCH SLOWS EVERY OTHER WATCH DOWN - AND THE RULE KNOWS. */
static void test_tower_freshness_scales_with_ring(void)
{
    banner("tower: freshness is measured in rotations, not seconds");
    ptw_state_st small, big;
    ptw_reset(&small, 5000);
    ptw_arm(&small, "a", "A");
    ptw_arm(&small, "b", "B");
    ptw_report(&small, "a", PTW_QUIET, 0, 60, T0);

    ptw_reset(&big, 5000);
    for (unsigned i = 0; i < 8; i++) {
        char id[4];
        snprintf(id, sizeof(id), "w%u", i);
        ptw_arm(&big, id, id);
    }
    ptw_report(&big, "w0", PTW_QUIET, 0, 60, T0);

    /* Twenty seconds later. On a two-watch ring that is two full rotations,
     * so the reading is old. On an eight-watch ring it is less than one, so it
     * is still the freshest thing available - and pretending otherwise would
     * make a bigger ring look permanently broken. */
    const uint64_t t = T0 + 20ull * SEC;
    CHECK(ptw_freshness(&small, 0, t) == PTW_AGEING, "two-watch ring: ageing");
    CHECK(ptw_freshness(&big, 0, t) == PTW_FRESH, "eight-watch ring: still fresh");
}

static void test_tower_worst_leads(void)
{
    banner("tower: the middle of the dial names the worst thing on it");
    ptw_state_st s;
    arm_six(&s);
    ptw_report(&s, "wifi.census", PTW_NOTED, 30, 70, T0);
    ptw_report(&s, "wifi.watch", PTW_ALARM, 77, 88, T0);
    ptw_report(&s, "ble.rival", PTW_ELEVATED, 55, 60, T0);

    ptw_summary_t sum;
    ptw_summarise(&s, T0, &sum);
    CHECK(sum.worst == PTW_ALARM, "the alarm wins");
    CHECK(sum.worst_index == ptw_find(&s, "wifi.watch"), "and is named");
    CHECK_EQ(sum.alarms, 1);
    CHECK(strcmp(sum.headline, "ALERT") == 0, "one alarm reads as ALERT");

    ptw_report(&s, "wifi.karma", PTW_ALARM, 80, 88, T0);
    ptw_summarise(&s, T0, &sum);
    CHECK_EQ(sum.alarms, 2);
    CHECK(strcmp(sum.headline, "ALERTS") == 0, "two read as ALERTS");

    /* An alarm that has gone stale stops being counted as current - it is
     * Aegis' job to remember it, not the ring's to keep asserting it. */
    ptw_summarise(&s, T0 + 6ull * 5ull * SEC * 4ull, &sum);
    CHECK_EQ(sum.alarms, 0);
}


/* A LATCH IS HISTORY. Disarming a watch to speed the ring up must not drop
 * the finding it was holding; only an acknowledgement does that. */
static void test_tower_disarm_keeps_the_latch(void)
{
    banner("tower: a disarmed watch keeps its latch");
    ptw_state_st s;
    arm_six(&s);
    const int mi = ptw_find(&s, "wifi.twin");
    ptw_report(&s, "wifi.twin", PTW_ALARM, 80, 88, T0);
    ptw_report(&s, "wifi.twin", PTW_QUIET, 0, 88, T0 + 60 * SEC);
    ptw_summary_t sum;
    ptw_summarise(&s, T0 + 60 * SEC, &sum);
    CHECK(sum.latched_state == PTW_ALARM, "latched after the air went quiet");
    ptw_set_armed(&s, (unsigned)mi, false);
    ptw_summarise(&s, T0 + 61 * SEC, &sum);
    CHECK(sum.latched_state == PTW_ALARM && sum.latched_index == mi,
          "still latched when disarmed");
    ptw_acknowledge(&s);
    ptw_summarise(&s, T0 + 62 * SEC, &sum);
    CHECK(sum.latched_index < 0, "cleared only by a person");

    /* A real finding earlier is not "all quiet" now. */
    arm_six(&s);
    ptw_report(&s, "wifi.census", PTW_ELEVATED, 55, 60, T0);
    ptw_report(&s, "wifi.census", PTW_QUIET, 0, 60, T0 + 60 * SEC);
    ptw_summarise(&s, T0 + 60 * SEC, &sum);
    CHECK(strcmp(sum.headline, "something was up") == 0,
          "a latched finding is named (got \"%s\")", sum.headline);
}

/* Disarming the watch that holds the radio moves the lap on; it used to
 * replay the first-call path and restart at index 0. */
static void test_tower_disarm_current_moves_on(void)
{
    banner("tower: disarming the current watch moves on, not back to zero");
    ptw_state_st s;
    arm_six(&s);
    bool changed = false;
    uint64_t t = T0;
    int cur = ptw_turn(&s, t, false, &changed);
    for (unsigned k = 0; k < 2; k++) {
        t += 5 * SEC + 1;
        cur = ptw_turn(&s, t, false, &changed);
    }
    CHECK_EQ(cur, 2);
    ptw_set_armed(&s, 2, false);
    t += 1 * SEC;
    cur = ptw_turn(&s, t, true, &changed);
    CHECK(cur == 3 && changed, "the next armed watch takes over (got %d)", cur);
    CHECK_EQ(s.w[0].visits, 1);
}

/* THE ROTATION ITSELF. */
static void test_tower_rotation(void)
{
    banner("tower: every armed watch gets the radio, in turn");
    ptw_state_st s;
    arm_six(&s);

    bool changed = false;
    uint64_t t = T0;
    int who = ptw_turn(&s, t, false, &changed);
    CHECK_EQ(who, 0);
    CHECK(changed, "the first call hands the radio to somebody");

    /* Inside the slice, nothing moves. */
    who = ptw_turn(&s, t + 1ull * SEC, false, &changed);
    CHECK_EQ(who, 0);
    CHECK(!changed, "a watch keeps its slice");

    /* At the end of it, the next one takes over. */
    t += 5ull * SEC;
    who = ptw_turn(&s, t, false, &changed);
    CHECK_EQ(who, 1);
    CHECK(changed, "and hands on when the slice is up");

    /* A full pass visits all six and comes home. */
    unsigned seen[PTW_MAX_WATCHES];
    memset(seen, 0, sizeof(seen));
    seen[0]++; seen[1]++;
    for (unsigned i = 0; i < 4; i++) {
        t += 5ull * SEC;
        who = ptw_turn(&s, t, false, &changed);
        CHECK(who >= 0 && who < 6, "the cursor stays in range");
        seen[who]++;
    }
    for (unsigned i = 0; i < 6; i++) {
        CHECK(seen[i] == 1, "watch %u held the radio exactly once", i);
    }
    t += 5ull * SEC;
    who = ptw_turn(&s, t, false, &changed);
    CHECK_EQ(who, 0);
    CHECK(s.rotations >= 1u, "and a completed pass is counted");
}

/* THE RULE THAT MAKES THE ROTATION SAFE. */
/* The newest hostile frame, "is it still happening", the lens's own hold
 * past the cap, and the radio handed over out of turn. */
static void test_tower_hostile_and_preempt(void)
{
    banner("tower: hostile frames, liveness, lens hold, pre-emption");
    ptw_state_st s;
    arm_six(&s);
    uint64_t t = T0;
    bool changed = false;
    int who = ptw_turn(&s, t, false, &changed);
    CHECK_EQ(who, 0);

    CHECK_EQ(ptw_live_hostile(&s, t, 10ull * SEC), -1);
    ptw_hostile(&s, "wifi.watch", t + 3ull * SEC);
    ptw_hostile(&s, "wifi.watch", t + 1ull * SEC); /* older: ignored */
    CHECK(s.w[0].hostile_us == t + 3ull * SEC, "the newest hostile frame is kept");
    CHECK_EQ(ptw_live_hostile(&s, t + 5ull * SEC, 10ull * SEC), 0);
    CHECK_EQ(ptw_live_hostile(&s, t + 20ull * SEC, 10ull * SEC), -1);
    ptw_acknowledge(&s);
    CHECK(s.w[0].hostile_us == t + 3ull * SEC, "acknowledge does not forget when");

    /* A lens hold outlives the slice cap. */
    s.lens_hold = true;
    for (unsigned i = 0; i < PTW_MAX_HOLD_SLICES + 3u; i++) {
        t += 5ull * SEC;
        who = ptw_turn(&s, t, true, &changed);
        CHECK_EQ(who, 0);
    }
    CHECK(!changed, "a lens hold outlives the ordinary cap");
    s.lens_hold = false;
    t += 5ull * SEC;
    who = ptw_turn(&s, t, true, &changed);
    CHECK(who != 0 && changed, "without the lens hold the cap applies at once");

    /* The burst worth a hand-over: four fresh frames, outside the cooldown. */
    CHECK(ptw_disconnect_trigger(4, t, t + 100000ull, 0), "four fresh frames trigger");
    CHECK(!ptw_disconnect_trigger(3, t, t + 100000ull, 0), "three do not");
    CHECK(!ptw_disconnect_trigger(9, t, t + 2ull * SEC, 0), "nor frames two seconds old");
    CHECK(!ptw_disconnect_trigger(9, 0, t, 0), "nor a tally that never heard one");
    CHECK(!ptw_disconnect_trigger(9, t, t + 100000ull, t - 5ull * SEC),
          "nor inside the cooldown of the last hand-over");
    CHECK(ptw_disconnect_trigger(9, t, t + 100000ull, t - 16ull * SEC), "after it, again");

    /* The grab budget: one in fifteen seconds, three in a minute. */
    {
        ptw_grabs_t g;
        memset(&g, 0, sizeof g);
        const uint64_t b = 1000ull * SEC;
        CHECK(ptw_grab_allowed(&g, b), "the first grab is allowed");
        ptw_grab_note(&g, b);
        CHECK(!ptw_grab_allowed(&g, b + 10ull * SEC), "not again inside fifteen seconds");
        CHECK(ptw_grab_allowed(&g, b + 16ull * SEC), "after it, yes");
        ptw_grab_note(&g, b + 16ull * SEC);
        ptw_grab_note(&g, b + 32ull * SEC);
        CHECK(!ptw_grab_allowed(&g, b + 48ull * SEC), "a fourth inside the minute is refused");
        CHECK(ptw_grab_allowed(&g, b + 61ull * SEC), "once the first has aged out, allowed");
        CHECK(ptw_grab_last(&g) == b + 32ull * SEC, "the newest grab is remembered");
        CHECK(!ptw_grab_allowed(NULL, b), "no budget, no grab");
    }

    /* Pre-emption: the radio goes to Watch now, with a fresh slice. */
    const unsigned before = s.w[0].visits;
    CHECK(ptw_preempt(&s, "wifi.watch", t + 1ull * SEC), "pre-empted");
    CHECK_EQ((int)s.cursor, 0);
    CHECK(s.w[0].visits == before + 1u, "a visit is counted");
    CHECK(s.handover_us == t + 1ull * SEC, "a fresh slice starts");
    CHECK(ptw_preempt(&s, "wifi.watch", t + 2ull * SEC), "already there: still a fresh slice");
    CHECK(s.handover_us == t + 2ull * SEC, "the slice restarted");
    CHECK(!ptw_preempt(&s, "no.such", t), "an unknown id does nothing");
    who = ptw_turn(&s, t + 2ull * SEC, false, &changed);
    CHECK_EQ(who, 0);
    CHECK(!changed, "mid-slice after a pre-emption: it keeps the radio");
}

static void test_tower_holds_on_evidence(void)
{
    banner("tower: it does not walk away from an attack to keep a rota tidy");
    ptw_state_st s;
    arm_six(&s);

    bool changed = false;
    uint64_t t = T0;
    int who = ptw_turn(&s, t, false, &changed);
    CHECK_EQ(who, 0);

    /* Watch is hearing something, so it keeps the radio past the end of its
     * slice - which is also what its confidence ceiling needs, since the
     * ceiling is a function of airtime. It may do so PTW_MAX_HOLD_SLICES
     * times; the cap is tested on its own in the starvation test below. */
    for (unsigned i = 0; i < PTW_MAX_HOLD_SLICES; i++) {
        t += 5ull * SEC;
        who = ptw_turn(&s, t, true, &changed);
        CHECK_EQ(who, 0);
        CHECK(!changed, "the radio stays where the evidence is");
    }

    /* When it goes quiet again the rotation resumes - and does not immediately
     * hand over to make up for lost turns, because a slice of debt would mean
     * the next watch gets no dwell at all. */
    who = ptw_turn(&s, t + 1ull * SEC, false, &changed);
    CHECK_EQ(who, 0);
    CHECK(!changed, "no accumulated debt is spent at the next watch's expense");
    CHECK_EQ(s.held, PTW_MAX_HOLD_SLICES);

    t += 6ull * SEC;
    who = ptw_turn(&s, t, false, &changed);
    CHECK_EQ(who, 1);
    CHECK(changed, "and then it moves on normally");
}

/* THE STARVATION BUG, WHICH SHIPPED.
 *
 * The hold above was unbounded, and on the first run on hardware the
 * microphone watch - which sits at ELEVATED in any ordinary room, because
 * there is always something at 19 kHz - took the radio and never gave it back.
 * Eleven of twelve watches had never run and the ring was eleven hollow dots:
 * the one thing it exists to show, gone, silently.
 *
 * A hold may extend a slice. It may not abolish it. */
static void test_tower_hold_cannot_starve_the_ring(void)
{
    banner("tower: a permanently noisy watch cannot keep the radio forever");
    ptw_state_st s;
    arm_six(&s);

    bool changed = false;
    uint64_t t = T0;
    int who = ptw_turn(&s, t, true, &changed);
    CHECK_EQ(who, 0);

    /* Watch 0 claims to be hearing something on every single call, forever -
     * exactly what Whisper did. Run a long way past the cap. */
    unsigned handovers = 0;
    int last = who;
    for (unsigned i = 0; i < 200; i++) {
        t += 5ull * SEC;
        who = ptw_turn(&s, t, true, &changed);
        if (who != last) {
            handovers++;
            last = who;
        }
    }
    CHECK(handovers > 0, "the radio does move on");

    /* And every watch got real turns, not just one or two. */
    for (unsigned i = 0; i < 6; i++) {
        CHECK(s.w[i].visits > 0, "watch %u has held the radio", i);
    }
    CHECK(s.rotations > 0, "the ring completed passes");

    /* The hold is still worth something: a watch that is hearing something
     * gets more airtime than one that is not. */
    ptw_state_st quiet;
    arm_six(&quiet);
    uint64_t qt = T0;
    ptw_turn(&quiet, qt, false, &changed);
    for (unsigned i = 0; i < 200; i++) {
        qt += 5ull * SEC;
        ptw_turn(&quiet, qt, false, &changed);
    }
    CHECK(quiet.rotations > s.rotations,
          "a quiet ring turns faster than one that keeps stopping to listen");

    /* The hold counter resets on handover, so the NEXT watch gets its own full
     * allowance rather than inheriting a spent one. */
    CHECK(s.held <= PTW_MAX_HOLD_SLICES, "the hold counter stays bounded");
}

/* A sixteen-watch ring, the owner's board: everything armed. */
static void arm_sixteen(ptw_state_st *s)
{
    ptw_reset(s, 5000);
    for (unsigned i = 0; i < 16u; i++) {
        char id[8], name[8];
        id[0] = 'w'; id[1] = (char)('a' + i); id[2] = '\0';
        name[0] = 'W'; name[1] = (char)('A' + i); name[2] = '\0';
        ptw_arm(s, id, name);
    }
}

/* One quarter-second of the screen task, as tower_rotate() does it: a grab
 * is tried first when something asks for one, and only otherwise is the
 * ring turned. Returns who holds the radio. */
static int tick(ptw_state_st *s, ptw_grabs_t *g, const char *asks, bool hold,
                uint64_t now)
{
    bool changed = false;
    if (asks && ptw_grab(s, g, asks, now)) {
        return (int)s->cursor;
    }
    return ptw_turn(s, now, hold, &changed);
}

/* THE BAIT. Reproduced by the reviewers on 2026-12-22.
 *
 * Four disconnect frames every fifteen seconds on one channel is a trickle:
 * no alarm, nothing a person would notice. Each burst handed Watch the
 * radio out of turn, which is right. But the hand-over MOVED THE CURSOR to
 * Watch, and the ring carried on from there - so every fifteen seconds it
 * began again at the first watch, walked two or three places, and was
 * dragged back. On a sixteen-watch ring the far side was never reached. An
 * attacker who wants the tracker watch, the bait watch and the twin watch
 * out of the way needs a cheap radio and a timer.
 *
 * A hand-over is an INTERRUPTION. When it is over, the ring goes back to
 * where it was. */
static void test_tower_a_trickle_cannot_starve_the_far_side(void)
{
    banner("tower: a watch taking the radio out of turn is an interruption, "
           "and the ring goes back to where it was");

    ptw_state_st s;
    ptw_grabs_t g;
    arm_sixteen(&s);
    memset(&g, 0, sizeof g);

    /* Ten minutes of bait: the first watch asks for the radio on every
     * tick, and the budget lets it have it as often as the budget allows. */
    uint64_t t = T0;
    for (unsigned i = 0; i < 10u * 60u * 4u; i++, t += SEC / 4u) {
        tick(&s, &g, "wa", false, t);
    }
    unsigned starved = 0, least = 1000000u;
    for (unsigned i = 0; i < 16u; i++) {
        if (s.w[i].visits == 0u) {
            starved++;
        }
        if (s.w[i].visits < least) {
            least = s.w[i].visits;
        }
    }
    CHECK(starved == 0u, "%u of 16 watches never held the radio in ten minutes",
          starved);
    /* Not merely once. Unbaited, ten minutes is seven laps and a half; the
     * bait is allowed to cost some of that, not nearly all of it. */
    CHECK(least >= 3u, "the least-served watch had %u turns in ten minutes", least);
    CHECK(s.rotations >= 3u, "the ring completed %u laps under the bait",
          (unsigned)s.rotations);
    /* And the bait still works as a hand-over: the asked-for watch had far
     * more of the radio than its place in the rota gives it. */
    CHECK(s.w[0].visits > least * 2u, "the watch that asked did get the radio");

    /* THE TWIN: with nobody asking, the same ring is exactly the plain
     * rotation - every watch the same number of turns, give or take the
     * lap in progress. */
    ptw_state_st q;
    ptw_grabs_t qg;
    arm_sixteen(&q);
    memset(&qg, 0, sizeof qg);
    t = T0;
    for (unsigned i = 0; i < 10u * 60u * 4u; i++, t += SEC / 4u) {
        tick(&q, &qg, NULL, false, t);
    }
    for (unsigned i = 0; i < 16u; i++) {
        CHECK(q.w[i].visits == q.w[0].visits || q.w[i].visits + 1u == q.w[0].visits,
              "unbaited, watch %u had %u turns and the first had %u", i,
              (unsigned)q.w[i].visits, (unsigned)q.w[0].visits);
    }
}

/* WHERE EXACTLY IT GOES BACK TO. */
static void test_tower_goes_back_to_the_interrupted_watch(void)
{
    banner("tower: after a hand-over the interrupted watch gets its turn, "
           "once");

    /* Interrupted EARLY in its slice: it has heard almost nothing, so the
     * turn it lost is given back. */
    {
        ptw_state_st s;
        arm_six(&s);
        bool changed = false;
        uint64_t t = T0;
        ptw_turn(&s, t, false, &changed);              /* 0 */
        t += 5ull * SEC; ptw_turn(&s, t, false, &changed); /* 1 */
        t += 5ull * SEC; ptw_turn(&s, t, false, &changed); /* 2 */
        t += 5ull * SEC;
        CHECK_EQ(ptw_turn(&s, t, false, &changed), 3);
        const uint32_t laps = s.rotations;
        t += 1ull * SEC; /* one second into watch 3's five */
        CHECK(ptw_preempt(&s, "wifi.watch", t), "handed to Watch");
        CHECK_EQ((int)s.cursor, 0);
        t += 5ull * SEC;
        CHECK_EQ(ptw_turn(&s, t, false, &changed), 3);
        CHECK(changed, "and the radio changed hands to get there");
        CHECK(s.rotations == laps, "going back is not a lap");
        t += 5ull * SEC;
        CHECK_EQ(ptw_turn(&s, t, false, &changed), 4);
    }
    /* Interrupted LATE: it had most of its turn, so the ring moves on to
     * the one after it. Running it twice would be the same theft from the
     * other side. */
    {
        ptw_state_st s;
        arm_six(&s);
        bool changed = false;
        uint64_t t = T0;
        ptw_turn(&s, t, false, &changed);
        t += 5ull * SEC; ptw_turn(&s, t, false, &changed);
        t += 5ull * SEC;
        CHECK_EQ(ptw_turn(&s, t, false, &changed), 2);
        t += 4ull * SEC; /* four seconds into watch 2's five */
        CHECK(ptw_preempt(&s, "wifi.watch", t), "handed to Watch");
        t += 5ull * SEC;
        CHECK_EQ(ptw_turn(&s, t, false, &changed), 3);
    }
    /* A second hand-over during the first does not move the bookmark. */
    {
        ptw_state_st s;
        arm_six(&s);
        bool changed = false;
        uint64_t t = T0;
        ptw_turn(&s, t, false, &changed);
        t += 5ull * SEC; ptw_turn(&s, t, false, &changed);
        t += 5ull * SEC; ptw_turn(&s, t, false, &changed);
        t += 5ull * SEC; ptw_turn(&s, t, false, &changed);
        t += 5ull * SEC;
        CHECK_EQ(ptw_turn(&s, t, false, &changed), 4);
        t += 1ull * SEC;
        ptw_preempt(&s, "wifi.watch", t);
        t += 2ull * SEC;
        ptw_preempt(&s, "wifi.twin", t);
        CHECK_EQ((int)s.cursor, 2);
        t += 5ull * SEC;
        CHECK_EQ(ptw_turn(&s, t, false, &changed), 4);
    }
    /* The interrupted watch was switched off meanwhile: the ring takes the
     * next one that is due, as it would have. */
    {
        ptw_state_st s;
        arm_six(&s);
        bool changed = false;
        uint64_t t = T0;
        ptw_turn(&s, t, false, &changed);
        t += 5ull * SEC; ptw_turn(&s, t, false, &changed);
        t += 5ull * SEC;
        CHECK_EQ(ptw_turn(&s, t, false, &changed), 2);
        t += 1ull * SEC;
        ptw_preempt(&s, "wifi.watch", t);
        ptw_set_armed(&s, 2, false);
        t += 5ull * SEC;
        CHECK_EQ(ptw_turn(&s, t, false, &changed), 3);
    }
}

/* A LENS HOLD HAD NO CAP AT ALL.
 *
 * A watch that counts hostile frames may ask to keep the radio while they
 * keep coming, and that request was honoured for as long as it was made.
 * "It ends by itself when the frames stop" - and whoever is sending the
 * frames decides when that is. A slow flood on one channel held the whole
 * device there for as long as the attacker liked, deaf to twelve channels
 * and to every other watch's turn. The reason the hold exists is to not
 * walk away from an attack; the reason for a cap is that the attack may be
 * the distraction.
 *
 * So a lens hold is long - a minute at the default slice - and then the
 * ring is owed a few turns that the same watch cannot take back. */
static void test_tower_a_lens_hold_ends(void)
{
    banner("tower: a lens may hold the radio for a minute, not for ever, and "
           "then the ring is owed its turns");

    ptw_state_st s;
    ptw_grabs_t g;
    arm_sixteen(&s);
    memset(&g, 0, sizeof g);

    /* The first watch has an attack in front of it that never stops: it
     * asks to hold on every tick, and whenever it loses the radio it asks
     * for it back. Twenty minutes. */
    uint64_t t = T0;
    unsigned ticks_on_first = 0, ticks = 0;
    unsigned longest = 0, run = 0;
    for (unsigned i = 0; i < 20u * 60u * 4u; i++, t += SEC / 4u) {
        const bool on_first = (s.handover_us != 0u && s.cursor == 0u);
        s.lens_hold = on_first;
        const int who = tick(&s, &g, on_first ? NULL : "wa", on_first, t);
        ticks++;
        if (who == 0) {
            ticks_on_first++;
            run++;
            if (run > longest) {
                longest = run;
            }
        } else {
            run = 0;
        }
    }
    unsigned starved = 0;
    for (unsigned i = 1; i < 16u; i++) {
        if (s.w[i].visits == 0u) {
            starved++;
        }
    }
    CHECK(starved == 0u,
          "%u of 15 other watches never ran in twenty minutes of one attack",
          starved);
    /* The longest unbroken stay: a slice and the held ones - and, when its
     * own place in the rota happens to come straight after, that one plain
     * slice, which it may not stretch. In quarter-seconds. */
    const unsigned most = (PTW_MAX_LENS_HOLD_SLICES + 2u) * 5u * 4u + 4u;
    CHECK(longest <= most, "it held the radio for %u s without a break",
          longest / 4u);
    /* The attack still gets most of the radio - that is the point of the
     * hold - and the rest still get a real share. */
    CHECK(ticks_on_first * 100u / ticks >= 50u,
          "the attack had only %u%% of the radio", ticks_on_first * 100u / ticks);
    CHECK(ticks_on_first * 100u / ticks <= 90u,
          "the attack had %u%% of the radio", ticks_on_first * 100u / ticks);

    /* What the ring is owed: straight after a hold is cut, the watch that
     * was cut cannot take the radio back out of turn... */
    {
        ptw_state_st c;
        ptw_grabs_t cg;
        arm_six(&c);
        memset(&cg, 0, sizeof cg);
        bool changed = false;
        uint64_t ct = T0;
        ptw_turn(&c, ct, true, &changed);
        c.lens_hold = true;
        int who = 0;
        /* Bounded: before the cap existed this loop never ended, which is
         * the fault, and a test that hangs reports nothing. */
        for (unsigned i = 0; who == 0 && i < 4u * PTW_MAX_LENS_HOLD_SLICES; i++) {
            ct += 5ull * SEC;
            who = ptw_turn(&c, ct, true, &changed);
        }
        CHECK_EQ(who, 1);
        CHECK(!ptw_grab(&c, &cg, "wifi.watch", ct + SEC),
              "the watch whose hold was cut took the radio straight back");
        /* ...but ANOTHER watch can: a different attack is a different
         * matter, and the rest is not a general deafness. */
        CHECK(ptw_grab(&c, &cg, "wifi.karma", ct + SEC),
              "a different watch was refused the radio during the rest");
        /* And once the owed turns have been taken, it may again. */
        CHECK(ptw_grab(&c, &cg, "wifi.watch",
                       ct + (uint64_t)(PTW_HOLD_REST_SLICES + 4u) * 5ull * SEC),
              "after the rest the watch is still refused");
    }

    /* THE TWIN: an attack that STOPS is not cut short and owes nothing.
     * Three held slices, then quiet: the watch moves on by itself and may
     * be handed the radio again at once. */
    {
        ptw_state_st c;
        ptw_grabs_t cg;
        arm_six(&c);
        memset(&cg, 0, sizeof cg);
        bool changed = false;
        uint64_t ct = T0;
        ptw_turn(&c, ct, true, &changed);
        c.lens_hold = true;
        for (unsigned i = 0; i < 3u; i++) {
            ct += 5ull * SEC;
            CHECK_EQ(ptw_turn(&c, ct, true, &changed), 0);
        }
        c.lens_hold = false;
        ct += 5ull * SEC;
        CHECK_EQ(ptw_turn(&c, ct, false, &changed), 1);
        CHECK(ptw_grab(&c, &cg, "wifi.watch", ct + SEC),
              "a hold that ended by itself left the watch owing a rest");
    }
}

static void test_tower_empty(void)
{
    banner("tower: an empty ring says so rather than dividing by zero");
    ptw_state_st s;
    ptw_reset(&s, 5000);

    bool changed = true;
    CHECK(ptw_turn(&s, T0, false, &changed) < 0, "nobody's turn");
    CHECK(!changed, "and nothing changed");

    ptw_summary_t sum;
    ptw_summarise(&s, T0, &sum);
    CHECK_EQ(sum.armed, 0);
    CHECK(sum.worst_index == -1, "nothing to name");
    CHECK(strcmp(sum.headline, "no watches") == 0, "and it says so");

    /* Freshness on an empty ring must not divide by an armed count of zero. */
    CHECK(ptw_freshness(&s, 0, T0) == PTW_EXPIRED, "no slot, no confidence");
    ptw_summarise(NULL, T0, &sum);
    CHECK(sum.worst_index == -1, "a NULL state is survivable");
}

/* WEIGHTED TURNS: adding surveys must not slow the event detectors.
 *
 * Thirteen watches at five seconds is a sixty-five second lap, so a
 * deauthentication flood - which lasts seconds - would be missed while the
 * receiver re-counted the same access points for the fourth time. Events take
 * every lap; standing facts take every other one. */
static void test_tower_periods_protect_the_fast_watches(void)
{
    banner("tower: a survey every other lap, an event detector every lap");
    ptw_state_st s;
    ptw_reset(&s, 5000);
    ptw_arm_every(&s, "wifi.watch", "WATCH", 1);
    ptw_arm_every(&s, "wifi.karma", "KARMA", 1);
    ptw_arm_every(&s, "wifi.census", "CENSUS", 2);
    ptw_arm_every(&s, "wifi.probe", "PROBE", 2);

    bool changed = false;
    uint64_t t = T0;
    ptw_turn(&s, t, false, &changed);
    for (unsigned i = 0; i < 60; i++) {
        t += 5ull * SEC;
        ptw_turn(&s, t, false, &changed);
    }

    const uint32_t fast = s.w[0].visits;
    const uint32_t slow = s.w[2].visits;
    CHECK(fast > 0 && slow > 0, "everybody gets the radio eventually");
    CHECK(fast > slow, "but the event detector gets it more often");
    /* Roughly twice as often, allowing for where the run happened to stop. */
    CHECK(fast >= slow * 2u - 2u && fast <= slow * 2u + 2u,
          "about twice: fast=%u slow=%u", (unsigned)fast, (unsigned)slow);
    /* The two period-1 watches track each other, give or take wherever the
     * run happened to stop mid-lap. */
    const int32_t skew = (int32_t)s.w[0].visits - (int32_t)s.w[1].visits;
    CHECK(skew >= -1 && skew <= 1, "the two fast watches stay level");

    /* A period is clamped, because a watch nobody ever sees is a dot that
     * means nothing. */
    ptw_state_st c;
    ptw_reset(&c, 5000);
    ptw_arm_every(&c, "a", "A", 99);
    CHECK(c.w[0].period <= PTW_MAX_PERIOD, "an absurd period is clamped");
    ptw_arm_every(&c, "b", "B", 0);
    CHECK_EQ(c.w[1].period, 1);
}

/* A survey arriving exactly on schedule must not be called stale for it. */
static void test_tower_period_scales_freshness(void)
{
    banner("tower: a period-2 watch is not stale for being on time");
    ptw_state_st s;
    ptw_reset(&s, 5000);
    ptw_arm_every(&s, "fast", "FAST", 1);
    ptw_arm_every(&s, "slow", "SLOW", 2);

    ptw_report(&s, "fast", PTW_QUIET, 0, 60, T0);
    ptw_report(&s, "slow", PTW_QUIET, 0, 60, T0);

    /* One fast and one slow watch: lap 0 runs both (10 s of slices), lap 1
     * runs only the fast one (5 s), so the slow watch's own interval is 15 s
     * and the fast one's is 7.5 s. Fourteen seconds is past the fast watch's
     * window and inside the slow watch's - which is the whole point. */
    const uint64_t t = T0 + 14ull * SEC;
    CHECK(ptw_freshness(&s, 0, t) == PTW_AGEING, "the fast one has aged");
    CHECK(ptw_freshness(&s, 1, t) == PTW_FRESH, "the slow one is on schedule");

    /* And it does still go stale eventually. */
    CHECK(ptw_freshness(&s, 1, T0 + 300ull * SEC) == PTW_EXPIRED,
          "a period is not an excuse to never expire");
}

/* A ring made entirely of period-2 watches must not stall on an odd lap. */
static void test_tower_all_slow_still_turns(void)
{
    banner("tower: a ring with nothing due this lap still moves on");
    ptw_state_st s;
    ptw_reset(&s, 5000);
    ptw_arm_every(&s, "a", "A", 2);
    ptw_arm_every(&s, "b", "B", 2);
    ptw_arm_every(&s, "c", "C", 4);

    bool changed = false;
    uint64_t t = T0;
    int who = ptw_turn(&s, t, false, &changed);
    CHECK(who >= 0, "somebody starts");
    for (unsigned i = 0; i < 80; i++) {
        t += 5ull * SEC;
        who = ptw_turn(&s, t, false, &changed);
        CHECK(who >= 0 && who < 3, "the cursor never leaves the table");
    }
    for (unsigned i = 0; i < 3; i++) {
        CHECK(s.w[i].visits > 0, "watch %u ran at least once", i);
    }
}

/* CHOOSING WHAT THE RING WATCHES.
 *
 * Disarming is not just tidying the display: every watch left on is airtime the
 * ones you care about do not get, so switching one off must actually make the
 * lap shorter. */
static void test_tower_arming_is_customisable(void)
{
    banner("tower: switching a watch off shortens the lap for the rest");
    ptw_state_st s;
    arm_six(&s);

    const uint32_t before = ptw_lap_ms(&s);
    CHECK_EQ(before, 30000); /* six watches, five seconds each */

    CHECK(ptw_set_armed(&s, 5, false), "a watch can be switched off");
    const uint32_t after = ptw_lap_ms(&s);
    CHECK_EQ(after, 25000);
    CHECK(after < before, "and the others come round sooner for it");

    /* It stops taking turns. */
    bool changed = false;
    uint64_t t = T0;
    ptw_turn(&s, t, false, &changed);
    for (unsigned i = 0; i < 40; i++) {
        t += 5ull * SEC;
        const int who = ptw_turn(&s, t, false, &changed);
        CHECK(who != 5, "a disarmed watch never gets the radio");
    }
    CHECK_EQ(s.w[5].visits, 0);

    /* And it is not counted as armed, quiet, or unknown - it is simply not on
     * the ring, which is different from being on it and having nothing to say. */
    ptw_summary_t sum;
    ptw_summarise(&s, t, &sum);
    CHECK_EQ(sum.armed, 5);

    /* Back on again, with no memory of what it said before. A reading from
     * before it was switched off is not a reading about now. */
    ptw_report(&s, "ble.rival", PTW_ALARM, 90, 90, T0);
    ptw_set_armed(&s, 5, false);
    ptw_set_armed(&s, 5, true);
    CHECK(s.w[5].state == PTW_UNKNOWN, "a re-armed watch starts with no opinion");
    CHECK_EQ(s.w[5].seen_us, 0);
    CHECK(ptw_freshness(&s, 5, t) == PTW_EXPIRED, "and nothing to stand behind");
}

/* THE STATE WITH NO WAY OUT. The ring's own controls are reached through the
 * ring, so a watchtower watching nothing must not be reachable. */
static void test_tower_cannot_empty_itself(void)
{
    banner("tower: the last watch cannot be switched off");
    ptw_state_st s;
    ptw_reset(&s, 5000);
    ptw_arm(&s, "a", "A");
    ptw_arm(&s, "b", "B");

    CHECK(ptw_set_armed(&s, 0, false), "the first may go");
    CHECK(!ptw_set_armed(&s, 1, false), "the last may not");
    CHECK(s.w[1].armed, "and is still armed after the refusal");

    ptw_summary_t sum;
    ptw_summarise(&s, T0, &sum);
    CHECK_EQ(sum.armed, 1);

    /* Out of range is refused rather than clamped. */
    CHECK(!ptw_set_armed(&s, 99, true), "an index past the end is refused");
    CHECK(!ptw_set_period(&s, 99, 1), "for periods too");
    CHECK(!ptw_set_armed(NULL, 0, true), "and a NULL state is survivable");
    CHECK_EQ(ptw_lap_ms(NULL), 0);
}

static void test_tower_period_is_editable(void)
{
    banner("tower: a watch's period can be changed, within bounds");
    ptw_state_st s;
    arm_six(&s);
    const uint32_t base = ptw_lap_ms(&s);

    CHECK(ptw_set_period(&s, 0, 2), "a watch can be slowed down");
    CHECK_EQ(s.w[0].period, 2);
    CHECK(ptw_lap_ms(&s) < base, "which shortens the average lap");

    ptw_set_period(&s, 0, 99);
    CHECK_EQ(s.w[0].period, PTW_MAX_PERIOD);
    ptw_set_period(&s, 0, 0);
    CHECK_EQ(s.w[0].period, 1);
}

/* Disarming the watch that is holding the radio right now. */
static void test_tower_disarm_the_active_watch(void)
{
    banner("tower: switching off the watch that holds the radio");
    ptw_state_st s;
    arm_six(&s);

    bool changed = false;
    uint64_t t = T0;
    const int who = ptw_turn(&s, t, false, &changed);
    CHECK_EQ(who, 0);

    CHECK(ptw_set_armed(&s, 0, false), "it can be switched off mid-turn");
    const int next = ptw_turn(&s, t, false, &changed);
    CHECK(next != 0, "and the radio moves on rather than sitting on nothing");
    CHECK(s.w[next].armed, "onto something that is actually armed");
}

/* THE FINDING THAT OUTLIVES THE SLICE.
 *
 * This is what the rotation is FOR. A deauthentication burst lasts less than
 * one five-second slice, so a watch that reported only its live state would
 * show the attack for five seconds, overwrite it on the next visit, and lose
 * it before anybody looked - having caught it and thrown it away. */
static void test_tower_latches_what_it_caught(void)
{
    banner("tower: a finding survives the air going quiet again");
    ptw_state_st s;
    arm_six(&s);

    ptw_summary_t sum;
    ptw_summarise(&s, T0, &sum);
    CHECK(sum.latched_index == -1, "nothing latched to begin with");

    /* Watch catches a flood during its slice. */
    ptw_report(&s, "wifi.watch", PTW_ALARM, 88, 88, T0);
    ptw_summarise(&s, T0, &sum);
    CHECK(sum.latched_index == ptw_find(&s, "wifi.watch"), "it is latched");
    CHECK(sum.latched_state == PTW_ALARM, "at the level it reached");
    CHECK_EQ(sum.latched_age_s, 0);

    /* The air goes quiet, and the watch says so on its next three visits. */
    ptw_report(&s, "wifi.watch", PTW_QUIET, 2, 60, T0 + 30ull * SEC);
    ptw_report(&s, "wifi.watch", PTW_QUIET, 0, 60, T0 + 60ull * SEC);
    ptw_report(&s, "wifi.watch", PTW_QUIET, 1, 60, T0 + 90ull * SEC);

    ptw_summarise(&s, T0 + 240ull * SEC, &sum);
    CHECK_EQ(sum.alarms, 0);
    CHECK(sum.worst <= PTW_QUIET, "nothing is happening NOW");
    CHECK(sum.latched_state == PTW_ALARM, "but it still knows what happened");
    CHECK_EQ(sum.latched_age_s, 240);
    CHECK(strcmp(sum.headline, "SOMETHING HAPPENED") == 0,
          "and the headline distinguishes it from a live alarm");

    /* A live alarm outranks a remembered one - present tense first. */
    ptw_report(&s, "wifi.karma", PTW_ALARM, 80, 88, T0 + 240ull * SEC);
    ptw_summarise(&s, T0 + 240ull * SEC, &sum);
    CHECK(strcmp(sum.headline, "ALERT") == 0, "a live alarm leads");

    /* Only an acknowledgement clears it. Time passing is not somebody having
     * looked, which is the entire distinction this exists to preserve. */
    ptw_acknowledge(&s);
    ptw_summarise(&s, T0 + 240ull * SEC, &sum);
    CHECK(sum.latched_index == -1, "acknowledged, and cleared");
    ptw_acknowledge(NULL);
}

/* A QUIET READING MUST NEVER LOWER THE MARK. */
static void test_tower_peak_only_rises(void)
{
    banner("tower: calm air is not evidence that nothing happened");
    ptw_state_st s;
    arm_six(&s);

    ptw_report(&s, "ble.rival", PTW_ELEVATED, 55, 60, T0);
    ptw_report(&s, "ble.rival", PTW_QUIET, 0, 60, T0 + 10ull * SEC);
    ptw_summary_t sum;
    ptw_summarise(&s, T0 + 10ull * SEC, &sum);
    CHECK(sum.latched_state == PTW_ELEVATED, "the mark holds");

    /* And it rises to meet something worse. */
    ptw_report(&s, "ble.rival", PTW_ALARM, 90, 90, T0 + 20ull * SEC);
    ptw_summarise(&s, T0 + 20ull * SEC, &sum);
    CHECK(sum.latched_state == PTW_ALARM, "and rises when it should");

    /* Below ELEVATED is not worth remembering - a NOTED reading on every
     * watch would latch the whole ring permanently and mean nothing. */
    ptw_state_st q;
    arm_six(&q);
    ptw_report(&q, "wifi.census", PTW_NOTED, 30, 70, T0);
    ptw_summarise(&q, T0, &sum);
    CHECK(sum.latched_index == -1, "a merely noted reading does not latch");
}

/* A CHECK WITH NO FRAME CLOCK CAN STILL BE SEEN TO HAVE STOPPED.
 *
 * Squall, Whisper and Sentinel count no hostile frames, so nothing could
 * ever say their finding was over: the front page read ACT ON THIS about a
 * jammer that had left an hour ago. The tower now dates the moment such a
 * check's reading came back down, and how long it has stayed down. That is
 * a thing to SHOW - it does not end the episode, which for a standing fact
 * like a copied network still takes an acknowledgement (a reading judged
 * from thin evidence dips and returns all day, and must not re-announce). */
static void test_tower_a_clockless_check_can_be_seen_to_stop(void)
{
    banner("tower: a check with no frame clock can be seen to have stopped");
    ptw_state_st s;
    ptw_reset(&s, 5000);
    ptw_arm(&s, "wifi.squall", "SQUALL");
    const uint64_t Q = PTW_STANDING_QUIET_US;

    CHECK_EQ((long)ptw_calm_for(&s, 0, T0), 0);          /* never said anything */
    ptw_report(&s, "wifi.squall", PTW_QUIET, 0, 60, T0);
    CHECK_EQ((long)ptw_calm_for(&s, 0, T0 + SEC), 0);    /* quiet, and never was not */

    ptw_report(&s, "wifi.squall", PTW_ALARM, 80, 88, T0 + 10 * SEC);
    CHECK_EQ((long)ptw_calm_for(&s, 0, T0 + 500 * SEC), 0); /* its last word stands */
    CHECK(!ptw_standing_over(&s, 0, T0 + 500 * SEC), "still asserting: not over");

    /* It comes back down. Calm is dated from the first reading that said so. */
    ptw_report(&s, "wifi.squall", PTW_QUIET, 3, 60, T0 + 100 * SEC);
    ptw_report(&s, "wifi.squall", PTW_NOTED, 21, 60, T0 + 104 * SEC);
    CHECK_EQ((long)ptw_calm_for(&s, 0, T0 + 130 * SEC), (long)(30 * SEC));
    CHECK(!ptw_standing_over(&s, 0, T0 + 130 * SEC), "half a minute is a dip");
    CHECK(!ptw_standing_over(&s, 0, T0 + 100 * SEC + Q - 1), "not quite");
    CHECK(ptw_standing_over(&s, 0, T0 + 100 * SEC + Q), "calm long enough: it stopped");
    /* ...and that did not end the episode or lower the latch. */
    CHECK_EQ(s.w[0].ep_state, PTW_ALARM);
    CHECK(!s.w[0].ep_over, "showing STOPPED is not a new episode waiting");

    /* THE HONEST TWIN: a reading that dips and returns is not stopped, and
     * the calm starts again from nothing. */
    ptw_report(&s, "wifi.squall", PTW_ELEVATED, 50, 88, T0 + 150 * SEC);
    CHECK_EQ((long)ptw_calm_for(&s, 0, T0 + 1000 * SEC), 0);
    CHECK(!ptw_standing_over(&s, 0, T0 + 1000 * SEC), "it came back");
    ptw_report(&s, "wifi.squall", PTW_QUIET, 0, 60, T0 + 160 * SEC);
    CHECK(!ptw_standing_over(&s, 0, T0 + 160 * SEC + Q - 1), "counted from the new calm");
    CHECK(ptw_standing_over(&s, 0, T0 + 160 * SEC + Q), "and over again in its turn");

    /* A check that DOES count frames answers by its frames, not by this. */
    ptw_arm(&s, "wifi.watch", "WATCH");
    ptw_hostile(&s, "wifi.watch", T0 + 10 * SEC);
    ptw_report(&s, "wifi.watch", PTW_ALARM, 80, 88, T0 + 10 * SEC);
    ptw_report(&s, "wifi.watch", PTW_QUIET, 0, 60, T0 + 20 * SEC);
    CHECK(!ptw_standing_over(&s, 1, T0 + 5000 * SEC), "a frame clock is its own answer");

    /* Seen: nothing left to call stopped. */
    ptw_acknowledge(&s);
    CHECK(!ptw_standing_over(&s, 0, T0 + 5000 * SEC), "acknowledged");
    CHECK(!ptw_standing_over(NULL, 0, T0), "no tower");
    CHECK(!ptw_standing_over(&s, 99, T0), "no such watch");
    CHECK_EQ((long)ptw_calm_for(NULL, 0, T0), 0);
}

static void test_tower_one_watch_can_be_acknowledged(void)
{
    banner("tower: clearing one check's finding leaves the others latched");
    ptw_state_st s;
    arm_six(&s);
    ptw_report(&s, "wifi.watch", PTW_ALARM, 88, 88, T0);  /* the drill's */
    ptw_report(&s, "wifi.karma", PTW_ALARM, 80, 88, T0);  /* the room's  */
    ptw_acknowledge_one(&s, "wifi.watch");
    CHECK_EQ(s.w[ptw_find(&s, "wifi.watch")].peak_state, PTW_UNKNOWN);
    CHECK_EQ(s.w[ptw_find(&s, "wifi.watch")].ep_state, PTW_UNKNOWN);
    CHECK_EQ(s.w[ptw_find(&s, "wifi.karma")].peak_state, PTW_ALARM);
    CHECK_EQ(s.w[ptw_find(&s, "wifi.karma")].ep_state, PTW_ALARM);
    ptw_summary_t sum;
    ptw_summarise(&s, T0 + SEC, &sum);
    CHECK(sum.latched_index == ptw_find(&s, "wifi.karma"), "the real one still leads");
    ptw_acknowledge_one(&s, "no.such");
    ptw_acknowledge_one(&s, NULL);
    ptw_acknowledge_one(NULL, "wifi.watch");
    CHECK_EQ(s.w[ptw_find(&s, "wifi.karma")].peak_state, PTW_ALARM);
}

/* ---- the owner's choice, kept by name ---------------------------------- */

typedef struct {
    bool armed[PTW_MAX_WATCHES];
    uint8_t period[PTW_MAX_WATCHES];
    unsigned n;
} choice_t;

static choice_t choice_of(const ptw_state_st *s)
{
    choice_t c;
    memset(&c, 0, sizeof(c));
    c.n = s->n;
    for (unsigned i = 0; i < s->n; i++) {
        c.armed[i] = s->w[i].armed;
        c.period[i] = s->w[i].period;
    }
    return c;
}

static bool same_choice(const ptw_state_st *s, const choice_t *c)
{
    if (s->n != c->n) {
        return false;
    }
    for (unsigned i = 0; i < s->n; i++) {
        if (s->w[i].armed != c->armed[i] || s->w[i].period != c->period[i]) {
            return false;
        }
    }
    return true;
}

static bool on(const ptw_state_st *s, const char *id)
{
    const int i = ptw_find(s, id);
    return i >= 0 && s->w[i].armed;
}

static unsigned every(const ptw_state_st *s, const char *id)
{
    const int i = ptw_find(s, id);
    return i >= 0 ? s->w[i].period : 0u;
}

/* One record of a save, written by hand. */
static size_t rec(uint8_t *b, size_t o, const char *id, bool armed,
                  uint8_t period)
{
    const size_t n = strlen(id);
    b[o++] = (uint8_t)n;
    memcpy(b + o, id, n);
    o += n;
    b[o++] = armed ? 1u : 0u;
    b[o++] = period;
    return o;
}

/* The owner of arm_six's ring: Census and Karma off, Twin every third lap. */
static size_t tuned_six(ptw_state_st *s, uint8_t *blob)
{
    arm_six(s);
    ptw_set_armed(s, (unsigned)ptw_find(s, "wifi.census"), false);
    ptw_set_armed(s, (unsigned)ptw_find(s, "wifi.karma"), false);
    ptw_set_period(s, (unsigned)ptw_find(s, "wifi.twin"), 3);
    return ptw_save(s, NULL, 0, blob, PTW_SAVE_MAX);
}

static void test_tower_the_choice_is_kept_by_name(void)
{
    banner("tower: the owner's choice is kept by name, not by position");
    ptw_state_st s, t;
    uint8_t blob[PTW_SAVE_MAX];
    const size_t len = tuned_six(&s, blob);
    CHECK(len > 2u && len <= PTW_SAVE_MAX, "a ring saves (%u bytes)", (unsigned)len);
    CHECK_EQ(blob[0], PTW_SAVE_VERSION);
    CHECK_EQ(blob[1], 6);

    /* The same ring, after a power cycle. */
    arm_six(&t);
    CHECK_EQ(ptw_load(&t, blob, len), 6);
    const choice_t want = choice_of(&s);
    CHECK(same_choice(&t, &want), "the same ring comes back as it was left");

    /* THE FAULT THIS REPLACES. A firmware that adds a watch in the middle of
     * the ring: every position after it now means a different watch, and
     * the ring is a different length. */
    ptw_reset(&t, 5000);
    ptw_arm(&t, "wifi.watch", "WATCH");
    ptw_arm_every(&t, "wifi.new", "NEW", 4);
    ptw_arm(&t, "wifi.census", "CENSUS");
    ptw_arm(&t, "wifi.twin", "TWIN");
    ptw_arm(&t, "wifi.karma", "KARMA");
    ptw_arm(&t, "wifi.mirage", "MIRAGE");
    ptw_arm(&t, "ble.rival", "RIVAL");
    CHECK_EQ(ptw_load(&t, blob, len), 6);
    CHECK(on(&t, "wifi.watch") && on(&t, "wifi.twin") && on(&t, "wifi.mirage") &&
          on(&t, "ble.rival"), "what was on is on");
    CHECK(!on(&t, "wifi.census") && !on(&t, "wifi.karma"), "what was off is off");
    CHECK_EQ(every(&t, "wifi.twin"), 3);
    CHECK_EQ(every(&t, "wifi.watch"), 1);
    CHECK(on(&t, "wifi.new"), "the new watch keeps what it shipped with: on");
    CHECK_EQ(every(&t, "wifi.new"), 4);

    /* A new watch that ships off stays off: the save has no opinion. */
    ptw_reset(&t, 5000);
    ptw_arm(&t, "wifi.watch", "WATCH");
    const int nw = ptw_arm_every(&t, "wifi.new", "NEW", 2);
    ptw_set_armed(&t, (unsigned)nw, false);
    ptw_arm(&t, "wifi.census", "CENSUS");
    CHECK_EQ(ptw_load(&t, blob, len), 2);
    CHECK(!on(&t, "wifi.new"), "the new watch keeps what it shipped with: off");
    CHECK_EQ(every(&t, "wifi.new"), 2);
    CHECK(on(&t, "wifi.watch") && !on(&t, "wifi.census"), "and the two it knows are theirs");

    /* The ring in another order entirely. */
    ptw_reset(&t, 5000);
    ptw_arm(&t, "ble.rival", "RIVAL");
    ptw_arm(&t, "wifi.mirage", "MIRAGE");
    ptw_arm(&t, "wifi.karma", "KARMA");
    ptw_arm(&t, "wifi.twin", "TWIN");
    ptw_arm(&t, "wifi.census", "CENSUS");
    ptw_arm(&t, "wifi.watch", "WATCH");
    CHECK_EQ(ptw_load(&t, blob, len), 6);
    CHECK(!on(&t, "wifi.census") && !on(&t, "wifi.karma") && on(&t, "ble.rival") &&
          on(&t, "wifi.watch"), "a reordered ring: each choice follows its name");
    CHECK_EQ(every(&t, "wifi.twin"), 3);
    CHECK_EQ(every(&t, "wifi.karma"), 1);

    /* A watch the save names that this ring does not have. */
    ptw_reset(&t, 5000);
    ptw_arm(&t, "wifi.watch", "WATCH");
    ptw_arm(&t, "wifi.census", "CENSUS");
    ptw_arm(&t, "wifi.twin", "TWIN");
    CHECK_EQ(ptw_load(&t, blob, len), 3);
    CHECK(on(&t, "wifi.watch") && !on(&t, "wifi.census") && on(&t, "wifi.twin"),
          "a name that is not on the ring is passed over");

    /* A name is the whole name. A watch whose id merely begins with a saved
     * one is another watch. */
    ptw_reset(&t, 5000);
    ptw_arm(&t, "wifi.twinkle", "TWINKLE");
    ptw_arm(&t, "wifi.twin", "TWIN");
    ptw_arm(&t, "wifi.tw", "TW");
    ptw_arm(&t, "wifi.census", "CENSUS");
    CHECK_EQ(ptw_load(&t, blob, len), 2);
    CHECK_EQ(every(&t, "wifi.twin"), 3);
    CHECK_EQ(every(&t, "wifi.twinkle"), 1);
    CHECK_EQ(every(&t, "wifi.tw"), 1);
    CHECK(on(&t, "wifi.twinkle") && on(&t, "wifi.tw") && !on(&t, "wifi.census"),
          "a longer or a shorter name is not the saved one");

    /* Periods outside what a ring allows are brought inside it. */
    uint8_t odd[64];
    size_t o = 2;
    o = rec(odd, o, "wifi.watch", true, 0);
    o = rec(odd, o, "wifi.twin", true, 200);
    odd[0] = PTW_SAVE_VERSION;
    odd[1] = 2;
    arm_six(&t);
    CHECK_EQ(ptw_load(&t, odd, o), 2);
    CHECK_EQ(every(&t, "wifi.watch"), 1);
    CHECK_EQ(every(&t, "wifi.twin"), PTW_MAX_PERIOD);
}

static void test_tower_a_missing_watch_keeps_its_choice(void)
{
    banner("tower: a watch missing for one boot does not lose its setting");
    ptw_state_st s, t;
    uint8_t first[PTW_SAVE_MAX], second[PTW_SAVE_MAX];
    const size_t len = tuned_six(&s, first);

    /* A boot on which Karma and Twin could not join the ring. The owner
     * changes something else, so the ring is saved again. */
    ptw_reset(&t, 5000);
    ptw_arm(&t, "wifi.watch", "WATCH");
    ptw_arm(&t, "wifi.census", "CENSUS");
    ptw_arm(&t, "wifi.mirage", "MIRAGE");
    ptw_arm(&t, "ble.rival", "RIVAL");
    CHECK_EQ(ptw_load(&t, first, len), 4);
    ptw_set_armed(&t, (unsigned)ptw_find(&t, "wifi.mirage"), false);
    const size_t len2 = ptw_save(&t, first, len, second, sizeof(second));
    CHECK(len2 > 2u, "it saves");
    CHECK_EQ(second[1], 6);

    /* Next boot they are back. */
    arm_six(&t);
    CHECK_EQ(ptw_load(&t, second, len2), 6);
    CHECK(!on(&t, "wifi.karma"), "Karma is still off");
    CHECK_EQ(every(&t, "wifi.twin"), 3);
    CHECK(!on(&t, "wifi.mirage"), "and the change made meanwhile is kept");
    CHECK(!on(&t, "wifi.census") && on(&t, "wifi.watch"), "with everything else");

    /* Without the old save to carry from, their records are simply absent. */
    ptw_reset(&t, 5000);
    ptw_arm(&t, "wifi.watch", "WATCH");
    CHECK_EQ(ptw_save(&t, NULL, 0, second, sizeof(second)) > 2u, 1);
    CHECK_EQ(second[1], 1);

    /* A save that is not one is not carried from, and does not stop a save. */
    uint8_t junk[40];
    memset(junk, 0xA5, sizeof(junk));
    CHECK(ptw_save(&t, junk, sizeof(junk), second, sizeof(second)) > 2u,
          "junk in place of the old save: the ring still saves");
    CHECK_EQ(second[1], 1);

    /* NOTHING IS CARRIED FROM A SAVE THAT WOULD NOT LOAD. Each record of
     * these reads well enough on its own; carrying them would write a save
     * this code then refuses, and the owner's choice would be gone at the
     * next boot. */
    uint8_t bad[96];
    size_t bo = rec(bad, 2, "wifi.gone", false, 2);
    bo = rec(bad, bo, "wifi.away", true, 2);
    bad[0] = (uint8_t)(PTW_SAVE_VERSION + 1u); /* a format not yet invented */
    bad[1] = 2;
    size_t lb = ptw_save(&t, bad, bo, second, sizeof(second));
    CHECK_EQ(second[1], 1);
    bo = rec(bad, 2, "wifi.gone", true, 2);
    bo = rec(bad, bo, "wifi.gone", false, 3);  /* the same name twice */
    bad[0] = PTW_SAVE_VERSION;
    lb = ptw_save(&t, bad, bo, second, sizeof(second));
    CHECK_EQ(second[1], 1);
    ptw_state_st one;
    ptw_reset(&one, 5000);
    ptw_arm(&one, "wifi.watch", "WATCH");
    CHECK_EQ(ptw_load(&one, second, lb), 1);

    /* A block with room for the ring's own records and only some of the
     * kept names: what fits is kept, nothing is written past the end (the
     * block is exactly that long, for the sanitizer), and it loads. */
    {
        const size_t own = ptw_save(&s, NULL, 0, second, sizeof(second));
        uint8_t keep[96];
        size_t ko = rec(keep, 2, "wifi.gone", false, 2);     /* 12 bytes */
        ko = rec(keep, ko, "wifi.long.gone", true, 3);       /* 17 bytes */
        keep[0] = PTW_SAVE_VERSION;
        keep[1] = 2;
        const size_t cap = own + 14u;
        uint8_t *tight = malloc(cap);
        const size_t got = ptw_save(&s, keep, ko, tight, cap);
        CHECK_EQ(got, own + 12u);
        CHECK_EQ(tight[1], 7);
        arm_six(&t);
        CHECK_EQ(ptw_load(&t, tight, got), 6);
        free(tight);
    }

    /* KEPT NAMES ARE BOUNDED. A save full of names nobody has any more
     * cannot grow without limit or push the ring's own records out. */
    uint8_t big[PTW_SAVE_MAX];
    size_t o = 2;
    char id[PTW_ID_MAX + 1];
    for (unsigned i = 0; i < PTW_SAVE_RECORDS; i++) {
        snprintf(id, sizeof(id), "gone.for.good.number%02u", i);
        o = rec(big, o, id, (i & 1u) != 0u, 2);
    }
    big[0] = PTW_SAVE_VERSION;
    big[1] = (uint8_t)PTW_SAVE_RECORDS;
    arm_six(&t);
    CHECK_EQ(ptw_load(&t, big, o), 0);
    const size_t len3 = ptw_save(&t, big, o, second, sizeof(second));
    CHECK(len3 > 2u && len3 <= PTW_SAVE_MAX, "it fits (%u bytes)", (unsigned)len3);
    CHECK_EQ(second[1], PTW_SAVE_RECORDS);
    ptw_state_st u;
    arm_six(&u);
    ptw_set_armed(&u, 0, false);
    ptw_set_period(&u, 5, 4);
    const size_t len4 = ptw_save(&u, big, o, second, sizeof(second));
    arm_six(&t);
    CHECK_EQ(ptw_load(&t, second, len4), 6);
    CHECK(!on(&t, "wifi.watch"), "the ring's own six are all in it");
    CHECK_EQ(every(&t, "ble.rival"), 4);

    /* The largest ring there can be, with the longest ids there can be. */
    ptw_reset(&u, 5000);
    for (unsigned i = 0; i < PTW_MAX_WATCHES; i++) {
        snprintf(id, sizeof(id), "a.very.long.lens.id.%03u", i);
        ptw_arm_every(&u, id, "X", (uint8_t)(1u + (i % PTW_MAX_PERIOD)));
        if (i % 3u == 0u) {
            ptw_set_armed(&u, i, false);
        }
    }
    CHECK_EQ(u.n, PTW_MAX_WATCHES);
    const size_t full = ptw_save(&u, NULL, 0, second, sizeof(second));
    CHECK(full > 2u && full <= PTW_SAVE_MAX, "a full ring saves (%u bytes)", (unsigned)full);
    CHECK_EQ(ptw_save(&u, NULL, 0, second, full - 1u), 0);
    const choice_t want = choice_of(&u);
    for (unsigned i = 0; i < u.n; i++) {
        ptw_set_armed(&u, i, true);
        ptw_set_period(&u, i, 1);
    }
    CHECK_EQ(ptw_load(&u, second, full), PTW_MAX_WATCHES);
    CHECK(same_choice(&u, &want), "and comes back");
}

static void test_tower_a_save_that_is_not_one_changes_nothing(void)
{
    banner("tower: bytes that are not a save change nothing");
    ptw_state_st s, t;
    uint8_t good[PTW_SAVE_MAX], b[PTW_SAVE_MAX + 8];
    const size_t len = tuned_six(&s, good);
    arm_six(&t);
    ptw_set_period(&t, 1, 2);
    const choice_t before = choice_of(&t);

    CHECK_EQ(ptw_load(&t, NULL, len), -1);
    CHECK_EQ(ptw_load(NULL, good, len), -1);
    CHECK_EQ(ptw_load(&t, good, 0), -1);
    CHECK(same_choice(&t, &before), "nothing to read: nothing changed");

    /* Cut short at every length. */
    unsigned refused = 0, untouched = 0;
    for (size_t cut = 0; cut < len; cut++) {
        if (ptw_load(&t, good, cut) == -1) {
            refused++;
        }
        if (same_choice(&t, &before)) {
            untouched++;
        }
    }
    CHECK_EQ(refused, len);
    CHECK_EQ(untouched, len);
    /* The same, from a block that ends where the save does, so that the
     * sanitizer run sees any read past the last byte it was given. */
    refused = 0;
    for (size_t cut = 1; cut <= len; cut++) {
        uint8_t *exact = malloc(cut);
        memcpy(exact, good, cut);
        if (ptw_load(&t, exact, cut) == -1) {
            refused++;
        }
        free(exact);
    }
    CHECK_EQ(refused, len - 1u);
    CHECK(!same_choice(&t, &before), "the whole of it, from an exact block, loads");
    arm_six(&t);
    ptw_set_period(&t, 1, 2);

    /* One byte too many. */
    memcpy(b, good, len);
    b[len] = 0;
    CHECK_EQ(ptw_load(&t, b, len + 1u), -1);

    /* Another version, older or newer. */
    memcpy(b, good, len);
    b[0] = 2;
    CHECK_EQ(ptw_load(&t, b, len), -1);
    b[0] = (uint8_t)(PTW_SAVE_VERSION + 1u);
    CHECK_EQ(ptw_load(&t, b, len), -1);

    /* A count that is not the number of records. */
    memcpy(b, good, len);
    b[1] = 5;
    CHECK_EQ(ptw_load(&t, b, len), -1);
    b[1] = 7;
    CHECK_EQ(ptw_load(&t, b, len), -1);
    b[1] = (uint8_t)(PTW_SAVE_RECORDS + 1u);
    CHECK_EQ(ptw_load(&t, b, len), -1);

    /* More records than a save can hold, every one of them well formed. */
    size_t o = 2;
    char wid[8];
    for (unsigned i = 0; i < PTW_SAVE_RECORDS + 1u; i++) {
        snprintf(wid, sizeof(wid), "w%02u", i);
        o = rec(b, o, wid, true, 1);
    }
    b[0] = PTW_SAVE_VERSION;
    b[1] = (uint8_t)(PTW_SAVE_RECORDS + 1u);
    CHECK_EQ(ptw_load(&t, b, o), -1);
    b[1] = (uint8_t)PTW_SAVE_RECORDS;
    CHECK_EQ(ptw_load(&t, b, o - 6u), 0);

    /* A name of no length, and one longer than an id can be. */
    o = 2;
    b[0] = PTW_SAVE_VERSION;
    b[1] = 1;
    b[o++] = 0;
    b[o++] = 1;
    b[o++] = 1;
    CHECK_EQ(ptw_load(&t, b, o), -1);
    o = 2;
    b[o++] = (uint8_t)(PTW_ID_MAX + 1u);
    memset(b + o, 'a', PTW_ID_MAX + 1u);
    o += PTW_ID_MAX + 1u;
    b[o++] = 1;
    b[o++] = 1;
    CHECK_EQ(ptw_load(&t, b, o), -1);

    /* A name with a byte no id has: a NUL would make "wifi" of "wifi\0x". */
    o = rec(b, 2, "wifi.watch", true, 1);
    b[1] = 1;
    b[2 + 1 + 4] = '\0';
    CHECK_EQ(ptw_load(&t, b, o), -1);
    b[2 + 1 + 4] = ' ';
    CHECK_EQ(ptw_load(&t, b, o), -1);
    b[2 + 1 + 4] = 0x7f;
    CHECK_EQ(ptw_load(&t, b, o), -1);

    /* The same name twice: which of the two would be the owner's? */
    o = rec(b, 2, "wifi.watch", true, 1);
    o = rec(b, o, "wifi.twin", true, 1);
    o = rec(b, o, "wifi.watch", false, 2);
    b[1] = 3;
    CHECK_EQ(ptw_load(&t, b, o), -1);

    /* Nothing armed in it at all. No ring can be left that way, so no ring
     * wrote this. */
    o = rec(b, 2, "wifi.watch", false, 3);
    o = rec(b, o, "wifi.twin", false, 3);
    b[1] = 2;
    CHECK_EQ(ptw_load(&t, b, o), -1);

    CHECK(same_choice(&t, &before), "after all of that, nothing changed");

    /* And the good one still loads, so the refusals above were earned. */
    CHECK_EQ(ptw_load(&t, good, len), 6);

    CHECK_EQ(ptw_save(NULL, NULL, 0, b, sizeof(b)), 0);
    CHECK_EQ(ptw_save(&s, NULL, 0, NULL, 64), 0);
    ptw_state_st empty;
    ptw_reset(&empty, 5000);
    CHECK_EQ(ptw_save(&empty, NULL, 0, b, sizeof(b)), 0);
}

static void test_tower_a_save_cannot_empty_the_ring(void)
{
    banner("tower: a save cannot leave the ring watching nothing");
    ptw_state_st s, t;
    uint8_t blob[PTW_SAVE_MAX];
    /* The owner kept only Karma, at every second lap, and slowed Watch. */
    arm_six(&s);
    ptw_set_period(&s, (unsigned)ptw_find(&s, "wifi.karma"), 2);
    ptw_set_period(&s, (unsigned)ptw_find(&s, "wifi.watch"), 3);
    for (unsigned i = 0; i < s.n; i++) {
        if (i != (unsigned)ptw_find(&s, "wifi.karma")) {
            ptw_set_armed(&s, i, false);
        }
    }
    const size_t len = ptw_save(&s, NULL, 0, blob, sizeof(blob));
    arm_six(&t);
    CHECK_EQ(ptw_load(&t, blob, len), 6);
    CHECK(on(&t, "wifi.karma") && !on(&t, "wifi.watch") && !on(&t, "ble.rival"),
          "one watch alone is a choice, and it is kept");

    /* The same save, into a ring that ships with only Watch on. On the way
     * from one to the other Karma goes on BEFORE Watch goes off: the other
     * way round the ring would be empty for a moment, the switching-off
     * would be refused, and Watch would be left on beside it. */
    arm_six(&t);
    for (unsigned i = 1; i < t.n; i++) {
        ptw_set_armed(&t, i, false);
    }
    CHECK_EQ(ptw_load(&t, blob, len), 6);
    CHECK(on(&t, "wifi.karma") && !on(&t, "wifi.watch"),
          "the only watch on changes from one to another");

    /* A ring without Karma. Applying the arming would switch every watch
     * off: the arming is left as shipped, and the periods still apply. */
    ptw_reset(&t, 5000);
    ptw_arm(&t, "wifi.watch", "WATCH");
    ptw_arm(&t, "wifi.census", "CENSUS");
    const int tw = ptw_arm(&t, "wifi.twin", "TWIN");
    ptw_set_armed(&t, (unsigned)tw, false);
    CHECK_EQ(ptw_load(&t, blob, len), 3);
    CHECK(on(&t, "wifi.watch") && on(&t, "wifi.census") && !on(&t, "wifi.twin"),
          "the arming it shipped with stands");
    CHECK_EQ(every(&t, "wifi.watch"), 3);

    /* With a new watch that ships on, the ring is not empty, so the saved
     * arming does apply and the new watch is what is left. */
    ptw_reset(&t, 5000);
    ptw_arm(&t, "wifi.watch", "WATCH");
    ptw_arm(&t, "wifi.new", "NEW");
    CHECK_EQ(ptw_load(&t, blob, len), 1);
    CHECK(!on(&t, "wifi.watch") && on(&t, "wifi.new"), "off stays off beside a new watch");
}

/* The ring as it ships now: the sixteen of the older firmware, with one
 * more in the middle of them. */
static void arm_seventeen(ptw_state_st *s)
{
    static const struct { const char *id; uint8_t period; bool on; } k[] = {
        { "wifi.watch", 1, true },    { "wifi.twin", 1, true },
        { "wifi.mirage", 1, true },   { "rf.rival", 2, true },
        { "net.roster", 1, true },    { "wifi.karma", 3, true },
        { "wifi.harvest", 4, true },  { "wifi.tamper", 4, true },
        { "wifi.ward", 1, false },    { "wifi.census", 2, true },
        { "ble.vigil", 3, true },     { "wifi.probe", 2, false },
        { "wifi.squall", 2, false },  { "mic.whisper", 2, false },
        { "wifi.sentinel", 3, false }, { "wifi.spectrum", 3, false },
        { "train.footprint", 4, false },
    };
    ptw_reset(s, 5000);
    for (unsigned i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        const int slot = ptw_arm_every(s, k[i].id, "X", k[i].period);
        if (!k[i].on) {
            ptw_set_armed(s, (unsigned)slot, false);
        }
    }
}

static void test_tower_the_older_save_is_carried_over(void)
{
    banner("tower: a save kept by position is carried over, once");
    static const char *const old[16] = {
        "wifi.watch", "wifi.twin", "wifi.mirage", "rf.rival", "net.roster",
        "wifi.karma", "wifi.harvest", "wifi.ward", "wifi.census", "ble.vigil",
        "wifi.probe", "wifi.squall", "mic.whisper", "wifi.sentinel",
        "wifi.spectrum", "train.footprint",
    };
    ptw_state_st s;
    uint8_t per[PTW_MAX_WATCHES];

    /* An owner who armed all sixteen. */
    for (unsigned i = 0; i < PTW_MAX_WATCHES; i++) {
        per[i] = 1;
    }
    for (unsigned i = 0; i < 16u; i++) {
        per[i] = (uint8_t)(1u + (i % PTW_MAX_PERIOD));
    }
    arm_seventeen(&s);
    CHECK_EQ(s.n, 17);
    CHECK_EQ(ptw_load_v2(&s, 16, 0xFFFFu, per, sizeof(per)), 16);
    unsigned armed = 0;
    for (unsigned i = 0; i < 16u; i++) {
        armed += on(&s, old[i]) ? 1u : 0u;
        CHECK(every(&s, old[i]) == 1u + (i % PTW_MAX_PERIOD),
              "%s takes its turn as often as it did (%u)", old[i], every(&s, old[i]));
    }
    CHECK_EQ(armed, 16);
    CHECK(on(&s, "wifi.tamper"), "the watch added since keeps what it shipped with");
    CHECK_EQ(every(&s, "wifi.tamper"), 4);

    /* POSITION EIGHT USED TO BE WARD. In today's ring it is the new watch,
     * so a bitmap read against today's order would arm the wrong one. */
    arm_seventeen(&s);
    memset(per, 1, sizeof(per));
    per[7] = 3;
    CHECK_EQ(ptw_load_v2(&s, 16, (uint16_t)((1u << 0) | (1u << 7)), per, sizeof(per)), 16);
    CHECK(on(&s, "wifi.watch") && on(&s, "wifi.ward"), "the two that were on");
    CHECK(!on(&s, "wifi.twin") && !on(&s, "wifi.harvest") && !on(&s, "wifi.census") &&
          !on(&s, "train.footprint"), "the fourteen that were off");
    CHECK_EQ(every(&s, "wifi.ward"), 3);
    CHECK_EQ(every(&s, "wifi.harvest"), 1);
    CHECK(on(&s, "wifi.tamper"), "the new watch is not Ward's bit");
    CHECK_EQ(every(&s, "wifi.tamper"), 4);

    /* The last of the sixteen has a bit too. */
    arm_seventeen(&s);
    CHECK_EQ(ptw_load_v2(&s, 16, (uint16_t)(1u << 15), NULL, 0), 16);
    CHECK(on(&s, "train.footprint") && !on(&s, "wifi.watch"), "bit fifteen is Footprint");
    CHECK_EQ(every(&s, "wifi.karma"), 3);

    /* A save of any other length never meant these sixteen. */
    arm_seventeen(&s);
    const choice_t before = choice_of(&s);
    CHECK_EQ(ptw_load_v2(&s, 15, 0xFFFFu, per, sizeof(per)), -1);
    CHECK_EQ(ptw_load_v2(&s, 17, 0xFFFFu, per, sizeof(per)), -1);
    CHECK_EQ(ptw_load_v2(&s, 0, 0xFFFFu, per, sizeof(per)), -1);
    /* Nor did an empty bitmap: the older firmware could not save one. */
    CHECK_EQ(ptw_load_v2(&s, 16, 0, per, sizeof(per)), -1);
    CHECK_EQ(ptw_load_v2(NULL, 16, 0xFFFFu, per, sizeof(per)), -1);
    CHECK(same_choice(&s, &before), "refused: nothing changed");

    /* A short list of periods: the arming is taken, the missing periods
     * stay as shipped. */
    arm_seventeen(&s);
    per[0] = 4;
    per[1] = 4;
    CHECK_EQ(ptw_load_v2(&s, 16, 0xFFFFu, per, 1), 16);
    CHECK_EQ(every(&s, "wifi.watch"), 4);
    CHECK_EQ(every(&s, "wifi.twin"), 1);
    CHECK_EQ(every(&s, "wifi.karma"), 3);

    /* Carried over, then saved by name: the next boot needs no carrying. */
    arm_seventeen(&s);
    ptw_load_v2(&s, 16, 0xFFFFu, NULL, 0);
    uint8_t blob[PTW_SAVE_MAX];
    const size_t len = ptw_save(&s, NULL, 0, blob, sizeof(blob));
    const choice_t want = choice_of(&s);
    arm_seventeen(&s);
    CHECK_EQ(ptw_load(&s, blob, len), 17);
    CHECK(same_choice(&s, &want), "seventeen kept by name");
}

void test_tower(void)
{
    test_tower_one_watch_can_be_acknowledged();
    test_tower_a_clockless_check_can_be_seen_to_stop();
    /* The ring's own five words are on the glass too. */
    for (int st = PTW_UNKNOWN; st <= PTW_ALARM; st++) {
        CHECK_BAND_WORD(ptw_state_name((ptw_state_t)st));
        test_tower_the_choice_is_kept_by_name();
    test_tower_a_missing_watch_keeps_its_choice();
    test_tower_a_save_that_is_not_one_changes_nothing();
    test_tower_a_save_cannot_empty_the_ring();
    test_tower_the_older_save_is_carried_over();
}
    test_tower_disarm_keeps_the_latch();
    test_tower_disarm_current_moves_on();
    test_tower_latches_what_it_caught();
    test_tower_peak_only_rises();
    test_tower_arming_is_customisable();
    test_tower_cannot_empty_itself();
    test_tower_period_is_editable();
    test_tower_disarm_the_active_watch();
    test_tower_periods_protect_the_fast_watches();
    test_tower_period_scales_freshness();
    test_tower_all_slow_still_turns();
    test_tower_arming();
    test_tower_unknown_is_not_quiet();
    test_tower_freshness_fades();
    test_tower_freshness_scales_with_ring();
    test_tower_worst_leads();
    test_tower_rotation();
    test_tower_holds_on_evidence();
    test_tower_hold_cannot_starve_the_ring();
    test_tower_a_trickle_cannot_starve_the_far_side();
    test_tower_goes_back_to_the_interrupted_watch();
    test_tower_a_lens_hold_ends();
    test_tower_hostile_and_preempt();
    test_tower_empty();
}

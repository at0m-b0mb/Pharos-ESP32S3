/* Host tests for the plumbing between a correct verdict and the owner: the
 * second attack on a network, a ring of one watch, a check left open, the
 * hand-over budget, and a jam detector that must not be outvoted by its own
 * uptime.
 *
 * None of these is a detector being wrong. Each is a right answer that did
 * not arrive, or stopped arriving after the device had been on for a while.
 *
 * The ring and the alert live in the UI, which only builds for the device.
 * The DECISIONS live in the tower engine, and the small loops below are the
 * UI's own call sites around them - ui_tower.inc (tower_rotate) and
 * ui_findings.inc (attack_latch_tick, alert_candidate) - so what is tested
 * here is the code the device runs, driven the way the device drives it.
 */
#include <string.h>

#include "pharos_conf.h"
#include "pharos_sight.h"
#include "pharos_squall.h"
#include "pharos_tower.h"
#include "test_support.h"

#define SEC 1000000ull
#define TICK 50000ull    /* the UI loop: twenty times a second */
#define JUDGE 250000ull  /* a listening watch is judged four times a second */

/* ---- the alert path, as the UI runs it -------------------------------- */

static const uint8_t k_ap[6] = { 0xAC, 0x22, 0x0B, 0x10, 0x20, 0x30 };
static const char *k_nm = "Deauth: Home-WiFi ch6";

typedef struct {
    ptw_state_st tower;
    psg_t book;
    uint64_t noted_ep_us;
    unsigned alerts;
    uint64_t last_alert_us;
    bool report_first; /* the order the two engine calls are made in */
} alarm_t;

static void alarm_reset(alarm_t *a, const char *id)
{
    memset(a, 0, sizeof(*a));
    ptw_reset(&a->tower, 5000);
    ptw_arm(&a->tower, id, "WATCH");
    psg_reset(&a->book, 0);
}

/* ui_findings.inc, attack_latch_tick, for the one watch. */
static void latch_tick(alarm_t *a)
{
    const ptw_watch_t *w = &a->tower.w[0];
    if (w->ep_state < PTW_ELEVATED || w->ep_us == a->noted_ep_us) {
        return;
    }
    a->noted_ep_us = w->ep_us;
    const ph_conf_t c = (w->ep_state >= PTW_ALARM) ? PH_CONF_HIGH : PH_CONF_MED;
    const int had = psg_find(&a->book, PCAT_ATTACK, k_nm, k_ap);
    if (had >= 0 && (a->book.it[had].acked ||
                     ptw_episode_since(&a->tower, 0, a->book.it[had].last_us))) {
        psg_reopen(&a->book, had, w->ep_us);
    }
    psg_note(&a->book, PCAT_ATTACK, c, k_nm, k_ap, w->ep_us);
}

/* ui_findings.inc, alert_candidate and alert_check. */
static void alert_tick(alarm_t *a, uint64_t now)
{
    for (unsigned i = 0; i < a->book.n; i++) {
        psg_item_t *it = &a->book.it[i];
        if (it->cat != PCAT_ATTACK ||
            !ph_alert_passes((ph_conf_t)it->conf, PH_FILTER_DEFAULT) || it->acked) {
            continue;
        }
        const bool never = (it->alerted_us == 0);
        const bool upgraded = !never && it->conf > it->alerted_conf;
        if ((!never && !upgraded) || it->conf < PH_CONF_HIGH) {
            continue;
        }
        it->alerted_us = now;
        it->alerted_conf = it->conf;
        a->alerts++;
        a->last_alert_us = now;
    }
}

/* One reading from the watch, then the UI's tick. `hostile` is the lens's
 * own frame clock for this reading, 0 when it reports none. */
static void reading(alarm_t *a, ptw_state_t st, uint8_t score, uint64_t hostile,
                    uint64_t now)
{
    const char *id = a->tower.w[0].id;
    if (a->report_first) {
        ptw_report(&a->tower, id, st, score, 96, now);
        ptw_hostile(&a->tower, id, hostile);
    } else {
        ptw_hostile(&a->tower, id, hostile);
        ptw_report(&a->tower, id, st, score, 96, now);
    }
    latch_tick(a);
    alert_tick(a, now);
}

/* A flood: ALARM at `score` for `secs`, frames arriving all the while. */
static uint64_t flood(alarm_t *a, uint64_t t, unsigned secs, uint8_t score)
{
    const uint64_t end = t + secs * SEC;
    for (; t < end; t += JUDGE) {
        reading(a, PTW_ALARM, score, t, t);
    }
    return t;
}

static uint64_t quiet(alarm_t *a, uint64_t t, unsigned secs)
{
    const uint64_t end = t + secs * SEC;
    for (; t < end; t += JUDGE) {
        reading(a, PTW_QUIET, 0, 0, t);
    }
    return t;
}

static void test_second_attack_is_announced(void)
{
    banner("alert: a second attack on the same network is announced again");
    for (int order = 0; order < 2; order++) {
        alarm_t a;
        alarm_reset(&a, "wifi.watch");
        a.report_first = (order == 1);

        /* Twenty seconds of flood at the camped ceiling. Nobody is there to
         * press anything. */
        uint64_t t = flood(&a, 10 * SEC, 20, 88);
        CHECK_EQ(a.alerts, 1);
        t = quiet(&a, t, 3600);
        CHECK_EQ(a.alerts, 1);

        /* An hour later the same network is taken down again, and the score
         * is what it was: it saturates, so this is the ordinary case. */
        const uint64_t ep2 = t;
        t = flood(&a, t, 60, 88);
        CHECK(a.alerts == 2, "the second attack interrupts (alerts=%u, order %d)",
              a.alerts, order);
        CHECK(a.last_alert_us >= ep2 && a.last_alert_us < ep2 + 2 * SEC,
              "and does so as it begins, not a minute in");
        CHECK(a.book.n == 1, "it is the same entry, not a second one");
        CHECK(a.book.it[0].first_us >= ep2,
              "dated from this episode, so \"while you were away\" counts it");

        /* A weaker one an hour after that: still an attack, still said. */
        t = quiet(&a, t, 3600);
        const uint64_t ep3 = t;
        t = flood(&a, t, 60, 80);
        CHECK(a.alerts == 3, "nor does a weaker third go unsaid (alerts=%u)", a.alerts);

        /* What the front page remembers is untouched by all this: the worst
         * since anybody looked, at its true level - and when it was last
         * that bad, which is now the third time, not the first. */
        ptw_summary_t sum;
        ptw_summarise(&a.tower, t, &sum);
        CHECK(sum.latched_state == PTW_ALARM, "the latch still holds the worst");
        CHECK_EQ(a.tower.w[0].peak_score, 88);
        CHECK(sum.latched_age_s <= 60u,
              "and its age is the newest attack's, not the first one's (%us)",
              (unsigned)sum.latched_age_s);
        CHECK(a.tower.w[0].peak_us >= ep3, "the latch is dated to the last episode");
    }
}

/* THE NEAREST THING THAT MUST STAY QUIET: one attack that is simply still
 * going on. Its score moves about, frames arrive in bursts with seconds
 * between them, and it is one episode with one announcement. */
static void test_one_attack_is_one_announcement(void)
{
    banner("alert: an attack still going on is not announced twice");
    for (int order = 0; order < 2; order++) {
        alarm_t a;
        alarm_reset(&a, "wifi.watch");
        a.report_first = (order == 1);

        static const struct { ptw_state_t st; uint8_t score; } k_wobble[] = {
            { PTW_ALARM, 88 }, { PTW_ALARM, 71 }, { PTW_ELEVATED, 60 },
            { PTW_ALARM, 88 }, { PTW_NOTED, 30 }, { PTW_ALARM, 84 },
            { PTW_ELEVATED, 47 }, { PTW_ALARM, 88 },
        };
        uint64_t t = 10 * SEC;
        uint64_t frame = t;
        for (unsigned i = 0; i < 5u * 60u * 4u; i++, t += JUDGE) {
            /* A burst of frames every ten seconds: inside the quiet period,
             * so the attack never stopped. */
            if ((i % 40u) < 8u) {
                frame = t;
            }
            const unsigned k = (i / 12u) % (sizeof(k_wobble) / sizeof(k_wobble[0]));
            reading(&a, k_wobble[k].st, k_wobble[k].score,
                    k_wobble[k].st >= PTW_ELEVATED ? frame : 0, t);
        }
        CHECK(a.alerts == 1, "five minutes of one attack: one alert (got %u, order %d)",
              a.alerts, order);

        /* And the score draining out of its window after the frames stop is
         * not evidence rising again: forty seconds of a stale ALARM with no
         * new frame is the end of this episode, not the start of another. */
        for (unsigned i = 0; i < 160u; i++, t += JUDGE) {
            reading(&a, PTW_ALARM, 88, frame, t);
        }
        t = quiet(&a, t, 120);
        CHECK(a.alerts == 1, "a reading that has not aged out yet is not a new attack "
              "(got %u)", a.alerts);
    }
}

static void test_a_new_episode_earns_its_own_grade(void)
{
    banner("alert: a new episode is graded on its own evidence");
    alarm_t a;
    alarm_reset(&a, "wifi.watch");

    uint64_t t = flood(&a, 10 * SEC, 20, 88);
    t = quiet(&a, t, 600);
    CHECK_EQ(a.alerts, 1);

    /* The second episode never gets past "possible": a few frames, a score
     * of 50. The network was attacked for certain ten minutes ago, and that
     * must not lend this one its certainty. */
    const uint64_t ep2 = t;
    for (unsigned i = 0; i < 80u; i++, t += JUDGE) {
        reading(&a, PTW_ELEVATED, 50, t, t);
    }
    CHECK(a.alerts == 1, "a possible attack does not interrupt (got %u)", a.alerts);
    CHECK(a.book.it[0].conf == PH_CONF_MED, "it waits on the front page as possible");
    CHECK(a.book.it[0].first_us >= ep2, "under its own date");
    CHECK_EQ(a.tower.w[0].ep_state, PTW_ELEVATED);
    CHECK(a.tower.w[0].peak_state == PTW_ALARM, "while the latch keeps the worst");

    /* ...and when the same episode does become certain, it is said once. */
    t = flood(&a, t, 30, 75);
    CHECK(a.alerts == 2, "risen to certain: announced (got %u)", a.alerts);
    t = flood(&a, t, 30, 88);
    CHECK(a.alerts == 2, "and a higher score in the same episode is not a new alert");
}

static void test_acknowledge_and_standing_facts(void)
{
    banner("alert: acknowledging, and watches with no frame clock");

    /* The path that always worked still does: seen, cleared, heard again. */
    alarm_t a;
    alarm_reset(&a, "wifi.watch");
    uint64_t t = flood(&a, 10 * SEC, 20, 88);
    t = quiet(&a, t, 60);
    ptw_acknowledge(&a.tower);
    psg_acknowledge(&a.book);
    ptw_summary_t sum;
    ptw_summarise(&a.tower, t, &sum);
    CHECK(sum.latched_index < 0, "acknowledged: nothing latched");
    CHECK_EQ(a.tower.w[0].ep_state, PTW_UNKNOWN);
    t = quiet(&a, t, 60);
    CHECK_EQ(a.alerts, 1);
    t = flood(&a, t, 20, 88);
    CHECK(a.alerts == 2, "after an acknowledgement the next attack is announced");

    /* A watch that was not judged while the air was quiet - switched off
     * for half an hour and on again - still sees the gap, because the gap
     * is between the frames themselves. */
    alarm_reset(&a, "wifi.watch");
    ptw_arm(&a.tower, "wifi.census", "CENSUS"); /* so Watch can be switched off */
    t = flood(&a, 10 * SEC, 20, 88);
    CHECK(ptw_set_armed(&a.tower, 0, false), "switched off");
    t += 1800 * SEC; /* nothing reported at all */
    CHECK(ptw_set_armed(&a.tower, 0, true), "and on again");
    t = flood(&a, t, 20, 88);
    CHECK(a.alerts == 2, "a gap nobody reported through is still a gap (got %u)",
          a.alerts);

    /* A FINDING THAT STANDS WHILE THE RADIO IS ELSEWHERE IS NOT A NEW ONE
     * EACH TIME THE RADIO COMES BACK. A copied network is heard only on its
     * own channel; the ring is away from it for a minute at a time, the
     * frame clock goes quiet, and the watch goes on saying what it found.
     * Twenty returns to that channel are one attack. */
    alarm_reset(&a, "wifi.twin");
    t = 10 * SEC;
    uint64_t heard = 0;
    for (unsigned lap = 0; lap < 20u; lap++) {
        for (unsigned i = 0; i < 20u; i++, t += JUDGE) {
            heard = t;
            reading(&a, PTW_ALARM, 80, heard, t);
        }
        for (unsigned i = 0; i < 240u; i++, t += JUDGE) {
            reading(&a, PTW_ALARM, 80, heard, t);
        }
    }
    CHECK(a.alerts == 1, "heard again after a minute away, twenty times: one alert "
          "(got %u)", a.alerts);

    /* ...and bursts whose pauses the watch's own window bridges - frames
     * every twenty seconds, the reading never coming down between them -
     * are one attack as well. */
    alarm_reset(&a, "wifi.watch");
    t = 10 * SEC;
    for (unsigned burst = 0; burst < 30u; burst++) {
        heard = t;
        for (unsigned i = 0; i < 80u; i++, t += JUDGE) {
            reading(&a, i < 8u ? PTW_ALARM : PTW_ELEVATED, i < 8u ? 88 : 55,
                    i < 8u ? t : heard + 7u * JUDGE, t);
        }
    }
    CHECK(a.alerts == 1, "thirty bursts the reading never came down between: "
          "one alert (got %u)", a.alerts);

    /* AN EVIL TWIN IS A STANDING FACT. A watch with no frame clock has
     * nothing to say its episode ended, and a reading that dips and comes
     * back - which a watch judged from thin overheard evidence does all day -
     * must not put the card up again each time. */
    alarm_reset(&a, "wifi.twin");
    t = 10 * SEC;
    for (unsigned lap = 0; lap < 20u; lap++) {
        for (unsigned i = 0; i < 40u; i++, t += JUDGE) {
            reading(&a, PTW_ALARM, 80, 0, t);
        }
        for (unsigned i = 0; i < 200u; i++, t += JUDGE) {
            reading(&a, (lap & 1u) ? PTW_NOTED : PTW_QUIET, 10, 0, t);
        }
    }
    CHECK(a.alerts == 1, "twenty dips and returns: one alert (got %u)", a.alerts);
    ptw_acknowledge(&a.tower);
    psg_acknowledge(&a.book);
    for (unsigned i = 0; i < 40u; i++, t += JUDGE) {
        reading(&a, PTW_ALARM, 80, 0, t);
    }
    CHECK(a.alerts == 2, "seen, and still there: said again, as before");

    /* Bounds. */
    CHECK(!ptw_episode_since(NULL, 0, 0), "no tower, no episode");
    CHECK(!ptw_episode_since(&a.tower, 99, 0), "nor a watch that is not there");
}

/* ---- the ring, as the UI turns it ------------------------------------- */

typedef struct {
    ptw_state_st t;
    const char *live;   /* pharos_lens_active() */
    bool on;            /* s_tower_on */
    const char *broken; /* a lens that will not start */
    unsigned starts, asked_broken, handovers;
    unsigned held[PTW_MAX_WATCHES];
} ring_t;

static const char *k_ids[3] = { "wifi.watch", "wifi.twin", "ble.vigil" };

static void ring_boot(ring_t *r, unsigned armed)
{
    memset(r, 0, sizeof(*r));
    ptw_reset(&r->t, 5000);
    for (unsigned i = 0; i < 3u; i++) {
        ptw_arm(&r->t, k_ids[i], k_ids[i]);
    }
    for (unsigned i = armed; i < 3u; i++) {
        ptw_set_armed(&r->t, i, false);
    }
    r->on = true;
}

/* The tail of tower_rotate, and the switch the main loop then makes. */
static void ring_tick(ring_t *r, uint64_t now)
{
    if (r->on) {
        bool changed = false;
        const int who = ptw_turn(&r->t, now, false, &changed);
        r->handovers += changed ? 1u : 0u;
        const char *next = ptw_start_due(&r->t, who, changed, r->live);
        if (next) {
            r->starts++;
            if (r->broken && strcmp(next, r->broken) == 0) {
                r->asked_broken++;
                r->live = NULL; /* a start that fails leaves nobody on the radio */
            } else {
                r->live = next;
            }
        }
    }
    const int li = r->live ? ptw_find(&r->t, r->live) : -1;
    if (li >= 0) {
        r->held[li]++;
    }
}

/* Run for `secs`; returns the ticks on which the ring was on and no lens
 * of its own was running. */
static unsigned ring_run(ring_t *r, uint64_t *now, unsigned secs)
{
    unsigned deaf = 0;
    for (unsigned i = 0; i < secs * 20u; i++, *now += TICK) {
        ring_tick(r, *now);
        if (r->on && (!r->live || ptw_find(&r->t, r->live) < 0 ||
                      !r->t.w[ptw_find(&r->t, r->live)].armed)) {
            deaf++;
        }
    }
    return deaf;
}

static void test_ring_restarts_its_watch(void)
{
    banner("ring: whoever's turn it is gets the radio back, even in a ring of one");
    const unsigned slice = 5u * 20u; /* ticks */

    for (unsigned armed = 1; armed <= 3u; armed++) {
        /* away_s: how long the owner had something else open. Two seconds
         * lands inside a slice; three minutes is long past it. */
        static const unsigned k_away_s[] = { 2, 180 };
        for (unsigned v = 0; v < 2u; v++) {
            ring_t r;
            ring_boot(&r, armed);
            uint64_t now = 1 * SEC;
            CHECK(ring_run(&r, &now, 62) == 0, "%u armed: watching from boot", armed);

            /* OPEN SOMETHING BY HAND, COME HOME. lens_switch pauses the ring
             * and puts the chosen lens on the radio; go_home halts it and
             * turns the ring back on. */
            r.on = false;
            r.live = "sys.ring";
            now += (uint64_t)k_away_s[v] * SEC;
            r.live = NULL;
            r.on = true;
            memset(r.held, 0, sizeof(r.held));
            const unsigned deaf = ring_run(&r, &now, 3600);
            CHECK(deaf <= slice,
                  "%u armed, away %us: back on the radio within a slice "
                  "(deaf for %u ticks of 72000)", armed, k_away_s[v], deaf);
            CHECK(r.live != NULL, "%u armed: a watch holds the radio an hour later",
                  armed);
            for (unsigned i = 0; i < armed; i++) {
                CHECK(r.held[i] > 0, "%u armed: %s had its turns", armed, k_ids[i]);
            }

            /* THE IDLE RETURN. The same call (go_home, then the ring on),
             * reached by the clock instead of a finger, from a check that
             * is itself one of the ring's own watches. */
            r.on = false;
            r.live = k_ids[0];
            now += 121 * SEC;
            r.live = NULL;
            r.on = true;
            CHECK(ring_run(&r, &now, 600) <= slice,
                  "%u armed: the idle return goes back on guard", armed);

            /* THE RING STARTED AGAIN WITH SOMETHING ELSE STILL RUNNING (the
             * console can do this). Its own watch takes the radio. */
            r.on = false;
            r.live = "wifi.spectrum";
            now += (uint64_t)k_away_s[v] * SEC;
            r.on = true;
            CHECK(ring_run(&r, &now, 600) <= slice,
                  "%u armed: a ring resumed over another lens takes the radio back",
                  armed);

            /* A CONSOLE STOP while the ring runs: the lens is halted and
             * nothing else changes. */
            r.live = NULL;
            CHECK(ring_run(&r, &now, 600) <= slice,
                  "%u armed: a halted lens is restarted", armed);
        }
    }

    /* THE ORDINARY ROTATION IS NOT DISTURBED: one start per hand-over, no
     * more. A restart on every tick would tear the receiver down twenty
     * times a second. */
    {
        ring_t r;
        ring_boot(&r, 3);
        uint64_t now = 1 * SEC;
        CHECK(ring_run(&r, &now, 600) == 0, "three armed: never deaf");
        CHECK(r.starts == r.handovers, "one start per hand-over (%u starts, %u turns)",
              r.starts, r.handovers);
        CHECK(r.starts >= 118u && r.starts <= 121u, "a turn every five seconds (%u)",
              r.starts);
    }
    {
        ring_t r;
        ring_boot(&r, 1);
        uint64_t now = 1 * SEC;
        CHECK(ring_run(&r, &now, 600) == 0, "one armed: never deaf");
        CHECK(r.starts == 1u, "one armed and undisturbed: started once (%u)", r.starts);
    }

    /* A WATCH THAT WILL NOT START IS ASKED ONCE A SLICE, not on every tick:
     * the failure it is most likely to have is memory, and hammering the
     * driver is how that gets worse. */
    {
        ring_t r;
        ring_boot(&r, 1);
        r.broken = k_ids[0];
        uint64_t now = 1 * SEC;
        (void)ring_run(&r, &now, 60);
        CHECK(r.starts >= 11u && r.starts <= 13u,
              "a ring of one broken watch: asked once per slice (%u in a minute)",
              r.starts);
    }
    {
        ring_t r;
        ring_boot(&r, 3);
        r.broken = k_ids[1];
        uint64_t now = 1 * SEC;
        (void)ring_run(&r, &now, 600);
        CHECK(r.asked_broken >= 39u && r.asked_broken <= 41u,
              "three armed, one broken: asked on its own turns only (%u in ten minutes)",
              r.asked_broken);
        CHECK(r.held[0] > 3000u && r.held[2] > 3000u,
              "and the other two keep their slices");
    }

    /* Bounds. */
    {
        ring_t r;
        ring_boot(&r, 3);
        CHECK(ptw_start_due(NULL, 0, true, NULL) == NULL, "no tower: nothing to start");
        CHECK(ptw_start_due(&r.t, -1, true, NULL) == NULL, "nobody's turn: nothing");
        CHECK(ptw_start_due(&r.t, 99, true, NULL) == NULL, "out of range: nothing");
    }
}

/* ---- the hand-over budget --------------------------------------------- */

static unsigned harvest_handovers(bool watch_armed, unsigned *watch_grabs)
{
    ptw_state_st tw;
    ptw_grabs_t g;
    memset(&g, 0, sizeof(g));
    ptw_reset(&tw, 5000);
    ptw_arm(&tw, "wifi.twin", "TWIN");
    ptw_arm(&tw, "wifi.harvest", "HARVEST");
    ptw_arm(&tw, "wifi.watch", "WATCH");
    ptw_set_armed(&tw, 2, watch_armed);
    unsigned harvest = 0, watch = 0;
    uint64_t overheard = 0;
    /* Ten minutes of a deauthentication flood: the radio's tally is always
     * fresh, and Harvest, overhearing, wants the radio throughout. The
     * listeners are sampled four times a second; the trigger runs every
     * tick. This is tower_rotate's two out-of-turn branches, in order. */
    for (uint64_t now = 1 * SEC; now < 601 * SEC; now += TICK) {
        bool wants = false;
        if (now - overheard >= JUDGE) {
            overheard = now;
            wants = true;
        }
        if (wants && ptw_grab(&tw, &g, "wifi.harvest", now)) {
            harvest++;
            continue;
        }
        if (ptw_disconnect_trigger(60, now - 10000, now, ptw_grab_last(&g)) &&
            ptw_grab(&tw, &g, "wifi.watch", now)) {
            watch++;
            continue;
        }
    }
    if (watch_grabs) {
        *watch_grabs = watch;
    }
    return harvest;
}

static void test_grab_is_charged_only_when_it_happens(void)
{
    banner("ring: a hand-over that hands nothing over costs nothing");
    unsigned watch = 0;
    const unsigned alone = harvest_handovers(false, &watch);
    CHECK_EQ(watch, 0);
    CHECK(alone >= 29u && alone <= 31u,
          "Watch off: Harvest gets the whole budget, three a minute (%u in ten)", alone);

    /* With Watch armed the two share it, and that is the design. */
    const unsigned shared = harvest_handovers(true, &watch);
    CHECK(shared + watch >= 29u && shared + watch <= 31u,
          "Watch on: the budget is still three a minute (%u + %u)", shared, watch);
    CHECK(watch > 0u, "and the disconnect trigger still hands Watch the radio");

    ptw_state_st tw;
    ptw_grabs_t g;
    memset(&g, 0, sizeof(g));
    ptw_reset(&tw, 5000);
    ptw_arm(&tw, "wifi.twin", "TWIN");
    ptw_arm(&tw, "wifi.watch", "WATCH");
    ptw_set_armed(&tw, 1, false);
    const uint64_t b = 1000 * SEC;
    CHECK(!ptw_grab(&tw, &g, "wifi.watch", b), "a watch that is off is handed nothing");
    CHECK(!ptw_grab(&tw, &g, "no.such", b), "nor one that does not exist");
    CHECK(ptw_grab_last(&g) == 0, "and neither is charged to the budget");
    CHECK(ptw_grab(&tw, &g, "wifi.twin", b), "an armed watch is");
    CHECK(ptw_grab_last(&g) == b, "and that is charged");
    CHECK_EQ((int)tw.cursor, 0);
    /* The budget is not loosened by any of this. */
    CHECK(!ptw_grab(&tw, &g, "wifi.twin", b + 10 * SEC), "not again inside fifteen seconds");
    CHECK(ptw_grab(&tw, &g, "wifi.twin", b + 16 * SEC), "after it, yes");
    CHECK(ptw_grab(&tw, &g, "wifi.twin", b + 32 * SEC), "and a third");
    CHECK(!ptw_grab(&tw, &g, "wifi.twin", b + 48 * SEC), "a fourth inside the minute is refused");
    CHECK(!ptw_grab(&tw, NULL, "wifi.twin", b + 200 * SEC), "no budget, no grab");
    CHECK(!ptw_grab(NULL, &g, "wifi.twin", b + 200 * SEC), "no tower, no grab");
    CHECK(ptw_grab_last(&g) == b + 32 * SEC, "and a refusal is not charged either");
}

/* ---- a check left open ------------------------------------------------ */

static void test_left_open_goes_back_on_guard(void)
{
    banner("ring: a check left open goes back on guard, whichever page was showing");
    const uint64_t lim = 120 * SEC;

    /* The rule does not ask which of the check's pages is on the glass. */
    CHECK_EQ(ptw_left_open(false, false, "wifi.census", lim + 1, lim), PTW_IDLE_RETURN);
    CHECK_EQ(ptw_left_open(false, false, "sys.ring", lim + 1, lim), PTW_IDLE_RETURN);
    CHECK_EQ(ptw_left_open(false, false, "mic.whisper", 3600 * SEC, lim), PTW_IDLE_RETURN);

    /* Not before the time is up. */
    CHECK_EQ(ptw_left_open(false, false, "wifi.census", lim, lim), PTW_IDLE_NO);
    CHECK_EQ(ptw_left_open(false, false, "wifi.census", 0, lim), PTW_IDLE_NO);

    /* THE EXEMPTIONS THAT ARE THERE ON PURPOSE. Walking toward a
     * transmitter and running a drill are things somebody is doing. */
    CHECK_EQ(ptw_left_open(false, false, "wifi.locate", lim + 1, lim), PTW_IDLE_BUSY);
    CHECK_EQ(ptw_left_open(false, false, "train.footprint", lim + 1, lim), PTW_IDLE_BUSY);
    CHECK_EQ(ptw_left_open(false, false, "wifi.locate", PTW_BUSY_LIMITS * lim, lim), PTW_IDLE_BUSY);
    /* ...BUT NOT FOR EVER. "Busy" excused them without limit, so FIND IT
     * left open on a desk stopped the ring until the next boot. Nobody walks
     * toward a transmitter for ten minutes without touching the glass. */
    CHECK_EQ(ptw_left_open(false, false, "wifi.locate", PTW_BUSY_LIMITS * lim + 1, lim),
             PTW_IDLE_RETURN);
    CHECK_EQ(ptw_left_open(false, false, "train.range", 3600 * SEC, lim), PTW_IDLE_RETURN);
    CHECK_EQ(ptw_left_open(false, true, "wifi.locate", 3600 * SEC, lim), PTW_IDLE_NO);
    CHECK(ptw_left_open(false, false, "trainspotting", lim + 1, lim) == PTW_IDLE_RETURN,
          "the exemption is the training family, not a name that starts like it");

    /* A pause the owner chose from the ring's own row stands. */
    CHECK_EQ(ptw_left_open(false, true, "wifi.census", 3600 * SEC, lim), PTW_IDLE_NO);

    /* A LEAD IS WAITING FOR THE RADIO UNDER A PAGE NOBODY IS TOUCHING.
     *
     * A watch that overhears the start of an attack asks the ring for a
     * turn to judge it, and a paused ring grants none: with the System page
     * left open, Bluetooth pairing spam was overheard, asked, and was never
     * judged (bench, 2026-12-22 - the drill's whole length passed without
     * an alert). Two minutes is the right wait for a page merely left open
     * and far too long for that. With a lead waiting, the page is given up
     * after PTW_LEAD_IDLE_US without a touch. */
    {
        const uint64_t lead = PTW_LEAD_IDLE_US;
        CHECK(lead < lim, "the lead's wait is the shorter one");
        CHECK_EQ(ptw_left_open_lead(false, false, "sys.system", lead, lim, true), PTW_IDLE_NO);
        CHECK_EQ(ptw_left_open_lead(false, false, "sys.system", lead + 1, lim, true),
                 PTW_IDLE_RETURN);
        /* Somebody using the page keeps it: the touch clock is young. */
        CHECK_EQ(ptw_left_open_lead(false, false, "sys.system", 3 * SEC, lim, true), PTW_IDLE_NO);
        /* The twin: no lead, and it is the old rule to the microsecond. */
        CHECK_EQ(ptw_left_open_lead(false, false, "sys.system", lead + 1, lim, false), PTW_IDLE_NO);
        CHECK_EQ(ptw_left_open_lead(false, false, "sys.system", lim, lim, false), PTW_IDLE_NO);
        CHECK_EQ(ptw_left_open_lead(false, false, "sys.system", lim + 1, lim, false),
                 PTW_IDLE_RETURN);
        /* A pause the owner chose is not ended by a lead, nor a running
         * ring disturbed, nor an empty glass. */
        CHECK_EQ(ptw_left_open_lead(false, true, "sys.system", 3600 * SEC, lim, true), PTW_IDLE_NO);
        CHECK_EQ(ptw_left_open_lead(true, false, "sys.system", 3600 * SEC, lim, true), PTW_IDLE_NO);
        CHECK_EQ(ptw_left_open_lead(false, false, NULL, 3600 * SEC, lim, true), PTW_IDLE_NO);
        /* Walking toward a transmitter is not interrupted by a lead: it
         * keeps the excuse it has, for as long as it has it. */
        CHECK_EQ(ptw_left_open_lead(false, false, "wifi.locate", lead + 1, lim, true), PTW_IDLE_NO);
        CHECK_EQ(ptw_left_open_lead(false, false, "wifi.locate", lim + 1, lim, true), PTW_IDLE_BUSY);
        CHECK_EQ(ptw_left_open_lead(false, false, "train.range", lead + 1, lim, true), PTW_IDLE_NO);
        CHECK_EQ(ptw_left_open_lead(false, false, "wifi.locate", PTW_BUSY_LIMITS * lim + 1, lim,
                                    true), PTW_IDLE_RETURN);
        /* A limit already shorter than the lead's is not lengthened. */
        CHECK_EQ(ptw_left_open_lead(false, false, "sys.system", 5 * SEC + 1, 5 * SEC, true),
                 PTW_IDLE_RETURN);
    }
    CHECK_EQ(ptw_left_open(false, true, NULL, 3600 * SEC, lim), PTW_IDLE_NO);

    /* A ring that is running has nothing to return to, and a ring that is
     * off with no lens open was not paused by opening one: this rule must
     * never be what starts it. */
    CHECK_EQ(ptw_left_open(true, false, "wifi.census", 3600 * SEC, lim), PTW_IDLE_NO);
    CHECK_EQ(ptw_left_open(false, false, NULL, 3600 * SEC, lim), PTW_IDLE_NO);
    CHECK_EQ(ptw_left_open(false, false, "", 3600 * SEC, lim), PTW_IDLE_NO);
}

/* ---- Squall: the present is not outvoted by the past ------------------- */

/* One visit as the lens feeds it: half a second on the channel, and the
 * radio's own airtime estimate (0.4 x decoded frames a second). */
static pq_dwell_t visit(uint8_t ch, uint16_t frames, uint16_t fcs)
{
    pq_dwell_t d;
    memset(&d, 0, sizeof(d));
    d.channel = ch;
    d.dwell_ms = 500;
    d.frames = frames;
    d.retries = (uint16_t)(frames / 20u);
    d.fcs_fail = fcs;
    d.busy_permil = (uint16_t)((frames * 2u * 4u) / 10u);
    d.peak_rssi = -40;
    return d;
}

static void sweep(pq_state_table_t *t, uint16_t frames, uint16_t fcs)
{
    for (uint8_t ch = 1; ch <= 13u; ch++) {
        const pq_dwell_t d = visit(ch, frames, fcs);
        pq_observe(t, &d);
    }
}

#define HEALTHY 30, 2  /* sixty frames a second decoding, a little corruption */
#define JAMMED 0, 300  /* nothing decodes; six hundred a second arrive broken */

/* Sweeps of a whole-band jam until some channel reads as denied. */
static unsigned sweeps_to_denial(pq_state_table_t *t)
{
    const pq_context_t camped = { .dwell_permil = 1000, .camped = true };
    pq_verdict_t v;
    unsigned n = 0;
    do {
        sweep(t, JAMMED);
        n++;
        pq_evaluate(t, &camped, &v);
    } while (v.n_denial == 0 && n < 100000u);
    return n;
}

static void test_squall_forgets(void)
{
    banner("squall: a jam is seen as fast after four hours as after one minute");
    const pq_context_t camped = { .dwell_permil = 1000, .camped = true };
    static pq_state_table_t t;
    pq_verdict_t v;

    /* A sweep is 6.5 s. Healthy air for a minute, and for four hours; then
     * the whole band is jammed. */
    pq_reset(&t);
    for (unsigned i = 0; i < 9u; i++) {
        sweep(&t, HEALTHY);
    }
    const unsigned after_minute = sweeps_to_denial(&t);

    pq_reset(&t);
    for (unsigned i = 0; i < 2215u; i++) {
        sweep(&t, HEALTHY);
    }
    pq_evaluate(&t, &camped, &v);
    CHECK_EQ(v.worst, PQ_STATE_HEALTHY);
    const unsigned after_hours = sweeps_to_denial(&t);

    CHECK(after_hours == after_minute,
          "uptime does not delay it (%u sweeps after a minute, %u after four hours)",
          after_minute, after_hours);
    CHECK(after_hours <= PQ_HISTORY,
          "and it is seen within the history the engine keeps (%u sweeps)", after_hours);
    pq_evaluate(&t, &camped, &v);
    CHECK(v.n_denial >= 3u, "across the band, not on one channel (%u)", v.n_denial);
    CHECK_EQ(v.worst, PQ_STATE_DENIAL);

    /* A JAM THAT GOES ON IS STILL A JAM. Rolling the history must not make
     * the engine get used to it. */
    for (unsigned i = 0; i < 1100u; i++) {
        sweep(&t, JAMMED);
    }
    pq_evaluate(&t, &camped, &v);
    CHECK(v.n_denial == 13u && v.worst == PQ_STATE_DENIAL,
          "two hours into a jam it still reads as one (%u channels, %s)",
          v.n_denial, pq_state_name(v.worst));

    /* AND IT CLEARS. The jammer is switched off; within the history the
     * denial is gone, and one full history later nothing of it is left. */
    unsigned n = 0;
    do {
        sweep(&t, HEALTHY);
        n++;
        pq_evaluate(&t, &camped, &v);
    } while (v.n_denial && n < 100000u);
    CHECK(n <= PQ_HISTORY, "denial is gone %u sweeps after the jam ends", n);
    for (; n < PQ_HISTORY; n++) {
        sweep(&t, HEALTHY);
    }
    pq_evaluate(&t, &camped, &v);
    static pq_state_table_t fresh;
    pq_verdict_t vf;
    pq_reset(&fresh);
    for (unsigned i = 0; i < PQ_HISTORY; i++) {
        sweep(&fresh, HEALTHY);
    }
    pq_evaluate(&fresh, &camped, &vf);
    CHECK(v.worst == vf.worst && v.score == vf.score && v.families == vf.families &&
          v.broken_permil == vf.broken_permil,
          "a full history later it reads exactly as air that was never jammed "
          "(%s %u vs %s %u)", pq_state_name(v.worst), v.score,
          pq_state_name(vf.worst), vf.score);
}

static void test_squall_window_is_not_jumpy(void)
{
    banner("squall: one bad visit in good air is still not a jam");
    const pq_context_t camped = { .dwell_permil = 1000, .camped = true };
    static pq_state_table_t t;
    pq_verdict_t v;

    /* THE NEAREST INNOCENT THING: a burst of interference that spoils one
     * visit to every channel - a microwave oven's minute - and then two in
     * a row. A short history could have made the engine quick to accuse;
     * it must take most of the history going bad, as before. */
    pq_reset(&t);
    for (unsigned i = 0; i < 2215u; i++) {
        sweep(&t, HEALTHY);
    }
    sweep(&t, JAMMED);
    pq_evaluate(&t, &camped, &v);
    CHECK(v.n_denial == 0u && v.worst != PQ_STATE_DENIAL,
          "one spoiled sweep is not denial (%s)", pq_state_name(v.worst));
    CHECK(v.score < 45u, "and stays under the line a finding needs (%u)", v.score);
    sweep(&t, JAMMED);
    pq_evaluate(&t, &camped, &v);
    CHECK(v.n_denial == 0u && v.worst != PQ_STATE_DENIAL,
          "nor two (%s)", pq_state_name(v.worst));
    CHECK(v.score < 45u, "still under the line (%u)", v.score);

    /* A busy building is a busy building at any uptime. */
    pq_reset(&t);
    for (unsigned i = 0; i < 2215u; i++) {
        sweep(&t, 600, 40);
    }
    pq_evaluate(&t, &camped, &v);
    CHECK_EQ(v.n_denial, 0);
    CHECK(v.worst == PQ_STATE_CONGESTED, "loud and working: congested (%s)",
          pq_state_name(v.worst));

    /* The first-boot rule is untouched: nothing is graded from two visits. */
    pq_reset(&t);
    sweep(&t, JAMMED);
    sweep(&t, JAMMED);
    pq_evaluate(&t, &camped, &v);
    CHECK_EQ(v.n_graded, 0);

    /* WHAT IS SUMMED IS EXACTLY THE LAST PQ_HISTORY VISITS. Twenty visits,
     * each with its own frame count, so a sum that kept one too many or
     * dropped the wrong one cannot come out right by accident. */
    pq_reset(&t);
    uint32_t want_frames = 0, want_fcs = 0, want_ms = 0;
    for (unsigned i = 1; i <= 20u; i++) {
        pq_dwell_t d = visit(6, (uint16_t)(i * 7u), (uint16_t)(i * 3u));
        d.dwell_ms = (uint16_t)(400u + i);
        pq_observe(&t, &d);
        if (i > 20u - PQ_HISTORY) {
            want_frames += i * 7u;
            want_fcs += i * 3u;
            want_ms += 400u + i;
        }
    }
    CHECK_EQ(t.ch[6].visits, PQ_HISTORY);
    CHECK_EQ(t.ch[6].frames_total, want_frames);
    CHECK_EQ(t.ch[6].fcs_fail_total, want_fcs);
    CHECK_EQ(t.ch[6].dwell_ms_total, want_ms);
    CHECK_EQ(t.n_seen, 1);
}

void test_fix_plumbing(void)
{
    test_second_attack_is_announced();
    test_one_attack_is_one_announcement();
    test_a_new_episode_earns_its_own_grade();
    test_acknowledge_and_standing_facts();
    test_ring_restarts_its_watch();
    test_grab_is_charged_only_when_it_happens();
    test_left_open_goes_back_on_guard();
    test_squall_forgets();
    test_squall_window_is_not_jumpy();
}

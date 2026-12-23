/* The air ledger: how much of the air was really heard, and for how long a
 * piece of evidence has existed. The properties that matter are honesty ones:
 * the share is never flattered, history survives a wrap, and a ceiling earned
 * through the real Watch engine climbs only with real time on the channel. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pharos_air.h"
#include "pharos_watch.h"
#include "test_support.h"

#define MS 1000ull
#define SEC 1000000ull

/* An even hop: `n_ch` channels, `dwell_ms` each, from t0 for `total_ms`.
 * Returns the time it stopped at. */
static uint64_t hop(pharos_air_t *a, uint64_t t0, uint32_t total_ms, unsigned n_ch,
                    uint32_t dwell_ms, uint8_t classes)
{
    uint64_t t = t0;
    unsigned c = 0;
    while (t < t0 + (uint64_t)total_ms * MS) {
        pair_visit(a, (uint8_t)(1u + c % n_ch), t, t + (uint64_t)dwell_ms * MS, classes);
        t += (uint64_t)dwell_ms * MS;
        c++;
    }
    return t;
}

static void test_air_share(void)
{
    banner("air: the share of time on a channel, never flattered");
    static pharos_air_t a;
    pair_reset(&a);
    const uint64_t t0 = 100ull * SEC;
    uint64_t t = hop(&a, t0, 30000, 13, 200, PAIR_CLS_MGMT);
    for (uint8_t ch = 1; ch <= 13; ch++) {
        const uint16_t p = pair_permil(&a, ch, t - 15ull * SEC, t);
        /* A floor on the true 77: never above it by more than rounding. */
        CHECK(p >= 55u && p <= 80u, "even hop: ch%u reads %u per mille", ch, p);
    }
    CHECK_EQ(pair_permil(&a, 14, t - 15ull * SEC, t), 0);
    CHECK_EQ(pair_permil(&a, 0, t - 15ull * SEC, t), 0);
    CHECK_EQ(pair_permil(&a, 15, t - 15ull * SEC, t), 0);

    /* Hop, then camp: the camped channel's share over the camp is high, and
     * over a window that reaches back into the hop it is honestly diluted. */
    pair_visit(&a, 6, t, t + 3ull * SEC, PAIR_CLS_MGMT);
    const uint64_t t2 = t + 3ull * SEC;
    const uint16_t camp4 = pair_permil(&a, 6, t2 - 4ull * SEC, t2);
    const uint16_t camp15 = pair_permil(&a, 6, t2 - 15ull * SEC, t2);
    CHECK(camp4 >= 500u, "3 s camped in a 4 s window reads %u", camp4);
    CHECK(camp15 < camp4 && camp15 >= 200u && camp15 <= 330u,
          "the same camp over 15 s is diluted to %u", camp15);
    CHECK(pair_permil(&a, 1, t2 - 4ull * SEC, t2) < 80u, "the others fall");

    /* THE OLD HOLE: 300 ms camped after a long hop used to read 1000, because
     * the counters had just been zeroed. */
    pair_reset(&a);
    t = hop(&a, t0, 20000, 13, 200, PAIR_CLS_MGMT);
    pair_visit(&a, 6, t, t + 300ull * MS, PAIR_CLS_MGMT);
    const uint16_t fresh = pair_permil(&a, 6, t + 300ull * MS - 15ull * SEC, t + 300ull * MS);
    CHECK(fresh < 150u, "300 ms camped after hopping is %u per mille, not 1000", fresh);

    /* One visit across three rows sums to its own length. */
    pair_reset(&a);
    const uint64_t v0 = 200ull * SEC + 1500ull * MS;
    pair_visit(&a, 3, v0, v0 + 5ull * SEC, PAIR_CLS_MGMT);
    uint32_t sum = 0;
    for (unsigned r = 0; r < PAIR_SLOTS; r++) {
        sum += a.on_ms[r][3];
    }
    CHECK(sum >= 4999u && sum <= 5001u, "a 5 s visit across rows sums to %u ms", sum);

    /* History older than the ring counts for nothing. */
    pair_reset(&a);
    pair_visit(&a, 9, 10ull * SEC, 12ull * SEC, PAIR_CLS_MGMT);
    CHECK(pair_permil(&a, 9, 0, 13ull * SEC) > 0u, "fresh history counts");
    CHECK_EQ(pair_permil(&a, 9, 0, 13ull * SEC + 40ull * SEC), 0);
    hop(&a, 60ull * SEC, 40000, 13, 200, PAIR_CLS_MGMT); /* wrap the ring */
    CHECK(pair_permil(&a, 9, 85ull * SEC, 100ull * SEC) < 100u, "an overwritten row is gone");

    /* NEVER FLATTERED: against an exact reckoning, for random windows. */
    pair_reset(&a);
    enum { N = 400 };
    static struct { uint8_t ch; uint64_t s, e; } vis[N];
    uint64_t tt = 1000ull * SEC;
    srand(7);
    for (int i = 0; i < N; i++) {
        const uint32_t d = 40u + (uint32_t)(rand() % 900);
        vis[i].ch = (uint8_t)(1 + rand() % 13);
        vis[i].s = tt;
        vis[i].e = tt + (uint64_t)d * MS;
        pair_visit(&a, vis[i].ch, vis[i].s, vis[i].e, PAIR_CLS_MGMT);
        tt = vis[i].e;
    }
    unsigned flattered = 0;
    for (int k = 0; k < 1000; k++) {
        const uint64_t span = (uint64_t)(2000 + rand() % 26000) * MS;
        const uint64_t now = tt;
        const uint64_t since = now - span;
        const uint8_t ch = (uint8_t)(1 + rand() % 13);
        uint64_t on = 0;
        for (int i = 0; i < N; i++) {
            if (vis[i].ch != ch || vis[i].e <= since) {
                continue;
            }
            on += vis[i].e - (vis[i].s > since ? vis[i].s : since);
        }
        const uint64_t exact = (on * 1000ull) / span;
        /* Two per mille of slack for the millisecond rounding of each visit. */
        if ((uint64_t)pair_permil(&a, ch, since, now) > exact + 2u) {
            flattered++;
        }
    }
    CHECK_EQ(flattered, 0);
}

static void test_air_yield_and_classes(void)
{
    banner("air: ring yield, and which frame classes were delivered");
    static pharos_air_t a;
    pair_reset(&a);
    const uint64_t t = 50ull * SEC;
    CHECK_EQ(pair_yield_permil(&a, t - 4ull * SEC, t), 1000);
    pair_ring(&a, t, 900, 100);
    CHECK_EQ(pair_yield_permil(&a, t - 4ull * SEC, t), 900);
    pair_ring(&a, t, 0, 0);
    CHECK_EQ(pair_yield_permil(&a, t - 4ull * SEC, t), 900);
    CHECK_EQ(pair_yield_permil(NULL, 0, t), 1000);

    pair_reset(&a);
    hop(&a, t, 6000, 13, 200, PAIR_CLS_MGMT);
    const uint64_t e = t + 6ull * SEC;
    CHECK(pair_heard_class(&a, PAIR_CLS_MGMT, t, e), "management was delivered throughout");
    CHECK(!pair_heard_class(&a, PAIR_CLS_DATA, t, e), "data never was");
    pair_visit(&a, 6, e, e + 1ull * SEC, PAIR_CLS_MGMT | PAIR_CLS_DATA);
    CHECK(!pair_heard_class(&a, PAIR_CLS_DATA, t, e + 1ull * SEC),
          "one visit with data does not make the whole span a data span");
    pair_reset(&a);
    pair_visit(&a, 6, e, e + 5ull * SEC, PAIR_CLS_MGMT | PAIR_CLS_DATA);
    CHECK(pair_heard_class(&a, PAIR_CLS_DATA, e, e + 5ull * SEC), "every visit had data");
    CHECK(!pair_heard_class(&a, PAIR_CLS_DATA, e + 20ull * SEC, e + 26ull * SEC),
          "no visits at all is not 'heard'");
}

static void test_air_span_and_hear(void)
{
    banner("air: the life of the evidence, and the beacon metronome");
    pair_span_t s;
    memset(&s, 0, sizeof s);
    const uint64_t gap = 15ull * SEC, t = 500ull * SEC;
    CHECK_EQ(pair_span_window_ms(&s, t, gap), 15000);
    pair_span_note(&s, t, gap);
    CHECK_EQ(pair_span_window_ms(&s, t, gap), 2000);
    pair_span_note(&s, t + 3ull * SEC, gap);
    CHECK_EQ(pair_span_window_ms(&s, t + 3ull * SEC, gap), 4000);
    CHECK_EQ(pair_span_window_ms(&s, t + 9ull * SEC, gap), 10000);
    pair_span_note(&s, t + 14ull * SEC, gap);
    pair_span_note(&s, t + 28ull * SEC, gap);
    CHECK_EQ(pair_span_window_ms(&s, t + 28ull * SEC, gap), 15000);
    CHECK_EQ((long)s.count, 4);
    /* Quiet for longer than the gap: the next frame is a new episode. */
    CHECK_EQ(pair_span_window_ms(&s, t + 50ull * SEC, gap), 15000);
    pair_span_note(&s, t + 50ull * SEC, gap);
    CHECK_EQ((long)s.count, 1);
    CHECK_EQ(pair_span_window_ms(&s, t + 50ull * SEC + 500ull * MS, gap), 2000);

    CHECK_EQ(pair_hear_permil(0, 0, 100), PAIR_UNKNOWN);
    CHECK_EQ(pair_hear_permil(5, 1900, 100), PAIR_UNKNOWN); /* 18 due */
    CHECK_EQ(pair_hear_permil(20, 2048, 100), 1000);
    CHECK_EQ(pair_hear_permil(10, 2048, 100), 500);
    CHECK_EQ(pair_hear_permil(40, 2048, 100), 1000);         /* clamps */
    CHECK_EQ(pair_hear_permil(20, 2048, 0), 1000);            /* 0 TU -> 100 */
    CHECK_EQ(pair_hear_permil(20, 2048, 5000), 1000);         /* absurd -> 100 */
    CHECK_EQ(pair_share_permil(0, 0), 0);
    CHECK_EQ(pair_share_permil(77, 1000), 77);
    CHECK_EQ(pair_share_permil(5, 3), 1000);
    CHECK_EQ(pair_share_permil(2000000u, 4000000u), 500);
}

/* The ceiling a real Watch verdict earns follows the ledger: a burst heard
 * in one hopping visit is capped low, and the cap rises only as the receiver
 * actually sits on the channel. */
static void test_air_earned_ceiling(void)
{
    banner("air: Watch's ceiling is earned by time on the channel");
    static pw_engine_t e;
    static pharos_air_t a;
    pw_reset(&e);
    pair_reset(&a);
    static const uint8_t AP[6] = { 0x50, 0xee, 0x32, 0xac, 0x01, 0x7f };
    static const uint8_t BC[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
    const uint64_t t0 = 300ull * SEC;

    /* Twenty seconds of hopping; the AP on channel 6 is learned from the
     * beacons heard during its visits. */
    uint64_t t = t0;
    uint16_t seq = 100;
    unsigned c = 0;
    while (t < t0 + 20ull * SEC) {
        const uint8_t ch = (uint8_t)(1u + c % 13u);
        pair_visit(&a, ch, t, t + 200ull * MS, PAIR_CLS_MGMT);
        if (ch == 6) {
            for (int i = 0; i < 2; i++) {
                pharos_ev_dot11_t b;
                memset(&b, 0, sizeof b);
                b.type = PHAROS_FT_MGMT;
                b.subtype = PHAROS_ST_BEACON;
                memcpy(b.a1, BC, 6); memcpy(b.a2, AP, 6); memcpy(b.a3, AP, 6);
                b.rssi = -50; b.channel = 6; b.ap_channel = 6;
                b.seq = (uint16_t)((seq += 3) & 0x0FFF);
                memcpy(b.ssid, "Home", 4); b.ssid_len = 4;
                pw_observe(&e, &b, t + (uint64_t)(20 + i * 100) * MS);
            }
        }
        t += 200ull * MS;
        c++;
    }
    /* A burst of eight disconnects inside one 200 ms visit to channel 6. */
    pair_span_t ep;
    memset(&ep, 0, sizeof ep);
    pair_visit(&a, 6, t, t + 200ull * MS, PAIR_CLS_MGMT);
    for (int i = 0; i < 8; i++) {
        pharos_ev_dot11_t d;
        memset(&d, 0, sizeof d);
        d.type = PHAROS_FT_MGMT;
        d.subtype = PHAROS_ST_DEAUTH;
        memcpy(d.a1, BC, 6); memcpy(d.a2, AP, 6); memcpy(d.a3, AP, 6);
        /* An attacker that rides the AP's own counter and level: no
         * forgery tell, so the ceiling is purely what the airtime earns. */
        d.rssi = -50; d.channel = 6; d.reason_or_status = 7;
        d.seq = (uint16_t)((seq += 1) & 0x0FFF);
        const uint64_t ft = t + (uint64_t)(10 + i * 20) * MS;
        pw_observe(&e, &d, ft);
        pair_span_note(&ep, ft, 15ull * SEC);
    }
    t += 200ull * MS;

    uint32_t win = pair_span_window_ms(&ep, t, 15ull * SEC);
    pw_context_t ctx = { .dwell_permil = pair_permil(&a, 6, t - (uint64_t)win * MS, t),
                         .bus_yield_permil = 1000, .window_ms = win };
    pw_verdict_t v;
    pw_evaluate(&e, t, &ctx, &v);
    CHECK(ctx.dwell_permil < 200u, "one hopping visit is %u per mille of the episode",
          ctx.dwell_permil);
    CHECK(v.ceiling <= 66u, "ceiling %u while only a hop's worth was heard", v.ceiling);
    CHECK(v.score <= v.ceiling, "score %u within ceiling %u", v.score, v.ceiling);
    CHECK(v.observed == 8u, "all eight frames are in the window (%u)", (unsigned)v.observed);
    CHECK(v.channel == 6u, "the network's own channel is named (%u)", v.channel);
    CHECK(strcmp(v.ssid, "Home") == 0, "and its name: %s", v.ssid);

    /* Camp on it while the frames keep coming: the ceiling climbs with the
     * share, monotonically, and passes the alarm line only once the share is
     * real. */
    uint8_t last_ceiling = v.ceiling;
    bool monotone = true, crossed_early = false;
    for (int step = 0; step < 16; step++) {
        pair_visit(&a, 6, t, t + 250ull * MS, PAIR_CLS_MGMT);
        for (int i = 0; i < 5; i++) {
            pharos_ev_dot11_t d;
            memset(&d, 0, sizeof d);
            d.type = PHAROS_FT_MGMT;
            d.subtype = PHAROS_ST_DEAUTH;
            memcpy(d.a1, BC, 6); memcpy(d.a2, AP, 6); memcpy(d.a3, AP, 6);
            d.rssi = -50; d.channel = 6; d.reason_or_status = 7;
            d.seq = (uint16_t)((seq += 1) & 0x0FFF);
            const uint64_t ft = t + (uint64_t)(20 + i * 45) * MS;
            pw_observe(&e, &d, ft);
            pair_span_note(&ep, ft, 15ull * SEC);
        }
        t += 250ull * MS;
        win = pair_span_window_ms(&ep, t, 15ull * SEC);
        ctx.dwell_permil = pair_permil(&a, 6, t - (uint64_t)win * MS, t);
        ctx.window_ms = win;
        pw_evaluate(&e, t, &ctx, &v);
        if (v.ceiling < last_ceiling) {
            monotone = false;
        }
        if (v.ceiling >= 70u && ctx.dwell_permil < 300u) {
            crossed_early = true;
        }
        last_ceiling = v.ceiling;
    }
    CHECK(monotone, "the ceiling never falls while the receiver stays");
    CHECK(!crossed_early, "the alarm line is not reachable on a thin share");
    CHECK(v.ceiling >= 70u, "four seconds camped earns a ceiling of %u", v.ceiling);
    CHECK(ctx.dwell_permil >= 600u, "by then the share is %u per mille", ctx.dwell_permil);
}

/* THINNING DATA FRAMES FOR THE LISTENERS. A listener needs to know that a
 * client is talking, not every frame it says. What must hold: the first
 * frame of a conversation always passes, a busy pair is cut to one frame
 * per PAIR_TALK_MS, and no pair - however crowded the table - is ever kept
 * waiting longer than that. Thinning may let too much through. It may never
 * make a talker look silent. */
static void test_air_pair_talk(void)
{
    banner("air: one data frame per pair per half second, and nobody starved");
    static const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x60 };
    static const uint8_t c1[6] = { 0x02, 0xaa, 0, 0, 0, 1 };
    static const uint8_t c2[6] = { 0x02, 0xaa, 0, 0, 0, 2 };
    pair_talk_t t;
    memset(&t, 0, sizeof(t));

    CHECK(pair_talk_due(&t, ap, c1, 0), "the first frame passes, at boot too");
    CHECK(!pair_talk_due(&t, ap, c1, 100), "the next one, a tenth of a second on, does not");
    CHECK(!pair_talk_due(&t, ap, c1, PAIR_TALK_MS - 1u), "nor does one just inside the window");
    CHECK(pair_talk_due(&t, ap, c1, PAIR_TALK_MS), "at the window's end it is due again");

    /* A different conversation is not this one: the other direction, another
     * client of the same access point, the same client on another network. */
    static const uint8_t ap2[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x61 };
    memset(&t, 0, sizeof(t));
    CHECK(pair_talk_due(&t, ap, c1, 1000), "client to access point");
    CHECK(pair_talk_due(&t, c1, ap, 1001), "access point to client is its own pair");
    CHECK(pair_talk_due(&t, ap, c2, 1002), "so is another client");
    CHECK(pair_talk_due(&t, ap2, c1, 1003), "and the same client on another network");
    CHECK(!pair_talk_due(&t, ap, c1, 1004), "none of which reopened the first");

    /* A download: a frame every ten milliseconds for ten seconds is twenty
     * frames, not a thousand - and not one, which is what refreshing the
     * clock on every dropped frame would make it. */
    memset(&t, 0, sizeof(t));
    unsigned passed = 0;
    for (uint32_t ms = 0; ms < 10000u; ms += 10u) {
        passed += pair_talk_due(&t, ap, c1, 5000u + ms) ? 1u : 0u;
    }
    CHECK(passed == 10000u / PAIR_TALK_MS, "a steady stream is cut to %u frames", passed);

    /* The millisecond clock wraps after seven weeks. */
    memset(&t, 0, sizeof(t));
    CHECK(pair_talk_due(&t, ap, c1, 0xffffff00u), "before the wrap");
    CHECK(!pair_talk_due(&t, ap, c1, 0xffffff00u + 300u), "300 ms later, across it: not due");
    CHECK(pair_talk_due(&t, ap, c1, 0xffffff00u + PAIR_TALK_MS), "500 ms later: due");

    /* A BUSY ROOM, which is where thinning has to work: a hundred
     * conversations at once, a frame every 20 ms each. A table where two of
     * them sharing a place evict each other on every frame passes a third of
     * this; one that throws out the conversation heard a moment ago instead
     * of the one heard longest ago passes half as much again as it should. */
    memset(&t, 0, sizeof(t));
    unsigned busy = 0, busy_frames = 0;
    for (uint32_t ms = 0; ms < 5000u; ms += 20u) {
        for (unsigned i = 0; i < 100u; i++) {
            const uint8_t cl[6] = { 0x02, 0xcc, (uint8_t)(i * 37u), 0, (uint8_t)i, 3 };
            busy_frames++;
            busy += pair_talk_due(&t, (i & 1u) ? ap : ap2, cl, 9000u + ms) ? 1u : 0u;
        }
    }
    CHECK(busy >= 100u * 10u, "every conversation passed in every window (%u)", busy);
    CHECK(busy <= 100u * 10u + 100u, "a hundred busy conversations cost %u of %u frames",
          busy, busy_frames);

    /* A ROOM TOO CROWDED FOR THE TABLE. Two thousand conversations cannot
     * all have a place, so they throw each other out. Each sends a frame
     * every 50 ms for five seconds; each must still be let through at least
     * once in every window. Too much may pass. Nobody may go unheard. */
    memset(&t, 0, sizeof(t));
    enum { PAIRS = 2000 };
    static uint32_t last_pass[PAIRS];
    static unsigned passes[PAIRS];
    memset(passes, 0, sizeof(passes));
    uint32_t worst_wait = 0;
    unsigned total = 0, frames = 0;
    for (uint32_t ms = 0; ms < 5000u; ms += 50u) {
        for (unsigned i = 0; i < PAIRS; i++) {
            const uint8_t cl[6] = { 0x02, 0xbb, 0, (uint8_t)(i >> 8), (uint8_t)i, 7 };
            const uint32_t now = 20000u + ms;
            frames++;
            if (pair_talk_due(&t, ap, cl, now)) {
                if (passes[i] && now - last_pass[i] > worst_wait) {
                    worst_wait = now - last_pass[i];
                }
                last_pass[i] = now;
                passes[i]++;
                total++;
            }
        }
    }
    unsigned fewest = passes[0];
    for (unsigned i = 1; i < PAIRS; i++) {
        fewest = passes[i] < fewest ? passes[i] : fewest;
    }
    CHECK(fewest >= 5000u / PAIR_TALK_MS, "the quietest pair still passed %u times", fewest);
    CHECK(worst_wait <= PAIR_TALK_MS, "nobody waited longer than the window (%u ms)",
          (unsigned)worst_wait);
    CHECK(total >= frames / 2u, "the table really was overrun (%u of %u passed)", total,
          frames);

    /* Without a table nothing is thinned: failing open, towards hearing. */
    CHECK(pair_talk_due(NULL, ap, c1, 1), "no table: every frame passes");
    CHECK(pair_talk_due(NULL, ap, c1, 2), "every one");
}

/* WHERE THE RECEIVER HAS BEEN. A detector that ages what it hears has to
 * know which channels it has been listening to, or it calls a channel it
 * never visited "silent". The answer may lag a channel that was just left,
 * by under four seconds; it may never go on naming one after that. */
static void test_air_visited(void)
{
    banner("air: which channels were listened to lately, and no others");
    static pharos_air_t a;
    pair_reset(&a);
    CHECK_EQ(pair_visited(&a, 0, 10ull * SEC), 0);
    CHECK_EQ(pair_visited(NULL, 0, 10ull * SEC), 0);

    /* An even hop over thirteen channels, 2.6 s a lap, asked about every
     * quarter second for half a minute. "Lately" is two to four seconds, so
     * one answer may miss a channel that is due in a moment - which only
     * makes a detector slower to call something gone. What it must not do
     * is leave a channel out most of the time, or name one never visited. */
    uint64_t t = 100ull * SEC;
    unsigned named[15] = { 0 };
    for (unsigned q = 0; q < 120u; q++) {
        /* 200 ms on each channel; the quarter second ends mid-dwell, as it
         * would on the device. */
        for (uint64_t u = t; u < t + 250ull * MS; u += 10ull * MS) {
            pair_visit(&a, (uint8_t)(1u + (u / (200ull * MS)) % 13u), u, u + 10ull * MS,
                       PAIR_CLS_MGMT);
        }
        t += 250ull * MS;
        const uint16_t m = pair_visited(&a, t - 2ull * SEC, t);
        for (unsigned ch = 0; ch < 15u; ch++) {
            named[ch] += (m >> ch) & 1u;
        }
    }
    unsigned least = 120;
    for (unsigned ch = 1; ch <= 13u; ch++) {
        least = named[ch] < least ? named[ch] : least;
    }
    CHECK(least >= 90u, "every channel on the hop is named three times in four (%u of 120)",
          least);
    CHECK(named[0] == 0 && named[14] == 0, "and none that is not on it");

    /* Then camped on channel 6. Sampled every quarter second, as a lens
     * would: the other twelve must be gone inside four seconds, and
     * channel 6 must never drop out. */
    const uint64_t camp0 = t;
    uint64_t others_until = 0;
    bool six_always = true, never_bit0 = true;
    for (unsigned q = 0; q < 240u; q++) {
        pair_visit(&a, 6, t, t + 250ull * MS, PAIR_CLS_MGMT);
        t += 250ull * MS;
        const uint16_t m = pair_visited(&a, t - 2ull * SEC, t);
        six_always = six_always && (m & (1u << 6));
        never_bit0 = never_bit0 && !(m & 1u);
        if (m & ~(1u << 6)) {
            others_until = t;
        }
    }
    CHECK(six_always, "the channel being camped on is always among them");
    CHECK(never_bit0, "and there is no channel 0");
    CHECK(others_until - camp0 < 4ull * SEC,
          "the channels left behind are gone inside four seconds (%u ms)",
          (unsigned)((others_until - camp0) / MS));
    CHECK_EQ(pair_visited(&a, t - 2ull * SEC, t), 1u << 6);

    /* Channel 14 is a channel; 15 is not, and is not recorded as one. */
    pair_visit(&a, 14, t, t + 200ull * MS, PAIR_CLS_MGMT);
    pair_visit(&a, 15, t + 200ull * MS, t + 400ull * MS, PAIR_CLS_MGMT);
    t += 400ull * MS;
    CHECK_EQ(pair_visited(&a, t - 2ull * SEC, t), (1u << 6) | (1u << 14));

    /* The receiver stops. A minute later the ledger's rows are from another
     * lap of its ring, and none of them is "lately". */
    CHECK_EQ(pair_visited(&a, t + 58ull * SEC, t + 60ull * SEC), 0);
    CHECK_EQ(pair_visited(&a, t + 30ull * SEC, t + 32ull * SEC), 0);
}

/* A RECEIVER THAT IS ON AND DELIVERING NOTHING IS NOT A QUIET ROOM.
 *
 * The radio's start is checked; what happened afterwards never was. With the
 * receiver stopped underneath it the hopper went on hopping, the ledger went
 * on crediting airtime and the front page said ALL QUIET. */
static void test_air_ears(void)
{
    banner("air: a receiver that hears nothing is not called quiet");
    /* The ordinary case, and its honest twins: a lens change, a quiet
     * half-minute, a few channels the driver refuses. */
    CHECK_EQ(pair_ears(true, 0, 0, 0), PAIR_EARS_HEARING);
    CHECK_EQ(pair_ears(true, 0, 30000, 0), PAIR_EARS_HEARING);
    CHECK_EQ(pair_ears(true, 0, PAIR_EARS_SILENT_MS - 1u, 0), PAIR_EARS_HEARING);
    CHECK_EQ(pair_ears(false, 60, 0, 0), PAIR_EARS_HEARING);
    CHECK_EQ(pair_ears(false, PAIR_EARS_OFF_MS - 1u, 0, 0), PAIR_EARS_HEARING);
    CHECK_EQ(pair_ears(true, 0, 0, 2), PAIR_EARS_HEARING);
    CHECK_EQ(pair_ears(true, 0, 0, PAIR_EARS_STUCK_HOPS - 1u), PAIR_EARS_HEARING);

    /* Off for longer than any change of lens takes. */
    CHECK_EQ(pair_ears(false, PAIR_EARS_OFF_MS, 0, 0), PAIR_EARS_OFF);
    CHECK_EQ(pair_ears(false, 600000, 0, 0), PAIR_EARS_OFF);
    /* Off is off, whatever was heard before it stopped. */
    CHECK_EQ(pair_ears(false, 5000, 0, 0), PAIR_EARS_OFF);
    /* On, and every retune refused for two sweeps: it is not sweeping. */
    CHECK_EQ(pair_ears(true, 0, 0, PAIR_EARS_STUCK_HOPS), PAIR_EARS_OFF);
    /* On, listening, and nothing at all. */
    CHECK_EQ(pair_ears(true, 0, PAIR_EARS_SILENT_MS, 0), PAIR_EARS_SILENT);
    CHECK_EQ(pair_ears(true, 0, 3600000, 0), PAIR_EARS_SILENT);
    /* The stale off time of a receiver that is on again means nothing. */
    CHECK_EQ(pair_ears(true, 999999, 0, 0), PAIR_EARS_HEARING);

    banner("air: a silent receiver is restarted before anybody is told");
    CHECK(PAIR_REVIVE_MS < PAIR_EARS_SILENT_MS, "the restart comes before the word");
    CHECK(!pair_revive_due(0, 0), "hearing: nothing to revive");
    CHECK(!pair_revive_due(PAIR_REVIVE_MS - 1u, 0), "not yet");
    CHECK(pair_revive_due(PAIR_REVIVE_MS, 0), "twenty seconds of nothing");
    /* Tried: not again at once, or the receiver would spend its time restarting. */
    CHECK(!pair_revive_due(PAIR_REVIVE_MS + 5000u, PAIR_REVIVE_MS), "once, then wait");
    CHECK(!pair_revive_due(PAIR_REVIVE_MS + PAIR_REVIVE_AGAIN_MS - 1u, PAIR_REVIVE_MS),
          "still waiting");
    CHECK(pair_revive_due(PAIR_REVIVE_MS + PAIR_REVIVE_AGAIN_MS, PAIR_REVIVE_MS),
          "a minute on, again");
    /* A frame came and the silence began again: the old try is no excuse. */
    CHECK(pair_revive_due(PAIR_REVIVE_MS, 90000), "a new silence is tried anew");
}

void test_air(void)
{
    test_air_ears();
    test_air_pair_talk();
    test_air_visited();
    test_air_share();
    test_air_yield_and_classes();
    test_air_span_and_hear();
    test_air_earned_ceiling();
}

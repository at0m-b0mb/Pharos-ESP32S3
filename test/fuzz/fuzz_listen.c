/* Pharos - fuzzing the detectors that listen.
 *
 * fuzz.c feeds hostile bytes to the parsers and fuzz_state.c drives six
 * scoring engines. That left every other engine that is handed what a
 * stranger chose to transmit - Watch, Rival, Karma, Ward's checks, Tamper,
 * Probe, Squall, Skew, Locate, the attribution - with no hostile input at
 * all, and with them the engines fed by the board's own sensors and by its
 * own flash (the microphone, the motion sensor, the saved ring).
 *
 * WHAT IS HOSTILE HERE. Not the event structure: the radio fills that, and
 * it keeps its promises (a name no longer than its field, and terminated).
 * Everything INSIDE it is the transmitter's: every address, every flag,
 * channel 0 and channel 255, a subtype that does not exist, a name with a
 * NUL in the middle, a sequence number that runs backwards, and time that
 * does the same. Addresses and names are drawn from a small pool so that
 * the tables actually fill, collide and evict - a stream of all-different
 * addresses exercises nothing but the first-seen path.
 *
 * WHAT IS CHECKED, beyond what the sanitizers catch:
 *   - no published score exceeds its ceiling, and none reaches 100;
 *   - a verdict is a pure reading: asked twice of the same engine at the
 *     same instant, it says the same thing, byte for byte;
 *   - every name the glass would show is a string, and fits its field;
 *   - a count never exceeds the table it counts;
 *   - text written into a caller's block stays inside it (each block is
 *     allocated at exactly its stated size, so one byte past is caught);
 *   - bytes that are not a saved ring change nothing, and no bytes at all
 *     can leave the ring watching nothing.
 *
 * Seeded like its siblings: `make replay-listen SEED=<n>` plays one stream.
 */
#include <stdbool.h>
#include <stdint.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pharos_acoustic.h"
#include "pharos_air.h"
#include "pharos_attrib.h"
#include "pharos_census.h"
#include "pharos_console.h"
#include "pharos_opsec.h"
#include "pharos_report.h"
#include "pharos_sentinel.h"
#include "pharos_event.h"
#include "pharos_karma.h"
#include "pharos_locate.h"
#include "pharos_motion.h"
#include "pharos_probe.h"
#include "pharos_pulse.h"
#include "pharos_rival.h"
#include "pharos_sight.h"
#include "pharos_skew.h"
#include "pharos_squall.h"
#include "pharos_survey.h"
#include "pharos_tamper.h"
#include "pharos_tower.h"
#include "pharos_ward11.h"
#include "pharos_watch.h"

static unsigned g_checks;
static unsigned g_fails;
static uint64_t g_seed;
static uint64_t g_state;

/* How often each engine was brought to say something. A harness whose
 * streams never raise a score proves only that silence is stable. */
static struct {
    unsigned watch, ward11, tamper, karma, probe, squall, skew, rival;
    unsigned locate, attrib, attrib_lead, acoustic, motion, survey, sight;
    unsigned ring_loaded, ring_refused, ring_emptying;
    unsigned report_whole, report_cut, sentinel, sentinel_full, console_ran, console_refused;
    unsigned console_full;
    unsigned mirror, mirror_gap, mirror_under;
    unsigned tamper_full;
} g_hit;

#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        g_checks++;                                                            \
        if (!(cond)) {                                                         \
            g_fails++;                                                         \
            printf("  FAIL seed=%llu: ", (unsigned long long)g_seed);          \
            printf(__VA_ARGS__);                                               \
            printf("\n");                                                      \
            if (g_fails > 40u) { printf("  (stopping)\n"); exit(1); }          \
        }                                                                      \
    } while (0)

static uint64_t rnd(void)
{
    g_state ^= g_state >> 12;
    g_state ^= g_state << 25;
    g_state ^= g_state >> 27;
    return g_state * 2685821657736338717ull;
}
static unsigned rnd_below(unsigned n) { return n ? (unsigned)(rnd() % n) : 0u; }

/* Half the streams keep honest time, and that is not a kindness: an engine
 * that needs ten seconds of one network's beacons, or a minute of somebody
 * walking, never gets them from a clock that jumps every few frames, and an
 * engine that never reaches a verdict has had nothing about its verdict
 * checked. The other half get the clock below. */
static bool g_polite;
static uint64_t g_now;

static uint64_t hostile_time(uint64_t prev)
{
    if (g_polite) {
        return prev + (uint64_t)rnd_below(250000) + 1ull;
    }
    switch (rnd_below(24)) {
    case 0: return prev;
    case 1: return prev > 5000000ull ? prev - (uint64_t)rnd_below(5000000) : 0ull;
    case 2: return prev + 3600000000ull;
    case 3: return 0ull;
    /* Ten years on. Not the last microseconds a 64-bit counter can hold:
     * that is 584,000 years of uptime, and the first run of this harness
     * spent five minutes proving that pair_visit's slot arithmetic wraps
     * there - true, and not a thing a device can be made to do. */
    case 4: return prev + 315360000000000ull;
    default: return prev + (uint64_t)rnd_below(400000) + 1ull;
    }
}

/* A block of exactly n bytes, so a read or write one past it is seen. */
static void *exact(size_t n)
{
    void *p = malloc(n ? n : 1u);
    if (!p) { printf("out of memory\n"); exit(2); }
    return p;
}

/* Is this a string inside its field? */
static bool is_str(const char *s, size_t cap)
{
    return s && memchr(s, '\0', cap) != NULL;
}

static void check_honest(unsigned score, unsigned ceiling, const char *who)
{
    CHECK(score <= ceiling, "%s published %u against a ceiling of %u", who, score, ceiling);
    CHECK(score < 100u, "%s reached certainty (%u)", who, score);
    CHECK(ceiling <= 100u, "%s ceiling out of range (%u)", who, ceiling);
}

/* ---- the pool a stream draws from -------------------------------------- */

#define POOL_MACS 10u
#define POOL_NAMES 8u
static uint8_t g_mac[POOL_MACS][6];
static char g_name[POOL_NAMES][PHAROS_EV_SSID_MAX + 1];
static uint8_t g_name_len[POOL_NAMES];

static void pool_fill(void)
{
    for (unsigned i = 0; i < POOL_MACS; i++) {
        for (unsigned k = 0; k < 6u; k++) {
            g_mac[i][k] = (uint8_t)rnd();
        }
    }
    memset(g_mac[0], 0xff, 6);            /* broadcast */
    memset(g_mac[1], 0x00, 6);            /* and nobody */
    for (unsigned i = 0; i < POOL_NAMES; i++) {
        const unsigned len = (i == 0) ? 0u
                           : (i == 1) ? PHAROS_EV_SSID_MAX
                           : rnd_below(PHAROS_EV_SSID_MAX + 1u);
        for (unsigned k = 0; k < len; k++) {
            /* Mostly printable; sometimes any byte at all, NUL included. */
            g_name[i][k] = rnd_below(8) ? (char)(0x20u + rnd_below(0x5fu)) : (char)rnd();
        }
        g_name[i][len] = '\0';
        g_name_len[i] = (uint8_t)len;
    }
}

static const uint8_t *pool_mac(void)
{
    static uint8_t fresh[6];
    if (rnd_below(6) == 0u) {
        for (unsigned k = 0; k < 6u; k++) { fresh[k] = (uint8_t)rnd(); }
        return fresh;
    }
    return g_mac[rnd_below(POOL_MACS)];
}

static const uint8_t k_subtypes[] = {
    PHAROS_ST_BEACON, PHAROS_ST_BEACON, PHAROS_ST_BEACON, PHAROS_ST_PROBE_RESP,
    PHAROS_ST_PROBE_REQ, PHAROS_ST_AUTH, PHAROS_ST_AUTH, PHAROS_ST_DEAUTH,
    PHAROS_ST_DEAUTH, PHAROS_ST_DISASSOC, PHAROS_ST_ACTION, PHAROS_ST_ASSOC_REQ,
    PHAROS_ST_ASSOC_RESP, PHAROS_ST_REASSOC_REQ,
};

static void gen_frame(pharos_ev_dot11_t *f)
{
    memset(f, 0, sizeof(*f));
    memcpy(f->a1, pool_mac(), 6);
    memcpy(f->a2, pool_mac(), 6);
    /* Usually a network's own frame, so that rows are earned. */
    memcpy(f->a3, rnd_below(4) ? f->a2 : pool_mac(), 6);
    f->seq = (uint16_t)rnd();
    f->reason_or_status = rnd_below(3) ? (uint16_t)rnd_below(70) : (uint16_t)rnd();
    f->duration = (uint16_t)rnd();
    /* A transmitter has a clock of its own and a place of its own: most
     * frames carry a counter that runs at its own rate beside ours, and
     * arrive about as loud as that address's last one. The rest lie. */
    if (rnd_below(4)) {
        const uint64_t ppm = (uint64_t)f->a2[4] % 60u;
        f->tsf = g_now + (g_now / 1000000ull) * ppm + ((uint64_t)f->a2[3] << 20);
        f->rssi = (int8_t)(-40 - (int)(f->a2[5] % 50u) + (int)rnd_below(5) - 2);
    } else {
        f->tsf = rnd_below(5) ? rnd() >> rnd_below(40) : rnd();
        f->rssi = (int8_t)rnd();
    }
    f->channel = rnd_below(6) ? (uint8_t)(1u + rnd_below(13)) : (uint8_t)rnd();
    f->ap_channel = rnd_below(6) ? f->channel : (uint8_t)rnd();
    f->type = rnd_below(10) ? PHAROS_FT_MGMT : (uint8_t)rnd_below(4);
    f->subtype = rnd_below(12) ? k_subtypes[rnd_below(sizeof(k_subtypes))]
                               : (uint8_t)rnd_below(16);
    f->flags = rnd_below(3) ? 0u : (uint8_t)rnd();
    if (memcmp(f->a1, g_mac[0], 6) == 0) {
        f->flags |= PHAROS_DOT11_F_BROADCAST;
    }
    f->rate_idx = (uint8_t)rnd();
    f->frame_len = (uint16_t)rnd();
    f->eapol = rnd_below(8) ? 0u : (uint8_t)rnd();
    f->rsn_flags = rnd_below(2) ? (uint8_t)rnd() : 0u;
    f->sec_flags = rnd_below(3) ? (uint8_t)(rnd() & rnd()) : (uint8_t)rnd();
    f->ie_count = (uint8_t)rnd();
    f->csa_channel = rnd_below(3) ? (uint8_t)rnd_below(15) : (uint8_t)rnd();
    const unsigned n = rnd_below(POOL_NAMES);
    f->ssid_len = g_name_len[n];
    memcpy(f->ssid, g_name[n], (size_t)g_name_len[n] + 1u);
}

/* ---- Wi-Fi: one stream, every engine that reads frames ----------------- */

static pw_engine_t s_watch;
static pw11_engine_t s_ward;
static ptm_engine_t s_tamper;
static pk_engine_t s_karma;
static pp_engine_t s_probe;
static psk_engine_t s_skew;
static pl_engine_t s_locate;
static pat_engine_t s_attrib;
/* How often each address has been handed to the attribution this stream,
 * counted here and not asked of the engine: "a radio heard once has no mean
 * worth comparing" can only be checked against a count the engine did not
 * make. Addresses beyond the table are simply not vouched for. */
#define HEARD_MAX 96
static struct { uint8_t mac[6]; unsigned n; } s_heard[HEARD_MAX];
static unsigned s_heard_n;

static void heard_note(const uint8_t *mac)
{
    for (unsigned i = 0; i < s_heard_n; i++) {
        if (memcmp(s_heard[i].mac, mac, 6) == 0) {
            s_heard[i].n++;
            return;
        }
    }
    if (s_heard_n < HEARD_MAX) {
        memcpy(s_heard[s_heard_n].mac, mac, 6);
        s_heard[s_heard_n++].n = 1;
    }
}

/* -1: not in the table (it filled), so nothing can be said. */
static int heard_count(const uint8_t *mac)
{
    for (unsigned i = 0; i < s_heard_n; i++) {
        if (memcmp(s_heard[i].mac, mac, 6) == 0) {
            return (int)s_heard[i].n;
        }
    }
    return s_heard_n < HEARD_MAX ? 0 : -1;
}
static prv_state_t s_rival;

static void drive_wifi(void)
{
    pw_reset(&s_watch);
    pw11_reset(&s_ward);
    ptm_reset(&s_tamper);
    pk_reset(&s_karma);
    pp_reset(&s_probe);
    psk_reset(&s_skew);
    pl_reset(&s_locate, g_mac[2]);
    pat_reset(&s_attrib);
    s_heard_n = 0;
    prv_reset(&s_rival);
    pk_window_t win;
    memset(&win, 0, sizeof(win));

    uint64_t t = (uint64_t)rnd_below(60000000);
    const unsigned steps = 1u + rnd_below(rnd_below(4) ? 160u : 1500u);
    pharos_ev_dot11_t f;
    for (unsigned i = 0; i < steps; i++) {
        t = hostile_time(t);
        g_now = t;
        gen_frame(&f);

        pw_observe(&s_watch, &f, t);
        pw11_observe(&s_ward, &f, t);
        ptm_observe(&s_tamper, &f, t);
        psk_observe_frame(&s_skew, &f, t);
        pl_observe(&s_locate, f.a2, f.rssi, t);

        if (f.type == PHAROS_FT_MGMT) {
            if (f.subtype == PHAROS_ST_PROBE_REQ) {
                pk_observe_probe(&s_karma, f.ssid, f.ssid_len, t);
                pp_probe_t p;
                memset(&p, 0, sizeof(p));
                memcpy(p.addr, f.a2, 6);
                memcpy(p.ssid, f.ssid, (size_t)f.ssid_len + 1u);
                p.ssid_len = f.ssid_len;
                p.seq = f.seq;
                p.fingerprint = (uint32_t)rnd();
                p.rssi = f.rssi;
                p.t_us = t;
                const int di = pp_observe(&s_probe, &p);
                CHECK(di < (int)PP_MAX_DEVICES, "probe: device index %d past the table", di);
                if (di >= 0) {
                    pp_verdict_t pv, pv2;
                    memset(&pv, 0, sizeof(pv));
                    memset(&pv2, 0, sizeof(pv2));
                    pp_grade_device(&s_probe.devices[di], &pv);
                    pp_grade_device(&s_probe.devices[di], &pv2);
                    CHECK(memcmp(&pv, &pv2, sizeof(pv)) == 0, "probe: two readings differ");
                    CHECK(pv.exposure <= 100u, "probe: exposure %u", pv.exposure);
                    CHECK(pv.networks <= PP_MAX_NETWORKS, "probe: %u networks", pv.networks);
                    CHECK(pp_grade_name(pv.grade) != NULL, "probe: a grade with no name");
                    CHECK(pp_place_name(pv.narrowest) != NULL, "probe: a place with no name");
                    CHECK(pp_grade_advice(&pv) != NULL, "probe: no advice");
                    g_hit.probe += pv.exposure ? 1u : 0u;
                }
                (void)pp_classify(f.ssid, f.ssid_len);
            } else if (f.subtype == PHAROS_ST_BEACON) {
                pk_observe_beacon(&s_karma, f.a3, f.ssid, f.ssid_len, f.rssi, f.channel, t);
                prv_observe_beacon_on(&s_rival, f.a3, f.ssid, f.ssid_len,
                                      (f.flags & PHAROS_DOT11_F_WHISPER) != 0u,
                                      (f.rsn_flags & 1u) == 0u, f.channel, f.rssi, t);
            } else if (f.subtype == PHAROS_ST_PROBE_RESP) {
                pk_observe_response(&s_karma, f.a3, f.ssid, f.ssid_len, f.rssi, f.channel, t);
                pk_window_answer(&win, f.channel, t);
            } else if (f.subtype == PHAROS_ST_DEAUTH || f.subtype == PHAROS_ST_DISASSOC) {
                pat_observe_forged(&s_attrib, f.rssi, f.seq, f.duration, f.reason_or_status);
            }
        }
        pat_observe(&s_attrib, f.a2, f.rssi);
        heard_note(f.a2);
        if (rnd_below(40) == 0u) {
            prv_listen_wifi(&s_rival, (uint16_t)rnd(), (uint64_t)rnd_below(6000000));
            (void)pk_window_live(&win, t);
            (void)pk_window_due(&win, t, rnd_below(2) != 0u);
            if (rnd_below(4) == 0u) { pk_window_roll(&win, t); }
        }
    }
    const uint64_t now = rnd_below(4) ? t + (uint64_t)rnd_below(3000000) : hostile_time(t);
    const uint16_t dwell = (uint16_t)rnd_below(1200);

    /* Watch. */
    {
        pw_context_t ctx = { .dwell_permil = dwell,
                             .bus_yield_permil = (uint16_t)rnd_below(1200),
                             .window_ms = (uint32_t)rnd_below(40000) };
        pw_verdict_t v, v2;
        memset(&v, 0, sizeof(v));
        memset(&v2, 0, sizeof(v2));
        pw_evaluate(&s_watch, now, &ctx, &v);
        pw_evaluate(&s_watch, now, &ctx, &v2);
        CHECK(memcmp(&v, &v2, sizeof(v)) == 0, "watch: two readings differ");
        check_honest(v.score, v.ceiling, "watch");
        /* The context's ceiling, or the one a contradiction that does not
         * depend on dwell is allowed to raise it to (PW_NOTE_HARD). */
        const unsigned most = pw_ceiling(&ctx) > PW_CEILING_HARD_EVIDENCE
                                  ? pw_ceiling(&ctx) : PW_CEILING_HARD_EVIDENCE;
        CHECK(v.ceiling <= most && v.ceiling <= PW_CEILING_MAX,
              "watch: verdict ceiling %u above the %u it could have", v.ceiling, most);
        CHECK(is_str(v.ssid, sizeof(v.ssid)), "watch: the name is not a string");
        CHECK(v.distinct_victims <= PW_MAX_VICTIMS, "watch: %u victims", v.distinct_victims);
        CHECK(v.distinct_sources <= PW_MAX_SOURCES, "watch: %u sources", v.distinct_sources);
        CHECK(v.broadcast_permil <= 1000u, "watch: broadcast %u permil", v.broadcast_permil);
        CHECK(v.dominant_reason_pct <= 100u, "watch: reason %u%%", v.dominant_reason_pct);
        CHECK(pw_band_name(v.band) && pw_band_advice(v.band) && pw_band_hint(v.band),
              "watch: a band with no words");
        /* No forgery test fired: no name for one, by contract. */
        (void)pw_forgery_name(v.forgery);
        CHECK(pw_reason_name(v.dominant_reason) != NULL, "watch: no word for reason %u",
              v.dominant_reason);
        /* The red team's mirror reads two of these verdicts and nothing
         * else, so it is checked where they are made. */
        {
            /* The same air as a second receiver would have scored it: a
             * different share of the time on the channel. Either may be the
             * louder of the two, and either may be missing. */
            pw_context_t other = ctx;
            other.dwell_permil = (uint16_t)rnd_below(1100);
            pw_verdict_t v3;
            memset(&v3, 0, sizeof(v3));
            pw_evaluate(&s_watch, now, &other, &v3);
            const bool swap = rnd_below(2) != 0u;
            po_report_t m, m2;
            const pw_verdict_t *camped = rnd_below(6) ? (swap ? &v3 : &v) : NULL;
            const pw_verdict_t *hopping = rnd_below(6) ? (swap ? &v : &v3) : NULL;
            memset(&m, 0, sizeof(m));
            memset(&m2, 0, sizeof(m2));
            po_assess(camped, hopping, &m);
            po_assess(camped, hopping, &m2);
            CHECK(memcmp(&m, &m2, sizeof(m)) == 0, "mirror: two readings differ");
            CHECK(m.headline && m.tell_name && m.guidance, "mirror: a report with no words");
            CHECK(po_grade_name(m.grade) && po_tell_name(m.dominant_tell),
                  "mirror: a grade or a tell with no name");
            CHECK(m.camped_score < 100u && m.hopping_score < 100u,
                  "mirror: a score of %u or %u", m.camped_score, m.hopping_score);
            CHECK(m.stealth_gap <= m.camped_score, "mirror: a gap of %u out of %u",
                  m.stealth_gap, m.camped_score);
            g_hit.mirror++;
            g_hit.mirror_gap += m.stealth_gap ? 1u : 0u;
            g_hit.mirror_under += (camped && hopping && hopping->score > camped->score) ? 1u : 0u;
        }
        uint16_t hist[PW_WINDOW_SLOTS];
        pw_history(&s_watch, now, hist);
        (void)pw_pressure_channel(&s_watch, now, ctx.window_ms);
        g_hit.watch += v.score ? 1u : 0u;
    }
    /* Ward's five checks. */
    {
        pw11_verdict_t v, v2;
        memset(&v, 0, sizeof(v));
        memset(&v2, 0, sizeof(v2));
        pw11_evaluate(&s_ward, now, dwell, &v);
        pw11_evaluate(&s_ward, now, dwell, &v2);
        CHECK(memcmp(&v, &v2, sizeof(v)) == 0, "ward11: two readings differ");
        check_honest(v.score, v.ceiling, "ward11");
        CHECK(v.ceiling == pw11_ceiling(dwell), "ward11: ceiling %u is not its dwell's %u",
              v.ceiling, pw11_ceiling(dwell));
        CHECK(pw11_band_name(v.band) && pw11_band_hint(v.band), "ward11: a band with no words");
        g_hit.ward11 += v.score ? 1u : 0u;
    }
    /* Tamper. */
    {
        ptm_verdict_t v, v2;
        memset(&v, 0, sizeof(v));
        memset(&v2, 0, sizeof(v2));
        ptm_evaluate(&s_tamper, now, dwell, &v);
        ptm_evaluate(&s_tamper, now, dwell, &v2);
        CHECK(memcmp(&v, &v2, sizeof(v)) == 0, "tamper: two readings differ");
        check_honest(v.score, v.ceiling, "tamper");
        CHECK(v.ceiling == ptm_ceiling(dwell), "tamper: ceiling %u is not its dwell's %u",
              v.ceiling, ptm_ceiling(dwell));
        CHECK(v.networks <= PTM_MAX_NETS, "tamper: %u networks in %u rows", v.networks,
              PTM_MAX_NETS);
        CHECK(v.known <= v.networks && v.accused <= v.networks,
              "tamper: %u known, %u accused of %u", v.known, v.accused, v.networks);
        CHECK(is_str(v.ssid, sizeof(v.ssid)), "tamper: the name is not a string");
        CHECK(ptm_band_name(v.band) && ptm_band_hint(v.band) && ptm_what(&v) && ptm_advice(&v),
              "tamper: a verdict with no words");
        CHECK(v.score == 0u || v.has_subject, "tamper: a score of %u about nobody", v.score);
        (void)ptm_subject_channel(&s_tamper, now);
        g_hit.tamper += v.score ? 1u : 0u;
        g_hit.tamper_full += (v.networks == PTM_MAX_NETS) ? 1u : 0u;
    }
    /* Karma. */
    {
        pk_context_t ctx = { .dwell_permil = dwell,
                             .bus_yield_permil = (uint16_t)rnd_below(1200) };
        pk_verdict_t v, v2;
        memset(&v, 0, sizeof(v));
        memset(&v2, 0, sizeof(v2));
        pk_evaluate(&s_karma, &ctx, &v);
        pk_evaluate(&s_karma, &ctx, &v2);
        CHECK(memcmp(&v, &v2, sizeof(v)) == 0, "karma: two readings differ");
        check_honest(v.score, v.ceiling, "karma");
        CHECK(is_str(v.impostor_name, sizeof(v.impostor_name)), "karma: the name is not a string");
        CHECK(v.answered_ssids <= PK_MAX_SSIDS, "karma: %u names answered", v.answered_ssids);
        CHECK(v.headline && pk_band_name(v.band) && pk_band_advice(v.band) && pk_advice(&v),
              "karma: a verdict with no words");
        g_hit.karma += v.score ? 1u : 0u;
    }
    /* Skew: asked about every address in the pool. */
    for (unsigned i = 0; i < POOL_MACS; i++) {
        psk_verdict_t v, v2;
        memset(&v, 0, sizeof(v));
        memset(&v2, 0, sizeof(v2));
        psk_evaluate(&s_skew, g_mac[i], &v);
        psk_evaluate(&s_skew, g_mac[i], &v2);
        CHECK(memcmp(&v, &v2, sizeof(v)) == 0, "skew: two readings differ");
        CHECK(!(v.changed && !v.have_skew), "skew: a change of a rate it never measured");
        g_hit.skew += v.have_skew ? 1u : 0u;
    }
    {
        psk_verdict_t v;
        uint8_t who[6];
        memset(&v, 0, sizeof(v));
        const bool any = psk_any_changed(&s_skew);
        CHECK(psk_first_changed(&s_skew, &v, who) == any,
              "skew: 'any changed' and 'the first changed' disagree");
        unsigned ready = 0, measuring = 0;
        psk_progress(&s_skew, &ready, &measuring);
    }
    /* Locate. */
    {
        pl_verdict_t v, v2;
        memset(&v, 0, sizeof(v));
        memset(&v2, 0, sizeof(v2));
        pl_evaluate_at(&s_locate, now, &v);
        pl_evaluate_at(&s_locate, now, &v2);
        CHECK(memcmp(&v, &v2, sizeof(v)) == 0, "locate: two readings differ");
        CHECK(v.closeness <= 100u && v.confidence <= 100u, "locate: closeness %u, confidence %u",
              v.closeness, v.confidence);
        CHECK(v.headline != NULL, "locate: no headline");
        pl_evaluate(&s_locate, &v);
        g_hit.locate += v.samples ? 1u : 0u;
    }
    /* The attribution. */
    {
        pat_verdict_t v, v2;
        memset(&v, 0, sizeof(v));
        memset(&v2, 0, sizeof(v2));
        pat_evaluate(&s_attrib, g_mac[3], &v);
        pat_evaluate(&s_attrib, g_mac[3], &v2);
        CHECK(memcmp(&v, &v2, sizeof(v)) == 0, "attrib: two readings differ");
        CHECK(v.confidence <= PAT_MAX_CONFIDENCE, "attrib: confidence %u past its cap of %u",
              v.confidence, PAT_MAX_CONFIDENCE);
        CHECK(v.candidates <= PAT_MAX_RADIOS, "attrib: %u candidates", v.candidates);
        CHECK(v.have_lead || v.confidence == 0u, "attrib: confidence %u in nobody", v.confidence);
        /* Uniqueness or nothing: a name only when exactly one radio fits,
         * and it is never the address the frames claimed to be. */
        CHECK(!v.have_lead || v.candidates == 1u, "attrib: a lead out of %u candidates",
              v.candidates);
        CHECK(!(v.have_lead && v.ambiguous), "attrib: a lead in a crowded room");
        CHECK(v.ambiguous == (v.candidates > 1u), "attrib: %u candidates, crowded says %d",
              v.candidates, (int)v.ambiguous);
        CHECK(!v.have_lead || memcmp(v.lead_mac, g_mac[3], 6) != 0,
              "attrib: the lead is the address that was forged");
        CHECK(!v.have_lead || v.confidence >= 25u, "attrib: a lead at %u", v.confidence);
        if (v.have_lead) {
            const int n = heard_count(v.lead_mac);
            CHECK(n < 0 || n >= 3, "attrib: named a radio heard %d times", n);
        }
        g_hit.attrib += v.candidates ? 1u : 0u;
        g_hit.attrib_lead += v.have_lead ? 1u : 0u;
    }
}

/* ---- Bluetooth and Wi-Fi tools: Rival ---------------------------------- */

static void check_rival(uint64_t now)
{
    prv_verdict_t v, v2;
    memset(&v, 0, sizeof(v));
    memset(&v2, 0, sizeof(v2));
    prv_evaluate(&s_rival, now, &v);
    prv_evaluate(&s_rival, now, &v2);
    CHECK(memcmp(&v, &v2, sizeof(v)) == 0, "rival: two readings differ");
    CHECK(v.score < 100u, "rival reached certainty (%u)", v.score);
    CHECK(v.score <= v.raw_score || v.raw_score == 0u, "rival published %u above its raw %u",
          v.score, v.raw_score);
    CHECK(is_str(v.worst_name, sizeof(v.worst_name)), "rival: the name is not a string");
    CHECK(v.n_devices <= PR_MAX_SIGHTINGS, "rival: %u devices in %u rows", v.n_devices,
          PR_MAX_SIGHTINGS);
    CHECK(v.hear_permil <= 1000u, "rival: hearing %u permil", v.hear_permil);
    (void)prv_kind_note(v.worst_kind);
    for (unsigned i = 0; i < PR_MAX_SIGHTINGS + 2u; i++) {
        prv_device_t d;
        memset(&d, 0, sizeof(d));
        if (prv_device_at_now(&s_rival, i, now, &d)) {
            CHECK(i < PR_MAX_SIGHTINGS, "rival: a device at index %u", i);
            CHECK(is_str(d.name, sizeof(d.name)), "rival: a device name is not a string");
            CHECK(d.recent_n <= PRV_RECENT, "rival: %u recent addresses", d.recent_n);
            (void)prv_expiry_us(&d);
        }
    }
    prv_verdict_t settled;
    memset(&settled, 0, sizeof(settled));
    prv_settle(&s_rival, &v, now, &settled);
    CHECK(settled.score < 100u, "rival settled on certainty (%u)", settled.score);
    g_hit.rival += v.score ? 1u : 0u;
}

/* The advertisements of the tools Rival names, so that a stream reaches
 * them: a random payload almost never spells a company id. */
static unsigned gen_adv(uint8_t *b)
{
    static const uint16_t k_company[] = { 0x004c, 0x0006, 0x0075, 0x00e0, 0x0499, 0x0e29 };
    unsigned n = 0;
    switch (rnd_below(5)) {
    case 0: /* anything at all */
        n = rnd_below(PHAROS_BLE_ADV_MAX + 1u);
        for (unsigned i = 0; i < n; i++) { b[i] = (uint8_t)rnd(); }
        return n;
    case 1: { /* a manufacturer record, of a length that may lie */
        const uint16_t c = k_company[rnd_below(6)];
        const unsigned body = rnd_below(26);
        b[n++] = rnd_below(6) ? (uint8_t)(3u + body) : (uint8_t)rnd();
        b[n++] = 0xff;
        b[n++] = (uint8_t)(c & 0xffu);
        b[n++] = (uint8_t)(c >> 8);
        for (unsigned i = 0; i < body && n < PHAROS_BLE_ADV_MAX; i++) {
            b[n++] = rnd_below(3) ? (uint8_t)rnd_below(0x20) : (uint8_t)rnd();
        }
        return n;
    }
    case 2: { /* a list of 16-bit services */
        const unsigned k = 1u + rnd_below(6);
        b[n++] = (uint8_t)(1u + 2u * k);
        b[n++] = rnd_below(2) ? 0x03 : 0x16;
        for (unsigned i = 0; i < 2u * k && n < PHAROS_BLE_ADV_MAX; i++) {
            b[n++] = (uint8_t)rnd();
        }
        return n;
    }
    case 3: { /* a name record */
        const unsigned k = rnd_below(28);
        b[n++] = (uint8_t)(1u + k);
        b[n++] = rnd_below(2) ? 0x09 : 0x08;
        for (unsigned i = 0; i < k && n < PHAROS_BLE_ADV_MAX; i++) {
            b[n++] = (uint8_t)(0x20u + rnd_below(0x5fu));
        }
        return n;
    }
    default: /* records whose lengths run off the end */
        while (n < PHAROS_BLE_ADV_MAX) {
            b[n++] = (uint8_t)rnd_below(40);
            if (n < PHAROS_BLE_ADV_MAX) { b[n++] = (uint8_t)rnd(); }
            const unsigned k = rnd_below(8);
            for (unsigned i = 0; i < k && n < PHAROS_BLE_ADV_MAX; i++) { b[n++] = (uint8_t)rnd(); }
        }
        return n;
    }
}

static void drive_rival(void)
{
    static const char *const k_names[] = {
        "Flipper Abc", "Flipper", "pwnagotchi", "O.MG", "ESP32", "Marauder", "",
        "a name that is much longer than the field it will be copied into, on purpose",
    };
    prv_reset(&s_rival);
    uint64_t t = (uint64_t)rnd_below(60000000);
    const unsigned steps = 1u + rnd_below(rnd_below(4) ? 200u : 2500u);
    /* A flood, sometimes: one payload from an endless supply of addresses. */
    const bool flood = rnd_below(3) == 0u;
    uint8_t flood_adv[PHAROS_BLE_ADV_MAX];
    const unsigned flood_len = gen_adv(flood_adv);
    for (unsigned i = 0; i < steps; i++) {
        t = hostile_time(t);
        uint8_t scratch[PHAROS_BLE_ADV_MAX];
        unsigned len = gen_adv(scratch);
        if (flood && rnd_below(4)) {
            len = flood_len;
            memcpy(scratch, flood_adv, len);
        }
        uint8_t *adv = exact(len);
        memcpy(adv, scratch, len);
        const uint8_t *who = flood ? pool_mac() : g_mac[rnd_below(POOL_MACS)];
        uint8_t addr[6];
        memcpy(addr, who, 6);
        if (flood) { addr[rnd_below(6)] = (uint8_t)rnd(); }
        const char *name = rnd_below(3) ? NULL : k_names[rnd_below(8)];
        switch (rnd_below(8)) {
        case 0:
            prv_observe_ble(&s_rival, addr, name, (int8_t)rnd(), t);
            break;
        case 1:
            prv_observe_ble_adv(&s_rival, addr, name, adv, (uint8_t)len, (int8_t)rnd(), t);
            break;
        case 2:
        {
            const unsigned k = rnd_below(POOL_NAMES);
            prv_observe_beacon_ex(&s_rival, addr, g_name[k], g_name_len[k], rnd_below(8) == 0u,
                                  rnd_below(2) != 0u, (int8_t)rnd(), t);
            break;
        }
        default:
            prv_observe_ble_adv_from(&s_rival, addr, rnd_below(2) != 0u, name, adv,
                                     (uint8_t)len, (int8_t)rnd(), t);
            break;
        }
        {
            const char *colour = NULL;
            (void)prv_classify_adv(adv, (uint8_t)len, &colour);
            if (name) { (void)prv_classify_name(name, (uint8_t)strlen(name), rnd_below(2) != 0u); }
        }
        free(adv);
        switch (rnd_below(60)) {
        case 0: prv_listen(&s_rival, (uint64_t)rnd_below(8000000)); break;
        case 1: prv_hearing(&s_rival, (uint16_t)rnd_below(1200), t); break;
        case 2: prv_turn_begin(&s_rival, t); break;
        case 3: prv_turn_end(&s_rival, t, (uint16_t)rnd_below(1200)); break;
        case 4: prv_new_room(&s_rival, t); break;
        case 5: check_rival(t); break;
        default: break;
        }
        (void)prv_heard_at(&s_rival, t);
    }
    check_rival(rnd_below(4) ? t + (uint64_t)rnd_below(5000000) : hostile_time(t));
    (void)prv_is_pwnagotchi_addr(g_mac[2]);
    (void)prv_is_hak5_oui(g_mac[3]);
    (void)prv_is_devboard_oui(g_mac[4]);
    (void)prv_is_devboard_softap(g_mac[5]);
    (void)prv_is_omg_ssid(g_name[2], g_name_len[2]);
}

/* ---- the air itself: Squall, the airtime ledger, the pulse ------------- */

static void drive_air(void)
{
    static pq_state_table_t tab;
    pq_reset(&tab);
    const unsigned steps = 1u + rnd_below(300);
    for (unsigned i = 0; i < steps; i++) {
        pq_dwell_t d;
        d.channel = rnd_below(5) ? (uint8_t)(1u + rnd_below(14)) : (uint8_t)rnd();
        d.dwell_ms = rnd_below(5) ? (uint16_t)(100u + rnd_below(400)) : (uint16_t)rnd();
        d.frames = rnd_below(4) ? (uint16_t)rnd_below(600) : (uint16_t)rnd();
        /* "Of those, how many were retransmits": the radio counts a retry
         * only on a frame it has just counted, so never more than frames. */
        d.retries = (uint16_t)rnd_below((unsigned)d.frames + 1u);
        d.noise_floor = (int8_t)rnd();
        d.peak_rssi = (int8_t)rnd();
        d.busy_permil = rnd_below(4) ? (uint16_t)rnd_below(1001) : (uint16_t)rnd();
        d.fcs_fail = rnd_below(4) ? (uint16_t)rnd_below(200) : (uint16_t)rnd();
        pq_observe(&tab, &d);
    }
    pq_context_t ctx = { .dwell_permil = (uint16_t)rnd_below(1200), .camped = rnd_below(2) != 0u };
    pq_verdict_t v, v2;
    memset(&v, 0, sizeof(v));
    memset(&v2, 0, sizeof(v2));
    pq_evaluate(&tab, &ctx, &v);
    pq_evaluate(&tab, &ctx, &v2);
    CHECK(memcmp(&v, &v2, sizeof(v)) == 0, "squall: two readings differ");
    check_honest(v.score, v.ceiling, "squall");
    CHECK(v.ceiling <= pq_ceiling(&ctx), "squall: ceiling %u above the context's %u", v.ceiling,
          pq_ceiling(&ctx));
    CHECK(v.n_graded <= PQ_MAX_CHANNELS && v.n_denial <= v.n_graded && v.n_congested <= v.n_graded,
          "squall: %u graded, %u denied, %u congested", v.n_graded, v.n_denial, v.n_congested);
    CHECK(v.retry_permil <= 1000u && v.broken_permil <= 1000u, "squall: %u retry, %u broken permil",
          v.retry_permil, v.broken_permil);
    CHECK(v.headline && pq_state_name(v.worst) && pq_state_advice(v.worst),
          "squall: a verdict with no words");
    g_hit.squall += v.score ? 1u : 0u;

    static pharos_air_t air;
    pair_reset(&air);
    uint64_t t = (uint64_t)rnd_below(60000000);
    const unsigned count1 = 1u + rnd_below(120);
    for (unsigned i = 0; i < count1; i++) {
        const uint64_t a = hostile_time(t);
        const uint64_t b = hostile_time(a);
        t = b;
        pair_visit(&air, rnd_below(5) ? (uint8_t)rnd_below(16) : (uint8_t)rnd(), a, b, (uint8_t)rnd());
        if (rnd_below(4) == 0u) {
            pair_ring(&air, t, (uint32_t)rnd(), (uint32_t)rnd());
        }
    }
    const uint64_t since = hostile_time(t);
    const uint64_t now = hostile_time(t);
    for (unsigned ch = 0; ch < 17u; ch++) {
        const uint16_t p = pair_permil(&air, (uint8_t)(ch == 16u ? 255u : ch), since, now);
        CHECK(p <= 1000u, "air: channel %u heard %u permil of the time", ch, p);
    }
    CHECK(pair_yield_permil(&air, since, now) <= 1000u, "air: yield past 1000 permil");
    (void)pair_visited(&air, since, now);
    (void)pair_heard_class(&air, (uint8_t)rnd(), since, now);
    CHECK(pair_hear_permil((uint32_t)rnd(), (uint32_t)rnd(), (uint16_t)rnd()) <= 1000u,
          "air: beacons heard past 1000 permil");
    CHECK(pair_share_permil((uint32_t)rnd(), (uint32_t)rnd()) <= 1000u, "air: a share past 1000");
    (void)pair_ears(rnd_below(2) != 0u, (uint32_t)rnd(), (uint32_t)rnd(), (uint32_t)rnd());
    (void)pair_revive_due((uint32_t)rnd(), (uint32_t)rnd());
    static pair_talk_t talk;
    memset(&talk, 0, sizeof(talk));
    static pair_span_t span;
    memset(&span, 0, sizeof(span));
    uint32_t ms = (uint32_t)rnd();
    for (unsigned i = 0; i < 400u; i++) {
        ms += rnd_below(3) ? (uint32_t)rnd_below(700) : (uint32_t)rnd();
        (void)pair_talk_due(&talk, pool_mac(), pool_mac(), ms);
        t = hostile_time(t);
        pair_span_note(&span, t, (uint64_t)rnd_below(4000000));
        (void)pair_span_window_ms(&span, hostile_time(t), (uint64_t)rnd_below(4000000));
    }

    static pharos_pulse_t pulse;
    pharos_pulse_reset(&pulse);
    const unsigned count2 = 1u + rnd_below(400);
    for (unsigned i = 0; i < count2; i++) {
        t = hostile_time(t);
        if (rnd_below(2)) { pharos_pulse_note(&pulse, t); }
        else { pharos_pulse_add(&pulse, t, (uint16_t)rnd()); }
    }
    uint8_t *bars = exact(PHAROS_PULSE_SLOTS);
    (void)pharos_pulse_fill(&pulse, hostile_time(t), bars);
    (void)pharos_pulse_peak(&pulse, hostile_time(t));
    free(bars);
}

/* ---- the board's own senses: microphone, motion ------------------------ */

static void drive_senses(void)
{
    static pac_engine_t mic;
    pac_reset(&mic);
    pac_hold_t hold;
    pac_hold_reset(&hold);
    static const uint32_t k_rates[] = { 48000u, 44100u, 16000u, 8000u, 96000u, 1u, 0u };
    const uint32_t rate = k_rates[rnd_below(rnd_below(6) ? 2u : 7u)];
    /* A tone, sometimes: noise alone never looks like a beacon. */
    const bool tone = rnd_below(2) != 0u;
    const unsigned period = 2u + rnd_below(4);
    const unsigned count3 = 1u + rnd_below(70);
    for (unsigned w = 0; w < count3; w++) {
        const unsigned n = rnd_below(8) ? 256u + rnd_below(1024) : rnd_below(4);
        int16_t *pcm = exact((size_t)n * sizeof(int16_t));
        for (unsigned i = 0; i < n; i++) {
            int32_t s = (int16_t)rnd() >> (int)(4u + rnd_below(8));
            if (tone) { s += ((i % period) < period / 2u) ? 9000 : -9000; }
            if (rnd_below(200) == 0u) { s = rnd_below(2) ? 32767 : -32768; }
            pcm[i] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
        }
        pac_observe(&mic, pcm, n, rate);
        free(pcm);
        pac_verdict_t v, v2;
        memset(&v, 0, sizeof(v));
        memset(&v2, 0, sizeof(v2));
        pac_evaluate(&mic, &v);
        pac_evaluate(&mic, &v2);
        CHECK(memcmp(&v, &v2, sizeof(v)) == 0, "acoustic: two readings differ");
        check_honest(v.score, v.ceiling, "acoustic");
        CHECK((unsigned)v.strongest < PAC_BAND_COUNT, "acoustic: band %u does not exist",
              (unsigned)v.strongest);
        CHECK(v.windows <= PAC_SLOTS && v.hits <= v.windows, "acoustic: %u hits in %u windows",
              v.hits, v.windows);
        CHECK(v.duty_pct <= 100u, "acoustic: duty %u%%", v.duty_pct);
        (void)pac_hold_apply(&hold, &v);
        check_honest(v.score, v.ceiling, "acoustic, held");
        g_hit.acoustic += v.score ? 1u : 0u;
    }

    static pm_engine_t mot;
    pm_reset(&mot);
    pm_set_present(&mot, rnd_below(8) != 0u);
    uint64_t t = (uint64_t)rnd_below(60000000);
    const bool walking = rnd_below(2) != 0u;
    const unsigned count4 = 1u + rnd_below(1200);
    for (unsigned i = 0; i < count4; i++) {
        t = rnd_below(60) ? t + 20000ull : hostile_time(t);
        /* A pocket is quiet between steps; a table is not always. */
        const int32_t fuzz_mg = walking ? 12 : 100;
        int32_t x = (int32_t)rnd_below((unsigned)fuzz_mg * 2u) - fuzz_mg;
        int32_t y = (int32_t)rnd_below((unsigned)fuzz_mg * 2u) - fuzz_mg;
        int32_t z = 1000 + (int32_t)rnd_below((unsigned)fuzz_mg) - fuzz_mg / 2;
        if (walking) {
            /* A step every half second: a rise and a fall, not a square. */
            const int ph = (int)(i % 25u);
            z += (ph < 13 ? ph : 25 - ph) * 60 - 360;
        }
        if (rnd_below(walking ? 400u : 50u) == 0u) {
            /* The sensor's whole range and a little past it. */
            x = (int32_t)rnd_below(80000) - 40000;
            y = (int32_t)rnd_below(80000) - 40000;
            z = (int32_t)rnd_below(80000) - 40000;
        }
        pm_observe(&mot, x, y, z, t);
    }
    pm_verdict_t v, v2;
    memset(&v, 0, sizeof(v));
    memset(&v2, 0, sizeof(v2));
    const uint64_t now = hostile_time(t);
    pm_evaluate(&mot, now, &v);
    pm_evaluate(&mot, now, &v2);
    CHECK(memcmp(&v, &v2, sizeof(v)) == 0, "motion: two readings differ");
    CHECK(v.headline != NULL, "motion: no headline");
    static pm_trace_t tr;
    pm_trace(&mot, &tr);
    (void)pm_has_travelled(&mot, (uint32_t)rnd());
    g_hit.motion += v.steps ? 1u : 0u;
}

/* ---- what is kept: the survey, the book of findings, the saved ring ---- */

static void drive_kept(void)
{
    static psv_t sv;
    uint64_t t = (uint64_t)rnd_below(60000000);
    psv_reset(&sv, t);
    const unsigned count5 = 1u + rnd_below(400);
    for (unsigned i = 0; i < count5; i++) {
        t = hostile_time(t);
        switch (rnd_below(3)) {
        case 0: psv_note_network(&sv, pool_mac(), (uint8_t)rnd(), (uint32_t)rnd(), t); break;
        case 1: psv_note_device(&sv, pool_mac(), (uint8_t)rnd(), rnd_below(2) != 0u, t); break;
        default: psv_note_tool(&sv, (uint8_t)rnd(), rnd_below(2) != 0u, t); break;
        }
    }
    psv_report_t r;
    memset(&r, 0, sizeof(r));
    psv_summarise(&sv, hostile_time(t), &r);
    CHECK(r.networks <= PSV_MAX_NETWORKS && r.devices <= PSV_MAX_DEVICES && r.tools <= PSV_MAX_TOOLS,
          "survey: %u networks, %u devices, %u tools", r.networks, r.devices, r.tools);
    CHECK(r.open <= r.networks && r.wps <= r.networks && r.hidden <= r.networks &&
          r.weak <= r.networks && r.modern <= r.networks && r.no_mfp <= r.networks,
          "survey: a part larger than the whole");
    CHECK(r.tools_present <= r.tools && r.trackable <= r.devices,
          "survey: %u of %u tools here, %u of %u devices trackable", r.tools_present, r.tools,
          r.trackable, r.devices);
    CHECK(r.headline != NULL, "survey: no headline");
    for (unsigned i = 0; i < 14u; i++) {
        const unsigned cap = rnd_below(3) ? 1u + rnd_below(64) : rnd_below(2);
        char *line = exact(cap);
        memset(line, 'x', cap ? cap : 1u);
        const bool got = psv_line(&r, i, line, cap);
        CHECK(!got || is_str(line, cap), "survey: line %u is not a string in %u bytes", i, cap);
        free(line);
    }
    g_hit.survey += r.networks ? 1u : 0u;

    static psg_t book;
    psg_reset(&book, t);
    const unsigned count6 = 1u + rnd_below(300);
    for (unsigned i = 0; i < count6; i++) {
        t = hostile_time(t);
        char name[64];
        const unsigned len = rnd_below(4) ? rnd_below(20) : rnd_below(sizeof(name));
        for (unsigned k = 0; k < len; k++) {
            name[k] = rnd_below(10) ? (char)(0x20u + rnd_below(0x5fu)) : (char)(1u + rnd_below(255));
        }
        name[len] = '\0';
        const char *nm = rnd_below(3) ? name : g_name[rnd_below(POOL_NAMES)];
        const uint8_t *addr = rnd_below(3) ? pool_mac() : NULL;
        const pcat_cat_t cat = (pcat_cat_t)rnd_below(PCAT_N);
        const ph_conf_t conf = (ph_conf_t)rnd_below(PH_CONF_N);
        switch (rnd_below(12)) {
        case 0: psg_acknowledge(&book); break;
        case 1: psg_dismiss(&book, (int)rnd_below(PSG_MAX + 4u) - 2); break;
        case 2: psg_age(&book, t, hostile_time(t)); break;
        case 3: psg_reopen(&book, (int)rnd_below(PSG_MAX + 4u) - 2, t); break;
        case 4: psg_retire(&book, (int)rnd_below(PSG_MAX + 4u) - 2); break;
        default: (void)psg_note(&book, cat, conf, nm, addr, t); break;
        }
        CHECK(book.n <= PSG_MAX, "sight: %u findings in a book of %u", book.n, PSG_MAX);
        const int at = psg_find(&book, cat, nm, addr);
        CHECK(at < (int)PSG_MAX, "sight: found at %d", at);
    }
    for (unsigned i = 0; i < book.n && i < PSG_MAX; i++) {
        CHECK(is_str(book.it[i].name, sizeof(book.it[i].name)), "sight: entry %u is not a string", i);
        CHECK(book.it[i].cat < PCAT_N && book.it[i].conf < PH_CONF_N,
              "sight: entry %u is of no kind", i);
    }
    for (unsigned c = 0; c < PCAT_N; c++) {
        for (unsigned f = 0; f < PH_CONF_N; f++) {
            CHECK(psg_count(&book, (pcat_cat_t)c, (ph_conf_t)f) <= PSG_MAX, "sight: a count past the book");
            (void)psg_unacked(&book, (pcat_cat_t)c, (ph_conf_t)f);
        }
    }
    for (unsigned f = 0; f < PH_CONF_N; f++) {
        (void)psg_worst(&book, (ph_conf_t)f);
        const unsigned cap = rnd_below(3) ? 1u + rnd_below(80) : rnd_below(2);
        char *line = exact(cap);
        memset(line, 'x', cap ? cap : 1u);
        const bool got = psg_headline(&book, (ph_conf_t)f, t, line, cap);
        CHECK(!got || is_str(line, cap), "sight: the headline is not a string in %u bytes", cap);
        free(line);
    }
    g_hit.sight += book.n ? 1u : 0u;
}

/* ---- words: the report, the console, what changed ---------------------- */

/* A reader for exactly the JSON the report writer may emit: no spaces, and
 * strings with every byte below 0x20, every quote and every backslash
 * escaped. Written here and not borrowed from the writer, because a check
 * that shares the writer's escaping table shares its mistakes. Returns the
 * position after one value, or NULL; counts every value it passes. */
static const char *json_value(const char *p, unsigned depth, unsigned *values);

static const char *json_string(const char *p)
{
    if (*p != '"') { return NULL; }
    for (p++; *p != '"'; p++) {
        const unsigned char c = (unsigned char)*p;
        if (c < 0x20u) { return NULL; } /* a raw control byte, or the end */
        if (c == '\\') {
            p++;
            if (*p == 'u') {
                for (unsigned k = 0; k < 4u; k++) {
                    p++;
                    if (!isxdigit((unsigned char)*p)) { return NULL; }
                }
            } else if (!*p || !strchr("\"\\/bfnrt", *p)) {
                return NULL;
            }
        }
    }
    return p + 1;
}

static const char *json_value(const char *p, unsigned depth, unsigned *values)
{
    if (!p || depth > 40u) { return NULL; }
    (*values)++;
    if (*p == '"') { return json_string(p); }
    if (*p == '{' || *p == '[') {
        const bool obj = (*p == '{');
        const char close = obj ? '}' : ']';
        p++;
        if (*p == close) { return p + 1; }
        for (;;) {
            if (obj) {
                p = json_string(p);
                if (!p || *p != ':') { return NULL; }
                p++;
            }
            p = json_value(p, depth + 1u, values);
            if (!p) { return NULL; }
            if (*p == close) { return p + 1; }
            if (*p != ',') { return NULL; }
            p++;
        }
    }
    if (!strncmp(p, "true", 4)) { return p + 4; }
    if (!strncmp(p, "false", 5)) { return p + 5; }
    if (!strncmp(p, "null", 4)) { return p + 4; }
    if (*p == '-') { p++; }
    if (!isdigit((unsigned char)*p)) { return NULL; }
    if (*p == '0' && isdigit((unsigned char)p[1])) { return NULL; }
    while (isdigit((unsigned char)*p)) { p++; }
    return p;
}

/* Bytes somebody else chose, in a block of exactly their length: every
 * value a byte can have, and the ones JSON minds more often than chance. */
static char *hostile_bytes(size_t *len_out, bool terminated)
{
    static const char k_mean[] = "\"\\\n\r\t\b\f/{}[],:";
    const size_t n = rnd_below(5) ? rnd_below(34) : rnd_below(200);
    char *b = exact(n + (terminated ? 1u : 0u));
    for (size_t i = 0; i < n; i++) {
        unsigned char c = rnd_below(3) ? (unsigned char)k_mean[rnd_below(sizeof(k_mean) - 1u)]
                                       : (unsigned char)rnd();
        if (terminated && c == 0u) { c = 1u; }
        b[i] = (char)c;
    }
    if (terminated) { b[n] = '\0'; }
    *len_out = n;
    return b;
}

/* One value into the writer, and into the count of what was asked for.
 *
 * This caller keeps the grammar: a key for every member of an object, none
 * in an array, one value at the top. The writer does not check those three
 * (it checks closes and depth), and a caller that broke them would get text
 * that is not JSON and is called whole - noted, and not what this harness is
 * for: the bytes here are the stranger's, the calls are ours. */
static bool s_report_left_open;

static void report_value(prt_t *w, bool in_object, unsigned depth, unsigned *asked,
                         bool *lawful)
{
    if (s_report_left_open) {
        return; /* a caller that returned early writes nothing more */
    }
    size_t klen = 0;
    char *key = in_object ? hostile_bytes(&klen, true) : NULL;
    (*asked)++;
    switch (rnd_below(depth < 10u ? 9u : 7u)) {
    case 0: {
        size_t n;
        char *v = hostile_bytes(&n, true);
        prt_str(w, key, v);
        free(v);
        break;
    }
    case 1: {
        /* Not terminated, and may hold a zero byte of its own. */
        size_t n;
        char *v = hostile_bytes(&n, false);
        prt_strn(w, key, v, n);
        free(v);
        break;
    }
    case 2: prt_u32(w, key, (uint32_t)rnd()); break;
    case 3: prt_i32(w, key, rnd_below(8) ? (int32_t)rnd() : INT32_MIN); break;
    case 4: prt_bool(w, key, rnd_below(2) != 0u); break;
    case 5: prt_null(w, key); break;
    case 6: prt_mac(w, key, rnd_below(9) ? pool_mac() : NULL); break;
    default: {
        const bool obj = rnd_below(2) != 0u;
        if (obj) { prt_obj_begin(w, key); } else { prt_arr_begin(w, key); }
        if (depth + 1u > PRT_MAX_DEPTH) { *lawful = false; }
        const unsigned kids = rnd_below(5);
        for (unsigned i = 0; i < kids; i++) {
            report_value(w, obj, depth + 1u, asked, lawful);
        }
        /* Now and then the caller returns early with this and everything
         * round it still open, or closes the wrong kind: the first the
         * writer mends at the end, the second it must refuse to call a
         * report. */
        const unsigned how = s_report_left_open ? 0u : rnd_below(24);
        if (how == 0u) {
            s_report_left_open = true;
        } else if (how == 1u) {
            if (obj) { prt_arr_end(w); } else { prt_obj_end(w); }
            *lawful = false;
        } else if (obj) {
            prt_obj_end(w);
        } else {
            prt_arr_end(w);
        }
        break;
    }
    }
    free(key);
}

static void drive_report(void)
{
    /* Mostly room to spare, so that what must succeed is seen to; sometimes
     * a block too small, down to none at all. */
    const bool roomy = rnd_below(3) != 0u;
    const size_t cap = roomy ? 65536u : rnd_below(rnd_below(2) ? 40u : 700u);
    char *buf = exact(cap);
    memset(buf, 0x7f, cap ? cap : 1u);
    const prt_redact_t redact = (prt_redact_t)rnd_below(3);
    prt_t w;
    prt_init(&w, cap ? buf : (rnd_below(2) ? buf : NULL), cap, redact, (uint32_t)rnd());

    unsigned asked = 0;
    bool lawful = true;
    s_report_left_open = false;
    report_value(&w, false, 0, &asked, &lawful);
    if (!s_report_left_open && rnd_below(30) == 0u) {
        prt_obj_end(&w); /* one close too many */
        lawful = false;
    }
    const bool ok = prt_finish(&w);

    CHECK(prt_len(&w) < cap || cap == 0u, "report: %zu bytes in a block of %zu", prt_len(&w), cap);
    if (cap > 0u && w.buf) {
        CHECK(memchr(buf, '\0', cap) != NULL, "report: no end to the text");
    }
    if (ok) {
        unsigned values = 0;
        const char *end = json_value(buf, 0, &values);
        CHECK(strlen(buf) == prt_len(&w), "report: says %zu bytes, holds %zu", prt_len(&w),
              strlen(buf));
        CHECK(end != NULL && *end == '\0', "report: called whole, and is not JSON");
        /* A name cannot make a field: as many values as were asked for. */
        CHECK(end == NULL || values == asked, "report: asked for %u values, wrote %u", asked,
              values);
        CHECK(lawful, "report: a wrong close or nine levels deep was called whole");
        if (redact != PRT_REDACT_NONE) {
            for (unsigned i = 2; i < POOL_MACS; i++) {
                char full[18];
                snprintf(full, sizeof(full), "%02x:%02x:%02x:%02x:%02x:%02x", g_mac[i][0],
                         g_mac[i][1], g_mac[i][2], g_mac[i][3], g_mac[i][4], g_mac[i][5]);
                CHECK(strstr(buf, full) == NULL, "report: a whole address in a redacted report");
            }
        }
        g_hit.report_whole++;
    } else {
        CHECK(!(roomy && lawful), "report: refused with room to spare and nothing wrong");
        g_hit.report_cut++;
    }
    free(buf);
}

/* Sentinel: the networks in range now, against the ones adopted earlier.
 * The table is built the way the lens builds it - through the census's own
 * admit and observe - so the records it is handed are ones it could meet. */
#define WORDS_APS 96u
static pc_ap_t s_aps[WORDS_APS];
static uint64_t s_aps_last[WORDS_APS];
static ps_baseline_t s_base;
static ps_verdict_t s_sv, s_sv2;

static void drive_sentinel(void)
{
    unsigned n = 0;
    const unsigned cap = 1u + rnd_below(WORDS_APS);
    uint64_t t = 1000000ull + rnd_below(1000000);
    memset(s_aps, 0, sizeof(s_aps));
    memset(s_aps_last, 0, sizeof(s_aps_last));
    ps_reset(&s_base);

    const unsigned steps = 40u + rnd_below(400);
    for (unsigned i = 0; i < steps; i++) {
        pharos_ev_dot11_t f;
        t = hostile_time(t);
        g_now = t;
        gen_frame(&f);
        f.type = 0;
        f.subtype = rnd_below(6) ? PHAROS_ST_BEACON : PHAROS_ST_PROBE_RESP;
        /* More radios than any table here holds, now and then. */
        if (rnd_below(3) == 0u) {
            f.a3[4] = (uint8_t)rnd();
            f.a3[5] = (uint8_t)rnd();
        }
        const unsigned at = pc_table_admit(s_aps, s_aps_last, &n, cap, f.a3, t);
        CHECK(n <= cap, "census: %u rows in a table of %u", n, cap);
        if (at < n) {
            pc_ap_observe(&s_aps[at], &f);
        }
        if (rnd_below(60) == 0u) {
            n = pc_table_age(s_aps, s_aps_last, n, t, PC_TABLE_AGE_US);
            CHECK(n <= cap, "census: %u rows after ageing a table of %u", n, cap);
        }

        const unsigned act = rnd_below(40);
        if (act == 0u) {
            const unsigned took = ps_adopt(&s_base, s_aps, n, t);
            CHECK(took <= PS_MAX_BASELINE && s_base.n <= PS_MAX_BASELINE,
                  "sentinel: adopted %u into a baseline of %u", took, PS_MAX_BASELINE);
        } else if (act == 1u) {
            (void)ps_learn(&s_base, s_aps, n);
            CHECK(s_base.n <= PS_MAX_BASELINE, "sentinel: learned up to %u", s_base.n);
        } else if (act < 8u) {
            ps_context_t ctx = { .dwell_permil = (uint16_t)rnd_below(1300),
                                 .sweep_ms = (uint32_t)rnd_below(200000) };
            memset(&s_sv, 0, sizeof(s_sv));
            memset(&s_sv2, 0, sizeof(s_sv2));
            ps_compare(&s_base, s_aps, n, &ctx, &s_sv);
            ps_compare(&s_base, s_aps, n, &ctx, &s_sv2);
            CHECK(memcmp(&s_sv, &s_sv2, sizeof(s_sv)) == 0, "sentinel: two readings differ");
            check_honest(s_sv.score, s_sv.ceiling, "sentinel");
            CHECK(s_sv.ceiling <= ps_ceiling(&ctx), "sentinel: ceiling %u above the sweep's %u",
                  s_sv.ceiling, ps_ceiling(&ctx));
            CHECK(s_sv.n_findings <= PS_MAX_FINDINGS, "sentinel: %u findings", s_sv.n_findings);
            CHECK(s_sv.headline && ps_band_name(s_sv.band) && ps_band_advice(s_sv.band),
                  "sentinel: a verdict with no words");
            for (unsigned k = 0; k < s_sv.n_findings && k < PS_MAX_FINDINGS; k++) {
                const ps_finding_t *fd = &s_sv.findings[k];
                CHECK(is_str(fd->ssid, sizeof(fd->ssid)), "sentinel: a name that is not a string");
                CHECK(fd->change > PS_CHANGE_NONE && fd->change < PS_CHANGE_COUNT &&
                          ps_change_name(fd->change) != NULL,
                      "sentinel: change %d has no name", (int)fd->change);
                CHECK(fd->severity <= 100u, "sentinel: severity %u", fd->severity);
            }
            /* Nothing adopted: nothing can have changed. */
            CHECK(s_base.adopted || (s_sv.n_findings == 0u && s_sv.score == 0u),
                  "sentinel: %u findings against no baseline", s_sv.n_findings);
            g_hit.sentinel += s_sv.n_findings ? 1u : 0u;
            g_hit.sentinel_full += (s_sv.notes & PS_NOTE_FULL) ? 1u : 0u;
        }
    }
}

/* The console: lines typed at the port. Not a stranger on the air - somebody
 * holding the cable - and still bytes this code did not choose. */
static unsigned s_ops_calls;
static bool op_lens(const char *id) { s_ops_calls++; return id && rnd_below(2); }
static void op_void(void) { s_ops_calls++; }
static void op_int(int v) { (void)v; s_ops_calls++; }
static void op_target(const uint8_t b[6]) { volatile uint8_t x = b[0] ^ b[5]; (void)x; s_ops_calls++; }
static void op_text(pc_out_t *o)
{
    /* A lens with a great deal to say: more than one command's output. */
    s_ops_calls++;
    const unsigned lines = rnd_below(4) ? rnd_below(6) : 40u;
    for (unsigned i = 0; i < lines; i++) {
        pc_printf(o, "line %u of what a lens reports, long enough to fill it\n", i);
    }
    /* And then a byte at a time, so that the block is filled to its last
     * place exactly - the only fill that tells "one short" from "full". */
    if (lines == 40u) {
        for (unsigned i = 0; i < 80u; i++) {
            pc_print(o, "x");
        }
    }
}
static bool op_name(const char *nm) { s_ops_calls++; return nm && rnd_below(2); }
static unsigned op_count(void) { s_ops_calls++; return rnd_below(70); }
static bool op_bool(void) { s_ops_calls++; return rnd_below(2) != 0u; }

static void drive_console(void)
{
    static const char *const k_args[] = {
        "camp", "survey", "6", "0", "14", "-1", "99999999999999999999", "165", "deauth",
        "02:66:6e:00:00:02", "02-66-6E-00-00-02", "02:66:6e:00:00", "02:66:6e:00:00:0g",
        "02:66:6e:00:00:02:", "all", "on", "off", "jp", "us", "eu", "%s%n%x", "#", "help",
    };
    pc_ops_t ops = { .activate_lens = op_lens, .deactivate = op_void, .set_channel = op_int,
                     .set_target = op_target, .set_region = op_int, .status_line = op_text,
                     .fence_status = op_text, .report = op_text, .select_scenario = op_name,
                     .adopt_baseline = op_count, .acknowledge = op_void, .mark_known = op_bool };
    /* A build with some of it not wired. */
    if (rnd_below(4) == 0u) {
        if (rnd_below(2)) { ops.activate_lens = NULL; }
        if (rnd_below(2)) { ops.set_channel = NULL; }
        if (rnd_below(2)) { ops.set_target = NULL; }
        if (rnd_below(2)) { ops.report = NULL; }
        if (rnd_below(2)) { ops.status_line = NULL; }
        if (rnd_below(2)) { ops.select_scenario = NULL; }
        if (rnd_below(2)) { ops.adopt_baseline = NULL; }
        if (rnd_below(2)) { ops.mark_known = NULL; }
    }
    unsigned n_cmds = 0;
    const pc_cmd_t *table = pc_table(&n_cmds);
    CHECK(table && n_cmds > 0u, "console: no commands");

    static pc_out_t out;
    for (unsigned round = 0; round < 12u; round++) {
        char line[420];
        size_t len = 0;
        const unsigned words = rnd_below(12);
        for (unsigned wd = 0; wd < words && len < sizeof(line) - 40u; wd++) {
            const unsigned kind = rnd_below(10);
            if (wd == 0u && kind < 8u && table) {
                len += (size_t)snprintf(line + len, sizeof(line) - len, "%s",
                                        table[rnd_below(n_cmds)].name);
            } else if (kind < 7u) {
                len += (size_t)snprintf(line + len, sizeof(line) - len, "%s",
                                        k_args[rnd_below(sizeof(k_args) / sizeof(k_args[0]))]);
            } else {
                const unsigned run = rnd_below(kind == 9u ? 200u : 12u);
                for (unsigned k = 0; k < run && len < sizeof(line) - 2u; k++) {
                    unsigned char c = (unsigned char)rnd();
                    line[len++] = (char)(c ? c : 0x7fu);
                }
            }
            if (len < sizeof(line) - 2u) {
                line[len++] = rnd_below(8) ? ' ' : '\t';
            }
        }
        if (len >= sizeof(line)) { len = sizeof(line) - 1u; }
        /* In a block of exactly its own length, end included. */
        char *exact_line = exact(len + 1u);
        memcpy(exact_line, line, len);
        exact_line[len] = '\0';

        memset(&out, 0x55, sizeof(out));
        const bool ran = pc_exec(rnd_below(12) ? &ops : NULL, exact_line, &out);
        CHECK(out.len < PC_OUT_CAP, "console: %zu bytes of output in %u", out.len,
              (unsigned)PC_OUT_CAP);
        CHECK(out.len < PC_OUT_CAP && out.buf[out.len] == '\0' && strlen(out.buf) == out.len,
              "console: the output is not a string of the length it says");
        /* Filled to the brim: the last byte is the end of the text, and the
         * count stops one short of the block. */
        CHECK(!out.overflow || out.len <= PC_OUT_CAP - 1u, "console: overflowed at %zu", out.len);
        g_hit.console_full += (out.len == PC_OUT_CAP - 1u) ? 1u : 0u;
        g_hit.console_ran += ran ? 1u : 0u;
        g_hit.console_refused += ran ? 0u : 1u;

        /* The tokeniser alone, into fewer places than there are words. */
        char *argv[PC_MAX_ARGS + 1];
        const int max = (int)rnd_below(PC_MAX_ARGS + 1u);
        memcpy(exact_line, line, len);
        exact_line[len] = '\0';
        argv[max] = (char *)(uintptr_t)0x5a5a;
        const int argc = pc_tokenise(exact_line, argv, max);
        CHECK(argc >= 0 && argc <= max, "console: %d words into %d places", argc, max);
        CHECK(argv[max] == (char *)(uintptr_t)0x5a5a, "console: wrote past the places it had");
        for (int a = 0; a < argc; a++) {
            CHECK(argv[a] >= exact_line && argv[a] < exact_line + len && argv[a][0] != '\0',
                  "console: word %d is not in the line", a);
        }
        free(exact_line);

        /* An address is six pairs and nothing after them. */
        const char *cand = k_args[rnd_below(sizeof(k_args) / sizeof(k_args[0]))];
        const size_t cl = rnd_below(3) ? strlen(cand) : rnd_below((unsigned)strlen(cand) + 1u);
        char *m = exact(cl + 1u);
        memcpy(m, cand, cl);
        m[cl] = '\0';
        uint8_t mac[6];
        const bool took = pc_parse_mac(m, mac);
        CHECK(!took || cl == 17u, "console: an address of %zu characters was taken", cl);
        free(m);
    }
    (void)pc_exec(&ops, NULL, &out);
    (void)pc_exec(&ops, "help", NULL);
    (void)pc_find(NULL);
}

static void drive_words(void)
{
    const unsigned reports = 1u + rnd_below(4);
    for (unsigned i = 0; i < reports; i++) {
        drive_report();
    }
    drive_sentinel();
    drive_console();
}

static unsigned ring_armed(const ptw_state_st *s)
{
    unsigned on = 0;
    for (unsigned i = 0; i < s->n; i++) { on += s->w[i].armed ? 1u : 0u; }
    return on;
}

/* The shape a save must have, worked out a second way: the version, then
 * exactly as many length-prefixed records as the count says, ending on the
 * last byte. Not the whole rule (names are not judged here) - enough that a
 * loader which stopped checking would be caught accepting something. */
static bool ring_shape_ok(const uint8_t *b, size_t len)
{
    if (!b || len < 2u || b[0] != PTW_SAVE_VERSION || b[1] < 1u || b[1] > PTW_SAVE_RECORDS) {
        return false;
    }
    size_t o = 2;
    for (unsigned i = 0; i < b[1]; i++) {
        if (o >= len || b[o] < 1u || b[o] > PTW_ID_MAX || len - o < (size_t)b[o] + 3u) {
            return false;
        }
        o += (size_t)b[o] + 3u;
    }
    return o == len;
}

static void drive_ring(void)
{
    static const char *const k_ids[] = {
        "wifi.watch", "wifi.twin", "wifi.mirage", "rf.rival", "net.roster", "wifi.karma",
        "wifi.harvest", "wifi.tamper", "wifi.ward", "wifi.census", "ble.vigil", "wifi.probe",
        "wifi.squall", "mic.whisper", "wifi.sentinel", "wifi.spectrum", "train.footprint",
        "a.b", "x", "a.lens.id.of.23.letters",
    };
    static ptw_state_st ring, before;
    ptw_reset(&ring, 5000);
    const unsigned n = 1u + rnd_below(PTW_MAX_WATCHES);
    for (unsigned i = 0; i < n; i++) {
        const int slot = ptw_arm_every(&ring, k_ids[(i + rnd_below(3)) % 20u], "X",
                                       (uint8_t)(1u + rnd_below(PTW_MAX_PERIOD)));
        if (slot > 0 && rnd_below(3) == 0u) { (void)ptw_set_armed(&ring, (unsigned)slot, false); }
    }
    /* A real save of this ring, then damage of every kind done to it. */
    uint8_t good[PTW_SAVE_MAX];
    const size_t good_len = ptw_save(&ring, NULL, 0, good, sizeof(good));
    CHECK(good_len >= 2u && good_len <= PTW_SAVE_MAX, "ring: a ring would not save (%u)",
          (unsigned)good_len);

    for (unsigned round = 0; round < 6u; round++) {
        size_t len = good_len;
        uint8_t scratch[PTW_SAVE_MAX + 16];
        memcpy(scratch, good, good_len);
        switch (rnd_below(6)) {
        case 0: /* untouched */ break;
        case 1: /* cut short or run long */
            len = rnd_below((unsigned)good_len + 12u);
            for (size_t i = good_len; i < len; i++) { scratch[i] = (uint8_t)rnd(); }
            break;
        case 2: { /* a few bytes changed */
            const unsigned count7 = 1u + rnd_below(4);
            for (unsigned k = 0; k < count7; k++) {
                scratch[rnd_below((unsigned)good_len)] = (uint8_t)rnd();
            }
            break;
        }
        case 3: { /* a few bits changed */
            const unsigned count8 = 1u + rnd_below(3);
            for (unsigned k = 0; k < count8; k++) {
                scratch[rnd_below((unsigned)good_len)] ^= (uint8_t)(1u << rnd_below(8));
            }
            break;
        }
        case 4: /* nothing but noise behind a good header */
            len = rnd_below(sizeof(scratch));
            for (size_t i = 0; i < len; i++) { scratch[i] = (uint8_t)rnd(); }
            if (len >= 2u && rnd_below(2)) { scratch[0] = (uint8_t)PTW_SAVE_VERSION; }
            break;
        default: /* every watch switched off */
            for (size_t i = 2; i + 2u < good_len;) {
                const size_t idl = scratch[i];
                scratch[i + 1u + idl] = 0;
                i += idl + 3u;
            }
            break;
        }
        uint8_t *blob = exact(len);
        memcpy(blob, scratch, len);
        memcpy(&before, &ring, sizeof(ring));
        const int took = ptw_load(&ring, len ? blob : NULL, len);
        CHECK(took >= -1 && took <= (int)ring.n, "ring: %d watches took a choice of %u", took, ring.n);
        if (took < 0) {
            CHECK(memcmp(&before, &ring, sizeof(ring)) == 0,
                  "ring: bytes that were refused changed the ring");
            g_hit.ring_refused++;
        } else {
            CHECK(ring_shape_ok(blob, len), "ring: bytes that are not a save were taken as one");
            g_hit.ring_loaded++;
        }
        CHECK(ring_armed(&ring) >= 1u, "ring: nothing is armed");
        CHECK(ring.n == before.n, "ring: a load changed how many watches there are");
        for (unsigned i = 0; i < ring.n; i++) {
            CHECK(ring.w[i].period >= 1u && ring.w[i].period <= PTW_MAX_PERIOD,
                  "ring: watch %u takes a turn every %u laps", i, ring.w[i].period);
        }
        /* Whatever it is now, it saves into a block of any size without
         * writing past it, carries what it can from the damaged bytes, and
         * what it wrote loads again. */
        const size_t cap = rnd_below(3) ? PTW_SAVE_MAX : rnd_below(PTW_SAVE_MAX + 1u);
        uint8_t *out = exact(cap);
        const size_t wrote = ptw_save(&ring, len ? blob : NULL, len, out, cap);
        CHECK(wrote <= cap, "ring: wrote %u bytes into %u", (unsigned)wrote, (unsigned)cap);
        if (wrote) {
            memcpy(&before, &ring, sizeof(ring));
            CHECK(ptw_load(&ring, out, wrote) == (int)ring.n,
                  "ring: its own save did not load back for every watch");
            CHECK(memcmp(&before, &ring, sizeof(ring)) == 0, "ring: its own save changed it");
        }
        free(out);
        free(blob);
    }
    /* A ring made only of the watches that save switched OFF, every one of
     * them shipped on. Taking the saved arming would leave it watching
     * nothing, so the arming must stand exactly as shipped - not "all but
     * whichever came last". */
    {
        static ptw_state_st ring0, part;
        ptw_reset(&ring0, 5000);
        (void)ptw_load(&ring0, good, good_len); /* no watches: nothing to take */
        ptw_reset(&ring0, 5000);
        ptw_reset(&part, 5000);
        size_t o = 2;
        for (unsigned i = 0; i < good[1]; i++) {
            char id[PTW_ID_MAX + 1];
            const size_t idl = good[o];
            memcpy(id, good + o + 1u, idl);
            id[idl] = '\0';
            if ((good[o + 1u + idl] & 1u) == 0u) {
                (void)ptw_arm(&part, id, "X");
            }
            o += idl + 3u;
        }
        if (part.n) {
            const int took_part = ptw_load(&part, good, good_len);
            CHECK(took_part == (int)part.n, "ring: %d of %u took a choice", took_part, part.n);
            CHECK(ring_armed(&part) == part.n,
                  "ring: a save that would switch everything off switched %u of %u off",
                  part.n - ring_armed(&part), part.n);
            g_hit.ring_emptying++;
        }
    }

    /* The older save, with every bitmap and any length of ring. */
    uint8_t per[PTW_MAX_WATCHES];
    for (unsigned i = 0; i < PTW_MAX_WATCHES; i++) { per[i] = (uint8_t)rnd(); }
    memcpy(&before, &ring, sizeof(ring));
    const unsigned claimed = rnd_below(4) ? 16u : rnd_below(40);
    const int took = ptw_load_v2(&ring, claimed, (uint16_t)rnd(), rnd_below(4) ? per : NULL,
                                 rnd_below(PTW_MAX_WATCHES + 1u));
    if (took < 0) {
        CHECK(memcmp(&before, &ring, sizeof(ring)) == 0, "ring: a refused older save changed it");
    }
    CHECK(ring_armed(&ring) >= 1u, "ring: the older save left nothing armed");
    for (unsigned i = 0; i < ring.n; i++) {
        CHECK(ring.w[i].period >= 1u && ring.w[i].period <= PTW_MAX_PERIOD,
              "ring: the older save set watch %u to every %u laps", i, ring.w[i].period);
    }
}

int main(int argc, char **argv)
{
    unsigned long iters = (argc > 1) ? strtoul(argv[1], NULL, 10) : 20000ul;
    const uint64_t base = (argc > 2) ? strtoull(argv[2], NULL, 10) : 1ull;

    printf("fuzzing the listeners: %lu streams from seed %llu\n", iters,
           (unsigned long long)base);

    for (unsigned long i = 0; i < iters; i++) {
        g_seed = base + i;
        g_state = g_seed ? g_seed : 0x9E3779B97F4A7C15ull;
        (void)rnd();
        pool_fill();
        g_polite = rnd_below(2) != 0u;

        drive_wifi();
        drive_rival();
        drive_air();
        drive_senses();
        drive_kept();
        drive_ring();
        drive_words();
    }

    printf("%u invariants checked, %u failures\n", g_checks, g_fails);
    printf("  spoke: watch=%u ward11=%u tamper=%u karma=%u probe=%u squall=%u skew=%u rival=%u\n",
           g_hit.watch, g_hit.ward11, g_hit.tamper, g_hit.karma, g_hit.probe, g_hit.squall,
           g_hit.skew, g_hit.rival);
    printf("  spoke: locate=%u attrib=%u (named one %u) acoustic=%u motion=%u survey=%u sight=%u "
           "ring-loaded=%u ring-refused=%u ring-emptying=%u tamper-full=%u\n",
           g_hit.locate, g_hit.attrib, g_hit.attrib_lead, g_hit.acoustic, g_hit.motion, g_hit.survey, g_hit.sight,
           g_hit.ring_loaded, g_hit.ring_refused, g_hit.ring_emptying, g_hit.tamper_full);
    printf("  spoke: report-whole=%u report-refused=%u sentinel=%u sentinel-full=%u "
           "console-ran=%u console-refused=%u console-full=%u mirror=%u (gap %u, under %u)\n",
           g_hit.report_whole, g_hit.report_cut, g_hit.sentinel, g_hit.sentinel_full,
           g_hit.console_ran, g_hit.console_refused, g_hit.console_full, g_hit.mirror,
           g_hit.mirror_gap, g_hit.mirror_under);
    if (g_fails) {
        printf("replay one with: make replay-listen SEED=<the seed above>\n");
    }
    /* A long enough run must have made every engine say something; a short
     * replay of one stream need not. */
    if (iters >= 2000ul &&
        (!g_hit.watch || !g_hit.ward11 || !g_hit.tamper || !g_hit.karma || !g_hit.probe ||
         !g_hit.squall || !g_hit.skew || !g_hit.rival || !g_hit.locate || !g_hit.attrib || !g_hit.attrib_lead ||
         !g_hit.acoustic || !g_hit.motion || !g_hit.survey || !g_hit.sight ||
         !g_hit.ring_loaded || !g_hit.ring_refused || !g_hit.ring_emptying ||
         !g_hit.report_whole || !g_hit.report_cut || !g_hit.sentinel || !g_hit.sentinel_full ||
         !g_hit.console_ran || !g_hit.console_refused || !g_hit.console_full ||
         !g_hit.mirror || !g_hit.mirror_gap || !g_hit.mirror_under)) {
        printf("  WARNING: an engine never said anything; the run proves less than it looks\n");
        return 1;
    }
    return g_fails ? 1 : 0;
}

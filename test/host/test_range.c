/* Pharos host tests, part five: the training range.
 *
 * These are the tests that make the range trustworthy as a teaching tool. A
 * scenario is only honest if, fed through the real engines, it produces the
 * verdict the lesson claims it will - and reproducibly, from a seed. So the
 * range is driven here exactly as the live lens drives it, and the engine's
 * verdict is asserted. If a future change makes the "flood" scenario stop
 * reaching FLOOD LIKELY when camped, this fails, and the lesson is not a lie.
 */
#include "pharos_census.h"
#include "pharos_flood.h"
#include "pharos_harvest.h"
#include "pharos_karma.h"
#include "pharos_probe.h"
#include "pharos_rival.h"
#include "pharos_range.h"
#include "pharos_twin.h"
#include "pharos_watch.h"
#include "test_support.h"

static pr_config_t cfg(pr_scenario_t s, uint16_t dwell, uint16_t intensity)
{
    pr_config_t c;
    memset(&c, 0, sizeof(c));
    c.scenario = s;
    c.seed = 0xBEEF;
    c.dwell_permil = dwell;
    c.intensity = intensity;
    return c;
}

/* The evil twin at full intensity is the same drill from an address a maker
 * issued (see TWIN_MAKER_ADDRESS in pharos_range.c). Pinned frame for frame:
 * nothing but the copy's address may differ, and below full intensity
 * nothing at all. */
static void range_twin_maker_address(void)
{
    pr_range_t drill, full;
    pr_config_t c = cfg(PR_SCENARIO_EVIL_TWIN, 1000, 800);
    pr_range_init(&drill, &c);
    c.intensity = 1000;
    pr_range_init(&full, &c);

    CHECK((drill.twin_bssid[0] & 0x02u) != 0u, "the drill's copy keeps its made-up address");
    CHECK((full.twin_bssid[0] & 0x02u) == 0u, "at full intensity it is a maker-issued one");
    CHECK(memcmp(full.twin_bssid, full.ap_bssid, 3) != 0, "of a different maker than the router");

    pharos_event_t a, b;
    unsigned n = 0, same = 0, from_copy = 0;
    while (pr_range_next(&drill, &a) && pr_range_next(&full, &b)) {
        n++;
        if (memcmp(b.u.dot11.a2, full.twin_bssid, 6) == 0) {
            from_copy++;
            memcpy(b.u.dot11.a2, drill.twin_bssid, 6);
            memcpy(b.u.dot11.a3, drill.twin_bssid, 6);
        }
        same += memcmp(&a, &b, sizeof(a)) == 0;
    }
    CHECK(n == 120u && same == n, "the same %u frames but for that address (%u alike)", n, same);
    CHECK(from_copy == 60u, "half of them from the copy (%u)", from_copy);
}

void test_range_determinism(void)
{
    banner("range: deterministic from a seed");
    pr_range_t a, b;
    pr_config_t c = cfg(PR_SCENARIO_DEAUTH_FLOOD, 1000, 600);
    pr_range_init(&a, &c);
    pr_range_init(&b, &c);

    pharos_event_t ea, eb;
    unsigned n = 0;
    bool ha, hb;
    do {
        ha = pr_range_next(&a, &ea);
        hb = pr_range_next(&b, &eb);
        CHECK_EQ(ha, hb);
        if (ha) {
            CHECK(memcmp(&ea, &eb, sizeof(ea)) == 0, "event %u identical", n);
        }
        n++;
    } while (ha && n < 5000);
    CHECK(n > 40, "scenario produced a meaningful number of events (%u)", n);

    range_twin_maker_address();
}

void test_range_flood(void)
{
    banner("range: the flood scenario drives the real Watch engine");

    /* Camped: the lesson claims this reaches FLOOD LIKELY. */
    pr_range_t r;
    pr_config_t c = cfg(PR_SCENARIO_DEAUTH_FLOOD, 1000, 800);
    pr_range_init(&r, &c);
    pw_engine_t eng;
    pw_reset(&eng);
    pharos_event_t ev;
    uint64_t last = 0;
    while (pr_range_next(&r, &ev)) {
        pw_observe(&eng, &ev.u.dot11, ev.t_us);
        last = ev.t_us;
    }
    pw_context_t camped = { .dwell_permil = 1000, .bus_yield_permil = 1000,
                            .window_ms = 12000 };
    pw_verdict_t v;
    pw_evaluate(&eng, last, &camped, &v);
    CHECK_EQ(v.band, PW_BAND_LIKELY);
    CHECK(v.families & PW_FAM_RATE, "rate family in the range flood");

    /* Same events, hopping receiver: the lesson claims this stops at
     * SUSPICIOUS. This is the whole point of the range - the ceiling is
     * demonstrated with the identical stream. */
    pw_context_t hopping = { .dwell_permil = 71, .bus_yield_permil = 1000,
                             .window_ms = 12000 };
    pw_verdict_t vh;
    pw_evaluate(&eng, last, &hopping, &vh);
    CHECK(vh.band <= PW_BAND_SUSPICIOUS,
          "hopping caps the range flood below the alarm (got %s)",
          pw_band_name(vh.band));
    CHECK(v.score > vh.score, "camping earns more than hopping on the same stream");
}

/* The companion to test_range_flood, and the point of the pair.
 *
 * Same kind of attack, but against a network that REQUIRES protected
 * management frames. The unprotected disconnects are then a contradiction
 * rather than a measurement, and a contradiction does not get weaker because
 * the receiver only visited for 200 ms. This is the scenario where a hopping
 * receiver is entitled to alarm - and the flood scenario, whose attacker rode
 * the access point's own sequence counter and gave away only its position, is
 * the one where it is not. */
void test_range_proven(void)
{
    banner("range: a contradiction may alarm even while hopping");

    pr_range_t r;
    pr_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.scenario = PR_SCENARIO_DEAUTH_PROVEN;
    cfg.seed = 0xBEEF;
    cfg.intensity = 800;
    pr_range_init(&r, &cfg);

    pw_engine_t eng;
    pw_reset(&eng);
    pharos_event_t ev;
    uint64_t last = 0;
    while (pr_range_next(&r, &ev)) {
        pw_observe(&eng, &ev.u.dot11, ev.t_us);
        last = ev.t_us;
    }

    pw_context_t hopping = { .dwell_permil = 77, .bus_yield_permil = 1000,
                             .window_ms = 12000 };
    pw_verdict_t vh;
    pw_evaluate(&eng, last, &hopping, &vh);

    CHECK(vh.forgery & PW_FORGE_MFP_PROOF,
          "the 802.11w contradiction is found (forgery=0x%02x)", vh.forgery);
    CHECK(vh.notes & PW_NOTE_HARD, "and it counts as hard evidence");
    CHECK_EQ(vh.ceiling, PW_CEILING_HARD_EVIDENCE);
    CHECK(vh.ceiling > pw_ceiling(&hopping),
          "the ceiling rose above what dwell alone would allow (%u vs %u)",
          vh.ceiling, pw_ceiling(&hopping));
    CHECK(vh.rejoins_after > 0, "the clients came back (%u of %u)",
          vh.rejoins_after, vh.rejoins);
    CHECK(vh.score <= vh.ceiling, "and it still respects its own ceiling");
}

/* EVERY "HERE IS A FRAME" IS A FRAME. The device feeds a drill by asking
 * for the next frame and re-stamping it with the real clock, so a call that
 * says yes and writes nothing leaves it holding the last frame with a time
 * from the wrong clock: the proven-forgery drill stopped dead at the end of
 * its storm and never played the clients coming back. Asked here the way
 * the device asks: the frame is wrecked after each call, as the feeder's
 * re-stamp wrecks it, and every answer must still carry a time of its own
 * that never runs backwards. */
static void range_every_answer_is_a_frame(void)
{
    banner("range: a scenario never says 'here is a frame' without writing one");
    for (unsigned sc = 0; sc < (unsigned)PR_SCENARIO_COUNT; sc++) {
        for (unsigned inten = 0; inten <= 1000u; inten += 250u) {
            pr_range_t r;
            pr_config_t c;
            memset(&c, 0, sizeof c);
            c.scenario = (pr_scenario_t)sc;
            c.seed = 0xC0FFEEu + sc;
            c.intensity = (uint16_t)inten;
            c.dwell_permil = 1000;
            pr_range_init(&r, &c);
            pharos_event_t ev;
            uint64_t prev = 0;
            unsigned n = 0, unwritten = 0, backwards = 0;
            for (;;) {
                memset(&ev, 0xA5, sizeof ev);          /* nothing of the last one */
                if (!pr_range_next(&r, &ev) || n > 200000u) {
                    break;
                }
                n++;
                if (ev.t_us == 0xA5A5A5A5A5A5A5A5ull ||
                    (ev.type != PHAROS_EV_DOT11 && ev.type != PHAROS_EV_BLE_ADV)) {
                    unwritten++;
                } else {
                    if (ev.t_us < prev) backwards++;
                    prev = ev.t_us;
                }
            }
            CHECK(n > 0u && n <= 200000u, "%s at %u plays and ends (%u frames)",
                  pr_scenario_name((pr_scenario_t)sc), inten, n);
            CHECK(unwritten == 0u, "%s at %u: every answer is a written frame (%u were not)",
                  pr_scenario_name((pr_scenario_t)sc), inten, unwritten);
            CHECK(backwards == 0u, "%s at %u: time never runs backwards (%u did)",
                  pr_scenario_name((pr_scenario_t)sc), inten, backwards);
        }
    }

    /* And the one it was found in: the stampede is played, and counted. */
    pr_range_t r;
    pr_config_t c;
    memset(&c, 0, sizeof c);
    c.scenario = PR_SCENARIO_DEAUTH_PROVEN;
    c.seed = 7;
    c.intensity = 750;
    c.dwell_permil = 1000;
    pr_range_init(&r, &c);
    pharos_event_t ev;
    unsigned deauth = 0, back = 0, used = 0;
    for (;;) {
        memset(&ev, 0xA5, sizeof ev);
        if (!pr_range_next(&r, &ev)) break;
        const bool mgmt = ev.u.dot11.type == PHAROS_FT_MGMT;
        if (mgmt && ev.u.dot11.subtype == PHAROS_ST_DEAUTH) deauth++;
        if (mgmt && (ev.u.dot11.subtype == PHAROS_ST_AUTH ||
                     ev.u.dot11.subtype == PHAROS_ST_ASSOC_REQ)) back++;
        if (ev.u.dot11.type == PHAROS_FT_DATA) {
            CHECK(back == PR_PROVEN_REJOINS, "traffic only after everybody is back (%u)", back);
            used++;
        }
    }
    CHECK(deauth == 435u, "the storm is 435 disconnects, none played twice (%u)", deauth);
    CHECK(back == PR_PROVEN_REJOINS, "and the 24 frames of clients returning follow it (%u)",
          back);
    CHECK(used == PR_PROVEN_CLIENTS, "each of whom then uses the network (%u)", used);
}

void test_range_calm_and_roaming(void)
{
    range_every_answer_is_a_frame();
    banner("range: calm stays calm, roaming is not a twin");

    pr_range_t r;
    pr_config_t c = cfg(PR_SCENARIO_CALM, 1000, 0);
    pr_range_init(&r, &c);
    pw_engine_t eng;
    pw_reset(&eng);
    pharos_event_t ev;
    uint64_t last = 0;
    while (pr_range_next(&r, &ev)) {
        pw_observe(&eng, &ev.u.dot11, ev.t_us);
        last = ev.t_us;
    }
    pw_context_t ctx = { .dwell_permil = 1000, .bus_yield_permil = 1000,
                         .window_ms = 12000 };
    pw_verdict_t v;
    pw_evaluate(&eng, last, &ctx, &v);
    CHECK(v.band <= PW_BAND_BACKGROUND, "the calm scenario must not alarm (got %s)",
          pw_band_name(v.band));

    /* Roaming: build a census table from the beacons, then run Twin. */
    pr_config_t rc = cfg(PR_SCENARIO_ROAMING, 1000, 0);
    pr_range_init(&r, &rc);
    pc_ap_t aps[PT_MAX_GROUP];
    unsigned n = 0;
    while (pr_range_next(&r, &ev) && n < PT_MAX_GROUP) {
        const uint8_t *bssid = ev.u.dot11.a2;
        /* find or add */
        unsigned k = 0;
        for (; k < n; k++) {
            if (memcmp(aps[k].bssid, bssid, 6) == 0) break;
        }
        if (k == n) {
            memset(&aps[n], 0, sizeof(aps[n]));
            memcpy(aps[n].bssid, bssid, 6);
            aps[n].privacy = true;
            aps[n].ccmp_pairwise = true;
            aps[n].rsn.has_rsn = true;
            aps[n].rsn.has_sae = true;
            aps[n].rsn.mfp_required = true;
            aps[n].rsn.mfp_capable = true;
            aps[n].channel = 6;
            aps[n].rssi = ev.u.dot11.rssi;
            n++;
        }
        aps[k < n ? k : n - 1].beacons++;
    }
    CHECK(n >= 5, "roaming scenario produced several BSSIDs (%u)", n);
    pt_context_t tctx = { .dwell_permil = 1000 };
    pt_verdict_t tv;
    pt_evaluate(aps, n, NULL, &tctx, &tv);
    CHECK_EQ(tv.band, PT_BAND_CONSISTENT);
    CHECK(tv.notes & PT_NOTE_ROAMING, "range roaming is recognised as roaming");
}

void test_range_probe_leak(void)
{
    banner("range: the probe-leak scenario defeats randomisation");
    pr_range_t r;
    pr_config_t c = cfg(PR_SCENARIO_PROBE_LEAK, 1000, 0);
    pr_range_init(&r, &c);
    pp_engine_t eng;
    pp_reset(&eng);
    pharos_event_t ev;
    while (pr_range_next(&r, &ev)) {
        pp_probe_t p;
        memset(&p, 0, sizeof(p));
        memcpy(p.addr, ev.u.dot11.a2, 6);
        p.seq = ev.u.dot11.seq;
        p.rssi = ev.u.dot11.rssi;
        p.t_us = ev.t_us;
        p.fingerprint = 0xF1DE; /* one chipset across the address change */
        pp_observe(&eng, &p);
    }
    /* The address changed halfway, but the fingerprint and sequence continuity
     * should fold both identities into one tracked device. */
    CHECK_EQ(eng.n_devices, 1);
    CHECK(eng.devices[0].identities >= 2, "the address change was seen through");
}

/* The two drill-only scenarios, fed to their engines exactly as the lenses
 * feed them. A drill that cannot reach the alarm it is meant to rehearse
 * would teach the owner that the detector does not work. */
void test_range_beacon_flood(void)
{
    banner("range: the fake-network flood reaches FLOOD LIKELY camped, not hopping");
    pr_range_t r;
    pr_config_t c = cfg(PR_SCENARIO_BEACON_FLOOD, 1000, 0);
    pr_range_init(&r, &c);
    static pf_engine_t eng;
    pf_reset(&eng);
    pf_turn_begin(&eng);
    pharos_event_t ev;
    unsigned beacons = 0, names_seen = 0;
    uint64_t t0 = 0, t1 = 0;
    char last[40] = "";
    while (pr_range_next(&r, &ev)) {
        const pharos_ev_dot11_t *f = &ev.u.dot11;
        CHECK(f->subtype == PHAROS_ST_BEACON, "the flood is beacons only");
        CHECK(f->ssid_len > 0 && f->ssid_len <= 32, "every beacon carries a name");
        if (!t0) t0 = ev.t_us;
        t1 = ev.t_us;
        if (f->ssid_len != strlen(last) || memcmp(last, f->ssid, f->ssid_len) != 0) {
            names_seen++;
            memcpy(last, f->ssid, f->ssid_len);
            last[f->ssid_len] = '\0';
        }
        pf_observe_ies(&eng, f->a2, f->ssid, f->ssid_len, f->ie_count, ev.t_us);
        beacons++;
    }
    CHECK(beacons == 730u, "30 honest beacons then 700 invented (%u)", beacons);
    CHECK(names_seen >= 700u, "each invented beacon is a new name (%u)", names_seen);
    CHECK(t1 - t0 > 8000000ull && t1 - t0 < 15000000ull,
          "it lasts long enough to be confirmed by camping (%u ms)",
          (unsigned)((t1 - t0) / 1000ull));
    /* The drill has heard less than PF_LEARN_MS, so the engine is still
     * LEARNING and holds below BUSY on purpose; the lens has always been
     * listening for longer than that by the time anyone runs a drill. Age
     * the learning the way the lens' earlier windows would have. */
    eng.learned_us = (uint64_t)PF_LEARN_MS * 1000ull;
    pf_context_t camped = { .dwell_permil = 1000, .bus_yield_permil = 1000,
                            .window_ms = 12000 };
    pf_context_t hopping = { .dwell_permil = 77, .bus_yield_permil = 1000,
                             .window_ms = 12000 };
    pf_verdict_t vc, vh;
    pf_evaluate(&eng, &camped, &vc);
    pf_evaluate(&eng, &hopping, &vh);
    CHECK(vc.band == PF_BAND_FLOOD_LIKELY, "camped it is a flood (%s %u/%u)",
          pf_band_name(vc.band), vc.score, vc.ceiling);
    CHECK(vc.families & PF_FAM_VOLUME, "volume fired");
    CHECK(vc.families & PF_FAM_SYNTHETIC, "the made-up addresses fired");
    CHECK(vc.synthetic_permil >= 900u,
          "every invented name counts as made-up, past the 32-prefix table (%u)",
          vc.synthetic_permil);
    CHECK(vh.score >= 45u, "hopping it is already worth taking the radio for (%u)",
          vh.score);
    CHECK(vh.band < PF_BAND_FLOOD_LIKELY, "but hopping alone may not call it (%s)",
          pf_band_name(vh.band));
}

void test_range_karma(void)
{
    banner("range: the bait-network scenario is caught as a responder to any name");
    pr_range_t r;
    pr_config_t c = cfg(PR_SCENARIO_KARMA, 1000, 0);
    pr_range_init(&r, &c);
    static pk_engine_t eng;
    pk_reset(&eng);
    pharos_event_t ev;
    unsigned probes = 0, answers = 0, honest = 0;
    uint64_t asked_us = 0;
    while (pr_range_next(&r, &ev)) {
        const pharos_ev_dot11_t *f = &ev.u.dot11;
        const char *ssid = f->ssid_len ? f->ssid : NULL;
        switch (f->subtype) {
        case PHAROS_ST_PROBE_REQ:
            pk_observe_probe(&eng, ssid, f->ssid_len, ev.t_us);
            asked_us = ev.t_us;
            probes++;
            break;
        case PHAROS_ST_PROBE_RESP:
            CHECK(ev.t_us - asked_us <= PK_ECHO_WINDOW_US,
                  "the answer follows its question inside the echo window");
            CHECK(memcmp(f->a2, r.attacker, 6) == 0, "one radio does all the answering");
            pk_observe_response(&eng, f->a2, ssid, f->ssid_len, f->rssi,
                                f->channel, ev.t_us);
            answers++;
            break;
        case PHAROS_ST_BEACON:
            CHECK(memcmp(f->a2, r.ap_bssid, 6) == 0, "only the real AP beacons");
            pk_observe_beacon(&eng, f->a2, ssid, f->ssid_len, f->rssi,
                              f->channel, ev.t_us);
            honest++;
            break;
        default:
            CHECK(false, "an unexpected frame kind %u", (unsigned)f->subtype);
        }
    }
    CHECK(probes == 60u && answers == 60u && honest == 60u,
          "sixty beats of beacon, question, answer (%u/%u/%u)", honest, probes, answers);
    pk_context_t camped = { .dwell_permil = 1000, .bus_yield_permil = 1000 };
    pk_verdict_t v;
    pk_evaluate(&eng, &camped, &v);
    CHECK(v.band == PK_BAND_KARMA_LIKELY, "camped it is KARMA LIKELY (%s %u/%u)",
          pk_band_name(v.band), v.score, v.ceiling);
    CHECK(memcmp(v.suspect, r.attacker, 6) == 0, "and the suspect is the responder");
    CHECK(v.answered_ssids >= 6u, "it answered for all six names (%u)", v.answered_ssids);
    CHECK(v.families & PK_FAM_ECHO, "the prompt answers fired");
    CHECK(v.families & PK_FAM_IMPOSTOR, "answering for the real AP's name fired");
}

/* The pairing-spam scenario, heard two ways.
 *
 * The generator produces every advertisement that was "sent"; a scanner hears
 * the ones that land in its window. Played in full it must be called outright.
 * Played through the background observer's window (10 ms in every 100) it
 * must NOT be called from what was overheard - that is only a lead - and it
 * must be called once the watch is given its turn, which is the whole design
 * (see pharos_rival.h). */
static bool pair_gate(uint64_t t_us, bool own_scan)
{
    return own_scan ? pr_scan_hears(t_us, 30, 60) : pr_scan_hears(t_us, 10, 100);
}

void test_range_pair_spam(void)
{
    banner("range: the pairing-spam scenario - a lead overheard, an alarm on the turn");
    pr_range_t r;
    pr_config_t c = cfg(PR_SCENARIO_PAIR_SPAM, 1000, 0);
    pharos_event_t ev;

    /* The script itself: what it claims to be. */
    pr_range_init(&r, &c);
    unsigned n = 0, honest = 0, prompts = 0, models = 0;
    uint64_t t0 = 0, t_storm = 0, t_last = 0;
    bool seen[256] = { false };
    bool ordered = true, shaped = true;
    while (pr_range_next(&r, &ev)) {
        shaped = shaped && ev.type == PHAROS_EV_BLE_ADV && ev.u.ble.data_len == 12u &&
                 ev.u.ble.data[5] == 0x4C && ev.u.ble.data[7] == 0x0F;
        ordered = ordered && ev.t_us > t_last;
        t_last = ev.t_us;
        if (!n) {
            t0 = ev.t_us;
        }
        if (ev.u.ble.addr[0] == 0x5C) {
            honest++;
        } else {
            if (!prompts) {
                t_storm = ev.t_us;
            }
            prompts++;
            /* The action type, behind the flags byte - where a phone
             * reads it, and where Rival now does. */
            shaped = shaped && ev.u.ble.data[9] == 0xC0;
            if (!seen[ev.u.ble.data[10]]) {
                seen[ev.u.ble.data[10]] = true;
                models++;
            }
        }
        n++;
    }
    CHECK_EQ(n, PR_PAIR_SPAM_CALM_EVENTS + PR_PAIR_SPAM_STORM_EVENTS);
    CHECK(shaped, "every event is a Bluetooth pairing-shaped advertisement");
    CHECK(ordered, "in time order");
    CHECK_EQ(models, PR_PAIR_SPAM_MODELS);
    CHECK(t_storm - t0 >= 4500000ull && t_storm - t0 <= 5500000ull,
          "about five calm seconds first (%u ms)", (unsigned)((t_storm - t0) / 1000ull));
    {
        const unsigned per_s = (unsigned)((uint64_t)prompts * 1000000ull / (t_last - t_storm));
        CHECK(per_s >= 19u && per_s <= 21u, "then twenty prompts a second (%u)", per_s);
        CHECK(t_last - t_storm >= 45000000ull, "for the best part of a minute");
        CHECK(honest >= PR_PAIR_SPAM_CALM_EVENTS + 200u, "and the real accessories never stop");
    }

    CHECK(!pr_scan_hears(5000ull, 0, 100) && !pr_scan_hears(5000ull, 10, 0),
          "a scanner that is not running hears nothing");
    CHECK(pr_scan_hears(100000ull, 10, 100) && pr_scan_hears(109999ull, 10, 100) &&
          !pr_scan_hears(110000ull, 10, 100) && !pr_scan_hears(199999ull, 10, 100),
          "and one that is hears exactly its window");

    /* Heard in full: called outright, and not during the calm. */
    static prv_state_t s;
    prv_verdict_t v;
    prv_reset(&s);
    pr_range_init(&r, &c);
    bool calm_alarm = false, called = false;
    uint64_t next_eval = 0;
    while (pr_range_next(&r, &ev)) {
        if (pair_gate(ev.t_us, true)) {
            prv_observe_ble_adv(&s, ev.u.ble.addr, NULL, ev.u.ble.data,
                                ev.u.ble.data_len, ev.u.ble.rssi, ev.t_us);
        }
        if (ev.t_us >= next_eval) {
            next_eval = ev.t_us + 250000ull;
            prv_evaluate(&s, ev.t_us, &v);
            if (ev.u.ble.addr[0] == 0x5C && ev.t_us < t_storm) {
                calm_alarm = calm_alarm || v.band == PRV_BAND_ACTIVE;
            }
            called = called || ((v.notes & PRV_NOTE_PAIR_SPAM) && v.band == PRV_BAND_ACTIVE);
        }
    }
    CHECK(!calm_alarm, "three earbuds are not an attack");
    CHECK(called, "heard in full, the storm is called");

    /* Overheard: a lead, never an alarm, until the turn it asks for. Twelve
     * different drills - the seed moves every advertiser's timing, and the
     * drill on the device seeds itself from the clock.
     *
     * HOW LONG A LEAD TAKES IS LUCK, AND THE BOUNDS SAY SO. A window of 10 ms
     * in every 100 and a spammer near 50 ms drift through each other slowly:
     * for seconds at a time every other prompt is heard, then for seconds
     * none. Measured over 200 drills: half have a lead in 6 s, four in five
     * in 12 s, all but one in 24 s. So: every drill must get there well
     * inside the storm, and most must get there quickly. */
    unsigned quick = 0;
    for (uint32_t seed = 1; seed <= 12u; seed++) {
    c.seed = seed * 2654435761u;
    prv_reset(&s);
    pr_range_init(&r, &c);
    prv_verdict_t shown;
    memset(&shown, 0, sizeof shown);
    bool first = true, on_turn = false, alarm_overheard = false, lead = false;
    bool alarm_on_turn = false, sustained = false;
    uint64_t turn_at = 0, turn_end = 0, lead_us = 0, alarm_us = 0;
    next_eval = 0;
    t_storm = 0; /* this seed's own storm */
    while (pr_range_next(&r, &ev)) {
        const uint64_t t = ev.t_us;
        if (!t_storm && ev.u.ble.addr[0] != 0x5C) {
            t_storm = t;
        }
        if (first) {
            prv_turn_end(&s, t, 200); /* armed, and overhearing from the start */
            first = false;
        }
        if (!on_turn && turn_at && t >= turn_at) {
            prv_turn_begin(&s, t);
            on_turn = true;
            turn_at = 0;
            turn_end = t + 5000000ull;
        } else if (on_turn && t >= turn_end) {
            prv_turn_end(&s, t, 200);
            on_turn = false;
        }
        if (pair_gate(t, on_turn)) {
            prv_observe_ble_adv(&s, ev.u.ble.addr, NULL, ev.u.ble.data,
                                ev.u.ble.data_len, ev.u.ble.rssi, t);
        }
        if (t >= next_eval) {
            next_eval = t + 250000ull;
            prv_evaluate(&s, t, &v);
            prv_settle(&s, &shown, t, &v);
            shown = v;
            const bool active = v.band == PRV_BAND_ACTIVE;
            if ((v.notes & PRV_NOTE_LEAD) && !lead) {
                lead = true;
                lead_us = t;
            }
            if (active && !alarm_us) {
                alarm_us = t;
                alarm_on_turn = on_turn;
            }
            alarm_overheard = alarm_overheard || (active && !on_turn && !alarm_on_turn);
            sustained = sustained || (active && !on_turn && (v.notes & PRV_NOTE_SUSTAINED));
            if (v.ask_turn && !on_turn && !turn_at) {
                turn_at = t + 1000000ull; /* the ring hands over within a second */
            }
        }
    }
    CHECK(lead, "overheard, the storm raises a lead");
    CHECK(lead_us >= t_storm && lead_us - t_storm <= 30000000ull,
          "well inside the storm (%u ms)", (unsigned)((lead_us - t_storm) / 1000ull));
    quick += (lead_us - t_storm <= 12000000ull) ? 1u : 0u;
    CHECK(!alarm_overheard, "a lead alone never alarms");
    CHECK(alarm_us && alarm_on_turn, "the alarm comes on the watch's own turn");
    CHECK(alarm_us >= lead_us && alarm_us - lead_us <= 5000000ull,
          "within five seconds of the lead: one hand-over and a count (%u ms)",
          (unsigned)((alarm_us - lead_us) / 1000ull));
    CHECK(sustained, "and what is overheard afterwards keeps it up between turns");
    }
    CHECK(quick >= 7u, "most drills have their lead inside twelve seconds (%u of 12)", quick);
}

/* THE TWO HANDSHAKE DRILLS, PLAYED THE WAY THE DEVICE PLAYS THEM.
 *
 * A drill on the device feeds its frames to every watch whatever the radio
 * is doing, and Harvest asks the radio where it really is. So the player
 * here keeps a receiver too: hopping thirteen channels, 200 ms each, under
 * somebody else's plan, until Harvest asks for a turn - which the ring
 * grants a second later, and Harvest then camps on the channel it named.
 * The ceiling is earned the way the lens earns it, from the share of the
 * last twelve seconds spent on that channel.
 *
 * `full` is the other fixture: a receiver that sat on the channel from the
 * start, which is the old lens with the radio to itself. */
typedef struct {
    bool calm_finding;      /* anything at SUSPECTED or above before the attack */
    bool lead;              /* PH_NOTE_LEAD was raised                          */
    bool alarm_overheard;   /* LIKELY while still hopping                       */
    bool absence_overheard; /* a silence billed while hopping                   */
    bool misnamed;          /* "a handshake was captured" with none forced      */
    uint8_t best_overheard; /* highest band reached before the turn             */
    uint8_t most_unused;    /* most joins ever billed as "never used it"        */
    uint8_t most_orphans;   /* most PMKID requests ever billed as unanswered    */
    uint64_t storm_us, ask_us, turn_us, alarm_us, end_us;
    uint64_t asked_until_us; /* the last moment it was still asking             */
    uint64_t quiet_us;       /* when it fell back under SUSPECTED for good      */
    ph_verdict_t at_alarm, last;
} hs_run_t;

/* `prior`, when it is a scenario, is a drill the same engine heard first,
 * a minute before this one: the device's engines are not restarted between
 * drills, and somebody trying them plays one after another. */
#define HS_NO_PRIOR PR_SCENARIO_COUNT

static void hs_play_after(pr_scenario_t prior, pr_scenario_t sc, uint32_t seed, bool full,
                          hs_run_t *o)
{
    static ph_state_t s;
    pr_range_t r;
    pr_config_t c = cfg(sc, 1000, 0);
    c.seed = seed;
    pr_range_init(&r, &c);
    ph_reset(&s);
    memset(o, 0, sizeof(*o));

    uint64_t off = 0;
    if (prior != HS_NO_PRIOR) {
        pr_range_t q;
        pr_config_t d = cfg(prior, 750, 0);
        d.seed = seed;
        pr_range_init(&q, &d);
        pharos_event_t e;
        while (pr_range_next(&q, &e)) {
            if (e.type == PHAROS_EV_DOT11) {
                ph_observe(&s, &e.u.dot11, e.t_us);
            }
            off = e.t_us;
        }
        ph_settle(&s, off);
        off += 60000000ull;
    }

    pharos_event_t ev;
    bool have = pr_range_next(&r, &ev);
    if (have) {
        ev.t_us += off;
    }
    uint64_t t = have ? ev.t_us : 0;
    const uint64_t t0 = t;
    uint64_t camped_since = full ? t0 : 0, turn_at = 0;
    unsigned n = 0;
    ph_verdict_t v;
    memset(&v, 0, sizeof(v));

    /* 50 ms steps: the lens is judged four times a second and settles on
     * each; frames arrive in between. Run on past the last frame, so that
     * what the drill leaves behind is timed too. */
    for (; have || t < o->end_us + PH_EVIDENCE_US + 30000000ull; t += 50000ull) {
        if (turn_at && t >= turn_at) {
            turn_at = 0;
            camped_since = t;
            o->turn_us = t;
            ph_turn_granted(&s, t);
        }
        while (have && ev.t_us <= t) {
            const bool attack = n >= PR_HS_CALM_EVENTS;
            if (attack && !o->storm_us) {
                o->storm_us = ev.t_us;
            }
            ph_observe(&s, &ev.u.dot11, ev.t_us);
            n++;
            have = pr_range_next(&r, &ev);
            if (have) {
                ev.t_us += off;
            } else {
                o->end_us = t;
            }
        }
        if (full) {
            ph_hearing(&s, PH_HEAR_EVERYTHING, 0);
        } else if (camped_since) {
            ph_hearing(&s, 6, camped_since);
        } else {
            /* Thirteen channels, 200 ms each: channel 6 comes round for a
             * fifth of a second in every 2.6. */
            const uint64_t slot = (t - t0) / 200000ull;
            ph_hearing(&s, (uint8_t)(1u + slot % 13u), t0 + slot * 200000ull);
        }
        ph_settle(&s, t);
        if (((t - t0) / 50000ull) % 5u) {
            continue;
        }
        uint32_t dwell = 77; /* one channel in thirteen */
        if (camped_since) {
            const uint64_t on = t - camped_since;
            dwell = on >= 12000000ull ? 1000u : (uint32_t)(77u + (on * 923ull) / 12000000ull);
        }
        ph_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.dwell_permil = (uint16_t)dwell;
        ctx.yield_permil = 1000;
        ctx.now_us = t;
        ph_evaluate(&s, &ctx, &v);

        const bool on_turn = camped_since != 0;
        if (!o->storm_us && v.band >= PH_BAND_SUSPECTED) {
            o->calm_finding = true;
        }
        o->lead = o->lead || (v.notes & PH_NOTE_LEAD);
        o->misnamed = o->misnamed || (v.forced_cycles == 0 && v.headline &&
                                      strstr(v.headline, "handshake was captured"));
        if (v.touch_and_go > o->most_unused) {
            o->most_unused = (uint8_t)v.touch_and_go;
        }
        if (v.pmkid_orphans > o->most_orphans) {
            o->most_orphans = (uint8_t)v.pmkid_orphans;
        }
        if (!on_turn) {
            o->alarm_overheard = o->alarm_overheard || v.band == PH_BAND_HARVEST_LIKELY;
            o->absence_overheard = o->absence_overheard || v.touch_and_go || v.pmkid_orphans;
            if ((uint8_t)v.band > o->best_overheard) {
                o->best_overheard = (uint8_t)v.band;
            }
            if (v.ask_turn && !turn_at) {
                o->ask_us = t;
                turn_at = t + 1000000ull; /* the ring hands over within a second */
            }
        }
        if (v.band == PH_BAND_HARVEST_LIKELY && !o->alarm_us) {
            o->alarm_us = t;
            o->at_alarm = v;
        }
        if (v.ask_turn) {
            o->asked_until_us = t;
        }
        if (v.band >= PH_BAND_SUSPECTED) {
            o->quiet_us = 0;
        } else if (o->alarm_us && !o->quiet_us) {
            o->quiet_us = t;
        }
    }
    o->last = v;
}

static void hs_play(pr_scenario_t sc, uint32_t seed, bool full, hs_run_t *o)
{
    hs_play_after(HS_NO_PRIOR, sc, seed, full, o);
}

/* THE DRILLS ARE PLAYED ONE AFTER ANOTHER, TO ONE SET OF ENGINES.
 *
 * Every test above starts a drill from a reset engine. The device does not:
 * it plays the next drill to engines that heard the last one. The handshake
 * grab disconnected clients of the address five other drills beacon as a
 * protected network, Harvest remembers a network's protection for ten
 * minutes and discounts a forced rejoin on one - and so the drill that is
 * called in seconds from a cold start was held at SUSPECTED, and never
 * called, after any of the five. Found on the board, by playing them in
 * order. */
static void hs_drills_follow_any_other(void)
{
    static const pr_scenario_t both[] = { PR_SCENARIO_HS_GRAB, PR_SCENARIO_PMKID };
    for (unsigned b = 0; b < 2; b++) {
        hs_run_t cold;
        hs_play(both[b], 0xBEEF, false, &cold);
        CHECK(cold.alarm_us, "%s: called from a cold start", pr_scenario_name(both[b]));
        for (unsigned p = 0; p < PR_SCENARIO_COUNT; p++) {
            hs_run_t o;
            hs_play_after((pr_scenario_t)p, both[b], 0xBEEF, false, &o);
            /* A minute after a handshake grab the grab is still being
             * shown, as it should be: that one is not quiet, and is why
             * the device keeps a drill's mark up for 130 s. */
            if (p != PR_SCENARIO_HS_GRAB) {
                CHECK(!o.calm_finding, "%s after %s: quiet before the attack",
                      pr_scenario_name(both[b]), pr_scenario_name((pr_scenario_t)p));
            }
            CHECK(o.alarm_us, "%s after %s: still called (%s, %u)", pr_scenario_name(both[b]),
                  pr_scenario_name((pr_scenario_t)p), ph_band_name(o.last.band),
                  (unsigned)o.last.score);
            CHECK(o.alarm_us && cold.alarm_us &&
                  o.alarm_us - o.storm_us <= (cold.alarm_us - cold.storm_us) + 2000000ull,
                  "%s after %s: and about as soon (%u ms, %u ms cold)",
                  pr_scenario_name(both[b]), pr_scenario_name((pr_scenario_t)p),
                  (unsigned)((o.alarm_us - o.storm_us) / 1000ull),
                  (unsigned)((cold.alarm_us - cold.storm_us) / 1000ull));
        }
    }

    /* And the reason, stated on the frames: no drill disconnects, or opens
     * a handshake on, an address any drill beacons as protected. */
    static uint8_t prot[64][6];
    unsigned np = 0;
    for (unsigned p = 0; p < PR_SCENARIO_COUNT; p++) {
        pr_range_t r;
        pr_config_t c = cfg((pr_scenario_t)p, 750, 0);
        pr_range_init(&r, &c);
        pharos_event_t e;
        while (pr_range_next(&r, &e)) {
            if (e.type != PHAROS_EV_DOT11 || !(e.u.dot11.flags & PHAROS_DOT11_F_MFP_SEEN)) {
                continue;
            }
            bool known = false;
            for (unsigned i = 0; i < np; i++) {
                known = known || memcmp(prot[i], e.u.dot11.a3, 6) == 0;
            }
            if (!known && np < 64u) {
                memcpy(prot[np++], e.u.dot11.a3, 6);
            }
        }
    }
    CHECK(np >= 1u, "some drill does show a protected network (%u)", np);
    for (unsigned b = 0; b < 2; b++) {
        pr_range_t r;
        pr_config_t c = cfg(both[b], 750, 0);
        pr_range_init(&r, &c);
        pharos_event_t e;
        unsigned clash = 0, frames = 0;
        while (pr_range_next(&r, &e)) {
            frames++;
            for (unsigned i = 0; i < np; i++) {
                clash += memcmp(prot[i], e.u.dot11.a3, 6) == 0;
            }
        }
        CHECK(frames && clash == 0, "%s plays on networks of its own (%u of %u frames on a "
              "protected one)", pr_scenario_name(both[b]), clash, frames);
    }
}

/* A DRILL FOR ONE DETECTOR IS HEARD BY ALL OF THEM.
 *
 * The proven forgery is Watch's drill, and Harvest hears every frame of it.
 * Its clients came back and then said nothing, which is the one thing
 * Harvest is built to notice about a join: three of them, "something keeps
 * joining this network and never using it", SUSPECTED - held for two
 * minutes after a drill whose mark comes off after twenty-five seconds.
 * Found on the board once the stampede was really played. */
static void range_proven_clients_use_the_network(void)
{
    for (unsigned full = 0; full < 2; full++) {
        hs_run_t o;
        hs_play(PR_SCENARIO_DEAUTH_PROVEN, 7, full != 0, &o);
        CHECK(o.most_unused == 0, "%s: nobody is billed for joining and never using it (%u)",
              full ? "camped" : "hopping", (unsigned)o.most_unused);
        CHECK(!o.alarm_us, "%s: and Harvest does not call a disconnect storm a harvest",
              full ? "camped" : "hopping");
        CHECK(o.last.band < PH_BAND_SUSPECTED, "%s: nor is left holding a suspicion (%s, %u)",
              full ? "camped" : "hopping", ph_band_name(o.last.band), (unsigned)o.last.score);
    }
}

/* How long the device keeps a Harvest drill's findings marked as the
 * drill's after its last frame: drill_tail_us() in ui/ui_drill.inc. The
 * engine must have let go of everything by then, or a drill's finding
 * outlives its mark and is shown as the room's. */
#define HS_DRILL_TAIL_US 130000000ull

void test_range_hs_grab(void)
{
    banner("range: the handshake grab counts overheard and is called on the watch's turn");
    hs_run_t o;

    hs_drills_follow_any_other();
    range_proven_clients_use_the_network();

    hs_play(PR_SCENARIO_HS_GRAB, 0xBEEF, true, &o);
    CHECK(!o.calm_finding, "three clients using a network are not an attack");
    CHECK(o.alarm_us, "with the channel to itself it is called");
    CHECK((o.at_alarm.families & PH_FAM_FORCED) && (o.at_alarm.families & PH_FAM_BREADTH),
          "as forced cycles across several victims (families %02x)", o.at_alarm.families);
    CHECK_EQ(o.at_alarm.victims, PR_HS_GRAB_VICTIMS);
    CHECK(o.most_unused == 0 && o.most_orphans == 0,
          "and nothing else, start to finish: the victims are real clients, back on "
          "the network (%u, %u)", (unsigned)o.most_unused, (unsigned)o.most_orphans);
    CHECK(o.alarm_us - o.storm_us <= 8000000ull, "inside eight seconds (%u ms)",
          (unsigned)((o.alarm_us - o.storm_us) / 1000ull));

    /* The victims know the passphrase, so every handshake they run is a
     * whole one. A drill that stopped at message 2 would be rehearsing a
     * join that fails, which is a different thing and reads differently. */
    {
        pr_range_t r;
        pr_config_t c = cfg(PR_SCENARIO_HS_GRAB, 1000, 0);
        c.seed = 0xBEEF;
        pr_range_init(&r, &c);
        pharos_event_t ev;
        unsigned msg[5] = { 0 }, knocked = 0;
        while (pr_range_next(&r, &ev)) {
            if (ev.u.dot11.type == PHAROS_FT_DATA && ev.u.dot11.eapol <= 4u) {
                msg[ev.u.dot11.eapol]++;
            }
            if (ev.u.dot11.type == PHAROS_FT_MGMT && ev.u.dot11.subtype == PHAROS_ST_DEAUTH) {
                knocked++;
            }
        }
        CHECK_EQ(knocked, PR_HS_GRAB_CYCLES);
        CHECK(msg[1] == PR_HS_GRAB_CYCLES && msg[2] == PR_HS_GRAB_CYCLES &&
              msg[3] == PR_HS_GRAB_CYCLES && msg[4] == PR_HS_GRAB_CYCLES,
              "every cycle is a whole handshake (%u %u %u %u)", msg[1], msg[2], msg[3], msg[4]);
    }

    unsigned worst_ask = 0, worst_call = 0;
    for (uint32_t seed = 1; seed <= 12u; seed++) {
        hs_play(PR_SCENARIO_HS_GRAB, seed * 2654435761u, false, &o);
        CHECK(!o.calm_finding, "quiet before the attack");
        CHECK(o.best_overheard == PH_BAND_SUSPECTED,
              "overheard, the cycles count - as far as hopping allows (%s)",
              ph_band_name((ph_band_t)o.best_overheard));
        CHECK(!o.alarm_overheard, "which is not as far as the alarm");
        CHECK(!o.absence_overheard, "and no silence was billed by a receiver that hopped");
        CHECK(o.ask_us && o.turn_us, "it asks for the radio and is given it");
        CHECK(o.alarm_us > o.turn_us, "the alarm comes on its own turn");
        const unsigned ask_ms = (unsigned)((o.ask_us - o.storm_us) / 1000ull);
        const unsigned call_ms = (unsigned)((o.alarm_us - o.turn_us) / 1000ull);
        worst_ask = ask_ms > worst_ask ? ask_ms : worst_ask;
        worst_call = call_ms > worst_call ? call_ms : worst_call;
        CHECK(o.asked_until_us <= o.end_us + PH_LIVE_US + 1000000ull,
              "it stops asking once the attack has stopped");
        CHECK(o.quiet_us && o.quiet_us - o.end_us <= HS_DRILL_TAIL_US,
              "and the finding is gone inside the drill's tail (%u s)",
              (unsigned)((o.quiet_us - o.end_us) / 1000000ull));
        CHECK(o.last.band == PH_BAND_QUIET && o.last.forced_cycles == 0,
              "leaving nothing behind (%s)", ph_band_name(o.last.band));
    }
    CHECK(worst_ask <= 8000u, "every drill asks inside eight seconds (%u ms)", worst_ask);
    CHECK(worst_call <= 6000u, "and is called inside six of its turn (%u ms)", worst_call);
}

void test_range_pmkid(void)
{
    banner("range: the PMKID harvest is a lead overheard and a verdict only once listened to");
    hs_run_t o;

    hs_play(PR_SCENARIO_PMKID, 0xBEEF, true, &o);
    CHECK(!o.calm_finding, "four networks beaconing are not an attack");
    CHECK(o.alarm_us, "with the channel to itself it is called");
    CHECK((o.at_alarm.families & PH_FAM_PMKID) && (o.at_alarm.families & PH_FAM_REACH),
          "as unanswered PMKIDs from one radio shopping (families %02x)",
          o.at_alarm.families);
    CHECK_EQ(o.at_alarm.forced_cycles, 0);
    CHECK(o.last.band == PH_BAND_QUIET, "and it ends (%s)", ph_band_name(o.last.band));

    unsigned worst_lead = 0, worst_call = 0;
    for (uint32_t seed = 1; seed <= 12u; seed++) {
        hs_play(PR_SCENARIO_PMKID, seed * 2654435761u, false, &o);
        CHECK(!o.calm_finding, "quiet before the attack");
        CHECK(!o.absence_overheard, "hopping, no missing answer is billed");
        CHECK(o.best_overheard < PH_BAND_SUSPECTED, "so overheard it is not a finding (%s)",
              ph_band_name((ph_band_t)o.best_overheard));
        CHECK(o.lead && o.ask_us, "it is a lead, and the lead asks for the radio");
        CHECK(!o.misnamed, "and at no point is it described as a captured handshake");
        CHECK(o.alarm_us > o.turn_us && o.turn_us, "the verdict comes on the turn it asked for");
        CHECK((o.at_alarm.families & (PH_FAM_PMKID | PH_FAM_TOUCH_GO)) &&
                  o.at_alarm.pmkid_orphans + o.at_alarm.touch_and_go >= 2u,
              "from what it stayed to not hear (%u unanswered, %u joins unused)",
              (unsigned)o.at_alarm.pmkid_orphans, (unsigned)o.at_alarm.touch_and_go);
        const unsigned lead_ms = (unsigned)((o.ask_us - o.storm_us) / 1000ull);
        const unsigned call_ms = (unsigned)((o.alarm_us - o.turn_us) / 1000ull);
        worst_lead = lead_ms > worst_lead ? lead_ms : worst_lead;
        worst_call = call_ms > worst_call ? call_ms : worst_call;
        CHECK(o.quiet_us && o.quiet_us - o.end_us <= HS_DRILL_TAIL_US,
              "and the finding is gone inside the drill's tail (%u s)",
              (unsigned)((o.quiet_us - o.end_us) / 1000000ull));
        CHECK(o.last.band == PH_BAND_QUIET, "leaving nothing behind (%s)",
              ph_band_name(o.last.band));
    }
    CHECK(worst_lead <= 4000u, "every drill has its lead inside four seconds (%u ms)",
          worst_lead);
    CHECK(worst_call <= 8000u, "and its verdict inside eight of the turn (%u ms)", worst_call);
}

void test_range_vocabulary(void)
{
    banner("range: every scenario is named and teaches something");
    for (int s = 0; s < PR_SCENARIO_COUNT; s++) {
        const char *nm = pr_scenario_name((pr_scenario_t)s);
        const char *te = pr_scenario_teaches((pr_scenario_t)s);
        CHECK(nm && *nm, "scenario %d named", s);
        CHECK(te && *te, "scenario %d teaches something", s);
        const pr_beat_t *beats = NULL;
        const unsigned nb = pr_range_beats((pr_scenario_t)s, &beats);
        CHECK(beats != NULL, "scenario %d has narration", s);
        for (unsigned i = 0; i < nb; i++) {
            CHECK(beats[i].text && *beats[i].text, "beat text present");
        }
    }
}

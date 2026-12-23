/* The fan-out: every armed detector hears every frame of the classes it asked
 * for, whichever lens holds the radio - once each, and never a class it did
 * not ask for. Plus the listener table's arm-once rule. */
#include <string.h>

#include "pharos_fan.h"
#include "pharos_lens.h"
#include "pharos_watch.h"
#include "test_support.h"

static unsigned s_a_events, s_w_events, s_x_events, s_w_arms, s_bad_arms;
static pw_engine_t s_w_engine;

static void a_event(const pharos_event_t *ev) { (void)ev; s_a_events++; }
static void x_event(const pharos_event_t *ev) { (void)ev; s_x_events++; }
static void w_event(const pharos_event_t *ev)
{
    s_w_events++;
    if (ev->type == PHAROS_EV_DOT11) {
        pw_observe(&s_w_engine, &ev->u.dot11, ev->t_us);
    }
}
static bool w_arm(void) { s_w_arms++; pw_reset(&s_w_engine); return true; }
static bool bad_arm(void) { s_bad_arms++; return false; }

static const pharos_lens_t k_a = { .id = "t.active", .name = "A", .on_event = a_event };
static const pharos_lens_t k_w = { .id = "t.watch", .name = "W", .on_event = w_event,
                                   .wants = PHAROS_WANT_MGMT_ALL, .on_arm = w_arm };
static const pharos_lens_t k_x = { .id = "t.ble", .name = "X", .on_event = x_event,
                                   .wants = PHAROS_WANT_BLE | PHAROS_WANT_EAPOL };
static const pharos_lens_t k_deaf = { .id = "t.deaf", .name = "D", .on_event = a_event };
static const pharos_lens_t k_bad = { .id = "t.bad", .name = "B", .on_event = a_event,
                                     .wants = PHAROS_WANT_BEACON, .on_arm = bad_arm };
static const pharos_lens_t k_mute = { .id = "t.mute", .name = "M",
                                      .wants = PHAROS_WANT_BEACON };

/* Two lenses that are two faces of one table: the same handler. */
static const pharos_lens_t k_w2 = { .id = "t.watch.face", .name = "W2", .on_event = w_event };

static pharos_event_t dot11(uint8_t type, uint8_t subtype)
{
    pharos_event_t ev;
    memset(&ev, 0, sizeof ev);
    ev.type = PHAROS_EV_DOT11;
    ev.u.dot11.type = type;
    ev.u.dot11.subtype = subtype;
    return ev;
}

static void test_fan_classes(void)
{
    banner("fan: every event has one class");
    pharos_event_t ev = dot11(PHAROS_FT_MGMT, PHAROS_ST_BEACON);
    CHECK_EQ(pharos_fan_class(&ev), PHAROS_WANT_BEACON);
    ev = dot11(PHAROS_FT_MGMT, PHAROS_ST_PROBE_RESP);
    CHECK_EQ(pharos_fan_class(&ev), PHAROS_WANT_BEACON);
    ev = dot11(PHAROS_FT_MGMT, PHAROS_ST_PROBE_REQ);
    CHECK_EQ(pharos_fan_class(&ev), PHAROS_WANT_PROBE);
    ev = dot11(PHAROS_FT_MGMT, PHAROS_ST_AUTH);
    CHECK_EQ(pharos_fan_class(&ev), PHAROS_WANT_JOIN);
    ev = dot11(PHAROS_FT_MGMT, PHAROS_ST_ASSOC_REQ);
    CHECK_EQ(pharos_fan_class(&ev), PHAROS_WANT_JOIN);
    ev = dot11(PHAROS_FT_MGMT, PHAROS_ST_REASSOC_REQ);
    CHECK_EQ(pharos_fan_class(&ev), PHAROS_WANT_JOIN);
    ev = dot11(PHAROS_FT_MGMT, PHAROS_ST_DEAUTH);
    CHECK_EQ(pharos_fan_class(&ev), PHAROS_WANT_DISC);
    ev = dot11(PHAROS_FT_MGMT, PHAROS_ST_DISASSOC);
    CHECK_EQ(pharos_fan_class(&ev), PHAROS_WANT_DISC);
    ev = dot11(PHAROS_FT_MGMT, 0x0D); /* action */
    CHECK_EQ(pharos_fan_class(&ev), PHAROS_WANT_MGMT);
    ev = dot11(PHAROS_FT_CTRL, 0x0B);
    CHECK_EQ(pharos_fan_class(&ev), PHAROS_WANT_CTRL);
    ev = dot11(PHAROS_FT_DATA, 0);
    CHECK_EQ(pharos_fan_class(&ev), PHAROS_WANT_DATA);
    ev.u.dot11.eapol = 1;
    CHECK_EQ(pharos_fan_class(&ev), PHAROS_WANT_DATA | PHAROS_WANT_EAPOL);
    memset(&ev, 0, sizeof ev);
    ev.type = PHAROS_EV_BLE_ADV;
    CHECK_EQ(pharos_fan_class(&ev), PHAROS_WANT_BLE);
    ev.type = PHAROS_EV_DWELL;
    CHECK_EQ(pharos_fan_class(&ev), PHAROS_WANT_DWELL);
    ev.type = PHAROS_EV_WPS;
    CHECK_EQ(pharos_fan_class(&ev), PHAROS_WANT_WPS);
    ev.type = PHAROS_EV_MOTION;
    CHECK_EQ(pharos_fan_class(&ev), 0);
    CHECK_EQ(pharos_fan_class(NULL), 0);
    /* Every management class is inside MGMT_ALL, and nothing else is. */
    CHECK((PHAROS_WANT_MGMT_ALL & PHAROS_WANT_DISC) && (PHAROS_WANT_MGMT_ALL & PHAROS_WANT_BEACON),
          "MGMT_ALL covers the management classes");
    CHECK(!(PHAROS_WANT_MGMT_ALL & (PHAROS_WANT_DATA | PHAROS_WANT_BLE | PHAROS_WANT_DWELL)),
          "and only those");
}

static void test_fan_registry(void)
{
    banner("fan: the listener table arms once and refuses what cannot listen");
    pharos_lens_reset_for_test();
    s_w_arms = s_bad_arms = 0;
    CHECK(pharos_lens_listen(&k_w, true), "a lens with wants and on_event listens");
    CHECK(pharos_lens_is_listening(&k_w), "and is listed");
    CHECK(pharos_lens_listen(&k_w, true), "asking twice is fine");
    CHECK(pharos_lens_listen(&k_w, false), "it can stop");
    CHECK(!pharos_lens_is_listening(&k_w), "and is unlisted");
    CHECK(pharos_lens_listen(&k_w, true), "and start again");
    CHECK_EQ(s_w_arms, 1);
    CHECK(!pharos_lens_listen(&k_deaf, true), "no wants: refused");
    CHECK(!pharos_lens_listen(&k_mute, true), "no on_event: refused");
    CHECK(!pharos_lens_listen(&k_bad, true), "a failing arm: refused");
    CHECK(!pharos_lens_is_listening(&k_bad), "and not listed");
    CHECK(!pharos_lens_listen(NULL, true), "NULL: refused");
    CHECK_EQ(pharos_lens_listeners(NULL, PHAROS_LISTEN_MAX), 1);

    /* The table is bounded. */
    pharos_lens_reset_for_test();
    static pharos_lens_t many[PHAROS_LISTEN_MAX + 1];
    unsigned taken = 0;
    for (unsigned i = 0; i < PHAROS_LISTEN_MAX + 1u; i++) {
        many[i] = k_x;
        if (pharos_lens_listen(&many[i], true)) {
            taken++;
        }
    }
    CHECK_EQ(taken, PHAROS_LISTEN_MAX);
    pharos_lens_reset_for_test();
    CHECK_EQ(pharos_lens_listeners(NULL, PHAROS_LISTEN_MAX), 0);
}

static void test_fan_delivery(void)
{
    banner("fan: the active lens, then everyone who asked - once each");
    pharos_lens_reset_for_test();
    s_a_events = s_w_events = s_x_events = 0;
    pharos_lens_listen(&k_w, true);
    pharos_lens_listen(&k_x, true);
    pharos_fan_stats_t st;
    memset(&st, 0, sizeof st);

    pharos_event_t ev = dot11(PHAROS_FT_MGMT, PHAROS_ST_BEACON);
    pharos_fan_deliver(&ev, &k_a, &st);
    CHECK(s_a_events == 1 && s_w_events == 1 && s_x_events == 0, "a beacon: active and Watch");

    memset(&ev, 0, sizeof ev);
    ev.type = PHAROS_EV_DWELL;
    pharos_fan_deliver(&ev, &k_a, &st);
    CHECK(s_a_events == 2 && s_w_events == 1, "a dwell summary is the active lens' alone");

    memset(&ev, 0, sizeof ev);
    ev.type = PHAROS_EV_BLE_ADV;
    pharos_fan_deliver(&ev, &k_a, &st);
    CHECK(s_a_events == 3 && s_w_events == 1 && s_x_events == 1, "a BLE advert: active and X");

    ev = dot11(PHAROS_FT_DATA, 0);
    pharos_fan_deliver(&ev, &k_a, &st);
    CHECK(s_w_events == 1 && s_x_events == 1, "plain data: nobody overhears");
    ev.u.dot11.eapol = 2;
    pharos_fan_deliver(&ev, &k_a, &st);
    CHECK(s_x_events == 2, "a handshake message reaches the lens that asked for EAPOL");

    /* The active lens is itself a listener: one delivery, not two. */
    ev = dot11(PHAROS_FT_MGMT, PHAROS_ST_DEAUTH);
    const unsigned before = s_w_events;
    pharos_fan_deliver(&ev, &k_w, &st);
    CHECK_EQ(s_w_events, before + 1u);

    /* No active lens (a screen with no radio): listeners still hear. */
    pharos_fan_deliver(&ev, NULL, &st);
    CHECK_EQ(s_w_events, before + 2u);
    CHECK(st.events == 6u, "six deliveries to an active lens (%u)", (unsigned)st.events);
    CHECK(st.overheard == 4u, "four overheard (%u)", (unsigned)st.overheard);
    pharos_fan_deliver(NULL, &k_a, &st); /* must not crash */
}

/* The point of it all: a Watch that is NOT holding the radio ends up with
 * the frames, so when its turn comes the evidence is already there. */
static void test_fan_watch_overhears(void)
{
    banner("fan: Watch hears a burst under another lens");
    pharos_lens_reset_for_test();
    s_w_arms = 0;
    pharos_lens_listen(&k_w, true);
    static const uint8_t AP[6] = { 0x50, 0xee, 0x32, 0xac, 0x01, 0x7f };
    static const uint8_t OTHER[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
    static const uint8_t BC[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
    const uint64_t t0 = 900000000ull;
    uint16_t seq = 10;
    /* The victim's beacons, saying management frames must be protected,
     * interleaved with a neighbour's. */
    for (int i = 0; i < 12; i++) {
        pharos_event_t ev = dot11(PHAROS_FT_MGMT, PHAROS_ST_BEACON);
        ev.t_us = t0 + (uint64_t)i * 100000ull;
        memcpy(ev.u.dot11.a1, BC, 6);
        memcpy(ev.u.dot11.a2, (i & 1) ? OTHER : AP, 6);
        memcpy(ev.u.dot11.a3, (i & 1) ? OTHER : AP, 6);
        ev.u.dot11.rssi = -52; ev.u.dot11.channel = 6; ev.u.dot11.ap_channel = 6;
        ev.u.dot11.seq = (uint16_t)((seq += 2) & 0x0FFF);
        ev.u.dot11.rsn_flags = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_MFP_REQUIRED |
                               PHAROS_RSN_F_MFP_CAPABLE | PHAROS_RSN_F_SAE;
        memcpy(ev.u.dot11.ssid, "Home", 4); ev.u.dot11.ssid_len = 4;
        pharos_fan_deliver(&ev, &k_a, NULL);
    }
    /* Twelve unprotected broadcast disconnects claiming to be that AP. */
    const uint64_t tb = t0 + 1300000ull;
    for (int i = 0; i < 12; i++) {
        pharos_event_t ev = dot11(PHAROS_FT_MGMT, PHAROS_ST_DEAUTH);
        ev.t_us = tb + (uint64_t)i * 20000ull;
        memcpy(ev.u.dot11.a1, BC, 6);
        memcpy(ev.u.dot11.a2, AP, 6);
        memcpy(ev.u.dot11.a3, AP, 6);
        ev.u.dot11.rssi = -40; ev.u.dot11.channel = 6;
        ev.u.dot11.reason_or_status = 7;
        ev.u.dot11.seq = (uint16_t)(3000 + i * 111);
        pharos_fan_deliver(&ev, &k_a, NULL);
    }
    pw_context_t ctx = { .dwell_permil = 1000, .bus_yield_permil = 1000, .window_ms = 4000 };
    pw_verdict_t v;
    pw_evaluate(&s_w_engine, tb + 400000ull, &ctx, &v);
    CHECK(v.observed == 12u, "all twelve reached Watch although A held the radio (%u)",
          (unsigned)v.observed);
    CHECK(v.forgery & PW_FORGE_MFP_PROOF, "and the contradiction is proved (forgery 0x%02x)",
          v.forgery);
    CHECK(strcmp(v.ssid, "Home") == 0, "the network is named: %s", v.ssid);
    CHECK(v.last_hostile_us == tb + 11ull * 20000ull, "and the last frame is dated");

    /* One roaming disconnect, genuine, is not an episode worth a hand-over. */
    pharos_lens_reset_for_test();
    pharos_lens_listen(&k_w, true);
    pw_reset(&s_w_engine);
    pharos_event_t one = dot11(PHAROS_FT_MGMT, PHAROS_ST_DEAUTH);
    one.t_us = t0;
    memcpy(one.u.dot11.a1, OTHER, 6);
    memcpy(one.u.dot11.a2, AP, 6);
    memcpy(one.u.dot11.a3, AP, 6);
    one.u.dot11.rssi = -52; one.u.dot11.channel = 6; one.u.dot11.reason_or_status = 8;
    pharos_fan_deliver(&one, &k_a, NULL);
    ctx.dwell_permil = 77; ctx.window_ms = 2000;
    pw_evaluate(&s_w_engine, t0 + 100000ull, &ctx, &v);
    CHECK(v.band < PW_BAND_ELEVATED, "one disconnect stays below ELEVATED (band %d)", (int)v.band);
    pharos_lens_reset_for_test();
}

/* Census and Twin share one table and one on_event. With Twin listening
 * and Census holding the radio, a beacon used to be due to both - and both
 * are the same function writing the same record, so every count doubled. */
static void test_fan_one_handler_hears_once(void)
{
    banner("fan: two lenses sharing one handler hear each event once");
    pharos_lens_reset_for_test();
    s_a_events = s_w_events = s_x_events = 0;
    pharos_lens_listen(&k_w, true);
    pharos_fan_stats_t st;
    memset(&st, 0, sizeof st);
    pharos_event_t ev = dot11(PHAROS_FT_MGMT, PHAROS_ST_BEACON);

    /* The other face of the same table holds the radio. */
    pharos_fan_deliver(&ev, &k_w2, &st);
    CHECK_EQ(s_w_events, 1u);
    CHECK(st.events == 1u && st.overheard == 0u,
          "delivered to the active face, not overheard as well (%u/%u)",
          (unsigned)st.events, (unsigned)st.overheard);

    /* A lens with a different handler holds the radio: the listener hears. */
    pharos_fan_deliver(&ev, &k_a, &st);
    CHECK_EQ(s_w_events, 2u);
    CHECK_EQ(s_a_events, 1u);

    /* Nobody holds the radio: the listener still hears, once. */
    pharos_fan_deliver(&ev, NULL, &st);
    CHECK_EQ(s_w_events, 3u);
}

/* A LENS THAT CANNOT HEAR HAS NO OPINION.
 *
 * The face a lens paints when its receiver would not restart reached the
 * ring as an elevated state - a finding - and a finding is what the front
 * page calls an attack. It must carry no score, no hostile-frame time and no
 * request for the radio, and it must say so in a field the ring can read. */
static void test_fan_radio_down_is_not_a_finding(void)
{
    banner("lens: a dead receiver is the device's state, not an attack");
    struct pharos_lens_display d;
    memset(&d, 0, sizeof(d));
    /* What a detector had on its face a moment before. */
    d.score = 77;
    d.has_score = true;
    d.hostile_us = 123456789ull;
    d.hold = true;
    pharos_lens_radio_down(&d);
    CHECK(d.deaf, "the face says it is not a reading");
    CHECK(!d.has_score, "no score");
    CHECK_EQ(d.score, 0);
    CHECK_EQ((long)d.hostile_us, 0);
    CHECK(!d.hold, "a deaf lens does not ask for the radio");
    CHECK(strcmp(d.band, "RADIO DOWN") == 0, "band: %s", d.band);
    CHECK_BAND_WORD(d.band);
    /* The honest twin: an ordinary reading is not deaf. */
    struct pharos_lens_display q;
    memset(&q, 0, sizeof(q));
    CHECK(!q.deaf, "a reading is a reading");
    pharos_lens_radio_down(NULL); /* and nothing to fill is not a crash */
}

void test_fan(void)
{
    test_fan_radio_down_is_not_a_finding();
    test_fan_one_handler_hears_once();
    test_fan_classes();
    test_fan_registry();
    test_fan_delivery();
    test_fan_watch_overhears();
}

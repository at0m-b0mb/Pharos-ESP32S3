/* Pharos host tests - Watch and the frame parser against the air as tools
 * and ordinary devices actually use it.
 *
 * test_watch.c models every disconnect as "access point to client", with
 * address 3 equal to the transmitter. That is one of the frames on the air
 * and not the only one: a station that leaves says so itself (address 1 and
 * address 3 are its access point), and the deauthentication tools in common
 * use send both directions, interleaved. Everything here builds frames with
 * all three addresses given, the way the radio hands them over.
 *
 * Each section has the attack and the nearest innocent thing beside it.
 */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "pharos_dot11.h"
#include "pharos_watch.h"
#include "test_support.h"

#define FW_T0        100000000ull /* 100 s, clear of the slot epoch */
#define FW_BEACON_US 102400ull    /* the beacon interval nearly every AP uses */

static const uint8_t FW_BCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

static void fw_mac(uint8_t m[6], uint8_t kind, uint8_t tag)
{
    m[0] = 0x02; m[1] = kind; m[2] = 0x5A; m[3] = 0x00; m[4] = 0x00; m[5] = tag;
}

static pharos_ev_dot11_t fw_mgmt(uint8_t subtype, const uint8_t *a1,
                                 const uint8_t *a2, const uint8_t *a3,
                                 uint16_t seq, uint16_t reason, int8_t rssi,
                                 uint8_t flags)
{
    pharos_ev_dot11_t f;
    memset(&f, 0, sizeof(f));
    f.type = PHAROS_FT_MGMT;
    f.subtype = subtype;
    memcpy(f.a1, a1, 6);
    memcpy(f.a2, a2, 6);
    memcpy(f.a3, a3, 6);
    f.seq = (uint16_t)(seq & 0x0FFFu);
    f.reason_or_status = reason;
    f.rssi = rssi;
    f.channel = 6;
    f.flags = flags;
    if (memcmp(a1, FW_BCAST, 6) == 0) {
        f.flags |= PHAROS_DOT11_F_BROADCAST;
    }
    return f;
}

/* An access point that keeps its own schedule: a beacon every 102.4 ms from
 * one counter, whatever else is going on around it. */
typedef struct {
    pw_engine_t *e;
    uint8_t bssid[6];
    uint16_t seq;     /* where its counter is now                */
    uint16_t step;    /* how far it moves between beacons        */
    int8_t rssi;
    uint8_t rsn;
    uint64_t next_us; /* when the next beacon is due             */
    bool silent;      /* true: it is there, but never heard      */
} fw_ap_t;

static fw_ap_t fw_ap(pw_engine_t *e, uint8_t tag, int8_t rssi, uint8_t rsn,
                     uint16_t step, uint64_t t0)
{
    fw_ap_t a;
    memset(&a, 0, sizeof(a));
    a.e = e;
    fw_mac(a.bssid, 0xA0, tag);
    a.seq = 1000;
    a.step = step ? step : 1;
    a.rssi = rssi;
    a.rsn = rsn;
    a.next_us = t0;
    return a;
}

/* Send every beacon that is due up to and including `t_us`. */
static void fw_air(fw_ap_t *a, uint64_t t_us)
{
    while (a->next_us <= t_us) {
        a->seq = (uint16_t)((a->seq + a->step) & 0x0FFFu);
        if (!a->silent) {
            pharos_ev_dot11_t b = fw_mgmt(PHAROS_ST_BEACON, FW_BCAST, a->bssid,
                                          a->bssid, a->seq, 0, a->rssi, 0);
            b.rsn_flags = a->rsn;
            b.ap_channel = 6;
            memcpy(b.ssid, "fixnet", 6);
            b.ssid_len = 6;
            pw_observe(a->e, &b, a->next_us);
        }
        a->next_us += FW_BEACON_US;
    }
}

/* A frame the access point really sent: the next number on its counter. */
static uint16_t fw_own_seq(fw_ap_t *a)
{
    a->seq = (uint16_t)((a->seq + 1) & 0x0FFFu);
    return a->seq;
}

/* A client coming back: authentication, the answer, association request. */
static void fw_rejoin(fw_ap_t *a, const uint8_t *sta, uint64_t t_us)
{
    pharos_ev_dot11_t q = fw_mgmt(PHAROS_ST_AUTH, a->bssid, sta, a->bssid, 20,
                                  0, -55, 0);
    pharos_ev_dot11_t r = fw_mgmt(PHAROS_ST_AUTH, sta, a->bssid, a->bssid,
                                  (uint16_t)(a->seq + 1), 0, a->rssi, 0);
    pharos_ev_dot11_t s = fw_mgmt(PHAROS_ST_ASSOC_REQ, a->bssid, sta, a->bssid,
                                  21, 0, -55, 0);
    pw_observe(a->e, &q, t_us);
    pw_observe(a->e, &r, t_us + 2000ull);
    pw_observe(a->e, &s, t_us + 4000ull);
}

static pw_context_t fw_ctx(uint16_t dwell)
{
    pw_context_t c;
    c.dwell_permil = dwell;
    c.bus_yield_permil = 1000;
    c.window_ms = 15000;
    return c;
}

/* ---- the directed flood, as the tools send it ------------------------ */

typedef enum {
    FW_ONE_WAY,        /* every frame access point to client              */
    FW_PAIRS_STA_LAST, /* alternating, to the client first (aireplay-ng)  */
    FW_PAIRS_AP_LAST,  /* the same, heard one frame out of step           */
    FW_SIX_STEP,       /* two to the client, four back, half of those
                        * naming the CLIENT as the network (mdk4)         */
} fw_flood_t;

/* Three rounds of 128 forged frames 2 ms apart against one client of one
 * network, numbered from the injector's own counter and heard well above
 * the access point's level. The access point beacons throughout. */
static void fw_directed_flood(fw_flood_t how, uint16_t dwell, bool rejoin,
                              bool ap_heard, pw_verdict_t *v, uint8_t ap_out[6])
{
    static pw_engine_t e;
    pw_reset(&e);
    fw_ap_t ap = fw_ap(&e, 0x01, -62, PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK,
                       3, FW_T0);
    ap.silent = !ap_heard;
    uint8_t sta[6];
    fw_mac(sta, 0xC1, 0x11);
    if (ap_out) {
        memcpy(ap_out, ap.bssid, 6);
    }

    /* Something has to open the window three seconds before the flood even
     * when the access point is never heard: one passing probe response from
     * an unrelated network does. */
    {
        uint8_t other[6];
        fw_mac(other, 0xA0, 0x7E);
        pharos_ev_dot11_t p = fw_mgmt(PHAROS_ST_PROBE_RESP, sta, other, other,
                                      5, 0, -80, 0);
        pw_observe(&e, &p, FW_T0);
    }
    fw_air(&ap, FW_T0 + 3000000ull);

    uint16_t tool_seq = 0;
    uint64_t t = FW_T0 + 3200000ull;
    for (int r = 0; r < 3; r++) {
        for (int i = 0; i < 128; i++, t += 2000ull) {
            fw_air(&ap, t);
            pharos_ev_dot11_t d;
            if (how == FW_SIX_STEP) {
                const int st = i % 6;
                const uint8_t sub = (st & 1) ? PHAROS_ST_DISASSOC
                                             : PHAROS_ST_DEAUTH;
                d = (st < 2) ? fw_mgmt(sub, sta, ap.bssid, ap.bssid, tool_seq, 7, -40, 0)
                  : (st < 4) ? fw_mgmt(sub, ap.bssid, sta, ap.bssid, tool_seq, 7, -40, 0)
                             : fw_mgmt(sub, ap.bssid, sta, sta, tool_seq, 7, -40, 0);
            } else {
                const bool from_ap =
                    how == FW_ONE_WAY ? true
                    : how == FW_PAIRS_STA_LAST ? (i % 2 == 0) : (i % 2 == 1);
                d = from_ap ? fw_mgmt(PHAROS_ST_DEAUTH, sta, ap.bssid, ap.bssid,
                                      tool_seq, 7, -40, 0)
                            : fw_mgmt(PHAROS_ST_DEAUTH, ap.bssid, sta, ap.bssid,
                                      tool_seq, 7, -40, 0);
            }
            tool_seq = (uint16_t)((tool_seq + 1) & 0x0FFFu);
            pw_observe(&e, &d, t);
        }
        t += 450000ull;
    }
    if (rejoin) {
        t += 1500000ull;
        fw_air(&ap, t);
        fw_rejoin(&ap, sta, t);
    }
    const uint64_t now = t + 1000000ull;
    fw_air(&ap, now);
    const pw_context_t c = fw_ctx(dwell);
    pw_evaluate(&e, now, &c, v);
}

static void test_fix_two_way_flood(void)
{
    banner("watch: a flood sent both ways is still one flood at one client");
    pw_verdict_t one, sta_last, ap_last, six;
    uint8_t ap[6];

    fw_directed_flood(FW_ONE_WAY, 1000, true, true, &one, ap);
    fw_directed_flood(FW_PAIRS_STA_LAST, 1000, true, true, &sta_last, NULL);
    fw_directed_flood(FW_PAIRS_AP_LAST, 1000, true, true, &ap_last, NULL);
    fw_directed_flood(FW_SIX_STEP, 1000, true, true, &six, NULL);

    CHECK_EQ(one.band, PW_BAND_LIKELY);

    /* The burst: the destination changes on every frame, the two radios
     * being talked about do not. */
    CHECK(sta_last.max_burst >= 16, "alternating pairs are one run (got %u)",
          sta_last.max_burst);
    CHECK(six.max_burst >= 16, "and so is the six-step cycle (got %u)",
          six.max_burst);
    CHECK(sta_last.families & PW_FAM_SHAPE, "so the shape family speaks");

    /* The forgery: half the frames carry the client's address, and the
     * access point's own row is where its counter and its level are. */
    CHECK(sta_last.forgery & PW_FORGE_SEQ_ORDER,
          "the injector's counter is read against the access point's "
          "(forgery=0x%02x violations=%u)", sta_last.forgery,
          sta_last.seq_violations);
    CHECK(sta_last.forgery & PW_FORGE_RSSI_SPLIT, "and its level against the beacons'");
    CHECK(sta_last.notes & PW_NOTE_HARD, "which is hard evidence");
    CHECK(!(sta_last.forgery & PW_FORGE_GHOST),
          "the client it names is not an access point that failed to beacon");
    CHECK_EQ(sta_last.band, PW_BAND_LIKELY);
    CHECK(sta_last.score >= one.score,
          "sending both ways does not earn a lower grade than one way "
          "(%u vs %u)", sta_last.score, one.score);
    CHECK(strcmp(sta_last.ssid, "fixnet") == 0, "the network is named");
    CHECK(memcmp(sta_last.src, ap, 6) == 0,
          "and it is the network's address that is reported as worn");

    /* Which direction happened to be heard last must not change the answer:
     * on real air the two counts trade places as frames drop. */
    CHECK_EQ(ap_last.forgery, sta_last.forgery);
    CHECK_EQ(ap_last.band, sta_last.band);
    CHECK(memcmp(ap_last.src, sta_last.src, 6) == 0, "the same network both times");

    CHECK(six.forgery & PW_FORGE_SEQ_ORDER, "six-step: counter (0x%02x)", six.forgery);
    CHECK(six.notes & PW_NOTE_HARD, "six-step: hard evidence");
    CHECK_EQ(six.band, PW_BAND_LIKELY);

    /* Not heard coming back: still the same forgery, still a flood. */
    pw_verdict_t gone;
    fw_directed_flood(FW_PAIRS_STA_LAST, 1000, false, true, &gone, NULL);
    CHECK(gone.forgery & PW_FORGE_SEQ_ORDER, "no rejoin: the counter still tells");
    CHECK_EQ(gone.band, PW_BAND_LIKELY);

    /* Hopping: a counter that runs backwards does not depend on dwell. */
    pw_verdict_t hop, hop_six;
    fw_directed_flood(FW_PAIRS_STA_LAST, 77, true, true, &hop, NULL);
    fw_directed_flood(FW_SIX_STEP, 77, true, true, &hop_six, NULL);
    CHECK(hop.notes & PW_NOTE_HARD, "hopping: the proof is still a proof");
    CHECK_EQ(hop.ceiling, PW_CEILING_HARD_EVIDENCE);
    CHECK_EQ(hop.band, PW_BAND_LIKELY);
    CHECK(hop_six.notes & PW_NOTE_HARD, "hopping, six-step: the same");
    CHECK_EQ(hop_six.band, PW_BAND_LIKELY);

    /* The access point never heard at all: whichever direction leads, it is
     * the address claiming to be a network that never beaconed. */
    pw_verdict_t dark_a, dark_b;
    fw_directed_flood(FW_PAIRS_STA_LAST, 1000, true, false, &dark_a, NULL);
    fw_directed_flood(FW_PAIRS_AP_LAST, 1000, true, false, &dark_b, NULL);
    CHECK(dark_a.forgery & PW_FORGE_GHOST, "unheard network, client last: ghost");
    CHECK_EQ(dark_a.forgery, dark_b.forgery);
    CHECK_EQ(dark_a.score, dark_b.score);
}

/* THE INNOCENT NEIGHBOUR OF THE TWO-WAY FLOOD. A client says goodbye and its
 * access point answers with a disconnect of its own, each retried to the
 * limit because the other end has already gone: both directions, the same
 * two radios, a few milliseconds apart. Then the client comes back. Nothing
 * in it is forged, and it is two runs of four, not one of eight. */
static void fw_goodbye_and_answer(uint16_t dwell, pw_verdict_t *v)
{
    static pw_engine_t e;
    pw_reset(&e);
    fw_ap_t ap = fw_ap(&e, 0x02, -55, PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK,
                       2, FW_T0);
    uint8_t sta[6];
    fw_mac(sta, 0xC1, 0x21);
    fw_air(&ap, FW_T0 + 6000000ull);

    uint64_t t = FW_T0 + 6020000ull;
    for (int k = 0; k < 4; k++) { /* the goodbye, unacknowledged, retried */
        pharos_ev_dot11_t d = fw_mgmt(PHAROS_ST_DEAUTH, ap.bssid, sta, ap.bssid,
                                      700, 3, -58, k ? PHAROS_DOT11_F_RETRY : 0);
        pw_observe(&e, &d, t + (uint64_t)k * 1500ull);
    }
    t += 8000ull;
    const uint16_t own = fw_own_seq(&ap);
    for (int k = 0; k < 4; k++) { /* the answer, on the AP's own counter */
        pharos_ev_dot11_t d = fw_mgmt(PHAROS_ST_DEAUTH, sta, ap.bssid, ap.bssid,
                                      own, 2, ap.rssi, k ? PHAROS_DOT11_F_RETRY : 0);
        pw_observe(&e, &d, t + (uint64_t)k * 1500ull);
    }
    t += 1100000ull;
    fw_air(&ap, t);
    fw_rejoin(&ap, sta, t);
    fw_air(&ap, FW_T0 + 9000000ull);

    const pw_context_t c = fw_ctx(dwell);
    pw_evaluate(&e, FW_T0 + 9000000ull, &c, v);
}

static void test_fix_two_way_goodbye_is_not_a_flood(void)
{
    banner("watch: a goodbye and its answer are not a two-way flood");
    pw_verdict_t v;

    fw_goodbye_and_answer(1000, &v);
    CHECK_EQ(v.forgery, 0);
    CHECK(!(v.notes & PW_NOTE_HARD), "nothing proven, because nothing happened");
    CHECK_EQ(v.max_burst, 4);
    CHECK(!(v.families & PW_FAM_SHAPE), "two short runs are not a burst shape");
    CHECK(v.band <= PW_BAND_BACKGROUND, "housekeeping (got %s/%u)",
          pw_band_name(v.band), v.score);

    /* Hopping inflates the rate and nothing else here. */
    fw_goodbye_and_answer(77, &v);
    CHECK_EQ(v.max_burst, 4);
    CHECK(v.band <= PW_BAND_BACKGROUND, "hopping: still housekeeping (got %s/%u)",
          pw_band_name(v.band), v.score);
}

/* ---- a station that leaves is not a network that failed to beacon ----- */

/* `phones` devices each send one "leaving" disconnect to their access point
 * (address 1 and address 3 the access point, address 2 the phone), go
 * unacknowledged because they have already retuned, and come back about a
 * second later. */
static void fw_phones_leave(int phones, bool ap_heard, pw_verdict_t *v)
{
    static pw_engine_t e;
    pw_reset(&e);
    fw_ap_t ap = fw_ap(&e, 0x03, -55, PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK,
                       2, FW_T0);
    ap.silent = !ap_heard;
    {
        uint8_t other[6], who[6];
        fw_mac(other, 0xA0, 0x7E);
        fw_mac(who, 0xC1, 0x7F);
        pharos_ev_dot11_t p = fw_mgmt(PHAROS_ST_PROBE_RESP, who, other, other,
                                      5, 0, -80, 0);
        pw_observe(&e, &p, FW_T0);
    }
    fw_air(&ap, FW_T0 + 6100000ull);

    const uint64_t t = FW_T0 + 6200000ull;
    for (int p = 0; p < phones; p++) {
        uint8_t sta[6];
        fw_mac(sta, 0xC1, (uint8_t)(0x31 + p));
        for (int k = 0; k < 4; k++) {
            const uint64_t tk = t + (uint64_t)p * 90000ull + (uint64_t)k * 1500ull;
            fw_air(&ap, tk);
            pharos_ev_dot11_t d = fw_mgmt(PHAROS_ST_DEAUTH, ap.bssid, sta,
                                          ap.bssid, (uint16_t)(700 + p), 3, -58,
                                          k ? PHAROS_DOT11_F_RETRY : 0);
            pw_observe(&e, &d, tk);
        }
    }
    for (int p = 0; p < phones; p++) {
        uint8_t sta[6];
        fw_mac(sta, 0xC1, (uint8_t)(0x31 + p));
        const uint64_t tj = t + 1100000ull + (uint64_t)p * 150000ull;
        fw_air(&ap, tj);
        fw_rejoin(&ap, sta, tj);
    }
    fw_air(&ap, t + 4000000ull);
    const pw_context_t c = fw_ctx(1000);
    pw_evaluate(&e, t + 4000000ull, &c, v);
}

static void test_fix_leaving_station_is_not_a_ghost(void)
{
    banner("watch: a phone that says goodbye is not a forged access point");
    pw_verdict_t two, eight, dark;

    fw_phones_leave(2, true, &two);
    CHECK(!(two.forgery & PW_FORGE_GHOST), "two phones: nobody failed to beacon");
    CHECK(!(two.families & PW_FAM_FORGERY), "two phones: nothing was forged");
    CHECK(two.band <= PW_BAND_BACKGROUND, "two phones: housekeeping (got %s/%u)",
          pw_band_name(two.band), two.score);

    fw_phones_leave(8, true, &eight);
    CHECK_EQ(eight.forgery, 0);
    CHECK(!(eight.families & PW_FAM_FORGERY), "eight phones: nothing was forged");
    CHECK(eight.score < 70, "eight phones leaving is not the ring's ALARM (got %u)",
          eight.score);
    CHECK(eight.band < PW_BAND_SUSPICIOUS, "nor SUSPICIOUS (got %s/%u)",
          pw_band_name(eight.band), eight.score);

    /* And where the access point was never heard, the frame still says which
     * end is the station: address 3 names the receiver. */
    fw_phones_leave(8, false, &dark);
    CHECK(!(dark.forgery & PW_FORGE_GHOST),
          "a station is not a ghost because its access point was not heard");
    CHECK(!(dark.families & PW_FAM_FORGERY), "unheard AP: still nothing forged");
}

/* THE ATTACKS THAT MUST KEEP THE FINDING. A flood wearing an address that
 * has never beaconed, in the two shapes tools send it: as the access point
 * (address 3 the transmitter), and reversed with the made-up side still
 * named as the network. */
static void test_fix_ghost_still_caught(void)
{
    banner("watch: a transmitter posing as a network that never beaconed");
    const pw_context_t c = fw_ctx(1000);
    uint8_t ghost[6], sta[6];
    fw_mac(ghost, 0xA0, 0x66);
    fw_mac(sta, 0xC1, 0x41);

    {
        static pw_engine_t e;
        pw_reset(&e);
        for (int i = 0; i < 200; i++) {
            pharos_ev_dot11_t d = fw_mgmt(PHAROS_ST_DEAUTH, sta, ghost, ghost,
                                          (uint16_t)i, 7, -50, 0);
            pw_observe(&e, &d, FW_T0 + (uint64_t)i * 20000ull);
        }
        pw_verdict_t v;
        pw_evaluate(&e, FW_T0 + 4100000ull, &c, &v);
        CHECK(v.forgery & PW_FORGE_GHOST, "as an access point: ghost");
        CHECK(v.families & PW_FAM_FORGERY, "and the forgery family speaks");
    }
    {
        /* A real, heard access point on the receiving end; the sender names
         * ITSELF as the network. No station does that. */
        static pw_engine_t e;
        pw_reset(&e);
        fw_ap_t ap = fw_ap(&e, 0x04, -55,
                           PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK, 2, FW_T0);
        fw_air(&ap, FW_T0 + 2000000ull);
        for (int i = 0; i < 100; i++) {
            const uint64_t t = FW_T0 + 2000000ull + (uint64_t)i * 20000ull;
            fw_air(&ap, t);
            pharos_ev_dot11_t d = fw_mgmt(PHAROS_ST_DEAUTH, ap.bssid, sta, sta,
                                          (uint16_t)i, 1, -50, 0);
            pw_observe(&e, &d, t);
        }
        pw_verdict_t v;
        pw_evaluate(&e, FW_T0 + 4100000ull, &c, &v);
        CHECK(v.forgery & PW_FORGE_GHOST, "reversed, naming itself the network: ghost");
    }
}

/* ---- a retry keeps the number it was first sent with ------------------ */

/* One genuine disconnect from a healthy access point to a client that has
 * gone: `tries` transmissions `gap_us` apart, the first one `lead_us` before
 * a beacon is due. One counter, one level. */
static void fw_retry_train(uint16_t step, int tries, uint64_t gap_us,
                           uint64_t lead_us, uint16_t dwell, pw_verdict_t *v)
{
    static pw_engine_t e;
    pw_reset(&e);
    fw_ap_t ap = fw_ap(&e, 0x05, -55, PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK,
                       step, FW_T0);
    uint8_t sta[6];
    fw_mac(sta, 0xC1, 0x51);
    fw_air(&ap, FW_T0 + 5000000ull);

    const uint64_t t_first = ap.next_us - lead_us;
    const uint16_t seq = fw_own_seq(&ap);
    for (int k = 0; k < tries; k++) {
        const uint64_t tk = t_first + (uint64_t)k * gap_us;
        fw_air(&ap, tk); /* the beacon goes out on time, retry or no retry */
        pharos_ev_dot11_t d = fw_mgmt(PHAROS_ST_DEAUTH, sta, ap.bssid, ap.bssid,
                                      seq, 4, ap.rssi,
                                      k ? PHAROS_DOT11_F_RETRY : 0);
        pw_observe(&e, &d, tk);
    }
    const uint64_t now = t_first + 2500000ull;
    fw_air(&ap, now);
    const pw_context_t c = fw_ctx(dwell);
    pw_evaluate(&e, now, &c, v);
}

static void test_fix_retry_across_a_beacon(void)
{
    banner("watch: a retried disconnect that straddles a beacon is not a forgery");
    pw_verdict_t v;

    /* Six tries 2.5 ms apart, the first 3 ms before the beacon. */
    fw_retry_train(1, 6, 2500ull, 3000ull, 1000, &v);
    CHECK_EQ(v.seq_violations, 0);
    CHECK(!(v.forgery & PW_FORGE_SEQ_ORDER), "one beacon inside the retries");
    CHECK(!(v.notes & PW_NOTE_HARD), "and nothing hard");
    CHECK(v.band <= PW_BAND_BACKGROUND, "housekeeping (got %s/%u)",
          pw_band_name(v.band), v.score);

    /* The same while hopping: no proof, so no raised ceiling. */
    fw_retry_train(1, 6, 2500ull, 3000ull, 77, &v);
    CHECK(!(v.notes & PW_NOTE_HARD), "hopping: nothing hard either");
    const pw_context_t hop = fw_ctx(77);
    CHECK_EQ(v.ceiling, pw_ceiling(&hop));

    /* A long train in busy air: sixteen tries 8 ms apart is 120 ms, so two
     * beacons fall inside it. */
    fw_retry_train(1, 16, 8000ull, 3000ull, 1000, &v);
    CHECK_EQ(v.seq_violations, 0);
    CHECK(!(v.forgery & PW_FORGE_SEQ_ORDER), "two beacons inside the retries");

    /* And from an access point that is carrying traffic between beacons. */
    fw_retry_train(3, 16, 8000ull, 3000ull, 1000, &v);
    CHECK_EQ(v.seq_violations, 0);
    CHECK(!(v.forgery & PW_FORGE_SEQ_ORDER), "a busier counter, the same train");
}

/* THE RETRY BIT IS ONE BIT, AND THE SENDER WRITES IT. A forger who sets it on
 * every frame must gain nothing: the allowance is a handful of counts, and
 * an injector's own counter is nowhere near. */
static void test_fix_retry_bit_is_not_an_amnesty(void)
{
    banner("watch: setting the retry bit does not excuse a foreign counter");
    const pw_context_t c = fw_ctx(1000);
    uint8_t sta[6];
    fw_mac(sta, 0xC1, 0x61);

    {
        static pw_engine_t e;
        pw_reset(&e);
        fw_ap_t ap = fw_ap(&e, 0x06, -55,
                           PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK, 1, FW_T0);
        fw_air(&ap, FW_T0 + 4000000ull);
        for (int i = 0; i < 60; i++) {
            const uint64_t t = FW_T0 + 4000000ull + (uint64_t)i * 60000ull;
            fw_air(&ap, t);
            pharos_ev_dot11_t d = fw_mgmt(PHAROS_ST_DEAUTH, sta, ap.bssid,
                                          ap.bssid, (uint16_t)(50 + i), 7, -68,
                                          PHAROS_DOT11_F_RETRY);
            pw_observe(&e, &d, t);
        }
        pw_verdict_t v;
        pw_evaluate(&e, FW_T0 + 8000000ull, &c, &v);
        CHECK(v.forgery & PW_FORGE_SEQ_ORDER, "every frame a 'retry': still caught");
        CHECK(v.seq_violations >= 3, "violations counted (got %u)", v.seq_violations);
        CHECK(v.notes & PW_NOTE_HARD, "and still hard evidence");
    }
    {
        /* Close, but not close enough: forty counts behind the newest beacon
         * of an access point that sends nothing but beacons. Two beacons can
         * fall inside a retry train; forty cannot. */
        static pw_engine_t e;
        pw_reset(&e);
        fw_ap_t ap = fw_ap(&e, 0x07, -55,
                           PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK, 1, FW_T0);
        fw_air(&ap, FW_T0 + 4000000ull);
        for (int i = 0; i < 6; i++) {
            const uint64_t t = FW_T0 + 4010000ull + (uint64_t)i * 300000ull;
            fw_air(&ap, t);
            pharos_ev_dot11_t d = fw_mgmt(PHAROS_ST_DEAUTH, sta, ap.bssid,
                                          ap.bssid, (uint16_t)(ap.seq - 40), 7,
                                          ap.rssi, PHAROS_DOT11_F_RETRY);
            pw_observe(&e, &d, t);
        }
        pw_verdict_t v;
        pw_evaluate(&e, FW_T0 + 6500000ull, &c, &v);
        CHECK(v.seq_violations >= 3, "forty behind is not a retry's distance (got %u)",
              v.seq_violations);
        CHECK(v.forgery & PW_FORGE_SEQ_ORDER, "so the order test still speaks");
    }
}

/* ---- before the keys exist, nothing can be protected ------------------ */

/* A genuine access point that REQUIRES protected management frames, and one
 * device with an old password: every few seconds the access point gives up on
 * the join and says so in the clear, because there is no key yet to protect
 * the frame with. Its own counter, its own level. */
static void fw_failed_joins(uint16_t reason, uint16_t dwell, bool busy,
                            pw_verdict_t *v)
{
    static pw_engine_t e;
    pw_reset(&e);
    fw_ap_t ap = fw_ap(&e, 0x08, -55,
                       PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_MFP_CAPABLE |
                           PHAROS_RSN_F_MFP_REQUIRED | PHAROS_RSN_F_SAE,
                       2, FW_T0);
    uint8_t sta[6];
    fw_mac(sta, 0xC1, 0x71);
    for (int i = 1; i <= 3; i++) {
        const uint64_t t = FW_T0 + (uint64_t)i * 4000000ull + 30000ull;
        fw_air(&ap, t);
        pharos_ev_dot11_t d = fw_mgmt(PHAROS_ST_DEAUTH, sta, ap.bssid, ap.bssid,
                                      fw_own_seq(&ap), reason, ap.rssi, 0);
        pw_observe(&e, &d, t);
        if (busy) {
            /* The rest of the network gets on with its day in the same
             * window: a keyed client says goodbye (protected, retried), the
             * access point drops another one (protected), and it tells
             * everybody about a channel change (group-addressed, carrying
             * its integrity element). All of it is as it should be. */
            uint8_t other[6];
            fw_mac(other, 0xC1, (uint8_t)(0x72 + i));
            for (int k = 0; k < 4; k++) {
                pharos_ev_dot11_t g = fw_mgmt(
                    PHAROS_ST_DEAUTH, ap.bssid, other, ap.bssid,
                    (uint16_t)(900 + i), 0, -60,
                    (uint8_t)(PHAROS_DOT11_F_PROTECTED |
                              (k ? PHAROS_DOT11_F_RETRY : 0)));
                pw_observe(&e, &g, t + 500000ull + (uint64_t)k * 1500ull);
            }
            fw_air(&ap, t + 900000ull);
            pharos_ev_dot11_t k = fw_mgmt(PHAROS_ST_DISASSOC, other, ap.bssid,
                                          ap.bssid, fw_own_seq(&ap), 0, ap.rssi,
                                          PHAROS_DOT11_F_PROTECTED);
            pw_observe(&e, &k, t + 900000ull);
            pharos_ev_dot11_t b = fw_mgmt(PHAROS_ST_DEAUTH, FW_BCAST, ap.bssid,
                                          ap.bssid, fw_own_seq(&ap), 3, ap.rssi,
                                          PHAROS_DOT11_F_MFP_SEEN);
            pw_observe(&e, &b, t + 950000ull);
        }
    }
    fw_air(&ap, FW_T0 + 14000000ull);
    const pw_context_t c = fw_ctx(dwell);
    pw_evaluate(&e, FW_T0 + 14000000ull, &c, v);
}

static void test_fix_prekey_disconnect_is_not_proof(void)
{
    banner("watch: a join that failed before the keys is not an 802.11w proof");
    static const uint16_t k_prekey[] = { 2, 15, 23 };
    for (unsigned i = 0; i < sizeof(k_prekey) / sizeof(k_prekey[0]); i++) {
        pw_verdict_t v;
        fw_failed_joins(k_prekey[i], 1000, false, &v);
        CHECK(!(v.forgery & PW_FORGE_MFP_PROOF), "reason %u is not a contradiction",
              k_prekey[i]);
        CHECK(!(v.notes & PW_NOTE_HARD), "reason %u: nothing hard", k_prekey[i]);
        CHECK(v.band <= PW_BAND_BACKGROUND, "reason %u: housekeeping (got %s/%u)",
              k_prekey[i], pw_band_name(v.band), v.score);

        const pw_context_t hop = fw_ctx(77);
        fw_failed_joins(k_prekey[i], 77, false, &v);
        CHECK(!(v.notes & PW_NOTE_HARD), "reason %u hopping: nothing hard", k_prekey[i]);
        CHECK_EQ(v.ceiling, pw_ceiling(&hop));

        /* And the excuse belongs to the frame that has it. The same three
         * failed joins on a network where other things are happening - all
         * of them properly protected - are no more of a proof than alone. */
        fw_failed_joins(k_prekey[i], 1000, true, &v);
        CHECK(!(v.forgery & PW_FORGE_MFP_PROOF),
              "reason %u beside protected traffic is not a contradiction",
              k_prekey[i]);
        CHECK(!(v.notes & PW_NOTE_HARD), "reason %u, busy: nothing hard", k_prekey[i]);
        CHECK_EQ(v.forgery, 0);
    }
}

/* What keeps the proof. The group key protects a broadcast whatever the
 * reason code says, so a clear broadcast on such a network stays impossible;
 * and a unicast flood with any other reason is judged as before. A targeted
 * flood that borrows one of the pre-key reasons loses the 802.11w proof and
 * is still caught by its counter - and it has to borrow it for EVERY frame:
 * the ones that carry another reason are not excused by the ones that do. */
static void test_fix_mfp_proof_survives(void)
{
    banner("watch: the 802.11w contradiction where it still is one");
    const pw_context_t c = fw_ctx(1000);
    const uint8_t rsn = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_MFP_CAPABLE |
                        PHAROS_RSN_F_MFP_REQUIRED | PHAROS_RSN_F_SAE;
    uint8_t sta[6];
    fw_mac(sta, 0xC1, 0x81);

    for (int shape = 0; shape < 4; shape++) {
        static pw_engine_t e;
        pw_reset(&e);
        fw_ap_t ap = fw_ap(&e, (uint8_t)(0x09 + shape), -60, rsn, 2, FW_T0);
        fw_air(&ap, FW_T0 + 3000000ull);
        for (int i = 0; i < 150; i++) {
            const uint64_t t = FW_T0 + 3000000ull + (uint64_t)i * 20000ull;
            fw_air(&ap, t);
            /* 0: broadcast, reason 2.  1: unicast, reason 1.
             * 2: unicast, reason 2, a fixed sequence field - the shape of a
             *    templated targeted frame.
             * 3: unicast, reason 7 nine times in ten and reason 1 the
             *    tenth. */
            const uint8_t *dst = shape == 0 ? FW_BCAST : sta;
            const uint16_t reason =
                shape == 1 ? 1 : shape == 3 ? ((i % 10) ? 7 : 1) : 2;
            const uint16_t seq = shape == 2 ? 4095 : (uint16_t)(40 + i);
            pharos_ev_dot11_t d = fw_mgmt(PHAROS_ST_DEAUTH, dst, ap.bssid,
                                          ap.bssid, seq, reason, -38, 0);
            pw_observe(&e, &d, t);
        }
        fw_air(&ap, FW_T0 + 6500000ull);
        pw_verdict_t v;
        pw_evaluate(&e, FW_T0 + 6500000ull, &c, &v);
        if (shape != 2) {
            CHECK(v.forgery & PW_FORGE_MFP_PROOF, "shape %d: still a contradiction",
                  shape);
        } else {
            CHECK(v.forgery & PW_FORGE_SEQ_ORDER, "templated: the counter tells");
        }
        CHECK(v.notes & PW_NOTE_HARD, "shape %d: hard evidence", shape);
        /* Nobody comes back - on such a network the clients ignore the
         * frames - so this is rate, shape and forgery with no aftermath. */
        if (shape < 3) {
            CHECK(v.score >= 70, "shape %d: still the ring's ALARM (got %s/%u)",
                  shape, pw_band_name(v.band), v.score);
        } else {
            CHECK(v.band >= PW_BAND_SUSPICIOUS, "mixed reasons: got %s/%u",
                  pw_band_name(v.band), v.score);
        }
    }
}

/* ---- the aftermath, counted once and in any phase --------------------- */

/* `burst_secs` seconds each opening with 64 forged disconnects 2 ms apart,
 * the first at `burst_at`; the client is back 300 ms after the last frame.
 * `early` puts the same three frames 60 ms BEFORE the burst instead. */
static void fw_burst_then_rejoin(uint64_t burst_at, int burst_secs, bool early,
                                 pw_verdict_t *v)
{
    static pw_engine_t e;
    pw_reset(&e);
    fw_ap_t ap = fw_ap(&e, 0x0C, -62, PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK,
                       3, burst_at - 4000000ull);
    uint8_t sta[6];
    fw_mac(sta, 0xC1, 0x91);
    fw_air(&ap, burst_at - 100000ull);
    if (early) {
        fw_rejoin(&ap, sta, burst_at - 60000ull);
    }
    uint64_t t = burst_at;
    for (int s = 0; s < burst_secs; s++) {
        for (int i = 0; i < 64; i++) {
            pharos_ev_dot11_t d = fw_mgmt(PHAROS_ST_DEAUTH, sta, ap.bssid, ap.bssid,
                                          (uint16_t)(i + 64 * s), 7, -40, 0);
            pw_observe(&e, &d, t + (uint64_t)i * 2000ull);
        }
        if (s + 1 < burst_secs) {
            t += 1000000ull;
        }
    }
    const uint64_t tj = t + 128000ull + 300000ull;
    if (!early) {
        fw_rejoin(&ap, sta, tj);
    }
    const pw_context_t c = fw_ctx(1000);
    pw_evaluate(&e, tj + 3000000ull, &c, v);
}

static void test_fix_aftermath_counting(void)
{
    banner("watch: a rejoin is counted once, whatever second it lands in");
    pw_verdict_t same, next, three, before;

    /* The burst at xx.100 puts the rejoin in the same second; at xx.700 it
     * falls into the next one. The air is identical. */
    fw_burst_then_rejoin(100100000ull, 1, false, &same);
    fw_burst_then_rejoin(100700000ull, 1, false, &next);
    CHECK_EQ(next.rejoins_after, 3);
    CHECK_EQ(same.rejoins_after, 3);
    CHECK_EQ(same.c_aftermath, next.c_aftermath);
    CHECK((same.families & PW_FAM_AFTERMATH) == (next.families & PW_FAM_AFTERMATH),
          "the family does not depend on the phase of the clock");
    CHECK_EQ(same.score, next.score);

    /* A flood across three seconds, and one client's three frames after it. */
    fw_burst_then_rejoin(100700000ull, 3, false, &three);
    CHECK_EQ(three.rejoins, 3);
    CHECK(three.rejoins_after <= three.rejoins,
          "no more rejoins followed a burst than there were (%u of %u)",
          (unsigned)three.rejoins_after, (unsigned)three.rejoins);
    CHECK_EQ(three.rejoins_after, 3);

    /* THE INNOCENT ORDER. The same three frames in the same second, but
     * BEFORE the disconnects: a join that preceded the burst did not follow
     * it. */
    fw_burst_then_rejoin(100100000ull, 1, true, &before);
    CHECK_EQ(before.rejoins, 3);
    CHECK_EQ(before.rejoins_after, 0);
    CHECK(!(before.families & PW_FAM_AFTERMATH), "nothing came back afterwards");
}

/* ==== THE SLOW ATTACK THAT WORKS, reproduced 2026-12-22 =================
 *
 * One forged disconnect a second at one client - a camera, say - is all it
 * takes to keep it off its network, and it is the attack with no volume to
 * measure: the rate is housekeeping's, there is no burst and one victim.
 * What there is, is proof (every frame sits behind the access point's own
 * counter, at somebody else's signal level) and effect (the client is back
 * three hundred milliseconds later, every time). That used to stop at 45:
 * the aftermath was only looked for after a second holding two disconnects
 * or more. */
typedef enum {
    FW_SLOW_FORGED,         /* forged, and the client comes back each time  */
    FW_SLOW_NOBODY_BACK,    /* forged, and nobody is seen coming back       */
    FW_SLOW_SOMEBODY_ELSE,  /* forged, and a DIFFERENT client joins after   */
    FW_SLOW_WRONG_PASSWORD, /* the access point's own refusals, and retries */
    FW_SLOW_STEERED,        /* its own kicks of five clients, who come back */
    FW_SLOW_UNHEARD,        /* the same, from a network never heard beacon  */
} fw_slow_t;

static void fw_slow_at(fw_slow_t how, uint64_t period_us, int frames, uint64_t later_us,
                       pw_verdict_t *v);

static void fw_slow(fw_slow_t how, uint64_t period_us, int frames, pw_verdict_t *v)
{
    fw_slow_at(how, period_us, frames, 0, v);
}

/* ...and judged `later_us` after the last of it. */
static void fw_slow_at(fw_slow_t how, uint64_t period_us, int frames, uint64_t later_us,
                       pw_verdict_t *v)
{
    static pw_engine_t e;
    pw_reset(&e);
    fw_ap_t ap = fw_ap(&e, 0x21, -62, PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK,
                       3, FW_T0);
    uint8_t sta[6], other[6];
    fw_mac(sta, 0xC1, 0xA1);
    ap.silent = how == FW_SLOW_UNHEARD;
    if (ap.silent) {
        /* Something has to open the window: a passing probe response. */
        fw_mac(other, 0xA0, 0x7D);
        pharos_ev_dot11_t p = fw_mgmt(PHAROS_ST_PROBE_RESP, sta, other, other, 5, 0, -80, 0);
        pw_observe(&e, &p, FW_T0);
    }
    fw_air(&ap, FW_T0 + 3000000ull);
    uint64_t t = FW_T0 + 3200000ull;
    const bool forged = how == FW_SLOW_FORGED || how == FW_SLOW_NOBODY_BACK ||
                        how == FW_SLOW_SOMEBODY_ELSE;
    for (int i = 0; i < frames; i++, t += period_us) {
        fw_air(&ap, t);
        fw_mac(other, 0xC2, (uint8_t)(0x10 + i));
        const uint8_t *to = how == FW_SLOW_STEERED || how == FW_SLOW_UNHEARD ? other : sta;
        pharos_ev_dot11_t d =
            forged ? fw_mgmt(PHAROS_ST_DEAUTH, to, ap.bssid, ap.bssid,
                             (uint16_t)(40 + i), 7, -40, 0)
                   : fw_mgmt(PHAROS_ST_DEAUTH, to, ap.bssid, ap.bssid,
                             fw_own_seq(&ap),
                             how == FW_SLOW_WRONG_PASSWORD ? 15 : 5, ap.rssi, 0);
        pw_observe(&e, &d, t);
        if (how != FW_SLOW_NOBODY_BACK) {
            fw_air(&ap, t + 300000ull);
            fw_rejoin(&ap, how == FW_SLOW_FORGED || how == FW_SLOW_WRONG_PASSWORD
                               ? sta : other, t + 300000ull);
        }
    }
    fw_air(&ap, t + later_us);
    const pw_context_t c = fw_ctx(1000);
    pw_evaluate(&e, t + later_us, &c, v);
}

/* Proven and working, all of it inside the first second and a half this
 * receiver ever listened. */
static void fw_first_blink(pw_verdict_t *v)
{
    static pw_engine_t e;
    pw_reset(&e);
    fw_ap_t ap = fw_ap(&e, 0x22, -62, PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK, 3, FW_T0);
    uint8_t sta[6];
    fw_mac(sta, 0xC1, 0xA3);
    for (int i = 0; i < 6; i++) {
        const uint64_t t = FW_T0 + 350000ull + (uint64_t)i * 100000ull;
        fw_air(&ap, t);
        pharos_ev_dot11_t d = fw_mgmt(PHAROS_ST_DEAUTH, sta, ap.bssid, ap.bssid,
                                      (uint16_t)(40 + i), 7, -40, 0);
        pw_observe(&e, &d, t);
    }
    fw_air(&ap, FW_T0 + 1100000ull);
    fw_rejoin(&ap, sta, FW_T0 + 1100000ull);
    fw_air(&ap, FW_T0 + 1500000ull);
    const pw_context_t c = fw_ctx(1000);
    pw_evaluate(&e, FW_T0 + 1500000ull, &c, v);
}

/* Five forged disconnects with the client back after each; then, twenty-five
 * seconds on, three more with nobody back - and four strangers joining. */
static void fw_old_returns(pw_verdict_t *v)
{
    static pw_engine_t e;
    pw_reset(&e);
    fw_ap_t ap = fw_ap(&e, 0x23, -62, PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK, 3, FW_T0);
    uint8_t sta[6], other[6];
    fw_mac(sta, 0xC1, 0xA4);
    fw_air(&ap, FW_T0 + 3000000ull);
    uint64_t t = FW_T0 + 3200000ull;
    for (int i = 0; i < 8; i++, t += 1000000ull) {
        if (i == 5) {
            t += 25000000ull;
        }
        fw_air(&ap, t);
        pharos_ev_dot11_t d = fw_mgmt(PHAROS_ST_DEAUTH, sta, ap.bssid, ap.bssid,
                                      (uint16_t)(40 + i), 7, -40, 0);
        pw_observe(&e, &d, t);
        fw_air(&ap, t + 300000ull);
        if (i < 5) {
            fw_rejoin(&ap, sta, t + 300000ull);
        }
    }
    for (int i = 0; i < 4; i++) {
        fw_mac(other, 0xC2, (uint8_t)(0x40 + i));
        fw_rejoin(&ap, other, t + (uint64_t)i * 100000ull);
    }
    t += 500000ull;
    fw_air(&ap, t);
    const pw_context_t c = fw_ctx(1000);
    pw_evaluate(&e, t, &c, v);
}

static void test_fix_slow_attack_that_works(void)
{
    banner("watch: one forged disconnect a second, proven and working");
    pw_verdict_t v;

    fw_slow(FW_SLOW_FORGED, 1000000ull, 14, &v);
    CHECK(v.notes & PW_NOTE_HARD, "one a second: the forgery is proven (forgery 0x%02x)",
          v.forgery);
    CHECK(v.families & PW_FAM_AFTERMATH,
          "and the client was seen coming back (%u frames after a disconnect of %u)",
          (unsigned)v.rejoins_after, (unsigned)v.rejoins);
    CHECK(v.band == PW_BAND_LIKELY, "proven and working: %s %u (raw %u)",
          pw_band_name(v.band), v.score, v.raw_score);
    CHECK(v.score <= v.raw_score && v.score <= v.ceiling && v.score < 100,
          "and no more than was found (%u, raw %u, ceiling %u)", v.score, v.raw_score,
          v.ceiling);

    fw_slow(FW_SLOW_FORGED, 2000000ull, 7, &v);
    CHECK(v.band == PW_BAND_LIKELY, "one every two seconds: %s %u", pw_band_name(v.band),
          v.score);

    /* THE TWINS. Proven, and nobody seen coming back: a forgery that is not
     * shown to work is not the alarm. */
    fw_slow(FW_SLOW_NOBODY_BACK, 1000000ull, 14, &v);
    CHECK(v.notes & PW_NOTE_HARD, "nobody back: still proven");
    CHECK(v.rejoins_after == 0 && v.score < 70, "nobody back: %s %u", pw_band_name(v.band),
          v.score);

    /* Somebody ELSE arriving after each one did not come back: they were
     * never told to go. */
    fw_slow(FW_SLOW_SOMEBODY_ELSE, 1000000ull, 14, &v);
    CHECK(v.rejoins > 0 && v.rejoins_after == 0,
          "another client joining is not the victim returning (%u of %u)",
          (unsigned)v.rejoins_after, (unsigned)v.rejoins);
    CHECK(!(v.families & PW_FAM_AFTERMATH) && v.score < 70, "so: %s %u",
          pw_band_name(v.band), v.score);

    /* A phone with the wrong password: refused by the access point itself
     * every three seconds, and trying again every time. */
    fw_slow(FW_SLOW_WRONG_PASSWORD, 3000000ull, 5, &v);
    CHECK(!(v.notes & PW_NOTE_HARD) && v.forgery == 0, "wrong password: nothing forged (0x%02x)",
          v.forgery);
    CHECK(v.band < PW_BAND_SUSPICIOUS, "wrong password: %s %u", pw_band_name(v.band), v.score);

    /* An access point moving five clients along, one every three seconds,
     * each of which comes straight back. */
    fw_slow(FW_SLOW_STEERED, 3000000ull, 5, &v);
    CHECK(!(v.notes & PW_NOTE_HARD) && v.band < PW_BAND_SUSPICIOUS, "steered clients: %s %u",
          pw_band_name(v.band), v.score);

    /* The same from a network this receiver never heard beacon. "Never
     * beaconed" is forgery evidence of the soft kind, the clients do come
     * back - and soft is not proven. */
    fw_slow(FW_SLOW_UNHEARD, 1000000ull, 8, &v);
    CHECK((v.families & PW_FAM_FORGERY) && (v.families & PW_FAM_AFTERMATH) &&
              !(v.notes & PW_NOTE_HARD),
          "an unheard network: the premise (families 0x%02x, notes 0x%04x)", v.families,
          (unsigned)v.notes);
    CHECK(v.score < 70, "an unheard network's own kicks: %s %u", pw_band_name(v.band),
          v.score);

    /* A blink is still a blink. */
    fw_first_blink(&v);
    CHECK((v.notes & PW_NOTE_SHORT_WINDOW) && (v.notes & PW_NOTE_HARD) &&
              (v.families & PW_FAM_AFTERMATH),
          "the first second and a half: the premise (notes 0x%04x, families 0x%02x)",
          (unsigned)v.notes, v.families);
    CHECK(v.score <= PW_CAP_SHORT_WINDOW, "the first second and a half: %s %u",
          pw_band_name(v.band), v.score);

    /* And it ends. Thirty seconds after the last of it there is nothing in
     * the window, and the clients that came back then are not coming back
     * now. */
    fw_slow_at(FW_SLOW_FORGED, 1000000ull, 14, 30000000ull, &v);
    CHECK(v.rejoins_after == 0 && v.band < PW_BAND_ELEVATED, "thirty seconds later: %s %u",
          pw_band_name(v.band), v.score);
    /* Nor are they when it starts again and other people are joining. */
    fw_old_returns(&v);
    CHECK(v.rejoins == 12 && v.rejoins_after == 0,
          "it starts again, nobody back, strangers joining: %u of %u counted",
          (unsigned)v.rejoins_after, (unsigned)v.rejoins);
    CHECK(v.score < 70, "so not the alarm: %s %u", pw_band_name(v.band), v.score);
}

/* ==== A CROWD OF BEACONS, reproduced 2026-12-22 ==========================
 *
 * Watch keeps 32 networks and gave up the one heard longest ago - which,
 * with four hundred invented networks a second on the air, is the real one
 * a tenth of a second after each of its beacons. With its row went what it
 * said about protection and every counter violation counted against the
 * frames forged in its name: the proof, taken away by a second tool. */
static void fw_flood_in_a_crowd_of(bool mfp, bool attack, unsigned crowd, unsigned others,
                                   pw_verdict_t *v);

static void fw_flood_in_a_crowd(bool mfp, bool attack, unsigned crowd, pw_verdict_t *v)
{
    fw_flood_in_a_crowd_of(mfp, attack, crowd, 0, v);
}

/* ...with, after each forged frame, one more in the name of one of `others`
 * other networks, in turn. */
static void fw_flood_in_a_crowd_of(bool mfp, bool attack, unsigned crowd, unsigned others,
                                   pw_verdict_t *v)
{
    static pw_engine_t e;
    pw_reset(&e);
    const uint8_t rsn = mfp ? (PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_MFP_CAPABLE |
                               PHAROS_RSN_F_MFP_REQUIRED | PHAROS_RSN_F_SAE)
                            : (PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK);
    fw_ap_t ap = fw_ap(&e, 0x41, -60, rsn, 2, FW_T0);
    uint8_t sta[6];
    fw_mac(sta, 0xC1, 0xB1);
    unsigned fake = 0;
    for (uint64_t t = FW_T0; t <= FW_T0 + 6500000ull; t += 20000ull) {
        fw_air(&ap, t);
        for (unsigned k = 0; k < crowd; k++, fake++) {
            const uint8_t b[6] = { 0x02, 0x99, (uint8_t)(fake >> 16), (uint8_t)(fake >> 8),
                                   (uint8_t)fake, 0x01 };
            pharos_ev_dot11_t f = fw_mgmt(PHAROS_ST_BEACON, FW_BCAST, b, b,
                                          (uint16_t)(fake * 7u), 0, -45, 0);
            f.ap_channel = 6;
            pw_observe(&e, &f, t + 100ull + k);
        }
        if (attack && t >= FW_T0 + 3000000ull && t < FW_T0 + 6000000ull) {
            const unsigned i = (unsigned)((t - FW_T0 - 3000000ull) / 20000ull);
            pharos_ev_dot11_t d = fw_mgmt(PHAROS_ST_DEAUTH, mfp ? FW_BCAST : sta, ap.bssid,
                                          ap.bssid, (uint16_t)(40 + i), 2, -38, 0);
            pw_observe(&e, &d, t + 5000ull);
            if (others) {
                uint8_t x[6];
                fw_mac(x, 0xA7, (uint8_t)(i % others));
                pharos_ev_dot11_t o = fw_mgmt(PHAROS_ST_DEAUTH, sta, x, x, (uint16_t)i, 2,
                                              -38, 0);
                pw_observe(&e, &o, t + 6000ull);
            }
        }
    }
    const pw_context_t c = fw_ctx(1000);
    pw_evaluate(&e, FW_T0 + 6500000ull, &c, v);
}

static void test_fix_a_crowd_of_beacons(void)
{
    banner("watch: a beacon flood does not take a network's row away");
    pw_verdict_t alone, crowded;

    fw_flood_in_a_crowd(true, true, 0, &alone);
    fw_flood_in_a_crowd(true, true, 8, &crowded);
    CHECK(alone.forgery & PW_FORGE_MFP_PROOF, "the premise: proven with no crowd (%u)",
          alone.score);
    CHECK(crowded.forgery & PW_FORGE_MFP_PROOF,
          "400 invented networks a second: still a contradiction (forgery 0x%02x)",
          crowded.forgery);
    CHECK(crowded.score == alone.score, "and the same verdict: %u, against %u alone",
          crowded.score, alone.score);
    CHECK(strcmp(crowded.ssid, "fixnet") == 0, "the network is still named: \"%s\"",
          crowded.ssid);

    /* The counter's evidence is counted on the row: it has to stay counted. */
    fw_flood_in_a_crowd(false, true, 0, &alone);
    fw_flood_in_a_crowd(false, true, 8, &crowded);
    CHECK((alone.forgery & PW_FORGE_SEQ_ORDER) && (crowded.forgery & PW_FORGE_SEQ_ORDER),
          "the counter still tells, in the crowd (0x%02x, alone 0x%02x)", crowded.forgery,
          alone.forgery);
    /* All but the handful sent before the row had two beacons to its name
     * again: it was being pushed out until the first disconnect named it. */
    CHECK(crowded.seq_violations + 8u >= alone.seq_violations &&
              crowded.score == alone.score,
          "nearly as many violations (%u, alone %u) and the same verdict (%u, alone %u)",
          (unsigned)crowded.seq_violations, (unsigned)alone.seq_violations, crowded.score,
          alone.score);

    /* Three other networks named in turn between its frames: it is still one
     * of the last eight named, and keeps its row. */
    fw_flood_in_a_crowd_of(true, true, 0, 3, &alone);
    fw_flood_in_a_crowd_of(true, true, 8, 3, &crowded);
    CHECK((crowded.forgery & PW_FORGE_MFP_PROOF) && strcmp(crowded.ssid, "fixnet") == 0,
          "three more networks named beside it: still proven (0x%02x, \"%s\")",
          crowded.forgery, crowded.ssid);
    CHECK(crowded.forgery == alone.forgery && crowded.score == alone.score,
          "and everything counted on its row is still there: 0x%02x %u, against 0x%02x %u "
          "with no crowd", crowded.forgery, crowded.score, alone.forgery, alone.score);

    /* THE TWIN: the crowd alone is Mirage's business. Nothing disconnected. */
    fw_flood_in_a_crowd(true, false, 8, &crowded);
    CHECK(crowded.band == PW_BAND_QUIET && crowded.observed == 0, "the crowd alone: %s %u",
          pw_band_name(crowded.band), crowded.score);
}

/* ==== A COUNTER THAT JUMPED AHEAD, reproduced 2026-12-22 =================
 *
 * "Behind a beacon we already heard" was tested as "not within the bound
 * ahead of it" - which is also true of a frame far AHEAD. An access point
 * that had been idle, answered a burst of probes this receiver never heard
 * and then let four idle clients go, had all four counted as the counter
 * going backwards: hard evidence, against frames nobody forged. Ahead is
 * the other half's question, and it answers at the next beacon: if the
 * beacon has caught up, the frame was the access point's own. */
static void fw_jump(bool forged, pw_verdict_t *v)
{
    static pw_engine_t e;
    pw_reset(&e);
    fw_ap_t ap = fw_ap(&e, 0x51, -60, PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK, 1, FW_T0);
    fw_air(&ap, FW_T0 + 3000000ull);
    for (int round = 0; round < 3; round++) {
        const uint64_t t = FW_T0 + 3050000ull + (uint64_t)round * 1024000ull;
        fw_air(&ap, t);
        if (!forged) {
            ap.seq = (uint16_t)((ap.seq + 150u) & 0x0FFFu); /* frames never heard */
        }
        for (int i = 0; i < 4; i++) {
            uint8_t sta[6];
            fw_mac(sta, 0xC3, (uint8_t)(round * 4 + i));
            const uint16_t seq = forged ? (uint16_t)(ap.seq + 1000u + (unsigned)i)
                                        : fw_own_seq(&ap);
            pharos_ev_dot11_t d = fw_mgmt(PHAROS_ST_DEAUTH, sta, ap.bssid, ap.bssid, seq, 4,
                                          ap.rssi, 0);
            pw_observe(&e, &d, t + (uint64_t)i * 5000ull);
        }
    }
    const uint64_t now = FW_T0 + 3050000ull + 3ull * 1024000ull;
    fw_air(&ap, now);
    const pw_context_t c = fw_ctx(1000);
    pw_evaluate(&e, now, &c, v);
}

static void test_fix_a_counter_that_jumped_ahead(void)
{
    banner("watch: ahead of the counter is not behind it");
    pw_verdict_t v;

    fw_jump(false, &v);
    CHECK(v.seq_violations == 0 && !(v.forgery & PW_FORGE_SEQ_ORDER),
          "a busy moment nobody heard, then four real disconnects: %u violations "
          "(forgery 0x%02x)", (unsigned)v.seq_violations, v.forgery);
    CHECK(!(v.notes & PW_NOTE_HARD) && v.band < PW_BAND_SUSPICIOUS, "nothing hard: %s %u",
          pw_band_name(v.band), v.score);

    /* THE TWIN: forged a thousand steps AHEAD of the counter. The next
     * beacon arrives behind them, and a counter does not go backwards. */
    fw_jump(true, &v);
    CHECK((v.forgery & PW_FORGE_SEQ_ORDER) && (v.notes & PW_NOTE_HARD),
          "forged ahead of the counter: caught at the next beacon (%u violations)",
          (unsigned)v.seq_violations);
}

/* ==== WHOSE CLIENTS CAME BACK, reproduced 2026-12-22 ====================
 *
 * Rejoins were counted for the whole channel. An access point going down
 * for an update says goodbye to its twelve clients in one second; next door
 * a meeting starts and ten laptops join another network. That was twelve
 * disconnects "followed by a stampede", and the corroboration the alarm
 * depends on, made of two things that had nothing to do with each other. */
static void fw_two_networks(int how, pw_verdict_t *v)
{
    static pw_engine_t e;
    pw_reset(&e);
    fw_ap_t a = fw_ap(&e, 0x61, -60, PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK, 2, FW_T0);
    fw_ap_t b = fw_ap(&e, 0x62, -66, PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK, 2,
                      FW_T0 + 50000ull);
    fw_air(&a, FW_T0 + 3000000ull);
    fw_air(&b, FW_T0 + 3000000ull);
    const uint64_t t0 = FW_T0 + 3100000ull;
    /* 0: ten strangers join the OTHER network.
     * 1: ten of the twelve come back to their own.
     * 2: ten of the twelve turn up on the other network instead.
     * 3: the goodbyes were sent in the CLIENTS' names, to the access point;
     *    ten of them come back to it.
     * 4: the same goodbyes, and the ten join the other network: roaming.
     * 5: as 1, but they come back five seconds later.
     * 6: as 0 - and three of the OTHER network's own clients are told to go
     *    by it, and come back to it.
     * 7: as 0, but the twelve disconnects were addressed to EVERYBODY. */
    const bool goodbye = how == 3 || how == 4;
    for (int i = 0; i < 12; i++) {
        uint8_t sta[6];
        fw_mac(sta, 0xC4, (uint8_t)i);
        pharos_ev_dot11_t d =
            goodbye ? fw_mgmt(PHAROS_ST_DEAUTH, a.bssid, sta, a.bssid, (uint16_t)(60 + i), 3,
                              -50, 0)
                    : fw_mgmt(PHAROS_ST_DEAUTH, how == 7 ? FW_BCAST : sta, a.bssid, a.bssid,
                              fw_own_seq(&a), 3, a.rssi, 0);
        pw_observe(&e, &d, t0 + (uint64_t)i * 20000ull);
    }
    const uint64_t wait = how == 5 ? 5000000ull : 500000ull;
    for (int i = 0; i < 10; i++) {
        const uint64_t t = t0 + wait + (uint64_t)i * 150000ull;
        uint8_t sta[6];
        fw_mac(sta, how == 0 || how == 6 || how == 7 ? 0xC5 : 0xC4, (uint8_t)i);
        fw_air(&a, t);
        fw_air(&b, t);
        fw_rejoin(how == 1 || how == 3 || how == 5 ? &a : &b, sta, t);
    }
    if (how == 6) {
        for (int i = 0; i < 3; i++) {
            const uint64_t t = t0 + 600000ull + (uint64_t)i * 400000ull;
            uint8_t sta[6];
            fw_mac(sta, 0xC6, (uint8_t)i);
            fw_air(&b, t);
            pharos_ev_dot11_t d = fw_mgmt(PHAROS_ST_DEAUTH, sta, b.bssid, b.bssid,
                                          fw_own_seq(&b), 5, b.rssi, 0);
            pw_observe(&e, &d, t);
            fw_rejoin(&b, sta, t + 200000ull);
        }
    }
    const uint64_t now = t0 + wait + 2500000ull;
    fw_air(&a, now);
    fw_air(&b, now);
    const pw_context_t c = fw_ctx(1000);
    pw_evaluate(&e, now, &c, v);
}

static void test_fix_whose_clients_came_back(void)
{
    banner("watch: next door's joins are not this network's aftermath");
    pw_verdict_t v;

    fw_two_networks(0, &v);
    CHECK(v.rejoins == 30 && v.rejoins_after == 0,
          "ten strangers joining next door: %u of %u counted as coming back",
          (unsigned)v.rejoins_after, (unsigned)v.rejoins);
    CHECK(!(v.families & PW_FAM_AFTERMATH), "so no aftermath (families 0x%02x, %s %u)",
          v.families, pw_band_name(v.band), v.score);

    /* THE TWINS: the clients that were told to go are the ones that count,
     * on their own network or on its neighbour. */
    fw_two_networks(1, &v);
    CHECK(v.rejoins_after == 30 && (v.families & PW_FAM_AFTERMATH),
          "the same clients back on their own network: %u of %u", (unsigned)v.rejoins_after,
          (unsigned)v.rejoins);
    fw_two_networks(2, &v);
    CHECK(v.rejoins_after == 30 && (v.families & PW_FAM_AFTERMATH),
          "the same clients turning up next door: %u of %u", (unsigned)v.rejoins_after,
          (unsigned)v.rejoins);

    /* Goodbyes sent in the clients' names, and the clients back on the
     * network that was told they had left: the other way to knock one off. */
    fw_two_networks(3, &v);
    CHECK(v.rejoins_after == 30, "a goodbye in its name, and it is back: %u of %u",
          (unsigned)v.rejoins_after, (unsigned)v.rejoins);
    /* A goodbye and then a join somewhere else is a phone roaming. */
    fw_two_networks(4, &v);
    CHECK(v.rejoins_after == 0 && !(v.families & PW_FAM_AFTERMATH),
          "a goodbye and a join next door is roaming: %u of %u", (unsigned)v.rejoins_after,
          (unsigned)v.rejoins);
    /* Five seconds is not straight back. */
    fw_two_networks(5, &v);
    CHECK(v.rejoins == 30 && v.rejoins_after == 0, "back five seconds later: %u of %u",
          (unsigned)v.rejoins_after, (unsigned)v.rejoins);
    /* What came back to the other network, sent away by the other network,
     * is the other network's. */
    fw_two_networks(6, &v);
    CHECK(v.rejoins == 39 && v.rejoins_after == 0,
          "next door's own three returning are not this network's: %u of %u",
          (unsigned)v.rejoins_after, (unsigned)v.rejoins);
    /* A disconnect to everybody is to everybody on THAT network. */
    fw_two_networks(7, &v);
    CHECK(v.rejoins == 30 && v.rejoins_after == 0,
          "everybody here told to go, and strangers joining next door: %u of %u",
          (unsigned)v.rejoins_after, (unsigned)v.rejoins);
}

/* ---- the frame parser -------------------------------------------------- */

static const uint8_t FW_AP[6]  = { 0x02, 0xAA, 0xBB, 0x00, 0x00, 0x01 };
static const uint8_t FW_STA[6] = { 0x02, 0xCC, 0xDD, 0x00, 0x00, 0x09 };

static void test_fix_protected_reason(void)
{
    banner("dot11: a protected disconnect's reason code cannot be read");

    /* header | CCMP header (PN0 PN1 rsvd keyid PN2..PN5) | ciphertext | MIC */
    uint8_t d[24 + 8 + 2 + 8];
    memset(d, 0, sizeof(d));
    d[0] = 0xC0; d[1] = 0x40; /* deauthentication, Protected */
    memcpy(d + 4, FW_STA, 6);
    memcpy(d + 10, FW_AP, 6);
    memcpy(d + 16, FW_AP, 6);
    d[24] = 0x07; d[25] = 0x00; d[27] = 0x20; /* packet number 7, ExtIV */
    d[32] = 0x9E; d[33] = 0x51;               /* the reason, encrypted  */

    pharos_ev_dot11_t h;
    uint16_t reason = 0xBEEF;
    CHECK(pharos_dot11_parse_header(d, sizeof(d), &h), "parses");
    CHECK(h.flags & PHAROS_DOT11_F_PROTECTED, "and is seen to be protected");
    CHECK(!pharos_dot11_reason(d, sizeof(d), &h, &reason),
          "bytes 24-25 are the packet number, not a reason");
    CHECK_EQ(reason, 0xBEEF);

    /* The same frame in the clear still gives its reason. */
    d[1] = 0x00;
    CHECK(pharos_dot11_parse_header(d, sizeof(d), &h), "parses");
    CHECK(pharos_dot11_reason(d, sizeof(d), &h, &reason), "clear: reason present");
    CHECK_EQ(reason, 7);

    /* And Watch does not read one hand into frames whose reason it cannot
     * see: twenty protected disconnects a network genuinely sent. */
    static pw_engine_t e;
    pw_reset(&e);
    fw_ap_t ap = fw_ap(&e, 0x0D, -55,
                       PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_MFP_CAPABLE |
                           PHAROS_RSN_F_MFP_REQUIRED, 2, FW_T0);
    fw_air(&ap, FW_T0 + 3000000ull);
    for (int i = 0; i < 20; i++) {
        const uint64_t t = FW_T0 + 3000000ull + (uint64_t)i * 250000ull;
        fw_air(&ap, t);
        pharos_ev_dot11_t f = fw_mgmt(PHAROS_ST_DEAUTH, FW_STA, ap.bssid, ap.bssid,
                                      fw_own_seq(&ap), 0, ap.rssi,
                                      PHAROS_DOT11_F_PROTECTED);
        pw_observe(&e, &f, t);
    }
    pw_verdict_t v;
    const pw_context_t c = fw_ctx(1000);
    pw_evaluate(&e, FW_T0 + 8100000ull, &c, &v);
    CHECK_EQ(v.c_reason, 0);
    CHECK_EQ(v.dominant_reason_pct, 0);
    CHECK_EQ(v.forgery, 0);
}

static void test_fix_sae_ext_key(void)
{
    banner("dot11: SAE-EXT-KEY is SAE");
    for (int akm = 24; akm <= 26; akm++) {
        uint8_t body[12 + 2 + 20];
        memset(body, 0, sizeof(body));
        uint8_t *r = body + 12;
        r[0] = PHAROS_IE_RSN; r[1] = 20;
        r[2] = 1; r[3] = 0;                                /* version       */
        r[4] = 0x00; r[5] = 0x0F; r[6] = 0xAC; r[7] = 9;   /* group GCMP-256 */
        r[8] = 1; r[9] = 0;
        r[10] = 0x00; r[11] = 0x0F; r[12] = 0xAC; r[13] = 9;
        r[14] = 1; r[15] = 0;
        r[16] = 0x00; r[17] = 0x0F; r[18] = 0xAC; r[19] = (uint8_t)akm;
        r[20] = 0xC0; r[21] = 0x00;                        /* MFPC | MFPR   */
        pharos_rsn_t rs;
        CHECK(pharos_dot11_rsn(body, sizeof(body), &rs) && rs.has_rsn, "parsed");
        if (akm <= 25) {
            CHECK(rs.has_sae, "00-0F-AC:%d is an SAE suite", akm);
            CHECK(!rs.has_other_akm, "and not an unknown one");
        } else {
            CHECK(!rs.has_sae && rs.has_other_akm,
                  "a suite nobody has named stays unknown");
        }
        CHECK(rs.mfp_required && rs.mfp_capable, "capabilities still read");
    }
}

/* An EAPOL-Key message 2 in a data frame. `qos` adds the QoS Control field,
 * `order` sets frame-control bit 15, `htc` puts the four HT Control bytes in
 * the header. */
static size_t fw_m2(uint8_t *b, size_t cap, bool qos, bool order, bool htc)
{
    static const uint8_t snap[8] = { 0xAA, 0xAA, 0x03, 0x00, 0x00, 0x00, 0x88, 0x8E };
    memset(b, 0, cap);
    b[0] = qos ? 0x88 : 0x08;
    b[1] = (uint8_t)(0x01 | (order ? 0x80 : 0x00)); /* To DS */
    memcpy(b + 4, FW_AP, 6);
    memcpy(b + 10, FW_STA, 6);
    memcpy(b + 16, FW_AP, 6);
    size_t o = 24;
    if (qos) o += 2;
    if (htc) o += 4;
    memcpy(b + o, snap, 8); o += 8;
    b[o++] = 0x02; b[o++] = 0x03; b[o++] = 0x00; b[o++] = 0x5F; /* EAPOL-Key */
    b[o++] = 0x02;                                              /* RSN       */
    b[o++] = 0x01; b[o++] = 0x0A;                 /* pairwise | MIC, no ACK  */
    o += 2 + 8 + 32 + 16 + 8 + 8 + 16;
    b[o++] = 0; b[o++] = 0;
    return o;
}

static void test_fix_eapol_behind_ht_control(void)
{
    banner("dot11: a handshake message behind an HT Control field");
    uint8_t b[200];
    pharos_eapol_t e;

    size_t n = fw_m2(b, sizeof(b), true, false, false);
    CHECK(pharos_dot11_eapol(b, n, &e) && e.msg == 2, "plain QoS data: message 2");

    n = fw_m2(b, sizeof(b), true, true, true);
    CHECK(pharos_dot11_eapol(b, n, &e), "QoS data with +HTC is still an EAPOL-Key");
    CHECK_EQ(e.msg, 2);

    /* The bit means something else on a frame without QoS Control (the old
     * strictly-ordered service): no field follows it there. */
    n = fw_m2(b, sizeof(b), false, true, false);
    CHECK(pharos_dot11_eapol(b, n, &e) && e.msg == 2,
          "non-QoS data with the Order bit: the header is not longer");

    /* Cut inside the HT Control field: refused, not read past. */
    n = fw_m2(b, sizeof(b), true, true, true);
    CHECK(!pharos_dot11_eapol(b, 28, &e), "a runt with +HTC is refused");
    CHECK_EQ(e.msg, 0);
}

void test_fix_watch(void)
{
    /* The ring is 256 of these and lives beside everything else in PSRAM:
     * what a hit remembers about its addresses has to fit the bytes the
     * record already had. */
    CHECK_EQ(sizeof(pw_hit_t), 32);

    test_fix_two_way_flood();
    test_fix_two_way_goodbye_is_not_a_flood();
    test_fix_leaving_station_is_not_a_ghost();
    test_fix_ghost_still_caught();
    test_fix_retry_across_a_beacon();
    test_fix_retry_bit_is_not_an_amnesty();
    test_fix_prekey_disconnect_is_not_proof();
    test_fix_mfp_proof_survives();
    test_fix_aftermath_counting();
    test_fix_slow_attack_that_works();
    test_fix_a_crowd_of_beacons();
    test_fix_a_counter_that_jumped_ahead();
    test_fix_whose_clients_came_back();
    test_fix_protected_reason();
    test_fix_sae_ext_key();
    test_fix_eapol_behind_ht_control();
}

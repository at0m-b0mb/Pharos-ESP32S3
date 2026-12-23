/* Pharos host tests: the estate detectors (Census, Twin, Sentinel, Skew)
 * against the ways each one could be made to say the wrong thing about a
 * place: a network that changed while it was being watched, a table filled
 * by somebody else, an estate bigger than a fixed-size group, and two
 * transmitters wearing one address.
 *
 * Every missed attack here is paired with the nearest innocent case, which
 * must stay below the finding line; every false alarm with the attack it
 * must still catch. */
#include <stdint.h>
#include <string.h>

#include "pharos_census.h"
#include "pharos_range.h"
#include "pharos_sentinel.h"
#include "pharos_skew.h"
#include "pharos_twin.h"
#include "test_support.h"

#define WPA2_RSN (PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK | PHAROS_RSN_F_PRIVACY)
#define WPA2_SEC (PHAROS_SEC_F_CCMP)

static void mac(uint8_t d[6], uint8_t a, uint8_t b, uint8_t c, uint8_t e, uint8_t f,
                uint8_t g)
{
    d[0] = a; d[1] = b; d[2] = c; d[3] = e; d[4] = f; d[5] = g;
}

/* One beacon or probe response as a lens receives it. */
static pharos_ev_dot11_t frame(uint8_t subtype, const uint8_t bssid[6], const char *ssid,
                               uint8_t rsn_flags, uint8_t sec_flags, uint8_t ch,
                               int8_t rssi, uint8_t ies)
{
    pharos_ev_dot11_t f;
    memset(&f, 0, sizeof f);
    f.type = PHAROS_FT_MGMT;
    f.subtype = subtype;
    memset(f.a1, 0xFF, 6);
    memcpy(f.a2, bssid, 6);
    memcpy(f.a3, bssid, 6);
    f.rssi = rssi;
    f.channel = ch;
    f.ap_channel = ch;
    f.ie_count = ies;
    f.rsn_flags = rsn_flags;
    f.sec_flags = sec_flags;
    if (ssid) {
        f.ssid_len = (uint8_t)strlen(ssid);
        memcpy(f.ssid, ssid, f.ssid_len);
    }
    return f;
}

static pharos_ev_dot11_t beacon(const uint8_t bssid[6], const char *ssid, uint8_t rsn_flags,
                                uint8_t sec_flags, uint8_t ch, int8_t rssi, uint8_t ies)
{
    return frame(PHAROS_ST_BEACON, bssid, ssid, rsn_flags, sec_flags, ch, rssi, ies);
}

static void hear_n(pc_ap_t *ap, const pharos_ev_dot11_t *f, unsigned n)
{
    for (unsigned i = 0; i < n; i++) {
        pc_ap_observe(ap, f);
    }
}

static pc_ap_t row_of(const uint8_t bssid[6])
{
    pc_ap_t ap;
    memset(&ap, 0, sizeof ap);
    memcpy(ap.bssid, bssid, 6);
    return ap;
}

static bool is_open(const pc_ap_t *ap)
{
    pc_verdict_t v;
    pc_grade(ap, &v);
    return (v.caps_applied & PC_CAP_OPEN) != 0;
}

static bool is_wpa2(const pc_ap_t *ap)
{
    pc_verdict_t v;
    pc_grade(ap, &v);
    return v.grade != PC_GRADE_UNGRADED && !(v.caps_applied & (PC_CAP_OPEN | PC_CAP_WEP)) &&
           ap->rsn.has_rsn && ap->rsn.has_psk;
}

/* ---- a row's protection follows what the address is saying now ---------- */

static void test_census_posture_follows_the_air(void)
{
    banner("census: a network that stops asking for a key stops being graded as if it did");
    uint8_t b[6];
    mac(b, 0x3c, 0x84, 0x6a, 0xaa, 0xbb, 0xcc);
    const pharos_ev_dot11_t wpa2 = beacon(b, "HomeNet", WPA2_RSN, WPA2_SEC, 6, -55, 16);
    const pharos_ev_dot11_t open = beacon(b, "HomeNet", 0, 0, 6, -40, 9);
    pc_verdict_t v;

    /* THE MISSED ATTACK: protected, then open for ten minutes. */
    pc_ap_t ap = row_of(b);
    hear_n(&ap, &wpa2, 30);
    CHECK(is_wpa2(&ap), "thirty WPA2 beacons read WPA2");
    hear_n(&ap, &open, 6000);
    pc_grade(&ap, &v);
    CHECK(is_open(&ap) && v.grade == PC_GRADE_F,
          "an access point gone open is graded open (%s \"%s\")", pc_grade_name(v.grade),
          v.headline);
    CHECK(!ap.rsn.has_rsn && !ap.rsn.has_psk && !ap.privacy,
          "and the row no longer holds the key it used to ask for");

    /* ...and the way back: an owner who adds a key is believed. */
    hear_n(&ap, &wpa2, 40);
    CHECK(is_wpa2(&ap), "protection that comes back to stay is believed again");

    /* THE INNOCENT CASES. One beacon that lacks the element (a damaged
     * frame) takes nothing away... */
    ap = row_of(b);
    hear_n(&ap, &wpa2, 30);
    hear_n(&ap, &open, 1);
    CHECK(is_wpa2(&ap), "one beacon without the element changes nothing");
    hear_n(&ap, &wpa2, 200);
    hear_n(&ap, &open, 1);
    hear_n(&ap, &wpa2, 200);
    hear_n(&ap, &open, 1);
    hear_n(&ap, &wpa2, 5);
    CHECK(is_wpa2(&ap), "nor do three of them minutes apart");

    /* ...and one beacon that CARRIES a stray element adds nothing: an open
     * network stays open, and stays graded. */
    ap = row_of(b);
    hear_n(&ap, &open, 50);
    const pharos_ev_dot11_t stray = beacon(b, "HomeNet", PHAROS_RSN_F_PRESENT, 0, 6, -40, 10);
    hear_n(&ap, &stray, 1);
    hear_n(&ap, &open, 5000);
    pc_grade(&ap, &v);
    CHECK(is_open(&ap) && v.grade == PC_GRADE_F,
          "one stray element does not un-grade an open network (%s \"%s\")",
          pc_grade_name(v.grade), v.headline);

    /* A probe response never takes protection away: it is sent on request,
     * by whoever chooses to answer. */
    ap = row_of(b);
    hear_n(&ap, &wpa2, 30);
    const pharos_ev_dot11_t open_resp =
        frame(PHAROS_ST_PROBE_RESP, b, "HomeNet", 0, 0, 6, -40, 9);
    hear_n(&ap, &open_resp, 50);
    CHECK(is_wpa2(&ap), "fifty open probe responses do not open a WPA2 row");

    /* A network heard only in probe responses is still graded from them. */
    ap = row_of(b);
    const pharos_ev_dot11_t wpa2_resp =
        frame(PHAROS_ST_PROBE_RESP, b, "HomeNet", WPA2_RSN, WPA2_SEC, 6, -40, 9);
    hear_n(&ap, &wpa2_resp, 5);
    CHECK(is_wpa2(&ap), "probe responses alone still describe a network");
}

/* TWO TRANSMITTERS, ONE ADDRESS: the genuine access point and an open copy
 * wearing its address, both beaconing. The row must not stay protected just
 * because the genuine one keeps talking. */
static bool two_senders(const pc_ap_t *ap)
{
    pc_verdict_t v;
    pc_grade(ap, &v);
    return (v.notes & PC_NOTE_TWO_SENDERS) != 0;
}

static void test_census_two_senders_on_one_address(void)
{
    banner("census: an open copy beaconing beside the access point it copies");
    uint8_t b[6];
    mac(b, 0x3c, 0x84, 0x6a, 0xaa, 0xbb, 0xcc);
    const pharos_ev_dot11_t wpa2 = beacon(b, "HomeNet", WPA2_RSN, WPA2_SEC, 6, -55, 16);
    const pharos_ev_dot11_t open = beacon(b, "HomeNet", 0, 0, 6, -40, 9);

    /* Turn and turn about, the way two radios on one channel are heard. */
    pc_ap_t ap = row_of(b);
    hear_n(&ap, &wpa2, 30);
    for (unsigned i = 0; i < 20; i++) {
        pc_ap_observe(&ap, &open);
        pc_ap_observe(&ap, &wpa2);
    }
    CHECK(is_open(&ap), "the address is graded as the weaker of the two senders");
    CHECK(two_senders(&ap), "and the row says two senders are using it");

    /* The copy on another channel: three of one, three of the other, as a
     * hopping receiver hears them. The row must not flap between sweeps. */
    ap = row_of(b);
    hear_n(&ap, &wpa2, 30);
    unsigned flaps = 0;
    for (unsigned sweep = 0; sweep < 20; sweep++) {
        hear_n(&ap, &open, 3);
        if (!is_open(&ap)) flaps++;
        hear_n(&ap, &wpa2, 3);
        if (!is_open(&ap)) flaps++;
    }
    CHECK(flaps == 0, "heard in turns while hopping it stays open (%u of 40 readings did not)",
          flaps);
    CHECK(two_senders(&ap), "and is marked as two senders there too");

    /* The copy is one beacon in five (weak, or often missed). */
    ap = row_of(b);
    hear_n(&ap, &wpa2, 30);
    for (unsigned i = 0; i < 40; i++) {
        hear_n(&ap, &wpa2, 4);
        hear_n(&ap, &open, 1);
    }
    CHECK(is_open(&ap), "a copy heard one beacon in five is still found");

    /* The copy goes away: within a few seconds of beacons the row is the
     * genuine network again. */
    hear_n(&ap, &wpa2, 40);
    CHECK(is_wpa2(&ap), "and once it stops, the row is the genuine network again");
    CHECK(!two_senders(&ap), "with the mark gone");

    /* THE INNOCENT CASE: one access point reconfigured to open, for good.
     * That is a change, and one sender. */
    ap = row_of(b);
    hear_n(&ap, &wpa2, 30);
    hear_n(&ap, &open, 300);
    CHECK(is_open(&ap) && !two_senders(&ap), "a router that simply went open is one sender");

    /* Sentinel, same address, a later sweep that hears mostly the copy. */
    pc_ap_t at_adopt = row_of(b);
    hear_n(&at_adopt, &wpa2, 30);
    ps_baseline_t base;
    ps_adopt(&base, &at_adopt, 1, 1);
    pc_ap_t later = row_of(b);
    for (unsigned i = 0; i < 30; i++) {
        pc_ap_observe(&later, (i % 10u) == 0u ? &wpa2 : &open);
    }
    const ps_context_t camped = { .dwell_permil = 1000, .sweep_ms = 5000 };
    ps_verdict_t sv;
    ps_compare(&base, &later, 1, &camped, &sv);
    CHECK(sv.n_downgrade == 1 && sv.band == PS_BAND_INVESTIGATE,
          "Sentinel reports the baseline address now beaconing open (%s, %u downgrades)",
          ps_band_name(sv.band), sv.n_downgrade);
    /* ...and the unchanged router is still unchanged. */
    pc_ap_t same = row_of(b);
    hear_n(&same, &wpa2, 30);
    ps_compare(&base, &same, 1, &camped, &sv);
    CHECK(sv.n_findings == 0 && sv.band == PS_BAND_UNCHANGED, "an unchanged router is unchanged");

    /* Twin: a two-node estate, one node of which goes open. */
    uint8_t b2[6];
    mac(b2, 0x3c, 0x84, 0x6a, 0xaa, 0xbb, 0xdd);
    const pharos_ev_dot11_t node2 = beacon(b2, "HomeNet", WPA2_RSN, WPA2_SEC, 11, -60, 16);
    pc_ap_t g[2] = { row_of(b), row_of(b2) };
    hear_n(&g[0], &wpa2, 30);
    hear_n(&g[1], &node2, 30);
    pt_verdict_t tv;
    pt_worst(g, 2, NULL, NULL, NULL, &tv, NULL, NULL, NULL);
    CHECK(tv.band == PT_BAND_CONSISTENT, "two WPA2 nodes of one maker are one network (%s %u)",
          pt_band_name(tv.band), tv.score);
    hear_n(&g[0], &open, 300);
    hear_n(&g[1], &node2, 300);
    pt_worst(g, 2, NULL, NULL, NULL, &tv, NULL, NULL, NULL);
    CHECK((tv.families & PT_FAM_POSTURE) && tv.score >= 45u,
          "a node that went open is a posture finding (%s %u, posture %u)",
          pt_band_name(tv.band), tv.score, tv.c_posture);
}

/* ---- TKIP offered in the legacy WPA element ----------------------------- */

static void test_census_tkip_from_the_wpa_element(void)
{
    banner("census: TKIP offered in the WPA element caps the grade like TKIP anywhere");
    uint8_t b[6];
    mac(b, 0x3c, 0x84, 0x6a, 0x11, 0x22, 0x33);
    pc_verdict_t v;

    /* WPA/WPA2 mixed mode: an RSN element with CCMP, a WPA element with
     * TKIP. The receiver says so by setting PHAROS_SEC_F_TKIP beside
     * PHAROS_SEC_F_WPA1_IE. */
    pc_ap_t ap = row_of(b);
    const pharos_ev_dot11_t mixed =
        beacon(b, "OldRouter", WPA2_RSN,
               PHAROS_SEC_F_CCMP | PHAROS_SEC_F_WPA1_IE | PHAROS_SEC_F_TKIP, 6, -55, 14);
    hear_n(&ap, &mixed, 5);
    pc_grade(&ap, &v);
    CHECK((v.caps_applied & PC_CAP_TKIP) && v.grade == PC_GRADE_E,
          "mixed mode with TKIP in the WPA element stops at E (%s %u)", pc_grade_name(v.grade),
          v.score);
    CHECK(strstr(pc_grade_advice(&v), "TKIP") != NULL, "and the advice names it");

    /* The control: the same two elements, CCMP in both. */
    ap = row_of(b);
    const pharos_ev_dot11_t ccmp_both =
        beacon(b, "OldRouter", WPA2_RSN, PHAROS_SEC_F_CCMP | PHAROS_SEC_F_WPA1_IE, 6, -55, 14);
    hear_n(&ap, &ccmp_both, 5);
    pc_grade(&ap, &v);
    CHECK(!(v.caps_applied & PC_CAP_TKIP) && v.grade == PC_GRADE_D,
          "a WPA element that does not offer TKIP is not capped for it (%s %u)",
          pc_grade_name(v.grade), v.score);

    /* Original WPA alone, TKIP: the row says which cipher, and the grade
     * (already F) names both ceilings. */
    ap = row_of(b);
    const pharos_ev_dot11_t wpa1 =
        beacon(b, "OldRouter", PHAROS_RSN_F_PRIVACY, PHAROS_SEC_F_WPA1_IE | PHAROS_SEC_F_TKIP,
               6, -55, 12);
    hear_n(&ap, &wpa1, 5);
    pc_grade(&ap, &v);
    CHECK(ap.tkip_pairwise && !ap.ccmp_pairwise, "a WPA-only network's cipher is read (TKIP)");
    CHECK((v.caps_applied & PC_CAP_WPA1) && (v.caps_applied & PC_CAP_TKIP) &&
          v.grade == PC_GRADE_F, "and it is still an F for being original WPA");
}

/* ---- the table under a flood -------------------------------------------- */

enum { TCAP = 64 };
static pc_ap_t t_aps[TCAP];
static uint64_t t_last[TCAP];
static unsigned t_n;

static void t_reset(void)
{
    memset(t_aps, 0, sizeof t_aps);
    memset(t_last, 0, sizeof t_last);
    t_n = 0;
}

static void t_hear(const pharos_ev_dot11_t *f, uint64_t t)
{
    pc_ap_observe(&t_aps[pc_table_admit(t_aps, t_last, &t_n, TCAP, f->a2, t)], f);
}

static bool t_has(const uint8_t bssid[6])
{
    return pc_table_find(t_aps, t_n, bssid) < t_n;
}

static uint16_t dwell_camped(uint8_t ch, void *arg)
{
    (void)ch;
    (void)arg;
    return 1000;
}

static uint32_t s_rng = 0x1234567u;
static uint32_t rnd(void)
{
    s_rng = s_rng * 1664525u + 1013904223u;
    return s_rng >> 8;
}

/* One beacon of a flood: a new universally administered address and a new
 * name every time, the bare minimum of elements. */
static pharos_ev_dot11_t flood_beacon(void)
{
    uint8_t b[6];
    for (unsigned i = 0; i < 6; i++) {
        b[i] = (uint8_t)rnd();
    }
    b[0] &= 0xFCu;
    char name[8];
    for (unsigned i = 0; i < 6; i++) {
        name[i] = (char)('a' + rnd() % 26u);
    }
    name[6] = '\0';
    return beacon(b, name, 0, 0, 6, -40, 3);
}

static void flood_run(unsigned per_second, bool *genuine_kept, pt_verdict_t *after)
{
    t_reset();
    uint8_t gen[6], cpy[6];
    mac(gen, 0x3c, 0x84, 0x6a, 0xaa, 0xbb, 0xcc);
    mac(cpy, 0x02, 0xde, 0xad, 0xbe, 0xef, 0x01);
    const pharos_ev_dot11_t g = beacon(gen, "HomeNet", WPA2_RSN, WPA2_SEC, 1, -68, 14);
    const pharos_ev_dot11_t c = beacon(cpy, "HomeNet", 0, 0, 6, -38, 5);
    uint64_t t = 1000000ull;
    /* The sweep found both, and a street of twenty neighbours. */
    for (unsigned i = 0; i < 3; i++, t += 100000ull) {
        t_hear(&g, t);
    }
    for (unsigned k = 0; k < 20; k++) {
        uint8_t nb[6];
        mac(nb, 0x74, 0xac, 0xb9, 0x00, 0x01, (uint8_t)k);
        char nm[12];
        snprintf(nm, sizeof nm, "Flat-%02u", k);
        const pharos_ev_dot11_t e =
            beacon(nb, nm, WPA2_RSN, WPA2_SEC, (uint8_t)(1u + k % 11u), -75, 15);
        for (unsigned i = 0; i < 3; i++, t += 20000ull) {
            t_hear(&e, t);
        }
    }
    for (unsigned i = 0; i < 3; i++, t += 100000ull) {
        t_hear(&c, t);
    }
    /* Camped on the copy's channel to confirm it, as Twin does: fifteen
     * seconds of the copy's beacons and of the flood. */
    for (unsigned ms = 0; ms < 15000u; ms += 10u) {
        const uint64_t now = t + (uint64_t)ms * 1000ull;
        if (ms % 100u == 0u) {
            t_hear(&c, now);
        }
        const unsigned due = ((ms / 10u + 1u) * per_second) / 100u - ((ms / 10u) * per_second) / 100u;
        for (unsigned k = 0; k < due; k++) {
            const pharos_ev_dot11_t f = flood_beacon();
            t_hear(&f, now + 1u + k);
        }
    }
    *genuine_kept = t_has(gen);
    if (!pt_worst_heard(t_aps, t_last, t_n, t + 15000000ull, PT_FRESH_US, NULL, dwell_camped,
                        NULL, after, NULL, NULL, NULL)) {
        memset(after, 0, sizeof *after);
    }
}

static void test_census_table_holds_under_a_flood(void)
{
    banner("census: a flood of one-beacon networks does not push out the one being copied");
    static const unsigned rates[3] = { 0, 50, 200 };
    for (unsigned i = 0; i < 3; i++) {
        bool kept = false;
        pt_verdict_t v;
        flood_run(rates[i], &kept, &v);
        CHECK(kept, "flood %u/s: the genuine access point's row is still held", rates[i]);
        CHECK(v.band == PT_BAND_TWIN_LIKELY, "flood %u/s: and the copy is still called (%s %u)",
              rates[i], pt_band_name(v.band), v.score);
    }
}

static void fill_graded(unsigned count, uint8_t tag, const char *prefix, uint64_t *t)
{
    for (unsigned k = 0; k < count; k++) {
        uint8_t nb[6];
        mac(nb, 0x74, 0xac, 0xb9, tag, 0x01, (uint8_t)k);
        char nm[16];
        snprintf(nm, sizeof nm, "%s-%02u", prefix, k);
        const pharos_ev_dot11_t e = beacon(nb, nm, WPA2_RSN, WPA2_SEC, 1, -75, 15);
        for (unsigned i = 0; i < 3; i++, *t += 20000ull) {
            t_hear(&e, *t);
        }
    }
}

static void test_census_table_still_turns_over(void)
{
    banner("census: a full table still makes room for networks that are really there");
    uint64_t t = 1000000ull;

    /* A table full of graded networks from the last street. Ten new ones
     * arrive together, their beacons interleaved. Every one must be let in
     * and stay long enough to be graded. */
    t_reset();
    fill_graded(TCAP, 0x10, "Old", &t);
    CHECK(t_n == TCAP, "the table is full");
    t += 30000000ull;
    uint8_t fresh[10][6];
    for (unsigned round = 0; round < 3; round++) {
        for (unsigned k = 0; k < 10; k++) {
            mac(fresh[k], 0x58, 0x11, 0x22, 0x20, 0x02, (uint8_t)k);
            char nm[16];
            snprintf(nm, sizeof nm, "New-%02u", k);
            const pharos_ev_dot11_t e = beacon(fresh[k], nm, WPA2_RSN, WPA2_SEC, 6, -60, 15);
            t_hear(&e, t += 10000ull);
        }
    }
    unsigned graded = 0;
    for (unsigned k = 0; k < 10; k++) {
        const unsigned i = pc_table_find(t_aps, t_n, fresh[k]);
        if (i < t_n && t_aps[i].beacons >= 3u) {
            graded++;
        }
    }
    CHECK(graded == 10u, "ten newcomers in a full table are all heard three times (%u)", graded);

    /* THE ROWS A TWIN VERDICT RESTS ON GO LAST. A full table whose two
     * least recently heard rows are a same-name pair: newcomers take the
     * place of single networks first. */
    t_reset();
    t = 1000000ull;
    uint8_t p1[6], p2[6];
    mac(p1, 0x3c, 0x84, 0x6a, 0xaa, 0xbb, 0xcc);
    mac(p2, 0x24, 0x0a, 0xc4, 0x10, 0x20, 0x31);
    const pharos_ev_dot11_t e1 = beacon(p1, "HomeNet", WPA2_RSN, WPA2_SEC, 1, -68, 14);
    const pharos_ev_dot11_t e2 = beacon(p2, "HomeNet", 0, 0, 6, -40, 5);
    for (unsigned i = 0; i < 3; i++) {
        t_hear(&e1, t += 20000ull);
        t_hear(&e2, t += 20000ull);
    }
    fill_graded(TCAP - 2, 0x30, "Flat", &t);
    CHECK(t_n == TCAP, "the table is full again");
    for (unsigned k = 0; k < 5; k++) {
        uint8_t nb[6];
        mac(nb, 0x58, 0x11, 0x22, 0x40, 0x03, (uint8_t)k);
        char nm[16];
        snprintf(nm, sizeof nm, "Cafe-%02u", k);
        const pharos_ev_dot11_t e = beacon(nb, nm, WPA2_RSN, WPA2_SEC, 6, -60, 15);
        for (unsigned i = 0; i < 3; i++) {
            t_hear(&e, t += 20000ull);
        }
        CHECK(t_has(nb), "newcomer %u is let in", k);
    }
    CHECK(t_has(p1) && t_has(p2),
          "the same-name pair outlasts single networks, though it was heard longest ago");

    /* ...but nothing is kept for ever: when every row left is one of a
     * group, the least recently heard still gives way to a newcomer. */
    t_reset();
    t = 1000000ull;
    for (unsigned k = 0; k < TCAP; k++) {
        uint8_t nb[6];
        mac(nb, 0x00, 0x0b, 0x86, 0x50, 0x04, (uint8_t)k);
        const pharos_ev_dot11_t e = beacon(nb, "Campus", WPA2_RSN, WPA2_SEC, 1, -70, 15);
        for (unsigned i = 0; i < 3; i++) {
            t_hear(&e, t += 20000ull);
        }
    }
    uint8_t late[6];
    mac(late, 0x58, 0x11, 0x22, 0x60, 0x05, 0x01);
    const pharos_ev_dot11_t le = beacon(late, "Late", WPA2_RSN, WPA2_SEC, 6, -60, 15);
    t_hear(&le, t += 20000ull);
    CHECK(t_n == TCAP && t_has(late), "a newcomer is never refused");
}

/* ---- Twin: whose address counts as odd ---------------------------------- */

static pc_ap_t member(const uint8_t bssid[6], const char *ssid, bool open, uint8_t ch,
                      int8_t rssi, uint8_t ies)
{
    pc_ap_t ap = row_of(bssid);
    const pharos_ev_dot11_t f = open ? beacon(bssid, ssid, 0, 0, ch, rssi, ies)
                                     : beacon(bssid, ssid, WPA2_RSN, WPA2_SEC, ch, rssi, ies);
    hear_n(&ap, &f, 30);
    return ap;
}

static pt_verdict_t judge(const pc_ap_t *g, unsigned n)
{
    const pt_context_t camped = { .dwell_permil = 1000 };
    pt_verdict_t v;
    pt_evaluate(g, n, NULL, &camped, &v);
    return v;
}

static void test_twin_an_open_copy_on_a_maker_address(void)
{
    banner("twin: an open copy on an address its maker issued");
    uint8_t gen[6], cpy[6], same[6], ext[6];
    mac(gen, 0x3c, 0x84, 0x6a, 0xaa, 0xbb, 0xcc);
    mac(cpy, 0x24, 0x0a, 0xc4, 0x10, 0x20, 0x31);  /* another maker, universally administered */
    mac(same, 0x3c, 0x84, 0x6a, 0xaa, 0xbb, 0xcd); /* the router's own maker */
    mac(ext, 0x50, 0xc7, 0xbf, 0x01, 0x02, 0x03);
    pt_verdict_t v;

    /* THE MISSED ATTACK: one WPA2 router, one open copy of its name built
     * by other hardware, in the room. */
    pc_ap_t g[2] = { member(gen, "HomeNet", false, 1, -60, 16),
                     member(cpy, "HomeNet", true, 6, -38, 8) };
    v = judge(g, 2);
    CHECK(v.families & PT_FAM_IDENTITY, "another maker's open radio on a protected name is odd");
    CHECK(v.band == PT_BAND_TWIN_LIKELY, "open, another maker, loud and built bare: called (%s %u)",
          pt_band_name(v.band), v.score);
    CHECK(memcmp(v.suspect, cpy, 6) == 0, "and the copy is the one named");

    /* Not loud: still a finding, and on three families. */
    g[1] = member(cpy, "HomeNet", true, 6, -62, 8);
    v = judge(g, 2);
    CHECK(v.score >= 45u && (v.families & PT_FAM_IDENTITY),
          "the same copy at the router's own level is a finding (%s %u)", pt_band_name(v.band),
          v.score);

    /* THE INNOCENT CASES. An open radio of the SAME maker (a guest network
     * left open on the same hardware) gets no identity points from this... */
    g[1] = member(same, "HomeNet", true, 6, -38, 8);
    v = judge(g, 2);
    CHECK(v.c_identity == 0, "an open sibling from the same maker earns no identity points (%u)",
          v.c_identity);
    /* ...two PROTECTED radios of different makers (a router and somebody's
     * extender) are not accused... */
    g[1] = member(ext, "HomeNet", false, 6, -38, 8);
    v = judge(g, 2);
    CHECK(v.c_identity == 0 && v.band <= PT_BAND_MIXED,
          "a protected extender from another maker is not accused (%s %u)", pt_band_name(v.band),
          v.score);
    /* ...and two open radios of different makers are just an open network. */
    g[0] = member(gen, "HomeNet", true, 1, -60, 16);
    g[1] = member(cpy, "HomeNet", true, 6, -38, 8);
    v = judge(g, 2);
    CHECK(v.c_identity == 0 && v.band < PT_BAND_ANOMALOUS,
          "two open radios of different makers are not a twin (%s %u)", pt_band_name(v.band),
          v.score);
}

static void test_twin_an_estate_of_local_addresses(void)
{
    banner("twin: an estate that is all locally administered addresses");
    static const uint8_t ch[4] = { 1, 6, 6, 11 };
    static const int8_t near0[4] = { -45, -72, -70, -75 };
    pc_ap_t g[5];
    pt_verdict_t v;

    /* THE FALSE ALARM: four identical WPA2 nodes, every address with the
     * local bit, standing beside the lowest one. */
    for (unsigned i = 0; i < 4; i++) {
        uint8_t b[6];
        mac(b, 0x06, 0x0b, 0x86, 0x40, (uint8_t)(0x10 + i), 0x11);
        g[i] = member(b, "Cafe-Guest", false, ch[i], near0[i], 18);
    }
    v = judge(g, 4);
    CHECK(v.c_identity == 0 && !(v.families & PT_FAM_IDENTITY),
          "a bit every member has singles nobody out (identity %u)", v.c_identity);
    CHECK(v.score < 45u, "and the estate is not a finding (%s %u)", pt_band_name(v.band), v.score);

    /* THE ATTACK IT MUST STILL CATCH: an open copy joins that estate. Its
     * address is local too, so the bit says nothing - but its prefix is
     * not the estate's. */
    uint8_t cpy[6];
    mac(cpy, 0x02, 0xde, 0xad, 0xbe, 0xef, 0x01);
    g[4] = member(cpy, "Cafe-Guest", true, 6, -38, 5);
    v = judge(g, 5);
    CHECK(v.band == PT_BAND_TWIN_LIKELY && memcmp(v.suspect, cpy, 6) == 0,
          "an open copy among local addresses is still called (%s %u)", pt_band_name(v.band),
          v.score);

    /* The same copy from a stock board that kept its factory address. It
     * is the only maker-issued address in the group, and that must not be
     * what turns the estate's own addresses into the made-up ones. */
    uint8_t stock[6];
    mac(stock, 0x24, 0x0a, 0xc4, 0x10, 0x20, 0x31);
    g[4] = member(stock, "Cafe-Guest", true, 6, -38, 5);
    v = judge(g, 5);
    CHECK(v.band == PT_BAND_TWIN_LIKELY && memcmp(v.suspect, stock, 6) == 0,
          "an open copy on a factory address is the one named, not a node (%s %u, %02x:..:%02x)",
          pt_band_name(v.band), v.score, v.suspect[0], v.suspect[5]);
    CHECK(!(v.notes & PT_NOTE_LOCAL_MAC), "and nobody's address is called made up");
    g[4] = member(cpy, "Cafe-Guest", true, 6, -38, 5);

    /* And a made-up address among addresses makers issued still counts. */
    for (unsigned i = 0; i < 4; i++) {
        uint8_t b[6];
        mac(b, 0x00, 0x0b, 0x86, 0x40, (uint8_t)(0x10 + i), 0x11);
        g[i] = member(b, "Cafe-Guest", false, ch[i], near0[i], 18);
    }
    v = judge(g, 5);
    CHECK((v.notes & PT_NOTE_LOCAL_MAC) && v.band == PT_BAND_TWIN_LIKELY,
          "a made-up address among issued ones is still evidence (%s %u)", pt_band_name(v.band),
          v.score);
}

/* ---- Twin: a name on more radios than one group holds ------------------- */

static void test_twin_a_name_on_many_radios(void)
{
    banner("twin: the odd radio is judged however many carry the name");
    static pc_ap_t aps[TCAP];
    pt_verdict_t v;
    unsigned sus = 0;
    static const unsigned sizes[3] = { 15, 16, 24 };
    uint8_t cpy[6];
    mac(cpy, 0x02, 0xde, 0xad, 0xbe, 0xef, 0x01);

    for (unsigned s = 0; s < 3; s++) {
        const unsigned genuine = sizes[s];
        memset(aps, 0, sizeof aps);
        unsigned n = 0;
        for (unsigned i = 0; i < genuine; i++) {
            uint8_t b[6];
            mac(b, 0x00, 0x0b, 0x86, 0x40, (uint8_t)(i / 4u), (uint8_t)(0x10u * (i % 4u)));
            aps[n++] = member(b, "CampusNet", false, (uint8_t)(1u + 5u * (i % 3u)), -72, 18);
        }
        /* Nothing wrong yet, whatever the size. */
        pt_worst(aps, n, NULL, NULL, NULL, &v, NULL, NULL, NULL);
        CHECK(v.band == PT_BAND_CONSISTENT, "%u radios on one name are one estate (%s %u)",
              genuine, pt_band_name(v.band), v.score);
        /* The copy arrives after the estate was learned: the last row. */
        aps[n++] = member(cpy, "CampusNet", true, 6, -35, 5);
        pt_worst(aps, n, NULL, NULL, NULL, &v, NULL, NULL, &sus);
        CHECK(v.band == PT_BAND_TWIN_LIKELY,
              "%u genuine radios and one open copy: called (%s %u)", genuine,
              pt_band_name(v.band), v.score);
        CHECK(sus == n - 1u && memcmp(v.suspect, cpy, 6) == 0, "and the copy is the suspect");
    }

    /* A migration: twenty WPA2 radios heard first, five WPA3 ones after.
     * The gap between them is seen although the first sixteen rows agree. */
    memset(aps, 0, sizeof aps);
    unsigned n = 0;
    for (unsigned i = 0; i < 25; i++) {
        uint8_t b[6];
        mac(b, 0x00, 0x0b, 0x86, 0x41, (uint8_t)i, 0x10);
        const uint8_t rsn = (i < 20u) ? WPA2_RSN
                                      : (uint8_t)(PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_SAE |
                                                  PHAROS_RSN_F_PRIVACY | PHAROS_RSN_F_MFP_CAPABLE |
                                                  PHAROS_RSN_F_MFP_REQUIRED);
        aps[n] = row_of(b);
        const pharos_ev_dot11_t f = beacon(b, "CampusNet", rsn, WPA2_SEC, 6, -70, 18);
        hear_n(&aps[n], &f, 30);
        n++;
    }
    pt_worst(aps, n, NULL, NULL, NULL, &v, NULL, NULL, NULL);
    /* Mixed is said of the estate, and of no one radio in it: the weakest
     * of twenty alike asks for no less than nineteen siblings do. */
    CHECK(v.best_grade_score > v.worst_grade_score && v.band == PT_BAND_MIXED &&
              !(v.families & PT_FAM_POSTURE),
          "a mixed estate of 25 is seen as mixed (%u vs %u, %s, posture %u)",
          v.worst_grade_score, v.best_grade_score, pt_band_name(v.band), v.c_posture);
    CHECK(v.band < PT_BAND_TWIN_LIKELY, "and a migration is not an alarm (%s %u)",
          pt_band_name(v.band), v.score);
}

/* ---- Sentinel ----------------------------------------------------------- */

static unsigned office(pc_ap_t *aps, unsigned radios)
{
    static const char *const names[4] = { "Corp", "Corp-Guest", "Corp-IoT", "eduroam" };
    unsigned n = 0;
    for (unsigned a = 0; n < radios; a++) {
        for (unsigned s = 0; s < 4 && n < radios; s++) {
            uint8_t b[6];
            mac(b, (uint8_t)(s ? (0x02u | (s << 2)) : 0x00u), 0x0b, 0x86, 0x40, (uint8_t)a, 0x10);
            const bool guest = (s == 1u), ent = (s == 0u || s == 3u);
            const uint8_t rsn = guest ? 0u
                : (uint8_t)(PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PRIVACY | PHAROS_RSN_F_MFP_CAPABLE |
                            (ent ? 0u : PHAROS_RSN_F_PSK));
            const uint8_t sec = guest ? 0u
                : (uint8_t)(PHAROS_SEC_F_CCMP | (ent ? PHAROS_SEC_F_AKM_8021X : 0u));
            aps[n] = row_of(b);
            const pharos_ev_dot11_t f =
                beacon(b, names[s], rsn, sec, (uint8_t)(1u + 5u * (a % 3u)), -70, 18);
            hear_n(&aps[n], &f, 5);
            n++;
        }
    }
    return n;
}

static void test_sentinel_remembers_the_whole_table(void)
{
    banner("sentinel: a baseline as large as the table it is adopted from");
    static pc_ap_t aps[96];
    static ps_baseline_t base;
    static ps_verdict_t v;
    const ps_context_t hopping = { .dwell_permil = 77, .sweep_ms = 5000 };
    const ps_context_t camped = { .dwell_permil = 1000, .sweep_ms = 5000 };

    /* THE FALSE ALARM: sixty radios in view, adopted, compared at once. */
    unsigned n = office(aps, 60);
    ps_adopt(&base, aps, n, 1);
    (void)ps_learn(&base, aps, n);
    ps_compare(&base, aps, n, &hopping, &v);
    CHECK(v.n_new == 0 && v.band == PS_BAND_UNCHANGED,
          "sixty radios adopted and unchanged read unchanged (%s, %u new)", ps_band_name(v.band),
          v.n_new);
    ps_compare(&base, aps, n, &camped, &v);
    CHECK(v.n_findings == 0, "camped as well (%u findings)", v.n_findings);

    /* THE ATTACK IT MUST STILL CATCH: a sixty-first radio, open, wearing a
     * name the baseline owns. */
    uint8_t cpy[6];
    mac(cpy, 0x24, 0x0a, 0xc4, 0x10, 0x20, 0x31);
    aps[n] = member(cpy, "Corp", true, 6, -40, 5);
    ps_compare(&base, aps, n + 1u, &camped, &v);
    CHECK(v.n_new == 1 && (v.notes & PS_NOTE_SSID_REUSE) && v.band >= PS_BAND_NOTABLE,
          "a new open radio on an adopted name is still reported (%s, %u new)",
          ps_band_name(v.band), v.n_new);
    CHECK(!base.truncated && !(v.notes & PS_NOTE_BASELINE_CUT), "nothing was left out of it");

    /* MORE THAN IT CAN HOLD, should a caller ever have a larger table: the
     * radios left out are not reported as new, and the verdict says that
     * it cannot tell rather than that nothing changed. */
    n = office(aps, 96);
    CHECK(n > PS_MAX_BASELINE, "more radios than the baseline holds (%u)", n);
    ps_adopt(&base, aps, n, 1);
    CHECK(base.truncated && base.n == PS_MAX_BASELINE, "it knows it was cut short (%u)", base.n);
    ps_compare(&base, aps, n, &camped, &v);
    CHECK(v.n_new == 0 && v.n_findings == 0, "the ones left out are not new (%u new)", v.n_new);
    CHECK((v.notes & PS_NOTE_BASELINE_CUT) && strstr(v.headline, "as you left it") == NULL,
          "and the verdict does not claim the place is as it was (\"%s\")", v.headline);
    /* What it does hold is still compared. */
    const pharos_ev_dot11_t gone_open = beacon(aps[0].bssid, "Corp", 0, 0, 1, -70, 18);
    hear_n(&aps[0], &gone_open, 5);
    ps_compare(&base, aps, n, &camped, &v);
    CHECK(v.n_downgrade == 1 && v.band == PS_BAND_INVESTIGATE,
          "a remembered radio gone open is still a downgrade (%s)", ps_band_name(v.band));
    /* Learning past the end sets the same mark. */
    n = office(aps, 60);
    ps_adopt(&base, aps, n, 1);
    n = office(aps, 96);
    (void)ps_learn(&base, aps, n);
    CHECK(base.truncated && base.n == PS_MAX_BASELINE, "learning past the end is marked too");
}

static void test_sentinel_wps_heard_later_is_not_a_downgrade(void)
{
    banner("sentinel: a WPS element first heard in a later sweep is not a downgrade");
    uint8_t b[6];
    mac(b, 0x3c, 0x84, 0x6a, 0x11, 0x22, 0x33);
    const pharos_ev_dot11_t bcn = beacon(b, "HomeNet", WPA2_RSN, WPA2_SEC, 6, -60, 15);
    const pharos_ev_dot11_t resp = frame(PHAROS_ST_PROBE_RESP, b, "HomeNet",
                                         WPA2_RSN | PHAROS_RSN_F_WPS, WPA2_SEC, 6, -60, 16);
    const ps_context_t hopping = { .dwell_permil = 77, .sweep_ms = 5000 };
    static ps_baseline_t base;
    static ps_verdict_t v;

    /* THE FALSE ALARM: beacons only at adoption; later, a phone scanned and
     * the router's probe response (which carries WPS) was heard too. */
    pc_ap_t at_adopt = row_of(b);
    hear_n(&at_adopt, &bcn, 5);
    ps_adopt(&base, &at_adopt, 1, 1);
    pc_ap_t later = row_of(b);
    hear_n(&later, &bcn, 5);
    hear_n(&later, &resp, 1);
    CHECK(later.wps_present, "the later sweep did hear WPS");
    ps_compare(&base, &later, 1, &hopping, &v);
    CHECK(v.n_downgrade == 0 && v.band == PS_BAND_UNCHANGED,
          "the same router is not weaker for it (%s, %u downgrades)", ps_band_name(v.band),
          v.n_downgrade);
    CHECK(v.notes & PS_NOTE_WPS_HEARD, "it is a note that WPS is now heard");

    /* The other way round is not an upgrade either. */
    ps_adopt(&base, &later, 1, 1);
    ps_compare(&base, &at_adopt, 1, &hopping, &v);
    CHECK(v.n_upgrade == 0 && v.n_findings == 0, "nor stronger when WPS goes unheard (%u)",
          v.n_upgrade);

    /* THE DOWNGRADES IT MUST STILL CATCH, with the same WPS noise on top:
     * the key dropped, and the cipher weakened. */
    ps_adopt(&base, &at_adopt, 1, 1);
    pc_ap_t opened = row_of(b);
    const pharos_ev_dot11_t open_bcn = beacon(b, "HomeNet", 0, 0, 6, -60, 9);
    hear_n(&opened, &open_bcn, 5);
    hear_n(&opened, &resp, 1); /* a probe response cannot put the key back */
    ps_compare(&base, &opened, 1, &hopping, &v);
    CHECK(v.n_downgrade == 1, "a network gone open is a downgrade (%u)", v.n_downgrade);

    pc_ap_t tkip = row_of(b);
    const pharos_ev_dot11_t tkip_bcn =
        beacon(b, "HomeNet", WPA2_RSN, PHAROS_SEC_F_CCMP | PHAROS_SEC_F_TKIP, 6, -60, 15);
    hear_n(&tkip, &tkip_bcn, 5);
    ps_compare(&base, &tkip, 1, &hopping, &v);
    CHECK(v.n_downgrade == 1, "TKIP switched on is a downgrade (%u)", v.n_downgrade);
}

/* ---- Skew --------------------------------------------------------------- */

static uint64_t tsf_of(uint64_t boot_off, int ppm, uint64_t us)
{
    return boot_off + us + (uint64_t)(((int64_t)us * ppm) / 1000000);
}

static void test_skew_two_clocks_on_one_address(void)
{
    banner("skew: two clocks behind one address at the same time");
    uint8_t b[6];
    mac(b, 0xf4, 0x92, 0xbf, 0x12, 0x34, 0x56);
    static psk_engine_t e;
    psk_verdict_t v;
    const uint64_t day = 86400000000ull;

    /* THE MISSED ATTACK: the genuine access point (up a day, +11 ppm), then
     * a clone beaconing beside it (up forty seconds, -38 ppm). */
    psk_reset(&e);
    uint64_t us = 0;
    for (; us < 120000000ull; us += 102400ull) {
        psk_observe(&e, b, tsf_of(day, 11, us), 5000000ull + us);
    }
    psk_evaluate(&e, b, &v);
    CHECK(v.have_skew && !psk_any_changed(&e), "the genuine one alone is measured, not accused");
    for (; us < 180000000ull; us += 102400ull) {
        psk_observe(&e, b, tsf_of(day, 11, us), 5000000ull + us);
        psk_observe(&e, b, tsf_of(40000000ull, -38, us + 51200ull), 5000000ull + us + 51200ull);
    }
    CHECK(psk_any_changed(&e), "two timelines taking turns light the clock evidence");
    uint8_t who[6] = { 0 };
    CHECK(psk_first_changed(&e, &v, who) && v.two_clocks && !v.changed &&
              memcmp(who, b, 6) == 0,
          "reported as two clocks at once on that address, not as a rate that changed");

    /* The same two, on different channels: heard a few beacons at a time. */
    psk_reset(&e);
    for (us = 0; us < 120000000ull; us += 102400ull) {
        const bool on_clone = ((us / 2000000ull) % 2ull) == 1ull;
        if (on_clone) {
            psk_observe(&e, b, tsf_of(40000000ull, -38, us), 5000000ull + us);
        } else {
            psk_observe(&e, b, tsf_of(day, 11, us), 5000000ull + us);
        }
    }
    CHECK(psk_any_changed(&e), "and so do two timelines heard in turns while hopping");

    /* THE INNOCENT CASES. A reboot: the clock restarts, the crystal is the
     * same. It is measured again and nobody is accused. */
    psk_reset(&e);
    for (us = 0; us < 120000000ull; us += 102400ull) {
        psk_observe(&e, b, tsf_of(day, 11, us), 5000000ull + us);
    }
    const uint64_t boot = us;
    for (; us < 300000000ull; us += 102400ull) {
        psk_observe(&e, b, tsf_of(1000000ull, 11, us - boot), 5000000ull + us);
    }
    psk_evaluate(&e, b, &v);
    CHECK(!psk_any_changed(&e), "a reboot on the same crystal accuses nobody");
    CHECK(v.have_skew && v.ppm > 0 && v.ppm < 25, "and the rate is measured again (%d ppm)",
          (int)v.ppm);

    /* Three reboots inside a minute (a router that keeps falling over):
     * each is a new timeline, none is a return to an old one. */
    psk_reset(&e);
    for (us = 0; us < 120000000ull; us += 102400ull) {
        const uint64_t since_boot = us % 15000000ull;
        psk_observe(&e, b, tsf_of(1000000ull, 11, since_boot), 5000000ull + us);
    }
    CHECK(!psk_any_changed(&e), "a router that keeps restarting is not two radios");

    /* One beacon with a timestamp from nowhere, then the same clock again. */
    psk_reset(&e);
    for (us = 0; us < 200000000ull; us += 102400ull) {
        const bool stray = (us / 102400ull) == 700ull;
        psk_observe(&e, b, stray ? 77777777777ull : tsf_of(day, 11, us), 5000000ull + us);
    }
    CHECK(!psk_any_changed(&e), "one stray timestamp is not a second radio");

    /* Two of them a few seconds apart, each from somewhere different. */
    psk_reset(&e);
    for (us = 0; us < 200000000ull; us += 102400ull) {
        const uint64_t k = us / 102400ull;
        const uint64_t t = (k == 700ull) ? 77777777777ull
                         : (k == 730ull) ? 31313131313ull
                                         : tsf_of(day, 11, us);
        psk_observe(&e, b, t, 5000000ull + us);
    }
    CHECK(!psk_any_changed(&e), "nor are two strays from two different nowheres");

    /* A clock that comes back after a long time away is not "in turns":
     * away for two minutes, back, away for two minutes, back. */
    psk_reset(&e);
    for (us = 0; us < 600000000ull; us += 102400ull) {
        const bool away = ((us / 120000000ull) % 2ull) == 1ull;
        psk_observe(&e, b, tsf_of(away ? 40000000ull : day, 11, us), 5000000ull + us);
    }
    CHECK(!psk_any_changed(&e), "timelines minutes apart are not called two at once");
}

static void skew_feed(psk_engine_t *e, const uint8_t b[6], int ppm, uint64_t boot_off,
                      uint64_t from_s, uint64_t to_s)
{
    for (uint64_t ms = from_s * 1000ull; ms < to_s * 1000ull; ms += 102ull) {
        psk_observe(e, b, tsf_of(boot_off, ppm, ms * 1000ull), 5000000ull + ms * 1000ull);
    }
}

static void test_skew_table_follows_the_place(void)
{
    banner("skew: the clock table is not the first sixteen radios heard since boot");
    static psk_engine_t e;
    psk_verdict_t v;
    uint8_t home[6];
    mac(home, 0xf4, 0x92, 0xbf, 0x12, 0x34, 0x56);

    /* THE MISSED ATTACK: sixteen radios heard at the door, then the device
     * is carried to the place that matters, where a seventeenth changes
     * crystal. */
    psk_reset(&e);
    for (unsigned i = 0; i < PSK_MAX_APS; i++) {
        uint8_t b[6];
        mac(b, 0x3c, 0x84, 0x6a, 0x00, 0x00, (uint8_t)i);
        skew_feed(&e, b, 5, 9000000000ull + i, 0, 2);
    }
    skew_feed(&e, home, 12, 7000000000ull, 200, 320);
    psk_evaluate(&e, home, &v);
    CHECK(v.have_skew, "a radio met after the table filled is measured (samples %u)", v.samples);
    skew_feed(&e, home, -45, 7000000000ull, 320, 560);
    psk_evaluate(&e, home, &v);
    CHECK(v.changed, "and its change of crystal is found");
    CHECK(e.n <= PSK_MAX_APS, "the table is still bounded (%u)", e.n);

    /* THE INNOCENT CASE: sixteen radios that are all still here keep their
     * rows. Newcomers wait; a measurement in progress is not thrown away. */
    psk_reset(&e);
    for (uint64_t s = 0; s < 120; s++) {
        for (unsigned i = 0; i < PSK_MAX_APS + 8u; i++) {
            uint8_t b[6];
            mac(b, 0x3c, 0x84, 0x6a, 0x00, 0x01, (uint8_t)i);
            const uint64_t us = s * 1000000ull + i * 1000ull;
            psk_observe(&e, b, tsf_of(9000000000ull + i, 5, us), 5000000ull + us);
        }
    }
    unsigned ready = 0, measuring = 0;
    psk_progress(&e, &ready, &measuring);
    CHECK(ready == PSK_MAX_APS, "sixteen live radios are all still measured (%u ready)", ready);

    /* A FINDING IS NOT GIVEN UP FOR A NEWCOMER. One address showed two
     * clocks; then all sixteen fall silent and seventeen new ones arrive. */
    psk_reset(&e);
    for (uint64_t us = 0; us < 5000000ull; us += 102400ull) {
        psk_observe(&e, home, tsf_of(86400000000ull, 11, us), 5000000ull + us);
        psk_observe(&e, home, tsf_of(40000000ull, -38, us + 51200ull), 5000000ull + us + 51200ull);
    }
    CHECK(psk_any_changed(&e), "two clocks on one address");
    for (unsigned i = 1; i < PSK_MAX_APS; i++) {
        uint8_t b[6];
        mac(b, 0x3c, 0x84, 0x6a, 0x00, 0x02, (uint8_t)i);
        skew_feed(&e, b, 5, 9000000000ull + i, 6, 8);
    }
    for (unsigned i = 0; i < PSK_MAX_APS + 1u; i++) {
        uint8_t b[6];
        mac(b, 0x3c, 0x84, 0x6a, 0x00, 0x03, (uint8_t)i);
        skew_feed(&e, b, 5, 9000000000ull + i, 400, 402);
    }
    psk_evaluate(&e, home, &v);
    CHECK(v.two_clocks && psk_any_changed(&e), "the finding outlives the turnover");
    uint8_t last[6];
    mac(last, 0x3c, 0x84, 0x6a, 0x00, 0x03, (uint8_t)(PSK_MAX_APS - 2u));
    psk_evaluate(&e, last, &v);
    CHECK(v.samples > 0, "and the silent rows around it were handed on (%u)", v.samples);
}

/* ---- the drill ---------------------------------------------------------- */

static void test_range_twin_on_a_maker_address(void)
{
    banner("range: the evil-twin drill, with the copy on an address a maker issued");
    pr_range_t r;
    pr_config_t c;
    memset(&c, 0, sizeof c);
    c.scenario = PR_SCENARIO_EVIL_TWIN;
    c.seed = 0xBEEF;
    c.dwell_permil = 1000;
    c.intensity = 1000;
    pr_range_init(&r, &c);
    CHECK((r.twin_bssid[0] & 0x02u) == 0u, "the copy's address is universally administered");
    CHECK(memcmp(r.twin_bssid, r.ap_bssid, 3) != 0, "and not the genuine maker's");

    /* Judged after every beacon, as the lens judges on every tick. The
     * drill's signal levels jitter by three decibels each way, so on the odd
     * beacon the copy is not quite eighteen louder and the verdict rests on
     * the other three facts alone: open among protected, another maker's
     * address, a beacon built differently. That is 68, one family short of
     * nothing and two points short of the alarm, so the promise is "called,
     * and nearly always", not "called on every frame". */
    t_reset();
    pharos_event_t ev;
    unsigned frames = 0, judged = 0, likely = 0, low = 0, wrong = 0;
    pt_verdict_t v;
    while (pr_range_next(&r, &ev)) {
        t_hear(&ev.u.dot11, ev.t_us);
        frames++;
        unsigned sus = 0;
        if (frames < 8u || !pt_worst(t_aps, t_n, NULL, dwell_camped, NULL, &v, NULL, NULL, &sus)) {
            continue;
        }
        judged++;
        likely += v.band == PT_BAND_TWIN_LIKELY;
        low += v.band < PT_BAND_ANOMALOUS;
        wrong += memcmp(t_aps[sus].bssid, r.twin_bssid, 6) != 0;
    }
    CHECK(frames == 120u, "the same 120 beacons as the drill it is a variant of (%u)", frames);
    CHECK(judged > 100u, "judged throughout (%u)", judged);
    CHECK(likely * 4u >= judged * 3u, "camped, it is called (%u of %u verdicts)", likely, judged);
    CHECK(low == 0u, "and is never less than ANOMALOUS (%u)", low);
    CHECK(wrong == 0u, "and the copy is always the suspect (%u)", wrong);

    /* The same seed below full intensity is the drill as it always was. */
    pr_range_t was;
    c.intensity = 800;
    pr_range_init(&was, &c);
    CHECK((was.twin_bssid[0] & 0x02u) != 0u, "below full intensity the made-up address stays");
}

/* ==== Twin: who is asking for less, reproduced 2026-12-22 ================
 *
 * "Asks for less than its siblings" was measured over the GROUP: the gap
 * between the best and worst grade in it, plus twelve if some member had
 * 802.11w and some had not, plus twelve if some offered WPA3 and some did
 * not. None of that is about the radio being accused.
 *
 * So a home router in WPA3 transition mode with a WPA2 extender beside it -
 * a different maker's box, on a derived address, in the room, built
 * differently, which is to say an extender - read TWIN LIKELY 83. The
 * extender asks for nothing the router does not: transition mode IS the
 * router accepting WPA2, without 802.11w, from anyone who wants it. And a
 * new mesh node that asks for MORE than an old router was accused on the
 * strength of the old router's weakness. */
#define WPA3T_RSN (PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK | PHAROS_RSN_F_SAE | \
                   PHAROS_RSN_F_MFP_CAPABLE | PHAROS_RSN_F_PRIVACY)
#define WPA3_RSN  (PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_SAE | PHAROS_RSN_F_MFP_CAPABLE | \
                   PHAROS_RSN_F_MFP_REQUIRED | PHAROS_RSN_F_PRIVACY)

static pc_ap_t member_as(const uint8_t bssid[6], uint8_t rsn, uint8_t ch, int8_t rssi,
                         uint8_t ies)
{
    pc_ap_t ap = row_of(bssid);
    const pharos_ev_dot11_t f = rsn ? beacon(bssid, "HomeNet", rsn, WPA2_SEC, ch, rssi, ies)
                                    : beacon(bssid, "HomeNet", 0, 0, ch, rssi, ies);
    hear_n(&ap, &f, 30);
    return ap;
}

static pt_verdict_t judge_with(const pc_ap_t *g, unsigned n, const pt_profile_t *prof)
{
    const pt_context_t camped = { .dwell_permil = 1000 };
    pt_verdict_t v;
    pt_evaluate(g, n, prof, &camped, &v);
    return v;
}

static void test_twin_an_extender_is_not_a_downgrade(void)
{
    banner("twin: asking for less is about the radio accused, not the group");
    uint8_t router[6], box[6];
    mac(router, 0x3c, 0x84, 0x6a, 0xaa, 0xbb, 0xcc);
    mac(box, 0x52, 0xc7, 0xbf, 0x01, 0x02, 0x03); /* a derived, local address */
    pt_verdict_t v;

    /* The home: router in transition mode, WPA2 extender in the room. */
    pc_ap_t home[2] = { member_as(router, WPA3T_RSN, 1, -62, 22),
                        member_as(box, WPA2_RSN, 1, -40, 14) };
    v = judge(home, 2);
    CHECK(!(v.families & PT_FAM_POSTURE) && v.c_posture == 0,
          "a WPA2 extender beside a transition-mode router asks for no less (posture %u)",
          v.c_posture);
    CHECK(v.band < PT_BAND_TWIN_LIKELY, "and is not called a twin: %s %u",
          pt_band_name(v.band), v.score);
    /* The two do differ, and that is still said - of the estate. */
    {
        uint8_t alike[6];
        mac(alike, 0x3c, 0x84, 0x6a, 0xaa, 0xbb, 0xd0);
        pc_ap_t plain[2] = { member_as(router, WPA3T_RSN, 1, -62, 22),
                             member_as(alike, WPA2_RSN, 1, -62, 22) };
        v = judge(plain, 2);
        CHECK(v.band == PT_BAND_MIXED && v.families == 0 && !(v.notes & PT_NOTE_ROAMING),
              "transition mode beside WPA2, nothing else odd: %s %u (families 0x%02x)",
              pt_band_name(v.band), v.score, v.families);
        /* Found by the fuzzer, 2026-12-23: what is published is never above
         * the raw score it was made from. */
        CHECK(v.score <= v.raw_score && v.score <= v.ceiling,
              "and what is published is not above what was found (%u, raw %u)", v.score,
              v.raw_score);
        pc_ap_t same[2] = { member_as(router, WPA2_RSN, 1, -62, 22),
                            member_as(alike, WPA2_RSN, 1, -62, 22) };
        v = judge(same, 2);
        CHECK(v.band == PT_BAND_CONSISTENT && (v.notes & PT_NOTE_ROAMING),
              "two alike: %s %u", pt_band_name(v.band), v.score);
    }

    /* An old WPA2 router and a new mesh node that asks for MORE. */
    pc_ap_t mesh[2] = { member_as(router, WPA2_RSN, 1, -62, 22),
                        member_as(box, WPA3T_RSN, 1, -40, 14) };
    v = judge(mesh, 2);
    CHECK(memcmp(v.suspect, box, 6) == 0, "premise: the new node is the odd address");
    CHECK(!(v.families & PT_FAM_POSTURE) && v.c_posture == 0,
          "a node that asks for more than its sibling is not asking for less (posture %u)",
          v.c_posture);
    CHECK(v.band < PT_BAND_TWIN_LIKELY, "and is not called a twin: %s %u",
          pt_band_name(v.band), v.score);

    /* ...and one that asks for a great deal more: WPA3 only. */
    pc_ap_t mesh3[2] = { member_as(router, WPA2_RSN, 1, -62, 22),
                         member_as(box, WPA3_RSN, 1, -40, 14) };
    v = judge(mesh3, 2);
    CHECK(memcmp(v.suspect, box, 6) == 0 && v.c_posture == 0,
          "a WPA3-only node beside a WPA2 router: posture %u", v.c_posture);

    /* THE TWINS: what the genuine network would never accept. A WPA3-only
     * router, and a copy that takes WPA2... */
    pc_ap_t down[2] = { member_as(router, WPA3_RSN, 1, -62, 22),
                        member_as(box, WPA2_RSN, 1, -40, 14) };
    v = judge(down, 2);
    CHECK((v.families & PT_FAM_POSTURE) && v.band == PT_BAND_TWIN_LIKELY,
          "WPA3-only, and a copy that takes WPA2: %s %u (posture %u)", pt_band_name(v.band),
          v.score, v.c_posture);
    /* ...or a copy in transition mode, which takes WPA2 just the same... */
    pc_ap_t down2[2] = { member_as(router, WPA3_RSN, 1, -62, 22),
                         member_as(box, WPA3T_RSN, 1, -40, 14) };
    v = judge(down2, 2);
    CHECK((v.families & PT_FAM_POSTURE) && v.band == PT_BAND_TWIN_LIKELY,
          "WPA3-only, and a copy in transition mode: %s %u (posture %u)",
          pt_band_name(v.band), v.score, v.c_posture);
    /* ...and the classic: no key at all. */
    pc_ap_t open[2] = { member_as(router, WPA3T_RSN, 1, -62, 22),
                        member_as(box, 0, 1, -40, 14) };
    v = judge(open, 2);
    CHECK(v.c_posture == 40 && v.band == PT_BAND_TWIN_LIKELY,
          "a transition-mode router and an open copy: %s %u (posture %u)",
          pt_band_name(v.band), v.score, v.c_posture);

    /* WHO IS NAMED. A router, its own mesh node on a derived address, and
     * an open copy on another maker's factory address. The node's address
     * weighs more than the copy's (made up, 18, against another maker,
     * 16), so the owner's own node was named as the twin, and "the copy at
     * <address>" on the glass was their own hardware. A radio that needs
     * no key on a name that does is the one accused, whatever its address. */
    {
        uint8_t node[6], cpy[6];
        mac(node, 0x3e, 0x84, 0x6a, 0xaa, 0xbb, 0xcd);  /* derived from the router's */
        mac(cpy, 0x24, 0x0a, 0xc4, 0x10, 0x20, 0x31);   /* another maker's */
        pc_ap_t g3[3] = { member_as(router, WPA2_RSN, 1, -62, 22),
                          member_as(node, WPA2_RSN, 1, -58, 22),
                          member_as(cpy, 0, 6, -38, 8) };
        v = judge(g3, 3);
        CHECK(memcmp(v.suspect, cpy, 6) == 0,
              "router, its mesh node and an open copy: the copy is the one named "
              "(named %02x:..:%02x)", v.suspect[0], v.suspect[5]);
        CHECK(v.band == PT_BAND_TWIN_LIKELY && v.c_posture == 40, "and it is called: %s %u",
              pt_band_name(v.band), v.score);
        CHECK(v.c_identity == 16 && !(v.notes & PT_NOTE_STRANGER),
              "on what is odd about ITS address, not the node's (%u)", v.c_identity);
        /* Two open copies: one of them is named, not the node. */
        uint8_t cpy2[6];
        mac(cpy2, 0x24, 0x0a, 0xc4, 0x10, 0x20, 0x77);
        pc_ap_t g4[4] = { g3[0], g3[1], g3[2], member_as(cpy2, 0, 11, -45, 8) };
        v = judge(g4, 4);
        CHECK((memcmp(v.suspect, cpy, 6) == 0 || memcmp(v.suspect, cpy2, 6) == 0) &&
                  v.c_posture == 40,
              "two open copies: one of them is named (named %02x:..:%02x, posture %u)",
              v.suspect[0], v.suspect[5], v.c_posture);
        /* THE TWIN OF THAT: every radio on the name is open. Nobody is
         * asking for less than anybody, and the address rule is as it was. */
        pc_ap_t cafe[2] = { member_as(router, 0, 1, -62, 22), member_as(box, 0, 1, -40, 14) };
        v = judge(cafe, 2);
        CHECK(v.c_posture == 0 && memcmp(v.suspect, box, 6) == 0,
              "an open network on two radios: posture %u", v.c_posture);
    }

    /* THREE: a router, its extender, and a third radio that takes WPA2 as
     * the extender does. It asks for no less than a sibling already does. */
    uint8_t third[6];
    mac(third, 0x02, 0x11, 0x22, 0x33, 0x44, 0x55);
    pc_ap_t three[3] = { member_as(router, WPA3T_RSN, 1, -62, 22),
                         member_as(box, WPA2_RSN, 1, -58, 22),
                         member_as(third, WPA2_RSN, 6, -38, 9) };
    v = judge(three, 3);
    CHECK(!(v.families & PT_FAM_POSTURE), "a third that asks what the extender asks (posture %u)",
          v.c_posture);
    /* ...and the same where the router is WPA3-only: it is the weakest
     * sibling the third is measured against, not the strongest. */
    pc_ap_t three2[3] = { member_as(router, WPA3_RSN, 1, -62, 22),
                          member_as(box, WPA2_RSN, 1, -58, 22),
                          member_as(third, WPA2_RSN, 6, -38, 9) };
    v = judge(three2, 3);
    CHECK(memcmp(v.suspect, third, 6) == 0, "premise: the third is the one picked out");
    CHECK(!(v.families & PT_FAM_POSTURE) && v.c_posture == 0,
          "beside a WPA3-only router and its WPA2 extender (posture %u)", v.c_posture);

    /* A LITTLE LESS IS A LITTLE. A box that also offers the old cipher is
     * weaker than its sibling by nine points of grade: not a family, and
     * neither bonus - those are for what NONE of its siblings would take. */
    {
        pc_ap_t old[2] = { member_as(router, WPA2_RSN, 1, -62, 22), row_of(box) };
        const pharos_ev_dot11_t f = beacon(box, "HomeNet", WPA2_RSN,
                                           PHAROS_SEC_F_CCMP | PHAROS_SEC_F_TKIP, 1, -62, 22);
        hear_n(&old[1], &f, 30);
        v = judge(old, 2);
        CHECK(v.c_posture > 0 && v.c_posture < 14 && !(v.families & PT_FAM_POSTURE),
              "a box that also offers TKIP: posture %u", v.c_posture);
    }
    /* A WPS button on one box and not the other is not a mixed estate. */
    {
        uint8_t alike[6];
        mac(alike, 0x3c, 0x84, 0x6a, 0xaa, 0xbb, 0xd0);
        pc_ap_t wps[2] = { member_as(router, WPA2_RSN, 1, -62, 22),
                           member_as(alike, WPA2_RSN | PHAROS_RSN_F_WPS, 1, -62, 22) };
        v = judge(wps, 2);
        CHECK(v.best_grade_score > v.worst_grade_score && v.band == PT_BAND_CONSISTENT,
              "WPS on one box of two: %s %u (%u vs %u)", pt_band_name(v.band), v.score,
              v.worst_grade_score, v.best_grade_score);
    }
}

/* ==== Twin: the same key, reproduced 2026-12-22 ==========================
 *
 * "An alarm requires the posture family specifically." So a copy that asks
 * for exactly what the original asks - WPA2 with any passphrase, which is
 * all it takes to collect the first half of every handshake offered to it -
 * could never be called, whatever else was wrong with it. And without help
 * that is honest: a radio on a made-up address, in the room, built
 * differently, with the same security, is also every extender ever sold.
 *
 * The help exists. The owner can adopt the radios that belong here, and
 * then a radio that is NOT among them, wearing the name of one that is,
 * is a stranger on the owner's own word - not a guess about addresses. */
static void test_twin_a_stranger_with_the_same_key(void)
{
    banner("twin: a copy with the same security, and a baseline that does not know it");
    uint8_t router[6], copy[6], elsewhere[6], same[6];
    mac(router, 0x3c, 0x84, 0x6a, 0xaa, 0xbb, 0xcc);
    mac(copy, 0x02, 0x11, 0x22, 0x33, 0x44, 0x55);
    mac(elsewhere, 0x00, 0x0b, 0x86, 0x50, 0x04, 0x01);
    mac(same, 0x3c, 0x84, 0x6a, 0xaa, 0xbb, 0xd0);
    pt_verdict_t v;
    pt_profile_t prof;

    pc_ap_t g[2] = { member_as(router, WPA2_RSN, 1, -62, 22),
                     member_as(copy, WPA2_RSN, 6, -35, 9) };

    /* With nothing adopted it is an extender as far as anyone can tell. */
    v = judge(g, 2);
    CHECK(v.band == PT_BAND_ANOMALOUS && v.score <= 59u,
          "no baseline: odd, and no more can be said (%s %u)", pt_band_name(v.band), v.score);

    /* The owner adopted the router. The copy is a stranger. */
    pt_profile_reset(&prof);
    pt_profile_add(&prof, router);
    v = judge_with(g, 2, &prof);
    CHECK(v.band == PT_BAND_TWIN_LIKELY, "a stranger wearing an adopted radio's name: %s %u",
          pt_band_name(v.band), v.score);
    CHECK(memcmp(v.suspect, copy, 6) == 0, "and the stranger is the one named");
    CHECK(v.score <= v.ceiling && v.score < 100u, "under its ceiling (%u/%u)", v.score,
          v.ceiling);

    /* THE TWINS. The owner adopted both: it is their extender. */
    pt_profile_add(&prof, copy);
    v = judge_with(g, 2, &prof);
    CHECK(v.score <= 59u && !(v.notes & PT_NOTE_STRANGER), "both adopted: %s %u",
          pt_band_name(v.band), v.score);

    /* A baseline from somewhere else knows neither: it says nothing about
     * which of two unknown radios belongs. */
    pt_profile_reset(&prof);
    pt_profile_add(&prof, elsewhere);
    v = judge_with(g, 2, &prof);
    CHECK(v.band < PT_BAND_TWIN_LIKELY && v.score <= 59u,
          "a baseline that knows neither radio: %s %u", pt_band_name(v.band), v.score);

    /* A stranger that differs in one way only - built differently, no
     * louder - is a finding, and not yet the alarm. */
    pt_profile_reset(&prof);
    pt_profile_add(&prof, router);
    pc_ap_t quiet[2] = { member_as(router, WPA2_RSN, 1, -62, 22),
                         member_as(copy, WPA2_RSN, 6, -60, 9) };
    v = judge_with(quiet, 2, &prof);
    CHECK(v.band == PT_BAND_ANOMALOUS, "a stranger that only looks different: %s %u",
          pt_band_name(v.band), v.score);

    /* A second box of the same make and build, not adopted yet: the owner
     * bought another one. Nothing about it is odd but its newness. */
    pc_ap_t second[2] = { member_as(router, WPA2_RSN, 1, -62, 22),
                          member_as(same, WPA2_RSN, 6, -60, 22) };
    v = judge_with(second, 2, &prof);
    CHECK(v.band == PT_BAND_CONSISTENT, "a second box of the same make, not adopted yet: %s %u",
          pt_band_name(v.band), v.score);
}

void test_fix_estate(void)
{
    test_census_posture_follows_the_air();
    test_census_two_senders_on_one_address();
    test_census_tkip_from_the_wpa_element();
    test_census_table_holds_under_a_flood();
    test_census_table_still_turns_over();
    test_twin_an_open_copy_on_a_maker_address();
    test_twin_an_estate_of_local_addresses();
    test_twin_a_name_on_many_radios();
    test_twin_an_extender_is_not_a_downgrade();
    test_twin_a_stranger_with_the_same_key();
    test_sentinel_remembers_the_whole_table();
    test_sentinel_wps_heard_later_is_not_a_downgrade();
    test_skew_two_clocks_on_one_address();
    test_skew_table_follows_the_place();
    test_range_twin_on_a_maker_address();
}

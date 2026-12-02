/* Pharos host tests, part two: the grading engines, the evidence writer and
 * the round-screen widget geometry. */
#include <stdlib.h>

#include "pharos_census.h"
#include "pharos_dial.h"
#include "pharos_lens.h"
#include "pharos_report.h"
#include "pharos_twin.h"
#include "pharos_range.h"
#include "test_support.h"

/* ---------------------------------------------------------------- census */

static pc_ap_t ap_base(const char *ssid, uint8_t chan, int8_t rssi)
{
    pc_ap_t ap;
    memset(&ap, 0, sizeof(ap));
    const uint8_t bssid[6] = { 0xAC, 0x11, 0x22, 0x33, 0x44, 0x55 };
    memcpy(ap.bssid, bssid, 6);
    ap.ssid_len = (uint8_t)strlen(ssid);
    memcpy(ap.ssid, ssid, ap.ssid_len);
    ap.channel = chan;
    ap.rssi = rssi;
    ap.beacons = 20;
    ap.beacon_ms = 100;
    return ap;
}

static pc_ap_t ap_wpa3(void)
{
    pc_ap_t ap = ap_base("office", 6, -50);
    ap.privacy = true;
    ap.ccmp_pairwise = true;
    ap.rsn.has_rsn = true;
    ap.rsn.has_sae = true;
    ap.rsn.mfp_required = true;
    ap.rsn.mfp_capable = true;
    return ap;
}

static pc_ap_t ap_wpa2(void)
{
    pc_ap_t ap = ap_base("office", 6, -50);
    ap.privacy = true;
    ap.ccmp_pairwise = true;
    ap.rsn.has_rsn = true;
    ap.rsn.has_psk = true;
    return ap;
}

void test_census(void)
{
    banner("census: posture grading");
    pc_verdict_t v;

    /* A glimpse is not an observation. */
    pc_ap_t thin = ap_wpa3();
    thin.beacons = 2;
    pc_grade(&thin, &v);
    CHECK_EQ(v.grade, PC_GRADE_UNGRADED);
    CHECK(v.notes & PC_NOTE_THIN, "thin observation disclosed");
    CHECK_EQ(v.score, 0);

    /* WPA3 with protected management frames is the ceiling of what this
     * device can observe going right. */
    pc_ap_t best = ap_wpa3();
    pc_grade(&best, &v);
    CHECK_EQ(v.score, 100);
    CHECK_EQ(v.grade, PC_GRADE_A_PLUS);
    CHECK_EQ(v.caps_applied, 0);

    /* Transition mode still accepts WPA2, so it is not an A. */
    pc_ap_t trans = ap_wpa3();
    trans.rsn.has_psk = true;
    trans.rsn.mfp_required = false;
    pc_grade(&trans, &v);
    CHECK(v.notes & PC_NOTE_TRANSITION, "transition mode noted");
    CHECK_EQ(v.grade, PC_GRADE_B);
    CHECK(v.score < 88, "transition mode cannot reach an A");

    /* AND THE CASE THAT WAS PASSING FOR THE WRONG REASON.
     *
     * The check above switches MFP off, so it was the NO_MFP ceiling holding
     * the grade down - transition mode itself carried no ceiling at all. An
     * access point in transition mode WITH protected management frames scored
     * 36+25+15+15 = 91 and graded A.
     *
     * That network's WPA2 path is still open, so its handshake is still
     * capturable and still crackable offline - the attack pharos_harvest
     * grades. A network cannot be an A while an attack this device can SEE
     * would land on it, which is the same argument the MFP ceiling rests on. */
    pc_ap_t trans_mfp = ap_wpa3();
    trans_mfp.rsn.has_psk = true;
    trans_mfp.rsn.mfp_required = true;
    pc_grade(&trans_mfp, &v);
    CHECK(v.caps_applied & PC_CAP_TRANSITION,
          "transition mode carries a ceiling of its own");
    CHECK(!(v.caps_applied & PC_CAP_NO_MFP),
          "and it is not borrowing the MFP one");
    CHECK(v.grade == PC_GRADE_B, "protected or not, it stops at a B");
    CHECK(v.score <= 87, "capped (%u)", v.score);

    /* The negative: SAE alone, with MFP, is still the best this device grades.
     * The ceiling must punish the WPA2 path, not the presence of SAE. */
    pc_ap_t sae_only = ap_wpa3();
    pc_grade(&sae_only, &v);
    CHECK(!(v.caps_applied & PC_CAP_TRANSITION),
          "a network that does not accept WPA2 is not capped");
    CHECK_EQ(v.grade, PC_GRADE_A_PLUS);

    /* The tie to the Watch engine: no 802.11w means the flood works. */
    pc_ap_t no_mfp = ap_wpa2();
    pc_grade(&no_mfp, &v);
    CHECK(v.caps_applied & PC_CAP_NO_MFP, "missing MFP is a ceiling, not a deduction");
    CHECK(strstr(pc_grade_advice(&v), "802.11w") != NULL, "advice names the fix");

    pc_ap_t mfp = ap_wpa2();
    mfp.rsn.mfp_required = true;
    mfp.rsn.mfp_capable = true;
    pc_grade(&mfp, &v);
    const uint8_t with_mfp = v.score;
    pc_grade(&no_mfp, &v);
    CHECK(with_mfp > v.score, "enabling MFP always improves the grade");

    /* Monotonicity: no single hardening step may lower a score. */
    pc_ap_t step = ap_wpa2();
    uint8_t prev = 0;
    pc_grade(&step, &v); prev = v.score;
    step.rsn.mfp_capable = true;
    pc_grade(&step, &v);
    CHECK(v.score >= prev, "mfp_capable does not lower the score"); prev = v.score;
    step.rsn.mfp_required = true;
    pc_grade(&step, &v);
    CHECK(v.score >= prev, "mfp_required does not lower the score");

    /* Weaknesses that are not gradual. */
    pc_ap_t open = ap_base("guest", 1, -40);
    pc_grade(&open, &v);
    CHECK_EQ(v.grade, PC_GRADE_F);
    CHECK(v.caps_applied & PC_CAP_OPEN, "open network capped, not scored down");
    CHECK(strstr(v.headline, "Open network") != NULL, "headline leads with the fact");

    pc_ap_t wep = ap_base("legacy", 1, -40);
    wep.privacy = true;
    pc_grade(&wep, &v);
    CHECK_EQ(v.grade, PC_GRADE_F);
    CHECK(v.caps_applied & PC_CAP_WEP, "WEP capped");

    pc_ap_t tkip = ap_wpa2();
    tkip.rsn.mfp_required = true;
    tkip.rsn.mfp_capable = true;
    tkip.tkip_pairwise = true;
    pc_grade(&tkip, &v);
    CHECK(v.caps_applied & PC_CAP_TKIP, "mixed-mode TKIP capped");
    CHECK(v.score <= 57, "TKIP cannot exceed 57, got %u", v.score);
    CHECK(v.raw_score > v.score, "the cap is visible in the breakdown");

    pc_ap_t wps = ap_wpa3();
    wps.wps_present = true;
    wps.wps_pin = true;
    pc_grade(&wps, &v);
    CHECK(v.caps_applied & PC_CAP_WPS_PIN, "WPS PIN capped");
    CHECK(v.score <= 67, "WPS PIN cannot exceed 67, got %u", v.score);

    pc_ap_t owe = ap_wpa3();
    owe.rsn.has_sae = false;
    owe.rsn.has_owe = true;
    pc_grade(&owe, &v);
    CHECK(v.notes & PC_NOTE_OWE, "OWE noted as unauthenticated");
    CHECK(v.grade <= PC_GRADE_C, "encryption without authentication is not a B");

    pc_ap_t ent = ap_wpa3();
    ent.rsn.has_sae = false;
    ent.akm_8021x = true;
    pc_grade(&ent, &v);
    CHECK(v.notes & PC_NOTE_ENTERPRISE, "enterprise noted");
    CHECK_EQ(v.grade, PC_GRADE_A);

    /* Hiding an SSID is a note, never a score. */
    pc_ap_t hidden = ap_wpa3();
    hidden.hidden = true;
    pc_grade(&hidden, &v);
    CHECK(v.notes & PC_NOTE_HIDDEN, "hidden SSID noted");
    CHECK_EQ(v.score, 100);

    /* Vocabulary: no grade or advice may promise safety. */
    for (int g = PC_GRADE_UNGRADED; g <= PC_GRADE_A_PLUS; g++) {
        const char *nm = pc_grade_name((pc_grade_t)g);
        CHECK(nm && *nm, "grade %d named", g);
        CHECK(strstr(nm, "SAFE") == NULL, "no grade claims safety");
    }
    pc_grade(&best, &v);
    CHECK(strstr(pc_grade_advice(&v), "not the same as no exposure") != NULL,
          "even the best grade refuses to promise safety");

    /* Sort order: worst posture first, ungraded last. */
    pc_verdict_t vb, vo, vt;
    pc_grade(&best, &vb);
    pc_grade(&open, &vo);
    pc_grade(&thin, &vt);
    CHECK(pc_compare(&open, &vo, &best, &vb) < 0, "worse posture sorts first");
    CHECK(pc_compare(&thin, &vt, &best, &vb) > 0, "ungraded sorts last, not first");
}

/* ------------------------------------------------------------------ twin */

static pc_ap_t twin_member(uint8_t b3, uint8_t chan, int8_t rssi)
{
    pc_ap_t ap = ap_wpa3();
    ap.bssid[0] = 0xAC; ap.bssid[1] = 0x11; ap.bssid[2] = 0x22;
    ap.bssid[3] = b3; ap.bssid[4] = 0x00; ap.bssid[5] = 0x01;
    ap.channel = chan;
    ap.rssi = rssi;
    return ap;
}

/* A SIGNAL TRUE OF EVERYBODY IS EVIDENCE ABOUT NOBODY.
 *
 * The channel-isolation signal counts how many members share the suspect's
 * channel and scores on == 1, with no check that anyone in the group shares a
 * channel with anyone at all. On the ordinary 5 and 6 GHz plan - one radio
 * per channel - that is true of whoever was picked as suspect, by
 * construction, so twelve points were awarded for a fact about the band plan
 * rather than about the device.
 *
 * This file already warned about exactly this case, in the note above the
 * suspect choice, and then scored it anyway. */
static void test_twin_a_signal_true_of_everyone_scores_nothing(void)
{
    banner("twin: alone on a channel is nothing when everyone is");

    pt_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.dwell_permil = 1000;

    pt_verdict_t spread, shared;

    /* Six identically configured radios, one per channel, all the same
     * distance away. The ordinary multi-channel deployment. */
    pc_ap_t a[6];
    static const uint8_t chans[6] = { 36, 40, 44, 48, 149, 153 };
    for (unsigned i = 0; i < 6u; i++) {
        a[i] = twin_member((uint8_t)(0x20 + i), chans[i], -60);
    }
    pt_evaluate(a, 6u, NULL, &ctx, &spread);

    CHECK(spread.c_behaviour == 0,
          "every radio on its own channel earned %u behaviour points",
          spread.c_behaviour);
    CHECK(spread.score == 0,
          "an ordinary multi-channel deployment scored %u", spread.score);
    CHECK((spread.families & PT_FAM_BEHAVIOUR) == 0,
          "the behaviour family fired on a band plan");

    /* AND IT STILL FIRES WHEN IT MEANS SOMETHING. Put the siblings together
     * and leave one radio off on its own: now "alone on this channel"
     * distinguishes that radio from the rest, which is the whole point. */
    pc_ap_t b[6];
    for (unsigned i = 0; i < 5u; i++) {
        b[i] = twin_member((uint8_t)(0x30 + i), 36, -60);
    }
    b[5] = twin_member(0x35, 149, -60);
    /* The suspect is chosen BEFORE its behaviour is measured, deliberately -
     * so the isolated radio has to be the one picked, or the signal is being
     * asked about somebody else. A software address is what picks it, and it
     * leaves every posture identical so only the channel differs. */
    b[5].bssid[0] = 0x02;
    pt_evaluate(b, 6u, NULL, &ctx, &shared);

    CHECK(shared.c_behaviour > 0,
          "a radio alone among siblings that share a channel is still noticed");
}

/* THE TABLE THAT LIVES ACROSS TURNS (see pharos_census.h). */
static pharos_ev_dot11_t beacon_of(const char *ssid, uint8_t chan, bool protected_ap)
{
    pharos_ev_dot11_t f;
    memset(&f, 0, sizeof f);
    f.type = PHAROS_FT_MGMT;
    f.subtype = PHAROS_ST_BEACON;
    f.channel = chan;
    f.rssi = -55;
    f.ie_count = 12;
    f.ssid_len = (uint8_t)strlen(ssid);
    memcpy(f.ssid, ssid, f.ssid_len);
    if (protected_ap) {
        f.rsn_flags = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK | PHAROS_RSN_F_PRIVACY |
                      PHAROS_RSN_F_MFP_CAPABLE | PHAROS_RSN_F_MFP_REQUIRED;
        f.sec_flags = PHAROS_SEC_F_CCMP;
    }
    return f;
}

static void test_the_census_table_lives_across_turns(void)
{
    banner("census: the table admits, ages and never refuses a newcomer");
    enum { CAP = 4 };
    pc_ap_t aps[CAP];
    uint64_t last[CAP];
    unsigned n = 0;
    memset(aps, 0, sizeof aps);
    memset(last, 0, sizeof last);
    const uint8_t a[6] = { 0xAC, 1, 1, 1, 1, 1 }, b[6] = { 0xAC, 2, 2, 2, 2, 2 };
    const uint8_t c[6] = { 0xAC, 3, 3, 3, 3, 3 }, d[6] = { 0xAC, 4, 4, 4, 4, 4 };
    const uint8_t e[6] = { 0x02, 5, 5, 5, 5, 5 };
    const uint64_t t0 = 1000000ull;

    CHECK(pc_table_find(aps, n, a) == 0u, "an empty table finds nothing (n)");
    const unsigned ia = pc_table_admit(aps, last, &n, CAP, a, t0);
    CHECK(ia == 0u && n == 1u && last[0] == t0, "the first radio takes the first row");
    CHECK(pc_table_admit(aps, last, &n, CAP, a, t0 + 5u) == 0u && n == 1u && last[0] == t0 + 5u,
          "heard again: same row, newer stamp");
    pc_table_admit(aps, last, &n, CAP, b, t0 + 10u);
    pc_table_admit(aps, last, &n, CAP, c, t0 + 20u);
    pc_table_admit(aps, last, &n, CAP, d, t0 + 30u);
    CHECK(n == CAP, "four radios fill it");
    CHECK(pc_table_find(aps, n, c) == 2u && pc_table_find(aps, n, e) == n, "find by address");

    /* Full: the newcomer is NOT refused - the one heard longest ago gives way. */
    pc_table_admit(aps, last, &n, CAP, b, t0 + 40u); /* b is fresh again */
    pc_table_admit(aps, last, &n, CAP, a, t0 + 50u); /* a is fresh again */
    const unsigned ie = pc_table_admit(aps, last, &n, CAP, e, t0 + 60u);
    CHECK(n == CAP, "the table does not grow");
    CHECK(pc_table_find(aps, n, e) == ie, "the newcomer is in");
    CHECK(pc_table_find(aps, n, c) == n, "the row heard longest ago (c) gave way");
    CHECK(aps[ie].beacons == 0u && aps[ie].ssid_len == 0u, "and its record starts clean");

    /* One frame updates one record, and the count cannot wrap. */
    pharos_ev_dot11_t f = beacon_of("Home-WiFi", 6, true);
    pc_ap_observe(&aps[ie], &f);
    CHECK(aps[ie].beacons == 1u && aps[ie].channel == 6u, "one beacon, on its channel");
    CHECK(strcmp(aps[ie].ssid, "Home-WiFi") == 0 && aps[ie].rsn.mfp_required && aps[ie].privacy,
          "its name and posture are read off the frame");
    f.ap_channel = 11;
    pc_ap_observe(&aps[ie], &f);
    CHECK(aps[ie].channel == 11u, "the AP's own channel wins over where we were tuned");
    aps[ie].beacons = 0xFFFFu;
    pc_ap_observe(&aps[ie], &f);
    CHECK(aps[ie].beacons == 0xFFFFu, "a count that has filled stays full, never zero");
    pc_ap_observe(NULL, &f);
    pc_ap_observe(&aps[ie], NULL); /* must not crash */

    /* Ageing: what has not been heard for two minutes leaves, order kept. */
    const uint64_t later = t0 + 60u + PC_TABLE_AGE_US; /* e exactly at the limit */
    last[pc_table_find(aps, n, d)] = later - 1000u;    /* d was heard a moment ago */
    n = pc_table_age(aps, last, n, later, PC_TABLE_AGE_US);
    CHECK(pc_table_find(aps, n, d) < n, "the one just heard stays");
    CHECK(pc_table_find(aps, n, e) < n, "exactly at the limit is not yet too old");
    CHECK(pc_table_find(aps, n, a) == n && pc_table_find(aps, n, b) == n,
          "the two unheard for longer than the limit are gone");
    CHECK(n == 2u, "two remain (%u)", n);
    CHECK(memcmp(aps[0].bssid, e, 6) == 0 || memcmp(aps[0].bssid, d, 6) == 0, "packed to the front");
    n = pc_table_age(aps, last, n, later + PC_TABLE_AGE_US * 2u, PC_TABLE_AGE_US);
    CHECK(n == 0u, "and in the end an unheard table is empty");
}

/* THE COMMONEST EVIL TWIN THERE IS: one genuine access point, one copy.
 *
 * Two families of evidence could not see it. "Louder than its siblings"
 * compared the copy with a median that, of two, WAS the copy. "Built
 * differently" needed two measured siblings. So a pair stopped at 58 -
 * a finding, never a call - however long the receiver camped on it. */
static pc_ap_t pair_member(const uint8_t bssid[6], bool open, int8_t rssi, uint8_t ies)
{
    pc_ap_t ap;
    memset(&ap, 0, sizeof ap);
    memcpy(ap.bssid, bssid, 6);
    memcpy(ap.ssid, "Home-WiFi", 9);
    ap.ssid_len = 9;
    ap.channel = 6;
    ap.rssi = rssi;
    ap.beacons = 20;
    ap.ie_count = ies;
    if (!open) {
        ap.privacy = true;
        ap.ccmp_pairwise = true;
        ap.rsn.has_rsn = true;
        ap.rsn.has_psk = true;
        ap.rsn.mfp_capable = true;
        ap.rsn.mfp_required = true;
    }
    return ap;
}

static void test_twin_a_pair_can_be_called(void)
{
    banner("twin: one genuine access point and one copy can be called");
    const uint8_t real[6] = { 0xAC, 0x22, 0x0B, 0x10, 0x20, 0x30 };
    const uint8_t copy[6] = { 0x02, 0xDE, 0xAD, 0xBE, 0xEF, 0x01 };
    const uint8_t mate[6] = { 0xAC, 0x22, 0x0B, 0x10, 0x20, 0x31 };
    pt_context_t camped = { .dwell_permil = 1000 };
    pt_verdict_t v;

    /* Open copy on a made-up address, same level, same build: two families.
     * A finding - and no more than that. */
    pc_ap_t pair[2] = { pair_member(real, false, -55, 14), pair_member(copy, true, -55, 14) };
    pt_evaluate(pair, 2, NULL, &camped, &v);
    CHECK(v.band == PT_BAND_ANOMALOUS, "posture and identity alone: a finding (%s %u)",
          pt_band_name(v.band), v.score);
    CHECK(v.rssi_excess == 0, "same level: no excess");

    /* Louder than the genuine one by 22 dB: measured against its SIBLING. */
    pair[1] = pair_member(copy, true, -33, 14);
    pt_evaluate(pair, 2, NULL, &camped, &v);
    CHECK(v.rssi_excess == 22, "the copy is 22 dB over its sibling, not over itself (%d)",
          (int)v.rssi_excess);
    CHECK(v.families & PT_FAM_BEHAVIOUR, "which is a family");
    CHECK(v.band == PT_BAND_TWIN_LIKELY, "three families: called (%s %u/%u)",
          pt_band_name(v.band), v.score, v.ceiling);
    CHECK(memcmp(v.suspect, copy, 6) == 0, "and it is the copy that is named");

    /* Same level, but its beacon is built differently (5 elements to 14). */
    pair[1] = pair_member(copy, true, -55, 5);
    pt_evaluate(pair, 2, NULL, &camped, &v);
    CHECK(v.families & PT_FAM_BEHAVIOUR, "a pair's one comparison counts");
    CHECK(v.band == PT_BAND_TWIN_LIKELY, "three families: called (%s %u/%u)",
          pt_band_name(v.band), v.score, v.ceiling);
    /* ...but not when either was never measured, */
    pair[0].ie_count = 0;
    pt_evaluate(pair, 2, NULL, &camped, &v);
    CHECK(!(v.families & PT_FAM_BEHAVIOUR) && v.band == PT_BAND_ANOMALOUS,
          "an unmeasured sibling proves nothing");
    /* ...and never by itself: two PROTECTED radios built differently (a
     * router and somebody's range extender) are not an attack. */
    pc_ap_t honest[2] = { pair_member(real, false, -55, 14), pair_member(mate, false, -50, 6) };
    pt_evaluate(honest, 2, NULL, &camped, &v);
    CHECK(v.band <= PT_BAND_MIXED, "a router and its extender are not accused (%s %u)",
          pt_band_name(v.band), v.score);
    /* A louder honest sibling is roaming, not an attack. */
    honest[1] = pair_member(mate, false, -30, 14);
    pt_evaluate(honest, 2, NULL, &camped, &v);
    CHECK(v.band <= PT_BAND_MIXED, "a nearer node of the same network is not accused (%s %u)",
          pt_band_name(v.band), v.score);

    /* While hopping the pair is a finding, however many families agree. */
    pt_context_t hopping = { .dwell_permil = 77 };
    pair[0] = pair_member(real, false, -55, 14);
    pair[1] = pair_member(copy, true, -33, 5);
    pt_evaluate(pair, 2, NULL, &hopping, &v);
    CHECK(v.score >= 45u && v.band < PT_BAND_TWIN_LIKELY,
          "hopping: a finding that needs camping (%s %u/%u)", pt_band_name(v.band),
          v.score, v.ceiling);
}

static uint16_t dwell_all(uint8_t ch, void *arg) { (void)ch; return *(uint16_t *)arg; }
static uint16_t dwell_only_6(uint8_t ch, void *arg) { (void)arg; return ch == 6 ? 1000 : 77; }

/* The drill's own evil twin, fed the way the lens feeds it. */
static void test_twin_the_worst_group_in_a_table(void)
{
    banner("twin: the worst group in a table, with the ceiling keyed to the copy's channel");
    enum { CAP = 16 };
    static pc_ap_t aps[CAP];
    static uint64_t last[CAP];
    unsigned n = 0;
    memset(aps, 0, sizeof aps);
    memset(last, 0, sizeof last);

    pt_verdict_t v;
    unsigned first = 9, gen = 9, sus = 9;
    uint16_t share = 1000;
    CHECK(!pt_worst(aps, 0, NULL, dwell_all, &share, &v, &first, &gen, &sus) && v.score == 0u,
          "an empty table has no group");

    /* A neighbour alone, and an honest pair on one name: nothing to say. */
    const uint8_t nb[6] = { 0xAC, 9, 9, 9, 9, 9 };
    const uint8_t r1[6] = { 0xAC, 0x22, 0x0B, 0x10, 0x20, 0x30 };
    const uint8_t r2[6] = { 0xAC, 0x22, 0x0B, 0x10, 0x20, 0x31 };
    uint64_t t = 1000000ull;
    for (unsigned k = 0; k < 6; k++) {
        pharos_ev_dot11_t f = beacon_of("Neighbour", 1, true);
        pc_ap_observe(&aps[pc_table_admit(aps, last, &n, CAP, nb, t += 100000)], &f);
        f = beacon_of("Office", 11, true);
        pc_ap_observe(&aps[pc_table_admit(aps, last, &n, CAP, r1, t += 100000)], &f);
        pc_ap_observe(&aps[pc_table_admit(aps, last, &n, CAP, r2, t += 100000)], &f);
    }
    CHECK(pt_worst(aps, n, NULL, dwell_all, &share, &v, &first, &gen, &sus), "one group of two");
    CHECK(v.band <= PT_BAND_MIXED, "an honest pair on one name is not accused (%s %u)",
          pt_band_name(v.band), v.score);

    /* Now the drill: the real AP, protected, and an open copy on a software
     * address, louder, both saying "Home-WiFi" on channel 6. */
    pr_range_t r;
    pr_config_t c;
    memset(&c, 0, sizeof c);
    c.scenario = PR_SCENARIO_EVIL_TWIN;
    c.seed = 0xBEEF;
    c.dwell_permil = 1000;
    pr_range_init(&r, &c);
    pharos_event_t ev;
    unsigned frames = 0;
    uint64_t d0 = 0, d1 = 0;
    while (pr_range_next(&r, &ev)) {
        if (!d0) d0 = ev.t_us;
        d1 = ev.t_us;
        const unsigned i = pc_table_admit(aps, last, &n, CAP, ev.u.dot11.a2, t + ev.t_us);
        pc_ap_observe(&aps[i], &ev.u.dot11);
        frames++;
    }
    CHECK(frames == 120u, "the scenario is 120 beacons (%u)", frames);
    CHECK(d1 - d0 >= 10000000ull, "long enough to camp on and confirm (%u ms)",
          (unsigned)((d1 - d0) / 1000ull));

    share = 1000;
    CHECK(pt_worst(aps, n, NULL, dwell_all, &share, &v, &first, &gen, &sus), "groups exist");
    CHECK(v.band == PT_BAND_TWIN_LIKELY, "camped, it is called (%s %u/%u)",
          pt_band_name(v.band), v.score, v.ceiling);
    CHECK(strcmp(aps[first].ssid, "Home-WiFi") == 0, "the group is the copied name (%s)",
          aps[first].ssid);
    CHECK(memcmp(aps[sus].bssid, r.twin_bssid, 6) == 0, "the suspect is the copy");
    CHECK(memcmp(v.suspect, r.twin_bssid, 6) == 0, "and the verdict names the same radio");
    CHECK(memcmp(aps[gen].bssid, r.ap_bssid, 6) == 0, "the genuine one is the network copied");

    share = 77;
    pt_worst(aps, n, NULL, dwell_all, &share, &v, &first, &gen, &sus);
    CHECK(v.score >= 45u && v.band < PT_BAND_TWIN_LIKELY,
          "overheard while hopping it is a finding, not yet a call (%s %u/%u)",
          pt_band_name(v.band), v.score, v.ceiling);

    /* The ceiling follows the SUSPECT's channel, not wherever else we sat. */
    pt_worst(aps, n, NULL, dwell_only_6, NULL, &v, &first, &gen, &sus);
    CHECK(v.band == PT_BAND_TWIN_LIKELY, "camped on the copy's channel: called (%u/%u)",
          v.score, v.ceiling);
    aps[sus].channel = 3; /* the copy is somewhere we only pass through */
    pt_worst(aps, n, NULL, dwell_only_6, NULL, &v, &first, &gen, &sus);
    CHECK(v.band < PT_BAND_TWIN_LIKELY,
          "camped on the genuine AP's channel instead: not called (%s %u/%u)",
          pt_band_name(v.band), v.score, v.ceiling);

    /* A TWIN IS A CLAIM ABOUT NOW. The copy is switched off; its row stays
     * in the table for two minutes, and it must not be accused for them. */
    {
        aps[sus].channel = 6;
        const uint64_t end = t + d1; /* when the last drill beacon was stamped */
        share = 1000;
        CHECK(pt_worst_heard(aps, last, n, end + 1000000ull, PT_FRESH_US, NULL, dwell_all,
                             &share, &v, &first, &gen, &sus) &&
              v.band == PT_BAND_TWIN_LIKELY, "a second after its last beacon: still called");
        last[gen] = end + PT_FRESH_US + 5000000ull; /* the genuine AP keeps beaconing */
        pt_worst_heard(aps, last, n, end + PT_FRESH_US + 5000000ull, PT_FRESH_US, NULL,
                       dwell_all, &share, &v, &first, &gen, &sus);
        CHECK(v.band <= PT_BAND_MIXED,
              "25 s after the copy fell silent it is no longer accused (%s %u)",
              pt_band_name(v.band), v.score);
        CHECK(pc_table_find(aps, n, r.twin_bssid) < n, "though its row is still in the table");
        /* Heard again: accused again, at once. */
        last[pc_table_find(aps, n, r.twin_bssid)] = end + PT_FRESH_US + 6000000ull;
        pt_worst_heard(aps, last, n, end + PT_FRESH_US + 6000000ull, PT_FRESH_US, NULL,
                       dwell_all, &share, &v, &first, &gen, &sus);
        CHECK(v.band == PT_BAND_TWIN_LIKELY, "and when it comes back, so does the call");
    }

    /* No dwell function: judged as camped, like the trainer does. */
    aps[sus].channel = 6;
    pt_worst(aps, n, NULL, NULL, NULL, &v, NULL, NULL, NULL);
    CHECK(v.band == PT_BAND_TWIN_LIKELY, "no dwell function means camped");
}

void test_twin(void)
{
    test_the_census_table_lives_across_turns();
    test_twin_a_pair_can_be_called();
    test_twin_the_worst_group_in_a_table();
    test_twin_a_signal_true_of_everyone_scores_nothing();
    banner("twin: rogue access point detection");
    pt_context_t ctx = { .dwell_permil = 1000 };
    pt_verdict_t v;

    /* One radio cannot impersonate itself. */
    pc_ap_t one = twin_member(1, 6, -50);
    pt_evaluate(&one, 1, NULL, &ctx, &v);
    CHECK_EQ(v.band, PT_BAND_CONSISTENT);
    CHECK(v.notes & PT_NOTE_SINGLE, "single member disclosed");

    /* THE test. A corporate roaming deployment is one SSID on many BSSIDs,
     * which is exactly what a naive detector calls an evil twin. */
    pc_ap_t roam[6];
    const uint8_t chans[6] = { 1, 6, 11, 1, 6, 11 };
    const int8_t rss[6] = { -50, -55, -60, -52, -58, -62 };
    for (unsigned i = 0; i < 6; i++) {
        roam[i] = twin_member((uint8_t)(0x10 + i), chans[i], rss[i]);
    }
    pt_evaluate(roam, 6, NULL, &ctx, &v);
    CHECK_EQ(v.band, PT_BAND_CONSISTENT);
    CHECK(v.notes & PT_NOTE_ROAMING, "multiplicity recognised as roaming");
    CHECK_EQ(v.families, 0);
    CHECK(v.score <= 19, "six BSSIDs on one SSID is not an attack (got %u)", v.score);
    CHECK_EQ(v.members, 6);

    /* WARD ASKS THE SAME ENGINE NOW, AND WITH A BETTER INPUT.
     *
     * Ward used to call any BSSID carrying the guarded SSID an impostor and
     * lead with it in alarm red - the bare-multiplicity claim this engine
     * opens by refusing. So an operator guarding a mesh network was told their
     * own second node was impersonating it, permanently.
     *
     * Ward hands the group here instead, with a profile of one: the BSSID the
     * operator ADOPTED. That is the strongest input this engine takes and the
     * one it usually has to do without, so a guarded mesh must come out at
     * least as calm as the same group with no profile at all. */
    {
        /* NO PROFILE. A profile is a SITE BASELINE - every BSSID that should
         * carry this name - and the adopted address is one of them, not all.
         * Handed a profile of one, this engine lights the identity family
         * against every other member: measured at families=2 on a six-node
         * mesh, which is the same false accusation by another route. */
        pt_verdict_t w;
        pt_evaluate(roam, 6, NULL, &ctx, &w);
        CHECK_EQ(w.band, PT_BAND_CONSISTENT);
        CHECK(w.score <= 19,
              "a guarded mesh is still not an attack (got %u)", w.score);
        CHECK_EQ(w.families, 0);

        /* Two nodes is the ordinary home case, and the one that used to read
         * as "1 radio wearing your name" in alarm red. */
        pt_verdict_t two;
        pt_evaluate(roam, 2, NULL, &ctx, &two);
        CHECK(two.band <= PT_BAND_CONSISTENT,
              "a second mesh node is not an impostor (band %d, score %u)",
              (int)two.band, two.score);
    }

    /* AND THE STRINGS WARD PRINTS MUST FIT THE ROW IT PRINTS THEM IN.
     *
     * pharos_lens_row::right is twelve bytes - eleven characters. The engine's
     * own pt_band_name() returns "MIXED ESTATE", which is twelve, so routing
     * it straight to the row would have arrived already cut. Ward says these
     * instead, and this is what stops a longer one being added quietly. */
    {
        struct pharos_lens_row probe;
        const char *shown[] = { "TWIN LIKELY", "ODD ONE OUT", "MIXED",
                                "9, one net" };
        for (unsigned i = 0; i < sizeof shown / sizeof shown[0]; i++) {
            CHECK(strlen(shown[i]) < sizeof probe.right,
                  "'%s' is %u chars and the row holds %u",
                  shown[i], (unsigned)strlen(shown[i]),
                  (unsigned)sizeof probe.right - 1u);
        }
    }

    /* An open member of a protected SSID, on a software address, on its own
     * channel, far louder than the infrastructure. */
    pc_ap_t evil[4];
    evil[0] = twin_member(0x10, 1, -60);
    evil[1] = twin_member(0x11, 6, -65);
    evil[2] = twin_member(0x12, 11, -70);
    evil[3] = ap_base("office", 3, -35);
    evil[3].bssid[0] = 0x02; /* locally administered: a soft AP */
    evil[3].bssid[1] = 0xAA; evil[3].bssid[2] = 0xBB;
    evil[3].bssid[3] = 0xCC; evil[3].bssid[4] = 0xDD; evil[3].bssid[5] = 0xEE;
    evil[3].beacon_ms = 102;

    pt_evaluate(evil, 4, NULL, &ctx, &v);
    CHECK_EQ(v.band, PT_BAND_TWIN_LIKELY);
    CHECK(v.families & PT_FAM_POSTURE, "posture family");
    CHECK(v.families & PT_FAM_IDENTITY, "identity family");
    CHECK(v.families & PT_FAM_BEHAVIOUR, "behaviour family");
    CHECK(v.notes & PT_NOTE_OPEN_MEMBER, "open member disclosed");
    CHECK(v.notes & PT_NOTE_LOCAL_MAC, "software address disclosed");
    CHECK_EQ(v.suspect_index, 3);
    CHECK(memcmp(v.suspect, evil[3].bssid, 6) == 0, "suspect identified");
    CHECK(v.rssi_excess >= 18, "signal excess measured (%d dB)", v.rssi_excess);
    CHECK(v.score <= v.ceiling, "score within ceiling");

    /* Odd, but not asking for less: identity and behaviour alone must not
     * raise an alarm however strong they get. */
    pc_ap_t odd[4];
    /* Two siblings share channel 1. That matters: "alone on this channel" is
     * only evidence when somebody in the group is NOT alone on theirs - on a
     * group where every member has its own channel it is true of whoever was
     * picked as suspect, by construction, and says nothing about them. */
    odd[0] = twin_member(0x10, 1, -60);
    odd[1] = twin_member(0x11, 1, -65);
    odd[2] = twin_member(0x12, 11, -70);
    odd[3] = ap_wpa3();                 /* identical posture to the others */
    odd[3].bssid[0] = 0x02;             /* but a software address ...      */
    odd[3].bssid[1] = 0x99; odd[3].bssid[2] = 0x88;
    odd[3].bssid[3] = 0x77; odd[3].bssid[4] = 0x66; odd[3].bssid[5] = 0x55;
    odd[3].channel = 3;                 /* ... on its own channel ...      */
    odd[3].rssi = -35;                  /* ... and much louder             */
    odd[3].beacon_ms = 102;

    pt_evaluate(odd, 4, NULL, &ctx, &v);
    CHECK(!(v.families & PT_FAM_POSTURE), "no posture gap");
    CHECK(v.families & PT_FAM_IDENTITY, "identity still fires");
    CHECK(v.families & PT_FAM_BEHAVIOUR, "behaviour still fires");
    CHECK(v.band == PT_BAND_ANOMALOUS,
          "without a posture gap this is odd, not hostile (got %s)",
          pt_band_name(v.band));
    CHECK(v.score <= 59, "the alarm band needs the posture family (got %u)", v.score);
    CHECK(v.raw_score > v.score, "the cap is visible");

    /* A site profile is real evidence, so it raises the ceiling. */
    pt_profile_t prof;
    pt_profile_reset(&prof);
    CHECK(!prof.loaded, "empty profile is not loaded");
    for (unsigned i = 0; i < 3; i++) {
        CHECK(pt_profile_add(&prof, evil[i].bssid), "profile add");
    }
    CHECK(pt_profile_add(&prof, evil[0].bssid), "duplicate add is idempotent");
    CHECK_EQ(prof.n, 3);
    CHECK(prof.loaded, "profile loaded");
    CHECK(pt_profile_contains(&prof, evil[1].bssid), "known BSSID");
    CHECK(!pt_profile_contains(&prof, evil[3].bssid), "unknown BSSID");
    CHECK(pt_ceiling(&ctx, &prof) > pt_ceiling(&ctx, NULL),
          "a baseline raises what a verdict may claim");

    pt_verdict_t vp;
    pt_evaluate(evil, 4, &prof, &ctx, &vp);
    CHECK(!(vp.notes & PT_NOTE_NO_PROFILE), "profile presence disclosed");
    CHECK(vp.score >= v.score, "the baseline does not weaken the case");

    /* Hopping lowers the ceiling here too. */
    pt_context_t hop = { .dwell_permil = 71 };
    CHECK(pt_ceiling(&hop, NULL) < pt_ceiling(&ctx, NULL), "hopping lowers the ceiling");
    CHECK(pt_ceiling(&ctx, NULL) < 100, "nothing here is certain");

    /* Vocabulary. */
    for (int b = PT_BAND_CONSISTENT; b <= PT_BAND_TWIN_LIKELY; b++) {
        const char *nm = pt_band_name((pt_band_t)b);
        const char *ad = pt_band_advice((pt_band_t)b);
        CHECK(nm && *nm && ad && *ad, "band %d described", b);
        CHECK(strstr(nm, "SAFE") == NULL, "no band claims safety");
        CHECK(strstr(ad, " is safe") == NULL, "advice never says safe");
    }
    /* STRUCTURAL DIVERGENCE: the beacon is BUILT differently.
     *
     * A roaming group is the same hardware running one configuration, so its
     * members advertise the same feature set and therefore the same number of
     * information elements. A member built by other software is not: hostapd
     * and the soft APs that impersonate a network advertise what THEY
     * support, rarely what a ceiling radio supports.
     *
     * This CORROBORATES, it does not accuse. Twin requires the posture family
     * before anything escalates, and rightly so - an access point built
     * differently while asking for the SAME security is a mixed-vendor
     * deployment, which is ordinary. So the signal is measured against a
     * suspect the posture test already found. */
    {
        /* A group with one weaker member: that member is the suspect. */
        pc_ap_t plain[5];
        for (unsigned i = 0; i < 5; i++) {
            plain[i] = twin_member((uint8_t)(i + 1), 6, -55);
            plain[i].ie_count = 14;
        }
        plain[3] = twin_member(4, 6, -55);
        plain[3].rsn.has_sae = false;
        plain[3].rsn.has_psk = true;
        plain[3].rsn.mfp_required = false;
        plain[3].ie_count = 14;          /* built like its siblings */
        pt_evaluate(plain, 5, NULL, &ctx, &v);
        const uint8_t before = v.score;
        CHECK(before > 0, "a weaker member is a suspect (%u)", before);

        /* The same suspect, now also structurally unlike every sibling. */
        pc_ap_t built[5];
        memcpy(built, plain, sizeof(plain));
        built[3].ie_count = 5;
        pt_evaluate(built, 5, NULL, &ctx, &v);
        CHECK(v.score > before,
              "built unlike its siblings corroborates (%u -> %u)",
              before, v.score);

        /* THE NEGATIVE. Two elements apart is ordinary drift between firmware
         * revisions of one product, not a different build. */
        pc_ap_t drift[5];
        memcpy(drift, plain, sizeof(plain));
        for (unsigned i = 0; i < 5; i++) {
            drift[i].ie_count = (uint8_t)(14 + (i & 1u));
        }
        pt_evaluate(drift, 5, NULL, &ctx, &v);
        CHECK(v.score <= before + 2,
              "a firmware-revision difference adds nothing (%u vs %u)",
              v.score, before);

        /* AND THE REFUSAL. An unmeasured group must not read as uniform. */
        pc_ap_t unmeasured[5];
        memcpy(unmeasured, plain, sizeof(plain));
        for (unsigned i = 0; i < 5; i++) {
            unmeasured[i].ie_count = 0;
        }
        pt_evaluate(unmeasured, 5, NULL, &ctx, &v);
        CHECK(v.score <= before,
              "not measuring is not evidence (%u vs %u)", v.score, before);
    }

}

/* ---------------------------------------------------------------- report */

#define CANARY 0x7E

static void fill_canary(char *b, size_t n) { memset(b, CANARY, n); }

static bool canary_intact(const char *b, size_t from, size_t to)
{
    for (size_t i = from; i < to; i++) {
        if ((unsigned char)b[i] != CANARY) return false;
    }
    return true;
}

void test_report(void)
{
    banner("report: bounded, escaped, redacted evidence");
    char buf[512];
    prt_t w;
    const uint8_t mac[6] = { 0xAC, 0x11, 0x22, 0x33, 0x44, 0x55 };

    /* Structure: nested containers close with the right bracket. */
    prt_init(&w, buf, sizeof(buf), PRT_REDACT_NONE, 0);
    prt_obj_begin(&w, NULL);
    prt_str(&w, "tool", "pharos");
    prt_u32(&w, "score", 60);
    prt_i32(&w, "rssi", -70);
    prt_bool(&w, "camped", false);
    prt_arr_begin(&w, "aps");
    prt_obj_begin(&w, NULL);
    prt_mac(&w, "bssid", mac);
    prt_obj_end(&w);
    prt_arr_end(&w);
    prt_obj_end(&w);
    CHECK(prt_finish(&w), "well-formed write succeeds");
    CHECK(strcmp(buf,
                 "{\"tool\":\"pharos\",\"score\":60,\"rssi\":-70,\"camped\":false,"
                 "\"aps\":[{\"bssid\":\"ac:11:22:33:44:55\"}]}") == 0,
          "exact JSON: %s", buf);

    /* prt_finish closes unbalanced containers with the correct brackets. */
    prt_init(&w, buf, sizeof(buf), PRT_REDACT_NONE, 0);
    prt_obj_begin(&w, NULL);
    prt_arr_begin(&w, "open");
    prt_obj_begin(&w, NULL);
    prt_u32(&w, "n", 1);
    CHECK(prt_finish(&w), "auto-close succeeds");
    CHECK(strcmp(buf, "{\"open\":[{\"n\":1}]}") == 0, "auto-closed JSON: %s", buf);

    /* The hostile SSID. 32 bytes of somebody else's choosing must become a
     * JSON string, never JSON structure. */
    prt_init(&w, buf, sizeof(buf), PRT_REDACT_NONE, 0);
    prt_obj_begin(&w, NULL);
    prt_str(&w, "ssid", "\", \"admin\": true, \"x\": \"");
    prt_obj_end(&w);
    CHECK(prt_finish(&w), "hostile SSID written");
    CHECK(strstr(buf, "\\\"admin\\\"") != NULL, "quotes escaped: %s", buf);
    CHECK(strstr(buf, "\"admin\": true") == NULL, "no forged field escapes the string");

    prt_init(&w, buf, sizeof(buf), PRT_REDACT_NONE, 0);
    prt_obj_begin(&w, NULL);
    prt_strn(&w, "ssid", "a\x01\nb\\c", 6);
    prt_obj_end(&w);
    CHECK(prt_finish(&w), "control characters written");
    CHECK(strstr(buf, "\\u0001") != NULL, "control byte escaped: %s", buf);
    CHECK(strstr(buf, "\\n") != NULL, "newline escaped");
    CHECK(strstr(buf, "\\\\") != NULL, "backslash escaped");

    /* Redaction happens at write time; the full address never exists. */
    prt_init(&w, buf, sizeof(buf), PRT_REDACT_OUI, 0);
    prt_obj_begin(&w, NULL);
    prt_mac(&w, "bssid", mac);
    prt_obj_end(&w);
    prt_finish(&w);
    CHECK(strstr(buf, "ac:11:22:xx:xx:xx") != NULL, "OUI redaction: %s", buf);
    CHECK(strstr(buf, "33:44:55") == NULL, "device half never written");

    char hashed_a[128], hashed_b[128];
    prt_init(&w, hashed_a, sizeof(hashed_a), PRT_REDACT_HASH, 0xA5A5A5A5u);
    prt_obj_begin(&w, NULL); prt_mac(&w, "b", mac); prt_obj_end(&w); prt_finish(&w);
    prt_init(&w, hashed_b, sizeof(hashed_b), PRT_REDACT_HASH, 0x5A5A5A5Au);
    prt_obj_begin(&w, NULL); prt_mac(&w, "b", mac); prt_obj_end(&w); prt_finish(&w);
    CHECK(strstr(hashed_a, "\"h:") != NULL, "hash form: %s", hashed_a);
    CHECK(strstr(hashed_a, "ac:11") == NULL, "no address in the hashed form");
    CHECK(strcmp(hashed_a, hashed_b) != 0,
          "a fresh salt stops two sessions being joined together");

    prt_init(&w, hashed_b, sizeof(hashed_b), PRT_REDACT_HASH, 0xA5A5A5A5u);
    prt_obj_begin(&w, NULL); prt_mac(&w, "b", mac); prt_obj_end(&w); prt_finish(&w);
    CHECK(strcmp(hashed_a, hashed_b) == 0, "same salt correlates within a session");

    /* Truncation is reported, not hidden, and never overruns. */
    char small[600];
    for (size_t cap = 2; cap < 90; cap++) {
        fill_canary(small, sizeof(small));
        prt_init(&w, small, cap, PRT_REDACT_NONE, 0);
        prt_obj_begin(&w, NULL);
        prt_str(&w, "a_reasonably_long_key_name", "and a reasonably long value too");
        prt_mac(&w, "bssid", mac);
        prt_obj_end(&w);
        const bool ok = prt_finish(&w);
        CHECK(canary_intact(small, cap, sizeof(small)),
              "no write past the buffer at cap %zu", cap);
        CHECK(strlen(small) < cap, "NUL-terminated within the buffer at cap %zu", cap);
        if (!ok) {
            CHECK(prt_len(&w) < cap, "truncated length stays in bounds");
        }
    }
    /* And the same content in a buffer that is definitely big enough works. */
    prt_init(&w, small, sizeof(small), PRT_REDACT_NONE, 0);
    prt_obj_begin(&w, NULL);
    prt_str(&w, "a_reasonably_long_key_name", "and a reasonably long value too");
    prt_mac(&w, "bssid", mac);
    prt_obj_end(&w);
    CHECK(prt_finish(&w), "ample buffer succeeds");

    /* Integer edges. */
    prt_init(&w, buf, sizeof(buf), PRT_REDACT_NONE, 0);
    prt_obj_begin(&w, NULL);
    prt_i32(&w, "min", -2147483647 - 1);
    prt_u32(&w, "max", 4294967295u);
    prt_u32(&w, "zero", 0);
    prt_null(&w, "absent");
    prt_obj_end(&w);
    CHECK(prt_finish(&w), "integer edges written");
    CHECK(strstr(buf, "\"min\":-2147483648") != NULL, "INT32_MIN: %s", buf);
    CHECK(strstr(buf, "\"max\":4294967295") != NULL, "UINT32_MAX");
    CHECK(strstr(buf, "\"zero\":0") != NULL, "zero");
    CHECK(strstr(buf, "\"absent\":null") != NULL, "null");
}

/* ------------------------------------------------------------------ dial */

void test_dial(void)
{
    banner("dial: launcher, gauge and type that survives the curve");
    pd_dial_t d;

    pd_dial_layout(8, 0.0f, PR_RING_R, PR_SAFE_R, &d);
    CHECK(d.hittable, "eight items are comfortably hittable");
    CHECK_NEAR(d.step_deg, 45.0, 0.01);
    CHECK_NEAR(pd_dial_item_angle(&d, 2), 90.0, 0.01);
    CHECK_NEAR(pd_dial_item_angle(&d, 8), 0.0, 0.01);

    /* Every item can be hit at its own angle, and only that item. */
    for (unsigned i = 0; i < 8; i++) {
        pr_point_t p = pr_polar(206, pd_dial_item_angle(&d, i));
        CHECK_EQ(pd_dial_hit(&d, p.x, p.y), (int)i);
    }
    pr_point_t centre = { PR_CX, PR_CY };
    CHECK_EQ(pd_dial_hit(&d, centre.x, centre.y), -1);

    /* Too many items must be reported, not silently drawn unhittable. */
    pd_dial_layout(40, 0.0f, PR_RING_R, PR_SAFE_R, &d);
    CHECK(!d.hittable, "forty wedges cannot be hit with a thumb");
    CHECK(d.max_hittable > 0 && d.max_hittable < 40,
          "the layout says how many would fit (%u)", d.max_hittable);

    pd_dial_layout(12, 0.0f, PR_RING_R, PR_SAFE_R, &d);
    CHECK_EQ(pd_dial_selected(&d, 0.0f), 0);
    CHECK_EQ(pd_dial_selected(&d, -30.0f), 1);
    CHECK_EQ(pd_dial_selected(&d, -360.0f), 0);

    /* The gauge shows what was capped away rather than dropping it. */
    pd_gauge_t g;
    const uint8_t comps[4] = { 40, 22, 22, 12 }; /* raw 96 ... */
    pd_gauge_layout(comps, 4, 60, 60, 0.0f, 300.0f, &g); /* ... allowed 60 */
    CHECK(g.capped, "capping detected");
    CHECK_EQ(g.denied_points, 36);
    CHECK_NEAR(g.score_deg, 180.0, 0.01);
    CHECK_NEAR(g.ceiling_deg, 180.0, 0.01);
    unsigned earned = 0, denied = 0;
    for (unsigned i = 0; i < g.n_arcs; i++) {
        if (g.arcs[i].denied) denied += g.arcs[i].value; else earned += g.arcs[i].value;
    }
    CHECK_EQ(earned, 60);
    CHECK(denied > 0, "denied points are drawn, not discarded");
    CHECK(earned + denied <= 96, "no points invented");

    pd_gauge_layout(comps, 4, 96, 96, 0.0f, 300.0f, &g);
    CHECK(!g.capped, "an uncapped verdict has no denied arc");
    CHECK_EQ(g.denied_points, 0);

    /* Type. A label that cannot fit must report zero rather than be clipped. */
    CHECK_EQ(pd_label_size(2, 0, PR_SAFE_R), 64);
    CHECK(pd_label_size(40, 190, PR_SAFE_R) == 0,
          "a forty-character label near the rim does not fit at any size");
    CHECK(pd_label_size(12, 0, PR_SAFE_R) > 0, "a short centred label fits");

    /* Capacity shrinks as you move away from the middle, at every size. */
    for (unsigned i = 0; i < 4; i++) {
        const int16_t s = PD_TYPE_SCALE[i];
        CHECK(pd_label_capacity(s, 0, PR_SAFE_R) >= pd_label_capacity(s, 150, PR_SAFE_R),
              "capacity narrows off centre at size %d", s);
        CHECK_EQ(pd_label_capacity(s, PR_SAFE_R + 10, PR_SAFE_R), 0);
    }

    /* Every string the firmware ships must fit somewhere it is drawn. */
    static const char *core_labels[] = {
        "QUIET", "BACKGROUND", "ELEVATED", "SUSPICIOUS", "FLOOD LIKELY",
        "CONSISTENT", "MIXED ESTATE", "ANOMALOUS", "TWIN LIKELY",
        "Spectrum", "Census", "Watch", "Twin", "Probe", "Beacon", "Sentry",
    };
    for (unsigned i = 0; i < sizeof(core_labels) / sizeof(core_labels[0]); i++) {
        const unsigned n = (unsigned)strlen(core_labels[i]);
        const int16_t size = pd_label_size(n, 34, PR_RING_R);
        CHECK(size > 0, "\"%s\" fits in the core at some size", core_labels[i]);
        CHECK(pd_label_capacity(size, 34, PR_RING_R) >= n,
              "\"%s\" fits at the size chosen for it", core_labels[i]);
    }
}

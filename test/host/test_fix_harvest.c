/* Pharos host tests: Harvest, the cases the first suite did not reach.
 *
 * Each block is a pair: the thing that was read wrongly, and its nearest
 * neighbour on the other side of the line - the attack beside the innocent
 * event that looks most like it. Every case describes a receiver that heard
 * it all (PH_HEAR_EVERYTHING) unless it says otherwise.
 */
#include "pharos_harvest.h"
#include "test_support.h"

static const uint8_t FH_ALL[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static const uint8_t FH_AP[6]  = { 0x02, 0xA0, 0xB0, 0x00, 0x00, 0x01 };
static const uint8_t FH_AP2[6] = { 0x02, 0xA0, 0xB0, 0x00, 0x00, 0x02 };

static void fh_reset(ph_state_t *s)
{
    ph_reset(s);
    ph_hearing(s, PH_HEAR_EVERYTHING, 0);
}

static void fh_client(uint8_t out[6], unsigned i)
{
    static const uint8_t base[6] = { 0x02, 0xC0, 0xD0, 0x00, 0x00, 0x10 };
    memcpy(out, base, 6);
    out[5] = (uint8_t)(out[5] + i);
}

/* A disconnect that claims to come from the access point. */
static void fh_deauth(ph_state_t *s, const uint8_t *dst, const uint8_t *bssid, uint64_t t,
                      bool mmie)
{
    pharos_ev_dot11_t f;
    if (mmie) {
        /* A network that protects its management frames says so in its
         * beacons, and the engine no longer takes the element's word alone
         * (see net_protected() in pharos_harvest.c). So `mmie` here means
         * what it always meant in these tests - "this network protects
         * them" - told the way a real one tells it: a beacon first. Where
         * the disconnect is to one client the element is not what protects
         * it, so the beacon is of a network that requires protection. */
        const bool to_all = memcmp(dst, FH_ALL, 6) == 0;
        memset(&f, 0, sizeof(f));
        f.type = PHAROS_FT_MGMT;
        f.subtype = PHAROS_ST_BEACON;
        f.channel = 6;
        memcpy(f.a1, FH_ALL, 6);
        memcpy(f.a2, bssid, 6);
        memcpy(f.a3, bssid, 6);
        f.rsn_flags = (uint8_t)(PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK |
                                PHAROS_RSN_F_MFP_CAPABLE |
                                (to_all ? 0u : PHAROS_RSN_F_MFP_REQUIRED));
        ph_observe(s, &f, t ? t - 1u : 0u);
    }
    memset(&f, 0, sizeof(f));
    f.type = PHAROS_FT_MGMT;
    f.subtype = PHAROS_ST_DEAUTH;
    f.channel = 6;
    memcpy(f.a1, dst, 6);
    memcpy(f.a2, bssid, 6);
    memcpy(f.a3, bssid, 6);
    if (memcmp(dst, FH_ALL, 6) == 0) {
        f.flags |= PHAROS_DOT11_F_BROADCAST;
    }
    if (mmie) {
        f.flags |= PHAROS_DOT11_F_MFP_SEEN;
    }
    ph_observe(s, &f, t);
}

static void fh_assoc(ph_state_t *s, const uint8_t *bssid, const uint8_t *client, uint64_t t)
{
    pharos_ev_dot11_t f;
    memset(&f, 0, sizeof(f));
    f.type = PHAROS_FT_MGMT;
    f.subtype = PHAROS_ST_ASSOC_REQ;
    f.channel = 6;
    memcpy(f.a1, bssid, 6);
    memcpy(f.a2, client, 6);
    memcpy(f.a3, bssid, 6);
    ph_observe(s, &f, t);
}

static void fh_eapol(ph_state_t *s, int msg, bool pmkid, const uint8_t *bssid,
                     const uint8_t *client, uint64_t t)
{
    pharos_ev_dot11_t f;
    memset(&f, 0, sizeof(f));
    f.type = PHAROS_FT_DATA;
    f.eapol = (uint8_t)msg;
    f.channel = 6;
    if (msg == 1 || msg == 3) {
        memcpy(f.a1, client, 6);
        memcpy(f.a2, bssid, 6);
    } else {
        memcpy(f.a1, bssid, 6);
        memcpy(f.a2, client, 6);
    }
    memcpy(f.a3, bssid, 6);
    if (pmkid) {
        f.flags |= PHAROS_DOT11_F_PMKID;
    }
    ph_observe(s, &f, t);
}

/* An ordinary data frame from a client: the network being used. */
static void fh_data(ph_state_t *s, const uint8_t *bssid, const uint8_t *client, uint64_t t)
{
    pharos_ev_dot11_t f;
    memset(&f, 0, sizeof(f));
    f.type = PHAROS_FT_DATA;
    f.channel = 6;
    memcpy(f.a1, bssid, 6);
    memcpy(f.a2, client, 6);
    memcpy(f.a3, bssid, 6);
    ph_observe(s, &f, t);
}

/* Some other radio in the room asking who is about. */
static void fh_stranger(ph_state_t *s, unsigned n, uint64_t t)
{
    pharos_ev_dot11_t f;
    memset(&f, 0, sizeof(f));
    f.type = PHAROS_FT_MGMT;
    f.subtype = PHAROS_ST_PROBE_REQ;
    f.channel = 6;
    memcpy(f.a1, FH_ALL, 6);
    memcpy(f.a3, FH_ALL, 6);
    f.a2[0] = 0x06;
    f.a2[1] = 0x55;
    f.a2[2] = (uint8_t)(n >> 8);
    f.a2[3] = (uint8_t)n;
    f.a2[5] = 0x01;
    ph_observe(s, &f, t);
}

static void fh_judge(ph_state_t *s, uint64_t now, ph_verdict_t *v)
{
    ph_context_t c;
    memset(&c, 0, sizeof(c));
    c.dwell_permil = 1000;
    c.yield_permil = 1000;
    c.now_us = now;
    ph_settle(s, now);
    ph_evaluate(s, &c, v);
}

/* A client coming straight back: asks to join, runs the handshake, and uses
 * the network. */
static void fh_rejoin(ph_state_t *s, const uint8_t *bssid, const uint8_t *client, uint64_t t)
{
    fh_assoc(s, bssid, client, t);
    fh_eapol(s, 1, false, bssid, client, t + 20000ull);
    fh_eapol(s, 2, false, bssid, client, t + 40000ull);
    fh_eapol(s, 3, false, bssid, client, t + 50000ull);
    fh_eapol(s, 4, false, bssid, client, t + 60000ull);
    fh_data(s, bssid, client, t + 200000ull);
}

/* One round of a capture driven by a disconnect addressed to everybody:
 * a burst of them, then `clients` come back. Returns a time just after. */
static uint64_t fh_round_all(ph_state_t *s, const uint8_t *bssid, unsigned clients, uint64_t t)
{
    for (int k = 0; k < 16; k++) {
        fh_deauth(s, FH_ALL, bssid, t + (uint64_t)k * 2000ull, false);
    }
    for (unsigned c = 0; c < clients; c++) {
        uint8_t sta[6];
        fh_client(sta, c);
        fh_rejoin(s, bssid, sta, t + 900000ull + (uint64_t)c * 150000ull);
    }
    return t + 2000000ull;
}

/* ---- a disconnect addressed to everybody ------------------------------ */

static void test_fix_harvest_broadcast_reaches_clients_it_has_no_row_for(void)
{
    banner("harvest: a disconnect to everybody is attributed to clients heard for the first time");
    ph_state_t s;
    ph_verdict_t v;
    uint64_t t = 300000000ull; /* five minutes up: every client joined long ago */

    /* The clients have not said a word of handshake in minutes, so nothing
     * is on the table when the disconnect comes. Their handshakes follow
     * it all the same. */
    fh_reset(&s);
    t = fh_round_all(&s, FH_AP, 3, t);
    fh_judge(&s, t, &v);
    CHECK(v.forced_cycles == 3, "three clients came back after it: three cycles (%u)",
          (unsigned)v.forced_cycles);
    CHECK_EQ(v.victims, 3);

    /* ...and a second round is a capture in progress, not a restart. */
    t = fh_round_all(&s, FH_AP, 3, t + 8000000ull);
    fh_judge(&s, t, &v);
    CHECK(v.forced_cycles == 6, "two rounds: six cycles (%u)", (unsigned)v.forced_cycles);
    CHECK(v.families & PH_FAM_FORCED, "the forced family is lit");
    CHECK(v.band >= PH_BAND_SUSPECTED, "and it is a finding (%s %u)", ph_band_name(v.band),
          v.score);
    CHECK(strstr(v.headline, "handshake was captured") != NULL, "named as one: \"%s\"",
          v.headline);

    /* Kept up, it is the alarm. */
    for (int r = 0; r < 2; r++) {
        t = fh_round_all(&s, FH_AP, 3, t + 8000000ull);
    }
    fh_judge(&s, t, &v);
    CHECK(v.band == PH_BAND_HARVEST_LIKELY, "four rounds: %s %u", ph_band_name(v.band),
          v.score);

    /* The half a receiver without data frames can see: knocked off and
     * asking straight back in. */
    fh_reset(&s);
    t = 300000000ull;
    fh_deauth(&s, FH_ALL, FH_AP, t, false);
    for (unsigned c = 0; c < 2u; c++) {
        uint8_t sta[6];
        fh_client(sta, c);
        fh_assoc(&s, FH_AP, sta, t + 800000ull + (uint64_t)c * 100000ull);
    }
    fh_judge(&s, t + 1000000ull, &v);
    CHECK(v.rejoins == 2, "two clients asked straight back in (%u)", (unsigned)v.rejoins);
}

/* THE NEAREST INNOCENT THING: A ROUTER RESTARTING ITS RADIO. One disconnect
 * to everybody, and everybody comes back once. However many they are, that
 * is one drop. */
static void test_fix_harvest_one_broadcast_is_one_drop(void)
{
    banner("harvest: a router restarting - everybody off, everybody back once - is one drop");
    ph_state_t s;
    ph_verdict_t v;
    uint64_t t = 300000000ull;

    fh_reset(&s);
    t = fh_round_all(&s, FH_AP, 8, t);
    fh_judge(&s, t, &v);
    CHECK(v.forced_cycles == 8, "premise: all eight are attributed (%u)",
          (unsigned)v.forced_cycles);
    CHECK(v.families == 0, "and no family is lit (%02x)", v.families);
    CHECK(v.band <= PH_BAND_HANDSHAKES, "eight clients back after one restart: %s %u",
          ph_band_name(v.band), v.score);
    CHECK(strstr(v.headline, "router reboot") != NULL, "called what it is: \"%s\"",
          v.headline);
    CHECK(!v.ask_turn, "and not worth the radio");

    /* The same when the clients were already on the table. */
    fh_reset(&s);
    t = 300000000ull;
    for (unsigned c = 0; c < 6u; c++) {
        uint8_t sta[6];
        fh_client(sta, c);
        fh_rejoin(&s, FH_AP, sta, t + (uint64_t)c * 100000ull);
    }
    t = fh_round_all(&s, FH_AP, 6, t + 20000000ull);
    fh_judge(&s, t, &v);
    CHECK(v.forced_cycles == 6 && v.families == 0 && v.band <= PH_BAND_HANDSHAKES,
          "six known clients, one restart: %s %u, %u cycles, families %02x",
          ph_band_name(v.band), v.score, (unsigned)v.forced_cycles, v.families);

    /* A router with two networks on one radio restarts both in the same
     * breath. Still one drop. */
    fh_reset(&s);
    t = 300000000ull;
    fh_deauth(&s, FH_ALL, FH_AP, t, false);
    fh_deauth(&s, FH_ALL, FH_AP2, t + 3000ull, false);
    for (unsigned c = 0; c < 6u; c++) {
        uint8_t sta[6];
        fh_client(sta, c);
        fh_rejoin(&s, (c & 1u) ? FH_AP2 : FH_AP, sta, t + 1200000ull + (uint64_t)c * 150000ull);
    }
    fh_judge(&s, t + 3000000ull, &v);
    CHECK(v.forced_cycles == 6 && v.families == 0 && v.band <= PH_BAND_HANDSHAKES,
          "two networks restarted together: %s %u, families %02x", ph_band_name(v.band),
          v.score, v.families);

    /* A restart, and a minute later the router steers one sticky laptop to
     * its other band. Two drops inside two minutes, so the family is lit -
     * but the five that merely came back after the restart are not five
     * victims of anything, and it stays under the line. */
    {
        uint8_t laptop[6];
        fh_client(laptop, 40);
        fh_reset(&s);
        t = fh_round_all(&s, FH_AP, 5, 300000000ull);
        fh_deauth(&s, laptop, FH_AP, t + 60000000ull, false);
        fh_rejoin(&s, FH_AP, laptop, t + 60500000ull);
        fh_judge(&s, t + 62000000ull, &v);
        CHECK(v.forced_cycles == 6 && !(v.families & PH_FAM_BREADTH) &&
                  v.band <= PH_BAND_HANDSHAKES,
              "a restart and one steer: %s %u, families %02x", ph_band_name(v.band), v.score,
              v.families);
    }

    /* ONE DISCONNECT EXPLAINS ONE HANDSHAKE PER CLIENT. A second handshake
     * from the same client inside the window has no disconnect of its own. */
    {
        uint8_t sta[6];
        fh_client(sta, 0);
        fh_reset(&s);
        t = 300000000ull;
        fh_deauth(&s, FH_ALL, FH_AP, t, false);
        fh_eapol(&s, 1, false, FH_AP, sta, t + 500000ull);
        fh_eapol(&s, 2, false, FH_AP, sta, t + 520000ull);
        fh_eapol(&s, 3, false, FH_AP, sta, t + 540000ull);
        fh_eapol(&s, 1, false, FH_AP, sta, t + 1500000ull);
        fh_eapol(&s, 2, false, FH_AP, sta, t + 1520000ull);
        fh_judge(&s, t + 2000000ull, &v);
        CHECK(v.forced_cycles == 1, "one disconnect, two handshakes: one cycle (%u)",
              (unsigned)v.forced_cycles);
    }

    /* AND IT EXPIRES. A router that really reboots is gone for half a
     * minute; the clients that return then were not knocked off to be
     * listened to. */
    fh_reset(&s);
    t = 300000000ull;
    fh_deauth(&s, FH_ALL, FH_AP, t, false);
    for (unsigned c = 0; c < 4u; c++) {
        uint8_t sta[6];
        fh_client(sta, c);
        fh_rejoin(&s, FH_AP, sta, t + PH_FORCE_WINDOW_US + 1000ull + (uint64_t)c * 150000ull);
    }
    fh_judge(&s, t + 6000000ull, &v);
    CHECK(v.forced_cycles == 0 && v.rejoins == 0,
          "back after the window: nothing attributed (%u cycles, %u rejoins)",
          (unsigned)v.forced_cycles, (unsigned)v.rejoins);

    /* Another network's disconnect says nothing about this one's clients. */
    fh_reset(&s);
    fh_deauth(&s, FH_ALL, FH_AP2, t, false);
    for (unsigned c = 0; c < 3u; c++) {
        uint8_t sta[6];
        fh_client(sta, c);
        fh_rejoin(&s, FH_AP, sta, t + 900000ull + (uint64_t)c * 150000ull);
    }
    fh_judge(&s, t + 2000000ull, &v);
    CHECK(v.forced_cycles == 0, "the network next door restarted: not ours (%u)",
          (unsigned)v.forced_cycles);

    /* The control, unchanged: three clients each knocked off BY NAME is
     * three deliberate acts, and was a finding before and is one now. */
    fh_reset(&s);
    for (unsigned c = 0; c < 3u; c++) {
        uint8_t sta[6];
        fh_client(sta, c);
        fh_deauth(&s, sta, FH_AP, t + (uint64_t)c * 10000ull, false);
        fh_rejoin(&s, FH_AP, sta, t + 900000ull + (uint64_t)c * 150000ull);
    }
    fh_judge(&s, t + 2000000ull, &v);
    CHECK(v.forced_cycles == 3 && v.band >= PH_BAND_SUSPECTED &&
              (v.families & PH_FAM_FORCED) && (v.families & PH_FAM_BREADTH),
          "three clients disconnected by name: %s %u, families %02x", ph_band_name(v.band),
          v.score, v.families);
}

/* ---- the handshake floor ---------------------------------------------- */

static void test_fix_harvest_evidence_never_grades_below_no_evidence(void)
{
    banner("harvest: a sweep with evidence in it never reads lower than the same sweep without");
    ph_state_t s;
    ph_verdict_t plain, v;
    uint8_t sta[6];
    fh_client(sta, 0);
    const uint64_t t = 300000000ull;

    fh_reset(&s);
    fh_eapol(&s, 1, false, FH_AP, sta, t + 900000ull);
    fh_eapol(&s, 2, false, FH_AP, sta, t + 920000ull);
    fh_judge(&s, t + 5000000ull, &plain);
    CHECK(plain.band == PH_BAND_HANDSHAKES && strstr(plain.headline, "Handshakes seen"),
          "premise: a handshake alone is %s %u \"%s\"", ph_band_name(plain.band), plain.score,
          plain.headline);

    /* The same handshake with a burst of disconnects in front of it. */
    fh_reset(&s);
    for (int k = 0; k < 64; k++) {
        fh_deauth(&s, sta, FH_AP, t + (uint64_t)k * 2000ull, false);
    }
    fh_eapol(&s, 1, false, FH_AP, sta, t + 900000ull);
    fh_eapol(&s, 2, false, FH_AP, sta, t + 920000ull);
    fh_judge(&s, t + 5000000ull, &v);
    CHECK_EQ(v.forced_cycles, 1);
    CHECK(v.score >= plain.score, "forced, it is not graded lower (%u vs %u)", v.score,
          plain.score);
    CHECK(v.band == PH_BAND_HANDSHAKES, "one cycle is still ordinary, not nothing (%s)",
          ph_band_name(v.band));
    CHECK(strstr(v.headline, "One drop and rejoin") != NULL,
          "and it gets the words written for it: \"%s\"", v.headline);
    CHECK(!(v.families & PH_FAM_FORCED), "without becoming a family");

    /* One unanswered PMKID request, likewise. */
    fh_reset(&s);
    fh_data(&s, FH_AP, sta, t);
    fh_eapol(&s, 1, true, FH_AP, sta, t + 100000ull);
    fh_judge(&s, t + 5000000ull, &v);
    CHECK_EQ(v.pmkid_orphans, 1);
    CHECK(v.band == PH_BAND_HANDSHAKES && strstr(v.headline, "One PMKID request"),
          "one PMKID request reads %s \"%s\"", ph_band_name(v.band), v.headline);

    /* Where 802.11w is in force the forced evidence is discounted - but not
     * to below the handshakes it was made of. */
    fh_reset(&s);
    for (int i = 0; i < 2; i++) {
        const uint64_t b = t + (uint64_t)i * 10000000ull;
        fh_deauth(&s, sta, FH_AP, b, true);
        fh_eapol(&s, 1, false, FH_AP, sta, b + 400000ull);
        fh_eapol(&s, 2, false, FH_AP, sta, b + 420000ull);
    }
    fh_judge(&s, t + 12000000ull, &v);
    CHECK(v.forced_cycles == 2 && (v.notes & PH_NOTE_MFP), "premise: two cycles, 802.11w seen");
    CHECK(v.band == PH_BAND_HANDSHAKES, "discounted, it is still handshakes heard (%s %u)",
          ph_band_name(v.band), v.score);

    /* THE FLOOR IS A FLOOR AND NOTHING MORE. A busy morning of handshakes
     * with one cycle in it stays ordinary... */
    fh_reset(&s);
    for (unsigned c = 1; c < 20u; c++) {
        uint8_t other[6];
        fh_client(other, c);
        fh_eapol(&s, 1, false, FH_AP, other, t + (uint64_t)c * 100000ull);
        fh_eapol(&s, 2, false, FH_AP, other, t + (uint64_t)c * 100000ull + 20000ull);
    }
    fh_deauth(&s, sta, FH_AP, t + 3000000ull, false);
    fh_eapol(&s, 1, false, FH_AP, sta, t + 3400000ull);
    fh_eapol(&s, 2, false, FH_AP, sta, t + 3420000ull);
    fh_judge(&s, t + 5000000ull, &v);
    CHECK(v.band == PH_BAND_HANDSHAKES && v.families == 0, "twenty joins and one cycle: %s %u",
          ph_band_name(v.band), v.score);

    /* ...and where no handshake was heard there is nothing to say out loud:
     * a single join that went nowhere is as quiet as it was. */
    fh_reset(&s);
    fh_assoc(&s, FH_AP, sta, t);
    fh_judge(&s, t + 5000000ull, &v);
    CHECK(v.touch_and_go == 1 && v.handshakes == 0 && v.band == PH_BAND_QUIET,
          "one unused join, no handshake: %s %u", ph_band_name(v.band), v.score);
}

/* ---- which network showed protection ---------------------------------- */

static uint64_t fh_four_cycles(ph_state_t *s, const uint8_t *bssid, const uint8_t *sta,
                               uint64_t t, bool mmie)
{
    for (int r = 0; r < 4; r++, t += 8000000ull) {
        for (int k = 0; k < 16; k++) {
            fh_deauth(s, sta, bssid, t + (uint64_t)k * 2000ull, mmie);
        }
        fh_eapol(s, 1, false, bssid, sta, t + 900000ull);
        fh_eapol(s, 2, false, bssid, sta, t + 920000ull);
    }
    return t;
}

static void test_fix_harvest_protection_belongs_to_the_network_that_showed_it(void)
{
    banner("harvest: a protected disconnect next door discounts nothing here");
    static const uint8_t next_door[6] = { 0x02, 0x77, 0x77, 0x00, 0x00, 0x77 };
    ph_state_t s;
    ph_verdict_t open_v, v;
    uint8_t sta[6];
    fh_client(sta, 0);
    const uint64_t t0 = 300000000ull;
    uint64_t t;

    fh_reset(&s);
    t = fh_four_cycles(&s, FH_AP, sta, t0, false);
    fh_judge(&s, t, &open_v);
    CHECK(open_v.band == PH_BAND_SUSPECTED && open_v.forced_cycles == 4,
          "premise: four cycles on an unprotected network are %s %u",
          ph_band_name(open_v.band), open_v.score);

    /* The neighbours' WPA3 router restarted four minutes ago. */
    fh_reset(&s);
    fh_deauth(&s, FH_ALL, next_door, t0 - 240000000ull, true);
    t = fh_four_cycles(&s, FH_AP, sta, t0, false);
    fh_judge(&s, t, &v);
    CHECK(v.score == open_v.score && v.band == open_v.band,
          "the same four cycles read the same: %s %u (alone: %u)", ph_band_name(v.band),
          v.score, open_v.score);
    CHECK(!(v.notes & PH_NOTE_MFP), "and no 802.11w is claimed for a network that showed none");

    /* A crowd of them does no more than one did. */
    fh_reset(&s);
    for (unsigned i = 0; i < 40u; i++) {
        uint8_t far_ap[6] = { 0x02, 0x78, 0x00, 0x00, 0x00, (uint8_t)i };
        fh_deauth(&s, FH_ALL, far_ap, t0 - 1000000ull - (uint64_t)i * 1000ull, true);
    }
    t = fh_four_cycles(&s, FH_AP, sta, t0, false);
    fh_judge(&s, t, &v);
    CHECK(v.score == open_v.score, "forty protected networks elsewhere: still %u (%u)",
          open_v.score, v.score);

    /* WHAT MUST STILL BE DISCOUNTED: the network that showed it. */
    fh_reset(&s);
    t = fh_four_cycles(&s, FH_AP, sta, t0, true);
    fh_judge(&s, t, &v);
    CHECK(v.score < open_v.score && (v.notes & PH_NOTE_MFP),
          "its own protected disconnects still discount it (%u < %u)", v.score, open_v.score);
    CHECK(v.band < PH_BAND_SUSPECTED, "to below a finding, as before (%s)",
          ph_band_name(v.band));

    /* Shown once, it is remembered through a crowd that came after... */
    fh_reset(&s);
    fh_deauth(&s, FH_ALL, FH_AP, t0 - 20000000ull, true);
    for (unsigned i = 0; i < 40u; i++) {
        uint8_t far_ap[6] = { 0x02, 0x78, 0x00, 0x00, 0x00, (uint8_t)i };
        fh_deauth(&s, FH_ALL, far_ap, t0 - 10000000ull + (uint64_t)i * 1000ull, true);
    }
    fh_deauth(&s, FH_ALL, FH_AP, t0 - 5000000ull, true);
    t = fh_four_cycles(&s, FH_AP, sta, t0, false);
    fh_judge(&s, t, &v);
    CHECK(v.score < open_v.score, "the newest to show protection are the ones kept (%u < %u)",
          v.score, open_v.score);

    /* ...and forgotten on the same clock as before: still discounted nine
     * minutes on, not eleven. */
    for (int late = 0; late < 2; late++) {
        const uint64_t at = 1000000ull + (late ? 660000000ull : 540000000ull);
        fh_reset(&s);
        fh_deauth(&s, FH_ALL, FH_AP, 1000000ull, true);
        for (uint64_t now = 2000000ull; now < at; now += 20000000ull) {
            ph_settle(&s, now);
        }
        t = fh_four_cycles(&s, FH_AP, sta, at, false);
        fh_judge(&s, t, &v);
        CHECK(late ? v.score == open_v.score : v.score < open_v.score,
              "%s minutes after it showed protection: %u (unprotected: %u)",
              late ? "eleven" : "nine", v.score, open_v.score);
    }

    /* Two networks, one protected and one not, both being worked on: the
     * unprotected one carries the finding by itself. */
    {
        uint8_t sta2[6];
        fh_client(sta2, 1);
        fh_reset(&s);
        fh_four_cycles(&s, FH_AP2, sta2, t0, true);
        t = fh_four_cycles(&s, FH_AP, sta, t0 + 1000000ull, false);
        fh_judge(&s, t, &v);
        CHECK(v.score >= open_v.score,
              "protection on one network does not excuse the other (%u vs %u)", v.score,
              open_v.score);
    }
}

/* ---- a client heard once, in a busy room ------------------------------ */

static void fh_collector(ph_state_t *s, unsigned strangers, ph_verdict_t *v)
{
    static const uint8_t collector[6] = { 0x02, 0xEE, 0xEE, 0x00, 0x00, 0x01 };
    uint64_t t = 300000000ull;
    unsigned n = 0;
    fh_reset(s);
    for (int net = 0; net < 2; net++, t += 5000000ull) {
        const uint8_t *ap = net ? FH_AP2 : FH_AP;
        fh_assoc(s, ap, collector, t);
        fh_eapol(s, 1, true, ap, collector, t + 10000ull);
        /* The room: other radios heard while the collector stays silent. */
        for (unsigned k = 0; k < strangers; k++) {
            fh_stranger(s, n++, t + 20000ull + (uint64_t)k * 30000ull);
        }
        ph_settle(s, t + 2500000ull);
    }
    fh_judge(s, t, v);
}

static void test_fix_harvest_a_busy_room_does_not_unhear_a_client(void)
{
    banner("harvest: a client heard once stays heard while its conversation is being judged");
    ph_state_t s;
    ph_verdict_t quiet, v;

    fh_collector(&s, 0, &quiet);
    CHECK(quiet.pmkid_orphans == 2 && quiet.band == PH_BAND_HARVEST_LIKELY,
          "premise: in an empty room the collector is %s %u", ph_band_name(quiet.band),
          quiet.score);

    /* Sixty other radios pass through the room in each two seconds the
     * collector spends saying nothing. */
    fh_collector(&s, 60, &v);
    CHECK(v.pmkid_orphans == 2, "both unanswered requests are still billed (%u)",
          (unsigned)v.pmkid_orphans);
    CHECK(v.band == quiet.band && v.score == quiet.score,
          "and the verdict is the one an empty room gives: %s %u (%u)", ph_band_name(v.band),
          v.score, quiet.score);

    /* THE RULE ITSELF IS UNTOUCHED: a client never heard at all is owed
     * nothing, in a busy room or an empty one. */
    {
        static const uint8_t pocket[6] = { 0x02, 0xEE, 0xEE, 0x00, 0x00, 0x02 };
        const uint64_t t = 300000000ull;
        fh_reset(&s);
        for (int net = 0; net < 2; net++) {
            fh_eapol(&s, 1, true, net ? FH_AP2 : FH_AP, pocket, t + (uint64_t)net * 100000ull);
        }
        for (unsigned k = 0; k < 60u; k++) {
            fh_stranger(&s, k, t + 200000ull + (uint64_t)k * 30000ull);
        }
        fh_judge(&s, t + 5000000ull, &v);
        CHECK(v.pmkid_orphans == 0 && !(v.families & PH_FAM_PMKID),
              "a client nobody heard has no missing answer (%u)", (unsigned)v.pmkid_orphans);
    }

    /* Heard AFTER its message 1, by one ordinary frame: that counts too, as
     * it always did. */
    {
        static const uint8_t late[6] = { 0x02, 0xEE, 0xEE, 0x00, 0x00, 0x03 };
        const uint64_t t = 300000000ull;
        fh_reset(&s);
        fh_eapol(&s, 1, true, FH_AP, late, t);
        {
            pharos_ev_dot11_t f;
            memset(&f, 0, sizeof(f));
            f.type = PHAROS_FT_MGMT;
            f.subtype = PHAROS_ST_PROBE_REQ;
            memcpy(f.a1, FH_ALL, 6);
            memcpy(f.a2, late, 6);
            memcpy(f.a3, FH_ALL, 6);
            ph_observe(&s, &f, t + 500000ull);
        }
        for (unsigned k = 0; k < 60u; k++) {
            fh_stranger(&s, k, t + 600000ull + (uint64_t)k * 20000ull);
        }
        fh_judge(&s, t + 5000000ull, &v);
        CHECK(v.pmkid_orphans == 1, "heard once, after: its silence is its own (%u)",
              (unsigned)v.pmkid_orphans);
    }
}

/* ---- one join that stopped after message 1 ---------------------------- */

/* ONE EVENT SEEN TWICE IS STILL ONE EVENT. On a network whose access point
 * puts a PMKID in message 1, every join that stops there is, by
 * construction, both "a request nobody answered" and "a join nobody used":
 * the phone that walked out of range between asking to join and answering,
 * as much as the collector. Two of them are a pattern; one is a Tuesday. */
static void test_fix_harvest_one_stalled_join_is_one_event(void)
{
    banner("harvest: one join that stalled after a PMKID is one event, not two");
    static const uint8_t walker[6] = { 0x02, 0xEE, 0xEE, 0x00, 0x00, 0x04 };
    ph_state_t s;
    ph_verdict_t v;
    const uint64_t t = 300000000ull;

    /* Asks to join, is sent message 1 four times on the access point's
     * retry timer, never answers, is given up on. */
    fh_reset(&s);
    fh_assoc(&s, FH_AP, walker, t);
    fh_eapol(&s, 1, true, FH_AP, walker, t + 10000ull);
    fh_eapol(&s, 1, true, FH_AP, walker, t + 110000ull);
    fh_eapol(&s, 1, true, FH_AP, walker, t + 1110000ull);
    fh_eapol(&s, 1, true, FH_AP, walker, t + 2110000ull);
    fh_deauth(&s, walker, FH_AP, t + 3110000ull, false);
    for (uint64_t k = t + 2200000ull; k < t + 10000000ull; k += 50000ull) {
        ph_settle(&s, k);
    }
    fh_judge(&s, t + 10000000ull, &v);
    CHECK(v.pmkid_orphans == 1 && v.touch_and_go == 1, "both halves are counted (%u, %u)",
          (unsigned)v.pmkid_orphans, (unsigned)v.touch_and_go);
    CHECK(v.families == 0, "neither is a family (%02x)", v.families);
    CHECK(v.band < PH_BAND_SUSPECTED, "and nobody is accused (%s %u)", ph_band_name(v.band),
          v.score);

    /* The second one, on another network, is the pattern. */
    fh_assoc(&s, FH_AP2, walker, t + 12000000ull);
    fh_eapol(&s, 1, true, FH_AP2, walker, t + 12010000ull);
    fh_judge(&s, t + 16000000ull, &v);
    CHECK(v.band >= PH_BAND_SUSPECTED && (v.families & PH_FAM_PMKID),
          "twice is a finding (%s %u)", ph_band_name(v.band), v.score);
}

void test_fix_harvest(void)
{
    test_fix_harvest_broadcast_reaches_clients_it_has_no_row_for();
    test_fix_harvest_one_broadcast_is_one_drop();
    test_fix_harvest_evidence_never_grades_below_no_evidence();
    test_fix_harvest_protection_belongs_to_the_network_that_showed_it();
    test_fix_harvest_a_busy_room_does_not_unhear_a_client();
    test_fix_harvest_one_stalled_join_is_one_event();
}

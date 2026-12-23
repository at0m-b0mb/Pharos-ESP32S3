/* Pharos host tests, part eleven: Harvest - handshake collection.
 *
 * Two things under test. First the EAPOL parser, against frames built byte by
 * byte, because it reads attacker-chosen input and must never walk off the
 * end. Then the engine, whose whole job is to tell a forced capture apart from
 * the handshakes every network performs all day.
 */
#include "pharos_dot11.h"
#include "pharos_harvest.h"
#include "test_support.h"

/* ph_settle() now takes a clock, because "unanswered" is meaningless without
 * one: a solicitation younger than PH_PMKID_GRACE_US has simply not been
 * replied to YET. Every pre-existing call here means "the sweep ended", which
 * is exactly what a stamp far past the grace window expresses. The cases that
 * care about the timing say so with a real timestamp instead. */
/* ...AND IT NOW AGES WHAT IT KEEPS, so "the sweep ended" can no longer be the
 * end of time: settled at the last microsecond there is, everything the test
 * just fed would be two minutes stale and forgotten. A minute is past every
 * grace period here and inside every memory. */
#define SWEEP_END 60000000ull

/* THE RECEIVER THESE CASES ASSUME. The engine bills an absence - a message 2
 * that never came, a client that joined and never spoke - only if it was
 * told the receiver stayed on the channel to hear it (ph_hearing). Everything
 * below that is not about that rule describes a receiver that heard it all,
 * and says so here, once. The cases about the rule use ph_reset() and state
 * their own hearing. */
static void h_reset(ph_state_t *s)
{
    ph_reset(s);
    ph_hearing(s, PH_HEAR_EVERYTHING, 0);
}

/* ---- frame construction ---------------------------------------------- */

static const uint8_t AP[6]  = { 0x02, 0xAA, 0xBB, 0x00, 0x00, 0x01 };
static const uint8_t STA[6] = { 0x02, 0xCC, 0xDD, 0x00, 0x00, 0x09 };

/* Builds an unprotected EAPOL-Key data frame. msg is 1..4; pmkid adds the KDE
 * that makes message 1 the clientless attack. Returns the length. */
static size_t mk_eapol(uint8_t *buf, size_t cap, int msg, bool pmkid, bool qos,
                       bool pairwise)
{
    memset(buf, 0, cap);
    size_t o = 0;
    /* Frame control: data frame, QoS variant if asked. */
    buf[0] = (uint8_t)(qos ? 0x88 : 0x08);
    buf[1] = (msg == 1 || msg == 3) ? 0x02 : 0x01; /* FromDS : ToDS */
    o = 24;
    if (qos) o += 2;

    /* Addresses. M1/M3 come from the AP, M2/M4 from the client. */
    if (msg == 1 || msg == 3) {
        memcpy(buf + 4, STA, 6);  /* a1 = receiver */
        memcpy(buf + 10, AP, 6);  /* a2 = transmitter */
        memcpy(buf + 16, AP, 6);  /* a3 */
    } else {
        memcpy(buf + 4, AP, 6);
        memcpy(buf + 10, STA, 6);
        memcpy(buf + 16, AP, 6);
    }

    /* LLC/SNAP + EAPOL ethertype (network byte order). */
    static const uint8_t snap[6] = { 0xAA, 0xAA, 0x03, 0x00, 0x00, 0x00 };
    memcpy(buf + o, snap, 6); o += 6;
    buf[o++] = 0x88; buf[o++] = 0x8E;

    /* EAPOL header: version, type 3 = EAPOL-Key, length. */
    buf[o++] = 0x02;
    buf[o++] = 0x03;
    buf[o++] = 0x00; buf[o++] = 0x5F;

    buf[o++] = 0x02; /* RSN descriptor */

    /* key_info, big-endian. Bit 3 pairwise, 6 install, 7 ack, 8 mic, 9 secure. */
    uint16_t info = 0;
    if (pairwise) info |= 0x0008;
    switch (msg) {
    case 1: info |= 0x0080; break;                    /* ack            */
    case 2: info |= 0x0100; break;                    /* mic            */
    case 3: info |= 0x0080 | 0x0100 | 0x0040; break;  /* ack+mic+install*/
    case 4: info |= 0x0100 | 0x0200; break;           /* mic+secure     */
    default: break;
    }
    buf[o++] = (uint8_t)(info >> 8);
    buf[o++] = (uint8_t)(info & 0xFF);

    /* key_len(2) replay(8) nonce(32) iv(16) rsc(8) reserved(8) mic(16). */
    o += 2 + 8 + 32 + 16 + 8 + 8 + 16;

    /* key_data_len + key data. */
    if (pmkid) {
        const uint16_t kd = 22;
        buf[o++] = (uint8_t)(kd >> 8);
        buf[o++] = (uint8_t)(kd & 0xFF);
        buf[o++] = 0xDD; buf[o++] = 0x14;
        buf[o++] = 0x00; buf[o++] = 0x0F; buf[o++] = 0xAC; buf[o++] = 0x04;
        o += 16; /* the PMKID itself - never read, never stored */
    } else {
        buf[o++] = 0x00; buf[o++] = 0x00;
    }
    return o;
}

/* A PMKID IS A KDE, NOT A BYTE PATTERN.
 *
 * has_pmkid used to be set by sliding a six-byte comparison along the whole
 * key-data field at every offset, never reading the KDE's own length byte -
 * a five-of-six wildcard match anywhere in the blob, including straight
 * through a nonce or an MIC, and including a KDE far too short to carry the
 * sixteen bytes a PMKID is.
 *
 * Harvest reports has_pmkid as somebody soliciting a key to crack offline,
 * so a coincidence in a field full of random bytes became an accusation
 * against an ordinary network. */
static void test_eapol_pmkid_must_be_a_real_kde(void)
{
    banner("dot11: a PMKID is a KDE, not a byte pattern found anywhere");

    uint8_t buf[256];
    pharos_eapol_t e;

    /* A genuine one still parses. */
    {
        const size_t n = mk_eapol(buf, sizeof(buf), 1, true, false, true);
        CHECK(pharos_dot11_eapol(buf, n, &e), "message 1 parses");
        CHECK(e.has_pmkid, "a real PMKID KDE is still found");
    }

    /* THE SAME SIX BYTES, NOT AT A KDE BOUNDARY. Built by hand: one real KDE
     * that is NOT a PMKID, whose payload happens to contain the sequence. A
     * walker steps over it; a scanner trips on it. */
    {
        const size_t n = mk_eapol(buf, sizeof(buf), 1, false, false, true);
        /* Overwrite the empty key-data with a 24-byte blob: a vendor KDE of
         * type 0x01 (not 0x04) whose data carries the PMKID signature. */
        const size_t kd_len_off = n - 2u;
        buf[kd_len_off]     = 0x00;
        buf[kd_len_off + 1] = 0x18;          /* 24 bytes of key data */
        uint8_t *kd = buf + kd_len_off + 2u;
        kd[0] = 0xDD; kd[1] = 0x16;          /* vendor KDE, 22 bytes */
        kd[2] = 0x00; kd[3] = 0x0F; kd[4] = 0xAC; kd[5] = 0x01; /* NOT 04 */
        /* and inside its payload, the pattern a scanner would match */
        kd[6] = 0xDD; kd[7] = 0x14;
        kd[8] = 0x00; kd[9] = 0x0F; kd[10] = 0xAC; kd[11] = 0x04;
        memset(kd + 12, 0x5A, 12);
        CHECK(pharos_dot11_eapol(buf, kd_len_off + 2u + 24u, &e),
              "the frame still parses");
        CHECK(!e.has_pmkid,
              "the signature inside another KDE's payload was read as a PMKID");
    }

    /* A KDE THAT CLAIMS TO BE A PMKID BUT IS TOO SHORT TO HOLD ONE. */
    {
        const size_t n = mk_eapol(buf, sizeof(buf), 1, false, false, true);
        const size_t kd_len_off = n - 2u;
        buf[kd_len_off]     = 0x00;
        buf[kd_len_off + 1] = 0x08;
        uint8_t *kd = buf + kd_len_off + 2u;
        kd[0] = 0xDD; kd[1] = 0x06;          /* 6 bytes: no room for 16 */
        kd[2] = 0x00; kd[3] = 0x0F; kd[4] = 0xAC; kd[5] = 0x04;
        kd[6] = 0x00; kd[7] = 0x00;
        CHECK(pharos_dot11_eapol(buf, kd_len_off + 2u + 8u, &e),
              "the short frame still parses");
        CHECK(!e.has_pmkid,
              "a KDE too short to carry a PMKID was read as carrying one");
    }

    /* THE KEY DATA MUST ACTUALLY BE IN THE FRAME.
     *
     * key_data_len is a number the transmitter chose; the bytes it describes
     * are the only evidence. A frame that declares a hundred bytes of KDEs and
     * carries twenty-two has not shown us a PMKID solicitation - it has shown
     * us a truncated frame making a claim. Walking the chain to the declared
     * length instead of the frame's own length both reads past the frame and
     * lets the first believable six bytes stand in for the whole KDE.
     *
     * has_pmkid becomes PHAROS_DOT11_F_PMKID, which Harvest latches as
     * m1_pending_pmkid and bills as a pmkid_orphan; two of those light
     * PH_FAM_PMKID and add 46 points, clearing SUSPECTED. So this guard is the
     * only thing between a malformed frame and the lens telling an operator
     * somebody is collecting their handshakes to crack offline. */
    {
        const size_t n = mk_eapol(buf, sizeof(buf), 1, true, false, true);
        const size_t kd_len_off = n - 22u - 2u;
        /* The KDE bytes that follow are a genuine, well-formed PMKID KDE. The
         * ONLY defect is that key_data_len over-claims. */
        buf[kd_len_off]     = 0x00;
        buf[kd_len_off + 1] = 100;            /* declares 100, carries 22 */
        CHECK(pharos_dot11_eapol(buf, n, &e),
              "the over-claiming frame still parses");
        CHECK_EQ(e.msg, 1);
        CHECK(!e.has_pmkid,
              "key_data_len over-claimed past the frame and the KDE chain was "
              "still walked - a truncated frame reported a PMKID solicitation");

        /* The maximum lie, for the same reason. */
        buf[kd_len_off]     = 0xFFu;
        buf[kd_len_off + 1] = 0xFFu;
        CHECK(pharos_dot11_eapol(buf, n, &e), "kd_len=65535 still parses");
        CHECK(!e.has_pmkid, "kd_len=65535 reported a PMKID");
    }

    /* The same property from the other direction: ONE honest KDE, a dishonest
     * length, and nothing a scanner could mistake for a PMKID at offset zero.
     * The walker steps over the 22-byte vendor KDE and, if it trusts kd_len
     * rather than len, reads the next KDE header from past the end of the
     * frame. Under a sanitiser this is a heap-buffer-overflow; without one it
     * is whatever the Wi-Fi driver left in the next bytes of its DMA buffer,
     * which is to say has_pmkid becomes a coin flip on adjacent memory. */
    {
        const size_t n = mk_eapol(buf, sizeof(buf), 1, false, false, true);
        const size_t kd_len_off = n - 2u;
        buf[kd_len_off]     = 0x00;
        buf[kd_len_off + 1] = 100;            /* declares 100, carries 22 */
        uint8_t *kd = buf + kd_len_off + 2u;
        kd[0] = 0xDD; kd[1] = 0x14;           /* vendor KDE, 20 bytes of data */
        kd[2] = 0x00; kd[3] = 0x0F; kd[4] = 0xAC; kd[5] = 0x01; /* NOT 04 */
        memset(kd + 6, 0x5A, 16);
        /* Plant a PMKID signature in the bytes AFTER the frame ends, where a
         * walker that trusts kd_len will look for the second KDE header. */
        uint8_t *past = kd + 22u;
        past[0] = 0xDDu; past[1] = 0x14u;
        past[2] = 0x00u; past[3] = 0x0Fu; past[4] = 0xACu; past[5] = 0x04u;
        memset(past + 6, 0xA5, 16);
        CHECK(pharos_dot11_eapol(buf, kd_len_off + 2u + 22u, &e),
              "the frame ending after one KDE still parses");
        CHECK(!e.has_pmkid,
              "the KDE chain was walked past the end of the frame - bytes the "
              "frame never contained were read as a PMKID solicitation");
    }
}


static void test_eapol_parser(void)
{
    banner("harvest: the EAPOL parser");
    uint8_t buf[256];
    pharos_eapol_t e;

    for (int msg = 1; msg <= 4; msg++) {
        const size_t n = mk_eapol(buf, sizeof(buf), msg, false, false, true);
        CHECK(pharos_dot11_eapol(buf, n, &e), "message %d parses", msg);
        CHECK_EQ(e.msg, msg);
        CHECK(e.is_pairwise, "message %d is pairwise", msg);
        CHECK(!e.has_pmkid, "message %d has no PMKID", msg);
    }

    /* The QoS variant shifts the body by two bytes; getting that wrong reads
     * the SNAP header from the wrong offset and silently sees nothing. */
    size_t n = mk_eapol(buf, sizeof(buf), 1, false, true, true);
    CHECK(pharos_dot11_eapol(buf, n, &e), "QoS data frame parses");
    CHECK_EQ(e.msg, 1);

    /* PMKID in message 1: the clientless route. */
    n = mk_eapol(buf, sizeof(buf), 1, true, false, true);
    CHECK(pharos_dot11_eapol(buf, n, &e), "PMKID frame parses");
    CHECK(e.has_pmkid, "PMKID KDE found");

    /* A group rekey is routine housekeeping, not a handshake. */
    n = mk_eapol(buf, sizeof(buf), 1, false, false, false);
    CHECK(pharos_dot11_eapol(buf, n, &e), "group rekey parses");
    CHECK(!e.is_pairwise, "group rekey is not pairwise");
    CHECK_EQ(e.msg, 0);

    /* A protected frame is ciphertext; parsing it would be reading noise. */
    n = mk_eapol(buf, sizeof(buf), 1, false, false, true);
    buf[1] |= 0x40;
    CHECK(!pharos_dot11_eapol(buf, n, &e), "protected frame refused");

    /* Not EAPOL at all. */
    n = mk_eapol(buf, sizeof(buf), 1, false, false, true);
    buf[24 + 6] = 0x08; buf[24 + 7] = 0x00; /* IPv4 ethertype */
    CHECK(!pharos_dot11_eapol(buf, n, &e), "plain IP data frame ignored");

    /* Management frames are not data frames. */
    n = mk_eapol(buf, sizeof(buf), 1, false, false, true);
    buf[0] = 0x80; /* beacon */
    CHECK(!pharos_dot11_eapol(buf, n, &e), "beacon ignored");

    /* THE safety property: truncation at every length must never read past the
     * buffer and never crash. Run under a sanitiser this is the test that
     * matters, because the input is chosen by whoever is transmitting. */
    const size_t full = mk_eapol(buf, sizeof(buf), 1, true, false, true);
    for (size_t cut = 0; cut <= full; cut++) {
        uint8_t tmp[256];
        memcpy(tmp, buf, cut);
        pharos_eapol_t junk;
        (void)pharos_dot11_eapol(tmp, cut, &junk); /* must simply not explode */
        /* AND IT MUST NOT INVENT EVIDENCE. The full frame's key data is 22
         * bytes; every shorter length is a frame that does not contain them,
         * so no truncation may ever yield a PMKID. */
        CHECK(cut >= full || !junk.has_pmkid,
              "a frame truncated to %zu of %zu bytes reported a PMKID", cut, full);
    }
    CHECK(true, "every truncation length survived");

    CHECK(!pharos_dot11_eapol(NULL, 40, &e), "NULL buffer refused");
    CHECK(!pharos_dot11_eapol(buf, full, NULL), "NULL out refused");
}

/* ---- the engine ------------------------------------------------------- */

/* These return a pointer into a small rotating pool rather than a value: the
 * call sites feed them straight to ph_observe(), and you cannot take the
 * address of a function's return value in C. */
static pharos_ev_dot11_t g_evpool[4];
static unsigned g_evnext;
/* The channel the receiver was on when the next frames were heard. 0, the
 * default, is a capture that did not say - which only PH_HEAR_EVERYTHING
 * can vouch for. */
static uint8_t g_ev_channel;

static pharos_ev_dot11_t *ev_slot(void)
{
    pharos_ev_dot11_t *f = &g_evpool[g_evnext++ % 4u];
    memset(f, 0, sizeof(*f));
    f->channel = g_ev_channel;
    return f;
}

static const pharos_ev_dot11_t *ev_deauth(const uint8_t *dst, const uint8_t *bssid)
{
    pharos_ev_dot11_t *f = ev_slot();
    f->type = PHAROS_FT_MGMT;
    f->subtype = PHAROS_ST_DEAUTH;
    memcpy(f->a1, dst, 6);
    memcpy(f->a2, bssid, 6);
    memcpy(f->a3, bssid, 6);
    return f;
}

/* The SAME disconnect, but protected. A group-addressed 802.11w deauth is not
 * encrypted - BIP leaves the Protected bit clear and appends a Management MIC
 * element instead - which pharos_radio reports as PHAROS_DOT11_F_MFP_SEEN.
 * This is how the engine learns about 11w on real air: pharos_lens_harvest
 * builds its context with `.mfp_required = false` and the comment "the engine
 * also learns this from the air". */
static const pharos_ev_dot11_t *ev_deauth_mfp(const uint8_t *dst, const uint8_t *bssid)
{
    pharos_ev_dot11_t *f = ev_slot();
    f->type = PHAROS_FT_MGMT;
    f->subtype = PHAROS_ST_DEAUTH;
    memcpy(f->a1, dst, 6);
    memcpy(f->a2, bssid, 6);
    memcpy(f->a3, bssid, 6);
    f->flags |= PHAROS_DOT11_F_MFP_SEEN;
    return f;
}

static const pharos_ev_dot11_t *ev_eapol(int msg, bool pmkid, const uint8_t *bssid,
                                         const uint8_t *client)
{
    pharos_ev_dot11_t *f = ev_slot();
    f->type = PHAROS_FT_DATA;
    f->eapol = (uint8_t)msg;
    if (msg == 1 || msg == 3) {
        memcpy(f->a1, client, 6);
        memcpy(f->a2, bssid, 6);
    } else {
        memcpy(f->a1, bssid, 6);
        memcpy(f->a2, client, 6);
    }
    memcpy(f->a3, bssid, 6);
    if (pmkid) f->flags |= PHAROS_DOT11_F_PMKID;
    return f;
}

static ph_context_t ctx_of(uint16_t dwell, bool mfp)
{
    ph_context_t c;
    memset(&c, 0, sizeof(c));
    c.dwell_permil = dwell;
    c.yield_permil = 1000;
    c.mfp_required = mfp;
    return c;
}

/* An ordinary data frame FROM a client: proof we can hear that radio. */
static const pharos_ev_dot11_t *ev_from_client(const uint8_t *bssid,
                                               const uint8_t *client)
{
    pharos_ev_dot11_t *f = ev_slot();
    f->type = PHAROS_FT_DATA;
    memcpy(f->a1, bssid, 6);
    memcpy(f->a2, client, 6);
    memcpy(f->a3, bssid, 6);
    return f;
}


/* BAND STEERING IS NOT HARVESTING. A dual-band router kicks its one sticky
 * laptop off 2.4 GHz every couple of minutes; it comes straight back and
 * does a fresh handshake, then uses the network. Six of those in ten
 * minutes read "Clients are being knocked off and their handshakes taken". */
static void test_harvest_band_steering_is_not_a_harvest(void)
{
    banner("harvest: a router steering one client, minutes apart, is not a harvest");
    static const uint8_t ap[6] = { 0x3c, 0x22, 0xfb, 0, 0, 0x01 };
    static const uint8_t lap[6] = { 0x34, 0x13, 0xe8, 0, 0, 0x02 };
    ph_state_t s;
    h_reset(&s);
    uint64_t t = 1000000ull;
    for (int steer = 0; steer < 6; steer++) {
        ph_observe(&s, ev_deauth(lap, ap), t);
        ph_observe(&s, ev_eapol(1, false, ap, lap), t + 800000ull);
        ph_observe(&s, ev_eapol(2, false, ap, lap), t + 820000ull);
        for (int d = 0; d < 20; d++) {
            ph_observe(&s, ev_from_client(ap, lap), t + 2000000ull + (uint64_t)d * 5000000ull);
        }
        t += 100000000ull; /* ~100 s between steers */
    }
    ph_context_t c = ctx_of(1000, false);
    ph_verdict_t v;
    ph_settle(&s, t);
    ph_evaluate(&s, &c, &v);
    CHECK(v.band < PH_BAND_SUSPECTED, "six steers over ten minutes read %s (forced %u)",
          ph_band_name(v.band), (unsigned)v.forced_cycles);

    /* ...six kicks in half a minute are the attack. */
    h_reset(&s);
    t = 1000000ull;
    for (int k = 0; k < 6; k++) {
        ph_observe(&s, ev_deauth(lap, ap), t);
        ph_observe(&s, ev_eapol(1, false, ap, lap), t + 800000ull);
        ph_observe(&s, ev_eapol(2, false, ap, lap), t + 820000ull);
        t += 5000000ull;
    }
    ph_settle(&s, t);
    ph_evaluate(&s, &c, &v);
    CHECK(v.band >= PH_BAND_SUSPECTED, "six kicks in thirty seconds read %s",
          ph_band_name(v.band));
}

/* A DENSE FLAT. Thirty routers' beacons filled the "heard" table before any
 * client spoke, so no client's silence counted and the PMKID harvest the
 * engine exists for read SUSPECTED instead of LIKELY. */
static void test_harvest_routers_do_not_fill_the_heard_table(void)
{
    banner("harvest: thirty routers heard first do not deafen it to clients");
    static const uint8_t ap[6] = { 0x3c, 0x22, 0xfb, 0, 0, 0x01 };
    ph_state_t s;
    h_reset(&s);
    uint64_t t = 1000000ull;
    for (int r = 0; r < 30; r++) {
        pharos_ev_dot11_t *b = ev_slot();
        b->type = PHAROS_FT_MGMT;
        b->subtype = PHAROS_ST_BEACON;
        b->a2[0] = 0x3c; b->a2[5] = (uint8_t)(0x10 + r);
        memcpy(b->a3, b->a2, 6);
        ph_observe(&s, b, t);
        t += 10000ull;
    }
    CHECK_EQ(s.heard_n, 0);
    /* Then the clientless attack: two radios soliciting PMKIDs, never
     * finishing, across two networks. */
    static const uint8_t ap2[6] = { 0x3c, 0x22, 0xfb, 0, 0, 0x02 };
    for (int i = 0; i < 2; i++) {
        uint8_t cl[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, (uint8_t)(0x50 + i) };
        const uint8_t *nets[2] = { ap, ap2 };
        for (int k = 0; k < 2; k++) {
            /* associates, solicits a PMKID, never uses the network */
            pharos_ev_dot11_t *a = ev_slot();
            a->type = PHAROS_FT_MGMT;
            a->subtype = PHAROS_ST_ASSOC_REQ;
            memcpy(a->a1, nets[k], 6);
            memcpy(a->a2, cl, 6);
            memcpy(a->a3, nets[k], 6);
            ph_observe(&s, a, t);
            ph_observe(&s, ev_eapol(1, true, nets[k], cl), t + 100000ull);
            t += 5000000ull;
        }
    }
    ph_context_t c = ctx_of(1000, false);
    ph_verdict_t v;
    ph_settle(&s, t + 5000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(v.band == PH_BAND_HARVEST_LIKELY, "the harvest is still seen in a dense flat (%s %u)",
          ph_band_name(v.band), v.score);
}

static void test_harvest_one_pmkid_is_a_tuesday(void)
{
    banner("harvest: a single PMKID request is not an attack");

    /* THE FALSE POSITIVE, REPORTED FROM HARDWARE.
     *
     * Camped on a quiet home network with nothing running against it, the
     * device said SUSPECTED 46/96, "A PMKID was requested and never
     * completed". PMKID in message 1 is ROUTINE - it is how PMK caching and
     * fast roaming work - so this accused an ordinary roam of being an
     * attack, on a network nobody was touching. */
    ph_state_t s;
    h_reset(&s);

    const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x60 };
    const uint8_t cl[6] = { 0xaa, 0xbb, 0xcc, 0x01, 0x02, 0x03 };

    ph_observe(&s, ev_from_client(ap, cl), 1000);      /* audible client   */
    ph_observe(&s, ev_eapol(1, true, ap, cl), 2000);   /* one solicitation */
    ph_settle(&s, SWEEP_END);

    ph_context_t ctx = { .dwell_permil = 1000, .yield_permil = 1000 };
    ph_verdict_t v;
    ph_evaluate(&s, &ctx, &v);

    CHECK(v.pmkid_orphans == 1, "the orphan is still counted");
    CHECK(!(v.families & PH_FAM_PMKID), "but one does not light a family");
    CHECK(v.score < 40, "and does not reach SUSPECTED (%u)", v.score);
}

static void test_harvest_unheard_client_is_not_evidence(void)
{
    banner("harvest: a message is not missing from a radio we never hear");

    /* Message 1 comes from the ACCESS POINT, message 2 from the CLIENT, and
     * this device has one antenna. An AP at -40 dBm is loud; the phone it is
     * talking to may be in a pocket. Counting that silence as an abandoned
     * handshake measures our own antenna, not an attacker. */
    ph_state_t s;
    h_reset(&s);

    const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x61 };
    const uint8_t cl[6] = { 0xaa, 0xbb, 0xcc, 0x01, 0x02, 0x04 };

    ph_observe(&s, ev_eapol(1, true, ap, cl), 2000); /* nothing FROM cl */
    ph_settle(&s, SWEEP_END);

    ph_context_t ctx = { .dwell_permil = 1000, .yield_permil = 1000 };
    ph_verdict_t v;
    ph_evaluate(&s, &ctx, &v);

    CHECK(v.pmkid_orphans == 0, "an unheard client orphans nothing");
    CHECK(!(v.families & PH_FAM_PMKID), "and lights no family");
}

static void test_harvest_repeated_pmkid_still_fires(void)
{
    banner("harvest: repeated unanswered requests are still the attack");

    /* The fix must not blind the lens to the thing it exists for. */
    ph_state_t s;
    h_reset(&s);

    const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x62 };
    for (unsigned i = 0; i < 4u; i++) {
        const uint8_t cl[6] = { 0xaa, 0xbb, 0xcc, 0x09, 0x09, (uint8_t)i };
        ph_observe(&s, ev_from_client(ap, cl), 1000 + i);
        ph_observe(&s, ev_eapol(1, true, ap, cl), 2000 + i);
    }
    ph_settle(&s, SWEEP_END);

    ph_context_t ctx = { .dwell_permil = 1000, .yield_permil = 1000 };
    ph_verdict_t v;
    ph_evaluate(&s, &ctx, &v);

    CHECK(v.pmkid_orphans == 4, "all four are counted");
    CHECK(v.families & PH_FAM_PMKID, "and the family fires");
    CHECK(v.score >= 34, "with a score worth showing (%u)", v.score);
}

static const pharos_ev_dot11_t *ev_assoc(const uint8_t *bssid,
                                        const uint8_t *client)
{
    pharos_ev_dot11_t *f = ev_slot();
    f->type = PHAROS_FT_MGMT;
    f->subtype = PHAROS_ST_ASSOC_REQ;
    memcpy(f->a1, bssid, 6);
    memcpy(f->a2, client, 6);
    memcpy(f->a3, bssid, 6);
    return f;
}

static void test_harvest_touch_and_go(void)
{
    banner("harvest: joined the network and never used it");

    /* THE FRAME THAT ACTUALLY ARRIVES.
     *
     * A live PMKID attack ran against this device for several minutes and
     * every EAPOL counter stayed at zero - message 1 is one brief data frame
     * and camping on the right channel is not enough to be holding the
     * receiver open at the exact moment it passes. The association request
     * before it is MANAGEMENT: unencrypted, always delivered, unskippable. */
    ph_state_t s;
    h_reset(&s);
    const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x70 };

    for (unsigned i = 0; i < 2u; i++) {
        const uint8_t cl[6] = { 0xde, 0xad, 0xbe, 0xef, 0x00, (uint8_t)i };
        ph_observe(&s, ev_assoc(ap, cl), 1000 + i * 1000);
    }

    ph_context_t ctx = { .dwell_permil = 1000, .yield_permil = 1000 };
    ph_verdict_t v;
    /* Not yet: a client that associated a millisecond ago has not had time
     * to send anything. */
    ph_settle(&s, 500000ull);
    ph_evaluate(&s, &ctx, &v);
    CHECK(v.touch_and_go == 0, "half a second of silence is not \"never\" (%u)",
          (unsigned)v.touch_and_go);
    ph_settle(&s, 2000ull + PH_USE_LISTEN_US);
    ph_evaluate(&s, &ctx, &v);

    CHECK(v.assoc_reqs == 2, "both approaches are seen");
    CHECK(v.touch_and_go == 2, "and neither carried any traffic");
    CHECK(v.families & PH_FAM_TOUCH_GO, "the family fires");
    CHECK(v.band >= PH_BAND_SUSPECTED, "and it is suspicious (%s)",
          ph_band_name(v.band));

    /* THE WORDS MUST NAME THE EVIDENCE THAT FIRED.
     *
     * On hardware this said "A handshake was captured in a way that looks
     * deliberate" while `handshakes seen` was zero: the association family
     * had raised the score and the headline still described the handshake
     * family. A verdict that misreports its own reason sends the operator
     * looking for the wrong thing. */
    CHECK(v.handshakes == 0, "no handshake was seen at all");
    CHECK(strstr(v.headline, "handshake") == NULL,
          "so the headline must not mention one: %s", v.headline);
    CHECK(strstr(v.headline, "join") != NULL,
          "it names the joining instead: %s", v.headline);
}

static void test_harvest_a_real_client_is_not_a_harvester(void)
{
    banner("harvest: a client that joins and USES the network is fine");

    /* THE NEGATIVE THIS EXISTS FOR. Every phone in the building associates.
     * What separates them from a harvester is that they go on to do
     * something. */
    ph_state_t s;
    h_reset(&s);
    const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x71 };

    for (unsigned i = 0; i < 4u; i++) {
        const uint8_t cl[6] = { 0xc0, 0xff, 0xee, 0x00, 0x00, (uint8_t)i };
        ph_observe(&s, ev_assoc(ap, cl), 1000 + i * 1000);
        ph_observe(&s, ev_from_client(ap, cl), 2000 + i * 1000); /* uses it */
    }

    ph_context_t ctx = { .dwell_permil = 1000, .yield_permil = 1000 };
    ph_verdict_t v;
    ph_settle(&s, SWEEP_END);
    ph_evaluate(&s, &ctx, &v);

    CHECK(v.assoc_reqs == 4, "all four approaches are seen");
    CHECK(v.touch_and_go == 0, "none of them is a touch-and-go");
    CHECK(!(v.families & PH_FAM_TOUCH_GO), "and the family stays quiet");
}

static void test_harvest_one_failed_join_is_not_an_attack(void)
{
    banner("harvest: one failed join is a wrong password, not a harvester");

    ph_state_t s;
    h_reset(&s);
    const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x72 };
    const uint8_t cl[6] = { 0x0b, 0xad, 0x00, 0x00, 0x00, 0x01 };
    ph_observe(&s, ev_assoc(ap, cl), 1000);

    ph_context_t ctx = { .dwell_permil = 1000, .yield_permil = 1000 };
    ph_verdict_t v;
    ph_settle(&s, SWEEP_END);
    ph_evaluate(&s, &ctx, &v);

    CHECK(v.touch_and_go == 1, "it is counted");
    CHECK(!(v.families & PH_FAM_TOUCH_GO), "but one does not light a family");
    CHECK(v.band < PH_BAND_SUSPECTED, "and does not accuse anybody (%s)",
          ph_band_name(v.band));
}

static void test_harvest_no_pmkid_offered_is_a_finding(void)
{
    banner("harvest: \"none offered\" is a result, not a blank");

    /* A ZERO ON THE PMKID ROW MEANT TWO OPPOSITE THINGS.
     *
     * "nothing has happened yet" and "this network cannot be attacked that
     * way at all" rendered identically. The second is a security finding -
     * the clientless attack simply does not work against an AP that hands out
     * no PMKIDs - and it was being drawn as an empty cell. */
    ph_state_t s;
    h_reset(&s);
    const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x80 };
    const uint8_t cl[6] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66 };

    ph_context_t ctx = { .dwell_permil = 1000, .yield_permil = 1000 };
    ph_verdict_t v;

    /* Nothing seen yet: no claim either way. */
    ph_evaluate(&s, &ctx, &v);
    CHECK(!(v.notes & PH_NOTE_NO_PMKID), "silence alone concludes nothing");
    CHECK(v.m1_seen == 0, "and reports an empty sample");

    /* One message 1 without a PMKID is not yet a sample. */
    ph_observe(&s, ev_eapol(1, false, ap, cl), 1000);
    ph_evaluate(&s, &ctx, &v);
    CHECK(!(v.notes & PH_NOTE_NO_PMKID), "one is not enough to conclude");

    /* Enough of them, and the absence becomes the finding. */
    for (unsigned i = 1; i < PH_PMKID_SAMPLE + 1u; i++) {
        ph_observe(&s, ev_eapol(1, false, ap, cl), 1000 + i * 1000);
    }
    ph_evaluate(&s, &ctx, &v);
    CHECK(v.notes & PH_NOTE_NO_PMKID, "a sample with none in it is a finding");
    CHECK(v.m1_with_pmkid == 0, "and none of them carried one");
    CHECK(v.m1_seen >= PH_PMKID_SAMPLE, "over a sample worth quoting (%u)",
          (unsigned)v.m1_seen);

    /* But one real PMKID retracts the claim immediately. */
    ph_observe(&s, ev_eapol(1, true, ap, cl), 9000);
    ph_evaluate(&s, &ctx, &v);
    CHECK(!(v.notes & PH_NOTE_NO_PMKID),
          "a single PMKID withdraws \"none offered\"");
    CHECK(v.m1_with_pmkid == 1, "and is counted");
}

static void test_harvest_one_radio_many_networks(void)
{
    banner("harvest: one radio shopping is not a crowd of clients");

    /* THE CLIENTLESS COLLECTOR.
     *
     * hcxdumptool does not need to deauthenticate anybody: it associates with
     * an access point, asks for a PMKID, and moves on. `victims` only counts
     * pairs where a forced cycle happened, so that whole attack was invisible
     * to the breadth family - and touch_and_go counts PAIRS, which cannot
     * tell one radio that approached twenty networks from twenty phones that
     * each approached one.
     *
     * A client associates with the network it belongs to. It does not shop. */
    ph_state_t s;
    h_reset(&s);
    const uint8_t collector[6] = { 0xDE, 0xAD, 0xBE, 0xEF, 0x00, 0x01 };
    for (unsigned i = 0; i < 6u; i++) {
        const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, (uint8_t)i };
        ph_observe(&s, ev_assoc(ap, collector), 1000000ull + i * 100000ull);
    }
    ph_settle(&s, SWEEP_END);

    ph_context_t ctx = { .dwell_permil = 1000, .yield_permil = 1000 };
    ph_verdict_t v;
    ph_evaluate(&s, &ctx, &v);
    CHECK(v.widest_reach >= 6u, "one address reached six networks (%u)",
          (unsigned)v.widest_reach);
    CHECK(v.families & PH_FAM_TOUCH_GO, "and that is the collector's family");

    /* THE NEGATIVE. The same number of approaches, spread across a crowd of
     * ordinary phones, is a cafe - and must not score the same. */
    ph_state_t cafe;
    h_reset(&cafe);
    for (unsigned i = 0; i < 6u; i++) {
        const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, (uint8_t)i };
        const uint8_t phone[6] = { 0xAA, 0xBB, 0xCC, 0x00, 0x00, (uint8_t)i };
        ph_observe(&cafe, ev_assoc(ap, phone), 1000000ull + i * 100000ull);
    }
    ph_settle(&cafe, SWEEP_END);
    ph_verdict_t w;
    ph_evaluate(&cafe, &ctx, &w);
    CHECK(w.widest_reach <= 1u, "no phone reached more than one (%u)",
          (unsigned)w.widest_reach);
    CHECK(w.score < v.score, "and the crowd scores lower than the collector "
          "(%u vs %u)", w.score, v.score);
}

/* THE LENS SETTLES TWENTY TIMES A SECOND.
 *
 * ph_settle() took no clock, so it could not tell a message 1 that was two
 * milliseconds old from one that was ten seconds old - and it retired the
 * pending latch and billed the orphan in the same breath. harvest_tick() calls
 * it on every UI tick, so an ordinary roam had its solicitation retired before
 * the client's message 2 could arrive twenty milliseconds later. Nothing
 * decrements pmkid_orphan afterwards.
 *
 * A PMKID orphan is this lens' evidence that somebody solicited a key and
 * never completed the handshake - the signature of offline credential
 * collection. So the firmware accused ordinary clients on ordinary WPA2
 * networks of being harvested, with twenty opportunities a second to do it. */
static void test_harvest_a_tick_between_m1_and_m2_is_not_an_orphan(void)
{
    banner("harvest: settling between message 1 and 2 is not an orphan");

    ph_state_t s;
    ph_verdict_t v;
    const ph_context_t camped = ctx_of(1000, false);

    /* One phone roaming twice on a network with nobody attacking it. Each
     * roam is association, message 1 with a PMKID, a tick, then message 2 and
     * data - which is exactly how fast roaming works. */
    h_reset(&s);
    for (unsigned i = 0; i < 2u; i++) {
        const uint64_t base = 1000000ull + (uint64_t)i * 30000000ull;
        ph_observe(&s, ev_assoc(AP, STA), base);
        ph_observe(&s, ev_eapol(1, true, AP, STA), base + 100000ull);
        /* The UI tick lands here, 50 ms later, as it does twenty times a
         * second whether or not anything has happened. */
        ph_settle(&s, base + 150000ull);
        ph_observe(&s, ev_eapol(2, false, AP, STA), base + 200000ull);
        ph_observe(&s, ev_from_client(AP, STA), base + 400000ull);
        ph_settle(&s, base + 450000ull);
    }
    ph_evaluate(&s, &camped, &v);

    CHECK_EQ(v.pmkid_orphans, 0);
    CHECK((v.families & PH_FAM_PMKID) == 0,
          "an answered PMKID must not raise the family");
    CHECK(v.band < PH_BAND_SUSPECTED,
          "two ordinary roams are not a harvester (got %s, score %u)",
          ph_band_name(v.band), v.score);

    /* AND THE DETECTION STILL WORKS. The grace window must not become a way
     * to never be caught: a solicitation left outstanding past it is still
     * orphaned, which is the whole point of the measure. */
    h_reset(&s);
    for (unsigned i = 0; i < 2u; i++) {
        const uint8_t cl[6] = { 0x0d, 0x0e, 0x0a, 0x0d, 0x00, (uint8_t)i };
        const uint64_t base = 1000000ull + (uint64_t)i * 30000000ull;
        ph_observe(&s, ev_from_client(AP, cl), base);
        ph_observe(&s, ev_eapol(1, true, AP, cl), base + 100000ull);
        /* Ticks during the grace change nothing... */
        ph_settle(&s, base + 150000ull);
        ph_settle(&s, base + 900000ull);
        /* ...and once it has passed with no answer, it is an orphan. */
        ph_settle(&s, base + 100000ull + PH_PMKID_GRACE_US + 1000ull);
    }
    ph_evaluate(&s, &camped, &v);
    CHECK_EQ(v.pmkid_orphans, 2);
    CHECK(v.families & PH_FAM_PMKID, "an unanswered PMKID is still caught");

    /* A CLOCK THAT GOES BACKWARDS MUST NOT BILL EITHER. Three producers with
     * their own clocks reach this engine; now_us earlier than the stamp would
     * wrap the subtraction into an enormous age. */
    h_reset(&s);
    ph_observe(&s, ev_from_client(AP, STA), 5000000ull);
    ph_observe(&s, ev_eapol(1, true, AP, STA), 5100000ull);
    ph_settle(&s, 1000ull);
    ph_evaluate(&s, &camped, &v);
    CHECK_EQ(v.pmkid_orphans, 0);
}


/* ---- LISTENING ALL THE TIME ---------------------------------------------
 *
 * Everything above describes a receiver that heard it all. These are about
 * the one that does not: kept all day, overhearing under other lenses,
 * hopping. Each uses ph_reset() and states its own hearing. */

static const ph_pair_t *pair_of(const ph_state_t *s, const uint8_t *bssid,
                                const uint8_t *client)
{
    for (unsigned i = 0; i < s->n; i++) {
        if (s->pairs[i].in_use && memcmp(s->pairs[i].bssid, bssid, 6) == 0 &&
            memcmp(s->pairs[i].client, client, 6) == 0) {
            return &s->pairs[i];
        }
    }
    return NULL;
}

static ph_context_t ctx_at(uint64_t now_us)
{
    ph_context_t c = ctx_of(1000, false);
    c.now_us = now_us;
    return c;
}

/* A CAFE AT NINE IN THE MORNING. Six phones join the network over two
 * minutes while the receiver is on other channels, under a lens that takes
 * no data frames. Billed the way a single turn was billed, each of them
 * "joined and never used it", and two of those are SUSPECTED. */
static void test_harvest_a_silence_nobody_listened_to_is_not_evidence(void)
{
    banner("harvest: a silence nobody listened to is not evidence");
    static const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x90 };
    ph_state_t s;
    ph_verdict_t v;
    uint64_t t = 0;

    ph_reset(&s); /* told nothing about its hearing: it vouches for nothing */
    g_ev_channel = 6;
    for (unsigned i = 0; i < 6u; i++) {
        const uint8_t phone[6] = { 0xa0, 0xb0, 0xc0, 0x00, 0x00, (uint8_t)i };
        t = 1000000ull + (uint64_t)i * 20000000ull;
        ph_observe(&s, ev_assoc(ap, phone), t);
        ph_settle(&s, t + 3000000ull);
    }
    ph_context_t c = ctx_at(t + 3000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK_EQ(v.assoc_reqs, 6);
    CHECK(v.touch_and_go == 0, "none of them is \"never used it\" (%u)",
          (unsigned)v.touch_and_go);
    CHECK_EQ(v.approaches_unknown, 6);
    CHECK(!(v.families & PH_FAM_TOUCH_GO), "the family stays dark");
    CHECK(v.band < PH_BAND_SUSPECTED, "and nobody is accused (%s %u)",
          ph_band_name(v.band), v.score);
    CHECK(!(v.notes & PH_NOTE_LEAD) && !v.ask_turn,
          "one phone every twenty seconds is not worth the radio either");

    /* The control: the same six, heard by a receiver that stayed. This is
     * what the rule changes, and the only thing. */
    h_reset(&s);
    for (unsigned i = 0; i < 6u; i++) {
        const uint8_t phone[6] = { 0xa0, 0xb0, 0xc0, 0x00, 0x00, (uint8_t)i };
        t = 1000000ull + (uint64_t)i * 20000000ull;
        ph_observe(&s, ev_assoc(ap, phone), t);
        ph_settle(&s, t + 3000000ull);
    }
    ph_evaluate(&s, &c, &v);
    CHECK_EQ(v.touch_and_go, 6);
    CHECK(v.families & PH_FAM_TOUCH_GO, "listened to, the same six are the family");
    g_ev_channel = 0;
}

/* THE RECEIVER HOPS. It is on the channel when the client joins and gone a
 * third of a second later; when it comes back the client is quiet, which is
 * what an idle phone is. */
static void test_harvest_a_hop_interrupts_the_wait(void)
{
    banner("harvest: a hop during the wait leaves the outcome unknown");
    static const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x91 };
    static const uint8_t c0[6] = { 0xa1, 0, 0, 0, 0, 0x01 };
    static const uint8_t c1[6] = { 0xa1, 0, 0, 0, 0, 0x02 };
    static const uint8_t c2[6] = { 0xa1, 0, 0, 0, 0, 0x03 };
    static const uint8_t c3[6] = { 0xa1, 0, 0, 0, 0, 0x04 };
    ph_state_t s;
    ph_verdict_t v;
    ph_context_t c = ctx_of(1000, false);

    ph_reset(&s);
    g_ev_channel = 6;
    ph_hearing(&s, 6, 1000000ull);
    ph_observe(&s, ev_assoc(ap, c0), 1200000ull);
    ph_hearing(&s, 7, 1500000ull); /* gone */
    ph_settle(&s, 1600000ull);
    ph_hearing(&s, 6, 4000000ull); /* back, and it stays this time */
    ph_settle(&s, 10000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(v.touch_and_go == 0, "coming back to a quiet client proves nothing (%u)",
          (unsigned)v.touch_and_go);
    CHECK_EQ(v.approaches_unknown, 1);

    /* AWAY AND BACK BETWEEN TWO JUDGEMENTS. The engine is judged four times
     * a second and a hop lasts a fifth of one: it can be told "channel 6"
     * before and "channel 6" after with a whole lap in between. The arrival
     * time is what gives the gap away. */
    {
        static const uint8_t c4[6] = { 0xa1, 0, 0, 0, 0, 0x05 };
        ph_hearing(&s, 6, 11000000ull);
        ph_observe(&s, ev_assoc(ap, c4), 11200000ull);
        ph_hearing(&s, 6, 13800000ull); /* same channel, a later arrival */
        ph_settle(&s, 14000000ull);
        ph_evaluate(&s, &c, &v);
        CHECK(v.touch_and_go == 0, "the same channel after a lap away is a new visit (%u)",
              (unsigned)v.touch_and_go);
        CHECK_EQ(v.approaches_unknown, 2);
    }

    /* Standing still: on the channel from before the join until two seconds
     * after it. */
    ph_hearing(&s, 6, 20000000ull);
    ph_observe(&s, ev_assoc(ap, c1), 21000000ull);
    ph_hearing(&s, 6, 20000000ull);
    ph_settle(&s, 21500000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(v.touch_and_go == 0, "half a second in, it is still waiting (%u)",
          (unsigned)v.touch_and_go);
    ph_hearing(&s, 6, 20000000ull);
    ph_settle(&s, 21000000ull + PH_USE_LISTEN_US);
    ph_evaluate(&s, &c, &v);
    CHECK(v.touch_and_go == 1, "listened to for the whole wait, it counts (%u)",
          (unsigned)v.touch_and_go);

    /* Standing on channel 6 says nothing about a join on channel 11. */
    g_ev_channel = 11;
    ph_observe(&s, ev_assoc(ap, c2), 30000000ull);
    ph_hearing(&s, 6, 20000000ull);
    ph_settle(&s, 34000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(v.touch_and_go == 1, "another channel's silence was not heard (%u)",
          (unsigned)v.touch_and_go);

    /* And on the channel, but under a lens that takes no data frames, there
     * is no frame the client could have sent that would have been heard. */
    g_ev_channel = 6;
    ph_hearing(&s, PH_HEAR_NOTHING, 0);
    ph_observe(&s, ev_assoc(ap, c3), 40000000ull);
    ph_hearing(&s, PH_HEAR_NOTHING, 0);
    ph_settle(&s, 44000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(v.touch_and_go == 1, "no data frames, no \"never sent one\" (%u)",
          (unsigned)v.touch_and_go);
    CHECK_EQ(v.approaches_unknown, 4);
    g_ev_channel = 0;
}

/* The same rule for the message 2 that never came. */
static void test_harvest_an_unanswered_pmkid_needs_a_listener(void)
{
    banner("harvest: a message 2 sent to an empty room is not missing");
    static const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x92 };
    ph_state_t s;
    ph_verdict_t v;

    ph_reset(&s);
    g_ev_channel = 6;
    for (unsigned i = 0; i < 2u; i++) {
        const uint8_t cl[6] = { 0xa2, 0, 0, 0, 0, (uint8_t)i };
        const uint64_t base = 1000000ull + (uint64_t)i * 5000000ull;
        ph_hearing(&s, 6, base);
        ph_observe(&s, ev_from_client(ap, cl), base + 100000ull);
        ph_observe(&s, ev_eapol(1, true, ap, cl), base + 200000ull);
        ph_hearing(&s, 9, base + 400000ull); /* the hop */
        ph_settle(&s, base + 450000ull);
        ph_settle(&s, base + 4000000ull);
    }
    ph_context_t c = ctx_at(10000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(v.pmkid_orphans == 0, "nobody stayed for the answer (%u)",
          (unsigned)v.pmkid_orphans);
    CHECK(!(v.families & PH_FAM_PMKID), "so the family stays dark");
    /* ...but two of them are worth standing still for. */
    CHECK(v.notes & PH_NOTE_LEAD, "two unheard answers are a lead");
    CHECK(v.ask_turn && v.want_channel == 6, "and the radio is asked for, on ch%u",
          (unsigned)v.want_channel);
    CHECK(v.score < 45, "a lead scores nothing by itself (%u)", v.score);

    /* Camped, the next two are judged. */
    for (unsigned i = 0; i < 2u; i++) {
        const uint8_t cl[6] = { 0xa2, 0, 0, 0, 1, (uint8_t)i };
        const uint64_t base = 20000000ull + (uint64_t)i * 5000000ull;
        ph_hearing(&s, 6, 19000000ull);
        ph_observe(&s, ev_from_client(ap, cl), base + 100000ull);
        ph_observe(&s, ev_eapol(1, true, ap, cl), base + 200000ull);
        ph_hearing(&s, 6, 19000000ull);
        ph_settle(&s, base + 200000ull + PH_PMKID_GRACE_US);
    }
    c = ctx_at(28000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK_EQ(v.pmkid_orphans, 2);
    CHECK(v.families & PH_FAM_PMKID, "heard by a receiver that stayed, they count");
    g_ev_channel = 0;
}

/* NOTHING IS KEPT FOR EVER. A finding has to end when the attack does, and
 * two unrelated events an hour apart are not a pattern. */
static void test_harvest_nothing_is_kept_for_ever(void)
{
    banner("harvest: evidence is forgotten two minutes after it was last seen");
    ph_state_t s;
    ph_verdict_t v;
    ph_context_t c = ctx_of(1000, false);

    h_reset(&s);
    uint64_t t = 0;
    for (int i = 0; i < 5; i++) {
        t = 10000000ull * (uint64_t)(i + 1);
        ph_observe(&s, ev_deauth(STA, AP), t);
        ph_observe(&s, ev_eapol(1, false, AP, STA), t + 400000ull);
        ph_observe(&s, ev_eapol(2, false, AP, STA), t + 420000ull);
    }
    ph_settle(&s, t + 1000000ull);
    ph_evaluate(&s, &c, &v);
    /* One client: a finding, and not the top band. See
     * test_harvest_one_client_is_one_reason. */
    CHECK_EQ(v.band, PH_BAND_SUSPECTED);

    /* Still there a minute on - a finding must not blink out either. */
    ph_settle(&s, t + 60000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK_EQ(v.forced_cycles, 5);

    ph_settle(&s, t + PH_EVIDENCE_US + 2000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(v.forced_cycles == 0, "the cycles are forgotten (%u)", (unsigned)v.forced_cycles);
    CHECK(v.band < PH_BAND_SUSPECTED, "and the finding with them (%s %u)",
          ph_band_name(v.band), v.score);
    CHECK(v.handshakes == 0 && v.band == PH_BAND_QUIET,
          "the handshakes too: this is a quiet room again (%s, %u seen)",
          ph_band_name(v.band), (unsigned)v.handshakes);
    CHECK(s.n == 0, "and the conversation has left the table (%u rows)", s.n);

    /* THE VICTIM STAYS, THE EVIDENCE GOES. A client that is still on the
     * network keeps its row - it roams, it re-keys - and the cycles from
     * two minutes ago must not ride along with it for as long as it does. */
    h_reset(&s);
    for (int i = 0; i < 5; i++) {
        t = 10000000ull * (uint64_t)(i + 1);
        ph_observe(&s, ev_deauth(STA, AP), t);
        ph_observe(&s, ev_eapol(1, false, AP, STA), t + 400000ull);
    }
    ph_observe(&s, ev_eapol(1, false, AP, STA), t + 100000000ull); /* an ordinary re-key */
    ph_observe(&s, ev_eapol(2, false, AP, STA), t + 100020000ull);
    ph_settle(&s, t + 400000ull + PH_EVIDENCE_US + 1000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(s.n == 1, "the client is still on the table (%u rows)", s.n);
    CHECK(v.forced_cycles == 0, "without the cycles it was forced through (%u)",
          (unsigned)v.forced_cycles);
    CHECK(v.band < PH_BAND_SUSPECTED, "so the finding is over (%s)", ph_band_name(v.band));

    /* The same for answers that never came, and for joins nothing came of:
     * each is forgotten on its own clock, not when its row happens to go. */
    {
        static const uint8_t c1[6] = { 0xa5, 0, 0, 0, 0, 1 };
        static const uint8_t c2[6] = { 0xa5, 0, 0, 0, 0, 2 };
        static const uint8_t c3[6] = { 0xa5, 0, 0, 0, 0, 3 };
        h_reset(&s);
        ph_observe(&s, ev_from_client(AP, c1), 1000000ull);
        ph_observe(&s, ev_from_client(AP, c2), 1000000ull);
        ph_observe(&s, ev_eapol(1, true, AP, c1), 1100000ull);
        ph_observe(&s, ev_eapol(1, true, AP, c2), 1100000ull);
        ph_observe(&s, ev_assoc(AP, c3), 1100000ull);
        ph_settle(&s, 1100000ull + PH_PMKID_GRACE_US + PH_USE_LISTEN_US);
        ph_evaluate(&s, &c, &v);
        CHECK_EQ(v.pmkid_orphans, 2);
        CHECK_EQ(v.touch_and_go, 1);
        /* All three are still about a minute and a half later. */
        ph_observe(&s, ev_eapol(1, false, AP, c1), 100000000ull);
        ph_observe(&s, ev_eapol(2, false, AP, c1), 100020000ull);
        ph_observe(&s, ev_eapol(1, false, AP, c2), 100000000ull);
        ph_observe(&s, ev_eapol(2, false, AP, c2), 100020000ull);
        ph_observe(&s, ev_deauth(c3, AP), 100000000ull);
        ph_settle(&s, 1100000ull + PH_EVIDENCE_US + 1000000ull);
        ph_evaluate(&s, &c, &v);
        CHECK(pair_of(&s, AP, c1) && pair_of(&s, AP, c3), "the rows are still there");
        CHECK(v.pmkid_orphans == 0, "the unanswered requests are not (%u)",
              (unsigned)v.pmkid_orphans);
        CHECK(v.touch_and_go == 0, "nor is the join nothing came of (%u)",
              (unsigned)v.touch_and_go);
    }

    /* Two clients steered to another band, an hour apart: one cycle each,
     * and never "two forced cycles". */
    h_reset(&s);
    static const uint8_t other[6] = { 0x02, 0xCC, 0xDD, 0x00, 0x00, 0x77 };
    ph_observe(&s, ev_deauth(STA, AP), 10000000ull);
    ph_observe(&s, ev_eapol(1, false, AP, STA), 10400000ull);
    for (uint64_t now = 11000000ull; now < 3600000000ull; now += 30000000ull) {
        ph_settle(&s, now);
    }
    ph_observe(&s, ev_deauth(other, AP), 3600000000ull);
    ph_observe(&s, ev_eapol(1, false, AP, other), 3600400000ull);
    ph_settle(&s, 3601000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(v.forced_cycles == 1, "an hour apart is one, not two (%u)",
          (unsigned)v.forced_cycles);
    CHECK(!(v.families & PH_FAM_FORCED), "so no family");

    /* "This network hands out no PMKIDs" is about the message 1s heard
     * lately, not about a place the device left an hour ago. */
    h_reset(&s);
    for (unsigned i = 0; i < PH_PMKID_SAMPLE + 1u; i++) {
        ph_observe(&s, ev_eapol(1, false, AP, STA), 1000000ull + i * 1000000ull);
    }
    ph_settle(&s, 10000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(v.notes & PH_NOTE_NO_PMKID, "premise: the sample says none offered");
    ph_settle(&s, 10000000ull + PH_SAMPLE_US + 1000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(!(v.notes & PH_NOTE_NO_PMKID), "ten minutes on, it claims nothing");
}

/* A FULL TABLE USED TO BE THE END OF LISTENING. */
static void test_harvest_a_full_table_makes_room(void)
{
    banner("harvest: a full table gives up its quietest row, never its evidence");
    ph_state_t s;
    ph_verdict_t v;
    ph_context_t c = ctx_of(1000, false);
    h_reset(&s);

    /* A busy morning: twenty-four clients join, normally. */
    for (unsigned i = 0; i < PH_MAX_PAIRS; i++) {
        uint8_t sta[6] = { 0x02, 0x11, 0x22, 0x33, 0x00, (uint8_t)i };
        ph_observe(&s, ev_eapol(1, false, AP, sta), 1000000ull + 1000ull * i);
        ph_observe(&s, ev_eapol(2, false, AP, sta), 1020000ull + 1000ull * i);
    }
    CHECK_EQ(s.n, PH_MAX_PAIRS);

    /* Ten seconds later somebody starts forcing a client the table has
     * never seen. */
    for (int i = 0; i < 3; i++) {
        const uint64_t t = 12000000ull + 5000000ull * (uint64_t)i;
        ph_observe(&s, ev_deauth(STA, AP), t);
        ph_observe(&s, ev_eapol(1, false, AP, STA), t + 400000ull);
    }
    ph_evaluate(&s, &c, &v);
    CHECK(v.forced_cycles == 3, "the victim was let in (%u cycles)",
          (unsigned)v.forced_cycles);
    CHECK(!(v.notes & PH_NOTE_FULL), "and nothing was turned away");

    /* Then a crowd arrives all at once. The rows it can take are the quiet
     * old ones; the victim's is not one of them. */
    for (unsigned i = 0; i < 60u; i++) {
        uint8_t sta[6] = { 0x02, 0x44, 0x55, 0x66, 0x00, (uint8_t)i };
        ph_observe(&s, ev_eapol(1, false, AP, sta), 30000000ull + 1000ull * i);
    }
    ph_evaluate(&s, &c, &v);
    CHECK(v.forced_cycles == 3, "the evidence is still there (%u cycles)",
          (unsigned)v.forced_cycles);
    CHECK(memcmp(v.worst_client, STA, 6) == 0, "and still names the victim");
    CHECK(v.notes & PH_NOTE_FULL, "and a table with nothing left to give up says so");

    /* WHICH ROW GOES. The one unheard for longest: the client that spoke a
     * moment ago is the one most likely to be spoken about next. */
    h_reset(&s);
    uint8_t first[6] = { 0x02, 0x77, 0x88, 0x99, 0x00, 0 };
    uint8_t last[6] = { 0x02, 0x77, 0x88, 0x99, 0x00, (uint8_t)(PH_MAX_PAIRS - 1u) };
    for (unsigned i = 0; i < PH_MAX_PAIRS; i++) {
        uint8_t sta[6] = { 0x02, 0x77, 0x88, 0x99, 0x00, (uint8_t)i };
        ph_observe(&s, ev_eapol(1, false, AP, sta), 1000000ull * (i + 1u));
        ph_observe(&s, ev_eapol(2, false, AP, sta), 1000000ull * (i + 1u) + 20000ull);
    }
    ph_observe(&s, ev_eapol(1, false, AP, STA), 40000000ull);
    CHECK(pair_of(&s, AP, STA) != NULL, "the newcomer has a row");
    CHECK(pair_of(&s, AP, first) == NULL, "taken from the client unheard for longest");
    CHECK(pair_of(&s, AP, last) != NULL, "and not from the one heard most recently");
}

/* A JOIN THAT KEEPS FAILING IS NOT A CAPTURE. A plug with last year's
 * password: joins, is sent message 1 three times because its answers do not
 * verify, is disconnected by the access point, comes straight back. Replayed
 * against every release before this, that was HARVEST LIKELY 78 in 21 s. */
static uint64_t failing_attempt(ph_state_t *s, const uint8_t *ap, const uint8_t *cl,
                                uint64_t t, int m1s)
{
    ph_observe(s, ev_assoc(ap, cl), t);
    for (int r = 0; r < m1s; r++) {
        ph_observe(s, ev_eapol(1, false, ap, cl), t + 50000ull + (uint64_t)r * 1000000ull);
        ph_observe(s, ev_eapol(2, false, ap, cl), t + 70000ull + (uint64_t)r * 1000000ull);
    }
    ph_observe(s, ev_deauth(cl, ap), t + 3100000ull);
    return t + 3100000ull;
}

static void test_harvest_a_join_that_keeps_failing_is_not_a_capture(void)
{
    banner("harvest: a device with an old password, retrying for ever, is not a capture");
    static const uint8_t ap[6] = { 0xac, 0x22, 0x0b, 1, 2, 3 };
    static const uint8_t plug[6] = { 0x24, 0x6f, 0x28, 9, 9, 9 };
    ph_state_t s;
    ph_verdict_t v;
    ph_context_t c;

    static const uint64_t gaps[2] = { 300000ull, 2000000ull };
    for (unsigned g = 0; g < 2u; g++) {
        h_reset(&s);
        uint64_t t = 1000000ull;
        unsigned worst_band = 0, most_forced = 0;
        for (int k = 0; k < 30; k++) {
            t = failing_attempt(&s, ap, plug, t, 3) + gaps[g];
            ph_settle(&s, t);
            c = ctx_at(t);
            ph_evaluate(&s, &c, &v);
            worst_band = (unsigned)v.band > worst_band ? (unsigned)v.band : worst_band;
            most_forced = v.forced_cycles > most_forced ? v.forced_cycles : most_forced;
        }
        CHECK(worst_band < (unsigned)PH_BAND_SUSPECTED,
              "back in %u ms, thirty times: never a finding (%s)", (unsigned)(gaps[g] / 1000ull),
              ph_band_name((ph_band_t)worst_band));
        CHECK(most_forced == 0, "and no cycle was left standing (%u)", most_forced);
        CHECK_EQ(v.failing_joins, 1);
        CHECK(v.rejoins == 0 && !(v.notes & PH_NOTE_LEAD) && !v.ask_turn,
              "nor is it a lead, nor worth the radio");
        CHECK(strstr(v.headline, "failing to join") != NULL, "it is called what it is: \"%s\"",
              v.headline);
    }

    /* OVERHEARD FIRST, UNDERSTOOD LATER. A hopping receiver catches the
     * disconnect and one message 1 of each attempt and nothing else, so it
     * credits cycles - correctly, on what it heard - and asks for the
     * radio. Camped, it hears the access point repeat itself, and what was
     * credited is taken back. */
    ph_reset(&s);
    g_ev_channel = 6;
    uint64_t t = 1000000ull;
    for (int k = 0; k < 5; k++) {
        ph_observe(&s, ev_deauth(plug, ap), t);
        ph_observe(&s, ev_assoc(ap, plug), t + 300000ull);
        ph_observe(&s, ev_eapol(1, false, ap, plug), t + 400000ull);
        t += 3400000ull;
    }
    ph_settle(&s, t);
    c = ctx_at(t);
    ph_evaluate(&s, &c, &v);
    CHECK(v.forced_cycles == 5 && v.rejoins == 5 && v.ask_turn,
          "five overheard look like five cycles, and ask");
    ph_hearing(&s, 6, t);
    t = failing_attempt(&s, ap, plug, t + 100000ull, 3) + 300000ull;
    ph_settle(&s, t);
    c = ctx_of(1000, false);
    c.now_us = t;
    ph_evaluate(&s, &c, &v);
    CHECK(v.forced_cycles == 0 && v.rejoins == 0 && v.band < PH_BAND_SUSPECTED,
          "one attempt heard in full takes them back (%u, %u, %s)",
          (unsigned)v.forced_cycles, (unsigned)v.rejoins, ph_band_name(v.band));
    CHECK(!v.ask_turn, "and it stops asking");
    g_ev_channel = 0;

    /* WHAT MUST STILL COUNT. A victim knows the passphrase, so its handshake
     * goes through - with one message 1 lost and repeated, even so. */
    h_reset(&s);
    for (int k = 0; k < 9; k++) {
        const uint8_t cl[6] = { 0x3c, 0x71, 0xbf, 0, 0, (uint8_t)(k % 3) };
        const uint64_t b = 1000000ull + (uint64_t)k * 1200000ull;
        ph_observe(&s, ev_deauth(cl, ap), b);
        ph_observe(&s, ev_assoc(ap, cl), b + 300000ull);
        ph_observe(&s, ev_eapol(1, false, ap, cl), b + 360000ull);
        ph_observe(&s, ev_eapol(1, false, ap, cl), b + 460000ull); /* one repeat */
        ph_observe(&s, ev_eapol(2, false, ap, cl), b + 475000ull);
        ph_observe(&s, ev_eapol(3, false, ap, cl), b + 490000ull);
        ph_observe(&s, ev_eapol(4, false, ap, cl), b + 500000ull);
        t = b + 600000ull;
    }
    ph_settle(&s, t);
    c = ctx_at(t);
    ph_evaluate(&s, &c, &v);
    CHECK(v.forced_cycles == 9 && v.band == PH_BAND_HARVEST_LIKELY,
          "handshakes that complete, one repeat each: all nine count (%u, %s)",
          (unsigned)v.forced_cycles, ph_band_name(v.band));
    CHECK_EQ(v.failing_joins, 0);

    /* Three complete handshakes inside three seconds are three handshakes,
     * not one that failed three times: message 3 says each went through. */
    h_reset(&s);
    for (int k = 0; k < 4; k++) {
        const uint64_t b = 1000000ull + (uint64_t)k * 800000ull;
        ph_observe(&s, ev_eapol(1, false, ap, plug), b);
        ph_observe(&s, ev_eapol(2, false, ap, plug), b + 20000ull);
        ph_observe(&s, ev_eapol(3, false, ap, plug), b + 40000ull);
        ph_observe(&s, ev_eapol(4, false, ap, plug), b + 60000ull);
    }
    ph_settle(&s, 5000000ull);
    c = ctx_at(5000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(v.failing_joins == 0, "re-keying four times running is not failing");

    /* Three message 1s twenty seconds apart are three joins, not one that
     * failed three times - this receiver often hears only messages 1 and 2
     * of a handshake that went through perfectly well. The client is then
     * attacked, and that must count. */
    h_reset(&s);
    for (int k = 0; k < 3; k++) {
        ph_observe(&s, ev_eapol(1, false, ap, plug), 1000000ull + (uint64_t)k * 20000000ull);
        ph_observe(&s, ev_eapol(2, false, ap, plug), 1020000ull + (uint64_t)k * 20000000ull);
    }
    t = 45000000ull;
    for (int k = 0; k < 6; k++) {
        ph_observe(&s, ev_deauth(plug, ap), t);
        ph_observe(&s, ev_eapol(1, false, ap, plug), t + 400000ull);
        ph_observe(&s, ev_eapol(2, false, ap, plug), t + 420000ull);
        t += 4000000ull;
    }
    ph_settle(&s, t);
    c = ctx_at(t);
    ph_evaluate(&s, &c, &v);
    CHECK(v.failing_joins == 0 && v.forced_cycles == 6,
          "joins far apart are not the access point repeating itself (%u cycles)",
          (unsigned)v.forced_cycles);

    /* A flood that knocks the client off MID-handshake: message 1 keeps
     * coming, but every one has a disconnect before it. Those are attempts,
     * not the access point's retries, and they count. */
    h_reset(&s);
    for (int k = 0; k < 6; k++) {
        const uint64_t b = 1000000ull + (uint64_t)k * 900000ull;
        ph_observe(&s, ev_deauth(plug, ap), b);
        ph_observe(&s, ev_eapol(1, false, ap, plug), b + 300000ull);
        ph_observe(&s, ev_eapol(2, false, ap, plug), b + 320000ull);
        t = b + 400000ull;
    }
    ph_settle(&s, t);
    c = ctx_at(t);
    ph_evaluate(&s, &c, &v);
    CHECK(v.forced_cycles == 6 && v.failing_joins == 0,
          "six disconnects, six handshakes begun: six cycles (%u)", (unsigned)v.forced_cycles);
    /* The same six, knocked off by a disconnect aimed at everybody. */
    static const uint8_t all[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
    h_reset(&s);
    ph_observe(&s, ev_from_client(ap, plug), 500000ull);
    ph_observe(&s, ev_eapol(1, false, ap, plug), 600000ull);
    for (int k = 0; k < 6; k++) {
        const uint64_t b = 1000000ull + (uint64_t)k * 900000ull;
        ph_observe(&s, ev_deauth(all, ap), b);
        ph_observe(&s, ev_eapol(1, false, ap, plug), b + 300000ull);
        t = b + 400000ull;
    }
    ph_settle(&s, t);
    c = ctx_at(t);
    ph_evaluate(&s, &c, &v);
    CHECK(v.forced_cycles == 6 && v.failing_joins == 0, "broadcast: the same (%u)",
          (unsigned)v.forced_cycles);

    /* AND IT IS NOT A PARDON FOR EVER. The plug's password is fixed; a
     * minute later somebody starts on it in earnest. */
    h_reset(&s);
    t = failing_attempt(&s, ap, plug, 1000000ull, 3);
    t += PH_FORCE_BURST_US + 1000000ull;
    for (int k = 0; k < 6; k++) {
        ph_observe(&s, ev_deauth(plug, ap), t);
        ph_observe(&s, ev_eapol(1, false, ap, plug), t + 400000ull);
        ph_observe(&s, ev_eapol(2, false, ap, plug), t + 420000ull);
        ph_observe(&s, ev_eapol(3, false, ap, plug), t + 440000ull);
        t += 4000000ull;
    }
    ph_settle(&s, t);
    c = ctx_at(t);
    ph_evaluate(&s, &c, &v);
    CHECK(v.forced_cycles == 6 && v.band >= PH_BAND_SUSPECTED,
          "a minute after its last failure it is a victim like any other (%u, %s)",
          (unsigned)v.forced_cycles, ph_band_name(v.band));
    /* Inside that minute it was not. */
    h_reset(&s);
    t = failing_attempt(&s, ap, plug, 1000000ull, 3) + 5000000ull;
    for (int k = 0; k < 6; k++) {
        ph_observe(&s, ev_deauth(plug, ap), t);
        ph_observe(&s, ev_assoc(ap, plug), t + 300000ull);
        ph_observe(&s, ev_eapol(1, false, ap, plug), t + 400000ull);
        t += 4000000ull;
    }
    ph_settle(&s, t);
    c = ctx_at(t);
    ph_evaluate(&s, &c, &v);
    CHECK(v.forced_cycles == 0 && v.rejoins == 0, "inside it, nothing is credited (%u, %u)",
          (unsigned)v.forced_cycles, (unsigned)v.rejoins);
}

/* "HANDSHAKES SEEN" MEANS LATELY. One ordinary handshake a minute kept the
 * old counter alive for ever - each one renewed the lease on all of them -
 * and on the board the row had climbed to its cap within ten minutes of
 * a quiet room and stayed there. */
static void test_harvest_counts_are_of_lately(void)
{
    banner("harvest: a handshake a minute for an hour is not sixty handshakes");
    ph_state_t s;
    ph_verdict_t v;
    h_reset(&s);
    uint32_t most = 0, most_m1 = 0;
    uint64_t t = 1000000ull;
    for (int m = 0; m < 60; m++) {
        ph_observe(&s, ev_eapol(1, false, AP, STA), t);
        ph_observe(&s, ev_eapol(2, false, AP, STA), t + 20000ull);
        ph_observe(&s, ev_eapol(3, false, AP, STA), t + 40000ull);
        ph_settle(&s, t + 1000000ull);
        ph_context_t c = ctx_at(t + 1000000ull);
        ph_evaluate(&s, &c, &v);
        most = v.handshakes > most ? v.handshakes : most;
        most_m1 = v.m1_seen > most_m1 ? v.m1_seen : most_m1;
        t += 60000000ull;
    }
    /* Two periods are counted, this one and the one before: one period
     * alone would forget a handshake the moment the period turned. */
    CHECK(most >= 3u && most <= 4u, "three or four minutes' worth at most (%u)", (unsigned)most);
    CHECK(most_m1 >= 11u && most_m1 <= 20u, "and eleven to twenty in the PMKID sample (%u)",
          (unsigned)most_m1);
    CHECK(v.band == PH_BAND_HANDSHAKES && v.score < 32u, "an ordinary room (%s %u)",
          ph_band_name(v.band), v.score);
    /* A clock that goes backwards rolls nothing and loses nothing. */
    ph_observe(&s, ev_eapol(1, false, AP, STA), 5ull);
    ph_settle(&s, t);
    ph_context_t c = ctx_at(t);
    ph_evaluate(&s, &c, &v);
    CHECK(v.handshakes >= 1u && v.handshakes <= 5u, "a stray timestamp does no harm (%u)",
          (unsigned)v.handshakes);
}

/* WHAT IS OVERHEARD ASKS; IT DOES NOT ACCUSE. */
static void test_harvest_a_lead_asks_for_the_radio(void)
{
    banner("harvest: a lead asks for the radio, and asks less when it comes to nothing");
    static const uint8_t collector[6] = { 0xde, 0xad, 0xbe, 0xef, 0x00, 0x09 };
    ph_state_t s;
    ph_verdict_t v;
    ph_context_t c;

    ph_reset(&s);
    g_ev_channel = 6;
    /* One radio approaches two networks while the receiver is elsewhere. */
    for (unsigned i = 0; i < 2u; i++) {
        const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x51, (uint8_t)i };
        ph_observe(&s, ev_assoc(ap, collector), 1000000ull + i * 500000ull);
    }
    ph_settle(&s, 1600000ull);
    c = ctx_at(1600000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(v.notes & PH_NOTE_LEAD, "one radio, two networks, outcome unheard: a lead");
    CHECK(v.ask_turn && v.want_channel == 6, "it asks for channel %u",
          (unsigned)v.want_channel);
    CHECK(v.touch_and_go == 0 && v.score < 45, "and accuses nobody (%u)", v.score);

    /* Handed the radio. Until half a minute has passed it does not ask
     * again, whatever it overhears. */
    ph_turn_granted(&s, 2000000ull);
    c = ctx_at(3000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK((v.notes & PH_NOTE_LEAD) && !v.ask_turn, "just had a turn: it waits");

    /* The turn confirmed nothing. A new lead after the wait is asked about;
     * the wait after THAT is twice as long. */
    {
        const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x51, 0x02 };
        ph_observe(&s, ev_assoc(ap, collector), 33000000ull);
    }
    ph_settle(&s, 33100000ull);
    c = ctx_at(33100000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(v.ask_turn, "thirty seconds on, a new lead asks");
    ph_turn_granted(&s, 34000000ull);
    CHECK(s.ask_backoff_us == 2u * PH_ASK_MIN_US, "a turn for nothing doubles the wait");
    {
        const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x51, 0x03 };
        ph_observe(&s, ev_assoc(ap, collector), 70000000ull);
    }
    ph_settle(&s, 70100000ull);
    c = ctx_at(70100000ull);
    ph_evaluate(&s, &c, &v);
    CHECK((v.notes & PH_NOTE_LEAD) && !v.ask_turn, "inside the doubled wait: no");
    c = ctx_at(34000000ull + 2u * PH_ASK_MIN_US);
    ph_evaluate(&s, &c, &v);
    CHECK(v.ask_turn, "after it: yes");

    /* Standing on the channel it wanted, it has nothing to ask for. */
    ph_hearing(&s, 6, 95000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(!v.ask_turn, "already there");

    /* Camped, the collector comes again and this time it is judged. A turn
     * that confirmed something puts the wait back to the minimum. */
    ph_turn_granted(&s, 95000000ull);
    for (unsigned i = 0; i < 2u; i++) {
        const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x52, (uint8_t)i };
        ph_observe(&s, ev_assoc(ap, collector), 96000000ull + i * 200000ull);
    }
    ph_hearing(&s, 6, 95000000ull);
    ph_settle(&s, 96200000ull + PH_USE_LISTEN_US);
    c = ctx_at(96200000ull + PH_USE_LISTEN_US);
    ph_evaluate(&s, &c, &v);
    CHECK(v.touch_and_go == 2, "judged by a receiver that was there (%u)",
          (unsigned)v.touch_and_go);
    CHECK(v.families & PH_FAM_REACH, "with the reach that made it a lead");
    CHECK(v.band == PH_BAND_HARVEST_LIKELY, "two families: %s %u",
          ph_band_name(v.band), v.score);
    ph_turn_granted(&s, 200000000ull);
    CHECK(s.ask_backoff_us == PH_ASK_MIN_US, "a turn that paid resets the wait");

    /* Three phones joining one network inside half a minute, unheard: also
     * worth a look. Two are not. */
    ph_reset(&s);
    g_ev_channel = 11;
    static const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x53, 0x00 };
    for (unsigned i = 0; i < 2u; i++) {
        const uint8_t ph[6] = { 0xa3, 0, 0, 0, 0, (uint8_t)i };
        ph_observe(&s, ev_assoc(ap, ph), 1000000ull + i * 1000000ull);
    }
    ph_settle(&s, 2500000ull);
    c = ctx_at(2500000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(!(v.notes & PH_NOTE_LEAD), "two joins nobody listened to: nothing");
    {
        const uint8_t ph[6] = { 0xa3, 0, 0, 0, 0, 0x09 };
        ph_observe(&s, ev_assoc(ap, ph), 3000000ull);
    }
    ph_settle(&s, 3100000ull);
    c = ctx_at(3100000ull);
    ph_evaluate(&s, &c, &v);
    CHECK((v.notes & PH_NOTE_LEAD) && v.want_channel == 11, "three: a lead on ch%u",
          (unsigned)v.want_channel);
    /* ...and half a minute later it is old news. */
    ph_settle(&s, 3000000ull + PH_LEAD_US + 1000000ull);
    c = ctx_at(3000000ull + PH_LEAD_US + 1000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(!(v.notes & PH_NOTE_LEAD) && !v.ask_turn, "a lead goes stale");
    g_ev_channel = 0;
}

/* WHAT IS HEARD COUNTS WHEREVER IT IS HEARD. A disconnect and the handshake
 * after it need no silence to be judged - but overheard while hopping the
 * ceiling is low, so the finding asks to be confirmed. */
static void test_harvest_a_finding_overheard_asks_to_be_confirmed(void)
{
    banner("harvest: forced cycles overheard while hopping count, and ask for a camp");
    ph_state_t s;
    ph_verdict_t v;
    ph_reset(&s); /* hopping, under somebody else's plan */
    g_ev_channel = 6;
    uint64_t t = 0;

    /* One cycle is a router rebooting. It is not a finding, and what is not
     * a finding does not take the radio from the other watches. */
    {
        ph_observe(&s, ev_deauth(STA, AP), 1000000ull);
        ph_observe(&s, ev_eapol(1, false, AP, STA), 1400000ull);
        ph_settle(&s, 1500000ull);
        ph_context_t one = ctx_of(80, false);
        one.now_us = 1500000ull;
        ph_evaluate(&s, &one, &v);
        CHECK(v.forced_cycles == 1 && !v.ask_turn && !(v.notes & PH_NOTE_LEAD),
              "one cycle asks for nothing (score %u)", v.score);
        ph_reset(&s);
    }
    for (int i = 0; i < 5; i++) {
        t = 2000000ull * (uint64_t)(i + 1);
        ph_observe(&s, ev_deauth(STA, AP), t);
        ph_observe(&s, ev_eapol(1, false, AP, STA), t + 400000ull);
    }
    ph_settle(&s, t + 500000ull);
    ph_context_t c = ctx_of(80, false); /* a thirteenth of the air */
    c.now_us = t + 500000ull;
    ph_evaluate(&s, &c, &v);
    CHECK_EQ(v.forced_cycles, 5);
    CHECK(v.band == PH_BAND_SUSPECTED, "heard, so it counts - as far as hopping allows (%s %u/%u)",
          ph_band_name(v.band), v.score, v.ceiling);
    CHECK(v.ask_turn && v.want_channel == 6, "and it asks to camp on ch%u",
          (unsigned)v.want_channel);
    CHECK(v.evidence_channel == 6 && v.evidence_us == t + 400000ull,
          "naming where and when");

    /* A ring that is losing frames pulls the ceiling under the line. The
     * finding can no longer be shown as one - and it still asks, because
     * the turn it asks for is the only thing that would lift it. */
    {
        ph_context_t lossy = ctx_of(10, false); /* a sliver of the air, and */
        lossy.yield_permil = 300;               /* most of that dropped     */
        lossy.now_us = t + 500000ull;
        ph_evaluate(&s, &lossy, &v);
        CHECK(v.ceiling < 45u && v.band < PH_BAND_SUSPECTED,
              "frames being lost: held under the line (%u/%u)", v.score, v.ceiling);
        CHECK(v.ask_turn && v.want_channel == 6, "and asking all the same");
    }

    /* Camped there, with the same frames, it is the alarm - and it has
     * stopped asking. */
    ph_hearing(&s, 6, t + 600000ull);
    c = ctx_of(1000, false);
    c.now_us = t + 1000000ull;
    ph_evaluate(&s, &c, &v);
    /* All of it, now: 62, which is as far as one client's cycles go (see
     * test_harvest_one_client_is_one_reason), and no ceiling under that. */
    CHECK(v.band == PH_BAND_SUSPECTED && v.score == 62u && v.ceiling > 62u,
          "camped, the hopping ceiling is off it: %s %u/%u", ph_band_name(v.band), v.score,
          v.ceiling);
    CHECK(!v.ask_turn, "already standing there");

    /* Away again, and the attack over: ten seconds after the last cycle the
     * finding is still shown and no longer worth the radio. */
    ph_hearing(&s, PH_HEAR_NOTHING, 0);
    c.now_us = t + 400000ull + PH_LIVE_US + 1000000ull;
    ph_evaluate(&s, &c, &v);
    CHECK(v.score >= 45 && !v.ask_turn, "over: shown, not asked about (%u)", v.score);
    g_ev_channel = 0;
}

/* Knocked off and straight back in, with no handshake heard: what a forced
 * capture looks like to a receiver that is being given no data frames. */
static void test_harvest_a_rejoin_without_its_handshake_is_a_lead(void)
{
    banner("harvest: a disconnect and a rejoin, handshake unheard, is a lead not a cycle");
    static const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x54, 0x00 };
    ph_state_t s;
    ph_verdict_t v;
    ph_reset(&s);
    g_ev_channel = 1;
    for (unsigned i = 0; i < 2u; i++) {
        const uint8_t cl[6] = { 0xa4, 0, 0, 0, 0, (uint8_t)i };
        const uint64_t t = 1000000ull + (uint64_t)i * 4000000ull;
        ph_observe(&s, ev_deauth(cl, ap), t);
        ph_observe(&s, ev_assoc(ap, cl), t + 800000ull);
    }
    ph_settle(&s, 6000000ull);
    ph_context_t c = ctx_at(6000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK_EQ(v.rejoins, 2);
    CHECK(v.forced_cycles == 0 && v.score < 45, "no handshake was heard: no cycle (%u)",
          v.score);
    CHECK((v.notes & PH_NOTE_LEAD) && v.ask_turn && v.want_channel == 1,
          "but it is worth standing on ch%u", (unsigned)v.want_channel);

    /* With the handshake heard it is a forced cycle, counted as one - and
     * there is nothing left to go and find out. */
    ph_reset(&s);
    for (unsigned i = 0; i < 2u; i++) {
        const uint8_t cl[6] = { 0xa4, 0, 0, 0, 2, (uint8_t)i };
        const uint64_t t = 1000000ull + (uint64_t)i * 4000000ull;
        ph_observe(&s, ev_deauth(cl, ap), t);
        ph_observe(&s, ev_assoc(ap, cl), t + 800000ull);
        ph_observe(&s, ev_eapol(1, false, ap, cl), t + 900000ull);
        ph_observe(&s, ev_eapol(2, false, ap, cl), t + 920000ull);
    }
    ph_settle(&s, 6000000ull);
    c = ctx_at(6000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK_EQ(v.forced_cycles, 2);
    CHECK(!(v.notes & PH_NOTE_LEAD), "heard in full: a cycle, not a lead");

    /* A rejoin long after the disconnect is a phone coming home. */
    ph_reset(&s);
    for (unsigned i = 0; i < 2u; i++) {
        const uint8_t cl[6] = { 0xa4, 0, 0, 0, 1, (uint8_t)i };
        const uint64_t t = 1000000ull + (uint64_t)i * 8000000ull;
        ph_observe(&s, ev_deauth(cl, ap), t);
        ph_observe(&s, ev_assoc(ap, cl), t + PH_FORCE_WINDOW_US + 500000ull);
    }
    ph_settle(&s, 14000000ull);
    c = ctx_at(14000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(v.rejoins == 0 && !(v.notes & PH_NOTE_LEAD), "not tight: not a rejoin (%u)",
          (unsigned)v.rejoins);
    g_ev_channel = 0;
}

/* One radio that approached three networks and used ONE of them has used
 * one. The first row with its address used to take the credit, whichever
 * network the frame was for. */
static void test_harvest_using_one_network_is_not_using_three(void)
{
    banner("harvest: a data frame is credited to the network it was sent to");
    static const uint8_t roamer[6] = { 0xa5, 0, 0, 0, 0, 0x01 };
    static const uint8_t n0[6] = { 0x10, 0x20, 0x30, 0x40, 0x55, 0x00 };
    static const uint8_t n1[6] = { 0x10, 0x20, 0x30, 0x40, 0x55, 0x01 };
    static const uint8_t n2[6] = { 0x10, 0x20, 0x30, 0x40, 0x55, 0x02 };
    ph_state_t s;
    ph_verdict_t v;
    ph_context_t c = ctx_of(1000, false);
    h_reset(&s);
    ph_observe(&s, ev_assoc(n0, roamer), 1000000ull);
    ph_observe(&s, ev_assoc(n1, roamer), 1100000ull);
    ph_observe(&s, ev_assoc(n2, roamer), 1200000ull);
    ph_observe(&s, ev_from_client(n1, roamer), 1500000ull);
    ph_settle(&s, 1200000ull + PH_USE_LISTEN_US);
    ph_evaluate(&s, &c, &v);
    const ph_pair_t *p0 = pair_of(&s, n0, roamer);
    const ph_pair_t *p1 = pair_of(&s, n1, roamer);
    const ph_pair_t *p2 = pair_of(&s, n2, roamer);
    CHECK(p0 && p1 && p2, "all three conversations are kept");
    if (p0 && p1 && p2) {
        CHECK(p1->approach == PH_APPROACH_USED, "the one it used is used");
        CHECK(p0->approach == PH_APPROACH_UNUSED && p2->approach == PH_APPROACH_UNUSED,
              "the other two are not (%u, %u)", (unsigned)p0->approach,
              (unsigned)p2->approach);
    }
    CHECK_EQ(v.touch_and_go, 2);

    /* And "never used it" is withdrawn by the first frame that shows it did,
     * however late. */
    ph_observe(&s, ev_from_client(n0, roamer), 9000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(v.touch_and_go == 1, "a late frame still counts (%u)", (unsigned)v.touch_and_go);
}

/* ==== THREE FRAMES ERASED A CAPTURE, reproduced 2026-12-22 ===============
 *
 * The rule that keeps a plug with an old password from reading as a
 * harvest: three message 1s in a row to one client is an access point
 * whose handshake is not completing, and what was credited to that client
 * is taken back. But message 1 carries no proof of who sent it. Anybody
 * can send three, three seconds apart, in the name of the access point -
 * and the radio resending one frame it got no acknowledgement for sends
 * three by itself. Either way nine captures heard in full became none,
 * and for the next minute nothing done to that client counted. */
static const pharos_ev_dot11_t *ev_protected_from_client(const uint8_t *bssid,
                                                         const uint8_t *client)
{
    pharos_ev_dot11_t *f = ev_slot();
    f->type = PHAROS_FT_DATA;
    f->flags |= PHAROS_DOT11_F_PROTECTED;
    memcpy(f->a1, bssid, 6);
    memcpy(f->a2, client, 6);
    memcpy(f->a3, bssid, 6);
    return f;
}

/* Knocked off, back, and the handshake heard as far as `upto` (2 or 4). */
static void capture(ph_state_t *s, const uint8_t *ap, const uint8_t *cl, uint64_t b,
                    int upto)
{
    ph_observe(s, ev_deauth(cl, ap), b);
    ph_observe(s, ev_assoc(ap, cl), b + 300000ull);
    ph_observe(s, ev_eapol(1, false, ap, cl), b + 360000ull);
    ph_observe(s, ev_eapol(2, false, ap, cl), b + 375000ull);
    if (upto >= 4) {
        ph_observe(s, ev_eapol(3, false, ap, cl), b + 390000ull);
        ph_observe(s, ev_eapol(4, false, ap, cl), b + 400000ull);
    }
}

static void test_harvest_three_message_1s_do_not_erase_a_capture(void)
{
    banner("harvest: a capture that went through is not taken back by three message 1s");
    static const uint8_t ap[6] = { 0xac, 0x22, 0x0b, 1, 2, 3 };
    ph_state_t s;
    ph_verdict_t v, before;
    ph_context_t c;

    /* proof: 0 = messages 3 and 4 heard; 1 = only 1 and 2, and then the
     * client using the network, which only a client with the key can do. */
    for (int proof = 0; proof < 2; proof++) {
        h_reset(&s);
        uint64_t t = 0;
        for (int k = 0; k < 9; k++) {
            const uint8_t cl[6] = { 0x3c, 0x71, 0xbf, 0, 0, (uint8_t)(k % 3) };
            const uint64_t b = 1000000ull + (uint64_t)k * 1200000ull;
            capture(&s, ap, cl, b, proof == 0 ? 4 : 2);
            if (proof == 1) {
                ph_observe(&s, ev_protected_from_client(ap, cl), b + 500000ull);
            }
            t = b + 600000ull;
        }
        ph_settle(&s, t);
        c = ctx_at(t);
        ph_evaluate(&s, &c, &before);
        CHECK(before.forced_cycles == 9 && before.band == PH_BAND_HARVEST_LIKELY,
              "nine captures of three clients: %u, %s", (unsigned)before.forced_cycles,
              ph_band_name(before.band));

        /* Three message 1s to each client, a second apart, nothing else. */
        for (int k = 0; k < 3; k++) {
            const uint8_t cl[6] = { 0x3c, 0x71, 0xbf, 0, 0, (uint8_t)k };
            for (int r = 0; r < 3; r++) {
                ph_observe(&s, ev_eapol(1, false, ap, cl), t + (uint64_t)r * 1000000ull);
            }
        }
        t += 3000000ull;
        ph_settle(&s, t);
        c = ctx_at(t);
        ph_evaluate(&s, &c, &v);
        CHECK(v.forced_cycles == 9,
              "%s: nine frames later, %u of the nine captures are left",
              proof ? "used the network" : "messages 3 and 4 heard",
              (unsigned)v.forced_cycles);
        CHECK(v.band == PH_BAND_HARVEST_LIKELY && v.score >= before.score,
              "and %u became %u (%s)", (unsigned)before.score, (unsigned)v.score,
              ph_band_name(v.band));

        /* NOR IS THE NEXT ONE FREE. The client goes on using the network,
         * which is a key that fits, and is knocked off again. */
        {
            const uint8_t cl[6] = { 0x3c, 0x71, 0xbf, 0, 0, 0 };
            ph_observe(&s, ev_protected_from_client(ap, cl), t + 100000ull);
            capture(&s, ap, cl, t + 1000000ull, 4);
            t += 2000000ull;
            ph_settle(&s, t);
            c = ctx_at(t);
            ph_evaluate(&s, &c, &v);
            CHECK(v.forced_cycles == 10, "the capture after the three frames counts (%u)",
                  (unsigned)v.forced_cycles);
            const ph_pair_t *q = pair_of(&s, ap, cl);
            CHECK(q && q->failing_us == 0, "and that client is not held to be failing");
            /* The other two have not been heard since: they stay marked,
             * with their captures standing, until they are. */
            CHECK_EQ(v.failing_joins, 2);
        }
    }

    /* ONE FRAME SENT THREE TIMES IS ONE MESSAGE. The radio resends what was
     * not acknowledged, marked as a resend, within milliseconds - and next
     * to somebody flooding disconnects, acknowledgements are what is lost. */
    h_reset(&s);
    {
        uint64_t t = 0;
        for (int k = 0; k < 9; k++) {
            const uint8_t cl[6] = { 0x3c, 0x71, 0xbf, 0, 0, (uint8_t)(k % 3) };
            const uint64_t b = 1000000ull + (uint64_t)k * 1200000ull;
            ph_observe(&s, ev_deauth(cl, ap), b);
            ph_observe(&s, ev_assoc(ap, cl), b + 300000ull);
            ph_observe(&s, ev_eapol(1, false, ap, cl), b + 360000ull);
            for (int r = 1; r <= 2; r++) {
                pharos_ev_dot11_t *f = (pharos_ev_dot11_t *)ev_eapol(1, false, ap, cl);
                f->flags |= PHAROS_DOT11_F_RETRY;
                ph_observe(&s, f, b + 360000ull + (uint64_t)r * 3000ull);
            }
            ph_observe(&s, ev_eapol(2, false, ap, cl), b + 375000ull);
            t = b + 600000ull;
        }
        ph_settle(&s, t);
        c = ctx_at(t);
        ph_evaluate(&s, &c, &v);
        CHECK(v.forced_cycles == 9 && v.failing_joins == 0,
              "message 1 resent twice by the radio, nine times: %u cycles, %u failing joins",
              (unsigned)v.forced_cycles, (unsigned)v.failing_joins);
    }

    /* PROOF IS OF THE CYCLES IT WAS SEEN WITH, AND GOES WHEN THEY DO. A
     * client captured twice this morning has its password changed under it
     * and spends the afternoon failing to join. What vouched for the
     * morning does not vouch for that: ninety seconds on (a new burst) or
     * three minutes on (the morning aged out), it is a failing join. */
    {
        static const uint8_t cl[6] = { 0x3c, 0x71, 0xbf, 0, 0, 7 };
        static const uint64_t later[2] = { 90000000ull, 180000000ull };
        for (unsigned g = 0; g < 2u; g++) {
            h_reset(&s);
            capture(&s, ap, cl, 1000000ull, 4);
            capture(&s, ap, cl, 3000000ull, 4);
            uint64_t t = 4000000ull + later[g];
            /* Heard from in between, so the conversation itself is not
             * forgotten - only what was counted in it ages. */
            for (uint64_t u = 4000000ull + 40000000ull; u < t; u += 40000000ull) {
                ph_observe(&s, ev_from_client(ap, cl), u);
                ph_settle(&s, u);
            }
            ph_settle(&s, t);
            for (int k = 0; k < 2; k++) {     /* overheard: two more cycles */
                ph_observe(&s, ev_deauth(cl, ap), t);
                ph_observe(&s, ev_assoc(ap, cl), t + 300000ull);
                ph_observe(&s, ev_eapol(1, false, ap, cl), t + 400000ull);
                t += 3400000ull;
            }
            t = failing_attempt(&s, ap, cl, t + 100000ull, 3) + 300000ull;
            ph_settle(&s, t);
            c = ctx_at(t);
            ph_evaluate(&s, &c, &v);
            CHECK(v.forced_cycles == 0 && v.failing_joins == 1,
                  "%u s after two real captures, a failing join left %u cycles standing",
                  (unsigned)(later[g] / 1000000ull), (unsigned)v.forced_cycles);
        }
    }

    /* THE TWIN is test_harvest_a_join_that_keeps_failing_is_not_a_capture:
     * the plug with the old password never completes and never uses the
     * network, and everything credited to it is still taken back. And one
     * more of it here: the plug chatters while it fails - frames that need
     * no key - and that is not a key that fits. */
    h_reset(&s);
    {
        static const uint8_t plug[6] = { 0x24, 0x6f, 0x28, 9, 9, 9 };
        uint64_t t = 1000000ull;
        unsigned worst = 0;
        for (int k = 0; k < 20; k++) {
            ph_observe(&s, ev_from_client(ap, plug), t + 10000ull);
            t = failing_attempt(&s, ap, plug, t, 3) + 300000ull;
            ph_observe(&s, ev_from_client(ap, plug), t - 100000ull);
            ph_settle(&s, t);
            c = ctx_at(t);
            ph_evaluate(&s, &c, &v);
            worst = (unsigned)v.band > worst ? (unsigned)v.band : worst;
        }
        CHECK(worst < (unsigned)PH_BAND_SUSPECTED && v.forced_cycles == 0,
              "a failing plug that chatters without a key: %s, %u cycles",
              ph_band_name((ph_band_t)worst), (unsigned)v.forced_cycles);
    }
}

/* ==== A JUNK ELEMENT BOUGHT THE DISCOUNT, reproduced 2026-12-22 ==========
 *
 * A network that protects its management frames is one where a forged
 * disconnect does not work, so forced evidence on it is discounted hard.
 * How the engine learned that a network does: any disconnect carrying an
 * element numbered 76 of a plausible length. It cannot check what is in
 * the element - that takes the network's key - so sixteen bytes of anything
 * on the attacker's own forged disconnects marked the victim's network as
 * protected, and the attack on it was marked down by a third and kept
 * under the alarm. The frames doing the damage vouched for themselves. */
static const pharos_ev_dot11_t *ev_beacon(const uint8_t *bssid, uint8_t rsn_flags)
{
    static const uint8_t all[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
    pharos_ev_dot11_t *f = ev_slot();
    f->type = PHAROS_FT_MGMT;
    f->subtype = PHAROS_ST_BEACON;
    memcpy(f->a1, all, 6);
    memcpy(f->a2, bssid, 6);
    memcpy(f->a3, bssid, 6);
    f->rsn_flags = rsn_flags;
    return f;
}

/* Five clients knocked off by name and back, each handshake begun. `how`:
 * 0 plain, 1 an element 76 on each disconnect addressed to the client,
 * 2 an element 76 on a disconnect addressed to everybody. `rsn` is what
 * the network's own beacons say about itself; 0xFF for no beacon heard. */
static void junk_run(ph_state_t *s, int how, unsigned rsn, ph_verdict_t *v)
{
    static const uint8_t ap[6] = { 0xac, 0x22, 0x0b, 7, 7, 7 };
    static const uint8_t all[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
    h_reset(s);
    uint64_t t = 0;
    for (int i = 0; i < 5; i++) {
        const uint8_t cl[6] = { 0x3c, 0x71, 0xbf, 1, 1, (uint8_t)i };
        t = 10000000ull * (uint64_t)(i + 1);
        if (rsn != 0xFFu) {
            ph_observe(s, ev_beacon(ap, (uint8_t)rsn), t - 100000ull);
        }
        ph_observe(s, how == 1 ? ev_deauth_mfp(cl, ap)
                      : how == 2 ? ev_deauth_mfp(all, ap) : ev_deauth(cl, ap), t);
        if (how == 2) {
            ph_observe(s, ev_deauth(cl, ap), t + 1000ull); /* and by name */
        }
        ph_observe(s, ev_assoc(ap, cl), t + 300000ull);
        ph_observe(s, ev_eapol(1, false, ap, cl), t + 400000ull);
        ph_observe(s, ev_eapol(2, false, ap, cl), t + 420000ull);
    }
    t += 1000000ull;
    ph_settle(s, t);
    ph_context_t c = ctx_at(t);
    ph_evaluate(s, &c, v);
}

static void test_harvest_a_junk_element_is_not_protection(void)
{
    banner("harvest: an element 76 on a forged disconnect does not make a network protected");
    ph_state_t s;
    ph_verdict_t plain, v;
    const uint8_t psk = PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK;
    const uint8_t cap = psk | PHAROS_RSN_F_MFP_CAPABLE;
    const uint8_t req = cap | PHAROS_RSN_F_MFP_REQUIRED;

    junk_run(&s, 0, psk, &plain);
    CHECK(plain.band >= PH_BAND_SUSPECTED && !(plain.notes & PH_NOTE_MFP),
          "premise: five clients knocked off by name is %s", ph_band_name(plain.band));

    /* The network says it does not protect management frames. */
    junk_run(&s, 1, psk, &v);
    CHECK(v.score == plain.score && !(v.notes & PH_NOTE_MFP),
          "an element 76 on each forged disconnect: %u became %u (%s)",
          (unsigned)plain.score, (unsigned)v.score, ph_band_name(v.band));
    junk_run(&s, 2, psk, &v);
    CHECK(v.score >= plain.score && !(v.notes & PH_NOTE_MFP),
          "an element 76 on a disconnect to everybody: %u became %u (%s)",
          (unsigned)plain.score, (unsigned)v.score, ph_band_name(v.band));
    /* Nothing has been heard from the network about itself at all. */
    junk_run(&s, 1, 0xFFu, &v);
    CHECK(v.score == plain.score && !(v.notes & PH_NOTE_MFP),
          "no beacon heard, element 76 on each disconnect: %u became %u",
          (unsigned)plain.score, (unsigned)v.score);
    junk_run(&s, 2, 0xFFu, &v);
    CHECK(v.score >= plain.score && !(v.notes & PH_NOTE_MFP),
          "no beacon heard, element 76 on a disconnect to everybody: %u became %u",
          (unsigned)plain.score, (unsigned)v.score);
    /* The network can protect them, and the element is on a disconnect
     * addressed to ONE client - where the standard never puts it. */
    junk_run(&s, 1, cap, &v);
    CHECK(v.score == plain.score && !(v.notes & PH_NOTE_MFP),
          "an element 76 where it never belongs: %u became %u",
          (unsigned)plain.score, (unsigned)v.score);
    /* Beacons that disagree about the same network: somebody is lying, and
     * it is not taken on trust which. */
    {
        static const uint8_t ap[6] = { 0xac, 0x22, 0x0b, 7, 7, 7 };
        junk_run(&s, 0, psk, &v);
        ph_state_t s2;
        h_reset(&s2);
        ph_verdict_t w;
        for (int i = 0; i < 5; i++) {
            const uint8_t cl[6] = { 0x3c, 0x71, 0xbf, 1, 1, (uint8_t)i };
            const uint64_t t = 10000000ull * (uint64_t)(i + 1);
            ph_observe(&s2, ev_beacon(ap, psk), t - 200000ull);
            ph_observe(&s2, ev_beacon(ap, req), t - 100000ull);
            ph_observe(&s2, ev_deauth(cl, ap), t);
            ph_observe(&s2, ev_assoc(ap, cl), t + 300000ull);
            ph_observe(&s2, ev_eapol(1, false, ap, cl), t + 400000ull);
            ph_observe(&s2, ev_eapol(2, false, ap, cl), t + 420000ull);
        }
        ph_settle(&s2, 51000000ull);
        ph_context_t c = ctx_at(51000000ull);
        ph_evaluate(&s2, &c, &w);
        CHECK(w.score == v.score && !(w.notes & PH_NOTE_MFP),
              "beacons that disagree about protection: %u became %u",
              (unsigned)v.score, (unsigned)w.score);
    }

    /* WHAT A NETWORK SAID IS NOT FORGOTTEN BECAUSE A CROWD SPOKE AFTER IT.
     * The memory of it is a small table. Three hundred made-up networks'
     * beacons after each real one turned it over, and then: (a) forged
     * beacons in the victim's name claiming protection were the only word
     * left about it, and bought the discount; (b) a network that really
     * requires protection lost the discount it is owed. */
    for (int dir = 0; dir < 2; dir++) {
        static const uint8_t ap[6] = { 0xac, 0x22, 0x0b, 7, 7, 7 };
        ph_state_t s2;
        ph_verdict_t w;
        h_reset(&s2);
        for (int i = 0; i < 5; i++) {
            const uint8_t cl[6] = { 0x3c, 0x71, 0xbf, 1, 1, (uint8_t)i };
            const uint64_t t = 10000000ull * (uint64_t)(i + 1);
            if (dir == 0) {
                ph_observe(&s2, ev_beacon(ap, psk), t - 400000ull);  /* the real one   */
            } else {
                ph_observe(&s2, ev_beacon(ap, req), t - 400000ull);  /* really requires */
            }
            for (unsigned k = 0; k < 300u; k++) {                   /* the crowd      */
                const uint8_t fake[6] = { 0x02, 0x99, (uint8_t)i, (uint8_t)(k >> 8),
                                          (uint8_t)k, 0x01 };
                ph_observe(&s2, ev_beacon(fake, dir == 0 ? psk : req),
                           t - 390000ull + (uint64_t)k * 1000ull);
            }
            if (dir == 0) {
                ph_observe(&s2, ev_beacon(ap, req), t - 50000ull);   /* the forged one */
            }
            ph_observe(&s2, ev_deauth(cl, ap), t);
            ph_observe(&s2, ev_assoc(ap, cl), t + 300000ull);
            ph_observe(&s2, ev_eapol(1, false, ap, cl), t + 400000ull);
            ph_observe(&s2, ev_eapol(2, false, ap, cl), t + 420000ull);
        }
        ph_settle(&s2, 51000000ull);
        ph_context_t c = ctx_at(51000000ull);
        ph_evaluate(&s2, &c, &w);
        if (dir == 0) {
            CHECK(w.score == plain.score && !(w.notes & PH_NOTE_MFP),
                  "forged beacons behind a crowd of 300 networks: %u became %u",
                  (unsigned)plain.score, (unsigned)w.score);
        } else {
            CHECK(w.score < plain.score && (w.notes & PH_NOTE_MFP),
                  "a network that requires protection, behind a crowd of 300: %u, not "
                  "less than %u", (unsigned)w.score, (unsigned)plain.score);
        }
    }

    /* A TABLE FULL OF NETWORKS THAT ARE ALL IN PLAY. Eight protected
     * networks, a client talking on each. A crowd takes no place from any
     * of them (eight networks: the first, the oldest, is still discounted);
     * a ninth with a client of its own does take one (it is discounted
     * too). */
    for (unsigned which = 0; which <= 8u; which += 8u) {
        ph_state_t s2;
        ph_verdict_t w;
        h_reset(&s2);
        uint64_t t = 1000000ull;
        for (unsigned a = 0; a < 9u; a++) {
            const uint8_t net[6] = { 0xac, 0x22, 0x0b, 9, 9, (uint8_t)a };
            const uint8_t cl[6] = { 0x3c, 0x71, 0xbf, 9, (uint8_t)a, 0 };
            if (a == 8u) {
                for (unsigned k = 0; k < 300u; k++) {
                    const uint8_t fake[6] = { 0x02, 0x98, 0, (uint8_t)(k >> 8), (uint8_t)k, 1 };
                    ph_observe(&s2, ev_beacon(fake, req), t + (uint64_t)k * 100ull);
                }
                t += 100000ull;
                if (which == 0u) {
                    break; /* eight networks and the crowd; no ninth */
                }
            }
            ph_observe(&s2, ev_assoc(net, cl), t);
            ph_observe(&s2, ev_protected_from_client(net, cl), t + 10000ull);
            ph_observe(&s2, ev_beacon(net, req), t + 20000ull);
            t += 100000ull;
        }
        const uint8_t net[6] = { 0xac, 0x22, 0x0b, 9, 9, (uint8_t)which };
        for (int i = 0; i < 5; i++) {
            const uint8_t cl[6] = { 0x3c, 0x71, 0xbf, 9, (uint8_t)which, (uint8_t)(i + 1) };
            ph_observe(&s2, ev_deauth(cl, net), t);
            ph_observe(&s2, ev_assoc(net, cl), t + 300000ull);
            ph_observe(&s2, ev_eapol(1, false, net, cl), t + 400000ull);
            ph_observe(&s2, ev_eapol(2, false, net, cl), t + 420000ull);
            t += 3000000ull;
        }
        ph_settle(&s2, t);
        ph_context_t c = ctx_at(t);
        ph_evaluate(&s2, &c, &w);
        CHECK(w.notes & PH_NOTE_MFP,
              "%s protected networks in play and a crowd: number %u is still known "
              "to be protected (%u)", which ? "nine" : "eight", which + 1u, (unsigned)w.score);
    }

    /* THE TWINS: where the network itself says so, the discount stands. A
     * network that can protect them, and a disconnect to everybody that
     * carries the element... */
    junk_run(&s, 2, cap, &v);
    CHECK(v.score < plain.score && (v.notes & PH_NOTE_MFP),
          "a protecting network's own disconnect to everybody: %u, not less than %u",
          (unsigned)v.score, (unsigned)plain.score);
    /* ...and a network that REQUIRES it, whatever the disconnects carry: a
     * forged one does not work there. */
    junk_run(&s, 0, req, &v);
    CHECK(v.score < plain.score && (v.notes & PH_NOTE_MFP),
          "a network that requires protection: %u, not less than %u",
          (unsigned)v.score, (unsigned)plain.score);
}

/* ==== BACK ON THE OTHER BOX, reproduced 2026-12-22 =======================
 *
 * A disconnect arms one conversation: this client with THIS access point.
 * A home with a mesh, or a router and an extender, has two access points
 * on one network, and a client knocked off one very often comes back on
 * the other. The handshake that follows is then in a conversation nothing
 * armed, and a capture driven against such a home - six kicks in half a
 * minute, six handshakes taken - read "normal traffic, nothing forcing
 * them". */
static const pharos_ev_dot11_t *ev_goodbye(const uint8_t *client, const uint8_t *bssid)
{
    /* The CLIENT saying it is leaving: what a phone sends as it roams. */
    pharos_ev_dot11_t *f = ev_slot();
    f->type = PHAROS_FT_MGMT;
    f->subtype = PHAROS_ST_DISASSOC;
    memcpy(f->a1, bssid, 6);
    memcpy(f->a2, client, 6);
    memcpy(f->a3, bssid, 6);
    return f;
}

static void test_harvest_back_on_the_other_access_point(void)
{
    banner("harvest: knocked off one access point and back on its sibling is still a capture");
    static const uint8_t ap[2][6] = { { 0xac, 0x22, 0x0b, 5, 5, 1 },
                                      { 0xac, 0x22, 0x0b, 5, 5, 2 } };
    static const uint8_t cl[6] = { 0x3c, 0x71, 0xbf, 2, 2, 2 };
    static const uint8_t other[6] = { 0x3c, 0x71, 0xbf, 2, 2, 3 };
    ph_state_t s;
    ph_verdict_t v;
    ph_context_t c;

    /* how: 0 knocked off by the access point's name, back on the sibling
     *      1 the client's own goodbye, then the sibling: a phone roaming
     *      2 knocked off, and it is ANOTHER client that joins the sibling
     *      3 knocked off, back on the sibling five seconds later
     *      4 knocked off, asks the sibling in time, and the handshake does
     *        not begin until four seconds after the disconnect
     *      5 as 0, and the receiver missed every request to join
     *      6 as 0, and the receiver heard no handshake at all */
    for (int how = 0; how < 7; how++) {
        h_reset(&s);
        uint64_t t = 1000000ull;
        for (int k = 0; k < 6; k++) {
            const uint8_t *from = ap[k & 1], *to = ap[(k + 1) & 1];
            const uint8_t *who = (how == 2) ? other : cl;
            const uint64_t back = (how == 3) ? 5000000ull : (how == 4) ? 2500000ull : 300000ull;
            const uint64_t hs = (how == 4) ? 4000000ull : back + 60000ull;
            ph_observe(&s, how == 1 ? ev_goodbye(cl, from) : ev_deauth(cl, from), t);
            if (how != 5) {
                ph_observe(&s, ev_assoc(to, who), t + back);
            }
            if (how != 6) {
                ph_observe(&s, ev_eapol(1, false, to, who), t + hs);
                ph_observe(&s, ev_eapol(2, false, to, who), t + hs + 20000ull);
            }
            ph_observe(&s, ev_protected_from_client(to, who), t + hs + 500000ull);
            t += (how == 3 || how == 4) ? 9000000ull : 5000000ull;
        }
        ph_settle(&s, t);
        c = ctx_at(t);
        ph_evaluate(&s, &c, &v);
        if (how == 0 || how == 5) {
            CHECK(v.forced_cycles == 6, "six kicks, six returns on the other box%s: %u counted",
                  how == 5 ? ", no request to join heard" : "", (unsigned)v.forced_cycles);
            CHECK(v.band >= PH_BAND_SUSPECTED, "and it reads %s: \"%s\"",
                  ph_band_name(v.band), v.headline);
        } else if (how == 6) {
            /* Half of it is all this receiver got, and half is a lead. */
            CHECK(v.rejoins == 6 && v.forced_cycles == 0,
                  "six kicks, six requests to join the other box, no handshake heard: "
                  "%u rejoins", (unsigned)v.rejoins);
        } else {
            static const char *what[5] = { "", "a phone roaming between the two",
                                           "another client joining the sibling",
                                           "back five seconds later",
                                           "the handshake four seconds after the disconnect" };
            CHECK(v.forced_cycles == 0 && v.band < PH_BAND_SUSPECTED,
                  "%s: %u cycles, %s", what[how], (unsigned)v.forced_cycles,
                  ph_band_name(v.band));
        }
    }

    /* ONE DISCONNECT EXPLAINS ONE HANDSHAKE, on whichever box it was: back
     * on the sibling and then also on the first is one cycle, not two. */
    h_reset(&s);
    ph_observe(&s, ev_deauth(cl, ap[0]), 1000000ull);
    ph_observe(&s, ev_eapol(1, false, ap[1], cl), 1300000ull);
    ph_observe(&s, ev_eapol(2, false, ap[1], cl), 1320000ull);
    ph_observe(&s, ev_eapol(1, false, ap[0], cl), 1600000ull);
    ph_observe(&s, ev_eapol(2, false, ap[0], cl), 1620000ull);
    ph_settle(&s, 2000000ull);
    c = ctx_at(2000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(v.forced_cycles == 1, "one disconnect, two handshakes: %u cycles",
          (unsigned)v.forced_cycles);

    /* ...and two disconnects, one on each box, explain two. The row that
     * has its own does not take its sibling's as well. */
    h_reset(&s);
    ph_observe(&s, ev_deauth(cl, ap[0]), 1000000ull);
    ph_observe(&s, ev_deauth(cl, ap[1]), 1100000ull);
    ph_observe(&s, ev_eapol(1, false, ap[1], cl), 1300000ull);
    ph_observe(&s, ev_eapol(2, false, ap[1], cl), 1320000ull);
    ph_observe(&s, ev_eapol(1, false, ap[0], cl), 1600000ull);
    ph_observe(&s, ev_eapol(2, false, ap[0], cl), 1620000ull);
    ph_settle(&s, 2000000ull);
    c = ctx_at(2000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(v.forced_cycles == 2, "two disconnects, two handshakes: %u cycles",
          (unsigned)v.forced_cycles);

    /* A MESH NODE RESTARTING. It tells everybody to go, and eight clients
     * that were on it join the other node. Nobody did anything to them. */
    {
        static const uint8_t all[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
        h_reset(&s);
        uint64_t t = 1000000ull;
        for (int i = 0; i < 8; i++) {      /* they are known, on node 0 */
            const uint8_t k[6] = { 0x3c, 0x71, 0xbf, 4, 4, (uint8_t)i };
            ph_observe(&s, ev_assoc(ap[0], k), t + (uint64_t)i * 1000ull);
            ph_observe(&s, ev_protected_from_client(ap[0], k), t + 500000ull + (uint64_t)i * 1000ull);
            /* ...and each was once told to go by name, and did not: what is
             * remembered of that must not make the restart look aimed. */
            ph_observe(&s, ev_deauth(k, ap[0]), t + 600000ull + (uint64_t)i * 1000ull);
            ph_observe(&s, ev_protected_from_client(ap[0], k), t + 900000ull + (uint64_t)i * 1000ull);
        }
        t += 20000000ull;
        ph_settle(&s, t);
        ph_observe(&s, ev_deauth(all, ap[0]), t);
        for (int i = 0; i < 8; i++) {
            const uint8_t k[6] = { 0x3c, 0x71, 0xbf, 4, 4, (uint8_t)i };
            const uint64_t b = t + 400000ull + (uint64_t)i * 150000ull;
            ph_observe(&s, ev_assoc(ap[1], k), b);
            ph_observe(&s, ev_eapol(1, false, ap[1], k), b + 60000ull);
            ph_observe(&s, ev_eapol(2, false, ap[1], k), b + 80000ull);
            ph_observe(&s, ev_protected_from_client(ap[1], k), b + 500000ull);
        }
        t += 4000000ull;
        ph_settle(&s, t);
        c = ctx_at(t);
        ph_evaluate(&s, &c, &v);
        CHECK(v.band < PH_BAND_SUSPECTED,
              "a mesh node restarting, eight clients moving to the other: %s (%u cycles)",
              ph_band_name(v.band), (unsigned)v.forced_cycles);
    }
}

/* ==== ONE COUNT, COUNTED AS TWO REASONS, reproduced 2026-12-22 ===========
 *
 * "One family, however loud, cannot reach HARVEST LIKELY": the top band
 * wants two independent reasons. But three of the families were the same
 * number read three ways - forced cycles in all, the most on one client,
 * and how many clients - so ONE client knocked off and back five times in a
 * minute lit two of them by itself and read HARVEST LIKELY: "treat the
 * passphrase as exposed". One laptop with a bad driver and an access point
 * that keeps dropping it does exactly that, all afternoon. */
static void kicked(ph_state_t *s, const uint8_t *ap, const uint8_t *cl, uint64_t t)
{
    ph_observe(s, ev_deauth(cl, ap), t);
    ph_observe(s, ev_assoc(ap, cl), t + 300000ull);
    ph_observe(s, ev_eapol(1, false, ap, cl), t + 360000ull);
    ph_observe(s, ev_eapol(2, false, ap, cl), t + 380000ull);
    ph_observe(s, ev_eapol(3, false, ap, cl), t + 400000ull);
    ph_observe(s, ev_eapol(4, false, ap, cl), t + 420000ull);
    ph_observe(s, ev_protected_from_client(ap, cl), t + 900000ull);
}

static void test_harvest_one_client_is_one_reason(void)
{
    banner("harvest: one client's cycles are one reason, however they are counted");
    static const uint8_t ap[6] = { 0xac, 0x22, 0x0b, 6, 6, 6 };
    ph_state_t s;
    ph_verdict_t v;
    ph_context_t c;

    /* clients x times each, every five seconds */
    static const struct { unsigned clients, times; bool likely; const char *what; } rows[] = {
        { 1, 5, false, "one client, five times" },
        { 1, 11, false, "one client, eleven times" },
        /* THE TWINS: more than one client picked out by name is a second
         * reason, and that still reaches the top band. */
        { 2, 4, true, "two clients, four times each" },
        { 3, 2, true, "three clients, twice each" },
    };
    for (unsigned r = 0; r < sizeof(rows) / sizeof(rows[0]); r++) {
        h_reset(&s);
        uint64_t t = 1000000ull;
        for (unsigned k = 0; k < rows[r].times; k++) {
            for (unsigned i = 0; i < rows[r].clients; i++) {
                const uint8_t cl[6] = { 0x3c, 0x71, 0xbf, 6, 6, (uint8_t)i };
                kicked(&s, ap, cl, t + (uint64_t)i * 1000000ull);
            }
            t += 5000000ull;
        }
        ph_settle(&s, t);
        c = ctx_at(t);
        ph_evaluate(&s, &c, &v);
        CHECK(v.forced_cycles == rows[r].clients * rows[r].times, "premise: %u cycles (%u)",
              rows[r].clients * rows[r].times, (unsigned)v.forced_cycles);
        if (rows[r].likely) {
            CHECK(v.band == PH_BAND_HARVEST_LIKELY, "%s: %s %u", rows[r].what,
                  ph_band_name(v.band), (unsigned)v.score);
        } else {
            CHECK(v.band == PH_BAND_SUSPECTED, "%s: %s %u", rows[r].what,
                  ph_band_name(v.band), (unsigned)v.score);
        }
    }

    /* ...and so does one client with a reason of ANOTHER kind beside it:
     * here, two PMKID requests nobody finished. */
    {
        static const uint8_t cl[6] = { 0x3c, 0x71, 0xbf, 6, 6, 0 };
        h_reset(&s);
        uint64_t t = 1000000ull;
        for (unsigned k = 0; k < 5u; k++) {
            kicked(&s, ap, cl, t);
            t += 5000000ull;
        }
        for (unsigned i = 0; i < 2u; i++) {
            const uint8_t st[6] = { 0x02, 0x11, 0x22, 6, 6, (uint8_t)i };
            ph_observe(&s, ev_assoc(ap, st), t);
            ph_observe(&s, ev_eapol(1, true, ap, st), t + 50000ull);
            t += 1000000ull;
        }
        t += 4000000ull;
        ph_settle(&s, t);
        c = ctx_at(t);
        ph_evaluate(&s, &c, &v);
        CHECK(v.band == PH_BAND_HARVEST_LIKELY,
              "one client five times and two unfinished PMKID requests: %s %u (families 0x%02x)",
              ph_band_name(v.band), (unsigned)v.score, (unsigned)v.families);
    }
}

/* ==== THE WHOLE OF THE CLIENTLESS ATTACK, ONCE, reproduced 2026-12-22 ====
 *
 * The attack this engine was built around takes ONE visit per network: a
 * radio nobody has heard before asks to join, the access point answers with
 * message 1 and its PMKID in it, and the radio has what it came for and
 * says nothing again. Each half of that was scored as "one is a Tuesday" -
 * an unused join 8, an unfinished PMKID request 10 - and the two halves of
 * the SAME conversation were added like any two Tuesdays: 18, below even
 * "handshakes heard". The complete attack read as a quiet room.
 *
 * One unfinished request is still a Tuesday (a roam whose message 2 this
 * receiver dropped), and so is one unused join. Both, in one conversation,
 * with the receiver standing there the whole time, is not two weak things:
 * a real client that gets message 1 answers it, right or wrong password. */
static void pmkid_visit(ph_state_t *s, const uint8_t *ap, const uint8_t *st, uint64_t t,
                        int how)
{
    /* how: 0 the attack: asks to join, gets message 1 with a PMKID, silence
     *      1 a real client: the same, and it answers and carries on
     *      2 a roam whose message 2 this receiver dropped: it carries on
     *      3 message 1 carries no PMKID
     *      4 the receiver hops away before the answer was due */
    ph_hearing(s, 6, t - 500000ull);
    ph_observe(s, ev_assoc(ap, st), t);
    ph_observe(s, ev_eapol(1, how != 3, ap, st), t + 50000ull);
    if (how == 1) {
        ph_observe(s, ev_eapol(2, false, ap, st), t + 70000ull);
        ph_observe(s, ev_eapol(3, false, ap, st), t + 90000ull);
        ph_observe(s, ev_eapol(4, false, ap, st), t + 110000ull);
    }
    if (how == 1 || how == 2) {
        ph_observe(s, ev_protected_from_client(ap, st), t + 600000ull);
    }
    if (how == 4) {
        ph_hearing(s, 11, t + 300000ull);
        ph_settle(s, t + 350000ull);
    }
    ph_settle(s, t + 2500000ull);
    ph_settle(s, t + 4000000ull);
}

static void test_harvest_the_whole_clientless_attack_once(void)
{
    banner("harvest: asked to join, took the PMKID and left - once is enough to say so");
    static const uint8_t ap[6] = { 0xac, 0x22, 0x0b, 8, 8, 8 };
    static const uint8_t st[6] = { 0x02, 0x5e, 0x11, 8, 8, 1 };
    ph_state_t s;
    ph_verdict_t v;
    ph_context_t c;
    g_ev_channel = 6;

    ph_reset(&s);
    pmkid_visit(&s, ap, st, 2000000ull, 0);
    c = ctx_at(6000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(v.pmkid_orphans == 1 && v.touch_and_go == 1,
          "premise: one unfinished request, one unused join (%u, %u)",
          (unsigned)v.pmkid_orphans, (unsigned)v.touch_and_go);
    CHECK(v.band == PH_BAND_SUSPECTED, "the whole attack, once: %s %u \"%s\"",
          ph_band_name(v.band), (unsigned)v.score, v.headline);
    CHECK((v.families & PH_FAM_PMKID) && strstr(v.headline, "PMKID") != NULL,
          "and it is called what it is: \"%s\"", v.headline);
    /* One conversation is one reason: a finding, never the top band. */
    CHECK(v.score <= 62u, "and no more than one reason can carry (%u)", (unsigned)v.score);

    static const char *what[5] = { "", "a client that answered and carried on",
                                   "a roam whose message 2 was dropped",
                                   "a join that went nowhere, no PMKID in message 1",
                                   "a receiver that hopped away" };
    for (int how = 1; how < 5; how++) {
        ph_reset(&s);
        pmkid_visit(&s, ap, st, 2000000ull, how);
        c = ctx_at(6000000ull);
        ph_evaluate(&s, &c, &v);
        CHECK(v.band < PH_BAND_SUSPECTED && !(v.families & PH_FAM_PMKID), "%s: %s %u",
              what[how], ph_band_name(v.band), (unsigned)v.score);
    }

    /* TWO TUESDAYS ARE STILL TWO TUESDAYS: an unused join by one radio and
     * an unfinished request to another are not one conversation. */
    {
        static const uint8_t other[6] = { 0x02, 0x5e, 0x11, 8, 8, 2 };
        ph_reset(&s);
        ph_hearing(&s, 6, 1000000ull);
        ph_observe(&s, ev_assoc(ap, st), 2000000ull);
        ph_observe(&s, ev_from_client(ap, other), 2100000ull);
        ph_observe(&s, ev_eapol(1, true, ap, other), 2200000ull);
        ph_settle(&s, 4500000ull);
        ph_settle(&s, 6000000ull);
        c = ctx_at(6000000ull);
        ph_evaluate(&s, &c, &v);
        CHECK(v.pmkid_orphans == 1 && v.touch_and_go == 1, "premise: one of each (%u, %u)",
              (unsigned)v.pmkid_orphans, (unsigned)v.touch_and_go);
        CHECK(v.band < PH_BAND_SUSPECTED && !(v.families & PH_FAM_PMKID),
              "one of each, from two radios: %s %u", ph_band_name(v.band), (unsigned)v.score);
    }
    /* ...and so are two on ONE conversation a long way apart: a roam whose
     * message 2 was dropped, and forty seconds later a join that went
     * nowhere. The request has to be the one that join drew. */
    ph_reset(&s);
    pmkid_visit(&s, ap, st, 2000000ull, 2);
    ph_hearing(&s, 6, 41000000ull);
    ph_observe(&s, ev_assoc(ap, st), 42000000ull);
    ph_settle(&s, 44500000ull);
    ph_settle(&s, 46000000ull);
    c = ctx_at(46000000ull);
    ph_evaluate(&s, &c, &v);
    CHECK(v.pmkid_orphans == 1 && v.touch_and_go == 1, "premise: one of each (%u, %u)",
          (unsigned)v.pmkid_orphans, (unsigned)v.touch_and_go);
    CHECK(v.band < PH_BAND_SUSPECTED && !(v.families & PH_FAM_PMKID),
          "one of each, forty seconds apart: %s %u", ph_band_name(v.band), (unsigned)v.score);
    g_ev_channel = 0;
}

void test_harvest(void)
{
    test_harvest_the_whole_clientless_attack_once();
    test_harvest_one_client_is_one_reason();
    test_harvest_back_on_the_other_access_point();
    test_harvest_a_junk_element_is_not_protection();
    test_harvest_three_message_1s_do_not_erase_a_capture();
    test_harvest_a_silence_nobody_listened_to_is_not_evidence();
    test_harvest_a_hop_interrupts_the_wait();
    test_harvest_an_unanswered_pmkid_needs_a_listener();
    test_harvest_nothing_is_kept_for_ever();
    test_harvest_a_full_table_makes_room();
    test_harvest_a_join_that_keeps_failing_is_not_a_capture();
    test_harvest_counts_are_of_lately();
    test_harvest_a_lead_asks_for_the_radio();
    test_harvest_a_finding_overheard_asks_to_be_confirmed();
    test_harvest_a_rejoin_without_its_handshake_is_a_lead();
    test_harvest_using_one_network_is_not_using_three();
    test_harvest_band_steering_is_not_a_harvest();
    test_harvest_routers_do_not_fill_the_heard_table();
    test_eapol_pmkid_must_be_a_real_kde();
    test_harvest_a_tick_between_m1_and_m2_is_not_an_orphan();
    test_harvest_one_radio_many_networks();
    test_harvest_no_pmkid_offered_is_a_finding();
    test_harvest_touch_and_go();
    test_harvest_a_real_client_is_not_a_harvester();
    test_harvest_one_failed_join_is_not_an_attack();
    test_harvest_one_pmkid_is_a_tuesday();
    test_harvest_unheard_client_is_not_evidence();
    test_harvest_repeated_pmkid_still_fires();
    test_eapol_parser();

    banner("harvest: forced captures vs ordinary handshakes");
    ph_state_t s;
    ph_verdict_t v;
    ph_context_t camped = ctx_of(1000, false);

    /* Silence. */
    h_reset(&s);
    ph_evaluate(&s, &camped, &v);
    CHECK_EQ(v.band, PH_BAND_QUIET);
    CHECK_EQ(v.score, 0);
    CHECK(strstr(ph_band_advice(v.band), "one channel at a time") != NULL,
          "even QUIET admits the receiver's limit");

    /* Ordinary joins: handshakes with nothing forcing them. This is what a
     * normal office looks like and it must never alarm. */
    h_reset(&s);
    for (int i = 0; i < 6; i++) {
        uint8_t sta[6] = { 0x02, 0xCC, 0xDD, 0x00, 0x00, (uint8_t)i };
        ph_observe(&s, ev_eapol(1, false, AP, sta), 1000000ull * (uint64_t)i);
        ph_observe(&s, ev_eapol(2, false, AP, sta), 1000000ull * (uint64_t)i + 20000ull);
    }
    ph_settle(&s, SWEEP_END);
    ph_evaluate(&s, &camped, &v);
    CHECK_EQ(v.band, PH_BAND_HANDSHAKES);
    CHECK_EQ(v.forced_cycles, 0);
    CHECK_EQ(v.families, 0);
    CHECK(v.handshakes >= 6, "handshakes counted (%u)", v.handshakes);

    /* One disconnect then one handshake: an access point rebooting looks
     * exactly like this. It must NOT be a family, and must not alarm. */
    h_reset(&s);
    ph_observe(&s, ev_deauth(STA, AP), 1000000ull);
    ph_observe(&s, ev_eapol(1, false, AP, STA), 1500000ull);
    ph_observe(&s, ev_eapol(2, false, AP, STA), 1520000ull);
    ph_settle(&s, SWEEP_END);
    ph_evaluate(&s, &camped, &v);
    CHECK_EQ(v.forced_cycles, 1);
    CHECK(!(v.families & PH_FAM_FORCED), "a single cycle is not a family");
    CHECK(v.band <= PH_BAND_HANDSHAKES, "one cycle does not alarm (got %s)",
          ph_band_name(v.band));

    /* A handshake long after a disconnect is not caused by it. */
    h_reset(&s);
    ph_observe(&s, ev_deauth(STA, AP), 1000000ull);
    ph_observe(&s, ev_eapol(1, false, AP, STA), 1000000ull + PH_FORCE_WINDOW_US + 1);
    ph_settle(&s, SWEEP_END);
    ph_evaluate(&s, &camped, &v);
    CHECK_EQ(v.forced_cycles, 0);

    /* THE detection: repeated forcing of one victim. */
    h_reset(&s);
    for (int i = 0; i < 5; i++) {
        const uint64_t t = 10000000ull * (uint64_t)i;
        ph_observe(&s, ev_deauth(STA, AP), t);
        ph_observe(&s, ev_eapol(1, false, AP, STA), t + 400000ull);
        ph_observe(&s, ev_eapol(2, false, AP, STA), t + 420000ull);
    }
    ph_settle(&s, SWEEP_END);
    ph_evaluate(&s, &camped, &v);
    CHECK_EQ(v.forced_cycles, 5);
    CHECK(v.families & PH_FAM_FORCED, "forced family raised");
    CHECK(v.families & PH_FAM_REPEAT, "repeat family raised");
    /* A finding - and the same count read twice is not two reasons, so it
     * is not the top band: test_harvest_one_client_is_one_reason. */
    CHECK(v.band == PH_BAND_SUSPECTED && v.score == 62u, "one victim: %s %u",
          ph_band_name(v.band), v.score);
    CHECK(memcmp(v.worst_client, STA, 6) == 0, "names the victim");
    /* A second client picked out the same way is the second reason. */
    {
        static const uint8_t sta2[6] = { 0x02, 0xCC, 0xDD, 0x00, 0x00, 0x0A };
        for (int i = 0; i < 2; i++) {
            const uint64_t t = 10000000ull * (uint64_t)i + 5000000ull;
            ph_observe(&s, ev_deauth(sta2, AP), t);
            ph_observe(&s, ev_eapol(1, false, AP, sta2), t + 400000ull);
            ph_observe(&s, ev_eapol(2, false, AP, sta2), t + 420000ull);
        }
        ph_settle(&s, SWEEP_END);
        ph_evaluate(&s, &camped, &v);
        CHECK_EQ(v.band, PH_BAND_HARVEST_LIKELY);
        CHECK(memcmp(v.worst_client, STA, 6) == 0, "still names the worst victim");
        CHECK(strstr(ph_band_advice(v.band), "802.11w") != NULL,
              "advice names the actual fix");
    }

    /* Breadth: the same pattern across several victims is a tool sweeping. */
    h_reset(&s);
    for (int c = 0; c < 4; c++) {
        uint8_t sta[6] = { 0x02, 0xCC, 0xDD, 0x00, 0x00, (uint8_t)(0x40 + c) };
        for (int i = 0; i < 2; i++) {
            const uint64_t t = 10000000ull * (uint64_t)i + 100000ull * (uint64_t)c;
            ph_observe(&s, ev_deauth(sta, AP), t);
            ph_observe(&s, ev_eapol(1, false, AP, sta), t + 300000ull);
        }
    }
    ph_settle(&s, SWEEP_END);
    ph_evaluate(&s, &camped, &v);
    CHECK_EQ(v.victims, 4);
    CHECK(v.families & PH_FAM_BREADTH, "breadth family raised");
    CHECK_EQ(v.band, PH_BAND_HARVEST_LIKELY);

    /* The clientless attack: PMKIDs solicited and never completed.
     *
     * TWO, not one, and from clients we can actually hear. This test used to
     * assert that a SINGLE unanswered request raised the family and reached
     * SUSPECTED - and that is exactly the false positive the device produced
     * on a quiet home network: one ordinary roam, 46/96, "somebody is
     * collecting your handshakes". PMKID in message 1 is how fast roaming
     * works; one of them is a Tuesday. */
    h_reset(&s);
    for (unsigned i = 0; i < 2u; i++) {
        const uint8_t cl[6] = { 0x0d, 0x0e, 0x0a, 0x0d, 0x00, (uint8_t)i };
        ph_observe(&s, ev_from_client(AP, cl), 900000ull + i);
        ph_observe(&s, ev_eapol(1, true, AP, cl), 1000000ull + i);
    }
    ph_settle(&s, SWEEP_END); /* the sweep ended; no message 2 ever came */
    ph_evaluate(&s, &camped, &v);
    CHECK_EQ(v.pmkid_orphans, 2);
    CHECK(v.families & PH_FAM_PMKID, "pmkid family raised");
    CHECK(v.band >= PH_BAND_SUSPECTED, "unanswered PMKIDs are suspicious (got %s)",
          ph_band_name(v.band));
    CHECK(strstr(v.headline, "PMKID") != NULL, "headline: %s", v.headline);

    /* But a PMKID that IS answered is just a modern client connecting. */
    h_reset(&s);
    ph_observe(&s, ev_eapol(1, true, AP, STA), 1000000ull);
    ph_observe(&s, ev_eapol(2, false, AP, STA), 1050000ull);
    ph_settle(&s, SWEEP_END);
    ph_evaluate(&s, &camped, &v);
    CHECK_EQ(v.pmkid_orphans, 0);
    CHECK(!(v.families & PH_FAM_PMKID), "a completed PMKID is not an attack");
    CHECK(v.band <= PH_BAND_HANDSHAKES, "normal client does not alarm");

    /* A broadcast disconnect arms every known conversation on that AP - which
     * is exactly what it does on the air. */
    h_reset(&s);
    {
        const uint8_t bcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
        uint8_t s1[6] = { 0x02, 0xCC, 0xDD, 0x00, 0x00, 0x11 };
        uint8_t s2[6] = { 0x02, 0xCC, 0xDD, 0x00, 0x00, 0x22 };
        ph_observe(&s, ev_eapol(1, false, AP, s1), 1000ull);
        ph_observe(&s, ev_eapol(1, false, AP, s2), 2000ull);
        for (int i = 1; i <= 3; i++) {
            const uint64_t t = 10000000ull * (uint64_t)i;
            ph_observe(&s, ev_deauth(bcast, AP), t);
            ph_observe(&s, ev_eapol(1, false, AP, s1), t + 200000ull);
            ph_observe(&s, ev_eapol(1, false, AP, s2), t + 250000ull);
        }
        ph_settle(&s, SWEEP_END);
        ph_evaluate(&s, &camped, &v);
        CHECK(v.forced_cycles >= 6, "broadcast disconnect arms both (%u)",
              v.forced_cycles);
        CHECK_EQ(v.victims, 2);
    }

    /* 802.11w: forged disconnects are rejected, so forcing evidence is worth
     * much less. Same frames, materially lower score. */
    {
        ph_state_t s2;
        ph_verdict_t open_v, mfp_v;
        ph_context_t mfp_ctx = ctx_of(1000, true);
        h_reset(&s2);
        for (int i = 0; i < 5; i++) {
            const uint64_t t = 10000000ull * (uint64_t)i;
            ph_observe(&s2, ev_deauth(STA, AP), t);
            ph_observe(&s2, ev_eapol(1, false, AP, STA), t + 400000ull);
        }
        ph_settle(&s2, SWEEP_END);
        ph_evaluate(&s2, &camped, &open_v);
        ph_evaluate(&s2, &mfp_ctx, &mfp_v);
        CHECK(mfp_v.score < open_v.score,
              "802.11w discounts forced evidence (%u < %u)", mfp_v.score, open_v.score);
        CHECK(mfp_v.notes & PH_NOTE_MFP, "MFP disclosed");
    }

    /* 802.11W OBSERVED ON THE AIR MUST COUNT AS MUCH AS 802.11W DECLARED.
     *
     * The block above only ever drives ctx.mfp_required - the operator-supplied
     * half of `ctx->mfp_required || s->mfp_seen`. But the shipped firmware
     * never sets it: pharos_lens_harvest hard-codes `.mfp_required = false`
     * because "the engine also learns this from the air". On hardware
     * s->mfp_seen, latched by ph_observe from PHAROS_DOT11_F_MFP_SEEN, is the
     * ONLY live source of that knowledge - so dropping the `|| s->mfp_seen`
     * term does not weaken the 802.11w discount, it deletes it from the
     * product, and no test above would notice.
     *
     * What that costs an operator: five protected disconnect-and-rejoin cycles
     * - an 11w access point rebooting or steering a band, the exact legitimate
     * case pharos_radio warns about where it parses the MMIE - go from
     * SUSPECTED, "watch this channel and see whether it repeats", to HARVEST
     * LIKELY, "treat the passphrase as exposed and plan to rotate it. Enable
     * 802.11w so forged disconnects stop working." Told to switch on the
     * protection it is watching work. */
    {
        ph_state_t s4;
        ph_verdict_t air_v, open_v;
        h_reset(&s4);
        for (int i = 0; i < 5; i++) {
            const uint64_t t = 10000000ull * (uint64_t)(i + 1);
            /* ...and the network saying so itself: the element alone is
             * no longer taken on trust. See net_protected(). */
            ph_observe(&s4, ev_beacon(AP, PHAROS_RSN_F_PRESENT | PHAROS_RSN_F_PSK |
                                              PHAROS_RSN_F_MFP_CAPABLE |
                                              PHAROS_RSN_F_MFP_REQUIRED), t - 1000ull);
            ph_observe(&s4, ev_deauth_mfp(STA, AP), t);
            ph_observe(&s4, ev_eapol(1, false, AP, STA), t + 400000ull);
        }
        ph_settle(&s4, SWEEP_END);
        ph_evaluate(&s4, &camped, &air_v);

        /* Premise: the forced family really did fire, so the discount is the
         * only thing standing between these frames and the alarm. */
        CHECK(air_v.families & PH_FAM_FORCED, "premise: forced family fired");
        CHECK(air_v.forced_cycles == 5, "premise: five forced cycles (%u)",
              (unsigned)air_v.forced_cycles);

        /* 1. The disclosure. An observed MMIE is reported exactly as a
         *    declared requirement is. */
        CHECK(air_v.notes & PH_NOTE_MFP,
              "802.11w seen on the air is disclosed (notes 0x%02x)", air_v.notes);

        /* 2. The discount. The identical frames WITHOUT the MMIE must score
         *    strictly higher: that difference IS the 65% discount. */
        {
            ph_state_t s5;
            h_reset(&s5);
            for (int i = 0; i < 5; i++) {
                const uint64_t t = 10000000ull * (uint64_t)(i + 1);
                ph_observe(&s5, ev_deauth(STA, AP), t);
                ph_observe(&s5, ev_eapol(1, false, AP, STA), t + 400000ull);
            }
            ph_settle(&s5, SWEEP_END);
            ph_evaluate(&s5, &camped, &open_v);
            CHECK(air_v.score < open_v.score,
                  "an observed MMIE discounts forced evidence (%u < %u)",
                  air_v.score, open_v.score);
            CHECK(!(open_v.notes & PH_NOTE_MFP),
                  "and an unprotected disconnect claims no 802.11w");
        }

        /* 3. The verdict the operator actually reads. This is the one the
         *    mutant cannot satisfy: it reports HARVEST LIKELY and "Clients are
         *    being knocked off and their handshakes taken" about a network
         *    whose disconnects are visibly being rejected. */
        CHECK(air_v.band < PH_BAND_HARVEST_LIKELY,
              "forced evidence alone cannot raise the alarm under observed "
              "802.11w (got %s, score %u)",
              ph_band_name(air_v.band), air_v.score);
        CHECK(strstr(air_v.headline, "knocked off") == NULL,
              "and does not tell the operator their handshakes were taken: %s",
              air_v.headline);
    }

    /* Ceilings and caps behave like every other engine. */
    {
        ph_context_t thin = ctx_of(71, false);
        ph_context_t lossy = ctx_of(1000, false);
        lossy.yield_permil = 500;
        CHECK(ph_ceiling(&camped) > ph_ceiling(&thin), "camping buys confidence");
        CHECK(ph_ceiling(&camped) > ph_ceiling(&lossy),
              "dropped frames break the ordering, so they cost confidence");
        CHECK(ph_ceiling(&camped) < 100, "nothing here is certain");

        /* A single family cannot reach the alarm band, however loud. */
        ph_state_t s3;
        ph_verdict_t v3;
        h_reset(&s3);
        for (int i = 0; i < 40; i++) {
            ph_observe(&s3, ev_eapol(1, true, AP, STA), 1000000ull * (uint64_t)i);
            ph_settle(&s3, SWEEP_END);
        }
        ph_evaluate(&s3, &camped, &v3);
        CHECK(v3.score <= 62, "one family alone is capped (got %u)", v3.score);
        CHECK(v3.band < PH_BAND_HARVEST_LIKELY,
              "one family cannot raise the alarm");
    }

    /* The pair table is bounded and says so rather than overrunning. */
    {
        ph_state_t big;
        ph_verdict_t bv;
        h_reset(&big);
        for (unsigned i = 0; i < PH_MAX_PAIRS + 10u; i++) {
            uint8_t sta[6] = { 0x02, 0x11, 0x22, 0x33, (uint8_t)(i >> 8), (uint8_t)i };
            ph_observe(&big, ev_eapol(1, false, AP, sta), 1000ull * i);
        }
        ph_evaluate(&big, &camped, &bv);
        CHECK(bv.notes & PH_NOTE_FULL, "table full is disclosed, not silent");
    }

    /* Vocabulary: nothing may promise safety. */
    for (int b = PH_BAND_QUIET; b < PH_BAND_COUNT; b++) {
        const char *nm = ph_band_name((ph_band_t)b);
        const char *ad = ph_band_advice((ph_band_t)b);
        CHECK(nm && *nm && ad && *ad, "band %d described", b);
        CHECK_BAND_WORD(nm);
        CHECK(strstr(ad, " is safe") == NULL, "advice never says safe");
    }
    CHECK(strcmp(ph_family_name(PH_FAM_PMKID), "pmkid") == 0, "families named");
}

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
#define SWEEP_END 0x7FFFFFFFFFFFFFFFull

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

static pharos_ev_dot11_t *ev_slot(void)
{
    pharos_ev_dot11_t *f = &g_evpool[g_evnext++ % 4u];
    memset(f, 0, sizeof(*f));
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
    ph_reset(&s);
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
    ph_reset(&s);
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
    ph_reset(&s);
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
    ph_reset(&s);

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
    ph_reset(&s);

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
    ph_reset(&s);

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
    ph_reset(&s);
    const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x70 };

    for (unsigned i = 0; i < 2u; i++) {
        const uint8_t cl[6] = { 0xde, 0xad, 0xbe, 0xef, 0x00, (uint8_t)i };
        ph_observe(&s, ev_assoc(ap, cl), 1000 + i * 1000);
    }

    ph_context_t ctx = { .dwell_permil = 1000, .yield_permil = 1000 };
    ph_verdict_t v;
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
    ph_reset(&s);
    const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x71 };

    for (unsigned i = 0; i < 4u; i++) {
        const uint8_t cl[6] = { 0xc0, 0xff, 0xee, 0x00, 0x00, (uint8_t)i };
        ph_observe(&s, ev_assoc(ap, cl), 1000 + i * 1000);
        ph_observe(&s, ev_from_client(ap, cl), 2000 + i * 1000); /* uses it */
    }

    ph_context_t ctx = { .dwell_permil = 1000, .yield_permil = 1000 };
    ph_verdict_t v;
    ph_evaluate(&s, &ctx, &v);

    CHECK(v.assoc_reqs == 4, "all four approaches are seen");
    CHECK(v.touch_and_go == 0, "none of them is a touch-and-go");
    CHECK(!(v.families & PH_FAM_TOUCH_GO), "and the family stays quiet");
}

static void test_harvest_one_failed_join_is_not_an_attack(void)
{
    banner("harvest: one failed join is a wrong password, not a harvester");

    ph_state_t s;
    ph_reset(&s);
    const uint8_t ap[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x72 };
    const uint8_t cl[6] = { 0x0b, 0xad, 0x00, 0x00, 0x00, 0x01 };
    ph_observe(&s, ev_assoc(ap, cl), 1000);

    ph_context_t ctx = { .dwell_permil = 1000, .yield_permil = 1000 };
    ph_verdict_t v;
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
    ph_reset(&s);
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
    ph_reset(&s);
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
    ph_reset(&cafe);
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
    ph_reset(&s);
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
    ph_reset(&s);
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
    ph_reset(&s);
    ph_observe(&s, ev_from_client(AP, STA), 5000000ull);
    ph_observe(&s, ev_eapol(1, true, AP, STA), 5100000ull);
    ph_settle(&s, 1000ull);
    ph_evaluate(&s, &camped, &v);
    CHECK_EQ(v.pmkid_orphans, 0);
}


void test_harvest(void)
{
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
    ph_reset(&s);
    ph_evaluate(&s, &camped, &v);
    CHECK_EQ(v.band, PH_BAND_QUIET);
    CHECK_EQ(v.score, 0);
    CHECK(strstr(ph_band_advice(v.band), "one channel at a time") != NULL,
          "even QUIET admits the receiver's limit");

    /* Ordinary joins: handshakes with nothing forcing them. This is what a
     * normal office looks like and it must never alarm. */
    ph_reset(&s);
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
    ph_reset(&s);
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
    ph_reset(&s);
    ph_observe(&s, ev_deauth(STA, AP), 1000000ull);
    ph_observe(&s, ev_eapol(1, false, AP, STA), 1000000ull + PH_FORCE_WINDOW_US + 1);
    ph_settle(&s, SWEEP_END);
    ph_evaluate(&s, &camped, &v);
    CHECK_EQ(v.forced_cycles, 0);

    /* THE detection: repeated forcing of one victim. */
    ph_reset(&s);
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
    CHECK_EQ(v.band, PH_BAND_HARVEST_LIKELY);
    CHECK(memcmp(v.worst_client, STA, 6) == 0, "names the victim");
    CHECK(strstr(ph_band_advice(v.band), "802.11w") != NULL,
          "advice names the actual fix");

    /* Breadth: the same pattern across several victims is a tool sweeping. */
    ph_reset(&s);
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
    ph_reset(&s);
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
    ph_reset(&s);
    ph_observe(&s, ev_eapol(1, true, AP, STA), 1000000ull);
    ph_observe(&s, ev_eapol(2, false, AP, STA), 1050000ull);
    ph_settle(&s, SWEEP_END);
    ph_evaluate(&s, &camped, &v);
    CHECK_EQ(v.pmkid_orphans, 0);
    CHECK(!(v.families & PH_FAM_PMKID), "a completed PMKID is not an attack");
    CHECK(v.band <= PH_BAND_HANDSHAKES, "normal client does not alarm");

    /* A broadcast disconnect arms every known conversation on that AP - which
     * is exactly what it does on the air. */
    ph_reset(&s);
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
        ph_reset(&s2);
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
        ph_reset(&s4);
        for (int i = 0; i < 5; i++) {
            const uint64_t t = 10000000ull * (uint64_t)(i + 1);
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
            ph_reset(&s5);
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
        ph_reset(&s3);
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
        ph_reset(&big);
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
        CHECK(strstr(nm, "SAFE") == NULL && strstr(nm, "SECURE") == NULL,
              "no band claims safety");
        CHECK(strstr(ad, " is safe") == NULL, "advice never says safe");
    }
    CHECK(strcmp(ph_family_name(PH_FAM_PMKID), "pmkid") == 0, "families named");
}

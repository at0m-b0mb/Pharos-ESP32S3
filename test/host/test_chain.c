/* Pharos host tests, part six: SHA-256, the evidence chain, and KARMA. */
#include <stdlib.h>

#include "pharos_chain.h"
#include "pharos_karma.h"
#include "pharos_sha256.h"
#include "test_support.h"

/* ---------------------------------------------------------------- sha256 */

static const char *hexof(const void *data, size_t len)
{
    static char buf[65];
    uint8_t d[PHAROS_SHA256_SIZE];
    pharos_sha256(data, len, d);
    pharos_sha256_hex(d, buf);
    return buf;
}

void test_sha256(void)
{
    banner("sha256: NIST vectors");

    /* The standard vectors. If these pass, the chain below means something. */
    CHECK(strcmp(hexof("", 0),
                 "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0,
          "empty: %s", hexof("", 0));
    CHECK(strcmp(hexof("abc", 3),
                 "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0,
          "abc: %s", hexof("abc", 3));
    CHECK(strcmp(hexof("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56),
                 "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1") == 0,
          "448-bit: %s", hexof("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56));

    /* A million 'a' - exercises the length counter past 2^20 bits. */
    {
        pharos_sha256_t c;
        pharos_sha256_init(&c);
        char chunk[1000];
        memset(chunk, 'a', sizeof(chunk));
        for (int i = 0; i < 1000; i++) {
            pharos_sha256_update(&c, chunk, sizeof(chunk));
        }
        uint8_t d[PHAROS_SHA256_SIZE];
        char hex[65];
        pharos_sha256_final(&c, d);
        pharos_sha256_hex(d, hex);
        CHECK(strcmp(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0") == 0,
              "million a: %s", hex);
    }

    /* Streaming in arbitrary chunk sizes must equal the one-shot digest: the
     * chain feeds this incrementally, so a buffering bug would be silent. */
    const char *msg = "the quick brown fox jumps over the lazy dog, repeatedly and at length";
    const size_t len = strlen(msg);
    uint8_t once[PHAROS_SHA256_SIZE];
    pharos_sha256(msg, len, once);
    for (size_t chunk = 1; chunk <= len; chunk++) {
        pharos_sha256_t c;
        pharos_sha256_init(&c);
        for (size_t off = 0; off < len; off += chunk) {
            const size_t n = (off + chunk > len) ? (len - off) : chunk;
            pharos_sha256_update(&c, msg + off, n);
        }
        uint8_t d[PHAROS_SHA256_SIZE];
        pharos_sha256_final(&c, d);
        CHECK(memcmp(d, once, PHAROS_SHA256_SIZE) == 0,
              "streaming at chunk %zu matches one-shot", chunk);
    }

    /* Block-boundary lengths, where padding logic goes wrong if it is going
     * to go wrong at all. */
    for (size_t n = 54; n <= 66; n++) {
        char b[80];
        memset(b, 'x', sizeof(b));
        uint8_t a1[PHAROS_SHA256_SIZE], a2[PHAROS_SHA256_SIZE];
        pharos_sha256(b, n, a1);
        pharos_sha256_t c;
        pharos_sha256_init(&c);
        pharos_sha256_update(&c, b, n / 2);
        pharos_sha256_update(&c, b + n / 2, n - n / 2);
        pharos_sha256_final(&c, a2);
        CHECK(memcmp(a1, a2, PHAROS_SHA256_SIZE) == 0, "boundary len %zu", n);
    }
}

/* ----------------------------------------------------------------- chain */

static void build_chain(phc_chain_t *c, phc_record_t *recs, unsigned *n)
{
    phc_open(c, "pharos-test-device", 18, 0xDEADBEEFCAFEull);
    unsigned i = 0;
    phc_commit(c, PHC_KIND_SESSION_OPEN, 1000, "open", 4, &recs[i++]);
    phc_commit(c, PHC_KIND_FENCE_STATUS, 2000, "fence:clean", 11, &recs[i++]);
    phc_commit(c, PHC_KIND_LENS_START, 3000, "wifi.watch", 10, &recs[i++]);
    phc_commit(c, PHC_KIND_VERDICT, 4000, "{\"band\":\"SUSPICIOUS\"}", 21, &recs[i++]);
    phc_commit(c, PHC_KIND_VERDICT, 5000, "{\"band\":\"FLOOD LIKELY\"}", 23, &recs[i++]);
    phc_commit(c, PHC_KIND_REPORT, 6000, "{\"aps\":[]}", 10, &recs[i++]);
    phc_close(c, 7000, &recs[i++]);
    *n = i;
}

void test_chain(void)
{
    banner("chain: tamper-evident evidence");
    phc_chain_t c;
    phc_record_t recs[16];
    unsigned n = 0;
    unsigned bad = 0;

    build_chain(&c, recs, &n);
    CHECK_EQ(n, 7);
    CHECK_EQ(c.seq, 7);
    CHECK(!c.open, "closed after phc_close");
    CHECK(phc_verify(c.root, recs, n, &bad), "an untouched chain verifies");
    CHECK_EQ(bad, n);
    /* Integrity is not completeness: a chain cut after any record still
     * verifies, so a reader must also ask whether the session was closed. */
    CHECK(phc_closed(recs, n), "a closed chain says so");
    CHECK(phc_verify(c.root, recs, 3, &bad), "the first three records verify");
    CHECK(!phc_closed(recs, 3), "but a cut tail is not a closed session");
    CHECK(!phc_closed(recs, 0) && !phc_closed(NULL, 1), "nothing is not closed");

    /* The root must depend on both the nonce and the device identity, or two
     * devices in one room would produce interchangeable chains. */
    phc_chain_t a, b;
    phc_open(&a, "device-A", 8, 42);
    phc_open(&b, "device-B", 8, 42);
    CHECK(memcmp(a.root, b.root, PHAROS_SHA256_SIZE) != 0, "device id changes the root");
    phc_open(&b, "device-A", 8, 43);
    CHECK(memcmp(a.root, b.root, PHAROS_SHA256_SIZE) != 0, "nonce changes the root");
    phc_open(&b, "device-A", 8, 42);
    CHECK(memcmp(a.root, b.root, PHAROS_SHA256_SIZE) == 0, "same inputs, same root");

    /* MODIFICATION: change one byte of one payload hash. */
    {
        phc_record_t t[16];
        memcpy(t, recs, sizeof(recs));
        t[3].payload_hash[0] ^= 0x01;
        CHECK(!phc_verify(c.root, t, n, &bad), "a modified payload is caught");
        CHECK_EQ(bad, 3);
    }
    /* ...and changing the recorded head to match does not save it, because
     * the next link no longer reproduces. */
    {
        phc_record_t t[16];
        memcpy(t, recs, sizeof(recs));
        t[3].payload_hash[0] ^= 0x01;
        phc_link(t[2].head, &t[3], t[3].head); /* forge this link */
        CHECK(!phc_verify(c.root, t, n, &bad), "re-linking one record is not enough");
        CHECK_EQ(bad, 4);
    }

    /* DELETION: lift a record out of the middle. */
    {
        phc_record_t t[16];
        unsigned m = 0;
        for (unsigned i = 0; i < n; i++) {
            if (i == 2) continue;
            t[m++] = recs[i];
        }
        CHECK(!phc_verify(c.root, t, m, &bad), "a deleted record is caught");
        CHECK_EQ(bad, 2);
    }

    /* TRUNCATION: drop the tail. The remaining prefix still verifies - that
     * is inherent to a hash chain - which is exactly why the head digest must
     * be published somewhere the holder of the file does not control. */
    {
        CHECK(phc_verify(c.root, recs, n - 2, &bad),
              "a truncated prefix verifies on its own");
        CHECK(memcmp(recs[n - 3].head, recs[n - 1].head, PHAROS_SHA256_SIZE) != 0,
              "but its head differs from the published one, which is the tell");
    }

    /* INSERTION: splice a fabricated record in. */
    {
        phc_record_t t[16];
        memcpy(t, recs, sizeof(recs));
        for (unsigned i = n; i > 4; i--) {
            t[i] = t[i - 1];
        }
        memset(&t[4], 0, sizeof(t[4]));
        t[4].seq = 4;
        t[4].t_us = 4500;
        t[4].kind = PHC_KIND_OPERATOR_NOTE;
        pharos_sha256("fabricated", 10, t[4].payload_hash);
        phc_link(t[3].head, &t[4], t[4].head);
        CHECK(!phc_verify(c.root, t, n + 1, &bad), "an inserted record is caught");
    }

    /* REORDER: swap two adjacent records. */
    {
        phc_record_t t[16];
        memcpy(t, recs, sizeof(recs));
        phc_record_t tmp = t[3]; t[3] = t[4]; t[4] = tmp;
        CHECK(!phc_verify(c.root, t, n, &bad), "a reordered chain is caught");
    }

    /* A different root must not verify the same records. */
    {
        phc_chain_t other;
        phc_open(&other, "someone-else", 12, 99);
        CHECK(!phc_verify(other.root, recs, n, &bad), "wrong root does not verify");
        CHECK_EQ(bad, 0);
    }

    /* Committing to a closed chain must fail rather than silently continue. */
    {
        phc_record_t r;
        CHECK(!phc_commit(&c, PHC_KIND_VERDICT, 9000, "late", 4, &r),
              "a closed chain accepts nothing further");
    }

    /* The payload hash is a real commitment: same bytes, same hash. */
    {
        phc_chain_t x, y;
        phc_record_t rx, ry;
        phc_open(&x, "d", 1, 7);
        phc_open(&y, "d", 1, 7);
        phc_commit(&x, PHC_KIND_VERDICT, 100, "payload", 7, &rx);
        phc_commit(&y, PHC_KIND_VERDICT, 100, "payload", 7, &ry);
        CHECK(memcmp(rx.head, ry.head, PHAROS_SHA256_SIZE) == 0, "deterministic");
        phc_commit(&y, PHC_KIND_VERDICT, 100, "payloae", 7, &ry);
        CHECK(memcmp(rx.head, ry.head, PHAROS_SHA256_SIZE) != 0, "one byte changes it");
    }

    for (int k = PHC_KIND_SESSION_OPEN; k <= PHC_KIND_SESSION_CLOSE; k++) {
        CHECK(phc_kind_name((phc_kind_t)k)[0] != '?', "kind %d named", k);
    }
}

/* ----------------------------------------------------------------- karma */

static const uint8_t AP_HONEST[6] = { 0xAC, 0x11, 0x22, 0x00, 0x00, 0x01 };
static const uint8_t AP_ROGUE[6]  = { 0x02, 0x66, 0x6E, 0x00, 0x00, 0x02 };

static void probe_and_answer(pk_engine_t *e, const uint8_t *bssid, const char *ssid,
                             uint64_t t, bool prompt)
{
    const uint8_t len = (uint8_t)strlen(ssid);
    pk_observe_probe(e, ssid, len, t);
    pk_observe_response(e, bssid, ssid, len, -45, 6, prompt ? t + 100000 : t + 5000000);
}


/* A MESH SATELLITE AT THE FRINGE answers probes for the home's two names
 * (its responses arrive) but its beacons never decode. "Answers for names
 * it never announces" is the attack's shape - unless we never heard it
 * announce anything at all. */
static void test_karma_unheard_satellite_is_not_karma(void)
{
    banner("karma: a radio whose beacons never decoded is not 'never announces'");
    pk_engine_t e;
    pk_reset(&e);
    const uint8_t main_ap[6] = { 0x3c, 0x22, 0xfb, 0x00, 0x00, 0x01 };
    const uint8_t sat[6] = { 0x3c, 0x22, 0xfb, 0x00, 0x00, 0xa4 };
    uint64_t t = 1000000ull;
    for (unsigned i = 0; i < 40; i++) {
        pk_observe_beacon(&e, main_ap, "Home", 4, -50, 1, t);
        pk_observe_beacon(&e, main_ap, "Home-Guest", 10, -50, 1, t + 1000);
        t += 500000ull;
    }
    for (unsigned i = 0; i < 6; i++) {
        pk_observe_probe(&e, "Home", 4, t);
        pk_observe_response(&e, sat, "Home", 4, -87, 11, t + 2000);
        pk_observe_probe(&e, "Home-Guest", 10, t + 100000);
        pk_observe_response(&e, sat, "Home-Guest", 10, -87, 11, t + 102000);
        t += 2000000ull;
    }
    pk_context_t hopping = { .dwell_permil = 77, .bus_yield_permil = 1000 };
    pk_verdict_t v;
    pk_evaluate(&e, &hopping, &v);
    CHECK(v.score <= 44, "two real names from an unheard satellite stay BUSY (score %u)",
          v.score);
    CHECK(v.notes & PK_NOTE_UNHEARD, "and it says the radio was never heard announcing");

    /* A responder answering for many names it never announces is still the
     * attack, beacons heard or not. */
    pk_reset(&e);
    const uint8_t bad[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
    static const char *const names[] = { "attwifi", "xfinitywifi", "Starbucks", "Home", "linksys" };
    for (unsigned r = 0; r < 6; r++) {
        for (unsigned k = 0; k < 5; k++) {
            pk_observe_probe(&e, names[k], (uint8_t)strlen(names[k]), t);
            pk_observe_response(&e, bad, names[k], (uint8_t)strlen(names[k]), -60, 6, t + 2000);
            t += 300000ull;
        }
    }
    pk_context_t camped = { .dwell_permil = 1000, .bus_yield_permil = 1000 };
    pk_evaluate(&e, &camped, &v);
    CHECK(v.score > 44, "answering for five names is still the attack (score %u)", v.score);
}

static void test_karma_impostor(void)
{
    banner("karma: answering for a name somebody else announces");

    /* THE STRONGER CLAIM.
     *
     * The other families rest on an ABSENCE - this radio never announced the
     * name it answered for - which is the weakest thing a hopping receiver can
     * assert, because "I never heard it" is also what a receiver that was
     * elsewhere would report.
     *
     * This is a contradiction between two things actually heard: a real access
     * point announcing "HomeNet", and a second radio answering a probe for
     * "HomeNet" while never announcing it. */
    pk_engine_t e;
    pk_reset(&e);

    const uint8_t real[6]  = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55 };
    const uint8_t rogue[6] = { 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF };

    for (unsigned i = 0; i < 30u; i++) {
        pk_observe_beacon(&e, real, "HomeNet", 7, -40, 6, 1000000ull * i);
    }
    pk_observe_probe(&e, "HomeNet", 7, 31000000ull);
    pk_observe_response(&e, rogue, "HomeNet", 7, -55, 6, 31100000ull);

    /* Hopping: the posture in which an absence claim is worth least. */
    pk_context_t hopping = { .dwell_permil = 80, .bus_yield_permil = 1000 };
    pk_verdict_t v;
    pk_evaluate(&e, &hopping, &v);

    CHECK(v.families & PK_FAM_IMPOSTOR, "the contradiction is seen");
    CHECK(v.impostor_ssids >= 1, "and counted (%u)", v.impostor_ssids);
    CHECK(strcmp(v.impostor_name, "HomeNet") == 0, "and named (%s)",
          v.impostor_name);
    CHECK(v.ceiling >= PK_CEILING_CONTRADICTION,
          "a contradiction lifts its own ceiling past hopping (%u)", v.ceiling);

    /* THE NEGATIVE THIS MUST NOT BREAK.
     *
     * A roaming deployment is several radios carrying the SAME network, and
     * every one of them BEACONS it. If sharing a name were enough, this family
     * would accuse every corporate mesh in the world. */
    pk_engine_t ok;
    pk_reset(&ok);
    const uint8_t ap2[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x66 };
    for (unsigned i = 0; i < 30u; i++) {
        pk_observe_beacon(&ok, real, "CorpWiFi", 8, -40, 6, 1000000ull * i);
        pk_observe_beacon(&ok, ap2,  "CorpWiFi", 8, -50, 11, 1000000ull * i);
    }
    pk_observe_probe(&ok, "CorpWiFi", 8, 31000000ull);
    pk_observe_response(&ok, ap2, "CorpWiFi", 8, -50, 11, 31100000ull);

    pk_verdict_t w;
    pk_evaluate(&ok, &hopping, &w);
    CHECK(!(w.families & PK_FAM_IMPOSTOR),
          "a radio that announces the name it answers for is not an impostor");
    CHECK(w.score <= 44, "and a roaming mesh stays out of the alarm band (%u)",
          w.score);
}

/* THE RADIO THIS ENGINE EXISTS TO FIND WAS TURNED AWAY AT THE DOOR.
 *
 * Sixteen rows, and every beaconing access point takes one. Listening for
 * more than a few seconds on an ordinary street filled the table with
 * honest beaconers, and the responder that arrived afterwards was never
 * admitted - so the longer the device listened, the blinder it became. */
static void test_karma_a_full_table_still_admits_an_answerer(void)
{
    banner("karma: a table full of honest beaconers still admits the radio that answers");
    static pk_engine_t e;
    pk_reset(&e);
    uint64_t t = 1000000ull;
    /* Sixteen honest access points, each announcing its own name; the last
     * one heard least. */
    for (unsigned i = 0; i < PK_MAX_RESPONDERS; i++) {
        const uint8_t ap[6] = { 0xAC, 0x22, 0x0B, 0x00, 0x00, (uint8_t)i };
        char nm[16];
        snprintf(nm, sizeof nm, "street-%02u", i);
        const unsigned heard = (i == PK_MAX_RESPONDERS - 1u) ? 1u : 5u;
        for (unsigned k = 0; k < heard; k++) {
            t += 100000;
            pk_observe_beacon(&e, ap, nm, (uint8_t)strlen(nm), -60, 6, t);
        }
    }
    CHECK(e.n_responders == PK_MAX_RESPONDERS, "the table is full of beaconers");
    /* A seventeenth radio that only beacons is still refused. */
    const uint8_t late[6] = { 0xAC, 0x22, 0x0B, 0x00, 0x01, 0x00 };
    pk_observe_beacon(&e, late, "latecomer", 9, -60, 6, t += 100000);
    bool late_in = false;
    for (unsigned i = 0; i < e.n_responders; i++) {
        if (memcmp(e.responders[i].bssid, late, 6) == 0) late_in = true;
    }
    CHECK(!late_in, "a late beaconer does not push anyone out");
    /* Now the trap: a phone asks for six names, one radio answers each. */
    const uint8_t trap[6] = { 0x02, 0x66, 0x6E, 0x00, 0x00, 0x99 };
    static const char *const k_names[6] = { "street-03", "Hilton Honors", "Clinic-Guest",
                                            "Airport Free", "CoffeeHouse", "eduroam" };
    for (unsigned k = 0; k < 18u; k++) {
        const char *nm = k_names[k % 6u];
        t += 40000;
        pk_observe_probe(&e, nm, (uint8_t)strlen(nm), t);
        t += 15000;
        pk_observe_response(&e, trap, nm, (uint8_t)strlen(nm), -40, 6, t);
    }
    pk_context_t camped = { .dwell_permil = 1000, .bus_yield_permil = 1000 };
    pk_verdict_t v;
    pk_evaluate(&e, &camped, &v);
    CHECK(memcmp(v.suspect, trap, 6) == 0, "the answerer was admitted and is the suspect");
    CHECK(v.band == PK_BAND_KARMA_LIKELY, "and it is called (%s %u/%u)",
          pk_band_name(v.band), v.score, v.ceiling);
    CHECK(e.n_responders == PK_MAX_RESPONDERS, "the table did not grow");
    /* What gave way was the beaconer heard least, never one that answers. */
    const uint8_t weakest[6] = { 0xAC, 0x22, 0x0B, 0x00, 0x00,
                                 (uint8_t)(PK_MAX_RESPONDERS - 1u) };
    bool weakest_in = false;
    for (unsigned i = 0; i < e.n_responders; i++) {
        if (memcmp(e.responders[i].bssid, weakest, 6) == 0) weakest_in = true;
    }
    CHECK(!weakest_in, "the least-heard beaconer gave up its row");
    CHECK(v.families & PK_FAM_IMPOSTOR,
          "the name it stole from a street AP is still known to be that AP's");
}

static void test_karma_listening_windows(void)
{
    banner("karma: a listening window closes on the clock, holds for a live case, ends when it is over");
    pk_window_t w;
    memset(&w, 0, sizeof w);
    CHECK(!pk_window_due(&w, 999000000ull, true), "never started: not due");
    const uint64_t t0 = 10000000ull;
    w.start_us = t0;
    CHECK(!pk_window_due(&w, t0 + PK_WINDOW_US - 1u, false), "not before a minute");
    CHECK(pk_window_due(&w, t0 + PK_WINDOW_US, false), "at a minute, nothing found: due");
    CHECK(pk_window_due(&w, t0 + PK_WINDOW_US, true),
          "a finding whose suspect never answered does not hold it");

    /* The suspect answered two seconds ago: the case is still being made. */
    pk_window_answer(&w, 6, t0 + PK_WINDOW_US - 2000000ull);
    CHECK(pk_window_live(&w, t0 + PK_WINDOW_US), "an answer two seconds ago is live");
    CHECK(!pk_window_due(&w, t0 + PK_WINDOW_US, true), "so the window stays open");
    CHECK(pk_window_due(&w, t0 + PK_WINDOW_US, false),
          "but not when there is no finding: honest radios answer all day");
    CHECK(w.answer_channel == 6, "and where it was heard is kept for the camp");

    /* Thirty seconds of silence from the suspect: over, whatever the age. */
    memset(&w, 0, sizeof w);
    w.start_us = t0;
    pk_window_answer(&w, 11, t0 + 1000000ull);
    CHECK(!pk_window_due(&w, t0 + 1000000ull + PK_WINDOW_OVER_US - 1u, true),
          "twenty-nine seconds quiet inside the first minute: not yet");
    CHECK(pk_window_due(&w, t0 + 1000000ull + PK_WINDOW_OVER_US, true),
          "thirty seconds quiet: the case is over and the engine may forget");

    /* Nothing is held for ever. */
    memset(&w, 0, sizeof w);
    w.start_us = t0;
    pk_window_answer(&w, 1, t0 + PK_WINDOW_MAX_US - 1000ull);
    CHECK(pk_window_due(&w, t0 + PK_WINDOW_MAX_US, true), "cut at three minutes regardless");

    /* Worth the radio: one address, two names, both answered promptly. */
    {
        pk_verdict_t v;
        memset(&v, 0, sizeof v);
        CHECK(!pk_worth_camping(&v) && !pk_worth_camping(NULL), "nothing heard: no");
        v.answered_ssids = 1; v.echoed = 1;
        CHECK(!pk_worth_camping(&v), "an access point answering for its own name: no");
        v.answered_ssids = 2; v.echoed = 1;
        CHECK(!pk_worth_camping(&v), "two names but only one prompt answer: no");
        v.answered_ssids = 2; v.echoed = 2;
        CHECK(pk_worth_camping(&v), "one address, two names, both prompt: stand still");
        memset(&v, 0, sizeof v);
        v.score = 45;
        CHECK(pk_worth_camping(&v), "a finding always is");
    }

    pk_window_roll(&w, t0 + PK_WINDOW_MAX_US);
    CHECK(w.start_us == t0 + PK_WINDOW_MAX_US, "a new window starts at the roll");
    CHECK(w.last_answer_us == t0 + PK_WINDOW_MAX_US - 1000ull && w.answer_channel == 1,
          "when and where it last answered survive the boundary");
}

void test_karma(void)
{
    test_karma_a_full_table_still_admits_an_answerer();
    test_karma_listening_windows();
    test_karma_unheard_satellite_is_not_karma();
    test_karma_impostor();
    banner("karma: a radio that answers to any name");
    pk_context_t camped = { .dwell_permil = 1000, .bus_yield_permil = 1000 };
    pk_verdict_t v;
    pk_engine_t e;

    /* Nothing heard at all. */
    pk_reset(&e);
    pk_evaluate(&e, &camped, &v);
    CHECK_EQ(v.band, PK_BAND_NORMAL);
    CHECK(v.notes & PK_NOTE_NO_PROBES, "no probes disclosed");
    CHECK_EQ(v.score, 0);

    /* THE false positive to defeat: a corporate AP carrying four networks. It
     * answers for all of them - and beacons all of them. Must score ~nothing.
     * Each network on an address of its own, which is how such an access
     * point is on the air: this used to put all four names on one address,
     * and one address beaconing four names is what a bait radio does. */
    pk_reset(&e);
    static const char *const carried[] = { "Acme-Staff", "Acme-Guest", "Acme-IoT", "Acme-Voice" };
    uint8_t vap[4][6];
    for (unsigned i = 0; i < 4; i++) {
        memcpy(vap[i], AP_HONEST, 6);
        vap[i][5] = (uint8_t)(AP_HONEST[5] + i);
    }
    for (unsigned round = 0; round < 6; round++) {
        for (unsigned i = 0; i < 4; i++) {
            pk_observe_beacon(&e, vap[i], carried[i], (uint8_t)strlen(carried[i]),
                              -50, 6, 1000000ull * round);
        }
    }
    for (unsigned i = 0; i < 4; i++) {
        probe_and_answer(&e, vap[i], carried[i], 7000000ull + i, true);
    }
    pk_evaluate(&e, &camped, &v);
    CHECK_EQ(v.band, PK_BAND_NORMAL);
    CHECK_EQ(v.unannounced, 0);
    CHECK_EQ(v.answered_ssids, 1); /* per address: each answers for its own */
    CHECK(!(v.notes & PK_NOTE_PARADE), "four names on four addresses is a deployment");
    CHECK(v.score < 20, "a legitimate multi-SSID AP must not alarm (got %u)", v.score);

    /* The attack: a radio that answers for whatever it hears asked for, and
     * announces none of it. */
    pk_reset(&e);
    pk_observe_beacon(&e, AP_HONEST, "Acme-Staff", 10, -50, 6, 1000);
    static const char *const asked[] = {
        "HomeNet_5G", "Starbucks WiFi", "Heathrow_Free", "TheRobinsons", "eduroam"
    };
    for (unsigned i = 0; i < 5; i++) {
        probe_and_answer(&e, AP_ROGUE, asked[i], 2000000ull + i * 200000ull, true);
    }
    pk_evaluate(&e, &camped, &v);
    CHECK_EQ(v.band, PK_BAND_KARMA_LIKELY);
    CHECK(memcmp(v.suspect, AP_ROGUE, 6) == 0, "the rogue is identified");
    CHECK_EQ(v.unannounced, 5);
    CHECK(v.families & PK_FAM_ABSENCE, "absence family");
    CHECK(v.families & PK_FAM_BREADTH, "breadth family");
    CHECK(v.families & PK_FAM_ECHO, "echo family");
    CHECK(v.notes & PK_NOTE_LOCAL_MAC, "software address noted");
    CHECK(v.score <= v.ceiling, "within ceiling");

    /* Same traffic, hopping receiver: "it never beaconed that" is exactly the
     * claim a hopping receiver is least entitled to make, so it must not alarm. */
    pk_context_t hopping = { .dwell_permil = 71, .bus_yield_permil = 1000 };
    pk_verdict_t vh;
    pk_evaluate(&e, &hopping, &vh);
    CHECK(vh.band < PK_BAND_KARMA_LIKELY,
          "hopping cannot raise a karma alarm (got %s)", pk_band_name(vh.band));
    CHECK(vh.notes & PK_NOTE_THIN_DWELL, "thin dwell disclosed");
    CHECK(vh.score < v.score, "camping earns more on identical traffic");
    CHECK(pk_ceiling(&hopping) < pk_ceiling(&camped), "ceiling follows dwell");
    CHECK(pk_ceiling(&camped) < 100, "nothing here is certain");

    /* Breadth without absence: a radio answering for two names it *does*
     * beacon is a normal small deployment, not an attack. */
    pk_reset(&e);
    pk_observe_beacon(&e, AP_HONEST, "Net-A", 5, -50, 6, 1000);
    pk_observe_beacon(&e, AP_HONEST, "Net-B", 5, -50, 6, 2000);
    probe_and_answer(&e, AP_HONEST, "Net-A", 3000000, true);
    probe_and_answer(&e, AP_HONEST, "Net-B", 3100000, true);
    pk_evaluate(&e, &camped, &v);
    CHECK(!(v.families & PK_FAM_ABSENCE), "no absence when everything is announced");
    CHECK(v.score <= 44, "without the absence family it cannot pass MIXED");

    /* A slow answer is not an echo: corroboration must be time-bounded. */
    pk_reset(&e);
    for (unsigned i = 0; i < 5; i++) {
        probe_and_answer(&e, AP_ROGUE, asked[i], 2000000ull + i * 200000ull, false);
    }
    pk_evaluate(&e, &camped, &v);
    CHECK_EQ(v.echoed, 0);
    CHECK(!(v.families & PK_FAM_ECHO), "a late answer does not count as an echo");

    /* Wildcard probes name nothing and must not be treated as an ask. */
    pk_reset(&e);
    pk_observe_probe(&e, NULL, 0, 1000);
    pk_observe_probe(&e, "", 0, 2000);
    pk_observe_response(&e, AP_ROGUE, "Anything", 8, -40, 6, 1100);
    pk_evaluate(&e, &camped, &v);
    CHECK_EQ(v.echoed, 0);
    CHECK_EQ(e.probes_seen, 2);

    /* Table limits are graceful. */
    pk_reset(&e);
    for (unsigned i = 0; i < PK_MAX_SSIDS + 6; i++) {
        char name[24];
        snprintf(name, sizeof(name), "net-%02u", i);
        probe_and_answer(&e, AP_ROGUE, name, 1000000ull + i * 10000ull, true);
    }
    pk_evaluate(&e, &camped, &v);
    CHECK(e.responders[0].overflow, "overflow recorded, not silently dropped");
    CHECK(v.notes & PK_NOTE_TABLE_FULL, "overflow surfaced in the verdict");
    CHECK_EQ(v.band, PK_BAND_KARMA_LIKELY);

    /* Vocabulary. */
    for (int b = PK_BAND_NORMAL; b <= PK_BAND_KARMA_LIKELY; b++) {
        const char *nm = pk_band_name((pk_band_t)b);
        const char *ad = pk_band_advice((pk_band_t)b);
        CHECK(nm && *nm && ad && *ad, "band %d described", b);
        CHECK_BAND_WORD(nm);
        CHECK(strstr(ad, " is safe") == NULL, "advice never says safe");
    }
}

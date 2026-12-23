/* Pharos host tests, part three: probe-request privacy and the power planner. */
#include <string.h>

#include "pharos_event.h"
#include "pharos_power.h"
#include "pharos_probe.h"
#include "test_support.h"

/* ----------------------------------------------------------------- probe */



static pp_probe_t mk_probe(const uint8_t *addr, const char *ssid, uint16_t seq,
                           uint32_t fp, uint64_t t_us)
{
    pp_probe_t p;
    memset(&p, 0, sizeof(p));
    memcpy(p.addr, addr, 6);
    if (ssid) {
        p.ssid_len = (uint8_t)strlen(ssid);
        memcpy(p.ssid, ssid, p.ssid_len);
    }
    p.seq = seq;
    p.fingerprint = fp;
    p.rssi = -55;
    p.t_us = t_us;
    return p;
}

static void feed(pp_engine_t *e, const uint8_t *addr, const char *const *ssids,
                 uint16_t *seq, uint32_t fp)
{
    for (unsigned i = 0; ssids[i]; i++) {
        /* Read the sequence number once, then advance it: reading *seq twice
         * in one expression (once bumped, once for the timestamp) is a
         * sequence-point UB that gcc rightly rejects even though clang allows
         * it. Separate statements, defined behaviour. */
        const uint16_t s = (*seq)++;
        pp_probe_t p = mk_probe(addr, ssids[i], s, fp, 1000000ull * s);
        pp_observe(e, &p);
    }
}

/* TWO STRANGERS MUST NOT BECOME ONE PERSON.
 *
 * The link search took the FIRST candidate it met and stopped, so when two
 * tracked devices both matched, the order the array happened to be filled in
 * - arrival order, and arbitrary - decided which person the new address was
 * joined to.
 *
 * The evidence is coarser than it looks: a fingerprint is shared by every
 * phone of a given chipset, and the sequence test accepts a wide window. Two
 * strangers in one room match more often than the strength of that evidence
 * suggests.
 *
 * A false link asserts that two people are one person. This lens' own header
 * calls that "a worse error than missing a link and exactly the claim this
 * lens exists to make carefully", and the sibling engine pharos_attrib
 * already implements the rule: six equally good answers are the same as
 * none. */
void test_probe_an_ambiguous_match_links_nobody(void)
{
    banner("probe: a new address matching two devices is linked to neither");

    const uint32_t FP = 0xB43Cu; /* one chipset, as every phone of it shares */

    pp_engine_t e;
    pp_reset(&e);

    /* Device A speaks, then device B. B's counter starts BELOW A's last, so
     * the two are correctly kept apart to begin with. */
    static const uint8_t A[6] = { 0x02, 0xAA, 0xAA, 0xAA, 0xAA, 0x01 };
    static const uint8_t B[6] = { 0x06, 0xBB, 0xBB, 0xBB, 0xBB, 0x02 };
    for (unsigned i = 0; i < 4u; i++) {
        pp_probe_t p = mk_probe(A, "NHS Guest", (uint16_t)(150 + i), FP,
                                1000000ull + 100000ull * i);
        pp_observe(&e, &p);
    }
    for (unsigned i = 0; i < 4u; i++) {
        pp_probe_t p = mk_probe(B, "The Robinsons 5GHz", (uint16_t)(120 + i),
                                FP, 2000000ull + 100000ull * i);
        pp_observe(&e, &p);
    }
    CHECK_EQ(e.n_devices, 2);

    /* Now a third address whose counter carries on from BOTH of them, well
     * inside the link window. Two equally good answers. */
    {
        static const uint8_t C[6] = { 0x0a, 0xCC, 0xCC, 0xCC, 0xCC, 0x03 };
        pp_probe_t p = mk_probe(C, "The Robinsons 5GHz", 160, FP, 2400000ull);
        pp_observe(&e, &p);
    }

    CHECK_EQ(e.n_devices, 3);
    CHECK(e.ambiguous_links >= 1u,
          "the refusal to link is counted, not silent (%u)",
          e.ambiguous_links);
    for (unsigned i = 0; i < e.n_devices; i++) {
        CHECK(e.devices[i].identities <= 1u,
              "device %u was credited with %u identities from an ambiguous "
              "match", i, e.devices[i].identities);
    }

    /* AND AN UNAMBIGUOUS LINK IS STILL MADE. Defeating randomisation when the
     * evidence really does point at one device is the entire purpose of this
     * lens - the fix must not simply make it stop answering. */
    {
        pp_engine_t u;
        pp_reset(&u);
        static const uint8_t D[6] = { 0x02, 0xDD, 0xDD, 0xDD, 0xDD, 0x04 };
        static const uint8_t D2[6] = { 0x06, 0xEE, 0xEE, 0xEE, 0xEE, 0x05 };
        for (unsigned i = 0; i < 4u; i++) {
            pp_probe_t p = mk_probe(D, "Acme Corp Internal",
                                    (uint16_t)(200 + i), FP,
                                    1000000ull + 100000ull * i);
            pp_observe(&u, &p);
        }
        pp_probe_t p = mk_probe(D2, "Acme Corp Internal", 206, FP, 1500000ull);
        pp_observe(&u, &p);

        CHECK_EQ(u.n_devices, 1);
        CHECK(u.devices[0].identities >= 2u,
              "one device wearing a second address is still linked (%u)",
              u.devices[0].identities);
        CHECK_EQ(u.ambiguous_links, 0);
    }
}


void test_probe_classify(void)
{
    banner("probe: what a network name gives away");

    CHECK_EQ(pp_classify("Starbucks WiFi", 14), PP_PLACE_RETAIL);
    CHECK_EQ(pp_classify("eduroam", 7), PP_PLACE_EDUCATION);
    CHECK_EQ(pp_classify("Premier Inn Guest", 17), PP_PLACE_HOSPITALITY);
    CHECK_EQ(pp_classify("Heathrow Airport WiFi", 21), PP_PLACE_TRANSIT);
    CHECK_EQ(pp_classify("BTWiFi-with-FON", 15), PP_PLACE_TELECOM);
    CHECK_EQ(pp_classify("Tesla Model 3", 13), PP_PLACE_VEHICLE);
    CHECK_EQ(pp_classify("BTHub6-K9WQ", 11), PP_PLACE_HOME);
    CHECK_EQ(pp_classify("Guest", 5), PP_PLACE_GENERIC);
    CHECK_EQ(pp_classify("", 0), PP_PLACE_UNKNOWN);
    CHECK_EQ(pp_classify("kZq7", 4), PP_PLACE_UNKNOWN);

    /* Case insensitivity, because SSIDs are typed by humans. */
    CHECK_EQ(pp_classify("STARBUCKS", 9), PP_PLACE_RETAIL);
    CHECK_EQ(pp_classify("eduROAM", 7), PP_PLACE_EDUCATION);

    /* When a name matches two tables, the honest answer is the one that
     * narrows a person down the most. */
    CHECK_EQ(pp_classify("NHS Guest WiFi", 14), PP_PLACE_HEALTHCARE);
    CHECK_EQ(pp_classify("Acme Corp Guest", 15), PP_PLACE_WORKPLACE);

    /* Weights must be ordered by how revealing a place is. */
    CHECK(PP_PLACE_HEALTHCARE > PP_PLACE_RETAIL, "healthcare outranks a cafe");
    CHECK(PP_PLACE_HOME > PP_PLACE_TRANSIT, "a home outranks an airport");

    /* No read past a short buffer when the needle is longer than the name. */
    CHECK_EQ(pp_classify("a", 1), PP_PLACE_UNKNOWN);
    CHECK_EQ(pp_classify("Starbucks", 4), PP_PLACE_UNKNOWN); /* only "Star" visible */
}

void test_probe_link_needs_recency(void)
{
    banner("probe: a link across a long gap is a coincidence, not a rotation");

    /* THE FALSE LINK.
     *
     * The de-randomisation test was a fingerprint match plus a sequence
     * counter landing within 64 of where the old address stopped - with no
     * bound on WHEN. A 12-bit counter has 4096 values, so an unrelated device
     * lands in that window 1.6% of the time by chance alone.
     *
     * And the physics runs the other way too: a device that last probed ten
     * minutes ago has been counting all the while, so its counter is now
     * thousands of steps on. A near-match after that gap cannot be the same
     * device continuing.
     *
     * A false link asserts that two people are one person, which is a worse
     * error than missing a link. */
    const uint8_t a[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
    const uint8_t b[6] = { 0x06, 0x99, 0x88, 0x77, 0x66, 0x55 };
    const uint32_t fp = 0xABCDEF01u;

    pp_engine_t e;
    pp_reset(&e);
    pp_probe_t p1 = mk_probe(a, "Cafe", 100, fp, 1000000ull);
    pp_observe(&e, &p1);

    /* Ten minutes later, a new address whose counter happens to land close. */
    pp_probe_t late = mk_probe(b, "Cafe", 140, fp,
                               1000000ull + 600ull * 1000000ull);
    pp_observe(&e, &late);
    CHECK(e.n_devices == 2,
          "a ten-minute gap is two devices, not one rotating (%u)",
          e.n_devices);

    /* THE REAL ROTATION, which must still be caught. */
    pp_engine_t r;
    pp_reset(&r);
    pp_probe_t q1 = mk_probe(a, "Cafe", 100, fp, 1000000ull);
    pp_observe(&r, &q1);
    pp_probe_t q2 = mk_probe(b, "Cafe", 140, fp, 1000000ull + 3000000ull);
    pp_observe(&r, &q2);

    CHECK(r.n_devices == 1, "a fast rotation is still linked (%u)", r.n_devices);
    CHECK(r.devices[0].identities == 2, "and both addresses counted (%u)",
          r.devices[0].identities);
}

static int probe_find(const pp_engine_t *e, const uint8_t addr[6])
{
    for (unsigned i = 0; i < e->n_devices; i++) {
        if (e->devices[i].in_use && memcmp(e->devices[i].addr, addr, 6) == 0) {
            return (int)i;
        }
    }
    return -1;
}

/* THE TABLE FROZE AT THE FIRST THIRTY-TWO ADDRESSES, reproduced 2026-12-22.
 * Every phone that asks for nothing by name is a row too, and a street has
 * more than thirty-two of them: after that pp_observe() answered -1 for
 * the rest of the session, and the one device naming where its owner works
 * was never seen at all. */
static void test_probe_fix_a_full_table_still_listens(void)
{
    banner("probe: a full table makes way for the device that names something");
    const uint64_t S = 1000000ull;
    const uint8_t L[6] = { 0x02, 0xAA, 0xBB, 0xCC, 0xDD, 0x01 };
    pp_engine_t e;
    pp_reset(&e);
    /* Thirty-two phones asking for nothing by name, each heard once. */
    for (unsigned i = 0; i < PP_MAX_DEVICES; i++) {
        const uint8_t a[6] = { 0x02, 0x10, 0x20, 0x30, 0x40, (uint8_t)i };
        pp_probe_t p = mk_probe(a, NULL, (uint16_t)(100 + i * 50), 0x1000u + i, (1 + i) * S);
        (void)pp_observe(&e, &p);
    }
    int idx = -1;
    for (unsigned k = 0; k < 5; k++) {
        pp_probe_t p = mk_probe(L, "Acme Corp Internal", (uint16_t)(900 + k), 0xBEEFu,
                                (100 + k) * S);
        idx = pp_observe(&e, &p);
    }
    CHECK(idx >= 0 && probe_find(&e, L) == idx,
          "the thirty-third device, naming a network, was turned away (%d)", idx);
    if (idx >= 0) {
        const pp_device_t *d = &e.devices[idx];
        pp_verdict_t v;
        pp_grade_device(d, &v);
        CHECK(d->probes == 5 && d->n_networks == 1 && d->identities == 1 && d->wildcards == 0 &&
                  v.networks == 1 && v.grade != PP_GRADE_UNGRADED,
              "and it is held as itself, with nothing left over from the row it took: "
              "%u probes, %u names, %u identities, %u wildcards",
              (unsigned)d->probes, (unsigned)d->n_networks, (unsigned)d->identities,
              (unsigned)d->wildcards);
    }
    const uint8_t first[6] = { 0x02, 0x10, 0x20, 0x30, 0x40, 0 };
    const uint8_t last[6] = { 0x02, 0x10, 0x20, 0x30, 0x40, PP_MAX_DEVICES - 1 };
    CHECK(e.n_devices == PP_MAX_DEVICES && e.displaced == 1 && probe_find(&e, first) < 0 &&
              probe_find(&e, last) >= 0,
          "the one longest unheard made way, and only that one (%u held, %u displaced)",
          e.n_devices, (unsigned)e.displaced);

    /* THE TWINS. Forty more phones that name nothing take each other's
     * places and never the place of the one that named something. */
    for (unsigned i = 0; i < 40; i++) {
        const uint8_t a[6] = { 0x02, 0x11, 0x21, 0x31, 0x41, (uint8_t)i };
        pp_probe_t p = mk_probe(a, NULL, (uint16_t)(100 + i * 50), 0x2000u + i, (200 + i) * S);
        CHECK(pp_observe(&e, &p) >= 0, "a newcomer was refused while silent rows remained");
    }
    CHECK(probe_find(&e, L) >= 0 && e.devices[probe_find(&e, L)].n_networks == 1,
          "forty silent newcomers pushed out the device that named a network");
    CHECK(e.refused == 0, "and none of them was refused (%u)", (unsigned)e.refused);

    /* A table of thirty-two that have all named something: one that names
     * nothing does not get a row, and the engine says it turned it away... */
    pp_reset(&e);
    for (unsigned i = 0; i < PP_MAX_DEVICES; i++) {
        const uint8_t a[6] = { 0x02, 0x12, 0x22, 0x32, 0x42, (uint8_t)i };
        pp_probe_t p = mk_probe(a, "Cafe", (uint16_t)(100 + i * 50), 0x3000u + i, (1 + i) * S);
        (void)pp_observe(&e, &p);
    }
    {
        const uint8_t q[6] = { 0x02, 0x13, 0x23, 0x33, 0x43, 0x01 };
        pp_probe_t p = mk_probe(q, NULL, 7, 0x4000u, 100 * S);
        CHECK(pp_observe(&e, &p) < 0 && e.refused == 1 && e.displaced == 0,
              "a silent newcomer took a row from one that named something");
    }
    /* ...and one that does name something takes the longest unheard. */
    {
        const uint8_t a0[6] = { 0x02, 0x12, 0x22, 0x32, 0x42, 0 };
        const uint8_t a1[6] = { 0x02, 0x12, 0x22, 0x32, 0x42, 1 };
        pp_probe_t p = mk_probe(L, "Acme Corp Internal", 900, 0xBEEFu, 101 * S);
        CHECK(pp_observe(&e, &p) >= 0 && probe_find(&e, a0) < 0 && probe_find(&e, a1) >= 0 &&
                  e.displaced == 1,
              "a newcomer naming a network did not take the longest unheard row");
    }
}

void test_probe_grading(void)
{
    test_probe_fix_a_full_table_still_listens();
    banner("probe: grading a device's exposure");
    pp_engine_t e;
    pp_verdict_t v;
    uint16_t seq;

    /* A quiet device: wildcard probes only. The only route to an A+. */
    pp_reset(&e);
    const uint8_t quiet[6] = { 0x9A, 0x11, 0x22, 0x33, 0x44, 0x55 }; /* LA bit set */
    seq = 100;
    for (unsigned i = 0; i < 8; i++) {
        pp_probe_t p = mk_probe(quiet, NULL, seq++, 0xAAAA1111u, 1000000ull * i);
        pp_observe(&e, &p);
    }
    pp_grade_device(&e.devices[0], &v);
    CHECK_EQ(v.grade, PP_GRADE_A_PLUS);
    CHECK_EQ(v.networks, 0);
    CHECK_EQ(v.exposure, 0);
    CHECK_EQ(e.wildcards_seen, 8);

    /* Silence is not a grade if we barely listened. */
    pp_reset(&e);
    pp_probe_t one = mk_probe(quiet, NULL, 1, 0xAAAA1111u, 0);
    pp_observe(&e, &one);
    pp_grade_device(&e.devices[0], &v);
    CHECK_EQ(v.grade, PP_GRADE_UNGRADED);
    CHECK(v.notes & PP_NOTE_THIN, "thin observation disclosed");

    /* THE GATE IS AT FOUR, AND THREE IS THE SIDE THAT MATTERS.
     *
     * The honesty gate is the only thing stopping a device that happened to
     * be in range for three frames from being handed "this is what good
     * looks like". One probe tested above is far from the boundary; the
     * off-by-one that moves the gate to three survives it. Three wildcard
     * probes must still be a refusal, not an A+. */
    pp_reset(&e);
    seq = 50;
    for (unsigned i = 0; i < 3u; i++) {
        pp_probe_t thin = mk_probe(quiet, NULL, seq++, 0xAAAA1111u, 1000000ull * i);
        pp_observe(&e, &thin);
    }
    CHECK_EQ(e.devices[0].probes, 3);
    pp_grade_device(&e.devices[0], &v);
    CHECK(v.grade == PP_GRADE_UNGRADED,
          "three probes is not a grade (got %s)", pp_grade_name(v.grade));
    CHECK(v.notes & PP_NOTE_THIN, "three probes must still disclose THIN");
    CHECK(strstr(v.headline, "Too few probes") != NULL,
          "headline must decline, not praise: %s", v.headline);
    CHECK(strstr(pp_grade_advice(&v), "Stay in range longer") != NULL,
          "advice must ask for more evidence: %s", pp_grade_advice(&v));

    /* And the other side of the same gate: four is where judging starts. */
    pp_reset(&e);
    seq = 60;
    for (unsigned i = 0; i < 4u; i++) {
        pp_probe_t ok = mk_probe(quiet, NULL, seq++, 0xAAAA1111u, 1000000ull * i);
        pp_observe(&e, &ok);
    }
    pp_grade_device(&e.devices[0], &v);
    CHECK_EQ(v.grade, PP_GRADE_A_PLUS);
    CHECK(!(v.notes & PP_NOTE_THIN), "four probes is enough to stop hedging");

    /* Volume of harmless names is not the same as exposure. */
    pp_reset(&e);
    seq = 200;
    static const char *const harmless[] = {
        "Starbucks WiFi", "Costa Free WiFi", "BTWiFi-with-FON", "Guest", NULL
    };
    feed(&e, quiet, harmless, &seq, 0xAAAA1111u);
    pp_grade_device(&e.devices[0], &v);
    CHECK_EQ(v.networks, 4);
    CHECK(v.grade <= PP_GRADE_B, "four coffee shops is not a bad grade (got %s)",
          pp_grade_name(v.grade));

    /* Specificity is. Three names, and the room now knows where this person
     * works, sleeps and was treated. */
    pp_reset(&e);
    seq = 300;
    static const char *const revealing[] = {
        "NHS Guest", "Acme Corp Internal", "The Robinsons 5GHz", "Marriott_GUEST", NULL
    };
    feed(&e, quiet, revealing, &seq, 0xBBBB2222u);
    pp_grade_device(&e.devices[0], &v);
    CHECK_EQ(v.narrowest, PP_PLACE_HEALTHCARE);
    CHECK(v.grade >= PP_GRADE_C, "revealing names must grade badly (got %s, exposure %u)",
          pp_grade_name(v.grade), v.exposure);
    CHECK(strstr(v.headline, "identifies its owner") != NULL, "headline: %s", v.headline);
    CHECK(strstr(pp_grade_advice(&v), "Forget") != NULL, "advice is actionable");

    /* Randomisation defeated: a new address, the same chipset fingerprint,
     * and a sequence counter that carried straight on. */
    pp_reset(&e);
    const uint8_t first[6]  = { 0x9A, 0x01, 0x02, 0x03, 0x04, 0x05 };
    const uint8_t second[6] = { 0x9E, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE };
    seq = 400;
    static const char *const some[] = { "Starbucks WiFi", "Guest", NULL };
    feed(&e, first, some, &seq, 0xC0FFEEu);
    seq += 3; /* a few frames we did not hear */
    static const char *const more[] = { "Costa Free WiFi", "eduroam", NULL };
    feed(&e, second, more, &seq, 0xC0FFEEu);

    CHECK_EQ(e.n_devices, 1);
    pp_grade_device(&e.devices[0], &v);
    CHECK_EQ(v.identities, 2);
    CHECK(v.notes & PP_NOTE_RELINKED, "the address change was followed through");
    CHECK_EQ(v.networks, 4);
    CHECK(strstr(pp_grade_advice(&v), "names are the leak") != NULL,
          "advice explains that forgetting networks is the real fix");

    /* A different chipset must not be folded in, however close the sequence. */
    pp_reset(&e);
    seq = 500;
    feed(&e, first, some, &seq, 0x11111111u);
    feed(&e, second, more, &seq, 0x22222222u);
    CHECK_EQ(e.n_devices, 2);

    /* Nor a matching fingerprint whose counter went nowhere near. */
    pp_reset(&e);
    seq = 600;
    feed(&e, first, some, &seq, 0x33333333u);
    seq = 3000;
    feed(&e, second, more, &seq, 0x33333333u);
    CHECK_EQ(e.n_devices, 2);

    /* A device that never randomises cannot grade above D, however little it
     * says: the names are optional, the address is not. */
    pp_reset(&e);
    const uint8_t fixed[6] = { 0x3C, 0x22, 0xFB, 0x01, 0x02, 0x03 }; /* no LA bit */
    seq = 700;
    static const char *const trivial[] = { "Guest", "Starbucks WiFi", NULL };
    feed(&e, fixed, trivial, &seq, 0xD00Du);
    pp_probe_t pad1 = mk_probe(fixed, NULL, seq++, 0xD00Du, 9000000ull);
    pp_probe_t pad2 = mk_probe(fixed, NULL, seq++, 0xD00Du, 9100000ull);
    pp_observe(&e, &pad1);
    pp_observe(&e, &pad2);
    pp_grade_device(&e.devices[0], &v);
    CHECK(v.notes & PP_NOTE_NO_RANDOM, "fixed address disclosed");
    CHECK(v.grade >= PP_GRADE_D, "a fixed address caps the grade (got %s)",
          pp_grade_name(v.grade));
    CHECK(strstr(pp_grade_advice(&v), "randomised") != NULL, "advice names the setting");

    /* Table limits are hit gracefully, never overrun. */
    pp_reset(&e);
    for (unsigned i = 0; i < PP_MAX_DEVICES + 8; i++) {
        uint8_t a[6] = { 0x9A, 0x00, 0x00, 0x00, (uint8_t)(i >> 8), (uint8_t)i };
        pp_probe_t p = mk_probe(a, "Guest", (uint16_t)(i * 7), 0x1000u + i, i * 1000ull);
        pp_observe(&e, &p);
    }
    CHECK_EQ(e.n_devices, PP_MAX_DEVICES);
    CHECK_EQ(e.probes_seen, PP_MAX_DEVICES + 8);

    pp_reset(&e);
    seq = 800;
    for (unsigned i = 0; i < PP_MAX_NETWORKS + 10; i++) {
        char name[16];
        snprintf(name, sizeof(name), "net-%02u", i);
        pp_probe_t p = mk_probe(quiet, name, seq++, 0x4444u, i * 1000ull);
        pp_observe(&e, &p);
    }
    CHECK_EQ(e.devices[0].n_networks, PP_MAX_NETWORKS);


    /* A+ IS A CLAIM OF SILENCE, AND ONLY SILENCE EARNS IT.
     *
     * The A+ arm of grade_of() is dead as written - the silent path returns
     * before it, so every exposure that reaches the ladder is at least 1 -
     * which means a one-off there is invisible to a test that only checks
     * the good cases. PP_PLACE_GENERIC weighs exactly 1, so widening that
     * arm by one hands "silent: passive scanning only" to a device whose
     * own verdict records networks=1, narrowest=generic and
     * PP_NOTE_DIRECTED. "Guest" is the commonest SSID in the world. */
    pp_reset(&e);
    seq = 900;
    for (unsigned i = 0; i < 6; i++) {
        pp_probe_t g = mk_probe(quiet, "Guest", seq++, 0xAAAA1111u,
                                1000000ull * i);
        pp_observe(&e, &g);
    }
    pp_grade_device(&e.devices[0], &v);
    CHECK_EQ(v.networks, 1);
    CHECK_EQ(v.exposure, 1);
    CHECK(v.notes & PP_NOTE_DIRECTED, "a named probe is disclosed as directed");
    CHECK(v.grade == PP_GRADE_A,
          "one generic name is an A, not an A+ (got %s, exposure %u)",
          pp_grade_name(v.grade), v.exposure);

    /* The same rule stated once over every kind the table can classify: no
     * verdict may pair an A+ with a network it admits to having named. */
    static const char *const named_kinds[] = {
        "Guest", "Public", "Hotspot", "Internet", "free wifi", "wireless",
        "Default", "WiFi", "Costa", "btwifi", "amtrak", "hotel", "campus",
        "tesla", "Acme Corp", "nhs", "bthub", "zzqq", NULL
    };
    for (unsigned i = 0; named_kinds[i]; i++) {
        pp_reset(&e);
        seq = (uint16_t)(1000 + i * 16);
        for (unsigned k = 0; k < 6; k++) {
            pp_probe_t p = mk_probe(quiet, named_kinds[i], seq++,
                                    0xAAAA1111u, 1000000ull * k);
            pp_observe(&e, &p);
        }
        pp_grade_device(&e.devices[0], &v);
        CHECK(v.grade != PP_GRADE_A_PLUS,
              "\"%s\" was named, so A+ is unearned (exposure %u, networks %u)",
              named_kinds[i], v.exposure, v.networks);
    }

    /* Vocabulary. */
    for (int g = PP_GRADE_UNGRADED; g <= PP_GRADE_F; g++) {
        const char *nm = pp_grade_name((pp_grade_t)g);
        CHECK(nm && *nm, "grade %d named", g);
    }
    for (int p = PP_PLACE_UNKNOWN; p < PP_PLACE_COUNT; p++) {
        const char *nm = pp_place_name((pp_place_t)p);
        CHECK(nm && *nm, "place %d named", p);
    }
}

/* ----------------------------------------------------------------- power */

void test_power(void)
{
    banner("power: predicting runtime before you launch");
    pwr_battery_t b = { .capacity_mah = 500, .soc_pct = 100, .mv = 4100,
                        .charging = false, .present = true };
    pwr_plan_t p;

    pwr_plan(&b, 135, PWR_SCREEN_ACTIVE, &p);
    CHECK_EQ(p.draw_ma, PWR_BASE_MA + 135 + PWR_SCREEN_ACTIVE_MA);
    CHECK(p.minutes > 0 && p.minutes < 300, "plausible active runtime: %u min", p.minutes);
    CHECK(p.estimated, "flagged as an estimate until the baseline is measured");
    CHECK(!p.insufficient, "a full pack is sufficient");

    /* Turning the screen off must always buy time, never cost it. */
    uint32_t prev = 0;
    const pwr_screen_t order[] = { PWR_SCREEN_ACTIVE, PWR_SCREEN_DIM, PWR_SCREEN_OFF };
    for (unsigned i = 0; i < 3; i++) {
        pwr_plan(&b, 135, order[i], &p);
        CHECK(p.minutes >= prev, "dimming never shortens runtime");
        prev = p.minutes;
    }

    /* Runtime falls with state of charge, monotonically. */
    prev = 0xFFFFFFFFu;
    for (int soc = 100; soc >= 0; soc -= 10) {
        b.soc_pct = (uint8_t)soc;
        pwr_plan(&b, 130, PWR_SCREEN_DIM, &p);
        CHECK(p.minutes <= prev, "runtime falls with charge at %d%%", soc);
        prev = p.minutes;
    }
    CHECK(p.insufficient, "an empty pack is reported insufficient");

    /* The prediction is deliberately pessimistic: never above nameplate. */
    b.soc_pct = 100;
    pwr_plan(&b, 0, PWR_SCREEN_OFF, &p);
    const uint32_t nameplate = ((uint32_t)b.capacity_mah * 60u) / PWR_BASE_MA;
    CHECK(p.minutes < nameplate, "estimate stays under the datasheet figure");

    /* No battery, or a nonsense pack, must not divide by zero. */
    pwr_battery_t none = { 0, 0, 0, false, false, false, false };
    pwr_plan(&none, 130, PWR_SCREEN_ACTIVE, &p);
    CHECK(p.insufficient, "absent battery reported");
    CHECK_EQ(p.minutes, 0);
    pwr_plan(NULL, 130, PWR_SCREEN_ACTIVE, &p);
    CHECK(p.insufficient, "null battery handled");

    /* Screen selection gives the brightest mode that still reaches a target. */
    b.capacity_mah = 500;
    b.soc_pct = 100;
    CHECK_EQ(pwr_best_screen(&b, 130, 30), PWR_SCREEN_ACTIVE);
    CHECK_EQ(pwr_best_screen(&b, 130, 8 * 60), PWR_SCREEN_OFF);
    CHECK_EQ(pwr_best_screen(&b, 130, 1000000), PWR_SCREEN_OFF);

    /* Formatting. */
    char buf[16];
    CHECK(strcmp(pwr_format(0, buf, sizeof(buf)), "00m") == 0, "%s", buf);
    CHECK(strcmp(pwr_format(9, buf, sizeof(buf)), "09m") == 0, "%s", buf);
    CHECK(strcmp(pwr_format(60, buf, sizeof(buf)), "1h 00m") == 0, "%s", buf);
    CHECK(strcmp(pwr_format(260, buf, sizeof(buf)), "4h 20m") == 0, "%s", buf);
    CHECK(strcmp(pwr_format(60 * 100 + 5, buf, sizeof(buf)), "100h 05m") == 0, "%s", buf);
    /* A short buffer truncates safely rather than overrunning. */
    char tiny[4];
    pwr_format(260, tiny, sizeof(tiny));
    CHECK(strlen(tiny) < sizeof(tiny), "truncated within the buffer: '%s'", tiny);
    CHECK(pwr_format(1, NULL, 0) == NULL, "null buffer handled");

    banner("power: a gauge the pack voltage contradicts is not evidence");
    {
        /* The curve itself: monotonic, clamped, and linear between. */
        CHECK(pwr_soc_from_mv(3300) == 0, "3.30 V is the empty end");
        CHECK(pwr_soc_from_mv(4200) == 100, "4.20 V is the full end");
        CHECK(pwr_soc_from_mv(3000) == 0, "below empty must clamp, not wrap");
        CHECK(pwr_soc_from_mv(4500) == 100, "above full must clamp");
        CHECK(pwr_soc_from_mv(3750) == 50, "the midpoint is 50%%, got %u",
              (unsigned)pwr_soc_from_mv(3750));
        for (uint16_t mv = 3300; mv < 4200; mv += 25) {
            CHECK(pwr_soc_from_mv(mv) <= pwr_soc_from_mv((uint16_t)(mv + 25)),
                  "the curve went backwards at %u mV", (unsigned)mv);
        }

        /* THE READING THAT STARTED THIS, measured on the device: the gauge
         * said 9% while the pack sat at 3.62 V, which the curve puts near 35.
         * A 26-point gap is the coulomb counter having restarted at zero after
         * a reset, not a battery about to die - and the row drew it in alarm
         * red. */
        CHECK(pwr_soc_is_approx(9, 3620),
              "9%% at 3.62 V must be flagged; the curve says %u",
              (unsigned)pwr_soc_from_mv(3620));
        /* The 0% that a charging pack reported straight after a reflash,
         * twenty minutes after the same pack read 43%. */
        CHECK(pwr_soc_is_approx(0, 3620), "0%% at 3.62 V must be flagged");

        /* A gauge that agrees with the pack is left alone. The bound is wide
         * on purpose: charging lifts the curve and load drops it, and neither
         * of those is a broken gauge. */
        CHECK(!pwr_soc_is_approx(35, 3620), "an agreeing gauge must not be flagged");
        CHECK(!pwr_soc_is_approx(50, 3750), "an exact agreement must not be flagged");
        CHECK(!pwr_soc_is_approx(30, 3750), "a 20-point gap is still within tolerance");
        CHECK(pwr_soc_is_approx(70, 3400), "70%% on a nearly flat pack must be flagged");

        /* No voltage is no second opinion. Doubt has to be earned. */
        CHECK(!pwr_soc_is_approx(0, 0), "without a voltage there is nothing to contradict");
        CHECK(!pwr_soc_is_approx(100, 0), "without a voltage there is nothing to contradict");
    }

    banner("event: a BLE length may never exceed the buffer that holds it");
    {
        /* The radio clamps on the way in, so a well-formed event is untouched. */
        pharos_ev_ble_t b;
        memset(&b, 0, sizeof b);
        b.data_len = 0;
        CHECK(pharos_ev_ble_len(&b) == 0, "an empty advertisement stays empty");
        b.data_len = 17;
        CHECK(pharos_ev_ble_len(&b) == 17, "an ordinary length is passed through");
        b.data_len = PHAROS_BLE_ADV_MAX;
        CHECK(pharos_ev_ble_len(&b) == PHAROS_BLE_ADV_MAX,
              "a full advertisement is passed through");

        /* THE ONE THAT MATTERS. A torn event across the payload union can put
         * a byte of an attacker's 802.11 frame in this field; every walker
         * then indexes a 31-byte array with it. Three lenses shared one
         * single-producer ring between the Wi-Fi task and the NimBLE task,
         * which is how such an event could be built. The ring is fixed - this
         * is the belt to that pair of braces. */
        b.data_len = (uint8_t)(PHAROS_BLE_ADV_MAX + 1);
        CHECK(pharos_ev_ble_len(&b) == PHAROS_BLE_ADV_MAX,
              "one past the buffer must clamp");
        b.data_len = 255;
        CHECK(pharos_ev_ble_len(&b) == PHAROS_BLE_ADV_MAX,
              "the widest possible byte must clamp, got %u",
              (unsigned)pharos_ev_ble_len(&b));
        for (unsigned v = 0; v <= 255u; v++) {
            b.data_len = (uint8_t)v;
            CHECK(pharos_ev_ble_len(&b) <= PHAROS_BLE_ADV_MAX,
                  "length %u escaped the buffer", v);
        }
    }

    banner("event: a BLE address arrives little-endian and must not stay that way");
    {
        /* NimBLE order for the human-readable address 57:85:31:24:c9:db -
         * one of the advertisers actually in the room when this was found. */
        const uint8_t le[6] = { 0xdb, 0xc9, 0x24, 0x31, 0x85, 0x57 };
        uint8_t mac[6];
        pharos_ev_ble_addr_set(mac, le);
        CHECK(mac[0] == 0x57 && mac[1] == 0x85 && mac[2] == 0x31 &&
              mac[3] == 0x24 && mac[4] == 0xc9 && mac[5] == 0xdb,
              "address not reversed: %02x:%02x:%02x:%02x:%02x:%02x",
              mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

        /* THE CONSEQUENCE THAT MATTERED. The random-address class is the top
         * two bits of the most significant byte; 01 means a resolvable private
         * address. Read off the wrong end this device looked like a static
         * random address instead - and the OUI table, matched against
         * mac[0..2], was reading the device-specific half of every BLE MAC. */
        CHECK((mac[0] & 0xC0u) == 0x40u,
              "the RPA signature should be in mac[0], got %02x", mac[0]);
        CHECK((le[0] & 0xC0u) != 0x40u,
              "the test vector should not read as an RPA from the wrong end");

        /* Reversing twice is the identity, so the helper cannot be applied by
         * two layers without the test noticing. */
        uint8_t back[6];
        pharos_ev_ble_addr_set(back, mac);
        CHECK(memcmp(back, le, 6) == 0, "reversing twice must be the identity");
    }

    banner("event: a name in somebody else's language must survive intact");
    {
        /* THE FIRST VERSION OF THIS FILTER KEPT ASCII AND NOTHING ELSE, which
         * is a far worse bug than the one it fixed. Every byte of a UTF-8 name
         * is >= 0x80, so three distinct Chinese SSIDs collapsed to the four
         * bytes "WiFi" - byte-identical - and Census, which groups access
         * points by exact name match and hands any group of two or more to the
         * evil-twin scorer, named an innocent neighbour's router as an
         * impersonator. A name with no ASCII at all came back EMPTY, which is
         * this firmware's encoding of "hidden". */
        char a[40], b[40], c[40];
        /* "小明的WiFi", "张三的WiFi", "无线网络" as UTF-8 bytes. */
        const uint8_t n1[] = { 0xE5,0xB0,0x8F,0xE6,0x98,0x8E,0xE7,0x9A,0x84,'W','i','F','i' };
        const uint8_t n2[] = { 0xE5,0xBC,0xA0,0xE4,0xB8,0x89,0xE7,0x9A,0x84,'W','i','F','i' };
        const uint8_t n3[] = { 0xE6,0x97,0xA0,0xE7,0xBA,0xBF,0xE7,0xBD,0x91,0xE7,0xBB,0x9C };

        const unsigned la = pharos_copy_printable(a, sizeof a, n1, sizeof n1);
        const unsigned lb = pharos_copy_printable(b, sizeof b, n2, sizeof n2);
        const unsigned lc = pharos_copy_printable(c, sizeof c, n3, sizeof n3);

        CHECK(la == sizeof n1, "a UTF-8 name lost bytes: %u of %u", la,
              (unsigned)sizeof n1);
        CHECK(lb == sizeof n2, "a UTF-8 name lost bytes: %u of %u", lb,
              (unsigned)sizeof n2);

        /* THE ONE THAT MATTERS: two different networks must stay different. */
        CHECK(la != lb || memcmp(a, b, la) != 0,
              "two distinct networks collapsed onto the same name");

        /* And a name with no ASCII at all must not read as "hidden". */
        CHECK(lc > 0, "an all-non-ASCII name came back empty, which means hidden");

        /* Control bytes are still removed - that is what this is for. */
        const uint8_t esc[] = { 'a', 0x1B, '[', '2', 'J', 'b' };
        const unsigned le = pharos_copy_printable(a, sizeof a, esc, sizeof esc);
        CHECK(memchr(a, 0x1B, le) == NULL, "an ESC byte survived the filter");
        const uint8_t ctl[] = { 'x', 0x00, 0x07, 0x0A, 0x7F, 'y' };
        const unsigned lk = pharos_copy_printable(a, sizeof a, ctl, sizeof ctl);
        CHECK(lk == 2 && a[0] == 'x' && a[1] == 'y',
              "control bytes were not all removed: got %u", lk);

        /* Trailing padding is still trimmed. */
        const uint8_t pad[] = { 'n', 'e', 't', ' ', ' ' };
        CHECK(pharos_copy_printable(a, sizeof a, pad, sizeof pad) == 3,
              "trailing spaces were not trimmed");
    }
}

/* THE EXPOSURE SCORE HAS A CEILING, AND THE CEILING IS LOAD-BEARING.
 *
 * pp_verdict_t::exposure is documented "0..100" and the lens paints it with
 * o->ceiling = 100, but it is a uint8_t fed from an unsigned accumulator that
 * can reach 12 * (22 + 6) + 12 = 348. Twelve healthcare names alone make 264.
 *
 * Without the clamp the sum does not merely overshoot the gauge, it wraps:
 * 264 truncates to 8, grade_of(8) is A, and the worst-exposed phone in the
 * room is reported as one of the best. k_probe_display() then picks its hero
 * number with "v.exposure > worst.exposure", so the wrapped device loses the
 * worst-device contest to a merely-bad one and vanishes from the headline
 * entirely - a missed detection, not just a wrong number.
 *
 * The suite's other grading cases all sit under 100 by arithmetic, so nothing
 * exercised the clamp. This walks the score up to saturation instead. */

/* A CAFE OF STRANGERS' PHONES, every one randomising its address, every one
 * with the same coarse fingerprint. Their counters run on independently;
 * a 64-wide window caught strangers often enough to join them into one
 * person (11 false links in 48). */
static void test_probe_a_cafe_is_not_one_person(void)
{
    banner("probe: strangers with one fingerprint are not linked by chance");
    pp_engine_t e;
    pp_reset(&e);
    const uint32_t fp = 0xA53Cu ^ 0x1000u; /* what every probe looks like */
    uint32_t rng = 11u;
    uint16_t ctr[24];
    for (unsigned d = 0; d < 24; d++) { rng = rng * 1103515245u + 12345u; ctr[d] = (uint16_t)((rng >> 8) & 0xFFF); }
    unsigned links = 0;
    uint64_t t = 1000000ull;
    for (unsigned scan = 0; scan < 20; scan++) {
        for (unsigned d = 0; d < 24; d++) {
            uint8_t a[6] = { 0x02, (uint8_t)scan, (uint8_t)d, 0x44, 0x55, 0x66 }; /* fresh each scan */
            rng = rng * 1103515245u + 12345u;
            ctr[d] = (uint16_t)((ctr[d] + 1u + ((rng >> 8) % 40u)) & 0xFFF);
            pp_probe_t p = mk_probe(a, "Home", ctr[d], fp, t);
            p.rssi = (int8_t)(-50 - (int)(d % 25));
            const unsigned before = e.n_devices;
            pp_observe(&e, &p);
            if (e.n_devices == before && before >= 24u) links++;
            t += 300000ull;
        }
        t += 10000000ull;
    }
    CHECK(links <= 2u, "%u of %u fresh addresses were joined to a stranger", links, 19u * 24u);

    /* ...and a phone that renamed itself mid-scan, counter carrying on and
     * standing in the same place, is still one phone. */
    pp_reset(&e);
    uint8_t a1[6] = { 0x02, 1, 2, 3, 4, 5 }, a2[6] = { 0x02, 9, 8, 7, 6, 5 };
    for (unsigned d = 0; d < 6; d++) {
        uint8_t o[6] = { 0x02, 0x33, (uint8_t)d, 1, 1, 1 };
        pp_probe_t q = mk_probe(o, "Cafe", (uint16_t)(100 * d), fp, 1000000ull);
        pp_observe(&e, &q);
    }
    pp_probe_t p1 = mk_probe(a1, "Home", 2000, fp, 5000000ull);
    pp_observe(&e, &p1);
    pp_probe_t p2 = mk_probe(a2, "Home", 2003, fp, 6000000ull);
    const unsigned before = e.n_devices;
    pp_observe(&e, &p2);
    CHECK_EQ(e.n_devices, before);
}

void test_probe_exposure_ceiling(void)
{
    test_probe_a_cafe_is_not_one_person();
    banner("probe: the exposure score never exceeds the ceiling it is painted on");
    pp_engine_t e;
    pp_verdict_t v;
    uint16_t seq;

    /* Twelve healthcare names, each worth 22 and none of them looking unique
     * (no digits, no punctuation), on a randomised address so no floor
     * applies. Raw sum 264. */
    static const char *const ward[] = {
        "Hospital Ward Alpha", "Clinic Ward One", "Surgery Wing North",
        "Medical Centre West", "Dental Practice East", "Pharmacy Counter Main",
        "Health Visitor Team", "Patient Transport Bay", "Hospital Ward Beta",
        "Clinic Reception Desk", "Surgery Theatre Blue", "Medical Records Room",
        NULL
    };
    const uint8_t rnd[6] = { 0x9A, 0x11, 0x22, 0x33, 0x44, 0x55 }; /* LA bit set */
    pp_reset(&e);
    seq = 900;
    feed(&e, rnd, ward, &seq, 0xFEEDu);
    pp_grade_device(&e.devices[0], &v);

    CHECK_EQ(v.networks, PP_MAX_NETWORKS);
    CHECK_EQ(v.narrowest, PP_PLACE_HEALTHCARE);
    CHECK(!(v.notes & PP_NOTE_UNIQUE_NAME), "no unique-name bonus in this set");
    /* Saturated, not wrapped. 264 -> 100, never 8. */
    CHECK_EQ(v.exposure, 100);
    CHECK_EQ(v.grade, PP_GRADE_F);

    /* And the ceiling holds at every count, with and without the unique-name
     * bonus and the relink penalty - the sum crosses 100 at four names and
     * crosses 255 at ten, so a single count would miss one failure or the
     * other. */
    static const char *const uniq[] = {
        "Hospital 2024 Ward", "Clinic 2025 Annex", "Surgery 1987 Suite",
        "Medical 3412 Block", "Dental 7781 Rooms", "Pharmacy 5520 Desk",
        "Health 9043 Centre", "Patient 6610 Wing", "Hospital 4455 Lab",
        "Clinic 8802 Theatre", "Surgery 1199 Bay", "Medical 7336 Store",
        NULL
    };
    for (unsigned n = 1; n <= PP_MAX_NETWORKS; n++) {
        for (unsigned set = 0; set < 2; set++) {
            const char *const *src = set ? uniq : ward;
            pp_reset(&e);
            seq = 1000;
            for (unsigned i = 0; i < n; i++) {
                const uint16_t s = seq++;
                pp_probe_t p = mk_probe(rnd, src[i], s, 0xFEEDu, 1000000ull * s);
                pp_observe(&e, &p);
            }
            for (unsigned k = 0; k < 4; k++) { /* clear the thin-evidence gate */
                const uint16_t s = seq++;
                pp_probe_t p = mk_probe(rnd, NULL, s, 0xFEEDu, 1000000ull * s);
                pp_observe(&e, &p);
            }
            pp_grade_device(&e.devices[0], &v);
            CHECK(v.exposure <= 100,
                  "%u %s names scored %u, past the 0..100 ceiling",
                  n, set ? "unique" : "plain", v.exposure);
            /* Monotone in the evidence: more revealing names can never read
             * as a better grade. This is what the wrap actually broke. */
            CHECK(!(n >= 4 && v.grade <= PP_GRADE_B),
                  "%u %s healthcare names graded %s", n, set ? "unique" : "plain",
                  pp_grade_name(v.grade));
        }
    }
}

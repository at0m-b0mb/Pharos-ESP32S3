/* Host tests for the catalogue and the sightings book.
 *
 * The catalogue is the only part of this project that makes a claim about
 * somebody else's hardware by name, which makes it the part most able to be
 * confidently wrong. Three classes of claim are checked here.
 *
 *   THE TABLE'S OWN RULES. No row may match this board's chip; no grade may
 *   be illegal for its source; no row may be unnamed or uncategorised.
 *   These are the two failures the comparable project published an audit
 *   about, and they are cheaper to assert than to find in the field.
 *
 *   THE LOOKUP. A locally administered address can never match, because the
 *   IEEE never assigned it to anybody.
 *
 *   THE BOOK. It counts THINGS, not frames; it keeps the best grade it is
 *   offered; it reports being full rather than plateauing quietly; and it
 *   picks the sighting a person would care about most.
 */
#include <stdlib.h>
#include <string.h>

#include "pharos_catalogue.h"
#include "pharos_conf.h"
#include "pharos_sight.h"
#include "test_support.h"

static void test_no_row_claims_our_own_chip(void)
{
    banner("catalogue: no signature may match the chip this board is built on");

    unsigned n = 0;
    const pcat_sig_t *t = pcat_table(&n);
    CHECK(n > 0, "the catalogue is empty");

    for (unsigned i = 0; i < n; i++) {
        /* THE BUG THIS EXISTS TO MAKE IMPOSSIBLE.
         *
         * SquachWatch-CYD shipped BC:DD:C2 labelled "Arlo" for several
         * releases. That block is registered to Espressif, so every ESP32 in
         * range read as a covert camera - including their own boards - and
         * no real Arlo was ever matched, because none of Arlo's three actual
         * blocks were in the table. All three are in ours. This assertion is
         * what stops the same row being added here in a hurry. */
        CHECK(!pcat_is_own_chip(t[i].oui),
              "row %u (%s) matches this board's own chip %02X:%02X:%02X",
              i, t[i].name, t[i].oui[0], t[i].oui[1], t[i].oui[2]);

        /* A row with the locally administered bit set cannot be an
         * assignment at all - the registry does not hand those out. One was
         * already in the roster's table (DA:A1:19) before anybody looked. */
        CHECK((t[i].oui[0] & 0x02u) == 0,
              "row %u (%s) has the locally-administered bit set, so it is a "
              "randomised prefix and cannot be a registry assignment",
              i, t[i].name);

        /* A multicast prefix is not a device address either. */
        CHECK((t[i].oui[0] & 0x01u) == 0,
              "row %u (%s) is a multicast prefix", i, t[i].name);
    }
}

static void test_every_grade_is_legal_for_its_source(void)
{
    banner("catalogue: a grade must be legal for the evidence behind it");

    unsigned n = 0;
    const pcat_sig_t *t = pcat_table(&n);
    for (unsigned i = 0; i < n; i++) {
        CHECK(ph_conf_legal((ph_conf_t)t[i].conf, (ph_src_t)t[i].src),
              "row %u (%s) is graded %s on a %s source, which is not legal",
              i, t[i].name, ph_conf_name((ph_conf_t)t[i].conf),
              ph_src_name((ph_src_t)t[i].src));

        /* Every row names the registrant it rests on, so the audit can
         * compare against the live registry rather than trusting this file,
         * and so the detail page can show what the claim is built on. A row
         * with no citation is a rumour. */
        CHECK(t[i].registrant && t[i].registrant[0],
              "row %u (%s) cites no registrant", i, t[i].name);
        CHECK(t[i].name && t[i].name[0], "row %u has no name", i);
        CHECK(t[i].cat < PCAT_N, "row %u (%s) has no category", i, t[i].name);

        /* THE NAME HAS TO FIT THE GLASS IT IS WRITTEN FOR.
         *
         * A name longer than the sightings book's field is cut by snprintf
         * before the UI ever sees it, which is how "popup models / advs"
         * became "p models / advs" on an earlier page. Catch it here, where
         * the string is, rather than on a photograph. */
        CHECK(strlen(t[i].name) < PSG_NAME,
              "row %u name \"%s\" is %u chars, the book holds %u",
              i, t[i].name, (unsigned)strlen(t[i].name),
              (unsigned)PSG_NAME - 1u);
    }
}

static void test_a_randomised_address_matches_nothing(void)
{
    banner("catalogue: a locally administered address can never match");

    unsigned n = 0;
    const pcat_sig_t *t = pcat_table(&n);
    CHECK(n > 0, "no table");

    /* A real row matches. */
    uint8_t mac[6] = { t[0].oui[0], t[0].oui[1], t[0].oui[2], 0x11, 0x22, 0x33 };
    const pcat_sig_t *hit = pcat_lookup(mac);
    CHECK(hit != NULL, "a known prefix did not match");
    if (hit) {
        CHECK(strcmp(hit->name, t[0].name) == 0, "matched the wrong row");
    }

    /* THE SAME PREFIX WITH THE LOCAL BIT SET MUST NOT.
     *
     * Phones randomise their addresses constantly. Without this guard a
     * randomised address that happened to collide with a vendor prefix would
     * be reported, confidently and by name, as that vendor's camera - and
     * the person carrying the phone would be the one accused. */
    mac[0] = (uint8_t)(t[0].oui[0] | 0x02u);
    CHECK(pcat_lookup(mac) == NULL,
          "a randomised address matched %02X:%02X:%02X",
          mac[0], mac[1], mac[2]);

    /* An unknown prefix is NULL, not a guess. */
    const uint8_t unknown[6] = { 0x00, 0x00, 0x5E, 0x00, 0x53, 0x01 };
    CHECK(pcat_lookup(unknown) == NULL, "an unknown prefix was matched");
    CHECK(pcat_lookup(NULL) == NULL, "NULL must answer, not crash");

    /* Every category has a label and a phrase, so the front page never
     * prints an empty counter. */
    for (int c = 0; c < PCAT_N; c++) {
        CHECK(pcat_cat_label((pcat_cat_t)c)[0] != '\0',
              "category %d has no label", c);
        CHECK(pcat_cat_phrase((pcat_cat_t)c)[0] != '\0',
              "category %d has no phrase", c);
        CHECK(strlen(pcat_cat_label((pcat_cat_t)c)) <= 8u,
              "category %d's label \"%s\" is too wide for the tally cell",
              c, pcat_cat_label((pcat_cat_t)c));
    }
}

static void test_the_book_counts_things_not_frames(void)
{
    banner("sight: the book counts things, not frames");

    psg_t b;
    psg_reset(&b, 0);

    const uint8_t cam[6] = { 0x00, 0x25, 0xDF, 1, 2, 3 };
    CHECK(psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Axon body camera", cam, 0),
          "the first sighting is new");
    /* Forty more frames from the same camera are the same camera. */
    for (unsigned i = 0; i < 40; i++) {
        CHECK(!psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Axon body camera", cam,
                        (uint64_t)i * 1000000ull),
              "frame %u counted again", i);
    }
    CHECK_EQ(psg_count(&b, PCAT_CAMERA, PH_CONF_LOW), 1);

    /* A DIFFERENT camera is a different thing, even with the same name. */
    const uint8_t cam2[6] = { 0x00, 0x25, 0xDF, 9, 9, 9 };
    CHECK(psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Axon body camera", cam2, 0),
          "a second camera is a second thing");
    CHECK_EQ(psg_count(&b, PCAT_CAMERA, PH_CONF_LOW), 2);

    /* An ATTACK has no address - it is something happening, not something
     * present - so it deduplicates on its name instead. Two reports of one
     * flood are one event. */
    CHECK(psg_note(&b, PCAT_ATTACK, PH_CONF_HIGH, "deauth flood", NULL, 0),
          "the attack is new");
    CHECK(!psg_note(&b, PCAT_ATTACK, PH_CONF_HIGH, "deauth flood", NULL, 1),
          "the same attack reported twice is one attack");
    CHECK_EQ(psg_count(&b, PCAT_ATTACK, PH_CONF_LOW), 1);

    /* Categories do not bleed into each other. */
    CHECK_EQ(psg_count(&b, PCAT_DRONE, PH_CONF_LOW), 0);
    CHECK_EQ(psg_count(&b, PCAT_N, PH_CONF_LOW), 0);
    CHECK_EQ(psg_count(NULL, PCAT_CAMERA, PH_CONF_LOW), 0);
}

static void test_the_filter_hides_guesses(void)
{
    banner("sight: the operator's floor keeps guesses off the front page");

    psg_t b;
    psg_reset(&b, 0);
    const uint8_t a[6] = { 0x00, 0x25, 0xDF, 1, 1, 1 };
    const uint8_t c[6] = { 0xB4, 0x1E, 0x52, 2, 2, 2 };
    psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Axon body camera", a, 0);
    psg_note(&b, PCAT_LEAK, PH_CONF_LOW, "maybe a leak", c, 0);

    CHECK_EQ(psg_count(&b, PCAT_CAMERA, PH_CONF_MED), 1);
    CHECK_EQ(psg_count(&b, PCAT_LEAK, PH_CONF_MED), 0);
    CHECK_EQ(psg_count(&b, PCAT_LEAK, PH_CONF_LOW), 1);

    /* ...and the headline obeys the same floor, or the counter and the
     * sentence would disagree about whether the thing exists. */
    char line[64];
    CHECK(psg_headline(&b, PH_CONF_MED, 0, line, sizeof(line)), "a headline");
    CHECK(strstr(line, "Axon") != NULL, "wrong headline: %s", line);
    CHECK(strstr(line, "leak") == NULL,
          "a LOW guess reached the headline under a MEDIUM floor: %s", line);
}

static void test_a_better_grade_arriving_late_is_taken(void)
{
    banner("sight: a confirmation that arrives late must not be ignored");

    /* The first frame from a device is often a bare address; the element
     * that identifies it comes later. Keeping the first grade would leave a
     * confirmed camera under the operator's filter for the whole session
     * because of the order the frames happened to arrive in. */
    psg_t b;
    psg_reset(&b, 0);
    const uint8_t m[6] = { 0xE0, 0xA7, 0x00, 5, 5, 5 };

    psg_note(&b, PCAT_CAMERA, PH_CONF_LOW, "unknown device", m, 0);
    CHECK_EQ(psg_count(&b, PCAT_CAMERA, PH_CONF_MED), 0);

    psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Verkada camera", m, 1000000);
    CHECK_EQ(psg_count(&b, PCAT_CAMERA, PH_CONF_MED), 1);
    CHECK_EQ(psg_count(&b, PCAT_CAMERA, PH_CONF_LOW), 1); /* still ONE thing */

    char line[64];
    psg_headline(&b, PH_CONF_MED, 1000000, line, sizeof(line));
    CHECK(strstr(line, "Verkada") != NULL,
          "the better name did not replace the placeholder: %s", line);

    /* ...and a WORSE grade arriving later must not undo it. */
    psg_note(&b, PCAT_CAMERA, PH_CONF_LOW, "unknown device", m, 2000000);
    CHECK_EQ(psg_count(&b, PCAT_CAMERA, PH_CONF_MED), 1);
}


/* A FULL BOOK STILL TAKES WHAT MATTERS. Thirty-two oversharing phones on a
 * street filled it in minutes, and everything after - including a finding
 * that outranks all of them - was refused. */
static void test_a_full_book_still_takes_what_matters(void)
{
    banner("book: a full book makes way for what outranks its least");
    psg_t b;
    psg_reset(&b, 0);
    for (unsigned i = 0; i < PSG_MAX; i++) {
        uint8_t m[6] = { 0x02, 0, 0, 0, 0, (uint8_t)i };
        CHECK(psg_note(&b, PCAT_LEAK, PH_CONF_MED, "leaks a name", m, i * 1000u),
              "phone %u is noted", i);
    }
    CHECK_EQ(b.n, PSG_MAX);
    uint8_t m2[6] = { 0x02, 0, 0, 0, 1, 1 };
    CHECK(!psg_note(&b, PCAT_LEAK, PH_CONF_MED, "leaks a name", m2, 99000),
          "an equal thing is refused");
    CHECK(b.full, "and the book says it is full");
    CHECK(psg_note(&b, PCAT_ATTACK, PH_CONF_HIGH, "someone is deauthing", NULL, 100000),
          "a finding that outranks them is taken");
    CHECK_EQ(psg_count(&b, PCAT_ATTACK, PH_CONF_LOW), 1);
    CHECK_EQ(psg_count(&b, PCAT_LEAK, PH_CONF_LOW), PSG_MAX - 1u);
    const psg_item_t *w = psg_worst(&b, PH_CONF_MED);
    CHECK(w && w->cat == PCAT_ATTACK, "and it is the sentence on the front page");
    unsigned reused = 0;
    bool zero_left = false;
    for (unsigned i = 0; i < b.n; i++) {
        if (b.it[i].gen) reused++;
        if (b.it[i].has_addr && b.it[i].addr[5] == 0 && b.it[i].addr[4] == 0) zero_left = true;
    }
    CHECK_EQ(reused, 1);
    CHECK(!zero_left, "the longest-unheard of the least went first");
}

/* A rehearsal's entries leave every list when it ends, and anything real
 * that carried its mark comes back as itself. */
static void test_a_rehearsals_finds_leave_the_lists(void)
{
    banner("book: retired, then noted for real");
    psg_t b;
    psg_reset(&b, 0);
    uint8_t ap[6] = { 0xac, 0x22, 0x0b, 0x10, 0x20, 0x30 };
    uint8_t cam[6] = { 0x2c, 0xaa, 0x8e, 0x01, 0x02, 0x03 };
    psg_note(&b, PCAT_ATTACK, PH_CONF_HIGH, "fake networks flooding", NULL, 1000);
    psg_note(&b, PCAT_ATTACK, PH_CONF_HIGH, "Deauth: DRILL-NET ch6", ap, 1000);
    psg_note(&b, PCAT_TOOL, PH_CONF_MED, "Flipper Zero", NULL, 1000);
    psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "a camera", cam, 1000);
    CHECK_EQ(psg_count(&b, PCAT_ATTACK, PH_CONF_MED), 2);
    for (int i = 0; i < 4; i++) {
        psg_retire(&b, i);
    }
    psg_retire(&b, -1);
    psg_retire(&b, 99);
    psg_retire(NULL, 0);
    CHECK_EQ(psg_count(&b, PCAT_ATTACK, PH_CONF_MED), 0);
    CHECK_EQ(psg_count(&b, PCAT_TOOL, PH_CONF_MED), 0);
    CHECK_EQ(psg_count(&b, PCAT_CAMERA, PH_CONF_MED), 0);
    CHECK(psg_worst(&b, PH_CONF_MED) == NULL, "nothing of it is the front page's sentence");
    CHECK(!psg_unacked(&b, PCAT_ATTACK, PH_CONF_MED), "nothing of it waits to be announced");
    CHECK_EQ(b.n, 4u);   /* still in the book: indexes do not move */

    /* The Flipper was real. Heard again, it is a tool at its own grade and
     * the front page says so. */
    CHECK(!psg_note(&b, PCAT_TOOL, PH_CONF_MED, "Flipper Zero", NULL, 2000000),
          "the same entry, not a second one");
    CHECK_EQ(psg_count(&b, PCAT_TOOL, PH_CONF_MED), 1);
    CHECK(psg_worst(&b, PH_CONF_MED) != NULL, "a real tool is back on the front page");
    /* So was the camera, which has an address. */
    psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "a camera", cam, 2000000);
    CHECK_EQ(psg_count(&b, PCAT_CAMERA, PH_CONF_MED), 1);
    CHECK(b.it[3].alerted_us == 0 && !b.it[3].acked, "and may be announced");
    /* A real attack of the same name comes back the way an attack does:
     * reopened by whoever watches the air, then graded by its own note. */
    {
        const int idx = psg_find(&b, PCAT_ATTACK, "fake networks flooding", NULL);
        CHECK(idx >= 0 && b.it[idx].acked, "a retired attack reads as seen, so it is reopened");
        psg_reopen(&b, idx, 3000000);
        psg_note(&b, PCAT_ATTACK, PH_CONF_MED, "fake networks flooding", NULL, 3000000);
        CHECK(psg_unacked(&b, PCAT_ATTACK, PH_CONF_MED), "and announced as a new one");
        CHECK(b.it[idx].conf == (uint8_t)PH_CONF_MED, "at the grade it earned itself");
    }
    /* The rehearsal's own network is never heard again, and stays gone. */
    CHECK_EQ(psg_count(&b, PCAT_ATTACK, PH_CONF_MED), 1);
}

/* "I HAVE SEEN IT" reaches the book, and a repeat is a new word. */
static void test_acknowledged_findings_step_aside(void)
{
    banner("book: acknowledged, then noted again");
    psg_t b;
    psg_reset(&b, 0);
    psg_note(&b, PCAT_ATTACK, PH_CONF_HIGH, "someone is deauthing", NULL, 1000);
    CHECK(psg_unacked(&b, PCAT_ATTACK, PH_CONF_MED), "unacknowledged at first");
    CHECK(psg_worst(&b, PH_CONF_MED) != NULL, "and on the front page");
    psg_acknowledge(&b);
    CHECK(!psg_unacked(&b, PCAT_ATTACK, PH_CONF_MED), "acknowledged");
    CHECK(psg_worst(&b, PH_CONF_MED) == NULL, "steps off the front page");
    CHECK_EQ(psg_count(&b, PCAT_ATTACK, PH_CONF_LOW), 1);
    /* Noted again is NOT a new episode for an attack - a flood that keeps
     * raising its peak is one event - until whoever watches the air says so. */
    psg_note(&b, PCAT_ATTACK, PH_CONF_HIGH, "someone is deauthing", NULL, 5000000);
    CHECK(!psg_unacked(&b, PCAT_ATTACK, PH_CONF_MED), "noted again: still the same episode");
    /* A reopen is always followed by the note that grades the new episode. */
    psg_reopen(&b, psg_find(&b, PCAT_ATTACK, "someone is deauthing", NULL), 5000000);
    psg_note(&b, PCAT_ATTACK, PH_CONF_HIGH, "someone is deauthing", NULL, 5000000);
    CHECK(psg_unacked(&b, PCAT_ATTACK, PH_CONF_MED), "reopened: a new episode");
    CHECK(psg_worst(&b, PH_CONF_MED) != NULL, "and back on the front page");
    /* An attack that names its victim carries the victim's address: the
     * acknowledge must clear it like any attack, not keep it like a tracker. */
    {
        uint8_t ap[6] = { 0x50, 0xee, 0x32, 0xac, 0x01, 0x7f };
        psg_note(&b, PCAT_ATTACK, PH_CONF_HIGH, "Deauth: Home-WiFi ch6", ap, 6000000);
        CHECK(psg_unacked(&b, PCAT_ATTACK, PH_CONF_MED), "a named attack, unacknowledged");
        psg_acknowledge(&b);
        CHECK(!psg_unacked(&b, PCAT_ATTACK, PH_CONF_MED),
              "acknowledged although it carries the victim's address");
        /* A new peak of the same episode does not un-acknowledge it... */
        psg_note(&b, PCAT_ATTACK, PH_CONF_HIGH, "Deauth: Home-WiFi ch6", ap, 7000000);
        CHECK(!psg_unacked(&b, PCAT_ATTACK, PH_CONF_MED), "a new peak is not a new episode");
        /* ...a reopen does: announced again, dated from now. */
        const int idx = psg_find(&b, PCAT_ATTACK, "Deauth: Home-WiFi ch6", ap);
        CHECK(idx >= 0, "found by its victim's address");
        psg_reopen(&b, idx, 9000000);
        CHECK(!psg_unacked(&b, PCAT_ATTACK, PH_CONF_MED),
              "reopened but not yet graded: nothing to announce");
        CHECK(b.it[idx].alerted_us == 0 && b.it[idx].first_us == 9000000, "dated afresh");
        /* ...and graded afresh: the old episode's certainty is not the new
         * one's. A possible second attack must not ride in on HIGH. */
        psg_note(&b, PCAT_ATTACK, PH_CONF_MED, "Deauth: Home-WiFi ch6", ap, 9100000);
        CHECK(b.it[idx].conf == (uint8_t)PH_CONF_MED, "the new episode is only as sure as its own note");
        psg_note(&b, PCAT_ATTACK, PH_CONF_HIGH, "Deauth: Home-WiFi ch6", ap, 9200000);
        CHECK(b.it[idx].conf == (uint8_t)PH_CONF_HIGH, "and rises when the evidence does");
        CHECK(psg_unacked(&b, PCAT_ATTACK, PH_CONF_MED), "graded: a new episode to announce");
        /* The victim may be a device the book already lists by that address:
         * the attack is its own entry, not a rename of the camera. */
        psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Wyze camera", ap, 9500000);
        CHECK(psg_find(&b, PCAT_CAMERA, "Wyze camera", ap) != idx, "a camera at the victim's address is another entry");
        CHECK(psg_find(&b, PCAT_ATTACK, NULL, ap) == idx, "and the attack is still found");
    }
    uint8_t m[6] = { 0x02, 1, 2, 3, 4, 5 };
    psg_note(&b, PCAT_LEAK, PH_CONF_MED, "leaks 1 network name", m, 1);
    psg_note(&b, PCAT_LEAK, PH_CONF_MED, "leaks 9 network names", m, 2);
    const psg_item_t *it = NULL;
    for (unsigned i = 0; i < b.n; i++) if (b.it[i].has_addr) it = &b.it[i];
    CHECK(it && strcmp(it->name, "leaks 9 network names") == 0, "the line follows the device");
}

static void test_full_is_reported_not_hidden(void)
{
    banner("sight: a full book says so rather than plateauing quietly");

    psg_t b;
    psg_reset(&b, 0);
    for (unsigned i = 0; i < PSG_MAX + 8u; i++) {
        uint8_t m[6] = { 0x00, 0x25, 0xDF, (uint8_t)(i >> 8), (uint8_t)i, 7 };
        psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Axon body camera", m, 0);
    }
    CHECK_EQ(b.n, PSG_MAX);
    CHECK(b.full, "the book filled and did not say so - a count that quietly "
                  "stops rising is a lie that looks like calm");
}

static void test_the_headline_picks_what_matters(void)
{
    banner("sight: the sentence names the thing a person would care about");

    psg_t b;
    psg_reset(&b, 0);
    const uint8_t t1[6] = { 0x00, 0x25, 0xDF, 1, 0, 0 };
    const uint8_t t2[6] = { 0x48, 0x62, 0x64, 2, 0, 0 };

    psg_note(&b, PCAT_TOOL,    PH_CONF_HIGH, "a Flipper Zero",     t2, 0);
    psg_note(&b, PCAT_CAMERA,  PH_CONF_HIGH, "Axon body camera",   t1, 0);

    char line[64];
    CHECK(psg_headline(&b, PH_CONF_LOW, 0, line, sizeof(line)), "a headline");
    CHECK(strstr(line, "Axon") != NULL,
          "a camera outranks loose hardware: %s", line);

    /* An ATTACK outranks everything: it is being done TO you. */
    psg_note(&b, PCAT_ATTACK, PH_CONF_HIGH, "someone is deauthing", NULL, 0);
    psg_headline(&b, PH_CONF_LOW, 0, line, sizeof(line));
    CHECK(strstr(line, "deauthing") != NULL,
          "an attack outranks a camera: %s", line);

    /* THE AGE IS PART OF THE ANSWER.
     *
     * "there is a camera here" and "there was one, an hour ago" are
     * different facts and the glass must not conflate them. */
    psg_reset(&b, 0);
    psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Axon body camera", t1, 0);
    psg_headline(&b, PH_CONF_LOW, 0, line, sizeof(line));
    CHECK(strstr(line, "now") != NULL, "fresh should read as now: %s", line);
    psg_headline(&b, PH_CONF_LOW, 90ull * 1000000ull, line, sizeof(line));
    CHECK(strstr(line, "1m ago") != NULL, "90s should be 1m: %s", line);
    psg_headline(&b, PH_CONF_LOW, 7200ull * 1000000ull, line, sizeof(line));
    CHECK(strstr(line, "2h ago") != NULL, "7200s should be 2h: %s", line);

    /* Nothing found is an empty buffer AND a false return, so the caller has
     * to say something true rather than drawing a blank row. */
    psg_reset(&b, 0);
    CHECK(!psg_headline(&b, PH_CONF_LOW, 0, line, sizeof(line)),
          "an empty book has no headline");
    CHECK(line[0] == '\0', "...and leaves the buffer empty");
    CHECK(!psg_headline(&b, PH_CONF_LOW, 0, NULL, 0), "NULL must answer");

    /* A sighting with no name falls back to its category, never to a guess
     * at a model. */
    psg_note(&b, PCAT_DRONE, PH_CONF_HIGH, "", t1, 0);
    CHECK(psg_headline(&b, PH_CONF_LOW, 0, line, sizeof(line)), "a headline");
    CHECK(strstr(line, "drone") != NULL,
          "an unnamed sighting should name its category: %s", line);
}

static void test_there_is_no_counter_for_what_we_cannot_see(void)
{
    banner("catalogue: no category may advertise a capability this device "
           "has refused");

    /* A SKIMMER CATEGORY WAS HERE AND IT COULD ONLY EVER READ ZERO.
     *
     * The card skimmers people want to find are classic Bluetooth and this
     * radio is deaf to them; the BLE serial bridges it CAN see are reported
     * as bridges and expressly not as skimmers, because the same module is
     * in hobby electronics and door locks. A counter reading zero does not
     * say "I cannot see these", it says "I looked and there are none" -
     * which is the exact false reassurance pharos_vigil.h is loud about.
     *
     * So the rule, asserted rather than remembered: every category on the
     * front page must have something in this firmware that can fill it. */
    for (int c = 0; c < PCAT_N; c++) {
        const char *l = pcat_cat_label((pcat_cat_t)c);
        CHECK(strcmp(l, "SKIMMERS") != 0,
              "a SKIMMERS counter is back, and nothing in this firmware can "
              "ever fill it - see PV_BREDR_BLIND");
    }
}

/* THE MAKERS ADDED FROM THE REGISTRY, AND THE ONES THAT LOOK LIKE THEM.
 *
 * The table grew from 35 rows to a few hundred in one go, every row cut
 * from the IEEE registry by registrant. A table that size is where a
 * confident mistake hides, so the mistakes worth fearing are written down
 * here as addresses that must NOT match:
 *
 *   - a company with nearly the same NAME and a different business. The
 *     rival project's audit found Sonos speakers filed as plate readers;
 *     the same trap is open here twice over. "WatchGuard Video" makes body
 *     cameras and "WatchGuard Technologies" makes firewalls. "Axon
 *     Enterprise" makes body cameras and "Axon Networks" makes network
 *     equipment.
 *   - a company that owns a camera brand and makes a hundred other things.
 *     Blink belongs to Amazon, and an Echo is not a camera. Only the block
 *     the registry gives to "Blink by Amazon" may say Blink.
 *   - a maker in the same family whose product has no lens and no rotors:
 *     DJI's gimbal company is not DJI's drone company. */
static const pcat_sig_t *sig_for(uint8_t a, uint8_t b, uint8_t c)
{
    const uint8_t mac[6] = { a, b, c, 0x10, 0x20, 0x30 };
    return pcat_lookup(mac);
}

static void test_makers_from_the_registry_and_their_lookalikes(void)
{
    banner("catalogue: the makers added from the registry, and their look-alikes");

    static const struct {
        uint8_t oui[3];
        const char *word;   /* must be in the name on the glass */
        uint8_t cat, conf;
    } k_is[] = {
        { { 0x00, 0xBC, 0x99 }, "Hikvision", PCAT_CAMERA, PH_CONF_HIGH },
        { { 0x08, 0xED, 0xED }, "Dahua",     PCAT_CAMERA, PH_CONF_HIGH },
        { { 0x3C, 0xA0, 0x70 }, "Blink",     PCAT_CAMERA, PH_CONF_HIGH },
        { { 0x00, 0xB4, 0x63 }, "Ring",      PCAT_CAMERA, PH_CONF_MED },
        { { 0x98, 0x59, 0x49 }, "glasses",   PCAT_CAMERA, PH_CONF_MED },
        { { 0x38, 0x1D, 0x14 }, "Skydio",    PCAT_DRONE,  PH_CONF_HIGH },
        { { 0x04, 0xA8, 0x5A }, "DJI",       PCAT_DRONE,  PH_CONF_MED },
    };
    for (unsigned i = 0; i < sizeof k_is / sizeof k_is[0]; i++) {
        const pcat_sig_t *g = sig_for(k_is[i].oui[0], k_is[i].oui[1], k_is[i].oui[2]);
        CHECK(g != NULL, "%s: its registered block is not in the table", k_is[i].word);
        if (g) {
            CHECK(strstr(g->name, k_is[i].word) != NULL,
                  "%s: the glass would say \"%s\"", k_is[i].word, g->name);
            CHECK_EQ(g->cat, k_is[i].cat);
            CHECK_EQ(g->conf, k_is[i].conf);
        }
    }

    /* THE BENIGN TWINS. Each of these is a real block, registered to the
     * company named, and none of them is a camera or a drone. */
    static const struct {
        uint8_t oui[3];
        const char *who;
    } k_is_not[] = {
        { { 0x00, 0x01, 0x21 }, "WatchGuard Technologies (firewalls)" },
        { { 0x00, 0x58, 0x28 }, "Axon Networks (not Axon Enterprise)" },
        { { 0x78, 0x28, 0xCA }, "Sonos (a speaker)" },
        { { 0x84, 0x28, 0x59 }, "Amazon Technologies (not Blink)" },
        { { 0x64, 0x16, 0x66 }, "Nest Labs (thermostats too)" },
        { { 0x24, 0x91, 0x23 }, "DJI Ronin (a gimbal)" },
        { { 0x2C, 0x26, 0x17 }, "Oculus VR (a headset)" },
        { { 0xD4, 0x8A, 0xFC }, "Espressif (this board's maker)" },
    };
    for (unsigned i = 0; i < sizeof k_is_not / sizeof k_is_not[0]; i++) {
        const pcat_sig_t *g =
            sig_for(k_is_not[i].oui[0], k_is_not[i].oui[1], k_is_not[i].oui[2]);
        CHECK(g == NULL, "%s was named \"%s\"", k_is_not[i].who, g ? g->name : "");
    }
}

/* A LARGE TABLE HAS ITS OWN WAYS TO BE WRONG. Three, asserted over every
 * row so that the next two hundred rows are held to them as well. */
static void test_a_large_table_keeps_its_own_rules(void)
{
    banner("catalogue: no block twice, a hedged grade has a hedged name, "
           "a drone can be found");

    unsigned n = 0;
    const pcat_sig_t *t = pcat_table(&n);

    /* The table is what a rival would be measured by, so its size is a
     * claim too: more than two hundred blocks, every one from the registry. */
    CHECK(n >= 200u, "the table holds %u blocks", n);

    unsigned drones = 0;
    for (unsigned i = 0; i < n; i++) {
        /* NO BLOCK TWICE. The lookup returns the first match, so a second
         * row for the same three bytes can never be reached - and if the
         * two rows disagree, which one is on the glass depends on the order
         * of a list nobody reads in order. */
        for (unsigned j = i + 1u; j < n; j++) {
            CHECK(memcmp(t[i].oui, t[j].oui, 3) != 0,
                  "%02X:%02X:%02X is listed twice, as \"%s\" and \"%s\"",
                  t[i].oui[0], t[i].oui[1], t[i].oui[2], t[i].name, t[j].name);
        }

        /* A HEDGED GRADE HAS A HEDGED NAME. MEDIUM means the block is right
         * and the product is an inference. The grade is a number on a
         * detail page; the name is what is read. So the doubt has to be in
         * the words: a question mark, or "kit" where the honest claim is
         * "part of a security installation" and not "a camera". */
        if (t[i].conf == PH_CONF_MED) {
            const size_t len = strlen(t[i].name);
            const bool asks = strchr(t[i].name, '?') != NULL;
            const bool kit = len >= 4u && strcmp(t[i].name + len - 4u, " kit") == 0;
            CHECK(asks || kit, "\"%s\" is graded MEDIUM and says it flatly",
                  t[i].name);
        }
        /* ...and a certain grade does not ask. */
        if (t[i].conf == PH_CONF_HIGH) {
            CHECK(strchr(t[i].name, '?') == NULL,
                  "\"%s\" is graded HIGH and its name doubts itself", t[i].name);
        }
        if (t[i].cat == PCAT_DRONE) {
            drones++;
        }
    }

    /* EVERY CATEGORY ON THE FRONT PAGE MUST HAVE SOMETHING THAT CAN FILL
     * IT. The skimmer counter was removed for reading a zero it could never
     * leave; the DRONES counter was the same thing with a better excuse,
     * because nothing in this firmware could ever put a drone in it. A
     * drone maker's registered block can. */
    CHECK(drones > 0u, "nothing in the table can ever fill the DRONES counter");
}

/* A DEVICE FIND CAN BE CLEARED, COMES BACK, AND STOPS BEING THE HEADLINE.
 *
 * "Flipper Zero, 3h ago / WORTH A LOOK" stayed on the front page for the
 * rest of the session: a device with an address could not be cleared by any
 * press and never aged. The reason a device is not cleared by the whole-book
 * "seen it" stands (it is a thing still out there); a press on its OWN card
 * is a different, deliberate act, and a thing unheard for half an hour of
 * listening is not the front page's first sentence. Neither forgets it: it
 * stays in the lists, and comes back when it does. */
static void test_a_device_find_can_be_cleared_and_ages(void)
{
    banner("book: a device find can be cleared, comes back, and ages off the front page");
    const uint64_t MIN = 60000000ull, S = 1000000ull;
    uint8_t cam[6] = { 0x2c, 0xaa, 0x8e, 1, 2, 3 }, tag[6] = { 0xd0, 1, 2, 3, 4, 5 };
    psg_t b;
    psg_reset(&b, 0);
    psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Wyze camera", cam, 1 * MIN);
    CHECK(psg_worst(&b, PH_FILTER_DEFAULT) != NULL, "on the front page");
    psg_acknowledge(&b);
    CHECK(psg_worst(&b, PH_FILTER_DEFAULT) != NULL,
          "the whole-book press still leaves a device where it is");
    psg_dismiss(&b, 0);
    CHECK(psg_worst(&b, PH_FILTER_DEFAULT) == NULL, "the press on its own card clears it");
    CHECK_EQ(psg_count(&b, PCAT_CAMERA, PH_FILTER_DEFAULT), 1);
    /* Still in the room, heard every few seconds: it stays cleared. */
    uint64_t t = 1 * MIN;
    for (unsigned i = 0; i < 240u; i++) {
        t += 5 * S;
        psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Wyze camera", cam, t);
    }
    CHECK(psg_worst(&b, PH_FILTER_DEFAULT) == NULL, "heard again and again: still cleared");
    /* The twin: quiet for exactly as long as is allowed, then heard. */
    t += PSG_RETURN_US;
    psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Wyze camera", cam, t);
    CHECK(psg_worst(&b, PH_FILTER_DEFAULT) == NULL, "a short absence is not a return");
    /* Away for longer than that, and back: a new visit, announced as new. */
    t += PSG_RETURN_US + 1u;
    psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Wyze camera", cam, t);
    CHECK(psg_worst(&b, PH_FILTER_DEFAULT) != NULL, "it left and came back");
    CHECK(b.it[0].alerted_us == 0, "and may be announced again");
    CHECK(b.it[0].first_us == t, "dated from its return");

    /* A cleared tag that turns out to be following is not kept quiet. */
    psg_note(&b, PCAT_TRACKER, PH_CONF_MED, "AirTag nearby", tag, t);
    const int ti = psg_find(&b, PCAT_TRACKER, NULL, tag);
    CHECK(ti >= 0, "the tag is in the book");
    psg_dismiss(&b, ti);
    CHECK(b.it[ti].acked, "cleared");
    psg_note(&b, PCAT_TRACKER, PH_CONF_HIGH, "AirTag following you", tag, t + 5 * S);
    CHECK(!b.it[ti].acked, "a worse grade takes the clearing back");
    CHECK(psg_worst(&b, PH_FILTER_DEFAULT) == &b.it[ti], "and it leads");

    psg_dismiss(&b, -1);
    psg_dismiss(&b, 99);
    psg_dismiss(NULL, 0);

    /* THE SAME FOR A THING FILED BY NAME. A Flipper has no address in the
     * book (it changes its own), and an entry without one was un-cleared by
     * its very next sighting: "seen it" was pressed, the card closed, and
     * the front page said WORTH A LOOK again within the second (seen on the
     * board, 2026-12-22). */
    psg_reset(&b, 0);
    psg_note(&b, PCAT_TOOL, PH_CONF_MED, "Flipper Zero", NULL, 1 * MIN);
    psg_dismiss(&b, 0);
    for (unsigned i = 1; i <= 60u; i++) {
        psg_note(&b, PCAT_TOOL, PH_CONF_MED, "Flipper Zero", NULL, 1 * MIN + i * 5 * S);
    }
    CHECK(psg_worst(&b, PH_FILTER_DEFAULT) == NULL, "a named thing stays cleared while it stays");
    psg_note(&b, PCAT_TOOL, PH_CONF_MED, "Flipper Zero", NULL, 6 * MIN + PSG_RETURN_US + 1u);
    CHECK(psg_worst(&b, PH_FILTER_DEFAULT) != NULL, "and comes back when it does");
    /* The twin: the whole-book press is still undone by the next sighting
     * of a named thing, as it always was - only the press on the thing's
     * own card holds. */
    psg_acknowledge(&b);
    CHECK(psg_worst(&b, PH_FILTER_DEFAULT) == NULL, "the whole-book press clears it");
    psg_note(&b, PCAT_TOOL, PH_CONF_MED, "Flipper Zero", NULL, 6 * MIN + PSG_RETURN_US + 5 * S);
    CHECK(psg_worst(&b, PH_FILTER_DEFAULT) != NULL, "until it is heard again");

    /* AGE. Half an hour unheard, with the receiver listening the while. */
    psg_reset(&b, 0);
    psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Wyze camera", cam, 1 * MIN);
    psg_age(&b, 1 * MIN + PSG_GONE_US, 1);
    CHECK(psg_worst(&b, PH_FILTER_DEFAULT) != NULL, "exactly the limit: still the headline");
    psg_age(&b, 1 * MIN + PSG_GONE_US + 1u, 1);
    CHECK(psg_worst(&b, PH_FILTER_DEFAULT) == NULL, "past it: off the front page");
    CHECK_EQ(psg_count(&b, PCAT_CAMERA, PH_FILTER_DEFAULT), 1);
    psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Wyze camera", cam, 2 * MIN + PSG_GONE_US);
    CHECK(psg_worst(&b, PH_FILTER_DEFAULT) != NULL, "heard again: back");

    /* WAS THE RECEIVER THERE TO HEAR IT. Time spent deaf ages nothing: the
     * clock runs from when listening resumed, and not at all while it has
     * not (hearing_since 0). */
    psg_reset(&b, 0);
    psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Wyze camera", cam, 1 * MIN);
    psg_age(&b, 90 * MIN, 0);
    CHECK(psg_worst(&b, PH_FILTER_DEFAULT) != NULL, "not listening: nothing ages");
    psg_age(&b, 90 * MIN, 89 * MIN);
    CHECK(psg_worst(&b, PH_FILTER_DEFAULT) != NULL, "a minute of listening is not thirty");
    psg_age(&b, 89 * MIN + PSG_GONE_US + 1u, 89 * MIN);
    CHECK(psg_worst(&b, PH_FILTER_DEFAULT) == NULL, "thirty of listening is");

    /* An attack does not age here: it has its own STOPPED, and is cleared
     * by a person. With or without its victim's address. */
    psg_reset(&b, 0);
    psg_note(&b, PCAT_ATTACK, PH_CONF_HIGH, "someone is deauthing", NULL, 1 * MIN);
    psg_note(&b, PCAT_ATTACK, PH_CONF_HIGH, "Deauth: Home-WiFi ch6", cam, 1 * MIN);
    psg_age(&b, 600 * MIN, 1);
    CHECK(!b.it[0].acked && !b.it[1].acked, "an attack aged off the front page");
    psg_age(NULL, 1, 1);
}

/* A TAG THAT IS FOLLOWING YOU OUTRANKS A CAMERA. Trackers sat below cameras
 * because a tag in the book is usually a stranger's keys - true of one that
 * is merely nearby, and backwards for the one finding this device exists to
 * make: the front page said "Wyze camera" over a tag that had travelled with
 * its owner across three places, and a full book let a camera push it out. */
static void test_a_following_tracker_outranks_a_camera(void)
{
    banner("book: a tag that is following you outranks a camera");
    const uint64_t S = 1000000ull;
    uint8_t cam[6] = { 0x2c, 0xaa, 0x8e, 1, 2, 3 }, tag[6] = { 0xd0, 1, 2, 3, 4, 5 };
    psg_t b;
    psg_reset(&b, 0);
    psg_note(&b, PCAT_TRACKER, PH_CONF_HIGH, "AirTag following you", tag, 50 * S);
    psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Wyze camera", cam, 100 * S);
    const psg_item_t *w = psg_worst(&b, PH_FILTER_DEFAULT);
    CHECK(w && w->cat == PCAT_TRACKER, "the camera led a tag that is following");
    /* The twin: a tag that is only there does not outrank it. */
    psg_reset(&b, 0);
    psg_note(&b, PCAT_TRACKER, PH_CONF_MED, "AirTag nearby", tag, 100 * S);
    psg_note(&b, PCAT_CAMERA, PH_CONF_MED, "a camera", cam, 50 * S);
    w = psg_worst(&b, PH_FILTER_DEFAULT);
    CHECK(w && w->cat == PCAT_CAMERA, "a tag merely nearby led a camera");
    /* Something being done to you still comes first. */
    psg_reset(&b, 0);
    psg_note(&b, PCAT_ATTACK, PH_CONF_MED, "someone is deauthing", NULL, 10 * S);
    psg_note(&b, PCAT_TRACKER, PH_CONF_HIGH, "AirTag following you", tag, 100 * S);
    w = psg_worst(&b, PH_FILTER_DEFAULT);
    CHECK(w && w->cat == PCAT_ATTACK, "an attack still leads");
    /* A full book of cameras takes the following tag, and keeps it. */
    psg_reset(&b, 0);
    for (unsigned i = 0; i < PSG_MAX; i++) {
        uint8_t a[6] = { 0x2c, 0xaa, 0x8e, 9, 9, (uint8_t)i };
        psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Wyze camera", a, (i + 1u) * S);
    }
    CHECK(psg_note(&b, PCAT_TRACKER, PH_CONF_HIGH, "AirTag following you", tag, 200 * S),
          "a full book of cameras refused a tag that is following");
    {
        uint8_t a[6] = { 0x2c, 0xaa, 0x8e, 7, 7, 7 };
        (void)psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Wyze camera", a, 300 * S);
    }
    CHECK(psg_find(&b, PCAT_TRACKER, NULL, tag) >= 0, "and a later camera pushed it out");
    /* The twin: a tag merely nearby still makes way for a camera. */
    psg_reset(&b, 0);
    psg_note(&b, PCAT_TRACKER, PH_CONF_LOW, "AirTag nearby", tag, 1 * S);
    for (unsigned i = 1; i < PSG_MAX; i++) {
        uint8_t a[6] = { 0x2c, 0xaa, 0x8e, 9, 9, (uint8_t)i };
        psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Wyze camera", a, (i + 1u) * S);
    }
    {
        uint8_t a[6] = { 0x2c, 0xaa, 0x8e, 7, 7, 7 };
        CHECK(psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Wyze camera", a, 300 * S),
              "a camera was refused for a stranger's keys");
    }
    CHECK(psg_find(&b, PCAT_TRACKER, NULL, tag) < 0, "the nearby tag made way");

    /* THE FAULT AS IT WAS WRITTEN DOWN (2026-12-22): forty low guesses at a
     * camera evict a tag graded HIGH. The tag first, then the guesses. */
    psg_reset(&b, 0);
    psg_note(&b, PCAT_TRACKER, PH_CONF_HIGH, "AirTag following you", tag, 1 * S);
    unsigned taken = 0;
    for (unsigned i = 0; i < 40; i++) {
        uint8_t a[6] = { 0x2c, 0xaa, 0x8e, 5, 5, (uint8_t)i };
        taken += psg_note(&b, PCAT_CAMERA, PH_CONF_LOW, "may be a camera", a, (i + 2u) * S);
    }
    CHECK(psg_find(&b, PCAT_TRACKER, NULL, tag) >= 0,
          "forty low camera guesses pushed out a tag that is following");
    CHECK(taken == PSG_MAX - 1u && b.full, "and the book took %u of the forty, and says full",
          taken);
    w = psg_worst(&b, PH_FILTER_DEFAULT);
    CHECK(w && w->cat == PCAT_TRACKER, "and the tag still leads");
    /* The other order: the guesses fill the book while the tag is only
     * nearby, push it out, and it is then graded as following. */
    psg_reset(&b, 0);
    psg_note(&b, PCAT_TRACKER, PH_CONF_LOW, "AirTag nearby", tag, 1 * S);
    for (unsigned i = 0; i < 40; i++) {
        uint8_t a[6] = { 0x2c, 0xaa, 0x8e, 5, 5, (uint8_t)i };
        psg_note(&b, PCAT_CAMERA, PH_CONF_LOW, "may be a camera", a, (i + 2u) * S);
    }
    CHECK(psg_find(&b, PCAT_TRACKER, NULL, tag) < 0, "a stranger's keys made way for the guesses");
    psg_note(&b, PCAT_TRACKER, PH_CONF_HIGH, "AirTag following you", tag, 100 * S);
    w = psg_worst(&b, PH_FILTER_DEFAULT);
    CHECK(psg_find(&b, PCAT_TRACKER, NULL, tag) >= 0 && w && w->cat == PCAT_TRACKER,
          "pushed out while nearby, the tag could not come back as following");
    for (unsigned i = 40; i < 80; i++) {
        uint8_t a[6] = { 0x2c, 0xaa, 0x8e, 5, 5, (uint8_t)i };
        psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Wyze camera", a, (i + 100u) * S);
    }
    CHECK(psg_find(&b, PCAT_TRACKER, NULL, tag) >= 0,
          "forty CONFIRMED cameras pushed out a tag that is following");
}

void test_catalogue(void)
{
    test_a_device_find_can_be_cleared_and_ages();
    test_a_following_tracker_outranks_a_camera();
    test_a_full_book_still_takes_what_matters();
    test_acknowledged_findings_step_aside();
    test_a_rehearsals_finds_leave_the_lists();
    test_there_is_no_counter_for_what_we_cannot_see();
    test_no_row_claims_our_own_chip();
    test_makers_from_the_registry_and_their_lookalikes();
    test_a_large_table_keeps_its_own_rules();
    test_every_grade_is_legal_for_its_source();
    test_a_randomised_address_matches_nothing();
    test_the_book_counts_things_not_frames();
    test_the_filter_hides_guesses();
    test_a_better_grade_arriving_late_is_taken();
    test_full_is_reported_not_hidden();
    test_the_headline_picks_what_matters();
}

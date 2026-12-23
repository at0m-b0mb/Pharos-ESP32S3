/* Pharos host tests: tags, the device list, the findings book and the
 * "have you moved" sensor - the cases where each was right about the bytes
 * and wrong about what they meant.
 *
 * Vigil is driven here the way its lens drives it: twenty seconds of
 * listening, the landscape heard in them handed over at the end, and the
 * tags heard meanwhile. The older suites hand the engine a landscape and
 * then feed sightings, which is a different order of events and cannot show
 * what happens in the first minute after walking in somewhere.
 */
#include "pharos_conf.h"
#include "pharos_motion.h"
#include "pharos_roster.h"
#include "pharos_sight.h"
#include "pharos_vigil.h"
#include "test_support.h"

#define SEC 1000000ull

/* ---- Vigil, as the lens drives it -------------------------------------- */

/* Thirty access points each, no two places sharing one. */
static const uint32_t P_HOME[PV_SIG_WORDS]   = { 0x3FFFFFFFu, 0, 0, 0 };
static const uint32_t P_STREET[PV_SIG_WORDS] = { 0, 0x3FFFFFFFu, 0, 0 };
static const uint32_t P_CAFE[PV_SIG_WORDS]   = { 0, 0, 0x3FFFFFFFu, 0 };
static const uint32_t P_OFFICE[PV_SIG_WORDS] = { 0, 0, 0, 0x3FFFFFFFu };

/* A Tile: flags, its service listed, its service data. */
static const uint8_t ADV_TILE[] = { 0x02, 0x01, 0x06, 0x03, 0x03, 0xED, 0xFE,
                                    0x03, 0x16, 0xED, 0xFE };
/* Find My with its owner near: the short message. */
static const uint8_t ADV_NEAR[] = { 0x07, 0xFF, 0x4C, 0x00, 0x12, 0x02, 0x24, 0x02 };
/* Earbuds in use: the pairing message, then the same short Find My one. */
static const uint8_t ADV_BUDS[] = { 0x0C, 0xFF, 0x4C, 0x00,
                                    0x07, 0x03, 0x01, 0x0E, 0x20,
                                    0x12, 0x02, 0x24, 0x02 };
/* The cross-vendor advert: network, then the owner byte. */
static const uint8_t ADV_DULT_APPLE_NEAR[] = { 0x02, 0x01, 0x06,
                                               0x05, 0x16, 0xB2, 0xFC, 0x01, 0x01 };
static const uint8_t ADV_DULT_OTHER_NEAR[] = { 0x02, 0x01, 0x06,
                                               0x05, 0x16, 0xB2, 0xFC, 0x7F, 0x01 };
static const uint8_t ADV_DULT_AWAY[]       = { 0x02, 0x01, 0x06,
                                               0x05, 0x16, 0xB2, 0xFC, 0x7F, 0x00 };
static const uint8_t ADV_DULT_NO_OWNER[]   = { 0x02, 0x01, 0x06,
                                               0x04, 0x16, 0xB2, 0xFC, 0x7F };
static const uint8_t ADV_FLIPPER[] = { 0x02, 0x01, 0x06,
                                       0x0C, 0x09, 'F', 'l', 'i', 'p', 'p', 'e', 'r',
                                       ' ', 'A', 'b', 'c',
                                       0x03, 0x02, 0x82, 0x30 };
static const uint8_t ADV_JDY[] = { 0x02, 0x01, 0x06,
                                   0x07, 0x09, 'J', 'D', 'Y', '-', '2', '3',
                                   0x03, 0x02, 0xE0, 0xFF };
static const uint8_t ADV_BT05[] = { 0x05, 0x09, 'B', 'T', '0', '5' };

/* Find My, separated: the long message, all 31 bytes of it. */
static uint8_t g_lost[31];
static const uint8_t *adv_lost(void)
{
    static const uint8_t head[] = { 0x1E, 0xFF, 0x4C, 0x00, 0x12, 0x19, 0x10 };
    memcpy(g_lost, head, sizeof(head));
    for (unsigned i = sizeof(head); i < sizeof(g_lost); i++) {
        g_lost[i] = (uint8_t)(0xA0u + i);
    }
    return g_lost;
}

typedef struct {
    const uint8_t *addr;
    const uint8_t *adv;
    uint8_t len;
} heard_t;

typedef struct {
    pv_state_t s;
    uint32_t acc[PV_SIG_WORDS];
    unsigned sec;            /* seconds listened so far           */
    unsigned max_following;  /* the most the verdict ever claimed */
    pv_band_t max_band;
} walk_t;

static void walk_begin(walk_t *w)
{
    memset(w, 0, sizeof(*w));
    pv_reset(&w->s);
}

/* `secs` seconds somewhere. Every access point of the place is heard each
 * second, each tag every other second, and every twentieth second the
 * window closes and its landscape is handed over. `swept` is how much of
 * each window the receiver spent looking round. */
static void walk_swept(walk_t *w, unsigned secs, const uint32_t *place,
                       const heard_t *tags, unsigned n_tags, uint16_t swept)
{
    for (unsigned k = 0; k < secs; k++, w->sec++) {
        const uint64_t t = (uint64_t)(w->sec + 1u) * SEC;
        for (unsigned i = 0; place && i < PV_SIG_WORDS; i++) {
            w->acc[i] |= place[i];
        }
        if ((w->sec & 1u) == 0u) {
            for (unsigned i = 0; i < n_tags; i++) {
                pv_observe_adv(&w->s, tags[i].addr, 1, -65, tags[i].adv,
                               tags[i].len, t);
            }
        }
        if ((w->sec + 1u) % 20u == 0u) {
            pv_observe_locale_swept(&w->s, w->acc, swept, t);
            memset(w->acc, 0, sizeof(w->acc));
        }
        pv_verdict_t v;
        pv_evaluate(&w->s, t, &v);
        if (v.n_following > w->max_following) {
            w->max_following = v.n_following;
        }
        if (v.band > w->max_band) {
            w->max_band = v.band;
        }
    }
}

static void walk(walk_t *w, unsigned secs, const uint32_t *place,
                 const heard_t *tags, unsigned n_tags)
{
    walk_swept(w, secs, place, tags, n_tags, 1000);
}

static uint64_t walk_now(const walk_t *w)
{
    return (uint64_t)(w->sec + 1u) * SEC;
}

static bool tag_of(const pv_state_t *s, const uint8_t addr[6], pv_tag_t *out)
{
    uint32_t mins = 0;
    for (unsigned i = 0; pv_tag_at(s, i, 0, out, &mins); i++) {
        if (memcmp(out->addr, addr, 6) == 0) {
            return true;
        }
    }
    return false;
}

static unsigned places_of(const pv_state_t *s, const uint8_t addr[6])
{
    pv_tag_t t;
    return tag_of(s, addr, &t) ? t.n_locales : 0xFFu;
}

static const uint8_t A_TILE[6]    = { 0xE4, 0x10, 0x20, 0x30, 0x40, 0x50 };
static const uint8_t A_LOST[6]    = { 0xD1, 0x11, 0x21, 0x31, 0x41, 0x51 };
static const uint8_t A_CARRIED[6] = { 0xC2, 0x12, 0x22, 0x32, 0x42, 0x52 };
static const uint8_t A_PASSER[6]  = { 0xF3, 0x13, 0x23, 0x33, 0x43, 0x53 };
static const uint8_t A_OWN[6]     = { 0x64, 0x14, 0x24, 0x34, 0x44, 0x54 };
static const uint8_t A_TOOL[6]    = { 0x0C, 0xFA, 0x22, 0x35, 0x45, 0x55 };

/* WALKING IN IS NOT BEING FOLLOWED.
 *
 * Five minutes on the street, then a cafe. On the table by the door is a
 * stranger's Tile, and in a bag left under a chair an AirTag that says it is
 * away from its owner. Neither has moved in a week. */
static void test_arriving_somewhere_is_one_place(void)
{
    banner("vigil: a tag that never moved is in one place, however you arrived");
    const heard_t cafe[] = {
        { A_TILE, ADV_TILE, sizeof(ADV_TILE) },
        { A_LOST, adv_lost(), 31 },
    };

    /* On a window boundary, and half-way through a window. */
    for (unsigned late = 0; late <= 10u; late += 10u) {
        walk_t w;
        walk_begin(&w);
        walk(&w, 300u + late, P_STREET, NULL, 0);
        walk(&w, 600, P_CAFE, cafe, 2);

        pv_verdict_t v;
        pv_set_moved(&w.s, true);
        pv_evaluate(&w.s, walk_now(&w), &v);
        CHECK_EQ(v.n_locales, 2);
        CHECK_EQ(v.n_tags, 2);
        CHECK(places_of(&w.s, A_TILE) == 1u,
              "the Tile on the table is credited with %u places (%u s late)",
              places_of(&w.s, A_TILE), late);
        CHECK(places_of(&w.s, A_LOST) == 1u,
              "the bag under the chair is credited with %u places (%u s late)",
              places_of(&w.s, A_LOST), late);
        CHECK(w.max_following == 0u,
              "at some second %u tags were \"with you in two places\"",
              w.max_following);
        CHECK(w.max_band <= PV_BAND_SEEN, "and the band reached %s",
              pv_band_name(w.max_band));
        CHECK(v.band <= PV_BAND_SEEN, "ten minutes later it reads %s (%u)",
              pv_band_name(v.band), v.score);
    }
}

/* NOR IS WALKING OUT. A quiet house with a neighbour's Tile through the
 * wall, then a busy street: the window the door closed in holds a few
 * seconds of the house and a great deal of street, reads as somewhere new,
 * and is one of the two that confirm the street. The Tile was heard in it,
 * from the hall. It was not heard on the street. */
static void test_leaving_somewhere_takes_nothing_along(void)
{
    banner("vigil: a tag left behind is not credited with where you went next");
    static const uint32_t quiet_house[PV_SIG_WORDS] = { 0x000003FFu, 0, 0, 0 };
    const heard_t bag[] = { { A_CARRIED, adv_lost(), 31 } };
    const heard_t both[] = {
        { A_TILE, ADV_TILE, sizeof(ADV_TILE) },
        { A_CARRIED, adv_lost(), 31 },
    };
    walk_t w;
    walk_begin(&w);
    walk(&w, 300, quiet_house, both, 2);
    walk(&w, 6, quiet_house, both, 2); /* the hall, and out of the door */
    walk(&w, 14, P_STREET, bag, 1);
    walk(&w, 300, P_STREET, bag, 1);
    CHECK_EQ(w.s.n_locales, 2u);
    CHECK(places_of(&w.s, A_TILE) == 1u,
          "the neighbour's Tile is credited with %u places", places_of(&w.s, A_TILE));
    CHECK(w.max_following <= 1u, "%u tags were \"with you in two places\"",
          w.max_following);
    /* The one in the bag was heard on the street, and is counted there. */
    CHECK_EQ(places_of(&w.s, A_CARRIED), 2u);
    pv_verdict_t v;
    pv_evaluate(&w.s, walk_now(&w), &v);
    CHECK_EQ(v.n_following, 1);
    CHECK(memcmp(v.worst_addr, A_CARRIED, 6) == 0, "and it is the one named");
}

/* ...AND THE TAG THAT DID COME WITH YOU IS STILL COUNTED, NO LATER THAN
 * BEFORE. Home, the street, a cafe, an office: something in the bag the
 * whole way, and the cafe's own Tile for contrast. */
static void test_a_tag_that_travels_is_still_followed_through_windows(void)
{
    banner("vigil: a tag carried between places is counted in each, on time");
    const heard_t bag[] = { { A_CARRIED, adv_lost(), 31 } };
    const heard_t bag_and_cafe[] = {
        { A_CARRIED, adv_lost(), 31 },
        { A_TILE, ADV_TILE, sizeof(ADV_TILE) },
    };
    walk_t w;
    walk_begin(&w);
    walk(&w, 300, P_HOME, bag, 1);
    CHECK_EQ(places_of(&w.s, A_CARRIED), 1u);

    /* Two windows confirm a place. The tag is in both of them, and is
     * credited with the second place when it is confirmed - not a window
     * later. */
    walk(&w, 40, P_CAFE, bag_and_cafe, 2);
    CHECK_EQ(w.s.n_locales, 2u);
    CHECK(places_of(&w.s, A_CARRIED) == 2u,
          "forty seconds after arriving the carried tag has %u places",
          places_of(&w.s, A_CARRIED));
    walk(&w, 560, P_CAFE, bag_and_cafe, 2);

    pv_verdict_t v;
    pv_evaluate(&w.s, walk_now(&w), &v);
    CHECK_EQ(v.n_following, 1);
    CHECK(v.band == PV_BAND_PERSISTENT, "two places reads %s", pv_band_name(v.band));
    CHECK(memcmp(v.worst_addr, A_CARRIED, 6) == 0, "and names the carried tag");
    CHECK_EQ(places_of(&w.s, A_TILE), 1u);

    walk(&w, 600, P_OFFICE, bag, 1);
    pv_evaluate(&w.s, walk_now(&w), &v);
    CHECK_EQ(places_of(&w.s, A_CARRIED), 3u);
    CHECK(v.band == PV_BAND_FOLLOWING, "three places reads %s (%u)",
          pv_band_name(v.band), v.score);
    CHECK_EQ(v.n_following, 1);
    CHECK_EQ(places_of(&w.s, A_TILE), 1u);
}

/* WINDOWS THAT TURNED OUT TO BE NOWHERE. One window of different neighbours
 * is not a journey; a ride through streets that never repeat is not a place;
 * a window spent camped on one channel is not a picture of anywhere. */
static void test_windows_that_were_nowhere_credit_nowhere(void)
{
    banner("vigil: a sighting belongs to the place its window was judged to be");
    const heard_t home[] = { { A_TILE, ADV_TILE, sizeof(ADV_TILE) } };
    const heard_t mine[] = { { A_CARRIED, adv_lost(), 31 } };
    const heard_t ride[] = {
        { A_CARRIED, adv_lost(), 31 },
        { A_PASSER, ADV_TILE, sizeof(ADV_TILE) },
    };

    /* A flicker: one odd window, then home again. Everything heard in it
     * was heard at home. */
    walk_t w;
    walk_begin(&w);
    walk(&w, 100, P_HOME, home, 1);
    walk(&w, 20, P_STREET, home, 1);
    walk(&w, 100, P_HOME, home, 1);
    CHECK_EQ(w.s.n_locales, 1u);
    CHECK_EQ(places_of(&w.s, A_TILE), 1u);
    CHECK_EQ(w.max_following, 0u);

    /* A ride: four windows, each somewhere else, a fellow passenger's tag
     * heard throughout; then the office. The passenger got off before it
     * and was never there. */
    walk_begin(&w);
    walk(&w, 100, P_HOME, mine, 1);
    static const uint32_t stop[4][PV_SIG_WORDS] = {
        { 0x000003FFu, 0x000003FFu, 0, 0 }, { 0, 0x000FFC00u, 0x000FFC00u, 0 },
        { 0x3FF00000u, 0, 0x3FF00000u, 0 }, { 0x000FFC00u, 0, 0, 0x000003FFu },
    };
    for (unsigned k = 0; k < 4u; k++) {
        walk(&w, 20, stop[k], ride, 2);
    }
    walk(&w, 100, P_OFFICE, mine, 1);
    CHECK_EQ(w.s.n_locales, 2u);
    CHECK(places_of(&w.s, A_PASSER) == 0u,
          "a tag heard only between places is credited with %u of them",
          places_of(&w.s, A_PASSER));
    CHECK_EQ(places_of(&w.s, A_CARRIED), 2u);

    /* A camp: the receiver held on one channel for a minute at home while
     * a neighbour's tag was first heard; then the person leaves. The tag
     * stayed where it was. */
    walk_begin(&w);
    walk(&w, 100, P_HOME, NULL, 0);
    walk_swept(&w, 60, P_HOME, home, 1, 0);
    walk(&w, 100, P_CAFE, NULL, 0);
    CHECK_EQ(w.s.n_locales, 2u);
    CHECK(places_of(&w.s, A_TILE) == 0u,
          "a tag heard only while camped is credited with %u places",
          places_of(&w.s, A_TILE));
    CHECK_EQ(w.max_following, 0u);
}

/* Three places, five minutes in each, one thing heard the whole way. */
static void carry(walk_t *w, const uint8_t addr[6], const uint8_t *adv, uint8_t len)
{
    const heard_t h[] = { { addr, adv, len } };
    walk_begin(w);
    pv_set_moved(&w->s, true);
    walk(w, 300, P_HOME, h, 1);
    walk(w, 300, P_CAFE, h, 1);
    walk(w, 300, P_OFFICE, h, 1);
}

/* A TAG THAT SAYS ITS OWNER IS BESIDE IT.
 *
 * The operator's own AirTag on their keys, their earbuds, a friend's tag in
 * the same car: each is with them in every place by definition, and each
 * says, in its own advertisement, that its owner is near. */
static void test_a_tag_with_its_owner_is_not_following(void)
{
    banner("vigil: a tag that says its owner is near is listed, not accused");
    static const struct {
        const char *what;
        const uint8_t *adv;
        uint8_t len;
    } own[] = {
        { "Find My, owner near", ADV_NEAR, sizeof(ADV_NEAR) },
        { "earbuds in use", ADV_BUDS, sizeof(ADV_BUDS) },
        { "DULT, Apple, owner near", ADV_DULT_APPLE_NEAR, sizeof(ADV_DULT_APPLE_NEAR) },
        { "DULT, other network, owner near", ADV_DULT_OTHER_NEAR,
          sizeof(ADV_DULT_OTHER_NEAR) },
    };
    for (unsigned i = 0; i < sizeof(own) / sizeof(own[0]); i++) {
        walk_t w;
        carry(&w, A_OWN, own[i].adv, own[i].len);
        pv_verdict_t v;
        pv_evaluate(&w.s, walk_now(&w), &v);
        CHECK(w.max_band <= PV_BAND_SEEN, "%s reached %s", own[i].what,
              pv_band_name(w.max_band));
        CHECK(v.n_following == 0u, "%s counted as following (%u)", own[i].what,
              v.n_following);
        /* Not hidden: still a tag, still on the list, with its places. */
        CHECK_EQ(v.n_tags, 1);
        CHECK(places_of(&w.s, A_OWN) == 3u, "%s is listed with %u places",
              own[i].what, places_of(&w.s, A_OWN));
        CHECK(memcmp(v.worst_addr, A_OWN, 6) == 0, "and is the tag named");
        /* And the screen is told which kind it is, so it can say so. */
        pv_tag_t t;
        CHECK(tag_of(&w.s, A_OWN, &t) && t.owner_near, "%s: the claim is not kept",
              own[i].what);
        CHECK(!pv_tag_is_follower(&t), "%s is a follower by the engine's own test",
              own[i].what);
        CHECK_EQ(v.n_owner_near, 1);
        CHECK((v.notes & PV_NOTE_OWNER_NEAR) != 0, "%s: nothing says why it is quiet",
              own[i].what);
        CHECK(v.score <= PV_OWNER_NEAR_CAP, "%s scored %u", own[i].what, v.score);
        CHECK(v.band == PV_BAND_SEEN, "%s reads %s, not seen", own[i].what,
              pv_band_name(v.band));
    }

    /* ITS PLACES DO NOT HOLD THE TABLE EITHER. A tag beside its owner takes
     * a new address every quarter of an hour, and each of those is another
     * entry that has been "in two places" by the end of a day. If they were
     * kept as evidence, the table would be full of the operator's own keys
     * and the tag that starts following them that evening could not be
     * written down at all. */
    {
        static uint8_t addrs[PV_MAX_TAGS][6];
        static heard_t own_all[PV_MAX_TAGS];
        for (unsigned i = 0; i < PV_MAX_TAGS; i++) {
            const uint8_t a[6] = { 0x60, 0x77, 0x01, 0x02, 0x03, (uint8_t)i };
            memcpy(addrs[i], a, 6);
            own_all[i].addr = addrs[i];
            own_all[i].adv = ADV_NEAR;
            own_all[i].len = sizeof(ADV_NEAR);
        }
        const heard_t planted[] = { { A_CARRIED, adv_lost(), 31 } };
        walk_t w;
        walk_begin(&w);
        pv_set_moved(&w.s, true);
        walk(&w, 300, P_HOME, own_all, PV_MAX_TAGS);
        walk(&w, 300, P_CAFE, own_all, PV_MAX_TAGS);
        pv_verdict_t v;
        pv_evaluate(&w.s, walk_now(&w), &v);
        CHECK_EQ(v.n_tags, PV_MAX_TAGS);
        CHECK_EQ(v.n_following, 0);
        CHECK(v.band <= PV_BAND_SEEN, "a table of own tags reads %s", pv_band_name(v.band));
        walk(&w, 300, P_CAFE, planted, 1);
        walk(&w, 300, P_OFFICE, planted, 1);
        walk(&w, 300, P_STREET, planted, 1);
        pv_evaluate(&w.s, walk_now(&w), &v);
        CHECK(places_of(&w.s, A_CARRIED) == 3u,
              "a planted tag found the table full of own tags (%u places)",
              places_of(&w.s, A_CARRIED));
        CHECK(v.band == PV_BAND_FOLLOWING, "and reads %s", pv_band_name(v.band));
        CHECK_EQ(v.n_following, 1);
    }
}

/* THE CLAIM IS NARROW, AND A TRACKER THAT IS ANYTHING ELSE KEEPS ITS SCORE. */
static void test_only_the_stated_claim_is_believed(void)
{
    banner("vigil: nothing short of the owner-near statement earns the allowance");
    /* A Find My message of some other length, and one cut short: neither is
     * the published "owner near" message. */
    static const uint8_t odd_len[] = { 0x08, 0xFF, 0x4C, 0x00, 0x12, 0x03, 0x24, 0x02, 0x00 };
    static const uint8_t cut[] = { 0x05, 0xFF, 0x4C, 0x00, 0x12, 0x02 };
    /* Owner near, and a second tracker signature in the same frame. */
    static const uint8_t near_and_tile[] = { 0x07, 0xFF, 0x4C, 0x00, 0x12, 0x02, 0x24, 0x02,
                                             0x03, 0x03, 0xED, 0xFE };
    static const struct {
        const char *what;
        const uint8_t *adv;
        uint8_t len;
    } real[] = {
        { "Find My, separated", NULL, 31 },
        { "DULT, separated", ADV_DULT_AWAY, sizeof(ADV_DULT_AWAY) },
        { "DULT, no owner byte", ADV_DULT_NO_OWNER, sizeof(ADV_DULT_NO_OWNER) },
        { "Find My, odd length", odd_len, sizeof(odd_len) },
        { "Find My, cut short", cut, sizeof(cut) },
        { "owner near beside a Tile service", near_and_tile, sizeof(near_and_tile) },
        { "a Tile", ADV_TILE, sizeof(ADV_TILE) },
    };
    for (unsigned i = 0; i < sizeof(real) / sizeof(real[0]); i++) {
        walk_t w;
        carry(&w, A_CARRIED, real[i].adv ? real[i].adv : adv_lost(), real[i].len);
        pv_verdict_t v;
        pv_evaluate(&w.s, walk_now(&w), &v);
        CHECK(v.band == PV_BAND_FOLLOWING, "%s across three places reads %s (%u)",
              real[i].what, pv_band_name(v.band), v.score);
        CHECK_EQ(v.n_following, 1);
        CHECK_EQ(v.n_owner_near, 0);
        CHECK((v.notes & PV_NOTE_OWNER_NEAR) == 0, "%s was noted as with its owner",
              real[i].what);
    }

    /* A tag that said "owner near" at home and says "separated" from the
     * cafe on: every place counts, including the first. */
    {
        const heard_t near[] = { { A_CARRIED, ADV_NEAR, sizeof(ADV_NEAR) } };
        const heard_t lost[] = { { A_CARRIED, adv_lost(), 31 } };
        walk_t w;
        walk_begin(&w);
        walk(&w, 300, P_HOME, near, 1);
        walk(&w, 300, P_CAFE, lost, 1);
        walk(&w, 300, P_OFFICE, lost, 1);
        pv_verdict_t v;
        pv_evaluate(&w.s, walk_now(&w), &v);
        CHECK(v.band == PV_BAND_FOLLOWING, "near then separated reads %s",
              pv_band_name(v.band));
        CHECK_EQ(v.worst_locales, 3);
        /* ...and it does not get the allowance back by saying "near" again. */
        walk(&w, 300, P_STREET, near, 1);
        pv_evaluate(&w.s, walk_now(&w), &v);
        CHECK(v.band == PV_BAND_FOLLOWING, "and near again after that reads %s",
              pv_band_name(v.band));
    }
    /* The same for a tag that drops the claim without saying "separated". */
    {
        const heard_t near[] = { { A_CARRIED, ADV_DULT_OTHER_NEAR,
                                   sizeof(ADV_DULT_OTHER_NEAR) } };
        const heard_t bare[] = { { A_CARRIED, ADV_DULT_NO_OWNER,
                                   sizeof(ADV_DULT_NO_OWNER) } };
        walk_t w;
        walk_begin(&w);
        walk(&w, 300, P_HOME, near, 1);
        walk(&w, 300, P_CAFE, bare, 1);
        walk(&w, 300, P_OFFICE, near, 1);
        pv_verdict_t v;
        pv_evaluate(&w.s, walk_now(&w), &v);
        CHECK(v.band == PV_BAND_FOLLOWING, "a claim made and dropped reads %s",
              pv_band_name(v.band));
    }

    /* The operator's own tag in the same pocket does not hide the other
     * one, and is not counted with it. */
    {
        const heard_t both[] = {
            { A_OWN, ADV_NEAR, sizeof(ADV_NEAR) },
            { A_CARRIED, adv_lost(), 31 },
        };
        walk_t w;
        walk_begin(&w);
        walk(&w, 300, P_HOME, both, 2);
        walk(&w, 300, P_CAFE, both, 2);
        walk(&w, 300, P_OFFICE, both, 2);
        pv_verdict_t v;
        pv_evaluate(&w.s, walk_now(&w), &v);
        CHECK(v.band == PV_BAND_FOLLOWING, "with an own tag alongside it reads %s",
              pv_band_name(v.band));
        CHECK_EQ(v.n_following, 1);
        CHECK_EQ(v.n_tags, 2);
        CHECK(memcmp(v.worst_addr, A_CARRIED, 6) == 0, "the separated tag is the one named");
        pv_tag_t first;
        uint32_t mins = 0;
        CHECK(pv_tag_at(&w.s, 0, 0, &first, &mins) &&
              memcmp(first.addr, A_CARRIED, 6) == 0,
              "and it heads the list, above the tag that is with its owner");
    }
}

/* A FLIPPER IN A POCKET AND A SERIAL MODULE IN A PROJECT BOX ARE NOT TAGS. */
static void test_a_tool_is_noted_not_tabled(void)
{
    banner("vigil: a Flipper or a serial bridge is noted, never scored as a tag");
    static const struct {
        const char *what;
        const uint8_t *adv;
        uint8_t len;
        uint8_t note;
    } tool[] = {
        { "Flipper Zero", ADV_FLIPPER, sizeof(ADV_FLIPPER), PV_NOTE_FLIPPER },
        { "JDY-23", ADV_JDY, sizeof(ADV_JDY), PV_NOTE_SERIAL },
        { "BT05", ADV_BT05, sizeof(ADV_BT05), PV_NOTE_SERIAL },
    };
    for (unsigned i = 0; i < sizeof(tool) / sizeof(tool[0]); i++) {
        walk_t w;
        carry(&w, A_TOOL, tool[i].adv, tool[i].len);
        pv_verdict_t v;
        pv_evaluate(&w.s, walk_now(&w), &v);
        CHECK(v.n_tags == 0u, "%s counted as %u trackers", tool[i].what, v.n_tags);
        CHECK(v.n_following == 0u, "%s counted as following", tool[i].what);
        CHECK(w.max_band == PV_BAND_QUIET, "%s reached %s", tool[i].what,
              pv_band_name(w.max_band));
        pv_tag_t t;
        CHECK(!tag_of(&w.s, A_TOOL, &t), "%s is in the tag list as \"%s\"",
              tool[i].what, pv_kind_name(t.kind));
        /* Worth knowing, and said so - while it is here. */
        CHECK((v.notes & tool[i].note) != 0, "%s in range is not noted", tool[i].what);
        CHECK((v.notes & (PV_NOTE_FLIPPER | PV_NOTE_SERIAL)) == tool[i].note,
              "%s raised the wrong note (%02x)", tool[i].what, v.notes);
        pv_evaluate(&w.s, walk_now(&w) + 600u * SEC, &v);
        CHECK((v.notes & tool[i].note) == 0,
              "%s is still \"in the room\" ten minutes after it was last heard",
              tool[i].what);
    }

    /* The notes are read as single bits; two sharing one would make one
     * sentence announce the other. */
    {
        static const uint8_t bits[] = {
            PV_NOTE_ROTATION, PV_NOTE_ONE_PLACE, PV_NOTE_FULL, PV_NOTE_KNOWN,
            PV_NOTE_FLIPPER,  PV_NOTE_SERIAL,    PV_NOTE_SHORT, PV_NOTE_OWNER_NEAR,
        };
        unsigned all = 0;
        for (unsigned i = 0; i < sizeof(bits); i++) {
            CHECK(bits[i] && (bits[i] & (bits[i] - 1u)) == 0, "note %u is one bit", i);
            CHECK((all & bits[i]) == 0, "note %u shares a bit with another", i);
            all |= bits[i];
        }
    }

    /* The tag in the same pocket is still a tag, and one that borrows a
     * Flipper's name is still what its other bytes say it is. */
    {
        const heard_t both[] = {
            { A_TOOL, ADV_FLIPPER, sizeof(ADV_FLIPPER) },
            { A_CARRIED, adv_lost(), 31 },
        };
        walk_t w;
        walk_begin(&w);
        walk(&w, 300, P_HOME, both, 2);
        walk(&w, 300, P_CAFE, both, 2);
        walk(&w, 300, P_OFFICE, both, 2);
        pv_verdict_t v;
        pv_evaluate(&w.s, walk_now(&w), &v);
        CHECK(v.band == PV_BAND_FOLLOWING, "a tag beside a Flipper reads %s",
              pv_band_name(v.band));
        CHECK_EQ(v.n_tags, 1);
        CHECK(v.notes & PV_NOTE_FLIPPER, "and the Flipper is noted as well");

        static const uint8_t named[] = { 0x08, 0x09, 'F', 'l', 'i', 'p', 'p', 'e', 'r',
                                         0x03, 0x16, 0xED, 0xFE };
        carry(&w, A_CARRIED, named, sizeof(named));
        pv_evaluate(&w.s, walk_now(&w), &v);
        CHECK(v.band == PV_BAND_FOLLOWING, "a Tile calling itself a Flipper reads %s",
              pv_band_name(v.band));
    }
}

/* ---- Roster ------------------------------------------------------------ */

#define RT0 5000000ull

static const rd_device_t *dev_of(const rd_roster_t *r, const uint8_t mac[6])
{
    for (unsigned i = 0; i < r->n; i++) {
        if (r->dev[i].in_use && memcmp(r->dev[i].mac, mac, 6) == 0) {
            return &r->dev[i];
        }
    }
    return NULL;
}

/* A RANDOM ADDRESS IS THREE KINDS, AND ONE OF THEM NEVER CHANGES.
 *
 * The two bits at the top of a random Bluetooth address say which: 11 is
 * static, kept for as long as the device is powered and in practice for its
 * life; 01 and 00 are the private kinds that rotate. A fitness band on a
 * static address is exactly as easy to follow as one on a public address. */
static void test_a_static_address_does_not_rotate(void)
{
    banner("roster: a static random address is fixed, and said to be");
    rd_roster_t r;
    rd_reset(&r);
    static const uint8_t a_static[6] = { 0xE4, 0x01, 0x02, 0x03, 0x04, 0x05 };
    static const uint8_t a_rpa[6]    = { 0x5B, 0x01, 0x02, 0x03, 0x04, 0x05 };
    static const uint8_t a_nrpa[6]   = { 0x1B, 0x01, 0x02, 0x03, 0x04, 0x05 };
    static const uint8_t a_public[6] = { 0x3C, 0x06, 0x30, 0x03, 0x04, 0x05 };
    rd_observe_ble(&r, a_static, true, NULL, 0, NULL, 0, -50, RT0);
    rd_observe_ble(&r, a_rpa, true, NULL, 0, NULL, 0, -50, RT0);
    rd_observe_ble(&r, a_nrpa, true, NULL, 0, NULL, 0, -50, RT0);
    rd_observe_ble(&r, a_public, false, NULL, 0, NULL, 0, -50, RT0);
    const rd_device_t *st = dev_of(&r, a_static), *rpa = dev_of(&r, a_rpa);
    const rd_device_t *nr = dev_of(&r, a_nrpa), *pub = dev_of(&r, a_public);
    CHECK(st && rpa && nr && pub, "all four are on the roster");
    if (!st || !rpa || !nr || !pub) {
        return;
    }
    CHECK((st->exposure & RD_EXP_FIXED_MAC) != 0,
          "a static random address is not flagged as a fixed one");
    CHECK(rd_exposure_tag(st) && strcmp(rd_exposure_tag(st), "fixed MAC") == 0,
          "and its row does not say so");
    /* It is still not a manufacturer's address: no maker is read out of it. */
    CHECK(st->vendor == NULL, "a static random address was given a maker");
    CHECK(st->randomised_mac, "a static random address is still a random one");
    CHECK(st->static_addr, "the static kind is not told apart");
    CHECK(!rpa->static_addr && !nr->static_addr && !pub->static_addr,
          "an address that is not static was marked as one");
    /* The two that do rotate are left alone, and so is the public one. */
    CHECK((rpa->exposure & RD_EXP_FIXED_MAC) == 0, "a resolvable address was called fixed");
    CHECK((nr->exposure & RD_EXP_FIXED_MAC) == 0, "a non-resolvable address was called fixed");
    CHECK(rd_exposure_tag(rpa) == NULL, "a rotating address shows an exposure");
    CHECK((pub->exposure & RD_EXP_FIXED_MAC) != 0, "a public address is fixed");
    CHECK(pub->vendor != NULL, "and keeps its maker");
}

/* WHAT A DEVICE IS CALLED MUST NOT DEPEND ON WHICH ADVERT CAME FIRST, AND A
 * DEVICE THAT SAID WHAT IT IS HAS NOT SAID "WEARABLE". */
static void test_the_class_is_what_the_device_said(void)
{
    banner("roster: a stated appearance is believed, in any order, and never guessed over");
    rd_roster_t r;
    rd_reset(&r);
    static const uint8_t a1[6] = { 0x5A, 0, 0, 0, 0, 0x01 };
    static const uint8_t a2[6] = { 0x5A, 0, 0, 0, 0, 0x02 };
    static const uint8_t a3[6] = { 0x5A, 0, 0, 0, 0, 0x03 };
    static const uint8_t a4[6] = { 0x5A, 0, 0, 0, 0, 0x04 };

    /* Appearance in the first advert heard, and in the second. */
    rd_observe_ble(&r, a1, true, NULL, 0x0080, NULL, 0, -50, RT0);
    rd_observe_ble(&r, a1, true, NULL, 0, NULL, 0, -50, RT0 + 1);
    rd_observe_ble(&r, a2, true, NULL, 0, NULL, 0, -50, RT0);
    CHECK(dev_of(&r, a2)->klass == RD_WEARABLE,
          "with nothing stated a Bluetooth-only device is assumed a wearable");
    rd_observe_ble(&r, a2, true, NULL, 0x0080, NULL, 0, -50, RT0 + 1);
    rd_observe_ble(&r, a2, true, NULL, 0, NULL, 0, -50, RT0 + 2);
    CHECK(dev_of(&r, a1)->klass == RD_COMPUTER, "appearance heard first: %s",
          rd_class_name(dev_of(&r, a1)->klass));
    CHECK(dev_of(&r, a2)->klass == RD_COMPUTER, "appearance heard second: %s",
          rd_class_name(dev_of(&r, a2)->klass));

    /* Categories the table has no class for. Each is the device saying it
     * is something else. */
    static const struct {
        uint16_t app;
        const char *what;
    } other[] = {
        { 0x03C1, "keyboard" },     { 0x03C2, "mouse" },
        { 0x0200, "tag" },          { 0x0540, "sensor" },
        { 0x0580, "light fixture" },{ 0x0840, "audio sink" },
        { 0x0A00, "display" },      { 0x0C80, "weight scale" },
    };
    for (unsigned i = 0; i < sizeof(other) / sizeof(other[0]); i++) {
        const uint8_t a[6] = { 0x5A, 0, 0, 0, 1, (uint8_t)i };
        rd_observe_ble(&r, a, true, NULL, other[i].app, NULL, 0, -50, RT0);
        CHECK(dev_of(&r, a)->klass == RD_UNKNOWN, "a %s (%04X) is called \"%s\"",
              other[i].what, other[i].app, rd_class_name(dev_of(&r, a)->klass));
        /* Nor does its next advert, without the appearance, make it one. */
        rd_observe_ble(&r, a, true, NULL, 0, NULL, 0, -50, RT0 + 1);
        CHECK(dev_of(&r, a)->klass == RD_UNKNOWN, "a %s is \"%s\" one advert later",
              other[i].what, rd_class_name(dev_of(&r, a)->klass));
    }
    /* Assumed a wearable, then it says it is a keyboard: the assumption goes. */
    rd_observe_ble(&r, a3, true, NULL, 0, NULL, 0, -50, RT0);
    rd_observe_ble(&r, a3, true, NULL, 0x03C1, NULL, 0, -50, RT0 + 1);
    CHECK(dev_of(&r, a3)->klass == RD_UNKNOWN, "an assumed wearable that says keyboard is \"%s\"",
          rd_class_name(dev_of(&r, a3)->klass));
    /* A class the device stated is not replaced by a later unlisted one. */
    rd_observe_ble(&r, a4, true, NULL, 0x00C0, NULL, 0, -50, RT0);
    rd_observe_ble(&r, a4, true, NULL, 0x03C1, NULL, 0, -50, RT0 + 1);
    rd_observe_ble(&r, a4, true, NULL, 0, NULL, 0, -50, RT0 + 2);
    CHECK(dev_of(&r, a4)->klass == RD_WEARABLE, "a watch stays a watch (%s)",
          rd_class_name(dev_of(&r, a4)->klass));
    /* And a maker's address still decides when the device is on one. */
    static const uint8_t apple[6] = { 0x3C, 0x06, 0x30, 0, 0, 0x09 };
    rd_observe_ble(&r, apple, false, NULL, 0x03C1, NULL, 0, -50, RT0);
    CHECK(dev_of(&r, apple)->klass == rd_class_of_oui(apple),
          "a public address keeps its maker's class");
}

/* ---- the findings book ------------------------------------------------- */

static bool file_tag(psg_t *b, uint8_t id, bool following, uint64_t now)
{
    const uint8_t a[6] = { 0xC4, 0x11, 0x22, 0x33, 0x44, id };
    return psg_note(b, PCAT_TRACKER, following ? PH_CONF_HIGH : PH_CONF_LOW,
                    following ? "Find My following you" : "Find My nearby", a, now);
}

static bool in_book(const psg_t *b, uint8_t id)
{
    const uint8_t a[6] = { 0xC4, 0x11, 0x22, 0x33, 0x44, id };
    return psg_find(b, PCAT_TRACKER, NULL, a) >= 0;
}

/* A DAY OF OTHER PEOPLE'S TAGS MUST NOT SHUT OUT THE ONE THAT FOLLOWS. */
static void test_a_full_book_takes_the_follower(void)
{
    banner("book: full of bystanders' tags, it still files the one following you");
    psg_t b;
    psg_reset(&b, 0);
    for (unsigned i = 0; i < PSG_MAX; i++) {
        CHECK(file_tag(&b, (uint8_t)i, false, (uint64_t)(i + 1u) * 900u * SEC),
              "bystander %u is filed", i);
    }
    /* Tag 3 is still about; it is noted again and is no longer the stalest. */
    file_tag(&b, 3, false, 40000u * SEC);
    file_tag(&b, 0, false, 40001u * SEC);

    /* One more bystander: an equal thing, and it is still refused. */
    CHECK(!file_tag(&b, 100, false, 41000u * SEC), "an equal thing was let in");
    CHECK(b.full, "and the book says it is full");
    CHECK(!in_book(&b, 100), "the 33rd bystander is not in the book");
    CHECK_EQ(b.n, PSG_MAX);

    /* The one that matters. Refused as a bystander like any other... */
    CHECK(!file_tag(&b, 200, false, 42000u * SEC), "nearby: an equal thing");
    /* ...and filed the moment it is graded "following you". */
    CHECK(file_tag(&b, 200, true, 43000u * SEC),
          "a tag graded \"following you\" was refused by a full book");
    CHECK(in_book(&b, 200), "and is not in the book");
    CHECK(psg_unacked(&b, PCAT_TRACKER, PH_FILTER_DEFAULT),
          "so there is nothing for the alert to announce");
    const psg_item_t *w = psg_worst(&b, PH_FILTER_DEFAULT);
    CHECK(w && w->cat == PCAT_TRACKER && w->conf == PH_CONF_HIGH && w->alerted_us == 0,
          "nor a sentence for the front page");
    CHECK_EQ(b.n, PSG_MAX);
    CHECK(b.full, "the book is still full, and still says so");

    /* The stalest bystander made way: tag 1, since 0 and 3 were heard since. */
    CHECK(!in_book(&b, 1), "the longest-unheard bystander is still in the book");
    CHECK(in_book(&b, 0) && in_book(&b, 3) && in_book(&b, 2),
          "a bystander heard more recently went instead");
    unsigned reused = 0;
    for (unsigned i = 0; i < b.n; i++) {
        reused += b.it[i].gen ? 1u : 0u;
    }
    CHECK_EQ(reused, 1);

    /* The bystander it displaced is noted again a moment later, as it will
     * be while it is still in range. It does not take the place back. */
    CHECK(!file_tag(&b, 1, false, 43001u * SEC), "the displaced bystander came back");
    CHECK(in_book(&b, 200), "and pushed the follower out");
}

static void test_a_full_book_keeps_what_is_certain(void)
{
    banner("book: equal rank gives way only to something surer, or already seen");
    psg_t b;
    psg_reset(&b, 0);
    /* Thirty-two tags, every one of them following. */
    for (unsigned i = 0; i < PSG_MAX; i++) {
        file_tag(&b, (uint8_t)i, true, (uint64_t)(i + 1u) * SEC);
    }
    CHECK(!file_tag(&b, 100, true, 100u * SEC), "a certain entry was displaced by its equal");
    CHECK(!file_tag(&b, 101, false, 101u * SEC), "a certain entry was displaced by a guess");
    for (unsigned i = 0; i < PSG_MAX; i++) {
        CHECK(in_book(&b, (uint8_t)i), "follower %u is no longer in the book", i);
    }
    CHECK(b.full, "refusing is still reported");

    /* A tag that is merely nearby does not displace a camera: rank comes
     * first, as it did. One that is FOLLOWING does - it ranks above a camera
     * now (test_a_following_tracker_outranks_a_camera), where it used to be
     * refused by a book of guesses at cameras. */
    psg_reset(&b, 0);
    for (unsigned i = 0; i < PSG_MAX; i++) {
        const uint8_t a[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, (uint8_t)i };
        psg_note(&b, PCAT_CAMERA, PH_CONF_LOW, "a camera, perhaps", a, (i + 1u) * SEC);
    }
    CHECK(!file_tag(&b, 201, false, 99u * SEC), "a tag merely nearby displaced a camera");
    CHECK(file_tag(&b, 200, true, 100u * SEC),
          "a tag that is following was refused for a book of guesses at cameras");
    /* A camera the registry confirms does displace a guess at one. */
    {
        const uint8_t a[6] = { 0x00, 0x11, 0x22, 0x33, 0x55, 0x01 };
        CHECK(psg_note(&b, PCAT_CAMERA, PH_CONF_HIGH, "Axon body camera", a, 101u * SEC),
              "a confirmed camera was refused for a book of guesses");
        CHECK(psg_count(&b, PCAT_CAMERA, PH_CONF_HIGH) == 1u, "and is not counted");
    }

    /* Attacks: one the operator has acknowledged makes way for a new one;
     * one they have not seen does not make way for a lesser. */
    psg_reset(&b, 0);
    for (unsigned i = 0; i < PSG_MAX; i++) {
        char nm[PSG_NAME];
        snprintf(nm, sizeof(nm), "Deauth: net%u", i);
        psg_note(&b, PCAT_ATTACK, PH_CONF_HIGH, nm, NULL, (i + 1u) * SEC);
    }
    CHECK(!psg_note(&b, PCAT_ATTACK, PH_CONF_MED, "Possible: another", NULL, 100u * SEC),
          "an unseen certain attack made way for a possible one");
    CHECK(!psg_note(&b, PCAT_ATTACK, PH_CONF_HIGH, "Deauth: another", NULL, 101u * SEC),
          "an unseen certain attack made way for its equal");
    psg_acknowledge(&b);
    CHECK(psg_note(&b, PCAT_ATTACK, PH_CONF_HIGH, "Deauth: another", NULL, 102u * SEC),
          "a new attack was refused by a book of acknowledged ones");
    CHECK(psg_find(&b, PCAT_ATTACK, "Deauth: net0", NULL) < 0,
          "and the stalest acknowledged one is still there");
    CHECK(psg_unacked(&b, PCAT_ATTACK, PH_FILTER_DEFAULT), "the new one is unacknowledged");
}

/* ---- motion ------------------------------------------------------------ */

static uint32_t g_lcg = 12345u;
static int jitter(int amp)
{
    g_lcg = g_lcg * 1664525u + 1013904223u;
    return (int)((g_lcg >> 16) % (2u * (unsigned)amp + 1u)) - amp;
}

/* `secs` seconds lying still at 50 Hz, reading `mg` with a little noise. */
static uint64_t lie_still(pm_engine_t *e, uint64_t t, unsigned secs, int mg)
{
    for (unsigned i = 0; i < secs * 50u; i++, t += 20000ull) {
        pm_observe(e, 0, 0, mg + jitter(6), t);
    }
    return t;
}

/* A DEVICE PUT DOWN HAS STOPPED, WHATEVER IT READ WHEN IT WAS PICKED UP. */
static void test_gravity_settles_on_what_it_reads(void)
{
    banner("motion: the gravity estimate reaches the reading, so a desk is a desk");
    pm_engine_t e = { 0 };
    pm_verdict_t v;

    /* Switched on in a hand - the first sample reads 1.08 g - then put on a
     * desk and not touched. */
    pm_reset(&e);
    pm_set_present(&e, true);
    uint64_t t = 1000000ull;
    pm_observe(&e, 0, 0, 1080, t);
    t += 20000ull;
    t = lie_still(&e, t, 120, 1000);
    pm_evaluate(&e, t, &v);
    CHECK(e.gravity_mg >= 995 && e.gravity_mg <= 1005,
          "two minutes on a desk and gravity is still read as %d mg", (int)e.gravity_mg);
    CHECK(v.state == PM_STILL, "it reads %s", pm_state_name(v.state));
    CHECK(v.still_for_s >= 100u, "and has been still for %u s of 120",
          (unsigned)v.still_for_s);
    CHECK(!pm_has_travelled(&e, e.steps), "a device lying on a desk has \"travelled\"");
    t = lie_still(&e, t, 3600, 1000);
    pm_evaluate(&e, t, &v);
    CHECK(!pm_has_travelled(&e, e.steps), "and still has an hour later");
    CHECK(v.still_for_s >= 3600u, "still for %u s after an hour", (unsigned)v.still_for_s);

    /* Booted at rest, picked up once and turned over, put down again. */
    pm_reset(&e);
    pm_set_present(&e, true);
    t = lie_still(&e, 1000000ull, 30, 1000);
    for (unsigned i = 0; i < 110u; i++, t += 20000ull) {
        pm_observe(&e, 0, 0, 1150 + (int)(300.0 * sin((double)i * 0.31)), t);
    }
    const uint32_t mark = e.steps;
    t = lie_still(&e, t, 120, 1000);
    pm_evaluate(&e, t, &v);
    CHECK(v.state == PM_STILL && v.still_for_s >= 100u,
          "put down two minutes ago: %s, still for %u s", pm_state_name(v.state),
          (unsigned)v.still_for_s);
    CHECK(!pm_has_travelled(&e, mark), "picked up once and put down is \"travelling\"");

    /* The reading itself drifts - tilt, temperature - by less than the old
     * filter could follow. The estimate goes with it. */
    pm_reset(&e);
    pm_set_present(&e, true);
    t = lie_still(&e, 1000000ull, 5, 1000);
    t = lie_still(&e, t, 120, 1050);
    CHECK(e.gravity_mg >= 1045 && e.gravity_mg <= 1055,
          "the reading moved to 1050 mg and the estimate is %d", (int)e.gravity_mg);
    t = lie_still(&e, t, 120, 960);
    CHECK(e.gravity_mg >= 955 && e.gravity_mg <= 965,
          "and down to 960 mg, estimate %d", (int)e.gravity_mg);
    pm_evaluate(&e, t, &v);
    CHECK(v.state == PM_STILL && !pm_has_travelled(&e, e.steps),
          "and none of that was movement");
}

/* ...AND MOVEMENT IS STILL MOVEMENT. A walk counts its steps and a ride
 * opens the gate exactly as before; the estimate being right must not make
 * either quieter. */
static void test_gravity_fix_keeps_real_movement(void)
{
    banner("motion: a walk and a ride still count with the estimate corrected");
    pm_engine_t e = { 0 };
    pm_reset(&e);
    pm_set_present(&e, true);
    uint64_t t = 1000000ull;
    pm_observe(&e, 0, 0, 1080, t); /* the same bad start */
    t += 20000ull;
    t = lie_still(&e, t, 60, 1000);
    const uint32_t mark = e.steps;
    /* Half a minute of walking at 1.8 steps a second. */
    for (unsigned i = 0; i < 30u * 50u; i++, t += 20000ull) {
        const double s = (double)i / 50.0;
        pm_observe(&e, 0, 0, 1000 + (int)(320.0 * sin(2.0 * M_PI * 1.8 * s)) + jitter(6), t);
    }
    pm_verdict_t v;
    pm_evaluate(&e, t, &v);
    CHECK(v.state == PM_WALKING, "a walk reads %s", pm_state_name(v.state));
    CHECK(e.steps - mark >= 40u && e.steps - mark <= 60u, "and counts %u steps",
          (unsigned)(e.steps - mark));
    CHECK(pm_has_travelled(&e, mark), "which is travelling");

    /* Two minutes of road shake with no rhythm in it. */
    pm_reset(&e);
    pm_set_present(&e, true);
    t = lie_still(&e, 1000000ull, 30, 1000);
    const uint32_t mark2 = e.steps;
    for (unsigned i = 0; i < 120u * 50u; i++, t += 20000ull) {
        pm_observe(&e, 0, 0, 1000 + jitter(150), t);
    }
    CHECK(pm_has_travelled(&e, mark2), "a two-minute ride is not going anywhere");
    t = lie_still(&e, t, 60, 1000);
    CHECK(!pm_has_travelled(&e, mark2), "parked, and still \"travelling\"");
}

void test_fix_tags(void)
{
    test_arriving_somewhere_is_one_place();
    test_leaving_somewhere_takes_nothing_along();
    test_a_tag_that_travels_is_still_followed_through_windows();
    test_windows_that_were_nowhere_credit_nowhere();
    test_a_tag_with_its_owner_is_not_following();
    test_only_the_stated_claim_is_believed();
    test_a_tool_is_noted_not_tabled();
    test_a_static_address_does_not_rotate();
    test_the_class_is_what_the_device_said();
    test_a_full_book_takes_the_follower();
    test_a_full_book_keeps_what_is_certain();
    test_gravity_settles_on_what_it_reads();
    test_gravity_fix_keeps_real_movement();
}

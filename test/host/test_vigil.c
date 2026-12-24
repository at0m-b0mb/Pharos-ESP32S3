/* Pharos host tests, part fourteen: Vigil - is a tracker travelling with you?
 *
 * The two tests that matter most are refusals. A café full of other people's
 * AirTags must not alarm, and nothing may reach the top band until the tracker
 * has survived an actual change of place. For this subject a false positive
 * frightens somebody and a false negative reassures them wrongly, so both
 * directions are asserted explicitly.
 */
#include "pharos_vigil.h"
#include "test_support.h"

#define MIN (60ull * 1000000ull)

/* ---- payload builders ------------------------------------------------- */

/* Apple Find My, as the two advertisements really are.
 *
 * Near its owner a tag sends the short one: type 0x12, length 2, a status
 * byte and a hint. Away from its owner it sends the long one: length 0x19,
 * a status byte, 22 bytes of public key, two key bits and a hint - 31 bytes
 * on the air, the most one advertisement holds. The LENGTH is what says
 * which. The nearby one is built here with status 0x04, "the owner connected
 * in the last fifteen minutes", because that bit is what this engine used to
 * read as "separated". */
static uint8_t g_buf[32];

static uint8_t mk_findmy(bool separated)
{
    uint8_t i = 0;
    g_buf[i++] = separated ? 0x1E : 0x07; /* length of this AD structure */
    g_buf[i++] = 0xFF;       /* manufacturer specific       */
    g_buf[i++] = 0x4C;       /* Apple, little-endian        */
    g_buf[i++] = 0x00;
    g_buf[i++] = 0x12;       /* Find My                     */
    if (!separated) {
        g_buf[i++] = 0x02;   /* payload length: nearby      */
        g_buf[i++] = 0x04;   /* status: owner seen lately   */
        g_buf[i++] = 0x00;
        return i;
    }
    g_buf[i++] = 0x19;       /* payload length: separated   */
    g_buf[i++] = 0x10;       /* status: battery, no owner   */
    for (unsigned k = 0; k < 24u; k++) {
        g_buf[i++] = (uint8_t)(0xA0u + k); /* key, bits, hint */
    }
    return i;
}

static uint8_t mk_service(uint16_t uuid)
{
    uint8_t i = 0;
    g_buf[i++] = 0x03;
    g_buf[i++] = 0x16;                    /* service data, 16-bit UUID */
    g_buf[i++] = (uint8_t)(uuid & 0xFF);
    g_buf[i++] = (uint8_t)(uuid >> 8);
    return i;
}

static uint8_t mk_phone(void)
{
    /* An ordinary Apple device that is not a tracker. */
    uint8_t i = 0;
    g_buf[i++] = 0x05;
    g_buf[i++] = 0xFF;
    g_buf[i++] = 0x4C;
    g_buf[i++] = 0x00;
    g_buf[i++] = 0x10;  /* nearby-info, not Find My */
    g_buf[i++] = 0x05;
    return i;
}

static void addr_of(uint8_t out[6], uint8_t last)
{
    const uint8_t a[6] = { 0xD0, 0x11, 0x22, 0x33, 0x44, 0x00 };
    memcpy(out, a, 6);
    out[5] = last;
}

/* Feed one tag n times in the current locale. */
static void see(pv_state_t *s, uint8_t last, uint8_t len, uint64_t t)
{
    uint8_t addr[6];
    addr_of(addr, last);
    pv_observe_adv(s, addr, 1, -60, g_buf, len, t);
}


/* A CAMPED RECEIVER HAS NOT GONE ANYWHERE.
 *
 * Thirty access points across the band, five of them on channel 6, and a
 * Tile on the desk. For a minute another watch holds the receiver on channel
 * 6. Nothing moves. */
static const uint32_t ROOM_SIG[PV_SIG_WORDS] = { 0x00ff00ffu, 0x0000ff00u, 0x000000ffu,
                                                 0x0000003fu };
static const uint32_t CH6_SIG[PV_SIG_WORDS] = { 0x0000001fu, 0, 0, 0 };
static const uint32_t ELSEWHERE_SIG[PV_SIG_WORDS] = { 0xff000000u, 0x00ff0000u, 0x0000ff00u,
                                                      0x00003f00u };

static void desk_window(pv_state_t *s, uint64_t *t, const uint32_t *sig, uint16_t swept)
{
    static const uint8_t tile_adv[] = { 0x03, 0x16, 0xED, 0xFE };
    static const uint8_t tile[6] = { 0x22, 0, 0, 0, 0, 0x02 };
    for (unsigned i = 0; i < 10u; i++) {
        pv_observe_adv(s, tile, 1, -55, tile_adv, sizeof(tile_adv), *t + i * 2000000ull);
    }
    *t += 20000000ull;
    pv_observe_locale_swept(s, sig, swept, *t);
}

static void test_vigil_a_camped_receiver_has_not_moved(void)
{
    banner("vigil: a receiver camped on one channel has not gone anywhere");
    pv_state_t s;
    pv_verdict_t v;
    uint64_t t = 1000000ull;

    /* The fault, as it was: the camped windows taken for pictures of a place. */
    pv_reset(&s);
    for (int w = 0; w < 3; w++) desk_window(&s, &t, ROOM_SIG, 1000);
    for (int w = 0; w < 3; w++) desk_window(&s, &t, CH6_SIG, 1000);
    pv_evaluate(&s, t, &v);
    CHECK(v.n_locales == 2 && v.band >= PV_BAND_PERSISTENT,
          "believed, one channel's neighbours are a second place (%u, %s)",
          (unsigned)v.n_locales, pv_band_name(v.band));

    /* Told the receiver was camped, the engine sets those windows aside. */
    pv_reset(&s);
    t = 1000000ull;
    for (int w = 0; w < 3; w++) desk_window(&s, &t, ROOM_SIG, 1000);
    pv_evaluate(&s, t, &v);
    const unsigned before = v.score;
    for (int w = 0; w < 6; w++) {
        desk_window(&s, &t, CH6_SIG, 0);
        pv_evaluate(&s, t, &v);
        CHECK(v.n_locales == 1 && v.n_following == 0 && v.band < PV_BAND_PERSISTENT,
              "camped window %d: still one place, nothing following (%u, %s)", w,
              (unsigned)v.n_locales, pv_band_name(v.band));
    }
    CHECK(v.score <= before, "and the tag on the desk scores no more for it (%u, was %u)",
          v.score, before);
    for (int w = 0; w < 3; w++) desk_window(&s, &t, ROOM_SIG, 1000);
    pv_evaluate(&s, t, &v);
    CHECK(v.n_locales == 1 && v.band < PV_BAND_PERSISTENT, "nor when the sweep resumes (%u, %s)",
          (unsigned)v.n_locales, pv_band_name(v.band));

    /* A camped window does not confirm a move either: one real window of
     * somewhere new, then a camp, is still one window. The second real
     * window is what confirms it. */
    desk_window(&s, &t, ELSEWHERE_SIG, 1000);
    desk_window(&s, &t, ELSEWHERE_SIG, 0);
    desk_window(&s, &t, CH6_SIG, 0);
    pv_evaluate(&s, t, &v);
    CHECK_EQ(v.n_locales, 1u);
    desk_window(&s, &t, ELSEWHERE_SIG, 1000);
    pv_evaluate(&s, t, &v);
    CHECK_EQ(v.n_locales, 2u);
    desk_window(&s, &t, ELSEWHERE_SIG, 1000); /* and the tag is heard there */
    pv_evaluate(&s, t, &v);
    CHECK(v.n_locales == 2 && v.n_following == 1,
          "a move that is real is still seen, when the sweep can see it (%u places, %u)",
          (unsigned)v.n_locales, (unsigned)v.n_following);

    /* Half a window of sweeping is a picture; less is not. */
    pv_reset(&s);
    t = 1000000ull;
    desk_window(&s, &t, ROOM_SIG, 1000);
    desk_window(&s, &t, ELSEWHERE_SIG, PV_LOCALE_SWEPT_MIN_PERMIL - 1u);
    desk_window(&s, &t, ELSEWHERE_SIG, PV_LOCALE_SWEPT_MIN_PERMIL - 1u);
    pv_evaluate(&s, t, &v);
    CHECK_EQ(v.n_locales, 1u);
    desk_window(&s, &t, ELSEWHERE_SIG, PV_LOCALE_SWEPT_MIN_PERMIL);
    desk_window(&s, &t, ELSEWHERE_SIG, PV_LOCALE_SWEPT_MIN_PERMIL);
    pv_evaluate(&s, t, &v);
    CHECK_EQ(v.n_locales, 2u);

    /* A receiver that never sweeps at all establishes no place. */
    pv_reset(&s);
    t = 1000000ull;
    for (int w = 0; w < 4; w++) desk_window(&s, &t, CH6_SIG, 0);
    pv_evaluate(&s, t, &v);
    CHECK_EQ(v.n_locales, 0u);
}

/* The device list, and the ordering that makes it useful.
 *
 * A verdict saying "something is following you" that cannot name WHICH device
 * is a fright with no remedy, so the tag table is exposed - and it has to come
 * out worst-first, because the operator reads the top of the list and acts on
 * it. Presence in several PLACES ranks above everything else: that is the
 * whole difference between a tracker travelling with you and one that happened
 * to be in the cafe. */
static void test_vigil_tag_list(void)
{
    banner("vigil: the tag list names devices, worst first");
    pv_state_t s;
    pv_reset(&s);

    const uint64_t T = 1000000ull;
    /* A tag seen in one place only. */
    static const uint8_t near_addr[6] = { 0x11, 0, 0, 0, 0, 0x01 };
    /* A tag that survives a move - the one that matters. */
    static const uint8_t follow_addr[6] = { 0x22, 0, 0, 0, 0, 0x02 };

    /* Real advertisements: the engine only admits trackers it can NAME, and
     * refusing to track every passing phone is the point. A Tile announces
     * itself with service data for UUID 0xFEED. */
    const uint8_t tile_adv[] = { 0x03, 0x16, 0xED, 0xFE };

    pv_observe_locale(&s, 0x55555555u, T);
    for (int i = 0; i < 6; i++) {
        pv_observe_adv(&s, near_addr, 1, -50, tile_adv, sizeof(tile_adv),
                       T + (uint64_t)i * 1000000ull);
        pv_observe_adv(&s, follow_addr, 1, -60, tile_adv, sizeof(tile_adv),
                       T + (uint64_t)i * 1000000ull);
    }
    /* Move: a completely different Wi-Fi landscape. */
        /* Every bit different: PV_LOCALE_CHANGE_PERMIL wants the Wi-Fi landscape
     * to have genuinely turned over before it calls this a new PLACE, which is
     * what stops a device being called a follower for sitting on one desk. */
    pv_observe_locale(&s, 0xAAAAAAAAu, T + 60000000ull);
    pv_observe_locale(&s, 0xAAAAAAAAu, T + 80000000ull); /* confirmed */
    for (int i = 0; i < 6; i++) {
        pv_observe_adv(&s, follow_addr, 1, -60, tile_adv, sizeof(tile_adv),
                       T + 81000000ull + (uint64_t)i * 1000000ull);
    }

    pv_tag_t t;
    uint32_t mins = 0;
    CHECK(pv_tag_at(&s, 0, T + 70000000ull, &t, &mins), "there is a first tag");
    CHECK(t.n_locales >= 2, "the follower ranks first (locales=%u)", t.n_locales);
    CHECK(memcmp(t.addr, follow_addr, 6) == 0, "and it is the right device");

    CHECK(pv_tag_at(&s, 1, T + 70000000ull, &t, &mins), "there is a second tag");
    CHECK(memcmp(t.addr, near_addr, 6) == 0, "the one-place tag ranks below it");

    /* Every index must be distinct and the list must terminate. */
    unsigned n = 0;
    while (pv_tag_at(&s, n, T + 70000000ull, &t, &mins) && n < PV_MAX_TAGS + 2u) {
        n++;
    }
    CHECK_EQ(n, 2);
}

/* The names have to survive being shown to somebody. */
static void test_vigil_classify_extended(void)
{
    banner("vigil: Flipper and serial bridges announce themselves by name");

    /* AD structure: [len][type][payload] - complete local name is 0x09. */
    uint8_t flip[16];
    const char *fn = "Flipper Xyz";
    flip[0] = (uint8_t)(1 + strlen(fn));
    flip[1] = 0x09;
    memcpy(&flip[2], fn, strlen(fn));
    CHECK_EQ(pv_classify(flip, (uint8_t)(2 + strlen(fn))), PV_KIND_FLIPPER);

    uint8_t hc[16];
    const char *hn = "HC-05";
    hc[0] = (uint8_t)(1 + strlen(hn));
    hc[1] = 0x09;
    memcpy(&hc[2], hn, strlen(hn));
    CHECK_EQ(pv_classify(hc, (uint8_t)(2 + strlen(hn))), PV_KIND_SERIAL);

    /* A normal device name must NOT be classified as either. Calling a
     * Bluetooth speaker a card skimmer would be the most damaging false
     * positive this project could produce. */
    uint8_t spk[24];
    const char *sn = "JBL Flip 5";
    spk[0] = (uint8_t)(1 + strlen(sn));
    spk[1] = 0x09;
    memcpy(&spk[2], sn, strlen(sn));
    const pv_kind_t k = pv_classify(spk, (uint8_t)(2 + strlen(sn)));
    CHECK(k != PV_KIND_FLIPPER && k != PV_KIND_SERIAL,
          "\"JBL Flip 5\" is not a Flipper and not a bridge (got %s)",
          pv_kind_name(k));

    /* Every kind must name itself for the screen. */
    for (int i = 0; i < PV_KIND_COUNT; i++) {
        const char *nm = pv_kind_name((pv_kind_t)i);
        CHECK(nm && *nm, "kind %d names itself", i);
    }
}

/* THE MOVEMENT GATE.
 *
 * A locale change is evidence of movement, not proof of it. Access points
 * switch off, routers reboot, and turning round in a large building drops half
 * the estate out of earshot - the signature turns over while somebody sat
 * still, and a tracker that was merely nearby starts looking like a stalker.
 *
 * On this subject that is the worst available way to be wrong, so the
 * accelerometer - which cannot be fooled by a rebooting router - can withhold
 * the accusation. */
static void feed_three_locales(pv_state_t *s, uint64_t base)
{
    static const uint8_t follow[6] = { 0x22, 0, 0, 0, 0, 0x02 };
    const uint8_t tile_adv[] = { 0x03, 0x16, 0xED, 0xFE };
    static const uint32_t sig[3] = { 0x55555555u, 0xAAAAAAAAu, 0x0F0F0F0Fu };

    for (unsigned loc = 0; loc < 3u; loc++) {
        /* Six minutes apart: FOLLOWING is not to be had in less than ten
         * (see PV_FOLLOW_MIN_US). */
        const uint64_t at = base + (uint64_t)loc * 360000000ull;
        /* Two windows of the new landscape: a move is confirmed, never
         * taken from one window (see PV_LOCALE_CONFIRM). */
        pv_observe_locale(s, sig[loc], at);
        pv_observe_locale(s, sig[loc], at + 20000000ull);
        for (int i = 0; i < 6; i++) {
            pv_observe_adv(s, follow, 1, -60, tile_adv, sizeof(tile_adv),
                           at + (uint64_t)i * 1000000ull);
        }
    }
}

static void test_vigil_movement_gates_following(void)
{
    banner("vigil: FOLLOWING needs evidence the person actually moved");

    const uint64_t base = 1000000000ull;
    const uint64_t end = base + 13ull * MIN;

    /* Identical sighting history in every run; only the accelerometer differs. */
    pv_state_t moved, still, no_imu;
    pv_reset(&moved);
    pv_reset(&still);
    pv_reset(&no_imu);
    pv_set_moved(&moved, true);
    pv_set_moved(&still, false);
    /* no_imu deliberately never calls pv_set_moved. */

    feed_three_locales(&moved, base);
    feed_three_locales(&still, base);
    feed_three_locales(&no_imu, base);

    pv_verdict_t vm, vs, vn;
    pv_evaluate(&moved, end, &vm);
    pv_evaluate(&still, end, &vs);
    pv_evaluate(&no_imu, end, &vn);

    CHECK(vm.ceiling > 69, "having moved, the ceiling allows FOLLOWING (%u)",
          vm.ceiling);
    CHECK(vs.ceiling <= 69,
          "having not moved, it does not (%u)", vs.ceiling);
    CHECK(vs.band < PV_BAND_FOLLOWING,
          "so the accusation is withheld (band %s)", pv_band_name(vs.band));

    /* It is a CEILING, not a deletion: the sightings still happened and are
     * still reported. What changes is what may be concluded from them. */
    CHECK_EQ(vs.n_tags, vm.n_tags);
    CHECK_EQ(vs.n_locales, vm.n_locales);

    /* AND THE RULE THAT KEEPS BOARDS WITHOUT AN IMU WORKING. */
    CHECK_EQ(vn.ceiling, vm.ceiling);
    CHECK(vn.band == vm.band, "no motion sensor is not a veto");

    /* Movement reported later lifts the gate rather than latching it. */
    pv_set_moved(&still, true);
    pv_evaluate(&still, end, &vs);
    CHECK_EQ(vs.ceiling, vm.ceiling);
    CHECK(vs.band == vm.band, "and it lifts once they do move");
}

static void test_vigil_google_find_my(void)
{
    banner("vigil: Google's Find My Device network, and the beacon it hides among");

    /* THE HALF OF THE MARKET THIS LENS COULD NOT SEE.
     *
     * Google's network launched in 2024 and now carries Pebblebee, Moto Tag,
     * Eufy and Chipolo Point. A tag on it follows somebody exactly as well as
     * an AirTag does, and Vigil was blind to every one of them.
     *
     * The catch is that FMDN advertises under service UUID 0xFEAA - the SAME
     * one as ordinary Eddystone proximity beacons in shops and museums. The
     * frame type is what separates them. */
    {
        /* Eddystone-UID: frame type 0x00. A beacon on a shelf. */
        const uint8_t beacon[] = { 0x03, 0x03, 0xAA, 0xFE,
                                   0x06, 0x16, 0xAA, 0xFE, 0x00, 0xE7, 0x01 };
        CHECK(pv_classify(beacon, sizeof beacon) == PV_KIND_EDDYSTONE,
              "an Eddystone UID frame is a beacon, not a tracker");
    }
    {
        const uint8_t url[] = { 0x03, 0x03, 0xAA, 0xFE,
                                0x06, 0x16, 0xAA, 0xFE, 0x10, 0x00, 0x02 };
        CHECK(pv_classify(url, sizeof url) == PV_KIND_EDDYSTONE,
              "so is a URL frame");
    }
    {
        /* FMDN: a frame type above the documented Eddystone four. */
        const uint8_t fmdn[] = { 0x03, 0x03, 0xAA, 0xFE,
                                 0x07, 0x16, 0xAA, 0xFE, 0x40, 0x11, 0x22, 0x33 };
        CHECK(pv_classify(fmdn, sizeof fmdn) == PV_KIND_FINDMY_GOOGLE,
              "a Find My Device frame is a tracker");
    }

    /* AND THE FALSE POSITIVE THIS ORDERING EXISTS TO PREVENT.
     *
     * A named beacon must never reach the tag table, because everything in
     * that table is a candidate for "travelling with you". Accusing a
     * supermarket shelf of following somebody is the worst sentence this lens
     * has available to it. */
    pv_state_t st;
    pv_reset(&st);
    const uint8_t addr[6] = { 0xC0, 0xFF, 0xEE, 0x00, 0x00, 0x01 };
    const uint8_t beacon[] = { 0x03, 0x03, 0xAA, 0xFE,
                               0x06, 0x16, 0xAA, 0xFE, 0x00, 0xE7, 0x01 };
    for (unsigned i = 0; i < 20u; i++) {
        pv_observe_adv(&st, addr, 0, -50, beacon, sizeof beacon,
                       1000000ull * i);
    }
    CHECK(st.n == 0, "a beacon never enters the tracker table (%u)", st.n);

    /* A real tag on the same UUID does. */
    const uint8_t fmdn[] = { 0x03, 0x03, 0xAA, 0xFE,
                             0x07, 0x16, 0xAA, 0xFE, 0x40, 0x11, 0x22, 0x33 };
    pv_observe_adv(&st, addr, 0, -50, fmdn, sizeof fmdn, 30000000ull);
    CHECK(st.n == 1, "but a Find My Device tag does");
}

static void test_vigil_named_tags(void)
{
    banner("vigil: a tag that puts its maker in the advertisement");

    const uint8_t pb[] = { 0x0A, 0x09, 'P','e','b','b','l','e','b','e','e' };
    CHECK(pv_classify(pb, sizeof pb) == PV_KIND_PEBBLEBEE,
          "Pebblebee names itself");

    /* And the negative: a name that merely starts similarly is not a tag. */
    const uint8_t other[] = { 0x07, 0x09, 'P','e','b','b','l','e' };
    CHECK(pv_classify(other, sizeof other) != PV_KIND_PEBBLEBEE,
          "a shorter name is not assumed to be one");
}

/* A Tile, built the same way every other test here builds one. */
static void feed(pv_state_t *s, const uint8_t addr[6], uint64_t t)
{
    const uint8_t n = mk_service(0xFEED);
    pv_observe_adv(s, addr, 1, -60, g_buf, n, t);
}

static void test_vigil_table_keeps_the_evidence(void)
{
    banner("vigil: a full table must not lock out the tag that follows you");

    /* THE FIRST-COME LOTTERY.
     *
     * The table used to set `full` and return, so the first thirty-two
     * addresses seen kept their slots for the whole session. In a cafe with a
     * dozen trackers in other people's bags the table fills with strangers
     * within a minute - and a tag that starts following you AFTER that could
     * never be recorded at all. The device this lens exists to catch is
     * precisely the one that appears and persists. */
    pv_state_t s;
    pv_reset(&s);
    pv_observe_locale(&s, 0x11111111u, 1000000ull);

    for (unsigned i = 0; i < PV_MAX_TAGS; i++) {
        uint8_t a[6] = { 0x40, 0x11, 0x22, 0x33, 0x00, (uint8_t)i };
        feed(&s, a, 1000000ull + i);
    }

    const uint8_t hunter[6] = { 0x50, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE };
    feed(&s, hunter, 5000000ull);

    bool present = false;
    for (unsigned i = 0; i < PV_MAX_TAGS; i++) {
        if (s.tags[i].in_use && memcmp(s.tags[i].addr, hunter, 6) == 0) {
            present = true;
        }
    }
    CHECK(present, "a later arrival can still get a slot");
    CHECK(s.full, "and the table still reports that it overflowed");
}

static void test_vigil_evidence_outranks_arrival(void)
{
    banner("vigil: a tag seen across two places is not evicted for a stranger");

    /* Eviction must be ranked by EVIDENCE, not by age. A tracker seen across
     * two locales is the finding; a stranger seen once is noise.
     *
     * And a tag that has gone QUIET must survive. BLE-Doubt measured paired
     * AirTags going silent for up to an hour and resuming only for minutes at
     * a time, and that behaviour persisted after separation from the owner -
     * so evicting on silence alone would discard the exact device this lens
     * exists to catch. Silence is the tie-break, never the first test. */
    pv_state_t s;
    pv_reset(&s);

    const uint8_t follower[6] = { 0x60, 0x01, 0x02, 0x03, 0x04, 0x05 };
    pv_observe_locale(&s, 0x55555555u, 1000000ull);
    feed(&s, follower, 1500000ull);
    pv_observe_locale(&s, 0xAAAAAAAAu, 3000000ull);
    feed(&s, follower, 3500000ull);

    /* Then a crowd of strangers, every one of them seen more recently. */
    for (unsigned i = 0; i < PV_MAX_TAGS + 8u; i++) {
        uint8_t a[6] = { 0x70, 0x11, 0x22, 0x33, 0x00, (uint8_t)i };
        feed(&s, a, 9000000ull + i);
    }

    bool kept = false;
    for (unsigned i = 0; i < PV_MAX_TAGS; i++) {
        if (s.tags[i].in_use && memcmp(s.tags[i].addr, follower, 6) == 0) {
            kept = true;
        }
    }
    CHECK(kept, "the tag with locale evidence survives a crowd of strangers");
}

/* A TABLE WHERE *EVERYTHING* CARRIES TWO PLACES MUST REFUSE THE ARRIVAL.
 *
 * test_vigil_evidence_outranks_arrival above has ONE follower among thirty-one
 * single-locale strangers, so the least evidential entry is always a stranger
 * and the guard that protects two-locale tags is never the thing being
 * exercised - the fall-through evicts noise either way. The guard only decides
 * anything when the LEAST evidential entry in a full table already has two
 * places, and nothing asserted that case.
 *
 * It is not a contrived one. Thirty-two trackers in other people's bags
 * reaching two locales together is a bus, a train carriage or an office floor
 * whose access points turned over in the evening - the header is explicit that
 * locale turnover is evidence of movement, not proof, so this happens with
 * nobody going anywhere. The quietest of those thirty-two is, by the file's
 * own argument, the one worth keeping: BLE-Doubt measured separated AirTags
 * going silent for up to an hour at a time.
 *
 * Relaxing the guard to three places evicts exactly that tag for a stranger
 * seen once, and the operator is then told PERSISTENT - "keep watching" -
 * about a stranger's Tile while the separated Find My tag that followed them
 * across three places has been reduced to one place and dropped off the top
 * of the device list. */
static void test_vigil_two_places_outrank_a_full_table(void)
{
    banner("vigil: a table full of two-place tags refuses a new arrival");

    /* Disjoint ten-bit landscapes: pairwise distance is the full 1000 permil,
     * so each is unambiguously somewhere else. */
    const uint32_t sig_a = 0x000003FFu;
    const uint32_t sig_b = 0x000FFC00u;
    const uint32_t sig_c = 0x3FF00000u;

    pv_state_t s;
    pv_reset(&s);
    pv_set_moved(&s, true);

    /* Place one. Tag 0x00 is a SEPARATED Find My tag - the device this lens
     * exists to catch - among thirty-one strangers' Tiles. */
    const uint8_t lost = mk_findmy(true);
    pv_observe_locale(&s, sig_a, 1 * MIN);
    see(&s, 0x00, lost, 1 * MIN);
    const uint8_t tile = mk_service(0xFEED);
    for (unsigned i = 1; i < PV_MAX_TAGS; i++) {
        see(&s, (uint8_t)i, tile, 1 * MIN + i);
    }

    /* Place two: everybody travelled. The separated tag is heard once on
     * arrival and then goes quiet, so it holds the OLDEST last_us of the
     * thirty-two - it is what the eviction scan picks as "worst". */
    pv_observe_locale(&s, sig_b, 10 * MIN);
    pv_observe_locale(&s, sig_b, 10 * MIN + 20000000ull); /* confirmed */
    const uint8_t lost2 = mk_findmy(true);
    see(&s, 0x00, lost2, 10 * MIN);
    const uint8_t tile2 = mk_service(0xFEED);
    for (unsigned i = 1; i < PV_MAX_TAGS; i++) {
        see(&s, (uint8_t)i, tile2, 11 * MIN + i);
    }

    unsigned least = 0xFFu;
    for (unsigned i = 0; i < PV_MAX_TAGS; i++) {
        if (s.tags[i].in_use && s.tags[i].n_locales < least) {
            least = s.tags[i].n_locales;
        }
    }
    CHECK_EQ(s.n, PV_MAX_TAGS);
    CHECK_EQ(least, 2u);

    /* THE ARRIVAL. A stranger's tracker, seen once, in a table where the
     * least evidential entry already carries two places. */
    const uint8_t tile3 = mk_service(0xFEED);
    see(&s, 0xC1, tile3, 12 * MIN);

    bool arrival = false, kept = false;
    uint8_t want[6], newcomer[6];
    addr_of(want, 0x00);
    addr_of(newcomer, 0xC1);
    for (unsigned i = 0; i < PV_MAX_TAGS; i++) {
        if (!s.tags[i].in_use) { continue; }
        if (memcmp(s.tags[i].addr, newcomer, 6) == 0) { arrival = true; }
        if (memcmp(s.tags[i].addr, want, 6) == 0)     { kept = true; }
    }
    CHECK(!arrival, "an arrival seen once does not displace two-place evidence");
    CHECK(kept, "the quietest two-place tag keeps its slot");

    /* AND THE REASON IT MATTERS, stated as the thing the operator reads. The
     * separated tag follows into a THIRD place, which is what lifts the
     * verdict out of "stayed with you" and into "followed you". A tag evicted
     * at place two cannot do that: it comes back as a first sighting. */
    pv_observe_locale(&s, sig_c, 20 * MIN);
    pv_observe_locale(&s, sig_c, 20 * MIN + 20000000ull); /* confirmed */
    const uint8_t lost3 = mk_findmy(true);
    see(&s, 0x00, lost3, 20 * MIN);
    const uint8_t lost4 = mk_findmy(true);
    see(&s, 0x00, lost4, 21 * MIN);

    pv_verdict_t v;
    pv_evaluate(&s, 22 * MIN, &v);
    CHECK(v.band == PV_BAND_FOLLOWING,
          "a tag across three places reads FOLLOWING, got %s (score %u)",
          pv_band_name(v.band), v.score);
    CHECK_EQ(v.worst_locales, 3u);
    CHECK(v.worst_kind == PV_KIND_FINDMY_LOST,
          "and the separated tag is the one named, got %s",
          pv_kind_name(v.worst_kind));
    CHECK(memcmp(v.worst_addr, want, 6) == 0,
          "the named address is the follower, not a stranger (got ..:%02X)",
          v.worst_addr[5]);
    CHECK_EQ(v.n_following, PV_MAX_TAGS);

    pv_tag_t t;
    uint32_t mins = 0;
    CHECK(pv_tag_at(&s, 0, 22 * MIN, &t, &mins), "the device list has a head");
    CHECK(memcmp(t.addr, want, 6) == 0,
          "and the operator is pointed at the follower (got ..:%02X)",
          t.addr[5]);
    CHECK_EQ(t.n_locales, 3u);
}

/* A BENIGN STRUCTURE IN FRONT OF A TRACKER MUST NOT HIDE IT.
 *
 * The file already paid for this once with an UNRECOGNISED prefix - "the
 * cheapest possible way to hide a tracker from it was to put a scrap of
 * Apple-shaped data in front". The same attack came back through a
 * RECOGNISED one: the classifier returned on the first structure it knew, so
 * five bytes of Eddystone in front of a real tag classified the frame as a
 * proximity beacon, and pv_observe_adv() rightly refuses to table a beacon.
 * The tracker was then not scored, not listed, invisible.
 *
 * Every fixture in the existing decoy block uses the unrecognised prefix, so
 * nothing asserted order-independence against a recognised one. */
static void test_vigil_a_recognised_decoy_cannot_hide_a_tracker(void)
{
    banner("vigil: a recognised benign element must not hide a tracker");

    /* Benign, and recognised: an Eddystone UID frame. */
    static const uint8_t eddystone[] = { 0x04, 0x16, 0xAA, 0xFE, 0x00 };

    struct { const char *name; const uint8_t *adv; uint8_t len;
             pv_kind_t kind; } tags[] = {
        { "SmartTag",  (const uint8_t[]){ 0x03, 0x16, 0x5A, 0xFD }, 4,
          PV_KIND_SMARTTAG },
        { "Tile",      (const uint8_t[]){ 0x03, 0x16, 0xED, 0xFE }, 4,
          PV_KIND_TILE },
        { "Chipolo",   (const uint8_t[]){ 0x03, 0x16, 0x33, 0xFE }, 4,
          PV_KIND_CHIPOLO },
        { "Find My",   (const uint8_t[]){ 0x03, 0x16, 0x44, 0xFD }, 4,
          PV_KIND_FINDMY },
    };

    for (unsigned t = 0; t < sizeof(tags) / sizeof(tags[0]); t++) {
        uint8_t first[32], second[32];
        uint8_t n1 = 0, n2 = 0;

        /* decoy first, then the tracker */
        memcpy(first, eddystone, sizeof(eddystone)); n1 = sizeof(eddystone);
        memcpy(first + n1, tags[t].adv, tags[t].len); n1 += tags[t].len;
        /* the tracker first, then the decoy */
        memcpy(second, tags[t].adv, tags[t].len); n2 = tags[t].len;
        memcpy(second + n2, eddystone, sizeof(eddystone));
        n2 += sizeof(eddystone);

        const pv_kind_t ka = pv_classify(first, n1);
        const pv_kind_t kb = pv_classify(second, n2);

        CHECK(ka == kb, "%s: order changed the verdict (%s then %s)",
              tags[t].name, pv_kind_name(ka), pv_kind_name(kb));
        CHECK(ka == tags[t].kind,
              "%s behind a beacon classified as %s", tags[t].name,
              pv_kind_name(ka));

        /* AND THE PROPERTY THAT ACTUALLY PROTECTS SOMEBODY: the tag reaches
         * the table either way round, because a tag that is never tabled is
         * never counted, never listed and never reported. */
        for (unsigned order = 0; order < 2u; order++) {
            const uint8_t *adv = order ? second : first;
            const uint8_t n = order ? n2 : n1;
            pv_state_t st;
            pv_reset(&st);
            pv_set_moved(&st, true);
            static const uint8_t addr[6] = { 0x44, 0, 0, 0, 0, 0x01 };
            pv_observe_locale(&st, 0x0F0F0F0Fu, 1000000ull);
            pv_observe_adv(&st, addr, 1, -50, adv, n, 1000000ull);
            pv_verdict_t v;
            pv_evaluate(&st, 2000000ull, &v);
            CHECK(v.n_tags == 1,
                  "%s was not tabled with the beacon %s it (%u tags)",
                  tags[t].name, order ? "after" : "before", v.n_tags);
        }
    }

    /* AND THE FALSE POSITIVE THE EARLY RETURN EXISTED FOR IS STILL REFUSED.
     * A frame carrying only beacon structures is still a beacon. */
    CHECK(pv_classify(eddystone, sizeof(eddystone)) == PV_KIND_EDDYSTONE,
          "a beacon-only advertisement is still a beacon");
    {
        pv_state_t st;
        pv_reset(&st);
        pv_set_moved(&st, true);
        static const uint8_t addr[6] = { 0x55, 0, 0, 0, 0, 0x01 };
        pv_observe_locale(&st, 0x0F0F0F0Fu, 1000000ull);
        pv_observe_adv(&st, addr, 1, -50, eddystone, sizeof(eddystone),
                       1000000ull);
        pv_verdict_t v;
        pv_evaluate(&st, 2000000ull, &v);
        CHECK(v.n_tags == 0, "a shop beacon must still not be tabled");
    }
}

/* SEPARATED IS THE LENGTH OF THE MESSAGE, AND ALL OF IT MUST BE THERE.
 *
 * Two faults have lived here. The first read the status from p[plen - 1]
 * when the element was too short to have one, so six bytes anyone can send
 * classified as SEPARATED. The second, found on 2026-12-03 against Apple's
 * own accessory specification, was the rule itself: it tested bit 2 of the
 * status byte, which means "the owner connected within the last fifteen
 * minutes". Tags beside their owners were called lost, remembered that way
 * and scored up; an AirTag planted on somebody, whose bit 2 is clear, was
 * called ordinary. What says separated is the 0x19 length. */
static void test_vigil_short_findmy_is_not_separated(void)
{
    banner("vigil: Find My is separated by its length, with every byte present");

    /* The two real advertisements. */
    CHECK_EQ(pv_classify(g_buf, mk_findmy(false)), PV_KIND_FINDMY);
    CHECK_EQ(pv_classify(g_buf, mk_findmy(true)), PV_KIND_FINDMY_LOST);

    /* THE OLD RULE, BOTH WAYS ROUND. The short message with the "owner seen
     * lately" bit set is a tag beside its owner... */
    const uint8_t beside[] = { 0x07, 0xFF, 0x4C, 0x00, 0x12, 0x02, 0x04, 0x00 };
    CHECK(pv_classify(beside, sizeof(beside)) == PV_KIND_FINDMY,
          "a tag whose owner connected minutes ago was called %s",
          pv_kind_name(pv_classify(beside, sizeof(beside))));
    /* ...and the long message is separated whatever its status byte says,
     * for every value of it. */
    for (unsigned st = 0; st < 256u; st++) {
        uint8_t n = mk_findmy(true);
        g_buf[6] = (uint8_t)st;
        CHECK(pv_classify(g_buf, n) == PV_KIND_FINDMY_LOST,
              "a separated tag with status %02X was called %s", st,
              pv_kind_name(pv_classify(g_buf, n)));
        n = mk_findmy(false);
        g_buf[6] = (uint8_t)st;
        CHECK(pv_classify(g_buf, n) == PV_KIND_FINDMY,
              "a nearby tag with status %02X was called %s", st,
              pv_kind_name(pv_classify(g_buf, n)));
    }

    /* A LENGTH BYTE IS NOT A PAYLOAD. Every element that claims 0x19 and
     * holds fewer than 25 bytes after it - from none at all up to one short -
     * is Find My, and is not separated. */
    for (uint8_t have = 0; have < PV_FINDMY_SEPARATED_LEN; have++) {
        uint8_t cut[32];
        const uint8_t n = mk_findmy(true);
        memcpy(cut, g_buf, n);
        const uint8_t total = (uint8_t)(6u + have);
        cut[0] = (uint8_t)(total - 1u); /* an honest AD length for what is left */
        CHECK(pv_classify(cut, total) == PV_KIND_FINDMY,
              "0x19 with only %u of its 25 bytes was called %s", (unsigned)have,
              pv_kind_name(pv_classify(cut, total)));
    }
    /* The six bytes from the first fault, and the lone type byte. */
    const uint8_t no_status[] = { 0x05, 0xFF, 0x4C, 0x00, 0x12, 0x04 };
    CHECK(pv_classify(no_status, sizeof(no_status)) == PV_KIND_FINDMY,
          "a message with no payload reads %s",
          pv_kind_name(pv_classify(no_status, sizeof(no_status))));
    const uint8_t bare[] = { 0x04, 0xFF, 0x4C, 0x00, 0x12 };
    CHECK(pv_classify(bare, sizeof(bare)) == PV_KIND_FINDMY,
          "a bare Find My type reads %s", pv_kind_name(pv_classify(bare, sizeof(bare))));
    /* Any other length is not the separated message either. */
    for (unsigned l = 0; l < 256u; l++) {
        if (l == PV_FINDMY_SEPARATED_LEN) continue;
        uint8_t n = mk_findmy(true);
        g_buf[5] = (uint8_t)l;
        CHECK(pv_classify(g_buf, n) != PV_KIND_FINDMY_LOST,
              "length %02X was read as separated", l);
    }

    /* FIND MY IS NOT ALWAYS THE FIRST MESSAGE IN THE ELEMENT. Earbuds send
     * their pairing message (type 0x07) in front of it; the walk has to get
     * past that, and past any message it does not know. */
    {
        const uint8_t behind[] = { 0x0C, 0xFF, 0x4C, 0x00,
                                   0x07, 0x03, 0x01, 0x0E, 0x20, /* pairing */
                                   0x12, 0x02, 0x00, 0x00 };     /* Find My */
        CHECK(pv_classify(behind, sizeof(behind)) == PV_KIND_FINDMY,
              "Find My behind another Apple message reads %s",
              pv_kind_name(pv_classify(behind, sizeof(behind))));
        /* The same with the long message behind: 2 + 5 + 27 = 34 bytes will
         * not fit one advertisement, so a short pairing stub. */
        uint8_t lost[32];
        uint8_t i = 0;
        lost[i++] = 0x1F - 1; lost[i++] = 0xFF; lost[i++] = 0x4C; lost[i++] = 0x00;
        lost[i++] = 0x10; lost[i++] = 0x00;              /* an empty message */
        lost[i++] = 0x12; lost[i++] = 0x19;
        while (i < 31u) lost[i++] = 0x55;
        /* 4 + 2 + 2 + 23 = 31: two bytes short of the 25. Not separated. */
        CHECK(pv_classify(lost, 31) == PV_KIND_FINDMY,
              "a long message pushed off the end reads %s",
              pv_kind_name(pv_classify(lost, 31)));
        /* A message in front whose length lies ends the walk: nothing after
         * it is believed, so nothing is named. */
        const uint8_t liar[] = { 0x08, 0xFF, 0x4C, 0x00, 0x07, 0x40,
                                 0x12, 0x02, 0x00 };
        CHECK(pv_classify(liar, sizeof(liar)) == PV_KIND_UNKNOWN,
              "a message read through a lying length was called %s",
              pv_kind_name(pv_classify(liar, sizeof(liar))));
        /* And an Apple element that is not Find My at all is nothing. */
        const uint8_t phone[] = { 0x0A, 0xFF, 0x4C, 0x00, 0x10, 0x05,
                                  0x01, 0x18, 0x00, 0x00, 0x00 };
        CHECK(pv_classify(phone, sizeof(phone)) == PV_KIND_UNKNOWN,
              "an iPhone's own message was called %s",
              pv_kind_name(pv_classify(phone, sizeof(phone))));
    }
}

/* THE OTHER NETWORKS' OWN WORD FOR "AWAY FROM ITS OWNER", AND THE TAGS THAT
 * ONLY LIST A SERVICE. */
static void test_vigil_other_networks_say_separated_too(void)
{
    banner("vigil: Google and the cross-vendor standard say separated too");

    /* Google: frame 0x40 is the tag, 0x41 the tag in unwanted-tracking mode. */
    const uint8_t fmdn[] = { 0x07, 0x16, 0xAA, 0xFE, 0x40, 0x11, 0x22, 0x33 };
    const uint8_t utp[]  = { 0x07, 0x16, 0xAA, 0xFE, 0x41, 0x11, 0x22, 0x33 };
    CHECK_EQ(pv_classify(fmdn, sizeof(fmdn)), PV_KIND_FINDMY_GOOGLE);
    CHECK_EQ(pv_classify(utp, sizeof(utp)), PV_KIND_FINDMY_GOOGLE_LOST);
    /* The frame byte has to be there. */
    const uint8_t no_frame[] = { 0x03, 0x16, 0xAA, 0xFE };
    CHECK(pv_classify(no_frame, sizeof(no_frame)) == PV_KIND_EDDYSTONE,
          "0xFEAA with no frame byte reads %s",
          pv_kind_name(pv_classify(no_frame, sizeof(no_frame))));
    /* The four beacon frames are still beacons, never trackers. */
    for (unsigned f = 0; f <= 0x30u; f += 0x10u) {
        const uint8_t b[] = { 0x05, 0x16, 0xAA, 0xFE, (uint8_t)f, 0x00 };
        CHECK(pv_classify(b, sizeof(b)) == PV_KIND_EDDYSTONE,
              "beacon frame %02X reads %s", f, pv_kind_name(pv_classify(b, sizeof(b))));
    }

    /* DULT, 0xFCB2: network, then the owner bit (1 = near, 0 = separated). */
    struct { uint8_t net, flags; pv_kind_t want; } const d[] = {
        { 0x01, 0x01, PV_KIND_FINDMY },
        { 0x01, 0x00, PV_KIND_FINDMY_LOST },
        { 0x02, 0x01, PV_KIND_FINDMY_GOOGLE },
        { 0x02, 0x00, PV_KIND_FINDMY_GOOGLE_LOST },
        { 0x03, 0x01, PV_KIND_GENERIC },
        { 0x03, 0x00, PV_KIND_GENERIC_LOST },
        { 0x7F, 0xFF, PV_KIND_GENERIC },       /* only the low bit is read */
        { 0x7F, 0xFE, PV_KIND_GENERIC_LOST },
        { 0x00, 0x00, PV_KIND_GENERIC_LOST },
    };
    for (unsigned i = 0; i < sizeof(d) / sizeof(d[0]); i++) {
        const uint8_t a[] = { 0x05, 0x16, 0xB2, 0xFC, d[i].net, d[i].flags };
        CHECK(pv_classify(a, sizeof(a)) == d[i].want,
              "DULT network %02X flags %02X reads %s, want %s", d[i].net, d[i].flags,
              pv_kind_name(pv_classify(a, sizeof(a))), pv_kind_name(d[i].want));
    }
    /* Cut short: with no owner byte the tag is named and NOT called
     * separated; with no network byte it is a tracker of no known network. */
    const uint8_t no_flags[] = { 0x04, 0x16, 0xB2, 0xFC, 0x01 };
    CHECK(pv_classify(no_flags, sizeof(no_flags)) == PV_KIND_FINDMY,
          "DULT with no owner byte reads %s",
          pv_kind_name(pv_classify(no_flags, sizeof(no_flags))));
    const uint8_t no_net[] = { 0x03, 0x16, 0xB2, 0xFC };
    CHECK(pv_classify(no_net, sizeof(no_net)) == PV_KIND_GENERIC,
          "DULT with nothing after the UUID reads %s",
          pv_kind_name(pv_classify(no_net, sizeof(no_net))));
    /* 0xFCB2 merely LISTED is not the advertisement. */
    const uint8_t listed_dult[] = { 0x03, 0x03, 0xB2, 0xFC };
    CHECK(pv_classify(listed_dult, sizeof(listed_dult)) == PV_KIND_UNKNOWN,
          "a listed 0xFCB2 reads %s",
          pv_kind_name(pv_classify(listed_dult, sizeof(listed_dult))));

    /* A maker's own element beats the cross-vendor one for the NAME, and a
     * separated state from either is kept. */
    {
        const uint8_t both[] = { 0x05, 0x16, 0xB2, 0xFC, 0x03, 0x01,
                                 0x03, 0x16, 0xED, 0xFE };
        CHECK(pv_classify(both, sizeof(both)) == PV_KIND_TILE,
              "a Tile that also sends DULT reads %s",
              pv_kind_name(pv_classify(both, sizeof(both))));
        const uint8_t both_away[] = { 0x05, 0x16, 0xB2, 0xFC, 0x03, 0x00,
                                      0x03, 0x16, 0xED, 0xFE };
        CHECK(pv_kind_is_separated(pv_classify(both_away, sizeof(both_away))),
              "a separated DULT tag lost its state to its maker's name: %s",
              pv_kind_name(pv_classify(both_away, sizeof(both_away))));
    }

    /* SERVICES LISTED WITH NO DATA. Types 0x02 and 0x03, any position in
     * the list; and 0x14, which this used to read and which is a different
     * thing (services a device is looking for), names nothing. */
    struct { uint16_t uuid; pv_kind_t want; } const u[] = {
        { 0xFEED, PV_KIND_TILE }, { 0xFEEC, PV_KIND_TILE }, { 0xFD84, PV_KIND_TILE },
        { 0xFD5A, PV_KIND_SMARTTAG },
        { 0xFE33, PV_KIND_CHIPOLO }, { 0xFE65, PV_KIND_CHIPOLO },
        { 0xFEAA, PV_KIND_UNKNOWN },  /* every shop beacon lists this */
        { 0x180F, PV_KIND_UNKNOWN },  /* battery service */
        { 0xFE2C, PV_KIND_UNKNOWN },  /* Fast Pair: earbuds */
    };
    for (unsigned i = 0; i < sizeof(u) / sizeof(u[0]); i++) {
        for (unsigned type = 2; type <= 3u; type++) {
            const uint8_t one[] = { 0x03, (uint8_t)type,
                                    (uint8_t)(u[i].uuid & 0xFF), (uint8_t)(u[i].uuid >> 8) };
            CHECK(pv_classify(one, sizeof(one)) == u[i].want,
                  "listed %04X (type %u) reads %s", u[i].uuid, type,
                  pv_kind_name(pv_classify(one, sizeof(one))));
            const uint8_t third[] = { 0x07, (uint8_t)type, 0x0F, 0x18, 0x0A, 0x18,
                                      (uint8_t)(u[i].uuid & 0xFF), (uint8_t)(u[i].uuid >> 8) };
            CHECK(pv_classify(third, sizeof(third)) == u[i].want,
                  "%04X third in a list reads %s", u[i].uuid,
                  pv_kind_name(pv_classify(third, sizeof(third))));
        }
        const uint8_t wanted[] = { 0x03, 0x14,
                                   (uint8_t)(u[i].uuid & 0xFF), (uint8_t)(u[i].uuid >> 8) };
        CHECK(pv_classify(wanted, sizeof(wanted)) == PV_KIND_UNKNOWN,
              "a device LOOKING for %04X was called %s", u[i].uuid,
              pv_kind_name(pv_classify(wanted, sizeof(wanted))));
    }
    /* An odd byte on the end of a list is not half a UUID. */
    const uint8_t odd[] = { 0x04, 0x03, 0x0F, 0x18, 0xED };
    CHECK(pv_classify(odd, sizeof(odd)) == PV_KIND_UNKNOWN,
          "half a UUID was read as %s", pv_kind_name(pv_classify(odd, sizeof(odd))));
    const uint8_t odd2[] = { 0x04, 0x03, 0xED, 0xFE, 0x33 };
    CHECK(pv_classify(odd2, sizeof(odd2)) == PV_KIND_TILE,
          "a whole UUID before a stray byte reads %s",
          pv_kind_name(pv_classify(odd2, sizeof(odd2))));

    /* THE STATE STICKS AND SCORES, for every network's separated kind and
     * for none of the others. */
    for (int k = 0; k < PV_KIND_COUNT; k++) {
        const bool sep = (k == PV_KIND_FINDMY_LOST || k == PV_KIND_FINDMY_GOOGLE_LOST ||
                          k == PV_KIND_GENERIC_LOST);
        CHECK(pv_kind_is_separated((pv_kind_t)k) == sep,
              "%s separated=%d", pv_kind_name((pv_kind_t)k), (int)!sep);
        CHECK(pv_kind_name((pv_kind_t)k)[0] != '\0', "kind %d has no name", k);
    }
    {
        /* A Google tag seen once in unwanted-tracking mode and then in its
         * ordinary frame is still remembered as separated. */
        pv_state_t s;
        pv_reset(&s);
        const uint8_t addr[6] = { 0xC0, 0x11, 0x22, 0x33, 0x44, 0x55 };
        pv_observe_adv(&s, addr, 1, -60, utp, sizeof(utp), 1000000);
        pv_observe_adv(&s, addr, 1, -60, fmdn, sizeof(fmdn), 2000000);
        pv_tag_t tv;
        uint32_t mins = 0;
        CHECK(pv_tag_at(&s, 0, 3000000, &tv, &mins), "the tag is in the table");
        CHECK(tv.kind == PV_KIND_FINDMY_GOOGLE_LOST,
              "a tag once separated is now %s", pv_kind_name(tv.kind));
    }
}

/* A TAG THAT ARRIVES IN A CROWDED ROOM MUST STILL COUNT ITS PLACES.
 *
 * When the tag table is full, a new arrival may evict the least evidential
 * entry. That branch duplicated the tail's work and returned - and the one
 * thing it did not duplicate was recording the locale. So a tag admitted by
 * eviction started with no locale bit at all.
 *
 * n_locales is the evidence that separates being FOLLOWED from being near,
 * so a tracker that first appeared in a busy room needed one more place than
 * one that appeared in an empty room before it could be reported. The room
 * being crowded is not a fact about the tracker. */
static void test_vigil_an_evicted_entry_still_counts_its_locale(void)
{
    banner("vigil: a tag admitted by eviction records the place it arrived");

    pv_state_t s;
    pv_reset(&s);
    pv_set_moved(&s, true);
    pv_observe_locale(&s, 0x0F0F0F0Fu, 1000ull);

    /* Fill the table with single-sighting tags, which are the least
     * evidential and therefore the ones eviction takes. */
    const uint8_t len = mk_findmy(false);
    for (unsigned i = 0; i < PV_MAX_TAGS; i++) {
        see(&s, (uint8_t)(0x40 + i), len, 2000ull + i);
    }

    /* One more arrival, in this same place. It must be admitted AND must
     * record that it was heard here. */
    see(&s, 0xC1, len, 9000ull);

    bool found = false;
    for (unsigned i = 0; i < PV_MAX_TAGS; i++) {
        if (!s.tags[i].in_use) { continue; }
        if (s.tags[i].addr[5] != 0xC1) { continue; }
        found = true;
        CHECK(s.tags[i].n_locales >= 1u,
              "a tag admitted by eviction recorded %u locales",
              s.tags[i].n_locales);
    }
    CHECK(found, "the evicting arrival was admitted");

    /* AND IT ACCRUES FROM THERE like any other tag: a second place is a
     * second place, which is what the following verdict is built on. */
    pv_observe_locale(&s, 0xF0F0F0F0u, 20000000ull);
    pv_observe_locale(&s, 0xF0F0F0F0u, 40000000ull); /* confirmed */
    see(&s, 0xC1, len, 41000000ull);
    for (unsigned i = 0; i < PV_MAX_TAGS; i++) {
        if (s.tags[i].in_use && s.tags[i].addr[5] == 0xC1) {
            CHECK(s.tags[i].n_locales >= 2u,
                  "it should have two places now, has %u",
                  s.tags[i].n_locales);
        }
    }
}



/* THE PLACES A PERSON WOULD NAME. Replayed the way the lens hears them:
 * busy places with ~28 networks each, a home with neighbours at the edge
 * of range - with the wide signature the lens now folds into. */
static void wide_sig(uint32_t out[PV_SIG_WORDS], unsigned n_aps, uint32_t *rng)
{
    memset(out, 0, sizeof(uint32_t) * PV_SIG_WORDS);
    for (unsigned i = 0; i < n_aps; i++) {
        *rng = *rng * 1103515245u + 12345u;
        const unsigned bit = (*rng >> 8) % (32u * PV_SIG_WORDS);
        out[bit / 32u] |= 1u << (bit % 32u);
    }
}

static void test_vigil_places_as_a_person_names_them(void)
{
    banner("vigil: places are recognised in busy air, and not invented at home");
    const uint8_t tile_adv[] = { 0x03, 0x16, 0xED, 0xFE };
    static const uint8_t tag[6] = { 0x22, 0, 0, 0, 0, 0x33 };

    /* Three busy places, 28 networks each, 20 minutes in each. */
    pv_state_t s;
    pv_reset(&s);
    uint32_t rng = 5u;
    uint32_t place[3][PV_SIG_WORDS];
    for (unsigned p = 0; p < 3; p++) wide_sig(place[p], 28, &rng);
    uint64_t t = 1000000ull;
    for (unsigned p = 0; p < 3; p++) {
        for (unsigned w = 0; w < 60; w++) { /* 60 windows of 20 s */
            pv_observe_locale_wide(&s, place[p], t);
            pv_observe_adv(&s, tag, 1, -60, tile_adv, sizeof(tile_adv), t + 500000ull);
            t += 20000000ull;
        }
    }
    pv_set_moved(&s, true);
    pv_verdict_t v;
    pv_evaluate(&s, t, &v);
    CHECK_EQ(s.n_locales, 3);
    CHECK(v.band == PV_BAND_FOLLOWING, "a tag across three busy places reads %s",
          pv_band_name(v.band));

    /* Home: one strong router and two more, four neighbours heard in about
     * half the windows. An hour. */
    pv_reset(&s);
    uint32_t home[PV_SIG_WORDS];
    wide_sig(home, 3, &rng);
    t = 1000000ull;
    for (unsigned w = 0; w < 180; w++) {
        uint32_t sig[PV_SIG_WORDS];
        memcpy(sig, home, sizeof(sig));
        for (unsigned nb = 0; nb < 4; nb++) {
            rng = rng * 1103515245u + 12345u;
            if ((rng >> 8) & 1u) sig[nb % PV_SIG_WORDS] |= 1u << (20u + nb);
        }
        pv_observe_locale_wide(&s, sig, t);
        t += 20000000ull;
    }
    CHECK_EQ(s.n_locales, 1);
}

/* ==== THREE WAYS VIGIL SAID MORE THAN IT KNEW, reproduced 2026-12-22 =====
 *
 * Each with the honest twin beside it: the same history where the stronger
 * thing is true and must still be said. */

/* Carry the Tile `last` through `places` places, `gap_us` apart: each place
 * is two windows of its own landscape (a move is confirmed, never taken
 * from one), and the tag is heard six times once it is. */
static void walk_places(pv_state_t *s, uint8_t last, unsigned from, unsigned places,
                        uint64_t base, uint64_t gap_us)
{
    static const uint32_t sig[4] = { 0x55555555u, 0xAAAAAAAAu, 0x0F0F0F0Fu,
                                     0xF0F0F0F0u };
    for (unsigned k = from; k < places && k < 4u; k++) {
        const uint64_t at = base + (uint64_t)k * gap_us;
        pv_observe_locale(s, sig[k], at);
        pv_observe_locale(s, sig[k], at + 20000000ull);
        const uint8_t n = mk_service(0xFEED);
        for (unsigned i = 0; i < 6u; i++) {
            see(s, last, n, at + 21000000ull + (uint64_t)i * 1000000ull);
        }
    }
}

/* 1. A TAG NEVER STOPPED FOLLOWING.
 *
 * Nothing in the verdict asked when a tag was last heard. Carried across
 * three places in the morning and left behind at noon, it was still "a tag
 * followed you across several places" at ten at night - on the home page,
 * in the present tense, about something ten hours gone. */
static void test_vigil_a_tag_that_has_gone_is_not_following(void)
{
    banner("vigil: a tag not heard for hours is not following you now");
    pv_state_t s;
    pv_verdict_t v;
    const uint64_t base = 100ull * MIN;
    pv_reset(&s);
    walk_places(&s, 0x31, 0, 3, base, 20ull * MIN);
    const uint64_t last = base + 40ull * MIN + 26000000ull;

    pv_evaluate(&s, last + 1ull * MIN, &v);
    CHECK_EQ(v.band, PV_BAND_FOLLOWING);
    CHECK_EQ(v.n_lapsed, 0);

    /* THE TWIN: an hour of silence is a tag being quiet, which they are
     * for that long, and not a tag that has gone. */
    pv_evaluate(&s, last + 60ull * MIN, &v);
    CHECK(v.band == PV_BAND_FOLLOWING, "quiet for an hour, and dropped to %s",
          pv_band_name(v.band));

    pv_evaluate(&s, last + 600ull * MIN, &v);
    CHECK(v.band < PV_BAND_PERSISTENT, "unheard for ten hours, and still %s",
          pv_band_name(v.band));
    CHECK(v.n_following == 0, "and still counted as following (%u)", v.n_following);
    CHECK(v.n_tags == 0, "and still counted as here (%u)", v.n_tags);
    CHECK(v.n_lapsed == 1, "it is counted as gone (%u)", v.n_lapsed);
    {
        /* Still in the list, and the list can tell: the glass says "gone". */
        pv_tag_t t;
        uint32_t mins = 0;
        CHECK(pv_tag_at(&s, 0, last + 600ull * MIN, &t, &mins), "it is still listed");
        CHECK(pv_tag_lapsed(&t, last + 600ull * MIN), "and marked as gone");
        CHECK(!pv_tag_lapsed(&t, last + 60ull * MIN), "which after an hour it was not");
        CHECK(!pv_tag_lapsed(NULL, last), "NULL is survivable");
    }
    /* What happened is not taken back: it is said in the past tense. */
    CHECK(strstr(v.headline, "No tracker has followed") == NULL,
          "the headline denies what happened: %s", v.headline);
    CHECK(strstr(v.headline, "gone quiet") != NULL, "headline: %s", v.headline);

    /* Heard again, it is back with everything that was known about it. */
    see(&s, 0x31, mk_service(0xFEED), last + 601ull * MIN);
    pv_evaluate(&s, last + 602ull * MIN, &v);
    CHECK(v.band == PV_BAND_FOLLOWING, "heard again, and only %s", pv_band_name(v.band));
    CHECK_EQ(v.n_lapsed, 0);

    /* AND A ROW FOR SOMETHING GONE IS NOT KEPT FROM SOMETHING HERE. A full
     * table of tags that each travelled with you, every one unheard for
     * hours: the tag that turns up now is taken in. */
    pv_reset(&s);
    {
        static const uint32_t sg[2] = { 0x55555555u, 0xAAAAAAAAu };
        for (unsigned k = 0; k < 2u; k++) {
            pv_observe_locale(&s, sg[k], base + k * 20ull * MIN);
            pv_observe_locale(&s, sg[k], base + k * 20ull * MIN + 20000000ull);
            for (unsigned i = 0; i < PV_MAX_TAGS; i++) {
                see(&s, (uint8_t)(0x40 + i), mk_service(0xFEED),
                    base + k * 20ull * MIN + 21000000ull + i * 1000ull);
            }
        }
        const uint64_t later = base + 400ull * MIN;
        see(&s, 0x99, mk_service(0xFEED), later);
        see(&s, 0x99, mk_service(0xFEED), later + 1000000ull);
        pv_evaluate(&s, later + 2000000ull, &v);
        CHECK(v.n_tags == 1, "the tag that is here now was not taken in (%u here)",
              v.n_tags);
        CHECK_EQ(v.n_lapsed, PV_MAX_TAGS - 1u);
    }
    /* THE TWIN is test_vigil_two_places_outrank_a_full_table: while they
     * are still being heard, tags with two places give way to nobody. */
}

/* 2. "FOLLOWING" IN A HUNDRED AND ONE SECONDS.
 *
 * Three places, each confirmed, forty seconds apart: the surroundings
 * turning over as somebody walks down one street, or as the receiver's
 * view of one building shifts. Everybody else's rule for this asks for a
 * quarter of an hour at the very least. Ours asked for nothing, and the
 * allowance for a short session still left room for the top band. Now ten
 * minutes: the three places at five minutes each that test_fix_tags.c has
 * always called FOLLOWING still are. */
static void test_vigil_following_takes_longer_than_a_street(void)
{
    banner("vigil: three places in a hundred seconds is not yet following");
    pv_state_t s;
    pv_verdict_t v;
    const uint64_t base = 100ull * MIN;

    pv_reset(&s);
    pv_set_moved(&s, true);
    walk_places(&s, 0x32, 0, 3, base, 40000000ull);
    pv_evaluate(&s, base + 101000000ull, &v);
    CHECK_EQ(v.worst_locales, 3);
    CHECK(v.band < PV_BAND_FOLLOWING, "three places in 101 seconds was called %s",
          pv_band_name(v.band));
    /* It is not waved away either: it is the band below, and it says why. */
    CHECK(v.band == PV_BAND_PERSISTENT, "and it is still worth watching (%s)",
          pv_band_name(v.band));
    CHECK(v.notes & PV_NOTE_SHORT, "too little time is disclosed");
    CHECK(v.brief, "and the verdict says time is all that is missing");

    /* The fourth place, still inside ten minutes: the same. */
    walk_places(&s, 0x32, 3, 4, base, 40000000ull);
    pv_evaluate(&s, base + 9ull * MIN, &v);
    CHECK(v.band < PV_BAND_FOLLOWING, "four places in nine minutes was called %s",
          pv_band_name(v.band));
    /* Nor does the clock alone do it: last heard three minutes in, it has
     * been heard for three minutes, however long ago that was. */
    pv_evaluate(&s, base + 30ull * MIN, &v);
    CHECK(v.band < PV_BAND_FOLLOWING, "heard for three minutes, judged half an "
          "hour later, and called %s", pv_band_name(v.band));

    /* THE TWIN: it is still there eleven minutes after it was first heard.
     * Now it has followed. */
    see(&s, 0x32, mk_service(0xFEED), base + 11ull * MIN + 30000000ull);
    pv_evaluate(&s, base + 12ull * MIN, &v);
    CHECK(v.band == PV_BAND_FOLLOWING, "with you for eleven minutes across four "
          "places, and only %s", pv_band_name(v.band));
    CHECK(!v.brief, "and nothing is missing any more");
}

/* 3. ON A DESK, ONE CHANGE IN THE SURROUNDINGS WAS A JOURNEY.
 *
 * An hour at a desk beside a neighbour's tag. Then half the networks in
 * range drop out together - a power cut down the street, a mesh system
 * restarting - and the landscape reads as somewhere else. The motion
 * sensor says nobody moved, which holds back FOLLOWING; but two "places"
 * still scored the band below, and the glass said "A tracker stayed with
 * you: keep watching" to somebody who had not stood up. */
static void test_vigil_a_desk_is_not_a_journey(void)
{
    banner("vigil: sitting still, one change of surroundings is not a tag that stayed with you");
    const uint64_t base = 100ull * MIN;
    pv_state_t s;
    pv_verdict_t v;
    for (int run = 0; run < 3; run++) {
        /* 0: still, one change. 1: moved, one change. 2: still, two changes. */
        pv_reset(&s);
        pv_set_moved(&s, run == 1);
        pv_observe_locale(&s, 0x55555555u, base);
        for (unsigned m = 0; m < 60u; m++) {
            see(&s, 0x33, mk_service(0xFEED), base + (uint64_t)m * MIN);
        }
        pv_observe_locale(&s, 0xAAAAAAAAu, base + 60ull * MIN);
        pv_observe_locale(&s, 0xAAAAAAAAu, base + 60ull * MIN + 20000000ull);
        see(&s, 0x33, mk_service(0xFEED), base + 61ull * MIN);
        if (run == 2) {
            pv_observe_locale(&s, 0x0F0F0F0Fu, base + 70ull * MIN);
            pv_observe_locale(&s, 0x0F0F0F0Fu, base + 70ull * MIN + 20000000ull);
            see(&s, 0x33, mk_service(0xFEED), base + 71ull * MIN);
        }
        pv_evaluate(&s, base + 72ull * MIN, &v);
        if (run == 0) {
            CHECK(v.band <= PV_BAND_SEEN,
                  "not moved, one change of surroundings: \"%s\"", v.headline);
            CHECK(v.notes & PV_NOTE_ONE_PLACE, "and it says you have not moved");
            CHECK_EQ(v.n_tags, 1);
        } else if (run == 1) {
            /* THE TWIN: having really moved, one move is what it always
             * was - worth watching, and capped below the alarm. */
            CHECK(v.band == PV_BAND_PERSISTENT, "moved, one move: %s",
                  pv_band_name(v.band));
        } else {
            /* AND THE OTHER TWIN: a smooth car is a journey the motion
             * sensor can miss. Three places are not one coincidence, and
             * they are still said - below the alarm, as before. */
            CHECK(v.band == PV_BAND_PERSISTENT, "not moved by the sensor, but "
                  "three places: %s", pv_band_name(v.band));
        }
    }
}

void test_vigil(void)
{
    test_vigil_a_tag_that_has_gone_is_not_following();
    test_vigil_following_takes_longer_than_a_street();
    test_vigil_a_desk_is_not_a_journey();
    test_vigil_places_as_a_person_names_them();
    test_vigil_an_evicted_entry_still_counts_its_locale();
    test_vigil_a_recognised_decoy_cannot_hide_a_tracker();
    test_vigil_short_findmy_is_not_separated();
    test_vigil_table_keeps_the_evidence();
    test_vigil_evidence_outranks_arrival();
    test_vigil_two_places_outrank_a_full_table();
    test_vigil_google_find_my();
    test_vigil_named_tags();
    test_vigil_movement_gates_following();
    test_vigil_tag_list();
    test_vigil_a_camped_receiver_has_not_moved();
    test_vigil_classify_extended();
    test_vigil_other_networks_say_separated_too();
    banner("vigil: classification");

    CHECK_EQ(pv_classify(g_buf, mk_findmy(false)), PV_KIND_FINDMY);
    CHECK_EQ(pv_classify(g_buf, mk_findmy(true)), PV_KIND_FINDMY_LOST);
    CHECK_EQ(pv_classify(g_buf, mk_service(0xFEED)), PV_KIND_TILE);
    CHECK_EQ(pv_classify(g_buf, mk_service(0xFD5A)), PV_KIND_SMARTTAG);
    CHECK_EQ(pv_classify(g_buf, mk_phone()), PV_KIND_UNKNOWN);
    CHECK_EQ(pv_classify(NULL, 8), PV_KIND_UNKNOWN);
    CHECK_EQ(pv_classify(g_buf, 0), PV_KIND_UNKNOWN);

    /* Truncation at every length must never read past the buffer. The payload
     * is chosen by whoever is advertising, so this is the safety property. */
    const uint8_t full = mk_findmy(true);
    for (uint8_t cut = 0; cut <= full; cut++) {
        uint8_t tmp[32];
        memcpy(tmp, g_buf, cut);
        (void)pv_classify(tmp, cut);
    }
    CHECK(true, "every truncation length survived");

    /* A malformed AD chain (length field lies) must stop, not loop or run on. */
    {
        uint8_t bad[8] = { 0xFF, 0xFF, 0x4C, 0x00, 0x12, 0x19, 0x04, 0x00 };
        (void)pv_classify(bad, sizeof(bad));
        uint8_t zero[6] = { 0x00, 0xFF, 0x4C, 0x00, 0x12, 0x19 };
        (void)pv_classify(zero, sizeof(zero));
        CHECK(true, "malformed AD chains are survivable");
    }

    banner("vigil: following requires actually moving");
    pv_state_t s;
    pv_verdict_t v;

    /* Nothing at all. */
    pv_reset(&s);
    pv_evaluate(&s, 10 * MIN, &v);
    CHECK_EQ(v.band, PV_BAND_QUIET);
    CHECK_EQ(v.n_tags, 0);
    CHECK(v.notes & PV_NOTE_ROTATION, "rotation limit always disclosed");
    CHECK(strstr(pv_band_advice(v.band), "not a clean bill of health") != NULL,
          "QUIET never reassures");

    /* THE false positive to avoid: a café full of other people's trackers, and
     * you have not moved. Must never exceed SEEN. */
    pv_reset(&s);
    pv_observe_locale(&s, 0x0F0F0F0F, 0);
    for (uint8_t k = 0; k < 8; k++) {
        const uint8_t n = mk_findmy(false);
        for (int r = 0; r < 20; r++) {
            see(&s, (uint8_t)(0x10 + k), n, (uint64_t)r * MIN);
        }
    }
    pv_evaluate(&s, 20 * MIN, &v);
    CHECK_EQ(v.n_tags, 8);
    CHECK_EQ(v.n_following, 0);
    CHECK(v.notes & PV_NOTE_ONE_PLACE, "standing still is disclosed");
    CHECK(v.band <= PV_BAND_SEEN, "a room full of tags is not an alarm (got %s)",
          pv_band_name(v.band));
    CHECK(v.score <= 44, "capped without a second locale (got %u)", v.score);
    CHECK(strstr(pv_band_advice(v.band), "ordinary") != NULL,
          "advice says plainly this is normal");

    /* Move: the access-point landscape turns over. A tag that came with you is
     * now interesting - but ONE move is still a coincidence, so it is capped
     * below the alarm. */
    pv_observe_locale(&s, 0xF0F0F0F0, 25 * MIN);
    pv_observe_locale(&s, 0xF0F0F0F0, 25 * MIN + 20000000ull); /* confirmed */
    {
        const uint8_t n = mk_findmy(true);
        for (int r = 0; r < 10; r++) {
            see(&s, 0x10, n, (uint64_t)(26 + r) * MIN);
        }
    }
    pv_evaluate(&s, 40 * MIN, &v);
    CHECK_EQ(v.n_locales, 2);
    CHECK_EQ(v.n_following, 1);
    CHECK(v.worst_addr[5] == 0x10, "names the tag that followed");
    CHECK(v.band <= PV_BAND_PERSISTENT,
          "one move alone is not FOLLOWING (got %s)", pv_band_name(v.band));
    CHECK(v.score <= 69, "capped at two locales (got %u)", v.score);

    /* A third distinct place. Now it is travelling with you. */
    pv_observe_locale(&s, 0x00FF00FF, 60 * MIN);
    pv_observe_locale(&s, 0x00FF00FF, 60 * MIN + 20000000ull); /* confirmed */
    {
        const uint8_t n = mk_findmy(true);
        for (int r = 0; r < 10; r++) {
            see(&s, 0x10, n, (uint64_t)(61 + r) * MIN);
        }
    }
    pv_evaluate(&s, 80 * MIN, &v);
    CHECK_EQ(v.n_locales, 3);
    CHECK(v.worst_locales >= 3, "seen in three places (%u)", v.worst_locales);
    CHECK_EQ(v.band, PV_BAND_FOLLOWING);
    CHECK_EQ(v.worst_kind, PV_KIND_FINDMY_LOST);
    CHECK(v.worst_minutes >= 30, "duration reported (%u min)", v.worst_minutes);
    CHECK(strstr(v.headline, "several places") != NULL, "headline: %s", v.headline);
    CHECK(strstr(pv_band_advice(v.band), "not a statement about anybody's") != NULL,
          "advice refuses to claim intent");
    CHECK(strstr(pv_band_advice(v.band), "police") != NULL,
          "advice points somewhere real");

    /* The tags that did NOT follow are still only 'seen'. */
    CHECK_EQ(v.n_following, 1);

    /* Your own devices are supposed to follow you. Marking one known removes
     * it from the verdict entirely rather than fudging its score. */
    {
        uint8_t mine[6];
        addr_of(mine, 0x10);
        CHECK(pv_mark_known(&s, mine), "marked known");
        pv_evaluate(&s, 80 * MIN, &v);
        CHECK_EQ(v.n_following, 0);
        CHECK(v.band <= PV_BAND_SEEN, "your own tag no longer alarms (got %s)",
              pv_band_name(v.band));
        CHECK(v.notes & PV_NOTE_KNOWN, "known list disclosed");
    }

    /* A small drift in the access-point landscape is the SAME place - walking
     * to the other end of an office must not count as travelling. */
    pv_reset(&s);
    pv_observe_locale(&s, 0xFFFF0000, 0);
    pv_observe_locale(&s, 0xFFFE0000, 1 * MIN);
    pv_observe_locale(&s, 0xFFFC0000, 2 * MIN);
    pv_evaluate(&s, 3 * MIN, &v);
    CHECK_EQ(v.n_locales, 1);

    /* Non-tracker traffic is ignored entirely: phones and laptops advertise
     * constantly and are not what this lens is about. */
    pv_reset(&s);
    pv_observe_locale(&s, 0x12345678, 0);
    {
        const uint8_t n = mk_phone();
        for (int r = 0; r < 50; r++) {
            see(&s, 0x55, n, (uint64_t)r * MIN);
        }
    }
    pv_evaluate(&s, 50 * MIN, &v);
    CHECK_EQ(v.n_tags, 0);
    CHECK_EQ(v.band, PV_BAND_QUIET);

    /* A short session cannot be confident, however much it saw. */
    {
        pv_state_t q;
        pv_verdict_t qv;
        pv_reset(&q);
        pv_observe_locale(&q, 0x0000FFFF, 0);
        const uint8_t n = mk_findmy(true);
        uint8_t a[6];
        addr_of(a, 0x77);
        pv_observe_adv(&q, a, 1, -50, g_buf, n, 0);
        pv_observe_locale(&q, 0xFFFF0000, 30ull * 1000000ull);
        pv_observe_adv(&q, a, 1, -50, g_buf, n, 30ull * 1000000ull);
        pv_evaluate(&q, 40ull * 1000000ull, &qv);
        CHECK(qv.notes & PV_NOTE_SHORT, "short session disclosed");
        CHECK(qv.ceiling < 84, "and the ceiling reflects it (%u)", qv.ceiling);
    }

    /* Capacity is bounded and disclosed rather than overrun. */
    {
        pv_state_t big;
        pv_verdict_t bv;
        pv_reset(&big);
        pv_observe_locale(&big, 0xABCDEF01, 0);
        const uint8_t n = mk_service(0xFEED);
        for (unsigned i = 0; i < PV_MAX_TAGS + 8u; i++) {
            uint8_t a[6];
            addr_of(a, (uint8_t)i);
            pv_observe_adv(&big, a, 1, -70, g_buf, n, (uint64_t)i);
        }
        pv_evaluate(&big, 10 * MIN, &bv);
        CHECK(bv.notes & PV_NOTE_FULL, "table full is disclosed");
    }

    /* NULLs are survivable. */
    pv_reset(NULL);
    pv_observe_locale(NULL, 1, 1);
    pv_observe_adv(NULL, NULL, 0, 0, NULL, 0, 0);
    pv_evaluate(NULL, 0, &v);
    pv_evaluate(&s, 0, NULL);
    CHECK(!pv_mark_known(NULL, NULL), "NULL mark refused");
    CHECK(true, "NULL arguments do not crash");

    /* Vocabulary. This subject in particular must never promise safety. */
    for (int b = PV_BAND_QUIET; b < PV_BAND_COUNT; b++) {
        const char *nm = pv_band_name((pv_band_t)b);
        const char *ad = pv_band_advice((pv_band_t)b);
        CHECK(nm && *nm && ad && *ad, "band %d described", b);
        CHECK_BAND_WORD(nm);
        CHECK(strstr(ad, "you are safe") == NULL, "advice never says you are safe");
        CHECK(strstr(ad, "no tracker") == NULL, "advice never promises absence");
    }
    for (int k = 0; k < PV_KIND_COUNT; k++) {
        CHECK(pv_kind_name((pv_kind_t)k)[0] != '\0', "kind %d named", k);
    }

    banner("vigil: a decoy element must not hide what follows it");
    {
        /* AN ADVERTISEMENT IS SEVERAL AD STRUCTURES, AND THE WALK MUST SEE
         * ALL OF THEM. pv_observe_adv() drops anything classified UNKNOWN, so
         * a classifier that gives up part way through does not merely miss a
         * detail - it makes the device invisible to an anti-stalking lens. */

        /* A four-byte Apple manufacturer element: a company ID and one byte,
         * carrying no Find My type. On its own it is nothing. */
        const uint8_t decoy[] = { 0x03, 0xFF, 0x4C, 0x00 };
        CHECK(pv_classify(decoy, sizeof decoy) == PV_KIND_UNKNOWN,
              "an Apple scrap alone should name nothing");

        /* The same scrap, followed by a Flipper announcing itself by name.
         * The Flipper must still be found. */
        const uint8_t hidden_flipper[] = {
            0x03, 0xFF, 0x4C, 0x00,                       /* the decoy      */
            0x0A, 0x09, 'F', 'l', 'i', 'p', 'p', 'e', 'r', ' ', 'X'
        };
        CHECK(pv_classify(hidden_flipper, sizeof hidden_flipper) == PV_KIND_FLIPPER,
              "a decoy in front of a Flipper hid it; got %d",
              (int)pv_classify(hidden_flipper, sizeof hidden_flipper));

        /* And in front of a SmartTag's service UUID. */
        const uint8_t hidden_tag[] = {
            0x03, 0xFF, 0x4C, 0x00,                       /* the decoy      */
            0x03, 0x16, 0x5A, 0xFD                        /* 0xFD5A         */
        };
        CHECK(pv_classify(hidden_tag, sizeof hidden_tag) == PV_KIND_SMARTTAG,
              "a decoy in front of a SmartTag hid it; got %d",
              (int)pv_classify(hidden_tag, sizeof hidden_tag));

        /* A real Find My element still wins when it is actually there. */
        const uint8_t findmy[] = { 0x06, 0xFF, 0x4C, 0x00, 0x12, 0x19, 0x04 };
        const pv_kind_t k = pv_classify(findmy, sizeof findmy);
        CHECK(k == PV_KIND_FINDMY || k == PV_KIND_FINDMY_LOST,
              "a Find My element should still be named, got %d", (int)k);
    }

    banner("vigil: a company ID is not a tracker");
    {
        /* 0x0075 IS SAMSUNG, NOT A GALAXY SMARTTAG. Every Galaxy phone, every
         * pair of Buds and every Watch advertises under it, and this lens
         * accuses whatever it names of possibly following somebody. */
        const uint8_t galaxy[] = { 0x05, 0xFF, 0x75, 0x00, 0x42, 0x01 };
        CHECK(pv_classify(galaxy, sizeof galaxy) != PV_KIND_SMARTTAG,
              "a Samsung company ID alone must not be called a SmartTag");

        /* The honest signal: the SmartThings Find service UUID. */
        const uint8_t smarttag[] = { 0x03, 0x16, 0x5A, 0xFD };
        CHECK(pv_classify(smarttag, sizeof smarttag) == PV_KIND_SMARTTAG,
              "0xFD5A must still name a SmartTag");
    }
}

/* Pharos host tests - Rival, the lens that looks for TOOLS rather than attacks.
 *
 * The dangerous failure mode here is not missing a Flipper. It is calling
 * somebody's headphones an attack tool: this lens points at PEOPLE in a room,
 * and a false positive is an accusation. So most of what follows is the list
 * of things it must refuse to flag.
 */
#include <string.h>

#include "pharos_rival.h"
#include "pharos_tower.h"
#include "test_support.h"

#define T0 1000000ull

static const uint8_t A1[6] = { 0x0C, 0xFA, 0x22, 0x11, 0x22, 0x33 };
static const uint8_t A2[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };

static void test_rival_names(void)
{
    banner("rival: what announces itself, and what must never be flagged");

    CHECK_EQ(prv_classify_name("Flipper Zaqp", 12, true), PRV_KIND_FLIPPER);
    /* Case must not matter - firmware forks rename things. */
    CHECK_EQ(prv_classify_name("flipper bob", 11, true), PRV_KIND_FLIPPER);
    CHECK_EQ(prv_classify_name("pwnagotchi_ab12", 15, false), PRV_KIND_PWNAGOTCHI);
    CHECK_EQ(prv_classify_name("Pineapple_1234", 14, false), PRV_KIND_PINEAPPLE);
    CHECK_EQ(prv_classify_name("ESP32-Marauder", 14, true), PRV_KIND_DEAUTHER);
    CHECK_EQ(prv_classify_name("HC-05", 5, true), PRV_KIND_SERIAL_BRIDGE);
    CHECK_EQ(prv_classify_name("ESP32_1A2B", 10, true), PRV_KIND_DEV_BOARD);

    /* THE REFUSALS. Every one of these is a real product name that a naive
     * substring match would flag, and flagging one is an accusation aimed at
     * whoever is holding it. */
    static const char *innocent[] = {
        "JBL Flip 5",        /* "Flip" is not "Flipper"            */
        "Flip Phone",
        "AirPods Pro",
        "Galaxy Buds",
        "MX Master 3",
        "Bose QC45",
        "Tile",
        "My Passport",
        "Pixel Buds",
        "Apple Watch",
    };
    for (unsigned i = 0; i < sizeof(innocent) / sizeof(innocent[0]); i++) {
        const prv_kind_t k =
            prv_classify_name(innocent[i], (uint8_t)strlen(innocent[i]), true);
        CHECK(k == PRV_KIND_NONE, "\"%s\" must not be flagged (got %s)",
              innocent[i], prv_kind_name(k));
    }

    /* A Flipper name over WI-FI is not a Flipper: the Bluetooth name is the
     * signal, and an access point somebody called "Flipper" is a network. */
    CHECK_EQ(prv_classify_name("Flipper Zaqp", 12, false), PRV_KIND_NONE);

    /* Empty and NULL must be safe. */
    CHECK_EQ(prv_classify_name(NULL, 0, true), PRV_KIND_NONE);
    CHECK_EQ(prv_classify_name("", 0, true), PRV_KIND_NONE);
}

/* Owning a tool is not an offence. A Flipper sitting in somebody's pocket must
 * be reported and must NOT alarm, or the operator learns to ignore the lens. */
static void test_rival_presence_is_capped(void)
{
    banner("rival: presence alone never reaches the alarm band");
    prv_state_t s;
    prv_verdict_t v;
    prv_reset(&s);

    for (int i = 0; i < 40; i++) {
        prv_observe_ble(&s, A1, "Flipper Zaqp", -40,
                        T0 + (uint64_t)i * 1000000ull);
    }
    prv_evaluate(&s, T0 + 40000000ull, &v);

    CHECK_EQ(v.worst_kind, PRV_KIND_FLIPPER);
    CHECK_EQ(v.n_flipper, 1);
    CHECK(v.families & PRV_FAM_PRESENT, "presence is reported");
    CHECK((v.families & PRV_FAM_ACTIVE) == 0, "nothing is being DONE with it");
    CHECK(v.score <= PRV_CAP_PRESENCE_ONLY,
          "presence is capped at %u (got %u)", PRV_CAP_PRESENCE_ONLY, v.score);
    CHECK(v.band < PRV_BAND_ACTIVE, "and it does not alarm");
}

/* The one thing that DOES justify raising a voice: an advertisement flood,
 * which is a burst of distinct advertisers no ordinary room produces. */
static void test_rival_spam_is_active(void)
{
    banner("rival: an advertisement flood is something being DONE");
    prv_state_t s;
    prv_verdict_t v;
    prv_reset(&s);

    uint8_t addr[6] = { 0x02, 0, 0, 0, 0, 0 };
    for (int i = 0; i < 120; i++) {
        addr[4] = (uint8_t)(i >> 8);
        addr[5] = (uint8_t)i;
        /* Spam advertisers carry junk names, not tool names. */
        prv_observe_ble(&s, addr, NULL, -50, T0 + (uint64_t)i * 5000ull);
    }
    prv_evaluate(&s, T0 + 1000000ull, &v);

    CHECK(v.peak_new_per_s >= 60, "the flood was counted (%u/s)", v.peak_new_per_s);
    CHECK(v.notes & PRV_NOTE_SPAM, "and named as spam");
    CHECK(v.families & PRV_FAM_ACTIVE, "which is the ACTIVE family");
    CHECK_EQ(v.band, PRV_BAND_ACTIVE);
}

/* An ordinary busy room must not read as a flood. */
static void test_rival_busy_room_is_not_a_flood(void)
{
    banner("rival: a busy room is not an advertisement flood");
    prv_state_t s;
    prv_verdict_t v;
    prv_reset(&s);

    uint8_t addr[6] = { 0x02, 0, 0, 0, 0, 0 };
    /* Twelve phones and earbuds, each advertising a few times a second. */
    for (int sec = 0; sec < 6; sec++) {
        for (int d = 0; d < 12; d++) {
            addr[5] = (uint8_t)d;
            prv_observe_ble(&s, addr, "AirPods Pro", -60,
                            T0 + (uint64_t)sec * 1000000ull + (uint64_t)d * 20000ull);
        }
    }
    prv_evaluate(&s, T0 + 6000000ull, &v);

    CHECK((v.notes & PRV_NOTE_SPAM) == 0, "not called spam (peak %u/s)",
          v.peak_new_per_s);
    CHECK((v.families & PRV_FAM_ACTIVE) == 0, "and not called active");
    CHECK_EQ(v.n_devices, 0); /* AirPods are not this lens' business */
}


/* A CAFE IS NOT A FLOOD. Twenty-six phones, buds and watches at their own
 * advertising rates, every repeat delivered, a third of them heard; one
 * pair of earbuds in use sending its pairing-shaped payload the whole
 * time. This read IN USE on 99% of ticks with no tool in the room. */
static void test_rival_a_cafe_is_not_in_use(void)
{
    banner("rival: a room of ordinary devices is not an advertisement flood");
    prv_state_t s; prv_verdict_t v;
    prv_reset(&s);
    uint32_t lcg = 7u;
    unsigned active_ticks = 0, ticks = 0;
    /* AirPods in use: Apple 0x004C type 0x07 proximity pairing. */
    static const uint8_t pods[27] = { 26, 0xFF, 0x4C, 0x00, 0x07, 0x19, 0x01, 0x0E,
                                      0x20, 0x2B, 0x99, 0x8F, 0x01, 0x00, 0x05, 0xAA,
                                      0xB5, 0x2E, 0x44, 0x7E, 0x17, 0x6C, 0x4F, 0xA7,
                                      0x9E, 0x12, 0x33 };
    const uint8_t pods_addr[6] = { 0x5C, 0x1B, 0xF4, 0xAA, 0xBB, 0xCC };
    for (uint64_t t = T0; t < T0 + 60ull * 1000000ull; t += 10000ull) {
        for (unsigned d = 0; d < 26; d++) {
            /* each device: 4..12 adverts a second, heard 35% of the time */
            lcg = lcg * 1103515245u + 12345u;
            const unsigned rate = 4u + (d % 9u);
            if ((lcg >> 8) % 100u >= rate) continue;
            lcg = lcg * 1103515245u + 12345u;
            if ((lcg >> 8) % 100u >= 35u) continue;
            uint8_t a[6] = { 0x4A, 0x11, 0x22, 0x33, 0x44, (uint8_t)d };
            prv_observe_ble(&s, a, NULL, (int8_t)(-50 - (d % 25)), t);
        }
        lcg = lcg * 1103515245u + 12345u;
        if ((lcg >> 8) % 100u < 3u) { /* ~3.5/s heard from the earbuds */
            prv_observe_ble_adv(&s, pods_addr, NULL, pods, sizeof(pods), -48, t);
        }
        if ((t - T0) % 50000ull == 0) {
            prv_evaluate(&s, t, &v);
            ticks++;
            if (v.families & PRV_FAM_ACTIVE) active_ticks++;
        }
    }
    CHECK(active_ticks == 0, "ACTIVE on %u of %u ticks (peak %u/s, notes 0x%x)",
          active_ticks, ticks, v.peak_new_per_s, v.notes);

    /* ...and a flood that draws a fresh address per advertisement still is. */
    prv_reset(&s);
    for (unsigned i = 0; i < 300; i++) {
        uint8_t a[6] = { 0x7A, (uint8_t)(i >> 8), (uint8_t)i, 0x11, 0x22, 0x33 };
        prv_observe_ble(&s, a, NULL, (int8_t)(-45 - (i % 30)), T0 + (uint64_t)i * 10000ull);
    }
    prv_evaluate(&s, T0 + 3000000ull, &v);
    CHECK(v.notes & PRV_NOTE_SPAM, "a hundred fresh addresses a second is spam");
    CHECK(v.families & PRV_FAM_ACTIVE, "and ACTIVE");
}

/* THE RATE THRESHOLD IS INCLUSIVE, AND BOTH SIDES OF IT ARE ASSERTED.
 *
 * Everything else here tests a flood far above sixty a second or a room far
 * below it, which leaves the boundary itself free to drift by one. It is a
 * boundary worth nailing down: on the quiet side the engine takes an early
 * exit and reports QUIET, and on the loud side an advertisement flood sets
 * the floor of its own band - so one step across it is the difference
 * between "nothing announced itself to this receiver" and ACTIVE.
 *
 * Sixty DISTINCT addresses, because that is what the rate counts - four
 * devices at fifteen a second are four devices. Their levels are spread
 * across thirty dB so the coherence test is not what fires, or this would
 * pass with the rate test deleted entirely. No pairing payload and no tool
 * names either, so the rate is the ONLY evidence. */
static void test_rival_rate_threshold_is_inclusive(void)
{
    banner("rival: exactly sixty a second is a flood, fifty-nine is not");
    uint8_t addr[6] = { 0x02, 0, 0, 0, 0, 0 };

    /* EXACTLY sixty inside one wall second. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        for (int i = 0; i < 60; i++) {
            addr[5] = (uint8_t)i;
            prv_observe_ble(&s, addr, NULL, (int8_t)(-40 - (i % 30)),
                            T0 + (uint64_t)i * 15000ull);
        }
        prv_evaluate(&s, T0 + 1000000ull, &v);

        CHECK_EQ(v.peak_new_per_s, 60u);
        CHECK(v.cohere_addrs < PRV_COHERE_ADDRS,
              "the rate is the only evidence (%u coherent addresses)",
              v.cohere_addrs);
        CHECK((v.notes & PRV_NOTE_PAIR_SPAM) == 0, "no pairing payload either");
        CHECK(v.notes & PRV_NOTE_SPAM, "sixty a second IS named as spam");
        CHECK(v.families & PRV_FAM_ACTIVE, "and it is the ACTIVE family");
        CHECK_EQ(v.score, 60u); /* the band floor, not a nudge */
        CHECK_EQ(v.band, PRV_BAND_ACTIVE);
    }

    /* One advertisement fewer, and the lens must stay quiet. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        for (int i = 0; i < 59; i++) {
            addr[5] = (uint8_t)i;
            prv_observe_ble(&s, addr, NULL, (int8_t)(-40 - (i % 30)),
                            T0 + (uint64_t)i * 15000ull);
        }
        prv_evaluate(&s, T0 + 1000000ull, &v);

        CHECK_EQ(v.peak_new_per_s, 59u);
        CHECK((v.notes & PRV_NOTE_SPAM) == 0, "fifty-nine is not a flood");
        CHECK((v.families & PRV_FAM_ACTIVE) == 0, "and nothing is being DONE");
        CHECK(v.band < PRV_BAND_ACTIVE, "so it does not alarm");
    }

    /* FIFTY-NINE PAST THE EARLY EXIT.
     *
     * The block above cannot see the rate test's own threshold, because at
     * fifty-nine with nothing identified the verdict returns early and never
     * reaches it - so the comparison could be loosened by one and stay
     * invisible. A device that IS identified holds that door open, and then
     * the rate test has to decide fifty-nine on its own terms.
     *
     * It must decide "not a flood". Somebody's Flipper in their pocket in a
     * room with four chatty accessories is presence, which is capped, not an
     * attack - and calling it one is the accusation this lens exists to
     * avoid making. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        for (int i = 0; i < 59; i++) {
            if (i % 12 == 0) {
                prv_observe_ble(&s, A1, "Flipper Zaqp", -40,
                                T0 + (uint64_t)i * 15000ull);
            } else {
                addr[5] = (uint8_t)i;
                prv_observe_ble(&s, addr, NULL, (int8_t)(-40 - (i % 30)),
                                T0 + (uint64_t)i * 15000ull);
            }
        }
        prv_evaluate(&s, T0 + 1000000ull, &v);

        /* 59 advertisements, 55 distinct advertisers (the Flipper repeats). */
        CHECK_EQ(v.peak_new_per_s, 55u);
        CHECK_EQ(v.n_devices, 1); /* so the early exit is NOT what answered */
        CHECK(v.families & PRV_FAM_PRESENT, "the Flipper is reported");
        CHECK((v.notes & PRV_NOTE_SPAM) == 0,
              "fifty-nine a second is still not a flood");
        CHECK((v.families & PRV_FAM_ACTIVE) == 0,
              "and presence is not something being DONE");
        CHECK(v.score <= PRV_CAP_PRESENCE_ONLY,
              "so the presence cap still applies (got %u)", v.score);
        CHECK(v.band < PRV_BAND_ACTIVE, "and it does not alarm");
    }
}

static void test_rival_listing_and_vocabulary(void)
{
    banner("rival: the list is capability-ordered and everything names itself");
    prv_state_t s;
    prv_verdict_t v;
    prv_reset(&s);

    prv_observe_ble(&s, A2, "ESP32_1A2B", -30, T0);          /* weak       */
    prv_observe_ble(&s, A1, "Flipper Zaqp", -80, T0 + 1000); /* capable    */
    prv_evaluate(&s, T0 + 2000000ull, &v);

    prv_device_t d;
    CHECK(prv_device_at(&s, 0, &d), "there is a first device");
    CHECK_EQ(d.kind, PRV_KIND_FLIPPER);
    CHECK(prv_device_at(&s, 1, &d), "and a second");
    CHECK_EQ(d.kind, PRV_KIND_DEV_BOARD);
    CHECK(!prv_device_at(&s, 2, &d), "and the list terminates");

    /* Deafness is on EVERY verdict, not in a footnote: a quiet screen here
     * must never be read as "there is nothing here". */
    CHECK(v.notes & PRV_NOTE_BREDR_BLIND, "classic Bluetooth deafness declared");
    CHECK(v.notes & PRV_NOTE_SUBGHZ_BLIND, "sub-GHz deafness declared");

    for (int k = 0; k < PRV_KIND_COUNT; k++) {
        CHECK(prv_kind_name((prv_kind_t)k) != NULL, "kind %d names itself", k);
        CHECK(prv_kind_note((prv_kind_t)k) != NULL, "kind %d explains itself", k);
    }
    for (int b = 0; b < PRV_BAND_COUNT; b++) {
        const char *n = prv_band_name((prv_band_t)b);
        const char *a = prv_band_advice((prv_band_t)b);
        CHECK(n && *n, "band %d named", b);
        CHECK(a && *a, "band %d advised", b);
        CHECK(strstr(n, "HOSTILE") == NULL, "no band calls anybody hostile");
        CHECK_BAND_WORD(n);
        CHECK(strstr(a, " safe") == NULL, "no band claims safety");
    }
}


/* A Pwnagotchi is NOT found by name, and the first version of this lens tried
 * to. Its advertisement is a beacon with NO SSID at all, carrying a chunked
 * JSON payload in information elements 222 and 224-226, sent from a hardcoded
 * de:ad:be:ef:de:ad. Two independent signals; either is sufficient. */
static void test_rival_pwnagotchi(void)
{
    banner("rival: a Pwnagotchi has no SSID to match on");
    static const uint8_t PWN[6]  = { 0xDE, 0xAD, 0xBE, 0xEF, 0xDE, 0xAD };
    static const uint8_t OTHER[6] = { 0x02, 0x99, 0x88, 0x77, 0x66, 0x55 };

    CHECK(prv_is_pwnagotchi_addr(PWN), "the advertisement address is known");
    CHECK(!prv_is_pwnagotchi_addr(OTHER), "and nothing else matches it");

    /* Signal one: the address, with no SSID and no whisper flag. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        for (int i = 0; i < 8; i++) {
            prv_observe_beacon(&s, PWN, NULL, 0, false, -55,
                               T0 + (uint64_t)i * 500000ull);
        }
        prv_evaluate(&s, T0 + 4000000ull, &v);
        CHECK_EQ(v.n_pwnagotchi, 1);
        CHECK_EQ(v.worst_kind, PRV_KIND_PWNAGOTCHI);
    }

    /* Signal two: the whisper elements, from a DIFFERENT address - which is
     * what a fork that changed the constant would look like. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        for (int i = 0; i < 8; i++) {
            prv_observe_beacon(&s, OTHER, "Sleepy", 6, true, -55,
                               T0 + (uint64_t)i * 500000ull);
        }
        prv_evaluate(&s, T0 + 4000000ull, &v);
        CHECK_EQ(v.n_pwnagotchi, 1);
        /* The unit's own name, lifted out of the whisper payload by the radio,
         * is what gets shown - a beacon with no SSID leaves the field free. */
        CHECK(strcmp(v.worst_name, "Sleepy") == 0,
              "the unit's name is carried through (got \"%s\")", v.worst_name);
    }

    /* An ORDINARY beacon from an ordinary access point must not be either. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        for (int i = 0; i < 8; i++) {
            prv_observe_beacon(&s, OTHER, "Sunset12", 8, false, -55,
                               T0 + (uint64_t)i * 500000ull);
        }
        prv_evaluate(&s, T0 + 4000000ull, &v);
        CHECK_EQ(v.n_pwnagotchi, 0);
        CHECK_EQ(v.n_devices, 0);
    }

    /* The deauther's documented default access-point name. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        prv_observe_beacon(&s, OTHER, "pwned", 5, false, -40, T0);
        prv_evaluate(&s, T0 + 1000000ull, &v);
        CHECK_EQ(v.worst_kind, PRV_KIND_DEAUTHER);
    }
}


/* A Flipper Zero cannot be found by name and never could: Pharos scans
 * PASSIVELY, so it sees the advertisement and never the scan response where
 * the name lives. Measured in a real room, 19 of 23 advertisers were nameless.
 *
 * What the advertisement does carry is a 128-bit service UUID whose bytes
 * identify the device and its shell colour. */
static void test_rival_flipper_advertisement(void)
{
    banner("rival: the Flipper is found by its advertised UUID, not its name");
    const char *colour = NULL;

    /* THE REAL THING, captured off a Flipper on a desk:
     *   0201 06 | 07 09 "R3ghon" | 03 02 82 30 | 02 0a 00
     * The signature is a 16-bit service UUID (AD type 0x02), NOT a 128-bit
     * one - and the unit is RENAMED, so no name match could ever fire. */
    static const uint8_t real[] = {
        0x02, 0x01, 0x06,
        0x07, 0x09, 0x52, 0x33, 0x67, 0x68, 0x6f, 0x6e, /* "R3ghon" */
        0x03, 0x02, 0x82, 0x30,                          /* UUID 0x3082 */
        0x02, 0x0a, 0x00,
    };
    CHECK_EQ(prv_classify_adv(real, sizeof(real), &colour), PRV_KIND_FLIPPER);
    CHECK(colour && strcmp(colour, "white") == 0,
          "shell colour read from the UUID (got \"%s\")", colour ? colour : "");

    /* The other two shells. */
    uint8_t adv[8] = { 0x02, 0x01, 0x06, 0x03, 0x02, 0x81, 0x30, 0x00 };
    CHECK_EQ(prv_classify_adv(adv, 7, &colour), PRV_KIND_FLIPPER);
    CHECK(strcmp(colour, "black") == 0, "black");
    adv[5] = 0x83;
    CHECK_EQ(prv_classify_adv(adv, 7, &colour), PRV_KIND_FLIPPER);
    CHECK(strcmp(colour, "transparent") == 0, "transparent");

    /* THE SAME BYTES ANYWHERE ELSE MUST NOT MATCH. Scanning the payload for
     * two loose bytes - which is what some tools do - would collide by chance
     * across a room of advertisers, and every false positive on this lens is
     * an accusation pointed at a person. Real Apple manufacturer data from the
     * same capture, doctored to contain the pair: */
    uint8_t mfg[20] = { 0 };
    mfg[0] = 17; mfg[1] = 0xFF; mfg[2] = 0x4C; mfg[3] = 0x00;
    mfg[4] = 0x82; mfg[5] = 0x30;
    CHECK_EQ(prv_classify_adv(mfg, 18, &colour), PRV_KIND_NONE);

    /* A neighbouring 16-bit UUID must not match either. */
    uint8_t near[8] = { 0x02, 0x01, 0x06, 0x03, 0x02, 0x84, 0x30, 0x00 };
    CHECK_EQ(prv_classify_adv(near, 7, &colour), PRV_KIND_NONE);

    /* A nameless ordinary advertisement is not a Flipper. */
    uint8_t plain[8] = { 0x02, 0x01, 0x06, 0x03, 0x03, 0x0F, 0x18, 0x00 };
    CHECK_EQ(prv_classify_adv(plain, 7, &colour), PRV_KIND_NONE);

    CHECK_EQ(prv_classify_adv(NULL, 0, &colour), PRV_KIND_NONE);

    /* End to end: a nameless Flipper advertisement must still be found, and
     * the colour used as its label since no name is obtainable passively. */
    prv_state_t st;
    prv_verdict_t v;
    prv_reset(&st);
    adv[5] = 0x81;
    static const uint8_t F[6] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66 };
    for (int i = 0; i < 6; i++) {
        prv_observe_ble_adv(&st, F, NULL, adv, 18, -45,
                            T0 + (uint64_t)i * 500000ull);
    }
    prv_evaluate(&st, T0 + 3000000ull, &v);
    CHECK_EQ(v.n_flipper, 1);
    CHECK_EQ(v.worst_kind, PRV_KIND_FLIPPER);
    CHECK(strcmp(v.worst_name, "black") == 0,
          "labelled by shell colour when no name is obtainable (got \"%s\")",
          v.worst_name);
}


/* Build an Apple Nearby Action advertisement - the payload a phone raises a
 * pairing dialog for, and the one every BLE-spam tool broadcasts. */
static uint8_t g_pair[16];
static const uint8_t *apple_pair(uint8_t model, uint8_t *len)
{
    g_pair[0] = 0x02; g_pair[1] = 0x01; g_pair[2] = 0x06;
    g_pair[3] = 0x07;              /* length */
    g_pair[4] = 0xFF;              /* manufacturer specific */
    g_pair[5] = 0x4C; g_pair[6] = 0x00;  /* Apple, little-endian */
    g_pair[7] = 0x0F;              /* Nearby Action */
    g_pair[8] = 0x05;              /* its length */
    g_pair[9] = 0xC0;              /* action flags - the same in every one */
    g_pair[10] = model;            /* the action type: the code that varies */
    g_pair[11] = 0x00;
    *len = 12;
    return g_pair;
}

/* PAIRING-POPUP SPAM is the attack every one of these tools ships with, and it
 * is detected by DIVERSITY rather than volume: a real room has a few
 * accessories each advertising the one model they are, while a spammer cycles
 * through dozens of codes from rotating addresses. That distinction is what
 * keeps it quiet in an airport. */
static void test_rival_pairing_spam(void)
{
    banner("rival: pairing-popup spam is model diversity, not volume");
    uint8_t alen = 0;
    uint8_t addr[6] = { 0x02, 0, 0, 0, 0, 0 };

    /* The attack: many models, rotating addresses, in a few seconds. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        for (int i = 0; i < 40; i++) {
            addr[5] = (uint8_t)i;
            const uint8_t *a = apple_pair((uint8_t)(0x01 + (i % 12)), &alen);
            prv_observe_ble_adv(&s, addr, NULL, a, alen, -45,
                                T0 + (uint64_t)i * 50000ull);
        }
        prv_evaluate(&s, T0 + 2000000ull, &v);
        CHECK(v.pair_models >= PRV_SPAM_MODELS, "model diversity seen (%u)",
              v.pair_models);
        CHECK(v.notes & PRV_NOTE_PAIR_SPAM, "named as pairing spam");
        CHECK(v.families & PRV_FAM_ACTIVE, "which is something being DONE");
        CHECK_EQ(v.band, PRV_BAND_ACTIVE);
    }

    /* THE ROOM THAT MUST STAY QUIET. Three real accessories, each advertising
     * the ONE model it actually is, as often as they like. Volume alone is not
     * the signal and a busy cafe must not read as an attack. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        for (int i = 0; i < 90; i++) {
            const uint8_t which = (uint8_t)(i % 3);
            addr[5] = which;                     /* stable addresses */
            const uint8_t *a = apple_pair((uint8_t)(0x20 + which), &alen);
            prv_observe_ble_adv(&s, addr, NULL, a, alen, -55,
                                T0 + (uint64_t)i * 40000ull);
        }
        prv_evaluate(&s, T0 + 4000000ull, &v);
        CHECK(v.pair_advs >= PRV_SPAM_ADVS, "plenty of advertisements (%u)",
              v.pair_advs);
        CHECK(v.pair_models < PRV_SPAM_MODELS,
              "but only three models (%u)", v.pair_models);
        CHECK((v.notes & PRV_NOTE_PAIR_SPAM) == 0,
              "so it is NOT called spam");
        CHECK(v.band < PRV_BAND_ACTIVE, "and does not alarm");
    }

    /* Google Fast Pair carries the same kind of code and must count too. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        uint8_t g[12] = { 0x02, 0x01, 0x06, 0x06, 0x16, 0x2C, 0xFE, 0, 0, 0, 0, 0 };
        for (int i = 0; i < 40; i++) {
            addr[5] = (uint8_t)i;
            g[9] = (uint8_t)(0x40 + (i % 10)); /* model byte */
            prv_observe_ble_adv(&s, addr, NULL, g, 11, -45,
                                T0 + (uint64_t)i * 50000ull);
        }
        prv_evaluate(&s, T0 + 2000000ull, &v);
        CHECK(v.notes & PRV_NOTE_PAIR_SPAM, "Fast Pair spam counted too");
    }
}


/* SWITCHING IT OFF MUST SWITCH IT OFF EVERYWHERE.
 *
 * Reported from the room: "I turned off my Flipper Zero but it still shows one
 * detected." The list had already dropped it - that path was made stale-aware
 * when this bug was fixed the first time - but the COUNT above the list had
 * not, so the screen said "hardware identified: 1" over an empty list.
 *
 * A screen that contradicts itself is worse than either half alone: the
 * operator has to pick which line to believe and has nothing to pick with. So
 * the invariant is not "the count expires" - it is that the count and the list
 * agree, always, and that is what this asserts. */
static void test_rival_switched_off_everywhere(void)
{
    banner("rival: the count and the list never disagree");
    prv_state_t s; prv_verdict_t v;
    prv_reset(&s);

    const uint8_t addr[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
    uint8_t alen = 0;
    /* The real capture, from the test above: a renamed unit, found by its
     * advertised UUID. */
    static const uint8_t fz[] = {
        0x02, 0x01, 0x06,
        0x07, 0x09, 0x52, 0x33, 0x67, 0x68, 0x6f, 0x6e, /* "R3ghon" */
        0x03, 0x02, 0x82, 0x30,                          /* UUID 0x3082 */
        0x02, 0x0a, 0x00,
    };
    alen = (uint8_t)sizeof(fz);
    for (int i = 0; i < 10; i++) {
        prv_observe_ble_adv(&s, addr, "R3ghon", fz, alen, -57,
                            T0 + (uint64_t)i * 200000ull);
    }
    const uint64_t last = T0 + 9ull * 200000ull;

    /* While it is on. */
    prv_evaluate(&s, last, &v);
    CHECK_EQ(v.n_devices, 1);
    CHECK_EQ(v.n_flipper, 1);
    {
        prv_device_t d;
        CHECK(prv_device_at_now(&s, 0, last, &d), "and the list has a row");
        CHECK_EQ(d.kind, PRV_KIND_FLIPPER);
    }

    /* Just inside this device's own window: still both. The window is no
     * longer a constant - it follows the cadence the device was heard at - so
     * the test asks for it rather than assuming thirty seconds. */
    const uint64_t win = prv_expiry_us(&s.dev[0]);
    const uint64_t warm = last + win - 1000000ull;
    prv_evaluate(&s, warm, &v);
    CHECK_EQ(v.n_devices, 1);
    {
        prv_device_t d;
        CHECK(prv_device_at_now(&s, 0, warm, &d), "list still has it");
    }

    /* Switched off. Past the window, BOTH must let go - and the score must
     * come back down, because the score is what raises the alarm. Listening
     * throughout: that is what makes the silence mean something. */
    const uint64_t cold = last + win + 1000000ull;
    prv_listen(&s, win + 1000000ull);
    prv_evaluate(&s, cold, &v);
    CHECK_EQ(v.n_devices, 0);
    CHECK_EQ(v.n_flipper, 0);
    CHECK_EQ(v.worst_kind, PRV_KIND_NONE);
    CHECK_EQ(v.band, PRV_BAND_QUIET);
    {
        prv_device_t d;
        CHECK(!prv_device_at_now(&s, 0, cold, &d), "and the list is empty");
    }

    /* The general form, swept across the whole life of the sighting: at no
     * instant may the count claim hardware the list cannot show. */
    for (uint64_t t = last; t <= last + PRV_STALE_US * 2ull; t += 500000ull) {
        prv_evaluate(&s, t, &v);
        unsigned rows = 0;
        prv_device_t d;
        while (prv_device_at_now(&s, rows, t, &d)) {
            rows++;
        }
        CHECK(rows == v.n_devices,
              "count %u == list %u at t+%llus", v.n_devices, rows,
              (unsigned long long)((t - last) / 1000000ull));
    }
}

/* HOW LONG SILENCE HAS TO LAST BEFORE IT MEANS SOMETHING.
 *
 * A flat thirty seconds was the answer to the wrong question. It is the right
 * patience for the quietest thing this engine can see, and it was being spent
 * on a Flipper that had been advertising twice a second - so switching one off
 * left the screen claiming it for half a minute. Reported as "it took some time
 * to remove the Flipper Zero after I closed it".
 *
 * Silence is only evidence in proportion to how talkative the thing was. */
static void test_rival_expiry_follows_cadence(void)
{
    banner("rival: a chatty device is dropped sooner than a quiet one");

    static const uint8_t fz[] = {
        0x02, 0x01, 0x06,
        0x03, 0x02, 0x82, 0x30, /* Flipper, UUID 0x3082 */
    };
    const uint8_t addr[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };

    /* THE CHATTY ONE: heard twice a second for a minute. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        for (int i = 0; i < 120; i++) {
            /* Listening throughout, which is what the wall clock in these
             * fixtures is standing in for. Staleness is measured on the
             * listening clock now, so a test that does not advance it is
             * modelling a receiver with its ears shut. */
            prv_listen(&s, 500000ull);
            prv_observe_ble_adv(&s, addr, "R3ghon", fz, (uint8_t)sizeof(fz), -57,
                                T0 + (uint64_t)i * 500000ull);
        }
        const uint64_t last = T0 + 119ull * 500000ull;

        prv_evaluate(&s, last, &v);
        CHECK_EQ(v.n_devices, 1);

        /* Five seconds of silence from something heard twice a second is
         * eight missed advertisements over. It is gone - but only because we
         * were still listening through those five seconds. */
        prv_listen(&s, 6000000ull);
        prv_evaluate(&s, last + 6000000ull, &v);
        CHECK_EQ(v.n_devices, 0);
        prv_device_t d;
        CHECK(!prv_device_at_now(&s, 0, last + 6000000ull, &d),
              "and the list agrees");

        /* But not so twitchy that a single missed advert drops it. Re-heard,
         * so the clocks line up again. */
        prv_observe_ble_adv(&s, addr, "R3ghon", fz, (uint8_t)sizeof(fz), -57,
                            last + 6500000ull);
        prv_listen(&s, 2000000ull);
        prv_evaluate(&s, last + 8500000ull, &v);
        CHECK_EQ(v.n_devices, 1);
    }

    /* THE QUIET ONE: a beacon heard once every ten seconds. Dropping this at
     * five seconds would make it flicker in and out of the list forever, so it
     * keeps the full ceiling. This is the case the flat constant was for, and
     * it must not regress. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        const uint8_t bssid[6] = { 0xDE, 0xAD, 0xBE, 0xEF, 0xDE, 0xAD };
        for (int i = 0; i < 6; i++) {
            prv_observe_beacon(&s, bssid, NULL, 0, true, -70,
                               T0 + (uint64_t)i * 10000000ull);
        }
        const uint64_t last = T0 + 50000000ull;

        /* A beacon is the Wi-Fi receiver's to have heard, so it is that
         * receiver's listening that ages it. */
        prv_listen_wifi(&s, 1u << 6, 12000000ull);
        prv_evaluate(&s, last + 12000000ull, &v);
        CHECK_EQ(v.n_devices, 1);
        CHECK_EQ(v.n_pwnagotchi, 1);
        CHECK(prv_expiry_us(&s.dev[0]) == PRV_STALE_US,
              "a ten-second cadence keeps the full window");

        /* And it does eventually go. */
        prv_listen_wifi(&s, 1u << 6, PRV_STALE_US + 1000000ull);
        prv_evaluate(&s, last + PRV_STALE_US + 1000000ull, &v);
        CHECK_EQ(v.n_devices, 0);
    }

    /* Too few sightings to measure a cadence at all: the patient ceiling, not
     * the twitchy floor. The less it knows, the longer it waits. */
    {
        prv_state_t s;
        prv_reset(&s);
        prv_observe_ble_adv(&s, addr, NULL, fz, (uint8_t)sizeof(fz), -60, T0);
        CHECK(prv_expiry_us(&s.dev[0]) == PRV_STALE_US,
              "one sighting is not a cadence");
        prv_observe_ble_adv(&s, addr, NULL, fz, (uint8_t)sizeof(fz), -60,
                            T0 + 100000ull);
        CHECK(prv_expiry_us(&s.dev[0]) == PRV_STALE_US,
              "and neither is two");
    }

    /* The window is bounded at both ends, whatever the cadence. */
    {
        prv_state_t s;
        prv_reset(&s);
        /* Absurdly fast: 1 ms apart. The floor must hold. */
        for (int i = 0; i < 50; i++) {
            prv_observe_ble_adv(&s, addr, NULL, fz, (uint8_t)sizeof(fz), -60,
                                T0 + (uint64_t)i * 1000ull);
        }
        const uint64_t w = prv_expiry_us(&s.dev[0]);
        CHECK(w >= PRV_STALE_MIN_US, "never twitchier than the floor");
        CHECK(w <= PRV_STALE_US, "never more patient than the ceiling");
    }

    /* AND THE INVARIANT THAT MATTERS, re-asserted against the new rule: the
     * count and the list agree at every instant, whatever window applies. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        for (int i = 0; i < 60; i++) {
            prv_observe_ble_adv(&s, addr, "R3ghon", fz, (uint8_t)sizeof(fz), -57,
                                T0 + (uint64_t)i * 400000ull);
        }
        const uint64_t last = T0 + 59ull * 400000ull;
        for (uint64_t t = last; t <= last + 40000000ull; t += 500000ull) {
            prv_evaluate(&s, t, &v);
            unsigned rows = 0;
            prv_device_t d;
            while (prv_device_at_now(&s, rows, t, &d)) {
                rows++;
            }
            CHECK(rows == v.n_devices, "count %u == list %u at t+%llums",
                  v.n_devices, rows,
                  (unsigned long long)((t - last) / 1000ull));
        }
    }
}

/* THE SPAM THE DIVERSITY TEST CANNOT SEE.
 *
 * Several of the common tools do not cycle payloads at all: they pick the one
 * dialog that is most annoying on the target and repeat it as fast as the
 * radio allows. One model code, hundreds of advertisements. Diversity counts
 * one, and the raw-rate note only fires above sixty a second, so a steady
 * twenty-a-second single-payload flood produced NO finding whatsoever. That is
 * the gap this covers, and it was reported from the room rather than found
 * here - the tests below are what stops it coming back. */
static void test_rival_single_payload_spam(void)
{
    banner("rival: one payload from a hundred addresses is still spam");
    uint8_t alen = 0;
    uint8_t addr[6] = { 0x02, 0, 0, 0, 0, 0 };

    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        /* ONE model code throughout - and a fresh address each time, which is
         * what these tools do so a phone cannot dismiss them permanently. */
        for (int i = 0; i < 40; i++) {
            addr[4] = (uint8_t)(i >> 8);
            addr[5] = (uint8_t)i;
            const uint8_t *a = apple_pair(0x0B, &alen);
            prv_observe_ble_adv(&s, addr, NULL, a, alen, -45,
                                T0 + (uint64_t)i * 50000ull);
        }
        prv_evaluate(&s, T0 + 2000000ull, &v);
        CHECK(v.pair_models < PRV_SPAM_MODELS,
              "diversity alone sees nothing (%u models)", v.pair_models);
        CHECK(v.peak_new_per_s < 60u, "and the raw-rate note does not fire (%u/s)",
              v.peak_new_per_s);
        CHECK(v.pair_addrs >= PRV_SPAM_ADDRS,
              "but the addresses churn (%u)", v.pair_addrs);
        CHECK(v.notes & PRV_NOTE_PAIR_SPAM, "so it IS named as spam");
        CHECK_EQ(v.band, PRV_BAND_ACTIVE);
    }

    /* THE ROOM THAT MUST STAY QUIET, again - because a new family is a new way
     * to be wrong. Real accessories advertise one model each AND keep their
     * address, so neither half of the test may fire. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        for (int i = 0; i < 120; i++) {
            const uint8_t which = (uint8_t)(i % 4);
            addr[4] = 0;
            addr[5] = which;                     /* four stable accessories */
            const uint8_t *a = apple_pair((uint8_t)(0x30 + which), &alen);
            prv_observe_ble_adv(&s, addr, NULL, a, alen, -55,
                                T0 + (uint64_t)i * 30000ull);
        }
        prv_evaluate(&s, T0 + 3000000ull, &v);
        CHECK(v.pair_advs >= PRV_SPAM_ADVS, "plenty of advertisements (%u)",
              v.pair_advs);
        CHECK(v.pair_addrs < PRV_SPAM_ADDRS,
              "from four addresses, not forty (%u)", v.pair_addrs);
        CHECK((v.notes & PRV_NOTE_PAIR_SPAM) == 0, "so it is NOT called spam");
        CHECK(v.band < PRV_BAND_ACTIVE, "and does not alarm");
    }

    /* A spammer that stops must stop being reported: the addresses expire on
     * their own stamps, the same way the models do. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        for (int i = 0; i < 40; i++) {
            addr[4] = (uint8_t)(i >> 8);
            addr[5] = (uint8_t)i;
            const uint8_t *a = apple_pair(0x0B, &alen);
            prv_observe_ble_adv(&s, addr, NULL, a, alen, -45,
                                T0 + (uint64_t)i * 50000ull);
        }
        prv_evaluate(&s, T0 + 2000000ull, &v);
        CHECK(v.notes & PRV_NOTE_PAIR_SPAM, "spam while it is running");
        prv_evaluate(&s, T0 + 60000000ull, &v);
        CHECK(v.pair_addrs == 0, "addresses expire out of the window");
        CHECK((v.notes & PRV_NOTE_PAIR_SPAM) == 0,
              "and it stops being called spam once it stops");
    }
}

/* THE FAMILIES THAT WERE NOT BEING PARSED AT ALL.
 *
 * Samsung's EasySetup advertisement is what the Android-facing tools reach
 * for, and this engine could not see it: not scored low, not seen. Microsoft's
 * is the opposite problem - company 0x0006 alone is every Microsoft-adjacent
 * device announcing something unrelated, so it had to be narrowed to the Swift
 * Pair beacon ID or ordinary traffic would inflate the diversity count. */
static void test_rival_spam_families(void)
{
    banner("rival: Samsung counts, and Microsoft only when it is Swift Pair");
    uint8_t addr[6] = { 0x02, 0, 0, 0, 0, 0 };

    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        /* The earbuds popup as it is on the air: len, 0xFF, 75 00, ten
         * fixed bytes, then the three model bytes with a fixed 01 between
         * the second and third. (This used to build 75 00 42 00 XX and call
         * the XX the model - a layout nothing sends.) */
        uint8_t sam[28] = { 0x1B, 0xFF, 0x75, 0x00, 0x42, 0x09, 0x81, 0x02, 0x14,
                            0x15, 0x03, 0x21, 0x01, 0x09, 0xEE, 0x7A, 0x01, 0x0C,
                            0x06, 0x3C, 0x94, 0x8E, 0x00, 0x00, 0x00, 0x00, 0xC7,
                            0x00 };
        for (int i = 0; i < 40; i++) {
            addr[5] = (uint8_t)i;
            sam[17] = (uint8_t)(0x50 + (i % 10)); /* the model's last byte */
            prv_observe_ble_adv(&s, addr, NULL, sam, 28, -45,
                                T0 + (uint64_t)i * 50000ull);
        }
        prv_evaluate(&s, T0 + 2000000ull, &v);
        CHECK(v.pair_advs > 0, "Samsung EasySetup is parsed at all (%u)",
              v.pair_advs);
        CHECK(v.notes & PRV_NOTE_PAIR_SPAM, "and Samsung spam is named");
    }

    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        /* Company 0x0006 with beacon ID 0x03 - genuine Swift Pair. */
        uint8_t ms[11] = { 0x02, 0x01, 0x06, 0x07, 0xFF, 0x06, 0x00, 0x03, 0x00, 0x00, 0x00 };
        for (int i = 0; i < 40; i++) {
            addr[5] = (uint8_t)i;
            ms[10] = (uint8_t)(0x60 + (i % 10));
            prv_observe_ble_adv(&s, addr, NULL, ms, 11, -45,
                                T0 + (uint64_t)i * 50000ull);
        }
        prv_evaluate(&s, T0 + 2000000ull, &v);
        CHECK(v.notes & PRV_NOTE_PAIR_SPAM, "Swift Pair spam is named");
    }

    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        /* Company 0x0006 with a DIFFERENT beacon ID: ordinary Microsoft
         * traffic, from stable addresses. Must not be counted as a pairing
         * popup at all - this is the false positive the narrowing prevents. */
        uint8_t ms[11] = { 0x02, 0x01, 0x06, 0x07, 0xFF, 0x06, 0x00, 0x01, 0x00, 0x00, 0x00 };
        for (int i = 0; i < 40; i++) {
            addr[5] = (uint8_t)(i % 3);
            ms[10] = (uint8_t)(0x60 + (i % 10));
            prv_observe_ble_adv(&s, addr, NULL, ms, 11, -45,
                                T0 + (uint64_t)i * 50000ull);
        }
        prv_evaluate(&s, T0 + 2000000ull, &v);
        CHECK(v.pair_advs == 0, "non-Swift-Pair Microsoft data is not a popup");
        CHECK((v.notes & PRV_NOTE_PAIR_SPAM) == 0, "and is not called spam");
    }
}

/* A RENAMED PINEAPPLE IS STILL A PINEAPPLE.
 *
 * Detection was a match on the word "pineapple" in the network name, which
 * survives exactly as long as it takes somebody to change it - and changing it
 * is step one of using the thing. The OUI is what the vendor shipped. */
static void test_rival_pineapple(void)
{
    banner("rival: the rogue-AP appliance, by name and by OUI");

    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        const uint8_t bssid[6] = { 0x00, 0x13, 0x37, 0x11, 0x22, 0x33 };
        /* A name that gives nothing away - "Guest WiFi" is the whole point. */
        for (int i = 0; i < 6; i++) {
            prv_observe_beacon(&s, bssid, "Guest WiFi", 10, false, -50,
                               T0 + (uint64_t)i * 300000ull);
        }
        prv_evaluate(&s, T0 + 2000000ull, &v);
        CHECK_EQ(v.worst_kind, PRV_KIND_PINEAPPLE);
        CHECK(v.n_wifi_tools >= 1, "counted as a Wi-Fi tool");
        CHECK(v.score <= PRV_CAP_PRESENCE_ONLY,
              "and still capped: owning one is not an offence (%u)", v.score);
    }

    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        /* The default management network, on a vendor-neutral address. */
        const uint8_t bssid[6] = { 0xAA, 0xBB, 0xCC, 0x01, 0x02, 0x03 };
        for (int i = 0; i < 6; i++) {
            prv_observe_beacon(&s, bssid, "MK7_1A2B", 8, false, -60,
                               T0 + (uint64_t)i * 300000ull);
        }
        prv_evaluate(&s, T0 + 2000000ull, &v);
        CHECK_EQ(v.worst_kind, PRV_KIND_PINEAPPLE);
    }

    {
        /* And the ordinary network that must not be swept up. */
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        const uint8_t bssid[6] = { 0x3C, 0x37, 0x86, 0x01, 0x02, 0x03 };
        for (int i = 0; i < 6; i++) {
            prv_observe_beacon(&s, bssid, "Sunshine 12", 11, false, -50,
                               T0 + (uint64_t)i * 300000ull);
        }
        prv_evaluate(&s, T0 + 2000000ull, &v);
        CHECK_EQ(v.n_wifi_tools, 0);
        CHECK_EQ(v.band, PRV_BAND_QUIET);
    }

    CHECK(prv_is_hak5_oui((const uint8_t[]){ 0x00, 0x13, 0x37, 0, 0, 0 }),
          "the OUI itself");
    CHECK(!prv_is_hak5_oui((const uint8_t[]){ 0x00, 0x13, 0x38, 0, 0, 0 }),
          "and only that OUI");
}

/* ONE FLIPPER RUNNING SPAM IS ONE FLIPPER.
 *
 * A Flipper broadcasting pairing spam uses a fresh random address AND a fresh
 * junk-suffixed name for every advertisement. A table keyed on address showed
 * twenty-four Flippers in a room containing one - the same mistake as counting
 * rows instead of devices, one layer down. */
static void test_rival_address_rotation_is_one_device(void)
{
    banner("rival: a device that rotates its address is still one device");
    prv_state_t s;
    prv_verdict_t v;
    prv_reset(&s);

    uint8_t addr[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x00 };
    uint8_t adv[16] = { 0x02, 0x01, 0x06, 0x03, 0x02, 0x82, 0x30, 0x00 };

    /* The steady advertisement: one address, its real name, seen often. */
    static const uint8_t REAL[6] = { 0x88, 0x27, 0x90, 0x26, 0xe1, 0x80 };
    for (int i = 0; i < 30; i++) {
        prv_observe_ble_adv(&s, REAL, "R3ghon", adv, 7, -52,
                            T0 + (uint64_t)i * 100000ull);
    }
    /* The spam: twenty-four rotating addresses, each seen once, each carrying
     * a name with unprintable junk appended. */
    for (int i = 0; i < 24; i++) {
        addr[5] = (uint8_t)(0x40 + i);
        char junk[16];
        snprintf(junk, sizeof(junk), "Flipper %c%c", (char)0x01, (char)(0x80 + i));
        prv_observe_ble_adv(&s, addr, junk, adv, 7, -54,
                            T0 + 3000000ull + (uint64_t)i * 20000ull);
    }
    prv_evaluate(&s, T0 + 5000000ull, &v);

    CHECK_EQ(v.n_flipper, 1);
    CHECK_EQ(v.n_devices, 1);
    CHECK(v.n_addresses >= 20, "but the addresses are counted (%u)",
          v.n_addresses);
    /* The steadiest address supplies the name, so the real one survives the
     * flood of spoofed ones. */
    CHECK(strcmp(v.worst_name, "R3ghon") == 0,
          "the steady name wins (got \"%s\")", v.worst_name);

    prv_device_t d;
    CHECK(prv_device_at(&s, 0, &d), "one entry in the list");
    CHECK_EQ(d.kind, PRV_KIND_FLIPPER);
    CHECK(d.addresses >= 20, "carrying the address count (%u)", d.addresses);
    CHECK(!prv_device_at(&s, 1, &d), "and nothing after it");

    /* Names are sanitised: no unprintable byte reaches a label. */
    for (const char *c = d.name; *c; c++) {
        CHECK((unsigned char)*c >= 0x20 && (unsigned char)*c < 0x7F,
              "name is printable");
    }
}




/* A steady attack must produce a steady reading. The first window
 * implementation reset its counters every four seconds, so continuous spam
 * made the verdict fall out of IN USE and climb back in over and over while
 * nothing in the room had changed. */
static void test_rival_steady_spam_reads_steady(void)
{
    banner("rival: continuous spam does not make the verdict oscillate");
    prv_state_t s;
    prv_reset(&s);
    uint8_t alen = 0;
    uint8_t addr[6] = { 0x02, 0, 0, 0, 0, 0 };

    /* Twenty seconds of unbroken spam - five times the window - sampled every
     * half second throughout. Every sample after the first second must agree. */
    unsigned samples = 0, active = 0;
    for (int i = 0; i < 400; i++) {
        const uint64_t t = T0 + (uint64_t)i * 50000ull; /* 20 adverts a second */
        addr[5] = (uint8_t)i;
        addr[4] = (uint8_t)(i >> 8);
        const uint8_t *a = apple_pair((uint8_t)(0x01 + (i % 14)), &alen);
        prv_observe_ble_adv(&s, addr, NULL, a, alen, -45, t);

        if (i > 20 && (i % 10) == 0) {
            prv_verdict_t v;
            prv_evaluate(&s, t, &v);
            samples++;
            if (v.band == PRV_BAND_ACTIVE) {
                active++;
            }
        }
    }
    CHECK(samples > 20, "plenty of samples (%u)", samples);
    CHECK_EQ(active, samples); /* every single one, not most of them */
}

/* THE MARAUDER SITTING THERE AS A ROGUE ACCESS POINT.
 *
 * A Marauder doing a deauthentication flood is Watch's problem, and doing
 * beacon spam is Mirage's. Standing up an evil portal it was invisible: it
 * looked like any other network, because nothing here read the one part of the
 * frame that gives it away - the radio's own address.
 *
 * Nearly every cheap Wi-Fi attack tool is an ESP32, and no manufactured router
 * carries an Espressif OUI. */
static void test_rival_devboard_access_points(void)
{
    banner("rival: a dev board running an access point is not a router");

    /* 24:0A:C4 - Espressif. This is an ESP32 beaconing. */
    const uint8_t esp[6] = { 0x24, 0x0A, 0xC4, 0x11, 0x22, 0x33 };
    /* 00:1D:7E - Cisco-Linksys. A real router. */
    const uint8_t real[6] = { 0x00, 0x1D, 0x7E, 0x44, 0x55, 0x66 };

    CHECK(prv_is_devboard_oui(esp), "an Espressif prefix is recognised");
    CHECK(!prv_is_devboard_oui(real), "a router vendor's is not");
    CHECK(!prv_is_devboard_oui(NULL), "and NULL is survivable");

    /* A LOCALLY-ADMINISTERED address is not a manufacturer assignment at all,
     * so an OUI table says nothing about it. Every one of these tools can set
     * one, and matching anyway would produce confident nonsense. */
    const uint8_t laa[6] = { 0x26, 0x0A, 0xC4, 0x11, 0x22, 0x33 };
    CHECK(!prv_is_devboard_oui(laa), "a locally-administered address is refused");

    /* AN ENCRYPTED dev-board network is a smart plug, a sensor, a hobby
     * project. Worth noting, and no more - this is the false positive that
     * would otherwise be somebody's furniture. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        for (int i = 0; i < 20; i++) {
            prv_observe_beacon_ex(&s, esp, "MyPlug", 6, false, false, -50,
                                  T0 + (uint64_t)i * 100000ull);
        }
        prv_evaluate(&s, T0 + 2000000ull, &v);
        CHECK_EQ(v.n_devices, 1);
        CHECK(v.worst_kind == PRV_KIND_DEV_BOARD,
              "a closed dev-board network is just a dev board");
        CHECK(v.score <= PRV_CAP_PRESENCE_ONLY,
              "and presence alone stays capped (%u)", (unsigned)v.score);
    }

    /* AN OPEN one is the shape a captive portal needs and a finished smart
     * plug does not. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        for (int i = 0; i < 20; i++) {
            prv_observe_beacon_ex(&s, esp, "Free WiFi", 9, false, true, -50,
                                  T0 + (uint64_t)i * 100000ull);
        }
        prv_evaluate(&s, T0 + 2000000ull, &v);
        CHECK(v.worst_kind == PRV_KIND_ROGUE_AP,
              "an open dev-board network is a portal's shape");
        CHECK(v.score > 0, "and it is reported");
        CHECK(v.score <= PRV_CAP_PRESENCE_ONLY,
              "still capped - a shape is not a confession (%u)",
              (unsigned)v.score);
    }

    /* A REAL ROUTER, open or not, is not this engine's business. An open
     * guest network is a configuration finding for Census, and if Rival
     * reported every cafe hotspot as attack hardware nobody would use it. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        for (int i = 0; i < 20; i++) {
            prv_observe_beacon_ex(&s, real, "Cafe Guest", 10, false, true, -50,
                                  T0 + (uint64_t)i * 100000ull);
        }
        prv_evaluate(&s, T0 + 2000000ull, &v);
        CHECK_EQ(v.n_devices, 0);
        CHECK(v.band == PRV_BAND_QUIET, "an open cafe hotspot is not a finding");
    }

    /* A board that ANNOUNCES itself keeps the more specific classification -
     * the OUI test must not overwrite a name that already said more. */
    {
        prv_state_t s; prv_verdict_t v;
        prv_reset(&s);
        for (int i = 0; i < 20; i++) {
            prv_observe_beacon_ex(&s, esp, "pwned", 5, false, true, -50,
                                  T0 + (uint64_t)i * 100000ull);
        }
        prv_evaluate(&s, T0 + 2000000ull, &v);
        CHECK(v.worst_kind == PRV_KIND_DEAUTHER,
              "a board that names the attack keeps that name (got %s)",
              prv_kind_name(v.worst_kind));
    }
}

/* THE MODULE THAT HAS BEEN RENAMED.
 *
 * Every BLE serial bridge in the skimmer literature ships with a factory name,
 * and changing it is a single AT command - so a name list catches the careless
 * and nobody else. The GATT profile is what the module IS, and changing that
 * means reflashing it. */
static void test_rival_serial_bridge_by_profile(void)
{
    banner("rival: a serial bridge is caught by its profile, not its name");

    const uint8_t addr[6] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66 };

    /* Advertising FFE0 - the transparent-UART service - under a name that
     * gives nothing away. */
    static const uint8_t ffe0[] = {
        0x02, 0x01, 0x06,
        0x03, 0x03, 0xE0, 0xFF,             /* complete 16-bit UUID: FFE0 */
        0x05, 0x09, 'P', 'u', 'm', 'p',     /* an innocuous name          */
    };
    prv_state_t s; prv_verdict_t v;
    prv_reset(&s);
    for (int i = 0; i < 20; i++) {
        prv_observe_ble_adv(&s, addr, "Pump", ffe0, (uint8_t)sizeof(ffe0), -55,
                            T0 + (uint64_t)i * 100000ull);
    }
    prv_evaluate(&s, T0 + 2000000ull, &v);
    CHECK_EQ(v.n_devices, 1);
    CHECK(v.worst_kind == PRV_KIND_SERIAL_BRIDGE,
          "the profile gives it away despite the name (got %s)",
          prv_kind_name(v.worst_kind));

    /* FFF0 IS NOT ONE. It was matched as "the other clone family"; the
     * Bluetooth SIG has allocated it to a door-credential standard, and it
     * is what a great many lamps and toys advertise. */
    static const uint8_t fff0[] = {
        0x02, 0x01, 0x06,
        0x03, 0x03, 0xF0, 0xFF,
    };
    prv_state_t s2;
    prv_reset(&s2);
    for (int i = 0; i < 20; i++) {
        prv_observe_ble_adv(&s2, addr, NULL, fff0, (uint8_t)sizeof(fff0), -55,
                            T0 + (uint64_t)i * 100000ull);
    }
    prv_evaluate(&s2, T0 + 2000000ull, &v);
    CHECK_EQ(v.n_devices, 0);
    CHECK(v.worst_kind != PRV_KIND_SERIAL_BRIDGE,
          "a badge reader is not a serial bridge (got %s)",
          prv_kind_name(v.worst_kind));
    prv_evaluate(&s, T0 + 2000000ull, &v);

    /* AND IT IS STILL ONLY A SERIAL BRIDGE. The identical module is inside
     * scoreboards, door locks and a thousand hobby projects - calling it a
     * skimmer on this evidence would be inventing intent, and at a fuel pump
     * that is the difference between a warning and an accusation. */
    CHECK(v.score <= PRV_CAP_PRESENCE_ONLY,
          "presence stays capped (%u)", (unsigned)v.score);

    /* An ordinary BLE device with neither the name nor the profile is not
     * swept up. */
    static const uint8_t plain[] = {
        0x02, 0x01, 0x06,
        0x03, 0x03, 0x0D, 0x18,             /* heart rate service         */
    };
    prv_state_t s3;
    prv_reset(&s3);
    for (int i = 0; i < 20; i++) {
        prv_observe_ble_adv(&s3, addr, "Band", plain, (uint8_t)sizeof(plain),
                            -55, T0 + (uint64_t)i * 100000ull);
    }
    prv_evaluate(&s3, T0 + 2000000ull, &v);
    CHECK_EQ(v.n_devices, 0);
}

/* THE CABLE WITH A RADIO IN IT. */
static void test_rival_implant(void)
{
    banner("rival: an O.MG cable is named by its network, not by an address");

    /* DE:4F:22 was "the documented O.MG indicator". It is the address ANY
     * ESP8266 numbered DC:4F:22 gives its access point. */
    const uint8_t softap[6] = { 0xDE, 0x4F, 0x22, 0xAA, 0xBB, 0xCC };
    const uint8_t esp[6]    = { 0xDC, 0x4F, 0x22, 0xAA, 0xBB, 0xCC };
    const uint8_t phone[6]  = { 0xDE, 0x4F, 0x23, 0xAA, 0xBB, 0xCC };
    const uint8_t group[6]  = { 0xDF, 0x4F, 0x22, 0xAA, 0xBB, 0xCC };

    CHECK(!prv_is_devboard_oui(softap),
          "the dev-board test still refuses a made-up address");
    CHECK(prv_is_devboard_oui(esp), "and still accepts the real assignment");
    CHECK(prv_is_devboard_softap(softap),
          "the access-point form of an Espressif prefix is recognised");
    CHECK(!prv_is_devboard_softap(esp),
          "the universal form is the other test's business");
    CHECK(!prv_is_devboard_softap(phone),
          "a random address one prefix along is not");
    CHECK(!prv_is_devboard_softap(group), "nor a group address");
    CHECK(!prv_is_devboard_softap(NULL), "NULL is survivable");

    CHECK(prv_is_omg_ssid("O.MG", 4), "the maker's own network name");
    CHECK(!prv_is_omg_ssid("O.MG-guest", 10), "the whole name, not a prefix");
    CHECK(!prv_is_omg_ssid("o.mg", 4), "as written");
    CHECK(!prv_is_omg_ssid("O.M", 3), "not a shorter one");
    CHECK(!prv_is_omg_ssid(NULL, 4), "NULL is survivable");

    prv_state_t s; prv_verdict_t v;

    /* THE ACCUSATION THAT WAS. A smart switch waiting to be set up, on that
     * address, with a password: a dev board. Never an implant. */
    prv_reset(&s);
    for (int i = 0; i < 20; i++) {
        prv_observe_beacon_ex(&s, softap, "iPhone", 6, false, false, -40,
                              T0 + (uint64_t)i * 100000ull);
    }
    prv_evaluate(&s, T0 + 2000000ull, &v);
    CHECK_EQ(v.n_devices, 1);
    CHECK(v.worst_kind == PRV_KIND_DEV_BOARD,
          "an ESP8266 access point is a dev board (got %s)",
          prv_kind_name(v.worst_kind));

    /* Open, it is what an evil portal looks like - which the ESP8266 could
     * never be called before, because its address was refused. */
    prv_reset(&s);
    for (int i = 0; i < 20; i++) {
        prv_observe_beacon_ex(&s, softap, "Free WiFi", 9, false, true, -40,
                              T0 + (uint64_t)i * 100000ull);
    }
    prv_evaluate(&s, T0 + 2000000ull, &v);
    CHECK(v.worst_kind == PRV_KIND_ROGUE_AP,
          "open on an ESP8266 is a rogue AP (got %s)",
          prv_kind_name(v.worst_kind));

    /* The cable, on any address at all. */
    prv_reset(&s);
    for (int i = 0; i < 20; i++) {
        prv_observe_beacon_ex(&s, phone, "O.MG", 4, false, false, -40,
                              T0 + (uint64_t)i * 100000ull);
    }
    prv_evaluate(&s, T0 + 2000000ull, &v);
    CHECK_EQ(v.n_devices, 1);
    CHECK(v.worst_kind == PRV_KIND_IMPLANT,
          "an implant by its network name (got %s)",
          prv_kind_name(v.worst_kind));
    /* Still capped at presence. A name is one anybody could have typed, so
     * this is a strong hint and not an identification. */
    CHECK(v.score <= PRV_CAP_PRESENCE_ONLY, "presence stays capped (%u)",
          (unsigned)v.score);

    /* And on the board it is built on, the name still wins over the board. */
    prv_reset(&s);
    for (int i = 0; i < 20; i++) {
        prv_observe_beacon_ex(&s, softap, "O.MG", 4, false, true, -40,
                              T0 + (uint64_t)i * 100000ull);
    }
    prv_evaluate(&s, T0 + 2000000ull, &v);
    CHECK(v.worst_kind == PRV_KIND_IMPLANT, "the more specific claim wins");

    /* A phone's hotspot on a random address is nothing. */
    prv_reset(&s);
    for (int i = 0; i < 20; i++) {
        prv_observe_beacon_ex(&s, phone, "iPhone", 6, false, false, -40,
                              T0 + (uint64_t)i * 100000ull);
    }
    prv_evaluate(&s, T0 + 2000000ull, &v);
    CHECK_EQ(v.n_devices, 0);
}

/* THE CODE IS READ WHERE IT IS. The diversity test counts distinct pairing
 * codes; until 2026-12-03 the Apple branch read the byte after the length,
 * which is a constant, so thirty different spammed actions counted as one. */
static unsigned pair_models_of(const uint8_t *adv, uint8_t len, uint8_t vary_at,
                               unsigned n)
{
    prv_state_t s; prv_verdict_t v;
    prv_reset(&s);
    uint8_t buf[31];
    uint8_t a[6] = { 0x4A, 0x10, 0x20, 0x30, 0x40, 0x00 };
    for (unsigned i = 0; i < n; i++) {
        memcpy(buf, adv, len);
        if (vary_at < len) buf[vary_at] = (uint8_t)(0x21u + i);
        a[5] = (uint8_t)i;
        prv_observe_ble_adv(&s, a, NULL, buf, len, -45,
                            T0 + (uint64_t)i * 50000ull);
    }
    prv_evaluate(&s, T0 + (uint64_t)n * 50000ull, &v);
    return v.pair_models;
}

static void test_rival_pairing_code_is_read_where_it_is(void)
{
    banner("rival: the pairing code is the byte that varies, in each family");

    /* Nearby Action: type, length, flags, ACTION. */
    static const uint8_t na[8] = { 0x07, 0xFF, 0x4C, 0x00, 0x0F, 0x05, 0xC0, 0x00 };
    CHECK(pair_models_of(na, 8, 7, 12) >= 10u,
          "twelve actions are twelve codes (%u)", pair_models_of(na, 8, 7, 12));
    CHECK_EQ(pair_models_of(na, 8, 6, 12), 1u); /* twelve flag bytes: one action */

    /* Proximity Pairing: type, length, prefix, MODEL (two bytes). */
    static const uint8_t pp[10] = { 0x09, 0xFF, 0x4C, 0x00, 0x07, 0x19, 0x01,
                                    0x0E, 0x20, 0x2B };
    CHECK(pair_models_of(pp, 10, 7, 12) >= 10u, "the model's low byte counts");
    CHECK(pair_models_of(pp, 10, 8, 12) >= 10u, "and its high byte");
    CHECK_EQ(pair_models_of(pp, 10, 6, 12), 1u); /* the prefix is not the model */

    /* Apple chains messages: a Nearby Info first, the action after it. */
    static const uint8_t chain[13] = { 0x0C, 0xFF, 0x4C, 0x00,
                                       0x10, 0x03, 0x01, 0x18, 0x04,
                                       0x0F, 0x05, 0xC0, 0x00 };
    CHECK(pair_models_of(chain, 13, 12, 12) >= 10u,
          "found behind another message");

    /* A Nearby Info on its own - every iPhone in the room - is no code. */
    static const uint8_t info[9] = { 0x08, 0xFF, 0x4C, 0x00,
                                     0x10, 0x05, 0x01, 0x18, 0x04 };
    CHECK_EQ(pair_models_of(info, 9, 8, 12), 0u);

    /* Cut short, in every place it can be: nothing is read past the end. */
    for (uint8_t cut_at = 1; cut_at <= 13; cut_at++) {
        (void)pair_models_of(chain, cut_at, 99, 2);
        (void)pair_models_of(pp, (uint8_t)(cut_at > 10 ? 10 : cut_at), 99, 2);
    }
    static const uint8_t liar[8] = { 0x07, 0xFF, 0x4C, 0x00, 0x10, 0xFF, 0x0F, 0x05 };
    CHECK_EQ(pair_models_of(liar, 8, 99, 4), 0u); /* a length that runs off the end */

    /* Fast Pair: exactly the three-byte model, under 0xFE2C. */
    static const uint8_t fp[7] = { 0x06, 0x16, 0x2C, 0xFE, 0x00, 0x11, 0x22 };
    CHECK(pair_models_of(fp, 7, 4, 12) >= 10u, "first model byte");
    CHECK(pair_models_of(fp, 7, 5, 12) >= 10u, "second");
    CHECK(pair_models_of(fp, 7, 6, 12) >= 10u, "third");

    /* Earbuds already paired send account data under the same UUID, four
     * times a second, for as long as they are worn. Not a request to pair. */
    static const uint8_t acct[13] = { 0x0C, 0x16, 0x2C, 0xFE, 0x00, 0x40,
                                      0x11, 0x22, 0x33, 0x44, 0x11, 0x55, 0x66 };
    CHECK_EQ(pair_models_of(acct, 13, 6, 12), 0u);
}

/* A FLIPPER WHOSE COLOUR WAS NEVER WRITTEN. The service UUID is 0x3080 OR the
 * shell colour; only 0x3081-0x3083 were matched. */
static void test_rival_flipper_of_no_colour(void)
{
    banner("rival: a Flipper with no shell colour on record is still a Flipper");
    static const uint8_t adv[] = {
        0x02, 0x01, 0x06,
        0x03, 0x02, 0x80, 0x30,                          /* UUID 0x3080 */
    };
    const uint8_t a[6] = { 0x80, 0xE1, 0x26, 0x01, 0x02, 0x03 };
    prv_state_t s; prv_verdict_t v;
    prv_reset(&s);
    for (int i = 0; i < 20; i++) {
        prv_observe_ble_adv(&s, a, NULL, adv, (uint8_t)sizeof(adv), -50,
                            T0 + (uint64_t)i * 100000ull);
    }
    prv_evaluate(&s, T0 + 2000000ull, &v);
    CHECK_EQ(v.n_devices, 1);
    CHECK(v.worst_kind == PRV_KIND_FLIPPER, "by its service (got %s)",
          prv_kind_name(v.worst_kind));

    /* 0x3084 and up are not colours anybody has shipped; not guessed at. */
    static const uint8_t other[] = {
        0x02, 0x01, 0x06,
        0x03, 0x02, 0x84, 0x30,
    };
    prv_reset(&s);
    for (int i = 0; i < 20; i++) {
        prv_observe_ble_adv(&s, a, NULL, other, (uint8_t)sizeof(other), -50,
                            T0 + (uint64_t)i * 100000ull);
    }
    prv_evaluate(&s, T0 + 2000000ull, &v);
    CHECK_EQ(v.n_devices, 0);
}

static void test_rival_payload_independent_spam(void)
{
    banner("rival: one radio wearing many addresses, whatever it advertises");

    /* THE ATTACK THE OTHER TWO TESTS CANNOT SEE.
     *
     * Measured on hardware: a name-rotation flood produced 244 distinct
     * addresses and "popup models / advs" of 0/0, because it carries no Apple
     * pairing payload at all. Both existing tests need one. This one reads no
     * payload: the attacker writes the address, the world writes the level. */
    prv_state_t s;
    prv_reset(&s);

    static const char *k_names[4] = { "MNTM-FW", "YAPYAPYAP", "Flipper", "hi" };
    uint64_t t = 1000000ull;
    for (unsigned i = 0; i < 30u; i++) {
        uint8_t a[6] = { 0x02, 0x00, 0x00, 0x00, (uint8_t)(i >> 8), (uint8_t)i };
        /* One radio: every advertisement lands within a couple of dB. */
        const int8_t rssi = (int8_t)(-52 + (int)(i % 3u));
        prv_observe_ble_adv(&s, a, k_names[i % 4u], 0, 0, rssi, t);
        t += 120000ull; /* ~8 a second */
    }

    prv_verdict_t v;
    prv_evaluate(&s, t, &v);

    CHECK(v.notes & PRV_NOTE_COHERENT, "a coherent address flood is seen");
    CHECK(v.families & PRV_FAM_ONE_RADIO, "and attributed to one radio");
    CHECK(v.families & PRV_FAM_ACTIVE, "which is something being DONE");
    CHECK(v.notes & PRV_NOTE_MANY_NAMES, "wearing several names");
    CHECK(v.cohere_addrs >= PRV_COHERE_ADDRS, "the count is reported");
    CHECK(v.score >= 74, "and it reaches the ACTIVE band");
    CHECK(v.band == PRV_BAND_ACTIVE, "explicitly");
}

static void test_rival_a_busy_room_is_not_a_spammer(void)
{
    banner("rival: many accessories at many distances is not one radio");

    /* THE NEGATIVE THIS EXISTS FOR. A cafe full of headphones, watches and
     * beacons also produces a lot of addresses - but they are at different
     * DISTANCES, so their levels are spread across tens of dB. Accusing that
     * room of running an attack is how an operator learns to ignore the
     * screen. */
    prv_state_t s;
    prv_reset(&s);

    uint64_t t = 1000000ull;
    for (unsigned i = 0; i < 30u; i++) {
        uint8_t a[6] = { 0x02, 0x00, 0x00, 0x00, (uint8_t)(i >> 8), (uint8_t)i };
        /* -30 down to -88: a real room, not one transmitter. */
        const int8_t rssi = (int8_t)(-30 - (int)(i * 2u));
        prv_observe_ble_adv(&s, a, "Headphones", 0, 0, rssi, t);
        t += 120000ull;
    }

    prv_verdict_t v;
    prv_evaluate(&s, t, &v);

    CHECK(!(v.notes & PRV_NOTE_COHERENT), "a spread of levels is not a flood");
    CHECK(!(v.families & PRV_FAM_ONE_RADIO), "and is not blamed on one radio");
    CHECK(v.cohere_addrs < PRV_COHERE_ADDRS, "the cluster never forms");
}

static void test_rival_one_address_repeating_is_not_a_flood(void)
{
    banner("rival: a chatty beacon is not a rotation flood");

    /* A single accessory advertising fast keeps ONE address. The test counts
     * DISTINCT addresses, so it must be unmoved however talkative it is. */
    prv_state_t s;
    prv_reset(&s);

    uint8_t a[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
    uint64_t t = 1000000ull;
    for (unsigned i = 0; i < 60u; i++) {
        prv_observe_ble_adv(&s, a, "Beacon", 0, 0, -52, t);
        t += 60000ull;
    }

    prv_verdict_t v;
    prv_evaluate(&s, t, &v);
    CHECK(!(v.notes & PRV_NOTE_COHERENT), "one address is not many");
    CHECK(v.cohere_addrs <= 1, "and counts as one");
}

static void test_rival_ios_flood_varies_nothing(void)
{
    banner("rival: an iOS flood varies neither payload nor address");

    /* MEASURED ON HARDWARE AND SCORED QUIET. Three action codes from one
     * address defeats both diversity tests; eighty-eight popup-triggering
     * advertisements in four seconds is the attack regardless. */
    prv_state_t s;
    prv_reset(&s);

    const uint8_t one[6] = { 0x7c, 0x33, 0xe0, 0x7e, 0xbc, 0x1f };
    uint64_t t = 1000000ull;
    for (unsigned i = 0; i < 90u; i++) {
        /* company 0x004C, type 0x0F (Nearby Action), three action codes */
        uint8_t adv[8] = { 0x07, 0xFF, 0x4C, 0x00, 0x0F, 0x05, 0xC0,
                           (uint8_t)(0x05 + (i % 3u)) };
        prv_observe_ble_adv(&s, one, "", adv, 8, -45, t);
        t += 45000ull; /* ~22 a second */
    }

    prv_verdict_t v;
    prv_evaluate(&s, t, &v);

    CHECK(v.pair_worst_addr >= PRV_SPAM_PAIR_RATE,
          "one address is doing all of it (%u)", (unsigned)v.pair_worst_addr);
    CHECK(v.pair_models < PRV_SPAM_MODELS, "payload diversity alone says no");
    CHECK(v.pair_addrs < PRV_SPAM_ADDRS, "address diversity alone says no");
    CHECK(v.notes & PRV_NOTE_PAIR_SPAM, "but the flood is still seen");
    CHECK(v.families & PRV_FAM_ACTIVE, "as something being DONE");
    CHECK(v.score >= 70, "and it reaches the ACTIVE band");
}

static void test_rival_an_accessory_burst_is_not_a_flood(void)
{
    banner("rival: a case being opened is not an attack");

    /* THE NEGATIVE. Real AirPods burst proximity-pairing when the case opens
     * and then STOP. The test is a sustained rate across the window, so a
     * short burst must not reach it. */
    prv_state_t s;
    prv_reset(&s);

    const uint8_t pods[6] = { 0x4c, 0x00, 0x11, 0x22, 0x33, 0x44 };
    uint64_t t = 1000000ull;
    for (unsigned i = 0; i < 12u; i++) {
        /* type 0x07, length 0x19, prefix 0x01, model 0x200E little-endian */
        uint8_t adv[10] = { 0x09, 0xFF, 0x4C, 0x00, 0x07, 0x19, 0x01, 0x0E,
                            0x20, 0x2B };
        prv_observe_ble_adv(&s, pods, "", adv, 10, -55, t);
        t += 50000ull;
    }
    t += 4000000ull; /* then silence, as a real case does */

    prv_verdict_t v;
    prv_evaluate(&s, t, &v);
    CHECK(!(v.notes & PRV_NOTE_PAIR_SPAM), "a short burst is not a flood");
}

/* THE SAME ERROR, ONE RADIO OVER. The fix below this one gave the engine a
 * listen clock, and Wi-Fi tools were then aged on it too - although the
 * Bluetooth observer running says nothing about which Wi-Fi channel the
 * other receiver is on. Replayed against that code: an open network on a
 * dev board, on channel 1, heard on every lap; another watch camps the radio
 * on channel 6, as watches do when there is an attack to look at; 25 seconds
 * later the dev board was "gone". Nobody had been to channel 1. */
#define ALL_CHANNELS 0x3FFEu /* 1..13 */
static void test_rival_a_channel_not_visited_is_not_silence(void)
{
    banner("rival: a Wi-Fi tool on a channel nobody visits has not gone quiet");
    static const uint8_t esp[6] = { 0x24, 0x6F, 0x28, 0x11, 0x22, 0x33 };
    prv_state_t s;
    prv_verdict_t v;
    prv_device_t d;
    uint64_t t = 1000000ull;

    /* One lap of the hop is 2.6 s; `laps` of them, hearing it or not. Both
     * receivers are on throughout. */
#define HOP(laps, heard, ch)                                                        \
    for (int lap_ = 0; lap_ < (laps); lap_++) {                                     \
        if (heard) {                                                                \
            prv_observe_beacon_on(&s, esp, "Free WiFi", 9, false, true, (ch), -50, t); \
        }                                                                           \
        for (int k_ = 0; k_ < 10; k_++) {                                           \
            t += 260000ull;                                                         \
            prv_listen(&s, 260000ull);                                              \
            prv_listen_wifi(&s, ALL_CHANNELS, 260000ull);                           \
        }                                                                           \
    }
    /* Camped on `on` for `secs`. The ledger answers in rows, so the channels
     * just left are still reported for up to four seconds: the worst case. */
#define CAMP(secs, on)                                                              \
    for (int q_ = 0; q_ < (secs) * 4; q_++) {                                       \
        t += 250000ull;                                                             \
        prv_listen(&s, 250000ull);                                                  \
        prv_listen_wifi(&s, q_ < 16 ? ALL_CHANNELS : (uint16_t)(1u << (on)), 250000ull); \
    }

    prv_reset(&s);
    HOP(12, true, 1);
    prv_evaluate(&s, t, &v);
    CHECK_EQ(v.n_wifi_tools, 1);
    CHECK(prv_expiry_us(&s.dev[0]) < PRV_STALE_US,
          "heard every lap, it would be dropped after %u s of silence",
          (unsigned)(prv_expiry_us(&s.dev[0]) / 1000000ull));

    /* The radio is taken to channel 6 for two minutes, and Rival is judged
     * four times a second throughout. */
    bool always = true;
    for (int q = 0; q < 480; q++) {
        t += 250000ull;
        prv_listen(&s, 250000ull);
        prv_listen_wifi(&s, q < 16 ? ALL_CHANNELS : (uint16_t)(1u << 6), 250000ull);
        prv_evaluate(&s, t, &v);
        always = always && v.n_wifi_tools == 1;
    }
    CHECK(always, "two minutes camped elsewhere: on the count throughout");
    CHECK(prv_device_at_now(&s, 0, t, &d) && d.kind == PRV_KIND_ROGUE_AP,
          "and still on the list");

    /* Back on the hop, and it really has gone: it is dropped on schedule. */
    HOP(3, false, 1);
    prv_evaluate(&s, t, &v);
    CHECK(v.n_wifi_tools == 1, "three laps without it is not yet long enough");
    HOP(12, false, 1);
    prv_evaluate(&s, t, &v);
    CHECK(v.n_wifi_tools == 0, "half a minute of visiting its channel and not hearing it is");
    CHECK(!prv_device_at_now(&s, 0, t, &d), "and the list agrees");

    /* Camped on ITS channel when it stops, there is nothing to excuse. */
    prv_reset(&s);
    HOP(12, true, 1);
    CAMP(40, 1);
    prv_evaluate(&s, t, &v);
    CHECK(v.n_wifi_tools == 0, "silence on the channel being listened to counts");

    /* It moved, as a portal following its target does. It is where it was
     * last heard, not where it was first heard. */
    prv_reset(&s);
    HOP(12, true, 1);
    HOP(12, true, 11);
    CAMP(60, 1);
    prv_evaluate(&s, t, &v);
    CHECK(v.n_wifi_tools == 1, "now on channel 11: a camp on channel 1 does not age it");
    CAMP(40, 11);
    prv_evaluate(&s, t, &v);
    CHECK(v.n_wifi_tools == 0, "and a camp on channel 11 does");

    /* The receiver off altogether: nothing ages, however long. */
    prv_reset(&s);
    HOP(12, true, 1);
    for (int q = 0; q < 600; q++) {
        t += 250000ull;
        prv_listen(&s, 250000ull);
        prv_listen_wifi(&s, 0, 250000ull);
        prv_listen_wifi(&s, 1u, 250000ull); /* bit 0 is not a channel */
    }
    prv_evaluate(&s, t, &v);
    CHECK(v.n_wifi_tools == 1, "nothing was listening: nothing is known");

    /* A PWNAGOTCHI HOPS BY ITSELF. It is on no channel in particular, so it
     * ages whenever the receiver is on at all - wherever that is. */
    static const uint8_t pwn[6] = { 0xDE, 0xAD, 0xBE, 0xEF, 0xDE, 0xAD };
    prv_reset(&s);
    for (int i = 0; i < 12; i++) {
        prv_observe_beacon_on(&s, pwn, NULL, 0, true, false, 1, -60, t);
        t += 2600000ull;
        prv_listen_wifi(&s, ALL_CHANNELS, 2600000ull);
    }
    prv_evaluate(&s, t, &v);
    CHECK_EQ(v.n_pwnagotchi, 1);
    CAMP(40, 6);
    prv_evaluate(&s, t, &v);
    CHECK(v.n_pwnagotchi == 0, "camped anywhere, it would have come past: it is gone");

    /* And a tool whose channel nobody gave is treated the same way. */
    prv_reset(&s);
    for (int i = 0; i < 12; i++) {
        prv_observe_beacon_ex(&s, esp, "Free WiFi", 9, false, true, -50, t);
        t += 2600000ull;
        prv_listen_wifi(&s, ALL_CHANNELS, 2600000ull);
    }
    for (int q = 0; q < 600; q++) {
        t += 250000ull;
        prv_listen_wifi(&s, 1u, 250000ull); /* bit 0 is not a channel... */
    }
    prv_evaluate(&s, t, &v);
    CHECK(v.n_wifi_tools == 1, "...so a receiver on \"channel 0\" is a receiver that is off");
    CAMP(40, 6);
    prv_evaluate(&s, t, &v);
    CHECK(v.n_wifi_tools == 0, "no channel known: any listening ages it");

    /* THE TWO RADIOS DO NOT SHARE A CLOCK, in either direction. */
    static const uint8_t fz[] = {
        0x02, 0x01, 0x06, 0x07, 0x09, 0x52, 0x33, 0x67, 0x68, 0x6f, 0x6e,
        0x03, 0x02, 0x82, 0x30,
    };
    const uint8_t fa[6] = { 0x88, 0x27, 0x90, 0x26, 0xe1, 0x80 };
    prv_reset(&s);
    for (int i = 0; i < 60; i++) {
        prv_listen(&s, 500000ull);
        prv_listen_wifi(&s, ALL_CHANNELS, 500000ull);
        prv_observe_ble_adv(&s, fa, "R3ghon", fz, (uint8_t)sizeof(fz), -53, t);
        if ((i % 5) == 0) {
            prv_observe_beacon_on(&s, esp, "Free WiFi", 9, false, true, 1, -50, t);
        }
        t += 500000ull;
    }
    prv_evaluate(&s, t, &v);
    CHECK(v.n_flipper == 1 && v.n_wifi_tools == 1, "a Flipper and a portal, both here");
    /* Bluetooth off for a minute, Wi-Fi hopping: only the portal can age. */
    for (int q = 0; q < 240; q++) {
        t += 250000ull;
        prv_listen_wifi(&s, ALL_CHANNELS, 250000ull);
    }
    prv_evaluate(&s, t, &v);
    CHECK(v.n_flipper == 1, "the Wi-Fi receiver cannot vouch for a Bluetooth silence");
    CHECK(v.n_wifi_tools == 0, "it can for its own");
    /* And the other way round. */
    prv_observe_beacon_on(&s, esp, "Free WiFi", 9, false, true, 1, -50, t);
    for (int q = 0; q < 240; q++) {
        t += 250000ull;
        prv_listen(&s, 250000ull);
    }
    prv_evaluate(&s, t, &v);
    CHECK(v.n_wifi_tools == 1, "nor the Bluetooth observer for a Wi-Fi one");
    CHECK(v.n_flipper == 0, "which has heard its own, and it is gone");
#undef HOP
#undef CAMP
}

static void test_rival_a_turn_on_another_band_is_not_absence(void)
{
    banner("rival: silence while not listening is not evidence of absence");

    /* THE BUG, AS REPORTED: "my flipper zero is turned on but it sometimes
     * says there is nothing in the room".
     *
     * One radio serves every watch. On the home ring the watchtower hands it
     * round, so while another watch has it this lens hears nothing at all -
     * and staleness was measured on the WALL clock, so a Flipper sitting on
     * the desk was declared gone after ten seconds of somebody else's turn.
     * Absence of evidence taken as evidence of absence, by a lens that had
     * not noticed its own ears were shut. */
    /* The real advertisement: a Flipper is recognised by the Flipper service
     * UUID 0x3082, not by its name - which is exactly why a renamed one is
     * still found. */
    static const uint8_t fz[] = {
        0x02, 0x01, 0x06,
        0x07, 0x09, 0x52, 0x33, 0x67, 0x68, 0x6f, 0x6e, /* "R3ghon" */
        0x03, 0x02, 0x82, 0x30,                          /* UUID 0x3082 */
    };
    const uint8_t addr[6] = { 0x88, 0x27, 0x90, 0x26, 0xe1, 0x80 };

    prv_state_t s;
    prv_verdict_t v;
    prv_reset(&s);

    /* Heard twice a second for a minute while this lens holds the radio. */
    uint64_t t = 1000000ull;
    for (unsigned i = 0; i < 120u; i++) {
        prv_listen(&s, 500000ull);
        prv_observe_ble_adv(&s, addr, "R3ghon", fz, (uint8_t)sizeof(fz), -53, t);
        t += 500000ull;
    }
    prv_evaluate(&s, t, &v);
    CHECK_EQ(v.n_flipper, 1);

    /* Now a full minute passes on ANOTHER watch's band. The wall clock runs;
     * the listening clock does not, because nothing was received. */
    t += 60000000ull;
    prv_evaluate(&s, t, &v);
    CHECK_EQ(v.n_flipper, 1);
    CHECK(v.n_devices == 1, "the Flipper is still in the room");
    {
        prv_device_t d;
        CHECK(prv_device_at_now(&s, 0, t, &d), "and still on the list");
    }

    /* But once this lens IS listening again and still hears nothing, it lets
     * go exactly as before. The rule did not get weaker, it got honest. */
    prv_listen(&s, 30000000ull);
    prv_evaluate(&s, t + 30000000ull, &v);
    CHECK_EQ(v.n_flipper, 0);
}

static void test_rival_a_crowd_is_not_an_attack(void)
{
    banner("rival: a lecture hall full of phones is not a flood");

    /* REPORTED FROM A UNIVERSITY. Thousands of students, and Rival called it
     * suspicious activity.
     *
     * The coherence test fires when 14 distinct addresses share a 6 dB signal
     * band, on the reasoning that one radio wearing many addresses appears at
     * ONE level because it is one transmitter at one distance. That holds in a
     * quiet room. In a lecture hall it collapses: hundreds of phones at
     * similar distances, every one randomising its address, fill any 6 dB band
     * by crowd geometry alone - and the test then forces the ACTIVE band,
     * which says "something is being run".
     *
     * What separates them is CONCENTRATION, not count. */
    prv_state_t s;
    prv_reset(&s);

    /* THE HARD CASE, not a convenient one. Not a crowd spread thinly across a
     * building - that is easy to tell from a flood. This is a lecture hall:
     * sixty devices packed into twelve dB because the bodies carrying them are
     * all at roughly the same distance. Any 6 dB band here holds well over the
     * fourteen addresses the count test asks for, so only the SHARE can tell
     * this from one radio. */
    for (unsigned i = 0; i < 60u; i++) {
        uint8_t a[6] = { 0x40, 0x11, 0x22, 0x33, (uint8_t)(i >> 8), (uint8_t)i };
        const int8_t rssi = (int8_t)(-52 - (int)(i % 12));  /* -52 .. -63 */
        prv_observe_ble(&s, a, NULL, rssi, T0 + (uint64_t)i * 50000ull);
    }

    prv_verdict_t v;
    prv_evaluate(&s, T0 + 4000000ull, &v);
    CHECK(!(v.families & PRV_FAM_ONE_RADIO),
          "a spread-out crowd does not read as one radio");
    CHECK(v.band < PRV_BAND_ACTIVE,
          "and does not reach ACTIVE (band %u, score %u)", v.band, v.score);
    CHECK(v.notes & PRV_NOTE_CROWDED,
          "and it says why it declined to answer");

    /* THE FINDING MUST SURVIVE. One radio dominating a sparse room: the same
     * address count, but concentrated instead of spread. */
    prv_state_t f;
    prv_reset(&f);
    for (unsigned i = 0; i < 24u; i++) {
        uint8_t a[6] = { 0x50, 0xAA, 0xBB, 0xCC, (uint8_t)(i >> 8), (uint8_t)i };
        /* One transmitter, one distance: a couple of dB of noise, no more. */
        const int8_t rssi = (int8_t)(-55 - (int)(i % 3));
        prv_observe_ble(&f, a, NULL, rssi, T0 + (uint64_t)i * 50000ull);
    }
    prv_verdict_t w;
    prv_evaluate(&f, T0 + 4000000ull, &w);
    CHECK(w.families & PRV_FAM_ONE_RADIO,
          "one radio wearing many addresses is still caught");
    CHECK(w.band >= PRV_BAND_ACTIVE,
          "and still reaches ACTIVE (band %u, score %u)", w.band, w.score);
    CHECK(!(w.notes & PRV_NOTE_CROWDED),
          "and is not excused as a crowd");
}

static void test_rival_spam_peak_expires(void)
{
    banner("rival: a burst of BLE spam must not latch the alarm for ever");
    /* THE RING ONLY CLEARED THE SLOT IT WAS MOVING INTO, and it only moved
     * when an advertisement arrived in a new second. So the instant BLE went
     * quiet, the remaining slots kept whatever burst had filled them and the
     * peak was read straight back out of them - a single burst latched a spam
     * reading that nothing could clear. The pairing counter beside it already
     * stamped its slots with their second; this one did not. */
    prv_state_t s;
    prv_reset(&s);

    /* A noisy burst: twenty distinct advertisers inside one second. */
    uint64_t t = 10ull * 1000000ull;
    for (unsigned i = 0; i < 20u; i++) {
        const uint8_t addr[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, (uint8_t)i };
        prv_observe_ble_adv(&s, addr, NULL, NULL, 0, -40, t + i * 1000ull);
    }

    prv_verdict_t v;
    prv_evaluate(&s, t + 500000ull, &v);
    const uint32_t during = v.peak_new_per_s;
    CHECK(during >= 10u, "the burst itself should register, got %u", during);

    /* Now the room goes quiet. Nothing else arrives, so nothing advances the
     * ring - which is exactly the case that used to latch. */
    prv_evaluate(&s, t + 30ull * 1000000ull, &v);
    CHECK(v.peak_new_per_s == 0u,
          "a burst 30s stale still read as %u advertisers a second",
          v.peak_new_per_s);

    /* And a reading from inside the window is still reported. */
    prv_evaluate(&s, t + 3ull * 1000000ull, &v);
    CHECK(v.peak_new_per_s >= 10u,
          "a burst 3s old should still count, got %u", v.peak_new_per_s);
}

/* ==== RIVAL OVERHEARING: A TENTH OF THE AIR, AND A TURN TO JUDGE ==========
 *
 * Everything above feeds the engine as if its own scan were running. Since
 * the background observer, most of what Rival hears arrives through a scan
 * that listens 10 ms in every 100 while another detector holds the radio.
 * These tests put a scan GATE between the air and the engine - an
 * advertisement is heard only if it lands in the window - and build the lens
 * and the ring around it: a five-second turn every 65 s, and a turn handed
 * over a second after the engine asks for one, at most once in 15 s.
 *
 * The rooms are written as what is transmitted, not what is heard. That is
 * the point: the same room has to read the same through either scan. */
static uint32_t g_sim_lcg;
static uint32_t sim_rnd(void)
{
    g_sim_lcg = g_sim_lcg * 1103515245u + 12345u;
    return g_sim_lcg >> 8;
}

/* The lens's own scan: 30 ms in every 60. The background: 10 in every 87. */
static bool sim_heard(uint64_t t_us, bool own_scan)
{
    return own_scan ? (t_us % 60000ull) < 30000ull
                    : (t_us % 87000ull) < 10000ull;
}

enum { SIM_ROTATE_MODELS, SIM_ONE_ADDRESS, SIM_ONE_MODEL, SIM_NAMES };

typedef struct {
    unsigned n_static;     /* accessories that stay in the room            */
    uint32_t period_us;    /* ...and how often each advertises             */
    unsigned flow_per_10s; /* strangers coming into range per ten seconds  */
    unsigned flow_stay_s;  /* ...and how long each stays in range          */
    unsigned spam_hz;      /* 0: nobody is doing anything                  */
    int spam_kind;
    unsigned spam_from_s, spam_to_s;
    unsigned secs;
    bool lens;             /* false: the engine alone, never told anything */
    bool own_scan_only;    /* the engine alone, heard through its own scan */
} sim_room_t;

typedef struct {
    unsigned ticks, alarm, spam_named, leads, grabs, turns;
    unsigned first_alarm_ms, last_alarm_ms, gaps; /* gaps: alarm dropouts */
} sim_out_t;

#define SIM_DEV 96
/* The ring, fed as the lens feeds it, and a second run of the same spam
 * from g_sim_again_s to the end. Both off unless a test sets them. */
static ptw_state_st *g_sim_ring;
static unsigned g_sim_again_s;
static unsigned g_sim_episodes, g_sim_second_ms;
/* Opened by hand, fifteen seconds in - long enough to have met the room, as
 * on the device - and never asked for the radio back. The ring's own turns
 * are five seconds. */
static bool g_sim_by_hand;
/* How many KINDS of accessory the people walking through carry between
 * them (three unless a test says otherwise: a room has a few), and when the
 * first of them arrives (at once, unless a test says otherwise). */
static unsigned g_sim_kinds = 3;
static unsigned g_sim_flow_from_s;

static void sim_ring(const prv_verdict_t *v, uint64_t t, uint64_t ts)
{
    if (!g_sim_ring) {
        return;
    }
    const uint64_t began = g_sim_ring->w[0].ep_began_us;
    if (v->band >= PRV_BAND_ACTIVE) {
        ptw_hostile(g_sim_ring, "rf.rival", v->active_us);
    }
    ptw_report(g_sim_ring, "rf.rival",
               v->band >= PRV_BAND_ACTIVE    ? PTW_ELEVATED
               : v->band >= PRV_BAND_CAPABLE ? PTW_NOTED
                                             : PTW_QUIET,
               v->score, 100, t);
    if (g_sim_ring->w[0].ep_began_us != began) {
        if (++g_sim_episodes == 2u) {
            g_sim_second_ms = (unsigned)(ts / 1000ull);
        }
    }
}

static void rival_sim(const sim_room_t *r, uint32_t seed, sim_out_t *o)
{
    typedef struct { uint64_t next, leave; uint32_t period_us; int8_t rssi;
                     uint16_t id; uint8_t model; bool on; } dev_t;
    static dev_t d[SIM_DEV];
    static prv_state_t s; /* too large for the stack on some hosts */
    prv_verdict_t v, shown;
    memset(d, 0, sizeof d);
    memset(o, 0, sizeof *o);
    memset(&shown, 0, sizeof shown);
    prv_reset(&s);
    g_sim_lcg = seed;
    uint16_t next_id = 1;
    const uint64_t t0 = T0;
    for (unsigned i = 0; i < r->n_static && i < SIM_DEV; i++) {
        d[i].on = true;
        d[i].leave = ~0ull;
        d[i].period_us = r->period_us + sim_rnd() % (r->period_us / 4u + 1u);
        d[i].next = t0 + sim_rnd() % d[i].period_us;
        d[i].model = (uint8_t)(0x30 + (i % 3u)); /* a room has a few KINDS */
        d[i].rssi = (int8_t)(-45 - (int)(sim_rnd() % 40u));
        d[i].id = next_id++;
    }
    bool on_turn = false, was_alarm = false;
    uint64_t turn_end = 0, next_regular = t0 + 20000000ull;
    uint64_t grab_at = 0, last_grab = 0;
    uint64_t flow_next = t0 + (uint64_t)g_sim_flow_from_s * 1000000ull;
    /* From any instant: an attack that began on the second began just as the
     * scan opened, and was called sooner than any real one. */
    uint64_t spam_next = t0 + (uint64_t)r->spam_from_s * 1000000ull +
                         (seed * 2654435761u) % 100000u;
    unsigned spam_i = 0;
    if (r->lens) {
        prv_turn_end(&s, t0, 200); /* boot: overhearing, a fifth of a scan */
        prv_new_room(&s, t0);      /* as the lens does when it is armed    */
    }
    const uint64_t end = t0 + (uint64_t)r->secs * 1000000ull;
    for (uint64_t t = t0; t < end; t += 1000ull) {
        if (r->lens && g_sim_by_hand) {
            if (!on_turn && t >= t0 + 15000000ull) {
                prv_turn_begin(&s, t);
                on_turn = true;
                o->turns++;
            }
        } else if (r->lens) { /* the ring */
            if (!on_turn && ((grab_at && t >= grab_at) || t >= next_regular)) {
                if (grab_at && t >= grab_at) {
                    o->grabs++;
                    last_grab = t;
                }
                grab_at = 0;
                if (t >= next_regular) {
                    next_regular = t + 65000000ull;
                }
                prv_turn_begin(&s, t);
                on_turn = true;
                turn_end = t + 5000000ull;
                o->turns++;
            } else if (on_turn && t >= turn_end) {
                prv_turn_end(&s, t, 200);
                on_turn = false;
            }
        }
        const bool own = r->lens ? on_turn : r->own_scan_only;
        if (r->flow_per_10s && t >= flow_next) { /* a stranger walks in */
            flow_next += 10000000ull / r->flow_per_10s;
            for (unsigned i = 0; i < SIM_DEV; i++) {
                if (!d[i].on) {
                    d[i].on = true;
                    d[i].leave = t + (uint64_t)r->flow_stay_s * 1000000ull;
                    d[i].period_us = 150000u + sim_rnd() % 200000u;
                    d[i].next = t + sim_rnd() % d[i].period_us;
                    d[i].model = (uint8_t)(0x30 + sim_rnd() % g_sim_kinds);
                    d[i].rssi = (int8_t)(-55 - (int)(sim_rnd() % 40u));
                    d[i].id = next_id++;
                    break;
                }
            }
        }
        for (unsigned i = 0; i < SIM_DEV; i++) {
            if (!d[i].on) {
                continue;
            }
            if (t >= d[i].leave) {
                d[i].on = false;
                continue;
            }
            if (t >= d[i].next) {
                if (sim_heard(t, own)) {
                    uint8_t alen;
                    const uint8_t a[6] = { 0x5C, 0x1B, 0xF4, 0xAA,
                                           (uint8_t)(d[i].id >> 8), (uint8_t)d[i].id };
                    const uint8_t *p = apple_pair(d[i].model, &alen);
                    prv_observe_ble_adv(&s, a, NULL, p, alen,
                                        (int8_t)(d[i].rssi + (int)(sim_rnd() % 5u) - 2), t);
                }
                d[i].next += d[i].period_us + sim_rnd() % 10000u; /* advDelay */
            }
        }
        const uint64_t ts = t - t0;
        const bool again = g_sim_again_s && ts >= (uint64_t)g_sim_again_s * 1000000ull;
        if (again && spam_next < t0 + (uint64_t)g_sim_again_s * 1000000ull) {
            spam_next = t;
        }
        if (r->spam_hz && ts >= (uint64_t)r->spam_from_s * 1000000ull &&
            (again || ts < (uint64_t)r->spam_to_s * 1000000ull) && t >= spam_next) {
            if (sim_heard(t, own)) {
                uint8_t alen;
                uint8_t a[6] = { 0x02, 0x77, 0, (uint8_t)(spam_i >> 16),
                                 (uint8_t)(spam_i >> 8), (uint8_t)spam_i };
                if (r->spam_kind == SIM_ONE_ADDRESS) {
                    a[3] = a[4] = a[5] = 0;
                }
                const int8_t rs = (int8_t)(-40 + (int)(sim_rnd() % 4u) - 2);
                if (r->spam_kind == SIM_NAMES) {
                    static const char *const k_names[4] = { "Flipper", "AirPods",
                                                            "Galaxy", "Tile" };
                    prv_observe_ble(&s, a, k_names[spam_i % 4u], rs, t);
                } else {
                    const uint8_t m =
                        r->spam_kind == SIM_ROTATE_MODELS ? (uint8_t)(1u + spam_i % 14u)
                        : r->spam_kind == SIM_ONE_ADDRESS ? (uint8_t)(5u + spam_i % 3u)
                                                          : 0x0Bu;
                    const uint8_t *p = apple_pair(m, &alen);
                    prv_observe_ble_adv(&s, a, NULL, p, alen, rs, t);
                }
            }
            spam_i++;
            spam_next += 1000000u / r->spam_hz + sim_rnd() % 10000u;
        }
        if ((t % 250000ull) == 0) { /* judged four times a second */
            if (r->lens) {
                /* Something is listening for Bluetooth all the time - its
                 * own scan or the background observer - and the lens says
                 * so on every judgement. */
                prv_listen(&s, 250000ull);
            }
            prv_evaluate(&s, t, &v);
            if (r->lens) {
                prv_settle(&s, &shown, t, &v);
            }
            shown = v;
            sim_ring(&v, t, ts);
            o->ticks++;
            if (v.notes & PRV_NOTE_LEAD) {
                o->leads++;
            }
            if (v.notes & PRV_NOTE_PAIR_SPAM) {
                o->spam_named++;
            }
            if (v.ask_turn && !grab_at && !on_turn &&
                (!last_grab || t - last_grab >= 15000000ull)) {
                grab_at = t + 1000000ull;
            }
            const bool alarm = (v.band == PRV_BAND_ACTIVE);
            if (alarm) {
                o->alarm++;
                if (!o->first_alarm_ms) {
                    o->first_alarm_ms = (unsigned)(ts / 1000ull);
                }
                o->last_alarm_ms = (unsigned)(ts / 1000ull);
            } else if (was_alarm) {
                o->gaps++;
            }
            was_alarm = alarm;
        }
    }
}

static void test_rival_hearing_clock(void)
{
    banner("rival: the hearing clock is the wall clock until it is told otherwise");
    prv_state_t s;
    prv_reset(&s);
    CHECK(prv_heard_at(&s, 0) == 0ull, "zero is zero");
    CHECK(prv_heard_at(&s, 123456789ull) == 123456789ull, "never told: t is t");
    CHECK(prv_heard_at(&s, 0xFFFFFFFFFFull) == 0xFFFFFFFFFFull, "and stays so far out");

    /* A fifth from the tenth second: ten more wall seconds are two heard. */
    prv_hearing(&s, 200, 10000000ull);
    CHECK(prv_heard_at(&s, 10000000ull) == 10000000ull, "nothing is lost at the change");
    CHECK(prv_heard_at(&s, 20000000ull) == 12000000ull, "ten seconds overheard are two");
    /* Back to its own scan at twenty: five more are five. */
    prv_hearing(&s, PRV_HEAR_FULL, 20000000ull);
    CHECK(prv_heard_at(&s, 25000000ull) == 17000000ull, "and a turn counts in full");
    /* An event that was waiting in a ring when the rate changed. */
    CHECK(prv_heard_at(&s, 19000000ull) == 11000000ull, "a moment before is before");
    CHECK(prv_heard_at(&s, 20000000ull) >= prv_heard_at(&s, 19999999ull),
          "the clock never runs backwards");

    /* Never slower than a tenth: a typo on the bench cannot stop the clock,
     * and a stopped clock is a finding that never ages. */
    prv_hearing(&s, 1, 30000000ull);
    const uint64_t a = prv_heard_at(&s, 30000000ull);
    CHECK(prv_heard_at(&s, 40000000ull) - a == 1000000ull,
          "clamped at PRV_HEAR_MIN (%llu us in ten seconds)",
          (unsigned long long)(prv_heard_at(&s, 40000000ull) - a));
}

static void test_rival_overheard_spam_gets_a_turn(void)
{
    banner("rival: spam overheard through a tenth of the air is asked about, judged, and kept");

    /* THE FAULT, REPRODUCED. Twenty rotating pairing payloads a second -
     * what the common tools send - through the background scan, into an
     * engine that counts them against wall-clock windows as it always did.
     * It lands about eight in a four-second window that wants twenty. */
    {
        const sim_room_t r = { 3, 250000, 0, 0, 20, SIM_ROTATE_MODELS, 5, 65, 65,
                               false, false };
        sim_out_t o;
        rival_sim(&r, 1u, &o);
        CHECK(o.spam_named == 0,
              "the old way never names it: %u of %u judgements", o.spam_named, o.ticks);
    }

    /* `by_ms`: how soon it must be called. One address cycling three models
     * is found by its rate alone, and through a fifth of the air sixty of
     * its prompts take about fifteen seconds to count. It used to be called
     * in two, because the room's three real accessories were counted as
     * three more of its fakes and made six. */
    static const struct { const char *what; unsigned hz; int kind; unsigned by_ms; } k[] = {
        { "rotating addresses, cycling models, 20/s", 20, SIM_ROTATE_MODELS, 15000u },
        { "the same, 10/s", 10, SIM_ROTATE_MODELS, 15000u },
        { "one address hammering, 44/s", 44, SIM_ONE_ADDRESS, 18000u },
        { "one payload, rotating addresses, 20/s", 20, SIM_ONE_MODEL, 15000u },
        { "no payload at all, four names, 40/s", 40, SIM_NAMES, 15000u },
    };
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
        for (uint32_t seed = 1; seed <= 3; seed++) {
            /* Starts at 30 s - between turns, which is the case that was
             * lost - and runs two minutes, across two of Rival's own.
             *
             * The fifteen seconds below is this simulation's, not a promise
             * about a room. Its spammer drifts steadily through the
             * listening window, so it is heard at an even tenth. One with
             * the random delay a real advertiser adds falls in and out of
             * step for seconds at a time: half of those have a lead in 6 s
             * and the slowest in 200 took 37 (test_range_pair_spam, which
             * plays that advertiser, holds the honest figures). */
            const sim_room_t r = { 3, 250000, 0, 0, k[i].hz, k[i].kind, 30, 150, 240,
                                   true, false };
            sim_out_t o;
            rival_sim(&r, seed * 104729u, &o);
            CHECK(o.first_alarm_ms >= 30000u &&
                      o.first_alarm_ms <= 30000u + k[i].by_ms,
                  "%s #%u: called %u ms after it began", k[i].what, (unsigned)seed,
                  o.first_alarm_ms - 30000u);
            CHECK(o.gaps <= 1u,
                  "%s #%u: said steadily while it ran (%u dropouts)", k[i].what,
                  (unsigned)seed, o.gaps);
            CHECK(o.last_alarm_ms >= 148000u, "%s #%u: kept to the end (%u ms)",
                  k[i].what, (unsigned)seed, o.last_alarm_ms);
            CHECK(o.last_alarm_ms <= 150000u + 75000u,
                  "%s #%u: and let go after it stopped (%u ms after)", k[i].what,
                  (unsigned)seed, o.last_alarm_ms - 150000u);
            CHECK(o.grabs >= 1u && o.grabs <= 2u,
                  "%s #%u: one turn asked for, not a string of them (%u)",
                  k[i].what, (unsigned)seed, o.grabs);
        }
    }
}

/* STOPPED, AND STARTED AGAIN. The second run was found by the engine and
 * never said: the ring was not told when the spam was last heard, so the
 * first run never ended there, and a second one as strong as the first
 * changed nothing (reported from the device, 2026-12-22). */
static void test_rival_a_second_run_is_a_second_attack(void)
{
    banner("rival: spam that stops and starts again is a second attack");
    static const int kinds[] = { SIM_ROTATE_MODELS, SIM_ONE_MODEL };
    for (unsigned k = 0; k < sizeof kinds / sizeof kinds[0]; k++) {
        for (uint32_t seed = 1; seed <= 3; seed++) {
            static ptw_state_st ring;
            ptw_reset(&ring, 5000);
            ptw_arm(&ring, "rf.rival", "Rival");
            g_sim_ring = &ring;
            g_sim_episodes = g_sim_second_ms = 0;
            sim_out_t o;

            /* One long run is one attack, however often it is judged. */
            const sim_room_t one = { 3, 250000, 0, 0, 20, kinds[k], 30, 230, 240,
                                     true, false };
            g_sim_again_s = 0;
            rival_sim(&one, seed * 104729u, &o);
            CHECK(g_sim_episodes == 1u, "kind %d #%u: one long run is one attack (%u)",
                  kinds[k], (unsigned)seed, g_sim_episodes);

            /* Thirty seconds on, ninety off, and on again. */
            ptw_reset(&ring, 5000);
            ptw_arm(&ring, "rf.rival", "Rival");
            g_sim_episodes = g_sim_second_ms = 0;
            const sim_room_t two = { 3, 250000, 0, 0, 20, kinds[k], 30, 60, 240,
                                     true, false };
            g_sim_again_s = 150;
            rival_sim(&two, seed * 104729u, &o);
            CHECK(g_sim_episodes == 2u, "kind %d #%u: two runs are two attacks (%u)",
                  kinds[k], (unsigned)seed, g_sim_episodes);
            CHECK(g_sim_second_ms >= 150000u && g_sim_second_ms <= 170000u,
                  "kind %d #%u: the second is said %d ms after it began", kinds[k],
                  (unsigned)seed, (int)g_sim_second_ms - 150000);
        }
    }
    g_sim_ring = NULL;
    g_sim_again_s = 0;
}

/* A PAUSE SOMEBODY COULD COUNT ALOUD. Found by the owner on the device,
 * 2026-12-23: spam started, stopped, and started again, and the second run
 * was not told. The test above waits ninety seconds between the two, and
 * ninety was the only pause that worked.
 *
 * While it only overhears, the engine's windows are measured in time heard
 * and a tenth to a quarter of the air is heard: four seconds of evidence is
 * twenty on the wall, and it took that long again to let go. So a run that
 * had stopped went on being IN USE for most of a minute, with the ring's
 * clock of hostile advertisements still being wound - and a second run
 * inside that minute was the first one, still going on, already told.
 * Played here at every pause: under ten seconds never announced, twenty
 * seconds one time in four, forty-five and over always.
 *
 * What ends an attack is not hearing it WHILE LISTENING, on the clock the
 * world keeps: see PRV_LET_GO_US. The ring then needs its own fifteen
 * seconds of quiet (PTW_EPISODE_QUIET_US), so a pause of twenty is two
 * attacks and a pause of five is one that hiccupped. */
static void test_rival_a_short_pause_is_still_a_pause(void)
{
    banner("rival: spam that stops for twenty seconds and starts again is told again");
    static const int kinds[] = { SIM_ROTATE_MODELS, SIM_ONE_MODEL };
    static const unsigned pauses[] = { 20, 30 };
    static ptw_state_st ring;
    g_sim_ring = &ring;
    for (unsigned k = 0; k < sizeof kinds / sizeof kinds[0]; k++) {
        for (uint32_t seed = 1; seed <= 6; seed++) {
            sim_out_t o;
            for (unsigned p = 0; p < sizeof pauses / sizeof pauses[0]; p++) {
                /* Twenty seconds of it, the pause, and twenty-five more. */
                const unsigned again = 50u + pauses[p];
                ptw_reset(&ring, 5000);
                ptw_arm(&ring, "rf.rival", "Rival");
                g_sim_episodes = g_sim_second_ms = 0;
                g_sim_again_s = again;
                const sim_room_t two = { 3, 250000, 0, 0, 20, kinds[k], 30, 50,
                                         again + 25u, true, false };
                rival_sim(&two, seed * 104729u, &o);
                CHECK(g_sim_episodes == 2u,
                      "kind %d #%u: a pause of %u s makes two attacks (%u told)",
                      kinds[k], (unsigned)seed, pauses[p], g_sim_episodes);
                CHECK(g_sim_second_ms >= again * 1000u &&
                      g_sim_second_ms <= again * 1000u + 15000u,
                      "kind %d #%u: after %u s the second is said %d ms after it began",
                      kinds[k], (unsigned)seed, pauses[p],
                      (int)g_sim_second_ms - (int)(again * 1000u));
            }

            /* THE TWIN: five seconds without it is the same attack, said
             * once. Nothing here may make a hiccup a second alarm. */
            ptw_reset(&ring, 5000);
            ptw_arm(&ring, "rf.rival", "Rival");
            g_sim_episodes = g_sim_second_ms = 0;
            g_sim_again_s = 55;
            const sim_room_t hiccup = { 3, 250000, 0, 0, 20, kinds[k], 30, 50, 80,
                                        true, false };
            rival_sim(&hiccup, seed * 104729u, &o);
            CHECK(g_sim_episodes == 1u,
                  "kind %d #%u: a pause of five seconds is one attack (%u told)",
                  kinds[k], (unsigned)seed, g_sim_episodes);

            /* And it is let go while the room is quiet: within twelve
             * seconds of the last of it, not most of a minute. */
            ptw_reset(&ring, 5000);
            ptw_arm(&ring, "rf.rival", "Rival");
            g_sim_episodes = g_sim_second_ms = 0;
            g_sim_again_s = 0;
            const sim_room_t once = { 3, 250000, 0, 0, 20, kinds[k], 30, 50, 100,
                                      true, false };
            rival_sim(&once, seed * 104729u, &o);
            CHECK(o.first_alarm_ms >= 30000u && o.first_alarm_ms <= 40000u,
                  "kind %d #%u: it was called (%u ms)", kinds[k], (unsigned)seed,
                  o.first_alarm_ms);
            CHECK(o.last_alarm_ms >= 50000u && o.last_alarm_ms <= 62000u,
                  "kind %d #%u: IN USE was last said %d ms after it stopped",
                  kinds[k], (unsigned)seed, (int)o.last_alarm_ms - 50000);
        }
    }
    g_sim_ring = NULL;
    g_sim_again_s = 0;
}

/* THE SAME SILENCE, LISTENED TO AND NOT. What lets a finding go early is
 * eight seconds of LISTENING without its kind of advertisement, and each
 * half of that sentence is a way to get it wrong. */
static void test_rival_silence_is_only_silence_while_listening(void)
{
    banner("rival: eight seconds of silence ends it while listening, and not while deaf");
    static prv_state_t s, deaf, lone;
    prv_verdict_t v, shown;
    uint8_t alen = 0;
    unsigned n = 0;
    memset(&shown, 0, sizeof shown);
    prv_reset(&s);
    prv_turn_end(&s, T0, 200);

#define SPAM_ONE(state, at) do { \
        const uint8_t a_[6] = { 0x02, 0x53, 0, (uint8_t)(n >> 8), (uint8_t)n, 0x09 }; \
        const uint8_t *p_ = apple_pair((uint8_t)(1u + n % 14u), &alen); \
        prv_observe_ble_adv((state), a_, NULL, p_, alen, -42, (at)); \
        n++; \
    } while (0)
#define JUDGE(state) do { \
        prv_evaluate((state), t, &v); \
        prv_settle((state), &shown, t, &v); \
        shown = v; \
    } while (0)

    /* A turn hears it in full and calls it. */
    uint64_t t = T0 + 1000000ull, last_heard = 0;
    prv_turn_begin(&s, t);
    for (; t < T0 + 6000000ull; t += 1000ull) {
        if (t % 50000ull == 25000ull) {
            SPAM_ONE(&s, t);
            last_heard = t;
        }
        if (t % 250000ull == 0) {
            prv_listen(&s, 250000ull);
            JUDGE(&s);
        }
    }
    CHECK_EQ(v.band, PRV_BAND_ACTIVE);
    prv_turn_end(&s, t, 200);

    /* Half a minute of it overheard, four prompts a second, and the lens
     * listening throughout. It never wavers - and the ring is told when
     * the last prompt was HEARD, not when the windows last held one. */
    unsigned not_active = 0, late_clock = 0;
    for (; t < T0 + 36000000ull; t += 1000ull) {
        if (t % 250000ull == 125000ull) {
            SPAM_ONE(&s, t);
            last_heard = t;
        }
        if (t % 250000ull == 0) {
            prv_listen(&s, 250000ull);
            JUDGE(&s);
            if (v.band != PRV_BAND_ACTIVE) not_active++;
            if (v.active_us != last_heard) late_clock++;
        }
    }
    CHECK(not_active == 0 && (v.notes & PRV_NOTE_SUSTAINED),
          "overheard and listening, it stands (%u judgements without it)", not_active);
    CHECK(late_clock == 0,
          "the ring's clock is the last prompt heard (%u judgements it was not)", late_clock);

    /* Then nothing more is sent. Two futures from this instant. */
    deaf = s;
    const prv_verdict_t at_stop = shown;
    const uint64_t stop = t;

    /* And a third, first: ONE stranger walks past four seconds into the
     * silence. One newcomer is not the attack going on - it takes two tells
     * to be alive - so it is over nine seconds after the last prompt all
     * the same. */
    {
        static prv_state_t one;
        one = s;
        unsigned still = 0;
        for (uint64_t u = stop; u < stop + 12000000ull; u += 250000ull) {
            if (u == stop + 4000000ull) {
                const uint8_t a[6] = { 0x02, 0x57, 4, 3, 2, 1 };
                prv_observe_ble_adv(&one, a, NULL, apple_pair(0x02, &alen), alen, -60, u);
            }
            prv_listen(&one, 250000ull);
            prv_evaluate(&one, u, &v);
            prv_settle(&one, &shown, u, &v);
            shown = v;
            if (u - last_heard >= 9000000ull && v.band == PRV_BAND_ACTIVE) still++;
        }
        CHECK(still == 0, "one passer-by does not keep it going (%u judgements IN USE)", still);
        shown = at_stop;
    }

    /* FUTURE ONE: listening. It stands for eight seconds and is then over:
     * not IN USE, not a lead, the radio not asked for, and the ring's clock
     * left where the last prompt was. */
    unsigned early = 0, late = 0, led = 0, asked = 0;
    for (; t < stop + 20000000ull; t += 250000ull) {
        prv_listen(&s, 250000ull);
        JUDGE(&s);
        const uint64_t since = t - last_heard;
        if (since <= 7500000ull && v.band != PRV_BAND_ACTIVE) early++;
        if (since >= 9000000ull && v.band == PRV_BAND_ACTIVE) late++;
        if (v.notes & PRV_NOTE_LEAD) led++;
        if (v.ask_turn) asked++;
    }
    CHECK(early == 0, "inside eight seconds it stood (%u judgements without it)", early);
    CHECK(late == 0, "past nine it did not (%u judgements still IN USE)", late);
    CHECK(led == 0 && asked == 0,
          "an echo is not a lead (%u) and asks for nothing (%u)", led, asked);
    CHECK(v.active_us == last_heard, "the ring's clock did not move after the last prompt");

    /* One stranger walks past just after. Somebody new is not an attack:
     * the windows were emptied, so there is nothing for him to complete. */
    lone = s;
    {
        const uint8_t a[6] = { 0x02, 0x54, 1, 2, 3, 4 };
        const uint8_t *p = apple_pair(0x02, &alen);
        prv_observe_ble_adv(&lone, a, NULL, p, alen, -60, t);
        prv_observe_ble_adv(&lone, a, NULL, p, alen, -60, t + 100000ull);
        const uint64_t keep = t;
        t += 250000ull;
        prv_listen(&lone, 250000ull);
        JUDGE(&lone);
        CHECK(v.band < PRV_BAND_ACTIVE && !(v.notes & PRV_NOTE_LEAD) && !v.ask_turn,
              "one stranger after it ended is not a lead (band %d)", (int)v.band);
        t = keep;
    }

    /* And the next run has to earn its turn again: overheard, it is a lead
     * that asks for the radio, not a finding. */
    for (uint64_t u = t; u < t + 12000000ull; u += 1000ull) {
        if (u % 100000ull == 0) SPAM_ONE(&s, u);
        if (u % 250000ull == 0) prv_listen(&s, 250000ull);
    }
    t += 12000000ull;
    JUDGE(&s);
    CHECK((v.notes & PRV_NOTE_LEAD) && v.ask_turn && v.band < PRV_BAND_ACTIVE,
          "the next run overheard is a lead that asks for its turn");

    /* FUTURE TWO, THE TWIN: the same nine seconds, but nothing was
     * listening (the observer was off; prv_listen is not called). Not
     * hearing it then says nothing, and it stands. */
    shown = at_stop;
    unsigned dropped = 0;
    for (t = stop; t < stop + 9000000ull; t += 250000ull) {
        JUDGE(&deaf);
        if (v.band != PRV_BAND_ACTIVE) dropped++;
    }
    CHECK(dropped == 0, "nine seconds deaf: it stood (%u judgements without it)", dropped);
    /* The observer comes back and so do the prompts: never a wobble. */
    for (; t < stop + 15000000ull; t += 1000ull) {
        if (t % 250000ull == 125000ull) SPAM_ONE(&deaf, t);
        if (t % 250000ull == 0) {
            prv_listen(&deaf, 250000ull);
            JUDGE(&deaf);
            if (v.band != PRV_BAND_ACTIVE || (v.notes & PRV_NOTE_LEAD)) dropped++;
        }
    }
    CHECK(dropped == 0, "and when hearing came back it was still standing (%u)", dropped);
#undef SPAM_ONE
#undef JUDGE
}

/* A CROWD WEARS OUT ITS OWN LEAD, NOT EVERY LEAD.
 *
 * People walking through raise leads all day: strangers, each heard once or
 * twice, each with a pairing payload. A look finds nothing, and the next
 * lead waits - thirty seconds, then a minute, up to ten. That is right for
 * the crowd's lead and was applied to all of them: measured in a concourse
 * eight minutes old, twenty seconds of spam at twenty prompts a second was
 * called 4 times in 12, and forty seconds 7 in 12, twenty-one seconds in.
 * The spam's lead had sixteen accessory models in it and the crowd's had
 * three, the three it had had all morning, and the sixteen waited behind
 * the three.
 *
 * What a room is wearing is a fact about the room, and the engine can know
 * it: the most models its windows have shown, overheard, lately. A lead
 * with clearly more than that is not the lead the crowd wore out, and it
 * asks at once. See PRV_KEEN_MODELS. */
static void test_rival_new_models_do_not_wait_behind_the_crowd(void)
{
    banner("rival: in a crowd, a lead with models the room never had asks at once");
    static const struct { const char *what; unsigned per10, stay; } k[] = {
        { "a concourse", 25, 10 },
        { "a platform", 40, 8 },
        { "a train passing", 60, 4 },
    };
    /* How many of twelve: measured 12, 12, 12 for the first kind and 9, 10,
     * 11 for the second, which adds three models to the room's three and
     * is keen by exactly the margin. Both were 1 or 2. */
    static const struct { const char *what; int kind; unsigned of12; } sp[] = {
        { "rotating models", SIM_ROTATE_MODELS, 11 },
        { "one address, three payloads", SIM_ONE_ADDRESS, 8 },
    };
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
        unsigned looks_with = 0, looks_without = 0;
        for (unsigned q = 0; q < sizeof sp / sizeof sp[0]; q++) {
            unsigned in_time = 0, early = 0;
            for (uint32_t seed = 1; seed <= 12; seed++) {
                /* Eight minutes in, and from any point in the ring's lap. */
                const unsigned from = 480u + seed * 7u, to = from + 20u;
                const sim_room_t r = { 4, 250000, k[i].per10, k[i].stay, 20, sp[q].kind,
                                       from, to, to + 20u, true, false };
                sim_out_t o;
                rival_sim(&r, seed * 7919u, &o);
                early += (o.first_alarm_ms && o.first_alarm_ms < from * 1000u) ? 1u : 0u;
                in_time += (o.first_alarm_ms >= from * 1000u &&
                            o.first_alarm_ms <= from * 1000u + 12000u) ? 1u : 0u;
                looks_with += o.grabs;
            }
            CHECK(early == 0, "%s, %s: nothing is said before it begins (%u runs)",
                  k[i].what, sp[q].what, early);
            CHECK(in_time >= sp[q].of12, "%s, %s: %u of 12 called within twelve seconds",
                  k[i].what, sp[q].what, in_time);
        }
        /* THE TWIN: the same rooms from the same seeds with nobody attacking.
         * Not a word, and the rule costs them no look they were not already
         * paying for. */
        unsigned alarm = 0;
        for (uint32_t seed = 1; seed <= 12; seed++) {
            const sim_room_t r = { 4, 250000, k[i].per10, k[i].stay, 0, 0,
                                   0, 0, 480u + seed * 7u + 40u, true, false };
            sim_out_t o;
            rival_sim(&r, seed * 7919u, &o);
            alarm += o.alarm;
            looks_without += o.grabs;
        }
        CHECK(alarm == 0, "%s, nobody attacking: IN USE on %u judgements", k[i].what, alarm);
        CHECK(looks_without <= 12u * 5u,
              "%s, nobody attacking: %u looks asked for in twelve runs of nine minutes",
              k[i].what, looks_without);
        (void)looks_with;
    }
}

/* AND A CROWD THAT WEARS MANY KINDS IS STILL A CROWD. The rule above trusts
 * the room to go on wearing what it wore. A dozen kinds of accessory, and
 * the number of them in any one window goes up and down as people pass; and
 * a crowd that ARRIVES, into a room that had three, is a jump of exactly
 * the kind the rule is looking for.
 *
 * So both: never a word, and looks that stay bounded - one for the arrival,
 * and the room is learned from the look itself, which saw what it was
 * wearing and found nothing wrong with it.
 *
 * (A train passing with six kinds or more is not here. That room is called
 * IN USE on its own turn today, with or without this rule: an older fault,
 * written down, not this test's to pin.) */
static void test_rival_a_varied_crowd_is_still_a_crowd(void)
{
    banner("rival: a crowd wearing a dozen kinds is no alarm, and no look every minute");
    static const struct { const char *what; unsigned per10, stay; } k[] = {
        { "a stranger a second", 10, 20 },
        { "a concourse", 25, 10 },
        { "a platform", 40, 8 },
    };
    static const struct { const char *what; unsigned kinds, from_s; } c[] = {
        { "six kinds", 6, 0 },
        { "twelve kinds", 12, 0 },
        { "twelve kinds, arriving five minutes in", 12, 300 },
        { "twenty-four kinds", 24, 0 },
    };
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
        for (unsigned j = 0; j < sizeof c / sizeof c[0]; j++) {
            g_sim_kinds = c[j].kinds;
            g_sim_flow_from_s = c[j].from_s;
            for (uint32_t seed = 1; seed <= 4; seed++) {
                const sim_room_t r = { 4, 250000, k[i].per10, k[i].stay, 0, 0,
                                       0, 0, 900, true, false };
                sim_out_t o;
                rival_sim(&r, seed * 7919u, &o);
                CHECK(o.alarm == 0, "%s, %s #%u: IN USE on %u of %u judgements", k[i].what,
                      c[j].what, (unsigned)seed, o.alarm, o.ticks);
                CHECK(o.grabs <= 4u, "%s, %s #%u: asked for the radio %u times in 15 minutes",
                      k[i].what, c[j].what, (unsigned)seed, o.grabs);
            }
        }
    }
    g_sim_kinds = 3;
    g_sim_flow_from_s = 0;
}

/* A RUN TOO SHORT TO BE CAUGHT MUST NOT TEACH THE ROOM ITS MODELS. Four
 * seconds of spam in a crowd: a lead, a look that comes as it ends, nothing
 * found. If what that lead showed were taken for what the room wears, the
 * next run would be no news - and start, stop, start again is how the
 * fault was found in the first place. The room is learned from what a look
 * saw and from windows nobody had cause to doubt; not from the lead a look
 * was sent after. */
static void test_rival_a_missed_run_does_not_spoil_the_next(void)
{
    banner("rival: in a crowd, a run too short to catch does not hide the one after it");
    static const struct { const char *what; unsigned per10, stay; } k[] = {
        { "a concourse", 25, 10 },
        { "a platform", 40, 8 },
    };
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
        unsigned in_time = 0;
        for (uint32_t seed = 1; seed <= 12; seed++) {
            const unsigned from = 480u + seed * 7u, again = from + 4u + 40u;
            const sim_room_t r = { 4, 250000, k[i].per10, k[i].stay, 20, SIM_ROTATE_MODELS,
                                   from, from + 4u, again + 20u, true, false };
            sim_out_t o;
            g_sim_again_s = again;
            rival_sim(&r, seed * 7919u, &o);
            g_sim_again_s = 0;
            in_time += (o.last_alarm_ms >= again * 1000u &&
                        (o.first_alarm_ms <= (from + 9u) * 1000u ||
                         o.first_alarm_ms <= again * 1000u + 12000u)) ? 1u : 0u;
        }
        CHECK(in_time >= 10u, "%s: the second run called within twelve seconds in %u of 12",
              k[i].what, in_time);
    }
}

/* AND THE FAULT THIS BEGAN WITH, IN A CROWD. Start, stop, start again: at a
 * desk the second run has been announced since the let-go rule. In a crowd
 * it was not, at any pause - 0 to 4 times in 12 - because the first run's
 * finding is held longer there (strangers keep arriving, and strangers are
 * tells), and when it was at last let go the crowd's lead had a look,
 * found nothing, and made the second run's lead wait.
 *
 * Twenty seconds of it, seventy-five of pause, and again. The ring's own
 * count of attacks, as on the device. */
static void test_rival_stop_and_start_again_in_a_crowd(void)
{
    banner("rival: in a crowd, spam that stops and starts again is a second attack");
    static const struct { const char *what; unsigned per10, stay; } k[] = {
        { "a concourse", 25, 10 },
        { "a platform", 40, 8 },
        { "a train passing", 60, 4 },
    };
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
        unsigned told = 0, in_time = 0;
        for (uint32_t seed = 1; seed <= 12; seed++) {
            static ptw_state_st ring;
            const unsigned from = 480u + seed * 7u, to = from + 20u, again = to + 75u;
            const sim_room_t r = { 4, 250000, k[i].per10, k[i].stay, 20, SIM_ROTATE_MODELS,
                                   from, to, again + 25u, true, false };
            sim_out_t o;
            ptw_reset(&ring, 5000);
            ptw_arm(&ring, "rf.rival", "Rival");
            g_sim_ring = &ring;
            g_sim_episodes = g_sim_second_ms = 0;
            g_sim_again_s = again;
            rival_sim(&r, seed * 7919u, &o);
            g_sim_ring = NULL;
            g_sim_again_s = 0;
            told += (g_sim_episodes >= 2u) ? 1u : 0u;
            in_time += (g_sim_episodes >= 2u && g_sim_second_ms >= again * 1000u &&
                        g_sim_second_ms <= again * 1000u + 12000u) ? 1u : 0u;
        }
        CHECK(told >= 11u, "%s: the second run is a second attack in %u of 12", k[i].what,
              told);
        CHECK(in_time >= 10u, "%s: and said within twelve seconds of it in %u of 12",
              k[i].what, in_time);
    }
}

/* THE RULE'S OWN CLOCKWORK, WITH NO RING IN THE WAY. The rooms above cannot
 * tell a keen lead's wait from no wait at all: the fixture's ring hands the
 * radio over no more than once in fifteen seconds whatever it is asked. On
 * a device the engine is the only thing that knows a look was wasted, so
 * here it is alone: three accessories in a room, strangers sending what the
 * story says, and every look finding nothing, because nothing is sent
 * while one is going on.
 *
 *   - strangers with the room's own three models: a lead, a look, nothing,
 *     and the next such lead WAITS (the old rule, and the twin of the next);
 *   - strangers rotating fourteen models: keen - asks inside that wait, and
 *     GOES ON asking if nobody answers: what a lead shows while it is free
 *     to ask is not taken for the room, however long the ring is busy;
 *   - still rotating after a look found nothing: waits PRV_KEEN_GAP_US, no
 *     less, and then asks;
 *   - and after that look: the wait is doubled, and inside it the windows
 *     are taken for the room, since two looks have said that is all they
 *     are. Sixteen models is what this room wears now. Nothing is keen;
 *   - and somewhere else: fourteen models are news again. What the room
 *     wears is the last window of it, so what the last room wore is not
 *     held against this one for longer than that;
 *   - and a look that SEES it forgives the keen wait with the others: after
 *     an attack, a keen lead owes nothing for looks wasted before it. */
typedef struct {
    prv_state_t s;
    prv_verdict_t v, shown;
    uint64_t t, room_next[14], spam_next;
    unsigned room; /* how many of the room's own accessories are switched on */
    unsigned n, hz;
    bool rotate, on_turn;
    bool seen; /* the strangers go on sending while a look is going on */
} keen_t;

/* Run to `until` - or, with `to_the_ask`, to the first judgement that asks
 * for the radio - heard as the device hears: its own scan on a look, a
 * tenth of the air otherwise. The time of that judgement, or 0; and whether
 * any judgement was IN USE. */
static uint64_t keen_run(keen_t *k, uint64_t until, bool to_the_ask, bool *said)
{
    uint64_t asked = 0;
    uint8_t alen = 0;
    for (; k->t < until; k->t += 1000ull) {
        for (unsigned i = 0; i < k->room; i++) { /* the room: each four times a second */
            if (k->t >= k->room_next[i]) {
                if (sim_heard(k->t, k->on_turn)) {
                    const uint8_t a[6] = { 0x5C, 0x1B, 0xF4, 0xAA, 0x00, (uint8_t)i };
                    prv_observe_ble_adv(&k->s, a, NULL,
                                        apple_pair((uint8_t)(0x30u + i), &alen), alen,
                                        (int8_t)(-50 - (int)(i % 6u) * 6), k->t);
                }
                k->room_next[i] = k->t + 250000ull + sim_rnd() % 10000u;
            }
        }
        if (k->hz && (!k->on_turn || k->seen) && k->t >= k->spam_next) {
            if (sim_heard(k->t, k->on_turn)) {
                const uint8_t a[6] = { 0x02, 0x59, 0, (uint8_t)(k->n >> 8), (uint8_t)k->n, 0x03 };
                const uint8_t m = k->rotate ? (uint8_t)(1u + k->n % 14u)
                                            : (uint8_t)(0x30u + k->n % 3u);
                prv_observe_ble_adv(&k->s, a, NULL, apple_pair(m, &alen), alen,
                                    (int8_t)(-45 - (int)(k->n % 30u)), k->t);
            }
            k->n++;
            k->spam_next = k->t + 1000000ull / k->hz + sim_rnd() % 10000u;
        }
        if (k->t % 250000ull == 0) {
            prv_listen(&k->s, 250000ull);
            prv_evaluate(&k->s, k->t, &k->v);
            prv_settle(&k->s, &k->shown, k->t, &k->v);
            k->shown = k->v;
            if (said && k->v.band >= PRV_BAND_ACTIVE) {
                *said = true;
            }
            if (k->v.ask_turn && !asked) {
                asked = k->t;
                if (to_the_ask) {
                    k->t += 1000ull;
                    return asked;
                }
            }
        }
    }
    return asked;
}

/* A look, five and a half seconds of it, in which nothing is sent (unless
 * `seen` says the strangers go on). */
static void keen_look(keen_t *k)
{
    prv_turn_begin(&k->s, k->t);
    k->on_turn = true;
    (void)keen_run(k, k->t + 5500000ull, false, NULL);
    prv_turn_end(&k->s, k->t, 200);
    k->on_turn = false;
}

static void test_rival_a_keen_lead_has_a_wait_of_its_own(void)
{
    banner("rival: a keen lead a look does not bear out waits, and the room is learned");
    static keen_t k;
    bool said = false;
    memset(&k, 0, sizeof k);
    g_sim_lcg = 20261223u;
    prv_reset(&k.s);
    prv_turn_end(&k.s, T0, 200);
    k.t = T0;
    /* Fourteen accessories live here. Eleven of them are put away after
     * half a minute, and come out again once, further down. */
    k.room = 14;
    (void)keen_run(&k, k.t + 30000000ull, false, NULL);
    k.room = 3;

    /* The room alone, long enough to be known. */
    uint64_t asked = keen_run(&k, k.t + 50000000ull, false, &said);
    CHECK(!asked, "the room alone asks for nothing");

    /* Strangers wearing what the room wears: the crowd's lead. */
    k.hz = 20;
    k.rotate = false;
    asked = keen_run(&k, k.t + 40000000ull, true, &said);
    CHECK(asked != 0, "strangers in the room's own models are a lead, and it asks");
    keen_look(&k);
    const uint64_t t1 = k.t;
    asked = keen_run(&k, t1 + 29000000ull, false, &said);
    CHECK(!asked, "a look found nothing: the same lead waits (asked %u ms after it)",
          asked ? (unsigned)((asked - t1) / 1000ull) : 0u);
    /* ...and once more, so that the wait is a minute and there is room in
     * it for what follows. */
    asked = keen_run(&k, t1 + 40000000ull, true, &said);
    CHECK(asked != 0, "and asks again when thirty seconds are up");
    keen_look(&k);
    const uint64_t t1b = k.t;

    /* The same strangers, now rotating fourteen models. Inside that wait. */
    k.rotate = true;
    asked = keen_run(&k, t1b + 15000000ull, true, &said);
    CHECK(asked != 0, "a lead with models the room never wore does not wait with it");
    /* Nobody answers for twenty-five seconds: longer than a window of the
     * room. It is still asking at the end of them. */
    (void)keen_run(&k, k.t + 25000000ull, false, &said);
    CHECK(k.t < t1b + 55000000ull && k.v.ask_turn,
          "unanswered for 25 s, it still asks (%u s after the look, asking %d)",
          (unsigned)((k.t - t1b) / 1000000ull), (int)k.v.ask_turn);
    keen_look(&k);
    const uint64_t t2 = k.t;

    /* That look found nothing too. Its own wait, to the second. */
    asked = keen_run(&k, t2 + PRV_KEEN_GAP_US - 500000ull, false, &said);
    CHECK(!asked, "a keen look found nothing: the next waits (asked %u ms after it)",
          asked ? (unsigned)((asked - t2) / 1000ull) : 0u);
    asked = keen_run(&k, t2 + PRV_KEEN_GAP_US + 2000000ull, true, &said);
    CHECK(asked != 0, "and asks when %u s are up", (unsigned)(PRV_KEEN_GAP_US / 1000000ull));
    keen_look(&k);
    const uint64_t t3 = k.t;

    /* Twice wasted. Twice the wait - and by the end of it this is what the
     * room wears, so nothing asks when it is up either. The crowd's own
     * lead would ask again two minutes after the look; not before. */
    asked = keen_run(&k, t3 + 100000000ull, false, &said);
    CHECK(!asked, "two looks found nothing: it is the room now (asked %u ms after)",
          asked ? (unsigned)((asked - t3) / 1000ull) : 0u);

    /* SOMEWHERE ELSE. The strangers stop, for long enough that the windows
     * have forgotten them, and the device is told the room is a new one
     * (prv_new_room). The wait the crowd's lead earned is still running:
     * four minutes from that last look. And the room is learned afresh, a
     * window at a time, from the lead that is waiting: three models. */
    k.hz = 0;
    (void)keen_run(&k, k.t + 25000000ull, false, &said);
    prv_new_room(&k.s, k.t);
    k.hz = 20;
    k.rotate = false;
    asked = keen_run(&k, k.t + 50000000ull, false, &said);
    CHECK(!asked, "in the new room the crowd's lead is still waiting (asked %u ms after)",
          asked ? (unsigned)((asked - t3) / 1000ull) : 0u);
    /* Fourteen models, which the LAST room came to wear and this one never
     * has, are news here. */
    k.rotate = true;
    asked = keen_run(&k, k.t + 15000000ull, true, &said);
    CHECK(asked != 0 && k.t < t3 + 230000000ull,
          "what the last room wore is not held against this one");
    keen_look(&k); /* nothing again: the keen wait is a minute now */
    CHECK(!said, "and none of it, so far, was ever called IN USE");

    /* A LOOK THAT SEES IT FORGIVES THE KEEN WAIT, as it forgives the others.
     * The ring's own turn comes round with the strangers still sending. */
    k.seen = true;
    keen_look(&k);
    k.seen = false;
    CHECK(k.v.band >= PRV_BAND_ACTIVE, "a look that sees it calls it (band %d)",
          (int)k.v.band);
    /* It stops, and is let go. Then the crowd's lead again, worn out three
     * times over: two minutes of the room's own three models, which is
     * what the room wears once more. */
    k.hz = 0;
    (void)keen_run(&k, k.t + 30000000ull, false, NULL);
    CHECK(k.v.band < PRV_BAND_ACTIVE, "and it is let go when it stops");
    k.hz = 20;
    k.rotate = false;
    uint64_t t9 = 0;
    for (unsigned look = 0; look < 3u; look++) {
        asked = keen_run(&k, k.t + 125000000ull, true, NULL);
        CHECK(asked != 0, "the crowd's lead asks, look %u", look + 1u);
        keen_look(&k);
        t9 = k.t;
    }
    /* Five seconds after the third of those looks, with two minutes of the
     * crowd's wait to run: fourteen models. The minute's keen wait from
     * before the attack would hold it until the minute was up. */
    (void)keen_run(&k, t9 + 5000000ull, false, NULL);
    k.rotate = true;
    asked = keen_run(&k, t9 + 25000000ull, true, NULL);
    CHECK(asked != 0, "after an attack was seen, a keen lead owes no old wait");

    /* AND SO DOES TIME. Another day: the crowd's lead and one look, a keen
     * lead and two, all for nothing; the keen wait stands at half a minute.
     * Then eleven minutes of the crowd and nothing else, its lead asking
     * when its own wait lets it and each look finding nothing. */
    memset(&k, 0, sizeof k);
    prv_reset(&k.s);
    prv_turn_end(&k.s, T0, 200);
    k.t = T0;
    k.room = 3;
    (void)keen_run(&k, k.t + 50000000ull, false, NULL);
    k.hz = 20;
    asked = keen_run(&k, k.t + 40000000ull, true, NULL);
    CHECK(asked != 0, "another day: the crowd's lead asks");
    keen_look(&k);
    k.rotate = true;
    for (unsigned look = 0; look < 2u; look++) {
        asked = keen_run(&k, k.t + 28000000ull, true, NULL);
        CHECK(asked != 0, "another day: the keen lead asks, look %u", look + 1u);
        keen_look(&k);
    }
    k.rotate = false;
    const uint64_t crowd_until = k.t + 660000000ull;
    unsigned crowd_looks = 0;
    while (k.t < crowd_until) {
        if (keen_run(&k, crowd_until, true, NULL)) {
            keen_look(&k);
            crowd_looks++;
        }
    }
    CHECK(crowd_looks >= 1u && crowd_looks <= 5u,
          "eleven minutes of the crowd cost %u looks", crowd_looks);
    /* One more of the crowd's looks, and five seconds after it the fourteen
     * models are back. The old half minute would hold them until half a
     * minute after that look; the crowd's own wait, for minutes. */
    asked = keen_run(&k, k.t + 600000000ull, true, NULL);
    CHECK(asked != 0, "the crowd's lead asks once more");
    keen_look(&k);
    const uint64_t tq = k.t;
    (void)keen_run(&k, tq + 5000000ull, false, NULL);
    k.rotate = true;
    asked = keen_run(&k, tq + 25000000ull, true, NULL);
    CHECK(asked != 0, "a keen look wasted eleven minutes ago is not held against this one");

    /* A LOOK THAT FOUND NOTHING SAW THE ROOM. The keen lead gets its look,
     * and the look, finding no attack, happens to see all fourteen of the
     * accessories that live here: eleven had been put away. Fourteen is
     * what the room wears, at once, and sixteen is not news in it. */
    memset(&k, 0, sizeof k);
    prv_reset(&k.s);
    prv_turn_end(&k.s, T0, 200);
    k.t = T0;
    k.room = 14;
    (void)keen_run(&k, k.t + 30000000ull, false, NULL);
    k.room = 3;
    (void)keen_run(&k, k.t + 50000000ull, false, NULL);
    k.hz = 20;
    for (unsigned look = 0; look < 2u; look++) {
        asked = keen_run(&k, k.t + 45000000ull, true, NULL);
        CHECK(asked != 0, "a third day: the crowd's lead asks, look %u", look + 1u);
        keen_look(&k);
    }
    k.rotate = true;
    asked = keen_run(&k, k.t + 20000000ull, true, NULL);
    CHECK(asked != 0, "a third day: the keen lead asks inside the crowd's minute");
    k.room = 14;
    keen_look(&k);
    k.room = 3;
    CHECK(k.v.band < PRV_BAND_ACTIVE, "fourteen accessories at home are not an attack");
    const uint64_t th = k.t;
    asked = keen_run(&k, th + 28000000ull, false, NULL);
    CHECK(!asked, "the look saw the room wearing fourteen: no second look (asked %u ms after)",
          asked ? (unsigned)((asked - th) / 1000ull) : 0u);
}

/* THE SAME FOR A FLOOD OF BARE ADDRESSES, which is counted in other windows
 * than pairing prompts are: let go eight seconds after the last of it, and
 * nothing left in those windows for the next judgement to call a lead. */
static void test_rival_a_bare_flood_is_let_go_too(void)
{
    banner("rival: a flood of addresses with no payload is let go the same way");
    static prv_state_t s;
    prv_verdict_t v, shown;
    unsigned n = 0;
    memset(&shown, 0, sizeof shown);
    prv_reset(&s);
    prv_turn_end(&s, T0, 200);
    uint64_t t = T0;
    for (; t < T0 + 10000000ull; t += 250000ull) { /* the room is known */
        prv_listen(&s, 250000ull);
        prv_evaluate(&s, t, &v);
        prv_settle(&s, &shown, t, &v);
        shown = v;
    }
#define FLOOD_ONE(at) do { \
        const uint8_t a_[6] = { 0x02, 0x58, 0, (uint8_t)(n >> 8), (uint8_t)n, 0x07 }; \
        prv_observe_ble_adv(&s, a_, NULL, NULL, 0, (int8_t)(-50 + (int)(n % 3u)), (at)); \
        n++; \
    } while (0)
    prv_turn_begin(&s, t);
    for (; t < T0 + 15000000ull; t += 1000ull) {
        if (t % 12500ull == 0) FLOOD_ONE(t);
        if (t % 250000ull == 0) {
            prv_listen(&s, 250000ull);
            prv_evaluate(&s, t, &v);
            prv_settle(&s, &shown, t, &v);
            shown = v;
        }
    }
    CHECK(v.band == PRV_BAND_ACTIVE && (v.notes & (PRV_NOTE_SPAM | PRV_NOTE_COHERENT)),
          "the fixture is a flood (band %d, notes 0x%x)", (int)v.band, (unsigned)v.notes);
    prv_turn_end(&s, t, 200);

    /* Overheard for twenty seconds, sixteen new addresses a second. */
    unsigned not_active = 0;
    uint64_t last_heard = 0;
    for (; t < T0 + 35000000ull; t += 1000ull) {
        if (t % 62500ull == 31000ull) {
            FLOOD_ONE(t);
            last_heard = t;
        }
        if (t % 250000ull == 0) {
            prv_listen(&s, 250000ull);
            prv_evaluate(&s, t, &v);
            prv_settle(&s, &shown, t, &v);
            shown = v;
            if (v.band != PRV_BAND_ACTIVE) not_active++;
        }
    }
    CHECK(not_active == 0, "overheard, the flood stands (%u judgements without it)", not_active);

    /* It stops. */
    unsigned late = 0, led = 0, asked = 0;
    for (; t < T0 + 60000000ull; t += 250000ull) {
        prv_listen(&s, 250000ull);
        prv_evaluate(&s, t, &v);
        prv_settle(&s, &shown, t, &v);
        shown = v;
        if (t - last_heard >= 9000000ull && v.band == PRV_BAND_ACTIVE) late++;
        if (v.notes & PRV_NOTE_LEAD) led++;
        if (v.ask_turn) asked++;
    }
    CHECK(late == 0, "nine seconds after the last address it is over (%u still IN USE)", late);
    CHECK(led == 0 && asked == 0,
          "and what it left in the windows is no lead (%u) and asks for nothing (%u)",
          led, asked);
#undef FLOOD_ONE
}

/* ONE ADDRESS HAMMERING HAS NO TELL. It draws no new address and changes
 * nothing about what it claims to be, so there is nothing whose absence
 * could say it had stopped - and the rule above must leave it alone, even
 * when two strangers happened to walk in while it was being called. */
static void test_rival_a_hammer_is_not_let_go_for_want_of_strangers(void)
{
    banner("rival: one address hammering stands with no new address in sight");
    static prv_state_t s;
    prv_verdict_t v, shown;
    uint8_t alen = 0;
    memset(&shown, 0, sizeof shown);
    prv_reset(&s);
    prv_turn_end(&s, T0, 200);
    static const uint8_t hammer[6] = { 0x02, 0x55, 9, 9, 9, 9 };
    const uint8_t *p = apple_pair(0x0B, &alen);

    uint64_t t = T0 + 1000000ull;
    prv_turn_begin(&s, t);
    for (; t < T0 + 7000000ull; t += 1000ull) {
        if (t % 25000ull == 0) prv_observe_ble_adv(&s, hammer, NULL, p, alen, -40, t);
        if (t % 250000ull == 0) {
            prv_listen(&s, 250000ull);
            prv_evaluate(&s, t, &v);
            prv_settle(&s, &shown, t, &v);
            shown = v;
        }
    }
    CHECK(v.band == PRV_BAND_ACTIVE && v.pair_worst_addr >= PRV_SPAM_PAIR_RATE,
          "the fixture is a hammer (band %d, busiest address %u)", (int)v.band,
          (unsigned)v.pair_worst_addr);
    prv_turn_end(&s, t, 200);

    /* Overheard for forty seconds, eight a second. Two strangers in the
     * first of them, then nobody new at all. */
    unsigned not_active = 0, stale_clock = 0;
    for (; t < T0 + 47000000ull; t += 1000ull) {
        if (t % 125000ull == 0) prv_observe_ble_adv(&s, hammer, NULL, p, alen, -40, t);
        if (t == T0 + 7300000ull || t == T0 + 7600000ull) {
            const uint8_t a[6] = { 0x02, 0x56, 0, 0, 0, (uint8_t)(t / 100000ull) };
            prv_observe_ble_adv(&s, a, NULL, apple_pair(0x03, &alen), alen, -70, t);
        }
        if (t % 250000ull == 0) {
            prv_listen(&s, 250000ull);
            prv_evaluate(&s, t, &v);
            prv_settle(&s, &shown, t, &v);
            shown = v;
            if (v.band != PRV_BAND_ACTIVE) not_active++;
            if (t - v.active_us > 500000ull) stale_clock++;
        }
    }
    CHECK(not_active == 0,
          "forty seconds of hammering overheard: let go on %u judgements", not_active);
    /* And the ring's clock is wound by every judgement that still holds
     * it. A hammer has no tell to date it by: the strangers who walked in
     * forty seconds ago are not when it was last heard. */
    CHECK(stale_clock == 0,
          "the ring's clock ran behind a hammer on %u judgements", stale_clock);
}

/* OPENED BY HAND, IT HAS TO LET GO BY ITSELF. Found on the device, 2026-12-22:
 * with the lens open on the glass the first attack was called in a second and
 * a half, and the second never. A finding was kept until its turn ended, and a
 * lens opened by hand has a turn that does not end: IN USE stood until
 * somebody left the page, so the next attack was the one already told. */
static void test_rival_a_lens_held_open_lets_go(void)
{
    banner("rival: opened by hand, an attack that stops is over and the next is new");
    static const int kinds[] = { SIM_ROTATE_MODELS, SIM_ONE_MODEL, SIM_ONE_ADDRESS };
    static ptw_state_st ring;
    g_sim_by_hand = true;
    g_sim_ring = &ring;
    for (unsigned k = 0; k < sizeof kinds / sizeof kinds[0]; k++) {
        for (uint32_t seed = 1; seed <= 3; seed++) {
            sim_out_t o;

            /* Two hundred seconds of it, without a break: one attack, and
             * the finding never wavers. */
            ptw_reset(&ring, 5000);
            ptw_arm(&ring, "rf.rival", "Rival");
            g_sim_episodes = g_sim_second_ms = 0;
            g_sim_again_s = 0;
            const sim_room_t one = { 3, 250000, 0, 0, 20, kinds[k], 30, 230, 240,
                                     true, false };
            rival_sim(&one, seed * 104729u, &o);
            CHECK(g_sim_episodes == 1u && o.gaps <= 1u,
                  "kind %d #%u: one long run is one attack (%u, let go %u times)",
                  kinds[k], (unsigned)seed, g_sim_episodes, o.gaps);
            CHECK(o.last_alarm_ms <= 240000u - 1000u,
                  "kind %d #%u: ten seconds after it stops it is over (last said %u ms)",
                  kinds[k], (unsigned)seed, o.last_alarm_ms);

            /* Ten seconds on, thirty off, and on again. */
            ptw_reset(&ring, 5000);
            ptw_arm(&ring, "rf.rival", "Rival");
            g_sim_episodes = g_sim_second_ms = 0;
            g_sim_again_s = 70;
            const sim_room_t two = { 3, 250000, 0, 0, 20, kinds[k], 30, 40, 90,
                                     true, false };
            rival_sim(&two, seed * 104729u, &o);
            CHECK(g_sim_episodes == 2u, "kind %d #%u: two runs are two attacks (%u)",
                  kinds[k], (unsigned)seed, g_sim_episodes);
            CHECK(g_sim_second_ms >= 70000u && g_sim_second_ms <= 74000u,
                  "kind %d #%u: the second is said %d ms after it began", kinds[k],
                  (unsigned)seed, (int)g_sim_second_ms - 70000);
        }
    }
    g_sim_by_hand = false;
    g_sim_ring = NULL;
    g_sim_again_s = 0;
}

/* And how long it holds on for, to the judgement: one whole window without
 * seeing it, counted from the last sighting or from the start of the turn. */
static void test_rival_how_long_a_finding_is_held(void)
{
    banner("rival: a finding is held for one window unseen, no more and no less");
    static prv_state_t s;
    prv_verdict_t v, shown;
    uint8_t alen = 0;
    memset(&shown, 0, sizeof shown);
    prv_reset(&s);
    prv_turn_end(&s, T0, 200);

    /* Called on a turn, then silence on that same turn. */
    uint64_t t = T0 + 1000000ull, seen = 0, gone = 0;
    prv_turn_begin(&s, t);
    for (unsigned n = 0; t < T0 + 20000000ull; t += 50000ull, n++) {
        if (t < T0 + 6000000ull) {
            const uint8_t a[6] = { 0x02, 0x52, 0, 0, (uint8_t)n, 0x09 };
            const uint8_t *p = apple_pair((uint8_t)(1u + n % 14u), &alen);
            prv_observe_ble_adv(&s, a, NULL, p, alen, -42, t);
        }
        prv_evaluate(&s, t, &v);
        if (v.families & PRV_FAM_ACTIVE) {
            seen = t;
        }
        prv_settle(&s, &shown, t, &v);
        shown = v;
        if (seen && !gone && v.band < PRV_BAND_ACTIVE) {
            gone = t;
        }
    }
    CHECK(seen && gone - seen == PRV_SPAM_WINDOW_US,
          "on a turn: held %u ms past the last sighting",
          (unsigned)((gone - seen) / 1000ull));

    /* Called, handed back, and unseen for a second and a half of what is
     * overheard when the next turn starts. That turn has a window to look
     * in before the finding may fall. */
    t += 1000000ull;
    prv_turn_end(&s, t, 200);
    s.confirmed = true;
    s.raw_us = prv_heard_at(&s, t);
    shown.families = PRV_FAM_ACTIVE;
    shown.band = PRV_BAND_ACTIVE;
    const uint64_t begin = t + 7500000ull;
    prv_turn_begin(&s, begin);
    gone = 0;
    for (t = begin; t < begin + 8000000ull && !gone; t += 50000ull) {
        prv_evaluate(&s, t, &v);
        prv_settle(&s, &shown, t, &v);
        shown = v;
        if (v.band < PRV_BAND_ACTIVE) {
            gone = t;
        }
    }
    CHECK(gone && gone - begin == PRV_SPAM_WINDOW_US,
          "a new turn: held %u ms into it", gone ? (unsigned)((gone - begin) / 1000ull) : 0u);

    /* What no turn ever called is not held at all, whatever is on show. */
    prv_reset(&s);
    prv_turn_begin(&s, T0);
    prv_evaluate(&s, T0 + 50000ull, &v);
    shown.families = PRV_FAM_ACTIVE;
    shown.band = PRV_BAND_ACTIVE;
    prv_settle(&s, &shown, T0 + 50000ull, &v);
    CHECK(v.band < PRV_BAND_ACTIVE, "never called, so not held");
}

/* A CROWD MUST NOT HIDE AN ATTACK. Found in the simulator, 2026-12-22: with
 * forty-eight accessories in range and strangers coming and going, spam at
 * fifty a second was never called from the ring and stood for seconds when the
 * lens was open, though the same spam at twenty a second was. The crowd held
 * most of the address table and the spammer pushed itself out of the rest. And
 * a flood of rotating names was not called there at any speed, because no
 * radio is most of a crowd. */
static void test_rival_a_crowd_does_not_hide_an_attack(void)
{
    banner("rival: fast spam is called in a crowd, and the crowd alone is not");
    static const struct { int kind; unsigned hz; const char *what; } spam[] = {
        { SIM_ROTATE_MODELS, 50, "models, 50 a second" },
        { SIM_ONE_MODEL,     50, "one model, 50 a second" },
        { SIM_ONE_MODEL,    100, "one model, 100 a second" },
        { SIM_NAMES,         20, "names, 20 a second" },
        { SIM_NAMES,         50, "names, 50 a second" },
    };
    g_sim_ring = NULL;
    g_sim_again_s = 0;
    for (int hand = 0; hand < 2; hand++) {
        g_sim_by_hand = (hand != 0);
        for (uint32_t seed = 1; seed <= 3; seed++) {
            sim_out_t o;
            for (unsigned k = 0; k < sizeof spam / sizeof spam[0]; k++) {
                const sim_room_t r = { 8, 250000, 20, 20, spam[k].hz, spam[k].kind,
                                       40, 80, 80, true, false };
                rival_sim(&r, seed * 15485863u, &o);
                /* Open, it is judged at once. From the ring it waits for a
                 * turn, as in any room: seconds usually, half a minute at
                 * worst. */
                CHECK(o.first_alarm_ms >= 40000u &&
                      o.first_alarm_ms <= 40000u + (hand ? 5000u : 30000u),
                      "%s, %s #%u: said %d ms after it began", spam[k].what,
                      hand ? "by hand" : "the ring", (unsigned)seed,
                      (int)o.first_alarm_ms - 40000);
            }
            const sim_room_t calm = { 8, 250000, 20, 20, 0, 0, 0, 0, 80, true, false };
            rival_sim(&calm, seed * 15485863u, &o);
            CHECK(o.alarm == 0u, "nobody spamming, %s #%u: %u false judgements",
                  hand ? "by hand" : "the ring", (unsigned)seed, o.alarm);
        }
    }
    g_sim_by_hand = false;
}

/* AND A HALL FULL OF EARBUDS IS NOT SPAM. More accessories than the address
 * table held were pushed out and came back as new ones, each heard once and
 * gone, which is what a spammer's addresses look like: the alarm stood for as
 * long as the hall was full. Judged from half a minute after power-on. Before
 * that a slow accessory really is new, and heard once a second it can still
 * look dropped; that is not solved here. */
static void test_rival_a_hall_of_accessories_is_not_spam(void)
{
    banner("rival: ninety slow accessories fit in the table, and once met are not spam");
    g_sim_ring = NULL;
    g_sim_again_s = 0;
    for (int hand = 0; hand < 2; hand++) {
        g_sim_by_hand = (hand != 0);
        for (uint32_t seed = 1; seed <= 3; seed++) {
            sim_out_t o;
            const sim_room_t hall = { 90, 1100000, 0, 0, 0, 0, 0, 0, 90, true, false };
            rival_sim(&hall, seed * 15485863u, &o);
            CHECK(o.last_alarm_ms < 30000u, "%s #%u: still called %u ms after power-on",
                  hand ? "by hand" : "the ring", (unsigned)seed, o.last_alarm_ms);
        }
    }
    g_sim_by_hand = false;
}

/* The two shares, to the address. The room is a hall: twenty-five phones heard
 * all the time at every level, and twenty-five heard once in seven seconds from
 * the back row, all at one level and with names of their own. Those are known,
 * so they are nobody's strangers, though they are as seldom heard as a flood's
 * addresses and there are more of them. */
static void test_rival_strangers_are_judged_among_strangers(void)
{
    banner("rival: one level holding most of the STRANGERS is one radio");
    static prv_state_t s;
    static const struct { bool hall; unsigned one_level, elsewhere; bool attack; const char *why; } k[] = {
        { true,  14, 0, true,  "a hall, and fourteen strangers at one level" },
        { true,  13, 0, false, "a hall, and thirteen" },
        { true,  16, 4, true,  "a hall, sixteen of twenty strangers: four fifths" },
        { true,  16, 5, false, "a hall, sixteen of twenty-one: people walking past" },
        { true,   0, 0, false, "the hall by itself" },
        { false, 14, 0, true,  "an empty room and fourteen" },
        { false, 13, 0, false, "an empty room and thirteen" },
    };
    static const char *const names[5] = { "Watch", "Buds", "Tab", "TV", "Band" };
    for (unsigned c = 0; c < sizeof k / sizeof k[0]; c++) {
        prv_verdict_t v;
        uint64_t t = T0;
        prv_reset(&s);
        prv_new_room(&s, t);
        const unsigned n = k[c].one_level + k[c].elsewhere;
        /* Twenty-one seconds of the room, and the strangers in the last two. */
        for (unsigned step = 0; step < 2100; step++, t += 10000ull) {
            if (k[c].hall && step % 2u == 0u) {
                const unsigned i = (step / 2u) % 25u;
                const uint8_t a[6] = { 0x5C, 0x20, 0, 0, 0, (uint8_t)i };
                prv_observe_ble_adv(&s, a, NULL, NULL, 0, (int8_t)(-40 - (int)i * 2), t);
            }
            if (k[c].hall && step % 28u == 1u) {
                const unsigned i = (step / 28u) % 25u;
                const uint8_t a[6] = { 0x5C, 0x21, 0, 0, 0, (uint8_t)i };
                prv_observe_ble_adv(&s, a, names[i % 5u], NULL, 0, (int8_t)(-80 - (int)(i % 3u)), t);
            }
            if (step >= 1900u && (step - 1900u) % 8u == 3u && (step - 1900u) / 8u < n) {
                const unsigned i = (step - 1900u) / 8u;
                const uint8_t a[6] = { 0x02, 0x99, 0, 0, 0, (uint8_t)i };
                prv_observe_ble_adv(&s, a, NULL, NULL, 0,
                                    i < k[c].one_level ? (int8_t)-55
                                    : (int8_t)(-62 - (int)(i - k[c].one_level) * 8), t);
            }
        }
        prv_evaluate(&s, t, &v);
        CHECK(((v.families & PRV_FAM_ONE_RADIO) != 0) == k[c].attack, "%s: %s", k[c].why,
              prv_band_name(v.band));
        if (k[c].attack) {
            CHECK(v.cohere_addrs == k[c].one_level && v.cohere_rssi == -55,
                  "%s: that level is the one shown (%u at %d)", k[c].why,
                  v.cohere_addrs, (int)v.cohere_rssi);
            CHECK(!(v.notes & PRV_NOTE_MANY_NAMES), "the hall's names are not its names");
        }
    }
}

/* HOW SOON, AND HOW SHORT A BURST. Reported from the device, 2026-12-22: an
 * attack was started and took a while to be said. Asked for only by a full
 * lead and through a scan opened every 100 ms, half of the attacks at ten a
 * second took 13 s and one in ten took 36. A hint asks first; the turn still
 * judges. A three-second burst is still missed more often than not: it can
 * be over before the turn has heard enough of it, and that is said here
 * rather than hidden. */
static void test_rival_a_hint_asks_sooner(void)
{
    banner("rival: spam is called within seconds, and most five-second bursts are caught");
    static const struct { unsigned hz, secs, by_ms, in_time, caught; } k[] = {
        { 20, 60, 7000, 36, 40 }, { 10, 60, 10000, 36, 40 },
        { 20, 5, 7000, 24, 24 },  { 20, 3, 6000, 5, 5 },
    };
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
        unsigned in_time = 0, caught = 0;
        for (uint32_t seed = 1; seed <= 40; seed++) {
            const unsigned from = 30u + seed; /* anywhere in the lap */
            const sim_room_t r = { 3, 250000, 0, 0, k[i].hz, SIM_ROTATE_MODELS, from,
                                   from + k[i].secs, from + k[i].secs + 10u, true, false };
            sim_out_t o;
            rival_sim(&r, seed * 104729u, &o);
            CHECK(!o.first_alarm_ms || o.first_alarm_ms >= from * 1000u,
                  "nothing is said before it begins");
            if (o.first_alarm_ms) {
                caught++;
                in_time += (o.first_alarm_ms <= from * 1000u + k[i].by_ms) ? 1u : 0u;
            }
        }
        CHECK(in_time >= k[i].in_time, "%u/s for %u s: %u of 40 called within %u ms",
              k[i].hz, k[i].secs, in_time, k[i].by_ms);
        CHECK(caught >= k[i].caught, "%u/s for %u s: %u of 40 caught", k[i].hz,
              k[i].secs, caught);
    }

    /* A hint is not shown, and one that was wrong waits. */
    static prv_state_t s;
    prv_verdict_t v;
    uint8_t alen = 0, a[6] = { 0x02, 0, 0, 0, 0, 0 };
    const uint8_t *p = apple_pair(0x0B, &alen);
    prv_reset(&s);
    uint64_t t = T0;
    prv_turn_end(&s, t, 200);
    for (unsigned round = 0; round < 3u; round++) {
        for (unsigned i = 0; i < PRV_HINT_ADDRS; i++) {
            a[4] = (uint8_t)round;
            a[5] = (uint8_t)i;
            prv_observe_ble_adv(&s, a, NULL, p, alen, -45, t + i * 300000ull);
        }
        t += 2000000ull;
        prv_evaluate(&s, t, &v);
        prv_settle(&s, NULL, t, &v);
        CHECK(v.band == PRV_BAND_QUIET && v.score == 0 && !(v.notes & PRV_NOTE_LEAD),
              "a hint shows nothing");
        CHECK(v.ask_turn == (round != 1u), "round %u: asks %d", round, (int)v.ask_turn);
        if (v.ask_turn) { /* a whole turn, and nothing in it */
            prv_turn_begin(&s, t + 500000ull);
            t += 5500000ull;
            prv_evaluate(&s, t, &v);
            prv_settle(&s, NULL, t, &v);
            CHECK(!v.ask_turn && v.band == PRV_BAND_QUIET, "and the turn finds nothing");
            prv_turn_end(&s, t, 200);
            t += 30000000ull; /* too soon to ask again */
        } else {
            t += PRV_HINT_GAP_US;
        }
    }
}

static void test_rival_a_lead_is_not_an_alarm(void)
{
    banner("rival: what is only overheard can ask for a turn and can never alarm");

    /* NOBODY IS DOING ANYTHING IN ANY OF THESE. Fifteen minutes each. */
    static const struct { const char *what; sim_room_t r; unsigned max_grabs; } k[] = {
        { "three accessories", { 3, 250000, 0, 0, 0, 0, 0, 0, 900, true, false }, 0 },
        { "twelve accessories", { 12, 250000, 0, 0, 0, 0, 0, 0, 900, true, false }, 0 },
        { "sixteen chatty ones", { 16, 100000, 0, 0, 0, 0, 0, 0, 900, true, false }, 0 },
        /* Slow advertisers are heard so rarely through a tenth of the air
         * that a known one can look new: worth one look, never an alarm. */
        { "sixteen slow ones", { 16, 1000000, 0, 0, 0, 0, 0, 0, 900, true, false }, 2 },
        { "thirty accessories", { 30, 200000, 0, 0, 0, 0, 0, 0, 900, true, false }, 0 },
        /* THE ONES TIME-STRETCHING ALONE GETS WRONG. Strangers walking
         * through: the world keeps wall time, so twenty seconds of them fold
         * into one four-second window of heard time, each heard once or
         * twice and then gone - address churn, by every count this engine
         * has. Measured before the turn was made the judge: an alarm on half
         * of all judgements. */
        { "a stranger a second", { 4, 250000, 10, 20, 0, 0, 0, 0, 900, true, false }, 3 },
        { "a concourse: 2.5 a second", { 4, 250000, 25, 10, 0, 0, 0, 0, 900, true, false }, 3 },
        { "a platform: 4 a second, 8 s each", { 4, 250000, 40, 8, 0, 0, 0, 0, 900, true, false }, 3 },
        { "a train passing: 6 a second, 4 s each", { 4, 250000, 60, 4, 0, 0, 0, 0, 900, true, false }, 3 },
    };
    unsigned leads_seen = 0;
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
        for (uint32_t seed = 1; seed <= 3; seed++) {
            sim_out_t o;
            rival_sim(&k[i].r, seed * 7919u, &o);
            CHECK(o.alarm == 0, "%s #%u: alarmed on %u of %u judgements", k[i].what,
                  (unsigned)seed, o.alarm, o.ticks);
            /* ...and the looks it costs are bounded: a lead that a turn does
             * not bear out waits longer each time. */
            CHECK(o.grabs <= k[i].max_grabs,
                  "%s #%u: asked for the radio %u times in 15 minutes", k[i].what,
                  (unsigned)seed, o.grabs);
            leads_seen += o.leads;
        }
    }
    /* The test above proves nothing unless the crowd DID look like churn. */
    CHECK(leads_seen > 1000u, "the moving crowds did raise leads (%u)", leads_seen);
}

static void test_rival_a_room_is_not_churn_when_the_windows_start_empty(void)
{
    banner("rival: a room of accessories is not address churn in its first second");

    /* The engine alone, on its own scan, started cold - which is what every
     * turn used to be. Twelve pairs of earbuds were twelve fresh addresses
     * with a sighting or two each. */
    static const struct { const char *what; unsigned n; uint32_t period_us; } k[] = {
        { "twelve at 250 ms", 12, 250000 },
        { "sixteen at 100 ms", 16, 100000 },
        { "thirty at 200 ms", 30, 200000 },
    };
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
        for (uint32_t seed = 1; seed <= 5; seed++) {
            const sim_room_t r = { k[i].n, k[i].period_us, 0, 0, 0, 0, 0, 0, 30,
                                   false, true };
            sim_out_t o;
            rival_sim(&r, seed * 31337u, &o);
            CHECK(o.alarm == 0 && o.spam_named == 0,
                  "%s #%u: called spam on %u of %u judgements", k[i].what,
                  (unsigned)seed, o.spam_named, o.ticks);
        }
    }
}

static void test_rival_lead_rules(void)
{
    banner("rival: a lead shows presence only, and waits longer each time it is wrong");
    static prv_state_t s;
    prv_verdict_t v;
    uint8_t alen = 0;
    uint8_t addr[6] = { 0x02, 0, 0, 0, 0, 0 };
    prv_reset(&s);

    /* A Flipper on the desk, then churn overheard: forty single-use
     * addresses over what is, through a fifth of a scan, two heard seconds. */
    uint64_t t = T0;
    prv_turn_end(&s, t, 200);
    for (int i = 0; i < 12; i++) {
        prv_observe_ble(&s, A1, "Flipper Abc", -50, t + (uint64_t)i * 400000ull);
    }
    t += 5000000ull;
    for (int i = 0; i < 40; i++) {
        addr[4] = (uint8_t)(i >> 8);
        addr[5] = (uint8_t)i;
        const uint8_t *a = apple_pair(0x0B, &alen);
        prv_observe_ble_adv(&s, addr, NULL, a, alen, -45, t + (uint64_t)i * 250000ull);
    }
    t += 16000000ull;
    prv_observe_ble(&s, A1, "Flipper Abc", -50, t);
    prv_evaluate(&s, t, &v);
    CHECK(v.families & PRV_FAM_ACTIVE, "the windows themselves say spam (the fixture is live)");
    const uint8_t presence = v.presence_score;
    CHECK(presence > 0 && presence <= PRV_CAP_PRESENCE_ONLY,
          "and there is hardware in view (%u)", presence);
    prv_settle(&s, NULL, t, &v);
    CHECK(v.notes & PRV_NOTE_LEAD, "overheard and unjudged: a lead");
    CHECK(!(v.families & PRV_FAM_ACTIVE), "which is not something being done");
    CHECK(!(v.notes & PRV_NOTE_PAIR_SPAM), "and is not named as spam");
    CHECK_EQ(v.score, presence);
    CHECK(v.band < PRV_BAND_ACTIVE, "so it cannot alarm");
    CHECK(v.ask_turn, "but it asks for a turn at once");

    /* The turn looks for a whole window and sees nothing. */
    prv_turn_begin(&s, t + 1000000ull);
    prv_evaluate(&s, t + 5500000ull, &v);
    prv_settle(&s, NULL, t + 5500000ull, &v);
    CHECK(!(v.families & PRV_FAM_ACTIVE),
          "what was overheard is not this turn's evidence");
    prv_turn_end(&s, t + 6000000ull, 200);

    /* The same thing overheard again: a lead again, and now it waits. */
    uint64_t t2 = t + 6000000ull;
    for (int i = 0; i < 40; i++) {
        addr[3] = 1;
        addr[5] = (uint8_t)i;
        const uint8_t *a = apple_pair(0x0B, &alen);
        prv_observe_ble_adv(&s, addr, NULL, a, alen, -45, t2 + (uint64_t)i * 250000ull);
    }
    prv_evaluate(&s, t2 + 16000000ull, &v);
    prv_settle(&s, NULL, t2 + 16000000ull, &v);
    CHECK(v.notes & PRV_NOTE_LEAD, "a lead again");
    CHECK(!v.ask_turn, "but 16 s after a turn that found nothing, it does not ask");
    prv_evaluate(&s, t2 + 19000000ull, &v);
    prv_settle(&s, NULL, t2 + 19000000ull, &v);
    CHECK((v.notes & PRV_NOTE_LEAD) && !v.ask_turn, "nor at 19 s");
    for (int i = 0; i < 80; i++) { /* it goes on */
        addr[3] = 2;
        addr[5] = (uint8_t)i;
        const uint8_t *a = apple_pair(0x0B, &alen);
        prv_observe_ble_adv(&s, addr, NULL, a, alen, -45,
                            t2 + 10000000ull + (uint64_t)i * 250000ull);
    }
    prv_evaluate(&s, t2 + 31000000ull, &v);
    prv_settle(&s, NULL, t2 + 31000000ull, &v);
    CHECK((v.notes & PRV_NOTE_LEAD) && v.ask_turn, "it asks again after thirty");

    /* An engine never given a turn is not judged this way at all. */
    static prv_state_t plain;
    prv_reset(&plain);
    for (int i = 0; i < 40; i++) {
        addr[5] = (uint8_t)i;
        const uint8_t *a = apple_pair(0x0B, &alen);
        prv_observe_ble_adv(&plain, addr, NULL, a, alen, -45, T0 + (uint64_t)i * 50000ull);
    }
    prv_evaluate(&plain, T0 + 2000000ull, &v);
    const prv_verdict_t before = v;
    prv_settle(&plain, NULL, T0 + 2000000ull, &v);
    CHECK(memcmp(&before, &v, sizeof v) == 0, "settle leaves a turnless engine's verdict alone");
    CHECK(v.notes & PRV_NOTE_PAIR_SPAM, "which is still spam, as it always was");
}

/* ==== A CROWD IS NOT A FLOOD ============================================
 *
 * A full room, written as what it transmits: `n` devices that keep their
 * addresses, levels spread across forty dB, nothing in the payload. */
#define CROWD_MAX 256
static uint64_t g_crowd_next[CROWD_MAX];
static uint32_t g_crowd_per[CROWD_MAX];
static int8_t g_crowd_lvl[CROWD_MAX];
static uint32_t g_crowd_sec[CROWD_MAX];

static void crowd_init(unsigned n, uint32_t period_us, uint64_t t0, uint32_t seed)
{
    g_sim_lcg = seed;
    for (unsigned i = 0; i < n; i++) {
        g_crowd_per[i] = period_us + sim_rnd() % (period_us / 4u);
        g_crowd_next[i] = t0 + sim_rnd() % g_crowd_per[i];
        g_crowd_lvl[i] = (int8_t)(-45 - (int)(sim_rnd() % 40u));
        g_crowd_sec[i] = 0;
    }
}

/* One millisecond of the room. Returns how many devices were heard for the
 * first time IN THIS WALL SECOND - the number the engine used to judge. */
static unsigned crowd_step(prv_state_t *s, unsigned n, uint64_t t, bool own_scan)
{
    unsigned first_this_sec = 0;
    const uint32_t sec = (uint32_t)(t / 1000000ull);
    for (unsigned i = 0; i < n; i++) {
        if (t < g_crowd_next[i]) {
            continue;
        }
        if (sim_heard(t, own_scan)) {
            const uint8_t a[6] = { 0x5C, 0x1B, 0xF4, 0xAA, (uint8_t)(i >> 8), (uint8_t)i };
            prv_observe_ble(s, a, NULL,
                            (int8_t)(g_crowd_lvl[i] + (int)(sim_rnd() % 5u) - 2), t);
            if (g_crowd_sec[i] != sec) {
                g_crowd_sec[i] = sec;
                first_this_sec++;
            }
        }
        g_crowd_next[i] += g_crowd_per[i] + sim_rnd() % 10000u;
    }
    return first_this_sec;
}

static void test_rival_a_crowd_is_not_a_flood(void)
{
    banner("rival: a full room is the same addresses again, and a flood never is");
    static prv_state_t s;
    prv_verdict_t v;

    /* Two rooms the released engine called a flood for as long as it
     * listened: 150 devices at one advertisement a second, and 70 at three
     * (where the thirty-third address of a second and every repeat after it
     * used to be counted as another advertiser). Its own scan, no turns. */
    const struct { unsigned n; uint32_t period_us; } room[2] = {
        { 150u, 1000000u }, { 70u, 300000u },
    };
    for (unsigned r = 0; r < 2u; r++) {
        prv_reset(&s);
        prv_new_room(&s, T0);
        crowd_init(room[r].n, room[r].period_us, T0, 4242u + r);
        unsigned active = 0, ticks = 0, late_peak = 0, in_sec = 0, busiest = 0;
        uint32_t sec = 0;
        for (uint64_t t = T0; t < T0 + 60000000ull; t += 1000ull) {
            if ((uint32_t)(t / 1000000ull) != sec) {
                sec = (uint32_t)(t / 1000000ull);
                in_sec = 0;
            }
            in_sec += crowd_step(&s, room[r].n, t, true);
            if (in_sec > busiest) {
                busiest = in_sec;
            }
            if ((t - T0) % 250000ull == 0) {
                prv_evaluate(&s, t, &v);
                ticks++;
                if (v.families & PRV_FAM_ACTIVE) {
                    active++;
                }
                if (t >= T0 + 20000000ull && v.peak_new_per_s > late_peak) {
                    late_peak = v.peak_new_per_s;
                }
            }
        }
        CHECK(busiest >= 60u,
              "the room is one that used to be called a flood (%u devices heard in its busiest second)",
              busiest);
        CHECK(active == 0, "%u devices: something being DONE on %u of %u judgements",
              room[r].n, active, ticks);
        CHECK(late_peak < 20u, "and once it is known, almost nobody is new (%u a second)",
              late_peak);

        /* THE FLOOD STILL IS ONE, in the same room: 150 advertisements a
         * second, each from an address nobody has heard, at every level so
         * that the rate is the only thing that can say so. */
        unsigned named = 0, first_ms = 0;
        unsigned k = 0;
        const uint64_t f0 = T0 + 60000000ull;
        uint64_t f_next = f0;
        for (uint64_t t = f0; t < f0 + 4000000ull; t += 1000ull) {
            (void)crowd_step(&s, room[r].n, t, true);
            if (t >= f_next) {
                f_next += 6667ull;
                if (sim_heard(t, true)) {
                    const uint8_t a[6] = { 0x02, 0x7E, (uint8_t)r, (uint8_t)(k >> 8),
                                           (uint8_t)k, 0x01 };
                    prv_observe_ble(&s, a, NULL, (int8_t)(-40 - (int)(k % 37u)), t);
                }
                k++;
            }
            if ((t - f0) % 250000ull == 0) {
                prv_evaluate(&s, t, &v);
                if (v.notes & PRV_NOTE_SPAM) {
                    if (!named) {
                        first_ms = (unsigned)((t - f0) / 1000ull);
                    }
                    named++;
                }
            }
        }
        CHECK(named > 0 && first_ms <= 2000u,
              "a flood in that room is named inside two seconds (first at %u ms, %u judgements)",
              first_ms, named);
    }

    /* THE ROOM IS NOT FORGOTTEN WHEN A TURN BEGINS. Overheard for a minute,
     * then the lens's own scan: the windows start empty and the people in
     * the room must not all be new in its first second. */
    prv_reset(&s);
    prv_turn_end(&s, T0, 200);
    prv_new_room(&s, T0);
    crowd_init(150u, 1000000u, T0, 99u);
    prv_verdict_t shown;
    memset(&shown, 0, sizeof shown);
    unsigned active = 0, leads = 0, turn_peak = 0;
    bool on_turn = false;
    for (uint64_t t = T0; t < T0 + 75000000ull; t += 1000ull) {
        if (!on_turn && t == T0 + 60000000ull) {
            prv_turn_begin(&s, t);
            on_turn = true;
        } else if (on_turn && t == T0 + 65000000ull) {
            prv_turn_end(&s, t, 200);
            on_turn = false;
        }
        (void)crowd_step(&s, 150u, t, on_turn);
        if ((t - T0) % 250000ull == 0) {
            prv_evaluate(&s, t, &v);
            prv_settle(&s, &shown, t, &v);
            shown = v;
            if (v.band == PRV_BAND_ACTIVE) active++;
            if (v.notes & PRV_NOTE_LEAD) leads++;
            if (on_turn && v.peak_new_per_s > turn_peak) turn_peak = v.peak_new_per_s;
        }
    }
    CHECK(active == 0 && leads == 0,
          "overheard and then judged on a turn: %u alarms, %u leads", active, leads);
    CHECK(turn_peak < 30u, "the turn did not meet the room afresh (%u new in a second)",
          turn_peak);
}

static void test_rival_new_addresses_are_what_is_counted(void)
{
    banner("rival: the rate is addresses never heard before - learned, kept, and let go");
    static prv_state_t s;
    prv_verdict_t v;
    uint8_t addr[6] = { 0x02, 0, 0, 0, 0, 0 };

    /* Sixty addresses in a second are sixty. The same sixty again are none. */
    prv_reset(&s);
    for (int i = 0; i < 60; i++) {
        addr[5] = (uint8_t)i;
        prv_observe_ble(&s, addr, NULL, (int8_t)(-40 - (i % 30)), T0 + (uint64_t)i * 15000ull);
    }
    prv_evaluate(&s, T0 + 1000000ull, &v);
    CHECK_EQ(v.peak_new_per_s, 60u);
    for (int i = 0; i < 60; i++) {
        addr[5] = (uint8_t)i;
        prv_observe_ble(&s, addr, NULL, (int8_t)(-40 - (i % 30)),
                        T0 + 10000000ull + (uint64_t)i * 15000ull);
    }
    prv_evaluate(&s, T0 + 11000000ull, &v);
    CHECK_EQ(v.peak_new_per_s, 0u);
    CHECK((v.notes & PRV_NOTE_SPAM) == 0, "the same sixty, ten seconds on, are a room");

    /* ...for as long as they go on being heard, and not for ever: an
     * address nobody has heard for two generations is new when it returns.
     * (Anything remembered for ever is a table a flood can fill.) */
    const uint64_t later = T0 + 10000000ull + 2ull * PRV_KNOWN_GEN_US + 1000000ull;
    for (int i = 0; i < 60; i++) {
        addr[5] = (uint8_t)i;
        prv_observe_ble(&s, addr, NULL, (int8_t)(-40 - (i % 30)), later + (uint64_t)i * 15000ull);
    }
    prv_evaluate(&s, later + 1000000ull, &v);
    CHECK_EQ(v.peak_new_per_s, 60u);

    /* Heard once in every generation, they stay known across many. */
    prv_reset(&s);
    unsigned worst = 0;
    for (unsigned round = 0; round < 12u; round++) {
        const uint64_t at = T0 + (uint64_t)round * (PRV_KNOWN_GEN_US - 1000000ull);
        for (int i = 0; i < 60; i++) {
            addr[5] = (uint8_t)i;
            prv_observe_ble(&s, addr, NULL, (int8_t)(-40 - (i % 30)), at + (uint64_t)i * 15000ull);
        }
        prv_evaluate(&s, at + 1000000ull, &v);
        if (round && v.peak_new_per_s > worst) {
            worst = v.peak_new_per_s;
        }
    }
    CHECK_EQ(worst, 0u);

    /* A ROOM IT HAS ONLY JUST STARTED HEARING is learned, not judged. */
    prv_reset(&s);
    prv_new_room(&s, T0);
    for (int i = 0; i < 120; i++) { /* everybody in it, in its first second */
        addr[4] = 1;
        addr[5] = (uint8_t)i;
        prv_observe_ble(&s, addr, NULL, (int8_t)(-40 - (i % 30)), T0 + (uint64_t)i * 7000ull);
    }
    prv_evaluate(&s, T0 + 1000000ull, &v);
    CHECK_EQ(v.peak_new_per_s, 0u);
    CHECK((v.families & PRV_FAM_ACTIVE) == 0, "a full room at power-on is not a flood");
    for (int i = 0; i < 60; i++) { /* still learning, just */
        addr[4] = 2;
        addr[5] = (uint8_t)i;
        prv_observe_ble(&s, addr, NULL, (int8_t)(-40 - (i % 30)),
                        T0 + PRV_NEW_ROOM_US - 950000ull + (uint64_t)i * 15000ull);
    }
    prv_evaluate(&s, T0 + PRV_NEW_ROOM_US, &v);
    CHECK_EQ(v.peak_new_per_s, 0u);
    for (int i = 0; i < 60; i++) { /* and now it is not */
        addr[4] = 3;
        addr[5] = (uint8_t)i;
        prv_observe_ble(&s, addr, NULL, (int8_t)(-40 - (i % 30)),
                        T0 + PRV_NEW_ROOM_US + 1000000ull + (uint64_t)i * 15000ull);
    }
    prv_evaluate(&s, T0 + PRV_NEW_ROOM_US + 2000000ull, &v);
    CHECK_EQ(v.peak_new_per_s, 60u);
    CHECK(v.notes & PRV_NOTE_SPAM, "sixty strangers in a second, once the room is known, is a flood");
}

/* ==== ONE JUDGEMENT WITH THE WINDOWS EMPTY IS NOT THE END OF IT ==========
 *
 * On the board, mid-attack: IN USE, then CAPABLE for one judgement, then a
 * lead, then the radio taken a second time - for something a turn had
 * already called and that had not stopped. A tenth of the air arrives in
 * bursts, and between two of them the windows were empty for a moment. */
static void test_rival_a_gap_in_hearing_is_not_the_end(void)
{
    banner("rival: a finding outlives a gap in what is overheard, and not a silence");
    static prv_state_t s, fork;
    prv_verdict_t v, shown;
    uint8_t alen = 0;
    unsigned n = 0;
    memset(&shown, 0, sizeof shown);
    prv_reset(&s);
    prv_turn_end(&s, T0, 200);

#define SPAM_ONE(state, at) do { \
        const uint8_t a_[6] = { 0x02, 0x51, 0, (uint8_t)(n >> 8), (uint8_t)n, 0x09 }; \
        const uint8_t *p_ = apple_pair((uint8_t)(1u + n % 14u), &alen); \
        prv_observe_ble_adv((state), a_, NULL, p_, alen, -42, (at)); \
        n++; \
    } while (0)

    /* A turn hears it in full and calls it. */
    uint64_t t = T0 + 1000000ull;
    prv_turn_begin(&s, t);
    for (; t < T0 + 6000000ull; t += 1000ull) {
        if (t % 50000ull == 0) SPAM_ONE(&s, t);
        if (t % 250000ull == 0) {
            prv_evaluate(&s, t, &v);
            prv_settle(&s, &shown, t, &v);
            shown = v;
        }
    }
    CHECK_EQ(v.band, PRV_BAND_ACTIVE);
    prv_turn_end(&s, t, 200);

    /* Twenty seconds of it overheard, two prompts a second: kept. */
    unsigned not_active = 0;
    for (; t < T0 + 26000000ull; t += 1000ull) {
        if (t % 500000ull == 0) SPAM_ONE(&s, t);
        if (t % 250000ull == 0) {
            prv_evaluate(&s, t, &v);
            prv_settle(&s, &shown, t, &v);
            shown = v;
            if (v.band != PRV_BAND_ACTIVE) not_active++;
        }
    }
    CHECK(not_active == 0 && (v.notes & PRV_NOTE_SUSTAINED),
          "overheard between turns it stands (%u judgements without it)", not_active);

    /* Then nothing is heard. The windows drain; find the judgement where
     * they last showed it. */
    uint64_t raw_at = 0;
    for (; t < T0 + 60000000ull; t += 250000ull) {
        prv_evaluate(&s, t, &v);
        const bool raw = (v.families & PRV_FAM_ACTIVE) != 0;
        if (!raw) {
            break;
        }
        raw_at = t;
        prv_settle(&s, &shown, t, &v);
        shown = v;
    }
    CHECK(raw_at && t < T0 + 60000000ull, "the windows do drain (the fixture is live)");
    fork = s; /* the same moment, two futures */
    const prv_verdict_t fork_shown = shown;
    const uint64_t gap0 = t;

    /* FUTURE ONE: it was a gap. Five seconds on, the prompts are heard
     * again. Never a lead, never a request for the radio, never CAPABLE. */
    unsigned wobble = 0, asked = 0;
    for (; t < gap0 + 12000000ull; t += 1000ull) {
        if (t >= gap0 + 5000000ull && t % 100000ull == 0) SPAM_ONE(&s, t);
        if (t % 250000ull == 0) {
            prv_evaluate(&s, t, &v);
            prv_settle(&s, &shown, t, &v);
            shown = v;
            if (v.band != PRV_BAND_ACTIVE || (v.notes & PRV_NOTE_LEAD)) wobble++;
            if (v.ask_turn) asked++;
        }
    }
    CHECK(wobble == 0, "a five-second gap: the finding wavered on %u judgements", wobble);
    CHECK(asked == 0, "and the radio was asked for %u times, for what it already knew", asked);
    CHECK(v.notes & PRV_NOTE_SUSTAINED, "it is standing on what is overheard again");

    /* FUTURE TWO: it had stopped. The finding stands for the grace - two
     * seconds heard, ten of the wall clock through a fifth of a scan - and
     * then it is over. */
    shown = fork_shown;
    unsigned early_end = 0, late = 0;
    for (t = gap0; t < gap0 + 14000000ull; t += 250000ull) {
        prv_evaluate(&fork, t, &v);
        prv_settle(&fork, &shown, t, &v);
        shown = v;
        const uint64_t since = t - raw_at;
        if (since <= 9500000ull && v.band != PRV_BAND_ACTIVE) early_end++;
        if (since >= 10500000ull && v.band == PRV_BAND_ACTIVE) late++;
    }
    CHECK(early_end == 0, "inside the grace it stood (%u judgements without it)", early_end);
    CHECK(late == 0, "past it, it did not (%u judgements still alarming)", late);

    /* And what is overheard after that is a lead again, not a finding. */
    for (uint64_t u = t; u < t + 12000000ull; u += 100000ull) {
        SPAM_ONE(&fork, u);
    }
    prv_evaluate(&fork, t + 12000000ull, &v);
    prv_settle(&fork, &shown, t + 12000000ull, &v);
    CHECK((v.notes & PRV_NOTE_LEAD) && v.ask_turn && v.band < PRV_BAND_ACTIVE,
          "the next thing overheard has to earn its turn");
#undef SPAM_ONE
}

/* ==== FOUR WAYS RIVAL WAS BLINDED OR FOOLED, reproduced 2026-12-22 =======
 *
 * Each is a room, not a bug report: what was in the air, what the engine
 * said, and what it should have said. Each has its honest twin - the room
 * that looks the same and must still be read the old way. */

static unsigned rows_of(const prv_state_t *s, prv_kind_t k)
{
    unsigned n = 0;
    for (unsigned i = 0; i < s->n; i++) {
        if (s->dev[i].in_use && s->dev[i].kind == k) {
            n++;
        }
    }
    return n;
}

static bool has_addr(const prv_state_t *s, const uint8_t a[6])
{
    for (unsigned i = 0; i < s->n; i++) {
        if (s->dev[i].in_use && memcmp(s->dev[i].addr, a, 6) == 0) {
            return true;
        }
    }
    return false;
}

/* Twenty-four encrypted networks from Espressif radios: smart plugs. */
static void fill_with_plugs(prv_state_t *s, uint64_t t)
{
    for (unsigned i = 0; i < PR_MAX_SIGHTINGS; i++) {
        const uint8_t b[6] = { 0x24, 0x0A, 0xC4, 0x00, 0x00, (uint8_t)i };
        char ssid[16];
        snprintf(ssid, sizeof ssid, "plug-%02u", i);
        for (unsigned k = 0; k < 3u; k++) {
            prv_observe_beacon_on(s, b, ssid, (uint8_t)strlen(ssid), false, false,
                                  6, -60, t + (uint64_t)k * 100000ull + i * 1000ull);
        }
    }
}

/* 1. THE LIST OF HARDWARE FILLED UP ONCE AND NEVER LET GO.
 *
 * Twenty-four rows, taken first come first served and never freed. A block
 * of flats with two dozen smart plugs fills it in the first minute, and
 * after that a Flipper Zero on the table in front of you is not seen at
 * all: there is no row to put it in. The thing this lens exists to find
 * was shut out by the things it exists to shrug at. */
static void test_rival_a_full_list_still_takes_what_matters(void)
{
    banner("rival: twenty-four smart plugs do not hide a Flipper");
    static prv_state_t s;
    prv_verdict_t v;

    prv_reset(&s);
    fill_with_plugs(&s, T0);
    CHECK_EQ(rows_of(&s, PRV_KIND_DEV_BOARD), PR_MAX_SIGHTINGS);
    prv_observe_ble(&s, A1, "Flipper Zaqp", -50, T0 + 2000000ull);
    prv_observe_ble(&s, A1, "Flipper Zaqp", -50, T0 + 2200000ull);
    prv_evaluate(&s, T0 + 2500000ull, &v);
    CHECK(v.n_flipper == 1, "the Flipper was not seen: the list was full of plugs");
    CHECK_EQ(v.worst_kind, PRV_KIND_FLIPPER);
    CHECK(s.full, "and the list says it could not keep everything");
    CHECK_EQ(rows_of(&s, PRV_KIND_DEV_BOARD), PR_MAX_SIGHTINGS - 1u);

    /* AND IT IS THE LEAST CAPABLE THING THAT MAKES WAY. Twenty-three plugs
     * and a Pineapple, then the Flipper: a plug goes, and of the plugs the
     * one heard longest ago. */
    prv_reset(&s);
    fill_with_plugs(&s, T0);
    prv_listen_wifi(&s, (uint16_t)(1u << 6), 120000000ull); /* the first lot go */
    {
        const uint8_t pine[6] = { 0x00, 0x1D, 0x7E, 0x00, 0x00, 0x77 };
        prv_observe_beacon_on(&s, pine, "Pineapple_77", 12, false, true, 6, -60,
                              T0 + 121000000ull);
        for (unsigned i = 1; i < PR_MAX_SIGHTINGS; i++) {
            const uint8_t b[6] = { 0x24, 0x0A, 0xC4, 0x00, 0x01, (uint8_t)i };
            prv_observe_beacon_on(&s, b, "plug", 4, false, false, 6, -60,
                                  T0 + 121000000ull + i * 1000ull);
        }
        CHECK_EQ(rows_of(&s, PRV_KIND_PINEAPPLE), 1);
        CHECK_EQ(rows_of(&s, PRV_KIND_DEV_BOARD), PR_MAX_SIGHTINGS - 1u);
        prv_observe_ble(&s, A1, "Flipper Zaqp", -50, T0 + 122000000ull);
        CHECK(has_addr(&s, pine), "the Pineapple was pushed out to make room");
        CHECK(has_addr(&s, A1), "the Flipper is listed");
        const uint8_t oldest[6] = { 0x24, 0x0A, 0xC4, 0x00, 0x01, 0x01 };
        const uint8_t newest[6] = { 0x24, 0x0A, 0xC4, 0x00, 0x01,
                                    (uint8_t)(PR_MAX_SIGHTINGS - 1u) };
        CHECK(!has_addr(&s, oldest), "the plug heard longest ago is the one that went");
        CHECK(has_addr(&s, newest), "and the one heard last is still listed");
    }

    /* THE TWINS. A newcomer that matters LESS than everything in the list
     * does not push anything out... */
    prv_reset(&s);
    for (unsigned i = 0; i < PR_MAX_SIGHTINGS; i++) {
        const uint8_t b[6] = { 0x00, 0x1D, 0x7E, 0x00, 0x00, (uint8_t)i };
        char ssid[20];
        snprintf(ssid, sizeof ssid, "Pineapple_%02u", i);
        prv_observe_beacon_on(&s, b, ssid, (uint8_t)strlen(ssid), false, true, 6,
                              -60, T0 + i * 1000ull);
    }
    CHECK_EQ(rows_of(&s, PRV_KIND_PINEAPPLE), PR_MAX_SIGHTINGS);
    {
        const uint8_t plug[6] = { 0x24, 0x0A, 0xC4, 0x01, 0x02, 0x03 };
        prv_observe_beacon_on(&s, plug, "plug-99", 7, false, false, 6, -40,
                              T0 + 1000000ull);
        CHECK(!has_addr(&s, plug), "a smart plug pushed a Pineapple out of the list");
        CHECK_EQ(rows_of(&s, PRV_KIND_PINEAPPLE), PR_MAX_SIGHTINGS);
    }
    /* ...and neither does one that matters exactly as much: a twenty-fifth
     * plug does not churn the first twenty-four, or a street of them would
     * take turns in the list for ever. */
    prv_reset(&s);
    fill_with_plugs(&s, T0);
    {
        const uint8_t plug[6] = { 0x24, 0x0A, 0xC4, 0x01, 0x02, 0x03 };
        prv_observe_beacon_on(&s, plug, "plug-99", 7, false, false, 6, -40,
                              T0 + 1000000ull);
        CHECK(!has_addr(&s, plug), "a twenty-fifth plug displaced one of its equals");
        const uint8_t first[6] = { 0x24, 0x0A, 0xC4, 0x00, 0x00, 0x00 };
        CHECK(has_addr(&s, first), "the first plug is still listed");
    }
    /* But a row for something that has GONE is a free row. Two minutes of
     * listening on their channel with none of them heard: the twenty-fifth
     * plug is the only one actually here, and it is listed. */
    prv_reset(&s);
    fill_with_plugs(&s, T0);
    prv_listen_wifi(&s, (uint16_t)(1u << 6), 120000000ull);
    {
        const uint8_t plug[6] = { 0x24, 0x0A, 0xC4, 0x01, 0x02, 0x03 };
        prv_observe_beacon_on(&s, plug, "plug-99", 7, false, false, 6, -40,
                              T0 + 121000000ull);
        CHECK(has_addr(&s, plug), "a row whose device has gone was not reused");
    }
}

/* A room of `n` ordinary devices that keep their addresses, each heard once
 * a second, for `secs` seconds from `t0`; and optionally a flood on top
 * from `flood_at`: one advertisement every 25 ms, each from an address
 * nobody has heard, all at one level, wearing four names in turn. */
static void room_with_flood(prv_state_t *s, unsigned n, unsigned spread_db,
                            uint64_t t0, unsigned secs, uint64_t flood_at)
{
    unsigned fk = 0;
    uint64_t f_next = flood_at;
    for (uint64_t t = t0; t < t0 + (uint64_t)secs * 1000000ull; t += 1000ull) {
        const unsigned slot = (unsigned)((t - t0) / 1000ull % 1000ull);
        /* device i speaks at millisecond (i * 1000 / n) of every second */
        for (unsigned i = 0; i < n; i++) {
            if (i * 1000u / n == slot) {
                const uint8_t a[6] = { 0x5C, 0x1B, 0xF4, 0xAA, (uint8_t)(i >> 8),
                                       (uint8_t)i };
                prv_observe_ble(s, a, NULL, (int8_t)(-45 - (int)(i % spread_db)), t);
            }
        }
        if (flood_at && t >= f_next) {
            const uint8_t a[6] = { 0x02, 0xF1, 0x00, 0x00, (uint8_t)(fk >> 8),
                                   (uint8_t)fk };
            static const char *names[4] = { "Buds Pro", "Free Gift", "Speaker",
                                            "Tap Here" };
            prv_observe_ble(s, a, names[fk % 4u], -50, t);
            fk++;
            f_next += 25000ull;
        }
    }
}

/* 2. A CROWD FILLED THE ADDRESS TABLE AND A FLOOD COULD NOT GET IN.
 *
 * "One radio wearing many addresses" is counted in a table of 160. It only
 * emptied by age, and a full room refreshes every slot every second - so
 * with 160 or more ordinary devices in range the table was permanently
 * full of them, a flood's new addresses were dropped at the door, and the
 * one test that sees a rotating-name flood never ran. A conference hall is
 * exactly where somebody does this. */
static void test_rival_a_full_room_does_not_shut_a_flood_out(void)
{
    banner("rival: two hundred ordinary devices do not keep a flood out of the count");
    static prv_state_t s;
    prv_verdict_t v;

    prv_reset(&s);
    /* Forty seconds of the room alone, so that every device in it is known;
     * then five seconds of the flood on top. */
    room_with_flood(&s, 200u, 40u, T0, 40u, 0);
    prv_evaluate(&s, T0 + 40000000ull, &v);
    CHECK(!(v.families & PRV_FAM_ONE_RADIO), "the room alone was called a flood");
    room_with_flood(&s, 200u, 40u, T0 + 40000000ull, 5u, T0 + 40000000ull);
    prv_evaluate(&s, T0 + 45000000ull, &v);
    CHECK(v.families & PRV_FAM_ONE_RADIO,
          "forty new addresses a second at one level, and it was not called "
          "(%u counted at one level)", (unsigned)v.cohere_addrs);

    /* AND WHEN IT STOPS, IT STOPS. The flood's addresses age out and the
     * people they pushed out of the table come back into it, all within a
     * few seconds of each other. In a lecture hall - everybody at about the
     * same distance - that is two hundred addresses at one level, each
     * newly in the table: they must come back as the devices they are, or
     * the end of every flood is followed by a second one that is not there. */
    for (unsigned tight = 0; tight < 2u; tight++) {
        const unsigned spread = tight ? 5u : 40u;
        prv_reset(&s);
        room_with_flood(&s, 200u, spread, T0, 40u, 0);
        room_with_flood(&s, 200u, spread, T0 + 40000000ull, 5u, T0 + 40000000ull);
        prv_evaluate(&s, T0 + 45000000ull, &v);
        CHECK(v.families & PRV_FAM_ONE_RADIO, "the flood is called (%u dB room)", spread);
        unsigned after = 0, last = 0;
        for (unsigned sec = 45u; sec < 90u; sec++) {
            room_with_flood(&s, 200u, spread, T0 + (uint64_t)sec * 1000000ull, 1u, 0);
            prv_evaluate(&s, T0 + (uint64_t)(sec + 1u) * 1000000ull, &v);
            if (v.families & PRV_FAM_ONE_RADIO) {
                last = sec + 1u - 45u;
                if (sec >= 61u) {
                    after++;
                }
            }
        }
        /* Six seconds for its last address to age out, and up to three
         * while the people it pushed out come back into the table. */
        CHECK(after == 0u && last <= 9u,
              "%u dB room: still counted as one radio %u s after it stopped",
              spread, last);
    }

    /* THE TWINS: the same rooms with nobody flooding, for a minute. A full
     * table now turns over, and a device that comes back into it is NOT a
     * new arrival: it must not be counted like a flood's address. The
     * second room is the hard one - everybody at about the same distance,
     * as in a lecture hall, so the levels cluster by themselves. */
    static const unsigned spread[2] = { 40u, 5u };
    for (unsigned r = 0; r < 2u; r++) {
        prv_reset(&s);
        unsigned called = 0;
        for (unsigned sec = 0; sec < 60u; sec++) {
            room_with_flood(&s, 200u, spread[r], T0 + (uint64_t)sec * 1000000ull, 1u, 0);
            prv_evaluate(&s, T0 + (uint64_t)(sec + 1u) * 1000000ull, &v);
            if (sec >= 35u && (v.families & PRV_FAM_ONE_RADIO)) {
                called++;
            }
        }
        CHECK(called == 0u,
              "200 devices within %u dB of each other, nobody flooding: called "
              "a flood on %u of 25 seconds", spread[r], called);

    }
}

/* 2b. A ROOM HEARD FOR THE FIRST TIME IS NOT ONE RADIO.
 *
 * Found while measuring the above, and on nobody's list. At power-on every
 * device in the room is newly in the table and heard once. Where they are
 * all at about one distance - a lecture hall, a train carriage - that is
 * many addresses at one level, and twenty of them were called "one radio
 * wearing many addresses" at 66 for the first three seconds of every
 * session. The engine is told the room is new (prv_new_room) and the other
 * counts wait; this one did not. */
static void test_rival_a_new_room_is_not_one_radio(void)
{
    banner("rival: thirty people at one distance, heard for the first time, are thirty people");
    static prv_state_t s;
    prv_verdict_t v;
    static const uint32_t every_ms[3] = { 1000u, 2000u, 3500u };
    for (unsigned k = 0; k < 3u; k++) {
        prv_reset(&s);
        prv_new_room(&s, T0);
        unsigned called = 0, top = 0;
        for (uint64_t t = T0; t < T0 + 40000000ull; t += 1000ull) {
            const uint32_t ms = (uint32_t)((t - T0) / 1000ull);
            for (unsigned i = 0; i < 30u; i++) {
                if (ms % every_ms[k] == i * every_ms[k] / 30u) {
                    const uint8_t a[6] = { 0x5C, 0x1B, 0xF4, 0xAA, 0x00, (uint8_t)i };
                    prv_observe_ble(&s, a, NULL, (int8_t)(-45 - (int)(i % 5u)), t);
                }
            }
            if (ms % 250u == 0u) {
                prv_evaluate(&s, t, &v);
                if (v.families & PRV_FAM_ONE_RADIO) {
                    called++;
                }
                if (v.score > top) {
                    top = v.score;
                }
            }
        }
        CHECK(called == 0u,
              "30 devices, one advertisement every %u ms: called one radio on "
              "%u readings, top score %u", (unsigned)every_ms[k], called, top);
    }

    /* THE TWIN: a flood that is already running when the device is switched
     * on is still called, as soon as the room has been learned. */
    prv_reset(&s);
    prv_new_room(&s, T0);
    unsigned first_ms = 0;
    for (uint64_t t = T0; t < T0 + 12000000ull && !first_ms; t += 1000ull) {
        const uint32_t ms = (uint32_t)((t - T0) / 1000ull);
        for (unsigned i = 0; i < 30u; i++) {
            if (ms % 1000u == i * 1000u / 30u) {
                const uint8_t a[6] = { 0x5C, 0x1B, 0xF4, 0xAA, 0x00, (uint8_t)i };
                prv_observe_ble(&s, a, NULL, (int8_t)(-45 - (int)(i % 5u)), t);
            }
        }
        if (ms % 25u == 0u) {
            const unsigned fk = ms / 25u;
            const uint8_t a[6] = { 0x02, 0xF1, 0x00, 0x00, (uint8_t)(fk >> 8), (uint8_t)fk };
            prv_observe_ble(&s, a, "Free Gift", -62, t);
        }
        if (ms % 250u == 0u) {
            prv_evaluate(&s, t, &v);
            if (v.families & PRV_FAM_ONE_RADIO) {
                first_ms = ms ? ms : 1u;
            }
        }
    }
    CHECK(first_ms && first_ms <= 6000u,
          "a flood running at switch-on was called after %u ms", first_ms);
}

/* 3. THE HEADLINE WORE THE FLOOD'S NAME.
 *
 * During a flood the names in the air are the attacker's, so anything the
 * flood produced is left out of the count of tools. It was NOT left out of
 * the one lookup that chooses the name and address on the headline: that
 * asked for "the steadiest name of this kind" with no clock, and with no
 * clock nothing is suppressed. So a real deauther board on Wi-Fi, correctly
 * found, was announced under a name the flood had made up, at an address
 * that did not exist a second later. */
static void test_rival_the_headline_is_not_the_floods_name(void)
{
    banner("rival: a real tool found during a flood keeps its own name");
    static prv_state_t s;
    prv_verdict_t v;
    prv_reset(&s);

    /* The real thing: a deauther board's access point, heard five times. */
    static const uint8_t REAL[6] = { 0x00, 0x1D, 0x7E, 0x10, 0x20, 0x30 };
    for (unsigned i = 0; i < 5u; i++) {
        prv_observe_beacon_on(&s, REAL, "Marauder-AP", 11, false, false, 6, -58,
                              T0 + i * 100000ull);
    }
    /* The flood: forty addresses in two seconds at one level, each wearing
     * a name that reads as the same kind of tool. */
    for (unsigned i = 0; i < 40u; i++) {
        const uint8_t a[6] = { 0x02, 0xEE, 0x00, 0x00, 0x00, (uint8_t)i };
        char nm[20];
        snprintf(nm, sizeof nm, "deauth-gift-%02u", i);
        prv_observe_ble(&s, a, nm, -50, T0 + 1000000ull + i * 50000ull);
    }
    prv_evaluate(&s, T0 + 3200000ull, &v);
    CHECK(v.families & PRV_FAM_ONE_RADIO, "the flood is in view");
    CHECK_EQ(v.worst_kind, PRV_KIND_DEAUTHER);
    CHECK(strcmp(v.worst_name, "Marauder-AP") == 0,
          "the headline names the tool \"%s\"", v.worst_name);
    CHECK(memcmp(v.worst_addr, REAL, 6) == 0,
          "and points at %02X:%02X:%02X:..., which is the flood's address",
          v.worst_addr[0], v.worst_addr[1], v.worst_addr[2]);
}

/* 4. FIVE REAL DEVICES OF ONE KIND READ AS ONE DEVICE CHANGING ADDRESS.
 *
 * Over Bluetooth a kind is one row, and a "rotation" was any address not
 * among the last four heard. Four units of a kind took turns in that list
 * and were counted once each. A fifth pushed one out, which came back as
 * "new" and pushed out another: five fixed addresses, heard in turn,
 * counted as a new address on every advertisement. Five people with the
 * same tool on a table read as one tool doing something. */
static void test_rival_five_of_a_kind_are_not_a_rotation(void)
{
    banner("rival: five real devices of one kind are five addresses, not five hundred");
    static prv_state_t s;
    prv_verdict_t v;
    prv_device_t d;

    prv_reset(&s);
    for (unsigned k = 0; k < 150u; k++) {       /* thirty seconds */
        for (unsigned u = 0; u < 5u; u++) {
            const uint8_t a[6] = { 0x0C, 0xFA, 0x22, 0x00, 0x00, (uint8_t)(u + 1u) };
            char nm[16];
            snprintf(nm, sizeof nm, "Flipper U%u", u);
            prv_observe_ble(&s, a, nm, (int8_t)(-50 - (int)u * 3), 
                            T0 + (uint64_t)k * 200000ull + u * 20000ull);
        }
    }
    prv_evaluate(&s, T0 + 30000000ull, &v);
    CHECK(prv_device_at(&s, 0, &d), "the kind is listed");
    CHECK(d.addresses == 5u, "five fixed addresses were counted as %u",
          (unsigned)d.addresses);
    CHECK(v.n_addresses == 5u, "and the verdict says %u", (unsigned)v.n_addresses);
    CHECK(!(v.families & PRV_FAM_ACTIVE), "five people with a tool is not a tool in use");

    /* THE TWIN: a real rotation is still every address of it. */
    prv_reset(&s);
    for (unsigned k = 0; k < 60u; k++) {
        const uint8_t a[6] = { 0x02, 0xAB, 0x00, 0x00, 0x00, (uint8_t)k };
        prv_observe_ble(&s, a, "Flipper Rot", -50, T0 + (uint64_t)k * 100000ull);
    }
    CHECK(prv_device_at(&s, 0, &d), "the kind is listed");
    CHECK(d.addresses >= 60u, "sixty addresses used once each were counted as %u",
          (unsigned)d.addresses);
}

void test_rival(void)
{
    test_rival_a_full_list_still_takes_what_matters();
    test_rival_a_full_room_does_not_shut_a_flood_out();
    test_rival_a_new_room_is_not_one_radio();
    test_rival_the_headline_is_not_the_floods_name();
    test_rival_five_of_a_kind_are_not_a_rotation();
    test_rival_hearing_clock();
    test_rival_a_crowd_is_not_a_flood();
    test_rival_new_addresses_are_what_is_counted();
    test_rival_a_gap_in_hearing_is_not_the_end();
    test_rival_overheard_spam_gets_a_turn();
    test_rival_a_hint_asks_sooner();
    test_rival_a_second_run_is_a_second_attack();
    test_rival_a_short_pause_is_still_a_pause();
    test_rival_silence_is_only_silence_while_listening();
    test_rival_new_models_do_not_wait_behind_the_crowd();
    test_rival_a_varied_crowd_is_still_a_crowd();
    test_rival_a_missed_run_does_not_spoil_the_next();
    test_rival_stop_and_start_again_in_a_crowd();
    test_rival_a_keen_lead_has_a_wait_of_its_own();
    test_rival_a_bare_flood_is_let_go_too();
    test_rival_a_hammer_is_not_let_go_for_want_of_strangers();
    test_rival_a_lens_held_open_lets_go();
    test_rival_how_long_a_finding_is_held();
    test_rival_a_crowd_does_not_hide_an_attack();
    test_rival_a_hall_of_accessories_is_not_spam();
    test_rival_strangers_are_judged_among_strangers();
    test_rival_a_lead_is_not_an_alarm();
    test_rival_a_room_is_not_churn_when_the_windows_start_empty();
    test_rival_lead_rules();
    test_rival_a_cafe_is_not_in_use();
    test_rival_spam_peak_expires();
    test_rival_a_crowd_is_not_an_attack();
    test_rival_devboard_access_points();
    test_rival_implant();
    test_rival_pairing_code_is_read_where_it_is();
    test_rival_flipper_of_no_colour();
    test_rival_serial_bridge_by_profile();
    test_rival_names();
    test_rival_pwnagotchi();
    test_rival_flipper_advertisement();
    test_rival_pairing_spam();
    test_rival_switched_off_everywhere();
    test_rival_expiry_follows_cadence();
    test_rival_single_payload_spam();
    test_rival_spam_families();
    test_rival_pineapple();
    test_rival_steady_spam_reads_steady();
    test_rival_address_rotation_is_one_device();
    test_rival_presence_is_capped();
    test_rival_spam_is_active();
    test_rival_busy_room_is_not_a_flood();
    test_rival_rate_threshold_is_inclusive();
    test_rival_listing_and_vocabulary();    test_rival_payload_independent_spam();
    test_rival_a_busy_room_is_not_a_spammer();
    test_rival_one_address_repeating_is_not_a_flood();    test_rival_ios_flood_varies_nothing();
    test_rival_an_accessory_burst_is_not_a_flood();    test_rival_a_turn_on_another_band_is_not_absence();
    test_rival_a_channel_not_visited_is_not_silence();
}

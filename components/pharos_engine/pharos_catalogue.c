/* Pharos - the catalogue. See pharos_catalogue.h for the rules it lives by.
 *
 * EVERY PREFIX BELOW WAS LOOKED UP IN THE IEEE REGISTRY WHILE THIS FILE WAS
 * WRITTEN, on 2026-11-03, against all three of oui.csv, mam.csv and
 * oui36.csv. The `registrant` field on each row is the organisation name
 * exactly as the registry spells it, so tools/check_catalogue.py can compare
 * strings rather than trust this file - and so the detail page can show the
 * operator what the claim actually rests on.
 *
 * Re-run that audit before trusting any row you add.
 */
#include "pharos_catalogue.h"

#include <stddef.h>
#include <string.h>

const char *pcat_cat_label(pcat_cat_t c)
{
    switch (c) {
    case PCAT_CAMERA:  return "CAMERAS";
    case PCAT_TRACKER: return "TRACKERS";
    case PCAT_LEAK:    return "LEAKS";
    case PCAT_DRONE:   return "DRONES";
    case PCAT_ATTACK:  return "ATTACKS";
    case PCAT_TOOL:    return "TOOLS";
    default:           return "";
    }
}

const char *pcat_cat_phrase(pcat_cat_t c)
{
    switch (c) {
    case PCAT_CAMERA:  return "a camera";
    case PCAT_TRACKER: return "a tracker";
    case PCAT_LEAK:    return "a device leaking names";
    case PCAT_DRONE:   return "a drone";
    case PCAT_ATTACK:  return "an attack";
    case PCAT_TOOL:    return "somebody's tooling";
    default:           return "something";
    }
}

/* ---- the table --------------------------------------------------------
 *
 * Read the name column as what the device will SAY. It is written the way a
 * person would say it out loud, and it carries the whole claim: where the
 * grade is MEDIUM the name is hedged in words rather than in a footnote
 * nobody reads.
 */
#define S(nm, a, b, c, cat, conf, src, reg) \
    { nm, { 0x##a, 0x##b, 0x##c }, cat, conf, src, reg }

static const pcat_sig_t k_sig[] = {
    /* --- body cameras -------------------------------------------------
     * Axon holds exactly ONE assignment and makes essentially one kind of
     * thing, which is the cleanest HIGH in the table. */
    S("Axon body camera",        00,25,DF, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Axon Enterprise, Inc."),
    S("Digital Ally body cam",   00,23,BD, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Digital Ally, Inc."),
    S("WatchGuard body cam",     00,1D,96, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "WatchGuard Video"),

    /* --- automatic plate readers --------------------------------------
     * One assignment, one business. Worth noting against the rival
     * project's published audit, which found exactly one of forty-nine
     * prefixes it labelled "Flock" was registered to Flock: this is that
     * one, and the other forty-eight are not here because they are not
     * Flock's. */
    S("Flock plate reader",      B4,1E,52, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Flock Safety"),

    /* --- fixed cameras ------------------------------------------------ */
    S("Verkada camera",          E0,A7,00, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Verkada Inc"),
    S("Arlo camera",             48,62,64, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Arlo Technology"),
    S("Arlo camera",             A4,11,62, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Arlo Technology"),
    S("Arlo camera",             FC,9C,98, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Arlo Technology"),
    S("Wyze camera",             2C,AA,8E, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Wyze Labs Inc"),
    S("Wyze camera",             7C,78,B2, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Wyze Labs Inc"),
    S("Wyze camera",             80,48,2C, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Wyze Labs Inc"),
    S("Wyze camera",             D0,3F,27, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Wyze Labs Inc"),
    S("Wyze camera",             F0,C8,8B, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Wyze Labs Inc"),
    S("Reolink camera",          EC,71,DB, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Reolink Innovation Limited"),
    S("Axis camera",             00,40,8C, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Axis Communications AB"),
    S("Axis camera",             AC,CC,8E, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Axis Communications AB"),
    S("Axis camera",             B8,A4,4F, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Axis Communications AB"),
    S("Axis camera",             E8,27,25, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "Axis Communications AB"),

    /* --- acoustic -----------------------------------------------------
     * No lens, and unambiguously part of the same street furniture. The
     * NAME says what it is; the category only decides which counter it
     * lands in. */
    S("ShotSpotter sensor",      D4,11,D6, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "ShotSpotter, Inc."),

    /* --- MEDIUM: the block is right, the PRODUCT is an inference -------
     *
     * Genetec is a software company that also ships appliances; a radio on
     * its block is very likely part of a surveillance installation and is
     * not necessarily a camera. Meta holds thirteen assignments spanning
     * smart glasses, headsets and video-calling screens. In both cases the
     * honest claim is the company, so the company is what the name says. */
    S("Genetec security kit",    00,BF,15, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Genetec Inc."),
    S("Genetec security kit",    0C,BF,15, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Genetec Inc."),
    S("Meta device - glasses?",  48,05,60, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("Meta device - glasses?",  78,C4,FA, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("Meta device - glasses?",  84,57,F7, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("Meta device - glasses?",  94,F9,29, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("Meta device - glasses?",  B4,17,A8, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("Meta device - glasses?",  CC,A1,74, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("Meta device - glasses?",  D4,D6,59, PCAT_CAMERA, PH_CONF_MED,  PH_SRC_IEEE, "Meta Platforms, Inc."),
    S("GoPro camera",            04,41,69, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "GoPro"),
    S("GoPro camera",            D4,D9,19, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "GoPro"),
    S("GoPro camera",            F4,DD,9E, PCAT_CAMERA, PH_CONF_HIGH, PH_SRC_IEEE, "GoPro"),
};

#undef S

const pcat_sig_t *pcat_table(unsigned *count)
{
    if (count) {
        *count = (unsigned)(sizeof(k_sig) / sizeof(k_sig[0]));
    }
    return k_sig;
}

/* ---- this board's own chip --------------------------------------------
 *
 * THE GUARD THAT STOPS A PHAROS REPORTING A PHAROS.
 *
 * Espressif holds 374 OUI assignments and this device is built on one of
 * them. Any rule that matched an Espressif prefix - even indirectly, via a
 * label naming some vendor who happens to build on ESP32 - would make every
 * development board in the room read as surveillance hardware, including the
 * one in the operator's own hand.
 *
 * This is not hypothetical. The comparable project shipped `BC:DD:C2`
 * labelled "Arlo" for several releases; that block is registered to
 * Espressif, so every ESP32 in range read as a covert camera and no real
 * Arlo was ever matched, because none of Arlo's three actual blocks were in
 * their table. All three are in this one, and this function is why the
 * mistake cannot be made here quietly: test_catalogue.c runs every row
 * through it.
 *
 * The check is a prefix test against the blocks this product could plausibly
 * ship on rather than all 374, because the list that matters is the one a
 * Pharos can actually transmit from - and it costs nothing to be generous. */
bool pcat_is_own_chip(const uint8_t oui[3])
{
    if (!oui) {
        return false;
    }
    /* Espressif blocks seen on this hardware family, from the IEEE registry.
     * Not exhaustive over all 374 - exhaustive over the ones a board like
     * this is built from, plus the two the reference designs use. */
    static const uint8_t k_own[][3] = {
        { 0x24, 0x0A, 0xC4 }, { 0x30, 0xAE, 0xA4 }, { 0x7C, 0xDF, 0xA1 },
        { 0x84, 0xF7, 0x03 }, { 0x8C, 0xAA, 0xB5 }, { 0xA0, 0x76, 0x4E },
        { 0xAC, 0x67, 0xB2 }, { 0xB4, 0xE6, 0x2D }, { 0xBC, 0xDD, 0xC2 },
        { 0xC8, 0xF0, 0x9E }, { 0xD8, 0xA0, 0x1D }, { 0xDC, 0x54, 0x75 },
        { 0xE8, 0x9F, 0x6D }, { 0xEC, 0x62, 0x60 }, { 0xF0, 0x08, 0xD1 },
        { 0x48, 0x27, 0xE2 }, { 0x34, 0x85, 0x18 }, { 0x08, 0x3A, 0x8D },
    };
    for (unsigned i = 0; i < sizeof(k_own) / sizeof(k_own[0]); i++) {
        if (memcmp(oui, k_own[i], 3) == 0) {
            return true;
        }
    }
    return false;
}

const pcat_sig_t *pcat_lookup(const uint8_t mac[6])
{
    if (!mac) {
        return NULL;
    }
    /* A LOCALLY ADMINISTERED ADDRESS CAN NEVER MATCH A REGISTRY CLAIM.
     *
     * Bit 1 of the first byte means the device chose the address itself, so
     * the IEEE never assigned it to anybody and no row here can be true of
     * it. Phones randomise constantly; without this guard a randomised
     * address that happened to collide with a vendor prefix would be
     * reported, confidently and by name, as that vendor's camera. The OUI
     * audit found a row with this bit set already set in the roster's own
     * table - DA:A1:19 - so it is not a theoretical failure either. */
    if (mac[0] & 0x02u) {
        return NULL;
    }
    for (unsigned i = 0; i < sizeof(k_sig) / sizeof(k_sig[0]); i++) {
        if (memcmp(mac, k_sig[i].oui, 3) == 0) {
            return &k_sig[i];
        }
    }
    return NULL;
}

/* Pharos - HALO: the design system's arithmetic.
 *
 * Everything here is pure C with no ESP-IDF, no allocation and no device
 * state, for the same reason the detection engines are: a layout that can be
 * tested on a laptop gets tested, and one that can only be tested by
 * flashing a board gets looked at. Every number this file produces is
 * asserted in test/host/test_halo.c before it reaches a pixel.
 *
 * See pharos_halo.h for what HALO is and why it replaced LUMEN.
 */
#include "pharos_halo.h"

#include <stdio.h>

#include "pharos_conf.h"
#include "pharos_catalogue.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

/* ---- domains --------------------------------------------------------- */

/* The prefix table. This is the ONE place a domain is named, and it is
 * matched against the part of a lens id before the dot - which the lens
 * registry already guarantees exists, because `lens` prints dotted ids and
 * sweep.py parses them on that assumption.
 *
 * An unknown prefix is SYSTEM, deliberately. The alternative - refusing to
 * draw, or asserting - turns "somebody added a lens with a new prefix" into
 * a blank identity row or a crash on a device in somebody's hand, when the
 * honest answer is available and harmless: it is a tool, and we do not yet
 * know what kind. */
static const struct {
    const char *prefix;
    ph_domain_t dom;
} k_prefix[] = {
    { "wifi",  PH_DOM_WIFI },
    { "ble",   PH_DOM_BLE },
    { "rf",    PH_DOM_RF },
    { "mic",   PH_DOM_AUDIO },
    { "net",   PH_DOM_NET },
    { "air",   PH_DOM_AIR },
    { "train", PH_DOM_TRAIN },
    { "sys",   PH_DOM_SYSTEM },
};

ph_domain_t ph_domain_of(const char *lens_id)
{
    if (!lens_id) {
        return PH_DOM_SYSTEM;
    }
    const char *dot = strchr(lens_id, '.');
    /* AN ID WITH NO DOT IS NOT A LENS ID, AND GUESSING IS WORSE THAN SYSTEM.
     *
     * Matching a prefix against an undotted string would make `wifi` match
     * `wifiscanner`, which is a different tool with the same first four
     * bytes. The dot is the delimiter; without it there is no prefix. */
    if (!dot) {
        return PH_DOM_SYSTEM;
    }
    const size_t n = (size_t)(dot - lens_id);
    for (size_t i = 0; i < sizeof(k_prefix) / sizeof(k_prefix[0]); i++) {
        if (strlen(k_prefix[i].prefix) == n &&
            strncmp(lens_id, k_prefix[i].prefix, n) == 0) {
            return k_prefix[i].dom;
        }
    }
    return PH_DOM_SYSTEM;
}

const char *ph_domain_name(ph_domain_t d)
{
    switch (d) {
    case PH_DOM_WIFI:   return "WI-FI";
    case PH_DOM_BLE:    return "BLE";
    case PH_DOM_RF:     return "RF";
    case PH_DOM_AUDIO:  return "AUDIO";
    case PH_DOM_NET:    return "DEVICES";
    case PH_DOM_AIR:    return "AIRSPACE";
    case PH_DOM_TRAIN:  return "DRILL";
    case PH_DOM_SYSTEM: return "DEVICE";
    default:            return "DEVICE";
    }
}

/* THE DOMAIN ACCENTS, AND THE RULE THEY LIVE UNDER.
 *
 * These are chrome. They say what KIND of instrument you are holding and
 * they never say how alarmed to be, because the four verdict colours own
 * that and the whole value of a frozen palette is that nothing else borrows
 * from it. test_halo.c asserts that no accent here is within a perceptual
 * hair of PS_GOOD, PS_WARN, PS_HIGH or PS_BAD - which rules out the obvious
 * first drafts, because "Wi-Fi is green" and "drill is amber" are exactly
 * what somebody reaches for and both are collisions.
 *
 * So the accents are SEVEN EVENLY SPACED HUES ACROSS THE COOL ARC, 169 to
 * 327 degrees - cyan through blue and violet to rose - plus a desaturated
 * slate for the device talking about itself. Even spacing is not a flourish:
 * it is what maximises the smallest gap between any two of them, which is
 * the number that decides whether the wayfinding works.
 *
 * THE ARC IS THE CONSTRAINT AND THE DISTANCE METRIC CANNOT EXPRESS IT. A
 * first pass searched the whole wheel for eight maximally-separated colours
 * and returned a red and two greens. Every one of them passed the numeric
 * check against the four verdicts by a wide margin, and every one was
 * unusable: a red domain accent reads as alarm whatever its distance from
 * PS_BAD happens to be, because the operator is reading the HUE for meaning,
 * not the coordinates. Warm is spoken for and so is green. The search space
 * has to exclude them, not score them.
 *
 * DRILL IS MAGENTA ON PURPOSE. It is the loudest thing on the device and
 * deliberately unlike anything else, because a simulation read as a real
 * incident is the worst failure this project can have, and it has been read
 * that way once already.
 *
 * Every value is snapped to something RGB565 represents exactly (5/6/5 bits),
 * so the laptop renders and the panel agree rather than approximating each
 * other. */
uint32_t ph_domain_colour(ph_domain_t d)
{
    switch (d) {
    /* RF carries the lenses that look for the OTHER OPERATOR'S hardware, so
     * it gets the hottest accent in the arc; DEVICES is an inventory of the
     * room and gets the calmest. They were the other way round in the first
     * draft and the Roster face - a count of eleven ordinary phones - was
     * the loudest screen on the device. */
    case PH_DOM_RF:     return 0xEF349Cu; /* rose    h327 */
    case PH_DOM_WIFI:   return 0x31BEEFu; /* sky     h195 */
    case PH_DOM_AIR:    return 0x3169EFu; /* deep    h222 */
    case PH_DOM_BLE:    return 0x4A34EFu; /* indigo  h248 */
    case PH_DOM_AUDIO:  return 0x9C34EFu; /* purple  h274 */
    case PH_DOM_TRAIN:  return 0xEF34EFu; /* magenta h301 */
    case PH_DOM_NET:    return 0x31EBCEu; /* aqua    h169 */
    case PH_DOM_SYSTEM: return 0x9CAEBDu; /* slate        */
    default:            return 0x9CAEBDu;
    }
}

/* ---- glyphs -----------------------------------------------------------
 *
 * EIGHT MARKS, NOT TWENTY-ONE, AND THAT IS THE DESIGN.
 *
 * The obvious reading of "give every lens an identity" is twenty-one little
 * pictures. It is the wrong one. Icon sets stop being readable somewhere
 * around eight to ten marks - past that nobody learns them, they read the
 * label underneath, and all the icon does is take the space the label needed.
 * Twenty-one abstract marks at 26 px would be twenty-one blurs.
 *
 * So the glyph carries the DOMAIN - which is eight things, learnable in a
 * minute - and the lens is named in full beside it at PS_TYPE_TITLE, which
 * is 28 px and the thing an operator actually reads. Wayfinding is "I am in
 * Wi-Fi, three along"; identification is the name. Those are different jobs
 * and the old face did neither.
 *
 * ph_glyph_of() still takes a lens id rather than a domain, so a lens that
 * one day earns its own mark can have one without changing every call site.
 *
 * Coordinates are tenths of a box unit about the centre, so the usable range
 * is -160..+160 and a stroke at +-160 touches the box edge. Nothing here
 * goes past +-150: a glyph is optically centred against text, and text has
 * side bearings.
 */
#define G(...) { __VA_ARGS__ }

/* Wi-Fi: three rising arcs and the source dot, each arc drawn as a shallow
 * three-segment polyline. At 26 px a polyline and a curve are the same
 * picture, and a polyline needs no trigonometry on the device. */
static const ph_glyph_t k_g_wifi = {
    .n = 10,
    .s = {
        { -130,  -40,  -70,  -85 }, { -70,  -85,   70,  -85 }, { 70,  -85, 130,  -40 },
        {  -88,    6,  -46,  -30 }, { -46,  -30,   46,  -30 }, { 46,  -30,  88,    6 },
        {  -44,   52,  -18,   26 }, { -18,   26,   18,   26 }, { 18,   26,  44,   52 },
        {    0,   96,    0,   96 },
    },
};

/* BLE: the rune. Two triangles meeting on the stem - the actual Bluetooth
 * mark's geometry, which is a letter (Hagall) and not anybody's logo. */
static const ph_glyph_t k_g_ble = {
    .n = 6,
    .s = {
        {    0, -140,    0,  140 },
        {    0, -140,   86,  -70 }, {  86,  -70,    0,    0 },
        {    0,    0,   86,   70 }, {  86,   70,    0,  140 },
        {  -86,  -70,   86,   70 },
    },
};

/* RF: a mast with two radiating ticks on each side. */
static const ph_glyph_t k_g_rf = {
    .n = 7,
    .s = {
        {    0,  -60,    0,  140 },
        {  -50,  140,   50,  140 },
        {  -46,  -96,  -78, -128 }, {  46,  -96,   78, -128 },
        {  -74,  -46, -126,  -72 }, {  74,  -46,  126,  -72 },
        {    0, -110,    0, -110 },
    },
};

/* Audio: a capsule on a yoke. Not a waveform - every other domain here is
 * already a wave of some kind and they would not be told apart. */
static const ph_glyph_t k_g_audio = {
    .n = 8,
    .s = {
        {  -36, -140,   36, -140 }, {  36, -140,  36,   10 },
        {   36,   10,  -36,   10 }, { -36,   10, -36, -140 },
        {  -84,  -18,  -84,   20 }, {  84,  -18,  84,   20 },
        {  -84,   20,   84,   20 },
        {    0,   20,    0,  140 },
    },
};

/* Devices: four nodes and the links between them. The inventory lenses count
 * things that are talking to each other, which is what this says. */
static const ph_glyph_t k_g_net = {
    .n = 8,
    .s = {
        {    0, -120,    0, -120 },
        { -110,   40, -110,   40 }, { 110,   40, 110,   40 },
        {    0,  130,    0,  130 },
        {    0, -120, -110,   40 }, {   0, -120, 110,   40 },
        { -110,   40,    0,  130 }, { 110,   40,   0,  130 },
    },
};

/* Airspace: a quadrotor seen from above - the arms as an X, the rotors as
 * ticks across each arm end. Unmistakably a drone at 26 px, which matters
 * because this is the one domain whose subject is overhead. */
static const ph_glyph_t k_g_air = {
    .n = 9,
    .s = {
        { -100, -100,  100,  100 }, { 100, -100, -100,  100 },
        { -136,  -74,  -64, -126 }, {  64, -126, 136,  -74 },
        { -136,   74,  -64,  126 }, {  64,  126, 136,   74 },
        {  -30,  -30,   30,  -30 }, {  30,  -30,  30,   30 },
        {   30,   30,  -30,   30 },
    },
};

/* Drill: a flag on a pole. A target was the first draft and it was wrong -
 * a bullseye reads as "found something", which is the exact misreading this
 * mark exists to prevent. */
static const ph_glyph_t k_g_train = {
    .n = 5,
    .s = {
        {  -70, -140,  -70,  140 },
        {  -70, -140,  110,  -96 }, { 110,  -96, -70,  -52 },
        {  -70, -140,  -70, -140 },
        { -110,  140,  -30,  140 },
    },
};

/* The device itself: a die with its pins. */
static const ph_glyph_t k_g_system = {
    .n = 9,
    .s = {
        {  -80,  -80,   80,  -80 }, {  80,  -80,  80,   80 },
        {   80,   80,  -80,   80 }, { -80,   80, -80,  -80 },
        {  -40, -130,  -40,  -80 }, {  40, -130,  40,  -80 },
        {  -40,   80,  -40,  130 }, {  40,   80,  40,  130 },
        {  -30,  -30,   30,   30 },
    },
};

static const ph_glyph_t *k_glyph[PH_DOM_N] = {
    [PH_DOM_WIFI]   = &k_g_wifi,
    [PH_DOM_BLE]    = &k_g_ble,
    [PH_DOM_RF]     = &k_g_rf,
    [PH_DOM_AUDIO]  = &k_g_audio,
    [PH_DOM_NET]    = &k_g_net,
    [PH_DOM_AIR]    = &k_g_air,
    [PH_DOM_TRAIN]  = &k_g_train,
    [PH_DOM_SYSTEM] = &k_g_system,
};

/* ---- what was found ---------------------------------------------------- */

/* A camera: a body, a lens, a little viewfinder bump. */
static const ph_glyph_t k_g_camera = {
    .n = 9,
    .s = {
        { -130, -50, 130, -50 }, { 130, -50, 130, 90 }, { 130, 90, -130, 90 },
        { -130, 90, -130, -50 }, { -60, -50, -40, -95 }, { -40, -95, 40, -95 },
        { 40, -95, 60, -50 },
        { -40, 20, 0, -30 }, { 0, -30, 40, 20 }, /* the lens, as a chevron ring */
    },
};
/* Glasses with a camera: two rings, a bridge, a dot on one rim. */
static const ph_glyph_t k_g_glasses = {
    .n = 9,
    .s = {
        { -150, 0, -110, -50 }, { -110, -50, -40, -50 }, { -40, -50, -10, 0 },
        { -10, 0, -40, 50 }, { -40, 50, -110, 50 }, { -110, 50, -150, 0 },
        { -10, -10, 10, -10 },
        { 10, 0, 50, -50 }, { 50, -50, 150, 0 },
    },
};
/* A drone: an X frame and four rotors. */
static const ph_glyph_t k_g_drone = {
    .n = 10,
    .s = {
        { -100, -100, 100, 100 }, { 100, -100, -100, 100 },
        { -150, -100, -50, -100 }, { 50, -100, 150, -100 },
        { -150, 100, -50, 100 }, { 50, 100, 150, 100 },
        { -30, -30, 30, -30 }, { 30, -30, 30, 30 }, { 30, 30, -30, 30 }, { -30, 30, -30, -30 },
    },
};
/* A tracker tag: a disc with a lanyard hole. */
static const ph_glyph_t k_g_tracker = {
    .n = 9,
    .s = {
        { -100, -40, -40, -110 }, { -40, -110, 40, -110 }, { 40, -110, 100, -40 },
        { 100, -40, 100, 50 }, { 100, 50, 40, 120 }, { 40, 120, -40, 120 },
        { -40, 120, -100, 50 }, { -100, 50, -100, -40 },
        { -20, -60, 20, -60 },
    },
};
/* Hacking hardware: a handheld with a screen and a short antenna. */
static const ph_glyph_t k_g_tool = {
    .n = 9,
    .s = {
        { -90, -120, 90, -120 }, { 90, -120, 90, 120 }, { 90, 120, -90, 120 },
        { -90, 120, -90, -120 }, { -60, -90, 60, -90 }, { 60, -90, 60, 0 },
        { 60, 0, -60, 0 }, { -60, 0, -60, -90 },
        { 90, -120, 130, -160 },
    },
};
/* A phone leaking names: a slim slab with a speech mark. */
static const ph_glyph_t k_g_leak = {
    .n = 7,
    .s = {
        { -70, -130, 70, -130 }, { 70, -130, 70, 130 }, { 70, 130, -70, 130 },
        { -70, 130, -70, -130 }, { -30, 110, 30, 110 },
        { 90, -60, 150, -100 }, { 150, -100, 150, -40 },
    },
};
/* An attack: a bolt. */
static const ph_glyph_t k_g_attack = {
    .n = 4,
    .s = { { 40, -150, -60, 10 }, { -60, 10, 20, 10 }, { 20, 10, -40, 150 }, { -40, 150, 60, -20 } },
};

const ph_glyph_t *ph_glyph_of_category(unsigned cat, const char *name)
{
    /* Only a camera can be glasses: an attack named after a network called
     * "Glasses" must keep the attack glyph. */
    if (cat == 0u && name && (strstr(name, "glasses") || strstr(name, "Glasses"))) {
        return &k_g_glasses;
    }
    if (cat == 1u && name && (strstr(name, "Flipper") || strstr(name, "flipper") ||
                              strstr(name, "serial") || strstr(name, "Serial"))) {
        return &k_g_tool;          /* a tracker-shaped tool, see ph_prop_of */
    }
    switch (cat) {
    case 0:  return &k_g_camera;   /* PCAT_CAMERA  */
    case 1:  return &k_g_tracker;  /* PCAT_TRACKER */
    case 2:  return &k_g_drone;    /* PCAT_DRONE   */
    case 3:  return &k_g_attack;   /* PCAT_ATTACK  */
    case 4:  return &k_g_tool;     /* PCAT_TOOL    */
    case 5:  return &k_g_leak;     /* PCAT_LEAK    */
    default: return &k_g_system;
    }
}

static bool has_word(const char *name, const char *lower, const char *upper)
{
    return name && (strstr(name, lower) || strstr(name, upper));
}

ph_prop_t ph_prop_of(unsigned cat, const char *name)
{
    /* The name decides within a category, because the category is the
     * detector's word and the name is the catalogue's: "Axon body camera"
     * and "Flock plate reader" are both cameras to the detector, and
     * different objects to the person reading the card. */
    switch (cat) {
    case 0:  /* PCAT_CAMERA */
        if (has_word(name, "glasses", "Glasses")) return PH_PROP_GLASSES;
        if (has_word(name, "body", "Body"))       return PH_PROP_BODYCAM;
        if (has_word(name, "plate", "Plate"))     return PH_PROP_PLATECAM;
        return PH_PROP_CAMERA;
    case 1:  /* PCAT_TRACKER */
        /* Vigil files every BLE thing it can follow under TRACKER, and two
         * of them are not tags: a Flipper's advertisement and a serial
         * bridge. The card must show what the words say. */
        if (has_word(name, "Flipper", "flipper")) return PH_PROP_FLIPPER;
        if (has_word(name, "serial", "Serial"))   return PH_PROP_TOOLBOX;
        return PH_PROP_TAG;
    case 2:  return PH_PROP_DRONE;   /* PCAT_DRONE   */
    case 3:  /* PCAT_ATTACK */
        /* EACH ATTACK HAS ITS OWN PICTURE. The entry's name is the watch's
         * own plain words, or "Deauth: <network>" / "Twin: <network>" when
         * the victim is known (ph_attack_name), so the name says which. */
        /* A named attack says its kind BEFORE the colon; what follows is
         * somebody's network name and must not be read as a kind. */
        if (name && strncmp(name, "Deauth:", 7) == 0) return PH_PROP_DEAUTH;
        if (name && strncmp(name, "Twin:", 5) == 0)   return PH_PROP_TWIN;
        if (has_word(name, "deauth", "Deauth"))     return PH_PROP_DEAUTH;
        if (has_word(name, "twin", "Twin"))         return PH_PROP_TWIN;
        if (has_word(name, "flooding", "Flood"))    return PH_PROP_FLOOD;
        if (has_word(name, "answering", "Karma"))   return PH_PROP_KARMA;
        if (has_word(name, "jammed", "Jam"))        return PH_PROP_JAM;
        if (has_word(name, "handshake", "Harvest")) return PH_PROP_HARVEST;
        if (has_word(name, "changed", "Changed"))   return PH_PROP_CHANGED;
        /* "tracking tone" is the name now; "inaudible" was, and an entry
         * noted before the change is still an entry. */
        if (has_word(name, "tracking tone", "Whisper") ||
            has_word(name, "inaudible", "Inaudible")) return PH_PROP_WHISPER;
        if (has_word(name, "tampered", "Tamper"))   return PH_PROP_TAMPER;
        if (has_word(name, "Bluetooth", "bluetooth")) return PH_PROP_SPAM;
        if (has_word(name, "radio", "Radio"))       return PH_PROP_TOOLBOX;
        return PH_PROP_ATTACK;
    case 4:  /* PCAT_TOOL */
        if (has_word(name, "Flipper", "flipper"))       return PH_PROP_FLIPPER;
        if (has_word(name, "Pwnagotchi", "pwnagotchi")) return PH_PROP_PWNAGOTCHI;
        return PH_PROP_TOOLBOX;
    case 5:  return PH_PROP_LEAK;    /* PCAT_LEAK    */
    default: return PH_PROP_NONE;
    }
}

void ph_attack_name(const char *watch_id, const char *say, const char *ssid,
                    unsigned channel, char *out, size_t cap)
{
    if (!out || !cap) {
        return;
    }
    const char *verb = NULL;
    if (watch_id && strcmp(watch_id, "wifi.watch") == 0) {
        verb = "Deauth";
    } else if (watch_id && strcmp(watch_id, "wifi.twin") == 0) {
        verb = "Twin";
    }
    if (!verb || (!(ssid && ssid[0]) && !channel)) {
        snprintf(out, cap, "%s", say ? say : "");
        return;
    }
    if (ssid && ssid[0]) {
        /* Fourteen bytes, cut on a character boundary: a name that is UTF-8
         * must not end in half a character the label draws as a box. */
        int n = 0;
        while (n < 14 && ssid[n]) {
            n++;
        }
        while (n > 0 && ssid[n] && (ssid[n] & 0xC0) == 0x80) {
            n--;
        }
        if (channel) {
            snprintf(out, cap, "%s: %.*s ch%u", verb, n, ssid, channel);
        } else {
            snprintf(out, cap, "%s: %.*s", verb, n, ssid);
        }
    } else {
        snprintf(out, cap, "%s: unnamed net ch%u", verb, channel);
    }
}

const ph_glyph_t *ph_glyph_of_domain(ph_domain_t d)
{
    const ph_glyph_t *g = (d < PH_DOM_N) ? k_glyph[d] : NULL;
    /* Never NULL. A blank where an identity should be reads as a rendering
     * fault, and the caller would have to handle it on every face. */
    return g ? g : &k_g_system;
}

const ph_glyph_t *ph_glyph_of(const char *lens_id)
{
    return ph_glyph_of_domain(ph_domain_of(lens_id));
}

bool ph_glyph_stroke(const ph_glyph_t *g, unsigned i, int16_t cx, int16_t cy,
                     int16_t size, int16_t *x0, int16_t *y0,
                     int16_t *x1, int16_t *y1)
{
    if (!g || i >= g->n || !x0 || !y0 || !x1 || !y1) {
        return false;
    }
    const ph_stroke_t *s = &g->s[i];
    /* A box unit is a tenth of the glyph's width, and coordinates are tenths
     * of a box unit - so a coordinate is a hundredth of the glyph's width.
     * Rounding is symmetric about zero, because truncation towards zero bends
     * a symmetric mark: the left half of the Wi-Fi arc would come in one
     * pixel shorter than the right and the whole glyph would lean. */
    const int32_t sz = size;
    /* A coordinate of +-160 is the edge of the box, and the box is `size`
     * across - so the full range of 320 maps onto `size` and the divisor is
     * 320. It was 200 in the first draft, which drew every mark at 1.6x and
     * put eight of them off the glass. The host test caught it; a flash
     * cycle would have caught it too, several minutes later. */
    *x0 = (int16_t)(cx + (int16_t)((s->x0 * sz + (s->x0 >= 0 ? 160 : -160)) / 320));
    *y0 = (int16_t)(cy + (int16_t)((s->y0 * sz + (s->y0 >= 0 ? 160 : -160)) / 320));
    *x1 = (int16_t)(cx + (int16_t)((s->x1 * sz + (s->x1 >= 0 ? 160 : -160)) / 320));
    *y1 = (int16_t)(cy + (int16_t)((s->y1 * sz + (s->y1 >= 0 ? 160 : -160)) / 320));
    return true;
}

/* ---- archetypes ------------------------------------------------------- */

/* Is this headline a bare number? Decides COUNT from STATE.
 *
 * Deliberately strict: leading spaces and digits only, and at least one
 * digit. "11" is a count. "11 of 16" is not - it is a selection, and the
 * thing that makes it a selection is the half this function refuses to
 * ignore. Ring drawn as a COUNT put `11` under a gauge that measured
 * nothing, which is the bug this whole enum exists to make unrepresentable,
 * so a near-miss has to fall to STATE rather than be rounded up to COUNT. */
static bool headline_is_count(const char *big)
{
    if (!big) {
        return false;
    }
    unsigned digits = 0;
    const char *p = big;
    while (*p == ' ') {
        p++;
    }
    while (*p >= '0' && *p <= '9') {
        digits++;
        p++;
    }
    while (*p == ' ') {
        p++;
    }
    return digits > 0 && *p == '\0';
}

ph_face_t ph_archetype_of(const struct pharos_lens_display *d)
{
    if (!d) {
        return PH_FACE_STATE;
    }
    if (!d->has_score) {
        return headline_is_count(d->big) ? PH_FACE_COUNT : PH_FACE_STATE;
    }
    /* has_alert is the lens saying "my score is not a threat scale". That is
     * precisely the GRADED case, and reading it this way is what stops a face
     * deriving alarm from a number that is not alarm - the bug that painted
     * Locate red as you walked toward your own target and painted sys.audit
     * red at a full battery. */
    return d->has_alert ? PH_FACE_GRADED : PH_FACE_VERDICT;
}

bool ph_face_has_gauge(ph_face_t f)
{
    return f == PH_FACE_VERDICT || f == PH_FACE_GRADED;
}

uint32_t ph_face_colour(ph_face_t f, const struct pharos_lens_display *d,
                        ph_domain_t dom)
{
    switch (f) {
    case PH_FACE_VERDICT:
        /* The score IS the threat. */
        return ps_score_colour(d ? (int)d->score : 0);
    case PH_FACE_GRADED:
        /* There is a number and it is not alarm, so the ALERT is - and a
         * lens in this archetype has by definition set one. */
        return ps_alert_colour(d ? d->alert : 0);
    case PH_FACE_COUNT:
    case PH_FACE_STATE:
    default:
        /* No score and no alarm: the face takes the instrument's own colour.
         * A count of devices in a room is not good news or bad news, and
         * colouring it green taught operators that Roster had cleared the
         * room, which it had not - it had only finished counting. */
        if (d && d->has_alert && d->alert > 0) {
            return ps_alert_colour(d->alert);
        }
        return ph_domain_colour(dom);
    }
}

/* MEMOISED, BECAUSE THE HONEST VERSION IS FAR TOO SLOW FOR A REPAINT.
 *
 * ph_band_halfwidth walks outward one pixel at a time - up to 224 steps -
 * and every step runs ph_box_clears_gauge, which takes a radius and a
 * bearing for each of four corners. That is roughly nine hundred
 * transcendental calls per answer, and the live face asks five times a frame
 * through ph_fit_line. Measured on the device: `painted=546 missed=419`.
 *
 * The scan is the right algorithm - the predicate is genuinely not monotone
 * and a binary search gets the wrong window - so it stays, and the answers
 * are cached instead. There are only ever a handful of distinct (dy, h)
 * pairs on this device: they are the layout bands, which are compile-time
 * constants, so after the first frame every lookup is a hit.
 *
 * Sixteen entries, replaced round-robin. No eviction policy worth the name,
 * because a working set larger than sixteen would mean the layout had
 * stopped being a layout. */
#define PH_BAND_CACHE 16

int16_t ph_band_halfwidth(int16_t dy, int16_t h)
{
    static struct { int16_t dy, h, hw; bool used; } cache[PH_BAND_CACHE];
    static unsigned next;

    for (unsigned i = 0; i < PH_BAND_CACHE; i++) {
        if (cache[i].used && cache[i].dy == dy && cache[i].h == h) {
            return cache[i].hw;
        }
    }
    const int16_t hw = ph_band_halfwidth_uncached(dy, h);
    cache[next].dy = dy;
    cache[next].h = h;
    cache[next].hw = hw;
    cache[next].used = true;
    next = (next + 1u) % PH_BAND_CACHE;
    return hw;
}

/* The real computation, exposed so the host suite can assert the cache
 * cannot change an answer. */
int16_t ph_band_halfwidth_uncached(int16_t dy, int16_t h)
{
    /* A LINEAR SCAN, AND A BINARY SEARCH HERE IS A BUG.
     *
     * It is tempting: the predicate looks monotone, a wider box ought to be
     * harder to fit, and eight probes beat two hundred. It is not monotone.
     * Measured, at dy=-160 with a 48 px box, ph_box_clears_gauge is true for
     * half-widths 0..75 and true AGAIN for 108..127 - because a box wide
     * enough to push its corners past the track's OUTER edge lands in the
     * 11 px gap between the arc and the glass, where nothing is drawn, and
     * clears by going around the outside.
     *
     * A binary search cannot tell those two windows apart and returned the
     * outer one. That window is exactly the position this project has
     * already shipped wrong twice - a reading pressed against its own arc,
     * in a band too shallow for the smallest face it ships. The honest
     * answer is the window that contains zero, so the scan walks out from
     * zero and stops at the first width that does not clear.
     *
     * Two hundred and twenty-four iterations of a cheap predicate, on a
     * function the layout calls a handful of times per page. */
    for (int16_t hw = 0; hw <= PR_SAFE_R; hw++) {
        if (!ph_box_clears_gauge(0, dy, (int16_t)(hw * 2), h)) {
            return (int16_t)(hw > 0 ? hw - 1 : 0);
        }
    }
    return PR_SAFE_R;
}

unsigned ph_band_capacity(ps_type_t t, int16_t dy)
{
    if (t >= PS_TYPE_N) {
        return 0;
    }
    const int16_t px = PS_TYPE_PX[t];
    const int16_t hw = ph_band_halfwidth(dy, px);
    const int16_t em = (int16_t)PS_EM_W(px);
    if (em <= 0) {
        return 0;
    }
    return (unsigned)((hw * 2) / em);
}

/* ---- fitting a line ---------------------------------------------------- */

ps_type_t ph_fit_line(const char *s, int16_t dy, int16_t r, ps_type_t max,
                      ps_type_t min, char *out, unsigned cap, bool *fitted)
{
    if (fitted) {
        *fitted = false;
    }
    if (!out || cap == 0) {
        return min;
    }
    out[0] = '\0';
    if (!s || !*s) {
        if (fitted) {
            *fitted = true;
        }
        return min;
    }
    if (max >= PS_TYPE_N) {
        max = (ps_type_t)(PS_TYPE_N - 1);
    }
    if (min > max) {
        min = max;
    }

    const unsigned len = (unsigned)strlen(s);
    for (int t = (int)max; t >= (int)min; t--) {
        /* r == 0 means "use the band rule" - the glass, the track and the
         * notch together. A caller with its own boundary (a card, a column)
         * passes that instead. */
        const unsigned room = r ? ps_capacity((ps_type_t)t, dy, r)
                                : ph_band_capacity((ps_type_t)t, dy);
        if (room >= len && len < cap) {
            memcpy(out, s, len);
            out[len] = '\0';
            if (fitted) {
                *fitted = true;
            }
            return (ps_type_t)t;
        }
    }

    /* Nothing held it whole. Cut at the smallest step, with an ellipsis, and
     * say so - a caller that wants to move the line somewhere wider needs to
     * know it was cut, and the old interface could not tell it.
     *
     * The ellipsis is three ASCII dots here, because this is the layer the
     * host suite and the console read; the glass sets its own lines with a
     * real one (ps_typeset). The cut itself never lands inside a character:
     * a name is as likely to be UTF-8 as not. */
    unsigned room = r ? ps_capacity(min, dy, r) : ph_band_capacity(min, dy);
    if (room >= cap) {
        room = cap - 1;
    }
    if (room <= 3) {
        /* No room even for the ellipsis: give back as much as there is. The
         * alternative is an empty string, which reads as "nothing to say"
         * when the truth is "no room to say it". */
        const unsigned n = ps_utf8_floor(s, (room < len) ? room : len);
        memcpy(out, s, n);
        out[n] = '\0';
        return min;
    }
    const unsigned keep = ps_utf8_floor(s, room - 3);
    memcpy(out, s, keep);
    memcpy(out + keep, "...", 4);
    return min;
}

/* ---- the evidence bar -------------------------------------------------- */

unsigned ph_ev_layout(const uint8_t *weight, unsigned n, uint8_t lit,
                      const ph_conf_t *conf, int16_t avail_w,
                      ph_ev_seg_t *out, unsigned cap, unsigned *dropped)
{
    if (dropped) {
        *dropped = 0;
    }
    if (!out || !cap || n == 0 || avail_w <= 0) {
        return 0;
    }
    if (n > PH_EV_MAX) {
        n = PH_EV_MAX;
    }

    /* HOW MANY SEGMENTS THE BAR CAN ACTUALLY CARRY.
     *
     * Not "how many are there". A segment below PH_EV_MIN_W cannot hold its
     * label and cannot be touched, so showing it is worse than dropping it:
     * the operator sees a mark they cannot read and cannot interrogate. Work
     * out the capacity first, then fill it, rather than dividing by n and
     * discovering afterwards that nothing fits. */
    unsigned fit = (unsigned)((avail_w + PH_EV_GAP) / (PH_EV_MIN_W + PH_EV_GAP));
    if (fit == 0) {
        return 0;
    }
    if (fit > n) {
        fit = n;
    }
    if (fit > cap) {
        fit = cap;
    }

    /* Which families get in. Lit ones first, strongest first; then unlit
     * ones, because "shape never fired" is most of why a verdict stayed low
     * and an evidence display that shows only what fired cannot say it.
     *
     * Selection sort over at most four items. A comparison-based sort here
     * would be more code than the thing it sorts. */
    unsigned order[PH_EV_MAX];
    bool taken[PH_EV_MAX] = { false };
    for (unsigned slot = 0; slot < n; slot++) {
        int best = -1;
        for (unsigned i = 0; i < n; i++) {
            if (taken[i]) {
                continue;
            }
            if (best < 0) {
                best = (int)i;
                continue;
            }
            const bool li = (lit >> i) & 1u, lb = (lit >> (unsigned)best) & 1u;
            if (li != lb) {
                if (li) {
                    best = (int)i;
                }
                continue;
            }
            const uint8_t wi = weight ? weight[i] : 0;
            const uint8_t wb = weight ? weight[best] : 0;
            if (wi > wb) {
                best = (int)i;
            }
        }
        taken[best] = true;
        order[slot] = (unsigned)best;
    }
    if (dropped) {
        *dropped = n - fit;
    }

    /* Widths. Proportional to weight, floored at PH_EV_MIN_W, and the floor
     * is paid for out of the surplus rather than by overflowing the bar -
     * which is the failure mode of the naive version: every segment gets its
     * share, the small ones get bumped up to the floor, and the total is now
     * wider than the panel. */
    int32_t total = 0;
    for (unsigned i = 0; i < fit; i++) {
        total += weight ? weight[order[i]] : 0;
    }
    const int32_t span = (int32_t)avail_w - (int32_t)PH_EV_GAP * (int32_t)(fit - 1);
    if (span < (int32_t)PH_EV_MIN_W) {
        return 0;
    }

    int16_t w[PH_EV_MAX];
    int32_t used = 0;
    for (unsigned i = 0; i < fit; i++) {
        int32_t v;
        if (total <= 0) {
            /* Nothing fired at all. Equal shares is the honest picture: no
             * family is carrying anything, and weighting by zero would put
             * the whole bar on whichever one happened to be first. */
            v = span / (int32_t)fit;
        } else {
            v = span * (int32_t)(weight ? weight[order[i]] : 0) / total;
        }
        if (v < PH_EV_MIN_W) {
            v = PH_EV_MIN_W;
        }
        w[i] = (int16_t)v;
        used += v;
    }
    /* Reclaim the overrun from the widest segments, one pixel at a time, and
     * never below the floor. One pixel at a time looks slow and is not: the
     * overrun is bounded by fit * PH_EV_MIN_W, which is at most 160. */
    while (used > span) {
        int widest = -1;
        for (unsigned i = 0; i < fit; i++) {
            if (w[i] <= PH_EV_MIN_W) {
                continue;
            }
            if (widest < 0 || w[i] > w[widest]) {
                widest = (int)i;
            }
        }
        if (widest < 0) {
            break; /* everything is at the floor; the caller gets the floor */
        }
        w[widest]--;
        used--;
    }
    /* ...and give any slack back, so the bar always spans its full width. A
     * bar that stops short of its own track reads as a progress meter, which
     * it is not.
     *
     * ONE PIXEL AT A TIME, ROUND ROBIN, NOT ALL OF IT TO THE WIDEST. Integer
     * division leaves up to fit-1 pixels over; handing the lot to one segment
     * made four equal families draw as 81/79/79/79, which is a visible
     * difference in width and therefore a claim that one of them contributed
     * more. In the case this matters most - nothing fired, so every family is
     * equal - that claim is exactly backwards. */
    for (unsigned i = 0; used < span; i = (i + 1) % fit) {
        w[i]++;
        used++;
    }

    int16_t x = (int16_t)(PR_CX - avail_w / 2);
    for (unsigned i = 0; i < fit; i++) {
        out[i].x = x;
        out[i].w = w[i];
        out[i].family = (uint8_t)order[i];
        out[i].lit = ((lit >> order[i]) & 1u) != 0;
        out[i].conf = conf ? conf[order[i]] : PH_CONF_MED;
        x = (int16_t)(x + w[i] + PH_EV_GAP);
    }
    return fit;
}

/* ---- the beam ---------------------------------------------------------- */

/* The dots' own bearings. The home ring opens at the bottom like the gauge
 * does, so dot 0 is at 12 o'clock and they run clockwise through 270
 * degrees. Shared with the ring renderer rather than re-derived, because the
 * beam pointing at a dot that is not there is the single way this component
 * can be worse than no component. */
static float dot_deg(unsigned i, unsigned n)
{
    /* THE DOTS FOLLOW THE GAUGE'S OWN 270 DEGREES, WHICH MEANS THEY START
     * AT THE NOTCH'S EDGE AND NOT AT THE TOP.
     *
     * The first draft ran them 0..270 from 12 o'clock, which sweeps straight
     * through the bottom of the circle - the one place on the rim that is
     * deliberately kept clear, because the clock and the charge live there
     * and there is nowhere else on this panel they fit. Rendered, a watch
     * dot was drawn through the middle of "14:22".
     *
     * The first fix ran them across the gauge's own 270 degrees, from 225
     * over the top to 135. That cleared the clock and then collided with
     * the tally instead: at r=178 those end bearings are dy=+126, dx=+-126,
     * which is where the lower row of counters is. See PH_DOT_SWEEP - they
     * span 200 degrees centred on the top now, which leaves the whole lower
     * third of the rim to the content that lives there. */
    /* THE FOUR QUESTIONS HAVE PLACES OF THEIR OWN: two on each shoulder
     * of the keeper, where their names clear it and the verdict word. See
     * PH_LIGHT_DEG_0 in pharos_halo.h. Every other count keeps the even
     * spread below, which is what a ring of bare dots wants. */
    if (n == (unsigned)PH_GROUP_N) {
        static const float k_light_deg[PH_GROUP_N] = {
            (float)PH_LIGHT_DEG_0, (float)PH_LIGHT_DEG_1,
            (float)PH_LIGHT_DEG_2, (float)PH_LIGHT_DEG_3 };
        return k_light_deg[i < (unsigned)PH_GROUP_N ? i : 0u];
    }
    if (n <= 1) {
        return (float)PH_DOT_START + (float)PH_DOT_SWEEP / 2.0f; /* top */
    }
    return (float)PH_DOT_START +
           (float)PH_DOT_SWEEP * (float)i / (float)(n - 1);
}

int ph_travel(int before, int after, int along)
{
    if (after < before) {
        return -1;
    }
    if (after > before) {
        return 1;
    }
    return along < 0 ? -1 : along > 0 ? 1 : 0;
}

int16_t ph_glide_at(int dir, uint32_t t_ms)
{
    if (dir == 0 || t_ms >= PH_GLIDE_MS) {
        return 0;
    }
    /* Ease out, cubic: (1 - t)^3 of the distance is still to go. Fast
     * while the light is low, slow as it settles. Whole numbers only. */
    const int32_t left = (int32_t)(PH_GLIDE_MS - t_ms) * 1000 / (int32_t)PH_GLIDE_MS;
    const int32_t k = left * left / 1000 * left / 1000; /* 0..1000 */
    const int32_t px = ((int32_t)PH_GLIDE_PX * k + 500) / 1000;
    /* Back comes from the left, on comes from the right. */
    return (int16_t)(dir < 0 ? -px : px);
}

void ph_light_name_at(unsigned i, unsigned n, int16_t *dx, int16_t *dy)
{
    const pr_point_t p = pr_polar(PH_LIGHT_NAME_R, dot_deg(i < n ? i : 0u, n));
    if (dx) {
        *dx = (int16_t)(p.x - PR_CX);
    }
    if (dy) {
        *dy = (int16_t)(p.y - PR_CY);
    }
}

float ph_beam_deg(unsigned from, unsigned to, unsigned n, uint32_t t_ms)
{
    if (n == 0) {
        return 0.0f;
    }
    if (from >= n) {
        from = 0;
    }
    if (to >= n) {
        to = 0;
    }
    /* One easing for the ring of dots and for the rim of ticks. */
    return ph_beam_between(dot_deg(from, n), dot_deg(to, n), t_ms);
}

uint8_t ph_beam_opa(unsigned from, unsigned to, uint32_t t_ms)
{
    if (from == to || t_ms >= PH_BEAM_SWEEP_MS) {
        return 255;
    }
    /* Dim to a third at the midpoint and back. The beam must not look like
     * it is ILLUMINATING the watches it crosses on the way - the first
     * version did, and it read as six detectors reporting at once, which is
     * the exact claim the faded-dot scheme was built to avoid making. */
    const int32_t half = PH_BEAM_SWEEP_MS / 2;
    const int32_t d = (int32_t)t_ms <= half ? (int32_t)t_ms : (int32_t)PH_BEAM_SWEEP_MS - (int32_t)t_ms;
    const int32_t lo = 85;
    return (uint8_t)(lo + (255 - lo) * (half - d) / half);
}

uint8_t ph_beam_width(uint8_t full_deg, unsigned from, unsigned to,
                      uint32_t t_ms)
{
    const uint32_t w = (uint32_t)full_deg * ph_beam_opa(from, to, t_ms) / 255u;
    const uint32_t floor_deg = full_deg < 3u ? full_deg : 3u;
    return (uint8_t)(w < floor_deg ? floor_deg : w);
}

uint8_t ph_ping_pad(uint32_t t_ms)
{
    if (t_ms >= PH_PING_MS) {
        return 0;
    }
    /* Ease out: quick off the dot, slowing as it fades. 1 - (1 - t)^2. */
    const uint32_t r = PH_PING_MS - t_ms;
    const uint32_t e = 1000u - (r * 1000u / PH_PING_MS) * (r * 1000u / PH_PING_MS) / 1000u;
    return (uint8_t)((uint32_t)PH_PING_REACH * e / 1000u);
}

uint8_t ph_ping_opa(uint32_t t_ms)
{
    if (t_ms >= PH_PING_MS) {
        return 0;
    }
    const uint32_t o = (uint32_t)PH_PING_OPA * (PH_PING_MS - t_ms) / PH_PING_MS;
    return (uint8_t)(o & ~7u);
}

ph_mood_t ph_mood_glance(ph_mood_t frame, int bearing_deg, uint32_t since_ms)
{
    if (frame != PH_MOOD_CALM || since_ms >= PH_GLANCE_MS) {
        return frame;
    }
    int b = bearing_deg % 360;
    if (b < 0) {
        b += 360;
    }
    if (b <= PH_GLANCE_DEAD_DEG || b >= 360 - PH_GLANCE_DEAD_DEG) {
        return PH_MOOD_LOOK_UP;
    }
    return b < 180 ? PH_MOOD_LOOK_R : PH_MOOD_LOOK_L;
}

void ph_version_short(const char *full, char *out, size_t cap)
{
    if (!out || cap == 0) {
        return;
    }
    out[0] = '\0';
    if (!full) {
        return;
    }
    size_t n = 0;
    while (full[n] && full[n] != '-' && n + 1 < cap) {
        out[n] = full[n];
        n++;
    }
    out[n] = '\0';
    if (full[n] != '-') {
        return; /* exactly a tag, or cut by the buffer: nothing to add */
    }
    /* "-<count>-g<hash>" is git describe's own shape; anything else after
     * the tag ("-dirty", "-rc1") is a change that carries no count. */
    const char *p = full + n + 1;
    size_t digits = 0;
    while (p[digits] >= '0' && p[digits] <= '9') {
        digits++;
    }
    const bool counted = digits > 0 && p[digits] == '-' && p[digits + 1] == 'g';
    if (n + 2 > cap) {
        return;
    }
    out[n++] = '+';
    if (counted) {
        for (size_t i = 0; i < digits && n + 1 < cap; i++) {
            out[n++] = p[i];
        }
    }
    out[n] = '\0';
}

/* ---- the pulse --------------------------------------------------------- */

bool ph_pulse_bar(unsigned i, unsigned n, uint8_t value, int16_t cx,
                  int16_t cy, int16_t *x, int16_t *y, int16_t *w, int16_t *h)
{
    if (!x || !y || !w || !h || n == 0 || i >= n) {
        return false;
    }
    const int32_t pitch = PH_PULSE_BAR_W + PH_PULSE_GAP;
    const int32_t span = pitch * (int32_t)n - PH_PULSE_GAP;
    if (span > PH_PULSE_W) {
        return false; /* see the header: stop, do not squeeze */
    }
    const int32_t left = cx - span / 2;
    *x = (int16_t)(left + pitch * (int32_t)i);
    *w = PH_PULSE_BAR_W;

    /* A BAR IS NEVER ZERO HIGH.
     *
     * A quiet second draws the baseline stub, not nothing. Sixteen seconds of
     * nothing drawn as nothing is a blank patch of glass, and a blank patch of
     * glass is indistinguishable from a component that failed to render -
     * which is the question ("is it frozen?") that this whole family of
     * widgets exists to answer. */
    int32_t hh = (int32_t)value * (PH_PULSE_H - PH_PULSE_MIN_H) / 255 + PH_PULSE_MIN_H;
    *h = (int16_t)hh;
    /* Bars grow upward from a common baseline at the bottom of the band. */
    *y = (int16_t)(cy + PH_PULSE_H / 2 - hh);
    return true;
}

/* ---- the notch, and what may cross the track --------------------------- */

bool ph_in_notch(float deg)
{
    /* Normalise into 0..360 first. A bearing of -10 is 350 and is NOT in the
     * notch, but a signed comparison against 135..225 says nothing at all
     * about it - which is the kind of quiet wrong answer a collision test
     * must not give. */
    while (deg < 0.0f) {
        deg += 360.0f;
    }
    while (deg >= 360.0f) {
        deg -= 360.0f;
    }
    return deg >= (float)PH_NOTCH_LO && deg <= (float)PH_NOTCH_HI;
}

bool ph_box_clears_gauge(int16_t dx, int16_t dy, int16_t w, int16_t h)
{
    /* ALL FOUR CORNERS. Not the centre, not the edge midpoints.
     *
     * A horizontal box 30 degrees off the top of this panel clears on its
     * near edge and fouls on its far CORNER, at radius 228 to 232 against a
     * safe radius of 224. That is exactly how the charge readout came to be
     * drawn through its own arc, twice, in two different design systems. A
     * centre-point test would have passed both times. */
    const int16_t hx = (int16_t)(w / 2), hy = (int16_t)(h / 2);
    const int16_t cx[4] = { (int16_t)(dx - hx), (int16_t)(dx + hx),
                            (int16_t)(dx - hx), (int16_t)(dx + hx) };
    const int16_t cy[4] = { (int16_t)(dy - hy), (int16_t)(dy - hy),
                            (int16_t)(dy + hy), (int16_t)(dy + hy) };

    const int16_t t_in = (int16_t)(PH_RING_R - PH_RING_W / 2);
    const int16_t t_out = (int16_t)(PH_RING_R + PH_RING_W / 2);

    for (unsigned i = 0; i < 4; i++) {
        const int16_t x = (int16_t)(PR_CX + cx[i]), y = (int16_t)(PR_CY + cy[i]);
        const float r = pr_radius_of(x, y);
        if (r > (float)PR_SAFE_R) {
            return false;
        }
        /* The track is only in the way where the track is drawn. The gauge
         * opens 90 degrees at the bottom and content may cross freely
         * there - which is the whole reason the clock and the charge live
         * down in the notch rather than fighting the arc for the rim. */
        if (r >= (float)t_in && r <= (float)t_out &&
            !ph_in_notch(pr_bearing_of(x, y))) {
            return false;
        }
    }
    return true;
}

/* ---- the keeper ------------------------------------------------------- */

uint8_t ph_mood_level(ph_mood_t m)
{
    switch (m) {
    case PH_MOOD_CALM:
    case PH_MOOD_BLINK:
    case PH_MOOD_HAPPY:   return 0u;
    case PH_MOOD_CURIOUS: return 1u;
    case PH_MOOD_WARY:    return 2u;
    case PH_MOOD_ALARM:   return 3u;
    case PH_MOOD_SLEEPY:  return 2u;
    case PH_MOOD_LOOK_L:
    case PH_MOOD_LOOK_R:
    case PH_MOOD_LOOK_UP: return 0u;
    case PH_MOOD_ALARM_FLASH: return 3u;
    case PH_MOOD_LISTEN_A:
    case PH_MOOD_LISTEN_B:
    case PH_MOOD_BEAM_L:
    case PH_MOOD_BEAM_R:
    case PH_MOOD_SPARKLE:
    case PH_MOOD_TEA_A:
    case PH_MOOD_TEA_B:
    case PH_MOOD_READ_A:
    case PH_MOOD_READ_B:
    case PH_MOOD_RADAR_A:
    case PH_MOOD_RADAR_B:
    case PH_MOOD_CHEER_A:
    case PH_MOOD_CHEER_B:
    case PH_MOOD_HELLO_1:
    case PH_MOOD_HELLO_2:
    case PH_MOOD_WAVE_A:
    case PH_MOOD_WAVE_C:
    case PH_MOOD_SPARKLE_B:
    case PH_MOOD_BLINK_HALF:
    case PH_MOOD_TEA_LO:
    case PH_MOOD_TEA_MID:
    case PH_MOOD_TEA_AHH:
    case PH_MOOD_BEAM_FL:
    case PH_MOOD_BEAM_F:
    case PH_MOOD_BEAM_FR:
    case PH_MOOD_RADAR_0:
    case PH_MOOD_RADAR_C:
    case PH_MOOD_READ_L:
    case PH_MOOD_READ_R:
    case PH_MOOD_READ_TURN:
    case PH_MOOD_LISTEN_L:
    case PH_MOOD_LISTEN_R:
    case PH_MOOD_CHEER_DN:
    case PH_MOOD_SHIP_1:
    case PH_MOOD_SHIP_2:
    case PH_MOOD_SHIP_3:
    case PH_MOOD_SHIP_4:
    case PH_MOOD_SHIP_5:
    case PH_MOOD_SHIP_6:
    case PH_MOOD_SHIP_7:
    case PH_MOOD_SHIP_8:
    case PH_MOOD_MOTH_1:
    case PH_MOOD_MOTH_2:
    case PH_MOOD_MOTH_3:
    case PH_MOOD_MOTH_4:
    case PH_MOOD_MOTH_5:
    case PH_MOOD_MOTH_6:
    case PH_MOOD_BUB_1:
    case PH_MOOD_BUB_2:
    case PH_MOOD_BUB_3:
    case PH_MOOD_BUB_4:
    case PH_MOOD_BUB_5:
    case PH_MOOD_BUB_6:
    case PH_MOOD_SNEEZE_1:
    case PH_MOOD_SNEEZE_2:
    case PH_MOOD_SNEEZE_3:
    case PH_MOOD_BEAM_L2:
    case PH_MOOD_BEAM_FL2:
    case PH_MOOD_BEAM_FR2:
    case PH_MOOD_BEAM_R2:
    case PH_MOOD_FLAG_A:
    case PH_MOOD_FLAG_B:
    case PH_MOOD_FLAG_C:
    case PH_MOOD_FLAG_D:
    case PH_MOOD_CHEER_L:
    case PH_MOOD_CHEER_R:
    case PH_MOOD_DANCE_1:
    case PH_MOOD_DANCE_2:
    case PH_MOOD_DANCE_3:
    case PH_MOOD_DANCE_4:
    case PH_MOOD_JUGGLE_1:
    case PH_MOOD_JUGGLE_2:
    case PH_MOOD_JUGGLE_3:
    case PH_MOOD_JUGGLE_4:
    case PH_MOOD_STAR_1:
    case PH_MOOD_STAR_2:
    case PH_MOOD_STAR_3:
    case PH_MOOD_JUGGLE_1A:
    case PH_MOOD_JUGGLE_1C:
    case PH_MOOD_JUGGLE_2A:
    case PH_MOOD_JUGGLE_2C:
    case PH_MOOD_JUGGLE_3A:
    case PH_MOOD_JUGGLE_3C:
    case PH_MOOD_JUGGLE_4A:
    case PH_MOOD_JUGGLE_4C:
    case PH_MOOD_JUGGLE_1B:
    case PH_MOOD_JUGGLE_2B:
    case PH_MOOD_JUGGLE_3B:
    case PH_MOOD_JUGGLE_4B:
    case PH_MOOD_STAR_1B:
    case PH_MOOD_STAR_2B:
    case PH_MOOD_STAR_3B:
    case PH_MOOD_STAR_4: return 0u;
    case PH_MOOD_CUR_L:
    case PH_MOOD_CUR_R:
    case PH_MOOD_CUR_BLINK:
    case PH_MOOD_CUR_Q1:
    case PH_MOOD_CUR_Q3:
    case PH_MOOD_SEARCH_1:
    case PH_MOOD_SEARCH_2:
    case PH_MOOD_SEARCH_3:
    case PH_MOOD_SEARCH_4:
    case PH_MOOD_SEARCH_2B:
    case PH_MOOD_CURIOUS_B: return 1u;
    case PH_MOOD_WARY_UP:
    case PH_MOOD_WARY_SH1:
    case PH_MOOD_WARY_SH2:
    case PH_MOOD_WARY_BLINK:
    case PH_MOOD_SLEEPY_OUT:
    case PH_MOOD_SLEEPY_NOD:
    case PH_MOOD_SNORE_1:
    case PH_MOOD_SNORE_2:
    case PH_MOOD_SNORE_3:
    case PH_MOOD_SNORE_1B:
    case PH_MOOD_SNORE_2B:
    case PH_MOOD_WARY_B:
    case PH_MOOD_WARY_C:
    case PH_MOOD_SLEEPY_Z1:
    case PH_MOOD_SLEEPY_Z2:
    case PH_MOOD_SLEEPY_Z3:
    case PH_MOOD_YAWN: return 2u;
    case PH_MOOD_ALARM_L:
    case PH_MOOD_ALARM_R:
    case PH_MOOD_ALARM_EX:
    case PH_MOOD_ALARM_EX2:
    case PH_MOOD_ALARM_IN:
    case PH_MOOD_ALARM_MID: return 3u;
    default:              return 0u;
    }
}

ph_mood_t ph_mood_of(bool watching, bool fence_ok, uint8_t verdict,
                     uint32_t up_ms)
{
    /* Nobody listening beats everything, exactly as NOT WATCHING beats every
     * headline: a calm face on a device that has stopped listening is the
     * most dangerous thing this screen could draw. */
    if (!watching) {
        return PH_MOOD_SLEEPY;
    }
    /* An alarm outranks the fence: the fence is a doubt about this device,
     * an attack is a fact about the air. */
    if (verdict >= 3u) {
        return PH_MOOD_ALARM;
    }
    if (!fence_ok || verdict == 2u) {
        return PH_MOOD_WARY;
    }
    if (verdict == 1u) {
        return PH_MOOD_CURIOUS;
    }
    /* The hello only ever happens in a quiet room. */
    return (up_ms < PH_MOOD_HELLO_MS) ? PH_MOOD_HAPPY : PH_MOOD_CALM;
}

/* A RUN OF FRAMES.
 *
 * Every piece of the keeper's motion is one of these: frames and how long
 * each is held, played round and round. The screen is painted ten times a
 * second, so nothing is held for less than about a paint and a half - a
 * frame shorter than that is a frame that is sometimes never drawn. */
typedef struct {
    uint8_t frame;   /* ph_mood_t */
    uint16_t ms;
} ph_step_t;

static ph_mood_t run_at(const ph_step_t *run, unsigned n, uint32_t t_ms)
{
    uint32_t total = 0;
    for (unsigned i = 0; i < n; i++) {
        total += run[i].ms;
    }
    uint32_t ph = total ? (t_ms % total) : 0u;
    for (unsigned i = 0; i < n; i++) {
        if (ph < run[i].ms) {
            return (ph_mood_t)run[i].frame;
        }
        ph -= run[i].ms;
    }
    return (ph_mood_t)run[0].frame;
}
#define RUN_AT(r, t) run_at((r), (unsigned)(sizeof(r) / sizeof((r)[0])), (t))

/* THE HELLO: waving, the hand going over the top and back, and the sparkles
 * changing places so they twinkle. */
static const ph_step_t k_run_hello[] = {
    { PH_MOOD_WAVE_A, 150 },    { PH_MOOD_HAPPY, 150 },
    { PH_MOOD_WAVE_C, 150 },    { PH_MOOD_HAPPY, 150 },
    { PH_MOOD_SPARKLE_B, 150 }, { PH_MOOD_SPARKLE, 150 },
    { PH_MOOD_WAVE_C, 150 },    { PH_MOOD_HAPPY, 150 },
};
/* THE ALARM: the lamp goes up to its flare and comes down again, twice a
 * second. Flared for 150 ms of every 500: urgent, not strobing. Between
 * the flares it waves its arms, and says it with a mark. */
static const ph_step_t k_run_alarm[] = {
    { PH_MOOD_ALARM_FLASH, 150 }, { PH_MOOD_ALARM_MID, 100 }, { PH_MOOD_ALARM, 150 },
    { PH_MOOD_ALARM_MID, 100 }, { PH_MOOD_ALARM_FLASH, 150 }, { PH_MOOD_ALARM_MID, 100 },
    { PH_MOOD_ALARM, 150 }, { PH_MOOD_ALARM_MID, 100 }, { PH_MOOD_ALARM_FLASH, 150 },
    { PH_MOOD_ALARM_MID, 100 }, { PH_MOOD_ALARM_L, 150 }, { PH_MOOD_ALARM_R, 100 },
    { PH_MOOD_ALARM_FLASH, 150 }, { PH_MOOD_ALARM_MID, 100 }, { PH_MOOD_ALARM_R, 150 },
    { PH_MOOD_ALARM_L, 100 }, { PH_MOOD_ALARM_FLASH, 150 }, { PH_MOOD_ALARM_MID, 100 },
    { PH_MOOD_ALARM_EX, 150 }, { PH_MOOD_ALARM_EX2, 100 }, { PH_MOOD_ALARM_FLASH, 150 },
    { PH_MOOD_ALARM_MID, 100 }, { PH_MOOD_ALARM_EX2, 150 }, { PH_MOOD_ALARM_EX, 100 },
};
/* RELIEF: a crouch, the arms go up, and it sways. */
static const ph_step_t k_run_cheer[] = {
    { PH_MOOD_CHEER_DN, 240 }, { PH_MOOD_CHEER_A, 360 }, { PH_MOOD_CHEER_L, 300 },
    { PH_MOOD_CHEER_B, 300 }, { PH_MOOD_CHEER_R, 300 }, { PH_MOOD_CHEER_A, 300 },
    { PH_MOOD_CHEER_L, 300 }, { PH_MOOD_CHEER_B, 300 }, { PH_MOOD_CHEER_R, 300 },
};
/* WARY: a look one way, back to you, the other, overhead; then a shiver. */
static const ph_step_t k_run_wary[] = {
    { PH_MOOD_WARY_B, 675 }, { PH_MOOD_WARY, 750 }, { PH_MOOD_WARY_C, 675 },
    { PH_MOOD_WARY, 525 }, { PH_MOOD_WARY_BLINK, 225 }, { PH_MOOD_WARY, 600 },
    { PH_MOOD_WARY_UP, 900 }, { PH_MOOD_WARY, 375 }, { PH_MOOD_WARY_SH1, 150 },
    { PH_MOOD_WARY_SH2, 150 }, { PH_MOOD_WARY_SH1, 150 }, { PH_MOOD_WARY_SH2, 150 },
    { PH_MOOD_WARY_SH1, 150 }, { PH_MOOD_WARY, 975 },
};
/* ASLEEP: it breathes, a bubble grows and shrinks at its nose, it nods. */
static const ph_step_t k_run_sleepy[] = {
    { PH_MOOD_SLEEPY, 1200 }, { PH_MOOD_SLEEPY_Z1, 1000 }, { PH_MOOD_SLEEPY_OUT, 1000 },
    { PH_MOOD_SLEEPY_Z2, 1000 }, { PH_MOOD_SLEEPY_Z3, 1000 }, { PH_MOOD_SLEEPY, 600 },
    { PH_MOOD_SNORE_1, 300 }, { PH_MOOD_SNORE_1B, 300 }, { PH_MOOD_SNORE_2, 300 },
    { PH_MOOD_SNORE_2B, 300 }, { PH_MOOD_SNORE_3, 1300 }, { PH_MOOD_SNORE_2B, 200 },
    { PH_MOOD_SNORE_2, 200 }, { PH_MOOD_SNORE_2B, 300 }, { PH_MOOD_SNORE_3, 1300 },
    { PH_MOOD_SNORE_2B, 200 }, { PH_MOOD_SNORE_2, 200 }, { PH_MOOD_SNORE_1B, 200 },
    { PH_MOOD_SNORE_1, 300 }, { PH_MOOD_SLEEPY, 800 }, { PH_MOOD_SLEEPY_NOD, 1600 },
    { PH_MOOD_SLEEPY_OUT, 800 },
};
/* WORTH A LOOK: it wonders, looks about, and gets out a magnifying glass.
 * The face most rooms settle on, so it has the longest run of them. */
static const ph_step_t k_run_curious[] = {
    { PH_MOOD_CUR_Q1, 225 }, { PH_MOOD_CURIOUS_B, 225 }, { PH_MOOD_CUR_Q3, 450 },
    { PH_MOOD_CURIOUS_B, 225 }, { PH_MOOD_CUR_Q3, 450 }, { PH_MOOD_CURIOUS_B, 225 },
    { PH_MOOD_CUR_Q1, 225 }, { PH_MOOD_CURIOUS, 750 }, { PH_MOOD_CUR_BLINK, 225 },
    { PH_MOOD_CURIOUS, 375 }, { PH_MOOD_CUR_L, 900 }, { PH_MOOD_CURIOUS, 300 },
    { PH_MOOD_CUR_R, 900 }, { PH_MOOD_CURIOUS, 450 }, { PH_MOOD_SEARCH_1, 375 },
    { PH_MOOD_SEARCH_2, 150 }, { PH_MOOD_SEARCH_2B, 150 }, { PH_MOOD_SEARCH_3, 1050 },
    { PH_MOOD_SEARCH_4, 1050 }, { PH_MOOD_SEARCH_3, 750 }, { PH_MOOD_SEARCH_4, 750 },
    { PH_MOOD_SEARCH_2B, 150 }, { PH_MOOD_SEARCH_2, 150 }, { PH_MOOD_SEARCH_1, 375 },
    { PH_MOOD_CUR_BLINK, 225 }, { PH_MOOD_CURIOUS, 900 },
};
/* THE IDLE SCENES. */
/* Dancing to its headphones: 1.05 s a bar, eight to a scene. */
static const ph_step_t k_run_dance[] = {
    { PH_MOOD_DANCE_1, 375 }, { PH_MOOD_DANCE_2, 150 }, { PH_MOOD_DANCE_3, 375 },
    { PH_MOOD_DANCE_4, 150 },
};
/* Three balls going round, slowly: 1.2 s to where the next one was, for ever. */
static const ph_step_t k_run_juggle[] = {
    { PH_MOOD_JUGGLE_1, 75 }, { PH_MOOD_JUGGLE_1A, 75 }, { PH_MOOD_JUGGLE_1B, 75 },
    { PH_MOOD_JUGGLE_1C, 75 }, { PH_MOOD_JUGGLE_2, 75 }, { PH_MOOD_JUGGLE_2A, 75 },
    { PH_MOOD_JUGGLE_2B, 75 }, { PH_MOOD_JUGGLE_2C, 75 }, { PH_MOOD_JUGGLE_3, 75 },
    { PH_MOOD_JUGGLE_3A, 75 }, { PH_MOOD_JUGGLE_3B, 75 }, { PH_MOOD_JUGGLE_3C, 75 },
    { PH_MOOD_JUGGLE_4, 75 }, { PH_MOOD_JUGGLE_4A, 75 }, { PH_MOOD_JUGGLE_4B, 75 },
    { PH_MOOD_JUGGLE_4C, 75 },
};
/* A shooting star, twice, watched across. 4.2 s, two to a scene. */
static const ph_step_t k_run_star[] = {
    { PH_MOOD_LOOK_R, 600 }, { PH_MOOD_STAR_1, 80 }, { PH_MOOD_STAR_1B, 80 },
    { PH_MOOD_STAR_2, 80 }, { PH_MOOD_STAR_2B, 80 }, { PH_MOOD_STAR_3, 80 },
    { PH_MOOD_STAR_3B, 80 }, { PH_MOOD_STAR_4, 170 }, { PH_MOOD_LOOK_L, 500 },
    { PH_MOOD_CALM, 600 }, { PH_MOOD_LOOK_UP, 450 }, { PH_MOOD_STAR_1, 80 },
    { PH_MOOD_STAR_1B, 80 }, { PH_MOOD_STAR_2, 80 }, { PH_MOOD_STAR_2B, 80 },
    { PH_MOOD_STAR_3, 80 }, { PH_MOOD_STAR_3B, 80 }, { PH_MOOD_STAR_4, 170 },
    { PH_MOOD_SPARKLE, 250 }, { PH_MOOD_SPARKLE_B, 250 }, { PH_MOOD_SPARKLE, 250 },
};
static const ph_step_t k_run_listen[] = {
    /* Nodding along, and now and then the eyes open to see who is there.
     * 2.8 s, three to a scene: a run has to divide the 8.4 s a scene lasts,
     * or the scene ends part of the way through a frame. */
    { PH_MOOD_LISTEN_L, 300 }, { PH_MOOD_LISTEN_A, 100 },
    { PH_MOOD_LISTEN_R, 300 }, { PH_MOOD_LISTEN_A, 100 },
    { PH_MOOD_LISTEN_L, 300 }, { PH_MOOD_LISTEN_A, 100 },
    { PH_MOOD_LISTEN_R, 300 }, { PH_MOOD_LISTEN_A, 100 },
    { PH_MOOD_LISTEN_L, 300 }, { PH_MOOD_LISTEN_A, 100 },
    { PH_MOOD_LISTEN_R, 300 }, { PH_MOOD_LISTEN_A, 100 },
    { PH_MOOD_LISTEN_B, 400 },
};
static const ph_step_t k_run_tea[] = {
    /* The cup comes up, a long sip, it goes down, and that was good. */
    { PH_MOOD_TEA_LO, 800 },  { PH_MOOD_TEA_MID, 150 }, { PH_MOOD_TEA_B, 150 },
    { PH_MOOD_TEA_A, 1100 },  { PH_MOOD_TEA_B, 150 },   { PH_MOOD_TEA_MID, 150 },
    { PH_MOOD_TEA_AHH, 1000 }, { PH_MOOD_TEA_LO, 700 },
};
static const ph_step_t k_run_beam[] = {
    /* Round the front and back: the lighthouse doing its job. Nine bearings
     * a sweep and not five, so it comes round in steps of twenty-two degrees
     * and reads as turning. 2.8 s there and back, three to a scene. */
    { PH_MOOD_BEAM_L, 300 },   { PH_MOOD_BEAM_L2, 150 },  { PH_MOOD_BEAM_FL, 150 },
    { PH_MOOD_BEAM_FL2, 150 }, { PH_MOOD_BEAM_F, 200 },   { PH_MOOD_BEAM_FR2, 150 },
    { PH_MOOD_BEAM_FR, 150 },  { PH_MOOD_BEAM_R2, 150 },  { PH_MOOD_BEAM_R, 300 },
    { PH_MOOD_BEAM_R2, 150 },  { PH_MOOD_BEAM_FR, 150 },  { PH_MOOD_BEAM_FR2, 150 },
    { PH_MOOD_BEAM_F, 200 },   { PH_MOOD_BEAM_FL2, 150 }, { PH_MOOD_BEAM_FL, 150 },
    { PH_MOOD_BEAM_L2, 150 },
};
static const ph_step_t k_run_read[] = {
    /* Along a line, along the next, a blink, a page. */
    { PH_MOOD_READ_L, 500 }, { PH_MOOD_READ_A, 350 }, { PH_MOOD_READ_R, 500 },
    { PH_MOOD_READ_L, 500 }, { PH_MOOD_READ_A, 350 }, { PH_MOOD_READ_R, 500 },
    { PH_MOOD_READ_B, 160 }, { PH_MOOD_READ_TURN, 340 }, { PH_MOOD_READ_L, 500 },
    { PH_MOOD_READ_A, 500 },
};
static const ph_step_t k_run_radar[] = {
    /* A ring leaves the foot, widens, fades. Then a breath before the next. */
    { PH_MOOD_RADAR_0, 150 }, { PH_MOOD_RADAR_A, 150 }, { PH_MOOD_RADAR_B, 150 },
    { PH_MOOD_RADAR_C, 170 }, { PH_MOOD_CALM, 580 },
};

static const ph_step_t k_run_ship[] = {
    /* Something to the left; a boat comes out from behind the foot, crosses
     * the front and goes away behind the other side, watched all the way;
     * and it gets a wave. Played once: the whole 8.4 s. The wave is the
     * hello's own frames, so it costs no pictures. */
    { PH_MOOD_LOOK_L, 500 },
    { PH_MOOD_SHIP_1, 300 }, { PH_MOOD_SHIP_2, 250 }, { PH_MOOD_SHIP_3, 250 },
    { PH_MOOD_SHIP_4, 250 }, { PH_MOOD_SHIP_5, 250 }, { PH_MOOD_SHIP_6, 250 },
    { PH_MOOD_SHIP_7, 250 }, { PH_MOOD_SHIP_8, 350 },
    { PH_MOOD_HELLO_1, 150 }, { PH_MOOD_HELLO_2, 150 }, { PH_MOOD_WAVE_A, 150 },
    { PH_MOOD_HAPPY, 150 },   { PH_MOOD_WAVE_C, 150 },  { PH_MOOD_HAPPY, 150 },
    { PH_MOOD_WAVE_A, 150 },  { PH_MOOD_HAPPY, 150 },   { PH_MOOD_WAVE_C, 150 },
    { PH_MOOD_HELLO_2, 150 }, { PH_MOOD_HELLO_1, 150 },
    { PH_MOOD_CALM, 1200 }, { PH_MOOD_BLINK, 140 }, { PH_MOOD_BLINK_HALF, 90 },
    { PH_MOOD_CALM, 2670 },
};
static const ph_step_t k_run_moth[] = {
    /* A look up, and a moth goes six times round the lamp with the eyes
     * after it, 0.9 s a turn. Then it is gone, and a blink. The whole 8.4 s. */
    { PH_MOOD_LOOK_UP, 300 },
    { PH_MOOD_MOTH_1, 150 }, { PH_MOOD_MOTH_2, 150 }, { PH_MOOD_MOTH_3, 150 },
    { PH_MOOD_MOTH_4, 150 }, { PH_MOOD_MOTH_5, 150 }, { PH_MOOD_MOTH_6, 150 },
    { PH_MOOD_MOTH_1, 150 }, { PH_MOOD_MOTH_2, 150 }, { PH_MOOD_MOTH_3, 150 },
    { PH_MOOD_MOTH_4, 150 }, { PH_MOOD_MOTH_5, 150 }, { PH_MOOD_MOTH_6, 150 },
    { PH_MOOD_MOTH_1, 150 }, { PH_MOOD_MOTH_2, 150 }, { PH_MOOD_MOTH_3, 150 },
    { PH_MOOD_MOTH_4, 150 }, { PH_MOOD_MOTH_5, 150 }, { PH_MOOD_MOTH_6, 150 },
    { PH_MOOD_MOTH_1, 150 }, { PH_MOOD_MOTH_2, 150 }, { PH_MOOD_MOTH_3, 150 },
    { PH_MOOD_MOTH_4, 150 }, { PH_MOOD_MOTH_5, 150 }, { PH_MOOD_MOTH_6, 150 },
    { PH_MOOD_MOTH_1, 150 }, { PH_MOOD_MOTH_2, 150 }, { PH_MOOD_MOTH_3, 150 },
    { PH_MOOD_MOTH_4, 150 }, { PH_MOOD_MOTH_5, 150 }, { PH_MOOD_MOTH_6, 150 },
    { PH_MOOD_MOTH_1, 150 }, { PH_MOOD_MOTH_2, 150 }, { PH_MOOD_MOTH_3, 150 },
    { PH_MOOD_MOTH_4, 150 }, { PH_MOOD_MOTH_5, 150 }, { PH_MOOD_MOTH_6, 150 },
    { PH_MOOD_LOOK_UP, 400 }, { PH_MOOD_CALM, 800 }, { PH_MOOD_BLINK, 140 },
    { PH_MOOD_BLINK_HALF, 90 }, { PH_MOOD_CALM, 1270 },
};
static const ph_step_t k_run_bubbles[] = {
    /* One blown, up it goes, another, and the first one bursts. 2.8 s,
     * three to a scene. */
    { PH_MOOD_BUB_1, 400 }, { PH_MOOD_BUB_2, 200 }, { PH_MOOD_BUB_3, 200 },
    { PH_MOOD_BUB_4, 200 }, { PH_MOOD_BUB_5, 250 }, { PH_MOOD_BUB_6, 450 },
    { PH_MOOD_CALM, 500 },  { PH_MOOD_BLINK, 140 }, { PH_MOOD_BLINK_HALF, 90 },
    { PH_MOOD_CALM, 370 },
};
static const ph_step_t k_run_sneeze[] = {
    /* It builds, it goes, and a blink afterwards. Twice, the second one
     * sooner than expected, which is how sneezes come. The whole 8.4 s. */
    { PH_MOOD_CALM, 1300 },
    { PH_MOOD_SNEEZE_1, 500 }, { PH_MOOD_SNEEZE_2, 220 }, { PH_MOOD_SNEEZE_3, 520 },
    { PH_MOOD_BLINK, 140 },    { PH_MOOD_BLINK_HALF, 90 }, { PH_MOOD_CALM, 900 },
    { PH_MOOD_SNEEZE_1, 380 }, { PH_MOOD_SNEEZE_2, 220 }, { PH_MOOD_SNEEZE_3, 700 },
    { PH_MOOD_BLINK, 140 },    { PH_MOOD_BLINK_HALF, 90 }, { PH_MOOD_CALM, 3200 },
};
static const ph_step_t k_run_flags[] = {
    /* Semaphore: each position held, because a position is the letter.
     * 2.8 s, three to a scene. */
    { PH_MOOD_FLAG_A, 350 }, { PH_MOOD_FLAG_B, 400 }, { PH_MOOD_FLAG_A, 250 },
    { PH_MOOD_FLAG_C, 400 }, { PH_MOOD_FLAG_A, 250 }, { PH_MOOD_FLAG_B, 300 },
    { PH_MOOD_FLAG_C, 300 }, { PH_MOOD_FLAG_D, 550 },
};

ph_mood_t ph_mood_frame(ph_mood_t m, uint32_t t_ms)
{
    switch (m) {
    case PH_MOOD_ALARM:
        return RUN_AT(k_run_alarm, t_ms);
    case PH_MOOD_HAPPY:
        return RUN_AT(k_run_hello, t_ms);
    case PH_MOOD_CHEER_A:
        return RUN_AT(k_run_cheer, t_ms);
    case PH_MOOD_CURIOUS:
        return RUN_AT(k_run_curious, t_ms);
    case PH_MOOD_READ_A: /* What I found, with nothing in it */
        return RUN_AT(k_run_read, t_ms);
    case PH_MOOD_WARY:
        /* Eyes darting: a glance away, then back to you. */
        return RUN_AT(k_run_wary, t_ms);
    case PH_MOOD_SLEEPY:
        return RUN_AT(k_run_sleepy, t_ms);
    case PH_MOOD_CALM:
        break;
    default:
        return m;
    }
    /* IDLE SCENES, in a 218 s cycle of fifty-two 4.2 s periods: about every
     * eight seconds the keeper does one small thing on its own - listens
     * on headphones, watches a ship go by, sips tea, follows a moth round
     * its lamp, sweeps its beam, blows bubbles, reads, sneezes, sends a
     * radar pulse, signals with flags, dances, juggles, sees a shooting
     * star - and otherwise sits with the
     * ordinary calm face, blinking and glancing round. Only ever while
     * calm: a keeper reading a book while something is wrong would be the
     * face disagreeing with the word.
     *
     * A scene is two periods long and is played from its own beginning, so
     * the cup starts low and the page turns near the end whichever scene
     * the clock lands on. */
    {
        const uint32_t cyc = (t_ms / 4200u) % 52u;
        const uint32_t odd = (cyc % 4u == 2u) ? 0u : 4200u;
        const uint32_t in = (t_ms % 4200u) + odd;
        if (cyc % 4u == 2u || cyc % 4u == 3u) {
            switch (cyc / 4u) {
            case 0u: return RUN_AT(k_run_listen, in);
            case 1u: return RUN_AT(k_run_ship, in);
            case 2u: return RUN_AT(k_run_tea, in);
            case 3u: return RUN_AT(k_run_moth, in);
            case 4u: return RUN_AT(k_run_beam, in);
            case 5u: return RUN_AT(k_run_bubbles, in);
            case 6u: return RUN_AT(k_run_read, in);
            case 7u: return RUN_AT(k_run_sneeze, in);
            case 8u: return RUN_AT(k_run_radar, in);
            case 9u: return RUN_AT(k_run_flags, in);
            case 10u: return RUN_AT(k_run_dance, in);
            case 11u: return RUN_AT(k_run_juggle, in);
            default: return RUN_AT(k_run_star, in);
            }
        }
    }
    /* 4.2 s apart, 140 ms shut - a human blink is 100 to 150 ms and anything
     * longer reads as dozing. Every third blink is a double. The lids are
     * seen half way on the way back up, which is the slower half of a real
     * blink; the way down is too quick to see and is not drawn. */
    const uint32_t period = 4200u, shut = 140u, half = 90u;
    const uint32_t k = t_ms / period, ph = t_ms % period;
    if (ph < shut) {
        return PH_MOOD_BLINK;
    }
    if ((k % 3u) == 2u && ph >= 300u && ph < 300u + shut) {
        return PH_MOOD_BLINK;
    }
    if (ph < shut + half && (k % 3u) != 2u) {
        return PH_MOOD_BLINK_HALF;
    }
    if ((k % 3u) == 2u && ph >= 300u + shut && ph < 300u + shut + half) {
        return PH_MOOD_BLINK_HALF;
    }
    /* Every other period, look round the room: left, back, right, back.
     * Every eighth period, look up instead — the beam is overhead. Kept
     * clear of the blinks so the eyes never close mid-glance. */
    if ((k % 8u) == 3u) {
        if (ph >= 1400u && ph < 2200u) return PH_MOOD_LOOK_UP;
    } else if ((k % 2u) == 1u) {
        if (ph >= 1200u && ph < 1900u) return PH_MOOD_LOOK_L;
        if (ph >= 2300u && ph < 3000u) return PH_MOOD_LOOK_R;
    }
    return PH_MOOD_CALM;
}

ph_mood_t ph_mood_play(ph_mood_t m, uint32_t t_ms, uint32_t since_ms)
{
    switch (m) {
    case PH_MOOD_HAPPY:
        /* The arm comes up before it waves. */
        if (since_ms < 150u) return PH_MOOD_HELLO_1;
        if (since_ms < 300u) return PH_MOOD_HELLO_2;
        break;
    case PH_MOOD_ALARM:
        /* A flinch, then the lamp. */
        if (since_ms < 200u) return PH_MOOD_ALARM_IN;
        break;
    case PH_MOOD_SLEEPY:
        if (since_ms < PH_MOOD_ENTRY_MS) return PH_MOOD_YAWN;
        break;
    case PH_MOOD_WARY:
        /* Eyes dart one way before they start scanning. */
        if (since_ms < 160u) return PH_MOOD_WARY_B;
        break;
    case PH_MOOD_CURIOUS:
        /* The question mark appears before the head tilts. */
        if (since_ms < 180u) return PH_MOOD_CUR_Q1;
        break;
    case PH_MOOD_CHEER_A:
        /* A crouch before the arms go up. */
        if (since_ms < 160u) return PH_MOOD_CHEER_DN;
        break;
    default:
        break;
    }
    return ph_mood_frame(m, t_ms);
}

ph_splash_t ph_splash_frame(uint32_t t_ms)
{
    /* The way in: one pass, never repeated. */
    static const struct { uint16_t until; uint8_t frame; } k_in[] = {
        { 300, PH_SPLASH_WAKE },    { PH_SPLASH_AWAKE_MS, PH_SPLASH_WAKE_1 },
        { 600, PH_SPLASH_WAKE_2 },  { 750, PH_SPLASH_HELLO_1 },
        { PH_SPLASH_WAVE_MS, PH_SPLASH_HELLO_2 },
    };
    for (unsigned i = 0; i < sizeof k_in / sizeof k_in[0]; i++) {
        if (t_ms < k_in[i].until) {
            return (ph_splash_t)k_in[i].frame;
        }
    }
    /* Then it waves for as long as it is held. */
    static const uint8_t k_wave[] = {
        PH_SPLASH_WAVE_A, PH_SPLASH_HAPPY, PH_SPLASH_WAVE_C, PH_SPLASH_HAPPY,
        PH_SPLASH_SPARKLE_B, PH_SPLASH_SPARKLE, PH_SPLASH_WAVE_C, PH_SPLASH_HAPPY,
    };
    return (ph_splash_t)k_wave[((t_ms - PH_SPLASH_WAVE_MS) / 150u) %
                               (sizeof k_wave / sizeof k_wave[0])];
}

const char *ph_todo_for(int cat)
{
    switch (cat) {
    case PCAT_ATTACK:  return "stay off Wi-Fi here";
    case PCAT_TRACKER: return "check bags and coat";
    case PCAT_CAMERA:  return "you may be recorded";
    case PCAT_DRONE:   return "a drone may be near";
    case PCAT_TOOL:    return "keep your phone locked";
    case PCAT_LEAK:    return "a phone is oversharing";
    default:           return "worth a closer look";
    }
}

unsigned ph_story_rows_per_find(unsigned finds, unsigned rows)
{
    if (rows == 0u) {
        return 1u;
    }
    if (finds == 1u) {
        return rows;
    }
    if (finds == 2u && rows >= 2u) {
        return rows / 2u;
    }
    return 1u;
}

int ph_story_fact_rank(const char *label, bool real_addr)
{
    static const struct {
        const char *label;
        int8_t rank;
    } k[] = {
        { "WHO IS DOING IT", 0 },
        { "AIMED AT", 1 },
        { "NETWORK HIT", 2 },
        { "WHEN", 3 },
        { "LAST HEARD", 3 },
        { "FOUND BY", 4 },
        { "CHECKED BY", 4 },
        { "HOW SURE", 5 },
        { "RIGHT NOW", 5 },
        { "WHERE", 6 },
        { "READING", 7 },
        { "THE NUMBERS", 8 },
        /* The find's own row is its name, and a watch's row quotes what
         * gave it away. */
        { "WHAT", -1 },
        { "WHAT GAVE IT AWAY", -1 },
        /* About the page that is open, not about the find. */
        { "OTHER CHECKS", -1 },
    };
    if (!label) {
        return -1;
    }
    if (strcmp(label, "ITS ADDRESS") == 0) {
        return real_addr ? 2 : 9;
    }
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
        if (strcmp(label, k[i].label) == 0) {
            return k[i].rank;
        }
    }
    return 10;
}

/* ---- the list page's cards -------------------------------------------- */

#define PH_LIST_PITCH (PH_ROW_H + PH_ROW_GAP)

static unsigned list_n(unsigned n)
{
    return (n == 0u || n > PH_ROWS) ? PH_ROWS : n;
}

/* The stack is centred a little below the middle of the glass, under the
 * title, however many rows it has. */
int16_t ph_list_dy(unsigned i, unsigned n)
{
    n = list_n(n);
    if (i >= n) {
        i = n - 1u;
    }
    return (int16_t)(8 + (2 * (int)i - ((int)n - 1)) * PH_LIST_PITCH / 2);
}

/* How wide a card centred at `dy` may be: the chord where its rounded
 * corners meet the safe circle, less the air kept between them. */
static int list_w_at(int dy)
{
    int far = (dy >= 0 ? dy : -dy) + PH_ROW_H / 2 - PH_LIST_R;
    if (far < 0) {
        far = 0;
    }
    const int half = pr_chord_halfwidth((int16_t)(PR_SAFE_R - PH_LIST_R), (int16_t)far)
                   + PH_LIST_R - PH_LIST_AIR;
    return half * 2;
}

int16_t ph_list_w(unsigned i, unsigned n)
{
    n = list_n(n);
    if (i >= n) {
        i = n - 1u;
    }
    /* A card and its mirror are the same width, though the stack sits below
     * the centre and one of them has the wider chord. */
    const int a = list_w_at(ph_list_dy(i, n));
    const int b = list_w_at(ph_list_dy(n - 1u - i, n));
    int w = a < b ? a : b;
    if (w > PH_LIST_W_MAX) {
        w = PH_LIST_W_MAX;
    }
    return (int16_t)(w & ~1);
}

int16_t ph_list_text_w(unsigned n, bool aside)
{
    const int wmin = ph_list_w(0, n);
    return (int16_t)(aside ? wmin - PH_LIST_PAD - PH_LIST_ASIDE_W - PH_LIST_CHEV_W - 16
                           : wmin - PH_LIST_PAD - 14);
}

void ph_list_hold_reset(ph_list_hold_t *h)
{
    if (!h) {
        return;
    }
    h->shown = 0;
    h->misses = 0;
    h->drawn = false;
}

bool ph_list_hold_take(ph_list_hold_t *h, unsigned got, bool whole)
{
    if (!h) {
        return true;
    }
    /* Cut short while it was read; or fewer than is on the glass; or, with
     * nothing on the glass yet, none. */
    const bool fewer = !whole || (h->drawn ? (got < h->shown) : (got == 0u));
    if (fewer) {
        const unsigned patience = h->drawn ? PH_LIST_HOLD : PH_LIST_HOLD_EMPTY;
        if (h->misses < patience) {
            h->misses++;
            return false;
        }
    }
    h->shown = got;
    h->misses = 0;
    h->drawn = true;
    return true;
}

void ph_row_face(const struct pharos_lens_row *row, bool opens, bool edits,
                 ph_row_face_t *out)
{
    if (!out) {
        return;
    }
    out->shape = PH_ROW_LINE;
    out->kicker = "";
    out->name = "";
    out->value = "";
    out->aside = "";
    out->ink = PH_ROW_INK_QUIET;
    out->door = false;
    out->stays = true;
    if (!row) {
        return;
    }
    /* An indent says "this belongs to the row above" in a column. A card
     * has no column, and a line that starts a few pixels in reads as a
     * slip of the layout. */
    const char *left = row->left;
    const char *right = row->right;
    while (*left == ' ') {
        left++;
    }
    while (*right == ' ') {
        right++;
    }
    if (row->thing) {
        /* A thing with no name is still a row: say what was concluded. */
        out->shape = PH_ROW_THING;
        out->name = left[0] ? left : right;
        out->kicker = left[0] ? right : "";
    } else if (left[0] && right[0]) {
        out->shape = PH_ROW_PAIR;
        out->name = left;
        out->value = right;
    } else {
        /* One half only: it is the line, whichever half the lens used. */
        out->name = left[0] ? left : right;
    }
    out->aside = row->mid;
    out->door = row->tappable || opens;
    out->stays = !opens || (edits && row->tappable);
    switch (row->tone) {
    case PHAROS_TONE_GOOD:  out->ink = PH_ROW_INK_GOOD; break;
    case PHAROS_TONE_WARN:  out->ink = PH_ROW_INK_WARN; break;
    case PHAROS_TONE_BAD:   out->ink = PH_ROW_INK_BAD;  break;
    case PHAROS_TONE_LIMIT: out->ink = PH_ROW_INK_OURS; break;
    default:
        out->ink = row->tappable ? PH_ROW_INK_OURS : PH_ROW_INK_QUIET;
        break;
    }
}

size_t ph_caption(const char *src, char *out, size_t cap)
{
    if (!out || cap == 0u) {
        return 0;
    }
    size_t n = 0;
    bool gap = false;
    if (!src) {
        src = "";
    }
    while (*src == ' ') {
        src++;
    }
    const char *p = src;
    for (; *p && n + 1u < cap; p++) {
        char c = *p;
        if (c == ' ') {
            gap = true; /* written only if something follows it */
            continue;
        }
        if (gap) {
            if (n + 2u >= cap) {
                break;
            }
            out[n++] = ' ';
            gap = false;
        }
        if (n == 0u && c >= 'a' && c <= 'z') {
            c = (char)(c - 'a' + 'A');
        }
        out[n++] = c;
    }
    if (*p && (((unsigned char)*p) & 0xC0u) == 0x80u) {
        /* The room ran out inside a character of more than one byte: take
         * back the part of it that was written. */
        while (n > 0u && (((unsigned char)out[n - 1u]) & 0xC0u) == 0x80u) {
            n--;
        }
        if (n > 0u) {
            n--;
        }
    }
    out[n] = '\0';
    return n;
}

size_t ph_row_label(const ph_row_face_t *f, char *out, size_t cap)
{
    if (!out || cap == 0u) {
        return 0;
    }
    out[0] = '\0';
    if (!f || !f->name) {
        return 0;
    }
    if (f->shape == PH_ROW_THING) {
        /* As it was heard: not a letter of it is ours to change. */
        size_t n = strlen(f->name);
        if (n >= cap) {
            n = ps_utf8_floor(f->name, (unsigned)(cap - 1u));
        }
        memcpy(out, f->name, n);
        out[n] = '\0';
        return n;
    }
    size_t n = ph_caption(f->name, out, cap);
    if (f->shape == PH_ROW_PAIR && f->aside && f->aside[0]) {
        static const char k_dot[] = " \xC2\xB7 ";
        const size_t more = sizeof(k_dot) - 1u + strlen(f->aside);
        /* All of it or none: half a reading is a different reading. */
        if (n && n + more < cap) {
            memcpy(out + n, k_dot, sizeof(k_dot) - 1u);
            memcpy(out + n + sizeof(k_dot) - 1u, f->aside, strlen(f->aside) + 1u);
            n += more;
        }
    }
    return n;
}

int16_t ph_list_pair_w(unsigned n, bool door)
{
    return (int16_t)(ph_list_w(0, n) - PH_LIST_PAD
                     - (door ? PH_PAIR_EDGE_DOOR : PH_PAIR_EDGE));
}

void ph_pair_fit(int16_t column, const int16_t label_w[2],
                 const int16_t value_w[2], ph_pair_fit_t *out)
{
    /* The order in which a pair gives ground: see pharos_halo.h. */
    static const struct {
        uint8_t l, v;
    } k_steps[] = { { 0, 0 }, { 1, 0 }, { 1, 1 } };
    static const ps_type_t k_label[2] = { PS_TYPE_BODY, PS_TYPE_LABEL };
    static const ps_type_t k_value[2] = { PS_TYPE_TITLE, PS_TYPE_BODY };
    const unsigned last = (unsigned)(sizeof(k_steps) / sizeof(k_steps[0])) - 1u;

    if (!out) {
        return;
    }
    out->label_type = PS_TYPE_BODY;
    out->value_type = PS_TYPE_TITLE;
    out->value_w = 0;
    out->label_w = 0;
    out->whole = false;
    if (!label_w || !value_w || column <= 0) {
        return;
    }
    unsigned at = last;
    for (unsigned k = 0; k <= last; k++) {
        if ((int)label_w[k_steps[k].l] + PH_PAIR_GAP + (int)value_w[k_steps[k].v] <= (int)column) {
            at = k;
            out->whole = true;
            break;
        }
    }
    out->label_type = k_label[k_steps[at].l];
    out->value_type = k_value[k_steps[at].v];
    int vw = value_w[k_steps[at].v];
    if (vw > column) {
        vw = column; /* cannot happen under the row contract: the suite says so */
    }
    if (vw < 0) {
        vw = 0;
    }
    int lw = (int)column - PH_PAIR_GAP - vw;
    if (lw < 0) {
        lw = 0;
    }
    out->value_w = (int16_t)vw;
    out->label_w = (int16_t)lw;
}

bool ph_attack_names_other_net(const char *name)
{
    if (!name) {
        return false;
    }
    const char *victim = NULL;
    if (strncmp(name, "Deauth: ", 8) == 0) {
        victim = name + 8;
    } else if (strncmp(name, "Twin: ", 6) == 0) {
        victim = name + 6;
    }
    if (!victim || !victim[0]) {
        return false;
    }
    return strncmp(victim, "DRILL-NET", 9) != 0 &&
           strncmp(victim, "unnamed net", 11) != 0;
}

bool ph_drill_owns(bool in_drill, bool was_drills, bool fresh, bool attack,
                   bool other_net)
{
    if (!in_drill) {
        return false;
    }
    if (attack && other_net) {
        return false; /* somebody's real network: never the drill's */
    }
    if (attack || fresh) {
        return true;
    }
    return was_drills;
}

const char *ph_todo_for_find(int cat, const char *name)
{
    if (cat >= 0) {
        switch (ph_prop_of((unsigned)cat, name)) {
        case PH_PROP_WHISPER: return "close apps that listen";
        case PH_PROP_CHANGED: return "check what has changed";
        case PH_PROP_SPAM: return "turn Bluetooth off";
        case PH_PROP_TOOLBOX:
            if (cat == PCAT_ATTACK) return "turn Bluetooth off";
            break;
        default: break;
        }
    }
    return ph_todo_for(cat);
}

const char *ph_explain_for(int cat)
{
    /* Each fits four lines of 26 characters - the card's text block. */
    switch (cat) {
    case PCAT_ATTACK:
        return "Someone is attacking Wi-Fi here. Use mobile data, and type "
               "no passwords into pop-ups.";
    case PCAT_TRACKER:
        return "A tracker tag has stayed with you. Check bags, pockets, coat "
               "and car.";
    case PCAT_CAMERA:
        return "A surveillance camera or sensor is fixed to this place. "
               "Assume you are recorded.";
    case PCAT_DRONE:
        /* Found by the maker of its radio (pharos_catalogue.c): it may
         * be the aircraft or the controller, in the air or in a bag. */
        return "A radio from a drone maker is near: the drone or its "
               "controller. It may film, and its pilot is close.";
    case PCAT_TOOL:
        return "Someone nearby carries hacking gear. Lock your phone, and "
               "turn Bluetooth off if unsure.";
    case PCAT_LEAK:
        return "A phone is naming networks it remembers. That can reveal "
               "where its owner lives.";
    default:
        return "Pharos noticed something here. The detector's own page has "
               "the evidence.";
    }
}

uint8_t ph_cat_level(int cat)
{
    switch (cat) {
    case PCAT_ATTACK:  return 3u;
    case PCAT_TRACKER: return 2u;
    default:           return 1u;
    }
}

const char *ph_cat_kicker(int cat)
{
    switch (cat) {
    case PCAT_ATTACK:  return "ATTACK";
    case PCAT_TRACKER: return "TRACKER";
    case PCAT_CAMERA:  return "CAMERA";
    case PCAT_DRONE:   return "DRONE";
    case PCAT_TOOL:    return "HACKING TOOL";
    case PCAT_LEAK:    return "LEAKY PHONE";
    default:           return "FINDING";
    }
}

static bool possible_attack(int cat, int conf)
{
    return cat == (int)PCAT_ATTACK && conf < (int)PH_CONF_HIGH;
}

uint8_t ph_item_level(int cat, int conf)
{
    return possible_attack(cat, conf) ? 2u : ph_cat_level(cat);
}

const char *ph_item_kicker(int cat, int conf)
{
    return possible_attack(cat, conf) ? "POSSIBLE ATTACK" : ph_cat_kicker(cat);
}

const char *ph_item_explain(int cat, int conf)
{
    if (possible_attack(cat, conf)) {
        /* Four lines of 26, like the rest. */
        return "This may be an attack, but the evidence is not "
               "conclusive. Avoid typing passwords here.";
    }
    return ph_explain_for(cat);
}

void ph_cat_count(int cat, unsigned n, char *buf, unsigned cap)
{
    static const char *const k_one[PCAT_N] = {
        [PCAT_CAMERA] = "camera", [PCAT_TRACKER] = "tracker",
        [PCAT_DRONE] = "drone",   [PCAT_ATTACK] = "attack",
        [PCAT_TOOL] = "tool",     [PCAT_LEAK] = "leak",
    };
    const char *w = ((unsigned)cat < PCAT_N && k_one[cat]) ? k_one[cat] : "thing";
    if (!buf || !cap) return;
    snprintf(buf, cap, "%u %s%s", n, w, (n == 1u) ? "" : "s");
}

const char *ph_attack_advice(ph_prop_t kind)
{
    switch (kind) {
    case PH_PROP_DEAUTH:
        return "Someone is forcing devices off this Wi-Fi. Use mobile data, "
               "and type no passwords into pop-ups.";
    case PH_PROP_TWIN:
        return "A copy of a network you know is here. Do not join it: use "
               "mobile data until you leave.";
    case PH_PROP_FLOOD:
        return "Someone is filling the Wi-Fi list with fakes. Join none of "
               "them. Your own network still works.";
    case PH_PROP_KARMA:
        return "A radio is posing as networks your phone remembers. Turn "
               "Wi-Fi off until you leave.";
    case PH_PROP_JAM:
        return "The Wi-Fi band is being drowned out. Move away, or use a "
               "cable or mobile data.";
    case PH_PROP_HARVEST:
        return "Someone is collecting sign-ins to crack this Wi-Fi. Give it "
               "a long new password.";
    case PH_PROP_CHANGED:
        return "The Wi-Fi here is not as it was last time. Check what "
               "changed before you trust it.";
    case PH_PROP_WHISPER:
        return "A tone you cannot hear is playing, the kind used to track "
               "phones. Close apps using the mic.";
    case PH_PROP_TAMPER:
        return "Someone is sending forged frames at a network here. If it "
               "is yours, use a cable or mobile data.";
    case PH_PROP_SPAM:
        return "Phones here are being sent fake Bluetooth popups. Turn "
               "Bluetooth off and accept nothing.";
    case PH_PROP_TOOLBOX:
        return "Hacking hardware is active nearby. Take care what you join "
               "or pair with.";
    default:
        return NULL;
    }
}

/* The table every check page is built from. Order is the order the ring
 * arms them in; it is looked up by id, never by index. */
static const ph_check_t k_checks[] = {
    { "wifi.watch", "Kicked off Wi-Fi",
      "I listen for someone forcing phones and laptops off a Wi-Fi network.",
      PH_PROP_DEAUTH },
    { "wifi.twin", "Copycat network",
      "I look for a radio wearing the name of a network that is not its own.",
      PH_PROP_TWIN },
    { "wifi.mirage", "Fake network flood",
      "I look for a burst of made-up networks filling the Wi-Fi list.",
      PH_PROP_FLOOD },
    { "wifi.karma", "Bait network",
      "I look for a radio that answers to whatever name a phone asks for.",
      PH_PROP_KARMA },
    { "wifi.squall", "Jamming and noise",
      "I tell a busy channel from a broken one from one being jammed.",
      PH_PROP_JAM },
    { "wifi.harvest", "Password grab",
      "I look for someone collecting Wi-Fi sign-ins to crack them later.",
      PH_PROP_HARVEST },
    { "wifi.tamper", "Network tampering",
      "I look for forged and broken frames aimed at any network near you.",
      PH_PROP_TAMPER },
    { "wifi.sentinel", "What changed here",
      "I compare this place with the last time you swept it.",
      PH_PROP_CHANGED },
    { "wifi.census", "Weak networks",
      "I grade how hard each network near you would be to break into.",
      PH_PROP_CENSUS },
    { "wifi.ward", "Guard one network",
      "I stay on the one network you choose and watch what is aimed at it.",
      PH_PROP_WARD },
    { "wifi.probe", "What phones give away",
      "I show which saved network names the phones here are calling out.",
      PH_PROP_LEAK },
    { "rf.rival", "Hacking tools nearby",
      "I look for hacking hardware that gives itself away over the air.",
      PH_PROP_TOOLBOX },
    { "ble.vigil", "Trackers following you",
      "I look for an item tracker that keeps travelling with you.",
      PH_PROP_TAG },
    { "mic.whisper", "Hidden sound beacons",
      "I listen for tones too high to hear that track phones. I keep no audio.",
      PH_PROP_WHISPER },
    { "net.roster", "Devices around you",
      "I list every device in range and what each one leaves exposed.",
      PH_PROP_ROSTER },
    { "wifi.spectrum", "How busy the air is",
      "I show how much of each Wi-Fi channel is in use right now.",
      PH_PROP_SPECTRUM },
    { "wifi.locate", "Find a transmitter",
      "Walk with me toward a flagged radio: hotter, colder, here.",
      PH_PROP_LOCATE },
};

const char *const ph_group_attack[] = {
    "wifi.watch", "wifi.twin", "wifi.karma", "wifi.mirage", "wifi.harvest",
    "wifi.tamper", "wifi.ward", "wifi.squall", NULL };
const char *const ph_group_follow[] = { "ble.vigil", "mic.whisper", NULL };
const char *const ph_group_tools[] = { "rf.rival", NULL };
const char *const ph_group_place[] = {
    "wifi.census", "wifi.sentinel", "net.roster", "wifi.probe",
    "wifi.spectrum", "sys.survey", NULL };

static const struct {
    const char *const *members;
    const char *light;
} k_groups[PH_GROUP_N] = {
    [PH_GROUP_ATTACK] = { ph_group_attack, "ATTACK" },
    [PH_GROUP_FOLLOW] = { ph_group_follow, "FOLLOW" },
    [PH_GROUP_TOOLS]  = { ph_group_tools,  "TOOLS" },
    [PH_GROUP_PLACE]  = { ph_group_place,  "PLACE" },
};

const char *const *ph_group_members(ph_group_t g)
{
    return (unsigned)g < PH_GROUP_N ? k_groups[g].members : NULL;
}

uint8_t ph_group_of(const char *lens_id)
{
    if (!lens_id) {
        return PH_GROUP_NONE;
    }
    for (unsigned g = 0; g < PH_GROUP_N; g++) {
        for (unsigned k = 0; k_groups[g].members[k]; k++) {
            if (strcmp(k_groups[g].members[k], lens_id) == 0) {
                return (uint8_t)g;
            }
        }
    }
    return PH_GROUP_NONE;
}

const char *ph_group_light(ph_group_t g)
{
    return (unsigned)g < PH_GROUP_N ? k_groups[g].light : "";
}

uint8_t ph_light_fold(uint8_t have, uint8_t add)
{
    /* 4 (not listened yet) is the least; then 0, 1, 2, 3. */
    const int a = have > 4u ? -1 : have == 4u ? -1 : (int)have;
    const int b = add > 4u ? -1 : add == 4u ? -1 : (int)add;
    const int w = a > b ? a : b;
    return w < 0 ? 4u : (uint8_t)w;
}

/* ---- the home rim: four arcs, a tick for every armed check ------------ */

void ph_arc_span(ph_group_t g, float *lo, float *hi)
{
    float a = 0.0f, b = 0.0f;
    if ((unsigned)g < (unsigned)PH_GROUP_N) {
        /* Four equal arcs between the two edges kept off the notch, with a
         * gap between neighbours. Worked from the two ends, so the left
         * half is the mirror of the right whatever the constants become. */
        const float len = ((float)(PH_ARC_HI_DEG - PH_ARC_LO_DEG) -
                           (float)PH_ARC_GAP_DEG * (float)(PH_GROUP_N - 1)) /
                          (float)PH_GROUP_N;
        a = (float)PH_ARC_LO_DEG + (len + (float)PH_ARC_GAP_DEG) * (float)g;
        b = a + len;
    }
    if (lo) {
        *lo = a;
    }
    if (hi) {
        *hi = b;
    }
}

float ph_tick_deg(ph_group_t g, unsigned k, unsigned n)
{
    if ((unsigned)g >= (unsigned)PH_GROUP_N) {
        return 360.0f; /* the top: on the rim, and nobody's clock */
    }
    float lo, hi;
    ph_arc_span(g, &lo, &hi);
    if (n == 0u) {
        n = 1u;
    }
    if (k >= n) {
        k = n - 1u;
    }
    /* n cells, a tick in the middle of each: the first and last stand half
     * a cell in from the arc's ends, so two arcs' ticks never meet across
     * the gap between them. */
    return lo + (hi - lo) * ((float)k + 0.5f) / (float)n;
}

uint8_t ph_tick_of(bool reported, bool deaf, uint8_t level)
{
    if (!reported) {
        return PH_TICK_WAITING;
    }
    /* DEAF IS ASKED BEFORE THE LEVEL, AND THAT ORDER IS THE RULE.
     *
     * A check that could not hear is filed by the ring as "no opinion", and
     * every reader that turns the ring's states into the page's four levels
     * turns "no opinion" into nought - the level of looked-and-found-
     * nothing. So the level that arrives with a deaf check is not to be
     * believed, and is not looked at. */
    if (deaf) {
        return PH_TICK_DEAF;
    }
    if (level > (uint8_t)PH_TICK_ALARM) {
        return PH_TICK_WAITING; /* not a level: no reading, never quiet */
    }
    return level;
}

uint8_t ph_tick_light(uint8_t tick)
{
    return tick <= (uint8_t)PH_TICK_ALARM ? tick : 4u;
}

void ph_tick_bar(uint8_t tick, uint8_t grown, int16_t *r0, int16_t *r1,
                 uint8_t *w)
{
    const bool stub = (tick == (uint8_t)PH_TICK_DEAF);
    /* A deaf check is half a tick, and grows half as far with the radio:
     * it is never as long as one that is hearing. */
    const int rest = stub ? (PH_TICK_R0 + (PH_TICK_R1 - PH_TICK_R0) / 2) : PH_TICK_R1;
    const int reach = stub ? (PH_TICK_LIVE_R1 - PH_TICK_R1) / 2
                           : (PH_TICK_LIVE_R1 - PH_TICK_R1);
    const int end = rest + reach * (int)grown / 255;
    int wide = PH_TICK_W + (PH_TICK_LIVE_W - PH_TICK_W) * (int)grown / 255;
    /* NEVER WIDER THAN IT IS LONG. A round-ended line reaches half its
     * width past each of its points, so a bar as wide as it is long has no
     * line left to draw between them - and one wider would be drawn past
     * its own inner end, toward the words. The stub is the one that would. */
    if (wide > end - PH_TICK_R0 - 1) {
        wide = end - PH_TICK_R0 - 1;
    }
    if (r0) {
        *r0 = (int16_t)PH_TICK_R0; /* inward is where the words are */
    }
    if (r1) {
        *r1 = (int16_t)end;
    }
    if (w) {
        *w = (uint8_t)wide;
    }
}

int ph_arc_hit(int16_t dx, int16_t dy)
{
    const float r = sqrtf((float)dx * (float)dx + (float)dy * (float)dy);
    if (r < (float)PH_ARC_HIT_R0) {
        return -1;
    }
    /* Clockwise from 12 o'clock, then run on past 360 the way the arcs do:
     * everything left of straight down is the far side of the top. */
    float b = atan2f((float)dx, -(float)dy) * 57.29578f;
    if (ph_in_notch(b)) {
        return -1; /* the clock's, however near an arc's end */
    }
    if (b < 180.0f) {
        b += 360.0f;
    }
    const float slop = (float)PH_ARC_GAP_DEG / 2.0f;
    for (unsigned g = 0; g < (unsigned)PH_GROUP_N; g++) {
        float lo, hi;
        ph_arc_span((ph_group_t)g, &lo, &hi);
        if (b >= lo - slop && b < hi + slop) {
            return (int)g;
        }
    }
    return -1;
}

float ph_beam_between(float from_deg, float to_deg, uint32_t t_ms)
{
    if (from_deg == to_deg || t_ms >= PH_BEAM_SWEEP_MS) {
        return to_deg;
    }
    /* Ease in-out over the sweep, in fixed point - this runs every UI tick
     * and the device has no FPU worth spending here. The curve is the
     * standard smoothstep 3t^2 - 2t^3, which starts and ends at zero
     * velocity: the beam leaves one watch and arrives at the next without a
     * visible jerk at either end. */
    const int32_t t = (int32_t)t_ms * 1000 / (int32_t)PH_BEAM_SWEEP_MS;
    const int32_t e = (3 * t * t / 1000 - 2 * t * t / 1000 * t / 1000);
    return from_deg + (to_deg - from_deg) * (float)e / 1000.0f;
}

unsigned ph_check_count(void)
{
    return (unsigned)(sizeof k_checks / sizeof k_checks[0]);
}

const ph_check_t *ph_check_at(unsigned i)
{
    return (i < ph_check_count()) ? &k_checks[i] : NULL;
}

const ph_check_t *ph_check_of(const char *lens_id)
{
    if (!lens_id) return NULL;
    for (unsigned i = 0; i < ph_check_count(); i++) {
        if (strcmp(k_checks[i].id, lens_id) == 0) return &k_checks[i];
    }
    return NULL;
}

ph_prop_t ph_tool_prop_of(const char *lens_id)
{
    static const struct {
        const char *id;
        uint8_t prop;
    } k_tools[] = {
        { "sys.audit", PH_PROP_SYSTEM },
        { "sys.survey", PH_PROP_SURVEY },
        { "sys.ring", PH_PROP_RING },
        { "sys.aegis", PH_PROP_AEGIS },
        { "train.footprint", PH_PROP_FOOTPRINT },
    };
    if (!lens_id) return PH_PROP_NONE;
    for (unsigned i = 0; i < sizeof k_tools / sizeof k_tools[0]; i++) {
        if (strcmp(k_tools[i].id, lens_id) == 0) return (ph_prop_t)k_tools[i].prop;
    }
    return PH_PROP_NONE;
}

const char *ph_verdict_word(unsigned level)
{
    switch (level) {
    case 0:  return "ALL QUIET";
    case 1:  return "WORTH A LOOK";
    case 2:  return "TAKE CARE";
    case 3:  return "ACT ON THIS";
    default: return "LISTENING";
    }
}

const char *ph_mood_name(ph_mood_t m)
{
    static const char *const k_name[PH_MOOD_N] = {
        [PH_MOOD_CALM] = "calm",       [PH_MOOD_BLINK] = "blink",
        [PH_MOOD_HAPPY] = "happy",     [PH_MOOD_CURIOUS] = "curious",
        [PH_MOOD_WARY] = "wary",       [PH_MOOD_ALARM] = "alarm",
        [PH_MOOD_SLEEPY] = "sleepy",   [PH_MOOD_LOOK_L] = "look_l",
        [PH_MOOD_LOOK_R] = "look_r",   [PH_MOOD_ALARM_FLASH] = "alarm_flash",
        [PH_MOOD_LISTEN_A] = "listen_a", [PH_MOOD_LISTEN_B] = "listen_b",
        [PH_MOOD_BEAM_L] = "beam_l",   [PH_MOOD_BEAM_R] = "beam_r",
        [PH_MOOD_SPARKLE] = "sparkle",
        [PH_MOOD_TEA_A] = "tea_a",     [PH_MOOD_TEA_B] = "tea_b",
        [PH_MOOD_READ_A] = "read_a",   [PH_MOOD_READ_B] = "read_b",
        [PH_MOOD_RADAR_A] = "radar_a", [PH_MOOD_RADAR_B] = "radar_b",
        [PH_MOOD_CHEER_A] = "cheer_a", [PH_MOOD_CHEER_B] = "cheer_b",
        [PH_MOOD_SLEEPY_Z1] = "sleepy_z1", [PH_MOOD_SLEEPY_Z2] = "sleepy_z2",
        [PH_MOOD_WARY_B] = "wary_b",   [PH_MOOD_CURIOUS_B] = "curious_b",
        [PH_MOOD_LOOK_UP] = "look_up",
        [PH_MOOD_HELLO_1] = "hello_1", [PH_MOOD_HELLO_2] = "hello_2",
        [PH_MOOD_WAVE_A] = "wave_a",   [PH_MOOD_WAVE_C] = "wave_c",
        [PH_MOOD_SPARKLE_B] = "sparkle_b",
        [PH_MOOD_BLINK_HALF] = "blink_half",
        [PH_MOOD_TEA_LO] = "tea_lo",   [PH_MOOD_TEA_MID] = "tea_mid",
        [PH_MOOD_TEA_AHH] = "tea_ahh",
        [PH_MOOD_BEAM_FL] = "beam_fl", [PH_MOOD_BEAM_F] = "beam_f",
        [PH_MOOD_BEAM_FR] = "beam_fr",
        [PH_MOOD_RADAR_0] = "radar_0", [PH_MOOD_RADAR_C] = "radar_c",
        [PH_MOOD_READ_L] = "read_l",   [PH_MOOD_READ_R] = "read_r",
        [PH_MOOD_READ_TURN] = "read_turn",
        [PH_MOOD_LISTEN_L] = "listen_l", [PH_MOOD_LISTEN_R] = "listen_r",
        [PH_MOOD_CHEER_DN] = "cheer_dn",
        [PH_MOOD_ALARM_IN] = "alarm_in", [PH_MOOD_ALARM_MID] = "alarm_mid",
        [PH_MOOD_WARY_C] = "wary_c",   [PH_MOOD_SLEEPY_Z3] = "sleepy_z3",
        [PH_MOOD_YAWN] = "yawn",
        [PH_MOOD_SHIP_1] = "ship_1",
        [PH_MOOD_SHIP_2] = "ship_2",
        [PH_MOOD_SHIP_3] = "ship_3",
        [PH_MOOD_SHIP_4] = "ship_4",
        [PH_MOOD_SHIP_5] = "ship_5",
        [PH_MOOD_SHIP_6] = "ship_6",
        [PH_MOOD_SHIP_7] = "ship_7",
        [PH_MOOD_SHIP_8] = "ship_8",
        [PH_MOOD_MOTH_1] = "moth_1",
        [PH_MOOD_MOTH_2] = "moth_2",
        [PH_MOOD_MOTH_3] = "moth_3",
        [PH_MOOD_MOTH_4] = "moth_4",
        [PH_MOOD_MOTH_5] = "moth_5",
        [PH_MOOD_MOTH_6] = "moth_6",
        [PH_MOOD_BUB_1] = "bub_1",
        [PH_MOOD_BUB_2] = "bub_2",
        [PH_MOOD_BUB_3] = "bub_3",
        [PH_MOOD_BUB_4] = "bub_4",
        [PH_MOOD_BUB_5] = "bub_5",
        [PH_MOOD_BUB_6] = "bub_6",
        [PH_MOOD_SNEEZE_1] = "sneeze_1",
        [PH_MOOD_SNEEZE_2] = "sneeze_2",
        [PH_MOOD_SNEEZE_3] = "sneeze_3",
        [PH_MOOD_BEAM_L2] = "beam_l2",
        [PH_MOOD_BEAM_FL2] = "beam_fl2",
        [PH_MOOD_BEAM_FR2] = "beam_fr2",
        [PH_MOOD_BEAM_R2] = "beam_r2",
        [PH_MOOD_FLAG_A] = "flag_a",
        [PH_MOOD_FLAG_B] = "flag_b",
        [PH_MOOD_FLAG_C] = "flag_c",
        [PH_MOOD_FLAG_D] = "flag_d",
        [PH_MOOD_CUR_L] = "cur_l",
        [PH_MOOD_CUR_R] = "cur_r",
        [PH_MOOD_CUR_BLINK] = "cur_blink",
        [PH_MOOD_CUR_Q1] = "cur_q1",
        [PH_MOOD_CUR_Q3] = "cur_q3",
        [PH_MOOD_SEARCH_1] = "search_1",
        [PH_MOOD_SEARCH_2] = "search_2",
        [PH_MOOD_SEARCH_3] = "search_3",
        [PH_MOOD_SEARCH_4] = "search_4",
        [PH_MOOD_WARY_UP] = "wary_up",
        [PH_MOOD_WARY_SH1] = "wary_sh1",
        [PH_MOOD_WARY_SH2] = "wary_sh2",
        [PH_MOOD_WARY_BLINK] = "wary_blink",
        [PH_MOOD_ALARM_L] = "alarm_l",
        [PH_MOOD_ALARM_R] = "alarm_r",
        [PH_MOOD_ALARM_EX] = "alarm_ex",
        [PH_MOOD_ALARM_EX2] = "alarm_ex2",
        [PH_MOOD_SLEEPY_OUT] = "sleepy_out",
        [PH_MOOD_SLEEPY_NOD] = "sleepy_nod",
        [PH_MOOD_SNORE_1] = "snore_1",
        [PH_MOOD_SNORE_2] = "snore_2",
        [PH_MOOD_SNORE_3] = "snore_3",
        [PH_MOOD_CHEER_L] = "cheer_l",
        [PH_MOOD_CHEER_R] = "cheer_r",
        [PH_MOOD_DANCE_1] = "dance_1",
        [PH_MOOD_DANCE_2] = "dance_2",
        [PH_MOOD_DANCE_3] = "dance_3",
        [PH_MOOD_DANCE_4] = "dance_4",
        [PH_MOOD_JUGGLE_1] = "juggle_1",
        [PH_MOOD_JUGGLE_2] = "juggle_2",
        [PH_MOOD_JUGGLE_3] = "juggle_3",
        [PH_MOOD_JUGGLE_4] = "juggle_4",
        [PH_MOOD_STAR_1] = "star_1",
        [PH_MOOD_STAR_2] = "star_2",
        [PH_MOOD_STAR_3] = "star_3",
        [PH_MOOD_STAR_4] = "star_4",
        [PH_MOOD_JUGGLE_1B] = "juggle_1b",
        [PH_MOOD_JUGGLE_2B] = "juggle_2b",
        [PH_MOOD_JUGGLE_3B] = "juggle_3b",
        [PH_MOOD_JUGGLE_4B] = "juggle_4b",
        [PH_MOOD_STAR_1B] = "star_1b",
        [PH_MOOD_STAR_2B] = "star_2b",
        [PH_MOOD_STAR_3B] = "star_3b",
        [PH_MOOD_SEARCH_2B] = "search_2b",
        [PH_MOOD_SNORE_1B] = "snore_1b",
        [PH_MOOD_SNORE_2B] = "snore_2b",
        [PH_MOOD_JUGGLE_1A] = "juggle_1a",
        [PH_MOOD_JUGGLE_1C] = "juggle_1c",
        [PH_MOOD_JUGGLE_2A] = "juggle_2a",
        [PH_MOOD_JUGGLE_2C] = "juggle_2c",
        [PH_MOOD_JUGGLE_3A] = "juggle_3a",
        [PH_MOOD_JUGGLE_3C] = "juggle_3c",
        [PH_MOOD_JUGGLE_4A] = "juggle_4a",
        [PH_MOOD_JUGGLE_4C] = "juggle_4c",
    };
    return ((unsigned)m < PH_MOOD_N) ? k_name[m] : "?";
}

int ph_mood_hop(ph_mood_t prev, ph_mood_t now)
{
    if (prev == now) {
        return 0;
    }
    if (now == PH_MOOD_CHEER_A && prev == PH_MOOD_CHEER_DN) {
        return 8;
    }
    if (now == PH_MOOD_HELLO_2 && prev == PH_MOOD_HELLO_1) {
        return 5;
    }
    return 0;
}

void ph_sprite_pose(uint8_t *dst, const uint8_t *src, int w, int h,
                    int foot_x, int foot_y, int lean, int wide, int tall)
{
    const size_t n = (size_t)w * (size_t)h;
    if (!lean && wide == 1000 && tall == 1000) {
        memcpy(dst, src, n * 3u);
        return;
    }
    if (wide <= 0 || tall <= 0) return;
    const uint16_t *sc = (const uint16_t *)(const void *)src;
    const uint8_t *sa = src + n * 2u;
    uint16_t *dc = (uint16_t *)(void *)dst;
    uint8_t *da = dst + n * 2u;
    /* Where each drawn pixel comes from: turned back, then unstretched. */
    const float a = (float)lean * 0.1f * 3.14159265f / 180.0f;
    const float c = cosf(a), s = sinf(a);
    const float kx = 1000.0f / (float)wide, ky = 1000.0f / (float)tall;
    const int32_t dux = (int32_t)(c * kx * 65536.0f), dvx = (int32_t)(-s * ky * 65536.0f);
    for (int y = 0; y < h; y++) {
        const float ry = (float)(y - foot_y), rx = (float)-foot_x;
        int32_t u = (int32_t)(((c * rx + s * ry) * kx + (float)foot_x) * 65536.0f);
        int32_t v = (int32_t)(((-s * rx + c * ry) * ky + (float)foot_y) * 65536.0f);
        for (int x = 0; x < w; x++, u += dux, v += dvx, dc++, da++) {
            const int ix = u >> 16, iy = v >> 16;
            *dc = 0;
            *da = 0;
            if (ix < 0 || iy < 0 || ix >= w - 1 || iy >= h - 1) continue;
            const size_t at = (size_t)iy * (size_t)w + (size_t)ix;
            const uint32_t a00 = sa[at], a10 = sa[at + 1u];
            const uint32_t a01 = sa[at + (size_t)w], a11 = sa[at + (size_t)w + 1u];
            if ((a00 & a10 & a01 & a11) == 255u) {
                /* All of it there: the middle, and most of it. Red and blue
                 * are mixed in one half of a word and green in the other, in thirty-seconds. */
                const uint32_t qx = ((uint32_t)u >> 13) & 7u, qy = ((uint32_t)v >> 13) & 7u;
                const uint32_t q11 = (qx * qy) >> 1, q10 = qx * 4u - q11, q01 = qy * 4u - q11;
                const uint32_t q00 = 32u - q10 - q01 - q11;
                const uint32_t k = 0x07E0F81Fu;
                const uint32_t p00 = sc[at], p10 = sc[at + 1u];
                const uint32_t p01 = sc[at + (size_t)w], p11 = sc[at + (size_t)w + 1u];
                const uint32_t m = ((((p00 | (p00 << 16)) & k) * q00 + ((p10 | (p10 << 16)) & k) * q10 +
                                     ((p01 | (p01 << 16)) & k) * q01 + ((p11 | (p11 << 16)) & k) * q11) >> 5) & k;
                *dc = (uint16_t)(m | (m >> 16));
                *da = 255u;
                continue;
            }
            if (!(a00 | a10 | a01 | a11)) continue;
            const uint32_t fx = ((uint32_t)u >> 12) & 15u, fy = ((uint32_t)v >> 12) & 15u;
            const uint32_t w11 = fx * fy, w10 = fx * 16u - w11, w01 = fy * 16u - w11;
            const uint32_t w00 = 256u - w10 - w01 - w11;
            /* Each corner's colour counts for as much as it is there, or the
             * clear pixels round the edge, which are black, draw a fringe. */
            const uint32_t p00 = w00 * a00, p10 = w10 * a10, p01 = w01 * a01, p11 = w11 * a11;
            const uint32_t sum = p00 + p10 + p01 + p11;
            if (sum < 128u) continue;
            const uint32_t c00 = sc[at], c10 = sc[at + 1u];
            const uint32_t c01 = sc[at + (size_t)w], c11 = sc[at + (size_t)w + 1u];
            const uint32_t r = ((c00 >> 11) * p00 + (c10 >> 11) * p10 + (c01 >> 11) * p01 + (c11 >> 11) * p11 + sum / 2u) / sum;
            const uint32_t g = (((c00 >> 5) & 63u) * p00 + ((c10 >> 5) & 63u) * p10 +
                                ((c01 >> 5) & 63u) * p01 + ((c11 >> 5) & 63u) * p11 + sum / 2u) / sum;
            const uint32_t b = ((c00 & 31u) * p00 + (c10 & 31u) * p10 + (c01 & 31u) * p01 + (c11 & 31u) * p11 + sum / 2u) / sum;
            *dc = (uint16_t)((r << 11) | (g << 5) | b);
            *da = (uint8_t)((sum + 128u) >> 8);
        }
    }
}

#define HOLD_FOOT 154.0f

static float mix(float a, float b, float t)
{
    return a + (b - a) * (t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t);
}

static uint8_t even(float px)
{
    return (uint8_t)(2u * (unsigned)(px / 2.0f + 0.5f)); /* centred on a pixel */
}

float ph_hold_head(int v)
{
    const float t = mix(0.0f, 1.0f, (float)v / (float)PH_HOLD_FULL);
    /* Away gently, then a steady climb: a light gathering way. */
    return PH_HOLD_SPAN_DEG * t * (0.75f + 0.25f * t);
}

ph_hold_dot_t ph_hold_rest(unsigned k, int v)
{
    const float up = PH_HOLD_SPAN_DEG * (float)k / (float)(PH_HOLD_SIDE - 1u);
    ph_hold_dot_t o = { up, 0, 0, 0 };
    /* It comes up out of the comet's tail and is settled by its end. */
    const float t = (ph_hold_head(v) - up) / PH_HOLD_TAIL_DEG;
    if (k >= PH_HOLD_SIDE || v <= 0 || t <= 0.0f) {
        return o;
    }
    o.px = 6u;
    o.opa = (uint8_t)mix(0.0f, 190.0f, t);
    return o;
}

ph_hold_dot_t ph_hold_bead(unsigned j, int v)
{
    const float t = (float)j / (float)PH_HOLD_BEADS;
    ph_hold_dot_t o = { ph_hold_head(v) - 0.9f * PH_HOLD_TAIL_DEG * t, 0, 0, 0 };
    if (j >= PH_HOLD_BEADS || v <= 0 || o.up < 0.0f) {
        return o;
    }
    const float in = (float)v / 90.0f; /* lit as it sets off, not switched on */
    o.px = even(mix(12.0f, 4.0f, t));
    o.opa = (uint8_t)mix(0.0f, mix(255.0f, 40.0f, t), in);
    o.white = (uint8_t)mix(255.0f, 0.0f, t * 1.25f);
    return o;
}

float ph_hold_bearing(unsigned side, float up)
{
    return side == 0u ? HOLD_FOOT - up : 360.0f - HOLD_FOOT + up;
}

const ph_tour_step_t *ph_tour_step(unsigned step)
{
    static const ph_tour_step_t k_step[PH_TOUR_STEPS] = {
        { "Hello", "I'm your keeper.", "I only ever listen.",
          "tap, or hold to skip", PH_TOUR_TAP },
        { "Look around", "Swipe left or right", "to change places.",
          "try it now", PH_TOUR_SIDE },
        { "Ask me", "Tap me in the middle", "to see what I found.",
          "try it now", PH_TOUR_TAP },
        { "Come home", "Press and hold", "to come back to me.",
          "hold to fill the ring", PH_TOUR_HOLD },
        { "Settings", "Swipe down for sound,", "light and sleep.",
          "try it now", PH_TOUR_PULL },
        { "Colours", "My lamp and words", "use these four.",
          "tap to go on", PH_TOUR_TAP },
        { "Attacks", "If I see an attack,", "I'll warn you fast.",
          "tap to go on", PH_TOUR_TAP },
        { "Ready", "Nothing here sends.", "Tap me to begin.",
          "tap me", PH_TOUR_TAP },
    };
    return &k_step[step < PH_TOUR_STEPS ? step : 0u];
}

unsigned ph_tour_next(unsigned step, unsigned n, ph_tour_do_t teaches,
                      ph_tour_do_t did, bool forward)
{
    if (step >= n) {
        return n;
    }
    if (did == PH_TOUR_ON || (did != PH_TOUR_OTHER && did == teaches)) {
        return step + 1u;
    }
    if (did == PH_TOUR_SIDE && forward) {
        return step + 1u;
    }
    if (did == PH_TOUR_BACK || did == PH_TOUR_SIDE) {
        return step ? step - 1u : 0u;
    }
    /* Somebody who knows the device leaves from the first step, by the
     * gesture that means home everywhere else; the step says so. */
    if (did == PH_TOUR_HOLD && step == 0u) {
        return n;
    }
    return step;
}

static bool is_bluetooth_spam(const char *src)
{
    return src && strcmp(src, "rf.rival") == 0;
}

bool ph_attack_interrupts(int conf, const char *src)
{
    return conf >= (int)PH_CONF_HIGH || (conf >= (int)PH_CONF_MED && is_bluetooth_spam(src));
}

const char *ph_attack_stopped(const char *src)
{
    /* In the attack's own terms: three of them are not about a network. */
    if (src && strcmp(src, "mic.whisper") == 0) {
        return "The tone has stopped. It may come back. Tap me to clear.";
    }
    if (src && strcmp(src, "wifi.squall") == 0) {
        return "The jamming has stopped. It may come back. Tap me to clear.";
    }
    if (src && strcmp(src, "wifi.sentinel") == 0) {
        return "This place is back to what I learned. Tap me to clear.";
    }
    return is_bluetooth_spam(src)
        ? "The attack has stopped. It may come back, so keep Bluetooth "
          "off a while. Tap me to clear."
        : "The attack has stopped. It may come back, so stay "
          "off this network a while. Tap me to clear.";
}

bool ph_alert_swallows(uint64_t now_us, uint64_t alert_at_us)
{
    return alert_at_us && now_us >= alert_at_us &&
           now_us - alert_at_us < PH_ALERT_GUARD_US;
}

unsigned ph_card_page(uint32_t elapsed_ms, uint32_t page_ms, unsigned pages)
{
    if (pages < 2u || !page_ms) {
        return 0;
    }
    return (unsigned)((elapsed_ms / page_ms) % pages);
}

const char *ph_attack_say(const char *watch_id)
{
    static const struct { const char *id; const char *say; } k_attack[] = {
        { "wifi.watch",    "someone is deauthing" },
        { "wifi.mirage",   "fake networks flooding" },
        { "wifi.karma",    "a radio answering all" },
        { "wifi.twin",     "an evil twin" },
        { "wifi.squall",   "the band is jammed" },
        { "wifi.harvest",  "handshakes being taken" },
        /* Forged or broken frames at one network, whichever network. */
        { "wifi.tamper",   "a network tampered with" },
        { "wifi.sentinel", "this site has changed" },
        { "rf.rival",      "Bluetooth spam" },
        { "mic.whisper",   "a silent tracking tone" },
        /* The one network you asked to be guarded. It was missing, so its
         * alarm never left the ring. */
        { "wifi.ward",     "attack on your network" },
    };
    if (!watch_id) {
        return NULL;
    }
    for (unsigned i = 0; i < sizeof(k_attack) / sizeof(k_attack[0]); i++) {
        if (strcmp(watch_id, k_attack[i].id) == 0) {
            return k_attack[i].say;
        }
    }
    return NULL;
}

uint8_t ph_chime_band(const struct pharos_lens_display *d)
{
    if (!d || d->deaf) {
        return 0;
    }
    if (d->has_alert) {
        /* The lens's own ring severity: noted is not a sound, elevated is
         * the two rising notes, alarm is the alarm. */
        switch (d->alert) {
        case 3:  return 4;
        case 2:  return 3;
        case 1:  return 1;
        default: return 0;
        }
    }
    if (!d->has_score) {
        return 0;
    }
    /* The thresholds the face colours by, so what is heard and what is
     * seen cannot disagree. */
    if (d->score >= 75) return 4;
    if (d->score >= 60) return 3;
    if (d->score >= 40) return 2;
    if (d->score >= 20) return 1;
    return 0;
}

/* Pharos - the catalogue: what a thing IS, in words somebody would use
 *
 * Pure C, host-tested, no allocation.
 *
 * ---------------------------------------------------------------------------
 * WHY THIS EXISTS
 *
 * Pharos could already tell you that a radio was present, how strong it was,
 * how its network was configured and whether anything was attacking it. What
 * it could not tell you was the only thing most people actually want to know:
 *
 *     WHAT IS IT?
 *
 * "2 networks, 1 at risk" is a statistic. "An Axon body camera" is an answer.
 * A device that reports the first and withholds the second has done the hard
 * part and stopped before the useful part.
 *
 * So the catalogue maps hardware to a NAME and a CATEGORY. The name is what
 * goes on the glass and it is written the way a person would say it out loud.
 * The category is what gets counted on the front page.
 *
 * ---------------------------------------------------------------------------
 * EVERY ROW IS DERIVED FROM A PRIMARY SOURCE, AND SAYS WHICH
 *
 * The comparable open-source detector for the "Cheap Yellow Display",
 * SquachWatch-CYD, has a far broader signature table than this and the idea
 * of a per-signature confidence grade is theirs. Credit where it is due. None
 * of their table is here and none of it can be: they are GPL-3.0 and this is
 * MIT. Every prefix below was looked up in the IEEE registry while this file
 * was written, and tools/check_catalogue.py re-checks all of them against the
 * live registry so a row cannot rot into a confident lie.
 *
 * That matters more than it sounds. Their own published audit found that one
 * of forty-nine prefixes labelled "Flock" was registered to Flock, and that a
 * block labelled "Vigilant" belongs to Sonos - so every Sonos speaker in
 * range was logged as a plate reader for eleven releases. A table nobody can
 * check is a rumour with a version number.
 *
 * Two rules keep this one honest, both enforced in test_catalogue.c:
 *
 *   1. NO ROW MAY MATCH THIS BOARD'S OWN CHIP. Espressif holds 374 OUI
 *      assignments. A "flag any ESP32 as a possible camera" rule would make
 *      every Pharos somebody else's surveillance device, and the rival
 *      project shipped exactly that bug under an "Arlo" label.
 *
 *   2. A GRADE MUST BE LEGAL FOR ITS SOURCE. ph_conf_legal() refuses a
 *      registry hit graded LOW (it would be filtered away and never seen) and
 *      an unsourced guess graded above LOW (it would alarm on a hunch).
 *
 * ---------------------------------------------------------------------------
 * WHAT A HIGH GRADE DOES AND DOES NOT CLAIM
 *
 * HIGH means the IEEE registry says this block belongs to this company and
 * that company makes essentially one kind of thing. Axon Enterprise holds
 * exactly one assignment and makes body cameras; if a radio's first three
 * bytes are 00:25:DF, calling it an Axon is as close to fact as radio gets.
 *
 * MEDIUM means the block is right and the PRODUCT is an inference. Meta
 * Platforms holds thirteen assignments and ships smart glasses, VR headsets
 * and video-calling screens on them; "a Meta device" is checkable and "Meta
 * smart glasses" is a guess wearing a registry's authority. The name says the
 * honest one.
 *
 * Nothing here is ever evidence of wrongdoing. A doorbell camera on a house
 * is a doorbell camera on a house. The catalogue names what is present; it
 * never says anybody should do anything about it, and it never says a place
 * is safe because the list is short.
 */
#ifndef PHAROS_CATALOGUE_H
#define PHAROS_CATALOGUE_H

#include <stdbool.h>
#include <stdint.h>

#include "pharos_conf.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- the categories --------------------------------------------------
 *
 * Six, because six counts fit across this circle at a size worth reading and
 * because a seventh would be a distinction the person holding it does not
 * make. These are the words on the front page.
 */
typedef enum {
    /* FIXED SURVEILLANCE INFRASTRUCTURE - the things whose job is to watch a
     * place. Mostly cameras, which is why the counter says CAMERAS, and it
     * also carries the acoustic sensors: a gunshot detector has no lens and
     * is unambiguously part of the same furniture. The NAME on the glass
     * always says which, so the category never has to carry that weight. */
    PCAT_CAMERA = 0,
    PCAT_TRACKER,   /* item tags that travel with a person        */
    /* THERE IS NO SKIMMER CATEGORY, AND THAT IS DELIBERATE.
     *
     * One was here, on the front page, reading zero. It could never read
     * anything else: the card skimmers people actually want to find are the
     * HC-05 and HC-06 modules documented in fuel-pump skimmers for a decade,
     * those are CLASSIC Bluetooth, and this radio is deaf to them. The only
     * thing it can see is the BLE serial-bridge family, which Vigil reports
     * as a bridge and expressly refuses to call a skimmer, because the
     * identical module sits inside hobby electronics and cheap door locks.
     *
     * A counter reading zero does not say "I cannot see these". It says
     * "I looked, and there are none" - which is the exact false
     * reassurance pharos_vigil.h is loud about: a quiet screen is not
     * evidence that a pump is clean, and anyone told otherwise has been
     * misled. Advertising a capability this device has deliberately
     * refused is worse than a blank space, so there is a blank space. */
    PCAT_DRONE,     /* aircraft broadcasting Remote ID            */
    PCAT_ATTACK,    /* not a device: something being done to the air */
    PCAT_TOOL,      /* somebody else's pentest hardware           */
    PCAT_LEAK,      /* a device broadcasting the networks it remembers */
    PCAT_N,
} pcat_cat_t;

/* The counter label, for the front page. One word, upper case, at most eight
 * characters - the tally cell is 104 px and PS_TYPE_MICRO is 14. */
const char *pcat_cat_label(pcat_cat_t c);

/* The category in a sentence: "a camera", "a tracker". Used when a sighting
 * has a category and no better name. */
const char *pcat_cat_phrase(pcat_cat_t c);

/* ---- a signature ------------------------------------------------------ */

typedef struct {
    const char *name;   /* "Axon body camera" - what goes on the glass   */
    uint8_t oui[3];
    uint8_t cat;        /* pcat_cat_t                                     */
    uint8_t conf;       /* ph_conf_t                                      */
    uint8_t src;        /* ph_src_t                                       */
    /* The registrant exactly as the IEEE registry writes it, so the audit
     * can compare strings instead of trusting this file's spelling, and so
     * the detail page can show what the claim rests on. */
    const char *registrant;
} pcat_sig_t;

/* The whole table, for the audit and for the Logbook. */
const pcat_sig_t *pcat_table(unsigned *count);

/* What is this, if we know? Returns NULL when the first three bytes match
 * nothing - which is the common case and is not a failure.
 *
 * A LOCALLY ADMINISTERED address can never match. Bit 1 of the first byte
 * means the address was chosen by the device rather than assigned by the
 * IEEE, so no registry claim about it can be true; matching one would report
 * a randomised phone as whatever vendor happened to collide. */
const pcat_sig_t *pcat_lookup(const uint8_t mac[6]);

/* Is this prefix one of the ones this very board ships with? The guard that
 * stops a Pharos reporting another Pharos - or any ESP32 - as surveillance
 * hardware. Exposed so the audit can assert no row trips it. */
bool pcat_is_own_chip(const uint8_t oui[3]);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_CATALOGUE_H */

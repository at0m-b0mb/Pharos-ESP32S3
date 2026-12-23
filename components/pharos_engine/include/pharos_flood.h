/* Pharos - beacon-flood / SSID-spam detection
 *
 * Pure C. This is the lens that watches for the attack the ESP32 world is most
 * famous for: a radio rapidly beaconing hundreds of fabricated network names
 * to spam every phone's Wi-Fi list. Evil-M5Project ships it; so does half of
 * cheap-hardware Twitter. Pharos does the opposite - it detects it, without
 * transmitting a single frame - which is the whole point of the project made
 * concrete against the exact thing it is the inverse of.
 *
 * The detection rests on three things a flood cannot hide, and one thing an
 * honest-but-busy city cannot help doing, which is the false positive we must
 * defeat:
 *
 *   VOLUME    - brand-new SSIDs appear far faster than any real environment
 *               introduces them. A street corner in a city gains a new SSID
 *               every few minutes; a flood invents dozens per second.
 *   EPHEMERAL - flood SSIDs beacon a handful of times and vanish (the attacker
 *               rotates the list), so most names are heard once or twice and
 *               never again. Real networks beacon steadily, forever.
 *   SYNTHETIC - one transmitter wearing many faces uses locally-administered
 *               (software) BSSIDs, and a single flooding tool tends to reuse
 *               structure - the same vendor prefix across dozens of names.
 *
 * The false positive: a dense urban or corporate rooftop genuinely has many
 * SSIDs. So VOLUME alone is capped below the alarm band - a lot of networks is
 * a lot of networks. It only becomes a flood when those names are also
 * ephemeral or synthetic. Many SSIDs is not an attack, exactly as many BSSIDs
 * is not an attack in pharos_twin.
 *
 * And, as everywhere, the confidence ceiling: "these names never beacon again"
 * is a claim a hopping receiver is poorly placed to make, so it is scaled by
 * measured dwell and the verdict never reads certain.
 */
#ifndef PHAROS_FLOOD_H
#define PHAROS_FLOOD_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PF_SSID_MAX     32
#define PF_MAX_SSIDS   128 /* distinct network names tracked */
#define PF_MAX_OUI      32 /* distinct BSSID prefixes tracked */

#define PF_FAM_VOLUME    (1u << 0) /* new names per second        */
#define PF_FAM_EPHEMERAL (1u << 1) /* names seen once, then gone  */
#define PF_FAM_SYNTHETIC (1u << 2) /* software / patterned BSSIDs */
/* THE BEACON ITSELF IS UNDERDRESSED.
 *
 * The other three families need TIME. Volume is a rate, ephemerality is the
 * observation that names never came back - an absence, and the claim a hopping
 * receiver is least entitled to make - and even synthetic addressing wants
 * several names before the pattern shows.
 *
 * This one needs a single frame. A real access point's beacon is crowded:
 * rates, DS, TIM, country, ERP, extended rates, RSN, HT capabilities, HT
 * operation, extended capabilities, often VHT, WMM and a WPS vendor element.
 * Twelve to twenty is ordinary. A beacon assembled by a flooding tool carries
 * the minimum that makes a phone list the name - an SSID, some rates, a
 * channel - because that is all the author had to write.
 *
 * So it is positive evidence about a frame that ARRIVED, rather than an
 * inference from frames that did not. */
#define PF_FAM_POVERTY   (1u << 3)

/* Below this many elements a beacon is doing the bare minimum. Set well under
 * what any real access point emits so that an unusually terse but genuine AP
 * is not accused: the gap between 4 and 12 is wide, and this sits at the
 * bottom of it. */
#define PF_IE_POOR 6u

typedef enum {
    PF_BAND_QUIET = 0,   /*  0-19  ordinary airspace                */
    PF_BAND_BUSY,        /* 20-44  many networks, all persistent    */
    PF_BAND_SUSPICIOUS,  /* 45-69  churny names, evidence thin      */
    PF_BAND_FLOOD_LIKELY,/* 70-100 beacon flood likely              */
} pf_band_t;

#define PF_NOTE_THIN_DWELL (1u << 0) /* hopping: churn claim is weak    */
#define PF_NOTE_TABLE_FULL (1u << 1) /* more names than we can track    */
#define PF_NOTE_URBAN      (1u << 2) /* many names, but they persist    */
#define PF_NOTE_SHORT      (1u << 3) /* window too short to judge rate  */
#define PF_NOTE_LEARNING   (1u << 4) /* first turn: nothing to compare  */
#define PF_NOTE_STANDING   (1u << 5) /* a fixed list, still on the air  */

/* THE FLOOD THAT STOPS INVENTING AND SIMPLY STAYS.
 *
 * Volume, ephemerality and the share of made-up addresses among NEW names
 * all measure novelty, and the commonest flood of all has none after its
 * first second: a fixed list of names, each re-sent ten times a second from
 * the same block of addresses for as long as the tool is left running.
 * Every one of those counters decays to nothing while sixty fabricated
 * names sit in every phone's list, and the verdict went quiet under it.
 *
 * So the address family is also read off the table as it stands: of the
 * names heard in the last PF_LIVE_US, how many arrive in a bare beacon (see
 * PF_IE_POOR) AND from an address that is locally administered or shares
 * its first five bytes with another such name's. Both at once, per name,
 * because each alone is ordinary: a mesh puts its guest network on a
 * locally administered address and one vendor's access points sit on
 * consecutive ones, but all of those beacon fully dressed. Fewer than
 * PF_STANDING_NAMES such names is not read at all.
 *
 * It lights the same SYNTHETIC family - it is the same observation, made of
 * what is here instead of what just arrived - and is weighed on the same
 * curve. It is not a rate, so the short-window cap does not hold it down;
 * what it earns with the bare-beacon family tops out in SUSPICIOUS. */
#define PF_LIVE_US 30000000ull

/* How long a name heard once or twice goes on being evidence of churn. The
 * table lets nothing go until it needs the room, so without this a flood was
 * evidence against the next new name until the device was restarted. Longer
 * than a slow flood needs to show itself, and no longer than a drill's
 * findings stay marked as one (drill_tail_us). Counted from both sides of
 * the share, so it can only lower it. */
#define PF_EPHEMERAL_US 120000000ull
#define PF_STANDING_NAMES 8u

/* Floors on the rate's denominator. See the comment at the arithmetic in
 * pf_evaluate(): every one of these exists because without it a thin sample
 * produces a large number, and a large number is what somebody acts on. */
#define PF_MIN_WINDOW_MS 3000u        /* no rate from under three seconds  */
#define PF_LEARN_MS 30000u            /* this much listening has learned   */
#define PF_MIN_DWELL_PERMIL 60u       /* 13 channels: ~77 is honest        */
#define PF_MIN_NAMES_TO_EXTRAPOLATE 8u
/* A thin sample is not extrapolated at all. Multiplying three names by
 * thirteen because the receiver was hopping is arithmetic, not evidence, and
 * the number it produces is the one somebody acts on. */
#define PF_THIN_SAMPLE_FACTOR 1u

typedef struct {
    uint16_t dwell_permil;
    uint16_t bus_yield_permil;
    uint32_t window_ms;
    /* The time of the judgement, for deciding which names are still on the
     * air. 0 = not given: the newest beacon's time is used, which is right
     * while beacons are arriving and never lets a silent table go stale. */
    uint64_t now_us;
} pf_context_t;

typedef struct {
    char name[PF_SSID_MAX + 1];
    uint8_t len;
    uint16_t beacons;
    uint8_t bssid[6];  /* the address its newest beacon came from */
    uint64_t first_us;
    uint64_t last_us;
    bool in_use;
    bool bare;         /* its newest measured beacon was under PF_IE_POOR */
} pf_ssid_t;

/* NAMES THE TABLE HAS LET GO.
 *
 * The table holds PF_MAX_SSIDS names and gives up the one heard longest
 * ago. Where there are more names than that in range - a city centre, flats
 * with a view - a hopping receiver comes back round to a channel and finds
 * the names it met there pushed out by the other twelve channels'. Every
 * one of them was then "new" again: counted into the VOLUME rate, started
 * again at one beacon and so read as a name that came and went. Three
 * hundred honest networks were three hundred new ones a lap, for ever, and
 * the verdict sat at SUSPICIOUS for as long as the device stayed in that
 * street.
 *
 * So what the table lets go is remembered a little longer and far more
 * cheaply: a hash of the name, how many beacons it had, when it was last
 * heard. A name that comes back within PF_SEEN_US is taken back in with its
 * count, and is not new. A flood's names were never here before, so they
 * are found in nothing and counted exactly as they were.
 *
 * PF_SEEN is that memory's size, in sets of PF_SEEN_WAYS: a set that is
 * full gives up its oldest. Past table and memory together - some six
 * hundred names in range at once - names are new again; so is a name not
 * heard for ten minutes, which is what new means. */
#define PF_SEEN       512u
#define PF_SEEN_WAYS    8u
#define PF_SEEN_US  600000000ull /* 10 min */

typedef struct {
    uint32_t hash;     /* of the name; 0 = empty */
    uint16_t beacons;  /* as the table counted them */
    uint64_t last_us;
} pf_seen_t;

typedef struct {
    uint8_t oui[3];
    uint16_t names;   /* distinct SSIDs seen from this prefix */
    bool local;       /* locally-administered (software) prefix */
    bool in_use;
} pf_oui_t;

typedef struct {
    pf_ssid_t ssids[PF_MAX_SSIDS];
    unsigned n_ssids;
    pf_oui_t ouis[PF_MAX_OUI];
    unsigned n_ouis;
    pf_seen_t seen[PF_SEEN]; /* see PF_SEEN */
    uint32_t total_beacons;
    uint32_t distinct_created;   /* SSIDs ever admitted, incl. evicted */
    /* ...and how many of those arrived on a locally administered (made-up)
     * address. Counted here, not read back from the prefix table: a flood
     * tool that randomises the whole address gives every name its own
     * prefix, the 32-row table fills on the first 32, and the family that
     * exists to catch made-up addresses then saw 32 of 700. Halved with
     * distinct_created at each turn, so the share stays a share. */
    uint32_t local_created;
    uint32_t evictions;
    uint64_t first_us, last_us;
    bool overflow;
    uint32_t ie_measured; /* beacons whose elements we counted    */
    uint32_t ie_poor;     /* ...of which were bare-minimum frames */

    /* TURNS. In the watchtower Mirage holds the radio for a few seconds of
     * every lap, and it used to be reset at the start of each one - so every
     * network in an ordinary home was "brand new" every five seconds, twelve
     * names in five seconds became 1300 new names a minute, a hopping
     * receiver heard most of them only once or twice, and the device
     * announced a beacon flood on a quiet street. Photographed on a real
     * bench on 2026-11-30, with a chime.
     *
     * Now the table persists across turns and a turn is marked instead
     * (pf_turn_begin). VOLUME is measured over the CURRENT turn against the
     * names the table already knew, and the first turn is LEARNING: it has
     * nothing to compare against, so it may not pass BUSY - until it has
     * heard PF_LEARN_MS over all turns, so a screen held open from boot
     * can still alarm and a home met a piece at a time does not.
     * Each turn also halves the composition totals (see pf_turn_begin).
     * A caller that never marks a turn gets the old lifetime behaviour. */
    uint16_t turns;
    uint32_t turn_created;
    uint64_t turn_first_us, turn_last_us;
    /* Listening time in the turns before this one. LEARNING lasts until
     * the turns together reach PF_LEARN_MS: a hopping receiver hears a
     * home a piece at a time, so the second and third short turns still
     * meet names the table has never seen. */
    uint64_t learned_us;
} pf_engine_t;

typedef struct {
    uint8_t score;
    uint8_t raw_score;
    uint8_t ceiling;
    uint8_t families;
    uint8_t notes;
    pf_band_t band;

    uint8_t c_volume, c_ephemeral, c_synthetic;

    uint16_t distinct_ssids;
    uint16_t new_per_min_x10;    /* duty-corrected novelty rate     */
    uint16_t ephemeral_permil;   /* share of names seen <= 2 times  */
    uint16_t synthetic_permil;   /* share of names on software MACs */
    uint8_t widest_oui_names;    /* most SSIDs from one prefix      */
    const char *headline;
    uint8_t c_poverty;
    uint16_t poverty_permil; /* share of measured beacons that were bare */
    uint32_t ie_measured;
    /* The table as it stands (see PF_NOTE_STANDING): names heard inside
     * PF_LIVE_US, how many of those are bare beacons on made-up or
     * one-block addresses, and when one of those was last heard. */
    uint16_t live_names;
    uint16_t standing_names;
    uint64_t standing_last_us;
} pf_verdict_t;

void pf_reset(pf_engine_t *e);

/* The receiver has just been handed to this engine again. Keeps everything
 * learned; starts a fresh count of names never heard before. */
void pf_turn_begin(pf_engine_t *e);

/* One beacon: a network name announced by a BSSID. */
void pf_observe(pf_engine_t *e, const uint8_t bssid[6], const char *ssid,
                uint8_t len, uint64_t t_us);

/* The same, plus how many information elements the beacon carried.
 *
 * `ie_count` of 0 means NOT MEASURED - a caller that cannot count them, or a
 * frame that is not a beacon - and never counts as evidence of poverty. A
 * detector must not read its own missing instrumentation as a finding. */
void pf_observe_ies(pf_engine_t *e, const uint8_t bssid[6], const char *ssid,
                    uint8_t len, uint8_t ie_count, uint64_t t_us);

void pf_evaluate(const pf_engine_t *e, const pf_context_t *ctx, pf_verdict_t *out);

uint8_t pf_ceiling(const pf_context_t *ctx);

/* ---- LISTENING ALL THE TIME: fixed windows instead of turns ------------
 *
 * Mirage used to count over "its turn" - the five seconds a lap of the
 * watchtower gave it. It now hears every beacon the receiver hears,
 * whichever detector holds the radio, so a turn is no longer a thing that
 * happens to it and the counting window has to be marked by the clock.
 *
 * A window is PF_WINDOW_US long. It is NOT closed while a flood is being
 * counted: closing it zeroes the count of new names, and a verdict that
 * dipped to quiet for a second every twelve would flap an alarm that is
 * still true. "Being counted" means the last verdict was a finding AND a
 * name nobody had met arrived inside PF_WINDOW_LIVE_US; a flood that has
 * stopped therefore closes its window at the next boundary, and one that
 * never stops is still cut at PF_WINDOW_MAX_US so the composition totals
 * decay (see pf_turn_begin).
 *
 * The window also remembers which channel the beacons came from. The
 * receiver's share of THAT channel is the honest dwell for the ceiling: a
 * flood heard in passing while hopping is capped until something camps. */
#define PF_WINDOW_US      12000000ull
#define PF_WINDOW_LIVE_US  3000000ull
#define PF_WINDOW_MAX_US  60000000ull
#define PF_WINDOW_CHANNELS 15 /* index = channel, 0 unused */
typedef struct {
    uint64_t start_us;     /* 0 = not started                        */
    uint64_t last_new_us;  /* the newest never-met name, 0 = none    */
    uint16_t heard[PF_WINDOW_CHANNELS]; /* beacons per channel, this window */
} pf_window_t;

/* One beacon: where the receiver was tuned, and whether the engine had
 * never met its name (the caller compares pf_new_names() before and after
 * pf_observe_ies). */
void pf_window_note(pf_window_t *w, uint8_t channel, bool was_new, uint64_t t_us);
/* Should the window close now? `finding` is whether the last verdict was a
 * finding (score at or over the SUSPICIOUS floor). */
bool pf_window_due(const pf_window_t *w, uint64_t now_us, bool finding);
/* Close it: the caller calls pf_turn_begin(engine) alongside. */
void pf_window_roll(pf_window_t *w, uint64_t now_us);
/* The channel most of this window's beacons came from, 0 if none yet. */
uint8_t pf_window_channel(const pf_window_t *w);
/* Is a flood still arriving: a never-met name inside PF_WINDOW_LIVE_US. */
bool pf_window_live(const pf_window_t *w, uint64_t now_us);
/* A counter that rises by one for each never-met name (compare it before
 * and after pf_observe_ies; do not compare across pf_turn_begin, which
 * halves it). For pf_window_note's `was_new`. */
uint32_t pf_new_names(const pf_engine_t *e);
const char *pf_band_name(pf_band_t band);
const char *pf_band_advice(pf_band_t band);
/* The advice for THIS verdict: the band's, except where the band's words
 * describe names coming and going and these ones are not. */
const char *pf_advice(const pf_verdict_t *v);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_FLOOD_H */

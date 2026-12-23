/* Pharos - the sightings book: what has been found, by name
 *
 * Pure C, host-tested, no allocation.
 *
 * ---------------------------------------------------------------------------
 * THE ONE PLACE THAT KNOWS WHAT IS HERE
 *
 * Twenty-one detectors ran continuously and each one knew a piece of the
 * answer. The Survey accumulated statistics about the room; Aegis latched
 * attacks; Vigil knew about trackers; Rival knew about somebody else's
 * hardware. Nothing held all of it, so the front page could only show counts
 * - "2 networks, 1 at risk" - and the actual answer, the one a person asks
 * for, was four presses inside whichever lens happened to have found it:
 *
 *     WHAT IS HERE? An Axon body camera. A card skimmer. Somebody
 *     deauthenticating clients off the network in this building.
 *
 * This is where every detector reports that. One book, written to by all of
 * them, read by the front page. It is deliberately dumb - it does no
 * detection and makes no judgements; it remembers what it was told, keeps
 * one entry per thing, and can say which entry matters most.
 *
 * ---------------------------------------------------------------------------
 * WHAT IT WILL NOT DO
 *
 *   1. IT NEVER INVENTS A NAME. An entry with no name is reported by its
 *      category ("a camera"), never as a guess at a model. The name comes
 *      from whoever found it, and that source had to be able to say why.
 *
 *   2. IT KEEPS THE GRADE. A sighting carries the confidence of the
 *      signature that matched it, so the alert filter can keep a LOW guess
 *      off the glass without the front page having to know what kind of
 *      evidence produced it.
 *
 *   3. IT DOES NOT FORGET SILENTLY. The book is bounded; when it is full it
 *      says so, and a caller that reports a count must say the count is a
 *      floor. A number that quietly stops rising is worse than one that
 *      admits its limit - the Survey learned that first.
 *
 *   4. NOTHING IDENTIFYING LEAVES. An address is held only to deduplicate,
 *      exactly as the Survey holds its own, and is never displayed.
 */
#ifndef PHAROS_SIGHT_H
#define PHAROS_SIGHT_H

#include <stdbool.h>
#include <stdint.h>

#include "pharos_catalogue.h"
#include "pharos_conf.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Thirty-two is what a room produces before the categories stop being
 * useful. Past that the front page is counting, not naming, and the counts
 * keep rising even though the book is full. */
#define PSG_MAX 32

/* The name is what goes on the glass, so it is sized for the glass: the
 * headline band at PS_TYPE_BODY holds about this many characters, and a name
 * that does not fit is the caller's problem to shorten rather than this
 * file's to truncate silently. */
#define PSG_NAME 28

typedef struct {
    char name[PSG_NAME];
    uint8_t cat;      /* pcat_cat_t                                 */
    uint8_t conf;     /* ph_conf_t - the signature's grade          */
    uint8_t addr[6];
    bool has_addr;
    uint64_t first_us;
    uint64_t last_us;
    /* What the front page has announced about this entry: nothing yet, or
     * at which grade and when. Kept per entry so an upgrade, or a repeat
     * after an acknowledgement, can be announced again. */
    uint8_t alerted_conf;
    uint64_t alerted_us;   /* 0 = never announced */
    /* "I have seen it": set by psg_acknowledge on entries without an
     * address, cleared when the same thing is noted again. */
    bool acked;
    /* The acknowledgement was the press on this entry's own card
     * (psg_dismiss): it holds while the thing stays. */
    bool dismissed;
    /* Bumped when the slot is reused for a different thing, so side data a
     * caller keeps by index can tell it is a new entry. */
    uint16_t gen;
} psg_item_t;

typedef struct {
    psg_item_t it[PSG_MAX];
    unsigned n;
    bool full;              /* the book filled; counts are a floor  */
    unsigned seen[PCAT_N];  /* distinct things per category         */
    uint64_t started_us;
} psg_t;

void psg_reset(psg_t *b, uint64_t now_us);

/* Record a sighting.
 *
 * Idempotent per address: the same camera seen forty times is one entry with
 * a moving last_us, which is what makes the counters mean "how many things"
 * rather than "how many frames". A sighting with no address - an ATTACK, say,
 * which is a thing happening rather than a thing present - deduplicates on
 * its NAME instead, for the same reason.
 *
 * Returns true when this created a NEW entry, so a caller can chime once for
 * a thing arriving rather than once per frame while it stays.
 *
 * WHEN THE BOOK IS FULL something has to be refused, and `full` is set
 * whichever it is. The newcomer displaces the longest-unheard entry of the
 * lowest kind present if it outranks that kind. If it IS that kind, it
 * displaces an entry of the kind only when that entry is worth less: one
 * the operator has acknowledged, or one graded less surely than the
 * newcomer. Never its equal, never a higher kind. A sighting refused here
 * returns false and is not counted. */
bool psg_note(psg_t *b, pcat_cat_t cat, ph_conf_t conf, const char *name,
              const uint8_t addr[6], uint64_t now_us);

/* How many distinct things in this category, at or above the filter. The
 * front page counts with the operator's own floor applied, so lowering the
 * filter shows more and raising it shows only what the registry confirms. */
unsigned psg_count(const psg_t *b, pcat_cat_t cat, ph_conf_t filter);

/* The operator has seen the address-less findings. They stay listed but
 * stop being the front-page sentence until one is noted again. */
void psg_acknowledge(psg_t *b);

/* "I HAVE SEEN THIS ONE", for one entry of any kind - the press on its own
 * card. psg_acknowledge leaves a device with an address alone, because it is
 * a thing still out there; this is the deliberate version, and it holds for
 * as long as the device stays: heard again within PSG_RETURN_US it stays
 * cleared, heard after a longer absence it is a new visit and announced as
 * one, and a worse grade (a tag nearby that turns out to be following) takes
 * the clearing back at once. */
void psg_dismiss(psg_t *b, int index);
#define PSG_RETURN_US (10ull * 60ull * 1000000ull)

/* A DEVICE UNHEARD FOR HALF AN HOUR OF LISTENING LEAVES THE FRONT PAGE. It
 * stays in the lists with its age, and comes back when it is heard. Call it
 * about once a second. `hearing_since_us` is when the receiver last began to
 * hear (0 = it is not hearing now): time spent deaf ages nothing. Attacks
 * are not aged; they have their own STOPPED and are cleared by a person. */
void psg_age(psg_t *b, uint64_t now_us, uint64_t hearing_since_us);
#define PSG_GONE_US (30ull * 60ull * 1000000ull)

/* The entry a note with these keys would land on, or -1. */
int psg_find(const psg_t *b, pcat_cat_t cat, const char *name, const uint8_t addr[6]);

/* A NEW EPISODE OF A KNOWN THING. The attack on this network stopped, was
 * acknowledged, and has started again: it is announced again, dated from
 * now, with its old acknowledgement forgotten. Only whoever watches the air
 * can tell an episode from a new peak of the same one, so the book takes
 * its word rather than guessing from repeated notes. */
void psg_reopen(psg_t *b, int index, uint64_t now_us);

/* THIS ENTRY WAS NOT THE ROOM'S. A rehearsal wrote it and the rehearsal is
 * over: it leaves every list and every count, and nothing is announced
 * about it.
 *
 * The book never deletes (callers keep side data by index), so the entry is
 * put below every filter instead, the way a thing only ever glimpsed is. It
 * is not forgotten: if the same thing is noted for real it takes the grade
 * that note gives it and is announced as new, which is what makes this safe
 * to do to something real that was first heard during a rehearsal. An
 * attack comes back through psg_reopen, as an attack always does. */
void psg_retire(psg_t *b, int index);

/* Is there an unacknowledged finding of this category in the book? */
bool psg_unacked(const psg_t *b, pcat_cat_t cat, ph_conf_t filter);

/* THE ONE THING WORTH PUTTING IN A SENTENCE.
 *
 * Not the newest and not the nearest - the one whose category matters most,
 * and within a category the most recent. The order is the order a person
 * cares in: something being done to you beats something watching you beats
 * something following you beats hardware sitting there.
 *
 * Returns NULL when nothing passes the filter, which is a real answer and
 * the common one. */
const psg_item_t *psg_worst(const psg_t *b, ph_conf_t filter);

/* The sentence for the front page: "an Axon body camera, 2m ago".
 *
 * Writes at most `cap` bytes and returns false when there is nothing to say,
 * leaving `buf` empty - a caller must then say something true about having
 * found nothing, rather than printing a blank line that reads as a fault. */
bool psg_headline(const psg_t *b, ph_conf_t filter, uint64_t now_us,
                  char *buf, unsigned cap);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_SIGHT_H */

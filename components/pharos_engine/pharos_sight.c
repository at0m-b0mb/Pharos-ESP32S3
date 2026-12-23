/* Pharos - the sightings book. See pharos_sight.h for what it is for. */
#include "pharos_sight.h"

#include <stdio.h>
#include <string.h>

void psg_reset(psg_t *b, uint64_t now_us)
{
    if (!b) {
        return;
    }
    memset(b, 0, sizeof(*b));
    b->started_us = now_us;
}

static bool same_addr(const psg_item_t *it, const uint8_t addr[6])
{
    return it->has_addr && addr && memcmp(it->addr, addr, 6) == 0;
}

static int rank(uint8_t cat, uint8_t conf);

/* HOW MUCH AN ENTRY IS WORTH KEEPING, AMONG ITS EQUALS.
 *
 * Rank says what kind of thing it is. Within one kind, what the operator
 * has already been told about and dismissed is worth least; after that, the
 * surer the evidence the more it is worth. A new sighting has not been
 * dismissed by anybody. */
static int standing(bool acked, uint8_t conf)
{
    return acked ? 0 : 1 + (int)conf;
}

/* The order a person cares in. Something being DONE to you outranks
 * something travelling WITH you, which outranks something watching the
 * place, which outranks hardware that is merely present.
 *
 * A tracker sits below cameras while it is only nearby - a tag on a
 * stranger's keys - and above them once the lens that decides it has graded
 * it HIGH, which is the one grade "following you" is given. It used to sit
 * below cameras at any grade, so the front page said "a camera" over a tag
 * that had crossed three places with its owner, and a full book let a camera
 * push that tag out. */
static int rank(uint8_t cat, uint8_t conf)
{
    switch (cat) {
    case PCAT_ATTACK:  return 6;
    case PCAT_CAMERA:  return 4;
    case PCAT_DRONE:   return 3;
    case PCAT_TRACKER: return conf >= (uint8_t)PH_CONF_HIGH ? 5 : 2;
    case PCAT_TOOL:    return 1;
    /* Last on purpose. A phone naming the networks it remembers is a fact
     * about a BYSTANDER, not about the operator, and it must never be the
     * sentence on the front page while something is actually happening. */
    case PCAT_LEAK:    return 0;
    default:           return -1;
    }
}

/* DEDUPLICATE ON THE ADDRESS WHERE THERE IS ONE, ON THE NAME WHERE THERE IS
 * NOT - and never across the line between an attack and a device. An attack
 * entry carries its VICTIM's address, and the victim may well be a camera
 * the book already lists by that same address; the attack is a second entry,
 * not a rename of the camera (found in review). */
static bool psg_match(const psg_item_t *it, pcat_cat_t cat, const char *name,
                      const uint8_t addr[6])
{
    const bool it_attack = (it->cat == (uint8_t)PCAT_ATTACK);
    if (it_attack != (cat == PCAT_ATTACK)) {
        return false;
    }
    if (addr && it->has_addr) {
        return same_addr(it, addr);
    }
    return !addr && !it->has_addr && name &&
           strncmp(it->name, name, PSG_NAME - 1) == 0;
}

int psg_find(const psg_t *b, pcat_cat_t cat, const char *name, const uint8_t addr[6])
{
    if (!b || cat >= PCAT_N) {
        return -1;
    }
    for (unsigned i = 0; i < b->n; i++) {
        if (psg_match(&b->it[i], cat, name, addr)) {
            return (int)i;
        }
    }
    return -1;
}

void psg_reopen(psg_t *b, int index, uint64_t now_us)
{
    if (!b || index < 0 || (unsigned)index >= b->n) {
        return;
    }
    psg_item_t *it = &b->it[index];
    it->acked = false;
    it->dismissed = false;
    it->alerted_us = 0;
    it->alerted_conf = 0;
    it->first_us = now_us;
    it->last_us = now_us;
    /* THE NEW EPISODE EARNS ITS OWN GRADE. A note only ever raises an
     * entry's confidence, so a network attacked for certain an hour ago
     * kept HIGH - and the first, merely possible, sign of a second episode
     * interrupted with the full alarm (seen on the bench, 2026-12-01: the
     * alert fired at SUSPICIOUS 60). The note that follows sets it afresh. */
    it->conf = (uint8_t)PH_CONF_LOW;
}

void psg_retire(psg_t *b, int index)
{
    if (!b || index < 0 || (unsigned)index >= b->n) {
        return;
    }
    psg_item_t *it = &b->it[index];
    it->conf = (uint8_t)PH_CONF_LOW;
    it->alerted_us = 0;
    it->alerted_conf = 0;
    /* What can be acknowledged is: an attack, and anything with no address.
     * A note for real takes that back (an attack's through psg_reopen). A
     * device with an address is never acknowledged, and is not here. */
    it->acked = !it->has_addr || it->cat == (uint8_t)PCAT_ATTACK;
    it->dismissed = false;
}

bool psg_note(psg_t *b, pcat_cat_t cat, ph_conf_t conf, const char *name,
              const uint8_t addr[6], uint64_t now_us)
{
    if (!b || cat >= PCAT_N || conf >= PH_CONF_N) {
        return false;
    }

    /* DEDUPLICATE ON THE ADDRESS WHERE THERE IS ONE, ON THE NAME WHERE THERE
     * IS NOT.
     *
     * A camera has an address and is one thing however many frames it sends.
     * An attack has no address of its own - it is something happening, not
     * something present - so two reports of "deauth flood" are one event and
     * deduplicating them on the name is the only handle available. Getting
     * this wrong in either direction is visible on the front page: by
     * address, the counter counts frames; by name, three different Wyze
     * cameras collapse into one. */
    for (unsigned i = 0; i < b->n; i++) {
        psg_item_t *it = &b->it[i];
        if (!psg_match(it, cat, name, addr)) {
            continue;
        }
        /* A CLEARED DEVICE THAT WENT AWAY AND CAME BACK IS A NEW VISIT, and
         * one that is graded worse than when it was cleared is a new fact
         * (psg_dismiss, psg_age). Asked before the clock below is moved. */
        if (it->acked && (it->has_addr || it->dismissed) &&
            it->cat != (uint8_t)PCAT_ATTACK) {
            const bool back = now_us > it->last_us &&
                              now_us - it->last_us > PSG_RETURN_US;
            if (back || conf > (ph_conf_t)it->conf) {
                it->acked = false;
                it->dismissed = false;
                it->alerted_us = 0;
                it->alerted_conf = 0;
                if (back) {
                    it->first_us = now_us;
                }
            }
        }
        it->last_us = now_us;
        /* A BETTER GRADE MAY ARRIVE LATER AND MUST BE TAKEN.
         *
         * The first sighting of a device is often a bare address, graded
         * LOW; a later frame carries the element that identifies it and the
         * catalogue grades it HIGH. Keeping the first grade would leave a
         * confirmed camera sitting under the operator's alert filter for the
         * rest of the session because of the order the frames arrived in. */
        if (conf > (ph_conf_t)it->conf) {
            it->conf = (uint8_t)conf;
            if (name && *name) {
                snprintf(it->name, sizeof(it->name), "%s", name);
            }
        } else if (name && *name &&
                   (it->name[0] == '\0' ||
                    (it->has_addr && conf == (ph_conf_t)it->conf))) {
            /* A device's line may change; an entry without an address is
             * named by its line, so that one stays. */
            snprintf(it->name, sizeof(it->name), "%s", name);
        }
        /* Noted again: a new episode - except for an attack, whose episodes
         * are decided by whoever watches the air (psg_reopen), because a
         * flood that keeps raising its peak is ONE episode and must not pop
         * its card back up on every new high. */
        if (!it->has_addr && it->cat != (uint8_t)PCAT_ATTACK && !it->dismissed) {
            it->acked = false;
        }
        return false;
    }

    psg_item_t *it = NULL;
    if (b->n >= PSG_MAX) {
        /* FULL IS REPORTED, NOT HIDDEN - and a full book must still take the
         * thing that matters most. The lowest-ranked, longest-unheard entry
         * makes way for anything that outranks it. Counters stop rising for
         * what could not be held, and `full` says so. */
        b->full = true;
        int victim = -1;
        for (unsigned i = 0; i < b->n; i++) {
            const psg_item_t *c = &b->it[i];
            const psg_item_t *v0 = victim < 0 ? NULL : &b->it[victim];
            if (!v0 || rank(c->cat, c->conf) < rank(v0->cat, v0->conf) ||
                (rank(c->cat, c->conf) == rank(v0->cat, v0->conf) &&
                 c->last_us < v0->last_us)) {
                victim = (int)i;
            }
        }
        const int mine_rank = rank((uint8_t)cat, (uint8_t)conf);
        if (victim < 0 ||
            mine_rank < rank(b->it[victim].cat, b->it[victim].conf)) {
            return false;
        }
        if (mine_rank == rank(b->it[victim].cat, b->it[victim].conf)) {
            /* AMONG EQUALS, THE SURER ONE STAYS.
             *
             * Refusing every equal thing meant the order of arrival decided
             * what the book held. Every tag in range is filed, graded LOW
             * while it is merely nearby; a day in a city fills the book with
             * those, and the one tag later graded "following you" - same
             * kind, so "equal" - was turned away, with nothing left to raise
             * the alert from. The same for a registry-confirmed camera
             * behind a book of guesses, and a new attack behind old ones
             * the operator had already dismissed.
             *
             * So an equal thing is taken when something of its kind is
             * worth less: the least worth keeping goes, and of those the
             * longest unheard. Nothing makes way for its equal or its
             * lesser, so an entry that was displaced cannot take the place
             * back by being heard again, and two things cannot trade one
             * slot for ever. */
            const int mine = standing(false, (uint8_t)conf);
            int low = -1;
            for (unsigned i = 0; i < b->n; i++) {
                const psg_item_t *c = &b->it[i];
                if (rank(c->cat, c->conf) != mine_rank ||
                    standing(c->acked, c->conf) >= mine) {
                    continue;
                }
                if (low < 0) {
                    low = (int)i;
                    continue;
                }
                const psg_item_t *v = &b->it[low];
                const int sc = standing(c->acked, c->conf);
                const int sv = standing(v->acked, v->conf);
                if (sc < sv || (sc == sv && c->last_us < v->last_us)) {
                    low = (int)i;
                }
            }
            if (low < 0) {
                return false;
            }
            victim = low;
        }
        it = &b->it[victim];
        const uint16_t gen = (uint16_t)(it->gen + 1u);
        memset(it, 0, sizeof(*it));
        it->gen = gen;
    } else {
        it = &b->it[b->n++];
        memset(it, 0, sizeof(*it));
    }
    it->cat = (uint8_t)cat;
    it->conf = (uint8_t)conf;
    if (name && *name) {
        snprintf(it->name, sizeof(it->name), "%s", name);
    }
    if (addr) {
        memcpy(it->addr, addr, 6);
        it->has_addr = true;
    }
    it->first_us = now_us;
    it->last_us = now_us;
    b->seen[cat]++;
    return true;
}

unsigned psg_count(const psg_t *b, pcat_cat_t cat, ph_conf_t filter)
{
    if (!b || cat >= PCAT_N) {
        return 0;
    }
    unsigned n = 0;
    for (unsigned i = 0; i < b->n; i++) {
        if (b->it[i].cat == (uint8_t)cat &&
            ph_alert_passes((ph_conf_t)b->it[i].conf, filter)) {
            n++;
        }
    }
    return n;
}

void psg_acknowledge(psg_t *b)
{
    if (!b) {
        return;
    }
    for (unsigned i = 0; i < b->n; i++) {
        /* Attacks are acknowledged whether or not they name a network: the
         * address on an attack entry is the victim's, kept so the card can
         * say which network, and it must not make the finding un-clearable
         * the way a tracker's address (a device still out there) does. */
        if (!b->it[i].has_addr || b->it[i].cat == (uint8_t)PCAT_ATTACK) {
            b->it[i].acked = true;
        }
    }
}

void psg_dismiss(psg_t *b, int index)
{
    if (!b || index < 0 || (unsigned)index >= b->n) {
        return;
    }
    b->it[index].acked = true;
    b->it[index].dismissed = true;
}

void psg_age(psg_t *b, uint64_t now_us, uint64_t hearing_since_us)
{
    if (!b || !hearing_since_us) {
        return; /* not listening: nothing can be said to have gone */
    }
    for (unsigned i = 0; i < b->n; i++) {
        psg_item_t *it = &b->it[i];
        if (it->acked || it->cat == (uint8_t)PCAT_ATTACK) {
            continue;
        }
        const uint64_t from = it->last_us > hearing_since_us ? it->last_us
                                                             : hearing_since_us;
        if (now_us > from && now_us - from > PSG_GONE_US) {
            it->acked = true;
        }
    }
}

bool psg_unacked(const psg_t *b, pcat_cat_t cat, ph_conf_t filter)
{
    if (!b) {
        return false;
    }
    for (unsigned i = 0; i < b->n; i++) {
        const psg_item_t *it = &b->it[i];
        if (it->cat == (uint8_t)cat && !it->acked &&
            ph_alert_passes((ph_conf_t)it->conf, filter)) {
            return true;
        }
    }
    return false;
}

const psg_item_t *psg_worst(const psg_t *b, ph_conf_t filter)
{
    if (!b) {
        return NULL;
    }
    const psg_item_t *best = NULL;
    for (unsigned i = 0; i < b->n; i++) {
        const psg_item_t *it = &b->it[i];
        if (!ph_alert_passes((ph_conf_t)it->conf, filter) || it->acked) {
            continue;
        }
        if (!best) {
            best = it;
            continue;
        }
        const int a = rank(it->cat, it->conf), c = rank(best->cat, best->conf);
        if (a > c || (a == c && it->last_us > best->last_us)) {
            best = it;
        }
    }
    return best;
}

bool psg_headline(const psg_t *b, ph_conf_t filter, uint64_t now_us,
                  char *buf, unsigned cap)
{
    if (!buf || cap == 0) {
        return false;
    }
    buf[0] = '\0';
    const psg_item_t *it = psg_worst(b, filter);
    if (!it) {
        return false;
    }

    const char *what = it->name[0] ? it->name
                                   : pcat_cat_phrase((pcat_cat_t)it->cat);

    /* HOW LONG AGO, IN THE UNITS A PERSON USES.
     *
     * Seconds up to a minute, then minutes, then hours. "4m ago" is the
     * difference between "there is a camera here" and "there was one" and
     * somebody glancing at the glass has to be able to tell those apart -
     * the same reason the home ring fades a dot by age.
     *
     * Anything inside ten seconds is "now", because a figure that ticks
     * 1,2,3 under a headline invites the eye to a number that is not the
     * point, and because the rotation means "now" is only ever approximate. */
    const uint64_t age_us = (now_us > it->last_us) ? now_us - it->last_us : 0;
    const uint32_t age_s = (uint32_t)(age_us / 1000000ull);

    if (age_s < 10u) {
        snprintf(buf, cap, "%s, now", what);
    } else if (age_s < 60u) {
        snprintf(buf, cap, "%s, %us ago", what, (unsigned)age_s);
    } else if (age_s < 3600u) {
        snprintf(buf, cap, "%s, %um ago", what, (unsigned)(age_s / 60u));
    } else {
        snprintf(buf, cap, "%s, %uh ago", what, (unsigned)(age_s / 3600u));
    }
    return true;
}

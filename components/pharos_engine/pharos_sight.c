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
        const bool hit = (addr && it->has_addr)
                       ? same_addr(it, addr)
                       : (!addr && !it->has_addr && name &&
                          strncmp(it->name, name, PSG_NAME - 1) == 0);
        if (!hit) {
            continue;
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
        } else if (name && *name && it->name[0] == '\0') {
            snprintf(it->name, sizeof(it->name), "%s", name);
        }
        return false;
    }

    if (b->n >= PSG_MAX) {
        /* FULL IS REPORTED, NOT HIDDEN. The counters stop rising and the
         * caller has to say so; a number that quietly plateaus is a lie that
         * looks like calm. */
        b->full = true;
        return false;
    }

    psg_item_t *it = &b->it[b->n++];
    memset(it, 0, sizeof(*it));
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

/* The order a person cares in. Something being DONE to you outranks
 * something watching the place, which outranks something following you,
 * which outranks hardware that is merely present.
 *
 * Trackers sit below cameras deliberately: a tracker is only alarming once
 * it has been shown to travel with you, and the lens that decides that is
 * the one that reports it - by the time it reaches this book it is either
 * already a FOLLOWING finding or it is a tag on a stranger's keys. */
static int rank(uint8_t cat)
{
    switch (cat) {
    case PCAT_ATTACK:  return 5;
    case PCAT_CAMERA:  return 4;
    case PCAT_DRONE:   return 3;
    case PCAT_TRACKER: return 2;
    case PCAT_TOOL:    return 1;
    /* Last on purpose. A phone naming the networks it remembers is a fact
     * about a BYSTANDER, not about the operator, and it must never be the
     * sentence on the front page while something is actually happening. */
    case PCAT_LEAK:    return 0;
    default:           return -1;
    }
}

const psg_item_t *psg_worst(const psg_t *b, ph_conf_t filter)
{
    if (!b) {
        return NULL;
    }
    const psg_item_t *best = NULL;
    for (unsigned i = 0; i < b->n; i++) {
        const psg_item_t *it = &b->it[i];
        if (!ph_alert_passes((ph_conf_t)it->conf, filter)) {
            continue;
        }
        if (!best) {
            best = it;
            continue;
        }
        const int a = rank(it->cat), c = rank(best->cat);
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
     * Seconds up to a minute, then minutes, then hours. "4 min ago" is the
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
        snprintf(buf, cap, "%s, %umin ago", what, (unsigned)(age_s / 60u));
    } else {
        snprintf(buf, cap, "%s, %uh ago", what, (unsigned)(age_s / 3600u));
    }
    return true;
}

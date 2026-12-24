#include "pharos_vigil.h"

#include <string.h>

static uint32_t clamp_u32(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static unsigned popcount8(uint8_t v)
{
    unsigned n = 0;
    while (v) { n += (v & 1u); v >>= 1; }
    return n;
}

void pv_reset(pv_state_t *s)
{
    if (s) {
        memset(s, 0, sizeof(*s));
        /* Movement is UNKNOWN until an IMU says otherwise, and unknown must
         * never become a veto - a board with no motion sensor has to behave
         * exactly as it did before there was one. */
        s->moved = true;
        s->moved_known = false;
    }
}

bool pv_mark_known(pv_state_t *s, const uint8_t addr[6])
{
    if (!s || !addr || s->n_known >= PV_MAX_KNOWN) {
        return false;
    }
    for (unsigned i = 0; i < s->n_known; i++) {
        if (memcmp(s->known[i], addr, 6) == 0) {
            return true; /* already yours */
        }
    }
    memcpy(s->known[s->n_known++], addr, 6);
    return true;
}

static bool is_known(const pv_state_t *s, const uint8_t addr[6])
{
    for (unsigned i = 0; i < s->n_known; i++) {
        if (memcmp(s->known[i], addr, 6) == 0) {
            return true;
        }
    }
    return false;
}

/* ---- payload classification ------------------------------------------ */

/* HOW ALARMING EACH KIND IS.
 *
 * The classifier used to return the FIRST structure it recognised, which
 * reopened - through a recognised prefix - exactly the hole the comment below
 * says this file already paid for. An advertisement holds several AD
 * structures and anyone in radio range chooses them, so five bytes of
 * Eddystone in front of a real tracker classified the whole frame as a
 * proximity beacon. pv_observe_adv() then returns early for a beacon, because
 * a beacon is rightly not scored as a tracker - so the tracker never entered
 * the tag table at all. Not scored, not listed, invisible: score 0, band
 * QUIET, for a tag present across three places.
 *
 * So the walk sees every structure and keeps the most alarming thing it
 * found. A tracker signature anywhere in the frame outranks any benign
 * structure wrapped around it, and the separated state - the one that matters,
 * because a tracker planted on somebody is by definition away from its owner -
 * outranks the ordinary one.
 *
 * This does not reopen the false positive the early return exists for: an
 * advertisement carrying ONLY beacon structures still classifies as
 * EDDYSTONE, so shop and museum beacons are still refused a place in the
 * table. */
static uint8_t kind_rank(pv_kind_t k)
{
    switch (k) {
    case PV_KIND_FINDMY_LOST:   return 90; /* separated from its owner */
    case PV_KIND_FINDMY_GOOGLE_LOST: return 90;
    case PV_KIND_GENERIC_LOST:  return 88;
    case PV_KIND_FINDMY:        return 80;
    case PV_KIND_FINDMY_GOOGLE: return 80;
    case PV_KIND_TILE:          return 80;
    case PV_KIND_SMARTTAG:      return 80;
    case PV_KIND_CHIPOLO:       return 80;
    case PV_KIND_PEBBLEBEE:     return 80;
    case PV_KIND_FLIPPER:       return 40; /* worth knowing, not a tracker */
    case PV_KIND_SERIAL:        return 30;
    case PV_KIND_EDDYSTONE:     return 20; /* explicitly not a tracker */
    /* Below the named networks, so a tag that gives both its DULT element
     * and its maker's own is called by the maker's name. */
    case PV_KIND_GENERIC:       return 78;
    default:                    return 0;  /* UNKNOWN */
    }
}

static void note_kind(pv_kind_t *best, pv_kind_t found)
{
    if (kind_rank(found) > kind_rank(*best)) {
        *best = found;
    }
}

bool pv_kind_is_separated(pv_kind_t k)
{
    return k == PV_KIND_FINDMY_LOST || k == PV_KIND_FINDMY_GOOGLE_LOST ||
           k == PV_KIND_GENERIC_LOST;
}

/* One 16-bit UUID a tag lists as a service it offers, with no data behind
 * it. Only the UUIDs that belong to a tracker maker and to nothing else:
 * 0xFEAA is left out on purpose, because a listed 0xFEAA is every shop
 * beacon and the frame type that tells them apart is in the service data. */
static bool note_listed_uuid(pv_kind_t *best, uint16_t uuid)
{
    switch (uuid) {
    case 0xFEED: case 0xFEEC: case 0xFD84:
        note_kind(best, PV_KIND_TILE);
        return true;
    case 0xFD5A:
        note_kind(best, PV_KIND_SMARTTAG);
        return true;
    case 0xFE33: case 0xFE65:
        note_kind(best, PV_KIND_CHIPOLO);
        return true;
    default:
        return false;
    }
}

/* The walk, and with it whether the frame says its owner is near.
 *
 * `near` is a tracker element making that statement in its published shape;
 * `bare` is a tracker element that does not make it. The frame as a whole
 * says "owner near" only when something in it does and nothing in it is a
 * tracker signature without the claim - the same rule as the kind itself: a
 * benign-looking element must not cover for what sits beside it. See
 * PV_OWNER_NEAR_CAP. */
static pv_kind_t classify(const uint8_t *data, uint8_t len, bool *owner_near)
{
    if (owner_near) {
        *owner_near = false;
    }
    if (!data || len < 3) {
        return PV_KIND_UNKNOWN;
    }
    pv_kind_t best = PV_KIND_UNKNOWN;
    bool near = false, bare = false;
    /* Walk the AD structures: [len][type][payload...] */
    uint8_t i = 0;
    while (i + 1u < len) {
        const uint8_t l = data[i];
        if (l == 0 || (uint16_t)i + 1u + l > (uint16_t)len) {
            break; /* malformed or truncated - stop rather than over-read */
        }
        const uint8_t type = data[i + 1];
        const uint8_t *p = &data[i + 2];
        const uint8_t plen = (uint8_t)(l - 1);

        if (type == 0xFF && plen >= 3) {
            /* Manufacturer specific data; company ID is little-endian. */
            const uint16_t company = (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
            if (company == 0x004C) { /* Apple */
                /* APPLE PACKS SEVERAL MESSAGES INTO ONE ELEMENT, each a type,
                 * a length and that many bytes. Find My is type 0x12 and it
                 * is not always first - earbuds put their pairing message in
                 * front of it - so the chain is walked, and a message that
                 * runs off the end of the element ends the walk.
                 *
                 * See PV_FINDMY_SEPARATED_LEN for what makes one SEPARATED:
                 * the length, with all 25 bytes present. A Find My message
                 * of any other shape, or cut short, is Find My. */
                uint8_t q = 2;
                while ((uint8_t)(q + 1u) < plen) {
                    const uint8_t mtype = p[q];
                    const uint8_t mlen = p[q + 1u];
                    const bool whole = (uint16_t)q + 2u + mlen <= (uint16_t)plen;
                    if (mtype == 0x12) {
                        const bool separated =
                            whole && mlen == PV_FINDMY_SEPARATED_LEN;
                        note_kind(&best, separated ? PV_KIND_FINDMY_LOST
                                                   : PV_KIND_FINDMY);
                        /* The short message, whole, is the tag saying its
                         * owner is near. Any other length says nothing of
                         * the kind. */
                        if (whole && mlen == PV_FINDMY_NEARBY_LEN) {
                            near = true;
                        } else if (!separated) {
                            bare = true;
                        }
                    }
                    if (!whole) {
                        break;
                    }
                    q = (uint8_t)(q + 2u + mlen);
                }
                /* A lone type byte with no length after it: company, 0x12,
                 * end of element. Still Find My, by the same honest reading. */
                if ((uint8_t)(q + 1u) == plen && p[q] == 0x12) {
                    note_kind(&best, PV_KIND_FINDMY);
                    bare = true;
                }
                /* Other Apple traffic - phones, buds. KEEP WALKING.
                 *
                 * This used to return UNKNOWN, which abandons the whole
                 * advertisement. An advertisement holds SEVERAL AD structures,
                 * and pv_observe_adv() drops anything classified UNKNOWN - so
                 * a four-byte Apple element placed before the real one made
                 * everything after it invisible to the lens. On an
                 * anti-stalking tool that is not a missed detail, it is the
                 * whole job: the cheapest possible way to hide a tracker from
                 * it was to put a scrap of Apple-shaped data in front. */
            }
            /* NO SMARTTAG CLAIM FROM A COMPANY ID.
             *
             * 0x0075 is Samsung, not a Galaxy SmartTag - every Galaxy phone,
             * every pair of Buds and every Watch advertises under it. Claiming
             * SMARTTAG here put every Samsung device in the room into a
             * stalking lens as a tracker, which is exactly the false positive
             * this project refuses to make.
             *
             * The honest signal is already below: SmartTags carry the
             * SmartThings Find service UUID 0xFD5A, and that is what names
             * one. */
        } else if ((type == 0x08 || type == 0x09) && plen >= 3) {
            /* Shortened or complete local name. Two things announce
             * themselves here by name, and both are worth knowing about.
             *
             * A Flipper Zero ships advertising "Flipper <name>". It is not an
             * attack by itself - it is a tool, and plenty of people carry one
             * legitimately - but a defender walking a site should know one is
             * in the room, because it is the single most capable piece of
             * hobbyist RF hardware they are likely to meet.
             *
             * The serial bridges are the other. See PV_BREDR_BLIND in the
             * header for why this is reported as a BRIDGE and never as a
             * "skimmer": the same module is in doorbells and hobby projects,
             * and calling one a card skimmer would be the most damaging false
             * positive this project could produce. */
            char nm[24];
            uint8_t n = plen < (uint8_t)(sizeof(nm) - 1u) ? plen : (uint8_t)(sizeof(nm) - 1u);
            for (uint8_t k = 0; k < n; k++) {
                nm[k] = (char)p[k];
            }
            nm[n] = '\0';
            if (n >= 7 && nm[0] == 'F' && nm[1] == 'l' && nm[2] == 'i' &&
                nm[3] == 'p' && nm[4] == 'p' && nm[5] == 'e' && nm[6] == 'r') {
                note_kind(&best, PV_KIND_FLIPPER);
            }
            /* Tags that put their maker in the advertisement. Cheaper and
             * more certain than any UUID when they do it. */
            static const char *k_named_tags[] = {
                "Pebblebee", "PB Clip", "PB Tag",
            };
            for (unsigned b = 0; b < sizeof(k_named_tags) / sizeof(k_named_tags[0]); b++) {
                const char *needle = k_named_tags[b];
                unsigned m = 0;
                while (needle[m] && nm[m] && nm[m] == needle[m]) {
                    m++;
                }
                if (!needle[m]) {
                    note_kind(&best, PV_KIND_PEBBLEBEE);
                    bare = true;
                    break;
                }
            }
            static const char *k_bridges[] = {
                "HC-05", "HC-06", "HC-08", "JDY-", "AT-09", "MLT-BT05",
                "FCD", "FREE2MOVE", "BT05", "HM-10",
            };
            for (unsigned b = 0; b < sizeof(k_bridges) / sizeof(k_bridges[0]); b++) {
                const char *needle = k_bridges[b];
                unsigned m = 0;
                while (needle[m] && nm[m] && nm[m] == needle[m]) {
                    m++;
                }
                if (!needle[m]) {
                    note_kind(&best, PV_KIND_SERIAL);
                    break;
                }
            }
        } else if ((type == 0x02 || type == 0x03) && plen >= 2) {
            /* The list of 16-bit services a device offers: incomplete (0x02)
             * or complete (0x03), two bytes each, little-endian. This branch
             * used to test for type 0x14 and call it "16-bit service UUID";
             * 0x14 is the list of services a device is LOOKING for, which no
             * tracker sends, and the real lists were never read - so a tag
             * that names its service without attaching data to it was
             * invisible. */
            for (uint8_t k = 0; (uint8_t)(k + 1u) < plen; k = (uint8_t)(k + 2u)) {
                if (note_listed_uuid(&best, (uint16_t)(p[k] |
                                                       ((uint16_t)p[k + 1u] << 8)))) {
                    bare = true;
                }
            }
        } else if (type == 0x16 && plen >= 2) {
            /* Service data: a 16-bit UUID, little-endian, then its bytes. */
            const uint16_t uuid = (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
            if (note_listed_uuid(&best, uuid)) {
                bare = true;
            }
            /* THE CROSS-VENDOR TRACKER ADVERTISEMENT. See PV_KIND_GENERIC
             * and the note on what "separated" is read from. The network
             * number names it when it is there; the owner bit counts only
             * when its byte is there too, and a tag that leaves it out is
             * not called separated. */
            if (uuid == PV_DULT_UUID) {
                const uint8_t net = plen >= 3 ? p[2] : 0u;
                const bool away = plen >= 4 && (p[3] & 0x01u) == 0u;
                /* The owner byte, present, with its bit set: the tag's own
                 * statement that its owner is near. Absent, it says nothing. */
                if (plen >= 4 && !away) {
                    near = true;
                } else if (!away) {
                    bare = true;
                }
                if (net == PV_DULT_NET_APPLE) {
                    note_kind(&best, away ? PV_KIND_FINDMY_LOST : PV_KIND_FINDMY);
                } else if (net == PV_DULT_NET_GOOGLE) {
                    note_kind(&best, away ? PV_KIND_FINDMY_GOOGLE_LOST
                                          : PV_KIND_FINDMY_GOOGLE);
                } else {
                    note_kind(&best, away ? PV_KIND_GENERIC_LOST
                                          : PV_KIND_GENERIC);
                }
            }
            if (uuid == 0xFD44 || uuid == 0xFD43) {
                note_kind(&best, PV_KIND_FINDMY); /* Apple service data */
                bare = true;
            }
            /* GOOGLE FIND MY DEVICE, AND THE BEACON IT IS EASILY MISTAKEN FOR.
             *
             * FMDN advertises under 0xFEAA - the SAME service UUID as ordinary
             * Eddystone proximity beacons. Matching the UUID alone would flag
             * every shop, museum and bus-stop beacon as a stalking device.
             *
             * The frame type in the first service-data byte separates them:
             * Eddystone defines 0x00 UID, 0x10 URL, 0x20 TLM and 0x30 EID,
             * and Google's tracker frame sits above those. So an unrecognised
             * high frame type is treated as a tracker and the four documented
             * beacon frames are named as beacons - which is the safe way round,
             * because a beacon that is merely NAMED costs nothing while a
             * tracker that is missed costs everything. */
            if (uuid == 0xFEAA) {
                if (plen < 3) {
                    note_kind(&best, PV_KIND_EDDYSTONE);
                } else {
                    const uint8_t frame = p[2];
                    if (frame == 0x00u || frame == 0x10u ||
                        frame == 0x20u || frame == 0x30u) {
                        note_kind(&best, PV_KIND_EDDYSTONE);
                    } else if (frame == PV_FMDN_FRAME_UTP) {
                        /* Google's own flag for a tag in unwanted-tracking
                         * protection: away from its owner and saying so. */
                        note_kind(&best, PV_KIND_FINDMY_GOOGLE_LOST);
                    } else {
                        note_kind(&best, PV_KIND_FINDMY_GOOGLE);
                        bare = true;
                    }
                }
            }
        }
        i = (uint8_t)(i + 1u + l);
    }
    if (owner_near) {
        *owner_near = near && !bare && !pv_kind_is_separated(best);
    }
    return best;
}

pv_kind_t pv_classify(const uint8_t *data, uint8_t len)
{
    return classify(data, len, NULL);
}

bool pv_tag_is_follower(const pv_tag_t *t)
{
    return t && t->n_locales >= 2u && !t->owner_near;
}

/* How many places a tag counts for when tags are weighed against each
 * other: the order of the list, and which entry makes way in a full table.
 * A tag beside its owner is not a candidate for "travelling with you", so
 * its places are not evidence to be ranked first or protected from a
 * newcomer - and without this, a day of the operator's own tag changing its
 * address would fill the table with entries nothing could displace. */
static unsigned places_as_evidence(const pv_tag_t *t)
{
    return (t->owner_near && t->n_locales > 1u) ? 1u : t->n_locales;
}

/* Not heard for PV_TAG_LAPSE_US: gone, as far as the present tense goes. */
bool pv_tag_lapsed(const pv_tag_t *t, uint64_t now_us)
{
    return t && now_us > t->last_us && (now_us - t->last_us) > PV_TAG_LAPSE_US;
}

/* ...and what is gone protects no row from what is here. */
static unsigned places_to_keep(const pv_tag_t *t, uint64_t now_us)
{
    return pv_tag_lapsed(t, now_us) ? 0u : places_as_evidence(t);
}

/* ---- locales ---------------------------------------------------------- */

/* How different are two landscape signatures, per mille? The signature is a
 * set of bits, so the symmetric difference over the union is a serviceable
 * distance and needs no floating point. */
static unsigned sig_bits(const uint32_t *sig)
{
    unsigned n = 0;
    for (unsigned w = 0; w < PV_SIG_WORDS; w++) {
        uint32_t v = sig[w];
        while (v) {
            n += (v & 1u);
            v >>= 1;
        }
    }
    return n;
}

/* How different are two landscape signatures, per mille? The signature is a
 * set of bits, so the symmetric difference over the union is a serviceable
 * distance and needs no floating point. */
static uint32_t sig_distance_permil(const uint32_t *a, const uint32_t *b)
{
    unsigned nd = 0, nu = 0;
    for (unsigned w = 0; w < PV_SIG_WORDS; w++) {
        uint32_t diff = a[w] ^ b[w];
        uint32_t uni = a[w] | b[w];
        while (diff) { nd += (diff & 1u); diff >>= 1; }
        while (uni)  { nu += (uni & 1u);  uni >>= 1;  }
    }
    return nu ? (uint32_t)((nd * 1000u) / nu) : 0;
}

static bool sig_same_place(const uint32_t *a, const uint32_t *b)
{
    return sig_distance_permil(a, b) < PV_LOCALE_CHANGE_PERMIL;
}

void pv_set_moved(pv_state_t *s, bool moved)
{
    if (!s) {
        return;
    }
    s->moved = moved;
    s->moved_known = true;
}

/* Take slot `slot` for a new place. Any tag credited with the place that
 * slot used to hold loses that credit: the bit is being reused, and a tag
 * seen only in the last three places was being credited with four. */
static void locale_take_slot(pv_state_t *s, unsigned slot, const uint32_t *sig)
{
    const uint8_t bit = (uint8_t)(1u << (slot & 7u));
    for (unsigned i = 0; i < PV_MAX_TAGS; i++) {
        pv_tag_t *t = &s->tags[i];
        if (t->in_use && (t->locale_mask & bit)) {
            t->locale_mask = (uint8_t)(t->locale_mask & ~bit);
            t->n_locales = (uint8_t)popcount8(t->locale_mask);
        }
    }
    memcpy(s->locale_sig[slot], sig, sizeof(s->locale_sig[slot]));
    s->cur_locale = slot;
}

/* ---- held sightings: see PV_HELD_OPEN ----------------------------------
 *
 * Only a caller that hands in windows ever sets these marks, so for one
 * that feeds the landscape as it stands every function here finds nothing
 * to do. */

/* What these marks stood for was heard at place `slot`. */
static void held_credit(pv_state_t *s, unsigned slot, uint8_t which)
{
    const uint8_t bit = (uint8_t)(1u << (slot & 7u));
    for (unsigned i = 0; i < PV_MAX_TAGS; i++) {
        pv_tag_t *t = &s->tags[i];
        if (!t->in_use || !(t->held & which)) {
            continue;
        }
        t->held = (uint8_t)(t->held & ~which);
        if (!(t->locale_mask & bit)) {
            t->locale_mask |= bit;
            t->n_locales = (uint8_t)popcount8(t->locale_mask);
        }
    }
}

/* What these marks stood for was heard nowhere that can be named. */
static void held_drop(pv_state_t *s, uint8_t which)
{
    for (unsigned i = 0; i < PV_MAX_TAGS; i++) {
        s->tags[i].held = (uint8_t)(s->tags[i].held & ~which);
    }
}

/* The window just closed: what was heard in it now waits as `as`. */
static void held_close(pv_state_t *s, uint8_t as)
{
    for (unsigned i = 0; i < PV_MAX_TAGS; i++) {
        pv_tag_t *t = &s->tags[i];
        if (t->held & PV_HELD_OPEN) {
            t->held = (uint8_t)((t->held & ~PV_HELD_OPEN) | as);
        }
    }
}

void pv_observe_locale_wide(pv_state_t *s, const uint32_t sig[PV_SIG_WORDS],
                            uint64_t t_us)
{
    if (!s || !sig) {
        return;
    }
    if (sig_bits(sig) < PV_LOCALE_MIN_BITS) {
        /* Nothing, or next to nothing, to recognise a place by - so nowhere
         * to say its sightings were. */
        held_drop(s, PV_HELD_OPEN);
        return;
    }
    if (s->first_us == 0) {
        s->first_us = t_us;
    }
    s->last_us = t_us;
    memcpy(s->cur_sig, sig, sizeof(s->cur_sig));

    if (s->n_locales == 0) {
        /* The first place is whatever this window heard, tags included. */
        memcpy(s->locale_sig[0], sig, sizeof(s->locale_sig[0]));
        s->n_locales = 1;
        s->cur_locale = 0;
        held_credit(s, 0, PV_HELD_OPEN);
        return;
    }
    /* Measured from where this place began, not from the last window: a
     * walk turns the landscape over a little at a time. */
    if (sig_same_place(s->locale_sig[s->cur_locale], sig)) {
        /* Still here. So the window before this one was here too, and so
         * was a lone window that read otherwise. This one waits its turn. */
        s->pend_n = 0;
        held_credit(s, s->cur_locale, PV_HELD_HERE | PV_HELD_MOVE);
        held_close(s, PV_HELD_HERE);
        return;
    }

    /* Somewhere else - if it is still somewhere else next window. One
     * window of neighbours at the edge of range is not a journey. */
    if (s->pend_n && sig_same_place(s->pend_sig, sig)) {
        s->pend_n++;
    } else {
        /* A different somewhere from the last one: that one was passed
         * through, and nothing heard on the way is carried to wherever
         * this leads. */
        if (s->pend_n) {
            held_drop(s, PV_HELD_HERE | PV_HELD_MOVE);
        }
        memcpy(s->pend_sig, sig, sizeof(s->pend_sig));
        s->pend_n = 1;
    }
    if (s->pend_n < PV_LOCALE_CONFIRM) {
        held_close(s, PV_HELD_MOVE);
        return;
    }
    s->pend_n = 0;
    /* A move, and this window is the one that settles it: what was heard in
     * THIS one was heard at the new place. The windows before it are the
     * ones the door was in. The last that still read as the old place may
     * hold tags from either side; so may the first that read as the new
     * one, when a quiet house gives way to a busy street within it and the
     * neighbour's tag was heard from the hall. Neither is evidence of being
     * anywhere new, and a tag that did come along is in this window too. */
    held_drop(s, PV_HELD_HERE | PV_HELD_MOVE);

    /* Have we been here before? */
    for (unsigned i = 0; i < s->n_locales; i++) {
        if (i != s->cur_locale && sig_same_place(s->locale_sig[i], sig)) {
            s->cur_locale = i;
            held_credit(s, i, PV_HELD_OPEN);
            return;
        }
    }
    if (s->n_locales < PV_MAX_LOCALES) {
        locale_take_slot(s, s->n_locales, sig);
        s->n_locales++;
    } else {
        /* Ring over the oldest rather than stop noticing movement. */
        locale_take_slot(s, (s->cur_locale + 1u) % PV_MAX_LOCALES, sig);
    }
    held_credit(s, s->cur_locale, PV_HELD_OPEN);
}

void pv_observe_locale_swept(pv_state_t *s, const uint32_t sig[PV_SIG_WORDS],
                             uint16_t swept_permil, uint64_t t_us)
{
    if (!s) {
        return;
    }
    s->windowed = true;
    if (swept_permil < PV_LOCALE_SWEPT_MIN_PERMIL) {
        /* One channel's neighbours are not a place, and what was heard
         * while camped there cannot be said to have been anywhere. */
        held_drop(s, PV_HELD_OPEN);
        return;
    }
    pv_observe_locale_wide(s, sig, t_us);
}

void pv_observe_locale(pv_state_t *s, uint32_t sig, uint64_t t_us)
{
    uint32_t wide[PV_SIG_WORDS] = { sig, 0, 0, 0 };
    pv_observe_locale_wide(s, wide, t_us);
}

/* ---- advertisements --------------------------------------------------- */

void pv_observe_adv(pv_state_t *s, const uint8_t addr[6], uint8_t addr_type,
                    int8_t rssi, const uint8_t *data, uint8_t len,
                    uint64_t t_us)
{
    if (!s || !addr) {
        return;
    }
    bool says_near = false;
    const pv_kind_t kind = classify(data, len, &says_near);
    if (kind == PV_KIND_UNKNOWN) {
        return; /* not a tracker we can name; phones and laptops are not this */
    }
    /* A PROXIMITY BEACON IS NOT A TRACKER, AND MUST NOT BE SCORED AS ONE.
     *
     * Google's tracker network shares 0xFEAA with ordinary Eddystone, so the
     * classifier now names shop and museum beacons rather than leaving them
     * UNKNOWN. That naming must not become a promotion: anything entering this
     * table is a candidate for "travelling with you", and a supermarket shelf
     * accused of following somebody is the worst thing this lens could say. */
    if (kind == PV_KIND_EDDYSTONE) {
        return;
    }
    /* Nor is a Flipper, nor a serial bridge. Remembered as heard, for the
     * two notes that say so, and kept out of the table: see
     * PV_TOOL_HEARD_US. A frame that carries a tracker signature as well is
     * classified as the tracker and does not come this way. */
    if (kind == PV_KIND_FLIPPER || kind == PV_KIND_SERIAL) {
        const uint64_t at = t_us ? t_us : 1u;
        if (kind == PV_KIND_FLIPPER) {
            s->flipper_us = at;
        } else {
            s->serial_us = at;
        }
        return;
    }
    if (s->first_us == 0) {
        s->first_us = t_us;
    }
    s->last_us = t_us;

    pv_tag_t *tag = NULL;
    for (unsigned i = 0; i < s->n; i++) {
        if (s->tags[i].in_use && memcmp(s->tags[i].addr, addr, 6) == 0) {
            tag = &s->tags[i];
            break;
        }
    }
    if (!tag) {
        if (s->n >= PV_MAX_TAGS) {
            /* THE TABLE WAS A FIRST-COME LOTTERY, AND THAT IS THE WRONG WAY
             * ROUND FOR THIS LENS.
             *
             * It used to set `full` and return, so the first thirty-two
             * addresses seen kept their slots for the rest of the session. In
             * a cafe with a dozen trackers in other people's bags, the table
             * is full of strangers within a minute - and a tag that starts
             * following you AFTER that can never be recorded at all. The one
             * device this lens exists to catch is precisely the one that
             * appears and persists, so filling up on arrivals is exactly
             * backwards. The locale ring already rings over its oldest entry
             * (see the note above); the tag table never got the same
             * treatment.
             *
             * What gets evicted is the least evidential entry: fewest locales
             * first, then longest unheard. A tag carrying locale evidence is
             * a candidate for "travelling with you" and is never dropped to
             * make room for a stranger seen once.
             *
             * A tracker that has gone quiet must survive this. BLE-Doubt
             * measured paired AirTags going silent for up to an hour and
             * resuming for only minutes at a time - and that behaviour
             * persisted after separation from the owner. Evicting on silence
             * alone would discard the exact device the lens is for, which is
             * why silence is only the tie-break and never the first test. */
            unsigned worst = 0;
            bool found = false;
            for (unsigned i = 0; i < PV_MAX_TAGS; i++) {
                if (!s->tags[i].in_use) {
                    continue;
                }
                if (!found) {
                    worst = i;
                    found = true;
                    continue;
                }
                const pv_tag_t *w = &s->tags[worst];
                const pv_tag_t *c = &s->tags[i];
                /* Fewest places first; among equals, the most recently
                 * FIRST heard (the newest stranger), and only then the
                 * longest unheard. A planted tag that went quiet for forty
                 * minutes was evicted by the 33rd stranger in a crowded
                 * cafe: the tag known longest is the one most worth
                 * keeping, silent or not. */
                const unsigned cp = places_to_keep(c, t_us);
                const unsigned wp = places_to_keep(w, t_us);
                if (cp < wp ||
                    (cp == wp &&
                     (c->first_us > w->first_us ||
                      (c->first_us == w->first_us && c->last_us < w->last_us)))) {
                    worst = i;
                }
            }
            /* Still reported: more trackers than the table can hold is a fact
             * about the room, and the operator should know the list is a
             * sample rather than a census. */
            if (found && pv_tag_lapsed(&s->tags[worst], t_us)) {
                /* Its row was free already: nothing present is going
                 * unrecorded, so the list is still the whole room. */
            } else {
                s->full = true;
            }
            if (!found || places_to_keep(&s->tags[worst], t_us) >= 2u) {
                /* Everything here is already evidence. Refusing to record a
                 * new arrival is the lesser harm; overwriting a device that
                 * has followed you across two places is not. */
                return;
            }
            /* FALL THROUGH TO THE SHARED TAIL RATHER THAN DUPLICATING IT.
             *
             * This branch used to repeat the tail's work and return, and the
             * one thing it did not repeat was recording the locale. So a tag
             * that entered the table by eviction started life with no locale
             * bit at all - and n_locales is the evidence that distinguishes
             * being FOLLOWED from merely being near. A tracker that arrived
             * in a crowded room therefore needed one more place than one that
             * arrived in an empty one before it could be reported. */
            tag = &s->tags[worst];
            memset(tag, 0, sizeof(*tag));
            memcpy(tag->addr, addr, 6);
            tag->addr_type = addr_type;
            tag->in_use = true;
            tag->first_us = t_us;
            tag->best_rssi = rssi;
        } else {
            tag = &s->tags[s->n++];
            memset(tag, 0, sizeof(*tag));
            memcpy(tag->addr, addr, 6);
            tag->addr_type = addr_type;
            tag->in_use = true;
            tag->first_us = t_us;
            tag->best_rssi = rssi;
        }
    }
    /* A tag that ever advertises as separated is remembered that way: that is
     * the state we care about, and it should not be masked by a later frame. */
    if (!pv_kind_is_separated(tag->kind)) {
        tag->kind = kind;
    }
    /* "My owner is near" has to be said every time. A tag that has once
     * advertised without it - or as separated - does not earn the allowance
     * back by saying it later. */
    if (tag->sightings == 0) {
        tag->owner_near = says_near;
    } else if (!says_near) {
        tag->owner_near = false;
    }
    tag->sightings++;
    tag->last_us = t_us;
    if (rssi > tag->best_rssi) {
        tag->best_rssi = rssi;
    }
    if (s->windowed) {
        /* Where this was heard is not known until its window closes. */
        tag->held |= PV_HELD_OPEN;
    } else if (s->n_locales) {
        const uint8_t bit = (uint8_t)(1u << (s->cur_locale & 7u));
        if (!(tag->locale_mask & bit)) {
            tag->locale_mask |= bit;
            tag->n_locales = (uint8_t)popcount8(tag->locale_mask);
        }
    }
}

/* ---- verdict ---------------------------------------------------------- */

static pv_band_t band_of(uint8_t score)
{
    if (score >= 70) return PV_BAND_FOLLOWING;
    if (score >= 45) return PV_BAND_PERSISTENT;
    if (score >= 20) return PV_BAND_SEEN;
    return PV_BAND_QUIET;
}

void pv_evaluate(const pv_state_t *s, uint64_t now_us, pv_verdict_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->headline = "";
    out->worst_kind = PV_KIND_UNKNOWN;
    if (!s) {
        return;
    }
    if (now_us < s->last_us) {
        now_us = s->last_us;
    }
    out->n_locales = (uint8_t)s->n_locales;

    /* Confidence. Bluetooth advertising is cheap to hear - no channel hopping
     * problem here - so the ceiling is set by TIME and MOVEMENT instead: the
     * question is whether we have had the chance to see a tag fail to follow.
     * Rotation is the permanent discount. */
    uint32_t ceiling = 70;
    if (s->n_locales >= 3) ceiling = 92;
    else if (s->n_locales == 2) ceiling = 84;

    /* THE MOVEMENT GATE.
     *
     * Locale turnover is evidence of movement, not proof of it - a router
     * rebooting or half an estate dropping out of earshot looks identical to
     * having walked somewhere. The accelerometer is wrong in entirely
     * different circumstances, so when it says confidently that nobody went
     * anywhere, FOLLOWING is withheld regardless of how many locales were
     * counted.
     *
     * This is a CEILING rather than a subtraction, for the same reason every
     * other ceiling in this project is: the evidence that was seen is still
     * reported honestly, and what changes is how much can be concluded from
     * it. The band drops to PERSISTENT - "this has been near you a while",
     * which is true and is not an accusation of stalking.
     *
     * Only applied when the IMU actually answered. On a board without one,
     * movement is unknown and unknown must never become a veto. */
    if (s->moved_known && !s->moved && ceiling > 69u) {
        ceiling = 69;
    }
    const uint64_t span_us = (s->first_us && now_us > s->first_us)
                                 ? (now_us - s->first_us) : 0;
    const uint32_t span_min = (uint32_t)(span_us / 60000000ull);
    if (span_min < 5) {
        ceiling = ceiling > 20 ? ceiling - 20 : 10;
        out->notes |= PV_NOTE_SHORT;
    }
    out->ceiling = (uint8_t)ceiling;

    out->notes |= PV_NOTE_ROTATION; /* always true, always disclosed */
    if (s->n_locales <= 1) {
        out->notes |= PV_NOTE_ONE_PLACE;
    }
    if (s->full) {
        out->notes |= PV_NOTE_FULL;
    }
    if (s->n_known) {
        out->notes |= PV_NOTE_KNOWN;
    }
    /* A Flipper or a serial bridge heard lately. Their own clocks: they are
     * not in the tag table and do not move the session's. */
    if (s->flipper_us &&
        (now_us <= s->flipper_us || now_us - s->flipper_us <= PV_TOOL_HEARD_US)) {
        out->notes |= PV_NOTE_FLIPPER;
    }
    if (s->serial_us &&
        (now_us <= s->serial_us || now_us - s->serial_us <= PV_TOOL_HEARD_US)) {
        out->notes |= PV_NOTE_SERIAL;
    }

    uint32_t best = 0;
    uint64_t best_span_us = 0;
    bool lapsed_follower = false;
    for (unsigned i = 0; i < s->n; i++) {
        const pv_tag_t *t = &s->tags[i];
        if (!t->in_use || is_known(s, t->addr)) {
            continue;
        }
        /* A TAG THAT HAS GONE IS NOT FOLLOWING YOU NOW.
         *
         * Nothing here used to ask when a tag was last heard. Carried
         * across three places in the morning and left behind at noon, it
         * was "a tag followed you across several places" at ten at night:
         * the top band, in the present tense, about something ten hours
         * gone. It is counted apart and scores nothing. What happened is
         * not taken back - see the headline - and a tag heard again is
         * back with everything that was known about it. */
        if (pv_tag_lapsed(t, now_us)) {
            if (out->n_lapsed < 0xFFu) {
                out->n_lapsed++;
            }
            lapsed_follower = lapsed_follower || pv_tag_is_follower(t);
            continue;
        }
        out->n_tags++;
        if (pv_tag_is_follower(t)) {
            out->n_following++;
        } else if (t->n_locales >= 2) {
            /* With you, and by its own account with its owner: said, and
             * not counted as following. See PV_OWNER_NEAR_CAP. */
            out->n_owner_near++;
            out->notes |= PV_NOTE_OWNER_NEAR;
        }

        /* Score this one. Presence in several locales is the whole argument;
         * duration is corroboration, and the separated state is what makes a
         * Find My tag interesting rather than somebody's nearby phone. */
        uint32_t sc = 0;
        if (t->n_locales >= 4)      sc = 88;
        else if (t->n_locales == 3) sc = 80;
        else if (t->n_locales == 2) sc = 66;
        else                        sc = 24; /* seen, but you have not moved */

        const uint32_t mins = (uint32_t)((t->last_us > t->first_us)
                                             ? (t->last_us - t->first_us) / 60000000ull
                                             : 0);
        if (mins >= 30)      sc += 8;
        else if (mins >= 10) sc += 4;

        if (pv_kind_is_separated(t->kind)) {
            sc += 6; /* away from its owner: the state that matters */
        }
        if (t->owner_near && sc > PV_OWNER_NEAR_CAP) {
            sc = PV_OWNER_NEAR_CAP; /* beside its owner: seen, and no more */
        }
        sc = clamp_u32(sc, 0, 100);

        if (sc > best) {
            best = sc;
            best_span_us = (t->last_us > t->first_us) ? (t->last_us - t->first_us) : 0;
            memcpy(out->worst_addr, t->addr, 6);
            out->worst_kind = t->kind;
            out->worst_locales = t->n_locales;
            out->worst_minutes = mins;
        }
    }

    uint32_t score = best;

    /* THE cap that keeps this from frightening people in cafés. Without a
     * second locale there is no evidence of following at all - only of
     * existing, which every tracker in every bag in the room also does. */
    if (s->n_locales <= 1 && score > 44) {
        score = 44;
    }
    /* And a single move is a coincidence waiting to happen: you and a stranger
     * can walk the same way once. */
    if (out->n_following && out->worst_locales < 3 && score > 69) {
        score = 69;
    }
    /* ON A DESK, ONE CHANGE IN THE SURROUNDINGS IS NOT A JOURNEY.
     *
     * The motion sensor saying nobody moved already holds back FOLLOWING.
     * It did not hold back the band below: half the networks in range
     * dropping out together reads as a second place, and two places scored
     * "A tracker stayed with you: keep watching" for somebody who had not
     * stood up, about the neighbour's keys. One such change is exactly what
     * a still room does; it is counted as not having moved.
     *
     * Two are not. A smooth car is a journey this sensor can miss, and
     * three places are more than one coincidence: they are still said,
     * below the alarm, as before. */
    if (s->moved_known && !s->moved && out->worst_locales < 3 && score > 44) {
        score = 44;
        out->notes |= PV_NOTE_ONE_PLACE;
    }

    score = clamp_u32(score, 0, 100);
    out->raw_score = (uint8_t)score;
    if (score > out->ceiling) {
        score = out->ceiling;
    }
    /* FOLLOWING TAKES LONGER THAN A STREET. See PV_FOLLOW_MIN_US. A ceiling
     * like the others: what was seen is all still reported, and `brief`
     * says time is the only thing missing. */
    if (score >= 70u && best_span_us < PV_FOLLOW_MIN_US) {
        score = 69;
        out->ceiling = 69;
        out->brief = true;
        out->notes |= PV_NOTE_SHORT;
    }
    out->score = (uint8_t)score;
    out->band = band_of(out->score);

    switch (out->band) {
    case PV_BAND_FOLLOWING:
        out->headline = "A tag followed you across several places";
        break;
    case PV_BAND_PERSISTENT:
        out->headline = "A tracker stayed with you: keep watching";
        break;
    case PV_BAND_SEEN:
        out->headline = "Trackers nearby: ordinary in a public place";
        break;
    case PV_BAND_QUIET:
    default:
        out->headline = s->n_locales <= 1
                            ? "Nothing following yet, but you have not moved"
                            : "No tracker has followed you between places so far";
        break;
    }
    /* Nothing with you now, and something was: said as what it is. Never
     * over a band that has something present to report. */
    if (lapsed_follower && out->band <= PV_BAND_SEEN && !out->n_following) {
        out->headline = "A tag that travelled with you has gone quiet";
    }
}

/* Rank key for one tag, highest first. Locales dominate because presence in
 * several PLACES is what separates a tracker following you from one that was
 * simply in the cafe; then how long it has been around; then sightings. A
 * tag beside its owner ranks with the one-place tags, whatever its places. */
static uint64_t tag_rank(const pv_tag_t *t)
{
    const uint64_t span = (t->last_us > t->first_us) ? (t->last_us - t->first_us) : 0;
    const uint64_t mins = span / 60000000ull;
    return ((uint64_t)places_as_evidence(t) << 40) |
           ((mins > 0xFFFFFull ? 0xFFFFFull : mins) << 20) |
           (t->sightings > 0xFFFFFu ? 0xFFFFFu : t->sightings);
}

bool pv_tag_at(const pv_state_t *s, unsigned index, uint64_t now_us,
               pv_tag_t *out, uint32_t *minutes)
{
    (void)now_us;
    if (!s || !out) {
        return false;
    }
    /* Select the index-th best by counting how many rank strictly above each
     * candidate. O(n^2) over 32 entries on a UI repaint, and it needs no
     * scratch array and cannot get its bookkeeping wrong the way a
     * mark-as-consumed scan can - which the first version of this did. Ties
     * break on table position so the order is stable between frames. */
    for (unsigned i = 0; i < PV_MAX_TAGS; i++) {
        if (!s->tags[i].in_use) {
            continue;
        }
        const uint64_t ri = tag_rank(&s->tags[i]);
        unsigned above = 0;
        for (unsigned j = 0; j < PV_MAX_TAGS; j++) {
            if (j == i || !s->tags[j].in_use) {
                continue;
            }
            const uint64_t rj = tag_rank(&s->tags[j]);
            if (rj > ri || (rj == ri && j < i)) {
                above++;
            }
        }
        if (above == index) {
            *out = s->tags[i];
            if (minutes) {
                const uint64_t span = (s->tags[i].last_us > s->tags[i].first_us)
                                          ? (s->tags[i].last_us - s->tags[i].first_us)
                                          : 0;
                *minutes = (uint32_t)(span / 60000000ull);
            }
            return true;
        }
    }
    return false;
}

const char *pv_kind_name(pv_kind_t k)
{
    switch (k) {
    case PV_KIND_FINDMY:      return "Find My";
    case PV_KIND_FINDMY_LOST: return "Find My (lost)";
    case PV_KIND_TILE:        return "Tile";
    case PV_KIND_SMARTTAG:    return "SmartTag";
    case PV_KIND_CHIPOLO:     return "Chipolo";
    case PV_KIND_FINDMY_GOOGLE: return "Find My Device";
    case PV_KIND_PEBBLEBEE:   return "Pebblebee";
    case PV_KIND_EDDYSTONE:   return "proximity beacon";
    case PV_KIND_FLIPPER:     return "Flipper Zero";
    case PV_KIND_SERIAL:      return "BLE serial link";
    case PV_KIND_GENERIC:     return "tracker tag";
    case PV_KIND_FINDMY_GOOGLE_LOST: return "Google tag, lost";
    case PV_KIND_GENERIC_LOST: return "tracker (lost)";
    case PV_KIND_UNKNOWN:
    default:                  return "unknown";
    }
}

const char *pv_band_name(pv_band_t b)
{
    switch (b) {
    case PV_BAND_QUIET:      return "QUIET";
    case PV_BAND_SEEN:       return "SEEN";
    case PV_BAND_PERSISTENT: return "PERSISTENT";
    case PV_BAND_FOLLOWING:  return "FOLLOWING";
    default:                 return "?";
    }
}

const char *pv_band_advice(pv_band_t b)
{
    switch (b) {
    case PV_BAND_QUIET:
        return "No tracker has followed you between places in what has been "
               "heard so far. This is not a clean bill of health: tags that "
               "rotate their address while their owner is nearby are missed, "
               "and a few minutes in one place proves nothing. Keep it running "
               "while you travel if you have a reason to be concerned.";
    case PV_BAND_SEEN:
        return "Trackers are nearby. That is completely ordinary: a busy room "
               "contains several, all in other people's bags. It only becomes "
               "meaningful if one is still here after you have moved.";
    case PV_BAND_PERSISTENT:
        return "Something has stayed with you. Keep moving and keep this "
               "running: another change of place is what separates a tag that "
               "is travelling with you from one that happens to be nearby. If "
               "it is your own, mark it known so it stops being counted.";
    case PV_BAND_FOLLOWING:
        return "A tracker has been present across several distinct places. "
               "That is a fact about radio, not a statement about anybody's "
               "intent: it may be yours, a friend's, or in a parcel you are "
               "carrying. Check those first. If it is none of them: your phone "
               "can usually make an unknown tag play a sound, most trackers "
               "carry a serial number the police can act on, and a report from "
               "this device records what was seen and when. If you believe you "
               "are being followed, contact local police or a support service "
               "rather than confronting the owner.";
    default:
        return "";
    }
}

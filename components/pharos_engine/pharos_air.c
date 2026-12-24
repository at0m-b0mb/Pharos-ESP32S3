/* Pharos - the air ledger. See pharos_air.h for why. */
#include "pharos_air.h"

#include <string.h>

#define SLOT_US ((uint64_t)PAIR_SLOT_MS * 1000ull)
/* The furthest back a question may reach: one row short of the whole ring,
 * because the oldest row is the one about to be overwritten. */
#define REACH_US ((uint64_t)(PAIR_SLOTS - 1u) * SLOT_US)

void pair_reset(pharos_air_t *a)
{
    if (a) {
        memset(a, 0, sizeof(*a));
    }
}

/* The row for absolute slot number `n`, cleared if it still holds an older
 * lap of the ring. */
static unsigned row_for(pharos_air_t *a, uint64_t n)
{
    const unsigned i = (unsigned)(n % PAIR_SLOTS);
    const uint32_t want = (uint32_t)(n + 1u);
    if (a->stamp[i] != want) {
        a->stamp[i] = want;
        memset(a->on_ms[i], 0, sizeof(a->on_ms[i]));
        a->ok[i] = 0;
        a->drop[i] = 0;
        a->cls_and[i] = 0xFF; /* AND identity: no visit yet */
        a->cls_any[i] = 0;
    }
    return i;
}

static uint16_t sat16(uint32_t v)
{
    return (uint16_t)(v > 0xFFFFu ? 0xFFFFu : v);
}

void pair_visit(pharos_air_t *a, uint8_t ch, uint64_t start_us, uint64_t end_us,
                uint8_t classes)
{
    if (!a || ch == 0 || ch >= PAIR_CH || end_us <= start_us) {
        return;
    }
    /* A visit longer than the ledger can describe is somebody's clock going
     * wrong; keep only its newest reach. */
    if (end_us - start_us > REACH_US) {
        start_us = end_us - REACH_US;
    }
    uint64_t t = start_us;
    while (t < end_us) {
        const uint64_t n = t / SLOT_US;
        const uint64_t edge = (n + 1u) * SLOT_US;
        const uint64_t stop = edge < end_us ? edge : end_us;
        const unsigned i = row_for(a, n);
        /* Rounded to the nearest millisecond, so a visit split across rows
         * still sums to its own length. */
        const uint32_t ms = (uint32_t)((stop - t + 500ull) / 1000ull);
        a->on_ms[i][ch] = sat16((uint32_t)a->on_ms[i][ch] + ms);
        a->cls_and[i] &= classes;
        a->cls_any[i] |= classes;
        t = stop;
    }
}

void pair_ring(pharos_air_t *a, uint64_t now_us, uint32_t ok, uint32_t drop)
{
    if (!a) {
        return;
    }
    const unsigned i = row_for(a, now_us / SLOT_US);
    a->ok[i] = sat16((uint32_t)a->ok[i] + ok);
    a->drop[i] = sat16((uint32_t)a->drop[i] + drop);
}

/* The absolute rows a question covers: [first, last], with the reach and
 * the minimum span applied to `since`, which is handed back clamped. */
static uint64_t span_rows(uint64_t since_us, uint64_t now_us, uint64_t *first, uint64_t *last)
{
    if (since_us > now_us) {
        since_us = now_us;
    }
    if (now_us - since_us > REACH_US) {
        since_us = now_us - REACH_US;
    }
    if (now_us - since_us < SLOT_US) {
        since_us = (now_us > SLOT_US) ? now_us - SLOT_US : 0u;
    }
    *first = since_us / SLOT_US;
    *last = now_us / SLOT_US;
    return since_us;
}

uint16_t pair_permil(const pharos_air_t *a, uint8_t ch, uint64_t since_us,
                     uint64_t now_us)
{
    if (!a || ch == 0 || ch >= PAIR_CH) {
        return 0;
    }
    uint64_t first, last;
    since_us = span_rows(since_us, now_us, &first, &last);
    uint64_t on = 0, on_oldest = 0;
    for (uint64_t n = first; n <= last; n++) {
        const unsigned i = (unsigned)(n % PAIR_SLOTS);
        if (a->stamp[i] == (uint32_t)(n + 1u)) {
            on += a->on_ms[i][ch];
            if (n == first) {
                on_oldest = a->on_ms[i][ch];
            }
        }
    }
    /* NEVER FLATTERED. The oldest row is only partly inside the window, and
     * a row does not remember WHEN within it the channel was heard. So the
     * part of that row before the window is assumed to hold as much of this
     * channel's time as it possibly could, and that is taken away: what is
     * left is a floor on the true share, exact when the window starts on a
     * row boundary and when the receiver was camped throughout. */
    const uint64_t before_ms = (since_us - first * SLOT_US) / 1000ull;
    on -= (on_oldest < before_ms) ? on_oldest : before_ms;
    const uint64_t whole_ms = (now_us - since_us) / 1000ull;
    if (whole_ms == 0) {
        return 0;
    }
    const uint64_t p = (on * 1000ull) / whole_ms;
    return (uint16_t)(p > 1000ull ? 1000ull : p);
}

uint16_t pair_visited(const pharos_air_t *a, uint64_t since_us, uint64_t now_us)
{
    if (!a) {
        return 0;
    }
    uint64_t first, last;
    (void)span_rows(since_us, now_us, &first, &last);
    uint16_t mask = 0;
    for (uint64_t n = first; n <= last; n++) {
        const unsigned i = (unsigned)(n % PAIR_SLOTS);
        if (a->stamp[i] != (uint32_t)(n + 1u)) {
            continue; /* a row from an older lap of the ring, or never written */
        }
        for (unsigned ch = 1; ch < PAIR_CH; ch++) {
            if (a->on_ms[i][ch]) {
                mask |= (uint16_t)(1u << ch);
            }
        }
    }
    return mask;
}

uint16_t pair_yield_permil(const pharos_air_t *a, uint64_t since_us, uint64_t now_us)
{
    if (!a) {
        return 1000;
    }
    uint64_t first, last;
    (void)span_rows(since_us, now_us, &first, &last);
    uint64_t ok = 0, drop = 0;
    for (uint64_t n = first; n <= last; n++) {
        const unsigned i = (unsigned)(n % PAIR_SLOTS);
        if (a->stamp[i] == (uint32_t)(n + 1u)) {
            ok += a->ok[i];
            drop += a->drop[i];
        }
    }
    if (ok + drop == 0) {
        return 1000;
    }
    return (uint16_t)((ok * 1000ull) / (ok + drop));
}

bool pair_heard_class(const pharos_air_t *a, uint8_t cls, uint64_t since_us,
                      uint64_t now_us)
{
    if (!a || !cls) {
        return false;
    }
    uint64_t first, last;
    (void)span_rows(since_us, now_us, &first, &last);
    bool any = false;
    for (uint64_t n = first; n <= last; n++) {
        const unsigned i = (unsigned)(n % PAIR_SLOTS);
        if (a->stamp[i] != (uint32_t)(n + 1u) || a->cls_any[i] == 0) {
            continue; /* a row with no visit says nothing either way */
        }
        if ((a->cls_and[i] & cls) != cls) {
            return false;
        }
        any = true;
    }
    return any;
}

bool pair_talk_due(pair_talk_t *t, const uint8_t rx[6], const uint8_t tx[6],
                   uint32_t now_ms)
{
    if (!t || !rx || !tx) {
        return true; /* no table: thin nothing */
    }
    uint32_t h = 2166136261u;
    for (unsigned i = 0; i < 6u; i++) {
        h = (h ^ tx[i]) * 16777619u;
    }
    for (unsigned i = 0; i < 6u; i++) {
        h = (h ^ rx[i]) * 16777619u;
    }
    /* FNV's low sixteen bits are a function of the low bits of what went in
     * and nothing else, so addresses that follow a pattern - one vendor's
     * block, a counter in two octets - land on a pattern of slots. Measured
     * on a hundred such conversations: half as many frames again let through
     * without this. Stir before slicing. */
    h ^= h >> 16;
    h *= 0x85ebca6bu;
    h ^= h >> 13;
    h *= 0xc2b2ae35u;
    h ^= h >> 16;
    /* Two places chosen independently, so that three pairs fighting over
     * the same two takes a coincidence rather than a busy afternoon. */
    const unsigned a = (unsigned)(h % PAIR_TALK_SLOTS);
    unsigned b = (unsigned)((h >> 8) % PAIR_TALK_SLOTS);
    if (b == a) {
        b = (a + 1u) % PAIR_TALK_SLOTS;
    }
    /* Never 0, so an empty slot matches nobody. */
    const uint16_t tag = (uint16_t)((h >> 16) | 1u);
    unsigned slot;
    if (t->tag[a] == tag) {
        slot = a;
    } else if (t->tag[b] == tag) {
        slot = b;
    } else {
        /* New here: an empty place, or else the one used longest ago. */
        slot = !t->tag[a]   ? a
               : !t->tag[b] ? b
               : ((uint32_t)(now_ms - t->at_ms[a]) >= (uint32_t)(now_ms - t->at_ms[b])) ? a
                                                                                        : b;
        t->tag[slot] = tag;
        t->at_ms[slot] = now_ms;
        return true;
    }
    if ((uint32_t)(now_ms - t->at_ms[slot]) < PAIR_TALK_MS) {
        return false; /* the clock is NOT moved: a stream still passes twice a second */
    }
    t->at_ms[slot] = now_ms;
    return true;
}

void pair_span_note(pair_span_t *s, uint64_t t_us, uint64_t gap_us)
{
    if (!s) {
        return;
    }
    if (s->count == 0 || t_us < s->last_us || t_us - s->last_us > gap_us) {
        s->first_us = t_us;
        s->count = 0;
    }
    s->last_us = t_us;
    s->count++;
}

uint32_t pair_span_window_ms(const pair_span_t *s, uint64_t now_us, uint64_t gap_us)
{
    if (!s || s->count == 0 || now_us < s->last_us || now_us - s->last_us > gap_us ||
        now_us < s->first_us) {
        return 15000u;
    }
    const uint64_t ms = (now_us - s->first_us) / 1000ull + 1000ull;
    return (uint32_t)(ms < 2000ull ? 2000ull : ms > 15000ull ? 15000ull : ms);
}

uint16_t pair_hear_permil(uint32_t heard, uint32_t on_ms, uint16_t beacon_tu)
{
    if (beacon_tu < 20u || beacon_tu > 1000u) {
        beacon_tu = 100u;
    }
    /* A time unit is 1024 microseconds. */
    const uint64_t expected = ((uint64_t)on_ms * 1000ull) / ((uint64_t)beacon_tu * 1024ull);
    if (expected < 20u) {
        return PAIR_UNKNOWN;
    }
    const uint64_t p = ((uint64_t)heard * 1000ull) / expected;
    return (uint16_t)(p > 1000ull ? 1000ull : p);
}

uint16_t pair_share_permil(uint32_t part_ms, uint32_t whole_ms)
{
    if (whole_ms == 0) {
        return 0;
    }
    const uint64_t p = ((uint64_t)part_ms * 1000ull) / whole_ms;
    return (uint16_t)(p > 1000ull ? 1000ull : p);
}

pair_ears_t pair_ears(bool on, uint32_t off_ms, uint32_t unheard_ms,
                      uint32_t refused_run)
{
    if (!on) {
        return off_ms >= PAIR_EARS_OFF_MS ? PAIR_EARS_OFF : PAIR_EARS_HEARING;
    }
    if (refused_run >= PAIR_EARS_STUCK_HOPS) {
        return PAIR_EARS_OFF;
    }
    return unheard_ms >= PAIR_EARS_SILENT_MS ? PAIR_EARS_SILENT : PAIR_EARS_HEARING;
}

bool pair_revive_due(uint32_t unheard_ms, uint32_t tried_at_ms)
{
    if (unheard_ms < PAIR_REVIVE_MS) {
        return false;
    }
    if (tried_at_ms == 0u || tried_at_ms > unheard_ms) {
        return true; /* not tried in THIS silence */
    }
    return unheard_ms - tried_at_ms >= PAIR_REVIVE_AGAIN_MS;
}

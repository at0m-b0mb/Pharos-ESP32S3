/* Pharos - the Watchtower rotation. See pharos_tower.h for why this is a
 * rotation and not six simultaneous watches. */
#include "pharos_tower.h"

#include <string.h>

static void copy_bounded(char *dst, size_t cap, const char *src)
{
    size_t i = 0;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    for (; src[i] && i + 1u < cap; i++) {
        dst[i] = src[i];
    }
    dst[i] = '\0';
}

void ptw_reset(ptw_state_st *s, uint32_t dwell_ms)
{
    if (!s) {
        return;
    }
    memset(s, 0, sizeof(*s));
    /* A floor, because a rotation faster than the engines' own windows would
     * hand every watch a slice too short to conclude anything - six lenses all
     * reporting UNKNOWN forever, which looks exactly like six broken lenses. */
    s->dwell_ms = (dwell_ms < 2000u) ? 2000u : dwell_ms;
}

int ptw_find(const ptw_state_st *s, const char *id)
{
    if (!s || !id) {
        return -1;
    }
    for (unsigned i = 0; i < s->n; i++) {
        if (strcmp(s->w[i].id, id) == 0) {
            return (int)i;
        }
    }
    return -1;
}

int ptw_arm_every(ptw_state_st *s, const char *id, const char *name,
                  uint8_t period)
{
    if (!s || !id || !id[0] || s->n >= PTW_MAX_WATCHES) {
        return -1;
    }
    if (ptw_find(s, id) >= 0) {
        return -1;
    }
    if (period < 1u) {
        period = 1u;
    }
    if (period > PTW_MAX_PERIOD) {
        /* A watch that only ran every fifth lap would be stale on the ring
         * more often than not, which is a dot that means nothing. */
        period = PTW_MAX_PERIOD;
    }
    ptw_watch_t *w = &s->w[s->n];
    memset(w, 0, sizeof(*w));
    copy_bounded(w->id, sizeof(w->id), id);
    copy_bounded(w->name, sizeof(w->name), name ? name : id);
    w->state = PTW_UNKNOWN;
    w->period = period;
    w->armed = true;
    return (int)s->n++;
}

int ptw_arm(ptw_state_st *s, const char *id, const char *name)
{
    return ptw_arm_every(s, id, name, 1u);
}

/* Is this watch due on the lap now in progress? */
static bool due_now(const ptw_state_st *s, unsigned i)
{
    const ptw_watch_t *w = &s->w[i];
    if (!w->armed) {
        return false;
    }
    const uint8_t p = w->period ? w->period : 1u;
    return (s->rotations % (uint32_t)p) == 0u;
}

void ptw_report(ptw_state_st *s, const char *id, ptw_state_t state,
                uint8_t score, uint8_t ceiling, uint64_t now_us)
{
    const int i = ptw_find(s, id);
    if (i < 0) {
        return;
    }
    ptw_watch_t *w = &s->w[i];
    w->state = state;
    w->score = score;
    w->ceiling = ceiling;
    w->seen_us = now_us;
    /* When it came back down, for ptw_standing_over(): dated by the first
     * calm reading after an assertion, and forgotten when it asserts again. */
    if (state >= PTW_ELEVATED) {
        w->calm_us = 0;
    } else if (!w->calm_us && w->ep_state >= PTW_ELEVATED) {
        w->calm_us = now_us;
    }

    /* The high-water mark. A quiet reading never lowers it: the air going
     * calm again is not evidence that nothing happened, and this is the only
     * record that it did. */
    if (state > w->peak_state ||
        (state == w->peak_state && score > w->peak_score)) {
        w->peak_state = state;
        w->peak_score = score;
        w->peak_us = now_us;
    }

    /* THE EPISODE, which unlike the mark above can begin again - see
     * ptw_watch_t::ep_state. It is over once the frame clock has been quiet
     * and the watch itself has stopped asserting the finding. Both: frames
     * that stop while the reading stays up are a score draining out of its
     * window, or a standing finding (a copied network) whose channel the
     * radio has merely left for a while - and neither is an ending. */
    if (state < PTW_ELEVATED) {
        if (w->hostile_us && now_us > w->hostile_us &&
            now_us - w->hostile_us > PTW_EPISODE_QUIET_US) {
            w->ep_over = true;
        }
        return;
    }
    const bool frames_again = w->hostile_us &&
        (now_us <= w->hostile_us ||
         now_us - w->hostile_us <= PTW_EPISODE_QUIET_US);
    if (w->ep_over && frames_again) {
        /* It ended, and here it is again with frames arriving: a new one,
         * with its own mark starting from this reading. */
        w->ep_over = false;
        w->ep_state = state;
        w->ep_score = score;
        w->ep_us = now_us;
        w->ep_began_us = now_us;
    } else if (state > w->ep_state ||
               (state == w->ep_state && score > w->ep_score)) {
        if (w->ep_state < PTW_ELEVATED) {
            w->ep_began_us = now_us; /* the first, or the first since "seen" */
        }
        w->ep_state = state;
        w->ep_score = score;
        w->ep_us = now_us;
    } else {
        return;
    }
    /* The latch is reported with its age, and "an hour ago" must not be
     * said of something that has just happened again: an episode that
     * reaches the latched level dates the latch. */
    if (w->ep_state == w->peak_state) {
        w->peak_us = now_us;
    }
}

void ptw_hostile(ptw_state_st *s, const char *id, uint64_t us)
{
    const int i = s ? ptw_find(s, id) : -1;
    if (i < 0 || !us) {
        return;
    }
    ptw_watch_t *w = &s->w[i];
    if (us > w->hostile_us) {
        /* Silence between two frames, and the watch was no longer
         * asserting anything: that episode ended, even if no reading came
         * in during the silence to notice. */
        if (w->hostile_us && us - w->hostile_us > PTW_EPISODE_QUIET_US &&
            w->state < PTW_ELEVATED) {
            w->ep_over = true;
        }
        w->hostile_us = us;
    }
}

bool ptw_episode_since(const ptw_state_st *s, unsigned i, uint64_t noted_us)
{
    if (!s || i >= s->n) {
        return false;
    }
    return s->w[i].ep_began_us > noted_us;
}

int ptw_live_hostile(const ptw_state_st *s, uint64_t now_us, uint64_t within_us)
{
    if (!s) {
        return -1;
    }
    int best = -1;
    for (unsigned i = 0; i < s->n; i++) {
        const uint64_t h = s->w[i].hostile_us;
        if (h && now_us >= h && now_us - h <= within_us &&
            (best < 0 || h > s->w[best].hostile_us)) {
            best = (int)i;
        }
    }
    return best;
}

bool ptw_disconnect_trigger(uint32_t recent, uint64_t last_us, uint64_t now_us,
                            uint64_t last_fire_us)
{
    if (recent < PTW_TRIG_FRAMES || !last_us || now_us < last_us ||
        now_us - last_us >= PTW_TRIG_FRESH_US) {
        return false;
    }
    if (last_fire_us && now_us >= last_fire_us &&
        now_us - last_fire_us <= PTW_TRIG_COOLDOWN_US) {
        return false;
    }
    return true;
}

uint64_t ptw_grab_last(const ptw_grabs_t *g)
{
    uint64_t last = 0;
    for (unsigned i = 0; g && i < PTW_GRAB_MAX; i++) {
        if (g->t[i] > last) {
            last = g->t[i];
        }
    }
    return last;
}

bool ptw_grab_allowed(const ptw_grabs_t *g, uint64_t now_us)
{
    if (!g) {
        return false;
    }
    unsigned recent = 0;
    for (unsigned i = 0; i < PTW_GRAB_MAX; i++) {
        const uint64_t t = g->t[i];
        if (!t || now_us < t) {
            continue;
        }
        if (now_us - t <= PTW_TRIG_COOLDOWN_US) {
            return false;
        }
        if (now_us - t <= PTW_GRAB_WINDOW_US) {
            recent++;
        }
    }
    return recent < PTW_GRAB_MAX;
}

void ptw_grab_note(ptw_grabs_t *g, uint64_t now_us)
{
    if (!g) {
        return;
    }
    /* Overwrite the oldest. */
    unsigned oldest = 0;
    for (unsigned i = 1; i < PTW_GRAB_MAX; i++) {
        if (g->t[i] < g->t[oldest]) {
            oldest = i;
        }
    }
    g->t[oldest] = now_us;
}

bool ptw_preempt(ptw_state_st *s, const char *id, uint64_t now_us)
{
    const int i = s ? ptw_find(s, id) : -1;
    if (i < 0 || !s->w[i].armed) {
        return false;
    }
    /* True whenever the watch is armed, moved or not: the cursor can rest
     * on a watch that is not the live lens (the ring was paused and resumed
     * elsewhere), and the caller decides the lens switch by the live lens. */
    const bool moved = (s->cursor != (unsigned)i) || !s->handover_us;
    /* Remember whose turn this breaks into - once. A ring that has never
     * turned has no place to go back to, and a hand-over during a
     * hand-over keeps the first bookmark: the watch that was really
     * interrupted is the one the rota owes. */
    if (s->cursor != (unsigned)i && s->handover_us && !s->resume_set) {
        const uint64_t slice = (uint64_t)s->dwell_ms * 1000ull;
        const uint64_t had =
            (now_us >= s->handover_us) ? now_us - s->handover_us : 0;
        s->resume_set = true;
        s->resume = s->cursor;
        s->resume_again = (had * 2ull < slice);
    }
    s->cursor = (unsigned)i;
    s->handover_us = now_us;
    s->asked_us = now_us; /* the caller starts it: that is this slice's ask */
    s->held = 0;
    s->advance = false;
    if (moved) {
        s->w[i].visits++;
    }
    return true;
}

bool ptw_resting(const ptw_state_st *s, const char *id, uint64_t now_us)
{
    if (!s || !s->rest_until_us || now_us >= s->rest_until_us) {
        return false;
    }
    const int i = ptw_find(s, id);
    return i >= 0 && (unsigned)i == s->rest_who;
}

bool ptw_grab(ptw_state_st *s, ptw_grabs_t *g, const char *id, uint64_t now_us)
{
    /* A watch whose hold was just cut owes the ring its turns, and asking
     * is free: a refusal here is not charged, or the watch that may not
     * have the radio would spend the budget of the ones that may. */
    if (ptw_resting(s, id, now_us)) {
        return false;
    }
    /* The hand-over first, the charge after: only a hand-over that
     * happened is one. */
    if (!g || !ptw_grab_allowed(g, now_us) || !ptw_preempt(s, id, now_us)) {
        return false;
    }
    ptw_grab_note(g, now_us);
    return true;
}

static void acknowledge_at(ptw_watch_t *w)
{
    w->peak_state = PTW_UNKNOWN;
    w->peak_score = 0;
    w->peak_us = 0;
    w->ep_state = PTW_UNKNOWN;
    w->ep_score = 0;
    w->ep_us = 0;
    w->ep_began_us = 0;
    w->ep_over = false;
    w->calm_us = 0;
}

void ptw_acknowledge(ptw_state_st *s)
{
    if (!s) {
        return;
    }
    for (unsigned i = 0; i < s->n; i++) {
        acknowledge_at(&s->w[i]);
    }
}

void ptw_acknowledge_one(ptw_state_st *s, const char *id)
{
    const int i = (s && id) ? ptw_find(s, id) : -1;
    if (i >= 0) {
        acknowledge_at(&s->w[i]);
    }
}

/* One full pass of the ring, in microseconds. Used as the unit for freshness
 * so that arming another watch cannot quietly turn honest dots into lying
 * ones: add a seventh watch and every reading is allowed to be correspondingly
 * older before it counts as stale, because that is genuinely how much longer
 * it now takes to get back round. */
static uint64_t rotation_us(const ptw_state_st *s)
{
    /* A lap is however many watches are due on it, and that varies - so the
     * unit of freshness is the AVERAGE lap: the total work of one full cycle
     * of every period, divided by the laps in it. Using the shortest lap would
     * declare a period-2 watch stale the moment it skipped a turn it was never
     * due to take. */
    unsigned slices = 0;
    for (unsigned i = 0; i < s->n; i++) {
        if (!s->w[i].armed) {
            continue;
        }
        const uint8_t p = s->w[i].period ? s->w[i].period : 1u;
        /* Turns this watch takes per PTW_MAX_PERIOD laps. */
        slices += PTW_MAX_PERIOD / p;
    }
    if (!slices) {
        slices = 1;
    }
    const uint64_t cycle = (uint64_t)slices * (uint64_t)s->dwell_ms * 1000ull;
    return cycle / PTW_MAX_PERIOD;
}

ptw_freshness_t ptw_freshness(const ptw_state_st *s, unsigned i, uint64_t now_us)
{
    if (!s || i >= s->n) {
        return PTW_EXPIRED;
    }
    const ptw_watch_t *w = &s->w[i];
    /* Never having looked is not the same as having a stale reading, but for
     * drawing purposes both are "do not stand behind this". */
    if (!w->seen_us || now_us < w->seen_us) {
        return PTW_EXPIRED;
    }
    const uint64_t age = now_us - w->seen_us;
    /* Scaled by THIS watch's period: a survey that is only due every second
     * lap must not be called stale for arriving exactly on schedule. */
    const uint64_t rot =
        rotation_us(s) * (uint64_t)(w->period ? w->period : 1u);
    if (age <= rot * PTW_AGEING_ROTATIONS) {
        return PTW_FRESH;
    }
    if (age <= rot * PTW_EXPIRED_ROTATIONS) {
        return PTW_AGEING;
    }
    return PTW_EXPIRED;
}

int ptw_turn(ptw_state_st *s, uint64_t now_us, bool hold, bool *changed)
{
    if (changed) {
        *changed = false;
    }
    if (!s || !s->n) {
        return -1;
    }
    unsigned armed = 0;
    for (unsigned i = 0; i < s->n; i++) {
        if (s->w[i].armed) {
            armed++;
        }
    }
    if (!armed) {
        return -1;
    }

    /* First call: start the clock and take the first armed watch. */
    if (!s->handover_us) {
        s->handover_us = now_us;
        s->cursor = 0;
        while (!s->w[s->cursor].armed) {
            s->cursor = (s->cursor + 1u) % s->n;
        }
        s->w[s->cursor].visits++;
        if (changed) {
            *changed = true;
        }
        return (int)s->cursor;
    }

    /* STAYING PUT WHILE SOMETHING IS HAPPENING.
     *
     * A rotation that walks away from an attack in progress to keep its rota
     * tidy is worse than no rotation: the one moment the operator needs a full
     * dwell is the moment evidence is arriving, and that is also exactly when
     * the confidence ceiling most needs the airtime. The caller says when the
     * active watch is earning its slice, and the tower simply waits. */
    const uint64_t slice = (uint64_t)s->dwell_ms * 1000ull;
    const bool slice_done = s->advance ||
        ((now_us >= s->handover_us) && (now_us - s->handover_us >= slice));

    if (!slice_done) {
        return (int)s->cursor; /* mid-slice; nothing to decide */
    }

    /* The slice is up. A watch that is hearing something may keep it - but
     * only so many times in a row. An unbounded hold starves the whole ring,
     * and it does so quietest where it matters most: the other watches simply
     * never run, and their dots stay hollow forever. */
    const uint32_t cap =
        s->lens_hold ? PTW_MAX_LENS_HOLD_SLICES : PTW_MAX_HOLD_SLICES;
    /* A watch that is resting takes its own turn in the rota like anybody
     * else, and may not stretch it: its turn can fall straight after the
     * stay that was cut, and two caps end to end are one stay of twice the
     * length. */
    const bool resting = s->rest_until_us && now_us < s->rest_until_us &&
                         s->rest_who == s->cursor;
    if (hold && !s->advance && !resting && s->held < cap) {
        s->held++;
        s->handover_us = now_us; /* extend, do not accumulate debt */
        return (int)s->cursor;
    }
    /* It asked to hold and the cap said no: the ring is owed its turns, and
     * this watch may not take the radio straight back out of turn. A hold
     * that simply stopped being asked for owes nothing. */
    if (hold && !s->advance && !resting) {
        s->rest_who = s->cursor;
        s->rest_until_us = now_us + (uint64_t)PTW_HOLD_REST_SLICES * slice;
    }
    s->held = 0;
    s->advance = false;

    const unsigned was = s->cursor;

    /* BACK TO WHERE IT WAS. The slice that just ended was taken out of turn
     * (ptw_preempt): the rota carries on from the watch it broke into, not
     * from the one that took the radio. Going back is not a lap. */
    if (s->resume_set) {
        s->resume_set = false;
        s->cursor = s->resume;
        if (s->resume_again && due_now(s, s->cursor)) {
            s->handover_us = now_us;
            s->w[s->cursor].visits++;
            if (changed) {
                *changed = (s->cursor != was);
            }
            return (int)s->cursor;
        }
        /* It had most of its turn, or it has been switched off since: the
         * ordinary step below takes the next one due after it. */
    }

    /* Two full sweeps at most: one to find the next watch due on this lap, and
     * if the lap has nothing else due, a second after the lap counter turns
     * over. Without the second pass a ring of period-2 watches would stall the
     * moment it reached an odd lap. */
    bool moved = false;
    for (unsigned pass = 0; pass < 2u && !moved; pass++) {
        for (unsigned step = 0; step < s->n; step++) {
            const unsigned next = (s->cursor + 1u) % s->n;
            if (next <= s->cursor) {
                s->rotations++; /* the lap turned over */
            }
            s->cursor = next;
            if (due_now(s, s->cursor)) {
                moved = true;
                break;
            }
        }
    }
    s->handover_us = now_us;
    s->w[s->cursor].visits++;
    if (changed) {
        *changed = (s->cursor != was);
    }
    return (int)s->cursor;
}

const char *ptw_start_due(ptw_state_st *s, int who, bool changed,
                          const char *live_id)
{
    if (!s || who < 0 || (unsigned)who >= s->n) {
        return NULL;
    }
    const char *id = s->w[who].id;
    if (live_id && strcmp(live_id, id) == 0) {
        return NULL; /* the watch whose turn it is has the radio */
    }
    /* It does not. A turn that just changed hands is the ordinary case;
     * otherwise the radio was let go, or taken by something else, under a
     * ring that is running - and the watch is asked for once this slice. */
    if (!changed && s->asked_us == s->handover_us) {
        return NULL;
    }
    s->asked_us = s->handover_us;
    return id;
}

static bool somebody_is_doing_it(const char *open_id);

ptw_idle_t ptw_left_open(bool ring_on, bool paused_by_hand, const char *open_id,
                         uint64_t idle_us, uint64_t limit_us)
{
    if (ring_on || paused_by_hand || !open_id || !open_id[0] ||
        idle_us <= limit_us) {
        return PTW_IDLE_NO;
    }
    if (somebody_is_doing_it(open_id) &&
        idle_us <= (uint64_t)PTW_BUSY_LIMITS * limit_us) {
        return PTW_IDLE_BUSY;
    }
    return PTW_IDLE_RETURN;
}

static bool somebody_is_doing_it(const char *open_id)
{
    return open_id && (strcmp(open_id, "wifi.locate") == 0 ||
                       strncmp(open_id, "train.", 6) == 0);
}

ptw_idle_t ptw_left_open_lead(bool ring_on, bool paused_by_hand, const char *open_id,
                              uint64_t idle_us, uint64_t limit_us, bool lead_waiting)
{
    if (lead_waiting && limit_us > PTW_LEAD_IDLE_US && !somebody_is_doing_it(open_id)) {
        limit_us = PTW_LEAD_IDLE_US;
    }
    return ptw_left_open(ring_on, paused_by_hand, open_id, idle_us, limit_us);
}

uint64_t ptw_calm_for(const ptw_state_st *s, unsigned i, uint64_t now_us)
{
    if (!s || i >= s->n) {
        return 0;
    }
    const ptw_watch_t *w = &s->w[i];
    if (!w->calm_us || w->state >= PTW_ELEVATED || w->ep_state < PTW_ELEVATED ||
        now_us <= w->calm_us) {
        return 0;
    }
    return now_us - w->calm_us;
}

bool ptw_standing_over(const ptw_state_st *s, unsigned i, uint64_t now_us)
{
    if (!s || i >= s->n || s->w[i].hostile_us) {
        return false;
    }
    return ptw_calm_for(s, i, now_us) >= PTW_STANDING_QUIET_US;
}

bool ptw_set_armed(ptw_state_st *s, unsigned i, bool armed)
{
    if (!s || i >= s->n) {
        return false;
    }
    if (s->w[i].armed == armed) {
        return true;
    }
    if (!armed) {
        /* The last one cannot be switched off. The ring's own controls are
         * reached THROUGH the ring, so a watchtower watching nothing would be
         * a state somebody could enter and not obviously get out of. */
        unsigned others = 0;
        for (unsigned k = 0; k < s->n; k++) {
            if (k != i && s->w[k].armed) {
                others++;
            }
        }
        if (!others) {
            return false;
        }
    }
    s->w[i].armed = armed;
    if (armed) {
        /* A watch just switched on has no reading, and must not inherit the
         * stale one it had before it was switched off. */
        s->w[i].seen_us = 0;
        s->w[i].state = PTW_UNKNOWN;
        s->w[i].score = 0;
    } else if (s->cursor == i) {
        /* It was holding the radio. The next turn moves on; zeroing the
         * clock here replayed the first-call path and restarted the lap. */
        s->advance = true;
    }
    return true;
}

bool ptw_set_period(ptw_state_st *s, unsigned i, uint8_t period)
{
    if (!s || i >= s->n) {
        return false;
    }
    if (period < 1u) {
        period = 1u;
    }
    if (period > PTW_MAX_PERIOD) {
        period = PTW_MAX_PERIOD;
    }
    s->w[i].period = period;
    return true;
}

uint32_t ptw_lap_ms(const ptw_state_st *s)
{
    if (!s) {
        return 0;
    }
    /* The average lap, in the same terms rotation_us uses: total work of one
     * full cycle of every period, divided by the laps in it. */
    unsigned slices = 0;
    for (unsigned i = 0; i < s->n; i++) {
        if (!s->w[i].armed) {
            continue;
        }
        const uint8_t p = s->w[i].period ? s->w[i].period : 1u;
        slices += PTW_MAX_PERIOD / p;
    }
    return (uint32_t)((slices * s->dwell_ms) / PTW_MAX_PERIOD);
}

void ptw_summarise(const ptw_state_st *s, uint64_t now_us, ptw_summary_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->worst_index = -1;
    out->latched_index = -1;
    out->latched_state = PTW_UNKNOWN;
    out->worst = PTW_UNKNOWN;
    if (!s) {
        out->headline = "no watches";
        return;
    }

    for (unsigned i = 0; i < s->n; i++) {
        const ptw_watch_t *w = &s->w[i];
        if (!w->armed) {
            continue;
        }
        out->armed++;

        const ptw_freshness_t f = ptw_freshness(s, i, now_us);
        if (!w->seen_us) {
            out->unknown++;
            continue;
        }
        if (f == PTW_EXPIRED) {
            /* Had a reading once, but not one to stand behind now. It counts
             * as neither reporting nor quiet - saying "all quiet" on the
             * strength of a reading three rotations old is the exact comfort
             * this engine exists to refuse. */
            continue;
        }
        out->reporting++;
        if (w->state <= PTW_QUIET) {
            out->quiet++;
        }
        if (w->state == PTW_ALARM) {
            out->alarms++;
        }
        if (w->state > out->worst ||
            (w->state == out->worst && out->worst_index >= 0 &&
             w->score > s->w[out->worst_index].score)) {
            out->worst = w->state;
            out->worst_index = (int)i;
        }
    }

    /* WHAT HAPPENED WHILE NOBODY WAS LOOKING.
     *
     * Scanned across every armed watch regardless of freshness, because that
     * is the entire point: a burst that lasted two seconds four minutes ago is
     * exactly the thing a rotation exists to catch and a live reading cannot
     * show. */
    for (unsigned i = 0; i < s->n; i++) {
        const ptw_watch_t *w = &s->w[i];
        /* Armed or not: a latch is history, and disarming a watch must not
         * quietly drop what it was holding. Only an acknowledgement clears
         * one. */
        if (w->peak_state < PTW_ELEVATED) {
            continue;
        }
        if (w->peak_state > out->latched_state) {
            out->latched_state = w->peak_state;
            out->latched_index = (int)i;
            out->latched_age_s =
                (now_us > w->peak_us) ? (uint32_t)((now_us - w->peak_us) / 1000000ull)
                                      : 0u;
        }
    }

    /* The headline says what is TRUE of the watches that have actually looked
     * recently - never "all quiet" on the strength of watches that have not. */
    if (out->alarms) {
        out->headline = (out->alarms > 1u) ? "ALERTS" : "ALERT";
    } else if (out->latched_state >= PTW_ALARM) {
        /* Not happening now, but it happened. Distinguished from a live alarm
         * in words as well as in the age reported alongside it - somebody
         * walking up to the device must be able to tell "there is an attack"
         * from "there was one". */
        out->headline = "SOMETHING HAPPENED";
    } else if (out->worst == PTW_ELEVATED) {
        out->headline = "something is up";
    } else if (out->latched_state >= PTW_ELEVATED) {
        /* A real finding, earlier. This fell through to "all quiet" under
         * an orange ring: two claims that cannot both hold. */
        out->headline = "something was up";
    } else if (out->worst == PTW_NOTED) {
        out->headline = "worth a look";
    } else if (!out->armed) {
        out->headline = "no watches";
    } else if (!out->reporting) {
        out->headline = "still listening";
    } else if (out->reporting < out->armed) {
        /* Deliberately not "all quiet": some of the ring has not reported
         * inside its own window, and the operator should know the picture is
         * partial rather than be told everything is fine. */
        out->headline = "quiet so far";
    } else {
        out->headline = "all quiet";
    }
}

const char *ptw_state_name(ptw_state_t st)
{
    switch (st) {
    case PTW_UNKNOWN:  return "not yet";
    case PTW_QUIET:    return "quiet";
    case PTW_NOTED:    return "noted";
    case PTW_ELEVATED: return "elevated";
    case PTW_ALARM:    return "ALARM";
    default:           return "?";
    }
}

/* ---- the owner's choice, kept by name -------------------------------- */

#define SV_HEAD 2u         /* version, record count */
#define SV_ARMED 0x01u
#define SV_LEAVE 0xFFu     /* "the save has no period for this watch" */

/* A byte an id may hold. A NUL or a space inside a saved name would make it
 * compare equal to a shorter one, so a name with either is not a name. */
static bool sv_id_ok(const uint8_t *id, size_t n)
{
    if (n < 1u || n > PTW_ID_MAX) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        if (id[i] <= 0x20u || id[i] >= 0x7fu) {
            return false;
        }
    }
    return true;
}

/* The record at *off, and *off moved past it. False if it does not fit or
 * its name is not one. */
static bool sv_next(const uint8_t *b, size_t len, size_t *off,
                    const uint8_t **id, size_t *idlen, uint8_t *flags,
                    uint8_t *period)
{
    size_t o = *off;
    if (o >= len) {
        return false;
    }
    const size_t n = b[o++];
    if (len - o < n + 2u || !sv_id_ok(b + o, n)) {
        return false;
    }
    *id = b + o;
    *idlen = n;
    *flags = b[o + n];
    *period = b[o + n + 1u];
    *off = o + n + 2u;
    return true;
}

/* How many records, or -1 unless every byte is accounted for: the version,
 * exactly the records the count promises and nothing after them, no name
 * twice, and at least one watch armed - a ring cannot be left with none, so
 * a save with none was not written by one. */
static int sv_check(const uint8_t *b, size_t len)
{
    if (!b || len < SV_HEAD || b[0] != PTW_SAVE_VERSION ||
        b[1] < 1u || b[1] > PTW_SAVE_RECORDS) {
        return -1;
    }
    const unsigned count = b[1];
    size_t off = SV_HEAD;
    unsigned armed = 0;
    for (unsigned i = 0; i < count; i++) {
        const uint8_t *id, *jd;
        size_t n, m;
        uint8_t flags, period;
        const size_t at = off;
        if (!sv_next(b, len, &off, &id, &n, &flags, &period)) {
            return -1;
        }
        size_t prior = SV_HEAD;
        while (prior < at) {
            uint8_t f2, p2;
            if (!sv_next(b, at, &prior, &jd, &m, &f2, &p2)) {
                return -1;
            }
            if (m == n && memcmp(id, jd, n) == 0) {
                return -1;
            }
        }
        armed += (flags & SV_ARMED) ? 1u : 0u;
    }
    if (off != len || armed == 0u) {
        return -1;
    }
    return (int)count;
}

static int sv_find(const ptw_state_st *s, const uint8_t *id, size_t n)
{
    for (unsigned i = 0; i < s->n; i++) {
        if (strlen(s->w[i].id) == n && memcmp(s->w[i].id, id, n) == 0) {
            return (int)i;
        }
    }
    return -1;
}

/* Put a choice on the ring. want[i] is 1 armed, 0 not, -1 no opinion;
 * period[i] is SV_LEAVE for no opinion. Periods first, because they cannot
 * be refused. The arming is taken whole or not at all: if it would leave no
 * watch armed it is not somebody's choice for THIS ring, and the ring keeps
 * the arming it shipped with. Arming goes before disarming so that the ring
 * is never empty on the way from one to the other. */
static void sv_apply(ptw_state_st *s, const int8_t *want, const uint8_t *period)
{
    unsigned left = 0;
    for (unsigned i = 0; i < s->n; i++) {
        if (period[i] != SV_LEAVE) {
            (void)ptw_set_period(s, i, period[i]);
        }
        left += (want[i] < 0 ? s->w[i].armed : want[i] != 0) ? 1u : 0u;
    }
    if (left == 0u) {
        return;
    }
    for (unsigned i = 0; i < s->n; i++) {
        if (want[i] > 0) {
            (void)ptw_set_armed(s, i, true);
        }
    }
    for (unsigned i = 0; i < s->n; i++) {
        if (want[i] == 0) {
            (void)ptw_set_armed(s, i, false);
        }
    }
}

size_t ptw_save(const ptw_state_st *s, const uint8_t *prev, size_t prev_len,
                uint8_t *out, size_t cap)
{
    if (!s || !out || s->n == 0u || cap < SV_HEAD) {
        return 0;
    }
    size_t o = SV_HEAD;
    unsigned count = 0;
    for (unsigned i = 0; i < s->n && i < PTW_MAX_WATCHES; i++) {
        const ptw_watch_t *w = &s->w[i];
        const size_t n = strlen(w->id);
        if (!sv_id_ok((const uint8_t *)w->id, n)) {
            continue; /* cannot be kept by a name it does not have */
        }
        if (cap - o < n + 3u) {
            return 0; /* the ring's own records are not optional */
        }
        out[o++] = (uint8_t)n;
        memcpy(out + o, w->id, n);
        o += n;
        out[o++] = w->armed ? SV_ARMED : 0u;
        out[o++] = w->period ? w->period : 1u;
        count++;
    }
    if (count == 0u) {
        return 0;
    }
    /* Names the old save knew that this ring does not have: a watch that
     * could not join this boot. Kept while there is room, in the order they
     * were, so one bad boot does not cost a setting. */
    const int had = sv_check(prev, prev_len);
    size_t off = SV_HEAD;
    for (int i = 0; i < had && count < PTW_SAVE_RECORDS; i++) {
        const uint8_t *id;
        size_t n;
        uint8_t flags, period;
        if (!sv_next(prev, prev_len, &off, &id, &n, &flags, &period)) {
            break;
        }
        if (sv_find(s, id, n) >= 0) {
            continue;
        }
        if (cap - o < n + 3u) {
            break;
        }
        out[o++] = (uint8_t)n;
        memcpy(out + o, id, n);
        o += n;
        out[o++] = flags;
        out[o++] = period;
        count++;
    }
    out[0] = (uint8_t)PTW_SAVE_VERSION;
    out[1] = (uint8_t)count;
    return o;
}

int ptw_load(ptw_state_st *s, const uint8_t *buf, size_t len)
{
    const int count = s ? sv_check(buf, len) : -1;
    if (count < 0) {
        return -1;
    }
    int8_t want[PTW_MAX_WATCHES];
    uint8_t period[PTW_MAX_WATCHES];
    memset(want, -1, sizeof(want));
    memset(period, SV_LEAVE, sizeof(period));
    int applied = 0;
    size_t off = SV_HEAD;
    for (int i = 0; i < count; i++) {
        const uint8_t *id;
        size_t n;
        uint8_t flags, per;
        if (!sv_next(buf, len, &off, &id, &n, &flags, &per)) {
            return -1; /* cannot happen after sv_check */
        }
        const int w = sv_find(s, id, n);
        if (w < 0) {
            continue;
        }
        want[w] = (flags & SV_ARMED) ? 1 : 0;
        period[w] = (per == SV_LEAVE) ? (uint8_t)PTW_MAX_PERIOD : per;
        applied++;
    }
    sv_apply(s, want, period);
    return applied;
}

/* THE RING AS VERSION 2 SAVED IT: sixteen watches, by position. This list
 * is a record of what each position meant in that firmware and is never to
 * be edited to match a later ring - that is the whole fault it exists to
 * undo. */
#define SV_V2_WATCHES 16u
static const char *const k_v2_ring[SV_V2_WATCHES] = {
    "wifi.watch",   "wifi.twin",    "wifi.mirage",   "rf.rival",
    "net.roster",   "wifi.karma",   "wifi.harvest",  "wifi.ward",
    "wifi.census",  "ble.vigil",    "wifi.probe",    "wifi.squall",
    "mic.whisper",  "wifi.sentinel", "wifi.spectrum", "train.footprint",
};

int ptw_load_v2(ptw_state_st *s, unsigned n, uint16_t armed,
                const uint8_t *period, size_t n_period)
{
    /* An empty bitmap is not a choice: that firmware refused to disarm the
     * last watch, so it never wrote one. */
    if (!s || n != SV_V2_WATCHES || armed == 0u) {
        return -1;
    }
    int8_t want[PTW_MAX_WATCHES];
    uint8_t per[PTW_MAX_WATCHES];
    memset(want, -1, sizeof(want));
    memset(per, SV_LEAVE, sizeof(per));
    int applied = 0;
    for (unsigned i = 0; i < SV_V2_WATCHES; i++) {
        const int w = ptw_find(s, k_v2_ring[i]);
        if (w < 0) {
            continue;
        }
        want[w] = (armed & (1u << i)) ? 1 : 0;
        if (period && i < n_period && period[i] != SV_LEAVE) {
            per[w] = period[i];
        }
        applied++;
    }
    sv_apply(s, want, per);
    return applied;
}

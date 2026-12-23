/*
 * Pharos - what Vigil's lens used to decide for itself. See the header.
 *
 * Moved out of lenses/pharos_lens_vigil/lens_vigil.c, where none of it could
 * be built by a test. The words are the ones that were on the glass.
 */
#include "pharos_vigil_page.h"

#include <stdio.h>
#include <string.h>

/* ---- how loud --------------------------------------------------------- */

uint8_t pv_alert_of(pv_band_t band)
{
    return (band >= PV_BAND_FOLLOWING)  ? 3u
         : (band >= PV_BAND_PERSISTENT) ? 2u
         : (band >= PV_BAND_SEEN)       ? 1u
                                        : 0u;
}

/* ---- the stillness gate ----------------------------------------------
 *
 * Vigil infers that somebody travelled from Wi-Fi locale turnover, which is
 * a good signal and a fallible one in both directions: access points switch
 * off at night and the locale turns over while you sat still, and a car park
 * has no Wi-Fi to turn over at all.
 *
 * The accelerometer measures the same thing directly and fails in
 * completely different circumstances, which is the whole reason to have it.
 * So a FOLLOWING verdict needs corroboration: if the person holding this
 * has not actually gone anywhere, the conclusion is refused rather than
 * scored down. A tracker that has been beside you the whole time you sat at
 * one table has not followed you anywhere, however many neighbouring
 * routers rebooted. */
bool pv_hold_still(pv_verdict_t *v, bool travelled)
{
    if (!v || v->band < PV_BAND_FOLLOWING || travelled) {
        return false;
    }
    v->band = PV_BAND_PERSISTENT;
    /* The ceiling, not the score, because this is an observation-quality
     * limit of exactly the kind the rest of the project already models: we
     * cannot see far enough to say the stronger thing. */
    if (v->ceiling > PV_STILL_CEILING) {
        v->ceiling = PV_STILL_CEILING;
    }
    if (v->score > v->ceiling) {
        v->score = v->ceiling;
    }
    v->headline = "seen repeatedly, but you have not moved";
    return true;
}

/* ---- what the front page is told ------------------------------------- */

bool pv_tag_filed_following(const pv_verdict_t *v, const pv_tag_t *t, bool travelled)
{
    return v && t && v->band >= PV_BAND_FOLLOWING && pv_tag_is_follower(t) && travelled;
}

/* ---- "you moved lately" ---------------------------------------------- */

void pv_steps_reset(pv_steps_t *r, uint64_t now_us, uint32_t steps)
{
    if (!r) {
        return;
    }
    memset(r, 0, sizeof(*r));
    (void)pv_steps_note(r, now_us, steps); /* the first sample is the baseline */
}

uint32_t pv_steps_note(pv_steps_t *r, uint64_t now_us, uint32_t steps)
{
    if (!r) {
        return steps;
    }
    /* No two samples closer than a twenty-fourth of the window, so the ring
     * spans the half hour its name gives. It took every note, twenty seconds
     * apart, and was eight minutes long: sit down for ten and a tag beside
     * you could no longer be "followed" at all, while the row above said
     * the steps were the last thirty minutes'. */
    if (r->n == 0 || now_us < r->last_us || now_us - r->last_us >= PV_STEPS_EVERY_US) {
        r->steps[r->head] = steps;
        r->t_us[r->head] = now_us;
        r->head = (r->head + 1u) % PV_STEPS_SAMPLES;
        if (r->n < PV_STEPS_SAMPLES) {
            r->n++;
        }
        r->last_us = now_us;
    }
    /* The oldest sample that is still inside the half hour. */
    uint64_t best_t = 0;
    bool found = false;
    for (unsigned i = 0; i < r->n; i++) {
        if (now_us >= r->t_us[i] && now_us - r->t_us[i] <= PV_STEPS_WINDOW_US &&
            (!found || r->t_us[i] < best_t)) {
            best_t = r->t_us[i];
            r->mark = r->steps[i];
            found = true;
        }
    }
    return r->mark;
}

/* ---- a place, listened to for long enough ----------------------------- */

void pv_window_reset(pv_window_t *w)
{
    if (w) {
        memset(w, 0, sizeof(*w));
    }
}

void pv_window_hear(pv_window_t *w, const uint8_t bssid[6])
{
    if (!w || !bssid) {
        return;
    }
    /* One bit per access point, folded from the BSSID. Cheap, order
     * independent, and it keeps no addresses. */
    uint32_t h = 2166136261u;
    for (int i = 0; i < 6; i++) {
        h ^= bssid[i];
        h *= 16777619u;
    }
    w->sig[(h >> 5) % PV_SIG_WORDS] |= (1u << (h & 31u));
}

static unsigned channels_in(uint16_t mask)
{
    unsigned n = 0;
    for (; mask; mask &= (uint16_t)(mask - 1u)) {
        n++;
    }
    return n;
}

bool pv_window_step(pv_window_t *w, pv_state_t *s, uint32_t dt_ms, uint16_t visited,
                    uint64_t now_us)
{
    if (!w || !s) {
        return false;
    }
    if (channels_in(visited) >= (unsigned)PV_SWEEP_CHANNELS) {
        w->swept_ms += dt_ms;
    }
    w->ms += dt_ms;
    if (w->ms < PV_WINDOW_MS) {
        return false;
    }
    const uint16_t swept = (uint16_t)(((uint64_t)w->swept_ms * 1000u) / w->ms);
    /* An empty landscape is ignored by the engine; so is one gathered while
     * the receiver was camped. */
    pv_observe_locale_swept(s, w->sig, swept, now_us);
    pv_window_reset(w); /* a fresh picture */
    return true;
}

/* ---- the guided walk --------------------------------------------------- */

bool pv_check_tap(pv_check_t *c, uint64_t now_us, uint32_t steps)
{
    if (!c) {
        return false;
    }
    if (c->until_us) {
        c->until_us = 0;
        c->result = PV_CHECK_NONE;
        return false;
    }
    c->until_us = now_us + PV_CHECK_US;
    c->steps0 = steps;
    c->result = PV_CHECK_NONE;
    c->seen = 0;
    return true;
}

void pv_check_observe(pv_check_t *c, const pv_verdict_t *v, bool held, bool travelled)
{
    if (!c || !v) {
        return;
    }
    /* The answer comes from what the judgements SAW during the walk, not
     * from whatever the verdict holds at the instant the clock runs out.
     *
     * The walk is three minutes and FOLLOWING takes ten minutes of hearing a
     * tag (PV_FOLLOW_MIN_US). `brief` is the engine saying time is the only
     * thing missing, which on a deliberate walk is the answer asked for -
     * with the same proof that somebody moved as the gate asks of the band. */
    const bool walk_follow = v->band >= PV_BAND_FOLLOWING || (v->brief && travelled);
    if (c->until_us && !held && walk_follow && v->n_following > c->seen) {
        c->seen = v->n_following;
    }
}

bool pv_check_tick(pv_check_t *c, uint64_t now_us, uint32_t steps)
{
    if (!c) {
        return false;
    }
    bool ended = false;
    if (c->until_us && now_us >= c->until_us) {
        c->steps = steps > c->steps0 ? steps - c->steps0 : 0u;
        c->found = c->seen;
        /* What was seen comes first. It was counted only on judgements that
         * had already passed the engine's own proof of movement, and the
         * answer used to be "too still ... so I can tell what moves with
         * you" over a walk on which it had told. */
        c->result = c->found                          ? PV_CHECK_FOLLOWED
                    : (c->steps < PV_CHECK_MIN_STEPS) ? PV_CHECK_TOO_STILL
                                                      : PV_CHECK_NOTHING;
        c->until_us = 0;
        c->show_until_us = now_us + PV_CHECK_SHOW_US;
        ended = true;
    }
    if (c->result && now_us > c->show_until_us) {
        c->result = PV_CHECK_NONE;
    }
    return ended;
}

const char *pv_check_action(const pv_check_t *c)
{
    if (c && c->until_us) {
        return "STOP CHECK";
    }
    return (c && c->result) ? "CHECK AGAIN" : "CHECK ME";
}

bool pv_check_face(const pv_check_t *c, const pv_verdict_t *live, uint64_t now_us,
                   uint32_t steps, struct pharos_lens_display *o)
{
    if (!c || !live || !o) {
        return false;
    }
    /* THE CHECK MAY NEVER HIDE A LIVE ALARM. Its face is the answer to a
     * question the user asked; the ring and the alarm are the answer to the
     * question they did not have to ask. While the live verdict says
     * FOLLOWING, the live face wins - and the alert below is never quieter
     * than the live one, so the radio hold and the alarm still fire. */
    const unsigned alert_live = pv_alert_of(live->band);
    if (alert_live >= 3u) {
        return false;
    }
    if (c->until_us) {
        const uint32_t left =
            (uint32_t)((c->until_us > now_us ? c->until_us - now_us : 0u) / 1000000ull);
        snprintf(o->big, sizeof(o->big), "%u:%02u", (unsigned)(left / 60u),
                 (unsigned)(left % 60u));
        snprintf(o->band, sizeof(o->band), "WALK WITH ME");
        /* The clock first: with the button in its row the face shows two
         * lines, and the countdown is what somebody walking glances for. */
        snprintf(o->advice, sizeof(o->advice),
                 "%u:%02u left, %u steps. Walk as you normally would; "
                 "I'm watching what moves with you.",
                 (unsigned)(left / 60u), (unsigned)(left % 60u),
                 (unsigned)(steps > c->steps0 ? steps - c->steps0 : 0u));
        o->has_score = false;
        o->has_alert = true;
        o->alert = (uint8_t)alert_live;
        return true;
    }
    switch (c->result) {
    case PV_CHECK_NOTHING:
        snprintf(o->band, sizeof(o->band), "NOT FOLLOWED");
        snprintf(o->advice, sizeof(o->advice),
                 "Nothing moved with you over %u steps. A longer walk is a "
                 "stronger test.", (unsigned)c->steps);
        o->has_alert = true;
        o->alert = 0;
        break;
    case PV_CHECK_FOLLOWED:
        snprintf(o->band, sizeof(o->band), "FOLLOWED?");
        snprintf(o->advice, sizeof(o->advice),
                 "%u tracker%s moved with you. Check bags, pockets, coat and car.",
                 (unsigned)c->found, c->found == 1u ? "" : "s");
        o->has_alert = true;
        o->alert = 3;
        break;
    case PV_CHECK_TOO_STILL:
        snprintf(o->band, sizeof(o->band), "TOO STILL");
        snprintf(o->advice, sizeof(o->advice),
                 "Only %u steps. Walk at least %u so I can tell what moves "
                 "with you.", (unsigned)c->steps, PV_CHECK_MIN_STEPS);
        o->has_alert = true;
        o->alert = 1;
        break;
    default:
        return false;
    }
    if (o->alert < alert_live) {
        o->alert = (uint8_t)alert_live;
    }
    o->big[0] = '\0';
    o->has_score = false;
    return true;
}

/* ---- the page ------------------------------------------------------------ */

void pv_face(const pv_verdict_t *v, struct pharos_lens_display *o)
{
    if (!v || !o) {
        return;
    }
    snprintf(o->big, sizeof(o->big), "%u", v->score);
    snprintf(o->band, sizeof(o->band), "%s", pv_band_name(v->band));
    snprintf(o->detail, sizeof(o->detail), "%u tag%s  %u following  %u place%s", v->n_tags,
             pharos_plural((unsigned)v->n_tags), v->n_following, v->n_locales,
             pharos_plural((unsigned)v->n_locales));
    snprintf(o->advice, sizeof(o->advice), "%s", v->headline ? v->headline : "");
    o->score = v->score;
    o->ceiling = v->ceiling;
    o->has_score = true;
    /* The ring gets the distinction the engine draws, between something
     * being present and something MOVING WITH YOU, and not a score of 24
     * read as a finding. */
    o->has_alert = true;
    o->alert = pv_alert_of(v->band);
}

pv_row_kind_t pv_page_row(const pv_page_t *p, unsigned index, struct pharos_lens_row *out,
                          unsigned *tag)
{
    if (!p || !out) {
        return PV_ROW_END;
    }
    /* Motion first: it is the thing that decides whether anything below it
     * can be called following. Showing the verdict without showing this
     * would leave somebody unable to tell a quiet room from a refused
     * conclusion. */
    if (index == 0) {
        snprintf(out->left, sizeof(out->left), "you are");
        if (!p->motion_present) {
            snprintf(out->right, sizeof(out->right), "unknown");
            out->tone = PHAROS_TONE_DIM;
        } else {
            snprintf(out->right, sizeof(out->right), "%.11s", pm_state_name(p->motion));
            out->tone = (p->motion == PM_STILL) ? PHAROS_TONE_WARN : PHAROS_TONE_GOOD;
        }
        return PV_ROW_FILLED;
    }
    if (index == 1) {
        snprintf(out->left, sizeof(out->left), "steps, last 30 min"); /* the rolling baseline */
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)p->steps_since);
        out->tone = p->held ? PHAROS_TONE_WARN : PHAROS_TONE_DIM;
        return PV_ROW_FILLED;
    }
    if (index == 2 && p->held) {
        /* Say the refusal out loud. A capped verdict that does not explain
         * itself is indistinguishable from a broken one. */
        snprintf(out->left, sizeof(out->left), "held back: you have not");
        snprintf(out->right, sizeof(out->right), "moved");
        out->tone = PHAROS_TONE_WARN;
        return PV_ROW_FILLED;
    }
    index -= p->held ? 3u : 2u;
    const pv_verdict_t *v = p->v;
    if (!v) {
        return PV_ROW_END;
    }
    /* Four summary rows, then EVERY DEVICE, named.
     *
     * The summary answers "should I care"; the list answers "what do I look
     * for". A verdict saying something is following you that cannot say
     * which device is a fright with no remedy - you cannot search a bag for
     * a score. */
    switch (index) {
    case 0:
        snprintf(out->left, sizeof(out->left), "trackers seen");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v->n_tags);
        out->tone = PHAROS_TONE_NEUTRAL;
        return PV_ROW_FILLED;
    case 1:
        snprintf(out->left, sizeof(out->left), "following you");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v->n_following);
        out->tone = v->n_following ? PHAROS_TONE_BAD : PHAROS_TONE_GOOD;
        return PV_ROW_FILLED;
    case 2:
        snprintf(out->left, sizeof(out->left), "places visited");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v->n_locales);
        /* Following means nothing until you have MOVED, so the number that
         * makes the verdict meaningful sits next to it. */
        out->tone = (v->n_locales < 2) ? PHAROS_TONE_WARN : PHAROS_TONE_DIM;
        return PV_ROW_FILLED;
    case 3:
        /* Said out loud on the page, because a quiet screen here is the most
         * dangerous thing this device can show. See PV_BREDR_BLIND. */
        snprintf(out->left, sizeof(out->left), "classic BT");
        snprintf(out->right, sizeof(out->right), "deaf");
        out->tone = PHAROS_TONE_LIMIT;
        return PV_ROW_FILLED;
    default:
        break;
    }
    index -= 4u;
    /* Tags heard in more than one place that say their owner is beside
     * them. They are in the list with their places and are not counted
     * above as following; this is the line that says why. */
    if (v->n_owner_near) {
        if (index == 0) {
            snprintf(out->left, sizeof(out->left), "with their owner");
            snprintf(out->right, sizeof(out->right), "%u", (unsigned)v->n_owner_near);
            out->tone = PHAROS_TONE_DIM;
            return PV_ROW_FILLED;
        }
        index--;
    }
    /* Worth knowing, and not a tracker: a Flipper or a bare serial bridge
     * heard in the last couple of minutes. A line each, while it is about;
     * they are not in the list below and are never counted or filed as
     * tags. */
    if (v->notes & PV_NOTE_FLIPPER) {
        if (index == 0) {
            snprintf(out->left, sizeof(out->left), "%s", pv_kind_name(PV_KIND_FLIPPER));
            snprintf(out->right, sizeof(out->right), "in range");
            out->thing = true; /* a device, not a label and its value */
            out->tone = PHAROS_TONE_WARN;
            return PV_ROW_FILLED;
        }
        index--;
    }
    if (v->notes & PV_NOTE_SERIAL) {
        if (index == 0) {
            snprintf(out->left, sizeof(out->left), "%s", pv_kind_name(PV_KIND_SERIAL));
            snprintf(out->right, sizeof(out->right), "in range");
            out->thing = true;
            out->tone = PHAROS_TONE_WARN;
            return PV_ROW_FILLED;
        }
        index--;
    }
    /* The devices themselves, worst first: the caller's to fetch. */
    if (tag) {
        *tag = index;
    }
    return PV_ROW_TAG;
}

void pv_tag_row(const pv_tag_t *t, uint32_t minutes, uint64_t now_us,
                struct pharos_lens_row *out)
{
    if (!t || !out) {
        return;
    }
    /* 16, not 13. pharos_lens_row.left holds 25 characters and the address
     * suffix costs 9, so sixteen were always available - the 13 was picked
     * by hand and cut "BLE serial bridge" and "Find My (separated)" for no
     * reason. The kinds that still do not fit at 16 were shortened instead,
     * because a tracker's name mangled on an anti-stalking screen can read
     * as a different device class entirely. */
    snprintf(out->left, sizeof(out->left), "%.16s %02x:%02x:%02x", pv_kind_name(t->kind),
             t->addr[3], t->addr[4], t->addr[5]);
    out->thing = true; /* read for which device it is */
    if (pv_tag_lapsed(t, now_us)) {
        /* Still listed, with nothing said about now: see PV_TAG_LAPSE_US. */
        snprintf(out->right, sizeof(out->right), "gone");
        out->tone = PHAROS_TONE_DIM;
    } else if (t->n_locales >= 2) {
        /* The one fact that turns a neighbour into a follower - unless the
         * tag says its owner is beside it, which is the operator's own keys
         * or a companion's. Its places are still shown; the colour is kept
         * for the tags that count. */
        snprintf(out->right, sizeof(out->right), "%up %um", (unsigned)t->n_locales,
                 (unsigned)minutes);
        out->tone = pv_tag_is_follower(t) ? PHAROS_TONE_BAD : PHAROS_TONE_NEUTRAL;
    } else {
        snprintf(out->right, sizeof(out->right), "%u min", (unsigned)minutes);
        out->tone = PHAROS_TONE_NEUTRAL;
    }
}

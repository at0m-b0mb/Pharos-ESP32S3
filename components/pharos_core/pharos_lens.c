#include "pharos_lens.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#ifndef PHAROS_MAX_LENSES
#define PHAROS_MAX_LENSES 32
#endif

static const pharos_lens_t *s_lenses[PHAROS_MAX_LENSES];
static unsigned s_count;
static const pharos_lens_t *s_active;
static bool s_started;

void pharos_lens_register(const pharos_lens_t *lens)
{
    if (!lens || !lens->id || s_count >= PHAROS_MAX_LENSES) {
        return;
    }
    /* Duplicate ids would make log lines ambiguous; first registration wins. */
    for (unsigned i = 0; i < s_count; i++) {
        if (strcmp(s_lenses[i]->id, lens->id) == 0) {
            return;
        }
    }
    s_lenses[s_count++] = lens;
}

unsigned pharos_lens_count(void)
{
    return s_count;
}

const pharos_lens_t *pharos_lens_at(unsigned index)
{
    return (index < s_count) ? s_lenses[index] : NULL;
}

const pharos_lens_t *pharos_lens_find(const char *id)
{
    if (!id) {
        return NULL;
    }
    for (unsigned i = 0; i < s_count; i++) {
        if (strcmp(s_lenses[i]->id, id) == 0) {
            return s_lenses[i];
        }
    }
    return NULL;
}

void pharos_lens_deactivate(void)
{
    if (!s_active) {
        return;
    }
    if (s_started && s_active->on_stop) {
        s_active->on_stop();
    }
    s_started = false;
    if (s_active->on_unmount) {
        s_active->on_unmount();
    }
    s_active = NULL;
}

bool pharos_lens_activate(const char *id)
{
    const pharos_lens_t *next = pharos_lens_find(id);
    if (!next) {
        return false;
    }

    pharos_lens_deactivate();

    if (next->on_mount && !next->on_mount()) {
        return false;
    }
    s_active = next;

    if (next->on_start && !next->on_start()) {
        /* Mounted but could not start - unwind so the radio is definitely
         * released and the dial does not show a half-live lens. */
        pharos_lens_deactivate();
        return false;
    }
    s_started = true;
    return true;
}

const pharos_lens_t *pharos_lens_active(void)
{
    return s_active;
}

pharos_caps_t pharos_lens_active_caps(void)
{
    return s_active ? s_active->caps : PHAROS_CAP_NONE;
}

/* ---- listeners ------------------------------------------------------- */

static const pharos_lens_t *s_listen[PHAROS_LISTEN_MAX];
static unsigned s_listen_n;
/* Armed-once memory, kept apart from the listening table: a lens that is
 * switched off and on again must not be armed (and its engine reset) twice. */
static const pharos_lens_t *s_armed[PHAROS_LISTEN_MAX];
static unsigned s_armed_n;

bool pharos_lens_is_listening(const pharos_lens_t *l)
{
    for (unsigned i = 0; i < s_listen_n; i++) {
        if (s_listen[i] == l) {
            return true;
        }
    }
    return false;
}

bool pharos_lens_listen(const pharos_lens_t *l, bool on)
{
    if (!l) {
        return false;
    }
    if (!on) {
        for (unsigned i = 0; i < s_listen_n; i++) {
            if (s_listen[i] == l) {
                s_listen[i] = s_listen[--s_listen_n];
                s_listen[s_listen_n] = NULL;
                break;
            }
        }
        return true;
    }
    if (!l->wants || !l->on_event) {
        return false;
    }
    if (pharos_lens_is_listening(l)) {
        return true;
    }
    if (s_listen_n >= PHAROS_LISTEN_MAX) {
        return false;
    }
    bool armed = false;
    for (unsigned i = 0; i < s_armed_n; i++) {
        if (s_armed[i] == l) {
            armed = true;
            break;
        }
    }
    if (!armed) {
        if (s_armed_n >= PHAROS_LISTEN_MAX || (l->on_arm && !l->on_arm())) {
            return false;
        }
        s_armed[s_armed_n++] = l;
    }
    s_listen[s_listen_n++] = l;
    return true;
}

unsigned pharos_lens_listeners(const pharos_lens_t **out, unsigned max)
{
    unsigned n = 0;
    for (unsigned i = 0; i < s_listen_n && n < max; i++) {
        if (out) {
            out[n] = s_listen[i];
        }
        n++;
    }
    return n;
}

void pharos_lens_reset_for_test(void)
{
    pharos_lens_deactivate();
    s_count = 0;
    s_listen_n = 0;
    s_armed_n = 0;
}

static uint8_t s_channel_hint;

void pharos_lens_hint_channel(uint8_t channel)
{
    s_channel_hint = channel;
}

uint8_t pharos_lens_take_channel_hint(void)
{
    const uint8_t h = s_channel_hint;
    s_channel_hint = 0;
    return h;
}

void pharos_lens_radio_down(struct pharos_lens_display *o)
{
    if (!o) {
        return;
    }
    snprintf(o->big, sizeof(o->big), "--");
    snprintf(o->band, sizeof(o->band), "RADIO DOWN");
    snprintf(o->detail, sizeof(o->detail), "the receiver would not restart");
    snprintf(o->advice, sizeof(o->advice),
             "I am not hearing anything, so nothing here is a reading. Hold "
             "to go home, then open this again.");
    snprintf(o->why, sizeof(o->why), "not listening");
    o->has_score = false;
    o->score = 0;
    o->hostile_us = 0;
    o->hold = false;
    o->deaf = true;
    /* The colour of the face: something to notice. What the ring makes of
     * it is decided by `deaf`, not by this. */
    o->has_alert = true;
    o->alert = 2;
}

/* Pharos - the fan-out: every armed detector hears every frame
 *
 * The receiver hears a frame once. Until this existed it was handed to one
 * lens - whichever held the radio - and thrown away by all the others, so an
 * event shorter than a detector's absence from the rotation did not exist for
 * that detector. The fan-out delivers each event to the active lens exactly
 * as before, and then to every LISTENING lens whose `wants` mask names the
 * event's class.
 *
 * It runs in the analytics pump, on the one task that calls on_event, so
 * engines keep a single writer and nothing here needs a lock of its own. It
 * allocates nothing and touches no radio. Pure C; test/host/test_fan.c.
 */
#ifndef PHAROS_FAN_H
#define PHAROS_FAN_H

#include <stdint.h>

#include "pharos_event.h"
#include "pharos_lens.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t events;    /* events delivered to the active lens          */
    uint32_t overheard; /* extra deliveries to lenses not holding radio */
} pharos_fan_stats_t;

/* The PHAROS_WANT_* class of an event; 0 for a kind nobody overhears. */
uint16_t pharos_fan_class(const pharos_event_t *ev);

/* Deliver to `active` (may be NULL), then to each listener other than
 * `active` that wants this class. `st` may be NULL. */
void pharos_fan_deliver(const pharos_event_t *ev, const pharos_lens_t *active,
                        pharos_fan_stats_t *st);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_FAN_H */

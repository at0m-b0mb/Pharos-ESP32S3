/* Pharos - the fan-out. See pharos_fan.h for why. */
#include "pharos_fan.h"

uint16_t pharos_fan_class(const pharos_event_t *ev)
{
    if (!ev) {
        return 0;
    }
    switch (ev->type) {
    case PHAROS_EV_BLE_ADV:
        return PHAROS_WANT_BLE;
    case PHAROS_EV_DWELL:
        return PHAROS_WANT_DWELL;
    case PHAROS_EV_WPS:
        return PHAROS_WANT_WPS;
    case PHAROS_EV_DOT11:
        break;
    default:
        return 0;
    }
    const pharos_ev_dot11_t *d = &ev->u.dot11;
    if (d->type == PHAROS_FT_CTRL) {
        return PHAROS_WANT_CTRL;
    }
    if (d->type == PHAROS_FT_DATA) {
        /* A handshake message is a data frame AND the one a harvest watch
         * is waiting for; it carries both bits so either wish matches. */
        return (uint16_t)(PHAROS_WANT_DATA | (d->eapol ? PHAROS_WANT_EAPOL : 0u));
    }
    if (d->type != PHAROS_FT_MGMT) {
        return 0;
    }
    switch (d->subtype) {
    case PHAROS_ST_BEACON:
    case PHAROS_ST_PROBE_RESP:
        return PHAROS_WANT_BEACON;
    case PHAROS_ST_PROBE_REQ:
        return PHAROS_WANT_PROBE;
    case PHAROS_ST_AUTH:
    case PHAROS_ST_ASSOC_REQ:
    case PHAROS_ST_ASSOC_RESP:
    case PHAROS_ST_REASSOC_REQ:
    case 0x03: /* reassociation response */
        return PHAROS_WANT_JOIN;
    case PHAROS_ST_DEAUTH:
    case PHAROS_ST_DISASSOC:
        return PHAROS_WANT_DISC;
    default:
        return PHAROS_WANT_MGMT;
    }
}

void pharos_fan_deliver(const pharos_event_t *ev, const pharos_lens_t *active,
                        pharos_fan_stats_t *st)
{
    if (!ev) {
        return;
    }
    if (active && active->on_event) {
        active->on_event(ev);
        if (st) {
            st->events++;
        }
    }
    const uint16_t cls = pharos_fan_class(ev);
    if (!cls) {
        return;
    }
    const pharos_lens_t *l[PHAROS_LISTEN_MAX];
    const unsigned n = pharos_lens_listeners(l, PHAROS_LISTEN_MAX);
    for (unsigned i = 0; i < n; i++) {
        /* The active lens already had it: exactly one delivery each. */
        if (l[i] == active || !(l[i]->wants & cls) || !l[i]->on_event) {
            continue;
        }
        /* TWO LENSES, ONE HANDLER, ONE TABLE. Census and Twin are two faces
         * of the same table and share an on_event; with Twin listening and
         * Census holding the radio, every beacon would be counted twice.
         * The handler has already heard this event - once is the rule. */
        if (active && active->on_event == l[i]->on_event) {
            continue;
        }
        l[i]->on_event(ev);
        if (st) {
            st->overheard++;
        }
    }
}

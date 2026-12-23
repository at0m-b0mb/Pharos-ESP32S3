/*
 * pharos_frame - one received 802.11 frame, read into an event.
 *
 * Pure C. This is the first code to touch bytes a stranger chose, and it
 * used to be the body of the radio's promiscuous callback, in a file that
 * only builds for the board: four hundred lines that no test could run,
 * holding every lesson the air had taught (a checksum read as an element,
 * a runt beacon walked 64 KB past its buffer, a deauth's reason code taken
 * for a make and model).
 *
 * The callback now hands the bytes here and keeps what is the radio's own:
 * the counters, the level and channel the driver reported, and the queue.
 * Everything a detector will ever know about a frame's body is read into
 * the event by pfr_read(), because the bytes are gone when the callback
 * returns.
 *
 * What this does not do: it never transmits, it keeps nothing between
 * frames except through the two things in pfr_ctx_t, and it does not know
 * the time, the channel or the signal level - those are given or left for
 * the caller.
 */
#ifndef PHAROS_FRAME_H
#define PHAROS_FRAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pharos_air.h"
#include "pharos_event.h"
#include "pharos_wps.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    /* Too short to hold a frame check sequence and a header. Nothing was
     * heard that can be described. */
    PFR_NOTHING = 0,
    /* A data frame nobody holding the radio asked for, and not one of the
     * few that are kept (see pfr_ctx_t::talk). It was a frame: the receiver
     * is delivering. */
    PFR_THINNED,
    /* out->ev is an event. */
    PFR_READ,
} pfr_result_t;

/* The two things that outlive a frame. Either may be NULL. */
typedef struct {
    /* Not NULL: data frames are thinned. Every handshake message is kept,
     * and one frame per pair of radios every PAIR_TALK_MS to say that the
     * pair is talking at all; the rest are PFR_THINNED. NULL: every data
     * frame is read. Management frames are never thinned. */
    pair_talk_t *talk;
    /* Not NULL: an access point's make and model are announced once, from
     * the first beacon or probe response that carries them (see
     * pwps_seen_t). NULL: they are never announced. */
    pwps_seen_t *wps_seen;
} pfr_ctx_t;

typedef struct {
    /* PHAROS_EV_DOT11, stamped t_us. rssi and channel are left at zero:
     * they are the radio's to say, not the frame's. */
    pharos_event_t ev;
    /* The same access point's make and model, when has_wps: to be queued as
     * a PHAROS_EV_WPS of the same instant BEFORE ev, as it always was. Not
     * written otherwise. The payload and not a second whole event, because
     * this structure lives on the Wi-Fi task's stack for every frame and
     * the plate is read once per access point. */
    pharos_ev_wps_t wps;
    bool has_wps;
    /* A beacon long enough to hold its beacon interval, and the interval as
     * sent, in time units. Not range-checked: what a sane interval is, is
     * the caller's rule. */
    bool has_beacon_tu;
    uint16_t beacon_tu;
} pfr_frame_t;

/* Read one frame.
 *
 * `frame` is what the driver handed over and `sig_len` its length as the
 * driver counts it, which INCLUDES the four-byte frame check sequence: those
 * four bytes are dropped here and are never read as part of the frame.
 * `t_us` is the receiver's own clock.
 *
 * Reads at most sig_len bytes. Writes only *out (and *ctx->talk and
 * *ctx->wps_seen). A NULL frame or out is PFR_NOTHING; a NULL ctx is a
 * context with neither. */
pfr_result_t pfr_read(const pfr_ctx_t *ctx, const uint8_t *frame, size_t sig_len,
                      uint64_t t_us, pfr_frame_t *out);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_FRAME_H */

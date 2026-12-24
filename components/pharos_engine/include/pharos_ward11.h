/* Pharos - single-frame 802.11 anomaly detection.
 *
 * Pure C. No ESP-IDF, no allocation, no floating point.
 *
 * Every check here is designed to work from ONE frame, which is what a hopping
 * receiver hears on most channel visits. Rate-based detections live in
 * pharos_watch and pharos_squall; this engine looks for things that are wrong
 * the instant they arrive.
 *
 * ---------------------------------------------------------------------------
 * WHAT IT LOOKS FOR
 *
 *   CSA_SPOOF       A Channel Switch Announcement tells every client on a
 *                   channel to move. In a beacon it is information element 37;
 *                   as a standalone frame it is an Action frame (category 0,
 *                   action 4). A spoofed CSA from a non-AP source, or one
 *                   directing clients to channel 0 or a channel outside the
 *                   regulatory domain, is forged. A CSA from a source that has
 *                   never beaconed is suspicious. This is a single-frame
 *                   contradiction: one frame is enough to say it is wrong.
 *
 *   MALFORMED_IE    An information element that claims a length the frame
 *                   cannot hold. A real access point's driver builds these
 *                   from structs with length checked at compile time; a hand-
 *                   built injection frame has no such guard. A single
 *                   malformed element is evidence of injection.
 *
 *   AUTH_FLOOD      A burst of authentication frames from many distinct
 *                   sources to one AP inside a short window. Each frame alone
 *                   is ordinary; the shape of many at once is not. This one
 *                   counts, so it needs a small window, but it fires within
 *                   one turn.
 *
 *   SAE_COMMIT      A SAE (WPA3) commit frame is an authentication frame with
 *                   algorithm 3 and sequence 1. Many of them to one AP is a
 *                   brute-force attempt. Like auth flood, fires within one
 *                   turn.
 *
 *   DOWNGRADE       A known AP that previously advertised a strong security
 *                   posture (RSN with MFP, SAE, etc.) is now seen beaconing
 *                   with weaker security. The engine ratchets the high-water
 *                   mark: once WPA3 is seen, a beacon without SAE is a
 *                   downgrade. One frame is enough — the contradiction is
 *                   between the same BSSID then and now.
 */
#ifndef PHAROS_WARD11_H
#define PHAROS_WARD11_H

#include <stdbool.h>
#include <stdint.h>

#include "pharos_event.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PW11_MAX_AP        32
#define PW11_MAX_AUTH_SRCS 32
#define PW11_AUTH_WINDOW_S  5

/* WHAT IS NO LONGER NEWS IS NOT SAID.
 *
 * Bad channel switches, malformed frames and downgrades were counted from
 * the moment a network was adopted and never came down: one corrupted frame
 * was thirty points for as long as the guard stood. Each count now belongs
 * to a run that ends this many seconds after its last frame; the next one
 * after that is the first of a new count.
 *
 * A downgrade is a condition and not an event, and this suits it: it is
 * said for as long as weaker beacons keep arriving, and stops a minute
 * after they do. An owner who really did lower their own network's security
 * releases the guard and adopts it again. */
#define PW11_FORGET_S      60

/* Evidence families. */
#define PW11_FAM_CSA       (1u << 0)
#define PW11_FAM_MALFORMED (1u << 1)
#define PW11_FAM_AUTH      (1u << 2)
#define PW11_FAM_SAE       (1u << 3)
#define PW11_FAM_DOWNGRADE (1u << 4)

/* CSA anomaly reasons. */
#define PW11_CSA_NON_AP     (1u << 0) /* sender never beaconed */
#define PW11_CSA_BAD_CHAN   (1u << 1) /* channel 0 or out of regulatory range */
#define PW11_CSA_ACTION     (1u << 2) /* arrived as an Action frame */
#define PW11_CSA_UNPROTECTED (1u << 3) /* unprotected on an MFP-required net */

typedef enum {
    PW11_BAND_QUIET = 0,     /*  0-19  nothing anomalous */
    PW11_BAND_NOTED,         /* 20-39  an oddity, not a case */
    PW11_BAND_SUSPICIOUS,    /* 40-69  looks wrong */
    PW11_BAND_ATTACK_LIKELY, /* 70-100 single-frame proof of forgery */
} pw11_band_t;

#define PW11_CEILING_MAX            96
#define PW11_CEILING_HARD_EVIDENCE  88
#define PW11_CAP_ONE_FAMILY         45
#define PW11_CAP_TWO_FAMILIES       66

typedef struct {
    uint8_t score;
    uint8_t raw_score;
    uint8_t ceiling;
    uint8_t families;    /* PW11_FAM_* bitmask */
    uint8_t csa_flags;   /* PW11_CSA_* bitmask */
    pw11_band_t band;

    uint8_t c_csa;
    uint8_t c_malformed;
    uint8_t c_auth;
    uint8_t c_sae;
    uint8_t c_downgrade;

    uint16_t csa_count;
    uint16_t malformed_count;
    uint16_t auth_burst;      /* distinct sources in the window */
    uint16_t sae_commits;     /* SAE commit frames in the window */
    uint16_t downgrade_count;

    uint8_t csa_target_chan;  /* what channel the CSA is directing to */
    uint8_t csa_src[6];      /* source of the anomalous CSA */
    uint8_t auth_target[6];  /* AP being auth-flooded */
    uint8_t downgrade_src[6]; /* BSSID that was downgraded */
    uint64_t last_anomaly_us;
} pw11_verdict_t;

/* A known AP, learned from beacons. */
typedef struct {
    uint8_t bssid[6];
    uint8_t channel;
    uint8_t rsn_flags;
    uint8_t rsn_high;      /* ratcheted high-water mark of rsn_flags */
    uint16_t beacons;
    uint16_t downgrades;   /* beacons weaker than rsn_high */
    uint64_t last_beacon_us;
    bool in_use;
} pw11_ap_t;

/* Auth flood source tracking. */
typedef struct {
    uint8_t addr[6];
    uint32_t sec;
    bool in_use;
    bool sae;      /* sent a WPA3 commit in this window */
} pw11_auth_src_t;

/* Per-second auth counts for the window. */
typedef struct {
    uint32_t sec;
    uint16_t auths;            /* to the network, WPA3 commits left out   */
    uint16_t sae_commits;      /* WPA3 commits to the network             */
    uint16_t distinct_sources; /* senders of the first, new to the window */
    uint16_t sae_sources;      /* senders of the second                   */
} pw11_auth_slot_t;

typedef struct {
    pw11_ap_t aps[PW11_MAX_AP];
    pw11_auth_src_t auth_srcs[PW11_MAX_AUTH_SRCS];
    pw11_auth_slot_t auth_slots[PW11_AUTH_WINDOW_S];

    uint16_t csa_total;
    uint16_t csa_bad;
    uint16_t malformed_total;
    uint16_t auth_total;
    uint16_t sae_total;
    uint16_t downgrade_total;
    uint8_t  downgrade_bssid[6];
    uint64_t csa_bad_us;    /* when each count last grew: PW11_FORGET_S */
    uint64_t malformed_us;
    uint64_t downgrade_us;

    uint64_t first_us;
    uint64_t last_us;
    uint64_t last_anomaly_us;
} pw11_engine_t;

/* ---- API ------------------------------------------------------------ */

void pw11_reset(pw11_engine_t *e);

/* Feed one 802.11 management frame summary. */
void pw11_observe(pw11_engine_t *e, const pharos_ev_dot11_t *f, uint64_t t_us);

/* Grade the recent observations. */
void pw11_evaluate(const pw11_engine_t *e, uint64_t now_us,
                   uint16_t dwell_permil, pw11_verdict_t *out);

uint8_t pw11_ceiling(uint16_t dwell_permil);

const char *pw11_band_name(pw11_band_t band);
const char *pw11_band_hint(pw11_band_t band);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_WARD11_H */

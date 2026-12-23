/* Pharos - tampering with a network, for every network in range.
 *
 * Five things that can be told from one frame or a few, which is what a
 * receiver that keeps changing channel gets to hear:
 *
 *   SWITCH     a channel-switch announcement that the network could not
 *              have sent: an impossible channel, a sender that is not the
 *              access point, or in the clear on a network that protects
 *              its management frames
 *   BROKEN     a frame whose element chain is malformed, in the name of a
 *              network whose frames of that kind are otherwise well formed
 *   FLOOD      many senders, or very many frames, starting a sign-in
 *   GUESS      WPA3 sign-in commits beyond what joining needs
 *   DOWNGRADE  beacons offering less security in between beacons offering
 *              more: two radios speaking for one network
 *
 * WHY THIS IS NOT pharos_ward11 FED EVERYTHING.
 *
 * Ward's engine hears ONE network, the one its owner chose, and it may
 * assume that: its counts are single totals, an announcement from an
 * address it has not heard beaconing is wrong, and a beacon weaker than the
 * strongest it has seen is a downgrade for as long as it keeps arriving.
 *
 * Fed a street, the same rules accuse the street. Measured on that engine
 * before this file was written:
 *   - four networks with five people joining each were one flood of twenty;
 *   - a network first heard in the middle of an honest channel change was
 *     "a sender that never beaconed";
 *   - an owner who changed a network from WPA3 to WPA2 was a downgrade
 *     attack for as long as the network stayed on the air;
 *   - a cheap device whose every beacon has the same flaw was SUSPICIOUS
 *     for ever.
 *
 * So this engine keeps a row for each network and judges each by itself,
 * and its rules ask for the thing that only an attack produces:
 *   - a network is KNOWN once it has been heard beaconing three times, and
 *     nothing is claimed about one that is not (it is counted as unjudged);
 *   - a switch announcement in a beacon is judged only on its channel: a
 *     forger who can write the beacon writes it in the network's own name,
 *     and "first heard while moving" is ordinary;
 *   - BROKEN wants the same kind of frame, from the same network, to have
 *     been well formed three times: a flaw a device has always had is its
 *     maker's, and is said without being scored;
 *   - DOWNGRADE wants weaker and stronger beacons within five seconds of
 *     each other, which is two transmitters. One change of mind is noted
 *     once and then forgotten.
 *
 * What it cannot see is in docs/DETECTIONS.md: a forger who writes a
 * correct announcement in the network's own name on a network without
 * protected frames, and anything about a network it has no row for.
 *
 * Pure C, no ESP-IDF, host-tested. Receive only. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "pharos_event.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PTM_MAX_NETS      48 /* networks with a row                          */
#define PTM_NET_SENDERS   16 /* senders remembered for each, over the window */
#define PTM_WINDOW_S       5 /* sign-ins are counted over this long          */
#define PTM_FORGET_S      60 /* a count ends this long after its last frame  */
#define PTM_BOTH_S         5 /* weaker and stronger this close: two radios   */
#define PTM_KNOWN_BEACONS  3 /* heard beaconing this often: a known network  */
#define PTM_SOUND_FRAMES   3 /* well-formed frames of a kind before one that
                              * is not counts                                */
#define PTM_STALE_S      120 /* unheard this long, a row may be given away   */

#define PTM_FAM_SWITCH    (1u << 0)
#define PTM_FAM_BROKEN    (1u << 1)
#define PTM_FAM_FLOOD     (1u << 2)
#define PTM_FAM_GUESS     (1u << 3)
#define PTM_FAM_DOWNGRADE (1u << 4)

/* Why a switch announcement was counted. */
#define PTM_SW_NOT_THE_AP  (1u << 0) /* sent by an address that is not it   */
#define PTM_SW_NO_SUCH_CH  (1u << 1) /* channel 0, or past 233              */
#define PTM_SW_IN_CLEAR    (1u << 2) /* unprotected where frames must be    */

/* Things said and not scored. */
#define PTM_NOTE_UNJUDGED  (1u << 0) /* heard about networks not yet known  */
#define PTM_NOTE_ALWAYS    (1u << 1) /* a network whose frames were never
                                      * well formed: its maker's flaw       */
#define PTM_NOTE_CROWDED   (1u << 2) /* more networks here than rows        */

typedef enum {
    PTM_BAND_QUIET = 0,
    PTM_BAND_NOTED,
    PTM_BAND_SUSPICIOUS,
    PTM_BAND_ATTACK_LIKELY,
} ptm_band_t;

#define PTM_CEILING_MAX      96
#define PTM_CEILING_CAMPED   88
#define PTM_CEILING_PASSING  60
#define PTM_CAP_ONE_FAMILY   45
#define PTM_CAP_TWO_FAMILIES 66

typedef struct {
    uint32_t sec;      /* which second this is, never 0 once used */
    uint16_t starts;   /* sign-in frames to the network, commits left out */
    uint16_t commits;  /* WPA3 commits to the network                     */
    uint16_t senders;  /* senders of the first, new to the window         */
    uint16_t guessers; /* senders of the second                           */
} ptm_slot_t;

typedef struct {
    uint8_t addr[6];
    uint32_t sec;
    bool in_use;
    bool committed;
} ptm_sender_t;

typedef struct {
    uint8_t bssid[6];
    char ssid[33];
    uint8_t ssid_len;
    uint8_t channel;
    uint8_t rsn_high;    /* every strength bit any of its beacons carried */
    bool in_use;
    bool infra;          /* every beacon so far was sent from the BSSID   */
    bool always_broken;  /* a broken frame before any sound one of its kind */
    uint16_t beacons;
    uint8_t sound[3];    /* well-formed frames: beacon, probe response, other */
    uint64_t last_us;    /* last beacon                                    */
    uint64_t strong_us;  /* last beacon carrying all of rsn_high           */
    uint64_t weak_us;    /* last beacon missing some of it                 */

    uint16_t sw_bad;
    uint8_t sw_flags;
    uint8_t sw_channel;
    uint64_t sw_us;
    uint16_t broken;
    uint64_t broken_us;
    uint16_t down;
    uint64_t down_us;
    uint64_t anomaly_us;

    ptm_slot_t slot[PTM_WINDOW_S];
    ptm_sender_t snd[PTM_NET_SENDERS];
} ptm_net_t;

typedef struct {
    ptm_net_t nets[PTM_MAX_NETS];
    uint32_t unjudged;   /* frames about networks with no row, or not known */
    uint32_t refused;    /* beacons of networks the table had no room for   */
    uint64_t refused_us;
    uint64_t first_us;
    uint64_t last_us;
} ptm_engine_t;

typedef struct {
    uint8_t score;
    uint8_t raw_score;
    uint8_t ceiling;
    uint8_t families;      /* PTM_FAM_*, of the network named below */
    uint8_t notes;         /* PTM_NOTE_* */
    ptm_band_t band;

    uint8_t c_switch;
    uint8_t c_broken;
    uint8_t c_flood;
    uint8_t c_guess;
    uint8_t c_downgrade;

    uint16_t switch_count;
    uint8_t switch_flags;
    uint8_t switch_channel;
    uint16_t broken_count;
    uint16_t flood_senders;
    uint16_t flood_frames;
    uint16_t guess_commits;
    uint16_t downgrade_count;

    /* The network the verdict is about: the one with the most to answer
     * for. Networks are never added together. */
    bool has_subject;
    uint8_t bssid[6];
    char ssid[33];
    uint8_t channel;
    uint64_t last_anomaly_us;

    uint8_t networks;      /* rows in use                       */
    uint8_t known;         /* of those, known                   */
    uint8_t accused;       /* networks with any family lit      */
    uint8_t always_broken; /* networks never heard well formed  */
    uint32_t unjudged;
    uint32_t refused;
} ptm_verdict_t;

void ptm_reset(ptm_engine_t *e);

/* Every management frame the receiver hears, whatever network it is about. */
void ptm_observe(ptm_engine_t *e, const pharos_ev_dot11_t *f, uint64_t t_us);

/* The channel of the network a verdict would be about now, or 0: the caller
 * needs it to say what share of that channel the receiver had. */
uint8_t ptm_subject_channel(const ptm_engine_t *e, uint64_t now_us);

/* dwell_permil is the receiver's share of the subject's channel. */
void ptm_evaluate(const ptm_engine_t *e, uint64_t now_us,
                  uint16_t dwell_permil, ptm_verdict_t *out);

uint8_t ptm_ceiling(uint16_t dwell_permil);
const char *ptm_band_name(ptm_band_t band);
const char *ptm_band_hint(ptm_band_t band);
/* The one family that says most about the verdict, in plain words. */
const char *ptm_what(const ptm_verdict_t *v);
/* What to do about it. Never empty. */
const char *ptm_advice(const ptm_verdict_t *v);

#ifdef __cplusplus
}
#endif

/* Pharos - the training range
 *
 * A red-and-blue teaching tool that never transmits.
 *
 * The range synthesises realistic 802.11 event streams - a deauth flood, an
 * evil twin coming online, a phone leaking its history - and plays them
 * through the very same detection engines the operator uses on live air. The
 * learner watches a verdict form frame by frame and can pause to ask "why did
 * it say SUSPICIOUS and not LIKELY there?" The answer is always the same
 * arithmetic that runs in the field, because it is literally the same code.
 *
 * This is how Pharos teaches both sides of the house honestly:
 *   - Red: this is what your attack looks like from a defender's receiver,
 *     including the parts of it you cannot hide (rate, targeting, identity).
 *   - Blue: this is how a careful detector reasons, and this is exactly where
 *     and why it refuses to be certain.
 *
 * It is pure C, deterministic from a seed, and fully host-tested: a scenario
 * is a reproducible fixture, so "the flood scenario reaches FLOOD LIKELY when
 * camped and only SUSPICIOUS when hopping" is an assertion, not a vibe.
 *
 * Because it generates events rather than frames, and feeds them to engines
 * rather than a radio, there is no code path from the range to an antenna.
 * The range holds no radio capability at all.
 */
#ifndef PHAROS_RANGE_H
#define PHAROS_RANGE_H

#include <stdbool.h>
#include <stdint.h>

#include "pharos_event.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PR_SCENARIO_CALM = 0,     /* a healthy network: the baseline to know   */
    PR_SCENARIO_ROAMING,      /* many BSSIDs, one SSID: the false positive */
    PR_SCENARIO_DEAUTH_FLOOD, /* the blue-team headliner                   */
    PR_SCENARIO_DEAUTH_PROVEN,/* the same attack, but provably forged      */
    PR_SCENARIO_EVIL_TWIN,    /* a rogue AP undercutting its siblings      */
    PR_SCENARIO_PROBE_LEAK,   /* a device broadcasting its history         */
    /* The two below were added for the DRILL (the device playing an attack
     * to its own detectors), so each background listener has a fixture that
     * proves it end to end. The trainer still walks the six above. */
    PR_SCENARIO_BEACON_FLOOD, /* one radio inventing hundreds of networks  */
    PR_SCENARIO_KARMA,        /* a radio that answers to any name asked    */
    /* The first BLUETOOTH drill: three real earbuds, then a gadget throwing
     * pairing prompts from a new address each time. Rival's fixture, and the
     * one that proves an attack OVERHEARD at a tenth of full hearing still
     * ends in Rival's IN USE band - see PR_PAIR_SPAM_* below. (Not in an
     * interrupt: Rival's severity stops at elevated, so the front page
     * files it as a possible attack.) */
    PR_SCENARIO_PAIR_SPAM,
    /* Harvest's two fixtures, one for each thing it has to get right as a
     * listener. The grab is made of frames that ARE heard (a disconnect,
     * the rejoin, the handshake), so it counts while another watch holds
     * the radio. The PMKID harvest is made of what is NOT heard (a client
     * that never answers, never sends data), which only a receiver that
     * stayed on the channel can say - so overheard it is a lead, and the
     * verdict waits for the turn it asks for. */
    PR_SCENARIO_HS_GRAB,      /* clients knocked off, handshakes collected */
    PR_SCENARIO_PMKID,        /* one radio asking four networks for a key  */
    /* Tamper's fixture: one ordinary network, then a second radio working
     * on it three ways at once - see PR_SCENARIO_TAMPER in pharos_range.c. */
    PR_SCENARIO_TAMPER,       /* forged and broken frames at one network   */
    PR_SCENARIO_COUNT,
} pr_scenario_t;
/* How many scenarios the trainer's lessons cover (Footprint cycles these;
 * the drill accepts all PR_SCENARIO_COUNT). */
#define PR_SCENARIO_LESSONS ((unsigned)PR_SCENARIO_PROBE_LEAK + 1u)

/* The pairing-spam drill, in numbers a test can hold it to: five seconds of
 * an ordinary room (three accessories, about four advertisements a second
 * each), then fifty seconds of the same room with a spammer in it at twenty
 * prompts a second, every one from a fresh address, across fourteen models. */
#define PR_PAIR_SPAM_CALM_EVENTS  60u
#define PR_PAIR_SPAM_STORM_EVENTS 1250u
#define PR_PAIR_SPAM_MODELS       14u

/* The two handshake drills, in numbers a test can hold them to. Both start
 * with three seconds of the place as it is, then run for about forty-five:
 * the grab forces a client every 1.2 s, three clients in turn; the PMKID
 * harvest approaches a network every 1.5 s, four networks in turn. */
#define PR_HS_CALM_EVENTS    30u
#define PR_HS_GRAB_CYCLES    36u
#define PR_HS_GRAB_VICTIMS   3u
#define PR_PMKID_APPROACHES  32u
#define PR_PMKID_NETWORKS    4u

/* The proven forgery's second half: three clients come back, in 24 frames
 * of joining, and then each of them uses the network. */
#define PR_PROVEN_REJOINS    24u
#define PR_PROVEN_CLIENTS    3u

typedef struct {
    pr_scenario_t scenario;
    uint32_t seed;      /* deterministic; same seed, same range          */
    uint16_t dwell_permil; /* the receiver posture the learner is running */
    uint16_t intensity;    /* 0..1000, how hard the attacker is pushing   */
} pr_config_t;

/* One lesson beat: a short human line the UI shows as the scenario unfolds,
 * timed to the moment the verdict crosses a band. */
typedef struct {
    uint32_t at_ms;
    const char *text;
} pr_beat_t;

typedef struct {
    pr_config_t cfg;
    uint64_t t_us;       /* virtual clock                              */
    uint32_t rng;        /* xorshift state                             */
    uint32_t emitted;
    uint8_t phase;
    /* Deterministic actors for the scenario. */
    uint8_t ap_bssid[6];
    uint8_t twin_bssid[6];
    uint8_t victim[6];
    uint8_t attacker[6];
    uint8_t phone[6];
    /* 802.11 sequence counters, one per transmitter, because the Watch engine
     * reasons about their ORDER and a scenario that left them all at zero was
     * teaching the engine a lesson no real radio ever gives it. */
    uint16_t ap_seq;
    uint16_t atk_seq;
} pr_range_t;

void pr_range_init(pr_range_t *r, const pr_config_t *cfg);

/* Would a scanner that opens for window_ms in every interval_ms have heard
 * an advertisement sent at t_us? A scenario produces every advertisement
 * that was sent; this is the scanner's half, kept here so the drill on the
 * device and the tests on a desk thin a scenario by the same rule. A scanner
 * that is not running (either figure zero) hears nothing. */
bool pr_scan_hears(uint64_t t_us, uint16_t window_ms, uint16_t interval_ms);

/* Produce the next synthetic event into *out, advancing the virtual clock.
 * Returns false when the scripted scenario has run its course. Feed *out to
 * whichever engine the lesson is about (pw_observe, pp_observe, or the
 * census/twin table) exactly as the live path would. */
bool pr_range_next(pr_range_t *r, pharos_event_t *out);

/* The lesson beats for a scenario, for the on-screen narration. Returns the
 * count and points *beats at a static table. */
unsigned pr_range_beats(pr_scenario_t s, const pr_beat_t **beats);

const char *pr_scenario_name(pr_scenario_t s);
const char *pr_scenario_teaches(pr_scenario_t s); /* one line: the lesson */

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_RANGE_H */

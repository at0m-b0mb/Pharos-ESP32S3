/* Pharos - the air ledger: how much of the air was actually heard
 *
 * WHY THIS EXISTS
 *
 * Every verdict in this firmware carries a ceiling that says "this is the
 * most you may claim from what you heard", and what you heard is a function
 * of where the one receiver was tuned and for how long. That number used to
 * be owned by whichever lens held the radio and was wiped every time the
 * radio restarted - so a detector handed the radio because of a burst heard
 * a moment earlier, while HOPPING, was told "you have been on this channel
 * 100% of the time" the instant it camped, and judged those hopped frames
 * under a camped ceiling.
 *
 * And it could not serve a detector that is not holding the radio at all,
 * which is what the fan-out makes normal: every armed detector now hears
 * every frame, under whatever plan is running, and each one has to be able
 * to ask "of the time THIS evidence has existed, what share was the receiver
 * on THAT channel?"
 *
 * So the ledger belongs to the radio, survives restarts, and answers that
 * question for any channel over any recent span. Sixteen two-second rows:
 * thirty-two seconds of history in 640 bytes.
 *
 * IT ROUNDS AGAINST THE CLAIM. A row does not remember when within its two
 * seconds a channel was heard, so the part of the oldest row that lies before
 * the window is assumed to hold as much of the channel's time as it could,
 * and that is subtracted: the share returned is a floor on the true one. A
 * ledger that flattered would be worse than none.
 *
 * Pure C, no allocation, host-tested (test/host/test_air.c). One writer (the
 * channel hopper); see pharos_radio.c for how readers get a consistent copy.
 */
#ifndef PHAROS_AIR_H
#define PHAROS_AIR_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PAIR_SLOTS   16u
#define PAIR_SLOT_MS 2000u
#define PAIR_CH      15u /* channels 1..14; index 0 unused */

/* Frame classes the receiver was asked to deliver during a visit. A detector
 * that needs data frames must not read "nothing seen" from a span in which
 * data frames were never delivered. */
#define PAIR_CLS_MGMT    1u
#define PAIR_CLS_DATA    2u
#define PAIR_CLS_CTRL    4u
#define PAIR_CLS_FCSFAIL 8u

typedef struct {
    uint32_t stamp[PAIR_SLOTS];          /* absolute row number + 1; 0 = empty */
    uint16_t on_ms[PAIR_SLOTS][PAIR_CH]; /* listening time per channel         */
    uint16_t ok[PAIR_SLOTS];             /* events the ring accepted           */
    uint16_t drop[PAIR_SLOTS];           /* events the ring refused            */
    uint8_t cls_and[PAIR_SLOTS];         /* classes delivered in EVERY visit   */
    uint8_t cls_any[PAIR_SLOTS];         /* classes delivered in any visit     */
} pharos_air_t;

void pair_reset(pharos_air_t *a);

/* The receiver was on `ch` from start_us to end_us, delivering `classes`.
 * A visit that crosses row boundaries is split between them. */
void pair_visit(pharos_air_t *a, uint8_t ch, uint64_t start_us, uint64_t end_us,
                uint8_t classes);

/* The ring took `ok` events and refused `drop` since the last call. */
void pair_ring(pharos_air_t *a, uint64_t now_us, uint32_t ok, uint32_t drop);

/* Per mille of [since_us, now_us] the receiver spent on `ch`. Never tuned
 * reads 0. `since` is clamped to the ledger's reach and a span shorter than
 * one row is treated as one row. */
uint16_t pair_permil(const pharos_air_t *a, uint8_t ch, uint64_t since_us,
                     uint64_t now_us);

/* WHICH CHANNELS THE RECEIVER HAS BEEN TO. Bit n is set when channel n was
 * listened to at all in the span - the rows that hold it, so two to four
 * seconds for a span of two. It answers the question a detector must ask
 * before it calls something gone: "have I been where it was?" A receiver
 * camped on channel 6 for a minute has heard nothing from channel 1, and
 * that is not the same as channel 1 being silent. */
uint16_t pair_visited(const pharos_air_t *a, uint64_t since_us, uint64_t now_us);

/* Per mille of offered events the ring accepted over the span; 1000 when
 * nothing was offered. */
uint16_t pair_yield_permil(const pharos_air_t *a, uint64_t since_us, uint64_t now_us);

/* True when every visit in the span delivered class `cls` (and there was at
 * least one visit). */
bool pair_heard_class(const pharos_air_t *a, uint8_t cls, uint64_t since_us,
                      uint64_t now_us);

/* ---- who is talking: data frames, thinned --------------------------------
 *
 * Data frames are most of what is on the air, and a detector that overhears
 * them needs almost none: that a handshake message went by (those are never
 * thinned), and that a given radio is talking to a given network at all.
 * One frame per pair of addresses per PAIR_TALK_MS answers the second
 * question and costs the ring a few events a second instead of thousands.
 *
 * A small table written only by the receive callback. Each pair has two
 * places it may sit and takes the one unused for longest, because with one
 * place each, two busy conversations that shared it threw each other out
 * on every frame and nothing was thinned at all - in exactly the crowded
 * room the thinning exists for. When a pair does lose its place the cost is
 * a frame let through that could have been dropped. It is never the other
 * way round: no talker waits longer than PAIR_TALK_MS to be heard. */
#define PAIR_TALK_SLOTS 256u
#define PAIR_TALK_MS    500u

typedef struct {
    uint32_t at_ms[PAIR_TALK_SLOTS];
    uint16_t tag[PAIR_TALK_SLOTS];
} pair_talk_t;

/* True when a frame from `tx` to `rx` is due - none passed in the last
 * PAIR_TALK_MS - and notes that this one did. */
bool pair_talk_due(pair_talk_t *t, const uint8_t rx[6], const uint8_t tx[6],
                   uint32_t now_ms);

/* ---- an episode: how long has this evidence existed? -------------------
 *
 * A detector's window should be the life of the thing it is judging, not a
 * fixed fifteen seconds: a burst first heard 800 ms ago has an 800 ms
 * history, and asking "what share of the last fifteen seconds was I on its
 * channel" dilutes a receiver that has been sitting on it ever since. */
typedef struct {
    uint64_t first_us;
    uint64_t last_us;
    uint32_t count;
} pair_span_t;

/* Note a piece of evidence at t_us; a gap longer than gap_us starts a new
 * episode. */
void pair_span_note(pair_span_t *s, uint64_t t_us, uint64_t gap_us);

/* The window to judge over, in ms: the episode's age plus one second of
 * lead-in, never under 2 s, never over 15 s; 15 s when no episode is live. */
uint32_t pair_span_window_ms(const pair_span_t *s, uint64_t now_us, uint64_t gap_us);

/* ---- beacon hear rate --------------------------------------------------
 *
 * The driver drops frames when its buffers are full and reports nothing.
 * A steady beacon is a metronome: count how many of one access point's were
 * heard against how many it must have sent while the receiver sat on its
 * channel, and the ratio is the receiver's real yield, driver losses
 * included. PAIR_UNKNOWN until at least twenty were due. */
#define PAIR_UNKNOWN 0xFFFFu
uint16_t pair_hear_permil(uint32_t heard, uint32_t on_ms, uint16_t beacon_tu);
uint16_t pair_share_permil(uint32_t part_ms, uint32_t whole_ms);

/* ---- IS THE RECEIVER HEARING AT ALL? -------------------------------------
 *
 * Everything above measures how much of the air was listened to. None of it
 * notices a receiver that is switched on, hopping on schedule, and delivering
 * nothing - and that is the failure this product can least afford, because
 * every detector reads it as a quiet room. Three states, from facts the
 * radio keeps (pharos_radio_health):
 *
 *   OFF      the receiver has been off for longer than any lens change takes,
 *            or two whole sweeps of channel changes were all refused.
 *   SILENT   it is on and has LISTENED for three quarters of a minute without
 *            decoding one frame. Either nothing is transmitting here or the
 *            receiver has stopped; the device cannot tell which and must not
 *            say "all quiet" as if it could.
 *   HEARING  anything else.
 *
 * Listening time, not wall time: a receiver that was off for a minute has
 * not been silent for a minute. */
#define PAIR_EARS_OFF_MS      3000u   /* the slowest lens change is ~60 ms   */
#define PAIR_EARS_SILENT_MS   45000u  /* about seventeen full sweeps         */
#define PAIR_EARS_STUCK_HOPS  26u     /* two sweeps of thirteen, all refused */
typedef enum {
    PAIR_EARS_HEARING = 0,
    PAIR_EARS_SILENT,
    PAIR_EARS_OFF,
} pair_ears_t;
pair_ears_t pair_ears(bool on, uint32_t off_ms, uint32_t unheard_ms,
                      uint32_t refused_run);

/* A silent receiver is restarted before anybody is told: once after twenty
 * seconds of listening to nothing, then once for every further minute.
 * `tried_at_ms` is the silence at the last try, 0 when this silence has not
 * been tried yet. */
#define PAIR_REVIVE_MS        20000u
#define PAIR_REVIVE_AGAIN_MS  60000u
bool pair_revive_due(uint32_t unheard_ms, uint32_t tried_at_ms);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_AIR_H */

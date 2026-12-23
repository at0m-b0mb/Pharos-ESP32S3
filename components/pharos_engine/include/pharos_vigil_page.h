/*
 * Pharos - what Vigil's lens used to decide for itself.
 *
 * pharos_vigil.c judges whether a tracker is travelling with somebody. Round
 * it, in a file that only builds for the board, the lens had grown a second
 * layer of judgement that no test could reach: how loud the ring should be
 * for each band, a second stillness gate, which tags are filed to the front
 * page as "following you", what counts as "you moved lately", when a place
 * has been listened to for long enough, a whole guided walk with verdict
 * words of its own, and every word and colour of the page.
 *
 * All of that is here now, as functions of plain values. The lens keeps the
 * lock, the clock, the sensors and the radio, and carries what these return.
 *
 * Nothing here says a person is not being followed. The engine's rule (see
 * pharos_vigil.h) is that it never can, and the walk's quiet answer is
 * worded as what was seen on one walk, with its limit said in the same
 * breath.
 */
#ifndef PHAROS_VIGIL_PAGE_H
#define PHAROS_VIGIL_PAGE_H

#include <stdbool.h>
#include <stdint.h>

#include "pharos_lens.h"
#include "pharos_motion.h"
#include "pharos_vigil.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- how loud ---------------------------------------------------------
 *
 * TRACKERS NEARBY ARE ORDINARY. BEING FOLLOWED IS NOT. The ring is told the
 * distinction the engine draws, not the number: FOLLOWING is an alarm (3),
 * PERSISTENT is worth acting on (2), SEEN is worth knowing (1). */
uint8_t pv_alert_of(pv_band_t band);

/* ---- the stillness gate ----------------------------------------------
 *
 * "It is travelling with you" is only a finding if YOU travelled. Given a
 * verdict at FOLLOWING and a person who has not gone anywhere, the
 * conclusion is refused: the band becomes PERSISTENT, the ceiling 55 at
 * most, the score no more than the ceiling, and the headline says why.
 * Returns true when it held the verdict back. Any other verdict is left
 * exactly as it was. */
#define PV_STILL_CEILING 55u
bool pv_hold_still(pv_verdict_t *v, bool travelled);

/* ---- what the front page is told -------------------------------------
 *
 * A tag is filed as "following you" only when the verdict as a whole is at
 * FOLLOWING, this tag is one the engine counts (two places or more, and not
 * saying its owner is beside it), and the person travelled. Anything else
 * heard is filed as nearby. */
bool pv_tag_filed_following(const pv_verdict_t *v, const pv_tag_t *t, bool travelled);

/* ---- "you moved lately" ----------------------------------------------
 *
 * The stillness gate asks whether the person has walked SINCE SOME MOMENT.
 * "Since boot" let one early walk count for ever, so the moment rolls: it
 * is the step count as it stood half an hour ago, or as near to that as is
 * remembered.
 *
 * Twenty-four samples are kept, and no two closer together than a
 * twenty-fourth of the half hour. They used to be taken at every place
 * window, twenty seconds apart, which made the ring eight minutes long
 * whatever the half hour above it said. */
#define PV_STEPS_WINDOW_US (30ull * 60ull * 1000000ull)
#define PV_STEPS_SAMPLES 24u
#define PV_STEPS_EVERY_US (PV_STEPS_WINDOW_US / PV_STEPS_SAMPLES)

typedef struct {
    uint32_t steps[PV_STEPS_SAMPLES];
    uint64_t t_us[PV_STEPS_SAMPLES];
    unsigned n, head;
    uint64_t last_us; /* when the newest sample was taken */
    uint32_t mark;    /* the step count to measure from   */
} pv_steps_t;

/* Start again from here: the baseline is the count as it stands. */
void pv_steps_reset(pv_steps_t *r, uint64_t now_us, uint32_t steps);
/* Note the count now; returns the baseline to measure from. */
uint32_t pv_steps_note(pv_steps_t *r, uint64_t now_us, uint32_t steps);

/* ---- a place, listened to for long enough -----------------------------
 *
 * The access points in earshot are folded to a 128-bit picture, one bit a
 * transmitter (no address is kept). Every PV_WINDOW_MS of listening the
 * picture is handed to the engine, with the share of that time the receiver
 * spent looking round the band: a window gathered while camped on one
 * channel is that channel's neighbours and nothing else, and two of those
 * in a row read as a move. "Looking round" is PV_SWEEP_CHANNELS different
 * channels visited inside the last PV_SWEEP_RECENT_MS. */
#define PV_WINDOW_MS 20000u
#define PV_SWEEP_RECENT_MS 2000u
#define PV_SWEEP_CHANNELS 7

typedef struct {
    uint32_t sig[PV_SIG_WORDS];
    uint32_t ms, swept_ms;
} pv_window_t;

void pv_window_reset(pv_window_t *w);
/* A beacon from this transmitter was heard. */
void pv_window_hear(pv_window_t *w, const uint8_t bssid[6]);
/* dt_ms more of listening, with the channels visited lately as a bit mask
 * (bit n = channel n). Returns true when the window closed and was handed
 * to the engine; the picture is then blank again. */
bool pv_window_step(pv_window_t *w, pv_state_t *s, uint32_t dt_ms, uint16_t visited,
                    uint64_t now_us);

/* ---- the guided walk ---------------------------------------------------
 *
 * The question the lens exists for, asked on purpose: press, walk normally
 * for three minutes, and be told whether a tracker moved with you. It uses
 * only what Vigil already measures, the step counter and the engine's own
 * judgement.
 *
 * What counts as "moved with you" on a walk: the band at FOLLOWING, or the
 * engine saying that time is the only thing missing (`brief`) while the
 * person did travel; and never on a judgement the stillness gate held
 * back. The most such trackers seen at one time is what the walk found.
 *
 * A walk too short to tell says so, unless something WAS seen: a short walk
 * does not unsee a follower. */
#define PV_CHECK_US (180ull * 1000000ull)
#define PV_CHECK_SHOW_US (120ull * 1000000ull)
#define PV_CHECK_MIN_STEPS 100u

typedef enum {
    PV_CHECK_NONE = 0,
    PV_CHECK_NOTHING,   /* the walk was long enough and nothing was seen */
    PV_CHECK_FOLLOWED,  /* something moved with the person               */
    PV_CHECK_TOO_STILL, /* too few steps to tell, and nothing was seen   */
} pv_check_result_t;

typedef struct {
    uint64_t until_us;      /* walking until, or 0                     */
    uint64_t show_until_us; /* the answer owns the face until          */
    uint32_t steps0;        /* the step count when the walk began      */
    uint32_t steps;         /* steps on the walk, once it has ended    */
    uint32_t seen;          /* most followers a judgement saw          */
    uint32_t found;         /* the same, once it has ended             */
    uint8_t result;         /* pv_check_result_t                       */
} pv_check_t;

/* The button: starts a walk, or stops and discards the one under way.
 * Returns true when a walk began. */
bool pv_check_tap(pv_check_t *c, uint64_t now_us, uint32_t steps);
/* A judgement was made. `held` is pv_hold_still's answer for it. */
void pv_check_observe(pv_check_t *c, const pv_verdict_t *v, bool held, bool travelled);
/* Time passed. Returns true at the moment a walk ends and its answer is
 * decided. */
bool pv_check_tick(pv_check_t *c, uint64_t now_us, uint32_t steps);
/* What the button says. */
const char *pv_check_action(const pv_check_t *c);
/* The walk's face. Returns false when the live verdict owns the face: no
 * walk and no answer to show, or the live band is at FOLLOWING, which a
 * countdown may never hide. The alert is never quieter than the live one. */
bool pv_check_face(const pv_check_t *c, const pv_verdict_t *live, uint64_t now_us,
                   uint32_t steps, struct pharos_lens_display *o);

/* ---- the page ------------------------------------------------------------ */

/* The live face: score, band, the counts, the engine's headline, how loud.
 * The ribbon is the lens's to add. */
void pv_face(const pv_verdict_t *v, struct pharos_lens_display *o);

typedef struct {
    const pv_verdict_t *v; /* NULL: the verdict could not be read just now */
    bool motion_present;   /* a motion sensor answered                     */
    pm_state_t motion;
    uint32_t steps_since;  /* steps since the rolling baseline             */
    bool held;             /* the last verdict was held back by stillness  */
} pv_page_t;

typedef enum {
    PV_ROW_END = 0, /* no such row                                       */
    PV_ROW_FILLED,  /* `out` is the row                                  */
    PV_ROW_TAG,     /* it is the tag at *tag in the engine's list        */
} pv_row_kind_t;

/* Row `index` of the detail page: motion first, because it decides whether
 * anything under it can be called following; then the summary; then one row
 * for every device, which the caller fetches (under its lock) and hands to
 * pv_tag_row(). */
pv_row_kind_t pv_page_row(const pv_page_t *p, unsigned index, struct pharos_lens_row *out,
                          unsigned *tag);
void pv_tag_row(const pv_tag_t *t, uint32_t minutes, uint64_t now_us,
                struct pharos_lens_row *out);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_VIGIL_PAGE_H */

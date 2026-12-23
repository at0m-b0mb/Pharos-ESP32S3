/* Pharos host tests, part thirteen: Squall - busy, broken, or denied.
 *
 * The test that matters most here is the one asserting a BUSY BUILDING is not
 * called an attack. Every naive jamming detector ever shipped fails that one,
 * and a tool that cries wolf at a crowded office gets switched off.
 */
#include "pharos_squall.h"
#include "test_support.h"

static pq_dwell_t dw(uint8_t ch, uint16_t ms, uint16_t frames, uint16_t retries,
                     uint16_t busy)
{
    pq_dwell_t d;
    memset(&d, 0, sizeof(d));
    d.channel = ch;
    d.dwell_ms = ms;
    d.frames = frames;
    d.retries = retries;
    d.busy_permil = busy;
    d.noise_floor = -92;
    d.peak_rssi = -40;
    return d;
}

/* Feed the same kind of visit n times, so a channel clears PQ_MIN_SAMPLES. */
static void feed(pq_state_table_t *t, unsigned n, pq_dwell_t d)
{
    for (unsigned i = 0; i < n; i++) {
        pq_observe(t, &d);
    }
}

static pq_context_t ctx_of(uint16_t dwell, bool camped)
{
    pq_context_t c;
    memset(&c, 0, sizeof(c));
    c.dwell_permil = dwell;
    c.camped = camped;
    return c;
}


/* AN ORDINARY 1/6/11 STREET. The in-between channels hear the busy ones'
 * preambles and resolve almost none: "heard, would not decode", which is
 * the shape of a jam - and read as one, with advice to walk to it. */
static void test_squall_overlap_is_not_a_jam(void)
{
    banner("squall: corrupt frames beside a busy channel are overlap");
    pq_state_table_t t;
    pq_reset(&t);
    for (unsigned ch = 1; ch <= 13; ch++) {
        const bool busy = (ch == 1 || ch == 6 || ch == 11);
        const bool edge = (ch == 2 || ch == 5 || ch == 7 || ch == 10 || ch == 12);
        pq_dwell_t d = dw((uint8_t)ch, 500, busy ? 240 : edge ? 55 : 3, 4,
                          busy ? 400 : 20);
        d.fcs_fail = busy ? 30 : edge ? 120 : 185;
        feed(&t, 4, d);
    }
    pq_verdict_t v;
    pq_context_t c = ctx_of(77, false);
    pq_evaluate(&t, &c, &v);
    CHECK_EQ(v.n_denial, 0);
    CHECK(v.worst < PQ_STATE_DENIAL, "nobody is jamming this street (got %s)",
          pq_state_name(v.worst));
    CHECK(v.notes & PQ_NOTE_OVERLAP, "and it says why the in-between channels look bad");

    /* ...while a channel that is barren with NO busy neighbour is still
     * exactly what denial looks like. */
    pq_reset(&t);
    for (unsigned ch = 1; ch <= 13; ch++) {
        pq_dwell_t d = dw((uint8_t)ch, 500, ch == 6 ? 4 : 30, 2, 20);
        d.fcs_fail = ch == 6 ? 300 : 5;
        feed(&t, 4, d);
    }
    pq_evaluate(&t, &c, &v);
    CHECK_EQ(v.n_denial, 1);
}

static void test_squall_broken_frames(void)
{
    banner("squall: a jammed channel is loud AND its frames shatter");

    /* THE MEASUREMENT THIS ENGINE WAS MISSING.
     *
     * Its other three families are inferences from what is ABSENT: energy with
     * no frames under it, senders retrying then giving up, silence across
     * several channels. A failed checksum is not an absence - the radio heard
     * a transmission and could not resolve it, which is the direct physical
     * signature of interference.
     *
     * A congested channel is loud and its frames DECODE. A jammed one is loud
     * and its frames SHATTER. */
    pq_state_table_t t;
    pq_reset(&t);

    for (unsigned i = 0; i < 12u; i++) {
        pq_dwell_t d = {
            .channel = 6, .dwell_ms = 300,
            .frames = 40, .retries = 20,
            .noise_floor = -70, .peak_rssi = -40,
            .busy_permil = 850,
            .fcs_fail = 260,   /* most of what arrived was rubble */
        };
        pq_observe(&t, &d);
    }

    pq_context_t camped = { .dwell_permil = 1000, .camped = true };
    pq_verdict_t v;
    pq_evaluate(&t, &camped, &v);

    CHECK(v.families & PQ_FAM_BROKEN, "corruption is seen as its own family");
    CHECK(v.broken_permil > 800, "and measured (%u permil)", v.broken_permil);
    CHECK(v.fcs_fail_total >= 40, "over a real sample (%u)",
          (unsigned)v.fcs_fail_total);

    /* THE NEGATIVE. A BUSY channel is loud, retries a lot, and its frames
     * still decode. That is a Tuesday afternoon in an office, and calling it
     * an attack is the failure every naive noise-meter detector ships with. */
    pq_state_table_t busy;
    pq_reset(&busy);
    for (unsigned i = 0; i < 12u; i++) {
        pq_dwell_t d = {
            .channel = 6, .dwell_ms = 300,
            .frames = 900, .retries = 300,
            .noise_floor = -70, .peak_rssi = -40,
            .busy_permil = 880,
            .fcs_fail = 20,    /* the ordinary background of a loud room */
        };
        pq_observe(&busy, &d);
    }
    pq_verdict_t w;
    pq_evaluate(&busy, &camped, &w);
    CHECK(!(w.families & PQ_FAM_BROKEN),
          "a busy channel whose frames decode is not accused");
    CHECK(w.broken_permil < 250, "its corruption stays background (%u permil)",
          w.broken_permil);

    /* AND THE REFUSAL. A lens that never asked the radio for failed frames
     * reports zero, and a zero must never be read as proof of health. */
    pq_state_table_t unasked;
    pq_reset(&unasked);
    for (unsigned i = 0; i < 12u; i++) {
        pq_dwell_t d = {
            .channel = 6, .dwell_ms = 300, .frames = 30, .retries = 15,
            .noise_floor = -70, .peak_rssi = -40, .busy_permil = 850,
            .fcs_fail = 0,
        };
        pq_observe(&unasked, &d);
    }
    pq_verdict_t u;
    pq_evaluate(&unasked, &camped, &u);
    CHECK(!(u.families & PQ_FAM_BROKEN),
          "no measurement is not a clean measurement");
}

/* A LOUD, WORKING BUILDING MUST NOT ACCUSE ITSELF OF BEING JAMMED.
 *
 * The per-channel accumulators are never capped or decayed - pq_observe() only
 * adds - so on a camped sweep frames_total climbs without bound. classify()
 * then computed `(c->frames_total * 1000u) / secs` in 32-bit arithmetic, which
 * wraps once frames_total passes 4,294,967. At the 2000 frames a second of a
 * dense office that is about half an hour of camping.
 *
 * The wrapped value lands in `fps`, which decides `barren`, and a loud channel
 * reading barren is DENIAL: "the band is loud and nothing is decoding - this
 * is what a jam looks like". The air never changed; the counter merely
 * overflowed. Repetition cannot change a ratio, so only the wrap can do this. */
static void test_squall_a_long_camp_is_not_a_jam(void)
{
    banner("squall: a long camp on a working channel is not a jam");

    const pq_context_t camped = ctx_of(1000, true);

    /* Dense but entirely healthy: 2000 frames a second decoded, 70% airtime,
     * 40% retries. Exactly the dwell a crowded office produces.
     *
     * The counts straddle the wrap deliberately. frames_total * 1000 passes
     * 2^32 at 4,295,000 frames, so with 1000 frames a dwell the boundary falls
     * between the 4294th and the 4295th - ONE more identical observation. The
     * wrap is not monotonic either: far past it the product lands back in a
     * benign range and the bug hides again, so a test that simply camps "for a
     * long time" misses it. It has to sit on the crossing. */
    const pq_dwell_t healthy = dw(6, 500, 1000, 400, 700);

    pq_state_table_t early, late;
    pq_verdict_t ve, vl;

    /* The last dwell before the product overflows: 2000 fps, read correctly. */
    pq_reset(&early);
    feed(&early, 4294u, healthy);
    pq_evaluate(&early, &camped, &ve);

    /* One more of exactly the same thing. */
    pq_reset(&late);
    feed(&late, 4295u, healthy);
    pq_evaluate(&late, &camped, &vl);

    CHECK(vl.worst == ve.worst,
          "one more identical dwell changed the verdict from %s to %s",
          pq_state_name(ve.worst), pq_state_name(vl.worst));
    CHECK_EQ(ve.n_denial, 0);
    CHECK(vl.n_denial == 0u,
          "a working channel was graded a jam by one more identical dwell");
    CHECK(vl.score == ve.score,
          "the score moved from %u to %u on identical repeated evidence",
          ve.score, vl.score);

    /* AND THE SWEEP ACROSS EVERY CHANNEL, where the sums are larger still and
     * so wrap sooner than any single channel does. */
    pq_state_table_t wide;
    pq_verdict_t vw;
    pq_reset(&wide);
    for (uint8_t ch = 1; ch <= 13u; ch++) {
        feed(&wide, 4295u, dw(ch, 500, 1000, 400, 700));
    }
    pq_evaluate(&wide, &camped, &vw);
    CHECK(vw.retry_permil <= 1000u,
          "retry_permil is a per-mille and read %u", vw.retry_permil);
    CHECK(vw.broken_permil <= 1000u,
          "broken_permil is a per-mille and read %u", vw.broken_permil);
    CHECK(vw.worst != PQ_STATE_DENIAL,
          "a sweep of working channels was called a jam");

    /* A REAL JAM IS STILL A REAL JAM. The widening must not make the alarm
     * unreachable: loud airtime with almost nothing decoding is the condition
     * the band exists to name. */
    pq_state_table_t jammed;
    pq_verdict_t vj;
    pq_reset(&jammed);
    feed(&jammed, 40u, dw(6, 700, 2, 0, 900));
    pq_evaluate(&jammed, &camped, &vj);
    /* n_denial, not worst: `worst` is the sweep's conclusion across every
     * channel, and twelve unvisited ones temper it. The per-channel count is
     * what says this channel was graded as denial. */
    CHECK(vj.n_denial >= 1u,
          "loud airtime with nothing decoding is still denial (n_denial=%u)",
          vj.n_denial);
}


/* A JAM THE RADIO CAN ACTUALLY SEE.
 *
 * The denial test was "busy airtime with nothing decoding", and on this
 * hardware that could never both be true. There is no airtime register on
 * the ESP32-S3, so the radio estimates busy by adding a nominal 400 us per
 * DECODED frame - which makes busy_permil exactly 0.4 x fps. very_loud
 * (busy >= 650) therefore means fps >= 1625, and barren means fps < 10. The
 * branch was arithmetically unreachable: Squall could not report a jam on
 * the real device at all, and the operator reading CONGESTED or QUIET would
 * never learn otherwise.
 *
 * The signature was being collected and ignored. A jammed channel is one the
 * radio HEARS and cannot decode, and frames that arrive and fail their
 * checksum are exactly that. */
static void test_squall_a_jam_is_what_will_not_decode(void)
{
    banner("squall: a jam is energy that arrives and will not resolve");

    const pq_context_t camped = ctx_of(1000, true);

    /* What the radio really reports on a jammed channel: a trickle decoded,
     * and a flood of frames that failed their checksum. busy_permil is left
     * where the radio would put it - 0.4 x fps, which is nearly nothing. */
    {
        pq_state_table_t t;
        pq_verdict_t v;
        pq_reset(&t);
        for (unsigned i = 0; i < 20u; i++) {
            pq_dwell_t d = dw(6, 500, 2, 0, 1); /* 4 fps decoded, busy ~1 */
            d.fcs_fail = 400;                   /* and 800 a second that did not */
            pq_observe(&t, &d);
        }
        pq_evaluate(&t, &camped, &v);
        CHECK(v.n_denial >= 1u,
              "a channel heard loudly and decoding nothing is a jam "
              "(n_denial=%u worst=%s)", v.n_denial, pq_state_name(v.worst));
    }

    /* AND ORDINARY RADIO IS NOT A JAM. A few corrupt frames among many good
     * ones is every real channel; it must not reach the alarm. */
    {
        pq_state_table_t t;
        pq_verdict_t v;
        pq_reset(&t);
        for (unsigned i = 0; i < 20u; i++) {
            pq_dwell_t d = dw(6, 500, 500, 50, 200);
            d.fcs_fail = 12;
            pq_observe(&t, &d);
        }
        pq_evaluate(&t, &camped, &v);
        CHECK_EQ(v.n_denial, 0);
    }

    /* AND A HANDFUL OF CORRUPT FRAMES ON A NEARLY SILENT CHANNEL IS NOT ONE
     * EITHER - that is a quiet channel with some noise in it, and calling it
     * an attack would be the false positive this engine refuses to make. */
    {
        pq_state_table_t t;
        pq_verdict_t v;
        pq_reset(&t);
        for (unsigned i = 0; i < 20u; i++) {
            pq_dwell_t d = dw(11, 500, 0, 0, 1);
            d.fcs_fail = 1;
            pq_observe(&t, &d);
        }
        pq_evaluate(&t, &camped, &v);
        CHECK_EQ(v.n_denial, 0);
    }
}


/* ==== A FRINGE SITE IS NOT A JAM, reproduced 2026-12-22 ==================
 *
 * A jam was "most of what arrives is broken, and almost nothing decodes".
 * So is a house at the edge of its neighbours' range: the only signals are
 * faint ones, and faint frames break. That read as a jam at 90, with advice
 * to walk to it.
 *
 * What tells them apart is the strongest thing that DID decode. In a jam
 * the frames that get through are the nearest transmitter's and they are
 * strong; at a fringe site nothing strong exists. */
static void squall_broken(pq_state_table_t *t, uint16_t ms, uint16_t frames, int8_t peak,
                          uint16_t broken, unsigned visits)
{
    pq_reset(t);
    for (unsigned i = 0; i < visits; i++) {
        pq_dwell_t d = dw(6, ms, frames, 0, 1);
        d.peak_rssi = frames ? peak : 0;
        d.fcs_fail = broken;
        pq_observe(t, &d);
    }
}

static void test_squall_fix_fringe(void)
{
    banner("squall: faint signals breaking up are distance, not a jam");
    const pq_context_t camped = ctx_of(1000, true);
    pq_state_table_t t;
    pq_verdict_t v;

    squall_broken(&t, 350, 1, -88, 14, 12);
    pq_evaluate(&t, &camped, &v);
    CHECK(v.n_denial == 0 && v.score < 45,
          "one faint frame and fourteen broken ones a visit: %s %u (denial on %u)",
          pq_state_name(v.worst), v.score, v.n_denial);
    CHECK(v.notes & PQ_NOTE_FRINGE, "and it says the signals are faint (notes 0x%02x)",
          v.notes);

    /* Nothing decodes at all and a few a second break: further out still. */
    squall_broken(&t, 1000, 0, 0, 6, 12);
    pq_evaluate(&t, &camped, &v);
    CHECK(v.n_denial == 0 && v.score < 45 && (v.notes & PQ_NOTE_FRINGE),
          "nothing decoding, six a second breaking: %s %u", pq_state_name(v.worst), v.score);

    /* THE TWINS. The same breakage with something strong getting through. */
    squall_broken(&t, 350, 1, -45, 14, 12);
    pq_evaluate(&t, &camped, &v);
    CHECK(v.n_denial == 1 && v.score >= 70 && !(v.notes & PQ_NOTE_FRINGE),
          "a strong frame among the broken ones: %s %u", pq_state_name(v.worst), v.score);

    /* Nothing decoding and a storm of breakage: nobody is that far away. */
    squall_broken(&t, 350, 0, 0, 60, 12);
    pq_evaluate(&t, &camped, &v);
    CHECK(v.n_denial == 1 && v.score >= 70, "nothing decoding, 170 a second breaking: %s %u",
          pq_state_name(v.worst), v.score);

    /* It is the STRONGEST frame that is asked about: far networks are heard
     * through a jam as well, and do not make it distance. */
    pq_reset(&t);
    for (unsigned i = 0; i < 12; i++) {
        pq_dwell_t d = dw(6, 350, 1, 0, 1);
        d.peak_rssi = (i % 2u) ? -45 : -88;
        d.fcs_fail = 14;
        pq_observe(&t, &d);
    }
    pq_evaluate(&t, &camped, &v);
    CHECK(v.n_denial == 1 && !(v.notes & PQ_NOTE_FRINGE),
          "strong and faint frames among the broken ones: %s %u", pq_state_name(v.worst),
          v.score);

    /* A visit in which nothing decoded has no level, and does not keep the
     * one that was in its place. */
    squall_broken(&t, 1000, 1, -45, 14, PQ_HISTORY);
    for (unsigned i = 0; i < PQ_HISTORY; i++) {
        pq_dwell_t d = dw(6, 1000, 0, 0, 1);
        d.peak_rssi = 0;
        d.fcs_fail = 6;
        pq_observe(&t, &d);
    }
    pq_evaluate(&t, &camped, &v);
    CHECK(v.n_denial == 0 && (v.notes & PQ_NOTE_FRINGE),
          "strong visits, then eight with nothing decoding and a little breaking: %s %u",
          pq_state_name(v.worst), v.score);

    /* One strong frame eight visits ago does not make today's air strong:
     * it is the visits still remembered that are asked. */
    squall_broken(&t, 350, 1, -45, 14, 2);
    for (unsigned i = 0; i < PQ_HISTORY; i++) {
        pq_dwell_t d = dw(6, 350, 1, 0, 1);
        d.peak_rssi = -88;
        d.fcs_fail = 14;
        pq_observe(&t, &d);
    }
    pq_evaluate(&t, &camped, &v);
    CHECK(v.n_denial == 0 && (v.notes & PQ_NOTE_FRINGE),
          "a strong frame, then eight faint visits: %s %u", pq_state_name(v.worst), v.score);
}

/* ==== THE BAND WENT SILENT, reproduced 2026-12-22 =======================
 *
 * A jammer that sends plain noise sends nothing a radio can try to decode:
 * every station hears the channel busy and waits, so no frames arrive and
 * none arrive broken. To this engine that was an empty channel, QUIET, with
 * a score of nothing - the most complete denial there is, reported as the
 * calmest air.
 *
 * This radio has no noise meter, so the noise itself cannot be seen. What
 * can be seen is that channels which were carrying traffic all stopped
 * together. That is also what a router being switched off looks like where
 * it is the only one, and the verdict says both. */
static void squall_usual(pq_state_table_t *t, unsigned visits)
{
    static const uint8_t chans[3] = { 1, 6, 11 };
    for (unsigned i = 0; i < visits; i++) {
        for (unsigned c = 0; c < 3; c++) {
            pq_observe(t, &(pq_dwell_t){ .channel = chans[c], .dwell_ms = 350, .frames = 21,
                                         .retries = 2, .busy_permil = 24,
                                         .peak_rssi = -50 });
        }
    }
}

static void squall_nothing(pq_state_table_t *t, uint8_t ch, unsigned visits, uint16_t broken)
{
    for (unsigned i = 0; i < visits; i++) {
        pq_observe(t, &(pq_dwell_t){ .channel = ch, .dwell_ms = 350, .fcs_fail = broken });
    }
}

static void test_squall_fix_went_silent(void)
{
    banner("squall: a band that stops all at once is not calm air");
    const pq_context_t camped = ctx_of(1000, true);
    pq_state_table_t t;
    pq_verdict_t v;

    pq_reset(&t);
    squall_usual(&t, 24);
    pq_evaluate(&t, &camped, &v);
    CHECK(v.score < 20 && !(v.notes & PQ_NOTE_WENT_SILENT), "the premise: ordinary air, %s %u",
          pq_state_name(v.worst), v.score);
    squall_nothing(&t, 1, 4, 0);
    squall_nothing(&t, 6, 4, 0);
    squall_nothing(&t, 11, 4, 0);
    pq_evaluate(&t, &camped, &v);
    CHECK((v.notes & PQ_NOTE_WENT_SILENT) && v.worst == PQ_STATE_DEGRADED,
          "all three busy channels stop: %s %u (notes 0x%02x)", pq_state_name(v.worst), v.score,
          v.notes);
    CHECK(v.score >= 50 && v.score < 70 && v.score <= v.raw_score,
          "said, and not as proof: %u (raw %u)", v.score, v.raw_score);

    /* Noise sets off the odd false start. A band that now only breaks a
     * couple of frames a visit has stopped just the same. */
    pq_reset(&t);
    squall_usual(&t, 24);
    squall_nothing(&t, 1, 4, 2);
    squall_nothing(&t, 6, 4, 2);
    squall_nothing(&t, 11, 4, 2);
    pq_evaluate(&t, &camped, &v);
    CHECK((v.notes & PQ_NOTE_WENT_SILENT) && v.score >= 50,
          "all three stop decoding, a few frames breaking: %s %u", pq_state_name(v.worst),
          v.score);

    /* A visit of a few milliseconds that heard nothing has not heard a
     * silence. */
    pq_reset(&t);
    squall_usual(&t, 24);
    for (unsigned i = 0; i < 6; i++) {
        static const uint8_t chans[3] = { 1, 6, 11 };
        for (unsigned c = 0; c < 3; c++) {
            pq_observe(&t, &(pq_dwell_t){ .channel = chans[c], .dwell_ms = 20 });
        }
    }
    pq_evaluate(&t, &camped, &v);
    CHECK(!(v.notes & PQ_NOTE_WENT_SILENT), "six visits of twenty milliseconds: %s %u",
          pq_state_name(v.worst), v.score);
    /* Nor has one lucky frame in such a visit made the channel a busy one. */
    pq_reset(&t);
    for (unsigned i = 0; i < 40; i++) {
        static const uint8_t chans[3] = { 1, 6, 11 };
        for (unsigned c = 0; c < 3; c++) {
            pq_observe(&t, &(pq_dwell_t){ .channel = chans[c], .dwell_ms = 5, .frames = 1,
                                          .peak_rssi = -60 });
        }
    }
    squall_nothing(&t, 1, 4, 0);
    squall_nothing(&t, 6, 4, 0);
    squall_nothing(&t, 11, 4, 0);
    pq_evaluate(&t, &camped, &v);
    CHECK(!(v.notes & PQ_NOTE_WENT_SILENT), "a frame per five-millisecond visit, then nothing: %s %u",
          pq_state_name(v.worst), v.score);

    /* THE TWINS. One of them stops and the others carry on: an access point
     * was switched off. */
    pq_reset(&t);
    squall_usual(&t, 24);
    squall_nothing(&t, 6, 6, 0);
    for (unsigned i = 0; i < 6; i++) {
        pq_observe(&t, &(pq_dwell_t){ .channel = 1, .dwell_ms = 350, .frames = 21,
                                      .busy_permil = 24, .peak_rssi = -50 });
        pq_observe(&t, &(pq_dwell_t){ .channel = 11, .dwell_ms = 350, .frames = 21,
                                      .busy_permil = 24, .peak_rssi = -50 });
    }
    pq_evaluate(&t, &camped, &v);
    CHECK(!(v.notes & PQ_NOTE_WENT_SILENT) && v.score < 45, "one channel stops: %s %u",
          pq_state_name(v.worst), v.score);

    /* Two of three stop and the third carries on: whatever happened, the
     * band is not drowned. */
    pq_reset(&t);
    squall_usual(&t, 24);
    squall_nothing(&t, 1, 6, 0);
    squall_nothing(&t, 6, 6, 0);
    for (unsigned i = 0; i < 6; i++) {
        pq_observe(&t, &(pq_dwell_t){ .channel = 11, .dwell_ms = 350, .frames = 21,
                                      .busy_permil = 24, .peak_rssi = -50 });
    }
    pq_evaluate(&t, &camped, &v);
    CHECK(!(v.notes & PQ_NOTE_WENT_SILENT) && v.score < 45,
          "two channels stop and a third carries on: %s %u", pq_state_name(v.worst), v.score);

    /* The only busy channel in range stops, and there is nothing else to
     * compare it with: one router, unplugged. */
    pq_reset(&t);
    for (unsigned i = 0; i < 24; i++) {
        pq_observe(&t, &(pq_dwell_t){ .channel = 6, .dwell_ms = 350, .frames = 21,
                                      .busy_permil = 24, .peak_rssi = -50 });
        pq_observe(&t, &(pq_dwell_t){ .channel = 1, .dwell_ms = 350 });
        pq_observe(&t, &(pq_dwell_t){ .channel = 11, .dwell_ms = 350 });
    }
    squall_nothing(&t, 6, 6, 0);
    squall_nothing(&t, 1, 6, 0);
    squall_nothing(&t, 11, 6, 0);
    pq_evaluate(&t, &camped, &v);
    CHECK(!(v.notes & PQ_NOTE_WENT_SILENT) && v.score < 45,
          "the one busy channel stops, the rest were always empty: %s %u",
          pq_state_name(v.worst), v.score);

    /* Channels that were never busy have not gone anywhere. */
    pq_reset(&t);
    squall_nothing(&t, 1, 30, 0);
    squall_nothing(&t, 6, 30, 0);
    squall_nothing(&t, 11, 30, 0);
    pq_evaluate(&t, &camped, &v);
    CHECK(!(v.notes & PQ_NOTE_WENT_SILENT) && v.worst == PQ_STATE_QUIET && v.score == 0,
          "channels that were always empty: %s %u", pq_state_name(v.worst), v.score);

    /* Two empty visits are a pause. */
    pq_reset(&t);
    squall_usual(&t, 24);
    squall_nothing(&t, 1, 2, 0);
    squall_nothing(&t, 6, 2, 0);
    squall_nothing(&t, 11, 2, 0);
    pq_evaluate(&t, &camped, &v);
    CHECK(!(v.notes & PQ_NOTE_WENT_SILENT), "two empty visits each: %s %u",
          pq_state_name(v.worst), v.score);

    /* And it stops being news: a band that has been silent for a long time
     * is a quiet band. */
    pq_reset(&t);
    squall_usual(&t, 24);
    squall_nothing(&t, 1, 80, 0);
    squall_nothing(&t, 6, 80, 0);
    squall_nothing(&t, 11, 80, 0);
    pq_evaluate(&t, &camped, &v);
    CHECK(!(v.notes & PQ_NOTE_WENT_SILENT) && v.score == 0, "eighty empty visits later: %s %u",
          pq_state_name(v.worst), v.score);
}

void test_squall(void)
{
    test_squall_fix_fringe();
    test_squall_fix_went_silent();
    test_squall_overlap_is_not_a_jam();
    test_squall_a_jam_is_what_will_not_decode();
    test_squall_a_long_camp_is_not_a_jam();
    test_squall_broken_frames();
    banner("squall: busy, broken, or denied");
    pq_state_table_t t;
    pq_verdict_t v;
    pq_context_t camped = ctx_of(1000, true);

    /* Nothing observed. */
    pq_reset(&t);
    pq_evaluate(&t, &camped, &v);
    CHECK(v.notes & PQ_NOTE_FEW, "no data disclosed as such");
    CHECK_EQ(v.n_graded, 0);
    CHECK(strstr(v.headline, "Not enough") != NULL, "headline: %s", v.headline);

    /* One bad visit is a sample, not a finding. */
    pq_reset(&t);
    feed(&t, 1, dw(6, 300, 0, 0, 900));
    pq_evaluate(&t, &camped, &v);
    CHECK_EQ(v.n_graded, 0);
    CHECK(v.notes & PQ_NOTE_FEW, "one dwell cannot grade a channel");

    /* THE false positive every naive detector fails: a busy building. Loud AND
     * productive. It must read CONGESTED, never denial. */
    pq_reset(&t);
    for (uint8_t ch = 1; ch <= 11; ch += 5) {
        feed(&t, 5, dw(ch, 400, 400, 40, 700)); /* 1000 fps, very loud */
    }
    pq_evaluate(&t, &camped, &v);
    CHECK_EQ(v.worst, PQ_STATE_CONGESTED);
    CHECK_EQ(v.n_denial, 0);
    CHECK(v.score < 70, "a busy building is never an alarm (got %u)", v.score);
    CHECK(strstr(pq_state_advice(v.worst), "not an attack") != NULL,
          "advice says plainly it is not an attack");
    CHECK(strstr(v.headline, "Busy") != NULL, "headline: %s", v.headline);

    /* Quiet air: little energy, few frames. Honest about ambiguity. */
    pq_reset(&t);
    feed(&t, 5, dw(1, 400, 1, 0, 40));
    pq_evaluate(&t, &camped, &v);
    CHECK_EQ(v.worst, PQ_STATE_QUIET);
    CHECK_EQ(v.score, 0);
    CHECK(strstr(pq_state_advice(v.worst), "not hearing") != NULL,
          "QUIET admits it may be a deaf receiver");

    /* Healthy: energy and traffic in proportion. */
    pq_reset(&t);
    feed(&t, 5, dw(6, 400, 60, 3, 200));
    pq_evaluate(&t, &camped, &v);
    CHECK_EQ(v.worst, PQ_STATE_HEALTHY);
    CHECK_EQ(v.score, 0);

    /* THE detection: loud and barren, across the band, with senders suffering.
     * Energy family + spread family + retries. */
    pq_reset(&t);
    for (uint8_t ch = 1; ch <= 11; ch++) {
        /* 800 permil busy, almost nothing decoding, and what does decode is
         * mostly retransmission. */
        feed(&t, 5, dw(ch, 400, 2, 1, 820));
    }
    pq_evaluate(&t, &camped, &v);
    CHECK_EQ(v.worst, PQ_STATE_DENIAL);
    CHECK(v.n_denial >= 3, "denial seen across the band (%u)", v.n_denial);
    CHECK(v.families & PQ_FAM_ENERGY, "energy family");
    CHECK(v.families & PQ_FAM_SPREAD, "spread family");
    CHECK(v.score >= 70, "band-wide denial reaches the alarm (got %u)", v.score);
    CHECK(strstr(pq_state_advice(v.worst), "walk to it") != NULL,
          "advice makes it a physical search");

    /* THE cap: energy on ONE channel with no corroboration is a device, not an
     * attack, and must not reach the top. */
    pq_reset(&t);
    feed(&t, 6, dw(6, 400, 1, 0, 900));
    pq_evaluate(&t, &camped, &v);
    CHECK_EQ(v.n_denial, 1);
    CHECK(v.notes & PQ_NOTE_NARROW, "single-channel disclosed");
    CHECK(v.score <= 74, "one loud channel is capped (got %u)", v.score);
    CHECK(v.families == PQ_FAM_ENERGY, "energy only, no corroboration");
    CHECK(v.score <= 62, "energy alone is capped harder (got %u)", v.score);
    CHECK(v.worst != PQ_STATE_DENIAL,
          "and the WORD is downgraded too, not just the number (got %s)",
          pq_state_name(v.worst));
    CHECK(strstr(v.headline, "device") != NULL,
          "headline offers the innocent explanation: %s", v.headline);

    /* Degraded: usable but fighting - high retries, frames still flowing. */
    pq_reset(&t);
    feed(&t, 5, dw(6, 400, 100, 60, 300));
    pq_evaluate(&t, &camped, &v);
    CHECK_EQ(v.worst, PQ_STATE_DEGRADED);
    CHECK(v.retry_permil >= 500, "retry fraction computed (%u)", v.retry_permil);
    CHECK(v.families & PQ_FAM_RETRIES, "retry family");
    CHECK(v.score < 70, "retries alone do not prove denial");

    /* Hopping cannot tell "no frames" from "not listening", and its ceiling is
     * the harshest in Pharos for exactly that reason. */
    {
        pq_context_t hopping = ctx_of(71, false);
        pq_verdict_t hv;
        pq_reset(&t);
        for (uint8_t ch = 1; ch <= 11; ch++) {
            feed(&t, 5, dw(ch, 400, 2, 1, 820));
        }
        pq_evaluate(&t, &hopping, &hv);
        CHECK(hv.notes & PQ_NOTE_THIN, "thin sweep disclosed");
        CHECK(hv.score < 70, "hopping cannot claim denial (got %u)", hv.score);
        CHECK(pq_ceiling(&hopping) < pq_ceiling(&camped),
              "camping buys confidence");
        CHECK(pq_ceiling(&camped) < 100, "nothing here is certain");
    }

    /* Congestion and denial can coexist; the worst one is reported. */
    pq_reset(&t);
    feed(&t, 5, dw(1, 400, 500, 20, 700));  /* congested   */
    for (uint8_t ch = 6; ch <= 11; ch++) {
        feed(&t, 5, dw(ch, 400, 1, 1, 850)); /* denied      */
    }
    pq_evaluate(&t, &camped, &v);
    CHECK(v.n_congested >= 1, "congestion still counted (%u)", v.n_congested);
    CHECK(v.n_denial >= 3, "denial still counted (%u)", v.n_denial);
    CHECK_EQ(v.worst, PQ_STATE_DENIAL);

    /* Bounds: channel 0 and 15 are refused rather than corrupting the table. */
    pq_reset(&t);
    {
        pq_dwell_t bad;
        bad = dw(0, 400, 10, 0, 100);   pq_observe(&t, &bad);
        bad = dw(15, 400, 10, 0, 100);  pq_observe(&t, &bad);
        bad = dw(200, 400, 10, 0, 100); pq_observe(&t, &bad);
    }
    pq_evaluate(&t, &camped, &v);
    CHECK_EQ(v.n_graded, 0);

    /* NULLs are survivable. */
    {
        pq_dwell_t any = dw(6, 400, 10, 0, 100);
        pq_reset(NULL);
        pq_observe(NULL, &any);
        pq_observe(&t, NULL);
    }
    pq_evaluate(NULL, &camped, &v);
    pq_evaluate(&t, &camped, NULL);
    CHECK(true, "NULL arguments do not crash");

    /* Vocabulary: no state promises safety, and every one is explained. */
    for (int i = 0; i < PQ_STATE_COUNT; i++) {
        const char *nm = pq_state_name((pq_state_t)i);
        const char *ad = pq_state_advice((pq_state_t)i);
        CHECK(nm && *nm && ad && *ad, "state %d described", i);
        CHECK_BAND_WORD(nm);
        CHECK(strstr(ad, " is safe") == NULL, "advice never says safe");
    }
}

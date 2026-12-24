/* Host tests for HALO, the second design system.
 *
 * The same discipline test_style.c set for LUMEN, applied to what replaced
 * it: whether a thing fits on a circle is arithmetic, and arithmetic gets
 * proved on a laptop rather than discovered in a photograph. Four kinds of
 * claim are checked here.
 *
 *   THE CONTRACT. The domain accents are chrome and may never collide with
 *   the four frozen verdict colours. A refresh that made "Wi-Fi green" would
 *   put an instrument's identity in the palette that means "nothing to do
 *   here", and after that a green on the glass means two things.
 *
 *   THE ARCHETYPE. The whole point of deriving the face shape from the
 *   display contract is that a lens cannot get it wrong. So the derivation
 *   is tested against the exact shapes the twenty-one shipping lenses
 *   produce, including the two that caused real bugs - a closeness reading
 *   painted on the threat palette, and a full battery painted red.
 *
 *   THE GEOMETRY. Every band in the rhythm has to hold the text it is for,
 *   at the size it is set in, inside PR_SAFE_R. The chord table in the header
 *   is asserted so the comment cannot rot.
 *
 *   THE RULES THAT KEEP IT HONEST. An unsourced claim cannot be graded above
 *   LOW; a registry hit cannot be graded below MEDIUM; the evidence bar drops
 *   segments it cannot draw legibly rather than shrinking them all.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "pharos_catalogue.h"
#include "pharos_dial.h"
#include "pharos_halo.h"
#include "pharos_sight.h"
#include "pharos_hud.h"
#include "pharos_lens.h"
#include "pharos_round.h"
#include "pharos_style.h"
#include "pharos_tower.h"
#include "pharos_audio.h"
#include "test_support.h"

/* ---- the contract ----------------------------------------------------- */

static int chan_gap(uint32_t a, uint32_t b)
{
    const int dr = (int)((a >> 16) & 0xFF) - (int)((b >> 16) & 0xFF);
    const int dg = (int)((a >> 8) & 0xFF) - (int)((b >> 8) & 0xFF);
    const int db = (int)(a & 0xFF) - (int)(b & 0xFF);
    /* Rough perceptual distance. Not CIE anything - the question here is
     * "could somebody confuse these at arm's length on an AMOLED", and
     * weighted RGB answers that well enough to catch the drafts that matter.
     * Green is weighted hardest because the eye resolves it hardest. */
    return (int)sqrt((double)(2 * dr * dr + 4 * dg * dg + 3 * db * db));
}

static void test_accents_are_not_verdicts(void)
{
    banner("halo: an instrument's identity may not borrow a verdict colour");

    const uint32_t verdict[] = { PS_GOOD, PS_WARN, PS_HIGH, PS_BAD };
    const char *vname[] = { "GOOD", "WARN", "HIGH", "BAD" };

    for (int d = 0; d < PH_DOM_N; d++) {
        const uint32_t a = ph_domain_colour((ph_domain_t)d);
        for (unsigned v = 0; v < 4; v++) {
            const int gap = chan_gap(a, verdict[v]);
            CHECK(gap > 90,
                  "domain %s accent %06x is %d from verdict %s %06x - too close",
                  ph_domain_name((ph_domain_t)d), a, gap, vname[v], verdict[v]);
        }
    }

    /* And they have to be distinguishable from EACH OTHER, or the wayfinding
     * they exist for does not work. Eight marks that are eight shades of the
     * same blue is one mark. */
    for (int i = 0; i < PH_DOM_N; i++) {
        for (int j = i + 1; j < PH_DOM_N; j++) {
            const int gap = chan_gap(ph_domain_colour((ph_domain_t)i),
                                     ph_domain_colour((ph_domain_t)j));
            CHECK(gap > 40, "domains %s and %s are only %d apart",
                  ph_domain_name((ph_domain_t)i), ph_domain_name((ph_domain_t)j),
                  gap);
        }
    }
}

static void test_domain_is_read_off_the_id(void)
{
    banner("halo: the domain comes from the lens id, not from a second list");

    CHECK_EQ(ph_domain_of("wifi.watch"), PH_DOM_WIFI);
    CHECK_EQ(ph_domain_of("wifi.census"), PH_DOM_WIFI);
    CHECK_EQ(ph_domain_of("ble.vigil"), PH_DOM_BLE);
    CHECK_EQ(ph_domain_of("rf.rival"), PH_DOM_RF);
    CHECK_EQ(ph_domain_of("mic.whisper"), PH_DOM_AUDIO);
    CHECK_EQ(ph_domain_of("net.roster"), PH_DOM_NET);
    CHECK_EQ(ph_domain_of("train.footprint"), PH_DOM_TRAIN);
    CHECK_EQ(ph_domain_of("sys.audit"), PH_DOM_SYSTEM);
    CHECK_EQ(ph_domain_of("air.remoteid"), PH_DOM_AIR);

    /* An unknown prefix is the device talking about itself, which is the
     * honest answer and not a crash. */
    CHECK_EQ(ph_domain_of("quantum.tachyon"), PH_DOM_SYSTEM);
    CHECK_EQ(ph_domain_of(NULL), PH_DOM_SYSTEM);

    /* THE DOT IS THE DELIMITER AND A PREFIX MATCH WITHOUT IT IS A BUG.
     *
     * `wifiscanner` is not a Wi-Fi lens, it is a different tool whose name
     * starts with the same four bytes. A substring match here would put it
     * in the Wi-Fi family on the browse screen and under a sky-blue glyph,
     * which is a quiet lie about what the operator is holding. */
    CHECK_EQ(ph_domain_of("wifiscanner"), PH_DOM_SYSTEM);
    CHECK_EQ(ph_domain_of("wifi"), PH_DOM_SYSTEM);
    CHECK_EQ(ph_domain_of("systemic.thing"), PH_DOM_SYSTEM);
}

/* ---- the archetype ---------------------------------------------------- */

static struct pharos_lens_display mk(const char *big, bool has_score,
                                     uint8_t score, bool has_alert,
                                     uint8_t alert)
{
    struct pharos_lens_display d;
    memset(&d, 0, sizeof(d));
    snprintf(d.big, sizeof(d.big), "%s", big);
    d.has_score = has_score;
    d.score = score;
    d.has_alert = has_alert;
    d.alert = alert;
    return d;
}

static void test_archetype_is_derived_not_chosen(void)
{
    banner("halo: the face shape comes from the contract, so a lens cannot "
           "get it wrong");

    /* Watch: a score that IS a threat scale. Gauge, verdict colour. */
    struct pharos_lens_display w = mk("85", true, 85, false, 0);
    CHECK_EQ(ph_archetype_of(&w), PH_FACE_VERDICT);
    CHECK(ph_face_has_gauge(ph_archetype_of(&w)), "watch has a gauge");
    CHECK_EQ(ph_face_colour(PH_FACE_VERDICT, &w, PH_DOM_WIFI),
             ps_score_colour(85));

    /* Census: a score that is NOT a threat scale - it grades the neighbours'
     * routers, which is worth knowing and is not an attack on you. The gauge
     * is drawn in chrome and the AURA comes from the alert. This is the case
     * that made the home ring shout ALERT because somebody down the hall had
     * WPS switched on. */
    struct pharos_lens_display c = mk("58", true, 58, true, 1);
    CHECK_EQ(ph_archetype_of(&c), PH_FACE_GRADED);
    CHECK_EQ(ph_face_colour(PH_FACE_GRADED, &c, PH_DOM_WIFI),
             ps_alert_colour(1));

    /* THE TWO BUGS THIS ENUM EXISTS TO MAKE UNREPRESENTABLE.
     *
     * Locate's number is closeness to a transmitter you are deliberately
     * walking towards. Drawn on the threat palette it went RED as you got
     * nearer your own target. sys.audit's number is battery charge; at 100%
     * it painted alarm red. Both were a face deriving threat from a number
     * that was not threat. Here the archetype decides where colour comes
     * from, so neither can recur without this test failing. */
    struct pharos_lens_display loc = mk("92", true, 92, true, 0);
    CHECK_EQ(ph_archetype_of(&loc), PH_FACE_GRADED);
    CHECK(ph_face_colour(PH_FACE_GRADED, &loc, PH_DOM_WIFI) != PS_BAD,
          "walking TOWARD your own target must not paint the glass red");

    struct pharos_lens_display batt = mk("100", true, 100, true, 0);
    CHECK(ph_face_colour(PH_FACE_GRADED, &batt, PH_DOM_SYSTEM) != PS_BAD,
          "a full battery must not paint the glass red");

    /* Roster: a count. No score, so no gauge at all - drawing one was the
     * lie, because the arc was claiming to measure an inventory. */
    struct pharos_lens_display r = mk("11", false, 0, false, 0);
    CHECK_EQ(ph_archetype_of(&r), PH_FACE_COUNT);
    CHECK(!ph_face_has_gauge(ph_archetype_of(&r)), "a count has no gauge");

    /* Ring: a selection. `11 of 16` is not a count and must not be rounded
     * up to one - the half this refuses to ignore is what makes it a
     * selection. */
    struct pharos_lens_display ring = mk("11 of 16", false, 0, false, 0);
    CHECK_EQ(ph_archetype_of(&ring), PH_FACE_STATE);

    /* Ward with nothing chosen, Probe listening: states, not numbers.
     *
     * Note which field this reads. `big` is sixteen bytes and holds the
     * METRIC - "0 / 60", "11" - while the sentence an operator reads as the
     * verdict is `band`, which is twenty-four. Deriving the archetype from
     * `band` would have been the obvious mistake: every face has a band, so
     * every face would have looked like a state. */
    struct pharos_lens_display ward = mk("--", false, 0, false, 0);
    snprintf(ward.band, sizeof(ward.band), "no network chosen");
    CHECK_EQ(ph_archetype_of(&ward), PH_FACE_STATE);

    /* A count is not coloured by alarm it does not have: counting eleven
     * devices is neither good news nor bad. Colouring it green taught people
     * Roster had cleared the room, when it had only finished counting. */
    CHECK_EQ(ph_face_colour(PH_FACE_COUNT, &r, PH_DOM_NET),
             ph_domain_colour(PH_DOM_NET));

    /* ...but a count whose lens DOES raise an alert still shows it. Vigil
     * counts tags and means it when one is following you. */
    struct pharos_lens_display v = mk("6", false, 0, true, 3);
    CHECK_EQ(ph_face_colour(PH_FACE_COUNT, &v, PH_DOM_BLE), ps_alert_colour(3));

    CHECK_EQ(ph_archetype_of(NULL), PH_FACE_STATE);
}

/* ---- the rhythm ------------------------------------------------------- */

static void test_every_band_holds_its_text(void)
{
    banner("halo: every band in the rhythm fits the chord it sits on");

    /* The chord table quoted in pharos_halo.h, asserted so that it cannot
     * rot into a comment nobody believes. */
    const struct { int16_t dy; int16_t chord; } k[] = {
        { -196, 216 }, { -150, 333 }, { -112, 388 }, { -72, 424 },
        {    0, 448 }, {   64, 429 }, {  112, 388 }, { 152, 329 },
        {  192, 230 },
    };
    for (unsigned i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        const int16_t got = (int16_t)(pr_chord_halfwidth(PR_SAFE_R, k[i].dy) * 2);
        CHECK(abs(got - k[i].chord) <= 2,
              "chord at dy=%d is %d, the header says %d",
              k[i].dy, got, k[i].chord);
    }

    /* Each band, with the longest string it is specified to hold and the
     * type step it is set in. These are not guesses - they are the widest
     * values the shipping lenses actually produce, which is the measurement
     * the old face skipped and paid for with SENTINEL written through its
     * own headline. */
    const struct {
        int16_t dy;
        ps_type_t t;
        unsigned chars;
        const char *what;
    } band[] = {
        { PH_Y_CHARGE,   PS_TYPE_LABEL,  5, "charge: '100%'" },
        { PH_Y_IDENT,    PS_TYPE_TITLE, 10, "lens name: 'FOOTPRINT'" },
        { PH_Y_SIM,      PS_TYPE_LABEL, 16, "drill banner" },
        { PH_Y_HERO,     PS_TYPE_HERO,  14, "verdict: 'BUSY AIRSPACE'" },
        { PH_Y_METRIC,   PS_TYPE_METRIC, 3, "the number" },
        { PH_Y_WHY,      PS_TYPE_LABEL, 20, "one finding" },
        { PH_Y_ACTION,   PS_TYPE_LABEL, 22, "what to do" },
        { PH_Y_FOOT,     PS_TYPE_MICRO,  8, "page pips" },
    };
    for (unsigned i = 0; i < sizeof(band) / sizeof(band[0]); i++) {
        /* MEASURED WITH THE BAND RULE, NOT THE CHORD.
         *
         * ps_capacity answers against a radius, and the caller then has to
         * decide which radius - the glass, or the gauge's inner edge. Both
         * are wrong somewhere: the glass lets text run under the track, and
         * the inner edge throws away the bottom of the panel where the track
         * is not drawn. The action line, which lives in the notch, measures
         * 9 characters by the second rule and 23 by the truth. */
        const unsigned cap = ph_band_capacity(band[i].t, band[i].dy);
        CHECK(cap >= band[i].chars,
              "%s needs %u chars at dy=%d, the band allows %u",
              band[i].what, band[i].chars, band[i].dy, cap);
    }

    /* THE BANDS MAY NOT OVERLAP, AND THAT IS NOT OBVIOUS BY INSPECTION.
     *
     * LUMEN's drill banner sat at CONTEXT-30, which put its top edge at -130
     * while a full-height activity bar reached -127. They touched on the
     * Footprint render. The banner is the one thing on this device that must
     * never be ambiguous, so HALO gives it a reserved band - and this check
     * is what keeps it reserved. */
    const int16_t pulse_bottom = (int16_t)(PH_Y_PULSE + PH_PULSE_H / 2);
    const int16_t sim_top = (int16_t)(PH_Y_SIM - PS_TYPE_PX[PS_TYPE_LABEL]);
    CHECK(sim_top > pulse_bottom,
          "the drill banner's top (%d) is inside the pulse (bottom %d)",
          sim_top, pulse_bottom);

    const int16_t ev_bottom = (int16_t)(PH_Y_EVIDENCE + PH_EV_H / 2);
    const int16_t evlabel_top =
        (int16_t)(PH_Y_EVLABEL - PS_TYPE_PX[PS_TYPE_LABEL] / 2);
    CHECK(evlabel_top >= ev_bottom,
          "the evidence labels (%d) overlap their own bar (%d)",
          evlabel_top, ev_bottom);
}

static void test_the_pulse_fits_and_is_never_invisible(void)
{
    banner("halo: the pulse spans its band, and a quiet second still draws");

    int16_t x, y, w, h, minx = 32767, maxx = -32768;
    for (unsigned i = 0; i < PHAROS_DISP_HISTORY; i++) {
        CHECK(ph_pulse_bar(i, PHAROS_DISP_HISTORY, 0, PR_CX, PH_Y_PULSE + PR_CY,
                           &x, &y, &w, &h),
              "bar %u of %u does not fit", i, (unsigned)PHAROS_DISP_HISTORY);
        if (x < minx) { minx = x; }
        if (x + w > maxx) { maxx = (int16_t)(x + w); }

        /* A QUIET SECOND DRAWS A STUB, NOT NOTHING.
         *
         * Sixteen seconds of nothing drawn as nothing is a blank patch of
         * glass, and a blank patch of glass cannot be told from a component
         * that failed to render. "Is it frozen?" was a real question asked of
         * the face before this one. */
        CHECK(h >= PH_PULSE_MIN_H, "a quiet bar is %d high - invisible", h);
    }
    CHECK(maxx - minx <= PH_PULSE_W, "the pulse spans %d, its band is %d",
          maxx - minx, PH_PULSE_W);

    /* Both edges clear the glass at this band. */
    CHECK((int16_t)(PR_CX - pr_chord_halfwidth(PR_SAFE_R, PH_Y_PULSE)) < minx,
          "the pulse's left edge is off the glass");
    CHECK((int16_t)(PR_CX + pr_chord_halfwidth(PR_SAFE_R, PH_Y_PULSE)) > maxx,
          "the pulse's right edge is off the glass");

    /* A full bar fills the band and grows UPWARD from the baseline. */
    ph_pulse_bar(0, PHAROS_DISP_HISTORY, 255, PR_CX, PH_Y_PULSE + PR_CY,
                 &x, &y, &w, &h);
    CHECK_EQ(h, PH_PULSE_H);

    int16_t y_quiet, h_quiet;
    ph_pulse_bar(0, PHAROS_DISP_HISTORY, 0, PR_CX, PH_Y_PULSE + PR_CY,
                 &x, &y_quiet, &w, &h_quiet);
    CHECK_EQ(y + h, y_quiet + h_quiet); /* a common baseline */

    /* More bars than the band holds is a refusal, not a squeeze. A clamped
     * bar stacks on its neighbour and reads as one tall event that never
     * happened. */
    CHECK(!ph_pulse_bar(0, 64, 128, PR_CX, PH_Y_PULSE + PR_CY, &x, &y, &w, &h),
          "64 bars should not fit and should say so");
}

/* ---- the evidence bar -------------------------------------------------- */

static void test_evidence_bar_weights_and_drops(void)
{
    banner("halo: segment width is contribution, and what cannot be read is "
           "dropped rather than shrunk");

    const int16_t avail = (int16_t)(pr_chord_halfwidth(PH_INNER_R, PH_Y_EVIDENCE) * 2);
    ph_ev_seg_t seg[PH_EV_MAX];
    unsigned dropped = 0;

    /* Watch's four families with a realistic spread. */
    const uint8_t weight[4] = { 34, 6, 30, 0 };
    const ph_conf_t conf[4] = { PH_CONF_HIGH, PH_CONF_LOW, PH_CONF_HIGH,
                                PH_CONF_MED };
    unsigned n = ph_ev_layout(weight, 4, 0x07, conf, avail, seg, PH_EV_MAX,
                              &dropped);
    CHECK(n > 0, "the bar drew nothing at %d px", avail);

    /* The bar spans its full track: a bar that stops short reads as a
     * progress meter, which it is not. */
    const int16_t left = seg[0].x;
    const int16_t right = (int16_t)(seg[n - 1].x + seg[n - 1].w);
    CHECK_EQ(right - left, avail);
    CHECK_EQ(left, (int16_t)(PR_CX - avail / 2));

    /* Order is lit-first, then strongest-first. The heaviest family leads. */
    CHECK_EQ(seg[0].family, 0);
    CHECK(seg[0].w >= seg[1].w, "the heavier family gets the wider segment");

    /* No segment is below the floor, ever. Below it a segment cannot hold a
     * label and cannot be touched, and a mark the operator can neither read
     * nor interrogate is worse than one that is not there. */
    for (unsigned i = 0; i < n; i++) {
        CHECK(seg[i].w >= PH_EV_MIN_W, "segment %u is %d px - unreadable",
              i, seg[i].w);
        CHECK(ps_touchable(seg[i].w, PH_EV_H + PS_TYPE_PX[PS_TYPE_LABEL]) ||
              seg[i].w >= PR_TOUCH_MIN,
              "segment %u is %d px wide - a fingertip is %d",
              i, seg[i].w, PR_TOUCH_MIN);
    }

    /* A family that did NOT fire is still laid out, because "shape never
     * fired" is most of why a verdict stayed low, and an evidence display
     * that shows only what fired cannot say it. That was the one genuinely
     * good thing about the four fixed chips and it is kept. */
    bool saw_unlit = false;
    for (unsigned i = 0; i < n; i++) {
        if (!seg[i].lit) {
            saw_unlit = true;
        }
    }
    CHECK(saw_unlit, "the bar hides the families that did not fire");

    /* A narrow track drops the weakest and SAYS SO, rather than shrinking
     * everything until nothing is legible - which is what a naive
     * proportional layout does and is how instrument panels become
     * unreadable. */
    n = ph_ev_layout(weight, 4, 0x0F, conf, 100, seg, PH_EV_MAX, &dropped);
    CHECK(n >= 1 && n <= 2, "a 100 px track took %u segments", n);
    CHECK_EQ(dropped, 4 - n);
    for (unsigned i = 0; i < n; i++) {
        CHECK(seg[i].w >= PH_EV_MIN_W, "a dropped-down segment is still legible");
    }

    /* Nothing fired at all: equal shares, because weighting by zero would
     * put the whole bar on whichever family happened to be first. */
    const uint8_t zero[4] = { 0, 0, 0, 0 };
    n = ph_ev_layout(zero, 4, 0x00, conf, avail, seg, PH_EV_MAX, &dropped);
    CHECK(n > 1, "a quiet bar still shows its families");
    for (unsigned i = 1; i < n; i++) {
        CHECK(abs(seg[i].w - seg[0].w) <= 1,
              "a quiet bar is not in equal shares (%d vs %d)",
              seg[i].w, seg[0].w);
    }

    /* Degenerate inputs answer, they do not crash. */
    CHECK_EQ(ph_ev_layout(weight, 4, 0x0F, conf, 0, seg, PH_EV_MAX, &dropped), 0);
    CHECK_EQ(ph_ev_layout(NULL, 0, 0, NULL, avail, seg, PH_EV_MAX, &dropped), 0);
    CHECK_EQ(ph_ev_layout(weight, 4, 0x0F, conf, avail, NULL, 0, &dropped), 0);
}

/* ---- confidence -------------------------------------------------------- */

static void test_confidence_cannot_overclaim(void)
{
    banner("halo: an unsourced claim cannot be graded above LOW");

    /* The rule that makes a grade mean anything. Without it the grade is a
     * number an author typed next to a guess. */
    CHECK(ph_conf_legal(PH_CONF_LOW, PH_SRC_OBSERVED), "observed+LOW is fine");
    CHECK(!ph_conf_legal(PH_CONF_MED, PH_SRC_OBSERVED),
          "an observation we cannot source is not MEDIUM confidence");
    CHECK(!ph_conf_legal(PH_CONF_HIGH, PH_SRC_OBSERVED), "nor HIGH");
    CHECK(!ph_conf_legal(PH_CONF_HIGH, PH_SRC_NONE), "nor unsourced at all");

    /* ...and the other failure, which is the one that HIDES findings: a row
     * that IS in the registry, graded LOW, is filtered out by an operator's
     * default floor and never seen. */
    CHECK(!ph_conf_legal(PH_CONF_LOW, PH_SRC_IEEE),
          "a registry hit graded LOW would be filtered away");
    CHECK(ph_conf_legal(PH_CONF_HIGH, PH_SRC_IEEE), "registry+HIGH is fine");
    CHECK(ph_conf_legal(PH_CONF_MED, PH_SRC_IEEE),
          "an ODM block consistent with a vendor is MEDIUM");
    CHECK(ph_conf_legal(PH_CONF_HIGH, PH_SRC_STANDARD),
          "a field decoded from a published standard is HIGH");

    CHECK(!ph_conf_legal(PH_CONF_N, PH_SRC_IEEE), "out of range is not legal");
    CHECK(!ph_conf_legal(PH_CONF_HIGH, PH_SRC_N), "out of range is not legal");
}

static void test_low_confidence_is_a_different_mark(void)
{
    banner("halo: LOW is drawn as a different kind of mark, not a fainter one");

    /* The first draft ran 100/60/25 percent fills. On an AMOLED at arm's
     * length a 25% fill and a 60% fill are the same grey, and asking
     * somebody to tell two greys apart to learn whether the device is sure
     * is not a confidence display. */
    CHECK(ph_conf_outline_only(PH_CONF_LOW), "LOW is an outline");
    CHECK(!ph_conf_outline_only(PH_CONF_MED), "MEDIUM is filled");
    CHECK(!ph_conf_outline_only(PH_CONF_HIGH), "HIGH is filled");
    CHECK(ph_conf_fill_pct(PH_CONF_HIGH) > ph_conf_fill_pct(PH_CONF_MED) + 25,
          "HIGH and MEDIUM must not be two similar greys (%u vs %u)",
          ph_conf_fill_pct(PH_CONF_HIGH), ph_conf_fill_pct(PH_CONF_MED));
}

static void test_the_filter_defaults_closed_enough(void)
{
    banner("halo: the alert filter ships at MEDIUM, and it is a floor");

    /* A detector shipped wide open teaches its operator to ignore it in the
     * first hour, and then the one real finding arrives into a habit of
     * dismissal. Somebody who wants everything can ask; nobody can un-learn
     * the habit. */
    CHECK_EQ(PH_FILTER_DEFAULT, PH_CONF_MED);

    CHECK(ph_alert_passes(PH_CONF_HIGH, PH_CONF_MED), "HIGH passes a MED floor");
    CHECK(ph_alert_passes(PH_CONF_MED, PH_CONF_MED), "MED passes a MED floor");
    CHECK(!ph_alert_passes(PH_CONF_LOW, PH_CONF_MED), "LOW does not");
    CHECK(ph_alert_passes(PH_CONF_LOW, PH_CONF_LOW),
          "an operator who lowers the floor sees everything");
    CHECK(!ph_alert_passes(PH_CONF_MED, PH_CONF_HIGH),
          "an operator who raises it sees only the registry");

    /* A filter value from stale NVS must not open the gate. */
    CHECK(!ph_alert_passes(PH_CONF_LOW, (ph_conf_t)99),
          "a corrupt stored filter falls back to the default, not to wide open");
}

/* ---- glyphs ------------------------------------------------------------ */

static void test_glyphs_stay_in_their_box(void)
{
    banner("halo: every glyph stroke stays inside the mark it is drawn in");

    const char *ids[] = { "wifi.watch", "ble.vigil", "rf.rival", "mic.whisper",
                          "net.roster", "air.remoteid", "train.footprint",
                          "sys.audit", "nonsense" };

    for (unsigned k = 0; k < sizeof(ids) / sizeof(ids[0]); k++) {
        const ph_glyph_t *g = ph_glyph_of(ids[k]);
        CHECK(g != NULL, "%s has no glyph", ids[k]);
        CHECK(g->n > 0 && g->n <= PH_GLYPH_MAX, "%s has %u strokes", ids[k],
              g ? g->n : 0);

        /* The identity row sits at PH_Y_IDENT, left of the lens name. Check
         * the mark there, at the size it is actually drawn. */
        const int16_t cx = PR_CX - 90, cy = PR_CY + PH_Y_IDENT;
        for (unsigned i = 0; i < g->n; i++) {
            int16_t x0, y0, x1, y1;
            CHECK(ph_glyph_stroke(g, i, cx, cy, PH_GLYPH_SIZE,
                                  &x0, &y0, &x1, &y1),
                  "%s stroke %u did not place", ids[k], i);

            /* Inside its own box... */
            const int16_t half = PH_GLYPH_SIZE / 2 + 1;
            CHECK(abs(x0 - cx) <= half && abs(x1 - cx) <= half &&
                  abs(y0 - cy) <= half && abs(y1 - cy) <= half,
                  "%s stroke %u escapes its box", ids[k], i);

            /* ...and inside the glass. A mark drawn off the panel is the
             * same bug as text drawn off the panel, and the only reason it
             * has never happened is that there were no marks. */
            CHECK(pr_radius_of(x0, y0) <= PR_SAFE_R &&
                  pr_radius_of(x1, y1) <= PR_SAFE_R,
                  "%s stroke %u escapes the glass", ids[k], i);
        }
        CHECK(!ph_glyph_stroke(g, g->n, cx, cy, PH_GLYPH_SIZE,
                               &(int16_t){ 0 }, &(int16_t){ 0 },
                               &(int16_t){ 0 }, &(int16_t){ 0 }),
              "%s: stroke past the end should refuse", ids[k]);
    }

    /* A SYMMETRIC MARK MUST STAY SYMMETRIC AFTER SCALING.
     *
     * Truncation towards zero shortens the negative half of a stroke pair by
     * a pixel and lengthens nothing, so a centred glyph leans left. It is
     * invisible in a unit test that only checks bounds and obvious on glass
     * at 26 px, which is the wrong order to find it in. */
    const ph_glyph_t *w = ph_glyph_of("wifi.watch");
    int16_t ax0, ay0, ax1, ay1;
    ph_glyph_stroke(w, 0, 0, 0, PH_GLYPH_SIZE, &ax0, &ay0, &ax1, &ay1);
    int16_t bx0, by0, bx1, by1;
    ph_glyph_stroke(w, 2, 0, 0, PH_GLYPH_SIZE, &bx0, &by0, &bx1, &by1);
    CHECK_EQ(ax0, -bx1); /* the Wi-Fi arc's two outer strokes mirror */
    CHECK_EQ(ay0, by1);
}

/* ---- the beam ---------------------------------------------------------- */

static void test_the_beam_points_where_it_should(void)
{
    banner("halo: the beam points at the watch holding the radio");

    /* Steady state: it sits on its dot. Dot 0 is at the notch's trailing
     * edge, not at 12 o'clock - the watches describe the same 270 degrees
     * the gauge does, and the bottom of the rim stays clear for the clock
     * and the charge, which have nowhere else to go on this panel. */
    CHECK_NEAR(ph_beam_deg(0, 0, 6, 0), (double)PH_DOT_START, 0.01);
    CHECK_NEAR(ph_beam_deg(5, 5, 6, 0),
               (double)PH_DOT_START + (double)PH_DOT_SWEEP, 0.01);

    /* AND THE DOTS MUST CLEAR THE TALLY, NOT ONLY THE NOTCH.
     *
     * The first fix moved them off the clock and onto the counters: at
     * r=178 the gauge's end bearings are dy=+126, dx=+-126, which is the
     * lower row of the tally. Checking "not in the notch" could never have
     * caught that, because the collision was with content the notch rule
     * knows nothing about. The dots now span 200 degrees about the top, so
     * no dot may fall below the tally's lowest row. */
    for (unsigned n = 2; n <= 16; n++) {
        for (unsigned i = 0; i < n; i++) {
            const pr_point_t p = pr_polar(PD_RING_DOT_R, ph_beam_deg(i, i, n, 0));
            const int16_t dy = (int16_t)(p.y - PR_CY);
            CHECK(dy < 120,
                  "with %u watches, dot %u sits at dy=%d, on the tally",
                  n, i, dy);
        }
    }

    /* NO WATCH DOT MAY LAND IN THE NOTCH. That is what the notch is for. */
    for (unsigned n = 2; n <= 16; n++) {
        for (unsigned i = 0; i < n; i++) {
            float d = ph_beam_deg(i, i, n, 0);
            while (d >= 360.0f) { d -= 360.0f; }
            CHECK(!ph_in_notch(d) || d == (float)PH_NOTCH_LO ||
                  d == (float)PH_NOTCH_HI,
                  "with %u watches, dot %u lands at %.1f - inside the notch, "
                  "on top of the clock", n, i, (double)d);
        }
    }
    CHECK_EQ(ph_beam_opa(0, 0, 0), 255);
    CHECK_EQ(ph_beam_opa(2, 2, 9999), 255);

    /* A handover starts at the old dot and ends at the new one. */
    const float a = ph_beam_deg(0, 3, 6, 0);
    const float b = ph_beam_deg(0, 3, 6, PH_BEAM_SWEEP_MS);
    CHECK_NEAR(a, ph_beam_deg(0, 0, 6, 0), 0.01);
    CHECK_NEAR(b, ph_beam_deg(3, 3, 6, 0), 0.01);
    CHECK(b > a, "the beam travels toward the new watch");

    /* Monotone across the sweep: it never backs up, which would read as a
     * glitch rather than a handover. */
    float prev = a;
    for (uint32_t t = 0; t <= PH_BEAM_SWEEP_MS; t += 25) {
        const float cur = ph_beam_deg(0, 3, 6, t);
        CHECK(cur >= prev - 0.01f, "the beam went backwards at t=%u", t);
        prev = cur;
    }

    /* It DIMS through the transit, so it does not read as illuminating the
     * watches it crosses - which is the exact claim the faded-dot scheme
     * exists to avoid making. */
    CHECK(ph_beam_opa(0, 3, PH_BEAM_SWEEP_MS / 2) < 160,
          "the beam stays bright through the handover");
    CHECK_EQ(ph_beam_opa(0, 3, PH_BEAM_SWEEP_MS), 255);

    /* ...and past the sweep it has arrived, however late the tick is. */
    CHECK_NEAR(ph_beam_deg(0, 3, 6, 999999), b, 0.01);

    /* Degenerate ring sizes answer rather than divide by zero. */
    CHECK_NEAR(ph_beam_deg(0, 0, 0, 0), 0.0, 0.01);
    /* One watch has no arc to spread along, so it sits at the notch edge
     * where dot 0 always sits - not at 12 o'clock. A single dot drawn
     * somewhere the ring never otherwise reaches reads as a different kind
     * of mark. */
    CHECK_NEAR(ph_beam_deg(0, 0, 1, 0),
               (double)PH_DOT_START + (double)PH_DOT_SWEEP / 2.0, 0.01);
    CHECK_NEAR(ph_beam_deg(9, 9, 3, 0), ph_beam_deg(0, 0, 3, 0), 0.01);

    /* The beam's reach stays on the glass at its widest. */
    for (unsigned i = 0; i < 11; i++) {
        const float deg = ph_beam_deg(i, i, 11, 0);
        for (int e = -1; e <= 1; e += 2) {
            const pr_point_t p =
                pr_polar(PH_BEAM_R1, deg + (float)e * PH_BEAM_WIDTH_DEG / 2.0f);
            CHECK(pr_radius_of(p.x, p.y) <= PR_SAFE_R,
                  "the beam's edge escapes the glass at dot %u", i);
        }
    }
}

static void test_the_gauge_and_its_ceiling(void)
{
    banner("halo: the ceiling is an arc, and it is inside the track");

    /* LUMEN drew the ceiling as a TICK, and three different people read it
     * as "the score should be here". It is a range - everything past it was
     * unreachable - so HALO draws it as one, on its own hairline inside the
     * track. Inside, not on: a mark on the track competes with the score. */
    CHECK(PH_CEIL_R < PH_RING_R - PH_RING_W / 2,
          "the ceiling hairline (%d) is inside the score track (%d..%d)",
          PH_CEIL_R, PH_RING_R - PH_RING_W / 2, PH_RING_R + PH_RING_W / 2);
    CHECK(PH_RING_R + PH_RING_W / 2 <= PR_SAFE_R,
          "the score track's outer edge escapes the glass");

    /* Content on a gauge page is budgeted against the TRACK, not the glass.
     * Fitted against PR_SAFE_R, the outer two evidence chips sat on top of
     * the arc - that shipped. */
    CHECK(PH_INNER_R < PH_CEIL_R,
          "working radius %d is not inside the ceiling hairline %d",
          PH_INNER_R, PH_CEIL_R);
}

static void test_the_track_is_not_the_glass(void)
{
    banner("halo: content is checked against the gauge track, not only the "
           "edge of the panel");

    /* THE REGRESSION THIS EXISTS FOR, AND IT IS MINE.
     *
     * HALO's first draft put a status rail at dy=-200 carrying the charge.
     * It clears the GLASS comfortably - the chord there is 202 px and "100%"
     * needs 40 - and the first version of this test checked exactly that and
     * passed. It sits at radius 208, which is square inside a track drawn
     * from 199 to 213. The identical mistake had already shipped twice in
     * LUMEN. A test that checks text against the panel edge and not against
     * the arc drawn 18 px inside it will keep passing it. */
    CHECK(!ph_box_clears_gauge(0, -200, 40, PS_TYPE_PX[PS_TYPE_LABEL]),
          "a rail at dy=-200 is inside the track and must be refused");

    /* ...and where the charge actually went: the notch the gauge leaves
     * open at the bottom. */
    CHECK(ph_box_clears_gauge(0, PH_Y_CHARGE, 40, PS_TYPE_PX[PS_TYPE_LABEL]),
          "the charge readout in the notch must be accepted");

    /* THE ARC'S ENDS STILL DO NOT WORK, AND THE CORNER IS WHY.
     *
     * A horizontal box 30 degrees off the top clears on its near edge and
     * fouls on its far corner. A centre-point or edge-midpoint test passes
     * it; this one must not. */
    CHECK(!ph_box_clears_gauge(104, -180, 40, PS_TYPE_PX[PS_TYPE_LABEL]),
          "the arc's end still has no room, and the corner is the reason");

    /* Every band in the rhythm, at the widest content it is specified to
     * carry, against the track rather than the glass. */
    const struct { int16_t dy; ps_type_t t; unsigned chars; const char *what; } b[] = {
        { PH_Y_SIM,     PS_TYPE_LABEL,  16, "drill banner" },
        { PH_Y_HERO,    PS_TYPE_HERO,   14, "verdict word" },
        { PH_Y_METRIC,  PS_TYPE_METRIC,  3, "the number" },
        { PH_Y_WHY,     PS_TYPE_LABEL,  20, "one finding" },
        { PH_Y_ACTION,  PS_TYPE_LABEL,  22, "what to do" },
        { PH_Y_FOOT,    PS_TYPE_MICRO,   8, "page pips" },
        { PH_Y_CHARGE,  PS_TYPE_LABEL,   5, "charge" },
    };
    for (unsigned i = 0; i < sizeof(b) / sizeof(b[0]); i++) {
        const int16_t w = ps_text_w(b[i].t, b[i].chars);
        CHECK(ph_box_clears_gauge(0, b[i].dy, w, PS_TYPE_PX[b[i].t]),
              "%s (%d x %d at dy=%d) fouls the track or the glass",
              b[i].what, w, PS_TYPE_PX[b[i].t], b[i].dy);
    }

    /* THE IDENTITY ROW IS A GROUP, AND THE GROUP IS WHAT IS DRAWN.
     *
     * Testing the lens name alone understates it by the glyph and its gap -
     * 36 px, which is exactly the margin this band did not have. Measure the
     * thing that goes on the glass, not the largest piece of it. */
    const int16_t ident_w = (int16_t)(PH_GLYPH_SIZE + PH_IDENT_GAP +
                                      ps_text_w(PS_TYPE_TITLE, 10));
    CHECK(ph_box_clears_gauge(0, PH_Y_IDENT, ident_w, PS_TYPE_PX[PS_TYPE_TITLE]),
          "the identity group (%d px) fouls the track at dy=%d",
          ident_w, PH_Y_IDENT);

    /* The pulse is the widest thing on the face; check its corners too. */
    CHECK(ph_box_clears_gauge(0, PH_Y_PULSE, PH_PULSE_W, PH_PULSE_H),
          "the pulse fouls the track");

    /* The evidence bar is budgeted against PH_INNER_R, so it must clear. */
    const int16_t ev = (int16_t)(pr_chord_halfwidth(PH_INNER_R, PH_Y_EVIDENCE) * 2);
    CHECK(ph_box_clears_gauge(0, PH_Y_EVIDENCE, ev, PH_EV_H),
          "the evidence bar fouls the track");

    /* The notch itself: straight down is in it, straight up is not, and a
     * negative bearing is normalised rather than silently mis-answered. */
    CHECK(ph_in_notch(180.0f), "straight down is the notch");
    CHECK(ph_in_notch((float)PH_NOTCH_LO), "the notch includes its edges");
    CHECK(ph_in_notch((float)PH_NOTCH_HI), "the notch includes its edges");
    CHECK(!ph_in_notch(0.0f), "straight up is the arc");
    CHECK(!ph_in_notch(90.0f), "the right-hand side is the arc");
    CHECK(!ph_in_notch(-10.0f), "a negative bearing is 350, not the notch");
    CHECK(!ph_in_notch(710.0f), "a bearing past 360 is normalised");
    CHECK(ph_in_notch(540.0f), "540 is 180 and is the notch");
}

static void test_a_long_line_steps_down_before_it_is_cut(void)
{
    banner("halo: a line that will not fit is set smaller before it is cut");

    char out[80];
    bool whole = false;

    /* The exact string whose truncation cost the operator the half that says
     * what to DO. It is 40 characters; the action band holds 22 at
     * PS_TYPE_LABEL and 25 at PS_TYPE_MICRO, so it still has to be cut -
     * but it is cut VISIBLY, at the end, with an ellipsis, and the caller is
     * told. The old interface cut it silently and returned nothing. */
    ps_type_t t = ph_fit_line("Broad, spoofed deauth. Preserve the log.",
                              PH_Y_ACTION, PH_BAND, PS_TYPE_LABEL,
                              PS_TYPE_MICRO, out, sizeof(out), &whole);
    CHECK(!whole, "that line does not fit and the caller must be told");
    CHECK_EQ(t, PS_TYPE_MICRO);
    CHECK(strlen(out) >= 3 && strcmp(out + strlen(out) - 3, "...") == 0,
          "a cut line must END in an ellipsis, so the reader can see it: %s",
          out);
    CHECK(strncmp(out, "Broad, spoofed", 14) == 0, "the front survives: %s", out);

    /* A line that fits at the largest step is NOT shrunk. Stepping down when
     * there is room would make every short string tiny for no reason. */
    t = ph_fit_line("QUIET", PH_Y_WHY, PH_BAND, PS_TYPE_LABEL, PS_TYPE_MICRO,
                    out, sizeof(out), &whole);
    CHECK(whole, "a short line fits");
    CHECK_EQ(t, PS_TYPE_LABEL);
    CHECK(strcmp(out, "QUIET") == 0, "and is not touched");

    /* A line that fits only at the smaller step gets the smaller step and
     * keeps every character. This is the case that matters, and it is real
     * engine vocabulary: Watch's "unprotected, MFP offered" is 24 characters
     * against a why band that holds 22 at PS_TYPE_LABEL. Before this it was
     * cut to "unprotected, MFP offe" - which inverts the finding, because
     * the half that was dropped is the half that says the network had
     * protection available and the frame did not use it. */
    t = ph_fit_line("unprotected, MFP offered", PH_Y_ACTION, PH_BAND,
                    PS_TYPE_LABEL, PS_TYPE_MICRO, out, sizeof(out), &whole);
    CHECK(whole, "24 characters must survive at the smaller step");
    CHECK_EQ(t, PS_TYPE_MICRO);
    CHECK(strcmp(out, "unprotected, MFP offered") == 0, "whole: %s", out);

    /* ...and one that already fits at the larger step is left there.
     *
     * Both of these are 24 characters. The action band holds 23 at
     * PS_TYPE_LABEL and the why band holds 26, so the SAME string steps
     * down on one row and not on the other - which is the entire reason
     * this is a function of dy and not a constant. */
    t = ph_fit_line("unprotected, MFP offered", PH_Y_WHY, PH_BAND,
                    PS_TYPE_LABEL, PS_TYPE_MICRO, out, sizeof(out), &whole);
    CHECK(whole && t == PS_TYPE_LABEL,
          "24 characters fit the why band as-is");

    /* Degenerate inputs answer rather than crash or invent. */
    CHECK_EQ(ph_fit_line(NULL, 0, PH_BAND, PS_TYPE_HERO, PS_TYPE_MICRO, out,
                         sizeof(out), &whole), PS_TYPE_MICRO);
    CHECK(whole && out[0] == '\0', "nothing to say is said as nothing");
    ph_fit_line("x", 0, PH_BAND, PS_TYPE_HERO, PS_TYPE_MICRO, NULL, 0, &whole);
    CHECK(!whole, "no buffer is not a fit");

    /* A tiny output buffer truncates to the buffer, never past it. */
    char tiny[6];
    ph_fit_line("a much longer line than this", PH_Y_WHY, PH_BAND,
                PS_TYPE_LABEL, PS_TYPE_MICRO, tiny, sizeof(tiny), &whole);
    CHECK(strlen(tiny) < sizeof(tiny), "the buffer was overrun: %zu",
          strlen(tiny));
}

static void test_the_notch_is_worth_fourteen_characters(void)
{
    banner("halo: the action line is measured where it is, not where the "
           "gauge is");

    /* The whole reason ph_band_halfwidth exists. At PH_Y_ACTION the gauge is
     * not drawn - that is the notch - so budgeting against its inner edge
     * throws away more than half the line. */
    const unsigned by_inner = ps_capacity(PS_TYPE_LABEL, PH_Y_ACTION, PH_INNER_R);
    const unsigned by_band = ph_band_capacity(PS_TYPE_LABEL, PH_Y_ACTION);
    CHECK(by_band > by_inner + 10,
          "the notch should be worth far more than the inner radius allows "
          "(%u vs %u)", by_band, by_inner);

    /* ...and where the gauge IS drawn, the band rule must be no more
     * generous than the inner radius, or it is just the glass by another
     * name and the text goes under the track. */
    const unsigned band_hero = ph_band_capacity(PS_TYPE_LABEL, PH_Y_EVIDENCE);
    const unsigned glass_hero = ps_capacity(PS_TYPE_LABEL, PH_Y_EVIDENCE, PR_SAFE_R);
    CHECK(band_hero < glass_hero,
          "under the track the band must be tighter than the glass (%u vs %u)",
          band_hero, glass_hero);

    /* THE BAND RULE IS NOT MONOTONE IN HEIGHT, AND THAT IS CORRECT.
     *
     * The intuition - a taller box is never wider - holds everywhere the
     * track is drawn and fails at the notch's edge, where a taller box
     * reaches DEEPER into the opening and is limited only by the glass.
     * Measured: at dy=140 a 48 px box gets 152 and a 16 px box gets 148,
     * because the tall one's lower corners are at dy=164, inside the notch,
     * while the short one's are at 148, right on its boundary.
     *
     * So the claim is made only where it is true: under the track. Asserting
     * it everywhere would have forced a "fix" to a function that was right. */
    for (int16_t dy = -200; dy <= -60; dy = (int16_t)(dy + 20)) {
        const int16_t a = ph_band_halfwidth(dy, 16);
        const int16_t b = ph_band_halfwidth(dy, 48);
        CHECK(b <= a, "under the track at dy=%d a 48px box (%d) is wider than "
              "a 16px one (%d)", dy, b, a);
    }

    /* THE CACHE MAY NOT CHANGE AN ANSWER.
     *
     * ph_band_halfwidth memoises a 224-step scan because the scan costs
     * nine hundred trig calls and the live face asks five times a frame.
     * A memoisation is only ever wrong one way - by returning a stale or
     * mismatched answer - so every value is checked against the real
     * computation, in both orders, so a cache hit and a cache miss are
     * both covered. */
    for (int pass = 0; pass < 2; pass++) {
        for (int16_t dy = -210; dy <= 210; dy = (int16_t)(dy + 7)) {
            for (int16_t hh = 10; hh <= 50; hh = (int16_t)(hh + 20)) {
                CHECK_EQ(ph_band_halfwidth(dy, hh),
                         ph_band_halfwidth_uncached(dy, hh));
            }
        }
    }

    /* And whatever it returns actually clears, which is the claim. */
    for (int16_t dy = -200; dy <= 200; dy = (int16_t)(dy + 10)) {
        const int16_t hw = ph_band_halfwidth(dy, 20);
        CHECK(hw == 0 || ph_box_clears_gauge(0, dy, (int16_t)(hw * 2), 20),
              "ph_band_halfwidth(%d) returned %d, which does not clear", dy, hw);
        CHECK(!ph_box_clears_gauge(0, dy, (int16_t)((hw + 2) * 2), 20),
              "ph_band_halfwidth(%d) returned %d but %d also clears - it is "
              "not the widest", dy, hw, hw + 2);
    }
}

static void test_no_two_bands_are_the_same_row(void)
{
    banner("halo: two bands may not land on the same row");

    /* THE GAP THAT LET A REAL BUG THROUGH TO THE GLASS.
     *
     * Every other test here asks whether a band fits the CIRCLE. None asked
     * whether two bands are the same number. PH_Y_DETAIL was written as
     * PH_Y_METRIC + 46, which is 92, which was PH_Y_EVIDENCE - so the
     * supporting figures and the evidence bar were drawn on top of each
     * other, and it took a photograph of the device to see it. A band
     * computed from another band is not a band. */
    const struct { const char *name; int16_t dy; int16_t h; } b[] = {
        { "ident",    PH_Y_IDENT,    PS_TYPE_PX[PS_TYPE_TITLE] },
        { "pulse",    PH_Y_PULSE,    PH_PULSE_H },
        { "drill",    PH_Y_SIM,      PS_TYPE_PX[PS_TYPE_LABEL] },
        { "hero",     PH_Y_HERO,     PS_TYPE_PX[PS_TYPE_HERO] },
        { "metric",   PH_Y_METRIC,   PS_TYPE_PX[PS_TYPE_METRIC] },
        { "detail",   PH_Y_DETAIL,   PS_TYPE_PX[PS_TYPE_LABEL] },
        { "evidence", PH_Y_EVIDENCE, PH_EV_H },
        { "evlabel",  PH_Y_EVLABEL,  PS_TYPE_PX[PS_TYPE_LABEL] },
        { "why",      PH_Y_WHY,      PS_TYPE_PX[PS_TYPE_LABEL] },
        { "action",   PH_Y_ACTION,   PS_TYPE_PX[PS_TYPE_LABEL] },
        { "foot",     PH_Y_FOOT,     PS_TYPE_PX[PS_TYPE_MICRO] },
    };
    const unsigned n = sizeof(b) / sizeof(b[0]);

    for (unsigned i = 0; i < n; i++) {
        for (unsigned j = i + 1; j < n; j++) {
            CHECK(b[i].dy != b[j].dy, "%s and %s are both at dy=%d",
                  b[i].name, b[j].name, b[i].dy);

            /* ...and not merely different - they must not OVERLAP. Two rows
             * one pixel apart are the same bug with a rounding error. */
            const int16_t ai = (int16_t)(b[i].dy - b[i].h / 2);
            const int16_t bi = (int16_t)(b[i].dy + b[i].h / 2);
            const int16_t aj = (int16_t)(b[j].dy - b[j].h / 2);
            const int16_t bj = (int16_t)(b[j].dy + b[j].h / 2);
            CHECK(bi <= aj || bj <= ai,
                  "%s (%d..%d) overlaps %s (%d..%d)",
                  b[i].name, ai, bi, b[j].name, aj, bj);
        }
        /* Every band still has to clear the track and the glass at the
         * widest content it carries. */
        CHECK(ph_band_halfwidth(b[i].dy, b[i].h) > 20,
              "%s at dy=%d has almost no width", b[i].name, b[i].dy);
    }
}


/* ---- the keeper -------------------------------------------------------- */

static void test_the_keeper_never_contradicts_the_verdict(void)
{
    /* Every combination of the facts the face is derived from. */
    for (int w = 0; w <= 1; w++) {
        for (int f = 0; f <= 1; f++) {
            for (unsigned v = 0; v <= 3u; v++) {
                for (unsigned up = 0; up < 2u; up++) {
                    const uint32_t t = up ? 60000u : 1000u;
                    const ph_mood_t m = ph_mood_of(w, f, (uint8_t)v, t);
                    CHECK(m < PH_MOOD_N, "mood out of range");
                    if (!w) {
                        /* NOT WATCHING beats everything, like the headline. */
                        CHECK(m == PH_MOOD_SLEEPY,
                              "not watching drew %s", ph_mood_name(m));
                        continue;
                    }
                    CHECK(m != PH_MOOD_SLEEPY, "a listening keeper asleep");
                    /* NEVER CALMER THAN THE WORD. */
                    CHECK(ph_mood_level(m) >= v,
                          "verdict %u drew %s (level %u)", v, ph_mood_name(m),
                          ph_mood_level(m));
                    /* ...and more worried only over the fence. */
                    if (f) {
                        CHECK(ph_mood_level(m) == v,
                              "verdict %u drew %s with the fence fine", v,
                              ph_mood_name(m));
                    }
                    /* The hello is for a quiet room and only at boot. */
                    if (m == PH_MOOD_HAPPY) {
                        CHECK(v == 0 && f && !up, "hello at verdict %u", v);
                    }
                    if (v == 3u) {
                        CHECK(m == PH_MOOD_ALARM, "alarm drew %s",
                              ph_mood_name(m));
                    }
                }
            }
        }
    }
    CHECK(ph_mood_of(true, true, 0, PH_MOOD_HELLO_MS) == PH_MOOD_CALM,
          "the hello outstayed its welcome");
    CHECK(ph_mood_of(true, false, 0, 0) == PH_MOOD_WARY,
          "an unverified fence smiled");
}

static void test_the_keeper_blinks_only_when_calm(void)
{
    /* THE RULE: ANIMATION NEVER CHANGES WHAT THE FACE SAYS. Every frame any
     * base mood animates into carries that mood's level, at every moment of
     * a four-minute-plus cycle. */
    const ph_mood_t base[] = { PH_MOOD_CALM, PH_MOOD_HAPPY, PH_MOOD_CURIOUS,
                               PH_MOOD_WARY, PH_MOOD_ALARM, PH_MOOD_SLEEPY,
                               PH_MOOD_CHEER_A };
    bool seen[PH_MOOD_N];
    memset(seen, 0, sizeof seen);
    unsigned shut = 0, longest = 0, run = 0, flared = 0;
    for (uint32_t t = 0; t < 260000u; t += 10u) {
        for (unsigned b = 0; b < sizeof base / sizeof base[0]; b++) {
            const ph_mood_t f = ph_mood_frame(base[b], t);
            CHECK(f < PH_MOOD_N, "frame out of range");
            CHECK(ph_mood_level(f) == ph_mood_level(base[b]),
                  "%s became %s at t=%u", ph_mood_name(base[b]),
                  ph_mood_name(f), (unsigned)t);
            seen[f] = true;
        }
        if (t < 60000u) {
            const ph_mood_t f = ph_mood_frame(PH_MOOD_CALM, t);
            if (f == PH_MOOD_BLINK) {
                shut++;
                run++;
                if (run > longest) longest = run;
            } else {
                run = 0;
            }
            if (ph_mood_frame(PH_MOOD_ALARM, t) == PH_MOOD_ALARM_FLASH) flared++;
        }
    }
    /* One frame is not on any mood's own cycle: the look up is shown by the
     * glance at a hand-over, when the watch being handed the radio is at the
     * top of the ring. Asked of the glance itself, not assumed. */
    for (int b = 0; b < 360; b++) {
        seen[ph_mood_glance(PH_MOOD_CALM, b, 0)] = true;
    }
    /* ...and the ways in are shown once, when a mood begins: the arm coming
     * up, the flinch, the yawn. Asked of ph_mood_play(), which is the only
     * thing that shows them. */
    for (unsigned b = 0; b < sizeof base / sizeof base[0]; b++) {
        for (uint32_t since = 0; since <= PH_MOOD_ENTRY_MS; since += 10u) {
            seen[ph_mood_play(base[b], 70000u + since, since)] = true;
        }
    }
    /* EVERY FRAME THE FIRMWARE CARRIES IS REACHABLE. A frame that nothing
     * ever shows is flash paid for nothing - or a scene somebody forgot to
     * wire. */
    for (unsigned m = 0; m < PH_MOOD_N; m++) {
        CHECK(seen[m], "%s is never shown", ph_mood_name((ph_mood_t)m));
        CHECK(strcmp(ph_mood_name((ph_mood_t)m), "?") != 0, "mood %u unnamed", m);
    }
    /* Calm still mostly looks calm, and blinks like a person. */
    CHECK(shut * 100u >= 6000u * 1u && shut * 100u <= 6000u * 6u,
          "shut %u of 6000 samples", shut);
    CHECK(longest * 10u <= 150u, "a blink of %u ms", longest * 10u);
    /* Flaring a third of the time or so: urgent, not a strobe. */
    CHECK(flared * 100u >= 6000u * 25u && flared * 100u <= 6000u * 45u,
          "flared %u of 6000", flared);
    CHECK(strcmp(ph_mood_name(PH_MOOD_N), "?") == 0, "bad name");
}

static void test_a_way_in_is_played_once_and_says_the_same_thing(void)
{
    const ph_mood_t base[] = { PH_MOOD_CALM, PH_MOOD_HAPPY, PH_MOOD_CURIOUS,
                               PH_MOOD_WARY, PH_MOOD_ALARM, PH_MOOD_SLEEPY,
                               PH_MOOD_CHEER_A };
    for (unsigned b = 0; b < sizeof base / sizeof base[0]; b++) {
        const unsigned lv = ph_mood_level(base[b]);
        for (uint32_t t = 0; t < 9000u; t += 7u) {
            for (uint32_t since = 0; since < 1000u; since += 10u) {
                const ph_mood_t f = ph_mood_play(base[b], t, since);
                CHECK(f < PH_MOOD_N, "frame out of range");
                /* THE RULE HOLDS ON THE WAY IN TOO. */
                CHECK(ph_mood_level(f) == lv, "%s became %s on the way in",
                      ph_mood_name(base[b]), ph_mood_name(f));
                /* Once the way in is over it is the ordinary cycle, exactly. */
                if (since >= PH_MOOD_ENTRY_MS) {
                    CHECK(f == ph_mood_frame(base[b], t),
                          "%s: %u ms in, still not the cycle",
                          ph_mood_name(base[b]), (unsigned)since);
                }
            }
            /* A caller that does not know when the mood began gets the cycle. */
            CHECK(ph_mood_play(base[b], t, UINT32_MAX) == ph_mood_frame(base[b], t),
                  "%s: not knowing the start changed the frame",
                  ph_mood_name(base[b]));
        }
    }
    /* What the ways in are. */
    CHECK(ph_mood_play(PH_MOOD_HAPPY, 5000u, 0u) == PH_MOOD_HELLO_1, "arm not leaving");
    CHECK(ph_mood_play(PH_MOOD_HAPPY, 5000u, 200u) == PH_MOOD_HELLO_2, "arm not rising");
    CHECK(ph_mood_play(PH_MOOD_ALARM, 5000u, 0u) == PH_MOOD_ALARM_IN, "no flinch");
    CHECK(ph_mood_play(PH_MOOD_SLEEPY, 5000u, 0u) == PH_MOOD_YAWN, "no yawn");
    CHECK(ph_mood_play(PH_MOOD_WARY, 5000u, 0u) == PH_MOOD_WARY_B, "no dart");
    CHECK(ph_mood_play(PH_MOOD_CURIOUS, 5000u, 0u) == PH_MOOD_CUR_Q1, "no question");
    CHECK(ph_mood_play(PH_MOOD_CHEER_A, 5000u, 0u) == PH_MOOD_CHEER_DN, "no crouch");
    /* A calm keeper has no way in: nothing happened. */
    CHECK(ph_mood_play(PH_MOOD_CALM, 1000u, 0u) == ph_mood_frame(PH_MOOD_CALM, 1000u),
          "calm had a way in");
}

static void test_motion_is_held_long_enough_to_be_drawn(void)
{
    /* The keeper looks at its clock every PH_KEEPER_TICK_MS and a frame takes
     * a few more to unpack and draw. One held for less than three looks is
     * sometimes never drawn, and a run with such a frame in it stutters: the
     * arm is seen at the bottom and the top and not between. Every frame of
     * every cycle is held for longer than that, except the two the eye
     * expects to be quick (a blink, and its half-open way back). */
    const ph_mood_t base[] = { PH_MOOD_CALM, PH_MOOD_HAPPY, PH_MOOD_CURIOUS,
                               PH_MOOD_WARY, PH_MOOD_ALARM, PH_MOOD_SLEEPY,
                               PH_MOOD_CHEER_A };
    for (unsigned b = 0; b < sizeof base / sizeof base[0]; b++) {
        ph_mood_t prev = ph_mood_frame(base[b], 0u);
        uint32_t held = 0;
        bool first = true;   /* the run in progress at t=0 is not whole */
        for (uint32_t t = 5u; t < 260000u; t += 5u) {
            const ph_mood_t f = ph_mood_frame(base[b], t);
            held += 5u;
            if (f != prev) {
                if (!first && prev != PH_MOOD_BLINK && prev != PH_MOOD_BLINK_HALF) {
                    CHECK(held >= 3u * PH_KEEPER_TICK_MS, "%s: %s held %u ms at t=%u",
                          ph_mood_name(base[b]), ph_mood_name(prev),
                          (unsigned)held, (unsigned)t);
                }
                first = false;
                prev = f;
                held = 0;
            }
        }
    }
    /* THE SCENES ARE PLAYED FROM THEIR BEGINNING. The cup starts low. A scene
     * that began wherever the clock happened to be would open on the sip. */
    static const struct { unsigned period; ph_mood_t opens; const char *what; } k_open[] = {
        { 2u, PH_MOOD_LISTEN_L, "listening" }, { 6u, PH_MOOD_LOOK_L, "the ship" },
        { 10u, PH_MOOD_TEA_LO, "tea" },        { 14u, PH_MOOD_LOOK_UP, "the moth" },
        { 18u, PH_MOOD_BEAM_L, "the beam" },   { 22u, PH_MOOD_BUB_1, "bubbles" },
        { 26u, PH_MOOD_READ_L, "reading" },    { 30u, PH_MOOD_CALM, "the sneeze" },
        { 34u, PH_MOOD_RADAR_0, "radar" },     { 38u, PH_MOOD_FLAG_A, "the flags" },
        { 42u, PH_MOOD_DANCE_1, "the dance" }, { 46u, PH_MOOD_JUGGLE_1, "juggling" },
        { 50u, PH_MOOD_LOOK_R, "the shooting star" },
    };
    for (unsigned i = 0; i < sizeof k_open / sizeof k_open[0]; i++) {
        const ph_mood_t f = ph_mood_frame(PH_MOOD_CALM, k_open[i].period * 4200u);
        CHECK(f == k_open[i].opens, "%s opens on %s", k_open[i].what, ph_mood_name(f));
    }
    /* The beam comes round in order, both ways: never from the left straight
     * to the right, and never past a bearing it has a picture of. */
    {
        static const ph_mood_t order[] = { PH_MOOD_BEAM_L, PH_MOOD_BEAM_L2,
                                           PH_MOOD_BEAM_FL, PH_MOOD_BEAM_FL2,
                                           PH_MOOD_BEAM_F, PH_MOOD_BEAM_FR2,
                                           PH_MOOD_BEAM_FR, PH_MOOD_BEAM_R2,
                                           PH_MOOD_BEAM_R };
        int at = 0;
        for (uint32_t t = 18u * 4200u; t < 20u * 4200u; t += 5u) {
            const ph_mood_t f = ph_mood_frame(PH_MOOD_CALM, t);
            int now = -1;
            for (int i = 0; i < 9; i++) {
                if (order[i] == f) now = i;
            }
            CHECK(now >= 0, "%s in the beam scene", ph_mood_name(f));
            if (now < 0) break;
            CHECK(abs(now - at) <= 1, "the beam jumped from %s to %s",
                  ph_mood_name(order[at]), ph_mood_name(f));
            at = now;
        }
    }
    /* A THING THAT TRAVELS IS NEVER SEEN TO SKIP. The ship crosses once, one
     * place at a time and never backwards; the moth goes round, and round is
     * the only way it goes - from the sixth place back to the first, and no
     * other step but the next. A missed place is the thing jumping. */
    {
        int at = -1;
        unsigned seen = 0;
        for (uint32_t t = 6u * 4200u; t < 8u * 4200u; t += 5u) {
            const ph_mood_t f = ph_mood_frame(PH_MOOD_CALM, t);
            if (f < PH_MOOD_SHIP_1 || f > PH_MOOD_SHIP_8) continue;
            const int now = (int)f - (int)PH_MOOD_SHIP_1;
            CHECK(now == at || now == at + 1, "the ship went from place %d to %d",
                  at + 1, now + 1);
            if (now != at) seen++;
            at = now;
        }
        CHECK(seen == 8u && at == 7, "the ship was at %u places, ending at %d", seen, at + 1);
        at = -1;
        unsigned turns = 0;
        for (uint32_t t = 14u * 4200u; t < 16u * 4200u; t += 5u) {
            const ph_mood_t f = ph_mood_frame(PH_MOOD_CALM, t);
            if (f < PH_MOOD_MOTH_1 || f > PH_MOOD_MOTH_6) continue;
            const int now = (int)f - (int)PH_MOOD_MOTH_1;
            if (at >= 0) {
                CHECK(now == at || now == (at + 1) % 6, "the moth went from place %d to %d",
                      at + 1, now + 1);
                if (now == 0 && at == 5) turns++;
            } else {
                CHECK(now == 0, "the moth arrives at place %d", now + 1);
            }
            at = now;
        }
        CHECK(at == 5 && turns == 5u, "the moth made %u whole turns and left from %d",
              turns + 1u, at + 1);
        /* The bubbles only ever rise: each round, one to six and no other way. */
        at = -1;
        for (uint32_t t = 22u * 4200u; t < 24u * 4200u; t += 5u) {
            const ph_mood_t f = ph_mood_frame(PH_MOOD_CALM, t);
            if (f < PH_MOOD_BUB_1 || f > PH_MOOD_BUB_6) {
                at = -1;
                continue;
            }
            const int now = (int)f - (int)PH_MOOD_BUB_1;
            CHECK(now == at || now == at + 1, "a bubble went from frame %d to %d",
                  at + 1, now + 1);
            at = now;
        }
        /* A sneeze is always the three of them, in order. */
        at = -1;
        unsigned sneezes = 0;
        for (uint32_t t = 30u * 4200u; t < 32u * 4200u; t += 5u) {
            const ph_mood_t f = ph_mood_frame(PH_MOOD_CALM, t);
            if (f < PH_MOOD_SNEEZE_1 || f > PH_MOOD_SNEEZE_3) {
                if (at >= 0) CHECK(at == 2, "a sneeze stopped at frame %d", at + 1);
                at = -1;
                continue;
            }
            const int now = (int)f - (int)PH_MOOD_SNEEZE_1;
            CHECK(now == at || now == at + 1, "a sneeze went from frame %d to %d",
                  at + 1, now + 1);
            if (now == 2 && at == 1) sneezes++;
            at = now;
        }
        CHECK(sneezes == 2u, "%u sneezes", sneezes);
    }
}

static void test_a_sprite_turns_about_its_foot(void)
{
    enum { W = 60, H = 80 };
    static uint16_t a16[W * H * 3 / 2 + 1], b16[W * H * 3 / 2 + 1];
    uint8_t *src = (uint8_t *)a16, *dst = (uint8_t *)b16;
    /* A solid white post on the foot, nothing round it. */
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            const bool in = x >= 26 && x <= 34 && y >= 20 && y < 76;
            a16[y * W + x] = in ? 0xFFFFu : 0u;
            src[W * H * 2 + y * W + x] = in ? 255u : 0u;
        }
    }
    ph_sprite_pose(dst, src, W, H, 30, 75, 0, 1000, 1000);
    CHECK(memcmp(src, dst, W * H * 3) == 0, "standing still changed the picture");
    for (int lean = -100; lean <= 100; lean += 5) {
        for (int tall = 900; tall <= 1100; tall += 50) {
            memset(dst, 0xAA, W * H * 3);
            ph_sprite_pose(dst, src, W, H, 30, 75, lean, 1000, tall);
            int top = -1, sum = 0, n = 0;
            for (int y = 0; y < H; y++) {
                for (int x = 0; x < W; x++) {
                    const uint8_t al = dst[W * H * 2 + y * W + x];
                    if (!al) continue;
                    /* White, right to the edge: no dark fringe. */
                    CHECK(b16[y * W + x] == 0xFFFFu, "a %04x fringe", b16[y * W + x]);
                    if (al < 128u) continue;
                    if (top < 0) top = y;
                    if (y <= top + 4) { sum += x; n++; }
                }
            }
            CHECK(n > 0, "the post is gone at %d", lean);
            if (!n) continue;
            /* Its head goes clockwise for a lean above zero, by the sine. */
            const float want = 30.0f + 53.0f * (float)tall / 1000.0f *
                                           sinf((float)lean * 0.0017453f);
            CHECK(fabsf((float)sum / (float)n - want) < 2.0f, "lean %d put the head at %d, not %d",
                  lean, sum / n, (int)want);
            CHECK(dst[W * H * 2 + 74 * W + 30] == 255u, "the foot moved at %d", lean);
        }
    }
}

static void test_no_mood_sits_still(void)
{
    /* WORTH A LOOK had two poses 1.2 s apart, on the screen most rooms sit
     * at, and the owner called it lifeless. Every mood that is not calm now
     * changes at least every 1.1 s (asleep, 1.7), and has more than a couple of
     * pictures. And none but an alarm hurries: the first version of this
     * changed twice as often and the owner found it too quick. */
    const ph_mood_t base[] = { PH_MOOD_CURIOUS, PH_MOOD_WARY, PH_MOOD_ALARM,
                               PH_MOOD_SLEEPY, PH_MOOD_CHEER_A };
    for (unsigned b = 0; b < sizeof base / sizeof base[0]; b++) {
        bool seen[PH_MOOD_N];
        memset(seen, 0, sizeof seen);
        ph_mood_t prev = PH_MOOD_N;
        uint32_t held = 0;
        unsigned pictures = 0, changes = 0;
        for (uint32_t t = 0; t < 40000u; t += 10u) {
            const ph_mood_t f = ph_mood_frame(base[b], t);
            if (f != prev) changes++;
            held = (f == prev) ? held + 10u : 0u;
            prev = f;
            CHECK(held < (base[b] == PH_MOOD_SLEEPY ? 1700u : 1150u), "%s sat on %s", ph_mood_name(base[b]), ph_mood_name(f));
            if (!seen[f]) pictures++;
            seen[f] = true;
        }
        CHECK(base[b] == PH_MOOD_ALARM || changes <= 40u * 7u / 2u,
              "%s changes %u times in 40 s", ph_mood_name(base[b]), changes);
        CHECK(pictures >= 5u, "%s has %u pictures", ph_mood_name(base[b]), pictures);
    }
}

static void test_a_scene_ends_on_a_whole_frame(void)
{
    /* Every scene is 8.4 s. A run that does not divide it is cut off part of
     * the way through its last frame, which is a flicker at the moment the
     * keeper goes back to simply sitting. Found by the test above, with the
     * headphones scene, before it was ever on the glass. */
    static const unsigned first[] = { 2u, 6u, 10u, 14u, 18u, 22u, 26u, 30u, 34u, 38u,
                                      42u, 46u, 50u };
    for (unsigned i = 0; i < sizeof first / sizeof first[0]; i++) {
        const uint32_t t0 = first[i] * 4200u, t1 = t0 + 8400u;
        /* The frame showing at the end has been showing for a whole step. */
        const ph_mood_t last = ph_mood_frame(PH_MOOD_CALM, t1 - 1u);
        uint32_t held = 0;
        while (held < 2000u && ph_mood_frame(PH_MOOD_CALM, t1 - 1u - held) == last) {
            held += 1u;
        }
        CHECK(held >= 3u * PH_KEEPER_TICK_MS, "scene %u ends %u ms into %s", first[i], (unsigned)held,
              ph_mood_name(last));
        /* ...and the scene is over when it should be. (A second later: the
         * period after a scene opens with a double blink, which is not the
         * scene.) */
        const ph_mood_t after = ph_mood_frame(PH_MOOD_CALM, t1 + 1000u);
        CHECK(after == PH_MOOD_CALM, "scene %u still showing %s afterwards",
              first[i], ph_mood_name(after));
    }
}

static void test_a_hop_is_for_a_leap_and_nothing_else(void)
{
    banner("halo: the keeper leaves the ground for a leap, and only then");
    unsigned hops = 0;
    for (unsigned a = 0; a < PH_MOOD_N; a++) {
        for (unsigned b = 0; b < PH_MOOD_N; b++) {
            const int h = ph_mood_hop((ph_mood_t)a, (ph_mood_t)b);
            CHECK(h >= 0 && h <= 10, "hop of %d from %u to %u", h, a, b);
            if (a == b) CHECK(h == 0, "a frame shown again hopped (%u)", a);
            /* A hop never arrives at, or leaves from, anything that says
             * "be worried": the level of both ends is the calm one. */
            if (h) {
                hops++;
                CHECK(ph_mood_level((ph_mood_t)b) == ph_mood_level(PH_MOOD_HAPPY) ||
                      ph_mood_level((ph_mood_t)b) == ph_mood_level(PH_MOOD_CHEER_A),
                      "hop into %s", ph_mood_name((ph_mood_t)b));
                CHECK(ph_mood_level((ph_mood_t)b) < ph_mood_level(PH_MOOD_WARY),
                      "hop into a worried frame %s", ph_mood_name((ph_mood_t)b));
            }
        }
    }
    CHECK(hops == 2, "%u hops, expected the cheer and the hello", hops);
    CHECK(ph_mood_hop(PH_MOOD_CHEER_DN, PH_MOOD_CHEER_A) > 0, "the cheer does not leap");
    CHECK(ph_mood_hop(PH_MOOD_HELLO_1, PH_MOOD_HELLO_2) > 0, "the hello does not leap");
    CHECK(ph_mood_hop(PH_MOOD_ALARM_IN, PH_MOOD_ALARM) == 0, "an alarm hopped");
    CHECK(ph_mood_hop(PH_MOOD_CHEER_B, PH_MOOD_CHEER_A) == 0, "the cheer hopped twice");
}

static void test_the_splash_wakes_once_and_then_waves(void)
{
    bool seen[PH_SPLASH_N];
    memset(seen, 0, sizeof seen);
    CHECK(ph_splash_frame(0) == PH_SPLASH_WAKE, "the splash does not open asleep");
    unsigned last_in = 0;
    bool awake = false;
    for (uint32_t t = 0; t < 30000u; t += 5u) {
        const ph_splash_t f = ph_splash_frame(t);
        CHECK((unsigned)f < PH_SPLASH_N, "splash frame out of range");
        seen[f] = true;
        if (t < PH_SPLASH_WAVE_MS) {
            /* The way in only ever goes forward. */
            CHECK((unsigned)f >= last_in, "the splash went back at %u ms", (unsigned)t);
            last_in = (unsigned)f;
            CHECK(f <= PH_SPLASH_HELLO_2, "waving before the arm is up");
        } else {
            /* IT NEVER GOES BACK TO SLEEP, however long it is held. */
            CHECK(f >= PH_SPLASH_WAVE_A, "asleep again at %u ms", (unsigned)t);
        }
        if (f >= PH_SPLASH_WAKE_2) awake = true;
        if (t >= PH_SPLASH_AWAKE_MS) {
            CHECK(f != PH_SPLASH_WAKE, "still asleep at %u ms", (unsigned)t);
        }
    }
    CHECK(awake, "never woke");
    for (unsigned i = 0; i < PH_SPLASH_N; i++) {
        CHECK(seen[i], "splash frame %u is never shown", i);
    }
    /* All of the way in fits inside the time the splash is held at boot,
     * with at least one whole wave after it. */
    CHECK(PH_SPLASH_WAVE_MS + 600u <= PH_SPLASH_HOLD_MS,
          "the splash is over before it has waved");
}

static float box_corner(int dx, int dy, int w, int h)
{
    const float x = (float)(abs(dx) + w / 2);
    const float y = (float)((dy < 0 ? -dy : dy) + h / 2);
    return sqrtf(x * x + y * y);
}

static void test_the_keeper_fits_the_room(void)
{
    const int16_t bot = (int16_t)(PH_KEEPER_Y + PH_KEEPER_H / 2 + PH_KEEPER_FLOAT);

    /* CORNERS, NOT THE CENTRE, AND AT THE TOP OF ITS FLOAT. The sprite must
     * stay inside the ring of watch dots for every count the ring can carry,
     * at the size of an ACTIVE dot (22 px), with two pixels of air; the beam
     * lives outside the dots, so clearing them clears it too. */
    const float corner = box_corner(0, PH_KEEPER_Y - PH_KEEPER_FLOAT,
                                    PH_KEEPER_W, PH_KEEPER_H);
    for (unsigned n = 1; n <= PHAROS_HUD_HOME_MAX; n++) {
        pd_ring_t ring;
        pd_ring_layout(n, 74, (int16_t)PS_TYPE_PX[PS_TYPE_LABEL], 12, &ring);
        CHECK(corner + 11.0f + 2.0f <= (float)ring.r_dot,
              "n=%u: keeper corner at r=%.1f reaches the dots at %d", n,
              (double)corner, ring.r_dot);
    }

    /* Then the column under it: word, two said lines, counts - in order,
     * none overlapping, and every said line inside the beam at full width. */
    const struct { const char *name; int dy, h; } col[] = {
        { "keeper", PH_KEEPER_Y, PH_KEEPER_H + 2 * PH_KEEPER_FLOAT },
        { "word",   PH_HOME_WORD_Y,  PS_TYPE_PX[PS_TYPE_HERO] },
        { "say1",   PH_HOME_SAY1_Y,  PS_TYPE_PX[PS_TYPE_LABEL] },
        { "say2",   PH_HOME_SAY2_Y,  PS_TYPE_PX[PS_TYPE_LABEL] },
        { "counts", PH_HOME_COUNT_Y, PS_TYPE_PX[PS_TYPE_MICRO] },
    };
    (void)bot;
    for (unsigned i = 1; i < sizeof(col) / sizeof(col[0]); i++) {
        const int above = col[i - 1].dy + col[i - 1].h / 2;
        const int top = col[i].dy - col[i].h / 2;
        CHECK(above + 2 <= top, "%s (to %d) meets %s (from %d)",
              col[i - 1].name, above, col[i].name, top);
        /* The beam is a rim band from r=172, but only where the dots are:
         * it never points further round than the last dot plus half its
         * widest span (26 degrees). A corner clears it by being inside 172
         * or by being below that bearing. */
        const float last = fabsf(ph_beam_deg(PHAROS_HUD_HOME_MAX - 1u,
                                             PHAROS_HUD_HOME_MAX - 1u,
                                             PHAROS_HUD_HOME_MAX, 0));
        const float reach = (last > 180.0f ? 360.0f - last : last) + 26.0f + 2.0f;
        const float x = (float)(PH_HOME_SAY_W / 2);
        const float y = (float)(col[i].dy + col[i].h / 2);
        const float r = sqrtf(x * x + y * y);
        const float bearing = 180.0f - atan2f(x, y) * 180.0f / (float)M_PI;
        CHECK(r + 2.0f <= 172.0f || bearing > reach,
              "%s at full width reaches the beam (r=%.0f, %.0f deg, beam to %.0f)",
              col[i].name, (double)r, (double)bearing, (double)reach);
    }
    /* ...and the counts clear the clock in the notch at dy 200. */
    CHECK(PH_HOME_COUNT_Y + PS_TYPE_PX[PS_TYPE_MICRO] / 2 + 4 <=
              200 - PS_TYPE_PX[PS_TYPE_LABEL] / 2, "counts meet the clock");

    /* The splash keeper inside the glass, the card keeper too. */
    CHECK(box_corner(0, PH_SPLASH_KEEPER_Y, PH_KEEPER_BIG_W,
                     PH_KEEPER_BIG_H + 2 * PH_KEEPER_FLOAT) <= (float)PR_SAFE_R,
          "the splash keeper leaves the glass");
    CHECK(PH_SPLASH_KEEPER_Y + PH_KEEPER_BIG_H / 2 + PH_KEEPER_FLOAT + 2 <=
              82 - PS_TYPE_PX[PS_TYPE_METRIC] / 2, "splash keeper meets PHAROS");
    CHECK(box_corner(0, PH_CARD_KEEPER_Y, PH_KEEPER_W,
                     PH_KEEPER_H + 2 * PH_KEEPER_FLOAT) <= (float)PR_SAFE_R,
          "the card keeper leaves the glass");
    CHECK(PH_CARD_KEEPER_Y + PH_KEEPER_H / 2 + PH_KEEPER_FLOAT + 2 <=
              PH_CARD_KICKER_Y - PS_TYPE_PX[PS_TYPE_LABEL] / 2,
          "card keeper meets the kicker");
}

static void test_the_keeper_says_something_useful(void)
{
    /* Every "what to do" fits one said line at LABEL; every explanation
     * wraps into the card's four lines of 26. Checked for every category
     * and for an unknown one. */
    for (int c = -1; c <= (int)PCAT_N; c++) {
        const char *todo = ph_todo_for(c);
        CHECK(todo && todo[0], "cat %d: no todo", c);
        CHECK(ps_text_w(PS_TYPE_LABEL, (unsigned)strlen(todo)) <= PH_HOME_SAY_W,
              "cat %d: \"%s\" is too wide to say", c, todo);
        char lines[4][32];
        const char *ex = ph_explain_for(c);
        const unsigned n = ps_wrap(ex, 26, &lines[0][0], 4, sizeof lines[0]);
        size_t used = 0;
        for (unsigned i = 0; i < n; i++) used += strlen(lines[i]) + 1u;
        CHECK(n >= 1 && used >= strlen(ex), "cat %d: explanation cut: %s", c, ex);
        CHECK(ph_cat_level(c) >= 1u && ph_cat_level(c) <= 3u, "cat %d level", c);
        CHECK(ph_cat_kicker(c)[0], "cat %d kicker", c);
    }
    /* A DRONE IS FOUND BY THE MAKER OF ITS RADIO, AND THE WORDS SAY NO MORE
     * THAN THAT. The card said "a drone is overhead" and "broadcasting
     * Remote ID" for a category nothing could fill. What fills it now is an
     * address block registered to a drone maker: the aircraft, or the
     * controller in somebody's hands, on the ground or in the air. Nothing
     * in this firmware decodes Remote ID, so nothing may say it heard one. */
    CHECK(strstr(ph_todo_for(PCAT_DRONE), "overhead") == NULL,
          "\"%s\" says where a drone is, and nothing measured that",
          ph_todo_for(PCAT_DRONE));
    CHECK(strstr(ph_explain_for(PCAT_DRONE), "Remote ID") == NULL,
          "the drone card claims a Remote ID broadcast nothing here decodes");
    CHECK(strstr(ph_explain_for(PCAT_DRONE), "controller") != NULL,
          "the drone card does not say it may be the controller");
    /* The twin: a camera's words are about a camera and are left alone. */
    CHECK(strstr(ph_explain_for(PCAT_CAMERA), "recorded") != NULL,
          "the camera card lost its advice");
    /* A possible attack is orange, says so, and hedges - and still fits. */
    CHECK(ph_item_level(PCAT_ATTACK, PH_CONF_HIGH) == 3u, "sure attack is red");
    CHECK(ph_item_level(PCAT_ATTACK, PH_CONF_MED) == 2u, "possible attack is orange");
    CHECK(strcmp(ph_item_kicker(PCAT_ATTACK, PH_CONF_MED), "POSSIBLE ATTACK") == 0,
          "possible attack kicker");
    CHECK(ph_item_level(PCAT_TOOL, PH_CONF_MED) == ph_cat_level(PCAT_TOOL),
          "only attacks are hedged");
    {
        char ln[5][32];
        const char *ex = ph_item_explain(PCAT_ATTACK, PH_CONF_LOW);
        const unsigned n = ps_wrap(ex, 26, &ln[0][0], 5, sizeof ln[0]);
        CHECK(n <= 4u, "the hedged advice fits the card (%u lines)", n);
    }
    /* An attack is the loudest thing there is; a tracker next. */
    CHECK(ph_cat_level(PCAT_ATTACK) == 3u, "attack level");
    CHECK(ph_cat_level(PCAT_TRACKER) == 2u, "tracker level");
    char b[24];
    ph_cat_count(PCAT_ATTACK, 1, b, sizeof b);
    CHECK(strcmp(b, "1 attack") == 0, "%s", b);
    ph_cat_count(PCAT_CAMERA, 3, b, sizeof b);
    CHECK(strcmp(b, "3 cameras") == 0, "%s", b);

    /* The modelled thing follows the name inside a category, and every
     * category the book can hold has one, so no card is ever bare. */
    CHECK(ph_prop_of(PCAT_CAMERA, "Wyze camera") == PH_PROP_CAMERA, "a camera");
    CHECK(ph_prop_of(PCAT_CAMERA, "Meta device, glasses?") == PH_PROP_GLASSES, "glasses");
    CHECK(ph_prop_of(PCAT_CAMERA, "Axon body camera") == PH_PROP_BODYCAM, "body camera");
    CHECK(ph_prop_of(PCAT_CAMERA, "Digital Ally body cam") == PH_PROP_BODYCAM, "body cam");
    CHECK(ph_prop_of(PCAT_CAMERA, "Flock plate reader") == PH_PROP_PLATECAM, "plate reader");
    CHECK(ph_prop_of(PCAT_CAMERA, NULL) == PH_PROP_CAMERA, "no name: still a camera");
    CHECK(ph_prop_of(PCAT_TRACKER, "Find My following you") == PH_PROP_TAG, "a tag");
    CHECK(ph_prop_of(PCAT_TRACKER, "SmartTag nearby") == PH_PROP_TAG, "a tag, nearby");
    /* Vigil files a Flipper's advertisement and a serial bridge as things it
     * can follow; the picture must be the thing, not a tag. */
    CHECK(ph_prop_of(PCAT_TRACKER, "Flipper Zero following you") == PH_PROP_FLIPPER,
          "a followed Flipper is drawn as a Flipper");
    CHECK(ph_prop_of(PCAT_TRACKER, "Flipper Zero nearby") == PH_PROP_FLIPPER,
          "a nearby Flipper too");
    CHECK(ph_prop_of(PCAT_TRACKER, "BLE serial link nearby") == PH_PROP_TOOLBOX,
          "a serial bridge is radio gear");
    CHECK(ph_glyph_of_category(PCAT_TRACKER, "Flipper Zero nearby") ==
          ph_glyph_of_category(PCAT_TOOL, "Flipper Zero"), "the fallback glyph agrees");
    CHECK(ph_glyph_of_category(PCAT_TRACKER, "Tile nearby") !=
          ph_glyph_of_category(PCAT_TOOL, "Flipper Zero"), "a tag's glyph is its own");
    CHECK(ph_prop_of(PCAT_DRONE, NULL) == PH_PROP_DRONE, "a drone");
    /* Every attack the ring can name has a picture of its own. These are
     * the exact strings attack_latch_tick and ph_attack_name produce. */
    CHECK(ph_prop_of(PCAT_ATTACK, "someone is deauthing") == PH_PROP_DEAUTH, "deauth, unnamed");
    CHECK(ph_prop_of(PCAT_ATTACK, "Deauth: Home-WiFi ch6") == PH_PROP_DEAUTH, "deauth, named");
    /* A find whose category's line would be the wrong advice has its own,
     * and it fits the same place. */
    {
        static const char *const k_own[] = { "a silent tracking tone",
                                             "this site has changed",
                                             "somebody else's radio",
                                             "Bluetooth spam" };
        for (unsigned i = 0; i < sizeof k_own / sizeof k_own[0]; i++) {
            const char *t = ph_todo_for_find(PCAT_ATTACK, k_own[i]);
            CHECK(t && strcmp(t, ph_todo_for(PCAT_ATTACK)) != 0,
                  "\"%s\" is told to stay off Wi-Fi", k_own[i]);
            CHECK(ps_text_w(PS_TYPE_LABEL, (unsigned)strlen(t)) <= PH_HOME_SAY_W,
                  "\"%s\" is too wide to say", t);
        }
        CHECK(strcmp(ph_todo_for_find(PCAT_ATTACK, "an evil twin"),
                     ph_todo_for(PCAT_ATTACK)) == 0, "a twin keeps the Wi-Fi line");
        CHECK(strcmp(ph_todo_for_find(PCAT_TRACKER, NULL),
                     ph_todo_for(PCAT_TRACKER)) == 0, "no name: the category's line");
        CHECK(ph_todo_for_find(-1, NULL)[0], "an unknown category still says something");
    }
    /* A short list of finds shares the page's rows among them, and never
     * asks for more rows than the page has. */
    {
        CHECK(ph_story_rows_per_find(1, 4) == 4, "one find has the page");
        CHECK(ph_story_rows_per_find(2, 4) == 2, "two finds have a pair of rows each");
        CHECK(ph_story_rows_per_find(0, 4) == 1, "none is a list");
        for (unsigned rows = 0; rows <= 8; rows++) {
            for (unsigned finds = 0; finds <= 40; finds++) {
                const unsigned per = ph_story_rows_per_find(finds, rows);
                CHECK(per >= 1u, "%u finds on %u rows: a find has no row", finds, rows);
                if (finds >= 3u) {
                    CHECK(per == 1u, "%u finds: a list is one row a find", finds);
                }
                if (rows && finds && finds <= 2u) {
                    CHECK(per * finds <= rows || rows < finds,
                          "%u finds x %u rows each is more than %u", finds, per, rows);
                }
            }
        }
        /* What a person asks comes first; what the row above already says
         * is not repeated; a fact nobody ranked is still shown, last. */
        CHECK(ph_story_fact_rank("WHO IS DOING IT", false) == 0, "who comes first");
        CHECK(ph_story_fact_rank("AIMED AT", false) <
              ph_story_fact_rank("NETWORK HIT", false), "the target before its address");
        CHECK(ph_story_fact_rank("ITS ADDRESS", true) <
              ph_story_fact_rank("WHEN", true), "a real address before when");
        CHECK(ph_story_fact_rank("ITS ADDRESS", false) >
              ph_story_fact_rank("THE NUMBERS", false),
              "\"there is no address\" after every fact");
        CHECK(ph_story_fact_rank("ITS ADDRESS", false) >= 0, "and it is still said");
        CHECK(ph_story_fact_rank("WHAT", true) < 0, "the name is the row above");
        CHECK(ph_story_fact_rank("WHAT GAVE IT AWAY", true) < 0, "so is a watch's reason");
        CHECK(ph_story_fact_rank(NULL, true) < 0, "no label is no fact");
        CHECK(ph_story_fact_rank("SOMETHING NEW", true) >
              ph_story_fact_rank("ITS ADDRESS", false), "an unranked fact goes last");
        CHECK(ph_story_fact_rank("SOMETHING NEW", true) >= 0, "and is not dropped");
    }
    /* Whose find it is. A drill owns what it raises and never what was
     * already in the book; nothing outside a drill is ever the drill's. */
    {
        for (unsigned m = 0; m < 32u; m++) {
            const bool in = m & 1u, was = m & 2u, fresh = m & 4u, atk = m & 8u;
            const bool other = m & 16u;
            const bool own = ph_drill_owns(in, was, fresh, atk, other);
            if (!in) {
                CHECK(!own, "noted outside a drill and called the drill's (%u)", m);
            }
            if (in && atk && !other) {
                CHECK(own, "an attack during a drill read as the room's (%u)", m);
            }
            if (in && fresh && !(atk && other)) {
                CHECK(own, "first heard during a drill read as the room's (%u)", m);
            }
            /* A REAL ATTACK DURING A DRILL IS NOT THE DRILL'S. Every network
             * a drill attacks is called DRILL-NET; an attack that names any
             * other network is on somebody's real one. It used to take the
             * drill's mark and be wiped with the drill's findings. */
            if (in && atk && other) {
                CHECK(!own, "a real network's attack was called a drill (%u)", m);
            }
        }
        CHECK(!ph_drill_owns(true, false, false, false, false),
              "a device found before the drill became the drill's");
        CHECK(ph_drill_owns(true, true, false, false, false),
              "a drill's device heard again stopped being the drill's");
        /* Which names are another network's. */
        CHECK(ph_attack_names_other_net("Deauth: Home-WiFi ch6"), "a real network");
        CHECK(ph_attack_names_other_net("Twin: Cafe"), "and a copied one");
        CHECK(!ph_attack_names_other_net("Deauth: DRILL-NET ch6"), "the drill's own");
        CHECK(!ph_attack_names_other_net("Twin: DRILL-NET 2 ch1"), "any of the drill's");
        CHECK(!ph_attack_names_other_net("Deauth: unnamed net ch6"), "no name is no proof");
        CHECK(!ph_attack_names_other_net("someone is deauthing"), "nor no victim at all");
        CHECK(!ph_attack_names_other_net("fake networks flooding"), "nor a flood");
        CHECK(!ph_attack_names_other_net("Bluetooth spam"), "nor spam");
        CHECK(!ph_attack_names_other_net("Deauth: "), "nor an empty name");
        CHECK(!ph_attack_names_other_net(NULL), "nor nothing");
        /* The one that was photographed: a real Flipper, in the book for
         * five minutes, heard again while a flood drill played, and again
         * in the drill's tail. */
        {
            bool mark = ph_drill_owns(false, false, true, false, false);  /* found, no drill */
            mark = ph_drill_owns(true, mark, false, false, false);        /* heard in the drill */
            mark = ph_drill_owns(true, mark, false, false, false);        /* and in its tail */
            CHECK(!mark, "a real device was called a drill");
        }
    }
    CHECK(ph_prop_of(PCAT_ATTACK, "Deauth: unnamed net ch1") == PH_PROP_DEAUTH, "deauth, no name");
    CHECK(ph_prop_of(PCAT_ATTACK, "an evil twin") == PH_PROP_TWIN, "twin, unnamed");
    CHECK(ph_prop_of(PCAT_ATTACK, "Twin: Cafe ch11") == PH_PROP_TWIN, "twin, named");
    CHECK(ph_prop_of(PCAT_ATTACK, "fake networks flooding") == PH_PROP_FLOOD, "flood");
    CHECK(ph_prop_of(PCAT_ATTACK, "a radio answering all") == PH_PROP_KARMA, "karma");
    CHECK(ph_prop_of(PCAT_ATTACK, "the band is jammed") == PH_PROP_JAM, "jam");
    CHECK(ph_prop_of(PCAT_ATTACK, "handshakes being taken") == PH_PROP_HARVEST, "harvest");
    CHECK(ph_prop_of(PCAT_ATTACK, "this site has changed") == PH_PROP_CHANGED, "changed");
    CHECK(ph_prop_of(PCAT_ATTACK, "a silent tracking tone") == PH_PROP_WHISPER, "whisper");
    CHECK(ph_prop_of(PCAT_ATTACK, "an inaudible tracker") == PH_PROP_WHISPER, "whisper, as it was named");
    CHECK(ph_prop_of(PCAT_ATTACK, "Bluetooth spam") == PH_PROP_SPAM, "spam");
    CHECK(ph_prop_of(PCAT_ATTACK, "a network tampered with") == PH_PROP_TAMPER, "tamper");
    CHECK(ph_prop_of(PCAT_ATTACK, ph_attack_say("wifi.tamper")) == PH_PROP_TAMPER,
          "and by the words the detector files it under");
    CHECK(ph_prop_of(PCAT_ATTACK, "Twin: Bluetooth Cafe ch1") == PH_PROP_TWIN,
          "a network called Bluetooth is not spam");
    CHECK(ph_prop_of(PCAT_ATTACK, "somebody else's radio") == PH_PROP_TOOLBOX, "a foreign radio");
    CHECK(ph_prop_of(PCAT_ATTACK, "something new") == PH_PROP_ATTACK, "an attack with no picture of its own");
    CHECK(ph_prop_of(PCAT_ATTACK, NULL) == PH_PROP_ATTACK, "no name: the mast");
    /* A network NAMED like another attack must not borrow its picture:
     * the kind is the word before the colon. */
    CHECK(ph_prop_of(PCAT_ATTACK, "Deauth: Twin Peaks ch6") == PH_PROP_DEAUTH,
          "a network called Twin Peaks being deauthed is still a deauth");
    CHECK(ph_prop_of(PCAT_ATTACK, "Twin: Deauth Cafe ch1") == PH_PROP_TWIN,
          "and a twin of a network called Deauth Cafe is still a twin");
    CHECK(ph_prop_of(PCAT_TOOL, "Flipper Zero") == PH_PROP_FLIPPER, "the handheld");
    CHECK(ph_prop_of(PCAT_TOOL, "Pwnagotchi") == PH_PROP_PWNAGOTCHI, "the sniffer");
    CHECK(ph_prop_of(PCAT_TOOL, "rogue-AP box") == PH_PROP_TOOLBOX, "other gear is a box");
    CHECK(ph_prop_of(PCAT_LEAK, "leaks 3 network names") == PH_PROP_LEAK, "a leak");
    CHECK(ph_prop_of(99u, "anything") == PH_PROP_NONE, "unknown category: no prop");
    for (unsigned c = 0; c < PCAT_N; c++) {
        CHECK(ph_prop_of(c, NULL) != PH_PROP_NONE && ph_prop_of(c, NULL) < PH_PROP_N,
              "cat %u has a prop", c);
    }

    /* The attack's name on the glass: the victim when known, the watch's
     * own words when not, and never longer than the book can hold. */
    {
        char nm[PSG_NAME];
        ph_attack_name("wifi.watch", "someone is deauthing", "Home-WiFi", 6, nm, sizeof nm);
        CHECK(strcmp(nm, "Deauth: Home-WiFi ch6") == 0, "%s", nm);
        ph_attack_name("wifi.twin", "an evil twin", "Cafe", 11, nm, sizeof nm);
        CHECK(strcmp(nm, "Twin: Cafe ch11") == 0, "%s", nm);
        ph_attack_name("wifi.watch", "someone is deauthing", "", 1, nm, sizeof nm);
        CHECK(strcmp(nm, "Deauth: unnamed net ch1") == 0, "%s", nm);
        ph_attack_name("wifi.watch", "someone is deauthing", NULL, 0, nm, sizeof nm);
        CHECK(strcmp(nm, "someone is deauthing") == 0, "no subject: the plain words");
        ph_attack_name("wifi.mirage", "fake networks flooding", "Home", 6, nm, sizeof nm);
        CHECK(strcmp(nm, "fake networks flooding") == 0, "no verb for this watch: plain words");
        ph_attack_name("wifi.watch", "x", "ThirtyTwoCharactersOfNetworkName", 13, nm, sizeof nm);
        CHECK(strlen(nm) <= PSG_NAME - 1u, "the longest name fits the book (%zu)", strlen(nm));
        CHECK(strcmp(nm, "Deauth: ThirtyTwoChara ch13") == 0, "%s", nm);
        /* A UTF-8 name is cut on a character boundary, never inside one. */
        ph_attack_name("wifi.watch", "x", "Caf\xc3\xa9 M\xc3\xbcller-Haus", 6, nm, sizeof nm);
        CHECK(strcmp(nm, "Deauth: Caf\xc3\xa9 M\xc3\xbcller- ch6") == 0, "%s", nm);
        ph_attack_name("wifi.watch", "x", "ABCDEFGHIJKLM\xc3\xa9", 6, nm, sizeof nm);
        CHECK(strcmp(nm, "Deauth: ABCDEFGHIJKLM ch6") == 0, "a lead byte at the cut is dropped: %s", nm);
        CHECK(ph_glyph_of_category(PCAT_ATTACK, "Deauth: Glasses ch6") !=
              ph_glyph_of_category(PCAT_CAMERA, "Meta device, glasses?"),
              "an attack named after a network called Glasses keeps the attack glyph");
    }
}

/* THE HOLD RING keeps to the glass and off what is always drawn at the rim:
 * the battery's arc (330 to 30 degrees), the place dots, home's clock. */
static void test_the_hold_ring_keeps_clear(void)
{
    printf("\n== halo: the hold ring is on the glass, touches nothing, and glides\n");
    const int in = PR_SAFE_R - PH_HOLD_HALO_PX / 2;
    for (unsigned side = 0; side < 2; side++) {
        for (int up = 0; up <= (int)PH_HOLD_SPAN_DEG; up++) {
            const float d = ph_hold_bearing(side, (float)up);
            const pr_point_t p = pr_polar(PH_HOLD_R, d);
            const int x = p.x - PR_CX, y = p.y - PR_CY;
            CHECK(d >= 34.0f && d <= 326.0f, "%d up is on the battery (%.0f)", up, (double)d);
            CHECK(x * x + y * y <= in * in, "%d up is off the glass at %d,%d", up, x, y);
            CHECK(!(y > 178 && x > -82 && x < 82), "%d up is on the clock", up);
        }
    }
    CHECK(PH_HOLD_QUIET_MS >= 200u, "a tap would flicker");
    CHECK(ph_hold_head(PH_HOLD_FULL) == PH_HOLD_SPAN_DEG && ph_hold_head(0) == 0.0f,
          "the heads arrive as the hold fires");
    for (int v = 0; v <= PH_HOLD_FULL; v++) {
        const float h = ph_hold_head(v);
        CHECK(v == 0 || (h > ph_hold_head(v - 1) && h - ph_hold_head(v - 1) < 0.3f),
              "a head jumps or turns back at %d", v);
        /* Outside the tail nothing changes: it is all a frame repaints. */
        for (unsigned k = 0; k < PH_HOLD_SIDE; k++) {
            const ph_hold_dot_t r = ph_hold_rest(k, v);
            if (v == 0 || r.up >= h) {
                CHECK(r.px == 0, "light %u is lit before the head at %d", k, v);
            } else if (h - r.up >= PH_HOLD_TAIL_DEG) {
                CHECK(r.opa == 190u && r.px == 6u, "light %u moves behind the tail at %d", k, v);
            }
        }
        for (unsigned j = 0; j < PH_HOLD_BEADS; j++) {
            const ph_hold_dot_t b = ph_hold_bead(j, v);
            CHECK(b.px == 0 || (b.up <= h && h - b.up < PH_HOLD_TAIL_DEG && b.up >= 0.0f &&
                                b.px <= PH_HOLD_HALO_PX && b.px % 2u == 0u),
                  "bead %u strays at %d", j, v);
        }
    }
}

/* THE TOUR IS LEFT BY FINISHING IT. It used to be ended for good by the very
 * tap and hold it was teaching. */
static void test_the_tour_waits_for_the_gesture_it_teaches(void)
{
    printf("\n== halo: the tour waits for the gesture it teaches\n");
    const unsigned n = 8u;
    for (unsigned s = 1; s < n; s++) {
        for (int want = PH_TOUR_TAP; want <= PH_TOUR_PULL; want++) {
            const ph_tour_do_t w = (ph_tour_do_t)want;
            CHECK(ph_tour_next(s, n, w, w, false) == s + 1u, "step %u: doing it", s);
            CHECK(ph_tour_next(s, n, w, PH_TOUR_ON, true) == s + 1u, "the edge goes on");
            CHECK(ph_tour_next(s, n, w, PH_TOUR_BACK, false) == s - 1u, "and back");
            CHECK(ph_tour_next(s, n, w, PH_TOUR_OTHER, false) == s, "nothing else moves it");
            for (int did = PH_TOUR_TAP; did <= PH_TOUR_PULL; did++) {
                if (did == want || did == PH_TOUR_SIDE) continue;
                CHECK(ph_tour_next(s, n, w, (ph_tour_do_t)did, false) == s,
                      "step %u wants %d and %d moved it", s, want, did);
            }
        }
    }
    /* Every line whole on the glass, measured as it is drawn: set with the
     * device's own apostrophes, which are three bytes to the fit. */
    for (unsigned s = 0; s < PH_TOUR_STEPS; s++) {
        const ph_tour_step_t *st = ph_tour_step(s);
        const struct { const char *s; ps_type_t t; int16_t y; } ln[] = {
            { st->title, PS_TYPE_TITLE, PS_Y_GUIDE_TITLE },
            { st->line1, PS_TYPE_BODY, PS_Y_GUIDE_L1 },
            { st->line2, PS_TYPE_BODY, PS_Y_GUIDE_L2 },
            { st->hint, PS_TYPE_LABEL, PS_Y_GUIDE_HINT },
        };
        for (unsigned i = 0; i < 4u; i++) {
            char set[96];
            ps_typeset(ln[i].s, set, sizeof set);
            const unsigned cap = ps_capacity(ln[i].t, ln[i].y, PR_SAFE_R);
            CHECK(strlen(set) <= cap, "step %u: \"%s\" is cut at %u", s + 1u, ln[i].s, cap);
        }
    }
    CHECK(ph_tour_next(0u, n, PH_TOUR_TAP, PH_TOUR_HOLD, false) == n, "a hold skips, at first");
    CHECK(ph_tour_next(0u, n, PH_TOUR_TAP, PH_TOUR_BACK, false) == 0u, "nothing before one");
    CHECK(ph_tour_next(3u, n, PH_TOUR_HOLD, PH_TOUR_SIDE, true) == 4u, "swiping on goes on");
    CHECK(ph_tour_next(n, n, PH_TOUR_TAP, PH_TOUR_BACK, false) == n, "over is over");
}

/* THE CHECK PAGE IS BUILT FROM THIS TABLE, SO THE TABLE HAS TO FIT IT.
 *
 * A title that needs shrinking, or a sentence that needs a fifth line, is
 * a page that looks different for one detector than for the rest - and the
 * only way that was ever found before was a photograph. */
static void test_every_check_has_plain_words_that_fit(void)
{
    printf("\n== halo: every check has plain words that fit its page\n");
    CHECK(ph_check_count() >= 12u, "the table carries the detectors");
    for (unsigned i = 0; i < ph_check_count(); i++) {
        const ph_check_t *c = ph_check_at(i);
        CHECK(c && c->id && c->title && c->looks_for, "row %u is whole", i);
        if (!c || !c->id || !c->title || !c->looks_for) continue;
        CHECK(ph_check_of(c->id) == c, "%s is found by its id, once", c->id);
        CHECK(strlen(c->title) <= PH_CHECK_TITLE_MAX, "%s: title is %u long",
              c->id, (unsigned)strlen(c->title));
        CHECK(strlen(c->looks_for) <= PH_CHECK_TEXT_MAX, "%s: sentence is %u long",
              c->id, (unsigned)strlen(c->looks_for));
        CHECK(c->prop < PH_PROP_N, "%s: a real picture", c->id);
        /* The title draws whole on the card's title line... */
        char out[64];
        bool whole = false;
        (void)ph_fit_line(c->title, PH_CARD_TITLE_Y, PH_BAND, PS_TYPE_TITLE,
                          PS_TYPE_LABEL, out, sizeof out, &whole);
        CHECK(whole, "%s: \"%s\" fits the title line", c->id, c->title);
        /* ...and the sentence in the card's four lines of 26, so a quiet
         * check never has to turn a page to say what it is. */
        char lines[6][32];
        const unsigned n = ps_wrap_even(c->looks_for, 26, &lines[0][0], 6, 32);
        CHECK(n >= 1u && n <= 4u, "%s: the sentence takes %u lines", c->id, n);
        /* Never a last line with one short word on it. */
        CHECK(n && strlen(lines[n - 1u]) >= 8u, "%s: ends on \"%s\"", c->id,
              n ? lines[n - 1u] : "");
        /* It speaks as the keeper, to a person. */
        CHECK(c->looks_for[0] == 'I' || strncmp(c->looks_for, "Walk", 4) == 0,
              "%s: in the keeper's voice", c->id);
        CHECK(c->looks_for[strlen(c->looks_for) - 1] == '.', "%s: a full sentence", c->id);
    }
    /* Every kind of attack that has its own picture has its own
     * instruction, and it fits the card without turning a page. */
    for (unsigned k = PH_PROP_DEAUTH; k <= PH_PROP_SPAM; k++) {
        const char *adv = ph_attack_advice((ph_prop_t)k);
        CHECK(adv && *adv, "attack picture %u has its own instruction", k);
        if (!adv) continue;
        char lines[6][32];
        const unsigned n = ps_wrap(adv, 26, &lines[0][0], 6, 32);
        CHECK(n >= 2u && n <= 4u, "instruction %u takes %u lines: %s", k, n, adv);
        CHECK(adv[strlen(adv) - 1] == '.', "instruction %u is a sentence", k);
    }
    CHECK(ph_attack_advice(PH_PROP_TOOLBOX) != NULL, "hacking hardware has one too");
    CHECK(ph_attack_advice(PH_PROP_CAMERA) == NULL && ph_attack_advice(PH_PROP_NONE) == NULL,
          "a thing that is not an attack keeps the general words");
    CHECK(strcmp(ph_attack_advice(PH_PROP_FLOOD), ph_attack_advice(PH_PROP_DEAUTH)) != 0,
          "a flood of fakes is not told to use mobile data");
    CHECK(ph_check_of("sys.audit") == NULL, "settings is a tool, not a check");
    CHECK(ph_check_of("nope") == NULL && ph_check_of(NULL) == NULL, "unknown is NULL");
    /* The detectors that raise attacks each show their own picture. */
    CHECK(ph_check_of("wifi.watch")->prop == PH_PROP_DEAUTH, "watch: the kicked phone");
    CHECK(ph_check_of("wifi.twin")->prop == PH_PROP_TWIN, "twin: the horned copy");
    CHECK(ph_check_of("wifi.mirage")->prop == PH_PROP_FLOOD, "mirage: the heap");
    CHECK(ph_check_of("wifi.karma")->prop == PH_PROP_KARMA, "karma: the hook");
    CHECK(ph_check_of("wifi.harvest")->prop == PH_PROP_HARVEST, "harvest: lock and key");
    CHECK(ph_check_of("wifi.tamper")->prop == PH_PROP_TAMPER, "tamper: the spanner");
    /* EVERY CHECK HAS A PICTURE. Five of them find no one thing - a grade,
     * a guard, a list, a load, a direction - and their pages showed the
     * small line glyph while the rest showed a model. Each has its own
     * now, no two checks share one, and none of the five is an attack:
     * it carries no "what to do", and no finding is ever drawn as one. */
    CHECK(ph_check_of("wifi.census")->prop == PH_PROP_CENSUS, "census: the open padlock");
    CHECK(ph_check_of("wifi.ward")->prop == PH_PROP_WARD, "ward: the shield");
    CHECK(ph_check_of("net.roster")->prop == PH_PROP_ROSTER, "roster: the devices");
    CHECK(ph_check_of("wifi.spectrum")->prop == PH_PROP_SPECTRUM, "spectrum: the bars");
    CHECK(ph_check_of("wifi.locate")->prop == PH_PROP_LOCATE, "locate: the finder");
    for (unsigned i = 0; i < ph_check_count(); i++) {
        const ph_check_t *c = ph_check_at(i);
        CHECK(c->prop != PH_PROP_NONE, "%s: has a picture, not the glyph", c->id);
        for (unsigned j = i + 1u; j < ph_check_count(); j++) {
            CHECK(c->prop != ph_check_at(j)->prop, "%s and %s: different pictures",
                  c->id, ph_check_at(j)->id);
        }
    }
    /* THE TOOLS HAVE ONE TOO. A lens with no row in the table - settings,
     * the survey, the ring editor, the ledger, the trainer - paints the
     * same card, and gets its picture by id. Each is its own, none is a
     * check's, and a check or a stranger gets none here: the check's row
     * carries its own, and the stranger keeps the glyph. */
    static const struct { const char *id; ph_prop_t prop; } tools[] = {
        { "sys.audit", PH_PROP_SYSTEM },   { "sys.survey", PH_PROP_SURVEY },
        { "sys.ring", PH_PROP_RING },      { "sys.aegis", PH_PROP_AEGIS },
        { "train.footprint", PH_PROP_FOOTPRINT },
    };
    const unsigned n_tools = (unsigned)(sizeof tools / sizeof tools[0]);
    for (unsigned i = 0; i < n_tools; i++) {
        CHECK(ph_check_of(tools[i].id) == NULL, "%s is a tool, not a check", tools[i].id);
        CHECK(ph_tool_prop_of(tools[i].id) == tools[i].prop, "%s: its own picture",
              tools[i].id);
    }
    for (unsigned i = 0; i < ph_check_count(); i++) {
        CHECK(ph_tool_prop_of(ph_check_at(i)->id) == PH_PROP_NONE,
              "%s is a check: its picture is in its row", ph_check_at(i)->id);
    }
    CHECK(ph_tool_prop_of("nope") == PH_PROP_NONE && ph_tool_prop_of(NULL) == PH_PROP_NONE &&
          ph_tool_prop_of("") == PH_PROP_NONE && ph_tool_prop_of("sys.") == PH_PROP_NONE,
          "an unknown lens keeps the glyph");
    /* Everything after the attacks is one page's picture and nothing else:
     * no instruction, never a finding, and exactly one page that shows it
     * (so no two pages share one, and none is modelled for nothing). */
    for (unsigned k = PH_PROP_CENSUS; k < PH_PROP_N; k++) {
        CHECK(ph_attack_advice((ph_prop_t)k) == NULL,
              "picture %u is a page, not an attack: no instruction", k);
        for (unsigned cat = 0; cat < PCAT_N; cat++) {
            CHECK(ph_prop_of(cat, NULL) != (ph_prop_t)k,
                  "category %u is never drawn as page picture %u", cat, k);
        }
        unsigned users = 0;
        for (unsigned i = 0; i < ph_check_count(); i++) {
            users += (ph_check_at(i)->prop == k) ? 1u : 0u;
        }
        for (unsigned i = 0; i < n_tools; i++) {
            users += (ph_tool_prop_of(tools[i].id) == (ph_prop_t)k) ? 1u : 0u;
        }
        CHECK(users == 1u, "page picture %u belongs to exactly one page (%u)", k, users);
    }
    /* One ladder, four distinct rungs, and no rung for "not yet". */
    for (unsigned a = 0; a < 4u; a++) {
        CHECK(strlen(ph_verdict_word(a)) <= 12u, "rung %u fits the pill", a);
        for (unsigned b = a + 1u; b < 4u; b++) {
            CHECK(strcmp(ph_verdict_word(a), ph_verdict_word(b)) != 0,
                  "rungs %u and %u differ", a, b);
        }
    }
    CHECK(strcmp(ph_verdict_word(4), "LISTENING") == 0 &&
          strcmp(ph_verdict_word(99), "LISTENING") == 0,
          "no verdict yet is LISTENING, never ALL QUIET");
}

static void test_the_beams_box_holds_the_beam_and_little_else(void)
{
    /* The box the beam is clipped to. Too small and the beam is cut off at
     * some bearing nobody looked at; too big and it is the whole ring again,
     * which is the cost the box exists to avoid. */
    const int16_t r0 = 163, r1 = 193;
    for (int deg = -400; deg <= 760; deg += 7) {
        for (int sweep = 3; sweep <= 60; sweep += 3) {
            const pr_rect_t b = pr_sector_box(r0, r1, (float)deg, (float)sweep, 0);
            int x0 = 9999, y0 = 9999, x1 = -9999, y1 = -9999;
            for (float a = (float)deg; a <= (float)(deg + sweep) + 0.001f; a += 0.25f) {
                for (int16_t r = r0; r <= r1; r = (int16_t)(r + (r1 - r0))) {
                    const pr_point_t p = pr_polar(r, a);
                    CHECK(p.x >= b.x && p.x < b.x + b.w && p.y >= b.y && p.y < b.y + b.h,
                          "the beam at %d+%d leaves its box at %.2f", deg, sweep, (double)a);
                    if (p.x < x0) x0 = p.x;
                    if (p.x > x1) x1 = p.x;
                    if (p.y < y0) y0 = p.y;
                    if (p.y > y1) y1 = p.y;
                }
            }
            CHECK(b.x >= x0 - 1 && b.y >= y0 - 1 && b.x + b.w - 1 <= x1 + 1 &&
                  b.y + b.h - 1 <= y1 + 1,
                  "the box at %d+%d is bigger than the beam in it", deg, sweep);
        }
    }
    /* Padded, it grows by the pad and never leaves the glass. */
    const pr_rect_t tight = pr_sector_box(r0, r1, 10.0f, 26.0f, 0);
    const pr_rect_t loose = pr_sector_box(r0, r1, 10.0f, 26.0f, 17);
    CHECK_EQ(loose.x, tight.x - 17);
    CHECK_EQ(loose.w, tight.w + 34);
    const pr_rect_t edge = pr_sector_box(200, 233, 80.0f, 20.0f, 40);
    CHECK(edge.x + edge.w <= PR_W && edge.y >= 0 && edge.y + edge.h <= PR_H,
          "a padded box ran off the panel");
    /* Given backwards, or the wrong way round, it is the same band. */
    const pr_rect_t back = pr_sector_box(r1, r0, 36.0f, -26.0f, 0);
    CHECK_EQ(back.x, tight.x);
    CHECK_EQ(back.y, tight.y);
    CHECK_EQ(back.w, tight.w);
    CHECK_EQ(back.h, tight.h);
    /* A whole turn is the whole ring. */
    const pr_rect_t all = pr_sector_box(r0, r1, 5.0f, 360.0f, 0);
    CHECK_EQ(all.w, 2 * r1 + 1);
    CHECK_EQ(all.h, 2 * r1 + 1);
}

static void test_the_beam_narrows_in_transit_and_never_vanishes(void)
{
    /* At rest, and once arrived, every span is exactly its own width. */
    for (unsigned w = 1; w <= 60u; w++) {
        CHECK_EQ(ph_beam_width((uint8_t)w, 2, 2, 0), w);
        CHECK_EQ(ph_beam_width((uint8_t)w, 0, 3, PH_BEAM_SWEEP_MS), w);
        CHECK_EQ(ph_beam_width((uint8_t)w, 0, 3, PH_BEAM_SWEEP_MS + 5000u), w);
    }
    /* In transit it is never wider than at rest, never gone, and narrowest
     * in the middle - a third, which is what the dimming it replaces was. */
    for (uint32_t t = 0; t <= PH_BEAM_SWEEP_MS; t += 7u) {
        const unsigned w52 = ph_beam_width(52, 0, 5, t);
        const unsigned w13 = ph_beam_width(13, 0, 5, t);
        CHECK(w52 <= 52u && w13 <= 13u, "the beam widened in transit at %u", (unsigned)t);
        CHECK(w52 >= 3u && w13 >= 3u, "a span vanished at %u ms", (unsigned)t);
        CHECK(w13 <= w52, "the core is wider than the halo at %u", (unsigned)t);
    }
    const unsigned mid = ph_beam_width(52, 0, 5, PH_BEAM_SWEEP_MS / 2u);
    CHECK(mid >= 15u && mid <= 19u, "mid-sweep width is %u, want a third of 52", mid);
    CHECK(ph_beam_width(52, 0, 5, 100) > mid &&
          ph_beam_width(52, 0, 5, PH_BEAM_SWEEP_MS - 100u) > mid,
          "the beam is not narrowest in the middle");
    /* A span already thinner than the floor is left as it is, not widened. */
    CHECK_EQ(ph_beam_width(2, 0, 5, PH_BEAM_SWEEP_MS / 2u), 2);
    CHECK_EQ(ph_beam_width(0, 0, 5, PH_BEAM_SWEEP_MS / 2u), 0);

    /* THE SWEEP ITSELF, as the face now draws it: it starts on the watch it
     * leaves, ends on the one it reaches, never runs backwards on the way
     * and never leaves the stretch of rim between the two. */
    for (unsigned n = 2; n <= 16u; n++) {
        for (unsigned from = 0; from < n; from++) {
            for (unsigned to = 0; to < n; to++) {
                const float a = ph_beam_deg(from, from, n, 0);
                const float b = ph_beam_deg(to, to, n, 0);
                const float lo = a < b ? a : b, hi = a < b ? b : a;
                float prev = a;
                CHECK_NEAR(ph_beam_deg(from, to, n, 0), a, 0.01);
                for (uint32_t t = 0; t <= PH_BEAM_SWEEP_MS; t += 15u) {
                    const float d = ph_beam_deg(from, to, n, t);
                    CHECK(d >= lo - 0.01f && d <= hi + 0.01f,
                          "the beam left the rim between %u and %u of %u", from, to, n);
                    CHECK(a <= b ? d >= prev - 0.01f : d <= prev + 0.01f,
                          "the beam ran backwards between %u and %u of %u", from, to, n);
                    prev = d;
                }
                CHECK_NEAR(ph_beam_deg(from, to, n, PH_BEAM_SWEEP_MS), b, 0.01);
            }
        }
    }
}

static void test_the_ping_leaves_the_dot_and_is_gone(void)
{
    CHECK_EQ(ph_ping_pad(0), 0);
    CHECK(ph_ping_opa(0) >= PH_PING_OPA - 7 && ph_ping_opa(0) <= PH_PING_OPA,
          "the ping starts at %u", ph_ping_opa(0));
    unsigned pad = 0, opa = 255, opa_steps = 0;
    for (uint32_t t = 0; t < PH_PING_MS; t++) {
        const unsigned p = ph_ping_pad(t), o = ph_ping_opa(t);
        CHECK(p >= pad, "the ring came back in at %u ms", (unsigned)t);
        CHECK(o <= opa, "the ring got stronger at %u ms", (unsigned)t);
        CHECK(p <= (unsigned)PH_PING_REACH, "the ring went %u px out", p);
        CHECK((o & 7u) == 0u, "opacity %u is not on a step of eight", o);
        if (o != opa) opa_steps++;
        pad = p;
        opa = o;
    }
    /* It gets all but the last pixel of the way out, and is nearly gone
     * when it does. */
    CHECK(pad >= (unsigned)PH_PING_REACH - 1u, "the ring only reached %u px", pad);
    CHECK(opa <= 8u, "the ring was still at %u when it arrived", opa);
    /* Few enough repaints to be worth nothing to the radio. */
    CHECK(opa_steps <= 20u, "%u opacity steps in one ping", opa_steps);
    /* And nothing at all from the end of the ping on: the rest between
     * pings draws no ring. */
    for (uint32_t t = PH_PING_MS; t < PH_PING_MS + 4000u; t += 13u) {
        CHECK_EQ(ph_ping_pad(t), 0);
        CHECK_EQ(ph_ping_opa(t), 0);
    }
    CHECK_EQ(ph_ping_opa(UINT32_MAX), 0);
    CHECK_EQ(ph_ping_pad(UINT32_MAX), 0);
}

static void test_the_keeper_glances_only_when_simply_calm(void)
{
    /* Every frame but plain calm comes back untouched, wherever the beam
     * went and however recently - above all the ones that carry a verdict. */
    for (int m = 0; m < PH_MOOD_N; m++) {
        for (int b = -720; b <= 720; b += 5) {
            for (uint32_t t = 0; t <= PH_GLANCE_MS + 200u; t += 100u) {
                const ph_mood_t g = ph_mood_glance((ph_mood_t)m, b, t);
                if (m != PH_MOOD_CALM) {
                    CHECK(g == (ph_mood_t)m, "%s was changed by a glance",
                          ph_mood_name((ph_mood_t)m));
                }
                CHECK(ph_mood_level(g) == ph_mood_level((ph_mood_t)m),
                      "a glance changed what %s says", ph_mood_name((ph_mood_t)m));
                CHECK(g == (ph_mood_t)m || g == PH_MOOD_LOOK_L || g == PH_MOOD_LOOK_R ||
                      g == PH_MOOD_LOOK_UP,
                      "a glance drew %s", ph_mood_name(g));
            }
        }
    }
    /* Calm: right of the lamp looks right, left looks left, by any name for
     * the bearing; overhead it looks up; afterwards it looks nowhere. */
    CHECK(ph_mood_glance(PH_MOOD_CALM, 90, 0) == PH_MOOD_LOOK_R, "90 is to the right");
    CHECK(ph_mood_glance(PH_MOOD_CALM, 450, 0) == PH_MOOD_LOOK_R, "450 is 90");
    CHECK(ph_mood_glance(PH_MOOD_CALM, 270, 0) == PH_MOOD_LOOK_L, "270 is to the left");
    CHECK(ph_mood_glance(PH_MOOD_CALM, -90, 0) == PH_MOOD_LOOK_L, "-90 is 270");
    CHECK(ph_mood_glance(PH_MOOD_CALM, 0, 0) == PH_MOOD_LOOK_UP, "straight up is up");
    CHECK(ph_mood_glance(PH_MOOD_CALM, 360, 0) == PH_MOOD_LOOK_UP, "360 is 0");
    CHECK(ph_mood_glance(PH_MOOD_CALM, 0, PH_GLANCE_MS) == PH_MOOD_CALM, "and that glance ends too");
    CHECK(ph_mood_glance(PH_MOOD_CALM, PH_GLANCE_DEAD_DEG, 0) == PH_MOOD_LOOK_UP, "edge of overhead");
    CHECK(ph_mood_glance(PH_MOOD_CALM, PH_GLANCE_DEAD_DEG + 1, 0) == PH_MOOD_LOOK_R, "just right of it");
    CHECK(ph_mood_glance(PH_MOOD_CALM, 360 - PH_GLANCE_DEAD_DEG, 0) == PH_MOOD_LOOK_UP, "edge of overhead");
    CHECK(ph_mood_glance(PH_MOOD_CALM, 359 - PH_GLANCE_DEAD_DEG, 0) == PH_MOOD_LOOK_L, "just left of it");
    CHECK(ph_mood_glance(PH_MOOD_CALM, 90, PH_GLANCE_MS - 1u) == PH_MOOD_LOOK_R, "still glancing");
    CHECK(ph_mood_glance(PH_MOOD_CALM, 90, PH_GLANCE_MS) == PH_MOOD_CALM, "the glance is over");
    CHECK(ph_mood_glance(PH_MOOD_CALM, 90, UINT32_MAX) == PH_MOOD_CALM, "long over");
    /* Every watch on every ring the home page can carry gets an answer on
     * its own side of the lamp. */
    for (unsigned n = 1; n <= 16u; n++) {
        for (unsigned i = 0; i < n; i++) {
            const pr_point_t p = pr_polar(PD_RING_DOT_R, ph_beam_deg(i, i, n, 0));
            const ph_mood_t g = ph_mood_glance(PH_MOOD_CALM, (int)ph_beam_deg(i, i, n, 0), 0);
            if (g == PH_MOOD_LOOK_L) CHECK(p.x < PR_CX, "looked left at a dot on the right");
            if (g == PH_MOOD_LOOK_R) CHECK(p.x > PR_CX, "looked right at a dot on the left");
            if (g == PH_MOOD_LOOK_UP) CHECK(p.y < PR_CY, "looked up at a dot below the lamp");
            CHECK(g != PH_MOOD_CALM, "a watch the keeper does not look at (n=%u i=%u)", n, i);
        }
    }
}

static void test_the_splash_names_the_build_it_is(void)
{
    char v[24];
    ph_version_short("v4.4.0", v, sizeof(v));
    CHECK(strcmp(v, "v4.4.0") == 0, "a tag reads %s", v);
    ph_version_short("v4.4.0-20-g7274cdf", v, sizeof(v));
    CHECK(strcmp(v, "v4.4.0+20") == 0, "20 past the tag reads %s", v);
    ph_version_short("v4.4.0-20-g7274cdf-dirty", v, sizeof(v));
    CHECK(strcmp(v, "v4.4.0+20") == 0, "20 past and dirty reads %s", v);
    ph_version_short("v4.5.0-dirty", v, sizeof(v));
    CHECK(strcmp(v, "v4.5.0+") == 0, "dirty on the tag reads %s", v);
    ph_version_short("v4.5.0-rc1", v, sizeof(v));
    CHECK(strcmp(v, "v4.5.0+") == 0, "a suffix that is not a count reads %s", v);
    ph_version_short("v4.5.0-12", v, sizeof(v));
    CHECK(strcmp(v, "v4.5.0+") == 0, "digits with no hash are not a count: %s", v);
    ph_version_short("v4.5.0-", v, sizeof(v));
    CHECK(strcmp(v, "v4.5.0+") == 0, "a bare dash reads %s", v);
    ph_version_short("7274cdf", v, sizeof(v));
    CHECK(strcmp(v, "7274cdf") == 0, "no tag at all reads %s", v);
    ph_version_short("", v, sizeof(v));
    CHECK(v[0] == '\0', "nothing reads as something");
    memset(v, 'x', sizeof(v));
    ph_version_short(NULL, v, sizeof(v));
    CHECK(v[0] == '\0', "NULL reads as something");

    /* Any buffer, down to none: terminated, never past the end, and whatever
     * fits is the start of the full answer. */
    const char *const in[] = { "v4.4.0-20-g7274cdf-dirty", "v10.20.30-1234-gabcdef0",
                               "v4.5.0-dirty", "v4.4.0", "-", "--", "-5-g", "" };
    for (unsigned k = 0; k < sizeof(in) / sizeof(in[0]); k++) {
        char full[40];
        ph_version_short(in[k], full, sizeof(full));
        for (size_t cap = 0; cap <= 16u; cap++) {
            char buf[18];
            memset(buf, '#', sizeof(buf));
            ph_version_short(in[k], buf, cap);
            CHECK(buf[cap] == '#' && buf[cap + 1u] == '#', "wrote past a %u byte buffer", (unsigned)cap);
            if (cap == 0u) {
                CHECK(buf[0] == '#', "wrote to a buffer of none");
                continue;
            }
            /* memchr, not strnlen: that one is POSIX, not C11, and the CI
             * compiler is told C11 and means it. */
            const char *nul = memchr(buf, 0, cap);
            const size_t len = nul ? (size_t)(nul - buf) : cap;
            CHECK(len < cap, "not terminated in %u bytes", (unsigned)cap);
            CHECK(strncmp(buf, full, len) == 0, "'%s' cut to %u is '%s'", in[k], (unsigned)cap, buf);
        }
    }
    /* The splash's line has room for the longest answer a release can give. */
    ph_version_short("v99.99.99-9999-gabcdef0-dirty", v, sizeof(v));
    CHECK(strcmp(v, "v99.99.99+9999") == 0, "the longest version reads %s", v);
    /* EVERY LINE OF THE SPLASH STAYS INSIDE ITS RING. The ring is drawn at
     * PS_RING_R, well inside the glass, so "fits on the glass" is not the
     * question: the fence line fitted the glass and touched the ring. */
    const int16_t ring = (int16_t)(PS_RING_R - PH_SPLASH_RING_GAP);
    CHECK(ps_capacity(PS_TYPE_LABEL, PH_SPLASH_VER_Y, ring) >= strlen(v),
          "the splash's version line cannot hold %s", v);
    CHECK(ps_capacity(PS_TYPE_METRIC, PH_SPLASH_NAME_Y, ring) >= strlen("PHAROS"),
          "the name does not fit inside the splash ring");
    CHECK(ps_capacity(PS_TYPE_LABEL, PH_SPLASH_FENCE_Y, ring) >= strlen(PH_SPLASH_FENCE_OK),
          "'%s' does not fit inside the splash ring (%u)", PH_SPLASH_FENCE_OK,
          ps_capacity(PS_TYPE_LABEL, PH_SPLASH_FENCE_Y, ring));
    CHECK(ps_capacity(PS_TYPE_LABEL, PH_SPLASH_FENCE_Y, ring) >= strlen(PH_SPLASH_FENCE_BAD),
          "'%s' does not fit inside the splash ring", PH_SPLASH_FENCE_BAD);
    /* ...and where and what it was, it did not: the fault, kept as a test. */
    CHECK(ps_capacity(PS_TYPE_LABEL, 160, ring) < strlen("RECEIVE ONLY - FENCE CLEAN"),
          "the old fence row passes too, so this test proves nothing");
    /* The lines are in order and clear of each other and of the keeper. */
    CHECK(PH_SPLASH_KEEPER_Y + PH_KEEPER_BIG_H / 2 <
          PH_SPLASH_NAME_Y - (int)PS_TYPE_PX[PS_TYPE_METRIC] / 2 + 8,
          "the name is drawn over the keeper's feet");
    CHECK(PH_SPLASH_NAME_Y + (int)PS_TYPE_PX[PS_TYPE_METRIC] / 2 <=
          PH_SPLASH_FENCE_Y - (int)PS_TYPE_PX[PS_TYPE_LABEL] / 2 + 6,
          "the fence line is drawn over the name");
    CHECK(PH_SPLASH_FENCE_Y + (int)PS_TYPE_PX[PS_TYPE_LABEL] / 2 <=
          PH_SPLASH_VER_Y - (int)PS_TYPE_PX[PS_TYPE_LABEL] / 2,
          "the version is drawn over the fence line");
}

/* THE LIST PAGE'S CARDS FOLLOW THE GLASS.
 *
 * These numbers were worked out inside the HUD and are pinned here as they
 * were photographed: four cards centred at -91, -25, 41 and 107, the outer
 * two 360 wide and the inner two 420. A list that is all on one page is laid
 * out for the rows it has, about the same centre, and a card is never wider
 * than its mirror. */
static void test_the_list_cards_follow_the_glass(void)
{
    static const int16_t k_dy4[PH_ROWS] = { -91, -25, 41, 107 };
    for (unsigned i = 0; i < PH_ROWS; i++) {
        CHECK_EQ(ph_list_dy(i, PH_ROWS), k_dy4[i]);
    }
    CHECK_EQ(ph_list_w(0, PH_ROWS), 360);
    CHECK_EQ(ph_list_w(1, PH_ROWS), 420);
    CHECK_EQ(ph_list_w(2, PH_ROWS), 420);
    CHECK_EQ(ph_list_w(3, PH_ROWS), 360);

    for (unsigned n = 1; n <= PH_ROWS; n++) {
        int sum = 0;
        for (unsigned i = 0; i < n; i++) {
            const int16_t dy = ph_list_dy(i, n);
            const int16_t w = ph_list_w(i, n);
            sum += dy;
            CHECK_EQ(w, ph_list_w(n - 1u - i, n));
            CHECK(w <= PH_LIST_W_MAX && w >= ph_list_w(0, n),
                  "card %u of %u is %d wide", i, n, w);
            /* Every corner of the card is on the glass: the corner circles'
             * centres are inside the safe radius less their own radius. */
            const int far = abs(dy) + PH_ROW_H / 2 - PH_LIST_R;
            const int half = w / 2 - PH_LIST_R;
            CHECK(far * far + half * half <=
                      (PR_SAFE_R - PH_LIST_R) * (PR_SAFE_R - PH_LIST_R),
                  "card %u of %u leaves the glass (%d wide at %d)", i, n, w, dy);
            if (i) {
                CHECK_EQ(dy - ph_list_dy(i - 1u, n), PH_ROW_H + PH_ROW_GAP);
            }
        }
        /* the stack keeps its centre, a little below the middle */
        CHECK_EQ(sum, 8 * (int)n);
    }
    /* out of range asks for the full page, never for nothing */
    CHECK_EQ(ph_list_w(0, 0), ph_list_w(0, PH_ROWS));
    CHECK_EQ(ph_list_w(0, 9), ph_list_w(0, PH_ROWS));
    CHECK_EQ(ph_list_dy(7, 2), ph_list_dy(1, 2));
}

/* A DETECTOR'S ROW IS DRAWN ON THOSE CARDS, AND WHAT IT MAY HOLD MUST FIT.
 *
 * The row contract fixes the sizes (a left of 25 characters, a right and a
 * middle reading of 11), so the fit is checked against the contract and not
 * against the rows somebody happened to look at. The value is never the
 * half that is cut. */
static void test_a_lens_row_fits_the_card_it_is_drawn_on(void)
{
    struct pharos_lens_row r;
    const unsigned right_max = (unsigned)sizeof(r.right) - 1u;

    for (unsigned n = 1; n <= PH_ROWS; n++) {
        const int16_t narrow = ph_list_text_w(n, true);
        const int16_t wide = ph_list_text_w(n, false);
        CHECK(narrow > 0 && wide > narrow, "list of %u: text %d, %d", n, narrow, wide);
        /* a conclusion, set small above a thing's name */
        CHECK(ps_text_w(PS_TYPE_MICRO, right_max) <= narrow,
              "list of %u: the small line cuts a conclusion", n);
        /* the text and the reading beside it never share a pixel */
        CHECK(PH_LIST_PAD + narrow + PH_LIST_ASIDE_W + PH_LIST_CHEV_W + 10
                  <= ph_list_w(0, n),
              "list of %u: the columns overlap", n);
    }
    /* "2m ago", "c11 -75": the reading at the right edge is a short one */
    CHECK(ps_text_w(PS_TYPE_MICRO, 7) <= PH_LIST_ASIDE_W,
          "seven characters need %d of %d", ps_text_w(PS_TYPE_MICRO, 7),
          PH_LIST_ASIDE_W);
}

/* A LABEL AND ITS VALUE SHARE ONE LINE, AND THE VALUE IS NEVER CUT.
 *
 * Every length the contract allows, in every list, at the widest a face can
 * be. The glass is kinder than this (Inter is narrower than the counting
 * rule), so what holds here holds there. */
static void test_a_label_and_its_value_share_a_line(void)
{
    struct pharos_lens_row r;
    const unsigned left_max = (unsigned)sizeof(r.left) - 1u;
    const unsigned right_max = (unsigned)sizeof(r.right) - 1u;
    const unsigned mid_max = (unsigned)sizeof(r.mid) - 1u;
    /* a label with its short reading after it: "Ch 6, peak . 3 ap" */
    const unsigned label_max = left_max + 3u + mid_max;
    ph_pair_fit_t f;

    CHECK_EQ(ph_list_pair_w(PH_ROWS, false), 322);
    CHECK_EQ(ph_list_pair_w(PH_ROWS, true), 308);
    CHECK(left_max + 4u + mid_max < PH_ROW_LABEL_MAX,
          "a label and its reading do not fit their buffer");

    for (unsigned n = 1; n <= PH_ROWS; n++) {
        for (unsigned door = 0; door < 2u; door++) {
            const int16_t col = ph_list_pair_w(n, door != 0u);
            /* the value ends before the chevron begins, with air between */
            CHECK(col > 0 && PH_LIST_PAD + col + (door ? PH_LIST_CHEV_W + 10 + 4 : 14)
                                 <= ph_list_w(0, n),
                  "list of %u: a value runs into the card's edge", n);
            for (unsigned ll = 1; ll <= label_max; ll++) {
                for (unsigned vl = 1; vl <= right_max; vl++) {
                    const int16_t lw[2] = { ps_text_w(PS_TYPE_BODY, ll),
                                            ps_text_w(PS_TYPE_LABEL, ll) };
                    const int16_t vw[2] = { ps_text_w(PS_TYPE_TITLE, vl),
                                            ps_text_w(PS_TYPE_BODY, vl) };
                    ph_pair_fit(col, lw, vw, &f);
                    const int16_t v_at = vw[f.value_type == PS_TYPE_TITLE ? 0 : 1];
                    const int16_t l_at = lw[f.label_type == PS_TYPE_BODY ? 0 : 1];
                    CHECK(f.value_type == PS_TYPE_TITLE || f.value_type == PS_TYPE_BODY,
                          "a value in a face nobody chose");
                    CHECK(f.label_type == PS_TYPE_BODY || f.label_type == PS_TYPE_LABEL,
                          "a label in a face nobody chose");
                    CHECK(f.value_w == v_at && f.value_w <= col,
                          "list of %u: a value of %u is cut (%d of %d)", n, vl,
                          f.value_w, v_at);
                    CHECK(f.label_w + PH_PAIR_GAP + f.value_w <= col,
                          "list of %u: label %u and value %u overlap", n, ll, vl);
                    if (f.whole) {
                        CHECK(f.label_w >= l_at, "a label called whole is cut");
                    } else {
                        /* nothing is cut until both have given ground... */
                        CHECK(f.label_type == PS_TYPE_LABEL &&
                                  f.value_type == PS_TYPE_BODY,
                              "list of %u: %u and %u cut before stepping down", n, ll, vl);
                        /* ...and what is left still reads as a label */
                        CHECK(f.label_w >= ps_text_w(PS_TYPE_LABEL, 12),
                              "list of %u: a cut label keeps %d px", n, f.label_w);
                    }
                    /* a pair that fits as designed is drawn as designed */
                    if (lw[0] + PH_PAIR_GAP + vw[0] <= col) {
                        CHECK(f.whole && f.label_type == PS_TYPE_BODY &&
                                  f.value_type == PS_TYPE_TITLE,
                              "list of %u: %u and %u stepped down for nothing", n, ll, vl);
                    }
                    /* the label gives ground before the value does */
                    if (f.value_type == PS_TYPE_BODY) {
                        CHECK(f.label_type == PS_TYPE_LABEL,
                              "the value shrank before its label");
                    }
                }
            }
        }
    }

    /* "Following you" and "0": as designed, and the label has the rest */
    {
        const int16_t col = ph_list_pair_w(PH_ROWS, false);
        const int16_t lw[2] = { ps_text_w(PS_TYPE_BODY, 13), ps_text_w(PS_TYPE_LABEL, 13) };
        const int16_t vw[2] = { ps_text_w(PS_TYPE_TITLE, 1), ps_text_w(PS_TYPE_BODY, 1) };
        ph_pair_fit(col, lw, vw, &f);
        CHECK(f.whole && f.label_type == PS_TYPE_BODY && f.value_type == PS_TYPE_TITLE,
              "a short pair is not set large");
        CHECK_EQ(f.label_w, col - PH_PAIR_GAP - vw[0]);
    }
    /* nothing to fit, and nowhere to fit it */
    {
        const int16_t lw[2] = { 100, 80 };
        const int16_t vw[2] = { 60, 40 };
        ph_pair_fit(0, lw, vw, &f);
        CHECK(f.value_w == 0 && f.label_w == 0 && !f.whole, "a pair in no room");
        ph_pair_fit(300, NULL, vw, &f);
        CHECK(f.value_w == 0 && !f.whole, "a pair with no label widths");
        ph_pair_fit(300, lw, vw, NULL);
    }
}

/* A CAPTION IS SET AS ONE. A NAME IS NOT TOUCHED. */
static void test_a_caption_is_set_as_one(void)
{
    char b[PH_ROW_LABEL_MAX];
    struct pharos_lens_row r;
    ph_row_face_t f;

    CHECK(ph_caption("trackers seen", b, sizeof b) == 13u &&
              strcmp(b, "Trackers seen") == 0, "'%s'", b);
    /* a column's gap is one space on a card */
    ph_caption("model  (it says)", b, sizeof b);
    CHECK(strcmp(b, "Model (it says)") == 0, "'%s'", b);
    ph_caption("  channel   (camped)  ", b, sizeof b);
    CHECK(strcmp(b, "Channel (camped)") == 0, "'%s'", b);
    /* only the first letter, and only when it is one */
    ph_caption("sub-GHz / NFC / IR", b, sizeof b);
    CHECK(strcmp(b, "Sub-GHz / NFC / IR") == 0, "'%s'", b);
    ph_caption("802.11w (MFP)", b, sizeof b);
    CHECK(strcmp(b, "802.11w (MFP)") == 0, "'%s'", b);
    ph_caption("WPS heard since", b, sizeof b);
    CHECK(strcmp(b, "WPS heard since") == 0, "'%s'", b);
    ph_caption("\xC3\xA9t\xC3\xA9", b, sizeof b);
    CHECK(strcmp(b, "\xC3\xA9t\xC3\xA9") == 0, "a letter that is not ours was changed");
    /* nothing is nothing */
    CHECK(ph_caption("", b, sizeof b) == 0u && !b[0], "an empty caption");
    CHECK(ph_caption(NULL, b, sizeof b) == 0u && !b[0], "no caption");
    CHECK(ph_caption("   ", b, sizeof b) == 0u && !b[0], "a caption of spaces");
    CHECK(ph_caption("abc", NULL, 8) == 0u && ph_caption("abc", b, 0) == 0u,
          "nowhere to write");
    /* cut for room: on a whole character, with no space left hanging */
    CHECK(ph_caption("abc\xC3\xA9", b, 5) == 3u && strcmp(b, "Abc") == 0,
          "half a character: '%s'", b);
    CHECK(ph_caption("ab cd", b, 4) == 2u && strcmp(b, "Ab") == 0,
          "a cut caption ends in a space: '%s'", b);

    /* a pair's short reading follows its label; the value has the edge */
    memset(&r, 0, sizeof(r));
    snprintf(r.left, sizeof(r.left), "ch 6, peak");
    snprintf(r.mid, sizeof(r.mid), "3 ap");
    snprintf(r.right, sizeof(r.right), "-52 dBm");
    ph_row_face(&r, false, false, &f);
    ph_row_label(&f, b, sizeof b);
    CHECK(strcmp(b, "Ch 6, peak \xC2\xB7 3 ap") == 0, "'%s'", b);
    /* with no room for the reading it is left off whole, never cut */
    ph_row_label(&f, b, 14);
    CHECK(strcmp(b, "Ch 6, peak") == 0, "half a reading: '%s'", b);

    /* a name heard from the air is drawn as it was heard */
    memset(&r, 0, sizeof(r));
    snprintf(r.left, sizeof(r.left), "linksys  2.4");
    snprintf(r.right, sizeof(r.right), "grade E");
    snprintf(r.mid, sizeof(r.mid), "c6 -40");
    r.thing = true;
    ph_row_face(&r, true, false, &f);
    CHECK(ph_row_label(&f, b, sizeof b) == 12u && strcmp(b, "linksys  2.4") == 0,
          "a name was rewritten: '%s'", b);
    CHECK(ph_row_label(&f, b, 4) == 3u && strcmp(b, "lin") == 0, "'%s'", b);

    /* a sentence is a caption too, and its reading stays at the edge */
    memset(&r, 0, sizeof(r));
    snprintf(r.left, sizeof(r.left), "a pentest device is here");
    snprintf(r.mid, sizeof(r.mid), "2m ago");
    ph_row_face(&r, false, false, &f);
    ph_row_label(&f, b, sizeof b);
    CHECK(strcmp(b, "A pentest device is here") == 0, "'%s'", b);

    /* the longest row the contract allows fits its buffer whole */
    memset(&r, 0, sizeof(r));
    memset(r.left, 'm', sizeof(r.left) - 1u);
    memset(r.mid, 'm', sizeof(r.mid) - 1u);
    snprintf(r.right, sizeof(r.right), "1");
    ph_row_face(&r, false, false, &f);
    CHECK(ph_row_label(&f, b, sizeof b) ==
              sizeof(r.left) - 1u + 4u + sizeof(r.mid) - 1u,
          "the longest label lost its reading: '%s'", b);

    CHECK(ph_row_label(NULL, b, sizeof b) == 0u && !b[0], "no row has a label");
    CHECK(ph_row_label(&f, NULL, 8) == 0u, "nowhere to write");
}

/* WHAT KIND OF ROW IT IS, AND WHICH HALF GOES WHERE. */
static void test_a_row_leads_with_what_it_is_read_for(void)
{
    struct pharos_lens_row r;
    ph_row_face_t f;

    /* a label and its value: the label at the left, the value at the edge */
    memset(&r, 0, sizeof(r));
    snprintf(r.left, sizeof(r.left), "following you");
    snprintf(r.right, sizeof(r.right), "0");
    r.tone = PHAROS_TONE_GOOD;
    ph_row_face(&r, false, false, &f);
    CHECK(f.shape == PH_ROW_PAIR && strcmp(f.name, "following you") == 0 &&
              strcmp(f.value, "0") == 0 && !f.kicker[0],
          "a pair is not one: '%s' / '%s'", f.name, f.value);
    CHECK(f.ink == PH_ROW_INK_GOOD && !f.door && !f.aside[0], "a reading is not a door");

    /* a thing: its name leads, under what was concluded about it */
    memset(&r, 0, sizeof(r));
    snprintf(r.left, sizeof(r.left), "CoffeeShop");
    snprintf(r.right, sizeof(r.right), "grade E");
    snprintf(r.mid, sizeof(r.mid), "c11 -75");
    r.tone = PHAROS_TONE_BAD;
    r.thing = true;
    ph_row_face(&r, true, false, &f);
    CHECK(f.shape == PH_ROW_THING && strcmp(f.name, "CoffeeShop") == 0 &&
              strcmp(f.kicker, "grade E") == 0 && !f.value[0],
          "a thing's name does not lead: '%s' over '%s'", f.kicker, f.name);
    CHECK(strcmp(f.aside, "c11 -75") == 0, "the reading between them is lost");
    CHECK(f.ink == PH_ROW_INK_BAD && f.door, "a row that opens has no chevron");

    /* a sentence: the only line, and never an empty one beside a label */
    memset(&r, 0, sizeof(r));
    snprintf(r.left, sizeof(r.left), "4 drop clients if hit");
    r.tone = PHAROS_TONE_WARN;
    ph_row_face(&r, false, false, &f);
    CHECK(f.shape == PH_ROW_LINE && strcmp(f.name, "4 drop clients if hit") == 0 &&
              !f.kicker[0] && !f.value[0],
          "a sentence is drawn as a label with no value");
    CHECK(f.ink == PH_ROW_INK_WARN, "a sentence keeps its tone");

    /* a thing nobody could name still says what was concluded */
    memset(&r, 0, sizeof(r));
    snprintf(r.right, sizeof(r.right), "in range");
    r.thing = true;
    ph_row_face(&r, false, false, &f);
    CHECK(f.shape == PH_ROW_THING && strcmp(f.name, "in range") == 0 && !f.kicker[0],
          "a nameless thing is blank");

    /* an indent was for a column, and a card has none */
    memset(&r, 0, sizeof(r));
    snprintf(r.left, sizeof(r.left), "  \"CoffeeShop\"");
    snprintf(r.right, sizeof(r.right), "shop/cafe");
    r.thing = true;
    ph_row_face(&r, false, false, &f);
    CHECK(strcmp(f.name, "\"CoffeeShop\"") == 0 && strcmp(f.kicker, "shop/cafe") == 0,
          "a card starts its line with spaces: '%s'", f.name);
    /* a value with nothing to label it is the line, not half a pair */
    memset(&r, 0, sizeof(r));
    snprintf(r.left, sizeof(r.left), "   ");
    snprintf(r.right, sizeof(r.right), "7");
    ph_row_face(&r, false, false, &f);
    CHECK(f.shape == PH_ROW_LINE && strcmp(f.name, "7") == 0 && !f.value[0],
          "a blank label is not no label");

    /* a control wears the accent unless its state is worth a colour */
    memset(&r, 0, sizeof(r));
    snprintf(r.left, sizeof(r.left), "theme");
    snprintf(r.right, sizeof(r.right), "Beacon");
    r.tappable = true;
    ph_row_face(&r, false, true, &f);
    CHECK(f.ink == PH_ROW_INK_OURS && f.door, "a control does not look like one");
    r.tone = PHAROS_TONE_WARN;
    ph_row_face(&r, false, true, &f);
    CHECK(f.ink == PH_ROW_INK_WARN && f.door, "a control hides its warning");

    /* context is quiet, and the device on its own limits is ours */
    memset(&r, 0, sizeof(r));
    snprintf(r.left, sizeof(r.left), "address");
    snprintf(r.right, sizeof(r.right), "a1:b2:c3");
    r.tone = PHAROS_TONE_DIM;
    ph_row_face(&r, false, false, &f);
    CHECK(f.ink == PH_ROW_INK_QUIET, "context shouts");
    r.tone = PHAROS_TONE_LIMIT;
    ph_row_face(&r, false, false, &f);
    CHECK(f.ink == PH_ROW_INK_OURS, "a limit is drawn as a verdict");

    /* nothing in, nothing out - and never a NULL to print */
    ph_row_face(NULL, true, false, &f);
    CHECK(f.name && f.kicker && f.aside && f.value && !f.name[0] && !f.door && f.stays,
          "no row is not an empty row");
    ph_row_face(&r, true, false, NULL);
}

/* WHICH ROWS LIGHT UNDER A FINGER: ONLY THOSE THAT LEAD SOMEWHERE. */
static void test_a_row_that_stays_does_not_light(void)
{
    struct pharos_lens_row r;
    ph_row_face_t f;

    /* a reading on a page that opens nothing: touching it does nothing */
    memset(&r, 0, sizeof(r));
    snprintf(r.left, sizeof(r.left), "trackers seen");
    snprintf(r.right, sizeof(r.right), "5");
    ph_row_face(&r, false, false, &f);
    CHECK(f.stays && !f.door, "a reading lights as if it led somewhere");

    /* a network in a list where every row opens: the next page is new */
    r.thing = true;
    ph_row_face(&r, true, false, &f);
    CHECK(!f.stays && f.door, "a row that opens a page does not answer the finger");

    /* a setting that changes where it is: the new value is its answer */
    memset(&r, 0, sizeof(r));
    snprintf(r.left, sizeof(r.left), "brightness");
    snprintf(r.right, sizeof(r.right), "50%%");
    r.tappable = true;
    ph_row_face(&r, true, true, &f);
    CHECK(f.stays && f.door, "a control that stays put lights under the finger");
    ph_row_face(&r, false, true, &f);
    CHECK(f.stays && f.door, "a control with nothing to open lights");

    /* the same lens, a row it only reports and can say more about */
    r.tappable = false;
    ph_row_face(&r, true, true, &f);
    CHECK(!f.stays && f.door, "a report that opens does not answer the finger");
    /* ...and one it can say nothing more about */
    ph_row_face(&r, false, true, &f);
    CHECK(f.stays && !f.door, "a bare report is drawn as a door");
}

static void test_a_busy_lens_does_not_empty_its_page(void)
{
    ph_list_hold_t h;
    unsigned held;

    /* a list drawn with 26 rows, then paints that could read only some */
    ph_list_hold_reset(&h);
    CHECK(ph_list_hold_take(&h, 26, true), "a list with rows waits to be drawn");
    CHECK(!ph_list_hold_take(&h, 9, true), "one short answer shrank the list");
    CHECK(!ph_list_hold_take(&h, 0, true), "one empty answer emptied the page");
    CHECK(ph_list_hold_take(&h, 26, true) && h.misses == 0 && h.shown == 26,
          "a whole answer after a short one is not drawn");

    /* a new row is believed at once */
    CHECK(ph_list_hold_take(&h, 27, true) && h.shown == 27, "a new row waits");

    /* a list that did shrink is believed: after the hold, not before it */
    held = 0;
    while (!ph_list_hold_take(&h, 20, true) && held < 100u) {
        held++;
    }
    CHECK(held == PH_LIST_HOLD, "a shrunken list was held %u paints, not %u",
          held, (unsigned)PH_LIST_HOLD);
    CHECK(h.shown == 20 && ph_list_hold_take(&h, 20, true),
          "a list at its new length is held again");

    /* a list that empties is believed the same way */
    held = 0;
    while (!ph_list_hold_take(&h, 0, true) && held < 100u) {
        held++;
    }
    CHECK(held == PH_LIST_HOLD && h.shown == 0 && ph_list_hold_take(&h, 0, true),
          "an emptied list is never drawn empty (%u)", held);

    /* nothing drawn yet: rows at once, "nothing" after a moment's doubt */
    ph_list_hold_reset(&h);
    CHECK(ph_list_hold_take(&h, 3, true), "a fresh list with rows waits");
    ph_list_hold_reset(&h);
    held = 0;
    while (!ph_list_hold_take(&h, 0, true) && held < 100u) {
        held++;
    }
    CHECK(held == PH_LIST_HOLD_EMPTY, "an empty page waited %u paints, not %u",
          held, (unsigned)PH_LIST_HOLD_EMPTY);
    ph_list_hold_reset(&h);
    CHECK(!ph_list_hold_take(&h, 0, true) && ph_list_hold_take(&h, 5, true),
          "rows after a busy first paint are held back");

    /* an answer cut short while it was read is a miss, whatever its count */
    ph_list_hold_reset(&h);
    CHECK(ph_list_hold_take(&h, 8, true), "a fresh list with rows waits");
    CHECK(!ph_list_hold_take(&h, 12, false), "half a page was drawn as a page");
    CHECK(ph_list_hold_take(&h, 12, true) && h.shown == 12,
          "the whole answer after it is not drawn");
    held = 0;
    while (!ph_list_hold_take(&h, 6, false) && held < 100u) {
        held++;
    }
    CHECK(held == PH_LIST_HOLD && h.shown == 6,
          "a lens that stays busy freezes the page for ever (%u)", held);

    /* a tap is answered inside a tenth of a second; a blink is outlasted */
    CHECK(PH_LIST_HOLD_EMPTY >= 1 && PH_LIST_HOLD_EMPTY <= 2,
          "an empty page keeps a tap waiting");
    CHECK(PH_LIST_HOLD >= 4 && PH_LIST_HOLD <= 20,
          "the hold is a blink or a freeze");
    CHECK(ph_list_hold_take(NULL, 0, true), "no state is no hold");
}

static void test_halo_who_may_interrupt(void)
{
    banner("halo: a sure attack interrupts, and so does Bluetooth spam");
    static const char *const others[] = { "wifi.watch", "wifi.mirage", "wifi.karma",
        "wifi.twin", "wifi.squall", "wifi.harvest", "wifi.sentinel", "mic.whisper" };
    for (unsigned i = 0; i < sizeof others / sizeof others[0]; i++) {
        CHECK(!ph_attack_interrupts(PH_CONF_MED, others[i]), "%s: possible waits", others[i]);
        CHECK(ph_attack_interrupts(PH_CONF_HIGH, others[i]), "%s: sure does not", others[i]);
        /* What has stopped is said in that attack's own terms: a tone, a
         * jammed band and a changed site are not "this network". */
        const bool net = strcmp(others[i], "wifi.squall") != 0 &&
                         strcmp(others[i], "wifi.sentinel") != 0 &&
                         strcmp(others[i], "mic.whisper") != 0;
        CHECK((strstr(ph_attack_stopped(others[i]), "network") != NULL) == net,
              "%s: %s", others[i], ph_attack_stopped(others[i]));
        CHECK(strstr(ph_attack_stopped(others[i]), "Tap me to clear") != NULL,
              "%s says how to clear it", others[i]);
        CHECK(strlen(ph_attack_stopped(others[i])) <=
              strlen(ph_attack_stopped("wifi.watch")), "%s fits where Watch's does", others[i]);
    }
    CHECK(ph_attack_interrupts(PH_CONF_MED, "rf.rival"), "spam interrupts as possible");
    CHECK(!ph_attack_interrupts(PH_CONF_LOW, "rf.rival"), "but not on a weak sign");
    CHECK(!ph_attack_interrupts(PH_CONF_MED, NULL), "nor from nobody");
    CHECK(strstr(ph_attack_stopped("rf.rival"), "Bluetooth") != NULL,
          "and its card does not talk about a network");
}

/* EVERY CHECK THAT CAN RAISE ITS VOICE IS EITHER AN ATTACK WITH WORDS FOR
 * IT, OR IS SAID NOT TO BE ONE.
 *
 * The list of attacks was a table in the UI that named nine checks. Ward was
 * not one of them, so the one check that guards a single network could go to
 * ALARM on the ring and never reach WHAT I FOUND, the card or the sound. The
 * table is here now, where a check added without an answer fails the suite. */
static void test_halo_every_check_is_an_attack_or_not(void)
{
    banner("halo: every check is an attack with words, or is said not to be one");
    static const char *const not_attacks[] = {
        "wifi.census", "wifi.probe", "ble.vigil", "net.roster",
        "wifi.spectrum", "wifi.locate",
    };
    for (unsigned i = 0; i < ph_check_count(); i++) {
        const char *id = ph_check_at(i)->id;
        const char *say = ph_attack_say(id);
        bool listed = false;
        for (unsigned k = 0; k < sizeof not_attacks / sizeof not_attacks[0]; k++) {
            listed = listed || strcmp(id, not_attacks[k]) == 0;
        }
        CHECK((say != NULL) != listed, "%s: %s", id,
              say ? "an attack AND on the not-an-attack list" : "has no answer");
        if (say) {
            CHECK(strlen(say) < PSG_NAME, "\"%s\" does not fit the book", say);
            CHECK(ph_prop_of(PCAT_ATTACK, say) != PH_PROP_NONE, "%s has a picture", id);
            CHECK(ph_attack_stopped(id)[0], "%s can be said to have stopped", id);
        }
    }
    CHECK(ph_attack_say("wifi.ward") != NULL, "Ward's alarm is an attack");
    CHECK(ph_attack_say("wifi.watch") && strcmp(ph_attack_say("wifi.watch"),
          "someone is deauthing") == 0, "and Watch's words did not change");
    CHECK(ph_attack_say(NULL) == NULL && ph_attack_say("sys.audit") == NULL,
          "nobody, and a page, raise no attack");
}

/* A SOUND FOLLOWS THE SAME SCALE THE RING DOES.
 *
 * The chime under an open page was taken from its score, whatever the score
 * measured: the System page's is the battery, and it played the ALARM chime
 * as the charge passed 75%. A lens whose score is not a threat scale says
 * its own severity (has_alert), and that is what is sounded. */
static void test_halo_a_chime_follows_the_threat_not_the_number(void)
{
    banner("halo: a chime follows the threat, not whatever the number measures");
    struct pharos_lens_display d;
    memset(&d, 0, sizeof d);
    CHECK_EQ(ph_chime_band(NULL), 0);
    CHECK_EQ(ph_chime_band(&d), 0);
    /* The battery at 80%, on a page that says it is no threat. */
    d.has_score = true; d.score = 80; d.has_alert = true; d.alert = 0;
    CHECK_EQ(ph_chime_band(&d), 0);
    /* Proximity on FIND IT: walking toward your own target is not an alarm. */
    d.score = 95;
    CHECK_EQ(ph_chime_band(&d), 0);
    /* A lens stating its severity is sounded at that severity... */
    d.score = 10; d.alert = 3;
    CHECK_EQ(ph_chime_band(&d), 4);
    d.alert = 2;
    CHECK_EQ(ph_chime_band(&d), 3);
    d.alert = 1;
    CHECK_EQ(ph_chime_band(&d), 1);
    /* ...and one whose score IS the threat keeps the bands it had. */
    memset(&d, 0, sizeof d);
    d.has_score = true;
    static const struct { uint8_t score, band; } k[] = {
        { 0, 0 }, { 19, 0 }, { 20, 1 }, { 39, 1 }, { 40, 2 }, { 59, 2 },
        { 60, 3 }, { 74, 3 }, { 75, 4 }, { 100, 4 },
    };
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
        d.score = k[i].score;
        CHECK(ph_chime_band(&d) == k[i].band, "score %u", k[i].score);
    }
    /* A lens that cannot hear, and a drill's simulation, say nothing here. */
    d.score = 90; d.deaf = true;
    CHECK_EQ(ph_chime_band(&d), 0);
}

/* THE LOUDER ALERT IS THE ONE THAT PLAYS.
 *
 * A request that arrived while any chime was sounding was dropped, so the
 * ALARM for an attack that began during the two notes of a lesser warning
 * was never heard at all. */
static void test_audio_the_louder_alert_wins(void)
{
    banner("audio: a louder alert is not dropped behind a quieter one");
    CHECK(pharos_audio_takes(PHAROS_ALERT_ALARM, PHAROS_ALERT_NONE, PHAROS_ALERT_NONE),
          "nothing sounding: it plays");
    CHECK(pharos_audio_takes(PHAROS_ALERT_ACK, PHAROS_ALERT_NONE, PHAROS_ALERT_NONE),
          "even a tick");
    CHECK(pharos_audio_takes(PHAROS_ALERT_ALARM, PHAROS_ALERT_NONE, PHAROS_ALERT_SUSPECT),
          "an alarm over a playing warning");
    CHECK(pharos_audio_takes(PHAROS_ALERT_ALARM, PHAROS_ALERT_NOTICE, PHAROS_ALERT_ACK),
          "and over a waiting notice");
    CHECK(pharos_audio_takes(PHAROS_ALERT_SUSPECT, PHAROS_ALERT_NONE, PHAROS_ALERT_CLEAR),
          "a warning over the all-clear");
    /* The honest twins: a backlog is still only a longer alarm. */
    CHECK(!pharos_audio_takes(PHAROS_ALERT_ALARM, PHAROS_ALERT_NONE, PHAROS_ALERT_ALARM),
          "the same again is dropped");
    CHECK(!pharos_audio_takes(PHAROS_ALERT_NOTICE, PHAROS_ALERT_NONE, PHAROS_ALERT_ALARM),
          "a quieter one does not cut an alarm short");
    CHECK(!pharos_audio_takes(PHAROS_ALERT_SUSPECT, PHAROS_ALERT_ALARM, PHAROS_ALERT_NOTICE),
          "nor take the place of a waiting alarm");
    CHECK(!pharos_audio_takes(PHAROS_ALERT_ACK, PHAROS_ALERT_NONE, PHAROS_ALERT_CLEAR),
          "a tick waits for nothing");
    CHECK(!pharos_audio_takes(PHAROS_ALERT_NONE, PHAROS_ALERT_NONE, PHAROS_ALERT_NONE),
          "nothing asked, nothing played");
}

/* AN ALERT IS NOT CLOSED BY A PRESS THAT WAS NOT MEANT FOR IT.
 *
 * The alert takes the glass by itself. A finger already on its way down to
 * the page that was there a moment ago landed on the card instead, and one
 * tap on an alert opens everything found - the card was gone unread. A
 * press only counts once the card has been up long enough to have been
 * seen: the page takes a third of a second to reach the glass. */
static void test_halo_an_alert_is_not_closed_by_a_stray_press(void)
{
    banner("halo: an alert is not closed by a press that was not meant for it");
    const uint64_t at = 5000000ull;
    CHECK(ph_alert_swallows(at, at), "the same instant");
    CHECK(ph_alert_swallows(at + 300000ull, at), "while the page is still arriving");
    CHECK(ph_alert_swallows(at + PH_ALERT_GUARD_US - 1ull, at), "just inside");
    CHECK(!ph_alert_swallows(at + PH_ALERT_GUARD_US, at), "a press after that is meant");
    CHECK(!ph_alert_swallows(at + 10000000ull, at), "and so is one ten seconds on");
    CHECK(!ph_alert_swallows(at, 0), "no alert shown, nothing swallowed");
    CHECK(!ph_alert_swallows(at - 1ull, at), "a clock that ran backwards swallows nothing");
    CHECK(PH_ALERT_GUARD_US >= 500000ull && PH_ALERT_GUARD_US <= 1000000ull,
          "long enough to see, short enough not to feel stuck");

    /* A card's text turns its pages from when the card went up, not from
     * a clock that has been running since boot. */
    CHECK_EQ(ph_card_page(0, 7000, 3), 0);
    CHECK_EQ(ph_card_page(6999, 7000, 3), 0);
    CHECK_EQ(ph_card_page(7000, 7000, 3), 1);
    CHECK_EQ(ph_card_page(14000, 7000, 3), 2);
    CHECK_EQ(ph_card_page(21000, 7000, 3), 0);
    CHECK_EQ(ph_card_page(99999, 7000, 1), 0);
    CHECK_EQ(ph_card_page(99999, 7000, 0), 0);
    CHECK_EQ(ph_card_page(99999, 0, 3), 0);

    /* The home page's "tap me" lines lie inside a zone that takes a tap,
     * and that zone stops short of the bottom strip's. */
    {
        const int top = PH_HOME_SAY_ZONE_Y - PH_HOME_SAY_ZONE_H / 2;
        const int bot = PH_HOME_SAY_ZONE_Y + PH_HOME_SAY_ZONE_H / 2;
        CHECK(top <= PH_HOME_SAY1_Y - 10 && bot >= PH_HOME_SAY2_Y + 10,
              "both lines are inside it (%d..%d)", top, bot);
        CHECK(bot <= 176 - 84 / 2, "and it leaves the bottom strip alone (%d)", bot);
        CHECK(PH_HOME_SAY_ZONE_W >= PH_HOME_SAY_W, "as wide as the widest line");
        CHECK(ps_touchable(PH_HOME_SAY_ZONE_W, PH_HOME_SAY_ZONE_H), "and a fingertip fits");
    }

    /* A drill is not drawn in the colour of a finding. */
    CHECK(PS_DRILL != PS_BAD && PS_DRILL != PS_HIGH && PS_DRILL != PS_WARN &&
          PS_DRILL != PS_GOOD, "a rehearsal has a colour no verdict uses");
}

/* FOUR QUESTIONS, AND EVERY CHECK BEHIND EXACTLY ONE OF THEM.
 *
 * The front page drew one unnamed dot per armed check - sixteen of them on
 * the owner's board - and its owner could not say what any of them was.
 * It draws one named light per QUESTION now, lit by the worst of the checks
 * behind it. The same table is the family pages', so the light on the front
 * page and the page it opens can never list different things. */
static void test_halo_four_questions_cover_every_check(void)
{
    banner("halo: four questions, and every check is behind exactly one");
    /* The one check that answers no question: a tool you walk with. */
    static const char *const k_tool_only[] = { "wifi.locate" };
    /* Members that are pages, not checks: they have no light of their own. */
    static const char *const k_pages[] = { "sys.survey" };
    for (unsigned i = 0; i < ph_check_count(); i++) {
        const char *id = ph_check_at(i)->id;
        unsigned in = 0;
        for (unsigned g = 0; g < PH_GROUP_N; g++) {
            const char *const *m = ph_group_members((ph_group_t)g);
            for (unsigned k = 0; m && m[k]; k++) {
                in += strcmp(m[k], id) == 0 ? 1u : 0u;
            }
        }
        bool tool = false;
        for (unsigned k = 0; k < sizeof k_tool_only / sizeof k_tool_only[0]; k++) {
            tool = tool || strcmp(k_tool_only[k], id) == 0;
        }
        CHECK(in == (tool ? 0u : 1u), "%s is behind %u questions", id, in);
        CHECK((ph_group_of(id) == PH_GROUP_NONE) == tool, "%s: the lookup disagrees", id);
    }
    for (unsigned g = 0; g < PH_GROUP_N; g++) {
        const char *const *m = ph_group_members((ph_group_t)g);
        unsigned checks = 0;
        CHECK(m && m[0], "question %u has nothing behind it", g);
        for (unsigned k = 0; m && m[k]; k++) {
            CHECK_EQ(ph_group_of(m[k]), g);
            if (ph_check_of(m[k])) {
                checks++;
                continue;
            }
            bool page = false;
            for (unsigned p = 0; p < sizeof k_pages / sizeof k_pages[0]; p++) {
                page = page || strcmp(k_pages[p], m[k]) == 0;
            }
            CHECK(page, "%s is neither a check nor a known page", m[k]);
        }
        CHECK(checks >= 1u, "question %u has no check behind it", g);
        /* The light's name is drawn on the ring, which holds seven letters. */
        const char *lt = ph_group_light((ph_group_t)g);
        CHECK(lt && lt[0] && strlen(lt) <= PD_RING_NAME_MAX, "light %u: '%s'", g, lt ? lt : "");
        for (unsigned o = 0; o < g; o++) {
            CHECK(strcmp(lt, ph_group_light((ph_group_t)o)) != 0, "two lights are called %s", lt);
        }
    }
    CHECK(ph_group_members(PH_GROUP_N) == NULL, "a fifth question");
    CHECK_EQ(ph_group_of("wifi.ward"), PH_GROUP_ATTACK);
    CHECK_EQ(ph_group_of("wifi.tamper"), PH_GROUP_ATTACK);
    CHECK_EQ(ph_group_of("rf.rival"), PH_GROUP_TOOLS);
    CHECK_EQ(ph_group_of("ble.vigil"), PH_GROUP_FOLLOW);
    CHECK_EQ(ph_group_of("wifi.census"), PH_GROUP_PLACE);
    CHECK_EQ(ph_group_of("sys.audit"), PH_GROUP_NONE);
    CHECK_EQ(ph_group_of("no.such"), PH_GROUP_NONE);
    CHECK_EQ(ph_group_of(NULL), PH_GROUP_NONE);

    /* THE LIGHT IS ITS WORST MEMBER. Dot states: 0 quiet, 1 noted, 2 a
     * finding, 3 alarm, 4 has not listened yet. "Not listened" is the least
     * of them - one check that has had its turn and found nothing is an
     * answer, and an unheard one beside it does not take that away - but a
     * light none of whose checks has listened says so, and is not green. */
    {
        static const uint8_t k_order[5] = { 4, 0, 1, 2, 3 }; /* least to worst */
        for (unsigned a = 0; a < 5u; a++) {
            for (unsigned b = 0; b < 5u; b++) {
                const uint8_t want = k_order[a > b ? a : b];
                CHECK_EQ(ph_light_fold(k_order[a], k_order[b]), want);
            }
        }
        CHECK_EQ(ph_light_fold(4, 4), 4);
        CHECK_EQ(ph_light_fold(0, 3), 3);
        CHECK_EQ(ph_light_fold(9, 2), 2);   /* nonsense in is "not listened" */
        CHECK_EQ(ph_light_fold(2, 200), 2);
    }
}

/* THE FOUR NAMES, WHERE THEY ARE DRAWN.
 *
 * The first photograph of four named lights had ATTACK and PLACE written
 * through the ends of "WORTH A LOOK": the layout that was supposed to keep
 * names off the headline modelled a ring the device stopped drawing long
 * ago. So this asserts the positions the HUD really uses, against the
 * things really on the home face. */
static bool light_names_clear(int16_t name_r, char *why, size_t cap)
{
    const unsigned n = PH_GROUP_N;
    const float h = (float)PS_TYPE_PX[PS_TYPE_LABEL];
    float bx0[PH_GROUP_N], bx1[PH_GROUP_N], by0[PH_GROUP_N], by1[PH_GROUP_N];
    why[0] = '\0';
    for (unsigned i = 0; i < n; i++) {
        const float w = (float)ps_text_w(PS_TYPE_LABEL,
                            (unsigned)strlen(ph_group_light((ph_group_t)i)));
        const pr_point_t c = pr_polar(name_r, ph_beam_deg(i, i, n, 0));
        const float cx = (float)(c.x - PR_CX), cy = (float)(c.y - PR_CY);
        const float x0 = cx - w / 2, x1 = cx + w / 2, y0 = cy - h / 2, y1 = cy + h / 2;
        bx0[i] = x0; bx1[i] = x1; by0[i] = y0; by1[i] = y1;
        /* On the glass, corners and all. */
        const float fx = fabsf(x0) > fabsf(x1) ? fabsf(x0) : fabsf(x1);
        const float fy = fabsf(y0) > fabsf(y1) ? fabsf(y0) : fabsf(y1);
        if (sqrtf(fx * fx + fy * fy) > (float)PR_SAFE_R) {
            snprintf(why, cap, "name %u leaves the glass", i);
            return false;
        }
        /* Off its own light, at the size of the one that is listening
         * (22 px across) and with four pixels of air. */
        const pr_point_t d = pr_polar(PD_RING_DOT_R, ph_beam_deg(i, i, n, 0));
        const float ddx = (float)(d.x - PR_CX), ddy = (float)(d.y - PR_CY);
        const float px = ddx < x0 ? x0 : ddx > x1 ? x1 : ddx;
        const float py = ddy < y0 ? y0 : ddy > y1 ? y1 : ddy;
        if (sqrtf((ddx - px) * (ddx - px) + (ddy - py) * (ddy - py)) < 11.0f + 4.0f) {
            snprintf(why, cap, "name %u is on its own light", i);
            return false;
        }
        /* Off the verdict word, which runs the width of the face. */
        const float word0 = (float)PH_HOME_WORD_Y - (float)PS_TYPE_PX[PS_TYPE_HERO] / 2;
        const float word1 = (float)PH_HOME_WORD_Y + (float)PS_TYPE_PX[PS_TYPE_HERO] / 2;
        if (y1 + 6.0f > word0 && y0 - 6.0f < word1) {
            snprintf(why, cap, "name %u is on the verdict word", i);
            return false;
        }
        /* Off the keeper: its WHOLE box, at both ends of its float. The top
         * of the calm picture is only a lamp on a hat, and a name beside
         * that looked clear in a photograph - but the keeper cheers, dances
         * and juggles, and measured over all 138 frames it reaches 57 px
         * either side of the middle right up to the top. */
        const float ktop = (float)(PH_KEEPER_Y - PH_KEEPER_H / 2 - PH_KEEPER_FLOAT);
        const float kbot = (float)(PH_KEEPER_Y + PH_KEEPER_H / 2 + PH_KEEPER_FLOAT);
        const bool in_body = y1 > ktop && y0 < kbot &&
                             x0 < (float)PH_KEEPER_W / 2 + 4.0f && x1 > -((float)PH_KEEPER_W / 2 + 4.0f);
        if (in_body) {
            snprintf(why, cap, "name %u is on the keeper", i);
            return false;
        }
    }
    for (unsigned i = 0; i < n; i++) {
        for (unsigned k = i + 1u; k < n; k++) {
            const float gx = (bx0[k] - bx1[i]) > (bx0[i] - bx1[k]) ? (bx0[k] - bx1[i]) : (bx0[i] - bx1[k]);
            const float gy = (by0[k] - by1[i]) > (by0[i] - by1[k]) ? (by0[k] - by1[i]) : (by0[i] - by1[k]);
            if ((gx > gy ? gx : gy) < 12.0f) {
                snprintf(why, cap, "names %u and %u touch", i, k);
                return false;
            }
        }
    }
    return true;
}

static void test_halo_the_four_names_are_clear_of_everything(void)
{
    banner("halo: the four names clear their lights, the keeper and the word");
    char why[48];
    CHECK(light_names_clear(PH_LIGHT_NAME_R, why, sizeof why), "%s", why);
    /* The rule has teeth: further out a name is on its light, further in it
     * is on the keeper. */
    CHECK(!light_names_clear(PH_LIGHT_NAME_R + 14, why, sizeof why), "14 px out passed");
    CHECK(!light_names_clear(PH_LIGHT_NAME_R - 20, why, sizeof why), "20 px in passed");
    /* And the function the HUD calls is the position asserted. */
    for (unsigned i = 0; i < PH_GROUP_N; i++) {
        int16_t dx = 0, dy = 0;
        ph_light_name_at(i, PH_GROUP_N, &dx, &dy);
        const pr_point_t c = pr_polar(PH_LIGHT_NAME_R, ph_beam_deg(i, i, PH_GROUP_N, 0));
        CHECK_EQ(dx, c.x - PR_CX);
        CHECK_EQ(dy, c.y - PR_CY);
    }
    ph_light_name_at(9, PH_GROUP_N, NULL, NULL); /* survivable */
    /* The lights do not move: a pair on each shoulder of the keeper. */
    CHECK_NEAR(ph_beam_deg(0, 0, PH_GROUP_N, 0), 270.0, 0.01);
    CHECK_NEAR(ph_beam_deg(1, 1, PH_GROUP_N, 0), 310.0, 0.01);
    CHECK_NEAR(ph_beam_deg(2, 2, PH_GROUP_N, 0), 410.0, 0.01);
    CHECK_NEAR(ph_beam_deg(3, 3, PH_GROUP_N, 0), 450.0, 0.01);
}

/* ---- THE HOME RIM: FOUR ARCS, AND A TICK FOR EVERY ARMED CHECK ---------
 *
 * The four lights left most of the rim bare. Each question has an arc now
 * and each armed check a tick on it. What is asserted here is what the
 * owner was told the rim would do: a tick is its own check's reading, the
 * beam goes to the tick that has the radio, a check that cannot hear is
 * never the colour of quiet, and pressing an arc opens its question. */
static unsigned group_size(ph_group_t g)
{
    unsigned n = 0;
    const char *const *m = ph_group_members(g);
    while (m && m[n]) {
        n++;
    }
    return n;
}

static void test_halo_the_four_arcs(void)
{
    banner("halo: four arcs on the rim, one per question, off the clock");
    float lo[PH_GROUP_N], hi[PH_GROUP_N];
    for (unsigned g = 0; g < PH_GROUP_N; g++) {
        lo[g] = hi[g] = -1.0f;
        ph_arc_span((ph_group_t)g, &lo[g], &hi[g]);
    }
    /* In ring order from one edge of the notch to the other, all the same
     * length, with a gap between neighbours. */
    CHECK_NEAR(lo[0], (double)PH_ARC_LO_DEG, 0.01);
    CHECK_NEAR(hi[PH_GROUP_N - 1], (double)PH_ARC_HI_DEG, 0.01);
    for (unsigned g = 0; g < PH_GROUP_N; g++) {
        CHECK(hi[g] > lo[g] + 30.0f, "arc %u is %.1f degrees long", g, (double)(hi[g] - lo[g]));
        CHECK_NEAR(hi[g] - lo[g], hi[0] - lo[0], 0.01);
        /* The left half mirrors the right. */
        CHECK_NEAR(lo[g] + hi[PH_GROUP_N - 1u - g], 720.0, 0.01);
    }
    for (unsigned g = 0; g + 1u < PH_GROUP_N; g++) {
        CHECK_NEAR(lo[g + 1u] - hi[g], (double)PH_ARC_GAP_DEG, 0.01);
    }
    /* Off the clock's notch, round ends and all: an end reaches half the
     * line's width past its bearing. */
    {
        const float cap = (float)(PH_ARC_W / 2 + 1) / (float)PH_RING_R * 57.2958f;
        unsigned in = 0;
        for (unsigned g = 0; g < PH_GROUP_N; g++) {
            for (float d = lo[g] - cap; d <= hi[g] + cap; d += 0.25f) {
                in += ph_in_notch(d) ? 1u : 0u;
            }
        }
        CHECK(in == 0, "%u quarter-degrees of arc are in the notch", in);
        /* The rule has teeth: four degrees further round is the clock's. */
        CHECK(ph_in_notch(lo[0] - 4.0f), "four degrees before the first arc is not the notch");
        CHECK(ph_in_notch(hi[PH_GROUP_N - 1] + 4.0f), "four degrees past the last arc is not the notch");
    }
    /* A question's name stands under its own arc and under no other. */
    for (unsigned i = 0; i < PH_GROUP_N; i++) {
        const float b = ph_beam_deg(i, i, PH_GROUP_N, 0);
        CHECK(b > lo[i] && b < hi[i], "name %u at %.0f is not under its arc %.1f..%.1f",
              i, (double)b, (double)lo[i], (double)hi[i]);
        for (unsigned k = 0; k < PH_GROUP_N; k++) {
            if (k != i) {
                CHECK(!(b >= lo[k] && b <= hi[k]), "name %u is under arc %u", i, k);
            }
        }
    }
    /* Not one of the four: no arc. Nowhere to write: survivable. */
    float a = 9.0f, b = 9.0f;
    ph_arc_span(PH_GROUP_N, &a, &b);
    CHECK_NEAR(a, 0.0, 0.001);
    CHECK_NEAR(b, 0.0, 0.001);
    ph_arc_span(PH_GROUP_ATTACK, NULL, NULL);
}

static void test_halo_a_tick_for_every_check(void)
{
    banner("halo: every armed check has a tick, on its own question's arc");
    /* Room for every check there is, and for every check the ring can hold:
     * a check left off the rim would be a check the glass says nothing of. */
    unsigned all = 0;
    for (unsigned g = 0; g < PH_GROUP_N; g++) {
        all += group_size((ph_group_t)g);
    }
    CHECK(all >= 15u && all <= (unsigned)PH_TICK_MAX, "%u checks, %d ticks", all, PH_TICK_MAX);
    CHECK(PH_TICK_MAX >= PTW_MAX_WATCHES, "%d ticks for %d watches", PH_TICK_MAX, PTW_MAX_WATCHES);

    for (unsigned g = 0; g < PH_GROUP_N; g++) {
        float lo = 0, hi = 0;
        ph_arc_span((ph_group_t)g, &lo, &hi);
        unsigned off = 0, uneven = 0;
        for (unsigned n = 1; n <= (unsigned)PH_TICK_MAX; n++) {
            const float pitch = (hi - lo) / (float)n;
            for (unsigned k = 0; k < n; k++) {
                const float d = ph_tick_deg((ph_group_t)g, k, n);
                off += (d > lo && d < hi) ? 0u : 1u;
                uneven += (fabsf(d - (lo + pitch * ((float)k + 0.5f))) < 0.01f) ? 0u : 1u;
            }
        }
        CHECK(off == 0, "question %u: %u ticks are off its arc", g, off);
        CHECK(uneven == 0, "question %u: %u ticks are not in the middle of their cell", g, uneven);
        /* One check alone stands in the middle of its arc. */
        CHECK_NEAR(ph_tick_deg((ph_group_t)g, 0, 1), (lo + hi) / 2.0f, 0.01);
        /* Neighbours do not touch, with every check behind the question
         * armed and one of them holding the radio - measured where bars are
         * closest, at their inner ends. */
        const unsigned full = group_size((ph_group_t)g);
        if (full >= 2u) {
            const float gap_px = (ph_tick_deg((ph_group_t)g, 1, full) -
                                  ph_tick_deg((ph_group_t)g, 0, full)) /
                                 57.2958f * (float)PH_TICK_R0;
            CHECK(gap_px >= (float)(PH_TICK_LIVE_W + 3), "question %u: ticks %.1f px apart", g, (double)gap_px);
        }
        /* ...and not even with every tick the rim has on the one arc. */
        {
            const float gap_px = (ph_tick_deg((ph_group_t)g, 1, PH_TICK_MAX) -
                                  ph_tick_deg((ph_group_t)g, 0, PH_TICK_MAX)) /
                                 57.2958f * (float)PH_TICK_R0;
            CHECK(gap_px >= (float)(PH_TICK_W + 2), "question %u crowded: %.1f px apart", g, (double)gap_px);
        }
        /* Asked for a tick that is not there: the nearest real one. */
        CHECK_NEAR(ph_tick_deg((ph_group_t)g, 0, 0), (lo + hi) / 2.0f, 0.01);
        CHECK_NEAR(ph_tick_deg((ph_group_t)g, 7, 3), ph_tick_deg((ph_group_t)g, 2, 3), 0.01);
    }
    /* A question that is not one of the four: the top of the glass, which
     * is on the rim and is nobody's clock. */
    CHECK_NEAR(ph_tick_deg(PH_GROUP_N, 0, 1), 360.0, 0.01);

    /* THE SHAPE OF ONE TICK. */
    int16_t r0 = 0, r1 = 0;
    uint8_t w = 0;
    ph_tick_bar(PH_TICK_QUIET, 0, &r0, &r1, &w);
    CHECK_EQ(r0, PH_TICK_R0);
    CHECK_EQ(r1, PH_TICK_R1);
    CHECK_EQ(w, PH_TICK_W);
    /* Heavy enough to be read at arm's length: the first drawing was five
     * pixels across a four-pixel line, and rendered it was a hair. */
    CHECK(PH_TICK_W >= 7 && PH_ARC_W >= 10, "a %d px tick on a %d px arc", PH_TICK_W, PH_ARC_W);
    /* Exactly the gauge's own track, which every line of text is kept off. */
    CHECK_EQ(r0, PH_RING_R - PH_RING_W / 2);
    CHECK_EQ(r1, PH_RING_R + PH_RING_W / 2);
    /* The one with the radio: longer and wider, grown outward only - inward
     * is where the words are. */
    ph_tick_bar(PH_TICK_QUIET, 255, &r0, &r1, &w);
    CHECK_EQ(r0, PH_TICK_R0);
    CHECK_EQ(r1, PH_TICK_LIVE_R1);
    CHECK_EQ(w, PH_TICK_LIVE_W);
    CHECK(PH_TICK_LIVE_R1 <= PR_SAFE_R, "the live tick leaves the glass");
    {
        int16_t was_r1 = 0;
        uint8_t was_w = 0;
        unsigned back = 0, deaf_long = 0, inward = 0, fat = 0;
        for (unsigned gr = 0; gr <= 255u; gr++) {
            ph_tick_bar(PH_TICK_ALARM, (uint8_t)gr, &r0, &r1, &w);
            back += (r1 < was_r1 || w < was_w) ? 1u : 0u;
            inward += (r0 != PH_TICK_R0) ? 1u : 0u;
            was_r1 = r1;
            was_w = w;
            /* A CHECK THAT CANNOT HEAR IS A STUB, at rest and with the
             * radio: never as long as a tick that is hearing. */
            int16_t d0 = 0, d1 = 0;
            uint8_t dw = 0;
            ph_tick_bar(PH_TICK_DEAF, (uint8_t)gr, &d0, &d1, &dw);
            deaf_long += (d1 < PH_TICK_R1 - 3 && d1 > d0 + 4 && d0 == PH_TICK_R0) ? 0u : 1u;
            /* NEVER AS WIDE AS IT IS LONG. The panel's line has round ends
             * that reach half its width past its points: as wide as long,
             * there is no line between them to draw, and wider it is drawn
             * past its own inner end. */
            fat += (w < r1 - r0 && dw < d1 - d0 && dw >= 4) ? 0u : 1u;
        }
        CHECK(fat == 0, "a tick was as wide as it is long %u times", fat);
        CHECK(back == 0, "a tick shrank %u times as it grew", back);
        CHECK(inward == 0, "a tick grew inward %u times", inward);
        CHECK(deaf_long == 0, "a deaf tick was not a stub %u times", deaf_long);
    }
    /* Every kind that hears, and the one still waiting, has the one shape:
     * which it is, is the colour's to say. */
    for (unsigned t = 0; t <= (unsigned)PH_TICK_WAITING; t++) {
        ph_tick_bar((uint8_t)t, 0, &r0, &r1, &w);
        CHECK_EQ(r1, PH_TICK_R1);
        CHECK_EQ(w, PH_TICK_W);
    }
    /* A kind there is not: drawn as one still waiting. Nowhere to write:
     * survivable. */
    ph_tick_bar(200, 0, &r0, &r1, &w);
    CHECK_EQ(r0, PH_TICK_R0);
    CHECK_EQ(r1, PH_TICK_R1);
    ph_tick_bar(PH_TICK_QUIET, 0, NULL, NULL, NULL);
}

/* Whether every tick's ink is clear of everything else on the home face:
 * the glass, the clock's notch, each line of words at every size it may be
 * set in, the keeper and the four names. `in` draws the ticks that many
 * pixels nearer the middle and `turn` that many degrees round, so the rule
 * can be shown to have teeth. */
static bool ticks_clear(int in, float turn, char *why, size_t cap)
{
    static const struct { int16_t dy; ps_type_t max, min; } k_lines[] = {
        { PH_HOME_WORD_Y,  PS_TYPE_HERO,  PS_TYPE_BODY },
        { PH_HOME_SAY1_Y,  PS_TYPE_LABEL, PS_TYPE_MICRO },
        { PH_HOME_SAY2_Y,  PS_TYPE_LABEL, PS_TYPE_MICRO },
        { PH_HOME_COUNT_Y, PS_TYPE_MICRO, PS_TYPE_MICRO },
    };
    static const uint8_t k_kind[4] = { PH_TICK_QUIET, PH_TICK_QUIET, PH_TICK_DEAF, PH_TICK_DEAF };
    static const uint8_t k_grown[4] = { 0, 255, 0, 255 };
    why[0] = '\0';
    for (unsigned g = 0; g < PH_GROUP_N; g++) {
        const unsigned counts[3] = { 1u, group_size((ph_group_t)g), (unsigned)PH_TICK_MAX };
        for (unsigned c = 0; c < 3u; c++) {
            for (unsigned k = 0; k < counts[c]; k++) {
                const float deg = ph_tick_deg((ph_group_t)g, k, counts[c]) + turn;
                const float rad = deg / 57.2958f;
                for (unsigned s = 0; s < 4u; s++) {
                    int16_t r0 = 0, r1 = 0;
                    uint8_t w = 0;
                    ph_tick_bar(k_kind[s], k_grown[s], &r0, &r1, &w);
                    r0 = (int16_t)(r0 - in);
                    r1 = (int16_t)(r1 - in);
                    if (r1 <= r0 || w == 0) {
                        snprintf(why, cap, "a tick with no ink");
                        return false;
                    }
                    for (int r = r0; r <= r1; r++) {
                        for (int side = -1; side <= 1; side++) {
                            const float off = (float)side * (float)w / 2.0f;
                            /* Out along the bearing, then across it. */
                            const float x = (float)r * sinf(rad) + off * cosf(rad);
                            const float y = -(float)r * cosf(rad) + off * sinf(rad);
                            if (sqrtf(x * x + y * y) > (float)PR_SAFE_R) {
                                snprintf(why, cap, "question %u tick %u leaves the glass", g, k);
                                return false;
                            }
                            float b = atan2f(x, -y) * 57.2958f;
                            if (ph_in_notch(b)) {
                                snprintf(why, cap, "question %u tick %u is in the notch", g, k);
                                return false;
                            }
                            for (unsigned l = 0; l < sizeof k_lines / sizeof k_lines[0]; l++) {
                                for (int t = (int)k_lines[l].max; t >= (int)k_lines[l].min; t--) {
                                    const float h = (float)PS_TYPE_PX[t];
                                    const float hw = (float)ph_band_halfwidth(k_lines[l].dy, PS_TYPE_PX[t]);
                                    if (fabsf(x) <= hw && fabsf(y - (float)k_lines[l].dy) <= h / 2.0f) {
                                        snprintf(why, cap, "question %u tick %u is through line %u", g, k, l);
                                        return false;
                                    }
                                }
                            }
                            const float ktop = (float)(PH_KEEPER_Y - PH_KEEPER_H / 2 - PH_KEEPER_FLOAT);
                            const float kbot = (float)(PH_KEEPER_Y + PH_KEEPER_H / 2 + PH_KEEPER_FLOAT);
                            if (y > ktop && y < kbot && fabsf(x) < (float)PH_KEEPER_W / 2 + 4.0f) {
                                snprintf(why, cap, "question %u tick %u is on the keeper", g, k);
                                return false;
                            }
                            for (unsigned i = 0; i < PH_GROUP_N; i++) {
                                int16_t ndx = 0, ndy = 0;
                                ph_light_name_at(i, PH_GROUP_N, &ndx, &ndy);
                                const float nw = (float)ps_text_w(PS_TYPE_LABEL,
                                                    (unsigned)strlen(ph_group_light((ph_group_t)i)));
                                const float nh = (float)PS_TYPE_PX[PS_TYPE_LABEL];
                                if (fabsf(x - (float)ndx) <= nw / 2 + 4.0f &&
                                    fabsf(y - (float)ndy) <= nh / 2 + 4.0f) {
                                    snprintf(why, cap, "question %u tick %u is on name %u", g, k, i);
                                    return false;
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    return true;
}

static void test_halo_ticks_are_clear_of_everything(void)
{
    banner("halo: no tick is written through the words, the keeper or the clock");
    char why[64];
    CHECK(ticks_clear(0, 0.0f, why, sizeof why), "%s", why);
    /* The rule has teeth. Eight pixels nearer the middle a tick is through
     * the end of a long line; six degrees round, one is in the notch. */
    CHECK(!ticks_clear(8, 0.0f, why, sizeof why), "8 px further in passed");
    CHECK(!ticks_clear(0, 6.0f, why, sizeof why), "6 degrees clockwise passed");
    CHECK(!ticks_clear(0, -6.0f, why, sizeof why), "6 degrees anticlockwise passed");
    /* ...and twelve pixels further out one leaves the glass. */
    CHECK(!ticks_clear(-12, 0.0f, why, sizeof why), "12 px further out passed");
}

static void test_halo_what_a_tick_says(void)
{
    banner("halo: a tick is its own check's reading, and deaf is never quiet");
    /* Armed and not had its turn: waiting, whatever came with it. */
    for (unsigned lv = 0; lv < 6u; lv++) {
        CHECK_EQ(ph_tick_of(false, false, (uint8_t)lv), PH_TICK_WAITING);
        CHECK_EQ(ph_tick_of(false, true, (uint8_t)lv), PH_TICK_WAITING);
    }
    /* HAD ITS TURN AND COULD NOT HEAR. The ring keeps no opinion for such a
     * check, and "no opinion" read back as a level is nought, which is the
     * level of "looked and found nothing". So whatever level arrives with
     * it, the tick says deaf. */
    {
        unsigned wrong = 0;
        for (unsigned lv = 0; lv < 256u; lv++) {
            wrong += (ph_tick_of(true, true, (uint8_t)lv) == PH_TICK_DEAF) ? 0u : 1u;
        }
        CHECK(wrong == 0, "a deaf check was drawn as something else at %u levels", wrong);
    }
    /* Its twin: the same check hearing is what it found. */
    CHECK_EQ(ph_tick_of(true, false, 0), PH_TICK_QUIET);
    CHECK_EQ(ph_tick_of(true, false, 1), PH_TICK_NOTED);
    CHECK_EQ(ph_tick_of(true, false, 2), PH_TICK_FINDING);
    CHECK_EQ(ph_tick_of(true, false, 3), PH_TICK_ALARM);
    /* A level there is not is no reading. It is not quiet. */
    {
        unsigned wrong = 0;
        for (unsigned lv = 4; lv < 256u; lv++) {
            wrong += (ph_tick_of(true, false, (uint8_t)lv) == PH_TICK_WAITING) ? 0u : 1u;
        }
        CHECK(wrong == 0, "%u nonsense levels were drawn as a reading", wrong);
    }
    /* WHAT A TICK ADDS TO ITS QUESTION. Deaf and waiting have no opinion to
     * add; a question with nothing but those behind it stays unlit. */
    CHECK_EQ(ph_tick_light(PH_TICK_QUIET), 0);
    CHECK_EQ(ph_tick_light(PH_TICK_NOTED), 1);
    CHECK_EQ(ph_tick_light(PH_TICK_FINDING), 2);
    CHECK_EQ(ph_tick_light(PH_TICK_ALARM), 3);
    CHECK_EQ(ph_tick_light(PH_TICK_WAITING), 4);
    CHECK_EQ(ph_tick_light(PH_TICK_DEAF), 4);
    CHECK_EQ(ph_tick_light(77), 4);
    CHECK_EQ(ph_light_fold(ph_tick_light(PH_TICK_DEAF), ph_tick_light(PH_TICK_DEAF)), 4);
    CHECK_EQ(ph_light_fold(ph_tick_light(PH_TICK_DEAF), ph_tick_light(PH_TICK_NOTED)), 1);
}

static void test_halo_the_beam_goes_to_the_live_tick(void)
{
    banner("halo: the beam goes from tick to tick over the top, never under");
    CHECK_NEAR(ph_beam_between(240.0f, 480.0f, 0), 240.0, 0.01);
    CHECK_NEAR(ph_beam_between(240.0f, 480.0f, PH_BEAM_SWEEP_MS), 480.0, 0.01);
    CHECK_NEAR(ph_beam_between(240.0f, 480.0f, PH_BEAM_SWEEP_MS * 9u), 480.0, 0.01);
    CHECK_NEAR(ph_beam_between(240.0f, 480.0f, PH_BEAM_SWEEP_MS / 2u), 360.0, 1.0);
    /* Nowhere to go: there already, at any moment. */
    CHECK_NEAR(ph_beam_between(300.0f, 300.0f, 123), 300.0, 0.01);
    /* It leaves slowly and arrives slowly: a tenth of the time in, it has
     * gone well under a tenth of the way, and the same at the far end. A
     * beam at one speed throughout starts and stops with a jerk. */
    CHECK(ph_beam_between(240.0f, 480.0f, PH_BEAM_SWEEP_MS / 10u) < 240.0f + 240.0f * 0.05f,
          "the beam leaves at full speed");
    CHECK(ph_beam_between(240.0f, 480.0f, PH_BEAM_SWEEP_MS * 9u / 10u) > 480.0f - 240.0f * 0.05f,
          "the beam arrives at full speed");
    /* It never turns back and never overshoots, either way round. */
    {
        unsigned bad = 0;
        float up = 240.0f, down = 480.0f;
        for (uint32_t t = 0; t <= PH_BEAM_SWEEP_MS; t += 5u) {
            const float u = ph_beam_between(240.0f, 480.0f, t);
            const float d = ph_beam_between(480.0f, 240.0f, t);
            bad += (u + 0.001f < up || u > 480.001f) ? 1u : 0u;
            bad += (d - 0.001f > down || d < 239.999f) ? 1u : 0u;
            up = u;
            down = d;
        }
        CHECK(bad == 0, "the beam turned back or overshot %u times", bad);
    }
    /* FROM ANY TICK TO ANY OTHER IT STAYS OFF THE CLOCK. The bearings run
     * on past 360 for exactly this: the short way from the last tick of
     * PLACE to the first of ATTACK is under the glass, through the notch. */
    {
        unsigned in = 0, legs = 0;
        for (unsigned g1 = 0; g1 < PH_GROUP_N; g1++) {
            const unsigned n1 = group_size((ph_group_t)g1);
            for (unsigned k1 = 0; k1 < n1; k1++) {
                const float a = ph_tick_deg((ph_group_t)g1, k1, n1);
                CHECK(a >= (float)PH_ARC_LO_DEG && a <= (float)PH_ARC_HI_DEG,
                      "tick %u of question %u is at %.1f", k1, g1, (double)a);
                for (unsigned g2 = 0; g2 < PH_GROUP_N; g2++) {
                    const unsigned n2 = group_size((ph_group_t)g2);
                    for (unsigned k2 = 0; k2 < n2; k2++) {
                        const float b = ph_tick_deg((ph_group_t)g2, k2, n2);
                        legs++;
                        for (uint32_t t = 0; t <= PH_BEAM_SWEEP_MS; t += 25u) {
                            in += ph_in_notch(ph_beam_between(a, b, t)) ? 1u : 0u;
                        }
                    }
                }
            }
        }
        CHECK(legs >= 15u * 15u, "only %u legs tried", legs);
        CHECK(in == 0, "the beam was in the notch %u times", in);
    }
    /* The four lights' own sweep is this one, between two of them. */
    {
        static const uint32_t k_t[6] = { 0, 150, 300, 450, 600, 900 };
        for (unsigned from = 0; from < PH_GROUP_N; from++) {
            for (unsigned to = 0; to < PH_GROUP_N; to++) {
                for (unsigned i = 0; i < 6u; i++) {
                    CHECK_NEAR(ph_beam_deg(from, to, PH_GROUP_N, k_t[i]),
                               ph_beam_between(ph_beam_deg(from, from, PH_GROUP_N, 0),
                                               ph_beam_deg(to, to, PH_GROUP_N, 0), k_t[i]),
                               0.001);
                }
            }
        }
    }
}

static int arc_hit_at(int r, float deg)
{
    const pr_point_t p = pr_polar((int16_t)r, deg);
    return ph_arc_hit((int16_t)(p.x - PR_CX), (int16_t)(p.y - PR_CY));
}

static void test_halo_pressing_an_arc(void)
{
    banner("halo: pressing an arc is its question; the notch and the middle are not");
    static const int k_r[6] = { PH_ARC_HIT_R0 + 2, PH_TICK_R0, PH_RING_R, PH_TICK_R1,
                                PH_TICK_LIVE_R1, 232 };
    float lo[PH_GROUP_N], hi[PH_GROUP_N];
    for (unsigned g = 0; g < PH_GROUP_N; g++) {
        ph_arc_span((ph_group_t)g, &lo[g], &hi[g]);
        unsigned wrong = 0, taken = 0, tried = 0;
        for (float d = lo[g]; d <= hi[g]; d += 0.5f) {
            for (unsigned i = 0; i < 6u; i++) {
                tried++;
                wrong += (arc_hit_at(k_r[i], d) == (int)g) ? 0u : 1u;
            }
            /* Its twin: the same bearing nearer the middle is the page's
             * own - a name, a line, the edge that means "next place". */
            taken += (arc_hit_at(PH_ARC_HIT_R0 - 3, d) == -1) ? 0u : 1u;
            taken += (arc_hit_at(120, d) == -1) ? 0u : 1u;
        }
        CHECK(tried > 300u, "only %u presses tried", tried);
        CHECK(wrong == 0, "question %u: %u presses on its arc were not it", g, wrong);
        CHECK(taken == 0, "question %u: its arc took %u presses inside the rim", g, taken);
        /* Every tick is on its own question, however many it shares with. */
        unsigned stray = 0;
        for (unsigned n = 1; n <= (unsigned)PH_TICK_MAX; n++) {
            for (unsigned k = 0; k < n; k++) {
                stray += (arc_hit_at(PH_RING_R, ph_tick_deg((ph_group_t)g, k, n)) == (int)g) ? 0u : 1u;
            }
        }
        CHECK(stray == 0, "question %u: %u ticks open another question", g, stray);
    }
    /* A press in the gap between two arcs goes to the nearer. */
    for (unsigned g = 0; g + 1u < PH_GROUP_N; g++) {
        const float mid = (hi[g] + lo[g + 1u]) / 2.0f;
        CHECK_EQ(arc_hit_at(PH_RING_R, mid - 1.5f), (int)g);
        CHECK_EQ(arc_hit_at(PH_RING_R, mid + 1.5f), (int)(g + 1u));
    }
    /* Half a gap past the outer ends still counts; the notch never does. */
    CHECK_EQ(arc_hit_at(PH_RING_R, lo[0] - 1.5f), 0);
    CHECK_EQ(arc_hit_at(PH_RING_R, hi[PH_GROUP_N - 1] + 1.5f), (int)PH_GROUP_N - 1);
    CHECK_EQ(arc_hit_at(PH_RING_R, lo[0] - (float)PH_ARC_GAP_DEG / 2.0f - 1.5f), -1);
    CHECK_EQ(arc_hit_at(PH_RING_R, hi[PH_GROUP_N - 1] + (float)PH_ARC_GAP_DEG / 2.0f + 1.5f), -1);
    {
        unsigned in = 0;
        for (int d = PH_NOTCH_LO + 1; d < PH_NOTCH_HI; d++) {
            for (unsigned i = 0; i < 6u; i++) {
                in += (arc_hit_at(k_r[i], (float)d) == -1) ? 0u : 1u;
            }
        }
        CHECK(in == 0, "%u presses in the notch opened a question", in);
    }
    /* The middle is the keeper's, and a name is pressed by its own box. */
    CHECK_EQ(ph_arc_hit(0, 0), -1);
    for (unsigned i = 0; i < PH_GROUP_N; i++) {
        int16_t dx = 0, dy = 0;
        ph_light_name_at(i, PH_GROUP_N, &dx, &dy);
        CHECK_EQ(ph_arc_hit(dx, dy), -1);
    }
}

/* WHICH WAY A PAGE CHANGE WENT, AND HOW ITS HEADING SETTLES.
 *
 * Coming back out of a page and going down into one were the same blink.
 * The heading now settles in from the side the change came from. */
static void test_halo_a_page_says_which_way_it_came(void)
{
    banner("halo: a page change says which way it went");
    /* Deeper is on, shallower is back, whatever the gesture was. */
    CHECK_EQ(ph_travel(0, 1, 0), 1);
    CHECK_EQ(ph_travel(1, 2, -1), 1);
    CHECK_EQ(ph_travel(2, 1, 0), -1);
    CHECK_EQ(ph_travel(5, 0, 1), -1);   /* hold for home, from the bottom */
    /* Along the row of places, the gesture decides. */
    CHECK_EQ(ph_travel(1, 1, 1), 1);
    CHECK_EQ(ph_travel(1, 1, -1), -1);
    CHECK_EQ(ph_travel(1, 1, 7), 1);
    /* THE BENIGN TWIN: a page that only repainted went nowhere, and its
     * heading must not twitch four times a second. */
    CHECK_EQ(ph_travel(0, 0, 0), 0);
    CHECK_EQ(ph_travel(3, 3, 0), 0);

    /* The glide: starts a full step out on the right side, ends at exactly
     * nothing, never moves away from where it is going, never overshoots. */
    CHECK_EQ(ph_glide_at(-1, 0), -PH_GLIDE_PX);
    CHECK_EQ(ph_glide_at(1, 0), PH_GLIDE_PX);
    CHECK_EQ(ph_glide_at(1, PH_GLIDE_MS), 0);
    CHECK_EQ(ph_glide_at(-1, PH_GLIDE_MS), 0);
    CHECK_EQ(ph_glide_at(1, 999999u), 0);
    CHECK_EQ(ph_glide_at(0, 0), 0);
    CHECK_EQ(ph_glide_at(0, 100), 0);
    int16_t last = PH_GLIDE_PX;
    for (uint32_t t = 0; t <= PH_GLIDE_MS + 20u; t++) {
        const int16_t f = ph_glide_at(1, t);
        const int16_t b = ph_glide_at(-1, t);
        CHECK(f >= 0 && f <= last, "on: %d px at %u ms after %d", f, (unsigned)t, last);
        CHECK_EQ(b, -f);                /* back is its mirror */
        last = f;
    }
    /* Eased OUT: most of the way there in the first third, so a page that
     * is ready is seen nearly in place and settles. */
    CHECK(ph_glide_at(1, PH_GLIDE_MS / 3u) <= PH_GLIDE_PX / 3,
          "a third of the way through it is still %d px out", ph_glide_at(1, PH_GLIDE_MS / 3u));
    /* And not a jump: no frame of thirty milliseconds moves it further
     * than a third of the whole step. */
    for (uint32_t t = 0; t + 30u <= PH_GLIDE_MS; t += 5u) {
        CHECK(ph_glide_at(1, t) - ph_glide_at(1, t + 30u) <= PH_GLIDE_PX / 3 + 1,
              "a %d px jump at %u ms", ph_glide_at(1, t) - ph_glide_at(1, t + 30u), (unsigned)t);
    }

    /* A HEADING A STEP TO THE SIDE IS STILL ON THE GLASS. The widest title
     * a list page carries is twelve letters, at the top of the circle where
     * the glass is narrowest. Asked of the glass itself and not of the safe
     * radius: the safe radius is for where things REST, and the heading
     * rests where it always did. For a quarter of a second it may stand in
     * the margin; it may not be cut off by the edge. */
    {
        const int16_t w = ps_text_w(PS_TYPE_TITLE, 12);
        const int16_t h = PS_TYPE_PX[PS_TYPE_TITLE];
        CHECK(pr_text_fits(w, h, PH_STORY_TITLE_Y, PR_SAFE_R), "the title does not fit at rest");
        CHECK(pr_text_fits((int16_t)(w + 2 * PH_GLIDE_PX), h, PH_STORY_TITLE_Y, PR_R),
              "a 12-letter title %d px to the side is cut off by the glass", PH_GLIDE_PX);
        CHECK(!pr_text_fits((int16_t)(w + 2 * 40), h, PH_STORY_TITLE_Y, PR_R),
              "a 40 px step passed: the check has no teeth");
    }
    /* The wait in the dark is shorter than the glide is long: there is
     * movement left to see when the light is back. */
    CHECK(PH_GLIDE_DARK_MS < PH_GLIDE_MS, "the glide is over before the light");
}

void test_halo(void)
{
    test_halo_four_questions_cover_every_check();
    test_halo_a_page_says_which_way_it_came();
    test_halo_the_four_names_are_clear_of_everything();
    test_halo_the_four_arcs();
    test_halo_a_tick_for_every_check();
    test_halo_ticks_are_clear_of_everything();
    test_halo_what_a_tick_says();
    test_halo_the_beam_goes_to_the_live_tick();
    test_halo_pressing_an_arc();
    test_halo_an_alert_is_not_closed_by_a_stray_press();
    test_halo_every_check_is_an_attack_or_not();
    test_halo_a_chime_follows_the_threat_not_the_number();
    test_audio_the_louder_alert_wins();
    test_halo_who_may_interrupt();
    test_the_list_cards_follow_the_glass();
    test_a_busy_lens_does_not_empty_its_page();
    test_a_lens_row_fits_the_card_it_is_drawn_on();
    test_a_label_and_its_value_share_a_line();
    test_a_caption_is_set_as_one();
    test_a_row_leads_with_what_it_is_read_for();
    test_a_row_that_stays_does_not_light();
    test_accents_are_not_verdicts();
    test_domain_is_read_off_the_id();
    test_archetype_is_derived_not_chosen();
    test_every_band_holds_its_text();
    test_the_pulse_fits_and_is_never_invisible();
    test_evidence_bar_weights_and_drops();
    test_confidence_cannot_overclaim();
    test_low_confidence_is_a_different_mark();
    test_the_filter_defaults_closed_enough();
    test_glyphs_stay_in_their_box();
    test_the_beam_points_where_it_should();
    test_the_beams_box_holds_the_beam_and_little_else();
    test_the_beam_narrows_in_transit_and_never_vanishes();
    test_the_ping_leaves_the_dot_and_is_gone();
    test_the_keeper_glances_only_when_simply_calm();
    test_the_splash_names_the_build_it_is();
    test_the_gauge_and_its_ceiling();
    test_the_track_is_not_the_glass();
    test_a_long_line_steps_down_before_it_is_cut();
    test_the_notch_is_worth_fourteen_characters();
    test_no_two_bands_are_the_same_row();
    test_the_keeper_never_contradicts_the_verdict();
    test_the_keeper_blinks_only_when_calm();
    test_a_way_in_is_played_once_and_says_the_same_thing();
    test_motion_is_held_long_enough_to_be_drawn();
    test_a_sprite_turns_about_its_foot();
    test_no_mood_sits_still();
    test_a_scene_ends_on_a_whole_frame();
    test_the_splash_wakes_once_and_then_waves();
    test_a_hop_is_for_a_leap_and_nothing_else();
    test_the_keeper_fits_the_room();
    test_the_keeper_says_something_useful();
    test_every_check_has_plain_words_that_fit();
    test_the_hold_ring_keeps_clear();
    test_the_tour_waits_for_the_gesture_it_teaches();
}

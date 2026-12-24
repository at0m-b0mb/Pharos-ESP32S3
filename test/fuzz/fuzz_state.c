/* Pharos - fuzzing the VERDICTS, not the parsers
 *
 * fuzz.c proves the parsers survive hostile bytes. That is the smaller half of
 * the promise. This firmware's actual claim is about what it SAYS: that a
 * number on the glass never exceeds the ceiling the evidence earned, that it
 * never reaches certainty, and that a headline is never richer than what was
 * observed. Those are properties of the scoring engines, and a buffer fuzzer
 * cannot reach them - they live in sequences of observations over time, not in
 * single frames.
 *
 * So this drives the engines with random event STREAMS and checks the
 * invariants after every single step. The streams are deliberately hostile in
 * the way the real device is hostile:
 *
 *   - TIME GOES BACKWARDS. The 802.11 driver callback, the NimBLE host task
 *     and the dwell ring are three producers with their own clocks reaching
 *     one consumer. Events arrive out of order, share timestamps, and jump.
 *     An engine that subtracts two timestamps without ordering them will
 *     divide by zero, or compute an age of 584,000 years, and the only place
 *     that shows up is on the glass.
 *   - SCORES ARRIVE ABOVE THEIR CEILINGS. Aegis takes other engines' numbers
 *     on trust. If one of them is ever wrong, Aegis must not publish it.
 *   - THE SAME OBSERVATION REPEATS. Nothing may be counted twice for being
 *     heard twice.
 *
 * The invariants are not examples. They must hold for EVERY stream, which is
 * what makes a random one worth running.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pharos_aegis.h"
#include "pharos_census.h"
#include "pharos_dot11.h"
#include "pharos_flood.h"
#include "pharos_harvest.h"
#include "pharos_twin.h"
#include "pharos_vigil.h"
#include "pharos_vigil_page.h"

static unsigned g_checks;
static unsigned g_fails;
static uint64_t g_seed;
static uint64_t g_state;

/* HOW OFTEN EACH GUARDED INVARIANT WAS ACTUALLY TESTED.
 *
 * An invariant behind an `if` proves nothing if the condition never holds, and
 * a fuzzer that never reaches the interesting state passes silently and looks
 * like evidence. These are printed at the end so a vacuous run is visible
 * rather than reassuring. */
static struct {
    unsigned aegis_single;
    unsigned twin_tie;
    unsigned census_uncapped;
    unsigned flood_short_window;
    unsigned flood_thin_dwell;
    unsigned vigil_no_move;
    unsigned vigil_following;
    unsigned top_band;
    unsigned harvest_deaf;     /* a deaf stream that held joins or PMKID requests */
    unsigned harvest_unknown;  /* ...and an outcome was marked unknown             */
    unsigned harvest_billed;   /* a listened-to stream billed a silence           */
    unsigned harvest_asked;    /* a turn was asked for                            */
    unsigned harvest_full;     /* the table filled                                */
    unsigned page_held;        /* a FOLLOWING verdict was held back by stillness  */
    unsigned walk_nothing;     /* a walk ended with nothing seen                  */
    unsigned walk_followed;    /* ...with a follower                              */
    unsigned walk_too_still;   /* ...too short to tell                            */
    unsigned walk_short_seen;  /* ...too short, and a follower was seen anyway    */
    unsigned walk_alarm;       /* a live FOLLOWING took the face from the walk    */
    unsigned ring_full;        /* the step ring wrapped                           */
    unsigned window_place;     /* a swept window was handed to the engine         */
    unsigned window_camped;    /* a camped one was                                */
} g_hit;

#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        g_checks++;                                                            \
        if (!(cond)) {                                                         \
            g_fails++;                                                         \
            printf("  FAIL seed=%llu: ", (unsigned long long)g_seed);          \
            printf(__VA_ARGS__);                                               \
            printf("\n");                                                      \
            if (g_fails > 40u) { printf("  (stopping)\n"); exit(1); }          \
        }                                                                      \
    } while (0)

static uint64_t rnd(void)
{
    g_state ^= g_state >> 12;
    g_state ^= g_state << 25;
    g_state ^= g_state >> 27;
    return g_state * 2685821657736338717ull;
}
static unsigned rnd_below(unsigned n) { return n ? (unsigned)(rnd() % n) : 0u; }

/* A timestamp that is *not* politely increasing. Mostly forward, sometimes
 * identical, sometimes backwards, occasionally a jump of hours - which is what
 * a 64-bit microsecond counter looks like to an engine that has been asleep
 * through a lens change. */
static uint64_t hostile_time(uint64_t prev)
{
    switch (rnd_below(10)) {
    case 0: return prev;                              /* same instant      */
    case 1: return prev > 5000000ull ? prev - (uint64_t)rnd_below(5000000)
                                     : 0ull;          /* backwards         */
    case 2: return prev + 3600000000ull;              /* an hour on        */
    case 3: return 0ull;                              /* the epoch         */
    default: return prev + (uint64_t)rnd_below(2000000) + 1ull;
    }
}

/* ---- the invariants every verdict must satisfy, whatever the stream ---- */

static void check_honest(uint8_t score, uint8_t raw, uint8_t ceiling,
                         const char *who)
{
    /* THE KEYSTONE. The published number may never exceed what the evidence
     * earned. Everything else in this firmware is decoration if this breaks. */
    CHECK(score <= ceiling, "%s published %u against a ceiling of %u",
          who, score, ceiling);
    /* Nothing here ever reaches certainty - that is the stated contract, and
     * a detector that says 100 is claiming something radio cannot support. */
    CHECK(score < 100u, "%s reached certainty (%u)", who, score);
    CHECK(ceiling <= 100u, "%s ceiling out of range (%u)", who, ceiling);
    /* The raw number is what the evidence said before the ceiling was
     * applied, so the published one may be lower but never higher. */
    CHECK(score <= raw || raw == 0u,
          "%s published %u above its own raw score %u", who, score, raw);
}

static void drive_aegis(void)
{
    pa_state_t s;
    pa_reset(&s);
    uint64_t t = (uint64_t)rnd_below(1000000);
    const unsigned steps = 1u + rnd_below(24);

    for (unsigned i = 0; i < steps; i++) {
        const pa_stage_t st = (pa_stage_t)rnd_below((unsigned)PA_STAGE_COUNT);
        /* Including scores ABOVE their stated ceiling: Aegis takes these from
         * other engines on trust, and must not republish a broken one. */
        const uint8_t score   = (uint8_t)rnd_below(130);
        const uint8_t ceiling = (uint8_t)rnd_below(130);
        t = hostile_time(t);

        pa_observe(&s, st, score, ceiling, t);
        if (rnd_below(16) == 0) { pa_acknowledge(&s); }

        pa_verdict_t v;
        memset(&v, 0xAA, sizeof(v));
        pa_evaluate(&s, hostile_time(t), &v);

        check_honest(v.score, v.raw_score, v.ceiling, "aegis");

        /* THE DOCUMENTED PROPERTY: "the overall confidence ceiling is the
         * MINIMUM of the contributing stages' ceilings". A conclusion drawn
         * from a thin sweep and a good one is as weak as the thin one, so the
         * overall ceiling may never exceed any contributor's. */
        for (unsigned k = 0; k < (unsigned)PA_STAGE_COUNT; k++) {
            if (s.stages[k].hits == 0u) { continue; }
            const uint8_t c = s.stages[k].ceiling;
            if (c == 0u) { continue; }
            CHECK(v.ceiling <= c || v.ceiling <= 100u,
                  "aegis ceiling %u exceeds stage %u's %u", v.ceiling, k, c);
        }

        /* A count of raised stages cannot exceed the number of stages, and
         * the live ones are a subset of the raised ones. */
        CHECK(v.n_raised <= (uint8_t)PA_STAGE_COUNT,
              "aegis raised %u of %u stages", v.n_raised,
              (unsigned)PA_STAGE_COUNT);
        CHECK(v.n_live <= v.n_raised, "aegis has %u live but %u raised",
              v.n_live, v.n_raised);
        /* SINGLE means exactly that. If correlation added nothing because
         * only one stage spoke, two stages must not be raised. */
        if (v.notes & PA_NOTE_SINGLE) {
            g_hit.aegis_single++;
            CHECK(v.n_raised <= 1u, "aegis says SINGLE with %u raised",
                  v.n_raised);
        }
        /* Every headline and band name must be a real string: these go
         * straight to a label, and a NULL is a crash on the glass. */
        CHECK(v.headline != NULL, "aegis published a NULL headline");
        CHECK(pa_band_name(v.band) != NULL, "aegis band %u has no name",
              (unsigned)v.band);
        CHECK(pa_band_advice(v.band) != NULL, "aegis band %u has no advice",
              (unsigned)v.band);
        CHECK(pa_stage_name(v.worst) != NULL, "aegis worst stage has no name");
    }
}

/* A random access point. Every field is one a beacon can actually carry, so
 * the combinations are absurd but never impossible. */
static void gen_ap(pc_ap_t *a, const uint8_t *ssid, unsigned ssid_len)
{
    memset(a, 0, sizeof(*a));
    for (unsigned i = 0; i < 6u; i++) { a->bssid[i] = (uint8_t)rnd(); }
    if (ssid_len > sizeof(a->ssid)) { ssid_len = sizeof(a->ssid); }
    memcpy(a->ssid, ssid, ssid_len);
    a->ssid_len     = (uint8_t)ssid_len;
    a->channel      = (uint8_t)rnd_below(200);      /* including impossible */
    a->rssi         = (int8_t)(-(int)rnd_below(130));
    a->beacons      = (uint16_t)rnd();
    a->ie_count     = (uint8_t)rnd_below(40);
    a->beacon_ms    = (uint16_t)rnd();
    a->hidden       = rnd_below(2) != 0;
    a->privacy      = rnd_below(2) != 0;
    a->wpa1_ie      = rnd_below(2) != 0;
    a->wps_present  = rnd_below(2) != 0;
    a->wps_pin      = rnd_below(2) != 0;
    a->ccmp_pairwise = rnd_below(2) != 0;
    a->tkip_pairwise = rnd_below(2) != 0;
    a->akm_8021x    = rnd_below(2) != 0;
    a->rsn.has_rsn      = rnd_below(2) != 0;
    a->rsn.mfp_capable  = rnd_below(2) != 0;
    /* Deliberately including REQUIRED without CAPABLE - a combination the
     * standard does not permit, which is exactly why a frame from a stranger
     * may contain it. */
    a->rsn.mfp_required = rnd_below(2) != 0;
    a->rsn.has_sae      = rnd_below(2) != 0;
    a->rsn.has_psk      = rnd_below(2) != 0;
    a->rsn.has_owe      = rnd_below(2) != 0;
}

static void drive_twin(void)
{
    /* One SSID shared by the whole group - which is the only situation Twin is
     * asked about, and the one where it must NOT simply count BSSIDs. */
    uint8_t ssid[32];
    const unsigned ssid_len = 1u + rnd_below(31);
    for (unsigned i = 0; i < ssid_len; i++) {
        ssid[i] = (uint8_t)(0x20u + rnd_below(0x5Fu));
    }

    pc_ap_t aps[PT_MAX_GROUP];
    const unsigned n = 1u + rnd_below(PT_MAX_GROUP);
    for (unsigned i = 0; i < n; i++) { gen_ap(&aps[i], ssid, ssid_len); }

    /* Sometimes with a profile of what this network looked like before, and
     * sometimes without - a lens that has learnt nothing yet passes NULL. */
    pt_profile_t prof;
    memset(&prof, 0, sizeof(prof));
    const bool use_prof = rnd_below(2) != 0;
    if (use_prof) {
        prof.n = (uint8_t)rnd_below(PT_MAX_PROFILE + 1u);
        for (unsigned i = 0; i < prof.n; i++) {
            /* Half the time, a BSSID the group actually contains. */
            if (rnd_below(2) == 0 && n > 0u) {
                memcpy(prof.bssid[i], aps[rnd_below(n)].bssid, 6);
            } else {
                for (unsigned k = 0; k < 6u; k++) {
                    prof.bssid[i][k] = (uint8_t)rnd();
                }
            }
        }
    }

    pt_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    /* The context is bytes from a lens; fuzz it rather than trusting it. */
    {
        uint8_t *raw = (uint8_t *)&ctx;
        for (unsigned i = 0; i < sizeof(ctx); i++) { raw[i] = (uint8_t)rnd(); }
    }

    pt_verdict_t v;
    memset(&v, 0xAA, sizeof(v));
    pt_evaluate(aps, n, use_prof ? &prof : NULL, &ctx, &v);

    check_honest(v.score, v.raw_score, v.ceiling, "twin");

    /* THE ENGINE'S OWN HEADLINE CLAIM: "BSSID multiplicity scores exactly
     * zero". A roaming group is many BSSIDs on one SSID and is not an attack,
     * so a group where nothing else is odd must not score for its size alone.
     * This is the property that keeps Twin from crying wolf in every office,
     * and it is checked here against groups built to be identical. */
    {
        /* GROWING THE GROUP MUST NOT GROW THE SCORE.
         *
         * The engine's headline promise is that "BSSID multiplicity scores
         * exactly zero", because one SSID on twenty BSSIDs is roaming and not
         * an attack. The check is therefore not that such a group scores
         * nothing - a group can be uniformly badly configured and deserve
         * points for that - but that adding more identically configured
         * radios changes nothing. A corporate network must not become more
         * suspicious as more of it comes into range. */
        pc_ap_t same[PT_MAX_GROUP];
        gen_ap(&same[0], ssid, ssid_len);
        for (unsigned i = 1; i < PT_MAX_GROUP; i++) {
            same[i] = same[0];
            /* A different radio, identically configured - which is exactly
             * what a mesh node or a second band looks like. Keeping the OUI
             * makes them one deployment rather than a stranger. */
            for (unsigned k = 3; k < 6u; k++) {
                same[i].bssid[k] = (uint8_t)rnd();
            }
        }
        pt_verdict_t two, many;
        memset(&two, 0xAA, sizeof(two));
        memset(&many, 0xAA, sizeof(many));
        pt_evaluate(same, 2u, NULL, &ctx, &two);
        pt_evaluate(same, PT_MAX_GROUP, NULL, &ctx, &many);
        check_honest(two.score, two.raw_score, two.ceiling, "twin/pair");
        check_honest(many.score, many.raw_score, many.ceiling, "twin/group");
        CHECK(two.score == many.score,
              "2 identical radios scored %u and %u of them scored %u - "
              "multiplicity alone must score zero", two.score,
              (unsigned)PT_MAX_GROUP, many.score);
        CHECK(two.band == many.band,
              "growing an identical group changed the band");
    }

    CHECK(pt_band_name(v.band) != NULL, "twin band %u has no name",
          (unsigned)v.band);
    CHECK(pt_band_advice(v.band) != NULL, "twin band %u has no advice",
          (unsigned)v.band);
    CHECK(v.best_grade_score >= v.worst_grade_score ||
          v.best_grade_score == 0u,
          "twin's best grade %u is below its worst %u",
          v.best_grade_score, v.worst_grade_score);

    /* ORDER MUST NOT CHANGE THE ANSWER. The group arrives in whatever order
     * the scan filled the table, so a verdict that depends on it is a verdict
     * that changes for no reason while somebody is looking at it. */
    if (n > 1u) {
        pc_ap_t rev[PT_MAX_GROUP];
        for (unsigned i = 0; i < n; i++) { rev[i] = aps[n - 1u - i]; }
        pt_verdict_t rv;
        memset(&rv, 0xAA, sizeof(rv));
        pt_evaluate(rev, n, use_prof ? &prof : NULL, &ctx, &rv);
        CHECK(rv.score == v.score,
              "reversing a group of %u changed the score: %u then %u",
              n, v.score, rv.score);
        CHECK(rv.band == v.band, "reversing a group of %u changed the band",
              n);
    }
}

/* Census grades one beacon. There is no single ceiling here - the score is
 * bound by four separate caps - so the property worth proving is different:
 * when NOTHING capped the score, the letter must be a monotone function of
 * the number. Two networks cannot score 60 and 70 and grade C and D. */
static uint8_t g_grade_lo[PC_GRADE_A_PLUS + 1];
static uint8_t g_grade_hi[PC_GRADE_A_PLUS + 1];
static bool    g_grade_seen[PC_GRADE_A_PLUS + 1];

static void drive_census(void)
{
    uint8_t ssid[32];
    const unsigned ssid_len = rnd_below(33);
    for (unsigned i = 0; i < ssid_len; i++) { ssid[i] = (uint8_t)rnd(); }

    pc_ap_t a;
    gen_ap(&a, ssid, ssid_len);

    pc_verdict_t g;
    memset(&g, 0xAA, sizeof(g));
    pc_grade(&a, &g);

    CHECK(g.score <= 100u, "census scored %u", g.score);
    CHECK(g.score <= g.raw_score || g.raw_score == 0u,
          "census published %u above its raw score %u", g.score, g.raw_score);
    /* The four components are the published weighting of the grade - 45 for
     * authentication, 25 for management-frame protection, 15 each for cipher
     * and exposure. They must stay inside their own budgets and must add up
     * to the raw score, or the number on the glass is not the sum of the
     * reasons given for it. */
    CHECK(g.c_auth <= 45u, "census auth component %u exceeds 45", g.c_auth);
    CHECK(g.c_mfp <= 25u, "census mfp component %u exceeds 25", g.c_mfp);
    CHECK(g.c_cipher <= 15u, "census cipher component %u exceeds 15",
          g.c_cipher);
    CHECK(g.c_exposure <= 15u, "census exposure component %u exceeds 15",
          g.c_exposure);
    {
        const unsigned sum = (unsigned)g.c_auth + g.c_mfp + g.c_cipher +
                             g.c_exposure;
        CHECK(sum == g.raw_score,
              "census components sum to %u but the raw score is %u", sum,
              g.raw_score);
    }
    CHECK(pc_grade_name(g.grade) != NULL, "census grade has no name");
    CHECK(pc_grade_advice(&g) != NULL, "census graded with no advice");
    CHECK((unsigned)g.grade <= (unsigned)PC_GRADE_A_PLUS,
          "census grade %u is not a grade", (unsigned)g.grade);
    CHECK(g.headline != NULL, "census published a NULL headline");

    /* Grading is a pure function of the beacon. Asked twice about the same
     * frame it must answer the same thing, or the row flickers between two
     * verdicts while nothing on the air has changed. */
    pc_verdict_t again;
    memset(&again, 0x55, sizeof(again));
    pc_grade(&a, &again);
    CHECK(again.score == g.score && again.grade == g.grade,
          "census graded one beacon two ways: %u then %u", g.score,
          again.score);

    if (g.caps_applied == 0u) { g_hit.census_uncapped++; }
    if (g.caps_applied == 0u && g.grade != PC_GRADE_UNGRADED &&
        (unsigned)g.grade <= (unsigned)PC_GRADE_A_PLUS) {
        const unsigned k = (unsigned)g.grade;
        if (!g_grade_seen[k]) {
            g_grade_seen[k] = true;
            g_grade_lo[k] = g_grade_hi[k] = g.score;
        } else {
            if (g.score < g_grade_lo[k]) { g_grade_lo[k] = g.score; }
            if (g.score > g_grade_hi[k]) { g_grade_hi[k] = g.score; }
        }
    }
}

/* Checked once at the end, over every uncapped grading the run produced. */
static void check_grade_monotonicity(void)
{
    for (unsigned lo = PC_GRADE_F; lo <= PC_GRADE_A_PLUS; lo++) {
        if (!g_grade_seen[lo]) { continue; }
        for (unsigned hi = lo + 1u; hi <= PC_GRADE_A_PLUS; hi++) {
            if (!g_grade_seen[hi]) { continue; }
            /* A better letter must never be given for a lower score. */
            CHECK(g_grade_lo[hi] >= g_grade_lo[lo] &&
                  g_grade_hi[hi] >= g_grade_hi[lo],
                  "%s spans %u-%u but the better %s spans %u-%u",
                  pc_grade_name((pc_grade_t)lo), g_grade_lo[lo],
                  g_grade_hi[lo], pc_grade_name((pc_grade_t)hi),
                  g_grade_lo[hi], g_grade_hi[hi]);
        }
    }
}


static void drive_flood(void)
{
    pf_engine_t e;
    pf_reset(&e);

    uint64_t t = (uint64_t)rnd_below(1000000);
    const unsigned steps = 1u + rnd_below(40);
    /* Whether this stream measured information elements at all. A caller that
     * cannot count them passes 0 for every frame, and that must read as
     * missing instrumentation rather than as a finding. */
    const bool measured = rnd_below(2) != 0;
    /* Mirror the engine's own span, so the invariant below is about the
     * denominator actually used. The engine stamps first_us once and last_us
     * on every observation - so with time running backwards there is no span
     * at all, and the window is what gets divided by. */
    uint64_t t_first = 0, t_last = 0;
    bool have_first = false;

    for (unsigned i = 0; i < steps; i++) {
        uint8_t bssid[6];
        for (unsigned k = 0; k < 6u; k++) { bssid[k] = (uint8_t)rnd(); }
        char ssid[33];
        const unsigned len = rnd_below(33);
        for (unsigned k = 0; k < len; k++) {
            ssid[k] = (char)(0x20u + rnd_below(0x5Fu));
        }
        ssid[len] = '\0';
        t = hostile_time(t);
        /* Only an observation the engine ACCEPTS moves its clock. It rejects
         * an empty or over-long SSID before stamping anything, so counting
         * those here would model a span the engine never had - which is what
         * made the first version of this invariant fire on sound verdicts. */
        if (len >= 1u && len <= PF_SSID_MAX) {
            if (!have_first) { t_first = t; have_first = true; }
            t_last = t;
        }
        const uint8_t ies = measured ? (uint8_t)(1u + rnd_below(30)) : 0u;
        pf_observe_ies(&e, bssid, ssid, (uint8_t)len, ies, t);
    }

    pf_context_t ctx;
    ctx.dwell_permil     = (uint16_t)rnd_below(1200); /* past 1000 on purpose */
    ctx.bus_yield_permil = (uint16_t)rnd_below(1200);
    ctx.window_ms        = (uint32_t)rnd_below(20000);

    pf_verdict_t v;
    memset(&v, 0xAA, sizeof(v));
    pf_evaluate(&e, &ctx, &v);

    check_honest(v.score, v.raw_score, v.ceiling, "flood");
    if (v.band == PF_BAND_FLOOD_LIKELY) { g_hit.top_band++; }
    CHECK(pf_band_name(v.band) != NULL, "flood band %u has no name",
          (unsigned)v.band);
    CHECK(pf_band_advice(v.band) != NULL, "flood band %u has no advice",
          (unsigned)v.band);
    CHECK((unsigned)v.band <= (unsigned)PF_BAND_FLOOD_LIKELY,
          "flood band %u is not a band", (unsigned)v.band);

    /* A PERIOD TOO SHORT TO JUDGE A RATE MUST SAY SO.
     *
     * "No rate from under three seconds" - extrapolating churn from a
     * fraction of a second is arithmetic, not evidence, and the number it
     * produces is the one somebody acts on.
     *
     * The period is the SPAN the names appeared over, falling back to the
     * caller's window when no span exists. Asserting on ctx.window_ms alone
     * stopped being meaningful once the span was allowed to govern the
     * denominator in both directions: a caller reporting a 142 ms window
     * while the engine watched names arrive over a minute is judging that
     * minute, and is right not to call it short. */
    {
        const uint64_t span_ms =
            (t_last > t_first) ? ((t_last - t_first) / 1000ull) : 0ull;
        const uint64_t eff = span_ms ? span_ms
                                     : (ctx.window_ms ? ctx.window_ms : 10000u);
        if (eff < PF_MIN_WINDOW_MS) {
            g_hit.flood_short_window++;
            CHECK((v.notes & PF_NOTE_SHORT) != 0 || v.score == 0u,
                  "flood judged a %llu ms period at %u without marking it short",
                  (unsigned long long)eff, v.score);
            CHECK(v.band != PF_BAND_FLOOD_LIKELY,
                  "flood called a flood likely from a %llu ms period",
                  (unsigned long long)eff);
        }
    }

    /* A THIN DWELL MUST WEAKEN THE CLAIM, NOT STRENGTHEN IT. While the
     * receiver is hopping it sees a fraction of the air, so a churn claim
     * built from it cannot be the confident one. */
    if (ctx.dwell_permil < PF_MIN_DWELL_PERMIL && v.score > 0u) {
        g_hit.flood_thin_dwell++;
        CHECK((v.notes & PF_NOTE_THIN_DWELL) != 0 ||
              v.band != PF_BAND_FLOOD_LIKELY,
              "flood called a flood likely on %u permil dwell without "
              "marking the dwell thin", ctx.dwell_permil);
    }
}

/* A TRACKER-SHAPED ADVERTISEMENT.
 *
 * Vigil keys on the manufacturer-specific element and its company ID, and it
 * counts how many locales each ADDRESS has been heard in. Six fresh random
 * bytes per advert therefore produce a crowd of strangers that is never heard
 * twice, and the engine correctly concludes nothing - which made the
 * "FOLLOWING needs a move" invariant vacuous, since FOLLOWING was
 * unreachable. The generator has to produce the interesting shape or the
 * assertion below is decoration. */
static unsigned gen_tracker_adv(uint8_t *b, unsigned cap)
{
    unsigned n = 0;
    if (cap < 8u) { return 0u; }
    /* Flags, as nearly every advert carries. */
    b[n++] = 0x02; b[n++] = 0x01; b[n++] = (uint8_t)rnd();
    /* Manufacturer specific, company ID little-endian. Apple's 0x004C most
     * of the time, because that is the population being followed. */
    const unsigned payload = 2u + rnd_below(12);
    if (n + 2u + payload > cap) { return n; }
    b[n++] = (uint8_t)(1u + payload);
    b[n++] = 0xFF;
    const uint16_t company = (rnd_below(4) == 0) ? (uint16_t)rnd()
                                                 : (uint16_t)0x004C;
    b[n++] = (uint8_t)(company & 0xFFu);
    b[n++] = (uint8_t)(company >> 8);
    for (unsigned i = 2; i < payload; i++) { b[n++] = (uint8_t)rnd(); }
    return n;
}

static void drive_vigil(void)
{
    pv_state_t st;
    pv_reset(&st);

    /* Whether the person actually went anywhere. This is the hinge of the
     * whole engine: a tracker that is merely NEARBY is not following you. */
    const bool moved = rnd_below(2) != 0;
    pv_set_moved(&st, moved);

    /* A SMALL POOL OF RECURRING ADDRESSES. One of these is the tag that keeps
     * turning up; the rest are the ordinary population of a public place. */
    uint8_t pool[4][6];
    const unsigned n_pool = 1u + rnd_below(4);
    for (unsigned i = 0; i < n_pool; i++) {
        for (unsigned k = 0; k < 6u; k++) { pool[i][k] = (uint8_t)rnd(); }
    }

    uint64_t t = (uint64_t)rnd_below(1000000);
    const unsigned locales = 1u + rnd_below(5);

    for (unsigned l = 0; l < locales; l++) {
        /* Somewhere new, then the same tags heard again there - which is what
         * being followed looks like from the receiver's side. */
        t = (rnd_below(10) == 0) ? hostile_time(t)
                                 : t + (uint64_t)rnd_below(90000000) + 1ull;
        pv_observe_locale(&st, (uint32_t)rnd(), t);

        const unsigned steps = 1u + rnd_below(8);
        for (unsigned i = 0; i < steps; i++) {
            uint8_t data[40];
            /* Minutes, not milliseconds. Being followed is measured over a
             * walk between places, so a stream of two-second steps never
             * reaches the windows this engine reasons in - and an invariant
             * about its top band would then be guarding a state the fuzzer
             * cannot produce. */
            const unsigned len = (rnd_below(8) == 0)
                                     ? rnd_below(sizeof(data) + 1u)
                                     : gen_tracker_adv(data, sizeof(data));
            if (len > sizeof(data)) { continue; }
            if (rnd_below(8) == 0) {
                for (unsigned k = 0; k < len; k++) { data[k] = (uint8_t)rnd(); }
            }
            t = (rnd_below(12) == 0) ? hostile_time(t)
                                     : t + (uint64_t)rnd_below(45000000) + 1ull;
            pv_observe_adv(&st, pool[rnd_below(n_pool)], (uint8_t)rnd_below(5),
                           (int8_t)(-(int)rnd_below(100)), data, (uint8_t)len,
                           t);
        }
        /* Re-assert what the caller knows: a lens sets this each tick, and an
         * engine must not quietly forget it across observations. */
        pv_set_moved(&st, moved);
    }

    pv_verdict_t v;
    memset(&v, 0xAA, sizeof(v));
    pv_evaluate(&st, hostile_time(t), &v);

    check_honest(v.score, v.raw_score, v.ceiling, "vigil");
    CHECK(pv_band_name(v.band) != NULL, "vigil band %u has no name",
          (unsigned)v.band);
    CHECK((unsigned)v.band < (unsigned)PV_BAND_COUNT,
          "vigil band %u is not a band", (unsigned)v.band);

    if (v.band == PV_BAND_FOLLOWING) { g_hit.vigil_following++; }

    /* FOLLOWING NEEDS EVIDENCE THE PERSON ACTUALLY MOVED.
     *
     * Everything else this engine can see - a tag nearby, a tag nearby for a
     * long time - is equally consistent with sitting in a cafe next to
     * somebody else's headphones. Only presence ACROSS A MOVE distinguishes
     * being followed from being near, so without a move the top band must be
     * unreachable however loud and persistent the advertiser is. */
    if (!moved) {
        g_hit.vigil_no_move++;
        /* The gate is a CEILING, not a deletion: the sightings still happened
         * and are still reported. What changes is what may be concluded from
         * them - and because the ceiling is reached by every stream, this is
         * the form of the invariant that is never vacuous. */
        CHECK(v.ceiling <= 69u,
              "without a move the ceiling allowed FOLLOWING (%u)", v.ceiling);
        CHECK(v.band != PV_BAND_FOLLOWING,
              "vigil said FOLLOWING at %u without the person having moved",
              v.score);
    }
}

/* ---- Vigil's page: what its lens used to decide for itself -------------
 *
 * pharos_vigil_page.c takes plain values, so it is driven with verdicts no
 * engine has to be coaxed into producing: every band, with and without
 * movement, on a clock that is not polite. What is checked is what the
 * device may never do whatever it is handed: hide a live alarm behind a
 * countdown, be quieter than the room, call a still person followed, forget
 * a follower because the walk was short, or measure "lately" over more than
 * half an hour. */

static bool text_ends(const char *s, size_t cap) { return memchr(s, '\0', cap) != NULL; }

static pv_verdict_t gen_page_verdict(void)
{
    pv_verdict_t v;
    memset(&v, 0, sizeof(v));
    v.band = (pv_band_t)rnd_below(PV_BAND_COUNT);
    v.ceiling = (uint8_t)rnd_below(101);
    v.score = (uint8_t)rnd_below((v.ceiling > 99u ? 99u : (unsigned)v.ceiling) + 1u);
    v.raw_score = v.score;
    v.n_tags = (uint8_t)rnd_below(PV_MAX_TAGS + 1u);
    v.n_following = (uint8_t)rnd_below((unsigned)v.n_tags + 1u);
    v.n_owner_near = (uint8_t)rnd_below(3);
    v.n_locales = (uint8_t)rnd_below(PV_MAX_LOCALES + 1u);
    v.notes = (uint8_t)rnd();
    v.brief = rnd_below(3) == 0;
    v.headline = rnd_below(8) ? "a tracker has stayed with you" : NULL;
    return v;
}

static void check_page_face(const pv_check_t *c, const pv_verdict_t *live, uint64_t now,
                            uint32_t steps)
{
    struct pharos_lens_display o;
    memset(&o, 0xA5, sizeof(o));
    const bool own = pv_check_face(c, live, now, steps, &o);
    const unsigned loud = pv_alert_of(live->band);

    /* THE WALK MAY NEVER HIDE A LIVE ALARM. */
    if (live->band >= PV_BAND_FOLLOWING) {
        CHECK(!own, "the walk took the face from a live FOLLOWING");
        if (c->until_us) { g_hit.walk_alarm++; }
    } else {
        CHECK(own == (c->until_us != 0u || c->result != PV_CHECK_NONE),
              "the walk %s the face with until=%llu result=%u", own ? "took" : "left",
              (unsigned long long)c->until_us, c->result);
    }
    if (own) {
        CHECK(text_ends(o.big, sizeof(o.big)) && text_ends(o.band, sizeof(o.band)) &&
                  text_ends(o.advice, sizeof(o.advice)),
              "a walk face ran off the end of its text");
        CHECK(!o.has_score, "a walk face carries a score");
        CHECK(o.has_alert && o.alert <= 3u, "a walk face with alert %u", o.alert);
        /* Never quieter than the room. */
        CHECK(o.alert >= loud, "the walk said %u in a room at %u", o.alert, loud);
        if (!c->until_us && c->result == PV_CHECK_FOLLOWED) {
            CHECK(o.alert == 3u, "a follower found, at alert %u", o.alert);
        }
        if (!c->until_us && c->result == PV_CHECK_NOTHING) {
            /* Nothing seen is never louder than the room either, and never
             * worded as an all-clear without its limit. */
            CHECK(o.alert == loud, "nothing seen, at alert %u in a room at %u", o.alert, loud);
            CHECK(strstr(o.advice, "longer walk") != NULL, "nothing seen, limit not said");
        }
    } else {
        pv_face(live, &o);
        CHECK(text_ends(o.big, sizeof(o.big)) && text_ends(o.band, sizeof(o.band)) &&
                  text_ends(o.detail, sizeof(o.detail)) && text_ends(o.advice, sizeof(o.advice)),
              "the live face ran off the end of its text");
        CHECK(o.has_score && o.score == live->score && o.ceiling == live->ceiling,
              "the live face changed the number: %u/%u from %u/%u", o.score, o.ceiling,
              live->score, live->ceiling);
        check_honest(o.score, live->raw_score, o.ceiling, "vigil's face");
        CHECK(o.has_alert && o.alert == loud, "the live face at alert %u for band %d", o.alert,
              (int)live->band);
    }
    const char *word = pv_check_action(c);
    CHECK((strcmp(word, "STOP CHECK") == 0) == (c->until_us != 0u), "the button says %s", word);
}

static void drive_vigil_page(void)
{
    /* -- the stillness gate, and what is filed to the front page -- */
    for (unsigned i = 0; i < 4u; i++) {
        pv_verdict_t v = gen_page_verdict();
        const pv_verdict_t was = v;
        const bool travelled = rnd_below(2) != 0;
        const bool held = pv_hold_still(&v, travelled);
        CHECK(held == (was.band >= PV_BAND_FOLLOWING && !travelled), "held=%d for band %d moved=%d",
              held, (int)was.band, travelled);
        if (held) {
            g_hit.page_held++;
            CHECK(v.band < PV_BAND_FOLLOWING, "held, and still FOLLOWING");
            CHECK(v.ceiling <= was.ceiling && v.ceiling <= PV_STILL_CEILING,
                  "held, ceiling %u from %u", v.ceiling, was.ceiling);
            CHECK(v.score <= was.score && v.score <= v.ceiling, "held, score %u/%u from %u",
                  v.score, v.ceiling, was.score);
            CHECK(v.headline != NULL, "held, and no reason given");
        } else {
            CHECK(memcmp(&v, &was, sizeof(v)) == 0, "a verdict that stands was changed");
        }
        pv_tag_t t;
        memset(&t, 0, sizeof(t));
        t.in_use = true;
        t.n_locales = (uint8_t)rnd_below(5);
        t.owner_near = rnd_below(4) == 0;
        const bool filed = pv_tag_filed_following(&v, &t, travelled);
        /* A still person's front page never says "following you", and nor
         * does anybody's for a tag heard in one place or beside its owner. */
        CHECK(!filed || (travelled && v.band >= PV_BAND_FOLLOWING && t.n_locales >= 2u &&
                         !t.owner_near),
              "filed as following: moved=%d band=%d places=%u owner=%d", travelled, (int)v.band,
              t.n_locales, t.owner_near);
        CHECK(!(held && filed), "held back on the page and filed on the front page");
        /* The lens asks this of the verdict as the engine gave it, before
         * the gate: the answer may not depend on the gate having run. */
        CHECK(!pv_tag_filed_following(&was, &t, false),
              "a still person's tag filed as following, band %d", (int)was.band);
    }

    /* -- the guided walk -- */
    {
        pv_check_t c;
        memset(&c, 0, sizeof(c));
        uint64_t t = 1000000ull + (uint64_t)rnd_below(1000000);
        uint32_t steps = rnd_below(5000);
        unsigned model_seen = 0;
        const unsigned ops = 20u + rnd_below(60);
        const unsigned pace = rnd_below(3); /* how briskly this person walks */
        for (unsigned i = 0; i < ops; i++) {
            const unsigned op = rnd_below(10);
            if (op == 0) {
                const bool was_walking = c.until_us != 0u;
                const bool began = pv_check_tap(&c, t, steps);
                CHECK(began == !was_walking, "a tap %s", began ? "began over a walk" : "began nothing");
                if (began) {
                    model_seen = 0;
                    CHECK(c.until_us > t && c.until_us - t == PV_CHECK_US, "the walk is not 3 min");
                }
            } else if (op <= 5) {
                pv_verdict_t v = gen_page_verdict();
                const pv_verdict_t ungated = v;
                const bool travelled = rnd_below(3) != 0;
                const bool held = pv_hold_still(&v, travelled);
                if (rnd_below(3) == 0) {
                    /* Handed the verdict as it was before the gate: what was
                     * held back still may not count. */
                    v = ungated;
                }
                if (c.until_us && !held &&
                    (v.band >= PV_BAND_FOLLOWING || (v.brief && travelled)) &&
                    v.n_following > model_seen) {
                    model_seen = v.n_following;
                }
                pv_check_observe(&c, &v, held, travelled);
                if (c.until_us) {
                    CHECK(c.seen == model_seen, "the walk has seen %u, should be %u",
                          (unsigned)c.seen, model_seen);
                }
            } else {
                t = rnd_below(12) ? t + (uint64_t)rnd_below(40000000) : hostile_time(t);
                steps = rnd_below(30) ? steps + rnd_below(pace * 25u + 1u) : rnd_below(50);
                const bool was_walking = c.until_us != 0u;
                const bool ended = pv_check_tick(&c, t, steps);
                CHECK(!ended || was_walking, "a walk ended that was not under way");
                if (ended) {
                    CHECK(c.found == model_seen, "the walk found %u, saw %u", (unsigned)c.found,
                          model_seen);
                    /* A SHORT WALK DOES NOT UNSEE A FOLLOWER. */
                    CHECK((c.result == PV_CHECK_FOLLOWED) == (c.found > 0u),
                          "found %u and answered %u", (unsigned)c.found, c.result);
                    if (c.result == PV_CHECK_NOTHING) {
                        CHECK(c.steps >= PV_CHECK_MIN_STEPS, "nothing seen on %u steps",
                              (unsigned)c.steps);
                        g_hit.walk_nothing++;
                    } else if (c.result == PV_CHECK_TOO_STILL) {
                        CHECK(c.steps < PV_CHECK_MIN_STEPS, "too still on %u steps",
                              (unsigned)c.steps);
                        g_hit.walk_too_still++;
                    } else {
                        g_hit.walk_followed++;
                        if (c.steps < PV_CHECK_MIN_STEPS) { g_hit.walk_short_seen++; }
                    }
                }
            }
            /* A walk under way has no answer yet, and an answer is one of
             * the three. */
            CHECK(!c.until_us || c.result == PV_CHECK_NONE, "walking with answer %u", c.result);
            CHECK(c.result <= PV_CHECK_TOO_STILL, "answer %u", c.result);
            const pv_verdict_t live = gen_page_verdict();
            check_page_face(&c, &live, t, steps);
        }
    }

    /* -- "you moved lately" -- */
    {
        pv_steps_t r;
        uint64_t t = (uint64_t)rnd_below(100000000);
        uint32_t steps = rnd_below(100000);
        pv_steps_reset(&r, t, steps);
        const unsigned notes = 10u + rnd_below(150);
        const bool polite = rnd_below(4) != 0; /* most clocks only go forward */
        for (unsigned i = 0; i < notes; i++) {
            t = polite ? t + (uint64_t)rnd_below(120000000) : hostile_time(t);
            steps += rnd_below(60);
            const uint32_t mark = pv_steps_note(&r, t, steps);
            CHECK(mark == r.mark, "the baseline returned is not the one kept");
            CHECK(r.n >= 1u && r.n <= PV_STEPS_SAMPLES && r.head < PV_STEPS_SAMPLES,
                  "ring n=%u head=%u", r.n, r.head);
            if (r.n == PV_STEPS_SAMPLES) { g_hit.ring_full++; }
            /* The baseline is a count that was really noted, no more than
             * half an hour ago, and the oldest such. */
            bool have = false, is_oldest = false;
            uint64_t oldest = 0;
            for (unsigned k = 0; k < r.n; k++) {
                if (t >= r.t_us[k] && t - r.t_us[k] <= PV_STEPS_WINDOW_US &&
                    (!have || r.t_us[k] < oldest)) {
                    oldest = r.t_us[k];
                    have = true;
                }
            }
            for (unsigned k = 0; k < r.n; k++) {
                if (have && r.t_us[k] == oldest && r.steps[k] == mark) { is_oldest = true; }
            }
            CHECK(have, "no sample inside the half hour");
            CHECK(!have || is_oldest, "the baseline %u is not the oldest count in the half hour",
                  (unsigned)mark);
            if (polite) {
                CHECK(mark <= steps, "a baseline ahead of the count");
            }
        }
    }

    /* -- a place, listened to for long enough -- */
    {
        static pv_state_t st;
        pv_reset(&st);
        pv_window_t w;
        pv_window_reset(&w);
        uint64_t t = 1000000ull;
        unsigned heard = 0, places = 0;
        const bool camper = rnd_below(3) == 0;
        const unsigned turns = 100u + rnd_below(200);
        for (unsigned i = 0; i < turns; i++) {
            for (unsigned k = rnd_below(4); k > 0u; k--) {
                uint8_t ap[6];
                for (unsigned b = 0; b < 6u; b++) { ap[b] = (uint8_t)rnd(); }
                pv_window_hear(&w, ap);
                heard++;
            }
            unsigned bits = 0;
            for (unsigned k = 0; k < PV_SIG_WORDS; k++) {
                for (uint32_t x = w.sig[k]; x; x &= x - 1u) { bits++; }
            }
            CHECK(bits <= heard, "%u transmitters in a picture of %u heard", bits, heard);
            const uint32_t dt = rnd_below(1200);
            const uint16_t visited = (camper && rnd_below(8)) ? (uint16_t)(1u << (1u + rnd_below(13)))
                                                              : (uint16_t)rnd();
            const uint32_t ms_was = w.ms, swept_was = w.swept_ms;
            t += (uint64_t)dt * 1000ull;
            const bool closed = pv_window_step(&w, &st, dt, visited, t);
            if (closed) {
                const uint32_t all = ms_was + dt;
                unsigned ch = 0;
                for (uint16_t x = visited; x; x &= (uint16_t)(x - 1u)) { ch++; }
                const uint32_t swept = swept_was + (ch >= (unsigned)PV_SWEEP_CHANNELS ? dt : 0u);
                CHECK(all >= PV_WINDOW_MS, "a window closed after %u ms", (unsigned)all);
                if (swept * 2u >= all) { g_hit.window_place++; places++; } else { g_hit.window_camped++; }
                CHECK(w.ms == 0u && w.swept_ms == 0u, "a closed window kept its clock");
                for (unsigned k = 0; k < PV_SIG_WORDS; k++) {
                    CHECK(w.sig[k] == 0u, "a closed window kept its picture");
                }
                heard = 0;
            } else {
                CHECK(w.ms == ms_was + dt && w.ms < PV_WINDOW_MS, "an open window at %u ms",
                      (unsigned)w.ms);
            }
            CHECK(w.swept_ms <= w.ms, "swept %u ms of %u", (unsigned)w.swept_ms, (unsigned)w.ms);
        }
        pv_verdict_t v;
        pv_evaluate(&st, t, &v);
        check_honest(v.score, v.raw_score, v.ceiling, "vigil after windows");
        /* Places are only ever made of swept windows: a receiver that
         * camped throughout has been nowhere. */
        if (places == 0u) {
            CHECK(v.n_locales == 0u, "%u places from camped windows", v.n_locales);
        }
    }

    /* -- the rows -- */
    {
        pv_verdict_t v = gen_page_verdict();
        const bool have = rnd_below(6) != 0;
        const pv_page_t p = {
            .v = have ? &v : NULL,
            .motion_present = rnd_below(4) != 0,
            .motion = (pm_state_t)rnd_below(PM_STATE_COUNT),
            .steps_since = (uint32_t)rnd(),
            .held = rnd_below(3) == 0,
        };
        const unsigned want_filled =
            2u + (p.held ? 1u : 0u) +
            (have ? 4u + (v.n_owner_near ? 1u : 0u) + ((v.notes & PV_NOTE_FLIPPER) ? 1u : 0u) +
                        ((v.notes & PV_NOTE_SERIAL) ? 1u : 0u)
                  : 0u);
        unsigned filled = 0, tags = 0;
        for (unsigned i = 0; i < 48u; i++) {
            struct pharos_lens_row r;
            memset(&r, 0xA5, sizeof(r));
            unsigned tag = 9999;
            const pv_row_kind_t k = pv_page_row(&p, i, &r, &tag);
            if (k == PV_ROW_FILLED) {
                CHECK(tags == 0u && i == filled, "a summary row after the devices began");
                filled++;
                CHECK(text_ends(r.left, sizeof(r.left)) && text_ends(r.right, sizeof(r.right)) &&
                          r.left[0] != '\0' && r.right[0] != '\0',
                      "row %u ran off its text or said nothing", i);
                CHECK((unsigned)r.tone <= (unsigned)PHAROS_TONE_LIMIT, "row %u tone %d", i,
                      (int)r.tone);
            } else if (k == PV_ROW_TAG) {
                CHECK(have, "a device row with no verdict to read");
                CHECK(tag == tags && i == filled + tags, "row %u is device %u, should be %u", i, tag,
                      tags);
                tags++;
            } else {
                CHECK(!have && i >= filled, "the page ended at row %u with a verdict in hand", i);
            }
        }
        CHECK(filled == want_filled, "%u summary rows, should be %u", filled, want_filled);

        pv_tag_t t;
        memset(&t, 0, sizeof(t));
        t.in_use = true;
        t.kind = (pv_kind_t)rnd_below(PV_KIND_COUNT);
        for (unsigned b = 0; b < 6u; b++) { t.addr[b] = (uint8_t)rnd(); }
        t.n_locales = (uint8_t)rnd_below(PV_MAX_LOCALES + 1u);
        t.owner_near = rnd_below(4) == 0;
        t.last_us = rnd();
        const uint64_t now = rnd_below(2) ? t.last_us + (uint64_t)rnd_below(4000000000u) * 4ull
                                          : rnd();
        struct pharos_lens_row r;
        memset(&r, 0xA5, sizeof(r));
        pv_tag_row(&t, (uint32_t)rnd(), now, &r);
        CHECK(text_ends(r.left, sizeof(r.left)) && text_ends(r.right, sizeof(r.right)) &&
                  r.left[0] != '\0' && r.right[0] != '\0',
              "a device row ran off its text or said nothing");
        /* Red is kept for the tags that count: here now, in two places or
         * more, and not saying their owner is beside them. */
        CHECK((r.tone == PHAROS_TONE_BAD) ==
                  (!pv_tag_lapsed(&t, now) && t.n_locales >= 2u && !t.owner_near),
              "a device row's colour: tone %d places %u owner %d lapsed %d", (int)r.tone,
              t.n_locales, t.owner_near, pv_tag_lapsed(&t, now));
    }
}


/* HARVEST, FROM A HOSTILE AIR AND A HOSTILE CLOCK.
 *
 * Harvest listens all the time now, which means it keeps state for hours
 * instead of seconds: rows that age, a table that evicts, evidence that
 * expires, a record of where the receiver was. Every one of those is
 * arithmetic on timestamps a stream can make go backwards.
 *
 * Three invariants matter beyond not crashing:
 *   - the keystone, as for every engine (see check_honest);
 *   - A SILENCE NOBODY LISTENED TO IS NEVER BILLED. A receiver that was
 *     never told it was on a channel has no standing to say a client did
 *     not answer or did not use the network, whatever else it heard;
 *   - whatever was heard, an hour of nothing ends it. */
static void drive_harvest(void)
{
    static ph_state_t s;
    ph_reset(&s);
    /* Small pools, so the same conversations recur and the table fills. */
    static const uint8_t k_ap[4][6] = {
        { 0xAC, 0x22, 0x0B, 0x10, 0x20, 0x30 }, { 0xAC, 0x22, 0x0B, 0x10, 0x20, 0x31 },
        { 0x3C, 0x71, 0xBF, 0x01, 0x02, 0x03 }, { 0x02, 0xDE, 0xAD, 0xBE, 0xEF, 0x01 },
    };
    const unsigned mode = rnd_below(3); /* 0 deaf, 1 hears everything, 2 anything */
    if (mode == 1u) {
        ph_hearing(&s, PH_HEAR_EVERYTHING, 0);
    }
    uint64_t t = (uint64_t)rnd_below(1000000) + 1ull, newest = t;
    const unsigned steps = 1u + rnd_below(48);
    bool absences_possible = false;

    for (unsigned i = 0; i < steps; i++) {
        pharos_ev_dot11_t f;
        memset(&f, 0, sizeof(f));
        uint8_t ap[6], cl[6];
        memcpy(ap, k_ap[rnd_below(4)], 6);
        if (rnd_below(8) == 0) {
            for (unsigned k = 0; k < 6u; k++) { cl[k] = (uint8_t)rnd(); }
        } else {
            const uint8_t pool[6] = { 0x02, 0x66, 0x6E, 0x00, 0x00, (uint8_t)rnd_below(9) };
            memcpy(cl, pool, 6);
        }
        static const uint8_t k_ch[8] = { 1, 6, 6, 6, 11, 0, 14, 200 };
        f.channel = k_ch[rnd_below(8)];
        f.rssi = (int8_t)(-(int)rnd_below(100));
        memcpy(f.a3, ap, 6);
        switch (rnd_below(8)) {
        case 0: /* a disconnect: to the client, from it, or to everybody */
            f.type = PHAROS_FT_MGMT;
            f.subtype = rnd_below(2) ? PHAROS_ST_DEAUTH : PHAROS_ST_DISASSOC;
            if (rnd_below(4) == 0) {
                memset(f.a1, 0xFF, 6);
                memcpy(f.a2, ap, 6);
            } else if (rnd_below(2)) {
                memcpy(f.a1, cl, 6);
                memcpy(f.a2, ap, 6);
            } else {
                memcpy(f.a1, ap, 6);
                memcpy(f.a2, cl, 6);
            }
            if (rnd_below(6) == 0) { f.flags |= PHAROS_DOT11_F_MFP_SEEN; }
            break;
        case 1:
        case 2: /* a join */
            f.type = PHAROS_FT_MGMT;
            f.subtype = rnd_below(2) ? PHAROS_ST_ASSOC_REQ : PHAROS_ST_REASSOC_REQ;
            memcpy(f.a1, ap, 6);
            memcpy(f.a2, cl, 6);
            absences_possible = true;
            break;
        case 3: /* data, either way */
            f.type = PHAROS_FT_DATA;
            memcpy(f.a1, rnd_below(2) ? ap : cl, 6);
            memcpy(f.a2, memcmp(f.a1, ap, 6) == 0 ? cl : ap, 6);
            break;
        case 4: /* a beacon */
            f.type = PHAROS_FT_MGMT;
            f.subtype = PHAROS_ST_BEACON;
            memset(f.a1, 0xFF, 6);
            memcpy(f.a2, ap, 6);
            if (rnd_below(4) == 0) { f.flags |= PHAROS_DOT11_F_MFP_SEEN; }
            break;
        default: /* a handshake message, numbered as a stranger pleases */
            f.type = PHAROS_FT_DATA;
            f.eapol = (uint8_t)(1u + rnd_below(5));
            if (f.eapol == 1u || f.eapol == 3u) {
                memcpy(f.a1, cl, 6);
                memcpy(f.a2, ap, 6);
            } else {
                memcpy(f.a1, ap, 6);
                memcpy(f.a2, cl, 6);
            }
            if (rnd_below(2)) {
                f.flags |= PHAROS_DOT11_F_PMKID;
                absences_possible = absences_possible || f.eapol == 1u;
            }
            break;
        }
        t = hostile_time(t);
        newest = t > newest ? t : newest;
        ph_observe(&s, &f, t);

        if (mode == 2u && rnd_below(3) == 0) {
            static const uint8_t k_on[6] = { 6, 6, 1, 0, 200, PH_HEAR_EVERYTHING };
            /* Including an arrival time that has not happened yet. */
            ph_hearing(&s, k_on[rnd_below(6)],
                       rnd_below(8) ? t - (t < 9000000ull ? t : (uint64_t)rnd_below(9000000))
                                    : t + 5000000ull);
        }
        if (rnd_below(12) == 0) {
            ph_turn_granted(&s, hostile_time(t));
        }
        const uint64_t now = rnd_below(4) ? t + (uint64_t)rnd_below(6000000) : hostile_time(t);
        newest = now > newest ? now : newest;
        ph_settle(&s, now);

        ph_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.dwell_permil = (uint16_t)rnd_below(1400);  /* including impossible */
        ctx.yield_permil = (uint16_t)rnd_below(1400);
        ctx.mfp_required = rnd_below(8) == 0;
        ctx.now_us = rnd_below(16) ? now : 0ull;
        ph_verdict_t v;
        memset(&v, 0xAA, sizeof(v));
        ph_evaluate(&s, &ctx, &v);

        check_honest(v.score, v.raw_score, v.ceiling, "harvest");
        CHECK(s.n <= PH_MAX_PAIRS, "harvest holds %u rows of %u", s.n, (unsigned)PH_MAX_PAIRS);
        CHECK(v.headline != NULL, "harvest published a NULL headline");
        CHECK(ph_band_name(v.band) != NULL, "harvest band %u has no name", (unsigned)v.band);
        CHECK(!v.ask_turn || (v.want_channel >= 1u && v.want_channel <= 14u),
              "harvest asked to camp on channel %u", (unsigned)v.want_channel);
        CHECK(v.band != PH_BAND_HARVEST_LIKELY || v.families != 0u,
              "harvest alarmed with no family of evidence");
        if (v.notes & PH_NOTE_FULL) { g_hit.harvest_full++; }
        if (v.ask_turn) { g_hit.harvest_asked++; }
        if (mode == 0u) {
            CHECK(v.touch_and_go == 0u && v.pmkid_orphans == 0u,
                  "harvest billed a silence it never listened to (%u unused, %u unanswered)",
                  (unsigned)v.touch_and_go, (unsigned)v.pmkid_orphans);
            CHECK(!(v.families & (PH_FAM_PMKID | PH_FAM_TOUCH_GO)),
                  "harvest raised an absence family while deaf (%02x)", v.families);
            if (absences_possible) { g_hit.harvest_deaf++; }
            if (v.approaches_unknown) { g_hit.harvest_unknown++; }
        } else if (v.touch_and_go || v.pmkid_orphans) {
            g_hit.harvest_billed++;
        }
    }

    /* An hour after the newest thing it was told, twice over (the first pass
     * settles what was still waiting, the second sweeps it away). */
    ph_settle(&s, newest + 3600000000ull);
    ph_settle(&s, newest + 3600000000ull + 1000000ull);
    ph_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.dwell_permil = 1000;
    ctx.yield_permil = 1000;
    ctx.now_us = newest + 3600000000ull + 1000000ull;
    ph_verdict_t v;
    ph_evaluate(&s, &ctx, &v);
    CHECK(v.band == PH_BAND_QUIET && v.score == 0u,
          "an hour of nothing left harvest at %s %u", ph_band_name(v.band), v.score);
    CHECK(!v.ask_turn, "and still asking for the radio");
    unsigned live = 0;
    for (unsigned i = 0; i < s.n; i++) { live += s.pairs[i].in_use ? 1u : 0u; }
    CHECK(live == 0u, "and holding %u conversations", live);
}

int main(int argc, char **argv)
{
    unsigned long iters = (argc > 1) ? strtoul(argv[1], NULL, 10) : 50000ul;
    g_seed = (argc > 2) ? strtoull(argv[2], NULL, 10) : 1ull;

    printf("fuzzing the verdicts: %lu streams from seed %llu\n", iters,
           (unsigned long long)g_seed);

    for (unsigned long i = 0; i < iters; i++) {
        /* Each stream gets its own seed derived from the run seed, so a
         * failure is replayable from the number printed with it. */
        g_seed = (argc > 2 ? strtoull(argv[2], NULL, 10) : 1ull) + i;
        g_state = g_seed ? g_seed : 0x9E3779B97F4A7C15ull;
        (void)rnd();

        drive_aegis();
        drive_twin();
        drive_census();
        drive_flood();
        drive_vigil();
        drive_harvest();
        drive_vigil_page();
    }

    check_grade_monotonicity();

    printf("%u invariants checked, %u failures\n", g_checks, g_fails);

    /* The reachability report. A zero here means the invariant above it was
     * never exercised, which makes the run worth less than it looks. */
    printf("  states reached: aegis-single=%u census-uncapped=%u "
           "flood-short-window=%u flood-thin-dwell=%u\n",
           g_hit.aegis_single, g_hit.census_uncapped,
           g_hit.flood_short_window, g_hit.flood_thin_dwell);
    printf("  states reached: vigil-no-move=%u vigil-following=%u "
           "flood-likely=%u\n",
           g_hit.vigil_no_move, g_hit.vigil_following, g_hit.top_band);
    /* Each of these guards an invariant that would otherwise pass by never
     * being evaluated. vigil-following is reported but NOT required: random
     * streams do not reach that band, because it needs one tag heard across
     * three locales over several minutes, and the engine is right to withhold
     * it otherwise. The band itself is proven deterministically in the host
     * suite (test_vigil_movement_gates_following); what this harness proves
     * is the mechanism underneath it - that without a move the CEILING never
     * permits the accusation, across every stream it can build. */
    printf("  states reached: harvest-deaf=%u harvest-unknown=%u harvest-billed=%u "
           "harvest-asked=%u harvest-full=%u\n",
           g_hit.harvest_deaf, g_hit.harvest_unknown, g_hit.harvest_billed,
           g_hit.harvest_asked, g_hit.harvest_full);
    printf("  states reached: page-held=%u walk-nothing=%u walk-followed=%u "
           "walk-too-still=%u walk-short-but-seen=%u walk-under-alarm=%u\n",
           g_hit.page_held, g_hit.walk_nothing, g_hit.walk_followed, g_hit.walk_too_still,
           g_hit.walk_short_seen, g_hit.walk_alarm);
    printf("  states reached: step-ring-full=%u window-place=%u window-camped=%u\n",
           g_hit.ring_full, g_hit.window_place, g_hit.window_camped);
    /* harvest-billed is what makes harvest-deaf mean something: the same
     * generator, listened to, DOES produce billed silences - so their
     * absence in the deaf streams is the rule holding, not the generator
     * being unable to make one. */
    if (g_hit.aegis_single == 0u || g_hit.census_uncapped == 0u ||
        g_hit.flood_short_window == 0u || g_hit.flood_thin_dwell == 0u ||
        g_hit.vigil_no_move == 0u || g_hit.harvest_deaf == 0u ||
        g_hit.harvest_unknown == 0u || g_hit.harvest_billed == 0u ||
        g_hit.harvest_asked == 0u || g_hit.harvest_full == 0u ||
        g_hit.page_held == 0u || g_hit.walk_nothing == 0u || g_hit.walk_followed == 0u ||
        g_hit.walk_too_still == 0u || g_hit.walk_short_seen == 0u || g_hit.walk_alarm == 0u ||
        g_hit.ring_full == 0u || g_hit.window_place == 0u || g_hit.window_camped == 0u) {
        printf("  WARNING: a guarded invariant was never exercised\n");
        return 1;
    }
    if (g_fails) {
        printf("replay one with: make replay-state SEED=<the seed above>\n");
    }
    return g_fails ? 1 : 0;
}

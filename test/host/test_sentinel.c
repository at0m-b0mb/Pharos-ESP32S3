/* Pharos host tests, part ten: Sentinel - the site baseline and its diff. */
#include "pharos_sentinel.h"
#include "test_support.h"

static pc_ap_t ap_make(const char *ssid, uint8_t last, uint8_t chan, bool sae,
                       bool mfp, bool open)
{
    pc_ap_t a;
    memset(&a, 0, sizeof(a));
    const uint8_t b[6] = { 0xAC, 0x11, 0x22, 0x33, 0x44, last };
    memcpy(a.bssid, b, 6);
    a.ssid_len = (uint8_t)strlen(ssid);
    memcpy(a.ssid, ssid, a.ssid_len);
    a.channel = chan;
    a.rssi = -50;
    a.beacons = 20;
    a.beacon_ms = 100;
    if (!open) {
        a.privacy = true;
        a.ccmp_pairwise = true;
        a.rsn.has_rsn = true;
        if (sae) a.rsn.has_sae = true; else a.rsn.has_psk = true;
        a.rsn.mfp_capable = mfp;
        a.rsn.mfp_required = mfp;
    }
    return a;
}

static ps_context_t ctx_of(uint16_t dwell)
{
    ps_context_t c = { .dwell_permil = dwell, .sweep_ms = 20000 };
    return c;
}

static const ps_finding_t *find_change(const ps_verdict_t *v, ps_change_t c)
{
    for (unsigned i = 0; i < v->n_findings; i++) {
        if (v->findings[i].change == c) return &v->findings[i];
    }
    return NULL;
}


/* REMEMBER HERE, then the rest of the place arrives. A hopping receiver has
 * heard part of the estate when the button is pressed; the rest must be
 * learned into the baseline, not reported as new, and learning must never
 * change or drop what was already remembered. */
static void test_sentinel_learns_the_rest_of_the_place(void)
{
    banner("sentinel: the minute after REMEMBER HERE");
    ps_baseline_t base;
    ps_verdict_t v;
    ps_context_t camped = ctx_of(1000);
    pc_ap_t est[3] = {
        ap_make("Acme-Staff", 0x01, 1, true, true, false),
        ap_make("Acme-Guest", 0x02, 6, true, true, false),
        ap_make("Acme-IoT",   0x03, 11, true, true, false),
    };
    memset(&base, 0, sizeof(base));
    CHECK(ps_learn(&base, est, 3) == 0 && !base.adopted,
          "learning never adopts on its own");
    ps_adopt(&base, est, 1, 0);            /* only Staff heard so far */
    CHECK(ps_learn(&base, est, 3) == 2, "the two heard later are learned");
    CHECK(ps_learn(&base, est, 3) == 0, "and only once");
    ps_compare(&base, est, 3, &camped, &v);
    CHECK(v.n_new == 0 && v.band == PS_BAND_UNCHANGED,
          "the place it was asked to remember is unchanged (new %u)", v.n_new);
}


/* THE FINDINGS A HOME INVENTED (2026-11-30, on the bench). Logged against a
 * baseline of an ordinary street: a hidden network adopted before it could
 * be graded read "was protected, now open" at severity 90 once it was; an
 * AP the lens had only just started hearing read as a downgrade because its
 * not-yet-graded 0 was compared as a grade; and a hidden network that later
 * said its name read as RENAMED. None of them is a change to the place. */
static void test_sentinel_unknown_is_not_a_change(void)
{
    banner("sentinel: not yet known is not changed");
    ps_baseline_t base;
    ps_verdict_t v;
    ps_context_t camped = ctx_of(1000);

    /* Adopted after a single beacon: ungraded. Later, graded open. */
    pc_ap_t hidden = ap_make("", 0x21, 6, false, false, true);
    hidden.hidden = true;
    hidden.beacons = 1;
    ps_adopt(&base, &hidden, 1, 0);
    hidden.beacons = 30;
    ps_compare(&base, &hidden, 1, &camped, &v);
    CHECK(v.n_downgrade == 0, "an ungraded baseline entry is never 'downgraded' (%u)",
          v.n_downgrade);
    CHECK(v.band == PS_BAND_UNCHANGED, "and the place reads unchanged");

    /* Graded at adoption; this sweep has heard it only once so far. */
    pc_ap_t wpa3 = ap_make("Acme-Staff", 0x22, 1, true, true, false);
    ps_adopt(&base, &wpa3, 1, 0);
    wpa3.beacons = 1;
    ps_compare(&base, &wpa3, 1, &camped, &v);
    CHECK(v.n_downgrade == 0, "a network heard once this sweep is not 'downgraded'");

    /* Hidden at adoption; its name arrives later in a probe response. */
    pc_ap_t named = ap_make("", 0x23, 11, true, true, false);
    named.hidden = true;
    ps_adopt(&base, &named, 1, 0);
    memcpy(named.ssid, "Acme-IoT", 8);
    named.ssid_len = 8;
    ps_compare(&base, &named, 1, &camped, &v);
    CHECK(v.n_renamed == 0, "a hidden network saying its name is not a rename");

    /* ...and a real downgrade is still one. */
    pc_ap_t real = ap_make("Acme-Guest", 0x24, 6, true, true, false);
    ps_adopt(&base, &real, 1, 0);
    pc_ap_t worse = ap_make("Acme-Guest", 0x24, 6, false, false, true);
    ps_compare(&base, &worse, 1, &camped, &v);
    CHECK(v.n_downgrade == 1 && v.band >= PS_BAND_NOTABLE,
          "a graded network that really dropped its protection is still caught");

    /* ps_learn refines an entry remembered before it could be graded. */
    hidden.beacons = 1;
    ps_adopt(&base, &hidden, 1, 0);
    CHECK(!base.aps[0].graded, "remembered ungraded");
    hidden.beacons = 30;
    ps_learn(&base, &hidden, 1);
    CHECK(base.aps[0].graded, "and graded once it can be");
}

/* SILENT IN A DENSE PLACE, reproduced 2026-12-22. Once the baseline had
 * met more radios than it holds, every radio not in it was passed over -
 * "it may be one of those left out" - including the one thing this lens
 * exists to catch: a radio needing no key, wearing the name of a network
 * that was remembered as protected. That one is not a left-out sibling. */
static void test_sentinel_fix_a_cut_baseline_still_sees_an_impostor(void)
{
    banner("sentinel: a baseline that could not hold everything still sees an impostor");
    static pc_ap_t aps[PS_MAX_BASELINE + 1];
    static pc_ap_t now[PS_MAX_BASELINE];
    char name[16];
    for (unsigned i = 0; i < PS_MAX_BASELINE + 1u; i++) {
        snprintf(name, sizeof(name), "Net-%02u", i);
        aps[i] = ap_make(i < 3 ? "CorpNet" : name, (uint8_t)i, (uint8_t)(1 + i % 11), false,
                         true, false);
    }
    aps[10] = ap_make("Cafe Free", 10, 6, false, false, true); /* open, and remembered so */
    /* One name remembered both ways: a radio that needs a key and one that
     * does not. */
    aps[20] = ap_make("Town Hall", 20, 1, false, true, false);
    aps[21] = ap_make("Town Hall", 21, 6, false, false, true);
    ps_baseline_t b;
    ps_adopt(&b, aps, PS_MAX_BASELINE, 0);
    (void)ps_learn(&b, aps, PS_MAX_BASELINE + 1u);
    CHECK(b.truncated && b.n == PS_MAX_BASELINE, "the baseline is cut (%u held)", b.n);

    const ps_context_t ctx = ctx_of(1000);
    ps_verdict_t v;
    memcpy(now, aps, sizeof(now));
    /* In the place of the last one: an open radio calling itself CorpNet. */
    now[PS_MAX_BASELINE - 1u] = ap_make("CorpNet", 0xE0, 6, false, false, true);
    ps_compare(&b, now, PS_MAX_BASELINE, &ctx, &v);
    const ps_finding_t *f = find_change(&v, PS_CHANGE_NEW);
    CHECK(v.n_new == 1 && f && f->severity >= 70 && (v.notes & PS_NOTE_SSID_REUSE) &&
              v.band >= PS_BAND_INVESTIGATE,
          "an open radio wearing a protected network's name: %u new, %s %u (notes 0x%02x)",
          v.n_new, ps_band_name(v.band), v.score, v.notes);
    CHECK(f && strcmp(f->ssid, "CorpNet") == 0 && f->bssid[5] == 0xE0, "and it is the one named");

    /* THE TWINS, each in the same cut baseline. The same name with the
     * same protection may be a sibling that was left out... */
    now[PS_MAX_BASELINE - 1u] = ap_make("CorpNet", 0xE1, 6, false, true, false);
    ps_compare(&b, now, PS_MAX_BASELINE, &ctx, &v);
    CHECK(v.n_new == 0 && (v.notes & PS_NOTE_BASELINE_CUT) && !(v.notes & PS_NOTE_SSID_REUSE),
          "a protected radio of a remembered name: %u new (notes 0x%02x)", v.n_new, v.notes);
    /* ...an open radio with a name nobody here had may be a neighbour that
     * was left out... */
    now[PS_MAX_BASELINE - 1u] = ap_make("Linksys", 0xE2, 6, false, false, true);
    ps_compare(&b, now, PS_MAX_BASELINE, &ctx, &v);
    CHECK(v.n_new == 0 && (v.notes & PS_NOTE_BASELINE_CUT),
          "an open radio with an unknown name: %u new (notes 0x%02x)", v.n_new, v.notes);
    /* ...and another open radio of a network remembered as open is how
     * that network has always looked. */
    now[PS_MAX_BASELINE - 1u] = ap_make("Cafe Free", 0xE3, 6, false, false, true);
    ps_compare(&b, now, PS_MAX_BASELINE, &ctx, &v);
    CHECK(v.n_new == 0 && (v.notes & PS_NOTE_BASELINE_CUT),
          "another open radio of an open network: %u new (notes 0x%02x)", v.n_new, v.notes);
    /* So is an open radio of a name remembered BOTH ways: one of its
     * radios needed a key, and one already did not. */
    now[PS_MAX_BASELINE - 1u] = ap_make("Town Hall", 0xE5, 6, false, false, true);
    ps_compare(&b, now, PS_MAX_BASELINE, &ctx, &v);
    CHECK(v.n_new == 0 && (v.notes & PS_NOTE_BASELINE_CUT),
          "an open radio of a name that was already open somewhere: %u new", v.n_new);
    /* Heard too little to be graded, it has not been seen to need no key. */
    now[PS_MAX_BASELINE - 1u] = ap_make("CorpNet", 0xE4, 6, false, false, true);
    now[PS_MAX_BASELINE - 1u].beacons = 1;
    ps_compare(&b, now, PS_MAX_BASELINE, &ctx, &v);
    CHECK(v.n_new == 0, "an impostor heard once: %u new", v.n_new);
}

void test_sentinel(void)
{
    test_sentinel_fix_a_cut_baseline_still_sees_an_impostor();
    test_sentinel_learns_the_rest_of_the_place();
    test_sentinel_unknown_is_not_a_change();
    banner("sentinel: what changed since the baseline");
    ps_baseline_t base;
    ps_verdict_t v;
    ps_context_t camped = ctx_of(1000);

    /* A three-AP estate, all healthy WPA3 + MFP. */
    pc_ap_t est[3] = {
        ap_make("Acme-Staff", 0x01, 1, true, true, false),
        ap_make("Acme-Guest", 0x02, 6, true, true, false),
        ap_make("Acme-IoT",   0x03, 11, true, true, false),
    };

    /* No baseline: says so, does not invent findings. */
    ps_reset(&base);
    ps_compare(&base, est, 3, &camped, &v);
    CHECK(v.notes & PS_NOTE_NO_BASELINE, "no baseline disclosed");
    CHECK_EQ(v.band, PS_BAND_UNCHANGED);
    CHECK_EQ(v.n_findings, 0);
    CHECK(strstr(v.headline, "No baseline") != NULL, "headline says so");

    /* Adopt, then sweep the identical estate: nothing changed. */
    CHECK_EQ(ps_adopt(&base, est, 3, 1000), 3);
    CHECK(base.adopted, "baseline adopted");
    ps_compare(&base, est, 3, &camped, &v);
    CHECK_EQ(v.band, PS_BAND_UNCHANGED);
    CHECK_EQ(v.n_findings, 0);
    CHECK_EQ(v.score, 0);
    CHECK(strstr(ps_band_advice(v.band), "one channel at a time") != NULL,
          "even 'unchanged' admits the receiver's limit");

    /* THE finding that matters: an AP drops from WPA3+MFP to open. */
    {
        pc_ap_t now[3];
        memcpy(now, est, sizeof(est));
        now[1] = ap_make("Acme-Guest", 0x02, 6, false, false, true); /* open! */
        ps_compare(&base, now, 3, &camped, &v);
        CHECK_EQ(v.band, PS_BAND_INVESTIGATE);
        CHECK_EQ(v.n_downgrade, 1);
        const ps_finding_t *f = find_change(&v, PS_CHANGE_DOWNGRADE);
        CHECK(f != NULL, "downgrade recorded");
        CHECK(f && f->severity >= 85, "open-now is the top severity (got %u)",
              f ? f->severity : 0);
        CHECK(f && f->was > f->now, "grade actually fell (%u -> %u)",
              f ? f->was : 0, f ? f->now : 0);
        CHECK(strstr(v.headline, "weaker") != NULL, "headline: %s", v.headline);
    }

    /* Losing 802.11w alone is a downgrade too - that is the weakness the Watch
     * lens detects being exploited. */
    {
        pc_ap_t now[3];
        memcpy(now, est, sizeof(est));
        now[0] = ap_make("Acme-Staff", 0x01, 1, true, false, false); /* mfp gone */
        ps_compare(&base, now, 3, &camped, &v);
        CHECK_EQ(v.n_downgrade, 1);
        const ps_finding_t *f = find_change(&v, PS_CHANGE_DOWNGRADE);
        CHECK(f && f->severity >= 70, "losing MFP scores high (got %u)",
              f ? f->severity : 0);
        CHECK_EQ(v.band, PS_BAND_INVESTIGATE);
    }

    /* A brand-new, unremarkable AP is ordinary churn, not an alarm. */
    {
        pc_ap_t now[4];
        memcpy(now, est, sizeof(est));
        now[3] = ap_make("Neighbour-5G", 0x77, 3, true, true, false);
        ps_compare(&base, now, 4, &camped, &v);
        CHECK_EQ(v.n_new, 1);
        CHECK(v.band <= PS_BAND_DRIFT, "a healthy newcomer is drift, not alarm (got %s)",
              ps_band_name(v.band));
    }

    /* But a newcomer wearing an SSID the estate already owns is the shape of
     * an impersonator, and it escalates. */
    {
        pc_ap_t now[4];
        memcpy(now, est, sizeof(est));
        now[3] = ap_make("Acme-Guest", 0x99, 3, false, false, true); /* open twin */
        ps_compare(&base, now, 4, &camped, &v);
        CHECK_EQ(v.n_new, 1);
        CHECK(v.notes & PS_NOTE_SSID_REUSE, "SSID reuse noted");
        CHECK(v.band >= PS_BAND_NOTABLE, "open twin of a known SSID escalates (got %s)",
              ps_band_name(v.band));
        const ps_finding_t *f = find_change(&v, PS_CHANGE_NEW);
        CHECK(f && f->severity >= 60, "severity reflects both tells (got %u)",
              f ? f->severity : 0);
    }

    /* A SOFTWARE RADIO WEARING THE ESTATE'S NAME SCORES HIGHER STILL - AND
     * A FAMILIAR MANUFACTURER NEVER SCORES LOWER.
     *
     * An attempt to refine this engine discounted a newcomer whose BSSID
     * shared a baseline AP's manufacturer prefix, reasoning that a mesh grows
     * with more of the same hardware. That is true and it is not usable: an
     * OUI is three bytes an attacker types in, so treating a match as
     * reassurance hands the LOWEST score to the impersonator careful enough
     * to clone the prefix. Evidence here may only ever add.
     *
     * A locally-administered address is different in kind. It is not a claim
     * about a manufacturer that might be false - it is the radio declining to
     * make one, which is what software does. */
    {
        pc_ap_t now[4];
        memcpy(now, est, sizeof(est));
        /* Same vendor prefix as the estate, wearing an estate SSID. */
        now[3] = ap_make("Acme-Guest", 0x99, 3, true, true, false);
        ps_compare(&base, now, 4, &camped, &v);
        const ps_finding_t *same_oui = find_change(&v, PS_CHANGE_NEW);
        const uint8_t sev_same = same_oui ? same_oui->severity : 0;
        CHECK(v.notes & PS_NOTE_SSID_REUSE,
              "a familiar manufacturer is not a reason to stop noticing");
        CHECK(sev_same >= 45, "and it still scores as reuse (%u)", sev_same);

        /* The same newcomer, now announcing itself from a software address. */
        pc_ap_t soft[4];
        memcpy(soft, est, sizeof(est));
        soft[3] = ap_make("Acme-Guest", 0x99, 3, true, true, false);
        soft[3].bssid[0] |= 0x02u;
        ps_compare(&base, soft, 4, &camped, &v);
        const ps_finding_t *local = find_change(&v, PS_CHANGE_NEW);
        CHECK(local && local->severity > sev_same,
              "a locally-administered twin scores higher (%u vs %u)",
              local ? local->severity : 0, sev_same);
    }


    /* MISSING is the lowest-severity finding, because this receiver hears one
     * channel at a time - and it is discounted further on a thin sweep. */
    {
        ps_verdict_t vc, vh;
        ps_context_t hopping = ctx_of(71);
        ps_compare(&base, est, 2, &camped, &vc);   /* third AP not heard */
        CHECK_EQ(vc.n_missing, 1);
        CHECK(vc.band <= PS_BAND_DRIFT, "a missing AP alone is not an alarm");
        const ps_finding_t *fc = find_change(&vc, PS_CHANGE_MISSING);
        CHECK(fc && fc->severity <= 10, "missing scores low (got %u)",
              fc ? fc->severity : 0);

        ps_compare(&base, est, 2, &hopping, &vh);
        const ps_finding_t *fh = find_change(&vh, PS_CHANGE_MISSING);
        CHECK(vh.notes & PS_NOTE_THIN_SWEEP, "thin sweep disclosed");
        CHECK(fh && fc && fh->severity < fc->severity,
              "a hopping sweep trusts MISSING even less (%u < %u)",
              fh ? fh->severity : 0, fc ? fc->severity : 0);
    }

    /* Channel move and rename are detected and separated. */
    {
        pc_ap_t now[3];
        memcpy(now, est, sizeof(est));
        now[2].channel = 9;
        ps_compare(&base, now, 3, &camped, &v);
        CHECK_EQ(v.n_moved, 1);
        const ps_finding_t *f = find_change(&v, PS_CHANGE_MOVED);
        CHECK(f && f->channel_was == 11 && f->channel_now == 9,
              "move records both channels");

        memcpy(now, est, sizeof(est));
        now[0] = ap_make("Acme-Corp", 0x01, 1, true, true, false);
        ps_compare(&base, now, 3, &camped, &v);
        CHECK_EQ(v.n_renamed, 1);
        CHECK(find_change(&v, PS_CHANGE_RENAMED) != NULL, "rename recorded");
    }

    /* An upgrade is still a change, but it is good news and scores as such. */
    {
        ps_baseline_t weak;
        pc_ap_t before[1] = { ap_make("Acme-Staff", 0x01, 1, false, false, false) };
        pc_ap_t after[1]  = { ap_make("Acme-Staff", 0x01, 1, true,  true,  false) };
        ps_adopt(&weak, before, 1, 1000);
        ps_compare(&weak, after, 1, &camped, &v);
        CHECK_EQ(v.n_upgrade, 1);
        CHECK_EQ(v.n_downgrade, 0);
        CHECK(v.band <= PS_BAND_DRIFT, "an upgrade is not an alarm");
    }

    /* Ceilings behave like every other engine. */
    ps_context_t thin_ctx = ctx_of(71);
    CHECK(ps_ceiling(&camped) > ps_ceiling(&thin_ctx), "camping buys confidence");
    CHECK(ps_ceiling(&camped) < 100, "nothing here is certain");

    /* Baseline capacity is bounded, not overrun. */
    {
        ps_baseline_t big;
        pc_ap_t many[PS_MAX_BASELINE + 8];
        for (unsigned i = 0; i < PS_MAX_BASELINE + 8; i++) {
            many[i] = ap_make("Net", (uint8_t)i, 6, true, true, false);
        }
        CHECK_EQ(ps_adopt(&big, many, PS_MAX_BASELINE + 8, 1), PS_MAX_BASELINE);
    }

    /* Vocabulary: no band or advice may promise safety. */
    for (int b = PS_BAND_UNCHANGED; b <= PS_BAND_INVESTIGATE; b++) {
        const char *nm = ps_band_name((ps_band_t)b);
        const char *ad = ps_band_advice((ps_band_t)b);
        CHECK(nm && *nm && ad && *ad, "band %d described", b);
        CHECK_BAND_WORD(nm);
        CHECK(strstr(ad, " is safe") == NULL, "advice never says safe");
    }
    for (int c = PS_CHANGE_NONE; c < PS_CHANGE_COUNT; c++) {
        CHECK(ps_change_name((ps_change_t)c)[0] != '\0', "change %d named", c);
    }
}

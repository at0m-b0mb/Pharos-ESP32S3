/* Pharos lens: Mirage - the beacon-flood watch
 *
 * Detects the SSID-spam attack the ESP32 world is best known for - a radio
 * inventing hundreds of fake network names to fill every phone's Wi-Fi list.
 * Pharos is the inverse of the tools that ship that attack: it finds it,
 * passively, and never transmits a frame doing so.
 *
 * Judgement is in pharos_flood.c, pure and host-tested. This lens surveys
 * beacons and feeds the engine. Fast beacons on the current channel are the
 * signal, so it uses a brisk survey sweep and keeps the mgmt filter on.
 */
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "pharos_bus.h"
#include "pharos_dot11.h"
#include "pharos_flood.h"
#include "pharos_pulse.h"
#include "pharos_lens.h"
#include "pharos_radio.h"
#include "pharos_report.h"

static const char *TAG = "lens.mirage";

#define MIRAGE_RING 1024 /* a flood is exactly when the ring matters */

EXT_RAM_BSS_ATTR static pharos_event_t s_slots[MIRAGE_RING];
static pharos_bus_t s_bus;
EXT_RAM_BSS_ATTR static pf_engine_t s_engine;
static pf_verdict_t s_verdict;
static SemaphoreHandle_t s_lock;

static bool mirage_mount(void)
{
    /* ONCE, not every turn: see the TURNS note in pharos_flood.h. A reset
     * here made every lap of the watchtower meet the whole street afresh
     * and call it a flood. */
    static bool s_learned;
    if (!s_learned) {
        pf_reset(&s_engine);
        memset(&s_verdict, 0, sizeof(s_verdict));
        s_learned = true;
    }
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
    }
    return s_lock && pharos_bus_init(&s_bus, s_slots, MIRAGE_RING);
}

static bool mirage_start(void)
{
    if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        pf_turn_begin(&s_engine);
        xSemaphoreGive(s_lock);
    }
    pharos_scan_plan_t plan = pharos_scan_plan_survey();
    plan.dwell_ms = 150;
    plan.want_mgmt = true;
    return pharos_radio_rx_start(&plan, &s_bus);
}

static void mirage_stop(void) { pharos_radio_rx_stop(); }

/* The shared activity ribbon: one call per event in, one call per repaint
 * out. Before this, every lens but Watch drew an empty timeline. */
static pharos_pulse_t s_pulse;

static void mirage_event(const pharos_event_t *ev)
{
    if (!ev || ev->type != PHAROS_EV_DOT11) {
        return;
    }

    pharos_pulse_note(&s_pulse, ev->t_us);
    const pharos_ev_dot11_t *f = &ev->u.dot11;
    if (f->type != PHAROS_FT_MGMT || f->subtype != PHAROS_ST_BEACON) {
        return;
    }
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) {
        return;
    }
    /* Mirage counts DISTINCT NAMES per unit time - that is the whole detector.
     * Until v1.13.0 it was fed the transmitter address as a stand-in key, which
     * meant a flood of 300 fake names off one radio counted as one "name" and
     * the lens could never fire. A beacon with no SSID element is passed as a
     * genuine empty name rather than skipped: hidden networks are real. */
    pf_observe_ies(&s_engine, f->a2, f->ssid_len ? f->ssid : NULL,
                   f->ssid_len, f->ie_count, ev->t_us);
    xSemaphoreGive(s_lock);
}

static void mirage_tick(uint32_t dt_ms)
{
    (void)dt_ms;
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) {
        return;
    }
    pf_context_t ctx = {
        .dwell_permil = pharos_radio_dwell_permil(pharos_radio_channel()),
        .bus_yield_permil = pharos_bus_yield_permil(&s_bus),
        .window_ms = 12000,
    };
    pf_verdict_t v;
    pf_evaluate(&s_engine, &ctx, &v);
    if (v.band != s_verdict.band) {
        ESP_LOGI(TAG, "%s score=%u/%u ssids=%u new/min=%u.%u synth=%u%%",
                 pf_band_name(v.band), v.score, v.ceiling, v.distinct_ssids,
                 v.new_per_min_x10 / 10, v.new_per_min_x10 % 10,
                 v.synthetic_permil / 10);
    }
    s_verdict = v;
    xSemaphoreGive(s_lock);
}

bool pharos_lens_mirage_snapshot(pf_verdict_t *out)
{
    if (!out || !s_lock || xSemaphoreTake(s_lock, pdMS_TO_TICKS(5)) != pdTRUE) {
        return false;
    }
    *out = s_verdict;
    xSemaphoreGive(s_lock);
    return true;
}

bool pharos_lens_mirage_report(char *buf, size_t cap, prt_redact_t redact, uint32_t salt)
{
    pf_verdict_t v;
    if (!pharos_lens_mirage_snapshot(&v)) {
        return false;
    }
    prt_t w;
    prt_init(&w, buf, cap, redact, salt);
    prt_obj_begin(&w, NULL);
    prt_str(&w, "tool", "pharos");
    prt_str(&w, "lens", "wifi.mirage");
    prt_u32(&w, "uptime_ms", (uint32_t)(esp_timer_get_time() / 1000));
    prt_obj_begin(&w, "verdict");
    prt_str(&w, "band", pf_band_name(v.band));
    prt_u32(&w, "score", v.score);
    prt_u32(&w, "ceiling", v.ceiling);
    prt_u32(&w, "families", v.families);
    prt_u32(&w, "notes", v.notes);
    prt_u32(&w, "distinct_ssids", v.distinct_ssids);
    prt_u32(&w, "new_per_min_x10", v.new_per_min_x10);
    prt_u32(&w, "ephemeral_permil", v.ephemeral_permil);
    prt_u32(&w, "synthetic_permil", v.synthetic_permil);
    prt_str(&w, "advice", pf_band_advice(v.band));
    prt_obj_end(&w);
    prt_obj_end(&w);
    return prt_finish(&w);
}

static struct pharos_bus *mirage_ingest(void) { return &s_bus; }


/* Aegis: this lens speaks for the DISRUPT stage. See pharos_lens_t::stage_report
 * - the UI loop asks about once a second, so the finding survives the operator
 * moving on to another lens. */
static bool k_mirage_stage(uint8_t *stage, uint8_t *score, uint8_t *ceiling)
{
    *stage = 2; /* PA_STAGE_DISRUPT */
    *score = s_verdict.score;
    *ceiling = s_verdict.ceiling;
    return true;
}

static bool k_mirage_display(struct pharos_lens_display *o)
{
    pf_verdict_t v = s_verdict;
    snprintf(o->big, sizeof(o->big), "%u", v.score);
    snprintf(o->band, sizeof(o->band), "%s", pf_band_name(v.band));
    snprintf(o->detail, sizeof(o->detail), "%u names  ceil %u",
             (unsigned)v.distinct_ssids, v.ceiling);
    snprintf(o->advice, sizeof(o->advice), "%s", pf_band_advice(v.band));
    o->score = v.score; o->ceiling = v.ceiling; o->has_score = true;
    /* WHY it thinks so, on the glass. The engine has computed these families
     * all along; nothing was carrying them to the face, so this lens lit no
     * chips at all and its score had to be taken on trust. */
    o->families = v.families;
    o->fam_label[0] = "VOLUME";
    o->fam_label[1] = "NEW";
    o->fam_label[2] = "SYNTH";
    o->fam_label[3] = "BARE";
    o->has_history = pharos_pulse_fill(&s_pulse, (uint64_t)esp_timer_get_time(), o->history);
    /* WHO AND AT WHOM (see pharos_lens_display.actor). A flood has no one
     * address - inventing them is the method - so the actor is described,
     * not named, and only as far as the families go. */
    if (v.score >= 45u) {
        snprintf(o->actor, sizeof(o->actor), "%s",
                 v.synthetic_permil >= 500u
                     ? "One radio inventing networks on made-up addresses"
                     : "A radio announcing networks that are not there");
        snprintf(o->target, sizeof(o->target),
                 "Every Wi-Fi list in range: %u names so far",
                 (unsigned)v.distinct_ssids);
    }
    return true;
}

/* Beacon flooding: a lot of names, most of them seen once, many on software
 * addresses. Volume alone is a busy city; these three together are a flood. */
static bool k_mirage_row(unsigned index, struct pharos_lens_row *out)
{
    pf_verdict_t v;
    if (!pharos_lens_mirage_snapshot(&v)) return false;
    switch (index) {
    case 0:
        snprintf(out->left, sizeof(out->left), "distinct names");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.distinct_ssids);
        out->tone = PHAROS_TONE_NEUTRAL; return true;
    case 1:
        /* A RATE YOU DO NOT TRUST SHOULD NOT BE PRINTED AS A RATE.
         *
         * Until enough distinct names exist to extrapolate from, the engine
         * refuses to project one - so showing "x per minute" here would dress
         * a raw count as a measurement. It shows the count instead, which is
         * the thing that was actually observed. */
        if (v.notes & PF_NOTE_SHORT) {
            snprintf(out->left, sizeof(out->left), "names so far");
            snprintf(out->right, sizeof(out->right), "%u",
                     (unsigned)v.distinct_ssids);
            out->tone = PHAROS_TONE_DIM;
            return true;
        }
        snprintf(out->left, sizeof(out->left), "new per minute");
        snprintf(out->right, sizeof(out->right), "%u.%u",
                 (unsigned)(v.new_per_min_x10 / 10u), (unsigned)(v.new_per_min_x10 % 10u));
        out->tone = PHAROS_TONE_NEUTRAL; return true;
    case 2:
        snprintf(out->left, sizeof(out->left), "seen once or twice");
        snprintf(out->right, sizeof(out->right), "%u%%",
                 (unsigned)(v.ephemeral_permil / 10u));
        /* A real estate's names persist. Names that appear once are invented. */
        out->tone = (v.ephemeral_permil >= 700u) ? PHAROS_TONE_BAD : PHAROS_TONE_NEUTRAL;
        return true;
    case 3:
        snprintf(out->left, sizeof(out->left), "software addresses");
        snprintf(out->right, sizeof(out->right), "%u%%",
                 (unsigned)(v.synthetic_permil / 10u));
        out->tone = (v.synthetic_permil >= 700u) ? PHAROS_TONE_BAD : PHAROS_TONE_NEUTRAL;
        return true;
    case 4:
        /* THE VALIDATION ROW. A real access point beacons a dozen elements or
         * more; a hand-built flood frame carries three. Showing the share lets
         * the reading be checked against a street of genuine APs, which should
         * always sit at zero. */
        snprintf(out->left, sizeof(out->left), "bare beacons");
        if (v.ie_measured == 0u) {
            snprintf(out->right, sizeof(out->right), "-");
            out->tone = PHAROS_TONE_DIM;
        } else {
            const unsigned pct = (unsigned)(v.poverty_permil / 10u) > 100u
                                     ? 100u : (unsigned)(v.poverty_permil / 10u);
            const unsigned n = v.ie_measured > 99u ? 99u : (unsigned)v.ie_measured;
            snprintf(out->right, sizeof(out->right), "%u%% of %u", pct, n);
            out->tone = (v.families & PF_FAM_POVERTY) ? PHAROS_TONE_BAD
                      : (v.poverty_permil >= 300u)    ? PHAROS_TONE_WARN
                                                      : PHAROS_TONE_GOOD;
        }
        return true;
    case 5:
        snprintf(out->left, sizeof(out->left), "names from one OUI");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.widest_oui_names);
        out->tone = PHAROS_TONE_DIM; return true;
    default: return false;
    }
}

static const pharos_lens_t k_mirage = {
    .id = "wifi.mirage",
    .purpose = "fake AP floods",
    .name = "Mirage",
    .summary = "Detects the beacon flood that fills a phone with fake networks",
    .glyph = "sparkles",
    .kind = PHAROS_LENS_OBSERVE,
    .caps = PHAROS_CAP_WIFI_RX | PHAROS_CAP_WIFI_CHAN | PHAROS_CAP_STORAGE_W,
    .budget_ma = 132,
    .on_mount = mirage_mount,
    .on_start = mirage_start,
    .on_stop = mirage_stop,
    .on_tick = mirage_tick,
    .on_event = mirage_event,
    .ingest = mirage_ingest,
    .stage_report = k_mirage_stage,
    .display = k_mirage_display,
    .row = k_mirage_row,
    .row_head_left = "BEACON FLOOD",
    .row_head_right = "VALUE",
};

PHAROS_LENS_REGISTER(&k_mirage);

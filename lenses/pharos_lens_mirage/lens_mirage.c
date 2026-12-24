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

#include "pharos_air.h"
#include "pharos_bus.h"
#include "pharos_dot11.h"
#include "pharos_flood.h"
#include "pharos_pulse.h"
#include "pharos_lens.h"
#include "pharos_lens_copy.h"
#include "pharos_radio.h"
#include "pharos_report.h"

static const char *TAG = "lens.mirage";

#define MIRAGE_RING 1024 /* a flood is exactly when the ring matters */

EXT_RAM_BSS_ATTR static pharos_event_t s_slots[MIRAGE_RING];
static pharos_bus_t s_bus;
EXT_RAM_BSS_ATTR static pf_engine_t s_engine;
static pf_verdict_t s_verdict;
static SemaphoreHandle_t s_lock;

/* ---- LISTENING ALL THE TIME --------------------------------------------
 *
 * Mirage used to hear beacons for the five seconds a lap of the watchtower
 * gave it, and a flood that started and stopped inside somebody else's turn
 * was never counted. It now asks to overhear every beacon (`wants`), is
 * armed once, and is judged four times a second in the background from
 * whatever the receiver hears under the detector that does hold the radio.
 *
 * What that changes here:
 *   - the engine is primed once (mirage_arm) and never wiped by a mount;
 *   - counting runs over fixed windows on the clock, not over turns
 *     (pf_window_*, host-tested in the engine);
 *   - the ceiling is earned from the receiver's real share of the channel
 *     the beacons came from, read from the air ledger - so a flood heard
 *     in passing while hopping is a finding worth the radio (it asks to
 *     hold), and becomes an alarm only once something has camped on it;
 *   - on_event takes the lock for real (one tick), because it now runs
 *     while the UI task may be reading the verdict under another lens.
 *
 * on_event and on_judge both run on the one analytics task, so the engine
 * keeps a single writer; on_tick (UI task, only while active) evaluates
 * under the same lock. */
static pf_window_t s_window;
static uint8_t s_heard_channel;   /* where this window's beacons came from */
static uint64_t s_last_new_us;    /* the newest never-met name, while a finding */

static bool mirage_arm(void)
{
    static bool s_primed;
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
    }
    if (!s_primed && s_lock) {
        pf_reset(&s_engine);
        /* Marked once so the engine counts by window from the start: one
         * that is never told about a turn uses lifetime totals instead. */
        pf_turn_begin(&s_engine);
        memset(&s_verdict, 0, sizeof(s_verdict));
        memset(&s_window, 0, sizeof(s_window));
        s_primed = true;
    }
    return s_lock != NULL;
}

static bool mirage_mount(void)
{
    return mirage_arm() && pharos_bus_init(&s_bus, s_slots, MIRAGE_RING);
}

/* 0 = the brisk survey sweep; otherwise the channel this turn is camped on.
 * Touched only on the UI task (start and tick), like the radio itself. */
static uint8_t s_camp_channel;
static uint32_t s_camped_ms;

/* A RETUNE THAT FAILED IS SAID, AND TRIED AGAIN. See the same note in
 * lens_harvest.c: RADIO DOWN on the face, no reading on the ring, and the
 * sweep tried again every two seconds. */
static bool s_radio_down;
static uint32_t s_down_ms;

static bool mirage_rx(uint8_t camp)
{
    pharos_scan_plan_t plan = camp ? pharos_scan_plan_camp(camp)
                                   : pharos_scan_plan_survey();
    if (!camp) {
        plan.dwell_ms = 150;
    }
    plan.want_mgmt = true;
    return pharos_radio_rx_start(&plan, &s_bus);
}

static bool mirage_start(void)
{
    s_radio_down = false;
    s_down_ms = 0;
    /* Handed the radio because a flood was overheard: camp where it was
     * heard, since only time on that channel can raise the ceiling. On an
     * ordinary turn, the brisk survey sweep as before. */
    s_camp_channel = pharos_lens_take_channel_hint();
    s_camped_ms = 0;
    if (s_camp_channel) {
        ESP_LOGI(TAG, "handed the radio with a hint: camping on channel %u",
                 (unsigned)s_camp_channel);
    }
    return mirage_rx(s_camp_channel);
}

static void mirage_stop(void)
{
    s_radio_down = false;
    pharos_radio_rx_stop();
}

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
    if (!s_lock || xSemaphoreTake(s_lock, 1) != pdTRUE) {
        return;
    }
    /* Mirage counts DISTINCT NAMES per unit time - that is the whole detector.
     * Until v1.13.0 it was fed the transmitter address as a stand-in key, which
     * meant a flood of 300 fake names off one radio counted as one "name" and
     * the lens could never fire. A beacon with no SSID element is passed as a
     * genuine empty name rather than skipped: hidden networks are real. */
    const uint32_t before = pf_new_names(&s_engine);
    pf_observe_ies(&s_engine, f->a2, f->ssid_len ? f->ssid : NULL,
                   f->ssid_len, f->ie_count, ev->t_us);
    pf_window_note(&s_window, f->channel, pf_new_names(&s_engine) != before,
                   ev->t_us);
    xSemaphoreGive(s_lock);
}

/* One judgement, shared by the turn (active) and the background. Caller
 * holds s_lock. */
static void mirage_evaluate(uint64_t now, bool active)
{
    if (!s_window.start_us) {
        s_window.start_us = now;
    }
    if (pf_window_due(&s_window, now, s_verdict.score >= 45u)) {
        pf_turn_begin(&s_engine);
        pf_window_roll(&s_window, now);
    }
    const uint8_t ch = pf_window_channel(&s_window);
    if (ch) {
        s_heard_channel = ch;
    }
    const uint8_t judged = s_heard_channel ? s_heard_channel : pharos_radio_channel();
    uint16_t yield = pharos_radio_air_yield_permil((uint32_t)(PF_WINDOW_US / 1000ull));
    if (active) {
        const uint16_t own = pharos_bus_yield_permil(&s_bus);
        if (own < yield) {
            yield = own;
        }
    }
    pf_context_t ctx = {
        .dwell_permil = pharos_radio_air_permil(judged,
                                                (uint32_t)(PF_WINDOW_US / 1000ull)),
        .bus_yield_permil = yield,
        .window_ms = (uint32_t)(PF_WINDOW_US / 1000ull),
        .now_us = now,
    };
    pf_verdict_t v;
    pf_evaluate(&s_engine, &ctx, &v);
    if (v.band != s_verdict.band) {
        ESP_LOGI(TAG, "%s score=%u/%u ssids=%u new/min=%u.%u synth=%u%% ch%u %s",
                 pf_band_name(v.band), v.score, v.ceiling, v.distinct_ssids,
                 v.new_per_min_x10 / 10, v.new_per_min_x10 % 10,
                 v.synthetic_permil / 10, (unsigned)judged,
                 active ? "on its turn" : "overheard");
    }
    s_verdict = v;
    /* "When did it last invent a name" only means something while the
     * verdict is a finding: an ordinary street meets a new network now and
     * then, and that is not an attack coming back. */
    s_last_new_us = (v.score >= 45u) ? s_window.last_new_us : 0u;
    /* A fixed list invents nothing after its first second, and is still
     * being sent: for that finding "last heard doing it" is the newest
     * beacon of one of its names, or the card would call a flood that is
     * running STOPPED. */
    if (v.score >= 45u && (v.notes & PF_NOTE_STANDING) &&
        v.standing_last_us > s_last_new_us) {
        s_last_new_us = v.standing_last_us;
    }
}

/* Judged while NOT holding the radio: on the analytics task, a few times a
 * second, from the beacons overheard under whichever lens does hold it. */
static void mirage_judge(uint64_t now_us)
{
    if (!s_lock || xSemaphoreTake(s_lock, 1) != pdTRUE) {
        return;
    }
    mirage_evaluate(now_us, false);
    xSemaphoreGive(s_lock);
}

static void mirage_tick(uint32_t dt_ms)
{
    if (s_radio_down) {
        s_down_ms += dt_ms;
        if (s_down_ms >= 2000u) {
            s_down_ms = 0;
            if (mirage_rx(0)) {
                s_radio_down = false;
                ESP_LOGI(TAG, "the receiver is back: sweeping again");
            }
        }
        return;
    }
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) {
        return;
    }
    const uint64_t now = (uint64_t)esp_timer_get_time();
    mirage_evaluate(now, true);
    const bool finding = s_verdict.score >= 45u;
    const bool live = pf_window_live(&s_window, now);
    const uint8_t heard = s_heard_channel;
    xSemaphoreGive(s_lock);

    /* LOCK ON, AND LET GO. Outside the verdict lock, on the UI task - the
     * only task that may retune.
     *
     * A flood met on this lens's own sweeping turn reached SUSPICIOUS and
     * stopped there: 58 is all a hopping receiver may claim, and nothing
     * made it stand still (the drill, first run). So a finding whose names
     * are still arriving camps the channel they came from, where the
     * ceiling can be earned; and once no new name has come for a while it
     * goes back to the sweep, because a camped Mirage is deaf to a flood
     * on any other channel. */
    if (s_camp_channel) {
        s_camped_ms += dt_ms;
        if (!live && s_camped_ms >= 5000u) {
            pharos_radio_rx_stop();
            s_camp_channel = 0;
            s_camped_ms = 0;
            if (!mirage_rx(0)) {
                ESP_LOGE(TAG, "the receiver would not restart its sweep");
                s_radio_down = true;
                s_down_ms = 0;
            } else {
                ESP_LOGI(TAG, "no new names for a while: back to the sweep");
            }
        }
    } else if (finding && live && heard) {
        pharos_radio_rx_stop();
        if (mirage_rx(heard)) {
            s_camp_channel = heard;
            s_camped_ms = 0;
            ESP_LOGI(TAG, "names still arriving: camping on channel %u to confirm",
                     (unsigned)heard);
        } else if (!mirage_rx(0)) {
            ESP_LOGE(TAG, "the receiver would not restart");
            s_radio_down = true;
            s_down_ms = 0;
        }
    }
}

bool pharos_lens_mirage_snapshot(pf_verdict_t *out)
{
    return pharos_lens_copy(s_lock, out, &s_verdict, sizeof(s_verdict));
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
    prt_str(&w, "advice", pf_advice(&v));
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
    if (s_radio_down) {
        pharos_lens_radio_down(o);
        return true;
    }
    pf_verdict_t v;
    uint8_t heard = 0;
    uint64_t last_new = 0;
    bool live = false;
    if (!s_lock || xSemaphoreTake(s_lock, pdMS_TO_TICKS(5)) != pdTRUE) {
        return false;
    }
    v = s_verdict;
    heard = s_heard_channel;
    last_new = s_last_new_us;
    live = pf_window_live(&s_window, (uint64_t)esp_timer_get_time());
    xSemaphoreGive(s_lock);
    /* For the ring: where it was heard (the channel to camp on), when the
     * last invented name arrived (so the card can say LIVE, then STOPPED),
     * and - while names are still arriving - a request to keep the radio,
     * because only time on that channel can confirm it. The request ends
     * by itself three seconds after the last new name. */
    if (v.score >= 45u) {
        o->subject_channel = heard;
        o->hostile_us = last_new;
        o->hold = live && (v.families & PF_FAM_VOLUME);
    }
    /* WHAT THIS MEANS ON THE HOME RING, stated rather than read off the
     * score. For the first half-minute after boot the engine is LEARNING:
     * every network in the street is new to it, the score sits in the
     * thirties, and the ring - which now hears this lens from the first
     * second, not from its first turn - said "worth a look" at every
     * start-up. Meeting the neighbours is not a finding. */
    o->has_alert = true;
    o->alert = (v.score >= 70u) ? 3u
             : (v.score >= 45u) ? 2u
             : (v.score >= 20u && !(v.notes & PF_NOTE_LEARNING)) ? 1u
             : 0u;
    snprintf(o->big, sizeof(o->big), "%u", v.score);
    snprintf(o->band, sizeof(o->band), "%s", pf_band_name(v.band));
    snprintf(o->detail, sizeof(o->detail), "%u names, score can reach %u",
             (unsigned)v.distinct_ssids, v.ceiling);
    snprintf(o->advice, sizeof(o->advice), "%s", pf_advice(&v));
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
    /* Every beacon, whichever detector holds the radio. */
    .wants = PHAROS_WANT_BEACON,
    .on_arm = mirage_arm,
    .on_judge = mirage_judge,
    .ingest = mirage_ingest,
    .stage_report = k_mirage_stage,
    .display = k_mirage_display,
    .row = k_mirage_row,
    .row_head_left = "BEACON FLOOD",
    .row_head_right = "VALUE",
};

PHAROS_LENS_REGISTER(&k_mirage);

/* Pharos lens: Tamper - forged and broken frames, at every network in range
 *
 * Five checks that need one frame or a few: a channel move the network could
 * not have sent, malformed frames in its name, a flood of sign-in attempts,
 * WPA3 password guessing, and a second radio offering it with less security.
 * They used to exist only inside Ward, for the one network its owner chose,
 * so as shipped nobody had them.
 *
 * Judgement is in pharos_tamper.c, pure and host-tested: one row for each
 * network, each judged by itself. This lens listens under every other
 * detector (`wants`), is judged in the background, and on its own turn
 * sweeps like the rest - or camps on the channel of the network it has a
 * finding about, because only time on that channel raises what it may say.
 * Receive only. */
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "pharos_bus.h"
#include "pharos_lens.h"
#include "pharos_lens_copy.h"
#include "pharos_pulse.h"
#include "pharos_radio.h"
#include "pharos_tamper.h"

static const char *TAG = "lens.tamper";

#define TAMPER_RING 512
#define TAMPER_SPAN_MS ((uint32_t)PTM_WINDOW_S * 1000u)
/* A finding is LIVE while the thing it is about was heard this recently:
 * that is when it is worth standing still for. */
#define TAMPER_LIVE_US 3000000ull

EXT_RAM_BSS_ATTR static pharos_event_t s_slots[TAMPER_RING];
static pharos_bus_t s_bus;
EXT_RAM_BSS_ATTR static ptm_engine_t s_engine;
static ptm_verdict_t s_verdict;
static SemaphoreHandle_t s_lock;
static pharos_pulse_t s_pulse;

/* Armed once, never wiped by a mount: what is known about a network is
 * built over several laps of a receiver that hears a beacon or two of it
 * on each. */
static bool tamper_arm(void)
{
    static bool s_primed;
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
    }
    if (!s_primed && s_lock) {
        ptm_reset(&s_engine);
        memset(&s_verdict, 0, sizeof(s_verdict));
        s_primed = true;
    }
    return s_lock != NULL;
}

static bool tamper_mount(void)
{
    return tamper_arm() && pharos_bus_init(&s_bus, s_slots, TAMPER_RING);
}

/* 0 = the survey sweep; otherwise the channel this turn is camped on.
 * Touched only on the UI task (start and tick), like the radio itself. */
static uint8_t s_camp_channel;
static uint32_t s_camped_ms;
static bool s_radio_down;
static uint32_t s_down_ms;

static bool tamper_rx(uint8_t camp)
{
    pharos_scan_plan_t plan = camp ? pharos_scan_plan_camp(camp)
                                   : pharos_scan_plan_survey();
    plan.want_mgmt = true;
    return pharos_radio_rx_start(&plan, &s_bus);
}

static bool tamper_start(void)
{
    s_radio_down = false;
    s_down_ms = 0;
    s_camp_channel = pharos_lens_take_channel_hint();
    s_camped_ms = 0;
    if (s_camp_channel) {
        ESP_LOGI(TAG, "handed the radio with a hint: camping on channel %u",
                 (unsigned)s_camp_channel);
    }
    return tamper_rx(s_camp_channel);
}

static void tamper_stop(void)
{
    s_radio_down = false;
    pharos_radio_rx_stop();
}

/* On the receive task, under whichever detector holds the radio. One tick
 * for the lock, and the frame is let go if it cannot be had: the UI task
 * may be reading the verdict. */
static void tamper_event(const pharos_event_t *ev)
{
    if (!ev || ev->type != PHAROS_EV_DOT11) {
        return;
    }
    const pharos_ev_dot11_t *f = &ev->u.dot11;
    if (f->type != PHAROS_FT_MGMT) {
        return;
    }
    pharos_pulse_note(&s_pulse, ev->t_us);
    if (!s_lock || xSemaphoreTake(s_lock, 1) != pdTRUE) {
        return;
    }
    ptm_observe(&s_engine, f, ev->t_us);
    xSemaphoreGive(s_lock);
}

/* One judgement, shared by the turn and the background. Caller holds
 * s_lock. The ceiling is earned from the receiver's real share of the
 * channel the accused network is on. */
static void tamper_evaluate(uint64_t now)
{
    uint8_t ch = ptm_subject_channel(&s_engine, now);
    if (!ch) {
        ch = pharos_radio_channel();
    }
    ptm_verdict_t v;
    ptm_evaluate(&s_engine, now, pharos_radio_air_permil(ch, TAMPER_SPAN_MS), &v);
    if (v.band != s_verdict.band) {
        /* No name and no address in the log: the page shows them to the
         * person holding the device, and a log goes further than that. */
        ESP_LOGI(TAG, "%s score=%u/%u families=%02x ch%u networks=%u accused=%u",
                 ptm_band_name(v.band), v.score, v.ceiling, v.families,
                 (unsigned)v.channel, (unsigned)v.networks, (unsigned)v.accused);
    }
    s_verdict = v;
}

static void tamper_judge(uint64_t now_us)
{
    if (!s_lock || xSemaphoreTake(s_lock, 1) != pdTRUE) {
        return;
    }
    tamper_evaluate(now_us);
    xSemaphoreGive(s_lock);
}

static bool verdict_live(const ptm_verdict_t *v, uint64_t now)
{
    return v->score >= 40u && v->last_anomaly_us &&
           now >= v->last_anomaly_us && now - v->last_anomaly_us < TAMPER_LIVE_US;
}

static void tamper_tick(uint32_t dt_ms)
{
    if (s_radio_down) {
        s_down_ms += dt_ms;
        if (s_down_ms >= 2000u) {
            s_down_ms = 0;
            if (tamper_rx(0)) {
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
    tamper_evaluate(now);
    const bool live = verdict_live(&s_verdict, now);
    const uint8_t where = s_verdict.channel;
    xSemaphoreGive(s_lock);

    /* Stand still while it is happening, and go back to the sweep when it
     * has stopped: a camped receiver hears nothing on the other channels.
     * Outside the verdict lock, on the UI task - the only one that may
     * retune. */
    if (s_camp_channel) {
        s_camped_ms += dt_ms;
        if (!live && s_camped_ms >= 5000u) {
            pharos_radio_rx_stop();
            s_camp_channel = 0;
            s_camped_ms = 0;
            if (!tamper_rx(0)) {
                ESP_LOGE(TAG, "the receiver would not restart its sweep");
                s_radio_down = true;
                s_down_ms = 0;
            }
        }
    } else if (live && where) {
        pharos_radio_rx_stop();
        if (tamper_rx(where)) {
            s_camp_channel = where;
            s_camped_ms = 0;
            ESP_LOGI(TAG, "still happening: camping on channel %u", (unsigned)where);
        } else if (!tamper_rx(0)) {
            ESP_LOGE(TAG, "the receiver would not restart");
            s_radio_down = true;
            s_down_ms = 0;
        }
    }
}

bool pharos_lens_tamper_snapshot(ptm_verdict_t *out)
{
    return pharos_lens_copy(s_lock, out, &s_verdict, sizeof(s_verdict));
}

static struct pharos_bus *tamper_ingest(void) { return &s_bus; }

/* Aegis: forged announcements and floods push people off a network. */
static bool k_tamper_stage(uint8_t *stage, uint8_t *score, uint8_t *ceiling)
{
    *stage = 2; /* PA_STAGE_DISRUPT */
    *score = s_verdict.score;
    *ceiling = s_verdict.ceiling;
    return true;
}

static bool k_tamper_display(struct pharos_lens_display *o)
{
    if (s_radio_down) {
        pharos_lens_radio_down(o);
        return true;
    }
    ptm_verdict_t v;
    if (!pharos_lens_tamper_snapshot(&v)) {
        return false;
    }
    const uint64_t now = (uint64_t)esp_timer_get_time();

    o->has_alert = true;
    o->alert = (v.score >= 70u) ? 3u : (v.score >= 40u) ? 2u : (v.score >= 20u) ? 1u : 0u;
    snprintf(o->big, sizeof(o->big), "%u", v.score);
    snprintf(o->band, sizeof(o->band), "%s", ptm_band_name(v.band));
    snprintf(o->detail, sizeof(o->detail), "%u networks, score can reach %u",
             (unsigned)v.networks, v.ceiling);
    snprintf(o->advice, sizeof(o->advice), "%s", ptm_advice(&v));
    o->score = v.score;
    o->raw_score = v.raw_score;
    o->ceiling = v.ceiling;
    o->has_score = true;

    /* Four chips for five families: guessing and flooding are both
     * sign-ins that nobody means to finish. */
    o->families = (uint8_t)(((v.families & PTM_FAM_SWITCH) ? 1u : 0u) |
                            ((v.families & PTM_FAM_BROKEN) ? 2u : 0u) |
                            ((v.families & (PTM_FAM_FLOOD | PTM_FAM_GUESS)) ? 4u : 0u) |
                            ((v.families & PTM_FAM_DOWNGRADE) ? 8u : 0u));
    o->fam_label[0] = "MOVE";
    o->fam_label[1] = "BROKEN";
    o->fam_label[2] = "SIGN-IN";
    o->fam_label[3] = "WEAKER";
    o->has_history = pharos_pulse_fill(&s_pulse, now, o->history);

    if (v.has_subject && v.score >= 20u) {
        o->has_subject = true;
        snprintf(o->subject, sizeof(o->subject), "%s", v.ssid[0] ? v.ssid : "(no name)");
        memcpy(o->subject_addr, v.bssid, 6);
    }
    if (v.score >= 40u) {
        o->subject_channel = v.channel;
        o->hostile_us = v.last_anomaly_us;
        o->hold = verdict_live(&v, now);
        snprintf(o->actor, sizeof(o->actor), "A radio sending %s", ptm_what(&v));
        snprintf(o->target, sizeof(o->target), "%s, channel %u",
                 v.ssid[0] ? v.ssid : "A network with no name", (unsigned)v.channel);
    }
    return true;
}

static bool k_tamper_row(unsigned index, struct pharos_lens_row *out)
{
    ptm_verdict_t v;
    if (!pharos_lens_tamper_snapshot(&v)) {
        return false;
    }
    switch (index) {
    case 0:
        snprintf(out->left, sizeof(out->left), "networks watched");
        snprintf(out->right, sizeof(out->right), "%u of %u", (unsigned)v.known,
                 (unsigned)v.networks);
        out->tone = PHAROS_TONE_NEUTRAL;
        return true;
    case 1:
        snprintf(out->left, sizeof(out->left), "with something odd");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.accused);
        out->tone = v.accused ? PHAROS_TONE_WARN : PHAROS_TONE_GOOD;
        return true;
    case 2:
        snprintf(out->left, sizeof(out->left), "forged channel moves");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.switch_count);
        out->tone = v.switch_count ? PHAROS_TONE_BAD : PHAROS_TONE_DIM;
        return true;
    case 3:
        snprintf(out->left, sizeof(out->left), "malformed frames");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.broken_count);
        out->tone = v.broken_count ? PHAROS_TONE_BAD : PHAROS_TONE_DIM;
        return true;
    case 4:
        snprintf(out->left, sizeof(out->left), "sign-in senders, 5 s");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.flood_senders);
        out->tone = v.c_flood ? PHAROS_TONE_BAD : PHAROS_TONE_DIM;
        return true;
    case 5:
        snprintf(out->left, sizeof(out->left), "WPA3 commits, 5 s");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.guess_commits);
        out->tone = v.c_guess ? PHAROS_TONE_BAD : PHAROS_TONE_DIM;
        return true;
    case 6:
        snprintf(out->left, sizeof(out->left), "weaker beside stronger");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.downgrade_count);
        out->tone = v.c_downgrade ? PHAROS_TONE_BAD : PHAROS_TONE_DIM;
        return true;
    case 7:
        /* What it could not judge, said rather than left out. */
        snprintf(out->left, sizeof(out->left), "heard, not judged");
        snprintf(out->right, sizeof(out->right), "%u",
                 (unsigned)(v.unjudged > 9999u ? 9999u : v.unjudged));
        out->tone = PHAROS_TONE_DIM;
        return true;
    case 8:
        snprintf(out->left, sizeof(out->left), "always malformed");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.always_broken);
        out->tone = PHAROS_TONE_DIM;
        return true;
    case 9:
        if (!(v.notes & PTM_NOTE_CROWDED)) {
            return false;
        }
        snprintf(out->left, sizeof(out->left), "more here than I watch");
        snprintf(out->right, sizeof(out->right), "yes");
        out->tone = PHAROS_TONE_WARN;
        return true;
    default:
        return false;
    }
}

static const pharos_lens_t k_tamper = {
    .id = "wifi.tamper",
    .purpose = "forged frames",
    .name = "Tamper",
    .summary = "Detects forged and broken frames aimed at any network in range",
    .glyph = "shield-alert",
    .kind = PHAROS_LENS_OBSERVE,
    .caps = PHAROS_CAP_WIFI_RX | PHAROS_CAP_WIFI_CHAN | PHAROS_CAP_STORAGE_W,
    .budget_ma = 132,
    .on_mount = tamper_mount,
    .on_start = tamper_start,
    .on_stop = tamper_stop,
    .on_tick = tamper_tick,
    .on_event = tamper_event,
    /* Beacons to know the networks, sign-ins, and the action frames a
     * channel move can arrive in. */
    .wants = PHAROS_WANT_BEACON | PHAROS_WANT_JOIN | PHAROS_WANT_MGMT,
    .on_arm = tamper_arm,
    .on_judge = tamper_judge,
    .ingest = tamper_ingest,
    .stage_report = k_tamper_stage,
    .display = k_tamper_display,
    .row = k_tamper_row,
    .row_head_left = "NETWORK TAMPERING",
    .row_head_right = "VALUE",
};

PHAROS_LENS_REGISTER(&k_tamper);

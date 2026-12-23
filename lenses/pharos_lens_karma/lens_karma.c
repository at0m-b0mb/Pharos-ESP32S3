/* Pharos lens: Karma - the impersonation watch
 *
 * The natural companion to Probe. Probe shows you that phones shout the names
 * of networks they remember; Karma watches for the radio that answers "yes,
 * that's me" to every one of those shouts.
 *
 * It needs probe requests, probe responses and beacons, so it asks the radio
 * for management frames and camps a little longer than the survey default -
 * the whole detection rests on having genuinely heard what a radio does and
 * does not announce, and that is precisely the claim a fast hop cannot make.
 *
 * Judgement is in pharos_karma.c, pure and host-tested. This file translates
 * frames into engine calls and hands the UI a snapshot.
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
#include "pharos_karma.h"
#include "pharos_pulse.h"
#include "pharos_lens.h"
#include "pharos_lens_copy.h"
#include "pharos_radio.h"
#include "pharos_report.h"

static const char *TAG = "lens.karma";

#define KARMA_RING 512

EXT_RAM_BSS_ATTR static pharos_event_t s_slots[KARMA_RING];
static pharos_bus_t s_bus;
EXT_RAM_BSS_ATTR static pk_engine_t s_engine;
static pk_verdict_t s_verdict;
static SemaphoreHandle_t s_lock;

/* ---- LISTENING ALL THE TIME --------------------------------------------
 *
 * Karma was reset every time it was given the radio and judged only what it
 * heard inside that one five-second turn - and a phone has to probe, and
 * the trap has to answer, inside those same five seconds. It now asks to
 * overhear every probe, answer and beacon (`wants`), is armed once, and is
 * judged four times a second in the background.
 *
 *   - The engine is primed once and is NOT wiped by a mount; it is reset
 *     when a listening window closes (pk_window_*, host-tested in the
 *     engine), which is how it forgets radios that have gone.
 *   - The ceiling is earned from the receiver's real share of the channel
 *     the suspect answered on, read from the air ledger. Overheard while
 *     hopping it is a finding that asks for the radio; the alarm needs
 *     something to have camped there.
 *   - Handed the radio with a channel hint it camps on it; meeting the
 *     trap on its own sweeping turn it locks on by itself.
 *   - on_event takes the lock for real (one tick): it now runs while the
 *     UI may be reading the verdict under another lens.
 *
 * on_event and on_judge both run on the one analytics task, so the engine
 * keeps a single writer. */
static pk_window_t s_window;
static uint64_t s_last_answer_us; /* the suspect's newest answer, while a finding */

static bool karma_arm(void)
{
    static bool s_primed;
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
    }
    if (!s_primed && s_lock) {
        pk_reset(&s_engine);
        memset(&s_verdict, 0, sizeof(s_verdict));
        memset(&s_window, 0, sizeof(s_window));
        s_primed = true;
    }
    return s_lock != NULL;
}

static bool karma_mount(void)
{
    return karma_arm() && pharos_bus_init(&s_bus, s_slots, KARMA_RING);
}

/* 0 = the slow survey sweep; otherwise the channel this turn is camped on.
 * Touched only on the UI task (start and tick), like the radio itself. */
static uint8_t s_camp_channel;
static uint32_t s_camped_ms;

/* A RETUNE THAT FAILED IS SAID, AND TRIED AGAIN. See the same note in
 * lens_harvest.c: RADIO DOWN on the face, no reading on the ring, and the
 * sweep tried again every two seconds. */
static bool s_radio_down;
static uint32_t s_down_ms;

static bool karma_rx(uint8_t camp)
{
    pharos_scan_plan_t plan = camp ? pharos_scan_plan_camp(camp)
                                   : pharos_scan_plan_survey();
    if (!camp) {
        /* Longer dwell than the survey default: "this radio never announced
         * that name" is only worth saying if we listened long enough to have
         * heard it. */
        plan.dwell_ms = 600;
    }
    plan.want_mgmt = true;
    return pharos_radio_rx_start(&plan, &s_bus);
}

static bool karma_start(void)
{
    s_radio_down = false;
    s_down_ms = 0;
    s_camp_channel = pharos_lens_take_channel_hint();
    s_camped_ms = 0;
    if (s_camp_channel) {
        ESP_LOGI(TAG, "handed the radio with a hint: camping on channel %u",
                 (unsigned)s_camp_channel);
    }
    return karma_rx(s_camp_channel);
}

static void karma_stop(void)
{
    s_radio_down = false;
    pharos_radio_rx_stop();
}

/* The shared activity ribbon: one call per event in, one call per repaint
 * out. Before this, every lens but Watch drew an empty timeline. */
static pharos_pulse_t s_pulse;

static void karma_event(const pharos_event_t *ev)
{
    if (!ev || ev->type != PHAROS_EV_DOT11) {
        return;
    }
    pharos_pulse_note(&s_pulse, ev->t_us);
    const pharos_ev_dot11_t *f = &ev->u.dot11;
    if (f->type != PHAROS_FT_MGMT) {
        return;
    }
    if (!s_lock || xSemaphoreTake(s_lock, 1) != pdTRUE) {
        return;
    }
    /* Karma is ENTIRELY a question about names: does this radio answer to a
     * name it never advertises? Feeding it NULL, as this did until v1.13.0,
     * left it structurally unable to detect anything - it reported NORMAL
     * forever, honestly but uselessly. */
    const char *ssid = f->ssid_len ? f->ssid : NULL;
    switch (f->subtype) {
    case PHAROS_ST_PROBE_REQ:
        pk_observe_probe(&s_engine, ssid, f->ssid_len, ev->t_us);
        break;
    case PHAROS_ST_PROBE_RESP:
        pk_observe_response(&s_engine, f->a2, ssid, f->ssid_len, f->rssi, f->channel, ev->t_us);
        /* Only the suspect of a finding keeps a case open: honest access
         * points answer probes all day. */
        if (pk_worth_camping(&s_verdict) && memcmp(f->a2, s_verdict.suspect, 6) == 0) {
            pk_window_answer(&s_window, f->channel, ev->t_us);
        }
        break;
    case PHAROS_ST_BEACON:
        pk_observe_beacon(&s_engine, f->a2, ssid, f->ssid_len, f->rssi, f->channel, ev->t_us);
        break;
    default:
        break;
    }
    xSemaphoreGive(s_lock);
}

/* Where the suspect was last heard: the channel the receiver was tuned to
 * for its newest frame, which is where to camp. Caller holds s_lock. */
static uint8_t karma_suspect_channel(const pk_verdict_t *v)
{
    for (unsigned i = 0; i < s_engine.n_responders; i++) {
        const pk_responder_t *r = &s_engine.responders[i];
        if (r->in_use && memcmp(r->bssid, v->suspect, 6) == 0) {
            return r->channel;
        }
    }
    return 0;
}

/* One judgement, shared by the turn (active) and the background. Caller
 * holds s_lock. */
static void karma_evaluate(uint64_t now, bool active)
{
    if (!s_window.start_us) {
        s_window.start_us = now;
    }
    if (pk_window_due(&s_window, now, pk_worth_camping(&s_verdict))) {
        /* Forget: the engine keeps no clocks, so this is how a radio that
         * has gone leaves the table. */
        pk_reset(&s_engine);
        pk_window_roll(&s_window, now);
    }
    const uint8_t judged = s_window.answer_channel ? s_window.answer_channel
                                                   : pharos_radio_channel();
    uint16_t yield = pharos_radio_air_yield_permil(12000u);
    if (active) {
        const uint16_t own = pharos_bus_yield_permil(&s_bus);
        if (own < yield) {
            yield = own;
        }
    }
    pk_context_t ctx = {
        .dwell_permil = pharos_radio_air_permil(judged, 12000u),
        .bus_yield_permil = yield,
    };
    pk_verdict_t v;
    pk_evaluate(&s_engine, &ctx, &v);
    if (v.band != s_verdict.band) {
        ESP_LOGI(TAG, "%s score=%u/%u answered=%u unannounced=%u ch%u %s",
                 pk_band_name(v.band), v.score, v.ceiling, v.answered_ssids,
                 v.unannounced, (unsigned)judged,
                 active ? "on its turn" : "overheard");
    }
    /* A finding seen for the first time has, by definition, just answered:
     * start its case clock from now rather than waiting for the next one. */
    if (pk_worth_camping(&v) && !pk_worth_camping(&s_verdict) &&
        !pk_window_live(&s_window, now)) {
        pk_window_answer(&s_window, karma_suspect_channel(&v), now);
    }
    s_verdict = v;
    s_last_answer_us = (v.score >= 45u) ? s_window.last_answer_us : 0u;
}

/* Judged while NOT holding the radio: on the analytics task, a few times a
 * second, from what was overheard under whichever lens does hold it. */
static void karma_judge(uint64_t now_us)
{
    if (!s_lock || xSemaphoreTake(s_lock, 1) != pdTRUE) {
        return;
    }
    karma_evaluate(now_us, false);
    xSemaphoreGive(s_lock);
}

static void karma_tick(uint32_t dt_ms)
{
    if (s_radio_down) {
        s_down_ms += dt_ms;
        if (s_down_ms >= 2000u) {
            s_down_ms = 0;
            if (karma_rx(0)) {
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
    karma_evaluate(now, true);
    const bool finding = pk_worth_camping(&s_verdict);
    const bool live = pk_window_live(&s_window, now);
    const uint8_t heard = s_window.answer_channel;
    xSemaphoreGive(s_lock);

    /* LOCK ON, AND LET GO - on the UI task, the only one that may retune.
     * A finding whose suspect is still answering camps the channel it
     * answered on, where the ceiling can be earned; once it has been quiet
     * a while the sweep resumes, because a camped Karma hears no trap on
     * any other channel. */
    if (s_camp_channel) {
        s_camped_ms += dt_ms;
        if (!live && s_camped_ms >= 5000u) {
            pharos_radio_rx_stop();
            s_camp_channel = 0;
            s_camped_ms = 0;
            if (!karma_rx(0)) {
                ESP_LOGE(TAG, "the receiver would not restart its sweep");
                s_radio_down = true;
                s_down_ms = 0;
            } else {
                ESP_LOGI(TAG, "the suspect has gone quiet: back to the sweep");
            }
        }
    } else if (finding && live && heard) {
        pharos_radio_rx_stop();
        if (karma_rx(heard)) {
            s_camp_channel = heard;
            s_camped_ms = 0;
            ESP_LOGI(TAG, "still answering: camping on channel %u to confirm",
                     (unsigned)heard);
        } else if (!karma_rx(0)) {
            ESP_LOGE(TAG, "the receiver would not restart");
            s_radio_down = true;
            s_down_ms = 0;
        }
    }
}

bool pharos_lens_karma_snapshot(pk_verdict_t *out)
{
    return pharos_lens_copy(s_lock, out, &s_verdict, sizeof(s_verdict));
}

bool pharos_lens_karma_report(char *buf, size_t cap, prt_redact_t redact, uint32_t salt)
{
    pk_verdict_t v;
    if (!pharos_lens_karma_snapshot(&v)) {
        return false;
    }
    prt_t w;
    prt_init(&w, buf, cap, redact, salt);
    prt_obj_begin(&w, NULL);
    prt_str(&w, "tool", "pharos");
    prt_str(&w, "lens", "wifi.karma");
    prt_u32(&w, "uptime_ms", (uint32_t)(esp_timer_get_time() / 1000));
    prt_obj_begin(&w, "verdict");
    prt_str(&w, "band", pk_band_name(v.band));
    prt_u32(&w, "score", v.score);
    prt_u32(&w, "raw_score", v.raw_score);
    prt_u32(&w, "ceiling", v.ceiling);
    prt_u32(&w, "families", v.families);
    prt_u32(&w, "notes", v.notes);
    prt_mac(&w, "suspect", v.suspect);
    prt_u32(&w, "answered_ssids", v.answered_ssids);
    prt_u32(&w, "unannounced", v.unannounced);
    prt_u32(&w, "echoed", v.echoed);
    prt_str(&w, "headline", v.headline);
    prt_str(&w, "advice", pk_advice(&v));
    prt_obj_end(&w);
    prt_obj_end(&w);
    return prt_finish(&w);
}

static struct pharos_bus *karma_ingest(void) { return &s_bus; }


/* Aegis: this lens speaks for the IMPERSONATE stage. See pharos_lens_t::stage_report
 * - the UI loop asks about once a second, so the finding survives the operator
 * moving on to another lens. */
static bool k_karma_stage(uint8_t *stage, uint8_t *score, uint8_t *ceiling)
{
    *stage = 1; /* PA_STAGE_IMPERSONATE */
    *score = s_verdict.score;
    *ceiling = s_verdict.ceiling;
    return true;
}

static bool k_karma_display(struct pharos_lens_display *o)
{
    if (s_radio_down) {
        pharos_lens_radio_down(o);
        return true;
    }
    pk_verdict_t v;
    uint8_t heard = 0;
    uint64_t last_answer = 0;
    bool live = false;
    if (!s_lock || xSemaphoreTake(s_lock, pdMS_TO_TICKS(5)) != pdTRUE) {
        return false;
    }
    v = s_verdict;
    heard = s_window.answer_channel;
    last_answer = s_last_answer_us;
    live = pk_window_live(&s_window, (uint64_t)esp_timer_get_time());
    xSemaphoreGive(s_lock);
    /* For the ring: where the suspect answered (the channel to camp on),
     * when it last did (so the card can say LIVE, then STOPPED), and - while
     * it is still answering - a request to keep the radio. The request ends
     * by itself ten seconds after its last answer. */
    if (v.score >= 45u) {
        o->hostile_us = last_answer;
    }
    /* WHAT THIS MEANS ON THE HOME RING, stated rather than read off the
     * score. Listening all the time, a ten-minute soak in an ordinary room
     * showed the score touch 28 six times for a few seconds each: a mesh
     * node answering a probe before its own beacon had been heard, which
     * looks for that moment like "answers for a name another radio
     * announces". The engine already refuses to call that a finding
     * (UNHEARD caps it at 44); it must not be "worth a look" on the ring
     * either, or the ring cries wolf every few minutes. Below the finding
     * line, only a radio whose own beacons HAVE been heard is worth a look. */
    o->has_alert = true;
    o->alert = (v.score >= 70u) ? 3u
             : (v.score >= 45u) ? 2u
             : (v.score >= 20u &&
                !(v.notes & (PK_NOTE_UNHEARD | PK_NOTE_MULTI_SSID | PK_NOTE_HIDDEN))) ? 1u
             : 0u;
    /* The radio is asked for on the weaker sign too (pk_worth_camping):
     * standing still is how the claim is earned, and it costs nothing to
     * be wrong about - the ring rations grabs and this lets go after five
     * quiet seconds. */
    if (pk_worth_camping(&v)) {
        o->subject_channel = heard;
        o->hold = live;
    }
    snprintf(o->big, sizeof(o->big), "%u", v.score);
    snprintf(o->band, sizeof(o->band), "%s", pk_band_name(v.band));
    snprintf(o->detail, sizeof(o->detail), "%u answered, score can reach %u",
             (unsigned)v.answered_ssids, v.ceiling);
    snprintf(o->advice, sizeof(o->advice), "%s", pk_advice(&v));
    o->score = v.score; o->ceiling = v.ceiling; o->has_score = true;
    /* WHY it thinks so, on the glass. The engine has computed these families
     * all along; nothing was carrying them to the face, so this lens lit no
     * chips at all and its score had to be taken on trust. */
    o->families = v.families;
    o->fam_label[0] = "BREADTH";
    o->fam_label[1] = "ABSENT";
    o->fam_label[2] = "ECHO";
    /* The fourth slot was empty and the strongest family had nowhere to go:
     * an IMPOSTOR finding would have lifted the score with no chip to explain
     * why. */
    o->fam_label[3] = "STOLEN";
    o->has_history = pharos_pulse_fill(&s_pulse, (uint64_t)esp_timer_get_time(), o->history);
    /* WHO AND AT WHOM (see pharos_lens_display.actor): the responder's own
     * address - it is the one transmitting, so this address IS the actor -
     * and the phones whose remembered names it is agreeing to be. */
    if (v.score >= 45u &&
        (v.suspect[0] | v.suspect[1] | v.suspect[2] | v.suspect[3] |
         v.suspect[4] | v.suspect[5])) {
        if (v.lone_radios) {
            snprintf(o->actor, sizeof(o->actor),
                     "%u radios, the loudest at %02X:%02X:%02X:%02X:%02X:%02X",
                     (unsigned)v.lone_radios, v.suspect[0], v.suspect[1], v.suspect[2],
                     v.suspect[3], v.suspect[4], v.suspect[5]);
        } else {
            snprintf(o->actor, sizeof(o->actor),
                     "The radio at %02X:%02X:%02X:%02X:%02X:%02X",
                     v.suspect[0], v.suspect[1], v.suspect[2], v.suspect[3],
                     v.suspect[4], v.suspect[5]);
        }
        snprintf(o->target, sizeof(o->target),
                 "Phones asking for saved networks: %u name%s answered",
                 (unsigned)v.answered_ssids, pharos_plural(v.answered_ssids));
    }
    return true;
}

/* A KARMA responder answers to names nobody advertised. These rows are that
 * sentence as numbers: how many names it answered for, and how many of those
 * it never announced itself - the gap IS the attack. */
static bool k_karma_row(unsigned index, struct pharos_lens_row *out)
{
    pk_verdict_t v;
    if (!pharos_lens_karma_snapshot(&v)) return false;
    switch (index) {
    case 0:
        snprintf(out->left, sizeof(out->left), "names answered");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.answered_ssids);
        out->tone = PHAROS_TONE_NEUTRAL; return true;
    case 1:
        /* A radio that beaconed the names it answers for cannot be shown as
         * "never announced": what is wrong with it is that one address
         * announced all of them, so that is the number given. */
        if (v.notes & PK_NOTE_PARADE) {
            snprintf(out->left, sizeof(out->left), "names from 1 address");
            snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.paraded);
            out->tone = PHAROS_TONE_BAD; return true;
        }
        snprintf(out->left, sizeof(out->left), "never announced");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.unannounced);
        /* The gap is the finding: a legitimate multi-SSID access point
         * beacons every name it answers for, each from its own address. */
        out->tone = v.unannounced ? PHAROS_TONE_BAD : PHAROS_TONE_GOOD; return true;
    case 2:
        snprintf(out->left, sizeof(out->left), "answered promptly");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.echoed);
        out->tone = v.echoed ? PHAROS_TONE_WARN : PHAROS_TONE_DIM; return true;
    case 3:
        snprintf(out->left, sizeof(out->left), "responder");
        snprintf(out->right, sizeof(out->right), "%02x:%02x:%02x",
                 v.suspect[3], v.suspect[4], v.suspect[5]);
        out->tone = v.unannounced ? PHAROS_TONE_BAD : PHAROS_TONE_DIM; return true;
    default: return false;
    }
}

static const pharos_lens_t k_karma = {
    .id = "wifi.karma",
    .purpose = "APs answering any name",
    .name = "Karma",
    .summary = "Finds the radio that agrees to be whatever a phone asks for",
    .glyph = "mask",
    .kind = PHAROS_LENS_OBSERVE,
    .caps = PHAROS_CAP_WIFI_RX | PHAROS_CAP_WIFI_CHAN | PHAROS_CAP_STORAGE_W,
    .budget_ma = 132,
    .on_mount = karma_mount,
    .on_start = karma_start,
    .on_stop = karma_stop,
    .on_tick = karma_tick,
    .on_event = karma_event,
    /* Every probe, answer and beacon, whichever detector holds the radio. */
    .wants = PHAROS_WANT_BEACON | PHAROS_WANT_PROBE,
    .on_arm = karma_arm,
    .on_judge = karma_judge,
    .ingest = karma_ingest,
    .stage_report = k_karma_stage,
    .display = k_karma_display,
    .row = k_karma_row,
    .row_head_left = "RESPONDER",
    .row_head_right = "COUNT",
};

PHAROS_LENS_REGISTER(&k_karma);

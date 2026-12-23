/* Pharos lens: Vigil - is a tracker travelling with you?
 *
 * The first lens to use the Bluetooth radio, which has sat idle since v1.0.
 * It listens for item trackers (AirTag, Tile, SmartTag) and answers the only
 * question that matters about them: not "is one nearby" - one always is - but
 * "is one still with me now that I have MOVED?"
 *
 * Movement without a GPS: the lens periodically hashes the set of access
 * points the Wi-Fi radio can hear into a signature, and hands it to the engine
 * as a "locale". When that landscape turns over, you are somewhere else. A
 * tracker present across several locales is travelling with you.
 *
 * That means this lens uses BOTH radios at once - BLE to hear the tags, Wi-Fi
 * to know whether you have moved - which is why it declares both capabilities.
 * Neither transmits: the BLE scan is passive by construction (see
 * pharos_radio.c) and the Wi-Fi side is promiscuous receive.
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
#include "pharos_pulse.h"
#include "pharos_lens.h"
#include "pharos_lens_copy.h"
#include "pharos_sense.h"
#include "pharos_ui.h"
#include "pharos_radio.h"
#include "pharos_report.h"
#include "pharos_vigil.h"
#include "pharos_survey_hook.h"

static const char *TAG = "lens.vigil";

#define VIGIL_RING 512
#define VIGIL_LOCALE_MS 20000 /* re-read the landscape this often */

EXT_RAM_BSS_ATTR static pharos_event_t s_slots[VIGIL_RING];
static pharos_bus_t s_bus;
/* ONE PRODUCER PER RING. The Wi-Fi callback and the NimBLE host task
 * are different tasks on different cores, and pharos_bus_push is
 * single-producer by implementation - sharing one ring between them
 * tears events across a union. See pharos_lens_t.ingest_aux. */
EXT_RAM_BSS_ATTR static pharos_event_t s_ble_slots[VIGIL_RING];
static pharos_bus_t s_ble_bus;

EXT_RAM_BSS_ATTR static pv_state_t s_engine;
static pv_verdict_t s_verdict;

/* THE STEP BASELINE ROLLS.
 *
 * It was the step count at the first mount, so one walk after boot opened
 * the motion gate for the rest of the session: walk to a table, sit there
 * for hours, and routers turning over could still make a tag beside you
 * "follow" you. Now the baseline is the step count at the oldest locale
 * sample inside VIGIL_MOVE_WINDOW_MS, so "you moved" means you moved
 * recently. */
#define VIGIL_MOVE_WINDOW_US (30ull * 60ull * 1000000ull)
#define VIGIL_STEP_SAMPLES 24u
static uint32_t s_step_mark;
static uint32_t s_stp_steps[VIGIL_STEP_SAMPLES];
static uint64_t s_stp_t[VIGIL_STEP_SAMPLES];
static unsigned s_stp_n, s_stp_head;

static void step_sample(uint64_t now)
{
    s_stp_steps[s_stp_head] = pharos_sense_steps();
    s_stp_t[s_stp_head] = now;
    s_stp_head = (s_stp_head + 1u) % VIGIL_STEP_SAMPLES;
    if (s_stp_n < VIGIL_STEP_SAMPLES) s_stp_n++;
    /* The oldest sample still inside the window is the baseline. */
    uint64_t best_t = 0;
    bool found = false;
    for (unsigned i = 0; i < s_stp_n; i++) {
        if (now - s_stp_t[i] <= VIGIL_MOVE_WINDOW_US &&
            (!found || s_stp_t[i] < best_t)) {
            best_t = s_stp_t[i];
            s_step_mark = s_stp_steps[i];
            found = true;
        }
    }
}
static bool s_motion_gated; /* the last verdict was held back by stillness */

/* The guided follow check (see vigil_select). Up here because the tick
 * records what it sees during one. */
static uint64_t s_chk_until_us;     /* walking until, or 0             */
static uint32_t s_chk_steps0;
static uint8_t s_chk_result;        /* 0 none, 1 clear, 2 followed, 3 too still */
static uint32_t s_chk_steps, s_chk_found;
static uint64_t s_chk_show_until_us;
static uint32_t s_chk_seen;         /* most followers the tick saw     */
static SemaphoreHandle_t s_lock;
static pv_band_t s_last_band;

/* The access-point landscape, accumulated between locale samples. Each BSSID
 * sets one bit, so the signature is a cheap set summary the engine can compare
 * without needing the addresses themselves - which also means no MAC ever
 * leaves this lens for the locale path. */
static uint32_t s_sig_accum[PV_SIG_WORDS];
static uint32_t s_locale_ms;

/* HOW MUCH OF THAT WINDOW THE RECEIVER SPENT LOOKING ROUND.
 *
 * The landscape is gathered under every watch, and some watches camp: Watch
 * locks on to a burst, Harvest sits on a channel for as long as handshakes
 * are being taken there. A window gathered on one channel is that channel's
 * neighbours and nothing else, and two of them in a row read as a move. It
 * was seen on the bench: a minute of Harvest camping through a drill, and a
 * tag on the desk went to "a tracker stayed with you" on a device that had
 * not left the desk.
 *
 * So each judgement notes whether the receiver has been round the band
 * lately - at least VIGIL_SWEEP_CHANNELS different channels inside the last
 * couple of seconds, which a sweep manages several times over and a camp
 * cannot - and the window is handed to the engine with the share of it for
 * which that was true. The engine sets aside a window that was mostly a
 * camp (pv_observe_locale_swept). */
#define VIGIL_SWEEP_RECENT_MS 2000
#define VIGIL_SWEEP_CHANNELS 7
static uint32_t s_swept_ms;

/* THE EVIDENCE MUST SURVIVE BEING HANDED THE RADIO BACK AND FORTH.
 *
 * This wiped the whole engine on every mount, and on the watchtower - which
 * is how the device boots, with ble.vigil armed on the ring - a mount happens
 * at the start of every turn. A turn is 5000 ms and the locale timer needs
 * VIGIL_LOCALE_MS, which is 20000. So pv_observe_locale() was NEVER reached
 * while Vigil ran on the ring.
 *
 * With no locales, every tag scored the "seen, but you have not moved" arm,
 * the verdict was capped at 44, and PV_BAND_PERSISTENT and PV_BAND_FOLLOWING
 * - the only two conclusions this lens exists to reach - were unreachable.
 * The anti-stalking watch was structurally incapable of reporting a follower
 * in the mode it ships in. The device confirms it: "0 places" on the Vigil
 * face after minutes of rotation.
 *
 * Being followed is measured over a walk between places. That evidence
 * cannot be rebuilt in five seconds, so it is not thrown away: a mount now
 * sets up the lock and the rings, and leaves the tags, the locales, the
 * landscape accumulator and the step baseline where they were. The operator's
 * "this one is mine" list lives in the engine too, and was being destroyed
 * the same way.
 *
 * The one-time initialisation still happens once, on the first mount. */
static bool s_primed;

/* Armed once - by the first mount, or by the ring when this lens is set
 * to overhear - and never again: see the note above. */
static bool vigil_arm(void)
{
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
    }
    if (!s_primed && s_lock) {
        pv_reset(&s_engine);
        s_step_mark = pharos_sense_steps();
        step_sample((uint64_t)esp_timer_get_time());
        memset(s_sig_accum, 0, sizeof(s_sig_accum));
        s_locale_ms = 0;
        s_swept_ms = 0;
        memset(&s_verdict, 0, sizeof(s_verdict));
        s_last_band = PV_BAND_QUIET;
        s_motion_gated = false;
        s_primed = true;
    }
    return s_lock != NULL;
}

static bool vigil_mount(void)
{
    /* The verdict is NOT cleared here any more: this lens is judged in the
     * background between its turns, and a mount that zeroed the verdict
     * made the ring read "nothing" for a tick every lap. */
    return vigil_arm() && pharos_bus_init(&s_bus, s_slots, VIGIL_RING) &&
           pharos_bus_init(&s_ble_bus, s_ble_slots, VIGIL_RING);
}

static bool vigil_start(void)
{
    /* Wi-Fi first, for the locale signal, then the BLE observer. */
    pharos_scan_plan_t plan = pharos_scan_plan_survey();
    plan.dwell_ms = 250;
    plan.want_mgmt = true;
    if (!pharos_radio_rx_start(&plan, &s_bus)) {
        return false;
    }
    if (!pharos_radio_ble_scan_start(&s_ble_bus)) {
        ESP_LOGE(TAG, "BLE observer would not start - Vigil cannot see tags");
        pharos_radio_rx_stop();
        return false;
    }
    return true;
}

static void vigil_stop(void)
{
    pharos_radio_ble_scan_stop();
    pharos_radio_rx_stop();
}

/* The shared activity ribbon: one call per event in, one call per repaint
 * out. Before this, every lens but Watch drew an empty timeline. */
static pharos_pulse_t s_pulse;

static void vigil_event(const pharos_event_t *ev)
{
    if (!ev) {
        return;
    }
    pharos_pulse_note(&s_pulse, ev->t_us);
    /* The lock, for real: this now runs under every other lens too, while
     * the UI task may be reading tags or the background judge evaluating. */
    if (ev->type != PHAROS_EV_BLE_ADV && ev->type != PHAROS_EV_DOT11) {
        return;
    }
    if (!s_lock || xSemaphoreTake(s_lock, 1) != pdTRUE) {
        return;
    }
    if (ev->type == PHAROS_EV_BLE_ADV) {
        pv_observe_adv(&s_engine, ev->u.ble.addr, ev->u.ble.addr_type,
                       ev->u.ble.rssi, ev->u.ble.data,
                       pharos_ev_ble_len(&ev->u.ble),
                       ev->t_us);
    } else {
        const pharos_ev_dot11_t *f = &ev->u.dot11;
        if (f->type == PHAROS_FT_MGMT && f->subtype == PHAROS_ST_BEACON) {
            /* One bit per access point, folded from the BSSID. Cheap, order
             * independent, and it keeps no addresses. */
            uint32_t h = 2166136261u;
            for (int i = 0; i < 6; i++) {
                h ^= f->a2[i];
                h *= 16777619u;
            }
            s_sig_accum[(h >> 5) & (PV_SIG_WORDS - 1u)] |= (1u << (h & 31u));
        }
    }
    xSemaphoreGive(s_lock);
}

/* ---- LISTENING ALL THE TIME --------------------------------------------
 *
 * Vigil used to hear Bluetooth for the five seconds a lap of the watchtower
 * gave it. It now overhears every advertisement the background observer
 * hears, and every beacon (for the "have you moved" landscape), whichever
 * detector holds the radio; and it is judged in the background.
 *
 * The old tick did three jobs, and they now run where each is allowed to:
 *
 *   vigil_notes     UI task only. Files tags in the sightings book and
 *                   reads the motion sensor - the book and the survey
 *                   belong to the UI task. Called from the tick on its
 *                   turn, and by the ring (on_notes) the rest of the time.
 *   vigil_evaluate  either task, under the lock. The locale clock, the
 *                   verdict, the motion gate. Called from the tick, and
 *                   from on_judge on the analytics task.
 *
 * A place still needs VIGIL_LOCALE_MS of listening - but that is now wall
 * time, not time spent holding the radio, so a place is one place again
 * rather than a lap and a half of turns. */

/* UI task. Caller holds s_lock. */
static void vigil_notes_locked(uint64_t now)
{
    /* Tell the engine whether anybody actually went anywhere.
     *
     * Locale turnover is evidence of movement, not proof: a rebooting router
     * or turning round in a big building looks the same. The accelerometer is
     * wrong in different circumstances, so when it says confidently that the
     * device has not moved, Vigil withholds FOLLOWING - see pv_set_moved. */
    {
        uint8_t mstate = 0;
        if (pharos_ui_motion(&mstate, NULL, NULL)) {
            /* The same motion engine, and the same rolling baseline, as the
             * gate below - "since boot" let one early walk count forever. */
            pv_set_moved(&s_engine, pharos_sense_travelled(s_step_mark));
        }
    }

    /* TELL THE FRONT PAGE WHAT IS HERE, BY NAME.
     *
     * Vigil has always known that the thing in the room is an AirTag and
     * that it has been in three places with you; that knowledge reached the
     * glass only if somebody navigated into this lens at the moment the
     * rotation was holding the radio. The book remembers it instead.
     *
     * Deduplicated by address inside the book, so once per tag per tick is
     * both correct and cheap - and the engine's own verdict decides whether
     * a tag is "nearby" or "following you", because that judgement needs
     * locale history this loop does not have. */
    {
        pv_verdict_t vv;
        pv_evaluate(&s_engine, now, &vv);
        for (unsigned i = 0; i < PV_MAX_TAGS; i++) {
            pv_tag_t t;
            uint32_t mins = 0;
            if (!pv_tag_at(&s_engine, i, now, &t, &mins)) {
                break;
            }
            /* A tag that has gone is not told to the front page as here:
             * this loop runs every tick, and it used to renew the sighting
             * of every tag in the table for as long as the table held it. */
            if (pv_tag_lapsed(&t, now)) {
                continue;
            }
            /* Gated exactly as the lens' own verdict is below, so the
             * front page never says "following you" while this screen says
             * "you have not moved". And by the engine's own test of what
             * counts: a tag that says its owner is beside it is filed as
             * nearby, in however many places it was heard. */
            const bool following = (vv.band >= PV_BAND_FOLLOWING) &&
                                   pv_tag_is_follower(&t) &&
                                   pharos_sense_travelled(s_step_mark);
            pharos_sight_tracker(t.addr, (uint8_t)t.kind, following);
        }
    }

}

/* Either task. Caller holds s_lock. */
static void vigil_evaluate(uint64_t now, uint32_t dt_ms)
{
    if (__builtin_popcount(pharos_radio_air_visited(VIGIL_SWEEP_RECENT_MS)) >=
        VIGIL_SWEEP_CHANNELS) {
        s_swept_ms += dt_ms;
    }
    s_locale_ms += dt_ms;
    if (s_locale_ms >= VIGIL_LOCALE_MS) {
        const uint16_t swept = (uint16_t)(((uint64_t)s_swept_ms * 1000u) / s_locale_ms);
        s_locale_ms = 0;
        s_swept_ms = 0;
        /* An empty landscape is ignored by the engine; so is one gathered
         * while the receiver was camped. */
        pv_observe_locale_swept(&s_engine, s_sig_accum, swept, now);
        step_sample(now);
        memset(s_sig_accum, 0, sizeof(s_sig_accum)); /* a fresh picture */
    }

    pv_evaluate(&s_engine, now, &s_verdict);

    /* THE MOTION GATE.
     *
     * "It is travelling with you" is only a finding if YOU travelled. Vigil
     * infers that from Wi-Fi locale turnover, which is a good signal and a
     * fallible one in both directions: access points switch off at night and
     * the locale turns over while you sat still, and a car park has no Wi-Fi
     * to turn over at all.
     *
     * The accelerometer measures the same thing directly and fails in
     * completely different circumstances, which is the whole reason to have
     * it. So a FOLLOWING verdict now needs corroboration: if the person
     * holding this has not actually gone anywhere, the conclusion is refused
     * rather than scored down. A tracker that has been beside you the whole
     * time you sat at one table has not followed you anywhere, however many
     * neighbouring routers rebooted.
     *
     * pharos_sense_travelled() returns true when there is no IMU, so a board
     * without one behaves exactly as it did before this existed. */
    s_motion_gated = false;
    if (s_verdict.band >= PV_BAND_FOLLOWING &&
        !pharos_sense_travelled(s_step_mark)) {
        s_verdict.band = PV_BAND_PERSISTENT;
        /* The ceiling, not the score, because this is an observation-quality
         * limit of exactly the kind the rest of the project already models:
         * we cannot see far enough to say the stronger thing. */
        if (s_verdict.ceiling > 55u) {
            s_verdict.ceiling = 55u;
        }
        if (s_verdict.score > s_verdict.ceiling) {
            s_verdict.score = s_verdict.ceiling;
        }
        s_verdict.headline = "seen repeatedly, but you have not moved";
        s_motion_gated = true;
    }

    /* The follow check's answer comes from what the tick SAW during the
     * walk, not from whatever s_verdict holds at the instant the clock runs
     * out - a remount clears that to zero, and "0 following" read straight
     * after one was a false all-clear. */
    /* The walk is three minutes and FOLLOWING now takes ten minutes of
     * hearing a tag (PV_FOLLOW_MIN_US). `brief` is the engine saying time is
     * the only thing missing, which on a deliberate walk is the answer
     * asked for - with the same proof that somebody moved as the gate
     * above asks of the band. */
    const bool walk_follow =
        s_verdict.band >= PV_BAND_FOLLOWING ||
        (s_verdict.brief && pharos_sense_travelled(s_step_mark));
    if (s_chk_until_us && !s_motion_gated && walk_follow &&
        s_verdict.n_following > s_chk_seen) {
        s_chk_seen = s_verdict.n_following;
    }

    if (s_verdict.band != s_last_band) {
        ESP_LOGI(TAG, "%s score=%u/%u tags=%u following=%u locales=%u \"%s\"",
                 pv_band_name(s_verdict.band), s_verdict.score, s_verdict.ceiling,
                 s_verdict.n_tags, s_verdict.n_following, s_verdict.n_locales,
                 s_verdict.headline);
        s_last_band = s_verdict.band;
    }
}

static void vigil_tick(uint32_t dt_ms)
{
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) {
        return;
    }
    const uint64_t now = (uint64_t)esp_timer_get_time();
    vigil_notes_locked(now);
    vigil_evaluate(now, dt_ms);
    xSemaphoreGive(s_lock);
}

/* The ring calls this on the UI task for a Vigil that is listening but not
 * holding the radio: the half of the old tick that files what was found. */
static void vigil_notes(void)
{
    if (!s_lock || xSemaphoreTake(s_lock, 0) != pdTRUE) {
        return;
    }
    vigil_notes_locked((uint64_t)esp_timer_get_time());
    xSemaphoreGive(s_lock);
}

/* Judged while NOT holding the radio: on the analytics task, a few times a
 * second, with the wall time that really passed since the last judgement. */
static void vigil_judge(uint64_t now_us)
{
    static uint64_t s_judged_us;
    if (!s_lock || xSemaphoreTake(s_lock, 1) != pdTRUE) {
        return;
    }
    uint32_t dt = 250u;
    if (s_judged_us && now_us > s_judged_us) {
        const uint64_t d = (now_us - s_judged_us) / 1000ull;
        dt = (d > 1000ull) ? 1000u : (uint32_t)d;
    }
    s_judged_us = now_us;
    vigil_evaluate(now_us, dt);
    xSemaphoreGive(s_lock);
}

/* One device from the table, under the lock, so the UI never reads the engine
 * while the analytics core is writing it. */
bool pharos_lens_vigil_tag(unsigned index, pv_tag_t *out, uint32_t *minutes)
{
    if (!out || !s_lock || xSemaphoreTake(s_lock, 0) != pdTRUE) {
        return false;
    }
    const bool ok = pv_tag_at(&s_engine, index, (uint64_t)esp_timer_get_time(),
                              out, minutes);
    xSemaphoreGive(s_lock);
    return ok;
}

bool pharos_lens_vigil_snapshot(pv_verdict_t *out)
{
    return pharos_lens_copy(s_lock, out, &s_verdict, sizeof(s_verdict));
}

/* Mark the currently most-suspicious tag as the operator's own. Deliberate,
 * like adopting a baseline: your earbuds are supposed to follow you, and the
 * device should not pretend otherwise or quietly fudge the score. */
bool pharos_lens_vigil_mark_known(void)
{
    if (!s_lock || xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return false;
    }
    bool ok = false;
    if (s_verdict.n_tags && s_verdict.worst_kind != PV_KIND_UNKNOWN) {
        ok = pv_mark_known(&s_engine, s_verdict.worst_addr);
    }
    xSemaphoreGive(s_lock);
    if (ok) {
        ESP_LOGI(TAG, "marked the current tag as yours; it is now excluded");
    }
    return ok;
}

/* The same, for the tag a card on the glass is about - "this is mine",
 * pressed where the finding is explained rather than typed at a console. */
bool pharos_lens_vigil_mark_known_addr(const uint8_t addr[6])
{
    if (!addr || !s_lock || xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return false;
    }
    const bool ok = pv_mark_known(&s_engine, addr);
    xSemaphoreGive(s_lock);
    if (ok) {
        ESP_LOGI(TAG, "a tag was marked as yours from its card; it is now excluded");
    }
    return ok;
}

bool pharos_lens_vigil_report(char *buf, size_t cap, prt_redact_t redact, uint32_t salt)
{
    prt_t w;
    prt_init(&w, buf, cap, redact, salt);
    prt_obj_begin(&w, NULL);
    prt_str(&w, "tool", "pharos");
    prt_str(&w, "lens", "ble.vigil");
    prt_u32(&w, "uptime_ms", (uint32_t)(esp_timer_get_time() / 1000));
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        prt_str(&w, "band", pv_band_name(s_verdict.band));
        prt_u32(&w, "score", s_verdict.score);
        prt_u32(&w, "ceiling", s_verdict.ceiling);
        prt_u32(&w, "notes", s_verdict.notes);
        prt_u32(&w, "trackers_seen", s_verdict.n_tags);
        prt_u32(&w, "following", s_verdict.n_following);
        prt_u32(&w, "locales", s_verdict.n_locales);
        if (s_verdict.n_tags) {
            prt_mac(&w, "worst_addr", s_verdict.worst_addr);
            prt_str(&w, "worst_kind", pv_kind_name(s_verdict.worst_kind));
            prt_u32(&w, "worst_locales", s_verdict.worst_locales);
            prt_u32(&w, "worst_minutes", s_verdict.worst_minutes);
        }
        prt_str(&w, "advice", pv_band_advice(s_verdict.band));
        xSemaphoreGive(s_lock);
    }
    prt_obj_end(&w);
    return prt_finish(&w);
}

/* Aegis: a tracker travelling with you is surveillance of a person rather than
 * of a network, so it reports as RECON - somebody is gathering information. */
static bool k_vigil_stage(uint8_t *stage, uint8_t *score, uint8_t *ceiling)
{
    *stage = 0; /* PA_STAGE_RECON */
    *score = s_verdict.score;
    *ceiling = s_verdict.ceiling;
    return true;
}

static struct pharos_bus *vigil_ingest(void) { return &s_bus; }
static struct pharos_bus *vigil_ingest_ble(void) { return &s_ble_bus; }

/* ---- AM I BEING FOLLOWED? - THE GUIDED CHECK -------------------------
 *
 * The question this lens exists for, asked on purpose instead of waited on:
 * press CHECK ME, walk normally for three minutes, and at the end it says
 * whether any tracker moved with you. It uses only what Vigil already
 * measures - the step counter and the engine's own "following" judgement -
 * so the answer is the engine's, with the walk made deliberate.
 *
 * And it says what it cannot know: a walk too short to tell is reported as
 * that, and "nothing followed you" is "on this walk", because a longer walk
 * is a stronger test and a stalker's tag can stay still while you do. */
#define CHECK_MS (180u * 1000u)
#define CHECK_MIN_STEPS 100u

static const char *vigil_action(void)
{
    if (s_chk_until_us) return "STOP CHECK";
    return s_chk_result ? "CHECK AGAIN" : "CHECK ME";
}

static void vigil_select(void)
{
    if (s_chk_until_us) {
        s_chk_until_us = 0;
        s_chk_result = 0;
        ESP_LOGI(TAG, "follow check stopped");
        return;
    }
    s_chk_until_us = (uint64_t)esp_timer_get_time() + (uint64_t)CHECK_MS * 1000ull;
    s_chk_steps0 = pharos_sense_steps();
    s_chk_result = 0;
    s_chk_seen = 0;
    ESP_LOGI(TAG, "follow check started");
}

static void check_tick(void)
{
    const uint64_t now = (uint64_t)esp_timer_get_time();
    if (s_chk_until_us && now >= s_chk_until_us) {
        const uint32_t st = pharos_sense_steps();
        s_chk_steps = st > s_chk_steps0 ? st - s_chk_steps0 : 0u;
        s_chk_found = s_chk_seen;
        s_chk_result = (s_chk_steps < CHECK_MIN_STEPS) ? 3u : s_chk_found ? 2u : 1u;
        s_chk_until_us = 0;
        s_chk_show_until_us = now + 120ull * 1000000ull;
        ESP_LOGI(TAG, "follow check: %u steps, %u following -> %u",
                 (unsigned)s_chk_steps, (unsigned)s_chk_found, s_chk_result);
    }
    if (s_chk_result && now > s_chk_show_until_us) {
        s_chk_result = 0;
    }
}

/* Returns true when the check owns the face. */
static unsigned live_alert(const pv_verdict_t *v)
{
    return (v->band >= PV_BAND_FOLLOWING)  ? 3u
         : (v->band >= PV_BAND_PERSISTENT) ? 2u
         : (v->band >= PV_BAND_SEEN)       ? 1u
                                           : 0u;
}

static bool check_display(struct pharos_lens_display *o)
{
    const uint64_t now = (uint64_t)esp_timer_get_time();
    /* THE CHECK MAY NEVER HIDE A LIVE ALARM. Its face is the answer to a
     * question the user asked; the ring and the alarm are the answer to the
     * question they did not have to ask. While the live verdict says
     * FOLLOWING, the live face wins - and the alert below is never quieter
     * than the live one, so the radio hold and the alarm still fire. */
    const unsigned live = live_alert(&s_verdict);
    if (live >= 3u) {
        return false;
    }
    if (s_chk_until_us) {
        const uint64_t until = s_chk_until_us;
        const uint32_t left = (uint32_t)((until > now ? until - now : 0u) / 1000000ull);
        const uint32_t st = pharos_sense_steps();
        snprintf(o->big, sizeof(o->big), "%u:%02u", (unsigned)(left / 60u),
                 (unsigned)(left % 60u));
        snprintf(o->band, sizeof(o->band), "WALK WITH ME");
        /* The clock first: with the button in its row the face shows two
         * lines, and the countdown is what somebody walking glances for. */
        snprintf(o->advice, sizeof(o->advice),
                 "%u:%02u left, %u steps. Walk as you normally would; "
                 "I'm watching what moves with you.",
                 (unsigned)(left / 60u), (unsigned)(left % 60u),
                 (unsigned)(st > s_chk_steps0 ? st - s_chk_steps0 : 0u));
        o->has_score = false;
        o->has_alert = true;
        o->alert = (uint8_t)live;
        return true;
    }
    switch (s_chk_result) {
    case 1:
        snprintf(o->band, sizeof(o->band), "NOT FOLLOWED");
        snprintf(o->advice, sizeof(o->advice),
                 "Nothing moved with you over %u steps. A longer walk is a "
                 "stronger test.", (unsigned)s_chk_steps);
        o->has_alert = true;
        o->alert = 0;
        break;
    case 2:
        snprintf(o->band, sizeof(o->band), "FOLLOWED?");
        snprintf(o->advice, sizeof(o->advice),
                 "%u tracker%s moved with you. Check bags, pockets, coat and car.",
                 (unsigned)s_chk_found, s_chk_found == 1u ? "" : "s");
        o->has_alert = true;
        o->alert = 3;
        break;
    case 3:
        snprintf(o->band, sizeof(o->band), "TOO STILL");
        snprintf(o->advice, sizeof(o->advice),
                 "Only %u steps. Walk at least %u so I can tell what moves "
                 "with you.", (unsigned)s_chk_steps, CHECK_MIN_STEPS);
        o->has_alert = true;
        o->alert = 1;
        break;
    default:
        return false;
    }
    if (o->alert < live) {
        o->alert = (uint8_t)live;
    }
    o->big[0] = '\0';
    o->has_score = false;
    return true;
}

static bool k_vigil_display(struct pharos_lens_display *o)
{
    check_tick();
    if (check_display(o)) {
        o->has_history = pharos_pulse_fill(&s_pulse, (uint64_t)esp_timer_get_time(),
                                           o->history);
        return true;
    }
    pv_verdict_t v = s_verdict;
    snprintf(o->big, sizeof(o->big), "%u", v.score);
    snprintf(o->band, sizeof(o->band), "%s", pv_band_name(v.band));
    snprintf(o->detail, sizeof(o->detail),
             "%u tag%s  %u following  %u place%s",
             v.n_tags, pharos_plural((unsigned)v.n_tags),
             v.n_following,
             v.n_locales, pharos_plural((unsigned)v.n_locales));
    snprintf(o->advice, sizeof(o->advice), "%s", v.headline ? v.headline : "");
    o->score = v.score; o->ceiling = v.ceiling; o->has_score = true;

    /* TRACKERS NEARBY ARE ORDINARY. BEING FOLLOWED IS NOT.
     *
     * This lens' own advice says as much - "trackers nearby, which is ordinary
     * in a public place" - and then it handed the ring a score of 24 that got
     * read as a finding anyway. The distinction the engine actually draws is
     * between something being present and something MOVING WITH YOU, so that
     * is the distinction the ring gets. */
    o->has_alert = true;
    o->alert = (uint8_t)live_alert(&v);
    o->has_history = pharos_pulse_fill(&s_pulse, (uint64_t)esp_timer_get_time(), o->history);
    return true;
}

/* The tags themselves. A score saying "something is following you" that
 * cannot name WHICH device is a fright without a remedy; the address is what
 * lets somebody search a bag. */
static bool k_vigil_row(unsigned index, struct pharos_lens_row *out)
{
    /* Motion first: it is the thing that decides whether anything below it
     * can be called following. Showing the verdict without showing this would
     * leave somebody unable to tell a quiet room from a refused conclusion. */
    if (index == 0) {
        pm_verdict_t mv;
        pharos_sense_motion(&mv);
        snprintf(out->left, sizeof(out->left), "you are");
        if (!mv.present) {
            snprintf(out->right, sizeof(out->right), "unknown");
            out->tone = PHAROS_TONE_DIM;
        } else {
            snprintf(out->right, sizeof(out->right), "%.11s",
                     pm_state_name(mv.state));
            out->tone = (mv.state == PM_STILL) ? PHAROS_TONE_WARN
                                               : PHAROS_TONE_GOOD;
        }
        return true;
    }
    if (index == 1) {
        snprintf(out->left, sizeof(out->left), "steps, last 30 min"); /* the rolling baseline */
        const uint32_t now_steps = pharos_sense_steps();
        snprintf(out->right, sizeof(out->right), "%u",
                 (unsigned)(now_steps > s_step_mark ? now_steps - s_step_mark : 0u));
        out->tone = s_motion_gated ? PHAROS_TONE_WARN : PHAROS_TONE_DIM;
        return true;
    }
    if (index == 2 && s_motion_gated) {
        /* Say the refusal out loud. A capped verdict that does not explain
         * itself is indistinguishable from a broken one. */
        snprintf(out->left, sizeof(out->left), "held back: you have not");
        snprintf(out->right, sizeof(out->right), "moved");
        out->tone = PHAROS_TONE_WARN;
        return true;
    }
    index -= s_motion_gated ? 3u : 2u;
    pv_verdict_t v;
    if (!pharos_lens_vigil_snapshot(&v)) {
        return false;
    }
    /* Four summary rows, then EVERY DEVICE, named.
     *
     * The summary answers "should I care"; the list answers "what do I look
     * for". A verdict saying something is following you that cannot say which
     * device is a fright with no remedy - you cannot search a bag for a
     * score. */
    switch (index) {
    case 0:
        snprintf(out->left, sizeof(out->left), "trackers seen");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.n_tags);
        out->tone = PHAROS_TONE_NEUTRAL;
        return true;
    case 1:
        snprintf(out->left, sizeof(out->left), "following you");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.n_following);
        out->tone = v.n_following ? PHAROS_TONE_BAD : PHAROS_TONE_GOOD;
        return true;
    case 2:
        snprintf(out->left, sizeof(out->left), "places visited");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.n_locales);
        /* Following means nothing until you have MOVED, so the number that
         * makes the verdict meaningful sits next to it. */
        out->tone = (v.n_locales < 2) ? PHAROS_TONE_WARN : PHAROS_TONE_DIM;
        return true;
    case 3:
        /* Said out loud on the page, because a quiet screen here is the most
         * dangerous thing this device can show. See PV_BREDR_BLIND. */
        snprintf(out->left, sizeof(out->left), "classic BT");
        snprintf(out->right, sizeof(out->right), "deaf");
        out->tone = PHAROS_TONE_LIMIT;
        return true;
    default:
        break;
    }
    index -= 4u;

    /* Tags heard in more than one place that say their owner is beside
     * them. They are in the list with their places and are not counted
     * above as following; this is the line that says why. */
    if (v.n_owner_near) {
        if (index == 0) {
            snprintf(out->left, sizeof(out->left), "with their owner");
            snprintf(out->right, sizeof(out->right), "%u",
                     (unsigned)v.n_owner_near);
            out->tone = PHAROS_TONE_DIM;
            return true;
        }
        index--;
    }

    /* Worth knowing, and not a tracker: a Flipper or a bare serial bridge
     * heard in the last couple of minutes. A line each, while it is about;
     * they are not in the list below and are never counted or filed as
     * tags. */
    if (v.notes & PV_NOTE_FLIPPER) {
        if (index == 0) {
            snprintf(out->left, sizeof(out->left), "%s",
                     pv_kind_name(PV_KIND_FLIPPER));
            snprintf(out->right, sizeof(out->right), "in range");
            out->thing = true; /* a device, not a label and its value */
            out->tone = PHAROS_TONE_WARN;
            return true;
        }
        index--;
    }
    if (v.notes & PV_NOTE_SERIAL) {
        if (index == 0) {
            snprintf(out->left, sizeof(out->left), "%s",
                     pv_kind_name(PV_KIND_SERIAL));
            snprintf(out->right, sizeof(out->right), "in range");
            out->thing = true;
            out->tone = PHAROS_TONE_WARN;
            return true;
        }
        index--;
    }

    /* The devices themselves, worst first. */
    pv_tag_t t;
    uint32_t mins = 0;
    if (!pharos_lens_vigil_tag(index, &t, &mins)) {
        return false;
    }
    /* 16, not 13. pharos_lens_row.left holds 25 characters and the address
     * suffix costs 9, so sixteen were always available - the 13 was picked by
     * hand and cut "BLE serial bridge" and "Find My (separated)" for no
     * reason. The kinds that still do not fit at 16 were shortened instead,
     * because a tracker's name mangled on an anti-stalking screen can read as
     * a different device class entirely. */
    snprintf(out->left, sizeof(out->left), "%.16s %02x:%02x:%02x",
             pv_kind_name(t.kind), t.addr[3], t.addr[4], t.addr[5]);
    out->thing = true; /* read for which device it is */
    if (pv_tag_lapsed(&t, (uint64_t)esp_timer_get_time())) {
        /* Still listed, with nothing said about now: see PV_TAG_LAPSE_US. */
        snprintf(out->right, sizeof(out->right), "gone");
        out->tone = PHAROS_TONE_DIM;
    } else if (t.n_locales >= 2) {
        /* The one fact that turns a neighbour into a follower - unless the
         * tag says its owner is beside it, which is the operator's own keys
         * or a companion's. Its places are still shown; the colour is kept
         * for the tags that count. */
        snprintf(out->right, sizeof(out->right), "%up %um",
                 (unsigned)t.n_locales, (unsigned)mins);
        out->tone = pv_tag_is_follower(&t) ? PHAROS_TONE_BAD
                                           : PHAROS_TONE_NEUTRAL;
    } else {
        snprintf(out->right, sizeof(out->right), "%u min", (unsigned)mins);
        out->tone = PHAROS_TONE_NEUTRAL;
    }
    return true;
}


static const pharos_lens_t k_vigil = {
    .id = "ble.vigil",
    .purpose = "trackers following you",
    .name = "Vigil",
    .summary = "Is an item tracker travelling with you?",
    .glyph = "eye",
    .kind = PHAROS_LENS_OBSERVE,
    /* Both radios: BLE to hear the tags, Wi-Fi to know whether you moved. */
    .caps = PHAROS_CAP_BLE_SCAN | PHAROS_CAP_WIFI_RX | PHAROS_CAP_WIFI_CHAN |
            PHAROS_CAP_STORAGE_W,
    .budget_ma = 150,
    .on_mount = vigil_mount,
    .on_start = vigil_start,
    .on_stop = vigil_stop,
    .on_tick = vigil_tick,
    .on_event = vigil_event,
    /* Every Bluetooth advertisement (the tags) and every beacon (whether
     * you moved), whichever detector holds the radio. */
    .wants = PHAROS_WANT_BLE | PHAROS_WANT_BEACON,
    .on_arm = vigil_arm,
    .on_judge = vigil_judge,
    .on_notes = vigil_notes,
    .on_select = vigil_select,
    .action = vigil_action,
    .ingest = vigil_ingest,
    .ingest_aux = vigil_ingest_ble,
    .stage_report = k_vigil_stage,
    .display = k_vigil_display,
    .row = k_vigil_row,
    .row_head_left = "DEVICE",
    .row_head_right = "SEEN",
};

PHAROS_LENS_REGISTER(&k_vigil);

/* Pharos UI - ui_lens.inc
 *
 * ONE LENS AT A TIME: starting and stopping a detector, and the pump
 * that feeds every event to the detectors that want it.
 *
 * Part of pharos_ui.c, which includes this file: the UI runtime is one
 * translation unit split by topic, so every helper here is static and
 * shares the state in ui_state.inc. See ui/README.md for the map. */

bool pharos_ui_request_lens(const char *id)
{
    if (!id || !*id) {
        return false;
    }
    if (!pharos_lens_find(id)) {
        return false; /* answer the caller honestly, before queueing anything */
    }
    strncpy(s_req_lens, id, sizeof(s_req_lens) - 1);
    s_req_lens[sizeof(s_req_lens) - 1] = '\0';
    return true;
}

static void aegis_pump(const pharos_lens_t *active, uint32_t dt_ms)
{
    s_aegis_accum_ms += dt_ms;
    if (s_aegis_accum_ms < 1000u) {
        return;
    }
    s_aegis_accum_ms = 0;
    if (!active || !active->stage_report || !s_aegis_lock) {
        return;
    }
    uint8_t stage = 0, score = 0, ceiling = 0;
    if (!active->stage_report(&stage, &score, &ceiling)) {
        return;
    }
    if (xSemaphoreTake(s_aegis_lock, 0) != pdTRUE) {
        return;
    }
    pa_observe(&s_aegis, (pa_stage_t)stage, score, ceiling,
               (uint64_t)esp_timer_get_time());
    xSemaphoreGive(s_aegis_lock);
}

bool pharos_ui_aegis_snapshot(pa_verdict_t *out)
{
    if (!out || !s_aegis_lock) {
        return false;
    }
    if (xSemaphoreTake(s_aegis_lock, pdMS_TO_TICKS(5)) != pdTRUE) {
        return false;
    }
    pa_evaluate(&s_aegis, (uint64_t)esp_timer_get_time(), out);
    xSemaphoreGive(s_aegis_lock);
    return true;
}

void pharos_ui_aegis_ack(void)
{
    if (!s_aegis_lock || xSemaphoreTake(s_aegis_lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return;
    }
    pa_acknowledge(&s_aegis);
    xSemaphoreGive(s_aegis_lock);
    ESP_LOGI(TAG, "aegis: latch acknowledged; watch restarts clean");
}

/* Colour a lens by which team it serves, so the browser is readable at a
 * glance rather than uniformly cyan. */
static uint32_t lens_rgb(const pharos_lens_t *l)
{
    if (!l) return 0x1FB6C9;
    switch (l->kind) {
    case PHAROS_LENS_TRAIN:  return 0xE8A33F; /* amber: training      */
    case PHAROS_LENS_SYSTEM: return 0x7FA6B5; /* slate: housekeeping  */
    case PHAROS_LENS_ANALYSE:return 0xB07FE8; /* violet: analysis     */
    case PHAROS_LENS_OBSERVE:
    default:                 return 0x1FB6C9; /* cyan: listening      */
    }
}

__attribute__((unused)) static const char *lens_team(const pharos_lens_t *l)
{
    if (!l) return "";
    switch (l->kind) {
    case PHAROS_LENS_TRAIN:   return "train";
    case PHAROS_LENS_SYSTEM:  return "system";
    case PHAROS_LENS_ANALYSE: return "analyse";
    case PHAROS_LENS_OBSERVE:
    default:                  return "watch";
    }
}

/* Requests filed by other tasks (the console). Applied here, on the UI task,
 * so lens switching stays single-threaded - and so Wi-Fi initialisation never
 * runs on the REPL's small stack. */
static void request_apply(void)
{
    if (s_req_stop) {
        s_req_stop = false;
        lens_halt();
        s_view = VIEW_BROWSE;
        paint_browse();
        return;
    }
    if (s_req_lens[0] == '\0') {
        return;
    }
    char id[32];
    strncpy(id, s_req_lens, sizeof(id) - 1);
    id[sizeof(id) - 1] = '\0';
    s_req_lens[0] = '\0';

    if (lens_switch(id)) {
        /* CHOOSING A LENS BY HAND STOPS THE ROTATION.
         *
         * Same rule as tapping a dot on the ring, and for the same reason:
         * somebody who asked for Roster did not ask to be moved off it six
         * seconds later. The console path was missing it, which made `lens`
         * effectively unusable while the watchtower was running - the tower
         * simply took the radio back at the next turn, and every attempt to
         * inspect a lens over USB landed on whatever was next in the rota. */
        s_tower_on = false;
        s_tower_pending = NULL;
        /* AND ASKING FOR ONE IS SOMEBODY BEING HERE.
         *
         * A check left open for two minutes goes back to the ring, counted
         * from the last touch. The console never counted as a touch, so a
         * board that had sat for two minutes took `lens mic.whisper`, opened
         * the microphone and closed it again 123 ms later: the idle rule
         * ran on the next tick with a clock that was already over. */
        s_last_input_us = (uint64_t)esp_timer_get_time();
        s_view = VIEW_LIVE;
        s_stop = -1;             /* not a place: no borrowed caption  */
        s_browse_tools = false;
        for (unsigned i = 0; i < s_order_n; i++) {
            if (s_order[i] && strcmp(s_order[i]->id, id) == 0) {
                s_cursor = i;
                break;
            }
        }
        ESP_LOGI(TAG, "console started %s (rotation paused)", id);
    } else {
        ESP_LOGW(TAG, "console could not start %s", id);
    }
}

void pharos_ui_fan_stats(uint32_t *events, uint32_t *overheard, uint32_t *pass_us_max)
{
    if (events) *events = s_fan.events;
    if (overheard) *overheard = s_fan.overheard;
    if (pass_us_max) *pass_us_max = s_fan_pass_us_max;
}

unsigned pharos_ui_pump(void)
{
    /* Held for the whole drain: the lens, its ingest ring and the state
     * on_event writes into must all still belong to the same lens when we
     * finish. A short timeout keeps the analytics task responsive while a
     * switch is in progress rather than piling up behind it. */
    if (!s_lens_mtx || xSemaphoreTake(s_lens_mtx, pdMS_TO_TICKS(20)) != pdTRUE) {
        return 0;
    }
    unsigned n = 0;
    const uint64_t pass_t0 = (uint64_t)esp_timer_get_time();
    const pharos_lens_t *lens = pharos_lens_active();
    if (lens && lens->ingest && lens->on_event) {
        /* Both rings, on this core, under ONE budget - so a lens that listens
         * to two radios cannot starve the loop twice over. See ingest_aux. */
        /* The lens' own ring, its optional second one, and the radio's dwell
         * ring - which has its own producer (the hop task) and therefore its
         * own ring. See pharos_radio_dwell_bus(). */
        struct pharos_bus *buses[3] = {
            lens->ingest(),
            lens->ingest_aux ? lens->ingest_aux() : NULL,
            (struct pharos_bus *)pharos_radio_dwell_bus(),
        };
        for (unsigned b = 0; b < 3; b++) {
            if (!buses[b]) {
                continue;
            }
            pharos_event_t ev;
            /* Bounded per call so one very busy lens cannot starve the loop.
             * Each event goes to the lens holding the radio, as always, and
             * then to every armed watch that asked to overhear its class. */
            while (n < 256 && pharos_bus_pop((pharos_bus_t *)buses[b], &ev)) {
                pharos_fan_deliver(&ev, lens, &s_fan);
                n++;
            }
        }
    }
    /* The drill's frames, if one is playing: the same fan-out as a frame
     * off the air, to the lens holding the radio and to every listener. */
    /* The background Bluetooth observer's ring: for the detectors that asked
     * to overhear Bluetooth, and nobody else. No "active" lens here - a lens
     * scanning for itself has its own ring (drained above) and the observer
     * is silent while it does, so nothing is delivered twice. */
    {
        pharos_bus_t *bg = pharos_radio_ble_background_bus();
        pharos_event_t ev;
        while (bg && n < 256 && pharos_bus_pop(bg, &ev)) {
            pharos_fan_deliver(&ev, NULL, &s_fan);
            n++;
        }
    }
    /* The background Wi-Fi sweep's ring, the same way and for the same
     * reason: the lens on the glass has no receiver of its own (the
     * microphone lens, and the System, Aegis, Survey and Ring pages), and the
     * detectors that listen all the time were hearing nothing while it was
     * open. No "active" lens: it is every listener's, and nobody's own. The
     * dwell ring goes with it when the lens above did not drain it. */
    {
        pharos_bus_t *wbg = pharos_radio_wifi_background_bus();
        pharos_event_t ev;
        while (wbg && n < 256 && pharos_bus_pop(wbg, &ev)) {
            pharos_fan_deliver(&ev, NULL, &s_fan);
            n++;
        }
        if (!(lens && lens->ingest && lens->on_event)) {
            pharos_bus_t *dw = pharos_radio_dwell_bus();
            while (dw && n < 256 && pharos_bus_pop(dw, &ev)) {
                pharos_fan_deliver(&ev, NULL, &s_fan);
                n++;
            }
        }
    }
    if (s_drill_ready) {
        pharos_event_t ev;
        const pharos_lens_t *act = (lens && lens->on_event) ? lens : NULL;
        while (n < 256 && pharos_bus_pop(&s_drill_bus, &ev)) {
            pharos_fan_deliver(&ev, act, &s_fan);
            n++;
        }
    }
    /* JUDGE THE LISTENERS THAT ARE NOT HOLDING THE RADIO, four times a
     * second. They have been handed the frames; this is what turns that
     * into a verdict the ring can read while another lens is on the glass.
     * Here, on the task that feeds them, so an engine still has one writer. */
    {
        static uint64_t s_judged_us;
        if (pass_t0 - s_judged_us >= 250000ull) {
            s_judged_us = pass_t0;
            const pharos_lens_t *ls[PHAROS_LISTEN_MAX];
            const unsigned ln = pharos_lens_listeners(ls, PHAROS_LISTEN_MAX);
            for (unsigned i = 0; i < ln; i++) {
                if (ls[i] != lens && ls[i]->on_judge) {
                    ls[i]->on_judge(pass_t0);
                }
            }
        }
    }
    if (n) {
        const uint32_t us = (uint32_t)((uint64_t)esp_timer_get_time() - pass_t0);
        if (us > s_fan_pass_us_max) {
            s_fan_pass_us_max = us;
        }
    }
    xSemaphoreGive(s_lens_mtx);
    return n;
}

static bool lens_switch(const char *id)
{
    if (!s_lens_mtx) {
        return false;
    }
    xSemaphoreTake(s_lens_mtx, portMAX_DELAY);
    const bool ok = pharos_lens_activate(id);
    xSemaphoreGive(s_lens_mtx);
    if (ok && !s_tower_switching && s_tower_on) {
        s_tower_on = false;
        s_tower_pending = NULL;
        ESP_LOGI(TAG, "watchtower: paused - %s was chosen by hand", id);
    }
    return ok;
}

/* THE WI-FI RECEIVER IS NOT LEFT OFF UNDER A LENS THAT HAS NO USE FOR IT.
 *
 * Every pass of the UI loop, after whatever switch the pass made: if the
 * device is watching and no capture is running - the lens on the glass is
 * the microphone's or a page, or a lens's own retune failed and left the
 * receiver off - the radio's background sweep is asked for. A lens that
 * starts its own capture takes the receiver from it (pharos_radio_rx_start
 * stops whatever is running). Not watching at all (the ring paused and
 * nothing open) is a decision, and the sweep stops with it.
 *
 * On this task, under the lens lock, like every other start and stop. A
 * start that fails is tried again every two seconds and said once. */
static void radio_keep_listening(uint64_t now)
{
    static uint64_t s_tried_us;
    static bool s_said;
    if (!s_lens_mtx || !s_fence_ok) {
        return;
    }
    const bool watching = pharos_lens_active() != NULL || (s_tower_on && s_tower.n);
    if (!watching) {
        if (pharos_radio_wifi_background_on()) {
            xSemaphoreTake(s_lens_mtx, portMAX_DELAY);
            (void)pharos_radio_wifi_background(false);
            xSemaphoreGive(s_lens_mtx);
        }
        return;
    }
    if (pharos_radio_rx_running()) {
        s_said = false;
        return;
    }
    if (s_tried_us && now > s_tried_us && now - s_tried_us < 2000000ull) {
        return;
    }
    s_tried_us = now;
    xSemaphoreTake(s_lens_mtx, portMAX_DELAY);
    const bool ok = pharos_radio_wifi_background(true);
    xSemaphoreGive(s_lens_mtx);
    if (!ok && !s_said) {
        s_said = true;
        ESP_LOGW(TAG, "no lens holds the Wi-Fi receiver and the background "
                      "sweep would not start");
    }
}

/* Bench: say the receiver is off or silent without making it so, to
 * photograph the page. -1 is the truth. See `ears` on the console. */
static int s_ears_forced = -1;

void pharos_ui_ears_force(int ears)
{
    s_ears_forced = (ears >= 0 && ears <= (int)PAIR_EARS_OFF) ? ears : -1;
}

/* What the front page may say about the receiver itself. */
static pair_ears_t ears_now(uint32_t *unheard_ms)
{
    pharos_radio_health_t rh;
    pharos_radio_health(&rh);
    if (unheard_ms) {
        *unheard_ms = rh.unheard_ms;
    }
    if (s_ears_forced >= 0) {
        return (pair_ears_t)s_ears_forced;
    }
    return pair_ears(rh.on, rh.off_ms, rh.unheard_ms, rh.refused_run);
}

static void lens_halt(void)
{
    if (!s_lens_mtx) {
        return;
    }
    xSemaphoreTake(s_lens_mtx, portMAX_DELAY);
    pharos_lens_deactivate();
    xSemaphoreGive(s_lens_mtx);
}

static volatile bool s_bench_hang;

void pharos_ui_bench_hang(void)
{
    s_bench_hang = true;
}

static void analytics_task(void *arg)
{
    (void)arg;
    s_analytics_run = true;
    /* Watched: a pump that stops is every detector hearing nothing. */
    (void)esp_task_wdt_add(NULL);
    while (s_analytics_run) {
        (void)esp_task_wdt_reset();
        /* The least stack this task has ever had left: it now judges as
         * well as feeds, and the number belongs on the bench, not in a
         * guess. Read by `air`. */
        s_rx_stack_min = (uint32_t)uxTaskGetStackHighWaterMark(NULL);
        const unsigned n = pharos_ui_pump();
        /* Sleep a little longer when idle, stay hot under load. */
        vTaskDelay(pdMS_TO_TICKS(n ? 2 : 10));
    }
    (void)esp_task_wdt_delete(NULL);
    vTaskDelete(NULL);
}

/* Is a lens safe to auto-launch given the fence state? A lens that holds any
 * radio capability is gated behind a clean fence. */
static bool lens_launchable(const pharos_lens_t *l)
{
    if (s_fence_ok) {
        return true;
    }
    const pharos_caps_t radio =
        PHAROS_CAP_WIFI_RX | PHAROS_CAP_WIFI_CHAN | PHAROS_CAP_BLE_SCAN;
    return (l->caps & radio) == 0;
}

static void alarm_pump(const pharos_lens_t *active,
                       const struct pharos_lens_display *d)
{
    if (!active || !d || !d->has_score) {
        return;
    }
    /* The band the score falls in, using the same thresholds the face colours
     * by, so what is heard and what is seen can never disagree. */
    uint8_t band;
    if (d->score >= 75)      band = 4;
    else if (d->score >= 60) band = 3;
    else if (d->score >= 40) band = 2;
    else if (d->score >= 20) band = 1;
    else                     band = 0;

    if (strcmp(s_alarm_lens, active->id) != 0) {
        /* New lens: adopt its current band silently. */
        strncpy(s_alarm_lens, active->id, sizeof(s_alarm_lens) - 1);
        s_alarm_lens[sizeof(s_alarm_lens) - 1] = '\0';
        s_alarm_band = band;
        return;
    }
    if (band > s_alarm_band) {
        chime(pharos_audio_alert_for_band(band));
    } else if (band == 0 && s_alarm_band >= 2) {
        chime(PHAROS_ALERT_CLEAR);
    }
    s_alarm_band = band;
}

/* One accelerometer sample per UI tick - about 20 Hz, which is a dozen samples
 * per footfall at ordinary walking cadence. Cheap: one 6-byte I2C read. */
static void motion_pump(void)
{
    if (!s_motion.present) {
        return;
    }
    int32_t x = 0, y = 0, z = 0;
    if (pharos_bsp_imu_read(&x, &y, &z)) {
        pm_observe(&s_motion, x, y, z, (uint64_t)esp_timer_get_time());
    }
}

bool pharos_ui_motion(uint8_t *state, uint32_t *steps, uint32_t *still_for_s)
{
    pm_verdict_t v;
    pm_evaluate(&s_motion, (uint64_t)esp_timer_get_time(), &v);
    if (state)       *state = (uint8_t)v.state;
    if (steps)       *steps = v.steps;
    if (still_for_s) *still_for_s = v.still_for_s;
    return v.present;
}

bool pharos_ui_has_travelled(uint32_t since_steps)
{
    return pm_has_travelled(&s_motion, since_steps);
}

/* Pharos UI - ui_drill.inc
 *
 * THE DRILL: the device plays a recorded attack through its own
 * detectors, so every alert can be tested with no attack hardware.
 *
 * Part of pharos_ui.c, which includes this file: the UI runtime is one
 * translation unit split by topic, so every helper here is static and
 * shares the state in ui_state.inc. See ui/README.md for the map. */

/* A finding belongs to the drill if it was noted while frames were being
 * fed, or in the quarter-minute after (verdicts trail the frames). */
static bool drill_in_effect(uint64_t now)
{
    return s_drill_on || (s_drill_end_us && now - s_drill_end_us < 20000000ull);
}

bool pharos_ui_drill_start(unsigned scenario)
{
    if (scenario >= (unsigned)PR_SCENARIO_COUNT) {
        return false;
    }
    if (!s_drill_ready) {
        s_drill_ready = pharos_bus_init(&s_drill_bus, s_drill_slots, DRILL_RING);
        if (!s_drill_ready) {
            return false;
        }
    }
    const uint64_t now = (uint64_t)esp_timer_get_time();
    pr_config_t cfg = {
        .scenario = (pr_scenario_t)scenario,
        .seed = (uint32_t)now,
        .dwell_permil = 1000,
        .intensity = 750,
    };
    pr_range_init(&s_drill, &cfg);
    s_drill_have = pr_range_next(&s_drill, &s_drill_next);
    s_drill_v0_us = s_drill_have ? s_drill_next.t_us : 0;
    s_drill_t0_us = now;
    s_drill_fed = 0;
    s_drill_end_us = 0;
    s_drill_on = s_drill_have;
    ESP_LOGW(TAG, "DRILL: playing '%s' to myself - nothing here is the room",
             pr_scenario_name((pr_scenario_t)scenario));
    return s_drill_on;
}

/* Feed the frames that are due. Called every UI tick. */
static void drill_tick(uint64_t now)
{
    if (!s_drill_on) {
        return;
    }
    unsigned k = 0;
    while (s_drill_have && (s_drill_next.t_us - s_drill_v0_us) <= (now - s_drill_t0_us)) {
        /* The real clock, strictly increasing: the engines reason about
         * order and age, and a frame from a virtual clock years in the past
         * would simply be out of every window. */
        s_drill_next.t_us = now + k++;
        if (s_drill_next.type == PHAROS_EV_DOT11 && !s_drill_next.u.dot11.ap_channel &&
            s_drill_next.u.dot11.type == PHAROS_FT_MGMT &&
            (s_drill_next.u.dot11.subtype == PHAROS_ST_BEACON ||
             s_drill_next.u.dot11.subtype == PHAROS_ST_PROBE_RESP)) {
            s_drill_next.u.dot11.ap_channel = s_drill_next.u.dot11.channel;
        }
        /* The drill's networks are all called DRILL-NET, so the title on
         * the card says what this is even before the pill is read. Not the
         * two scenarios that are ABOUT names (the flood of invented ones,
         * the radio answering to any): renaming those would erase the very
         * thing being rehearsed. Their card carries the DRILL pill. */
        if ((unsigned)s_drill.cfg.scenario < PR_SCENARIO_LESSONS &&
            s_drill_next.type == PHAROS_EV_DOT11 &&
            s_drill_next.u.dot11.type == PHAROS_FT_MGMT &&
            (s_drill_next.u.dot11.subtype == PHAROS_ST_BEACON ||
             s_drill_next.u.dot11.subtype == PHAROS_ST_PROBE_RESP)) {
            memcpy(s_drill_next.u.dot11.ssid, "DRILL-NET", 9);
            s_drill_next.u.dot11.ssid_len = 9;
        }
        (void)pharos_bus_push(&s_drill_bus, &s_drill_next);
        s_drill_fed++;
        s_drill_have = pr_range_next(&s_drill, &s_drill_next);
        if (k >= 32u) {
            break; /* the rest next tick: never a burst the ring cannot hold */
        }
    }
    if (!s_drill_have) {
        s_drill_on = false;
        s_drill_end_us = now;
        ESP_LOGW(TAG, "DRILL: %u frames played; what is on the glass now is the drill's",
                 (unsigned)s_drill_fed);
    }
}

/* A stopped drill is cleared LATER, not at once. Its frames are still inside
 * the engines' windows for a quarter of a minute, so clearing straight away
 * only let the same verdict latch again - this time with the drill's mark
 * gone, as a real-looking alert (photographed on the first try). So a stop
 * ends the feeding, keeps everything marked, and wipes it once the windows
 * have drained. */
static void drill_pending_clear(uint64_t now)
{
    if (s_drill_clear_us && now >= s_drill_clear_us) {
        s_drill_clear_us = 0;
        drill_clear_now();
    }
}

/* Stop a drill and take what it left off the glass: its findings are
 * acknowledged and the latches it raised are cleared. */
void pharos_ui_drill_stop(void)
{
    const uint64_t now = (uint64_t)esp_timer_get_time();
    s_drill_on = false;
    s_drill_have = false;
    s_drill_end_us = now;               /* still in effect while windows drain */
    /* 25 s: past Watch's 15 s window and past the 20 s for which Twin
     * still counts a radio as here (PT_FRESH_US). */
    s_drill_clear_us = now + 25000000ull;
    ESP_LOGW(TAG, "DRILL: stopped; its findings clear in 18 s, once the engines' "
                  "windows have drained");
}

static void drill_clear_now(void)
{
    bool any = false;
    for (unsigned i = 0; i < s_sight.n && i < PSG_MAX; i++) {
        if (s_item_drill[i]) {
            s_sight.it[i].acked = true;
            s_item_drill[i] = false;
            any = true;
        }
    }
    if (any) {
        ptw_acknowledge(&s_tower);
        s_voice_resync = true; /* the keeper does not cheer its own drill */
    }
    /* A drill's card still on the glass goes with it. */
    if (s_view == VIEW_ALERT || s_view == VIEW_ITEM) {
        s_item = -1;
        s_view = VIEW_HOME;
    }
    ESP_LOGW(TAG, "DRILL: over%s", any ? "; its findings are cleared" : "");
    if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
        pharos_hud_toast("drill over");
        pharos_bsp_display_unlock();
    }
}

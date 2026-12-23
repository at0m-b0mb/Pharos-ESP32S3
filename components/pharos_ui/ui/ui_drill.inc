/* Pharos UI - ui_drill.inc
 *
 * THE DRILL: the device plays a recorded attack through its own
 * detectors, so every alert can be tested with no attack hardware.
 *
 * Part of pharos_ui.c, which includes this file: the UI runtime is one
 * translation unit split by topic, so every helper here is static and
 * shares the state in ui_state.inc. See ui/README.md for the map. */

/* HOW LONG A DRILL'S VERDICTS CAN OUTLIVE ITS LAST FRAME.
 *
 * Twenty seconds covers every Wi-Fi drill: Watch's window is 15 s and Twin
 * counts a radio as here for 20 (PT_FRESH_US).
 *
 * The Bluetooth drill needs longer, and by measurement rather than guess.
 * What Rival overhears between turns is counted in HEARD time - a second of
 * the background observer is a fifth of a second of evidence - so its
 * four-second window is twenty seconds of wall clock, its eight-second
 * hold is forty, and a finding outlives an empty window by another ten
 * (PRV_SUSTAIN_GRACE_US). Played 400 times through the engine with the
 * ring's own turns, the finding was still standing up to 39 s after the
 * last prompt. Sixty leaves room; anything shorter and a stopped drill's
 * finding is wiped while the verdict is still up, and comes straight back
 * without the drill's mark on it.
 *
 * The two handshake drills need the longest. Harvest keeps a forced cycle,
 * an unanswered PMKID request and a join nothing came of for two minutes
 * after it last saw one (PH_EVIDENCE_US), so that a slow attack is still
 * one attack. 130 s is that plus the ten the lens may take to notice;
 * test_range_hs_grab and test_range_pmkid hold the engine to it. */
static uint64_t drill_tail_us(void)
{
    switch (s_drill.cfg.scenario) {
    case PR_SCENARIO_HS_GRAB:
    case PR_SCENARIO_PMKID:
        return 130000000ull;
    case PR_SCENARIO_PAIR_SPAM:
        return 60000000ull;
    case PR_SCENARIO_TAMPER:
        /* Tamper says a count for a minute after its last frame
         * (PTM_FORGET_S); ten more for the lens to notice it has gone. */
        return 70000000ull;
    case PR_SCENARIO_BEACON_FLOOD:
        /* Mirage halves what it has counted every twelve seconds, and the
         * drill's seven hundred names take until 111 s after the last one
         * to fall out of SUSPICIOUS (the same on the board and replayed at
         * the desk). At the default twenty the wipe came first and the
         * remainder was noted again without the drill's mark. */
        return 120000000ull;
    default:
        return 20000000ull;
    }
}

/* Is every network the playing drill attacks called DRILL-NET? True for the
 * scenarios drill_tick renames and the two handshake ones the engine names
 * itself; false for the flood of invented names and the radio answering to
 * any, which are about names and keep theirs. Only then can an attack that
 * names some other network be known to be the room's (ph_drill_owns). */
static bool drill_names_its_nets(void)
{
    const unsigned sc = (unsigned)s_drill.cfg.scenario;
    return sc < PR_SCENARIO_LESSONS || sc == (unsigned)PR_SCENARIO_HS_GRAB ||
           sc == (unsigned)PR_SCENARIO_PMKID || sc == (unsigned)PR_SCENARIO_TAMPER;
}

/* A finding belongs to the drill if it was noted while frames were being
 * fed, or in the tail after (verdicts trail the frames). */
static bool drill_in_effect(uint64_t now)
{
    return s_drill_on || (s_drill_end_us && now - s_drill_end_us < drill_tail_us());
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
    s_drill_unheard = 0;
    s_drill_end_us = 0;
    /* A drill stopped a moment ago is still waiting for its findings to be
     * wiped (see drill_pending_clear). That wipe would land in the middle
     * of this one: it took this drill's card off the glass, and what the
     * engines still held then came back as a second alert. The earlier
     * drill's findings stay marked as a drill's and go when this one is
     * stopped - and no sooner than they would have gone. */
    if (s_drill_clear_us > s_drill_carry_us) {
        s_drill_carry_us = s_drill_clear_us;
    }
    s_drill_clear_us = 0;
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
    /* THE DRILL'S CLOCK STARTS ON ANOTHER TASK. `drill` is typed at the
     * console, which stamps the start with its own reading of the clock; the
     * tick that is already running here took its reading a moment earlier.
     * Subtracted unsigned, that moment was not "a little before the start"
     * but half a million years after it, and the whole script was due at
     * once: on the board a pairing-spam drill delivered its storm in the
     * first 170 ms, was "heard" before it had begun, and cost the real one a
     * wasted turn and a longer wait. Before the start, nothing is due. */
    if (now < s_drill_t0_us) {
        return;
    }
    unsigned k = 0;
    unsigned passed = 0; /* sent but not heard: they cost time too */
    while (s_drill_have && (s_drill_next.t_us - s_drill_v0_us) <= (now - s_drill_t0_us)) {
        /* The real clock, strictly increasing: the engines reason about
         * order and age, and a frame from a virtual clock years in the past
         * would simply be out of every window. */
        /* A BLUETOOTH DRILL IS HEARD THROUGH THE SCAN THAT IS REALLY RUNNING.
         *
         * The scenario produces every advertisement that was "sent". Fed
         * whole, a pairing-spam drill would reach Rival as if it had the
         * radio to itself, and the drill would prove nothing about the case
         * it exists for: prompts overheard through a tenth of the air while
         * another watch holds the radio. So each advertisement is kept only
         * if the scan running at this moment - a lens's own, the background
         * observer's, or none - would have been open when it was sent. When
         * Rival takes its turn the window widens and so does the drill,
         * which is exactly what happens in a room. */
        if (s_drill_next.type == PHAROS_EV_BLE_ADV) {
            uint16_t w = 0, i = 0;
            pharos_radio_ble_scan_now(&w, &i);
            const uint64_t sent = s_drill_t0_us + (s_drill_next.t_us - s_drill_v0_us);
            if (!pr_scan_hears(sent, w, i)) {
                s_drill_unheard++;
                s_drill_have = pr_range_next(&s_drill, &s_drill_next);
                if (++passed >= 256u) {
                    break; /* a tick is a tick: the rest of them next time */
                }
                continue;
            }
        }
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
        /* A DRILL THAT PLAYS TO ITS END IS CLEARED LIKE ONE THAT WAS STOPPED.
         *
         * Only `drill stop` used to schedule the wipe. A drill left to finish
         * kept its findings for good, and the first time an engine noted one
         * again after the tail it lost the drill's mark: on the board, nine
         * drills played in order left "ATTACK, handshakes being taken" and
         * five more in WHAT I FOUND half an hour later, counted on the front
         * page as "6 attacks", with nothing to say they were rehearsals
         * (photographed 2026-12-04). A stop typed then cleared nothing,
         * because nothing was still marked. */
        s_drill_clear_us = now + drill_tail_us() + 5000000ull;
        if (s_drill_carry_us > s_drill_clear_us) {
            s_drill_clear_us = s_drill_carry_us; /* an earlier drill needs longer */
        }
        s_drill_carry_us = 0;
        ESP_LOGW(TAG, "DRILL: %u frames played; what is on the glass now is the drill's",
                 (unsigned)s_drill_fed);
        if (s_drill_unheard) {
            ESP_LOGW(TAG, "DRILL: %u more were sent while no Bluetooth scan was open, "
                          "and went unheard as they would in a room",
                     (unsigned)s_drill_unheard);
        }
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
    /* Five seconds past the tail (see drill_tail_us): 25 s for most Wi-Fi
     * drills, 65 s for the Bluetooth one, 125 s for the fake-network flood,
     * 135 s for the two handshake ones. */
    s_drill_clear_us = now + drill_tail_us() + 5000000ull;
    if (s_drill_carry_us > s_drill_clear_us) {
        s_drill_clear_us = s_drill_carry_us; /* an earlier drill needs longer */
    }
    s_drill_carry_us = 0;
    ESP_LOGW(TAG, "DRILL: stopped; its findings clear in %u s, once the engines' "
                  "windows have drained",
             (unsigned)((s_drill_clear_us - now) / 1000000ull));
}

static void drill_clear_now(void)
{
    bool any = false;
    for (unsigned i = 0; i < s_sight.n && i < PSG_MAX; i++) {
        if (s_item_drill[i]) {
            /* Only the check that raised it is acknowledged on the ring. It
             * used to be every check, and a real finding latched on another
             * one during the drill lost its mark with the rehearsal's. */
            if (s_item_src[i]) {
                ptw_acknowledge_one(&s_tower, s_item_src[i]);
            }
            /* OFF THE LISTS, NOT ONLY OFF THE FRONT PAGE. Acknowledging
             * them left a rehearsal's attack in WHAT I FOUND with the
             * drill's mark gone: "POSSIBLE ATTACK, fake networks flooding,
             * 1m ago", counted in the front page's tally, a minute after
             * the drill that made it (photographed 2026-12-04). */
            psg_retire(&s_sight, (int)i);
            s_item_drill[i] = false;
            any = true;
        }
    }
    /* A drill's card still on the glass goes with it - and so does the page
     * behind the card, which was left up: a swipe back from it opened the
     * card of a finding that had just been wiped, with the drill's mark gone
     * (photographed 2026-12-22). */
    if (s_view == VIEW_ALERT || s_view == VIEW_ITEM || s_view == VIEW_TECH) {
        s_item = -1;
        s_view = VIEW_HOME;
    }
    ESP_LOGW(TAG, "DRILL: over%s", any ? "; its findings are cleared" : "");
    if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
        pharos_hud_toast("drill over");
        pharos_bsp_display_unlock();
    }
}

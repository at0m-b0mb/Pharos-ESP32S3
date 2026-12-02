/* Pharos UI - ui_screen.inc
 *
 * SOUND AND SCREEN: the chimes, the keeper's voice, dimming and waking.
 *
 * Part of pharos_ui.c, which includes this file: the UI runtime is one
 * translation unit split by topic, so every helper here is static and
 * shares the state in ui_state.inc. See ui/README.md for the map. */

static bool quiet_now(void)
{
    return s_quiet_until_us && (uint64_t)esp_timer_get_time() < s_quiet_until_us;
}

/* Every chime goes through here, so quiet mode cannot be missed by one. */
static void chime(pharos_alert_t a)
{
    if (!quiet_now()) {
        pharos_audio_alert(a);
    }
}

static bool voice(pharos_voice_t v)
{
    const uint64_t now = (uint64_t)esp_timer_get_time();
    if (!pharos_theme_voice() || quiet_now()) {
        return true;
    }
    const bool exempt = (v == PHAROS_VOICE_HELLO || v == PHAROS_VOICE_FOUND);
    if (!exempt && now - s_voice_last_us < 20000000ull) {
        return false;
    }
    if (v != PHAROS_VOICE_HELLO) {
        s_voice_last_us = now;
    }
    pharos_audio_voice(v);
    return true;
}

static void screen_set(uint8_t level)
{
    if (level != s_screen) {
        ESP_LOGI("ui", "screen: %s", level == 0 ? "on" : level == 1 ? "dim" : "dark");
    }
    s_screen = level;
    const unsigned pct = pharos_theme_brightness();
    const unsigned full = (pct * 255u) / 100u;
    pharos_bsp_brightness((uint8_t)(level == 0 ? full : level == 1 ? full / 5u : 0u));
}

/* `by_touch` is true when a finger (or the button, or the console) woke
 * the panel, false when an alert did. The hello answers a person: an alarm
 * that woke the screen itself already spoke, and "ALARM, then a cheerful
 * hello" was what a shelf device said about an attack (found in review). */
static void screen_wake(bool by_touch)
{
    s_last_input_us = (uint64_t)esp_timer_get_time();
    if (s_screen != 0) {
        const bool was_dark = (s_screen == 2);
        screen_set(0);
        /* The hello is for waking a sleeping, untroubled device: not for
         * brightening a dimmed one mid-use, and never over an attack or a
         * tracker nobody has answered yet. */
        const bool troubled = psg_unacked(&s_sight, PCAT_ATTACK, PH_FILTER_DEFAULT) ||
                              psg_unacked(&s_sight, PCAT_TRACKER, PH_FILTER_DEFAULT);
        if (by_touch && was_dark && !troubled) {
            s_hello_until_us = s_last_input_us + 2500000ull;
            voice(PHAROS_VOICE_HELLO);
        }
        if (was_dark && s_dark_since_us && away_count(s_dark_since_us) &&
            s_view != VIEW_ALERT && s_view != VIEW_GUIDE) {
            s_away_from_us = s_dark_since_us;
            /* Never back to itself: waking onto an untouched away card made
             * every way out of it lead straight back in. */
            if (s_view != VIEW_AWAY) {
                s_away_back = s_view;
            }
            s_view = VIEW_AWAY;
        }
    }
}

static void batt_mode_save(void)
{
    nvs_handle_t h;
    if (nvs_open("pharos", NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_u8(h, "batt_mode", (uint8_t)s_batt_mode);
    nvs_commit(h);
    nvs_close(h);
}

static void batt_mode_load(void)
{
    nvs_handle_t h;
    if (nvs_open("pharos", NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    uint8_t v = 0;
    if (nvs_get_u8(h, "batt_mode", &v) == ESP_OK && v < PHAROS_BATT_MODE_N) {
        s_batt_mode = (pharos_batt_mode_t)v;
    }
    nvs_close(h);
}

void pharos_ui_batt_mode_next(void)
{
    s_batt_mode = (pharos_batt_mode_t)((s_batt_mode + 1u) % PHAROS_BATT_MODE_N);
    pharos_hud_battery_mode(s_batt_mode);
    batt_mode_save();
    ESP_LOGI(TAG, "battery on screen: %u", (unsigned)s_batt_mode);
}

static void batt_apply(void)
{
    /* Every paint passes through here under the lock, so the row's dots are
     * kept true here too, whatever page is being drawn. */
    pharos_hud_pager(pager_at());
    if (s_batt_ok) {
        pharos_hud_battery(s_batt.soc_pct, s_batt.charging, s_batt.present,
                           s_batt.soc_approx, s_batt.external);
    }
}

/* Apply a theme change wherever the paint loop next happens to be.
 *
 * The lens that changes the theme runs on this task but must not reach into
 * the HUD - a settings screen knowing how to rebuild the face is the kind of
 * coupling that means the NEXT settings screen has to know it too. So the
 * lens moves a number, and the one place that owns the face notices. */
static void theme_sync(void)
{
    /* The keeper is part of the look too: switching it rebuilds the face
     * the same way a theme does, so every cached image goes. */
    static unsigned seen = (unsigned)-1;
    const unsigned now = pharos_theme_index() | (pharos_theme_keeper() << 8);
    if (seen == now) {
        return;
    }
    const bool first = (seen == (unsigned)-1);
    seen = now;
    if (!first) {
        /* The browse card is painted on view entry rather than per frame, and
         * a theme can only be changed from a lens' detail page, so by the time
         * anyone gets back to BROWSE it has been repainted anyway. */
        pharos_hud_rebuild();
        /* And nothing the teardown raised is a real intent. Tearing the face
         * down and building it again is not a thing a finger did. */
        s_nav_pending = -1;
        s_row_pending = -1;
    }
}

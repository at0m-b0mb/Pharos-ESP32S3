/* Pharos UI - ui_guide.inc
 *
 * THE FIRST-RUN TOUR.
 *
 * Part of pharos_ui.c, which includes this file: the UI runtime is one
 * translation unit split by topic, so every helper here is static and
 * shares the state in ui_state.inc. See ui/README.md for the map. */

static void paint_guide(void)
{
    if (!pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
        s_paint_misses++;
        return;
    }
    s_paints++;
    pharos_hud_create();
    theme_sync();
    batt_apply();
    {
        /* A copy, so the narrating keeper can be animated without the table
         * ceasing to be const. */
        struct pharos_hud_guide g = k_guide[s_guide_step < GUIDE_STEPS ? s_guide_step : 0];
        g.mood = (uint8_t)ph_mood_frame((ph_mood_t)g.mood,
                                        (uint32_t)(esp_timer_get_time() / 1000));
        pharos_hud_guide(&g);
    }
    pharos_bsp_display_unlock();
}

/* Remembered so it appears once and never nags. Replayable forever with the
 * `guide` command, which is also what somebody handing the device to a
 * colleague wants. */
static bool guide_seen(void)
{
    nvs_handle_t h;
    if (nvs_open("pharos", NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    uint8_t v = 0;
    const bool ok = (nvs_get_u8(h, "guide_seen", &v) == ESP_OK) && v;
    nvs_close(h);
    return ok;
}

static void guide_mark_seen(void)
{
    nvs_handle_t h;
    if (nvs_open("pharos", NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_u8(h, "guide_seen", 1);
    nvs_commit(h);
    nvs_close(h);
}

void pharos_ui_guide_start(void)
{
    s_guide_step = 0;
    s_view = VIEW_GUIDE;
}

/* Left/right walk it, the centre finishes it. Returns true when the guide
 * consumed the press, which keeps every other view's handling untouched. */
static bool guide_nav(pharos_nav_t what)
{
    if (s_view != VIEW_GUIDE) {
        return false;
    }
    switch (what) {
    case PHAROS_NAV_NEXT:
        if (s_guide_step + 1u < GUIDE_STEPS) {
            s_guide_step++;
        } else {
            guide_mark_seen();
            go_home();
        }
        return true;
    case PHAROS_NAV_PREV:
        if (s_guide_step) {
            s_guide_step--;
        }
        return true;
    case PHAROS_NAV_SELECT:
    case PHAROS_NAV_HOME:
    case PHAROS_NAV_DETAIL:
    default:
        /* Anything else leaves. Somebody who already knows the device should
         * not have to walk nine screens to get out of the tutorial. */
        guide_mark_seen();
        go_home();
        return true;
    }
}

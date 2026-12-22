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
        const unsigned at = s_guide_step < GUIDE_STEPS ? s_guide_step : 0u;
        const ph_tour_step_t *t = ph_tour_step(at);
        const struct pharos_hud_guide g = {
            .step = at, .total = GUIDE_STEPS,
            .title = t->title, .line1 = t->line1, .line2 = t->line2,
            .hint = t->hint, .teaches = (uint8_t)t->teaches,
            .anim = (pharos_guide_anim_t)k_guide[at].anim,
            .mood = (uint8_t)ph_mood_frame((ph_mood_t)k_guide[at].mood,
                                           (uint32_t)(esp_timer_get_time() / 1000)),
        };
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

/* Each step is finished by the gesture it teaches; the edges (and the BOOT
 * button) go on and back. Handed the gesture before a swipe is folded into
 * an edge tap, because here the two are different answers. Returns true when
 * the guide consumed it, which keeps every other view's handling untouched. */
static bool guide_nav(pharos_nav_t what)
{
    if (s_view != VIEW_GUIDE) {
        return false;
    }
    ph_tour_do_t did = PH_TOUR_OTHER;
    switch (what) {
    case PHAROS_NAV_NEXT:       did = PH_TOUR_ON; break;
    case PHAROS_NAV_PREV:       did = PH_TOUR_BACK; break;
    case PHAROS_NAV_SWIPE_NEXT:
    case PHAROS_NAV_SWIPE_PREV: did = PH_TOUR_SIDE; break;
    case PHAROS_NAV_SELECT:
    case PHAROS_NAV_DETAIL:     did = PH_TOUR_TAP; break;
    case PHAROS_NAV_HOME:       did = PH_TOUR_HOLD; break;
    case PHAROS_NAV_PULL_DOWN:  did = PH_TOUR_PULL; break;
    default: break;
    }
    const unsigned at = s_guide_step < GUIDE_STEPS ? s_guide_step : 0u;
    s_guide_step = ph_tour_next(at, GUIDE_STEPS,
                                ph_tour_step(at)->teaches, did,
                                what == PHAROS_NAV_SWIPE_NEXT);
    if (s_guide_step >= GUIDE_STEPS) {
        s_guide_step = 0;
        guide_mark_seen();
        go_home();
    }
    return true;
}

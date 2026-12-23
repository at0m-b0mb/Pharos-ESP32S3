/* Pharos HUD - hud_touch.inc
 *
 * THE FINGER: the invisible zones, what a tap, swipe and hold raise, the
 * lit row under a finger, and the comets that climb while a hold counts.
 *
 * Part of pharos_hud.c, which includes this file: the face is one
 * translation unit split by topic, so every helper here is static and
 * shares the widgets in hud_state.inc. See hud/README.md for the map. */

/* ---- touch ------------------------------------------------------------ */

static void log_touch(const char *what, unsigned tag)
{
    ESP_LOGI(TAG, "touch: %s %u", what, tag);
}

/* PRESS AND HOLD IS THE WAY OUT, AND UNTIL NOW IT DID NOT EXIST.
 *
 * Only LV_EVENT_CLICKED was ever registered, so PHAROS_NAV_HOME could not be
 * raised by touch at all - it was reachable only from the console. That left
 * no way off a page with the finger, and the two that toggle (the bottom
 * strip swaps LIVE and DETAIL) oscillated forever instead of escaping. A user
 * who opened the ring's settings was simply trapped there.
 *
 * Worse, the guide taught this gesture. Step five said "press and hold to
 * stop and step back out" - a tutorial teaching a control that was never
 * implemented, which is how somebody ends up certain the hardware is broken.
 *
 * LVGL still delivers CLICKED on release after a long press, so the hold sets
 * a flag that the next click consumes; otherwise one gesture would fire two
 * actions - leave the page, then immediately act on whatever it landed on. */
static bool s_long_fired;

/* THE HOLD COUNTS WHERE IT CAN BE SEEN. See ph_hold_head() in pharos_halo.h.
 * Drawn only where a hold does something: not on home, which is already
 * home, and in the tour only on the steps that answer one. */
static lv_obj_t *s_hold; /* one pane over the glass, drawn on by hand */
static bool s_g_hold; /* the tour's step on the glass answers a hold */

static bool hold_means_something(void)
{
    switch (s_current) {
    case PAGE_HOME:
    case PAGE_SPLASH:
    case PAGE_BARS:
        return false;
    case PAGE_GUIDE:
        return s_g_hold;
    default:
        return true;
    }
}

#define HUD_LONG_PRESS_MS 800
static int32_t s_hold_v; /* where the glass is; see ph_hold_head() */
static volatile uint32_t s_hold_since; /* tick it was first drawn at; 0, not */

/* WHILE THE COMETS CLIMB, THE PAGE STANDS STILL. A page repainting under
 * them - the keeper's next frame unpacked, a line of text - took the glass
 * for 70 ms at a time, and that is the stall the eye finds. It is asked by
 * the clock and never for longer than a hold can last, so nothing that goes
 * wrong here can leave a page that has stopped. */
bool pharos_hud_holding(void)
{
    const uint32_t since = s_hold_since;
    return since != 0u && lv_tick_elaps(since) < HUD_LONG_PRESS_MS;
}

static void hold_disc(lv_layer_t *layer, unsigned side, ph_hold_dot_t d)
{
    if (!d.px || !d.opa) return;
    const pr_point_t at = pr_polar(PH_HOLD_R, ph_hold_bearing(side, d.up));
    const int32_t r = d.px / 2;
    const lv_area_t a = { at.x - r, at.y - r, at.x + r - 1, at.y + r - 1 };
    const lv_area_t *c = &layer->_clip_area;
    if (a.x2 < c->x1 || a.x1 > c->x2 || a.y2 < c->y1 || a.y1 > c->y2) return;
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_color = lv_color_mix(lv_color_white(), lv_color_hex(C_ACCENT), d.white);
    dsc.bg_opa = d.opa;
    lv_draw_rect(layer, &dsc, &a);
}

static void hold_paint(lv_event_t *e)
{
    if (s_hold_v <= 0) return;
    lv_layer_t *layer = lv_event_get_layer(e);
    for (unsigned side = 0; side < 2; side++) {
        for (unsigned k = 0; k < PH_HOLD_SIDE; k++) {
            hold_disc(layer, side, ph_hold_rest(k, (int)s_hold_v));
        }
        ph_hold_dot_t halo = ph_hold_bead(0, (int)s_hold_v);
        halo.px = PH_HOLD_HALO_PX;
        halo.opa = (uint8_t)(halo.opa / 3u);
        halo.white = 0;
        hold_disc(layer, side, halo);
        for (unsigned j = PH_HOLD_BEADS; j-- > 0;) { /* the head on top */
            hold_disc(layer, side, ph_hold_bead(j, (int)s_hold_v));
        }
    }
}

/* Repaint the rim between two heights, in short stretches: the box round a
 * long one is mostly page. */
static void hold_dirty(float lo, float hi)
{
    const float step = 12.0f;
    const int32_t m = PH_HOLD_HALO_PX / 2 + 2;
    if (lo < 0.0f) lo = 0.0f;
    if (hi > PH_HOLD_SPAN_DEG) hi = PH_HOLD_SPAN_DEG;
    for (unsigned side = 0; side < 2; side++) {
        for (float a = lo; a <= hi; a += step) {
            const float b = (a + step < hi) ? a + step : hi;
            const pr_point_t p = pr_polar(PH_HOLD_R, ph_hold_bearing(side, a));
            const pr_point_t q = pr_polar(PH_HOLD_R, ph_hold_bearing(side, b));
            const lv_area_t box = { LV_MIN(p.x, q.x) - m, LV_MIN(p.y, q.y) - m,
                                    LV_MAX(p.x, q.x) + m, LV_MAX(p.y, q.y) + m };
            lv_obj_invalidate_area(s_hold, &box);
        }
    }
}

static void hold_draw_cb(void *o, int32_t v)
{
    (void)o;
    if (!s_hold) return;
    if (v > 0 && !hold_means_something()) v = 0; /* the page went home under it */
    if (v == s_hold_v) return;
    /* How evenly it was drawn, said once it is there: the only way to know
     * whether it is smooth without somebody's eye on the glass. */
    static uint32_t s_n, s_worst, s_t, s_t0;
    const uint32_t t = lv_tick_get();
    if (s_hold_v <= 0) {
        s_n = 0; s_worst = 0; s_t0 = t;
        if (s_toast) show(s_toast, false); /* it sits where the comets start */
    } else if (t - s_t > s_worst) {
        s_worst = t - s_t;
    }
    s_n++;
    s_t = t;
    if (v == PH_HOLD_FULL) {
        ESP_LOGI(TAG, "hold: %u frames in %u ms, longest %u ms", (unsigned)s_n,
                 (unsigned)(t - s_t0), (unsigned)s_worst);
    }
    if (v > 0 && s_hold_v <= 0) s_hold_since = t;
    if (v <= 0) s_hold_since = 0;
    const float was = ph_hold_head((int)s_hold_v), now = ph_hold_head((int)v);
    s_hold_v = v;
    if (v <= 0) hold_dirty(0.0f, was);
    else        hold_dirty(LV_MIN(was, now) - PH_HOLD_TAIL_DEG, LV_MAX(was, now));
}

static void hold_play(int32_t to, uint32_t delay, uint32_t ms, lv_anim_path_cb_t path)
{
    lv_anim_delete(s_hold, hold_draw_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_hold);
    lv_anim_set_exec_cb(&a, hold_draw_cb);
    lv_anim_set_values(&a, s_hold_v, to);
    lv_anim_set_delay(&a, delay);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, path);
    lv_anim_start(&a);
}

/* Let go before the end: they fall back the way they came. */
static void hold_cancel(void)
{
    if (!s_hold) return;
    if (s_hold_v <= 0) {
        lv_anim_delete(s_hold, hold_draw_cb); /* it had not begun */
        return;
    }
    hold_play(0, 0, 80u + (uint32_t)s_hold_v * PH_HOLD_BACK_MS / PH_HOLD_FULL,
              lv_anim_path_ease_in);
}

/* The hold fired: the page is about to change, and the ring goes with it. */
static void hold_finish(void)
{
    if (!s_hold) return;
    lv_anim_delete(s_hold, hold_draw_cb);
    hold_draw_cb(NULL, 0);
}

/* The pressed look, for whichever control the finger is actually on. Only
 * the START pill has a drawn body to light; everywhere else the zone is
 * invisible and there is nothing to show, which is correct - a quadrant of
 * the screen is not a button and must not flash like one. */
/* A ROW ANSWERS THE FINGER BEFORE IT ANSWERS THE TAP.
 *
 * The rows are the one place on this glass where the thing under the finger
 * IS a drawn object, and they said nothing until the page behind them had
 * been built and shown - a tenth of a second on a quick page, most of a
 * second when the tap starts a detector. A row that lights the instant it is
 * touched is what tells the hand it found the row.
 *
 * The lit colour is the card's own, lifted towards white, so a tinted
 * finding stays the colour of its verdict. It is worn as the card's PRESSED
 * state rather than written over its colour: the page repaints twenty times
 * a second and would put the old colour straight back (see set_bg). */
#define HUD_PRESS_LIFT 44 /* of 255 towards white */

static lv_obj_t *row_card(const lv_obj_t *zone)
{
    for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) {
        if (zone != s_zone_row[i]) continue;
        /* A row the press leaves where it is has no card to light. */
        if (s_current == PAGE_STORY && !s_st_still[i]) return s_st_card[i];
        return NULL;
    }
    return NULL;
}

static void row_press(lv_obj_t *card, bool on)
{
    if (!card) return;
    if (!on) {
        if (lv_obj_has_state(card, LV_STATE_PRESSED)) {
            lv_obj_remove_state(card, LV_STATE_PRESSED);
        }
        return;
    }
    if (lv_obj_has_flag(card, LV_OBJ_FLAG_HIDDEN) ||
        lv_obj_has_state(card, LV_STATE_PRESSED)) {
        return;
    }
    const lv_color_t base = lv_obj_get_style_bg_color(card, LV_PART_MAIN);
    lv_obj_set_style_bg_color(card,
                              lv_color_mix(lv_color_white(), base, HUD_PRESS_LIFT),
                              LV_STATE_PRESSED);
    lv_obj_add_state(card, LV_STATE_PRESSED);
}

/* Every row, not only the one the press began on: the page may have changed
 * under the finger, and no card may be left lit. */
static void rows_unpress(void)
{
    for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) {
        row_press(s_st_card[i], false);
    }
}

static void press_event(lv_event_t *e)
{
    /* A hold whose release never came (the finger was swiped away, or the
     * page changed under it) must not eat this press. */
    s_long_fired = false;
    hold_begin();
    if (s_b_go && !lv_obj_has_flag(s_b_go, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_set_style_bg_opa(s_b_go, 180, 0);
    }
    /* A TILE DOES NOT LIGHT UNDER THE FINGER. A ROW DOES.
     *
     * A row that is touched opens a page, and that page is drawn in the
     * dark: the lit row is the only thing redrawn while the light is on. A
     * tile stays where it is. Lighting it meant three redraws of the same
     * 182 x 114 in a tenth of a second - lit, unlit, then the new setting -
     * and this panel is written a strip at a time with nothing to hold a
     * strip back until the scan has passed: each redraw is on the glass for
     * a frame or two as old and new strips with a line between them. Three
     * of those in a row is what the owner saw as glitch lines across the
     * tile on every tap (2026-12-04; the drawing itself, captured from the
     * device, was clean). The setting changing under the finger is the
     * tile's answer, and since a touch is acted on at once it is there in
     * about 25 ms: one redraw, not three. */
    if (s_current == PAGE_STORY && s_st_shape == STORY_TILES) return;
    row_press(row_card(lv_event_get_target_obj(e)), true);
}

static void release_event(lv_event_t *e)
{
    (void)e;
    hold_cancel();
    if (s_b_go) {
        lv_obj_set_style_bg_opa(s_b_go, LV_OPA_COVER, 0);
    }
    rows_unpress();
}

static void long_event(lv_event_t *e)
{
    (void)e;
    s_long_fired = true;
    hold_finish();
    log_touch("hold", (unsigned)PHAROS_NAV_HOME);
    if (s_nav_cb) s_nav_cb(PHAROS_NAV_HOME);
}

/* THE RING'S TOP DOTS WERE UNTOUCHABLE.
 *
 * The zones cover the sides to 150 px from the centre, the middle and the
 * bottom strip - and the dots at the top of the ring sit at r=178, above all
 * of them, so a finger on a red dot up there pressed the screen itself, which
 * nobody was listening to. The screen now listens too, for the dot test
 * only. */
#define HUD_NAV_DOTS_ONLY 0xFFu

static void nav_event(lv_event_t *e)
{
    if (s_long_fired) { s_long_fired = false; return; }
    const unsigned which = (unsigned)(uintptr_t)lv_event_get_user_data(e);
    log_touch("nav", which);
    if (!s_nav_cb) return;

    /* On HOME a press near a dot means that watch, not "next". The hit test
     * lives here because the ring's geometry is the HUD's; asking the UI
     * layer to reach into LVGL for a touch point would put the coordinate
     * system in two places and they would drift. */
    if (s_current == PAGE_HOME && s_home_cb) {
        lv_indev_t *indev = lv_indev_active();
        if (indev) {
            lv_point_t p;
            lv_indev_get_point(indev, &p);
            /* THE DOTS ARE STATUS, NOT BUTTONS. They sit inside the two
             * edge zones, so a tap meant as "next place" landed on a dot
             * about half the time, opened that raw detector and paused all
             * the others - with only a log line to say so. Detectors are
             * opened by name from their place's sheet. (Found in the
             * 2026-12-01 interface review; pharos_hud_home_hit stays for
             * the console and the tests.) */
            if (pr_radius_of((int16_t)p.x, (int16_t)p.y) < PR_CORE_R) {
                s_home_cb(PHAROS_HUD_HOME_CORE); return;
            }
            /* ...AND THE FOUR LIGHTS ARE BUTTONS AGAIN, because what was
             * wrong with pressing a dot is gone. A light is a question
             * with its name written beside it, not one of sixteen bare
             * dots, and pressing it opens that question's sheet - the
             * ring keeps turning under a sheet, so nothing is paused and
             * no raw detector is opened. The keeper is asked first, so a
             * press on it is never taken for the name next to it. Two of
             * the lights stand in the edge zones: a press ON the light or
             * its name is that question, anywhere else on the edge is
             * still "next place". */
            const int light = pharos_hud_home_hit((int16_t)p.x, (int16_t)p.y);
            if (light >= 0) {
                s_home_cb((unsigned)light); return;
            }
        }
    }
    /* A tap that landed on bare glass outside every zone: only the dot test
     * above applies, nothing else means anything there. */
    if (which == HUD_NAV_DOTS_ONLY) {
        /* ...except on a card, whose keeper stands higher than the middle
         * zone reaches. The hint says "tap me", and a tap on its head was
         * a tap on nothing. */
        if (s_current == PAGE_CARD) s_nav_cb(PHAROS_NAV_SELECT);
        return;
    }
    s_nav_cb((pharos_nav_t)which);
}


static void gesture_event(lv_event_t *e)
{
    (void)e;
    lv_indev_t *indev = lv_indev_active();
    if (!indev || !s_nav_cb) return;
    const lv_dir_t d = lv_indev_get_gesture_dir(indev);
    /* The finger travels LEFT to bring the NEXT page in from the right. */
    pharos_nav_t n;
    switch (d) {
    case LV_DIR_LEFT:   n = PHAROS_NAV_SWIPE_NEXT; break;
    case LV_DIR_RIGHT:  n = PHAROS_NAV_SWIPE_PREV; break;
    /* Down pulls the quick settings in from the top, like a phone's shade;
     * up puts them away. */
    case LV_DIR_BOTTOM: n = PHAROS_NAV_PULL_DOWN; break;
    case LV_DIR_TOP:    n = PHAROS_NAV_PUSH_UP; break;
    default: return;
    }
    log_touch("swipe", (unsigned)n);
    /* A swipe that began on a row lit it. It is not a press on that row any
     * more, and the page under the finger is about to be another one. */
    rows_unpress();
    hold_cancel();
    s_nav_cb(n);
    /* Without this the release after a swipe ALSO lands as a tap on
     * whichever zone the finger lifted from: one gesture, two actions. */
    lv_indev_wait_release(indev);
}

static void row_event(lv_event_t *e)
{
    if (s_long_fired) { s_long_fired = false; return; }
    const unsigned row = (unsigned)(uintptr_t)lv_event_get_user_data(e);
    log_touch("row", row);
    if (s_row_cb) s_row_cb(row);
}

static lv_obj_t *mk_zone(lv_obj_t *parent, int w, int h, int dx, int dy,
                         lv_event_cb_t cb, unsigned tag)
{
    lv_obj_t *z = lv_obj_create(parent);
    lv_obj_remove_style_all(z);
    lv_obj_remove_flag(z, LV_OBJ_FLAG_SCROLLABLE); /* lesson 1 */
    lv_obj_set_scrollbar_mode(z, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_size(z, w, h);
    lv_obj_align(z, LV_ALIGN_CENTER, dx, dy);
    lv_obj_add_flag(z, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(z, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(z, cb, LV_EVENT_CLICKED, (void *)(uintptr_t)tag);
    /* ACKNOWLEDGE THE TOUCH THE INSTANT IT LANDS.
     *
     * Nothing on this glass reacted to a finger until the action completed,
     * and starting a lens tears down and restarts the radio - so the gap
     * between pressing and seeing anything was long enough to be read as
     * "it did not register", which is what makes somebody press again, and
     * hold longer, and trip the long press. Feedback is not decoration
     * here; it is what stops the operator fighting the device. */
    lv_obj_add_event_cb(z, press_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(z, release_event, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(z, release_event, LV_EVENT_PRESS_LOST, NULL);
    /* Every zone is also a way out. Whichever one the finger happens to be
     * over, holding it means "back" - so escaping never depends on having
     * found the right part of the glass first. */
    lv_obj_add_event_cb(z, long_event, LV_EVENT_LONG_PRESSED, NULL);
    return z;
}

static void zones_mode(bool detail)
{
    const int want = detail ? 1 : 0;
    if (s_zones_detail == want) return;
    s_zones_detail = want;
    for (unsigned i = 0; i < 4; i++) show(s_zone_main[i], !detail);
    for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) show(s_zone_row[i], detail);
    for (unsigned i = 0; i < 2; i++) show(s_zone_page[i], detail);
    /* The START target is owned by page_show, which knows whether BROWSE is
     * up; zones_mode only knows detail-or-not and would clobber it. */
}

/* HOW LONG A PRESS HAS TO BE BEFORE IT MEANS "BACK".
 *
 * LVGL ships 400 ms, and every zone on this device treats a long press as
 * back - so any tap held a fraction too long did not do the thing it was
 * aimed at, it left the page. Four hundred milliseconds is a short press.
 * A deliberate, aimed press on a small round screen held one-handed is
 * routinely longer than that, and so is any press by somebody who is not
 * sure the device heard them - which, because the previous press had
 * silently gone back, was everybody.
 *
 * That is the "the button doesn't work" report, and it is not the button:
 * the button was fine and the gesture underneath it was eating the press.
 *
 * 800 ms is long enough that holding is clearly deliberate and short enough
 * that nobody waits for it. */

static void hold_begin(void)
{
    if (!s_hold || !hold_means_something()) return;
    if (s_hold_v) hold_draw_cb(NULL, 0); /* the last one, still falling */
    hold_play(PH_HOLD_FULL, PH_HOLD_QUIET_MS, HUD_LONG_PRESS_MS - PH_HOLD_QUIET_MS,
              lv_anim_path_linear);
}

/* For the bench: a press cannot be made from the console, and the ring has
 * to be looked at. A height stays there; below zero plays a hold let go at
 * the last moment. Not on home, where a finger does not draw it either. */
void pharos_hud_hold_show(int v)
{
    if (!s_hold) return;
    hold_finish();
    if (v >= 0) {
        hold_draw_cb(NULL, v > PH_HOLD_FULL ? PH_HOLD_FULL : v);
        return;
    }
    if (!hold_means_something()) return;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_hold);
    lv_anim_set_exec_cb(&a, hold_draw_cb);
    lv_anim_set_values(&a, 0, PH_HOLD_FULL);
    lv_anim_set_duration(&a, HUD_LONG_PRESS_MS - PH_HOLD_QUIET_MS);
    lv_anim_set_reverse_duration(&a, 80u + PH_HOLD_BACK_MS);
    lv_anim_start(&a);
}

static void long_press_time_apply(void)
{
    for (lv_indev_t *d = lv_indev_get_next(NULL); d; d = lv_indev_get_next(d)) {
        lv_indev_set_long_press_time(d, HUD_LONG_PRESS_MS);
    }
}

/* ---- building it ------------------------------------------------------ */

static void screen_listen(lv_obj_t *scr)
{
    /* SWIPES. A sideways swipe anywhere is the same as tapping that side -
     * the one gesture every phone owner already knows. Delivered to the
     * screen because every zone bubbles gestures up to it. */
    lv_obj_add_event_cb(scr, gesture_event, LV_EVENT_GESTURE, NULL);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, nav_event, LV_EVENT_CLICKED,
                        (void *)(uintptr_t)HUD_NAV_DOTS_ONLY);
    /* "Hold anywhere" includes the glass between the zones. */
    lv_obj_add_event_cb(scr, press_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(scr, release_event, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(scr, release_event, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(scr, long_event, LV_EVENT_LONG_PRESSED, NULL);
}

/* The hold ring: over every page, hidden until a press lasts. */
static void hold_build(lv_obj_t *scr)
{
    /* Never hidden: showing or hiding it would repaint all of the glass. */
    s_hold = mk_box(scr);
    lv_obj_set_size(s_hold, 2 * PR_CX, 2 * PR_CX);
    lv_obj_align(s_hold, LV_ALIGN_CENTER, 0, 0);
    lv_obj_remove_flag(s_hold, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_hold, hold_paint, LV_EVENT_DRAW_MAIN, NULL);
}

/* Four quadrant-ish zones on the ordinary pages, swapped for row targets
 * on a list. Every one is well over a fingertip; see ps_touchable(). */
static void zones_build(lv_obj_t *scr)
{
    s_zone_main[0] = mk_zone(scr, 150, 300, -158,  0, nav_event, PHAROS_NAV_PREV);
    s_zone_main[1] = mk_zone(scr, 150, 300,  158,  0, nav_event, PHAROS_NAV_NEXT);
    s_zone_main[2] = mk_zone(scr, 190, 190,    0,  0, nav_event, PHAROS_NAV_SELECT);
    s_zone_main[3] = mk_zone(scr, 300,  84,    0, 176, nav_event, PHAROS_NAV_DETAIL);
    for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) {
        const int stack = PHAROS_HUD_ROWS * PS_CARD_H + (PHAROS_HUD_ROWS - 1) * PS_CARD_GAP;
        const int dy = -stack / 2 + (int)i * (PS_CARD_H + PS_CARD_GAP) + PS_CARD_H / 2 + 8;
        s_zone_row[i] = mk_zone(scr, ROW_W_MAX + 12, PS_CARD_H + PS_CARD_GAP, 0, dy, row_event, i);
        show(s_zone_row[i], false);
    }
    /* The story page was built as four plain rows; lay it out once, now
     * that the zones it moves exist, so its columns are set by the same
     * code that will set them every time its shape changes. */
    s_st_shape = 0;
    story_layout(PHAROS_HUD_ROWS);
    /* THE BUTTON THAT COULD NOT BE PRESSED.
     *
     * START is drawn at dy +130 and is 56 tall, so it occupies +102..+158.
     * The SELECT zone - the one that actually launches a lens - is 190x190 at
     * the centre, so it stops at +95. The two never overlapped. Pressing the
     * only thing on the page that looks like a button therefore did nothing,
     * or, in its lower half, hit the bottom strip and opened the detail page
     * instead. The centre of the screen worked, which is what the guide
     * teaches, but nothing on the glass said so and the button said otherwise.
     *
     * A drawn control that is not a target where it is drawn is worse than no
     * control at all: it teaches the operator the device is broken. So the
     * button gets a zone of its own, created after the others so it sits above
     * the bottom strip it overlaps, and shown only where the button is. The
     * centre still works too - it is the larger target, and one-handed that
     * matters. */
    s_zone_start = mk_zone(scr, 210, 72, 0, 130, nav_event, PHAROS_NAV_SELECT);
    show(s_zone_start, false);
    /* Home's "tap me" lines: see PH_HOME_SAY_ZONE_Y. Above the edge zones
     * it overlaps, shown only on home. */
    s_zone_say = mk_zone(scr, PH_HOME_SAY_ZONE_W, PH_HOME_SAY_ZONE_H, 0,
                         PH_HOME_SAY_ZONE_Y, nav_event, PHAROS_NAV_SELECT);
    show(s_zone_say, false);
    /* The live face's action button - above the bottom strip's zone. */
    s_zone_act = mk_zone(scr, 220, 52, 0, PH_LIVE_ACT_Y, nav_event, PHAROS_NAV_ACTION);
    show(s_zone_act, false);

    long_press_time_apply();

    s_zone_page[0] = mk_zone(scr, 300, 74, 0, -186, nav_event, PHAROS_NAV_PREV);
    s_zone_page[1] = mk_zone(scr, 300, 74, 0,  186, nav_event, PHAROS_NAV_NEXT);
    show(s_zone_page[0], false);
    show(s_zone_page[1], false);
    s_zones_detail = 0;
}

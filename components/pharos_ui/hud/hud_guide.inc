/* Pharos HUD - hud_guide.inc
 *
 * THE FIRST-RUN TOUR: an outline and a fingertip, shown where to touch.
 *
 * Part of pharos_hud.c, which includes this file: the face is one
 * translation unit split by topic, so every helper here is static and
 * shares the widgets in hud_state.inc. See hud/README.md for the map. */

/* ---- the guide -------------------------------------------------------
 *
 * The animations are the content. A sentence that says "press and hold to go
 * back" is a sentence somebody skims; an outline of the bottom strip with a
 * fingertip swelling inside it is a gesture somebody copies. So each step
 * points the same two objects - an outline and a fingertip - at the zone it is
 * teaching, and lets LVGL run the motion.
 *
 * All of it is LVGL-owned. Nothing here is driven from the UI loop, so a step
 * that is already on screen costs exactly nothing to "redraw". */

static void g_finger_size_cb(void *o, int32_t v)
{
    lv_obj_set_size((lv_obj_t *)o, v, v);
    lv_obj_set_style_radius((lv_obj_t *)o, LV_RADIUS_CIRCLE, 0);
}

static void g_x_cb(void *o, int32_t v)
{
    lv_obj_set_x((lv_obj_t *)o, v);
}

/* A tap: the fingertip swells and fades, forever, at one spot. */
static void g_pulse_at(int dx, int dy, int base, int peak, uint32_t period)
{
    lv_anim_delete(s_g_finger, NULL);
    lv_obj_align(s_g_finger, LV_ALIGN_CENTER, dx, dy);
    lv_obj_set_size(s_g_finger, base, base);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_g_finger);
    lv_anim_set_exec_cb(&a, g_finger_size_cb);
    lv_anim_set_values(&a, base, peak);
    lv_anim_set_duration(&a, period);
    lv_anim_set_reverse_duration(&a, period);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);

    lv_anim_t o;
    lv_anim_init(&o);
    lv_anim_set_var(&o, s_g_finger);
    lv_anim_set_exec_cb(&o, opa_anim_cb);
    lv_anim_set_values(&o, 200, 40);
    lv_anim_set_duration(&o, period);
    lv_anim_set_reverse_duration(&o, period);
    lv_anim_set_repeat_count(&o, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&o);
}

/* The two side zones, taught by moving the fingertip between them - because
 * the thing being explained is that there are TWO of them and they do
 * opposite things. A pulse on one side alone teaches half the gesture. */
static void g_sweep_sides(int dy)
{
    lv_anim_delete(s_g_finger, NULL);
    lv_obj_align(s_g_finger, LV_ALIGN_CENTER, -140, dy);
    lv_obj_set_size(s_g_finger, 54, 54);
    lv_obj_set_style_bg_opa(s_g_finger, 170, 0);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_g_finger);
    lv_anim_set_exec_cb(&a, g_x_cb);
    lv_anim_set_values(&a, -140, 140);
    lv_anim_set_duration(&a, 1100);
    lv_anim_set_reverse_duration(&a, 1100);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

static void g_y_cb(void *o, int32_t v)
{
    lv_obj_set_y((lv_obj_t *)o, v);
}

/* A pull: down, and down again. It never travels back up, because the
 * gesture does not. */
static void g_pull_down(void)
{
    lv_anim_delete(s_g_finger, NULL);
    lv_obj_align(s_g_finger, LV_ALIGN_CENTER, 0, -80);
    lv_obj_set_size(s_g_finger, 54, 54);
    lv_obj_set_style_bg_opa(s_g_finger, 170, 0);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_g_finger);
    lv_anim_set_exec_cb(&a, g_y_cb);
    lv_anim_set_values(&a, -80, 60);
    lv_anim_set_duration(&a, 900);
    lv_anim_set_repeat_delay(&a, 500);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

static void g_hide_all(void)
{
    show(s_g_ghost, false);
    show(s_g_finger, false);
    for (unsigned i = 0; i < 4; i++) {
        show(s_g_swatch[i], false);
        show(s_g_sw_txt[i], false);
        show(s_g_chip[i], false);
        show(s_g_chip_txt[i], false);
    }
    for (unsigned i = 0; i < 8; i++) show(s_g_dot[i], false);
}

static void g_ghost(int w, int h, int dx, int dy)
{
    lv_obj_set_size(s_g_ghost, w, h);
    lv_obj_align(s_g_ghost, LV_ALIGN_CENTER, dx, dy);
    show(s_g_ghost, true);
}

void pharos_hud_guide(const struct pharos_hud_guide *g)
{
    if (!s_built || !g) return;
    page_show(PAGE_GUIDE);
    toast_tick();
    s_g_hold = (g->step == 0u) || (g->teaches == (uint8_t)PH_TOUR_HOLD);

    set_text_fit(s_g_title, PS_TYPE_TITLE, PS_Y_GUIDE_TITLE, g->title);
    /* The keeper narrates the steps with no demonstration of their own. */
    {
        const bool k = (g->anim == PHAROS_GUIDE_ANIM_NONE);
        show(s_g_keeper, k);
        const ph_mood_t m = (g->mood < PH_MOOD_N) ? (ph_mood_t)g->mood : PH_MOOD_CALM;
        if (k) {
            keeper_mood(s_g_keeper, PH_KEEPER_VIEW_GUIDE, PAGE_GUIDE, m);
        }
    }
    /* The guide is the device talking, so its apostrophes are real ones.
     * Typeset first and fitted second: nothing here is near its limit, and
     * the fit must see the string that is drawn. */
    {
        char l1[96], l2[96];
        ps_typeset(g->line1 ? g->line1 : "", l1, sizeof l1);
        ps_typeset(g->line2 ? g->line2 : "", l2, sizeof l2);
        set_text_fit(s_g_l1, PS_TYPE_BODY, PS_Y_GUIDE_L1, l1);
        set_text_fit(s_g_l2, PS_TYPE_BODY, PS_Y_GUIDE_L2, l2);
    }
    set_text_fit(s_g_hint, PS_TYPE_LABEL, PS_Y_GUIDE_HINT, g->hint);

    /* Progress. Ten is the most the strip can hold at a legible spacing; a
     * longer guide would need a bar, and a guide longer than ten steps is a
     * manual nobody finishes anyway. */
    unsigned total = g->total > 10u ? 10u : g->total;
    for (unsigned i = 0; i < 10u; i++) {
        const bool on = i < total;
        show(s_g_pip[i], on);
        if (!on) continue;
        const int pitch = 18;
        const int dx = -(int)(total - 1u) * pitch / 2 + (int)i * pitch;
        lv_obj_align(s_g_pip[i], LV_ALIGN_CENTER, dx, PS_Y_GUIDE_PIPS);
        const bool here = (i == g->step);
        set_bg(s_g_pip[i], here ? C_ACCENT : C_TRACK);
        lv_obj_set_size(s_g_pip[i], here ? 12 : 8, here ? 12 : 8);
        lv_obj_set_style_radius(s_g_pip[i], LV_RADIUS_CIRCLE, 0);
    }

    /* Restarting an infinite animation every repaint would reset it to its
     * first frame ten times a second, which looks exactly like a stutter. */
    if ((int)g->step == s_g_step) return;
    s_g_step = (int)g->step;

    g_hide_all();

    switch (g->anim) {
    case PHAROS_GUIDE_ANIM_SIDES:
        /* No outline: it marked an edge to tap, and this step teaches a
         * swipe, which starts anywhere. */
        show(s_g_finger, true);
        g_sweep_sides(0);
        break;

    case PHAROS_GUIDE_ANIM_CENTRE:
        g_ghost(190, 190, 0, 0);
        show(s_g_finger, true);
        g_pulse_at(0, 0, 44, 96, 700);
        break;

    case PHAROS_GUIDE_ANIM_PULL:
        show(s_g_finger, true);
        g_pull_down();
        break;

    case PHAROS_GUIDE_ANIM_BOTTOM:
        g_ghost(280, 84, 0, 60);
        show(s_g_finger, true);
        g_pulse_at(0, 60, 40, 84, 700);
        break;

    case PHAROS_GUIDE_ANIM_HOLD:
        /* Slower and bigger than a tap, which is the entire difference being
         * taught. */
        g_ghost(190, 190, 0, 0);
        show(s_g_finger, true);
        g_pulse_at(0, 0, 40, 150, 1500);
        break;

    case PHAROS_GUIDE_ANIM_VERDICT: {
        static const char *k_meaning[4] = {
            /* The four words the front page uses, so the key names what the
             * reader is about to see. */
            "all quiet",
            "worth a look",
            "take care",
            "act on this",
        };
        for (unsigned i = 0; i < 4; i++) {
            show(s_g_swatch[i], true);
            show(s_g_sw_txt[i], true);
            set_text(s_g_sw_txt[i], k_meaning[i]);
        }
        break;
    }

    case PHAROS_GUIDE_ANIM_RING: {
        /* One dot per watch, and the point of the picture is that you count
         * the ones that are not green. */
        static const uint8_t k_state[8] = { 0, 0, 0, 1, 0, 0, 3, 0 };
        for (unsigned i = 0; i < 8; i++) {
            const float deg = 225.0f + 270.0f * (float)i / 7.0f;
            const pr_point_t pt = pr_polar(96, deg);
            lv_obj_align(s_g_dot[i], LV_ALIGN_CENTER,
                         pt.x - PR_CX, pt.y - PR_CY);
            set_bg(s_g_dot[i], home_dot_colour(k_state[i]));
            lv_obj_set_size(s_g_dot[i], k_state[i] ? 22 : 16,
                            k_state[i] ? 22 : 16);
            lv_obj_set_style_radius(s_g_dot[i], LV_RADIUS_CIRCLE, 0);
            show(s_g_dot[i], true);
        }
        break;
    }

    case PHAROS_GUIDE_ANIM_CHIPS: {
        /* Two lit, two not - so the difference is visible rather than
         * asserted. */
        static const bool k_lit[4] = { true, true, false, false };
        for (unsigned i = 0; i < 4; i++) {
            show(s_g_chip[i], true);
            show(s_g_chip_txt[i], true);
            set_bg(s_g_chip[i], k_lit[i] ? ps_tint(PS_BAD, 40) : C_TRACK2);
            set_fg(s_g_chip_txt[i], k_lit[i] ? PS_BAD : C_DIMMER);
        }
        break;
    }

    case PHAROS_GUIDE_ANIM_NONE:
    default:
        break;
    }
}

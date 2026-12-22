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

/* ---- building it ------------------------------------------------------ */

/* Built once and re-pointed per step rather than rebuilt, because a
 * rebuild inside an animation callback is how you free an object LVGL is
 * still walking. Everything that a given step does not use is hidden. */
static void guide_build(void)
{
    lv_obj_t *p = s_page[PAGE_GUIDE];

    /* The zone outline: a hollow rounded rect that says WHERE. Drawn
     * first so the fingertip pulses on top of it. */
    s_g_ghost = mk_box(p);
    lv_obj_set_style_radius(s_g_ghost, 24, 0);
    lv_obj_set_style_bg_opa(s_g_ghost, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(s_g_ghost, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_border_width(s_g_ghost, 3, 0);
    lv_obj_set_style_border_opa(s_g_ghost, 160, 0);
    lv_obj_set_size(s_g_ghost, 120, 120);
    lv_obj_center(s_g_ghost);
    show(s_g_ghost, false);

    s_g_finger = mk_surface(p, 54, 54, 0, 0, C_ACCENT, 150, LV_RADIUS_CIRCLE);
    show(s_g_finger, false);

    for (unsigned i = 0; i < 10; i++) {
        s_g_pip[i] = mk_surface(p, 8, 8, 0, PS_Y_GUIDE_PIPS, C_TRACK, LV_OPA_COVER,
                                LV_RADIUS_CIRCLE);
        show(s_g_pip[i], false);
    }

    s_g_keeper = lv_image_create(p);
    lv_obj_remove_flag(s_g_keeper, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_g_keeper, LV_OBJ_FLAG_CLICKABLE);
    pharos_keeper_show(s_g_keeper, PH_KEEPER_VIEW_GUIDE, PH_MOOD_HAPPY);
    lv_obj_align(s_g_keeper, LV_ALIGN_CENTER, 0, PH_GUIDE_KEEPER_Y);
    float_start(s_g_keeper);
    show(s_g_keeper, false);
    s_g_title = mk_label(p, PS_TYPE_TITLE, C_TEXT,   0, PS_Y_GUIDE_TITLE, "");
    s_g_l1    = mk_label(p, PS_TYPE_BODY,  C_DIM,    0, PS_Y_GUIDE_L1, "");
    s_g_l2    = mk_label(p, PS_TYPE_BODY,  C_DIM,    0, PS_Y_GUIDE_L2, "");
    s_g_hint  = mk_label(p, PS_TYPE_LABEL, C_ACCENT, 0, PS_Y_GUIDE_HINT, "");

    /* The four verdict colours, named. This is the single most valuable
     * screen in the guide: it is the key to every other screen. */
    {
        const uint32_t v[4] = { PS_GOOD, PS_WARN, PS_HIGH, PS_BAD };
        /* THE KEY SITS IN THE MIDDLE OF ITS SPACE, BOTH WAYS.
         *
         * It began at -58 with a pitch of 46, so its last row ended five
         * pixels above the sentence beneath it and sixty below the
         * title; and its swatches stood at -112 with the words running
         * right from -72, so the block was forty pixels left of centre
         * with nothing to its right. The longest meaning is about 125 px
         * at LABEL: swatch, gap and words are 187 px together, and that
         * is what is centred. The rows share the room between the title
         * and the first line evenly. */
        for (unsigned i = 0; i < 4; i++) {
            const int dy = -84 + (int)i * 44;
            s_g_swatch[i] = mk_surface(p, 44, 34, -72, dy, v[i],
                                       LV_OPA_COVER, 10);
            s_g_sw_txt[i] = mk_label(p, PS_TYPE_LABEL, C_TEXT, 43, dy, "");
            lv_obj_set_width(s_g_sw_txt[i], 150);
            lv_label_set_long_mode(s_g_sw_txt[i], LV_LABEL_LONG_DOT);
            lv_obj_set_style_text_align(s_g_sw_txt[i], LV_TEXT_ALIGN_LEFT, 0);
            show(s_g_swatch[i], false);
            show(s_g_sw_txt[i], false);
        }
    }

    /* A miniature home ring, so the dots are explained with dots. */
    for (unsigned i = 0; i < 8; i++) {
        s_g_dot[i] = mk_surface(p, 16, 16, 0, 0, PS_GOOD, LV_OPA_COVER,
                                LV_RADIUS_CIRCLE);
        show(s_g_dot[i], false);
    }

    /* And the evidence chips, explained with chips. */
    {
        static const char *k_names[4] = { "RATE", "SHAPE", "FORGE", "AFTER" };
        const int cw = 84, gap = 6;
        const int total = cw * 4 + gap * 3;
        for (unsigned i = 0; i < 4; i++) {
            const int dx = -total / 2 + (int)i * (cw + gap) + cw / 2;
            s_g_chip[i] = mk_surface(p, cw, 34, dx, 0, C_TRACK2,
                                     LV_OPA_COVER, 17);
            s_g_chip_txt[i] = mk_label(p, PS_TYPE_LABEL, C_DIMMER, dx, 0,
                                       k_names[i]);
            show(s_g_chip[i], false);
            show(s_g_chip_txt[i], false);
        }
    }
}

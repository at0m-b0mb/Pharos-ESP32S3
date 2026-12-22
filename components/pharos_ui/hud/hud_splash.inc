/* Pharos HUD - hud_splash.inc
 *
 * THE TWO PAGES NOBODY ASKS FOR: the opening, and the colour bars.
 *
 * Part of pharos_hud.c, which includes this file: the face is one
 * translation unit split by topic, so every helper here is static and
 * shares the widgets in hud_state.inc. See hud/README.md for the map. */

/* The splash intro. The animation's value is milliseconds since it began;
 * which frame that is, is ph_splash_frame(). Asking for the frame already
 * showing costs nothing (the view knows what it holds). */
static void splash_step_cb(void *obj, int32_t v)
{
    const unsigned step = (unsigned)ph_splash_frame(v > 0 ? (uint32_t)v : 0u);
    if (step == s_s_step) return;
    s_s_step = step;
    pharos_keeper_show_splash((lv_obj_t *)obj, (ph_splash_t)step);
}

/* ---- SPLASH ----------------------------------------------------------- */

void pharos_hud_splash(const char *version, bool fence_clean)
{
    if (!s_built) return;
    page_show(PAGE_SPLASH);
    /* The battery arc lives on the screen, over every page, and it runs
     * along the top of this ring: at boot it has no reading and is not
     * there, on a replay it has. Off, and the next reading puts it back. */
    show(s_batt_track, false);
    show(s_batt_fill, false);
    s_batt_last = -2;
    /* The same for the pager's dots under the name: never there at boot,
     * there on a replay. The next page to say where it is puts them back. */
    pharos_hud_pager(-1);

    /* Sweep the ring closed once. Not repeated: a boot screen that loops
     * looks like a boot that has not finished. */
    lv_anim_delete(s_s_ring, arc_anim_cb);
    lv_arc_set_value(s_s_ring, 0);
    {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, s_s_ring);
        lv_anim_set_exec_cb(&a, arc_anim_cb);
        lv_anim_set_values(&a, 0, 100);
        lv_anim_set_duration(&a, 1100);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_start(&a);
    }
    set_arc_rgb(s_s_ring, fence_clean ? PS_GOOD : PS_BAD);

    /* THE INTRO. The keeper is asleep with its lamp out; the lamp catches,
     * its eyes come half open, it is awake, its arm comes up and it waves -
     * while the ring sweeps closed and the name, then the version and the
     * fence, fade in under it. The wave goes on for as long as the splash
     * is held, so a replay held for ten seconds is still alive at nine. */
    s_s_step = 99;
    lv_anim_delete(s_s_keeper, splash_step_cb);
    {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, s_s_keeper);
        lv_anim_set_exec_cb(&a, splash_step_cb);
        lv_anim_set_values(&a, 0, 60000);
        lv_anim_set_duration(&a, 60000);
        lv_anim_start(&a);
    }
    {
        /* THE TEXT'S OWN OPACITY. This set the whole label transparent and
         * then animated its BACKGROUND, which a label does not have - so the
         * three lines were hidden and never came back. Nobody saw it,
         * because nobody saw the splash; see pharos_ui_run(). */
        lv_obj_t *const o[] = { s_s_name, s_s_fence, s_s_ver };
        for (unsigned i = 0; i < 3; i++) {
            lv_anim_delete(o[i], text_opa_anim_cb);
            lv_obj_set_style_text_opa(o[i], LV_OPA_TRANSP, 0);
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, o[i]);
            lv_anim_set_exec_cb(&a, text_opa_anim_cb);
            lv_anim_set_values(&a, 0, 255);
            lv_anim_set_delay(&a, 450 + i * 250);
            lv_anim_set_duration(&a, 400);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
            lv_anim_start(&a);
        }
        /* The name arrives spread out and closes up as it fades in. */
        lv_anim_delete(s_s_name, track_anim_cb);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, s_s_name);
        lv_anim_set_exec_cb(&a, track_anim_cb);
        lv_anim_set_values(&a, 16, 3);
        lv_anim_set_delay(&a, 450);
        lv_anim_set_duration(&a, 650);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_start(&a);
    }
    keeper_pop(s_s_keeper, 256);
    set_text(s_s_ver, version ? version : "");
    set_text(s_s_fence, fence_clean ? PH_SPLASH_FENCE_OK : PH_SPLASH_FENCE_BAD);
    set_fg(s_s_fence, fence_clean ? PS_GOOD : PS_BAD);
}

/* ---- colour bars ------------------------------------------------------ */

void pharos_hud_colourbars(void)
{
    if (!s_built) return;
    page_show(PAGE_BARS);
}

/* ---- building it ------------------------------------------------------ */

static void splash_build(void)
{
    lv_obj_t *p = s_page[PAGE_SPLASH];
    /* The boot screen is up for a second and a half whatever happens, so
     * it may as well do something. The ring sweeping closed is the
     * lighthouse turning: it is the identity, and it also tells somebody
     * watching that the device is running rather than stuck. */
    s_s_ring  = mk_arc(p, PS_RING_R * 2, 4, C_ACCENT, 0, 270, 360);
    /* The keeper says hello, big, above the name. */
    lv_obj_t *k = lv_image_create(p);
    lv_obj_remove_flag(k, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(k, LV_OBJ_FLAG_CLICKABLE);
    pharos_keeper_show_splash(k, PH_SPLASH_WAKE);
    lv_obj_align(k, LV_ALIGN_CENTER, 0, PH_SPLASH_KEEPER_Y);
    float_start(k);
    s_s_keeper = k;
    /* The three lines sit where the ring leaves them room; see
     * PH_SPLASH_FENCE_Y for what happened when they did not. */
    s_s_name  = mk_label(p, PS_TYPE_METRIC, C_TEXT, 0, PH_SPLASH_NAME_Y, "PHAROS");
    s_s_fence = mk_label(p, PS_TYPE_LABEL, PS_GOOD, 0, PH_SPLASH_FENCE_Y, "");
    s_s_ver   = mk_label(p, PS_TYPE_LABEL, C_DIM, 0, PH_SPLASH_VER_Y, "");
}

static void bars_build(void)
{
    lv_obj_t *p = s_page[PAGE_BARS];
    static const uint32_t rgb[6] = { 0xFF0000, 0x00FF00, 0x0000FF,
                                     0xFFFFFF, 0xFFC34A, 0x000000 };
    static const char *nm[6] = { "RED", "GREEN", "BLUE", "WHITE", "AMBER", "BLACK" };
    for (unsigned i = 0; i < 6; i++) {
        const int dy = -190 + (int)i * 76;
        s_bar_patch[i] = mk_surface(p, 300, 72, 0, dy, rgb[i], LV_OPA_COVER, 8);
        s_bar_name[i]  = mk_label(p, PS_TYPE_LABEL,
                                  (i == 3 || i == 4) ? 0x000000u : 0xFFFFFFu,
                                  0, dy, nm[i]);
    }
}

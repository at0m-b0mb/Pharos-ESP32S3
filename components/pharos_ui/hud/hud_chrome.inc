/* Pharos HUD - hud_chrome.inc
 *
 * WHAT IS ON EVERY PAGE AND OWNED BY NONE: the aura, the page dots, the
 * charge, and the toast.
 *
 * Part of pharos_hud.c, which includes this file: the face is one
 * translation unit split by topic, so every helper here is static and
 * shares the widgets in hud_state.inc. See hud/README.md for the map. */

/* ---- the aura ---------------------------------------------------------
 *
 * The instant read. Three nested discs of the verdict colour, mixed hard
 * towards black and stacked so the opacity compounds into a soft falloff.
 *
 * This is the single biggest usability change in LUMEN: the operator knows
 * the answer from across a room, before reading anything. Every other element
 * on the screen exists to explain a conclusion the colour already delivered. */

static void aura_build(lv_obj_t *parent)
{
    /* IT WAS SEVEN DISCS, AND THEY WERE A THIRD OF THE HOME PAGE.
     *
     * Three translucent discs showed as three rings, five still stepped, and
     * seven at 20 px apart was below what the eye resolves - so seven it was,
     * each one a rounded fill LVGL masks row by row, stacked so that the
     * middle of the glass was painted seven times over. Measured on the
     * board, with each part of the home page hidden in turn: 109 ms of a
     * 327 ms redraw was this glow. That redraw is the dark moment at every
     * arrival on the home page, and the owner saw it.
     *
     * The seven composited over black come to one number per radius - the
     * same hue at 24% in the middle falling to 2% at the edge - and a number
     * per pixel is a picture. So it is one: an alpha map made by
     * tools/aura/gen_aura.py from those same seven levels (joined up, so
     * there are no bands left to resolve), drawn in a single pass in
     * whatever colour the verdict is.
     *
     * AT THE SIZE IT IS DRAWN, because a plain alpha map is a masked fill
     * and an enlarged one goes through LVGL's transform: 13 ms against 40,
     * measured. It is 90 KB, and that is only affordable because read-only
     * data stays in flash now (see sdkconfig.defaults) - while the app was
     * copied into PSRAM at boot the same 90 KB broke the screenshot tool.
     * The scale is still worked out from the picture, so the script can
     * store it smaller again without this line changing. */
    s_aura = lv_image_create(parent);
    lv_obj_remove_flag(s_aura, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_aura, LV_OBJ_FLAG_CLICKABLE);
    lv_image_set_src(s_aura, &pharos_aura_img);
    lv_image_set_scale(s_aura, (uint32_t)(256 * 2 * PS_AURA_R) / pharos_aura_img.header.w);
    lv_obj_set_style_image_recolor(s_aura, lv_color_hex(PS_GOOD), 0);
    lv_obj_center(s_aura);
}

static void aura_set(uint32_t rgb)
{
    if (rgb == s_aura_rgb) return; /* the whole point: verdicts change rarely */
    /* A verdict that changes while it is being looked at is marked by a
     * breath of the panel, not by fading the colour: see
     * pharos_bsp_breath(). Not the first colour a page is given, and not
     * while the aura is hidden. */
    if (s_aura_rgb != 0xFFFFFFFFu && s_aura &&
        !lv_obj_has_flag(s_aura, LV_OBJ_FLAG_HIDDEN) &&
        !(s_fx_off & PHAROS_HUD_FX_DIP)) {
        pharos_bsp_breath();
    }
    s_aura_rgb = rgb;
    /* The picture holds how strong; this is only which colour. It never
     * comes near full strength, so the hero text stays the brightest thing
     * inside it - an aura at full strength turns the word into a
     * silhouette. */
    lv_obj_set_style_image_recolor(s_aura, lv_color_hex(rgb), 0);
}

/* WHERE THE CHARGE READING GOES, PAGE BY PAGE - AND WHEN IT GIVES WAY.
 *
 * It is chrome: present on every page, owned by none. That is only tolerable
 * while it does not fight the page it is sitting on, and the band it uses is
 * contested. The watch ring writes a name across the top of Home. The detail
 * page puts its column headers there. Both collided with it.
 *
 * So chrome yields. On Home it moves to the bottom notch, which the gauge's
 * 270 degrees leaves open and where the clock already is - time and charge
 * together is what a watch face does anyway. On the pages that are a dense
 * list, it stands down entirely: the arc on the rim still shows the level, and
 * somebody reading a table of networks is not reading their battery.
 *
 * The arc itself never moves. It lives outside everything and collides with
 * nothing, which was the point of putting it there. */
static void batt_place(hud_page_t page)
{
    /* Home only, beside the clock. See PS_Y_BATT_HOME for why nowhere else
     * on this face works. */
    /* The notch holds the clock and the charge, one either side of the
     * centre line. At PS_Y_BATT_HOME it landed on the plain-English line
     * the Survey now writes there. */
    /* THE PAIR IS CENTRED, AND SO IS THE CLOCK ALONE. The comment on the
     * battery said "the group stays centred either way" and only the battery
     * moved: with no reading the clock sat 46 px left of centre, on its own,
     * looking misplaced (reported from the glass, 2026-11-30). */
    const bool pair = s_batt_want && page == PAGE_HOME;
    /* 194, not 200: at 200 the pair sat on top of the page dots. */
    lv_obj_align(s_batt_txt, LV_ALIGN_CENTER, 46, 194);
    show(s_batt_txt, pair);
    if (s_h_clock) {
        lv_obj_align(s_h_clock, LV_ALIGN_CENTER, pair ? -46 : 0, 194);
    }
}

void pharos_hud_pager(int at)
{
    if (!s_built || at == s_pg_at) return;
    s_pg_at = at;
    const bool on = (at >= 0 && at < PAGER_N);
    for (unsigned i = 0; i < PAGER_N; i++) {
        show(s_pg[i], on && (int)i != at);
    }
    const int dx = on ? (at - (PAGER_N / 2)) * PAGER_DX : 0;
    lv_obj_align(s_tell, LV_ALIGN_CENTER, dx, PS_Y_TELL);
}

/* ---- charge ---------------------------------------------------------- */

void pharos_hud_battery_mode(pharos_batt_mode_t m)
{
    if (m < PHAROS_BATT_MODE_N && m != s_batt_mode) {
        s_batt_mode = m;
        s_batt_last = -2; /* force the next reading to repaint */
    }
}

void pharos_hud_battery(uint8_t pct, bool charging, bool present, bool approx,
                        bool external)
{
    if (!s_built) return;

    if (!present) {
        if (s_batt_last != -1) {
            show(s_batt_track, false);
            show(s_batt_fill, false);
            s_batt_want = false;
            show(s_batt_txt, false);
            s_batt_last = -1;
        }
        return;
    }
    if (pct > 100u) pct = 100u;

    /* Charging is a state, not a level, so it gets its own key rather than
     * sharing the level's. Packed into the dirty check so a steady battery
     * costs nothing per frame. */
    /* PLUGGED IN IS WORTH SAYING TOO. AUTO used to speak only while charging,
     * and a full pack on USB stops charging - so the reading vanished the
     * moment the battery was full and the operator read it as broken. */
    /* AUTO NOW MEANS "ON THE FRONT PAGE".
     *
     * It used to speak only when charging, plugged in or low, which left a
     * handheld with no answer to "how much battery is left?" most of the
     * time - the user asked for the percentage to simply be there. OFF still
     * hides it; AUTO and ALWAYS both show it on home. */
    const bool show_txt = (s_batt_mode != PHAROS_BATT_OFF);
    const int key = (int)pct + (charging ? 1000 : 0) + (approx ? 2000 : 0)
                  + (show_txt ? 4000 : 0) + (external ? 8000 : 0);
    if (key == s_batt_last) return;
    s_batt_last = key;

    show(s_batt_track, true);
    show(s_batt_fill, true);
    set_arc_value(s_batt_fill, pct);

    /* Green while it fills, then the ordinary chrome colour, and the warning
     * hues only when they are earned - the same contract every other reading
     * on this device follows. */
    const uint32_t rgb = (charging || external) ? PS_GOOD
                       : (pct <= 10u) ? PS_BAD
                       : (pct <= 25u) ? PS_WARN
                       : C_DIM;
    set_arc_rgb(s_batt_fill, rgb);

    /* THE TWO QUESTIONS THE CELL CANNOT ANSWER: what percentage, and is it
     * going up. AUTO speaks only when there is something to say.
     *
     * THE GROUP STAYS CENTRED EITHER WAY. With a reading beside it the cell
     * slides left so the pair is balanced about the vertical axis; alone, the
     * cell is the only thing there and sits on the axis itself. A chrome
     * element that jumps off-centre whenever it has something to say looks
     * like a layout fault rather than a design. */
    s_batt_want = show_txt;
    batt_place(s_current);
    const bool want = show_txt;
    if (want) {
        char b[24];
        /* A tilde is the whole apology: the pack voltage disagrees with the
         * gauge, so this is the gauge's opinion and not a measurement.
         *
         * The bolt is LVGL's own symbol, which tools/fonts/build_fonts.py
         * merges into every face. It was checked ON THE GLASS before being trusted, because a
         * glyph the font does not have renders as an empty box and "is it
         * charging" is exactly the question that must not be answered by a
         * box - which is why this used to spell out "CHG". */
        if (charging) {
            snprintf(b, sizeof b, LV_SYMBOL_CHARGE " %s%u%%", approx ? "~" : "",
                     (unsigned)pct);
        } else if (external) {
            /* On USB, charger idle: usually because it is full. The number
             * stays - "full" alone did not answer "how much". */
            snprintf(b, sizeof b, LV_SYMBOL_USB " %s%u%%", approx ? "~" : "",
                     (unsigned)pct);
        } else {
            snprintf(b, sizeof b, "%s%u%%", approx ? "~" : "", (unsigned)pct);
        }
        set_text(s_batt_txt, b);
        set_fg(s_batt_txt, rgb);
    }
}

/* ---- toast ------------------------------------------------------------ */

void pharos_hud_toast(const char *msg)
{
    if (!s_built || !msg) return;
    set_text(s_toast, msg);
    show(s_toast, true);
    s_toast_until_ms = (uint32_t)(esp_timer_get_time() / 1000) + 1600u;
}

static void toast_tick(void)
{
    if (!s_toast_until_ms) return;
    if ((uint32_t)(esp_timer_get_time() / 1000) >= s_toast_until_ms) {
        show(s_toast, false);
        s_toast_until_ms = 0;
    }
}

/* ---- building it ------------------------------------------------------ */

/* CHARGE, ON THE RIM, OUTSIDE EVERYTHING ELSE.
 *
 * A handheld that goes flat mid-sweep with no warning is a tool nobody
 * trusts, and until now the only way to ask was over the console - which
 * is exactly where somebody holding the device is not looking.
 *
 * It sits at r=220, outside the score arc's 206 and the browse rim's 212,
 * so it cannot collide with any page's content, and it spans only the 60
 * degrees at the top where no page draws. Persistent chrome, like the
 * receive-only pip at the bottom: present on every page, owned by none. */
/* AND INSIDE A BOX NO BIGGER THAN THOSE 60 DEGREES.
 *
 * Three pixels of arc across the top of the glass were the dearest thing
 * on every page: 33 to 37 ms of each full redraw, measured on the board,
 * against 47 for painting the whole panel black. An arc is drawn by
 * masking every row of the circle it is part of (see s_h_beam_box), and
 * these two belong to a circle 446 px across. Clipped to the strip they
 * occupy they are paid for as that strip. */
static void charge_build(lv_obj_t *scr)
{
    {
        const int r1 = BATT_R / 2;
        const pr_rect_t b = pr_sector_box((int16_t)(r1 - BATT_W_), (int16_t)r1,
                                          330.0f, 60.0f, BATT_W_ + 2);
        lv_obj_t *box = mk_box(scr);
        lv_obj_set_pos(box, b.x, b.y);
        lv_obj_set_size(box, b.w, b.h);
        s_batt_track = mk_arc(box, BATT_R, BATT_W_, C_TRACK, 100, 240, 60);
        s_batt_fill  = mk_arc(box, BATT_R, BATT_W_, C_DIM,   100, 240, 60);
        lv_obj_set_align(s_batt_track, LV_ALIGN_TOP_LEFT);
        lv_obj_set_align(s_batt_fill, LV_ALIGN_TOP_LEFT);
        lv_obj_set_pos(s_batt_track, PR_CX - r1 - b.x, PR_CY - r1 - b.y);
        lv_obj_set_pos(s_batt_fill, PR_CX - r1 - b.x, PR_CY - r1 - b.y);
    }
    lv_obj_set_style_arc_rounded(s_batt_track, true, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(s_batt_fill, true, LV_PART_INDICATOR);
    show(s_batt_track, false);
    show(s_batt_fill, false);

    /* The reading, in the clear band inside the ring. Small, dim, and silent
     * unless the mode asks or the charge is worth mentioning - see
     * pharos_batt_mode_t. An explicit width because an auto-sized label
     * aligned by its centre grows symmetrically, which is how the first
     * version of this ran over its own arc. */
    s_batt_txt = mk_label(scr, PS_TYPE_MICRO, C_DIM, 0, PS_Y_BATT_HOME, "");
    lv_obj_set_width(s_batt_txt, 120);
    lv_obj_set_style_text_align(s_batt_txt, LV_TEXT_ALIGN_CENTER, 0);
    show(s_batt_txt, false);
}

/* The permanent receive-only tell, on the rim where it is always true.
 * Green, small, and never animated - it is a fact, not an alert. */
static void tell_build(lv_obj_t *scr)
{
    for (unsigned i = 0; i < PAGER_N; i++) {
        const int dx = ((int)i - (PAGER_N / 2)) * PAGER_DX;
        s_pg[i] = mk_surface(scr, 6, 6, dx, PS_Y_TELL, C_DIMMER, LV_OPA_COVER,
                             LV_RADIUS_CIRCLE);
        show(s_pg[i], false);
    }
    s_tell = mk_surface(scr, 10, 10, 0, PS_Y_TELL, PS_GOOD, LV_OPA_COVER,
                        LV_RADIUS_CIRCLE);
    show(s_tell, false);
}

/* THE ONE THING ON THE GLASS THAT NEVER STOPS MOVING.
 *
 * "Is it frozen?" was a real question asked of the old face, because a
 * quiet room produces a completely static screen and a crashed device
 * looks identical to a calm one. This is the answer: a slow breath on the
 * receive-only pip, which is already the one element present on every
 * page. Ten pixels, four seconds, and it never touches the reading - so
 * it costs a rounding error of the frame budget rather than the
 * full-screen shimmer an animated aura would have been. */
static void tell_breathe(void)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_tell);
    lv_anim_set_exec_cb(&a, opa_anim_cb);
    lv_anim_set_values(&a, 255, 90);
    lv_anim_set_duration(&a, PS_MS_BREATH / 2);
    lv_anim_set_reverse_duration(&a, PS_MS_BREATH / 2);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

static void toast_build(lv_obj_t *scr)
{
    s_toast = mk_label(scr, PS_TYPE_LABEL, PS_VOID, 0, 150, "");
    lv_obj_set_style_bg_color(s_toast, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_bg_opa(s_toast, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(s_toast, 10, 0);
    lv_obj_set_style_radius(s_toast, 16, 0);
    lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
}

/* Pharos HUD - hud_widgets.inc
 *
 * THE SMALL TOOLS EVERY PAGE IS BUILT WITH: setters that write only when
 * something changed, the makers of a box, a label, a card and an arc, and
 * the ways a line of text is made to fit round glass.
 *
 * Part of pharos_hud.c, which includes this file: the face is one
 * translation unit split by topic, so every helper here is static and
 * shares the widgets in hud_state.inc. See hud/README.md for the map. */

/* ---- dirty-checked setters -------------------------------------------
 *
 * Lesson 2. Every one of these compares before it writes. */

static void set_text(lv_obj_t *o, const char *s)
{
    if (!o) return;
    if (!s) s = "";
    const char *cur = lv_label_get_text(o);
    if (cur && strcmp(cur, s) == 0) return;
    lv_label_set_text(o, s);
}

/* A line the DEVICE wrote, set with real punctuation. Never a name: see
 * ps_typeset(). The comparison in set_text() is against the typeset string,
 * so a repaint that says the same thing still writes nothing. */
static void set_text_ours(lv_obj_t *o, const char *s)
{
    char buf[160];
    ps_typeset(s ? s : "", buf, sizeof buf);
    set_text(o, buf);
}

/* WRITE A STRING THAT MIGHT NOT FIT.
 *
 * The display contract carries up to 96 characters of advice, and the chord
 * at PS_Y_ACTION is 282 px - about 28 characters at PS_TYPE_LABEL. The
 * remainder does not wrap (lesson 3) and it does not shrink; it runs off the
 * side of a circle, where the glass curvature makes it unreadable before the
 * pixels even stop.
 *
 * So every variable-length string goes through here, which truncates against
 * the REAL chord at the offset it is drawn at and marks the cut with an
 * ellipsis. The bounds checker in tools/render is what found this: five
 * primitives escaped the safe radius on the first LUMEN render, four of them
 * advice lines from the actual engines.
 *
 * Truncating is a last resort, not a licence - an engine whose advice needs
 * cutting should shorten its advice. This stops it looking broken. */
static void set_text_fit_r(lv_obj_t *o, ps_type_t t, int16_t dy, int16_t r,
                           const char *s)
{
    if (!o) return;
    if (!s || !*s) { set_text(o, ""); return; }

    const unsigned cap = ps_capacity(t, dy, r);
    const unsigned len = (unsigned)strlen(s);
    if (cap == 0u) { set_text(o, ""); return; }
    if (len <= cap) { set_text(o, s); return; }

    char buf[128];
    unsigned n = cap < sizeof(buf) - 1u ? cap : (unsigned)sizeof(buf) - 1u;
    if (n > 1u) n -= 1u; /* room for the ellipsis */
    /* Cut on a word boundary when one is close, so the tail is not a
     * fragment of a word - "Preserve the l..." reads as damage. */
    unsigned cut = n;
    while (cut > 0u && cut + 6u > n && s[cut] != ' ') cut--;
    if (cut == 0u) cut = ps_utf8_floor(s, n);
    memcpy(buf, s, cut);
    /* One dot, not three: an ellipsis costs three characters of the very
     * width we are already short of. */
    buf[cut] = '.';
    buf[cut + 1u] = '\0';
    set_text(o, buf);
}

/* The common case: a page with no gauge, so the glass is the only limit. */
static void set_text_fit(lv_obj_t *o, ps_type_t t, int16_t dy, const char *s)
{
    set_text_fit_r(o, t, dy, PR_SAFE_R, s);
}

static void set_fg(lv_obj_t *o, uint32_t rgb)
{
    if (!o) return;
    const lv_color_t want = lv_color_hex(rgb);
    if (lv_color_eq(lv_obj_get_style_text_color(o, LV_PART_MAIN), want)) return;
    lv_obj_set_style_text_color(o, want, 0);
}

static void set_bg(lv_obj_t *o, uint32_t rgb)
{
    if (!o) return;
    /* A card under a finger is wearing its pressed colour (row_press): the
     * comparison below would read that back and undo it on the next paint. */
    if (lv_obj_has_state(o, LV_STATE_PRESSED)) return;
    const lv_color_t want = lv_color_hex(rgb);
    if (lv_color_eq(lv_obj_get_style_bg_color(o, LV_PART_MAIN), want)) return;
    lv_obj_set_style_bg_color(o, want, 0);
}

static void set_arc_rgb(lv_obj_t *o, uint32_t rgb)
{
    if (!o) return;
    const lv_color_t want = lv_color_hex(rgb);
    if (lv_color_eq(lv_obj_get_style_arc_color(o, LV_PART_INDICATOR), want)) return;
    lv_obj_set_style_arc_color(o, want, LV_PART_INDICATOR);
}

static void show(lv_obj_t *o, bool on)
{
    if (!o) return;
    const bool hidden = lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN);
    if (on == !hidden) return;
    if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

/* THE NEEDLE GLIDES.
 *
 * The UI loop hands over a reading ten times a second; setting the arc
 * directly makes it step ten times a second, which is what "not smooth" looks
 * like. LVGL is already awake at the panel's refresh rate, so let it
 * interpolate. The duration is capped: an arc that took a leisurely second to
 * swing up to an alarm would be prettier and later. */
static void arc_anim_cb(void *obj, int32_t v) { lv_arc_set_value((lv_obj_t *)obj, v); }

/* Shared by the breath and by the guide's fingertip. */
static void opa_anim_cb(void *obj, int32_t v)
{
    lv_obj_set_style_bg_opa((lv_obj_t *)obj, (lv_opa_t)v, 0);
}

static void text_opa_anim_cb(void *obj, int32_t v)
{
    lv_obj_set_style_text_opa((lv_obj_t *)obj, (lv_opa_t)v, 0);
}

/* Letter spacing, for the splash's name. One label, once per boot. */
static void track_anim_cb(void *obj, int32_t v)
{
    lv_obj_set_style_text_letter_space((lv_obj_t *)obj, v, 0);
}

/* A PAGE ARRIVES BY FADING ITS OWN HEADLINE UP, AND NOT BY ANY OTHER MEANS.
 *
 * The obvious implementation - animate the page container's opacity - is a
 * trap on this board. LVGL renders any object with opa < COVER into a LAYER,
 * and a layer for a full-screen container is 466*466*2 = 434 KB. There are 49
 * KB of internal DMA RAM free. It would either spill to PSRAM and crawl, or
 * fail outright as ESP_ERR_NO_MEM - which is exactly the "Draw bitmap failed"
 * this project has already been bitten by once.
 *
 * text_opa needs no layer: glyphs are blended straight into the frame with
 * their own alpha. So the transition is carried by two or three labels per
 * page rather than by the whole surface, which is also all the eye follows. */
static void fade_in(lv_obj_t *const *objs, unsigned n)
{
    /* A PAGE THAT ARRIVES IN THE DARK ARRIVES COMPLETE. The panel's own
     * brightness fades it in (pharos_bsp_dip), all of it at once, and a
     * headline fading up behind that is the same job done twice - at the
     * price of heavier frames exactly when the brightness fade needs LVGL
     * free to run it. */
    const bool dark = !(s_fx_off & PHAROS_HUD_FX_DIP);
    for (unsigned i = 0; i < n; i++) {
        if (!objs[i]) continue;
        lv_anim_delete(objs[i], text_opa_anim_cb);
        if (dark) {
            if (lv_obj_get_style_text_opa(objs[i], LV_PART_MAIN) != LV_OPA_COVER) {
                lv_obj_set_style_text_opa(objs[i], LV_OPA_COVER, 0);
            }
            continue;
        }
        lv_obj_set_style_text_opa(objs[i], 0, 0);

        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, objs[i]);
        lv_anim_set_exec_cb(&a, text_opa_anim_cb);
        lv_anim_set_values(&a, 0, 255);
        lv_anim_set_duration(&a, PS_MS_PAGE);
        /* Staggered, so it reads as one movement rather than a flash - but
         * only just: 45 ms each stretched a 260 ms fade to 395 ms of
         * continuous invalidation, and every frame of that competes with the
         * repaint of the page underneath it. */
        lv_anim_set_delay(&a, i * 25u);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_start(&a);
    }
}

/* A PAGE'S HEADING SETTLES IN FROM THE SIDE THE CHANGE CAME FROM.
 *
 * Coming back out of a page and going down into one were the same blink:
 * dark, then light. The whole page cannot slide - a full frame is a tenth
 * of a second of drawing, which is why it is changed in the dark at all -
 * but a heading can: one or two labels on a black ground, moved a few
 * pixels a frame by translate, which lays nothing out again and redraws
 * only where the label was and is.
 *
 * The curve is ph_glide_at(), pure and host-tested; this only keeps time.
 * On a page that arrives in the dark the heading waits, already to one
 * side, for about as long as the dark lasts, so the movement is seen as
 * the light comes up and not spent behind it. The heading is not faded as
 * well: the light is doing that. */
static void glide_cb(void *obj, int32_t t_ms)
{
    const int32_t x = ph_glide_at(s_glide_dir, (uint32_t)(t_ms < 0 ? 0 : t_ms));
    if (lv_obj_get_style_translate_x((lv_obj_t *)obj, LV_PART_MAIN) != x) {
        lv_obj_set_style_translate_x((lv_obj_t *)obj, x, 0);
    }
}

static void glide_in(lv_obj_t *const *objs, unsigned n, int dir, uint32_t delay_ms)
{
    s_glide_dir = (int8_t)(dir < 0 ? -1 : 1);
    for (unsigned i = 0; i < n; i++) {
        if (!objs[i]) continue;
        lv_anim_delete(objs[i], glide_cb);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, objs[i]);
        lv_anim_set_exec_cb(&a, glide_cb);
        lv_anim_set_values(&a, 0, (int32_t)PH_GLIDE_MS);
        lv_anim_set_duration(&a, PH_GLIDE_MS);
        lv_anim_set_delay(&a, delay_ms);
        lv_anim_set_path_cb(&a, lv_anim_path_linear); /* the easing is ph_glide_at's */
        lv_anim_set_early_apply(&a, true);            /* to one side before the dark frame */
        lv_anim_start(&a);
    }
}

static void set_arc_value(lv_obj_t *o, int v)
{
    if (!o) return;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    const int cur = (int)lv_arc_get_value(o);
    if (cur == v) return;

    lv_anim_delete(o, arc_anim_cb);
    int delta = v - cur;
    if (delta < 0) delta = -delta;
    if (delta <= 2) { lv_arc_set_value(o, v); return; }

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, arc_anim_cb);
    lv_anim_set_values(&a, cur, v);
    lv_anim_set_duration(&a, (uint32_t)(delta * PS_MS_MOVE / 100) + 60u);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

/* THE TYPE IS INTER, AND IT IS BUILT HERE RATHER THAN BORROWED.
 *
 * Six sizes made by tools/fonts/build_fonts.py from the two cuts in
 * assets/fonts/inter: the text cut at Medium for everything that is read,
 * the display cut at SemiBold from the title up, where the tighter spacing
 * of a display cut is what makes a large word look set rather than typed.
 * The digits are tabular, so a clock or a percentage does not shuffle
 * sideways as it counts, and each face carries the punctuation a typeset
 * line uses (the middle dot, the dashes, the chevrons) and the three LVGL
 * symbols this file prints.
 *
 * The sizes are the ones the layout has always used and Inter's baseline
 * sits within a pixel of the face it replaced, so no offset in this file
 * moved. It is also narrower at every size, which the fit functions never
 * needed to know: PS_EM_W stays the over-estimate it was written to be. */
LV_FONT_DECLARE(pharos_font_14)
LV_FONT_DECLARE(pharos_font_16)
LV_FONT_DECLARE(pharos_font_20)
LV_FONT_DECLARE(pharos_font_28)
LV_FONT_DECLARE(pharos_font_36)
LV_FONT_DECLARE(pharos_font_48)

static const lv_font_t *font_of(ps_type_t t)
{
    switch (t) {
    case PS_TYPE_MICRO:  return &pharos_font_14;
    case PS_TYPE_LABEL:  return &pharos_font_16;
    case PS_TYPE_BODY:   return &pharos_font_20;
    case PS_TYPE_TITLE:  return &pharos_font_28;
    case PS_TYPE_HERO:   return &pharos_font_36;
    case PS_TYPE_METRIC: return &pharos_font_48;
    default:             return &pharos_font_16;
    }
}

/* ---- builders --------------------------------------------------------- */

/* lv_obj_create() hands back something scrollable, clickable and bordered.
 * Every one of those defaults is wrong here, and the scrollable one is
 * lesson 1. */
static lv_obj_t *mk_box(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_scrollbar_mode(o, LV_SCROLLBAR_MODE_OFF);
    return o;
}

static lv_obj_t *mk_label(lv_obj_t *parent, ps_type_t t, uint32_t rgb,
                          int dx, int dy, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_text_font(l, font_of(t), 0);
    lv_obj_set_style_text_color(l, lv_color_hex(rgb), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP); /* lesson 3 */
    lv_label_set_text(l, text ? text : "");
    lv_obj_align(l, LV_ALIGN_CENTER, dx, dy);
    return l;
}

/* A rounded surface that lifts off the true-black field. This is the one
 * shape LUMEN uses for everything that is a THING - a card, a chip, a
 * button - so the operator learns one affordance instead of five. */
static lv_obj_t *mk_surface(lv_obj_t *parent, int w, int h, int dx, int dy,
                            uint32_t rgb, uint8_t opa, int radius)
{
    lv_obj_t *o = mk_box(parent);
    lv_obj_set_size(o, w, h);
    lv_obj_align(o, LV_ALIGN_CENTER, dx, dy);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(rgb), 0);
    lv_obj_set_style_bg_opa(o, opa, 0);
    return o;
}

/* The mark that says a row opens something: a single guillemet, which is
 * what a chevron is when a typeface draws it. */
#define HUD_CHEVRON "\xE2\x80\xBA"

/* A gauge arc. Emphatically NOT an input: lv_arc is a slider by default and
 * this one reports a confidence score, so being draggable would let a
 * fingertip overwrite a measurement. */
static lv_obj_t *mk_arc(lv_obj_t *parent, int size, int width, uint32_t rgb,
                        int value, int rotation, int span)
{
    lv_obj_t *a = lv_arc_create(parent);
    lv_obj_set_size(a, size, size);
    lv_obj_center(a);
    lv_arc_set_rotation(a, rotation);
    lv_arc_set_bg_angles(a, 0, span);
    lv_arc_set_range(a, 0, 100);
    lv_arc_set_value(a, value);
    lv_arc_set_change_rate(a, 0);
    lv_obj_remove_style(a, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_style_arc_opa(a, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, lv_color_hex(rgb), LV_PART_INDICATOR);
    return a;
}

/* Write a line at the largest step that holds it WHOLE, stepping down the
 * type scale before anything is cut. See ph_fit_line: the alternative is the
 * silent truncation that turned "Broad, spoofed deauth. Preserve the log."
 * into its first sentence and threw away the half that says what to do. */
static void set_line_fit(lv_obj_t *o, int16_t dy, ps_type_t max,
                         ps_type_t min, const char *src)
{
    if (!o) {
        return;
    }
    char buf[96];
    bool whole = false;
    const ps_type_t t = ph_fit_line(src ? src : "", dy, PH_BAND, max, min,
                                    buf, sizeof(buf), &whole);
    /* DIRTY-CHECK THE FONT, WHICH IS LESSON 3 IN THIS FILE AND I BROKE IT.
     *
     * lv_obj_set_style_text_font() invalidates the object whether or not the
     * font is the one already set, exactly as lv_label_set_text() does with
     * an identical string. This ran unconditionally on five labels of every
     * live face, twenty times a second, so a reading that had not changed
     * invalidated five text blocks a frame - and the device went from
     * missing almost no frames to missing a fifth of them.
     *
     * The rule this file already states is that EVERY write is compared
     * against what is there. A new setter is not an exception to it. */
    const lv_font_t *want = font_of(t);
    if (lv_obj_get_style_text_font(o, LV_PART_MAIN) != want) {
        lv_obj_set_style_text_font(o, want, 0);
    }
    set_text(o, buf);
}

/* A PAGE TITLE IS FITTED BY ITS OWN WIDTH, NOT BY A COUNT OF ITS LETTERS.
 *
 * The fit functions allow every character the width of the widest, which is
 * the safe assumption for a line nobody has read in advance. A page's title
 * is three words this file can measure: "Quick settings" is fourteen
 * letters and was set at 16 px under a rule that had room for thirteen at
 * 28, on a page where "What I found" beside it was 28 - and it fits at 28
 * with room to spare, because half its letters are i, t and c.
 *
 * So the title is measured in the real font against the chord at its far
 * edge, at TITLE and then BODY; only if neither holds it does the counting
 * rule take over and cut. A title that has not changed is not measured
 * again: this runs on every repaint. */
#define TITLE_AIR 8
static void set_title_fit(lv_obj_t *o, int16_t dy, const char *src)
{
    if (!o) {
        return;
    }
    if (!src) {
        src = "";
    }
    const char *cur = lv_label_get_text(o);
    if (cur && strcmp(cur, src) == 0) {
        return;
    }
    const int32_t sp = lv_obj_get_style_text_letter_space(o, LV_PART_MAIN);
    for (int t = (int)PS_TYPE_TITLE; t >= (int)PS_TYPE_BODY; t--) {
        const lv_font_t *f = font_of((ps_type_t)t);
        const int16_t px = PS_TYPE_PX[t];
        const int16_t far = (int16_t)((dy < 0) ? dy - px / 2 : dy + px / 2);
        const int32_t room = 2 * ((int32_t)pr_chord_halfwidth(PR_SAFE_R, far) - TITLE_AIR);
        lv_point_t sz;
        lv_text_get_size(&sz, src, f, sp, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (sz.x <= room) {
            if (lv_obj_get_style_text_font(o, LV_PART_MAIN) != f) {
                lv_obj_set_style_text_font(o, f, 0);
            }
            set_text(o, src);
            return;
        }
    }
    set_line_fit(o, dy, PS_TYPE_LABEL, PS_TYPE_LABEL, src);
}

/* The same, for a line the device wrote: fitted in ASCII, where the fit
 * functions count, and set with real punctuation afterwards (which is never
 * wider - see ps_typeset). */
static void set_line_fit_ours(lv_obj_t *o, int16_t dy, ps_type_t max,
                              ps_type_t min, const char *src)
{
    if (!o) {
        return;
    }
    char buf[96];
    bool whole = false;
    const ps_type_t t = ph_fit_line(src ? src : "", dy, PH_BAND, max, min,
                                    buf, sizeof(buf), &whole);
    const lv_font_t *want = font_of(t);
    if (lv_obj_get_style_text_font(o, LV_PART_MAIN) != want) {
        lv_obj_set_style_text_font(o, want, 0);
    }
    set_text_ours(o, buf);
}

/* A LINE TOO LONG FOR ITS PLACE SCROLLS; IT IS NOT CUT.
 *
 * A network name runs to thirty-two characters and the title of a card
 * holds about twenty. Cutting it showed "Deauth: MyVeryLongNetw." - and the
 * part that was cut is the part that tells two networks apart. The line
 * still steps down the type scale first (see set_line_fit); only a string
 * that does not fit at the smallest step is handed to LVGL's own circular
 * scroll, in a box as wide as the glass allows at that height.
 *
 * The box is pinned in both directions for the reason every fixed label in
 * this file is: a label whose size follows its text moves the invalidated
 * region. set_text() compares before it writes, so the scroll is not
 * restarted by a repaint that says the same thing. */
static void set_line_scroll(lv_obj_t *o, int16_t dy, ps_type_t max,
                            ps_type_t min, const char *src)
{
    if (!o) {
        return;
    }
    if (!src) {
        src = "";
    }
    char buf[96];
    bool whole = false;
    const ps_type_t t = ph_fit_line(src, dy, PH_BAND, max, min, buf,
                                    sizeof(buf), &whole);
    const lv_font_t *want = font_of(t);
    if (lv_obj_get_style_text_font(o, LV_PART_MAIN) != want) {
        lv_obj_set_style_text_font(o, want, 0);
    }
    const bool scrolling =
        lv_label_get_long_mode(o) == LV_LABEL_LONG_SCROLL_CIRCULAR;
    if (whole) {
        if (scrolling) {
            lv_label_set_long_mode(o, LV_LABEL_LONG_CLIP);
            lv_obj_set_size(o, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        }
        set_text(o, buf);
        return;
    }
    if (!scrolling) {
        const unsigned cap = ps_capacity(t, dy, PR_SAFE_R);
        lv_obj_set_size(o, ps_text_w(t, cap ? cap : 1u),
                        lv_font_get_line_height(want));
        lv_label_set_long_mode(o, LV_LABEL_LONG_SCROLL_CIRCULAR);
    }
    set_text(o, src);
}

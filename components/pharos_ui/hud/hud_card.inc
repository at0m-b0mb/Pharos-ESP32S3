/* Pharos HUD - hud_card.inc
 *
 * THE CARD: one finding, said properly - the page an alert opens on.
 *
 * Part of pharos_hud.c, which includes this file: the face is one
 * translation unit split by topic, so every helper here is static and
 * shares the widgets in hud_state.inc. See hud/README.md for the map. */

/* ---- CARD ------------------------------------------------------------- */

void pharos_hud_card(const struct pharos_hud_card *c)
{
    if (!s_built || !c) return;
    page_show(PAGE_CARD);
    toast_tick();
    aura_set(c->rgb);

    const ph_mood_t m = (c->mood < PH_MOOD_N) ? (ph_mood_t)c->mood : PH_MOOD_CALM;
    keeper_mood(s_c_keeper, PH_KEEPER_VIEW_CARD, PAGE_CARD, m);
    set_line_fit(s_c_kicker, PH_CARD_KICKER_Y, PS_TYPE_LABEL, PS_TYPE_MICRO,
                 c->kicker ? c->kicker : "");
    set_fg(s_c_kicker, c->rgb);
    {
        unsigned len = 0;
        while (c->kicker && c->kicker[len]) len++;
        const int w = ps_text_w(PS_TYPE_LABEL, len) + 28;
        if (lv_obj_get_width(s_c_pill) != w) {
            lv_obj_set_width(s_c_pill, w);
            lv_obj_align(s_c_pill, LV_ALIGN_CENTER, 0, PH_CARD_KICKER_Y);
        }
        set_bg(s_c_pill, ps_tint(c->rgb, 22));
    }
    set_line_scroll(s_c_title, PH_CARD_TITLE_Y, PS_TYPE_TITLE, PS_TYPE_LABEL,
                    c->title ? c->title : "");
    /* This line is the device's own words, except when it is "on <network>,
     * channel 6": a name is drawn as it was heard, and a network called
     * "Bob's - 5G" is not ours to give a better apostrophe. The page that
     * composed the line knows which it is. */
    if (c->when_heard) {
        set_line_fit(s_c_when, PH_CARD_WHEN_Y, PS_TYPE_MICRO, PS_TYPE_MICRO,
                     c->when ? c->when : "");
    } else {
        set_line_fit_ours(s_c_when, PH_CARD_WHEN_Y, PS_TYPE_MICRO, PS_TYPE_MICRO,
                          c->when ? c->when : "");
    }

    /* MORE TO SAY THAN FOUR LINES HOLD: THE TEXT TURNS ITS OWN PAGE.
     *
     * The engines write advice up to 256 characters and the card has room
     * for about a hundred. The rest used to be cut with a dot, and the page
     * that held the whole of it was a second screen nobody knew was there.
     * The block now wraps the whole sentence and shows it four lines at a
     * time, seven seconds a page - long enough to read a full page twice -
     * with "..." closing a page that has another behind it. */
    static char lines[CARD_PAGES * CARD_LINES][CARD_CAP + 4];
    const unsigned n = ps_wrap_even(c->explain ? c->explain : "", CARD_CAP,
                                    &lines[0][0], CARD_PAGES * CARD_LINES,
                                    (unsigned)sizeof lines[0]);
    const unsigned pages = n ? (n + CARD_LINES - 1u) / CARD_LINES : 1u;
    /* The pages share the lines evenly. Five lines used to turn as four and
     * one, and the second page was "manage it." alone on the glass, which
     * reads as a broken screen; three and two reads as a sentence. */
    const unsigned per = n ? (n + pages - 1u) / pages : CARD_LINES;
    /* Counted from when THIS text went up (or came back after a second
     * away), not from boot: a card could open on its second page, or turn
     * half a second after it appeared. */
    static uint32_t s_text_from, s_text_seen, s_text_key;
    uint32_t key = 2166136261u;
    for (const char *p = c->explain ? c->explain : ""; *p; p++) {
        key = (key ^ (uint8_t)*p) * 16777619u;
    }
    for (const char *p = c->title ? c->title : ""; *p; p++) {
        key = (key ^ (uint8_t)*p) * 16777619u;
    }
    const uint32_t tick = lv_tick_get();
    if (key != s_text_key || tick - s_text_seen > 1000u) {
        s_text_key = key;
        s_text_from = tick;
    }
    s_text_seen = tick;
    const unsigned page = ph_card_page(tick - s_text_from, CARD_PAGE_MS, pages);
    for (unsigned i = 0; i < CARD_LINES; i++) {
        const unsigned at = page * per + i;
        if (i >= per || at >= n) {
            set_text(s_c_line[i], "");
            continue;
        }
        if (i == per - 1u && page + 1u < pages) {
            /* A page that ends on a full stop and has another behind it
             * was drawn "radio...." - the sentence's own stop and then the
             * mark for more. The mark replaces the stop. */
            char more[CARD_CAP + 8];
            size_t ln = strlen(lines[at]);
            while (ln && (lines[at][ln - 1] == '.' || lines[at][ln - 1] == ' ')) ln--;
            snprintf(more, sizeof more, "%.*s\xE2\x80\xA6", (int)ln, lines[at]);
            set_text(s_c_line[i], more);
        } else {
            set_text(s_c_line[i], lines[at]);
        }
    }
    const bool act = c->action && c->action[0];
    set_line_fit_ours(s_c_hint, PH_CARD_HINT_Y, PS_TYPE_MICRO, PS_TYPE_MICRO,
                      (!act && c->hint) ? c->hint : "");
    show(s_c_act, act);
    show(s_c_act_txt, act);
    show(s_zone_act, act);
    if (act) {
        set_text(s_c_act_txt, c->action);
        set_bg(s_c_act, C_ACCENT);
    }

    /* THE THING ITSELF, at the keeper's side: a camera, glasses, a drone, a
     * tag, hacking hardware - the Blender prop when the kind has one, else
     * the stroke glyph, drawn by the live face's identity renderer with the
     * same anchoring (see that note). Never both. */
    const lv_image_dsc_t *prop = pharos_prop_image((ph_prop_t)c->prop);
    if (prop) {
        if (c->prop != s_c_prop_kind) {
            s_c_prop_kind = c->prop;
            lv_image_set_src(s_c_prop, prop);
        }
        show(s_c_prop, true);
    } else {
        show(s_c_prop, false);
    }
    const ph_glyph_t *g = prop ? NULL : (const ph_glyph_t *)c->glyph;
    for (unsigned i = 0; i < PH_GLYPH_MAX; i++) {
        int16_t x0, y0, x1, y1;
        if (!g || !ph_glyph_stroke(g, i, 98, (int16_t)(PH_CARD_KEEPER_Y + 30),
                                   PH_GLYPH_SIZE + 10, &x0, &y0, &x1, &y1)) {
            show(s_c_glyph[i], false);
            continue;
        }
        const int16_t ax = (int16_t)(x0 < x1 ? x0 : x1);
        const int16_t ay = (int16_t)(y0 < y1 ? y0 : y1);
        const int16_t bw = (int16_t)(x0 < x1 ? x1 - x0 : x0 - x1);
        const int16_t bh = (int16_t)(y0 < y1 ? y1 - y0 : y0 - y1);
        s_c_glyph_pts[i][0].x = x0 - ax;
        s_c_glyph_pts[i][0].y = y0 - ay;
        s_c_glyph_pts[i][1].x = x1 - ax;
        s_c_glyph_pts[i][1].y = y1 - ay;
        lv_line_set_points(s_c_glyph[i], s_c_glyph_pts[i], 2);
        lv_obj_set_style_line_color(s_c_glyph[i], lv_color_hex(c->rgb), 0);
        lv_obj_set_size(s_c_glyph[i], (int16_t)(bw + 1), (int16_t)(bh + 1));
        lv_obj_align(s_c_glyph[i], LV_ALIGN_CENTER,
                     (int16_t)(ax + bw / 2), (int16_t)(ay + bh / 2));
        show(s_c_glyph[i], true);
    }
}

/* ---- building it ------------------------------------------------------ */

static void card_build(void)
{
    lv_obj_t *p = s_page[PAGE_CARD];
    s_c_keeper = lv_image_create(p);
    lv_obj_remove_flag(s_c_keeper, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_c_keeper, LV_OBJ_FLAG_CLICKABLE);
    pharos_keeper_show(s_c_keeper, PH_KEEPER_VIEW_CARD, PH_MOOD_ALARM);
    lv_obj_align(s_c_keeper, LV_ALIGN_CENTER, 0, PH_CARD_KEEPER_Y);
    float_start(s_c_keeper);
    /* The kind of thing, on a tinted pill - the same chip the list's
     * cards use, so a card and its row read as the same object. */
    s_c_pill   = mk_surface(p, 120, 26, 0, PH_CARD_KICKER_Y, C_TRACK2,
                            LV_OPA_COVER, 13);
    s_c_kicker = mk_label(p, PS_TYPE_LABEL, PS_BAD, 0, PH_CARD_KICKER_Y, "");
    s_c_title  = mk_label(p, PS_TYPE_TITLE, C_TEXT, 0, PH_CARD_TITLE_Y, "");
    s_c_when   = mk_label(p, PS_TYPE_MICRO, C_DIM,  0, PH_CARD_WHEN_Y, "");
    for (unsigned i = 0; i < CARD_LINES; i++) {
        s_c_line[i] = mk_label(p, PS_TYPE_LABEL, C_TEXT, 0,
                               PH_CARD_TEXT_Y + (int)i * CARD_STEP, "");
    }
    s_c_hint = mk_label(p, PS_TYPE_MICRO, C_DIMMER, 0, PH_CARD_HINT_Y, "");
    /* The one thing you can DO from a card, as a drawn button in the
     * hint's place - a control is a pill, a hint is a line of text, and
     * the two never share the spot. The touch zone is the live face's
     * own (s_zone_act), so the press arrives as PHAROS_NAV_ACTION. */
    s_c_act = mk_surface(p, 190, 34, 0, PH_CARD_HINT_Y - 4, C_ACCENT,
                         LV_OPA_COVER, 17);
    s_c_act_txt = mk_label(p, PS_TYPE_LABEL, PS_VOID, 0, PH_CARD_HINT_Y - 4, "");
    show(s_c_act, false);
    show(s_c_act_txt, false);
    /* The thing itself, rendered: an image beside the keeper, floating
     * with it. Hidden until a card names a kind that has a prop. */
    s_c_prop = lv_image_create(p);
    lv_obj_remove_flag(s_c_prop, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_c_prop, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(s_c_prop, PH_PROP_W, PH_PROP_H);
    lv_obj_align(s_c_prop, LV_ALIGN_CENTER, PH_CARD_PROP_X, PH_CARD_PROP_Y);
    show(s_c_prop, false);
    s_c_prop_kind = 0;
    for (unsigned i = 0; i < PH_GLYPH_MAX; i++) {
        lv_obj_t *o = lv_line_create(p);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_line_width(o, 3, 0);
        lv_obj_set_style_line_rounded(o, true, 0);
        s_c_glyph_pts[i][0].x = 0; s_c_glyph_pts[i][0].y = 0;
        s_c_glyph_pts[i][1].x = 0; s_c_glyph_pts[i][1].y = 0;
        lv_line_set_points(o, s_c_glyph_pts[i], 2);
        show(o, false);
        s_c_glyph[i] = o;
    }
}

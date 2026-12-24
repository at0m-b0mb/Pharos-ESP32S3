/* Pharos HUD - hud_home.inc
 *
 * HOME: the ring of watches, the beam that sweeps to whichever holds the
 * radio, and the sentence in the middle.
 *
 * Part of pharos_hud.c, which includes this file: the face is one
 * translation unit split by topic, so every helper here is static and
 * shares the widgets in hud_state.inc. See hud/README.md for the map. */

/* ---- the beam, moving --------------------------------------------------
 *
 * All three of these hang off the HOME page object, so tearing the face down
 * for a theme change takes them with it; each is told apart by its callback.
 * None of them changes a style on anything large: the sweep moves arc ends,
 * which repaints the slivers they pass through, and the other two touch one
 * dot. See ph_beam_width() for why that is the rule. */

/* MOVING AN ARC BACKWARDS, WITHOUT REPAINTING THE WORLD.
 *
 * lv_arc_set_angles() sets the end and then the start. Going forwards that
 * is right: the arc grows at the front, then lets go at the back, and LVGL
 * repaints the two slivers. Going BACKWARDS the same order leaves the end
 * behind the start for the moment between the two calls - an arc that runs
 * nearly all the way round - and LVGL, seeing the length change by more than
 * half a turn, gives up and invalidates the whole object. For these arcs
 * that is the whole screen.
 *
 * The beam goes backwards once a lap, from the last watch over the top to
 * the first, and the frame gauge showed it: one frame of about 315 ms every
 * lap, on every one of the sweep's steps, and five paints missed while it
 * was drawn (measured 2026-12-03; with every effect off it was still there,
 * as a single jump). So the end that leads is moved first, whichever it is,
 * and the arc is never inside-out. A jump of more than half a turn still
 * repaints everything; nothing here makes one except the first placement. */
static void arc_move(lv_obj_t *arc, int a0, int w)
{
    int d = a0 - (int)lv_arc_get_angle_start(arc);
    while (d > 180) d -= 360;
    while (d < -180) d += 360;
    if (d < 0) {
        lv_arc_set_start_angle(arc, a0);
        lv_arc_set_end_angle(arc, a0 + w);
    } else {
        lv_arc_set_end_angle(arc, a0 + w);
        lv_arc_set_start_angle(arc, a0);
    }
}

static void beam_place(float from_deg, float to_deg, uint32_t t_ms)
{
    const int deg = (int)(ph_beam_between(from_deg, to_deg, t_ms) + 0.5f);
    /* ph_beam_width() asks only whether the beam is going anywhere. */
    const unsigned going = (from_deg != to_deg) ? 1u : 0u;
    /* The boxes first, so that everything the spans then invalidate is
     * measured from where they now are. */
    bool moved = false;
    for (unsigned i = 0; i < HOME_BEAM_BANDS; i++) {
        if (!s_h_beam_box[i] || !s_h_beam[i]) continue;
        const int w = (int)ph_beam_width(k_beam_deg[i], 0, going, t_ms);
        const pr_rect_t r = pr_sector_box(HOME_BEAM_R0, HOME_BEAM_R1,
                                          (float)(deg - w / 2), (float)w,
                                          HOME_BEAM_PAD);
        if (r.x == s_h_beam_rect[i].x && r.y == s_h_beam_rect[i].y &&
            r.w == s_h_beam_rect[i].w && r.h == s_h_beam_rect[i].h) {
            continue;
        }
        s_h_beam_rect[i] = r;
        lv_obj_set_pos(s_h_beam_box[i], r.x, r.y);
        lv_obj_set_size(s_h_beam_box[i], r.w, r.h);
        lv_obj_set_pos(s_h_beam[i], PR_CX - HOME_BEAM_R1 - r.x,
                       PR_CY - HOME_BEAM_R1 - r.y);
        moved = true;
    }
    if (moved) {
        lv_obj_update_layout(s_page[PAGE_HOME]);
    }
    for (unsigned i = 0; i < HOME_BEAM_BANDS; i++) {
        if (!s_h_beam[i]) continue;
        /* lv_arc angles run from 3 o'clock; pharos bearings run from 12.
         * Ninety degrees between two conventions is the single easiest
         * mistake to make on this panel and it has been made twice. */
        /* Each span is centred on the same bearing and differs only in how
         * wide it is, so they nest and the overlap is what makes the core
         * bright. */
        const int w = (int)ph_beam_width(k_beam_deg[i], 0, going, t_ms);
        int a0 = (deg - 90 - w / 2) % 360;
        if (a0 < 0) a0 += 360;
        arc_move(s_h_beam[i], a0, w);
    }
}

static void beam_sweep_cb(void *obj, int32_t v)
{
    (void)obj;
    if (s_h_beam_at < 0 || s_h_beam_n == 0) return;
    beam_place(s_h_beam_deg_from, s_h_beam_deg_to, (uint32_t)v);
}

/* ---- the ticks ---------------------------------------------------------
 *
 * DRAW ONE BAR, AND ONLY IF IT CHANGED. `was` is what the line is showing;
 * a line told the same points again repaints all the same. The ink runs
 * from radius r0 to r1 with its round ends included (ph_tick_bar), and a
 * line's round end reaches half its width past its point, so the points
 * stand that far inside. */
static void bar_put(lv_obj_t *o, lv_point_precise_t *pt, home_bar_t *was,
                    float deg, int16_t r0, int16_t r1, uint8_t w)
{
    if (!o) return;
    const pr_point_t a = pr_polar((int16_t)(r0 + w / 2), deg);
    const pr_point_t b = pr_polar((int16_t)(r1 - w / 2), deg);
    if (was->set && was->x0 == a.x && was->y0 == a.y && was->x1 == b.x &&
        was->y1 == b.y && was->w == w) {
        return;
    }
    *was = (home_bar_t){ a.x, a.y, b.x, b.y, w, true };
    const int16_t ax = (int16_t)(a.x < b.x ? a.x : b.x);
    const int16_t ay = (int16_t)(a.y < b.y ? a.y : b.y);
    pt[0].x = a.x - ax;
    pt[0].y = a.y - ay;
    pt[1].x = b.x - ax;
    pt[1].y = b.y - ay;
    lv_line_set_points(o, pt, 2);
    /* A size of its own, as the card's glyph lines have: a bar that stands
     * straight up has points with no width between them, and an object
     * nothing wide is one the refresh may pass over. */
    lv_obj_set_size(o, (int32_t)(a.x < b.x ? b.x - a.x : a.x - b.x) + 1,
                    (int32_t)(a.y < b.y ? b.y - a.y : a.y - b.y) + 1);
    lv_obj_set_pos(o, ax, ay);
    if (lv_obj_get_style_line_width(o, LV_PART_MAIN) != (int32_t)w) {
        lv_obj_set_style_line_width(o, (int32_t)w, 0);
    }
}

static void line_ink(lv_obj_t *o, uint32_t rgb, lv_opa_t opa)
{
    if (!o) return;
    const lv_color_t want = lv_color_hex(rgb);
    if (!lv_color_eq(lv_obj_get_style_line_color(o, LV_PART_MAIN), want)) {
        lv_obj_set_style_line_color(o, want, 0);
    }
    if (lv_obj_get_style_line_opa(o, LV_PART_MAIN) != opa) {
        lv_obj_set_style_line_opa(o, opa, 0);
    }
}

/* What a tick is drawn in. The four readings are the face's own four
 * colours. One still waiting its turn is the rim's own unlit colour: a
 * shade off the arc it stands in, so that it can be seen to be there and
 * says nothing. ONE THAT COULD NOT HEAR IS NEITHER: it is the page's dim
 * ink, on a stub (ph_tick_bar), and never the green of "looked and found
 * nothing". */
static uint32_t home_tick_colour(uint8_t kind)
{
    switch (kind) {
    case PH_TICK_QUIET:   return PS_GOOD;
    case PH_TICK_NOTED:   return PS_WARN;
    case PH_TICK_FINDING: return PS_HIGH;
    case PH_TICK_ALARM:   return PS_BAD;
    case PH_TICK_DEAF:    return C_DIM;
    default:              return C_RIM;
    }
}

/* The tick of the check holding the radio, at the size it has got to.
 * Called when that size changes; the paint does every other tick. */
static void home_live_shape(void)
{
    if (s_h_beam_at < 0 || (unsigned)s_h_beam_at >= s_h_ticks ||
        s_h_beam_at >= PH_TICK_MAX) {
        return;
    }
    const unsigned i = (unsigned)s_h_beam_at;
    int16_t r0 = 0, r1 = 0;
    uint8_t w = 0;
    ph_tick_bar(s_h_tick_kind[i], s_h_grown, &r0, &r1, &w);
    bar_put(s_h_tick[i], s_h_tick_pt[i], &s_h_tick_was[i], s_h_tick_at[i], r0, r1, w);
}

/* The tick of the watch that has just been handed the radio grows as the
 * beam reaches it. Outward only: inward is where the words are. */
static void dot_pop_cb(void *obj, int32_t v)
{
    (void)obj;
    s_h_grown = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    home_live_shape();
}

/* THE PING: a wider, fainter copy of the listening tick that swells and
 * fades. It was a ring leaving a dot; a tick has no ring, so it is the
 * tick's own shape, drawn under it. One small line, the same clock. */
static void ping_cb(void *obj, int32_t v)
{
    if (!s_h_ping) return;
    const bool live = s_h_beam_at >= 0 && (unsigned)s_h_beam_at < s_h_ticks &&
                      s_h_beam_at < PH_TICK_MAX;
    /* Not while the beam is in transit: the ping would leave a tick the
     * beam has not reached yet. */
    const bool moving = lv_anim_get(obj, beam_sweep_cb) != NULL ||
                        (s_fx_off & PHAROS_HUD_FX_PING) != 0u;
    const lv_opa_t opa = (!live || moving) ? 0 : (lv_opa_t)ph_ping_opa((uint32_t)v);
    if (opa == 0) {
        show(s_h_ping, false);
        return;
    }
    const unsigned i = (unsigned)s_h_beam_at;
    const int pad = (int)ph_ping_pad((uint32_t)v);
    int16_t r0 = 0, r1 = 0;
    uint8_t w = 0;
    ph_tick_bar(s_h_tick_kind[i], s_h_grown, &r0, &r1, &w);
    /* Wider by the pad on each side, and no longer: outward it would leave
     * the glass and inward it would reach the words. Never as wide as it is
     * long, for the reason a tick is not (ph_tick_bar). */
    const int most = (int)(r1 - r0) - 1;
    bar_put(s_h_ping, s_h_ping_pt, &s_h_ping_was, s_h_tick_at[i], r0, r1,
            (uint8_t)((int)w + 2 * pad > most ? most : (int)w + 2 * pad));
    line_ink(s_h_ping, home_tick_colour(s_h_tick_kind[i]), opa);
    show(s_h_ping, true);
}

static void ping_start(lv_obj_t *page)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, page);
    lv_anim_set_exec_cb(&a, ping_cb);
    lv_anim_set_values(&a, 0, (int32_t)PH_PING_MS);
    lv_anim_set_duration(&a, PH_PING_MS);
    lv_anim_set_repeat_delay(&a, PH_PING_REST_MS);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}

/* Aim the beam at the bearing `to`. With somewhere to come from it sweeps
 * there; with nowhere (first paint, a rebuilt face, a rim whose ticks have
 * moved) it is simply put there, at rest. */
static void beam_aim(lv_obj_t *page, bool swept, float from, float to)
{
    lv_anim_delete(page, beam_sweep_cb);
    lv_anim_delete(page, dot_pop_cb);
    s_h_beam_deg_to = to;
    if (!swept || from == to || (s_fx_off & PHAROS_HUD_FX_SWEEP) != 0u) {
        s_h_beam_deg_from = to;
        s_h_grown = 255;
        home_live_shape();
        beam_place(to, to, 0);
        return;
    }
    s_h_beam_deg_from = from;
    s_h_beam_tick = lv_tick_get();
    s_h_beam_swept = true;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, page);
    lv_anim_set_exec_cb(&a, beam_sweep_cb);
    /* Linear in time: ph_beam_between() does the easing itself, and is the
     * function the host suite holds to the ticks. */
    lv_anim_set_values(&a, 0, (int32_t)PH_BEAM_SWEEP_MS);
    lv_anim_set_duration(&a, PH_BEAM_SWEEP_MS);
    lv_anim_start(&a);

    if (s_fx_off & PHAROS_HUD_FX_POP) {
        s_h_grown = 255;
        home_live_shape();
        return;
    }
    /* At rest until the beam is nearly there, then out to its long shape.
     * Starting the animation puts it at rest now. */
    lv_anim_init(&a);
    lv_anim_set_var(&a, page);
    lv_anim_set_exec_cb(&a, dot_pop_cb);
    lv_anim_set_values(&a, 0, 255);
    lv_anim_set_delay(&a, PH_BEAM_SWEEP_MS - 140u);
    lv_anim_set_duration(&a, 300);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

/* ---- HOME ------------------------------------------------------------- */

/* ONE GEOMETRY. The rim asks ph_tick_deg() for where a tick is drawn,
 * where the beam points and what a press on it opens, and the names ask
 * ph_light_name_at(). Two copies of one geometry is a bug waiting for
 * somebody to edit one of them - and somebody did, once: the beam moved
 * and the dots stayed. */
static uint32_t home_dot_colour(uint8_t st)
{
    /* The face's own four levels, mapped by the caller from the ring's
     * states (which also have "not listened yet"): 0 quiet, 1 noted,
     * 2 finding, 3 alarm, anything else = no reading, drawn as bare track. */
    switch (st) {
    case 0:  return PS_GOOD;
    case 1:  return PS_WARN;
    case 2:  return PS_HIGH;
    case 3:  return PS_BAD;
    default: return C_TRACK;
    }
}

void pharos_hud_home(const struct pharos_hud_home *h)
{
    if (!s_built || !h) return;
    page_show(PAGE_HOME);
    toast_tick();

    unsigned n = h->n;
    if (n > (unsigned)PH_GROUP_N) n = (unsigned)PH_GROUP_N;
    s_h_n = n;

    /* THE FOUR NAMES, one under each arc.
     *
     * Where each goes is ph_light_name_at(), pure and host-tested against
     * the ticks, the keeper and the verdict word. Faded with the freshest
     * reading that says the worst its question has to say, because a name
     * at full strength over forty-second-old readings would claim they are
     * live. The one whose check has the radio is lit. */
    for (unsigned i = 0; i < (unsigned)PH_GROUP_N; i++) {
        const bool draw_name = i < n && h->label_on[i] && h->label[i] && h->label[i][0];
        show(s_h_name[i], draw_name);
        if (!draw_name) continue;
        const bool active = ((int)i == h->active);
        const uint8_t f = h->fade[i];
        uint8_t opa = (f >= 3u) ? 64u : (uint8_t)(255u - f * 60u);
        if (active) opa = 255u;
        int16_t ndx = 0, ndy = 0;
        ph_light_name_at(i, n, &ndx, &ndy);
        /* Truncated to what the geometry can place; the full name is on
         * the browse card and the live face. See PD_RING_NAME_MAX. */
        char nm[PD_RING_NAME_MAX + 1];
        unsigned k = 0;
        while (k < PD_RING_NAME_MAX && h->label[i][k]) {
            nm[k] = h->label[i][k];
            k++;
        }
        nm[k] = '\0';
        set_text(s_h_name[i], nm);
        lv_obj_align(s_h_name[i], LV_ALIGN_CENTER, ndx, ndy);
        set_fg(s_h_name[i], active ? C_ACCENT : C_DIMMER);
        if (lv_obj_get_style_text_opa(s_h_name[i], LV_PART_MAIN) != opa) {
            lv_obj_set_style_text_opa(s_h_name[i], opa, 0);
        }
    }

    /* THE TICKS. One per armed check, each on its own question's arc and
     * each saying what its own check last said: its colour is the reading,
     * its OPACITY is how long ago, because there is one radio and the
     * checks take turns. A rim that drew a forty-second-old reading in the
     * same ink as a live one would be claiming twenty receivers this device
     * does not have. */
    unsigned nt = h->ticks;
    if (nt > (unsigned)PH_TICK_MAX) nt = (unsigned)PH_TICK_MAX;
    unsigned per[PH_GROUP_N] = { 0 }, at[PH_GROUP_N] = { 0 };
    for (unsigned i = 0; i < nt; i++) {
        if (h->tick_group[i] < (unsigned)PH_GROUP_N) per[h->tick_group[i]]++;
    }
    const int live = (h->tick_live >= 0 && (unsigned)h->tick_live < nt &&
                      h->tick_group[h->tick_live] < (unsigned)PH_GROUP_N)
                         ? h->tick_live : -1;
    s_h_ticks = nt;
    /* Each can be taken off the glass from the console (`screen fx`), so
     * that what it costs to draw is measured on the board and not argued. */
    for (unsigned g = 0; g < (unsigned)PH_GROUP_N; g++) {
        show(s_h_arc[g], (s_fx_off & PHAROS_HUD_FX_ARCS) == 0u);
    }
    for (unsigned i = 0; i < (unsigned)PH_TICK_MAX; i++) {
        if (i >= nt || h->tick_group[i] >= (unsigned)PH_GROUP_N ||
            (s_fx_off & PHAROS_HUD_FX_TICKS) != 0u) {
            show(s_h_tick[i], false);
            continue;
        }
        const ph_group_t g = (ph_group_t)h->tick_group[i];
        const uint8_t kind = h->tick_state[i];
        const bool active = ((int)i == live);
        s_h_tick_at[i] = ph_tick_deg(g, at[g]++, per[g]);
        s_h_tick_kind[i] = kind;
        /* The check being handed the radio stays at rest until the beam
         * gets there, then grows: s_h_grown is that, and the beam's
         * business. A hand-over this paint has not been told about yet (the
         * beam is aimed further down) draws one frame at rest, never at the
         * last check's size. */
        int16_t r0 = 0, r1 = 0;
        uint8_t w = 0;
        ph_tick_bar(kind, (active && live == s_h_beam_at) ? s_h_grown : 0, &r0, &r1, &w);
        bar_put(s_h_tick[i], s_h_tick_pt[i], &s_h_tick_was[i], s_h_tick_at[i], r0, r1, w);
        /* fade 0 = fresh. Never below 25%: a tick that faded to nothing
         * would read as "this check is gone" rather than "not looked at
         * lately". One still waiting has no reading to age: it is drawn
         * at full strength, so that it can be seen to be there. */
        const uint8_t f = h->tick_fade[i];
        lv_opa_t opa = (f >= 3u) ? 64u : (lv_opa_t)(255u - f * 60u);
        if (active || kind == PH_TICK_WAITING || kind >= PH_TICK_N) opa = 255u;
        line_ink(s_h_tick[i], home_tick_colour(kind), opa);
        show(s_h_tick[i], true);
    }

    const uint32_t rgb = ps_alert_colour(h->worst_state);
    aura_set(rgb);

    /* THE BEAM, swept to the tick of the check holding the radio.
     *
     * The ticks say what each check last found; only this says which one is
     * listening NOW. Repositioned just when that changes - the arcs are
     * otherwise untouched, so a steady screen invalidates nothing.
     *
     * It stays inside the ticks on purpose. An earlier version reached past
     * the ring and lit every watch it crossed, which reads as six detectors
     * reporting at once - the exact claim the fading exists to avoid
     * making. */
    /* The bearing depends on how many ticks share the arc as well as which
     * one is live: arming a check moves its neighbours, and the beam with
     * them. */
    const float want = (live >= 0) ? s_h_tick_at[live] : 0.0f;
    if (live != s_h_beam_at || nt != s_h_beam_n ||
        (live >= 0 && want != s_h_beam_deg_to)) {
        /* IT SWEEPS THERE, from the tick it was on. A rim whose ticks have
         * changed number has moved them, and a beam that was off has
         * nowhere to come from; those two are simply placed. */
        const bool swept = (nt == s_h_beam_n && s_h_beam_at >= 0);
        const float from = s_h_beam_deg_to;
        s_h_beam_at = live;
        s_h_beam_n = nt;
        for (unsigned i = 0; i < HOME_BEAM_BANDS; i++) {
            show(s_h_beam[i], live >= 0);
        }
        if (live >= 0) {
            beam_aim(s_page[PAGE_HOME], swept, from, want);
        } else {
            lv_anim_delete(s_page[PAGE_HOME], beam_sweep_cb);
            lv_anim_delete(s_page[PAGE_HOME], dot_pop_cb);
            show(s_h_ping, false);
        }
    }
    for (unsigned i = 0; i < HOME_BEAM_BANDS; i++) {
        /* Bright at the lamp, almost gone at the rim. Same rule as above:
         * the colour is dirty-checked inside set_arc_rgb and the opacity
         * has to be, or three arcs invalidate themselves every frame for a
         * value that only changes when the verdict does. */
        set_arc_rgb(s_h_beam[i], rgb);
        if (lv_obj_get_style_arc_opa(s_h_beam[i], LV_PART_INDICATOR) !=
            (lv_opa_t)k_beam_opa[i]) {
            lv_obj_set_style_arc_opa(s_h_beam[i], (lv_opa_t)k_beam_opa[i],
                                     LV_PART_INDICATOR);
        }
    }

    set_text(s_h_clock, h->clock);
    if (h->mood < PH_MOOD_N) {
        keeper_mood(s_h_keeper, PH_KEEPER_VIEW_HOME, PAGE_HOME, (ph_mood_t)h->mood);
    }

    set_line_fit(s_h_word, PH_HOME_WORD_Y, PS_TYPE_HERO, PS_TYPE_BODY, h->headline);
    set_fg(s_h_word, (h->worst_state == 0) ? C_TEXT : rgb);
    /* WHAT THE KEEPER SAYS: what is going on, then what to do about it. */
    set_line_fit(s_h_plain, PH_HOME_SAY1_Y, PS_TYPE_LABEL, PS_TYPE_MICRO,
                 h->plain ? h->plain : "");
    set_line_fit(s_h_sub, PH_HOME_SAY2_Y, PS_TYPE_LABEL, PS_TYPE_MICRO,
                 h->sub ? h->sub : "");
    set_fg(s_h_sub, (h->worst_state == 0) ? C_DIM : rgb);
    for (unsigned i = 0; i < 6; i++) {
        show(s_h_tally_n[i], false);
    }
    set_line_fit(s_h_count, PH_HOME_COUNT_Y, PS_TYPE_MICRO, PS_TYPE_MICRO,
                 h->counts ? h->counts : "");

}

int pharos_hud_home_hit(int16_t x, int16_t y)
{
    if (!s_built || s_h_n == 0) return -1;
    /* THE ARC IS THE BUTTON, and ph_arc_hit() is the same function the
     * ticks are placed by, so the thing you press is the thing you saw. On
     * the arc or outside it, a little way in for a fingertip, and no
     * further: inside that is still the edge that means "next place". */
    const int arc = ph_arc_hit((int16_t)(x - PR_CX), (int16_t)(y - PR_CY));
    if (arc >= 0 && (unsigned)arc < s_h_n) return arc;
    for (unsigned i = 0; i < s_h_n && i < (unsigned)PH_GROUP_N; i++) {
        /* ...and its NAME is the button too: somebody reads "TOOLS" and
         * presses the word. Same position rule the paint used. */
        if (s_h_name[i] && !lv_obj_has_flag(s_h_name[i], LV_OBJ_FLAG_HIDDEN)) {
            int16_t ndx = 0, ndy = 0;
            ph_light_name_at(i, s_h_n, &ndx, &ndy);
            const int ax = (int)x - (PR_CX + ndx), ay = (int)y - (PR_CY + ndy);
            if (ax >= -44 && ax <= 44 && ay >= -22 && ay <= 22) return (int)i;
        }
    }
    return -1;
}

/* ---- building it ------------------------------------------------------ */

/* THE LABELS ARE GONE, AND THAT IS THE FIX.
 *
 * The old ring wrote a name beside every dot. Fourteen names do not fit
 * on a 466 px circle at any radius - the capacity function said twelve -
 * so names were being drawn through the headline, and the workaround was
 * a rule about which ones were "worth naming". Twenty-one lenses made
 * that worse.
 *
 * The names were never the point. The question HOME answers is "is
 * anything wrong", and for that a ring of coloured dots is complete: you
 * count the ones that are not green. Which watch is which matters only
 * once you have decided to look, and then it is one name in the middle -
 * always legible, never clipped, because there is only ever one.
 *
 * Removing the labels removed the clipping bug, the capacity rule and the
 * staggered-radius machinery all at once. */
static void home_build(void)
{
    lv_obj_t *p = s_page[PAGE_HOME];
    /* THE TRACK IS THE SAME WEIGHT AS THE SCORE.
     *
     * It was 6 px of near-black under a 14 px bright arc, so a low
     * reading - QUIET at 12 - drew a lone stub at the bottom left with
     * nothing behind it, and read as a rendering fault rather than as a
     * small number. A gauge needs a visible channel for the needle to
     * fill; that is what makes 12 look like 12 out of 100. */
    /* NO SCORE ARC ON HOME.
     *
     * It was a gauge of the worst watch's number, on a screen whose job
     * is "what is around me". A ring of dots already says how many
     * things have something to report and the headline already says how
     * bad; a third encoding of the same fact, in the most prominent
     * position on the panel, bought nothing and took the whole rim.
     * Home is the one page with no gauge. */
    s_h_track = NULL;
    s_h_ring  = NULL;

    /* The beam, UNDER everything, so the dots sit in it. */
    for (unsigned i = 0; i < HOME_BEAM_BANDS; i++) {
        s_h_beam_box[i] = mk_box(p);
        s_h_beam_rect[i] = (pr_rect_t){ 0, 0, 0, 0 };
        lv_obj_set_size(s_h_beam_box[i], 0, 0);
        /* All four spans share the rim band; see HOME_BEAM_R0. */
        const int a = HOME_BEAM_R0;
        const int b = HOME_BEAM_R1;
        /* VALUE 100, NOT 0. mk_arc() ends with lv_arc_set_value(), and
         * a value of zero gives the indicator no extent - so the beam
         * was built, positioned, coloured and completely invisible.
         * lv_arc_set_angles() sets the sweep explicitly at paint; the
         * value only has to be non-zero for there to be an indicator
         * at all. */
        s_h_beam[i] = mk_arc(s_h_beam_box[i], b * 2, b - a, C_ACCENT, 100, 0,
                             k_beam_deg[i]);
        /* Placed, not centred: see s_h_beam_box. */
        lv_obj_set_align(s_h_beam[i], LV_ALIGN_TOP_LEFT);
        /* ROUNDED ENDS, NOW THAT THE BANDS NEST BY ANGLE.
         *
         * Square ends were right while the bands were stacked radially
         * and abutted each other - a rounded cap bulged past its
         * neighbour and the beam read as a stack of lozenges. Nested by
         * angle they do not abut, they overlap, and square ends draw
         * four hard-edged rectangles one inside the next: the steps are
         * the first thing the eye finds. Rounded caps let each span
         * fade into the one below it, which is the whole point of
         * nesting them. */
        lv_obj_set_style_arc_rounded(s_h_beam[i], true, LV_PART_INDICATOR);
        show(s_h_beam[i], false);
    }
    /* THE RIM: FOUR ARCS, AND A TICK FOR EVERY ARMED CHECK.
     *
     * The ring was a dot for every check with no names, then four named
     * lights on a bare rim. It is both now: the four names stay where they
     * were, each under an arc of the gauge's own track, and every armed
     * check has a tick on its question's arc (pharos_halo.h, "the home
     * rim"). The arcs are made here once and never changed again; only
     * the ticks change, and a tick is a line a few pixels long. */
    /* EACH ARC IS A PICTURE, NOT AN lv_arc. Drawn once is not drawn
     * once: a tick lies on its arc, so every tick that changes has the
     * piece of arc under it drawn again, and LVGL sets up a whole circle's
     * masks to draw a piece of an arc. Measured on the board, the four
     * arcs made one frame in a hundred slow where the old page had one in
     * fourteen hundred; a stored picture has nothing to set up. The
     * numbers, and the shape, are in tools/rim/gen_rim.py. */
    for (unsigned g = 0; g < (unsigned)PH_GROUP_N; g++) {
        s_h_arc[g] = lv_image_create(p);
        lv_obj_remove_flag(s_h_arc[g], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(s_h_arc[g], LV_OBJ_FLAG_CLICKABLE);
        lv_image_set_src(s_h_arc[g], &pharos_rim_img[g]);
        lv_obj_set_style_image_recolor(s_h_arc[g], lv_color_hex(C_TRACK), 0);
        lv_obj_set_pos(s_h_arc[g], pharos_rim_at[g][0], pharos_rim_at[g][1]);
    }
    /* The ping's line first, so that it lies under the tick it copies. */
    for (unsigned i = 0; i <= (unsigned)PH_TICK_MAX; i++) {
        lv_obj_t *o = lv_line_create(p);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_line_width(o, PH_TICK_W, 0);
        lv_obj_set_style_line_rounded(o, true, 0);
        lv_obj_set_style_line_color(o, lv_color_hex(C_RIM), 0);
        lv_point_precise_t *pt = (i == 0) ? s_h_ping_pt : s_h_tick_pt[i - 1u];
        pt[0].x = 0; pt[0].y = 0;
        pt[1].x = 0; pt[1].y = 0;
        lv_line_set_points(o, pt, 2);
        show(o, false);
        if (i == 0) {
            s_h_ping = o;
            s_h_ping_was = (home_bar_t){ 0 };
        } else {
            s_h_tick[i - 1u] = o;
            s_h_tick_was[i - 1u] = (home_bar_t){ 0 };
        }
    }
    s_h_ticks = 0;
    for (unsigned i = 0; i < (unsigned)PH_GROUP_N; i++) {
        s_h_name[i] = mk_label(p, PS_TYPE_LABEL, C_DIMMER, 0, 0, "");
        show(s_h_name[i], false);
    }
    /* THE KEEPER, in the space above the verdict that the ring leaves
     * empty. Built before the words so they draw over it if they ever
     * meet - they are not supposed to, see PH_KEEPER_* and its test. An
     * lv_image from a const descriptor reads its pixels straight out of
     * flash, so this widget costs the radio nothing but the object. */
    s_h_keeper = lv_image_create(p);
    lv_obj_remove_flag(s_h_keeper, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_h_keeper, LV_OBJ_FLAG_CLICKABLE);
    pharos_keeper_show(s_h_keeper, PH_KEEPER_VIEW_HOME, PH_MOOD_CALM);
    lv_obj_align(s_h_keeper, LV_ALIGN_CENTER, 0, PH_KEEPER_Y);
    float_start(s_h_keeper);
    ping_start(p);

    s_h_clock  = mk_label(p, PS_TYPE_LABEL, C_DIMMER, -46, 200, "");
    s_h_word   = mk_label(p, PS_TYPE_HERO,  C_TEXT,   0, PH_HOME_WORD_Y, "");
    s_h_sub    = mk_label(p, PS_TYPE_LABEL, C_DIM,    0, PH_HOME_SAY2_Y, "");
    /* NO LENS NAME ON THIS SCREEN.
     *
     * It sat beside the clock and overlapped it. More to the point it
     * was the third thing saying the same fact: the beam points at the
     * live watch and the sub line names what that watch is looking for.
     * A fourteen-pixel abbreviation of a word already on the glass is
     * not worth a collision. */
    s_h_active = NULL;

    /* THE TALLY. Three counts across the widest part of the lower
     * circle: the number big enough to read at a glance, the label
     * small and quiet under it. Plain things, plain words. */
    /* Two rows of three, 84 px apart.
     *
     * It was 96, and 96 put the outer labels under the watch dots: at
     * the second row's depth a dot sits at x=135 and a 96 px cell
     * reaches 144, so CAMERAS and SKIMMERS were drawn through the ring.
     * Photographed off the glass, not predicted - the dots come from
     * pd_ring_layout on a radius this page does not own, so no test
     * here could have known where they would land.
     *
     * 84 clears them by nine pixels and still holds "TRACKERS", which
     * is the longest label, at PS_TYPE_MICRO. */
    for (unsigned i = 0; i < 6; i++) {
        const int dx = -84 + (int)(i % 3) * 84;
        /* 52 and 100, not 64 and 116: the beam is a rim band from 172
         * and the lower row's outer corners reached 181 where they were.
         * Two pixels of clearance, measured rather than eyeballed. */
        const int dy = (i < 3) ? 52 : 100;
        s_h_tally_n[i] = mk_label(p, PS_TYPE_MICRO, C_DIMMER, dx,
                                  dy + 12, "");
        lv_obj_set_style_text_align(s_h_tally_n[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_line_space(s_h_tally_n[i], 6, 0);
        show(s_h_tally_n[i], false);
    }
    s_h_plain = mk_label(p, PS_TYPE_LABEL, C_TEXT, 0, PH_HOME_SAY1_Y, "");
    s_h_count = mk_label(p, PS_TYPE_MICRO, C_DIMMER, 0, PH_HOME_COUNT_Y, "");
}

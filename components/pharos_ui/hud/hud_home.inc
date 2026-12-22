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

static void beam_place(unsigned from, unsigned to, unsigned n, uint32_t t_ms)
{
    const int deg = (int)(ph_beam_deg(from, to, n, t_ms) + 0.5f);
    /* The boxes first, so that everything the spans then invalidate is
     * measured from where they now are. */
    bool moved = false;
    for (unsigned i = 0; i < HOME_BEAM_BANDS; i++) {
        if (!s_h_beam_box[i] || !s_h_beam[i]) continue;
        const int w = (int)ph_beam_width(k_beam_deg[i], from, to, t_ms);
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
        const int w = (int)ph_beam_width(k_beam_deg[i], from, to, t_ms);
        int a0 = (deg - 90 - w / 2) % 360;
        if (a0 < 0) a0 += 360;
        arc_move(s_h_beam[i], a0, w);
    }
}

static void beam_sweep_cb(void *obj, int32_t v)
{
    (void)obj;
    if (s_h_beam_at < 0 || s_h_beam_from < 0 || s_h_beam_n == 0) return;
    beam_place((unsigned)s_h_beam_from, (unsigned)s_h_beam_at, s_h_beam_n,
               (uint32_t)v);
}

/* The dot of the watch that has just been handed the radio grows as the beam
 * reaches it, a little past its size and back. */
static void dot_pop_cb(void *obj, int32_t v)
{
    (void)obj;
    s_h_dot_px = (int)v;
    if (s_h_beam_at >= 0 && s_h_beam_at < PHAROS_HUD_HOME_MAX &&
        s_h_dot[s_h_beam_at]) {
        lv_obj_set_size(s_h_dot[s_h_beam_at], v, v);
    }
}

static void ping_cb(void *obj, int32_t v)
{
    if (s_h_beam_at < 0 || s_h_beam_at >= PHAROS_HUD_HOME_MAX) return;
    lv_obj_t *d = s_h_dot[s_h_beam_at];
    if (!d) return;
    /* Not while the beam is in transit: the ring would leave a dot the beam
     * has not reached yet. */
    const bool moving = lv_anim_get(obj, beam_sweep_cb) != NULL ||
                        (s_fx_off & PHAROS_HUD_FX_PING) != 0u;
    const lv_opa_t opa = moving ? 0 : (lv_opa_t)ph_ping_opa((uint32_t)v);
    const int32_t pad = moving ? 0 : (int32_t)ph_ping_pad((uint32_t)v);
    if (lv_obj_get_style_outline_opa(d, LV_PART_MAIN) != opa) {
        lv_obj_set_style_outline_opa(d, opa, 0);
    }
    if (lv_obj_get_style_outline_pad(d, LV_PART_MAIN) != pad) {
        lv_obj_set_style_outline_pad(d, pad, 0);
    }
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

/* Aim the beam at watch `to`. With somewhere to come from it sweeps there;
 * with nowhere (first paint, a rebuilt face, a ring that changed size) it is
 * simply put there, at rest. */
static void beam_aim(lv_obj_t *page, int from, int to, unsigned n)
{
    lv_anim_delete(page, beam_sweep_cb);
    lv_anim_delete(page, dot_pop_cb);
    if (from < 0 || from == to || (unsigned)from >= n ||
        (s_fx_off & PHAROS_HUD_FX_SWEEP) != 0u) {
        s_h_beam_from = to;
        s_h_dot_px = HOME_DOT_LIVE_PX;
        beam_place((unsigned)to, (unsigned)to, n, 0);
        return;
    }
    s_h_beam_from = from;
    s_h_beam_tick = lv_tick_get();
    s_h_beam_swept = true;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, page);
    lv_anim_set_exec_cb(&a, beam_sweep_cb);
    /* Linear in time: ph_beam_deg() does the easing itself, and is the
     * function the host suite holds to the dots. */
    lv_anim_set_values(&a, 0, (int32_t)PH_BEAM_SWEEP_MS);
    lv_anim_set_duration(&a, PH_BEAM_SWEEP_MS);
    lv_anim_start(&a);

    if (s_fx_off & PHAROS_HUD_FX_POP) {
        s_h_dot_px = HOME_DOT_LIVE_PX;
        return;
    }
    lv_anim_init(&a);
    lv_anim_set_var(&a, page);
    lv_anim_set_exec_cb(&a, dot_pop_cb);
    lv_anim_set_values(&a, HOME_DOT_PX, HOME_DOT_LIVE_PX);
    lv_anim_set_delay(&a, PH_BEAM_SWEEP_MS - 140u);
    lv_anim_set_duration(&a, 300);
    lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
    lv_anim_start(&a);
}

/* ---- HOME ------------------------------------------------------------- */

/* WHERE WATCH i SITS ON THE RING.
 *
 * Along the same 270 degrees the score arc covers, not all the way round.
 * Spreading them over the full circle put a dot in the gauge's bottom notch,
 * on top of the clock - and that notch is the one piece of rim the reading
 * never uses, which is exactly why the clock was moved there. Sharing the
 * arc's own span also makes the dots read as part of the instrument rather
 * than as a second, unrelated ring.
 *
 * Degrees clockwise from 12 o'clock, matching pr_polar(). */
/* WHERE A WATCH DOT SITS. ONE ANSWER, NOT TWO.
 *
 * This used to compute its own 225 + 270*i/(n-1) while ph_beam_deg()
 * computed the same ring in pharos_halo.c, host-tested, from its own
 * constants. Two copies of one geometry is a bug waiting for somebody to
 * edit one of them - and somebody did: narrowing the dot arc to 200 degrees
 * so the end dots stopped landing on the tally moved the BEAM and left the
 * DOTS where they were, so the lamp pointed at empty rim and a dot still
 * sat on the "S" of SKIMMERS. The host suite passed, because the host suite
 * can only see the copy that lives in the engine.
 *
 * The beam and the dots describe the same ring, so they ask the same
 * function. ph_beam_deg(i, i, ...) is its steady state. */
static float home_dot_deg(unsigned i, unsigned n)
{
    return ph_beam_deg(i, i, n, 0);
}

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
    if (n > PHAROS_HUD_HOME_MAX) n = PHAROS_HUD_HOME_MAX;
    s_h_n = n;

    /* THE RING'S OWN GEOMETRY, not a guess.
     *
     * pd_ring_layout() is pure maths with host tests asserting that no two
     * label boxes overlap and none escapes the safe radius, for EVERY count
     * the ring can carry. Where one radius will not do it staggers adjacent
     * labels between two, so a pair that is horizontally close is vertically
     * apart. Using it here is what keeps the names off each other and off the
     * headline. */
    pd_ring_t ring;
    pd_ring_layout(n, h->label_w ? h->label_w : 74,
                   (int16_t)PS_TYPE_PX[PS_TYPE_LABEL], 12, &ring);

    /* One dot per watch, evenly round the rim. The dot's colour is what it
     * last found; its OPACITY is
     * how long ago, because there is one radio and the watches take turns. A
     * ring that drew a forty-second-old reading in the same ink as a live one
     * would be claiming sixteen receivers this device does not have. */
    for (unsigned i = 0; i < PHAROS_HUD_HOME_MAX; i++) {
        if (i >= n) { show(s_h_dot[i], false); show(s_h_name[i], false); continue; }
        /* The layout's own dot radius, not a second copy of it. These were
         * 168 and PS_RING_R - 28 = 178, so every clearance pd_ring_layout()
         * proved was proved about a ring ten pixels from the drawn one. */
        const pr_point_t pt = pr_polar(ring.r_dot, home_dot_deg(i, n));
        /* The live watch is BIGGER as well as lit. The beam says which one
         * is listening; the dot should say the same thing on its own, for
         * the glance that lands on the rim rather than the middle. */
        const bool active = ((int)i == h->active);
        /* The watch being handed the radio stays small until the beam gets
         * there, then grows: s_h_dot_px is that, and the beam's business. A
         * hand-over this paint has not been told about yet (the beam is
         * aimed further down) draws one frame at rest size, never at the
         * last watch's. */
        const int size = (active && h->active == s_h_beam_at) ? s_h_dot_px
                                                              : HOME_DOT_PX;
        if (lv_obj_get_width(s_h_dot[i]) != size) {
            lv_obj_set_size(s_h_dot[i], size, size);
        }
        lv_obj_align(s_h_dot[i], LV_ALIGN_CENTER, pt.x - PR_CX, pt.y - PR_CY);
        set_bg(s_h_dot[i], home_dot_colour(h->state[i]));
        /* The ping is drawn in the dot's own colour, and only the listening
         * dot has one. */
        if (active) {
            const lv_color_t want = lv_color_hex(home_dot_colour(h->state[i]));
            if (!lv_color_eq(lv_obj_get_style_outline_color(s_h_dot[i], LV_PART_MAIN), want)) {
                lv_obj_set_style_outline_color(s_h_dot[i], want, 0);
            }
        } else if (lv_obj_get_style_outline_opa(s_h_dot[i], LV_PART_MAIN) != 0) {
            lv_obj_set_style_outline_opa(s_h_dot[i], LV_OPA_TRANSP, 0);
        }
        /* fade 0 = fresh. Never below 25%: a dot that faded to nothing would
         * read as "this watch is gone" rather than "not looked at lately". */
        const uint8_t f = h->fade[i];
        uint8_t opa = (f >= 3u) ? 64u : (uint8_t)(255u - f * 60u);
        if (active) opa = 255u;
        /* Asked first: a style set is a repaint whether or not it changed
         * anything, and this ran for every dot on every paint. */
        if (lv_obj_get_style_bg_opa(s_h_dot[i], LV_PART_MAIN) != opa) {
            lv_obj_set_style_bg_opa(s_h_dot[i], opa, 0);
        }
        show(s_h_dot[i], true);

        /* The name, for the ones the caller chose to name. Placed on the ring
         * layout's own radius for this index, which is what makes the stagger
         * work; faded with the dot, because a name drawn at full strength
         * beside a forty-second-old reading would claim the reading is live. */
        /* Chosen by the caller AND placeable at this position. See
         * pd_ring_label_fits(): capacity answers a different question. */
        /* MEASURED, NOT ASSUMED.
         *
         * This asked whether the WIDEST possible name would fit, for every
         * name - so "WARD" was refused wherever "SENTINEL" would not go. At
         * the sides of the ring that is the difference between a name and a
         * bare dot: a label there needs half its own width in radial
         * clearance from the dot, and half of forty is a great deal less than
         * half of seventy-four. The layout still CHOOSES its radii against the
         * widest, which stays conservative; only the question "does this
         * particular name fit here" uses this particular name. */
        unsigned nlen = 0;
        if (h->label[i]) {
            while (nlen < PD_RING_NAME_MAX && h->label[i][nlen]) {
                nlen++;
            }
        }
        const int16_t this_w = ps_text_w(PS_TYPE_LABEL, nlen);
        const bool named = h->label_on[i] && h->label[i] && h->label[i][0] &&
                           pd_ring_label_fits(&ring, i, n, this_w,
                                              (int16_t)PS_TYPE_PX[PS_TYPE_LABEL]);
        /* THE NAMES COME OFF THE RING, AND THAT IS THE FIX.
         *
         * Sixteen watch names do not fit on a 466 px circle - the layout
         * knows it, which is why there is capacity-aware, worst-first
         * selection machinery to choose a few. The real answer is that
         * none of them belong here. Photographed with the tally in place,
         * ROSTER sat on top of CENSUS and WATCH sat on top of NETWORKS:
         * two different things competing for the same ring, and the one
         * that lost was the one somebody actually wanted.
         *
         * You answer "is anything wrong" by counting the dots that are not
         * green. WHICH watch matters only once you have decided to look,
         * and then it is one name, in the middle, where there is room for
         * it. The previous design system reached the same conclusion and
         * the labels crept back.
         *
         * The selection machinery above is left intact and unused on
         * purpose: it is what the TOOLS drawer will need. */
        const bool draw_name = false;
        (void)named;
        show(s_h_name[i], draw_name);
        if (draw_name) {
            const int16_t lr = pd_ring_label_r(&ring, i);
            const pr_point_t lp = pr_polar(lr, home_dot_deg(i, n));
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
            lv_obj_align(s_h_name[i], LV_ALIGN_CENTER, lp.x - PR_CX, lp.y - PR_CY);
            set_fg(s_h_name[i], active ? C_ACCENT : C_DIMMER);
            lv_obj_set_style_text_opa(s_h_name[i], opa, 0);
        }
    }

    const uint32_t rgb = ps_alert_colour(h->worst_state);
    aura_set(rgb);

    /* THE BEAM, swept to the watch holding the radio.
     *
     * The dots say what each watch last found; only this says which one is
     * listening NOW. Repositioned just when the active watch changes - the
     * arcs are otherwise untouched, so a steady screen invalidates nothing.
     *
     * It stops short of the dots on purpose. An earlier version reached past
     * them and lit every watch it crossed, which reads as six detectors
     * reporting at once - the exact claim the faded-dot scheme exists to
     * avoid making. */
    /* The bearing depends on how many dots share the ring as well as which
     * one is active: arming a watch moves every dot, and the beam with it. */
    if (h->active != s_h_beam_at || n != s_h_beam_n) {
        /* IT SWEEPS THERE. It used to be put there: ph_beam_deg() has eased
         * between two watches since it was written, and this called it with
         * the same watch twice, so the beam jumped. A ring that changed size
         * has moved every dot, and a beam that was off has nowhere to come
         * from; those two are still simply placed. */
        const int from = (n == s_h_beam_n && s_h_beam_at >= 0) ? s_h_beam_at : -1;
        s_h_beam_at = h->active;
        s_h_beam_n = n;
        const bool on = (h->active >= 0 && n > 0 && (unsigned)h->active < n);
        for (unsigned i = 0; i < HOME_BEAM_BANDS; i++) {
            show(s_h_beam[i], on);
        }
        if (on) {
            beam_aim(s_page[PAGE_HOME], from, h->active, n);
        } else {
            lv_anim_delete(s_page[PAGE_HOME], beam_sweep_cb);
            lv_anim_delete(s_page[PAGE_HOME], dot_pop_cb);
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
    /* Same layout the paint used, so the thing you press is the thing you
     * saw. A separate hit-test table is a second source of truth. */
    for (unsigned i = 0; i < s_h_n; i++) {
        /* PD_RING_DOT_R, not PS_RING_R - 28. They happen to be the same
         * number today and that is luck: this file has already shipped a
         * layout that proved its clearances about r=168 while the HUD drew
         * at 178, and the hit test is the half nobody photographs. The
         * thing you press must be derived from the thing you saw. */
        const pr_point_t pt = pr_polar(PD_RING_DOT_R, home_dot_deg(i, s_h_n));
        const int dx = (int)x - pt.x, dy = (int)y - pt.y;
        /* 30 px of slop, not 7: the dot is the TARGET, not the button. A
         * fingertip is ~9 mm and the dots are 14 px apart from nothing. */
        if (dx * dx + dy * dy <= 30 * 30) return (int)i;
    }
    return -1;
}

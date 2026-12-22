/* Pharos HUD - hud_keeper.inc
 *
 * THE KEEPER, MOVING: the float, the hop, the pop onto a page, the shiver,
 * and the clock that turns a mood into frames.
 *
 * Part of pharos_hud.c, which includes this file: the face is one
 * translation unit split by topic, so every helper here is static and
 * shares the widgets in hud_state.inc. See hud/README.md for the map. */

/* ---- the keeper's float ------------------------------------------------ */

/* WHERE A KEEPER STANDS, UP AND DOWN. Two things move it and neither may
 * undo the other: the slow float, and a hop (a leap in the drawing, or the
 * step it takes to settle onto a page that has just arrived). Each keeps
 * its own offset here and the sum is what is set, only when it changes. */
typedef struct {
    lv_obj_t *o;
    int16_t   floating, hop;
    uint8_t   frame;       /* the last frame shown, for ph_mood_hop() */
} keeper_stand_t;
static keeper_stand_t s_stand[6];

static keeper_stand_t *stand_of(lv_obj_t *o)
{
    keeper_stand_t *spare = NULL;
    for (unsigned i = 0; i < sizeof(s_stand) / sizeof(s_stand[0]); i++) {
        if (s_stand[i].o == o) return &s_stand[i];
        if (!s_stand[i].o && !spare) spare = &s_stand[i];
    }
    if (spare) {
        spare->o = o;
        spare->floating = spare->hop = 0;
        spare->frame = (uint8_t)PH_MOOD_N;
    }
    return spare;
}

static void stand_apply(lv_obj_t *o, const keeper_stand_t *st)
{
    const int32_t y = (int32_t)st->floating + (int32_t)st->hop;
    if (lv_obj_get_style_translate_y(o, LV_PART_MAIN) == y) return;
    lv_obj_set_style_translate_y(o, y, 0);
}

static void float_cb(void *obj, int32_t v)
{
    if (s_fx_off & PHAROS_HUD_FX_FLOAT) v = 0;
    else if (pharos_hud_holding()) return; /* see there */
    keeper_stand_t *st = stand_of((lv_obj_t *)obj);
    if (!st) {
        if (lv_obj_get_style_translate_y((lv_obj_t *)obj, LV_PART_MAIN) == v) return;
        lv_obj_set_style_translate_y((lv_obj_t *)obj, v, 0);
        return;
    }
    st->floating = (int16_t)v;
    stand_apply((lv_obj_t *)obj, st);
}

static void hop_cb(void *obj, int32_t v)
{
    keeper_stand_t *st = stand_of((lv_obj_t *)obj);
    if (!st) return;
    st->hop = (int16_t)v;
    stand_apply((lv_obj_t *)obj, st);
}

/* Up by `px` and down again, once. */
static void keeper_hop(lv_obj_t *o, int px)
{
    if (!o || px <= 0 || (s_fx_off & PHAROS_HUD_FX_FLOAT)) return;
    lv_anim_delete(o, hop_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, hop_cb);
    lv_anim_set_values(&a, 0, -px);
    lv_anim_set_duration(&a, PH_HOP_UP_MS);
    lv_anim_set_reverse_duration(&a, PH_HOP_DOWN_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

/* The frame a keeper is about to be shown: hop if it is a leap. */
static void keeper_frame(lv_obj_t *o, ph_mood_t now)
{
    keeper_stand_t *st = o ? stand_of(o) : NULL;
    if (!st) return;
    const ph_mood_t prev = (ph_mood_t)st->frame;
    st->frame = (uint8_t)now;
    if (prev < PH_MOOD_N) keeper_hop(o, ph_mood_hop(prev, now));
}

/* Arriving with a page: it comes up the last few pixels as the panel
 * lights, and stands. The page is drawn in the dark first (pharos_bsp_dip),
 * so the step waits out that much before it starts; started at once it
 * would be over before there was light to see it by. */
#define PH_SETTLE_PX    7
#define PH_SETTLE_WAIT  210u
#define PH_SETTLE_MS    300u
static void keeper_settle(lv_obj_t *o)
{
    if (!o || (s_fx_off & PHAROS_HUD_FX_FLOAT)) return;
    lv_anim_delete(o, hop_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, hop_cb);
    lv_anim_set_values(&a, PH_SETTLE_PX, 0);
    lv_anim_set_delay(&a, PH_SETTLE_WAIT);
    lv_anim_set_duration(&a, PH_SETTLE_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_early_apply(&a, true);
    lv_anim_start(&a);
}

/* A slow float, up and down, forever. LVGL owns the animation; it only
 * repaints when the whole-pixel offset changes, and not at all while the
 * page is hidden, so this costs a few small repaints a second on the page
 * that shows it and nothing anywhere else. */
static void float_start(lv_obj_t *o)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, float_cb);
    lv_anim_set_values(&a, -PH_KEEPER_FLOAT, PH_KEEPER_FLOAT);
    lv_anim_set_duration(&a, PH_KEEPER_BREATH_MS / 2);
    lv_anim_set_reverse_duration(&a, PH_KEEPER_BREATH_MS / 2);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

/* POP-IN. The keeper springs onto a page rather than being there already:
 * 70% to full size with a little overshoot, a quarter of a second. Scaling
 * an image is a transform per frame, so it runs only on arrival. */
static void scale_cb(void *obj, int32_t v)
{
    lv_image_set_scale((lv_obj_t *)obj, (uint32_t)v);
}

static void keeper_pop(lv_obj_t *o, int32_t full)
{
    if (!o) return;
    lv_anim_delete(o, scale_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, scale_cb);
    lv_anim_set_values(&a, full * 7 / 10, full);
    lv_anim_set_duration(&a, 260);
    lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
    lv_anim_start(&a);
}

/* THE SHIVER. An alarmed keeper trembles - two pixels either way, fast - and
 * stops the moment it is not alarmed. Started and stopped on the change, not
 * every frame, so a calm screen runs no animation for it at all. */
static void shake_cb(void *obj, int32_t v)
{
    lv_obj_set_style_translate_x((lv_obj_t *)obj, v, 0);
}

static void keeper_shiver(lv_obj_t *o, bool on)
{
    if (!o) return;
    const bool running = lv_anim_get(o, shake_cb) != NULL;
    if (on == running) return;
    if (!on) {
        lv_anim_delete(o, shake_cb);
        lv_obj_set_style_translate_x(o, 0, 0);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, shake_cb);
    lv_anim_set_values(&a, -2, 2);
    lv_anim_set_duration(&a, 70);
    lv_anim_set_reverse_duration(&a, 70);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}


/* ---- the keeper's own clock --------------------------------------------
 *
 * A page says which MOOD its keeper is in and nothing else. Which frame of
 * it to show, and when, is decided here on LVGL's task every
 * PH_KEEPER_TICK_MS (pharos_halo.h says why not by the page's paint). */
typedef struct {
    lv_obj_t *o;
    ph_keeper_view_t view;
    hud_page_t page;
    uint8_t  base;            /* ph_mood_t the page asked for */
    bool     known;
    uint32_t began;
    int32_t  lean, wide, tall; /* what is left to undo, as the pack counts */
    int32_t  from_lean, from_wide, from_tall;
} player_t;
static player_t s_play[4];

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void lean_cb(void *var, int32_t v)
{
    player_t *p = var;
    if (!p->o) return;
    p->lean = p->from_lean * v / 256;
    p->wide = 1000 + (p->from_wide - 1000) * v / 256;
    p->tall = 1000 + (p->from_tall - 1000) * v / 256;
    pharos_keeper_pose(p->o, p->view, (int)p->lean, (int)p->wide, (int)p->tall);
}

static void player_step(player_t *p)
{
    if (!p->o || !p->known) return;
    const uint32_t t = now_ms();
    ph_mood_t face = ph_mood_play((ph_mood_t)p->base, t, t - p->began);
    if (p->page == PAGE_HOME && s_h_beam_swept && s_h_beam_at >= 0 && s_h_n > 0 &&
        !(s_fx_off & PHAROS_HUD_FX_GLANCE)) {
        /* It looks the way the beam just went; see ph_mood_glance(). */
        face = ph_mood_glance(face, (int)home_dot_deg((unsigned)s_h_beam_at, s_h_n),
                              lv_tick_elaps(s_h_beam_tick));
    }
    const ph_keeper_pack_t *was = pharos_keeper_held(p->view);
    /* Every time: the view knows what it holds, and the other keeper chosen
     * in Settings is a different frame. */
    pharos_keeper_show(p->o, p->view, face);
    keeper_frame(p->o, face);
    const ph_keeper_pack_t *is = pharos_keeper_held(p->view);
    if (is == was || !is) return;
    if (!was || was->w != is->w || (s_fx_off & PHAROS_HUD_FX_FLOAT)) return;
    /* From where the glass has it, which may be part of the way through. */
    p->from_lean = was->lean + p->lean - is->lean;
    p->from_wide = (int32_t)was->wide * p->wide / is->wide;
    p->from_tall = (int32_t)was->tall * p->tall / is->tall;
    const bool still = !p->from_lean && p->from_wide == 1000 && p->from_tall == 1000;
    lv_anim_delete(p, lean_cb);
    if (still) {
        p->lean = 0;
        p->wide = p->tall = 1000;
        return; /* the frame as it was unpacked is already right */
    }
    lean_cb(p, 256);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, p);
    lv_anim_set_exec_cb(&a, lean_cb);
    lv_anim_set_values(&a, 256, 0);
    lv_anim_set_duration(&a, ph_mood_level((ph_mood_t)p->base) >= 3u ? PH_KEEPER_LEAN_FAST_MS
                                                                     : PH_KEEPER_LEAN_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

static void player_tick(lv_timer_t *timer)
{
    (void)timer;
    if (!s_built || pharos_hud_holding()) return;
    for (unsigned i = 0; i < sizeof(s_play) / sizeof(s_play[0]); i++) {
        player_t *p = &s_play[i];
        if (p->o && p->page == s_current && !lv_obj_has_flag(p->o, LV_OBJ_FLAG_HIDDEN)) {
            player_step(p);
        }
    }
}

/* The page's paint: this keeper is in this mood. */
static void keeper_mood(lv_obj_t *o, ph_keeper_view_t view, hud_page_t page, ph_mood_t base)
{
    if (!o || (unsigned)view >= sizeof(s_play) / sizeof(s_play[0])) return;
    static lv_timer_t *s_timer;
    if (!s_timer) s_timer = lv_timer_create(player_tick, PH_KEEPER_TICK_MS, NULL);
    player_t *p = &s_play[view];
    if (!p->known || p->o != o) {
        p->lean = 0;
        p->wide = p->tall = 1000;
    }
    p->o = o;
    p->view = view;
    p->page = page;
    if (!p->known || p->base != (uint8_t)base) {
        p->known = true;
        p->base = (uint8_t)base;
        p->began = now_ms();
        keeper_shiver(o, base == PH_MOOD_ALARM);
    }
    player_step(p); /* a page arriving in the dark arrives complete */
}

/* The keeper springing onto a page - or simply being there, when the page
 * arrives in the dark. A spring is a scaled image redrawn every frame; the
 * dark frame is the one that must be short, and the ones after it must be
 * light. See fade_in(). */
static void page_pop(lv_obj_t *o, int32_t full)
{
    if (!o) return;
    if (s_fx_off & PHAROS_HUD_FX_DIP) {
        keeper_pop(o, full);
        return;
    }
    lv_anim_delete(o, scale_cb);
    if ((int32_t)lv_image_get_scale(o) != full) {
        lv_image_set_scale(o, (uint32_t)full);
    }
    keeper_settle(o);
}

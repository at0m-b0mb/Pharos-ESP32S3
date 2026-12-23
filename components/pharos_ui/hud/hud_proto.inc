/* Pharos HUD - hud_proto.inc
 *
 * EVERY STATIC FUNCTION, DECLARED ONCE, so the topic files can be read in
 * any order. The four whose types belong to the keeper stay in its file.
 *
 * Part of pharos_hud.c, which includes this file: the face is one
 * translation unit split by topic, so every helper here is static and
 * shares the widgets in hud_state.inc. See hud/README.md for the map. */

/* hud_widgets.inc */
static void set_text(lv_obj_t *o, const char *s);
static void set_text_ours(lv_obj_t *o, const char *s);
static void set_text_fit_r(lv_obj_t *o, ps_type_t t, int16_t dy, int16_t r,
                           const char *s);
static void set_text_fit(lv_obj_t *o, ps_type_t t, int16_t dy, const char *s);
static void set_fg(lv_obj_t *o, uint32_t rgb);
static void set_bg(lv_obj_t *o, uint32_t rgb);
static void set_arc_rgb(lv_obj_t *o, uint32_t rgb);
static void show(lv_obj_t *o, bool on);
static void arc_anim_cb(void *obj, int32_t v);
static void opa_anim_cb(void *obj, int32_t v);
static void text_opa_anim_cb(void *obj, int32_t v);
static void track_anim_cb(void *obj, int32_t v);
static void fade_in(lv_obj_t *const *objs, unsigned n);
static void glide_cb(void *obj, int32_t t_ms);
static void glide_in(lv_obj_t *const *objs, unsigned n, int dir, uint32_t delay_ms);
static void set_arc_value(lv_obj_t *o, int v);
static const lv_font_t *font_of(ps_type_t t);
static lv_obj_t *mk_box(lv_obj_t *parent);
static lv_obj_t *mk_label(lv_obj_t *parent, ps_type_t t, uint32_t rgb,
                          int dx, int dy, const char *text);
static lv_obj_t *mk_surface(lv_obj_t *parent, int w, int h, int dx, int dy,
                            uint32_t rgb, uint8_t opa, int radius);
static lv_obj_t *mk_arc(lv_obj_t *parent, int size, int width, uint32_t rgb,
                        int value, int rotation, int span);
static void set_line_fit(lv_obj_t *o, int16_t dy, ps_type_t max,
                         ps_type_t min, const char *src);
static void set_title_fit(lv_obj_t *o, int16_t dy, const char *src);
static void set_line_fit_ours(lv_obj_t *o, int16_t dy, ps_type_t max,
                              ps_type_t min, const char *src);
static void set_line_scroll(lv_obj_t *o, int16_t dy, ps_type_t max,
                            ps_type_t min, const char *src);

/* hud_chrome.inc */
static void aura_build(lv_obj_t *parent);
static void aura_set(uint32_t rgb);
static void batt_place(hud_page_t page);
static void toast_tick(void);
static void charge_build(lv_obj_t *scr);
static void tell_build(lv_obj_t *scr);
static void tell_breathe(void);
static void toast_build(lv_obj_t *scr);

/* hud_keeper.inc */
static void float_cb(void *obj, int32_t v);
static void hop_cb(void *obj, int32_t v);
static void keeper_hop(lv_obj_t *o, int px);
static void keeper_frame(lv_obj_t *o, ph_mood_t now);
static void keeper_settle(lv_obj_t *o);
static void float_start(lv_obj_t *o);
static void scale_cb(void *obj, int32_t v);
static void keeper_pop(lv_obj_t *o, int32_t full);
static void shake_cb(void *obj, int32_t v);
static void keeper_shiver(lv_obj_t *o, bool on);
static uint32_t now_ms(void);
static void lean_cb(void *var, int32_t v);
static void keeper_mood(lv_obj_t *o, ph_keeper_view_t view, hud_page_t page, ph_mood_t base);
static void page_pop(lv_obj_t *o, int32_t full);

/* hud_home.inc */
static void arc_move(lv_obj_t *arc, int a0, int w);
static void beam_place(unsigned from, unsigned to, unsigned n, uint32_t t_ms);
static void beam_sweep_cb(void *obj, int32_t v);
static void dot_pop_cb(void *obj, int32_t v);
static void ping_cb(void *obj, int32_t v);
static void ping_start(lv_obj_t *page);
static void beam_aim(lv_obj_t *page, int from, int to, unsigned n);
static float home_dot_deg(unsigned i, unsigned n);
static uint32_t home_dot_colour(uint8_t st);
static void home_build(void);

/* hud_lists.inc */
static int row_dy_n(unsigned i, unsigned n);
static int row_w_n(unsigned i, unsigned n);
static int row_w(unsigned i);
static void story_unpair(unsigned i);
static void story_row_lines(unsigned i, int8_t mode);
static int16_t story_text_w(const char *s, ps_type_t t);
static void story_pair(unsigned i, const char *label, const char *value,
                       int16_t column, int16_t edge, uint32_t rgb);
static void story_layout(int shape);
static void story_row_build(lv_obj_t *p, unsigned i);
static void story_build(void);

/* hud_card.inc */
static void card_build(void);

/* hud_browse.inc */
static void split_two(const char *s, unsigned cap_a, unsigned cap_b,
                      char *a, unsigned an, char *b, unsigned bn);
static void browse_build(void);

/* hud_touch.inc */
static void log_touch(const char *what, unsigned tag);
static bool hold_means_something(void);
static void hold_disc(lv_layer_t *layer, unsigned side, ph_hold_dot_t d);
static void hold_paint(lv_event_t *e);
static void hold_dirty(float lo, float hi);
static void hold_draw_cb(void *o, int32_t v);
static void hold_play(int32_t to, uint32_t delay, uint32_t ms, lv_anim_path_cb_t path);
static void hold_cancel(void);
static void hold_finish(void);
static lv_obj_t *row_card(const lv_obj_t *zone);
static void row_press(lv_obj_t *card, bool on);
static void rows_unpress(void);
static void press_event(lv_event_t *e);
static void release_event(lv_event_t *e);
static void long_event(lv_event_t *e);
static void nav_event(lv_event_t *e);
static void gesture_event(lv_event_t *e);
static void row_event(lv_event_t *e);
static lv_obj_t *mk_zone(lv_obj_t *parent, int w, int h, int dx, int dy,
                         lv_event_cb_t cb, unsigned tag);
static void zones_mode(bool detail);
static void hold_begin(void);
static void long_press_time_apply(void);
static void screen_listen(lv_obj_t *scr);
static void hold_build(lv_obj_t *scr);
static void zones_build(lv_obj_t *scr);

/* hud_guide.inc */
static void g_finger_size_cb(void *o, int32_t v);
static void g_x_cb(void *o, int32_t v);
static void g_pulse_at(int dx, int dy, int base, int peak, uint32_t period);
static void g_sweep_sides(int dy);
static void g_y_cb(void *o, int32_t v);
static void g_pull_down(void);
static void g_hide_all(void);
static void g_ghost(int w, int h, int dx, int dy);
static void guide_build(void);

/* hud_splash.inc */
static void splash_step_cb(void *obj, int32_t v);
static void splash_build(void);
static void bars_build(void);

/* ../pharos_hud.c */
static void page_show(hud_page_t want);
static void cold_begin(void);
static void cold_end(void);

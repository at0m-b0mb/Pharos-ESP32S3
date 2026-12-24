/* Pharos UI - ui_proto.inc
 *
 * EVERY STATIC FUNCTION, DECLARED ONCE, so the topic files can be read
 * (and included) in any order.
 *
 * Part of pharos_ui.c, which includes this file: the UI runtime is one
 * translation unit split by topic, so every helper here is static and
 * shares the state in ui_state.inc. See ui/README.md for the map. */

static void aegis_pump(const pharos_lens_t *active, uint32_t dt_ms);
static bool quiet_now(void);
static void chime(pharos_alert_t a);
static void screen_set(uint8_t level);
static void screen_wake(bool by_touch);
static bool drill_in_effect(uint64_t now);
static void drill_tick(uint64_t now);
static void drill_pending_clear(uint64_t now);
static void subject_capture(int wi, const struct pharos_lens_display *d,
                            ptw_state_t st);
static int attack_watch_of(int item);
static bool attack_live(int wi, uint64_t now);
static bool tower_still_hot(uint64_t now);
static unsigned attack_quiet_s(int wi, uint64_t now);
static ptw_state_t tower_state_of(const struct pharos_lens_display *d);
static void on_nav(pharos_nav_t what);
static uint32_t lens_rgb(const pharos_lens_t *l);
__attribute__((unused)) static const char *lens_team(const pharos_lens_t *l);
static void tower_arm_all(void);
static void home_open(unsigned i);
static void batt_mode_save(void);
static void batt_mode_load(void);
static int pager_at(void);
static void batt_apply(void);
static void home_dots(struct pharos_hud_home *h, uint64_t now);
static void home_room(struct pharos_hud_home *h, const ptw_summary_t *sum);
static const char *home_ring_line(const ptw_summary_t *sum);
static void home_clock(struct pharos_hud_home *h, uint64_t now);
static void home_tally(struct pharos_hud_home *h);
static void home_face(struct pharos_hud_home *h, uint64_t now);
static void home_counts(struct pharos_hud_home *h);
static void paint_home(void);
static void paint_browse(void);
static void drawer_open(unsigned at);
static void request_apply(void);
static void hud_home_cb(unsigned dot);
static void hud_row_cb(unsigned row_on_page);
static void home_apply(void);
static unsigned story_shown(int16_t *idx, unsigned cap);
static void row_apply(void);
static void paint_guide(void);
static bool guide_seen(void);
static void guide_mark_seen(void);
static void go_home(void);
static bool guide_nav(pharos_nav_t what);
static unsigned fam_count(unsigned fam);
static void member_reading(const pharos_lens_t *l, char *band, unsigned cap,
                           char *age, unsigned agecap, uint8_t *level, uint64_t now);
static bool member_deaf(const pharos_lens_t *l);
static void paint_family(void);
static void family_open(unsigned at);
static void go_stop(int to, int dir);
static uint8_t watch_level(const ptw_watch_t *w);
static uint8_t entry_level(int e);
static uint64_t entry_last(int e);
static unsigned story_order(int16_t *idx, unsigned cap);
static unsigned item_facts(const psg_item_t *it, int item, uint64_t now);
static void open_card(int item, view_t back);
static void open_entry(int e, view_t back);
static void sight_note(pcat_cat_t cat, ph_conf_t conf, const char *name,
                       const uint8_t addr[6], uint64_t now, const char *src);
static void drill_clear_now(void);
static const char *active_src(void);
static void close_card(void);
static int alert_candidate(void);
static void attack_latch_tick(void);
static void findings_acknowledge(const char *toast);
static void alert_check(uint64_t now);
static void check_open_more(const pharos_lens_t *live);
static void step_back(void);
static bool page_turn(int by);
static void nav_hold_home(void);
static void nav_away(pharos_nav_t nav);
static bool nav_turn(pharos_nav_t nav, bool swipe);
static void nav_advice(pharos_nav_t nav, bool swipe);
static void nav_quick(pharos_nav_t nav, bool swipe);
static void nav_card(pharos_nav_t nav);
static void nav_tech(pharos_nav_t nav);
static void nav_story(pharos_nav_t nav);
static bool nav_row(pharos_nav_t nav, bool swipe);
static void nav_family(pharos_nav_t nav);
static void nav_home(pharos_nav_t nav);
static void nav_action(void);
static void nav_detail(void);
static bool nav_next(void);
static bool nav_prev(void);
static void list_step(void);
static void mode_open(void);
static void drawer_start(void);
static void nav_select(void);
static void nav_apply(void);
static int view_depth(view_t v);
static void travel_tell(void);
static void face_begin(void);
static void boot_button_init(void);
static void boot_button_poll(uint32_t dt_ms);
static void tower_sync_listeners(void);
static bool lens_switch(const char *id);
static void lens_halt(void);
static bool drill_names_its_nets(void);
static const char *card_action_for(int item);
extern bool pharos_lens_vigil_mark_known_addr(const uint8_t addr[6]);
static void radio_keep_listening(uint64_t now);
static pair_ears_t ears_now(uint32_t *unheard_ms);
static void analytics_task(void *arg);
static bool lens_launchable(const pharos_lens_t *l);
static void alarm_pump(const pharos_lens_t *active,
                       const struct pharos_lens_display *d);
static void motion_pump(void);
static void catalogue_offer(const uint8_t mac[6], uint64_t now);
static void ring_save(void);
static void ring_load(void);
static size_t ui_append(char *buf, size_t cap, size_t k, const char *fmt, ...);
static void paint_detail(const pharos_lens_t *active);
static void theme_sync(void);
static void tower_rotate(void);
static void dur_str(unsigned s, char *b, size_t cap);
static void age_str(uint64_t now, uint64_t then, char *b, size_t cap);
static void paint_story(void);
static void paint_card(void);
static unsigned fact_add(unsigned n, const char *label, uint32_t rgb,
                         const char *fmt, ...);
static unsigned fact_addr(unsigned n, const char *label, const uint8_t a[6]);
static void facts_paint(const char *title, const char *summary, unsigned n,
                        const char *hint);
static unsigned item_facts(const psg_item_t *it, int item, uint64_t now);
static void paint_tech(void);
static uint8_t check_level(const struct pharos_lens_display *d, bool have);
static bool check_paused_others(const pharos_lens_t *active);
static unsigned check_facts(const pharos_lens_t *l,
                            const struct pharos_lens_display *d, bool have,
                            uint64_t now);
static void paint_who(const pharos_lens_t *active);
static void paint_check(const pharos_lens_t *active);
static unsigned away_count(uint64_t since);
static void paint_away(void);
static void paint_quick(void);
static void paint(const pharos_lens_t *active);
static void build_dial(pd_dial_t *dial, const pharos_lens_t **order, unsigned *count);
static bool card_clears(uint64_t now);

/* Pharos - the on-device face. LUMEN.
 *
 * Written from scratch against pharos_style.h. The face this replaces was an
 * aircraft-instrument pastiche - a 24-tick bezel, hairline arcs, text down to
 * 12 px - and it had three problems that were structural rather than
 * cosmetic. They are worth writing down, because every one of them is easy to
 * reintroduce:
 *
 *   TYPE TOO SMALL. 266 ppi means 12 px is about 1.1 mm of cap height. Half
 *   the supporting text was set in it. Nothing here is under 14, and 14 is
 *   used for page counters and nothing else.
 *
 *   NO READING ORDER. Six strings and four pips at similar weight, so the eye
 *   had to hunt for the answer. Here it is always the same, on every screen:
 *
 *       COLOUR -> WORD -> NUMBER -> EVIDENCE -> ACTION
 *
 *   The aura carries the verdict before a single glyph is read. Then the word.
 *   The number is support, set SMALLER than the word it explains - which is
 *   the one thing the old face had exactly backwards, at 48 px against 26.
 *
 *   DECORATION IN THE INVALIDATION PATH. Twenty-four bezel ticks that meant
 *   nothing, redrawn under everything that did. The field log read
 *   painted=257 missed=20 - about 7% of frames dropped while the device drew
 *   furniture. There is no furniture here.
 *
 * ---------------------------------------------------------------------------
 * WHAT WAS KEPT, AND WHY IT IS NOT NEGOTIABLE
 *
 * Four hard-won lessons survive the rewrite unchanged. Each one shipped as a
 * bug once:
 *
 *   1. SCROLLABLE IS REMOVED FROM EVERYTHING. lv_obj_create() sets it, and
 *      content here is deliberately laid out past the screen's bounds. A
 *      smeared tap - which on round glass is most of them - scrolled the whole
 *      face away permanently. That was the "it breaks".
 *
 *   2. EVERY WRITE IS DIRTY-CHECKED. lv_label_set_text() marks a label dirty
 *      even when the string is identical. Ten repaints a second of unchanged
 *      text under an opaque disc is the flicker. In the steady state a repaint
 *      here invalidates nothing at all.
 *
 *   3. NOTHING WRAPS. A LONG_WRAP label's height changes with its text, so it
 *      re-lays-out, so the invalidated region moves. Callers truncate against
 *      the real chord instead - ps_capacity() gives them the number.
 *
 *   4. ONE CALL PER REPAINT PER PAGE. The old API was live() then ceiling()
 *      then advice(), and live() hid a label that advice() showed again, every
 *      frame, forever. A single entry point cannot disagree with itself.
 */
#include "pharos_hud.h"

#include <stdio.h>
#include <string.h>

#include "pharos_dial.h"
#include "pharos_halo.h"
#include "pharos_style.h"
#include "pharos_theme.h"

#ifdef ESP_PLATFORM

/* Before any ESP header. ESP-IDF does not force-include this, so a CONFIG_
 * test without it silently evaluates false and a whole branch disappears from
 * the build with no diagnostic - which is exactly how the panel was once never
 * touched while sdkconfig said it should be. tools/check_display.sh enforces
 * the ordering; this file has no CONFIG_ test today, and will be correct on
 * the day somebody adds one. */
#include "sdkconfig.h"

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "pharos_bsp.h"
#include "pharos_keeper.h"

/* ---- THE PARTS -------------------------------------------------------
 *
 * One translation unit, split by topic (hud/README.md says what is where).
 * State first, then every static declared once, then the topics; what is
 * left below is the frame that ties them together: which page is up, and
 * building them all. */
/* The page is handed its ticks in a header that does not know the halo's
 * (pharos_hud.h); this is where the two counts are in sight together. */
_Static_assert(PHAROS_HUD_TICK_MAX == PH_TICK_MAX, "a tick for every check the rim can draw");
#include "hud/hud_state.inc"
/* The charge arc is drawn over the top of the rim, outside the ticks. Two
 * pixels of dark between it and the longest tick. */
_Static_assert(PH_TICK_LIVE_R1 + 2 <= BATT_R / 2 - BATT_W_, "the live tick reaches the charge arc");
#include "hud/hud_proto.inc"
#include "hud/hud_widgets.inc"
#include "hud/hud_chrome.inc"
#include "hud/hud_keeper.inc"
#include "hud/hud_home.inc"
#include "hud/hud_lists.inc"
#include "hud/hud_card.inc"
#include "hud/hud_browse.inc"
#include "hud/hud_touch.inc"
#include "hud/hud_guide.inc"
#include "hud/hud_splash.inc"

/* The heading of a page: what settles in from the side when the page is
 * arrived at. One thing the eye takes as one - the title and the line that
 * belongs to it - and never the body: rows and the keeper are the heavy
 * things on a page, and a heading that moves over still rows is what reads
 * as a page arriving. */
static unsigned page_heading(hud_page_t page, lv_obj_t **o)
{
    switch (page) {
    case PAGE_HOME:   o[0] = s_h_word;                     return 1;
    case PAGE_BROWSE: o[0] = s_b_name;                     return 1;
    case PAGE_GUIDE:  o[0] = s_g_title;                    return 1;
    case PAGE_STORY:  o[0] = s_st_title; o[1] = s_st_sum;  return 2;
    case PAGE_CARD:   o[0] = s_c_kicker; o[1] = s_c_title; return 2;
    default:                                               return 0;
    }
}

static void page_show(hud_page_t want)
{
    /* No page but the tiles' own may find the row zones laid out as a
     * square. */
    if (want != PAGE_STORY) story_layout(PHAROS_HUD_ROWS);
    /* Which way this change went, if the interface said (pharos_hud_travel).
     * Used up here whether or not the kind of page changed: one place on
     * the row to the next is a list after a list, with no dark between. */
    const int dir = (s_fx_off & PHAROS_HUD_FX_GLIDE) ? 0 : (int)s_travel;
    s_travel = 0;
    if (want == s_current) {
        if (dir) {
            lv_obj_t *h[2] = { NULL, NULL };
            glide_in(h, page_heading(want, h), dir, 0u);
        }
        return;
    }
    for (unsigned i = 0; i < PAGE_N; i++) {
        show(s_page[i], i == (unsigned)want);
    }
    /* The aura belongs to HOME and LIVE. On BROWSE and on a list it would
     * be colour with nothing to say. */
    const bool aura_on = (want == PAGE_HOME || want == PAGE_CARD);
    show(s_aura, aura_on);
    show(s_tell, want != PAGE_SPLASH && want != PAGE_BARS);
    batt_place(want);
    zones_mode(want == PAGE_STORY);
    show(s_zone_start, want == PAGE_BROWSE);
    show(s_zone_say, want == PAGE_HOME);
    if (want != PAGE_CARD) show(s_zone_act, false);
    /* The splash's wave runs for as long as the splash is up. Left running
     * behind another page it would go on unpacking a picture nobody sees. */
    if (s_current == PAGE_SPLASH && s_s_keeper) {
        lv_anim_delete(s_s_keeper, splash_step_cb);
    }
    s_current = want;
    /* A whole page takes a third of a second to reach the glass and used to
     * be watched doing it, top to bottom. It is changed in the dark. */
    if (!(s_fx_off & PHAROS_HUD_FX_DIP)) pharos_bsp_dip();

    /* Whichever labels carry this page's meaning. Deliberately few. */
    switch (want) {
    case PAGE_HOME: {
        lv_obj_t *const o[] = { s_h_word, s_h_sub };
        fade_in(o, 2);
        page_pop(s_h_keeper, 256);
        break;
    }
    case PAGE_BROWSE: {
        lv_obj_t *const o[] = { s_b_name, s_b_l1, s_b_l2 };
        fade_in(o, 3);
        break;
    }
    case PAGE_GUIDE: {
        lv_obj_t *const o[] = { s_g_title, s_g_l1, s_g_l2 };
        fade_in(o, 3);
        break;
    }
    case PAGE_STORY: {
        lv_obj_t *const o[] = { s_st_title, s_st_sum };
        fade_in(o, 2);
        page_pop(s_st_keeper, 256);
        break;
    }
    case PAGE_CARD: {
        lv_obj_t *const o[] = { s_c_kicker, s_c_title, s_c_line[0] };
        fade_in(o, 3);
        page_pop(s_c_keeper, 256);
        break;
    }
    default:
        break;
    }
    if (dir) {
        lv_obj_t *h[2] = { NULL, NULL };
        glide_in(h, page_heading(want, h), dir,
                 (s_fx_off & PHAROS_HUD_FX_DIP) ? 0u : PH_GLIDE_DARK_MS);
    }
}

/* ---- build ------------------------------------------------------------ */

/* COLD PAGES LIVE IN PSRAM.
 *
 * The face cost 68 KB of internal RAM - every page built up front, each
 * widget and style a small malloc, and on this chip every malloc under
 * CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL lands in the internal heap the Wi-Fi
 * driver restarts from on every lens switch. It left 19 KB in 9 KB crumbs and
 * the radio stopped starting within thirty seconds of boot, while the glass
 * looked perfect (2026-11-30).
 *
 * Every page is built with the external-memory threshold dropped to almost
 * nothing, so its objects and styles go to PSRAM. Only the chrome built
 * before the pages (aura, page containers, tell, pager, battery) and the
 * touch zones after them stay internal. Measured on the glass: the face went
 * from 68 KB of internal RAM to 20 KB, internal free from 2 KB to 56 KB, and
 * frames missed on home and live stayed at 1% or under. */
static void cold_begin(void)
{
    heap_caps_malloc_extmem_enable(16);
}

static void cold_end(void)
{
    heap_caps_malloc_extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL);
}

bool pharos_hud_create(void)
{
    if (s_built) return true;
    lv_obj_t *scr = lv_screen_active();
    if (!scr) return false;
    /* What the face costs in the RAM the radio needs. Logged, because the
     * one way this device has ever been broken by its own screen is the
     * widget tree eating the Wi-Fi driver's receive buffers - silently. */
    const size_t s_int_before =
        heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);

    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE); /* lesson 1 */
    lv_obj_set_scrollbar_mode(scr, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_bg_color(scr, lv_color_hex(PS_VOID), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_pad_all(scr, 0, LV_PART_MAIN);

    /* The aura sits under every page, built first so it composites beneath. */
    aura_build(scr);
    show(s_aura, false);

    for (unsigned i = 0; i < PAGE_N; i++) {
        s_page[i] = mk_box(scr);
        lv_obj_set_size(s_page[i], PR_W, PR_H);
        lv_obj_center(s_page[i]);
        lv_obj_add_flag(s_page[i], LV_OBJ_FLAG_HIDDEN);
    }

    charge_build(scr);
    tell_build(scr);
    screen_listen(scr);
    tell_breathe();

    /* HOME AND LIVE ARE COLD TOO. Measured: home 12 KB and live 12 KB of
     * internal RAM, and the radio needed the room. Both are drawn every frame,
     * so this was measured on the glass before it was kept: home 12 missed of
     * 983 painted, live 5 of 901 - no worse than internal - with internal
     * free going from 2 KB to 56 KB (2026-11-30). The note above about
     * PSRAM dropping half the frames was the WHOLE tree including chrome. */
    cold_begin();
    splash_build();
    home_build();
    browse_build();
    card_build();
    story_build();
    guide_build();
    bars_build();
    hold_build(scr);
    cold_end();

    toast_build(scr);
    zones_build(scr);

    s_built = true;
    s_current = PAGE_N; /* force the first page_show through */
    page_show(PAGE_SPLASH);
    ESP_LOGI(TAG, "face built: %u KB of internal RAM (%u -> %u KB free)",
             (unsigned)((s_int_before - heap_caps_get_free_size(
                 MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)) / 1024),
             (unsigned)(s_int_before / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL |
                                                MALLOC_CAP_DMA) / 1024));
    return true;
}

/* A theme change is a rebuild rather than a walk over the widgets: the walk
 * has to know which of forty objects took which of twelve colours, and that
 * knowledge would then exist in two places and drift. Deleting and rebuilding
 * cannot drift. */
void pharos_hud_rebuild(void)
{
    if (!s_built) return;
    lv_obj_t *scr = lv_screen_active();
    if (!scr) return;
    const hud_page_t was = s_current;
    /* lv_obj_clean deletes the screen's children but not the screen's own
     * callbacks, and pharos_hud_create adds them again - so every theme or
     * keeper change stacked one more pair, and a hold's "already handled"
     * flag was cleared by one copy and acted on by the next. */
    lv_obj_remove_event_cb(scr, gesture_event);
    lv_obj_remove_event_cb(scr, nav_event);
    lv_obj_remove_event_cb(scr, press_event);
    while (lv_obj_remove_event_cb(scr, release_event)) { }
    lv_obj_remove_event_cb(scr, long_event);
    if (s_hold) lv_anim_delete(s_hold, hold_draw_cb);
    s_hold = NULL;
    s_hold_v = 0;
    lv_obj_clean(scr);
    /* The keepers went with it; so does where each was standing. */
    memset(s_stand, 0, sizeof(s_stand));
    for (unsigned i = 0; i < sizeof(s_play) / sizeof(s_play[0]); i++) {
        lv_anim_delete(&s_play[i], lean_cb);
    }
    memset(s_play, 0, sizeof(s_play));
    s_built = false;
    s_aura_rgb = 0xFFFFFFFFu;
    s_zones_detail = -1;
    s_pg_at = -2;
    s_b_dom = -1;
    s_s_step = 99;
    /* EVERY DIRTY-CHECK CACHE, NOT SOME OF THEM.
     *
     * A rebuild destroys the widgets and makes new ones, so any cache that
     * remembers "this is already showing X" is now describing objects that no
     * longer exist - and the value will be skipped as unchanged against a
     * widget that was never written. Two of these were reset and the rest were
     * not, so changing the theme silently blanked the charge readout and the
     * ring's names until something else happened to move them. */
    s_batt_last = -2;
    s_g_step = -1;
    s_h_n = 0;
    s_h_beam_at = -2; /* the new arcs start hidden: re-aim on the next paint */
    s_h_beam_swept = false;
    s_h_grown = 255;
    if (pharos_hud_create() && was < PAGE_N) {
        page_show(was);
    }
}

bool pharos_hud_present(void) { return s_built; }
void pharos_hud_set_nav_cb(pharos_hud_nav_cb_t cb) { s_nav_cb = cb; }
void pharos_hud_set_row_cb(pharos_hud_row_cb_t cb) { s_row_cb = cb; }
void pharos_hud_set_home_cb(pharos_hud_home_cb_t cb) { s_home_cb = cb; }

void pharos_hud_fx_off(uint32_t mask)
{
    s_fx_off = mask;
}

void pharos_hud_travel(int dir)
{
    s_travel = (int8_t)(dir < 0 ? -1 : dir > 0 ? 1 : 0);
}

void pharos_hud_tick(void)
{
    toast_tick();
}

#else /* !ESP_PLATFORM - the host build has no panel */

bool pharos_hud_create(void) { return false; }
void pharos_hud_rebuild(void) {}
bool pharos_hud_present(void) { return false; }
void pharos_hud_set_nav_cb(pharos_hud_nav_cb_t cb) { (void)cb; }
void pharos_hud_set_row_cb(pharos_hud_row_cb_t cb) { (void)cb; }
void pharos_hud_set_home_cb(pharos_hud_home_cb_t cb) { (void)cb; }
bool pharos_hud_holding(void) { return false; }
void pharos_hud_toast(const char *msg) { (void)msg; }
void pharos_hud_tick(void) {}
void pharos_hud_home(const struct pharos_hud_home *h) { (void)h; }
int pharos_hud_home_hit(int16_t x, int16_t y) { (void)x; (void)y; return -1; }
void pharos_hud_browse(const char *name, const char *summary, const char *team,
                       unsigned index, unsigned total, uint32_t rgb)
{
    (void)name; (void)summary; (void)team; (void)index; (void)total; (void)rgb;
}
void pharos_hud_fx_off(uint32_t mask) { (void)mask; }
void pharos_hud_travel(int dir) { (void)dir; }
void pharos_hud_hold_show(int v) { (void)v; }
void pharos_hud_splash(const char *version, bool fence_clean)
{
    (void)version; (void)fence_clean;
}
void pharos_hud_colourbars(void) {}
void pharos_hud_battery(uint8_t p, bool c, bool q, bool a, bool e)
{ (void)p; (void)c; (void)q; (void)a; (void)e; }
/* The no-panel build needs one of these for every entry point the real build
 * has, which is what check_sources.sh stage 6 exists to prove. This one was
 * missing from the moment the battery gained a mode, and CI has been red on it
 * since. */
void pharos_hud_battery_mode(pharos_batt_mode_t m) { (void)m; }
void pharos_hud_guide(const struct pharos_hud_guide *g) { (void)g; }
void pharos_hud_card(const struct pharos_hud_card *c) { (void)c; }
void pharos_hud_pager(int at) { (void)at; }
void pharos_hud_browse_family(int dom) { (void)dom; }
void pharos_hud_story(const char *t, const char *s,
                      const struct pharos_hud_story_row *r, unsigned n,
                      unsigned p, unsigned ps, uint8_t m, const char *h)
{ (void)t; (void)s; (void)r; (void)n; (void)p; (void)ps; (void)m; (void)h; }
void pharos_hud_tiles(const char *t, const char *s,
                      const struct pharos_hud_tile tl[PHAROS_HUD_TILES],
                      const char *h)
{ (void)t; (void)s; (void)tl; (void)h; }

#endif /* ESP_PLATFORM */

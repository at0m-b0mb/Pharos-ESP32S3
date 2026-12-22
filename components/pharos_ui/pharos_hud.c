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
#include "hud/hud_state.inc"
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

static void page_show(hud_page_t want)
{
    /* No page but the tiles' own may find the row zones laid out as a
     * square. */
    if (want != PAGE_STORY) story_layout(PHAROS_HUD_ROWS);
    if (want == s_current) return;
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

    /* The permanent receive-only tell, on the rim where it is always true.
     * Green, small, and never animated - it is a fact, not an alert. */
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

    for (unsigned i = 0; i < PAGER_N; i++) {
        const int dx = ((int)i - (PAGER_N / 2)) * PAGER_DX;
        s_pg[i] = mk_surface(scr, 6, 6, dx, PS_Y_TELL, C_DIMMER, LV_OPA_COVER,
                             LV_RADIUS_CIRCLE);
        show(s_pg[i], false);
    }
    s_tell = mk_surface(scr, 10, 10, 0, PS_Y_TELL, PS_GOOD, LV_OPA_COVER,
                        LV_RADIUS_CIRCLE);
    show(s_tell, false);

    /* SWIPES. A sideways swipe anywhere is the same as tapping that side -
     * the one gesture every phone owner already knows. Delivered to the
     * screen because every zone bubbles gestures up to it. */
    lv_obj_add_event_cb(scr, gesture_event, LV_EVENT_GESTURE, NULL);
    lv_obj_add_flag(scr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr, nav_event, LV_EVENT_CLICKED,
                        (void *)(uintptr_t)HUD_NAV_DOTS_ONLY);
    /* "Hold anywhere" includes the glass between the zones. */
    lv_obj_add_event_cb(scr, press_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(scr, release_event, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(scr, release_event, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(scr, long_event, LV_EVENT_LONG_PRESSED, NULL);

    /* THE ONE THING ON THE GLASS THAT NEVER STOPS MOVING.
     *
     * "Is it frozen?" was a real question asked of the old face, because a
     * quiet room produces a completely static screen and a crashed device
     * looks identical to a calm one. This is the answer: a slow breath on the
     * receive-only pip, which is already the one element present on every
     * page. Ten pixels, four seconds, and it never touches the reading - so
     * it costs a rounding error of the frame budget rather than the
     * full-screen shimmer an animated aura would have been. */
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

    cold_begin();
    /* ---- SPLASH ---- */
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

    /* HOME AND LIVE ARE COLD TOO. Measured: home 12 KB and live 12 KB of
     * internal RAM, and the radio needed the room. Both are drawn every frame,
     * so this was measured on the glass before it was kept: home 12 missed of
     * 983 painted, live 5 of 901 - no worse than internal - with internal
     * free going from 2 KB to 56 KB (2026-11-30). The note above about
     * PSRAM dropping half the frames was the WHOLE tree including chrome. */
    /* ---- HOME ----
     *
     * THE LABELS ARE GONE, AND THAT IS THE FIX.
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
        /* A DOT AND, WHEN THERE IS ROOM, ITS NAME.
         *
         * The ring used to be bare dots, with a comment pointing at a note
         * that does not exist. Meanwhile pharos_ui.c was still running forty
         * lines of capacity-aware, worst-first label selection whose result
         * nothing consumed - the LUMEN rewrite dropped the labels and left
         * the machinery that chose them.
         *
         * The cost of that was the whole point of the screen: twelve dots,
         * two of them amber, and no way to tell WHICH watch wanted attention
         * without stepping through every one. A ring that can show you
         * something is wrong but not what is wrong makes you walk the list
         * anyway, which is the work the ring exists to save.
         *
         * Not every dot is named - fourteen names do not fit on a 466 px
         * circle at any radius.
         * The caller names the ones that matter (whichever holds the radio,
         * whatever has something to report, worst first) and the rest stay
         * bare. An instrument does not number every tick. */
        for (unsigned i = 0; i < PHAROS_HUD_HOME_MAX; i++) {
            s_h_dot[i] = mk_surface(p, 14, 14, 0, 0, C_TRACK, LV_OPA_COVER,
                                    LV_RADIUS_CIRCLE);
            /* The ping's ring. Present on every dot and invisible on all
             * but the one listening; see ping_cb(). */
            lv_obj_set_style_outline_width(s_h_dot[i], 2, 0);
            lv_obj_set_style_outline_opa(s_h_dot[i], LV_OPA_TRANSP, 0);
            lv_obj_set_style_outline_pad(s_h_dot[i], 0, 0);
            show(s_h_dot[i], false);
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

    cold_begin();
    /* ---- BROWSE ----
     *
     * The answer to "I don't know what this device does". You read what a
     * tool is for BEFORE you start it, so this page leads with plain English
     * and keeps the evocative name subordinate to it. KARMA, SQUALL and
     * MIRAGE tell a newcomer nothing; "is a rogue AP answering for networks
     * it does not have" tells them everything. */
    {
        lv_obj_t *p = s_page[PAGE_BROWSE];
        /* A full rim in the tool's own colour. The browse card was a lot of
         * black around a little text; this gives each of the twenty-one an
         * identity you register before reading the name, and costs one arc. */
        s_b_rim      = mk_arc(p, PS_RING_R * 2 + 12, 3, C_ACCENT, 100, 135, 270);
        /* A PICTURE, A NAME, WHAT IT DOES, START.
         *
         * The card was a coloured pill reading "watch", a name nobody knew,
         * and two lines. It leads with a picture now - the keeper holding
         * the kit of this detector's family - so the drawer reads at a
         * glance: the antenna ones listen to Wi-Fi, the headphones to
         * Bluetooth, the ear trumpet to sound. Two fixed lines rather than a
         * wrapping block: lesson 3. */
        s_b_pic = lv_image_create(p);
        lv_obj_remove_flag(s_b_pic, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(s_b_pic, LV_OBJ_FLAG_CLICKABLE);
        pharos_keeper_show_family(s_b_pic, PH_KEEPER_VIEW_BROWSE, PH_DOM_SYSTEM);
        lv_image_set_scale(s_b_pic, 160); /* 256 = 1:1 */
        lv_obj_align(s_b_pic, LV_ALIGN_CENTER, 0, PH_DRAWER_PIC_Y);
        s_b_kind     = mk_surface(p, 132, 32, 0, -150, C_TRACK, LV_OPA_COVER, 16);
        show(s_b_kind, false);
        s_b_kind_txt = mk_label(p, PS_TYPE_MICRO, C_DIMMER, 0, PH_DRAWER_POS_Y, "");
        show(s_b_kind_txt, false);
        s_b_name     = mk_label(p, PS_TYPE_TITLE, C_TEXT, 0, PH_DRAWER_NAME_Y, "");
        s_b_l1 = mk_label(p, PS_TYPE_LABEL, C_DIM, 0, PH_DRAWER_L1_Y, "");
        s_b_l2 = mk_label(p, PS_TYPE_LABEL, C_DIM, 0, PH_DRAWER_L2_Y, "");
        s_b_pos      = mk_label(p, PS_TYPE_MICRO, C_DIMMER, 0, PH_DRAWER_POS_Y, "");
        s_b_go       = mk_surface(p, 190, 56, 0, 130, C_ACCENT, LV_OPA_COVER, 28);
        s_b_go_txt   = mk_label(p, PS_TYPE_BODY, PS_VOID, 0, 130, "START");
    }

    cold_begin();
    /* ---- CARD ---- */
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

    /* ---- STORY ---- */
    {
        lv_obj_t *p = s_page[PAGE_STORY];
        s_st_title = mk_label(p, PS_TYPE_TITLE, C_ACCENT, 0, PH_STORY_TITLE_Y, "What I found");
        s_st_sum   = mk_label(p, PS_TYPE_MICRO, C_DIM, 0, PH_STORY_SUM_Y, "");
        const int stack = PHAROS_HUD_ROWS * PS_CARD_H + (PHAROS_HUD_ROWS - 1) * PS_CARD_GAP;
        for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) {
            /* The full page of four - the row zones' own geometry, see
             * s_zone_row. story_layout() moves them for a shorter list. */
            const int dy = -stack / 2 + (int)i * (PS_CARD_H + PS_CARD_GAP)
                         + PS_CARD_H / 2 + 8;
            const int w = row_w(i);
            s_st_card[i] = mk_surface(p, w, PS_CARD_H, 0, dy, C_TRACK2,
                                      LV_OPA_COVER, 18);
            s_st_bar[i] = mk_surface(s_st_card[i], 5, PS_CARD_H - 16, 0, 0,
                                     C_ACCENT, LV_OPA_COVER, 3);
            lv_obj_align(s_st_bar[i], LV_ALIGN_LEFT_MID, 8, 0);

            const int age_w = PH_LIST_ASIDE_W, pad = PH_LIST_PAD,
                      chev_w = PH_LIST_CHEV_W;
            const int txt_w = w - pad - age_w - chev_w - 16;
            /* A fact has no age and no chevron, so its value gets the
             * whole card: more of a long name shows before it scrolls. */
            s_st_txt_w[i] = (int16_t)txt_w;
            s_st_full_w[i] = (int16_t)(w - pad - 14);
            lv_obj_t *const lab[2] = { NULL, NULL };
            (void)lab;
            s_st_kick[i] = lv_label_create(s_st_card[i]);
            s_st_name[i] = lv_label_create(s_st_card[i]);
            lv_obj_t *const two[2] = { s_st_kick[i], s_st_name[i] };
            /* The name is what the row is for, and is set a step larger
             * than everything around it. */
            const ps_type_t ty[2] = { PS_TYPE_MICRO, PS_TYPE_BODY };
            const int oy[2] = { STORY_KICK_OY, STORY_NAME_OY };
            for (unsigned k = 0; k < 2; k++) {
                lv_obj_remove_flag(two[k], LV_OBJ_FLAG_SCROLLABLE);
                lv_obj_remove_flag(two[k], LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_text_font(two[k], font_of(ty[k]), 0);
                lv_obj_set_style_text_color(two[k], lv_color_hex(C_TEXT), 0);
                /* WIDTH ALONE IS NOT ENOUGH - SET THE HEIGHT TOO.
                 *
                 * LV_LABEL_LONG_DOT is documented as "break the text and
                 * write dots in the last line". BREAK means wrap: with an
                 * auto height the label grows to two lines and dots the
                 * second, which is how "unclassified" once appeared on a
                 * PROBE row as "unclassifi" with a stray "e" floating out
                 * of the card. A height pinned to one line leaves it no
                 * room to wrap into, so it is cut horizontally; and a cell
                 * whose height cannot change never moves the invalidated
                 * region (lesson 3). */
                lv_obj_set_size(two[k], txt_w, lv_font_get_line_height(font_of(ty[k])));
                /* The kicker is ours and short; the name is the world's
                 * (a network, a device) and scrolls when it is long. */
                lv_label_set_long_mode(two[k], k ? LV_LABEL_LONG_SCROLL_CIRCULAR
                                                 : LV_LABEL_LONG_DOT);
                lv_obj_set_style_text_align(two[k], LV_TEXT_ALIGN_LEFT, 0);
                lv_label_set_text(two[k], "");
                lv_obj_align(two[k], LV_ALIGN_LEFT_MID, pad, oy[k]);
            }
            s_st_age[i] = lv_label_create(s_st_card[i]);
            lv_obj_remove_flag(s_st_age[i], LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(s_st_age[i], LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_text_font(s_st_age[i], font_of(PS_TYPE_MICRO), 0);
            lv_obj_set_style_text_color(s_st_age[i], lv_color_hex(C_DIM), 0);
            lv_obj_set_size(s_st_age[i], age_w,
                            lv_font_get_line_height(font_of(PS_TYPE_MICRO)));
            lv_label_set_long_mode(s_st_age[i], LV_LABEL_LONG_DOT);
            lv_obj_set_style_text_align(s_st_age[i], LV_TEXT_ALIGN_RIGHT, 0);
            lv_label_set_text(s_st_age[i], "");
            lv_obj_align(s_st_age[i], LV_ALIGN_RIGHT_MID, -(chev_w + 10), 0);
            s_st_chev[i] = lv_label_create(s_st_card[i]);
            lv_obj_remove_flag(s_st_chev[i], LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_text_font(s_st_chev[i], font_of(PS_TYPE_BODY), 0);
            lv_obj_set_style_text_color(s_st_chev[i], lv_color_hex(C_DIMMER), 0);
            lv_label_set_text(s_st_chev[i], HUD_CHEVRON);
            lv_obj_align(s_st_chev[i], LV_ALIGN_RIGHT_MID, -10, 0);
            /* A reading, when the row is a label and its value. Every style
             * it will ever change is given here, while the page is being
             * built into external memory: a style first set at paint time
             * is a small allocation from the heap the radio needs. */
            s_st_val[i] = lv_label_create(s_st_card[i]);
            lv_obj_remove_flag(s_st_val[i], LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(s_st_val[i], LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_text_font(s_st_val[i], font_of(PS_TYPE_TITLE), 0);
            lv_obj_set_style_text_color(s_st_val[i], lv_color_hex(C_TEXT), 0);
            lv_obj_set_style_text_align(s_st_val[i], LV_TEXT_ALIGN_RIGHT, 0);
            lv_label_set_long_mode(s_st_val[i], LV_LABEL_LONG_CLIP);
            lv_obj_set_size(s_st_val[i], 40,
                            lv_font_get_line_height(font_of(PS_TYPE_TITLE)));
            lv_label_set_text(s_st_val[i], "");
            lv_obj_align(s_st_val[i], LV_ALIGN_RIGHT_MID, -PH_PAIR_EDGE, 0);
            show(s_st_val[i], false);
            show(s_st_card[i], false);
        }
        s_st_foot = mk_label(p, PS_TYPE_MICRO, C_DIMMER, 0, PH_STORY_FOOT_Y, "");
        s_st_hint = mk_label(p, PS_TYPE_MICRO, C_ACCENT, 0, PH_STORY_HINT_Y, "");

        s_st_keeper = lv_image_create(p);
        lv_obj_remove_flag(s_st_keeper, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(s_st_keeper, LV_OBJ_FLAG_CLICKABLE);
        pharos_keeper_show(s_st_keeper, PH_KEEPER_VIEW_STORY, PH_MOOD_READ_A);
        lv_obj_align(s_st_keeper, LV_ALIGN_CENTER, 0, PH_STORY_KEEPER_Y);
        float_start(s_st_keeper);
        s_st_e1 = mk_label(p, PS_TYPE_TITLE, C_TEXT, 0, PH_STORY_E1_Y, "Nothing yet");
        s_st_e2 = mk_label(p, PS_TYPE_LABEL, C_DIM, 0, PH_STORY_E2_Y,
                           "I\xE2\x80\x99m listening, and I\xE2\x80\x99ll");
        s_st_e3 = mk_label(p, PS_TYPE_LABEL, C_DIM, 0, PH_STORY_E2_Y + 24,
                           "tell you the moment I do.");
    }

    /* ---- GUIDE ----
     *
     * Built once and re-pointed per step rather than rebuilt, because a
     * rebuild inside an animation callback is how you free an object LVGL is
     * still walking. Everything that a given step does not use is hidden. */
    {
        lv_obj_t *p = s_page[PAGE_GUIDE];

        /* The zone outline: a hollow rounded rect that says WHERE. Drawn
         * first so the fingertip pulses on top of it. */
        s_g_ghost = mk_box(p);
        lv_obj_set_style_radius(s_g_ghost, 24, 0);
        lv_obj_set_style_bg_opa(s_g_ghost, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_color(s_g_ghost, lv_color_hex(C_ACCENT), 0);
        lv_obj_set_style_border_width(s_g_ghost, 3, 0);
        lv_obj_set_style_border_opa(s_g_ghost, 160, 0);
        lv_obj_set_size(s_g_ghost, 120, 120);
        lv_obj_center(s_g_ghost);
        show(s_g_ghost, false);

        s_g_finger = mk_surface(p, 54, 54, 0, 0, C_ACCENT, 150, LV_RADIUS_CIRCLE);
        show(s_g_finger, false);

        for (unsigned i = 0; i < 10; i++) {
            s_g_pip[i] = mk_surface(p, 8, 8, 0, PS_Y_GUIDE_PIPS, C_TRACK, LV_OPA_COVER,
                                    LV_RADIUS_CIRCLE);
            show(s_g_pip[i], false);
        }

        s_g_keeper = lv_image_create(p);
        lv_obj_remove_flag(s_g_keeper, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(s_g_keeper, LV_OBJ_FLAG_CLICKABLE);
        pharos_keeper_show(s_g_keeper, PH_KEEPER_VIEW_GUIDE, PH_MOOD_HAPPY);
        lv_obj_align(s_g_keeper, LV_ALIGN_CENTER, 0, PH_GUIDE_KEEPER_Y);
        float_start(s_g_keeper);
        show(s_g_keeper, false);
        s_g_title = mk_label(p, PS_TYPE_TITLE, C_TEXT,   0, PS_Y_GUIDE_TITLE, "");
        s_g_l1    = mk_label(p, PS_TYPE_BODY,  C_DIM,    0, PS_Y_GUIDE_L1, "");
        s_g_l2    = mk_label(p, PS_TYPE_BODY,  C_DIM,    0, PS_Y_GUIDE_L2, "");
        s_g_hint  = mk_label(p, PS_TYPE_LABEL, C_ACCENT, 0, PS_Y_GUIDE_HINT, "");

        /* The four verdict colours, named. This is the single most valuable
         * screen in the guide: it is the key to every other screen. */
        {
            const uint32_t v[4] = { PS_GOOD, PS_WARN, PS_HIGH, PS_BAD };
            /* THE KEY SITS IN THE MIDDLE OF ITS SPACE, BOTH WAYS.
             *
             * It began at -58 with a pitch of 46, so its last row ended five
             * pixels above the sentence beneath it and sixty below the
             * title; and its swatches stood at -112 with the words running
             * right from -72, so the block was forty pixels left of centre
             * with nothing to its right. The longest meaning is about 125 px
             * at LABEL: swatch, gap and words are 187 px together, and that
             * is what is centred. The rows share the room between the title
             * and the first line evenly. */
            for (unsigned i = 0; i < 4; i++) {
                const int dy = -84 + (int)i * 44;
                s_g_swatch[i] = mk_surface(p, 44, 34, -72, dy, v[i],
                                           LV_OPA_COVER, 10);
                s_g_sw_txt[i] = mk_label(p, PS_TYPE_LABEL, C_TEXT, 43, dy, "");
                lv_obj_set_width(s_g_sw_txt[i], 150);
                lv_label_set_long_mode(s_g_sw_txt[i], LV_LABEL_LONG_DOT);
                lv_obj_set_style_text_align(s_g_sw_txt[i], LV_TEXT_ALIGN_LEFT, 0);
                show(s_g_swatch[i], false);
                show(s_g_sw_txt[i], false);
            }
        }

        /* A miniature home ring, so the dots are explained with dots. */
        for (unsigned i = 0; i < 8; i++) {
            s_g_dot[i] = mk_surface(p, 16, 16, 0, 0, PS_GOOD, LV_OPA_COVER,
                                    LV_RADIUS_CIRCLE);
            show(s_g_dot[i], false);
        }

        /* And the evidence chips, explained with chips. */
        {
            static const char *k_names[4] = { "RATE", "SHAPE", "FORGE", "AFTER" };
            const int cw = 84, gap = 6;
            const int total = cw * 4 + gap * 3;
            for (unsigned i = 0; i < 4; i++) {
                const int dx = -total / 2 + (int)i * (cw + gap) + cw / 2;
                s_g_chip[i] = mk_surface(p, cw, 34, dx, 0, C_TRACK2,
                                         LV_OPA_COVER, 17);
                s_g_chip_txt[i] = mk_label(p, PS_TYPE_LABEL, C_DIMMER, dx, 0,
                                           k_names[i]);
                show(s_g_chip[i], false);
                show(s_g_chip_txt[i], false);
            }
        }
    }

    /* ---- BARS (the `screen test` command) ---- */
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

    /* ---- the hold ring: over every page, hidden until a press lasts ---- */
    /* Never hidden: showing or hiding it would repaint all of the glass. */
    s_hold = mk_box(scr);
    lv_obj_set_size(s_hold, 2 * PR_CX, 2 * PR_CX);
    lv_obj_align(s_hold, LV_ALIGN_CENTER, 0, 0);
    lv_obj_remove_flag(s_hold, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_hold, hold_paint, LV_EVENT_DRAW_MAIN, NULL);

    cold_end();
    /* ---- toast ---- */
    s_toast = mk_label(scr, PS_TYPE_LABEL, PS_VOID, 0, 150, "");
    lv_obj_set_style_bg_color(s_toast, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_bg_opa(s_toast, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(s_toast, 10, 0);
    lv_obj_set_style_radius(s_toast, 16, 0);
    lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);

    /* ---- touch zones ----
     *
     * Four quadrant-ish zones on the ordinary pages, swapped for row targets
     * on a list. Every one is well over a fingertip; see ps_touchable(). */
    s_zone_main[0] = mk_zone(scr, 150, 300, -158,  0, nav_event, PHAROS_NAV_PREV);
    s_zone_main[1] = mk_zone(scr, 150, 300,  158,  0, nav_event, PHAROS_NAV_NEXT);
    s_zone_main[2] = mk_zone(scr, 190, 190,    0,  0, nav_event, PHAROS_NAV_SELECT);
    s_zone_main[3] = mk_zone(scr, 300,  84,    0, 176, nav_event, PHAROS_NAV_DETAIL);
    for (unsigned i = 0; i < PHAROS_HUD_ROWS; i++) {
        const int stack = PHAROS_HUD_ROWS * PS_CARD_H + (PHAROS_HUD_ROWS - 1) * PS_CARD_GAP;
        const int dy = -stack / 2 + (int)i * (PS_CARD_H + PS_CARD_GAP) + PS_CARD_H / 2 + 8;
        s_zone_row[i] = mk_zone(scr, ROW_W_MAX + 12, PS_CARD_H + PS_CARD_GAP, 0, dy, row_event, i);
        show(s_zone_row[i], false);
    }
    /* The story page was built as four plain rows; lay it out once, now
     * that the zones it moves exist, so its columns are set by the same
     * code that will set them every time its shape changes. */
    s_st_shape = 0;
    story_layout(PHAROS_HUD_ROWS);
    /* THE BUTTON THAT COULD NOT BE PRESSED.
     *
     * START is drawn at dy +130 and is 56 tall, so it occupies +102..+158.
     * The SELECT zone - the one that actually launches a lens - is 190x190 at
     * the centre, so it stops at +95. The two never overlapped. Pressing the
     * only thing on the page that looks like a button therefore did nothing,
     * or, in its lower half, hit the bottom strip and opened the detail page
     * instead. The centre of the screen worked, which is what the guide
     * teaches, but nothing on the glass said so and the button said otherwise.
     *
     * A drawn control that is not a target where it is drawn is worse than no
     * control at all: it teaches the operator the device is broken. So the
     * button gets a zone of its own, created after the others so it sits above
     * the bottom strip it overlaps, and shown only where the button is. The
     * centre still works too - it is the larger target, and one-handed that
     * matters. */
    s_zone_start = mk_zone(scr, 210, 72, 0, 130, nav_event, PHAROS_NAV_SELECT);
    show(s_zone_start, false);
    /* The live face's action button - above the bottom strip's zone. */
    s_zone_act = mk_zone(scr, 220, 52, 0, PH_LIVE_ACT_Y, nav_event, PHAROS_NAV_ACTION);
    show(s_zone_act, false);

    long_press_time_apply();

    s_zone_page[0] = mk_zone(scr, 300, 74, 0, -186, nav_event, PHAROS_NAV_PREV);
    s_zone_page[1] = mk_zone(scr, 300, 74, 0,  186, nav_event, PHAROS_NAV_NEXT);
    show(s_zone_page[0], false);
    show(s_zone_page[1], false);
    s_zones_detail = 0;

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
    s_h_beam_from = -1;
    s_h_beam_swept = false;
    s_h_dot_px = HOME_DOT_LIVE_PX;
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

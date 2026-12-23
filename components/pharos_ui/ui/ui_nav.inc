/* Pharos UI - ui_nav.inc
 *
 * NAVIGATION: every tap, swipe, hold and button press, and where each
 * one goes.
 *
 * Part of pharos_ui.c, which includes this file: the UI runtime is one
 * translation unit split by topic, so every helper here is static and
 * shares the state in ui_state.inc. See ui/README.md for the map. */

static void on_nav(pharos_nav_t what)
{
    s_nav_pending = (int)what; /* record only - see the note above */
    ui_wake();
}

void pharos_ui_request_nav(pharos_nav_t what)
{
    /* Deliberately the same slot the touch callback writes, so a console-driven
     * test cannot take a different path from a finger. */
    on_nav(what);
}

/* Open the watch a dot names.
 *
 * Picking a watch by hand STOPS the rotation. Somebody who chose Watch did not
 * ask to be moved off it five seconds later, and a device that wandered away
 * from the lens you just opened would be unusable. Long-pressing back to the
 * ring resumes it. */
static void home_open(unsigned i)
{
    if (i >= s_tower.n) {
        return;
    }
    const pharos_lens_t *l = pharos_lens_find(s_tower.w[i].id);
    if (!l) {
        return;
    }
    if (!lens_launchable(l)) {
        if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
            pharos_hud_toast("radio locked");
            pharos_bsp_display_unlock();
        }
        return;
    }
    if (lens_switch(l->id)) { /* which pauses the rotation; see lens_switch */
        s_view = VIEW_LIVE;
        /* Keep the browser's cursor with the ring, so leaving a lens the old
         * way lands somewhere that makes sense. */
        for (unsigned k = 0; k < s_order_n; k++) {
            if (s_order[k] == l) {
                s_cursor = k;
                break;
            }
        }
        ESP_LOGI(TAG, "watchtower: opened %s (rotation paused)", l->id);
    } else if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
        /* A press that silently does nothing reads as a dead screen. */
        pharos_hud_toast("would not start" UI_DOT "try again");
        pharos_bsp_display_unlock();
    }
}

/* Start detector `at` of the drawer. */
static void drawer_open(unsigned at)
{
    if (at >= s_order_n || !s_order[at]) return;
    const pharos_lens_t *l = s_order[at];
    s_cursor = at;
    if (!lens_launchable(l)) {
        if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
            pharos_hud_toast("radio locked");
            pharos_bsp_display_unlock();
        }
        return;
    }
    if (lens_switch(l->id)) {
        s_view = VIEW_LIVE;
        s_stop = -2; /* from the drawer */
        ESP_LOGI(TAG, "started %s", l->id);
    } else if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
        pharos_hud_toast("would not start");
        pharos_bsp_display_unlock();
    }
}

/* Filed from LVGL's task. Record and return - see pharos_hud.h. */
static void hud_home_cb(unsigned dot)
{
    s_home_tap = (int)dot;
    ui_wake();
}

/* Filed from LVGL's task. Record and return - see pharos_hud.h. */
static void hud_row_cb(unsigned row_on_page)
{
    s_row_pending = (int)row_on_page;
    ui_wake();
}

/* A dot touched on the ring. Same rule as everywhere else: LVGL's callback
 * records, the UI task acts. */
static void home_apply(void)
{
    const int want = s_home_tap;
    s_home_tap = -1;
    if (want < 0 || s_view != VIEW_HOME) {
        return;
    }
    /* The middle of the ring: "tell me more about all of this". The Survey is
     * the accumulated picture of the place - every network and device seen
     * this session - which is exactly what somebody reaching for the centre of
     * a summary screen is asking for. */
    if ((unsigned)want == PHAROS_HUD_HOME_CORE) {
        /* The keeper is in the middle now, and touching it is asking it
         * what it found. Same as the centre press in nav_apply. */
        on_nav(PHAROS_NAV_SELECT);
        return;
    }
    if ((unsigned)want >= s_home_map_n) {
        return;
    }
    /* A light is a question, and its page is the place of that name on the
     * row: the answer, then the checks behind it. The ring keeps turning
     * under a family page, so asking costs no listening. */
    s_home_sel = (unsigned)want;
    go_stop((int)UI_MODE_OF_GROUP(s_home_map[want]), 1);
}

static void row_apply(void)
{
    const int want = s_row_pending;
    s_row_pending = -1;
    if (want >= 0 && s_view == VIEW_BROWSE && s_browse_tools && s_order_n) {
        drawer_open(((s_cursor % s_order_n) / PHAROS_HUD_ROWS) * PHAROS_HUD_ROWS +
                    (unsigned)want);
        return;
    }
    if (want >= 0 && s_view == VIEW_HOME) {
        /* The console's `tap N` on the home page presses light N, so a
         * bench walk can open a question the way a finger does. Same path
         * from here on as a touch; only the hit test is not exercised. */
        s_home_tap = want;
        home_apply();
        return;
    }
    if (want >= 0 && s_view == VIEW_FAMILY) {
        family_open(s_fam_page * PHAROS_HUD_ROWS + (unsigned)want);
        return;
    }
    if (want >= 0 && s_view == VIEW_QUICK) {
        switch (want) {
        case 0: {   /* brightness: 25, 50, 75, 100 */
            const uint8_t cur = pharos_theme_brightness();
            const uint8_t next = cur < 25u ? 25u : cur < 50u ? 50u
                               : cur < 75u ? 75u : cur < 100u ? 100u : 25u;
            pharos_theme_set_brightness(next);
            break;
        }
        case 1:
            /* SOUND: ON, QUIET FOR AN HOUR, MUTED, AND ROUND AGAIN.
             *
             * It used to switch the quiet hour and nothing else, so on a
             * device that was muted (the lasting switch, in System) the
             * tile read "Muted", took the tap, started an hour nobody could
             * see, and still read "Muted". A tile that is drawn as a button
             * does what it shows in every state it can be in. */
            if (!pharos_audio_present()) {
                break;
            }
            if (!pharos_audio_enabled()) {
                s_quiet_until_us = 0;
                pharos_audio_set_enabled(true);
                /* It says so itself: the setting is heard to have worked. */
                pharos_audio_alert(PHAROS_ALERT_ACK);
            } else if (quiet_now()) {
                s_quiet_until_us = 0;
                pharos_audio_set_enabled(false);
            } else {
                s_quiet_until_us = (uint64_t)esp_timer_get_time() + QUIET_US;
            }
            break;
        case 2:
            pharos_theme_saver_toggle();
            break;
        case 3:
            pharos_theme_keeper_next();
            break;
        default:
            break;
        }
        return;
    }
    if (want >= 0 && s_view == VIEW_STORY) {
        int16_t idx[STORY_MAX];
        const unsigned n = story_shown(idx, STORY_MAX);
        const int at = story_find_at((unsigned)want, n);
        if (at >= 0) {
            open_entry(idx[at], VIEW_STORY);
        }
        return;
    }
    if (want < 0 || (s_view != VIEW_DETAIL && s_view != VIEW_OPENED)) {
        return;
    }
    if (s_view == VIEW_OPENED) {
        /* An opened row is a page of readings, not a menu. Touching it closes
         * it, which is what a finger reaching for a full-screen page means. */
        s_view = VIEW_DETAIL;
        s_detail_page = s_opened_row / PHAROS_HUD_ROWS;
        return;
    }
    const pharos_lens_t *live = pharos_lens_active();
    if (!live || !live->row) {
        return;
    }
    const unsigned abs_row = s_detail_page * PHAROS_HUD_ROWS + (unsigned)want;

    /* Never act on a row that is not there. The last page is usually short,
     * and without this a press below the final row would edit or open
     * whatever index happened to be one past the end of the list. */
    struct pharos_lens_row probe;
    memset(&probe, 0, sizeof(probe));
    if (!live->row(abs_row, &probe)) {
        return;
    }
    s_detail_cursor = abs_row;

    if (live->row_edit && live->row_edit(abs_row)) {
        return;
    }
    if (live->row_expand) {
        s_opened_row = abs_row;
        s_detail_page = 0;
        s_view = VIEW_OPENED;
    }
}

/* LEAVING A PAGE PUTS THE RING BACK AS ITS OWNER CHOSE IT.
 *
 * Every way out of a check set the ring running, and going home forgot the
 * pause as well, so the one pause the owner can choose - the top row of the
 * Ring page - lasted exactly until they left that page. A pause chosen
 * there now stands until the front page's "tap me to start watching", the
 * same row, or a restart. */
static bool ring_wanted(void)
{
    return !s_ring_paused_by_hand;
}

/* HOME, PROPERLY. Setting VIEW_HOME alone left whatever lens was running
 * still holding the radio under a ring that said "not watching", and the
 * row position pointing at the place it came from. */
static void go_home(void)
{
    lens_halt();
    s_tower_on = ring_wanted();
    s_browse_tools = false;
    s_view = VIEW_HOME;
    s_stop = 0;
}

/* Open member `at` of the current family: its live face, with the family
 * as the place to come back to. */
static void family_open(unsigned at)
{
    const unsigned n = fam_count(s_fam);
    if (at >= n) return;
    const pharos_lens_t *l = pharos_lens_find(k_modes[s_fam].members[at]);
    if (!l) return;
    if (!lens_launchable(l)) {
        if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
            pharos_hud_toast("radio locked");
            pharos_bsp_display_unlock();
        }
        return;
    }
    if (lens_switch(l->id)) {
        s_tower_on = false;
        s_tower_pending = NULL;
        s_view = VIEW_LIVE;
        s_stop = (int)s_fam; /* back climbs to the family, edges move along */
        ESP_LOGI(TAG, "%s -> %s", k_modes[s_fam].title, l->id);
    } else if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
        pharos_hud_toast("would not start");
        pharos_bsp_display_unlock();
    }
}

/* Arrive at place `to` of the row, moving in direction `dir` (+1/-1). A
 * place whose lens cannot start right now is stepped over rather than
 * stranding the operator on a toast. */
static void go_stop(int to, int dir)
{
    for (unsigned tries = 0; tries < UI_MODE_N; tries++) {
        to = (int)(((unsigned)(to + (int)UI_MODE_N)) % UI_MODE_N);
        if (to == 0) {
            lens_halt();
            s_tower_on = ring_wanted();
            s_browse_tools = false;
            s_view = VIEW_HOME;
            s_stop = 0;
            return;
        }
        if (k_modes[to].members) {
            /* A family page reads the watchtower, so the ring keeps turning
             * underneath it; whatever lens was open by hand is let go. */
            lens_halt();
            s_tower_on = ring_wanted();
            s_browse_tools = false;
            s_view = VIEW_FAMILY;
            s_stop = to;
            s_fam = (unsigned)to;
            s_fam_page = 0;
            paint_family();
            return;
        }
        const pharos_lens_t *m = pharos_lens_find(k_modes[to].lens);
        if (m && lens_launchable(m) && lens_switch(m->id)) {
            s_tower_on = false;
            s_tower_pending = NULL;
            s_view = VIEW_LIVE;
            s_stop = to;
            s_mode_cursor = (unsigned)to;
            ESP_LOGI(TAG, "place %s -> %s", k_modes[to].title, m->id);
            return;
        }
        ESP_LOGW(TAG, "place %s unavailable, stepping over", k_modes[to].title);
        to += dir;
    }
}

/* One step in from a check's page: who and what for a check; straight to
 * its rows for a tool, whose rows ARE the page (settings, the ring). */
static void check_open_more(const pharos_lens_t *live)
{
    if (!live) {
        return;
    }
    if (ph_check_of(live->id) || !live->row) {
        s_who_page = 0;
        s_view = VIEW_ADVICE;
        return;
    }
    s_detail_page = 0;
    s_detail_cursor = 0;
    s_view = VIEW_DETAIL;
}

/* HOW FAR BELOW HOME A PAGE IS, for telling "back" from "on" (ph_travel).
 * Home, then the pages one move away (a place, what I found, the pull-down),
 * then a check's face or a find's card, and down through its pages. */
static int view_depth(view_t v)
{
    switch (v) {
    case VIEW_HOME:   return 0;
    case VIEW_LIVE:
    case VIEW_ITEM:
    case VIEW_ALERT:  return 2;
    case VIEW_ADVICE:
    case VIEW_TECH:   return 3;
    case VIEW_DETAIL: return 4;
    case VIEW_OPENED: return 5;
    default:          return 1;
    }
}

/* TELL THE FACE WHICH WAY THIS PAGE WAS ARRIVED AT, just before painting
 * it, so its heading can settle in from that side (pharos_hud_travel).
 *
 * Asked at PAINT time, from what was last painted, and not when the input
 * is applied. The first version compared before and after the input - and
 * half the handlers paint the new page themselves, at once, so the page
 * was already on the glass when the direction was worked out, and the
 * heading set off a quarter of a second late, on the next repaint. What
 * was painted last is the only "before" every painter agrees on.
 *
 * Only for a change somebody made. A page turning within itself or simply
 * repainting has not changed view or place, so nothing is said. An alert
 * putting itself in front is nobody going anywhere: it cuts in. */
static void travel_tell(void)
{
    const view_t v0 = s_painted_view;
    const unsigned fam0 = s_painted_fam;
    if (s_view == v0 && s_fam == fam0) {
        return;
    }
    const int nav = s_travel_nav;
    s_painted_view = s_view;
    s_painted_fam = s_fam;
    s_travel_nav = -1;
    if (s_view == VIEW_ALERT) {
        return;
    }
    const bool prev = (nav == (int)PHAROS_NAV_PREV || nav == (int)PHAROS_NAV_SWIPE_PREV);
    const bool next = (nav == (int)PHAROS_NAV_NEXT || nav == (int)PHAROS_NAV_SWIPE_NEXT);
    /* AN EDGE OR A SWIPE GOES THE WAY IT POINTS, wherever it leads: to the
     * place before or after, back out of an opened page (a swipe right),
     * or from a check's face straight on to the next place. THE ROOM is a
     * place on the row like the others, so stepping round onto it is a move
     * along and not "up". Everything else - a row or a light pressed, the
     * hold for home - is told by depth: down is on, up is back. */
    const int dir = (prev || next)
                        ? ph_travel(1, 1, prev ? -1 : 1)
                        : ph_travel(view_depth(v0), view_depth(s_view), 0);
    if (dir) {
        pharos_hud_travel(dir);
    }
}

/* What every page painter calls once it holds the display: say which way
 * we came, then make sure there is a face to paint on. */
static void face_begin(void)
{
    travel_tell();
    pharos_hud_create();
}

/* BACK, ONE STEP, from any page below a place. */
static void step_back(void)
{
    const pharos_lens_t *live = pharos_lens_active();
    switch (s_view) {
    case VIEW_OPENED:
        s_view = VIEW_DETAIL;
        s_detail_page = s_opened_row / PHAROS_HUD_ROWS; /* where it was */
        s_detail_cursor = s_opened_row;
        return;
    case VIEW_DETAIL:
        s_who_page = 0;
        s_view = (live && ph_check_of(live->id)) ? VIEW_ADVICE : VIEW_LIVE;
        return;
    case VIEW_ADVICE:
        s_view = VIEW_LIVE;
        return;
    case VIEW_TECH:
        s_view = VIEW_ITEM;
        return;
    case VIEW_STORY:
        go_stop(0, 1);
        return;
    default:
        return;
    }
}

/* The page being read, and how many there are, for the pages that turn
 * here. False for a page that does not: its rows are counted as they are
 * painted, or it has only the one. */
static bool page_turn(int by)
{
    unsigned *at = NULL;
    unsigned n = 0;
    switch (s_view) {
    case VIEW_STORY: {
        int16_t idx[STORY_MAX];
        at = &s_story_page;
        n = story_shown(idx, STORY_MAX);
        break;
    }
    case VIEW_TECH:
        if (s_item < 0 || (unsigned)s_item >= s_sight.n) return false;
        at = &s_who_page;
        n = item_facts(&s_sight.it[s_item], s_item, (uint64_t)esp_timer_get_time());
        break;
    case VIEW_FAMILY:
        at = &s_fam_page;
        n = fam_count(s_fam);
        break;
    case VIEW_DETAIL:
    case VIEW_OPENED:
        /* Clamped by the paint, which is what counts a detector's rows. */
        if (by < 0 && !s_detail_page) return false;
        s_detail_page += (by < 0) ? -1 : 1;
        s_detail_cursor = s_detail_page * PHAROS_HUD_ROWS;
        return true;
    default:
        return false;
    }
    const unsigned pages = n ? (n + PHAROS_HUD_ROWS - 1u) / PHAROS_HUD_ROWS : 1u;
    if (by < 0 ? *at == 0u : *at + 1u >= pages) return false;
    *at += (by < 0) ? -1 : 1;
    return true;
}

/* A HOLD IS HOME, FROM EVERY PAGE, IN ONE.
 *
 * The device says "hold anywhere to come home" and it was only true of
 * some of it: from a check it went to the place's sheet, from the rows
 * one page back, from a card to wherever the card had interrupted. Four
 * holds from an opened row. Back is a swipe now (step_back), so the hold
 * can mean the one thing it says.
 *
 * What was laid over home itself is only taken off it: going home
 * properly also starts the ring, and a ring somebody paused is not
 * restarted by closing the settings. */
static void nav_hold_home(void)
{
    const bool over_home =
        (s_view == VIEW_QUICK && s_quick_back == VIEW_HOME) ||
        (s_view == VIEW_AWAY && s_away_back == VIEW_HOME) ||
        ((s_view == VIEW_ALERT || s_view == VIEW_ITEM || s_view == VIEW_TECH) &&
         s_card_back == VIEW_HOME);
    if (over_home) {
        s_item = -1;
        s_view = VIEW_HOME;
    } else {
        go_home();
    }
    ESP_LOGI(TAG, "held: home");
}

/* WHILE YOU WERE AWAY: a press opens what was found, anything else puts the
 * page away. */
static void nav_away(pharos_nav_t nav)
{
    if (nav == PHAROS_NAV_SELECT || nav == PHAROS_NAV_DETAIL) {
        s_story_page = 0;
        s_view = VIEW_STORY;
    } else {
        s_view = s_away_back;
        if (s_view == VIEW_BROWSE) paint_browse();
    }
}

/* A page turned under the finger. True when the gesture was used up. */
static bool nav_turn(pharos_nav_t nav, bool swipe)
{
    /* UNDER A CHECK, VERTICAL MEANS "MORE OF THIS": swipe up goes one step
     * in (who and what, then the numbers), swipe down comes one step back
     * out. The settings sheet pulls down from everywhere else. */
    if (s_view == VIEW_ADVICE && (nav == PHAROS_NAV_PULL_DOWN ||
                                  (nav == PHAROS_NAV_PREV && swipe))) {
        if (s_who_page) {
            s_who_page--;
        } else {
            step_back();
        }
        return true;
    }
    /* A LIST TURNS UNDER THE FINGER. Up for what is below and down for what
     * is above, as every list does; sideways does the same. Down or right
     * from the first page is back, one step - which is what the hint on
     * these pages had been promising of the swipe right. */
    if (s_view == VIEW_DETAIL || s_view == VIEW_OPENED || s_view == VIEW_TECH ||
        s_view == VIEW_STORY) {
        if (nav == PHAROS_NAV_PUSH_UP || (nav == PHAROS_NAV_NEXT && swipe)) {
            (void)page_turn(1);
            return true;
        }
        if (nav == PHAROS_NAV_PULL_DOWN || (nav == PHAROS_NAV_PREV && swipe)) {
            if (!page_turn(-1)) {
                step_back();
            }
            return true;
        }
    }
    /* A place's sheet turns the same way, but sideways is another place,
     * and down from its first page is still the settings. */
    if (s_view == VIEW_FAMILY &&
        (nav == PHAROS_NAV_PUSH_UP || nav == PHAROS_NAV_PULL_DOWN)) {
        if (page_turn(nav == PHAROS_NAV_PUSH_UP ? 1 : -1)) {
            paint_family();
            return true;
        }
        if (nav == PHAROS_NAV_PUSH_UP) {
            return true;
        }
    }
    return false;
}

/* WHO AND WHAT, behind a check. A tap turns its pages and then
 * goes on to the detector's own numbers; a swipe right, or the
 * left edge on the first page, is back. A hold never
 * gets here: it went home (nav_hold_home). */
static void nav_advice(pharos_nav_t nav, bool swipe)
{
    const pharos_lens_t *live = pharos_lens_active();
    struct pharos_lens_display d;
    memset(&d, 0, sizeof(d));
    const bool have = live && live->display && live->display(&d);
    const unsigned n = live
        ? check_facts(live, &d, have, (uint64_t)esp_timer_get_time()) : 0u;
    const unsigned pages = n ? (n + PHAROS_HUD_ROWS - 1u) / PHAROS_HUD_ROWS : 1u;
    switch (nav) {
    case PHAROS_NAV_SELECT:
    case PHAROS_NAV_DETAIL:
    case PHAROS_NAV_NEXT:
        if (nav == PHAROS_NAV_NEXT && swipe && s_who_page + 1u >= pages) {
            return; /* nothing lies to the right of the last page */
        }
        if (s_who_page + 1u < pages) {
            s_who_page++;
        } else if (nav != PHAROS_NAV_NEXT && live && live->row) {
            s_detail_page = 0;
            s_detail_cursor = 0;
            s_view = VIEW_DETAIL;
        } else {
            s_who_page = 0;
            if (nav != PHAROS_NAV_NEXT) {
                s_view = VIEW_LIVE;
            }
        }
        return;
    case PHAROS_NAV_PREV:
        if (!swipe && s_who_page) {
            s_who_page--;
        } else {
            s_view = VIEW_LIVE;
        }
        return;
    default:
        s_view = VIEW_LIVE;
        return;
    }
}

/* QUICK SETTINGS: a pull down from anywhere; up, a hold or a sideways
 * swipe puts them away and returns to where you were. */
static void nav_quick(pharos_nav_t nav, bool swipe)
{
    /* One page: the strips have nothing to turn. A tap on one does
     * nothing, and the hint under the rows no longer says "more". */
    if (nav == PHAROS_NAV_DETAIL ||
        (!swipe && (nav == PHAROS_NAV_NEXT || nav == PHAROS_NAV_PREV))) {
        return;
    }
    if (nav == PHAROS_NAV_PUSH_UP || nav == PHAROS_NAV_HOME || swipe) {
        s_view = s_quick_back;
        if (s_view == VIEW_BROWSE) paint_browse();
    }
}

/* THE ALERT AND THE CARD. A press opens the whole story; a hold, or a
 * swipe, puts the operator back where they were. */
static void nav_card(pharos_nav_t nav)
{
    /* THE CARD'S OWN BUTTON (card_action_for). */
    if (nav == PHAROS_NAV_ACTION) {
        const char *act = card_action_for(s_item);
        if (!act) {
            return; /* no button is drawn: nothing was pressed */
        }
        psg_item_t *it = &s_sight.it[s_item];
        const char *said = "cleared";
        if (it->cat == PCAT_TRACKER) {
            if (!pharos_lens_vigil_mark_known_addr(it->addr)) {
                if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
                    pharos_hud_toast("could not save that");
                    pharos_bsp_display_unlock();
                }
                return;
            }
            /* Yours: off every list and count, not only the front page. */
            psg_retire(&s_sight, s_item);
            said = "marked as yours";
        }
        psg_dismiss(&s_sight, s_item);
        ESP_LOGI(TAG, "finding %d: %s", s_item, said);
        if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
            pharos_hud_toast(said);
            pharos_bsp_display_unlock();
        }
        close_card();
        return;
    }
    /* AN ATTACK'S CARD. While it is live the press opens the numbers;
     * once it has stopped the same press clears it and goes home - the
     * card's own hint line says which. The bottom strip is still
     * everything found. */
    if (nav == PHAROS_NAV_SELECT && s_item >= 0 && (unsigned)s_item < s_sight.n &&
        s_sight.it[s_item].cat == PCAT_ATTACK) {
        const uint64_t now = (uint64_t)esp_timer_get_time();
        const int wi = attack_watch_of(s_item);
        if (wi >= 0 && s_tower.w[wi].hostile_us) {
            if (!attack_live(wi, now)) {
                findings_acknowledge("cleared");
                /* Home if the ring runs; a paused ring must not be
                 * restarted by a clear, so that goes back instead. */
                if (s_tower_on) {
                    go_home();
                } else {
                    close_card();
                }
                return;
            }
            s_who_page = 0;
            s_view = VIEW_TECH;
            return;
        }
        /* No frame clock for this watch. Once nothing is hot the tap
         * clears it here, where the finding is explained; it could only
         * be cleared from home, by a tap that did not say so. */
        if (card_clears(now)) {
            findings_acknowledge("cleared");
            if (s_tower_on) {
                go_home();
            } else {
                close_card();
            }
            return;
        }
    }
    if (nav == PHAROS_NAV_DETAIL || nav == PHAROS_NAV_SELECT) {
        if (s_view == VIEW_ITEM) {
            /* The card's press goes one level deeper: the numbers. */
            s_who_page = 0;
            s_view = VIEW_TECH;
            return;
        }
        s_story_page = 0;
        s_view = VIEW_STORY;
        return;
    }
    close_card();
}

/* TECHNICAL DETAILS: the edges and the strips turn pages; a hold, or a
 * press past the last page, goes back to the card. */
static void nav_tech(pharos_nav_t nav)
{
    switch (nav) {
    case PHAROS_NAV_NEXT:
    case PHAROS_NAV_SELECT:
        s_who_page++;   /* clamped, or wrapped back, at paint */
        return;
    case PHAROS_NAV_PREV:
        if (s_who_page) s_who_page--;
        return;
    default:
        s_view = VIEW_ITEM;
        return;
    }
}

/* WHAT I FOUND: the edges turn pages, a row opens its card, a hold goes
 * home. */
static void nav_story(pharos_nav_t nav)
{
    int16_t idx[STORY_MAX];
    const unsigned n = story_shown(idx, STORY_MAX);
    const unsigned pages = n ? (n + PHAROS_HUD_ROWS - 1u) / PHAROS_HUD_ROWS : 1u;
    switch (nav) {
    case PHAROS_NAV_NEXT:
        if (s_story_page + 1u < pages) s_story_page++;
        return;
    case PHAROS_NAV_PREV:
        if (s_story_page) s_story_page--;
        return;
    case PHAROS_NAV_HOME:
        go_stop(0, 1);
        return;
    case PHAROS_NAV_SELECT: {
        /* The middle opens the top row of the page: a press that does
         * nothing is the one thing this device has learned not to do. */
        const unsigned at = s_story_page * PHAROS_HUD_ROWS;
        if (at < n) {
            open_entry(idx[at], VIEW_STORY);
        }
        return;
    }
    default:
        return;
    }
}

/* SIDEWAYS: along the row of places, or through a sheet's pages. True when
 * the gesture was used up. */
static bool nav_row(pharos_nav_t nav, bool swipe)
{
    /* A PLACE SHEET'S STRIPS TURN ITS PAGES. The sheet is drawn as a list,
     * whose top and bottom strips send PREV and NEXT - which this block
     * took for "change place", while the page turn listened for a strip
     * that is hidden on lists. So the second page of ATTACKED? and THIS
     * PLACE - password theft, jamming, oversharing phones - could not be
     * reached by a finger at all. Now a tap on a strip turns the page (no
     * wrap: the top of page one goes nowhere) and only a SWIPE changes
     * place. Found in the 2026-12-01 interface review. */
    if ((nav == PHAROS_NAV_NEXT || nav == PHAROS_NAV_PREV) && !swipe &&
        s_view == VIEW_FAMILY) {
        const unsigned fn = fam_count(s_fam);
        const unsigned fpages = (fn + PHAROS_HUD_ROWS - 1u) / PHAROS_HUD_ROWS;
        if (fpages > 1u) {
            if (nav == PHAROS_NAV_NEXT && s_fam_page + 1u < fpages) {
                s_fam_page++;
            } else if (nav == PHAROS_NAV_PREV && s_fam_page > 0u) {
                s_fam_page--;
            }
            paint_family();
            return true;
        }
    }
    /* OUT OF A CHECK, LEFT IS THE SHEET IT WAS OPENED FROM, on the page it
     * was opened from. It used to be the place before that one. */
    if (nav == PHAROS_NAV_PREV && s_view == VIEW_LIVE && s_stop > 0 &&
        (unsigned)s_stop < UI_MODE_N && k_modes[s_stop].members) {
        lens_halt();
        s_tower_on = ring_wanted();
        s_browse_tools = false;
        s_fam = (unsigned)s_stop;
        s_view = VIEW_FAMILY;
        paint_family();
        return true;
    }
    /* ALONG THE ROW. From home, from a place's live face, and - by swipe
     * only - from the drawer, whose edges step its own list. */
    if ((nav == PHAROS_NAV_NEXT || nav == PHAROS_NAV_PREV) &&
        (s_view == VIEW_HOME || s_view == VIEW_FAMILY ||
         (s_view == VIEW_LIVE && s_stop != -2) ||
         (s_view == VIEW_BROWSE && s_browse_tools && swipe))) {
        const int dir = (nav == PHAROS_NAV_NEXT) ? 1 : -1;
        /* A watch opened from a ring dot sits beside home in the row. The
         * drawer is always TOOLS, however it was reached: an edge back out
         * of a detector left s_stop at -2 and a swipe then went to the
         * wrong place, or back into the drawer and appeared to do nothing. */
        const int at = (s_view == VIEW_BROWSE) ? (int)UI_MODE_TOOLS
                     : (s_stop < 0 ? 0 : s_stop);
        go_stop(at + dir, dir);
        return true;
    }
    return false;
}

/* A PLACE'S SHEET: a list of the checks that live there. */
static void nav_family(pharos_nav_t nav)
{
    const unsigned n = fam_count(s_fam);
    const unsigned pages = (n + PHAROS_HUD_ROWS - 1u) / PHAROS_HUD_ROWS;
    switch (nav) {
    case PHAROS_NAV_DETAIL:
        /* The bottom strip turns the page; the edges stay the ring's. */
        if (pages > 1u) {
            s_fam_page = (s_fam_page + 1u) % pages;
            paint_family();
        }
        return;
    case PHAROS_NAV_SELECT: {
        /* The middle opens the member that has the most to say. */
        const uint64_t now = (uint64_t)esp_timer_get_time();
        unsigned best = 0;
        uint8_t best_lv = 0;
        bool any = false;
        for (unsigned i = 0; i < n; i++) {
            const pharos_lens_t *l = pharos_lens_find(k_modes[s_fam].members[i]);
            if (!l) continue;
            char b[24], a[16];
            uint8_t lv;
            member_reading(l, b, sizeof b, a, sizeof a, &lv, now);
            if (!any || lv > best_lv) { best = i; best_lv = lv; any = true; }
        }
        if (any) family_open(best);
        return;
    }
    case PHAROS_NAV_HOME:
    default:
        go_home();
        return;
    }
}

/* HOME. */
static void nav_home(pharos_nav_t nav)
{
    switch (nav) {
    case PHAROS_NAV_SELECT: {
        /* THE TAP DOES WHAT THE LINE UNDER THE WORD SAYS.
         *
         * It cleared whatever was remembered as soon as nothing was hot,
         * under a line that still read "stay off Wi-Fi here": the first
         * tap of somebody asking what had happened threw the answer
         * away. Now it clears only while the line offers to. With an
         * attack nobody has answered it opens that attack's card. */
        if (!s_tower_on) {
            s_ring_paused_by_hand = false; /* "tap me to start watching" */
            s_tower_on = true;
            return;
        }
        if (s_home_clears) {
            s_home_clears = false;
            findings_acknowledge("cleared");
            return;
        }
        {
            const psg_item_t *worst = psg_worst(&s_sight, PH_FILTER_DEFAULT);
            if (worst && worst->cat == PCAT_ATTACK && !worst->acked) {
                open_card((int)(worst - s_sight.it), VIEW_HOME);
                return;
            }
        }
        /* Otherwise the middle - the keeper - is "tell me everything". */
        s_story_page = 0;
        s_view = VIEW_STORY;
        return;
    }
    case PHAROS_NAV_DETAIL:
        s_story_page = 0;
        s_view = VIEW_STORY;
        return;
    case PHAROS_NAV_HOME:
    default:
        /* A HOLD ON THE FRONT PAGE DOES NOTHING NOW.
         *
         * It used to open the ring editor - a settings page, reached by
         * a gesture nothing on the glass mentions, from the one screen
         * somebody is most likely to be holding while they walk. The
         * hold is also what every other page uses for "back", so the
         * single most practised gesture on the device had one screen
         * where it meant "configure the rotation" instead, and pressing
         * it there stopped the watchtower.
         *
         * The ring editor is in TOOLS, under its own name, where
         * somebody who wants it can read what it is first. Home is
         * already home; a hold here has nothing to go back to. */
        return;
    }
}

/* The live face's own button. */
static void nav_action(void)
{
    const pharos_lens_t *live = pharos_lens_active();
    if (s_view == VIEW_LIVE && live && live->on_select) {
        live->on_select();
    }
}

/* The bottom strip, on a check and on its rows. */
static void nav_detail(void)
{
    /* Only meaningful while something is running and has rows to show. */
    const pharos_lens_t *live = pharos_lens_active();
    if (s_view == VIEW_DETAIL) {
        s_view = VIEW_LIVE;
        return;
    }
    /* ONE STRIP, THREE STOPS: verdict, then what to do, then the numbers.
     *
     * The strip already meant "show me what you actually found", and the
     * advice is the first answer to that - the face can only fit two lines
     * of it and the engines write a hundred characters. Putting the full
     * text one tap in costs no new gesture to learn, and it sits in
     * reading order ahead of the rows it tells you what to do about. */
    if (s_view == VIEW_LIVE) {
        check_open_more(live);
    }
}

/* One on, and one back. True when that was a page turned; false when it was
 * a step along the drawer, which list_step() finishes. */
static bool nav_next(void)
{
    /* In DETAIL the sides move the CURSOR rather than changing lens - you
     * are reading, not browsing, and losing your place to a stray tap
     * would make a long list unusable. The page follows the cursor, so
     * nobody has to move both. */
    if (s_view == VIEW_DETAIL || s_view == VIEW_OPENED) {
        /* PAGE, not step. Rows are touched directly now, so the side
         * controls no longer have to walk a cursor to reach one - and a
         * control that moves by a whole screen is worth its size. */
        s_detail_page++;
        s_detail_cursor = s_detail_page * PHAROS_HUD_ROWS;
        return true;
    }
    if (s_view == VIEW_BROWSE && !s_browse_tools) {
        s_mode_cursor = (s_mode_cursor + 1u) % UI_MODE_N;
        paint_browse();
        return true;
    }
    /* The drawer is a list now: an edge turns a whole page. Out of a
     * detector opened from it, an edge comes back to its page. */
    if (s_view == VIEW_BROWSE && s_browse_tools) {
        const unsigned per = PHAROS_HUD_ROWS;
        const unsigned pages = (s_order_n + per - 1u) / per;
        s_cursor = (((s_cursor % s_order_n) / per + 1u) % pages) * per;
    } else if (s_view != VIEW_LIVE) {
        s_cursor = (s_cursor + 1u) % s_order_n;
    }
    return false;
}

static bool nav_prev(void)
{
    if (s_view == VIEW_DETAIL || s_view == VIEW_OPENED) {
        if (s_detail_page) {
            s_detail_page--;
        }
        s_detail_cursor = s_detail_page * PHAROS_HUD_ROWS;
        return true;
    }
    if (s_view == VIEW_BROWSE && !s_browse_tools) {
        s_mode_cursor = (s_mode_cursor + UI_MODE_N - 1u) % UI_MODE_N;
        paint_browse();
        return true;
    }
    if (s_view == VIEW_BROWSE && s_browse_tools) {
        const unsigned per = PHAROS_HUD_ROWS;
        const unsigned pages = (s_order_n + per - 1u) / per;
        s_cursor = (((s_cursor % s_order_n) / per + pages - 1u) % pages) * per;
    } else if (s_view != VIEW_LIVE) {
        s_cursor = (s_cursor + s_order_n - 1u) % s_order_n;
    }
    return false;
}

static void list_step(void)
{
    /* Stepping the list stops whatever is running, so the reading
     * on screen always belongs to the lens named above it. */
    if (s_view == VIEW_LIVE) {
        lens_halt();
        s_view = VIEW_BROWSE;
    }
    paint_browse();
}

/* The place the mode page is showing. */
static void mode_open(void)
{
    const unsigned sel = s_mode_cursor % UI_MODE_N;
    if (sel == UI_MODE_TOOLS) {
        /* One level in, to the full list. Back comes out again. */
        s_browse_tools = true;
        paint_browse();
        return;
    }
    if (!k_modes[sel].lens) {
        /* THE ROOM. Not a lens - it is the rotation, which is what
         * the device does when nobody has asked it for anything in
         * particular, and the only screen that sees all of it. */
        lens_halt();
        s_tower_on = ring_wanted();
        s_view = VIEW_HOME;
        return;
    }
    const pharos_lens_t *m = pharos_lens_find(k_modes[sel].lens);
    if (!m || !lens_launchable(m)) {
        if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
            pharos_hud_toast(m ? "radio locked" : "not available");
            pharos_bsp_display_unlock();
        }
        return;
    }
    if (lens_switch(m->id)) {
        s_tower_on = false;
        s_tower_pending = NULL;
        s_view = VIEW_LIVE;
        for (unsigned i = 0; i < s_order_n; i++) {
            if (s_order[i] && strcmp(s_order[i]->id, m->id) == 0) {
                s_cursor = i;
                break;
            }
        }
        ESP_LOGI(TAG, "mode %s -> %s", k_modes[sel].title, m->id);
    }
}

/* The detector the drawer is on. */
static void drawer_start(void)
{
    const pharos_lens_t *l = s_order[s_cursor % s_order_n];
    if (!l) {
        return;
    }
    if (!lens_launchable(l)) {
        if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
            pharos_hud_toast("radio locked");
            pharos_bsp_display_unlock();
        }
        return;
    }
    if (lens_switch(l->id)) {
        s_view = VIEW_LIVE;
        s_stop = -2; /* from the drawer: its edges step the drawer */
        ESP_LOGI(TAG, "started %s", l->id);
    } else {
        ESP_LOGW(TAG, "could not start %s", l->id);
        if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
            pharos_hud_toast("would not start");
            pharos_bsp_display_unlock();
        }
    }
}

/* The middle, on a check, on its rows and in the drawer. */
static void nav_select(void)
{
    if (s_view == VIEW_OPENED) {
        step_back(); /* close it again, on the page it was opened from */
        return;
    }
    if (s_view == VIEW_DETAIL) {
        const pharos_lens_t *live = pharos_lens_active();
        /* Change it if it is changeable, otherwise open it. A lens may
         * offer both, row by row. */
        if (live && live->row_edit && live->row_edit(s_detail_cursor)) {
            return;
        }
        if (live && live->row_expand) {
            s_opened_row = s_detail_cursor;
            s_detail_page = 0;
            s_view = VIEW_OPENED;
        }
        return;
    }
    if (s_view == VIEW_LIVE) {
        /* A running lens may claim the tap - Watch camps the channel to
         * raise its own confidence ceiling, which is the one control on
         * the glass that changes what the reading can prove. This runs
         * on the UI task, the only task allowed to touch the radio.
         *
         * A PRESS THAT DOES NOTHING IS WORSE THAN NO TARGET.
         *
         * Most lenses have no on_select, so on most live faces the
         * centre of the screen - the largest, most obvious place to
         * press - did absolutely nothing. Nothing moved, nothing
         * flashed, nothing said why. That is indistinguishable from a
         * device that has crashed, and it is what makes somebody press
         * harder and longer until the hold fires and takes them
         * somewhere they did not ask to go.
         *
         * Where a lens does not claim the press, the centre means what
         * the bottom strip means: show me the whole story. Every press
         * on every screen now does something. */
        /* THE CENTRE ALWAYS OPENS WHAT IT FOUND. A lens's own action has
         * its own labelled button now (PHAROS_NAV_ACTION). */
        check_open_more(pharos_lens_active());
        return;
    }
    if (s_view == VIEW_BROWSE && !s_browse_tools) {
        mode_open();
        return;
    }
    drawer_start();
}

/* ONE GESTURE, ONE ANSWER.
 *
 * Each page has its own handler above. The order here matters: what is laid
 * over everything (a hold, the settings) is asked first, a page being turned
 * next, then the page itself. */
static void nav_apply(void)
{
    const int want = s_nav_pending;
    if (want < 0) {
        return;
    }
    s_nav_pending = -1;
    /* A swipe is a tap on that edge - except in the places that use the
     * edges for themselves, where only the swipe moves along the row. */
    bool swipe = false;
    pharos_nav_t nav = (pharos_nav_t)want;
    if (guide_nav(nav)) {
        return;
    }
    if (nav == PHAROS_NAV_SWIPE_NEXT) { nav = PHAROS_NAV_NEXT; swipe = true; }
    if (nav == PHAROS_NAV_SWIPE_PREV) { nav = PHAROS_NAV_PREV; swipe = true; }
    if (!s_order_n) {
        return;
    }

    if (nav == PHAROS_NAV_HOME && s_view != VIEW_HOME) {
        nav_hold_home();
        return;
    }
    if (s_view == VIEW_AWAY) {
        nav_away(nav);
        return;
    }
    if (nav_turn(nav, swipe)) {
        return;
    }
    /* A finding's card has more behind it too. */
    if (s_view == VIEW_ITEM && nav == PHAROS_NAV_PUSH_UP) {
        nav = PHAROS_NAV_DETAIL;
    }
    if (nav == PHAROS_NAV_PUSH_UP &&
        (s_view == VIEW_LIVE || s_view == VIEW_ADVICE)) {
        nav = PHAROS_NAV_DETAIL;
    }
    if (s_view == VIEW_ADVICE) {
        nav_advice(nav, swipe);
        return;
    }
    if (nav == PHAROS_NAV_PULL_DOWN) {
        if (s_view != VIEW_QUICK) {
            s_quick_back = s_view;
            s_view = VIEW_QUICK;
        }
        return;
    }
    if (s_view == VIEW_QUICK) {
        nav_quick(nav, swipe);
        return;
    }
    if (nav == PHAROS_NAV_PUSH_UP) {
        return;
    }

    if (s_view == VIEW_ALERT || s_view == VIEW_ITEM) {
        nav_card(nav);
        return;
    }
    if (s_view == VIEW_TECH) {
        nav_tech(nav);
        return;
    }
    if (s_view == VIEW_STORY) {
        nav_story(nav);
        return;
    }
    if (nav_row(nav, swipe)) {
        return;
    }
    if (s_view == VIEW_FAMILY) {
        nav_family(nav);
        return;
    }
    if (s_view == VIEW_HOME) {
        nav_home(nav);
        return;
    }

    /* A check, its rows, or the drawer. */
    switch (nav) {
    case PHAROS_NAV_ACTION:
        nav_action();
        return;
    case PHAROS_NAV_DETAIL:
        nav_detail();
        return;
    case PHAROS_NAV_NEXT:
        if (!nav_next()) list_step();
        return;
    case PHAROS_NAV_PREV:
        if (!nav_prev()) list_step();
        return;
    case PHAROS_NAV_SELECT:
        nav_select();
        return;
    default: /* a hold went home before any page was asked */
        return;
    }
}

static void boot_button_init(void)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << PHAROS_BOOT_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);
}

static void boot_button_poll(uint32_t dt_ms)
{
    static bool was_down;
    static uint32_t held_ms;
    const bool down = (gpio_get_level(PHAROS_BOOT_GPIO) == 0); /* active low */

    if (down) {
        held_ms += dt_ms;
        was_down = true;
        return;
    }
    if (was_down) {
        /* Hold goes back; a short press advances in browse, and starts what is
         * under the cursor when you are already looking at it. */
        if (held_ms >= 800u) {
            s_nav_pending = (int)PHAROS_NAV_HOME;
        } else {
            s_nav_pending = (int)(s_view == VIEW_BROWSE ? PHAROS_NAV_SELECT
                                                        : PHAROS_NAV_NEXT);
        }
        was_down = false;
        held_ms = 0;
    }
}

/* Test seam: a row touch, as if a finger had landed on it.
 *
 * The detail page is the hardest part of this device to verify - it is six
 * lines of small text on a round screen and a photograph cannot show which
 * row the next press would act on. Driving it from the console makes the whole
 * interaction testable over USB. */
void pharos_ui_tap_row(unsigned row_on_page)
{
    if (row_on_page < PHAROS_HUD_ROWS) {
        s_row_pending = (int)row_on_page;
        ui_wake();
    }
}

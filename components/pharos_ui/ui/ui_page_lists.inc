/* Pharos UI - ui_page_lists.inc
 *
 * THE LIST PAGES: the place sheets, the drawer, what I found, quick
 * settings, while you were away, and a detector's own rows.
 *
 * Part of pharos_ui.c, which includes this file: the UI runtime is one
 * translation unit split by topic, so every helper here is static and
 * shares the state in ui_state.inc. See ui/README.md for the map. */

static void paint_browse(void)
{
    if (!s_order_n) {
        return;
    }
    if (!pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
        s_browse_dirty = true;
        s_paint_misses++;
        return;
    }
    s_browse_dirty = false;
    pharos_hud_create();
    pharos_hud_pager(pager_at());
    if (!s_browse_tools) {
        /* The five choices. Drawn through the same card the lens list uses,
         * so there is one browse page to maintain and one to learn. */
        const ui_mode_t *m = &k_modes[s_mode_cursor % UI_MODE_N];
        const pharos_lens_t *l = m->lens ? pharos_lens_find(m->lens) : NULL;
        pharos_hud_browse(m->title, m->says,
                          (s_mode_cursor % UI_MODE_N) == UI_MODE_TOOLS
                              ? "ADVANCED" : "START",
                          s_mode_cursor % UI_MODE_N, UI_MODE_N,
                          l ? lens_rgb(l) : ph_domain_colour(PH_DOM_SYSTEM));
        pharos_bsp_display_unlock();
        return;
    }
    /* EVERY DETECTOR, AS A LIST.
     *
     * The drawer was one detector per screen with a START button - twenty-
     * one screens to find the one you wanted, each named something you had
     * to already know. Four to a page now, each saying what it looks for in
     * plain words, its family in that family's colour, and its name. Tap one
     * to start it; the edges turn pages; a swipe goes back along the row. */
    const unsigned per = PHAROS_HUD_ROWS;
    const unsigned pages = (s_order_n + per - 1u) / per;
    const unsigned page = (s_cursor % s_order_n) / per;
    struct pharos_hud_story_row rows[PHAROS_HUD_ROWS];
    memset(rows, 0, sizeof(rows));
    static char kick[PHAROS_HUD_ROWS][28];
    unsigned k = 0;
    for (; k < per; k++) {
        const unsigned at = page * per + k;
        if (at >= s_order_n || !s_order[at]) break;
        const pharos_lens_t *l = s_order[at];
        const ph_domain_t dom = ph_domain_of(l->id);
        char nm[16];
        unsigned j = 0;
        for (; l->name[j] && j + 1 < sizeof nm; j++) {
            nm[j] = (char)((l->name[j] >= 'a' && l->name[j] <= 'z') ? l->name[j] - 32
                                                                   : l->name[j]);
        }
        nm[j] = '\0';
        snprintf(kick[k], sizeof kick[k], "%s" UI_DOT "%s", nm, ph_domain_name(dom));
        rows[k].kicker = kick[k];
        rows[k].name = l->purpose ? l->purpose : l->summary;
        rows[k].age = lens_launchable(l) ? "start" : "locked";
        rows[k].rgb = ph_domain_colour(dom);
    }
    static char sum[64];
    snprintf(sum, sizeof sum, "%u detectors", (unsigned)s_order_n);
    pharos_hud_story("Every detector", sum, rows, k, page, pages,
                     PH_MOOD_CALM, "tap one to start it");
    pharos_bsp_display_unlock();
}

/* ---- a family page --------------------------------------------------- */

static unsigned fam_count(unsigned fam)
{
    unsigned n = 0;
    if (fam < UI_MODE_N && k_modes[fam].members) {
        while (k_modes[fam].members[n]) n++;
    }
    return n;
}

/* What one member is saying right now: its band word, how old that is, and
 * the ring level it amounts to. From the live face if it holds the radio,
 * from the tower's last reading if it is in the rotation, else honestly
 * "not watching". */
static void member_reading(const pharos_lens_t *l, char *band, unsigned cap,
                           char *age, unsigned agecap, uint8_t *level, uint64_t now)
{
    *level = 0;
    const pharos_lens_t *live = pharos_lens_active();
    if (live == l) {
        struct pharos_lens_display d;
        memset(&d, 0, sizeof(d));
        if (l->display && l->display(&d)) {
            snprintf(band, cap, "%s", d.band[0] ? d.band : "listening");
            snprintf(age, agecap, "now");
            const ptw_state_t st = tower_state_of(&d);
            *level = (st >= PTW_ALARM) ? 3u : (st == PTW_ELEVATED) ? 2u
                   : (st == PTW_NOTED) ? 1u : 0u;
            return;
        }
    }
    const int wi = ptw_find(&s_tower, l->id);
    if (wi >= 0 && s_tower.w[wi].armed) {
        const ptw_watch_t *w = &s_tower.w[wi];
        if (!w->seen_us || !s_watch_band[wi][0]) {
            snprintf(band, cap, "waiting its turn");
            snprintf(age, agecap, "soon");
            return;
        }
        snprintf(band, cap, "%s", s_watch_band[wi]);
        const uint32_t s = (uint32_t)((now > w->seen_us ? now - w->seen_us : 0) / 1000000ull);
        if (s < 10u)        snprintf(age, agecap, "now");
        else if (s < 60u)   snprintf(age, agecap, "%us ago", (unsigned)s);
        else if (s < 3600u) snprintf(age, agecap, "%um ago", (unsigned)(s / 60u));
        else                snprintf(age, agecap, "%uh ago", (unsigned)(s / 3600u));
        *level = (w->state >= PTW_ALARM) ? 3u : (w->state == PTW_ELEVATED) ? 2u
               : (w->state == PTW_NOTED) ? 1u : 0u;
        return;
    }
    snprintf(band, cap, "not watching");
    snprintf(age, agecap, "start");
}

static void paint_family(void)
{
    const unsigned n = fam_count(s_fam);
    if (!n || !pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
        s_paint_misses++;
        return;
    }
    const uint64_t now = (uint64_t)esp_timer_get_time();
    s_fam_paint_us = now;
    pharos_hud_create();
    pharos_hud_pager((int)s_fam);
    const unsigned per = PHAROS_HUD_ROWS;
    const unsigned pages = (n + per - 1u) / per;
    if (s_fam_page >= pages) s_fam_page = pages - 1u;

    /* The answer first: the worst of what the family's watches say. */
    uint8_t worst = 0;
    static char worst_band[24];
    worst_band[0] = '\0';
    unsigned watching = 0;
    for (unsigned i = 0; i < n; i++) {
        const pharos_lens_t *l = pharos_lens_find(k_modes[s_fam].members[i]);
        if (!l) continue;
        char b[24], a[16];
        uint8_t lv;
        member_reading(l, b, sizeof b, a, sizeof a, &lv, now);
        if (strcmp(b, "not watching") != 0 && strcmp(b, "waiting its turn") != 0) {
            watching++;
            if (lv >= worst && (lv > worst || !worst_band[0])) {
                worst = lv;
                snprintf(worst_band, sizeof worst_band, "%s", b);
            }
        }
    }
    struct pharos_hud_story_row rows[PHAROS_HUD_ROWS];
    memset(rows, 0, sizeof(rows));
    static char kick[PHAROS_HUD_ROWS][28], band[PHAROS_HUD_ROWS][24], age[PHAROS_HUD_ROWS][16];
    unsigned k = 0;
    for (; k < per; k++) {
        const unsigned at = s_fam_page * per + k;
        if (at >= n) break;
        const pharos_lens_t *l = pharos_lens_find(k_modes[s_fam].members[at]);
        if (!l) break;
        char nm[16];
        unsigned j = 0;
        for (; l->name[j] && j + 1 < sizeof nm; j++) {
            nm[j] = (char)((l->name[j] >= 'a' && l->name[j] <= 'z') ? l->name[j] - 32
                                                                   : l->name[j]);
        }
        nm[j] = '\0';
        uint8_t lv;
        member_reading(l, band[k], sizeof band[k], age[k], sizeof age[k], &lv, now);
        const bool off = (strcmp(band[k], "not watching") == 0);
        /* Running: NAME over its verdict. Not running: NAME over what it
         * looks for, so the row says what a tap would start. Both fit the
         * row; "NAME - purpose" on one line was cut mid-word. */
        snprintf(kick[k], sizeof kick[k], "%s", nm);
        if (off) {
            snprintf(band[k], sizeof band[k], "%.23s", l->purpose ? l->purpose : l->summary);
        }
        rows[k].kicker = kick[k];
        rows[k].name = band[k];
        rows[k].age = age[k];
        rows[k].rgb = off ? pharos_theme()->dimmer : ps_alert_colour(lv);
    }
    static char sum[48];
    if (!k_modes[s_fam].members || s_fam == UI_MODE_TOOLS) {
        snprintf(sum, sizeof sum, "%s", k_modes[s_fam].says);
    } else if (!watching) {
        snprintf(sum, sizeof sum, "%s", "nothing watching yet");
    } else {
        /* The ring's words, not one member's band: "worst of 19" is what
         * Census says, "worth a look" is what it means here. */
        static const char *const k_word[4] = { "all quiet", "worth a look",
                                               "take care", "act on this" };
        snprintf(sum, sizeof sum, "%s" UI_DOT "%u watching", k_word[worst > 3u ? 3u : worst],
                 watching);
    }
    (void)worst_band;
    const uint8_t mood = (uint8_t)ph_mood_frame(ph_mood_of(true, true, worst, UINT32_MAX),
                                                (uint32_t)(now / 1000ull));
    pharos_hud_story(k_modes[s_fam].title, sum, rows, k, s_fam_page, pages, mood,
                     pages > 1u ? (s_fam_page + 1u < pages ? "tap a row" UI_DOT "more below"
                                                           : "tap a row" UI_DOT "more above")
                                : "tap a row to open it");
    pharos_bsp_display_unlock();
}

int pharos_ui_detail_cursor(int *opened)
{
    if (opened) {
        *opened = (s_view == VIEW_OPENED) ? (int)s_opened_row : -1;
    }
    if (s_view != VIEW_DETAIL && s_view != VIEW_OPENED) {
        return -1;
    }
    return (int)s_detail_cursor;
}

static void paint_detail(const pharos_lens_t *active)
{
    struct pharos_lens_row rows[PHAROS_HUD_ROWS];
    unsigned total = 0;

    /* THE OPENED ROW. A grade with no way to ask "why" is a claim rather than
     * a finding, so a lens that can say more about one of its rows gets a page
     * to say it on. */
    /* THE OPENED ROW MAY HAVE GONE.
     *
     * These lists are live: a Flipper is switched off, a network stops
     * beaconing, and the row somebody opened thirty seconds ago is no longer
     * anything. Staying on an empty expansion would present a page about
     * nothing; dropping back to the list shows what is actually there. */
    if (s_view == VIEW_OPENED && active && active->row_expand) {
        struct pharos_lens_row gone;
        memset(&gone, 0, sizeof(gone));
        if (!active->row_expand(s_opened_row, 0, &gone)) {
            s_view = VIEW_DETAIL;
            s_detail_page = s_opened_row / PHAROS_HUD_ROWS;
        }
    }

    const bool opened = (s_view == VIEW_OPENED);
    if (opened && active && active->row_expand) {
        struct pharos_lens_row probe;
        while (total < 240u) {
            memset(&probe, 0, sizeof(probe));
            if (!active->row_expand(s_opened_row, total, &probe)) {
                break;
            }
            total++;
        }
        const unsigned pages =
            total ? ((total + PHAROS_HUD_ROWS - 1u) / PHAROS_HUD_ROWS) : 1u;
        if (s_detail_page >= pages) {
            s_detail_page = pages - 1u;
        }
        unsigned n = 0;
        const unsigned base = s_detail_page * PHAROS_HUD_ROWS;
        for (; n < PHAROS_HUD_ROWS; n++) {
            memset(&rows[n], 0, sizeof(rows[n]));
            if (!active->row_expand(s_opened_row, base + n, &rows[n])) {
                break;
            }
        }
        /* Head the page with the row you opened, so a page of numbers is
         * never orphaned from the thing it describes. */
        memset(&probe, 0, sizeof(probe));
        const bool named = active->row && active->row(s_opened_row, &probe);
        pharos_hud_detail(lens_caps(active), named ? probe.left : "DETAIL",
                          "\xEF\x81\x93", rows, n, s_detail_page, pages, -1,
                          false);
        return;
    }

    /* The list. The lens fills rows by absolute index and the HUD does the
     * slicing, so a lens never has to know how tall the screen is. */
    if (active && active->row) {
        struct pharos_lens_row probe;
        while (total < 240u) {
            memset(&probe, 0, sizeof(probe));
            if (!active->row(total, &probe)) {
                break;
            }
            total++;
        }
    }

    const unsigned pages = total ? ((total + PHAROS_HUD_ROWS - 1u) / PHAROS_HUD_ROWS) : 1u;
    /* The page is now driven by the page controls, not by a cursor walking off
     * the bottom - so it is the page that gets clamped, and the cursor that
     * follows it. A list that shrinks under you (devices going stale is the
     * normal case here) must not leave the view past the end. */
    if (s_detail_page >= pages) {
        s_detail_page = pages - 1u;
    }
    if (total && s_detail_cursor >= total) {
        s_detail_cursor = total - 1u;
    }

    unsigned n = 0;
    if (active && active->row) {
        const unsigned base = s_detail_page * PHAROS_HUD_ROWS;
        for (; n < PHAROS_HUD_ROWS; n++) {
            memset(&rows[n], 0, sizeof(rows[n]));
            if (!active->row(base + n, &rows[n])) {
                break;
            }
        }
    }

    const int focus = total ? (int)(s_detail_cursor % PHAROS_HUD_ROWS) : -1;
    pharos_hud_detail(lens_caps(active), active ? active->row_head_left : NULL,
                      active ? active->row_head_right : NULL, rows, n,
                      s_detail_page, pages, focus,
                      active && (active->row_expand || active->row_edit));
}

/* WHAT IS KNOWN ABOUT A FIND, UNDER IT.
 *
 * The rows a short list has to spare, filled from the same facts WHO AND
 * WHAT shows two taps in, most wanted first. Nothing is worked out here
 * that is not on that page: on an attack the address is the network that
 * was hit and says so, and a thing with no address to give says that last
 * of all. Returns the next free row.
 *
 * A fact wears its find's colour, not its own: with two finds on the page
 * that is what says which one a fact is about. */
static unsigned story_facts(int e, uint64_t now,
                            struct pharos_hud_story_row *rows, unsigned k,
                            unsigned want, unsigned at, uint32_t rgb,
                            const char *said)
{
    unsigned m = 0;
    bool real_addr = false;
    if (e >= 0) {
        const psg_item_t *it = &s_sight.it[e];
        real_addr = it->has_addr;
        m = item_facts(it, e, now);
    } else {
        const pharos_lens_t *l = pharos_lens_find(s_tower.w[-e - 1].id);
        if (!l) {
            return k;
        }
        struct pharos_lens_display d;
        memset(&d, 0, sizeof(d));
        const bool have = l->display && l->display(&d);
        m = check_facts(l, &d, have, now);
    }
    bool used[UI_FACTS_MAX] = { false };
    for (unsigned took = 0; took < want && k < PHAROS_HUD_ROWS; took++) {
        int best = -1;
        int best_rank = 0;
        for (unsigned i = 0; i < m; i++) {
            const int r = ph_story_fact_rank(s_facts[i].label, real_addr);
            if (r < 0 || used[i]) {
                continue;
            }
            if (best < 0 || r < best_rank) {
                best = (int)i;
                best_rank = r;
            }
        }
        if (best < 0) {
            break;
        }
        used[best] = true;
        s_story_fact[k] = s_facts[best];
        /* What the row above already says is not said again under it:
         * "medium certainty · HACKING TOOL" beneath a row headed HACKING
         * TOOL is "medium certainty". */
        if (said && said[0]) {
            char *v = s_story_fact[k].value;
            const size_t lv = strlen(v);
            const size_t ls = strlen(said);
            const size_t ld = strlen(UI_DOT);
            if (lv > ls + ld && strcmp(v + lv - ls, said) == 0 &&
                memcmp(v + lv - ls - ld, UI_DOT, ld) == 0) {
                v[lv - ls - ld] = '\0';
            }
        }
        rows[k].kicker = s_story_fact[k].label;
        rows[k].name = s_story_fact[k].value;
        rows[k].age = "";
        rows[k].rgb = rgb;
        rows[k].plain = true;
        s_story_row_find[k] = (uint8_t)at;
        k++;
    }
    return k;
}

static void paint_story(void)
{
    if (!pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
        s_paint_misses++;
        return;
    }
    s_paints++;
    pharos_hud_create();
    theme_sync();
    batt_apply();
    const uint64_t now = (uint64_t)esp_timer_get_time();
    int16_t idx[STORY_MAX];
    const unsigned n = story_order(idx, STORY_MAX);
    memcpy(s_story_drawn, idx, n * sizeof(idx[0]));
    s_story_drawn_n = n;
    s_story_drawn_ok = true;
    const unsigned pages = n ? (n + PHAROS_HUD_ROWS - 1u) / PHAROS_HUD_ROWS : 1u;
    if (s_story_page >= pages) {
        s_story_page = pages - 1u;
    }
    /* One find or two: the rows the list does not need say more about each. */
    const unsigned per = ph_story_rows_per_find(n, PHAROS_HUD_ROWS);
    static const uint32_t k_rgb[4] = { PS_GOOD, PS_WARN, PS_HIGH, PS_BAD };
    struct pharos_hud_story_row rows[PHAROS_HUD_ROWS];
    memset(rows, 0, sizeof(rows));
    static char ages[PHAROS_HUD_ROWS][16];
    unsigned k = 0;
    for (unsigned at = s_story_page * PHAROS_HUD_ROWS;
         at < n && k < PHAROS_HUD_ROWS; at++) {
        const int e = idx[at];
        s_story_row_find[k] = (uint8_t)at;
        age_str(now, entry_last(e), ages[k], sizeof(ages[k]));
        rows[k].age = ages[k];
        rows[k].rgb = k_rgb[entry_level(e) & 3u];
        if (e >= 0) {
            const psg_item_t *it = &s_sight.it[e];
            rows[k].kicker = ph_item_kicker(it->cat, it->conf);
            rows[k].name = it->name;
        } else {
            /* A WATCH SAYS WHAT IT CONCLUDED, NOT WHAT IT IS ABOUT.
             *
             * The first draft used the lens purpose, and "VIGIL NOTICED /
             * trackers following you" read as an accusation when Vigil's own
             * verdict was "Trackers nearby - ordinary in a public place". The
             * row quotes the watch's last plain sentence instead. */
            const ptw_watch_t *w = &s_tower.w[-e - 1];
            const pharos_lens_t *l = pharos_lens_find(w->id);
            static char kick[PHAROS_HUD_ROWS][24];
            static char said[PHAROS_HUD_ROWS][48];
            snprintf(kick[k], sizeof(kick[k]), "%s SAYS", w->name);
            rows[k].kicker = kick[k];
            struct pharos_lens_display d;
            memset(&d, 0, sizeof(d));
            /* The specific finding first; the advice is a next step, and on
             * some faces ends in "tap for details", which means nothing here. */
            if (l && l->display && l->display(&d) && d.why[0]) {
                snprintf(said[k], sizeof(said[k]), "%.47s", d.why);
            } else if (d.advice[0]) {
                snprintf(said[k], sizeof(said[k]), "%.47s", d.advice);
            } else if (l && l->display && d.band[0]) {
                snprintf(said[k], sizeof(said[k]), "%.47s", d.band);
            } else {
                snprintf(said[k], sizeof(said[k]), "%s", ptw_state_name(w->peak_state));
            }
            rows[k].name = said[k];
        }
        const uint32_t find_rgb = rows[k].rgb;
        const char *const find_kicker = rows[k].kicker;
        k++;
        if (per > 1u) {
            k = story_facts(e, now, rows, k, per - 1u, at, find_rgb,
                            find_kicker);
        }
    }
    s_story_row_n = k;
    /* The summary: how many, and how fresh the newest is. */
    static char sum[48];
    if (n) {
        /* Sized for the top of the circle, which holds about 25 characters
         * here: "2 things so far - newest 17s ago" was cut on the glass. */
        uint64_t last = 0;
        for (unsigned i = 0; i < n; i++) {
            if (entry_last(idx[i]) > last) last = entry_last(idx[i]);
        }
        char newest[16];
        age_str(now, last, newest, sizeof(newest));
        snprintf(sum, sizeof(sum), "%u found" UI_DOT "newest %s", n, newest);
    } else {
        sum[0] = '\0';
    }
    pharos_hud_story("What I found", sum, rows, k, s_story_page, pages,
                     (uint8_t)ph_mood_frame(PH_MOOD_CALM,
                                            (uint32_t)(now / 1000ull)) ==
                             PH_MOOD_BLINK ? PH_MOOD_READ_B : PH_MOOD_READ_A,
                     NULL);
    pharos_hud_pager(-1);
    pharos_bsp_display_unlock();
}

static void paint_away(void)
{
    if (!pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
        s_paint_misses++;
        return;
    }
    s_paints++;
    pharos_hud_create();
    theme_sync();
    batt_apply();
    const uint64_t now = (uint64_t)esp_timer_get_time();
    static char title[40], when[48], text[160];
    const unsigned n = away_count(s_away_from_us);
    snprintf(title, sizeof title, "%u new thing%s", n, n == 1u ? "" : "s");
    char gone[16];
    age_str(now, s_away_from_us, gone, sizeof gone);
    snprintf(when, sizeof when, "the screen slept %s", gone);
    /* The newest first, each with how long ago, as many as fit. */
    text[0] = '\0';
    uint8_t lv = 0;
    for (unsigned pass = 0, shown = 0; pass < s_sight.n && shown < 3u; pass++) {
        int best = -1;
        for (unsigned i = 0; i < s_sight.n; i++) {
            const psg_item_t *it = &s_sight.it[i];
            if (it->first_us < s_away_from_us ||
                !ph_alert_passes((ph_conf_t)it->conf, PH_FILTER_DEFAULT)) continue;
            if (strstr(text, it->name)) continue;   /* already listed */
            if (best < 0 || it->first_us > s_sight.it[best].first_us) best = (int)i;
        }
        if (best < 0) break;
        const psg_item_t *it = &s_sight.it[best];
        if (ITEM_LEVEL(*it) > lv) lv = ITEM_LEVEL(*it);
        char a[16];
        age_str(now, it->first_us, a, sizeof a);
        const size_t at = strlen(text);
        snprintf(text + at, sizeof text - at, "%s%s (%s).", at ? " " : "", it->name, a);
        shown++;
    }
    static const uint32_t k_rgb[4] = { PS_GOOD, PS_WARN, PS_HIGH, PS_BAD };
    struct pharos_hud_card c = {
        .kicker = "WHILE YOU WERE AWAY",
        .rgb = k_rgb[lv & 3u],
        .title = title,
        .when = when,
        .explain = text,
        .hint = "tap: everything I found",
        .mood = (uint8_t)ph_mood_frame(ph_mood_of(true, true, lv, UINT32_MAX),
                                       (uint32_t)(now / 1000ull)),
    };
    pharos_hud_card(&c);
    pharos_hud_pager(-1);
    pharos_bsp_display_unlock();
}

/* THE PULL-DOWN. Four tiles in a square - tap one to change it - and the
 * battery in the line under the title. Each tile says what it is, what it is
 * set to, and what a tap will do: a control whose effect has to be found out
 * by pressing it is a control people leave alone. */
static void paint_quick(void)
{
    if (!pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
        s_paint_misses++;
        return;
    }
    s_paints++;
    pharos_hud_create();
    theme_sync();
    batt_apply();
    static char v_bright[8], n_bright[20], n_sound[24], v_keeper[16], sum[40];
    const unsigned bright = pharos_theme_brightness();
    const unsigned next = bright < 25u ? 25u : bright < 50u ? 50u
                        : bright < 75u ? 75u : bright < 100u ? 100u : 25u;
    snprintf(v_bright, sizeof v_bright, "%u%%", bright);
    snprintf(n_bright, sizeof n_bright, "tap for %u%%", next);

    const uint32_t acc = pharos_theme()->accent;
    const char *v_sound = "On";
    uint32_t c_sound = acc;
    uint8_t lit_sound = 100u;
    if (!pharos_audio_present()) {
        v_sound = "None";
        snprintf(n_sound, sizeof n_sound, "no speaker fitted");
        lit_sound = 0u;
    } else if (!pharos_audio_enabled()) {
        /* The lasting mute: a different switch from the quiet hour, and the
         * tile must not read "on" over it (found in review). It is the third
         * stop of this tile's own round, so the tile undoes it too. */
        v_sound = "Muted";
        snprintf(n_sound, sizeof n_sound, "tap: sound on");
        lit_sound = 0u;
    } else if (quiet_now()) {
        const uint64_t t = (uint64_t)esp_timer_get_time();
        const uint64_t left = (s_quiet_until_us > t ? s_quiet_until_us - t : 0u) / 60000000ull;
        v_sound = "Quiet";
        snprintf(n_sound, sizeof n_sound, "%u min" UI_DOT "tap: mute", (unsigned)left + 1u);
        c_sound = PS_WARN;
        lit_sound = 0u;
    } else {
        snprintf(n_sound, sizeof n_sound, "tap: quiet for 1 h");
    }

    const bool saver = pharos_theme_saver();
    /* The keeper's name with its capital: it is set as a title here. */
    snprintf(v_keeper, sizeof v_keeper, "%s", pharos_theme_keeper_name());
    if (v_keeper[0] >= 'a' && v_keeper[0] <= 'z') {
        v_keeper[0] = (char)(v_keeper[0] - 32);
    }
    if (s_batt_ok && s_batt.present) {
        snprintf(sum, sizeof sum, "battery %u%%%s", (unsigned)s_batt.soc_pct,
                 s_batt.charging ? UI_DOT "charging" : s_batt.external ? UI_DOT "on USB" : "");
    } else {
        snprintf(sum, sizeof sum, "on USB power");
    }
    const struct pharos_hud_tile tiles[PHAROS_HUD_TILES] = {
        { "BRIGHTNESS", v_bright, n_bright, acc, (uint8_t)bright },
        { "ALERT SOUND", v_sound, n_sound, c_sound, lit_sound },
        { "SCREEN SAVER", saver ? "On" : "Off",
          saver ? "dims after a minute" : "screen stays lit", acc,
          saver ? 100u : 0u },
        { "KEEPER", v_keeper, "tap to change", acc, 0u },
    };
    pharos_hud_tiles("Quick settings", sum, tiles,
                     "tap a tile" UI_DOT "swipe up to close");
    pharos_hud_pager(-1);
    pharos_bsp_display_unlock();
}

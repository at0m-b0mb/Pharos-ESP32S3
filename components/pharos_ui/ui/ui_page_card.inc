/* Pharos UI - ui_page_card.inc
 *
 * THE CARD PAGES: a finding explained, a check's own page, and WHO AND
 * WHAT behind both.
 *
 * Part of pharos_ui.c, which includes this file: the UI runtime is one
 * translation unit split by topic, so every helper here is static and
 * shares the state in ui_state.inc. See ui/README.md for the map. */

/* "42s", "3m44s", "1h05m": a duration somebody reads at a glance. */
static void dur_str(unsigned s, char *b, size_t cap)
{
    if (s < 60u) {
        snprintf(b, cap, "%us", s);
    } else if (s < 3600u) {
        snprintf(b, cap, "%um%02us", s / 60u, s % 60u);
    } else {
        snprintf(b, cap, "%uh%02um", s / 3600u, (s % 3600u) / 60u);
    }
}

/* "now", "12s ago", "5m ago", "2h ago" */
static void age_str(uint64_t now, uint64_t then, char *b, size_t cap)
{
    const uint64_t s_ago = (now > then) ? (now - then) / 1000000ull : 0;
    if (s_ago < 5u) {
        snprintf(b, cap, "now");
    } else if (s_ago < 60u) {
        snprintf(b, cap, "%us ago", (unsigned)s_ago);
    } else if (s_ago < 3600u) {
        snprintf(b, cap, "%um ago", (unsigned)(s_ago / 60u));
    } else {
        snprintf(b, cap, "%uh ago", (unsigned)(s_ago / 3600u));
    }
}

/* An attack from a watch with no clock on its frames is over when nothing
 * is hot any more; then its card's tap clears it, and says so. */
static bool card_clears(uint64_t now)
{
    if (s_item < 0 || (unsigned)s_item >= s_sight.n ||
        s_sight.it[s_item].cat != PCAT_ATTACK || s_sight.it[s_item].acked) {
        return false;
    }
    const int wi = attack_watch_of(s_item);
    return !(wi >= 0 && s_tower.w[wi].hostile_us) && !tower_still_hot(now);
}

/* THE BUTTON ON A DEVICE'S CARD, or NULL for none.
 *
 * A device find could not be cleared by any press, and "this tag is mine"
 * could only be typed at a console. A tag gets the one answer that is safe
 * to give about a tag - it is mine - and never a plain dismissal: one that
 * is not yours and is following you is not something to wave away, and it
 * leaves the front page by itself once it is gone. Any other device gets
 * "seen it". Attacks keep their own way of being cleared; a drill's card
 * has no button. */
static const char *card_action_for(int item)
{
    if (item < 0 || (unsigned)item >= s_sight.n || item >= (int)PSG_MAX) {
        return NULL;
    }
    const psg_item_t *it = &s_sight.it[item];
    if (it->cat == PCAT_ATTACK || it->acked || s_item_drill[item]) {
        return NULL;
    }
    if (it->cat == PCAT_TRACKER) {
        return it->has_addr ? "this is mine" : NULL;
    }
    return "seen it";
}

static void paint_card(void)
{
    if (s_item < 0 || (unsigned)s_item >= s_sight.n) {
        close_card();
        return;
    }
    if (!pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
        s_paint_misses++;
        return;
    }
    s_paints++;
    pharos_hud_create();
    theme_sync();
    batt_apply();
    const uint64_t now = (uint64_t)esp_timer_get_time();
    const psg_item_t *it = &s_sight.it[s_item];
    const uint8_t lv = ITEM_LEVEL(*it);
    static const uint32_t k_rgb[4] = { PS_GOOD, PS_WARN, PS_HIGH, PS_BAD };

    static char kicker[32], when[64], a1[16], a2[16];
    snprintf(kicker, sizeof(kicker), "%s%s",
             (s_view == VIEW_ALERT) ? "NEW " : "", ph_item_kicker(it->cat, it->conf));
    age_str(now, it->first_us, a1, sizeof(a1));
    age_str(now, it->last_us, a2, sizeof(a2));
    /* When it started, when it was last heard, and how sure - the three
     * facts somebody deciding whether to act actually needs. */
    if (it->last_us - it->first_us < 5000000ull) {
        snprintf(when, sizeof(when), "seen %s" UI_DOT "%s certainty", a1,
                 ph_conf_name((ph_conf_t)it->conf));
    } else {
        snprintf(when, sizeof(when), "first %s, last %s" UI_DOT "%s",
                 a1, a2, ph_conf_name((ph_conf_t)it->conf));
    }

    /* AN ATTACK IS LIVE OR IT HAS STOPPED, AND THE CARD SAYS WHICH.
     *
     * The card used to be a static sentence that looked the same while the
     * frames were still coming and a minute after they stopped; somebody
     * holding it could not tell whether to keep waiting. It repaints every
     * hundred milliseconds, so it follows the watch's last hostile frame:
     * LIVE in red with when it started, then STOPPED in amber with how long
     * it has been quiet and how long it lasted, with one falling note and a
     * small cheer at the moment it turns. The press changes with it. */
    const char *explain = ph_item_explain(it->cat, it->conf);
    if (it->cat == PCAT_ATTACK) {
        /* Its own instruction, by the same key as its picture. */
        const char *own = ph_attack_advice(ph_prop_of(it->cat, it->name));
        if (own) {
            explain = own;
        }
    }
    const char *hint = (s_view == VIEW_ALERT) ? "tap: everything I found"
                                              : "tap me: who and what";
    uint32_t rgb = k_rgb[lv & 3u];
    uint8_t mood_lv = lv;
    if (it->cat == PCAT_ATTACK) {
        const int wi = attack_watch_of(s_item);
        if (wi >= 0 && s_tower.w[wi].hostile_us) {
            static int s_card_live = -1, s_card_live_item = -1;
            static uint64_t s_card_last_us, s_cleared_for_us;
            const bool live = attack_live(wi, now);
            if (s_card_live_item != s_item || now - s_card_last_us > 1000000ull) {
                s_card_live_item = s_item; /* a card freshly opened */
                s_card_live = -1;
            }
            s_card_last_us = now;
            /* One falling note per episode: the frame clock the note was
             * played for is remembered, so a flood that pauses and resumes
             * does not sound the all-clear at every pause. */
            if (s_card_live == 1 && !live && s_tower.w[wi].hostile_us != s_cleared_for_us) {
                s_cleared_for_us = s_tower.w[wi].hostile_us;
                chime(PHAROS_ALERT_CLEAR);
            }
            s_card_live = live ? 1 : 0;
            if (live) {
                snprintf(kicker, sizeof(kicker), "ATTACK" UI_DOT "LIVE");
                snprintf(when, sizeof(when), "still going" UI_DOT "started %s", a1);
                hint = "tap me: who is doing it";
            } else {
                const uint64_t h = s_tower.w[wi].hostile_us;
                const unsigned lasted = (h > it->first_us)
                                            ? (unsigned)((h - it->first_us) / 1000000ull) : 0u;
                static char dur[16], quiet[16];
                dur_str(lasted, dur, sizeof dur);
                dur_str(attack_quiet_s(wi, now), quiet, sizeof quiet);
                snprintf(kicker, sizeof(kicker), "STOPPED");
                snprintf(when, sizeof(when), "quiet %s" UI_DOT "lasted %s", quiet, dur);
                explain = ph_attack_stopped(s_item_src[s_item]);
                hint = "tap me to clear";
                rgb = PS_WARN;
                mood_lv = 1u;
            }
        } else if (wi >= 0 && ptw_standing_over(&s_tower, (unsigned)wi, now)) {
            /* No frame clock, and its reading has stayed down: it is said
             * to have stopped, in its own terms, as a counted attack is. */
            static char quiet2[16];
            dur_str(attack_quiet_s(wi, now), quiet2, sizeof quiet2);
            snprintf(kicker, sizeof(kicker), "STOPPED");
            snprintf(when, sizeof(when), "quiet %s", quiet2);
            explain = ph_attack_stopped(s_item_src[s_item]);
            hint = "tap me to clear";
            rgb = PS_WARN;
            mood_lv = 1u;
        } else if (card_clears(now)) {
            hint = "tap: clear it" UI_DOT "swipe up: more";
        }
    }
    /* A drill's finding says so, on the pill and under the text, whatever
     * state it is in: the words above are the real ones - that is what is
     * being tested - but nobody may read this card as the room. */
    if (s_item >= 0 && s_item < (int)PSG_MAX && s_item_drill[s_item]) {
        static char dk[32];
        snprintf(dk, sizeof(dk), "DRILL" UI_DOT "%.20s", kicker);
        snprintf(kicker, sizeof(kicker), "%s", dk);
        hint = "this is only a drill";
        /* ...and not in the colour of a finding. The card differed from a
         * real alert by that one word on the pill; now the whole card is
         * the rehearsal's blue and the keeper is not alarmed. */
        rgb = PS_DRILL;
        mood_lv = 0u;
    }
    const ph_mood_t card_base = ph_mood_of(true, true, mood_lv, UINT32_MAX);
    struct pharos_hud_card c = {
        .kicker = kicker,
        .rgb = rgb,
        .glyph = ph_glyph_of_category(it->cat, it->name),
        .prop = (uint8_t)ph_prop_of(it->cat, it->name),
        .title = it->name,
        .when = when,
        .explain = explain,
        .hint = hint,
        .action = card_action_for(s_item),
        .mood = (uint8_t)card_base,
    };
    pharos_hud_card(&c);
    pharos_hud_pager(-1);
    pharos_bsp_display_unlock();
}

static unsigned fact_add(unsigned n, const char *label, uint32_t rgb,
                         const char *fmt, ...)
{
    if (n >= UI_FACTS_MAX) {
        return n;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_facts[n].value, sizeof s_facts[n].value, fmt, ap);
    va_end(ap);
    snprintf(s_facts[n].label, sizeof s_facts[n].label, "%s", label);
    s_facts[n].rgb = rgb;
    return n + 1u;
}

/* An address, and who made the radio behind it when that can be known. A
 * locally-administered address names no maker; saying so is the honest
 * row, not a guess. */
static unsigned fact_addr(unsigned n, const char *label, const uint8_t a[6])
{
    const pcat_sig_t *sig = pcat_lookup(a);
    const char *maker = (a[0] & 0x02u) ? "private address"
                      : (sig && sig->registrant) ? sig->registrant
                      : "maker not listed";
    return fact_add(n, label, UI_DIM_RGB,
                    "%02X:%02X:%02X:%02X:%02X:%02X" UI_DOT "%s",
                    a[0], a[1], a[2], a[3], a[4], a[5], maker);
}

static void facts_paint(const char *title, const char *summary, unsigned n,
                        const char *hint)
{
    const unsigned pages = n ? (n + PHAROS_HUD_ROWS - 1u) / PHAROS_HUD_ROWS : 1u;
    if (s_who_page >= pages) {
        s_who_page = 0; /* a press past the end goes round, never nowhere */
    }
    struct pharos_hud_story_row rows[PHAROS_HUD_ROWS];
    memset(rows, 0, sizeof(rows));
    unsigned k = 0;
    for (; k < PHAROS_HUD_ROWS; k++) {
        const unsigned at = s_who_page * PHAROS_HUD_ROWS + k;
        if (at >= n) {
            break;
        }
        rows[k].kicker = s_facts[at].label;
        rows[k].name = s_facts[at].value;
        rows[k].age = "";
        rows[k].rgb = s_facts[at].rgb;
        rows[k].plain = true;
    }
    pharos_hud_story(title, summary, rows, k, s_who_page, pages,
                     PH_MOOD_READ_A, hint);
    pharos_hud_pager(-1);
}

/* The facts of one finding. On an attack the address is the network that
 * was hit, never the attacker: the frames claim to be from it, which is the
 * forgery - so the row says "network hit" and the WHO row says what the
 * watch could actually establish about the sender. */
static unsigned item_facts(const psg_item_t *it, int item, uint64_t now)
{
    static const uint32_t k_rgb[4] = { PS_GOOD, PS_WARN, PS_HIGH, PS_BAD };
    const uint32_t hot = k_rgb[ph_item_level(it->cat, it->conf) & 3u];
    unsigned n = 0;
    char b[32];
    const char *src = (item >= 0 && item < PSG_MAX) ? s_item_src[item] : NULL;
    const int wi = src ? ptw_find(&s_tower, src) : -1;
    if (it->cat == PCAT_ATTACK && wi >= 0 && s_watch_who) {
        if (s_watch_who[wi].actor[0]) {
            n = fact_add(n, "WHO IS DOING IT", hot, "%s", s_watch_who[wi].actor);
        }
        if (s_watch_who[wi].target[0]) {
            n = fact_add(n, "AIMED AT", hot, "%s", s_watch_who[wi].target);
        }
    }
    n = fact_add(n, "WHAT", hot, "%s", it->name);
    n = fact_add(n, "HOW SURE", UI_DIM_RGB, "%s certainty" UI_DOT "%s",
                 ph_conf_name((ph_conf_t)it->conf),
                 ph_item_kicker(it->cat, it->conf));
    if (it->has_addr) {
        n = fact_addr(n, it->cat == PCAT_ATTACK ? "NETWORK HIT" : "ITS ADDRESS",
                      it->addr);
    } else {
        /* An attack is something happening, not a device; a named tool is
         * a device whose address this book did not keep. Say which. */
        n = fact_add(n, "ITS ADDRESS", UI_DIM_RGB, "%s",
                     it->cat == PCAT_ATTACK ? "an event, not a radio"
                                            : "not recorded");
    }
    age_str(now, it->first_us, b, sizeof(b));
    {
        char l[16];
        age_str(now, it->last_us, l, sizeof(l));
        n = fact_add(n, "WHEN", UI_DIM_RGB, "first %s, last %s", b, l);
    }
    {
        const pharos_lens_t *l = src ? pharos_lens_find(src) : NULL;
        const ph_check_t *ck = l ? ph_check_of(l->id) : NULL;
        n = fact_add(n, "FOUND BY", UI_DIM_RGB, "%s",
                     ck ? ck->title : l ? l->name : "the watchtower");
        /* For a watch's finding, the watch's own numbers. */
        if (wi >= 0) {
            const ptw_watch_t *w = &s_tower.w[wi];
            n = fact_add(n, "THE NUMBERS", UI_DIM_RGB,
                         "peak %u of %u, worst %s, %u turns listened",
                         (unsigned)w->peak_score, (unsigned)w->ceiling,
                         ptw_state_name(w->peak_state), (unsigned)w->visits);
        }
    }
    return n;
}

static void paint_tech(void)
{
    if (s_item < 0 || (unsigned)s_item >= s_sight.n) {
        s_view = VIEW_STORY;
        return;
    }
    if (!pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
        s_paint_misses++;
        return;
    }
    s_paints++;
    pharos_hud_create();
    theme_sync();
    batt_apply();
    const psg_item_t *it = &s_sight.it[s_item];
    const unsigned n = item_facts(it, s_item, (uint64_t)esp_timer_get_time());
    facts_paint("Who and what", it->name, n,
                n > PHAROS_HUD_ROWS ? "tap for more" UI_DOT "swipe right: back"
                                    : "swipe right: back");
    pharos_bsp_display_unlock();
}

/* ---- THE CHECK PAGE ---------------------------------------------------
 *
 * One detector, opened by hand. It used to be a gauge, a score and a code
 * word under a code name - WATCH / QUIET / score 0 - which is a page for
 * the person who wrote the detector. This is the same card an alert opens
 * on, so the device has one way of telling you something:
 *
 *     the keeper and the picture of what this check finds
 *     one verdict, on the one ladder of words, in its colour
 *     the check's plain name
 *     what it is seeing right now (which network, what gave it away)
 *     what to do about it - or, while it is quiet, what it looks for
 *     the one thing you can do here, as a button, when there is one
 *
 * Who is doing it and what they are aiming at are one step in (tap, or
 * swipe up); the detector's own figures are one step further. */
static uint8_t check_level(const struct pharos_lens_display *d, bool have)
{
    if (!have) {
        return 4u; /* LISTENING: no verdict yet is not a quiet verdict */
    }
    if (d->deaf) {
        return 2u; /* RADIO DOWN is to be noticed, on its own page */
    }
    const ptw_state_t st = tower_state_of(d);
    return (st >= PTW_ALARM) ? 3u : (st == PTW_ELEVATED) ? 2u
         : (st == PTW_NOTED) ? 1u : 0u;
}

static bool check_paused_others(const pharos_lens_t *active)
{
    return !s_tower_on && s_tower.n &&
           (active->caps & (PHAROS_CAP_WIFI_RX | PHAROS_CAP_BLE_SCAN));
}

static unsigned check_facts(const pharos_lens_t *l,
                            const struct pharos_lens_display *d, bool have,
                            uint64_t now)
{
    static const uint32_t k_rgb[5] = { PS_GOOD, PS_WARN, PS_HIGH, PS_BAD,
                                       UI_DIM_RGB };
    const uint8_t lv = check_level(d, have);
    const uint32_t hot = k_rgb[lv];
    unsigned n = 0;
    if (d->actor[0]) {
        n = fact_add(n, "WHO IS DOING IT", hot, "%s", d->actor);
    }
    if (d->target[0]) {
        n = fact_add(n, "AIMED AT", hot, "%s", d->target);
    } else if (d->has_subject) {
        n = fact_add(n, "AIMED AT", hot, "%s",
                     d->subject[0] ? d->subject : "a network with no name");
    }
    if (d->why[0]) {
        n = fact_add(n, "WHAT GAVE IT AWAY", hot, "%s", d->why);
    }
    if (!have) {
        n = fact_add(n, "RIGHT NOW", UI_DIM_RGB, "listening" UI_DOT "no verdict yet");
    } else if (d->has_score && !d->has_alert) {
        /* Only a score that IS a threat scale is a certainty. A lens that
         * states its own severity (has_alert) is using the number for
         * something else - how busy a channel is, how weak a network - and
         * "how sure" over that would be a claim nobody made. */
        n = fact_add(n, "HOW SURE", hot, "%s" UI_DOT "%u of a possible %u",
                     d->band[0] ? d->band : ph_verdict_word(lv),
                     (unsigned)d->score, (unsigned)d->ceiling);
    } else {
        n = fact_add(n, "RIGHT NOW", hot, "%s%s%s", d->big,
                     (d->big[0] && d->band[0]) ? UI_DOT : "", d->band);
    }
    if (d->has_subject) {
        n = fact_addr(n, "NETWORK HIT", d->subject_addr);
        if (d->subject_channel) {
            n = fact_add(n, "WHERE", UI_DIM_RGB, "Wi-Fi channel %u",
                         (unsigned)d->subject_channel);
        }
    }
    if (d->hostile_us) {
        char b[16];
        age_str(now, d->hostile_us, b, sizeof(b));
        n = fact_add(n, "LAST HEARD", hot, "%s", b);
    }
    if (d->detail[0]) {
        n = fact_add(n, "READING", UI_DIM_RGB, "%s", d->detail);
    }
    n = fact_add(n, "CHECKED BY", UI_DIM_RGB, "%s" UI_DOT "%s", l->name,
                 l->purpose ? l->purpose : l->summary);
    /* The page before this one says it in words. Here it fills a gap on the
     * page if there is one, and never opens a page of its own to say it. */
    if (check_paused_others(l) && (n % PHAROS_HUD_ROWS) != 0u) {
        n = fact_add(n, "OTHER CHECKS", PS_WARN,
                     "paused while this page is open");
    }
    return n;
}

static void paint_who(const pharos_lens_t *active)
{
    if (!active) {
        s_view = VIEW_LIVE;
        return;
    }
    const uint64_t now = (uint64_t)esp_timer_get_time();
    struct pharos_lens_display d;
    memset(&d, 0, sizeof(d));
    const bool have = active->display && active->display(&d);
    const ph_check_t *ck = ph_check_of(active->id);
    const unsigned n = check_facts(active, &d, have, now);
    const bool more = n > PHAROS_HUD_ROWS;
    facts_paint("Who and what", ck ? ck->title : active->name, n,
                active->row ? (more ? "tap: more, then the numbers"
                                    : "tap for the numbers")
                            : (more ? "tap for more" : "swipe right: back"));
}

static void paint_check(const pharos_lens_t *active)
{
    static const uint32_t k_rgb[5] = { PS_GOOD, PS_WARN, PS_HIGH, PS_BAD,
                                       UI_DIM_RGB };
    const uint64_t now = (uint64_t)esp_timer_get_time();
    struct pharos_lens_display d;
    memset(&d, 0, sizeof(d));
    const bool have = active->display && active->display(&d);
    if (have) {
        alarm_pump(active, &d);
    }
    const ph_check_t *ck = ph_check_of(active->id);
    const uint8_t lv = check_level(&d, have);

    /* THE VERDICT. A check speaks the ladder; a tool that is not judging
     * the air (the trainers, settings) says its own word instead, because
     * ALL QUIET over a settings page would be a claim nobody made. */
    static char kicker[40], when[72], title[40];
    if (ck || !have || !d.band[0]) {
        snprintf(kicker, sizeof(kicker), "%s", ph_verdict_word(lv));
    } else {
        unsigned k = 0;
        for (; d.band[k] && k + 1u < sizeof(kicker); k++) {
            const char c = d.band[k];
            kicker[k] = (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
        }
        kicker[k] = '\0';
    }
    if (d.simulated) {
        char dk[40];
        snprintf(dk, sizeof(dk), "DRILL" UI_DOT "%.28s", kicker);
        snprintf(kicker, sizeof(kicker), "%s", dk);
    }
    snprintf(title, sizeof(title), "%s", ck ? ck->title : active->name);

    /* WHAT IT IS SEEING, one line, turning every three seconds when there
     * is more than one thing to say: which network, what gave it away, and
     * - always, when it is true - that the other checks are not running. */
    const char *say[3];
    unsigned says = 0;
    static char subj[56];
    if (lv >= 1u && lv <= 3u && d.has_subject) {
        if (d.subject_channel) {
            snprintf(subj, sizeof(subj), "on %s, channel %u",
                     d.subject[0] ? d.subject : "an unnamed network",
                     (unsigned)d.subject_channel);
        } else {
            snprintf(subj, sizeof(subj), "on %s",
                     d.subject[0] ? d.subject : "an unnamed network");
        }
        say[says++] = subj;
    }
    if (lv >= 1u && lv <= 3u && d.why[0]) {
        say[says++] = d.why;
    } else if (ck && have && d.band[0] && lv >= 1u && lv <= 3u) {
        say[says++] = d.band;
    }
    if (check_paused_others(active)) {
        say[says++] = "other checks paused";
    }
    if (!says) {
        say[says++] = have ? "watching now" : "give me a moment";
    }
    const char *const saying = say[(unsigned)(now / 3000000ull) % says];
    snprintf(when, sizeof(when), "%s", saying);

    /* WHAT TO DO - or, while there is nothing to do, what this looks for,
     * so a quiet page still teaches what the check is. */
    const char *explain = (have && lv >= 1u && lv <= 3u && d.advice[0]) ? d.advice
                        : ck ? ck->looks_for
                        : (have && d.advice[0]) ? d.advice
                        : active->summary;
    const char *action = (active->on_select && active->action) ? active->action()
                                                               : NULL;
    /* What a tap does from here, in the words of where it goes: a check
     * opens WHO AND WHAT; a tool opens its own list (see check_open_more). */
    const char *hint = d.simulated ? "this is only a drill"
                     : (ck || !active->row) ? "tap me: who and what"
                                            : "tap me: open the list";
    const ph_mood_t check_base =
        ph_mood_of(true, s_fence_ok, (lv <= 3u) ? lv : 0u, UINT32_MAX);
    struct pharos_hud_card c = {
        .kicker = kicker,
        .rgb = k_rgb[lv],
        .glyph = ph_glyph_of(active->id),
        .prop = ck ? ck->prop : (uint8_t)ph_tool_prop_of(active->id),
        .title = title,
        .when = when,
        .when_heard = (saying == subj),
        .explain = explain,
        .hint = hint,
        .action = action,
        .mood = (uint8_t)check_base,
    };
    pharos_hud_card(&c);
    /* Where it sits among the places, when it is one of them. */
    pharos_hud_pager(pager_at());
}

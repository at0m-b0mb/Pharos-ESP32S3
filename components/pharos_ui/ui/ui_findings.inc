/* Pharos UI - ui_findings.inc
 *
 * WHAT I FOUND: the sightings book, the hooks that write to it, and the
 * alert that pushes a new attack or tracker to the front.
 *
 * Part of pharos_ui.c, which includes this file: the UI runtime is one
 * translation unit split by topic, so every helper here is static and
 * shares the state in ui_state.inc. See ui/README.md for the map. */

static unsigned story_shown(int16_t *idx, unsigned cap)
{
    if (!s_story_drawn_ok) {
        return story_order(idx, cap);
    }
    const unsigned n = s_story_drawn_n < cap ? s_story_drawn_n : cap;
    memcpy(idx, s_story_drawn, n * sizeof(idx[0]));
    return n;
}

/* The find a touched row is about, as an index into the shown order, or -1.
 * A list is a row a find. A short one has facts under each find, and those
 * rows are the painter's to place, so it is asked. */
static int story_find_at(unsigned row, unsigned n)
{
    const unsigned per = ph_story_rows_per_find(n, PHAROS_HUD_ROWS);
    if (per > 1u) {
        if (s_story_drawn_ok && s_story_row_n) {
            return (row < s_story_row_n && s_story_row_find[row] < n)
                       ? (int)s_story_row_find[row] : -1;
        }
        return (row / per < n) ? (int)(row / per) : -1;
    }
    const unsigned at = s_story_page * PHAROS_HUD_ROWS + row;
    return (at < n) ? (int)at : -1;
}

static uint8_t entry_level(int e)
{
    return (e >= 0) ? ITEM_LEVEL(s_sight.it[e])
                    : watch_level(&s_tower.w[-e - 1]);
}

static uint64_t entry_last(int e)
{
    if (e >= 0) return s_sight.it[e].last_us;
    const ptw_watch_t *w = &s_tower.w[-e - 1];
    return w->peak_us ? w->peak_us : w->seen_us;
}

static unsigned story_order(int16_t *idx, unsigned cap)
{
    unsigned n = 0;
    for (unsigned i = 0; i < s_sight.n && n < cap; i++) {
        if (!ph_alert_passes((ph_conf_t)s_sight.it[i].conf, PH_FILTER_DEFAULT)) {
            continue;
        }
        idx[n++] = (int16_t)i;
    }
    for (unsigned t = 0; t < s_tower.n && n < cap; t++) {
        const ptw_watch_t *w = &s_tower.w[t];
        /* Exactly what the home verdict counts: a watch at ELEVATED or
         * worse. NOTED is "worth knowing" - Mirage's "a lot of networks, but
         * they persist" - and the front page calls a room of those quiet, so
         * listing them here would be the contradiction the other way round. */
        if (!w->armed || watch_level(w) < 2u) {
            continue;
        }
        bool named = false;
        for (unsigned i = 0; i < s_sight.n; i++) {
            if (s_item_src[i] && strcmp(s_item_src[i], w->id) == 0 &&
                ph_alert_passes((ph_conf_t)s_sight.it[i].conf, PH_FILTER_DEFAULT)) {
                named = true;
                break;
            }
        }
        if (!named) {
            idx[n++] = (int16_t)(-(int)t - 1);
        }
    }
    for (unsigned i = 1; i < n; i++) {
        const int16_t v = idx[i];
        unsigned j = i;
        while (j && (entry_level(idx[j - 1]) < entry_level(v) ||
                     (entry_level(idx[j - 1]) == entry_level(v) &&
                      entry_last(idx[j - 1]) < entry_last(v)))) {
            idx[j] = idx[j - 1];
            j--;
        }
        idx[j] = v;
    }
    return n;
}

static void open_card(int item, view_t back)
{
    if (item < 0 || (unsigned)item >= s_sight.n) {
        return;
    }
    s_item = item;
    s_card_back = back;
    s_view = VIEW_ITEM;
}

/* A sighting opens its card; a watch opens the watch itself, whose own face
 * and detail pages ARE its technical information. */
static void open_entry(int e, view_t back)
{
    if (e >= 0) {
        open_card(e, back);
    } else {
        s_stop = -1;
        home_open((unsigned)(-e - 1));
    }
}

/* psg_note, remembering which lens heard it. */
static void sight_note(pcat_cat_t cat, ph_conf_t conf, const char *name,
                       const uint8_t addr[6], uint64_t now, const char *src)
{
    const bool fresh = psg_note(&s_sight, cat, conf, name, addr, now);
    static uint16_t s_item_gen[PSG_MAX];
    for (unsigned i = 0; i < s_sight.n; i++) {
        const psg_item_t *it = &s_sight.it[i];
        if (it->gen != s_item_gen[i]) {
            /* The book reused this slot for a different thing. */
            s_item_gen[i] = it->gen;
            s_item_src[i] = NULL;
            s_item_drill[i] = false;
        }
        const bool same = addr ? (it->has_addr && memcmp(it->addr, addr, 6) == 0)
                               : (!it->has_addr && strncmp(it->name, name, PSG_NAME - 1) == 0); /* as the book stores it */
        if (same) {
            /* THE WATCH WHOSE WORDS ARE ON AN ATTACK'S ENTRY OWNS IT.
             *
             * An attack's entry is the network's, so a second kind of
             * attack on the same network takes over the first one's entry
             * and its line. The owner used to stay whoever wrote it first:
             * a disconnect flood on a network that had been copied four
             * minutes earlier was "Deauth: ..." on the glass and Twin's in
             * the books, and the front page - which asks the OWNER whether
             * frames are still arriving - said ATTACK OVER, quiet for 255 s,
             * of an attack in its first second. Seen on the bench, drill 4
             * then drill 3, 2026-12-03. */
            if (!s_item_src[i] ||
                (cat == PCAT_ATTACK && src && name &&
                 strncmp(it->name, name, PSG_NAME - 1) == 0)) {
                s_item_src[i] = src;
            }
            /* What a drill raises is the drill's, and says so for as long
             * as it is on the glass. What was in the book before it began
             * is still the room's (ph_drill_owns). A real finding noted
             * outside a drill clears the mark. */
            s_item_drill[i] = ph_drill_owns(drill_in_effect(now),
                                            s_item_drill[i], fresh,
                                            cat == PCAT_ATTACK);
            break;
        }
    }
}

static const char *active_src(void)
{
    const pharos_lens_t *l = pharos_lens_active();
    return l ? l->id : NULL;
}

/* Leaving an alert or a card: back where the operator was. */
static void close_card(void)
{
    const view_t back = s_card_back;
    s_item = -1;
    if (back == VIEW_STORY) {
        s_view = VIEW_STORY;
        return;
    }
    if (back == VIEW_LIVE && pharos_lens_active()) {
        s_view = VIEW_LIVE;
        return;
    }
    if (back == VIEW_BROWSE) {
        s_view = VIEW_BROWSE;
        paint_browse();
        return;
    }
    /* The other places an alert can interrupt. A lens page goes back to its
     * lens if it is still running; the technical page belonged to the card
     * that just closed, so it goes to the list; the rest are views with
     * their own way back. Anything else goes home - properly. */
    if ((back == VIEW_ADVICE || back == VIEW_DETAIL || back == VIEW_OPENED) &&
        pharos_lens_active()) {
        s_view = back;
        return;
    }
    if (back == VIEW_TECH) {
        s_view = VIEW_STORY;
        return;
    }
    if (back == VIEW_QUICK || back == VIEW_AWAY) {
        s_view = back;
        return;
    }
    if (back == VIEW_HOME) {
        s_view = VIEW_HOME; /* the ring, running or paused, as it was */
        return;
    }
    go_home();
}

/* THE ITEM THE NEXT ALERT WILL ANNOUNCE, or -1. The rules of the
 * interruption live here, in one place. */
static int alert_candidate(void)
{
    int best = -1;
    for (unsigned i = 0; i < s_sight.n; i++) {
        const psg_item_t *it = &s_sight.it[i];
        if (it->cat != PCAT_ATTACK && it->cat != PCAT_TRACKER) {
            continue;
        }
        if (!ph_alert_passes((ph_conf_t)it->conf, PH_FILTER_DEFAULT) || it->acked) {
            continue;
        }
        /* Announced per entry: never yet, upgraded since, or (for a finding
         * without an address) noted again since it was last announced. */
        {
            const bool never = (it->alerted_us == 0);
            const bool upgraded = !never && it->conf > it->alerted_conf;
            const bool again = !never && !it->has_addr && it->cat != PCAT_ATTACK &&
                               it->last_us > it->alerted_us;
            if (!never && !upgraded && !again) {
                continue;
            }
        }
        /* Interrupting somebody is a claim of its own: only an attack the
         * watch is SURE of does it, and Bluetooth spam. Any other possible
         * one waits on the front page. */
        if (it->cat == PCAT_ATTACK &&
            !ph_attack_interrupts(it->conf, s_item_src[i])) {
            continue;
        }
        /* The most serious first, and only among equals the newest: a newer
         * tracker must not displace an attack, which the mark below would
         * then record as announced without it ever having interrupted. */
        if (best < 0 || ITEM_LEVEL(*it) > ITEM_LEVEL(s_sight.it[best]) ||
            (ITEM_LEVEL(*it) == ITEM_LEVEL(s_sight.it[best]) &&
             it->first_us > s_sight.it[best].first_us)) {
            best = (int)i;
        }
    }
    return best;
}

/* EVERY WATCH WITH A FINDING, NOTED ONCE PER EPISODE AND DATED BY IT.
 *
 * Run from the main loop on every tick, after the tower has reported and
 * before alert_check: this used to live inside paint_home, so an attack
 * found while the glass showed a live face, a card or the story was never
 * written to the book and never alerted (found on the bench 2026-12-01).
 * The name carries the victim network when the watch knew it, and that
 * network's address keys the entry, so a flood that keeps raising its peak
 * is one entry that stays - not a card that pops back on every new high.
 *
 * It reads the watch's EPISODE (ptw_watch_t::ep_state), not its high-water
 * mark. The mark only moves when a reading beats it, so a second attack
 * that scored what the first had - and they saturate - was never noted
 * here, never reopened and never announced. */
/* The glass says an attack has stopped after the same silence the tower
 * needs before it will call an episode over: what was shown as ended is
 * what gets announced when it starts again. */
_Static_assert(ATTACK_QUIET_US == PTW_EPISODE_QUIET_US,
               "the card's STOPPED and the tower's end of an episode must agree");
static void attack_latch_tick(void)
{
    static const struct { const char *id; const char *say; } k_attack[] = {
        { "wifi.watch",    "someone is deauthing" },
        { "wifi.mirage",   "fake networks flooding" },
        { "wifi.karma",    "a radio answering all" },
        { "wifi.twin",     "an evil twin" },
        { "wifi.squall",   "the band is jammed" },
        { "wifi.harvest",  "handshakes being taken" },
        { "wifi.sentinel", "this site has changed" },
        { "rf.rival",      "Bluetooth spam" },
        { "mic.whisper",   "a silent tracking tone" },
    };
    static uint64_t s_noted_ep_us[sizeof(s_tower.w) / sizeof(s_tower.w[0])];
    static uint32_t s_noted_gen[sizeof(s_tower.w) / sizeof(s_tower.w[0])];
    for (unsigned wi = 0; wi < s_tower.n; wi++) {
        const ptw_watch_t *w = &s_tower.w[wi];
        /* Something to note: the episode began or rose, or its victim
         * changed. The tower decides when one episode has ended and another
         * begun (the air quiet and the reading back down, for a watch that
         * counts hostile frames; for the others only an acknowledgement). */
        if (w->ep_state < PTW_ELEVATED ||
            (w->ep_us == s_noted_ep_us[wi] && s_watch_subject[wi].gen == s_noted_gen[wi])) {
            continue;
        }
        s_noted_ep_us[wi] = w->ep_us;
        s_noted_gen[wi] = s_watch_subject[wi].gen;
        const char *say = NULL;
        for (unsigned i = 0; i < sizeof(k_attack) / sizeof(k_attack[0]); i++) {
            if (strcmp(w->id, k_attack[i].id) == 0) {
                say = k_attack[i].say;
                break;
            }
        }
        if (!say) {
            continue;
        }
        /* Graded by THIS episode: a network attacked for certain an hour
         * ago does not lend a merely possible second attack its certainty. */
        const ph_conf_t c = (w->ep_state >= PTW_ALARM) ? PH_CONF_HIGH : PH_CONF_MED;
        char nm[PSG_NAME];
        const bool subj = s_watch_subject[wi].known;
        ph_attack_name(w->id, say, subj ? s_watch_subject[wi].ssid : NULL,
                       subj ? s_watch_subject[wi].channel : 0u, nm, sizeof nm);
        const uint8_t *addr = subj ? s_watch_subject[wi].addr : NULL;
        const int had = psg_find(&s_sight, PCAT_ATTACK, nm, addr);
        /* THE NEXT NOTE AFTER AN EPISODE ENDED IS A NEW ONE: announced
         * again, dated afresh. The entry is an earlier episode's if it was
         * last written before this one began - or if somebody has already
         * said "seen" to it. */
        if (had >= 0 && (s_sight.it[had].acked ||
                         ptw_episode_since(&s_tower, wi, s_sight.it[had].last_us))) {
            psg_reopen(&s_sight, had, w->ep_us);
            ESP_LOGI(TAG, "attack again: %s", nm);
        }
        sight_note(PCAT_ATTACK, c, nm, addr, w->ep_us, w->id);
    }
}

/* "I HAVE SEEN IT", for the ring and the book together - the middle press
 * on home, and the press on a card whose attack has stopped. */
static void findings_acknowledge(const char *toast)
{
    ptw_acknowledge(&s_tower);
    psg_acknowledge(&s_sight); /* the book too, or the headline stays */
    ESP_LOGI(TAG, "watchtower: findings acknowledged");
    if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
        pharos_hud_toast(toast);
        pharos_bsp_display_unlock();
    }
}

static void alert_check(uint64_t now)
{
    if (s_view == VIEW_GUIDE) {
        return;
    }
    const int best = alert_candidate();
    if (best >= 0) {
        s_alert_mark_us = now;
        s_alert_at_us = now;
        s_sight.it[best].alerted_us = now;
        s_sight.it[best].alerted_conf = s_sight.it[best].conf;
        if (s_view != VIEW_ALERT && s_view != VIEW_ITEM) {
            s_card_back = s_view;
        }
        s_item = best;
        s_view = VIEW_ALERT;
        chime(s_sight.it[best].cat == PCAT_ATTACK
                  ? PHAROS_ALERT_ALARM : PHAROS_ALERT_SUSPECT);
        screen_wake(false);
        ESP_LOGW(TAG, "alert: %s", s_sight.it[best].name);
        return;
    }
    /* An alert nobody answered steps aside after a while - it is still on
     * the front page and in WHAT I FOUND, so nothing is lost. */
    if (s_view == VIEW_ALERT && now - s_alert_at_us > PHAROS_ALERT_SHOW_US) {
        close_card();
    }
}

/* Offer an address to the catalogue and write down anything it recognises.
 *
 * Shared by the network and device hooks because the question is the same
 * one - the catalogue matches on the first three bytes and does not care
 * whether the radio was transmitting a beacon or an advertisement. */
static void catalogue_offer(const uint8_t mac[6], uint64_t now)
{
    const pcat_sig_t *sig = pcat_lookup(mac);
    if (!sig) {
        return;
    }
    sight_note((pcat_cat_t)sig->cat, (ph_conf_t)sig->conf, sig->name, mac, now,
               active_src());
}

void pharos_survey_network(const uint8_t bssid[6], uint8_t grade, uint32_t flags)
{
    const uint64_t now = (uint64_t)esp_timer_get_time();
    psv_note_network(&s_survey, bssid, grade, flags, now);
    catalogue_offer(bssid, now);
}

void pharos_survey_device(const uint8_t mac[6], uint8_t names, bool randomised)
{
    const uint64_t now = (uint64_t)esp_timer_get_time();
    psv_note_device(&s_survey, mac, names, randomised, now);
    catalogue_offer(mac, now);

    /* A DEVICE NAMING THE NETWORKS IT REMEMBERS.
     *
     * Probe and Roster have always known this and it only ever reached the
     * glass from inside those lenses. It is the most quietly alarming thing
     * this device finds in an ordinary room: a phone in somebody's pocket
     * listing the places it has been, to anybody with a receiver.
     *
     * Graded by what it actually proves. A device that randomises its
     * address and still leaks names is trackable despite trying not to be,
     * which is a finding; one broadcasting from a stable address is simply
     * doing what the standard allows and is noted, not alarmed on. Counting
     * it at all is only honest because the sentence never names the device
     * and the book never shows an address. */
    if (names > 0u) {
        char what[PSG_NAME];
        /* Sized to the field, which the compiler checked and I had not:
         * "a device naming 255 networks" is exactly PSG_NAME and the last
         * character had nowhere to go. 23 characters at the worst case. */
        snprintf(what, sizeof(what), "leaks %u network name%s",
                 (unsigned)names, names == 1u ? "" : "s");
        sight_note(PCAT_LEAK, randomised ? PH_CONF_HIGH : PH_CONF_MED, what, mac,
                   now, active_src());
    }
}

void pharos_sight_tracker(const uint8_t addr[6], uint8_t kind, bool following)
{
    const char *nm = pv_kind_name((pv_kind_t)kind);
    if (!nm || !*nm) {
        return;
    }
    char what[PSG_NAME];
    /* FOLLOWING IS THE WHOLE DIFFERENCE AND IT GOES IN THE WORDS.
     *
     * A tag seen once is somebody's keys; a tag that has been with you
     * across locales after you actually moved is the finding this lens
     * exists for. The name says which, so the sentence on the front page
     * cannot be read as an accusation when it is only an inventory - and
     * the grade follows the same line, because MEDIUM is the floor the
     * operator's filter ships at and a bystander's keys should not pass it
     * as if they were a stalking report. */
    if (following) {
        snprintf(what, sizeof(what), "%s following you", nm);
    } else {
        snprintf(what, sizeof(what), "%s nearby", nm);
    }
    sight_note(PCAT_TRACKER, following ? PH_CONF_HIGH : PH_CONF_LOW, what, addr,
               (uint64_t)esp_timer_get_time(), "ble.vigil");
}

void pharos_survey_tool(uint8_t kind, bool present)
{
    const uint64_t now = (uint64_t)esp_timer_get_time();
    psv_note_tool(&s_survey, kind, present, now);

    /* SOMEBODY ELSE'S HARDWARE, BY NAME.
     *
     * Rival already identifies the KIND - a Flipper Zero, a Pwnagotchi, a
     * serial bridge - and it was only ever readable inside the Rival lens.
     * The name it already has is the name the front page wants. Graded
     * MEDIUM: Rival matches on an advertised name or a service, which is
     * consistent with the thing and is not a registry assignment, and
     * ph_conf_legal() would refuse HIGH on that evidence anyway.
     *
     * No address here - Rival reports a kind, not a radio - so the book
     * deduplicates these on the name, which is right: two Flippers in a room
     * are one answer to "is there Flipper hardware here". */
    if (present) {
        const char *nm = prv_kind_name((prv_kind_t)kind);
        /* NOT EVERY KIND IS HACKING GEAR.
         *
         * A Flipper, a Pwnagotchi, a deauther, a rogue-AP box and a cable
         * implant are attack hardware. A BLE serial bridge, a bare dev board
         * and an open development AP are the parts inside hobby projects,
         * door locks and the operator's own bench - and filing them as
         * "HACKING TOOL" with "someone nearby carries hacking gear" told
         * somebody that about their own ESP32. Those are kept at LOW, which
         * the default filter does not show: still in the Rival lens, never
         * an accusation on the front page. */
        const prv_kind_t k = (prv_kind_t)kind;
        const bool gear = (k == PRV_KIND_FLIPPER || k == PRV_KIND_PWNAGOTCHI ||
                           k == PRV_KIND_DEAUTHER || k == PRV_KIND_PINEAPPLE ||
                           k == PRV_KIND_IMPLANT);
        if (nm && *nm) {
            sight_note(PCAT_TOOL, gear ? PH_CONF_MED : PH_CONF_LOW, nm, NULL, now,
                       "rf.rival");
        }
    }
}

bool pharos_survey_read(struct psv_report *out)
{
    if (!out) {
        return false;
    }
    psv_summarise(&s_survey, (uint64_t)esp_timer_get_time(), (psv_report_t *)out);
    return true;
}

static unsigned away_count(uint64_t since)
{
    unsigned n = 0;
    for (unsigned i = 0; i < s_sight.n; i++) {
        if (s_sight.it[i].first_us >= since &&
            ph_alert_passes((ph_conf_t)s_sight.it[i].conf, PH_FILTER_DEFAULT)) {
            n++;
        }
    }
    return n;
}

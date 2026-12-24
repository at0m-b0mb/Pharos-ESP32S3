/* Pharos UI - ui_tower.inc
 *
 * THE WATCHTOWER: the ring of checks that take turns on the one radio,
 * what each last said, and the ring's own settings.
 *
 * Part of pharos_ui.c, which includes this file: the UI runtime is one
 * translation unit split by topic, so every helper here is static and
 * shares the state in ui_state.inc. See ui/README.md for the map. */

static void subject_capture(int wi, const struct pharos_lens_display *d,
                            ptw_state_t st)
{
    if (wi < 0 || wi >= (int)PTW_MAX_WATCHES || st < PTW_ELEVATED) {
        return;
    }
    /* Who and at whom, whenever the lens says: a flood of invented networks
     * has an actor and an aim but no one victim to name, and its finding's
     * page was left without either. */
    if (d->actor[0] || d->target[0]) {
        if (!s_watch_who) {
            s_watch_who = heap_caps_calloc(PTW_MAX_WATCHES, sizeof(*s_watch_who),
                                           MALLOC_CAP_SPIRAM);
        }
        if (s_watch_who) {
            snprintf(s_watch_who[wi].actor, sizeof s_watch_who[wi].actor, "%s",
                     d->actor);
            snprintf(s_watch_who[wi].target, sizeof s_watch_who[wi].target, "%s",
                     d->target);
        }
    }
    if (!d->has_subject) {
        return;
    }
    if (!s_watch_subject[wi].known ||
        memcmp(s_watch_subject[wi].addr, d->subject_addr, 6) != 0) {
        s_watch_subject[wi].gen++; /* a new victim */
    }
    s_watch_subject[wi].known = true;
    snprintf(s_watch_subject[wi].ssid, sizeof s_watch_subject[wi].ssid, "%s",
             d->subject);
    memcpy(s_watch_subject[wi].addr, d->subject_addr, 6);
    s_watch_subject[wi].channel = d->subject_channel;
}

/* The tower watch behind a book entry, or -1. */
static int attack_watch_of(int item)
{
    if (item < 0 || item >= (int)PSG_MAX || !s_item_src[item]) {
        return -1;
    }
    return ptw_find(&s_tower, s_item_src[item]);
}

static bool attack_live(int wi, uint64_t now)
{
    if (wi < 0 || (unsigned)wi >= s_tower.n || !s_tower.w[wi].hostile_us) {
        return false;
    }
    const uint64_t h = s_tower.w[wi].hostile_us;
    if (h && now >= h && (now - h) < ATTACK_LIVE_US) {
        return true;
    }
    /* The watch's clock only runs while it holds the radio; the radio's
     * own tally runs always, and frames still arriving are never "over". */
    pharos_disconnect_tally_t t;
    pharos_radio_disconnects(&t);
    return t.recent >= 3u;
}

/* STILL HOT: an acknowledge is refused while hostile frames keep arriving,
 * or while a watch with no frame clock of its own is live above ELEVATED
 * (an evil twin is a standing fact; clearing it would only re-latch it). */
static bool tower_still_hot(uint64_t now)
{
    if (ptw_live_hostile(&s_tower, now, ATTACK_QUIET_US) >= 0) {
        return true;
    }
    pharos_disconnect_tally_t t;
    pharos_radio_disconnects(&t);
    if (t.recent >= 3u) {
        return true;
    }
    for (unsigned i = 0; i < s_tower.n; i++) {
        const ptw_watch_t *w = &s_tower.w[i];
        if (w->armed && !w->hostile_us && w->state >= PTW_ELEVATED &&
            ptw_freshness(&s_tower, i, now) == PTW_FRESH) {
            return true;
        }
    }
    return false;
}

static unsigned attack_quiet_s(int wi, uint64_t now)
{
    if (wi >= 0 && (unsigned)wi < s_tower.n && !s_tower.w[wi].hostile_us) {
        /* No frame clock: quiet since its reading came back down. */
        return (unsigned)(ptw_calm_for(&s_tower, (unsigned)wi, now) / 1000000ull);
    }
    if (wi < 0 || (unsigned)wi >= s_tower.n || !s_tower.w[wi].hostile_us) {
        return 0;
    }
    const uint64_t h = s_tower.w[wi].hostile_us;
    return (now > h) ? (unsigned)((now - h) / 1000000ull) : 0u;
}

/* How a lens' own display maps onto the one scale the ring can draw. Every
 * engine has its own bands; the ring needs a single answer to "how much should
 * this worry somebody", so the score - which every engine already calibrates
 * against its own ceiling - is what carries across. */
static ptw_state_t tower_state_of(const struct pharos_lens_display *d)
{
    if (!d) {
        return PTW_QUIET;
    }
    /* A lens that cannot hear has no opinion - not a quiet one, and not a
     * finding. See pharos_lens_display::deaf. */
    if (d->deaf) {
        return PTW_UNKNOWN;
    }
    /* A lens whose score is not a threat scale states its own ring severity;
     * see pharos_lens_display::alert. Only the lenses whose score genuinely
     * measures threat let the ring read it off the number. */
    if (d->has_alert) {
        switch (d->alert) {
        case 3:  return PTW_ALARM;
        case 2:  return PTW_ELEVATED;
        case 1:  return PTW_NOTED;
        default: return PTW_QUIET;
        }
    }
    if (!d->has_score) {
        return PTW_QUIET; /* running, nothing to report is a real answer */
    }
    if (d->score >= 70u) return PTW_ALARM;
    if (d->score >= 45u) return PTW_ELEVATED;
    if (d->score >= 20u) return PTW_NOTED;
    return PTW_QUIET;
}

/* Which lenses go on the ring.
 *
 * The observing lenses - the ones that answer a question about the room right
 * now. A trainer has nothing to watch, and the settings page is not a watch,
 * so putting either on the ring would pad the count of watches armed with
 * things that cannot report. */
static void tower_arm_all(void)
{
    /* THE RING IS ORDERED ON PURPOSE, AND IT IS SHORT ON PURPOSE.
     *
     * Registry order put Watch - the headline detector, the whole reason this
     * project exists - tenth of twelve, and twelve watches at six seconds each
     * is a seventy-second lap. Every dot would spend most of its life stale,
     * which on a ring whose honesty rests on freshness is close to useless.
     *
     * So: a stated running order, headliners first, and a cap. Eight watches
     * at five seconds is a forty-second lap, and eight labels fit round a
     * 466 px circle without colliding. Anything not on the ring is still one
     * press away through the browser - it just is not something the device
     * promises to keep checking on its own. */
    /* THE RING IS ORDERED ON PURPOSE, AND WEIGHTED ON PURPOSE.
     *
     * Registry order put Watch - the headline detector, the whole reason this
     * project exists - tenth of twelve. And arming everything uniformly makes
     * a sixty-five second lap, so the flood detector would be deaf for a
     * minute at a stretch in order to re-count the same access points.
     *
     * So each watch says how often it needs the radio. An EVENT lasts seconds
     * and is missed if you are elsewhere; a STANDING FACT changes over minutes
     * and is none the worse for being checked every other lap. Adding more
     * surveys now costs the event detectors nothing. */
    /* `on` is whether it ships ARMED. All seventeen are available and one tap
     * away in the Ring lens; TEN are on to begin with (count the `true`s
     * below - this comment has been wrong about the number three times).
     *
     * The history, because the reasoning still holds even though the number
     * moved. It was eleven, then seven, for the two reasons below. Karma and
     * Harvest came back, making nine, once they could listen under every
     * other watch: an armed listener costs no radio time, only its own turn,
     * and theirs come every third and fourth lap. */
    /* ---- WHY SEVEN, WHEN IT WAS SEVEN ----
     *
     * Two reasons, and they point the same way.
     *
     * THE PRODUCT. Eleven watches is eleven turns of a single radio, so the
     * lap was fifty-five seconds and any given detector was listening for
     * five of them. Seven makes the lap thirty-five, which is the difference
     * between a front page that is usually current and one that is usually
     * stale - and staleness on this device is not a cosmetic problem,
     * because the whole ring is built around admitting how old a reading is.
     *
     * THE MEMORY. Every turn tears the Wi-Fi driver down and builds it back
     * up, and each build wants about forty kilobytes of internal RAM. With
     * the HALO front page on the glass there was not reliably that much, and
     * lenses began logging `esp_wifi_init failed: ESP_ERR_NO_MEM` and simply
     * not running. Fewer turns is fewer chances to lose that race.
     *
     * WHAT IS OFF IS NOT GONE. Ward, Probe, Squall and the rest are still
     * registered, still launchable, and still one tap away in the ring
     * editor. What they lost is an automatic slice of every lap they mostly
     * spent finding nothing. The nine that are on answer the questions the
     * front page asks: is anyone attacking (watch, twin, mirage, karma,
     * harvest), what hardware is here (roster, census, rival), and is
     * anything following me (vigil).
     */
    static const struct { const char *id; uint8_t period; bool on; } k_ring[] = {
        /* Events: every lap. Miss the lap, miss the attack. */
        { "wifi.watch",   1, true  }, /* deauthentication - the headliner  */
        { "wifi.twin",    1, true  }, /* evil twin / rogue AP              */
        { "wifi.mirage",  1, true  }, /* beacon and SSID floods            */
        /* Rival and Vigil hear Bluetooth all the time now (the background
         * observer), so their own turn - a faster scan that costs Wi-Fi half
         * its frames while it lasts - comes less often than it used to. */
        { "rf.rival",     2, true  }, /* Flippers and pentest hardware     */
        { "net.roster",   1, true  }, /* every device here - and the cameras
                                       * the catalogue names out of it     */
        /* On, now that it listens under every other watch: the hearing
         * costs no radio time. Its own turn (a slow sweep that learns
         * which names each radio announces) comes every third lap. */
        { "wifi.karma",   3, true  }, /* a radio answering to any name     */
        /* On, now that it listens under every other watch. Its own turn
         * adds every data frame rather than a thinned few and comes every
         * fourth lap; it takes the radio out of turn when it has something
         * to judge. */
        { "wifi.harvest", 4, true  }, /* handshake and PMKID collection    */
        /* Listens under every other watch and needs one frame or a few, so
         * its own turn (to camp where something was heard) is rare. */
        { "wifi.tamper",  4, true  }, /* forged frames at any network      */
        { "wifi.ward",    1, false }, /* one network, guarded specifically */

        /* Standing facts: every other lap is plenty. */
        { "wifi.census",  2, true  }, /* how safe the neighbours are       */
        { "ble.vigil",    3, true  }, /* is a tracker travelling with you  */
        { "wifi.probe",   2, false }, /* what devices leak by asking       */
        { "wifi.squall",  2, false }, /* busy, broken, or jammed           */
        { "mic.whisper",  2, false }, /* ultrasonic beacons in the room    */

        /* Slower still: a baseline drifts over many minutes, and the
         * spectrum waterfall is a picture to go and look at rather than
         * something that needs catching in the act. */
        { "wifi.sentinel", 3, false },
        { "wifi.spectrum", 3, false },
        /* Off by default: it grades how loud YOUR OWN tooling is, which is a
         * thing somebody switches on deliberately while testing, not a watch
         * that wants a slice of every lap. */
        { "train.footprint", 4, false },
    };
    const unsigned want = (unsigned)(sizeof(k_ring) / sizeof(k_ring[0]));

    ptw_reset(&s_tower, 5000);
    for (unsigned i = 0; i < want && s_tower.n < PTW_MAX_WATCHES; i++) {
        const pharos_lens_t *l = pharos_lens_find(k_ring[i].id);
        /* A name here that does not resolve is a typo or a renamed lens. It
         * degrades gracefully - the ring just carries one fewer watch - and
         * that is exactly why it has to be LOUD: "rf.rival" was written
         * "ble.rival" and the only symptom was a ring with seven dots instead
         * of eight, which looks like a design decision. tools/check_lenses.sh
         * now fails the build on it; this catches a lens renamed at runtime. */
        if (!l) {
            ESP_LOGE(TAG, "watchtower: no lens '%s' - ring is short one watch",
                     k_ring[i].id);
            continue;
        }
        if (!l->display || !lens_launchable(l)) {
            ESP_LOGW(TAG, "watchtower: %s cannot join the ring%s", l->id,
                     l->display ? " (radio locked)" : " (no display)");
            continue;
        }
        /* Eight characters, not eleven: thirteen labels round a 466 px circle
         * leaves about seventy pixels each, and eleven characters needs more
         * than that - so the longest names would have overlapped their
         * neighbours rather than been read. Every lens name is legible at
         * eight ("SENTINEL", "SPECTRUM", "HARVEST"). */
        /* Seven characters. Thirteen labels round a 466 px circle leaves
         * about sixty pixels of arc each, and the ones that meet horizontally
         * at the top and bottom of the dial have less than that - so the long
         * names ran into their neighbours. Staggered radii (see home_layout)
         * do most of the work; this does the rest. */
        /* Nine, not seven. Fewer labels are drawn now, so there is room for
         * a name that is actually a name - SENTINEL rather than SENTINE. */
        char up[10];
        unsigned k = 0;
        for (; l->name[k] && k < sizeof(up) - 1; k++) {
            const char c = l->name[k];
            up[k] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
        }
        up[k] = '\0';
        const int slot = ptw_arm_every(&s_tower, l->id, up, k_ring[i].period);
        if (slot >= 0 && !k_ring[i].on) {
            /* Available, not armed. Refused only if it would empty the ring,
             * which cannot happen while anything above it is on. */
            ptw_set_armed(&s_tower, (unsigned)slot, false);
        }
    }
    /* The ARMED count, not the registered one. This said "16 watches armed"
     * while eleven were, which is how a default that was not being applied
     * looked exactly like one that was. */
    unsigned on = 0;
    for (unsigned i = 0; i < s_tower.n; i++) {
        if (s_tower.w[i].armed) {
            on++;
        }
    }
    ESP_LOGI(TAG, "watchtower: %u of %u watches armed by default, %ums a lap",
             on, s_tower.n, (unsigned)ptw_lap_ms(&s_tower));
}

/* WHAT I FOUND IS EVERYTHING THE HOME SCREEN COUNTED.
 *
 * It listed only the sightings book - things with a NAME - while the home
 * verdict also counts a watch that is worried without naming anything:
 * Census grading a neighbour's weak router, Mirage seeing churn. So the
 * front page said "worth a look" and the list it opened said "Nothing yet",
 * which is the one contradiction a monitor must never show (reported from
 * the bench, 2026-11-30).
 *
 * An entry is a sighting (its index, >= 0) or a watch with something to
 * report (-(tower index + 1)). A watch whose finding is already a named
 * sighting is not listed twice. Most serious first, then newest. */
static uint8_t watch_level(const ptw_watch_t *w)
{
    const ptw_state_t st = (w->peak_state > w->state) ? w->peak_state : w->state;
    switch (st) {
    case PTW_ALARM:    return 3u;
    case PTW_ELEVATED: return 2u;
    case PTW_NOTED:    return 1u;
    default:           return 0u;
    }
}

/* THE RING'S ARMED SET IS THE LISTENING SET. Every armed watch that says
 * what it wants to hear (pharos_lens_t.wants) overhears from now on; one
 * that is switched off stops. Under the lens mutex, which the pump holds
 * while it delivers, so the pump never walks a table being changed - and a
 * lens is armed (its lock made, its engine primed) before the pump can
 * hand it a frame. */
static void tower_sync_listeners(void)
{
    const bool locked = s_lens_mtx && xSemaphoreTake(s_lens_mtx, portMAX_DELAY) == pdTRUE;
    unsigned n = 0;
    for (unsigned i = 0; i < s_tower.n; i++) {
        const pharos_lens_t *l = pharos_lens_find(s_tower.w[i].id);
        if (!l || !l->wants) {
            continue;
        }
        if (pharos_lens_listen(l, s_tower.w[i].armed) && s_tower.w[i].armed) {
            n++;
        }
    }
    if (locked) {
        xSemaphoreGive(s_lens_mtx);
    }
    ESP_LOGI(TAG, "watchtower: %u watch%s hear every frame", n, n == 1u ? "" : "es");
    /* Bluetooth all the time, for the armed watches that asked for it - and
     * off again when the last of them is disarmed. The radio refuses unless
     * such a watch exists, so this cannot switch the observer on for
     * nobody. */
    bool ble = false;
    for (unsigned i = 0; i < s_tower.n; i++) {
        const pharos_lens_t *l = pharos_lens_find(s_tower.w[i].id);
        if (l && s_tower.w[i].armed && (l->wants & PHAROS_WANT_BLE) &&
            pharos_lens_is_listening(l)) {
            ble = true;
        }
    }
    if (ble != pharos_radio_ble_background_on()) {
        (void)pharos_radio_ble_background(ble);
    }
}

/* Two scratch blocks for a save, from PSRAM: they are needed for a moment a
 * few times in the device's life and internal RAM has none to spare. */
static uint8_t *ring_scratch(void)
{
    return heap_caps_malloc(PTW_SAVE_MAX, MALLOC_CAP_SPIRAM);
}

static void ring_save(void)
{
    nvs_handle_t h;
    if (nvs_open("pharos", NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    uint8_t *prev = ring_scratch();
    uint8_t *out = ring_scratch();
    if (prev && out) {
        /* The save being replaced: names in it that are not on the ring
         * this boot are carried into the new one. */
        size_t plen = PTW_SAVE_MAX;
        if (nvs_get_blob(h, RING_NVS_KEY, prev, &plen) != ESP_OK) {
            plen = 0;
        }
        const size_t len = ptw_save(&s_tower, prev, plen, out, PTW_SAVE_MAX);
        if (len && nvs_set_blob(h, RING_NVS_KEY, out, len) == ESP_OK) {
            /* Saved by name: the position-keyed save has nothing left to
             * say, and two saves would be two answers. */
            nvs_erase_key(h, "ring_ver");
            nvs_erase_key(h, "ring_n");
            nvs_erase_key(h, "ring_on");
            nvs_erase_key(h, "ring_per");
            nvs_commit(h);
        } else {
            ESP_LOGW(TAG, "ring: not saved");
        }
    } else {
        ESP_LOGW(TAG, "ring: not saved (no memory)");
    }
    heap_caps_free(prev);
    heap_caps_free(out);
    nvs_close(h);
}

static void ring_load(void)
{
    nvs_handle_t h;
    if (nvs_open("pharos", NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    int took = -1;
    const char *how = "by name";
    uint8_t *buf = ring_scratch();
    size_t len = PTW_SAVE_MAX;
    if (buf && nvs_get_blob(h, RING_NVS_KEY, buf, &len) == ESP_OK) {
        took = ptw_load(&s_tower, buf, len);
    }
    heap_caps_free(buf);
    if (took < 0) {
        /* No save by name. An older firmware may have left one by position:
         * each position is read as the watch that stood there THEN, so the
         * owner's choice survives the ring having grown since. It is
         * rewritten by name the next time the ring is saved. */
        uint8_t ver = 0, n = 0;
        uint16_t armed = 0;
        uint8_t period[PTW_MAX_WATCHES];
        size_t plen = sizeof(period);
        if (nvs_get_u8(h, "ring_ver", &ver) == ESP_OK && ver == RING_NVS_V2 &&
            nvs_get_u8(h, "ring_n", &n) == ESP_OK &&
            nvs_get_u16(h, "ring_on", &armed) == ESP_OK) {
            if (nvs_get_blob(h, "ring_per", period, &plen) != ESP_OK) {
                plen = 0;
            }
            took = ptw_load_v2(&s_tower, n, armed, period, plen);
            how = "from the older save";
        }
    }
    nvs_close(h);
    unsigned on = 0;
    for (unsigned i = 0; i < s_tower.n; i++) {
        on += s_tower.w[i].armed ? 1u : 0u;
    }
    if (took < 0) {
        ESP_LOGI(TAG, "ring: no saved choice, %u of %u armed as shipped", on,
                 s_tower.n);
        return;
    }
    ESP_LOGI(TAG, "ring: restored %s, %d of %u watches had a saved choice, "
                  "%u armed (%ums a lap)", how, took, s_tower.n, on,
             (unsigned)ptw_lap_ms(&s_tower));
}

bool pharos_ui_ring_at(unsigned i, const char **name, bool *armed,
                       uint8_t *period, uint8_t *state)
{
    if (i >= s_tower.n) {
        return false;
    }
    if (name)   *name = s_tower.w[i].name;
    if (armed)  *armed = s_tower.w[i].armed;
    if (period) *period = s_tower.w[i].period ? s_tower.w[i].period : 1u;
    if (state)  *state = (uint8_t)s_tower.w[i].state;
    return true;
}

bool pharos_ui_ring_toggle(unsigned i)
{
    if (i >= s_tower.n) {
        return false;
    }
    if (!ptw_set_armed(&s_tower, i, !s_tower.w[i].armed)) {
        return false; /* refused - the last watch cannot be switched off */
    }
    ring_save();
    tower_sync_listeners();
    ESP_LOGI(TAG, "watchtower: %s %s (%ums a lap)", s_tower.w[i].name,
             s_tower.w[i].armed ? "on" : "off",
             (unsigned)ptw_lap_ms(&s_tower));
    return true;
}

bool pharos_ui_ring_cycle_period(unsigned i)
{
    uint8_t p = 0;
    if (!pharos_ui_ring_at(i, NULL, NULL, &p, NULL)) {
        return false;
    }
    p = (uint8_t)((p % PTW_MAX_PERIOD) + 1u);
    if (!ptw_set_period(&s_tower, i, p)) {
        return false;
    }
    ring_save();
    return true;
}

void pharos_ui_ring_set_running(bool on)
{
    s_ring_paused_by_hand = !on; /* a deliberate pause is not timed out */
    s_tower_on = on;
    if (!on) {
        lens_halt();
    }
    ESP_LOGI(TAG, "watchtower %s", on ? "running" : "paused");
}

/* Is a background watch asking for the radio right now, under a ring that
 * is not turning? Asked four times a second, so a second covers it. */
static bool lead_waiting(uint64_t now)
{
    return s_lead_waiting_us && now >= s_lead_waiting_us &&
           now - s_lead_waiting_us < 1000000ull;
}

/* THE RING PAGE'S TOP ROW. It used to call pharos_ui_ring_set_running, and
 * could not work: the Ring page is a page, opening it by hand had already
 * stopped the rotation, so the row always read PAUSED - and pressing it
 * started the rotation, which put the next watch's face on the glass in
 * place of the page being read. The row now sets the CHOICE and leaves the
 * ring where an open page holds it; ring_wanted() applies the choice on the
 * way out. */
void pharos_ui_ring_choose(bool watch)
{
    s_ring_paused_by_hand = !watch;
    ESP_LOGI(TAG, "watchtower: the owner chose %s", watch ? "to watch" : "to pause");
}

void pharos_ui_ring_reset(void)
{
    nvs_handle_t h;
    if (nvs_open("pharos", NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_key(h, RING_NVS_KEY);
        nvs_erase_key(h, "ring_ver");
        nvs_erase_key(h, "ring_n");
        nvs_erase_key(h, "ring_on");
        nvs_erase_key(h, "ring_per");
        nvs_commit(h);
        nvs_close(h);
    }
    tower_arm_all();
    ESP_LOGI(TAG, "ring: reset to defaults");
}

/* APPEND, AND ADVANCE BY WHAT WAS ACTUALLY WRITTEN.
 *
 * snprintf returns the length it WOULD have written, not what it did. The
 * dump below used `k += snprintf(buf + k, ...)`, so the moment one line was
 * truncated k ran past cap - and every later call then formed `buf + k`, a
 * pointer more than one past the end of the object. That is undefined
 * behaviour even though the paired size argument is 0 and nothing is copied.
 *
 * The visible half of the same bug was that the operator's own `tower` output
 * was cut without saying so. This keeps k inside the buffer, which makes the
 * pointer arithmetic valid, and the caller can tell it filled up. */
static size_t ui_append(char *buf, size_t cap, size_t k, const char *fmt, ...)
{
    if (!buf || cap == 0u) {
        return 0u;
    }
    if (k >= cap - 1u) {
        return cap - 1u; /* full - never advance past the last byte */
    }
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(buf + k, cap - k, fmt, ap);
    va_end(ap);
    if (n < 0) {
        return k;
    }
    const size_t room = cap - k - 1u;
    return k + (((size_t)n < room) ? (size_t)n : room);
}

void pharos_ui_tower_dump(char *buf, size_t cap)
{
    if (!buf || !cap) {
        return;
    }
    const uint64_t now = (uint64_t)esp_timer_get_time();
    ptw_summary_t sum;
    ptw_summarise(&s_tower, now, &sum);
    static const char *fresh[] = { "fresh", "ageing", "expired" };
    size_t k = 0;
    k = ui_append(buf, cap, k,
                          "watchtower: %s, %u armed, dwell %ums, %u rotations\n"
                          "  headline: %s   (reporting %u, quiet %u, unknown %u,"
                          " alarms %u)\n",
                          s_tower_on ? "running" : "PAUSED", sum.armed,
                          (unsigned)s_tower.dwell_ms, (unsigned)s_tower.rotations,
                          sum.headline, sum.reporting, sum.quiet, sum.unknown,
                          sum.alarms);
    for (unsigned i = 0; i < s_tower.n; i++) {
        const ptw_watch_t *w = &s_tower.w[i];
        const ptw_freshness_t f = ptw_freshness(&s_tower, i, now);
        const uint32_t age_s =
            w->seen_us ? (uint32_t)((now - w->seen_us) / 1000000ull) : 0u;
        /* A disarmed watch reads "off" rather than "not yet". They looked
         * identical in this dump - both never-run, both expired, both zero
         * visits - and telling a watch that is switched off from one that has
         * simply not had its turn yet is the first thing anybody asks of it. */
        if (!w->armed) {
            k = ui_append(buf, cap, k, "   %-11s off\n", w->name);
            continue;
        }
        /* And what it CAUGHT, which a live reading cannot show - see
         * ptw_watch_t::peak_state. */
        char latched[40];
        latched[0] = '\0';
        if (w->peak_state >= PTW_ELEVATED) {
            const uint32_t pa = (now > w->peak_us)
                                    ? (uint32_t)((now - w->peak_us) / 1000000ull)
                                    : 0u;
            snprintf(latched, sizeof(latched), "  [caught %s %us ago]",
                     ptw_state_name(w->peak_state), (unsigned)pa);
        }
        k = ui_append(buf, cap, k,
                              "%s %-11s %-9s %3u/%-3u  %-7s %us ago  visits=%u%s\n",
                              (i == s_tower.cursor) ? " >" : "  ", w->name,
                              ptw_state_name(w->state), w->score, w->ceiling,
                              fresh[f], (unsigned)age_s, (unsigned)w->visits,
                              latched);
    }
    /* THE RIM, as the home page was last told to draw it: each question and
     * a letter for every armed check's tick, in the order they stand on its
     * arc. q quiet, n noted, F finding, A alarm, w waiting its turn, d could
     * not hear; a star after the one that had the radio. */
    if (s_home_tick_n) {
        static const char k_tick[] = "qnFAwd";
        k = ui_append(buf, cap, k, "  rim:");
        int was = -1;
        for (unsigned i = 0; i < s_home_tick_n && i < PHAROS_HUD_TICK_MAX; i++) {
            const uint8_t g = s_home_tick_group[i], t = s_home_tick_state[i];
            if ((int)g != was) {
                k = ui_append(buf, cap, k, "%s %s", was < 0 ? "" : " |",
                              ph_group_light((ph_group_t)g));
                was = (int)g;
            }
            k = ui_append(buf, cap, k, " %c%s", t < sizeof k_tick - 1u ? k_tick[t] : '?',
                          ((int)i == s_home_tick_live) ? "*" : "");
        }
        k = ui_append(buf, cap, k, "\n");
    }
    /* SAY SO IF IT DID NOT ALL FIT, rather than ending mid-watch and letting
     * the reader assume that was the last one. */
    if (k >= cap - 1u && cap > 24u) {
        const char *mark = "  ... (output truncated)\n";
        const size_t len = strlen(mark);
        memcpy(buf + cap - 1u - len, mark, len);
    }
    if (k < cap) {
        buf[k] = '\0';
    } else if (cap) {
        buf[cap - 1] = '\0';
    }
}

static void tower_rotate(void)
{
    if (!s_tower.n) {
        return;
    }
    const uint64_t now = (uint64_t)esp_timer_get_time();
    const pharos_lens_t *live = pharos_lens_active();

    /* Record what the watch holding the radio is currently saying, so its dot
     * carries a real reading rather than the last one it happened to leave. */
    bool hold = false;
    if (live) {
        struct pharos_lens_display d;
        memset(&d, 0, sizeof(d));
        if (live->display && live->display(&d)) {
            const ptw_state_t st = tower_state_of(&d);
            /* The frame clock first: the reading is judged against it (is
             * this the attack that ended, or a new one). */
            if (d.hostile_us) {
                ptw_hostile(&s_tower, live->id, d.hostile_us);
            }
            ptw_report(&s_tower, live->id, st, d.score, d.ceiling, now);
            {
                const int wi = ptw_find(&s_tower, live->id);
                if (wi >= 0) {
                    snprintf(s_watch_band[wi], sizeof s_watch_band[wi], "%s",
                             d.band[0] ? d.band : "listening");
                    /* The victim, captured the same tick the latch rises so
                     * the note that follows can name it. */
                    subject_capture(wi, &d, st);
                }
            }
            /* ONLY AN ALARM KEEPS THE RADIO - OR THE LENS ITSELF ASKS.
             *
             * "Above background" was the rule, and it was too loose: the
             * microphone watch sits at ELEVATED in any room with something at
             * 19 kHz, so it held its slice every single lap and stretched the
             * whole rotation. ELEVATED is often a standing fact about a place
             * rather than an event in progress - and a standing fact will
             * still be there next lap. An ALARM might not be. A lens that
             * counts hostile frames may ask to keep the radio while they
             * keep coming (Watch does). That hold is long, because walking
             * away from an attack in progress is the one thing the ring
             * must not do - and it is capped, because whoever sends the
             * frames decides when they stop (PTW_MAX_LENS_HOLD_SLICES). */
            s_tower.lens_hold = d.hold;
            hold = (st >= PTW_ALARM) || d.hold;
        } else {
            s_tower.lens_hold = false;
        }
    }
    /* ...AND WHAT THE WATCHES THAT ARE NOT HOLDING THE RADIO ARE SAYING.
     *
     * A listening watch is judged in the background from the frames it
     * overhears. Its reading goes on the ring like the live one's - with
     * the ceiling its real airtime earned, so a burst caught in one hopping
     * visit is a "possible attack", never an alarm, unless the evidence is
     * a contradiction that needs no airtime (an unprotected disconnect on a
     * network that demands protection). That is the short attack the owner
     * asked about: heard under another lens, named on the glass at once,
     * and confirmed by handing the watch the radio. Four times a second;
     * display() takes the lens' own lock for a copy and nothing more. */
    const pharos_lens_t *wants_radio = NULL;
    uint8_t wants_channel = 0;
    {
        static uint64_t s_overheard_us;
        if (now - s_overheard_us >= 250000ull) {
            s_overheard_us = now;
            const pharos_lens_t *ls[PHAROS_LISTEN_MAX];
            const unsigned ln = pharos_lens_listeners(ls, PHAROS_LISTEN_MAX);
            for (unsigned i = 0; i < ln; i++) {
                const pharos_lens_t *l = ls[i];
                if (l == live || !l->on_judge || !l->display) {
                    continue;
                }
                /* This is the UI task: let it file what it found by name
                 * (see pharos_lens_t.on_notes). */
                if (l->on_notes) {
                    l->on_notes();
                }
                struct pharos_lens_display d;
                memset(&d, 0, sizeof(d));
                if (!l->display(&d)) {
                    continue;
                }
                const ptw_state_t st = tower_state_of(&d);
                if (d.hostile_us) {
                    ptw_hostile(&s_tower, l->id, d.hostile_us);
                }
                ptw_report(&s_tower, l->id, st, d.score, d.ceiling, now);
                const int wi = ptw_find(&s_tower, l->id);
                if (wi >= 0) {
                    snprintf(s_watch_band[wi], sizeof s_watch_band[wi], "%s",
                             d.band[0] ? d.band : "listening");
                    subject_capture(wi, &d, st);
                }
                /* It wants the radio: evidence is arriving and only time on
                 * the channel can confirm it. */
                /* ...unless its hold was just cut: then it is resting, the
                 * ring is owed its turns, and its asking must not shut out
                 * another watch that is asking too. */
                if (d.hold && !wants_radio && !ptw_resting(&s_tower, l->id, now)) {
                    wants_radio = l;
                    wants_channel = d.subject_channel;
                }
            }
        }
    }

    /* The reading above is kept even while the ring is paused - a watch the
     * operator opened by hand still feeds the latch and the frame clock -
     * but a paused ring is not turned. */
    if (!s_tower_on) {
        if (wants_radio) {
            s_lead_waiting_us = now; /* asked, and nobody to answer */
        }
        return;
    }

    /* A background watch asked for the radio. Within the grab budget, it
     * gets it - with the channel its own verdict names, which is the
     * network's, not merely where the frames were heard. */
    if (wants_radio && ptw_grab(&s_tower, &s_grabs, wants_radio->id, now)) {
        if (wants_channel) {
            pharos_lens_hint_channel(wants_channel);
        }
        ESP_LOGW(TAG, "%s heard something under %s: it takes the radio (ch%u)",
                 wants_radio->id, live ? live->id : "nobody", (unsigned)wants_channel);
        s_tower_pending = wants_radio->id;
        return;
    }

    /* THE RADIO HEARD DISCONNECTS AND THE WATCH THAT JUDGES THEM IS NOT
     * LISTENING. Most of the default watches discard such frames, so a
     * flood that began during their turn used to wait for Watch's slice -
     * up to thirty seconds. The receive callback counts them whoever holds
     * the radio; a burst hands Watch the radio now, with the channel it was
     * heard on, and Watch camps there at once. Once per fifteen seconds, so
     * a flood that Watch has already judged quiet cannot bounce the ring.
     * With Watch switched off nothing is handed over and nothing is charged
     * to the budget (ptw_grab): the armed watches keep all of it. */
    {
        pharos_disconnect_tally_t t;
        pharos_radio_disconnects(&t);
        if (ptw_disconnect_trigger(t.recent, t.last_us, now, ptw_grab_last(&s_grabs)) &&
            (!live || strcmp(live->id, "wifi.watch") != 0) &&
            ptw_grab(&s_tower, &s_grabs, "wifi.watch", now)) {
            pharos_lens_hint_channel(t.channel);
            ESP_LOGW(TAG, "%u disconnects on ch%u: Watch takes the radio",
                     (unsigned)t.recent, (unsigned)t.channel);
            s_tower_pending = "wifi.watch";
            return;
        }
    }

    /* Whose turn it is, and whether that watch has to be started. Not only
     * when the turn changes hands: a ring of one never does, and a ring
     * resumed after a check was opened by hand has nobody on the radio -
     * see ptw_start_due. */
    bool changed = false;
    const int who = ptw_turn(&s_tower, now, hold, &changed);
    const char *start = ptw_start_due(&s_tower, who, changed, live ? live->id : NULL);
    if (start) {
        s_tower_pending = start;
    }
}

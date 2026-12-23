/* Pharos UI - ui_page_home.inc
 *
 * THE HOME PAGE: the keeper, the ring of dots and the one line that says
 * how things stand.
 *
 * Part of pharos_ui.c, which includes this file: the UI runtime is one
 * translation unit split by topic, so every helper here is static and
 * shares the state in ui_state.inc. See ui/README.md for the map. */

/* Which dot of the row the glass is on, or -1 when it is not on the row. */
static int pager_at(void)
{
    switch (s_view) {
    case VIEW_HOME:   return 0;
    case VIEW_LIVE:   return (s_stop > 0) ? s_stop : -1;
    case VIEW_BROWSE: return s_browse_tools ? (int)UI_MODE_TOOLS : -1;
    case VIEW_FAMILY: return (int)s_fam;
    default:          return -1;
    }
}

static void home_dots(struct pharos_hud_home *h, uint64_t now)
{
    /* ONLY THE ARMED WATCHES GET A DOT.
     *
     * A watch somebody switched off must not occupy a slot on the ring - the
     * spacing is computed from the count, so leaving gaps would spread twelve
     * dots over thirteen places and lie about what is being watched. The map
     * carries display position back to tower index, because a tap arrives as
     * the former and every other call here takes the latter. */
    s_home_map_n = 0;
    for (unsigned i = 0; i < s_tower.n && s_home_map_n < PHAROS_HUD_HOME_MAX; i++) {
        if (!s_tower.w[i].armed) {
            continue;
        }
        const unsigned d = s_home_map_n;
        s_home_map[d] = (uint8_t)i;
        h->label[d] = s_tower.w[i].name;
        /* MAPPED, NOT POURED. The ring's states run unknown, quiet, noted,
         * elevated, alarm (0..4) and the dot painter reads quiet, noted,
         * finding, alarm (0..3): poured straight in, a quiet watch drew
         * yellow, one that had never listened drew green, and an alarm drew
         * grey. The headline got this mapping long ago; the dots did not
         * (found in the 2026-12-01 interface review). 4 = not listened yet,
         * which the painter draws as the bare track. */
        {
            const ptw_state_t ws = s_tower.w[i].state;
            h->state[d] = (ws >= PTW_ALARM) ? 3u : (ws == PTW_ELEVATED) ? 2u
                       : (ws == PTW_NOTED) ? 1u : (ws == PTW_QUIET) ? 0u : 4u;
        }
        h->fade[d] = (uint8_t)ptw_freshness(&s_tower, i, now);
        h->score[d] = s_tower.w[i].score;
        s_home_map_n++;
    }
    h->n = s_home_map_n;
    h->active = -1;
    {
        const pharos_lens_t *live = pharos_lens_active();
        if (live && s_tower_on) {
            const int idx = ptw_find(&s_tower, live->id);
            for (unsigned d = 0; d < s_home_map_n; d++) {
                if ((int)s_home_map[d] == idx) {
                    h->active = (int)d;
                    break;
                }
            }
        }
    }
}

/* WHICH DOTS GET A NAME.
 *
 * The dial holds twelve labels, and fourteen watches
 * were being drawn anyway - the two that did not fit went through the
 * headline. Rather than shrink the text until nothing is readable, the
 * ring names what matters and leaves the rest as dots:
 *
 *   1. whichever watch holds the radio, so "what am I listening to" never
 *      needs a tap;
 *   2. anything with something to report, because a coloured dot tells you
 *      something is wrong and the name tells you what;
 *   3. whatever the side controls have selected, so stepping round the
 *      ring names each one as you reach it.
 *
 * In a quiet room that is one or two labels and the dial is clean. When
 * something happens, the relevant watches name themselves. */
static void home_names(struct pharos_hud_home *h)
{
    /* Sized by the names actually on the ring, not by the longest name in
     * the project. Assuming every watch is nine characters wide - which
     * only FOOTPRINT is - cost one label at eleven armed, and an unnamed
     * dot among named ones reads as a fault rather than a decision. */
    unsigned widest = 0;
    for (unsigned d = 0; d < s_home_map_n; d++) {
        const char *nm = s_tower.w[s_home_map[d]].name;
        unsigned k = 0;
        while (nm[k]) {
            k++;
        }
        if (k > widest) {
            widest = k;
        }
    }
    /* MEASURED AGAINST THE FONT IT WILL ACTUALLY BE DRAWN IN.
     *
     * This was `widest * 7.6 + 4`, a per-character width that belongs to
     * a 12 px face. The ring names are set at PS_TYPE_LABEL (16 px), and
     * a layout that believes its text is narrower than the renderer draws
     * it is precisely how SENTINEL once ended up written through the
     * middle of the face. PS_EM_W is the house estimate and deliberately
     * rounds UP: guessing narrow puts text through the edge of the glass,
     * guessing wide only costs a few pixels of capacity. */
    /* Clamped to what the ring actually draws - see PD_RING_NAME_MAX.
     * Sizing the layout for a longer string than the HUD will render
     * throws away capacity for text that never appears. */
    if (widest > PD_RING_NAME_MAX) {
        widest = PD_RING_NAME_MAX;
    }
    const int16_t lw = (int16_t)((widest ? widest : 7u) *
                                 (unsigned)PS_EM_W(PS_TYPE_PX[PS_TYPE_LABEL]) + 6u);
    /* Handed to the HUD so it sizes the ring against the same width this
     * capacity was computed from - see pharos_hud_home::label_w. */
    h->label_w = lw;
    /* WHICH POSITIONS, NOT JUST HOW MANY.
     *
     * This counted a budget and then spent it by priority, with no idea
     * which positions on the ring can actually carry a name. A
     * seven-letter label clears its dot at the top of the ring and cannot
     * at the sides, so a budget of seven was routinely spent on four
     * usable positions and three unusable ones - the renderer refused the
     * three, and those names simply did not appear. Asking the same
     * question the renderer asks, here, means the budget is only ever
     * spent where a name will really be drawn. */
    pd_ring_t ring;
    pd_ring_layout(s_home_map_n, lw, 14, 12, &ring);
    bool placeable[PHAROS_HUD_HOME_MAX];
    unsigned cap = 0;
    for (unsigned d = 0; d < s_home_map_n && d < PHAROS_HUD_HOME_MAX; d++) {
        placeable[d] = pd_ring_label_fits(&ring, d, s_home_map_n, lw, 14);
        if (placeable[d]) {
            cap++;
        }
    }
    unsigned used = 0;
    if (h->active >= 0 && (unsigned)h->active < s_home_map_n &&
        placeable[h->active] && used < cap) {
        h->label_on[h->active] = true;
        used++;
    }
    if (s_home_sel < s_home_map_n && !h->label_on[s_home_sel] &&
        placeable[s_home_sel] && used < cap) {
        h->label_on[s_home_sel] = true;
        used++;
    }
    /* Worst first, so if there are more findings than room the loudest
     * ones keep their names. */
    for (unsigned pass = PTW_ALARM; pass >= PTW_NOTED && used < cap; pass--) {
        for (unsigned d = 0; d < s_home_map_n && used < cap; d++) {
            if (!h->label_on[d] && placeable[d] &&
                (unsigned)s_tower.w[s_home_map[d]].state == pass) {
                h->label_on[d] = true;
                used++;
            }
        }
    }
    /* Anything still placeable gets a name too - the budget IS the set of
     * usable positions now, so leaving one empty wastes a place rather
     * than protecting anything. */
    for (unsigned d = 0; d < s_home_map_n && used < cap; d++) {
        if (!h->label_on[d] && placeable[d]) {
            h->label_on[d] = true;
            used++;
        }
    }
    /* If everything is quiet there is room to spare, so name as many as
     * will fit rather than leaving a dial of anonymous dots. */
    for (unsigned d = 0; d < s_home_map_n && used < cap; d++) {
        if (!h->label_on[d]) {
            h->label_on[d] = true;
            used++;
        }
    }
}

/* What the ring as a whole says, before the findings are asked. */
static void home_room(struct pharos_hud_home *h, const ptw_summary_t *sum)
{
    h->headline = sum->headline;
    /* A room that is quiet NOW but was attacked ten minutes ago must not read
     * as green. The latched state colours the face; the sub-line says when. */
    {
        /* Mapped, not poured: ptw_state_t runs 0..4 and the face's verdict
         * 0..3, so ELEVATED (3) was drawn as "act on this". */
        const ptw_state_t st = (sum->latched_state > sum->worst) ? sum->latched_state
                                                               : sum->worst;
        h->worst_state = (st >= PTW_ALARM) ? 3u : (st == PTW_ELEVATED) ? 2u
                      : (st == PTW_NOTED) ? 1u : 0u;
    }

    /* PAUSED IS NOT QUIET.
     *
     * With the rotation stopped the watches stop reporting, every dot goes
     * hollow, and the summary - which only counts watches that have reported
     * recently - correctly finds nothing to worry about and says "all quiet".
     * Which is true, and is the most dangerous sentence this screen could
     * show: the room is quiet because nobody is listening to it.
     *
     * The state of the device beats the state of the room. */
    if (!s_tower_on && s_tower.n) {
        h->headline = "NOT WATCHING";
        h->worst_state = 2u; /* amber: this is a thing to notice, not an alarm */
        h->worst_score = 0;
    }
    h->worst_score = (sum->worst_index >= 0) ? s_tower.w[sum->worst_index].score : 0;
}

/* THE SUB-LINE, WHICH NOW CARRIES THE HINT TOO.
 *
 * It read "SPECTRUM" on its own when something was elevated, which on the
 * glass looked like a stray fourteenth label rather than a statement about
 * the ring - there was already a SPECTRUM label out on the rim, so the
 * word appeared twice with nothing to distinguish them. It says what the
 * name MEANS now.
 *
 * And when there is nothing to report it carries the "tap the middle"
 * hint, which used to be a 225 px line of its own drawn straight through
 * the label ring. */
/* THE SUB-LINE TEACHES THE DIAL ITS OWN VOCABULARY.
 *
 * The names on the rim are evocative and opaque - KARMA and SQUALL tell a
 * person nothing about what they will see if they press one. Rather than
 * rename fourteen lenses into something duller, the centre says what the
 * watch currently holding the radio is FOR, in plain words. The rotation
 * then walks the operator through the whole vocabulary on its own, one
 * watch at a time, while it works.
 *
 * A finding outranks the lesson: when something is actually up, this line
 * names the watch that found it instead. */
static const char *home_ring_line(const ptw_summary_t *sum)
{
    static char sub[40];
    if (!s_fence_ok) {
        snprintf(sub, sizeof(sub), "FENCE UNVERIFIED");
    } else if (!s_tower_on) {
        snprintf(sub, sizeof(sub), "hold to start the %u watches", sum->armed);
    } else if (sum->worst_index >= 0 && sum->worst >= PTW_ELEVATED) {
        /* A DETECTOR'S NAME IS NOT AN ANSWER.
         *
         * This printed "worst: CENSUS", which tells the operator which part
         * of this device's machinery is unhappy - the one fact they have no
         * use for. The plain sentence lower down already names what was
         * actually found, and the beam already says which watch is live, so
         * the honest thing for this line to carry is neither. */
        snprintf(sub, sizeof(sub), "watching this place");
    } else if (sum->latched_index >= 0) {
        /* WHAT HAPPENED WHILE NOBODY WAS LOOKING.
         *
         * The age is not decoration - it is the difference between "there is
         * an attack" and "there was one", and somebody walking up to the
         * device has to be able to tell those apart at a glance. */
        const uint32_t a = sum->latched_age_s;
        if (a >= 3600u) {
            snprintf(sub, sizeof(sub), "%s %uh ago",
                     s_tower.w[sum->latched_index].name, (unsigned)(a / 3600u));
        } else if (a >= 60u) {
            snprintf(sub, sizeof(sub), "%s %um ago",
                     s_tower.w[sum->latched_index].name, (unsigned)(a / 60u));
        } else {
            snprintf(sub, sizeof(sub), "%s %us ago",
                     s_tower.w[sum->latched_index].name, (unsigned)a);
        }
    } else {
        /* THE SECOND LINE MUST NOT CHANGE EVERY FIVE SECONDS.
         *
         * It used to print the ACTIVE LENS' purpose, and the ring hands the
         * radio on every five seconds - so the line under the headline
         * cycled "deauth attacks", "hacking hardware", "what phones leak"
         * while nothing about the room had changed. Photographed twice in a
         * row it said two different things, which makes a screen feel
         * unstable and makes a reader distrust the line above it too.
         *
         * It is a property of the ROOM now, not of whichever detector
         * happens to be holding the radio this second. Which detector that
         * is, is already said by the beam - and said better, because the
         * beam says it without using words. */
        snprintf(sub, sizeof(sub), "watching this place");
    }
    return sub;
}

static void home_clock(struct pharos_hud_home *h, uint64_t now)
{
    /* The clock is uptime until something sets the time - a wall clock this
     * device has no way to know would be a made-up number on the largest text
     * on the screen. */
    /* The colon is U+2236, which the device's font draws as Inter's raised
     * colon: between digits it belongs at their middle, not on the baseline
     * (tools/fonts/build_fonts.py). */
    static char clk[16];
    const uint32_t up_s = (uint32_t)(now / 1000000ull);
    snprintf(clk, sizeof(clk), "%s%02u\xE2\x88\xB6%02u", quiet_now() ? "\xEF\x80\xA6 " /* LV_SYMBOL_MUTE */ : "",
             (unsigned)((up_s / 60u) % 100u), (unsigned)(up_s % 60u));
    h->clock = clk;
}

static void home_tally(struct pharos_hud_home *h)
{
    /* ---- WHAT IS ACTUALLY AROUND YOU, ON THE FRONT PAGE ----
     *
     * The Survey has been accumulating this since boot and it was only ever
     * readable from inside the Survey lens - four presses into a device
     * whose whole purpose is to answer "what is in this room". The counts
     * and the sentence come to the front now.
     *
     * Three counts, in plain things. "AT RISK" is open networks plus those
     * that would fall to a deauthentication flood: nobody holding this is
     * asking how many BSSIDs lack 802.11w, they are asking how many of
     * these could be knocked over. */
    /* ---- WHAT IS ACTUALLY HERE, BY NAME ----
     *
     * This used to count NETWORKS, DEVICES and AT RISK, which are
     * statistics about a room rather than an answer about it. Nobody picks
     * this device up to find out how many BSSIDs are in earshot. They want
     * to know whether there is a camera, whether something is following
     * them, and whether anybody is attacking the air - and they want it
     * named: an Axon body camera, not "a device at -62 dBm".
     *
     * Three counters, because three fit across the circle at a size worth
     * reading, and these three because they are the ones somebody acts on.
     * A zero is drawn dim rather than hidden: it is the device saying it
     * looked, which is information, and it teaches what the thing can find. */
    /* AN ATTACK IS A THING HAPPENING, AND THE TOWER ALREADY KNOWS.
     *
     * Noted here rather than from inside each watch, because the latch is
     * what makes it worth saying: a watch that fired once is an event, and
     * the tower is the only thing that remembers events across the rotation.
     * No address - an attack is not a radio - so the book deduplicates it on
     * the name, and the name is the watch's own plain words. */
    /* Every watch with a latch, noted ONCE per episode and dated by the
     * latch itself. Noting only one latch, on every paint, hid a second
     * finding behind the first and kept the book's "now" fresh for hours
     * after a two-minute burst. */
    /* (The latch is noted into the book by attack_latch_tick(), on every
     * loop whatever the view - it lived here once, and an alert could not
     * fire while somebody was looking at any other screen.) */

    /* Every category this device can name, including the ones at zero. The
     * order runs most-urgent first along each row. */
    static const pcat_cat_t k_order[6] = {
        PCAT_CAMERA, PCAT_TRACKER, PCAT_ATTACK,
        PCAT_DRONE, PCAT_TOOL, PCAT_LEAK,
    };
    for (unsigned i = 0; i < 6; i++) {
        h->tally[i].label = pcat_cat_label(k_order[i]);
        h->tally[i].count = (uint16_t)psg_count(&s_sight, k_order[i], PH_FILTER_DEFAULT);
    }
    h->n_tally = 6;
}

/* What the headline found out on the way, for the lines under it. */
typedef struct {
    bool attack_stopped;   /* it happened and has gone quiet...       */
    unsigned attack_quiet; /* ...this many seconds ago                */
    bool first_look;       /* not every check has had its first turn  */
    unsigned first_done, first_total;
    pair_ears_t ears;      /* is the Wi-Fi receiver hearing at all    */
    uint32_t unheard_ms;   /* ...and for how long it has not          */
} home_note_t;

/* THE SENTENCE NAMES THE THING.
 *
 * The sightings book picks whichever sighting a person would care about
 * most and writes it the way they would say it. When it has nothing to
 * name, the Survey's own plain line is the next best true thing - and
 * when that has nothing either, say so, because a blank row reads as a
 * component that failed rather than as a quiet room. */
/* THE HEADLINE AND THE COUNTERS MUST NOT DISAGREE.
 *
 * The headline came from the watchtower, which says "worth a look" when
 * enough watches have reported SOMETHING - a neighbour's weak Wi-Fi, a
 * busy channel. The counters below it come from the sightings book,
 * which counts named things. So the glass could read "worth a look"
 * over six zeros, and a reader has no way to resolve that except to
 * stop trusting one of the two.
 *
 * The front page is about the ROOM, so the room wins. Anything the book
 * has found names the headline; where it has found nothing, a tower
 * that is merely interested is not a finding and the honest word is
 * quiet. A tower that has LATCHED something, or that is not watching at
 * all, still overrides both - those are facts about the device, and a
 * fact about the device beats a fact about the room. */
static home_note_t home_verdict(struct pharos_hud_home *h, const ptw_summary_t *sum,
                                uint64_t now)
{
    home_note_t note = { 0 };
    const psg_item_t *worst = psg_worst(&s_sight, PH_FILTER_DEFAULT);
    if (worst) {
        switch ((pcat_cat_t)worst->cat) {
        case PCAT_ATTACK: {
            /* STOPPED IS A STATE OF ITS OWN. The latch says it happened;
             * the watch's last hostile frame says whether it still is.
             * A red ACT ON THIS over a room that went quiet a minute ago
             * was the complaint: the word now falls to STOPPED on its
             * own, in orange, and the middle press clears it. */
            const int awi = attack_watch_of((int)(worst - s_sight.it));
            note.attack_quiet = attack_quiet_s(awi, now);
            note.attack_stopped = awi >= 0 && s_tower.w[awi].hostile_us &&
                             !attack_live(awi, now) &&
                             note.attack_quiet >= (unsigned)(ATTACK_QUIET_US / 1000000ull) &&
                             sum->alarms == 0;
            /* A check with no frame clock (a jammed band, a tone, a changed
             * site) could never read as over. It can now, once its reading
             * has stayed down for two minutes: ptw_standing_over(). */
            if (awi >= 0 && sum->alarms == 0 &&
                ptw_standing_over(&s_tower, (unsigned)awi, now)) {
                note.attack_stopped = true;
            }
            if (note.attack_stopped) {
                /* "ATTACK OVER": eleven letters, the same width as ACT
                 * ON THIS; STOPPED ran into the ring's dots. */
                h->headline = "ATTACK OVER";
                h->worst_state = 2u;
                static uint64_t s_over_logged_us;
                const uint64_t over_key = s_tower.w[awi].hostile_us
                                              ? s_tower.w[awi].hostile_us
                                              : s_tower.w[awi].calm_us;
                if (s_over_logged_us != over_key) {
                    s_over_logged_us = over_key;
                    ESP_LOGI(TAG, "attack over: %s, quiet for %u s", worst->name,
                             note.attack_quiet);
                }
            } else if (worst->conf >= PH_CONF_HIGH) {
                h->headline = "ACT ON THIS";
                if (h->worst_state < 3u) {
                    h->worst_state = 3u;
                }
            } else {
                /* A possible attack: orange, not red, and its own word.
                 * WORTH A LOOK was doing duty for both yellow and
                 * orange; one ladder now - all quiet, worth a look,
                 * take care, act on this. */
                h->headline = "TAKE CARE";
                if (h->worst_state < 2u) {
                    h->worst_state = 2u;
                }
            }
            break;
        }
        default:
            h->headline = "WORTH A LOOK";
            if (h->worst_state < 1u) {
                h->worst_state = 1u;
            }
            break;
        }
    } else if (sum->latched_index < 0 && sum->worst < PTW_ELEVATED) {
        /* ALL QUIET HAS TO BE EARNED. A second after power-on nothing
         * had listened to anything and the glass already said so; a
         * check switched on later has not looked either. Until every
         * armed check has had a turn the word is LISTENING, with how
         * far the first look has got. */
        for (unsigned i = 0; i < s_tower.n; i++) {
            if (!s_tower.w[i].armed) {
                continue;
            }
            note.first_total++;
            if (s_tower.w[i].state != PTW_UNKNOWN) {
                note.first_done++;
            }
        }
        if (s_tower_on && note.first_done < note.first_total) {
            h->headline = "LISTENING";
            note.first_look = true;
        } else {
            h->headline = "ALL QUIET";
        }
        h->worst_state = 0u;
    }
    /* ...and NOT WATCHING still beats everything, because a quiet room
     * that nobody is listening to is the most dangerous sentence this
     * screen can show. */
    if (!s_tower_on && s_tower.n) {
        h->headline = "NOT WATCHING";
        h->worst_state = 2u;
    } else if (s_tower.n) {
        /* WATCHING, AND IS THE RECEIVER HEARING?
         *
         * Every dot on the ring stays fresh whether or not one frame came
         * in: the listening checks are judged four times a second on
         * whatever they were handed, and nothing handed is a quiet room to
         * them. So a receiver that would not start, or that started and
         * stopped delivering, read ALL QUIET here, with green dots.
         *
         * OFF is a fact about the device and beats the room, exactly as NOT
         * WATCHING does. SILENT is weaker - an empty place looks the same -
         * so it only takes the place of the two words that claim the room
         * was heard, and leaves anything found (Bluetooth still works) where
         * it is. */
        note.ears = ears_now(&note.unheard_ms);
        if (note.ears == PAIR_EARS_OFF) {
            h->headline = "NOT LISTENING";
            h->worst_state = 2u;
        } else if (note.ears == PAIR_EARS_SILENT &&
                   (strcmp(h->headline, "ALL QUIET") == 0 ||
                    strcmp(h->headline, "LISTENING") == 0)) {
            h->headline = "NOTHING HEARD";
            h->worst_state = 1u;
            note.first_look = false;
        }
    }

    /* THE COLOUR FOLLOWS THE WORD.
     *
     * A watch outside the attack table can latch ALARM - and rightly does
     * not make an ATTACK sighting (see "A WATCH THAT IS NOT IN THAT TABLE IS
     * NOT AN ATTACK" above) - but its 3 stayed in worst_state, so the glass
     * read "WORTH A LOOK" in red over an alarmed keeper (photographed
     * 2026-11-30). The headline is the sentence somebody reads; the colour,
     * the aura, the beam and the keeper may not say more than it does. */
    if ((strcmp(h->headline, "WORTH A LOOK") == 0 ||
         strcmp(h->headline, "TAKE CARE") == 0 ||
         strcmp(h->headline, "ATTACK OVER") == 0) && h->worst_state > 2u) {
        h->worst_state = 2u;
    }
    return note;
}

/* THE KEEPER'S FACE, DERIVED FROM THE VERDICT JUST SETTLED ABOVE.
 *
 * Last, after every override, so it reads the same worst_state the
 * headline, aura and beam are drawn from - not an earlier draft of it. The
 * face cannot be calmer than the word under it; see ph_mood_of(). */
static void home_face(struct pharos_hud_home *h, uint64_t now)
{
    /* A receiver that is off is the lamp out, whatever the ring is doing. */
    const bool watching = !(!s_tower_on && s_tower.n) &&
                          strcmp(h->headline, "NOT LISTENING") != 0;
    const uint32_t up_ms = (uint32_t)(now / 1000ull);
    /* RELIEF. When the verdict drops from a real finding back to quiet,
     * the keeper celebrates for a few seconds - the device noticing the
     * all-clear is worth a face of its own. */
    static uint8_t s_last_verdict;
    static uint32_t s_relief_until;
    if (h->worst_state == 0u && s_last_verdict >= 2u) {
        s_relief_until = up_ms + PH_MOOD_RELIEF_MS;
    }
    s_last_verdict = h->worst_state;
    ph_mood_t base = ph_mood_of(watching, s_fence_ok, h->worst_state, up_ms);
    if (base == PH_MOOD_CALM && up_ms < s_relief_until) {
        base = PH_MOOD_CHEER_A;
    } else if (base == PH_MOOD_CALM && now < s_hello_until_us) {
        base = PH_MOOD_HAPPY;
    }
    h->mood = (uint8_t)base;
}

/* The line that names the thing. */
static void home_sentence(struct pharos_hud_home *h, const ptw_summary_t *sum,
                          uint64_t now, const home_note_t *note)
{
    static char plain[64];
    if (!psg_headline(&s_sight, PH_FILTER_DEFAULT, now, plain, sizeof(plain))) {
        psv_report_t sv;
        psv_summarise(&s_survey, now, &sv);
        if (!psv_line(&sv, 0, plain, sizeof(plain))) {
            snprintf(plain, sizeof(plain), "nothing found yet");
        }
    }
    if (sum->latched_index >= 0 && !psg_worst(&s_sight, PH_FILTER_DEFAULT)) {
        const ptw_watch_t *lw = &s_tower.w[sum->latched_index];
        const ph_check_t *ck = ph_check_of(lw->id);
        char ago[16];
        dur_str(sum->latched_age_s, ago, sizeof ago);
        snprintf(plain, sizeof(plain), "%s, %s ago", ck ? ck->title : lw->name, ago);
    }
    if (note->first_look) {
        snprintf(plain, sizeof(plain), "first look: %u of %u done", note->first_done, note->first_total);
    }
    if (note->attack_stopped) {
        const psg_item_t *w0 = psg_worst(&s_sight, PH_FILTER_DEFAULT);
        if (w0) {
            char q[16];
            dur_str(note->attack_quiet, q, sizeof q);
            /* 35 characters at the smallest step: the name gives way to the
             * duration, which is the new fact on the line. */
            const int room = 35 - 8 - (int)strlen(q);
            snprintf(plain, sizeof(plain), "%.*s, quiet %s", room > 8 ? room : 8, w0->name, q);
        }
    }
    if (strcmp(h->headline, "NOT LISTENING") == 0) {
        snprintf(plain, sizeof(plain), "the Wi-Fi receiver is off");
    } else if (strcmp(h->headline, "NOTHING HEARD") == 0) {
        char q[16];
        dur_str(note->unheard_ms / 1000u, q, sizeof q);
        snprintf(plain, sizeof(plain), "no Wi-Fi in %s of listening", q);
    }
    h->plain = plain;
}

/* THE KEEPER'S SECOND LINE: WHAT TO DO.
 *
 * The front page named the thing and stopped, which leaves somebody
 * holding a device that has just said "an evil twin" with no idea
 * whether to run. The device's own state still comes first - a fence it
 * cannot vouch for, or a ring that is paused - then the room. */
static void home_todo(struct pharos_hud_home *h, const ptw_summary_t *sum,
                      uint64_t now, const home_note_t *note)
{
    const psg_item_t *worst = psg_worst(&s_sight, PH_FILTER_DEFAULT);
    static char say2[40];
    s_home_clears = false;
    if (!s_fence_ok) {
        snprintf(say2, sizeof(say2), "receive-only not proven");
    } else if (!s_tower_on && s_tower.n) {
        snprintf(say2, sizeof(say2), "tap me to start watching");
    } else if (strcmp(h->headline, "NOT LISTENING") == 0) {
        snprintf(say2, sizeof(say2), "nothing here is a reading");
    } else if (strcmp(h->headline, "NOTHING HEARD") == 0) {
        snprintf(say2, sizeof(say2), "empty air, or my radio");
    } else if (worst && (worst - s_sight.it) < (int)PSG_MAX &&
               s_item_drill[worst - s_sight.it]) {
        snprintf(say2, sizeof(say2), "this is a drill" UI_DOT "all is well");
    } else if (note->first_look) {
        snprintf(say2, sizeof(say2), "give me a minute");
    } else if (note->attack_stopped) {
        snprintf(say2, sizeof(say2), "tap me to clear it");
        s_home_clears = true;
    } else if (sum->latched_index >= 0 && (!worst || worst->cat != PCAT_ATTACK) &&
               !tower_still_hot(now)) {
        /* A check that raised its voice and has gone quiet, with no
         * attack to open: which one and when is the line above. */
        snprintf(say2, sizeof(say2), "tap me to clear it");
        s_home_clears = true;
    } else if (worst) {
        snprintf(say2, sizeof(say2), "%s", ph_todo_for_find(worst->cat, worst->name));
    } else if (sum->latched_index >= 0) {
        snprintf(say2, sizeof(say2), "%s", home_ring_line(sum));
    } else if (s_sight.n) {
        snprintf(say2, sizeof(say2), "tap me for more");
    } else {
        snprintf(say2, sizeof(say2), "nothing found nearby");
    }
    h->sub = say2;
}

/* One quiet line of what was found - only what was found. */
static void home_counts(struct pharos_hud_home *h)
{
    static char counts[64];
    counts[0] = '\0';
    static const pcat_cat_t k_order[6] = {
        PCAT_ATTACK, PCAT_TRACKER, PCAT_CAMERA,
        PCAT_DRONE, PCAT_TOOL, PCAT_LEAK,
    };
    unsigned shown = 0;
    for (unsigned i = 0; i < 6 && shown < 3u; i++) {
        const unsigned c = psg_count(&s_sight, k_order[i], PH_FILTER_DEFAULT);
        if (!c) {
            continue;
        }
        char one[20];
        ph_cat_count(k_order[i], c, one, sizeof(one));
        const size_t at = strlen(counts);
        snprintf(counts + at, sizeof(counts) - at, "%s%s",
                 shown ? ", " : "", one);
        shown++;
    }
    h->counts = counts;
}

static void paint_home(void)
{
    /* Sixty, not thirty. The LVGL task holds this while it composites, and a
     * full ring repaint under radio load takes longer than 30 ms - so the
     * paint that wanted the lock gave up, the vendor adapter logged an error,
     * and the face dropped the frame. Waiting a little longer costs this loop
     * nothing it was doing anything else with, and the miss counter below
     * still reports it if the wait was not enough. */
    if (!pharos_bsp_display_lock(60)) {
        s_paint_misses++;
        return;
    }
    s_paints++;
    pharos_hud_create();
    theme_sync();
    batt_apply();

    const uint64_t now = (uint64_t)esp_timer_get_time();
    ptw_summary_t sum;
    ptw_summarise(&s_tower, now, &sum);

    struct pharos_hud_home h;
    memset(&h, 0, sizeof(h));
    home_dots(&h, now);
    home_names(&h);
    home_room(&h, &sum);
    home_clock(&h, now);
    home_tally(&h);
    /* The findings speak over the ring, and the keeper's face is taken from
     * what the two of them settled on. */
    const home_note_t note = home_verdict(&h, &sum, now);
    home_face(&h, now);
    home_sentence(&h, &sum, now, &note);
    home_todo(&h, &sum, now, &note);
    home_counts(&h);

    pharos_hud_home(&h);
    pharos_bsp_display_unlock();
}

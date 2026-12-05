/* Pharos UI - ui_state.inc
 *
 * THE STATE: every variable, type and constant the UI runtime shares, each
 * with the note that explains why it exists.
 *
 * Part of pharos_ui.c, which includes this file: the UI runtime is one
 * translation unit split by topic, so every helper here is static and
 * shares the state in ui_state.inc. See ui/README.md for the map. */

/* THE SEPARATOR BETWEEN TWO PHRASES ON ONE LINE: a middle dot, spaced.
 *
 * It was " - ", which is what a typewriter has. For lines this layer
 * composes itself; a line that is only a literal (a hint) is set by the HUD
 * (ps_typeset), and a name is never touched by either. Two bytes of UTF-8,
 * one glyph - no wider than the hyphen it replaces. */
#define UI_DOT " \xC2\xB7 "

void pharos_ui_request_stop(void) { s_req_stop = true; }

/* Defined with the pump, which is where the guard is taken. */
static bool lens_switch(const char *id);
static void lens_halt(void);
static uint32_t s_aegis_accum_ms;

/* ---- navigation ------------------------------------------------------
 *
 * THE RULE, learned the hard way: the touch callback runs on LVGL's task,
 * holding LVGL's lock and using LVGL's stack. Activating a lens tears down and
 * restarts the Wi-Fi driver, which needs far more stack than that task has -
 * and re-enters the display lock. Doing it there overflowed the stack and
 * rebooted the board on every lens change; that shipped in v1.8.0.
 *
 * So the callback records an intent and returns. The UI task, which owns the
 * lens lifecycle already, performs it on the next tick. */
typedef enum { VIEW_HOME = 0, VIEW_BROWSE, VIEW_LIVE, VIEW_ADVICE, VIEW_DETAIL,
               VIEW_OPENED, VIEW_GUIDE,
               VIEW_STORY,  /* WHAT I FOUND: every sighting, newest first   */
               VIEW_ITEM,   /* one of them, explained on the card          */
               VIEW_ALERT,  /* a new attack or tracker, pushed to the front */
               VIEW_TECH,   /* one find's technical details, as rows      */
               VIEW_QUICK,  /* the pull-down: brightness, sound, saver, keeper */
               VIEW_AWAY,   /* woke from dark: what happened meanwhile      */
               VIEW_FAMILY, /* a place on the ring: its watches, as rows    */
} view_t;

static const pharos_lens_t *s_order[PHAROS_MAX_LENSES];
static unsigned s_order_n;

/* ---- the watchtower -------------------------------------------------
 *
 * "I should not have to be inside the right lens at the moment it happens."
 * There is one 2.4 GHz receiver, so the watches take turns; see
 * pharos_tower.h for why that is the honest reading of the request and what
 * the ring has to show for it not to become a comfortable lie.
 *
 * s_tower_on is the mode, not a view: the rotation keeps running while the
 * operator is reading a detail page, and stops the moment they pick a lens by
 * hand - somebody who chose a watch did not ask to be moved off it. */
/* THE SESSION SURVEY.
 *
 * Lives here for the same reason the Aegis latch does: the UI loop is the one
 * thing that runs continuously and always knows which lens is active, so it is
 * the only place a picture can accumulate ACROSS the rotation. A lens cannot
 * hold this - it is unmounted every few seconds. */
static psv_t s_survey;

/* THE SIGHTINGS BOOK. One place that knows what is actually here, by name.
 *
 * Fed from the hooks the lenses already call, so not one lens had to change:
 * every detector that reports an address to the Survey now also offers it to
 * the catalogue, and anything the catalogue recognises gets written down by
 * name. The front page reads this instead of counting networks. */
static psg_t s_sight;

/* ---- motion ----------------------------------------------------------
 *
 * Sampled here rather than in a lens because it must run whatever lens the
 * rotation is on: Vigil needs to know whether the person walked somewhere
 * during the forty seconds it was NOT holding the radio, and a lens that is
 * unmounted cannot measure that. */
static pm_engine_t s_motion;

static ptw_state_st s_tower;
static bool s_tower_on;
/* The operator paused the ring from its own labelled row: that choice stands
 * until they undo it, unlike a check merely left open (see the idle block). */
static bool s_ring_paused_by_hand;
static const char *s_tower_pending; /* lens the rotation wants next */
static unsigned s_home_sel;         /* which dot the side zones point at */
static int s_home_tap = -1;         /* a dot touched on the glass, or -1 */

/* ---- THE FIVE PLACES, IN A ROW ---------------------------------------
 *
 * The device used to be a tree: home, a menu of five with a START button
 * (two of them, on one card), a lens face, a strip, an advice page, a page of
 * numbers - and the way back was a press-and-hold nothing on the glass
 * mentioned. Somebody holding it had to remember where they were.
 *
 * It is a row now, like the home screens of a phone. THE ROOM, WATCH,
 * FOLLOW, FIND and the drawer of every detector sit side by side; a swipe or
 * a tap on either edge moves one place along and the lens for that place
 * starts on arrival. The dots at the bottom say which place this is. Holding
 * anywhere still comes home. Nothing was removed - the same five choices
 * k_modes[] has always listed, without the menu in front of them.
 *
 * s_stop is where in that row the glass is, or -1 when it is somewhere else
 * (a detector opened from a ring dot, a page of rows, WHAT I FOUND). */
static int s_stop;

/* WHAT I FOUND, and the card. */
static unsigned s_story_page;
static int s_item = -1;               /* index into s_sight.it, or -1     */
static view_t s_card_back = VIEW_HOME; /* where leaving the card returns  */
static unsigned s_who_page; /* WHO AND WHAT: a finding's facts, or a check's */

/* ---- THE SCREEN SAVER AND QUIET MODE ---------------------------------
 *
 * A handheld's battery is its screen. Untouched for a minute the panel dims;
 * for five, it goes dark - and the device keeps listening the whole time. A
 * touch, the button, or an alert wakes it, and the touch that wakes it does
 * nothing else: nobody should open a detector by reaching for a dark screen.
 *
 * Quiet mode silences the chime for an hour - a meeting, a night - while
 * every finding is still recorded and shown; home says it is muted. */
#define SAVER_DIM_US   (60ull * 1000000ull)
/* A check left open by hand goes back on guard after this long untouched. */
#define CHECK_IDLE_US  (120ull * 1000000ull)
#define SAVER_OFF_US   (300ull * 1000000ull)
#define QUIET_US       (3600ull * 1000000ull)
static view_t s_view;   /* tentative: defined, with its initial value, below */
static uint64_t s_last_input_us;
static uint8_t s_screen;          /* 0 on, 1 dim, 2 dark */
static uint64_t s_dark_since_us;  /* when it went dark, for "while you were away" */
static uint64_t s_quiet_until_us;
static view_t s_quick_back = VIEW_HOME;

/* WHILE YOU WERE AWAY. Waking from dark with something new in the book
 * opens a card that says what, before anything else. */
static uint64_t s_away_from_us;
/* THE HELLO. Waking the screen gets a greeting - the keeper's happy,
 * sparkling face for a moment - only in a quiet room (the mood rule still
 * decides, and HAPPY is level 0). */
static uint64_t s_hello_until_us;
static view_t s_away_back = VIEW_HOME;
static unsigned away_count(uint64_t since);
struct pharos_lens_display;
static unsigned check_facts(const pharos_lens_t *l,
                            const struct pharos_lens_display *d, bool have,
                            uint64_t now);

/* WHO SAW IT. The sightings book records what and when; the technical page
 * also needs which detector, and every psg_note() below runs while one
 * particular lens holds the radio - so the UI notes it beside the book,
 * index for index (the book never reorders or evicts). */
static const char *s_item_src[PSG_MAX];

/* ---- THE DRILL: THE DEVICE TESTS ITSELF -------------------------------
 *
 * Nobody can check that a smoke alarm works by waiting for a fire, and the
 * owner of this device cannot check it by attacking their own network for
 * every kind of attack it claims to catch. So it can play one to itself:
 * the training generator's frames (pharos_range.c - the same traffic the
 * engines are host-tested against) are fed into the SAME path a received
 * frame takes - the fan-out, every listening engine, the ring, the hand-over,
 * the alert, the sound, the card, the all-clear - in real time, stamped with
 * the real clock. Nothing is transmitted; no radio call is made at all.
 *
 * IT MUST NEVER BE MISTAKEN FOR THE ROOM. That happened once with the
 * training lenses and is the worst failure this project can have. So every
 * finding noted while a drill runs is marked, and the card, the home face
 * and the log all say DRILL for as long as it exists.
 *
 * One producer (the UI task, in drill_tick), one consumer (the pump). */
#define DRILL_RING 256u
EXT_RAM_BSS_ATTR static pharos_event_t s_drill_slots[DRILL_RING];
static pharos_bus_t s_drill_bus;
static bool s_drill_ready;
static bool s_drill_on;            /* frames are still being fed          */
static uint64_t s_drill_end_us;    /* when the last frame was fed         */
static pr_range_t s_drill;
static pharos_event_t s_drill_next;
static bool s_drill_have;
static uint64_t s_drill_t0_us, s_drill_v0_us;
static uint32_t s_drill_fed;
static uint32_t s_drill_unheard; /* Bluetooth sent while no scan was open */
static bool s_item_drill[PSG_MAX]; /* this finding came from a drill      */
static uint64_t s_drill_clear_us;  /* a stop asked for: clear at this time */
static uint64_t s_drill_carry_us;  /* an earlier drill's clear, put off by a new one */
static void drill_clear_now(void);

bool pharos_ui_drill_running(void) { return s_drill_on; }

/* WHAT EACH WATCH SAID WAS UNDER ATTACK, captured the tick its reading
 * crossed ELEVATED so the latch note that follows can name it. */
static struct {
    bool known;
    uint32_t gen;        /* bumps when the victim changes            */
    char ssid[33];
    uint8_t addr[6];
    uint8_t channel;
} s_watch_subject[PTW_MAX_WATCHES];

/* ...and who it said was doing it, and at whom, kept after the verdict has
 * aged out so the finding's own page can still say. In PSRAM: internal RAM
 * is the scarce one and these are read a few times a minute. */
static struct watch_who {
    char actor[56];
    char target[56];
} *s_watch_who;

/* An attack is live while its watch heard a hostile frame this recently;
 * past it the glass says STOPPED rather than waiting for the score's window
 * to drain. */
#define ATTACK_LIVE_US  15000000ull
#define ATTACK_QUIET_US 15000000ull

#define STORY_MAX (PSG_MAX + PTW_MAX_WATCHES)
static void sight_note(pcat_cat_t cat, ph_conf_t conf, const char *name,
                       const uint8_t addr[6], uint64_t now, const char *src);

/* THE ALERT.
 *
 * A detector that can name an evil twin and then waits for somebody to walk
 * over to it is half a detector. When the sightings book gains an ATTACK or
 * a TRACKER newer than the last one announced, the glass switches to the
 * card - keeper alarmed, the thing named, what to do - and the speaker
 * sounds. Only those two kinds: they are the ones that are about something
 * being DONE, to the air or to the person holding this. A camera on a wall
 * is worth a line on the front page, not an interruption. */
static uint64_t s_alert_mark_us;      /* announced everything up to here  */
static uint64_t s_alert_at_us;        /* when the card went up            */
static int alert_candidate(void);
static void dur_str(unsigned s, char *b, size_t cap);
#define PHAROS_ALERT_SHOW_US (45ull * 1000000ull)
/* Display position -> tower index. The ring carries only ARMED watches, so the
 * two are not the same once anything has been switched off. */
static uint8_t s_home_map[PHAROS_HUD_HOME_MAX];
static unsigned s_home_map_n;
static uint32_t s_paints, s_paint_misses;

static unsigned s_cursor;

/* ---- THE FIVE CHOICES ------------------------------------------------
 *
 * The browse list used to be twenty-one lenses, one at a time, and that was
 * the single biggest thing making this device feel like work. Twenty-one is
 * not a menu, it is an inventory - and the operator had to know what KARMA,
 * SQUALL and MIRAGE meant before they could decide whether to press one.
 *
 * So the list is five things now, in the words of the question somebody is
 * actually asking:
 *
 *     THE ROOM     what is around me            -> the watchtower
 *     WATCH        is anyone attacking          -> wifi.watch
 *     FOLLOW       is anything following me     -> ble.vigil
 *     FIND         walk me to it                -> wifi.locate
 *     TOOLS        ...and everything else       -> the old list
 *
 * NOTHING IS REMOVED. Every one of the twenty-one lenses is still
 * registered, still in the rotation or one tap inside TOOLS, and still
 * detecting while the ring turns. What went away is the requirement to pick
 * one before the device will tell you anything. A detector you have to
 * configure before it works is a detector most people will carry switched
 * off.
 *
 * TOOLS is deliberately last and deliberately plain. Somebody who wants to
 * camp Harvest on channel 6 knows what they are doing and does not need the
 * front of the device arranged around them. */
/* FOUR QUESTIONS, NOT TWENTY-ONE DETECTORS.
 *
 * A place on the ring is a question a person asks, and the detectors are the
 * evidence under it. A place with `members` is a FAMILY: its page shows the
 * worst of its watches' readings as the answer and one row per watch; a row
 * opens that watch. A place with one `lens` opens it directly. The members
 * are the watchtower's own readings, so the radio still serves one detector
 * at a time and a watch that is not running says so rather than pretending. */
typedef struct {
    const char *title;
    const char *says;   /* the question, in a person's words   */
    const char *lens;   /* a single detector, opened directly  */
    const char *const *members; /* a family, NULL-terminated   */
} ui_mode_t;

static const char *const k_fam_attacked[] = {
    "wifi.watch", "wifi.twin", "wifi.karma", "wifi.mirage", "wifi.harvest",
    "wifi.squall", NULL };
static const char *const k_fam_followed[] = {
    "ble.vigil", "rf.rival", "mic.whisper", NULL };
static const char *const k_fam_place[] = {
    "wifi.census", "wifi.sentinel", "wifi.ward", "net.roster", "wifi.probe",
    "wifi.spectrum", "sys.survey", NULL };
static const char *const k_fam_more[] = {
    "sys.audit", "sys.ring", "train.footprint", "sys.aegis", NULL };

static const ui_mode_t k_modes[] = {
    { "THE ROOM",   "what is around me",          NULL,          NULL },
    { "ATTACKED?",  "is anyone attacking",        NULL,          k_fam_attacked },
    { "FOLLOWED?",  "is anything following me",   NULL,          k_fam_followed },
    { "THIS PLACE", "what is here, is it safe",   NULL,          k_fam_place },
    { "FIND IT",    "walk me to it",              "wifi.locate", NULL },
    { "MORE",       "settings, drills, session",  NULL,          k_fam_more },
};
#define UI_MODE_N ((unsigned)(sizeof(k_modes) / sizeof(k_modes[0])))
#define UI_MODE_TOOLS (UI_MODE_N - 1u)

static unsigned s_mode_cursor;
/* THE FAMILY PAGE. Which place, which page of its rows, when it was last
 * painted (it repaints by itself: the readings on it move), and the last
 * band word every watch reported - the tower keeps states, not words. */
static unsigned s_fam;
static unsigned s_fam_page;
static uint64_t s_fam_paint_us;
static char s_watch_band[PTW_MAX_WATCHES][24];
/* false: the five choices. true: the old one-lens-at-a-time list, reached
 * through TOOLS and left with the back gesture. */
static bool s_browse_tools;
/* HOW LONG A PAINT WILL WAIT FOR THE DISPLAY.
 *
 * 30 ms was tuned against a steady face, where the lock is almost always
 * free. It is too tight across a PAGE CHANGE: that invalidates the whole
 * 466x466 surface, and the arriving page's headline fades in on top of it, so
 * LVGL's timer task legitimately holds the lock for longer than one paint
 * period. The paint then failed - and a failed acquire is not silent, it logs
 * "Failed to acquire LVGL lock", so a transition that was working correctly
 * printed errors and counted dropped frames while doing so.
 *
 * Waiting is free here. The paint runs every 100 ms, so a 70 ms ceiling still
 * cannot make it late, and a wait that succeeds beats a miss that has to be
 * explained. */
#define PHAROS_PAINT_LOCK_MS 70

static view_t s_view = VIEW_HOME;
static unsigned s_detail_page;
/* Which row the centre tap would open, as an absolute index across the whole
 * list. The page shown follows it, so moving the cursor off the bottom turns
 * the page rather than making the operator do both. */
static unsigned s_detail_cursor;
static unsigned s_opened_row;
/* A row touched on the glass, 0..ROWS-1 within the page shown, or -1. Filed
 * from LVGL's task and acted on by the UI task, same as s_nav_pending: doing
 * the work in the callback runs it on LVGL's stack and reboots the board. */
static int s_row_pending = -1;
static volatile int s_nav_pending = -1; /* pharos_nav_t, or -1 for none */

/* A TOUCH DOES NOT WAIT FOR THE NEXT TICK.
 *
 * A touch is filed from LVGL's task and acted on by this one, which looked
 * at what had been filed twenty times a second and painted ten times a
 * second. So a finger changed nothing for up to 50 ms, and then nothing on
 * the glass for up to another 100: as much as 150 ms before a page change
 * had even begun, on top of the time it takes to draw. Whoever files a
 * touch now wakes this task, and a pass that acted on one paints at once.
 * The tick and the repaint rate are what they were for everything that is
 * not a touch, so the detectors' share of the processor is the same. */
static TaskHandle_t s_ui_task;
/* When the touch now waiting was filed, for the one figure worth keeping
 * about all this: how long a finger waits before the glass is told. */
static volatile uint64_t s_touch_us;
static void ui_wake(void)
{
    if (!s_touch_us) {
        s_touch_us = (uint64_t)esp_timer_get_time();
    }
#ifndef PHAROS_UI_TOUCH_WAITS   /* defined only to measure the old wait */
    if (s_ui_task) {
        xTaskNotifyGive(s_ui_task);
    }
#endif
}

static bool lens_launchable(const pharos_lens_t *l);
static void theme_sync(void);
static bool lens_switch(const char *id);

/* Last charge reading, applied by whichever paint holds the lock next. */
static pwr_battery_t s_batt;
static bool s_batt_ok;

/* ---- how much of the battery reaches the glass ---------------------- */

static pharos_batt_mode_t s_batt_mode = PHAROS_BATT_AUTO;

pharos_batt_mode_t pharos_ui_batt_mode(void) { return s_batt_mode; }

/* Paint the browse card for wherever the cursor is. */
/* Set when a drawer paint could not get the display; the next frame retries,
 * so the glass never keeps an old page while touches act on the new one. */
static bool s_browse_dirty;

/* Run the pending intent. Called from the UI task only. */

/* ONE TOUCH DOES THE WHOLE JOB.
 *
 * Reaching a setting used to be: press a side zone until a cursor arrived on
 * the row, then press the centre. Four presses to change the volume, on a
 * device somebody is holding up one-handed. Touching the row is one press, and
 * it lands on the row under the finger rather than wherever a counter had got
 * to.
 *
 * The row is focused as well as acted on, because the pill appearing under the
 * finger is what says the press registered - on a control that CYCLES (theme,
 * volume, region) the value changing is the only other feedback, and if the
 * press missed there is none at all. */

static unsigned story_order(int16_t *idx, unsigned cap);
static void open_entry(int entry, view_t back);
static unsigned fam_count(unsigned fam);
static void paint_family(void);
static void family_open(unsigned at);

/* WHAT THE GLASS SHOWS IS WHAT A TAP OPENS. The list is ordered by when each
 * entry was last heard, which changes all the time; re-sorting separately
 * for the paint and for the tap let two entries swap in between, and a tap
 * on a row opened its neighbour. The tap now reads the order the last paint
 * actually drew. */
static int16_t s_story_drawn[STORY_MAX];
static unsigned s_story_drawn_n;
static bool s_story_drawn_ok;

/* ---- the first-run guide ---------------------------------------------
 *
 * Twenty-one tools, four verdict colours, and a touch surface with no visible
 * buttons. The console banner explained the controls, which is no help at all:
 * a person meeting this device is looking at the GLASS, not at a serial
 * terminal on a laptop they may not even have connected.
 *
 * So the glass explains itself, once. Each step shows the gesture rather than
 * describing it - the outline of a zone appears and a fingertip pulses inside
 * it - because somebody copies what they just watched and skims what they had
 * to read.
 *
 * Order matters. Controls first (you cannot explore without them), then the
 * colour key (it is the key to every other screen), then the two pieces of
 * vocabulary that are actually unusual: the ring of dots and the evidence
 * chips. Nine steps, which is about as long as anybody will sit through.
 */
static const struct pharos_hud_guide k_guide[] = {
    /* Every string here is sized against the chord at the band it is drawn
     * in - see PS_Y_GUIDE_* in pharos_style.h. The bottom of a circle is
     * narrow: the hint band holds about 27 characters and the second body
     * line about 27, so these are not arbitrary phrasings. tools/render
     * bounds-checks them, and caught ten escapes on the first draft. */
    /* Each line is at most 21 characters and each title at most 12: the
     * band at PS_Y_GUIDE_L2 holds about 22 at BODY, and the first draft of
     * this copy was cut off on the glass in four places. */
    { 0, 7, "Hello",
      "I'm your keeper.",
      "I only ever listen.",
      "tap the right side", PHAROS_GUIDE_ANIM_NONE, PH_MOOD_HAPPY },

    { 1, 7, "Look around",
      "Swipe or tap an edge",
      "to change places.",
      "try it, this page waits", PHAROS_GUIDE_ANIM_SIDES, PH_MOOD_CALM },

    { 2, 7, "Ask me",
      "Tap me in the middle",
      "to see what I found.",
      "right side to go on", PHAROS_GUIDE_ANIM_CENTRE, PH_MOOD_CALM },

    { 3, 7, "Come home",
      "Press and hold",
      "to come back to me.",
      "right side to go on", PHAROS_GUIDE_ANIM_HOLD, PH_MOOD_CALM },

    { 4, 7, "Colours",
      "My lamp and words",
      "use these four.",
      "right side to go on", PHAROS_GUIDE_ANIM_VERDICT, PH_MOOD_CALM },

    { 5, 7, "Attacks",
      "If I see an attack,",
      "I'll tell you at once.",
      "right side to go on", PHAROS_GUIDE_ANIM_NONE, PH_MOOD_ALARM },

    { 6, 7, "Ready",
      "Nothing here sends.",
      "Tap me to begin.",
      "tap the middle", PHAROS_GUIDE_ANIM_NONE, PH_MOOD_CALM },
};
#define GUIDE_STEPS ((unsigned)(sizeof(k_guide) / sizeof(k_guide[0])))

static unsigned s_guide_step;

#define ITEM_LEVEL(it) ph_item_level((it).cat, (it).conf)

static void home_open(unsigned i);

/* The board exposes no user buttons (BSP_CAPS_BUTTONS is 0); the two on the
 * side are RESET and BOOT. BOOT is GPIO0 and readable, so it becomes a
 * physical control - useful with gloves, in a pocket, or if the touch
 * controller is dead, which is a real case on this board. */
#define PHAROS_BOOT_GPIO 0

/* How many events went to the active lens, and how many more were overheard
 * by lenses that were not holding the radio. Read by the `air` console word. */
static pharos_fan_stats_t s_fan;
static uint32_t s_fan_pass_us_max;
static volatile uint32_t s_rx_stack_min;

uint32_t pharos_ui_rx_stack_min(void) { return s_rx_stack_min; }

/* Every lens change in the firmware goes through these two, on the UI task. */
/* CHOOSING A LENS BY HAND STOPS THE ROTATION - WHEREVER THE CHOICE CAME FROM.
 *
 * home_open() paused the tower and nothing else did, so every OTHER way of
 * picking a lens was broken: choose one from the browser, or type `census` on
 * the console, and the rotation yanked the radio away within a second and
 * moved on. It looked like the device ignoring you.
 *
 * The rule belongs at the one place every path goes through, not repeated at
 * each of them - repeating it is how home_open ended up being the only one
 * that had it. The rotation marks its own switches; everything else is a
 * person, and a person who chose a lens meant it. */
static bool s_tower_switching;

/* Push the active lens' state onto the panel.
 *
 * The HUD is deliberately generic - lens name, one big value, a band word, a
 * detail line, a 0..100 gauge - so a new lens gets a screen for free. Where a
 * lens exposes a verdict snapshot we show it; otherwise we show that it is
 * running, which is still the truth and still better than a black panel. */

/* ---- the alarm latch -------------------------------------------------
 *
 * Alerts fire on a band CHANGE, not on a band. A flood that sits at FLOOD
 * LIKELY for four minutes is one event; a device that shrieks continuously
 * gets muted, and a muted alarm is worse than no alarm because it is still
 * trusted. Rising into a band is worth a sound - staying in it is worth the
 * screen.
 *
 * Only RISING edges alert, plus one falling note when the reading returns all
 * the way to quiet, which is the other thing an operator actually wants to
 * know without looking. Tracked per lens id so that switching lenses does not
 * fire an alert for a band the new lens was already sitting in. */
static char s_alarm_lens[32];
static uint8_t s_alarm_band;

/* Pull one page of the active lens' own rows and put them on the glass.
 *
 * The lens fills rows by absolute index and the HUD does the slicing, so a
 * lens never has to know how tall the screen is. The row count is discovered
 * by asking one past the end - lists here are tens of entries, not thousands,
 * and a lens that would rather not be asked simply leaves ->row NULL. */

/* ---- the survey hooks; see pharos_survey_hook.h ---- */

/* ---- customising the ring; see pharos_ui.h ---- */

/* REMEMBERED ACROSS BOOTS.
 *
 * A ring somebody spent a minute tuning and then lost to a power cycle is a
 * setting nobody tunes twice. Stored as a bitmap of armed watches plus a byte
 * of period per watch, keyed by POSITION in the ring order - which is a
 * deliberate trade: reordering the ring in a future firmware resets everyone's
 * choice, and that is better than a stale id-keyed map silently arming the
 * wrong watches. The version byte makes that reset explicit. */
/* Bumped when the ring's SHAPE changes.
 *
 * The saved choice is keyed by position, so adding a watch shifts every
 * position after it. A version bump discards the old map rather than applying
 * it to the wrong watches - which is a deliberate, visible reset of somebody's
 * preferences, and far better than silently disarming the two newest sensors,
 * which is exactly what happened when Roster and Footprint were added. */
#define RING_NVS_VERSION 2u

unsigned pharos_ui_ring_count(void) { return s_tower.n; }

uint32_t pharos_ui_ring_lap_ms(void) { return ptw_lap_ms(&s_tower); }
bool pharos_ui_ring_running(void) { return s_tower_on; }

/* Hand the radio round the ring.
 *
 * Called every tick. The one rule that makes a rotation safe is in the engine
 * (see ptw_turn): it does not walk away from a watch that is hearing
 * something, because the moment evidence is arriving is the moment the
 * confidence ceiling most needs the airtime. This decides what "hearing
 * something" means and does the actual lens switch.
 *
 * The switch itself is deferred to the top of the loop rather than done here,
 * for the same reason nav intents are: activating a lens restarts the radio,
 * and doing that from inside a paint is how the device used to reboot. */
/* The radio taken out of turn, whoever asked: one budget for all of it. */
static ptw_grabs_t s_grabs;

/* ---- WHO AND WHAT: THE FACTS BEHIND A VERDICT -------------------------
 *
 * One page design for the two places somebody asks "tell me more": behind a
 * check's own page, and behind a finding's card. Each fact is a small label
 * over the value, on the same cards WHAT I FOUND uses; a value that is too
 * long for its card scrolls there (a 32-character network name, an address
 * beside a maker), so nothing here is ever cut to make it fit.
 *
 * Nothing is estimated: a fact the device does not have is not a row. */
struct ui_fact {
    char label[20];
    char value[72];
    uint32_t rgb;
};
#define UI_FACTS_MAX 16
#define UI_DIM_RGB 0x7FA6B5u
static struct ui_fact s_facts[UI_FACTS_MAX];

/* A SHORT LIST OF FINDS SPENDS ITS SPARE ROWS ON FACTS (see
 * ph_story_rows_per_find). The facts are copied here, because s_facts is
 * rewritten for each find; and each drawn row remembers which find it is
 * about, as an index into the drawn order, so a tap on a fact opens the
 * find it belongs to. */
EXT_RAM_BSS_ATTR static struct ui_fact s_story_fact[PHAROS_HUD_ROWS];
static uint8_t s_story_row_find[PHAROS_HUD_ROWS];
static unsigned s_story_row_n;

/* HOW LONG A FACE HAS BEEN SHOWING ITS MOOD.
 *
 * Some of the keeper's motion happens once, when a mood begins: the arm
 * comes up before it waves, an alarm starts with a flinch (ph_mood_play).
 * The pages work the mood out afresh on every paint and keep nothing, so
 * each face that wants a way in keeps one of these. */
typedef struct {
    uint8_t mood;     /* the base mood last asked about */
    bool known;
    uint32_t at_ms;   /* when it became that */
} mood_clock_t;

static uint32_t mood_since(mood_clock_t *c, ph_mood_t base, uint32_t now_ms)
{
    if (!c->known || c->mood != (uint8_t)base) {
        c->known = true;
        c->mood = (uint8_t)base;
        c->at_ms = now_ms;
    }
    return now_ms - c->at_ms;
}

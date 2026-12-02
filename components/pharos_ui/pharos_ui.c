/* Pharos - the UI runtime
 *
 * Two tasks, split by core exactly as the architecture promises:
 *
 *   analytics (core 1): drains the active lens' ingest ring and calls its
 *   on_event per frame. This is the hot side; it never touches the display.
 *
 *   ui (core 0): ticks the active lens ~20 Hz and repaints the round HUD at
 *   ~5 Hz. LVGL runs on the vendor BSP's own task, so painting here is only
 *   pushing fresh values in under its lock.
 *
 * The dial is built from the lens registry, sorted so the tools a defender
 * reaches for first sit at the top. main.c never names a lens; adding one .c
 * file to the build adds it to this dial automatically.
 */
#include <stdarg.h>
#include "pharos_ui.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "nvs.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"

#include "freertos/semphr.h"

#include "pharos_aegis.h"
#include "pharos_audio.h"
#include "pharos_bus.h"
#include "pharos_dial.h"
#include "pharos_hud.h"
#include "pharos_style.h"
#include "pharos_dial.h"
#include "pharos_theme.h"
#include "pharos_motion.h"
#include "pharos_halo.h"
#include "pharos_catalogue.h"
#include "pharos_rival.h"
#include "pharos_vigil.h"
#include "pharos_sight.h"
#include "pharos_survey.h"
#include "pharos_survey_hook.h"
#include "pharos_tower.h"
#include "pharos_radio.h"
#include "pharos_lens.h"
#include "pharos_fan.h"
#include "pharos_range.h"

static const char *TAG = "ui";

static bool s_fence_ok;
static volatile bool s_analytics_run;

/* ---- the Aegis latch ------------------------------------------------
 *
 * Lives here because the UI loop is the one thing that runs continuously and
 * always knows which lens is active. Every second it asks the active lens for
 * its finding and folds it in, so the picture survives lens changes - and the
 * operator not looking. */
static pa_state_t s_aegis;
static SemaphoreHandle_t s_aegis_lock;

/* ---- the lens lifecycle guard ---------------------------------------
 *
 * Three tasks used to mutate the active lens - the UI task (touch and the BOOT
 * button), the console REPL task, and main at boot - while a FOURTH, the
 * analytics task, was walking it:
 *
 *     struct pharos_bus *bus = lens->ingest();   // lens A's ring
 *     while (pharos_bus_pop(bus, &ev))           // ... A unmounted here ...
 *         lens->on_event(&ev);                   // writing into torn-down state
 *
 * That is a use-after-free, and it is why the device felt unstable: it did not
 * fail every time, it failed when the timing lined up.
 *
 * Two rules now. Lens switching happens ONLY on the UI task - everyone else
 * files a request. And the analytics pump holds this mutex while it drains, so
 * a switch cannot start underneath it. */
static SemaphoreHandle_t s_lens_mtx;
static char s_req_lens[32];
static volatile bool s_req_stop;

bool pharos_ui_request_lens(const char *id)
{
    if (!id || !*id) {
        return false;
    }
    if (!pharos_lens_find(id)) {
        return false; /* answer the caller honestly, before queueing anything */
    }
    strncpy(s_req_lens, id, sizeof(s_req_lens) - 1);
    s_req_lens[sizeof(s_req_lens) - 1] = '\0';
    return true;
}

void pharos_ui_request_stop(void) { s_req_stop = true; }

/* Defined with the pump, which is where the guard is taken. */
static bool lens_switch(const char *id);
static void lens_halt(void);
static uint32_t s_aegis_accum_ms;

static void aegis_pump(const pharos_lens_t *active, uint32_t dt_ms)
{
    s_aegis_accum_ms += dt_ms;
    if (s_aegis_accum_ms < 1000u) {
        return;
    }
    s_aegis_accum_ms = 0;
    if (!active || !active->stage_report || !s_aegis_lock) {
        return;
    }
    uint8_t stage = 0, score = 0, ceiling = 0;
    if (!active->stage_report(&stage, &score, &ceiling)) {
        return;
    }
    if (xSemaphoreTake(s_aegis_lock, 0) != pdTRUE) {
        return;
    }
    pa_observe(&s_aegis, (pa_stage_t)stage, score, ceiling,
               (uint64_t)esp_timer_get_time());
    xSemaphoreGive(s_aegis_lock);
}

bool pharos_ui_aegis_snapshot(pa_verdict_t *out)
{
    if (!out || !s_aegis_lock) {
        return false;
    }
    if (xSemaphoreTake(s_aegis_lock, pdMS_TO_TICKS(5)) != pdTRUE) {
        return false;
    }
    pa_evaluate(&s_aegis, (uint64_t)esp_timer_get_time(), out);
    xSemaphoreGive(s_aegis_lock);
    return true;
}

void pharos_ui_aegis_ack(void)
{
    if (!s_aegis_lock || xSemaphoreTake(s_aegis_lock, pdMS_TO_TICKS(20)) != pdTRUE) {
        return;
    }
    pa_acknowledge(&s_aegis);
    xSemaphoreGive(s_aegis_lock);
    ESP_LOGI(TAG, "aegis: latch acknowledged; watch restarts clean");
}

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
static unsigned s_quick_page; /* 0: the four; 1: the keeper's voice */

static bool quiet_now(void)
{
    return s_quiet_until_us && (uint64_t)esp_timer_get_time() < s_quiet_until_us;
}

/* Every chime goes through here, so quiet mode cannot be missed by one. */
static void chime(pharos_alert_t a)
{
    if (!quiet_now()) {
        pharos_audio_alert(a);
    }
}

/* THE KEEPER'S VOICE: its own switch, quiet mode, and a pause between
 * remarks so a jittery ring does not chatter. Hello and the ta-da are
 * exempt from the pause - one answers a touch, the other a thing seen once
 * - and hello does not start it either, so a greeting cannot gag the next
 * twenty seconds (found in review: a wake followed by a rise was lost).
 * Returns false only when the pause held the note back, so a caller that
 * tracks what was said can try again; a note the switch or quiet mode
 * refused counts as settled - silence was asked for. */
static uint64_t s_voice_last_us;
static bool voice(pharos_voice_t v)
{
    const uint64_t now = (uint64_t)esp_timer_get_time();
    if (!pharos_theme_voice() || quiet_now()) {
        return true;
    }
    const bool exempt = (v == PHAROS_VOICE_HELLO || v == PHAROS_VOICE_FOUND);
    if (!exempt && now - s_voice_last_us < 20000000ull) {
        return false;
    }
    if (v != PHAROS_VOICE_HELLO) {
        s_voice_last_us = now;
    }
    pharos_audio_voice(v);
    return true;
}

static void screen_set(uint8_t level)
{
    if (level != s_screen) {
        ESP_LOGI("ui", "screen: %s", level == 0 ? "on" : level == 1 ? "dim" : "dark");
    }
    s_screen = level;
    const unsigned pct = pharos_theme_brightness();
    const unsigned full = (pct * 255u) / 100u;
    pharos_bsp_brightness((uint8_t)(level == 0 ? full : level == 1 ? full / 5u : 0u));
}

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

/* `by_touch` is true when a finger (or the button, or the console) woke
 * the panel, false when an alert did. The hello answers a person: an alarm
 * that woke the screen itself already spoke, and "ALARM, then a cheerful
 * hello" was what a shelf device said about an attack (found in review). */
static void screen_wake(bool by_touch)
{
    s_last_input_us = (uint64_t)esp_timer_get_time();
    if (s_screen != 0) {
        const bool was_dark = (s_screen == 2);
        screen_set(0);
        /* The hello is for waking a sleeping, untroubled device: not for
         * brightening a dimmed one mid-use, and never over an attack or a
         * tracker nobody has answered yet. */
        const bool troubled = psg_unacked(&s_sight, PCAT_ATTACK, PH_FILTER_DEFAULT) ||
                              psg_unacked(&s_sight, PCAT_TRACKER, PH_FILTER_DEFAULT);
        if (by_touch && was_dark && !troubled) {
            s_hello_until_us = s_last_input_us + 2500000ull;
            voice(PHAROS_VOICE_HELLO);
        }
        if (was_dark && s_dark_since_us && away_count(s_dark_since_us) &&
            s_view != VIEW_ALERT && s_view != VIEW_GUIDE) {
            s_away_from_us = s_dark_since_us;
            /* Never back to itself: waking onto an untouched away card made
             * every way out of it lead straight back in. */
            if (s_view != VIEW_AWAY) {
                s_away_back = s_view;
            }
            s_view = VIEW_AWAY;
        }
    }
}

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
static bool s_item_drill[PSG_MAX]; /* this finding came from a drill      */
static uint64_t s_drill_clear_us;  /* a stop asked for: clear at this time */
static void drill_clear_now(void);

/* A finding belongs to the drill if it was noted while frames were being
 * fed, or in the quarter-minute after (verdicts trail the frames). */
static bool drill_in_effect(uint64_t now)
{
    return s_drill_on || (s_drill_end_us && now - s_drill_end_us < 20000000ull);
}

bool pharos_ui_drill_running(void) { return s_drill_on; }

bool pharos_ui_drill_start(unsigned scenario)
{
    if (scenario >= (unsigned)PR_SCENARIO_COUNT) {
        return false;
    }
    if (!s_drill_ready) {
        s_drill_ready = pharos_bus_init(&s_drill_bus, s_drill_slots, DRILL_RING);
        if (!s_drill_ready) {
            return false;
        }
    }
    const uint64_t now = (uint64_t)esp_timer_get_time();
    pr_config_t cfg = {
        .scenario = (pr_scenario_t)scenario,
        .seed = (uint32_t)now,
        .dwell_permil = 1000,
        .intensity = 750,
    };
    pr_range_init(&s_drill, &cfg);
    s_drill_have = pr_range_next(&s_drill, &s_drill_next);
    s_drill_v0_us = s_drill_have ? s_drill_next.t_us : 0;
    s_drill_t0_us = now;
    s_drill_fed = 0;
    s_drill_end_us = 0;
    s_drill_on = s_drill_have;
    ESP_LOGW(TAG, "DRILL: playing '%s' to myself - nothing here is the room",
             pr_scenario_name((pr_scenario_t)scenario));
    return s_drill_on;
}

/* Feed the frames that are due. Called every UI tick. */
static void drill_tick(uint64_t now)
{
    if (!s_drill_on) {
        return;
    }
    unsigned k = 0;
    while (s_drill_have && (s_drill_next.t_us - s_drill_v0_us) <= (now - s_drill_t0_us)) {
        /* The real clock, strictly increasing: the engines reason about
         * order and age, and a frame from a virtual clock years in the past
         * would simply be out of every window. */
        s_drill_next.t_us = now + k++;
        if (s_drill_next.type == PHAROS_EV_DOT11 && !s_drill_next.u.dot11.ap_channel &&
            s_drill_next.u.dot11.type == PHAROS_FT_MGMT &&
            (s_drill_next.u.dot11.subtype == PHAROS_ST_BEACON ||
             s_drill_next.u.dot11.subtype == PHAROS_ST_PROBE_RESP)) {
            s_drill_next.u.dot11.ap_channel = s_drill_next.u.dot11.channel;
        }
        /* The drill's networks are all called DRILL-NET, so the title on
         * the card says what this is even before the pill is read. */
        if (s_drill_next.type == PHAROS_EV_DOT11 &&
            s_drill_next.u.dot11.type == PHAROS_FT_MGMT &&
            (s_drill_next.u.dot11.subtype == PHAROS_ST_BEACON ||
             s_drill_next.u.dot11.subtype == PHAROS_ST_PROBE_RESP)) {
            memcpy(s_drill_next.u.dot11.ssid, "DRILL-NET", 9);
            s_drill_next.u.dot11.ssid_len = 9;
        }
        (void)pharos_bus_push(&s_drill_bus, &s_drill_next);
        s_drill_fed++;
        s_drill_have = pr_range_next(&s_drill, &s_drill_next);
        if (k >= 32u) {
            break; /* the rest next tick: never a burst the ring cannot hold */
        }
    }
    if (!s_drill_have) {
        s_drill_on = false;
        s_drill_end_us = now;
        ESP_LOGW(TAG, "DRILL: %u frames played; what is on the glass now is the drill's",
                 (unsigned)s_drill_fed);
    }
}

/* A stopped drill is cleared LATER, not at once. Its frames are still inside
 * the engines' windows for a quarter of a minute, so clearing straight away
 * only let the same verdict latch again - this time with the drill's mark
 * gone, as a real-looking alert (photographed on the first try). So a stop
 * ends the feeding, keeps everything marked, and wipes it once the windows
 * have drained. */
static void drill_pending_clear(uint64_t now)
{
    if (s_drill_clear_us && now >= s_drill_clear_us) {
        s_drill_clear_us = 0;
        drill_clear_now();
    }
}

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

static void subject_capture(int wi, const struct pharos_lens_display *d,
                            ptw_state_t st)
{
    if (wi < 0 || wi >= (int)PTW_MAX_WATCHES || !d->has_subject ||
        st < PTW_ELEVATED) {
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

/* An attack is live while its watch heard a hostile frame this recently;
 * past it the glass says STOPPED rather than waiting for the score's window
 * to drain. */
#define ATTACK_LIVE_US  15000000ull
#define ATTACK_QUIET_US 15000000ull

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
    if (wi < 0 || (unsigned)wi >= s_tower.n || !s_tower.w[wi].hostile_us) {
        return 0;
    }
    const uint64_t h = s_tower.w[wi].hostile_us;
    return (now > h) ? (unsigned)((now - h) / 1000000ull) : 0u;
}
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
/* THE VOICE AND THE ALARM SHARE ONE THROAT. s_voiced_state is the home
 * state the keeper last spoke (or the alarm spoke for); s_voice_resync asks
 * the next home paint to take the state it finds as already spoken, because
 * a card just announced it with the chime. */
static uint8_t s_voiced_state;
static bool s_voice_resync;
static int alert_candidate(void);
static void dur_str(unsigned s, char *b, size_t cap);
#define PHAROS_ALERT_SHOW_US (45ull * 1000000ull)
/* Display position -> tower index. The ring carries only ARMED watches, so the
 * two are not the same once anything has been switched off. */
static uint8_t s_home_map[PHAROS_HUD_HOME_MAX];
static unsigned s_home_map_n;
static uint32_t s_paints, s_paint_misses;

/* How a lens' own display maps onto the one scale the ring can draw. Every
 * engine has its own bands; the ring needs a single answer to "how much should
 * this worry somebody", so the score - which every engine already calibrates
 * against its own ceiling - is what carries across. */
static ptw_state_t tower_state_of(const struct pharos_lens_display *d)
{
    if (!d) {
        return PTW_QUIET;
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

static void on_nav(pharos_nav_t what)
{
    s_nav_pending = (int)what; /* record only - see the note above */
}

void pharos_ui_request_nav(pharos_nav_t what)
{
    /* Deliberately the same slot the touch callback writes, so a console-driven
     * test cannot take a different path from a finger. */
    on_nav(what);
}

/* Colour a lens by which team it serves, so the browser is readable at a
 * glance rather than uniformly cyan. */
static uint32_t lens_rgb(const pharos_lens_t *l)
{
    if (!l) return 0x1FB6C9;
    switch (l->kind) {
    case PHAROS_LENS_TRAIN:  return 0xE8A33F; /* amber: training      */
    case PHAROS_LENS_SYSTEM: return 0x7FA6B5; /* slate: housekeeping  */
    case PHAROS_LENS_ANALYSE:return 0xB07FE8; /* violet: analysis     */
    case PHAROS_LENS_OBSERVE:
    default:                 return 0x1FB6C9; /* cyan: listening      */
    }
}

__attribute__((unused)) static const char *lens_team(const pharos_lens_t *l)
{
    if (!l) return "";
    switch (l->kind) {
    case PHAROS_LENS_TRAIN:   return "train";
    case PHAROS_LENS_SYSTEM:  return "system";
    case PHAROS_LENS_ANALYSE: return "analyse";
    case PHAROS_LENS_OBSERVE:
    default:                  return "watch";
    }
}

static bool lens_launchable(const pharos_lens_t *l);
static void theme_sync(void);
static bool lens_switch(const char *id);

/* Which lenses go on the ring.
 *
 * The observing lenses - the ones that answer a question about the room right
 * now. A trainer has nothing to watch, and the settings page is not a watch,
 * so putting either on the ring would pad the count in "6 watches armed" with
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
    /* `on` is whether it ships ARMED. All thirteen are available and one tap
     * away in the Ring lens; ten are on to begin with, because that is what
     * the dial can label comfortably.
     *
     * That number is measured, not chosen by eye: pd_ring_layout() leaves
     * 21 px between names at ten watches, 12 px at twelve, and 10 px at
     * thirteen - which is the point at which two names read as one long word.
     * See test_ring.c, which pins the spacing at every count. Somebody who
     * wants all thirteen can have them, knowing what they are trading. */
    /* ---- SEVEN ARMED, NOT ELEVEN ----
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
     * WHAT IS OFF IS NOT GONE. Karma, Harvest, Probe, Squall and the rest
     * are still registered, still launchable, and still one tap away in the
     * ring editor. What they lost is an automatic slice of every lap they
     * mostly spent finding nothing. The seven that remain are the ones that
     * answer the six questions the front page asks: is anyone attacking
     * (watch, twin, mirage), what hardware is here (roster, census, rival),
     * and is anything following me (vigil).
     */
    static const struct { const char *id; uint8_t period; bool on; } k_ring[] = {
        /* Events: every lap. Miss the lap, miss the attack. */
        { "wifi.watch",   1, true  }, /* deauthentication - the headliner  */
        { "wifi.twin",    1, true  }, /* evil twin / rogue AP              */
        { "wifi.mirage",  1, true  }, /* beacon and SSID floods            */
        { "rf.rival",     1, true  }, /* Flippers and pentest hardware     */
        { "net.roster",   1, true  }, /* every device here - and the cameras
                                       * the catalogue names out of it     */
        { "wifi.karma",   1, false }, /* a radio answering to any name     */
        { "wifi.harvest", 1, false }, /* handshake and PMKID collection    */
        { "wifi.ward",    1, false }, /* one network, guarded specifically */

        /* Standing facts: every other lap is plenty. */
        { "wifi.census",  2, true  }, /* how safe the neighbours are       */
        { "ble.vigil",    2, true  }, /* is a tracker travelling with you  */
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
        pharos_hud_toast("would not start - try again");
        pharos_bsp_display_unlock();
    }
}

/* Last charge reading, applied by whichever paint holds the lock next. */
static pwr_battery_t s_batt;
static bool s_batt_ok;

/* ---- how much of the battery reaches the glass ---------------------- */

static pharos_batt_mode_t s_batt_mode = PHAROS_BATT_AUTO;

pharos_batt_mode_t pharos_ui_batt_mode(void) { return s_batt_mode; }

static void batt_mode_save(void)
{
    nvs_handle_t h;
    if (nvs_open("pharos", NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_u8(h, "batt_mode", (uint8_t)s_batt_mode);
    nvs_commit(h);
    nvs_close(h);
}

static void batt_mode_load(void)
{
    nvs_handle_t h;
    if (nvs_open("pharos", NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    uint8_t v = 0;
    if (nvs_get_u8(h, "batt_mode", &v) == ESP_OK && v < PHAROS_BATT_MODE_N) {
        s_batt_mode = (pharos_batt_mode_t)v;
    }
    nvs_close(h);
}

void pharos_ui_batt_mode_next(void)
{
    s_batt_mode = (pharos_batt_mode_t)((s_batt_mode + 1u) % PHAROS_BATT_MODE_N);
    pharos_hud_battery_mode(s_batt_mode);
    batt_mode_save();
    ESP_LOGI(TAG, "battery on screen: %u", (unsigned)s_batt_mode);
}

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

static void batt_apply(void)
{
    /* Every paint passes through here under the lock, so the row's dots are
     * kept true here too, whatever page is being drawn. */
    pharos_hud_pager(pager_at());
    if (s_batt_ok) {
        pharos_hud_battery(s_batt.soc_pct, s_batt.charging, s_batt.present,
                           s_batt.soc_approx, s_batt.external);
    }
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

    /* ONLY THE ARMED WATCHES GET A DOT.
     *
     * A watch somebody switched off must not occupy a slot on the ring - the
     * spacing is computed from the count, so leaving gaps would spread twelve
     * dots over thirteen places and lie about what is being watched. The map
     * carries display position back to tower index, because a tap arrives as
     * the former and every other call here takes the latter. */
    struct pharos_hud_home h;
    memset(&h, 0, sizeof(h));
    s_home_map_n = 0;
    for (unsigned i = 0; i < s_tower.n && s_home_map_n < PHAROS_HUD_HOME_MAX; i++) {
        if (!s_tower.w[i].armed) {
            continue;
        }
        const unsigned d = s_home_map_n;
        s_home_map[d] = (uint8_t)i;
        h.label[d] = s_tower.w[i].name;
        /* MAPPED, NOT POURED. The ring's states run unknown, quiet, noted,
         * elevated, alarm (0..4) and the dot painter reads quiet, noted,
         * finding, alarm (0..3): poured straight in, a quiet watch drew
         * yellow, one that had never listened drew green, and an alarm drew
         * grey. The headline got this mapping long ago; the dots did not
         * (found in the 2026-12-01 interface review). 4 = not listened yet,
         * which the painter draws as the bare track. */
        {
            const ptw_state_t ws = s_tower.w[i].state;
            h.state[d] = (ws >= PTW_ALARM) ? 3u : (ws == PTW_ELEVATED) ? 2u
                       : (ws == PTW_NOTED) ? 1u : (ws == PTW_QUIET) ? 0u : 4u;
        }
        h.fade[d] = (uint8_t)ptw_freshness(&s_tower, i, now);
        h.score[d] = s_tower.w[i].score;
        s_home_map_n++;
    }
    h.n = s_home_map_n;
    h.active = -1;
    {
        const pharos_lens_t *live = pharos_lens_active();
        if (live && s_tower_on) {
            const int idx = ptw_find(&s_tower, live->id);
            for (unsigned d = 0; d < s_home_map_n; d++) {
                if ((int)s_home_map[d] == idx) {
                    h.active = (int)d;
                    break;
                }
            }
        }
    }

    /* WHICH DOTS GET A NAME.
     *
     * The dial holds twelve labels (pd_ring_capacity), and fourteen watches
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
        h.label_w = lw;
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
        if (h.active >= 0 && (unsigned)h.active < s_home_map_n &&
            placeable[h.active] && used < cap) {
            h.label_on[h.active] = true;
            used++;
        }
        if (s_home_sel < s_home_map_n && !h.label_on[s_home_sel] &&
            placeable[s_home_sel] && used < cap) {
            h.label_on[s_home_sel] = true;
            used++;
        }
        /* Worst first, so if there are more findings than room the loudest
         * ones keep their names. */
        for (unsigned pass = PTW_ALARM; pass >= PTW_NOTED && used < cap; pass--) {
            for (unsigned d = 0; d < s_home_map_n && used < cap; d++) {
                if (!h.label_on[d] && placeable[d] &&
                    (unsigned)s_tower.w[s_home_map[d]].state == pass) {
                    h.label_on[d] = true;
                    used++;
                }
            }
        }
        /* Anything still placeable gets a name too - the budget IS the set of
         * usable positions now, so leaving one empty wastes a place rather
         * than protecting anything. */
        for (unsigned d = 0; d < s_home_map_n && used < cap; d++) {
            if (!h.label_on[d] && placeable[d]) {
                h.label_on[d] = true;
                used++;
            }
        }
        /* If everything is quiet there is room to spare, so name as many as
         * will fit rather than leaving a dial of anonymous dots. */
        for (unsigned d = 0; d < s_home_map_n && used < cap; d++) {
            if (!h.label_on[d]) {
                h.label_on[d] = true;
                used++;
            }
        }
    }

    h.headline = sum.headline;
    /* A room that is quiet NOW but was attacked ten minutes ago must not read
     * as green. The latched state colours the face; the sub-line says when. */
    {
        /* Mapped, not poured: ptw_state_t runs 0..4 and the face's verdict
         * 0..3, so ELEVATED (3) was drawn as "act on this". */
        const ptw_state_t st = (sum.latched_state > sum.worst) ? sum.latched_state
                                                               : sum.worst;
        h.worst_state = (st >= PTW_ALARM) ? 3u : (st == PTW_ELEVATED) ? 2u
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
        h.headline = "NOT WATCHING";
        h.worst_state = 2u; /* amber: this is a thing to notice, not an alarm */
        h.worst_score = 0;
    }
    h.worst_score = (sum.worst_index >= 0) ? s_tower.w[sum.worst_index].score : 0;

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
    static char sub[40];
    if (!s_fence_ok) {
        snprintf(sub, sizeof(sub), "FENCE UNVERIFIED");
    } else if (!s_tower_on) {
        snprintf(sub, sizeof(sub), "hold to start the %u watches", sum.armed);
    } else if (sum.worst_index >= 0 && sum.worst >= PTW_ELEVATED) {
        /* A DETECTOR'S NAME IS NOT AN ANSWER.
         *
         * This printed "worst: CENSUS", which tells the operator which part
         * of this device's machinery is unhappy - the one fact they have no
         * use for. The plain sentence lower down already names what was
         * actually found, and the beam already says which watch is live, so
         * the honest thing for this line to carry is neither. */
        snprintf(sub, sizeof(sub), "watching this place");
    } else if (sum.latched_index >= 0) {
        /* WHAT HAPPENED WHILE NOBODY WAS LOOKING.
         *
         * The age is not decoration - it is the difference between "there is
         * an attack" and "there was one", and somebody walking up to the
         * device has to be able to tell those apart at a glance. */
        const uint32_t a = sum.latched_age_s;
        if (a >= 3600u) {
            snprintf(sub, sizeof(sub), "%s %uh ago",
                     s_tower.w[sum.latched_index].name, (unsigned)(a / 3600u));
        } else if (a >= 60u) {
            snprintf(sub, sizeof(sub), "%s %um ago",
                     s_tower.w[sum.latched_index].name, (unsigned)(a / 60u));
        } else {
            snprintf(sub, sizeof(sub), "%s %us ago",
                     s_tower.w[sum.latched_index].name, (unsigned)a);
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
    h.sub = sub;

    /* The clock is uptime until something sets the time - a wall clock this
     * device has no way to know would be a made-up number on the largest text
     * on the screen. */
    static char clk[12];
    const uint32_t up_s = (uint32_t)(now / 1000000ull);
    snprintf(clk, sizeof(clk), "%s%02u:%02u", quiet_now() ? "\xEF\x80\xA6 " /* LV_SYMBOL_MUTE */ : "",
             (unsigned)((up_s / 60u) % 100u), (unsigned)(up_s % 60u));
    h.clock = clk;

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
    const ph_conf_t filter = PH_FILTER_DEFAULT;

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
        h.tally[i].label = pcat_cat_label(k_order[i]);
        h.tally[i].count = (uint16_t)psg_count(&s_sight, k_order[i], filter);
    }
    h.n_tally = 6;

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
    bool attack_stopped = false;
    unsigned attack_quiet = 0;
    bool first_look = false;
    unsigned first_done = 0, first_total = 0;
    {
        const psg_item_t *worst = psg_worst(&s_sight, filter);
        if (worst) {
            switch ((pcat_cat_t)worst->cat) {
            case PCAT_ATTACK: {
                /* STOPPED IS A STATE OF ITS OWN. The latch says it happened;
                 * the watch's last hostile frame says whether it still is.
                 * A red ACT ON THIS over a room that went quiet a minute ago
                 * was the complaint: the word now falls to STOPPED on its
                 * own, in orange, and the middle press clears it. */
                const int awi = attack_watch_of((int)(worst - s_sight.it));
                attack_quiet = attack_quiet_s(awi, now);
                attack_stopped = awi >= 0 && s_tower.w[awi].hostile_us &&
                                 !attack_live(awi, now) &&
                                 attack_quiet >= (unsigned)(ATTACK_QUIET_US / 1000000ull) &&
                                 sum.alarms == 0;
                if (attack_stopped) {
                    /* "ATTACK OVER": eleven letters, the same width as ACT
                     * ON THIS; STOPPED ran into the ring's dots. */
                    h.headline = "ATTACK OVER";
                    h.worst_state = 2u;
                    static uint64_t s_over_logged_us;
                    if (s_over_logged_us != s_tower.w[awi].hostile_us) {
                        s_over_logged_us = s_tower.w[awi].hostile_us;
                        ESP_LOGI(TAG, "attack over: %s, quiet for %u s", worst->name,
                                 attack_quiet);
                    }
                } else if (worst->conf >= PH_CONF_HIGH) {
                    h.headline = "ACT ON THIS";
                    if (h.worst_state < 3u) {
                        h.worst_state = 3u;
                    }
                } else {
                    /* A possible attack: orange, not red, and its own word.
                     * WORTH A LOOK was doing duty for both yellow and
                     * orange; one ladder now - all quiet, worth a look,
                     * take care, act on this. */
                    h.headline = "TAKE CARE";
                    if (h.worst_state < 2u) {
                        h.worst_state = 2u;
                    }
                }
                break;
            }
            default:
                h.headline = "WORTH A LOOK";
                if (h.worst_state < 1u) {
                    h.worst_state = 1u;
                }
                break;
            }
        } else if (sum.latched_index < 0 && sum.worst < PTW_ELEVATED) {
            /* ALL QUIET HAS TO BE EARNED. A second after power-on nothing
             * had listened to anything and the glass already said so; a
             * check switched on later has not looked either. Until every
             * armed check has had a turn the word is LISTENING, with how
             * far the first look has got. */
            for (unsigned i = 0; i < s_tower.n; i++) {
                if (!s_tower.w[i].armed) {
                    continue;
                }
                first_total++;
                if (s_tower.w[i].state != PTW_UNKNOWN) {
                    first_done++;
                }
            }
            if (s_tower_on && first_done < first_total) {
                h.headline = "LISTENING";
                first_look = true;
            } else {
                h.headline = "ALL QUIET";
            }
            h.worst_state = 0u;
        }
        /* ...and NOT WATCHING still beats everything, because a quiet room
         * that nobody is listening to is the most dangerous sentence this
         * screen can show. */
        if (!s_tower_on && s_tower.n) {
            h.headline = "NOT WATCHING";
            h.worst_state = 2u;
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
    if ((strcmp(h.headline, "WORTH A LOOK") == 0 ||
         strcmp(h.headline, "TAKE CARE") == 0 ||
         strcmp(h.headline, "ATTACK OVER") == 0) && h.worst_state > 2u) {
        h.worst_state = 2u;
    }

    /* The keeper says what its face just started showing. A rise to yellow
     * is a "hmm"; to orange or red, a worried note; back to green, a small
     * cheer; and a paused ring gets a yawn. Never for a change the eye
     * already saw, and never over the alarm: an attack or a tracker the
     * card is about to announce gets the chime instead (alert_check runs
     * next loop, after this paint, so it is asked here), and once a card
     * has been up the voice takes the state it finds afterwards as spoken.
     * Review found both: "worried" over a watch's own alarm, and "worried"
     * again for a tracker whose card had just left. A fall short of green
     * says nothing - less bad is not news to sing. */
    {
        /* Primed from the first paint: a ring that starts switched off (a
         * failed fence, no watches) was never paused, so it gets no yawn. */
        static bool s_voiced_on, s_voiced_primed;
        if (!s_voiced_primed) {
            s_voiced_on = s_tower_on;
            s_voiced_primed = true;
        }
        const bool alarm_recent = (now - s_alert_at_us) < 5000000ull;
        if (s_voice_resync || alert_candidate() >= 0) {
            s_voiced_state = h.worst_state;
            s_voice_resync = false;
        } else if (h.worst_state != s_voiced_state) {
            /* A note the pause held back is not spoken: leave the state
             * where it was, and the next paint asks again - if the rise
             * still stands when the pause ends it gets its note, and if it
             * reversed meanwhile nothing is said, which is the chatter the
             * pause exists to stop. */
            const bool rise = h.worst_state > s_voiced_state;
            bool said = true;
            if (rise && h.worst_state == 1u) {
                said = voice(PHAROS_VOICE_HMM);
            } else if (rise && h.worst_state >= 2u && s_tower_on && !alarm_recent) {
                said = voice(PHAROS_VOICE_WORRIED);
            } else if (h.worst_state == 0u && s_tower_on) {
                said = voice(PHAROS_VOICE_CHEER);
            }
            if (said) {
                s_voiced_state = h.worst_state;
            }
        }
        if (s_tower_on != s_voiced_on) {
            if (!s_tower_on) {
                voice(PHAROS_VOICE_YAWN);
            }
            s_voiced_on = s_tower_on;
        }
    }

    /* THE KEEPER'S FACE, DERIVED FROM THE VERDICT JUST SETTLED ABOVE.
     *
     * Last, after every override, so it reads the same worst_state the
     * headline, aura and beam are drawn from - not an earlier draft of it. The
     * face cannot be calmer than the word under it; see ph_mood_of(). */
    {
        const bool watching = !(!s_tower_on && s_tower.n);
        const uint32_t up_ms = (uint32_t)(now / 1000ull);
        /* RELIEF. When the verdict drops from a real finding back to quiet,
         * the keeper celebrates for a few seconds - the device noticing the
         * all-clear is worth a face of its own. */
        static uint8_t s_last_verdict;
        static uint32_t s_relief_until;
        if (h.worst_state == 0u && s_last_verdict >= 2u) {
            s_relief_until = up_ms + PH_MOOD_RELIEF_MS;
        }
        s_last_verdict = h.worst_state;
        ph_mood_t base = ph_mood_of(watching, s_fence_ok, h.worst_state, up_ms);
        if (base == PH_MOOD_CALM && up_ms < s_relief_until) {
            base = PH_MOOD_CHEER_A;
        } else if (base == PH_MOOD_CALM && now < s_hello_until_us) {
            base = PH_MOOD_HAPPY;
        }
        h.mood = (uint8_t)ph_mood_frame(base, up_ms);
    }

    static char plain[64];
    if (!psg_headline(&s_sight, filter, now, plain, sizeof(plain))) {
        psv_report_t sv;
        psv_summarise(&s_survey, now, &sv);
        if (!psv_line(&sv, 0, plain, sizeof(plain))) {
            snprintf(plain, sizeof(plain), "nothing found yet");
        }
    }
    if (first_look) {
        snprintf(plain, sizeof(plain), "first look: %u of %u done", first_done, first_total);
    }
    if (attack_stopped) {
        const psg_item_t *w0 = psg_worst(&s_sight, filter);
        if (w0) {
            char q[16];
            dur_str(attack_quiet, q, sizeof q);
            /* 35 characters at the smallest step: the name gives way to the
             * duration, which is the new fact on the line. */
            const int room = 35 - 8 - (int)strlen(q);
            snprintf(plain, sizeof(plain), "%.*s, quiet %s", room > 8 ? room : 8, w0->name, q);
        }
    }
    h.plain = plain;

    /* THE KEEPER'S SECOND LINE: WHAT TO DO.
     *
     * The front page named the thing and stopped, which leaves somebody
     * holding a device that has just said "an evil twin" with no idea
     * whether to run. The device's own state still comes first - a fence it
     * cannot vouch for, or a ring that is paused - then the room. */
    {
        const psg_item_t *worst = psg_worst(&s_sight, filter);
        static char say2[40];
        if (!s_fence_ok) {
            snprintf(say2, sizeof(say2), "receive-only not proven");
        } else if (!s_tower_on && s_tower.n) {
            snprintf(say2, sizeof(say2), "tap me to start watching");
        } else if (worst && (worst - s_sight.it) < (int)PSG_MAX &&
                   s_item_drill[worst - s_sight.it]) {
            snprintf(say2, sizeof(say2), "this is a drill - all is well");
        } else if (first_look) {
            snprintf(say2, sizeof(say2), "give me a minute");
        } else if (attack_stopped) {
            snprintf(say2, sizeof(say2), "press the middle to clear");
        } else if (worst) {
            snprintf(say2, sizeof(say2), "%s", ph_todo_for(worst->cat));
        } else if (sum.latched_index >= 0) {
            snprintf(say2, sizeof(say2), "%s", sub);
        } else if (s_sight.n) {
            snprintf(say2, sizeof(say2), "tap me for more");
        } else {
            snprintf(say2, sizeof(say2), "nothing found nearby");
        }
        h.sub = say2;

        /* One quiet line of what was found - only what was found. */
        static char counts[64];
        counts[0] = '\0';
        static const pcat_cat_t k_order[6] = {
            PCAT_ATTACK, PCAT_TRACKER, PCAT_CAMERA,
            PCAT_DRONE, PCAT_TOOL, PCAT_LEAK,
        };
        unsigned shown = 0;
        for (unsigned i = 0; i < 6 && shown < 3u; i++) {
            const unsigned c = psg_count(&s_sight, k_order[i], filter);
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
        h.counts = counts;
    }

    pharos_hud_home(&h);
    pharos_bsp_display_unlock();
}

/* Paint the browse card for wherever the cursor is. */
/* Set when a drawer paint could not get the display; the next frame retries,
 * so the glass never keeps an old page while touches act on the new one. */
static bool s_browse_dirty;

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
        snprintf(kick[k], sizeof kick[k], "%s - %s", nm, ph_domain_name(dom));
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

/* Run the pending intent. Called from the UI task only. */
/* Requests filed by other tasks (the console). Applied here, on the UI task,
 * so lens switching stays single-threaded - and so Wi-Fi initialisation never
 * runs on the REPL's small stack. */
static void request_apply(void)
{
    if (s_req_stop) {
        s_req_stop = false;
        lens_halt();
        s_view = VIEW_BROWSE;
        paint_browse();
        return;
    }
    if (s_req_lens[0] == '\0') {
        return;
    }
    char id[32];
    strncpy(id, s_req_lens, sizeof(id) - 1);
    id[sizeof(id) - 1] = '\0';
    s_req_lens[0] = '\0';

    if (lens_switch(id)) {
        /* CHOOSING A LENS BY HAND STOPS THE ROTATION.
         *
         * Same rule as tapping a dot on the ring, and for the same reason:
         * somebody who asked for Roster did not ask to be moved off it six
         * seconds later. The console path was missing it, which made `lens`
         * effectively unusable while the watchtower was running - the tower
         * simply took the radio back at the next turn, and every attempt to
         * inspect a lens over USB landed on whatever was next in the rota. */
        s_tower_on = false;
        s_tower_pending = NULL;
        s_view = VIEW_LIVE;
        s_stop = -1;             /* not a place: no borrowed caption  */
        s_browse_tools = false;
        for (unsigned i = 0; i < s_order_n; i++) {
            if (s_order[i] && strcmp(s_order[i]->id, id) == 0) {
                s_cursor = i;
                break;
            }
        }
        ESP_LOGI(TAG, "console started %s (rotation paused)", id);
    } else {
        ESP_LOGW(TAG, "console could not start %s", id);
    }
}

/* Filed from LVGL's task. Record and return - see pharos_hud.h. */
static void hud_home_cb(unsigned dot)
{
    s_home_tap = (int)dot;
}

/* Filed from LVGL's task. Record and return - see pharos_hud.h. */
static void hud_row_cb(unsigned row_on_page)
{
    s_row_pending = (int)row_on_page;
}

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
    s_home_sel = (unsigned)want;
    s_stop = -1;
    home_open(s_home_map[want]);
}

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

static unsigned story_shown(int16_t *idx, unsigned cap)
{
    if (!s_story_drawn_ok) {
        return story_order(idx, cap);
    }
    const unsigned n = s_story_drawn_n < cap ? s_story_drawn_n : cap;
    memcpy(idx, s_story_drawn, n * sizeof(idx[0]));
    return n;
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
    if (want >= 0 && s_view == VIEW_FAMILY) {
        family_open(s_fam_page * PHAROS_HUD_ROWS + (unsigned)want);
        return;
    }
    if (want >= 0 && s_view == VIEW_QUICK && s_quick_page == 1u) {
        /* No speaker, or the alarm muted: the row says so, and a tap must
         * not flip a setting the glass cannot show. */
        if (want == 0 && pharos_audio_present() && pharos_audio_enabled()) {
            pharos_theme_voice_toggle();
            if (pharos_theme_voice()) {
                voice(PHAROS_VOICE_HELLO); /* so the tap is heard */
            }
        }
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
        case 1:     /* sound: on <-> quiet for an hour */
            s_quiet_until_us = quiet_now() ? 0 : (uint64_t)esp_timer_get_time() + QUIET_US;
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
        const unsigned at = s_story_page * PHAROS_HUD_ROWS + (unsigned)want;
        if (at < n) {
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

static void paint_guide(void)
{
    if (!pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
        s_paint_misses++;
        return;
    }
    s_paints++;
    pharos_hud_create();
    theme_sync();
    batt_apply();
    {
        /* A copy, so the narrating keeper can be animated without the table
         * ceasing to be const. */
        struct pharos_hud_guide g = k_guide[s_guide_step < GUIDE_STEPS ? s_guide_step : 0];
        g.mood = (uint8_t)ph_mood_frame((ph_mood_t)g.mood,
                                        (uint32_t)(esp_timer_get_time() / 1000));
        pharos_hud_guide(&g);
    }
    pharos_bsp_display_unlock();
}

/* Remembered so it appears once and never nags. Replayable forever with the
 * `guide` command, which is also what somebody handing the device to a
 * colleague wants. */
static bool guide_seen(void)
{
    nvs_handle_t h;
    if (nvs_open("pharos", NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    uint8_t v = 0;
    const bool ok = (nvs_get_u8(h, "guide_seen", &v) == ESP_OK) && v;
    nvs_close(h);
    return ok;
}

static void guide_mark_seen(void)
{
    nvs_handle_t h;
    if (nvs_open("pharos", NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_u8(h, "guide_seen", 1);
    nvs_commit(h);
    nvs_close(h);
}

void pharos_ui_guide_start(void)
{
    s_guide_step = 0;
    s_view = VIEW_GUIDE;
}

/* HOME, PROPERLY. Setting VIEW_HOME alone left whatever lens was running
 * still holding the radio under a ring that said "not watching", and the
 * row position pointing at the place it came from. */
static void go_home(void)
{
    lens_halt();
    s_ring_paused_by_hand = false;
    s_tower_on = true;
    s_browse_tools = false;
    s_view = VIEW_HOME;
    s_stop = 0;
}

/* Left/right walk it, the centre finishes it. Returns true when the guide
 * consumed the press, which keeps every other view's handling untouched. */
static bool guide_nav(pharos_nav_t what)
{
    if (s_view != VIEW_GUIDE) {
        return false;
    }
    switch (what) {
    case PHAROS_NAV_NEXT:
        if (s_guide_step + 1u < GUIDE_STEPS) {
            s_guide_step++;
        } else {
            guide_mark_seen();
            go_home();
        }
        return true;
    case PHAROS_NAV_PREV:
        if (s_guide_step) {
            s_guide_step--;
        }
        return true;
    case PHAROS_NAV_SELECT:
    case PHAROS_NAV_HOME:
    case PHAROS_NAV_DETAIL:
    default:
        /* Anything else leaves. Somebody who already knows the device should
         * not have to walk nine screens to get out of the tutorial. */
        guide_mark_seen();
        go_home();
        return true;
    }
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
        snprintf(sum, sizeof sum, "%s - %u watching", k_word[worst > 3u ? 3u : worst],
                 watching);
    }
    (void)worst_band;
    const uint8_t mood = (uint8_t)ph_mood_frame(ph_mood_of(true, true, worst, UINT32_MAX),
                                                (uint32_t)(now / 1000ull));
    pharos_hud_story(k_modes[s_fam].title, sum, rows, k, s_fam_page, pages, mood,
                     pages > 1u ? (s_fam_page + 1u < pages ? "tap a row - more below"
                                                           : "tap a row - more above")
                                : "tap a row to open it");
    pharos_bsp_display_unlock();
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
            s_tower_on = true;
            s_browse_tools = false;
            s_view = VIEW_HOME;
            s_stop = 0;
            return;
        }
        if (k_modes[to].members) {
            /* A family page reads the watchtower, so the ring keeps turning
             * underneath it; whatever lens was open by hand is let go. */
            lens_halt();
            s_tower_on = true;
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

#define ITEM_LEVEL(it) ph_item_level((it).cat, (it).conf)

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

static void home_open(unsigned i);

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
    /* A thing newly named - a camera, a drone, somebody's hacking gear -
     * gets a small ta-da. Attacks and trackers have alarms of their own,
     * and a finding graded below the front page's own floor (a dev board,
     * a serial bridge: filed LOW on purpose, see pharos_survey_tool) gets
     * no fanfare for a thing the glass will not show. */
    if (fresh && ph_alert_passes(conf, PH_FILTER_DEFAULT) &&
        (cat == PCAT_CAMERA || cat == PCAT_DRONE || cat == PCAT_TOOL)) {
        voice(PHAROS_VOICE_FOUND);
    }
    static uint16_t s_item_gen[PSG_MAX];
    for (unsigned i = 0; i < s_sight.n; i++) {
        const psg_item_t *it = &s_sight.it[i];
        if (it->gen != s_item_gen[i]) {
            /* The book reused this slot for a different thing. */
            s_item_gen[i] = it->gen;
            s_item_src[i] = NULL;
        }
        const bool same = addr ? (it->has_addr && memcmp(it->addr, addr, 6) == 0)
                               : (!it->has_addr && strncmp(it->name, name, PSG_NAME - 1) == 0); /* as the book stores it */
        if (same) {
            if (!s_item_src[i]) s_item_src[i] = src;
            /* Noted while a drill is in effect: it is the drill's, and
             * says so for as long as it is on the glass. A real finding
             * noted outside one clears the mark. */
            s_item_drill[i] = drill_in_effect(now);
            break;
        }
    }
}

/* Stop a drill and take what it left off the glass: its findings are
 * acknowledged and the latches it raised are cleared. */
void pharos_ui_drill_stop(void)
{
    const uint64_t now = (uint64_t)esp_timer_get_time();
    s_drill_on = false;
    s_drill_have = false;
    s_drill_end_us = now;               /* still in effect while windows drain */
    s_drill_clear_us = now + 18000000ull;
    ESP_LOGW(TAG, "DRILL: stopped; its findings clear in 18 s, once the engines' "
                  "windows have drained");
}

static void drill_clear_now(void)
{
    bool any = false;
    for (unsigned i = 0; i < s_sight.n && i < PSG_MAX; i++) {
        if (s_item_drill[i]) {
            s_sight.it[i].acked = true;
            s_item_drill[i] = false;
            any = true;
        }
    }
    if (any) {
        ptw_acknowledge(&s_tower);
        s_voice_resync = true; /* the keeper does not cheer its own drill */
    }
    /* A drill's card still on the glass goes with it. */
    if (s_view == VIEW_ALERT || s_view == VIEW_ITEM) {
        s_item = -1;
        s_view = VIEW_HOME;
    }
    ESP_LOGW(TAG, "DRILL: over%s", any ? "; its findings are cleared" : "");
    if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
        pharos_hud_toast("drill over");
        pharos_bsp_display_unlock();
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
 * interruption live here, in one place, so the keeper's voice can ask "is
 * the alarm about to speak for this?" before it says anything itself. */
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
         * watch is SURE of does it. A possible one waits on the front page. */
        if (it->cat == PCAT_ATTACK && it->conf < PH_CONF_HIGH) {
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

/* EVERY WATCH WITH A LATCH, NOTED ONCE PER EPISODE AND DATED BY THE LATCH.
 *
 * Run from the main loop on every tick, after the tower has reported and
 * before alert_check: this used to live inside paint_home, so an attack
 * found while the glass showed a live face, a card or the story was never
 * written to the book and never alerted (found on the bench 2026-12-01).
 * The name carries the victim network when the watch knew it, and that
 * network's address keys the entry, so a flood that keeps raising its peak
 * is one entry that stays - not a card that pops back on every new high. */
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
        { "rf.rival",      "somebody else's radio" },
        { "mic.whisper",   "an inaudible tracker" },
    };
    static uint64_t s_noted_peak_us[sizeof(s_tower.w) / sizeof(s_tower.w[0])];
    static uint32_t s_noted_gen[sizeof(s_tower.w) / sizeof(s_tower.w[0])];
    static bool s_episode_closed[sizeof(s_tower.w) / sizeof(s_tower.w[0])];
    const uint64_t now = (uint64_t)esp_timer_get_time();
    for (unsigned wi = 0; wi < s_tower.n; wi++) {
        const ptw_watch_t *w = &s_tower.w[wi];
        /* AN EPISODE CLOSES WHEN THE AIR HAS BEEN QUIET, for a watch that
         * counts hostile frames; for the others only an acknowledgement
         * closes it (the entry's own acked flag). The next note after a
         * closed episode is a new one: announced again, dated afresh. */
        if (w->hostile_us && now > w->hostile_us &&
            now - w->hostile_us > ATTACK_QUIET_US) {
            s_episode_closed[wi] = true;
        }
        if (w->peak_state < PTW_ELEVATED ||
            (w->peak_us == s_noted_peak_us[wi] && s_watch_subject[wi].gen == s_noted_gen[wi])) {
            continue;
        }
        s_noted_peak_us[wi] = w->peak_us;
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
        const ph_conf_t c = (w->peak_state >= PTW_ALARM) ? PH_CONF_HIGH : PH_CONF_MED;
        char nm[PSG_NAME];
        const bool subj = s_watch_subject[wi].known;
        ph_attack_name(w->id, say, subj ? s_watch_subject[wi].ssid : NULL,
                       subj ? s_watch_subject[wi].channel : 0u, nm, sizeof nm);
        const uint8_t *addr = subj ? s_watch_subject[wi].addr : NULL;
        const int had = psg_find(&s_sight, PCAT_ATTACK, nm, addr);
        if (had >= 0 && (s_episode_closed[wi] || s_sight.it[had].acked)) {
            psg_reopen(&s_sight, had, w->peak_us);
            ESP_LOGI(TAG, "attack again: %s", nm);
        }
        s_episode_closed[wi] = false;
        sight_note(PCAT_ATTACK, c, nm, addr, w->peak_us, w->id);
    }
}

/* "I HAVE SEEN IT", for the ring and the book together - the middle press
 * on home, and the press on a card whose attack has stopped. */
static void findings_acknowledge(const char *toast)
{
    ptw_acknowledge(&s_tower);
    psg_acknowledge(&s_sight); /* the book too, or the headline stays */
    s_voice_resync = true;     /* the clear is not a change to sing   */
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
        /* The chime is the keeper's word on this one: whatever the home
         * face shows when the card leaves is already spoken for. */
        s_voice_resync = true;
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
    if (nav == PHAROS_NAV_SWIPE_NEXT) { nav = PHAROS_NAV_NEXT; swipe = true; }
    if (nav == PHAROS_NAV_SWIPE_PREV) { nav = PHAROS_NAV_PREV; swipe = true; }
    if (guide_nav(nav)) {
        return;
    }
    if (!s_order_n) {
        return;
    }

    if (s_view == VIEW_AWAY) {
        if (nav == PHAROS_NAV_SELECT || nav == PHAROS_NAV_DETAIL) {
            s_story_page = 0;
            s_view = VIEW_STORY;
        } else {
            s_view = s_away_back;
            if (s_view == VIEW_BROWSE) paint_browse();
        }
        return;
    }

    /* QUICK SETTINGS: a pull down from anywhere; up, a hold or a sideways
     * swipe puts them away and returns to where you were. */
    /* UNDER A CHECK, VERTICAL MEANS "MORE OF THIS": swipe up goes one step
     * in (who and what, then the numbers), swipe down comes one step back
     * out. The settings sheet pulls down from everywhere else. */
    if (nav == PHAROS_NAV_PULL_DOWN && s_view == VIEW_ADVICE) {
        s_view = VIEW_LIVE;
        return;
    }
    if (nav == PHAROS_NAV_PULL_DOWN && s_view == VIEW_DETAIL) {
        const pharos_lens_t *live = pharos_lens_active();
        s_who_page = 0;
        s_view = (live && ph_check_of(live->id)) ? VIEW_ADVICE : VIEW_LIVE;
        return;
    }
    if (nav == PHAROS_NAV_PUSH_UP &&
        (s_view == VIEW_LIVE || s_view == VIEW_ADVICE)) {
        nav = PHAROS_NAV_DETAIL;
    }
    if (s_view == VIEW_ADVICE) {
        /* WHO AND WHAT, behind a check. A tap turns its pages and then
         * goes on to the detector's own numbers; a swipe right, or the
         * left edge on the first page, is back. Hold falls through to
         * home like everywhere else. */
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
            if (nav == PHAROS_NAV_NEXT && swipe) {
                return; /* nothing lies to the right of a detail page */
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
        case PHAROS_NAV_HOME:
            break;
        default:
            s_view = VIEW_LIVE;
            return;
        }
    }
    if (nav == PHAROS_NAV_PULL_DOWN) {
        if (s_view != VIEW_QUICK) {
            s_quick_back = s_view;
            s_quick_page = 0;
            s_view = VIEW_QUICK;
        }
        return;
    }
    if (s_view == VIEW_QUICK) {
        /* THE STRIP TURNS THE PAGE - BUT WHICH STRIP. The sheet is drawn as
         * a story page, and a story page's top and bottom strips are its
         * page zones, PREV and NEXT; the ordinary bottom strip, DETAIL, is
         * hidden there. So page 2 answered the console and not a finger
         * (found in review). All three turn it now. */
        if (nav == PHAROS_NAV_DETAIL) {
            s_quick_page ^= 1u;
            return;
        }
        if (!swipe && (nav == PHAROS_NAV_NEXT || nav == PHAROS_NAV_PREV)) {
            /* Both strips wrap: two pages, and a strip under a hint that
             * says "more" must never be a tap that does nothing. */
            s_quick_page ^= 1u;
            return;
        }
        if (nav == PHAROS_NAV_PUSH_UP || nav == PHAROS_NAV_HOME || swipe) {
            s_view = s_quick_back;
            if (s_view == VIEW_BROWSE) paint_browse();
        }
        return;
    }
    if (nav == PHAROS_NAV_PUSH_UP) {
        return;
    }

    /* THE ALERT AND THE CARD. A press opens the whole story; a hold, or a
     * swipe, puts the operator back where they were. */
    if (s_view == VIEW_ALERT || s_view == VIEW_ITEM) {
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
            /* No frame clock for this watch: the old way - the story. */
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
        return;
    }
    /* TECHNICAL DETAILS: the edges and the strips turn pages; a hold, or a
     * press past the last page, goes back to the card. */
    if (s_view == VIEW_TECH) {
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
    if (s_view == VIEW_STORY) {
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

    /* THE RING IS NOT A LIST. Left and right step the ring's own selection,
     * the centre opens whatever is selected, and the bottom strip is what
     * takes somebody out to the old one-lens-at-a-time browser. */
    /* ALONG THE ROW. From home, from a place's live face, and - by swipe
     * only - from the drawer, whose edges step its own list. */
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
            return;
        }
    }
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
        return;
    }

    if (s_view == VIEW_FAMILY) {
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

    if (s_view == VIEW_HOME) {
        switch (nav) {
        case PHAROS_NAV_SELECT: {
            /* A press in the middle of the ring, with something remembered,
             * means "I have seen it". Only a person can clear a latched
             * finding - time passing is not somebody having looked. */
            const uint64_t now = (uint64_t)esp_timer_get_time();
            ptw_summary_t ack;
            ptw_summarise(&s_tower, now, &ack);
            const bool pending = ack.latched_index >= 0 ||
                                 psg_unacked(&s_sight, PCAT_ATTACK, PH_FILTER_DEFAULT);
            /* Refused only while something is still hot (hostile frames
             * arriving, or a watch with no frame clock live above
             * ELEVATED): a reading that merely has not aged out yet is not
             * an attack in progress, and it used to hold the clear hostage
             * for a lap. */
            if (pending && !tower_still_hot(now)) {
                findings_acknowledge("acknowledged");
                return;
            }
            /* A paused ring: the middle starts it again, which is what the
             * keeper's own line says to do. */
            if (!s_tower_on) {
                s_tower_on = true;
                return;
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
            /* Already home. A hold opens the ring's own settings.
             *
             * It used to toggle the rotation, silently - so a stray long-press
             * could stop the device watching with nothing on screen to say it
             * had happened. That is a bad thing for a monitor to be able to do
             * by accident. The pause is still available, as a labelled row on
             * the page this now opens. */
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

    switch (nav) {
    case PHAROS_NAV_ACTION: {
        const pharos_lens_t *live = pharos_lens_active();
        if (s_view == VIEW_LIVE && live && live->on_select) {
            live->on_select();
        }
        return;
    }
    case PHAROS_NAV_DETAIL: {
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
        return;
    }
    case PHAROS_NAV_NEXT:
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
            return;
        }
        if (s_view == VIEW_BROWSE && !s_browse_tools) {
            s_mode_cursor = (s_mode_cursor + 1u) % UI_MODE_N;
            paint_browse();
            return;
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
        break;
    case PHAROS_NAV_PREV:
        if (s_view == VIEW_DETAIL || s_view == VIEW_OPENED) {
            if (s_detail_page) {
                s_detail_page--;
            }
            s_detail_cursor = s_detail_page * PHAROS_HUD_ROWS;
            return;
        }
        if (s_view == VIEW_BROWSE && !s_browse_tools) {
            s_mode_cursor = (s_mode_cursor + UI_MODE_N - 1u) % UI_MODE_N;
            paint_browse();
            return;
        }
        if (s_view == VIEW_BROWSE && s_browse_tools) {
            const unsigned per = PHAROS_HUD_ROWS;
            const unsigned pages = (s_order_n + per - 1u) / per;
            s_cursor = (((s_cursor % s_order_n) / per + pages - 1u) % pages) * per;
        } else if (s_view != VIEW_LIVE) {
            s_cursor = (s_cursor + s_order_n - 1u) % s_order_n;
        }
        break;
    case PHAROS_NAV_SELECT: {
        if (s_view == VIEW_OPENED) {
            s_view = VIEW_DETAIL; /* close it again */
            s_detail_page = 0;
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
                s_tower_on = true;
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
            return;
        }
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
        return;
    }
    case PHAROS_NAV_HOME:
    default:
        if (s_view == VIEW_OPENED) {
            s_view = VIEW_DETAIL;
            s_detail_page = 0;
            return;
        }
        if (s_view == VIEW_DETAIL) {
            s_view = VIEW_LIVE; /* one step back, not all the way out */
            return;
        }
        /* TOOLS IS A DRAWER, SO BACK CLOSES THE DRAWER FIRST.
         *
         * Somebody who stepped into the full detector list to look at one
         * thing meant to come back to the five choices, not to be thrown out
         * to the ring - and being thrown out is how a list you went into
         * deliberately starts feeling like somewhere you got lost. */
        /* Back climbs one level: a member opened from a family returns to
         * the family page, not all the way home. */
        if (s_view == VIEW_LIVE && s_stop > 0 && (unsigned)s_stop < UI_MODE_N &&
            k_modes[s_stop].members) {
            go_stop(s_stop, 1);
            return;
        }
        /* The drawer is one of the five places now, so a hold out of it
         * goes home like a hold out of any other. */
        s_browse_tools = false;
        /* Out of a lens goes back to the RING, not to the one-at-a-time
         * browser: the ring is where somebody can see everything, so it is
         * where "back" should land. The rotation picks up again by itself. */
        lens_halt();
        s_tower_on = true;
        s_view = VIEW_HOME;
        s_stop = 0;
        ESP_LOGI(TAG, "stopped; back to the watchtower");
        return;
    }

    /* NEXT/PREV: stepping the list stops whatever is running, so the reading
     * on screen always belongs to the lens named above it. */
    if (s_view == VIEW_LIVE) {
        lens_halt();
        s_view = VIEW_BROWSE;
    }
    paint_browse();
}

/* The board exposes no user buttons (BSP_CAPS_BUTTONS is 0); the two on the
 * side are RESET and BOOT. BOOT is GPIO0 and readable, so it becomes a
 * physical control - useful with gloves, in a pocket, or if the touch
 * controller is dead, which is a real case on this board. */
#define PHAROS_BOOT_GPIO 0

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

/* How many events went to the active lens, and how many more were overheard
 * by lenses that were not holding the radio. Read by the `air` console word. */
static pharos_fan_stats_t s_fan;
static uint32_t s_fan_pass_us_max;
static volatile uint32_t s_rx_stack_min;

uint32_t pharos_ui_rx_stack_min(void) { return s_rx_stack_min; }

void pharos_ui_fan_stats(uint32_t *events, uint32_t *overheard, uint32_t *pass_us_max)
{
    if (events) *events = s_fan.events;
    if (overheard) *overheard = s_fan.overheard;
    if (pass_us_max) *pass_us_max = s_fan_pass_us_max;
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
}

unsigned pharos_ui_pump(void)
{
    /* Held for the whole drain: the lens, its ingest ring and the state
     * on_event writes into must all still belong to the same lens when we
     * finish. A short timeout keeps the analytics task responsive while a
     * switch is in progress rather than piling up behind it. */
    if (!s_lens_mtx || xSemaphoreTake(s_lens_mtx, pdMS_TO_TICKS(20)) != pdTRUE) {
        return 0;
    }
    unsigned n = 0;
    const uint64_t pass_t0 = (uint64_t)esp_timer_get_time();
    const pharos_lens_t *lens = pharos_lens_active();
    if (lens && lens->ingest && lens->on_event) {
        /* Both rings, on this core, under ONE budget - so a lens that listens
         * to two radios cannot starve the loop twice over. See ingest_aux. */
        /* The lens' own ring, its optional second one, and the radio's dwell
         * ring - which has its own producer (the hop task) and therefore its
         * own ring. See pharos_radio_dwell_bus(). */
        struct pharos_bus *buses[3] = {
            lens->ingest(),
            lens->ingest_aux ? lens->ingest_aux() : NULL,
            (struct pharos_bus *)pharos_radio_dwell_bus(),
        };
        for (unsigned b = 0; b < 3; b++) {
            if (!buses[b]) {
                continue;
            }
            pharos_event_t ev;
            /* Bounded per call so one very busy lens cannot starve the loop.
             * Each event goes to the lens holding the radio, as always, and
             * then to every armed watch that asked to overhear its class. */
            while (n < 256 && pharos_bus_pop((pharos_bus_t *)buses[b], &ev)) {
                pharos_fan_deliver(&ev, lens, &s_fan);
                n++;
            }
        }
    }
    /* The drill's frames, if one is playing: the same fan-out as a frame
     * off the air, to the lens holding the radio and to every listener. */
    if (s_drill_ready) {
        pharos_event_t ev;
        const pharos_lens_t *act = (lens && lens->on_event) ? lens : NULL;
        while (n < 256 && pharos_bus_pop(&s_drill_bus, &ev)) {
            pharos_fan_deliver(&ev, act, &s_fan);
            n++;
        }
    }
    /* JUDGE THE LISTENERS THAT ARE NOT HOLDING THE RADIO, four times a
     * second. They have been handed the frames; this is what turns that
     * into a verdict the ring can read while another lens is on the glass.
     * Here, on the task that feeds them, so an engine still has one writer. */
    {
        static uint64_t s_judged_us;
        if (pass_t0 - s_judged_us >= 250000ull) {
            s_judged_us = pass_t0;
            const pharos_lens_t *ls[PHAROS_LISTEN_MAX];
            const unsigned ln = pharos_lens_listeners(ls, PHAROS_LISTEN_MAX);
            for (unsigned i = 0; i < ln; i++) {
                if (ls[i] != lens && ls[i]->on_judge) {
                    ls[i]->on_judge(pass_t0);
                }
            }
        }
    }
    if (n) {
        const uint32_t us = (uint32_t)((uint64_t)esp_timer_get_time() - pass_t0);
        if (us > s_fan_pass_us_max) {
            s_fan_pass_us_max = us;
        }
    }
    xSemaphoreGive(s_lens_mtx);
    return n;
}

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

static bool lens_switch(const char *id)
{
    if (!s_lens_mtx) {
        return false;
    }
    xSemaphoreTake(s_lens_mtx, portMAX_DELAY);
    const bool ok = pharos_lens_activate(id);
    xSemaphoreGive(s_lens_mtx);
    if (ok && !s_tower_switching && s_tower_on) {
        s_tower_on = false;
        s_tower_pending = NULL;
        ESP_LOGI(TAG, "watchtower: paused - %s was chosen by hand", id);
    }
    return ok;
}

static void lens_halt(void)
{
    if (!s_lens_mtx) {
        return;
    }
    xSemaphoreTake(s_lens_mtx, portMAX_DELAY);
    pharos_lens_deactivate();
    xSemaphoreGive(s_lens_mtx);
}

static void analytics_task(void *arg)
{
    (void)arg;
    s_analytics_run = true;
    while (s_analytics_run) {
        /* The least stack this task has ever had left: it now judges as
         * well as feeds, and the number belongs on the bench, not in a
         * guess. Read by `air`. */
        s_rx_stack_min = (uint32_t)uxTaskGetStackHighWaterMark(NULL);
        const unsigned n = pharos_ui_pump();
        /* Sleep a little longer when idle, stay hot under load. */
        vTaskDelay(pdMS_TO_TICKS(n ? 2 : 10));
    }
    vTaskDelete(NULL);
}

/* Is a lens safe to auto-launch given the fence state? A lens that holds any
 * radio capability is gated behind a clean fence. */
static bool lens_launchable(const pharos_lens_t *l)
{
    if (s_fence_ok) {
        return true;
    }
    const pharos_caps_t radio =
        PHAROS_CAP_WIFI_RX | PHAROS_CAP_WIFI_CHAN | PHAROS_CAP_BLE_SCAN;
    return (l->caps & radio) == 0;
}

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

static void alarm_pump(const pharos_lens_t *active,
                       const struct pharos_lens_display *d)
{
    if (!active || !d || !d->has_score) {
        return;
    }
    /* The band the score falls in, using the same thresholds the face colours
     * by, so what is heard and what is seen can never disagree. */
    uint8_t band;
    if (d->score >= 75)      band = 4;
    else if (d->score >= 60) band = 3;
    else if (d->score >= 40) band = 2;
    else if (d->score >= 20) band = 1;
    else                     band = 0;

    if (strcmp(s_alarm_lens, active->id) != 0) {
        /* New lens: adopt its current band silently. */
        strncpy(s_alarm_lens, active->id, sizeof(s_alarm_lens) - 1);
        s_alarm_lens[sizeof(s_alarm_lens) - 1] = '\0';
        s_alarm_band = band;
        return;
    }
    if (band > s_alarm_band) {
        chime(pharos_audio_alert_for_band(band));
    } else if (band == 0 && s_alarm_band >= 2) {
        chime(PHAROS_ALERT_CLEAR);
    }
    s_alarm_band = band;
}

/* Pull one page of the active lens' own rows and put them on the glass.
 *
 * The lens fills rows by absolute index and the HUD does the slicing, so a
 * lens never has to know how tall the screen is. The row count is discovered
 * by asking one past the end - lists here are tens of entries, not thousands,
 * and a lens that would rather not be asked simply leaves ->row NULL. */
/* The lens' name in capitals, in a static buffer - the HUD copies it. */
static const char *lens_caps(const pharos_lens_t *active)
{
    static char name[16];
    unsigned k = 0;
    if (active) {
        for (; active->name[k] && k < sizeof(name) - 1; k++) {
            const char c = active->name[k];
            name[k] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
        }
    }
    name[k] = '\0';
    return name;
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
    }
}

/* ---- the survey hooks; see pharos_survey_hook.h ---- */

/* One accelerometer sample per UI tick - about 20 Hz, which is a dozen samples
 * per footfall at ordinary walking cadence. Cheap: one 6-byte I2C read. */
static void motion_pump(void)
{
    if (!s_motion.present) {
        return;
    }
    int32_t x = 0, y = 0, z = 0;
    if (pharos_bsp_imu_read(&x, &y, &z)) {
        pm_observe(&s_motion, x, y, z, (uint64_t)esp_timer_get_time());
    }
}

bool pharos_ui_motion(uint8_t *state, uint32_t *steps, uint32_t *still_for_s)
{
    pm_verdict_t v;
    pm_evaluate(&s_motion, (uint64_t)esp_timer_get_time(), &v);
    if (state)       *state = (uint8_t)v.state;
    if (steps)       *steps = v.steps;
    if (still_for_s) *still_for_s = v.still_for_s;
    return v.present;
}

bool pharos_ui_has_travelled(uint32_t since_steps)
{
    return pm_has_travelled(&s_motion, since_steps);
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

static void ring_save(void)
{
    nvs_handle_t h;
    if (nvs_open("pharos", NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    uint16_t armed = 0;
    uint8_t period[PTW_MAX_WATCHES];
    memset(period, 1, sizeof(period));
    for (unsigned i = 0; i < s_tower.n && i < 16u; i++) {
        if (s_tower.w[i].armed) {
            armed |= (uint16_t)(1u << i);
        }
        period[i] = s_tower.w[i].period ? s_tower.w[i].period : 1u;
    }
    nvs_set_u8(h, "ring_ver", RING_NVS_VERSION);
    nvs_set_u8(h, "ring_n", (uint8_t)s_tower.n);
    nvs_set_u16(h, "ring_on", armed);
    nvs_set_blob(h, "ring_per", period, sizeof(period));
    nvs_commit(h);
    nvs_close(h);
}

static void ring_load(void)
{
    nvs_handle_t h;
    if (nvs_open("pharos", NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    uint8_t ver = 0, n = 0;
    uint16_t armed = 0;
    const esp_err_t vr = nvs_get_u8(h, "ring_ver", &ver);
    ESP_LOGI(TAG, "ring: stored version %u (want %u), %s", (unsigned)ver,
             (unsigned)RING_NVS_VERSION,
             (vr == ESP_OK) ? "present" : "absent");
    if (vr != ESP_OK || ver != RING_NVS_VERSION ||
        nvs_get_u8(h, "ring_n", &n) != ESP_OK || n != (uint8_t)s_tower.n ||
        nvs_get_u16(h, "ring_on", &armed) != ESP_OK) {
        /* A ring of a different shape than the one saved: the positions no
         * longer mean the same watches, so the saved choice is discarded
         * rather than applied to the wrong ones. */
        nvs_close(h);
        return;
    }
    uint8_t period[PTW_MAX_WATCHES];
    size_t len = sizeof(period);
    if (nvs_get_blob(h, "ring_per", period, &len) == ESP_OK &&
        len == sizeof(period)) {
        for (unsigned i = 0; i < s_tower.n; i++) {
            ptw_set_period(&s_tower, i, period[i]);
        }
    }
    for (unsigned i = 0; i < s_tower.n && i < 16u; i++) {
        /* set_armed refuses to empty the ring, so a corrupt all-zero bitmap
         * cannot leave the device watching nothing. */
        ptw_set_armed(&s_tower, i, (armed & (1u << i)) != 0u);
    }
    nvs_close(h);
    ESP_LOGI(TAG, "watchtower: restored ring (%ums a lap)",
             (unsigned)ptw_lap_ms(&s_tower));
}

unsigned pharos_ui_ring_count(void) { return s_tower.n; }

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

uint32_t pharos_ui_ring_lap_ms(void) { return ptw_lap_ms(&s_tower); }
bool pharos_ui_ring_running(void) { return s_tower_on; }

void pharos_ui_ring_set_running(bool on)
{
    s_ring_paused_by_hand = !on; /* a deliberate pause is not timed out */
    s_tower_on = on;
    if (!on) {
        lens_halt();
    }
    ESP_LOGI(TAG, "watchtower %s", on ? "running" : "paused");
}

void pharos_ui_ring_reset(void)
{
    nvs_handle_t h;
    if (nvs_open("pharos", NVS_READWRITE, &h) == ESP_OK) {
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

/* Apply a theme change wherever the paint loop next happens to be.
 *
 * The lens that changes the theme runs on this task but must not reach into
 * the HUD - a settings screen knowing how to rebuild the face is the kind of
 * coupling that means the NEXT settings screen has to know it too. So the
 * lens moves a number, and the one place that owns the face notices. */
static void theme_sync(void)
{
    /* The keeper is part of the look too: switching it rebuilds the face
     * the same way a theme does, so every cached image goes. */
    static unsigned seen = (unsigned)-1;
    const unsigned now = pharos_theme_index() | (pharos_theme_keeper() << 8);
    if (seen == now) {
        return;
    }
    const bool first = (seen == (unsigned)-1);
    seen = now;
    if (!first) {
        /* The browse card is painted on view entry rather than per frame, and
         * a theme can only be changed from a lens' detail page, so by the time
         * anyone gets back to BROWSE it has been repainted anyway. */
        pharos_hud_rebuild();
        /* And nothing the teardown raised is a real intent. Tearing the face
         * down and building it again is not a thing a finger did. */
        s_nav_pending = -1;
        s_row_pending = -1;
    }
}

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
            ptw_report(&s_tower, live->id, st, d.score, d.ceiling, now);
            if (d.hostile_us) {
                ptw_hostile(&s_tower, live->id, d.hostile_us);
            }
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
             * keep coming (Watch does); that hold is not capped, because
             * walking away from an attack in progress is the one thing the
             * ring must never do, and it ends by itself when the frames
             * stop. */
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
                struct pharos_lens_display d;
                memset(&d, 0, sizeof(d));
                if (!l->display(&d)) {
                    continue;
                }
                const ptw_state_t st = tower_state_of(&d);
                ptw_report(&s_tower, l->id, st, d.score, d.ceiling, now);
                if (d.hostile_us) {
                    ptw_hostile(&s_tower, l->id, d.hostile_us);
                }
                const int wi = ptw_find(&s_tower, l->id);
                if (wi >= 0) {
                    snprintf(s_watch_band[wi], sizeof s_watch_band[wi], "%s",
                             d.band[0] ? d.band : "listening");
                    subject_capture(wi, &d, st);
                }
                /* It wants the radio: evidence is arriving and only time on
                 * the channel can confirm it. */
                if (d.hold && !wants_radio) {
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
        return;
    }

    /* A background watch asked for the radio. Within the grab budget, it
     * gets it - with the channel its own verdict names, which is the
     * network's, not merely where the frames were heard. */
    if (wants_radio && ptw_grab_allowed(&s_grabs, now) &&
        ptw_preempt(&s_tower, wants_radio->id, now)) {
        ptw_grab_note(&s_grabs, now);
        if (wants_channel) {
            pharos_lens_hint_channel(wants_channel);
        }
        ESP_LOGW(TAG, "%s heard something under %s: it takes the radio (ch%u)",
                 wants_radio->id, live ? live->id : "nobody", (unsigned)wants_channel);
        s_tower_pending = wants_radio->id;
        return;
    }

    /* THE RADIO HEARD DISCONNECTS AND THE WATCH THAT JUDGES THEM IS NOT
     * LISTENING. Six of the seven default watches discard such frames, so a
     * flood that began during their turn used to wait for Watch's slice -
     * up to thirty seconds. The receive callback counts them whoever holds
     * the radio; a burst hands Watch the radio now, with the channel it was
     * heard on, and Watch camps there at once. Once per fifteen seconds, so
     * a flood that Watch has already judged quiet cannot bounce the ring. */
    {
        pharos_disconnect_tally_t t;
        pharos_radio_disconnects(&t);
        if (ptw_disconnect_trigger(t.recent, t.last_us, now, ptw_grab_last(&s_grabs)) &&
            ptw_grab_allowed(&s_grabs, now) &&
            (!live || strcmp(live->id, "wifi.watch") != 0)) {
            ptw_grab_note(&s_grabs, now);
            if (ptw_preempt(&s_tower, "wifi.watch", now)) {
                pharos_lens_hint_channel(t.channel);
                ESP_LOGW(TAG, "%u disconnects on ch%u: Watch takes the radio",
                         (unsigned)t.recent, (unsigned)t.channel);
                s_tower_pending = "wifi.watch";
                return;
            }
        }
    }

    bool changed = false;
    const int who = ptw_turn(&s_tower, now, hold, &changed);
    if (who < 0 || !changed) {
        return;
    }
    if (live && strcmp(live->id, s_tower.w[who].id) == 0) {
        return;
    }
    s_tower_pending = s_tower.w[who].id;
}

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
    static const uint32_t k_rgb[4] = { PS_GOOD, PS_WARN, PS_HIGH, PS_BAD };
    struct pharos_hud_story_row rows[PHAROS_HUD_ROWS];
    memset(rows, 0, sizeof(rows));
    static char ages[PHAROS_HUD_ROWS][16];
    unsigned k = 0;
    for (; k < PHAROS_HUD_ROWS; k++) {
        const unsigned at = s_story_page * PHAROS_HUD_ROWS + k;
        if (at >= n) {
            break;
        }
        const int e = idx[at];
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
    }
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
        snprintf(sum, sizeof(sum), "%u found - newest %s", n, newest);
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
        snprintf(when, sizeof(when), "seen %s - %s certainty", a1,
                 ph_conf_name((ph_conf_t)it->conf));
    } else {
        snprintf(when, sizeof(when), "first %s, last %s - %s",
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
                voice(PHAROS_VOICE_CHEER);
            }
            s_card_live = live ? 1 : 0;
            if (live) {
                snprintf(kicker, sizeof(kicker), "ATTACK - LIVE");
                snprintf(when, sizeof(when), "still going - started %s", a1);
                hint = "tap me: who is doing it";
            } else {
                const uint64_t h = s_tower.w[wi].hostile_us;
                const unsigned lasted = (h > it->first_us)
                                            ? (unsigned)((h - it->first_us) / 1000000ull) : 0u;
                static char dur[16], quiet[16];
                dur_str(lasted, dur, sizeof dur);
                dur_str(attack_quiet_s(wi, now), quiet, sizeof quiet);
                snprintf(kicker, sizeof(kicker), "STOPPED");
                snprintf(when, sizeof(when), "quiet %s - lasted %s", quiet, dur);
                explain = "The attack has stopped. It may come back, so stay "
                          "off this network a while. Tap me to clear.";
                hint = "tap me to clear";
                rgb = PS_WARN;
                mood_lv = 1u;
            }
        }
    }
    /* A drill's finding says so, on the pill and under the text, whatever
     * state it is in: the words above are the real ones - that is what is
     * being tested - but nobody may read this card as the room. */
    if (s_item >= 0 && s_item < (int)PSG_MAX && s_item_drill[s_item]) {
        static char dk[32];
        snprintf(dk, sizeof(dk), "DRILL - %.20s", kicker);
        snprintf(kicker, sizeof(kicker), "%s", dk);
        hint = "this is only a drill";
    }
    struct pharos_hud_card c = {
        .kicker = kicker,
        .rgb = rgb,
        .glyph = ph_glyph_of_category(it->cat, it->name),
        .prop = (uint8_t)ph_prop_of(it->cat, it->name),
        .title = it->name,
        .when = when,
        .explain = explain,
        .hint = hint,
        .mood = (uint8_t)ph_mood_frame(ph_mood_of(true, true, mood_lv, UINT32_MAX),
                                       (uint32_t)(now / 1000ull)),
    };
    pharos_hud_card(&c);
    pharos_hud_pager(-1);
    pharos_bsp_display_unlock();
}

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
                    "%02X:%02X:%02X:%02X:%02X:%02X - %s",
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
    n = fact_add(n, "HOW SURE", UI_DIM_RGB, "%s certainty - %s",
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
                n > PHAROS_HUD_ROWS ? "tap for more - swipe right: back"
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
        n = fact_add(n, "RIGHT NOW", UI_DIM_RGB, "listening - no verdict yet");
    } else if (d->has_score) {
        n = fact_add(n, "HOW SURE", hot, "%s - %u of a possible %u",
                     d->band[0] ? d->band : ph_verdict_word(lv),
                     (unsigned)d->score, (unsigned)d->ceiling);
    } else {
        n = fact_add(n, "RIGHT NOW", hot, "%s%s%s", d->big,
                     (d->big[0] && d->band[0]) ? " - " : "", d->band);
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
    n = fact_add(n, "CHECKED BY", UI_DIM_RGB, "%s - %s", l->name,
                 l->purpose ? l->purpose : l->summary);
    if (check_paused_others(l)) {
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
        snprintf(dk, sizeof(dk), "DRILL - %.28s", kicker);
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
    snprintf(when, sizeof(when), "%s", say[(unsigned)(now / 3000000ull) % says]);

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
    struct pharos_hud_card c = {
        .kicker = kicker,
        .rgb = k_rgb[lv],
        .glyph = ph_glyph_of(active->id),
        .prop = ck ? ck->prop : (uint8_t)PH_PROP_NONE,
        .title = title,
        .when = when,
        .explain = explain,
        .hint = hint,
        .action = action,
        .mood = (uint8_t)ph_mood_frame(
            ph_mood_of(true, s_fence_ok, (lv <= 3u) ? lv : 0u, UINT32_MAX),
            (uint32_t)(now / 1000ull)),
    };
    pharos_hud_card(&c);
    /* Where it sits among the places, when it is one of them. */
    pharos_hud_pager(pager_at());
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

/* THE PULL-DOWN. Four big cards on the row zones - tap one to change it -
 * and the battery in the line under the title. */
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
    static char v_bright[16], v_sound[24], v_saver[24], v_keeper[16], v_voice[24], sum[40];
    snprintf(v_bright, sizeof v_bright, "%u%%", (unsigned)pharos_theme_brightness());
    if (!pharos_audio_present()) {
        snprintf(v_sound, sizeof v_sound, "no speaker");
    } else if (!pharos_audio_enabled()) {
        /* The lasting mute (System lens, console `alarm off`) - a different
         * switch from the quiet hour, and the page must not read "on" over
         * it (found in review). */
        snprintf(v_sound, sizeof v_sound, "muted - see System");
    } else if (quiet_now()) {
        const uint64_t t = (uint64_t)esp_timer_get_time();
        const uint64_t left = (s_quiet_until_us > t ? s_quiet_until_us - t : 0u) / 60000000ull;
        snprintf(v_sound, sizeof v_sound, "quiet, %um left", (unsigned)left + 1u);
    } else {
        snprintf(v_sound, sizeof v_sound, "on");
    }
    snprintf(v_saver, sizeof v_saver, "%s",
             pharos_theme_saver() ? "dims after a minute" : "off - always on");
    snprintf(v_keeper, sizeof v_keeper, "%s", pharos_theme_keeper_name());
    if (s_batt_ok && s_batt.present) {
        snprintf(sum, sizeof sum, "battery %u%%%s", (unsigned)s_batt.soc_pct,
                 s_batt.charging ? " - charging" : s_batt.external ? " - on USB" : "");
    } else {
        snprintf(sum, sizeof sum, "on USB power");
    }
    const uint32_t acc = pharos_theme()->accent;
    /* The alarm's mute silences the voice too (one speaker, one switch
     * above both), and the row says so rather than reading "on" over
     * silence. */
    const bool voice_quiet = pharos_audio_present() && pharos_audio_enabled() &&
                             pharos_theme_voice() && quiet_now();
    snprintf(v_voice, sizeof v_voice, "%s",
             !pharos_audio_present() ? "no speaker"
             : !pharos_audio_enabled() ? "muted with the alarm"
             : voice_quiet ? "quiet with the alarm"
             : pharos_theme_voice() ? "on - hello, hmm, cheer" : "off");
    struct pharos_hud_story_row rows[4] = {
        { "BRIGHTNESS", v_bright, "tap", acc, false },
        { "ALERT SOUND", v_sound, "tap", quiet_now() ? PS_WARN : acc, false },
        { "SCREEN SAVER", v_saver, "tap", acc, false },
        { "KEEPER", v_keeper, "tap", acc, false },
    };
    struct pharos_hud_story_row rows2[1] = {
        { "KEEPER'S VOICE", v_voice, "tap", voice_quiet ? PS_WARN : acc, false },
    };
    const bool second = (s_quick_page == 1u);
    pharos_hud_story("Quick settings", sum, second ? rows2 : rows, second ? 1u : 4u,
                     s_quick_page, 2, PH_MOOD_CALM,
                     "strip for more - swipe up to close");
    pharos_hud_pager(-1);
    pharos_bsp_display_unlock();
}

static void paint(const pharos_lens_t *active)
{
    if (s_view == VIEW_QUICK) {
        paint_quick();
        return;
    }
    if (s_view == VIEW_AWAY) {
        paint_away();
        return;
    }
    if (s_view == VIEW_TECH) {
        paint_tech();
        return;
    }
    if (s_view == VIEW_STORY) {
        paint_story();
        return;
    }
    if (s_view == VIEW_ITEM || s_view == VIEW_ALERT) {
        paint_card();
        return;
    }
    if (s_view == VIEW_GUIDE) {
        paint_guide();
        return;
    }
    if (s_view == VIEW_HOME) {
        paint_home();
        return;
    }
    if (s_view == VIEW_FAMILY) {
        /* Its readings move with the ring, so it repaints once a second. */
        const uint64_t now = (uint64_t)esp_timer_get_time();
        if (now - s_fam_paint_us >= 1000000ull) {
            paint_family();
        } else if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
            pharos_hud_tick();
            pharos_bsp_display_unlock();
        }
        return;
    }
    if (s_view == VIEW_BROWSE) {
        /* The drawer is painted when the cursor moves - but a paint that
         * missed the lock is retried, and the toasts still time out here (a
         * "radio locked" or a hint used to stay up until you left). */
        if (s_browse_dirty) {
            paint_browse();
        } else if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
            pharos_hud_tick();
            pharos_bsp_display_unlock();
        }
        return;
    }
    if (s_view == VIEW_ADVICE) {
        if (!pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
            s_paint_misses++;
            return;
        }
        s_paints++;
        pharos_hud_create();
        theme_sync();
        batt_apply();
        paint_who(active);
        pharos_bsp_display_unlock();
        return;
    }
    if (s_view == VIEW_DETAIL || s_view == VIEW_OPENED) {
        if (!pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
            s_paint_misses++;
            return;
        }
        s_paints++;
        pharos_hud_create();
        theme_sync();
        batt_apply();
        paint_detail(active);
        pharos_bsp_display_unlock();
        return;
    }
    if (!pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
        /* Counted, not ignored: a paint that never lands is exactly what a
         * black screen looks like from in here, and the heartbeat below
         * reports it so a boot log alone is enough to diagnose. */
        s_paint_misses++;
        return;
    }
    s_paints++;

    /* Idempotent: builds the widgets on the first frame under a good lock, so
     * the HUD exists even if the one-shot splash lock happened to time out.
     * Without this, a single missed lock at boot would leave the panel blank
     * for the whole session. */
    pharos_hud_create();
    theme_sync();
    batt_apply();

    if (!active) {
        /* Nothing is running: say so on the same card, never on a face of
         * its own. A fence that could not be verified is the one thing here
         * worth a colour. */
        struct pharos_hud_card c = {
            .kicker = s_fence_ok ? "IDLE" : "FENCE UNVERIFIED",
            .rgb = s_fence_ok ? UI_DIM_RGB : PS_BAD,
            .title = "Pharos",
            .when = s_fence_ok ? "no check is running" : "the radio is locked",
            .explain = s_fence_ok
                ? "Hold the screen to go home and I will start watching again."
                : "I could not prove this build cannot transmit, so the radio "
                  "stays off.",
            .hint = "hold: home",
            .mood = (uint8_t)(s_fence_ok ? PH_MOOD_CALM : PH_MOOD_WARY),
        };
        pharos_hud_card(&c);
        pharos_hud_pager(-1);
        pharos_bsp_display_unlock();
        return;
    }

    /* Ask the lens what it actually found, and say it on the check page.
     *
     * The screen once showed a running FRAME COUNTER and the logarithm of
     * it as a "score", identically for every lens; then a gauge and the
     * detector's own code word. Both were pages for whoever wrote the
     * detector. paint_check says the same finding in the words and on the
     * card the rest of the device uses. */
    paint_check(active);
    pharos_bsp_display_unlock();
}

/* Order the dial: observe lenses first (the working tools), then train, then
 * system. Within a kind, registry order. This is presentation only; the
 * registry itself is untouched. */
static void build_dial(pd_dial_t *dial, const pharos_lens_t **order, unsigned *count)
{
    unsigned n = 0;
    const pharos_lens_kind_t kinds[] = {
        PHAROS_LENS_OBSERVE, PHAROS_LENS_ANALYSE, PHAROS_LENS_TRAIN, PHAROS_LENS_SYSTEM
    };
    for (unsigned k = 0; k < 4; k++) {
        for (unsigned i = 0; i < pharos_lens_count(); i++) {
            const pharos_lens_t *l = pharos_lens_at(i);
            if (l->kind == kinds[k]) {
                order[n++] = l;
            }
        }
    }
    *count = n;
    pd_dial_layout(n, 0.0f, PR_RING_R, PR_SAFE_R, dial);
    if (!dial->hittable) {
        /* Too many lenses for one ring of thumb-sized wedges. M2 pages the
         * dial; for now log it so it is never a silent usability failure. */
        ESP_LOGW(TAG, "%u lenses exceed one dial page (%u hittable); M2 will page",
                 n, dial->max_hittable);
    }
}

void pharos_ui_run(const pharos_bsp_status_t *bsp, bool fence_ok)
{
    (void)bsp;
    s_fence_ok = fence_ok;

    pa_reset(&s_aegis);
    if (!s_aegis_lock) {
        s_aegis_lock = xSemaphoreCreateMutex();
    }
    if (!s_lens_mtx) {
        s_lens_mtx = xSemaphoreCreateMutex();
    }

    pd_dial_t dial;
    unsigned count = 0;
    build_dial(&dial, s_order, &count);
    s_order_n = count;

    /* Touch is the primary control; the BOOT button is the fallback. */
    pharos_hud_set_nav_cb(on_nav);
    pharos_hud_set_row_cb(hud_row_cb);
    pharos_hud_set_home_cb(hud_home_cb);
    boot_button_init();

    ESP_LOGI(TAG, "Lamp Room: %u lenses on the dial%s", count,
             s_fence_ok ? "" : " (radio lenses locked: fence not clean)");

    xTaskCreatePinnedToCore(analytics_task, "pharos_rx", 4096, NULL, 6, NULL, 1);

    /* Default landing lens: Spectrum if the fence is clean (you look before
     * you judge), otherwise the System panel so the operator sees why radio
     * is locked. */
    /* Land on the WATCHTOWER: every armed watch on one ring, taking turns.
     *
     * The old landing was BROWSE - one lens card at a time - which meant the
     * device could only tell you about whichever lens you had happened to
     * open. That is the thing the ring exists to fix: nobody should have to be
     * sitting inside the right lens at the moment an attack happens. */
    psv_reset(&s_survey, (uint64_t)esp_timer_get_time());
    pm_reset(&s_motion);
    pm_set_present(&s_motion, pharos_bsp_imu_present());
    ESP_LOGI(TAG, "motion sensing %s",
             s_motion.present ? "live" : "unavailable (no IMU answered)");
    tower_arm_all();
    ring_load();
    tower_sync_listeners();
    batt_mode_load();
    pharos_hud_battery_mode(s_batt_mode);
    s_tower_on = s_fence_ok && s_tower.n > 0;
    s_view = VIEW_HOME;
    s_cursor = 0;
    s_home_sel = 0;

    /* Put the identity on the panel immediately, so the operator sees the
     * device is alive long before a lens has anything to say. */
    if (pharos_bsp_display_lock(200)) {
        pharos_hud_splash("v3.6.1", s_fence_ok);
        pharos_bsp_display_unlock();
    }
    vTaskDelay(pdMS_TO_TICKS(1500)); /* let the identity be read */

    /* FIRST BOOT: teach the device before handing it over.
     *
     * Only once, and only when the fence is clean - a device that could not
     * prove it is receive-only has something more urgent to say than a
     * tutorial. Replay it any time with the `guide` command. */
    if (s_fence_ok && !guide_seen()) {
        ESP_LOGI(TAG, "first boot: showing the guide");
        pharos_ui_guide_start();
        paint_guide();
    } else {
        paint_home();
    }

    uint64_t last_us = (uint64_t)esp_timer_get_time();
    uint32_t heartbeat = 0;
    uint32_t since_paint = 0;
    for (;;) {
        const uint64_t now = (uint64_t)esp_timer_get_time();
        const uint32_t dt_ms = (uint32_t)((now - last_us) / 1000);
        last_us = now;

        const pharos_lens_t *active = pharos_lens_active();
        if (active && active->on_tick && lens_launchable(active)) {
            active->on_tick(dt_ms);
        }

        /* Fold whatever the active lens is seeing into the correlator. */
        aegis_pump(active, dt_ms);

        motion_pump();
        boot_button_poll(dt_ms);
        /* THE SCREEN SAVER. Any input wakes the panel; input that arrives
         * while it is dim or dark ONLY wakes it. */
        {
            const bool input = (s_nav_pending >= 0) || (s_row_pending >= 0) ||
                               (s_home_tap >= 0);
            if (input) {
                /* A DIMMED SCREEN IS STILL READABLE, so a tap on it is a
                 * tap on what it shows and acts at once. Only a DARK one
                 * swallows its first touch, which could not have been aimed
                 * at anything. Dim swallowed too, so most uses of the
                 * device began with a tap that did nothing. */
                if (s_screen == 2) {
                    s_nav_pending = -1;
                    s_row_pending = -1;
                    s_home_tap = -1;
                }
                screen_wake(true);
            } else if (!s_last_input_us) {
                s_last_input_us = now;
            } else if (!s_tower_on && s_tower.n && !s_ring_paused_by_hand &&
                       (s_view == VIEW_LIVE || s_view == VIEW_DETAIL ||
                        s_view == VIEW_OPENED) &&
                       now - s_last_input_us > CHECK_IDLE_US) {
                /* BACK ON GUARD BY ITSELF. A check opened by hand stops the
                 * rotation, and nothing ever started it again: left on one
                 * detector's face for the afternoon, the device watched for
                 * one thing. Two minutes without a touch and it returns to
                 * where the check was opened from and resumes. Finding a
                 * transmitter and the drills are things somebody is doing,
                 * not things left open, and are exempt. */
                const pharos_lens_t *open = pharos_lens_active();
                const bool exempt = open && (strcmp(open->id, "wifi.locate") == 0 ||
                                             strncmp(open->id, "train.", 6) == 0);
                if (!exempt) {
                    s_last_input_us = now;
                    if (s_stop > 0 && (unsigned)s_stop < UI_MODE_N && k_modes[s_stop].members) {
                        go_stop(s_stop, 1);
                    } else {
                        go_home();
                    }
                    s_tower_on = true;
                    ESP_LOGI(TAG, "left open for two minutes: watching everything again");
                    if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
                        pharos_hud_toast("watching everything again");
                        pharos_bsp_display_unlock();
                    }
                } else {
                    s_last_input_us = now;
                }
            } else if (pharos_theme_saver() && s_view != VIEW_GUIDE) {
                const uint64_t idle = now - s_last_input_us;
                if (s_screen == 0 && idle > SAVER_DIM_US) {
                    screen_set(1);
                } else if (s_screen == 1 && idle > SAVER_OFF_US) {
                    screen_set(2);
                    s_dark_since_us = now;
                }
            } else if (s_screen != 0) {
                screen_set(0);
            }
        }
        drill_tick(now);
        drill_pending_clear(now);
        attack_latch_tick();
        alert_check(now);
        {
            /* THE WAY BACK, SAID ONCE. Hold-for-home is the one gesture
             * nothing on the glass shows, so the first time somebody leaves
             * home in a session, the device tells them - once. */
            static bool s_hinted;
            const view_t before = s_view;
            nav_apply();
            if (!s_hinted && before == VIEW_HOME && s_view != VIEW_HOME &&
                s_view != VIEW_QUICK && s_view != VIEW_GUIDE &&
                pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
                pharos_hud_toast("hold anywhere to come home");
                pharos_bsp_display_unlock();
                s_hinted = true;
            }
        }
        row_apply();
        home_apply();
        request_apply();

        /* Hand the radio round the ring, and make the switch the rotation
         * asked for. Done here rather than inside tower_rotate() for the same
         * reason nav intents are deferred: activating a lens restarts the
         * radio, and that is not something to do from inside a paint. */
        tower_rotate();
        if (s_tower_pending) {
            const char *id = s_tower_pending;
            s_tower_pending = NULL;
            s_tower_switching = true;
            if (!lens_switch(id)) {
                ESP_LOGW(TAG, "watchtower: %s would not start", id);
            }
            s_tower_switching = false;
        }

        /* Repaint at ~5 Hz. LVGL runs on the BSP's own task, so all we do here
         * is push fresh text/values in under its lock; a short timeout means a
         * busy display never stalls the analytics tick. */
        /* REPAINT RATE, AND WHY IT COULD GO UP.
         *
         * Five a second is what a stepping gauge looks like: the arc jumps in
         * visible increments and the ring's dots change state between frames
         * rather than during them. It was set low because the ORIGINAL HUD
         * pushed every value into every widget on every frame and repainting
         * faster meant flickering faster.
         *
         * That is no longer true. Every write goes through a dirty check
         * against what the widget already holds, so a reading that has not
         * moved invalidates nothing at all and a faster loop costs only the
         * comparisons.
         *
         * But it is still not free, and pushing it to fifteen was measurably
         * too far: the loop's own period went from 50 ms to 93 ms, which
         * starves the analytics tick - the thing that actually detects
         * attacks - to make a gauge look nicer. That is the wrong trade in
         * this device of all devices.
         *
         * Ten a second, and SMOOTHNESS COMES FROM SOMEWHERE ELSE: the arcs are
         * animated by LVGL, which interpolates between the values this loop
         * hands it at its own 60-odd Hz refresh. The reading updates ten times
         * a second and the needle glides, which is both nicer to look at and
         * cheaper than asking this loop to do it. */
        since_paint += dt_ms;
        if (since_paint >= 100) {
            since_paint = 0;
            paint(active);
        }

        /* Charge, once every twelve seconds or so - a battery does not move
         * fast enough to be worth more.
         *
         * READ HERE, DRAW LATER. The first version took the display lock
         * itself, which made it a second contender for a lock the paint
         * already wants; a failed acquire is not silent, it logs
         * "Failed to acquire LVGL lock", so the poll manufactured exactly the
         * error it should have been avoiding. The I2C read needs no display
         * lock at all, so it happens out here and the value is applied inside
         * whichever paint next holds the lock. */
        if ((heartbeat % 250u) == 0u) {
            s_batt_ok = pharos_bsp_battery(&s_batt);
        }

        if ((++heartbeat % 100) == 0 && active) {
            ESP_LOGI(TAG, "active: %s (dt=%ums) painted=%u missed=%u hud=%d",
                     active->id, dt_ms, (unsigned)s_paints,
                     (unsigned)s_paint_misses, (int)pharos_hud_present());
        }
        vTaskDelay(pdMS_TO_TICKS(50)); /* ~20 Hz */
    }
}

/* Pharos - the UI runtime
 *
 * Two tasks, split by core exactly as the architecture promises:
 *
 *   analytics (core 1): drains every ingest ring, hands each event to the
 *   lens holding the radio and to every armed lens that asked for its kind,
 *   and judges the listeners four times a second. This is the hot side; it
 *   never touches the display.
 *
 *   ui (core 0): ticks the lens holding the radio ~20 Hz and pushes fresh
 *   values to the round HUD about ten times a second. LVGL runs on its own
 *   task, so painting here is only pushing values in under its lock.
 *
 * The list of checks is built from the lens registry, sorted so the tools a
 * defender reaches for first sit at the top. main.c never names a detector
 * to run; adding a folder under lenses/ adds it to the list under MORE.
 *
 * WHERE THINGS ARE. This file is the frame: the includes, which page to
 * paint, and the run loop. Everything else is in ui/, one topic a file
 * (state, the watchtower, findings and alerts, navigation, the pages) and
 * included below, so it is still one translation unit. ui/README.md is the
 * map.
 */
#include <stdarg.h>
#include "pharos_ui.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_app_desc.h"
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
#include "esp_task_wdt.h"
#include "pharos_radio.h"
#include "pharos_air.h"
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

/* ---- THE PARTS -------------------------------------------------------
 *
 * One translation unit, split by topic. State first, then every static
 * declared once, then the topics; what is left below is the frame that
 * ties them together: the paint dispatch and the run loop. */
#include "ui/ui_state.inc"
#include "ui/ui_proto.inc"
#include "ui/ui_screen.inc"
#include "ui/ui_lens.inc"
#include "ui/ui_tower.inc"
#include "ui/ui_findings.inc"
#include "ui/ui_drill.inc"
#include "ui/ui_page_home.inc"
#include "ui/ui_page_lists.inc"
#include "ui/ui_page_card.inc"
#include "ui/ui_guide.inc"
#include "ui/ui_nav.inc"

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
        face_begin();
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
        face_begin();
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
    face_begin();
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
    /* The wedge layout is computed and not drawn: the launcher that shipped
     * is a paged list (ui_page_lists.inc), so a ring of wedges too small to
     * press is no longer something anybody can meet. It used to be logged
     * here at every boot as a warning that "M2 will page", about a dial
     * that does not exist. */
    pd_dial_layout(n, 0.0f, PR_RING_R, PR_SAFE_R, dial);
}

/* What the splash calls this firmware: the build's own answer, shortened. */
static void splash_version(char *out, size_t cap)
{
    const esp_app_desc_t *app = esp_app_get_description();
    ph_version_short(app ? app->version : "", out, cap);
}

/* THE SPLASH, AGAIN, ON REQUEST.
 *
 * It is on the glass for two seconds at boot, before the console is up, so
 * there was no way to look at it properly or to photograph it. `screen
 * splash` asks here; the UI task shows it on its next pass and holds the
 * ordinary paint off for as long as was asked. Nothing else stops: the radio,
 * the watches and the alerts run underneath exactly as they do behind the
 * real one, and whatever they found is on the home page when it returns. */
static volatile uint32_t s_splash_req_ms;
static uint64_t s_splash_until_us;
static bool s_splash_leaving;

void pharos_ui_splash_replay(uint32_t hold_ms)
{
    if (hold_ms > 30000u) {
        hold_ms = 30000u;
    }
    s_splash_req_ms = hold_ms ? hold_ms : PH_SPLASH_HOLD_MS;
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
    /* THE FACE IS BUILT HERE, NOT ON THE FIRST PAINT.
     *
     * pharos_hud_splash() does nothing until the widgets exist, and they
     * used to be built by the first call to paint() - after this. So the
     * splash was asked for, returned at once, and the second and a half set
     * aside for reading it was spent looking at an empty screen. It also
     * said "v3.6.1", which no one noticed for the same reason. */
    char ver[24];
    splash_version(ver, sizeof(ver));
    if (pharos_bsp_display_lock(1000)) {
        pharos_hud_create();
        pharos_hud_splash(ver, s_fence_ok);
        pharos_bsp_display_unlock();
    }
    vTaskDelay(pdMS_TO_TICKS(PH_SPLASH_HOLD_MS)); /* let the identity be read */
    /* And let it leave. The first page is drawn with the light out (see
     * pharos_bsp_dip); cut to that from a lit splash and what is seen is a
     * flash of black. Dimmed away first, it is a dissolve. */
    if (pharos_bsp_display_lock(200)) {
        pharos_bsp_fade_out(PH_SPLASH_FADE_MS);
        pharos_bsp_display_unlock();
        vTaskDelay(pdMS_TO_TICKS(PH_SPLASH_FADE_MS + 20u));
    }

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
    s_ui_task = xTaskGetCurrentTaskHandle();
    /* Watched: this loop switches the lenses and paints the verdict, and a
     * device whose loop has stopped shows its last page for ever. */
    (void)esp_task_wdt_add(NULL);
    for (;;) {
        (void)esp_task_wdt_reset();
        while (s_bench_hang) {
            /* `diag hang`: spin without yielding the watchdog its reset. */
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        /* Set when this pass has a touch to act on: it paints at once. */
        bool touched = false;
        /* A paint that a touch asked for and the display was too busy to
         * take is tried again on the next pass, not a tenth of a second on. */
        static bool s_paint_owed;
        /* Some touches paint their page as they are acted on (a place's
         * sheet does). That is the touch's paint; it is not done twice. */
        const uint32_t paints_before = s_paints;
        const bool owed_before = s_paint_owed;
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
                    s_touch_us = 0;
                } else {
                    touched = true;
                }
                screen_wake(true);
            } else if (!s_last_input_us) {
                s_last_input_us = now;
            } else if (s_tower.n && s_view != VIEW_GUIDE &&
                       ptw_left_open_lead(s_tower_on, s_ring_paused_by_hand,
                                          pharos_lens_active() ? pharos_lens_active()->id : NULL,
                                          now - s_last_input_us, CHECK_IDLE_US,
                                          lead_waiting(now)) != PTW_IDLE_NO) {
                /* BACK ON GUARD BY ITSELF. A check opened by hand stops the
                 * rotation, and nothing ever started it again: left on one
                 * detector's face for the afternoon, the device watched for
                 * one thing. Two minutes without a touch and it returns to
                 * where the check was opened from and resumes. Finding a
                 * transmitter and the drills are things somebody is doing,
                 * not things left open, and are exempt.
                 *
                 * Whichever of the check's pages was left showing: this
                 * used to list three of them, and a check left on its "who
                 * and what" page stayed open, and the ring stopped, until
                 * somebody touched the glass. The rule is ptw_left_open's. */
                /* A page somebody is busy on (FIND IT, a drill) is excused -
                 * but the touch clock is no longer put back for it, which
                 * excused it for ever. The rule sees the true idle time and
                 * ends the excuse itself. */
                const pharos_lens_t *open = pharos_lens_active();
                const bool exempt =
                    ptw_left_open_lead(s_tower_on, s_ring_paused_by_hand,
                                       open ? open->id : NULL, now - s_last_input_us,
                                       CHECK_IDLE_US, lead_waiting(now)) == PTW_IDLE_BUSY;
                if (!exempt) {
                    s_last_input_us = now;
                    if (s_stop > 0 && (unsigned)s_stop < UI_MODE_N && k_modes[s_stop].members) {
                        go_stop(s_stop, 1);
                    } else {
                        go_home();
                    }
                    s_tower_on = true;
                    ESP_LOGI(TAG, "%s: watching everything again",
                             lead_waiting(now) ? "a watch needs the radio and nobody is "
                                                 "touching this page"
                                               : "left open for two minutes");
                    s_lead_waiting_us = 0;
                    if (pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
                        pharos_hud_toast("watching everything again");
                        pharos_bsp_display_unlock();
                    }
                } else if (pharos_theme_saver() && s_screen == 0 &&
                           now - s_last_input_us > SAVER_DIM_US) {
                    screen_set(1); /* busy, but nobody is looking: dim */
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
        {
            /* A device unheard for half an hour OF LISTENING leaves the
             * front page (psg_age). The clock restarts whenever the
             * receiver stops hearing, so time spent deaf ages nothing. */
            static uint64_t s_hearing_since_us, s_aged_us;
            if (now - s_aged_us >= 1000000ull) {
                s_aged_us = now;
                if (ears_now(NULL) != PAIR_EARS_HEARING) {
                    s_hearing_since_us = 0;
                } else if (!s_hearing_since_us) {
                    s_hearing_since_us = now;
                }
                psg_age(&s_sight, now, s_hearing_since_us);
            }
        }
        alert_check(now);
        /* A press that was on its way to the page the alert replaced is
         * not a press on the alert (ph_alert_swallows). */
        if (s_view == VIEW_ALERT && ph_alert_swallows(now, s_alert_at_us) &&
            (s_nav_pending >= 0 || s_row_pending >= 0 || s_home_tap >= 0)) {
            s_nav_pending = -1;
            s_row_pending = -1;
            s_home_tap = -1;
        }
        /* The gesture about to be applied, kept for the painter that draws
         * what it leads to (travel_tell): an edge or a swipe moves ALONG the
         * row of places, a tap on a row or a light goes down into one. */
        if (s_nav_pending >= 0) {
            s_travel_nav = s_nav_pending;
        } else if (s_row_pending >= 0 || s_home_tap >= 0) {
            s_travel_nav = -1;
        }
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
        radio_keep_listening(now);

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
        if (s_splash_req_ms && pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
            char ver[24];
            splash_version(ver, sizeof(ver));
            pharos_hud_create();
            pharos_hud_splash(ver, s_fence_ok);
            pharos_bsp_display_unlock();
            s_splash_until_us = now + (uint64_t)s_splash_req_ms * 1000ull;
            s_splash_req_ms = 0;
            s_splash_leaving = true;
        }
        /* A replayed splash leaves the way the first one did: dimmed away,
         * so the page under it is not cut to through black. */
        if (s_splash_leaving &&
            now + (uint64_t)PH_SPLASH_FADE_MS * 1000ull >= s_splash_until_us &&
            pharos_bsp_display_lock(PHAROS_PAINT_LOCK_MS)) {
            pharos_bsp_fade_out(PH_SPLASH_FADE_MS);
            pharos_bsp_display_unlock();
            s_splash_leaving = false;
        }
        since_paint += dt_ms;
#ifdef PHAROS_UI_TOUCH_WAITS
        const bool prompt = false;
#else
        const bool prompt = (touched && s_paints == paints_before) || s_paint_owed;
#endif
        if ((since_paint >= 100 || prompt) && !pharos_hud_holding()) {
            since_paint = 0;
            if (now >= s_splash_until_us) {
                const uint32_t missed = s_paint_misses;
                paint(active);
                s_paint_owed = prompt && (s_paint_misses != missed);
            }
        }
        if (s_touch_us && (touched || owed_before) && !s_paint_owed) {
            /* From the touch being filed to the glass being told. What the
             * page then takes to draw and light is the display's figure
             * (pharos_bsp.c, "page change"). */
            const uint32_t ms = (uint32_t)(
                ((uint64_t)esp_timer_get_time() - s_touch_us) / 1000ull);
            s_touch_us = 0;
            ESP_LOGI(TAG, "touch: on the glass %u ms after it was made", (unsigned)ms);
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
            uint32_t fr_max = 0, fr_slow = 0, fr_n = 0;
            pharos_bsp_refresh_stats(&fr_max, &fr_slow, &fr_n);
            ESP_LOGI(TAG, "active: %s (dt=%ums) painted=%u missed=%u hud=%d "
                          "frames=%u slow=%u longest=%ums",
                     active->id, dt_ms, (unsigned)s_paints,
                     (unsigned)s_paint_misses, (int)pharos_hud_present(),
                     (unsigned)fr_n, (unsigned)fr_slow, (unsigned)fr_max);
        }
        /* ~20 Hz, or sooner if somebody touches the glass (ui_wake). */
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(s_paint_owed ? 10 : 50));
    }
}

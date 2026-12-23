/* Pharos console - the board itself: health, alarm, motion sensor. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "console_cmds.h"
#include "pharos_audio.h"
#include "pharos_bsp.h"
#include "pharos_hud.h"
#include "pharos_keeper.h"
#include "pharos_lens.h"
#include "pharos_radio.h"
#include "pharos_sense.h"
#include "pharos_ui.h"

/* WHY THE DEVICE LAST STARTED. A reboot nobody saw leaves nothing to read
 * unless the device itself says why; one happened on the bench on
 * 2026-11-30 and the reason was lost. */
const char *pharos_reset_reason_name(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON:   return "power on";
    case ESP_RST_EXT:       return "external reset pin";
    case ESP_RST_SW:        return "software reset";
    case ESP_RST_PANIC:     return "PANIC (crash)";
    case ESP_RST_INT_WDT:   return "INTERRUPT WATCHDOG";
    case ESP_RST_TASK_WDT:  return "TASK WATCHDOG";
    case ESP_RST_WDT:       return "other watchdog";
    case ESP_RST_DEEPSLEEP: return "deep sleep wake";
    case ESP_RST_BROWNOUT:  return "BROWNOUT (power dipped)";
    case ESP_RST_SDIO:      return "SDIO";
    case ESP_RST_USB:       return "USB";
    case ESP_RST_JTAG:      return "JTAG";
    default:                return "unknown";
    }
}

/* RESTARTS NOBODY ASKED FOR, COUNTED WHERE A POWER CYCLE CANNOT LOSE THEM.
 *
 * esp_reset_reason() only knows the LAST start. A device that crashed in a
 * bag and was then switched off and on reads "power on" and the crash is
 * gone. So a start that follows a crash, a watchdog or a brown-out adds one
 * to a counter in flash and keeps which it was; `diag` prints both. Nothing
 * else is stored - no address, no log - and `diag crashes clear` zeroes it. */
#include "nvs.h"

static uint32_t s_crashes;
static uint8_t s_crash_last; /* an esp_reset_reason_t, 0 when none */

static const char *reason_name(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_PANIC:    return "PANIC (crash)";
    case ESP_RST_INT_WDT:  return "INTERRUPT WATCHDOG";
    case ESP_RST_TASK_WDT: return "TASK WATCHDOG";
    case ESP_RST_WDT:      return "other watchdog";
    case ESP_RST_BROWNOUT: return "BROWNOUT (power dipped)";
    default:               return "none";
    }
}

void pharos_crash_note_boot(void)
{
    nvs_handle_t h;
    if (nvs_open("pharos", NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    (void)nvs_get_u32(h, "crash_n", &s_crashes);
    (void)nvs_get_u8(h, "crash_why", &s_crash_last);
    const esp_reset_reason_t r = esp_reset_reason();
    if (r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT ||
        r == ESP_RST_WDT || r == ESP_RST_BROWNOUT) {
        s_crashes++;
        s_crash_last = (uint8_t)r;
        (void)nvs_set_u32(h, "crash_n", s_crashes);
        (void)nvs_set_u8(h, "crash_why", s_crash_last);
        (void)nvs_commit(h);
    }
    nvs_close(h);
}

static void crash_clear(void)
{
    nvs_handle_t h;
    s_crashes = 0;
    s_crash_last = 0;
    if (nvs_open("pharos", NVS_READWRITE, &h) == ESP_OK) {
        (void)nvs_erase_key(h, "crash_n");
        (void)nvs_erase_key(h, "crash_why");
        (void)nvs_commit(h);
        nvs_close(h);
    }
}

/* `diag` - why is the screen black? The device should be able to answer that
 * itself rather than making somebody read a boot log they may not have kept. */
int cli_diag(int argc, char **argv)
{
    if (argc > 2 && strcmp(argv[1], "crashes") == 0 && strcmp(argv[2], "clear") == 0) {
        crash_clear();
        printf("diag: the count of unasked restarts is zero again\n");
        return 0;
    }
    /* The bench's proof that the watchdog bites: stop the UI loop for good.
     * The device restarts by itself about ten seconds later. */
    if (argc > 1 && strcmp(argv[1], "hang") == 0) {
        printf("diag: hanging the UI loop on purpose; the watchdog should "
               "restart the device in about ten seconds\n");
        pharos_ui_bench_hang();
        return 0;
    }
    pharos_bsp_status_t st;
    memset(&st, 0, sizeof(st));
    pharos_bsp_last_status(&st);

    printf("display   : %s\n", pharos_disp_result_name(st.disp_result));
    printf("  size    : %dx%d\n", st.disp_w, st.disp_h);
    printf("  touch   : %s\n", st.touch_ok ? "up"
           : st.display_ok ? "DOWN (screen still works)"
                           : "not started (the panel did not start)");
    printf("  lock    : %s\n",
           pharos_bsp_display_lock(50) ? (pharos_bsp_display_unlock(), "acquired")
                                       : "COULD NOT ACQUIRE");
    printf("  hud     : %s\n", pharos_hud_present() ? "built" : "NOT BUILT");
    printf("alarm     : %s\n",
           pharos_audio_present()
               ? (pharos_audio_enabled() ? "ready" : "ready (MUTED)")
               : "no codec - silent");
    printf("internal  : %u KB free (DMA-capable; the display flush and the "
           "wifi driver compete for this)\n",
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL |
                                              MALLOC_CAP_DMA) / 1024));
    /* The LARGEST BLOCK, not just the total: the Wi-Fi driver wants its ten
     * 1600-byte receive buffers on every restart, and a heap with plenty free
     * in crumbs is a radio that will not start. */
    printf("  largest : %u B in one block; low water %u KB\n",
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL |
                                                      MALLOC_CAP_DMA),
           (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL |
                                                      MALLOC_CAP_DMA) / 1024));
    /* Read now. This used to print the figure the board support code took
     * when the panel came up, which never moves: it said 5712 KB before and
     * after the keeper's buffers took 366 KB of it. */
    printf("psram free: %u KB now (%u KB when the panel came up)\n",
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
           (unsigned)(st.psram_free / 1024));
    {
        /* The keeper's frames are stored deflated and unpacked as they are
         * shown. What that has cost, so it can be watched and not assumed. */
        pharos_keeper_stats_t ks;
        pharos_keeper_stats(&ks);
        printf("keeper    : %u frames unpacked, mean %u us, worst %u us, "
               "%u failed, %u KB held\n",
               (unsigned)ks.frames,
               (unsigned)(ks.frames ? ks.total_us / ks.frames : 0u),
               (unsigned)ks.worst_us, (unsigned)ks.failed,
               (unsigned)(ks.ram_bytes / 1024));
        printf("glide     : %u steps, one every %u ms, longest %u ms; each takes %u us, worst %u us\n",
               (unsigned)ks.poses, (unsigned)(ks.gaps ? ks.gap_ms / ks.gaps : 0u),
               (unsigned)ks.gap_worst_ms, (unsigned)(ks.poses ? ks.pose_us / ks.poses : 0u),
               (unsigned)ks.pose_worst_us);
    }
    printf("heap free : %u B (min %u)\n",
           (unsigned)esp_get_free_heap_size(),
           (unsigned)esp_get_minimum_free_heap_size());

    const pharos_lens_t *a = pharos_lens_active();
    printf("lens      : %s (%u registered)\n", a ? a->id : "none",
           pharos_lens_count());

    pharos_radio_stats_t rs;
    pharos_radio_stats(&rs);
    printf("radio     : ch%u %s seen=%u dropped=%u\n",
           rs.current_channel, rs.camped ? "camped" : "hopping",
           (unsigned)rs.frames_seen, (unsigned)rs.frames_dropped);

    pharos_tx_fence_t f;
    pharos_radio_fence_status(&f);
    printf("last reset: %s, %llu s ago\n", pharos_reset_reason_name(),
           (unsigned long long)(esp_timer_get_time() / 1000000ull));
    if (s_crashes) {
        printf("  unasked : %lu restarts by crash, watchdog or brown-out; the "
               "last was %s\n", (unsigned long)s_crashes,
               reason_name((esp_reset_reason_t)s_crash_last));
    } else {
        printf("  unasked : no restart by crash, watchdog or brown-out on record\n");
    }
    printf("fence     : %s (trips=%u)\n",
           (f.wrap_linked && f.ble_observer_only && f.tx_symbols_absent &&
            f.tx_attempts == 0) ? "clean - receive-only" : "BREACH",
           (unsigned)f.tx_attempts);
    return 0;
}

/* The alarm: hear it, mute it, set how loud. `alarm test` walks the whole
 * vocabulary so the five sounds can be told apart deliberately rather than
 * discovered one at a time during an incident. */
int cli_alarm(int argc, char **argv)
{
    if (!pharos_audio_present()) {
        printf("no audio codec on this build/board - the device runs silent\n");
        return 1;
    }
    if (argc < 2) {
        printf("alarm: %s at %u%%\n",
               pharos_audio_enabled() ? "enabled" : "MUTED",
               (unsigned)pharos_audio_volume());
        printf("  alarm on | off | vol <0-100> | test | notice|suspect|alarm|clear|ack\n");
        return 0;
    }
    const char *w = argv[1];
    if (strcmp(w, "on") == 0)  { pharos_audio_set_enabled(true);  printf("alarm on\n"); return 0; }
    if (strcmp(w, "off") == 0) { pharos_audio_set_enabled(false); printf("alarm muted\n"); return 0; }
    if (strcmp(w, "vol") == 0) {
        if (argc < 3) { printf("vol <0-100>\n"); return 1; }
        /* CLAMP BEFORE THE CAST, NOT AFTER.
         *
         * The cast to uint8_t happened first, so any value whose low byte
         * landed in range sailed past whatever clamping the setter does:
         * `alarm vol 300` became 44, and `alarm vol 256` became 0 - silently
         * muting an alarm the operator had just asked to set. A number that
         * cannot be a volume should be refused out loud, not folded into one
         * that can. */
        const long v = strtol(argv[2], NULL, 10);
        if (v < 0 || v > 100) {
            printf("vol must be 0-100 (got %s)\n", argv[2]);
            return 1;
        }
        pharos_audio_set_volume((uint8_t)v);
        printf("volume %u%%\n", (unsigned)pharos_audio_volume());
        return 0;
    }
    if (strcmp(w, "test") == 0) {
        static const struct { const char *n; pharos_alert_t a; } all[] = {
            { "notice",  PHAROS_ALERT_NOTICE },
            { "suspect", PHAROS_ALERT_SUSPECT },
            { "alarm",   PHAROS_ALERT_ALARM },
            { "clear",   PHAROS_ALERT_CLEAR },
            { "ack",     PHAROS_ALERT_ACK },
        };
        for (unsigned i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
            printf("  %s\n", all[i].n);
            pharos_audio_alert(all[i].a);
            vTaskDelay(pdMS_TO_TICKS(900));
        }
        return 0;
    }
    if (strcmp(w, "notice") == 0)  { pharos_audio_alert(PHAROS_ALERT_NOTICE); return 0; }
    if (strcmp(w, "suspect") == 0) { pharos_audio_alert(PHAROS_ALERT_SUSPECT); return 0; }
    if (strcmp(w, "alarm") == 0)   { pharos_audio_alert(PHAROS_ALERT_ALARM); return 0; }
    if (strcmp(w, "clear") == 0)   { pharos_audio_alert(PHAROS_ALERT_CLEAR); return 0; }
    if (strcmp(w, "ack") == 0)     { pharos_audio_alert(PHAROS_ALERT_ACK); return 0; }
    printf("unknown: %s\n", w);
    return 1;
}

/* `motion` - what the accelerometer makes of the last minute, and why a walk
 * was or was not counted. */
int cli_motion(int argc, char **argv)
{
    (void)argc; (void)argv;
    uint8_t st = 0;
    uint32_t steps = 0, still = 0;
    if (!pharos_ui_motion(&st, &steps, &still)) {
        printf("motion   : no IMU answered\n");
        printf("  the QMI8658 is on the shared I2C bus; the vendor BSP ships\n"
               "  no driver for it, so this probes 0x6A and 0x6B itself.\n");
        return 1;
    }
    static const char *k[] = { "unknown", "still", "walking", "moving" };
    printf("motion   : %s\n", (st < 4u) ? k[st] : "?");
    printf("  steps  : %u\n", (unsigned)steps);
    if (still) {
        printf("  still for %us\n", (unsigned)still);
    }
    printf("  travelled enough to judge \"following\": %s\n",
           pharos_ui_has_travelled(0) ? "yes" : "no");
    int32_t x = 0, y = 0, z = 0;
    if (pharos_bsp_imu_read(&x, &y, &z)) {
        printf("  raw    : %ld, %ld, %ld mg\n", (long)x, (long)y, (long)z);
    }
    /* Why a walk was or was not counted: how hard the device was moved in
     * each of the last twelve five-second stretches, oldest first, then
     * the bar a swing has to clear and what the swings have been like. */
    pm_trace_t tr;
    pharos_sense_trace(&tr);
    printf("  gravity: %ld mg (estimated)\n", (long)tr.gravity_mg);
    printf("  swing  :");
    for (unsigned i = 0; i < PM_TRACE_N; i++) {
        printf(" %d", (int)tr.peak_mg[i]);
    }
    printf(" mg, strongest per 5 s\n");
    printf("  bar    : %ld mg now (half the recent swing, %d to %d)\n",
           (long)tr.bar_mg, PM_STEP_FLOOR, PM_STEP_THRESHOLD);
    printf("  swings : %u over the bar, %u over %d mg, %u at a walking pace\n",
           (unsigned)tr.crossings, (unsigned)tr.soft_crossings, PM_STEP_FLOOR,
           (unsigned)tr.paced);
    printf("  how strong (since boot): <120:%u  <150:%u  <180:%u  <250:%u  more:%u\n",
           tr.peak_hist[0], tr.peak_hist[1], tr.peak_hist[2], tr.peak_hist[3],
           tr.peak_hist[4]);
    printf("  how far apart, ms     : <%d:%u  to %d:%u  to 1200:%u  to 2000:%u  more:%u\n",
           PM_STEP_MIN_MS, tr.gap_hist[0], PM_STEP_MAX_MS, tr.gap_hist[1], tr.gap_hist[2],
           tr.gap_hist[3], tr.gap_hist[4]);
    return 0;
}

/* The motion sensor, and whether it is there at all.
 *
 * The QMI8658 has no vendor driver on this board, so the first question is
 * simply whether it answers. Everything else is a live read - which is also
 * how the motion engine's thresholds get checked against a real hand rather
 * than against a synthesised trace. */
int cli_imu(int argc, char **argv)
{
    (void)argc; (void)argv;
    if (!pharos_bsp_imu_present()) {
        printf("no IMU: the QMI8658 did not answer on either address\n");
        return 1;
    }
    printf("QMI8658 present. Ten samples:\n");
    for (unsigned i = 0; i < 10u; i++) {
        int32_t x = 0, y = 0, z = 0;
        if (!pharos_bsp_imu_read(&x, &y, &z)) {
            printf("  read failed\n");
            return 1;
        }
        const int32_t mag = (int32_t)(x * x + y * y + z * z);
        printf("  %5ld %5ld %5ld mg   |a|^2=%ld\n", (long)x, (long)y, (long)z,
               (long)mag);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return 0;
}

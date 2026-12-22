/* Pharos - console serial glue
 *
 * Wires the pure, host-tested command console (pharos_console) to the live
 * firmware and pumps it from a serial task. Type commands over USB; they drive
 * the real lenses. The console engine itself has no way to transmit - see
 * pharos_console.h - so this surface is receive-only like everything else.
 *
 * Two kinds of command live here. The host-tested ones route the safe,
 * always-available operations (activate a lens, stop, region, show the
 * fence, camp Watch, aim Locate, status). The bench ones below them are
 * registered directly: drill, air, devices, tower, rows, screen and the
 * rest. `report` is deliberately not wired - see build_ops() - and says
 * so when typed.
 */
#include <stdio.h>
#include <string.h>

#include "esp_console.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "pharos_bsp.h"
#include "pharos_sense.h"
#include "pharos_audio.h"
#include "pharos_hud.h"
#include "pharos_keeper.h"
#include "pharos_survey.h"
#include "pharos_tower.h"

unsigned pharos_lens_roster_export(char *buf, unsigned cap, bool redact);
unsigned pharos_lens_roster_count(void);
#include "pharos_survey_hook.h"
#include "pharos_ui.h"

#include "pharos_console.h"
#include "pharos_lens.h"
#include "pharos_radio.h"
#include "pharos_air.h"
#include "pharos_range.h"
#include "pharos_region.h"
#include "pharos_aegis.h"
#include "pharos_harvest.h"
#include "pharos_sentinel.h"
#include "pharos_squall.h"
#include "pharos_vigil.h"

/* Provided by the Watch, Locate and Sentinel lens components. */
extern void pharos_lens_watch_camp(uint8_t channel);
extern void pharos_lens_harvest_camp(uint8_t channel);
extern void pharos_lens_harvest_survey(void);
extern void pharos_lens_watch_survey(void);
extern void pharos_lens_locate_set_target(const uint8_t bssid[6], uint8_t channel);
extern void pharos_lens_squall_camp(uint8_t channel);
extern void pharos_lens_squall_survey(void);
extern unsigned pharos_lens_sentinel_adopt(void);
extern bool pharos_lens_sentinel_snapshot(ps_verdict_t *out);
extern bool pharos_lens_harvest_snapshot(ph_verdict_t *out);
extern bool pharos_lens_aegis_snapshot(pa_verdict_t *out);
extern void pharos_lens_aegis_acknowledge(void);
extern bool pharos_lens_squall_snapshot(pq_verdict_t *out);
extern bool pharos_lens_vigil_snapshot(pv_verdict_t *out);
extern bool pharos_lens_vigil_mark_known(void);

/* The console FILES a request rather than switching the lens itself. Doing it
 * here would run Wi-Fi initialisation on the REPL task's small stack, and would
 * race the analytics loop that is walking the current lens. See
 * pharos_ui_request_lens(). */
/* WHICH LENS THE CAMP IS MEANT FOR.
 *
 * run_scan() activates a lens and then immediately sets its channel, but
 * activation is DEFERRED - it is a request the UI loop picks up later, for
 * the stack and race reasons above. So at the moment set_channel() runs, the
 * lens that is actually active is still the previous one, and dispatching on
 * it sent `harvest camp 6` to nobody: Harvest started hopping, on channel 13,
 * having just printed "camped on channel 6".
 *
 * Remembering what was asked for closes the gap. It affects `watch camp` in
 * exactly the same way whenever Watch was not already the running lens. */
static char s_pending_lens[24];

static bool glue_activate(const char *id)
{
    if (id) {
        snprintf(s_pending_lens, sizeof(s_pending_lens), "%s", id);
    }
    return pharos_ui_request_lens(id);
}
static void glue_deactivate(void) { pharos_ui_request_stop(); }

/* APPLY A RADIO CHANGE ON THE TASK THAT OWNS THE RADIO.
 *
 * This file's own header states the rule: the console FILES a request rather
 * than acting, because doing it here runs Wi-Fi initialisation on the REPL's
 * small stack and races the analytics loop. The camp and target paths broke it
 * - they called straight into the lens, which tore the Wi-Fi driver down and
 * brought it back up on this task while the UI task was free to be switching
 * lenses at the same moment.
 *
 * The lens entry points are pure state now, and the restart is a lens request
 * for the lens that is already running: pharos_lens_activate() always does a
 * full stop-then-start, so re-requesting the active lens IS the retune, and it
 * happens on the UI task under the lens mutex like every other switch.
 *
 * Nothing is filed when the lens is only PENDING - its on_start has not run
 * yet, and it will read the state we just set when it does. */
static void retune(const char *id, const pharos_lens_t *active)
{
    if (active && strcmp(active->id, id) == 0) {
        (void)pharos_ui_request_lens(id);
    }
}

static void glue_set_channel(int channel)
{
    /* Dispatched by whichever lens is up. Harvest needs this more than Watch
     * does - a handshake lasts about a hundred milliseconds, so a hopping
     * receiver misses it twelve times out of thirteen - and until now only
     * Watch was wired to it. */
    /* The lens just REQUESTED, falling back to the running one for a bare
     * `camp` typed at an already-active lens. */
    const pharos_lens_t *a = pharos_lens_active();
    const char *id = s_pending_lens[0] ? s_pending_lens : (a ? a->id : 0);
    if (!id) {
        return;
    }
    if (strcmp(id, "wifi.watch") == 0) {
        if (channel < 0) pharos_lens_watch_survey();
        else pharos_lens_watch_camp((uint8_t)channel);
    } else if (strcmp(id, "wifi.harvest") == 0) {
        if (channel < 0) pharos_lens_harvest_survey();
        else pharos_lens_harvest_camp((uint8_t)channel);
    } else if (strcmp(id, "wifi.squall") == 0) {
        /* Advertised by `squall [camp <ch>|survey]` since the command was
         * written, and nothing implemented it: the command parsed, reported
         * success and surveyed anyway. */
        if (channel < 0) pharos_lens_squall_survey();
        else pharos_lens_squall_camp((uint8_t)channel);
    } else {
        return; /* this lens has no channel to set */
    }
    retune(id, a);
}

static void glue_set_target(const uint8_t bssid[6])
{
    const pharos_lens_t *a = pharos_lens_active();
    pharos_lens_locate_set_target(bssid, 0);
    retune("wifi.locate", a);
}

static void glue_set_region(int region)
{
    pharos_region_set((pharos_region_t)region);
}

static unsigned glue_adopt_baseline(void)
{
    return pharos_lens_sentinel_adopt();
}

static bool glue_mark_known(void)
{
    return pharos_lens_vigil_mark_known();
}

static void glue_acknowledge(void)
{
    pharos_lens_aegis_acknowledge();
}

static void glue_status(pc_out_t *o)
{
    const pharos_lens_t *a = pharos_lens_active();
    if (!a) {
        pc_println(o, "  idle - nothing active");
        return;
    }
    /* Sentinel earns a real status line: the diff against the baseline is the
     * whole point of the lens, so `status` should show it rather than just the
     * lens id. */
    if (strcmp(a->id, "wifi.sentinel") == 0) {
        ps_verdict_t v;
        if (pharos_lens_sentinel_snapshot(&v)) {
            pc_printf(o, "  sentinel: %s %u/%u  new=%u down=%u miss=%u moved=%u\n",
                      ps_band_name(v.band), v.score, v.ceiling,
                      v.n_new, v.n_downgrade, v.n_missing, v.n_moved);
            pc_printf(o, "  %s\n", v.headline ? v.headline : "");
            return;
        }
    }
    if (strcmp(a->id, "wifi.harvest") == 0) {
        ph_verdict_t v;
        if (pharos_lens_harvest_snapshot(&v)) {
            pc_printf(o, "  harvest: %s %u/%u  forced=%u pmkid=%u victims=%u\n",
                      ph_band_name(v.band), v.score, v.ceiling,
                      (unsigned)v.forced_cycles, (unsigned)v.pmkid_orphans,
                      (unsigned)v.victims);
            pc_printf(o, "  %s\n", v.headline ? v.headline : "");
            return;
        }
    }
    if (strcmp(a->id, "wifi.squall") == 0) {
        pq_verdict_t v;
        if (pharos_lens_squall_snapshot(&v)) {
            pc_printf(o, "  squall: %s ch%u %u/%u  graded=%u denial=%u retry=%u%%\n",
                      pq_state_name(v.worst), v.worst_channel, v.score, v.ceiling,
                      v.n_graded, v.n_denial, v.retry_permil / 10);
            pc_printf(o, "  %s\n", v.headline ? v.headline : "");
            return;
        }
    }
    if (strcmp(a->id, "ble.vigil") == 0) {
        pv_verdict_t v;
        if (pharos_lens_vigil_snapshot(&v)) {
            pc_printf(o, "  vigil: %s %u/%u  tags=%u following=%u places=%u\n",
                      pv_band_name(v.band), v.score, v.ceiling,
                      v.n_tags, v.n_following, v.n_locales);
            if (v.n_following) {
                pc_printf(o, "  worst: %s in %u places, %u min\n",
                          pv_kind_name(v.worst_kind), v.worst_locales,
                          (unsigned)v.worst_minutes);
            }
            pc_printf(o, "  %s\n", v.headline ? v.headline : "");
            return;
        }
    }
    if (strcmp(a->id, "sys.aegis") == 0) {
        pa_verdict_t v;
        if (pharos_lens_aegis_snapshot(&v)) {
            pc_printf(o, "  aegis: %s %u/%u  raised=%u live=%u\n",
                      pa_band_name(v.band), v.score, v.ceiling,
                      v.n_raised, v.n_live);
            if (v.worst_peak) {
                pc_printf(o, "  worst: %s %u, %us ago%s\n",
                          pa_stage_name(v.worst), v.worst_peak,
                          (unsigned)v.worst_age_s,
                          (v.notes & PA_NOTE_LATCHED) ? " (latched)" : "");
            }
            pc_printf(o, "  %s\n", v.headline ? v.headline : "");
            return;
        }
    }
    char caps[64];
    pharos_caps_describe(a->caps, caps, sizeof(caps));
    pc_printf(o, "  active: %s [%s]\n", a->id, caps);
}

static void glue_fence(pc_out_t *o)
{
    pharos_tx_fence_t f;
    pharos_radio_fence_status(&f);
    const bool clean = f.wrap_linked && f.ble_observer_only &&
                       f.tx_symbols_absent && f.tx_attempts == 0;
    pc_printf(o, "  %s - wrap=%d ble_obs=%d tx_absent=%d trips=%u\n",
              clean ? "clean" : "BREACH", f.wrap_linked, f.ble_observer_only,
              f.tx_symbols_absent, (unsigned)f.tx_attempts);
}

static pc_ops_t build_ops(void)
{
    pc_ops_t o;
    memset(&o, 0, sizeof(o));
    o.activate_lens = glue_activate;
    o.deactivate = glue_deactivate;
    o.set_channel = glue_set_channel;
    o.set_target = glue_set_target;
    o.set_region = glue_set_region;
    o.status_line = glue_status;
    o.fence_status = glue_fence;
    o.adopt_baseline = glue_adopt_baseline;
    o.acknowledge = glue_acknowledge;
    o.mark_known = glue_mark_known;
    /* report / select_scenario intentionally NULL here - the console reports
     * them as "not wired on this build" rather than pretending. */
    return o;
}

void pharos_console_run(const char *line)
{
    pc_ops_t ops = build_ops();
    static pc_out_t out; /* static: keep it off the task stack (1 KB) */
    pc_exec(&ops, line, &out);
    if (out.len) {
        fputs(out.buf, stdout);
    }
    fflush(stdout);
}

/* ---- the CLI -----------------------------------------------------------
 *
 * Built on ESP-IDF's esp_console REPL rather than a hand-rolled getchar()
 * loop. That buys line editing, history, tab completion and - the reason it
 * matters here - a transport that is correct on whichever console this build
 * uses. The previous loop polled getchar(), which behaves differently on UART
 * and USB-Serial-JTAG and gave no editing at all.
 *
 * Every command in the host-tested table is registered automatically, so the
 * CLI and the dial can never drift apart, and `help` lists the real thing. */

static int cli_forward(int argc, char **argv)
{
    /* Rebuild the line and hand it to the tested dispatcher, rather than
     * duplicating argument handling here. */
    char line[PC_MAX_LINE];
    size_t n = 0;
    for (int i = 0; i < argc && n + 1 < sizeof(line); i++) {
        const int w = snprintf(line + n, sizeof(line) - n, "%s%s",
                               i ? " " : "", argv[i]);
        if (w < 0) {
            break;
        }
        n += (size_t)w;
        if (n >= sizeof(line)) {
            n = sizeof(line) - 1;
            break;
        }
    }
    line[n] = '\0';
    pharos_console_run(line);
    return 0;
}

/* `diag` - why is the screen black? The device should be able to answer that
 * itself rather than making somebody read a boot log they may not have kept. */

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

/* `air` - the radio, measured: where it listened, what it lost, what a
 * channel switch and a lens switch cost, and how much the armed watches
 * overheard. `air reset` zeroes the counters (the pilots are kept). Nothing
 * here is a verdict; it is the instrument the schedule is tuned against. */
static int cli_air(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "reset") == 0) {
        pharos_radio_meter_reset();
        printf("air: counters zeroed\n");
        return 0;
    }
    static pharos_radio_meter_t m; /* too big for this task's stack */
    pharos_radio_meter(&m);
    uint32_t total_ms = 0;
    for (unsigned c = 1; c < PHAROS_METER_CH; c++) {
        total_ms += m.on_ms[c];
    }
    printf("ch  listened   share  pilot              hear\n");
    for (unsigned c = 1; c < PHAROS_METER_CH; c++) {
        if (!m.on_ms[c]) {
            continue;
        }
        const uint16_t hear = m.pilot_set[c]
            ? pair_hear_permil(m.pilot_heard[c], m.pilot_on_ms[c], m.pilot_tu[c])
            : PAIR_UNKNOWN;
        printf("%2u  %7lu ms  %3u%%  ", c, (unsigned long)m.on_ms[c],
               (unsigned)(pair_share_permil(m.on_ms[c], total_ms) / 10u));
        if (m.pilot_set[c]) {
            printf("%02x:%02x:%02x:..:%02x %3uTU  ", m.pilot[c][0], m.pilot[c][1],
                   m.pilot[c][2], m.pilot[c][5], (unsigned)m.pilot_tu[c]);
        } else {
            printf("none yet           ");
        }
        if (hear == PAIR_UNKNOWN) {
            printf("--\n");
        } else {
            printf("%u%%\n", (unsigned)(hear / 10u));
        }
    }
    for (unsigned b = 0; b < 3u; b++) {
        /* All pilots together, split by whether Bluetooth was scanning: the
         * cost of listening to both at once, read off the air. Mixed beacon
         * intervals are approximated at the common 100 TU. */
        const uint16_t hear = pair_hear_permil(m.pilot_heard_ble[b], m.pilot_on_ms_ble[b], 100);
        static const char *const k_ble[3] = { "idle      ", "lens scan ", "background" };
        printf("beacons heard, bluetooth %s: ", k_ble[b]);
        if (hear == PAIR_UNKNOWN) {
            printf("-- (%lu ms on pilots)\n", (unsigned long)m.pilot_on_ms_ble[b]);
        } else {
            printf("%u%% (%lu ms on pilots)\n", (unsigned)(hear / 10u),
                   (unsigned long)m.pilot_on_ms_ble[b]);
        }
    }
    printf("frames    : %lu decoded, ring took %lu refused %lu, ble reports %lu\n",
           (unsigned long)m.frames, (unsigned long)m.ring_ok,
           (unsigned long)m.ring_drop, (unsigned long)m.ble_reports);
    printf("data      : %lu handed to listeners, %lu thinned away in the callback\n",
           (unsigned long)m.data_kept, (unsigned long)m.data_thinned);
    printf("callback  : mean %lu us, max %lu us\n",
           (unsigned long)(m.cb_n ? m.cb_us_sum / m.cb_n : 0), (unsigned long)m.cb_us_max);
    printf("switch    : mean %lu us, max %lu us over %lu hops\n",
           (unsigned long)(m.sw_n ? m.sw_us_sum / m.sw_n : 0),
           (unsigned long)m.sw_us_max, (unsigned long)m.sw_n);
    printf("lens swap : stop last %lu ms max %lu ms (hop wait max %lu ms), "
           "start last %lu ms max %lu ms\n",
           (unsigned long)m.stop_ms_last, (unsigned long)m.stop_ms_max,
           (unsigned long)m.hop_wait_ms_max, (unsigned long)m.start_ms_last,
           (unsigned long)m.start_ms_max);
    {
        const uint32_t up_ms = (uint32_t)((uint64_t)esp_timer_get_time() / 1000ull);
        printf("deaf      : %lu ms in %lu starts (%u%% of uptime)\n",
               (unsigned long)m.deaf_ms_total, (unsigned long)m.starts,
               (unsigned)(pair_share_permil(m.deaf_ms_total, up_ms) / 10u));
    }
    {
        uint32_t ev = 0, over = 0, pass = 0;
        pharos_ui_fan_stats(&ev, &over, &pass);
        printf("fan-out   : %lu to the active lens, %lu overheard, longest pass %lu us\n",
               (unsigned long)ev, (unsigned long)over, (unsigned long)pass);
        printf("rx task   : %lu B of stack never used\n",
               (unsigned long)pharos_ui_rx_stack_min());
    }
    return 0;
}

static int cli_diag(int argc, char **argv)
{
    (void)argc; (void)argv;
    pharos_bsp_status_t st;
    memset(&st, 0, sizeof(st));
    pharos_bsp_last_status(&st);

    printf("display   : %s\n", pharos_disp_result_name(st.disp_result));
    printf("  size    : %dx%d\n", st.disp_w, st.disp_h);
    printf("  touch   : %s\n", st.touch_ok ? "up" : "DOWN (screen still works)");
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
    printf("fence     : %s (trips=%u)\n",
           (f.wrap_linked && f.ble_observer_only && f.tx_symbols_absent &&
            f.tx_attempts == 0) ? "clean - receive-only" : "BREACH",
           (unsigned)f.tx_attempts);
    return 0;
}

/* `rotate` - which way is up on a round device is the operator's call. */
/* Drive the screen exactly as a finger would.
 *
 * The touch zones are the only way to reach several views, which made them the
 * only paths that could not be exercised without a hand on the glass - and so
 * the only ones whose bugs reached the operator first. This files the SAME
 * intent the touch callback files, applied by the same UI task on the same
 * tick, so what is tested here is what a tap actually does. */
/* Print exactly what the DETAIL page is showing.
 *
 * The screen is the product, and until now the only way to check what was on
 * it was to photograph it. This asks the active lens for the same rows the HUD
 * asks for, through the same callback, so a wrong column or a truncated name
 * shows up in a log instead of in somebody's hand. */
/* The alarm: hear it, mute it, set how loud. `alarm test` walks the whole
 * vocabulary so the five sounds can be told apart deliberately rather than
 * discovered one at a time during an incident. */
static int cli_alarm(int argc, char **argv)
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

extern unsigned pharos_lens_rival_raw(unsigned index, uint8_t addr[6],
                                      char *name, size_t cap, int8_t *rssi,
                                      uint16_t *hits, uint8_t *adv,
                                      uint8_t *adv_len);
extern uint32_t pharos_lens_rival_raw_total(void);

/* Every BLE advertiser in range, named or not.
 *
 * Rival's engine only admits hardware it can CLASSIFY, which is correct but
 * makes one question unanswerable from the screen: is a device missing because
 * the classifier is wrong, or because it is not transmitting? Those want
 * completely different fixes. This prints the raw roster so the difference is
 * visible instead of guessed at. */
static int cli_ble(int argc, char **argv)
{
    (void)argc; (void)argv;
    const pharos_lens_t *l = pharos_lens_active();
    if (!l || strcmp(l->id, "rf.rival") != 0) {
        printf("start the Rival lens first: lens rf.rival\n");
        return 1;
    }
    uint8_t addr[6];
    char name[40];
    int8_t rssi;
    uint16_t hits;
    uint8_t adv[31];
    uint8_t adv_len = 0;
    unsigned n = 0;
    printf("BLE advertisers in range (%u advertisements total)\n",
           (unsigned)pharos_lens_rival_raw_total());
    for (unsigned i = 0; i < 64; i++) {
        const unsigned total = pharos_lens_rival_raw(i, addr, name, sizeof(name),
                                                     &rssi, &hits, adv, &adv_len);
        if (total == 0) {
            break;
        }
        n = total;
        printf("  %02x:%02x:%02x:%02x:%02x:%02x  %4d dBm  %4u seen  \"%s\"\n",
               addr[0], addr[1], addr[2], addr[3], addr[4], addr[5],
               (int)rssi, (unsigned)hits, name);
        /* The payload itself. Most of these advertisers are nameless because a
         * passive listener never sees a scan response, so the bytes are the
         * only thing there is to identify them by - and printing them is how a
         * signature gets found rather than guessed. */
        if (adv_len) {
            printf("        ");
            for (unsigned b = 0; b < adv_len; b++) {
                printf("%02x", adv[b]);
            }
            printf("\n");
        }
    }
    if (n == 0) {
        printf("  (nothing - the observer is receiving no advertisements)\n");
    }
    return 0;
}

static int cli_motion(int argc, char **argv)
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

/* THE HONEST ROUTE TO CVEs.
 *
 * Pharos cannot reach a device to test it and cannot reach the internet to
 * look one up - it holds a transmit fence, and that fence is the whole reason
 * the device can be trusted in somebody else's building. So the inventory
 * leaves here as text, and a machine that IS allowed to talk to the network
 * and to a CVE database finishes the job.
 *
 * Redacted by default: the vendor half of each address is public and carries
 * the device class, and the host half is hashed, so the export can be pasted
 * into a ticket without naming anyone's specific hardware. */
/* The motion sensor, and whether it is there at all.
 *
 * The QMI8658 has no vendor driver on this board, so the first question is
 * simply whether it answers. Everything else is a live read - which is also
 * how the motion engine's thresholds get checked against a real hand rather
 * than against a synthesised trace. */
static int cli_imu(int argc, char **argv)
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

static int cli_devices(int argc, char **argv)
{
    const bool raw = (argc >= 2 && strcmp(argv[1], "full") == 0);
    static char buf[3072];
    const unsigned n = pharos_lens_roster_export(buf, sizeof(buf), !raw);
    if (!n) {
        printf("no devices heard yet (run `lens net.roster` and give it a minute)\n");
        return 0;
    }
    printf("# vendor\tmodel\tclass\taddress\texposure  (%u devices%s)\n",
           pharos_lens_roster_count(), raw ? "" : ", redacted");
    fwrite(buf, 1, n, stdout);
    printf("# exposure bits: 1=open 2=WEP 4=WPA1 8=WPS 10=fixed-MAC "
           "20=probes-open 40=no-MFP 80=name-leak 100=WPS-PIN\n");
    printf("# models come from the AP's own WPS beacon - feed them to a CVE\n"
           "# database from a machine that is allowed to talk to one.\n");
    printf("# `devices full` for unredacted addresses\n");
    return 0;
}

static int cli_ring(int argc, char **argv)
{
    const unsigned n = pharos_ui_ring_count();
    if (argc >= 2 && strcmp(argv[1], "reset") == 0) {
        pharos_ui_ring_reset();
        printf("ring: back to defaults\n");
        return 0;
    }
    if (argc >= 2) {
        const int i = atoi(argv[1]);
        if (i < 0 || (unsigned)i >= n) {
            printf("watch out of range (0-%u)\n", n ? n - 1u : 0u);
            return 1;
        }
        if (argc >= 3) {
            const int p = atoi(argv[2]);
            for (int k = 0; k < 8; k++) {
                uint8_t cur = 1;
                pharos_ui_ring_at((unsigned)i, NULL, NULL, &cur, NULL);
                if ((int)cur == p) {
                    break;
                }
                pharos_ui_ring_cycle_period((unsigned)i);
            }
        } else if (!pharos_ui_ring_toggle((unsigned)i)) {
            printf("refused: that is the last watch armed\n");
            return 1;
        }
    }
    printf("ring: %ums a lap, rotation %s\n", (unsigned)pharos_ui_ring_lap_ms(),
           pharos_ui_ring_running() ? "running" : "PAUSED");
    for (unsigned i = 0; i < n; i++) {
        const char *name = NULL;
        bool armed = false;
        uint8_t period = 1, st = 0;
        if (!pharos_ui_ring_at(i, &name, &armed, &period, &st)) {
            break;
        }
        printf("  %2u  %-9s %-3s  every %u lap(s)\n", i, name ? name : "?",
               armed ? "on" : "off", (unsigned)period);
    }
    printf("  ring <n> toggles; ring <n> <1-%u> sets how often\n",
           (unsigned)PTW_MAX_PERIOD);
    return 0;
}

static int cli_survey(int argc, char **argv)
{
    (void)argc; (void)argv;
    psv_report_t r;
    if (!pharos_survey_read((struct psv_report *)&r)) {
        printf("no survey yet\n");
        return 1;
    }
    printf("survey: %s  (%u min%s)\n", r.headline, (unsigned)r.minutes,
           r.truncated ? ", counts are a floor" : "");
    char line[40];
    for (unsigned i = 0; i < 16 && psv_line(&r, i, line, sizeof(line)); i++) {
        printf("  %s\n", line);
    }
    printf("  --\n");
    printf("  networks %u  open %u  no-MFP %u  WPS %u  weak %u  modern %u\n",
           r.networks, r.open, r.no_mfp, r.wps, r.weak, r.modern);
    printf("  devices %u naming %u networks (%u followable)\n", r.devices,
           r.names_leaked, r.trackable);
    printf("  tools seen %u, here now %u\n", r.tools, r.tools_present);
    return 0;
}

static int cli_tower(int argc, char **argv)
{
    (void)argc; (void)argv;
    /* Sixteen watches at about a hundred bytes each, plus the header - 1024
     * cut the list off around the twelfth and said nothing about it. */
    static char buf[2560];
    pharos_ui_tower_dump(buf, sizeof(buf));
    printf("%s", buf);
    return 0;
}

static int cli_tap(int argc, char **argv)
{
    if (argc < 2) {
        printf("usage: tap <0-%u>\n", PHAROS_HUD_ROWS - 1u);
        return 1;
    }
    const int r = atoi(argv[1]);
    if (r < 0 || r >= (int)PHAROS_HUD_ROWS) {
        printf("row out of range (0-%u)\n", PHAROS_HUD_ROWS - 1u);
        return 1;
    }
    pharos_ui_tap_row((unsigned)r);
    printf("tap row %d filed\n", r);
    return 0;
}

static int cli_rows(int argc, char **argv)
{
    (void)argc; (void)argv;
    const pharos_lens_t *l = pharos_lens_active();
    if (!l) {
        printf("no lens running\n");
        return 1;
    }
    if (!l->row) {
        printf("%s has no detail page\n", l->id);
        return 0;
    }
    printf("%s detail - %s | %s\n", l->id,
           l->row_head_left ? l->row_head_left : "",
           l->row_head_right ? l->row_head_right : "");
    static const char *tone[] = { "", "dim", "GOOD", "WARN", "BAD" };
    int opened = -1;
    const int cursor = pharos_ui_detail_cursor(&opened);
    struct pharos_lens_row r;
    unsigned i = 0;
    for (; i < 240u; i++) {
        memset(&r, 0, sizeof(r));
        if (!l->row(i, &r)) {
            break;
        }
        /* The marker is the point of printing this at all: which row the
         * centre tap would act on is the thing a photograph cannot settle. */
        printf("%s %2u  %-26s %-11s %s\n", ((int)i == cursor) ? " >" : "  ", i,
               r.left, r.right, (r.tone < 5) ? tone[r.tone] : "");
    }
    printf("  (%u rows, %u page(s) of %u)\n", i,
           i ? (i + PHAROS_HUD_ROWS - 1u) / PHAROS_HUD_ROWS : 1u, PHAROS_HUD_ROWS);
    if (cursor < 0) {
        printf("  detail page is not up (nav detail to open it)\n");
    } else if (l->row_edit || l->row_expand) {
        printf("  centre tap: %s row %d\n",
               l->row_edit ? "changes or opens" : "opens", cursor);
    }

    /* And what the opened row is showing, since that is a second page nothing
     * else can print. */
    if (opened >= 0 && l->row_expand) {
        printf("  -- row %d opened --\n", opened);
        for (unsigned k = 0; k < 240u; k++) {
            memset(&r, 0, sizeof(r));
            if (!l->row_expand((unsigned)opened, k, &r)) {
                break;
            }
            printf("     %2u  %-26s %-11s %s\n", k, r.left, r.right,
                   (r.tone < 5) ? tone[r.tone] : "");
        }
    }
    return 0;
}

/* `listen` - the background Bluetooth observer: whether it is on, what share
 * of the time it listens, and (for the bench) switching it or changing that
 * share. Passive in every mode; this changes when it listens, never whether
 * it answers. The hear-rate cost is read with `air`. */
static int cli_listen(int argc, char **argv)
{
    uint16_t w = 0, i = 0;
    if (argc >= 2 && strcmp(argv[1], "on") == 0) {
        printf("listen: background observer %s\n",
               pharos_radio_ble_background(true) ? "on" : "refused (no armed watch wants Bluetooth)");
    } else if (argc >= 2 && strcmp(argv[1], "off") == 0) {
        (void)pharos_radio_ble_background(false);
        printf("listen: background observer off\n");
    } else if (argc >= 4 && strcmp(argv[1], "duty") == 0) {
        const long ww = strtol(argv[2], NULL, 10), ii = strtol(argv[3], NULL, 10);
        if (ww < 0 || ii < 0 || ww > 1000 || ii > 1000 ||
            !pharos_radio_ble_background_duty((uint16_t)ww, (uint16_t)ii)) {
            printf("listen: refused - window 10 ms or more, at most half the interval\n");
            return 1;
        }
    } else if (argc >= 3 && strcmp(argv[1], "data") == 0) {
        /* Data frames for the detectors that overhear (the handshake
         * watch). From the next capture, a few seconds at most. */
        pharos_radio_overhear_data(strcmp(argv[2], "on") == 0);
    } else if (argc >= 2) {
        printf("listen | listen on | listen off | listen duty <window_ms> <interval_ms>"
               " | listen data on|off\n");
        return 1;
    }
    pharos_radio_ble_background_get(&w, &i);
    printf("bluetooth background: %s, listening %u ms in every %u (passive - answers nothing)\n",
           pharos_radio_ble_background_on() ? "on" : "off", (unsigned)w, (unsigned)i);
    printf("data frames for listeners: %s (handshakes, and who is talking)\n",
           pharos_radio_overhear_data_on() ? "on" : "off");
    return 0;
}

/* `drill` - the device tests itself: a training scenario played through the
 * real detection and alert path, nothing transmitted. `drill` lists them,
 * `drill <n>` plays one, `drill stop` ends it and clears what it left. */
static int cli_drill(int argc, char **argv)
{
    if (argc < 2) {
        printf("drill: play an attack to myself (nothing is transmitted)\n");
        for (unsigned i = 0; i < (unsigned)PR_SCENARIO_COUNT; i++) {
            printf("  drill %u   %s - %s\n", i, pr_scenario_name((pr_scenario_t)i),
                   pr_scenario_teaches((pr_scenario_t)i));
        }
        printf("  drill stop   end it and clear its findings\n");
        return 0;
    }
    if (strcmp(argv[1], "stop") == 0) {
        pharos_ui_drill_stop();
        printf("drill: stopped\n");
        return 0;
    }
    const unsigned n = (unsigned)strtoul(argv[1], NULL, 10);
    if (!pharos_ui_drill_start(n)) {
        printf("drill: no such scenario (try `drill`)\n");
        return 1;
    }
    printf("drill: playing '%s' - everything it raises is marked DRILL\n",
           pr_scenario_name((pr_scenario_t)n));
    return 0;
}

static int cli_guide(int argc, char **argv)
{
    (void)argc; (void)argv;
    pharos_ui_guide_start();
    printf("guide: replaying from step 1\n");
    printf("  each step waits for its own gesture; next and prev walk it, a hold on step 1 skips it\n");
    return 0;
}

static int cli_nav(int argc, char **argv)
{
    if (argc < 2) {
        printf("nav <detail|next|prev|select|home|down|up|left|right>\n");
        return 1;
    }
    const char *w = argv[1];
    pharos_nav_t n;
    if (strcmp(w, "detail") == 0)      n = PHAROS_NAV_DETAIL;
    else if (strcmp(w, "next") == 0)   n = PHAROS_NAV_NEXT;
    else if (strcmp(w, "prev") == 0)   n = PHAROS_NAV_PREV;
    else if (strcmp(w, "select") == 0) n = PHAROS_NAV_SELECT;
    else if (strcmp(w, "home") == 0)   n = PHAROS_NAV_HOME;
    else if (strcmp(w, "down") == 0)   n = PHAROS_NAV_PULL_DOWN;  /* swipe down */
    else if (strcmp(w, "up") == 0)     n = PHAROS_NAV_PUSH_UP;    /* swipe up   */
    else if (strcmp(w, "left") == 0)   n = PHAROS_NAV_SWIPE_NEXT; /* swipe left */
    else if (strcmp(w, "right") == 0)  n = PHAROS_NAV_SWIPE_PREV; /* swipe right */
    else if (strcmp(w, "action") == 0) n = PHAROS_NAV_ACTION;     /* a face's button */
    else {
        printf("unknown direction: %s\n", w);
        return 1;
    }
    pharos_ui_request_nav(n);
    printf("nav %s filed\n", w);
    return 0;
}

static int cli_rotate(int argc, char **argv)
{
    if (argc < 2) {
        printf("rotation is %d degrees; usage: rotate <0|90|180|270>\n",
               pharos_bsp_rotation());
        return 0;
    }
    const int deg = atoi(argv[1]);
    if (!pharos_bsp_rotate(deg)) {
        printf("rotate takes 0, 90, 180 or 270\n");
        return 1;
    }
    printf("rotated to %d degrees (saved - it will come back this way)\n", deg);
    return 0;
}

/* `lens` - switch lenses from the CLI, same order as the touch zones. */
static int cli_lens(int argc, char **argv)
{
    if (argc < 2) {
        for (unsigned i = 0; i < pharos_lens_count(); i++) {
            const pharos_lens_t *l = pharos_lens_at(i);
            const pharos_lens_t *a = pharos_lens_active();
            /* 16, not 14: "train.footprint" is fifteen characters, so a
             * 14-wide column swallowed the separator and the summaries after
             * it lost their alignment - and anything parsing this list on two
             * spaces lost that lens entirely. */
            printf("  %c %-16s %s\n", (a && a == l) ? '*' : ' ', l->id, l->summary);
        }
        return 0;
    }
    printf(pharos_ui_request_lens(argv[1]) ? "starting: %s\n" : "no such lens: %s\n",
           argv[1]);
    return 0;
}

/* `screen` - force a repaint and prove the pixel path end to end. If this
 * shows something and the lenses do not, the fault is in the UI loop; if it
 * shows nothing, the fault is below LVGL. */
static int cli_screen(int argc, char **argv)
{
    const bool on = !(argc >= 2 && strcmp(argv[1], "off") == 0);
    if (argc >= 2 && strcmp(argv[1], "dump") == 0) {
        /* The live widget tree, not a model of it. See the note on
         * pharos_bsp_screen_dump(). */
        return pharos_bsp_screen_dump() ? 0 : 1;
    }
    if (argc >= 2 && strcmp(argv[1], "fx") == 0) {
        /* `screen fx [mask]`: effects off, by bit. See pharos_hud_fx_off(). */
        const uint32_t m = (argc >= 3) ? (uint32_t)strtoul(argv[2], NULL, 0) : 0u;
        pharos_hud_fx_off(m);
        printf("fx: off-mask 0x%02x (1 ping, 2 sweep, 4 pop, 8 glance, 16 float, 32 dip; 0 = all on)\n",
               (unsigned)m);
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "hold") == 0) {
        /* `screen hold [0-1000]`: the hold ring stopped there, or played. */
        const int v = (argc >= 3) ? (int)strtol(argv[2], NULL, 10) : -1;
        if (!pharos_bsp_display_lock(500)) {
            printf("the display is busy\n");
            return 1;
        }
        pharos_hud_hold_show(v);
        pharos_bsp_display_unlock();
        printf("hold ring: %s\n", v < 0 ? "playing" : "stopped there; `screen hold 0` clears it");
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "splash") == 0) {
        /* `screen splash [seconds]`: the boot screen again, to look at. */
        const unsigned s = (argc >= 3) ? (unsigned)strtoul(argv[2], NULL, 10) : 0u;
        pharos_ui_splash_replay(s * 1000u);
        printf("splash: showing it again%s\n", s ? "" : " for as long as at boot");
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "colour") == 0) {
        if (!pharos_bsp_display_lock(500)) {
            printf("could not take the LVGL lock - the display task is not running\n");
            return 1;
        }
        pharos_hud_colourbars();
        pharos_bsp_display_unlock();
        printf("colour bars pushed. Top to bottom the patches are LABELLED:\n");
        printf("  RED  GREEN  BLUE  YELLOW  WHITE  BLACK\n");
        printf("If a patch does not match its own label, the panel's channel\n");
        printf("order is wrong - tell me which label showed which colour.\n");
        printf("Run 'screen test' to go back, or switch lenses.\n");
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "test") == 0) {
        if (!pharos_bsp_display_lock(500)) {
            printf("could not take the LVGL lock - the display task is not running\n");
            return 1;
        }
        pharos_hud_create();
        const struct pharos_hud_card t = {
            .kicker = "SCREEN TEST",
            .rgb = 0x3DDC84,
            .title = "Pixels work",
            .when = "pushed from the console",
            .explain = "If you can read this, the panel, the font and the "
                       "paint path are all working.",
            .hint = "hold: home",
        };
        pharos_hud_card(&t);
        pharos_bsp_display_unlock();
        printf("test pattern pushed - look at the panel\n");
        return 0;
    }
    pharos_bsp_brightness(on ? 255 : 0);
    printf("brightness %s\n", on ? "100%" : "0%");
    return 0;
}

void pharos_console_start(void)
{
    esp_console_repl_t *repl = NULL;
    esp_console_repl_config_t rc = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    rc.prompt = "pharos>";
    rc.max_cmdline_length = PC_MAX_LINE;
    /* Headroom: command handlers print, format and read lens snapshots. Lens
     * activation is deliberately NOT done here (see glue_activate), which is
     * what keeps this modest. */
    rc.task_stack_size = 6144;

    esp_err_t err;
#if defined(CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG)
    esp_console_dev_usb_serial_jtag_config_t hw =
        ESP_CONSOLE_DEV_USB_SERIAL_JTAG_CONFIG_DEFAULT();
    err = esp_console_new_repl_usb_serial_jtag(&hw, &rc, &repl);
#elif defined(CONFIG_ESP_CONSOLE_USB_CDC)
    esp_console_dev_usb_cdc_config_t hw = ESP_CONSOLE_DEV_CDC_CONFIG_DEFAULT();
    err = esp_console_new_repl_usb_cdc(&hw, &rc, &repl);
#else
    esp_console_dev_uart_config_t hw = ESP_CONSOLE_DEV_UART_CONFIG_DEFAULT();
    err = esp_console_new_repl_uart(&hw, &rc, &repl);
#endif
    if (err != ESP_OK || !repl) {
        ESP_LOGE("console", "REPL init failed: %s", esp_err_to_name(err));
        return;
    }

    esp_console_register_help_command();

    /* Every command from the receive-only table, registered for real - so tab
     * completion and `help` reflect the tested table rather than a copy. */
    unsigned n = 0;
    const pc_cmd_t *tbl = pc_table(&n);
    for (unsigned i = 0; i < n; i++) {
        if (strcmp(tbl[i].name, "help") == 0) {
            continue; /* esp_console provides its own */
        }
        const esp_console_cmd_t c = {
            .command = tbl[i].name,
            .help = tbl[i].summary,
            .hint = tbl[i].usage,
            .func = &cli_forward,
        };
        esp_console_cmd_register(&c);
    }

    const esp_console_cmd_t diag = {
        .command = "diag",
        .help = "board, display, radio and fence state",
        .hint = NULL,
        .func = &cli_diag,
    };
    esp_console_cmd_register(&diag);

    const esp_console_cmd_t air = {
        .command = "air",
        .help = "the radio, measured: airtime, losses, switch cost, overhearing",
        .hint = "[reset]",
        .func = &cli_air,
    };
    esp_console_cmd_register(&air);

    const esp_console_cmd_t rotate = {
        .command = "rotate",
        .help = "set panel rotation: 0, 90, 180 or 270 (saved)",
        .hint = "<0|90|180|270>",
        .func = &cli_rotate,
    };
    esp_console_cmd_register(&rotate);

    const esp_console_cmd_t nav = {
        .command = "nav",
        .help = "drive the screen as a finger would",
        .hint = "<detail|next|prev|select|home>",
        .func = &cli_nav,
    };
    esp_console_cmd_register(&nav);

    const esp_console_cmd_t guide = {
        .command = "guide",
        .help = "replay the first-run tour of the screen",
        .hint = NULL,
        .func = &cli_guide,
    };
    esp_console_cmd_register(&guide);

    const esp_console_cmd_t listen = {
        .command = "listen",
        .help = "the background Bluetooth observer: status, on/off, duty (passive)",
        .hint = "[on|off|duty <window_ms> <interval_ms>]",
        .func = &cli_listen,
    };
    esp_console_cmd_register(&listen);

    const esp_console_cmd_t drill = {
        .command = "drill",
        .help = "play an attack to myself through the real alert path (no transmission)",
        .hint = "[n|stop]",
        .func = &cli_drill,
    };
    esp_console_cmd_register(&drill);

    const esp_console_cmd_t motion = {
        .command = "motion",
        .help = "the accelerometer: still, walking, or moving",
        .hint = NULL,
        .func = &cli_motion,
    };
    esp_console_cmd_register(&motion);

    const esp_console_cmd_t imu = {
        .command = "imu",
        .help = "is the motion sensor there, and what does it read?",
        .hint = NULL,
        .func = &cli_imu,
    };
    esp_console_cmd_register(&imu);

    const esp_console_cmd_t devices = {
        .command = "devices",
        .help = "export the device inventory for offline CVE lookup",
        .hint = "[full]",
        .func = &cli_devices,
    };
    esp_console_cmd_register(&devices);

    const esp_console_cmd_t ring = {
        .command = "ring",
        .help = "choose which watches the home screen carries",
        .hint = "[reset | <n> [1-4]]",
        .func = &cli_ring,
    };
    esp_console_cmd_register(&ring);

    const esp_console_cmd_t survey = {
        .command = "survey",
        .help = "what this place is like: everything seen this session",
        .hint = NULL,
        .func = &cli_survey,
    };
    esp_console_cmd_register(&survey);

    const esp_console_cmd_t tower = {
        .command = "tower",
        .help = "the watchtower ring: whose turn, and what each watch found",
        .hint = NULL,
        .func = &cli_tower,
    };
    esp_console_cmd_register(&tower);

    const esp_console_cmd_t tap = {
        .command = "tap",
        .help = "touch a detail row, as a finger would",
        .hint = "<0-3>",
        .func = &cli_tap,
    };
    esp_console_cmd_register(&tap);

    const esp_console_cmd_t rows = {
        .command = "rows",
        .help = "print what the detail page is showing for the active lens",
        .hint = NULL,
        .func = &cli_rows,
    };
    esp_console_cmd_register(&rows);

    const esp_console_cmd_t ble = {
        .command = "ble",
        .help = "list every BLE advertiser in range, named or not",
        .hint = NULL,
        .func = &cli_ble,
    };
    esp_console_cmd_register(&ble);

    const esp_console_cmd_t alarm = {
        .command = "alarm",
        .help = "the alarm: on | off | vol <0-100> | test",
        .hint = "[on|off|vol|test]",
        .func = &cli_alarm,
    };
    esp_console_cmd_register(&alarm);

    const esp_console_cmd_t lens = {
        .command = "lens",
        .help = "list lenses, or switch to one by id",
        .hint = "[id]",
        .func = &cli_lens,
    };
    esp_console_cmd_register(&lens);

    const esp_console_cmd_t screen = {
        .command = "screen",
        .help = "screen test | colour | dump | splash [s] | hold [0-1000] | on | off - dump sends the real screen",
        .hint = "[test|splash|on|off]",
        .func = &cli_screen,
    };
    esp_console_cmd_register(&screen);

    printf("\nPharos CLI - type 'help'. Receive-only; nothing here transmits.\n"
           "  touch: tap LEFT/RIGHT of the glass to change lens, long-press = stop\n"
           "  BOOT button: short press = next lens, hold = stop\n"
           "  'rotate 90' if the screen is sideways, 'diag' if it is dark\n");
    esp_console_start_repl(repl);
}

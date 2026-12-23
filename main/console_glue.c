/* Pharos - console serial glue
 *
 * Wires the pure, host-tested command console (pharos_console) to the live
 * firmware and pumps it from a serial task. Type commands over USB; they drive
 * the real lenses. The console engine itself has no way to transmit - see
 * pharos_console.h - so this surface is receive-only like everything else.
 *
 * Two kinds of command live here. The host-tested ones route the safe,
 * always-available operations (activate a lens, stop, region, show the
 * fence, camp Watch, aim Locate, status) and are wired in this file. The
 * bench ones - drill, air, devices, tower, rows, screen and the rest - are in
 * console/, one file per topic, and listed in k_bench below. `report` is
 * deliberately not wired - see build_ops() - and says so when typed.
 */
#include <stdio.h>
#include <string.h>

#include "esp_console.h"
#include "esp_err.h"
#include "esp_log.h"

#include "console/console_cmds.h"
#include "pharos_ui.h"

#include "pharos_console.h"
#include "pharos_lens.h"
#include "pharos_radio.h"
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

/* The bench commands, from console/. `help` prints them in this order. */
static const esp_console_cmd_t k_bench[] = {
    { .command = "diag", .func = &cli_diag,
      .help = "board, display, radio and fence state",
      .hint = "[hang|crashes clear]" },
    { .command = "air", .func = &cli_air,
      .help = "the radio, measured: airtime, losses, switch cost, overhearing",
      .hint = "[reset|stall [hard]|ears off|silent|real]" },
    { .command = "rotate", .func = &cli_rotate,
      .help = "set panel rotation: 0, 90, 180 or 270 (saved)",
      .hint = "<0|90|180|270>" },
    { .command = "nav", .func = &cli_nav,
      .help = "drive the screen as a finger would",
      .hint = "<detail|next|prev|select|home>" },
    { .command = "guide", .func = &cli_guide,
      .help = "replay the first-run tour of the screen",
      .hint = NULL },
    { .command = "listen", .func = &cli_listen,
      .help = "the background Bluetooth observer: status, on/off, duty (passive)",
      .hint = "[on|off|duty <window_ms> <interval_ms>]" },
    { .command = "drill", .func = &cli_drill,
      .help = "play an attack to myself through the real alert path (no transmission)",
      .hint = "[n|stop]" },
    { .command = "motion", .func = &cli_motion,
      .help = "the accelerometer: still, walking, or moving",
      .hint = NULL },
    { .command = "imu", .func = &cli_imu,
      .help = "is the motion sensor there, and what does it read?",
      .hint = NULL },
    { .command = "devices", .func = &cli_devices,
      .help = "export the device inventory for offline CVE lookup",
      .hint = "[full]" },
    { .command = "ring", .func = &cli_ring,
      .help = "choose which watches the home screen carries",
      .hint = "[reset | <n> [1-4]]" },
    { .command = "survey", .func = &cli_survey,
      .help = "what this place is like: everything seen this session",
      .hint = NULL },
    { .command = "tower", .func = &cli_tower,
      .help = "the watchtower ring: whose turn, and what each watch found",
      .hint = NULL },
    { .command = "tap", .func = &cli_tap,
      .help = "touch a detail row, as a finger would",
      .hint = "<0-3>" },
    { .command = "rows", .func = &cli_rows,
      .help = "print what the detail page is showing for the active lens",
      .hint = NULL },
    { .command = "ble", .func = &cli_ble,
      .help = "list every BLE advertiser in range, named or not",
      .hint = NULL },
    { .command = "alarm", .func = &cli_alarm,
      .help = "the alarm: on | off | vol <0-100> | test",
      .hint = "[on|off|vol|test]" },
    { .command = "lens", .func = &cli_lens,
      .help = "list lenses, or switch to one by id",
      .hint = "[id]" },
    { .command = "screen", .func = &cli_screen,
      .help = "screen test | colour | dump | splash [s] | hold [0-1000] | on | off - dump sends the real screen",
      .hint = "[test|splash|on|off]" },
};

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

    for (unsigned i = 0; i < sizeof(k_bench) / sizeof(k_bench[0]); i++) {
        esp_console_cmd_register(&k_bench[i]);
    }

    printf("\nPharos CLI - type 'help'. Receive-only; nothing here transmits.\n"
           "  touch: tap LEFT/RIGHT of the glass to change lens, long-press = stop\n"
           "  BOOT button: short press = next lens, hold = stop\n"
           "  'rotate 90' if the screen is sideways, 'diag' if it is dark\n");
    esp_console_start_repl(repl);
}

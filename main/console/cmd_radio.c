/* Pharos console - the radio: airtime, the Bluetooth observer, who is
 * advertising. Nothing here transmits. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_timer.h"

#include "console_cmds.h"
#include "pharos_air.h"
#include "pharos_lens.h"
#include "pharos_radio.h"
#include "pharos_ui.h"

/* `air` - the radio, measured: where it listened, what it lost, what a
 * channel switch and a lens switch cost, and how much the armed watches
 * overheard. `air reset` zeroes the counters (the pilots are kept). Nothing
 * here is a verdict; it is the instrument the schedule is tuned against. */
int cli_air(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "reset") == 0) {
        pharos_radio_meter_reset();
        printf("air: counters zeroed\n");
        return 0;
    }
    /* THE BENCH'S TWO FAULTS. `air stall` stops the running capture
     * delivering frames and tells nothing else, which is the fault the
     * silence watchdog exists for: it should restart the receiver after
     * twenty seconds of listening. `air stall hard` leaves a receiver that
     * would not restart, until the next lens starts one. `air ears` only
     * changes what the front page says, to photograph it. */
    if (argc > 1 && strcmp(argv[1], "stall") == 0) {
        const bool hard = argc > 2 && strcmp(argv[2], "hard") == 0;
        pharos_radio_bench_stall(hard);
        printf("air: the receiver will stall at its next hop (%s)\n",
               hard ? "and will not restart" : "silently");
        return 0;
    }
    if (argc > 1 && strcmp(argv[1], "ears") == 0) {
        int e = -1;
        if (argc > 2 && strcmp(argv[2], "off") == 0) e = (int)PAIR_EARS_OFF;
        else if (argc > 2 && strcmp(argv[2], "silent") == 0) e = (int)PAIR_EARS_SILENT;
        pharos_ui_ears_force(e);
        printf("air: the front page %s\n",
               e < 0 ? "tells the truth about the receiver again"
                     : e == (int)PAIR_EARS_OFF ? "now says the receiver is off (it is not)"
                                               : "now says nothing is heard (not so)");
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
    /* Said only when it is not nothing: a retune the driver refused, by
     * channel, and frames it stamped with a channel the hopper was not on. */
    if (m.sw_refused || m.ch_other) {
        printf("  refused : %lu switches, on channels", (unsigned long)m.sw_refused);
        for (unsigned c = 1; c < 16u; c++) {
            if (m.sw_refused_mask & (1u << c)) {
                printf(" %u", c);
            }
        }
        printf("%s; %lu frames stamped with another channel\n",
               m.sw_refused_mask ? "" : " none", (unsigned long)m.ch_other);
    }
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
        pharos_radio_health_t h;
        pharos_radio_health(&h);
        static const char *const ears[] = { "hearing", "SILENT", "OFF" };
        printf("ears      : %s - %s%s, last frame %lu ms of listening ago, off %lu ms"
               " (now %lu ms)\n",
               ears[pair_ears(h.on, h.off_ms, h.unheard_ms, h.refused_run)],
               h.on ? "receiver on" : "receiver off",
               h.background ? " (background sweep)" : "",
               (unsigned long)h.unheard_ms, (unsigned long)h.off_ms,
               (unsigned long)m.deaf_open_ms);
        printf("  starts  : %lu failed, %lu restarts after silence (%lu would not)\n",
               (unsigned long)m.start_fail, (unsigned long)m.revives,
               (unsigned long)m.revive_fail);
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

/* `listen` - the background Bluetooth observer: whether it is on, what share
 * of the time it listens, and (for the bench) switching it or changing that
 * share. Passive in every mode; this changes when it listens, never whether
 * it answers. The hear-rate cost is read with `air`. */
int cli_listen(int argc, char **argv)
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

/* Provided by the Rival lens component. */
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
int cli_ble(int argc, char **argv)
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

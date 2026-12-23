/* Pharos - the radio HAL, and the fence around it
 *
 * This is the only component in Pharos that touches esp_wifi and NimBLE, and
 * it exposes exactly one shape of power: receive. There is no transmit call
 * in this header, there is no transmit call behind it, and the build is rigged
 * so that a transmit call cannot be linked in even by accident. That is not a
 * slogan - it is four mechanisms, and CI checks all four:
 *
 *   1. Capability gate. Every entry point checks the active lens' declared
 *      capabilities (pharos_lens_active_caps). There is no CAP_WIFI_TX bit to
 *      hold, so no lens can ask to transmit; a lens that has not declared even
 *      CAP_WIFI_RX is refused receive.
 *
 *   2. Link-time wrap fence. The Espressif transmit primitives
 *      (esp_wifi_80211_tx, esp_wifi_set_mode with an AP bit, esp_now_send,
 *      esp_wifi_deauth_sta) are redirected with -Wl,--wrap to abort traps in
 *      tx_fence.c. If any code in any component calls one, the firmware
 *      panics at the call site instead of emitting a frame. See the linker
 *      fragment in this component's CMakeLists.
 *
 *   3. Build-time role fence. NimBLE is configured observer-only: the
 *      broadcaster and peripheral roles are compiled out, so the advertising
 *      and connection code is not in the image to be reached.
 *
 *   4. Source audit. tools/check_tx_fence.sh greps every source file for the
 *      transmit primitives and fails the build if one appears outside
 *      tx_fence.c's wrap targets.
 *
 * Receive-only is the product. A tool that promises it is listening, and could
 * be made to transmit by a one-line change, is a tool nobody should deploy in
 * a building they do not own. Pharos is built so that promise survives contact
 * with a hurried patch.
 */
#ifndef PHAROS_RADIO_H
#define PHAROS_RADIO_H

#include <stdbool.h>
#include <stdint.h>

#include "pharos_bus.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- channel plans -------------------------------------------------- */

#define PHAROS_CHAN_MIN 1
#define PHAROS_CHAN_MAX 14 /* region-clamped at runtime; see pharos_region */

typedef enum {
    PHAROS_HOP_SURVEY = 0, /* even sweep of the plan, for a broad look     */
    PHAROS_HOP_CAMP,       /* hold one channel: the way to earn confidence */
    PHAROS_HOP_WEIGHTED,   /* dwell longer where frames are landing        */
} pharos_hop_t;

typedef struct {
    uint8_t channels[PHAROS_CHAN_MAX];
    uint8_t n_channels;
    uint16_t dwell_ms;   /* per channel                         */
    pharos_hop_t hop;
    bool want_mgmt;      /* deliver management frames           */
    bool want_data;      /* deliver data frame headers          */
    bool want_ctrl;      /* deliver control frames              */
    /* COUNT FRAMES THAT FAILED THEIR CHECKSUM.
     *
     * esp_wifi's own header says of this filter: "do not open it in general".
     * It is right - on a busy channel the corrupt frames outnumber the good
     * ones and every consumer pays for garbage it cannot use. So it is opt-in,
     * and the frames are TALLIED AND DROPPED in the callback rather than
     * pushed onto the bus: the count is the signal, the bytes are not. */
    bool want_fcsfail;
} pharos_scan_plan_t;

/* A broad 2.4 GHz survey across the region's legal channels. */
pharos_scan_plan_t pharos_scan_plan_survey(void);
/* Camp on one channel - the plan the UI switches to when the operator wants
 * to raise a verdict's confidence ceiling. */
pharos_scan_plan_t pharos_scan_plan_camp(uint8_t channel);

/* ---- lifecycle ------------------------------------------------------ */

/* Bring the Wi-Fi driver up in promiscuous receive. Refuses, returning false,
 * if the active lens has not declared CAP_WIFI_RX. Frames land on `bus` as
 * pharos_ev_dot11_t summaries; the raw body is not kept anywhere. */
bool pharos_radio_rx_start(const pharos_scan_plan_t *plan, pharos_bus_t *bus);
void pharos_radio_rx_stop(void);
/* Is a capture running right now - a lens's own or the background sweep. */
bool pharos_radio_rx_running(void);

/* THE BACKGROUND SWEEP: Wi-Fi for the listening detectors when the lens on
 * the glass has no receiver of its own (the microphone lens and the pages).
 * An ordinary sweep of every channel into a ring the radio owns; the pump
 * drains pharos_radio_wifi_background_bus() and delivers with no active lens.
 * Refused, returning false, unless a LISTENING lens holds both Wi-Fi
 * capabilities and asked for something Wi-Fi, and while a lens's own capture
 * is running. A lens's rx_start always takes the receiver from it. Called on
 * the task that switches lenses, like every other start and stop. */
bool pharos_radio_wifi_background(bool on);
bool pharos_radio_wifi_background_on(void);
pharos_bus_t *pharos_radio_wifi_background_bus(void);

/* IS THE RECEIVER HEARING? The facts, for whoever has to say so on the
 * glass; the judgement is ptw_ears() in pharos_tower.h. */
typedef struct {
    bool on;                 /* a capture is running                        */
    bool background;         /* ...and it is the background sweep           */
    uint32_t on_ms;          /* how long this capture has run               */
    uint32_t off_ms;         /* receiver off for this long (0 while on)     */
    uint32_t unheard_ms;     /* LISTENING time since the last decoded frame */
    uint32_t start_fail;     /* starts failed since one last worked         */
    uint32_t refused;        /* channel switches the driver refused, ever   */
    uint32_t refused_run;    /* ...and how many in a row, up to now         */
    uint16_t refused_mask;   /* ...and on which channels                    */
} pharos_radio_health_t;
void pharos_radio_health(pharos_radio_health_t *out);
/* Bench only: make the running capture stop delivering frames without saying
 * so (the silence watchdog should restart it), or `hard`, leave it as a
 * receiver that would not restart. Nothing is transmitted either way. */
void pharos_radio_bench_stall(bool hard);

/* BLE observer (scan-only). Refuses without CAP_BLE_SCAN. NimBLE is built
 * observer-only, so this cannot advertise or connect. */
/* THE RING THE HOP TASK PUBLISHES CHANNEL DWELLS INTO.
 *
 * Separate from the lens' own ring because it has a different producer: frames
 * arrive on the Wi-Fi driver's task, dwells on the hopper. pharos_bus is
 * single-producer by implementation, so they cannot share one - they did, and
 * because the payload is a union a torn write could hand the consumer an event
 * whose type said one thing and whose body was partly the other.
 *
 * NULL when no capture is running. The analytics loop drains it alongside the
 * active lens' own ring and delivers to the same on_event. */
pharos_bus_t *pharos_radio_dwell_bus(void);

bool pharos_radio_ble_scan_start(pharos_bus_t *bus);
void pharos_radio_ble_scan_stop(void);

/* THE BACKGROUND OBSERVER: Bluetooth heard all the time, at a low duty, into
 * a ring the radio owns, for every detector that asked to overhear it. It
 * steps aside while a lens runs its own (faster) scan and resumes when that
 * stops. Passive, like every scan here. Refused unless a listening lens
 * both holds PHAROS_CAP_BLE_SCAN and wants PHAROS_WANT_BLE. See the note in
 * pharos_radio.c for why the duty is what it is. */
/* MEASURED on this board with `air` (pilot beacons heard, 150 s a setting,
 * 2026-12-02; the 20/100 row also over a 72-minute run):
 *
 *     Bluetooth off                     100 %
 *     background 10 ms in every 200      95 %
 *     background 10 ms in every 100      90 %   (the default until v4.8.0; now 10 in 87)
 *     background 20 ms in every 100      82 %   (75 % over 72 minutes)
 *     a lens's own scan, 30 in 60        44-57 %
 *
 * A tenth of the time is enough for what overhears it: a Flipper advertises
 * several times a second, pairing spam tens of times a second, and a
 * separated tag every two seconds (caught about three times a minute at
 * this duty, where "is it following me" is a question about minutes).
 * `listen duty <window> <interval>` changes it on the bench. */
#define PHAROS_BLE_BG_WINDOW_MS 10u
/* NOT A ROUND NUMBER, ON PURPOSE. Pairing-spam tools send every 20, 50 or
 * 100 ms, and a scan opened every 100 ms falls into step with them: heard
 * every time or not at all, for as long as the two take to drift apart. On
 * the board twelve seconds of a flood went by unheard. Played against such a
 * tool from a random start (test_rival), half the attacks at ten a second
 * were called in 10 s and the slowest took 57; at 87 ms, 6 s and 9. */
#define PHAROS_BLE_BG_ITVL_MS   87u
bool pharos_radio_ble_background(bool on);
bool pharos_radio_ble_background_on(void);
/* The ring the pump drains; NULL until the observer has first been asked for. */
pharos_bus_t *pharos_radio_ble_background_bus(void);
/* Bench control: change the duty (window at most half the interval). */
bool pharos_radio_ble_background_duty(uint16_t window_ms, uint16_t interval_ms);
void pharos_radio_ble_background_get(uint16_t *window_ms, uint16_t *interval_ms);

/* THE SCAN THAT IS RUNNING RIGHT NOW: its window and interval in ms - a
 * lens's own (30 in 60), the background observer's, or 0 and 0 when nothing
 * is scanning at all.
 *
 * Not the same question as "is the background observer asked for". While
 * ANY lens scans for itself the observer steps aside, and that lens's
 * advertisements are handed on to every detector that overhears Bluetooth -
 * so for those five seconds a listener hears half the air, not a tenth. A
 * detector that counts per second of hearing has to be told which, or the
 * same three earbuds look five times busier every time Roster takes a turn. */
void pharos_radio_ble_scan_now(uint16_t *window_ms, uint16_t *interval_ms);

/* ---- introspection -------------------------------------------------- */

uint8_t pharos_radio_channel(void);
bool pharos_radio_is_camped(void);

/* ---- DATA FRAMES FOR THE DETECTORS THAT OVERHEAR -----------------------
 *
 * The promiscuous filter used to be the active lens's alone: under the six
 * watches that ask only for management frames, no data frame reached anyone,
 * so a detector that needs them - the handshake watch, whose evidence IS a
 * data frame - was deaf for every turn but its own.
 *
 * With this on (the default) every capture takes data frames. A lens that
 * asked for them gets them all, as before. Under a lens that did not, they
 * are thinned in the receive callback before they cost anything: every
 * handshake message is kept, and otherwise one frame per pair of addresses
 * per half second (pair_talk_due) - enough to know who is talking, a few
 * events a second instead of thousands. Still receive-only: this changes
 * what the receiver passes up, never what it sends, which is nothing.
 *
 * Takes effect at the next capture start. */
void pharos_radio_overhear_data(bool on);
bool pharos_radio_overhear_data_on(void);

/* WHAT THE RECEIVER IS DOING RIGHT NOW, for a detector that has to tell an
 * absence from a gap: the channel it is on, when it arrived there, and
 * whether data frames are being delivered (in full or thinned). A hop is a
 * new arrival even back to the same channel. channel 0: not receiving. */
void pharos_radio_hearing(uint8_t *channel, uint64_t *since_us, bool *data);

/* Per mille of recent wall time spent on `channel`. This is the number the
 * engines multiply their confidence ceiling by: camped => ~1000, hopping =>
 * roughly 1000 / n_channels. */
uint16_t pharos_radio_dwell_permil(uint8_t channel);

typedef struct {
    uint32_t frames_seen;
    uint32_t frames_dropped;  /* driver-side, before our bus            */
    uint32_t channel_changes;
    uint32_t ble_reports;
    uint8_t current_channel;
    bool camped;
} pharos_radio_stats_t;

void pharos_radio_stats(pharos_radio_stats_t *out);

/* DISCONNECT FRAMES, COUNTED WHOEVER HOLDS THE RADIO.
 *
 * Every frame goes to ONE lens - the active one - and six of the seven
 * watches in the default ring do not count disconnects. So a flood that
 * started while Twin or Roster held the radio was parsed, discarded, and
 * found only when Watch's turn came round, up to thirty seconds later. This
 * tally lives in the receive callback itself: a count over the last two
 * seconds, where the newest was heard and what it claimed to be, so the
 * ring can hand the radio to Watch the moment the air turns hostile. It is
 * a trigger, not a verdict - Watch still judges. */
typedef struct {
    uint32_t recent;     /* disconnect frames in the last ~2 s        */
    uint64_t last_us;    /* when the newest was heard, 0 = never      */
    uint8_t channel;     /* receiver channel at that moment           */
    uint8_t claimed[6];  /* the address the newest claimed to be from */
    bool broadcast;      /* the newest was aimed at everybody         */
} pharos_disconnect_tally_t;

void pharos_radio_disconnects(pharos_disconnect_tally_t *out);

/* THE AIR LEDGER, AS THE RADIO KEEPS IT (see pharos_air.h).
 *
 * Per mille of the last `span_ms` the receiver spent on `channel`, and per
 * mille of offered events its ring accepted. Unlike pharos_radio_dwell_permil
 * these survive a restart of the receiver and a change of lens, so a detector
 * that is handed the radio - or is not holding it at all - is told how much
 * of its evidence's lifetime was really heard, not "all of it" because the
 * counters were just zeroed. */
uint16_t pharos_radio_air_permil(uint8_t channel, uint32_t span_ms);
/* Which channels the receiver has been to in about the last `span_ms`
 * (bit n = channel n; see pair_visited), the one it is on now included.
 * Zero while the receiver is stopped. */
uint16_t pharos_radio_air_visited(uint32_t span_ms);
uint16_t pharos_radio_air_yield_permil(uint32_t span_ms);

/* THE RADIO, MEASURED. Nothing here feeds a verdict; it exists so the
 * numbers every scheduling decision depends on are read off the board rather
 * than assumed: how long a channel switch and a lens switch really take, how
 * long the receiver is deaf, what the callback costs, and - through one
 * steady beacon per channel used as a metronome - how many frames the driver
 * loses without saying so, with the Bluetooth observer running and without.
 * Whole-boot counters; `air reset` on the console zeroes them. */
#define PHAROS_METER_CH 15u
typedef struct {
    uint32_t frames;                    /* decoded 802.11 frames             */
    uint32_t ring_ok, ring_drop;        /* pushes our ring took / refused    */
    uint32_t ble_reports;
    uint32_t cb_n, cb_us_sum, cb_us_max;   /* inside the receive callback    */
    /* Data frames under a lens that did not ask for them: handed on / dropped
     * in the callback. See pharos_radio_overhear_data(). */
    uint32_t data_kept, data_thinned;
    uint32_t sw_n, sw_us_sum, sw_us_max;   /* one channel switch             */
    /* Switches the driver refused, and which channels (bit n = channel n). */
    uint32_t sw_refused;
    uint16_t sw_refused_mask;
    /* Frames the driver stamped with a channel other than the hopper's. */
    uint32_t ch_other;
    uint32_t start_fail;                /* captures that would not start     */
    /* A receiver that listened to nothing was restarted / would not restart. */
    uint32_t revives, revive_fail;
    uint32_t starts, start_ms_last, start_ms_max;
    uint32_t stops, stop_ms_last, stop_ms_max, hop_wait_ms_max;
    uint32_t deaf_ms_total;             /* receiver off between captures     */
    uint32_t deaf_open_ms;              /* of which: the gap open right now  */
    uint32_t on_ms[PHAROS_METER_CH];    /* listening time per channel        */
    /* The metronome: per channel, and split by whether BLE was scanning. */
    uint32_t pilot_heard[PHAROS_METER_CH], pilot_on_ms[PHAROS_METER_CH];
    /* [0] Bluetooth idle, [1] a lens's own scan, [2] the background observer. */
    uint32_t pilot_heard_ble[3], pilot_on_ms_ble[3];
    uint16_t pilot_tu[PHAROS_METER_CH];
    uint8_t pilot[PHAROS_METER_CH][6];
    uint8_t pilot_set[PHAROS_METER_CH];
} pharos_radio_meter_t;
void pharos_radio_meter(pharos_radio_meter_t *out);
void pharos_radio_meter_reset(void);

/* The fence's own view of itself, for the self-audit lens and the boot log.
 * A firmware image that cannot fill this in honestly should not ship. */
typedef struct {
    bool wrap_linked;       /* --wrap fence present in this image       */
    bool ble_observer_only; /* NimBLE roles compiled out               */
    bool tx_symbols_absent; /* no transmit primitive linked            */
    uint32_t tx_attempts;   /* times the fence caught a call (target 0) */
} pharos_tx_fence_t;

void pharos_radio_fence_status(pharos_tx_fence_t *out);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_RADIO_H */

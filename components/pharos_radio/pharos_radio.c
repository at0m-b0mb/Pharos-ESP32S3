/* Pharos - the radio HAL implementation
 *
 * Receive-only, capability-gated, region-clamped. The interesting logic in
 * here is small and deliberate; the promiscuous callback is the one piece of
 * code in the project with a hard real-time budget, so it does the minimum -
 * parse the fixed header, timestamp it, push a summary - and hands everything
 * else to the analytics core through the bus.
 *
 * The ESP-IDF entry points are declared weak-ish behind PHAROS_HOST so this
 * file also compiles in a host harness for the parts that do not need a
 * radio (channel clamping, dwell bookkeeping). The radio itself is only real
 * on target.
 */
#include "pharos_radio.h"

#include <string.h>

#include "pharos_air.h"
#include "pharos_dot11.h"
#include "pharos_wps.h"
#include "pharos_lens.h"
#include "pharos_region.h"

#if !defined(PHAROS_HOST)
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
/* NimBLE, compiled observer-only (see this component's Kconfig). The scan is
 * additionally PASSIVE, so this radio never emits a SCAN_REQ. */
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"

/* A receive-only device has no use for transmit buffers set aside in advance
 * (sdkconfig.defaults says why). A sdkconfig left over from an older build
 * keeps its own answer, so the build refuses one that disagrees. */
#if !CONFIG_ESP_WIFI_DYNAMIC_TX_BUFFER
#error "stale sdkconfig: Wi-Fi transmit buffers are static. Delete sdkconfig and rebuild from sdkconfig.defaults."
#endif
#if !CONFIG_ESP_TASK_WDT_PANIC
#error "stale sdkconfig: a watchdog trip only prints. Delete sdkconfig and rebuild from sdkconfig.defaults."
#endif

/* WHICH ACCESS POINTS HAVE ALREADY ANNOUNCED THEIR MODEL, this capture.
 *
 * Reset when the receiver starts, and that is the whole point. It began life
 * as a static inside the beacon handler, which made it permanent for the
 * lifetime of the boot - so the watchtower's earlier lenses filled all
 * twenty-four slots within seconds, and Roster, which starts later in the
 * rotation and is the only lens that WANTS these events, never received a
 * single one. The models were being parsed correctly and thrown away before
 * anything could ask for them.
 *
 * Each lens session gets its own bus, so each deserves its own announcement. */
static pwps_seen_t s_wps_seen;

#endif

/* Frames the radio heard and could not resolve. Taken and cleared once per
 * dwell; see want_fcsfail. */
static volatile uint32_t s_fcs_fail;

static const char *TAG = "radio";

/* The air ledger and the meters live OUTSIDE `s`, which rx_start wipes: both
 * describe the radio across captures, which is the whole point of them. The
 * ledger has one writer, the channel hopper; readers take a copy under a
 * generation counter (odd = being written) and retry, the same convention as
 * the disconnect tally. PSRAM: they are read a few times a second. */
#if !defined(PHAROS_HOST)
EXT_RAM_BSS_ATTR static pharos_air_t s_air;
static volatile uint32_t s_air_gen;
EXT_RAM_BSS_ATTR static pharos_radio_meter_t s_meter;
static uint32_t s_air_ok_seen, s_air_drop_seen;
/* 0 = not scanning, 1 = a lens's own scan, 2 = the background observer. */
static volatile uint8_t s_ble_scanning;
/* Data frames for the listeners - see pharos_radio_overhear_data(). The wish
 * outlives captures; s_thin_data belongs to the capture now running and is
 * true when its lens did not ask for data itself. The table is the receive
 * callback's alone. */
static volatile bool s_overhear_data = true;
/* WHERE THE LAST SWEEP STOPPED. Every capture used to begin its sweep at
 * channel 1, and on the ring a capture lasts five seconds: a lens that
 * dwells 600 ms reached channel 8 and was stopped, one that dwells 900 ms
 * reached channel 5, and neither ever heard channel 13 on its own turn. The
 * meters showed it as channel 1 listened to twice as long as channel 13.
 * The next sweep now begins on the channel after the last one visited,
 * whichever lens it belongs to. */
static uint8_t s_sweep_next;
static volatile bool s_thin_data;
EXT_RAM_BSS_ATTR static pair_talk_t s_talk;
static uint64_t s_stop_stamp_us;     /* when the receiver last went off */
/* HOW LONG THE RECEIVER HAS LISTENED WITHOUT DECODING ONE FRAME.
 *
 * Listening time, not wall time: the hopper adds each visit as it closes and
 * the receive callback puts it back to zero. A capture that starts well and
 * then stops delivering looked exactly like a quiet room - the hopper went on
 * hopping, the ledger went on crediting airtime, and every detector said
 * QUIET. This is the one number that tells the two apart, and
 * pharos_radio_health() hands it to whoever draws the front page. Two
 * writers on one core; a lost update is put right by the next frame. */
static volatile uint32_t s_unheard_ms;
static volatile uint32_t s_rx_started_ms;   /* when this capture began */
static uint32_t s_start_fail;               /* starts that failed since one worked */
static volatile uint32_t s_refused_run;     /* retunes refused in a row            */
static uint32_t s_revive_tried_ms;          /* the silence at the last restart     */
static wifi_promiscuous_filter_t s_filter;  /* this capture's, for a restart       */

/* THE SWEEP NOBODY ASKED FOR BY NAME. See pharos_radio_wifi_background(). */
#define PHAROS_WIFI_BG_RING 256
EXT_RAM_BSS_ATTR static pharos_event_t s_wifi_bg_slots[PHAROS_WIFI_BG_RING];
static pharos_bus_t s_wifi_bg_bus;
static bool s_wifi_bg_ready;
static volatile bool s_wifi_bg_on;
#endif

/* Fence status, filled at init and never mutated afterwards. */
extern volatile uint32_t g_pharos_tx_attempts;

static struct {
    pharos_bus_t *bus;
    pharos_scan_plan_t plan;
    uint8_t plan_idx;
    uint8_t channel;
    bool camped;
    bool running;
    uint64_t channel_since_us;
    /* When the receiver ARRIVED on this channel. Not the same thing: a
     * camped capture re-applies its one channel every dwell and each visit
     * gets a new channel_since_us, but the receiver never left. This moves
     * only when the channel does (or the capture starts), which is what a
     * detector waiting out a silence needs to know. */
    uint64_t arrived_us;
    uint32_t dwell_us[PHAROS_CHAN_MAX + 1];
    uint64_t window_us;
    pharos_radio_stats_t stats;

    /* Per-channel-visit tallies, reset each time we retune. These become one
     * PHAROS_EV_DWELL event when the visit ends - the only summary of what a
     * channel sounded like as opposed to what any single frame said. */
    uint32_t dwell_frames;
    uint32_t dwell_retries;
    uint32_t dwell_busy_us;
    int8_t dwell_peak_rssi;
} s;

/* ---- channel plans (host-safe) -------------------------------------- */

pharos_scan_plan_t pharos_scan_plan_survey(void)
{
    pharos_scan_plan_t p;
    memset(&p, 0, sizeof(p));
    const uint8_t hi = pharos_region_max_channel();
    for (uint8_t c = PHAROS_CHAN_MIN; c <= hi && p.n_channels < PHAROS_CHAN_MAX; c++) {
        p.channels[p.n_channels++] = c;
    }
    p.dwell_ms = 200;
    p.hop = PHAROS_HOP_SURVEY;
    p.want_mgmt = true;
    return p;
}

pharos_scan_plan_t pharos_scan_plan_camp(uint8_t channel)
{
    pharos_scan_plan_t p;
    memset(&p, 0, sizeof(p));
    p.channels[0] = pharos_region_clamp_channel(channel);
    p.n_channels = 1;
    p.dwell_ms = 1000;
    p.hop = PHAROS_HOP_CAMP;
    p.want_mgmt = true;

    /* CAMPING MUST NOT CHANGE WHAT THE LENS ASKED TO HEAR.
     *
     * This built a plan from scratch carrying want_mgmt alone, so camping
     * silently revoked every other delivery the running lens had requested.
     * Squall asks for DATA frames because retransmissions are mostly data -
     * so `squall camp 6`, the posture with the highest ceiling and the one an
     * operator reaches for when they suspect jamming, quietly stopped
     * delivering the frames its retry family is computed from. It reported
     * 0% retries on a channel it could no longer hear properly.
     *
     * Camping is a statement about WHERE to listen. It was also, by accident,
     * a statement about WHAT to listen for. Only the first is intended, so
     * the rest of the request is carried across from the plan in force. */
    if (s.running) {
        p.want_data    = s.plan.want_data;
        p.want_ctrl    = s.plan.want_ctrl;
        p.want_fcsfail = s.plan.want_fcsfail;
        p.want_mgmt    = s.plan.want_mgmt || p.want_mgmt;
    }
    return p;
}

/* ---- dwell bookkeeping (host-safe) ---------------------------------- */

/* Summarise the visit we are leaving and publish it, then clear the tallies.
 * Emitted on the same bus as frames so a lens sees it in order, and pushed
 * best-effort: if the ring is full the drop is already counted and feeds the
 * confidence ceiling, exactly like a dropped frame. */
/* THE HOP TASK IS A SECOND PRODUCER, SO IT GETS A SECOND RING.
 *
 * promisc_cb() pushes frames from the Wi-Fi driver's task at priority 23.
 * emit_dwell() is called from apply_channel(), which runs on hop_task at
 * priority 5 - a different task, which the Wi-Fi task preempts at any
 * instruction boundary. Both were pushing into s.bus, which is
 * single-producer by implementation: two producers that read the same head
 * write the same slot and advance it once between them, and because the
 * payload is a union the consumer can get an event whose type says one thing
 * and whose body is partly the other.
 *
 * v3.5.0 split the BLE ring out for exactly this reason and missed this one,
 * which affects EVERY Wi-Fi lens rather than the three dual-radio ones. One
 * producer per ring, and the analytics loop drains this alongside the lens'
 * own - see pharos_radio_dwell_bus().
 *
 * Sixteen slots is generous: a dwell is emitted once per channel visit, which
 * is a handful a second against a ring the loop drains at 20 Hz. */
#define PHAROS_DWELL_SLOTS 16u
EXT_RAM_BSS_ATTR static pharos_event_t s_dwell_slots[PHAROS_DWELL_SLOTS];
static pharos_bus_t s_dwell_bus;
static bool s_dwell_ready;

pharos_bus_t *pharos_radio_dwell_bus(void)
{
    return s_dwell_ready ? &s_dwell_bus : NULL;
}

static void emit_dwell(uint8_t channel, uint32_t us)
{
#if !defined(PHAROS_HOST)
    if (!s.bus || channel == 0 || channel > PHAROS_CHAN_MAX || us == 0) {
        return;
    }
    pharos_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.t_us = (uint64_t)esp_timer_get_time();
    ev.type = PHAROS_EV_DWELL;
    ev.u.dwell.channel = channel;
    ev.u.dwell.band = 0; /* this radio is deaf above 2.4 GHz */
    ev.u.dwell.dwell_ms = (uint16_t)(us / 1000u > 0xFFFFu ? 0xFFFFu : us / 1000u);
    ev.u.dwell.frames = (uint16_t)(s.dwell_frames > 0xFFFFu ? 0xFFFFu : s.dwell_frames);
    /* Taken and cleared per dwell, so the number belongs to THIS channel
     * visit rather than to the whole session. */
    {
        const uint32_t bad = s_fcs_fail;
        s_fcs_fail = 0;
        ev.u.dwell.fcs_fail = (uint16_t)(bad > 0xFFFFu ? 0xFFFFu : bad);
    }
    ev.u.dwell.peak_rssi = s.dwell_peak_rssi;
    /* No true noise-floor register is exposed, so leave it at 0 - which the
     * engines read as "unknown" and disclose - rather than inventing one. */
    ev.u.dwell.noise_floor = 0;
    {
        const uint64_t busy = ((uint64_t)s.dwell_busy_us * 1000ull) / (uint64_t)us;
        ev.u.dwell.busy_permil = (uint16_t)(busy > 1000ull ? 1000ull : busy);
    }
    ev.u.dwell.retries =
        (uint16_t)(s.dwell_retries > 0xFFFFu ? 0xFFFFu : s.dwell_retries);
    /* Its own ring, not s.bus - see the note above. */
    if (s_dwell_ready) {
        pharos_bus_push(&s_dwell_bus, &ev);
    }
#else
    (void)channel; (void)us;
#endif
    s.dwell_frames = 0;
    s.dwell_retries = 0;
    s.dwell_busy_us = 0;
    s.dwell_peak_rssi = 0;
}

static void account_dwell(uint8_t channel, uint32_t us)
{
    if (channel <= PHAROS_CHAN_MAX) {
        s.dwell_us[channel] += us;
        s.window_us += us;
    }
    /* Decay over roughly a ten-second window so the ceiling reflects recent
     * behaviour, not the whole session. */
    if (s.window_us > 10ull * 1000000ull) {
        for (unsigned c = 0; c <= PHAROS_CHAN_MAX; c++) {
            s.dwell_us[c] = (s.dwell_us[c] * 7u) / 8u;
        }
        s.window_us = (s.window_us * 7u) / 8u;
    }
}

uint16_t pharos_radio_dwell_permil(uint8_t channel)
{
    if (channel > PHAROS_CHAN_MAX || s.window_us == 0) {
        /* No history yet: assume an even hop over the plan so a fresh verdict
         * is cautious rather than falsely confident. */
        const uint8_t n = s.plan.n_channels ? s.plan.n_channels : 14;
        return (uint16_t)(1000u / n);
    }
    return (uint16_t)(((uint64_t)s.dwell_us[channel] * 1000ull) / s.window_us);
}

uint8_t pharos_radio_channel(void) { return s.channel; }
bool pharos_radio_is_camped(void) { return s.camped; }

/* The disconnect tally: two one-second buckets, so "the last two seconds"
 * is a sum and never a window that just emptied. Written on the Wi-Fi
 * task, read on the UI task; a torn read costs one frame of count, which
 * a trigger threshold of several frames absorbs. */
static struct {
    volatile uint32_t sec;      /* the second bucket[0] belongs to */
    volatile uint32_t bucket[2];
    volatile uint64_t last_us;
    volatile uint8_t channel;
    uint8_t claimed[6];
    volatile bool broadcast;
} s_disc;

static void disconnect_tally(const pharos_ev_dot11_t *d, uint64_t t_us)
{
    const uint32_t sec = (uint32_t)(t_us / 1000000ull);
    if (sec != s_disc.sec) {
        s_disc.bucket[1] = (sec == s_disc.sec + 1u) ? s_disc.bucket[0] : 0u;
        s_disc.bucket[0] = 0;
        s_disc.sec = sec;
    }
    s_disc.bucket[0]++;
    s_disc.last_us = t_us;
    s_disc.channel = d->channel;
    memcpy(s_disc.claimed, d->a2, 6);
    s_disc.broadcast = (d->a1[0] & d->a1[1] & d->a1[2] & d->a1[3] & d->a1[4] &
                        d->a1[5]) == 0xFF;
}

void pharos_radio_disconnects(pharos_disconnect_tally_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    const uint32_t now_sec = (uint32_t)((uint64_t)esp_timer_get_time() / 1000000ull);
    /* A consistent pair: read the second before and after the buckets and
     * try again if it rolled between them, so a roll cannot show the same
     * bucket twice (found in review). */
    uint32_t sec, b0, b1;
    for (unsigned tries = 0; ; tries++) {
        sec = s_disc.sec;
        b0 = s_disc.bucket[0];
        b1 = s_disc.bucket[1];
        if (sec == s_disc.sec || tries >= 3u) {
            break;
        }
    }
    /* Buckets older than two seconds count for nothing, whatever they hold. */
    if (now_sec == sec) {
        out->recent = b0 + b1;
    } else if (now_sec == sec + 1u) {
        out->recent = b0;
    }
    out->last_us = s_disc.last_us;
    out->channel = s_disc.channel;
    memcpy(out->claimed, s_disc.claimed, 6);
    out->broadcast = s_disc.broadcast;
}

void pharos_radio_stats(pharos_radio_stats_t *out)
{
    if (out) {
        *out = s.stats;
        out->current_channel = s.channel;
        out->camped = s.camped;
    }
}

void pharos_radio_fence_status(pharos_tx_fence_t *out)
{
    if (!out) {
        return;
    }
    /* These three are true by construction of the build; check_tx_fence.sh is
     * what proves it, and CI is what runs check_tx_fence.sh. The firmware
     * reports the design, and refuses to claim a clean fence if the wrap
     * traps ever fired. */
    out->wrap_linked = true;
    out->ble_observer_only = true;
    out->tx_symbols_absent = true;
    out->tx_attempts = g_pharos_tx_attempts;
}

#if !defined(PHAROS_HOST)

/* ---- the hot path --------------------------------------------------- */

static void promisc_cb(void *buf, wifi_promiscuous_pkt_type_t type)
{
    if (!s.bus || !buf) {
        return;
    }
    const wifi_promiscuous_pkt_t *pkt = (const wifi_promiscuous_pkt_t *)buf;
    /* BROKEN ON ARRIVAL.
     *
     * rx_state is documented as "0: no error; others: error numbers which are
     * not public", so a non-zero value is a frame the radio heard and could
     * not resolve. Counted here and dropped immediately: its bytes are
     * meaningless - the header may be garbage and parsing it would invent
     * addresses - but the COUNT is exactly what separates a jammed channel
     * from a merely quiet one. */
    if (pkt->rx_ctrl.rx_state != 0) {
        s_fcs_fail++;
        return;
    }

    const uint8_t *payload = pkt->payload;
    /* THE LAST FOUR BYTES ARE NOT THE FRAME.
     *
     * sig_len counts the frame check sequence, and every walk below took
     * those four bytes for one more information element. Mostly that was
     * an element nobody asked about. But a tail that began 30 00 was read
     * as an RSN element on an open network, DE as the vendor marker Rival
     * looks for, 4C with the right length as a management MIC - on about
     * one beacon in eighty-five the element count was one too high, and
     * a few times an hour something was "seen" that no access point sent.
     *
     * Measured on this board, not taken from the header: of 480 beacons
     * and probe responses in a row, the element chain ended exactly four
     * bytes short of sig_len on all 480 and filled it on none. (The four
     * bytes handed over are not a checksum that verifies, so they are of
     * no use for anything else either.) */
    if (pkt->rx_ctrl.sig_len < 4) {
        return;
    }
    const int len = pkt->rx_ctrl.sig_len - 4;

    pharos_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.t_us = (uint64_t)esp_timer_get_time();
    ev.type = PHAROS_EV_DOT11;

    if (!pharos_dot11_parse_header(payload, (size_t)len, &ev.u.dot11)) {
        return;
    }
    /* Heard: before the thinning below, because a frame nobody wanted still
     * proves the receiver is delivering. */
    s_unheard_ms = 0;
    /* The driver says which channel it was on when this arrived. Counted when
     * that is not the channel the hopper believes: a few at every hop are
     * frames already queued, a steady stream is a retune that did not take. */
    if (pkt->rx_ctrl.channel != s.channel) {
        s_meter.ch_other++;
    }
    ev.u.dot11.rssi = (int8_t)pkt->rx_ctrl.rssi;
    ev.u.dot11.channel = s.channel;

    /* DATA FRAMES NOBODY HOLDING THE RADIO ASKED FOR. They are here for the
     * detectors that overhear, and those need two things from them: every
     * handshake message, and one frame now and then to say that a radio is
     * talking at all. The rest are dropped here, before the element walks,
     * the meters and the ring - under a lens that asked for management
     * frames only, its dwell figures and its ring must look as they always
     * did. */
    if (s_thin_data && ev.u.dot11.type == PHAROS_FT_DATA) {
        pharos_eapol_t eap;
        if (!pharos_dot11_eapol(payload, (size_t)len, &eap) &&
            !pair_talk_due(&s_talk, ev.u.dot11.a1, ev.u.dot11.a2,
                           (uint32_t)(ev.t_us / 1000ull))) {
            s_meter.data_thinned++;
            return;
        }
        s_meter.data_kept++;
    }

    uint16_t reason = 0;
    if (pharos_dot11_reason(payload, (size_t)len, &ev.u.dot11, &reason)) {
        ev.u.dot11.reason_or_status = reason;
    }
    if (ev.u.dot11.type == PHAROS_FT_MGMT &&
        (ev.u.dot11.subtype == PHAROS_ST_DEAUTH ||
         ev.u.dot11.subtype == PHAROS_ST_DISASSOC)) {
        disconnect_tally(&ev.u.dot11, ev.t_us);
    }

    /* Name and security posture, for the three subtypes that carry them.
     *
     * This is the frame body, so it belongs in a hot path only because the
     * alternative was worse: without it EVERY name-dependent lens was inert -
     * Census graded nothing (pc_grade declines without an RSN element) and Twin
     * grouped nothing (every SSID it was handed was empty). Both walks are
     * bounds-checked and stop at the first malformed element, and only three
     * subtypes pay for them. */
    if (ev.u.dot11.type == PHAROS_FT_MGMT && (size_t)len > 24u) {
        const uint8_t *body = payload + 24;
        const size_t blen = (size_t)len - 24u;
        const uint8_t st = ev.u.dot11.subtype;
        /* HAS_FIXED MEANS THE FIXED PARAMETERS ARE ACTUALLY THERE.
         *
         * This used to mean only "this subtype carries a 12-byte fixed block",
         * which is a statement about the STANDARD rather than about the frame
         * in hand. Every element walk below takes its start offset into a
         * function that guards itself - pharos_dot11_find_ie_from() and
         * _ie_count() both open with `if (!body || len < start) return` - so a
         * body shorter than 12 stopped them cleanly. One call did the
         * arithmetic itself, and `blen - 12u` is unsigned.
         *
         * A 28-byte beacon gives blen = 4, so blen - 12u wraps, truncates to
         * 65528, and pwps_parse walks up to 64 KB past the driver's receive
         * buffer from inside the promiscuous callback. That is one frame, sent
         * by anyone, against a detector whose entire job is to keep listening
         * while somebody is attacking the air - and reading adjacent RAM into
         * a vendor string that is then drawn on the glass and written into a
         * report.
         *
         * Folding the length check into has_fixed fixes it for the call that
         * was wrong and for any future one: inside this block the fixed
         * parameters are now guaranteed present, so `blen - 12` cannot
         * underflow. A runt beacon simply carries no elements, which is the
         * correct reading of it. */
        /* Two separate facts, because conflating them is what went wrong.
         *
         * WHICH OFFSET the elements start at is a property of the SUBTYPE: a
         * beacon and a probe response carry 12 bytes of fixed parameters
         * first; a probe request does not. WHETHER they are reachable is a
         * property of THIS FRAME.
         *
         * Folding the length test into has_fixed closes the underflow but
         * quietly answers the first question wrongly for a runt beacon - the
         * walk would start at 0 and read timestamp bytes as an SSID. Keeping
         * them apart means a short frame parses no elements, which is the only
         * honest reading of it. */
        size_t ie_off = 0, ie_len = 0;
        const bool has_fixed =
            pharos_dot11_ie_window(st, blen, &ie_off, &ie_len);
        const bool subtype_fixed = pharos_dot11_body_is_ie_chain(st);

        /* IS THIS DISCONNECT ACTUALLY PROTECTED?
         *
         * 802.11w protects UNICAST robust management frames with CCMP, which
         * sets the Protected Frame bit. It protects GROUP-ADDRESSED ones with
         * BIP, which does not: the body is never encrypted, the bit stays 0,
         * and the protection is an appended Management MIC element (ID 76).
         *
         * Nothing here parsed that element, so PHAROS_DOT11_F_MFP_SEEN was
         * only ever set by the synthetic scenario generator - three lenses
         * read a flag that is always zero on real air. Watch then read a clear
         * Protected bit as PROOF of forgery, which made every legitimate
         * broadcast deauth an 802.11w access point sends while rebooting or
         * steering a band into the single strongest claim this device can
         * make, with the confidence ceiling raised to match.
         *
         * A detector must not read its own missing instrumentation as a
         * finding. The element is two bytes past the reason code and the walk
         * is the same bounds-checked one every other element uses. */
        if (st == PHAROS_ST_DEAUTH || st == PHAROS_ST_DISASSOC) {
            uint8_t mlen = 0;
            const uint8_t *mmie =
                pharos_dot11_find_ie_from(body, blen, 2u, 76u, &mlen);
            /* 16 for BIP-CMAC-128, 24 for the GMAC variants. A length this
             * element cannot legitimately have is not an MMIE. */
            if (mmie && (mlen == 16u || mlen == 24u)) {
                ev.u.dot11.flags |= PHAROS_DOT11_F_MFP_SEEN;
            }
        }

        if (blen >= ie_off && (subtype_fixed || st == PHAROS_ST_PROBE_REQ)) {
            /* Probe REQUESTS carry no fixed parameters; starting the walk 12
             * bytes in would skip their first element, which is the SSID - the
             * only one that matters. */
            /* How richly dressed the frame is, from the same walk. A real
             * access point carries a dozen elements or more; a hand-built
             * flood frame carries the three that make a phone list the name. */
            ev.u.dot11.ie_count = pharos_dot11_ie_count(body, blen, ie_off);

            uint8_t ie_len = 0;
            const uint8_t *ssid = pharos_dot11_find_ie_from(
                body, blen, ie_off, PHAROS_IE_SSID, &ie_len);
            if (ssid && ie_len) {
                /* Somebody else's text, cleaned at the one door it comes in
                 * through. See pharos_copy_printable(). */
                ev.u.dot11.ssid_len = (uint8_t)pharos_copy_printable(
                    ev.u.dot11.ssid, (unsigned)sizeof ev.u.dot11.ssid, ssid,
                    ie_len);
            }
        }
        /* BEACONS AND PROBE RESPONSES ONLY, AND IT MATTERS WHICH TEST SAYS SO.
         *
         * has_fixed comes from pharos_dot11_ie_window(), which answers "is
         * this body long enough to hold its fixed parameters". For every
         * subtype that HAS no fixed parameters the offset is zero, so the
         * length test cannot fail and the answer is unconditionally true. It
         * is not a test of whether the body is an element chain.
         *
         * Everything below assumes it is one, and two of the parses here are
         * hard-coded to the beacon's offset of 12. Run against a deauth, the
         * two-byte reason code IS the first tag/len pair - so a single frame
         * from anyone in range could name any BSSID it liked and have the
         * roster assert that router's make, model and an exposed WPS PIN
         * against it. Worse, the BSSID was then marked as already announced,
         * which suppressed the real model from the AP's own beacons.
         *
         * subtype_fixed is the test that was wanted, and the SSID walk twenty
         * lines above was already using it. */
        if (subtype_fixed && has_fixed) {
            /* THE MODEL NUMBER, WHICH THE ACCESS POINT VOLUNTEERS.
             *
             * Emitted ONCE per BSSID. Beacons arrive about ten times a second
             * per access point and a model never changes, so re-announcing it
             * would spend real ring-buffer capacity repeating itself - and the
             * ring matters most exactly when the air is busy. The seen-set is
             * small and fixed: missing a late newcomer's model is a lost
             * nicety, while an unbounded table in a hot path is a fault. */
            const bool is_beacon = ev.u.dot11.subtype == PHAROS_ST_BEACON;
            if (pwps_seen_want(&s_wps_seen, ev.u.dot11.a3, is_beacon)) {
                pwps_info_t wi;
                /* "Once" is decided by what the element said, not by its
                 * being there: see pwps_seen_t. */
                if (pwps_parse(body + ie_off, (uint16_t)ie_len, &wi) &&
                    pwps_seen_note(&s_wps_seen, ev.u.dot11.a3, &wi)) {
                    char model[32];
                    const char *m = pwps_model(&wi, model, sizeof(model));
                    pharos_event_t we;
                    memset(&we, 0, sizeof(we));
                    we.t_us = ev.t_us;
                    we.type = PHAROS_EV_WPS;
                    we.src = ev.src;
                    memcpy(we.u.wps.bssid, ev.u.dot11.a3, 6);
                    snprintf(we.u.wps.vendor, sizeof(we.u.wps.vendor),
                             "%.23s", wi.manufacturer);
                    snprintf(we.u.wps.model, sizeof(we.u.wps.model),
                             "%.31s", (m && m[0]) ? m : "");
                    we.u.wps.pin_exposed = pwps_pin_exposed(&wi);
                    pharos_bus_push(s.bus, &we);
                }
            }

            /* PWNAGOTCHI. A beacon with no SSID and information elements in
             * the 222/224-226 range is the "whisper" advertisement a
             * Pwnagotchi sends to find its peers - a real protocol riding on
             * a beacon, which is why ordinary survey tools show nothing.
             *
             * Cheap to test: one bounded element walk on beacons only, and
             * only after the SSID walk has already failed to find a name.
             * The JSON payload carries the unit's chosen name, and since
             * these beacons have no SSID the field is free to hold it - so
             * every screen that already prints an SSID prints the
             * Pwnagotchi's name instead of nothing. */
            uint8_t w_len = 0;
            const uint8_t *w = pharos_dot11_find_ie_from(body, blen, 12u, 222, &w_len);
            if (!w) {
                w = pharos_dot11_find_ie_from(body, blen, 12u, 224, &w_len);
            }
            if (w) {
                ev.u.dot11.flags |= PHAROS_DOT11_F_WHISPER;
                if (ev.u.dot11.ssid_len == 0 && w_len > 8u) {
                    /* Pull "name":"..." out of the first payload chunk. A
                     * scan rather than a parser: this is a hot path, the
                     * payload is attacker-controlled, and a wrong answer here
                     * costs a label rather than a verdict. */
                    for (uint8_t k = 0; k + 8u < w_len; k++) {
                        if (w[k] == '"' && w[k + 1] == 'n' && w[k + 2] == 'a' &&
                            w[k + 3] == 'm' && w[k + 4] == 'e' && w[k + 5] == '"' &&
                            w[k + 6] == ':' && w[k + 7] == '"') {
                            uint8_t j = (uint8_t)(k + 8u);
                            uint8_t n = 0;
                            uint8_t raw[PHAROS_EV_SSID_MAX];
                            while (j < w_len && w[j] != '"' &&
                                   n < PHAROS_EV_SSID_MAX) {
                                raw[n++] = w[j++];
                            }
                            /* THROUGH THE SAME DOOR AS AN SSID. This wrote the
                             * bytes straight into the field, which is the one
                             * path into ev.u.dot11.ssid that skipped the
                             * sanitiser - and this name is JSON an attacker
                             * wrote, so it can carry the ESC byte that drives
                             * the operator's terminal. */
                            ev.u.dot11.ssid_len = (uint8_t)pharos_copy_printable(
                                ev.u.dot11.ssid,
                                (unsigned)sizeof ev.u.dot11.ssid, raw, n);
                            break;
                        }
                    }
                }
            }

            pharos_rsn_t rsn;
            memset(&rsn, 0, sizeof(rsn));
            if (pharos_dot11_rsn(body, blen, &rsn) && rsn.has_rsn) {
                uint8_t f = PHAROS_RSN_F_PRESENT;
                if (rsn.mfp_capable)  f |= PHAROS_RSN_F_MFP_CAPABLE;
                if (rsn.mfp_required) f |= PHAROS_RSN_F_MFP_REQUIRED;
                if (rsn.has_sae)      f |= PHAROS_RSN_F_SAE;
                if (rsn.has_psk)      f |= PHAROS_RSN_F_PSK;
                if (rsn.has_owe)      f |= PHAROS_RSN_F_OWE;
                ev.u.dot11.rsn_flags = f;
                uint8_t sf = 0;
                if (rsn.tkip_pairwise) sf |= PHAROS_SEC_F_TKIP;
                if (rsn.ccmp_pairwise) sf |= PHAROS_SEC_F_CCMP;
                if (rsn.has_8021x)     sf |= PHAROS_SEC_F_AKM_8021X;
                if (rsn.has_other_akm) sf |= PHAROS_SEC_F_AKM_OTHER;
                ev.u.dot11.sec_flags = sf;
            }
            {
                /* Legacy WPA (pre-RSN) announces itself in a Microsoft
                 * vendor element of type 1. What it offers is read as
                 * well: mixed mode keeps CCMP in the RSN element and TKIP
                 * here, and a client may still join under the TKIP. */
                bool w_tkip = false, w_ccmp = false;
                if (pharos_dot11_wpa1_pairwise(body, blen, 12u, &w_tkip, &w_ccmp)) {
                    ev.u.dot11.sec_flags |= PHAROS_SEC_F_WPA1_IE;
                    if (w_tkip) ev.u.dot11.sec_flags |= PHAROS_SEC_F_TKIP;
                    if (w_ccmp) ev.u.dot11.sec_flags |= PHAROS_SEC_F_CCMP;
                }
            }
            /* WPS advertises itself in a vendor element; its presence is a
             * posture fact Census grades, so note it while we are here. */
            if (pharos_dot11_privacy(body, blen)) {
                ev.u.dot11.rsn_flags |= PHAROS_RSN_F_PRIVACY;
            }
            {
                uint8_t ds_len = 0;
                const uint8_t *ds = pharos_dot11_find_ie_from(body, blen, 12u,
                                                              PHAROS_IE_DS_PARAM, &ds_len);
                if (ds && ds_len == 1u && ds[0] >= 1u && ds[0] <= 14u) {
                    ev.u.dot11.ap_channel = ds[0];
                }
            }
            static const uint8_t k_msft[3] = { 0x00, 0x50, 0xF2 };
            if (pharos_dot11_has_vendor_ie(body, blen, 12u, k_msft, 0x04)) {
                ev.u.dot11.rsn_flags |= PHAROS_RSN_F_WPS;
            }
            {
                uint8_t csa_len = 0;
                const uint8_t *csa = pharos_dot11_find_ie_from(
                    body, blen, 12u, PHAROS_IE_CSA, &csa_len);
                if (csa && csa_len >= 3u) {
                    ev.u.dot11.sec_flags |= PHAROS_SEC_F_CSA;
                    ev.u.dot11.csa_channel = csa[1];
                }
            }
            if (!pharos_dot11_ie_well_formed(body, blen, ie_off)) {
                ev.u.dot11.sec_flags |= PHAROS_SEC_F_IE_BAD;
            }
        }

        if (st == PHAROS_ST_ACTION && blen >= 7u &&
            body[0] == 0u && body[1] == 4u &&
            body[2] == PHAROS_IE_CSA && body[3] >= 3u) {
            ev.u.dot11.sec_flags |= PHAROS_SEC_F_CSA;
            ev.u.dot11.csa_channel = body[5];
        }

        if (st == PHAROS_ST_AUTH && blen >= 6u &&
            !(ev.u.dot11.flags & PHAROS_DOT11_F_PROTECTED)) {
            const uint16_t alg = (uint16_t)(body[0] | ((uint16_t)body[1] << 8));
            const uint16_t trans = (uint16_t)(body[2] | ((uint16_t)body[3] << 8));
            const uint16_t status = (uint16_t)(body[4] | ((uint16_t)body[5] << 8));
            ev.u.dot11.reason_or_status = status;
            if (alg == 3u && trans == 1u) {
                ev.u.dot11.sec_flags |= PHAROS_SEC_F_SAE_COMMIT;
            }
        }
    }
    /* Everything a detector will ever know about this frame's body has been
     * read into the event above. Nothing walks the body later: it is gone
     * when this callback returns. */

    /* One fixed-offset check on data frames: is this an unprotected EAPOL-Key?
     * It is a handful of byte compares - affordable in the hot path - and it
     * is what lets the Harvest lens see that somebody is collecting 4-way
     * handshakes. No nonce, MIC or key material is copied; only which message
     * it was, and whether message 1 carried a PMKID. */
    if (ev.u.dot11.type == PHAROS_FT_DATA) {
        /* The envelope's size - see pharos_ev_dot11_t::frame_len. Clamped
         * rather than truncated: a frame longer than this is still "large",
         * and wrapping the value would make the biggest frames look tiny. */
        ev.u.dot11.frame_len = (len > 0xFFFF) ? 0xFFFFu : (uint16_t)len;

        pharos_eapol_t eap;
        if (pharos_dot11_eapol(payload, (size_t)len, &eap)) {
            ev.u.dot11.eapol = eap.msg;
            if (eap.has_pmkid) {
                ev.u.dot11.flags |= PHAROS_DOT11_F_PMKID;
            }
        }
    }

    s.stats.frames_seen++;

    /* Per-visit tallies for the DWELL summary emitted when we leave this
     * channel. Squall reasons about these rather than about any one frame:
     * how much decoded, how much of it was retransmission, how strong the
     * strongest thing here was. */
    s.dwell_frames++;
    if (ev.u.dot11.flags & PHAROS_DOT11_F_RETRY) {
        s.dwell_retries++;
    }
    if (ev.u.dot11.rssi > s.dwell_peak_rssi || s.dwell_peak_rssi == 0) {
        s.dwell_peak_rssi = ev.u.dot11.rssi;
    }
    /* Airtime estimate: a frame occupies the medium for roughly its length at
     * the going rate. Without per-frame duration from the driver, count each
     * decoded frame as a nominal slot - crude, but it is the same crudeness on
     * every channel, and Squall compares channels rather than trusting the
     * absolute number. */
    s.dwell_busy_us += 400;

    /* The metronome: the first strong beacon heard on its own channel is
     * adopted as that channel's pilot, and every later one from the same
     * transmitter is counted. Compared with how many it must have sent
     * while the receiver sat there, that is the receiver's true yield -
     * the only view there is of frames the driver dropped silently. */
    s_meter.frames++;
    if (ev.u.dot11.type == PHAROS_FT_MGMT && ev.u.dot11.subtype == PHAROS_ST_BEACON &&
        ev.u.dot11.ap_channel == s.channel && s.channel < PHAROS_METER_CH) {
        const uint8_t ch = s.channel;
        if (!s_meter.pilot_set[ch]) {
            if (ev.u.dot11.rssi >= -70 && len >= 36) {
                /* Beacon interval: two bytes after the eight-byte timestamp
                 * that follows the 24-byte header. */
                const uint16_t tu = (uint16_t)(payload[32] | (payload[33] << 8));
                memcpy(s_meter.pilot[ch], ev.u.dot11.a2, 6);
                s_meter.pilot_tu[ch] = (tu >= 20u && tu <= 1000u) ? tu : 100u;
                s_meter.pilot_set[ch] = 1;
            }
        } else if (memcmp(s_meter.pilot[ch], ev.u.dot11.a2, 6) == 0) {
            s_meter.pilot_heard[ch]++;
            s_meter.pilot_heard_ble[s_ble_scanning < 3u ? s_ble_scanning : 0u]++;
        }
    }

    if (pharos_bus_push(s.bus, &ev)) {
        s_meter.ring_ok++;
    } else {
        /* Bus full: the count is not lost, it feeds the confidence ceiling. */
        s_meter.ring_drop++;
        s.stats.frames_dropped++;
    }
    {
        const uint32_t us = (uint32_t)((uint64_t)esp_timer_get_time() - ev.t_us);
        s_meter.cb_n++;
        s_meter.cb_us_sum += us;
        if (us > s_meter.cb_us_max) {
            s_meter.cb_us_max = us;
        }
    }
    (void)type;
}

/* The classes this capture delivers, for the ledger. */
static uint8_t plan_classes(void)
{
    uint8_t c = 0;
    if (s.plan.want_mgmt) c |= PAIR_CLS_MGMT;
    if (s.plan.want_data) c |= PAIR_CLS_DATA;
    if (s.plan.want_ctrl) c |= PAIR_CLS_CTRL;
    if (s.plan.want_fcsfail) c |= PAIR_CLS_FCSFAIL;
    return c ? c : PAIR_CLS_MGMT;
}

/* Close the visit to the channel being left: into the lens' own dwell
 * figures as before, and into the ledger and the meters, which outlive the
 * capture. Called by the hopper, and once more when the receiver stops so
 * the last visit is not lost. */
static void close_visit(uint64_t now)
{
    if (!s.channel || !s.channel_since_us || now <= s.channel_since_us) {
        return;
    }
    const uint32_t visit_us = (uint32_t)(now - s.channel_since_us);
    account_dwell(s.channel, visit_us);
    emit_dwell(s.channel, visit_us);

    s_air_gen++; /* odd: being written */
    pair_visit(&s_air, s.channel, s.channel_since_us, now, plan_classes());
    {
        const uint32_t ok = s_meter.ring_ok, drop = s_meter.ring_drop;
        pair_ring(&s_air, now, ok - s_air_ok_seen, drop - s_air_drop_seen);
        s_air_ok_seen = ok;
        s_air_drop_seen = drop;
    }
    s_air_gen++; /* even: consistent */

    if (s.channel < PHAROS_METER_CH) {
        const uint32_t ms = visit_us / 1000u;
        s_meter.on_ms[s.channel] += ms;
        if (s_meter.pilot_set[s.channel]) {
            s_meter.pilot_on_ms[s.channel] += ms;
            s_meter.pilot_on_ms_ble[s_ble_scanning < 3u ? s_ble_scanning : 0u] += ms;
        }
    }
    {
        const uint32_t was = s_unheard_ms;
        const uint32_t add = visit_us / 1000u;
        s_unheard_ms = (was > 0xFFFFFFFFu - add) ? 0xFFFFFFFFu : was + add;
    }
    s.channel_since_us = 0;
}

static void apply_channel(uint8_t channel)
{
    const uint64_t now = (uint64_t)esp_timer_get_time();
    close_visit(now);
    const uint8_t was = s.channel;
    const uint8_t want = pharos_region_clamp_channel(channel);
    /* THE RETUNE IS CHECKED, AND A REFUSED ONE EARNS NO AIRTIME.
     *
     * The result used to be thrown away. A driver that refused - a channel
     * outside the country it believes it is in, or a driver that had stopped
     * underneath us - left the receiver where it was while this function
     * dated a new visit, the ledger credited the channel asked for, and every
     * ceiling was computed from an even sweep of thirteen channels that was
     * really one. Now a refusal is counted by channel, the receiver is asked
     * where it actually is, and the visit is opened THERE; if it cannot say,
     * no visit is opened at all and nothing is credited. */
    const esp_err_t err = esp_wifi_set_channel(want, WIFI_SECOND_CHAN_NONE);
    uint8_t got = want;
    bool known = true;
    if (err == ESP_OK) {
        s_refused_run = 0;
    } else {
        s_refused_run++;
        s_meter.sw_refused++;
        if (want < 16u) {
            s_meter.sw_refused_mask |= (uint16_t)(1u << want);
        }
        uint8_t primary = 0;
        wifi_second_chan_t second = WIFI_SECOND_CHAN_NONE;
        if (esp_wifi_get_channel(&primary, &second) == ESP_OK &&
            primary >= PHAROS_CHAN_MIN && primary <= PHAROS_CHAN_MAX) {
            got = primary;
        } else {
            known = false;
        }
    }
    s.channel = got;
    {
        /* The visit is dated from when the switch RETURNED: time spent
         * retuning is not time spent listening. */
        const uint64_t done = (uint64_t)esp_timer_get_time();
        const uint32_t us = (uint32_t)(done - now);
        s_meter.sw_n++;
        s_meter.sw_us_sum += us;
        if (us > s_meter.sw_us_max) {
            s_meter.sw_us_max = us;
        }
        s.channel_since_us = known ? done : 0u;
        if (s.channel != was || !s.arrived_us) {
            s.arrived_us = done;
        }
    }
    s.stats.channel_changes++;
}

/* The channel hopper. Exactly one may exist at a time - see rx_stop for why
 * that is worth enforcing rather than assuming. */
static volatile bool s_hop_alive;

/* THE DRIVER IS INITIALISED ONCE AND KEPT.
 *
 * Every lens switch used to esp_wifi_deinit() and every start to
 * esp_wifi_init() again - every five seconds in the watchtower. Each init
 * has to find its ten 1600-byte static receive buffers in internal DMA RAM
 * all over again, and in between the display's small allocations settle into
 * the gap they left. On 2026-11-30 that ended with 51 KB free in 13 KB
 * pieces, `Expected to init 10 rx buffer, actual is 0`, and every watch
 * "would not start" - while the glass looked perfect.
 *
 * So the driver is brought up once and only stopped and started after that:
 * its buffers are allocated while memory is whole and never handed back.
 * A start that fails still tears everything down (see `fail:`), so a broken
 * driver is never left half-alive. */
static bool s_wifi_up;

/* Bring the background Bluetooth observer up if it is wanted and not yet
 * running. Called at the end of every successful Wi-Fi start - see the
 * ORDER note in pharos_radio_ble_background. */
static void ble_background_resume(void);

/* ONE HOPPER, MADE ONCE, PARKED WHEN THE RECEIVER IS OFF.
 *
 * It used to be created at every start and to delete itself at every stop,
 * and it noticed a stop only when its sleep ended - so every lens switch, one
 * every five seconds on the ring, waited out a whole dwell (150 ms to a full
 * second when camped) with the receiver deaf, and churned 3 KB of internal
 * RAM while doing it. Now it sleeps on a notification: a stop wakes it at
 * once, it parks, and the next start wakes it again. s_hop_alive still means
 * "the hopper is touching the radio and the plan"; only this task clears it,
 * and rx_start wipes the state only after it is clear. */
static TaskHandle_t s_hop_task;

/* THE RECEIVER HAS LISTENED TO NOTHING FOR TWENTY SECONDS: START IT AGAIN.
 *
 * On the hop task, which is the only one that touches the driver while a
 * capture runs, so nothing retunes underneath this. Stop and start, the
 * same filter and callback: about as long as a change of lens. If that
 * cannot be done the capture is over and says so - s.running stays true for
 * the lens that owns it, but pharos_radio_health() reports the receiver off
 * from this moment, and the glass says NOT LISTENING. */
static volatile bool s_rx_broken;
/* THE BENCH'S FAULT: 1 stops frames being delivered and says nothing (the
 * watchdog must notice and restart); 2 is a receiver that would not restart.
 * Taken by the hop task, which is the only task allowed to touch the driver
 * while a capture runs. Console only (`air stall`). */
static volatile uint8_t s_bench_stall;

void pharos_radio_bench_stall(bool hard)
{
    s_bench_stall = hard ? 2u : 1u;
}

static void revive(void)
{
    s_meter.revives++;
    ESP_LOGW(TAG, "nothing heard in %u s of listening: restarting the receiver",
             (unsigned)(s_unheard_ms / 1000u));
    close_visit((uint64_t)esp_timer_get_time());
    esp_wifi_set_promiscuous(false);
    esp_wifi_stop();
    esp_err_t err = esp_wifi_start();
    if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) {
        err = esp_wifi_set_promiscuous_filter(&s_filter);
    }
    if (err == ESP_OK) {
        err = esp_wifi_set_promiscuous_rx_cb(&promisc_cb);
    }
    if (err == ESP_OK) {
        err = esp_wifi_set_promiscuous(true);
    }
    if (err != ESP_OK) {
        s_meter.revive_fail++;
        s_rx_broken = true;
        if (!s_stop_stamp_us) {
            s_stop_stamp_us = (uint64_t)esp_timer_get_time();
        }
        ESP_LOGE(TAG, "the receiver would not restart: %s", esp_err_to_name(err));
    }
}

static void hop_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (!s.running) {
            s_hop_alive = false;
            (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        if (s_bench_stall) {
            const uint8_t how = s_bench_stall;
            s_bench_stall = 0;
            esp_wifi_set_promiscuous(false);
            ESP_LOGW(TAG, "BENCH: receiver stalled on purpose (%s)",
                     how == 2u ? "will not restart" : "silently");
            if (how == 2u) {
                close_visit((uint64_t)esp_timer_get_time());
                esp_wifi_stop();
                s_rx_broken = true;
                s_stop_stamp_us = (uint64_t)esp_timer_get_time();
            }
        }
        if (s_rx_broken) {
            /* Nothing to retune. Wait to be stopped. */
            (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));
            continue;
        }
        {
            const uint32_t unheard = s_unheard_ms;
            if (unheard < s_revive_tried_ms) {
                s_revive_tried_ms = 0; /* a frame came: a new silence */
            }
            if (pair_revive_due(unheard, s_revive_tried_ms)) {
                s_revive_tried_ms = unheard ? unheard : 1u;
                revive();
                continue;
            }
        }
        const pharos_scan_plan_t *p = &s.plan;
        apply_channel(p->channels[s.plan_idx]);
        s.plan_idx = (uint8_t)((s.plan_idx + 1) % (p->n_channels ? p->n_channels : 1));
        if (p->n_channels > 1) {
            s_sweep_next = p->channels[s.plan_idx];
        }
        /* Sleep the dwell, or less if somebody stops the receiver. */
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(p->dwell_ms ? p->dwell_ms : 200));
    }
}

static bool rx_start_as(const pharos_scan_plan_t *plan, pharos_bus_t *bus,
                        pharos_caps_t caps);

bool pharos_radio_rx_start(const pharos_scan_plan_t *plan, pharos_bus_t *bus)
{
    /* Capability gate: no lens may receive without declaring CAP_WIFI_RX,
     * and no lens may hop without CAP_WIFI_CHAN. There is no TX bit to hold.
     * The capabilities are the ACTIVE lens's; the one other caller is the
     * background sweep, which answers for the listeners it runs for. */
    return rx_start_as(plan, bus, pharos_lens_active_caps());
}

static bool rx_start_as(const pharos_scan_plan_t *plan, pharos_bus_t *bus,
                        pharos_caps_t caps)
{
    /* A new capture, so every access point gets to introduce itself again -
     * see the note on s_wps_seen. */
    pwps_seen_reset(&s_wps_seen);
    /* The dwell ring belongs to this capture. Re-initialised rather than left
     * running, so a dwell measured for the PREVIOUS lens' channel plan cannot
     * be delivered to the next one. */
    s_dwell_ready = false;
    (void)pharos_bus_init(&s_dwell_bus, s_dwell_slots, PHAROS_DWELL_SLOTS);
    if (!(caps & PHAROS_CAP_WIFI_RX)) {
        ESP_LOGE(TAG, "rx_start refused: active lens has not declared wifi.rx");
        return false;
    }
    if (!plan || !bus || plan->n_channels == 0) {
        return false;
    }
    if (plan->n_channels > 1 && !(caps & PHAROS_CAP_WIFI_CHAN)) {
        ESP_LOGE(TAG, "hopping plan refused: lens has not declared wifi.chan");
        return false;
    }

    /* Idempotent. Starting while already running used to spawn a SECOND hop
     * task and leak the first: every lens change added one more, all of them
     * driving the channel and all of them reading state that rx_start was
     * about to memset. Three or four lens changes exhausted the heap and
     * rebooted the board - which is exactly how it was reported. */
    if (s.running || s_hop_alive) {
        pharos_radio_rx_stop();
    }

    const uint64_t start_us = (uint64_t)esp_timer_get_time();
    memset(&s, 0, sizeof(s));
    s.bus = bus;
    s.plan = *plan;
    s.camped = (plan->n_channels == 1);
    /* A sweep takes up where the last one stopped (see s_sweep_next); a plan
     * that does not contain that channel starts at its beginning. */
    if (plan->n_channels > 1 && s_sweep_next) {
        for (uint8_t i = 0; i < plan->n_channels; i++) {
            if (plan->channels[i] == s_sweep_next) {
                s.plan_idx = i;
                break;
            }
        }
    }
    /* s.running is raised only once the driver is listening - see below -
     * so the parked hopper cannot wake into a half-started receiver. */

    /* EVERY ONE OF THESE IS CHECKED, AND THE REASON IS THE WORST FAILURE THIS
     * FIRMWARE CAN HAVE.
     *
     * None of them used to be. If the driver would not initialise, every
     * later call failed too, the promiscuous callback was never registered -
     * and rx_start still returned true. The lens' on_start returned true,
     * pharos_lens_activate() succeeded, and the device sat there publishing
     * QUIET, NO TARGET, nothing-seen, for ever, on a radio that was not
     * listening.
     *
     * A detector that reports "nothing" while deaf is worse than one that
     * crashes: the operator reads a clean screen and believes the air is
     * clear. Refusing to start is a statement; silently not listening is
     * not. */
    esp_err_t err;
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    if (!s_wifi_up) {
        err = esp_wifi_init(&cfg);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            ESP_LOGE(TAG, "esp_wifi_init failed: %s", esp_err_to_name(err));
            goto fail;
        }
        s_wifi_up = true;
    }
    /* STA + NULL only. The fence traps AP modes; we never ask for one. */
    err = esp_wifi_set_mode(WIFI_MODE_NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_set_mode failed: %s", esp_err_to_name(err));
        goto fail;
    }
    err = esp_wifi_start();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "esp_wifi_start failed: %s", esp_err_to_name(err));
        goto fail;
    }

    wifi_promiscuous_filter_t filter = { 0 };
    filter.filter_mask = 0;
    if (plan->want_mgmt) filter.filter_mask |= WIFI_PROMIS_FILTER_MASK_MGMT;
    if (plan->want_data) filter.filter_mask |= WIFI_PROMIS_FILTER_MASK_DATA;
    /* For the listeners, thinned in the callback - see
     * pharos_radio_overhear_data(). Decided before the callback can run. */
    s_thin_data = s_overhear_data && !plan->want_data;
    if (s_thin_data) filter.filter_mask |= WIFI_PROMIS_FILTER_MASK_DATA;
    if (plan->want_ctrl) filter.filter_mask |= WIFI_PROMIS_FILTER_MASK_CTRL;
    if (plan->want_fcsfail) filter.filter_mask |= WIFI_PROMIS_FILTER_MASK_FCSFAIL;
    if (filter.filter_mask == 0) filter.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT;
    s_filter = filter;
    s_rx_broken = false;
    s_refused_run = 0;
    /* The silence clock is NOT put back here: on the ring a capture lasts
     * five seconds, and a receiver that has delivered nothing for nine of
     * them in a row has been silent for forty-five seconds, not for five. */
    err = esp_wifi_set_promiscuous_filter(&filter);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "promiscuous filter refused: %s", esp_err_to_name(err));
        goto fail;
    }
    /* The one that matters most: without the callback nothing is ever
     * delivered, and every verdict afterwards is computed from no frames. */
    err = esp_wifi_set_promiscuous_rx_cb(&promisc_cb);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "promiscuous callback refused: %s", esp_err_to_name(err));
        goto fail;
    }
    err = esp_wifi_set_promiscuous(true);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "promiscuous mode refused: %s", esp_err_to_name(err));
        goto fail;
    }

    /* The receiver is listening again: the deaf stretch since the last stop
     * ends here, and so does the cost of this start. */
    {
        const uint64_t up_us = (uint64_t)esp_timer_get_time();
        const uint32_t ms = (uint32_t)((up_us - start_us) / 1000ull);
        s_meter.starts++;
        s_meter.start_ms_last = ms;
        if (ms > s_meter.start_ms_max) {
            s_meter.start_ms_max = ms;
        }
        if (s_stop_stamp_us && up_us > s_stop_stamp_us) {
            s_meter.deaf_ms_total += (uint32_t)((up_us - s_stop_stamp_us) / 1000ull);
        }
        s_stop_stamp_us = 0;
        s_rx_started_ms = (uint32_t)(up_us / 1000ull);
        s_start_fail = 0;
    }

    /* Marked alive HERE, not inside the task: the task may not be scheduled
     * before rx_start returns, and a stop in that window would tear the driver
     * down just as the hopper woke up. */
    s.running = true;
    s_hop_alive = true;
    s_dwell_ready = true; /* the hop task may now publish dwells */
    if (!s_hop_task &&
        xTaskCreatePinnedToCore(hop_task, "pharos_hop", 3072, NULL, 5, &s_hop_task, 0) != pdPASS) {
        s_hop_task = NULL;
        s_hop_alive = false;
        s.running = false;
        ESP_LOGE(TAG, "could not create the hop task");
        esp_wifi_set_promiscuous(false);
        esp_wifi_stop();
        esp_wifi_deinit();
        s_wifi_up = false;
        s_start_fail++;
        s_meter.start_fail++;
        if (!s_stop_stamp_us) {
            s_stop_stamp_us = start_us;
        }
        return false;
    }
    xTaskNotifyGive(s_hop_task);
    ESP_LOGI(TAG, "rx started: %u channels, %u ms dwell, %s",
             plan->n_channels, plan->dwell_ms, s.camped ? "camped" : "hopping");
    ble_background_resume();
    return true;

fail:
    /* Leave nothing half-started: a later rx_start must find a clean driver,
     * and the lens must see the failure rather than a running flag. */
    s.running = false;
    s_dwell_ready = false;
    esp_wifi_set_promiscuous(false);
    esp_wifi_stop();
    esp_wifi_deinit();
    s_wifi_up = false;
    /* Counted, and the deaf stretch dated from here if nothing was running
     * before: a receiver that never came up is off, not "not yet stopped". */
    s_start_fail++;
    s_meter.start_fail++;
    if (!s_stop_stamp_us) {
        s_stop_stamp_us = start_us;
    }
    return false;
}

void pharos_radio_rx_stop(void)
{
    if (!s.running && !s_hop_alive) {
        return;
    }
    /* Ask the hopper to finish, then WAIT for it. Tearing down the Wi-Fi
     * driver while a task is still calling esp_wifi_set_channel() is a use
     * after free with extra steps. The hopper checks s.running once per dwell,
     * so the wait is bounded by the longest dwell we use plus slack. */
    const uint64_t stop_us = (uint64_t)esp_timer_get_time();
    s.running = false;
    s_dwell_ready = false; /* the hopper must not publish while we tear down */
    if (s_hop_task) {
        xTaskNotifyGive(s_hop_task); /* wake it now, not at the end of its dwell */
    }
    int waited = 0;
    for (; waited < 2000 && s_hop_alive; waited++) {
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    if (s_hop_alive) {
        ESP_LOGW(TAG, "hop task did not park in 2s; tearing down anyway");
    }
    if ((uint32_t)waited > s_meter.hop_wait_ms_max) {
        s_meter.hop_wait_ms_max = (uint32_t)waited;
    }
    /* The visit in progress counts: without this the last channel of every
     * capture was missing from the ledger. Safe here - the hopper is parked. */
    if (!s_hop_alive) {
        close_visit((uint64_t)esp_timer_get_time());
    }

    esp_wifi_set_promiscuous(false);
    esp_wifi_set_promiscuous_rx_cb(NULL);
    esp_wifi_stop();
    /* Stopped, not deinitialised: see s_wifi_up. */
    s.bus = NULL;
    s_wifi_bg_on = false;
    {
        const uint64_t done = (uint64_t)esp_timer_get_time();
        const uint32_t ms = (uint32_t)((done - stop_us) / 1000ull);
        s_meter.stops++;
        s_meter.stop_ms_last = ms;
        if (ms > s_meter.stop_ms_max) {
            s_meter.stop_ms_max = ms;
        }
        /* A receiver that broke mid-capture has been off since it broke. */
        if (!(s_rx_broken && s_stop_stamp_us)) {
            s_stop_stamp_us = stop_us;
        }
    }
    ESP_LOGI(TAG, "rx stopped");
}

uint16_t pharos_radio_air_permil(uint8_t channel, uint32_t span_ms)
{
    const uint64_t now = (uint64_t)esp_timer_get_time();
    const uint64_t span_us = (uint64_t)span_ms * 1000ull;
    const uint64_t since = now > span_us ? now - span_us : 0u;
    uint16_t p = 0;
    for (unsigned tries = 0; tries < 4u; tries++) {
        const uint32_t g = s_air_gen;
        p = pair_permil(&s_air, channel, since, now);
        if (!(g & 1u) && g == s_air_gen) {
            break;
        }
    }
    /* The visit still open is not in the ledger yet. Add it when it is to
     * the channel asked about - bounded, so a stale stamp cannot invent
     * airtime - and never report more than the whole. */
    const uint64_t open_since = s.channel_since_us;
    if (s.running && channel == s.channel && open_since && now > open_since && span_ms) {
        uint64_t open_ms = (now - open_since) / 1000ull;
        const uint64_t cap = (uint64_t)(s.plan.dwell_ms ? s.plan.dwell_ms : 200u) + 50u;
        if (open_ms > cap) {
            open_ms = cap;
        }
        const uint32_t add = (uint32_t)((open_ms * 1000ull) / span_ms);
        p = (uint16_t)((uint32_t)p + add > 1000u ? 1000u : (uint32_t)p + add);
    }
    return p;
}

uint16_t pharos_radio_air_visited(uint32_t span_ms)
{
    if (!s.running) {
        return 0;
    }
    const uint64_t now = (uint64_t)esp_timer_get_time();
    const uint64_t span_us = (uint64_t)span_ms * 1000ull;
    const uint64_t since = now > span_us ? now - span_us : 0u;
    uint16_t m = 0;
    for (unsigned tries = 0; tries < 4u; tries++) {
        const uint32_t g = s_air_gen;
        m = pair_visited(&s_air, since, now);
        if (!(g & 1u) && g == s_air_gen) {
            break;
        }
    }
    /* The visit still open is not in the ledger yet. */
    const uint8_t ch = s.channel;
    if (ch && ch < PAIR_CH) {
        m |= (uint16_t)(1u << ch);
    }
    return m;
}

uint16_t pharos_radio_air_yield_permil(uint32_t span_ms)
{
    const uint64_t now = (uint64_t)esp_timer_get_time();
    const uint64_t span_us = (uint64_t)span_ms * 1000ull;
    const uint64_t since = now > span_us ? now - span_us : 0u;
    uint16_t y = 1000;
    for (unsigned tries = 0; tries < 4u; tries++) {
        const uint32_t g = s_air_gen;
        y = pair_yield_permil(&s_air, since, now);
        if (!(g & 1u) && g == s_air_gen) {
            break;
        }
    }
    return y;
}

void pharos_radio_meter(pharos_radio_meter_t *out)
{
    if (out) {
        *out = s_meter;
        /* THE GAP STILL OPEN COUNTS. The total used to grow only when the
         * receiver came back, so with the radio off for a minute `air` read
         * "deaf: 0 ms" - the one moment the figure mattered. */
        const uint64_t stamp = s_stop_stamp_us;
        const uint64_t now = (uint64_t)esp_timer_get_time();
        if ((!s.running || s_rx_broken) && stamp && now > stamp) {
            out->deaf_open_ms = (uint32_t)((now - stamp) / 1000ull);
            out->deaf_ms_total += out->deaf_open_ms;
        } else if (!s.running && !s_wifi_up) {
            /* Never started since power-on: deaf for all of it. */
            out->deaf_open_ms = (uint32_t)(now / 1000ull);
            out->deaf_ms_total += out->deaf_open_ms;
        }
    }
}

bool pharos_radio_rx_running(void)
{
    return s.running;
}

void pharos_radio_health(pharos_radio_health_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    const uint64_t now = (uint64_t)esp_timer_get_time();
    const uint64_t stamp = s_stop_stamp_us;
    out->on = s.running && !s_rx_broken;
    out->background = s.running && s_wifi_bg_on;
    out->refused_run = s_refused_run;
    out->start_fail = s_start_fail;
    out->refused = s_meter.sw_refused;
    out->refused_mask = s_meter.sw_refused_mask;
    if (out->on) {
        /* The visit still open is listening time too, bounded like the
         * ledger's so a stale stamp cannot invent a silence. */
        uint32_t unheard = s_unheard_ms;
        const uint64_t open_since = s.channel_since_us;
        if (unheard && open_since && now > open_since) {
            uint64_t open_ms = (now - open_since) / 1000ull;
            const uint64_t cap = (uint64_t)(s.plan.dwell_ms ? s.plan.dwell_ms : 200u) + 50u;
            unheard += (uint32_t)(open_ms > cap ? cap : open_ms);
        }
        out->unheard_ms = unheard;
        out->on_ms = (uint32_t)(now / 1000ull) - s_rx_started_ms;
    } else if (stamp && now > stamp) {
        out->off_ms = (uint32_t)((now - stamp) / 1000ull);
    } else if (!s_wifi_up) {
        /* Never started since power-on. */
        out->off_ms = (uint32_t)(now / 1000ull);
    }
}

/* ---- THE BACKGROUND SWEEP ------------------------------------------------
 *
 * Wi-Fi was heard only while the lens on the glass had a receiver of its own.
 * Five of them do not - Whisper (the microphone), System, Aegis, Survey and
 * Ring - and while one of those was open or had its turn, the Wi-Fi receiver
 * was simply off: 0 frames in 5 to 8 seconds each, measured 2026-12-22,
 * against 24 with Watch open. The eight detectors that listen all the time
 * were listening to nothing.
 *
 * This is the same answer Bluetooth already has (see THE BACKGROUND
 * OBSERVER): an ordinary sweep of every channel into a ring the radio owns,
 * which the pump drains and hands to every listening detector, with no
 * "active" lens. It is refused unless a listening lens holds BOTH Wi-Fi
 * capabilities and asked for something Wi-Fi - the capability gate is the
 * one a lens's own capture passes, asked of the listeners instead of the
 * lens on the glass, so this opens no hole for a lens that declared nothing.
 *
 * A lens's own capture always wins: its rx_start stops this one first, and
 * the caller (the UI task, which does every lens switch) starts it again
 * only when the lens on the glass has left the receiver off. */
static bool wifi_background_has_audience(void)
{
    const pharos_caps_t need = PHAROS_CAP_WIFI_RX | PHAROS_CAP_WIFI_CHAN;
    const pharos_lens_t *l[PHAROS_LISTEN_MAX];
    const unsigned n = pharos_lens_listeners(l, PHAROS_LISTEN_MAX);
    for (unsigned i = 0; i < n; i++) {
        if ((l[i]->caps & need) == need &&
            (l[i]->wants & (uint16_t)~PHAROS_WANT_BLE)) {
            return true;
        }
    }
    return false;
}

bool pharos_radio_wifi_background(bool on)
{
    if (!on) {
        if (s_wifi_bg_on) {
            pharos_radio_rx_stop();
            ESP_LOGI(TAG, "wifi background sweep stopped");
        }
        return true;
    }
    if (s.running) {
        /* Either it is already ours, or a lens is listening for itself. */
        return s_wifi_bg_on;
    }
    if (!wifi_background_has_audience()) {
        return false;
    }
    if (!s_wifi_bg_ready) {
        /* Made once and never again: the pump may be reading it. */
        s_wifi_bg_ready = pharos_bus_init(&s_wifi_bg_bus, s_wifi_bg_slots,
                                          PHAROS_WIFI_BG_RING);
        if (!s_wifi_bg_ready) {
            return false;
        }
    }
    const pharos_scan_plan_t plan = pharos_scan_plan_survey();
    if (!rx_start_as(&plan, &s_wifi_bg_bus,
                     PHAROS_CAP_WIFI_RX | PHAROS_CAP_WIFI_CHAN)) {
        return false;
    }
    s_wifi_bg_on = true;
    ESP_LOGI(TAG, "wifi background sweep up: for the listeners, no lens holds it");
    return true;
}

bool pharos_radio_wifi_background_on(void)
{
    return s_wifi_bg_on;
}

pharos_bus_t *pharos_radio_wifi_background_bus(void)
{
    return s_wifi_bg_ready ? &s_wifi_bg_bus : NULL;
}

void pharos_radio_meter_reset(void)
{
    /* The pilots are kept: they are identities, not counts, and re-choosing
     * them would start every hear rate from nothing. */
    pharos_radio_meter_t keep = s_meter;
    memset(&s_meter, 0, sizeof(s_meter));
    memcpy(s_meter.pilot, keep.pilot, sizeof(keep.pilot));
    memcpy(s_meter.pilot_tu, keep.pilot_tu, sizeof(keep.pilot_tu));
    memcpy(s_meter.pilot_set, keep.pilot_set, sizeof(keep.pilot_set));
    s_air_ok_seen = 0;
    s_air_drop_seen = 0;
}

void pharos_radio_overhear_data(bool on) { s_overhear_data = on; }
bool pharos_radio_overhear_data_on(void) { return s_overhear_data; }

void pharos_radio_hearing(uint8_t *channel, uint64_t *since_us, bool *data)
{
    /* Read in this order: a hop between the reads then shows as an arrival
     * newer than the caller's last event, which is the cautious mistake. */
    const uint8_t ch = s.running ? s.channel : 0u;
    const uint64_t since = s.arrived_us;
    if (channel) *channel = (ch == s.channel && since) ? ch : 0u;
    if (since_us) *since_us = since;
    if (data) *data = s.running && (s.plan.want_data || s_thin_data);
}

#else  /* PHAROS_HOST: no radio, just the arithmetic */

bool pharos_radio_rx_start(const pharos_scan_plan_t *plan, pharos_bus_t *bus)
{
    /* A new capture, so every access point gets to introduce itself again -
     * see the note on s_wps_seen. */
    pwps_seen_reset(&s_wps_seen);
    if (!(pharos_lens_active_caps() & PHAROS_CAP_WIFI_RX)) return false;
    if (!plan || !bus) return false;
    memset(&s, 0, sizeof(s));
    s.bus = bus; s.plan = *plan; s.camped = (plan->n_channels == 1);
    s.channel = plan->channels[0];
    return true;
}
void pharos_radio_rx_stop(void) { s.running = false; s.bus = NULL; }
uint16_t pharos_radio_air_permil(uint8_t channel, uint32_t span_ms)
{
    (void)span_ms;
    return pharos_radio_dwell_permil(channel);
}
uint16_t pharos_radio_air_visited(uint32_t span_ms)
{
    (void)span_ms;
    return (s.running && s.channel && s.channel < 15u) ? (uint16_t)(1u << s.channel) : 0u;
}
uint16_t pharos_radio_air_yield_permil(uint32_t span_ms) { (void)span_ms; return 1000; }
void pharos_radio_meter(pharos_radio_meter_t *out) { if (out) memset(out, 0, sizeof(*out)); }
bool pharos_radio_rx_running(void) { return s.running; }
void pharos_radio_health(pharos_radio_health_t *out)
{
    if (out) { memset(out, 0, sizeof(*out)); out->on = s.running; }
}
bool pharos_radio_wifi_background(bool on) { (void)on; return false; }
void pharos_radio_bench_stall(bool hard) { (void)hard; }
bool pharos_radio_wifi_background_on(void) { return false; }
pharos_bus_t *pharos_radio_wifi_background_bus(void) { return NULL; }
void pharos_radio_meter_reset(void) {}
static bool s_overhear_data = true;
void pharos_radio_overhear_data(bool on) { s_overhear_data = on; }
bool pharos_radio_overhear_data_on(void) { return s_overhear_data; }
void pharos_radio_hearing(uint8_t *channel, uint64_t *since_us, bool *data)
{
    if (channel) *channel = s.running ? s.channel : 0u;
    if (since_us) *since_us = 0u;
    if (data) *data = s.running && s.plan.want_data;
}

#endif /* PHAROS_HOST */

/* ---- BLE observer ---------------------------------------------------
 *
 * PASSIVE scanning, and that word is load-bearing.
 *
 * An ACTIVE BLE scan transmits: for every advertisement it hears it sends a
 * SCAN_REQ back to ask for the scan response. That is a radio transmission,
 * it is attributable to this device, and it would break the single promise
 * the whole project is built on. ble_gap_disc_params.passive = 1 is therefore
 * not a tuning choice - it is the fence, expressed in the one place BLE could
 * otherwise emit. Pharos hears advertisements and never answers them.
 *
 * NimBLE is additionally compiled observer-only (see Kconfig), so the
 * advertising, peripheral and central code is not in the image at all. This
 * is the belt to that's braces. */
#if !defined(PHAROS_HOST)

static pharos_bus_t *s_ble_bus;   /* where the host task pushes right now */
static bool s_ble_running;  /* the NimBLE host is up            */

/* ---- THE BACKGROUND OBSERVER ---------------------------------------------
 *
 * Bluetooth used to be heard only while one of three lenses held the radio:
 * about five seconds a minute. A separated tag advertises every two seconds
 * and a pairing-spam burst can be over in less than a turn, so the detectors
 * that exist for them were mostly not listening.
 *
 * The observer can now run all the time, at a low duty, into a ring the
 * radio owns; the pump drains it and hands each advertisement to every
 * detector that asked for Bluetooth. There are two modes and exactly one
 * producer either way (the NimBLE host task):
 *
 *   a lens's own scan   30 ms in every 60 - what Vigil, Rival and Roster
 *                       ask for on their turn - into THAT lens's ring;
 *   the background      PHAROS_BLE_BG_WINDOW_MS in every
 *                       PHAROS_BLE_BG_ITVL_MS, into the radio's ring,
 *                       whenever no lens is scanning for itself.
 *
 * The duty is low on purpose. The one 2.4 GHz receiver is shared: measured
 * on this board, Wi-Fi heard 100% of pilot beacons with Bluetooth idle and
 * about 45% with a lens's 50% scan running. The background costs a tenth
 * (`air` on the console splits the hear rate three ways; the table is with
 * PHAROS_BLE_BG_WINDOW_MS in pharos_radio.h).
 *
 * Both modes are PASSIVE (see the fence note above ble_start_disc): the
 * background observer answers nothing, exactly like the lens scan. */
#define PHAROS_BLE_BG_RING 256
EXT_RAM_BSS_ATTR static pharos_event_t s_ble_bg_slots[PHAROS_BLE_BG_RING];
static pharos_bus_t s_ble_bg_bus;
static bool s_ble_bg_ready;
static bool s_ble_bg_want;        /* the background observer is asked for */
static pharos_bus_t *s_ble_fg_bus;/* a lens is scanning for itself        */
static uint16_t s_ble_bg_window_ms = PHAROS_BLE_BG_WINDOW_MS;
static uint16_t s_ble_bg_itvl_ms = PHAROS_BLE_BG_ITVL_MS;
/* s_ble_scanning (discovery is ACTIVE) is declared with the meters above:
 * the Wi-Fi callback reads it to split its hear rate by BLE state. */

static int ble_gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    if (!event || event->type != BLE_GAP_EVENT_DISC || !s_ble_bus) {
        return 0;
    }
    const struct ble_gap_disc_desc *d = &event->disc;

    pharos_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.t_us = (uint64_t)esp_timer_get_time();
    ev.type = PHAROS_EV_BLE_ADV;
    /* Reversed on the way in: NimBLE is little-endian, the rest of this
     * firmware is not. See pharos_ev_ble_addr_set(). */
    pharos_ev_ble_addr_set(ev.u.ble.addr, d->addr.val);
    ev.u.ble.addr_type = d->addr.type;
    ev.u.ble.adv_type = d->event_type;
    ev.u.ble.rssi = (int8_t)d->rssi;
    uint8_t n = d->length_data;
    if (n > PHAROS_BLE_ADV_MAX) {
        n = PHAROS_BLE_ADV_MAX;
    }
    ev.u.ble.data_len = n;
    if (n && d->data) {
        memcpy(ev.u.ble.data, d->data, n);
    }

    s.stats.ble_reports++;
    s_meter.ble_reports++;
    pharos_bus_push(s_ble_bus, &ev);
    return 0;
}

/* Start (or restart) passive discovery. Split out of the sync callback because
 * it has to be callable AGAIN, which is the whole point - see the note in
 * pharos_radio_ble_scan_start. */
static bool ble_start_disc(void)
{
    struct ble_gap_disc_params p;
    memset(&p, 0, sizeof(p));
    p.passive = 1;           /* THE FENCE: never send SCAN_REQ. See above. */
    p.filter_duplicates = 0; /* we want repeats: persistence is the signal */
    const bool fg = (s_ble_fg_bus != NULL);
    if (fg) {
        p.itvl = 0x0060;     /* ~60 ms */
        p.window = 0x0030;   /* ~30 ms - a 50% duty listen              */
    } else {
        /* Units of 0.625 ms. A tenth of the time unless the bench said
         * otherwise (PHAROS_BLE_BG_WINDOW_MS). */
        p.itvl = (uint16_t)(((uint32_t)s_ble_bg_itvl_ms * 8u) / 5u);
        p.window = (uint16_t)(((uint32_t)s_ble_bg_window_ms * 8u) / 5u);
    }
    /* Cancel first: a discovery already in progress makes ble_gap_disc()
     * return BLE_HS_EALREADY, and treating that as failure would break the
     * common case of one BLE lens replacing another. */
    (void)ble_gap_disc_cancel();
    const int rc = ble_gap_disc(BLE_OWN_ADDR_PUBLIC, BLE_HS_FOREVER, &p,
                                ble_gap_event, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gap_disc failed: %d", rc);
        s_ble_scanning = 0;
        return false;
    }
    s_ble_scanning = fg ? 1u : 2u;
    if (fg) {
        ESP_LOGI(TAG, "ble observer up (passive - transmits nothing)");
    } else {
        ESP_LOGI(TAG, "ble background observer up: %u ms in every %u (passive)",
                 (unsigned)s_ble_bg_window_ms, (unsigned)s_ble_bg_itvl_ms);
    }
    return true;
}

static void ble_on_sync(void)
{
    ble_start_disc();
}

static void ble_host_task(void *param)
{
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}
/* (Re)issue discovery for whichever mode is current, bringing the NimBLE
 * host up the first time. The sync callback starts discovery itself, with
 * the same mode variables, when the host was not up yet. */
static bool ble_bring_up(void)
{
    if (s_ble_running) {
        return ble_start_disc();
    }
    const esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %s", esp_err_to_name(err));
        return false;
    }
    ble_hs_cfg.sync_cb = ble_on_sync;
    nimble_port_freertos_init(ble_host_task);
    s_ble_running = true;
    return true;
}

#endif /* !PHAROS_HOST */

bool pharos_radio_ble_scan_start(pharos_bus_t *bus)
{
    if (!(pharos_lens_active_caps() & PHAROS_CAP_BLE_SCAN)) {
        return false;
    }
#if defined(PHAROS_HOST)
    (void)bus;
    return false;
#else
    if (!bus) {
        return false;
    }
    /* ONE PRODUCER PER RING, ENFORCED RATHER THAN DOCUMENTED.
     *
     * pharos_bus_push reads head, writes the slot, then writes head+1, with no
     * atomic step anywhere - it is single-producer by implementation, not just
     * by comment. This callback runs on the NimBLE host task; promisc_cb runs
     * on the Wi-Fi task, on the other core. Pointed at one ring they write the
     * same slot, and because the payload is a union the consumer can see an
     * event whose type says BLE and whose length byte came from an 802.11
     * frame an attacker chose.
     *
     * Three lenses did exactly that. They have their own ring now, and this is
     * what stops the fourth one doing it silently. */
    if (bus == s.bus) {
        ESP_LOGE(TAG, "refusing to share the 802.11 ring with BLE: that ring "
                      "takes one producer and this would be the second");
        return false;
    }
    s_ble_fg_bus = bus;
    s_ble_bus = bus;

    /* THE HOST BEING UP IS NOT THE SAME AS THE RADIO LISTENING, AND CONFLATING
     * THEM MADE BLE WORK EXACTLY ONCE PER BOOT.
     *
     * pharos_radio_ble_scan_stop() cancels discovery but deliberately leaves
     * the NimBLE host running, because tearing the controller down and back up
     * costs seconds and these lenses are switched constantly. This function
     * then saw s_ble_running and returned true - having set the bus, and
     * having restarted nothing. Discovery was still cancelled.
     *
     * So the FIRST lens to use Bluetooth after a boot worked, and every lens
     * after it silently received not one advertisement while reporting that it
     * had started successfully. Vigil found six trackers; Rival, opened after
     * it, sat at zero advertisers per second and looked like a classifier bug.
     *
     * The two states are now separate and starting always (re)issues the
     * discovery. */
    return ble_bring_up();
#endif
}

void pharos_radio_ble_scan_stop(void)
{
#if !defined(PHAROS_HOST)
    if (!s_ble_running) {
        s_ble_fg_bus = NULL;
        return;
    }
    /* Stop the events before moving where they go: the lens is about to
     * re-initialise the ring it lent us. */
    ble_gap_disc_cancel();
    s_ble_scanning = 0;
    s_ble_fg_bus = NULL;
    if (s_ble_bg_want && s_ble_bg_ready) {
        /* The lens has finished its own scan: back to the background. */
        s_ble_bus = &s_ble_bg_bus;
        (void)ble_start_disc();
        return;
    }
    s_ble_bus = NULL;
    /* The NimBLE host stays up: tearing the controller down and back up costs
     * seconds and this lens is switched in and out constantly. Cancelling the
     * scan is what actually stops the radio listening. */
    ESP_LOGI(TAG, "ble observer stopped");
#endif
}

/* ---- the background observer; see the note with its state -------------- */

/* Is there a detector that both holds the Bluetooth capability and asked to
 * overhear Bluetooth? The background observer runs for them and for nobody
 * else: the capability gate is the same one a lens's own scan passes. */
static bool ble_background_has_audience(void)
{
    const pharos_lens_t *l[PHAROS_LISTEN_MAX];
    const unsigned n = pharos_lens_listeners(l, PHAROS_LISTEN_MAX);
    for (unsigned i = 0; i < n; i++) {
        if ((l[i]->caps & PHAROS_CAP_BLE_SCAN) && (l[i]->wants & PHAROS_WANT_BLE)) {
            return true;
        }
    }
    return false;
}

bool pharos_radio_ble_background(bool on)
{
#if defined(PHAROS_HOST)
    (void)on;
    return false;
#else
    if (!on) {
        s_ble_bg_want = false;
        if (!s_ble_fg_bus && s_ble_running) {
            ble_gap_disc_cancel();
            s_ble_scanning = 0;
            s_ble_bus = NULL;
            ESP_LOGI(TAG, "ble background observer stopped");
        }
        return true;
    }
    if (!ble_background_has_audience()) {
        ESP_LOGW(TAG, "ble background refused: no listening lens holds the capability");
        return false;
    }
    if (!s_ble_bg_ready) {
        s_ble_bg_ready = pharos_bus_init(&s_ble_bg_bus, s_ble_bg_slots, PHAROS_BLE_BG_RING);
        if (!s_ble_bg_ready) {
            return false;
        }
    }
    s_ble_bg_want = true;
    if (s_ble_fg_bus) {
        return true; /* a lens is scanning for itself; we take over when it stops */
    }
    /* ORDER: WI-FI FIRST, THEN BLUETOOTH. ALWAYS.
     *
     * The Wi-Fi driver is initialised by the first receive start and has to
     * find its ten 1600-byte receive buffers in internal DMA memory while
     * that memory is still whole (see s_wifi_up). The Bluetooth controller
     * takes tens of kilobytes of the same memory. Every Bluetooth start this
     * firmware ever made came from a lens that had started Wi-Fi a moment
     * before; the first build of this observer asked for Bluetooth from the
     * ring at boot, BEFORE any lens had run, and the board never came back
     * on its console after the flash. So asking is only remembered here:
     * the observer comes up from ble_background_resume(), at the end of a
     * Wi-Fi start that succeeded. */
    if (!s_wifi_up) {
        ESP_LOGI(TAG, "ble background wanted: it starts with the first Wi-Fi start");
        return true;
    }
    s_ble_bus = &s_ble_bg_bus;
    return ble_bring_up();
#endif
}

static void ble_background_resume(void)
{
#if !defined(PHAROS_HOST)
    if (!s_ble_bg_want || !s_ble_bg_ready || s_ble_fg_bus || s_ble_scanning != 0u) {
        return;
    }
    s_ble_bus = &s_ble_bg_bus;
    (void)ble_bring_up();
#endif
}

bool pharos_radio_ble_background_on(void)
{
#if defined(PHAROS_HOST)
    return false;
#else
    return s_ble_bg_want;
#endif
}

pharos_bus_t *pharos_radio_ble_background_bus(void)
{
#if defined(PHAROS_HOST)
    return NULL;
#else
    return s_ble_bg_ready ? &s_ble_bg_bus : NULL;
#endif
}

bool pharos_radio_ble_background_duty(uint16_t window_ms, uint16_t interval_ms)
{
#if defined(PHAROS_HOST)
    (void)window_ms; (void)interval_ms;
    return false;
#else
    /* Bounded so a typo on the bench cannot starve Wi-Fi: at most half. */
    if (window_ms < 10u || interval_ms < 20u || interval_ms > 1000u ||
        (uint32_t)window_ms * 2u > interval_ms) {
        return false;
    }
    s_ble_bg_window_ms = window_ms;
    s_ble_bg_itvl_ms = interval_ms;
    if (s_ble_bg_want && !s_ble_fg_bus && s_ble_running) {
        return ble_start_disc();
    }
    return true;
#endif
}

void pharos_radio_ble_scan_now(uint16_t *window_ms, uint16_t *interval_ms)
{
    uint16_t w = 0, i = 0;
#if !defined(PHAROS_HOST)
    /* One read of the state the meters already split the hear rate by:
     * 1 is a lens's own scan, 2 the background observer (ble_start_disc). */
    const uint8_t mode = s_ble_scanning;
    if (mode == 1u) {
        w = 30u;
        i = 60u;
    } else if (mode == 2u) {
        w = s_ble_bg_window_ms;
        i = s_ble_bg_itvl_ms;
    }
#endif
    if (window_ms) *window_ms = w;
    if (interval_ms) *interval_ms = i;
}

void pharos_radio_ble_background_get(uint16_t *window_ms, uint16_t *interval_ms)
{
#if defined(PHAROS_HOST)
    if (window_ms) *window_ms = 0;
    if (interval_ms) *interval_ms = 0;
#else
    if (window_ms) *window_ms = s_ble_bg_window_ms;
    if (interval_ms) *interval_ms = s_ble_bg_itvl_ms;
#endif
}

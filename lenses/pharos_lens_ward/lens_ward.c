/* Pharos lens: Ward - watch ONE network, the one you care about
 *
 * Every other radio lens here grades the whole room, which is the right thing
 * for a sweep and the wrong thing for the commonest defensive job there is:
 * somebody has a network they are responsible for, and they want to know if
 * anybody is doing something to IT.
 *
 * Watch will happily report a deauthentication flood - against the café
 * downstairs. Census grades the neighbours alongside your own access point.
 * Nothing on the device could be told "this one is mine".
 *
 * Ward is that. Pick a network, and it camps on that network's channel and
 * feeds the detection engine ONLY frames belonging to it. Everything the
 * engine then says is about your network, which means:
 *
 *   - the score is not diluted by a busy room, and not inflated by somebody
 *     else's argument two floors down;
 *   - camping raises the confidence ceiling, because the receiver is standing
 *     still on one channel rather than sweeping thirteen (see pharos_watch.h);
 *   - "nothing is happening" becomes a statement about your network rather
 *     than about the average of every network in earshot.
 *
 * ---------------------------------------------------------------------------
 * WHAT REPLACED WHAT, AND WHY
 *
 * This lens took the place of Range, a training simulator that played
 * synthesised attacks through the real engines. The arithmetic was genuine and
 * the traffic was not, so it wore a SIMULATION banner - and a device with two
 * screens showing invented data is a device somebody learns to distrust. The
 * scenarios were not thrown away: Footprint still plays them on demand, where
 * a drill is explicitly asked for and explicitly labelled.
 *
 * ---------------------------------------------------------------------------
 * THE HONESTY THAT MATTERS HERE
 *
 * Filtering to one BSSID is a strong claim: it means everything reported is
 * about that network. So the filter has to be exact, and the lens has to be
 * clear when it has nothing to filter FOR. Until a target is chosen it says so
 * and grades nothing - it does not quietly fall back to watching everything
 * and let somebody believe the reading is about their network.
 *
 * It cannot transmit, and it cannot protect anything by itself. It watches.
 */
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "pharos_bus.h"
#include "pharos_lens_census.h"
#include "pharos_pulse.h"
#include "pharos_census.h"
#include "pharos_lens.h"
#include "pharos_twin.h"
#include "pharos_lens_census.h"
#include "pharos_radio.h"
#include "pharos_ward11.h"
#include "pharos_watch.h"

static const char *TAG = "lens.ward";
static bool s_radio_down; /* a retune failed: see pharos_lens_radio_down */

#define WARD_RING 512

EXT_RAM_BSS_ATTR static pharos_event_t s_slots[WARD_RING];
static pharos_bus_t s_bus;
EXT_RAM_BSS_ATTR static pw_engine_t s_engine;
static pw_verdict_t s_verdict;
EXT_RAM_BSS_ATTR static pw11_engine_t s_w11;
static pw11_verdict_t s_w11_verdict;
static SemaphoreHandle_t s_lock;

/* Radios announcing the guarded network's NAME that are not the guarded
 * network's own BSSID. See frame_wears_my_name(). Bounded: a name being worn
 * by more radios than this is already the finding. */
#define WARD_MAX_IMPOSTORS 4

/* THE GROUP WEARING THE GUARDED NAME, AND WHY IT IS A GROUP RATHER THAN A
 * COUNT.
 *
 * This used to be a list of BSSIDs, and any entry in it was reported as an
 * impostor in alarm red. An Extended Service Set is by definition one SSID on
 * several BSSIDs, so that told an operator their own mesh node, extender or
 * second office access point was impersonating their network - permanently,
 * with no way to clear it short of re-adopting.
 *
 * pharos_twin.h opens by refusing exactly this claim: "a normal corporate
 * network has one SSID on twenty BSSIDs, and that is not an attack, it is
 * roaming. So in this engine BSSID multiplicity scores exactly zero." Ward was
 * making the bare-multiplicity claim that engine exists to avoid, with none of
 * its posture, identity or behaviour families to qualify it.
 *
 * So Ward stops answering this question itself and hands the group to the
 * engine that already answers it - and hands it something Twin usually has to
 * do without: a profile. The operator ADOPTED a BSSID, so the known-good
 * member is not a guess here. */
#define WARD_GROUP_MAX (WARD_MAX_IMPOSTORS + 1u)
EXT_RAM_BSS_ATTR static pc_ap_t s_group[WARD_GROUP_MAX];
static unsigned s_group_n;
static pt_verdict_t s_twin;
static bool s_twin_valid;

/* Set when a tap found nothing to adopt, so the screen can say so. */
static bool s_adopt_failed;

/* NETWORKS WARD HEARD FOR ITSELF.
 *
 * Adoption used to read the Census lens' table, which made choosing a network
 * depend on a DIFFERENT lens having been run first. From a cold boot the tap
 * found nothing, and even after running Census the table is cleared on mount,
 * so the answer depended on the order somebody happened to press things in.
 * That is not a thing an operator can be expected to know.
 *
 * Ward already receives every beacon on the channels it sweeps - it simply
 * threw them away while no target was set. It now keeps them. The lens that
 * asks you to pick a network can find the networks itself, which is the only
 * arrangement that works from a cold start with nothing else running. */
#define WARD_MAX_SEEN 16
typedef struct {
    uint8_t bssid[6];
    char ssid[33];
    uint8_t channel;
    int8_t rssi;
    bool in_use;
} ward_seen_t;
static ward_seen_t s_seen[WARD_MAX_SEEN];
static unsigned s_n_seen;

static void ward_note_network(const pharos_ev_dot11_t *d)
{
    if (d->subtype != PHAROS_ST_BEACON && d->subtype != PHAROS_ST_PROBE_RESP) {
        return;
    }
    if (d->ssid_len == 0) {
        return; /* hidden: nothing to name it by on the adopt screen */
    }
    for (unsigned i = 0; i < s_n_seen; i++) {
        if (memcmp(s_seen[i].bssid, d->a3, 6) == 0) {
            /* Keep the loudest reading: adoption picks the nearest network,
             * and one weak sample of a close AP should not demote it. */
            if (d->rssi > s_seen[i].rssi) {
                s_seen[i].rssi = d->rssi;
                s_seen[i].channel = d->ap_channel ? d->ap_channel : d->channel; /* the AP's own */
            }
            return;
        }
    }
    /* WHICH SLOT THIS GOES IN - REPLACING ONE IS NOT THE SAME AS REWINDING.
     *
     * The full-table path used to do `s_n_seen = worst`, write at that index,
     * and then increment - leaving the list length at worst + 1. Every entry
     * ABOVE the faintest one fell outside the list and was gone: with the
     * faintest at index 3 of 16, twelve learned networks vanished on a single
     * eviction. "Adopt nearest" then picked the nearest of whatever few
     * survived, which is how it could end up guarding the wrong network.
     *
     * A replacement writes over one slot and leaves the length alone. */
    unsigned slot;
    if (s_n_seen < WARD_MAX_SEEN) {
        slot = s_n_seen++;
    } else {
        /* Replace the faintest: the list exists to offer the nearest. */
        unsigned worst = 0;
        for (unsigned i = 1; i < s_n_seen; i++) {
            if (s_seen[i].rssi < s_seen[worst].rssi) worst = i;
        }
        if (d->rssi <= s_seen[worst].rssi) {
            return;
        }
        slot = worst;
    }
    ward_seen_t *e = &s_seen[slot];
    memset(e, 0, sizeof(*e));
    memcpy(e->bssid, d->a3, 6);
    const uint8_t n = d->ssid_len > 32 ? 32 : d->ssid_len;
    memcpy(e->ssid, d->ssid, n);
    e->ssid[n] = '\0';
    e->channel = d->ap_channel ? d->ap_channel : d->channel; /* the AP's own */
    e->rssi = d->rssi;
    e->in_use = true;
}
static unsigned s_n_impostors;
static uint32_t s_impostor_frames;
static int8_t s_impostor_rssi;

/* The network under guard. All-zero means none chosen yet. */
static uint8_t s_target[6];
static char s_target_ssid[33];
static uint8_t s_target_channel;
static bool s_have_target;

/* Counted separately so the lens can tell "your network is quiet" from "I have
 * not heard your network at all", which are very different facts - the second
 * one usually means you walked out of range, and reporting it as quiet would
 * be the most dangerous kind of reassurance. */
static uint32_t s_frames_mine;
static uint32_t s_frames_seen;
static uint64_t s_last_mine_us;

static bool ward_mount(void)
{
    s_radio_down = false; /* a fresh start gets a fresh chance */
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
    }
    pw_reset(&s_engine);
    pw11_reset(&s_w11);
    memset(&s_verdict, 0, sizeof(s_verdict));
    memset(&s_w11_verdict, 0, sizeof(s_w11_verdict));
    s_frames_mine = 0;
    s_frames_seen = 0;
    s_last_mine_us = 0;
    return s_lock && pharos_bus_init(&s_bus, s_slots, WARD_RING);
}

static bool ward_start(void)
{
    /* Camp when there is something to camp on. Standing still on one channel
     * is what buys the confidence ceiling, and it is only defensible once the
     * operator has said which network they mean. */
    pharos_scan_plan_t plan = (s_have_target && s_target_channel)
                                  ? pharos_scan_plan_camp(s_target_channel)
                                  : pharos_scan_plan_survey();
    plan.want_mgmt = true;
    return pharos_radio_rx_start(&plan, &s_bus);
}

/* RETUNING TEARS THE RECEIVER DOWN. IF IT DOES NOT COME BACK, SAY SO.
 *
 * Ward retunes when it adopts a target and again when it releases one, and
 * both sites threw the restart's result away. A lens guarding one network on
 * a radio that stopped listening reads CLEAR for ever - which is the single
 * most dangerous thing this screen can say, because the operator asked it to
 * watch that network specifically. */
static bool ward_retune(void)
{
    pharos_radio_rx_stop();
    if (ward_start()) {
        s_radio_down = false;
        return true;
    }
    ESP_LOGE(TAG, "the receiver would not restart; Ward is not hearing anything");
    s_radio_down = true;
    return false;
}

static void ward_stop(void) { pharos_radio_rx_stop(); }

/* Does this frame belong to the network under guard?
 *
 * A management frame's BSSID is normally a3, but for the frames that matter
 * most here - a deauthentication aimed at a client - the address that names
 * the network can be the transmitter or the receiver depending on direction.
 * Matching any of the three catches an attack in either direction while still
 * being exact about WHICH network it concerns. */
static bool frame_is_mine(const pharos_ev_dot11_t *d)
{
    return memcmp(d->a3, s_target, 6) == 0 ||
           memcmp(d->a2, s_target, 6) == 0 ||
           memcmp(d->a1, s_target, 6) == 0;
}

/* SOMEBODY ELSE ANNOUNCING YOUR NAME.
 *
 * The filter above is exact about WHICH network a frame concerns, and that is
 * right for everything Ward feeds to the deauthentication engine. But it made
 * this lens blind to the one attack most specific to its own purpose.
 *
 * Ward guards a network by BSSID. An evil twin is, by definition, a DIFFERENT
 * radio wearing your NAME - so its beacons carry your SSID and its own BSSID,
 * match none of the three addresses, and were dropped before anything looked
 * at them. The lens whose entire job is "watch MY network" could not see the
 * attack aimed at exactly that.
 *
 * The SSID was already being stored by ward_guard() and never read. This asks
 * the question it was stored for: is a radio that is not mine announcing my
 * name? That is not traffic on the guarded network - it is an impostor of it,
 * so it is counted separately and never fed to the flood engine, which is
 * about volume on one BSSID and would be misled by a second radio's beacons.
 *
 * Hidden and unnamed networks are excluded: an empty SSID matches every other
 * empty SSID, which would report the whole neighbourhood as impostors. */
/* Fold one beacon into the same-SSID group Twin will be asked about. The
 * fields are the ones pc_ap_t needs to compare members against each other:
 * posture (rsn/privacy), identity (the address itself) and behaviour (channel,
 * level, how richly dressed the beacon is). */
static void ward_note_group(const pharos_ev_dot11_t *d)
{
    pc_ap_t *ap = 0;
    for (unsigned i = 0; i < s_group_n; i++) {
        if (memcmp(s_group[i].bssid, d->a3, 6) == 0) {
            ap = &s_group[i];
            break;
        }
    }
    if (!ap) {
        if (s_group_n >= WARD_GROUP_MAX) {
            return; /* a name worn by more radios than this is already the finding */
        }
        ap = &s_group[s_group_n];
        memset(ap, 0, sizeof(*ap));
        memcpy(ap->bssid, d->a3, 6);
        const uint8_t n = d->ssid_len > PC_SSID_MAX ? PC_SSID_MAX : d->ssid_len;
        memcpy(ap->ssid, d->ssid, n);
        ap->ssid[n] = '\0';
        ap->ssid_len = n;
        s_group_n++;
    }
    if (ap->beacons < 0xFFFFu) {
        ap->beacons++;
    }
    ap->channel = d->ap_channel ? d->ap_channel : d->channel; /* the AP's own */
    ap->rssi = d->rssi;
    ap->ie_count = d->ie_count;
    ap->privacy = (d->rsn_flags & PHAROS_RSN_F_PRIVACY) != 0; /* the capability bit */
    if (d->rsn_flags & PHAROS_RSN_F_PRESENT) {
        ap->rsn.has_rsn = true;
        ap->rsn.mfp_capable  = (d->rsn_flags & PHAROS_RSN_F_MFP_CAPABLE) != 0;
        ap->rsn.mfp_required = (d->rsn_flags & PHAROS_RSN_F_MFP_REQUIRED) != 0;
        ap->rsn.has_sae = (d->rsn_flags & PHAROS_RSN_F_SAE) != 0;
        ap->rsn.has_psk = (d->rsn_flags & PHAROS_RSN_F_PSK) != 0;
        ap->rsn.has_owe = (d->rsn_flags & PHAROS_RSN_F_OWE) != 0;
        /* The ciphers and the AKM, from the frame. "An RSN element means
         * CCMP" graded WPA2 mixed mode as pure CCMP. */
        ap->tkip_pairwise = (d->sec_flags & PHAROS_SEC_F_TKIP) != 0;
        ap->ccmp_pairwise = (d->sec_flags & PHAROS_SEC_F_CCMP) != 0 ||
                            !(d->sec_flags & PHAROS_SEC_F_TKIP);
        ap->akm_8021x = (d->sec_flags & PHAROS_SEC_F_AKM_8021X) != 0;
    }
    if (d->sec_flags & PHAROS_SEC_F_WPA1_IE) {
        ap->wpa1_ie = true;
    }
    /* Sticky: some routers put WPS in their probe responses and not their
     * beacons (or the reverse), and re-reading it per frame swung the grade
     * seven points back and forth - Sentinel called that a downgrade. */
    if (d->rsn_flags & PHAROS_RSN_F_WPS) {
        ap->wps_present = true;
    }
    if (d->flags & PHAROS_DOT11_F_MFP_SEEN) {
        ap->rsn.mfp_capable = true;
    }
}

static bool frame_wears_my_name(const pharos_ev_dot11_t *d)
{
    if (!s_target_ssid[0] || d->ssid_len == 0) {
        return false;
    }
    if (d->subtype != PHAROS_ST_BEACON && d->subtype != PHAROS_ST_PROBE_RESP) {
        return false;
    }
    const size_t n = strlen(s_target_ssid);
    if ((size_t)d->ssid_len != n) {
        return false;
    }
    if (memcmp(d->ssid, s_target_ssid, n) != 0) {
        return false;
    }
    /* Our own access point announcing itself is not an impostor. */
    return memcmp(d->a3, s_target, 6) != 0;
}

/* The shared activity ribbon: one call per event in, one call per repaint
 * out. Before this, every lens but Watch drew an empty timeline. */
static pharos_pulse_t s_pulse;

static void ward_event_locked(const pharos_event_t *ev)
{
    if (!s_have_target) {
        /* No target yet, so nothing to grade - but this is exactly when the
         * operator is about to choose one, and these are the frames that name
         * the choices. */
        ward_note_network(&ev->u.dot11);
        return;
    }
    if (!frame_is_mine(&ev->u.dot11)) {
        /* Not traffic ON the guarded network - but possibly a radio wearing
         * its NAME, which is the attack aimed most precisely at this lens.
         * Counted here and never fed to the flood engine below: that engine
         * measures volume on one BSSID and a second radio's beacons would
         * corrupt exactly the number it exists to compute. */
        if (frame_wears_my_name(&ev->u.dot11)) {
            ward_note_group(&ev->u.dot11);
            s_impostor_frames++;
            s_impostor_rssi = ev->u.dot11.rssi;
        }
        return;
    }
    s_frames_mine++;
    s_last_mine_us = ev->t_us;
    /* The guarded network is a member of its own group - Twin compares the
     * suspect against its siblings, so the sibling has to be in the table. */
    if (ev->u.dot11.subtype == PHAROS_ST_BEACON ||
        ev->u.dot11.subtype == PHAROS_ST_PROBE_RESP) {
        ward_note_group(&ev->u.dot11);
    }
    pw_observe(&s_engine, &ev->u.dot11, ev->t_us);
    pw11_observe(&s_w11, &ev->u.dot11, ev->t_us);
}

/* ONE WRITER AT A TIME.
 *
 * Frames arrive on the pump's task. The tick that grades them, the tap that
 * adopts or releases a network, and the console's `guard` run on others -
 * and every one of them but this used to take s_lock. So the engines, the
 * group table and the list of networks heard were written here while a
 * reset was half way through them somewhere else: a release in the middle
 * of a flood could leave the counters of the network just let go inside
 * the engine that had just been cleared for the next one.
 *
 * One tick is the same patience Census has for the same reason. A frame
 * that cannot get in within it is dropped rather than queued: the bus
 * behind this is already the queue, and a pump that waits here is a pump
 * that is not draining it. */
static void ward_event(const pharos_event_t *ev)
{
    if (!ev || ev->type != PHAROS_EV_DOT11) {
        return;
    }

    pharos_pulse_note(&s_pulse, ev->t_us);
    s_frames_seen++;
    if (!s_lock || xSemaphoreTake(s_lock, 1) != pdTRUE) {
        return;
    }
    ward_event_locked(ev);
    xSemaphoreGive(s_lock);
}

static struct pharos_bus *ward_ingest(void) { return &s_bus; }

/* Adopt a network. Called from the console and from the detail page. */
void pharos_lens_ward_guard(const uint8_t bssid[6], const char *ssid,
                            uint8_t channel)
{
    /* Held across the whole change of target: see ward_event(). Before the
     * lens is mounted there is no lock and nobody else to race. Never
     * called with the lock held - it is not recursive. */
    const bool locked = s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(200)) == pdTRUE;
    if (s_lock && !locked) {
        ESP_LOGW(TAG, "guard: the engine was busy for 200 ms; nothing changed");
        return;
    }
    s_n_impostors = 0;
    s_impostor_frames = 0;
    s_group_n = 0;
    s_twin_valid = false;
    if (!bssid) {
        if (locked) {
            xSemaphoreGive(s_lock);
        }
        return;
    }
    memcpy(s_target, bssid, 6);
    snprintf(s_target_ssid, sizeof(s_target_ssid), "%s", ssid ? ssid : "");
    s_target_channel = channel;
    s_have_target = true;

    /* A new target means the old evidence is about a different network. */
    pw_reset(&s_engine);
    pw11_reset(&s_w11);
    memset(&s_verdict, 0, sizeof(s_verdict));
    memset(&s_w11_verdict, 0, sizeof(s_w11_verdict));
    s_frames_mine = 0;
    s_last_mine_us = 0;
    if (locked) {
        xSemaphoreGive(s_lock);
    }

    ESP_LOGI(TAG, "guarding %02x:%02x:%02x:%02x:%02x:%02x \"%s\" on ch%u",
             bssid[0], bssid[1], bssid[2], bssid[3], bssid[4], bssid[5],
             s_target_ssid, (unsigned)channel);

    if (pharos_lens_active() && strcmp(pharos_lens_active()->id, "wifi.ward") == 0) {
        (void)ward_retune();
    }
}

bool pharos_lens_ward_target(uint8_t bssid[6], char *ssid, size_t cap,
                             uint8_t *channel)
{
    if (!s_have_target) {
        return false;
    }
    if (bssid)   memcpy(bssid, s_target, 6);
    if (ssid && cap) snprintf(ssid, cap, "%s", s_target_ssid);
    if (channel) *channel = s_target_channel;
    return true;
}

/* PICK THE STRONGEST NETWORK, as a starting point only.
 *
 * The nearest access point is very often the operator's own, which makes it a
 * reasonable default - and a default is all it is. The lens says which network
 * it adopted, on the glass, so a wrong guess is visible immediately rather
 * than quietly framing every later reading. */
static void ward_adopt_strongest(void)
{
    /* Ward's OWN list first - it hears every beacon on the channels it sweeps
     * and no longer depends on another lens having been run. Census is still
     * consulted afterwards, because if it HAS run it has graded these networks
     * and may know one Ward has not heard yet on its current channel. */
    int8_t best = -127;
    pc_ap_t chosen;
    bool found = false;

    /* The list is written by ward_event(); read it under the same lock, and
     * let go before Census is asked and before the adoption takes it again. */
    const bool locked = s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE;
    for (unsigned i = 0; locked && i < s_n_seen; i++) {
        if (!s_seen[i].in_use || s_seen[i].rssi <= best) {
            continue;
        }
        best = s_seen[i].rssi;
        memset(&chosen, 0, sizeof(chosen));
        memcpy(chosen.bssid, s_seen[i].bssid, 6);
        const size_t n = strlen(s_seen[i].ssid);
        chosen.ssid_len = (uint8_t)(n > 32 ? 32 : n);
        memcpy(chosen.ssid, s_seen[i].ssid, chosen.ssid_len);
        chosen.channel = s_seen[i].channel;
        chosen.rssi = s_seen[i].rssi;
        found = true;
    }
    if (locked) {
        xSemaphoreGive(s_lock);
    }

    pc_ap_t ap;
    pc_verdict_t v;
    for (unsigned i = 0; pharos_lens_census_at(i, &ap, &v); i++) {
        if (ap.rssi > best) {
            best = ap.rssi;
            chosen = ap;
            found = true;
        }
    }
    if (!found) {
        /* THE ONLY ACTION THIS SCREEN OFFERS, FAILING SILENTLY.
         *
         * Adoption picks the loudest access point from the CENSUS list, which
         * is empty until Census has run. Start Ward from a cold boot and the
         * detail row says "Tap GUARD NEAREST" - and the tap does
         * nothing at all, with no explanation. The operator's reasonable
         * conclusion is that the touch screen is broken.
         *
         * Say what happened instead. The condition is temporary and the fix
         * is one lens away, so the message names it. */
        s_adopt_failed = true;
        ESP_LOGW(TAG, "nothing to adopt: no named network heard yet "
                      "(give it a few seconds to sweep)");
        return;
    }
    s_adopt_failed = false;
    {
        char name[33];
        const uint8_t n = chosen.ssid_len > 32 ? 32 : chosen.ssid_len;
        memcpy(name, chosen.ssid, n);
        name[n] = '\0';
        pharos_lens_ward_guard(chosen.bssid, name, chosen.channel);
    }
}

static void ward_tick(uint32_t dt_ms)
{
    (void)dt_ms;
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) {
        return;
    }
    const uint64_t now = (uint64_t)esp_timer_get_time();
    const uint8_t chan = pharos_radio_channel();
    pw_context_t ctx = {
        .dwell_permil = pharos_radio_dwell_permil(chan),
        .bus_yield_permil = pharos_bus_yield_permil(&s_bus),
        .window_ms = 15000,
    };
    pw_evaluate(&s_engine, now, &ctx, &s_verdict);
    pw11_evaluate(&s_w11, now, ctx.dwell_permil, &s_w11_verdict);

    /* AND ASK TWIN ABOUT THE GROUP WEARING THIS NAME.
     *
     * Ward does not decide this itself - see the note on s_group. The profile
     * is the one BSSID the operator adopted, which is the strongest input Twin
     * can be given and the one it normally has to do without. */
    if (s_have_target && s_group_n > 0u) {
        /* NO PROFILE, and that is deliberate.
         *
         * A pt_profile_t is a SITE BASELINE - every BSSID that is supposed to
         * carry this SSID. The adopted address is one of them, not all of
         * them, and handing Twin a profile of one tells it that every other
         * member wears an address it should not: a six-node mesh came back
         * with the identity family lit against five of its own nodes. That is
         * the same false accusation this change exists to remove, arriving by
         * a different route.
         *
         * Without a profile Twin applies the roaming rule it was written for,
         * which is exactly what is wanted here. */
        const pt_context_t tctx = { .dwell_permil = pharos_radio_dwell_permil(chan) };
        pt_evaluate(s_group, s_group_n, 0, &tctx, &s_twin);
        s_twin_valid = true;
    } else {
        s_twin_valid = false;
    }
    xSemaphoreGive(s_lock);
}

/* The centre tap: adopt the strongest network, or release it. */
static const char *ward_action(void)
{
    return s_have_target ? "RELEASE" : "GUARD NEAREST";
}

static void ward_select(void)
{
    if (s_have_target) {
        /* See ward_event(): a release is a reset, and resets take the lock. */
        if (!s_lock || xSemaphoreTake(s_lock, pdMS_TO_TICKS(200)) != pdTRUE) {
            ESP_LOGW(TAG, "release: the engine was busy for 200 ms; still guarding");
            return;
        }
        s_have_target = false;
        pw_reset(&s_engine);
        pw11_reset(&s_w11);
        xSemaphoreGive(s_lock);
        ESP_LOGI(TAG, "released; nothing under guard");
        (void)ward_retune();
    } else {
        ward_adopt_strongest();
    }
}

static bool k_ward_display(struct pharos_lens_display *o)
{
    if (s_radio_down) {
        pharos_lens_radio_down(o);
        return true;
    }
    pw_verdict_t v;
    pw11_verdict_t w11;
    if (!s_lock || xSemaphoreTake(s_lock, pdMS_TO_TICKS(5)) != pdTRUE) {
        return false;
    }
    v = s_verdict;
    w11 = s_w11_verdict;
    const bool have = s_have_target;
    const uint32_t mine = s_frames_mine;
    const uint32_t seen = s_frames_seen;
    const uint64_t last = s_last_mine_us;
    char ssid[33];
    snprintf(ssid, sizeof(ssid), "%s", s_target_ssid);
    const uint8_t ch = s_target_channel;
    xSemaphoreGive(s_lock);

    if (!have) {
        /* NO TARGET IS NOT A CLEAN BILL OF HEALTH. */
        snprintf(o->big, sizeof(o->big), "--");
        snprintf(o->band, sizeof(o->band), "no network chosen");
        snprintf(o->detail, sizeof(o->detail), "%u frames in earshot",
                 (unsigned)seen);
        snprintf(o->advice, sizeof(o->advice), "%s",
                 "Guard the strongest network here.");
        o->has_score = false;
        o->has_alert = true;
        o->alert = 0;
        return true;
    }

    const uint64_t now = (uint64_t)esp_timer_get_time();
    const uint32_t quiet_s =
        last ? (uint32_t)((now - last) / 1000000ull) : 0u;

    const uint8_t top = w11.score > v.score ? w11.score : v.score;
    snprintf(o->big, sizeof(o->big), "%u", top);
    if (w11.score > v.score) {
        snprintf(o->band, sizeof(o->band), "%s", pw11_band_name(w11.band));
    } else {
        snprintf(o->band, sizeof(o->band), "%s", pw_band_name(v.band));
    }
    snprintf(o->detail, sizeof(o->detail), "%.14s  ch%u",
             ssid[0] ? ssid : "<hidden>", (unsigned)ch);

    if (!mine) {
        /* OUT OF RANGE IS NOT QUIET. Reporting "nothing is happening" about a
         * network the receiver cannot hear is the most dangerous sentence
         * this lens could produce. */
        snprintf(o->why, sizeof(o->why), "%s", "not heard yet: are you in range?");
        snprintf(o->advice, sizeof(o->advice), "%s",
                 "Nothing heard from it. Move closer to be sure.");
        o->has_score = false;
        o->has_alert = true;
        o->alert = 1;
        return true;
    }
    if (quiet_s > 60u) {
        snprintf(o->why, sizeof(o->why), "last heard %us ago", (unsigned)quiet_s);
    } else {
        snprintf(o->why, sizeof(o->why), "%u frames of yours", (unsigned)mine);
    }
    if (w11.score > v.score) {
        snprintf(o->advice, sizeof(o->advice), "%s", pw11_band_hint(w11.band));
    } else {
        snprintf(o->advice, sizeof(o->advice), "%s", pw_band_advice(v.band));
    }

    o->families = v.families;
    o->fam_label[0] = "RATE";
    o->fam_label[1] = "SHAPE";
    o->fam_label[2] = "FORGE";
    o->fam_label[3] = "AFTER";
    o->score = top;
    o->raw_score = v.raw_score > w11.score ? v.raw_score : w11.score;
    o->ceiling = v.ceiling < w11.ceiling ? v.ceiling : w11.ceiling;
    o->has_score = true;
    /* This one IS a threat scale - it is the deauthentication engine, pointed
     * at one network - so the ring may read it off the score. */
    o->has_history = pharos_pulse_fill(&s_pulse, (uint64_t)esp_timer_get_time(), o->history);
    return true;
}

static bool k_ward_row(unsigned index, struct pharos_lens_row *out)
{
    pw_verdict_t v;
    pw11_verdict_t w11;
    if (!s_lock || xSemaphoreTake(s_lock, pdMS_TO_TICKS(5)) != pdTRUE) {
        return false;
    }
    v = s_verdict;
    w11 = s_w11_verdict;
    const bool have = s_have_target;
    const uint32_t mine = s_frames_mine, seen = s_frames_seen;
    char ssid[33];
    snprintf(ssid, sizeof(ssid), "%s", s_target_ssid);
    const uint8_t ch = s_target_channel;
    uint8_t addr[6];
    memcpy(addr, s_target, 6);
    xSemaphoreGive(s_lock);

    if (!have) {
        if (index == 0) {
            snprintf(out->left, sizeof(out->left), "no network guarded");
            snprintf(out->right, sizeof(out->right), "--");
            out->tone = PHAROS_TONE_WARN;
            return true;
        }
        if (index == 1) {
            if (s_adopt_failed) {
            snprintf(out->left, sizeof(out->left), "no network heard yet");
            snprintf(out->right, sizeof(out->right), "sweeping");
            out->tone = PHAROS_TONE_WARN;
            return true;
        }
        if (s_n_seen) {
            snprintf(out->left, sizeof(out->left), "Tap GUARD NEAREST");
            snprintf(out->right, sizeof(out->right), "%u seen",
                     s_n_seen > 99u ? 99u : s_n_seen);
            out->tone = PHAROS_TONE_NEUTRAL;
            return true;
        }
        snprintf(out->left, sizeof(out->left), "Tap GUARD NEAREST");
            snprintf(out->right, sizeof(out->right), "nearest");
            out->tone = PHAROS_TONE_DIM;
            return true;
        }
        return false;
    }

    switch (index) {
    case 0:
        /* LEAD WITH IT. A second radio announcing the guarded name is the
         * attack aimed most precisely at this lens, and it outranks any
         * volume figure below - a quiet network with an impostor on it is
         * not a quiet network. */
        snprintf(out->left, sizeof(out->left), "wearing your name");
        if (!s_have_target) {
            snprintf(out->right, sizeof(out->right), "-");
            out->tone = PHAROS_TONE_DIM;
        } else if (!s_twin_valid || s_group_n <= 1u) {
            snprintf(out->right, sizeof(out->right), "no one");
            out->tone = PHAROS_TONE_GOOD;
        } else if ((s_twin.notes & PT_NOTE_ROAMING) ||
                   s_twin.band <= PT_BAND_CONSISTENT) {
            /* SEVERAL RADIOS, ONE NETWORK. That is what an Extended Service
             * Set IS, and saying so plainly is the whole point of routing this
             * through Twin: the operator's own mesh node is not an impostor. */
            snprintf(out->right, sizeof(out->right), "%u, one net",
                     s_group_n > 9u ? 9u : s_group_n);
            out->tone = PHAROS_TONE_GOOD;
        } else {
            /* NOT pt_band_name(): "MIXED ESTATE" is twelve characters against
             * a field of eleven, so it would arrive here already cut. These
             * are the same bands said short enough to survive the contract,
             * and test_ward asserts every one of them fits. */
            const char *w = (s_twin.band >= PT_BAND_TWIN_LIKELY) ? "TWIN LIKELY"
                          : (s_twin.band == PT_BAND_ANOMALOUS)   ? "ODD ONE OUT"
                                                                 : "MIXED";
            snprintf(out->right, sizeof(out->right), "%s", w);
            out->tone = (s_twin.band >= PT_BAND_TWIN_LIKELY) ? PHAROS_TONE_BAD
                                                             : PHAROS_TONE_WARN;
        }
        return true;
    case 1:
        snprintf(out->left, sizeof(out->left), "guarding");
        snprintf(out->right, sizeof(out->right), "%.11s",
                 ssid[0] ? ssid : "<hidden>");
        out->tone = PHAROS_TONE_NEUTRAL;
        return true;
    case 2:
        snprintf(out->left, sizeof(out->left), "address");
        snprintf(out->right, sizeof(out->right), "%02x:%02x:%02x", addr[3],
                 addr[4], addr[5]);
        out->tone = PHAROS_TONE_DIM;
        return true;
    case 3:
        snprintf(out->left, sizeof(out->left), "channel  (camped)");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)ch);
        out->tone = pharos_radio_is_camped() ? PHAROS_TONE_GOOD
                                             : PHAROS_TONE_WARN;
        return true;
    case 4:
        snprintf(out->left, sizeof(out->left), "its frames heard");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)mine);
        out->tone = mine ? PHAROS_TONE_GOOD : PHAROS_TONE_BAD;
        return true;
    case 5:
        snprintf(out->left, sizeof(out->left), "everything else");
        snprintf(out->right, sizeof(out->right), "%u",
                 (unsigned)(seen > mine ? seen - mine : 0u));
        /* Dim on purpose: the whole point is that this number is ignored. */
        out->tone = PHAROS_TONE_DIM;
        return true;
    case 6:
        snprintf(out->left, sizeof(out->left), "disconnects at it");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.observed);
        out->tone = v.observed ? PHAROS_TONE_WARN : PHAROS_TONE_GOOD;
        return true;
    case 7:
        snprintf(out->left, sizeof(out->left), "confidence ceiling");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.ceiling);
        out->tone = (v.ceiling >= 80) ? PHAROS_TONE_GOOD : PHAROS_TONE_WARN;
        return true;
    case 8: {
        snprintf(out->left, sizeof(out->left), "clients knocked off");
        snprintf(out->right, sizeof(out->right), "%u",
                 (unsigned)v.distinct_victims);
        out->tone = v.distinct_victims ? PHAROS_TONE_BAD : PHAROS_TONE_GOOD;
        return true;
    }
    case 9: {
        const char *why = pw_forgery_name(v.forgery);
        snprintf(out->left, sizeof(out->left), "%.25s",
                 (why && why[0]) ? why : "no forgery seen");
        snprintf(out->right, sizeof(out->right), "%s",
                 (why && why[0]) ? "tell" : "ok");
        out->tone = (why && why[0]) ? PHAROS_TONE_BAD : PHAROS_TONE_GOOD;
        return true;
    }
    case 10:
        snprintf(out->left, sizeof(out->left), "frame anomalies");
        if (w11.score == 0) {
            snprintf(out->right, sizeof(out->right), "none");
            out->tone = PHAROS_TONE_GOOD;
        } else {
            snprintf(out->right, sizeof(out->right), "%s",
                     pw11_band_name(w11.band));
            out->tone = (w11.band >= PW11_BAND_SUSPICIOUS) ? PHAROS_TONE_BAD
                                                           : PHAROS_TONE_WARN;
        }
        return true;
    case 11:
        snprintf(out->left, sizeof(out->left), "CSA spoof seen");
        snprintf(out->right, sizeof(out->right), "%u",
                 (unsigned)w11.csa_count);
        out->tone = w11.csa_count ? PHAROS_TONE_BAD : PHAROS_TONE_GOOD;
        return true;
    case 12:
        snprintf(out->left, sizeof(out->left), "malformed frames");
        snprintf(out->right, sizeof(out->right), "%u",
                 (unsigned)w11.malformed_count);
        out->tone = w11.malformed_count ? PHAROS_TONE_BAD : PHAROS_TONE_GOOD;
        return true;
    case 13:
        snprintf(out->left, sizeof(out->left), "auth burst (srcs)");
        snprintf(out->right, sizeof(out->right), "%u",
                 (unsigned)w11.auth_burst);
        out->tone = (w11.auth_burst >= 8u) ? PHAROS_TONE_BAD
                   : w11.auth_burst ? PHAROS_TONE_WARN : PHAROS_TONE_GOOD;
        return true;
    case 14:
        snprintf(out->left, sizeof(out->left), "SAE brute-force");
        snprintf(out->right, sizeof(out->right), "%u",
                 (unsigned)w11.sae_commits);
        out->tone = (w11.sae_commits >= 6u) ? PHAROS_TONE_BAD
                   : w11.sae_commits ? PHAROS_TONE_WARN : PHAROS_TONE_GOOD;
        return true;
    case 15:
        snprintf(out->left, sizeof(out->left), "sec downgrade");
        snprintf(out->right, sizeof(out->right), "%u",
                 (unsigned)w11.downgrade_count);
        out->tone = w11.downgrade_count ? PHAROS_TONE_BAD : PHAROS_TONE_GOOD;
        return true;
    default:
        return false;
    }
}

static const pharos_lens_t k_ward = {
    .id = "wifi.ward",
    .purpose = "your chosen network",
    .name = "Ward",
    .summary = "Guard one network: camp on it and watch only what targets it",
    .glyph = "shield",
    .kind = PHAROS_LENS_OBSERVE,
    .caps = PHAROS_CAP_WIFI_RX | PHAROS_CAP_WIFI_CHAN,
    .budget_ma = 135,
    .on_mount = ward_mount,
    .on_start = ward_start,
    .on_stop = ward_stop,
    .on_tick = ward_tick,
    .on_event = ward_event,
    .ingest = ward_ingest,
    .display = k_ward_display,
    .on_select = ward_select,
    .action = ward_action,
    .row = k_ward_row,
    .row_head_left = "UNDER GUARD",
    .row_head_right = "VALUE",
};

PHAROS_LENS_REGISTER(&k_ward);

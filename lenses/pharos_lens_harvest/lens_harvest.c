/* Pharos lens: Harvest - somebody is collecting your handshakes
 *
 * Watches for the attack that ends in a cracked Wi-Fi password: knock a client
 * off, catch the first two messages of the 4-way handshake as it comes back,
 * and attack the passphrase offline at leisure. Or skip the client entirely and
 * solicit a PMKID from the access point itself.
 *
 * This is the one lens that needs DATA frames as well as management ones - the
 * handshake rides in data frames - so its scan plan asks for both. All of the
 * judgement is in the pure, host-tested engine (pharos_harvest); this file only
 * feeds it frames and hands the verdict out.
 */
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "pharos_bus.h"
#include "pharos_harvest.h"
#include "pharos_pulse.h"
#include "pharos_lens.h"
#include "pharos_lens_copy.h"
#include "pharos_radio.h"
#include "pharos_report.h"

static const char *TAG = "lens.harvest";

#define HARVEST_RING 512

EXT_RAM_BSS_ATTR static pharos_event_t s_slots[HARVEST_RING];
static pharos_bus_t s_bus;

EXT_RAM_BSS_ATTR static ph_state_t s_engine;
static ph_verdict_t s_verdict;
static SemaphoreHandle_t s_lock;
static ph_band_t s_last_band;

/* ---- LISTENING ALL THE TIME --------------------------------------------
 *
 * Harvest was off the ring by default, and when it was on it was wiped every
 * time it was given the radio and judged one five-second turn - of which it
 * spent every second hopping. A capture takes a second or two; it had to
 * land inside that turn, on the channel the receiver happened to be on.
 *
 * It now overhears every lens's frames (`wants`): the disconnects and the
 * joins, which are management frames and always delivered, and the
 * handshake messages, which the radio now hands on under every lens
 * (pharos_radio_overhear_data). It is armed once and judged four times a
 * second in the background.
 *
 *   - The engine is primed ONCE and never wiped by a mount. It ages its own
 *     evidence out (pharos_harvest.h, "LISTENING ALL THE TIME").
 *   - It is told what the receiver is really doing before every judgement
 *     (ph_hearing): a silence only counts if the receiver stayed to hear it.
 *   - What it cannot judge while hopping it asks to judge: display() raises
 *     `hold` with the channel, the ring hands over the radio within its
 *     budget, start() camps there, and the tick lets go after eight quiet
 *     seconds.
 *   - on_event takes the lock for real (one tick): it runs while the UI may
 *     be reading the verdict under another lens.
 *
 * on_event and on_judge both run on the one analytics task, so the engine
 * keeps a single writer; the tick (UI task) takes the same lock. */
static bool harvest_arm(void)
{
    static bool s_primed;
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
    }
    if (!s_primed && s_lock) {
        ph_reset(&s_engine);
        memset(&s_verdict, 0, sizeof(s_verdict));
        s_verdict.headline = "";
        s_last_band = PH_BAND_QUIET;
        s_primed = true;
    }
    return s_lock != NULL;
}

static bool harvest_mount(void)
{
    return harvest_arm() && pharos_bus_init(&s_bus, s_slots, HARVEST_RING);
}

/* CAMPING IS NOT A LUXURY FOR THIS LENS, IT IS THE DIFFERENCE BETWEEN
 * CATCHING THE ATTACK AND NOT.
 *
 * A four-way handshake completes in about a hundred milliseconds. Hopping
 * thirteen channels at 900 ms means this lens is on any given channel for
 * roughly eight per cent of the time, so it would miss the very thing it
 * exists to see about twelve times out of thirteen - and the FORCED family
 * needs the ORDER of a disconnect and the handshake that follows it, so a hop
 * landing between the two destroys the evidence even when both are in range.
 *
 * Watch has had an operator camp since v2. Harvest, which needs it more, did
 * not. */
static bool s_camp_requested;
static uint8_t s_camp_channel;

/* The camp this lens makes for ITSELF: 0 while sweeping, else the channel a
 * lead or a finding is being judged on. Touched only on the UI task (start,
 * stop and tick), like the radio. s_holding is the same fact for display(),
 * which the ring reads to decide whether the turn may run on. */
static uint8_t s_own_camp;
static uint32_t s_quiet_ms;  /* camped, and nothing new heard, for this long */
static uint32_t s_camped_ms;
static uint32_t s_heard_mark;
static volatile bool s_holding;

/* A turn handed over because the engine asked for it. start() runs on the UI
 * task and the engine belongs to whoever holds s_lock, so it only counts the
 * grant; the next judgement, which has the lock, applies it. */
static volatile uint32_t s_grants;
static volatile uint64_t s_grant_us;

/* Let go after this long camped with nothing new heard... */
#define HARVEST_QUIET_MS 8000u
/* ...and whatever is heard, after this long without a finding: a busy
 * channel always has something new on it. */
#define HARVEST_CAMP_MAX_MS 45000u

/* A RETUNE THAT FAILED IS SAID, AND TRIED AGAIN.
 *
 * This lens stops the receiver to camp on a channel and to go back to the
 * sweep. When the start after the stop failed it logged a line and carried
 * on "running" with nothing coming in, its last verdict - usually QUIET -
 * left on the glass. Now the face says RADIO DOWN (pharos_lens_radio_down),
 * the ring is told this is no reading, and the sweep is tried again every
 * two seconds until it comes back. */
static bool s_radio_down;
static uint32_t s_down_ms;

static bool harvest_rx(uint8_t camp)
{
    pharos_scan_plan_t plan;
    if (camp) {
        plan = pharos_scan_plan_camp(camp);
    } else {
        plan = pharos_scan_plan_survey();
        /* Handshakes are brief and the ordering is the evidence, so this lens
         * camps longer than the survey lenses do: a hop mid-handshake loses
         * the very sequence it is looking for. */
        plan.dwell_ms = 900;
    }
    plan.want_mgmt = true;
    plan.want_data = true; /* the handshake itself rides in data frames */
    return pharos_radio_rx_start(&plan, &s_bus);
}

static bool harvest_start(void)
{
    s_radio_down = false;
    s_down_ms = 0;
    const uint8_t hint = pharos_lens_take_channel_hint();
    s_own_camp = 0;
    s_quiet_ms = 0;
    s_camped_ms = 0;
    s_holding = false;
    if (s_camp_requested) {
        /* The operator's camp is the operator's: a hint does not move it. */
        return harvest_rx(s_camp_channel);
    }
    if (hint) {
        s_own_camp = hint;
        s_holding = true;
        s_grant_us = (uint64_t)esp_timer_get_time();
        s_grants++;
        ESP_LOGI(TAG, "handed the radio with a hint: camping on channel %u",
                 (unsigned)hint);
    }
    return harvest_rx(s_own_camp);
}

void pharos_lens_harvest_camp(uint8_t channel)
{
    s_camp_requested = true;
    s_camp_channel = channel;
    /* State only; the restart belongs to whoever owns the lens lifecycle.
     * See the note in console_glue.c. */
    ESP_LOGI(TAG, "camp on channel %u requested (operator)", channel);
}

void pharos_lens_harvest_survey(void)
{
    s_camp_requested = false;
    ESP_LOGI(TAG, "survey of all channels requested (operator)");
}

static void harvest_stop(void)
{
    s_radio_down = false;
    pharos_radio_rx_stop();
    s_own_camp = 0;
    s_holding = false;
}

/* The shared activity ribbon: one call per event in, one call per repaint
 * out. Before this, every lens but Watch drew an empty timeline. */
static pharos_pulse_t s_pulse;

static void harvest_event(const pharos_event_t *ev)
{
    if (!ev || ev->type != PHAROS_EV_DOT11) {
        return;
    }

    pharos_pulse_note(&s_pulse, ev->t_us);
    /* One tick, not zero: this now runs while the UI may be copying the
     * verdict under another lens, and a frame dropped for want of the lock
     * may be the handshake message the whole finding rests on. */
    if (s_lock && xSemaphoreTake(s_lock, 1) == pdTRUE) {
        ph_observe(&s_engine, &ev->u.dot11, ev->t_us);
        xSemaphoreGive(s_lock);
    }
}

/* One judgement, shared by the turn (active) and the background. Caller
 * holds s_lock. */
static void harvest_evaluate(uint64_t now, bool active)
{
    {
        static uint32_t s_granted;
        const uint32_t g = s_grants;
        if (g != s_granted) {
            s_granted = g;
            ph_turn_granted(&s_engine, s_grant_us);
        }
    }
    /* WHAT THE RECEIVER IS DOING, first: the settle below bills a silence
     * only if the receiver sat on that channel, with data frames coming,
     * from the event until now. */
    {
        uint8_t ch = 0;
        uint64_t since = 0;
        bool data = false;
        pharos_radio_hearing(&ch, &since, &data);
        ph_hearing(&s_engine, (ch && data) ? ch : (uint8_t)PH_HEAR_NOTHING, since);
    }
    ph_settle(&s_engine, now);

    /* The ceiling is earned on the channel the evidence was heard on, from
     * the receiver's real share of it - not on wherever the receiver
     * happens to be at this instant, under somebody else's plan. */
    const uint8_t judged = s_verdict.evidence_channel ? s_verdict.evidence_channel
                                                      : pharos_radio_channel();
    uint16_t yield = pharos_radio_air_yield_permil(12000u);
    if (active) {
        const uint16_t own = pharos_bus_yield_permil(&s_bus);
        if (own < yield) {
            yield = own;
        }
    }
    ph_context_t ctx = {
        .dwell_permil = pharos_radio_air_permil(judged, 12000u),
        .yield_permil = yield,
        .mfp_required = false, /* the engine also learns this from the air */
        .now_us = now,
    };
    ph_verdict_t v;
    ph_evaluate(&s_engine, &ctx, &v);

    if ((v.notes & PH_NOTE_LEAD) && !(s_verdict.notes & PH_NOTE_LEAD)) {
        ESP_LOGI(TAG, "overheard: joins=%u not-listened-to=%u rejoins=%u - a lead%s",
                 (unsigned)v.assoc_reqs, (unsigned)v.approaches_unknown,
                 (unsigned)v.rejoins,
                 v.ask_turn ? ", asking for the radio" : "");
    }
    if (v.band != s_last_band) {
        ESP_LOGI(TAG, "%s score=%u/%u forced=%u pmkid=%u unused=%u victims=%u ch%u \"%s\" %s",
                 ph_band_name(v.band), v.score, v.ceiling,
                 (unsigned)v.forced_cycles, (unsigned)v.pmkid_orphans,
                 (unsigned)v.touch_and_go, (unsigned)v.victims,
                 (unsigned)v.evidence_channel, v.headline,
                 active ? "on its turn" : "overheard");
        s_last_band = v.band;
    }
    s_verdict = v;
}

/* Judged while NOT holding the radio: on the analytics task, a few times a
 * second, from what was overheard under whichever lens does hold it. */
static void harvest_judge(uint64_t now_us)
{
    if (!s_lock || xSemaphoreTake(s_lock, 1) != pdTRUE) {
        return;
    }
    harvest_evaluate(now_us, false);
    xSemaphoreGive(s_lock);
}

static void harvest_tick(uint32_t dt_ms)
{
    if (s_radio_down) {
        s_down_ms += dt_ms;
        if (s_down_ms >= 2000u) {
            s_down_ms = 0;
            if (harvest_rx(0)) {
                s_radio_down = false;
                ESP_LOGI(TAG, "the receiver is back: sweeping again");
            }
        }
        return;
    }
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) {
        return;
    }
    const uint64_t now = (uint64_t)esp_timer_get_time();
    harvest_evaluate(now, true);
    const ph_verdict_t v = s_verdict;
    xSemaphoreGive(s_lock);

    if (s_camp_requested) {
        return; /* the operator chose where to stand */
    }

    /* LOCK ON, AND LET GO - on the UI task, the only one that may retune.
     *
     * Camped because of a lead or a finding, the lens stays while new things
     * keep being heard and a little after: the collector's next approach is
     * what the camp is for. It leaves after eight seconds with nothing new,
     * and - unless a finding is live - after forty-five whatever is heard,
     * because a camped Harvest hears no capture on any other channel and
     * keeps the radio from every other watch. */
    const bool finding_live = v.score >= 45u && v.evidence_us &&
                              now >= v.evidence_us &&
                              (now - v.evidence_us) <= PH_LIVE_US;
    if (s_own_camp) {
        const uint32_t mark = v.assoc_reqs + v.m1_seen + v.forced_cycles +
                              v.pmkid_orphans + v.touch_and_go + v.rejoins;
        if (mark != s_heard_mark) {
            s_heard_mark = mark;
            s_quiet_ms = 0;
        } else {
            s_quiet_ms += dt_ms;
        }
        s_camped_ms += dt_ms;
        if (!finding_live &&
            (s_quiet_ms >= HARVEST_QUIET_MS || s_camped_ms >= HARVEST_CAMP_MAX_MS)) {
            pharos_radio_rx_stop();
            ESP_LOGI(TAG, "channel %u has gone quiet: back to the sweep",
                     (unsigned)s_own_camp);
            s_own_camp = 0;
            s_holding = false;
            if (!harvest_rx(0)) {
                ESP_LOGE(TAG, "the receiver would not restart its sweep");
                s_radio_down = true;
                s_down_ms = 0;
            }
        }
    } else if (v.ask_turn && v.want_channel) {
        /* Met on its own sweeping turn: no need to ask anybody. */
        pharos_radio_rx_stop();
        if (harvest_rx(v.want_channel)) {
            s_own_camp = v.want_channel;
            s_holding = true;
            s_quiet_ms = 0;
            s_camped_ms = 0;
            s_grant_us = now;
            s_grants++;
            ESP_LOGI(TAG, "something to judge: camping on channel %u",
                     (unsigned)s_own_camp);
        } else if (!harvest_rx(0)) {
            ESP_LOGE(TAG, "the receiver would not restart");
            s_radio_down = true;
            s_down_ms = 0;
        }
    }
}

bool pharos_lens_harvest_snapshot(ph_verdict_t *out)
{
    return pharos_lens_copy(s_lock, out, &s_verdict, sizeof(s_verdict));
}

bool pharos_lens_harvest_report(char *buf, size_t cap, prt_redact_t redact, uint32_t salt)
{
    prt_t w;
    prt_init(&w, buf, cap, redact, salt);
    prt_obj_begin(&w, NULL);
    prt_str(&w, "tool", "pharos");
    prt_str(&w, "lens", "wifi.harvest");
    prt_u32(&w, "uptime_ms", (uint32_t)(esp_timer_get_time() / 1000));
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        prt_str(&w, "band", ph_band_name(s_verdict.band));
        prt_u32(&w, "score", s_verdict.score);
        prt_u32(&w, "ceiling", s_verdict.ceiling);
        prt_u32(&w, "families", s_verdict.families);
        prt_u32(&w, "forced_cycles", s_verdict.forced_cycles);
        prt_u32(&w, "pmkid_orphans", s_verdict.pmkid_orphans);
        prt_u32(&w, "victims", s_verdict.victims);
        prt_u32(&w, "handshakes", s_verdict.handshakes);
        if (s_verdict.victims) {
            prt_mac(&w, "worst_client", s_verdict.worst_client);
            prt_mac(&w, "worst_bssid", s_verdict.worst_bssid);
        }
        prt_str(&w, "advice", ph_band_advice(s_verdict.band));
        xSemaphoreGive(s_lock);
    }
    prt_obj_end(&w);
    return prt_finish(&w);
}

/* Aegis: this lens speaks for the HARVEST stage. */
static bool k_harvest_stage(uint8_t *stage, uint8_t *score, uint8_t *ceiling)
{
    *stage = 3; /* PA_STAGE_HARVEST */
    *score = s_verdict.score;
    *ceiling = s_verdict.ceiling;
    return true;
}

static struct pharos_bus *harvest_ingest(void) { return &s_bus; }

static bool k_harvest_display(struct pharos_lens_display *o)
{
    if (s_radio_down) {
        pharos_lens_radio_down(o);
        return true;
    }
    /* A copy under the lock: the verdict is rewritten on the analytics task
     * four times a second now, whichever lens is on the glass. */
    ph_verdict_t v;
    if (!pharos_lens_harvest_snapshot(&v)) {
        return false;
    }
    snprintf(o->big, sizeof(o->big), "%u", v.score);
    /* The band's name claims handshakes; when none were seen and the score
     * came from another lead, the face must not say so. */
    snprintf(o->band, sizeof(o->band), "%s",
             (v.band == PH_BAND_HANDSHAKES && v.handshakes == 0u)
                 ? "ACTIVITY" : ph_band_name(v.band));
    /* THE NUMBERS THAT FIRED, NOT A FIXED THREE.
     *
     * This read "forced 0  pmkid 0  ceil 96" during a live attack that had
     * been caught by the association family - three zeros under a SUSPECTED
     * headline, which reads as a device that has broken rather than one that
     * has found something. */
    snprintf(o->detail, sizeof(o->detail), "%u of %u joins unused, can reach %u",
             (unsigned)v.touch_and_go, (unsigned)v.assoc_reqs, v.ceiling);
    /* When nothing is wrong, the most useful thing this lens can say is that
     * the clientless attack does not work here - which is a result, not an
     * absence. Only when there is no louder finding to report. */
    if (v.band <= PH_BAND_HANDSHAKES && (v.notes & PH_NOTE_NO_PMKID)) {
        snprintf(o->advice, sizeof(o->advice), "%s",
                 "This network hands out no PMKIDs, so the clientless attack fails here");
    } else {
        snprintf(o->advice, sizeof(o->advice), "%s", v.headline ? v.headline : "");
    }
    o->score = v.score; o->ceiling = v.ceiling; o->has_score = true;
    o->raw_score = v.raw_score;

    /* WHAT THIS MEANS ON THE HOME RING, stated rather than read off the
     * score. Listening all day, the score sits in the twenties whenever
     * anybody's phone has joined a network in the last two minutes -
     * "handshakes seen, nothing forcing them" - and a ring that calls that
     * "worth a look" says it for ever. Below SUSPECTED this lens has
     * nothing to report to the front page. */
    o->has_alert = true;
    o->alert = (v.score >= 70u) ? 3u : (v.score >= 45u) ? 2u : 0u;
    if (v.score >= 45u) {
        o->hostile_us = v.evidence_us;
    }
    /* Asking for the radio (a lead to judge, or a finding still going on
     * that only a camped receiver can confirm), and - on its own turn -
     * keeping it while the camp lasts. The channel goes with it. */
    o->hold = v.ask_turn || s_holding;
    if (v.ask_turn) {
        o->subject_channel = v.want_channel;
    } else if (v.evidence_channel) {
        o->subject_channel = v.evidence_channel;
    }
    if ((v.notes & PH_NOTE_LEAD) && v.score < 45u) {
        /* Not a finding: something overheard that only a closer listen can
         * judge. Said, so a hand-over nobody asked for is not a mystery. */
        snprintf(o->why, sizeof(o->why), "overheard a join, checking");
    }
    /* WHY it thinks so, on the glass. The engine has computed these families
     * all along; nothing was carrying them to the face, so this lens lit no
     * chips at all and its score had to be taken on trust. */
    /* FIVE FAMILIES, FOUR CHIPS.
     *
     * PH_FAM_TOUCH_GO is bit 4 and the face carries PHAROS_DISP_FAMILIES = 4,
     * so passing the engine's bitmap straight through did two wrong things at
     * once: the family that had actually fired could not be drawn at all, and
     * REPEAT (bit 2) lit whichever chip sat in slot 2 regardless of what that
     * slot was labelled.
     *
     * So the display bitmap is BUILT rather than forwarded. REPEAT and BREADTH
     * both mean "more than one victim" and share the last chip; the
     * association family gets one of its own, because it is now the evidence
     * most likely to be the reason the score moved. */
    /* Four chips for six families, so the map is explicit rather than a raw
     * bit copy: FORCED, PMKID, REACH and the approach that went nowhere are
     * the four an operator acts on. REPEAT and BREADTH stay in the rows. */
    o->families = (uint8_t)(((v.families & PH_FAM_FORCED)   ? (1u << 0) : 0u) |
                            ((v.families & PH_FAM_PMKID)    ? (1u << 1) : 0u) |
                            ((v.families & PH_FAM_REACH)    ? (1u << 2) : 0u) |
                            ((v.families & PH_FAM_TOUCH_GO) ? (1u << 3) : 0u));
    o->fam_label[0] = "FORCED";
    o->fam_label[1] = "PMKID";
    /* Bit 2 is REACH (one radio across many networks) and bit 3 is the
     * approach that went nowhere; the labels were the other way round. */
    o->fam_label[2] = "SPREAD";
    o->fam_label[3] = "JOINED";
    o->has_history = pharos_pulse_fill(&s_pulse, (uint64_t)esp_timer_get_time(), o->history);
    /* WHO AND AT WHOM (see pharos_lens_display.actor). The collector does
     * not have to transmit under its own name, so it is described; the
     * device being forced to sign in again is a real address and is named. */
    if (v.score >= 45u) {
        snprintf(o->actor, sizeof(o->actor), "%s",
                 v.forced_cycles ? "Someone forcing devices to sign in again"
                                 : "Someone collecting sign-ins to crack later");
        const uint8_t *c = v.worst_client;
        if (c[0] | c[1] | c[2] | c[3] | c[4] | c[5]) {
            snprintf(o->target, sizeof(o->target),
                     "The Wi-Fi password, through %02X:%02X:%02X:%02X:%02X:%02X",
                     c[0], c[1], c[2], c[3], c[4], c[5]);
        } else {
            snprintf(o->target, sizeof(o->target), "The Wi-Fi password");
        }
    }
    return true;
}

/* Which client is being forced off, and by whom. The score says somebody is
 * farming handshakes; these rows say whose. */
static bool k_harvest_row(unsigned index, struct pharos_lens_row *out)
{
    ph_verdict_t v;
    if (!pharos_lens_harvest_snapshot(&v)) {
        return false;
    }
    switch (index) {
    case 0:
        snprintf(out->left, sizeof(out->left), "forced cycles");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.forced_cycles);
        out->tone = v.forced_cycles ? PHAROS_TONE_BAD : PHAROS_TONE_GOOD;
        return true;
    case 1:
        snprintf(out->left, sizeof(out->left), "handshakes seen");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.handshakes);
        out->tone = PHAROS_TONE_NEUTRAL;
        return true;
    case 2:
        /* A ZERO HERE MEANT TWO DIFFERENT THINGS AND LOOKED THE SAME.
         *
         * "nothing has happened yet" and "this network cannot be attacked
         * that way at all" are opposite answers, and the second is a security
         * finding that was being drawn as a blank. */
        snprintf(out->left, sizeof(out->left), "PMKID requests");
        if (v.pmkid_orphans) {
            snprintf(out->right, sizeof(out->right), "%u",
                     (unsigned)v.pmkid_orphans);
            out->tone = PHAROS_TONE_WARN;
        } else if (v.notes & PH_NOTE_NO_PMKID) {
            snprintf(out->right, sizeof(out->right), "not offered");
            out->tone = PHAROS_TONE_GOOD;
        } else {
            snprintf(out->right, sizeof(out->right), "-");
            out->tone = PHAROS_TONE_DIM;
        }
        return true;
    case 3:
        /* The sample that licenses the claim above. */
        snprintf(out->left, sizeof(out->left), "message 1s carrying one");
        snprintf(out->right, sizeof(out->right), "%u/%u",
                 (unsigned)v.m1_with_pmkid, (unsigned)v.m1_seen);
        out->tone = v.m1_seen ? PHAROS_TONE_NEUTRAL : PHAROS_TONE_DIM;
        return true;
    case 4:
        /* The collector's own signature: one address across many networks.
         * A client associates with the network it belongs to; it does not
         * shop. */
        snprintf(out->left, sizeof(out->left), "one radio reached");
        if (v.widest_reach <= 1u) {
            snprintf(out->right, sizeof(out->right), "-");
            out->tone = PHAROS_TONE_DIM;
        } else {
            snprintf(out->right, sizeof(out->right), "%u nets",
                     (unsigned)(v.widest_reach > 99u ? 99u : v.widest_reach));
            out->tone = (v.families & PH_FAM_REACH) ? PHAROS_TONE_BAD
                                                    : PHAROS_TONE_WARN;
        }
        return true;
    case 5:
        /* THE FRAME WE CAN ACTUALLY RELY ON SEEING. A live PMKID attack ran
         * for minutes against this device and every EAPOL counter stayed at
         * zero, because message 1 is one brief data frame. The association
         * request that precedes it is management: unencrypted, always
         * delivered, and unskippable. */
        snprintf(out->left, sizeof(out->left), "associations seen");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.assoc_reqs);
        out->tone = v.assoc_reqs ? PHAROS_TONE_NEUTRAL : PHAROS_TONE_DIM;
        return true;
    case 6:
        snprintf(out->left, sizeof(out->left), "joined, never used it");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.touch_and_go);
        out->tone = (v.touch_and_go >= 2) ? PHAROS_TONE_BAD
                  : v.touch_and_go ? PHAROS_TONE_WARN : PHAROS_TONE_GOOD;
        return true;
    case 7:
        snprintf(out->left, sizeof(out->left), "clients affected");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.victims);
        out->tone = v.victims ? PHAROS_TONE_BAD : PHAROS_TONE_GOOD;
        return true;
    case 8:
        snprintf(out->left, sizeof(out->left), "worst client");
        snprintf(out->right, sizeof(out->right), "%02x:%02x:%02x",
                 v.worst_client[3], v.worst_client[4], v.worst_client[5]);
        out->tone = v.victims ? PHAROS_TONE_BAD : PHAROS_TONE_DIM;
        return true;
    case 9:
        snprintf(out->left, sizeof(out->left), "on network");
        snprintf(out->right, sizeof(out->right), "%02x:%02x:%02x",
                 v.worst_bssid[3], v.worst_bssid[4], v.worst_bssid[5]);
        out->tone = PHAROS_TONE_DIM;
        return true;
    case 10:
        /* THE JOINS IT COULD NOT JUDGE. A client that joined while the
         * receiver was on another channel is neither "used it" nor "never
         * used it", and a page that showed only the two it could count
         * would read as if it had seen everything. */
        snprintf(out->left, sizeof(out->left), "joins not listened to");
        snprintf(out->right, sizeof(out->right), "%u",
                 (unsigned)(v.approaches_unknown > 999u ? 999u : v.approaches_unknown));
        out->tone = PHAROS_TONE_LIMIT;
        return true;
    default:
        return false;
    }
}

static const pharos_lens_t k_harvest = {
    .id = "wifi.harvest",
    .purpose = "handshake capture",
    .name = "Harvest",
    .summary = "Catches somebody collecting handshakes to crack offline",
    .glyph = "key",
    .kind = PHAROS_LENS_OBSERVE,
    .caps = PHAROS_CAP_WIFI_RX | PHAROS_CAP_WIFI_CHAN | PHAROS_CAP_STORAGE_W,
    .budget_ma = 140,
    .on_mount = harvest_mount,
    .on_start = harvest_start,
    .on_stop = harvest_stop,
    .on_tick = harvest_tick,
    .on_event = harvest_event,
    /* The joins and the disconnects (management, always delivered) and the
     * handshake messages and who is talking (data, which the radio hands on
     * under every lens), whichever detector holds the radio. */
    .wants = PHAROS_WANT_JOIN | PHAROS_WANT_DISC | PHAROS_WANT_DATA | PHAROS_WANT_EAPOL,
    .on_arm = harvest_arm,
    .on_judge = harvest_judge,
    .ingest = harvest_ingest,
    .stage_report = k_harvest_stage,
    .display = k_harvest_display,
    .row = k_harvest_row,
    .row_head_left = "HANDSHAKE HUNT",
    .row_head_right = "COUNT",
};

PHAROS_LENS_REGISTER(&k_harvest);

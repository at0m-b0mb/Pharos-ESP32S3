/* Pharos lens: Watch - the deauthentication sentinel
 *
 * The blue-team headliner. It listens for somebody knocking clients off a
 * network and grades what it hears, honestly, with a confidence ceiling tied
 * to how much of the channel it is actually hearing.
 *
 * All the judgement is in pharos_watch.c, which is pure and host-tested. This
 * file is plumbing: bring the radio up, feed frames to the engine on the
 * analytics core, and hand the UI a snapshot. If you find yourself writing an
 * `if` here that decides whether something is an attack, it belongs in the
 * engine with a test, not in the lens.
 */
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "pharos_air.h"
#include "pharos_bus.h"
#include "pharos_lens.h"
#include "pharos_radio.h"
#include "pharos_report.h"
#include "pharos_attrib.h"
#include "pharos_watch.h"

static const char *TAG = "lens.watch";
static bool s_radio_down; /* a retune failed: see pharos_lens_radio_down */

#define WATCH_RING 1024 /* a flood is exactly when the ring matters */

EXT_RAM_BSS_ATTR static pharos_event_t s_slots[WATCH_RING];
static pharos_bus_t s_bus;
EXT_RAM_BSS_ATTR static pw_engine_t s_engine;
EXT_RAM_BSS_ATTR static pat_engine_t s_attrib;
static pw_verdict_t s_verdict;
/* THE ATTRIBUTION, EVALUATED ONCE PER TICK UNDER THE LOCK.
 *
 * The five case-file rows each used to call pat_evaluate() themselves, from
 * the UI task, over a table the analytics task was writing with no lock on
 * either side. Two faults followed.
 *
 * The torn read: both accumulators add to the sum BEFORE bumping the count,
 * so a reader landing between the two statements divides a sum of N+1
 * samples by N. pat_evaluate does that division twice, and the result is
 * compared against PAT_RSSI_WINDOW, which is 4 dB - so the tear does not
 * nudge the match, it moves radios cleanly in or out of it. With forged_n at
 * 1 and a doubled sum, the mean of a -70 dBm attacker is -140, and
 * (int8_t)(-140) is +116: the row printed "attacker level 116dBm", a level
 * no receiver can observe.
 *
 * And five separate walks of a table being mutated between them meant rows
 * 15 to 19 were not guaranteed to describe one verdict: one row could name a
 * lead while the next printed "not heard".
 *
 * Both are fixed by evaluating once, under the lock, into this. on_tick and
 * the rows both run on the UI task, so the rows may read it freely. */
static pat_verdict_t s_attrib_verdict;
static SemaphoreHandle_t s_lock;
static bool s_camp_requested;
static uint8_t s_camp_channel;

/* THE OPERATOR'S STANDING CHOICE, KEPT APART FROM THE LENS' OWN LOCK-ON.
 *
 * s_camp_requested is written by TWO things: the operator, through
 * pharos_lens_watch_camp(), and the lens itself, through watch_camp_on() when
 * the rate family fires. Only the first is a standing choice.
 *
 * Making the whole flag survive a mount wedged the radio. The auto-lock sets
 * s_camp_requested and a 20 s timer; the timer is session state and mount
 * clears it, but the flag was not, so a lock-on interrupted by ANY navigation
 * away from Watch came back camped with no timer left to expire it - and the
 * tick cannot undo that, because every path that clears the camp is guarded by
 * s_lock_ms being non-zero or by the radio not already being camped. Every
 * Watch turn for the rest of the session then listened to one channel.
 *
 * So the operator's choice is held separately and mount restores the lens to
 * it, which erases an auto-lock and preserves a `watch camp 6`. */
static bool s_operator_camp;
static uint8_t s_operator_channel;

/* ---- the lock-on -----------------------------------------------------
 *
 * The confidence ceiling is a function of how much of the channel this
 * receiver actually hears, so a hopping Watch tops out around 60 - SUSPICIOUS,
 * never an alarm - on any evidence that is a measurement rather than a
 * contradiction. The way out is to stop hopping. Until now the only way to do
 * that was a console command over USB, which is not something anybody does
 * while holding the device up in a corridor.
 *
 * So the lens does it itself: survey until disconnect traffic appears, then
 * camp on the channel carrying it for long enough to earn a real reading, then
 * release and carry on surveying. That is the same survey-then-hunt shape a
 * person would use, and it is the difference between a detector that reports
 * and one that only ever hints.
 *
 * The centre tap overrides it either way - see watch_select. */
#define WATCH_LOCK_MS   20000u /* long enough for the ceiling to be worth it */
#define WATCH_RELOCK_MS 10000u /* survey at least this long before re-arming */

static uint32_t s_lock_ms;    /* time left camped, 0 = surveying   */
static uint32_t s_survey_ms;  /* time spent surveying since a lock */
static uint8_t s_last_pressure; /* the channel the last verdict named */
static pw_band_t s_last_band;   /* the last verdict's band, across a mount */
static bool s_survey_asked;     /* the operator typed `watch survey`     */
static uint32_t s_since_retune_ms;
static bool s_manual;         /* the operator took the wheel       */
static uint32_t s_log_accum_ms;

/* THE LIFE OF THE EVIDENCE BEING JUDGED: from the first disconnect of this
 * episode to now. The verdict's window follows it, so "how much of this was
 * I on its channel for" is asked about the thing itself and not about a
 * fixed fifteen seconds most of which predate it. */
static pair_span_t s_episode;
#define WATCH_EPISODE_GAP_US 15000000ull

/* ARMED ONCE, THEN IT OVERHEARS. Watch receives every management frame the
 * receiver delivers, whichever lens holds the radio (see pharos_lens_t.wants),
 * so its lock and its engine have to exist before its first turn and must
 * never be made twice. Mount calls this too, for a Watch opened before the
 * ring armed it. */
static bool watch_arm(void)
{
    static bool s_primed;
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
    }
    if (!s_primed && s_lock) {
        pw_reset(&s_engine);
        pat_reset(&s_attrib);
        s_survey_ms = 0;
        s_primed = true;
    }
    return s_lock != NULL;
}

static bool watch_mount(void)
{
    s_radio_down = false; /* a fresh start gets a fresh chance */
    /* THE RING COULD NEVER LOCK ON. Both counters were zeroed every mount,
     * the auto lock-on needs WATCH_RELOCK_MS of survey, and a watchtower
     * turn is 5 s - so on the ring Watch always hopped, its ceiling stayed
     * at 60, and the tower's ALARM line is 70: the headline detector could
     * not raise an alarm in the mode the device ships in. The survey time
     * is cumulative by definition, and the engine's own window ages its
     * evidence, so both survive a mount. Attribution has no clock, so it is
     * still reset: a stale radio there would be a false name. */
    if (!watch_arm()) {
        return false;
    }
    /* Attribution is kept while an attack is fresh: it has been gathering
     * the forged frames' profile in the background, and wiping it at the
     * moment Watch takes the radio threw away exactly what the hand-off was
     * for. With nothing hostile in the last twenty seconds it is reset as
     * before - a stale radio there would be a false name. */
    {
        const uint64_t t = (uint64_t)esp_timer_get_time();
        if (!s_engine.last_hostile_us || t - s_engine.last_hostile_us >= 20000000ull) {
            pat_reset(&s_attrib);
        }
    }
    memset(&s_verdict, 0, sizeof(s_verdict));
    s_lock_ms = 0;
    /* Back to whatever the OPERATOR last asked for - which erases an auto
     * lock-on and keeps a `watch camp 6`. See s_operator_camp. */
    s_camp_requested = s_operator_camp;
    s_camp_channel = s_operator_channel;
    s_manual = s_operator_camp;
    /* BACK MID-ATTACK: STAND WHERE THE FRAMES WERE. A mount used to start
     * every turn hopping, so a watch that left an attack camped came back
     * surveying and spent a sweep finding it again. If the engine heard a
     * hostile frame within the last twenty seconds, camp there at once. */
    if (!s_operator_camp && !s_survey_asked && s_engine.last_hostile_us &&
        s_last_pressure && s_last_band >= PW_BAND_ELEVATED) {
        const uint64_t now = (uint64_t)esp_timer_get_time();
        if (now - s_engine.last_hostile_us < 20000000ull) {
            s_camp_requested = true;
            s_camp_channel = s_last_pressure;
            s_lock_ms = WATCH_LOCK_MS;
        }
    }
    s_survey_asked = false;
    /* WHAT THE OPERATOR ASKED FOR IS NOT SESSION STATE.
     *
     * s_manual and s_camp_requested are a standing choice - "watch THIS
     * channel, and do not wander off it" - and mount used to wipe both. That
     * never showed while the console restarted the radio itself, because it
     * did so after setting them and never passed through mount. Now that the
     * restart is a lens request applied on the UI task, activate() calls
     * on_mount() first, so `watch camp 6` set the channel, mount erased it,
     * and the radio came back hopping. Measured on the device.
     *
     * Harvest and Locate already keep theirs across a mount; this is the one
     * that did not. The engine, the verdict and the timers above ARE session
     * state and are still reset. `watch survey` is how the choice is undone. */
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
    }
    return s_lock && pharos_bus_init(&s_bus, s_slots, WATCH_RING);
}

static bool watch_start(void)
{
    /* The ring may have handed us the radio because it heard disconnects:
     * camp on that channel now rather than surveying for a sweep first. */
    {
        const uint8_t hint = pharos_lens_take_channel_hint();
        if (hint && !s_operator_camp) {
            /* The ring's hint is fresher than anything a mount remembered;
             * only an operator's own camp outranks it. */
            s_camp_requested = true;
            s_camp_channel = hint;
            s_lock_ms = WATCH_LOCK_MS;
            ESP_LOGI(TAG, "handed the radio with a hint: camping on channel %u", hint);
        }
    }
    pharos_scan_plan_t plan = s_camp_requested
                                  ? pharos_scan_plan_camp(s_camp_channel)
                                  : pharos_scan_plan_survey();
    plan.want_mgmt = true;
    return pharos_radio_rx_start(&plan, &s_bus);
}

static void watch_stop(void)
{
    pharos_radio_rx_stop();
}

/* Analytics core. */
static void watch_event(const pharos_event_t *ev)
{
    if (!ev || ev->type != PHAROS_EV_DOT11) {
        return;
    }
    /* THE ANALYTICS TASK WRITES; THE UI TASK READS. Without this the engines
     * below were mutated on one core while being walked on the other. The
     * wait is generous because the UI holds this only to evaluate, and
     * dropping a frame here would lose evidence rather than merely delay
     * it. */
    /* One tick, not twenty milliseconds: under a flood a 20 ms stall per
     * frame on the analytics task filled the ring, and the dropped frames
     * lowered the ceiling exactly when it mattered. */
    if (!s_lock || xSemaphoreTake(s_lock, 1) != pdTRUE) {
        return;
    }
    pw_observe(&s_engine, &ev->u.dot11, ev->t_us);

    /* ATTRIBUTION RUNS ALONGSIDE, NOT INSIDE.
     *
     * Every frame builds the room's level profile, whoever sent it - that is
     * the reference the forgery is later matched against, and it has to exist
     * BEFORE the attack starts to be worth anything.
     *
     * A disconnect frame that Watch has decided is forged also feeds the
     * attacker's own profile and the tool tells. The address it claims is not
     * used for either: that address is the forgery. */
    const pharos_ev_dot11_t *d = &ev->u.dot11;
    pat_observe(&s_attrib, d->a2, d->rssi);

    /* EVERY disconnect frame, not only the ones already proved forged.
     *
     * Asking Watch for a verdict per frame would mean running the whole
     * evaluation in the hot path, and it is not needed: the exclusion rule
     * does the same work for free. If these frames are GENUINE they arrive at
     * the real access point's level, the only radio that matches is the
     * address they claim to be, and that address is excluded - so a healthy
     * network produces no lead at all. A forgery arrives at somebody else's
     * level and matches somebody else. */
    if (d->type == PHAROS_FT_MGMT &&
        (d->subtype == PHAROS_ST_DEAUTH || d->subtype == PHAROS_ST_DISASSOC)) {
        pat_observe_forged(&s_attrib, d->rssi, d->seq, d->duration,
                           d->reason_or_status);
        pair_span_note(&s_episode, ev->t_us, WATCH_EPISODE_GAP_US);
    }
    xSemaphoreGive(s_lock);
}

/* RETUNING TEARS THE RECEIVER DOWN. IF IT DOES NOT COME BACK, SAY SO.
 *
 * Both of these stop the Wi-Fi driver and start it again with a different
 * plan, and both used to throw away the result. When the restart failed the
 * lens stayed live on a radio that was no longer listening: within one window
 * the last frames rolled out and the face read QUIET - on the very channel
 * the operator had just asked it to watch most closely.
 *
 * A lens that cannot hear must not report quiet. Falling back to the survey
 * plan is the honest recovery, because it is the one that was working a
 * moment ago; if even that will not start, the failure is logged and the
 * caller is told, rather than the screen implying an empty channel. */
static bool watch_retune(void)
{
    pharos_radio_rx_stop();
    s_radio_down = false;
    if (watch_start()) {
        return true;
    }
    ESP_LOGE(TAG, "the receiver would not restart - falling back to survey");
    s_camp_requested = false;
    if (watch_start()) {
        return true;
    }
    ESP_LOGE(TAG, "the receiver is down; this lens is not hearing anything");
    s_radio_down = true;
    return false;
}

/* Stop hopping and hold `channel`. Called only from the UI task. */
static void watch_camp_on(uint8_t channel)
{
    s_camp_requested = true;
    s_camp_channel = channel;
    (void)watch_retune();
}

static void watch_survey_now(void)
{
    s_camp_requested = false;
    (void)watch_retune();
}

/* JUDGE WHAT HAS BEEN HEARD, and publish it. Caller holds s_lock.
 *
 * Split out of the tick because Watch is now judged in two places: by its
 * own tick while it holds the radio, and by on_judge on the analytics task
 * while it does not - which is most of the time, and is what turns "the
 * frames reached the engine" into "the device said so". Nothing in here
 * touches the radio; the lock-on state machine stays in the tick, which
 * only the lens holding the radio gets. */
static void watch_evaluate(uint64_t now, uint32_t dt_ms, bool active, pw_verdict_t *out)
{
    const uint8_t chan = pharos_radio_channel();
    /* Fifteen seconds, not ten.
     *
     * Real deauthentication tools fire in bursts with gaps between them -
     * aireplay-ng's default is 64 frames per round - and a ten-second window
     * can land entirely inside a gap. On hardware, against a live flood, the
     * verdict blinked FLOOD LIKELY -> QUIET -> FLOOD LIKELY as the window
     * rolled across those gaps. An alarm that switches itself off between
     * bursts is an alarm the operator misses.
     *
     * The engine keeps PW_WINDOW_SLOTS (16) seconds of per-second counts
     * anyway, so widening the window to fifteen costs nothing and spans the
     * gap. It is also the honest fix rather than latching a stale verdict on
     * the glass: the number still describes a window that actually happened. */
    /* ...AND NOW THE WINDOW IS THE EPISODE, AND THE AIRTIME IS THE LEDGER'S.
     *
     * Two things changed when every frame began reaching this engine
     * whichever lens held the radio. The dwell figure used to be the active
     * capture's own, zeroed at every start: a Watch handed the radio because
     * of a burst heard while HOPPING read "100% on this channel" the moment
     * it camped and judged those frames under a camped ceiling. The ledger
     * remembers across captures, so the share is the real one. And the
     * window is the life of the evidence - at least two seconds, at most the
     * fifteen above - so a receiver that has sat on a burst since it began
     * is not diluted by thirteen seconds of hopping that predate it. Once an
     * episode is fifteen seconds old this is the fixed window again. */
    const uint32_t win = pair_span_window_ms(&s_episode, now, WATCH_EPISODE_GAP_US);
    uint8_t judged = pw_pressure_channel(&s_engine, now, win);
    if (!judged) {
        judged = chan;
    }
    /* The ring's yield as the ledger saw it, and - while this lens owns the
     * ring - its own count too, whichever is worse. */
    uint16_t yield = pharos_radio_air_yield_permil(win);
    if (active) {
        const uint16_t own = pharos_bus_yield_permil(&s_bus);
        if (own < yield) {
            yield = own;
        }
    }
    pw_context_t ctx = {
        .dwell_permil = pharos_radio_air_permil(judged, win),
        .bus_yield_permil = yield,
        .window_ms = win,
    };
    pw_verdict_t v;
    pw_evaluate(&s_engine, now, &ctx, &v);

    /* Log on a band change, and also once a second while anything above
     * BACKGROUND is in view - a band that sits still is exactly when the
     * operator most wants the supporting numbers, and "it said SUSPICIOUS
     * once and then went quiet" is not a usable field report. */
    s_log_accum_ms += dt_ms;
    const bool interesting = (v.band >= PW_BAND_ELEVATED);
    if (v.band != s_verdict.band || (interesting && s_log_accum_ms >= 2000u)) {
        if (v.band != s_verdict.band) {
            s_log_accum_ms = 0;
        } else {
            s_log_accum_ms = 0;
        }
        const char *why = pw_forgery_name(v.forgery);
        ESP_LOGI(TAG,
                 "%s %u/%u ch%u \"%s\" fam=0x%02x est=%u.%02u/s peak=%u obs=%u "
                 "bcast=%u%% victims=%u burst=%u src=%02x:%02x:%02x:%02x:%02x:%02x "
                 "rssi d=%d/s=%d seqv=%u rejoin=%u/%u dwell=%u%% %s",
                 pw_band_name(v.band), v.score, v.ceiling,
                 (unsigned)(v.channel ? v.channel : chan),
                 v.ssid[0] ? v.ssid : "?",
                 v.families,
                 v.est_per_s_x100 / 100, v.est_per_s_x100 % 100,
                 (unsigned)v.peak_second, (unsigned)v.observed,
                 (unsigned)(v.broadcast_permil / 10), (unsigned)v.distinct_victims,
                 (unsigned)v.max_burst,
                 v.src[0], v.src[1], v.src[2], v.src[3], v.src[4], v.src[5],
                 (int)v.rssi_delta, (int)v.rssi_spread,
                 (unsigned)v.seq_violations,
                 (unsigned)v.rejoins_after, (unsigned)v.rejoins,
                 ctx.dwell_permil / 10, why ? why : "");
    }
    s_verdict = v;
    /* Once, here, so every case-file row describes the same moment. */
    pat_evaluate(&s_attrib, v.src, &s_attrib_verdict);
    if (v.channel) {
        s_last_pressure = v.channel;
    }
    s_last_band = v.band;
    *out = v;
}

/* Judged while NOT holding the radio: on the analytics task, a few times a
 * second, from the frames overheard under whichever lens does hold it. */
static void watch_judge(uint64_t now_us)
{
    if (!s_lock || xSemaphoreTake(s_lock, 1) != pdTRUE) {
        return;
    }
    pw_verdict_t v;
    watch_evaluate(now_us, 250u, false, &v);
    xSemaphoreGive(s_lock);
}

static void watch_tick(uint32_t dt_ms)
{
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) {
        return;
    }
    const uint64_t now = (uint64_t)esp_timer_get_time();
    pw_verdict_t v;
    watch_evaluate(now, dt_ms, true, &v);
    const uint8_t pressure = v.channel;
    xSemaphoreGive(s_lock);
    s_since_retune_ms += dt_ms;

    /* The lock-on state machine. Deliberately outside the verdict mutex: it
     * restarts the radio, which is slow, and nothing else needs the lock held
     * while it happens. */
    if (s_manual) {
        return;
    }
    if (s_lock_ms) {
        s_lock_ms = (s_lock_ms > dt_ms) ? (s_lock_ms - dt_ms) : 0u;
        if (s_lock_ms == 0u) {
            ESP_LOGI(TAG, "lock expired; back to survey");
            watch_survey_now();
            s_survey_ms = 0;
        } else if (v.band >= PW_BAND_ELEVATED) {
            /* Still worth watching: hold the channel rather than letting the
             * timer drop us back into a survey mid-event. And stand where
             * the verdict says the network IS: a hint or a memory camps on
             * the receiver's channel, which can be the one next door. */
            s_lock_ms = WATCH_LOCK_MS;
            if (pressure && pressure != pharos_radio_channel() &&
                (v.families & PW_FAM_RATE) && s_since_retune_ms >= 3000u) {
                ESP_LOGI(TAG, "moving the lock to channel %u, where the network is", pressure);
                s_since_retune_ms = 0;
                watch_camp_on(pressure);
            }
        }
        return;
    }

    s_survey_ms += dt_ms;
    /* A burst is its own argument: four disconnects in one second is not
     * two busy channels competing, it is the thing this lens exists for,
     * and waiting out the re-lock gate cost most of a slice (found on the
     * bench: the first burst sat at SUSPICIOUS while the gate ran down). */
    if (s_survey_ms < WATCH_RELOCK_MS &&
        !(v.peak_second >= 4u && v.band >= PW_BAND_ELEVATED)) {
        return; /* do not thrash the radio between two busy channels */
    }
    /* Something is happening and we are only hearing a fourteenth of it. Go
     * and stand on it. Requiring the RATE family rather than merely a nonzero
     * count keeps the device from camping on one roaming client's timeout. */
    if (pressure && (v.families & PW_FAM_RATE) && !pharos_radio_is_camped()) {
        ESP_LOGI(TAG, "locking on to channel %u to raise the ceiling", pressure);
        s_since_retune_ms = 0;
        watch_camp_on(pressure);
        s_lock_ms = WATCH_LOCK_MS;
    }
}

/* The centre tap while Watch is running: take the wheel.
 *
 * First tap camps here and stays camped; second tap goes back to surveying and
 * hands the lock-on back to the lens. An operator who has decided where to
 * stand should not have the device wander off after twenty seconds. */
static const char *watch_action(void)
{
    return (s_manual && pharos_radio_is_camped()) ? "STOP CAMPING" : "CAMP HERE";
}

static void watch_select(void)
{
    if (!s_manual || !pharos_radio_is_camped()) {
        uint8_t ch = s_verdict.channel;
        if (!ch) {
            ch = pharos_radio_channel();
        }
        if (!ch) {
            return;
        }
        s_manual = true;
        s_lock_ms = 0;
        /* A tap on the glass is the operator too, so it is a standing choice
         * and survives a mount - unlike the automatic lock-on, which does not.
         * See s_operator_camp. */
        s_operator_camp = true;
        s_operator_channel = ch;
        watch_camp_on(ch);
        ESP_LOGI(TAG, "operator camped on channel %u", ch);
    } else {
        s_manual = false;
        s_lock_ms = 0;
        s_survey_ms = 0;
        s_operator_camp = false;
        watch_survey_now();
        ESP_LOGI(TAG, "operator released the camp; surveying");
    }
}

bool pharos_lens_watch_snapshot(pw_verdict_t *out)
{
    if (!out || !s_lock) {
        return false;
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(5)) != pdTRUE) {
        return false;
    }
    *out = s_verdict;
    xSemaphoreGive(s_lock);
    return true;
}

/* The console's "camp here": stop hopping and hold one channel, which is what
 * actually raises the confidence ceiling.
 *
 * Both of these set s_manual, because an operator who has said where to stand
 * should not have the lens' own lock-on wander off twenty seconds later. The
 * centre tap on the glass clears it again - see watch_select. */
void pharos_lens_watch_camp(uint8_t channel)
{
    s_manual = true;
    s_lock_ms = 0;
    s_camp_requested = true;
    s_camp_channel = channel;
    /* The operator's own, so it survives a mount. */
    s_operator_camp = true;
    s_operator_channel = channel;
    /* STATE ONLY. The radio is restarted by whoever owns the lens lifecycle
     * - see the note in console_glue.c. Tearing the Wi-Fi driver down and
     * bringing it back up here ran that on the caller's task, which for the
     * console is the REPL's small stack, racing the UI task's own switch. */
    ESP_LOGI(TAG, "camp on channel %u requested (operator)", channel);
}

void pharos_lens_watch_survey(void)
{
    s_manual = false;
    s_lock_ms = 0;
    s_survey_ms = 0;
    s_camp_requested = false;
    s_operator_camp = false;
    s_survey_asked = true; /* the next mount must not camp from memory */
    ESP_LOGI(TAG, "survey requested (operator); lock-on re-armed");
}

bool pharos_lens_watch_report(char *buf, size_t cap, prt_redact_t redact, uint32_t salt)
{
    pw_verdict_t v;
    if (!pharos_lens_watch_snapshot(&v)) {
        return false;
    }
    prt_t w;
    prt_init(&w, buf, cap, redact, salt);
    prt_obj_begin(&w, NULL);
    prt_str(&w, "tool", "pharos");
    prt_str(&w, "lens", "wifi.watch");
    prt_u32(&w, "uptime_ms", (uint32_t)(esp_timer_get_time() / 1000));
    prt_obj_begin(&w, "verdict");
    prt_str(&w, "band", pw_band_name(v.band));
    prt_u32(&w, "score", v.score);
    prt_u32(&w, "raw_score", v.raw_score);
    prt_u32(&w, "ceiling", v.ceiling);
    prt_u32(&w, "families", v.families);
    prt_u32(&w, "notes", v.notes);
    prt_u32(&w, "forgery", v.forgery);
    prt_u32(&w, "observed", v.observed);
    prt_u32(&w, "peak_second", v.peak_second);
    prt_u32(&w, "est_per_s_x100", v.est_per_s_x100);
    prt_u32(&w, "broadcast_permil", v.broadcast_permil);
    prt_u32(&w, "distinct_victims", v.distinct_victims);
    prt_u32(&w, "distinct_sources", v.distinct_sources);
    prt_u32(&w, "max_burst", v.max_burst);
    prt_u32(&w, "channel", v.channel);
    prt_mac(&w, "dominant_source", v.src);
    prt_i32(&w, "rssi_delta", v.rssi_delta);
    prt_i32(&w, "rssi_spread", v.rssi_spread);
    prt_u32(&w, "seq_violations", v.seq_violations);
    prt_u32(&w, "seq_distinct", v.seq_distinct);
    prt_u32(&w, "rejoins", v.rejoins);
    prt_u32(&w, "rejoins_after", v.rejoins_after);
    prt_u32(&w, "dominant_reason", v.dominant_reason);
    {
        const char *why = pw_forgery_name(v.forgery);
        if (why) {
            prt_str(&w, "forgery_finding", why);
        }
    }
    prt_str(&w, "advice", pw_band_advice(v.band));
    prt_obj_end(&w);
    prt_obj_end(&w);
    return prt_finish(&w);
}

static struct pharos_bus *watch_ingest(void) { return &s_bus; }


/* Aegis: this lens speaks for the DISRUPT stage. See pharos_lens_t::stage_report
 * - the UI loop asks about once a second, so the finding survives the operator
 * moving on to another lens. */
static bool k_watch_stage(uint8_t *stage, uint8_t *score, uint8_t *ceiling)
{
    *stage = 2; /* PA_STAGE_DISRUPT */
    *score = s_verdict.score;
    *ceiling = s_verdict.ceiling;
    return true;
}

static bool k_watch_display(struct pharos_lens_display *o)
{
    if (s_radio_down) {
        pharos_lens_radio_down(o);
        return true;
    }
    pw_verdict_t v;
    if (!pharos_lens_watch_snapshot(&v)) {
        return false;
    }

    snprintf(o->big, sizeof(o->big), "%u", v.score);
    snprintf(o->band, sizeof(o->band), "%s", pw_band_name(v.band));
    /* The SHORT form. The panel has ~40 characters on that line and the full
     * sentence was being clipped at both ends on real hardware. */
    snprintf(o->advice, sizeof(o->advice), "%s", pw_band_hint(v.band));
    o->score = v.score;
    o->raw_score = v.raw_score;
    o->ceiling = v.ceiling;
    o->has_score = true;

    /* What is under attack, for the ring and the book: the claimed network,
     * its address and channel. Only while there is something to judge. */
    if (v.observed && v.band >= PW_BAND_ELEVATED &&
        (v.src[0] | v.src[1] | v.src[2] | v.src[3] | v.src[4] | v.src[5])) {
        o->has_subject = true;
        snprintf(o->subject, sizeof(o->subject), "%s", v.ssid);
        memcpy(o->subject_addr, v.src, 6);
        o->subject_channel = v.channel;
        /* WHO, AND AT WHOM - only what the frames themselves establish.
         *
         * A disconnect names its sender, and in an attack that name is the
         * victim's own router: the address is the forgery. So this never
         * prints an address as "the attacker". When a forgery test fired,
         * the sender is provably not the network it claims to be; when none
         * did, the honest answer is that it could be either. The aim is
         * read off the destinations: broadcast is everyone, one address is
         * one device. */
        const char *net = v.ssid[0] ? v.ssid : "this network";
        if (v.forgery) {
            snprintf(o->actor, sizeof(o->actor), "A sender posing as %.32s", net);
        } else {
            snprintf(o->actor, sizeof(o->actor),
                     "Not proven: the router or a forger");
        }
        if (v.broadcast_permil >= 500u) {
            snprintf(o->target, sizeof(o->target), "Everyone on %.32s", net);
        } else if (v.distinct_victims <= 1u) {
            snprintf(o->target, sizeof(o->target), "One device on %.32s", net);
        } else {
            snprintf(o->target, sizeof(o->target), "%u devices on %.32s",
                     (unsigned)v.distinct_victims, net);
        }
    }
    /* The frame clock only while there is something to judge: a lone
     * disconnect from a healthy router is not an attack coming back. */
    o->hostile_us = (v.band >= PW_BAND_ELEVATED) ? v.last_hostile_us : 0;
    /* Keep the radio while the frames keep coming: the window holds the
     * band up for fifteen seconds after the last one, so this ends by
     * itself a quarter of a minute after the attack does. */
    o->hold = (v.band >= PW_BAND_ELEVATED) && (v.families & PW_FAM_RATE);

    /* The context line: what is under pressure, and how hard we are looking.
     * "LOCKED" is not decoration - it is the operator's answer to a
     * SUSPICIOUS reading, and they need to see whether it is in effect. */
    {
        const char *posture = s_manual         ? "HELD"
                              : s_lock_ms      ? "LOCKED"
                              : pharos_radio_is_camped() ? "CAMPED"
                                                         : "HOPPING";
        if (v.ssid[0]) {
            snprintf(o->detail, sizeof(o->detail), "%.14s  %s", v.ssid, posture);
        } else {
            snprintf(o->detail, sizeof(o->detail), "CH %u  %s",
                     (unsigned)(v.channel ? v.channel : pharos_radio_channel()),
                     posture);
        }
    }

    /* The evidence, named. Four pips beat three anonymous dots because the
     * operator can act on "FORGE" and cannot act on "the third dot". */
    o->families = v.families;
    o->fam_label[0] = "RATE";
    o->fam_label[1] = "SHAPE";
    o->fam_label[2] = "FORGE";
    o->fam_label[3] = "AFTER";

    /* The specific finding, if there is one. "sequence counter went backwards"
     * is worth a line of glass in a way that "the shape looks wrong" is not. */
    {
        const char *why = pw_forgery_name(v.forgery);
        if (why) {
            snprintf(o->why, sizeof(o->why), "%s", why);
        }
    }

    /* The activity ribbon, normalised against its own peak. The engine keeps
     * these seconds anyway to do its arithmetic; this only shows them. A
     * steady trickle and one violent burst have the same ten-second mean and
     * are not the same event. */
    {
        uint16_t hist[PW_WINDOW_SLOTS];
        pw_history(&s_engine, (uint64_t)esp_timer_get_time(), hist);
        uint16_t peak = 0;
        for (unsigned i = 0; i < PW_WINDOW_SLOTS; i++) {
            if (hist[i] > peak) peak = hist[i];
        }
        const unsigned n = (PW_WINDOW_SLOTS < PHAROS_DISP_HISTORY)
                               ? PW_WINDOW_SLOTS : PHAROS_DISP_HISTORY;
        for (unsigned i = 0; i < n; i++) {
            o->history[i] = peak ? (uint8_t)(((uint32_t)hist[i] * 255u) / peak) : 0u;
        }
        o->has_history = true;
    }
    return true;
}

/* Watch's detail page is the CASE FILE: every number the verdict was built
 * from, in the order an operator would want to argue with it.
 *
 * The live face says 85/96 FLOOD LIKELY and lights four pips. This says what
 * each pip is worth, what the rate and burst actually were, who the frames
 * claim to be from, and how far off that claim is. A score you cannot
 * interrogate is a number to be believed; this is the evidence behind it. */
static bool k_watch_row(unsigned index, struct pharos_lens_row *out)
{
    pw_verdict_t v;
    if (!pharos_lens_watch_snapshot(&v)) {
        return false;
    }
    char buf[32];
    switch (index) {
    case 0:
        snprintf(out->left, sizeof(out->left), "rate");
        snprintf(out->right, sizeof(out->right), "%u/34", v.c_rate);
        out->tone = (v.families & PW_FAM_RATE) ? PHAROS_TONE_WARN : PHAROS_TONE_DIM;
        return true;
    case 1:
        snprintf(out->left, sizeof(out->left), "targeting shape");
        snprintf(out->right, sizeof(out->right), "%u/22", v.c_shape);
        out->tone = (v.families & PW_FAM_SHAPE) ? PHAROS_TONE_WARN : PHAROS_TONE_DIM;
        return true;
    case 2:
        snprintf(out->left, sizeof(out->left), "forgery");
        snprintf(out->right, sizeof(out->right), "%u/30", v.c_forgery);
        out->tone = (v.families & PW_FAM_FORGERY) ? PHAROS_TONE_BAD : PHAROS_TONE_DIM;
        return true;
    case 3:
        snprintf(out->left, sizeof(out->left), "aftermath");
        snprintf(out->right, sizeof(out->right), "%u/18", v.c_aftermath);
        out->tone = (v.families & PW_FAM_AFTERMATH) ? PHAROS_TONE_BAD : PHAROS_TONE_DIM;
        return true;
    case 4:
        snprintf(out->left, sizeof(out->left), "seen in window");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.observed);
        out->tone = PHAROS_TONE_NEUTRAL;
        return true;
    case 5:
        snprintf(out->left, sizeof(out->left), "busiest second");
        snprintf(out->right, sizeof(out->right), "%u/s", (unsigned)v.peak_second);
        out->tone = v.peak_second >= 20 ? PHAROS_TONE_BAD : PHAROS_TONE_NEUTRAL;
        return true;
    case 6:
        snprintf(out->left, sizeof(out->left), "longest burst");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.max_burst);
        out->tone = v.max_burst >= 8 ? PHAROS_TONE_WARN : PHAROS_TONE_NEUTRAL;
        return true;
    case 7:
        snprintf(out->left, sizeof(out->left), "aimed at everyone");
        snprintf(out->right, sizeof(out->right), "%u%%",
                 (unsigned)(v.broadcast_permil / 10));
        out->tone = v.broadcast_permil >= 500 ? PHAROS_TONE_WARN : PHAROS_TONE_NEUTRAL;
        return true;
    case 8:
        snprintf(out->left, sizeof(out->left), "distinct victims");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.distinct_victims);
        out->tone = PHAROS_TONE_NEUTRAL;
        return true;
    case 9:
        snprintf(buf, sizeof(buf), "%02x:%02x:%02x:%02x:%02x:%02x",
                 v.src[0], v.src[1], v.src[2], v.src[3], v.src[4], v.src[5]);
        snprintf(out->left, sizeof(out->left), "claims to be");
        snprintf(out->right, sizeof(out->right), "%.11s", buf + 6);
        out->tone = PHAROS_TONE_NEUTRAL;
        return true;
    case 10:
        /* The level split, against the beacon's OWN spread - the number that
         * makes it evidence rather than a coincidence. */
        snprintf(out->left, sizeof(out->left), "level vs its beacon");
        snprintf(out->right, sizeof(out->right), "%ddB/%d", (int)v.rssi_delta,
                 (int)v.rssi_spread);
        out->tone = (v.forgery & PW_FORGE_RSSI_SPLIT) ? PHAROS_TONE_BAD
                                                      : PHAROS_TONE_NEUTRAL;
        return true;
    case 11:
        snprintf(out->left, sizeof(out->left), "counter violations");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.seq_violations);
        out->tone = v.seq_violations ? PHAROS_TONE_BAD : PHAROS_TONE_GOOD;
        return true;
    case 12:
        snprintf(out->left, sizeof(out->left), "clients came back");
        snprintf(out->right, sizeof(out->right), "%u/%u",
                 (unsigned)v.rejoins_after, (unsigned)v.rejoins);
        out->tone = v.rejoins_after ? PHAROS_TONE_BAD : PHAROS_TONE_NEUTRAL;
        return true;
    case 13:
        snprintf(out->left, sizeof(out->left), "reason code");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.dominant_reason);
        out->tone = PHAROS_TONE_DIM;
        return true;
    case 14:
        snprintf(out->left, sizeof(out->left), "earned / allowed");
        snprintf(out->right, sizeof(out->right), "%u/%u", v.raw_score, v.ceiling);
        out->tone = (v.raw_score > v.score) ? PHAROS_TONE_WARN : PHAROS_TONE_DIM;
        return true;

    /* ---- who, and what were they running ---- */
    case 15: {
        const pat_verdict_t a = s_attrib_verdict;
        snprintf(out->left, sizeof(out->left), "tool");
        snprintf(out->right, sizeof(out->right), "%s",
                 a.tool == PAT_TOOL_UNKNOWN ? "-" : pat_tool_name(a.tool));
        out->tone = (a.tool == PAT_TOOL_UNKNOWN) ? PHAROS_TONE_DIM
                                                 : PHAROS_TONE_BAD;
        return true;
    }

    case 16: {
        const pat_verdict_t a = s_attrib_verdict;
        snprintf(out->left, sizeof(out->left), "same radio as");
        if (a.have_lead) {
            snprintf(out->right, sizeof(out->right), "%02x:%02x:%02x",
                     a.lead_mac[3], a.lead_mac[4], a.lead_mac[5]);
            out->tone = PHAROS_TONE_BAD;
        } else if (a.ambiguous) {
            /* Said plainly rather than left blank: "too many" is a finding
             * about the room, and it tells the operator that moving would
             * make the question answerable. */
            snprintf(out->right, sizeof(out->right), "%u alike", a.candidates);
            out->tone = PHAROS_TONE_WARN;
        } else if (a.forged_n_seen) {
            /* WHY there is no lead, rather than a blank.
             *
             * A dash reads as "not implemented". The real answer is usually
             * that the attacking radio transmits NOTHING except the attack -
             * a card in monitor mode injecting frames never sends anything
             * under its own address, so there is no profile to match it
             * against. That is a fact about the attacker's setup and worth
             * saying. */
            snprintf(out->right, sizeof(out->right), "not heard");
            out->tone = PHAROS_TONE_DIM;
        } else {
            snprintf(out->right, sizeof(out->right), "-");
            out->tone = PHAROS_TONE_DIM;
        }
        return true;
    }

    case 17: {
        const pat_verdict_t a = s_attrib_verdict;
        snprintf(out->left, sizeof(out->left), "how sure of that");
        if (a.have_lead) {
            snprintf(out->right, sizeof(out->right), "%u%%", a.confidence);
        } else {
            snprintf(out->right, sizeof(out->right), "-");
        }
        out->tone = PHAROS_TONE_DIM;
        return true;
    }

    case 18: {
        const pat_verdict_t a = s_attrib_verdict;
        snprintf(out->left, sizeof(out->left), "attacker level");
        if (a.forged_n_seen) {
            snprintf(out->right, sizeof(out->right), "%ddBm", a.forged_rssi);
            out->tone = PHAROS_TONE_WARN;
        } else {
            snprintf(out->right, sizeof(out->right), "-");
            out->tone = PHAROS_TONE_DIM;
        }
        return true;
    }

    case 19: {
        /* The raw tell, so the operator can check the reasoning rather than
         * take "templated" on trust. */
        const pat_verdict_t a = s_attrib_verdict;
        snprintf(out->left, sizeof(out->left), "duration field");
        if (a.forged_n_seen) {
            snprintf(out->right, sizeof(out->right), "%s0x%04x",
                     a.duration_constant ? "=" : "~", a.first_duration);
            out->tone = a.duration_constant ? PHAROS_TONE_BAD : PHAROS_TONE_DIM;
        } else {
            snprintf(out->right, sizeof(out->right), "-");
            out->tone = PHAROS_TONE_DIM;
        }
        return true;
    }
    default:
        return false;
    }
}

static const pharos_lens_t k_watch = {
    .id = "wifi.watch",
    .purpose = "deauth attacks",
    .name = "Watch",
    .summary = "Listens for deauthentication floods and grades them honestly",
    .glyph = "shield",
    .kind = PHAROS_LENS_OBSERVE,
    .caps = PHAROS_CAP_WIFI_RX | PHAROS_CAP_WIFI_CHAN | PHAROS_CAP_STORAGE_W,
    .budget_ma = 135,
    .on_mount = watch_mount,
    .on_start = watch_start,
    .on_stop = watch_stop,
    .on_tick = watch_tick,
    .on_event = watch_event,
    /* Every management frame, whoever holds the radio. */
    .wants = PHAROS_WANT_MGMT_ALL,
    .on_arm = watch_arm,
    .on_judge = watch_judge,
    .ingest = watch_ingest,
    .stage_report = k_watch_stage,
    .display = k_watch_display,
    .on_select = watch_select,
    .action = watch_action,
    .row = k_watch_row,
    .row_head_left = "EVIDENCE",
    .row_head_right = "VALUE",
};

PHAROS_LENS_REGISTER(&k_watch);

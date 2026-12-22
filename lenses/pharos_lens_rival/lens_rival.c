/* Pharos lens: Rival - the other operator's hardware, announcing itself
 *
 * Plumbing only. Every judgement is in pharos_rival.c, which is pure C and
 * host-tested - including, and mostly, the list of ordinary product names it
 * must REFUSE to flag. This lens points at people in a room, so a false
 * positive here is an accusation rather than a nuisance.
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
#include "pharos_pulse.h"
#include "pharos_lens.h"
#include "pharos_radio.h"
#include "pharos_rival.h"
#include "pharos_survey_hook.h"

static const char *TAG = "lens.rival";

#define RIVAL_RING 512

EXT_RAM_BSS_ATTR static pharos_event_t s_slots[RIVAL_RING];
static pharos_bus_t s_bus;
/* ONE PRODUCER PER RING. The Wi-Fi callback and the NimBLE host task
 * are different tasks on different cores, and pharos_bus_push is
 * single-producer by implementation - sharing one ring between them
 * tears events across a union. See pharos_lens_t.ingest_aux. */
EXT_RAM_BSS_ATTR static pharos_event_t s_ble_slots[RIVAL_RING];
static pharos_bus_t s_ble_bus;
EXT_RAM_BSS_ATTR static prv_state_t s_engine;
static prv_verdict_t s_verdict;
static SemaphoreHandle_t s_lock;
static prv_band_t s_last_band;

/* ---- the raw roster --------------------------------------------------
 *
 * Every BLE advertiser seen, named or not, kept separately from the engine's
 * table of RECOGNISED hardware.
 *
 * The engine deliberately admits only devices it can classify - refusing to
 * track every passing phone is the point of it. But that makes one question
 * impossible to answer from the outside: "is my Flipper not detected because
 * the classifier is wrong, or because the device is not transmitting at all?"
 * Those need completely different fixes and the screen could not tell them
 * apart. This roster answers it. */
#define RIVAL_RAW_MAX 40
typedef struct {
    uint8_t addr[6];
    char name[PR_NAME_MAX + 1];
    int8_t rssi;
    uint16_t hits;
    uint8_t adv[31];   /* the payload itself, for eyes-on diagnosis */
    uint8_t adv_len;
    bool in_use;
} raw_adv_t;
EXT_RAM_BSS_ATTR static raw_adv_t s_raw[RIVAL_RAW_MAX];
static unsigned s_raw_n;
static uint32_t s_raw_total;

static void raw_note(const uint8_t addr[6], const char *name, int8_t rssi,
                     const uint8_t *adv, uint8_t adv_len)
{
    s_raw_total++;
    for (unsigned i = 0; i < s_raw_n; i++) {
        if (memcmp(s_raw[i].addr, addr, 6) == 0) {
            s_raw[i].hits++;
            if (rssi > s_raw[i].rssi) {
                s_raw[i].rssi = rssi;
            }
            if (s_raw[i].name[0] == '\0' && name && name[0]) {
                snprintf(s_raw[i].name, sizeof(s_raw[i].name), "%s", name);
            }
            if (s_raw[i].adv_len == 0 && adv && adv_len) {
                const uint8_t n = adv_len > 31u ? 31u : adv_len;
                memcpy(s_raw[i].adv, adv, n);
                s_raw[i].adv_len = n;
            }
            return;
        }
    }
    if (s_raw_n >= RIVAL_RAW_MAX) {
        return;
    }
    raw_adv_t *r = &s_raw[s_raw_n++];
    memset(r, 0, sizeof(*r));
    memcpy(r->addr, addr, 6);
    r->rssi = rssi;
    r->hits = 1;
    r->in_use = true;
    if (name && name[0]) {
        snprintf(r->name, sizeof(r->name), "%s", name);
    }
    if (adv && adv_len) {
        const uint8_t n = adv_len > 31u ? 31u : adv_len;
        memcpy(r->adv, adv, n);
        r->adv_len = n;
    }
}

unsigned pharos_lens_rival_raw(unsigned index, uint8_t addr[6], char *name,
                               size_t cap, int8_t *rssi, uint16_t *hits,
                               uint8_t *adv, uint8_t *adv_len)
{
    if (index >= s_raw_n) {
        return 0;
    }
    if (addr) memcpy(addr, s_raw[index].addr, 6);
    if (name && cap) snprintf(name, cap, "%s", s_raw[index].name);
    if (rssi) *rssi = s_raw[index].rssi;
    if (hits) *hits = s_raw[index].hits;
    if (adv && adv_len) {
        memcpy(adv, s_raw[index].adv, s_raw[index].adv_len);
        *adv_len = s_raw[index].adv_len;
    }
    return s_raw_n;
}

uint32_t pharos_lens_rival_raw_total(void) { return s_raw_total; }

/* ---- LISTENING ALL THE TIME --------------------------------------------
 *
 * Rival was reset every time it was given the radio and heard Bluetooth
 * only for those five seconds a lap. A Flipper switched on for half a
 * minute between its turns was never seen; a pairing-spam burst shorter
 * than a lap was heard only if it happened to land on Rival's turn.
 *
 * It now overhears every advertisement the background observer hears and
 * every beacon the Wi-Fi receiver hears, whichever detector holds the
 * radio, and is judged in the background:
 *   - the engine is primed ONCE and never wiped by a mount (it ages its
 *     own devices out - PRV_STALE_US - so it does not need wiping);
 *   - the listen clock advances all the time, because the receivers are
 *     on all the time now (see rival_evaluate);
 *   - on_event takes the lock for real (one tick): it runs while the UI
 *     may be reading the table under another lens.
 * Filing what it finds in the survey happens in display(), which the ring
 * calls on the UI task for a listening lens - so nothing here touches the
 * survey from the analytics task. */
static uint16_t rival_overhears(void); /* with the turn edges, below */

/* "Lately", for which channels the Wi-Fi receiver has been to. The ledger
 * answers in two-second rows, so asking for two seconds covers two to four
 * - and that has to stay under PRV_STALE_MIN_US, or a channel the receiver
 * has just left for good is still credited enough silence to expire the
 * tool that is on it. */
#define RIVAL_WIFI_RECENT_MS 2000u
_Static_assert((uint64_t)(RIVAL_WIFI_RECENT_MS + PAIR_SLOT_MS) * 1000ull < PRV_STALE_MIN_US,
               "the visited-channels window must be shorter than the shortest expiry");

static bool rival_arm(void)
{
    static bool s_primed;
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
    }
    if (!s_primed && s_lock) {
        prv_reset(&s_engine);
        memset(&s_verdict, 0, sizeof(s_verdict));
        memset(s_raw, 0, sizeof(s_raw));
        s_raw_n = 0;
        s_raw_total = 0;
        s_last_band = PRV_BAND_QUIET;
        /* From its first advertisement this engine is one that is given
         * turns: until the first, everything it hears is overheard. */
        prv_turn_end(&s_engine, (uint64_t)esp_timer_get_time(), rival_overhears());
        /* And it has never heard this room. Everybody in it is a new
         * address in the first second, which is what a flood is made of. */
        prv_new_room(&s_engine, (uint64_t)esp_timer_get_time());
        s_primed = true;
    }
    return s_lock != NULL;
}

/* ---- THE TURN IS THE JUDGE ----------------------------------------------
 *
 * What Rival overhears comes through a tenth of the air, and the engine
 * treats it accordingly: it can ask for a turn and it can keep a finding a
 * turn has made, and it can never alarm by itself (pharos_rival.h,
 * PRV_NOTE_LEAD). For that the engine has to be told when a turn begins and
 * ends, and how much it hears in between.
 *
 * start() and stop() run on the UI task and the engine belongs to whoever
 * holds s_lock, so they only COUNT the edges; the next judgement, which has
 * the lock, applies them - within a tick of a start, a quarter of a second
 * of a stop. */
static volatile uint32_t s_turn_begins, s_turn_ends;
static volatile uint64_t s_turn_begin_us, s_turn_end_us;

/* How much Bluetooth this lens is overhearing right now, in thousandths of
 * its own scan (30 ms in every 60: half the time).
 *
 * WHATEVER SCAN IS ACTUALLY RUNNING, not "the background observer's duty".
 * The observer's default 10 in 100 is a fifth - but while Roster or Vigil
 * holds the radio the observer steps aside, their own 30-in-60 scan is what
 * is handed on, and for those five seconds this lens hears everything. Told
 * "a fifth" then, the engine stretched five seconds of an ordinary room over
 * one second of its windows: one pair of earbuds read as an address
 * hammering, a lead, and a hand-over spent finding out it was nothing -
 * once a lap, for as long as the earbuds were in the room.
 *
 * With nothing scanning at all nothing is overheard, and the engine's
 * windows simply age on the wall clock, as they always did. */
static uint16_t rival_overhears(void)
{
    uint16_t w = 0, i = 0;
    pharos_radio_ble_scan_now(&w, &i);
    if (!w || !i) {
        return (uint16_t)PRV_HEAR_FULL;
    }
    const uint32_t permil = ((uint32_t)w * 2000u) / i;
    return (uint16_t)(permil > PRV_HEAR_FULL ? PRV_HEAR_FULL
                      : permil < PRV_HEAR_MIN ? PRV_HEAR_MIN : permil);
}

/* Caller holds s_lock. */
static void rival_turn_edges(bool active)
{
    static uint32_t s_begun, s_ended;
    const uint32_t b = s_turn_begins, e = s_turn_ends;
    const bool begin = (b != s_begun), end = (e != s_ended);
    s_begun = b;
    s_ended = e;
    if (end && (!begin || active)) {
        prv_turn_end(&s_engine, s_turn_end_us, rival_overhears());
    }
    if (begin) {
        prv_turn_begin(&s_engine, s_turn_begin_us);
    }
    if (end && begin && !active) {
        /* A whole turn came and went between two judgements. */
        prv_turn_end(&s_engine, s_turn_end_us, rival_overhears());
    }
}

static bool rival_mount(void)
{
    return rival_arm() && pharos_bus_init(&s_bus, s_slots, RIVAL_RING) &&
           pharos_bus_init(&s_ble_bus, s_ble_slots, RIVAL_RING);
}

static bool rival_start(void)
{
    /* Wi-Fi first: some of this hardware announces itself as an access point
     * rather than over Bluetooth, and the beacon stream is where those names
     * live. */
    pharos_scan_plan_t plan = pharos_scan_plan_survey();
    plan.want_mgmt = true;
    if (!pharos_radio_rx_start(&plan, &s_bus)) {
        return false;
    }
    if (!pharos_radio_ble_scan_start(&s_ble_bus)) {
        /* Half of this lens is the Bluetooth half. Say so and stop, rather
         * than running a crippled scan that looks the same on the glass. */
        ESP_LOGE(TAG, "BLE observer would not start - Rival is half blind");
        pharos_radio_rx_stop();
        return false;
    }
    s_turn_begin_us = (uint64_t)esp_timer_get_time();
    s_turn_begins++;
    return true;
}

static void rival_stop(void)
{
    pharos_radio_ble_scan_stop();
    pharos_radio_rx_stop();
    s_turn_end_us = (uint64_t)esp_timer_get_time();
    s_turn_ends++;
}

/* Analytics core. */
/* The shared activity ribbon: one call per event in, one call per repaint
 * out. Before this, every lens but Watch drew an empty timeline. */
static pharos_pulse_t s_pulse;
static void rival_observe(const pharos_event_t *ev);

static void rival_event(const pharos_event_t *ev)
{
    if (!ev) {
        return;
    }

    pharos_pulse_note(&s_pulse, ev->t_us);
    if (ev->type != PHAROS_EV_BLE_ADV && ev->type != PHAROS_EV_DOT11) {
        return;
    }
    if (!s_lock || xSemaphoreTake(s_lock, 1) != pdTRUE) {
        return;
    }
    rival_observe(ev);
    xSemaphoreGive(s_lock);
}

/* Caller holds s_lock. */
static void rival_observe(const pharos_event_t *ev)
{
    if (ev->type == PHAROS_EV_BLE_ADV) {
        /* Pull the local name out of the advertisement, if it carries one.
         * AD structures are [len][type][payload]; 0x08 is a shortened local
         * name and 0x09 a complete one. */
        char name[PR_NAME_MAX + 1];
        name[0] = '\0';
        const uint8_t *d = ev->u.ble.data;
        const uint8_t dlen = pharos_ev_ble_len(&ev->u.ble);
        uint8_t i = 0;
        while (i + 1u < dlen) {
            const uint8_t l = d[i];
            if (l == 0 || (uint16_t)i + 1u + l > (uint16_t)dlen) {
                break; /* malformed or truncated - stop rather than over-read */
            }
            const uint8_t type = d[i + 1];
            if (type == 0x08 || type == 0x09) {
                uint8_t n = (uint8_t)(l - 1);
                if (n > PR_NAME_MAX) {
                    n = PR_NAME_MAX;
                }
                /* A BLE local name is chosen entirely by the advertiser and
                 * this one is printed to the serial console. Raw, an ESC byte
                 * in it starts an ANSI sequence on the operator's terminal.
                 * See pharos_copy_printable(). */
                (void)pharos_copy_printable(name, (unsigned)sizeof name,
                                            &d[i + 2], n);
                break;
            }
            i = (uint8_t)(i + 1u + l);
        }
        raw_note(ev->u.ble.addr, name, ev->u.ble.rssi,
                 ev->u.ble.data, dlen);
        /* The RAW payload goes to the engine, not just the name. A passive
         * listener never sees the scan response, so the advertisement is the
         * only place a signature can be - and it is where the Flipper's is. */
        /* ...and whether the address is a PUBLIC one (type 0), the only
         * kind whose maker prefix means anything. */
        prv_observe_ble_adv_from(&s_engine, ev->u.ble.addr,
                                 ev->u.ble.addr_type == 0u,
                                 name[0] ? name : NULL, ev->u.ble.data, dlen,
                                 ev->u.ble.rssi, ev->t_us);
        return;
    }
    if (ev->type != PHAROS_EV_DOT11) {
        return;
    }
    const pharos_ev_dot11_t *f = &ev->u.dot11;
    if (f->type != PHAROS_FT_MGMT || f->subtype != PHAROS_ST_BEACON) {
        return;
    }
    /* NOT gated on ssid_len. A Pwnagotchi advertisement is a beacon with no
     * SSID at all - dropping nameless beacons here is precisely how the first
     * version of this lens managed to be blind to the device it claimed to
     * find. The whisper flag comes from the radio, which spots the 222/224-226
     * elements in the hot path and lifts the unit's name out of the payload. */
    const bool whisper = (f->flags & PHAROS_DOT11_F_WHISPER) != 0;
    if (!whisper && f->ssid_len == 0) {
        return;
    }
    /* OPEN, from the beacon's own RSN element.
     *
     * This is the bit that separates an evil portal from a smart plug: both
     * are Espressif radios running an access point, and only the portal needs
     * to be joinable without a key. The radio already parses RSN in the hot
     * path, so it costs nothing to pass. No RSN element at all means no
     * encryption advertised - which is what open looks like on the air. */
    const bool open_network = (f->rsn_flags & PHAROS_RSN_F_PRESENT) == 0;
    /* The channel the network says it is on, where the beacon says: a strong
     * one is heard a channel or two either side as well. */
    prv_observe_beacon_on(&s_engine, f->a2, f->ssid, f->ssid_len, whisper,
                          open_network, f->ap_channel ? f->ap_channel : f->channel,
                          f->rssi, ev->t_us);
}

/* One judgement, shared by the turn (active) and the background. Caller
 * holds s_lock.
 *
 * THE LISTEN CLOCK. Staleness is measured on time spent actually listening,
 * not on wall time - feeding wall time is what once made a Flipper on the
 * desk vanish during somebody else's turn on the ring, because nothing was
 * listening for it then. Something is listening for it all the time now
 * (the background observer for Bluetooth, the fan-out for beacons), so the
 * clock advances on every judgement, in the background as on its turn. If
 * the observer is ever off, the clock stops with it. */
static void rival_evaluate(uint64_t now, uint32_t dt_ms, bool active)
{
    rival_turn_edges(active);
    if (!active) {
        /* Costs nothing when unchanged; follows `listen duty` and the
         * observer going off and on. */
        prv_hearing(&s_engine, rival_overhears(), now);
    }
    if (active || pharos_radio_ble_background_on()) {
        prv_listen(&s_engine, (uint64_t)dt_ms * 1000ull);
    }
    /* ...and the Wi-Fi tools on the Wi-Fi receiver's clock, channel by
     * channel: one that beacons on a channel nobody has been to lately has
     * not gone quiet, it has not been listened to. See prv_listen_wifi(). */
    prv_listen_wifi(&s_engine, pharos_radio_air_visited(RIVAL_WIFI_RECENT_MS),
                    (uint64_t)dt_ms * 1000ull);
    prv_verdict_t v;
    prv_evaluate(&s_engine, now, &v);
    /* What is overheard asks; the turn judges; see rival_turn_edges. */
    const bool was_lead = (s_verdict.notes & PRV_NOTE_LEAD) != 0;
    prv_settle(&s_engine, &s_verdict, now, &v);
    if ((v.notes & PRV_NOTE_LEAD) && !was_lead) {
        ESP_LOGI(TAG, "overheard: models=%u advs=%u addrs=%u busiest=%u new=%u/s "
                      "one-level=%u - a lead, %s",
                 (unsigned)v.pair_models, (unsigned)v.pair_advs, (unsigned)v.pair_addrs,
                 (unsigned)v.pair_worst_addr, (unsigned)v.peak_new_per_s,
                 (unsigned)v.cohere_addrs,
                 v.ask_turn ? "asking for a turn" : "waiting before asking again");
    }
    if (v.band != s_last_band) {
        ESP_LOGI(TAG, "%s score=%u devices=%u flipper=%u wifi=%u new=%u/s \"%s\" %s",
                 prv_band_name(v.band), v.score, v.n_devices, v.n_flipper,
                 v.n_wifi_tools, (unsigned)v.peak_new_per_s,
                 v.worst_name[0] ? v.worst_name : "-",
                 active ? "on its turn"
                        : (v.notes & PRV_NOTE_SUSTAINED) ? "kept by what is overheard"
                                                         : "overheard");
        /* WHY, WHEN A FINDING IS LET GO. "CAPABLE ... overheard" after "IN
         * USE" says that it ended and nothing about what ended it; these are
         * the numbers the decision was made on, and how much of the air the
         * engine believed it was hearing when it made it. */
        if (s_last_band == PRV_BAND_ACTIVE && v.band != PRV_BAND_ACTIVE) {
            ESP_LOGI(TAG, "let go: models=%u advs=%u addrs=%u busiest=%u new=%u/s "
                          "one-level=%u hearing=%u/1000 %s",
                     (unsigned)v.pair_models, (unsigned)v.pair_advs,
                     (unsigned)v.pair_addrs, (unsigned)v.pair_worst_addr,
                     (unsigned)v.peak_new_per_s, (unsigned)v.cohere_addrs,
                     (unsigned)v.hear_permil, active ? "on its turn" : "overhearing");
        }
        s_last_band = v.band;
    }
    s_verdict = v;
}

static void rival_tick(uint32_t dt_ms)
{
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) {
        return;
    }
    rival_evaluate((uint64_t)esp_timer_get_time(), dt_ms, true);
    xSemaphoreGive(s_lock);
}

/* Judged while NOT holding the radio: on the analytics task, a few times a
 * second, with the wall time that really passed since the last judgement. */
static void rival_judge(uint64_t now_us)
{
    static uint64_t s_judged_us;
    if (!s_lock || xSemaphoreTake(s_lock, 1) != pdTRUE) {
        return;
    }
    uint32_t dt = 250u;
    if (s_judged_us && now_us > s_judged_us) {
        const uint64_t d = (now_us - s_judged_us) / 1000ull;
        dt = (d > 1000ull) ? 1000u : (uint32_t)d;
    }
    s_judged_us = now_us;
    rival_evaluate(now_us, dt, false);
    xSemaphoreGive(s_lock);
}

bool pharos_lens_rival_snapshot(prv_verdict_t *out)
{
    if (!out || !s_lock || xSemaphoreTake(s_lock, pdMS_TO_TICKS(5)) != pdTRUE) {
        return false;
    }
    *out = s_verdict;
    xSemaphoreGive(s_lock);
    return true;
}

static struct pharos_bus *rival_ingest(void) { return &s_bus; }
static struct pharos_bus *rival_ingest_ble(void) { return &s_ble_bus; }

static bool k_rival_display(struct pharos_lens_display *o)
{
    prv_verdict_t v;
    if (!pharos_lens_rival_snapshot(&v)) {
        return false;
    }
    snprintf(o->big, sizeof(o->big), "%u", v.n_devices);
    (void)v.n_pwnagotchi;
    snprintf(o->band, sizeof(o->band), "%s", prv_band_name(v.band));
    if (v.worst_kind != PRV_KIND_NONE && v.worst_age_s >= 2u) {
        /* GOING QUIET IS THE INTERESTING STATE. It is what switching
         * something off looks like from out here, and the face used to show
         * a signal level right up until the row vanished - so the seconds
         * between "it is here" and "it is gone" said nothing at all. Counting
         * them out loud turns a wait into a reading. */
        snprintf(o->detail, sizeof(o->detail), "%.16s quiet %us",
                 prv_kind_name(v.worst_kind), (unsigned)v.worst_age_s);
    } else if (v.worst_kind != PRV_KIND_NONE) {
        snprintf(o->detail, sizeof(o->detail), "%.20s %ddBm",
                 prv_kind_name(v.worst_kind), (int)v.worst_rssi);
    } else {
        snprintf(o->detail, sizeof(o->detail), "listening");
    }
    /* The short form: the long one does not fit the glass. */
    switch (v.band) {
    case PRV_BAND_QUIET:
        snprintf(o->advice, sizeof(o->advice), "Nothing announced itself.");
        break;
    case PRV_BAND_NOTED:
        snprintf(o->advice, sizeof(o->advice), "Owning a tool is not an offence.");
        break;
    case PRV_BAND_CAPABLE:
        snprintf(o->advice, sizeof(o->advice), "Capable, but not being used.");
        break;
    default:
        snprintf(o->advice, sizeof(o->advice), "Something is being run.");
        break;
    }
    if (v.notes & PRV_NOTE_PAIR_SPAM) {
        /* The specific finding beats the generic one: "12 fake accessories"
         * tells an operator what is happening to the phones around them.
         *
         * Which SHAPE of spam matters too. A tool cycling payloads and a tool
         * hammering one from a new address every time look identical on a
         * score and are different things to describe to somebody. */
        /* The forged ones only: the room's own earbuds are models too. */
        if (v.pair_fakes >= PRV_SPAM_MODELS) {
            snprintf(o->why, sizeof(o->why), "%u fake accessories broadcasting",
                     (unsigned)v.pair_fakes);
        } else {
            snprintf(o->why, sizeof(o->why), "one popup, %u faked senders",
                     (unsigned)v.pair_addrs);
        }
    } else if (v.notes & PRV_NOTE_SPAM) {
        snprintf(o->why, sizeof(o->why), "advertisement flood %u/s",
                 (unsigned)v.peak_new_per_s);
    } else if (v.notes & PRV_NOTE_LEAD) {
        /* Not a finding: something overheard that a turn has yet to judge.
         * Said, so a closer listen out of turn is not a mystery. */
        snprintf(o->why, sizeof(o->why), "overheard something, checking");
    } else if (v.worst_kind != PRV_KIND_NONE) {
        /* What the most capable thing in the room can actually DO. This used
         * to be a second row per device in the list, where it was miscounted
         * as another device; under the score it reads as what it is. */
        snprintf(o->why, sizeof(o->why), "%.47s", prv_kind_note(v.worst_kind));
    }
    o->families = v.families;
    /* FOUR FAMILIES, FOUR CHIPS.
     *
     * The fourth was left NULL when the coherence family was added, so the
     * new detection - the only one that sees a payload-less flood - lit
     * nothing on the glass. A finding the face cannot show is a finding the
     * operator does not have.
     *
     * Six characters is what a chip holds at this diameter (ps_chip_w over
     * four), so the labels are short by necessity; they are chosen to say
     * what the family MEANS rather than to abbreviate its internal name.
     * "FLOOD" is what one radio wearing many addresses actually is. */
    o->fam_label[0] = "SEEN";
    o->fam_label[1] = "ABLE";
    o->fam_label[2] = "IN USE";
    o->fam_label[3] = "FLOOD";
    o->score = v.score;
    o->raw_score = v.raw_score;
    o->ceiling = 100;
    o->has_score = true;

    /* PRESENCE IS NOT AN ATTACK.
     *
     * The engine already caps a bare sighting at PRV_CAP_PRESENCE_ONLY,
     * because owning a Flipper is not an offence - but 55 read off the score
     * still lands the home ring on "something is up" for somebody sitting
     * near a colleague's toolkit. A ring that says that all day teaches its
     * operator to ignore it, which costs exactly the moment the tool is
     * actually used.
     *
     * So presence is "worth knowing" and no more. The step up requires the
     * engine to have seen the hardware BEING USED - the band it reserves for
     * address rotation, pairing spam and the rest. */
    o->has_alert = true;
    o->alert = (v.band >= PRV_BAND_ACTIVE)  ? 2u
             : (v.band >= PRV_BAND_CAPABLE) ? 1u
                                            : 0u;
    /* WHEN IT WAS LAST HEARD, so that the ring can end it. Without this the
     * first spam attack stood until somebody cleared it, and a second one
     * was the same finding, already told. */
    if (v.band >= PRV_BAND_ACTIVE) {
        o->hostile_us = v.active_us;
    }
    /* A lead asks the ring for the radio (within its hand-over budget), so
     * this lens's own scan can judge it. Never set on its own turn: only an
     * alarm keeps the radio, and that is the ring's rule, not this one. */
    o->hold = v.ask_turn;

    /* FEED THE SESSION SURVEY.
     *
     * The one thing a live reading genuinely cannot tell you: that a Flipper
     * was in the room twenty minutes ago and has since left. Rival is honest
     * about the present tense and drops hardware once it goes quiet - which is
     * right for a live dot and useless for "what happened while I was here".
     *
     * So every kind currently on the list is pushed as present, and the survey
     * keeps the ones that stop appearing, in the past tense. */
    {
    /* ONCE A SECOND, NOT TEN TIMES.
     *
     * display() is called at the repaint rate, and walking the whole table to
     * push facts the survey has already deduplicated is work with no output.
     * The survey only needs to have heard each thing once; a second is far
     * inside the rotation's own dwell, so nothing is missed. */
    static uint64_t s_fed_us;
    const uint64_t feed_now = (uint64_t)esp_timer_get_time();
    if (feed_now - s_fed_us >= 1000000ull) {
        s_fed_us = feed_now;
        const uint64_t now = (uint64_t)esp_timer_get_time();
        prv_device_t d;
        for (unsigned i = 0; i < PR_MAX_SIGHTINGS; i++) {
            if (!prv_device_at_now(&s_engine, i, now, &d)) {
                break;
            }
            pharos_survey_tool((uint8_t)d.kind, true);
        }
    }
    }
    o->has_history = pharos_pulse_fill(&s_pulse, (uint64_t)esp_timer_get_time(), o->history);
    return true;
}

/* How many rows precede the per-device list. */
#define RIVAL_FIXED_ROWS 10u

static bool k_rival_row(unsigned index, struct pharos_lens_row *out)
{
    prv_verdict_t v;
    if (!pharos_lens_rival_snapshot(&v)) {
        return false;
    }
    /* Three rows of context first - including, permanently, the two things
     * this receiver is structurally deaf to. A quiet Rival screen must never
     * be read as "there is nothing here". */
    switch (index) {
    case 0:
        snprintf(out->left, sizeof(out->left), "new addresses/sec");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.peak_new_per_s);
        out->tone = (v.notes & PRV_NOTE_SPAM) ? PHAROS_TONE_BAD : PHAROS_TONE_DIM;
        return true;
    case 4:
        /* Diversity, not volume - the number that separates a spammer from a
         * room full of real headphones. */
        snprintf(out->left, sizeof(out->left), "popup models / advs");
        snprintf(out->right, sizeof(out->right), "%u/%u",
                 (unsigned)v.pair_models, (unsigned)v.pair_advs);
        out->tone = (v.notes & PRV_NOTE_PAIR_SPAM) ? PHAROS_TONE_BAD
                                                   : PHAROS_TONE_DIM;
        return true;
    case 6:
        /* The other half of the spam test, and the half that catches a tool
         * repeating a single payload: real accessories keep an address for
         * minutes, these draw a fresh one per advertisement. */
        snprintf(out->left, sizeof(out->left), "faked senders");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.pair_addrs);
        out->tone = (v.pair_addrs >= PRV_SPAM_ADDRS) ? PHAROS_TONE_BAD
                                                     : PHAROS_TONE_DIM;
        return true;
    case 1:
        snprintf(out->left, sizeof(out->left), "classic Bluetooth");
        snprintf(out->right, sizeof(out->right), "deaf");
        out->tone = PHAROS_TONE_LIMIT;
        return true;
    case 2:
        snprintf(out->left, sizeof(out->left), "sub-GHz / NFC / IR");
        snprintf(out->right, sizeof(out->right), "deaf");
        out->tone = PHAROS_TONE_LIMIT;
        return true;
    case 3:
        snprintf(out->left, sizeof(out->left), "hardware identified");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.n_devices);
        out->tone = v.n_devices ? PHAROS_TONE_WARN : PHAROS_TONE_GOOD;
        return true;
    case 5:
        /* Addresses vs hardware. With BLE randomisation these are different
         * numbers, and the gap between them is itself the finding. */
        snprintf(out->left, sizeof(out->left), "addresses used");
        snprintf(out->right, sizeof(out->right), "%u", (unsigned)v.n_addresses);
        out->tone = (v.n_addresses > v.n_devices * 4u && v.n_devices)
                        ? PHAROS_TONE_BAD : PHAROS_TONE_DIM;
        return true;
    case 7:
        /* THE PAYLOAD-INDEPENDENT FINDING.
         *
         * How many addresses arrived at one signal level. This is the row
         * that answers a flood carrying nothing the other tests recognise. */
        snprintf(out->left, sizeof(out->left), "one radio, addresses");
        if (v.notes & PRV_NOTE_COHERENT) {
            /* Clamped so the width is PROVABLE - right[] is twelve bytes and
             * -Werror=format-truncation will not accept a width it has to
             * take on trust. */
            unsigned na = v.cohere_addrs > 99u ? 99u : v.cohere_addrs;
            int rs = v.cohere_rssi < -99 ? -99 : v.cohere_rssi;
            snprintf(out->right, sizeof(out->right), "%u@%ddB", na, rs);
            out->tone = PHAROS_TONE_BAD;
        } else if (v.notes & PRV_NOTE_CROWDED) {
            /* Busy enough to look like a flood, too spread out to be one.
             * Shown rather than left as a bare number, because "I declined to
             * answer here" and "I looked and found nothing" are different
             * statements and only one of them invites you to move somewhere
             * quieter and try again. */
            snprintf(out->right, sizeof(out->right), "crowd");
            out->tone = PHAROS_TONE_WARN;
        } else {
            snprintf(out->right, sizeof(out->right), "%u",
                     (unsigned)v.cohere_addrs);
            out->tone = PHAROS_TONE_DIM;
        }
        return true;

    case 8:
        snprintf(out->left, sizeof(out->left), "names it is wearing");
        snprintf(out->right, sizeof(out->right), "%u",
                 (unsigned)v.cohere_names);
        out->tone = (v.notes & PRV_NOTE_MANY_NAMES) ? PHAROS_TONE_BAD
                                                    : PHAROS_TONE_DIM;
        return true;

    case 9:
        /* Said out loud, because during a flood this lens can be made to
         * report any hardware the attacker feels like naming. */
        snprintf(out->left, sizeof(out->left), "names in view are");
        if (v.notes & PRV_NOTE_NAMES_FORGED) {
            snprintf(out->right, sizeof(out->right), "ATTACKER'S");
            out->tone = PHAROS_TONE_BAD;
        } else {
            snprintf(out->right, sizeof(out->right), "announced");
            out->tone = PHAROS_TONE_DIM;
        }
        return true;

    default:
        break;
    }

    /* Then the hardware itself: ONE ROW PER DEVICE.
     *
     * This used to print two rows each - the device, then an indented line
     * explaining what that hardware can do - and the operator counted two
     * Flippers in a room containing one. They were right to: on a list where
     * every line is a device, a line that is not a device is a bug, and no
     * amount of indentation fixes it. The count row above said 1 and the list
     * below said otherwise, which is exactly the kind of small contradiction
     * that costs a tool its credibility.
     *
     * The capability note now rides on the live face instead, under the score,
     * where it is context about a finding rather than an item in a list. */
    /* Ten fixed rows now, not seven: the three coherence findings were added
     * above. This offset and the `case` labels are the same fact written
     * twice, so it is named rather than repeated as a literal. */
    const unsigned k = index - RIVAL_FIXED_ROWS;
    prv_device_t d;
    /* Stale-aware, so the list cannot show hardware the count above it has
     * already dropped - a Flipper that has been switched off must stop being
     * reported, and within half a minute it does. */
    if (!prv_device_at_now(&s_engine, k, (uint64_t)esp_timer_get_time(), &d)) {
        return false;
    }
    /* One row a device: it is read for which device, with what was last
     * learned about it beside it. */
    out->thing = true;
    /* Prefer the device's own name over its address: "Flipper R3ghon" is
     * something an operator can ask a room about, and two hex bytes are not.
     * Falls back to the address when nothing named itself, which for a passive
     * listener is most of the time. */
    if (d.name[0]) {
        /* 13 + 1 + 11 = 25, which is exactly what left[26] holds; the 12
         * here left a character unused while cutting "serial bridge". */
        snprintf(out->left, sizeof(out->left), "%.13s %.11s",
                 prv_kind_name(d.kind), d.name);
    } else {
        snprintf(out->left, sizeof(out->left), "%.15s %02x:%02x",
                 prv_kind_name(d.kind), d.addr[4], d.addr[5]);
    }
    /* A ROW THAT IS ON ITS WAY OUT SHOULD LOOK LIKE ONE.
     *
     * Silence is the interesting state here - it is how switching something
     * off looks from the outside - and the list showed nothing at all until
     * the entry vanished. So an entry that has missed its usual cadence says
     * how long since it was last heard, and goes dim while it says it. The
     * wait then reads as a countdown rather than as the screen being wrong,
     * which is the whole difference between "it took some time to remove the
     * Flipper" and "I watched it let go". */
    const uint64_t now = (uint64_t)esp_timer_get_time();
    const uint64_t quiet_us = (now > d.last_us) ? (now - d.last_us) : 0ull;
    const bool fading = quiet_us > (prv_expiry_us(&d) / 3ull);

    if (fading) {
        snprintf(out->right, sizeof(out->right), "%us ago",
                 (unsigned)(quiet_us / 1000000ull));
    } else if (d.addresses > 3u) {
        /* Address rotation displaces the signal once it starts: hardware
         * using dozens of addresses a minute is hardware doing something. */
        snprintf(out->right, sizeof(out->right), "%u addr",
                 (unsigned)d.addresses);
    } else {
        snprintf(out->right, sizeof(out->right), "%d dBm", (int)d.best_rssi);
    }
    out->tone = fading                          ? PHAROS_TONE_DIM
              : (d.kind >= PRV_KIND_DEAUTHER)   ? PHAROS_TONE_BAD
                                                : PHAROS_TONE_NEUTRAL;
    return true;
}

static const pharos_lens_t k_rival = {
    .id = "rf.rival",
    .purpose = "hacking hardware",
    .name = "Rival",
    .summary = "Finds the other operator's hardware announcing itself",
    .glyph = "crosshair",
    .kind = PHAROS_LENS_OBSERVE,
    .caps = PHAROS_CAP_WIFI_RX | PHAROS_CAP_WIFI_CHAN | PHAROS_CAP_BLE_SCAN,
    .budget_ma = 150,
    .on_mount = rival_mount,
    .on_start = rival_start,
    .on_stop = rival_stop,
    .on_tick = rival_tick,
    .on_event = rival_event,
    /* Every Bluetooth advertisement (Flippers, pairing spam) and every
     * beacon (Wi-Fi attack tools), whichever detector holds the radio. */
    .wants = PHAROS_WANT_BLE | PHAROS_WANT_BEACON,
    .on_arm = rival_arm,
    .on_judge = rival_judge,
    .ingest = rival_ingest,
    .ingest_aux = rival_ingest_ble,
    .display = k_rival_display,
    .row = k_rival_row,
    .row_head_left = "RADIOS NEARBY",
    .row_head_right = "SIGNAL",
};

PHAROS_LENS_REGISTER(&k_rival);

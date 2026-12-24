/* Pharos - KARMA / MANA rogue access point detection
 *
 * Pure C. The detection nobody does on cheap hardware, and the natural
 * companion to the Probe lens.
 *
 * The attack: a phone shouts the names of networks it has joined before (see
 * pharos_probe.h). A KARMA-style rogue AP listens for those shouts and simply
 * answers "yes, that's me" to every one of them. The phone, having asked for
 * "HomeNet_5G" and been told it is right here, associates. MANA is the same
 * idea with a curated list. It is devastating precisely because the victim
 * device volunteers the credential-shaped part first.
 *
 * The detection, and why it is passive: an honest access point *announces*
 * the networks it carries, in beacons, continuously. A KARMA responder cannot
 * - it does not know which names to advertise until somebody asks. So it
 * answers probe requests for names it never beacons, and the more phones walk
 * past, the wider the gap between "SSIDs this radio has answered for" and
 * "SSIDs this radio has ever announced on its own".
 *
 * That gap is the whole signal, and it is why the ABSENCE family is required
 * for an alarm. A legitimate multi-SSID deployment - a corporate AP carrying
 * guest, staff and IoT networks - answers for several SSIDs too, but it also
 * *beacons* every one of them, each from an address of its own. It scores
 * zero here, by construction. (One address beaconing several names is a
 * different thing and is not excused by it: see PK_PARADE_NAMES.)
 *
 * As everywhere in Pharos, "I never heard it beacon" is weak evidence while
 * the receiver is hopping, so the ABSENCE score is scaled by measured dwell
 * and the verdict carries a confidence ceiling.
 */
#ifndef PHAROS_KARMA_H
#define PHAROS_KARMA_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PK_SSID_MAX      32
#define PK_MAX_RESPONDERS 16
#define PK_MAX_SSIDS      12 /* tracked per responder */
#define PK_MAX_RECENT     24 /* recent probe requests, for echo detection */

/* A response is "prompt" if it follows a probe for the same name inside this
 * window. Real APs answer fast too, so this is corroboration, not proof. */
#define PK_ECHO_WINDOW_US 500000ull /* 500 ms */

#define PK_FAM_BREADTH (1u << 0) /* answers for many names            */
#define PK_FAM_ABSENCE (1u << 1) /* names it never announces itself   */
#define PK_FAM_ECHO    (1u << 2) /* answers arrive right after asking */
/* ANSWERED FOR A NAME THAT A DIFFERENT RADIO ACTUALLY BEACONS.
 *
 * The other three families rest, in the end, on an ABSENCE: this radio never
 * announced the name it answered for. That is the right signal, and it is the
 * weakest kind of evidence a hopping receiver can offer, because "I never
 * heard it" is exactly what a receiver that was elsewhere would also report.
 *
 * This is not an absence. If some OTHER access point in the room is beaconing
 * "HomeNet" continuously, and this radio answers a probe for "HomeNet" while
 * never announcing it, that is a positive contradiction between two things we
 * actually heard. It is the difference between "I did not see it" and "I saw
 * somebody else doing it".
 *
 * So it carries more weight, and - like the dwell-independent proof in
 * pharos_watch.h - it raises its own ceiling, because unlike an absence claim
 * it is not weakened by having been elsewhere. */
#define PK_FAM_IMPOSTOR (1u << 3)

/* What a verdict may reach when it carries that contradiction. Short of the
 * camped ceiling: one antenna still cannot rule out what it never heard. */
#define PK_CEILING_CONTRADICTION 88

typedef enum {
    PK_BAND_NORMAL = 0,  /*  0-19  looks like an honest access point */
    PK_BAND_MIXED,       /* 20-44  several networks, all announced   */
    PK_BAND_SUSPICIOUS,  /* 45-69  answering for names it never says */
    PK_BAND_KARMA_LIKELY,/* 70-100 responder impersonating on demand */
} pk_band_t;

#define PK_NOTE_THIN_DWELL (1u << 0) /* hopping: "never beaconed" is weak  */
#define PK_NOTE_NO_PROBES  (1u << 1) /* heard no probe requests at all     */
#define PK_NOTE_MULTI_SSID (1u << 2) /* answers for many, announces them   */
#define PK_NOTE_LOCAL_MAC  (1u << 3) /* locally administered address       */
#define PK_NOTE_TABLE_FULL (1u << 4) /* more names than we can track       */
#define PK_NOTE_UNHEARD    (1u << 5) /* responder's beacons never decoded  */
#define PK_NOTE_PARADE     (1u << 6) /* one address announced several names */

/* THE HIDDEN HALF OF A NETWORK.
 *
 * An access point with its name switched off sends beacons that withhold
 * it and answers when a client asks for the network by name. To this
 * engine that was "answers for a name it never announces", "right after
 * being asked", and - where another radio of the same network does show
 * the name - "a name somebody else announces": 68, SUSPICIOUS, for a
 * setting on a router.
 *
 * A hidden network has one name. So ONE name answered by a radio whose
 * beacons withhold theirs is that network's name: not announcing it and
 * answering when asked are no evidence, and this note is set. Answering
 * for a name another radio announces is still counted, by itself, which
 * leaves it under the finding line. Two names or more from such a radio
 * are judged as any other radio's would be.
 *
 * The cost: a bait radio that gives each name its own address AND a
 * nameless beacon is that many hidden networks. */
#define PK_NOTE_HIDDEN     (1u << 7)

/* ONE ADDRESS FOR EVERY NAME.
 *
 * Every radio is graded by itself, so a bait that answers each name it is
 * asked for from a different address was six radios that had each answered
 * once: nothing.
 *
 * What gives it away is what it cannot do for all of them: announce. This
 * many radios or more ON ONE CHANNEL, none ever heard beaconing, each
 * answering right after being asked for a name that no radio here
 * announces - that many different names between them - are judged as the
 * one radio they most likely are (pk_verdict_t.lone_radios says how many).
 *
 * Not counted: a radio heard beaconing anything (it is an access point);
 * answers to a scan that named nothing (every access point gives those);
 * names somebody here announces (a home's satellites answer for its name);
 * and the same name from several addresses (printers and televisions all
 * answer to "DIRECT-"). */
#define PK_LONE_RADIOS 3

/* ONE ADDRESS, SEVERAL NAMES.
 *
 * "It beacons the name, so it is honest" was the whole defence, and the
 * bait tools that followed the first ones walk straight through it: they
 * stand up a real, beaconing access point for each name they overhear, one
 * after another, or broadcast their whole pool of collected names. Every
 * name such a radio answered for it had also announced, so it scored zero
 * and was described as a tidy multi-network deployment.
 *
 * What it cannot do is look like one. An access point that carries several
 * networks gives each its own address (its BSSID), so on the air a name and
 * an address come in pairs. One address heard beaconing this many different
 * non-empty names inside a listening window is not a deployment, and its
 * beacons stop counting as announcements: the names it answers for are
 * scored as a responder's, and the number it wore is breadth by itself.
 * Two is left alone - that is an access point being renamed. */
#define PK_PARADE_NAMES 3

typedef struct {
    uint16_t dwell_permil;
    uint16_t bus_yield_permil;
} pk_context_t;

typedef struct {
    char name[PK_SSID_MAX + 1];
    uint8_t len;
    bool beaconed;   /* this responder announced it unprompted */
    bool answered;   /* this responder answered a probe for it */
    bool echoed;     /* answered promptly after a probe for it */
} pk_ssid_t;

typedef struct {
    uint8_t bssid[6];
    pk_ssid_t ssids[PK_MAX_SSIDS];
    uint8_t n_ssids;
    uint16_t responses;
    uint16_t beacons;
    uint16_t hidden_beacons; /* of those, the ones withholding the name */
    int8_t rssi;
    uint8_t channel;
    bool overflow;
    bool in_use;
} pk_responder_t;

typedef struct {
    char name[PK_SSID_MAX + 1];
    uint8_t len;
    uint64_t t_us;
} pk_recent_t;

typedef struct {
    pk_responder_t responders[PK_MAX_RESPONDERS];
    unsigned n_responders;
    pk_recent_t recent[PK_MAX_RECENT];
    unsigned recent_head;
    uint32_t probes_seen;
    uint32_t responses_seen;
} pk_engine_t;

typedef struct {
    uint8_t score;
    uint8_t raw_score;
    /* SSIDs this responder answered for that ANOTHER radio beacons. */
    uint8_t impostor_ssids;
    char impostor_name[PK_SSID_MAX + 1];
    uint8_t ceiling;
    uint8_t families;
    uint8_t notes;
    pk_band_t band;

    uint8_t c_breadth, c_absence, c_echo;

    uint8_t suspect[6];
    uint8_t answered_ssids;   /* distinct names it answered for     */
    /* Of those, the ones it did not announce as an access point does:
     * never beaconed by it, or beaconed from an address that beaconed
     * PK_PARADE_NAMES or more (PK_NOTE_PARADE says which). */
    uint8_t unannounced;
    uint8_t echoed;           /* of those, answered promptly        */
    const char *headline;
    /* Different names the suspect's one address beaconed, when that is
     * PK_PARADE_NAMES or more; otherwise 0. */
    uint8_t paraded;
    /* Not 0 when the verdict is about several radios taken as one (see
     * PK_LONE_RADIOS): how many. `suspect` is then the loudest of them and
     * the three counts above are of names between them. */
    uint8_t lone_radios;
} pk_verdict_t;

void pk_reset(pk_engine_t *e);

/* A probe request seen on the air. ssid may be NULL/len 0 for a wildcard,
 * which is recorded but reveals nothing. */
void pk_observe_probe(pk_engine_t *e, const char *ssid, uint8_t len, uint64_t t_us);

/* A beacon: this BSSID announces this network of its own accord. */
void pk_observe_beacon(pk_engine_t *e, const uint8_t bssid[6], const char *ssid,
                       uint8_t len, int8_t rssi, uint8_t channel, uint64_t t_us);

/* A probe response: this BSSID claims to carry this network. */
void pk_observe_response(pk_engine_t *e, const uint8_t bssid[6], const char *ssid,
                         uint8_t len, int8_t rssi, uint8_t channel, uint64_t t_us);

/* Grade the worst responder currently in the table. */
void pk_evaluate(const pk_engine_t *e, const pk_context_t *ctx, pk_verdict_t *out);

/* WORTH STANDING STILL FOR.
 *
 * A hopping receiver may not say "this radio never announced that name" -
 * it was not there to hear the announcement - so an overheard trap stays
 * under the finding line, and nothing would ever make the receiver stand
 * still to earn the claim. This is the weaker, specific sign that is worth
 * a few seconds of the radio: ONE address answering promptly for TWO OR
 * MORE different names. An honest access point answers for its own name;
 * one that serves several networks uses an address for each. It is a reason
 * to listen harder, never a finding by itself. */
static inline bool pk_worth_camping(const pk_verdict_t *v)
{
    return v && (v->score >= 45u || (v->answered_ssids >= 2u && v->echoed >= 2u));
}

/* ---- LISTENING ALL THE TIME: fixed windows instead of mounts -----------
 *
 * Karma used to be reset every time it was given the radio, so it judged
 * only what it heard inside one five-second turn. It now hears every probe,
 * answer and beacon the receiver hears, and the engine has no clocks of its
 * own (a radio seen once stays in the table), so the lens forgets on a
 * schedule instead: the engine is reset when a window closes.
 *
 * A window is PK_WINDOW_US long. While the verdict is a finding and its
 * suspect answered inside PK_WINDOW_LIVE_US the window stays open - the
 * case is still being made. A finding whose suspect has said nothing for
 * PK_WINDOW_OVER_US is over and the window closes at once, so "a radio is
 * answering to anything" does not outlive the radio by a minute. Nothing
 * is held past PK_WINDOW_MAX_US. */
#define PK_WINDOW_US       60000000ull
#define PK_WINDOW_LIVE_US  10000000ull
#define PK_WINDOW_OVER_US  30000000ull
#define PK_WINDOW_MAX_US  180000000ull
typedef struct {
    uint64_t start_us;        /* 0 = not started                         */
    uint64_t last_answer_us;  /* the suspect's newest answer, 0 = none   */
    uint8_t answer_channel;   /* where the receiver was tuned for it     */
} pk_window_t;
/* The current suspect answered a probe (the caller checks it IS the suspect
 * of a finding - honest access points answer probes all day). */
void pk_window_answer(pk_window_t *w, uint8_t channel, uint64_t t_us);
bool pk_window_live(const pk_window_t *w, uint64_t now_us);
bool pk_window_due(const pk_window_t *w, uint64_t now_us, bool finding);
/* Close it: the caller resets the engine alongside. Keeps when the suspect
 * last answered, so "it stopped N seconds ago" survives the boundary. */
void pk_window_roll(pk_window_t *w, uint64_t now_us);

uint8_t pk_ceiling(const pk_context_t *ctx);
const char *pk_band_name(pk_band_t band);
const char *pk_band_advice(pk_band_t band);
/* The advice for THIS verdict: the band's, except where the band's words
 * would say the suspect never announced a name it was heard announcing. */
const char *pk_advice(const pk_verdict_t *v);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_KARMA_H */

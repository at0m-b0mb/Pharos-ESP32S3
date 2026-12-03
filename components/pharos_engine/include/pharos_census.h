/* Pharos - access point posture grading
 *
 * Pure C. Takes what a beacon told us about a network and grades how well it
 * would resist the attacks Pharos can already see being attempted.
 *
 * The grade is not a vibe. It is four components summing to 100 - what the
 * network requires to join (45), whether its management frames are protected
 * (25), the cipher it negotiates (15), and what it exposes for convenience
 * (15) - and then a set of ceilings that model the fact that some weaknesses
 * are not gradual. An open network is not "a C with points off"; it is an F,
 * because the first attacker to walk past is already inside.
 *
 * The MFP ceiling is the one that ties this engine to the rest of the device:
 * a network without 802.11w cannot exceed a B, because the deauthentication
 * flood that pharos_watch grades will work on it. The two engines are talking
 * about the same weakness from opposite ends.
 *
 * Nothing here grades a network "secure". The best grade is A+, and its
 * headline says what it survived, not that it is safe.
 */
#ifndef PHAROS_CENSUS_H
#define PHAROS_CENSUS_H

#include <stdbool.h>
#include <stdint.h>

#include "pharos_dot11.h"
#include "pharos_event.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PC_SSID_MAX 32

/* What one beacon told us. Assembled by the Census lens from the fixed
 * header plus an information-element walk on the analytics core. */
typedef struct {
    uint8_t bssid[6];
    char ssid[PC_SSID_MAX + 1];
    uint8_t ssid_len;
    uint8_t channel;
    int8_t rssi;
    uint16_t beacons;      /* how many times we heard it              */
    /* HOW MANY INFORMATION ELEMENTS ITS BEACON CARRIES.
     *
     * Not graded by Census itself - a terse beacon is not insecure. It is
     * here for pharos_twin, which compares members of one SSID against each
     * other: a roaming group is configured identically, so its beacons are
     * structurally identical too. A member whose frame is built differently
     * is not the same deployment. Zero means not measured. */
    uint8_t ie_count;
    uint16_t beacon_ms;    /* advertised beacon interval              */
    bool hidden;           /* SSID element empty or all-zero          */
    bool privacy;          /* capability field Privacy bit            */
    bool wpa1_ie;          /* legacy WPA vendor element present       */
    bool wps_present;
    bool wps_pin;          /* the PIN method specifically             */
    bool ccmp_pairwise;    /* CCMP or GCMP offered                    */
    bool tkip_pairwise;
    bool akm_8021x;        /* enterprise                              */
    pharos_rsn_t rsn;
    /* How the posture above was arrived at; kept by pc_ap_observe() and
     * explained there. `pos_*` are the frame flags the row's posture was
     * read from, `alt_*` another posture being heard on this address and
     * `alt_n` how much of it; `two_way` counts the times the stronger of
     * two postures came back after the row had settled on the weaker. */
    uint8_t pos_rsn, pos_sec;
    uint8_t alt_rsn, alt_sec;
    uint8_t alt_n;
    uint8_t two_way;
    bool pos_known;
    bool alt_weaker;
    bool dropped;
} pc_ap_t;

typedef enum {
    PC_GRADE_UNGRADED = 0, /* not enough observation to say anything */
    PC_GRADE_F,
    PC_GRADE_E,
    PC_GRADE_D,
    PC_GRADE_C,
    PC_GRADE_B,
    PC_GRADE_A,
    PC_GRADE_A_PLUS,
} pc_grade_t;

/* Which ceiling bound the score. Shown in the UI so the operator sees the
 * one thing to fix rather than a number to argue with. */
#define PC_CAP_OPEN     (1u << 0) /* no authentication at all       */
#define PC_CAP_WEP      (1u << 1) /* privacy bit, no RSN            */
#define PC_CAP_TKIP     (1u << 2) /* TKIP anywhere in the offer     */
#define PC_CAP_WPS_PIN  (1u << 3) /* WPS PIN method advertised      */
#define PC_CAP_NO_MFP   (1u << 4) /* deauth floods will work here   */
#define PC_CAP_WPA1     (1u << 5) /* legacy WPA only                */
/* WPA3 TRANSITION MODE: SAE OFFERED, BUT PSK STILL ACCEPTED.
 *
 * An access point in WPA3-Personal transition mode advertises both SAE and
 * PSK so that older clients can still join. It therefore LOOKS like WPA3 -
 * and it graded like WPA3, reaching an A, because the only penalty was nine
 * points off the authentication component.
 *
 * But the WPA2 path is still open, which means the four-way handshake is
 * still capturable and still crackable offline. That is not a theoretical
 * concern: it is the attack pharos_harvest grades, and the Wi-Fi Alliance
 * added "Transition Disable" in 2020 precisely because clients can be pushed
 * down it.
 *
 * So this ceiling exists for exactly the reason the MFP one does. A network
 * without 802.11w cannot exceed a B because the deauthentication flood
 * pharos_watch grades will work on it; a network in transition mode cannot
 * exceed a B because the handshake capture pharos_harvest grades will work on
 * it. Two engines describing one weakness from opposite ends, which is the
 * shape this whole device is built in. */
#define PC_CAP_TRANSITION (1u << 6)

#define PC_NOTE_HIDDEN      (1u << 0) /* hiding an SSID is not security  */
#define PC_NOTE_TRANSITION  (1u << 1) /* WPA3 downgradeable to WPA2      */
#define PC_NOTE_THIN        (1u << 2) /* fewer than 3 beacons heard      */
#define PC_NOTE_ENTERPRISE  (1u << 3)
#define PC_NOTE_OWE         (1u << 4) /* encrypted, but anyone may join  */
/* Beacons on this one address keep describing two different networks, a
 * stronger and a weaker. One access point does not do that; two
 * transmitters wearing one address do. Graded as the weaker. */
#define PC_NOTE_TWO_SENDERS (1u << 5)

typedef struct {
    uint8_t score;
    uint8_t raw_score;
    pc_grade_t grade;
    uint8_t c_auth, c_mfp, c_cipher, c_exposure;
    uint8_t caps_applied;
    uint8_t notes;
    const char *headline; /* the single sentence the card leads with */
} pc_verdict_t;

void pc_grade(const pc_ap_t *ap, pc_verdict_t *out);

const char *pc_grade_name(pc_grade_t g);

/* The one thing to fix first, given what bound the score. */
const char *pc_grade_advice(const pc_verdict_t *v);

/* Sort key for the census list: worst posture first, then strongest signal,
 * so the thing a defender should look at is at the top of the dial. Returns
 * <0 if a should sort before b. */
int pc_compare(const pc_ap_t *a, const pc_verdict_t *va,
               const pc_ap_t *b, const pc_verdict_t *vb);

/* ---- THE TABLE OF ACCESS POINTS, KEPT FOR AS LONG AS IT IS TRUE ---------
 *
 * The census table used to be wiped every time its lens was given the
 * radio, so it only ever held what five seconds of hopping could hear - and
 * an evil twin needs BOTH radios, the real one and the copy, in the table
 * at once, which on different channels a five-second sweep rarely managed.
 * The table now lives across turns and is fed every beacon the receiver
 * hears, so three rules that a wiped table never needed are stated here,
 * in pure C, where the host suite can hold them:
 *
 *   - one frame updates one record (pc_ap_observe);
 *   - a full table gives up the record it can best spare (pc_table_admit),
 *     because refusing newcomers is how the copy would be the one left out;
 *   - a record not heard for PC_TABLE_AGE_US leaves (pc_table_age), so the
 *     table describes the air now, and a twin that has gone stops being
 *     accused.
 *
 * `last_us` runs parallel to `aps`: when each was last heard. */
#define PC_TABLE_AGE_US 120000000ull

/* WHAT A ROW BELIEVES ABOUT A NETWORK'S PROTECTION, AND FOR HOW LONG.
 *
 * A row used to gain protection from any one frame and never lose it: an
 * access point reconfigured open stayed "WPA2" for as long as it was in
 * range, and one damaged beacon that seemed to carry an RSN element turned
 * an open network into "not graded" for good. Now the row holds the posture
 * the address is beaconing, and changes its mind on evidence:
 *
 *   - a beacon asking for LESS than the row holds is believed after
 *     PC_POSTURE_BEACONS of them heard close together (they need not be
 *     consecutive: a copy beaconing open beside the genuine access point is
 *     heard in between its beacons, and must not be outvoted by them);
 *   - a frame asking for more, or merely for something different, is
 *     believed after PC_POSTURE_BEACONS in a row;
 *   - once protection has been dropped, it is believed again only after
 *     PC_REGAIN_BEACONS in a row, so that a row shared by two transmitters
 *     reads as the weaker one steadily and not as each in turn;
 *   - a probe response can add to the posture and can never take away from
 *     it: it is sent on request, by whoever chooses to answer.
 *
 * One stray element and one stray absence therefore change nothing. WPS is
 * exposure, not protection, and is left as it was: noted once seen. */
#define PC_POSTURE_BEACONS 3u
#define PC_REGAIN_BEACONS  30u

/* Apply one beacon or probe response to its record. */
void pc_ap_observe(pc_ap_t *ap, const pharos_ev_dot11_t *f);
/* Index of `bssid`, or n when it is not there. */
unsigned pc_table_find(const pc_ap_t *aps, unsigned n, const uint8_t bssid[6]);
/* Find or add; stamps last_us. Returns the index (never fails when cap > 0).
 *
 * ON A FULL TABLE, THE ROW THAT GIVES WAY IS CHOSEN BY WHAT IT IS WORTH,
 * not only by when it was last heard. The least recently heard row used to
 * go, whatever it was - so fifty made-up networks a second, each heard
 * once, pushed out the genuine access point on another channel within a
 * second, while the receiver sat on its copy's channel to confirm the twin.
 * In order:
 *
 *   1. a row heard fewer than three times (never graded), when there are
 *      more than cap/4 of them, or when it has gone unheard for longer
 *      than the graded row that would otherwise go. The newest few are
 *      spared so that a network still being heard for the first time can
 *      reach three beacons - otherwise two newcomers in a full table
 *      evict each other for ever, and the copy is the one left out;
 *   2. a graded row that is alone on its name;
 *   3. a graded row that shares its name with another graded row - what a
 *      twin verdict rests on, so it goes last.
 *
 * Within each, the least recently heard. Nothing is kept for ever: with
 * no flood, newcomers still take the place of the stalest rows, and
 * pc_table_age() still removes what has gone. What this cannot do: on a
 * table already full of graded rows a flood displaces up to cap/4 of them
 * (single names first) before it starts recycling its own rows, and more
 * than cap/4 genuine newcomers arriving in the same instant wait a turn. */
unsigned pc_table_admit(pc_ap_t *aps, uint64_t *last_us, unsigned *n, unsigned cap,
                        const uint8_t bssid[6], uint64_t now_us);
/* Drop every record not heard for max_age_us, keeping order. Returns the
 * new count. */
unsigned pc_table_age(pc_ap_t *aps, uint64_t *last_us, unsigned n,
                      uint64_t now_us, uint64_t max_age_us);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_CENSUS_H */

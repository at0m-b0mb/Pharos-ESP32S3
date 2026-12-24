/* Pharos - Vigil: is a tracker travelling with you?
 *
 * Pure C. The ESP32-S3's Bluetooth radio has sat idle in this firmware since
 * v1.0; this is what it is for. An item tracker - AirTag, Tile, SmartTag -
 * costs a few pounds, fits in a coat lining or a wheel arch, and reports its
 * position to a global crowd-sourced network. It is the cheapest surveillance
 * device ever mass-produced, and the person it is used against is usually the
 * last to know.
 *
 * THE HARD PART is not seeing trackers. Trackers are everywhere - a café at
 * lunchtime has a dozen, all of them minding their own business in other
 * people's bags. Seeing one means nothing. What matters is whether one is
 * still with you after you have MOVED, and that is a different question.
 *
 * Pharos has no GPS. What it does have is a Wi-Fi receiver that already knows
 * what the access points around it look like - so movement is inferred from
 * the world changing rather than from a position fix:
 *
 *     A LOCALE is the set of access points currently audible. When that set
 *     turns over substantially, you are somewhere else. A tracker that is
 *     present in several distinct locales is travelling with you, whatever
 *     the reason.
 *
 * That is the whole idea, and it is honest in a way a signal-strength alarm is
 * not: it cannot be fooled by standing next to somebody's rucksack.
 *
 * WHY ADDRESS ROTATION DOES NOT DEFEAT THIS. Find My devices rotate their
 * Bluetooth address, which is exactly what makes casual detection hard. But
 * the rotation period depends on state: while the owner is nearby it rotates
 * every ~15 minutes, and once SEPARATED from its owner it holds the same
 * address far longer. The separated case is the one that matters - a tracker
 * planted on somebody is by definition away from its owner - so the device we
 * most want to catch is the one that stays addressable. Vigil says plainly
 * that it undercounts rotating tags rather than pretending otherwise.
 *
 * WHAT IT REFUSES TO DO:
 *
 *   - It never says "you are safe" or "you are not being tracked". A receiver
 *     that hears one radio at a time, for a few minutes, cannot support that
 *     sentence, and for this subject in particular a false reassurance is
 *     worse than no answer at all.
 *   - It never claims intent. A tag travelling with you may have been dropped
 *     in your bag by a friend, may be your own, may be in a parcel you are
 *     carrying. The engine reports "travelling with you", which is a fact, and
 *     leaves "why" to a human.
 *   - Your own devices are expected to follow you, so they can be marked known
 *     and are then excluded rather than fudged.
 */
#ifndef PHAROS_VIGIL_H
#define PHAROS_VIGIL_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PV_MAX_TAGS 32
#define PV_MAX_KNOWN 16   /* devices the operator marked as their own    */
#define PV_MAX_LOCALES 8  /* distinct places remembered                  */

/* How much of the access-point landscape must turn over before we accept that
 * we are somewhere else. Two thirds is deliberately demanding: walking to the
 * other end of one office should not count as travelling. */
#define PV_LOCALE_CHANGE_PERMIL 660
/* THE LANDSCAPE IS 128 BITS, A MOVE IS CONFIRMED, AND IT IS MEASURED FROM
 * WHERE THE PLACE BEGAN.
 *
 * One bit per access point in a 32-bit word saturated in any urban flat:
 * two unrelated places with thirty networks each shared a third of the
 * word, and a tag that rode along to three busy places was "ordinary in a
 * public place". At home, a few neighbours at the edge of range flickered
 * the word in and out and recorded four "places" while nobody moved. And
 * because the signature drifted with each window, a walk between two
 * cafes was one long place. So: four words; a move has to be seen in two
 * consecutive windows; the distance is taken from the signature the
 * current place started with; and a signature with almost nothing in it
 * says nothing. */
#define PV_SIG_WORDS 4
#define PV_LOCALE_MIN_BITS 3
#define PV_LOCALE_CONFIRM 2
/* A window of listening is a picture of the place only if the receiver
 * looked round for at least this much of it (per mille). See
 * pv_observe_locale_swept. */
#define PV_LOCALE_SWEPT_MIN_PERMIL 500u

typedef enum {
    PV_KIND_UNKNOWN = 0,
    PV_KIND_FINDMY,       /* Apple Find My, owner nearby            */
    PV_KIND_FINDMY_LOST,  /* Apple Find My, SEPARATED from its owner */
    PV_KIND_TILE,
    PV_KIND_SMARTTAG,     /* Samsung Galaxy SmartTag                */
    PV_KIND_CHIPOLO,      /* Chipolo, its own service UUID          */
    /* GOOGLE'S FIND MY DEVICE NETWORK - the half of the market Vigil could
     * not see.
     *
     * Launched in 2024 and now carrying Pebblebee, Moto Tag, Eufy and Chipolo
     * Point. A tag on this network is exactly as capable of following somebody
     * as an AirTag is, and until now this engine was blind to all of them. */
    PV_KIND_FINDMY_GOOGLE,
    PV_KIND_PEBBLEBEE,    /* names itself, on either network         */
    /* AN ORDINARY PROXIMITY BEACON, WHICH IS NOT A TRACKER.
     *
     * Google's tracker network shares service UUID 0xFEAA with plain
     * Eddystone - the beacons in shops, museums and bus stops. They are told
     * apart by the frame type, and this kind exists so an ordinary beacon is
     * NAMED and dismissed rather than left as UNKNOWN, where a persistent
     * advertiser eventually gets treated as a suspect. Calling a supermarket
     * shelf a stalking device is the worst false positive this lens has
     * available to it. */
    PV_KIND_EDDYSTONE,
    PV_KIND_FLIPPER,      /* a Flipper Zero advertising its presence */
    PV_KIND_SERIAL,       /* a bare BLE serial bridge - see below    */
    /* A TRACKER THAT SAYS IT IS ONE, ON A NETWORK THIS DEVICE DOES NOT KNOW.
     *
     * The cross-vendor unwanted-tracking standard (IETF DULT, begun by Apple
     * and Google) has every compliant tag advertise service data under
     * 0xFCB2: a network number, then one bit for "near its owner" or not.
     * Network 1 is Apple and 2 is Google and those are named as such; any
     * other number is a tag that has announced itself as a location tracker
     * without this table knowing whose. This kind was declared for years and
     * never assigned. */
    PV_KIND_GENERIC,
    /* Appended, so every number above keeps its meaning. The two below are
     * the SEPARATED states of their networks; see pv_kind_is_separated(). */
    PV_KIND_FINDMY_GOOGLE_LOST, /* Find My Device, unwanted-tracking mode  */
    PV_KIND_GENERIC_LOST,       /* a DULT tag of another network, away from
                                 * its owner                               */
    PV_KIND_COUNT,
} pv_kind_t;

/* WHAT "SEPARATED" IS READ FROM, PER NETWORK. Each is the network's own
 * published statement, never an inference:
 *
 *   Apple Find My   the payload LENGTH after type 0x12. 0x19 (a 25-byte
 *                   payload carrying the public key) is the separated
 *                   advertisement; 0x02 is the short one sent while the owner
 *                   is near. Not a status bit: bit 2 of the status byte means
 *                   "the owner connected in the last fifteen minutes", which
 *                   is the opposite, and this engine read it as "separated"
 *                   until 2026-12-03 - calling tags beside their owners lost
 *                   and a planted AirTag ordinary.
 *   Google FMDN     frame type 0x41 under 0xFEAA (0x40 is the normal frame).
 *   DULT (0xFCB2)   the low bit of the byte after the network number:
 *                   1 near the owner, 0 separated.
 *
 * In every case the whole field must be inside the element. A length byte
 * that promises 25 bytes the element does not hold is somebody typing, and
 * reads as the network's ordinary kind. */
#define PV_FINDMY_SEPARATED_LEN 0x19u
#define PV_FINDMY_NEARBY_LEN    0x02u
#define PV_FMDN_FRAME           0x40u
#define PV_FMDN_FRAME_UTP       0x41u
#define PV_DULT_UUID            0xFCB2u
#define PV_DULT_NET_APPLE       0x01u
#define PV_DULT_NET_GOOGLE      0x02u
bool pv_kind_is_separated(pv_kind_t k);

typedef enum {
    PV_BAND_QUIET = 0,   /*  0-19  nothing has followed across a move   */
    PV_BAND_SEEN,        /* 20-44  trackers nearby - normal in public   */
    PV_BAND_PERSISTENT,  /* 45-69  one has stayed with you a long time  */
    PV_BAND_FOLLOWING,   /* 70-100 present across several locales       */
    PV_BAND_COUNT,
} pv_band_t;

#define PV_NOTE_ROTATION  (1u << 0) /* rotating tags are undercounted   */
#define PV_NOTE_ONE_PLACE (1u << 1) /* you have not moved yet           */
#define PV_NOTE_FULL      (1u << 2) /* more advertisers than we track   */
#define PV_NOTE_KNOWN     (1u << 3) /* something matched your own list  */
#define PV_NOTE_FLIPPER   (1u << 4) /* a Flipper Zero is in the room    */
#define PV_NOTE_SERIAL    (1u << 5) /* a bare serial bridge is present  */
/* ONE BIT PER NOTE, AND THEY LIVE TOGETHER.
 *
 * This was appended twenty lines below, after the PV_BREDR_BLIND discussion,
 * and reused bit 4 - the one PV_NOTE_FLIPPER already holds. Nothing misreported
 * on the glass only because the engine did not set PV_NOTE_FLIPPER then. It
 * does now, and with the shared bit every "too little time to judge" would
 * also have announced a Flipper in the room.
 * The console already exports `notes` as a raw word, where bit 4 cannot be
 * decoded either way.
 *
 * Keep every note in this block so the next one added is placed against a
 * visible list. test_style asserts the bits stay distinct, for every engine. */
#define PV_NOTE_SHORT     (1u << 6) /* too little time to judge         */
#define PV_NOTE_OWNER_NEAR (1u << 7) /* a tag saying its owner is near has
                                      * been with you in two places or more;
                                      * listed, and not counted as following */

/* HOW LONG A TAG MAY BE SILENT BEFORE IT IS NO LONGER "WITH YOU".
 *
 * Two hours. A tag beside its owner has been measured going quiet for up
 * to an hour at a time and coming back for minutes, so an hour of silence
 * is a tag being a tag and must change nothing; twice that is gone. Past
 * it the tag is counted in `n_lapsed`, scores nothing, and gives up its row
 * to something that is here. Heard again, it is back with its places.
 *
 * Wall time, because this board has no other. If Bluetooth itself was off
 * for two hours the tag lapses too: nothing can be said about it either
 * way, and "following you" is not nothing. */
#define PV_TAG_LAPSE_US (120ull * 60ull * 1000000ull)

/* HOW LONG A TAG MUST HAVE BEEN HEARD BEFORE IT CAN BE CALLED FOLLOWING.
 *
 * Ten minutes, first hearing to last. Three places can be had in a hundred
 * seconds - one street, or one building seen from three sides - and the top
 * band interrupts somebody to tell them they are being followed. Others
 * who publish a rule for this ask for longer: fifteen minutes over three
 * stops is the shortest, thirty and sixty are usual. Ten is this project's
 * own: three places at five minutes each has always been FOLLOWING here,
 * each place must be confirmed twice, and the motion sensor must agree
 * that somebody moved. Until then it is the band below, PV_NOTE_SHORT says
 * why, and `brief` in the verdict says time is all that is missing - which
 * is what a deliberate three-minute walk needs to know. */
#define PV_FOLLOW_MIN_US (10ull * 60ull * 1000000ull)

/* A FLIPPER AND A SERIAL BRIDGE ARE NOTED, NOT TABLED.
 *
 * Both are worth knowing about and neither is an item tracker. In the tag
 * table they were scored by places like one, so the operator's own Flipper
 * in a pocket, or the module in their own project box, became "a tag
 * followed you across several places" by the third stop. They are kept out
 * of the table, as a shop beacon is, and the two notes above say that one is
 * about - for this long after it was last heard, the same patience the
 * device list gives a silent device. Naming them as hardware is Rival's
 * job. */
#define PV_TOOL_HEARD_US (120ull * 1000000ull)

/* WHAT A TAG THAT SAYS ITS OWNER IS NEAR MAY SCORE.
 *
 * Two of the networks let a tag say "my owner is beside me": Find My sends
 * its short message (PV_FINDMY_NEARBY_LEN) and the cross-vendor standard
 * sets the low bit of its owner byte. The operator's own AirTag, their
 * earbuds and a companion's keys all say it, and all of them are with the
 * operator in every place by definition - so scored by places alone, a
 * person with an AirTag on their keys was told they were being followed
 * every day, and marking it as theirs lasted the fifteen minutes until its
 * address rotated.
 *
 * So such a tag is scored as SEEN and no higher (this many points), however
 * many places it has, and is not counted as following. It is NOT hidden: it
 * stays in the table and on the list with its places, and the verdict says
 * how many there are (n_owner_near, PV_NOTE_OWNER_NEAR).
 *
 * THE TRADE, WRITTEN DOWN. The claim is the tag's own word, so what does
 * believing it cost?
 *
 *   - A tag planted on somebody is away from its owner. A Find My tag in
 *     that state sends the long message, by itself: the short one carries no
 *     key, so the network cannot locate a tag that sends only it, and a tag
 *     that sends both from one address is remembered as separated. Nothing
 *     that can be found through Find My fits under this allowance.
 *   - The cross-vendor bit is set by the accessory, and a tag with altered
 *     firmware could lie. But whoever can alter the firmware can leave the
 *     element out and be invisible to this engine altogether; the lie buys
 *     them nothing they did not have.
 *   - What IS given up: somebody tailing the operator in person, with their
 *     own tag in their pocket, reads as SEEN rather than FOLLOWING. That is
 *     a person following, not a planted tracker; the tag is still on the
 *     list with every place it was heard in, and "check your bag" would have
 *     been the wrong advice for it.
 *
 * The allowance is as narrow as the statement. Only the exact published
 * shapes earn it; a Find My message of any other length, a cut-short one, a
 * frame that also carries another tracker signature, or a tag that has ever
 * advertised without the claim, is scored in full. */
#define PV_OWNER_NEAR_CAP 44u

/* WHAT THIS RADIO CANNOT SEE, STATED IN THE HEADER SO NOBODY HAS TO GUESS.
 *
 * The ESP32-S3 has Bluetooth LOW ENERGY only - no BR/EDR, no Classic. That is
 * a property of the silicon, not of this firmware, and it has one consequence
 * worth being loud about:
 *
 *   The card skimmers people most want to find - the HC-05 and HC-06 modules
 *   documented in fuel-pump skimmers for a decade - are CLASSIC Bluetooth
 *   devices. This radio is deaf to them. A quiet Vigil screen is not evidence
 *   that a pump is clean, and anyone told otherwise has been misled.
 *
 * What it CAN see is the newer generation of BLE serial bridges (the JDY, AT-09
 * and MLT-BT05 family), which turn up in the same role. PV_KIND_SERIAL reports
 * those - as a bridge, never as a "skimmer", because the identical module sits
 * inside hobby electronics, scoreboards and cheap door locks. Naming a Bluetooth
 * speaker as a card skimmer would be the single most damaging false positive
 * this project could produce. */
#define PV_BREDR_BLIND 1

typedef struct {
    uint8_t addr[6];
    uint8_t addr_type;
    pv_kind_t kind;
    bool in_use;

    uint32_t sightings;
    uint8_t locale_mask;   /* bit per locale index it was seen in */
    uint8_t n_locales;
    int8_t best_rssi;
    uint64_t first_us, last_us;
    /* Every advertisement heard from this address said its owner was near.
     * See PV_OWNER_NEAR_CAP. */
    bool owner_near;
    /* Sightings not yet credited to a place: PV_HELD_*. */
    uint8_t held;
} pv_tag_t;

/* A SIGHTING BELONGS TO THE PLACE ITS WINDOW IS JUDGED TO BE.
 *
 * A caller that listens in windows (pv_observe_locale_swept) only learns
 * where a window was when it ends, and a move is only accepted a window
 * after that. Crediting each sighting to the place current when it was heard
 * therefore credited everything heard in the first two windows after walking
 * in somewhere to the place just LEFT - and the same tag to the new place
 * once the move was confirmed. Every tag in every room was "with you in two
 * places" within a minute of arriving.
 *
 * So for such a caller a sighting is held until its window is decided:
 *
 *   PV_HELD_OPEN  heard in the window still being listened to.
 *   PV_HELD_HERE  heard in a window that read as the current place. It
 *                 waits one window more, because the window in which
 *                 somebody walks from one place into the next holds both
 *                 landscapes and reads as the old one.
 *   PV_HELD_MOVE  heard in a window that read as somewhere else, waiting on
 *                 the next to confirm it.
 *
 * The next window reads as the current place too: HERE and MOVE go to the
 * current place (a lone odd window was a flicker, not a journey). The move
 * is confirmed: what was heard in the confirming window goes to the new
 * place, and HERE and MOVE - the windows the place changed in, either of
 * which may hold both sides of the door - are credited to neither. A third
 * landscape arrives instead: what came before it was somewhere passed
 * through, and is credited nowhere. A window that is no picture of anywhere
 * (camped, or next to nothing heard) credits nowhere either.
 *
 * Nothing real is lost by any of the refusals: a tag that is travelling
 * with somebody is heard in the windows on both sides of them, and in the
 * one that confirms the move. */
#define PV_HELD_OPEN (1u << 0)
#define PV_HELD_HERE (1u << 1)
#define PV_HELD_MOVE (1u << 2)

typedef struct {
    pv_tag_t tags[PV_MAX_TAGS];
    unsigned n;
    bool full;

    uint8_t known[PV_MAX_KNOWN][6];
    unsigned n_known;

    /* Locale tracking. The current access-point set is summarised as a small
     * bloom-ish signature; a substantial change starts a new locale. */
    uint32_t locale_sig[PV_MAX_LOCALES][PV_SIG_WORDS];
    unsigned n_locales;
    uint32_t cur_sig[PV_SIG_WORDS];   /* the latest landscape heard */
    unsigned cur_locale;
    uint32_t pend_sig[PV_SIG_WORDS];  /* a different place, seen once */
    unsigned pend_n;
    /* The caller hands in windows of listening (pv_observe_locale_swept),
     * so sightings wait for their window: see PV_HELD_OPEN. */
    bool windowed;

    /* When a Flipper and a bare serial bridge were last heard, or 0. */
    uint64_t flipper_us, serial_us;

    /* What the accelerometer says about whether anybody went anywhere. True
     * by default, so a board with no IMU behaves exactly as it did before
     * there was one - see pv_set_moved. */
    bool moved;
    bool moved_known;
    uint64_t first_us, last_us;
} pv_state_t;

typedef struct {
    uint8_t score;
    uint8_t raw_score;
    uint8_t ceiling;
    uint8_t notes;
    pv_band_t band;

    uint8_t n_tags;        /* trackers seen at all              */
    uint8_t n_following;   /* ... present in 2+ locales         */
    uint8_t n_owner_near;  /* ... in 2+ locales, saying their owner
                            * is beside them: not in n_following */
    uint8_t n_locales;     /* distinct places so far            */
    uint8_t n_lapsed;      /* tags not heard for PV_TAG_LAPSE_US: not
                            * counted in any of the above        */
    /* Three places and more, and held below FOLLOWING only by how short a
     * time the tag has been heard: see PV_FOLLOW_MIN_US. */
    bool brief;

    uint8_t worst_addr[6];
    pv_kind_t worst_kind;
    uint8_t worst_locales;
    uint32_t worst_minutes;

    const char *headline;
} pv_verdict_t;

void pv_reset(pv_state_t *s);

/* Mark an address as the operator's own; it is then excluded from following
 * verdicts. Your own earbuds are supposed to travel with you. */
bool pv_mark_known(pv_state_t *s, const uint8_t addr[6]);

/* Feed the current access-point landscape. `sig` is any stable summary of the
 * audible BSSIDs (the lens supplies a hash); when it differs enough from the
 * current one, a new locale begins.
 *
 * This is the landscape AS IT STANDS: a sighting is credited to whichever
 * place is current when it is heard. A caller that gathers the landscape
 * over a window of listening must use pv_observe_locale_swept instead, which
 * credits the window's sightings to the place the window turns out to be. */
void pv_observe_locale(pv_state_t *s, uint32_t sig, uint64_t t_us);
/* The same, with the whole landscape. The one-word form fills word 0. */
void pv_observe_locale_wide(pv_state_t *s, const uint32_t sig[PV_SIG_WORDS],
                            uint64_t t_us);
/* THE SAME, FROM A RECEIVER THAT SAYS HOW MUCH OF THE WINDOW IT SPENT
 * LOOKING ROUND.
 *
 * The landscape is every access point heard in the window, and a place is
 * recognised by it. That only works while the receiver is sweeping the
 * band. When another watch camps it on one channel - which is what a watch
 * does when there is an attack to look at - the window holds that channel's
 * access points and nobody else's: a different landscape, two windows
 * running, and the engine concluded the person had gone somewhere. A tag
 * lying on the same desk was then one that "stayed with you".
 *
 * `swept_permil` is the share of the window the receiver was hopping across
 * the band. Under PV_LOCALE_SWEPT_MIN_PERMIL the window is not a picture of
 * anywhere and is set aside whole: it starts no place, confirms none and
 * refutes none. So a move made during a camp is noticed late - when the
 * sweep resumes - and never invented.
 *
 * A caller of this hands in WINDOWS, each closed by one call, and from its
 * first call on a sighting waits for its window to be judged before it is
 * credited to a place: see PV_HELD_OPEN. */
void pv_observe_locale_swept(pv_state_t *s, const uint32_t sig[PV_SIG_WORDS],
                             uint16_t swept_permil, uint64_t t_us);

/* DID THE PERSON ACTUALLY MOVE?
 *
 * A locale change is EVIDENCE of movement, not proof of it. Access points
 * switch off at night, a neighbour reboots a router, you turn round in a big
 * building and half the estate drops out of earshot - the signature turns over
 * while you sat still, and a tracker that was merely nearby the whole time
 * starts to look like one that followed you. For this subject in particular
 * that is the worst possible way to be wrong: telling somebody they are being
 * stalked when they are not.
 *
 * The board has an accelerometer (see pharos_motion.h), which is wrong in
 * completely different circumstances - it cannot be fooled by a router
 * rebooting, and it cannot see movement in a lift. Two families that fail
 * independently.
 *
 * Tell the engine what it says. `moved` false means the device is confident
 * NOBODY WENT ANYWHERE, and FOLLOWING is then withheld however many locales
 * were recorded. Leave it unset - or pass true - on a board with no IMU, where
 * the honest position is that movement is unknown and must not be a veto. */
void pv_set_moved(pv_state_t *s, bool moved);

/* Feed one BLE advertisement. `data`/`len` are the raw AD structures. */
void pv_observe_adv(pv_state_t *s, const uint8_t addr[6], uint8_t addr_type,
                    int8_t rssi, const uint8_t *data, uint8_t len,
                    uint64_t t_us);

void pv_evaluate(const pv_state_t *s, uint64_t now_us, pv_verdict_t *out);

/* Classify an advertisement payload. Exposed for testing. */
pv_kind_t pv_classify(const uint8_t *data, uint8_t len);

/* One tag from the table, ranked so index 0 is the one that matters most:
 * anything present across several places first, then the longest-present, then
 * the rest. Returns false past the end.
 *
 * A score saying "something is following you" that cannot say WHICH device is
 * a fright with no remedy - the address and the kind are what let somebody
 * actually search a bag. */
bool pv_tag_at(const pv_state_t *s, unsigned index, uint64_t now_us,
               pv_tag_t *out, uint32_t *minutes);

/* Does this tag count as having stayed with you: heard in two places or
 * more, and not saying its owner is beside it? The one test behind
 * n_following, the order of the list, and what a caller may file as
 * "following you". */
bool pv_tag_is_follower(const pv_tag_t *t);

/* Has this tag gone - not heard for PV_TAG_LAPSE_US? Such a tag is still in
 * the list, with what was known about it; it is not counted, not scored and
 * not to be shown or filed as present. */
bool pv_tag_lapsed(const pv_tag_t *t, uint64_t now_us);

const char *pv_kind_name(pv_kind_t k);
const char *pv_band_name(pv_band_t b);
const char *pv_band_advice(pv_band_t b);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_VIGIL_H */

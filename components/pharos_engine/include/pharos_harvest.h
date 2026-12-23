/* Pharos - Harvest: somebody is collecting your handshakes
 *
 * Pure C. The attack this detects is the one that ends in a cracked Wi-Fi
 * password, and it is quiet: nothing goes down, no user complains, and by the
 * time the passphrase is broken the attacker is a week away and somewhere
 * else. The capture itself lasts seconds. If you are not watching *at that
 * moment*, there is nothing left to find.
 *
 * Two routes, and Pharos distinguishes them because the response differs:
 *
 *   FORCED (the classic).  Deauthenticate a client, wait for it to come
 *   straight back, and record messages 1 and 2 of the 4-way handshake as it
 *   reconnects. Those two messages are exchanged before the pairwise key
 *   exists, so they are readable by anyone in range. The tell is the *order
 *   and the tightness*: a disconnect, then a handshake, within a second or
 *   two, again and again.
 *
 *   PMKID (clientless).  Associate to the access point yourself and it may
 *   hand you a PMKID in message 1, from which the passphrase can be attacked
 *   with no client involved at all. No deauthentication, no victim, no
 *   outage - and no second message, because the attacker never intended to
 *   finish connecting. An unanswered PMKID request is a very deliberate
 *   thing; ordinary clients complete their handshakes.
 *
 * What makes this honest rather than alarmist:
 *
 *   - A handshake is not an attack. Every device performs one every time it
 *     joins a network. Seeing them is normal and the QUIET band says so.
 *   - One deauthentication followed by one handshake is not an attack either:
 *     access points reboot, clients roam, radios reset. The engine requires
 *     REPETITION or BREADTH before it will use the word harvest.
 *   - Where the network requires 802.11w, forged deauthentication is rejected
 *     by the client, so a handshake following one is far more likely to be a
 *     coincidence than a consequence. That evidence is explicitly discounted.
 *   - As everywhere in Pharos, the alarm band needs more than one evidence
 *     family, and the confidence ceiling falls with the sweep quality.
 *
 * Pharos cannot capture a handshake in any useful sense and could not use one
 * if it did: it stores no nonces, no MICs and no key data, and it has no
 * transmitter with which to complete or replay anything. This is the defender
 * being told that their handshakes are being taken.
 */
#ifndef PHAROS_HARVEST_H
#define PHAROS_HARVEST_H

#include <stdbool.h>
#include <stdint.h>

#include "pharos_event.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PH_MAX_PAIRS 24 /* distinct (access point, client) conversations */

/* How soon after a disconnect a handshake counts as caused by it. Chosen to
 * cover a normal client's reconnect and little else. */
#define PH_FORCE_WINDOW_US 3000000ull /* 3 s */
/* Forced cycles accumulate only inside a burst: a harvesting tool kicks a
 * client every few seconds, a band-steering router every few minutes. Six
 * steers over ten minutes read "Clients are being knocked off and their
 * handshakes taken" before this. */
#define PH_FORCE_BURST_US 60000000ull /* 60 s */

/* HOW LONG A PMKID SOLICITATION MAY GO UNANSWERED BEFORE IT IS ORPHANED.
 *
 * ph_settle() used to take no clock at all, so it could not tell a message 1
 * that was two milliseconds old from one that was ten seconds old - and the
 * lens calls it on every tick, twenty times a second. An ordinary client
 * answers in tens of milliseconds, so every normal roam on a WPA2 network had
 * its message 1 retired and billed as an orphan before its message 2 arrived.
 * The orphan is the evidence of offline credential collection, so the lens was
 * accusing ordinary clients of being attacked, at twenty opportunities a
 * second.
 *
 * Two seconds is generous against a slow supplicant and still far shorter than
 * any real collection attempt leaves a request outstanding. */
#define PH_PMKID_GRACE_US 2000000ull /* 2 s */

/* A JOIN THAT KEEPS FAILING IS NOT A CAPTURE.
 *
 * A smart plug with last year's password does this all day: it joins, the
 * access point sends message 1, the plug answers with a message 2 the
 * access point cannot verify, the access point sends message 1 again, and
 * again, gives up and disconnects it - and the plug comes straight back.
 * Disconnect, then handshake, every few seconds, for ever. Replayed, that
 * read HARVEST LIKELY 78 in twenty-one seconds, with "repeat" as the
 * second family. It did so in every release; it mattered less while this
 * engine was off by default and judged five seconds a lap.
 *
 * What gives it away is something HEARD, not something missing: the access
 * point repeating message 1 to the same client, with no disconnect and no
 * message 3 between the repeats. That is the access point's own retry
 * timer, and it only runs when the handshake is not completing. A victim
 * of a forced capture knows the passphrase: its handshake goes through
 * first time. One repeat is a lost frame; PH_FAILING_RUN in a row is a
 * key that does not fit, and for PH_FORCE_BURST_US after it that pair's
 * disconnects and handshakes are a failing join, counted as nothing.
 *
 * It cannot be used to hide a capture cheaply: the repeats are the access
 * point's, and a disconnect between two of them starts the count again -
 * which is what a flood that knocks clients off mid-handshake looks like,
 * and that still counts.
 *
 * THAT PARAGRAPH WAS WRONG, and is kept to say so. Message 1 is not signed:
 * anybody can send three in the access point's name, and the radio resending
 * one unacknowledged frame sends three by itself. So two things were added.
 * A frame marked as the radio's own resend is not a repeat. And what is
 * taken back is only what nothing vouches for: cycles of a client seen to
 * hold the key - message 3 or 4 heard, or protected data from it - stand,
 * and seeing the key fit ends the failing state at once.
 *
 * What is left: a receiver that heard only messages 1 and 2 of each capture
 * and none of the client's traffic afterwards cannot tell three forged
 * message 1s from a failing join, and still takes those cycles back. */
#define PH_M1_RETRY_US 3000000ull /* repeats closer than this are one attempt */
#define PH_FAILING_RUN 3u

/* ---- LISTENING ALL THE TIME --------------------------------------------
 *
 * This engine was wiped every time its lens was given the radio and judged
 * one five-second turn. It is now primed once and overhears every lens's
 * frames, all day, which changes two things it could get away with before.
 *
 * NOTHING MAY BE KEPT FOR EVER. A count that only ever goes up was harmless
 * when the whole state lived five seconds. Kept all day, two phones steered
 * to another band an hour apart are "two forced cycles", every phone that
 * ever roamed is "one radio, many networks", and the finding outlives the
 * attack by as long as the device stays switched on. So everything here
 * ages: a conversation nobody has heard for two minutes leaves the table,
 * and each piece of evidence is forgotten two minutes after it was last
 * seen (ph_settle).
 *
 * AN ABSENCE IS ONLY EVIDENCE WHILE SOMEBODY WAS LISTENING. Two of the
 * families are things that did NOT happen: a message 2 that never answered a
 * PMKID, and a client that joined and never sent a frame. On its own turn
 * the lens was at least on the air when it claimed them. Overhearing under
 * another lens it mostly is not: the receiver hops away a fifth of a second
 * after the association, and the lens that holds it may not be taking data
 * frames at all. Billed then, every phone that joins a network while this
 * device is tuned elsewhere is "joined, never used it" - two of those are
 * SUSPECTED, and a cafe at nine in the morning is an attack.
 *
 * So the engine is told what the receiver is really doing (ph_hearing), and:
 *
 *   - what it HEARS counts whenever it is heard - a disconnect followed by a
 *     handshake is that, on any lens's turn;
 *   - what it did NOT hear counts only if the receiver sat on that channel,
 *     taking data frames, from the event until the wait was over. Otherwise
 *     the outcome is UNKNOWN, which is not a finding. Enough unknowns are a
 *     LEAD (PH_NOTE_LEAD): the engine asks for the radio, the lens camps on
 *     the channel, and the next approach is judged by a receiver that is
 *     actually there. */
#define PH_HEAR_NOTHING    0u    /* hopping away, or no data frames: cannot vouch */
#define PH_HEAR_EVERYTHING 0xFFu /* a replay, a test: every channel, all the time */

/* How long a client that has just joined may stay silent before "never used
 * it" is said. A real one answers the handshake (message 2 is a data frame
 * from the client, sent tens of milliseconds after it associates) or asks
 * for an address; even one with the wrong password sends its message 2.
 * Counted only on a receiver that stayed on the channel for all of it. */
#define PH_USE_LISTEN_US 2000000ull /* 2 s */

/* A conversation unheard for this long leaves the table. */
#define PH_PAIR_STALE_US 120000000ull /* 2 min */
/* A piece of evidence is forgotten this long after it was last seen. */
#define PH_EVIDENCE_US   120000000ull /* 2 min */
/* "This network hands out no PMKIDs" is a statement about the message 1s
 * heard lately, in this place - not about everywhere the device has been. */
#define PH_SAMPLE_US     600000000ull /* 10 min */

/* An outcome nobody was listening for is worth asking about for this long. */
#define PH_LEAD_US    30000000ull  /* 30 s  */
/* A turn that confirmed nothing doubles the wait before the next is asked
 * for; one that did puts it back. Half a minute to ten. */
#define PH_ASK_MIN_US 30000000ull  /* 30 s  */
#define PH_ASK_MAX_US 600000000ull /* 10 min */
/* A finding keeps asking for the radio while its evidence is this fresh. */
#define PH_LIVE_US    10000000ull  /* 10 s  */

/* ---- WHAT IS REMEMBERED ABOUT A NETWORK, RATHER THAN A CONVERSATION ------
 *
 * Two things are said by an access point to everybody at once, so there is
 * no conversation to write them on.
 *
 * A DISCONNECT ADDRESSED TO EVERYBODY. It used to arm only the conversations
 * already on the table, and a client that joined an hour ago has none: its
 * row is made by the handshake that follows the disconnect, too late to
 * have been armed by it. A capture driven by a broadcast disconnect - the
 * default of several common tools - therefore read "normal traffic, nothing
 * forcing them". The time of the newest such disconnect is kept per network, and a
 * row made within PH_FORCE_WINDOW_US of it is armed from it, once.
 *
 * AND IT IS ONE DROP, HOWEVER MANY COME BACK. A router restarting its radio
 * says it to everybody and everybody returns: eight handshakes, each tightly
 * after a disconnect, and nothing whatever being collected. Knocking three
 * clients off by name is three acts; this is one. So the cycles that follow
 * one such disconnect are all counted and shown, and share a single drop
 * between them: repetition is the NEXT disconnect, not the next client.
 *
 * PROTECTION SHOWN. A group-addressed disconnect carrying a management MIC
 * says that network runs 802.11w. Kept as one bit for the whole engine, the
 * neighbours' router restarting discounted forced captures on every network
 * in earshot for ten minutes - including the ones with no protection at
 * all. The discount belongs to the network that showed it.
 *
 * Both tables are small because both are about the last few seconds or the
 * last few networks; when one is full the entry heard longest ago makes
 * way. */
#define PH_MAX_NETS 8

typedef struct {
    uint8_t bssid[6];
    uint64_t us; /* when it was last heard saying so */
} ph_net_t;

typedef enum {
    PH_BAND_QUIET = 0,      /*  0-19  nothing that looks like collection   */
    PH_BAND_HANDSHAKES,     /* 20-44  handshakes seen, all explainable     */
    PH_BAND_SUSPECTED,      /* 45-69  a forced cycle, or an unfinished PMKID */
    PH_BAND_HARVEST_LIKELY, /* 70-100 repetition or breadth: a collector   */
    PH_BAND_COUNT,
} ph_band_t;

/* Evidence families. As everywhere in Pharos, the top band needs more than
 * one of these - a single family, however loud, cannot raise the alarm. */
#define PH_FAM_FORCED  (1u << 0) /* disconnect, then handshake, tightly    */
#define PH_FAM_PMKID   (1u << 1) /* PMKID solicited and never completed    */
#define PH_FAM_REPEAT  (1u << 2) /* the same victim forced again and again */
#define PH_FAM_BREADTH (1u << 3) /* several victims, same pattern          */
/* ASSOCIATED, TOOK WHAT IT CAME FOR, AND LEFT.
 *
 * hcxdumptool's primary PMKID vector is simply to CONNECT to the access point
 * - the AP hands out a PMKID in message 1 and the tool walks away. Watching
 * for that message 1 means watching for a single brief DATA frame, which is
 * exactly what this lens spent a whole live attack failing to catch.
 *
 * The association request is a MANAGEMENT frame. It is never encrypted, it is
 * always delivered to a sniffer, and no PMKID attack can skip it. Watching the
 * approach instead of the payload is both easier and harder to evade.
 *
 * A real client associates and then USES the network. A harvester associates
 * and is never heard from again. */
#define PH_FAM_TOUCH_GO (1u << 4)

/* ONE RADIO ACROSS MANY NETWORKS.
 *
 * Deliberately its own family rather than a bonus on TOUCH_GO, and the
 * distinction is not bookkeeping. "An approach went nowhere" is a fact about
 * the OUTCOME of one association; "one address approached six networks" is a
 * fact about the BREADTH of the targeting. They can occur independently, they
 * fail independently, and the honesty cap - one family, however loud, cannot
 * reach HARVEST LIKELY - is only meaningful if the families are actually
 * separate arguments.
 *
 * Folded into TOUCH_GO the bonus was computed and then capped away, so a
 * collector walking a street scored exactly the same as a cafe full of phones.
 * Separated, the collector has two arguments and the cafe still has one. */
#define PH_FAM_REACH   (1u << 5)

#define PH_NOTE_THIN_SWEEP  (1u << 0) /* hopping: cycles are easily missed */
#define PH_NOTE_DROPS       (1u << 1) /* the ingest ring lost frames       */
#define PH_NOTE_MFP         (1u << 2) /* 802.11w seen on a forced network  */
#define PH_NOTE_FULL        (1u << 3) /* more conversations than we track  */
#define PH_NOTE_PROTECTED   (1u << 4) /* M3/M4 are encrypted; we see 1 & 2 */
/* THIS NETWORK DOES NOT APPEAR TO HAND OUT PMKIDs.
 *
 * A zero on the PMKID row meant two completely different things and looked
 * identical: "nothing has happened yet" and "this network is not vulnerable to
 * the clientless attack at all". The second is a security FINDING and was
 * being displayed as a blank.
 *
 * There is no honest way to read this off a beacon - PMKID caching is not
 * advertised in the RSN element, and opportunistic key caching is not
 * advertised anywhere. So it is measured instead: after enough message-1
 * frames have gone by carrying no PMKID, the absence is worth reporting. The
 * claim is only as strong as the sample, which is why it needs one. */
#define PH_NOTE_NO_PMKID    (1u << 5)
/* SOMETHING WAS OVERHEARD THAT ONLY A RECEIVER ON THAT CHANNEL CAN JUDGE.
 * Not a finding and it scores nothing: an approach, or a PMKID request,
 * whose outcome nobody was listening for. See "LISTENING ALL THE TIME". */
#define PH_NOTE_LEAD        (1u << 6)

/* How many message 1s must pass before their silence means something. */
#define PH_PMKID_SAMPLE 3u

typedef struct {
    uint16_t dwell_permil; /* how much of the band this sweep heard     */
    uint16_t yield_permil; /* how much of the offered traffic survived  */
    bool mfp_required;     /* the network under discussion requires 11w */
    /* The clock ph_observe() is given. It dates the lead and the request for
     * the radio; 0 (the older callers) means "do not age anything here". */
    uint64_t now_us;
} ph_context_t;

/* What became of an approach (an association request). */
typedef enum {
    PH_APPROACH_NONE = 0,
    PH_APPROACH_WAITING, /* just heard; the client has not had time to speak */
    PH_APPROACH_USED,    /* a data frame from the client followed            */
    PH_APPROACH_UNUSED,  /* listened for PH_USE_LISTEN_US: not one frame     */
    PH_APPROACH_UNKNOWN, /* the receiver was not there to hear what followed */
} ph_approach_t;

/* One access-point/client conversation. */
typedef struct {
    uint8_t bssid[6];
    uint8_t client[6];
    bool in_use;

    uint32_t deauths;   /* disconnects seen either way        */
    uint32_t m1, m2;    /* handshake messages seen            */
    uint32_t forced;    /* handshakes tightly following one   */
    uint32_t pmkid_req; /* message 1 carrying a PMKID         */
    uint32_t pmkid_orphan; /* ... that no message 2 answered  */

    uint64_t last_deauth_us;
    uint64_t last_forced_us; /* the previous forced cycle, for the burst rule */
    /* Separate from the timestamp above, because 0 is a perfectly good time:
     * a disconnect in the first microsecond of a sweep must arm the window
     * like any other. Using the timestamp itself as the sentinel silently
     * dropped exactly that case. */
    bool deauth_armed;
    /* The disconnect that armed this row was addressed to everybody, and
     * how many of the cycles above merely share such a disconnect with a
     * client that came back before this one. See PH_MAX_NETS. */
    bool armed_by_all;
    /* ...or was sent in the access point's name to this client, and not by
     * the client as it left. See arm_from_sibling(). */
    bool armed_by_ap;
    uint32_t forced_shared;
    uint64_t last_m1_us;
    /* Message 1s in a row with no disconnect and no message 3 between them,
     * and when that last reached PH_FAILING_RUN. See PH_FAILING_RUN. */
    uint8_t m1_run;
    uint64_t failing_us;
    /* How many of `forced` are of a client since seen to hold the key:
     * what a run of message 1s may not take back. See key_fits(). */
    uint32_t proven;
    bool m1_pending_pmkid; /* an unanswered PMKID is outstanding */

    /* The approach, and whether anything came of it. See PH_FAM_TOUCH_GO. */
    uint32_t assoc_req;
    uint8_t approach;  /* ph_approach_t */
    uint64_t assoc_us; /* the newest association request */

    /* Where and when this conversation was last heard: the channel the
     * receiver was on, which is the one to camp on, and the stamp that ages
     * the row out of the table. */
    uint8_t channel;
    uint64_t last_us;

    uint64_t last_orphan_us; /* the newest unanswered PMKID, for ageing  */
    /* A PMKID request whose answer nobody was listening for. A lead. */
    bool m1_unknown;
    uint64_t m1_unknown_us;
    /* A disconnect, then the client asking to join again within
     * PH_FORCE_WINDOW_US: what a forced reconnect looks like to a receiver
     * that is not being given data frames, so cannot see the handshake that
     * follows. Scores nothing; two of them are a lead. */
    uint32_t rejoin;
    uint64_t last_rejoin_us;

    /* HAVE WE EVER HEARD THIS CLIENT SPEAK?
     *
     * Message 1 comes from the access point and message 2 from the client, and
     * this device has one antenna. An access point across the room arrives at
     * -40 dBm; the phone it is talking to may be in a pocket, behind a wall,
     * or simply quieter. Hearing M1 and not M2 is therefore the ORDINARY case
     * for a passive receiver, not a remarkable one.
     *
     * Without this the engine read "no message 2" as "the handshake was
     * abandoned", which is absence of evidence dressed up as evidence of
     * absence - and scored a single ordinary roam at 46/96, SUSPECTED. It
     * accused a quiet network of being under attack.
     *
     * So an unanswered request only counts against somebody we can actually
     * hear. Zero frames from this client means the silence is ours, not
     * theirs.
     *
     * ON THE ROW, as well as in the table below. The table is two dozen
     * addresses and every radio that speaks takes a place in it; in a busy
     * room it turns over in a second or two. The client that matters most
     * is the one that asked to join and then said nothing - which is
     * exactly the one that never speaks again to be put back. The row
     * cannot be taken while a question is open on it, so the answer to
     * "have we heard them" is kept where the question is. */
    bool client_heard;
} ph_pair_t;

/* Clients we have actually heard TRANSMIT.
 *
 * Kept beside the pairs as well as on them, because a client's ordinary
 * traffic usually arrives BEFORE its handshake - so a flag on the pair
 * alone is written only if the frames happen to come in the luckier order,
 * and the first version of this silently counted nothing at all. A row
 * takes its answer from here when it is made, and keeps its own from then
 * on (ph_pair_t.client_heard). */
#define PH_MAX_HEARD 24

typedef struct {
    ph_pair_t pairs[PH_MAX_PAIRS];
    unsigned n;

    uint8_t heard[PH_MAX_HEARD][6];
    uint8_t heard_next; /* round-robin slot when the table is full */
    unsigned heard_n;

    uint32_t m1_total, m1_pmkid; /* the PMKID sample, see PH_NOTE_NO_PMKID */
    bool full;
    /* COUNTS OF "LATELY", NOT OF "EVER". Each is kept as this period and
     * the one before, and the periods roll: a room with one ordinary
     * handshake a minute kept the old single counters alive for ever, and
     * the face read "handshakes seen 400" by the evening. Handshakes are
     * counted over two to four minutes, the PMKID sample over ten to
     * twenty. */
    uint32_t handshakes;  /* message 1s, this period            */
    uint32_t handshakes_prev;
    uint64_t hs_period_us;
    uint32_t m1_total_prev, m1_pmkid_prev;
    uint64_t sample_period_us;
    uint32_t deauths;     /* total                             */

    /* See PH_MAX_NETS: the newest disconnect addressed to everybody, and
     * the newest sign of 802.11w, per network. `all_claimed` says a
     * handshake has already followed the latest of the former. */
    ph_net_t all_off[PH_MAX_NETS];
    unsigned all_off_n;
    bool all_claimed;
    ph_net_t mfp[PH_MAX_NETS];
    unsigned mfp_n;
    /* What each network's own beacons say of 802.11w: that it can, that it
     * requires it, that it does not. See net_protected(). */
    ph_net_t mfp_can[PH_MAX_NETS];
    unsigned mfp_can_n;
    ph_net_t mfp_req[PH_MAX_NETS];
    unsigned mfp_req_n;
    ph_net_t mfp_not[PH_MAX_NETS];
    unsigned mfp_not_n;

    /* What the receiver is doing - see ph_hearing(). */
    uint8_t listen_ch;
    uint64_t listen_since_us;

    uint64_t last_hs_us;  /* newest message 1: ages `handshakes`      */

    /* Asking for the radio - see ph_turn_granted(). */
    uint64_t ask_next_us;
    uint64_t ask_backoff_us;
    bool paid; /* something was confirmed since the last turn was granted */
} ph_state_t;

typedef struct {
    uint8_t score;
    uint8_t raw_score;
    uint8_t ceiling;
    uint8_t families; /* PH_FAM_* bitmap    */
    uint8_t notes;    /* PH_NOTE_* bitmap   */
    ph_band_t band;

    /* Every handshake that tightly followed a disconnect. The forced
     * family is counted in DROPS, which is fewer when one disconnect was
     * addressed to everybody: see PH_MAX_NETS. */
    uint32_t forced_cycles;  /* deauth-then-handshake pairs      */
    uint32_t pmkid_orphans;  /* solicited, never completed       */
    /* HOW MANY DIFFERENT NETWORKS THE BUSIEST SINGLE RADIO APPROACHED.
     *
     * touch_and_go counts PAIRS, and a pair count cannot tell one radio that
     * approached twenty networks from twenty phones that each approached one.
     * The first is hcxdumptool walking a street collecting PMKIDs; the second
     * is a Tuesday in a cafe.
     *
     * A client associates with the network it belongs to. It does not shop.
     * So the widest reach of any single station address is the clientless
     * collector's own fingerprint, and unlike the deauth families it needs no
     * disconnect to have happened at all - which is exactly the case the rest
     * of this engine was blind to, because `victims` only counts pairs where
     * a forced cycle occurred. */
    uint8_t widest_reach;
    uint8_t reach_client[6];

    uint32_t m1_seen;        /* message 1s, whatever they carried */
    uint32_t m1_with_pmkid;  /* ...of which carried a PMKID       */
    uint32_t assoc_reqs;     /* association attempts seen        */
    uint32_t touch_and_go;   /* ...that never carried any data   */
    /* ...and those whose outcome nobody was listening for. Not evidence. */
    uint32_t approaches_unknown;
    uint32_t rejoins;        /* disconnect, then asked to join again */
    uint32_t failing_joins;  /* conversations whose handshake keeps failing */

    /* The newest thing that scored, and the channel it was heard on. */
    uint64_t evidence_us;
    uint8_t evidence_channel;
    /* THE ENGINE WANTS THE RADIO, on `want_channel`: a lead to judge, or a
     * finding still in progress that only a camped receiver can confirm.
     * False while the receiver is already sitting there. */
    bool ask_turn;
    uint8_t want_channel;
    uint32_t victims;        /* distinct clients showing forcing */
    uint32_t handshakes;     /* total handshakes observed        */

    uint8_t worst_client[6]; /* the most-forced client, if any   */
    uint8_t worst_bssid[6];
    const char *headline;
} ph_verdict_t;

void ph_reset(ph_state_t *s);

/* Feed one frame. Deauthentication/disassociation and EAPOL-Key messages are
 * the only things that matter; everything else is ignored cheaply. */
void ph_observe(ph_state_t *s, const pharos_ev_dot11_t *f, uint64_t t_us);

/* A sweep ended without the outstanding PMKID request ever being answered.
 * Call before evaluating so an unfinished solicitation is counted as one.
 *
 * `now_us` is what makes "unanswered" mean anything: a solicitation younger
 * than PH_PMKID_GRACE_US is left outstanding rather than orphaned, because the
 * client has not had time to reply yet. Pass the same clock ph_observe() is
 * given. */
void ph_settle(ph_state_t *s, uint64_t now_us);

/* WHAT THE RECEIVER IS DOING, so an absence can be told from a gap.
 *
 * `channel` is the one channel the receiver is on with data frames being
 * delivered, and `since_us` when it arrived there; PH_HEAR_NOTHING when no
 * data frames are coming at all. Call it before every ph_settle(): a hop is
 * a new arrival even when it returns to the same channel, and that is how
 * the engine knows a wait was interrupted. Until the first call the engine
 * assumes it hears nothing, and bills no absence. */
void ph_hearing(ph_state_t *s, uint8_t channel, uint64_t since_us);

/* The lens was handed the radio because ph_verdict_t.ask_turn asked for it.
 * Sets the wait before the next request: PH_ASK_MIN_US after a turn that
 * confirmed something, doubling to PH_ASK_MAX_US while turns confirm
 * nothing. */
void ph_turn_granted(ph_state_t *s, uint64_t now_us);

void ph_evaluate(const ph_state_t *s, const ph_context_t *ctx, ph_verdict_t *out);

uint8_t ph_ceiling(const ph_context_t *ctx);
const char *ph_band_name(ph_band_t b);
const char *ph_band_advice(ph_band_t b);
const char *ph_family_name(unsigned family_bit);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_HARVEST_H */

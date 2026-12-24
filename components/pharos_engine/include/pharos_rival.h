/* Pharos - Rival: the other operator's hardware, announcing itself
 *
 * Every other lens in this project looks for an ATTACK. This one looks for the
 * TOOLS, because a defender walking a site wants to know what capability is in
 * the room before anything has been done with it - and because most of this
 * hardware cannot help introducing itself.
 *
 * ---------------------------------------------------------------------------
 * THE WORD THIS LENS REFUSES TO USE IS "HOSTILE"
 *
 * A Flipper Zero in a room is not an attack. It is a tool, sold openly, and
 * the person carrying it is far more likely to be a hobbyist, a locksmith or
 * another security engineer than a thief. The same is true of an ESP32 on a
 * desk and of a laptop running airodump.
 *
 * So Rival reports PRESENCE and CAPABILITY, never intent. The bands are about
 * how much capability is in the room and whether any of it is actually being
 * USED - which is a different question, and the only one where this lens is
 * entitled to raise its voice. A tool sitting idle scores; a tool sitting idle
 * does not alarm.
 *
 * ---------------------------------------------------------------------------
 * WHAT IT CAN AND CANNOT SEE
 *
 * BLE and 2.4 GHz Wi-Fi management frames, which is what this silicon has.
 * That covers a great deal - most of this hardware advertises over BLE, and
 * the Wi-Fi tools announce themselves in beacons - but it explicitly does NOT
 * cover:
 *
 *   - Bluetooth Classic. The ESP32-S3 has no BR/EDR radio at all.
 *   - Sub-GHz, NFC, infrared, iButton. A Flipper's most interesting radios are
 *     ones this device cannot hear. Rival sees the Flipper's Bluetooth and
 *     nothing else it does.
 *   - Anything switched off, or in a bag, or not transmitting.
 *
 * An empty Rival screen means "nothing announced itself to this receiver",
 * which is a much smaller claim than "there is nothing here", and the lens
 * says so rather than letting the operator infer otherwise.
 */
#ifndef PHAROS_RIVAL_H
#define PHAROS_RIVAL_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PR_MAX_SIGHTINGS 24
#define PR_NAME_MAX      24

/* What kind of hardware announced itself.
 *
 * Ordered by how much capability it implies, because the headline picks the
 * most capable thing in the room and "most capable" needs a defined order. */
typedef enum {
    PRV_KIND_NONE = 0,
    PRV_KIND_SERIAL_BRIDGE,  /* JDY / AT-09 / HM-10 - a radio on a UART   */
    PRV_KIND_DEV_BOARD,      /* an ESP32 or similar advertising a default */
    PRV_KIND_DEAUTHER,       /* a board whose NAME announces the attack   */
    PRV_KIND_PWNAGOTCHI,     /* handshake collector, announces in beacons */
    PRV_KIND_ROGUE_AP,       /* a dev board offering an OPEN network      */
    PRV_KIND_IMPLANT,        /* a cable or plug with a radio hidden in it */
    PRV_KIND_PINEAPPLE,      /* a rogue-AP appliance's default network    */
    PRV_KIND_FLIPPER,        /* Flipper Zero, over Bluetooth              */
    PRV_KIND_COUNT,
} prv_kind_t;

/* Which evidence families are speaking. Presence alone is deliberately not
 * enough to alarm; see the caps below. */
#define PRV_FAM_PRESENT  (1u << 0) /* a tool is here                      */
#define PRV_FAM_CAPABLE  (1u << 1) /* and it is a highly capable one      */
#define PRV_FAM_ACTIVE   (1u << 2) /* and something is being DONE with it */
#define PRV_FAM_ONE_RADIO (1u << 3) /* many addresses, one signal level    */

#define PRV_NOTE_BREDR_BLIND (1u << 0) /* classic Bluetooth is invisible  */
#define PRV_NOTE_SUBGHZ_BLIND (1u << 1)/* a Flipper's other radios too    */
#define PRV_NOTE_FULL        (1u << 2) /* more devices than the table holds */
#define PRV_NOTE_SPAM        (1u << 3) /* raw advertisement flood in view   */
#define PRV_NOTE_PAIR_SPAM   (1u << 4) /* pairing-popup spam specifically   */
#define PRV_NOTE_COHERENT    (1u << 5) /* one radio behind many addresses   */
#define PRV_NOTE_MANY_NAMES  (1u << 6) /* ...and it is wearing several      */

/* NAMES CANNOT BE TRUSTED WHILE A FLOOD IS RUNNING.
 *
 * Rival identifies hardware by the name it announces, and during a rotation
 * flood the names are chosen by the attacker. One of the four this firmware
 * was measured against is literally "Flipper" - so the lens reported "Flipper
 * Zero present, 245 addresses" while the operator's actual Flipper, renamed
 * r3gen, was not advertising its own identity at all.
 *
 * That is the worst shape of error available here: a confident, specific,
 * WRONG identification, produced by the very attack it was looking at. The
 * flood can make this device say anything it likes.
 *
 * So an identification assembled from a flood is reported as the flood, and
 * the operator is told the names in view are attacker-controlled. */
/* A room too busy for the coherence test to mean anything. Reported rather
 * than silently dropped: "I am not answering that question here" is a
 * different statement from "I looked and there was nothing". */
#define PRV_NOTE_CROWDED   (1u << 8)

#define PRV_NOTE_NAMES_FORGED (1u << 7)

/* DEBRIS IS AN IDENTIFICATION WITH NOTHING STEADY BEHIND IT.
 *
 * The first attempt at this discarded any identification carrying more than a
 * dozen addresses, and a test caught it immediately: Rival aggregates by KIND,
 * so a REAL Flipper advertising steadily alongside a flood of spoofed
 * "Flipper" names is ONE record holding both. Suppressing on address count
 * threw the genuine device away with the debris - which would have been a
 * worse bug than the one being fixed, and silent.
 *
 * The discriminator is the ratio instead. A rotation flood draws a fresh
 * address per advertisement, so its sightings and its address count are
 * nearly equal. A device that is actually there keeps an address and is heard
 * from it repeatedly, so its sightings far exceed its addresses - and it
 * survives however much spoofed traffic is piled on top of it.
 *
 * Measured: the operator's real Flipper was NOT advertising at all, so every
 * "Flipper" sighting was spam - 245 sightings across 244 addresses, ratio 1.0.
 * The test fixture's genuine device sits at 2.2. */
#define PRV_STEADY_NUM 3  /* debris when sightings * 2 < addresses * 3, */
#define PRV_STEADY_DEN 2  /* i.e. fewer than 1.5 sightings per address  */

/* PAIRING-POPUP SPAM, WHICH IS THE ONE ATTACK THAT NAMES ITSELF.
 *
 * The trick every one of these tools ships with - Flipper, Marauder, the
 * Android apps - is to broadcast the advertisements a phone treats as "a new
 * accessory is nearby", over and over, so the target's screen fills with
 * pairing dialogs. Apple's Nearby Action (company 0x004C, type 0x0F) and
 * Proximity Pairing (type 0x07) are the payloads; Google Fast Pair (service
 * 0xFE2C) is the Android equivalent.
 *
 * The advertisements themselves are ORDINARY - a real pair of AirPods sends
 * the same kind. What makes it an attack is the DIVERSITY: a genuine room has
 * a few accessories each advertising the one model they are, while a spammer
 * cycles through dozens of model and action codes from rotating addresses in
 * seconds. So the test is how many distinct model bytes appear, not how many
 * advertisements do - which is also why it does not fire in an airport. */
/* ...AND WHO SENT EACH ONE. Counting the models in the room was not that
 * test: six people wearing six different kinds of earbud are six models,
 * each repeated all day by the one address that owns it, and that read as
 * spam for as long as they sat there. Headphones out of their case send the
 * same message the tools forge, so the payload cannot separate them; the
 * sender can. A model counts toward the diversity only when its sender did
 * something an accessory does not:
 *
 *   - the address had just been sending a DIFFERENT model (one accessory is
 *     one model for as long as it keeps its address), or
 *   - the address was thrown away: first heard inside the window, used for
 *     under a second (PRV_CHURN_QUIET_US), and silent for as long since.
 *
 * An address that has been in the room longer than the window, repeating
 * its one model, lends that model nothing however many others are near. */
#define PRV_SPAM_MODELS   6  /* distinct model/action codes in the window */
#define PRV_SPAM_ADVS    20  /* ...over at least this many advertisements */
#define PRV_SPAM_WINDOW_US 4000000ull

/* THE SPAM THAT DIVERSITY CANNOT SEE.
 *
 * The model-diversity test above is the right test for the spam that cycles
 * payloads, and it is blind to the spam that does not. Several of the common
 * tools pick ONE payload - the iOS dialog that is most annoying, or the one
 * that crashes a particular version - and repeat it as fast as the radio will
 * go. One model code, thousands of advertisements: diversity says one, and the
 * raw-rate test only fires above sixty a second, so a steady twenty-a-second
 * single-payload flood fell straight between them. That is what "it doesn't
 * detect all the spamming attacks" meant, and it was true.
 *
 * The signal that catches it is IDENTITY, not payload. A real accessory keeps
 * its address for minutes at a time - Apple and Google both rotate on a
 * roughly fifteen-minute schedule - whereas every one of these tools draws a
 * fresh random address for each advertisement, because reusing one lets a
 * phone dismiss it permanently. So: how many DISTINCT addresses were heard
 * carrying a pairing payload in the window? Eight in four seconds is not a
 * room with accessories in it. */
#define PRV_SPAM_ADDRS    8
/* A CROWD AND A FAST FLOOD HAVE TO FIT TOGETHER. An address counts as thrown
 * away once it has been quiet for PRV_CHURN_QUIET_US, so it has to still be
 * here a second later. With 64 slots a room of 48 accessories left sixteen for
 * the spammer: at fifty a second each was pushed out in two thirds of a
 * second, none was ever seen to go quiet, and the attack read QUIET - 0 rooms
 * of 16 in the simulator, 16 of 16 with the same spam at twenty a second. And
 * a hall that did not fit was itself "fresh" each time it was evicted. */
#define PRV_PAIR_ADDR_SLOTS 160

/* ---- A CROWD IS NOT A FLOOD --------------------------------------------
 *
 * The raw-rate test counted DISTINCT ADVERTISERS PER SECOND and called sixty
 * a flood. A hundred and twenty people's phones, watches and earbuds, each
 * advertising once a second into a scan that is open half the time, are
 * sixty distinct advertisers a second, every second, for as long as the
 * lecture lasts. Replayed at a desk the released engine called that an
 * advertisement flood on 180 of 240 judgements - and sixty devices that
 * advertise three times a second did the same, because the per-second list
 * of addresses already counted held thirty-two and every repeat after the
 * thirty-second was counted as another advertiser.
 *
 * What separates the two is not how many addresses a second holds but how
 * many of them were NEVER HEARD BEFORE. The crowd is the same hundred and
 * twenty addresses again and again; a flood draws a new one for every
 * advertisement, because that is the only way it gets past a phone that has
 * already dismissed it. So the engine remembers the addresses it has heard
 * - as two generations of a hashed bit set, never the addresses themselves -
 * and the rate that is judged is addresses HEARD FOR THE FIRST TIME, per
 * second heard. A room it has listened to for a few seconds reads close to
 * nought however full it is; a flood reads what it always read.
 *
 * An address stays known for one to two PRV_KNOWN_GEN_US after it was last
 * heard, on the hearing clock. The set is NOT emptied when a turn begins:
 * the people in the room did not arrive with the turn.
 *
 * What this does not solve, said plainly: sixty addresses nobody has heard
 * arriving inside one second is still called a flood, and walking into a
 * full hall can be that for the second it takes to hear them. It is a single
 * reading that ages out with the window, where it used to be the standing
 * verdict of every busy room. */
#define PRV_KNOWN_BITS   16384u        /* per generation; two hashes each   */
#define PRV_KNOWN_GEN_US 16000000ull   /* how long a generation is filled   */
/* A ROOM IT HAS ONLY JUST STARTED HEARING. At power-on nothing is known, so
 * every address in the room is "new" in the same second and a full room is
 * a flood - the false alarm this firmware has made, and fixed, in three
 * other engines. prv_new_room() says so: for this much heard time the
 * addresses are learned and none is counted. */
#define PRV_NEW_ROOM_US  4000000ull

/* ---- AND THE SPAM THAT VARIES NEITHER PAYLOAD NOR ADDRESS -------------
 *
 * Both tests above are DIVERSITY tests: how many models, or how many
 * addresses. An iOS-targeted flood measured on hardware satisfied neither -
 * three action codes from a single address - and was scored QUIET.
 *
 * It was, at the same moment, sending eighty-eight popup-triggering
 * advertisements in a four-second window. Twenty-two a second.
 *
 * Volume is weak evidence for most of what this device looks at, because busy
 * rooms are busy. It is not weak here, and the reason is worth stating: an
 * Apple Continuity advertisement of type 0x0F or 0x07 exists to raise a
 * DIALOG on a stranger's phone. Twenty-two a second is not a chatty
 * accessory, it is the attack itself - the volume IS the mechanism. A real
 * accessory bursts briefly when a case opens and then stops; it does not
 * sustain this across a whole window.
 *
 * MEASURED PER ADDRESS, AND THAT PART IS LOAD-BEARING.
 *
 * A first attempt tested the total rate and a standing test caught it: three
 * headphones in a cafe, each advertising the one model it actually is as
 * often as it likes, also produce ninety advertisements in four seconds. That
 * room is not an attack, and calling it one is how an operator learns to
 * ignore the screen.
 *
 * Both ends of the distribution are suspicious and the middle is not. Many
 * addresses is rotation (the test above). One address hammering is a single
 * radio raising dialogs as fast as it can. Three addresses at thirty each is
 * three accessories. So the number that matters is the busiest SINGLE
 * address: thirty in the cafe, eighty-eight in the measured attack. */
#define PRV_SPAM_PAIR_RATE 60  /* pairing payloads from ONE address */

/* ---- LISTENING A FIFTH AS MUCH, FOR FIVE TIMES AS LONG -----------------
 *
 * Every spam test in this file is a count inside a window - twenty pairing
 * payloads in four seconds, sixty new addresses in one, fourteen addresses
 * at one signal level in six - and every one of those numbers was measured
 * with this lens holding the radio and its own scan running (30 ms in every
 * 60). Rival now also overhears Bluetooth while other detectors hold the
 * radio, through an observer that listens 10 ms in every 100 (87 since
 * v4.8.0): a fifth as much. Counted against the same wall-clock windows, a flood has to be five
 * times faster to be called - twenty rotating pairing payloads a second,
 * which is what the common tools send, lands four in the window instead of
 * twenty and was scored QUIET.
 *
 * Dividing the thresholds by five is the wrong repair. Four advertisements
 * are not twenty: the diversity tests (six models, eight fresh addresses)
 * exist to separate a spammer from a room of real accessories, and at a
 * fifth of the sample a cafe and an attack overlap. A threshold that had to
 * be earned in a cafe would be given away.
 *
 * So the thresholds stay and the CLOCK changes. The spam windows are
 * measured in time actually heard: one second of the lens's own scan is one
 * second, one second of the background observer is a fifth of one. Four
 * seconds of evidence is still four seconds of evidence - it takes twenty on
 * the wall to collect in the background and four on Rival's turn, and a
 * window that began under one and ends under the other is the same window.
 * In heard time the stream of advertisements is statistically the one every
 * number above was tuned on, so nothing has to be re-tuned and no fixture
 * that holds on a turn can fail in the background.
 *
 * What it costs is said plainly: in the background a slow flood is called
 * within about twenty seconds instead of four. It used to be let go about
 * as much later as well, and that was a fault of its own: see
 * PRV_LET_GO_US. The lens tells the engine how much it is hearing (prv_hearing); an
 * engine that is never told runs on the wall clock exactly as before.
 *
 * The clock never runs slower than PRV_HEAR_MIN: below that the windows
 * would be minutes long and a finding would outlive its cause. A thinner
 * duty than that is simply heard less - a miss, never a false alarm. */
#define PRV_HEAR_FULL 1000u /* the lens's own scan: what the numbers mean */
#define PRV_HEAR_MIN   100u /* never slower than a tenth                  */

/* ---- AND WHAT IS OVERHEARD IS A LEAD: THE TURN IS THE JUDGE -------------
 *
 * Heard time makes a still room read the same through either scan. It does
 * not make a MOVING one read the same, because the world keeps wall time.
 * Walk through a concourse and new headphones come into range every second;
 * through the lens's own scan each is heard a dozen times in its first
 * second and is plainly a device, but through a tenth of the air twenty
 * seconds of strangers fold into one four-second window, each heard once
 * or twice - which is exactly what address churn looks like. Every
 * diversity test here (models, fresh addresses, addresses at one level) is
 * open to that, and no threshold separates it.
 *
 * So evidence gathered while only overhearing can do two things and no
 * more:
 *
 *   ASK    Unconfirmed, it is a lead (PRV_NOTE_LEAD): the verdict shows
 *          only what is present, and `ask_turn` asks the ring for the
 *          radio. The turn starts its spam windows EMPTY and judges on its
 *          own scan alone - the numbers above, measured the way they were
 *          tuned.
 *   KEEP   Once a turn has called it, what is overheard keeps the finding
 *          standing between turns (PRV_NOTE_SUSTAINED) for as long as it
 *          goes on being heard, and every later turn judges it again. A
 *          full turn that does not see it ends it, and so does a full
 *          window of a turn that goes on (a lens opened by hand). So does
 *          PRV_SUSTAIN_GRACE_US of heard time with the windows empty - and
 *          not one judgement with them empty, which is what it was at
 *          first: a tenth of the air is heard in bursts, and on the board a
 *          steady attack lost its finding for a moment, became a lead
 *          again, and took the radio a second time to be told what it had
 *          already been told.
 *
 * The first lead is acted on at once. One that a turn does not bear out
 * makes the next wait - PRV_LEAD_GAP_US after that turn, doubling each time
 * to PRV_LEAD_GAP_MAX_US - so a crowd costs a five-second look every few
 * minutes and never an alarm.
 *
 * An engine never given a turn (prv_turn_begin) is not judged this way at
 * all: its verdict is what the windows say, exactly as before. */
#define PRV_NOTE_LEAD      (1u << 9)  /* overheard; not yet judged on a turn */
#define PRV_NOTE_SUSTAINED (1u << 10) /* judged on a turn, kept by overhearing */
#define PRV_SUSTAIN_GRACE_US  2000000ull /* heard time, not wall time */
#define PRV_LEAD_GAP_US      30000000ull
#define PRV_LEAD_GAP_MAX_US 600000000ull

/* ---- ASKING SOONER THAN A LEAD CAN ------------------------------------
 *
 * A lead is the full test passed on overheard evidence, and through a tenth
 * of the air that takes long: nine to eighteen seconds on the board, for
 * an attack a turn then recognised in two. But asking costs a five-second
 * look and nothing else, so it does not need the evidence an alarm does.
 *
 * A HINT is a few addresses nobody has heard before, within a few seconds,
 * most of them at one signal level; or one address changing what it claims to be. It
 * is not shown, scored or called anything. It asks for the turn, and the
 * turn judges as it always did. A hint that comes to nothing makes the next
 * one wait, on a clock of its own: a crowd that wears hints out has not
 * made a real lead wait a second longer. */
#define PRV_HINT_ADDRS      4

/* ---- LETTING GO ON THE WORLD'S CLOCK -----------------------------------
 *
 * Heard time is the right clock for COLLECTING evidence and the wrong one
 * for noticing that it has stopped. Four seconds of evidence overheard
 * through a quarter of a scan is seventeen on the wall, and it is as long
 * again in draining: found by the owner on the device, 2026-12-23, spam that
 * had stopped went on being IN USE for most of a minute, with the ring's
 * clock of hostile advertisements still being wound, and a second run
 * started inside that minute was the first one, still going on, already
 * told. Played at a desk: a pause under ten seconds never announced, twenty
 * seconds one time in four, forty-five and over always.
 *
 * An attack does not stop being heard a little. Its advertisements are of a
 * kind no settled room sends - an address nobody has heard before, or one
 * address changing what it claims to be: a TELL, the same two acts a hint is
 * made of - and through a tenth of the air a tool that sends twenty a second
 * is still heard twice a second. So while the engine is only overhearing, a
 * finding that tells have been feeding is over once PRV_LET_GO_US of
 * LISTENING has passed without two of them. The windows are emptied then, as
 * a turn empties them: what they hold is an echo, and an echo with one
 * stranger added to it must not be a lead.
 *
 * LISTENING, not the wall: the clock prv_listen() advances, which stops
 * while nothing is scanning. A gap in hearing is not an ending (the radio
 * was elsewhere); silence heard with the scan open is.
 *
 * What it leaves alone, said plainly:
 *   - A finding on the lens's own turn, in effect: its windows are already
 *     wall time and have emptied before eight seconds are up.
 *   - One address hammering one payload (PRV_SPAM_PAIR_RATE). It draws no
 *     new address and changes nothing, so it has no tell; it is let go as
 *     before, by the windows.
 *   - A concourse, where strangers arrive all the time: tells never stop,
 *     so nothing is let go early. Not worse than it was.
 *   - An engine never told that it is listening. Nothing changes for it.
 *
 * Eight seconds: a tool heard twice a second leaves a gap that long about
 * once in ten million; one heard once a second, once in three thousand. */
#define PRV_LET_GO_US 8000000ull /* listening time, which is wall time */

/* ---- A LEAD THE ROOM HAS NOT WORN OUT ----------------------------------
 *
 * A lead that a look does not bear out makes the next one wait, and that is
 * what keeps a crowd from costing a look every few seconds. But it made
 * EVERY lead wait, and a crowd raises leads all day: in a concourse eight
 * minutes old the wait had grown to minutes, real spam raised a lead inside
 * it and waited with the rest. Twenty seconds of it at twenty prompts a
 * second was called 4 times in 12; forty seconds, 7 in 12, twenty-one
 * seconds in.
 *
 * The two leads were not alike. The crowd's had three accessory models in
 * its window, the three it had had all morning. The spam's had sixteen. No
 * other count told them apart - addresses, new ones a second, how many sat
 * at one signal level all overlap, because people walking through are
 * address churn by every count there is - but what a room is WEARING is a
 * fact about the room, steady from minute to minute, and a tool that
 * rotates its payload cannot help adding to it.
 *
 * So the engine keeps what the room wears: the most pairing models its
 * windows showed in the last window it overheard, or on the last look
 * that found nothing, whichever is the later. A lead with PRV_KEEN_MODELS
 * more than what the room wears is KEEN, and a keen lead does not wait for
 * the crowd's lead to be forgiven.
 *
 * It is still only a lead. It asks; the turn judges, as ever.
 *
 * What the room wears is learned from two places and not from a third:
 *   - windows nobody had cause to doubt: a judgement that was not keen;
 *   - a look that found nothing: what its own windows showed is the room,
 *     seen properly, with nothing wrong in it;
 *   - NOT from a keen lead that is free to ask. If the look it is sent
 *     after comes too late, what it showed must not become the room: the
 *     next run would be no news, and start, stop, start again is where all
 *     of this began.
 *
 * And it has a wait of its own, for the crowd that really is varied, or
 * has just arrived: a keen look that finds nothing makes the next keen
 * lead wait PRV_KEEN_GAP_US, doubling. Inside that wait what the windows
 * show IS learned, since a look has just said it is only the room; so a
 * varied crowd costs a look or two and is then known.
 *
 * The first wait is shorter than a window of the room on purpose. A window
 * is PRV_SPAM_WINDOW_US of HEARD time, seventeen seconds on the wall at a
 * quarter of a scan, and one begins again at the end of every look: so a
 * keen lead still there after fifteen seconds gets its second look before
 * what it shows can be taken for the room. A missed run followed by the
 * real one is caught by that; a varied crowd pays for it once.
 *
 * Tried and taken out, because no room that could be built showed any
 * difference: holding the room's windows shut for a while after an attack
 * is let go, so that its remains are not learned (in 216 runs of start,
 * stop, start in three crowds the second run was announced exactly as
 * often with it as without); and remembering the last four windows of the
 * room, not the last one (crowds of 3 to 24 kinds of accessory, and every
 * kind of spam in them: the same looks and the same calls, run for run);
 * and forgetting the room on prv_new_room(). A window closes seventeen
 * seconds after arriving anywhere, which is forgetting enough; and until
 * it does, somebody who walks INTO an attack is better served by what the
 * last room wore than by nothing.
 *
 * Tried and put back, because a room did show the difference: leaving a
 * look that found nothing out of what the room wears. A crowd that turns
 * varied then costs two looks, not one, and on a passing train, where a
 * look is sometimes wrong (an older fault), three times the false alarms.
 *
 * What it does not do, said plainly:
 *   - Spam that repeats ONE model from many addresses adds one model to
 *     the room, and names with no pairing payload add none. Neither is
 *     keen; both wait as before.
 *   - A room wearing thirteen kinds or more leaves no space above it: the
 *     table holds sixteen. Nothing is keen there.
 *   - A quiet room has no wait to skip. Nothing changes in it. */
#define PRV_KEEN_MODELS      3
#define PRV_KEEN_GAP_US 15000000ull /* after a keen look that found nothing */
#define PRV_HINT_WINDOW_US  5000000ull /* wall time */
#define PRV_HINT_GAP_US   180000000ull /* after a wrong one; doubles */
#define PRV_HINT_SLOTS     12

/* A CHURNED ADDRESS IS ONE THAT WAS DROPPED, NOT ONE THAT IS NEW.
 *
 * "First heard inside the window and heard at most three times" is also
 * every real accessory in a room for the first second after the windows
 * start empty: twelve pairs of earbuds were twelve fresh addresses with one
 * or two sightings each, and that read as address-churn spam for about a
 * second at the start of every turn (measured in a fixture: four of the
 * first eight judgements). What a spammer's addresses have that theirs do
 * not is SILENCE: a real device is heard again within a fraction of a
 * second, a spam address never is. So an address only counts as churned
 * once it has also been quiet this long. It costs a real flood one second
 * of delay and nothing else. */
#define PRV_CHURN_QUIET_US 1000000ull

/* ---- THE SPAM THAT CARRIES NO PAYLOAD WE RECOGNISE -------------------
 *
 * Both tests above need a PAIRING PAYLOAD: one counts distinct model codes,
 * the other counts addresses carrying such a payload. Every published
 * detector surveyed keys on the same thing - the Apple company ID with the
 * proximity-pairing type byte and its model bytes.
 *
 * So a flood that carries neither falls between all of them. Measured on real
 * hardware while a Flipper ran a name-rotation flood: 244 distinct addresses
 * in view, four rotating display names, and "popup models / advs" reading
 * 0/0. The device was looking straight at the attack and scoring it CAPABLE,
 * which means "a tool is present" - not "a tool is being used on you".
 *
 * The fix is to stop reading the payload at all.
 *
 * A radio has a position and a transmit power, and those do not change when
 * it rewrites its address. So a flood of addresses from ONE transmitter
 * arrives in a tight band of signal levels, while a room genuinely full of
 * different accessories does not - they are at different distances, and their
 * levels are spread across tens of dB. That is the whole test, and it works
 * on any payload, including one nobody has catalogued yet.
 *
 * It is the same physical argument attribution uses against a spoofed source
 * MAC (see pharos_attrib.h): the address is written by the attacker, the
 * signal level is written by the world.
 *
 * The window is deliberately narrow. RSSI wanders a few dB on multipath, so
 * anything tighter rejects the true case; anything wider starts absorbing a
 * genuinely busy room. */
#define PRV_COHERE_DB      6   /* how tight the level cluster must be   */
#define PRV_COHERE_ADDRS  14   /* distinct addresses inside that band   */

/* AND HOW MUCH OF THE ROOM THAT BAND HAS TO BE.
 *
 * The count alone was the whole test, and it has a failure mode that only
 * shows up somewhere crowded. Reported from a university: thousands of
 * students, and Rival called it suspicious activity.
 *
 * The reasoning behind the count is sound in a quiet room - one radio wearing
 * many addresses appears at ONE signal level, because it is one transmitter at
 * one distance. In a lecture hall it collapses. Hundreds of phones at roughly
 * similar distances, every one of them randomising its address, will fill any
 * 6 dB band by crowd geometry alone. The test then fires on the population of
 * the room and forces the ACTIVE band, which says "something is being run".
 * Nothing was being run.
 *
 * What actually separates the two is CONCENTRATION. A flood is one radio
 * dominating a sparse background, so its band holds most of everything in
 * view. A crowd is a broad distribution in which every 6 dB slice looks busy
 * and no slice dominates. So the band must be both large ENOUGH and a large
 * SHARE of what is tracked.
 *
 * This is the same shape as the cap in pharos_flood: a dense city is BUSY, not
 * attacked, and volume alone may never reach the alarm band.
 *
 * ...AND THEN THE SAME QUESTION ABOUT STRANGERS ONLY. In a room of fifty
 * phones no radio can be 60% of what is in view, so a flood of rotating names
 * there was never called at any speed. But the fifty have been heard before
 * and a flood's addresses never have (PRV_KNOWN_BITS), so the band is measured
 * a second time against the addresses heard for the first time and only a few
 * times since. A seated crowd adds next to nothing to that count, and people
 * walking past are at every distance.
 *
 * NOT "everybody seldom heard", which was tried first: in a hall of slow
 * advertisers all sitting far away that is most of the hall, at one level, and
 * the false alarms went up by half. And a LARGER share than of the whole room,
 * because strangers passing behind a wall arrive at nearly one level too: at
 * 60% they were called for four times as long as before, at 80% as long. */
#define PRV_COHERE_SHARE  60   /* percent of tracked addresses, minimum  */
#define PRV_STRANGER_SHARE 80  /* percent of the strangers, minimum      */
#define PRV_COHERE_SLOTS  160  /* how many we track at once             */
#define PRV_COHERE_MAX_HITS 3  /* heard more often than this: a device  */
#define PRV_COHERE_WINDOW_US 6000000ull

/* ONE RADIO WEARING SEVERAL NAMES.
 *
 * The second half of the same observation. A real room contains devices that
 * each announce one name; a name-rotation flood is one device announcing
 * several. Three distinct names inside the coherent level cluster is not an
 * accessory drawer. */
#define PRV_COHERE_NAMES   3
#define PRV_NAME_SLOTS     8

/* HOW LONG A FLOOD STAYS SEEN AFTER THE COUNT DIPS.
 *
 * Without this the verdict oscillated on hardware between IN USE 74 and
 * CAPABLE 40 several times a minute, while the attack ran steadily and
 * nothing in the room changed - because the address count wanders across the
 * threshold as entries expire. It is the same fault the acoustic engine had,
 * and it teaches the same lesson: a detector that changes its mind during a
 * steady attack is one its operator stops believing.
 *
 * Latched on entry and held, rather than re-decided every evaluation. */
#define PRV_FLOOD_HOLD_US 8000000ull

/* HOW LONG A DEVICE STAYS ON THE LIST AFTER IT STOPS TRANSMITTING.
 *
 * A Flipper that has been switched off is not in the room, and a lens that
 * goes on reporting it is telling the operator something false - the exact
 * failure this project refuses everywhere else. But dropping it the instant a
 * single advertisement is missed would make the list flicker, because BLE
 * advertisers are intermittent and a passive listener misses plenty.
 *
 * Thirty seconds is long enough to ride out the gaps and short enough that
 * "there is a Flipper here" stops being said within half a minute of it
 * leaving. The row carries how long ago it was last heard, so a fading entry
 * is visible as one rather than presented as current. */
#define PRV_STALE_US 30000000ull

/* ...EXCEPT THAT THIRTY SECONDS IS THE ANSWER TO THE WRONG QUESTION.
 *
 * The window above is sized for the quietest thing this engine can see - a
 * beacon that advertises once every ten seconds needs that much patience or it
 * would flicker in and out of the list. But it was being applied to everything,
 * including a Flipper that had been advertising several times a second, and
 * switching one off then watching the screen keep claiming it for half a minute
 * is a tool that looks broken. It was reported exactly that way: "it took some
 * time to remove the Flipper Zero after I closed it".
 *
 * How long silence has to last before it means something is not a constant. It
 * is a property of the device: silence is only evidence in proportion to how
 * talkative the thing was. So the window is derived from the cadence actually
 * observed - eight missed advertisements' worth - and the constant above
 * becomes what it should always have been, the CEILING for something heard so
 * rarely that no cadence can be measured.
 *
 * A Flipper heard twice a second is dropped about five seconds after it stops.
 * A beacon heard every ten seconds still gets the full thirty. Neither number
 * had to be chosen for the other. */
/* ...AND SILENCE ONLY COUNTS WHILE SOMEBODY WAS LISTENING.
 *
 * The window above is measured against the wall clock, which is right only if
 * this lens is always receiving. It is not. One radio serves every watch, and
 * on the home ring the watchtower hands it round - so while another watch has
 * it, Rival hears nothing at all. After ten seconds of somebody else's turn a
 * Flipper sitting on the desk was declared gone, and the screen said the room
 * was empty while the thing was still in it.
 *
 * That is the same error this engine already refuses elsewhere in a different
 * costume: it was treating an absence of evidence as evidence of absence,
 * having failed to notice it had its ears shut.
 *
 * So staleness is measured on a clock that ONLY ADVANCES WHILE SCANNING. A
 * device is gone when we listened long enough to have heard it and did not. */
#define PRV_SILENCE_MULTIPLE 8ull
#define PRV_STALE_MIN_US 5000000ull /* never twitchier than five seconds */
/* One listen clock per Wi-Fi channel, 1..14; [0] is "any". See
 * prv_listen_wifi(). */
#define PRV_WIFI_CH 15u

/* Presence is capped here. Owning a tool is not an offence, and a lens that
 * alarms on the mere sight of one teaches its operator to ignore it. */
#define PRV_CAP_PRESENCE_ONLY 55

typedef enum {
    PRV_BAND_QUIET = 0,  /*  0-19  nothing announced itself           */
    PRV_BAND_NOTED,      /* 20-39  ordinary hardware in view          */
    PRV_BAND_CAPABLE,    /* 40-59  something genuinely capable is here */
    PRV_BAND_ACTIVE,     /* 60-100 and it is being used               */
    PRV_BAND_COUNT,
} prv_band_t;

/* One PIECE OF HARDWARE, not one address.
 *
 * BLE addresses are not identities and this lens learned that the hard way: a
 * single Flipper running its pairing-spam broadcasts from a fresh random
 * address for every advertisement, so a table keyed on address showed
 * twenty-four Flippers in a room containing one. Counting addresses and
 * calling them devices is the same mistake twice.
 *
 * So a device is a KIND, and `addresses` is how many addresses that kind was
 * heard from - which is not a defect of the measurement, it is a finding.
 * Hardware that rotates its address dozens of times a minute is hardware doing
 * something, and the number says so.
 *
 * The cost is that two genuine Flippers in one room read as one. That is the
 * honest trade: with address randomisation a passive listener CANNOT count
 * them, and reporting "Flipper Zero, 24 addresses" is far less wrong than
 * reporting twenty-four Flippers. */
/* HOW MANY UNITS OF ONE KIND CAN TAKE TURNS BEFORE IT READS AS ROTATION.
 *
 * Over Bluetooth a kind is one row, and `addresses` counts every address
 * not among the last few heard. The last few were four, kept in a ring
 * that forgot in the wrong order: five people with the same tool on one
 * table pushed each other out of it in turn, and five fixed addresses were
 * counted as a new address on almost every advertisement - 378 in thirty
 * seconds. Twelve, and the one heard longest ago is the one forgotten, so
 * a unit that keeps speaking keeps its place.
 *
 * Past twelve units of one kind in range at once the count runs high
 * again. A rotation is not affected either way: an address used once is
 * counted once whatever the size of this. */
#define PRV_RECENT 12u

typedef struct {
    uint8_t addr[6];   /* the most-heard address for this kind */
    prv_kind_t kind;
    char name[PR_NAME_MAX + 1];
    int8_t best_rssi;
    uint32_t sightings;
    uint16_t addresses; /* distinct addresses this kind was heard from */
    /* The last few addresses (as hashes, most recent first), so several
     * fixed-address units of one kind taking turns in the air do not count
     * as a rotation on every frame. See PRV_RECENT. */
    uint32_t recent_h[PRV_RECENT];
    uint8_t recent_n;
    uint64_t first_us, last_us;
    uint64_t last_listen_us; /* the listen clock when last heard */
    uint8_t channel; /* Wi-Fi: where it beacons, 0 = wherever (see prv_listen_wifi) */
    bool ble;      /* seen over Bluetooth rather than Wi-Fi */
    bool in_use;
} prv_device_t;

typedef struct {
    prv_device_t dev[PR_MAX_SIGHTINGS];
    unsigned n;
    bool full;
    /* BLE advertisement spam - the Flipper's signature party trick - shows up
     * as a burst of DISTINCT addresses in a very short window. Counted per
     * second so a busy room and a spam burst can be told apart. */
    uint32_t adv_sec;
    uint32_t adv_distinct[8]; /* per second heard: addresses never heard before */
    /* The addresses already heard, so a repeat is not another advertiser
     * and neither is anybody who was in the room a second ago - see
     * PRV_KNOWN_BITS. Two generations of a hashed bit set; `known_gen` is
     * the one being filled, since `known_gen_us` on the hearing clock. */
    uint32_t known[2][PRV_KNOWN_BITS / 32u];
    uint8_t known_gen;
    uint64_t known_gen_us;
    /* Until this instant on the hearing clock the room is being learned,
     * and nothing in it is counted as new. Zero: never asked to. */
    uint64_t new_room_until_us;
    /* WHICH SECOND EACH SLOT BELONGS TO.
     *
     * Without this the ring only ever cleared the slot it was moving INTO, and
     * it only moved when a new advertisement arrived in a new second. So the
     * moment BLE went quiet the remaining slots kept the burst that filled
     * them, and the peak was read straight out of them for ever - one burst
     * latched a spam alarm that nothing could clear. The pairing counter two
     * fields down already stamped its slots; this one did not. */
    uint32_t adv_slot_sec[8];
    uint8_t adv_slot;

    /* Pairing-popup spam, over a window that ACTUALLY slides.
     *
     * The first version kept one counter and zeroed it every four seconds,
     * which is a tumbling window wearing a sliding window's comment. Against
     * continuous spam it produced a four-second sawtooth: the counters reset,
     * the attack went undetected until they refilled, and the verdict dropped
     * out of IN USE and climbed back in - over and over, while nothing in the
     * room had changed. A detector whose reading oscillates during a steady
     * attack teaches its operator to distrust it.
     *
     * Each model now carries its own last-seen stamp and expires on its own,
     * and the advertisements are counted in per-second buckets summed across
     * the window. Nothing is ever reset wholesale, so there is no cliff to
     * fall off. */
    uint8_t pair_models[16];
    uint64_t pair_model_us[16];
    /* When each model was last sent by an address that had just been
     * sending a DIFFERENT one - see PRV_SPAM_MODELS. 0 = never. */
    uint64_t pair_model_odd_us[16];
    uint8_t pair_n_models;
    uint32_t pair_adv_cnt[8];
    uint32_t pair_adv_sec[8];

    /* Addresses seen carrying a pairing payload, each expiring on its own.
     * Hashes rather than addresses: this only ever answers "how many
     * different ones", never "which", so keeping the addresses would be
     * storing identifying material for no purpose. */
    uint32_t pair_addr_h[PRV_PAIR_ADDR_SLOTS];
    uint64_t pair_addr_us[PRV_PAIR_ADDR_SLOTS];
    uint64_t pair_addr_first_us[PRV_PAIR_ADDR_SLOTS]; /* when first heard */
    uint64_t pair_addr_win_us[PRV_PAIR_ADDR_SLOTS];   /* this count's window */
    uint16_t pair_addr_cnt[PRV_PAIR_ADDR_SLOTS]; /* ...inside that window  */
    /* How fast each one is sending, in tenths of a payload per second, as
     * a running average over its recent intervals. A count over a window
     * that tumbles reads 1 right after the boundary; a rate does not, and
     * it is what "sixty in four seconds" was always asking. */
    uint16_t pair_addr_rate[PRV_PAIR_ADDR_SLOTS];
    /* The count in the window BEFORE this one, so the two together slide.
     * Used only while hearing is reduced: the running rate above is an
     * average of 1/interval, and thinning a stream to a fifth stretches its
     * intervals unevenly - the average of their reciprocals then reads
     * nearly twice the true rate, which would put one pair of earbuds over
     * the line. A count is not bent by thinning. */
    uint16_t pair_addr_prev[PRV_PAIR_ADDR_SLOTS];
    /* The model each address last carried: an accessory is one model for
     * as long as it keeps its address. */
    uint8_t pair_addr_code[PRV_PAIR_ADDR_SLOTS];
    uint8_t pair_n_addrs;

    /* Payload-independent spam: addresses bucketed by the signal level they
     * arrived at, and the names seen inside the strongest bucket. Hashes
     * again - the question is only ever "how many different ones". */
    uint32_t coh_addr_h[PRV_COHERE_SLOTS];
    int8_t coh_rssi[PRV_COHERE_SLOTS];
    uint64_t coh_us[PRV_COHERE_SLOTS];
    /* How often each address was heard. A rotation flood uses an address
     * once or twice; a crowd's devices keep theirs for minutes, so a cafe
     * at similar distances is told apart from one radio by this alone. */
    uint8_t coh_hits[PRV_COHERE_SLOTS];
    /* Never heard before it was put here: see PRV_COHERE_SHARE. */
    bool coh_new[PRV_COHERE_SLOTS];
    uint8_t coh_n;

    uint32_t coh_name_h[PRV_NAME_SLOTS];
    uint64_t coh_name_us[PRV_NAME_SLOTS];
    uint8_t coh_n_names;
    uint64_t coh_flood_us;  /* when the cluster last cleared the bar */

    /* Time spent actually receiving, advanced by the lens. Staleness is
     * measured on this, never on the wall clock. */
    uint64_t listen_us;
    /* The same for the Wi-Fi receiver, one clock per channel, because that
     * receiver is on ONE channel at a time. [0] runs whenever it is on any.
     * See prv_listen_wifi(). */
    uint64_t wifi_listen_us[PRV_WIFI_CH];

    /* THE HEARING CLOCK - see PRV_HEAR_FULL. `hear_us` is time actually
     * heard up to the wall time `hear_wall_us`, and advances from there at
     * `hear_permil` thousandths of a second per second. All three zero is
     * an engine that was never told: the clock is then the wall clock. */
    uint64_t hear_us;
    uint64_t hear_wall_us;
    uint16_t hear_permil;

    /* THE TURN IS THE JUDGE - see PRV_NOTE_LEAD. Wall-clock stamps. */
    bool turns;      /* this engine is given turns (prv_turn_begin)      */
    bool on_turn;    /* the lens holds the radio right now               */
    bool turn_saw;   /* ...and this turn has seen something being done   */
    bool turn_led;   /* this turn was asked for by a lead                */
    bool confirmed;  /* a turn called it; nothing has said otherwise yet */
    uint64_t raw_us; /* hearing clock: when the windows last showed it   */
    uint64_t turn_us;     /* when this turn began, or the last one ended */
    uint64_t lead_us;     /* when a lead was last in view                */
    uint64_t lead_gap_us; /* how long after a turn before asking again   */
    /* An address is only "fresh" if it was first heard after this instant
     * on the hearing clock: the start of the current turn. The addresses a
     * turn inherits are KEPT (a device it already knows is not new when it
     * is heard again) but none of them may be counted as churn it saw. */
    uint64_t pair_floor_us;
    uint64_t active_us; /* wall clock: see prv_verdict_t::active_us */

    /* See PRV_LET_GO_US. The last two tells on the LISTEN clock, newest
     * first, and the newest on the wall; tell_n saturates at two. tell_fed:
     * the finding now standing was seen with tells arriving. */
    uint64_t tell_listen_us[2];
    uint64_t tell_wall_us;
    uint8_t tell_n;
    bool tell_fed;

    /* See PRV_HINT_ADDRS. All on the wall clock. */
    uint64_t hint_t[PRV_HINT_SLOTS];
    int8_t hint_rssi[PRV_HINT_SLOTS];
    uint8_t hint_i;
    bool turn_hinted;     /* this turn was asked for by a hint only   */
    /* See PRV_KEEN_MODELS. What the room wears: the most pairing models
     * in the last window closed, and in the window still open. */
    uint8_t room_wears;
    /* Nothing is keen until a first window has closed. A keen look wasted
     * in the first seconds is paid for ten minutes later: the wait it
     * earns doubles, and is not forgiven sooner than that. */
    bool room_known;
    uint8_t turn_models;  /* the most this look's own windows have shown */
    uint8_t room_now;
    bool room_open;       /* a window is open, begun at room_h_us        */
    uint64_t room_h_us;   /* hearing clock: when the open window began   */
    uint64_t keen_us;     /* when a keen lead last asked                 */
    uint64_t keen_gap_us; /* ...and how long the next one waits          */
    bool turn_keen;       /* this turn was asked for by a keen lead      */
    uint64_t hint_us;     /* when a hint was last in view             */
    uint64_t hint_gap_us; /* how long after a turn before the next    */

    uint64_t first_us, last_us;
} prv_state_t;

typedef struct {
    uint8_t score;
    uint8_t raw_score;
    uint8_t families;
    /* SIXTEEN BITS, NOT EIGHT. Bits 0..7 were all spoken for, so the ninth
     * note would have been silently discarded by the assignment - a flag that
     * is set, never stored, and therefore never shown. */
    uint16_t notes;
    prv_band_t band;

    uint8_t n_devices;      /* distinct KINDS, not addresses */
    uint16_t n_addresses;   /* addresses across all of them  */
    uint8_t n_flipper;
    uint8_t n_pwnagotchi;
    uint16_t worst_addresses; /* address rotation by the most capable device */

    /* What the coherence test found, reported so the operator can check the
     * reasoning rather than take "one radio" on trust. */
    uint16_t pair_worst_addr; /* advertisements from the busiest address */
    uint8_t cohere_addrs;   /* addresses inside the level cluster */
    uint8_t cohere_names;   /* distinct names inside it           */
    int8_t cohere_rssi;     /* the level they clustered at        */
    uint32_t worst_age_s;     /* how long since the most capable was heard  */
    uint8_t n_wifi_tools;
    prv_kind_t worst_kind;
    uint8_t worst_addr[6];
    char worst_name[PR_NAME_MAX + 1];
    int8_t worst_rssi;
    /* Addresses heard for the first time, in the busiest second heard.
     * Not advertisements and not advertisers: see PRV_KNOWN_BITS. */
    uint32_t peak_new_per_s;
    /* How much of the air the spam figures were heard through, in
     * thousandths of the lens's own scan. Under PRV_HEAR_FULL they are per
     * second HEARD, and took proportionally longer to collect. */
    uint16_t hear_permil;
    /* What the score would be from presence alone - the hardware in view
     * and nothing about what is being done with it. A lead is shown as
     * this. */
    uint8_t presence_score;
    /* Set by prv_settle: this is a lead, and it is time to ask the ring
     * for a turn to judge it. */
    bool ask_turn;
    uint8_t pair_models;   /* distinct pairing model/action codes seen   */
    uint32_t pair_advs;    /* pairing-popup advertisements in the window */
    uint8_t pair_addrs;    /* distinct addresses those came from         */
    const char *headline;
    /* Of pair_models, the ones whose sender did what no accessory does:
     * the number the diversity test is made on. See PRV_SPAM_MODELS. */
    uint8_t pair_fakes;
    /* When a tool was last heard being USED, on the wall clock; 0 for
     * never. A lead does not count: only what a turn has called, and what is
     * overheard of it since. The ring ends an attack by this going quiet,
     * and only an attack that has ended can begin again - so it is when the
     * last advertisement of the attack was HEARD where that is known (see
     * PRV_LET_GO_US), and not the last moment the windows still held it. */
    uint64_t active_us;
} prv_verdict_t;

void prv_reset(prv_state_t *s);

/* A BLE advertisement, with its raw payload - which is what actually carries
 * the identifying signatures for a passive listener. `name` and `adv` may both
 * be NULL. */
void prv_observe_ble_adv(prv_state_t *s, const uint8_t addr[6], const char *name,
                         const uint8_t *adv, uint8_t adv_len, int8_t rssi,
                         uint64_t t_us);

/* The same, for a caller that knows what KIND of address it was sent from.
 * `addr_public` is true only for a public address - one assigned from a
 * maker's registered block, which is the only kind whose first three bytes
 * say who made the device. A random address says nothing of the sort,
 * whatever its bytes, and the form above treats every address that way. */
void prv_observe_ble_adv_from(prv_state_t *s, const uint8_t addr[6],
                              bool addr_public, const char *name,
                              const uint8_t *adv, uint8_t adv_len, int8_t rssi,
                              uint64_t t_us);

/* Name-only form, for callers with no payload to hand over. */
void prv_observe_ble(prv_state_t *s, const uint8_t addr[6], const char *name,
                     int8_t rssi, uint64_t t_us);

/* A Wi-Fi beacon. Some of this hardware announces itself as an access point
 * rather than over Bluetooth, and one of them - the Pwnagotchi - does not use
 * an SSID at all.
 *
 * `whisper` is true when the beacon carried the Pwnagotchi advertisement
 * elements (222 / 224-226). That, and the hardcoded de:ad:be:ef:de:ad source
 * address, are two INDEPENDENT signals for the same device: forks change the
 * address far more readily than they change the protocol, so either alone is
 * enough and both together is stronger. `ssid` may be the unit's own name,
 * which the radio lifts out of the whisper payload. */
void prv_observe_beacon(prv_state_t *s, const uint8_t bssid[6], const char *ssid,
                        uint8_t ssid_len, bool whisper, int8_t rssi,
                        uint64_t t_us);

/* TWO RECEIVERS, TWO CLOCKS.
 *
 * "Silence only counts while somebody was listening" was written for
 * Bluetooth, and the one listen clock it produced was then used for Wi-Fi
 * tools as well. But the Wi-Fi receiver is on one channel at a time, and
 * the Bluetooth observer running says nothing about which. Replayed: an
 * open network on a dev board, on channel 1, heard every lap of the hop;
 * then another watch camps the radio on channel 6 - which is what they do
 * when there is an attack to look at - and twenty-five seconds later the
 * dev board was declared gone. It had not stopped. Nobody had been to
 * channel 1.
 *
 * So a Wi-Fi tool ages on the clock of the channel it beacons on, and that
 * clock runs only while the receiver keeps coming back to that channel.
 * `visited` is the set of channels it has been to in the last few seconds
 * (bit n = channel n). The span that set covers MUST be shorter than
 * PRV_STALE_MIN_US, or a channel the receiver has just left for good
 * would still be credited enough silence to expire something.
 *
 * A Pwnagotchi hops by itself, so it is not on a channel in any sense that
 * matters here: it ages whenever the receiver is on at all. So does a tool
 * whose channel was never given. */
void prv_listen_wifi(prv_state_t *s, uint16_t visited, uint64_t dt_us);

/* As prv_observe_beacon_ex, naming the channel the network is on (the one
 * in the beacon itself where there is one - a strong signal is heard on the
 * neighbouring channels too). 0 if unknown. */
void prv_observe_beacon_on(prv_state_t *s, const uint8_t bssid[6],
                           const char *ssid, uint8_t ssid_len, bool whisper,
                           bool open_network, uint8_t channel, int8_t rssi,
                           uint64_t t_us);

/* As above, plus whether the network is OPEN.
 *
 * The extra bit is what separates a Marauder's evil portal from a smart plug:
 * both are ESP32s running an access point, and only one of them needs the
 * network to be joinable without a key. See prv_is_devboard_oui(). */
void prv_observe_beacon_ex(prv_state_t *s, const uint8_t bssid[6],
                           const char *ssid, uint8_t ssid_len, bool whisper,
                           bool open_network, int8_t rssi, uint64_t t_us);

/* Is this the Pwnagotchi advertisement source address? */
bool prv_is_pwnagotchi_addr(const uint8_t addr[6]);

/* True for 00:13:37, the prefix WiFi Pineapples are reported to ship with.
 * NOT Hak5's by registry - see the definition. A rogue-AP appliance's network
 * name can be changed in a minute and this cannot, so it sees a renamed
 * Pineapple that a name match never could. */
bool prv_is_hak5_oui(const uint8_t addr[6]);

/* True when this address belongs to one of Espressif's IEEE-assigned prefixes
 * - the radios inside Marauder, the Deauther family and the evil-portal
 * builds. An access point on one is a dev board, not a manufactured router.
 *
 * NOT proof of an attack: ESPHome sensors, Tasmota plugs and Shelly relays are
 * the same silicon, and plenty of them run a setup access point. See the
 * definition for what raises it and what does not. Returns false for
 * locally-administered addresses, where an OUI means nothing. */
bool prv_is_devboard_oui(const uint8_t addr[6]);

/* True for the address an ESP8266 gives its access point: one of Espressif's
 * prefixes with the locally-administered bit set. prv_is_devboard_oui()
 * refuses such addresses, correctly in general, and so never saw an ESP8266
 * access point at all. The same claim and the same caveats as that test. */
bool prv_is_devboard_softap(const uint8_t addr[6]);

/* THE CABLE WITH A RADIO IN IT.
 *
 * O.MG cables and plugs look exactly like the charging cable they replace and
 * carry an ESP8266 that stands up an access point for command and control.
 * What names one is the network its maker's setup page says it creates,
 * "O.MG", matched whole. It used to be named by the address DE:4F:22, which
 * is the access point of any ESP8266 from one Espressif block.
 *
 * NOT proof, and easily missed: the owner can rename it, and a carefully
 * configured implant will not be in access-point mode at all. A quiet result
 * here means nothing was heard, never that a cable is safe. */
bool prv_is_omg_ssid(const char *ssid, uint8_t len);

/* How long THIS device may be silent before it is treated as gone, from the
 * cadence it was actually heard at. Between PRV_STALE_MIN_US and
 * PRV_STALE_US. One rule, so the count and the list cannot disagree. */
uint64_t prv_expiry_us(const prv_device_t *d);

/* Advance the listening clock by dt_us. The lens calls this only while the
 * receiver is actually on this lens' band; see PRV_SILENCE_MULTIPLE. */
void prv_listen(prv_state_t *s, uint64_t dt_us);

/* Tell the engine how much it is hearing from `now_us` on, in thousandths
 * of the lens's own scan: PRV_HEAR_FULL on its turn, less while it only
 * overhears the background observer. Clamped to PRV_HEAR_MIN..PRV_HEAR_FULL.
 * The spam windows are measured on the clock this sets; see PRV_HEAR_FULL. */
void prv_hearing(prv_state_t *s, uint16_t permil, uint64_t now_us);

/* A wall-clock instant on the hearing clock. Exposed for the host tests. */
uint64_t prv_heard_at(const prv_state_t *s, uint64_t t_us);

/* The engine has just started listening in a room it has never heard:
 * learn who is in it before calling anybody new. See PRV_NEW_ROOM_US. Call
 * it after prv_hearing / prv_turn_end has said how much is being heard. */
void prv_new_room(prv_state_t *s, uint64_t now_us);

/* The lens has been given the radio: hearing is full, and the spam windows
 * start empty so this turn judges on its own scan alone. Devices are kept. */
void prv_turn_begin(prv_state_t *s, uint64_t now_us);

/* The lens has given the radio back. `permil_after` is what it will hear
 * from now on (the background observer's share of its own scan, or
 * PRV_HEAR_FULL if nothing is listening for it - the windows then age on
 * the wall clock). A turn that ran a whole spam window and saw nothing
 * ends a standing finding. */
void prv_turn_end(prv_state_t *s, uint64_t now_us, uint16_t permil_after);

/* Apply the rule in PRV_NOTE_LEAD to a verdict prv_evaluate just produced.
 * `shown` is the verdict currently on display (or NULL): on a turn that has
 * not yet rebuilt its own evidence, a standing finding stays as it was
 * shown rather than blinking off - for one spam window, not for the whole
 * turn. Does nothing for an engine never given a turn. */
void prv_settle(prv_state_t *s, const prv_verdict_t *shown, uint64_t now_us,
                prv_verdict_t *v);

void prv_evaluate(const prv_state_t *s, uint64_t now_us, prv_verdict_t *out);

/* Classify a device name on its own. Exposed so the host tests can hold it to
 * account directly, including for the names it must REFUSE. */
prv_kind_t prv_classify_name(const char *name, uint8_t len, bool ble);

/* Classify a RAW BLE advertisement.
 *
 * This exists because name matching cannot find a Flipper Zero and never
 * could. Pharos scans PASSIVELY - the transmit fence forbids sending a
 * SCAN_REQ - so it only ever sees the advertisement packet, and most devices
 * put their name in the SCAN RESPONSE, which a passive listener is not
 * entitled to ask for. Measured in a real room: 23 advertisers, 19 of them
 * nameless.
 *
 * What the Flipper does put in the advertisement is a 128-bit service UUID,
 * and two of its bytes identify the device and its shell colour. That is
 * visible passively, so that is what is matched.
 *
 * Returns the kind; `colour` (may be NULL) receives a static string for the
 * Flipper's case. */
prv_kind_t prv_classify_adv(const uint8_t *data, uint8_t len,
                            const char **colour);

bool prv_device_at(const prv_state_t *s, unsigned index, prv_device_t *out);

/* The same, but dropping anything not heard within PRV_STALE_US of now_us, so
 * the list cannot disagree with the count the verdict reported. Pass now_us=0
 * to list everything ever seen. */
bool prv_device_at_now(const prv_state_t *s, unsigned index, uint64_t now_us,
                       prv_device_t *out);

const char *prv_kind_name(prv_kind_t k);
const char *prv_kind_note(prv_kind_t k); /* what that hardware can actually do */
const char *prv_band_name(prv_band_t b);
const char *prv_band_advice(prv_band_t b);

#ifdef __cplusplus
}
#endif

#endif /* PHAROS_RIVAL_H */

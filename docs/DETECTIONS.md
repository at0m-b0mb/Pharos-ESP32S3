# What Pharos can warn you about

This is the full list of what the device can tell its owner, written from the firmware source as it stands. It says what each detector listens for, the exact words it puts on the glass, how much evidence it needs, and where it is known to be wrong or blind.

Three things hold everywhere and are not repeated in every section:

- Pharos only listens. It has one 2.4 GHz Wi-Fi receiver, a passive Bluetooth Low Energy observer and a microphone. It never transmits, joins a network or asks a device a question.
- No detector reaches 100. Each one carries a confidence ceiling that depends on how much of the air it actually heard, and one kind of evidence alone is never enough for an alarm.
- Nothing here ever means "safe". A quiet reading is the absence of a finding on the part of the air that was heard. The best band a detector has is a word like QUIET, UNCHANGED or CONSISTENT, never a clean bill of health. No band is called safe, clear or secure, and a test holds every engine to that.

## 1. What a warning is

A finding can reach you at three levels.

| Level | What happens | What gets there |
|---|---|---|
| **Interrupt** | The finding's card comes to the front on its own (kicker prefixed `NEW`), the screen wakes and the speaker sounds | An attack the detector is sure of, or a tracker judged to be following you |
| **Front page** | The keeper's word changes and the finding is listed under **What I found** with its own card. No sound | Possible attacks, cameras, hacking tools, leaky phones |
| **Detector page only** | Visible when you open that detector | Low-grade sightings, survey results, anything below the alert filter |

### The ring

Each armed detector reports one of five states to the home ring: `not yet`, `quiet`, `noted`, `elevated`, `ALARM`. Most detectors state their own severity. Two (Watch and Ward) are read straight off their score: 70 or more is ALARM, 45 or more elevated, 20 or more noted.

A reading goes stale: it is marked ageing after one missed lap and expired after three. A peak is latched until you acknowledge it, so a burst that happened while you were not looking is still on the glass when you come back. Its age is that of the latest episode that reached the latched level.

A check you open by hand pauses the ring. Left alone for two minutes it goes back on guard by itself, whichever of its pages was showing; Locate, a drill and a pause you asked for are left as they are. A ring with a single detector armed restarts that detector when you return to the home page.

### The interrupt rule

The rule lives in one place in the firmware and is short:

1. Only two kinds of finding can interrupt: an **attack** and a **tracker**.
2. An attack interrupts only at HIGH confidence, which means its detector latched at ALARM. A detector that peaked at elevated files a **POSSIBLE ATTACK**, which waits on the front page. Bluetooth spam (`rf.rival`) is the one exception: it is filed as possible and interrupts anyway, once the detector's own scan has confirmed it.
3. Only ten detectors can file an attack at all (table below). The rest can never produce one, whatever they read.
4. A tracker interrupts only as "*kind* following you", which Vigil files at HIGH. "*kind* nearby" is filed at LOW and is hidden by the default filter (MEDIUM).
5. Each finding is announced once. It is announced again if its confidence rises, or if a closed episode starts again. An episode is closed when the detector has heard none of the frames it counts for 15 seconds and its reading has come back below elevated; the next rise is a new episode, announced and graded on its own evidence even if it scores no higher than the last one. An attack that is simply still going on, or a standing finding heard again when the radio comes back to its channel, is not announced twice. **What I found** holds 32 entries. When it is full, a new finding displaces the longest-unheard entry of a lesser kind, or of its own kind if that one has been acknowledged or is graded less surely; a tracker graded "following you" is therefore never turned away by a book full of tags that were merely nearby.
6. Nothing interrupts during the first-run guide. An unanswered alert steps aside after 45 seconds and stays on the front page and in **What I found**.

Attack interrupts play the alarm chime; tracker interrupts play the softer "suspect" chime. Quiet mode mutes chimes for one hour; findings are still recorded and shown.

| Detector | Attack entry it files | Can reach ALARM (interrupt)? |
|---|---|---|
| Watch | `someone is deauthing`, or `Deauth: <network> ch<N>` when the victim is known | Yes |
| Twin | `an evil twin`, or `Twin: <network>` | Yes |
| Mirage | `fake networks flooding` | Yes |
| Karma | `a radio answering all` | Yes |
| Harvest | `handshakes being taken` | Yes |
| Tamper | `a network tampered with` | Yes, with three kinds of evidence at one network and a receiver that stayed on its channel; otherwise a possible attack |
| Squall | `the band is jammed` | As a possible attack only: see Squall's limits (off by default) |
| Whisper | `a silent tracking tone` | Yes (off by default) |
| Sentinel | `this site has changed` | No: tops out at elevated, so a possible attack only |
| Rival | `Bluetooth spam` | No: tops out at elevated, so a possible attack only |

Detectors that **never interrupt**: Census, Roster, Probe, Ward, Spectrum, Footprint, Sentinel and Rival, plus the pages that are not watches (Locate, Aegis, Survey, System, Ring). Ward is the one to note: it runs the deauthentication engine against a single network and can read ALARM on the ring, but it is not in the attack table, so it shows as a row in **What I found** and does not bring up a card.

### The words on the front page

| Word | Meaning |
|---|---|
| `LISTENING` | Not every armed check has had its first turn yet ("first look: N of M done") |
| `ALL QUIET` | Nothing unacknowledged above the filter |
| `WORTH A LOOK` | A camera, tool, leak or similar finding |
| `TAKE CARE` | A possible attack, or a tracker |
| `ACT ON THIS` | An attack at HIGH confidence |
| `ATTACK OVER` | The attack has been quiet for 15 seconds; tap the keeper to clear |
| `NOT WATCHING` | The ring is paused; tap to start |

If the transmit fence cannot be verified the page says `FENCE UNVERIFIED` / `receive-only not proven`.

Card kickers are `ATTACK`, `POSSIBLE ATTACK`, `TRACKER`, `CAMERA`, `DRONE`, `HACKING TOOL`, `LEAKY PHONE`. A live attack card reads `ATTACK - LIVE`, then `STOPPED` with how long it lasted. The possible-attack card says: "This may be an attack, but the evidence is not conclusive. Avoid typing passwords here."

On a detector's own page a rising score also chimes: one soft note at 40, two rising notes at 60, the urgent tone at 75, and one falling note when it drops back under 20.

### How detectors share one radio

There is one Wi-Fi receiver. Armed detectors take five-second turns on it, some every lap and some every second, third or fourth lap. Between turns an armed detector still **overhears**: every frame the radio receives is handed to each armed detector that asked for that kind of frame. What is overheard on a channel the radio was only passing through is thin, so several detectors treat it as a lead and ask for the radio before judging. Those requests are limited to one every 15 seconds and three a minute. A detector at ALARM may keep the radio for up to four turns.

Bluetooth is heard in the background for 10 ms in every 87 while a Wi-Fi detector holds the radio, and at full rate when a Bluetooth detector has its turn.

## 2. The detectors

Seventeen detectors sit on the ring. Ten are armed on first boot; the choice is yours on the **Ring** page (**More**, **System**, *checks I run*) and is remembered by detector: an update that adds a detector keeps your choice for the others, and the new one starts as it ships. The home page does not show seventeen of anything: it shows four lights, one per question, each lit by the worst of the armed detectors behind it.

| On the device | Lens | Listens on | Armed at first boot | Warns about | Loudest it gets |
|---|---|---|---|---|---|
| Kicked off Wi-Fi | Watch | Wi-Fi | Yes | Forged disconnects forcing devices off a network | Interrupt |
| Copycat network | Twin | Wi-Fi | Yes | A second radio wearing a known network's name | Interrupt |
| Fake network flood | Mirage | Wi-Fi | Yes | One radio inventing many network names | Interrupt |
| Hacking tools nearby | Rival | Bluetooth + Wi-Fi | Yes | Attack hardware announcing itself; pairing-popup spam | Possible attack; tool card |
| Devices around you | Roster | Wi-Fi + Bluetooth | Yes | What is here and what each device exposes | Noted |
| Bait network | Karma | Wi-Fi | Yes | A radio answering to names it never announced, or one address announcing and answering to three or more names | Interrupt |
| Password grab | Harvest | Wi-Fi | Yes | Sign-in handshakes or PMKIDs being collected | Interrupt |
| Network tampering | Tamper | Wi-Fi | Yes | Forged channel moves, malformed frames, sign-in floods, WPA3 guessing and a weaker copy, at any network in range | Interrupt (rarely: see its section); possible attack |
| Weak networks | Census | Wi-Fi | Yes | How breakable each nearby network is, A+ to F | Noted; camera cards |
| Trackers following you | Vigil | Bluetooth (+ Wi-Fi, motion) | Yes | A tracker tag that stays with you between places | Interrupt (tracker) |
| Guard one network | Ward | Wi-Fi, one channel | No | Deauthentication or an impostor aimed at one chosen network | Row in What I found |
| What phones give away | Probe | Wi-Fi | No | Devices naming the networks they remember | Noted; leak cards |
| Jamming and noise | Squall | Wi-Fi | No | A band that is loud and will not decode | Possible attack |
| Hidden sound beacons | Whisper | Microphone | No | Inaudible 18-21 kHz tracking tones | Interrupt |
| What changed here | Sentinel | Wi-Fi | No | Differences from a baseline you adopted | Possible attack |
| How busy the air is | Spectrum | Wi-Fi | No | Channel occupancy; orientation only | Noted |
| Footprint | Footprint | Wi-Fi | No | How visible your own test tooling is to a defender | Noted |

Pages that are not watches and are never on the ring:

| Page | What it is |
|---|---|
| Find a transmitter (Locate) | Walk toward a chosen transmitter: `WARMER`, `COLDER`, `STEADY`, `HERE`, `GONE QUIET`. Reports closeness, never metres; walls and bodies move the signal by 20 dB |
| Aegis | Latches the peak of each attack stage (recon, impersonate, disrupt, harvest, drift) with its age. Bands `QUIET`, `NOTED`, `ELEVATED`, `INCIDENT`. One stage alone never scores higher here than it did on its own. Stages add to each other ("Several findings at once") only when they were raised within 15 minutes of each other, measured from when one stopped to when the next began; findings further apart are reported at the score of the strongest, and a stage that was never raised no longer holds the result down. Stages that are added together are still capped by the least well seen of them |
| Report (Survey) | What this place is like in plain sentences, then running counts for the session: networks, open ones, ones without 802.11w, devices naming networks, tools seen. One row opens Aegis |
| System | Battery, region, and the transmit fence's own status |
| Ring | Which detectors are armed, and the lap time that results |

## 3. Detector by detector

Scores are 0-100. Band names are quoted as they appear on the glass.

### Watch - "Kicked off Wi-Fi"

Listens to every management frame, whoever holds the radio. Judges disconnect frames on four families of evidence: **RATE**, **SHAPE** (who is targeted), **FORGE** (signs the frame did not come from the router) and **AFTER** (whether the clients came back).

| Score | Band | Hint on the glass |
|---|---|---|
| 0-19 | `QUIET` | "Nothing in view yet." |
| 20-39 | `BACKGROUND` | "Normal roaming and timeouts." |
| 40-59 | `ELEVATED` | "More than housekeeping." |
| 60-74 | `SUSPICIOUS` | "Shape is wrong. Camp to confirm." |
| 75-100 | `FLOOD LIKELY` | "Forged disconnects. Keep the log." |

- One family alone caps at 45, two at 66, and a flood with nothing corroborating it at 74.
- **Proven and working is at least 76, whatever the rate.** When a forgery is proven by a contradiction (the two proofs in the next point) and the clients it named were seen coming back, the verdict is `FLOOD LIKELY` even at one frame a second: that is all it takes to keep one device off its network, and it has no volume to measure. Proven with nobody seen coming back is not this. Nothing is given this way inside the first two seconds of listening.
- The ceiling follows how much of the channel was heard: about 60 while hopping thirteen channels, 96 while camped. Proof that does not depend on dwell (an unprotected disconnect on a network that requires protected management frames, or a sequence counter that runs backwards) is allowed 88 even while hopping.
- Four disconnect frames inside two seconds hand Watch the radio out of turn, and it camps on the channel under pressure. When that turn is over the ring goes back to the watch it interrupted. Watch may keep the radio for up to a minute while hostile frames keep arriving; then the other watches get three turns that Watch cannot take back, so one unending flood cannot hold the device on one channel.
- A flood sent both ways between an access point and one client (the usual way the tools do it) is judged as one flood against that network. A client "came back" when it is heard joining within three seconds of a disconnect that concerned it: one addressed to it, one addressed to everybody on the network it is joining, or a goodbye sent in its name to the network it is joining. It is counted for the network whose address sent it away. Somebody else joining, a join next door, and a goodbye followed by a join on another network (a phone roaming) are not counted.
- The "unprotected on a network that requires protection" proof is not claimed for a frame addressed to one device whose reason is 2, 6, 7, 15 or 23: those end a join before any key exists, and a genuine router sends them unprotected. A frame addressed to everybody is never excused. A retransmitted frame may trail the newest beacon's counter by what the counter moves in two beacon intervals before "counter went backwards" is said. A frame far ahead of the counter is not behind it: it is judged at the next beacon, which has either caught up with it or arrives behind a frame the router supposedly sent.
- Watch keeps 32 networks. The last eight a disconnect named, within sixteen seconds, keep their place when one has to go, so a crowd of beacons (or a street with more than 32 networks) does not take away the row the evidence is being counted on.
- "source never beaconed" is said only of a sender presenting itself as the network, never of a client disconnecting itself.
- Forgery reasons shown: "unprotected on MFP net", "counter went backwards", "counter never moves", "signal level is wrong", "unprotected, MFP offered", "source never beaconed".
- Who and whom: "A sender posing as *net*" or "Not proven: the router or a forger"; "Everyone on *net*", "One device on *net*", "N devices on *net*".

Limits. Volume alone never alarms. The rate is the channel's, not one network's: several networks' housekeeping adds up in it, and only the forgery and came-back evidence belong to the network named. A forger who names more than eight other networks between every frame at its target can still push the target's row out. A client that comes back on a sibling access point after a disconnect to everybody is not counted. A router that sends unprotected disconnects with a reason outside 2, 6, 7, 15 and 23 before any key exists, on a network that requires protection, would be read as proof. The ring treats a Watch score of 70 as ALARM, so an interrupt can arrive while Watch's own page still reads `SUSPICIOUS`. A hopping receiver cannot reach 70 on rate evidence at all; it needs the camp or the dwell-independent proof.

### Twin - "Copycat network"

Compares the radios announcing one network name. Families: **POSTURE** (the suspect asks for less security than every one of its siblings will accept; an open member of a protected name is the strongest single signal), **NAME** (different maker, a made-up address, not in the baseline), **ACTS** (alone on its channel, 18 dB or more louder, different beacon interval, beacon built differently) and **CLOCK** (the crystal behind a name changed rate, or two clocks are running at once behind one address; read from beacons only, never probe responses, and from the least delayed beacon in each four seconds).

Bands: `CONSISTENT` 0-19, `MIXED ESTATE` 20-44, `ANOMALOUS` 45-69, `TWIN LIKELY` 70-100. Interrupts at 70.

- Several radios on one name score **zero** on their own. That is what a mesh or an office is.
- No family caps the score at 19, fewer than two at 44, and without the posture gap it cannot pass 59, with one exception: a stranger (next point).
- **Asking for less is measured for the radio accused, on what each radio accepts.** A router in WPA3 transition mode accepts WPA2 without 802.11w, so a WPA2 extender beside it asks for no less and is not a posture finding; a radio that asks for more than its siblings is never one. A WPA3-only network with a member that takes WPA2, in transition mode or not, is.
- **A stranger.** With a baseline adopted, a radio that is not in it, carrying the name of one that is, with an odd address and odd behaviour, scores twenty more and may reach `TWIN LIKELY` with the same security as the original: "One radio with this name is not one you adopted, and does not match the ones you did." A baseline that knows none of the radios in view vouches for nothing.
- Grades ten or more apart on one name hold the verdict at `MIXED ESTATE` at least. That is said of the estate and lights no family.
- Ceiling 55-90 by time spent on the suspect's channel, up to 95 with a site baseline. Only radios heard in the last 20 seconds are judged. A name on more than sixteen radios is judged on the sixteen that stand out: the weakest and strongest, any open one, any with an odd address.
- "Different maker" counts in a pair too: one open radio on a protected name whose address shares no maker prefix with a protected member. A copy on a factory-issued address 18 dB louder than the real router reads `TWIN LIKELY` (it read `ANOMALOUS` until it was 30 dB louder).
- "A made-up address" counts only when a radio it could be copying has a maker-issued one. A mesh whose nodes all use made-up addresses is `MIXED ESTATE` at most on that evidence.
- At 45-69 with a posture gap: "One radio with this name asks for less security than the others. Do not join it while I listen longer."
- Named as "The copy at *address*[, N dB louder]", target "Anyone joining *name*".

Limits. Without a baseline, a copy with the same security as the original cannot pass `ANOMALOUS`: it is the same picture as an extender. That includes a WPA2-only copy of a transition-mode network, which is a real downgrade attack. A new extender nobody adopted alarms as a stranger until the baseline is adopted again. A twin that copies the security settings exactly and sits quietly on the same channel leaves only the clock evidence, and a careful attacker can synchronise to the real clock. A stable clock is never reported as innocence. A copy that is not synchronised and beacons beside the real router on the same address shows as "two at once"; one synchronised to within a quarter of a second does not. The clock table holds sixteen addresses, and a row silent for two minutes gives way to a newcomer. A different maker's open extender on a protected name is the same picture as the attack, and alarms when it is 18 dB louder than the router.

### Mirage - "Fake network flood"

Counts network names and asks whether they behave like real places. Families: **VOLUME**, **NEW** (names heard once or twice and gone), **SYNTH** (made-up addresses, eight or more names under one prefix, or eight or more names that stay on the air in bare beacons from made-up or same-block addresses: a fixed list), **BARE** (beacons with fewer than six elements, measured over at least eight).

Bands: `QUIET` 0-19, `BUSY AIRSPACE` 20-44, `SUSPICIOUS` 45-69, `FLOOD LIKELY` 70-100.

| Band | Headline |
|---|---|
| Flood likely | "Fabricated network names appearing faster than any real place" |
| Suspicious | "Network names are churning: stay on this screen to confirm"; "A fixed list of made-up network names is on the air" |
| Busy | "Many networks, but they persist: a busy place, not a flood" / "More names than usual, nothing yet that says attack" |
| Quiet | "Network names appear at an ordinary pace" |

Volume alone is a city street and never passes `BUSY AIRSPACE`. Fewer than two families caps at 44, as do the first 30 seconds of listening. Tracks up to 128 names, and remembers some five hundred more that the table had to let go, for ten minutes: a name heard again in that time is not new, so three hundred honest networks heard by a hopping receiver are not three hundred new ones a lap. Past about six hundred names in range at once, names count as new again. A tool that repeats a fixed list invents nothing new after its first second; it is held at `SUSPICIOUS` for as long as it is on the air and does not reach `FLOOD LIKELY`. A list of fewer than eight names, one lost among many ordinary networks, or one whose beacons are full and whose addresses look like a real maker's, is not seen. A list of that kind, sent slowly, is not seen either: telling one transmitter behind many names needs the sequence and clock fields, which every beacon carries and Mirage does not read yet.

### Karma - "Bait network"

Looks for a radio that answers probe requests for names it never beacons, or that beacons three or more different names from one address and answers for them (an access point gives each of its networks an address of its own). Families: **BREADTH** (three or more such names), **ABSENT** (it was listened to and never announced them), **ECHO** (answers within half a second of being asked), **STOLEN** (answers for a name another radio here announces).

Bands: `NORMAL` 0-19, `MIXED` 20-44, `SUSPICIOUS` 45-69, `KARMA LIKELY` 70-100.

- Headlines: "One radio answers to names it never announces"; "One address is announcing and answering to many names"; "Several radios, each answering to a name nobody announces"; "A radio is answering for networks it does not advertise"; "One address is announcing several different networks"; "Several radios answered for names nobody here announces"; "A nameless radio answers for a name another one announces"; "Several networks here, all properly announced"; "Nothing yet that looks like impersonation"; "No probe requests heard yet: nothing to answer".
- An alarm needs ABSENT, STOLEN or one address announcing three or more names, and two families.
- A responder whose beacons were never decoded is capped at 44: a mesh satellite looks exactly like this. An access point that announces every name it answers for, each from its own address, scores zero. When the table of sixteen responders is full, the one with the least against it gives up its row.
- One address for every name. Three or more radios on one channel, none ever heard beaconing, each answering right after being asked for a name that no radio here announces (three or more different names between them), are judged as the one radio they most likely are: the same families, the same caps, the ordinary ceiling. A radio heard beaconing anything is out of the count, as are answers to a scan that named nothing, names somebody here announces, and one name answered from several addresses (printers and televisions all answer to "DIRECT-").
- A hidden network. A radio whose beacons withhold the name (left out, or sent as zeros) and which answers for one name is that network: neither ABSENT nor ECHO is counted. If another radio announces that name it reads `MIXED` with the "nameless radio" headline and is not put on the ring. Two or more names from such a radio are judged as any other radio's.
- Named as "The radio at *address*", or "N radios, the loudest at *address*"; target "Phones asking for saved networks: N names answered".
- Limits. A bait that gives each name its own address and a nameless beacon as well is that many hidden networks to this detector. A bait with one address per name spread over several channels is not put together.

### Harvest - "Password grab"

Watches joins, disconnects and the sign-in handshake for the shapes of someone collecting material to crack offline. It stores no handshake contents.

| Family | Evidence |
|---|---|
| FORCED | A disconnect followed by a handshake within 3 s, at least twice. A disconnect addressed to everybody is followed to each client that rejoins, and the clients returning after one such disconnect count as one. A client disconnected by name from one access point and shaking hands with another within the 3 s counts too: a home with a mesh or an extender |
| PMKID | Two or more key requests that were never completed; or one, where the same radio had just asked to join and then never used the join |
| TOUCH AND GO | Two or more joins that were never used |
| REACH | One radio approaching three or more networks |
| REPEAT | The same victim four or more times |
| BREADTH | Three or more clients disconnected by name, or more than once |

Bands: `QUIET` 0-19, `HANDSHAKES` 20-44, `SUSPECTED` 45-69, `HARVEST LIKELY` 70-100. The four chips on the page are `FORCED`, `PMKID`, `SPREAD` and `JOINED`.

- Likely: "Clients are being knocked off and their handshakes taken"; "Somebody is soliciting PMKIDs and never finishing"; "Something keeps joining this network and never using it".
- Suspected: "A handshake was captured in a way that looks deliberate"; "A PMKID was requested and never completed"; "One radio is trying several networks and using none".
- Ordinary: "One drop and rejoin: what a router reboot looks like"; "A device keeps failing to join: usually an old password"; "One PMKID request: routine when a phone roams"; "Handshakes seen: normal traffic, nothing forcing them".
- Quiet: "No handshake collection in what this sweep heard".

Limits. One reason caps at 62, and `FORCED`, `REPEAT` and `BREADTH` are one count read three ways: they are a second reason only when more than one client was picked out. One client knocked off and back however many times is `SUSPECTED`, never `HARVEST LIKELY`, because one laptop that its access point keeps dropping looks the same. The whole clientless attack seen once is `SUSPECTED` for the same reason. A phone that says goodbye to one access point and joins the next is roaming and is not counted; nor are the clients of a mesh node that restarts and tells everybody to go, so an attacker who disconnects everybody on one box and collects on the other is missed. Evidence made of things that did *not* happen (a join never used, a request never answered) only counts when the receiver stayed on that channel to hear the silence; overheard, it is a lead that asks for the radio. A repeated failed join is treated as a wrong password, and what was credited to that client is taken back; but not from a client seen to hold the key (its handshake reached message 3, or it sent protected data), because message 1 is unsigned and three of them can be sent by anybody. A frame the radio resent is one message, not a repeat. A receiver that heard only messages 1 and 2 of each capture and none of the client's traffic afterwards cannot tell three forged message 1s from a failing join, and still takes those cycles back. One disconnect to everybody followed by everybody rejoining reads as a router restart, however many return, so a capture driven that way is called a round or two later than one aimed at clients by name. The discount for a network that protects its management frames applies to that network only, and the network has to say so itself: its beacons require protection, or they say it can and a disconnect addressed to everybody carried the protection element. The element alone is not believed, because the attacker's own forged disconnects can carry one; nor is a network whose beacons disagree about it. An attacker who forges the network's beacons as well, and whose forgeries are the only ones heard, still gets the discount. What a network said is remembered for eight networks, and one with a conversation or a disconnect on the table keeps its place however many others beacon around it. A single key request left unanswered on a join that was never used is one event, not two, and is not called: a phone walking out of range mid-join looks the same. A purely passive collector that never forces anything and never transmits is invisible.

### Rival - "Hacking tools nearby"

Recognises attack hardware by what it announces, and separately detects Bluetooth advertisement flooding. The devices it can name are listed in section 4.

Bands: `QUIET` 0-19, `NOTED` 20-39, `CAPABLE` 40-59, `IN USE` 60-100.

| Band | Words |
|---|---|
| Quiet | "Nothing announced itself to this receiver." |
| Noted | "Ordinary hardware in view. Owning a tool is not an offence." |
| Capable | "Capable hardware is present. Nothing says it is being used." |
| In use | "Advertisement flooding in progress. Something is being run." |

- **Presence alone is capped at 55.** Seeing a Flipper is "worth knowing"; only a tool being used reaches `IN USE`.
- Flooding is recognised five ways. Three need at least twenty pairing prompts in four seconds plus one of: six or more forged accessory models ("N fake accessories broadcasting"), where forged means one address switched between models or the model came from a throw-away address, so a room of people wearing different earbuds is not counted; eight or more fresh throw-away addresses ("one popup, N faked senders"); or one address sending sixty or more. The fourth is sixty never-heard addresses in one second ("advertisement flood N/s"). The fifth needs no pairing payload at all: fourteen or more addresses arriving at one signal level and making up most of the room, which is one radio wearing many addresses.
- **When a flood is over, and when it is a new one.** On Rival's own turn at the radio a flood is over after four seconds without it. While another check has the radio Rival overhears about a quarter of the air, and a flood is over after eight seconds of listening in which it heard neither an address nobody has heard before nor an address changing what it claims to be. A run that begins fifteen seconds or more after the last of the one before is announced as a new attack; a shorter pause is the same attack and is said once. One address sending one payload over and over gives neither sign, so that kind is let go as its counts drain, which can take half a minute. In a place where strangers keep arriving, a concourse or a platform, a flood is let go about a minute after it stops, and a second run inside that minute is the same attack.
- **In a crowd, a lead with new accessory models does not wait.** People walking through raise leads of their own, a look finds nothing, and the next lead waits longer each time, up to ten minutes. Rival keeps what the room is wearing: the most pairing models it overheard in its last window of listening (about seventeen seconds), or saw on the last look that found nothing. A lead with three more models than that asks for the radio at once, and goes on asking until it is answered. If the look finds nothing it has a wait of its own, fifteen seconds and then doubling, and inside that wait what it shows is taken for the room; a look that does find an attack forgives the wait. It is still only a lead: the turn judges. Spam that repeats one model from many addresses adds one model, and a flood of names adds none, so neither skips the wait; nor does anything in a room already wearing thirteen kinds or more.
- During a flood every name in view is the attacker's to choose, so devices "identified" from flood debris are discarded and the page marks names as `ATTACKER'S`. The headline follows the same rule: a real tool found while a flood runs is named by its own name and address, never one the flood made up.
- A kind is counted once however many addresses it used ("Flipper Zero, 24 addresses"). Two Flippers read as one. Up to twelve units of one kind taking turns are counted as the addresses they are; an address used once and dropped is a rotation and every one is counted.
- The list of hardware holds twenty-four. When it is full, a row whose device has gone is reused, and otherwise a newcomer takes a row only from something less capable than itself: two dozen smart plugs do not keep a Flipper off the list, and a twenty-fifth plug does not push out the first.
- The table behind "one radio wearing many addresses" holds 160. In a room with more devices than that, an address never heard before takes a slot from a device already known, so a full hall does not keep a flood out of the count; a known device is never let back in as if it had just arrived. A room heard for the first time is learned for four seconds and not counted.

Limits. Twenty-four present tools of the most capable kinds still shut out anything that matters no more than they do. More than twelve units of one kind in range at once run the address count high. A flood already running at switch-on is called from the fifth second, not the first. Every verdict states that Rival is deaf to Bluetooth Classic and to sub-GHz, NFC and infrared. A tool that is switched off, renamed, or not advertising is not seen. A Flipper in its keyboard and remote-control profile is named only when it sends from its maker's own address block; older units on the chip maker's blocks are not. `IN USE` files a possible attack; it does not interrupt.

### Roster - "Devices around you"

An inventory of up to 64 devices, built from beacons, probe requests, data-frame envelopes and Bluetooth adverts. The class of each device is a guess from its maker prefix and behaviour (section 4). When the table is full a newcomer takes the row of something that has gone (unheard for two minutes), then of a private address that has said nothing about itself, and only then of anything else, longest unheard first: a crowd walking past does not flush a camera, a router, or a device that gave a name or a model. Each device shows its single worst exposure:

| Tag | Meaning |
|---|---|
| `UPLOADING` | "uploading continuously": at least 8 seconds of upload with no pause over 3 s, 60% of the seconds heard, 200 kB. The shape of a camera, also of a video call or a backup |
| `OPEN` | "unencrypted open network" |
| `WEP` | "WEP: broken since 2004" |
| `WPA1/TKIP` | "WPA1/TKIP: deprecated" |
| `WPS PIN` | "WPS PIN: brute-forceable" |
| `WPS on` | "WPS on: PIN forceable" |
| `auto-join` | "will auto-join open Wi-Fi" |
| `no 11w` | "no 802.11w: deauth works" |
| `name leak` | "broadcasts a real name" |
| `fixed MAC` | "fixed MAC: trackable". Raised for a public address and for a Bluetooth static random one, which is random only in name: it does not rotate |

Roster reads `noted` on the ring only when something actionable is present (an open network, WEP, or an exposed WPS PIN) and never more. It never claims a specific vulnerability against a specific device; the per-class weakness list it shows is a checklist of things to verify. Payload is never read.

### Census - "Weak networks"

Grades each network heard at least three times: A+ (95 or more), A, B, C, D, E, F. Fewer than three beacons is "Heard too briefly to grade: stay in range".

The grade follows what the network is announcing now, not the best it has ever announced. Three weaker beacons close together lower it; three in a row raise it, thirty in a row after a drop; an answer to a scan never lowers it, and one damaged frame changes nothing. When the stronger settings keep returning after a drop the detail page says "two senders, one address". A full table gives up radios it has barely heard first, and keeps a graded network that shares its name with another longest, so a flood of invented networks cannot push the real ones out (it can displace up to a quarter of the table's single-name rows before it starts recycling its own).

| Finding | Highest grade possible |
|---|---|
| "Open network: no key, no protection, anyone within range" | F |
| "WEP: broken since 2001 and crackable in minutes" | F |
| "Original WPA only: superseded twice over" | F |
| TKIP offered (in the WPA2 element, or in the original WPA element of a mixed-mode network) | E |
| WPS PIN exposed | D |
| No 802.11w (protected management frames) | C |
| "WPA3 transition mode: a client can still be pushed to WPA2" | B |
| "WPA2-Personal: the handshake can be captured and attacked offline" | by the caps above |
| "WPA3 with protected management frames: the attacks this device can see would not land" | A+ |

Census is a survey of other people's configuration, so the ring is told "worth knowing, never more". Even the best case reads: "Nothing this device can see would improve the posture further. That is not the same as no exposure." Census is also what feeds the camera catalogue (section 4).

### Vigil - "Trackers following you"

A tag nearby means nothing; a cafe has a dozen. Vigil asks whether one has **stayed with you across places**. A "place" is inferred from the Wi-Fi landscape turning over (about two thirds different, confirmed twice), and the accelerometer can veto a move. A sighting counts for a place only once the 20-second window it fell in has been judged; the windows in which the place was changing count for neither side, so a tag that never moved is not credited with the place you just left.

Bands: `QUIET` 0-19, `SEEN` 20-44, `PERSISTENT` 45-69, `FOLLOWING` 70-100.

| Situation | Score |
|---|---|
| Seen in one place | 24, capped at 44 |
| With you in two places | 66, capped at 69 |
| Three places | 80 |
| Four or more | 88 |
| The tag says its owner is beside it | capped at 44 (`SEEN`), never counted as following |
| Still present after 10 / 30 minutes | +4 / +8 |
| Tag reports itself separated from its owner | +6 |
| The tag has been heard for under ten minutes, first hearing to last | capped at 69 (`PERSISTENT`), however many places |
| The motion sensor says you have not moved, and the tag has two places | capped at 44 (`SEEN`) |
| The tag has not been heard for two hours | not counted and not scored; listed as "gone" |

- Headlines: "A tag followed you across several places"; "A tracker stayed with you: keep watching"; "Trackers nearby: ordinary in a public place"; "Nothing following yet, but you have not moved"; "No tracker has followed you between places so far"; "A tag that travelled with you has gone quiet".
- `FOLLOWING` takes ten minutes of hearing the tag as well as three places. Three places can be had in under two minutes on one street. Others who publish a rule ask for fifteen minutes to an hour; ten is this project's, alongside two confirmations of every place and the motion sensor's agreement.
- Sitting still, one change in the surroundings is not a journey: networks dropping out together read as a second place, and the tag beside you is not said to have "stayed with you" for it. Three places are still said, because a smooth car ride is a journey the motion sensor can miss.
- A tag unheard for two hours is no longer "with you": it stops counting, gives up its row to a tag that is here, and comes back with everything known about it if it is heard again. An hour of silence changes nothing, because tags go quiet for that long.
- The interrupt is the entry "*kind* following you", filed only at `FOLLOWING`. The card says "check bags and coat".
- Guided check: `CHECK ME` starts a three-minute walk (`WALK WITH ME`). The ten-minute rule does not apply to it: the walk is deliberate, and it reports a tag with three places on that walk. Results: `NOT FOLLOWED` ("Nothing moved with you over N steps. A longer walk is a stronger test."), `FOLLOWED?` ("N trackers moved with you. Check bags, pockets, coat and car."), `TOO STILL` (under 100 steps). Steps are counted from the swing of each footfall at a steady walking pace, with the bar set by how hard the walk is, so the device can be carried in a pocket or held in the hand; the first four steps of a walk appear together once the rhythm is established.
- Your own tags: the console command `vigil mine` marks the tag currently ranked worst as yours, up to 16, not saved across power-off. A mark is kept against an address, so it lapses when the tag changes address.

Limits. Tags rotate their addresses, so Vigil undercounts and says so on every verdict. It never states intent and never says you are not being tracked. The ceiling is 20 points lower in the first five minutes. With Bluetooth off for two hours every tag lapses, whether or not it is still there. Bluetooth Classic trackers are invisible. A Flipper or a bare serial bridge is not a tag: Vigil shows it as "in range" for two minutes after hearing one and never counts or files it. Somebody following in person and carrying their own tag is not flagged (see section 4, on a tag that says its owner is near).

### Ward - "Guard one network"

Tap `GUARD NEAREST` to adopt the strongest network. Ward then camps on its channel and runs Watch's engine on that network's frames only, so the bands and hints are Watch's. It also asks Twin about any other radio announcing the guarded name: "wearing your name" reads `no one`, `N, one net`, `MIXED`, `ODD ONE OUT` or `TWIN LIKELY`.

Ward also checks each of that network's frames on its own (the same five checks Tamper runs on every network, with the rules a chosen network allows), and shows whichever of the two scores is higher. Bands: `QUIET` 0-19, `NOTED` 20-39, `SUSPICIOUS` 40-69, `ATTACK LIKELY` 70-100. One family caps at 45, two at 66.

- **Channel switch.** Counted as bad: a switch to channel 0 or past 233; one from an address not heard beaconing; and, on a network that requires protected management frames, a switch sent as an Action frame with neither encryption nor the integrity element. A switch announced in the network's own beacons, or as an Action frame from the access point on a network without that requirement, is what routers do and is not counted.
- **Malformed frame.** An element that claims more bytes than the frame holds.
- **Authentication flood.** Eight or more different senders in five seconds, or 150 or more frames whoever sends them. The access point's own answers are not counted.
- **WPA3 commits.** More than three commits a sender in five seconds (somebody guessing), or sixteen or more in all (somebody making the access point work). A commit is counted here and not also as an authentication.
- **Downgrade.** A beacon in the guarded network's name offering less than that network has offered since it was adopted. It is said for as long as such beacons keep arriving.
- Bad switches, malformed frames and downgrades stop being said a minute after the last one.

Limits. A forged channel switch in the access point's name on a network that does not require protected management frames looks the same as a real one and is not flagged; neither is one announced to a channel that exists. Twenty clients rejoining a WPA3 network inside five seconds after a restart read `NOTED`. If you lower your own network's security, release the guard and adopt it again.

With nothing chosen it says "no network chosen" and grades nothing. If the guarded network cannot be heard it says "not heard yet: are you in range?" rather than reporting quiet. Ward takes the whole radio while it has its turn and does not interrupt.

### Tamper - "Network tampering"

The five single-frame checks Ward runs on its one network, run on every network in range, all the time. Tamper listens under whichever detector holds the radio and keeps a row for each network (48 rows). Each network is judged by itself and networks are never added together: the page names the one with the most to answer for and says how many others have something odd. Bands and caps are Ward's: `QUIET` 0-19, `NOTED` 20-39, `SUSPICIOUS` 40-69, `ATTACK LIKELY` 70-100; one family caps at 45, two at 66. The ceiling is 60 while the receiver is passing through the network's channel, 88 with most of its time there and 96 camped, so a finding asks for the radio and camps while it is still happening.

Its rules are stricter than Ward's, because Ward's owner chose the network and a street did not:

- A network is **known** once it has been heard beaconing three times. An announcement about a network that is not known is counted as "heard, not judged" and scores nothing.
- **Channel move.** Counted: a move to channel 0 or past 233; an Action-frame announcement sent by an address that is not the access point; and, on a network that requires protected management frames, an Action-frame announcement in the clear. An announcement in the network's own beacons is judged on its channel only, so a network first heard in the middle of an honest move is quiet. An ad-hoc network, where every station speaks, is left alone.
- **Malformed frame.** Counted only when the same kind of frame (beacon, probe response, other) from the same network has been well formed three times before. A device whose frames were never well formed is listed as "always malformed" and scores nothing: that is its maker's flaw. A phone's flawed frame is not the network's.
- **Sign-in flood** and **WPA3 guessing.** Ward's numbers, counted for each network separately, with each network remembering its own sixteen most recent senders.
- **Weaker beside stronger.** Beacons offering less security within five seconds of beacons offering more are two transmitters under one address, and each time the two meet is counted. Once reads `NOTED` (a setting changed while Pharos listened) and is forgotten after a minute; twice or more is 45. An owner who makes a network weaker, or stronger, and leaves it that way is quiet. Only beacons are compared.
- Counts stop being said a minute after their last frame; sign-ins after five seconds.

Limits. A forger who writes a correct announcement in the access point's own name, on a network without protected management frames, is not seen, and neither is a move announced to a channel that exists. Nothing is claimed about a network Tamper has no row for: with more than 48 networks in range the rest are turned away, and the page says "more here than I watch". A row is given up only by a network unheard for two minutes or one that never became known. A network already being flooded with malformed beacons when it is first heard is "always malformed" until three sound beacons have arrived. A hopping receiver hears a beacon or two of each network a lap, so "weaker beside stronger" takes about two laps to reach 45. Twenty clients rejoining after a restart read `NOTED`.

Not yet run for hours on ordinary air: the host suite plays a two-hour street at it and it stays at 0, and that is a simulation.

### Probe - "What phones give away"

Grades each device A+ to F on what its probe requests reveal, after at least four probes. A network name is read for the kind of place it gives away; place words of five letters or fewer must stand as whole words ("Edward's iPhone" is not a ward), longer ones are matched anywhere. It follows a device through address changes when the fingerprint and sequence numbers line up within 30 seconds; ambiguous matches are left unlinked.

Headlines: "Asks for nothing by name: this is what good looks like"; "Names nothing, but always uses the same address"; "Names a few networks, none of them revealing"; "Names a place that identifies its owner, not just a network"; "Changed address, and was followed through it anyway"; "Announces a history of places to anyone listening".

The table holds 32 devices. When it is full a newcomer takes the row of the longest-unheard device that has named nothing; one that arrives naming a network may take the longest-unheard row of all; one that names nothing is turned away when all 32 have named something.

Probe files the `LEAKY PHONE` entries: "leaks N network names", HIGH if the device randomises its address and still leaks, MEDIUM if it uses a stable one. The entry never shows the address. With Probe off (the default) no leak entries are filed.

### Squall - "Jamming and noise"

Separates broken, busy and jammed. States: `QUIET`, `HEALTHY`, `CONGESTED`, `DEGRADED`, `DENIAL`. Families: **ENERGY**, **RETRY**, **SPREAD**, **BROKEN** (failed checksums).

- Denial: "The band is loud and nothing is decoding: this is what a jam looks like".
- Degraded: "Energy here that will not decode: could be a device, not an attack" / "Frames are suffering; the cause is not established" / "Everything on the air here stopped at once: the router is off, or noise is drowning the band".
- Congested: "Busy, and working: a loud building rather than a problem".
- Quiet: "Very little here: quiet air, or a radio hearing nothing" / "Only faint signals here, breaking up with distance".

`DENIAL` needs both energy and retries. Energy alone caps at 62 and a single channel at 74. It judges the last eight visits to each channel and nothing older, so how long it takes to notice a jam, or to stop saying so, does not depend on how long the device has been on.

Faint is not jammed. Broken frames with almost nothing decoding is also what a place at the edge of its neighbours' range hears. So the strongest frame that did decode in those eight visits is asked: under -78 dBm, the breakage is distance and the channel is `QUIET`. With nothing decoding at all, fewer than ten broken frames a second is a far-off network; more is not something distance does.

A band that stops. Noise with nothing in it to decode leaves no broken frames, only silence. Two or more channels that were carrying traffic (some twenty frames a second or more) and have decoded nothing for three visits running, with no other channel still working, read `DEGRADED` 58 with the "stopped at once" headline, for about a minute; after that a silent band is a quiet band. It is deliberately under the alarm line: a power cut that takes out two access points looks the same.

Limits. The ceiling is the harshest in Pharos, because this detector reasons about frames that did not arrive, and a receiver that was elsewhere did not hear them either: hopping thirteen channels on the ring it is 36, which is `DEGRADED` and a possible attack, never an interrupt. `DENIAL` is reached only by a receiver held on the channel. A jammer that is pure noise is seen only as the band stopping, never as noise (this radio has no noise meter), and not at all where one channel was the only busy one. A jam of a place whose only network is fainter than -78 dBm reads as distance. A microwave oven, a video sender, a neighbour's outdoor bridge and a failing radio all produce the degraded picture.

### Whisper - "Hidden sound beacons"

Measures energy in four narrow bands at 18, 19, 20 and 21 kHz, plus 1 kHz to check the microphone is alive. It keeps no audio: samples become band levels and are discarded.

Bands: `QUIET` 0-19, `TRACE` 20-39, `TONE PRESENT` 40-59, `PERSISTENT` 60-74, `BEACON LIKELY` 75-100 ("Inaudible beacon. Move and retest."). Families: **LEVEL**, **TONE** (one band, not broadband noise), **AGAIN** (it recurs).

**AGAIN** is a claim about seconds: the tone was there in four or more quarter seconds, the first and the last at least two seconds apart. One chirp, a second of tone, or four chirps inside two seconds are a tone and not a beacon.

A tone that never changes is not signalling. One that filled every quarter second from its first to its last (but for its starting and stopping) is marked "steady: often equipment" and stops at 59, `TONE PRESENT`. A tone that comes and goes is what reaches `BEACON LIKELY`.

A tone already sounding when listening begins is heard: each band starts from the second loudest of the four, not from its own first reading, so a band with a tone in it does not become its own floor (and a band whose first reading happened to dip does not read as 30 dB "above" for the next few seconds).

Limits. The ceiling is 92, 66 in a loud room (harmonics), 62 when the strongest band is 21 kHz ("at the edge of mic range"), 45 with too little history. Without recurrence it cannot pass 66. Nothing above about 22 kHz exists to this microphone. If the audible band is silent too it shows `MIC SILENT` and reports nothing as a reading. Power supplies, monitors and rodent deterrents live at 19 kHz, which is why a tone merely being present is only `noted`. A beacon that is one unbroken tone reads as equipment; so does one whose gaps are shorter than about a seventh of a second, which the level meter smooths over. A tone already on is measured against what leaks into the neighbouring bands, so it shows some 30 dB of margin at most.

### Sentinel - "What changed here"

Tap `REMEMBER HERE` to adopt the networks in view as a baseline (60 seconds of learning). Later sweeps are compared against it: new, missing, downgraded, upgraded, moved, renamed. The baseline holds 64 radios, as many as the sweep; if it was ever cut short, "new networks" reads "can't tell" and the headline is "More radios here than the baseline holds: a new one would not show". One newcomer is still claimed in that state: a radio that needs no key, wearing a name whose every remembered radio needed one. A newcomer with the same protection as the name it wears is not, because it may be a radio the baseline left out. WPS heard for the first time in a later sweep is a note ("WPS heard since"), not a downgrade: routers announce it in some frames and not others. The baseline is lost at power-off.

Bands: `UNCHANGED` 0-14, `DRIFT` 15-39, `NOTABLE` 40-69, `INVESTIGATE` 70-100. Headlines: "A network is weaker than when you adopted the baseline"; "A new radio here looks wrong"; "Something changed that is worth a look"; "Ordinary churn since the baseline"; "The estate looks as you left it". Without a baseline it shows `NO BASELINE` and compares nothing.

A network that was protected and is now open scores 90; one that lost 802.11w scores 75. A missing network scores lowest, because not hearing something is weak evidence.

### Spectrum and Footprint

**Spectrum** shows which 2.4 GHz channels are busy ("Heard in passing while hopping, so a rough figure."). It is a map, not a detector.

**Footprint** grades whatever deauthentication activity it hears twice from the same frames: as a defender camped on the channel would see it, and as a hopping one would ("A hopping defender would miss it." / "A defender sees this either way."). It is aimed at someone testing their own tooling. Its score describes that tooling, not a threat to you, so the ring never reads more than `noted`.

## 4. Devices and tools it can name

Every name below is a match on something a device broadcasts. None is proof of what the device is doing.

### Attack hardware (Rival)

| Name on the glass | Recognised by | Note |
|---|---|---|
| `Flipper Zero` | Bluetooth service 0x3081, 0x3082 or 0x3083 (black, white, transparent; survives a rename), 0x3080, a name starting "Flipper", or a public address beginning 0C:FA:22 (the remote-control profile; shown by the name it gives) | "Sub-GHz, NFC, IR unheard" |
| `rogue-AP box` | Wi-Fi address prefix 00:13:37, or a name containing "pineapple", "hak5", "mk7_", "mk7-", "wifipineapple" | The prefix is not registered to Hak5; the match rests on field reports |
| `cable implant` | A network named exactly "O.MG" | A renamed cable is not seen. Not proof. A quiet result says nothing about a cable |
| `Pwnagotchi` | Its beacon's own elements, the address de:ad:be:ef:de:ad, or the name | "collects handshakes" |
| `deauther` | A name containing "pwned", "deauth", "marauder", "evilportal" | "named for its attack" |
| `open dev AP` | An Espressif development board offering an open network | Low grade; not shown on the front page |
| `serial bridge` | Bluetooth service 0xFFE0, or module names such as HC-05, HC-08, JDY-, AT-09, HM-10, BT05 | Low grade. Never called a skimmer |
| `dev board` | An Espressif address prefix beaconing, or names starting "esp32", "esp-", "nodemcu", "m5stack", "wemos" | "a dev board, often fine". Low grade |

Flipper, rogue-AP box, cable implant, Pwnagotchi and deauther are filed as `HACKING TOOL` at MEDIUM and appear on the front page. The other three are parts found in hobby projects and door locks; they are filed LOW and stay inside Rival.

**Pairing-popup spam families** recognised in a flood: Apple Nearby Action, Apple Proximity Pairing, Google Fast Pair, Microsoft Swift Pair, Samsung EasySetup (the earbud and watch prompts; other Samsung data is not counted).

**Deauthentication tool signatures** (shown on Watch's case file as "tool"): `Marauder` (a fixed sequence and duration pair used by the Marauder family), `templated`, `no seq set`, `TKIP`, or `unknown`. "same radio as" names a transmitter only when exactly one radio matches the forger's signal level within 4 dB; otherwise it reads "N alike" or "not heard". Attribution confidence stops at 85.

### Trackers (Vigil)

| Name | Recognised by |
|---|---|
| `Find My` | Apple Find My advert, owner's device recently near |
| `Find My (lost)` | The same advert in its separated form |
| `Tile` | Tile service identifiers |
| `SmartTag` | Samsung SmartTag service (never from Samsung's company ID alone) |
| `Chipolo` | Chipolo service identifiers |
| `Find My Device` | Google's finder network frame |
| `Google tag, lost` | The same, in unwanted-tracking mode |
| `Pebblebee` | Advertised name |
| `tracker tag` / `tracker (lost)` | The standard unwanted-tracking advert, network not known |
| `proximity beacon` | Eddystone; named and dismissed, never counted as a tag |

"Lost" or "separated" is the tag's own statement that it is away from its owner's phone. It adds six points; it is not by itself evidence of following.

A tag can also state the opposite: that its owner is beside it (the short Find My message, or the near-owner bit of the standard unwanted-tracking advert). Such a tag is your own AirTag, the earbuds you are wearing, or a companion's. It is listed with its places and filed as nearby, and it is held at `SEEN`. Only the statement itself is believed, and one advert without it removes the allowance for that address for good. A planted tag cannot use this: away from its owner it switches to the separated message by itself.

### Cameras, glasses and drones (the catalogue)

These are **manufacturer address-prefix matches**: the first three bytes of a Wi-Fi address, checked against the IEEE registry. A match says who registered the address block. It does not say the unit is recording, and the source is explicit that it is never evidence of wrongdoing.

The table holds 255 blocks, 235 under CAMERAS and 20 under DRONES. Every row was cut from the registry by registrant, and `tools/check_catalogue.py` re-checks every row against the live registry.

**Cameras and surveillance equipment**

| Name | Grade | Prefixes |
|---|---|---|
| Axon body camera | HIGH | 1 |
| Digital Ally body cam | HIGH | 1 |
| WatchGuard body cam | HIGH | 1 |
| Flock plate reader | HIGH | 1 |
| Verkada camera | HIGH | 1 |
| Arlo camera | HIGH | 3 |
| Wyze camera | HIGH | 5 |
| Reolink camera | HIGH | 1 |
| Axis camera | HIGH | 4 |
| Hikvision camera | HIGH | 87 |
| Dahua camera | HIGH | 32 |
| Uniview camera | HIGH | 5 |
| Tiandy camera | HIGH | 3 |
| Hanwha camera | HIGH | 2 |
| Vivotek camera | HIGH | 1 |
| Mobotix camera | HIGH | 1 |
| i-PRO camera | HIGH | 1 |
| INSTAR camera | HIGH | 1 |
| Amcrest camera | HIGH | 3 |
| Lorex camera | HIGH | 1 |
| Swann camera | HIGH | 1 |
| Blink camera | HIGH | 6 |
| YI camera | HIGH | 1 |
| GoPro camera | HIGH | 8 |
| Insta360 camera | HIGH | 1 |
| DJI Osmo camera | HIGH | 2 |
| Pro-Vision camera | HIGH | 1 |
| 70mai dash camera | HIGH | 2 |
| BlackVue dash camera | HIGH | 1 |
| Thinkware dash camera | HIGH | 1 |
| ShotSpotter sensor | HIGH | 1 (an acoustic sensor, counted under CAMERAS) |
| Genetec security kit | MEDIUM | 2 |
| Meta device, glasses? | MEDIUM | 13 |
| Ring device, camera? | MEDIUM | 13 |
| EZVIZ device, camera? | MEDIUM | 16 |
| Rhombus security kit | MEDIUM | 1 |
| Avigilon security kit | MEDIUM | 1 |
| Bosch security kit | MEDIUM | 2 |
| SimpliSafe security kit | MEDIUM | 1 |
| Neology plate reader? | MEDIUM | 1 |
| Luxottica glasses, camera? | MEDIUM | 3 |
| Vuzix glasses, camera? | MEDIUM | 1 |
| Snap device, glasses? | MEDIUM | 1 |

A "camera" from a company that also sells recorders may be the recorder. Dash cameras, action cameras and camera glasses are counted here too: the name on the glass says which.

**Drones**

| Name | Grade | Prefixes |
|---|---|---|
| Skydio drone | HIGH | 1 |
| DJI device, drone? | MEDIUM | 14 |
| Parrot device, drone? | MEDIUM | 5 |

A drone is named by the maker of its radio and by nothing else. Pharos does not decode Remote ID, so it has no serial number, height or pilot position, and the card says only that a radio from a drone maker is near: the aircraft or its controller, flying or not. Many drones talk to their controller on a link that is not Wi-Fi and will not be heard at all.

HIGH means the block belongs to a company that makes essentially one kind of thing. MEDIUM means the block is right and the product is an inference, and the name says so with a question mark or the word "kit". Four limits matter:

- Only two detectors offer addresses to the catalogue: Census (access points it has graded) and Probe (devices sending probe requests; off by default). Bluetooth advertisers are not offered to it.
- A randomised address never matches, so a device using one is missed.
- A company that owns a camera brand and makes many other things on the same blocks is left out (Amazon, Google, TP-Link, Anker), so its cameras are not named. Blink is matched only on the blocks registered to Blink.
- A camera from a maker not in the table is not named here. Roster's `UPLOADING` test is the only thing that speaks to it.

### Makers and classes (Roster)

Roster's maker table is a short curated list: Apple, Samsung, Google, Amazon, Ring, Espressif, Raspberry Pi, Intel, TP-Link, Ubiquiti, D-Link, Netgear, Belkin, Meraki, Wyze, ACTi, Axis, Dahua, Hikvision, Sonos, Withings, Roku, Canon, Epson, Brother, HP, Fitbit, Garmin. A device not in it is "unknown". When an access point states its own maker and model in its beacon, that wins over the table.

Classes: phone, computer, access pt, router, IoT device, camera, TV / media, printer, wearable, unknown. The list is coarse on purpose. A Bluetooth-only device with no stated appearance is assumed to be a wearable. One that states an appearance this list has no class for (a keyboard, a sensor, a scale) is shown as unknown, and the class does not depend on which of its adverts was heard first. Roster's "camera" class is a statement about the maker's usual product and does not create a camera card.

## 5. What it cannot see

Each of these is stated in the source.

- **5 GHz and 6 GHz Wi-Fi.** The radio is 2.4 GHz only. Most modern traffic has moved up. A quiet screen is not a quiet building.
- **Most of the air, most of the time.** One receiver, one channel at a time. A single frame on a channel it is not on is missed. Ceilings are lower while hopping for exactly this reason.
- **Bluetooth Classic.** Only Low Energy adverts are heard. The serial modules found in real card skimmers are Classic, which is why there is no skimmer category and a serial bridge is never called one.
- **Sub-GHz, NFC, infrared, iButton, cellular, LoRa.** No receiver for any of them. A Flipper using those radios is silent here.
- **Anything not transmitting.** A device that is switched off, in a shielded bag, or purely listening (a passive handshake sniffer, a camera recording to a card) gives nothing to hear.
- **Drones, mostly.** A drone is found only by the maker of its Wi-Fi radio (three makers; see the catalogue above), and only when that radio is an access point Census has graded or a device Probe has heard. A drone on its maker's own long-range link, or from any other maker, raises nothing. A Remote ID decoder is being written and is **not yet** part of the firmware, so Pharos reads no serial number, height or pilot position.
- **Renamed or re-addressed hardware.** Name matches fail on a rename; prefix matches fail on a randomised address.
- **A careful evil twin.** Same settings, same channel, synchronised clock: Twin has nothing left to measure.
- **Sound above about 22 kHz**, and anything near 21 kHz is at the edge of the microphone.
- **Encrypted content.** Pharos reads frame envelopes. It never reads payload and cannot test a device for a vulnerability.
- **The past.** Findings, baselines and "mine" tags are held in memory and are gone at power-off.

## 6. How to rehearse a warning

The device can play a scripted attack to its own detectors. The frames are generated in memory and fed down the same path as frames off the air; **nothing is transmitted** and there is no code path from a drill to an antenna.

On the serial console:

- `drill` lists the scenarios.
- `drill N` plays one.
- `drill stop` ends it and clears what it raised.

| N | Scenario | Aimed at | What it shows |
|---|---|---|---|
| 0 | Calm network | - | What normal looks like |
| 1 | Roaming estate | Twin | Many radios on one name is not an attack |
| 2 | Deauth flood | Watch | A flood earning several families |
| 3 | Proven forgery | Watch | A contradiction that may alarm even while hopping |
| 4 | Evil twin | Twin | An alarm needs the posture gap, not just an odd radio |
| 5 | Probe leak | Probe | A device broadcasting its history |
| 6 | Fake network flood | Mirage | Volume alone is a busy street; three families is a flood |
| 7 | Bait network | Karma | A radio that says yes to every name |
| 8 | Pairing spam | Rival | Overheard prompts are a lead; Rival's own turn is the judge |
| 9 | Handshake grab | Harvest | A disconnect then a handshake, repeated, is a capture |
| 10 | PMKID harvest | Harvest | Silence only counts when the receiver stayed to hear it |
| 11 | Network tampering | Tamper | One odd frame is noted; three kinds at one network are somebody's hand |

What to expect:

- Everything a drill raises is marked. Card titles are prefixed `DRILL - `, the card says "this is only a drill" and the front page says "this is a drill - all is well". In scenarios 0-5 and 11 the networks are named `DRILL-NET`.
- A drill is heard by the detector on screen and by every armed detector. A scenario aimed at a detector that is switched off (Probe, by default) raises nothing until you arm it or open it.
- The interrupt rule in section 1 applies unchanged, so the pairing-spam drill ends as a possible attack on the front page, not an interrupt.
- The two handshake drills play on networks of their own (`DRILL-NET 1` to `4`), which announce no management-frame protection. The other drills' home network announces it, and Harvest discounts a forced rejoin on a network that does, for ten minutes: on one shared address the handshake grab was never called after another drill.
- The Bluetooth drill is thinned by the scan that is really running, so it is overheard at a tenth of the air until Rival takes its turn, as it would be in a room.
- After `drill stop`, or when the script ends, the findings stay marked while the detectors' windows drain and are then cleared with the toast "drill over": about 25 seconds for most Wi-Fi drills, 65 for the Bluetooth one, 125 for the fake-network flood, 135 for the two handshake ones. A drill started while an earlier one is still waiting to be cleared puts that clearing off until it is stopped itself.

The **Footprint** page has its own drill button (`NEXT DRILL` / `GO LIVE`) that steps through scenarios 0-5 and labels the result "drill, not this room".

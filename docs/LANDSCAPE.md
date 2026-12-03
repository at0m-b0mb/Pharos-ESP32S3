# The landscape: what defensive tools detect, and where Pharos stands

Surveyed 2026-12-01 from each project's own README, documentation and source headers: SquachWatch-CYD, Kismet, nzyme, OpenWIPS-ng, WAIDPS, AntiHunter, SignalSweep, the small deauth detectors, AirGuard and the IETF DULT drafts, BLE-Doubt, Flock-You, DeFlock, OUI-SPY, GhostBLE, the Remote ID receivers, the published hidden-camera research and the commercial handhelds. Ideas and public signature facts only - several of these are GPL or AGPL and Pharos is MIT, so no code was read for copying. A second pass checked every row against the Pharos source; where it disagreed with the first, the correction is what is recorded here.

This file is a snapshot. The plan that follows from it is in [ROADMAP.md](ROADMAP.md).

## The short version

Of 78 distinct detections and user features found anywhere in the survey, Pharos **has 27**, has **22 in part**, and **lacks 29**.

**Closed since this was written (2026-12-03):** every armed detector now overhears every frame, whoever holds the radio, and Bluetooth is heard in the background all the time; see [DETECTIONS.md](DETECTIONS.md) for how the device behaves today. What follows is the survey as it stood, kept because it is why that work was done. The single largest gap was architectural, not a missing signature: **a frame reached one detector, the one holding the radio.** Every always-on tool in the survey runs all of its rules on every frame. Until that changes, most of the rows below marked *has* are true for about five seconds in every thirty.

## Where Pharos already leads

- Receive-only is provable, not promised: four fence mechanisms audited in CI and shown on the System lens. SquachWatch, SignalSweep and WiFi Canary all transmit somewhere (active scans, adverts, update checks); Canary's own docs admit an early version did so while claiming otherwise.
- Dwell-independent evidence: an unprotected deauth on an 802.11w-required network alarms at 88 while hopping. Among the surveyed tools only nzyme judges individual frames this way; every small device uses counts.
- Confidence ceilings tied to how much of the channel was actually heard, and no 'safe' wording anywhere. The UCL study found overclaiming and false reassurance are the category's worst failure; no competitor encodes this in arithmetic.
- Deauth judged on four families (rate, shape, forgery, aftermath) with benign twins in the test suite. Competitors use one threshold and accept false trips (SignalSweep raised its threshold to 30 because real APs reach 24).
- Attribution: which physical radio sent the forgery (unique signal-level match) and which tool template. Only AntiHunter and nzyme do the tool half; nobody surveyed does the radio half.
- Evil twin by clock skew plus posture plus beacon structure, with roaming scored zero. SquachWatch's rule passes any twin that copies the encryption and trusts whichever AP it heard first.
- Tracker following rule that needs no GPS and is gated by an IMU; measured at 0 false follows in 200 home sits. Only SquachWatch has a comparable GPS-free rule, and it has no motion gate.
- Detectors nobody else on a small device has: handshake/PMKID harvest, jam-versus-busy triage (energy against decodability), network grading A+..F, WPS model and PIN exposure, probe-leak privacy, ultrasonic beacon detection with no audio kept, multi-stage correlation (Aegis).
- A signature catalogue where every row cites its registry source and is re-audited, with an own-chip guard and a randomised-address guard. SquachWatch's own audit found most of its Flock prefixes were not Flock's; third-party testing ranks OUI lists as the noisiest method.
- Explanation quality: keeper mood derived from the verdict, finding cards with what / how sure / what to do, an attack that is named, held and declared over. The UCL study says named devices and clear instructions are what make detectors usable.
- Verification depth: about 200,000 host checks, parser and verdict fuzzers under sanitizers, screens photographed off the real panel each release.
- Training on the real engines (Range, Footprint) - a use the others do not serve.
- Tamper-evident, redacted-at-write evidence design (engine level; storage still to be mounted).

## Where others lead

- Always listening with every rule: SquachWatch, Kismet, nzyme and SignalSweep run all detectors on every frame. Pharos gives each detector a 5 s turn and routes frames to one lens; eight detectors are disarmed in the default ring. This is the gap behind the 'short attack' worry.
- BLE and Wi-Fi together all the time (SquachWatch, Flock-You). Pharos hears BLE only during three lenses' turns, so tracker and spam detection are duty-cycled twice over.
- Breadth of fast Wi-Fi rules: Kismet and nzyme have one-frame and sub-second checks Pharos lacks - broadcast-deauth latch, channel-switch spoofing, malformed elements, per-BSSID fingerprint change, mirrored frames - and AntiHunter has auth, assoc, probe and SAE floods.
- Tracker detail: AirGuard and SquachWatch read owner state for every vendor and cover the DULT standard advert and several more UUIDs; AirGuard bridges Samsung address rotation.
- Surveillance signatures beyond OUI: Flock-You's wildcard-probe tiers, Axon and Meta BLE company IDs and UUIDs, Raven UUIDs, hidden-camera and dashcam SSID patterns. Pharos matches these devices by OUI only, which misses anything using random BLE addresses.
- Drones: SquachWatch, Sky-Spy and GhostBLE decode Remote ID on air today. Pharos has an unwired, unproven decoder.
- Living with alerts: SquachWatch has ignore, timed snooze, auto-snooze with a 'only if nearer' rule, a confidence filter setting and a one-device hunt mode. Pharos has mute-for-an-hour, acknowledge and 16 unsaved 'mine' slots.
- Memory: SquachWatch keeps about 1,800 sightings and boot history in flash; Pharos forgets everything at power-off.
- Device security and updates: SquachWatch has PIN lock, privacy mode, duress wipe and signed OTA with rollback.
- Hardware reach: 5 GHz on C5 boards, GPS and LoRa on others, vibration on watches, $15 entry price and more than 20 supported boards. Commercial tools add Bluetooth Classic and cellular.
- Community and cadence: 577 stars, 22 contributors, a release every few days.

## The matrix

Value and effort are 1 to 5. *Minimum* is the least listening that can decide it.

### Architecture

| Feature | Who has it | Pharos | Method | Minimum | Value | Effort |
|---|---|---|---|---|---|---|
| Every detector sees every frame, all the time | Kismet, nzyme, SquachWatch, SignalSweep, WiFi Canary, AntiHunter (defend mode) | missing: pharos_radio.h: "Every frame goes to ONE lens - the active one"; the ring gives each watch a 5 s slice (pharos_tower.h). Only disconnect frames are tallied for everyone (fd0b480). | One ingest path fans each frame out to all detectors; the UI only chooses what to show | n/a (enabler) | 5 | 4 |
| Wi-Fi and BLE listening concurrently, always | SquachWatch (75/100 BLE share), Flock-You (10% BLE), SignalSweep, Yorkie-Pro | partial: BLE scan runs only while Vigil, Rival or Roster holds the radio (CAP_BLE_SCAN gate, pharos_radio.c); 30/60 ms passive when on. | Shared-radio coexistence with a fixed BLE window inside the Wi-Fi sweep | n/a (enabler) | 5 | 2 |
| Evidence-triggered channel lock / pre-emption | None documented (small_detectors report: an open gap) | partial: Besides ring pre-emption (components/pharos_ui/pharos_ui.c:3871-3886: >=6 disconnects in 2 s, at most once per 15 s, passes pharos_lens_hint_channel), Watch itself auto-locks: it camps for WATCH_LOCK_MS 20 s on the chann | First suspicious frame parks the receiver on that channel for a bounded hold | 1 frame to trigger, then hundreds of ms on-channel | 5 | 3 |
| Weighted hopping (1/6/11 or traffic-proportional) | Kismet (weighted list), WiFi Canary (1/6/11 only), Flock-You (11/6/1), SquachWatch (busy channels longer), Eye Spy | missing: PHAROS_HOP_WEIGHTED exists only as an enum value (components/pharos_radio/include/pharos_radio.h:54). The only assignments to .hop are SURVEY (components/pharos_radio/pharos_radio.c:93) and CAMP (pharos_radio.c:105). hop | Spend dwell where frames land; 1/6/11 get about 16% each instead of 7.7% | n/a | 4 | 2 |
| Home-channel interleave / defend one network | AntiHunter (defend mode parks on own channel), Evil-M5 (static mode), Kismet APSPOOF | partial: Ward (lens_ward.c) camps on one chosen network, but it is disarmed by default and takes the whole radio. | Visit the guarded channel every other slot: 50% airtime there, full sweep of the rest every ~2.4 s | Any burst on the home channel longer than one dwell is certa | 5 | 2 |

### Wi-Fi attack

| Feature | Who has it | Pharos | Method | Minimum | Value | Effort |
|---|---|---|---|---|---|---|
| Deauth/disassoc flood by rate | Kismet, OpenWIPS-ng, WAIDPS, nzyme, Spacehuhn, Canary, SignalSweep, AntiHunter, SquachWatch, Marauder, Fingbox | **has**: Watch RATE family with dwell-derived ceiling (pharos_watch.h). | Count disconnect frames per BSSID/source in a window (5-30 frames in 1-10 s) | 0.5-5 s on-channel | 5 | 1 |
| Sub-second burst shape (gaps, 12-in-1 s, CUSUM) | AntiHunter (8 gaps <=150 ms; 12 in 1 s per pair), OpenWIPS-ng (10 in 500 ms), Tartakovsky CUSUM (0.2 s delay) | partial: Watch already has a 500 ms per-victim run metric: max_burst = longest run of disconnects at one destination with <=500 ms spacing (components/pharos_engine/pharos_watch.c:525-565, published :593; header pharos_watch.h:24 | Judge inter-frame gaps or a change-point statistic instead of a windowed average | 0.2-1 s on-channel | 5 | 3 |
| Broadcast deauth as a low-count rule | Kismet BCASTDISCON (1 frame), OpenWIPS-ng (1 frame), Canary (5), SquachWatch (6) | partial: broadcast_permil feeds the SHAPE family (pharos_watch.h:244) but one family is capped at 45; no one-frame latch. | Any disconnect addressed to ff:ff:ff:ff:ff:ff is noted at once | 1 frame | 4 | 1 |
| Unprotected deauth on an 802.11w-required network | nzyme UNPROTECTED_FRAME, Kismet (scopes flood to non-MFP) | **has**: PW_FORGE_MFP_PROOF, ceiling 88 while hopping (pharos_watch.h:119,168). | Beacon RSN says MFP required; a cleartext disconnect naming that BSSID is a contradiction | 1 frame plus learned beacon | 5 | 1 |
| Sequence-number forgery tests | Guo and Chiueh, AntiHunter (fixed seqCtrl) | **has**: PW_FORGE_SEQ_ORDER, PW_FORGE_SEQ_FROZEN. | Forged frames do not continue the AP's own 12-bit counter | A few frames while parked | 4 | 1 |
| Signal-level mismatch on forged frames | nzyme SIGNAL_MISMATCH (20 dB), Sheng et al. | **has**: PW_FORGE_RSSI_SPLIT, and pharos_attrib.h goes further by naming the unique radio at that level. | Frame arrives at a level unlike the claimed transmitter's profile | 1 frame plus level history | 3 | 1 |
| Client still talking after disconnect | Kismet DISASSOCTRAFFIC, Bellardo and Savage | partial: Pharos AFTERMATH is a different test from Kismet DISASSOCTRAFFIC. It counts auth/assoc/reassoc REQUESTS as 'rejoins' (components/pharos_engine/pharos_watch.c:317-321) and correlates them with the 3 s after a burst (pharo | Data from the 'disconnected' client afterwards means the frame was not genuine or not effective | 5-10 s on-channel | 4 | 1 |
| Mirrored disconnect frames (both directions) | nzyme MIRRORED_FRAMES (5 s) | missing: Not among the PW_FORGE_* flags; no match for it in the engine sources I searched. | Same pair deauthed AP-to-client and client-to-AP within seconds - the injector's habit | 2 frames | 3 | 1 |
| Attack-tool attribution from frame template | AntiHunter, nzyme bandits (fingerprint hashes) | **has**: pharos_attrib.h: constant duration/sequence signatures (Marauder / Evil-M5 family). | Injectors hard-code duration and sequence fields | A few frames | 3 | 1 |
| Authentication flood | AntiHunter (60 frames or 16 sources in 5 s), nzyme (250 transmitters), WAIDPS, Snort-wireless | missing: No match in sources. | Count auth frames and distinct sources to one BSSID | 5 s | 3 | 2 |
| Association / assoc-sleep flood | AntiHunter (4 sources or 8 frames in 5 s), WAIDPS | missing: No match in sources. | Count (re)association requests and distinct sources | 5 s | 2 | 2 |
| Probe-request flood | WiFi Canary (40/80 in 10 s), AntiHunter (10/40 in 5 s) | missing: Probe lens is about privacy leakage, not rate. | Probe requests per window, distinct sources | 5-10 s | 2 | 2 |
| WPA3 SAE commit flood | AntiHunter (threshold unpublished) | missing: SAE is only read as a posture flag (PHAROS_RSN_F_SAE). | SAE commit frames from many spoofed sources | Seconds | 2 | 2 |
| EAPOL-start / EAP-failure flood | nzyme (20 non-retry; 5 failures), WAIDPS (>5) | missing: Harvest tracks handshake cycles, not floods. | Count EAPOL starts and EAP failures | Seconds to minutes | 2 | 2 |
| Forced-handshake capture cycle | WAIDPS, AntiHunter (forced handshake), nzyme (precursor) | **has**: Harvest PH_FAM_FORCED / REPEAT / BREADTH (pharos_harvest.h). Armed in the default ring: it overhears under every other watch and camps when it has something to judge. | Disconnect followed tightly by a 4-way handshake, repeated | One cycle, a few seconds on-channel | 4 | 1 |
| Clientless PMKID solicitation | AntiHunter (experimental) | **has**: Harvest PH_FAM_PMKID. | Association that solicits message 1 and never completes | One exchange | 3 | 1 |
| WPS PIN brute-force in progress | Kismet WPSBRUTE (>5 M3), WAIDPS | missing: WPS exposure is read from beacons (pharos_wps.h); no M3 counting found. | Count WPS M3 messages from one sender | Minutes | 2 | 2 |
| Channel-switch-announcement spoof / flood / channel 14 | Kismet DOT11CSASPOOF/CSAFLOOD/CSACH14, nzyme channel-switch rules | missing: No match in sources. This is the disconnect vector that survives 802.11w. | CSA to an invalid channel (1 frame), TSF inconsistent with the AP's beacons, or >2x allowed rate in 2 s | 1 frame to 2 s | 4 | 3 |
| Malformed-element / driver-exploit signatures | Kismet (MBSSID, RSNLOOP, WMM, LONGSSID, FORMATSTRING and others), OpenWIPS-ng (fragments, DS bits, reserved subtype) | missing: Parsers are fuzzed to survive such frames (README) but nothing reports them as findings. | Length and structure checks on one frame | 1 frame | 3 | 2 |
| Beacon / SSID flood | Canary (15/30 new SSIDs in 30 s), AntiHunter (40 strong BSSIDs in 10 s), WAIDPS, Kismet flood path | **has**: Mirage with a learned room baseline (CHANGELOG v4.1.1). | New-network churn against a baseline | 10-30 s | 3 | 1 |
| Jamming / interference | AntiHunter (noise floor +8 dB), Kismet CHANNOISE (retry share) | **has**: Squall: energy versus decodability plus retries (pharos_squall.h). Disarmed in the default ring. | Loud but barren channel, sustained | Several dwells | 4 | 1 |

### Impostor AP

| Feature | Who has it | Pharos | Method | Minimum | Value | Effort |
|---|---|---|---|---|---|---|
| Evil twin: same name, weaker or different security | WiFi Canary (score), SquachWatch (vendor + encryption), WatchTower, Fingbox, nzyme SECURITY_SUITE | **has**: Twin PT_FAM_POSTURE; multiplicity scored zero for roaming (pharos_twin.h). | Compare posture and vendor across radios wearing one SSID | Beacons from both radios | 5 | 1 |
| Evil twin: clock skew / TSF jump | Jana and Kasera, AntiHunter (TSF_RESTART, NONMONO), Kismet BSSTIMESTAMP | **has**: pharos_skew.h, minimum-offset estimator; re-confirmed window (CHANGELOG v4.1.1). | The crystal behind a BSSID changed rate, or the offset jumped | 2 beacons for a jump; 50-100 for skew | 4 | 1 |
| Beacon fingerprint change on a known BSSID | nzyme FINGERPRINT (SHA-256 of capability fields), Snappy | partial: Twin compares beacon structure across siblings (pharos_twin.c:300); no stored per-BSSID fingerprint found. | Hash stable beacon fields; alarm when a known address presents a new hash | 1 beacon against state | 4 | 2 |
| Same BSSID on two channels / channel change | AntiHunter (two-channel twin), nzyme MULTIPLE_CHANNELS, Kismet CHANCHANGE and PROBECHAN | partial: Sentinel PS_CHANGE_MOVED against an adopted baseline only; Watch follows the DS channel for lock-on. | DS-channel field differs from the learned one for that address | 1 beacon against state | 3 | 2 |
| Security downgrade on a known AP | Kismet CRYPTODROP/ADVCRYPTCHANGE, Canary (rank drop), nzyme | **has**: Sentinel PS_CHANGE_DOWNGRADE - needs REMEMBER HERE, session-only, disarmed by default. | Compare advertised suite with stored posture | 1 beacon against state | 4 | 2 |
| Site baseline: new / missing / renamed radios | nzyme (approved lists, 5 min dwell), WatchTower, Bastille, Kismet DEVICEFOUND/LOST | **has**: Sentinel (pharos_sentinel.h). No NVS key for a baseline, so it does not survive a reboot. | Diff the current sweep against an adopted profile | One full sweep | 4 | 2 |
| Karma / multi-SSID responder | Kismet DOT11KARMA, SignalSweep (4 SSIDs/60 s), Marauder MultiSSID (3), GhostESP (2), WAIDPS | **has**: Karma: breadth, absence, echo, impostor (pharos_karma.h). Armed by default, and listening under every other watch. | One radio answers names it never beacons, right after they are asked | Up to 60 s | 4 | 1 |
| Look-alike SSID | nzyme SIMILAR_LOOKING_SSID (metric undocumented) | missing: No match in sources. | Edit distance / homoglyph compare against guarded names | 1 beacon | 3 | 2 |

### Attack hardware

| Feature | Who has it | Pharos | Method | Minimum | Value | Effort |
|---|---|---|---|---|---|---|
| Pineapple fingerprint | Kismet KARMAOUI, Canary, GhostESP, Marauder PineScan, nzyme bandits, SquachWatch | **has**: Default names and Hak5 00:13:37 (pharos_rival.c:91,822). The x:13:37 middle-byte and capability-0x0001 variants were not found. | OUI, default SSID, beacon template | 1 beacon | 3 | 1 |
| Pwnagotchi | Marauder, SquachWatch, nzyme (element 222), Canary, Evil-M5, nyanBOX | **has**: Parsed in pharos_radio.c:530 and pharos_event.h:54 (peer elements plus de:ad:be:ef:de:ad). | Beacon with its peer-advertisement element | 1 beacon | 3 | 1 |
| Flipper Zero by BLE | Wall of Flippers, SquachWatch, Kismet, GhostBLE, Yorkie-Pro, BLE-Spam detector | **has**: Rival PRV_KIND_FLIPPER with a forged-names guard during floods (pharos_rival.h). | Service UUIDs / name in the advert | 1 advert | 3 | 1 |
| Implants, deauther boards, dev-board rogue APs | nzyme bandits (O.MG, Marauder, Evil Portal), SquachWatch HACKER | **has**: Rival kinds IMPLANT, DEAUTHER, ROGUE_AP, DEV_BOARD. | Default names and open networks from maker boards | 1 beacon or advert | 3 | 1 |

### BLE attack

| Feature | Who has it | Pharos | Method | Minimum | Value | Effort |
|---|---|---|---|---|---|---|
| BLE pairing-popup spam | Wall of Flippers (>25 hits / 5 s), SignalSweep (8 MACs in 5 s at -80 dBm), BLE-Spam detector, SquachWatch, Nozomi | **has**: Rival: Apple, Fast Pair, Swift Pair, Samsung pairing codes plus address churn and one-radio coherence (pharos_rival.c:163-680). | Pairing payload family across many short-lived addresses | About 5 s | 3 | 1 |
| Fake-tracker storm collapsed into one alert | SquachWatch spam_watch (evidence halves every 90 s), SignalSweep tag flood | partial: A tag that is merely nearby is written to the sightings book at PH_CONF_LOW (components/pharos_ui/pharos_ui.c:3350), below the fixed default filter PH_CONF_MED (components/pharos_core/include/pharos_conf.h:97), so a stor | Many tracker-type addresses heard briefly and never again | Tens of seconds | 3 | 2 |

### Tracker

| Feature | Who has it | Pharos | Method | Minimum | Value | Effort |
|---|---|---|---|---|---|---|
| Tracker identification: AirTag/Find My, SmartTag, Tile, Chipolo, Google Find Hub, Pebblebee | AirGuard, SquachWatch, BlueSleuth-Lite, SignalSweep, GhostBLE, Yorkie-Pro | **has**: pharos_vigil.c:122-262. Eddystone is told apart from Find Hub by frame type. | Company ID, service UUID and frame type in the advert | 1 advert | 5 | 1 |
| DULT 0xFCB2, Pebblebee 0xFA25, Samsung 0xFD69, Tile 0xFD84, eufy | AirGuard, SquachWatch (0xFCB2, 0xFD84), BlueSleuth-Lite (eufy) | missing: No match for any of these UUIDs in the sources. | Additional service UUIDs and the cross-vendor standard advert | 1 advert | 4 | 1 |
| Owner state: with owner / away / not set up | AirGuard (all vendors), SquachWatch | partial: Apple's separated and owner-near messages and the DULT near-owner bit (`pv_classify` in pharos_vigil.c). Samsung state bits, Google 0x40/0x41 and the Chipolo bit are not read. | Status byte or frame type in the tracker's own advert | 1 advert | 5 | 2 |
| Following verdict without GPS | SquachWatch (3 stops, 15 min), AirGuard (needs phone location), Apple/Google (unpublished) | **has**: Vigil: 128-bit Wi-Fi landscape, move confirmed twice, IMU gate (pharos_vigil.h, pharos_motion.h). 0 false follows in 200 home sits (CHANGELOG v4.2.0). | Tag still present after the surrounding Wi-Fi set has turned over | Minutes across 2-3 places | 5 | 1 |
| Continuous-presence (gap-partition) follow rule | BLE-Doubt (10 min run, 300 m, no gap >3 min; precision 0.94) | partial: Vigil has a PERSISTENT band for long presence; the gap rule itself was not found. Vigil only listens about 5 s a minute in the default ring, so gaps cannot be measured today. | Unbroken presence over a move, split on silences | About 10 min | 4 | 2 |
| Address-rotation bridging | AirGuard (Samsung aging counter +1 per 15 min) | missing: Vigil's header says plainly that it undercounts rotating tags. | Chain successive addresses by a counter that increments predictably | Two rotations (30 min) | 3 | 3 |
| Regulars / seen on other days | SquachWatch MET BEFORE (3 calendar days), AirGuard (24 h window, 5-day repeat) | missing: No persistence, no wall clock; ROADMAP lists cross-session tracking storage as a permanent non-goal. | Persist stable identifiers with dates | Days | 3 | 3 |

### Alert control

| Feature | Who has it | Pharos | Method | Minimum | Value | Effort |
|---|---|---|---|---|---|---|
| "This is mine" / ignore list | AirGuard, SquachWatch IGNORE, Yorkie-Pro whitelisting, Apple/Google (family items), nzyme approved lists | partial: pv_mark_known is called only from pharos_lens_vigil_mark_known (lenses/pharos_lens_vigil/lens_vigil.c:357-364), whose only caller is the console glue (main/console_glue.c:162-164, wired at :273; command 'vigil mine'  | Exclude marked stable identifiers from alerts | n/a | 5 | 2 |
| Snooze, auto-snooze, re-alert only if it nears | SquachWatch (10 min-4 h; +7 dB rule), Aruba (900 s quiet), Kismet rate/burst | partial: Alert sound on / quiet for an hour, acknowledge, repeat re-alerts (CHANGELOG v4.1.0, v4.2.0). No per-item snooze found. | Per-item mute with an escape condition | n/a | 4 | 2 |
| Per-signature confidence grade and minimum-grade alert filter | SquachWatch (High/Med/Low rows; ALL/MED+/HIGH), Flock-You tiers 0-4, FlipDeFlock, Eye Spy scores | partial: Grades with sources and ph_alert_passes exist (pharos_conf.h); I found no user setting stored for the filter. | Grade belongs to the signature; alerts pass a threshold | n/a | 4 | 1 |
| User watch pattern / canary SSID | SquachWatch MY ALERT (8 patterns), Kismet SSIDCANARY and APSPOOF, OUI-SPY filters, nzyme | partial: Ward answers "is a radio that is not mine announcing my name" for one target (lens_ward.c:275). No general pattern list. | Alert when a configured name or address appears from an unexpected radio | 1 frame | 4 | 2 |

### Surveillance

| Feature | Who has it | Pharos | Method | Minimum | Value | Effort |
|---|---|---|---|---|---|---|
| Flock plate reader by registered OUI | Flock-You, FlipDeFlock, SquachWatch, OUI-SPY | **has**: pharos_catalogue.c:67, HIGH, IEEE-sourced; only Flock's own block, by design. | First three address bytes | 1 frame | 4 | 1 |
| Flock by behaviour: wildcard probes, IE signature, BLE names and company ID | Flock-You (5 tiers; 125 ms probe cadence), FlipDeFlock (Possible/Likely/Confirmed), SquachWatch | missing: Catalogue is OUI-only; no 0x09C8, Penguin, FS Ext Battery or Flock- pattern in sources. The AP and BLE paths are reported unreliable since 2026, so OUI alone is the weakest remaining method. | Wildcard probe request from a matching addr2, raised by an element fingerprint; BLE name/company as lower tier | About 750 ms across 1/6/11 | 4 | 3 |
| Axon body camera: BLE company ID, UUIDs, marker string, SSID prefixes | OUI-SPY AXEOFF, SquachWatch, FlipDeFlock, Eye Spy | partial: OUI 00:25:DF only (catalogue HIGH). No 0x034D, 0xFC81/FE6B/FE6C or BWCDEVICE in sources. | Bluetooth SIG company ID and service UUIDs in adverts | 1 advert | 3 | 2 |
| Camera glasses: company ID plus service UUID composite | Nearby Glasses, Ban-Rays, Spectacle, OUI-SPY, SquachWatch META | partial: Seven Meta OUIs at MEDIUM, named "Meta device - glasses?". Glasses use random BLE addresses, so OUI rows will rarely fire; no 0x01AB / 0xFD5F in sources. | Company ID alone = maker nearby; with 0xFD5F or payload guard = medium | 1 advert (mostly at pairing or power-on) | 3 | 2 |
| Gunshot sensor (Raven) service UUIDs | Flock-You, SquachWatch | partial: ShotSpotter OUI D4:11:D6 at HIGH; the five 0x3100-0x3500 UUIDs are not in sources. | Exact five-UUID set | 1 advert | 2 | 1 |
| Camera / doorbell / ALPR vendor OUIs | SquachWatch (97 rows, 60 Low), Eye Spy (31), OUI-SPY | **has**: 31 catalogue rows confirmed (components/pharos_engine/pharos_catalogue.c:57-109). Roster's table carries Amazon 68:37:E9 as RD_CAMERA commented 'Ring' (components/pharos_engine/pharos_roster.c:69), plus Wyze/ACTi/Axis/Da | Registry prefix with a grade | 1 frame | 3 | 1 |
| Hidden-camera setup SSIDs and dashcam hotspot names | SquachWatch (shape rules and prefixes), Eye Spy (keywords) | missing: No such patterns in sources. | SSID shape and prefix match, graded low | 1 beacon | 3 | 2 |
| Camera by traffic shape (steady uplink) | DeWiCam (2.7 s), Lumos, SCamF | partial: Roster upload-duty flag RD_EXP_STREAMING (pharos_roster.c:479), worded as what the traffic looks like. | Per-station uplink duty and frame-length pattern on encrypted data | Seconds, parked on the camera's channel | 4 | 2 |
| Camera stimulus test (wave / light change) | Wu and Lagesse, SCamF | missing: Nothing found. | Correlate a flow's bitrate with a deliberate scene change | 10-30 s guided | 4 | 4 |

### Drone

| Feature | Who has it | Pharos | Method | Minimum | Value | Effort |
|---|---|---|---|---|---|---|
| Remote ID over BLE legacy advertising | SquachWatch, Sky-Spy, GhostBLE, OUI-SPY, Eye Spy, SignalSweep | missing: components/pharos_engine/pharos_remoteid.c:238-241 decodes 0xFFFA/0x0D, but 'remoteid' appears in neither components/pharos_engine/CMakeLists.txt SRCS nor test/host/Makefile SRCS; test_remoteid() (test/host/test_remoteid | Service data 0xFFFA, app code 0x0D, 25-byte messages | 1-3 s | 4 | 2 |
| Remote ID over Wi-Fi beacon vendor element | SquachWatch, Sky-Spy | missing: pri_wifi_payload is declared at components/pharos_engine/include/pharos_remoteid.h:230 only; same unbuilt/untested state as the BLE row. pharos_radio.c promisc_cb parses vendor elements only for WPS (00:50:F2 type 4), WP | Vendor element in beacons, usually channel 6 | 1 beacon on that channel | 3 | 2 |
| Remote ID over Wi-Fi NAN and BLE coded PHY | Sky-Spy (NAN), opendroneid receiver (coded PHY) | missing: No NAN or coded-PHY/extended-scan code found. | NAN action frames on channel 6; extended scanning on the coded PHY | 1-3 s | 2 | 3 |
| Operator position and full message decode | SquachWatch, Sky-Spy, GhostBLE | missing: pri_decode / pri_state_t at components/pharos_engine/include/pharos_remoteid.h:147,199 - not compiled into firmware or host tests (see Remote ID BLE row). | Accumulate message types per aircraft; filter 0/0 and -1000 m | Several seconds | 3 | 2 |

### BLE device

| Feature | Who has it | Pharos | Method | Minimum | Value | Effort |
|---|---|---|---|---|---|---|
| BLE serial-module names (the 'skimmer' rule) | SquachWatch SKIMMER, GhostBLE, BlueSleuth-Pro, Make scanner | **has**: Rival PRV_KIND_SERIAL_BRIDGE, deliberately labelled a serial bridge and never a skimmer (pharos_rival.c:99). | Default module names in adverts | 1 advert | 2 | 1 |
| Bluetooth Classic skimmer detection | Bluetana, SparkFun scanner, BlueSleuth-Pro, Yorkie-Pro | missing: Rival sets PRV_NOTE_BREDR_BLIND and says so. | Classic inquiry, class of device, module prefixes | 5 s | 2 | 5 |

### User feature

| Feature | Who has it | Pharos | Method | Minimum | Value | Effort |
|---|---|---|---|---|---|---|
| Signal locator (hot / cold) | SquachWatch HUNT and CLOSER trend, BlueSleuth-Lite, Yorkie-Pro, Bluetana | partial: Locate works on Wi-Fi transmitters (lens_locate.c declares only Wi-Fi caps); no BLE target path found, so a tag cannot be walked down. | Smoothed RSSI trend on one address | Continuous while walking | 5 | 2 |
| Persistent event log across power cycles | SquachWatch (about 1,800 sightings + boots), AntiHunter (SD), Yorkie-Pro, Fingbox, Kismet | partial: phc_open/phc_commit (components/pharos_engine/include/pharos_chain.h:86,90) have no caller outside pharos_chain.c. No spiffs/littlefs/esp_vfs/esp_partition/fopen call exists anywhere in components/ or main/. The 'evidenc | Append-only records in flash | n/a | 5 | 3 |
| 'While you were away' / alert queue, most serious first | SquachWatch (+N MORE queue), Yorkie-Pro snapshots | **has**: Away card (pharos_ui.c:308), What I found sorted by severity, ATTACK OVER state (fd0b480). | Latched findings with times | n/a | 5 | 1 |
| Plain-language verdict with next step | UCL study (what users need); SquachWatch INFO page (SURE/LIKELY/MAYBE + reason) | **has**: Keeper, one-word headline, finding card with what/how sure/what to do (README 'Using it'). | Verdict, confidence and action on one card | n/a | 5 | 1 |
| Discreet alerts (vibration, silent mode) | BlueSleuth-Lite, Yorkie-Pro, T-Watch builds of SquachWatch | partial: Sound mute / quiet hour and a dark screen saver exist; docs/HARDWARE.md lists no vibration motor. | Haptic or light-only cue | n/a | 4 | 2 |
| Signed updates with trial boot and rollback | SquachWatch (Wi-Fi/BLE/USB OTA, 30 s trial) | missing: Single factory app partition (partitions.csv); updates are a USB web flasher. Network OTA would break the receive-only promise. | Two app slots, signature check, automatic revert | n/a | 3 | 3 |
| PIN lock, privacy mode, duress wipe | SquachWatch | missing: No match in sources. | Lock screen; hide alert detail; wipe on duress code | n/a | 3 | 3 |
| Wall-clock timestamps | SquachWatch (clock set needed for regulars), every logging tool | missing: PHAROS_BOARD_HAS_DISCRETE_RTC 0; no network to set time from. Findings carry elapsed time. | Set once over USB; keep with the SoC RTC | n/a | 3 | 2 |

### Engineering

| Feature | Who has it | Pharos | Method | Minimum | Value | Effort |
|---|---|---|---|---|---|---|
| Host tests, emulator, OUI audit in CI | SquachWatch (66 test files, sim, IEEE audit, active-scan guard) | **has**: 1,469,729 host checks, two sanitizer fuzzers, renderer, on-device screen capture, tools/check_ouis.py, fence audit. | Engines testable off-device | n/a | 3 | 1 |

### Out of reach

| Feature | Who has it | Pharos | Method | Minimum | Value | Effort |
|---|---|---|---|---|---|---|
| 5 GHz, LoRa, cellular, sub-GHz, broadband RF, lens finder, thermal | SquachWatch on C5 / T-Deck, SignalSweep C5, Yorkie-Pro, Bastille, K18 wands, SpyFinder Pro, HeatDeCam | missing: One 2.4 GHz radio. Spectrum already states it is deaf above 2.4 GHz. | Different radios or optics | n/a | 3 | 5 |
| GPS-stamped logs / WiGLE wardriving / cloud upload | SquachWatch (GPS boards, WiGLE CSV) | missing: No GPS, no SD, no transmit; ROADMAP non-goals exclude cross-session tracking storage. | Position-tagged sighting export | n/a | 1 | 5 |
| Phone companion app | SignalSweep (BLE app), Fingbox, AirGuard (is an app) | missing: A BLE link would need advertising, which the fence compiles out. USB console and browser flasher exist. | BLE or Wi-Fi link to a phone | n/a | 2 | 4 |

## What Pharos has that no row above covers

- Aegis: kill-chain correlation - five latched stages (recon, impersonate, disrupt, harvest, drift) with an INCIDENT band when several fire in order (components/pharos_engine/include/pharos_aegis.h:55-59, 68-71; fed at components/pharos_ui/pharos_ui.c:122)
- Whisper: ultrasonic tracking-beacon detection at 18-21 kHz through the microphone (components/pharos_engine/include/pharos_acoustic.h:67-81; lens id mic.whisper at lenses/pharos_lens_whisper/lens_whisper.c:316; disarmed by default, pharos_ui.c:708)
- Probe: preferred-network leak grading plus MAC-randomisation defeat by element fingerprint and sequence continuation (components/pharos_engine/include/pharos_probe.h:92-96, PP_NOTE_RELINKED)
- Census: per-network posture grade A+..F with hard ceilings for open/WEP/TKIP/no-802.11w (components/pharos_engine/include/pharos_census.h:81; pharos_census.c:161)
- WPS element read: router manufacturer/model and PIN-method exposure from beacons (components/pharos_radio/pharos_radio.c:478-500; RD_EXP_WPS_PIN at components/pharos_engine/include/pharos_roster.h:107)
- Roster: passive device inventory with exposure flags - fixed MAC, client that will auto-join an open SSID, personal-name leak, open/WEP/WPA1/WPS/no-MFP APs (components/pharos_engine/include/pharos_roster.h:96-113)
- Karma IMPOSTOR family: a radio answers for a name that a different AP in the room is beaconing - a positive contradiction, raises its own ceiling (components/pharos_engine/include/pharos_karma.h:52-67)
- Harvest TOUCH_GO and REACH: associate-then-vanish (hcxdumptool's PMKID approach) and one address approaching many networks (components/pharos_engine/include/pharos_harvest.h:95-123; pharos_harvest.c:103)
- Mirage POVERTY: single-frame test for an under-dressed beacon (fewer than 6 elements), plus SYNTHETIC locally-administered/patterned BSSIDs (components/pharos_engine/include/pharos_flood.h:50, 51-73; ie_count from pharos_radio.c:455)
- Squall BROKEN and SPREAD: checksum-failed frames counted per dwell as direct interference evidence, and the condition across several channels (components/pharos_engine/include/pharos_squall.h:82-96; counted at components/pharos_radio/pharos_radio.c:343-346)
- Watch extras not in the matrix: GHOST source that never beaconed (pharos_watch.h:173), MFP_HINT (:169), MMIE parsing so protected broadcast deauths are not called forgeries (pharos_radio.c:436-443), reason-14/Michael attribution (pharos_attrib.h:81), and the UNJUDGED note when the sequence test is forced to abstain (pharos_watch.h:200)
- Twin BEHAVIOUR family: suspect alone on a channel its siblings share, 18 dB louder than the group median, beacon-interval divergence, element-count mismatch (components/pharos_engine/pharos_twin.c:245-330)
- Ward impostor count: any other BSSID announcing the guarded SSID, with its level (lenses/pharos_lens_ward/lens_ward.c:275-359, 389-390)
- Vigil guided follow check: CHECK ME - walk three minutes, at least 100 steps, then a verdict (lenses/pharos_lens_vigil/lens_vigil.c:415-447); IMU gait test that separates walking from vehicle vibration (components/pharos_engine/pharos_motion.c:201-204)
- Attack live / attack over state and refusal to acknowledge while hostile frames still arrive (components/pharos_ui/pharos_ui.c:376-402; hostile_us at components/pharos_engine/include/pharos_tower.h:137-141)
- Per-watch high-water latch with age, so a burst caught in one slice is not overwritten by the next quiet visit (components/pharos_engine/include/pharos_tower.h:120-135)
- Footprint / OPSEC: grades how detectable a given attack is to a camped versus hopping defender (components/pharos_engine/include/pharos_opsec.h:1-22; lens id train.footprint, lens_footprint.c:508)
- Spectrum: 2.4 GHz airtime waterfall (lens id wifi.spectrum, lenses/pharos_lens_spectrum/lens_spectrum.c:282)
- Redacted JSON session report over USB console with write-time MAC redaction and SSID escaping (components/pharos_engine/include/pharos_report.h:60-80; 'report' at pharos_console.c:419)
- Transmit-fence self-audit lens and status struct (lens id sys.audit, lenses/pharos_lens_system/lens_system.c:796; components/pharos_radio/include/pharos_radio.h:147-156; passive-only BLE scan at pharos_radio.c:960)
- Survey: session-long accumulation of what the place is like, deduplicated by address (components/pharos_engine/include/pharos_survey.h:1-22, PSV_NET_NO_MFP :67)
- Ring arming and per-watch period persisted in NVS (components/pharos_ui/pharos_ui.c:3420-3441) - relevant to any 'always-on' redesign because user choices are keyed by ring position

## The ranked additions

1. **Every detector hears every frame, always (fan-out ingest)** - The keystone. Today a frame reaches one lens, so an attack that is not a deauth is seen only during that detector's 5 s turn. Eight detectors are off by default. Almost every item below is cheap once this exists and pointless without it.
   *Our own approach:* Split each lens into an engine subscription and a face. One drain on core 1 calls every armed engine's observe() for each frame summary; the face only renders and may bid for a radio plan. Keep the capability gate on plan requests, not on hearing. Each engine already scores against pharos_radio_dwell_permil for the channel a frame arrived on, so ceilings stay honest with no new rule. Measure core-1 time per frame in a busy room before arming everything; shed the cheapest-to-lose engine under load and say so with the existing LOSSY note.
2. **Bluetooth observer on from boot** - Tracker, spam and tool detection currently run about 5 s a minute. A separated tag advertises every 2 s; a popup-spam burst can be over in seconds. Small change, large effect.
   *Our own approach:* Start the passive scan once and feed Vigil, Rival and Roster through the fan-out. Bench the scan window against Wi-Fi frame loss (SquachWatch found a 99% BLE share left Wi-Fi nearly deaf) and publish the chosen split on the System lens.
3. **One-frame tripwires for contradiction-class evidence** - Hopping cannot weaken a contradiction - Pharos's own argument. Kismet and OpenWIPS-ng latch several things on a single frame; Pharos latches none outside Watch's proof.
   *Our own approach:* A small table of dwell-independent facts noted straight into the sightings book with the frame's time: broadcast disconnect, cleartext disconnect on an MFP-required BSSID, Pwnagotchi element, Hak5 block, channel switch to an impossible channel. Each is 'noted' on its own and only alarms through the existing family caps, so one stray frame never rings the speaker.
4. **A burst is its own finding** - Published measurements put a successful disconnect at 0.22-0.28 s. Watch caps a short window at 45 because a blink is not a rate - correct, but it means a real 300 ms burst that was heard leaves no record.
   *Our own approach:* Add a BURST claim beside RATE: N disconnects with gaps under 150 ms aimed at one network, reported as an event with a start time and a count, never as frames per second. It enters the book as 'a brief burst at 14:02, 11 frames, aimed at Home-WiFi' and rises to alarm only with a forgery proof or aftermath. Benign twin for the tests: a roaming burst from a real AP.
5. **Evidence-bid radio scheduler with weighted and home-channel hopping** - A single frame is caught 1 time in 13 at any dwell; only time on the right channel helps. Nobody documents evidence-driven locking, and Pharos already has the first instance (ptw_preempt for disconnects).
   *Our own approach:* Generalise the pre-empt into bids: any engine may ask for channel C for T ms with a reason; the scheduler grants the most serious, bounded by the existing hold caps. Default plan becomes weighted (1/6/11 plus the busiest learned channels), and when a guarded network is set, every other slot visits its channel. Show the current plan and why on the glass.
6. **Persistent event log on the evidence partition** - A device sold as 'tells you what happened while you were not looking' must survive a flat battery. The partition and the hash-chain code already exist.
   *Our own approach:* Mount the partition as an append-only ring of hash-linked finding records (not sightings of people's devices): what, when in uptime and boot count, how sure, redacted at write. The away card and What I found read from it after a reboot. Keep the non-goal: no per-device history of strangers.
7. **Mine, ignore, snooze and confidence filter that are remembered** - False alarms and unexplained beeps are the top return reasons in this category. The 16 'mine' slots vanish at power-off and cover trackers only.
   *Our own approach:* One saved list keyed by stable identity (BSSID, tracker kind plus address where it holds still), offered only where the identifier is stable. Snooze from the card with one rule of Pharos's own: it wakes early if the evidence grade rises or the thing is found at a new place, not on signal strength. Expose the grade filter in quick settings.
8. **Tracker owner state for every vendor, plus the standard advert** - A separated tag is the only kind the phone platforms alert on and the kind whose address stays put. Pharos reads that state for Apple only and does not know the cross-vendor advert at all.
   *Our own approach:* Extend Vigil's classifier with the Samsung state bits, Google's two frame types and Chipolo's bit, and add the missing UUIDs (the DULT near-owner bit is read as of v4.6.0). Card wording stays factual: 'away from its owner', 'with its owner', 'not set up'. Each new field gets a truncated-advert test, as the Apple one has.
9. **Guard my network as first-run setup** - Most buyers want one question answered: is my Wi-Fi being attacked. Ward exists but is hidden, off and exclusive.
   *Our own approach:* After the guide, 'which network is yours?' picks from what is audible. That sets the home channel for the scheduler, stores the network's posture, clock and beacon structure as its identity, and turns on the name canary. Findings about it read 'your network'; everything else stays 'a network here'.
10. **Wire Remote ID to the air and verify it on a real aircraft** - Drones are a headline category for every competitor and the decoder is already written and host-tested.
   *Our own approach:* Feed BLE service data and the beacon vendor element through the fan-out into the existing decoder; give channel 6 a share of the weighted plan. Card says what the aircraft 'says', filters the invalid values, and the empty state never reads as an empty sky. Hold the grade at MEDIUM until a real capture is in the test vectors.
11. **Bluetooth-sourced rows in the catalogue** - Body cameras and glasses use random BLE addresses, so the OUI rows rarely fire for them. The grade model already has a Bluetooth SIG source type.
   *Our own approach:* Add company-ID and service-UUID signatures as graded rows with their source, composite where one field is too broad (maker ID alone = 'a Meta device', plus the service UUID = 'possibly glasses'). Names stay about equipment, never about recording. Audit script checks them against the SIG list as it does OUIs.
12. **Flock by behaviour, not only by address** - Field reports say the access-point and BLE signals were switched off or became unreliable; wildcard probing is what is left, and OUI lists are the noisiest method.
   *Our own approach:* A probe-cadence test in Pharos's family style: wildcard probe requests from one transmitter at a steady short interval across channels, raised by the registered block, capped below alarm without it. Bench the claimed cadence on real hardware before grading above LOW.
13. **Storm engine: authentication, association, probe, SAE and WPS floods** - AntiHunter and nzyme cover these; Pharos covers none. They share one shape, so one engine does all five.
   *Our own approach:* Per-target counters of frames and distinct sources by subtype, each with a benign twin (a lecture hall joining at the hour, a phone scanning). Two families needed to alarm, as in Watch: volume plus source diversity that real clients do not show.
14. **Known-AP tripwires: channel-switch spoof, live downgrade, channel and structure change** - Channel-switch forgery is the disconnect that still works against 802.11w networks - the ones Pharos tells people are well configured. Kismet and nzyme check it; Pharos does not.
   *Our own approach:* Keep a compact identity per learned AP (posture, channel, clock offset, structure hash). Any frame that contradicts it is noted at once; a channel-switch announcement is checked against the AP's own beacon clock. Sentinel's manual baseline becomes the long-term version of the same record.
15. **Measured detection latency, published** - The only consumer product claiming attack detection reports 'within 5 minutes'. A measured figure in seconds is the strongest sales claim available and tools/bench already records the console.
   *Our own approach:* A bench script that timestamps a known event from the user's own authorised lab transmitter (never Pharos) and the first log line naming it, per attack class and per channel offset. Publish median and worst case, including the miss rate for short bursts off-channel. Rerun each release.
16. **Malformed-frame findings** - One-frame, no history, and the parsers already walk these elements under fuzzing. Low user value on its own but cheap, and it marks active tooling in the room.
   *Our own approach:* When a bounds-checked walker stops on a structural violation (over-long name, impossible element length, reserved subtype), count it per transmitter and note 'a radio is sending frames built to break receivers' after a repeat. No vendor exploit names unless the pattern is exact.
17. **Find a tag: Bluetooth target in Locate, and rotation bridging** - After 'a tracker is with you' the next question is where. Locate cannot take a Bluetooth target today.
   *Our own approach:* Let a Vigil finding hand its address to Locate; the hot/cold face is unchanged. For rotating tags, chain successive addresses only where the advert carries a predictable counter, and say 'probably the same tag' rather than merging silently.
18. **Hidden-camera room check, guided** - Hidden cameras are the biggest consumer fear in this market and wands score 0 of 27 in independent tests. A named, honest check is a differentiator; an overclaim would be the opposite.
   *Our own approach:* A two-minute flow: park on each busy channel, list stations with steady uplink (the Roster measure), then ask the user to cover the lens area or flick the light and look for a matching rate change. Result names what it could and could not see: 2.4 GHz Wi-Fi cameras only; nothing wired, on 5 GHz or recording to a card.
19. **Update trust and time over USB** - Buyers expect visible updates and timestamps; network OTA would break the core promise.
   *Our own approach:* Keep USB-only updates. Show the running image's digest on the System lens next to the release's published digest, and let the browser flasher set the clock. If rollback is wanted, two app slots fit only if the app shrinks or the evidence log is kept small - decide that before the log format is frozen.
20. **Screen lock and privacy mode** - A safety device carried by someone at risk should not show its findings to whoever picks it up. SquachWatch has this.
   *Our own approach:* A gesture or short code that reduces the glass to the keeper and one word, with details behind the lock. Offer 'erase the log' as an explicit user action. Skip a duress-wipe promise unless it is tested as hard as the fence.

## Product notes

POSITIONING
- Sell it as the always-on wireless smoke alarm that explains itself and provably never transmits. Every consumer handheld in the survey is a sweep tool that works only while someone holds it; the one always-on product reports attacks "within 5 minutes". Nothing at consumer price does continuous, protocol-aware, seconds-level detection with a plain verdict.
- That claim is not true of Pharos yet. Today it is a rotation: one detector at a time, Bluetooth about 5 s a minute, memory lost at power-off. Roadmap items 1, 2 and 6 are what make the positioning honest, and they should ship before any marketing uses the word "always".
- Lead with honesty as the feature. The usability study found users missed 59% of devices with a detector and that false reassurance was the worst outcome. "Tells you what it cannot hear" and "never says safe" are selling points here, and competitors cannot copy them quickly because theirs are bolted on.
- Two buyers, two front doors, one device: the person worried about their own Wi-Fi, a tracker or a rented room (keeper, one word, what to do), and the professional or learner (evidence chips, ceilings, drills). Do not make the first buyer learn the second's vocabulary.
- Against SquachWatch: do not compete on signature count or board count. Compete on being right, being quiet, and being receive-only. Their issue tracker shows the cost of breadth (routers flagged as body cameras, a media box flagged as a gunshot sensor).
- Price: the commercial research suggested a one-time price around the Flipper Zero's crowdfunding band and far below the $650 tracker finder, with no subscription. Treat that as an input to your own costing, not a recommendation from me; the board alone is about 40 pounds and a case, battery and certification are not in these files.

MUST-HAVES FOR A SELLABLE V1
1. Fan-out and always-on Bluetooth (items 1-2), with the measured CPU and frame-loss figures shown on the device.
2. Short-event handling: one-frame tripwires, the burst finding, and evidence-driven channel holds (items 3-5).
3. A log that survives power loss and a "while you were away" that reads from it (item 6).
4. Alert controls people can live with, remembered across reboots (item 7).
5. Guard-my-network setup on first run (item 9).
6. Tracker coverage at parity with the free phone features: owner state for all vendors and the standard advert (item 8), plus walking a tag down (item 17).
7. Published, repeatable detection-latency numbers including miss rates (item 15). State the single-frame odds plainly: one frame on a channel you are not on is missed 12 times in 13.
8. A limits screen and a card in the box: no 5 GHz, no Bluetooth Classic (so not classic pump skimmers), no cameras that do not transmit, no drones without Remote ID.
9. Hardware around the board: a case, a battery with a measured runtime (the files say 500 mAh nominal and treat it as an estimate), and a silent visual alert since there is no vibration motor.
10. Docs that match the product: docs/ROADMAP.md is still the v1.0 page, the README lens table and counts are behind the code. A buyer who checks will notice.
11. Regulatory and legal review before sale (radio certification for the finished unit, and the passive-monitoring caveats already in docs/SAFETY.md). Not covered by anything I read.

THINGS TO DROP OR KEEP OUT
- GPS logging, WiGLE export, cloud upload, a phone app over Bluetooth, network OTA: each breaks receive-only or the no-tracking stance for little gain.
- "Regulars / met before" for strangers' devices: it is cross-session tracking, which ROADMAP.md rules out permanently. Keep only a list of the user's own things.
- A skimmer claim. The radio cannot hear the modules documented in real skimmers; keep the current "serial bridge" wording.
- DJI DroneID, 5 GHz, LoRa, cellular: out of reach; say so once.
- Low-grade OUI bulk (smart speakers, iBeacons, generic camera vendors as alerts). List them in Roster; do not alert on them.
- Recording-state claims for body cameras or glasses. No Bluetooth method supports them.
- From the default experience: move Spectrum, Footprint, Range and the numbers pages behind a "professional" switch. They are assets for the second buyer and noise for the first.
- Duress wipe, unless it gets the same test rigour as the transmit fence.

RISKS TO STATE UP FRONT
- Fan-out changes the CPU and RAM picture; the v4.0 changelog already records the screen starving the radio once. Soak it before arming every engine.
- The app image is 6.1 MB of a 7 MB slot and is copied into PSRAM; props and scenes are competing with the log and with any second app slot.
- Several signature facts in the research come from GPL or AGPL projects. Use the facts with their primary source (IEEE, Bluetooth SIG, ASTM); copy no tables or code.
- Remote ID, Flock probing and glasses signatures are unverified on real hardware here. Grade them low until one has been captured.

## Sources

- <https://www.newegg.com/p/3C6-00U7-00GS6>
- <https://www.digitalcameraworld.com/buying-guides/best-hidden-camera-detector>
- <https://antispycamkit.pages.dev/guides/k18-rf-detector-review>
- <https://www.nbcchicago.com/news/business/money-report/how-to-find-hidden-cameras-in-hotels-and-house-rentals-we-tested-five-ways-and-ones-the-clear-winner/3333634/>
- <https://www.wral.com/archive/20973138/>
- <https://www.digitaltrends.com/cool-tech/a-device-designed-to-find-hidden-cameras-could-leave-you-feeling-safer-than-you-really-are/>
- <https://www.digitalcameraworld.com/au/cameras/security-cameras/hidden-camera-detectors-miss-nearly-60-percent-of-cameras-but-a-usd7-ai-phone-case-could-solve-that-and-heres-how>
- <https://www.ucl.ac.uk/news/2026/aug/spy-device-detectors-fail-users-most-reliant-them>
- <https://bestreviews.com/best-hidden-camera-finders>
- <https://www.slashgear.com/spyfinder-pro-camera-detector-review-fight-fire-with-fire-15553974>
- <https://prnewswire.com/news-releases/stop-perverts-from-spying-in-airbnb-cruises-hotels--bathrooms-with-spyfinder-pro-by-spyassociatescom-on-kickstarter-now-300746375.html>
- <https://www.kicktraq.com/projects/safender/paladin-pro-the-hidden-camera-detector-for-home-or-travel/>
- <https://www.ebay.com/itm/176824693266>
- <https://www.newegg.com/p/0Z2-00CM-00067>
- <https://comsecllc.com/?p=18094>
- <https://www.bvsystems.com/product/bluesleuth-lite-ble-tag-detector>
- <https://cybersecurityventures.com/product-review-bluesleuth-lite-ble-tag-detector/>
- <https://noticias.foxnews.com/tech/airtag-tracker-detector-warns-stalkers-seconds.print>
- <https://www.bvsystems.com/product/bluesleuth>
- <https://prnewswire.com/news-releases/new-wireless-security-tool-combats-stalkers-skimmers-beacons-and-hackers-302208768.html>
- <https://www.bvsystems.com/product/yorkie-pro-wireless-intrusion-detection-system>
- <https://www.apple.com/newsroom/2024/05/apple-and-google-deliver-support-for-unwanted-tracking-alerts-in-ios-and-android/>
- <https://help.fing.com/hc/en-us/articles/4418457062162>
- <https://help.fing.com/hc/en-us/articles/4418942668178>
- <https://help.fing.com/hc/en-us/articles/4418409261458>
- <https://www.fing.com/pricing/>
- <https://nz.trustpilot.com/review/fing.com>
- <https://www.desertcart.ma/products/48953479>
- <https://bastille.net/solutions/wireless-intrusion-detection/>
- <https://bastille.net/wp-content/uploads/BAST_Bastille-Enterprise-Product-Brief_L1R2.pdf>
- <https://kb.outpost24.com/kb/wireless-threat-detection-wireless>
- <https://blog.flipper.net/campaign-is-over>
- <https://help.firewalla.com/hc/en-us/articles/360010465893>
- <https://airpinpoint.com/asset-tracking/cheap>
- <https://ipvm.com/reports/hidden-cameras-finder>
- <https://kismetwireless.net/docs/readme/datasources/channelhop>
- <https://www.kismetwireless.net/docs/readme/alerts/alerts>
- <https://raw.githubusercontent.com/kismetwireless/kismet/master/conf/kismet_alerts.conf>
- <https://gogs.librecmc.org/pi31415/librecmc-package-feed/raw/tsx/net/kismet/files/kismet.conf>
- <https://www.cs.dartmouth.edu/dfk/research/deshpande-sampling/>
- <https://teaching.csse.uwa.edu.au/units/CITS3002/resources/Coordinated-Sampling.pdf>
- <https://arxiv.org/html/2602.23513v1>
- <https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/wifi-driver/wifi-modes.html>
- <https://www.github.com/domienschepers/wifi-deauthentication>
- <https://www.usenix.org/legacy/event/sec03/tech/full_papers/bellardo/bellardo_html/index.html>
- <https://www.springerprofessional.de/doi/10.1007/11663812_16>
- <https://www.cs.dartmouth.edu/dfk/research/sheng-spoofing/>
- <https://collections.lib.utah.edu/dl_files/16/78/16786c298fe562c0e9d8a7ec6494084af0cbe285.pdf>
- <https://cs.dartmouth.edu/dfk/research/arackaparambil-clock-skew/arackaparambil-clock-skew.pdf>
- <https://github.com/SpiderLabs/snappy>
- <https://docs.nzyme.org/wifi/monitoring/network-monitoring/>
- <https://www.nzyme.org/knowledge/wifi/deauthentication-attacks-explained>
- <https://github.com/lukeswitz/AntiHunter>
- <https://github.com/lukeswitz/AntiHunter/wiki/Sentinel>
- <https://arxiv.org/pdf/1212.1829>
- <https://www.stat.uchicago.edu/~wbwu/papers/MAC_Layer_Misbehavior_Detection_Using_Time_Series_Analysis.pdf>
- <https://www.ellisys.com/technology/edu_bt01_lecomm_ch03_advbl.pdf>
- <https://technicaldocs.nozominetworks.com/products/guardian-air/topics/protocols/r_guardian-air_protocol_bluetooth.html>
- <https://github.com/K3YOMI/Wall-of-Flippers>
- <https://www.ietf.org/archive/id/draft-detecting-unwanted-location-trackers-01.txt>
- <https://ar5iv.labs.arxiv.org/html/2202.11813>
- <https://arubanetworking.hpe.com/techdocs/CLI-Bank/Content/aos8/ids-dos-pro.htm>
- <https://www.cisco.com/c/en/us/td/docs/wireless/controller/9800/17-12/config-guide/b_wl_17_12_cg/m_awips.html>
- <https://github.com/SpacehuhnTech/DeauthDetector>
- <https://raw.githubusercontent.com/SpacehuhnTech/DeauthDetector/master/deauth_detector/deauth_detector.ino>
- <https://raw.githubusercontent.com/simeononsecurity/esp32-wifi-canary/main/docs/architecture/current-behavior.md>
- <https://simeononsecurity.com/articles/esp32-wifi-canary-passive-wifi-threat-detection-2026/>
- <https://github.com/simeononsecurity/esp32-wifi-canary>
- <https://github.com/B0z0dcl0wn/SignalSweep>
- <https://raw.githubusercontent.com/B0z0dcl0wn/SignalSweep/main/firmware/src/attack_detectors.h>
- <https://circuitdigest.com/news/signalsweep-open-source-ble-and-wi-fi-scanner-on-esp32-c5-that-can-detect-airtags-flock-cameras-and-drones>
- <https://raw.githubusercontent.com/lukeswitz/AntiHunter/main/Antihunter/full/src/detect.cpp>
- <https://raw.githubusercontent.com/lukeswitz/AntiHunter/main/Antihunter/full/src/detect.h>
- <https://github.com/justcallmekoko/ESP32Marauder/wiki/Detect-Pwnagotchi>
- <https://github.com/justcallmekoko/ESP32Marauder/wiki/Deauth-Sniff>
- <https://raw.githubusercontent.com/justcallmekoko/ESP32Marauder/master/esp32_marauder/WiFiScan.h>
- <https://raw.githubusercontent.com/justcallmekoko/ESP32Marauder/master/esp32_marauder/WiFiScan.cpp>
- <https://raw.githubusercontent.com/justcallmekoko/ESP32Marauder/master/esp32_marauder/configs.h>
- <https://lab401.com/blogs/academy/wifi-pineapple-detection-made-easy-pinescan-multissid-in-action-with-the-feberis-pro-for-your-flipper-zero>
- <https://github.com/jaylikesbunda/Ghost_ESP>
- <https://raw.githubusercontent.com/jaylikesbunda/Ghost_ESP/Development-deki/main/core/callbacks.c>
- <https://github.com/7h30th3r0n3/Evil-M5Project>
- <https://github.com/7h30th3r0n3/Evil-M5Project/wiki/EAPOL-Deauth-Detection>
- <https://github.com/cifertech/ESP32-DIV>
- <https://raw.githubusercontent.com/cifertech/ESP32-DIV/main/ESP32-DIV/wifi.cpp>
- <https://github.com/jasonthomashorn/nyanBOX>
- <https://github.com/ReconGrunt/FlipDeFlock>
- <https://github.com/sa7mon/watchtower>
- <https://www.kismetwireless.net/docs/readme/alerts/alerts/>
- <https://github.com/skizzophrenic/SquachWatch-CYD>
- <https://github.com/skizzophrenic/SquachWatch-CYD/blob/master/README.md>
- <https://github.com/skizzophrenic/SquachWatch-CYD/blob/master/docs/DETECTIONS.md>
- <https://github.com/skizzophrenic/SquachWatch-CYD/blob/master/docs/FAQ.md>
- <https://github.com/skizzophrenic/SquachWatch-CYD/blob/master/docs/DESIGN.md>
- <https://github.com/skizzophrenic/SquachWatch-CYD/blob/master/include/places.h>
- <https://github.com/skizzophrenic/SquachWatch-CYD/blob/master/include/trail.h>
- <https://github.com/skizzophrenic/SquachWatch-CYD/blob/master/include/spam_watch.h>
- <https://github.com/skizzophrenic/SquachWatch-CYD/blob/master/include/regulars.h>
- <https://github.com/skizzophrenic/SquachWatch-CYD/blob/master/include/detection.h>
- <https://github.com/skizzophrenic/SquachWatch-CYD/blob/master/src/detection.cpp>
- <https://github.com/skizzophrenic/SquachWatch-CYD/tree/master/test>
- <https://github.com/skizzophrenic/SquachWatch-CYD/tree/master/.github/workflows>
- <https://github.com/skizzophrenic/SquachWatch-CYD/releases>
- <https://github.com/skizzophrenic/SquachWatch-CYD/releases/tag/v1.51.1>
- <https://github.com/skizzophrenic/SquachWatch-CYD/issues>
- <https://github.com/skizzophrenic/SquachWatch-CYD/issues/167>
- <https://github.com/skizzophrenic/SquachWatch-CYD/issues/22>
- <https://github.com/skizzophrenic/SquachWatch-CYD/issues/15>
- <https://github.com/skizzophrenic/SquachWatch-CYD/issues/41>
- <https://github.com/skizzophrenic/SquachWatch-CYD/issues/116>
- <https://github.com/skizzophrenic/SquachWatch-CYD/issues/135>
- <https://github.com/skizzophrenic/SquachWatch-CYD/issues/17>
- <https://github.com/skizzophrenic/SquachWatch-CYD/issues/163>
- <https://github.com/skizzophrenic/SquachWatch-CYD/issues/175>
- <https://api.github.com/repos/skizzophrenic/SquachWatch-CYD>
- <https://github.com/colonelpanichacks/flock-you>
- <https://github.com/colonelpanichacks/oui-spy>
- <https://github.com/colonelpanichacks/Sky-Spy>
- <https://github.com/SmonSE/GhostBLE>
- <https://github.com/yjeanrenaud/yj_nearbyglasses>
- <https://github.com/NullPxl/banrays>
- <https://github.com/kevinl95/Spectacle>
- <https://simeononsecurity.com/articles/flock-camera-detection-arms-race-2026/>
- <https://simeononsecurity.com/articles/eye-spy-passive-surveillance-detector-esp32-2026/>
- <https://maclookup.app/macaddress/0025df>
- <https://www.engadget.com/how-hackers-are-using-bluetooth-to-track-police-activity-140012717.html>
- <https://github.com/opendroneid/opendroneid-core-c>
- <https://raw.githubusercontent.com/opendroneid/opendroneid-core-c/master/libopendroneid/wifi.c>
- <https://raw.githubusercontent.com/opendroneid/opendroneid-core-c/master/libopendroneid/opendroneid.h>
- <https://github.com/opendroneid/receiver-android>
- <https://github.com/opendroneid/receiver-android/blob/master/Android/app/src/main/java/org/opendroneid/android/bluetooth/BluetoothScanner.java>
- <https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-guides/ble/ble-feature-support-status.html>
- <https://pmc.ncbi.nlm.nih.gov/articles/PMC10490811>
- <https://www.ndss-symposium.org/wp-content/uploads/2023-217-paper.pdf>
- <https://usslab.org/projects/DeWiCam/dewicam.html>
- <https://archive.cps-vo.org/node/58491>
- <https://acsac.org/2022/program/final/s94.html>
- <https://arxiv.org/abs/1901.02818>
- <https://faculty.washington.edu/lagesse/seelab/hiddenwebcam.html>
- <https://www.usenix.org/conference/usenixsecurity22/presentation/sharma-rahul>
- <https://heatdecam.github.io>
- <https://deflock.org/>
- <https://github.com/seemoo-lab/AirGuard>
- <https://raw.githubusercontent.com/seemoo-lab/AirGuard/main/app/src/main/java/de/seemoo/at_tracking_detection/util/risk/RiskLevelEvaluator.kt>
- <https://raw.githubusercontent.com/seemoo-lab/AirGuard/main/app/src/main/java/de/seemoo/at_tracking_detection/detection/BackgroundBluetoothScanner.kt>
- <https://raw.githubusercontent.com/seemoo-lab/AirGuard/main/app/src/main/java/de/seemoo/at_tracking_detection/detection/TrackingDetectorWorker.kt>
- <https://raw.githubusercontent.com/seemoo-lab/AirGuard/main/app/src/main/java/de/seemoo/at_tracking_detection/worker/WorkerConstants.kt>
- <https://raw.githubusercontent.com/seemoo-lab/AirGuard/main/app/src/main/java/de/seemoo/at_tracking_detection/database/models/device/types/AirTag.kt>
- <https://raw.githubusercontent.com/seemoo-lab/AirGuard/main/app/src/main/java/de/seemoo/at_tracking_detection/database/models/device/types/AppleFindMy.kt>
- <https://raw.githubusercontent.com/seemoo-lab/AirGuard/main/app/src/main/java/de/seemoo/at_tracking_detection/database/models/device/types/SamsungTracker.kt>
- <https://raw.githubusercontent.com/seemoo-lab/AirGuard/main/app/src/main/java/de/seemoo/at_tracking_detection/database/models/device/types/GoogleFindMyNetwork.kt>
- <https://raw.githubusercontent.com/seemoo-lab/AirGuard/main/app/src/main/java/de/seemoo/at_tracking_detection/database/models/device/types/Tile.kt>
- <https://raw.githubusercontent.com/seemoo-lab/AirGuard/main/app/src/main/java/de/seemoo/at_tracking_detection/database/models/device/types/Chipolo.kt>
- <https://raw.githubusercontent.com/seemoo-lab/AirGuard/main/app/src/main/java/de/seemoo/at_tracking_detection/database/models/device/types/PebbleBee.kt>
- <https://raw.githubusercontent.com/seemoo-lab/AirGuard/main/app/src/main/java/de/seemoo/at_tracking_detection/database/models/device/DeviceType.kt>
- <https://raw.githubusercontent.com/seemoo-lab/AirGuard/main/app/src/main/java/de/seemoo/at_tracking_detection/ui/dashboard/articles/en/limitations_of_the_app.md>
- <https://datatracker.ietf.org/doc/draft-ietf-dult-accessory-protocol/>
- <https://datatracker.ietf.org/doc/html/draft-detecting-unwanted-location-trackers-01>
- <https://datatracker.ietf.org/doc/draft-ietf-dult-finding/>
- <https://developers.google.com/nearby/fast-pair/specifications/extensions/fmdn>
- <https://support.apple.com/en-us/119874>
- <https://support.google.com/android/answer/13658562>
- <https://safe-things-2022.github.io/accepted_papers/safethings2022-final1.pdf>
- <https://github.com/ArgeliusLabs/Chasing-Your-Tail-NG>
- <https://techcrunch.com/2022/03/17/tile-launches-its-anti-stalking-safety-feature-in-its-mobile-app/>
- <https://datatracker.ietf.org/meeting/117/materials/slides-117-dult-tile-scan-and-secure-01>
- <https://raw.githubusercontent.com/K3YOMI/Wall-of-Flippers/main/utils/wof_cache.py>
- <https://raw.githubusercontent.com/K3YOMI/Wall-of-Flippers/main/utils/wof_library.py>
- <https://raw.githubusercontent.com/K3YOMI/Wall-of-Flippers/main/utils/wof_display.py>
- <https://github.com/simondankelmann/Bluetooth-LE-Spam>
- <https://raw.githubusercontent.com/simondankelmann/Bluetooth-LE-Spam/main/app/src/main/java/de/simon/dankelmann/bluetoothlespam/Helpers/BluetoothLeDeviceClassificationHelper.kt>
- <https://raw.githubusercontent.com/simondankelmann/Bluetooth-LE-Spam/main/app/src/main/java/de/simon/dankelmann/bluetoothlespam/Services/BluetoothLeScanService.kt>
- <https://github.com/sparkfunX/Skimmer_Scanner>
- <https://makezine.com/projects/gas-pump-skimmer-scanner/>
- <https://www.usenix.org/system/files/sec19-bhaskar.pdf>
- <https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/bt-architecture/overview.html>
- <https://raw.githubusercontent.com/kismetwireless/kismet/master/conf/kismet_80211.conf>
- <https://raw.githubusercontent.com/kismetwireless/kismet/master/phy_80211.cc>
- <https://www.nzyme.org/>
- <https://www.nzyme.org/capabilities/wireless>
- <https://docs.nzyme.org/>
- <https://docs.nzyme.org/wifi/monitoring/bandits/>
- <https://docs.nzyme.org/wifi/monitoring/ssid-monitoring/>
- <https://docs.nzyme.org/wifi/concepts/fingerprinting/>
- <https://docs.nzyme.org/wifi/disconnection-activity/>
- <https://docs.nzyme.org/configuration/alerting/>
- <https://raw.githubusercontent.com/nzymedefense/nzyme/master/COPYING>
- <https://raw.githubusercontent.com/nzymedefense/nzyme/master/src/main/java/app/nzyme/core/detection/alerts/DetectionType.java>
- <https://raw.githubusercontent.com/nzymedefense/nzyme/master/src/main/java/app/nzyme/core/dot11/bandits/Dot11Bandits.java>
- <https://raw.githubusercontent.com/nzymedefense/nzyme/master/src/main/java/app/nzyme/core/dot11/disco/DiscoAnomalyDetector.java>
- <https://raw.githubusercontent.com/nzymedefense/nzyme/master/src/main/java/app/nzyme/core/dot11/disco/DiscoDetectionRegistryKeys.java>
- <https://raw.githubusercontent.com/nzymedefense/nzyme/master/src/main/java/app/nzyme/core/dot11/disco/DiscoAnomalyType.java>
- <https://raw.githubusercontent.com/nzymedefense/nzyme/master/src/main/java/app/nzyme/core/dot11/channelswitches/ChannelSwitchRules.java>
- <https://raw.githubusercontent.com/nzymedefense/nzyme/master/src/main/java/app/nzyme/core/dot11/channelswitches/ChannelSwitchAlertRegistryKeys.java>
- <https://raw.githubusercontent.com/nzymedefense/nzyme/master/src/main/java/app/nzyme/core/dot11/tracks/TrackDetector.java>
- <https://raw.githubusercontent.com/nzymedefense/nzyme/master/tap/src/protocols/parsers/dot11/management/advertising_frame_parser_tools.rs>
- <https://github.com/aircrack-ng/OpenWIPS-ng>
- <https://raw.githubusercontent.com/aircrack-ng/OpenWIPS-ng/master/server/plugin/deauth_detect.c>
- <https://raw.githubusercontent.com/aircrack-ng/OpenWIPS-ng/master/server/plugin/frag_detection.c>
- <https://raw.githubusercontent.com/aircrack-ng/OpenWIPS-ng/master/server/plugin/ds_bits_check.c>
- <https://raw.githubusercontent.com/aircrack-ng/OpenWIPS-ng/master/server/plugin/frame_subtype_check.c>
- <https://raw.githubusercontent.com/aircrack-ng/OpenWIPS-ng/master/server/plugin/protocol_check.c>
- <https://github.com/SYWorks/waidps>
- <https://raw.githubusercontent.com/SYWorks/waidps/master/waidps.py>
- <https://www.smallnetbuilder.com/wireless/wireless-howto/howtosnort/>
- <https://seclists.org/snort/2004/q2/719>
- <https://seclists.org/snort/2005/q1/777>

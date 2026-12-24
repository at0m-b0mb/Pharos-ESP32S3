# Red, blue and purple: how Pharos serves each side, lawfully

Pharos is a defensive instrument. It never transmits, and nothing it hears off the air outlives the session. Within those bounds it is useful to attackers in training, defenders on the job, and the purple exercises that put them in one room, and it is useful to all three because it is honest and passive, not despite it.

This document is the map. It is not permission: everything here assumes you are working inside a scope you are authorised for. Read [SAFETY.md](SAFETY.md) first. The exact words each detector uses, and what it needs before it says them, are in [DETECTIONS.md](DETECTIONS.md).

## What it keeps

Precisely, because people will ask.

- **Kept across power-off:** settings only. Screen rotation, theme, brightness, the keeper, the screen saver, alarm on/off and volume, which detectors are armed and how often each takes a turn, how the battery is shown, and whether the first-run guide has been seen. The radio driver also stores its own calibration.
- **Held in memory and gone at power-off:** every finding, every device table, Sentinel's baseline, the tags you marked as your own, the session's counts.
- **Never kept at all:** frame contents. The receiver copies a fixed summary out of each frame and the frame is gone. There is no capture buffer.

There is a session report writer in the source and a partition reserved for evidence. Neither is connected: the device cannot write a report today. See [ROADMAP.md](ROADMAP.md).

## The shared foundation

Every team runs the **same engines**. There is no attacker build and defender build. There is one firmware, and the difference is which question you point it at.

Seventeen detectors take turns on one receiver and overhear each other's turns, so a deauthentication flood is heard by Watch whichever detector happens to hold the radio. The ones this document leans on:

- **Watch** grades deauthentication floods on four kinds of evidence.
- **Census** grades network posture, A+ to F.
- **Twin** finds a copy of a network without crying wolf at roaming.
- **Karma**, **Mirage** and **Harvest** catch a radio answering to any name, a flood of invented networks, and somebody collecting sign-in handshakes.
- **Rival** names attack hardware that announces itself and detects Bluetooth pairing-popup spam.
- **Probe** shows what devices leak.

**Drills** play scripted attacks through those exact engines. `drill N` on the serial console generates the frames in memory and feeds them down the same path as frames off the air. Nothing is transmitted. Because a drill drives the real detector and not a mock-up, what you learn from one is what you will see in the field.

## Blue team: detection and audit

This is Pharos's home turf. On a site walk it answers the questions a defender has:

| Question | Where | What you get |
|---|---|---|
| Is someone deauthing us right now? | **Watch** | A graded verdict with a confidence ceiling. Watch camps by itself under pressure, and `CAMP HERE` holds it on a channel so the ceiling can rise. |
| Is one particular network being targeted? | **Ward** | `GUARD NEAREST` adopts a network; Ward then runs Watch's engine on that network's frames alone and asks Twin about anything else wearing its name. |
| Are our access points configured to policy? | **Census** | A+ to F per network, with the one thing to fix first. Missing 802.11w caps a network at C: the same weakness Watch detects being exploited. |
| Is there a rogue AP on our name? | **Twin** | The impersonator by address, with the posture gap that separates it from your own roaming radios. |
| Is someone collecting our handshakes? | **Harvest** | The forced cycle (knock a client off, catch it rejoining) told apart from a router reboot, and unanswered PMKID requests. |
| Has anything changed since the last sweep? | **Sentinel** | `REMEMBER HERE` adopts what is in view; later it reports what is new, missing or weaker. The baseline lasts until power-off. |
| What is in this room? | **Roster** | Every device by maker and kind, with the single worst thing each exposes. The console's `devices` prints it as text with addresses redacted, for pasting into a ticket; `devices full` does not redact. |
| What are our people leaking? | **Probe** | Per-device exposure grades for an awareness session. It is off by default, and its findings never show the address. |
| Can I trust this device in a client's building? | **System**, and the build | See below. |

**On trusting the device.** The System page shows the transmit fence's status, and it is worth being exact about what that is. Three of the four lines state how the firmware was built (transmit calls wrapped, Bluetooth observer-only, no transmit symbols). The firmware reports those; it cannot prove them from the inside. The fourth is live: a count of attempts to call a transmit function. Such a call is trapped and the firmware stops at the call site instead of emitting a frame, and the page refuses to call the fence clean if the count is ever not zero. The proof is outside the device: `tools/check_tx_fence.sh` audits the source on every commit and the linked image in CI, and release binaries are built there. A client who needs proof should be shown that audit, or build the image themselves.

**The two engines that talk to each other.** Census's "no 802.11w, capped at C" and Watch's deauthentication grading are two ends of one weakness. Show a client the Census grade for their network, then play `drill 2` and let them watch a flood being graded. Say plainly that the drill is a synthetic network called `DRILL-NET` and not theirs: everything it raises is marked as a drill on the glass.

**What a defender must not forget.** The device hears 2.4 GHz only, one channel at a time, and absence of a finding is not proof of absence. No screen says "safe". DETECTIONS.md §5 lists what it cannot see.

## Purple team: exercises and demonstrations

Purple work is where Pharos is most persuasive, because both sides can watch the same instrument at the same time.

- **Run an authorised attack from your own kit; watch it land on Pharos.** Your red side runs a deauth or an evil twin from a device they own and are authorised to operate. Pharos, in a blue hand, grades it live. The gap between what red did and what blue's ceiling would let them claim is the most valuable conversation in the room.
- **Read the working, not just the verdict.** Open a finding, then **WHO AND WHAT**, then the detector's rows (or type `rows` on the console). Watch shows what each of its four families earned and the score as "earned / allowed". That is the ground truth to compare against what red knows it sent. The thresholds are constants in the source, on purpose; there is nothing to tune on the device.
- **Rehearse the alert path.** `drill` lists eleven scenarios. Each one shows the whole chain, from the first frame to the card that interrupts, so a team can learn what an alert looks like before the day one is real.
- **Put it on a screen.** The panel is small. `tools/screen/grab.py` photographs it over USB, and `tower` on the console prints what every detector on the ring last said.

Pharos supplies the **blue instrumentation** for a purple exercise. It is not the red tooling, by construction. Bring your own authorised transmitter for that half, and keep it inside scope.

## Red team: understanding, not emulation

Here is the honest boundary. **Pharos does not transmit, so it does not run attacks.** What it does for a red-teamer is teach what an attack looks like from the other side, and which parts of it cannot be hidden.

- **Recon, passively.** Spectrum, Census, Roster and Probe are reconnaissance a red team legitimately needs: the lay of the air, the soft targets, the leaked histories, all without touching anything.
- **See your own signature.** `drill 2` and `drill 3` show how a deauthentication flood earns its evidence: why a broadcast target and a forged sender are tells, and why a defender who stands still turns "suspicious" into "likely". If you understand the ceiling, you understand what a defender can and cannot prove about you.
- **Evil-twin craft.** `drill 4` makes the point that posture is the giveaway: an open member of a protected name is the shape that gets you caught.

### Footprint: know your own signature

**Footprint** is the red team's mirror. It holds a receiver. Run your attack from your own authorised kit, point Footprint at it, and it grades the deauthentication activity it hears twice from the same frames: as a defender camped on that channel would see it, and as one hopping across the band would. It tells you:

- a **detectability grade**: GHOST, FAINT, LOUD or BLARING;
- the **dominant tell**, the one kind of evidence carrying your score: frame rate, targeting shape, forgery, aftermath (the clients you knocked off came back), or a monoculture of reason codes;
- the **stealth gap**: how many points a defender loses by hopping instead of camping; and
- the operationally decisive line, **would a hopping defender even notice?**

With no kit to hand, `NEXT DRILL` steps through six scripted scenarios and `GO LIVE` returns to the air. A drill result is labelled "drill, not this room". In the drills, the twin scenario is graded by the Twin engine and the probe leak by Probe's, and their tells are posture and names.

Two things to know. Footprint is off on the ring until you arm it, and its score describes your tooling, not a threat, so it never raises more than a note. And "a hopping defender caps at SUSPICIOUS" has an exception a red team should take seriously: a forgery that can be proven from a single frame (an unprotected disconnect on a network that requires protected management frames, a sequence counter running backwards) is allowed to alarm even while hopping.

A red team that has absorbed "a broadcast flood lights several families at once, a hopping defender mostly misses it, and a provable forgery is caught either way" understands the engagement better than one that just fires. That is tradecraft, taught defensively, without a frame transmitted. It is the same arithmetic the blue side is running, because it is the same engine.

If you need to transmit for an authorised engagement, Pharos is not that tool and will not become it. Use dedicated, clearly labelled offensive kit, inside your rules of engagement. Pharos's refusal to transmit is the feature that lets it be trusted in rooms offensive tools are not allowed into.

## The drills

Eleven scenarios, each generated in memory and played through the live engines.

| N | Scenario | Teaches |
|---|---|---|
| 0 | Calm network | What normal looks like, so a break in it stands out. |
| 1 | Roaming estate | Why many radios on one name is not an attack. The false positive is the lesson. |
| 2 | Deauth flood | How a flood earns several families, and why hopping caps it below the alarm. |
| 3 | Proven forgery | The contradiction that may alarm even while hopping. |
| 4 | Evil twin | Why an alarm needs the posture gap, not just an odd radio. |
| 5 | Probe leak | How address randomisation is defeated, and what fixes it. |
| 6 | Fake network flood | Volume alone is a busy street; three families is a flood. |
| 7 | Bait network | A radio that says yes to every name asked. |
| 8 | Pairing spam | Overheard prompts are a lead; the detector's own turn is the judge. |
| 9 | Handshake grab | A disconnect then a handshake, repeated, is a capture. |
| 10 | PMKID harvest | Silence only counts when the receiver stayed to hear it. |

How they behave:

- `drill` lists them, `drill N` plays one, `drill stop` ends it and clears what it raised. There is no pause.
- Everything a drill raises is marked `DRILL` on the glass, so a rehearsal cannot be mistaken for an incident.
- A drill is heard by the detector on screen and by every armed detector. One aimed at a detector that is switched off raises nothing until you arm it.
- On the device each run is seeded from the clock, so two runs are not frame-for-frame identical. The engine itself is deterministic for a given seed, and that is what the tests use.

The lessons are held to their claims in the host tests, most of them in [`test/host/test_range.c`](../test/host/test_range.c): the flood must reach `FLOOD LIKELY` camped and no higher than `SUSPICIOUS` hopping, the proven forgery must survive hopping, and each of the others must end in the verdict its row above describes, or the build fails and the lesson is not allowed to be a lie.

## What Pharos will never be

To stay trustworthy for the people above, it will never gain:

- a frame injector, soft-AP or deauthentication transmitter;
- a handshake or PMKID capture-for-cracking pipeline;
- credential capture, a captive-portal harvester, or any collection built to be kept and correlated across sessions;
- features for evading detection.

It does *recognise* those things being done by others. Harvest detects handshake and PMKID collection from the shape of the exchange, reading one message number and one flag from each sign-in frame and keeping none of the material. Rival names the hardware. Knowing what an attack looks like is the defensive half; holding the means to run it is the half that stays out.

Those lines are enforced socially in [CONTRIBUTING.md](../CONTRIBUTING.md) and mechanically by the [transmit fence](POLICY.md). A pull request that crosses them is declined on sight.

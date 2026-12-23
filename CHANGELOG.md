# Changelog

## v4.8.1 - heard in a crowd

> [!NOTE]
> **Coming from v4.8.0, or anything since v4.4.0, no erase is needed.** The
> partition table has not changed.

**A fake-network flood that is over stays over.** The detector keeps the last
128 names it heard, and a flood, or the drill that plays one, left it full of
names heard once. From then until a restart, one new network was enough for
"fake networks flooding" to come back as a possible attack. A name heard once
or twice now stops counting two minutes after it was last heard. In a
replayed quarter of an hour the false reading stood for 132 seconds before
and none now.

**With "Hacking tools nearby" open, a second attack is told too.** Opened by
hand, it said "Bluetooth spam" for the first attack and went on saying it
after the attack had stopped, until you left the page; a second attack was
then the one it had already told you about, and raised no alert. It now lets
go about seven seconds after the last of it, and the next attack is a new
one. The lantern watching by itself was not affected.

**A crowd no longer hides Bluetooth spam.** With fifty or so phones and
earbuds in range, spam at fifty a second was not noticed at all: the crowd
filled the list of addresses the detector keeps, and the spam pushed itself
out of it before it could be recognised. A flood that keeps changing its name
was not noticed in a crowd at any speed. In simulated rooms both now are,
except that in a hall of two hundred a flood that keeps changing its name is
still missed about half the time. A crowd with nobody spamming is hardly ever
called more than it was, and a hall with ninety pairs of earbuds in it, which
used to be called spam for as long as it stayed full, is quiet about half a
minute after the device is switched on. No real crowd has been tried yet.

**The code is tidier, and nothing else changes on the glass.** The longest
functions of the screen, the console, "Kicked off Wi-Fi" and "Hacking tools
nearby" are split into short ones. Old and new were run side by side before
each change went in, and answered the same.

## v4.8.0 - alive in every mood

> [!NOTE]
> **Coming from v4.7.2, or anything since v4.4.0, no erase is needed.** The
> partition table has not changed.

**Finding your way takes fewer rules.** Press and hold goes home from any
page in one go; from a few pages down it used to take several. While you
hold, two comets climb the rim from its foot, one up each side, laying a
trail of small lights, and meet the top as the hold is made; let go and they
fall back the way they came. The lantern's own page never draws them: there
is nowhere to go back to from there. Swipe up and down turns the pages of a
page that has more than one. Swipe right goes back: a check returns to the
sheet it was opened from, on the page you left. Tapping the glass outside
the cards works as tapping the card does.

**The keeper is alive in every mood, not only the quiet one.** Worth a look
was two poses, 1.2 s apart, with a question mark the edge of the picture cut
in half. Now it wonders, looks about, gets out a magnifying glass and
searches through it, one eye enormous. Wary looks overhead and shivers. An
alarm waves its arms and shows an exclamation mark, the lamp's flare
unchanged at twice a second. Asleep it breathes, nods, and blows a bubble at
its nose; the all-clear sways. The quiet room has three more scenes: a dance
to its headphones, juggling, and a shooting star. It takes its time
over all of it but an alarm. Thirty-six new pictures for each keeper. The website's film of the
quiet room showed the wrong scene under some of its captions, and is put right.

**Bluetooth spam is called sooner, whenever it begins.** It took nine
to eighteen, or longer, depending on when it began. Between its own turns the
detector hears a tenth of the air, and asked for the radio only when that
tenth had passed the full test. It now asks on much less: a few addresses
nobody has heard, at one signal level, or one address changing what it claims
to be. Asking shows nothing and says nothing; only a full turn of listening
can still call an attack. The background scan also opened every 100 ms, in
step with tools that send every 20, 50 or 100, and could miss them for many
seconds; it now opens every 87. On the board the pairing-spam drill, started
between turns, was called after 9.1 and 11.7 s by v4.7.2 and after 4.1, 4.7
and 3.9 s by this. In simulated crowds the false alarms are as few as before.
A burst of a few packets, or of two or three seconds, is still usually missed.

**Five Wi-Fi attacks a single frame can show.** The Ward check now counts
channel-switch notices that no access point it knows would send, frames whose
fields do not add up, bursts of sign-in requests from many addresses, bursts
of WPA3 sign-ins at one access point, and a known network that turns weaker
than it was. Each is scored alone and capped: one kind by itself is never
more than a hint, and two are never more than a suspicion. They are lines
among the check's numbers.

**The keeper moves smoothly.** Its frames were chosen by the page's repaint,
every 105 to 130 ms and never even, so a run of 100 ms pictures dropped some
and held others; the lantern, all body and no arms, showed it most. It now
has a clock of its own, looked at fifty times a second. A picture that leans
or crouches differently from the last glides there about its foot. The
juggling, the shooting star, the magnifying glass and the bubble have
halfway pictures, eighteen more for each keeper. The README's films are
twenty-five frames a second in full colour, where they were ten in 128.

**The tour is done, not read.** Each step asks for a gesture and moves on
when you make it. A press that is not the one asked for does nothing, and
a swipe to either side still leafs through. Its lines are checked on the
computer for fitting the glass: one had shipped cut off mid-word.

**Tapping the keeper does what the page says it will.** It clears only while
the home page is offering to clear. With an attack you have not looked at,
it opens that attack's card, and otherwise What I found.

**Bluetooth spam that stops and starts again is a second attack.** The
detector never told the watch ring when it had last heard the spam, so the
first run was never over: a second one, as strong as the first, changed
nothing on the glass until somebody cleared the finding. The front page now
says ATTACK OVER once the spam has been quiet for fifteen seconds, and a new
run is dated and shown afresh. On the board, two pairing-spam drills half a
minute apart: over was said 17 s after the first ended, and the second was
called 16 s after it began.

**Bluetooth spam sounds the alarm and brings its card up.** It is still shown
in orange, as a possible attack, but no longer waits on the front page to be
noticed. A second run does it again. Its card, once it stops, says to keep
Bluetooth off, where it said to stay off "this network".
It is called "Bluetooth spam", where it was "somebody else's radio", with a
picture of its own and advice that says what is being done.

**A place's sheet names its checks by what they look for.** "Password grab"
and "Copycat network", with what each says now above it, where the row led
with the detector's code name.

**Lines on a card are broken evenly,** where the last word used to sit alone
under a full line. Several checks also name the control to tap, and say
"no name heard yet" where they showed a blank.

**A check's numbers, and every tool, are drawn on the cards the rest of the
device uses.** The rows behind a check, and the pages of System, Ring,
Survey, Aegis and Footprint, were the last page left from the face before
this one: a title in small capitals, two column headings and one line a row
in the smallest type. They are now the cards Who and what is drawn on, one
tap earlier. A reading is its label at the left and its value at the right,
the value in the larger type and in the colour of its verdict, so a page is
read down its right-hand side. A network or a device is its name, under what
was concluded about it, with its channel and level at the right. A row that
is a whole sentence is one line in the middle of its card. A chevron is
drawn only on a row that answers a press, and only such a row lights under a
finger: System's settings do and its uptime does not. The page is headed
"The numbers" over the check's own question, a tool by its name over what it
is for, and an opened row by the row. The hint under the rows names only
what works on that page. Census and Probe say "grade E" where they said "E":
a card has no column heading to explain a letter.

**A detector that is busy for a moment no longer empties its page.** A
detector fills its rows under a lock it does not wait for, so that the
screen can never stall the listening. Now and then it answers "no more rows"
early, and the page believed it: Roster's list went to its empty page and
came back on page one, and a device opened from it closed by itself. A list
that comes back shorter is now held for half a second before it is believed;
one that grows is believed at once. On the board, with 26 devices in the
list: Roster stayed on page 3 of 7 through five photographs and an opened
device was still open at five checks in a row, where the same steps before
lost the page in one photograph of six and closed the device both times.

**The keeper has five more things to do in a quiet room, and sweeps its beam
more smoothly.** A boat sails round its foot and is greeted as it leaves. A
moth comes to the lamp and circles it six times. It blows soap bubbles and
laughs when one bursts. It sneezes, twice. The lighthouse signals with a
flag in each hand; the lantern, which has no arms, looks about and smiles
instead. The beam it sweeps passes through nine bearings where it had five.
A scene begins about every 17 seconds where it was every 25, and with the
three above a round of them is thirteen scenes in a little over three and a
half minutes. The image is 6.24 MB of its 7 MB. None of the pictures change the colour of the lamp, which is still the verdict, and a
scene plays only while the room is quiet.

## v4.7.2 - once a tap

> [!NOTE]
> **Coming from v4.7.1, or anything since v4.4.0, no erase is needed.** The
> partition table has not changed.

**A drill that plays to its end is cleared, as a stopped one is.** v4.7.1
said that what a drill raised goes when it ends. That was true of a drill
ended with `drill stop` and of no other: one left to finish kept its
findings, and the first time a detector noted one again after the drill's
tail it lost the drill's mark. Nine drills played in order on the board left
six rehearsals in What I found half an hour later, counted on the front page
as "6 attacks", and a stop typed then cleared nothing because nothing was
still marked. A drill that runs out now schedules the same wipe a stop does,
five seconds past its tail, and one started in the meantime carries the
earlier one's wipe with it. On the board: a deauth drill left to finish was
cleared 25 s after its last frame, and a second drill started over a first
cleared both.

**A Quick settings tile is redrawn once a tap, not three times.** Every tap
of a tile flashed lines across it. The drawing was clean when captured from
the device: the lines were on the panel, which is written a strip at a time
while it is being scanned, so a redraw is on the glass for a frame or two as
old strips and new with an edge between them. A tile lit under the finger,
went back, and then took its new setting: three redraws of the same tile in
a tenth of a second. A tile no longer lights under the finger. Its setting
changes about 25 ms after the touch, and that change is its answer. Rows in
a list still light: the page they open is drawn in the dark.

## v4.7.1 - at a touch

> [!NOTE]
> **Coming from v4.7.0, or anything since v4.4.0, no erase is needed.** The
> partition table has not changed.

**A short list of finds says more about each.** One find on What I found was
one row and an empty glass, with everything known about it two taps away.
The rows a short list does not need now carry those facts. With one find the
page shows three under it; with two, each has one, in its find's colour; from
three up it is a list again, a row a find. The facts are the ones Who and
what has always shown, most wanted first: who is doing it, what it is aimed
at, the address, when it was first and last heard, which check heard it, how
sure. A fact the row above already states is not repeated, and touching a
fact opens the find it is about.

Nothing is claimed that was not before. On an attack the address shown is
the network that was hit, and says so: the frames are forged in its name, so
the attacker's own address is not something a receiver can know. A thing
whose address was not kept says nothing about one.

**A drill no longer claims what was already in the room.** Everything noted
while a drill played was marked as the drill's. A Flipper that had been found
five minutes earlier was heard again during a drill, read "DRILL: this is
only a drill" on its card, and was cleared from the front page with the
drill's findings when it ended. A drill now owns what it raises: every attack
noted while it plays, and anything first heard then. What was in the book
before it began stays the room's. Something real that first appears during a
drill is still marked until it is heard again after it, because a verdict
reached while the drill's frames are in the air cannot be told from one they
caused.

**And what a drill did raise goes when it ends.** A finished drill's findings
were acknowledged and their mark removed, which left them in What I found
and in the front page's tally: "POSSIBLE ATTACK, fake networks flooding, 1m
ago", a minute after the rehearsal that made it, with nothing to say it had
been one. They leave every list and count now (`psg_retire`). Something real
among them is announced as new the next time it is heard.

**The alert sound tile works in every state.** In Quick settings it switched
the quiet hour and nothing else, so on a device that was muted it read
"Muted", took the tap, and still read "Muted". It goes round now: on, quiet
for an hour, muted, on again, and each state says what the next tap does.
Turning the sound on plays the short tick, so it is heard to have worked.

**Choosing a keeper does not black the screen.** Changing keeper tore down
every widget on the glass and built it again, which is a frame of black, on
a page that does not show the keeper. Nothing needed it: each keeper picture
knows which frame it holds, so the next page simply draws the one chosen.
Only a change of theme rebuilds the face.

**A touch is acted on at once.** A touch was filed by the display's task and
picked up by the interface at its next tick, twenty a second, then painted
at its next repaint, ten a second: up to 150 ms in which nothing had begun.
Measured on the board over 26 page changes, the wait from touch to the glass
being told was 88 ms at the median and 162 at worst. Whoever files a touch
now wakes the interface, the pass that acts on it paints in the same breath,
and a paint the display was too busy to take is tried again in 10 ms instead
of 100. The median is 21 ms. The tick and the repaint rate are unchanged for
everything that is not a touch, so the detectors keep their share of the
processor. The worst case is still about 150 ms: that is the display
finishing the frame it was drawing, which nothing here shortens.

**The fade up is 120 ms, from 160.** With the page drawn in the dark in the
same 110 ms as before, a page is fully lit about 230 ms after the light goes
out, where it was 280. Together, touch to a fully lit page is about 250 ms
at the median, from about 370. The log says `touch: on the glass N ms after
it was made` for each one, beside the display's own `page change` line.

**The brightness is never sent across a frame.** The brightness is a command
to the panel on the same bus as the pixels, and the tile, the screen saver
and the console sent it from the interface's task without holding the
display. The panel driver is not written to be entered twice. Sent while a
frame was going out, the command cost that frame a strip of pixels: torn
lines across the brightness tile, which is what is being redrawn when it is
tapped. With touches acted on at once it could do worse: each task collected
a transfer the other was waiting for, and the screen froze until a reset. On
the bench, 80 quick taps of the tile froze the display within the first few,
every paint refused from then on; v4.7.0 as released took 160 without
freezing. The command now goes with the display held, between frames, and if
the display cannot be had in a quarter of a second it goes when it is next
let go. 240 taps over three runs: no freeze, and no more paints missed than
v4.7.0 misses.

## v4.7.0 - set properly

> [!NOTE]
> **Coming from v4.6.1, or anything since v4.4.0, no erase is needed.** The
> partition table has not changed.

### The interface

**The typeface is Inter.** Every size on the glass is built from Inter by
[`tools/fonts/build_fonts.py`](tools/fonts/build_fonts.py): the text cut at
Medium for everything that is read, the display cut at SemiBold for titles
and the verdict word. The sizes are the six the layout has always used and
the baseline sits within a pixel of where it was, so nothing moved; Inter is
narrower at every size, so everything that fitted still fits. Digits are
tabular: a clock, a percentage or a count no longer shifts sideways as it
changes. The clock's colon is the raised one, level with the middle of the
digits. Network and device names with accented Latin letters are drawn as
written, where they used to show boxes.

**Punctuation is typeset.** A line the device writes separates two phrases
with a middle dot where it had a spaced hyphen, a row that opens something
is marked with a chevron where it had a greater-than sign, and an apostrophe
is an apostrophe. Only the device's own lines: a network's name is drawn
exactly as it was heard (`ps_typeset`, host-tested, including that it never
makes a line wider).

**No cut lands inside a character.** Every fit and wrap counted bytes, and a
name in UTF-8 cut at the wrong byte handed the font half a letter. Cuts step
back to a whole character now, tested at every width.

**The glow behind the keeper is smooth.** It was drawn from a smooth map and
still showed rings, because the graphics library blends into the 16-bit
frame with five bits of alpha: eight levels across the whole glow, each a
ring, and an amber glow ended in a green rim. The map is dithered by half a
blend step in a fixed even pattern ([`tools/aura/gen_aura.py`](tools/aura/gen_aura.py)).
It costs nothing to draw.

**Lists follow the glass.** Each row in a list was as wide as the circle
allowed at its own height, and the stack sits a little low, so four rows
were four widths and it read as a mistake. A row now shares its width with
the row opposite: two widths, wider through the middle where the panel is,
the same above the centre as below it. The width is measured to the card's
rounded corner, which is worth twenty pixels a row, and a row's name is set
a size larger.

**What is in a row lines up.** The cards follow the glass; their contents
do not. Every row's bar, text and chevron sit where the narrowest row's
would, so a list starts its lines in one place and a page of readings is a
table.

**A short list sits in the middle.** One finding was drawn in the first of
four slots with the lower half of the glass empty under it. A list that
fits on one page is laid out for the rows it has, about the centre, each as
wide as the circle is there. A list with a second page keeps its four
slots, so a row does not move when the page turns.

**Readings have a column of their own.** Weak networks padded each name
with spaces to line up the channel and the signal after it, which a
proportional typeface cannot do: the column landed wherever the name ended.
A row can now carry a middle reading, set flush right beside the value, and
the channel and signal, the networks on a channel and the like are in it.

**Quick settings is four tiles.** It was four list rows, each saying "tap".
It is a square of tiles in the middle of the glass now: what the setting
is, what it is set to in large type, and what a tap will do ("tap for 75%",
"tap: quiet for 1 h"). A tile is filled as far as its setting goes, so
brightness reads as a level, and a thing that is on is lit.

**Advice that turns a page turns it evenly.** Five lines of advice were shown
as four and then one, and the second page was two words alone on the glass.
The pages share the lines now: three, then two.

**A row answers the finger.** A row lights the moment it is touched and lets
go when the finger does, instead of showing nothing until the page behind it
had been drawn.

**Every page has a picture.** Beside the keeper, most pages showed a model of
the thing they are about and ten showed a small line drawing instead, because
what they report is not an object: a grade, a guard, a list, a load, a
direction. Each has its own model now, made in the same scene and palette as
the rest. Weak networks is an access point with its padlock standing open,
Guard one network an access point behind a shield, Devices around you a
laptop, a phone and a speaker, How busy the air is a row of bars, Find a
transmitter a handheld finder; System, Survey, Ring, Aegis and Footprint have
theirs too. 212 KB of flash for the ten.

**A page's title is measured, not counted.** "Quick settings" was set at
16 px beside pages whose titles were 28, because the fit allowed every letter
the width of the widest and found room for thirteen. It is measured in the
real font now, and fits at 28 with room to spare.

**One way of saying when, and which page.** The home page said "7min ago"
where every list and card said "7m ago", and a page of readings numbered
itself "1 / 5" where a list said "page 1 of 5". Both say it the second way.

**The advice is about the find.** Everything the attack watches raise is
filed as an attack, and the home page's line for an attack is "stay off Wi-Fi
here", which it also said under a tone in the air and under a network that
had only changed. Those two have their own lines: "close apps that listen"
and "check what has changed".

**The colour key sits in the middle of its page.** In the guide it stood
forty pixels left of centre, with its last row five pixels above the sentence
beneath it. It is centred, and shares the room above and below evenly. The
keeper's own sentences there have real apostrophes.

**Small things.** Advice that ends a page on a full stop and has more behind
it was drawn "radio....": the mark for more replaces the stop. A check's
status line that is the name of a network is drawn as the name was heard,
with nothing typeset.

**The detectors write sentences.** Some ninety lines across the checks
joined two thoughts with a typed hyphen: "Warmer - keep going", "WPS on -
PIN forceable", "Trackers nearby - ordinary in a public place". Each is
written with the mark it wanted, a colon, a comma or a full stop, and none
is longer than it was. The words are otherwise the same, and
[docs/DETECTIONS.md](docs/DETECTIONS.md) quotes them as they now read.

### The microphone check

**Whisper called the bottom of its own meter a tone.** It measures five
pitches and asks whether one stands above the others. In a quiet room the
18 kHz reading sat about ten counts above nothing, out of 32,768, which is
the converter's own noise and not sound, and nothing asked whether a reading
was large enough to be one. So a flicker there stood "above the room": on the
bench the verdict went QUIET, TONE PRESENT, TRACE and back inside five
seconds, and the home page said an inaudible tracker had been found. A
reading within sixteen counts of the bottom of the meter no longer counts as
present, in any band you cannot hear. On the host, the flicker that scored
BEACON LIKELY two times in three scores QUIET every time, and a tone six
times larger, still far too faint to hear, is found as before. On the board:
forty seconds of the same room, QUIET; a 19 kHz tone played from a laptop,
BEACON LIKELY 80 within a second; QUIET again when it stopped.

**It is called what it is.** The finding was "an inaudible tracker", which
reads as an object in your bag. It is "a silent tracking tone".

**Asking for a check over USB counts as somebody being here.** A check left
open for two minutes goes back to the ring, counted from the last touch, and
the console was not a touch: on a board that had sat for two minutes,
`lens mic.whisper` opened the microphone and closed it 123 ms later.

### The repository

The README is a description of the device again, with photographs of the
interface as it is; how it is tested moved to [docs/TESTING.md](docs/TESTING.md).
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) credits the open-source work
the firmware is built on. Internal review notes, pictures of interfaces that
no longer exist and two unused scripts are gone, and the simulator writes its
pictures to `build/render` instead of into the tree.

### The website

The website changed, and it deploys on its own.

**The installer page lets you choose the release.** It installed the newest
one and nothing else. Now the newest is chosen when the page opens and every
earlier release that published an image is in the list beside it, 39 of them
back to v1.1.0, with step buttons, a table by release line, and a link that
carries the choice (`.../#v4.5.0`). For the chosen release the page shows
when it was published, the size of the image and its SHA-256, and says
whether that checksum is the one the release published. Choosing an older
one says so, and says to let the installer erase when its partition layout
is the one from before v4.4.0.

**Check the image** downloads the file the page is about to install, hashes
it in the browser and compares it with that checksum, so a cut-off or stale
copy is caught before it reaches a board. It is the site checking its own
copy, so the release's checksum file on GitHub is linked next to it. The
image can also be downloaded, and the esptool command for it copied.

**The site refuses an image that is not what its release says.**
[`tools/site/build_site.py`](tools/site/build_site.py) assembles the site
from the releases: each image must be a whole flash image (an image header
at 0 and a partition table at 0x8000, because the page writes it from
address 0 and an app-only image written there leaves a board that does not
start), must not be cut short, and must match the checksum its release
published. An older release that fails is left off the list with a warning;
if the newest fails, the site is not rebuilt and keeps what it had.
Deploying with an older tag rolls the site back to it and leaves later
releases off. All 39 pass. The generator has its own tests, run in CI and
again before every deploy.

**The keeper is on the page**, on a round black screen, in its five moods
with what each one means. It is not a recording:
[`tools/site/make_keeper.py`](tools/site/make_keeper.py) compiles the
firmware's animation code and asks it which frame to show every tenth of a
second, the way the README's animation is made, and the page plays that
back. CI runs the same question again and fails if the committed timeline
is no longer the firmware's. It holds still for a reader who has asked for
reduced motion, and stops while the page is not being looked at.

Light, dark or the system's choice can be picked on the page and is
remembered.

## v4.6.1 - the page swap, as it was

> [!NOTE]
> **Coming from v4.6.0 or v4.5.0, no erase is needed.**

**Changing page is a cut and a quick fade again.** v4.6.0 dimmed the old
page out over 90 ms before the new one was drawn, and shaped the fade up
for the eye. On the glass that was a blink: a touch changed nothing for
90 ms, and the fade up had a ninth of its light back a third of the way
through. Measured on the board, a fully lit page came 358 to 411 ms after
the swap. The owner looked at both and preferred the old one, which was
right.

It is back. The light goes out on the frame that carries the change, the
page is drawn in the dark in 82 to 139 ms, and it is fully lit 247 to
307 ms after it went out, with most of the light back at the start of
the fade. Nothing is held back, so a touch costs no wait, and the code
that held LVGL's refresh for the fade-out is gone with it.

Unchanged from v4.6.0: the breath when the room's verdict changes in
place, the splash dimming away before the first page, and the keeper's
poses. Nothing in a detector changed.

**The browser installer says what is true.** The page at
at0m-b0mb.github.io/Pharos-ESP32S3 has always served the audited image of
the newest release, and its words were from v1: that the screen was not
driven yet, that the build ran on a simulated board, that nothing had
been tried on hardware. All three stopped being true long ago. The page
is rewritten: it names the version it is about to install (read from the
manifest the site build stamps next to the image), links that release's
notes, and says plainly that writing the single image resets saved
settings.

## v4.6.0 - read against the attack

> [!NOTE]
> **Coming from v4.5.0, no erase is needed.** The partition table has not
> changed. From v4.3.0 or older, erase when you flash, as v4.4.0 asked.

**Every detector was read line by line against the attack it is for.**
Four reviews: the Bluetooth trackers and pairing spam, the Wi-Fi
disconnect and handshake detectors, the impostor-network detectors, and
the ring that shares one radio between them. Each claim in the code was
held to the standard it implements and to how the attack tools behave on
the air, and each of the forty-five findings was first written as a test
that failed. A fix counted only when that test passed and failed again
with the fix taken back out. Most are fixed here; what was declined or
left open is at the end.

**Attacks that were being missed.** Scores are from the host tests, which
replay the attack frame by frame; the bands are the ones on the glass.

| what happens | v4.5.0 | v4.6.0 |
|---|---|---|
| Disconnect flood sent both ways between router and client, as the tools send it (Watch, camped) | 73 `SUSPICIOUS` | 93 `FLOOD LIKELY` |
| the same, overheard while hopping | 60 | 88 |
| Handshake capture driven by disconnects addressed to everybody (Harvest) | not attributed | `HARVEST LIKELY` at the fourth round |
| A collector working a busy room (Harvest) | 46 | 92 |
| Bait network that also beacons the names it answers to (Karma) | 0 | 94 |
| the same bait once sixteen honest routers have answered a scan (Karma) | 0 | 94 |
| A fixed list of invented network names, repeated (Mirage) | `QUIET` | `SUSPICIOUS`, held while it is on the air |
| An open copy on a factory address, 18 dB louder than the router (Twin) | 64 `ANOMALOUS` | 80 `TWIN LIKELY` |
| An open copy of a name carried by sixteen or more radios (Twin) | 0 `CONSISTENT` | `TWIN LIKELY`, the copy named |
| A network that drops to open while it is being watched (Census) | D, for good | F |
| the same against a remembered baseline (Sentinel) | `UNCHANGED` | `INVESTIGATE` |
| WPA and WPA2 mixed mode still offering TKIP (Census) | D | E |

Census, Twin and Sentinel kept the strongest security a network had ever
announced, so one that went open was graded on its past. The grade now
follows the air: three weaker beacons lower it, an answer to a scan never
does, and when the stronger settings keep coming back the detail page
says "two senders, one address". A flood of invented networks could push
the real ones out of Census's table of 64; the table now gives up the
radios it has barely heard first. Twin judged the first sixteen radios of
a name and never saw the seventeenth. Two clocks behind one address read
as a router rebooting for ever; they read "two at once". Sentinel's
baseline held 48 radios against a sweep of 64, so the last sixteen were
"new" every time; it holds 64.

On the ring, an attack that stopped and started again was announced once.
Each episode is now its own: closed after fifteen quiet seconds and a
reading back below elevated, announced again when frames return. A ring
of one detector did not restart after a page was closed. A detector's
page left open by hand kept the radio until somebody came back; it
returns to guard after two minutes without a touch. A full findings book
could not take a follower; the least serious entry now gives way.

**False alarms that are gone.**

| what happens | v4.5.0 | v4.6.0 |
|---|---|---|
| Walking into a cafe where somebody has a tag (Vigil) | 69 `PERSISTENT` | 30 `SEEN` |
| An AirTag with its owner beside it, seen in three places (Vigil) | 80 `FOLLOWING` | 44 `SEEN`, "Find My nearby" |
| Eight phones leaving a network at once (Watch) | 71 | 57 |
| A genuine disconnect, retransmitted across a beacon (Watch) | 30, counted as proof | 17 |
| Three failed joins on a network that protects its management frames (Watch) | 26, counted as proof | 2 |
| A router restarting twice with eight clients (Harvest) | 70 | 46 |
| A mesh whose nodes all use made-up addresses (Twin) | 46 `ANOMALOUS` | 28 `MIXED ESTATE` |
| WPS first heard in a later sweep (Sentinel) | `NOTABLE`, one downgrade | `UNCHANGED`, a note |

A tag that says its owner is near is held at `SEEN`: the standard the tags
follow has a bit for it and Vigil was not weighing it. Sightings are held
back until a place has been judged, so arriving somewhere is not counted
as being followed there. Rival counted every earbud and watch in the room
towards "six different accessories" and called pairing spam on a busy
train; it counts forged models now, the ones one address switches between
or that come from throw-away addresses. A Flipper Zero was tabled as a
tracker by Roster; it is named and not tabled, and its remote-control
profile is named from its own registered address block. Probe matched
place words inside longer ones, so "Edward's iPhone" was a hospital ward;
words of five letters or fewer must stand alone. Watch said "source never
beaconed" of a phone disconnecting itself.

**Three faults found by measuring, not reading.**

The last four bytes of every frame were not the frame. The radio hands
over the check sequence with it, and every walk along a beacon took those
bytes for one more element: of 480 beacons in a row on this board, the
real elements ended four bytes short on all 480. About one beacon in
eighty-five carried a phantom element, and a few times an hour something
was "seen" that no access point sent.

WPS in an answer to a scan was never read once a beacon without it had
been heard, and many routers put it only there. It is now looked for
until it is found.

The speaker and the microphone share one audio clock. A chime played
before Whisper started left the microphone at a third of the rate Whisper
believed, so an audible 6.3 kHz whistle read as a 19 kHz beacon and real
ultrasound was not there at all. The chimes are rendered at the
microphone's rate.

**The walk test counts a walk in the hand.** `CHECK ME` asks for a walk
and shows the step count, so the device is held out in front, where an
arm takes the shock out of each footfall. A step needed a swing of
180 mg, which is a device in a pocket: the count could sit at nought for
somebody doing what the screen asked. The bar now follows the walk, half
of what the recent swings have reached and never under 90 mg, and steps
still count only inside a steady rhythm at a walking pace, which is what
keeps a shake, a tremor, taps on the glass and a bumpy ride out (each has
a test). The resting estimate of gravity could also stop up to 63 mg
short of the truth and leave a device on a desk reading as moving; it
settles now. `motion` on the console shows the bar, the strongest swing
in each of the last twelve five-second stretches, and how strong and how
far apart the swings have been. The new bar is tested against simulated
walks, and after the release it was walked with the board in the hand:
the count climbs.

**Pages fade out as well as in, and the keeper moves between poses.** A
page used to cut to dark. It now fades out over 90 ms while the next one
is drawn behind it, and fades up over 180: measured on the board, the new
page is drawn in 84 to 140 ms and lit again 264 to 332 ms after the old
one began to leave. Both fades follow the eye's curve, not the panel's.
When the room's verdict changes colour in place, the page takes one short
breath.

Each keeper had 36 rendered frames and stepped between them. Twenty-seven
more were rendered from the same Blender scene, in-betweens for each of
its gestures, so a wave, a look round and a cheer are played through. It
hops when it cheers, and settles onto a page when the page arrives.

**2.2 MB of flash back, with more frames in it.** The keeper's frames
were stored as raw pixels and were most of the 6.5 MB app. They are
stored deflated and unpacked as each is shown, by the decompressor
already in the chip's ROM: 4 to 5 ms a frame, 8 ms at worst, 366 KB of
PSRAM. With 126 frames where there were 72, the app is 4.3 MB.

**Declined, and why.** A second service number said to be Pebblebee's
could not be found in the Bluetooth register or in a capture, so it is
not matched. A single key request left unanswered on a join that was
never used is one event seen twice, not two, and is not called. Harvest
counts one disconnect addressed to everybody as one drop however many
clients return, because a router restarting looks the same; a capture
driven that way is called a round later. A tag whose owner is near is
never called a follower, so somebody following in person with their own
tag in their pocket is not flagged by it.

**Still open.** Squall cannot interrupt from the ring: a hopping receiver
stops at 36, and the documents had said otherwise. It cannot see a
jammer that is pure noise, because the radio's noise-floor reading is not
wired to it. A management frame carrying an HT Control field has its
reason read four bytes early. A disconnect tool that sets the retry bit
escapes Watch's frozen-counter test. Sentinel never admits a 65th radio.
Repeated attack episodes each announce, with no limit on how often.

**Five faults in the drills, found by playing all of them on the board
for this release.** The proven-forgery drill (`drill 3`) stopped at the
end of its storm and never played the clients coming back: at that point
the scenario answered "here is a frame" without writing one, and the
device was left holding the last frame with a time from the wrong clock.
A drill started within half a minute of stopping another had its card
wiped mid-run by the first one's delayed clean-up, and what the engines
still held came back as a second alert. And the fake-network drill's
leftovers outlived its clean-up: Mirage needs 111 s to let go of seven
hundred names, the clean-up came at 25, and the remainder was noted again
without the drill's mark. And the handshake-grab drill (`drill 9`) was
never called if any of five other drills had been played in the ten
minutes before it: it disconnected clients of the address those drills
beacon as a protected network, and Harvest rightly discounts a forced
rejoin on a network that showed 802.11w. From a cold start it was called
in seconds, which is the only way it had ever been tested. The two
handshake drills now play on networks of their own. And once the
proven-forgery drill's clients really did come back, they came back and
said nothing, which is the one thing Harvest watches a join for: three of
them read as "joining this network and never using it" for two minutes
after a drill whose mark comes off at twenty-five seconds. They now use
the network, as a client that got back on does. Each scenario is held to
writing every frame it announces, and both handshake drills are played
after every other drill.

**And one on the front page, found the same way.** A second kind of attack
on a network took over the first one's entry and its line, but the entry
stayed the first watch's in the books. A disconnect flood on a network
that had been copied four minutes earlier read ATTACK OVER, quiet for
255 s, until it reached the alarm: the page was asking the copy's watch
whether frames were still arriving. The watch whose words are on an
attack's entry now owns it.

**Also:** the fuzz harness reads the new WPA-element parser; the host
suite went from 1,469,729 checks to 4,180,104.

## v4.5.0 - the whole ring listens

> [!NOTE]
> **Coming from v4.4.0, no erase is needed.** The partition table has not
> changed. From v4.3.0 or older, erase when you flash, as v4.4.0 asked:
> the app partition grew to 7 MB in that release.

**v4.4.0 let one detector hear every frame. Now every detector that can
use it does.** Mirage, Karma, Twin, Harvest, Roster, Rival and Vigil were
wiped each time they were given the radio and judged on the five seconds
they then got. An evil twin needs the genuine radio and the copy in the
table at once. A bait network needs the phone's question and the trap's
answer inside one turn. A handshake capture had to happen in Harvest's own
slice, and Harvest was switched off. Each of them now overhears the frames
it needs under whichever detector holds the radio, keeps what it has
learned, is judged four times a second in the background, and asks for the
radio when it hears something. Karma and Harvest are armed at first boot:
nine detectors of the sixteen on the ring.

Rehearsed on the board with the drills, under the ordinary ring. A drill
is the device playing an attack to its own detectors; nothing is
transmitted, and these are not measurements of a live attack. Times are
from the first attacking frame:

| drill | first sign | the alarm |
|---|---|---|
| fake network flood (6) | 0.1 s | 4.2 s |
| bait network (7) | 0.4 s | 4.3 s |
| evil twin (4) | 0.5 s | 3.8 s |
| pairing spam (8) | | 2.4 to 7.0 s over three runs |
| handshake grab (9) | 3.7 s | 7.3 s |
| PMKID harvest (10) | 2.4 s | 7.3 s |

In v4.4.0 each of these waited for its detector's turn to come round, and
two of the detectors had no turn.

**Bluetooth is heard all the time.** It was heard only while Vigil, Rival
or Roster held the radio, about five seconds in a minute, and a tag
separated from its owner advertises every two seconds. A second passive
scan now runs in the background, 10 ms in every 100, and steps aside while
a detector runs its own. The one 2.4 GHz receiver is shared, so the price
was measured before the number was chosen:

| Bluetooth | Wi-Fi beacons heard |
|---|---|
| off | 100 % |
| background, 10 ms in every 200 | 95 % |
| background, 10 ms in every 100 (the default) | 90 % |
| background, 20 ms in every 100 | 82 % |
| a detector's own scan, 30 ms in every 60 | 44-57 % |

`listen` on the console shows and changes it, and `air` now splits the
hear rate three ways.

**Overhearing is a lead. Staying is the judge.** A frame caught while
hopping past a channel, or through a tenth of the Bluetooth air, is not
the evidence a turn is, and each detector was rebuilt around the
difference:

- What is heard counts whenever it is heard. What is *not* heard - a PMKID
  request nobody answered, a join that never sent data - counts only if
  the receiver sat on that channel for the whole wait. Otherwise the
  outcome is unknown, and it stays unknown.
- Rival counts in heard time: a second of the background scan is a fifth
  of a second of evidence, so a full room is not multiplied into an
  attack.
- A confidence ceiling is earned from the receiver's real share of the
  suspect's channel, never from the turn it happened to be in.
- Something overheard that cannot be judged yet scores nothing and asks
  for the radio, inside the budget v4.4.0 set. A turn that comes to
  nothing doubles the wait before the next, from 30 seconds up to ten
  minutes, so a busy room costs a look now and then and never an alarm.

So that Harvest can listen at all, data frames are now received under
every detector and thinned in the receive callback: every handshake
message is kept, and of the rest one frame per pair of addresses per half
second.

**What listening all day found.** A detector that ran for five seconds and
was then wiped never lived long enough to show these. Each was reproduced
at the desk, fixed in the engine and pinned by a test:

- *A full room was an advertisement flood.* 120 phones, watches and
  earbuds advertising once a second were called a flood on 180 of 240
  judgements. The engine now counts addresses heard for the first time.
  No flood in rooms of up to 200 devices, and a real one started in the
  same room is still named inside two seconds.
- *A device with an old password was a handshake capture*: HARVEST LIKELY
  at 78 in 21 seconds with nobody attacking anything. The access point's
  own retries are recognised, and the page says "A device keeps failing to
  join - usually an old password".
- *Sitting still was being followed.* While another detector camped on one
  channel Vigil saw a different set of access points, took it for a new
  place, and told a board that had not left the desk "A tracker stayed
  with you". A window gathered without a sweep of the band is set aside.
- *A copy of a network that had been switched off* went on being accused
  until its row aged out, two minutes later. Twin judges only radios heard
  in the last 20 seconds.
- *An attacker's Wi-Fi tool left Rival's list* at the moment the device
  camped elsewhere to look at the attack. Channels nobody has visited are
  no longer read as silent.
- *A network's weaknesses were never forgotten* once Roster's table was
  kept: each is now dropped after two minutes of the network being heard
  without stating it.

**Signatures, held to the registers they came from.** Checked against the
Bluetooth SIG's assigned numbers, the IEEE register and the published
message formats:

- "Separated from its owner" was read from the wrong place for Apple's
  network, and was the wrong way round: a tag in its owner's pocket could
  be called lost. The test is now the shape of the message. Tile, SmartTag
  and Chipolo tags that only list their service are seen, the cross-vendor
  unwanted-tracking advertisement is read, and so is Google's lost mode.
- The pairing-popup test read a byte that never changes as the pairing
  code, so that half of it could not fire; earbuds already in use were
  counted as requests to pair.
- A smart switch waiting to be set up was being called a cable implant.
  The match is now the network name the maker publishes. The same fact
  fixed a miss: an access point on an ESP8266, the chip most deauthers are
  built on, had never been seen as a dev board.
- An Amazon address block was listed as a Ring camera. Ring's own eleven
  blocks are in, and three Bluetooth appearance codes are corrected.
- A Flipper whose shell colour was never set is recognised.

The camera and surveillance catalogue is checked row by row against the
IEEE registry by `tools/check_catalogue.py`.

**Opening a detector shows a card, not a gauge.** The old sensor face - a
score, an arc and the detector's code word - is deleted. A detector's page
is the card an alert opens on: the keeper, a picture of what this check
finds, one verdict on the one ladder, its plain name ("Kicked off Wi-Fi",
"Copycat network"), what it is seeing and what to do. One step in is WHO
AND WHAT; one more is the detector's own numbers. Every attack the keeper
can name has its own picture, eight new ones. The screenshots in the
README still show the old face; retaking them off the panel is on the
roadmap.

**A start-up you can see, and pages that arrive whole.** The splash had
never been on the glass: it was drawn before the widgets existed, and it
said v3.6.1. It is held now, carries the build's own version, and
dissolves into the first page. The panel is brought up dark and lit only
once a frame has been sent, to remove the white flash at power-on; the log
shows the order, and it has not yet been confirmed by eye. A page used to
be watched arriving a strip at a time, so pages now change with the light
out, for 86 to 145 ms. The beam sits on the dots it points at and sweeps
to the next detector, and the keeper glances after it, upward too.

Then each part of the home page was hidden in turn on the board and a
redraw timed:

| home page | v4.4.0 | v4.5.0 |
|---|---|---|
| full redraw | 327 ms | 130 ms |
| drawn in the dark, on arrival | 204-219 ms | 121-145 ms |
| frames over 50 ms | 7.2 % | 0.1 % |

**5 MB of memory back.** Three options copied from the board maker's demo
in August copied the whole app into PSRAM at boot. The app is 6.5 MB now,
most of it the keeper's rendered frames, and an 8 MB chip had 568 KB left
with everything running. Read-only data stays in flash: 5,712 KB free.
What was given up is that a settings write now pauses code outside IRAM
for as long as it takes, as on nearly every ESP32. Tried with sixteen
writes, eight of them during the handshake-grab drill: no frame dropped
and the verdicts landed where they did before.

**The keeper no longer makes sounds of its own.** v4.4.0 gave it six short
tunes. They are gone, with their setting and the second page of quick
settings that held it. The alert chimes, their switch and quiet mode are
untouched.

**The documents were rewritten from the source.**
[docs/DETECTIONS.md](docs/DETECTIONS.md) is new: every detector, each
finding with the words it puts on the glass, the evidence it needs and
where it is known to be wrong. [ROADMAP](docs/ROADMAP.md),
[DESIGN](docs/DESIGN.md) and [REDBLUE](docs/REDBLUE.md) described v1.0.0
and were redone claim by claim, and the roadmap now lists what is built
and tested but connected to nothing: session reports, the record chain,
the evidence partition, the runtime estimate. Rival, Vigil and Aegis each
called their lowest band CLEAR, a word the policy forbids; they say QUIET,
and one shared test now holds every band, grade and state name to that
rule.

**Also:** five new drills, eleven in all (`drill 6` to `drill 10`: fake
network flood, bait network, pairing spam, handshake grab, PMKID harvest);
`screen splash` and `screen fx` on the console; the detectors moved to
`lenses/` and the interface split by topic, whole functions moved and
nothing else; the host suite went from 199,858 checks to 1,469,729, most
of the increase being the beam and layout tests walking every ring size
and every millisecond.

## v4.4.0 - always listening

> [!IMPORTANT]
> **Erase when you flash this.** The modelled props took the app past 6 MB:
> the app partition is now 7 MB and the evidence partition moved to
> `0x710000`. The browser flasher offers to erase; with esptool run
> `erase_flash` first. Nothing writes to the evidence partition yet, so
> nothing is lost. A board updated with `idf.py app-flash` alone will not
> boot - the partition table has to go too (`idf.py flash`).

**A frame used to reach one detector - the one holding the radio.** Each
detector listened for about five seconds in thirty, and an attack shorter
than its absence did not exist for it. This release starts ending that.
Watch, the disconnect-flood detector, now receives every management frame
whichever detector holds the radio, is judged four times a second in the
background, and asks for the radio itself when it hears something. A burst
caught in one hopping visit is a named *possible* attack at once (TAKE CARE,
no chime) and becomes an alarm only when time on the channel confirms it,
or when the evidence is a contradiction that needs no airtime. Every
out-of-turn hand-over shares one budget - one in fifteen seconds, three in
a minute - so nothing that can trigger one can pin the receiver.

Measured against the owner's own network with the console recorded:

| | v4.3.0 | v4.4.0 |
|---|---|---|
| flood start to the named alert | 45 s | about 1 s |
| a verdict while another detector holds the radio | impossible | yes |
| receiver stop at a detector switch | a whole dwell, up to 1 s | 1-8 ms |
| the attack declared over | never | 15 s after the last frame |

**An attack is named, held, and declared over.** The card and the headline
say which network and channel - "Deauth: Home-WiFi ch6" - instead of
"someone is deauthing". Watch keeps the radio while the frames keep coming.
Fifteen seconds after the last one the card turns amber STOPPED, with how
long it lasted, one falling note and a small cheer; the home face reads
ATTACK OVER and one press clears it. A second attack on the same network is
a new episode, announced again and graded afresh. The alert no longer needs
the home face to be showing: it used to fire only from there, which is why
it was 45 seconds late.

**The drill: the device tests itself.** `drill <n>` on the console plays one
of six scenarios - calm, roaming, disconnect flood, proven forgery, evil
twin, probe leak - through the real detection, hand-over, alert, sound and
card path, in real time, with nothing transmitted. Everything it raises is
marked: the pill reads DRILL, the home face says "this is a drill - all is
well", its networks are called DRILL-NET. `drill stop` ends it.

**The confidence ceiling tells the truth across a hand-over.** How long the
receiver was on each channel is now the radio's own ledger, kept across
restarts and detector switches and answered as a floor, never flattered. A
detector handed the radio no longer reads "100% on this channel" for frames
it heard while hopping.

**The keeper speaks, and the things it finds are modelled.** A few notes on
the speaker, never words: hello on a touch, *hmm*, a worried note, a cheer,
a yawn, a ta-da for a camera, a drone or a tool - never over the alarm, and
*Quick settings, page 2* turns it off. A finding's card shows the thing
itself at the keeper's side: a security camera, a body camera, a plate
reader, camera glasses, a drone, a tracker tag, the orange handheld, the
pocket sniffer, a box with antennas, a transmitting mast, a phone leaking
names - eleven props built in Blender in the keeper's own studio. The
README banner blinks.

**Interface faults, from a review of every screen and gesture.** The ring's
dots were coloured from the wrong scale (quiet drew yellow, alarm drew
grey). The second page of ATTACKED? and THIS PLACE could not be reached by
touch. A tap on a dimmed screen was thrown away. The glass said ALL QUIET a
second after power-on: it says LISTENING, with how far the first look has
got, until every check has had a turn. A check opened by hand paused every
other check silently: it says so, and goes back on guard after two minutes
untouched. A tap near a ring dot opened that detector and paused the rest:
the dots are status only. A possible attack is TAKE CARE, not a second
WORTH A LOOK.

**The radio, measured.** `air` on the console prints where the receiver
listened, what it lost, and what a channel switch (0.4 ms) and the receive
callback (44 us) cost. One number shapes what comes next: Wi-Fi hears 97%
of beacons with Bluetooth idle and about half while it scans at today's
window, so always-on Bluetooth needs a much shorter one.

**Also:** `screen dump` works again (the app image is copied into PSRAM at
boot, and the dump's second buffer no longer fitted - it streams a row at a
time now); a hop task that is made once instead of every start; bench tools
in `tools/bench/`.

## v4.3.0 - four questions on the ring

**A place is a question now, and the detectors are the evidence under it.**
The ring had five places and a drawer of twenty-one detectors over six
pages, each named something you had to already know. Now: THE ROOM,
ATTACKED?, FOLLOWED?, THIS PLACE, FIND IT and MORE. A question's page
answers in the ring's own words - all quiet, worth a look, something is
up, act on this - from the watchtower's live readings, with one row per
watch: its name over its verdict and how old that is, or over what it
looks for and "start" when it is not running. The ring keeps turning under
the page. A row opens that watch, the middle opens the one with the most
to say, the bottom strip turns a long family's page, and back climbs one
level: member, family, ring. Every detector is still registered and still
in the rotation; only the drawer is gone.

**Every screen reviewed by eye.** All 92 reachable screens were
photographed on the device and the parts that looked cheap fixed: a
quiet minute no longer draws a row of dashes over the headline; the
advice page carries the verdict word it explains; channel load is a word,
not "########"; a cut column header, three button faces whose sentence was
cut mid-way, Roster's missing count, a zero address on Twin's numbers
page, and a red "clock behind name" that a router reboot could trigger.

## v4.2.1 - the drills drill

**NEXT DRILL means the next one.** Footprint replayed the deauth flood
every time - nothing advanced the scenario - so five of its six drills were
unreachable from the glass.

**Each drill is judged by the watch built for it.** Every drill was graded
through the deauth engine alone, so "Evil twin" and "Probe leak" read GHOST
0: true of that engine, useless as a drill. The twin drill is judged by the
Twin watch, the probe leak by the Probe watch, each with a tell of its own,
and the two scenarios now carry the posture and the names those engines
read. On the device: Deauth flood BLARING, Proven forgery BLARING, Evil twin
"same name, weaker security", Probe leak "the names it asked for", and the
two calm controls GHOST.

## v4.2.0 - every detector tested on real air

Every detector engine was replayed the way the device actually hears the
world: a hopping receiver, five seconds a lap on the watchtower, frames
stamped late, every repeat delivered, crowds, mesh systems, band steering.
About forty faults came out, each fixed with a regression. The headline is
that the device now stays quiet in ordinary places and still speaks when
something real happens.

**False alarms that are gone.**

- *Rival* read a cafe of phones as hacking hardware IN USE on 99% of ticks,
  and one iPhone with AirPods reached IN USE in twenty seconds. The
  advertisement count is now distinct advertisers, the pairing measure a
  rate, and a crowd is told from one radio by whether addresses are kept.
- *Whisper* read a steady office as an inaudible tone within four seconds:
  its noise floor only ever drifted quieter and ratcheted to silence. The
  floor follows the room, bands are judged on a running average, and a
  tone has to stand above every other band. A real beacon still reads
  BEACON LIKELY.
- *Vigil* said a tag had followed you across several places in 96 of 200
  hour-long sits at home, and missed a real follow across three busy
  places. The landscape signature is 128 bits, a move must be seen twice
  and is measured from where a place began. 0 of 200 sits now.
- *Squall* called an ordinary 1/6/11 street jammed; overlap beside a busy
  channel is degraded, never denial. *Karma* called a mesh satellite an
  attack; a radio never heard announcing cannot be said to announce
  nothing. *Watch* called a WPA3 router's housekeeping a forgery. *Harvest*
  called band steering a harvest and missed a real one in a dense flat.
  *Probe* joined strangers' phones into one person. A car ride no longer
  counts as nine hundred steps.

**The home screen claims only what the evidence says.** A full sightings
book no longer hides a live attack behind an oversharing phone; a latched
finding is coloured for what it is and named "something was up"; "now"
means now; acknowledging reaches the book and a repeat alerts again; a
tracker upgraded to FOLLOWING interrupts. Disarming a watch keeps its latch.

**Grades see the whole posture.** WEP and open are told apart, enterprise
and FT-PSK networks are graded, mixed TKIP/CCMP is seen as mixed, legacy
WPA is named, and a WPS 2.0 router is no longer called PIN-exposed. Watch
can lock on and Squall can grade from the watchtower ring; a silent
microphone says so instead of QUIET; the device prints why it last reset.

**Verified.** 199,661 host checks; fence, display and lens audits; the
testers' own fixtures rerun against the fixed engines; three watchtower
soaks on the bench with no dropped frames and a clean fence.

## v4.1.1 - tested on real air

A bug-fix release. Two independent reviews of v4.1.0, then every screen the
device can show was photographed and its log read: all 21 detectors with
their advice and numbers pages, 28 inner screens, every action button.

**False alarms that are gone.**

- *Twin* accused ordinary routers of being evil twins. Heard the way the
  device really hears a router - hopping, five seconds a lap, stamped after
  the callback - nine of forty steady routers were "swapped", and the finding
  latched. The clock baseline now waits for a longer span, a rate change has
  to be seen again on a window that shares no data with the first, and a
  clone that does not copy the clock is caught by the jump. Zero of forty
  now, and a clone that does copy the clock is still caught.
- *Sentinel* reported an ordinary street as changed, five ways: WPS blinked
  on and off between a router's beacons and probe responses; the receiver's
  channel was recorded as the router's, so overlap read as MOVED; networks
  not yet graded were compared as if they were; a hidden network saying its
  name read as a rename; and REMEMBER HERE froze the first seconds of
  hopping. It now says NO BASELINE, learns the place for a minute after the
  press, and compares security only where both sides were graded.
- *Mirage* learns the room for thirty seconds of listening in total, so a
  home heard a piece at a time no longer reads SUSPICIOUS - and a screen
  held open from boot can still raise a real flood. Long sessions no longer
  water a flood's signals down.
- *Vigil's* follow check never hides a live FOLLOWING alarm, answers from
  what it saw during the walk, and its motion gate counts the last thirty
  minutes instead of "since boot".
- *Harvest* names what actually scored at the low band, and says ACTIVITY
  rather than HANDSHAKES when none were seen.
- An alert picks the most serious finding, not the newest.

**Navigation.** Swiping out of the drawer, closing an alert and leaving the
guide all land where they should, with the detector stopped and the ring
running. The away card cannot return to itself. A tap on a What I found row
opens the row it shows. FIND's NEXT TARGET steps through every network once.
A detector whose receiver will not restart says RADIO DOWN instead of a
stale all-clear. Theme and keeper changes no longer stack touch handlers.

**Verified.** 199,559 host checks, with new regressions for each of the
above; fence, display and lens audits; on the device, zero dropped frames
and a clean fence.

## v4.1.0 - easier to live with

Everything in v4.0.0, made easier to carry around and use.

**Quick settings.** Swipe down from any screen for brightness, alert sound
(on, or quiet for an hour), the screen saver and the keeper. Tap a card to
change it, swipe up to close. Home shows a mute mark while it is quiet.

**A screen saver.** The screen dims after a minute untouched and goes dark
after five, while the device keeps listening. A touch, the button or an alert
wakes it - and the touch that wakes it does nothing else. After a sleep with
something new to report, a **While you were away** card comes first; in a
quiet room the keeper says hello.

**Every detector, as a list.** The drawer shows four detectors to a page:
name, family in its colour, and what each looks for in plain words.

**One meaning for the centre.** The centre of a sensor face always opens
what it found. Actions that used to hide behind it - camp here, guard the
nearest network, pick a target, remember this place, change the alarm, next
drill - are labelled buttons now. The first time you leave home, the device
tells you how to come back.

**Am I being followed?** Follow's CHECK ME button runs a guided three-minute
walk and answers from Vigil's own judgement: nothing moved with you on this
walk, some trackers did, or you did not walk enough to tell.

## v4.0.0 - a face, five places, and claims it can back

Pharos gets a face, a front row instead of a menu tree, and a hard look -
against a real bench, not the test suite - at whether what it says is true.

> [!IMPORTANT]
> **Erase when you flash this.** The app partition grew from 3 MB to 6 MB and
> the evidence partition moved to `0x610000`. The browser flasher offers to
> erase; with esptool run `erase_flash` first. Nothing writes to the evidence
> partition yet, so nothing is lost.

**The keeper.** A little lighthouse lives on the glass and wears the room's
verdict - calm, curious, worried, alarmed with its lamp flaring red, asleep
when nothing is listening. Its mood is derived from the same verdict as the
headline and tested never to be calmer than the word under it. It blinks,
glances round, has idle scenes in a quiet room (headphones, tea, a book, a
beam sweep, a radar pulse) and cheers when a finding clears. The original
round lantern ships too: *Settings -> keeper* switches. Built in Blender from
source in `tools/avatar/`.

**Five places, not a maze.** The Room, Watch, Follow, Find and the drawer of
every detector are a row - swipe or tap an edge, dots on the rim say where
you are, hold anywhere for home. Tap the keeper for **What I found**: every
finding by name, most serious first; tap one for its card and again for
**technical details** (detector, address, maker, score, first/last seen).
A new attack or tracker the detector is sure of comes to the front with a
chime. Find and Sentinel now work from the screen, not only the console.

**A false flood alarm, fixed.** Mirage was reset on every five-second turn of
the rotation, so an ordinary home read as a beacon flood - with an alert and
a chime. It now remembers across turns; a replay of that home and a real
200-name flood are both in the tests.

**A deaf radio, fixed.** The new screens took the Wi-Fi driver's internal
RAM: every watch failed to start, Bluetooth and the touch controller's I2C
failed with it, while the glass looked fine. Pages now live in PSRAM (68 ->
20 KB internal), the Wi-Fi driver is initialised once, its queue is 16 deep.

**Claims, graded.** A suspicious watch is a *possible* attack in orange, not
ACT ON THIS. Hobby hardware (a serial bridge, a dev board) is not called
hacking gear. The colour follows the headline. What I found lists exactly
what the home verdict counts.

**Also:** battery percentage always on home (bolt when charging, USB when
plugged in); HALO, the face redesign this release builds on; Watch's forgery
detector can no longer be switched off by the attacker and its accusations
expire with their evidence; PMKIDs are read as KDEs, not byte patterns;
Vigil reports a follower in the mode it ships in; Squall's jam verdict is
reachable; a receiver that would not start no longer reports that it did.

## v3.6.1 - ten more, found by asking what must be true

Ten commits since v3.6.0. v3.6.0 came from fuzzing the verdicts; this release
came from taking the 50 properties that audit produced, re-checking every one
against the code as it now stands, and putting each survivor through three
adversarial readers. Twenty-two of the fifty did not survive that - several
because the property was never a rule this project made - which is the point
of running the panel at all.

**An ordinary roam was billed as a PMKID orphan.** `ph_settle()` took no clock,
so it could not tell a message 1 that was two milliseconds old from one that
was ten seconds old, and the lens calls it twenty times a second. A client's
message 1 was retired before its message 2 arrived, and nothing decrements the
counter afterwards. A PMKID in message 1 is how fast roaming works, so two
ordinary roams on an ordinary WPA2 network reached SUSPECTED at 46/96 with "A
PMKID was requested and never completed".

**A working building accused itself of being jammed.** `frames_total * 1000u`
is a 32-bit product and wraps at 4,295,000 frames - about half an hour of
camping on a dense channel. The wrapped value decides `barren`, and a loud
channel reading barren is DENIAL. 4294 identical dwells grade CONGESTED at 42;
the 4295th, bit-identical, grades DENIAL at 74.

**A block of flats reported a beacon flood.** The novelty rate divided a
LIFETIME count of names by the caller's twelve-second window, so the number
stopped falling as the same names spread over a longer time: forty names over
sixty seconds and over six hundred both read 200.0 a minute.

**Two strangers could be merged into one person.** Probe's link search took the
first candidate it met and stopped, so when two tracked devices both matched,
array order decided which person a new address joined. Fingerprints are shared
by every phone of a chipset and the sequence test accepts a 64-wide window, so
this is not rare. A link is now claimed only on a unique match, and the refusal
is counted rather than silent.

**One device showed two opposite claims on one screen.** The roster row said
UPLOADING while the expansion said "nothing exposed on air" with a green ok,
because the headline had no branch for that exposure. And "uploading
continuously" did not mean continuously: one frame every ninety seconds
cleared every threshold at 100% duty over four hours.

**A band plan scored as suspicious behaviour.** Twin's "alone on this channel"
is true of whoever was picked as suspect when every radio has its own channel,
which is the ordinary 5 and 6 GHz layout.

**A device was expired while it was still transmitting**, and **seven
vocabularies were cut in the field they are drawn in** - including all eleven
CWE references, where a reference cut in half names a weakness nobody can look
up. Where a slot had slack it was widened rather than the words shortened.

**Two notes shared a bit** in Vigil, latent only because the engine never set
one of them yet.

AND THE SUITE ITSELF HAD A FALSE GREEN. `make` compares modification times with
one-second granularity, and the whole host suite is a single cc invocation, so
an edit landing in the same second as the previous build ran the OLD binary and
printed "0 failures" about code that was not on disk. That happened three times
in one session, twice right after restoring a file to check a test really
catches its bug. The binary now always relinks.

Every fix was verified by reverting it and watching the tests name the failure.
Three of the new assertions were wrong on the first attempt and passed against
broken code; each was caught the same way.

15,227 host checks, 515,084,483 parser post-conditions and 50,704,513 verdict
invariants, all clean under ASan and UBSan. All 21 lenses photographed off the
panel, a nine-minute soak with zero heap drift and zero fence trips, and all
nine armed watches visited across eight tower rotations.

## v3.6.0 - the verdicts get fuzzed, and seven bugs fall out

Ten commits since v3.5.1. v3.5.0 and v3.5.1 came out of an adversarial audit
reading the code. This release comes from asking a different question: not "is
this line wrong" but "what must be true of every input, and is it?"

Two new harnesses answer it. The parser fuzzer from v3.5.1 proves the engines
survive hostile bytes; a second one drives the SCORING engines with random
event streams and checks the invariants after every step, with time
deliberately misbehaving - out of order, repeated, jumping by an hour - because
the Wi-Fi callback, the NimBLE host task and the dwell ring are three producers
with their own clocks reaching one consumer. 515,084,483 parser post-conditions
and 50,665,338 verdict invariants, all under ASan and UBSan.

**Five bytes in front of a tracker made it invisible.** The worst of them, in
the lens whose whole job is to find a tracker somebody planted on a person.
`pv_classify()` returned the first AD structure it recognised, and an
advertisement holds several that whoever is in radio range chooses. So a
five-byte Eddystone frame in front of a real tag classified the frame as a
proximity beacon - and Vigil rightly refuses to table a beacon. The tracker was
never entered at all: score 0, band CLEAR, zero tags, for a tag heard across
three places by someone who had moved. This file had already paid for this bug
once with an UNRECOGNISED prefix; it came straight back through a recognised
one, and every decoy fixture in the tests used the unrecognised kind. The walk
now sees every structure and keeps the most alarming kind it found. A
beacon-only advertisement is still a beacon, and still refused.

**And the separated verdict came from the wrong byte.** In a Find My element
the status sits at `p[4]`. An element too short to hold one was read at
`p[plen - 1]` instead - the length byte - so the six bytes `05 FF 4C 00 12 04`
classified as SEPARATED. That is remembered permanently and scores +6, which
means six bytes anybody can transmit permanently escalated a device.

**A device was expired while it was still transmitting.** Every ingest path
stamps `last_us` so `rd_expire()` means something; `rd_observe_traffic` did
not, and `admit()` only stamps `first_us`. So a device known only from its
traffic was dropped on the next sweep, and one heard earlier aged out
mid-stream. The device transmitting most was the likeliest to vanish - which
inverts the point of watching traffic, since the upload-duty measure exists to
find a camera that streams continuously.

**The 802.11 random-address bit means nothing to Bluetooth.** `admit()` guesses
whether an address is the manufacturer's or the privacy layer's from the
802.11 locally-administered bit. Bluetooth marks privacy with the top two bits
of the most significant octet, and the bit being read is one of the 46 random
ones below them - so half of every privacy address on the air read as burned-in
hardware and had a manufacturer looked up in three random bytes. A phone hiding
itself could be published as a Hikvision camera while the row beside it
correctly declined to call it trackable.

**Twin's verdict depended on the order the scan filled its table.** Three
decisions pick one member out of a group, and all three were strict
comparisons, so a tie fell to whichever access point sat earlier in an array
filled in whatever order the scan found things. One unchanged room could score
78 on one sweep and 88 on the next, and across a band boundary that changes the
headline word. Ties break on the lowest address now.

**Aegis would publish certainty if a contributing engine regressed.** It takes
each detector's score and ceiling on trust, and the overall ceiling is a
MINIMUM - so an impossibly high contributor never lowered it and went straight
to the glass as 100. Clamped at the door, and the aggregate ceiling is bounded
by `PA_CEILING_MAX`, which is 99 and not 100 on purpose.

**An unmeasured window was read as a ten-second one.** `window_ms` of 0 means
the caller never timed the sweep; it was substituted with ten seconds and used
as the denominator of a churn rate. The same twenty-four networks score 58 with
an unmeasured window and 51 with a measured 24-second one - so failing to time
the sweep made the detector MORE confident.

**And the second advice row was budgeted at the first row's width.** On a round
panel the lower row sits on a shorter chord: 27 characters against 20. Any
second line between the two was budgeted as if it fitted and then silently
ellipsized by the label underneath. The splitter also filled line one to the
brim, stranding single words - "access point - tap for the" over "list". Each
row now carries its own cap and the break is balanced between them.

**And ten of fifty-six vendor prefixes named the wrong company.** Nobody had
checked `k_ouis` against the IEEE registry. Hikvision and Dahua were each
other, so each vendor's cameras were reported as the other's. 00:05:5D is
D-Link not Netgear, 00:0F:7C is ACTi not Axis, CC:F7:35 is Amazon not Roku,
30:05:5C is Brother not HP. C8:3F:26 belongs to Microsoft and was labelled
Fitbit; D8:8C:79 belongs to Google and was labelled Garmin, and both carried
`RD_WEARABLE`, so the device class was derived from a vendor that was not
there. 00:62:6E is in no registry at all, and DA:A1:19 cannot be in one - DA
has the locally-administered bit set, so the table was naming a RANDOMISED
address as a Google media device.

`tools/check_ouis.py` keeps it honest, and is worth running before trusting a
new row: 57 entries, 57 confirmed. The idea came from SquachWatch, which
published the same audit of its own table and found a prefix labelled
"Vigilant" for eleven releases that is registered to Sonos. Checked against
the registry, not against their table.

Every fix was verified by reverting it and watching the tests name the failure.
Two of the new harness's own invariants were wrong and were caught the same way
- by checking the engine rather than believing the test.

## v3.5.1 - the last three the audit found

Four commits since v3.5.0. The adversarial audit that drove v3.5.0 confirmed
twenty-three findings; v3.5.0 closed the sharp ones and left a tail. This
closes the rest of what was worth closing.

**Rival latched a BLE-spam alarm and nothing could clear it.** The
advertisement-rate ring counts distinct advertisers per second across eight
slots, and it only cleared the slot it was moving INTO - and it only moved when
an advertisement arrived in a new second. So the instant BLE went quiet, the
remaining slots kept whatever burst had filled them and the peak was read
straight back out of them for ever. One burst, one permanent alarm. The pairing
counter two fields away already stamped each slot with the second it belonged
to; this one did not, and now does.

**Sentinel published an access point before it had filled it.** The table
handed back `&s_aps[s_n_aps++]` for the caller to populate. `on_event` runs on
the analytics core and takes no lock; `sentinel adopt` and the tick read the
table from other tasks and do take one - so the lock protected the readers from
each other and nothing at all from the writer. In the window between the
increment and the fill, a reader saw a record with a BSSID and nothing else: no
name, channel zero, no RSN.

That is worse here than it sounds, because what the reader is usually doing is
adopting a **baseline** - the thing every later sweep is compared against. A
half-written access point in the baseline is a permanent, quiet false "changed"
for the rest of the session. The count is the publication point, so it moves
last now, behind a release fence.

**`rotate` drove the panel from the console's task.** Its only caller is the
`rotate` command, and it re-oriented the panel while the LVGL task was free to
be flushing a frame out of the same bus - the same class of fault as the
console re-initialising the Wi-Fi driver on its own task, fixed the same way.
It takes the display lock now, for the rotation only; the NVS write that
remembers the choice stays outside it, because holding a display lock across a
flash write is how a frame gets dropped.

**And the release page says what changed.** The release job waits for the
maintainer to write notes and drops a one-line placeholder if they do not
appear - which is what the entire v3.0.0 through v3.5.0 range shipped with. The
notes are composed from this file now, every run, with how to flash it and what
CI proved about the exact image attached. Hand-written notes still win; this
only decides what a release says when nobody writes one.

8901 host checks, 0 failures - and 0 under UBSan and ASan. Fence, lens and
source-wiring audits intact. All twenty-one faces photographed off the glass.

## v3.5.0 - photographing the glass

Twenty-nine commits since v3.4.0. Where v3.4.0 audited the engines against the
published research, this release **audits the device against itself** - and the
tool that made it possible was teaching Pharos to send back a picture of its
own screen.

`screen dump` already existed. It was lying. It emitted bare base64, so any log
line that landed mid-transfer was spliced into the payload by the decoder and
every pixel after it was invented; it also held the LVGL lock for the whole
six-second transfer, starving the UI task, whose lock-failure log then landed
inside the payload it was corrupting. Every line is marked now, the stream is
checksummed, the lock is released before the wire work, and the host **refuses
to write a file it cannot verify**. `tools/screen/sweep.py` photographs all
twenty-one faces into a contact sheet and bounds-checks each real capture
against the safe radius - the same check `tools/render` does on the simulation,
but on what the panel actually drew.

Nearly every user-visible fix below was found by looking at the result.

**The second advice line was never built.** `s_l_action2` was declared, cleared
on the idle path, written to on the live path - and `mk_label` was never called
for it. Both setters begin `if (!o) return;`, so every write was a silent
no-op, and the device had never once shown the half of the advice that says
what to DO. That is the exact failure the two-line layout was introduced to
fix.

**The ceiling tick pointed 135 degrees wrong.** The arc carries the gauge's
start angle as its LVGL rotation, so angles handed to it afterwards are already
relative - and the tick added the start a second time. Because the arc opens at
the bottom, mid-range ceilings landed in that opening and printed across the
advice. Measured on the glass: a ceiling of 56 drew at 62 degrees when it
belonged at 286.

**The advice did not fit, and most of it was discarded before the UI saw it.**
The display contract carried 96 characters against a median engine string of 93
and a longest of 525 - it truncated 48 of the 101 strings in the tree. The
contract is 256 now, and the whole text has a page of its own across the wide
middle of the circle. The bottom strip has three stops: the verdict, then what
to do, then the numbers.

**The home face drew names through their own dots.** The layout placed dots at
radius 168 and the renderer drew them at 178, so every clearance the host tests
proved was about a ring that is not on the glass. The scorer also never checked
the dot at all - a label shares its dot's angle, so at the sides of the ring it
needs half its own width in radial clearance - and it asked whether the WIDEST
possible name would fit, for every name.

### What the air could say that it should not have

**A crafted deauthentication frame could name any router.** The WPS, RSN and
vendor-element parsing was gated on a test that answers "is this body long
enough to hold its fixed parameters" - which, for every subtype that has no
fixed parameters, is unconditionally true. So it ran on deauth frames, whose
two-byte reason code became the first tag/len pair. One frame from anyone in
range made the roster assert a make, model and an exposed WPS PIN against any
BSSID the sender chose, and suppressed that AP's genuine model for the rest of
the capture.

**Two radios were pushing to a ring that takes one producer.** Rival, Roster
and Vigil each handed the same ring to the Wi-Fi start and the BLE start, so
two tasks on two cores pushed to a ring that is single-producer by
implementation. The payload is a union, so a torn write could pair a BLE event
type with a length byte taken from an attacker's 802.11 frame, against a
31-byte buffer. Each has its own ring now, and the radio layer refuses a shared
one rather than documenting that it must not be.

**An unauthenticated timestamp overflowed the clock fit.** A beacon's TSF is
sixty-four bits and nobody signs it; the skew engine stored it, subtracted two
of them and multiplied by a million, all signed. Anyone in range could
manufacture a "the crystal behind this name changed" finding. The suite now
runs clean under `-fsanitize=undefined,address`, which is how it was pinned
down - and how two more were found.

**Somebody else's text reached the console raw.** SSIDs and BLE names were
drawn and printed exactly as received. A byte the font lacks renders as an
empty box, and an ESC byte starts an ANSI sequence on the operator's terminal -
a receive-only device as the delivery mechanism.

### Telling the truth about what it heard

**A four-byte decoy hid a tracker from Vigil.** The classifier abandoned the
whole advertisement on any Apple manufacturer element that was not Find My,
and anything classified unknown is dropped - so a scrap of Apple-shaped data in
front of the real element made a Flipper, or a SmartTag's own service UUID,
invisible. The same classifier called every Samsung manufacturer advertiser a
SmartTag: company 0x0075 is Samsung, carried by every Galaxy phone, every pair
of Buds and every Watch, all of which were entering a stalking lens as
trackers.

**Roster threw away every advertisement it was handed.** It passed null for the
name and zero for the appearance, so the name-leak exposure was unreachable and
every BLE-only device fell through to "wearable" - printers and speakers
included.

**Every BLE address was stored backwards.** NimBLE hands them over
least-significant byte first. The OUI table read the device half, the
random-address class was read off a device byte, and the last three bytes shown
to tell one device from another were its vendor bytes. Confirmed against live
air before changing anything: six of seven Apple advertisers in the room
carried the resolvable-private-address signature in the last byte, none in the
first.

**The battery cried wolf.** The AXP2101's counter restarts after a reset and
re-learns, so a charging pack read 43%, then 0%, then climbed - and the device
drew that in alarm red. A reading the pack voltage contradicts is marked
approximate now, and nothing raises an alarm on a number flagged that way.

**Ward discarded fifteen of the sixteen networks it had learned.** Its eviction
set the list length to the faintest slot's index rather than replacing it, so
everything above that slot fell outside the list, and "adopt nearest" then
guarded the nearest of whatever survived.

**`squall camp` had never done anything.** The command had advertised it since
it was written - it parsed, reported success, and surveyed anyway.

### Underneath

The console was re-initialising the Wi-Fi driver on the REPL task, racing the
UI task's own lens switch, in violation of the rule its own header states. The
LVGL widget tree was sitting in the only memory the display flush and the Wi-Fi
driver can do DMA out of. And CI had been red since v3.4.0 without anybody
seeing a build fail: the build job is gated behind the audit job, and the audit
had been failing on a missing no-panel stub, so the firmware build step had not
actually run for weeks.

8898 host checks, 0 failures - and 0 under UBSan and ASan. Fence and lens ELF
audits intact. All twenty-one faces photographed off the glass, with nothing
crossing the safe radius.

## v3.4.0 - the sensors, one at a time, against the field

Eight commits since v3.3.0. Where v3.3.0 added new engines, this release
**audits the ones already shipping** - each lens read against the working
implementations and published research for the same attack, then fixed where
ours came off worse.

The pattern that kept recurring: a detector was making an argument it was not
entitled to make, or was blind to a whole variant of the attack it was named
after.

**Probe - a link across a long gap is a coincidence.** The de-randomisation
test matched an IE fingerprint plus a sequence counter within 64, with no bound
on WHEN. A 12-bit counter has 4096 values, so an unrelated device lands in that
window 1.6% of the time by chance - a steady trickle of false links across a
long session. And a device that last probed ten minutes ago has counted on by
thousands of steps, so a near-match then is coincidence rather than
continuation. A false link asserts that two people are one person.

**Mirage - a hand-built beacon is underdressed.** Volume, ephemerality and
synthetic addressing all need TIME, and ephemerality is an absence claim
besides. A real access point's beacon carries a dozen elements or more; a
flooding tool writes the three that make a phone list the name. That shows in a
single frame.

**Census - transition mode graded an A while its handshake stayed catchable.**
WPA3-Personal transition mode advertises SAE *and* PSK, so it read as WPA3 and
graded 90/A-. A client can still be pushed down the PSK path and its handshake
captured - which is the attack pharos_harvest grades from the other end. Capped
at B, the same argument the MFP ceiling already makes.

**Sentinel - evidence about an impersonator may only ever add.** A returning
BSSID whose vendor prefix had changed was scored as *less* suspicious, on the
grounds that a different manufacturer is unlikely. But the OUI is three bytes an
attacker chooses, so cloning the vendor made the alarm quieter. Forgeable
evidence may raise suspicion and may never lower it.

**Twin - a beacon built unlike its siblings.** A roaming group is one
deployment configured once, so its beacons are structurally identical. A member
whose frame is built differently is not the same hardware - positive evidence
about a frame that arrived, where posture and vendor are heuristics an attacker
controls.

**Locate - the needle kept pointing at a memory.** If the target stopped
transmitting, the averages held their last values and the trend reported them
forever. `last_us` was recorded and never read. This is the lens you follow
WITH YOUR FEET: a frozen HOTTER is worse than no reading.

**Vigil - a full tag table was a first-come lottery.** When the table filled it
set `full` and returned, so the first thirty-two addresses kept their slots for
the session - and a tag that started following you after that could never be
recorded. Eviction is now ranked by evidence, and silence is only the
tie-break: BLE-Doubt measured paired AirTags going quiet for up to an hour,
and that persisted after separation from the owner.

**Harvest - one radio shopping is not a crowd of clients.** The modern PMKID
attack is clientless, so it produced no forced cycles and was invisible to the
breadth family. touch_and_go counts pairs and cannot tell one radio touching
six networks from six phones touching one each.

8103 host checks, 0 failures. Every fix carries the negative it must refuse to
fire on.

## v3.3.0 - the address is forged, the radio is not

Fourteen commits since v3.2.0. The thread running through the new engines is
one idea: **an attacker writes the fields, but they do not write the physics.**
Every field in a frame can be set to whatever the sender likes. An oscillator's
drift rate, a transmitter's signal level and a corrupted checksum cannot be.

### New engines

- **Attribution** (`pharos_attrib`) - a deauthentication frame's source address
  is forged by definition, so it is ignored. The RSSI is not: the radio that
  sent it was at some real distance, radiating real power. Forged frames are
  matched against every device in the room by signal level, which can name the
  radio behind a spoofed address.
- **Clock skew** (`pharos_skew`) - every access point counts microseconds on
  its own crystal, and no two crystals run at the same rate. If a BSSID's rate
  CHANGES, the radio behind that name changed. Uses the minimum offset per
  bucket, not the mean, because reception delay is a one-sided tax and
  averaging it measures how busy the CPU was rather than the oscillator.
  States plainly what it cannot do: a determined attacker can synchronise TSF,
  so a match is never reported as innocence.

### Detection improvements, each measured against the field

- **Karma** gains IMPOSTOR. PiKarma, the best-known detector of this attack,
  flags any radio answering for more than one SSID - which accuses every
  corporate AP carrying guest, staff and IoT. Pharos already scored those
  zero. But its three families all rested on an ABSENCE, the weakest claim a
  hopping receiver can make. Answering for a name a DIFFERENT radio actually
  beacons is a contradiction between two things heard, so it raises its own
  ceiling to 88 past the hopping bound.
- **Vigil** gains Google's Find My Device network - Pebblebee, Moto Tag, Eufy,
  Chipolo Point - roughly half the trackers a person meets, previously
  invisible. FMDN shares service UUID 0xFEAA with ordinary Eddystone beacons,
  so shop and museum beacons are told apart by frame type and explicitly
  BARRED from the tag table. Everything in that table is a candidate for
  "travelling with you", and accusing a supermarket shelf is the worst
  sentence this lens has available.
- **Squall** gains BROKEN. Its other families infer denial from what is
  missing; a failed checksum is direct evidence of interference. A congested
  channel is loud and its frames decode, a jammed one is loud and its frames
  shatter.
- **Harvest** now needs TWO unanswered PMKIDs, and only from clients it has
  actually heard transmit. One is routine fast roaming, and message 2 comes
  from the client - which a one-antenna receiver often cannot hear at all.
  This was reported from hardware as SUSPECTED 46/96 on an idle network.
  "not offered" is now a stated result rather than an ambiguous zero.

### Fixes found on the glass

- **Camping revoked what the lens asked to hear.** The camp plan carried
  want_mgmt alone, so `squall camp` stopped delivering the data frames its
  retry family is computed from. 0% retries camped, 3% once fixed.
- **The START button could not start anything** - drawn at +102..+158, while
  the zone that launches a lens stopped at +95. The two never overlapped.
- **Press-and-hold did not exist.** Only LV_EVENT_CLICKED was registered, so
  there was no way off a page with a finger - and the guide taught the gesture
  anyway.
- **Every sensor's detail rows lost their first characters**, because labels
  were centre-aligned by bounding box and grew symmetrically off the glass.
- Whisper's verdict flickered ~450 times in 30 seconds; a confirm counter plus
  a band kerb brings it to 4.
- Settings looked like every other list. Controls now carry a stripe, a
  chevron and an accent value; readings keep their tone.
- The first-run guide is reachable again from Settings.

### Honesty notes

Clock skew and Squall's BROKEN family are wired and host-tested but **not
demonstrated on hardware**: neither an evil twin nor a jammer was available to
make them fire. They are defensible, not proven.


## v3.2.0 — 2026-08-25

### The gauge has a channel now

A score of 12 used to draw a lone green stub at the bottom-left of the face,
floating in black, and it read as a rendering fault rather than as a small
number. The track behind it was 6 px of near-black under a 14 px bright arc —
so there was nothing for the reading to be a *fraction of*.

The track is the same weight as the score now, and lifted out of the shadows.
`QUIET 12 / 96` finally looks like twelve out of ninety-six.

### Nothing sits on top of the gauge any more

`PR_SAFE_R` is where the *glass* stops. On a face with a score arc, the arc
stops sooner — and everything was being fitted against the glass. The four
evidence chips were laid out to ±190 px while the arc crosses their row at
±178, so the outer two were drawn on top of it.

There is a second working radius now, **`PS_INNER_R`**, derived from the ring's
own geometry rather than typed in again, and every horizontal budget on a gauge
page measures against it.

### The words that mattered were the ones getting cut

Fitting to the gauge made the `why` line narrower, which exposed something
worse: its vocabulary never fitted in the first place. `pw_forgery_name()` was
returning 25–31 characters into a 24-character band, and the cut landed on
exactly the word carrying the meaning —

> `sequence counter went backwards` → **`sequence counter went.`**

Truncation is the right *behaviour* for an unbounded string and the wrong
*outcome* for a fixed vocabulary somebody chose. So the vocabulary was
shortened — `counter went backwards`, `signal level is wrong`,
`unprotected on MFP net`, `source never beaconed` — and a host test now walks
the whole table.

### Polish

- **A smoother aura.** Seven layers instead of five; five still stepped
  visibly across a 300 px disc.
- **The ribbon flows.** Older seconds are dimmer, so the sixteen-second
  timeline has a direction and the bright end is *now*.
- **Lit chips get a hairline edge** as well as a fill — fill alone is
  ambiguous against a coloured aura.
- **The boot screen earns its second and a half:** the ring sweeps closed once,
  green for a clean fence, red if it could not be proven.
- **Each tool gets its own rim** on the browse card, so twenty-one tools have
  an identity you register before reading the name.
- **The receive-only pip breathes.** *"Is it frozen?"* was a real question
  asked of the old face, because a quiet room and a crashed device look
  identical. Ten pixels, four seconds, and it never touches the reading.

7883 checks. Fence, lens, display and sources audits pass. `missed=1` across
500 paints on hardware — a single miss during the splash sweep, not a cost.

## v3.1.1 — 2026-08-25

### A row's value could still become two lines

Reported from a photograph of the PROBE page: the grade `unclassified`
rendered as `unclassifi` with a lone `e` floating outside its card.

Two faults compounding, and both are fixed.

**The label wrapped.** `LV_LABEL_LONG_DOT` is documented as "break the text and
write dots in the last line" — and *break* means **wrap**. With the height left
to grow, an over-long value simply became two lines and dotted the second. Both
row columns are pinned to a single line height now, which leaves `LONG_DOT` no
room to wrap into, so it truncates horizontally as intended. It also restores
the rule that a cell's height can never change, and therefore can never move
the invalidated region.

**Three strings never fitted in the first place.** `struct pharos_lens_row`
carries `right[12]` — eleven printable characters — and `pp_place_name()` was
returning `shop or cafe` (12), `carrier hotspot` (15) and `unclassified` (12),
so `snprintf` silently cut them on the way *into* the row before the UI ever
saw them. They are now `shop/cafe`, `carrier` and `unknown`, and a host test
walks the **whole table** against the contract — because the next place name
somebody adds will be long too, and nothing else would have noticed.

### Which column loses, when one has to

The narrowest card is the bottom one, where the chord has shrunk toward the
rim, and it has about 310 px for both columns. The **value** takes 112 of it
and is never cut: it is the judgement, and a grade that reads `A` when it meant
`A+` is a wrong answer, not a cosmetic loss. The **label** is the column that
degrades — 19 characters, which covers every row the firmware currently
produces, with an honest ellipsis beyond that.

That trade is now an assertion rather than an accident.

7875 checks.

## v3.1.0 — 2026-08-25

### The guide: the device teaches itself

Twenty-one tools, four verdict colours, and a touch surface with no visible
buttons. The controls were explained in the console banner — which is no help
at all to somebody holding the device and looking at the *glass*.

So the glass explains itself now. Nine steps on first boot, remembered in NVS,
replayable forever with the new **`guide`** command, and left in a single press
by anybody who already knows the device.

Each step **shows the gesture rather than describing it**: the outline of a
zone appears and a fingertip pulses inside it, travelling between the two side
zones for the step that has two. You copy what you just watched instead of
skimming a sentence about it.

The order is deliberate — controls first, because you cannot explore without
them; then the colour key, because it is the key to every other screen; then
the two pieces of vocabulary that are genuinely unusual: the ring of dots and
the evidence chips.

### Every detail row was losing its first word

Reported from a photograph of the Rival page, and it affected **every lens**:

| shown on hardware | should have read |
|---|---|
| `p models / advs` | `popup models / advs` |
| `resses used` | `addresses used` |
| `ed senders` | `faked senders` |

The row labels were children of the *page*, positioned with
`lv_obj_align(LV_ALIGN_CENTER, -w/2 + 18, dy)`. That aligns a label's bounding
**box centre** at that x — and an auto-sized label grows symmetrically about
it, so half of any long string extended further left, off its card and off the
glass. `LV_TEXT_ALIGN_LEFT` does not help: it aligns lines *within* the box and
says nothing about where the box sits.

Rows are children of their **card** now, with explicit widths, so text is
clipped by the card and cannot reach the panel edge however long it gets.
`LONG_DOT` ellipsises the few labels that genuinely do not fit — a legible
failure instead of a silent amputation.

The column budget is taken from the **narrowest** card, the bottom one, where
the chord has shrunk toward the rim. A budget measured on the middle rows
leaves the last row two characters short; a host test asserts this and found
exactly that.

### Layout is still arithmetic

The first draft of the guide put its body text at +132/+162 and its hint at
+198 — fine offsets on a rectangle, hopeless on a circle, where the chord at
+198 holds about thirteen characters. `tools/render` caught **ten escaped
primitives** before any of it reached the device. The guide's bands are named
tokens now, with host tests behind them.

7851 checks. Display, sources, fence and lens audits pass.

## v3.0.0 — 2026-08-25

### LUMEN: the face, rewritten from scratch

The old face was an aircraft-instrument pastiche — a 24-tick bezel, hairline
arcs, text down to 12 px. It photographed well and read badly in a hand, which
is the only place it is ever used. It is gone.

**Nothing on the glass is under 14 px now.** At 466 px across a 1.75 inch
circle this panel is 266 ppi, so the old 12 px body text was about 1.1 mm of
cap height — legible in a screenshot, mush at arm's length. Half the supporting
text was set in it. Montserrat 28/32/36 were added to the build because the old
scale jumped 26 → 48 with nothing usable in between, which forced every verdict
*word* down to 26 while numbers sat at 48.

**Every screen now reads in one order:** colour → word → number → evidence →
action. A soft aura behind the centre carries the verdict before you have read
a single glyph, so a glance from across a room gets the answer and can stop.
The number is now set *smaller* than the word it explains — the old face had
that exactly backwards, which is why it read as a number generator rather than
as a judgement.

**The evidence chips are named.** `RATE` `SHAPE` `FORGE` `AFTER`, not four
anonymous dots. "Why does it think so" is answerable from the glass instead of
from the manual.

### The home ring lost its labels, and that is the fix

Fourteen names never fitted a 466 px circle at any radius; twenty-one lenses
made it worse. Names were being drawn through the headline, behind a rule about
which ones were "worth naming". The names were never the point: you answer *is
anything wrong* by counting the dots that are not green. Which watch it is
matters only once you have decided to look, and then it is one name in the
middle — always legible, because there is only ever one of it.

Removing the labels removed the clipping bug, the capacity rule and the
staggered-radius machinery in one go. The dots now sit along the gauge's own
270°, leaving the bottom notch for the clock.

### Measured on the device

| | before | after |
|---|---|---|
| frames | `painted=257 missed=20` (~7% dropped) | `painted=983 missed=0` |
| internal DMA RAM free | 25 KB | **59 KB** |
| `esp_lv_adapter_lock` failures | repeated, every boot | none |

Twenty-four bezel ticks that meant nothing, and sixteen curved `lv_line` bars
whose bounding boxes each spanned most of the panel, were being redrawn
underneath everything that *did* mean something. LUMEN draws nothing that does
not carry information.

### Two real bugs this exposed

**Locate painted the glass red as you walked toward your target.** Its score is
*closeness*, not threat, but it never set `has_alert`, so the threat palette
was applied to it — "found it" rendered as "danger". Harmless behind a thin
arc; not behind an aura.

**Advice was being cut to its first sentence**, throwing away the half that
says what to *do*: "Broad, spoofed deauth." survived, "Preserve the log." did
not. Advice now runs to two fixed lines.

### The parts that did not change

The four verdict colours are frozen and asserted byte-for-byte in
`test_style.c`. A red on Census means what a red on Watch means; that contract
outranks any visual refresh. The transmit fence, the confidence ceilings and
every detection engine are untouched.

Layout is arithmetic, not opinion: `pharos_style.c` is free of LVGL and
ESP-IDF, so the type scale, the chip row and the card stack are all proved on a
laptop — **514 new checks, 7831 total**. `tools/render` now draws the LUMEN
face from the same tokens and bounds-checks every primitive against the safe
radius; it caught five escapes on the first pass, four of them real engine
advice lines that would have run off the edge of the glass.

Fence and lens audits pass. Verified on hardware.

## v2.3.0 — 2026-08-20

### No screen shows invented data any more

Two lenses wore a SIMULATION banner. The banner was honest — they played
synthesised attacks through the real engines — but a device with two screens
showing made-up numbers is a device somebody learns to distrust, and it was
reported exactly that way.

**Footprint now measures the room.** It holds a receiver, grades what is
actually in the air, and reports what a defender would have seen: the grade,
the family that gives it away, and whether a defender who merely *hops* would
notice at all. Run your own tooling and point this at it. Both postures come
from the *same* captured frames — that is what makes the comparison mean
something rather than being two separate guesses.

Quiet air is now reported as quiet air. The old version played a scenario
whenever it had nothing, which is how a lens ends up showing test data forever.
The drill is still there for anyone who wants it — asked for explicitly, and
labelled.

**Range became Ward**, which guards one network instead of replaying invented
ones.

### Ward: watch the network you are responsible for

Every other radio lens grades the whole room, which is right for a sweep and
wrong for the commonest defensive job there is. Watch will happily report a
deauthentication flood — against the café downstairs. Nothing could be told
*"this one is mine."*

Ward camps on your network's channel and feeds the engine **only frames
belonging to it**. Measured on hardware guarding a real network: 43 of its
frames graded, 196 from everything else ignored, and a confidence ceiling of
**96** — against about 59 for a hopping receiver. Camping on one network buys
real certainty, and that is the whole point.

Two things it refuses to say:

- **No target is not a clean bill of health.** Until you choose a network it
  grades nothing rather than quietly watching everything and letting you
  believe the reading is about yours.
- **Out of range is not quiet.** If it cannot hear your network it says so.
  Reporting "nothing is happening" about a network the receiver cannot hear
  would be the most dangerous sentence this lens could produce.

### Motion sensing, and what it is for

The board carries a QMI8658 six-axis IMU that the vendor BSP declares absent.
There is one question it answers that nothing else here can, and it is Vigil's.

Vigil asks whether a tracker is travelling *with you*. Seeing a tracker means
nothing — a café at lunchtime has a dozen. With no GPS it inferred movement
from Wi-Fi locale turnover, which is holed both ways: routers reboot and access
points switch off, so the locale turns over while somebody sat still and a
tracker that was merely nearby starts looking like a stalker; and in a car park
or a rural lay-by there is no Wi-Fi to turn over at all, so it went quiet
exactly where a planted tracker matters most.

An accelerometer is wrong in completely different circumstances. The strongest
thing it does is **refuse**: if you did not move, "it followed you" cannot be
concluded whatever the locales did, so the ceiling drops and the verdict stops
short of FOLLOWING. The sightings are still reported — what changes is what may
be drawn from them. On a board with no IMU, movement is unknown, and unknown is
never a veto.

It reports still / walking / moving and counts steps, and deliberately offers
no distance: double-integrating acceleration is a well-known way to produce
confident nonsense.

Two bugs the hardware found, both caught by self-checks rather than luck:

- the full-scale range was ±8 g while the scale factor assumed ±4 g, so gravity
  measured 473 mg instead of 1000. Nothing crashed — the swing thresholds
  simply became twice as hard to reach, and walking would have gone quietly
  undetected. The probe now requires gravity to read as gravity.
- the part came up in whatever state it was left in, so the configuration
  landed on top of it and every axis railed at full scale. A soft reset first,
  and the control registers are read back afterwards — a write that silently
  did not land looks identical to one that did, until the data is nonsense.

Verified: 955 mg at rest, reports still, refuses to judge.

### The ring stopped crying wolf

A photograph showed "something is up" in orange because Spectrum scored 66 —
which is how busy the channel is. A working router was setting off the alarm.
Five sensors whose scores are not threat scales now say so themselves:
Spectrum and Sentinel cannot raise an alarm at all, Squall alarms only on real
denial rather than a congested building, Vigil only when something is
*following* rather than merely present, and Whisper only on a persistent beacon
— there is always something at 19 kHz.

### Layout is arithmetic, not photography

Thirteen labels round the dial were cramped, and the only check had been
looking at it. The geometry is now computed and the spacing pinned at every
count the operator can configure: eight watches clear each other by 38 px, ten
by 21, twelve by 12, thirteen by 10 — which is where two names start reading as
one word. Ten ship armed for that reason; all of them stay one tap away in the
Ring lens.

Also: the 225 px "tap the middle for the full picture" ran straight through
three labels and now lives inside the core, and the middle no longer shows a
bare "SPECTRUM" that read as a stray fourteenth label.

## v2.2.0 — 2026-08-20

### The Survey: what this place is actually like

The question most people pick this device up to ask was the one nothing
answered. Aegis remembers *attacks*; every other lens reported the present
tense and forgot — and with the watches on a rotation, "the present tense" is a
five-second glance every forty seconds. So Census would grade twenty-three
networks, find the ones that would drop their clients under a flood, and lose
all of it the moment the radio moved on.

The Survey is where that goes. It accumulates over the whole session,
deduplicated by address, and says it in words rather than jargon:

    4 networks seen here
    2 drop clients if hit
    1 runs WPA3 or OWE

Tap the middle of the home ring to open it, or type `survey` on the console.

Its rules are host-tested, because this is the screen most able to frighten
somebody for no reason:

- **It counts what it saw**, never an estimate scaled up for coverage.
- **A weak neighbour is not an attack** and is never worded as one — there is a
  test that asserts the word "attack" appears in none of these lines.
- **The good news is reported too.** A device that only ever lists faults
  teaches its operator that everything is always bad.
- **A full table says so** rather than quietly under-counting a busy place.
- **The words match the numbers.** It said "most networks are floodable" when
  one in four was; "most" now means most.

### Thirteen sensors on the ring, and the fast ones stayed fast

Arming every observer uniformly would have made a sixty-five second lap — so
the deauthentication detector would be deaf for a minute at a stretch in order
to re-count the same access points for the fourth time.

Each watch now says how often it needs the radio. An event lasts seconds and is
missed if you are elsewhere; a standing fact changes over minutes. Watch, Karma,
Mirage, Harvest, Twin and Rival run every lap; Census, Probe, Squall, Vigil and
Whisper every other; Sentinel and Spectrum every third. Adding more surveys now
costs the event detectors nothing, and freshness scales with each watch's own
period so a survey arriving exactly on schedule is not called stale for it.

The ring lays itself out for however many watches actually armed, instead of
for a fixed twelve.

### Fixed: the greys were not grey

The panel is RGB565, and the rounding lands differently on each channel. The
Mono theme — whose entire point is having no hue at all — was rendering
`0xD8D8D8` as `#dedbde` (magenta) and `0x161616` as `#101410` (green). A grey
theme was quietly the only themed thing on the screen.

Every palette value now sits on the 565 lattice, so what is written is
bit-for-bit what the panel emits, and a future colour that does not is a test
failure rather than a faint tint nobody can name.

### Fixed: choosing a lens by hand and being ignored

Only the home ring paused the rotation. Every other way of picking a lens — the
browser, or typing `census` on the console — was overruled within a second as
the rotation took the radio back. It looked like the device ignoring you. The
rule now lives at the single point every path goes through.

### Fixed: "all quiet" while not watching

With the rotation paused, no watch reports, so the summary correctly found
nothing to worry about and said "all quiet". True, and the most dangerous
sentence this screen could show: the room is quiet because nobody is listening
to it. It now says NOT WATCHING.

### Fixed: a sentence cut in half

"2 would drop clients if flooded" reached the glass as "2 would drop clients if
f". The test that should have caught it allowed thirty-three characters against
a column that holds twenty-five, and the slack hid a live truncation. Every
line is now written and checked at the longest count that can occur.

### Smoother, without starving the detector

Five repaints a second is what a stepping gauge looks like. Pushing it to
fifteen was measurably the wrong fix — the loop's own period went from 50 ms to
93 ms, starving the analytics tick that does the actual detecting, to make a
gauge look nicer.

The arcs are animated by LVGL instead, interpolating between readings at the
panel's own refresh rate. Smoother than the fast poll was, and cheaper than the
slow one.

### Also

- A visible way back: every page now carries a line saying how to reach the
  home ring, because there was none and "how do I get to the home screen" is not
  a question anybody should have to ask.
- Survey feeds are throttled to once a second; they were walking whole tables
  ten times a second to push facts that were already deduplicated.
- Only an ALARM holds the radio now. "Above background" let the microphone
  watch — which sits at ELEVATED in any room with something at 19 kHz — hold
  its slice every lap and stretch the whole rotation.

## v2.1.0 — 2026-08-20

### The Watchtower: every watch on one screen

Asked for directly: "I want all the sensors on and everything shown on the home
screen, so the person doesn't have to be in a specific sensor to know if the
attack is happening."

The naive reading of that is impossible. There is one 2.4 GHz receiver and one
BLE controller in this device; six detectors cannot listen at once, and a home
screen with six green dots on it would be claiming they do.

So the watches take turns. Eight of them, five seconds each — a forty-second
lap — and the ring keeps what each one last found. That is strictly better than
switching lenses by hand: it never forgets and it never gets bored.

It is also a duty cycle, and the whole design is about not hiding that:

- **A reading has an age.** A live dot is filled, an ageing one is dimmed, an
  expired one is drawn hollow — an outline with nothing in it, which is exactly
  what the device knows about that watch right now.
- **Freshness is counted in rotations, not seconds.** Arming another watch
  genuinely slows every other watch down, so the window widens to match instead
  of quietly turning honest dots into lying ones.
- **Not having looked is not the same as having found nothing.** They are
  separate states, counted separately, and "all quiet" is only ever said when
  every armed watch has actually reported inside its own window.
- **The confidence ceilings already knew.** Every engine scores against how much
  of the channel it actually heard, so a watch on a duty cycle earns a lower
  ceiling by itself. The rotation did not need a new honesty mechanism; it
  needed the existing one left alone.

Touch a dot to open that watch — one press, and the rotation pauses, because
somebody who chose Watch did not ask to be moved off it five seconds later.
Long-press back to the ring and it resumes.

### Fixed: the home screen and the sensor drew on top of each other

Reported as "when I clicked on the sensor the UI of the home screen and the
sensor were merging". Exactly what it was.

Each page function hid the others by name, so every new page had to be added to
every existing function. The home ring was added and three of those lists were
not updated. There is now one list and it is derived — naming the page you want
hides every other page by construction — plus an audit that fails the build if
anything sets page visibility outside that one function.

### Fixed: one noisy watch could starve the entire ring

Found on the first run on hardware. A watch that is hearing something keeps the
radio, which is right — walking away from an attack in progress to keep a rota
tidy would be the worst possible moment to leave. But the hold was unbounded,
and the microphone watch sits at ELEVATED in any ordinary room because there is
always something at 19 kHz. It took the radio and never gave it back: eleven of
twelve watches had never run, and the ring was eleven hollow dots.

A hold may now extend a slice; it may not abolish one.

### Fixed: the home screen shouted ALERT about the neighbours

Census scores how badly configured the networks *around* you are. A neighbour
with WPS switched on scores 71, and the ring read that as an attack. A lens
whose score is not a threat scale now says so, rather than the ring guessing
from the number.

### Fixed: a mistyped watch name silently shortened the ring

`rf.rival` was written `ble.rival`. It did not fail to build and did not crash —
the ring simply carried seven dots instead of eight, which is indistinguishable
from a design decision. Now it is a build failure and a logged error.

### Fixed: the detail rows were too small to press

Reported as "it is very small so sometimes I am not able to click them
correctly". Six rows at a 36 px pitch, on a 466 px circle across 1.75 inches —
266 ppi, so 36 px is 3.4 mm, against a fingertip of about 9 mm. The rows were
legible and untappable.

Four rows at 58 px (5.5 mm), each with a touch target spanning the full width of
the glass, so only the vertical dimension has to be right. Touching a row now
acts on it directly — one press instead of stepping a cursor with the side zones
and then pressing the centre. The focus pill under the finger is what says the
press registered.

Instrumented before changing anything: every press is logged with its
coordinates, and thirty seconds of an untouched device produced zero events. The
touch controller was fine; the targets were too small.

### Fixed: a build without the vendor BSP could not compile

A bulk edit had matched in both halves of `pharos_hud.c`, pasting the whole LVGL
implementation into the no-panel branch — which then defined one function twice
and referenced widgets that do not exist there. Nobody builds that branch, which
is exactly how it survived. Audited now: every HUD entry point must be defined
once per branch.

## v2.0.1 — 2026-08-19

### Fixed: hardware took half a minute to disappear

Reported as "it took some time to remove the Flipper Zero after I closed it".
It did — thirty seconds, because that was the window every device got.

Thirty seconds is the right patience for the quietest thing this engine can
see: a beacon heard once every ten seconds needs it, or it flickers in and out
of the list forever. It was being spent on a Flipper advertising twice a
second, where five seconds of silence is already eight missed advertisements.

**How long silence has to last before it means something is not a constant.**
It is a property of the device. The window now comes from the cadence actually
observed, and the old constant becomes the *ceiling* — for something heard so
rarely that no cadence can be measured. A Flipper heard twice a second is
dropped about five seconds after it stops; a Pwnagotchi beaconing every ten
seconds still gets the full thirty.

And the wait is legible: a device past a third of its window reports how long
since it was last heard and dims while it says it, on both the row and the live
face. The wait reads as a countdown rather than as the screen being wrong.

### Nicer

A short accent rule under the detail-page title — the header stacks three
things (lens name, column headings, list) and without a line between them the
eye reads the headings as the first row.

---

## v2.0.0 — 2026-08-19

Everything below the v2.0.0-watch heading, plus the work that came out of
using it: a screen you can actually operate with a finger, settings you can
change on the device, and three detectors that were quietly missing things.

### Fixed: the detail rows were too small to press

Reported as "sometimes I am not able to click them correctly". Every press is
now logged with its coordinates, and thirty seconds of an idle device produced
zero phantom touches — so it was not the controller, it was the geometry.

The rows were on a 36 px pitch. The panel is 466 px across a 1.75 inch circle
(266 ppi), so that is **3.4 mm**, against a fingertip contact patch of about
9 mm. Legible, and physically unresolvable.

- **Four rows on a 58 px pitch** (5.5 mm), each target spanning the full width
  of the glass so only the vertical dimension has to be got right.
- **The row is the control.** Touching it edits or opens it. Reaching the
  volume was previously four presses — step a cursor with the side zones, then
  press the centre; it is now one, and it lands under the finger rather than
  wherever a counter had reached.
- **The page controls are the two largest targets on the device** — the whole
  band above and below the list, ~117 px each, each marked with a chevron.
- **The zones partition the glass.** The old layout left a 13 px dead lane
  either side of the centre column, and a press that lands in a gap does
  nothing, which reads from the outside as an unreliable touchscreen.
- Focus is a filled pill rather than a brightened hairline — the same shape as
  the target, so the thing you see and the thing you press are one object.

### New: settings you can change, and a face you can choose

The System page listed the alarm, the region and the rotation and let you
change exactly one of them, by cycling blind through four volumes. Everything
else was a console command over USB, which is not a thing anybody does while
holding a round screen in a corridor.

Theme, brightness, alarm, speaker volume and region are now editable in place,
each remembered across boots. Opening a setting lists every value it can take
and marks the one in force, so a cycling control stops being blind.

Five themes, each with a reason to exist rather than another hue: **Beacon**
(cyan), **Abyss** (blue), **Violet**, **Mono** (no hue at all, so a verdict is
the only colour on the glass) and **Nightwatch** (dim enough to read without
lighting your face). A theme changes the *chrome* and never the verdict
colours — green, amber, orange and red are fixed in every theme, because a
palette that could restyle danger is a way to make the device lie quietly. A
host test fails the build if a new accent lands near a warning hue.

### New: rows that open

A grade nobody can interrogate is a claim, not a finding. Touching a network in
Census opens its own evidence — BSSID, channel, signal, authentication, 802.11w
posture, cipher, WPS, whether the name is hidden, beacons heard, and the single
ceiling that stopped the grade going higher stated as **fix first**.

### Fixed: BLE spam the diversity test could not see

The pairing-popup test measured payload **diversity**, which is right for the
tools that cycle popups and blind to the ones that do not. Several pick the one
dialog that is most annoying on the target and repeat it as fast as the radio
allows: one model code, hundreds of advertisements. Diversity counted one, the
raw-rate note only fires above 60/s, and a steady 20/s single-payload flood fell
between them with **no finding at all**.

The signal that catches it is identity, not payload: real accessories keep a BLE
address for minutes, while these tools draw a fresh random one per advertisement
so a phone cannot dismiss them permanently. Eight distinct addresses carrying
pairing payloads in four seconds is not a room with accessories in it.

**Samsung EasySetup** (company `0x0075`) was not parsed at all — the family the
Android-facing tools reach for. **Microsoft** was the opposite problem: company
`0x0006` alone is every Microsoft-adjacent device announcing something
unrelated, so it is narrowed to the Swift Pair beacon ID. Apple's Nearby Info
and offline-finding types stay out deliberately: every iPhone and every AirTag
broadcasts those continuously, and a detector that cries wolf in a foyer is one
nobody reads in a corridor.

### Fixed: a renamed Pineapple was invisible

Detection was a match on the word "pineapple" in the network name, which
survives about as long as it takes somebody to change it — and changing it is
step one of using one. Hak5's registered OUI (`00:13:37`) is checked before the
name. Presence stays capped: a Pineapple on a shelf is a Pineapple on a shelf.

### Fixed: hardware that was switched off stayed on the screen

Reported as "I turned off my Flipper Zero but it still shows one detected". The
list had been made stale-aware; the count above it had not, so the screen read
`hardware identified: 1` over an empty list. A screen that contradicts itself is
worse than either half alone — the operator has to pick which line to believe
and has nothing to pick with. The test asserts the invariant that matters: not
that the count expires, but that the count and the list agree at every instant.

### Fixed: a rate built out of division

Mirage reported "261.5 new names a minute" on a quiet street. Three names
arriving 800 ms apart narrowed the time base to 800 ms, and the duty correction
multiplied by the reciprocal of a barely-measured dwell. Three floors now guard
the denominator, and each sets `PF_NOTE_SHORT` so a held-back reading says so.

### Fixed: a drill could be mistaken for an incident

Range showed `FLOOD LIKELY 77` and Footprint `BLARING 77` while playing
synthesised scenarios through the real engines — the same words the field uses,
in a quiet building. Training lenses now mark every frame as a simulation, and
both faces label whose number each figure is (`to a defender who camps`,
`if real: deauth flood`) instead of presenting bare numbers.

### Fixed: the microphone was never deaf

`esp_codec_dev_read` returns a status, not a byte count. Treating `0` as "no
samples" discarded every successful read, so Whisper reported `MIC SILENT` on a
working microphone.

### Fixed: the no-panel build had not compiled for a long time

`pharos_hud.c`'s stub branch had acquired a verbatim copy of the LVGL
implementation of `pharos_hud_detail` — defined twice, referencing widgets that
do not exist there. Nobody builds that branch, which is how it survived.
`tools/check_sources.sh` now counts the definitions of every HUD entry point.

### Fixed: Census could attribute one network's failings to another

The expansion was keyed on a list index, and that list re-sorts as the air
changes. A page could begin describing one network and finish describing
another with nothing on the glass to say so. It now latches the record on its
first line.

---

## v2.0.0-watch — 2026-08-18

The deauthentication detector rewritten end to end: the engine, its screen, and
the checks that were supposed to be guarding both.

### Fixed: the detector could not alarm in the posture it ships in

v1's arithmetic was sound and its tests passed, and in the field it was useless.
Hopping 13 channels put the confidence ceiling at ~60; the identity family
needed beacons the receiver was rarely on-channel to hear; so at most two
families could fire, two families capped at 74, and 74 was above the ceiling
anyway. `FLOOD LIKELY` was arithmetically unreachable, and nothing on the glass
let the operator change posture.

The fix is not a lower bar. The ceiling was punishing the wrong thing. Hopping
weakens an **extrapolated rate** — you heard 7% of a second and multiplied by
fourteen. It does not weaken a **contradiction**. An unprotected deauth claiming
to come from a network that *requires* protected management frames is forged,
and hearing it during a 200 ms visit makes it no less forged. Such a verdict now
raises its own ceiling to 88 and may alarm while hopping. Nothing reaches 100.

### New: four evidence families instead of three

| Family | Max | What it reads |
|---|---|---|
| `RATE` | 34 | Duty-corrected rate plus the peak second, anchored on Kismet's DEAUTHFLOOD thresholds (5/min, 2/sec burst) |
| `SHAPE` | 22 | Broadcast share, victim spread, and per-victim burst runs — no AP sends sixteen frames to one client in half a second |
| `FORGERY` | 30 | 802.11w contradiction, sequence-**order** violation, signal level against the beacon's own spread, ghost BSSID |
| `AFTERMATH` | 18 | The reassociation stampede that follows a disconnect burst — the one test that still works on the low-volume targeted attacks volume thresholds miss |

The sequence test checks **order, not gap size**, and that is the point: frames
the receiver never heard widen gaps but can never reverse them, so it does not
inherit the false-positive rate the literature reports for gap thresholds. It is
bounded by the access point's own measured counter rate, so a busy AP is never
accused. Both negatives are asserted in the tests.

Reaching the alarm band needs three families, which — with only two of the four
being volume-shaped — necessarily includes forgery or aftermath. **A busy network
is not an attack**, asserted as an invariant rather than as arithmetic.

### New: the operator can finally stand still

The way to raise the ceiling is to stop hopping, and no control on the glass did
it — the centre tap was inert while a lens was running, and camping needed a
console command over USB. Lenses may now claim the centre tap; Watch camps on
the channel carrying the traffic. It also locks on by itself for twenty seconds
when the rate family fires, then releases. The operator's tap always wins.

### Fixed: the screen flickered and broke

Four distinct causes, all in `pharos_hud.c`:

1. Neither the screen nor the touch zones ever had `LV_OBJ_FLAG_SCROLLABLE`
   removed, and `lv_obj_create()` sets it. Content is laid out past the screen's
   bounds, so a drag — or a smeared tap, which on round glass is most of them —
   **scrolled the whole face away with no way back**. That is the "breaks" half.
2. `pharos_hud_live()` hid the summary label and `pharos_hud_advice()`, called
   immediately after it in the same repaint, showed it again. Every frame.
3. `lv_label_set_text()` marks a label dirty whether or not the string differs,
   so eight labels and three arcs were rewritten 5×/second with identical
   content, under a 210 px opaque disc that then had to be recomposited.
4. The advice label wrapped, so its height changed with its text and the
   invalidated region moved around under the arc.

Now: two page containers switched only on an actual view change, every widget
written through a dirty check, no wrapping text on the live face, and scrolling
removed everywhere. **A steady reading invalidates nothing at all.** The
three-call API is one call, because that is what let the calls disagree.

### New: the face answers four questions instead of one

One ring for how bad, a sixteen-second ribbon for what shape over time (a steady
trickle and one violent burst have the same ten-second mean and are not the same
event), four **labelled** pips — `RATE` `SHAPE` `FORGE` `AFTER` — for what the
evidence is, and one unwrapped line for what to do. The ceiling is a tick across
the arc rather than a second band of colour competing with the score.

### Fixed: three faults in the audits themselves

- **The fence's ELF stage has never run.** `check_tx_fence.sh` read the ELF path
  from `$1`, fifty lines after `set -- $BLE_VALS` reassigned the positional
  parameters. `$1` was the string `y`, `[ -f y ]` was false, and the linked-image
  audit skipped silently. That stage is cited in the README and CI runs it on
  every build.
- **And when it ran, it condemned a clean image**, demanding a `__wrap_` trap for
  every transmit primitive when their *absence* is the stronger result: `--wrap`
  only rewrites references, so an uncalled primitive is never linked at all. It
  now looks for the real breach — primitive present, trap absent — with a
  positive control so it cannot pass by proving nothing.
- **`pipefail` + `strings | grep -q` reported present lenses as discarded.**
  `grep -q` exits on first match, the producer dies of SIGPIPE (141), `pipefail`
  promotes it. Timing-dependent: it passed in CI and failed locally on the same
  commit. Both sites now match from a here-string.

None of this could produce a false *pass* — `pipefail` only makes a status more
non-zero, and the fence was intact throughout. But an audit that skips itself,
and one that fails on correct output, are worth less than no audit, because they
are believed.

### Verification

5,602 host checks · 0 render bounds violations · all four audits green against
the linked ELF · ESP-IDF v5.5 build clean with zero warnings · 49% of the app
partition free.

*Never tested against a live deauthentication attack on real hardware.*

## v1.9.0 — 2026-08-14

### Fixed: changing lens rebooted the device

The touch callback called `pharos_lens_activate()` directly. That callback runs
on **LVGL's task**, holding LVGL's lock and using LVGL's stack — and activating
a lens tears down and restarts the Wi-Fi driver, which needs far more stack than
that task has, then re-enters the display lock. Stack overflow, panic, reboot,
every single time.

The callback now records an *intent* and returns; the UI task, which already
owns the lens lifecycle, applies it on the next tick. The rule is written into
`pharos_hud.h` so it does not get rediscovered the same way.

### New: the device explains itself

*"I don't know what this device is doing"* was fair. It showed a number and a
word, and the only way to learn what a lens did was to read the README on a
laptop. There are now two views:

**BROWSE** — one lens at a time: its name, **what it actually does in plain
words**, which team it serves, and where you are in the list (`3 / 16`). Nothing
runs. The device boots into this, because the first thing an operator should see
is what the tool is *for*, not an unexplained reading.

**LIVE** — that lens running: gauge, headline value, band word, detail line.

| gesture | action |
|---|---|
| tap **left** / **right** | step through the lenses |
| tap **centre** | start the one you are reading about |
| **long-press** | stop, and go back to browsing |

Stepping the list stops whatever was running, so the number on screen always
belongs to the lens named above it. Lenses are colour-coded by kind, and widgets
with nothing honest to say in BROWSE are hidden rather than left showing stale
text.

## v1.8.0 — 2026-08-14

**Drivable from the glass.** Touch navigation (`BSP_CAPS_TOUCH` is 1, so the
CST9217 was already registered with LVGL and simply unused), the BOOT button as
a physical fallback (`BSP_CAPS_BUTTONS` is 0 — the two side buttons are RESET
and BOOT/GPIO0), and `rotate <0|90|180|270>`, persisted in NVS, because which
way is up on a *round* device depends on how you hold it.

## v1.7.1 — 2026-08-14

### Fixed: the black screen. The actual, embarrassing cause.

Every display fix from v1.4.0 to v1.7.0 was written into a branch **that was
never compiled**.

`pharos_bsp.c` chooses between the real panel and a simulated board with:

```c
#elif !defined(CONFIG_PHAROS_HAS_VENDOR_BSP)
```

ESP-IDF does **not** force-include `sdkconfig.h`. A translation unit only sees
`CONFIG_*` macros once something has included it — and in this file every ESP
header was included *inside* the branches, i.e. **after** the test had already
been evaluated. So at that moment the macro was undefined, `!defined(...)` was
true, and the **simulated board path was compiled every single time**.

`sdkconfig.defaults` said `=y`. The build honoured it everywhere except the one
file where it mattered. The firmware compiled cleanly, linked cleanly, passed
the fence and lens audits, booted happily, ran all sixteen lenses — and never
once touched the panel. `pharos_hud.c` had the identical bug, which is why the
HUD was never built either.

The device's own diagnostics are what finally caught it:

```
W (534) bsp: vendor BSP disabled - simulated board, screen will stay dark
     ui: active: wifi.spectrum painted=0 missed=348 hud=0
   diag: display : not attempted (vendor BSP off)
```

The fix is one `#include "sdkconfig.h"` at the top of each file.

### And a guard, because this class of bug has now cost days

`tools/check_display.sh` runs in CI and on every release build. It asserts two
things: that `sdkconfig.h` is included **before** any preprocessor test of a
`CONFIG_` macro, and that the linked ELF contains the real bring-up while
**not** containing the simulated path's fingerprint. A release that would boot
to a black screen now fails the build instead of shipping.

This is the same disease as the lens-linkage bug guarded by `check_lenses.sh`:
code that compiles, links, tests green, and is silently absent from the running
firmware. It gets the same cure — an audit against the actual artefact.

## v1.7.0 — 2026-08-14

**The display fixed at its actual source, a real CLI, and the Bluetooth radio
finally doing something.**

### Fixed: the screen, properly this time

v1.5.0 fixed a genuine bug (the LVGL lock's `esp_err_t` read as a `bool`) but
the panel stayed black, so the diagnosis was incomplete. Reading Waveshare's
BSP source gives the real answer. `bsp_display_start_with_config()` runs five
steps in order:

1. `esp_lv_adapter_init()`
2. `bsp_display_lcd_init()` — **registers the LVGL display**
3. `bsp_display_indev_init()` — touch (CST9217, over I2C)
4. `bsp_display_brightness_init()` — backlight on
5. `esp_lv_adapter_start()` — starts the LVGL flush task

Step 3 aborts the whole function with `return NULL`. But step 2 has **already**
registered the display with LVGL. So `lv_display_get_default()` cheerfully
answers *"yes, there is a display"* while brightness was never initialised (on
an AMOLED, brightness **is** emission) and the flush task never started — every
`lv_*` call still succeeds, because it only mutates objects in RAM.

Pharos called `bsp_display_start()` and **discarded the return value**, then
asked LVGL whether a display existed. That question cannot distinguish "fully
up" from "aborted after step 2" — which is exactly the failure in front of us.

Now the return value is read. If it is NULL but the panel registered, Pharos
finishes the two skipped steps itself: **a working screen with dead touch beats
a black screen**, and this device is driven from the console anyway.

Diagnosis is no longer guesswork:
- the UI heartbeat reports `painted= missed= hud=`, so even a truncated log tail
  shows whether pixels are reaching the panel;
- **`diag`** reports display result, size, touch, lock, HUD, heap, radio, fence;
- **`screen test`** pushes a pattern to prove the pixel path end to end.

### New: a real CLI

The old console polled `getchar()` in a loop — no editing, no history, and
transport behaviour that differs between UART and USB-Serial-JTAG. It is now
built on ESP-IDF's `esp_console` REPL, with every command from the host-tested
table registered automatically, so tab completion and `help` reflect the real
thing rather than a copy that can drift.

The console is also moved to **USB-Serial-JTAG**. This board has one USB-C
socket wired to the ESP32-S3's native USB, not a UART bridge; with IDF's
default (console on UART0) log output still reached the port via the *secondary*
console — which is why logs were visible — but **stdin did not**, so the CLI was
unreachable over the only cable the board has.

### New lens: **Vigil** — is an item tracker travelling with you?

The Bluetooth radio has been idle since v1.0. This is what it is for.

Seeing a tracker means nothing — a café at lunchtime contains a dozen, all in
other people's bags. What matters is whether one is still with you **after you
have moved**. Pharos has no GPS, so movement is inferred from the world
changing: a **locale** is the set of audible access points, and when that set
turns over substantially, you are somewhere else. A tag present across several
locales is travelling with you.

Address rotation does not defeat this, and the reason is worth stating: Find My
devices rotate every ~15 minutes *while their owner is nearby*, but hold an
address far longer once **separated** from the owner — and a tracker planted on
somebody is by definition separated. The case that matters is the one that
stays addressable. Vigil says plainly that it undercounts rotating tags rather
than pretending otherwise.

What it refuses to do:

- **Never says you are safe**, or that no tracker is present. A receiver that
  hears one radio at a time for a few minutes cannot support that sentence, and
  for this subject a false reassurance is worse than no answer.
- **Never claims intent.** A tag travelling with you may be yours, a friend's,
  or in a parcel you are carrying. "Travelling with you" is a fact; "why" is a
  human's job. The advice checks those explanations first, then points at real
  options — making the tag play a sound, the serial number, the police.
- **Your own devices are excluded**, not fudged: `vigil mine` marks one known.
- Without a second locale the score is **capped below any alarm**, and a single
  move is capped below the top band, because you and a stranger can walk the
  same way once.

The BLE scan is **passive**, and that word is load-bearing: an *active* scan
answers every advertisement with a `SCAN_REQ`, which is a transmission. That
would break the one promise the project is built on, so `passive = 1` is now
audited by `check_tx_fence.sh` as a sixth fence mechanism.

**5,164 host checks, 0 failures.**

## v1.6.0 — 2026-08-14

### New lens: **Squall** — busy, broken, or being denied

The question a defender actually asks in a crisis is not "am I under attack?"
It is *"the Wi-Fi is down — is it broken, is it just busy, or is somebody
jamming us?"* Those three have completely different responses — call the ISP,
add capacity, or start a physical search — and to the user they look identical.

The discriminator, and the reason this is worth an engine rather than a
threshold on a noise meter:

| energy | decodable frames | verdict |
|---|---|---|
| high | **high** | `CONGESTED` — a busy building. Loud, and entirely healthy. |
| high | **low** | `DENIAL` — power that will not resolve into frames. |
| low | low | `QUIET` — nothing here… or a deaf receiver, and it says so. |

**A busy office is never called an attack.** That is the false positive every
naive "high noise = jamming" detector ships with, and a tool that cries wolf at
a crowded building gets switched off. It is the first test in the suite.

"Barren" is anchored to something physical rather than picked: a single access
point beacons roughly ten times a second, so hearing *fewer than ten frames a
second* means the receiver cannot decode even one beaconing AP — which, on a
channel the radio reports as busy, is exactly the condition worth naming.

The honesty rules:

- **DENIAL needs two evidence families.** Energy alone is a microwave oven, a
  video sender, a neighbour's outdoor bridge. When only energy is present the
  score is capped *and the word is downgraded too* — the number and the label
  are never allowed to disagree.
- **Nothing is graded from a single dwell.** A jammer is a sustained condition;
  one bad 300 ms visit is a sample.
- **A single loud channel is capped**, because real denial rarely covers just
  one — that is far more likely to be one piece of equipment.
- **The harshest ceiling curve in Pharos.** Every other engine reasons about
  frames that *arrived* and can extrapolate; this one reasons about frames that
  did not — and "no frames on channel 11" is indistinguishable from "we were
  not listening to channel 11".

This also fixed a real gap: `PHAROS_EV_DWELL` had been **defined but never
produced** since v1.0. The radio now emits one summary per channel visit
(frames, retries, airtime, peak RSSI), which is what Squall reasons about. The
noise-floor field is left at zero and disclosed as unknown rather than invented,
because the driver exposes no true noise register.

`squall` on the console, `squall camp 6` to interrogate one channel.

**5,076 host checks, 0 failures.**

## v1.5.0 — 2026-08-13

**The panel actually paints now — and the device has a memory.**

### Fixed: the screen was still black — the real cause

v1.4.0 powered the panel (backlight at 100 %, LVGL task running) but **never
drew a single pixel**, and this is why. Waveshare's v3.0.0 BSP drives LVGL
through Espressif's `esp_lvgl_adapter`, whose lock is an `esp_err_t`:

```c
esp_err_t bsp_display_lock(uint32_t timeout_ms);   // ESP_OK (== 0) means ACQUIRED
```

Pharos' wrapper returned that value straight as a `bool`. `ESP_OK` is `0`, so a
**successful** lock read as `false` — and every drawing site is guarded by
`if (!lock) return;`. The boot splash that *creates* the HUD, and all 5 Hz
repaints, saw a good lock as a failure and bailed out. The panel was up, the
app was running (`ui: active: wifi.spectrum` in the logs), and nothing was ever
painted. The fix is one line — compare against `ESP_OK` — plus a belt-and-braces
`pharos_hud_create()` on the first painted frame so a single missed lock at boot
can no longer leave the screen blank for the session.

*This was found by reading the vendor BSP source, exactly as reported from the
board: everything ran, the screen stayed dark.*

### New lens: **Aegis** — the one screen that tells the story

Every other lens answers one question and then forgets. Two things are true of
real defensive work and false of every single-purpose detector: an attack is a
*sequence*, not a reading; and **you are not looking** — a handheld shows one
lens at a time and the capture you care about lasts seconds.

So Aegis **latches**. Each stage (RECON → IMPERSONATE → DISRUPT → HARVEST →
DRIFT) keeps its own high-water mark with the time it happened, fed by whichever
lens is active through a new `stage_report` entry in the lens vtable. Walk back
to the device ten minutes later and it still tells you what fired, how high, and
how long ago.

The honesty rules are the design:

- **Correlation may not invent evidence.** With one stage raised there is
  nothing to correlate, so Aegis reports that stage's own score *unchanged* —
  a single finding, however loud, can never become an "incident" by fusion.
- **The ceiling is the minimum** across contributing stages. A conclusion drawn
  from a thin sweep and a good one is only as good as the thin one. A stage's
  peak also keeps the ceiling it was *measured* with, so a later high-quality
  sweep cannot retroactively lend confidence to an old, thin observation.
- **The sequence bonus requires actual ordering in time.** Four alarms in a
  jumble is a noisy room; the same four in the attacker's own order is a
  campaign, and only the latter earns it.
- **A latched peak is always reported with its age**, and the headline says so
  rather than implying the present tense.

`aegis` on the console; `aegis ack` clears the latch once you have read it —
the device never forgets a finding on its own.

### New lens: **Harvest** — somebody is collecting your handshakes

The attack that ends in a cracked Wi-Fi password, and the quiet one: nothing
goes down, nobody complains, and the capture lasts seconds. Two routes, told
apart because the response differs:

- **Forced** — deauthenticate a client and record messages 1 and 2 of the 4-way
  handshake as it reconnects. Those two travel *before* the pairwise key exists,
  so a passive listener can read them. The tell is the ordering and the
  tightness, repeated.
- **PMKID (clientless)** — solicit a PMKID from the access point itself. No
  victim, no outage, and **no second message**, because the attacker never
  intended to finish connecting. An unanswered solicitation is deliberate;
  ordinary clients complete their handshakes.

This required real EAPOL visibility, so `pharos_dot11_eapol()` is new: a
paranoid, fully host-tested parser (every truncation length is fuzzed) that
identifies the pairwise message number and the PMKID KDE. It refuses protected
frames — those are ciphertext, and parsing them would be reading noise and
calling it evidence. Pharos stores no nonces, no MICs and no key data, and has
no transmitter with which to complete or replay anything.

Honesty, again, is the point: one disconnect followed by one handshake is a
*rebooting access point* and is explicitly not an evidence family; where 802.11w
is in force forged disconnects are rejected, so that evidence is discounted
hard; and one family alone can never reach HARVEST LIKELY.

### New lens: **Sentinel** — what changed since your site baseline

The other lenses answer *"is anything wrong right now."* Sentinel answers the
question that actually starts incidents: *"what changed since I last swept this
building?"* Adopt a baseline while you believe the estate is clean, then every
later sweep is diffed against it — **NEW / MISSING / MOVED / RENAMED / UPGRADE /
DOWNGRADE**. The severity model is deliberately asymmetric and host-tested:

- a **downgrade** (an AP that dropped from WPA3+MFP to open, or lost 802.11w) is
  scored highest — it is either a misconfiguration or an impersonation, and both
  need a human;
- a **new** AP is ordinary churn and scores low, unless it is *also* open or
  wearing an SSID the estate already owns — the shape of an impersonator;
- **missing** scores lowest of all and is discounted further on a thin sweep,
  because a receiver that hears one channel at a time is far more likely to have
  *missed* an AP than to have watched it leave.

Reachable on the dial and over the console: `sentinel` to watch, `sentinel
adopt` to freeze the baseline when the site is clean, `status` to read the diff.
Pure-C engine with **86 new host checks**.

### Also

- Console gains `sentinel`, `harvest` and `aegis` commands plus `adopt_baseline`
  and `acknowledge` ops. The receive-only table-walk invariant still holds: no
  command can emit a frame, because the ops vtable cannot express one.
- **4,999 host checks, 0 failures** (up from 4,727) across 16 engines.
- `tools/check_sources.sh` and `check_lenses.sh` cover every new engine and
  lens, so none can silently fall out of either build.

Two real defects were caught by the new tests while writing them, and both are
worth recording: the EAPOL parser initially read the ethertype, `key_info` and
`key_data_len` with the little-endian reader (802.11 is little-endian, but
everything riding on it is network byte order), and the Harvest engine used a
timestamp of `0` as its "no disconnect seen" sentinel — silently dropping any
disconnect in the first microsecond of a sweep.

## v1.4.0 — 2026-08-13

**The screen works.** This release is driven by real hardware logs from a board,
and fixes the two defects they exposed.

### Fixed: completely black panel

`CONFIG_PHAROS_HAS_VENDOR_BSP` defaulted to **n**, so `pharos_bsp_init()` ran
the *simulated* path and never brought the display up. It is now **on by
default**, and the real path follows Waveshare's own LVGL example exactly:
`bsp_display_start()`, then `bsp_display_lock()` / `bsp_display_unlock()`
around every `lv_*` call, because their BSP runs LVGL on its own task.

Adopted from their `examples/esp-idf/02_lvgl_demo_v9` sdkconfig, because these
are what make octal PSRAM and the CO5300 panel reliable rather than merely
bootable: `SPIRAM_FETCH_INSTRUCTIONS`, `SPIRAM_RODATA`, `SPIRAM_XIP_FROM_PSRAM`,
a 64 KB data cache with **64-byte lines**, a 32 KB instruction cache, QIO flash
and their LVGL settings. LVGL is pinned to the same **9.5.0** the BSP is built
against and marked `public` — letting the solver pick a different 9.x is
another route to a black screen.

And the panel now shows something: a new LVGL HUD (`pharos_hud.c`) with a boot
splash, a gauge arc, the active lens, a headline value, a band word and the
permanent receive-only pip, repainted at 5 Hz from the UI loop.

### Fixed: `failed to post WiFi event=43 ret=259`, several times a second

`ret=259` is `ESP_ERR_INVALID_STATE`. The Wi-Fi driver posts internal events
(start, channel change) to the default event loop **unconditionally**, even for
a receive-only NULL-mode driver — and that loop was never created, so a
channel-hopping lens produced one failed post per hop. Fixed with
`esp_netif_init()` + `esp_event_loop_create_default()` once at boot.

### Fixed: `BSP_*` namespace collision

`board_pins.h` defined `BSP_I2C_SCL`, `BSP_I2S_*` and friends — names the
vendor header owns for this exact board. Enabling the real BSP produced
`error: 'BSP_I2C_SCL' redefined`. Pharos no longer defines any pin at all: the
vendor header is the single source of truth, and `board_pins.h` keeps only the
facts it does not answer, in a `PHAROS_BOARD_*` namespace.

### Fixed: LVGL vs the IDF 6.0 toolchain

GCC 15 rejects LVGL's own `LV_ATTRIBUTE_FAST_MEM` IRAM placement
(`-Werror=attributes`). Downgraded for the LVGL library only — the same guard
Waveshare's example carries — so Pharos code keeps warnings-as-errors.

### New: the command console

A Cardputer-style REPL over serial (`pharos_console`, pure and host-tested):
`watch camp 6`, `census`, `locate <bssid>`, `karma`, `mirage`, `footprint`,
`report`, `fence`, `region`, `help`. Its command table is data, categorised
scan/analyse/evidence/system — **there is no transmit category and no ops entry
that can emit a frame**, and a host test walks the whole table to prove it.

### Branding

The logo, banner, wordmark and boot splash are rebuilt around the same
lighthouse the web flasher uses — proper lamp room, tapering banded tower, wide
base, and receive arches that converge **on** the lamp. Site, repo and device
are now one mark.

### Verification

- **4,727 host checks**, 0 failures
- Bounds, transmit-fence and lens-linkage audits green
- ESP-IDF **v5.5 and v6.0 both build with the real panel driver enabled**

## v1.3.0 — 2026-08-13

A visual-design pass on the whole HUD, plus a new blue-team hunt tool — and the
README architecture and status rewritten to match.

### Locate — walk to a flagged transmitter (new engine + lens)

Once Watch, Karma or Mirage names a suspect, the next question is physical:
where is it? Locate answers the only honest way a single antenna can — a
hotter/colder game. It camps on the target's channel and turns its smoothed
RSSI into a *closeness* and a *trend* (WARMER / COLDER / STEADY / HERE), then
walks the operator in. Receive-only: it finds a transmitter without becoming
one.

Two honesty constraints, both tested: RSSI is **not distance** (multipath and
bodies move it 20 dB without a step), so it reports relative closeness, never
metres; and the trend only flips after several consistent samples, so the
needle is calm rather than chasing jitter. A simulated walk-in must read WARMER
then HERE, a walk-out COLDER, and a noisy hold must stay STEADY.

### A proper UI/UX pass

The Virtual Pharos renderer — still generating every pixel from the real
geometry and engines — grew a real finish:

- **Bloom.** Bright elements (the score, the band, lit family pips, the status
  rim) are blurred and screened back, the lift an OLED panel actually has.
- **Gradient gauges.** The evidence arcs fill with a colour gradient toward the
  band colour, so a verdict reads as lit energy rather than flat paint.
- **Depth & chrome.** Recessed gauge tracks, a glowing status rim that shows
  the device's state from the bezel alone, sharper 4× anti-aliasing.
- **Two new screens.** A **Home** watch-face (clock, posture, a pip per armed
  watch) and the **Locate** finder.
- **A device gallery.** `assets/branding/gallery.png` composites every screen
  into bezelled device frames for the README — built by `tools/render/gallery.py`.

All of it still passes the bounds check — which caught, and made me fix, a
ceiling-label collision and a home-screen caption overlap along the way.

### README

- **Architecture** is now a rendered mermaid diagram of the two-core,
  receive-only flow.
- **Status** is an honest layer-by-layer table: what is proven (engines, UI
  geometry, fence, firmware build) versus what is not (board bring-up M1, on-
  device LVGL M2).

### Flash from your browser (new)

A one-click **web installer** at
[at0m-b0mb.github.io/Pharos-ESP32S3](https://at0m-b0mb.github.io/Pharos-ESP32S3/):
open it in Chrome or Edge, plug the board in over USB-C, click Install. It flashes
over Web Serial with no toolchain and nothing uploaded anywhere. A GitHub Pages
workflow (`.github/workflows/pages.yml`) serves the *same* fence- and
lens-audited binary the release ships — pulled from the release, never committed
to git — so the flasher is always the latest verified image.

### Verification

- **4,396 host checks**, 0 failures
- Bounds, transmit-fence and lens-linkage audits green
- **11 lenses**, all verified present in the linked ELF; firmware binary attached
- Browser flasher live and serving the audited binary same-origin

## v1.2.0 — 2026-08-13

More red-team value, all of it still receive-only. Two new detection engines,
a red-team OPSEC tool, and two more screens rendered from the real code.

### Mirage — beacon-flood / SSID-spam detection (new engine + lens)

Detects the attack the ESP32 world is most known for: a radio inventing
hundreds of fabricated network names to spam every phone's Wi-Fi list.
Evil-M5Project ships that attack; Pharos is its inverse and now *detects* it,
passively, without transmitting a frame.

Three families — VOLUME (new names per second), EPHEMERAL (names heard once
then gone), SYNTHETIC (software BSSIDs sharing a prefix). The false positive it
exists to defeat is a genuinely dense city: 60 real networks from real vendors
that *persist*. VOLUME alone is capped below the alarm band, so a busy rooftop
reads BUSY, not FLOOD — there is a test that stands in a simulated city and
insists on it. Same confidence ceiling as everything else: hopping cannot alarm.

### Footprint — the red team's OPSEC mirror (new engine + lens)

The honest way a receive-only tool serves a red team. Pick an attack; Footprint
grades it with the *real* Watch engine against two defenders — one camped, one
hopping — and reports how detectable you are:

- a grade: GHOST / FAINT / LOUD / BLARING,
- the **dominant tell** — the single piece of evidence carrying your score,
- the **stealth gap** — what a defender loses by hopping instead of camping, and
- the decisive line: **would a hopping defender even notice?**

Understanding your own signature is tradecraft, and this teaches it defensively,
from the watchtower's side, without a transmitted frame. Its guidance explains
*detectability* and never coaches evasion — there is a test that greps for it.

### Two more screens, from the real engines

`tools/render` now draws Mirage and Footprint too, driven by the actual
detection code. The Footprint screen shows the camped-vs-hopping arcs side by
side — the OPSEC insight made visual. All ten lenses now appear on the rendered
Lamp Room dial, and the bounds check still passes (it caught, and I fixed, the
side-label collisions on the new screen).

### Verification

- **4364 host checks**, no board required: `make -C test/host`
- Round-screen bounds check, transmit-fence audit, lens-linkage audit
- CI runs all four plus ESP-IDF builds against v5.5 and v6.0
- **10 lenses**, all verified present in the linked ELF

## v1.1.0 — 2026-08-13

Three genuinely new capabilities, one important bug caught, and the UI made
visible — all still without a single transmitted frame.

### KARMA / MANA rogue-AP detection (new engine + lens)

Catches the attack that pairs with Probe: a rogue radio that listens for the
network names phones shout, and answers "yes, that's me" to every one.

The signal is that an honest access point *announces* what it carries, in
beacons, continuously — a KARMA responder cannot, because it does not know
which names to advertise until somebody asks. So the engine scores the gap
between "names this radio answered for" and "names it ever announced on its
own", across three families (breadth, absence, echo).

The false positive it exists to defeat: a corporate AP carrying guest, staff,
IoT and voice networks answers for four SSIDs too — and beacons all four. It
scores **zero**, by construction, and there is a test for exactly that estate.
An alarm requires the ABSENCE family specifically.

### Tamper-evident evidence chain (new)

Chain of custody for an engagement. Every committed record is
hash-linked to the one before it with a vendored, NIST-vector-tested SHA-256:

    H(n) = SHA-256( H(n-1) || seq || t_us || kind || payload )

Modification, deletion, insertion and reordering are each caught, and each has
a test. Honest about its limit: this is **integrity, not authorship** — a device
you can disassemble cannot keep a signing key from its owner. Publish the head
digest somewhere you do not control and you have a witnessed timestamp, which
is the guarantee that actually holds.

### Virtual Pharos — the round HUD, rendered from the real code

`tools/render` links the actual `pharos_round`/`pharos_dial` geometry and the
actual detection engines, plays a `pharos_range` scenario through them, and
emits a display list that `rasterize.py` turns into PNGs. These are not
mock-ups; the numbers on screen are engine output.

The headline image is the camped/hopping pair generated from **one identical
event stream**: `FLOOD LIKELY 88` on the left, `SUSPICIOUS 60` on the right,
with the ceiling tick and the dimmed "denied" arc showing precisely what the
observation quality cost. The project's thesis, drawn by the project's code.

`make -C tools/render check` bounds-checks every primitive against the panel's
safe radius and now runs in CI, so "does the UI fit on a circle" is a test
result. It immediately earned its keep, catching three real layout bugs:
off-axis dial labels measured with the on-axis fitter, spectrum bars that could
exceed the glass, and census cards sized from their midline rather than their
worst corner.

### Fixed: lenses were being discarded at link time

The firmware built clean, produced a valid image, and would have booted with
**zero lenses**. `INTERFACE --whole-archive` on the component library is not
enough in ESP-IDF's link model; because a lens registers only from a
constructor, nothing referenced its translation unit and the linker dropped it.

Fixed with the `WHOLE_ARCHIVE` argument to `idf_component_register`, and made
un-regressable by `tools/check_lenses.sh`, which verifies the declaration in
every lens component *and* greps the linked ELF for every lens id. Also added
three engine sources (`power`, `probe`, `range`) that were missing from the
component's build list — the same class of bug, spotted while fixing this one.

### Verification

- **4298 host checks**, no board required: `make -C test/host`
- Round-screen bounds check: `make -C tools/render check`
- Transmit fence audit: `tools/check_tx_fence.sh`
- Lens linkage audit: `tools/check_lenses.sh`
- CI runs all four, plus ESP-IDF builds against v5.5 and v6.0

## v1.0.0 — 2026-08-12

First release. The judgement layer is complete and tested; the display layer
is scaffolded against tested geometry. Nothing here has met real hardware yet
— see *Known limits* below, and treat every hardware claim as unverified until
milestone M1 closes.

### The architecture

- **Transmit fence.** Raw 802.11 injection, soft-AP mode, `esp_wifi_deauth_sta`
  and ESP-NOW are severed at link time with `-Wl,--wrap`; NimBLE is built with
  the broadcaster and peripheral roles disabled so the advertising code is not
  in the image. `tools/check_tx_fence.sh` audits sources, link flags, Kconfig
  and the linked ELF, and runs on every commit in CI.
- **Capability tokens.** Every lens declares its powers at compile time; the
  radio HAL refuses a lens that asks for something it did not declare. There is
  no `CAP_WIFI_TX` and no `CAP_BLE_ADV` to grant.
- **Lock-free ingest bus.** Single-producer ring between the Wi-Fi driver
  callback on core 0 and the analytics task on core 1. Drop-newest overflow,
  with the drop count feeding the confidence ceiling rather than silently
  under-reporting.
- **Self-registering lenses.** Adding a tool is adding one `.c` file — no menu
  table, no central switch. Registration is through constructor attributes, so
  the same code registers lenses in the host build.

### Detection engines — all pure C, all host-tested

- **Watch** — deauthentication and disassociation flood grading across three
  evidence families, with a confidence ceiling derived from measured channel
  dwell and ingest yield. A hopping receiver tops out at SUSPICIOUS; the alarm
  band requires camping *and* all three families agreeing.
- **Census** — access point posture grading, A+ to F, over authentication (45),
  management frame protection (25), cipher (15) and exposure (15), with hard
  ceilings for open, WEP, WPA1, TKIP, WPS PIN and missing 802.11w. Declines to
  grade below three beacons.
- **Twin** — rogue and evil-twin detection that treats BSSID multiplicity as
  worth exactly zero, because a roaming deployment is not an attack. An alarm
  requires the posture family specifically.
- **Probe** — probe-request privacy grading that classifies leaked network names
  into kinds of place, weights by how much each narrows a person down, and
  defeats MAC randomisation via IE fingerprint + 802.11 sequence continuity to
  prove the exposure. Silence is the only route to A+.
- **Range** — a red-and-blue training simulator that plays five synthesised
  scenarios (calm, roaming, deauth flood, evil twin, probe leak) through the
  *real* engines. Seed-deterministic, narrated, and holds no radio capability.
  A test asserts the flood scenario reaches FLOOD LIKELY camped and only
  SUSPICIOUS hopping — the lesson is not allowed to be a lie.
- **802.11 dissector** — fixed header, reason codes, information elements, and
  an RSN parse covering SAE, PSK, OWE and the MFP capability bits. Bounds-checked
  against beacons that lie about their own element lengths.
- **Power planner & region clamp** — pre-launch runtime prediction from AXP2101
  state of charge and screen mode (pessimistic by design), and a regulatory
  channel-plan clamp (World/FCC/ETSI/Japan).

### Evidence

- **Report writer** — bounded streaming JSON with redaction applied *at write
  time*, in three profiles (full, OUI-only, salted hash). Every string is
  escaped, because SSIDs are 32 bytes of somebody else's choosing.

### Round-screen interface

- **Geometry kit** — three-zone layout, chord-width clipping guard, wedge hit
  testing, inscribed cards, and an AMOLED burn-in walk on two incommensurate
  periods.
- **Lamp Room dial** — radial launcher with a 44 px thumb rule that reports
  when a layout has too many items rather than drawing wedges nobody can hit.
- **Evidence gauge** — draws the points that were *capped away* as denied arcs,
  so the honesty model is visible rather than described.
- **Type fitting** — picks the largest size from the scale that survives the
  curve at a given radius, and returns zero rather than letting a label clip.

### Lenses (self-registering)

Spectrum, Watch, Census, Twin, Probe, Range and System — each one `.c` file that
ends in `PHAROS_LENS_REGISTER`. `main.c` names none of them.

### Branding

- Lighthouse-that-listens identity (receive arcs converge *inward*): round app
  icon, wordmark, 466×466 boot splash, and a social banner. SVG sources in
  `assets/branding/`.

### Verification

- 4139 host checks, no board required: `make -C test/host`
- Transmit fence audit: `tools/check_tx_fence.sh`
- CI runs both, plus an ESP-IDF build against v5.5 and v6.0

### Known limits

- **No hardware validation yet.** The radio HAL, the BSP bring-up and every pin
  constant marked `VERIFY` in `board_pins.h` are unproven against a real board.
- **2.4 GHz only.** The ESP32-S3 radio cannot hear 5 or 6 GHz, where most modern
  office traffic lives. Every report says so.
- **LVGL rendering is not wired.** The geometry is tested; the widgets that will
  use it are milestone M2.
- **Census reads the fixed header only.** The information-element walk that
  fills in RSN, WPS and the SSID from the capture ring lands in M5; until then
  `pc_grade` declines to grade what it cannot see.

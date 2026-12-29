# MIDI maps and e-kits

A MIDI map says which note plays what. Lithium Drums ships ten, picked in the
MIDI panel (MIDI mapping, in the menu at the top right of the header; the
menu button lights up when notes arrive):

| Map | What it's for |
|---|---|
| Lithium Standard | The same on every kit: General MIDI, plus a fixed note for every other kind of hit. New instances start here. |
| Kit default | The kit's own map (from its library), with General MIDI on the notes it leaves free. Different for every kit. |
| General MIDI | MIDI files, keyboards and most drum MIDI packs. |
| Roland V-Drums | The factory note map of Roland modules (TD-17, TD-27, TD-50 and others), with continuous hi-hat and positional sensing. |
| Alesis | The factory note map of Alesis Nitro, Nitro Mesh, Turbo and Surge kits. |
| 2BOX DrumIt Five MkII | Its factory notes (the manual's channel overview), with cymbal 1 as the crash, 2 as the ride and 3 as a second crash. Set the module's PED to CC4. |
| EFNOTE 3 / 5 | Their factory notes (EFNOTE's Reference Guide): Roland-like, with the hi-hat pedal on CC4. |
| HXM M-019 | Its notes, set up by playing a real M-019 into the MIDI monitor. The hi-hat follows the pedal (CC4), and the ride has a gentler velocity curve. |
| Lemon T-950 | Its notes in USB mode, from a note chart rather than Lemon's own documentation. The chart gave 51 and 59 to two pads each; 51 plays the ride bow and 59 its edge, and crash 2's edge and the ride bell are left for Learn. |
| Millenium MPS-1000 / 600 / 850 | The MPS-1000's and MPS-600's factory notes (their manuals' MIDI note lists, which agree), including the half-open hat (23), the hi-hat edges (26, 24, 22) and the pedal splash (21). The MPS-850's manual doesn't list its notes, so for it they're inferred from the other two; the MPS-450 and 150 appear to share the layout too. |
| Yamaha DTX402 / 432 / 452 | Their factory notes (Yamaha's MIDI Reference). Their hi-hat controller is a switch, so the hats play as the module sends them. |

Each of these comes from the maker's own documentation. Some modules aren't
here because their makers don't publish a default map: the Yamaha DTX-PRO,
DTX6 and DTX8/10 set notes per kit (their pedal is CC4 and their snare and
ride positions are CC16 and CC17, as in the Roland map). (The Lemon T-950 and HXM M-019 maps are the
exceptions to the rule above: Lemon publishes no MIDI documentation, so its map
comes from a note chart, and the M-019's was set up on a real module with the monitor; check them with the monitor.) For those, start from General MIDI or the closest map and use
Learn, with the MIDI monitor to see what the module sends.

The Roland notes come from Roland's published TD-27 default note map, and the
controller behaviour from the TD-50X data list: CC4 runs from open (0) to
closed (127), and positional sensing sends a CC before each hit, running from
the center of the head (0) to its edge (127). The snare, ride and tom position
CC numbers are a setting on the module (SETUP > MIDI > CONTROL: Snare CC,
Ride CC, Toms/AUXs CC, and Hi-Hat CC for a digital hi-hat such as the
VH-14D); the map expects 16, 17, 18 and 19, and the E-Drums view changes
them, or learns them from the module. The Alesis notes are
from the appendix of the Nitro module's manual, plus the General MIDI ride bell
(53) and edge (59), which aren't on the Nitro chart but are what modules with
three-zone rides send. Alesis modules that send CC4
with their hi-hat notes, like the Strike, get continuous openness too.

Maps are kit-independent: they name a piece by role and which one of that role
("the second crash"), and an articulation by a standard name ("rimshot",
"bell"). Each name has a list of kit articulation names that can play it, best
first (`src/engine/Articulations.h`): a snare "rimshot" plays a kit's
`rimshot`, else its `rim`; a ride "edge" plays `edge`, `shank` or `crash`. A
name the piece has none of plays the piece's first articulation. E-kit maps
count toms with the role `toms`: tom 3 is the kit's third tom, rack toms first
and then floor toms, so it is a rack tom on MuldjordKit and the first floor tom
on DRSKit. A pad for a piece the kit lacks plays the last piece of that kind.

## Lithium Standard: one map for every kit

Switching kits shouldn't change what your notes play. Lithium Standard is
General MIDI (so GM files and drum MIDI play as written) plus a fixed note for
each kind of hit General MIDI has no note for:

| Notes | What |
|---|---|
| 21-25 | Rimshots: rack toms 1-3, floor toms 1-2 |
| 26-30 | Off-center hits: rack toms 1-3, floor toms 1-2 |
| 32-34 | Brushes: rack tom 1, floor toms 1-2 |
| 96-107 | Snare: off-center, muted, half muted, buzz, flam, rest, stick shot, stick shot 2, snares off, brush, brush sweep; snare 2 |
| 108-114 | Hi-hat: closed edge, half open, three-quarter open, open tip, foot splash, closed and open brush |
| 115 | The second splash (the first is General MIDI's 55) |
| 116-127 | Crash 1 bow and grab, crash 2 bow and grab, crash 3, ride edge (crash) and grab, ride 2 bell and edge, china 2, china grab, crash sizzle |
| 85-92 | Cymbal choke notes: crashes 1-3 on 85-87, rides 1-2 on 88-89, chinas 1-2 on 90-91, the splash on 92 |

These extra notes are `exact`: a kit without that hit leaves the note silent
(rather than playing something else), so a note always means the same kind of
hit. "Crash 2" is always the second crash, never a splash: splashes have their
own notes (55, and 92 to choke). A note that plays something is never also a
choke note, so a kit's own map that uses 85-95 (Virtuosity's) doesn't choke
cymbals.

MIDI learn saves notes the same way: by role and standard name, not by the
kit's own names. A note learned for Basalt's ride "tip" is saved as the ride
"bow", so it plays DRSKit's ride bow too; percussion is saved by name, so a
learned cowbell plays a cowbell on every kit that has one, and nothing on one
that doesn't.

## Nothing is left out

Every articulation of every kit can be played with every map. General MIDI
finds the percussion notes by name: 56 plays a piece called cowbell, 54 a
tambourine, 39 a clap (or snaps), 55 a splash (or else the second crash), and
so on; a kit without a cowbell plays nothing on 56 rather than some other
percussion. 35 plays a second kick where the kit has one, and 59, General
MIDI's second ride, plays the ride's crash (its edge or shank hit) on a kit
with only one ride, as most drum MIDI expects.

Kit default plays the kit's own map, and General MIDI on the notes the kit's
map leaves free: DRSKit's library puts its ride crash on 66, so under Kit
default it plays on 66 and on 59. The kit's own notes always win.

Whatever a map still doesn't reach (a kit's tenth snare articulation, a second
china, a bucket) gets a **spare note**: the first free note from 96 up, then
from 0 up, then from 60 up, in the kit's own order (as its kit.json lists the
pieces, with pieces added on the Kit tab last; not the Kit tab's order, so
spares stay where they were before 1.0). A spare never takes a note the map
has an entry for (even one this kit can't play), so the map's own notes keep
their meaning; under Lithium Standard spares land on 0-20 and 60-84. Notes
85-95 are kept for the cymbal choke notes. Spare notes aren't part of the map: they're worked out again for
each kit, they show dimmed in the MIDI panel, and learning a note for an
articulation takes its spare note away. They never follow the pedal or a
position.

`LithiumDrumsTests --midi-audit` checks every installed kit and kit preset against
every built-in map: how much each map plays, which pieces are only on spare
notes, that nothing is unreachable, and that every articulation makes a sound.

## Following the pedal and the strike position

A map entry can `follow` a controller. Following entries play their own
articulation until that controller has been received, so the same map still
plays a plain MIDI file correctly.

**`"follow": "pedal"`** (hi-hat bow and edge hits). The hi-hat pedal CC picks
how open the hit is. A kit's hi-hat articulations are steps on an openness
ladder: `closed` 0, `quarter_open` 0.25, `half_open` 0.5, `three_quarter` 0.75,
`open` 1 (and a few synonyms), or whatever the kit sets in its `kit.json`
(`"openness"`, see [kit-format.md](kit-format.md)). Bow hits use the tip
ladder, edge hits the shank ladder; a kit with no shank recordings at some
openness lends the tip recording. Pedal hits (`pedal`), splashes and brush
strokes are not on the ladder; they play as they are.

**`"follow": "position"`** (snare, tom and ride hits). The position CC for the
piece picks the strike position, 0 (center, or the bell side of a ride's bow)
to 1 (edge). Where the kit has recordings at several positions (`center` 0,
`off_center` 0.5, `edge` 1, or `"position"` and `"positionRange"` in
`kit.json`), it moves between them. Where it hasn't:

- A drum's center hit is filtered on that hit alone: a low shelf takes some
  body out, a high shelf brings up the ring and overtones, and the hit is up
  to 2.5 dB quieter at the edge. **Edge tone** sets how strongly (at 50%, the
  edge of a snare loses about 3.5 dB below 220 Hz and gains 3 dB above 3 kHz).
- A ride's bow crossfades (equal-power) with the ride's own edge hit, two real
  recordings; **Edge blend** is how much edge the far edge of the bow gets.
  The bell is its own note, as modules send it. A ride with no edge recording
  gets the tone change instead.

Between two steps, each step plays alone across its range, and the two
crossfade (equal-power) between ranges. Without `positionRange`, a step's
range reaches 35% of the way to each neighbour, so only the middle 30% of each
gap crossfades: a slowly moving pedal never jumps, and most hits are still a
single real recording. Openness of 0.1 plays the closed recording; 0.25
(halfway between closed and half open) plays both at -3 dB.

Closing the pedal on ringing hats damps them, as on real hats: a voice played
more than 0.4 more open than the pedal now is fades out over 80 ms, and once
the pedal is shut every open step fades into the closed sound over 50 ms.
Opening the pedal never damps anything.

## E-drums: the hi-hat pedal and positional pads

The MIDI panel's **E-Drums** view (the switch in its toolbar) sets up how the
e-kit's controllers are read, and has a MIDI monitor.

**Hi-hat pedal.** Its controller (CC 4 by default) and MIDI channel, both of
which **Learn** sets from the next controller that arrives. **Invert** is for
pedals that send 0 when closed. **Calibrate**: click it, press the pedal fully
down and let it fully up, click Done, and the range it really sends becomes
closed to open. **Curve** bends the travel: below the middle the hats open
later, above it sooner. **Pedal zones** is an upright bar of the pedal's travel
(closed at the bottom) with four handles: where the pedal moves the sound from
closed to a quarter open, a quarter to half, half to three quarters, and three
quarters to open. They map the pedal onto
the standard steps; a kit with fewer steps is spread over the same curve. A
pedal sensor wobbles by a step even when the foot is still, so changes of
under 1.5/127 are ignored (hysteresis), while a real move is taken exactly.

**Pedal chick and foot splash.** A pedal closed quickly (at least 20% of its
travel within 150 ms, faster than Sensitivity allows) plays the kit's pedal
chick, with a velocity from how fast it closed. Most modules send their own
chick as a note (44 on Roland), which plays as mapped, so by default the pedal
only makes chicks until such a note arrives; Always and Off are the other
choices. Closing quickly and opening past 30% within 250 ms plays the kit's
foot splash, if it has one.

**Positional pads** (snare, hi-hat, ride, toms): On, controller and channel
(Learn), Calibrate, Curve, Edge tone or Edge blend (above), and Edge velocity
(see Velocity curves). A digital
hi-hat sends where its bow was struck as well as how far the pedal is down:
the pedal still picks how open the hats play, and the bow position changes
their tone, brighter and washier from the bell side to the edge (no kit has
hats recorded at several positions). Edge tone sets how strongly.

**Order.** E-kit modules send the controller just before the note, with the
same timestamp. Messages are handled in the order they arrive, and each
controller is latched per MIDI channel, so a note plays with the value that
came on its own channel just before it (or the latest on any channel, if its
channel sent none). A controller on another channel than the one set is
ignored.

**MIDI monitor.** Every note, controller and aftertouch as it arrives, with
what it played: the articulation (and the step it blended with), the openness
or position it used, chicks and splashes the pedal played, controllers that
were ignored. Pause holds it still.

**Hardware, not sound.** These settings describe the player's kit, so they
live in the MIDI map (`controllers` in its JSON), saved with each map and with
the project. Presets don't hold the MIDI map, so loading a preset never
changes them. The factory Roland map listens on CC 4 and CC 16-18; the Alesis
map on CC 4, with no positional pads.

The Kit page shows the pedal's openness beside the hi-hat, with lights for
incoming notes and pedal messages, once MIDI has arrived.

## Velocity curves

The map shapes the velocity of the notes that come in, to suit the player's
pads. In the MIDI panel, the velocity card sits above the articulations, and
each articulation row has its own slider on the left. In order, a note's
velocity goes through:

1. **Edge velocity** (E-Drums view, per positional pad). Many pads read edge
   hits softer than center hits. Right of the middle, hits that follow the
   strike position get louder towards the edge, up to half as loud again at
   the far edge; left of it, softer. Centre hits, and hits that don't follow
   the position (rimshots), are left alone.
2. **Velocity Adjust** (per articulation), -50 to +50, added to the
   velocity: a louder sidestick than the regular snare, say.
3. **The piece's curve**, for the piece last clicked in the list (its
   header, or an articulation's name): velocity in across, velocity out up.
   Drag a node to move it (the end nodes only up and down), click to add one
   (up to eight), double-click one to remove it. Between the nodes the curve
   is a monotone cubic: smooth, and never overshooting a node. **Curve**
   offers Linear, Softer (hit harder for the same level) and Harder (light
   hits come out louder) to start from; an edited curve shows as Custom. The
   dot is the last hit on the piece.
4. **Global**, for every piece. Its three marks: Softer, the hardest hit
   plays at 90; Default, the whole range; Harder, the softest hit plays at
   60. Between them it moves smoothly: the range 1-127 is squeezed into 1 up
   to 90, or 60 up to 127, and the card shows the range it plays. The faint
   second line on the curve is what the piece really plays at.
5. **Clamp** to 1-127. A curve can't silence a hit.

All of this happens before the velocity picks a zone, a round robin or a
pedal or position step, so a softer curve also plays softer samples. The
input monitor shows the velocity that came in and, when the settings changed
it, what it played at (`vel 100 → 87`).

**Which hits.** Only notes that arrive as MIDI: from the e-kit or the host,
and a click on the MIDI panel's keyboard, which stands in for a pad. The
Grooves page's preview, a groove dragged out as MIDI, and clicks on a piece on
the Kit or Edit page keep their own velocities (harder the
closer to the top of the piece's picture you click): the settings live in the
MIDI panel, and a player on the Grooves page wouldn't know to look there. A
dragged groove does go through the curves when the host plays it back into
Lithium, like any other MIDI.

**Saved with the map.** Like the controller settings, velocity settings
describe the player's pads, not the sound: they're in the map's JSON
(`velocity`, and each pad's `edgeVelocity`), so built-in, saved and learned
maps all carry them, and the project keeps them with its map. Presets never
hold them. Maps saved before velocity curves load as linear and neutral. A
piece's settings name it the way MIDI learn does (its role and place among
the kit's pieces of that role, or by name for percussion and splashes), so
"the first rack tom's curve" means the first rack tom on every kit; an
adjust names the standard articulation (`rimshot`, `cross_stick`), matched
on other kits the way a map's notes are (`rim` reaches a kit's `rimshot`),
but only on the articulation that best plays it.

The Edit page's **Dynamics** is something else: how much velocity changes a
drum's level. The curves here change the velocity itself, before anything
plays.

## Cymbals and hats ring on

Hitting a ringing cymbal again, on the bow, the bell or the edge, adds to the
sound; it doesn't stop the cymbal. Some libraries choke each cymbal hit with
the next (SFZ `group=N off_by=N` on every region, as in the AVL Drumkits), so
playing the bell over the bow cut the bow off. Lithium Drums therefore never
lets a cymbal hit silence its own cymbal, except a grab: an articulation whose
id contains `choke`, `grab` or `stop`, the choke note, or polyphonic
aftertouch.

The same libraries put every hi-hat sound in one self-choking group, so each
half-open hit cut off the last. Real hats only stop ringing when they close,
so a hi-hat hit only chokes its own hits that rang more open than it leaves
the hats: a closed hit or the pedal chick stops open and half-open hits, while
open, half-open and swish hits ring on together, and a closed hit doesn't cut
the last closed hit's short tail. How open each hit leaves the hats is its
openness step, 0 for other closed and pedal sounds, and 1 for the rest
(splashes, swishes).

Chokes between different pieces apply as the kit says. A drum that reaches
its voice limit (12) fades its oldest hit over 100 ms, slowly enough that a
ride pattern doesn't lose wash audibly.

## The MIDI panel

The panel has three columns: the input monitor and the controller settings
on the left, the kit's articulations in the middle, and a keyboard on the
right.

The keyboard stands upright, high notes at the top, and shows every note with
its number and what it plays, tinted with the drum's color (cymbal choke
notes show faded). Beside it, a mini keyboard of all 128 notes shows where the
mapped notes are; click or drag it, or use the mouse wheel, to move. Clicking
a key plays the note through the map, exactly as MIDI input would (pedal and
position following included), harder the further right you click, so the
velocity zones can be heard. Notes that come in light their keys and scroll
them into view. Clicking an articulation's name plays it, outlines its keys and shows its
piece's velocity curve.

## MIDI learn and saved maps

In the MIDI panel, every articulation of the loaded kit is listed with its
notes. **Learn** takes the next note that arrives (from a pad, a MIDI keyboard, the
host, or a click on the on-screen keyboard) and makes it play that
articulation, so a map can be built before the e-kit is even connected; it takes the note away from
whatever it played before. A note chip removes that note. The **PEDAL** or
**POSITION** button turns following on or off for the articulation's notes. A
learned hi-hat note follows the pedal, and a learned head or bow hit follows
its position, wherever the kit has steps for it.

Learning on Kit default first spells the kit's own map out as role-based
entries, so the edited map also works on other kits.

Edits make the map "modified". **Save as** stores it as a JSON file in the
MIDI Maps folder (`~/.local/share/Lithium Drums/MIDI Maps` on Linux, next to
the default kits folder on macOS and Windows), where it appears in the map
menu from then on. **Undo** (or Ctrl+Z in the panel) takes back the last change to the
map, up to 100 steps, even after saving; it never touches the saved file.
**Revert** goes back to the saved map, and lights up when the current one
differs from it. In the **...** menu beside the map, **Set as default**
makes new instances start with this map, and **Delete** removes a saved one
after asking. A project stores the whole map, not
just its name, so it plays the same on a machine without that saved map.

## File format

```json
{
  "format": "lithium-midi-map",
  "version": 1,
  "id": "roland-vdrums",
  "name": "Roland V-Drums",
  "controllers": { "hihatPedal": 4, "pedalInverted": false,
                   "snarePosition": 16, "ridePosition": 17, "tomPosition": 18, "hihatPosition": 19,
                   "pads": { "snare": { "curve": 0.0, "edgeVelocity": 0.3 } } },
  "velocity": {
    "global": -0.5,
    "pieces": [
      { "role": "snare", "curve": [ [0, 0], [64, 92], [127, 127] ], "adjust": { "rimshot": 12 } },
      { "role": "tom", "nth": 1, "curve": [ [0, 0], [64, 36], [127, 127] ] }
    ]
  },
  "notes": [
    { "note": 38, "role": "snare", "articulation": "center", "follow": "position" },
    { "note": 43, "role": "toms", "nth": 2, "articulation": "center", "follow": "position" },
    { "note": 46, "role": "hihat", "articulation": "open", "follow": "pedal" }
  ]
}
```

| Field | Meaning |
|---|---|
| `controllers` | Controller numbers, 0-127, or -1 for off. `pedalInverted` is for pedals that send 127 when open. Also `hihatChannel` (0 = any), `pedalRange` (`min`, `max`), `pedalCurve` (-1..1), `hatThresholds` (four, rising), `chickFromPedal` (`off`, `auto`, `always`), `chickSensitivity`, `footSplash`, and `pads` (`snare`, `ride`, `toms`, `hihat`: `channel`, `enabled`, `min`, `max`, `curve`, `emulation`, `edgeVelocity` (-1..1, 0 = off)). All optional. |
| `velocity` | Optional; without it everything is linear. `global`: -1 (Softer, max 90) to 1 (Harder, min 60), 0 = the whole range. `pieces`: only pieces with settings, each named by `role`, `nth` (optional) and `name` (optional, for percussion and splashes: the piece's id), as MIDI learn names them. `curve`: `[in, out]` nodes, 0-127, from in 0 to in 127, at most 8 (missing = linear). `adjust`: standard articulation name to -50..50. |
| `role` | A piece role (`kick`, `snare`, `hihat`, `tom`, `floor_tom`, `crash`, `ride`, `china`, `other`), or `toms` for any tom. |
| `nth` | Which piece of the role, from 0. Optional. |
| `articulation` | A standard articulation name (or any kit's own name). |
| `follow` | `pedal`, `position` or `none`. Optional. |
| `name` | Words to find the piece by, `|`-separated, best first (`"clap|snap"`). An `other` entry plays nothing if no piece matches; other roles fall back to `nth`. Optional. |
| `otherwise` | The articulation to play on the last piece of the role when the kit has fewer than `nth` asks for (General MIDI 59: the second ride, `otherwise` the ride's `edge`). Optional. |
| `exact` | Play only what the entry names: the nth piece itself (or the piece found by `name`) and the articulation or one of its aliases, else nothing. Lithium Standard's extra notes are exact. Optional. |

A saved map's id is `user:` plus its file name. The built-in maps are in
`assets/midi-maps/`; Kit default is General MIDI with `"useKitMap": true`
(the kit's own map first, General MIDI on the free notes).

## How it reaches the audio thread

A map is resolved against the loaded kit into a `NoteTable`: 128 entries of
articulation and follow mode, the controller settings, each note's Velocity
Adjust, and a 128-entry velocity table per piece (its curve with the global
velocity already applied, worked out on the message thread), so a hit only
looks its velocity up. It is plain data (about 4 KB), so the message thread copies it into a lock-free
single-producer queue, and the audio thread copies it out into the kit at the
start of a block: no allocation, no locks and no shared ownership. Each table
carries the serial of the kit it was made for. A table for a kit that is still
waiting to be swapped in is held until that kit plays; one for an older kit is
dropped. When a new kit arrives, the processor resolves the current map for it
and sends it again, so a map changed during a kit load is never lost.

## Tracking down unexpected hits

Start Lithium with `LITHIUM_HIT_LOG` set to a file name and it appends a line
for every hit and where it came from (a MIDI note and what it played, a click,
an on-screen key, a groove), every MIDI controller, any sound that starts
with no hit behind it, and any audio block that came late (the audio device
ran short):

```
LITHIUM_HIT_LOG=~/lithium-hits.log "Lithium Drums"
```

The audio thread only queues these; the processor's timer writes them, five
times a second.

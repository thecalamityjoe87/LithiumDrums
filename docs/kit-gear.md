# The gear behind the kits

The real make, model and size of the drums and cymbals in each kit Lithium
Drums can install, as far as they could be traced (researched 2026-12-28).
The plugin shows it under the pieces' names on the Kit tab's slots and in the
piece browser. What it shows is in `assets/kit-gear.json`, by kit id and piece id, so a
change here needs one there too. The mixer and MIDI pages don't show it.

- **Unmarked** details come from the kit's maker: a manual, a readme, a product
  page or the names of the sample files.
- **†** marks a detail that was read off a session photo, inferred, or found
  only in a secondary source. The plugin shows a make that could be read off a
  photo (such as CrocellKit's Mapex drums), but leaves out guesses, which are
  worded "probably" here.
- **Unknown** means no source was found.
- Drum sizes are in inches, in the order each source gives them. The plugin
  always has the diameter first.
- A piece whose gear isn't known has only its name in the plugin.

## Coverage

Drums and cymbals only, without hand percussion, kit presets, the Virtuosity
Snares Off variant (the same drums) or the synthesized FreePats kit.

| Kit | Pieces | Make and size known | Make known, no size | Unconfirmed or unknown |
|---|---|---|---|---|
| Big Rusty | 14 | 12 | 0 | 2 |
| SM Drums | 16 | 16 | 0 | 0 |
| Salamander Drumkit | 15 | 12 | 0 | 3 |
| Onyx | 11 | 11 | 0 | 0 |
| Garnet | 11 | 11 | 0 | 0 |
| Amber | 10 | 10 | 0 | 0 |
| Amber Rods | 10 | 10 | 0 | 0 |
| Tchimera Drum Kit | 11 | 8 | 1 | 2 |
| Naked Drums | 15 | 6 | 0 | 9 |
| DRSKit | 9 | 0 | 9 | 0 |
| MuldjordKit | 13 | 0 | 6 | 7 |
| CrocellKit | 16 | 0 | 0 | 16 |
| Aasimonster | 15 | 2 | 0 | 13 |
| ShittyKit | 8 | 4 | 0 | 4 |
| Virtuosity Drums | 8 | 0 | 0 | 8 |
| Open Source Drum Kit | 8 | 0 | 0 | 8 |
| **Total** | **190** | **102** | **16** | **72** |

"Make and size known" doesn't always include the model: the four Basalt kits
mostly give a make and a diameter.

## Big Rusty

Sources: the [product page](https://shop.karoryfer.com/pages/free-big-rusty-drums)
and the user guide in the
[repository](https://github.com/sfzinstruments/karoryfer.big-rusty-drums).
Zygmunt Szpaderski built the kit in Poland; the makers' best guess is the early
1980s.

| Piece | Gear |
|---|---|
| Kick, Kick Undamped | Szpaderski 24x18 |
| Snare | Szpaderski 14x8, wood |
| Tom 14", Tom 15" | Szpaderski 14x14 and 15x15 |
| Floor Tom 18" | Szpaderski 18x16 |
| Floor Tom 22" | RMIF 22x16 kick drum (Estonia), set up as a floor tom |
| Hi-Hat | Sabian HHX Evolution 14" |
| Crash | Sabian AAX V-Crash 17" |
| Sizzle Crash | 17", "unknown origin" |
| Ride | Sabian Big & Ugly King 22" |
| Sizzle Ride | 19", "unknown origin" |
| China | Sabian HHX Evolution 18" |
| Stack | Trowa 21" ride, Trowa 16" crash and half a Polmuz 14" hi-hat |

## SM Drums

Sources: the Kontakt manual linked from the
[SM Drums site](https://smmdrums.wordpress.com/), and its
[Reaper page](https://smmdrums.wordpress.com/for-reaper/) for the snare's
model. A 1960s Ludwig kit in Oyster Blue Pearl.

| Piece | Gear |
|---|---|
| Kick | Ludwig 14x22, 1968 |
| Snare 1965 | Ludwig Jazz Festival 5x14, 1965 |
| Snare 1967 | Ludwig 5x14, 1967 |
| Snare Hybrid | The 1965 snare, heavily processed |
| Tom 12", Tom 12" II | Ludwig 8x12, 1969 |
| Tom 13" | Ludwig 9x13, 1969 |
| Floor Tom | Ludwig 14x14, 1969 |
| Hi-Hat | Zildjian A New Beat 14" |
| Crashes | Zildjian A 13", 15", 16" and 17" Thin Crash |
| Ride 20" Ping | Zildjian A Ping Ride 20" |
| Ride 17" Thin | Zildjian A 17" Thin |
| China | Wuhan 15", custom cut |

The manual lists one 12" tom, but the kit has two. They may be the same drum
recorded twice.

## Salamander Drumkit

Source: the readme that comes with the
[kit](https://archive.org/details/SalamanderDrumkit). Alexander Holm built the
drums from birch staves in 2009, with his own rope tuning system.

| Piece | Gear |
|---|---|
| Kick | Handmade 18x18 |
| Kick 2 | Unknown. The readme lists one kick |
| Snare | Handmade 14x5, birch with thin mahogany stripes |
| Snare 2 | Handmade 14x6, birch and mahogany |
| Tom | Handmade 12x7 |
| Floor Tom | Handmade 14x14 |
| Hi-Hat | Stagg SH 14" |
| Crash 1 | Paiste Innovations Medium Crash 18" |
| Crash 2 | Paiste Rude Thin Crash 20" |
| Crash 3 | Stagg SH 16" |
| Ride 1, Ride 2 | Paiste PST5 Medium Ride 20" and Stagg SH Medium Ride 20". The readme calls both "ride 1", so which is which is unknown |
| China 1 | Masterworks Custom 20" |
| China 2 | Paiste Innovations 18" |
| Splash | Paiste PST5 8" |
| Cowbell, Bell Chime | Unknown. The readme also lists a Paiste 6" accent cymbal without saying what it plays |

## Basalt Kits

Source: the sample file names in
[AVL Drumkits](https://www.bandshed.net/avldrumkits/) (for example
`36-Pearl-22-Kick`). They give a make and a diameter, and only some cymbal
lines. Drum models and depths are unknown.

| Piece | Onyx | Garnet | Amber, Amber Rods |
|---|---|---|---|
| Kick | Pearl 22" | Ludwig 26" | Tama 18" |
| Snare | Pearl 14" | Ludwig 14" | Tama 13" |
| Tom | Pearl 12" | Ludwig 14" | Tama 10" |
| Floor Tom | Pearl 16" | Ludwig 16" | Tama 14" |
| Hi-Hat | Sabian 13" | Sabian 13" | Zildjian 13" |
| Crash 1 | Sabian AA 16" | Zildjian 20" | Paiste 2002 16" |
| Crash 2 | Sabian AAX 17" | Zildjian 17" | Sabian AAX 17" |
| Crash 3 | Paiste 22" | Paiste 22" | - |
| Ride | Sabian AAX 20" | Zildjian 24" | Sabian AAX 20" |
| Splash | Zildjian 10" | Zildjian 10" | Zildjian 10" |
| China | Wuhan 18" | Wuhan 18" | Wuhan 18" |

- Amber's percussion: LP cowbell, Gon Bops shakers and a GP 10" tambourine.
- One Amber Rods hi-hat sample is named 12" where the others say 13".

**Cobblestone**: Meinl cajon, Meinl small and large congas, Paiste 2002 16"
cymbal, Gon Bops triple shaker, GP tambourine (the bump hits), LP cowbell and a
20 L bucket. The Meinl models and the other percussion are unknown.

## Tchimera Drum Kit

The samples are Vincent "Tchackpoum" Sermone's, from several of his kits.

| Piece | Gear | Source |
|---|---|---|
| Kick | Premier 22", probably a Signia† | File names; [his gear list](https://web.archive.org/web/20200218005821/http://www.tchackpoum.fr/) |
| Snare | Ludwig Supraphonic LM400 14x5 | [The SFZ kit's author](https://github.com/michaelwillis/tchimera-drum-kit/issues/3) |
| Toms | Ludwig Super Classic Black Cortex (late 1970s) 12x8, 13x9 and 14x10 | File names; [sizes](https://github.com/samuelsantanaoficial/drumgizmo-tchakpoum-ludwig-black-cortex) |
| Floor Tom | Ludwig Super Classic Black Cortex 18x18 | As above |
| Hi-Hat | Unknown | |
| Crash 15" | Sabian 15", probably an HH† | File names; [another of his kits](https://fr.audiofanzine.com/batterie-virtuelle/tchackpoum/reaperdrummer-bastard-kit/) |
| Crash 20" | Zildjian Avedis 20" | File names |
| Ride | Istanbul Agop Signature, 22" medium† | File names; the size was seen only in a search summary of [this thread](https://www.ladrummerie.com/viewtopic.php?t=51164) |
| Trash | Unknown | |

The snare's year is disputed: the author says 1970, while the file names say
"64".

## Naked Drums

Source: the [readme](https://github.com/sfzinstruments/WilkinsonAudio.NakedDrums).

| Piece | Gear |
|---|---|
| Kick | Yamaha Recording Custom 22" |
| Toms | Yamaha Recording Custom 10", 12" and 13" |
| Floor Toms | Yamaha Recording Custom 14" and 16" |
| Snare | Pearl Joey Jordison Signature 13x6.5†. The library also has an Ayotte 14x5; the samples the kit plays are named "Black", which fits the Pearl |
| All cymbals | "Mixture of Sabian HH/AA/AAX and some Zildjian A Series". Which is which, and the sizes, are unknown |

## DRSKit

Source: the [kit's page](https://drumgizmo.org/wiki/doku.php?id=kits:drskit).
No sizes are given for anything.

| Piece | Gear |
|---|---|
| Kick, Snare, Tom, Floor Toms | DRS Drums, handmade by Jes Eiler |
| Hi-Hat | Paiste Formula 602 Medium |
| Crash Left | Paiste Giant Beat |
| Crash Right | Paiste Formula 602 |
| Ride | Paiste Formula 602 Thin Crash, used as a ride |

## MuldjordKit

Source: the [kit's page](https://drumgizmo.org/wiki/doku.php?id=kits:muldjordkit),
with a session photo. No sizes are given for anything.

| Piece | Gear |
|---|---|
| Kicks, Toms, Floor Tom | Tama Superstar |
| Snare | Unknown. A metal shell in the photo† |
| Crash L | Probably an Anatolian: the logo is readable in the photo, the position is a guess† |
| Other cymbals | Unknown |

## CrocellKit

The [kit's page](https://drumgizmo.org/wiki/doku.php?id=kits:crocellkit) names
no gear. Everything here comes from its two small session photos.

| Piece | Gear |
|---|---|
| Kick, Toms, Floor Toms | Mapex Saturn Pro, about 2002† |
| Hi-Hat | Sabian† |
| Crashes | Three Sabian AAX† |
| China L | Meinl† |
| Snare, Ride, Splashes, China R | Unknown |

The drums were identified by comparing the photo with Mapex's catalogs:
[2000](https://mapexblackpanther.com/images/catalogues/2000_Mapex_Pro_M_M_and_V_Series_Catalogue.pdf)
(Pro M and M), 2002
([Pro M](https://mapexblackpanther.com/images/catalogues/2002_Mapex_ProM_Catalogue.pdf),
[Saturn Pro](https://mapexblackpanther.com/images/catalogues/2002_Mapex_Orion_Classic_and_Saturn_Pro_Catalogue.pdf))
and [2004](https://mapexblackpanther.com/images/catalogues/2004_Mapex_ProM_and_M_Series_Catalogue.pdf)
(Pro M and M).

- The make is clear: the round lugs, the domed tom mount on the kick and the gold
  badge are all Mapex's.
- The model is a judgment from the photo: the Pro M and the Saturn Pro share all
  three, and the badge is too blurred to read. The M series is ruled out by its
  teardrop-shaped lugs, and the Orion Classic by its gold-plated ones.
- The kick's hoop is why it's listed as a Saturn Pro: its front edge is
  painted, as on the Saturn Pro, while the Pro M's is bare wood in every picture
  found. A respray could have covered that, though. The kick's short square claws are on
  both models in 2002 (some Pro M kicks have long teardrop ones).
- The Pro M's gold badge is in the 2000 and 2002 catalogs, but gone by 2004.

None of those catalogs lists satin black, so the finish may be from another year
or a respray. The sizes are unknown.

## Aasimonster

Source: the [kit's page](https://drumgizmo.org/wiki/doku.php?id=kits:the_aasimonster).
It names no make for the drums, and the badges in its photos are too small to read.

| Piece | Gear |
|---|---|
| Crash 1, Crash 2 | 16", make unknown |
| China 18" | 18", make unknown |
| China 10", China 8" | Stagg |
| Kicks, Snare, Toms, Floor Tom, Hi-Hat, Ride, Zilbel | Unknown |

## ShittyKit

Source: the readme in the download, with four session photos. It spells the series "Gia".

| Piece | Gear |
|---|---|
| Kick | Stagg JIA 18" |
| Snare | Stagg JIA 14x5 |
| Tom, Floor Tom | Stagg JIA 12" and 14" |
| Cymbals | Unknown. The readme calls them Pont-à-Mousson, a maker of manhole covers |

## Virtuosity Drums

The manual says only that this is the "house kit" of Virtuosity Musical
Instruments in Boston. The rest is read off the photos on the
[product page](https://versilian-studios.com/virtuosity-drums/).

| Piece | Gear |
|---|---|
| Kick, Low Tom | Gretsch, from the badges and the kick's front head† |
| High Tom | Gretsch, from its matching finish† |
| Crash, Ride | Probably the two Sabian Artisans in the photos† |
| Snare, Hi-Hat, Flat Ride | Unknown. The snare doesn't match the kit |

## Kits with nothing to list

- **Open Source Drum Kit**: no source names any of its gear. Real Music Media's
  site is gone, and its archived pages and the forum threads don't say.
- **FreePats Synth Drums**: made on software synthesizers, so there is no gear.

## Who could fill the gaps

- Lars Muldjord: MuldjordKit and DRSKit, and perhaps CrocellKit.
- Versilian Studios: Virtuosity Drums.
- Wilkinson Audio: which cymbal is which in Naked Drums.
- Glen MacArthur: models and depths for the Basalt Kits.
- Vincent Sermone: the hi-hat and trash cymbal in Tchimera.

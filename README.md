<p align="center">
  <img src="images/banner.png" alt="OpenDJ, free and open source DJ software" width="900">
</p>

<div align="center">

| Build | Windows | macOS Apple Silicon | macOS Intel | Fedora | Debian |
| :--- | :---: | :---: | :---: | :---: | :---: |
| [main](https://github.com/s4turns/opendj/actions/workflows/build.yml?query=branch%3Amain) | [![Windows on main](https://img.shields.io/github/check-runs/s4turns/opendj/main?nameFilter=windows&label=&style=flat-square)](https://github.com/s4turns/opendj/actions/workflows/build.yml?query=branch%3Amain) | [![macOS Apple Silicon on main](https://img.shields.io/github/check-runs/s4turns/opendj/main?nameFilter=macos-arm64&label=&style=flat-square)](https://github.com/s4turns/opendj/actions/workflows/build.yml?query=branch%3Amain) | [![macOS Intel on main](https://img.shields.io/github/check-runs/s4turns/opendj/main?nameFilter=macos-x86_64&label=&style=flat-square)](https://github.com/s4turns/opendj/actions/workflows/build.yml?query=branch%3Amain) | [![Fedora on main](https://img.shields.io/github/check-runs/s4turns/opendj/main?nameFilter=fedora&label=&style=flat-square)](https://github.com/s4turns/opendj/actions/workflows/build.yml?query=branch%3Amain) | [![Debian on main](https://img.shields.io/github/check-runs/s4turns/opendj/main?nameFilter=debian&label=&style=flat-square)](https://github.com/s4turns/opendj/actions/workflows/build.yml?query=branch%3Amain) |
| [testing](https://github.com/s4turns/opendj/actions/workflows/build.yml?query=branch%3Atesting) | [![Windows on testing](https://img.shields.io/github/check-runs/s4turns/opendj/testing?nameFilter=windows&label=&style=flat-square)](https://github.com/s4turns/opendj/actions/workflows/build.yml?query=branch%3Atesting) | [![macOS Apple Silicon on testing](https://img.shields.io/github/check-runs/s4turns/opendj/testing?nameFilter=macos-arm64&label=&style=flat-square)](https://github.com/s4turns/opendj/actions/workflows/build.yml?query=branch%3Atesting) | [![macOS Intel on testing](https://img.shields.io/github/check-runs/s4turns/opendj/testing?nameFilter=macos-x86_64&label=&style=flat-square)](https://github.com/s4turns/opendj/actions/workflows/build.yml?query=branch%3Atesting) | [![Fedora on testing](https://img.shields.io/github/check-runs/s4turns/opendj/testing?nameFilter=fedora&label=&style=flat-square)](https://github.com/s4turns/opendj/actions/workflows/build.yml?query=branch%3Atesting) | [![Debian on testing](https://img.shields.io/github/check-runs/s4turns/opendj/testing?nameFilter=debian&label=&style=flat-square)](https://github.com/s4turns/opendj/actions/workflows/build.yml?query=branch%3Atesting) |

</div>

Free and open source DJ software, built in C++ with [JUCE](https://juce.com).

![A strip across the top lining up both decks' beats, decks A and B below it, each with a track loaded, its waveforms coloured by frequency and its tempo and clock above them, loop lengths, eight hot cue pads with beat jump arrows and a quantize button, a row of Brake, Spin, Rev, Censor and Echo out with the key and its shift buttons, four stem knobs beside Inst, Acap, Drum and NoDr pads and an FX button, a turntable platter, the tempo fader and a button to swap in deck C or D, a four channel mixer between them with every control named on every channel, master, headphone and cue/mix knobs, Auto gain and the crossfader, the track library underneath with Import and Camelot in its toolbar, two master effect units, eight sampler pads with a bank button, level and cue, aux and mic strips with talkover on the mic, and a bottom bar with audio setup, recording, Icecast and RTMP streaming, visuals, controller setup, and the audio device running at 10 ms](images/screenshot.jpg)

The goal is an application a VirtualDJ user can sit down at and already know how to use:
the same deck layout, the same workflow, the same muscle memory. The artwork, the naming
and the code are entirely original and entirely open.

**Status: early development, but it mixes.** Four decks with turntable platters you can scratch,
waveforms, beat grids you can edit or tap in, automatic BPM and key detection, sync, key lock, beat jump
and quantize, beat-locked loops and rolls, key shift, key match and Camelot keys, auto gain by measured
loudness, stem separation with a knob per stem, stem pads and an effect on one stem, a mixer with a
filter, a beat-synced echo and a reverb per channel, two master effect units with VST3 support, brake,
backspin, reverse and censor, named hot cues, a sampler with four banks that can record from a deck,
a mic and an aux input, playlists and automix with smart crossfades, rekordbox import, USB sticks
for Pioneer DJ players, a searchable track library, set recording to WAV, FLAC or MP3 with a tracklist, broadcasting to Icecast and RTMP,
MilkDrop visuals, MIDI learn, and Roland DJ-202 support including its own audio interface and its
platters, with ten more controllers mapped from Mixxx's work and waiting to be tried.

## Design goals

- **Real audio performance.** ASIO and JACK support, multi-device routing, and a realtime
  safe engine that never allocates or locks on the audio thread.
- **Hardware first.** A data-driven MIDI mapping layer with the Roland DJ-202 as the
  reference controller. Mappings are JSON files, so a new controller needs no recompile.
- **Free, in both senses.** GPLv3, no paid tier, no locked features.

## Roadmap

See [ROADMAP.md](ROADMAP.md) for what is done, what is left, and where to start. The short
version: everything in the first milestone works, and most of what a VirtualDJ user would reach
for in a set is there too. What is left is mostly checking recent work on real hardware and in real
sets, a history and smart folders, and video, which is designed but not started.

## Using it

The [wiki](https://git.interdo.me/interdome/opendj/wiki) is the full guide, covering every control
on screen. What follows is the short version.

Load a track from the library underneath, with the Load button on either deck, by dragging an
audio file in from a file manager, or by naming files on the command line to start with them
already loaded. Decoding
and analysis run in the background, so the interface stays responsive on a long file. Click the
overview waveform to move through the track.

Each deck shows a scrolling waveform with the beat grid drawn over it, bar lines brighter than
beats, and the detected tempo next to the title. Sync matches this deck's tempo and beat phase
to the other one.

Both waveforms are coloured by frequency: red is bass, green the midrange and blue the treble,
so a drop reads orange, a breakdown loses its red and a hi-hat pattern on its own comes out
blue. The three bands are split at the same frequencies the mixer's EQ uses, so turning the Low
knob down takes exactly the red out of what you can hear.

The wheel over a scrolling waveform zooms it, from half a second either side of the playhead out
to twenty-four: in to place a cue on the beat, out to see the shape of a phrase. Both decks move
together, so the two are always at the same scale, and where it was left is where it opens.

Across the top of the window is a strip with a row for each deck on screen, a tick for every beat
and one playhead down the middle. When the decks are in phase the ticks line up into columns
through both rows; when they are not, they stagger by exactly as much as the decks are out. Every
fourth beat is drawn full height, because matching the tempo is not the same as matching the beat
the phrase turns on.

The platter turns at 33 1/3 rpm against the track position, so it is a readout and not
decoration: if it is crawling, the deck is crawling. Drag the middle of it to scratch, exactly
as if you had a hand on the record, and drag the outer ring to nudge the pitch without stopping
playback. The rim flashes on every beat, which is a second way to see two decks drifting apart
without reading the waveforms.

Key lock is the `Key` button on each deck. With it on, the tempo fader changes the speed and
leaves the pitch where the record put it; it steps out of the way while you have a hand on the
platter, because a time stretcher cannot follow a scratch and nobody expects a scratch to be in
key.

| Key | Action |
| --- | --- |
| Q / W | Left deck cue / play |
| O / P | Right deck cue / play |
| 1 to 8 | Fire the sampler pads |
| F11 | Full screen |

All but F11 can be changed, on the **Keyboard** tab behind the **Controller** button. Choose what a key
should do, press **Set key**, then the key, with Ctrl, Alt or Shift if you like. Left and right
mean whichever deck is on that side of the window; A to D mean that deck wherever it is. A key on a
fader or knob sets it to the level beside the list. Your keys are kept in `keyboard.json`, beside
`settings.json`, and use the same action names as the mapping files. They do nothing while you are
typing in a text box.

Cue follows the behaviour DJs expect. While the deck is stopped, pressing cue sets the cue
point and previews from it, and releasing returns and stops. While it is playing, pressing
cue drops straight back to the cue point and stops there.

At the end of each deck's row of hot cue pads, the arrows jump back or forward by whole beats, so a synced
deck stays in phase. The number between them is the size. Click it to step through 1, 2, 4, 8,
16 and 32 beats. A running loop moves with the jump. `Q` turns quantize on for that deck. With
it on, the cue point, a newly set hot cue, and loop in and out snap to the nearest beat instead
of landing where the click did. Quantize is remembered per deck.

When the detected grid is wrong, click the deck's BPM readout to edit it:

- **Tempo:** step it by 1, 0.1 or 0.01 BPM, or halve or double a track found at the wrong speed.
  The beat nearest the playhead stays where it is, and the grid stretches from there.
- **Phase:** Earlier and Later slide the whole grid by 5 ms, and Downbeat here makes the playhead
  the first beat of a bar.
- **Tap:** tap along with the beat. Four taps set the tempo, and every tap after that refines it.
  Stop for two seconds to start over. Tap also gives a grid to a track that has none.
- **Revert:** puts back the grid the track had when it was loaded.

Edits apply at once, so the waveform, sync, loops and automix all follow while the editor is
open. Each edit is saved with the track in the library, and a later analysis or rekordbox import
won't replace it. If the file itself changes, it gets a fresh analysis.

## Performance effects

The row of buttons under the hot cues works on that deck:

- **Brake** slows the deck to a stop in a second, with the pitch falling, the way a turntable does when the power is cut.
- **Spin** flings the record backwards at four times its speed and lets it die away over a second and a half.
- **Rev** plays backwards until you press it again.
- **Censor** plays backwards for as long as you hold it. The track keeps running underneath, so letting go lands where it would have reached.
- **Echo out** takes the track away and leaves its echo dying out, wherever the Echo knob is. Press it again to bring the track back. Loading a new track also turns it off.

With **Slip** on, Brake and Spin drop back in on time instead of stopping the deck, and Rev lands where the track would have reached when you turn it off. Pressing Play during a Brake or Spin puts the deck straight back at its tempo.

The two master units over the whole mix hold an echo, reverb or filter, a VST3 plugin, or one of these:

| Effect | First knob | Second knob |
| --- | --- | --- |
| Flanger | One sweep every 1 to 32 beats | Feedback |
| Phaser | One sweep every 1 to 32 beats | Depth |
| Gate | Chops the mix every 1/8 of a beat to 4 beats | How long it stays open in each cycle |
| Bitcrusher | Bits, from 16 down to 2 | How many samples it holds each value for |
| Stutter | Repeats the last 1/8 of a beat to 4 beats while on | How fast the repeats fade |

The gate and the sweeps follow the beat grid of the deck the room is hearing, so they land with the music whenever you switch them on.

## Keys

The readout at the end of the row under the hot cues is the key the deck is playing in now. The
buttons beside it move it a semitone at a time without changing the tempo, up to an octave either
way, and a number beside the key says how far it has been moved. A new track starts back at its own
key. With Key lock off, the tempo fader moves the pitch as well, and the readout follows it to the
nearest semitone.

Click the readout to match the deck that a sync would follow. It takes the shortest way to that key
or its relative, which has the same notes, so A minor already matches C major and doesn't move.

**Camelot** in the library toolbar shows keys as wheel numbers, 8A rather than Am, there and on the
decks, and is remembered. Click the Key column to sort by the wheel, with tracks that have no key last.

While a deck plays, the library shows what would mix with it. A key in bright green is the same key,
and pale green is its relative or a step round the wheel. The key it goes by is the one being played
after any shift, from the deck the room is hearing or, with every fader down, a playing deck.

## Stems

With a separator installed, **Stems** splits the track on a deck into drums, bass, other and vocals,
with a knob each. A track separated once keeps its stems, so the next time it loads they are already
there.

**Prepare stems** in the library's right-click menu separates a selection ahead of time, and the
playlist's right-click menu does a whole playlist. It works through them one at a time in the
background and only while no deck is playing, since separation takes every core the machine has. A deck
asking for its own track's stems goes first. Progress shows in the library's status line, and the same
menu cancels it. It stops by itself after three failures in a row or when the disk has under 5 GB free.
A track that would not separate is not tried again until the file changes, though pressing Stems on a
deck always tries again.

The four pads beside the knobs, **Inst**, **Acap**, **Drum** and **NoDr**, take out the vocals, keep only
the vocals, keep only the drums, or take out the drums. Click one to turn it on and again to turn it off.
They work on top of the knobs rather than moving them, so turning a pad off brings back what the knobs
were set to.

**FX** puts one effect on one stem: an echo, a reverb or a low pass on the vocals, say. Right-click it to
pick the stem, the effect and, for the echo, its length in beats; the knob above it is how much. The
effect hears the stem after its knob and pad, so taking the vocals out with a pad lets an echo on them
ring out.

## Auto gain

**Auto gain**, at the left of the crossfader, levels every track by its measured loudness, so they all
come in at about the same volume. It's off until you turn it on, and it's remembered. Tracks are
brought to -14 LUFS, by no more than 12 dB either way, and a quiet track is never lifted past its own
peak. The trim works on top of it, as it always did. Hover over a deck's title to see the track's
loudness and what auto gain does to it.

Loudness is measured as part of analysis. A track that was analysed before this existed is measured the
first time it loads, and kept from then on.

## Four decks

There are four decks, A to D, and two of them are on screen at a time. The button beside a
deck's clock swaps it for the one behind it, A for C on the left and B for D on the right, so
both visible decks stay wide enough to read a waveform on.

Each deck has its own mixer strip. The small box on the strip says which side of the crossfader
that channel answers to: A, B, or neither. C and D start on neither, which is how a third deck
is usually used, and any channel can be moved onto either side.

Q, W, O and P follow the side rather than the deck, so they keep meaning the deck on the left
and the deck on the right after a swap. Sync matches the nearest deck that is playing and has a
beat grid.

## Broadcasting

Press Stream in the bottom bar, fill in your server, and press Go live. OpenDJ encodes the master
output as Ogg Vorbis and sends it to any Icecast server, which covers Icecast itself, most
internet radio hosts, and the Icecast-compatible half of Shoutcast. The button counts up while
you are on air and the status bar says where to.

A dropped connection comes back on its own, waiting a little longer after each failure, and the
music in the room never stops while it does. If the network cannot keep up, the stream loses
those samples rather than the room losing audio, and the status bar says so.

Two honest limitations. Track titles do not show on an Ogg mount, because Icecast carries Ogg
metadata inside the stream and its title mechanism is for MP3 sources. And your listeners hear
you a few seconds late, which is true of every internet radio stream.

Your server password is stored in the settings file in clear text, as it is in every DJ
application. The dialog says so too.

YouTube, Twitch and Mixcloud are not supported yet. All three need an H.264 video track and will
not accept audio alone, so they need a different machine underneath: see
[ROADMAP.md](ROADMAP.md).

## The sampler

A row of eight pads under the browser holds short sounds, played over whatever the decks are
doing. Click an empty pad to load one, or drop a file onto it. Click a loaded pad to fire it,
shift-click to stop it, and right-click for Loop, Sync, Record from a deck, Stop and Clear. The
number keys 1 to 8 fire the same eight pads, unless you have given them something else to do.

There are four banks of eight. The Bank button under the heading puts the next bank on the pads.
A sound keeps playing when its bank is put away, and a dot on the button means one is still
playing in a bank that's not on show.

**Record from a deck** takes a sample straight from a track on a deck that has a beat grid. If
the deck is looping, it takes the loop; otherwise it takes 1, 2 or 4 bars from the beat at the
playhead. It's cut from the track itself rather than the deck's output, so it lands exactly on
the grid, without the EQ or effects. Each one is saved as a WAV in `OpenDJ/Samples` in your user
application data folder, so the pad comes back after a restart.

**Sync** makes a pad play at the tempo of the music rather than its own: the lowest-lettered
playing deck with a beat grid, at its pitch. Like a record, its pitch moves with its speed. A
sample recorded from a deck already knows its tempo. A loaded file over four seconds long has
its tempo detected, and shorter sounds are treated as one-shots with no tempo. A tempo half or
double the sample's own counts as the same beat, and a pad further out than half again either
way plays as recorded.

The knob beside them is the level of the whole sampler, and Cue sends it to the headphones as
well as the room, so a sound can be found before anybody else hears it.

OpenDJ picks the best audio backend it can find rather than the first one offered. On Windows
that means **Windows Audio (Low Latency Mode)** by default, with ASIO ahead of it when you have
built with the SDK, then shared or exclusive Windows Audio, and DirectSound last because it
cannot do low latency. On Linux it means JACK or PipeWire ahead of ALSA. It also asks a device sitting on a huge buffer for a smaller one. On a
plain Windows desktop that is the difference between 87 ms of output latency and 7 ms.

## The mic

Plug a mic into your interface, choose that input in Audio setup, and use the strip at the end of
the sampler row. On puts it on air. It is always off when OpenDJ opens, so a mic left in front of
the speakers cannot howl the moment the application starts. The knob is its level, and the bar
beside it shows what the mic hears even while it is off, so the level can be set before anybody
hears you.

Talkover drops the music by 10 dB while the mic is on, and brings it back over half a second when
you switch the mic off. Everywhere sends your voice to the speakers, the recording and the
stream. Stream only keeps it out of the speakers but still puts it in the recording and the
stream, for talking to listeners from a room with the speakers in it. The mic is not sent to the
headphones.

The `In 1-2` button picks which pair of the device's inputs the mic listens to. Click it to step
to the next pair. A mic is mono, so the two inputs of its pair are summed, and a mic on either
one arrives at full level.

## The aux input

Beside the mic is a second strip, Aux, for a stereo line laid over the mix: browser audio, system
audio, a phone, or a second player. It works like the mic, with On, a level, a meter, and
Everywhere or Stream only, but it keeps left and right apart and has no talkover. Talkover on the
mic ducks the aux along with the music. Like the mic, it is always off when OpenDJ opens.

The aux reads inputs 3 and 4 unless you pick another pair, so turn on four inputs in Audio setup:
the mic's pair and the aux's.

Browser or system audio needs an input to arrive on. Audio setup opens one input device at a time,
so it has to be the same device the mic is on:

- **Windows:** route the browser into a virtual cable such as VB-Cable or VoiceMeeter, and pick
  that as the input device. "Stereo Mix", where the sound driver offers it, also works, but it
  then carries everything the computer plays, including OpenDJ itself.
- **macOS:** BlackHole or Loopback do the same job.
- **Linux:** PipeWire and PulseAudio can offer a monitor of any output as an input.
- **Audio interfaces:** many have a loopback channel pair built in, which is the simplest way to
  get a mic and the computer's audio on one device.

## Karaoke

**Karaoke** opens a window with the lyrics of karaoke tracks in it, for the singer's screen or a
projector; double-click it to fill the screen. It reads CD+G, the format of karaoke discs, as it
comes in MP3+G pairs: the song, and a `.cdg` file with the same name beside it, such as
`Song.mp3` and `Song.cdg`. Load the song as usual; nothing else needs doing.

The lyrics follow the deck rather than a clock, so they stay with the song through a cue, a loop,
a scratch or a tempo change. With karaoke on more than one deck, the window shows the one that is
playing and loudest on the crossfader, so mixing into the next song brings its lyrics up with it.
Key shift moves a song into the singer's range, and the mic strip has talkover.

Not yet: MP3+G in zip files (unpack them first), karaoke in the RTMP broadcast, and video. To try
it without a karaoke disc, `scripts/make-karaoke.py` writes a `.cdg` from timed lines of text.

## Ableton Link

**Link**, along the bottom, shares tempo and beat with anything else on the same network that has
Ableton Link: Live, other DJ software, drum machines, apps on a phone. It is off until you press
it, and the number on the button is how many others are there.

- Move the tempo fader of the deck the room hears and everyone follows. When somebody else changes
  the tempo, every playing deck follows them.
- Alone, the beat is yours, and whoever joins lands on it. If others are already playing, the
  first track you start is brought to their tempo and beat, unless it would have to be stretched
  by more than 16%; then it plays at its own speed and nobody is moved.
- With no other deck to follow, **Sync** follows the session.

Your decks are kept on the beat by running them up to 1% fast or slow, which cannot be heard.
Start and stop are not shared. On a Mac, the system asks once whether OpenDJ may use the local
network.

## Lights

**Lights**, along the bottom, makes lights follow the music. It is off until you turn it on, and
there are two ways to use it.

**DMX** drives the lights from OpenDJ. Choose how they are connected:

| Through | What you need |
|---|---|
| Art-Net | A network node. **Find** looks for one, or type its address |
| sACN (E1.31) | A network node. Nothing to type, as long as the universe matches |
| USB Pro | Enttec's DMX USB Pro, or an interface that works the same way |

Then **Add** each light: the DMX address it is set to, and what its channels do, one letter each
in the order its manual gives them. `DRGBW` is a dimmer followed by red, green, blue and white;
`F` holds a channel fully open, and `-` leaves one at nothing. Four shows follow the deck the
room hears: a colour wash, a pulse on the beat, a chase, and one that follows the sound. **Early
by** tells slow lights sooner. Art-Net counts universes from 0 and sACN from 1.

**Lighting software** sends the beat to a program that runs the lights, over OS2L. It finds one
that announces itself, or QLC+ on the same computer; otherwise type its address. The eight
buttons press the buttons of the same name over there.

Keys and controllers can do all of this with `lights.blackout`, `lights.program`,
`lights.brightness`, `lights.button` and `lights.command`.

No light flashes more than three times a second, whatever the music or the decks are doing,
because faster flashing can set off seizures. There is no strobe.

## Turntables with control records

A deck can be played from a turntable with a control record, the kind Serato, Traktor and
others sell, through an audio interface with a phono input. In **Audio setup**, turn the
interface's inputs on and press **Control records...**. For each turntable choose its pair of
inputs and its speed, play the record forwards with the pitch at zero, and press **Calibrate**;
the scope should draw a ring. Then turn on **Vinyl**, there or with `deck.timecode_toggle` on a
key or a controller.

From then on the record moves the track: it plays, scratches, slows and stops as the record does,
and the deck's tempo is the record's. Lifting the needle from a playing record leaves the music
playing; the record picks it up again when the needle is back. Play, while the record is still,
plays on at its last tempo. The tempo fader, the jog wheel, sync and brakes leave a deck on a
record alone, and the **Vinyl** button on the deck hands it back to the fader.

Only relative mode so far: where the needle is dropped does not choose a place in the track. It
has been tested with signals made to behave like records, never with a turntable. Records that
should work have a steady tone of 1000, 1300 or 2000 Hz; Traktor's MK2 records do not yet.
`scripts/make-timecode.py` writes such a signal as a WAV, to play from a phone or a CDJ (key
lock off) instead of a record.

On Windows two turntables may need ASIO, since a WASAPI device often offers only one stereo
pair, and Windows' sound "enhancements" should be off for the inputs.

## Previewing ahead

**Preview** on a deck plays another part of its track in the headphones while the deck itself plays
on and the room hears nothing. Use it to check where a track breaks down, or how its outro sits
against the next one. Right-click the overview waveform to choose where; the purple line shows
where the headphones are. Without a choice it starts 32 beats ahead, or where you last previewed
that track.

With quantize on, the preview runs in step with the playing deck, so it can be heard against
whatever that deck is synced to. It follows the tempo fader, but not key lock, stems or loops.
While it runs it takes the place of that deck's cue in the headphones. Controllers and keys have
`deck.preview_toggle`, `deck.preview_forward` and `deck.preview_back`.

## Headphones on a stereo interface

Headphone cue normally lives on outputs 3 and 4, which a four channel interface such as the
DJ-202's has and a plain sound card does not. Audio setup offers a split instead: the master on
output 1 and the cue on output 2, both in mono, for use with a splitter cable. One half goes to
the speakers and the other to the headphones.

It is off unless you choose it, because a split puts a mono master into one speaker, and the
choice is remembered.

## What it remembers

The audio device you picked, the master and headphone levels, the crossfader curve and which
channels answer to it, the tempo fader ranges, which decks are on screen, your sampler pads,
the window's size and position, and where tracks from the Internet Archive go. They live in
`settings.json` beside the library database, as plain JSON you can edit.

The decks themselves are deliberately not restored, and neither are the channel faders. Starting
quiet, with nothing playing, is the only safe way for a DJ application to open.

## The library

Point OpenDJ at a folder with **Add folder** and it reads the tags of everything inside, which
takes seconds rather than minutes because it parses ID3 directly instead of opening a decoder
for every file. It then works through the collection in the background, at low priority, finding
the tempo and beat grid of each track and remembering it, so a track you load later is on the
deck immediately instead of being analysed again.

Search matches every word you type against the artist, title, album and path, so `boys noize
2007` narrows as you would expect. Click a column to sort, double-click a row to load it onto a
deck that is not playing, or drag it onto the deck you meant.

The database is a single SQLite file, in `~/.config/OpenDJ` on Linux. Deleting it costs you the
analysis, and the ratings, colours, hot cues and playlists kept in it.

### Bringing a collection along

**Import** reads what another program has made of your music:

| From | What comes along |
|---|---|
| rekordbox, from File > Export Collection in xml format | Tags, ratings, colours, comments, beat grids, hot cues with their names, playlists |
| iTunes or Music, from File > Library > Export Library | Tags, ratings, comments, playlists |
| Serato, from the `_Serato_` folder in your Music folder or on your music disk | Tags, colours, comments and crates. Beat grids and hot cues with their names, from MP3 and FLAC |

Only tracks that are on this computer come in. A field the other program has filled in wins over
the one here, one it has not does not wipe it, and a playlist whose name is taken is left out. A
beat grid that changes tempo is left to OpenDJ's analyser.

### A USB stick for Pioneer DJ players

**Export...** in the library writes a stick that a club's CDJs and XDJs read the way they read one
from rekordbox, with no computer in the booth. Choose the stick, then the whole library or some
playlists, and the players it has to work on. The export runs while you play, with its progress in
the library's status line, and the same button stops it.

The stick gets:

- the music, in `Contents/Artist/Album/`;
- the library, `PIONEER/rekordbox/export.pdb`, with the title, artist, album, genre, key, tempo,
  length, rating, colour, comment, date added and cover of every track, and the playlists. A
  playlist called "Techno / Peak time" is the playlist "Peak time" in a folder "Techno";
- for each track, a beat grid, its eight hot cues with their names and colours, and its waveforms:
  the blue ones every player draws and the coloured ones of the newer players.

**For** says which players. *Any player* covers everything that reads these sticks, back to the
CDJ-2000: FLAC and ALAC go as WAV, and anything above 48 kHz is brought down to it. *CDJ-3000,
CDJ-2000NXS2 or CDJ-TOUR1* keeps FLAC and ALAC, up to 96 kHz. MP3, AAC, WAV and AIFF that the
players can play are copied as they are, and formats no player reads, such as Ogg, always go as
WAV. MP3s are lined up for the players, which start most of them up to about 50 ms later than OpenDJ
does, so the grid and cues land on the same beats.

The stick should be FAT32 (MS-DOS on a Mac). Exporting again keeps tracks that have not changed and
removes what is no longer exported. OpenDJ only touches what it wrote, which it lists in
`PIONEER/opendj-export.json`, and refuses a stick rekordbox has exported to rather than overwrite
that library.

Not yet: the newer OneLibrary that the CDJ-3000X, XDJ-AZ, Opus Quad and Omnis-Duo read instead,
memory cues and saved loops, and the phrase analysis behind the CDJ-3000's song structure. The
format is rekordbox's, learnt from the open work of Deep Symmetry, rekordcrate, pyrekordbox and
others; sticks are checked by reading them back with rekordcrate and pyrekordbox, but no player
has read one yet.

### Ratings, colours, tags and covers

Right-click a track, or several, for **Rating** and **Colour**. **Edit tags** opens a window for
the title, artist, album, genre, key, comment and cover of one. Tags and covers go into the file
itself if it is MP3 or FLAC, so other programs see them too; the audio is not touched, and neither
is anything else in the file's tags, such as Serato's cues. Untick **Save in the music file too**
to keep tags in OpenDJ's library only. Ratings and colours are always kept there.

The cover of the track on a deck is on its platter: the one in an MP3 or FLAC, or a `cover.jpg`,
`folder.jpg` or `front.jpg` beside the track.

Tempo detection was checked against 60 tracks from a 13,000 track techno collection, and agrees
with Mixxx on 57 of them; [ROADMAP.md](ROADMAP.md) has the detail and the method.

### Music from the Internet Archive

The **Internet Archive** tab beside Library and Playlists searches the
[Internet Archive](https://archive.org)'s audio: netlabel releases, live recordings, old 78s,
anything people have given it. Type a few words and press Return. Pick an item to see its tracks
and its licence, then double-click a track, or press **Load**, to put it on a deck that is not
playing. **Download** only fetches it.

Fetched tracks are kept, in `Music/OpenDJ/Internet Archive` unless **Folder...** says somewhere
else, one folder per item. That folder joins the library the first time, so a track is analysed,
found by search and loaded from there like any other, with or without the network. A track
already there is not fetched again. Each arrives under a temporary name and takes its own only
once it is whole, so a lost connection never leaves half a track behind.

Of the copies the Archive keeps of a track, the one it was given is fetched when a deck can play
it, often FLAC, and otherwise its best MP3 or Ogg. Tracks longer than an hour are not offered,
since a deck cannot load them.

**Whether you may play a track to an audience is up to you.** **Only with a licence**, on by
default, shows only items that name one, such as Creative Commons; the licence is beside every
item, with a link to its text. Many forbid commercial use (NC), which rules out a paid gig, or
changes (ND), which may rule out mixing. An item that names no licence is marked so. The
Archive's own [terms](https://archive.org/about/terms.php) apply as well.

Nothing is sent to the Archive until you search. Then it is sent what you typed and which items
and tracks you open, with `OpenDJ` and its version as the program's name, as the Archive asks of
programs. If it asks for a pause, the tab says so rather than asking again.

The other services asked for in issue 31 are not here, and [ROADMAP.md](ROADMAP.md) says why.

## Recording a set

Press Record in the bottom bar. The master output goes to your music folder under OpenDJ,
named for the date and time, and the button turns red and counts up while it runs. Press it
again to stop.

Right-click Record for the format and the folder. 24-bit WAV is the default and 24-bit FLAC
holds the same audio in about half the space; MP3 is there for sending somebody the set, at
320, 256 or 192 kbps or LAME's variable V0. Nothing has to be installed for any of them.

Beside the audio you get a text file listing what you played and when, timed against the
recording rather than the clock. Whatever was already playing when you pressed Record is the
first entry.

If the disk cannot keep up, the recording loses those samples rather than the room losing
audio, and you are told: in the status bar while it happens, in the dialog when you stop, and
in the tracklist file, which is the one still there tomorrow.

## Controllers

Press Controller in the bottom bar to pick a MIDI device and a mapping, and to watch what the
hardware is actually sending. Every message is listed with the control it matched, or as
unmapped, which is how you check a mapping against real hardware or work out what an
unsupported controller sends.

Mappings are JSON files in `mappings/`, not code. Copy one, change the numbers, and your
controller works without rebuilding anything. A control with a mistake in it is skipped with a
warning shown in that panel, so one typo costs you one button rather than the whole device.

A recognised controller is opened automatically at startup. A controller nothing recognises starts
with no mapping, so pick one in that panel or teach it with Learn.

Mappings ship for these:

| Controller | Tried on the hardware |
| --- | --- |
| Roland DJ-202 | Yes |
| Pioneer DDJ-FLX4, DDJ-400, DDJ-SB3 | Not yet |
| Hercules DJControl Inpulse 200, Inpulse 300, Inpulse 500, Starlight | Not yet |
| Numark Mixtrack Platinum FX | Not yet |
| Denon MC4000 | Not yet |
| Reloop Mixage | Not yet |

All but the DJ-202 are translated from [Mixxx](https://mixxx.org)'s community mappings, with credit
in each file, and each file's description lists what it leaves out. If you own one, the monitor in the
Controller panel will show how close it is, and an issue saying so would help. Controllers that speak
HID rather than MIDI, such as Traktor's S2 and S4, are not supported.

To bring in another from Mixxx, add it to the table in `scripts/import-mixxx-mapping.py`.

**Learn** teaches a mapping from the hardware. With the controller open, choose an action, the deck
and slot if it uses them, press Learn, and press or move the control. A button is taken at once. A
fader or knob takes a moment longer, or whenever you stop moving it, since OpenDJ works out what kind
of control it is from what it sends: a plain or 14-bit position, a relative encoder, or pitch bend.
Hold Shift while you touch a control to learn it for the shifted layer.

Each learned control works straight away and is saved to your own copy of the mapping, in
`~/.local/share/opendj/mappings` on Linux or `OpenDJ/mappings` in your application data folder on
Windows and macOS. Your copy takes the place of a shipped mapping with the same name, and the shipped
file is never changed. Learning over a control that already does something replaces it, and Undo puts
back the last one. Delete your copy to go back to the shipped mapping. With no mapping chosen, the first
control you learn starts a new one named after the controller.

## Installing a release

Every release comes ready built for all of these systems:

- **Windows** (64-bit, 10 or 11): `OpenDJ-<version>-windows-x64.zip`. Unzip it anywhere and
  run `OpenDJ.exe`; nothing needs installing. The build is not code signed, so the first time
  Windows may say it protected the PC: choose **More info**, then **Run anyway**.
- **Fedora**: `opendj-<version>-1.fc<N>.x86_64.rpm`, built for the Fedora release in its name.
  Install it with `sudo dnf install ./opendj-*.rpm`, which brings in what it needs too.
- **macOS**, one image for each kind of Mac:
  - Apple Silicon (M1 and later), macOS 14 or newer: `OpenDJ-<version>-macos-arm64.dmg`. It
    separates stems on the Apple GPU, with ONNX Runtime inside the app, which needs macOS 14.
  - Intel, macOS 12.6 or newer: `OpenDJ-<version>-macos-x86_64.dmg`, without stems, because
    ONNX Runtime is no longer published for Intel Macs.

  Drag OpenDJ into Applications. The app is not signed with an Apple Developer ID or notarized,
  so macOS refuses it the first time: open it once, then in **System Settings → Privacy &
  Security** choose **Open Anyway** beside OpenDJ, and confirm.

The controller mappings are included. The MilkDrop presets and the stem separation model are
not; fetch them as described under [Building](#building) for your system.

Each package is made by one script, which builds in Release first:
`pwsh scripts/package-windows.ps1`, `scripts/package-fedora.sh` (on Fedora, or with
`--container` anywhere with Docker or Podman) and `scripts/package-macos.sh`. They leave their
files, with SHA-256 checksums, in `dist/`. For a release, the Mac images are made with
`scripts/package-macos.sh --arch arm64 --onnxruntime <dir>` and `--arch x86_64`, and the Fedora
package by the **package-fedora** workflow on GitHub: started by hand from the Actions tab, it
builds the RPM in a Fedora container, then installs it in a clean one and checks that it starts.

A release comes from `main`, and goes out for every system or not at all. Before tagging one,
build all four packages from the commit to be tagged; each script runs the tests and packs nothing
if one fails. Publish the release once every file is there. GitHub also builds and tests every push
on Windows, macOS, Fedora and Debian, so a problem on any of them should show long before that.

Nobody needs a machine of each kind for that. The **package-windows**, **package-macos** and
**package-fedora** workflows make the files on GitHub's, then unpack or install each one and check
that it starts. On [GitHub](https://github.com/s4turns/opendj/actions), choose one, then **Run workflow**. They build
`main`, or a tag or commit that is already on it, and refuse anything else; the files are at the
foot of the finished run. Starting one there takes write access. Anyone else can fork the repository, with all of its branches, turn Actions on
in the fork, and run them there.

## Building

You need a C++20 compiler, CMake 3.22 or newer, and git. JUCE and Catch2 are fetched into
`external/` at configure time, so the first configure needs a network connection and takes a
few minutes.

### Linux

One script covers Fedora, Debian and Arch. It installs the right packages for whichever
package manager it finds, then builds.

```
scripts/build.sh --deps     # install system dependencies, once
scripts/build.sh            # configure and build
scripts/build.sh --run      # and launch it
```

On **Fedora** the dependencies are:

```
sudo dnf install -y \
    gcc-c++ cmake ninja-build git pkgconf-pkg-config \
    alsa-lib-devel pipewire-jack-audio-connection-kit-devel sqlite-devel libcurl-devel \
    freetype-devel fontconfig-devel \
    libX11-devel libXext-devel libXinerama-devel \
    libXrandr-devel libXcursor-devel libXcomposite-devel \
    mesa-libGL-devel
```

Fedora 40 and newer route JACK through PipeWire, so the package above is the one to install
rather than `jack-audio-connection-kit-devel`; the two conflict. On an older release, or a
system deliberately running classic JACK, swap it for `jack-audio-connection-kit-devel`. The
build script picks whichever is available.

For low latency, run OpenDJ through JACK or PipeWire rather than plain ALSA, and pick that
device in Audio setup. PipeWire presents itself as a JACK server, so nothing extra is needed
on a stock Fedora desktop.

The MilkDrop visuals behind the Visuals button come with an idle preset and nothing else until
you fetch a library for them; `scripts/get-presets.sh` installs 14,575 of them. They are fetched
rather than shipped: see [ROADMAP.md](ROADMAP.md) for why.

### Windows

A fresh machine needs Visual Studio 2022 Build Tools (C++ workload) and git. Its bundled CMake
and Ninja are found and used automatically. `build.ps1` offers to install whatever is missing
through winget, or you can do it up front. The same script installs ffmpeg (with libx264), which
RTMP broadcasting needs at runtime, and the pieces for stem separation: Intel's OpenVINO runtime from winget and
the htdemucs model (about 105 MB, from Hugging Face, into `~/.local/share/opendj/models`). OpenDJ finds winget's
ffmpeg without a restart of the shell, and `build.ps1` finds OpenVINO and copies its DLLs next to the program.
On a machine with an NVIDIA card it also fetches ONNX Runtime, NVIDIA's CUDA and cuDNN libraries (about 2.2 GB)
and an ONNX copy of the model, so stems separate on the GPU, four times as fast as on the CPU; the Stems
button's tooltip says which device is in use.
Add `-SkipStems` to leave the stem pieces out:

```
pwsh scripts/setup-windows.ps1   # install requirements (-Check only looks)
```

```
pwsh scripts/build.ps1         # configure and build
pwsh scripts/build.ps1 -Test   # and run the tests
pwsh scripts/build.ps1 -Run    # and launch it
```

The MilkDrop visuals behind the Visuals button come with an idle preset and nothing else until
you fetch a library for them; `scripts/get-presets.ps1` installs 14,575 of them into
`%APPDATA%\OpenDJ`. They are fetched rather than shipped: see [ROADMAP.md](ROADMAP.md) for why.

### macOS (Apple Silicon first)

Use the separate macOS script; the Linux and Windows scripts are unchanged.
Install Xcode or Apple's Command Line Tools (`xcode-select --install`), which also provide git.
`--deps` installs CMake and Ninja through [Homebrew](https://brew.sh), so install that first, or
install CMake 3.22 or newer and Ninja yourself and skip `--deps`. Then:

```sh
scripts/build-macos.sh --deps                  # install CMake and Ninja with Homebrew
scripts/build-macos.sh --test                  # native build and tests
scripts/build-macos.sh --run track-a.wav       # native build and launch
scripts/build-macos.sh --arch universal --release  # Apple Silicon + Intel app
scripts/build-macos.sh --arch x86_64 --test     # Intel tests through Rosetta on Apple Silicon
```

The default is the hardware's native architecture, with a minimum macOS version
of 12.6. Use `--deployment-target VERSION` to change that minimum. Each architecture
and configuration has its own build and dependency directory under `build-macos/`.
The resulting app is at
`build-macos/<arch>/<configuration>/OpenDJ_artefacts/<configuration>/OpenDJ.app`;
copy the entire app bundle to run it elsewhere. The controller mapping is bundled
inside it. `--clean` removes only the selected architecture/configuration.

The script applies an ad-hoc signature for local development. Public downloads
still need Developer ID signing and notarization. Rosetta exercises the Intel
code but cannot establish Intel hardware audio performance or driver compatibility;
an Intel Mac tester or macOS Intel CI runner is still needed for those checks.
[Apple documents building and testing both architectures on Apple Silicon](https://developer.apple.com/documentation/apple-silicon/building-a-universal-macos-binary).

Stems are disabled by default;
`--openvino /path/to/runtime/cmake` enables an installed OpenVINO runtime with
libraries matching the requested architectures, and the HTDemucs model must also
be installed. `--onnxruntime /path/to/onnxruntime-osx-arm64-1.31.0` (an unpacked
[ONNX Runtime release](https://github.com/microsoft/onnxruntime/releases); recent
releases are for Apple Silicon only, so an Intel or universal build has no stems)
separates on the Apple GPU through Core ML instead. Put the model from this
project's `stem-model-onnx-1` release in `~/.local/share/opendj/models`: on a Mac
the three files `htdemucs_v4_coreml.onnx`, `htdemucs_v4_coreml.weights1` and
`htdemucs_v4_coreml.weights2`, which Core ML runs whole, or else `htdemucs_v4.onnx`,
which it runs in 25 pieces with the CPU between them, at half the speed and with
about 1 GB more memory (#59; `scripts/rewrite-htdemucs-for-coreml.py` makes the
first from the second). The runtime is copied into the app, and raises the app's
minimum macOS version to its own (14.0 for 1.31). On an A18 Pro MacBook with 8 GB
a minute of music separates in about 8 seconds with the Core ML model, and a
twelve minute track in about three minutes while four decks play.
Core ML compiles the model on first use, which takes up to a minute, and keeps the
result (about 600 MB) in `~/.cache/opendj/coreml`. For RTMP broadcasting, install ffmpeg with libx264 (`brew install ffmpeg`).
When ffmpeg lacks the optional `drawtext` filter, the static video card omits the title.
See `scripts/build-macos.sh --help` for all options.

The MilkDrop visuals behind the Visuals button are built on macOS too. They are drawn through an
offscreen CGL context, as Linux uses EGL and Windows WGL: Apple has deprecated OpenGL but still
ships it, on Apple Silicon and Intel alike. `scripts/get-presets.sh` puts the preset packs in
`~/Library/OpenDJ`, where the app looks for them.

### Any platform, by hand

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build --parallel
```

### ASIO on Windows

ASIO is off by default because Steinberg's SDK cannot be redistributed.

**The SDK is not a driver.** ASIO4ALL, FL Studio ASIO and whatever came with an audio interface
are drivers: they are what you play through. The SDK is a set of headers needed to build support
for any of them, and installing a driver does not put it on your machine. Download it from
steinberg.net, unpack it, and point the build at it once:

```
pwsh scripts/build.ps1 -Asio -AsioSdkPath C:/path/to/asiosdk
```

The path can be left off if the SDK is unpacked as `external/asiosdk`, in your Downloads folder,
or at `C:/SDKs/asiosdk`. By hand it is:

```
cmake -S . -B build -DOPENDJ_ENABLE_ASIO=ON -DOPENDJ_ASIO_SDK_PATH=C:/path/to/asiosdk
```

Without it the app uses Windows Audio in its low latency mode, which measured 7 ms of output
latency on a plain desktop and is genuinely usable. ASIO is still worth having for an interface
with a driver written for it.

## Running the tests

```
ctest --test-dir build --output-on-failure
```

## Roland DJ-202 notes

The DJ-202 is a two-deck controller with a built-in four-channel USB audio interface, which
maps directly onto OpenDJ's master-on-1-2 and cue-on-3-4 routing.

Mapped: play, cue, sync, key lock, headphone cue, the tempo faders, trim, all three EQ bands,
the filter, the channel faders, the crossfader, browse, load, shift, DECK to reach decks C and D,
FX1 and FX2 with the DEPTH knob as echo and reverb, the sampler row and its level, and the
platters in both scratch and nudge modes. Touching the metal top of a platter halts playback and
drives it from your hand at 33 1/3 rpm; moving the outer ring instead nudges the pitch and decays
back to the fader.

The pads follow the mode the DJ-202 is in, which it reports itself:

| Mode | Button | Pads |
|---|---|---|
| Hot cue | HOT CUE | Eight hot cues; shift clears one |
| Cue loop | SHIFT + HOT CUE | Held, two beats loop from the hot cue; an empty pad sets it first |
| Pitch play | HOT CUE twice | One hot cue at a pitch per pad. SHIFT + pad picks the cue, PARAM steps the range |
| Loop | LOOP | 1 to 4: loops of 1, 2, 4 and 8 beats. 5 to 8: loop in, out, exit, reloop |
| Roll | SHIFT + LOOP | 1 to 4: rolls of 1, 1/2, 1/4 and 1/8 of a beat while held |
| Sampler | SAMPLER | The eight sampler slots; shift stops one |
| Slicer | SHIFT + SAMPLER | Held, a pad repeats its beat of the eight around the playhead, and letting go lands in time |
| Slicer loop | SAMPLER twice | Those eight beats loop, and a pad jumps to its beat |

PARAM - and + beside the pads move a loop in the loop modes and jump four beats in the hot cue
modes; with shift they halve and double the loop, or the jump. All of it was pressed on a DJ-202.

Not mapped: the TR-S sequencer, which runs inside the DJ-202 and sends nothing for the computer
to follow, and FX3 and FX ON/TAP, which OpenDJ's mixer has nothing to send to.

Set the unit's USB mode to match your platform. On Windows use **Vendor** mode with Roland's
driver installed, which gives you ASIO. On Linux and on macOS use **Generic** mode, which is USB
class compliant and needs no driver; in Vendor mode, without Roland's driver, a Mac sees neither
its MIDI nor its audio. To change it, hold the right-hand **LOAD** while plugging the USB cable
in, until START/STOP blinks; press **pad 1 of the right deck**, turn the selector to Generic,
press **START/STOP**, then unplug it and plug it in again (Roland's manual, p. 15).

The control assignments were derived from Roland's MIDI implementation chart and cross
checked against the [Mixxx community mappings](https://github.com/mixxxdj/mixxx/wiki/Roland-Dj-202)
for the DJ-202 and the closely related DJ-505. Those mappings are GPLv2 or later and so are
compatible with this project; they are credited in the header of `mappings/roland-dj-202.json`.

## Licence

GPLv3 or later. See [LICENSE](LICENSE).

OpenDJ is not affiliated with, endorsed by, or derived from Atomix Productions, Roland
Corporation, or Serato. Product names are trademarks of their respective owners and are used
only to describe hardware and file compatibility.

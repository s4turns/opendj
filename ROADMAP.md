# OpenDJ roadmap

Where the project is and what to pick up next. Anything ticked has tests or a verified manual
check behind it, not just code that compiles. The suite is **868 test cases** on an Apple Silicon
Mac with stems and visuals built in (`opendj-tests --list-tests`); a few are platform specific, so
the count differs a little on Windows and Linux. GitHub builds and runs all of it on Windows, Fedora,
Debian and both kinds of Mac for every push. Anything touching audio is
tested by measuring the output, not by checking that the code ran. Open work is also tracked as
issues on [git.interdo.me](https://git.interdo.me/interdome/opendj/issues), and the numbers
below refer to those.

| Symbol | Meaning |
| :---: | --- |
| ✅ | Done and verified |
| 🚧 | Partly done, details below |
| ⬜ | Not started |

## Where it stands

Milestone 1 was a two deck core you could genuinely mix on. It is done, and so is everything
that was listed after it except video.

| # | Item | Status | Where it lives |
| :---: | --- | :---: | --- |
| 1 | Build system, GPLv3, CI | ✅ | `CMakeLists.txt`, `scripts/`, `.github/workflows/` |
| 2 | Audio device setup, master and cue routing | ✅ | `src/core/AudioEngine.*`, `src/core/OutputRouter.*` |
| 3 | Decks: load, play, pause, cue | ✅ | `src/core/Deck.*` |
| 4 | Tempo fader | ✅ | `src/core/Deck.*`, `src/ui/DeckComponent.*` |
| 5 | Key lock, so tempo does not shift pitch | ✅ | `Deck::renderStretched`, via Rubber Band |
| 6 | Mixer: fader, three-band EQ, crossfader, cue | ✅ | `src/core/Mixer.*` |
| 7 | Scrolling and overview waveforms, coloured and zoomable, and a strip lining the decks' beats up | ✅ | `src/ui/WaveformComponent.*`, `src/ui/BeatMatchComponent.*`, `src/ui/WaveformMath.h` |
| 8 | BPM detection and beat grid | ✅ | `src/analysis/TrackAnalyser.*` |
| 9 | Sync: tempo and beat phase | ✅ | `AudioEngine::syncDeck` |
| 10 | Turntable platters, mouse drivable | ✅ | `src/ui/PlatterComponent.*`, `src/ui/AngleMath.h` |
| 11 | Hot cues | ✅ | `Deck::hotCuePressed` and friends. Eight coloured pads per deck (click sets or jumps, right-click clears) and matching markers on both waveforms, `src/ui/HotCueColours.h`. Kept with the track in the library and back on the pads when it is loaded again (#24) |
| 12 | MIDI mapping engine, monitor, device picker, learn | ✅ | `src/control/`, `src/ui/MidiSetupComponent.*` |
| 13 | Roland DJ-202 mapping | ✅ | `mappings/roland-dj-202.json`, verified on hardware |
| 14 | Track browser and library database | ✅ | `src/library/`, `src/ui/BrowserComponent.*` |

| Beyond milestone 1 | Status | Where it lives |
| --- | :---: | --- |
| Four decks, A to D | ✅ | Four mixer strips, a crossfader assignment per channel, a swap button per side |
| Loops and loop rolls | ✅ | `Deck::setLoopBeats` and friends |
| Beat jump and quantize (#13) | ✅ | `Deck::beatJump`, `Deck::setQuantize`: jumps of 1 to 32 beats, cues and loops snapped to the grid |
| Beat grid editing and tap tempo (#14) | ✅ | `src/ui/BeatGridEditor.*`, behind each deck's BPM readout. Edits are kept with the track and outrank later analysis |
| Full screen (#41) | ✅ | F11, `MainComponent::keyPressed` |
| Slip mode | ✅ | `Deck::setSlipEnabled`, sharing the roll's shadow playhead |
| Key detection | ✅ | `src/analysis/KeyDetector.*`, in the browser's Key column |
| Auto gain | ✅ | `src/analysis/Loudness.*`, `Deck::setAutoGainEnabled`. BS.1770 loudness, kept with the track |
| Key shift and key match | ✅ | `Deck::setKeyShift`, `AudioEngine::matchDeckKey`, through the key lock stretcher |
| Effects: filter, echo, reverb | ✅ | `src/core/Mixer.*`, one knob each per channel |
| Master effects | ✅ | `src/core/MasterEffects.*`: two slots on the whole mix, each echo, reverb, filter, flanger, phaser, gate, bitcrusher or stutter with a wet level and two parameters |
| Brake, backspin, reverse, censor | ✅ | `Deck::brake` and friends, on a row of their own under the hot cues |
| Echo out | ✅ | `Mixer::setChannelEchoOut` |
| VST3 effect plugins | ✅ | `src/core/PluginHost.*`: scanned in the background, loaded into a master slot with its own window and two knobs mapped to its parameters |
| Sampler | ✅ | `src/core/Sampler.*`, `src/ui/SamplerComponent.*`: four banks of eight pads, recording from a deck, and tempo sync (#21) |
| Playlists | ✅ | `Library` playlist tables, `src/ui/PlaylistComponent.*`: built from the browser by selection or drag, reordered, renamed |
| Automix | ✅ | `src/core/AutoMix.*`, `AutoMixMath.h`: plays a playlist on decks A and B, loading ahead, matching tempo and beat, sweeping the crossfader. Key lock goes on for a deck whose tempo it changes |
| Smart crossfade | 🚧 | `src/core/MixPoints.*`: outro into intro, phrase on phrase, with a bass swap (#37). Checked against 20 real tracks' analyses, not yet listened to through a whole set. Vocals are kept apart where a separator is installed (#37): each track is separated while the one before plays, the mix moves to the nearest phrase, or the shorter fade, with fewest bars sung over each other, and the outgoing vocals make way for any that remain. Each phrase is read as intro, verse, chorus, breakdown or outro from its energy (and its vocals when separated). With no outro to mix from, the fade moves back rather than cut into a closing chorus. The incoming track is matched to the loudness of the outgoing one, within 6 dB |
| Mic input | 🚧 | `src/core/MicInput.*`, `src/ui/MicComponent.*`, with talkover and a stream-only switch. Tested by measuring the output; not yet tried with a real mic |
| Aux input (#46) | 🚧 | The same `MicInput` in stereo, on its own pair of inputs. Tested by measuring the output; not yet tried with a real source |
| Stem separation | ✅ | `src/analysis/StemSeparator.*`, `StemDsp.*`, a knob per stem |
| Stem pads, an effect on one stem, preparing ahead (#22) | 🚧 | `Deck::setStemFxEnabled` and friends, `src/ui/StemPrepareMenu.h`. Tested with hand-built stems and a stand-in separator; not yet run with a real separation model |
| MIDI learn (#19) | 🚧 | `src/control/MidiLearn.*`, in the Controller panel. Tested with messages fed in where a device delivers them; not yet on a controller |
| Ableton Link (#29) | 🚧 | `src/core/LinkSession.*`, `AudioEngine::updateLink`. Two engines find each other and keep tempo and beat over the network. Not yet tried with another application |
| Lights (#32) | 🚧 | `src/light/`, `src/ui/LightsComponent.*`. DMX over Art-Net, sACN and USB Pro, and OS2L. Not yet tried with real lights |
| Control records (#30) | 🚧 | `src/core/TimecodeTracker.*`, `TimecodeInput.*`, `Deck::processBlock`'s platter, `src/ui/TimecodeSetupComponent.*`. Relative mode only. Tested with synthesised records, not yet with a turntable |
| Sandbox preview (#26) | ✅ | `Deck::startPreview`, `Deck::renderPreview`: a second playhead on the cue bus alone. The master is the same to the sample with one running. Not yet heard on real headphones |
| Keyboard shortcuts of your own (#27) | ✅ | `src/control/KeyMap.*`, `src/ui/KeyboardSetupComponent.*`: any key on any action a button can do |
| Controllers beyond the DJ-202 (#4) | 🚧 | Ten mappings in `mappings/`, translated from Mixxx's by `scripts/import-mixxx-mapping.py`. Tested by reading them back, not yet on any of the hardware. See Controllers below |
| Library import (#23) | ✅ | `src/library/`: `RekordboxImport.*` with grids, hot cues, playlists, colours, ratings and comments; `ITunesImport.*` with ratings, comments and playlists; `SeratoImport.*` with crates, colours, grids and hot cues. Serato's format is undocumented and follows Mixxx's reading of it; not yet tried on a real Serato library |
| USB sticks for Pioneer DJ players (#67) | 🚧 | `src/library/PioneerDatabase.*` (export.pdb, byte for byte what rekordbox writes on an empty stick), `PioneerAnalysis.*` (grid, hot cues, waveforms, the analysis folders), `PioneerAudio.*` (what each player plays, MP3 start offsets, conversion), `PioneerExport.*`, `src/ui/StickExportComponent.*`. Read back with rekordcrate and pyrekordbox, written to a FAT32 image; not yet read by a player |
| Tag editor and cover art (#23) | ✅ | `src/library/TagWriter.*` and `CoverArt.*`, `src/ui/TagEditorComponent.*`. Written into MP3 and FLAC, whose audio and other tags are kept to the byte; other kinds are kept in the library |
| Stems on the GPU (#36, #59) | ✅ | `src/analysis/StemModel.*`: ONNX Runtime with CUDA on an NVIDIA card, OpenVINO on Intel graphics or the CPU. A five minute track takes 27 s on an RTX 4070 against 118 s on the CPU. On a Mac, Core ML on the GPU, with the model rewritten so that Core ML runs all of it: a minute of music in about 8 s on an A18 Pro. AMD cards, and NVIDIA ones on Linux, still separate on the CPU |
| Record the master output | ✅ | `src/core/SetRecorder.*`: WAV, FLAC or MP3, with a tracklist |
| Split output cue | ✅ | `src/core/OutputRouter.*`, headphones on a stereo interface |
| A device for each role (#66) | 🚧 | `src/core/DeviceEndpoint.*`, `DriftRing.h`, `src/ui/AudioRolesComponent.*`: the headphones, a booth, the mic and the aux each on the master device, a device of their own, or nowhere, kept in step with the master's clock. Tested with simulated devices and clocks, and for an hour with a DJ-202 as master beside the Mac's headphone jack; not yet used in a set |
| Aux from an application (#66) | 🚧 | `src/core/AppCapture*`: a browser or any other app on the aux. Heard on macOS (a Core Audio process tap). On Windows (process loopback) and Linux (JACK) built and tested only by CI, never heard |
| Settings that survive a restart | ✅ | `src/app/Settings.*` |
| Broadcasting to Icecast | ✅ | `src/stream/`, verified against a real Icecast 2.4.4 |
| Broadcasting to YouTube and Twitch | 🚧 | `src/stream/RtmpBroadcaster.*`, `RtmpConnection.*`. The loopback test against ffmpeg's own listener passes 20 runs in 20 on Linux and 5 in 5 on Windows; never tried against a real platform |
| MilkDrop visuals | ✅ | `src/visual/Visualizer.*`, `src/ui/VisualizerComponent.*`. projectM v4 on an offscreen context, in a window of its own and in the RTMP broadcast. EGL on Linux, WGL on Windows, CGL on macOS. `NowPlayingOverlay` draws the title and what is coming up over it for 15 seconds |
| Karaoke (#8) | ✅ | `src/visual/CdgTrack.*`, `src/ui/KaraokeComponent.*`: CD+G from MP3+G pairs, in a window of its own, following the deck. Checked picture for picture against FFmpeg; not yet with a real disc's rip |
| Video (#8) | ⬜ | Playing video files, as opposed to drawing visuals. Designed in "Video and karaoke" below, not started |

## What to pick up next

| Item | Notes |
| --- | --- |
| History and smart folders (#11) | The biggest gap left in the VirtualDJ comparison below. `tracks.last_played_at` exists but nothing writes it |
| Hands-on checks of recent work | Stem pads and stem FX with a real separation model, MIDI learn on a real controller, the new effects and key tools heard in a set, auto gain across a real collection, the aux input with a real source. All are tested by measurement; none has been used in anger |
| The controllers from Mixxx, on the hardware (#4) | None of the ten has been touched by anyone yet. Device name hints, tempo direction, platter feel and the lights all need someone with the controller |
| More controllers (#4) | The Numark Mixtrack Platinum FX, Pioneer DDJ-SB3 and Hercules Inpulse 500 are translated from their scripts. Next of the ones that live almost entirely in Mixxx's JavaScript: Numark Party Mix and DJ2GO2 Touch, Roland DJ-505, Denon MC7000. HID and bulk USB controllers, such as Traktor's S2 and S4, need a layer OpenDJ does not have |
| Arch | `scripts/build.sh` knows the Arch packages but has never been run there |
| A Pioneer stick in a player (#67) | Nobody has put an OpenDJ stick in a CDJ or XDJ yet. To check: that it browses and plays, the grid and cues against rekordbox's for the same track (MP3s especially), and the waveforms, whose colours are worked out here rather than measured against rekordbox's |
| OneLibrary for the newest Pioneer players | The CDJ-3000X, CDJ-1500X, XDJ-AZ, XDJ-AN, Opus Quad and Omnis-Duo read `exportLibrary.db` instead of export.pdb: SQLite encrypted with a key published by others. Memory cues, saved loops and phrase analysis (PSSI) are left too |
| Stems on any GPU on Windows and Linux (#68) | Today only NVIDIA (CUDA, Windows only in the usual build) and Intel graphics (OpenVINO) separate on the GPU; AMD cards, and NVIDIA ones on Linux, use the CPU. The likeliest route is ONNX Runtime's WebGPU plugin, prebuilt for D3D12 and Vulkan; ONNX Runtime's faster audio operations for htdemucs are merged but not yet released. Needs Windows and Linux machines with each kind of card to measure. See "Stems while decks play on a small Mac" below |
| Stems on a small Mac, by hand (#59) | The benchmark plays generated tones. A real set with stems prepared while playing on an 8 GB Mac, and the Neural Engine, which needs a half-precision model that has given wrong stems elsewhere, are not tried |
| macOS hardware coverage | Apple Silicon builds, tests and plays with CoreAudio. The DJ-202 works in its Generic USB mode, MIDI and audio both. Intel Macs build and pass the tests on GitHub's machines, but nobody has played on one; see Platforms below |
| Video (#8) | Designed in "Video and karaoke" below. Next is `PictureOutput`, which puts karaoke in the broadcast too, then measuring the MJPEG conversion before any video is played |
| A device for each role, by hand (#66) | An app heard on the aux on Windows 11 and on a PipeWire desktop; a booth on a real interface; headphones on a second device through a whole set. On the Mac a browser has been heard and an hour run without a click, and that is all |
| RTMP against a real YouTube or Twitch account | Verified so far only against ffmpeg's own loopback RTMP listener; the handshake has never reached an actual platform |

## Compared with VirtualDJ

The goal is that a VirtualDJ user can sit down at OpenDJ and already know how to use it. This is
what they would still reach for and not find, checked against the code rather than assumed. The
VirtualDJ column is a description of that product, not a measurement of it.

Some of it is partly there already: pitch bend through the jog wheel's nudge.

### Reached for in every set

| Missing | What VirtualDJ has | Where OpenDJ is |
| --- | --- | --- |
| History and smart folders (#11) | Playlists, virtual and filter folders, an automatic history of played tracks, a side list for lining up the next few | Playlists are done. No history: `tracks.last_played_at` exists but nothing writes it. No filter folders |
| Beat jump and quantize (#13) | Jumps of 1 to 32 beats; cues and loops snap to the grid | Done: beat jump of 1 to 32 beats that carries a running loop, and a quantize button per deck for the cue, hot cues and loop in and out. Jumping to a hot cue does not yet keep the phase |
| Beat grid editing (#14) | Adjust the BPM, move the downbeat, tap tempo | Done: an editor behind each deck's BPM readout, with tap tempo. Edits are kept with the track and outrank later analysis. No dynamic grids yet: one tempo for the whole track |
| More effects (#15) | Dozens, including flanger, phaser, gate, bitcrusher, brake, backspin, echo out and stutter, plus reverse and censor buttons | Done, all of those named: filter, echo and reverb per channel with an echo out, flanger, phaser, gate, bitcrusher and stutter as well in two master slots, which also take VST3 plugins, and brake, backspin, reverse and censor per deck. Not the dozens: the master slots are for what a set needs, and plugins are for the rest. Not heard in a real set yet |
| Key tools (#16) | Key shift in semitones, key match between decks, Camelot display, harmonic hints in the browser | Done: all four. Hints are colours on the Key column rather than a filter. Measured by counting the pitch that comes out on test tones; not yet heard on music |
| Auto gain (#17) | Tracks levelled by measured loudness | Done. Readings agree with ffmpeg's `ebur128` to within 0.05 LU on three test tracks, not yet tried across a real collection |
| Vocal-aware automix (#37) | Transitions that keep two vocals from overlapping | Vocals are kept apart, levels matched, and sections read from energy and vocals; not yet heard through a whole set. Sections come from energy, not from recognising repeated material, so a verse and a chorus of the same fullness look alike without stems |
| MIDI learn and more controllers (#19, #4) | Hundreds of controllers mapped out of the box, and a mapper that learns a control from the hardware | Learn is done, from the Controller panel, tested with messages fed in at the point a device delivers them and not yet on a controller. Eleven mappings ship: the DJ-202, written by hand, and ten translated from Mixxx, not yet tried on their hardware |

### Expected by regular users

| Missing | Notes |
| --- | --- |
| A deeper sampler (#21) | Done: four banks of eight pads, recording a sample from a deck (its loop or whole bars, on the grid), and pads synced to the music's tempo. Sync changes speed and pitch together; it does not yet start a sample on the beat |
| More from stems (#22) | Done: separating ahead of time from the library and playlists, four stem pads, and an echo, reverb or low pass on one stem. Tested with stems built by hand and a stand-in separator; no separation model has been run on this work |
| Library import and metadata (#23) | Done: rekordbox, iTunes and Music, and Serato; a tag editor; covers; ratings, colours and comments. Left: covers in M4A, and tags written into M4A, Ogg, WAV and AIFF |
| Sandbox (#26) | Done: Preview on each deck, in step with it when quantize is on. It does not go through key lock |
| Keyboard mapper (#27) | Done: the Keyboard tab behind the Controller button, saved in `keyboard.json` |
| Ableton Link (#29) | Done: tempo and beat, both ways. Tested between two engines over the network, not yet with Live or anything else |
| Timecode vinyl (#30) | Relative mode done: a control record moves the deck, with calibration, a scope and a meter. Left: absolute mode (the needle choosing the place), Traktor MK2 records, and trying it on a real turntable |

### Large, or not only up to us

| Missing | Notes |
| --- | --- |
| Video and karaoke (#8) | Karaoke from CD+G is done. Video is designed but not started; see "Video and karaoke" below |
| Streaming services (#31) | The Internet Archive is done: search, licences, and tracks fetched into a library folder. The rest are closed for now. Tidal needs DRM and partner access; Beatport and Beatsource are partner-only; SoundCloud's terms forbid mixing and its credentials cannot ship; Spotify forbids mixing outright; Apple Music only plays through MusicKit; Free Music Archive has no API. Audius could be next, but its terms allow keeping audio for one session only, and which of its tracks may be mixed is unclear. Jamendo needs a key per user |
| Lighting (#32) | Done: DMX over Art-Net, sACN and USB Pro with four shows, and the beat and buttons to lighting software over OS2L. Tested against the published packet formats and over a network connection, not yet with real lights |
| Everything around it (#33) | Split into one issue each, none started: a remote from a phone's browser (#51), JavaScript scripting for controllers and keys (#52), skins as colour themes and then layouts (#53), and syncing the library through a folder the DJ already syncs (#54). VST3 effects, also listed there, are done (#34) |

## Platforms

| Platform | Builds | Runs | Notes |
| --- | :---: | :---: | --- |
| Windows | ✅ | ✅ | MSVC 19.44. Windows Audio low latency mode by default, ASIO opt-in. Visuals on a WGL context, and in a broadcast through a named pipe. Built and tested on GitHub for every push, see below |
| Fedora | ✅ | ✅ | Fedora 44, GCC 16, on a DJ-202's own four channel interface through PipeWire's JACK |
| Debian and Ubuntu | ✅ | ⬜ | Builds and tests in CI; never run on a desktop |
| Arch | ⬜ | ⬜ | Packages known, untested |
| macOS Apple Silicon | ✅ | ✅ | Separate `scripts/build-macos.sh`, Apple Clang 21. Native app with CoreAudio; all 868 test cases pass with stems on Core ML and the visuals on CGL built in. `--metal` draws the window through JUCE's Metal layer, at 60 frames a second. The DJ-202 works in Generic USB mode, every pad mode pressed on it. The microphone remains unverified |
| macOS Intel | ✅ | 🚧 | An image of its own, without stems, since ONNX Runtime is no longer published for Intel Macs. GitHub builds it and runs the tests on its Intel Macs for every push; nobody has played on one yet |

## Rules worth knowing before changing the engine

| Rule | Why |
| --- | --- |
| Nothing in `src/core` includes a UI header | Keeps the engine testable without a display, and stops interface concerns leaking into audio code |
| The audio thread never allocates, locks or touches a file | Any of the three can stall a block and produce an audible dropout |
| Handing new data to the audio thread uses an atomic pointer swap | See `Deck::publish` and `Deck::cleanUp`. Copy that pattern rather than adding a mutex |
| Every input goes through `ActionDispatcher` | Mouse, keyboard and MIDI produce the same actions, so the interface and the controller cannot drift apart |
| Analysis results are immutable and shared by pointer | The interface can hold one as long as it likes without affecting the audio thread's lifetime rules |
| Anything touching audio gets a test that measures the output | That is what has caught the real bugs, including every one below |

---

# Design notes

Why things are the way they are, for whoever changes them next.

## Tempo detection

Checked against 60 tracks taken at random from a 13,000 track techno collection, with the BPM
Mixxx had already worked out as the comparison.

| Estimator | Agreed with Mixxx |
| --- | :---: |
| Autocorrelation peak alone | 44 / 60 |
| Pulse-train scoring and a tempo prior | **57 / 60** |

Nearly every failure of the first version was a ratio of exactly 4/3, such as 170.7 BPM reported
for a 128 BPM track, and it reported them at full confidence. Autocorrelation cannot tell a tempo
from three quarters of it, because the beat itself contaminates that lag. What fixed it:

- **A pulse train, not a correlation peak**, scored on its weakest quarter of pulses rather than
  the average. A train at 4/3 of the tempo hits a beat once every four pulses, and scoring the
  average lets hitting hard three times in twelve rescue it.
- **Aligned in windows of eight beats.** A rigid grid drifts off the beat over five minutes from
  the fraction of a frame the period is out by, and then scores the right tempo as a miss.
- **The bass band counts double**, because the kick is the beat, and **a tempo prior centred on
  130 BPM**, since nothing in the signal separates a tempo from half of it. Better one written
  assumption than the same guess spread through the search.
- **Confidence is the margin over the best rival that is not a rounding of the winner.** Median
  1.00 where it agrees with Mixxx, 0.73 where it does not, so the number is worth reading.

One of the three remaining disagreements is Mixxx reading 63 BPM for a track that is plainly 126.
To repeat the check, point the library at a folder, let it scan, and compare the `bpm` column.

## Key detection

Twelve pitch classes folded out of the spectrum, matched against the twenty-four
Krumhansl-Kessler profiles, and reported in the sharps-throughout spelling DJ software uses,
convertible to Camelot.

| Decision | Why |
| --- | --- |
| Only the middle two minutes are read | Intros and outros are usually just drums, which say nothing about key and pull the histogram towards noise. Reading a whole track costs five times as much and changes almost nothing |
| Bins more than 35 cents off a semitone do not vote | A bin between two semitones belongs to neither, and letting it vote smears the chromagram |
| Nothing below about C3 counts | Below that, semitones are closer together than the transform can resolve |
| Each frame is normalised before it is added | So a loud drop does not outvote the four quiet minutes that share its key |
| A key already in the tags wins | Detection fills a gap rather than overruling a person |

**Key shift** is the key lock stretcher with its pitch scale set, so a deck has one path that
changes pitch rather than two. It only stays in the path while there is a shift, or key lock has a
tempo to hide: at a shift of zero the output is bit for bit what it was.

| Decision | Why |
| --- | --- |
| The key a deck is "in" counts the shift and, with key lock off, the tempo | A deck six percent fast with no key lock is a semitone sharp, and matching what it was recorded in would clash |
| A match goes to the key or its relative, the shortest way | They have the same notes. Moving Am three semitones to reach C would change the sound of a track for nothing |
| A match works from the deck with no shift | So pressing it twice gives the same answer rather than adding to itself |
| It stays between -6 and +5 | Pitch is what a shift costs, so no shift goes further than half an octave |
| The hints go by the deck the room hears, then any that is playing | With the faders down, somebody is looking for the next record in the headphones, and that is when they are wanted most |
| Sorting the Key column happens in the browser | The library has the key as text, in whichever spelling it arrived in, and no text sorts in wheel order. The column looked sortable before this and sorted by artist |

A track the library had already analysed used to reach the deck with no key at all: `KnownTrack` had
no field for one, and skipping the tempo pass skipped key detection with it. It has one now, and a
key in the tags beats detection on a first load as well, which the table above already claimed.

The honest limitation is the relative major: it shares all seven notes with its minor, and a
progression touching neither leading tone is ambiguous to any method. Camelot notation is
forgiving here, since a key and its relative share a number and mix anyway.

## More from stems

Three things, built in this order because each leans on the last: pads, an effect on one stem, and
separating ahead of time. Measured with stems built by hand from tones, and a stand-in separator
script; no real model was available while this was written.

**Fixed on the way.** `retiredSeparations` was changed by three threads with no lock, and a separation
arriving as a track loaded could land on the new track; a mutex the audio thread never takes now covers
both. Stems were read to the mix's length, so a stale cache with shorter stems read past their end on
the audio thread; each is now read to its own. A new track also kept the last one's stem knobs.

| Decision | Why |
| --- | --- |
| A pad multiplies the knobs rather than moving them | Automix writes the vocal gain on every tick of a fade and puts it back afterwards. A pad that wrote the gain would be undone by it, or baked in |
| Mix and stems cross over in 5 ms, on the direct path and the stretcher's feed | Real stems do not sum exactly to the mix, and a pad crosses between the two |
| One effect on one stem per deck, fed before the stretcher | Under key lock the stems exist only on the way into the stretcher. A second stretcher per stem would double the cost and comb against the first |
| The effect adds to the dry signal | Nothing about the dry path changes, and with it off the output is bit for bit what it was |
| One queue for every separation | One separator, one worker. A deck's request goes first and stops a background job, which goes back in the queue |
| Background work only while no deck is playing | Separation takes every core, and a dropout in the room costs more than a track not ready yet |
| Written to a partial folder and renamed once checked | A killed separator used to leave a folder that loaded as stems. JUCE reports a killed child as having exited cleanly, so on Linux and macOS the separator is now started with `fork` and waited on directly |
| A failed track is not tried again until it changes, except by hand | Automix would otherwise spend minutes again on a track that will not separate. A person pressing the button is asking for another go |
| Free space comes through a probe tests can replace | The engine's tests used to skip on a nearly full temp folder, and so passed on one machine and skipped on another |

Not verified: a real separation model or `stemsep` with any of this, how long a native separation takes
to stop, Windows and macOS, and ThreadSanitizer. On Linux a killed OpenDJ takes its separator with it;
anything the separator itself started is not covered.

## Loudness and auto gain

`src/analysis/Loudness.*` is ITU-R BS.1770 as EBU R128 uses it: the K-weighting, 400 ms blocks
overlapping by 75%, an absolute gate at -70 LUFS and a relative one 10 LU under the result. The check is
the one EBU Tech 3341 sets, a stereo 997 Hz sine at -23 dBFS reading -23 LUFS to within a tenth, and
three synthetic tracks read within 0.05 LU of ffmpeg's `ebur128` filter.

| Decision | Why |
| --- | --- |
| A gain of its own, not a move of the trim | The trim is the DJ's. A controller's trim knob sends where it physically is, so anything written there would be taken back off by the next touch |
| Off to begin with | It changes how every track in somebody's set sounds |
| A target of -14 LUFS | Where a hot club master comes down and an old one comes up, and neither is pushed into the soft clip above 0.7 for being levelled. It is a named constant |
| Never lifted past its own peak | Being a little quiet is a smaller fault than distortion. A cut does not care |
| No bump to `analysisVersion` | That would send a whole collection back through tempo and key detection to learn one number. A track measures in one pass as it loads and the answer is kept. A file that changes forgets it |
| The peak is not kept | It is one pass over a track that has just been decoded, and not worth a column |
| Automix's level match counts both tracks' auto gain | It reads levels off the track, from before any gain. Without this a track lifted 6 dB by auto gain still looks 6 dB quiet, and gets the same 6 dB again |

## Key lock

Rubber Band, fetched by CMake and built from its single compilation unit so its Meson build is
never invoked. GPLv2 or later, so licence compatible.

`Deck::feedStretcher` reads the track at its recorded speed and lets the time ratio carry the
tempo. The stretcher is built in `prepare`, so the audio thread never allocates one. It is
bypassed while scratching, and at exactly the recorded speed, where it would be a delay line
that appears and disappears with the fader.

Five tests in `tests/Deck_test.cpp` count zero crossings to measure the pitch that actually came
out, rather than checking that the code ran.

## Loops and rolls

Beat-locked loops per deck: lengths from half a beat to sixteen, halve and double, loop in and
out by hand, and a toggle. Clicking a length sets a loop; holding the same button rolls instead.

| Decision | Why |
| --- | --- |
| An automatic loop starts on the beat *behind* the playhead | Snapping to the nearest beat lets a loop start a fraction late, and then it is late for every bar it plays. That is the mistake the button exists to prevent |
| Loop bounds are computed on the message thread | They need the beat grid, which lives behind a shared pointer, and taking a reference count is not a realtime operation. The audio thread sees two plain numbers |
| The wrap uses a modulo, not subtract-until-inside | A very short loop could otherwise want hundreds of iterations in one block |
| Loops are honoured on the stretcher's feed head too | With key lock on, that head chooses the audio. Wrapping only the audible head would show a loop while playing straight through |
| A hand on the platter suspends the loop | Direct manipulation should never be fenced in by something set earlier |
| A roll clears its own loop when it ends | It was the roll's doing; leaving it on would silently trap the deck |

A roll differs from a loop in the one way that matters: underneath it the track keeps running, so
letting go drops you where the music got to. That is the shadow playhead in `Deck::processBlock`,
and slip mode shares it.

## Four decks

Decks A to D with a strip each, two on screen at a time. The button beside a deck's clock swaps
it for the one behind it: A for C on the left, B for D on the right.

| Decision | Why |
| --- | --- |
| Two decks on screen, not four | Four side by side leaves each too narrow to read a waveform on, and reading the waveform is what a deck is for |
| The crossfader is assignable per channel | With four channels, A and B are no longer the only answers. C and D default to running past it, which is how a third deck is nearly always used |
| Sync follows the nearest playing deck with a grid | With two decks "the other one" needed no definition. With four it is the whole feature |
| Q, W, O and P follow the side, not the deck | So the keys keep meaning left and right after a swap. A cue key held across a swap is released against the deck it was pressed on |

It shipped with decks C and D silent. See **What running it turned up**.

## Mixer and effects

The three band EQ is a Linkwitz-Riley crossover rather than stacked shelves, so a band at zero
is a true kill and the bands sum back flat at unity. Every gain is smoothed, so nothing clicks
even when a controller sends coarse steps. The master soft clips above 0.7 rather than applying
`tanh` everywhere, which used to cost about 8% of unity gain.

**Filter**: one knob per channel, centred and doing nothing there, a low pass sweeping down and
a high pass sweeping up. Both filters run at all times, transparent at their ends, so the knob
never switches type mid-signal and clicks.

**Echo**: one knob plus a length in beats. Turning it up raises wet level and feedback together,
which is how a DJ echo is used.

| Decision | Why |
| --- | --- |
| The delay is fed even at zero wet | So turning the knob up brings in repeats of what just played, not silence then a burst once the line fills |
| The length is smoothed, not stepped | Changing beat division sweeps the repeats the way a tape delay does, which is the effect people reach for |
| Feedback is capped below one | A mixer that can be left self-oscillating will be |
| The engine sets the time, not the mixer | Tempo lives on the deck, and the mixer has no idea decks exist. No beat grid falls back to half a second, a musical guess rather than a silent failure |

**Reverb**: one knob, under the echo.

| Decision | Why |
| --- | --- |
| It runs at full wet into its own buffer | The knob is then a gain on that buffer: it cannot click, and turning it down leaves a tail ringing instead of cutting it mid-decay |
| A block at a time, not a sample | `juce::Reverb` is written that way, so the strip is built per sample into a shaped buffer, reverberated, then mixed in the final pass |
| The room is fixed and fairly large | A DJ reverb is one gesture, not a plugin |

The chain is EQ, then filter, then echo, then reverb, which is the order a send chain has on
hardware: repeats fall into the room.

The tests measure output. For the echo, a click goes in and the level is sampled where each
repeat is due and halfway between: loud on the beat and quiet between is what the right delay
length means, and neither half alone would show it.

**Binding echo and reverb to the DJ-202's FX section.** The mixer has two independent effects,
each with its own permanent knob. The hardware has one shared DEPTH knob behind three FX-select
buttons, because it was built around a single onboard effects unit rather than two always-on
sends. What a DJ actually gets: FX1 arms echo and FX2 arms reverb, both lighting up to show which
one is currently armed; the DEPTH knob then always turns whichever of the two was armed last,
echo by default. FX3 and FX ON/TAP are recognised by the mapping but sent nowhere, because there
is no third effect for FX3 to mean and no separate bypass state for ON/TAP to flip: the knob
already turns an effect off at zero.

| Decision | Why |
| --- | --- |
| `mixer.fx_select` only changes which effect the knob reaches | It never touches the mixer itself, so pressing FX1 or FX2 cannot itself change a level, only where the next knob turn lands |
| The selection lives in `ActionDispatcher`, one small integer per channel, alongside `shiftHeld` and `tempoRangePercent` | It is exactly that kind of state: not audio, not persisted, read by the next action rather than stored on a deck or the mixer |
| Binding only CC 0x00 of the DEPTH knob | Measured on real hardware: the knob broadcasts the same value on 0x00, 0x01 and 0x02 at once, so binding all three would write the mapping three times for one hand movement |
| FX3 and FX ON/TAP left unmapped | OpenDJ has two effects, not three, and a continuous knob already has an off position; inventing a use for either button would be design bolted onto a limitation the hardware does not actually have on this engine |

**Brake, backspin, reverse and censor** are the deck's, not the mixer's, because they move the
playhead. Everything else in this section changes the sound of a track that keeps its place.

| Decision | Why |
| --- | --- |
| The rate walks to zero a sample at a time | A step a block is heard as the pitch moving in stairs |
| The level falls over the last 100 ms of a brake or backspin | A rate near zero is far below anything a speaker can play, so all that is left to hear is the thump of the signal stopping wherever it was |
| The level is then left at zero rather than faded out | The ordinary fade-out renders at the tempo, which at the end of a brake is a chirp. Running off the front in reverse is the same |
| Key lock steps aside for all four | A stretcher cannot run backwards, and the falling pitch is what a brake is |
| With slip on, a brake or backspin drops back in on time rather than stopping | Stopping the deck is what they do because nothing else is running. With the music running underneath, landing on it is what slip already means |
| Censor always uses the shadow playhead, whatever slip says | Landing back on time is what a censor is for |
| Only these landings fade, over 5 ms either side | Landing is a jump to another part of the waveform, and a censor is the one effect that exists to be clean. Rolls and slip landed with a hard jump before these came along and still do |

Landing used to arrive one block late for everything that uses the shadow playhead: it had not
been moved for the block in which the landing happened. At 512 samples that is 10.7 ms.

**Echo out** cuts the channel before the delay, so nothing new goes in, and raises the wet level and
feedback to at least 0.85 and 0.7. It never lowers them from where the knob is. With it off the path
is bit for bit what it was, which the existing unity tests hold it to.

**The master slots** gained five effects. `Type` keeps its numbers, since a mapping can name one in
`master_fx.type`, and settings name them in words; `menuOrder` is what the menu and `stepType` follow,
so Plugin stays last.

| Decision | Why |
| --- | --- |
| A beat clock in `MasterEffects`, sent the position by the engine's timer | A gate that starts wherever the button was pressed is out of time with the music. The timer is every 500 ms, so the clock runs on its own between visits |
| A small difference eased out, a large one jumped to | A sliver is jitter between two threads, and must never be heard. Over a quarter of a beat is a seek, and the effect should be where the music now is |
| The clock wraps at 64 beats | Every division fits a whole number of times, so wrapping never moves a gate or a sweep |
| The stutter repeats what has just played | Recording the next slice would answer a slice late, and it is a button pressed in time |
| Its ring stops being written while a slice is held | A long hold could otherwise overwrite what it is playing. It is four seconds, allocated in `prepare` |
| Flanger and phaser feedback stops at 0.7, mixed half and half | Deep enough for the notches to be heard, and a test holds both under 2.0 for ten seconds of tone at full feedback |

## Waveforms

Each deck draws the same analysis twice: a detail view that scrolls past a stationary playhead
with the beat grid over it, and an overview of the whole track underneath. Both are coloured by
frequency, so the shape of a record can be read before it is heard.

The colour comes from three band energies stored on every waveform bucket alongside the minimum,
maximum and RMS that were already there. They are measured once, on a single pass over the
audio that serves both waveforms at once, by a Linkwitz-Riley crossover split at the same two
frequencies the mixer's EQ uses.

| Decision | Why |
| --- | --- |
| The bands are the mixer's own crossovers, 300 Hz and 3 kHz, shared from `Mixer` rather than chosen again | A waveform whose red does not mean what the Low knob reaches would be worse than no colour at all. Turning a band down and watching exactly that colour leave the waveform is the point |
| A crossover filter, not the tempo pass's FFT | The FFT runs at a 1024 point frame every 256 samples and would have to be interpolated onto 2 ms buckets. A filter is sample accurate by construction, and the bucket boundaries stay where the minimum and maximum already put them |
| One pass over the audio fills both waveforms | The filtering is the expensive part and the bucketing is nearly free, so running it once per resolution would have doubled the cost for nothing |
| A running total per bucket rather than an array of them | The pass walks the track in order, so only the bucket it is inside needs a total. A sixty minute track has about 1.6 million detail buckets, and three sums each would have cost 40 MB to avoid arithmetic that is already free |
| Nothing is cached, and `analysisVersion` is not bumped | Waveform peaks were never written to the library; only the tempo and key are. The extra pass is the one cost a track that has been analysed before now pays, and it is small beside the decode it already does |
| Each column's three bands are read against the largest of the three | Bass alone is red, bass and midrange yellow, a broad mix orange, a hi-hat pattern blue. How loud the passage is already sits in the height of the bar and does not need saying twice |
| Not against each band's own loudest moment in the track | Tried, and worse. A record's midrange sits near its own peak almost all the time while its bass and treble only touch theirs on a hit, so every track came out the same shade of green |
| The played part keeps its colour, desaturated and dimmed | It is the same music. A flat second colour behind the playhead threw away everything the colouring had just said |

The scrolling view zooms, on a fixed ladder from half a second either side of the playhead out to
twenty-four. The wheel over the waveform moves it a rung at a time, `deck.waveform_zoom` does the
same from a controller, and the level is kept in `settings.json`. The arithmetic is in
`src/ui/WaveformMath.h`, header only and tested on its own, the same bargain `AngleMath.h` makes
for the platters.

| Decision | Why |
| --- | --- |
| Fixed rungs rather than a continuous zoom | The view can be put back exactly where it was, and two decks can be trusted to be at the same scale without anyone checking |
| One zoom for every deck, not one each | Two waveforms side by side are there to be compared. Two scales make that harder, and nobody has ever wanted to argue with a second number to find out why one deck looks busier than the other |
| A pixel reduces over its own span instead of sampling one bucket | Reading one 2 ms bucket per pixel already threw away six in every seven at the old fixed width, and turned into noise the moment it could be zoomed out. Extremes for the outline, averages for the colour: one loud sample should reach the top of the bar without deciding what colour the pixel is |
| The overview's coarser buckets take over once a pixel is wider than one | Below that they would lose detail the fine set still has; above it they say the same thing for a fraction of the reads. It cannot be a constant, because the overview is a fixed number of buckets and one covers ten times as much of a five minute track as of a thirty second one |
| The beat grid disappears below two pixels a beat | A grid that cannot be counted only hides the waveform. It also bounds a loop that was unbounded in span, and would otherwise have walked thousands of beats a frame at the wide end |
| Wheel movement is gathered up before it counts as a rung | A trackpad sends fractions of a notch, and without this the view either did nothing or crossed the whole ladder under a thumb |
| The value is remembered, and snapped to a rung when read | It is a view preference like the tempo fader ranges, which are already kept. A number typed into the file by hand gives the nearest view that exists rather than nothing |
| The columns are drawn once into images, which a scrolling view moves (#48) | Drawn a column at a time every frame, each was a call of its own, and on a Mac every call is recorded and played back on the message thread: most of the window's cost. Now a frame of waveform is two image draws, one for the part already played |
| The images are drawn at full opacity whatever was drawn before | An image is drawn at the opacity of the colour set last. In the scrolling view that was a beat line's, see-through and less so for a bar line, so the waveform dimmed and brightened on every beat |

Across the top of the window, above both decks, `BeatMatchComponent` draws a row per deck on one
time axis: a tick per beat, the downbeat full height, and one playhead down the middle. In phase
the two rows put their ticks in the same columns and read as lines through both. Out of phase
they stagger, and the stagger is the error.

| Decision | Why |
| --- | --- |
| Beats are placed in the time a listener is in, not in track time | The waveform draws a track, so track seconds are right there. This draws whether two decks land together as heard, which is a different question: a deck pulled by its tempo fader has to space its beats out to match, and two records cut at different tempos played at the same one have to agree |
| One axis across the whole window, not a row inside each deck | The comparison is the feature. Split across two panels with a mixer between them there is nothing to line anything up against |
| A fixed thirty-six pixel row | The same bargain the sampler row makes. Eight beats need the same height whatever else is on screen, and it is cheaper taken from the browser than from a waveform |
| Four beats either side, averaged over the decks that have a tempo | The strip always shows about eight beats however fast the decks run, and a strip holding two nearly matched decks does not jump about depending on which is fractionally faster |
| A deck with no tempo gets an empty row and a dimmed letter | A made up grid would be worse than no grid: it would look like something to line up against |
| The downbeat is drawn full height | Matching tempo is not the same as matching the one beat in four the phrase turns on, and the second is the one that is easy to get wrong |
| It holds no state and asks the decks afresh every frame | It is a readout, on the shell's timer like every other view, so there is nothing in it that can disagree with the engine |

## Sampler

Eight slots of short sounds triggered over whatever the decks are doing. Load by clicking an
empty pad, dropping a file on it, or the pad menu. The number row fires the eight pads.

| Decision | Why |
| --- | --- |
| It joins the master after the mixer | A sample is laid over the mix, not mixed into it. Through a channel it would sit behind the crossfader, where a stab is useless |
| A slot is a decoded buffer, swapped in atomically | The decks' handover, so loading a pad mid-set cannot stall the audio thread |
| Triggering restarts rather than queues, and the envelope carries across | Retriggering is the point. Tapping fast must not chop the tail of each tap |
| Four millisecond fades on every start and stop | Long enough to swallow the step of a sound cut mid waveform, short enough that a stab still sounds like one |
| The decks' interpolator, not a cheaper one | A 44.1 kHz sample out of a 48 kHz device is being resampled whether anyone thinks of it that way, and aliasing inaudible on its own is audible over a mix |
| Sixty seconds is the limit | Anything longer is a track, and the answer is a deck |

Sixteen tests, including a 44.1 kHz sound playing for its own length out of a 48 kHz device
rather than eight per cent fast.

## Mic input

A mic from the device's inputs, laid over the mix after the sampler. Up to eight inputs are
enabled in Audio setup; the strip at the end of the sampler row turns the mic on, sets its level,
meters it, picks its input pair, and holds the talkover and routing switches. A controller reaches
it through `mic.toggle`, `mic.gain` and `mic.talkover`.

An aux line (#46) sits beside it: the same `MicInput` class in stereo, reading its own pair (3 and
4 by default), with no talkover. It is processed before the mic, so talkover ducks it. When both
are kept out of the speakers, the aux builds the recording mix and the mic adds itself to it.
Controllers use `aux.toggle` and `aux.gain`.

| Decision | Why |
| --- | --- |
| Never on at launch, and whether it was on is not saved | An open mic in front of speakers howls, and nobody should get that from opening the application |
| It joins after the mixer and the sampler | No fader or crossfader should be able to take a voice away |
| Stream only builds a second mix, rather than taking the voice back out of the speakers | The recorder and both broadcasters read that mix and the speakers get the ducked music alone. With the mic off and talkover let go, the second mix is not built at all |
| Talkover is 10 dB, in 50 ms, back over half a second | Enough for a voice to sit on the music without stopping it, and slow enough coming back that a pause between sentences does not pump it |
| Two inputs are summed, not averaged | A mic is mono and inputs are offered in pairs, so a mic in either half of a pair arrives at full level |
| Its own soft clip above 0.9, only where a voice is added | The mixer rounds off above 0.7 before the mic arrives. Shaping the music a second time would cost it level, and a shout still has to be rounded off rather than torn |
| Inputs are copied before the outputs are cleared | In case a backend hands over input and output channels that share memory. A test points the mic at the engine's own output to prove it is still heard |
| The device search stays output-only | Opening inputs on every device it tries adds failure points and, on Windows, microphone permission prompts. The input is chosen once in Audio setup and kept with the device |
| Not sent to the headphones | A voice heard back a few milliseconds late is distracting, and the room and the stream are where it matters |

## Output routing and the cue bus

`src/core/OutputRouter.*` holds the rules, out of the device callback and testable on its own.

| Mode | Master | Cue |
| --- | --- | --- |
| Separate outputs | 1 and 2, stereo | 3 and 4, stereo, when the device has them |
| Split output | 1, mono | 2, mono |

A split is the trick that predates DJ interfaces: one stereo output, a splitter cable, one half
to the speakers and the other to the headphones. It costs stereo in both, and it is the only way
to pre-listen on a plain sound card, where the cue bus previously had nowhere to go at all.

| Decision | Why |
| --- | --- |
| Split is never the default | It puts a mono master into one speaker. It is a choice in Audio setup, and it is remembered |
| A split uses only outputs 1 and 2, whatever else the device has | A split is a statement about a cable, not about the hardware |
| Mono is the average of both sides, not their sum | A loud stereo mix would clip on the way down otherwise |
| Fewer than four outputs on separate pairs drops the cue | Putting it anywhere else would send the headphone feed to the room |
| The mode is applied before the device opens | So the first block is routed correctly and the startup line tells the truth |

Eleven tests: both modes against one, two and four outputs, inactive channels skipped, an
oversized block trimmed, and canaries proving nothing is written past the block.

## A device for each role

The master device is the one chosen on Audio setup's Device page. Its callback runs the engine, and
nothing about its timing changes. Since #66 the headphones, a booth, the mic and the aux each have a
place on the Roles page: on the master device, as before, on a device of their own, or nowhere.

A role on a device of its own is a `DeviceEndpoint`: its own `juce::AudioIODevice`, opened directly
and joined to the engine by a `DriftRing`. The master callback writes the headphones and the booth
into their rings and reads the mic and the aux from theirs. The other device's callback does the
other half. Two devices never share a clock, so the ring is read through a resampler whose ratio is
steered by how full the ring is. Over an hour two clocks 0.1% apart would otherwise be 3.6 seconds
apart, or click every time the ring ran dry.

| Decision | Why |
| --- | --- |
| The master is never held up by another device | A device that stops calling back or goes away leaves its ring to fill or run dry. The master writes or reads silence and carries on, to the sample the same as without it, and a test holds it to that |
| The steering is a slow control loop on the ring's level | Critically damped at 0.1 rad/s, within ±0.5%. The level is read with each side's callback time, so two block lengths that nearly agree do not alias into a sawtooth the loop chases |
| The ring starts 5 ms deep and grows 2 ms with each underrun, to 40 ms | As little latency as the two devices allow, found by running rather than guessed |
| Opened at the master's rate when the device offers it | The resampler then has only drift to take up, not a rate change as well |
| A device missing at launch, or unplugged, stays the choice | It is tried again every two seconds and comes back by itself. The row says it is waiting, and nothing else complains: a DJ who unplugs headphones mid-set does not want a dialog |
| The master device cannot be chosen again as another role's device | A bus for the master device belongs on it, through the output mode or a pair of its outputs |
| The booth is a copy of the master with a level and a delay of up to 50 ms | Enough to line it up with the main speakers' sound arriving from across a room. The headphones have the same delay for a device that plays ahead of the master |
| A booth on the master device never takes the headphones' pair | The row says so instead, and a booth newly put there goes past them when the device has room |

### An application on the aux

The aux can hear another application, a browser tab say, as if it were a device of two inputs.
`src/core/AppCapture.*` makes each system's way in into a `juce::AudioIODevice`, so the endpoint
carries an app the way it carries a device, drift and all.

| System | How | Worth knowing |
| --- | --- | --- |
| macOS 14.4 and later | A Core Audio process tap on the app and every helper it is responsible for, read through a private aggregate device | macOS asks once for permission to record system audio, and until it is given the tap hears silence rather than failing, so the row says where to allow it |
| Windows 11 | WASAPI process loopback of the program's whole process tree, since a browser plays from a child process | Opened at the master's rate, which Windows converts to |
| Linux | JACK, which on PipeWire is every application's sound: the app's output ports are connected to two inputs of OpenDJ's own client, "OpenDJ aux" | libjack is loaded at run time, so nothing new is needed to build. The server is never started from here |

| Decision | Why |
| --- | --- |
| An app is chosen by an id that outlives the process | A bundle id on macOS, the program file's name on Windows, the JACK client name on Linux. A browser closed and opened again is heard again |
| An app that is not running does not open, and is tried again | macOS runs nothing for a tap of no processes, so a device that opened would never call back |
| "Every other application" is offered as well | Everything the computer plays except OpenDJ, for whatever is not one app |
| OpenDJ never hears itself | On Linux the master device can be a JACK client too. Heard on the aux, it would come straight back into the master |
| Quiet apps still keep the clock | Windows hands over nothing while an app is quiet. The capture hands over as much silence as time has gone by, so the endpoint does not count it lost |
| Which processes are one app is plain code | Grouping by owner, walking a process tree and reading JACK's port names are tested on every system, even where the capture itself cannot be |

## Broadcasting

The master output to an Icecast server, encoded as Ogg Vorbis, while you play. The same tap the
recorder uses, so listeners hear exactly what the room hears.

It needed **no new dependencies**. JUCE already bundles a Vorbis encoder in
`juce_audio_formats/codecs/oggvorbis` and a socket in `juce_core/network`, which between them
are the whole job.

| Decision | Why |
| --- | --- |
| The encoder writes to a socket through an `OutputStream` | That is the seam JUCE's Ogg writer already has. Encoding, buffering and the background thread come from `ThreadedWriter` unchanged, exactly as the recorder gets them |
| A full FIFO drops samples rather than blocking | The same bargain the recorder makes, and the reason it is the right one: the people in the room paid to be there, and the stream is what gives way |
| A reconnect rebuilds the stream rather than resuming it | Ogg carries its headers at the front, so a server joining halfway through one has nothing to decode. The backoff runs 1, 2, 4 seconds up to 30 while the audio carries on untouched |
| `PUT` first, then `SOURCE` | Icecast 2.4 and later want the HTTP verb; older servers and most Icecast-alikes only know the original one. Trying both costs a round trip on an old server and nothing on a new one |
| The request is built by a function that touches no socket | The handshake is the part most likely to be subtly wrong and the easiest to test if it is kept away from the network |
| Settings that cannot work are refused before a socket opens | A typo becomes a sentence rather than a timeout |

**Track titles do not appear on an Ogg mount.** Measured against Icecast 2.4.4, which answers
"Mountpoint will not accept URL updates". That is correct behaviour, not a fault: Ogg carries
metadata in band in its Vorbis comment header, and the admin URL exists for MP3 and Shoutcast
sources that have nowhere else to put it. The code is kept, and works the day an MP3 mount does.

**A broadcast lags the room**, by the encoder and the network. Vorbis fills an Ogg page before it
emits one, and a quiet passage fills it slowly: a pure tone at quality 5 took five seconds to
produce a couple of pages. That is normal for every internet radio stream.

Ten tests cover it, including one that stands a fake server on a loopback socket, broadcasts at
it, and checks the request arrived and Ogg pages followed. There is also a hidden `[.live]` test
for a real server; `tests/Broadcast_test.cpp` says how to run it.

Verified end to end against Icecast 2.4.4 in Docker: the source registered at 160 kbps, 48 kHz,
stereo, with its genre intact, and a listener pulled 40 KB of `audio/ogg` beginning with the
`OggS` marker while it was live.

## Broadcasting to YouTube and Twitch

The same master tap again, but to an RTMP target this time, which is what YouTube, Twitch and
most other streaming platforms actually take. Unlike Icecast this **does** need a dependency:
neither JUCE nor OpenDJ can produce an H.264 video track or speak the RTMP handshake, and both
are needed, since an RTMP ingest without a video track is not a stream it will accept. The
dependency is `ffmpeg`, run as a subprocess: OpenDJ pipes it raw 16-bit PCM over stdin, and it
does the encoding and the handshake.

| Decision | Why |
| --- | --- |
| `RtmpBroadcaster` mirrors `Broadcaster` almost exactly | Audio-thread tap into a `ThreadedWriter`, a FIFO, a background thread; a full FIFO drops samples rather than blocking, the same bargain the Icecast broadcaster and the recorder both make |
| The video track is a static frame with the stream title drawn on it, built entirely by ffmpeg's own `lavfi` and `drawtext` | The simplest thing that satisfies "needs an H.264 video track". Nothing in OpenDJ renders or ships an image for it. A live waveform or the album art is a real idea but a separate piece of work; see the note in `RtmpConnection.h` before reaching for one |
| A reconnect relaunches ffmpeg from scratch, never resumes it | FLV carries its header at the front the same way Ogg does, so a server joining halfway through one has nothing to decode |
| ffmpeg is found by `RtmpConnection::findFfmpeg`, not just called by the bare name on PATH | On the machine this was built on, `/usr/local/bin/ffmpeg` (no libx264) shadows `/usr/bin/ffmpeg` (has it) on PATH. Checks `OPENDJ_RTMP_FFMPEG` first, then a short list of usual install locations, then PATH, actually running `-encoders` against each candidate rather than trusting its presence. Refuses the broadcast outright if nothing on the machine can encode H.264, rather than launching a doomed one and failing opaquely later |
| The pipe is primed with a quarter second of silence before waiting for ffmpeg to confirm the connection | ffmpeg will not open its RTMP output, and so never prints the line that confirms it, until it has read a first packet from every mapped input. Nothing guarantees the audio device has called back even once by the time a broadcast is started; the silence is what makes confirmation possible at all rather than a race against the device |
| ffmpeg's stderr is drained on every write, not only while connecting | ffmpeg prints warnings for as long as it runs. Once nobody read them its stderr pipe filled, it blocked on that write and stopped reading stdin, while `Process::write` waited for it to: a deadlock between two idle processes. A test with a stand-in ffmpeg that floods stderr mid-broadcast fails after the ten second send timeout without this, and passes in a tenth of a second with it |
| The audio input is not probed: `-analyzeduration 0 -probesize 32` | By default ffmpeg reads up to five seconds of an input before opening its outputs, and prints `Output #0` only after that. The format, rate and channels are all given, so there is nothing to find out. Without it, a quarter second of priming and a wait for confirmation never connected |
| No `-shortest` | In ffmpeg 8 it holds every stream back until the others catch up. Audio arriving ahead of a real-time video track then means nothing is encoded and stdin stops being read, until the send timeout kills ffmpeg. It never stopped ffmpeg anyway; `Process::stop` sends a signal |
| On Windows, `drawtext` is given a font file | The Windows builds of ffmpeg carry fontconfig with no config file, and `drawtext` without a font crashes there rather than failing (exit 139 with ffmpeg 8.1.2). Segoe UI, then Arial; with neither, the title is left off |

**A real, previously undiagnosed bug found while finishing this feature**: `RtmpBroadcaster::start()`
had two failure branches that called `stop()` to unwind a half-open connection, and `stop()`
unconditionally resets the broadcaster's state to `offline`. Both branches set `state = failed`
*before* calling `stop()`, so the failure was silently clobbered back to `offline` every time —
the broadcaster would report itself idle rather than failed after an ffmpeg launch or handshake
failure. Fixed by reordering both branches to call `stop()` first and set the failure state
afterward. Verified with five consecutive isolated runs of the affected test, previously a
reliable reproduction.

**The loopback test's stall was three faults, not one.** The test starts a broadcast, points it
at ffmpeg's own RTMP listener on localhost, and checks a real video and audio track both arrive.
It failed most runs, and was hidden for a while because no cause had been found. Watched from
ffmpeg's side, with a wrapper logging each ffmpeg's stderr and exit, it came apart into the
stderr deadlock, the five second probe and `-shortest`, all three in the table above. The probe
alone failed every run on Ubuntu. Once it was gone, `-shortest` left ffmpeg connected but encoding
nothing, OpenDJ's send timeout killed it, and the listener, which takes one connection, had
already exited when the reconnect came. That looked like minutes of silence from OpenDJ's side.
With all three fixed it passes 20 runs in 20 on Ubuntu 26.04 with ffmpeg 8, about sixteen seconds
each, and 5 in 5 on Windows 11 with ffmpeg 8.1.2, and runs by default again; without a capable
ffmpeg it skips with a warning:

```
opendj-tests "[rtmp-loopback]"
```

Two more faults turned up running it on Windows, where it had never been built: the Windows half
of `RtmpConnection::Process` had no `lastDiagnostic`, so nothing compiled, and the `drawtext` crash
in the table above meant every broadcast relaunched ffmpeg into the same crash while reporting
itself live.

Also unverified: no real YouTube or Twitch account was available while writing this, so the
handshake has only been checked against ffmpeg's own RTMP listener on loopback, never against an
actual platform. The protocol is the same either way, but that is a claim, not a measurement.

## MilkDrop visuals

projectM v4 draws the MilkDrop presets from what the master output is doing, into the window and
into the broadcast's video track. **Not Butterchurn**, which is the obvious name to reach for and
the wrong one here: Butterchurn is JavaScript and WebGL, so putting it in a C++ application means
embedding a browser engine, offscreen rendering and a frame-capture path, to run the same `.milk`
presets that projectM already runs natively. LGPL 2.1 or later, so licence compatible.

| Decision | Why |
| --- | --- |
| The OpenGL context belongs to no window anyone sees | The obvious alternative, a `juce::OpenGLContext` on the panel, ties the visuals to the panel being open: close it and the broadcast's video track stops mid-set. A context of its own also lets the tests render real frames and measure real pixels on a machine with no display. Surfaceless EGL on Linux; on Windows, where there is no such thing, a window that is created and never shown |
| The panel is a picture of the newest frame, not a second GL context | The frame is read back off the GPU for the broadcast anyway, so drawing it as an image costs nothing extra and there is one renderer rather than two |
| The audio thread only copies into a lock free FIFO | Same rule as everything else that taps the master. `projectm_pcm_add_float` is a library call with no realtime promises, so the render thread makes it, not the audio thread |
| Frames are turned right way up in the visualiser | OpenGL hands rows back bottom first and both consumers want the opposite. Doing it once here beats doing it in the panel and again in an ffmpeg `vflip` nobody would think to look at |
| Presets are found the way mappings are, plus `/usr/share/projectM/presets` | A distribution's own preset package is then used without copying anything. None found anywhere is not an error: projectM has an idle preset built in |
| Presets are fetched by a script, not shipped in this repository | They were released over two decades by many authors, almost none under any stated licence, and they run to a hundred megabytes. `scripts/get-presets.sh` installs them on request, or `scripts/get-presets.ps1` on Windows |

**Frames read back sheared at 854 wide.** OpenGL pads every row of a `glReadPixels` to four bytes
unless told otherwise, and three bytes a pixel means that only matches a tightly packed frame when
the width divides by four. 1280, 1920 and the 320 the tests used all do, so this was invisible
until a broadcast was set to 480p: every row landed two bytes further along than the one above,
shearing the picture and sliding the colour channels out of order down it. One `glPixelStorei`
call, and a test at 854 wide that measures how much each row differs from the row above it, which
fails without the fix and passes with it.

Six tests, one of which is the shear check above and one of which measures that a frame is not
simply black, plus a loopback test in `RtmpBroadcast_test.cpp` that pushes moving frames at the
broadcast and checks what ffmpeg's receiver wrote: H.264 at the right size, the expected frame
count, and two frames from different points in the file that actually differ.

Verified end to end through the application itself at 854x480 and 25 fps: the receiver recorded
500 frames in 20 seconds, exactly 25 a second, and the frames carry real moving content rather
than the black the feeder starts with.

**Butterchurn's presets cannot be used, and do not need to be.** Butterchurn is the WebGL
MilkDrop implementation, and asking for its presets is the obvious request; its packs ship 1,737
of them. They are not `.milk` files. They are conversions, with the equations turned into
JavaScript (`a.fps_=`, `Math.min`, `div()`) and the shaders into GLSL carrying the `xlat_mutable`
markers of an HLSL translator. projectM reads the original MilkDrop expression language and HLSL,
so using them would mean reverse-translating two languages, one of them a shading language.

The originals are a better answer anyway. `scripts/get-presets.sh`, or `get-presets.ps1` on
Windows, installs the four packs those
conversions came from, 14,575 presets, against Butterchurn's 1,737. Matching the two sets by name:
about 80 per cent of Butterchurn's list is in those packs, and the roughly 350 that are not are
mash-ups that appear to exist only in its own collection. So it is a far larger library rather
than a strict superset, and that is worth saying plainly rather than claiming everything.

The same script installs the texture pack, and `projectm_set_texture_search_paths` is given the
folders it lands in. This matters more than it looks: 8,027 of Cream of the Crop's 9,795 presets
reference a sampler, and a preset that cannot find its image does not fail, it draws wrongly,
usually as a flat colour where the picture should be.

**Linux, Windows and macOS.** The offscreen context is EGL on Linux, WGL on Windows and CGL on
macOS, behind one small class with three implementations; everything above it, from the
framebuffer to the readback to projectM itself, is shared. Windows also needs GLEW, because projectM reaches OpenGL through it
there and never initialises it, so OpenDJ does, once, before projectM is created.

Live video reaches a broadcast on both. POSIX hands ffmpeg a second pipe on descriptor three;
Windows has no way to give a child a descriptor of its choosing, so it makes a named pipe and tells
ffmpeg the name. Bringing that up also turned up the reason Windows had been reporting a broadcast
to an unreachable server as live: it had no stderr pipe, so "still running" was all it could check.
It has one now, read by a thread of its own, and waits for the same `Output #0` the POSIX side does.

On macOS (#60) CGL is asked for a 3.2 core profile, which Apple answers with 4.1, without a
window. Apple has deprecated OpenGL but still ships it, on Apple Silicon and Intel alike. Bringing
it up changed four things, and all of them apply on every system:

| Change | Why |
| --- | --- |
| projectM 4.1.8 is patched as it is fetched, by `cmake/PatchProjectM.cmake` | It drew its finished picture into framebuffer 0, which an offscreen context does not have, so what came back was whichever working buffer was bound last. It now draws into the framebuffer it is handed. It also wrote into buffers the GPU was still reading, which stalls a Mac; those are replaced outright |
| Frames are read back through two pixel buffers in turn | The thread hands one frame to the GPU and collects the one before, so it never stands still waiting. A preset this machine cannot draw near the frame rate is moved on from |
| Each frame the visuals take only the newest audio | projectM keeps 576 samples and was fed no more than that a frame, against 1,600 arriving. The queue filled, new audio was dropped, and the picture answered music a third of a second old |
| The picture is always 1920x1080 | The window is often a projector. A broadcast set smaller has ffmpeg scale the frames on the way to the encoder |

## Video and karaoke

Issue 8 asked first for a design: what a video deck is, how it follows the audio deck, what draws
it, and what it costs the audio thread. This is that design. The first part of it, CD+G karaoke,
is built; video is not.

**A video deck is not a new kind of deck.** It is a picture source attached to an ordinary deck,
and the deck plays the track's sound the way it plays anything else. For a video file, the
soundtrack is taken out at load (by ffmpeg, below) and loaded as the deck's track, so nothing in
the deck, the mixer or the analysis changes, and beat grids, cues, key lock and stems all apply.

**It follows the deck by asking where the deck is.** `Deck::getPositionSeconds()` is an atomic the
audio thread publishes anyway, in track time, right through scratching, loops, cues, slip and
tempo. Every frame, the picture source reads it and shows what belongs at that moment. Nothing is
told to seek or kept in step; a picture that only ever depends on the playhead cannot drift. That
asks one thing of a source: any moment must be reachable quickly, backwards too.

**It costs the audio thread nothing.** The audio thread is only read from: the deck positions and
the fader and crossfader values `AudioEngine::getDeckAudibility()` already exposes. Nothing new
runs on it, nothing it does waits on a picture, and a picture that is late is dropped rather than
waited for.

**What draws it.** Today the karaoke window draws on the message thread, which is plenty for 300 by
216 pixels a few times a second. Video needs more, and the broadcast needs pictures whether or not
a window is open, so the next piece is a `PictureOutput`: a thread of its own that asks each source
for its picture at its deck's position, blends them by how much each deck is heard, and hands the
result to the windows and to `RtmpBroadcaster::pushVideoFrame`, at the broadcast's size. MilkDrop
becomes one more source.

**How video is decoded.**

| Choice | For | Against |
| --- | --- | --- |
| **ffmpeg as a separate program** (chosen) | Already found and run for RTMP; nothing to build, ship or keep up with | The user installs it. Needs the conversion below to reach any moment quickly |
| FFmpeg's libraries, linked | The most control. LGPL 2.1 or GPL 2 or later depending on options, so compatible with GPLv3 | Builds for three platforms, major versions that break their API, codec patents in OpenDJ's own binaries |
| Each system's own decoder | Nothing to ship | Three implementations with different formats, and no single one on Linux |
| JUCE's `juce_video` | The least code | No Linux at all, and it plays into a view of its own, which suits neither mixing nor the broadcast |

A video file is written for playing forwards: most frames only make sense given the ones before
them, so going back means going back to the last whole frame and decoding forwards from there,
which is too slow for a scratch. So each clip is converted once, when it is loaded, to a small
file at the picture's size in which every frame stands alone (MJPEG), and read from that. A rough
estimate is 135 to 225 MB of temporary file per five minutes at 360p, and **that has to be measured
before anything is built on it.** The ffmpeg found for RTMP insists on libx264, which decoding does
not need, so finding it will need its own, looser test. It is started through `OwnedProcess`, like
the broadcast's.

**Where it is shown.** A window of its own, which double-click fills the screen with; later, a
choice of display. Visuals and karaoke already work like that. `VisualizerComponent` shrinks a
picture to fit but never enlarges it, which suits a 1280 by 720 frame in a small window and not a
projector; karaoke scales to fill, and the visuals panel should too.

**Stages.**

| Stage | State |
| --- | --- |
| This note | ✅ |
| CD+G karaoke from MP3+G pairs, in a window of its own | ✅ `src/visual/CdgTrack.*`, `src/ui/KaraokeComponent.*` |
| `PictureOutput`: karaoke and visuals into the broadcast, a choice of display | ⬜ |
| MP3+G zip files, the other way karaoke is sold | ⬜ JUCE reads zips |
| Video on one deck, after measuring the conversion | ⬜ |
| Video on every deck, blended by the crossfader | ⬜ |

### CD+G karaoke

CD+G is the lyrics format of karaoke discs. Ripped, it becomes an MP3+G pair: the song, and a
`.cdg` file of the same name beside it. A `.cdg` file is nothing but 24-byte packets, 300 a second
from the first moment of the song, each a small drawing instruction on a 300 by 216 screen of 16
colours: fill it, fill its border, load eight colours, draw or XOR a 6 by 12 tile, or scroll. The
picture at any moment is every packet before it applied in order, so it suits the design above
exactly: `CdgTrack::seek` brings the screen to any moment. Forwards it applies the packets in
between. For going back, the screen is kept every ten seconds when the file is loaded (at most
200 of them, about 13 MB for an hour), and a jump back starts from the nearest one before it.

The standard is sold rather than published, so this was written from Jim Bumgardner's "CD+G
Revealed" and FFmpeg's cdgraphics decoder, and then checked against FFmpeg: four random 40-second
files using every instruction, compared picture for picture at 1,673 moments, all identical. Two
things came out of that:

- **A preset with a repeat count is skipped.** Discs send a fill more than once in case one is
  lost to a scratch, and number the copies. Acting on a copy would wipe out whatever was drawn
  in between.
- **Wrapping scrolls follow FFmpeg exactly,** including a corner that is arguably wrong: when a
  scroll moves both ways at once, the strips it uncovers are filled without themselves being
  moved the other way. FFmpeg's behaviour is what most players show, so it is the one to match.
  The one place OpenDJ differs on purpose is a scroll that moves nothing. FFmpeg then replaces
  the screen with a fresh, unfilled buffer; here nothing happens. The random files used for the
  comparison leave such scrolls out.

**The window.** `KaraokeComponent` notices when a deck loads a track with a `.cdg` beside it and
reads it on a thread of its own. It shows the deck that is playing, and of those the loudest
through its fader and the crossfader, so mixing from one karaoke track into the next hands the
singer over with the music. It draws the screen at 4:3, the shape of the television it was made
for, as large as the window allows, without smoothing.

**The picture was black on macOS** at first, while the decoding was right. The image was written
a byte at a time as three-byte RGB, and macOS keeps an RGB image with a fourth byte, which stayed
zero and made every pixel transparent. Writing through `BitmapData::setPixelColour` fixed it.
`VisualizerComponent` had the same black on macOS, and now writes its frames into an ARGB image, which
is laid out the same on every system.

`scripts/make-karaoke.py` writes a `.cdg` from timed lines of text, lit a word at a time, to try
it without a disc. FFmpeg decodes its files, which is a second check on the format.

## Picking a device worth playing on

The default device used to open as DirectSound at 2560 samples, 87 ms out. That is a beat and a
half between a hand and the sound, and no amount of care above it makes up for that.

Device types are now ranked and tried best first: ASIO, JACK and CoreAudio, then a low latency
mode, then shared WASAPI or ALSA, with DirectSound last, since it is the one backend on a
Windows machine that cannot do low latency. JUCE's first open happens before the types can be
listed at all, so the manager is moved onto the best type immediately afterwards. The last resort
asks the best type for its default *by name* rather than taking whatever JUCE started on, and
`tightenBufferSize` asks a device sitting on something enormous for about 256 samples.

| | Before | After |
| --- | --- | --- |
| Device type | DirectSound | Windows Audio (Low Latency Mode) |
| Buffer | 2560 samples | 336 samples |
| Output latency | 87 ms | 7.0 ms |
| Second start | 8 to 12 s | 0.25 s |

Asking by name also settled the device being remembered: JUCE writes state for a device that was
asked for, so a second launch reopens it and skips the scan, which is where the quarter of a
second comes from. `AudioEngine::preferenceForDeviceType` is public and has three tests on it,
because a build that quietly went back to DirectSound would sound broken everywhere and nothing
would fail.

## Library and browser

| Piece | Notes |
| --- | --- |
| SQLite schema | `src/library/Library.cpp`: folders, tracks, tags, tempo, loudness, and an analysis version, so a better analyser quietly invalidates old results |
| Analyse once | `AnalysisCache`, asked before anything is decoded. `Deck::loadFile` takes a `KnownTrack` and skips the tempo pass |
| Scanning | A quick tag pass so the browser fills in seconds, then analysis at low priority, written as it goes so it can be stopped and resumed. Up to four tracks are analysed at once, one per core with one core left over, since each worker holds a whole decoded track |
| Tag reading | `TagReader.cpp` parses ID3v2.2 to 2.4 and ID3v1 directly, plus MP3 length from the Xing header. Opening a decoder for 13,000 files just to ask their length is far too slow |
| Playlists | `playlists` and `playlist_tracks`, stored by path so a track removed from the library keeps its place. Right-click a track to load it onto any deck, or add a whole selection to a playlist |
| Browser | Search, sortable columns, folder filter, double-click or drag onto a deck, and `browse.scroll` so the controller's encoder moves the selection. Removing a folder asks first, then drops the tracks no other watched folder holds |

## Automix and the smart crossfade

`AutoMix` is the thin part that drives the decks; the decisions are plain functions, tested
without an engine: `AutoMixMath.h` for when to load and fade, `MixPoints.*` for where.

| Piece | Notes |
| --- | --- |
| Bars | `barLevels` averages the 2 ms detail peaks over each bar of the beat grid, overall and in the mid and high bands |
| Intro and outro | Found by what is missing from the mids and highs, not by loudness. A techno intro or outro is the drums alone, and the kick keeps the overall level within about a tenth of full, so a loudness threshold finds nothing. Thin means the mid and high levels, each against the track's 75th percentile, average under 0.7 |
| Phrases | 16 beats, counted from the first bar with music. The outro starts on a phrase boundary, no earlier than halfway, so a breakdown is not taken for one |
| The mix | Out at the start of the outro, but never more than 16 bars before the music ends; in at the incoming track's first bar with music. 32 beats when both sides have two phrases to spare, else 16 |
| Bass swap | The incoming low EQ is killed for the first half of the fade, then the lows swap. Restored when the fade ends or automix stops |
| Fallback | A grid with confidence under 0.3, or a plan whose moment has passed by the time the next track loads, gets the timed fade. "Next now" always does |
| Vocals | With a separator installed, each track is separated while the one before it plays, and `vocalBars` marks a bar as sung when the vocal stem is over a quarter of the bar's level (about -12 dB) and above -40 dBFS. On one real song the bars fell either side of that with nothing between: 0 to 5% in its instrumental stretch, 30 to 90% elsewhere |
| Keeping singers apart | The planner counts bars where both tracks sing, for the planned mix, the phrases up to 32 bars back and the shorter fade, and takes the fewest, then the planned length, then the nearest phrase. Where some remain, the outgoing vocal stem fades over the bar before the incoming vocals start. Stems that arrive after the phrase they would have moved the mix to leave the plan as it was |
| Key lock | Turned on for the incoming deck when its tempo is changed to match, before it is heard. When automix stops, a deck it turned it on for gets the user's setting back, unless it is still playing, where that would be heard as the pitch jumping |

Checked against the analysis of 20 tracks from a techno library before the thresholds were set:
intros were found in 16. The constants are in `MixPoints.h`, named, so they can be retuned in one
place once it has been heard through real sets.

## Recording a set

The master output to 24-bit WAV, 24-bit FLAC or MP3 in the user's music folder, with a tracklist
beside it. Format, bitrate and folder are behind a right-click on the Record button.

| Decision | Why |
| --- | --- |
| Tapped after the mixer, before the device | So the file holds exactly what the room heard: crossfader, master gain, soft clip and all |
| Written through JUCE's `ThreadedWriter` | The audio thread copies into a FIFO and returns; encoding and disk writes happen elsewhere |
| A full FIFO drops samples rather than blocking | The recording loses them, the room does not. The count is kept and reported: status bar, closing dialog, and the tracklist file, which is the one still there tomorrow. A set with a hole must not look complete |
| The tracklist is timed against the recording, and seeded with whatever is already playing | The wall clock would drift if samples were dropped, and recording usually starts a minute into the first track, so the list would otherwise begin with the second record |
| WAV stays the default | A recording is a master to work from later rather than a delivery format, and what an existing installation records to is not a decision to change on somebody's behalf |

### The three formats

A format is one `AudioFormatWriter` behind the same `ThreadedWriter`, so `SetRecorder` knows
nothing about any of them past `makeWriter`. Everything above -- the FIFO, the drop accounting, the
tracklist -- is shared and unchanged.

FLAC cost nothing: JUCE bundles libFLAC's encoder and `StemSeparator` already wrote 24-bit FLAC
with the same call.

MP3 needed an encoder, and **LAME is compiled in** rather than shelled out to. JUCE has a
`LAMEEncoderAudioFormat`, and it is the wrong shape twice over: it runs the `lame` command line
program, which the user has to install, and it buffers the whole recording to a temporary WAV and
converts it only when the writer is destroyed. For a three hour set that is gigabytes of scratch
file and minutes of waiting after the stop button. `src/core/Mp3Writer.*` encodes block by block
straight into the file instead, and is the same trick as `RtmpBroadcaster::PcmWriter`: an
`AudioFormatWriter` over something that is not a JUCE format.

Building LAME is `cmake/lame.cmake` and `cmake/lame-config.h`, following Rubber Band: fetch the
tarball, compile it here, skip its autotools. A non-recursive glob over `libmp3lame/*.c` is the
whole source list, because the config header switches off the hand-written i386 and SSE paths and
`HAVE_MPGLIB`, which compiles `mpglib_interface.c` away to nothing -- OpenDJ decodes MP3 through
JUCE and wants LAME only to encode. LGPL 2.1, so licence compatible.

**MP3 has no 88.2 or 96 kHz and an audio interface very much does.** `lame_init_params` simply
fails at a rate it cannot carry, which would have made MP3 recording refuse on exactly the
hardware most likely to be in front of it. `Mp3Writer::nearestSupportedRate` picks the highest
supported rate the device's is a whole multiple of and lets LAME resample, so 96 goes to 48 and
88.2 to 44.1. Nearest in Hz would send 88.2 to 48, which is both the wrong family and the harder
sum.

The Xing header is written twice: LAME reserves a frame at the front, and the real one can only be
filled in once the flush says how long the file is, so the writer's destructor winds the stream
back to zero and overwrites it. Without that a variable bitrate file plays but reports the wrong
length and cannot be scrubbed, which for a two hour set is most of the value of having it.

## What is remembered

`src/app/Settings.*` keeps a session in `settings.json` beside the library database, with the
audio device in JUCE's own `audio-device.xml` next to it.

| Kept | Not kept |
| --- | --- |
| The audio device, and the cue routing mode | What was on the decks, and where in it |
| Master, phones and cue mix levels | The channel faders and the crossfader |
| Crossfader curve and per-channel assignment | EQ, filter, echo and reverb settings |
| Tempo fader ranges, which decks are on screen | |
| The waveform zoom, whether keys show as Camelot, and auto gain | |
| The sampler pads, their files, loops and gains | |
| The mic's level, talkover and routing | Whether the mic was on |
| Where the headphones, booth, mic and aux are (#66), the booth's level and delay, and the headphones' delay | |
| The window's size and position | |

| Decision | Why |
| --- | --- |
| Decks and faders are deliberately not restored | An application that reopens playing where it crashed, or with a fader somewhere the user cannot see, is worse than one that starts quiet |
| A device chosen by hand beats the device search | The search makes a good first guess; it does not overrule somebody who already answered |
| Every field falls back on its own | An older or hand-edited file loses only the settings it got wrong. Out of range values are clamped rather than refused |
| Pads reload from their files | A file that moved leaves its pad empty, which is the truth, rather than a pad that looks loaded and plays nothing |
| Written to a temporary file and moved into place | An interrupted write leaves the previous settings, not half of the new ones |
| Plain JSON | A setting can be corrected by hand before an interface for it exists |

## Controllers

| Controller | Status | Platter ticks | Starts by | Worth knowing |
| --- | --- | --- | --- | --- |
| Roland DJ-202 | ✅ | 800 | A handshake, repeated | Written by hand, and the one that has been played. Details below |
| Pioneer DDJ-FLX4 | 🚧 | 720 | A sysex, repeated every 200 ms | From Mixxx's mapping, not tried on the hardware |
| Pioneer DDJ-400 | 🚧 | 720 | A sysex asking where the knobs are | From Mixxx's mapping, not tried on the hardware |
| Hercules DJControl Inpulse 200 | 🚧 | 248 | A request for the knob positions | From Mixxx's mapping, not tried on the hardware |
| Hercules DJControl Inpulse 300 | 🚧 | 248 | A request for the knob positions | From Mixxx's mapping, not tried on the hardware |
| Hercules DJControl Starlight | 🚧 | 248 | A request for the knob positions | From Mixxx's mapping, not tried on the hardware. Mixxx binds no browse or load, so neither does this |
| Denon MC4000 | 🚧 | 605 | A sysex asking where the knobs are | From Mixxx's mapping, not tried on the hardware |
| Reloop Mixage | 🚧 | 620 | Nothing | From Mixxx's mapping, not tried on the hardware. Touching the platter scratches, where Mixxx waits for the disc button |
| Numark Mixtrack Platinum FX | 🚧 | 1024 | Sysex out of its demo, then notes for decks A and B | From Mixxx's script, translated by hand, not tried on the hardware. The pads send the same notes in every mode, so they are hot cues. Decks C and D have their own channels; the deck buttons are left out, as the controller also sends a press for the deck it leaves |
| Pioneer DDJ-SB3 | 🚧 | 720 | A sysex, and a request for the knob positions | From Mixxx's script, translated by hand, not tried on the hardware. Tempo not inverted, unlike the DDJ-400: the script fixes a higher value as faster. Four decks on their own channels |
| Hercules DJControl Inpulse 500 | 🚧 | 720 | A request for the knob positions | From Mixxx's script, translated by hand, not tried on the hardware. Decks A and B only: C and D arrive on A and B's channels, switched by Mixxx's script |

A Mixxx mapping is XML that binds messages to Mixxx's controls, and JavaScript for what a binding
cannot do. `scripts/import-mixxx-mapping.py` translates the XML mechanically. For the JavaScript it has
a table per model saying what each function amounts to here, written by reading that script. It reads
one pinned Mixxx commit, so the output can be reproduced, and generated files should be changed by
changing the script. Whatever has no equivalent is named in the mapping's own description, and a
control that is mapped but leaves part of itself out, usually what it does with shift, is named as
"part of" it.

Mappings written with Mixxx's components library send nearly every control through one function,
`input`, so for those the table holds a function that reads which component it is from the rest of
the key: `deck[0].playButton.input` is a play button. The Mixtrack Platinum FX, DDJ-SB3 and Inpulse
500 are written that way.

| Decision | Why |
| --- | --- |
| No script engine | A mapping stays something a person can read and send to someone else. The cost is that a model living entirely in JavaScript is a translation by hand |
| A device nothing recognises gets no mapping | With one mapping, falling back to it was harmless. With eight, an unknown controller would have been sent some other model's handshake |
| Hints name the model exactly | They are substrings and the first match wins. A test keeps any one from catching another's device |
| Mixxx's three-effect racks reach the first effect only | OpenDJ has one effect in each of two master units, so that is what lines up |
| Pad modes are reached only where the pads say which | A controller whose pads send the same notes in every mode keeps the mode in Mixxx's script; here those pads are hot cues. Only the DJ-202 reports its mode, which `pad.mode` reads |
| A shifted platter message stays mapped | If Shift goes down while a hand is on the platter, the release arrives on the shifted note. Unmapped, the deck would stay in a scratch |
| `reloop_toggle` is `loop.toggle`, not `loop.reloop` | The button has to be able to end a loop, and `loop.reloop` only starts one |

## MIDI learn

`MidiLearner` works out what a control is from its messages, with no device and no threads, so it is
tested message by message. `MidiControlSurface` feeds it, and applies and saves what it finds.

| Message | Learned as |
| --- | --- |
| Note on | A button, at once, with the same note to light it. `pad.mode` keeps its velocity |
| Pitch bend | `position14` for a jog wheel, the new `pitch14` for anything else continuous, a button for the rest |
| Control change, for a press | A button, on its first value above zero |
| Control change, for a position | `absolute` after six messages, or `absolute14` if number n and n + 32 both arrive |
| Control change, for movement | `relative_offset` if its values stay near 64, otherwise `relative_twos` |

| Decision | Why |
| --- | --- |
| Saved over the name, in the user's folder | Folders are already searched in order of precedence, so that copy replaces the shipped one and nothing else had to change. The shipped file stays as it was, and deleting the copy gets it back |
| The mapping's Shift still works while learning | It is the only way to teach a shifted control. Learning Shift itself takes it like anything else |
| What the action is decides how a control is read | A relative encoder and a fader can send the same bytes for a moment. Asked to go to a position, a control is a position |
| A note lights itself, and a control change does not | Most controllers light a button with the note it sends, and a controller without that light ignores it |
| Stops when the control stops, after 400 ms | A knob turned a little never sends six messages |
| A learned control can be undone once | Learning over the wrong button takes away what it did, and a mistake with a controller in hand should not need a text editor |

Mappings used to be fixed once loaded, so the MIDI thread read them with no lock. Learning changes them,
so a mutex now covers that thread's lookup and dispatch, and every write. The audio thread never takes it.
Each write was checked by reading the code, and a stress test feeds messages from a second thread while
learning, but this has not been run under ThreadSanitizer: `tests/MidiLearn_test.cpp` is ready for it.

## What a mapping can reach

Everything a person can do is in the action registry, named once and reachable from a mapping
file by that name. Two tests walk the registry: every action has a name, and every name finds its
action. An action added without its entry would be unreachable from hardware and nothing else
would say so.

| Action | Takes | Notes |
| --- | --- | --- |
| `deck.select` | `deck` | Puts that deck on screen in place of the one it shares a side with |
| `deck.waveform_zoom` | value | Signed rungs of the zoom ladder, positive to zoom in. One zoom for every deck, so no deck is named |
| `deck.key_up` | `deck` | Moves the pitch up a semitone |
| `deck.key_down` | `deck` | Moves the pitch down a semitone |
| `deck.key_reset` | `deck` | Back to the track's own key |
| `deck.key_match` | `deck` | Shifts to the key of the deck a sync would follow |
| `deck.brake` | `deck` | Slows the deck to a stop |
| `deck.backspin` | `deck` | Flings the record backwards to a stop |
| `deck.reverse_toggle` | `deck` | Plays backwards until pressed again |
| `deck.censor` | `deck` | Backwards while held, landing back on time |
| `mixer.echo_out_toggle` | `deck` | Takes the track away and leaves its echo |
| `mixer.auto_gain_toggle` | nothing | Turns levelling by loudness on or off, for every deck |
| `deck.stem_pad` | `deck`, `slot` | A stem pad while held: 0 instrumental, 1 acapella, 2 drums only, 3 no drums |
| `deck.stem_pad_toggle` | `deck`, `slot` | The same pad, on until pressed again |
| `deck.stem_fx` | `deck` | Turns the deck's stem effect on or off |
| `deck.stem_fx_target` | `deck`, `slot` | Which stem it is on: 0 drums, 1 bass, 2 other, 3 vocals |
| `deck.stem_fx_type` | `deck`, `slot` | 0 echo, 1 reverb, 2 low pass |
| `deck.stem_fx_beats` | `deck`, `slot` | The echo's length: 0 a quarter beat, 1 a half, 2 one beat, 3 two |
| `deck.stem_fx_amount` | `deck`, value | How much of it |
| `stems.prepare_selected` | nothing | Prepares the stems of what the library has selected, or the playlist on show |
| `stems.prepare_cancel` | nothing | Stops preparing |
| `master_fx.type` | `deck`, `slot` | Picks an effect for unit `deck`: 0 echo, 1 reverb, 2 filter, 3 plugin, 4 flanger, 5 phaser, 6 gate, 7 bitcrusher, 8 stutter |
| `deck.swap` | nothing | Swaps both sides at once. What a single deck-toggle button means |
| `mixer.crossfader_assign` | `deck`, `slot` | 0 the A side, 1 neither, 2 the B side |
| `sampler.trigger` | `slot` | Starts that pad of the bank on show; with shift, stops it |
| `sampler.bank` | `slot` | Puts bank `slot` (0 to 3) on the pads |
| `sampler.next_bank` | nothing | Puts the next bank on the pads |
| `sampler.stop` | `slot` | |
| `sampler.gain` | value | The level of the whole sampler |
| `pad.mode` | value | The pad mode a controller reports, as the code in its velocity, stored per deck |
| `pad.loop` | `deck`, `slot` | Pads 1 to 4: a loop of 1, 2, 4 or 8 beats, or in roll mode a roll of 1 to 1/8 of a beat while held |
| `mic.toggle` | nothing | Turns the mic on or off |
| `mic.gain` | value | The mic's level; 0.5 is unity |
| `mic.talkover` | nothing | Turns talkover on or off |
| `aux.toggle` | nothing | Turns the aux line on or off |
| `aux.gain` | value | The aux line's level; 0.5 is unity |
| `deck.beatjump_forward` | `deck`, `slot` | Jumps forward by the length in `loopBeatsForSlot`, carrying a running loop |
| `deck.beatjump_back` | `deck`, `slot` | The same, backwards |
| `deck.quantize_toggle` | `deck` | Turns quantize on or off for the deck |
| `deck.tap_tempo` | `deck` | One tap; four or more set the tempo, around the beat at the playhead |
| `grid.downbeat_here` | `deck` | The playhead becomes the first beat of a bar |
| `grid.shift_earlier` | `deck` | Slides the grid 5 ms earlier |
| `grid.shift_later` | `deck` | Slides the grid 5 ms later |

Plus the loop family: `loop.in`, `loop.out`, `loop.toggle`, `loop.beats`, `loop.roll`,
`loop.halve`, `loop.double`, `loop.reloop`. `loop.beats` and `loop.roll` take a slot, which
`loopBeatsForSlot` turns into a length.

---

# What running it turned up

Real faults that no test caught, all found by building the thing and using it. The first two
exposed an audio path that had no seam a test could reach without a sound card; later faults
exposed cases the tests did not cover.

## Decks C and D were silent

From the day four decks landed. The device callback built its deck views from a two element list
written when there were two decks, so views 2 and 3 were default constructed with no channels and
no samples. Both extra decks rendered into nothing, and the mixer was handed pointers to empty
buffers.

| Change | Why |
| --- | --- |
| `AudioEngine::prepareToPlay` and `renderNextBlock` are public | The device callback is one caller, not a privileged one. An offline render or a plugin wrapper wants the same seam, and a test needs it |
| Views are built in a loop over `numDecks` | A list written by hand goes stale when a constant changes |
| Pointed at storage with `setDataToReferTo` | Assigning an `AudioBuffer` copies, and copying allocates. On the audio thread that is its own bug |
| Six tests in `tests/AudioEngine_test.cpp` | Every deck is loaded with a tone and required to reach the master. The old two element list was put back to confirm they fail, so they are known to catch this rather than merely to pass |

## The crash on exit

Closing the window ended the process with an access violation, `0xC0000005`, and it was the same
bug wearing a different hat: `Mixer::processBlock` took its block length from the master buffer
and trusted it for every other buffer, including the empty ones above. It now takes the length
every buffer involved can actually take, and a deck handing over a short buffer is dropped.

The method is worth keeping. Windows records the faulting offset in the Application event log,
and `llvm-symbolizer --obj=OpenDJ.exe` turns image base plus that offset into a file and a line.
It named `Mixer::processBlock` every time, which said the fault was on the audio thread rather
than anywhere near the close button.

Two other real faults were fixed on the way, neither the cause:

- The window's bounds were read in the destructor, from a `DocumentWindow` already half torn
  down. They are noted on the timer instead.
- Shutdown is now explicit and ordered in `AudioEngine::stop`: callback and device first, then
  the loader and separator pools, then any open recording.

## MP3 tracks were refused

JUCE over-reports the length of an MP3, so the last 93 to 189 ms failed to read and the whole
track was discarded as undecodable. `TrackDecoder` now reads in chunks and halves the chunk on
failure, keeping everything that does decode. A track whose reported length overruns what exists
plays, which is the honest answer.

## Bluetooth filter sweeps stopped playback

**Status:** Resolved. The fix passes offline regression tests and the user confirmed it resolves
the issue with Sony ULT WEAR Bluetooth headphones on macOS Apple Silicon.

**Reported symptom.** While playing through Sony ULT WEAR Bluetooth headphones on macOS Apple
Silicon, moving the filter stopped sound. The user described the sound service as failing and had
to reconnect the headphones to resume playback. OpenDJ reported the device at 16 kHz. A CoreAudio
service crash has not been established from logs.

**Cause and reproduction.** Both channel and master filters used a fixed 22 kHz open cutoff and
an 8 kHz high-pass endpoint. At a 16 kHz sample rate, a valid cutoff must be below the 8 kHz
Nyquist frequency. An offline sweep from the centre to position 0.4 reproduced invalid channel
samples and a master filter peak of approximately 7.7 million from a 0.1-amplitude sine wave.
NaN and infinity could reach the output router, and invalid samples could persist in downstream
echo and reverb state, explaining why returning the knob alone might not restore sound.

**Fix.** The shared curves in `src/core/EffectCurves.h` scale their endpoints to at most 49% of
the actual device sample rate: 7,840 Hz at 16 kHz. Both `Mixer` and `MasterEffects` use those
curves and reset their smoothed cutoffs to the valid range during device preparation. Scaling
the whole sweep preserves useful knob travel at low rates. `OutputRouter` also replaces NaN
and infinity with silence before handing samples to the driver, in both routing modes.

**Regression coverage.** The new cases in [Mixer_test.cpp](tests/Mixer_test.cpp),
[MasterEffects_test.cpp](tests/MasterEffects_test.cpp) and
[OutputRouter_test.cpp](tests/OutputRouter_test.cpp) failed before the fix and pass afterwards.
They sweep at 8, 16, 22.05, 32, 44.1, 48 and 96 kHz, then return to 16 kHz. They check that samples
remain finite, levels stay bounded, returning to centre restores audio without resetting the
processor, and invalid samples are silenced at the device boundary. The master filter is tested
at maximum resonance. All 375 native test entries and 375 Intel test cases through Rosetta pass
with stems and visuals disabled.

Run only these offline regression tests after building with the macOS script:

```sh
build-macos/arm64/RelWithDebInfo/tests/opendj-tests_artefacts/RelWithDebInfo/opendj-tests \
    '[bluetooth],[device-safety]' --reporter compact
```

**Hardware verification.** After launching the rebuilt app, the user tested with the ULT WEAR
headphones and confirmed that the fix resolved the reported filter-triggered sound failure.

**Other launch observation.** The launch command built successfully and exited with code 0,
but also printed `!! killing thread by force !!`. The cause of that warning remains unconfirmed.

## Loading stalled the audio on a small Mac

**Status:** Fixed (#61). Loading four long tracks at once on an 8 GB Mac made the device report
xruns in the first seconds. The audio thread was not working but waiting: a callback took up to
48 ms against a budget of five while its thread used 0.2 ms of processor time. A watchdog that saved
the audio thread's stack caught it in a delay line every time.

The echoes are fed every sample even with the knob down, so that turning one up brings in what just
played. Four seconds of line goes round once every four seconds and leaves each page of memory alone
for nearly all of it, and when the decoding took the free memory, the system compressed or swapped
exactly those pages. The audio thread then waited for each one to come back.

| Decision | Why |
| --- | --- |
| The delay lines' memory is locked in when they are prepared | `WiredFloats` maps its own pages and locks them with `mlock`, or `VirtualLock` on Windows; `WiredDelayLine` is JUCE's line with the same arithmetic over it, checked against JUCE's sample for sample. About 19 MB at 48 kHz, for the channel echoes, the master echo, flanger, dry delay and stutter ring, and the stem echo |
| Where the system refuses, the memory works unlocked | Linux and Windows lock only a few megabytes unless set up for more. Nothing breaks; the protection is simply not there |
| Loading was left alone | Loading one track at a time, or at a lower priority, did no better beyond chance and made four decks wait twice as long |
| Tracks themselves are not locked | That would be gigabytes. A playing deck can still read a cold page minutes ahead of the playhead; it was seen once in twenty runs with another program holding 2 GB, and loading single tracks while others play hardly sets it off |

With another program holding 2 GB, 14 runs in 20 had xruns before and 1 in 20 after.

## Stems while decks play on a small Mac

**Status:** Fixed (#59). Separating a twelve minute track's stems while four decks played broke
the audio on an A18 Pro MacBook with 8 GB: 55 callbacks over budget, 132 device xruns and a slowest
callback of 34.7 ms in seven minutes, with the app at 5.9 GB. The separation had not finished after
seven and a half minutes. With all four tracks locked in memory, as an experiment, there were none,
which says what the audio thread had been waiting for: its own track, paged out to make room for
the model. Measured with `scripts/benchmark-macos.sh --buffers 256 --seconds 420 --stems 1`.

| Decision | Why |
| --- | --- |
| Only what a deck can reach soon is locked | `src/core/ResidentAudio.*`. Four seconds behind the playhead and sixteen ahead, more when playing faster, half a second before and four after the cue, each hot cue and a loop's start, and a loop of up to 32 s whole, for the track and every stem. Moved four times a second on a thread of its own. 33 to 65 MB for four decks, where locking the tracks whole would be a gigabyte, and five with stems |
| Each page is locked once, and let go of exactly | macOS counts locks, so a page locked twice would need two unlocks. The locked pages are kept as sorted runs and only the difference is locked or unlocked |
| The separation keeps no copies of the track | The mono average, the normalised copy and the running weight sum went, and each stem is scaled for writing a block at a time. For twelve minutes that is about 510 MB less while separating and 250 MB less while writing. The stems are the same to the bit, checked against the old code |
| The model is rewritten for Core ML (`scripts/rewrite-htdemucs-for-coreml.py`) | ONNX Runtime kept 25 long convolutions in htdemucs's waveform half from Core ML (any dimension over 16384, a workaround from Core ML's older format), so the model ran as 25 pieces with the CPU between them. Each now runs over overlapping chunks stacked on the batch axis, the same arithmetic: on the CPU the outputs match to the bit, and under Core ML the stems match the original's 110 dB and more below them. One piece, 1.3 to 1.5 s for each 7.8 s segment against 2.6 to 2.8 s, and about 1 GB less at the peak |
| Its weights are two files beside it | git.interdo.me takes no upload over 100 MB. ONNX Runtime reads weights kept outside the graph by itself |
| The GPU stays, though the CPU is lighter | Core ML on the CPU alone peaks at 0.9 GB against 2.3 to 2.8 GB, but takes 1.0 to 1.1 s a segment against 0.7. `CPUAndGPU` without the model rewritten took 10 GB and froze the window. The Neural Engine is never used: it needs half precision |
| Where the time goes is measured | `StemModel::getLastTimings()` and the hidden `[.hardware-stems]` test: the model takes about 94% of a separation, preparing and finishing each segment on the CPU the rest |

| Seven minutes, four decks, deck 1 separating | Over budget | Late | Device xruns | Slowest callback | App's memory | Separation |
| --- | --- | --- | --- | --- | --- | --- |
| Before | 55 | 86 | 132 | 34.7 ms | 5.9 GB | not done |
| Locking only, original model | 0 | 5 | 0 | 1.2 ms | 6.2 GB | not done |
| Locking and the Core ML model | 0 | 0 | 0 | 1.0 ms | 3.7 GB | 3 min 4 s |

Timings on this Mac swing by up to half with whatever else is drawing on the GPU, so every
comparison above alternated its runs.

---

# The Roland DJ-202

Measured on the hardware rather than taken from the documentation.

| Check | Status | What was found |
| --- | :---: | --- |
| Note off behaviour | ✅ | Both forms occur, depending on the sequencer's MIDI version: as a UMP client releases arrive as note off, as a legacy client as note on with velocity zero. A release is taken from the message rather than the mapping, and a note off falls back to the note on control of the same number |
| Jog tick rate | ✅ | 800, not the 512 the Mixxx mapping states: two turns produced 1590 ticks |
| Platter encoding | ✅ | Controller 6, relative, centred on 64. The wheel also streams 14-bit absolute position as pitch bend, but that flows whenever a hand merely rests on it, so it is deliberately unmapped |
| Pad modes | ✅ | The mode arrives as the velocity of note 0x00 on each pad channel: 0x00 hot cue, 0x01 cue loop, 0x02 pitch play, 0x10 loop, 0x11 roll, 0x12 manual loop, 0x30 sampler, 0x31 slicer, 0x32 slicer loop. A section's pads send the same notes in every one of its modes, so `pad.mode` stores the code and `pad.hotcue`, `pad.loop`, `pad.sample` and `pad.param` read it. The slicer modes send the sampler's notes, 0x21 to 0x28, and so fired the sampler until they were told apart. The PARAM buttons send a note of their own per section, 0x41/0x42 for loop and 0x43/0x44 for hot cue, and with shift 8 higher. Every mode pressed on the hardware on 2026-12-13, macOS, Generic USB mode |
| TR-S sequencer | ➖ | Runs inside the DJ-202. Neither START/STOP nor its pads send anything over USB, so there is nothing to map; following its tempo would need OpenDJ to send MIDI clock |
| SHIFT and the pad modes | ✅ | SHIFT is `9F 00 7F`. SHIFT + LOOP pressed twice sends nothing, and SHIFT + a sampler pad sends 0x29 to 0x30, which stop a slot |
| Tempo fader polarity | ✅ | Controller 9 coarse, 59 fine. The top of the travel reports 0x3FFF and the bottom 0, and Roland prints the + at the bottom, so `"inverted": true` is right: the fast end has to come out as 1. Pinned by a test on the shipped mapping |

## The one that cost the most: controller 6 and MIDI 2.0

JUCE registers its ALSA sequencer client as MIDI 2.0. On a kernel that knows about UMP, the
sequencer translates every legacy message before handing it over, and MIDI 2.0 reserves
controller 6 as Data Entry, the middle of an RPN sequence, rather than a controller in its own
right. A bare controller 6 is swallowed in translation.

The DJ-202's platters report on controller 6. The touch was seen and the turning was not, so the
deck stopped dead under the hand. Reproducible with nothing but `aseqdump`:

```
aseqdump -u 0   ->  controller 6 arrives, controller 7 arrives
aseqdump -u 2   ->  controller 6 is gone, controller 7 arrives
```

`src/control/AlsaMidiCompat.cpp` defines the weak symbol JUCE uses to ask for MIDI 2.0, so the
client stays at legacy MIDI 1.0. Delete it once JUCE lets an application choose its own client
MIDI version.

---

# Working on this

| Task | Windows | Linux | macOS |
| --- | --- | --- | --- |
| Install dependencies | comes with VS 2022 Build Tools | `scripts/build.sh --deps` | `scripts/build-macos.sh --deps` |
| Build | `pwsh scripts/build.ps1` | `scripts/build.sh` | `scripts/build-macos.sh` |
| Build and run | `pwsh scripts/build.ps1 -Run` | `scripts/build.sh --run` | `scripts/build-macos.sh --run` |
| Run the tests | `pwsh scripts/build.ps1 -Test` | `ctest --test-dir build` | `scripts/build-macos.sh --test` |
| Start from scratch | `pwsh scripts/build.ps1 -Clean` | `scripts/build.sh --clean` | `scripts/build-macos.sh --clean` |
| Build with ASIO | `pwsh scripts/build.ps1 -Asio` | not applicable | not applicable |

Pass audio files on the command line to start with tracks already on the decks, which is far
faster than clicking through a file dialog while testing:

```
scripts/build.sh --run track-a.wav track-b.wav
```

ASIO needs Steinberg's SDK, which is headers and cannot be shipped with anything. An ASIO
*driver* such as ASIO4ALL is not the SDK. See the README.

## Continuous integration

Everything runs on GitHub's machines, which are free for public projects. The code reaches GitHub
through Gitea's push mirror. Gitea reads the same files, so the jobs that start by themselves are
skipped anywhere but GitHub: its own runner is the laptop it lives on.

`.github/workflows/build.yml` runs on pushes to `main` and `testing`, on pull requests on GitHub,
and on demand from the Actions tab. The README has a button per system and branch. GitHub's own
badges cover a whole workflow, so they are drawn by shields.io, which finds each job by its name.

| Job | Runs on |
| --- | --- |
| fedora | `fedora:latest` container |
| debian | `debian:stable` container |
| windows | `windows-2022`, with OpenVINO |
| macos | `macos-15` for Apple Silicon, with ONNX Runtime, and `macos-15-intel` for Intel |

A release's files come from three more workflows, each started by hand:

| Workflow | Runs on | Makes |
| --- | --- | --- |
| `package-fedora.yml` | a `fedora` container | the Fedora RPM |
| `package-windows.yml` | `windows-2022` | the Windows zip |
| `package-macos.yml` | `macos-15` and `macos-15-intel` | both Mac images |

| Detail | Why |
| --- | --- |
| Windows and macOS are checked on each push | 0.2.0 was tagged without anyone noticing that it did not compile on Windows (#55). A Windows job was once removed because its runner was a desktop someone works on; GitHub's machines have nobody typing on them |
| A workflow has to be on `main` to get a button | GitHub lists only the default branch's workflows. So a new or changed packaging workflow goes to `main` as well as `testing`, and takes the commit to build as an input rather than building `main` |
| The mirror's GitHub token needs the `workflow` scope | GitHub refuses a push that adds or changes a file in `.github/workflows` from a token without it, and the mirror then falls behind |
| Gitea fetches GitHub's results | Gitea's own copies of the jobs are skipped and count as passing, so a failure on GitHub never showed there. GitHub's machines cannot report to Gitea either, since Cloudflare turns them away as bots, so a timer on the Gitea server asks GitHub for each system's result and puts it on the commit |
| A cancelled job is not a pass | At the end of 2026 GitHub ran short of Apple Silicon machines, and `macos-arm64` was often cancelled after 15 minutes without ever starting. The job's annotations, at `check-runs/<job id>/annotations` in GitHub's API, say "not acquired by Runner" when that is why. It is run again, from the Actions tab or with an empty commit, until it has actually built and passed |
| A green Mac proves nothing for the rest | Apple's compiler accepts code that GCC and MSVC refuse. Four pushes in a row once built on the Macs and broke Windows, Fedora and Debian. Wait for every system's job before calling a change done |

### Restoring the Windows runner

Nothing needs this now. It is kept for anyone running these builds on a Gitea of their own, where
the job is a checkout followed by `./scripts/build.ps1 -Config RelWithDebInfo -Test` in `pwsh`. On a
machine nobody is working on, with Build Tools, git and Node installed:

```
pwsh scripts/setup-windows-runner.ps1 -Token <registration token>
pwsh scripts/install-runner-service.ps1
```

The token comes from repository Settings, then Actions, then Runners. The label is
`windows-latest:host`, where `:host` is what makes jobs run on the machine rather than in a
container. The second script installs it as the `GiteaRunner` service via NSSM, which is needed
because the runner is a console program that does not speak to the service control manager;
`-Uninstall` undoes it. Manage it with `Get-Service`, `Restart-Service`, or
`Stop-Service GiteaRunner; Set-Service GiteaRunner -StartupType Manual` to stop it eating the
machine. Logs are in `C:\gitea-runner\logs`, where `runner.err.log` is the interesting file
because progress goes to stderr; a last result of `0xC000013A` means the session ended rather
than a crash.

Two things about it are worth knowing in advance.

**Workspaces must stay in `C:\gitea-runner\work`, as set in `config.yaml`.** This is not a
tidiness preference. The service runs as `LocalSystem`, whose home is under
`C:\Windows\System32`. Visual Studio ships a 32-bit CMake, and a 32-bit process reading a path
under `System32` is silently redirected by WOW64 to `SysWOW64`, where the checkout is not. It
presents as CMake claiming the source directory does not exist, eleven seconds into a job whose
checkout plainly succeeded.

**`LocalSystem` is privileged, and so is every job it runs.** No stored password, but worth
knowing before pointing this repository's CI at code you have not read.

### Reading a failed job's log

With GitHub's command line tool, signed in to any account:

```
gh run view <run> --repo s4turns/opendj --log-failed
```

The run's number is in its address, and `gh run list --repo s4turns/opendj` lists them.

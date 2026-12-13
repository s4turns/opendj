/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <cstdint>
#include <vector>

namespace opendj
{

/** The picture of a CD+G karaoke track: what the screen shows at any moment
    of the song.

    CD+G is the lyrics format of karaoke discs, and of the MP3+G pairs ripped
    from them, where a `.cdg` file sits beside the audio under the same name.
    The file is nothing but 24-byte packets, 300 of them a second from the
    first moment of the audio, each one a small drawing instruction: fill the
    screen, load colours, draw or XOR a 6 by 12 tile, scroll. So the picture
    at any moment is every packet up to that moment applied in order, and
    depends on nothing but the playhead, which is what lets it follow a deck
    through scratching, loops, cues and tempo changes without trying.

    Going backwards would mean starting from the beginning again, so the
    screen is kept every few seconds when the track is loaded, and a jump
    back starts from the nearest one before it.

    Nothing here touches the audio thread or knows about images: the picture
    is colour indexes and a palette, and the window that shows it makes the
    image. Message thread, or any one thread at a time.

    Written from Jim Bumgardner's "CD+G Revealed" and FFmpeg's cdgraphics
    decoder, since the standard itself is sold rather than published, and
    checked picture for picture against FFmpeg on random files.
*/
class CdgTrack
{
public:
    /** The whole screen, border included. */
    static constexpr int width = 300;
    static constexpr int height = 216;

    /** The border the lyrics never reach. */
    static constexpr int borderWidth = 6;
    static constexpr int borderHeight = 12;

    static constexpr int packetBytes = 24;
    static constexpr int packetsPerSecond = 300;

    /** The longest track loaded: an hour, as for audio, which is 26 MB. */
    static constexpr juce::int64 largestBytes = (juce::int64) packetBytes * packetsPerSecond * 60 * 60;

    CdgTrack();
    CdgTrack (CdgTrack&&) = default;
    CdgTrack& operator= (CdgTrack&&) = default;

    /** Takes a whole file's bytes. False, and nothing loaded, if it is not one:
        empty, too large, or without a single drawing instruction. A last
        packet cut short is left off. */
    bool load (const juce::MemoryBlock& data);

    /** Reads `file`. */
    bool loadFile (const juce::File& file);

    /** The `.cdg` beside an audio file, under the same name in any case, or
        an invalid file when there is none. */
    static juce::File findBeside (const juce::File& audioFile);

    bool isLoaded() const noexcept { return ! packets.empty(); }
    int getNumPackets() const noexcept { return (int) (packets.size() / packetBytes); }
    double getLengthSeconds() const noexcept { return getNumPackets() / (double) packetsPerSecond; }

    /** Brings the screen to how it looks `seconds` into the song. Before the
        start it is blank. True when the picture may have changed: false
        when nothing but empty packets lay between. */
    bool seek (double seconds);

    /** The packets applied so far: the screen is as it is after this many. */
    int getPosition() const noexcept { return applied; }

    /** Colour indexes, a row at a time, `width` by `height`. */
    const std::uint8_t* getPixels() const noexcept { return screen.pixels.data(); }

    /** Colour `index` as 0xRRGGBB. */
    std::uint32_t getColour (int index) const noexcept { return screen.palette[(size_t) (index & 15)]; }

    std::uint32_t getPixelColour (int x, int y) const noexcept
    {
        return getColour (screen.pixels[(size_t) (y * width + x)]);
    }

private:
    struct Screen
    {
        std::array<std::uint8_t, (size_t) (width * height)> pixels {};
        std::array<std::uint32_t, 16> palette {};
        int hScroll = 0;    ///< the fine offset last scrolled to, 0 to 5
        int vScroll = 0;    ///< 0 to 11
    };

    /** Each true when it may have changed the picture: most packets in a
        file are empty, and a screen that has not changed is not redrawn. */
    static bool apply (Screen& screen, const std::uint8_t* packet);
    static void fill (Screen& screen, int colour, bool borderOnly);
    static bool tile (Screen& screen, const std::uint8_t* data, bool exclusiveOr);
    static bool scroll (Screen& screen, const std::uint8_t* data, bool wrap);
    static void loadColours (Screen& screen, const std::uint8_t* data, int first);

    std::vector<std::uint8_t> packets;
    Screen screen;
    int applied = 0;

    /** The screen every `keptEvery` packets, from the start. */
    std::vector<Screen> kept;
    int keptEvery = 1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CdgTrack)
};

} // namespace opendj

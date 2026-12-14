/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "ui/FramePixels.h"

#include <catch2/catch_test_macros.hpp>

#include <juce_events/juce_events.h>

#include <vector>

namespace
{
    // Red, green and blue all different and all moving, so a swapped pair of
    // channels or a row out of place cannot come out right by accident.
    std::vector<unsigned char> gradient (int width, int height)
    {
        std::vector<unsigned char> rgb ((size_t) width * (size_t) height * 3);

        for (int y = 0; y < height; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                auto* pixel = rgb.data() + ((size_t) y * (size_t) width + (size_t) x) * 3;
                pixel[0] = (unsigned char) (40 + x * 3);
                pixel[1] = (unsigned char) (10 + y * 5);
                pixel[2] = (unsigned char) (200 - x - y);
            }
        }

        return rgb;
    }
}

TEST_CASE ("a visuals frame lands in the image opaque and in its own colours", "[visual]")
{
    juce::ScopedJuceInitialiser_GUI gui;

    // 54 wide: three bytes a pixel is not a multiple of four, as a broadcast
    // of 854 is not, so the image's rows are padded and the frame's are not.
    constexpr int width = 54, height = 30;
    const auto rgb = gradient (width, height);

    juce::Image image;
    opendj::framepixels::copyRgbFrame (rgb.data(), width, height, image);

    REQUIRE (image.getWidth() == width);
    REQUIRE (image.getHeight() == height);

    for (int y = 0; y < height; ++y)
    {
        for (int x = 0; x < width; ++x)
        {
            const auto* expected = rgb.data() + ((size_t) y * (size_t) width + (size_t) x) * 3;
            const auto actual = image.getPixelAt (x, y);

            INFO ("x " << x << ", y " << y);
            REQUIRE (actual.getAlpha() == 255);
            REQUIRE (actual.getRed() == expected[0]);
            REQUIRE (actual.getGreen() == expected[1]);
            REQUIRE (actual.getBlue() == expected[2]);
        }
    }
}

TEST_CASE ("a visuals frame drawn over black shows its colours, not black", "[visual]")
{
    juce::ScopedJuceInitialiser_GUI gui;

    constexpr int width = 54, height = 30;
    const auto rgb = gradient (width, height);

    juce::Image frame;
    opendj::framepixels::copyRgbFrame (rgb.data(), width, height, frame);

    // As the panel draws it: black first, then the frame over it, one pixel
    // of the frame to one of the screen.
    juce::Image screen (juce::Image::ARGB, width, height, true);

    {
        juce::Graphics g (screen);
        g.fillAll (juce::Colours::black);
        g.drawImageAt (frame, 0, 0);
    }

    for (const auto [x, y] : { std::pair { 0, 0 }, std::pair { 20, 7 }, std::pair { 53, 29 } })
    {
        const auto* expected = rgb.data() + ((size_t) y * (size_t) width + (size_t) x) * 3;
        const auto actual = screen.getPixelAt (x, y);

        INFO ("x " << x << ", y " << y);
        REQUIRE (actual.getRed() == expected[0]);
        REQUIRE (actual.getGreen() == expected[1]);
        REQUIRE (actual.getBlue() == expected[2]);
    }
}

TEST_CASE ("a visuals frame of a new size replaces the image", "[visual]")
{
    juce::ScopedJuceInitialiser_GUI gui;

    juce::Image image (juce::Image::RGB, 8, 8, true);

    const auto small = gradient (16, 9);
    opendj::framepixels::copyRgbFrame (small.data(), 16, 9, image);
    REQUIRE (image.getFormat() == juce::Image::ARGB);
    REQUIRE (image.getBounds() == juce::Rectangle<int> (0, 0, 16, 9));

    const auto large = gradient (32, 18);
    opendj::framepixels::copyRgbFrame (large.data(), 32, 18, image);
    REQUIRE (image.getBounds() == juce::Rectangle<int> (0, 0, 32, 18));
    REQUIRE (image.getPixelAt (31, 17).getRed() == large[((size_t) 17 * 32 + 31) * 3]);
}

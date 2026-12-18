/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/
#pragma once

#include <juce_graphics/juce_graphics.h>

namespace opendj::framepixels
{

/** Copies a frame of tightly packed 8-bit RGB, top row first, into an ARGB
    image of the same size, made afresh if the one given is not.

    ARGB and not RGB, because an RGB image is not laid out the same
    everywhere: on Windows and Linux it is three bytes a pixel in BGR order,
    and on a Mac it is four, RGB and a fourth byte. Written as three bytes,
    that fourth one stayed zero, and the Mac drew every pixel as fully
    transparent, so the visuals were a black window. An ARGB pixel is the
    same four bytes on every system, and PixelARGB knows their order.

    Row by row into the image's own memory, rather than a pixel at a time
    through setPixelAt, which would be thirty million calls a second at
    1080p. */
inline void copyRgbFrame (const unsigned char* rgb, int width, int height, juce::Image& image)
{
    if (! image.isValid() || image.getFormat() != juce::Image::ARGB
        || image.getWidth() != width || image.getHeight() != height)
        image = juce::Image (juce::Image::ARGB, width, height, false);

    juce::Image::BitmapData bitmap (image, juce::Image::BitmapData::writeOnly);

    for (int y = 0; y < height; ++y)
    {
        const auto* source = rgb + (size_t) y * (size_t) width * 3;
        auto* destination = bitmap.getLinePointer (y);

        for (int x = 0; x < width; ++x)
            reinterpret_cast<juce::PixelARGB*> (destination + x * bitmap.pixelStride)
                ->setARGB (255, source[x * 3 + 0], source[x * 3 + 1], source[x * 3 + 2]);
    }
}

} // namespace opendj::framepixels

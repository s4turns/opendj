#!/usr/bin/env python3
#
# This file is part of OpenDJ. See LICENSE for terms(GPLv3 or later).
# Copyright(C) 2026 The OpenDJ contributors.
#
# Writes a CD+G karaoke file, to try karaoke without a karaoke disc: lyrics
# that come up a page at a time and turn yellow a word at a time, the way a
# disc's do. Put it beside any track under the same name, load the track, and
# open the Karaoke window.
#
#     python3 scripts/make-karaoke.py song.cdg [--lyrics lines.txt] [--seconds 60]
#
# Without --lyrics, a made-up verse is used. A lyrics file has one line to a
# line of text, each starting with the second it is sung at:
#
#     4.0 Here is the first line
#     8.5 and here the second
#
# Two lines go on a page, and each word is lit in turn from the moment its
# line starts to the moment the next one does. Letters, all in capitals, digits
# and a little punctuation only; anything else comes out as a space.

import argparse
import sys

PACKETS_PER_SECOND = 300

# Colours, four bits a channel.
BACKGROUND, WAITING, SUNG, BORDER, TITLE = 0, 1, 2, 3, 4
PALETTE = [0x014, 0xeee, 0xfd0, 0x125, 0x8cf, 0, 0, 0]

# Five by seven letters, drawn twice the size: each takes a cell two tiles
# wide and two high, 12 by 24 pixels, so a line holds 24 of them.
FONT = {
    'A': ["01110", "10001", "10001", "11111", "10001", "10001", "10001"],
    'B': ["11110", "10001", "10001", "11110", "10001", "10001", "11110"],
    'C': ["01110", "10001", "10000", "10000", "10000", "10001", "01110"],
    'D': ["11110", "10001", "10001", "10001", "10001", "10001", "11110"],
    'E': ["11111", "10000", "10000", "11110", "10000", "10000", "11111"],
    'F': ["11111", "10000", "10000", "11110", "10000", "10000", "10000"],
    'G': ["01110", "10001", "10000", "10111", "10001", "10001", "01111"],
    'H': ["10001", "10001", "10001", "11111", "10001", "10001", "10001"],
    'I': ["01110", "00100", "00100", "00100", "00100", "00100", "01110"],
    'J': ["00111", "00010", "00010", "00010", "00010", "10010", "01100"],
    'K': ["10001", "10010", "10100", "11000", "10100", "10010", "10001"],
    'L': ["10000", "10000", "10000", "10000", "10000", "10000", "11111"],
    'M': ["10001", "11011", "10101", "10101", "10001", "10001", "10001"],
    'N': ["10001", "10001", "11001", "10101", "10011", "10001", "10001"],
    'O': ["01110", "10001", "10001", "10001", "10001", "10001", "01110"],
    'P': ["11110", "10001", "10001", "11110", "10000", "10000", "10000"],
    'Q': ["01110", "10001", "10001", "10001", "10101", "10010", "01101"],
    'R': ["11110", "10001", "10001", "11110", "10100", "10010", "10001"],
    'S': ["01111", "10000", "10000", "01110", "00001", "00001", "11110"],
    'T': ["11111", "00100", "00100", "00100", "00100", "00100", "00100"],
    'U': ["10001", "10001", "10001", "10001", "10001", "10001", "01110"],
    'V': ["10001", "10001", "10001", "10001", "10001", "01010", "00100"],
    'W': ["10001", "10001", "10001", "10101", "10101", "10101", "01010"],
    'X': ["10001", "10001", "01010", "00100", "01010", "10001", "10001"],
    'Y': ["10001", "10001", "01010", "00100", "00100", "00100", "00100"],
    'Z': ["11111", "00001", "00010", "00100", "01000", "10000", "11111"],
    '0': ["01110", "10001", "10011", "10101", "11001", "10001", "01110"],
    '1': ["00100", "01100", "00100", "00100", "00100", "00100", "01110"],
    '2': ["01110", "10001", "00001", "00010", "00100", "01000", "11111"],
    '3': ["11111", "00010", "00100", "00010", "00001", "10001", "01110"],
    '4': ["00010", "00110", "01010", "10010", "11111", "00010", "00010"],
    '5': ["11111", "10000", "11110", "00001", "00001", "10001", "01110"],
    '6': ["00110", "01000", "10000", "11110", "10001", "10001", "01110"],
    '7': ["11111", "00001", "00010", "00100", "01000", "01000", "01000"],
    '8': ["01110", "10001", "10001", "01110", "10001", "10001", "01110"],
    '9': ["01110", "10001", "10001", "01111", "00001", "00010", "01100"],
    '.': ["00000", "00000", "00000", "00000", "00000", "01100", "01100"],
    ',': ["00000", "00000", "00000", "00000", "01100", "00100", "01000"],
    '!': ["00100", "00100", "00100", "00100", "00100", "00000", "00100"],
    '?': ["01110", "10001", "00001", "00010", "00100", "00000", "00100"],
    "'": ["01100", "00100", "01000", "00000", "00000", "00000", "00000"],
    '-': ["00000", "00000", "00000", "11111", "00000", "00000", "00000"],
    ' ': ["00000"] * 7,
}

DEMO_TITLE = "OPENDJ KARAOKE"
DEMO_LYRICS = [
    (4.0, "The lights are low"),
    (8.0, "the speakers hum"),
    (12.0, "a test of words"),
    (16.0, "for songs to come"),
    (20.0, "So sing along"),
    (24.0, "and watch them glow"),
    (28.0, "from white to gold"),
    (32.0, "as on you go"),
]

COLUMNS = 24            # letters to a line
FIRST_COLUMN_TILE = 1   # inside the left border
LINE_ROWS = [6, 10]     # the tile row each line of a page starts on
TITLE_ROW = 2


class Cdg:
    def __init__(self):
        self.packets = []

    def at(self, seconds):
        """Pads with empty packets up to `seconds`, so what comes next happens
        then, or as soon after as the packets before it allow."""
        wanted = int(seconds * PACKETS_PER_SECOND)

        while len(self.packets) < wanted:
            self.packets.append(bytes(24))

    def packet(self, instruction, data):
        data = list(data) + [0] * (16 - len(data))
        self.packets.append(bytes([9, instruction, 0, 0] + [b & 0x3f for b in data] + [0, 0, 0, 0]))

    def colours(self):
        data = []

        for colour in PALETTE:
            r, g, b = (colour >> 8) & 15, (colour >> 4) & 15, colour & 15
            data += [(r << 2) | (g >> 2), ((g & 3) << 4) | b]

        self.packet(30, data)

    def clear(self):
        self.packet(1, [BACKGROUND])    # the whole screen
        self.packet(2, [BORDER])        # then its edge

    def letter(self, character, column, row, colour):
        """One letter, as the four tiles of its cell."""
        glyph = FONT.get(character.upper(), FONT[' '])

        # The letter's pixels in a 12 by 24 cell: twice the size, a pixel in
        # from the left and five down, so lines and letters have room.
        cell = [[0] * 12 for _ in range(24)]

        for y, line in enumerate(glyph):
            for x, bit in enumerate(line):
                if bit == '1':
                    for dy in(0, 1):
                        for dx in(0, 1):
                            cell[5 + 2 * y + dy][1 + 2 * x + dx] = 1

        for tile_y in(0, 1):
            for tile_x in(0, 1):
                lines = []

                for y in range(12):
                    bits = 0

                    for x in range(6):
                        bits = (bits << 1) | cell[tile_y * 12 + y][tile_x * 6 + x]

                    lines.append(bits)

                self.packet(6, [BACKGROUND, colour, row + tile_y, FIRST_COLUMN_TILE + 2 * column + tile_x] + lines)

    def text(self, words, row, colour):
        line = words[:COLUMNS]
        start = (COLUMNS - len(line)) // 2

        for i, character in enumerate(line):
            if character != ' ':
                self.letter(character, start + i, row, colour)

        return start

    def data(self):
        return b"".join(self.packets)


def read_lyrics(path):
    lyrics = []

    with open(path, encoding="utf-8") as lines:
        for number, line in enumerate(lines, 1):
            line = line.strip()

            if not line or line.startswith('#'):
                continue

            when, _, words = line.partition(' ')

            try:
                lyrics.append((float(when), words.strip()))
            except ValueError:
                sys.exit(f"{path}, line {number}: expected the second first, as in '4.0 some words'")

    return sorted(lyrics)


def main():
    parser = argparse.ArgumentParser(description="Write a CD+G karaoke file.")
    parser.add_argument("output", help="the .cdg file to write, named as the track it goes with")
    parser.add_argument("--lyrics", help="a file of lines, each starting with the second it is sung at")
    parser.add_argument("--title", default=None, help="shown before the first line")
    parser.add_argument("--seconds", type=float, default=None, help="how long the file runs; past the last line by default")
    args = parser.parse_args()

    lyrics = read_lyrics(args.lyrics) if args.lyrics else DEMO_LYRICS
    title = args.title if args.title is not None else ("" if args.lyrics else DEMO_TITLE)

    if not lyrics:
        sys.exit("No lyrics.")

    end = args.seconds if args.seconds is not None else lyrics[-1][0] + 6.0

    cdg = Cdg()
    cdg.colours()
    cdg.clear()

    if title:
        cdg.text(title, TITLE_ROW, TITLE)

    for page in range(0, len(lyrics), 2):
        lines = lyrics[page:page + 2]

        # The page goes up a little before its first line is sung, so there
        # is time to read it.
        cdg.at(max(0.0, lines[0][0] - 2.0))
        cdg.clear()
        starts = [cdg.text(words, LINE_ROWS[i], WAITING) for i, (_, words) in enumerate(lines)]

        # The next page goes up two seconds before it is sung, so this page's
        # last word must be lit before then, or the page is gone as it lights.
        next_page = lyrics[page + 2][0] - 2.0 if page + 2 < len(lyrics) else None

        for i, (when, words) in enumerate(lines):
            following = lyrics[page + i + 1][0] if page + i + 1 < len(lyrics) else when + 4.0

            if next_page is not None and i == len(lines) - 1:
                following = max(when, min(following, next_page))
            spoken = [(position, word) for position, word in enumerate_words(words[:COLUMNS])]

            for n, (position, word) in enumerate(spoken):
                cdg.at(when + (following - when) * n / max(1, len(spoken)))

                for k, character in enumerate(word):
                    if character != ' ':
                        cdg.letter(character, starts[i] + position + k, LINE_ROWS[i], SUNG)

    cdg.at(end)

    with open(args.output, "wb") as out:
        out.write(cdg.data())

    print(f"{args.output}: {len(cdg.packets) / PACKETS_PER_SECOND:.1f} seconds, {len(lyrics)} lines")


def enumerate_words(line):
    """Each word with the column it starts at."""
    position = 0

    for word in line.split(' '):
        if word:
            yield position, word

        position += len(word) + 1


if __name__ == "__main__":
    main()

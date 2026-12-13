/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
*/

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "library/ITunesImport.h"

using Catch::Matchers::WithinAbs;

namespace
{
    /** A library as Music writes one, with a file that exists. */
    struct Fixture
    {
        Fixture()
        {
            folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getChildFile ("opendj-itunes-test-" + juce::String (juce::Random::getSystemRandom().nextInt64()));
            REQUIRE (folder.createDirectory());
            yeah = folder.getChildFile ("Boys Noize & Friends - Yeah.mp3");
            REQUIRE (yeah.replaceWithText ("not really audio"));
        }

        ~Fixture() { folder.deleteRecursively(); }

        static juce::String track (int id, const juce::String& name, const juce::String& location, const juce::String& more)
        {
            return "<key>" + juce::String (id) + "</key><dict><key>Track ID</key><integer>" + juce::String (id)
                 + "</integer><key>Name</key><string>" + name + "</string>" + more
                 + "<key>Location</key><string>" + location + "</string></dict>";
        }

        /** "C:\Music" is written "file:///C:/Music" on Windows. */
        static juce::String locationOf (const juce::File& file)
        {
            const auto path = file.getFullPathName().replaceCharacter ('\\', '/');
            return (path.startsWithChar ('/') ? "file://" : "file:///") + path;
        }

        /** Somewhere no file is, as a whole path on this system. */
        static juce::File nowhere (const juce::String& name)
        {
           #if JUCE_WINDOWS
            return juce::File ("C:\\nowhere\\" + name);
           #else
            return juce::File ("/nowhere/" + name);
           #endif
        }

        juce::String xml() const
        {
            const auto location = locationOf (yeah).replace (" ", "%20").replace ("&", "&amp;");

            return R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple Computer//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>Major Version</key><integer>1</integer>
  <key>Show Content Ratings</key><true/>
  <key>Tracks</key>
  <dict>)"
                + track (101, "Yeah &amp; No", location,
                         "<key>Artist</key><string>Boys Noize</string><key>Album</key><string>Oi Oi Oi</string>"
                         "<key>Genre</key><string>Electro</string><key>Total Time</key><integer>312500</integer>"
                         "<key>Comments</key><string>peak time</string><key>Rating</key><integer>80</integer>"
                         "<key>Compilation</key><true/>")
                + track (102, "Guessed", locationOf (nowhere ("Guessed.mp3")),
                         "<key>Rating</key><integer>100</integer><key>Rating Computed</key><true/>")
                + track (103, "Talk", locationOf (nowhere ("Talk.mp3")), "<key>Podcast</key><true/>")
                + track (104, "Film", locationOf (nowhere ("Film.m4v")), "<key>Has Video</key><true/>")
                + R"(<key>105</key><dict><key>Track ID</key><integer>105</integer><key>Name</key><string>In the cloud</string></dict>
  </dict>
  <key>Playlists</key>
  <array>
    <dict><key>Name</key><string>Library</string><key>Master</key><true/><key>Playlist Persistent ID</key><string>A0</string>
      <key>Playlist Items</key><array><dict><key>Track ID</key><integer>101</integer></dict></array></dict>
    <dict><key>Name</key><string>Music</string><key>Distinguished Kind</key><integer>4</integer><key>Playlist Persistent ID</key><string>A1</string>
      <key>Playlist Items</key><array><dict><key>Track ID</key><integer>101</integer></dict></array></dict>
    <dict><key>Name</key><string>Techno</string><key>Folder</key><true/><key>Playlist Persistent ID</key><string>A2</string>
      <key>Playlist Items</key><array><dict><key>Track ID</key><integer>101</integer></dict></array></dict>
    <dict><key>Name</key><string>Peak</string><key>Playlist Persistent ID</key><string>A3</string><key>Parent Persistent ID</key><string>A2</string>
      <key>Playlist Items</key><array><dict><key>Track ID</key><integer>102</integer></dict><dict><key>Track ID</key><integer>101</integer></dict>
      <dict><key>Track ID</key><integer>105</integer></dict></array></dict>
    <dict><key>Name</key><string>Empty</string><key>Playlist Persistent ID</key><string>A4</string></dict>
    <dict><key>Name</key><string>Round</string><key>Playlist Persistent ID</key><string>A5</string><key>Parent Persistent ID</key><string>A5</string>
      <key>Playlist Items</key><array><dict><key>Track ID</key><integer>101</integer></dict></array></dict>
  </array>
</dict>
</plist>)";
        }

        juce::File folder, yeah;
    };
}

TEST_CASE ("a Music library is read into tracks and playlists", "[library][itunes]")
{
    Fixture fixture;
    const auto collection = opendj::ITunesImport::parse (fixture.xml());

    REQUIRE (collection.error.isEmpty());
    REQUIRE (collection.tracks.size() == 2);    // no podcast, film, or song in the cloud

    const auto& yeah = collection.tracks[0];
    REQUIRE (yeah.file == fixture.yeah);
    REQUIRE (yeah.title == "Yeah & No");
    REQUIRE (yeah.artist == "Boys Noize");
    REQUIRE (yeah.album == "Oi Oi Oi");
    REQUIRE (yeah.genre == "Electro");
    REQUIRE (yeah.comment == "peak time");
    REQUIRE (yeah.rating == 4);
    REQUIRE_THAT (yeah.durationSeconds, WithinAbs (312.5, 1.0e-9));
    REQUIRE_FALSE (yeah.hasGrid);

    // A rating it made up from the album's is not one.
    REQUIRE (collection.tracks[1].rating == 0);

    // Its own lists, folders and empty ones are not playlists, and one said to
    // be inside itself is not gone round for ever.
    REQUIRE (collection.playlists.size() == 2);
    REQUIRE (collection.playlists[0].name == "Techno / Peak");
    REQUIRE (collection.playlists[0].files == std::vector<juce::File> { Fixture::nowhere ("Guessed.mp3"), fixture.yeah });
    REQUIRE (collection.playlists[1].name == "Round");
}

TEST_CASE ("importing a Music library leaves the analysing to the analyser", "[library][itunes]")
{
    Fixture fixture;
    opendj::Library library;
    REQUIRE (library.open (fixture.folder.getChildFile ("library.sqlite")).wasOk());

    const auto summary = opendj::importCollection (library, opendj::ITunesImport::parse (fixture.xml()));
    REQUIRE (summary.tracksImported == 1);
    REQUIRE (summary.tracksMissing == 1);
    REQUIRE (summary.playlistsImported == 2);
    REQUIRE (summary.describe().contains ("the path Music has"));

    const auto yeah = library.findTrack (fixture.yeah);
    REQUIRE (yeah.has_value());
    REQUIRE (yeah->title == "Yeah & No");
    REQUIRE (yeah->rating == 4);
    REQUIRE (yeah->comment == "peak time");
    REQUIRE_FALSE (yeah->analysed);
    REQUIRE (library.tracksNeedingAnalysis (10) == std::vector<juce::File> { fixture.yeah });
    library.close();
}

TEST_CASE ("something that is not a Music library says so", "[library][itunes]")
{
    REQUIRE (opendj::ITunesImport::parse ("<DJ_PLAYLISTS/>").error.isNotEmpty());
    REQUIRE (opendj::ITunesImport::parse ("<plist version=\"1.0\"><dict/></plist>").error.isNotEmpty());
    REQUIRE (opendj::ITunesImport::parse ("<plist version=\"1.0\"/>").error.isNotEmpty());
    REQUIRE (opendj::ITunesImport::parse ("not xml at all").error.isNotEmpty());
    REQUIRE (opendj::ITunesImport::read (juce::File ("/no/such/library.xml")).error.isNotEmpty());
}

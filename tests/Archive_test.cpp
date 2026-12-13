/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "online/ArchiveClient.h"

#include <deque>
#include <map>
#include <mutex>

using Catch::Matchers::WithinAbs;
namespace archive = opendj::archive;

namespace
{
    // Shaped as the Archive's own answers are, with made-up names.
    const char* searchAnswer = R"({
        "responseHeader": { "status": 0 },
        "response": { "numFound": 1234, "start": 0, "docs": [
            { "identifier": "night-bus-first-light", "title": "First Light", "creator": "Night Bus",
              "licenseurl": "http://creativecommons.org/licenses/by-nc-nd/3.0/", "downloads": 5120 },
            { "identifier": "various_lanterns", "title": ["Lanterns", "Vol. 1"], "creator": ["A", "B"], "downloads": 7 },
            { "identifier": "../../etc/passwd", "title": "Not an identifier" },
            { "identifier": "no-title" }
        ] } })";

    const char* detailsAnswer = R"({
        "metadata": { "identifier": "night-bus-first-light", "title": "First Light", "creator": "Night Bus",
                      "licenseurl": "https://creativecommons.org/licenses/by/4.0/" },
        "files": [
            { "name": "02 Second.flac", "source": "original", "format": "Flac", "length": "301.5", "size": "40000000",
              "title": "Second", "artist": "Night Bus", "track": "2/3" },
            { "name": "02 Second.mp3", "source": "derivative", "original": "02 Second.flac", "format": "VBR MP3",
              "length": "05:01", "size": "7000000" },
            { "name": "01 First.mp3", "source": "original", "format": "VBR MP3", "length": "262.28", "size": "6294846",
              "title": "First", "artist": "Guest", "track": "1" },
            { "name": "01 First.ogg", "source": "derivative", "original": "01 First.mp3", "format": "Ogg Vorbis",
              "length": "261.8", "size": "3398129" },
            { "name": "01 First.png", "source": "derivative", "original": "01 First.mp3", "format": "PNG", "size": "8457" },
            { "name": "03 Long.mp3", "source": "original", "format": "VBR MP3", "length": "2:00:00", "size": "100000000",
              "title": "Long", "track": "3" },
            { "name": "cover.jpg", "source": "original", "format": "JPEG", "size": "1000" },
            { "name": "04 Odd.shn", "source": "original", "format": "Shorten", "size": "1000", "title": "Odd", "track": "4" },
            { "name": "04 Odd_64kb.mp3", "source": "derivative", "original": "04 Odd.shn", "format": "64Kbps MP3",
              "length": "60", "size": "480000" },
            { "name": "disc 2/05 Fifth.mp3", "source": "original", "format": "MP3", "length": "120", "title": "Fifth", "track": "5" }
        ] })";

    /** Answers from a table instead of the network, and keeps what it was asked. */
    struct FakeTransport final : public opendj::HttpTransport
    {
        Result fetch (const juce::URL& url, juce::OutputStream& into, juce::int64 maxBytes,
                      const std::function<bool (juce::int64, juce::int64)>& keepGoing) override
        {
            const auto address = url.toString (true);

            {
                // A search and an item are fetched on threads of their own.
                std::lock_guard<std::mutex> lock (mutex);
                asked.push_back (address);
            }

            for (const auto& [prefix, answer] : answers)
            {
                if (! address.startsWith (prefix))
                    continue;

                if (answer.status != 200)
                    return { false, answer.status, "refused " + juce::String (answer.status) };

                if ((juce::int64) answer.body.getSize() > maxBytes)
                    return { false, 200, "too large" };

                const auto half = answer.body.getSize() / 2;
                into.write (answer.body.getData(), half);

                if (! keepGoing ((juce::int64) half, (juce::int64) answer.body.getSize()) || answer.cutShort)
                    return { false, 200, "The connection was lost." };

                into.write (static_cast<const char*> (answer.body.getData()) + half, answer.body.getSize() - half);
                return { true, 200, {} };
            }

            return { false, 0, "The Internet Archive could not be reached." };
        }

        struct Answer
        {
            juce::MemoryBlock body;
            int status = 200;
            bool cutShort = false;
        };

        static Answer text (const juce::String& body, int status = 200)
        {
            Answer answer;
            answer.body.append (body.toRawUTF8(), body.getNumBytesAsUTF8());
            answer.status = status;
            return answer;
        }

        std::map<juce::String, Answer> answers;
        std::vector<juce::String> asked;
        std::mutex mutex;
    };

    /** A client whose answers wait in a queue until the test takes them. */
    struct Rig
    {
        Rig()
        {
            auto fake = std::make_unique<FakeTransport>();
            transport = fake.get();
            client = std::make_unique<opendj::ArchiveClient> (std::move (fake), [this] (std::function<void()> answer)
            {
                std::lock_guard<std::mutex> lock (mutex);
                waiting.push_back (std::move (answer));
            });
        }

        /** Runs answers as they arrive until `done` says so, or five seconds pass. */
        bool runUntil (const std::function<bool()>& done)
        {
            const auto end = juce::Time::getMillisecondCounter() + 5000;

            while (! done() && juce::Time::getMillisecondCounter() < end)
            {
                std::function<void()> next;

                {
                    std::lock_guard<std::mutex> lock (mutex);

                    if (! waiting.empty())
                    {
                        next = std::move (waiting.front());
                        waiting.pop_front();
                    }
                }

                if (next != nullptr)
                    next();
                else
                    juce::Thread::sleep (2);
            }

            return done();
        }

        FakeTransport* transport = nullptr;
        std::mutex mutex;
        std::deque<std::function<void()>> waiting;
        std::unique_ptr<opendj::ArchiveClient> client;
        juce::TemporaryFile folderName;
    };
}

TEST_CASE ("a search asks for audio only, and for a licence when wanted", "[archive]")
{
    const auto plain = archive::searchUrl ("deep house", false).toString (true);
    const auto licensed = archive::searchUrl ("deep house) OR (mediatype:texts", true, 3).toString (true);

    CHECK (plain.startsWith ("https://archive.org/advancedsearch.php?"));
    CHECK (plain.contains ("mediatype%3Aaudio"));
    CHECK_FALSE (plain.contains ("licenseurl%3A"));
    CHECK (plain.contains ("output=json"));

    // Brackets typed into the search cannot close the one around it.
    CHECK ((licensed.contains ("licenseurl%3A*") || licensed.contains ("licenseurl%3A%2A")));
    CHECK_FALSE (licensed.contains ("%29+OR+%28"));
    CHECK (licensed.contains ("page=3"));
}

TEST_CASE ("an address for a file escapes each part of its name", "[archive]")
{
    CHECK (archive::fileUrl ("night-bus", "disc 2/05 #1?.mp3").toString (false)
           == "https://archive.org/download/night-bus/disc%202/05%20%231%3F.mp3");
    CHECK (archive::detailsUrl ("night-bus").toString (false) == "https://archive.org/metadata/night-bus");
    CHECK (archive::pageUrl ("night-bus").toString (false) == "https://archive.org/details/night-bus");

    CHECK (archive::isPlausibleIdentifier ("Torley_Wong-2.0"));
    CHECK_FALSE (archive::isPlausibleIdentifier (""));
    CHECK_FALSE (archive::isPlausibleIdentifier (".."));
    CHECK_FALSE (archive::isPlausibleIdentifier ("a/b"));
    CHECK_FALSE (archive::isPlausibleIdentifier ("a b"));
    CHECK_FALSE (archive::isPlausibleIdentifier ("a?b=c"));
}

TEST_CASE ("search results are read, and anything not an identifier is dropped", "[archive]")
{
    auto numFound = 0;
    const auto items = archive::parseSearch (searchAnswer, &numFound);

    CHECK (numFound == 1234);
    REQUIRE (items.size() == 3);
    CHECK (items[0].identifier == "night-bus-first-light");
    CHECK (items[0].creator == "Night Bus");
    CHECK (items[0].downloads == 5120);
    CHECK (items[1].title == "Lanterns, Vol. 1");
    CHECK (items[1].creator == "A, B");
    CHECK (items[1].licenceUrl.isEmpty());
    CHECK (items[2].title == "no-title");

    CHECK (archive::parseSearch ("").empty());
    CHECK (archive::parseSearch ("<html>busy</html>").empty());
    CHECK (archive::parseSearch (R"({"response": {"docs": 7}})").empty());
}

TEST_CASE ("an item's tracks are one file each, the best a deck can play", "[archive]")
{
    const auto details = archive::parseDetails (detailsAnswer);

    CHECK (details.title == "First Light");
    CHECK (details.licenceUrl == "https://creativecommons.org/licenses/by/4.0/");
    REQUIRE (details.tracks.size() == 4);

    // In the order the item numbers them. The two-hour one is too long for a deck.
    CHECK (details.tracks[0].fileName == "01 First.mp3");
    CHECK (details.tracks[0].artist == "Guest");
    CHECK_THAT (details.tracks[0].seconds, WithinAbs (262.28, 1.0e-9));

    // The FLAC it was given, over the MP3 made from it.
    CHECK (details.tracks[1].fileName == "02 Second.flac");
    CHECK (details.tracks[1].title == "Second");
    CHECK (details.tracks[1].number == 2);
    CHECK (details.tracks[1].bytes == 40000000);

    // A kind no deck plays, so the copy made from it.
    CHECK (details.tracks[2].fileName == "04 Odd_64kb.mp3");
    CHECK (details.tracks[2].title == "Odd");
    CHECK_THAT (details.tracks[2].seconds, WithinAbs (60.0, 1.0e-9));

    CHECK (details.tracks[3].fileName == "disc 2/05 Fifth.mp3");

    CHECK (archive::parseDetails ("").tracks.empty());
    CHECK (archive::parseDetails (R"({"files": [ {"name": 3}, {}, [] ]})").tracks.empty());
}

TEST_CASE ("a licence is named in a few words", "[archive]")
{
    CHECK (archive::licenceName ("http://creativecommons.org/licenses/by-nc-nd/3.0/us/") == "CC BY-NC-ND 3.0");
    CHECK (archive::licenceName ("https://creativecommons.org/licenses/by/4.0/") == "CC BY 4.0");
    CHECK (archive::licenceName ("http://creativecommons.org/publicdomain/zero/1.0/") == "CC0 (public domain)");
    CHECK (archive::licenceName ("http://creativecommons.org/publicdomain/mark/1.0/") == "Public domain");
    CHECK (archive::licenceName ("") == "");
    CHECK (archive::licenceName ("https://example.org/my-terms") == "https://example.org/my-terms");
}

TEST_CASE ("a fetched file stays inside its folder, whatever its name says", "[archive]")
{
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("opendj-archive-names");

    CHECK (archive::localFile (folder, "item", "disc 2/05 Fifth.mp3") == folder.getChildFile ("item/disc 2/05 Fifth.mp3"));

    for (const auto* hostile : { "../../outside.mp3", "a/../../b.mp3", "/etc/passwd", "..\\..\\x.mp3", ".hidden", "", "/",
                                 "a/./b.mp3", "~", "~/Music/x.mp3", "~root/x.mp3", "a/~/b.mp3" })
    {
        INFO (hostile);
        const auto file = archive::localFile (folder, "item", hostile);
        CHECK ((file == juce::File() || file.isAChildOf (folder.getChildFile ("item"))));
    }

    CHECK (archive::localFile (folder, "item", "../../outside.mp3") == juce::File());

    // JUCE takes a leading '~' for the home folder, which may well hold the
    // download folder, so it would land outside the item and over a file there.
    CHECK (archive::localFile (folder, "item", "~/Music/x.mp3") == juce::File());
    CHECK (archive::localFile (folder, "item", "a/~/b.mp3") == juce::File());
    CHECK (archive::localFile (folder, "item", "a~b.mp3") == folder.getChildFile ("item/a~b.mp3"));

    // The case that mattered: a download folder inside the home folder, where
    // '~' pointed back into it. Only addresses are made here; nothing is written.
    const auto music = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Music");
    CHECK (archive::localFile (music, "item", "~/Music/other-item/x.mp3") == juce::File());
    CHECK (archive::localFile (music, "item", "~/Music/item/x.mp3") == juce::File());
    CHECK (archive::localFile (folder, "../item", "a.mp3") == juce::File());
}

TEST_CASE ("answers nested too deep are not parsed", "[archive]")
{
    CHECK (archive::nestingDepth (R"({"a": [1, {"b": "[[[[["}]})") == 3);

    const auto deep = juce::String::repeatedString ("[", 200000);
    CHECK (archive::nestingDepth (deep) == 200000);
    CHECK (archive::parseSearch (deep).empty());
    CHECK (archive::parseDetails ("{\"files\":" + deep).tracks.empty());

    // JUCE also reads strings in single quotes, so a lone '"' inside one must
    // not hide the brackets after it.
    CHECK (archive::nestingDepth ("['\"', [[[1]]]]") == 4);
    CHECK (archive::nestingDepth ("[\"'\", [[[1]]]]") == 4);
    CHECK (archive::parseSearch ("['\"', " + deep).empty());
}

TEST_CASE ("a search goes through the client and comes back", "[archive]")
{
    Rig rig;
    rig.transport->answers["https://archive.org/advancedsearch.php"] = FakeTransport::text (searchAnswer);

    std::vector<archive::Item> found;
    auto total = -1;
    rig.client->search ("night bus", true, [&] (std::vector<archive::Item> items, int numFound, juce::String error)
    {
        CHECK (error.isEmpty());
        found = std::move (items);
        total = numFound;
    });

    REQUIRE (rig.runUntil ([&] { return total >= 0; }));
    CHECK (total == 1234);
    CHECK (found.size() == 3);
    REQUIRE (rig.transport->asked.size() == 1);
}

TEST_CASE ("being asked to slow down is said, and not tried again at once", "[archive]")
{
    Rig rig;
    rig.transport->answers["https://archive.org/advancedsearch.php"] = FakeTransport::text ("", 429);

    juce::String problem;
    rig.client->search ("x", false, [&] (std::vector<archive::Item>, int, juce::String error) { problem = error; });

    REQUIRE (rig.runUntil ([&] { return problem.isNotEmpty(); }));
    CHECK (rig.transport->asked.size() == 1);
}

TEST_CASE ("a track is fetched whole into its folder, and found there the next time", "[archive]")
{
    Rig rig;
    const auto folder = rig.folderName.getFile();
    juce::MemoryBlock audio;
    audio.setSize (100000);
    audio.fillWith (7);
    rig.transport->answers["https://archive.org/download/"] = { audio, 200, false };

    archive::Track track;
    track.fileName = "disc 2/05 Fifth.mp3";
    track.bytes = 100000;

    juce::File arrived;
    juce::String problem = "none yet";
    rig.client->download ("night-bus", track, folder, {}, [&] (juce::File file, juce::String error) { arrived = file; problem = error; });

    REQUIRE (rig.runUntil ([&] { return problem != "none yet"; }));
    CHECK (problem.isEmpty());
    CHECK (arrived == folder.getChildFile ("night-bus/disc 2/05 Fifth.mp3"));
    CHECK (arrived.getSize() == 100000);
    CHECK_FALSE (arrived.getSiblingFile ("05 Fifth.mp3.part").exists());

    // Already there and whole: nothing is asked for.
    rig.transport->asked.clear();
    problem = "none yet";
    rig.client->download ("night-bus", track, folder, {}, [&] (juce::File file, juce::String error) { arrived = file; problem = error; });
    REQUIRE (rig.runUntil ([&] { return problem != "none yet"; }));
    CHECK (problem.isEmpty());
    CHECK (rig.transport->asked.empty());

    folder.deleteRecursively();
}

TEST_CASE ("a download cut short leaves nothing that looks like a track", "[archive]")
{
    Rig rig;
    const auto folder = rig.folderName.getFile();
    juce::MemoryBlock audio;
    audio.setSize (1000);
    rig.transport->answers["https://archive.org/download/"] = { audio, 200, true };

    archive::Track track;
    track.fileName = "01 First.mp3";

    juce::String problem;
    rig.client->download ("night-bus", track, folder, {}, [&] (juce::File, juce::String error) { problem = error; });

    REQUIRE (rig.runUntil ([&] { return problem.isNotEmpty(); }));
    CHECK_FALSE (folder.getChildFile ("night-bus/01 First.mp3").exists());
    CHECK_FALSE (folder.getChildFile ("night-bus/01 First.mp3.part").exists());
    CHECK_FALSE (rig.client->isDownloading());

    folder.deleteRecursively();
}

TEST_CASE ("a download shorter than the Archive said is not kept", "[archive]")
{
    Rig rig;
    const auto folder = rig.folderName.getFile();
    juce::MemoryBlock audio;
    audio.setSize (1000);
    rig.transport->answers["https://archive.org/download/"] = { audio, 200, false };

    archive::Track track;
    track.fileName = "01 First.mp3";
    track.bytes = 5000;

    juce::String problem;
    rig.client->download ("night-bus", track, folder, {}, [&] (juce::File, juce::String error) { problem = error; });

    REQUIRE (rig.runUntil ([&] { return problem.isNotEmpty(); }));
    CHECK_FALSE (folder.getChildFile ("night-bus/01 First.mp3").exists());
    CHECK_FALSE (folder.getChildFile ("night-bus/01 First.mp3.part").exists());

    folder.deleteRecursively();
}

TEST_CASE ("opening an item does not stop a search, nor a search an item", "[archive]")
{
    Rig rig;
    rig.transport->answers["https://archive.org/advancedsearch.php"] = FakeTransport::text (searchAnswer);
    rig.transport->answers["https://archive.org/metadata/"] = FakeTransport::text (detailsAnswer);

    auto searched = false, opened = false;
    rig.client->search ("x", false, [&] (std::vector<archive::Item>, int, juce::String) { searched = true; });
    rig.client->details ("night-bus-first-light", [&] (archive::ItemDetails, juce::String) { opened = true; });

    REQUIRE (rig.runUntil ([&] { return searched && opened; }));
}

TEST_CASE ("a track with a name that would leave the folder is refused", "[archive]")
{
    Rig rig;
    archive::Track track;
    track.fileName = "../../escape.mp3";

    juce::String problem;
    rig.client->download ("night-bus", track, rig.folderName.getFile(), {}, [&] (juce::File, juce::String error) { problem = error; });

    REQUIRE (rig.runUntil ([&] { return problem.isNotEmpty(); }));
    CHECK (rig.transport->asked.empty());
}

TEST_CASE ("no answer arrives after the client is gone", "[archive]")
{
    Rig rig;
    rig.transport->answers["https://archive.org/advancedsearch.php"] = FakeTransport::text (searchAnswer);

    auto answered = false;
    rig.client->search ("x", false, [&] (std::vector<archive::Item>, int, juce::String) { answered = true; });

    // Let the thread answer into the queue, then let the client go before the
    // answer is run.
    juce::Thread::sleep (300);
    rig.client.reset();
    rig.runUntil ([] { return false; });
    CHECK_FALSE (answered);
}

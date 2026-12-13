/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#pragma once

#include "online/ArchiveCatalogue.h"

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>

#include <atomic>
#include <functional>
#include <memory>

namespace opendj
{

/** How one thing is fetched over HTTP. The real one goes through JUCE; the
    tests have their own, so nothing in them goes near the network. */
class HttpTransport
{
public:
    struct Result
    {
        bool ok = false;
        int status = 0;
        juce::String error;     ///< for a person to read, when not ok
    };

    virtual ~HttpTransport() = default;

    /** Writes the body to `into`, up to maxBytes. `keepGoing` is told how much
        has come and how much there is to come (-1 when unknown), and stops it
        by answering false. */
    virtual Result fetch (const juce::URL& url, juce::OutputStream& into, juce::int64 maxBytes,
                          const std::function<bool (juce::int64, juce::int64)>& keepGoing) = 0;

    /** The real thing, over JUCE's URL streams. */
    static std::unique_ptr<HttpTransport> createDefault();
};

/** Searches the Internet Archive and fetches tracks from it, one search and one
    download at a time, on threads of its own. Every answer comes back on the
    message thread, and none comes after this is gone.

    Nothing is sent anywhere until somebody searches.
*/
class ArchiveClient final
{
public:
    /** How an answer reaches the message thread. Tests run them at once. */
    using Deliver = std::function<void (std::function<void()>)>;

    explicit ArchiveClient (std::unique_ptr<HttpTransport> transport = HttpTransport::createDefault(),
                            Deliver deliver = {});
    ~ArchiveClient();

    /** Replaces any search not yet answered. */
    void search (const juce::String& words, bool licensedOnly,
                 std::function<void (std::vector<archive::Item> items, int numFound, juce::String error)> done);

    /** Replaces any item not yet answered. A search and an item go on
        separately, so neither stops the other. */
    void details (const juce::String& identifier,
                  std::function<void (archive::ItemDetails details, juce::String error)> done);

    /** Fetches a track into a folder, unless a whole copy is there already,
        and answers with the file. It arrives under a temporary name and takes
        its own only once it is whole, so a cut connection never leaves half a
        track looking like a track. Replaces any download not yet finished. */
    void download (const juce::String& identifier, const archive::Track& track, const juce::File& folder,
                   std::function<void (float progress)> progress,
                   std::function<void (juce::File file, juce::String error)> done);

    void cancelDownload();
    bool isDownloading() const noexcept { return downloading.load(); }

private:
    struct Shared;
    class Worker;

    std::shared_ptr<Shared> shared;
    std::unique_ptr<Worker> searcher, opener, fetcher;
    std::atomic<bool> downloading { false };
};

} // namespace opendj

/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "online/ArchiveClient.h"

#include <deque>
#include <mutex>

namespace opendj
{

namespace
{
    /** Saying what this is, as the Archive asks of anything that is not a
        browser. */
    juce::String userAgent()
    {
       #ifdef JUCE_APPLICATION_VERSION_STRING
        return "OpenDJ/" + juce::String (JUCE_APPLICATION_VERSION_STRING);
       #else
        return "OpenDJ";
       #endif
    }

    /** Whether HTTPS can work here. On Linux it is libcurl, which JUCE loads
        the first time it is wanted and then calls without checking, so it is
        looked for first, under the names JUCE looks for. */
    bool httpsAvailable()
    {
       #if JUCE_LINUX || JUCE_BSD
        static const bool found = []
        {
            for (const auto* name : { "libcurl.so", "libcurl.so.4", "libcurl.so.3", "libcurl-gnutls.so.4", "libcurl-gnutls.so.3" })
            {
                juce::DynamicLibrary library;

                if (library.open (name))
                    return true;
            }

            return false;
        }();

        return found;
       #else
        return true;
       #endif
    }

    class JuceTransport final : public HttpTransport
    {
    public:
        Result fetch (const juce::URL& url, juce::OutputStream& into, juce::int64 maxBytes,
                      const std::function<bool (juce::int64, juce::int64)>& keepGoing) override
        {
            Result result;
            int status = 0;

            if (! httpsAvailable())
            {
                result.error = "The Internet Archive needs libcurl, which is not installed.";
                return result;
            }

            auto stream = url.createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                     .withConnectionTimeoutMs (10000)
                                                     .withExtraHeaders ("User-Agent: " + userAgent())
                                                     .withStatusCode (&status)
                                                     .withNumRedirectsToFollow (5));
            result.status = status;

            if (stream == nullptr)
            {
                result.error = "The Internet Archive could not be reached.";
                return result;
            }

            if (status == 429)
            {
                result.error = "The Internet Archive asks for a pause. Try again in a minute.";
                return result;
            }

            if (status != 0 && (status < 200 || status >= 300))
            {
                result.error = "The Internet Archive answered " + juce::String (status) + ".";
                return result;
            }

            const auto total = stream->getTotalLength();

            if (total > maxBytes)
            {
                result.error = "That is larger than a deck can take.";
                return result;
            }

            // A small piece at a time: a read waits until it is full, and
            // whether to carry on is only asked between reads, so this is how
            // long quitting can be kept waiting on a slow connection.
            constexpr int pieceSize = 8192;
            juce::HeapBlock<char> buffer (pieceSize);
            juce::int64 received = 0;

            while (! stream->isExhausted())
            {
                const auto read = stream->read (buffer.get(), pieceSize);

                if (read < 0)
                {
                    result.error = "The connection was lost.";
                    return result;
                }

                if (read == 0)
                {
                    if (stream->isExhausted())
                        break;

                    if (! keepGoing (received, total))
                        return result;

                    continue;
                }

                received += read;

                if (received > maxBytes)
                {
                    result.error = "That is larger than a deck can take.";
                    return result;
                }

                if (! into.write (buffer.get(), (size_t) read))
                {
                    result.error = "It could not be saved. Is the disk full?";
                    return result;
                }

                if (! keepGoing (received, total))
                    return result;
            }

            // A stream that ends early mostly says nothing, so its length is
            // checked too. Fewer bytes than promised, not merely different:
            // an answer the system has unzipped can come to more.
            const auto* web = dynamic_cast<juce::WebInputStream*> (stream.get());

            if ((web != nullptr && web->isError()) || (total > 0 && received < total))
            {
                result.error = "The connection was lost.";
                return result;
            }

            result.ok = true;
            return result;
        }
    };
}

std::unique_ptr<HttpTransport> HttpTransport::createDefault()
{
    return std::make_unique<JuceTransport>();
}

//==============================================================================

/** What the threads and whoever is waiting for answers share. The answers go
    through it, so one that comes after the client is gone goes nowhere. */
struct ArchiveClient::Shared
{
    std::unique_ptr<HttpTransport> transport;
    ArchiveClient::Deliver deliver;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);

    void send (std::function<void()> answer)
    {
        deliver ([stillAlive = alive, reply = std::move (answer)]
        {
            if (stillAlive->load())
                reply();
        });
    }
};

/** A thread that does one job at a time, the latest asked for. */
class ArchiveClient::Worker final : private juce::Thread
{
public:
    explicit Worker (const juce::String& name) : juce::Thread (name) { startThread(); }

    ~Worker() override
    {
        signalThreadShouldExit();
        notify();
        stopThread (20000);
    }

    /** Replaces what is waiting, and asks the job running now to stop. */
    void post (std::function<void (const std::function<bool()>& stillWanted)> job)
    {
        {
            std::lock_guard<std::mutex> lock (mutex);
            waiting = std::move (job);
            ++generation;
        }

        notify();
    }

    void cancel()
    {
        std::lock_guard<std::mutex> lock (mutex);
        waiting = nullptr;
        ++generation;
    }

private:
    void run() override
    {
        while (! threadShouldExit())
        {
            std::function<void (const std::function<bool()>&)> job;
            juce::uint64 mine = 0;

            {
                std::lock_guard<std::mutex> lock (mutex);
                job = std::move (waiting);
                waiting = nullptr;
                mine = generation;
            }

            if (job == nullptr)
            {
                wait (-1);
                continue;
            }

            job ([this, mine]
            {
                std::lock_guard<std::mutex> lock (mutex);
                return ! threadShouldExit() && generation == mine;
            });
        }
    }

    std::mutex mutex;
    std::function<void (const std::function<bool()>&)> waiting;
    juce::uint64 generation = 0;
};

//==============================================================================

ArchiveClient::ArchiveClient (std::unique_ptr<HttpTransport> transport, Deliver deliver)
    : shared (std::make_shared<Shared>())
{
    shared->transport = std::move (transport);
    shared->deliver = deliver != nullptr ? std::move (deliver)
                                         : Deliver ([] (std::function<void()> answer)
                                                    { juce::MessageManager::callAsync (std::move (answer)); });
    searcher = std::make_unique<Worker> ("Archive search");
    opener = std::make_unique<Worker> ("Archive item");
    fetcher = std::make_unique<Worker> ("Archive download");
}

ArchiveClient::~ArchiveClient()
{
    shared->alive->store (false);

    // Stops whatever is running at its next look, and waits for the threads.
    searcher->cancel();
    opener->cancel();
    fetcher->cancel();
    searcher.reset();
    opener.reset();
    fetcher.reset();
}

namespace
{
    /** Fetches text, with one more try for a moment's trouble. */
    HttpTransport::Result fetchText (HttpTransport& transport, const juce::URL& url, juce::String& text,
                                     const std::function<bool()>& stillWanted)
    {
        HttpTransport::Result result;

        for (int attempt = 0; attempt < 2 && stillWanted(); ++attempt)
        {
            juce::MemoryOutputStream body;
            result = transport.fetch (url, body, archive::largestAnswerBytes,
                                      [&stillWanted] (juce::int64, juce::int64) { return stillWanted(); });

            if (result.ok)
            {
                text = body.toUTF8();
                return result;
            }

            // Asked to wait, or refused: trying again at once would not help.
            if (result.status == 429 || (result.status >= 400 && result.status < 500))
                break;

            juce::Thread::sleep (1000);
        }

        return result;
    }
}

void ArchiveClient::search (const juce::String& words, bool licensedOnly,
                            std::function<void (std::vector<archive::Item>, int, juce::String)> done)
{
    searcher->post ([state = shared, url = archive::searchUrl (words, licensedOnly), whenDone = std::move (done)]
                    (const std::function<bool()>& stillWanted)
    {
        juce::String text;
        const auto result = fetchText (*state->transport, url, text, stillWanted);

        if (! stillWanted())
            return;

        auto numFound = 0;
        auto items = result.ok ? archive::parseSearch (text, &numFound) : std::vector<archive::Item>();
        auto error = result.ok ? juce::String() : result.error;

        if (result.ok && items.empty() && numFound > 0)
            error = "The Internet Archive's answer could not be read.";

        state->send ([whenDone, list = std::move (items), numFound, error]() mutable { whenDone (std::move (list), numFound, error); });
    });
}

void ArchiveClient::details (const juce::String& identifier,
                             std::function<void (archive::ItemDetails, juce::String)> done)
{
    if (! archive::isPlausibleIdentifier (identifier))
    {
        shared->send ([done] { done ({}, "That is not an Internet Archive item."); });
        return;
    }

    opener->post ([state = shared, url = archive::detailsUrl (identifier), whenDone = std::move (done)]
                    (const std::function<bool()>& stillWanted)
    {
        juce::String text;
        const auto result = fetchText (*state->transport, url, text, stillWanted);

        if (! stillWanted())
            return;

        auto found = result.ok ? archive::parseDetails (text) : archive::ItemDetails();
        const auto error = result.ok ? juce::String() : result.error;

        state->send ([whenDone, item = std::move (found), error]() mutable { whenDone (std::move (item), error); });
    });
}

void ArchiveClient::download (const juce::String& identifier, const archive::Track& track, const juce::File& folder,
                              std::function<void (float)> progress,
                              std::function<void (juce::File, juce::String)> done)
{
    const auto target = archive::localFile (folder, identifier, track.fileName);

    if (target == juce::File())
    {
        shared->send ([done] { done ({}, "That track's name cannot be saved safely."); });
        return;
    }

    downloading = true;

    fetcher->post ([this, state = shared, url = archive::fileUrl (identifier, track.fileName), target,
                    expected = track.bytes, onProgress = std::move (progress), whenDone = std::move (done)]
                   (const std::function<bool()>& stillWanted)
    {
        const auto finish = [&] (juce::File file, juce::String error)
        {
            if (! stillWanted())
                return;

            downloading = false;
            state->send ([whenDone, file, error] { whenDone (file, error); });
        };

        // Fetched before, and whole.
        if (target.existsAsFile() && (expected <= 0 || target.getSize() == expected))
            return finish (target, {});

        if (! target.getParentDirectory().createDirectory())
            return finish ({}, "The folder for downloads could not be made.");

        const auto partial = target.getSiblingFile (target.getFileName() + ".part");
        partial.deleteFile();

        HttpTransport::Result result;

        {
            juce::FileOutputStream out (partial);

            if (! out.openedOk())
                return finish ({}, "The folder for downloads cannot be written to.");

            auto lastShown = 0.0;

            result = state->transport->fetch (url, out, archive::largestBytes,
                                               [&] (juce::int64 received, juce::int64 total)
            {
                const auto now = juce::Time::getMillisecondCounterHiRes();

                if (total > 0 && now - lastShown > 100.0)
                {
                    lastShown = now;
                    const auto fraction = (float) ((double) received / (double) total);
                    state->send ([onProgress, fraction] { if (onProgress != nullptr) onProgress (fraction); });
                }

                return stillWanted();
            });

            out.flush();

            if (result.ok && out.getStatus().failed())
                result = { false, 0, "It could not be saved. Is the disk full?" };
        }

        if (! result.ok || ! stillWanted())
        {
            partial.deleteFile();

            // Replaced or cancelled: whoever did that has said what happens next.
            if (! stillWanted())
                return;

            return finish ({}, result.error.isNotEmpty() ? result.error : juce::String ("The download stopped."));
        }

        // Whatever the connection said, a file that is not the size the
        // Archive gave is not the track.
        if (expected > 0 && partial.getSize() != expected)
        {
            partial.deleteFile();
            return finish ({}, "The connection was lost.");
        }

        target.deleteFile();

        if (! partial.moveFileTo (target))
        {
            partial.deleteFile();
            return finish ({}, "The download could not be put in place.");
        }

        finish (target, {});
    });
}

void ArchiveClient::cancelDownload()
{
    fetcher->cancel();
    downloading = false;
}

} // namespace opendj

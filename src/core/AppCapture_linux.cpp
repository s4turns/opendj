/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "core/AppCapture.h"

#include <dlfcn.h>

#include <atomic>
#include <mutex>
#include <thread>

/*  Through JACK (#66), which on a PipeWire desktop is every application's
    sound: each playing stream is a JACK client with output ports, Firefox's
    "Firefox:output_FL" and "Firefox:output_FR". OpenDJ has a client of its
    own with two inputs, and hearing an app is connecting its outputs to
    them. It is all patching; nothing is converted, so the capture runs at
    the server's rate and the endpoint's ring takes it from there.

    libjack is loaded when first needed, with the few functions used declared
    here, so a machine without it builds, starts, and lists no applications.
    The server is never started from here. The client stays for as long as
    OpenDJ runs, so that a patchbay does not see it come and go. */

namespace opendj::appcapture
{

namespace
{
    // JACK's own names, from its headers, which are not needed to build.
    using jack_nframes_t = uint32_t;
    struct jack_client_t;
    struct jack_port_t;

    constexpr unsigned long JackPortIsInput = 0x1, JackPortIsOutput = 0x2, JackPortIsPhysical = 0x4;
    constexpr int JackNoStartServer = 0x01;
    constexpr const char* audioType = "32 bit float mono audio";

    // OpenDJ's clients: JUCE's for a master device on JACK, and this one,
    // "OpenDJ aux". Never heard, or the master would come back on the aux.
    constexpr const char* ownPrefix = "OpenDJ";

    struct Jack
    {
        jack_client_t* (*client_open) (const char*, int, int*, ...) = nullptr;
        int (*client_close) (jack_client_t*) = nullptr;
        int (*activate) (jack_client_t*) = nullptr;
        char* (*get_client_name) (jack_client_t*) = nullptr;
        jack_port_t* (*port_register) (jack_client_t*, const char*, const char*, unsigned long, unsigned long) = nullptr;
        int (*set_process_callback) (jack_client_t*, int (*) (jack_nframes_t, void*), void*) = nullptr;
        void (*on_shutdown) (jack_client_t*, void (*) (void*), void*) = nullptr;
        jack_nframes_t (*get_sample_rate) (jack_client_t*) = nullptr;
        jack_nframes_t (*get_buffer_size) (jack_client_t*) = nullptr;
        const char** (*get_ports) (jack_client_t*, const char*, const char*, unsigned long) = nullptr;
        void (*free_memory) (void*) = nullptr;
        jack_port_t* (*port_by_name) (jack_client_t*, const char*) = nullptr;
        int (*port_flags) (const jack_port_t*) = nullptr;
        const char* (*port_name) (const jack_port_t*) = nullptr;
        int (*connect) (jack_client_t*, const char*, const char*) = nullptr;
        int (*disconnect) (jack_client_t*, const char*, const char*) = nullptr;
        void* (*port_get_buffer) (jack_port_t*, jack_nframes_t) = nullptr;

        bool loaded = false;
    };

    template <typename Function>
    bool resolve (void* library, const char* name, Function& function)
    {
        function = reinterpret_cast<Function> (dlsym (library, name));
        return function != nullptr;
    }

    const Jack& jack()
    {
        static const Jack loaded = []
        {
            Jack j;
            auto* library = dlopen ("libjack.so.0", RTLD_NOW | RTLD_LOCAL);

            if (library == nullptr)
                library = dlopen ("libjack.so", RTLD_NOW | RTLD_LOCAL);

            if (library == nullptr)
                return j;

            j.loaded = resolve (library, "jack_client_open", j.client_open)
                    && resolve (library, "jack_client_close", j.client_close)
                    && resolve (library, "jack_activate", j.activate)
                    && resolve (library, "jack_get_client_name", j.get_client_name)
                    && resolve (library, "jack_port_register", j.port_register)
                    && resolve (library, "jack_set_process_callback", j.set_process_callback)
                    && resolve (library, "jack_on_shutdown", j.on_shutdown)
                    && resolve (library, "jack_get_sample_rate", j.get_sample_rate)
                    && resolve (library, "jack_get_buffer_size", j.get_buffer_size)
                    && resolve (library, "jack_get_ports", j.get_ports)
                    && resolve (library, "jack_free", j.free_memory)
                    && resolve (library, "jack_port_by_name", j.port_by_name)
                    && resolve (library, "jack_port_flags", j.port_flags)
                    && resolve (library, "jack_port_name", j.port_name)
                    && resolve (library, "jack_connect", j.connect)
                    && resolve (library, "jack_disconnect", j.disconnect)
                    && resolve (library, "jack_port_get_buffer", j.port_get_buffer);
            return j;
        }();

        return loaded;
    }

    //==============================================================================

    /** OpenDJ's one JACK client for hearing apps, with its two inputs. The
        process callback hands what they hear to whichever capture is
        listening, and to nobody when none is. */
    class Client
    {
    public:
        static Client& get()
        {
            static Client client;
            return client;
        }

        /** Open, or opened again after the server went away; tried at most
            every few seconds when it cannot be. */
        bool ensure()
        {
            const std::lock_guard<std::mutex> lock (mutex);

            if (client != nullptr && ! serverGone.load())
                return true;

            const auto now = juce::Time::getMillisecondCounterHiRes();

            if (client == nullptr && lastFailure > 0.0 && now - lastFailure < 5000.0)
                return false;

            closeLocked();

            const auto& j = jack();

            if (! j.loaded)
            {
                lastFailure = now;
                return false;
            }

            int status = 0;
            client = j.client_open ("OpenDJ aux", JackNoStartServer, &status);

            if (client == nullptr)
            {
                lastFailure = now;
                return false;
            }

            serverGone.store (false);
            left = j.port_register (client, "in_L", audioType, JackPortIsInput, 0);
            right = j.port_register (client, "in_R", audioType, JackPortIsInput, 0);
            j.set_process_callback (client, process, this);
            j.on_shutdown (client, shutdown, this);

            if (left == nullptr || right == nullptr || j.activate (client) != 0)
            {
                closeLocked();
                lastFailure = now;
                return false;
            }

            if (auto* name = j.get_client_name (client))
                ownName = juce::String::fromUTF8 (name);

            lastFailure = 0.0;
            return true;
        }

        /** Every audio output port, as JACK has it now. */
        std::vector<PortInfo> outputPorts()
        {
            std::vector<PortInfo> ports;

            if (! ensure())
                return ports;

            const std::lock_guard<std::mutex> lock (mutex);
            const auto& j = jack();

            if (auto** names = j.get_ports (client, nullptr, audioType, JackPortIsOutput))
            {
                for (auto** name = names; *name != nullptr; ++name)
                {
                    const auto* port = j.port_by_name (client, *name);
                    const auto physical = port != nullptr && (j.port_flags (port) & (int) JackPortIsPhysical) != 0;
                    ports.push_back ({ juce::String::fromUTF8 (*name), physical });
                }

                j.free_memory (names);
            }

            return ports;
        }

        double rate() const { return client != nullptr ? (double) jack().get_sample_rate (client) : 48000.0; }
        int block() const { return client != nullptr ? (int) jack().get_buffer_size (client) : 512; }

        /** Ports of others connected to our two: the first and every other
            one after it to the left, the rest to the right, one alone to both. */
        void connect (const juce::StringArray& sources, juce::StringArray& made)
        {
            const std::lock_guard<std::mutex> lock (mutex);

            if (client == nullptr)
                return;

            const auto& j = jack();
            const juce::String ours[] = { ownName + ":in_L", ownName + ":in_R" };

            for (int i = 0; i < sources.size(); ++i)
            {
                for (int side = 0; side < 2; ++side)
                {
                    if (sources.size() > 1 && side != i % 2)
                        continue;

                    const auto pair = sources[i] + "\n" + ours[side];

                    if (made.contains (pair))
                        continue;

                    // 0, or EEXIST when someone joined them already.
                    j.connect (client, sources[i].toRawUTF8(), ours[side].toRawUTF8());
                    made.add (pair);
                }
            }
        }

        void disconnect (juce::StringArray& made)
        {
            const std::lock_guard<std::mutex> lock (mutex);

            if (client != nullptr)
                for (const auto& pair : made)
                    jack().disconnect (client, pair.upToFirstOccurrenceOf ("\n", false, false).toRawUTF8(),
                                       pair.fromFirstOccurrenceOf ("\n", false, false).toRawUTF8());

            made.clear();
        }

        void listen (Sink* sink)
        {
            listener.store (sink);

            // Once nobody is listening, returns when the callback has let go.
            if (sink == nullptr)
                while (inCallback.load())
                    std::this_thread::yield();
        }

    private:
        Client() = default;

        ~Client()
        {
            const std::lock_guard<std::mutex> lock (mutex);
            closeLocked();
        }

        void closeLocked()
        {
            if (client != nullptr)
                jack().client_close (client);

            client = nullptr;
            left = right = nullptr;
        }

        static int process (jack_nframes_t frames, void* context)
        {
            auto& self = *static_cast<Client*> (context);
            self.inCallback.store (true);

            if (auto* sink = self.listener.load())
            {
                const auto& j = jack();
                const float* stereo[] = { static_cast<const float*> (j.port_get_buffer (self.left, frames)),
                                          static_cast<const float*> (j.port_get_buffer (self.right, frames)) };

                if (stereo[0] != nullptr && stereo[1] != nullptr)
                    sink->deliver (stereo, (int) frames);
            }

            self.inCallback.store (false);
            return 0;
        }

        static void shutdown (void* context)
        {
            // The server is gone: nothing more is called back, the endpoint
            // sees it stop, and the next open makes the client again.
            static_cast<Client*> (context)->serverGone.store (true);
        }

        std::mutex mutex;
        jack_client_t* client = nullptr;
        jack_port_t* left = nullptr;
        jack_port_t* right = nullptr;
        juce::String ownName { "OpenDJ aux" };
        std::atomic<Sink*> listener { nullptr };
        std::atomic<bool> inCallback { false }, serverGone { false };
        double lastFailure = 0.0;
    };

    //==============================================================================

    class JackBackend final : public Backend
    {
    public:
        JackBackend (const juce::String& id, const juce::String& name) : appId (id), appName (name) {}

        ~JackBackend() override { stop(); }

        juce::String open (double& sampleRate, int& blockSize) override
        {
            auto& client = Client::get();

            if (! client.ensure())
                return whyNotSupported();

            if (appId != getEverythingId() && portsToHear().isEmpty())
                return appName + " is not playing";

            sampleRate = client.rate();
            blockSize = client.block();
            return {};
        }

        void start (Sink& sink) override
        {
            if (watcher != nullptr)
                return;

            auto& client = Client::get();
            client.connect (portsToHear(), made);
            client.listen (&sink);

            watcher = std::make_unique<Watcher> (*this);
            watcher->startThread (juce::Thread::Priority::low);
        }

        void stop() override
        {
            watcher.reset();

            auto& client = Client::get();
            client.listen (nullptr);
            client.disconnect (made);
        }

    private:
        /** The app's ports, or for everything every app's but ours. */
        juce::StringArray portsToHear() const
        {
            auto& client = Client::get();
            const auto ports = client.outputPorts();

            if (appId != getEverythingId())
                return portsOfClient (ports, appId);

            juce::StringArray all;

            for (const auto& app : groupPorts (ports, ownPrefix))
                all.addArray (portsOfClient (ports, app.id));

            return all;
        }

        /** A new stream, a new tab say, is joined as soon as it appears. */
        void refresh()
        {
            Client::get().connect (portsToHear(), made);
        }

        struct Watcher final : juce::Thread
        {
            explicit Watcher (JackBackend& b) : juce::Thread ("OpenDJ app capture"), owner (b) {}
            ~Watcher() override { stopThread (2000); }

            void run() override
            {
                while (! threadShouldExit())
                {
                    wait (1000);

                    if (! threadShouldExit())
                        owner.refresh();
                }
            }

            JackBackend& owner;
        };

        juce::String appId, appName;
        juce::StringArray made;
        std::unique_ptr<Watcher> watcher;
    };
}

//==============================================================================

bool isSupported()
{
    return Client::get().ensure();
}

juce::String whyNotSupported()
{
    if (! jack().loaded)
        return "Hearing another application needs JACK; with PipeWire, install pipewire-jack";

    return Client::get().ensure() ? juce::String() : "Hearing another application needs a JACK server, such as PipeWire's";
}

std::vector<App> listApps()
{
    auto& client = Client::get();
    return client.ensure() ? groupPorts (client.outputPorts(), ownPrefix) : std::vector<App>();
}

juce::String displayNameOf (const juce::String& appId)
{
    return appId == getEverythingId() ? juce::String ("Every other application") : appId;
}

std::unique_ptr<juce::AudioIODevice> createDevice (const juce::String& appId, const juce::String& displayName)
{
    return std::make_unique<CaptureDevice> (displayName, std::make_unique<JackBackend> (appId, displayName));
}

} // namespace opendj::appcapture

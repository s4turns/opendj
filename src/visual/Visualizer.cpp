/*
    This file is part of OpenDJ. See LICENSE for terms (GPLv3 or later).
    Copyright (C) 2026 The OpenDJ contributors.
*/

#include "visual/Visualizer.h"

#include <algorithm>
#include <array>
#include <string>

#if OPENDJ_HAVE_VISUALIZER

#if JUCE_WINDOWS

// opengl32.dll exports OpenGL 1.1 and nothing after it, so every framebuffer
// call below has to be looked up at run time. GLEW does that, and it is here
// rather than by choice: projectM's own projectM-opengl.h includes these two
// headers on Windows, so projectM's calls and this file's calls go through one
// table of pointers, filled in by the single glewInit below.
//
// glew.h refuses to be included after gl.h, and wglew.h wants windows.h first,
// so the order here is the whole reason this block exists.
#define NOMINMAX 1
#define WIN32_LEAN_AND_MEAN 1
#include <windows.h>
#include <GL/glew.h>
#include <GL/wglew.h>

#elif JUCE_MAC

// The OpenGL framework exports every entry point of the core profile itself,
// so nothing has to be loaded at run time. gl3.h and not gl.h: the old header
// declares the legacy profile, which has no part in a core context. Apple has
// marked all of it deprecated since 10.14 and still ships it, on top of Metal.
#define GL_SILENCE_DEPRECATION 1
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>

#else

// Mesa declares every core entry point past 1.1 in glext.h and libGL exports
// them, so the framebuffer calls below need no loader of their own. That is a
// Linux convenience rather than a portable one, which is what the Windows half
// above needs GLEW for.
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>

#endif

#include <projectM-4/projectM.h>
#include <projectM-4/playlist.h>

#endif

namespace opendj
{

#if OPENDJ_HAVE_VISUALIZER

namespace
{
    /** How much audio the FIFO holds. projectM only wants the most recent
        couple of thousand samples per frame, so this is already several
        frames' worth of slack at any sane rate; it exists so a render thread
        that stalls briefly costs nothing, not so that every sample survives.
        Samples that do not fit are counted and dropped, which is the right
        trade for something whose whole job is to look roughly right. */
    constexpr int fifoCapacitySamples = 16384;
}

namespace
{
   #if JUCE_WINDOWS

    /** The offscreen OpenGL context, Windows half.

        Windows has no surfaceless context the way Mesa's EGL does, so a
        context has to hang off a window. That window is never shown and
        nothing is ever drawn into it: every pixel still goes into a
        framebuffer object, and the window is here because WGL will not hand
        out a context without one.
    */
    class OffscreenGlContext
    {
    public:
        bool create (juce::String& error)
        {
            WNDCLASSEXW windowClass {};
            windowClass.cbSize = sizeof (windowClass);
            // CS_OWNDC: the device context is kept for as long as the OpenGL
            // context is, and a shared one could be reissued underneath it.
            windowClass.style = CS_OWNDC;
            windowClass.lpfnWndProc = DefWindowProcW;
            windowClass.hInstance = GetModuleHandleW (nullptr);
            windowClass.lpszClassName = windowClassName;

            // Registered once per process, and the visualiser can be started
            // more than once in one -- the tests do exactly that -- so the
            // second time round is a success, not a failure.
            if (RegisterClassExW (&windowClass) == 0
                 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            {
                error = "The hidden window the visuals draw through could not be registered.";
                return false;
            }

            window = CreateWindowExW (0, windowClassName, L"OpenDJ visuals",
                                      WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                                      1, 1, nullptr, nullptr,
                                      GetModuleHandleW (nullptr), nullptr);

            if (window == nullptr)
            {
                error = "Windows has no offscreen OpenGL, so the visuals need a hidden "
                        "window, and one could not be made.";
                return false;
            }

            deviceContext = GetDC (window);

            if (deviceContext == nullptr)
            {
                error = "The hidden window the visuals draw through has no device context.";
                return false;
            }

            // Any format that can hold a context will do, because the window's
            // own framebuffer is never drawn into. That is also why there is
            // one window here and not the two every WGL tutorial has: the
            // second exists to ask wglChoosePixelFormatARB for a better format
            // than this call gives, since a window's format can only be set
            // once -- and nothing here cares what the format is.
            PIXELFORMATDESCRIPTOR descriptor {};
            descriptor.nSize = sizeof (descriptor);
            descriptor.nVersion = 1;
            descriptor.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
            descriptor.iPixelType = PFD_TYPE_RGBA;
            descriptor.cColorBits = 32;
            descriptor.cDepthBits = 24;
            descriptor.cStencilBits = 8;
            descriptor.iLayerType = PFD_MAIN_PLANE;

            const auto format = ChoosePixelFormat (deviceContext, &descriptor);

            if (format == 0 || ! SetPixelFormat (deviceContext, format, &descriptor))
            {
                error = "No OpenGL pixel format on this machine. A machine with no GPU "
                        "driver cannot draw visuals.";
                return false;
            }

            // The bootstrap context is here for one reason: wglGetProcAddress
            // answers nothing without a current context, and the call that
            // asks for a 3.3 core context is itself an extension that has to
            // be found that way.
            auto* bootstrap = wglCreateContext (deviceContext);

            if (bootstrap == nullptr || ! wglMakeCurrent (deviceContext, bootstrap))
            {
                if (bootstrap != nullptr)
                    wglDeleteContext (bootstrap);

                error = "This machine would not give out an OpenGL context at all.";
                return false;
            }

            // Deliberately not called wglCreateContextAttribsARB: wglew.h
            // defines that name onto a function pointer of its own, which
            // glewInit has not filled in yet and cannot until there is a
            // context -- which is the thing this call is for.
            const auto createContextAttribs
                = (PFNWGLCREATECONTEXTATTRIBSARBPROC) wglGetProcAddress ("wglCreateContextAttribsARB");

            // 3.3 core, which is what projectM's shaders are written against.
            const int contextAttributes[] = { WGL_CONTEXT_MAJOR_VERSION_ARB, 3,
                                              WGL_CONTEXT_MINOR_VERSION_ARB, 3,
                                              WGL_CONTEXT_PROFILE_MASK_ARB,
                                              WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
                                              0 };

            context = createContextAttribs != nullptr
                        ? createContextAttribs (deviceContext, nullptr, contextAttributes)
                        : nullptr;

            wglMakeCurrent (nullptr, nullptr);
            wglDeleteContext (bootstrap);

            if (context == nullptr)
            {
                error = "This machine's OpenGL is older than the 3.3 the visuals need.";
                return false;
            }

            if (! wglMakeCurrent (deviceContext, context))
            {
                error = "The offscreen OpenGL context could not be made current.";
                return false;
            }

            // projectM reaches OpenGL through GLEW here and never initialises
            // it -- not in the library, not even in its own test application
            // -- so this is the only place those pointers get filled in. Miss
            // it and projectM dies on its first draw, through a null pointer
            // with nothing to say for itself.
            //
            // glewExperimental because a core profile refuses the old
            // glGetString (GL_EXTENSIONS), which is how GLEW decides what is
            // there unless told to take what the driver exports instead.
            glewExperimental = GL_TRUE;
            const auto status = glewInit();

            if (status != GLEW_OK)
            {
                error = "OpenGL's function pointers would not load: "
                      + juce::String (reinterpret_cast<const char*> (glewGetErrorString (status)));
                return false;
            }

            // glewInit asks the old way once on its way in whatever it is
            // told, and a core profile answers that with an error nobody wants
            // to meet later as the first thing some other check sees.
            glGetError();

            return true;
        }

        void destroy()
        {
            if (context != nullptr)
            {
                wglMakeCurrent (nullptr, nullptr);
                wglDeleteContext (context);
                context = nullptr;
            }

            if (deviceContext != nullptr)
            {
                ReleaseDC (window, deviceContext);
                deviceContext = nullptr;
            }

            if (window != nullptr)
            {
                // The thread that made the window has to be the one that ends
                // it; DestroyWindow refuses from anywhere else. run() creates
                // and destroys on the render thread, which is what makes this
                // hold.
                DestroyWindow (window);
                window = nullptr;
            }
        }

        bool isValid() const noexcept   { return context != nullptr; }

        /** A top level window that never reads its queue hangs anyone
            broadcasting to every top level window: a settings change sent with
            SendMessage waits out the whole timeout on us. Draining it once a
            frame costs nothing and takes that away. */
        void pumpMessages()
        {
            if (window == nullptr)
                return;

            MSG message;

            while (PeekMessageW (&message, window, 0, 0, PM_REMOVE))
            {
                TranslateMessage (&message);
                DispatchMessageW (&message);
            }
        }

    private:
        static constexpr const wchar_t* windowClassName = L"OpenDJOffscreenVisuals";

        HWND window = nullptr;
        HDC deviceContext = nullptr;
        HGLRC context = nullptr;
    };

   #elif JUCE_MAC

    /** The offscreen OpenGL context, macOS half.

        CGL hands out a context that belongs to no window, as Mesa's
        surfaceless platform does, and does not mind which thread asks.
    */
    class OffscreenGlContext
    {
    public:
        bool create (juce::String& error)
        {
            // "3.2 core" is the name of the profile rather than the version:
            // macOS answers it with the newest core context the machine has,
            // which is 4.1 on everything recent enough to run this.
            // Asking for a later profile by name would only rule machines out.
            const CGLPixelFormatAttribute attributes[] = {
                kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute) kCGLOGLPVersion_3_2_Core,
                kCGLPFAColorSize, (CGLPixelFormatAttribute) 24,
                kCGLPFAAccelerated,
                // A GPU with no display attached will do: nothing is shown.
                kCGLPFAAllowOfflineRenderers,
                (CGLPixelFormatAttribute) 0 };

            CGLPixelFormatObj format = nullptr;
            GLint numFormats = 0;
            auto status = CGLChoosePixelFormat (attributes, &format, &numFormats);

            if (status != kCGLNoError || format == nullptr)
            {
                error = "No OpenGL pixel format on this Mac can draw the visuals.";
                return false;
            }

            status = CGLCreateContext (format, nullptr, &context);
            CGLDestroyPixelFormat (format);

            if (status != kCGLNoError || context == nullptr)
            {
                error = "This Mac would not give out an OpenGL context: "
                      + juce::String (CGLErrorString (status));
                context = nullptr;
                return false;
            }

            // No drawable at all: everything is drawn into a framebuffer
            // object, so there is nothing a window would be for.
            status = CGLSetCurrentContext (context);

            if (status != kCGLNoError)
            {
                error = "The offscreen OpenGL context could not be made current: "
                      + juce::String (CGLErrorString (status));
                return false;
            }

            // The profile only promises 3.2, and projectM's shaders are
            // written against 3.3.
            GLint major = 0, minor = 0;
            glGetIntegerv (GL_MAJOR_VERSION, &major);
            glGetIntegerv (GL_MINOR_VERSION, &minor);

            if (major < 3 || (major == 3 && minor < 3))
            {
                error = "This machine's OpenGL is older than the 3.3 the visuals need.";
                return false;
            }

            return true;
        }

        void destroy()
        {
            if (context == nullptr)
                return;

            CGLSetCurrentContext (nullptr);
            CGLDestroyContext (context);
            context = nullptr;
        }

        bool isValid() const noexcept   { return context != nullptr; }

        /** Nothing to pump: there is no window, which is the whole point. */
        void pumpMessages() {}

    private:
        CGLContextObj context = nullptr;
    };

   #else

    /** The offscreen OpenGL context, Linux half.

        Mesa's surfaceless platform hands back a context that belongs to no
        window and no display server at all, which is what lets the visuals
        keep being drawn with the panel closed, and lets a test measure real
        pixels on a machine with no screen.
    */
    class OffscreenGlContext
    {
    public:
        bool create (juce::String& error)
        {
            display = eglGetPlatformDisplay (EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);

            if (display == EGL_NO_DISPLAY)
            {
                error = "No offscreen EGL display. A machine with no GPU driver cannot draw visuals.";
                return false;
            }

            if (! eglInitialize (display, nullptr, nullptr))
            {
                error = "EGL would not initialise.";
                display = EGL_NO_DISPLAY;
                return false;
            }

            const EGLint configAttributes[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                                                EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
                                                EGL_NONE };
            EGLConfig config {};
            EGLint numConfigs = 0;

            if (! eglChooseConfig (display, configAttributes, &config, 1, &numConfigs) || numConfigs == 0)
            {
                error = "No EGL configuration this machine can render OpenGL into.";
                return false;
            }

            if (! eglBindAPI (EGL_OPENGL_API))
            {
                error = "This machine's EGL has no desktop OpenGL, only OpenGL ES.";
                return false;
            }

            // 3.3 core, which is what projectM's shaders are written against.
            const EGLint contextAttributes[] = { EGL_CONTEXT_MAJOR_VERSION, 3,
                                                 EGL_CONTEXT_MINOR_VERSION, 3,
                                                 EGL_CONTEXT_OPENGL_PROFILE_MASK,
                                                 EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
                                                 EGL_NONE };

            context = eglCreateContext (display, config, EGL_NO_CONTEXT, contextAttributes);

            if (context == EGL_NO_CONTEXT)
            {
                error = "This machine's OpenGL is older than the 3.3 the visuals need.";
                return false;
            }

            // No surface at all: everything is drawn into a framebuffer
            // object, so there is nothing a window would be for.
            if (! eglMakeCurrent (display, EGL_NO_SURFACE, EGL_NO_SURFACE, context))
            {
                error = "The offscreen OpenGL context could not be made current.";
                return false;
            }

            return true;
        }

        void destroy()
        {
            if (display == EGL_NO_DISPLAY)
                return;

            eglMakeCurrent (display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);

            if (context != EGL_NO_CONTEXT)
                eglDestroyContext (display, context);

            eglTerminate (display);

            context = EGL_NO_CONTEXT;
            display = EGL_NO_DISPLAY;
        }

        bool isValid() const noexcept   { return context != EGL_NO_CONTEXT; }

        /** Nothing to pump: there is no window, which is the whole point. */
        void pumpMessages() {}

    private:
        EGLDisplay display = EGL_NO_DISPLAY;
        EGLContext context = EGL_NO_CONTEXT;
    };

   #endif
}

//==============================================================================
class Visualizer::Renderer final : private juce::Thread
{
public:
    Renderer (Visualizer& ownerToUse, const VisualizerSettings& settingsToUse)
        : juce::Thread ("OpenDJ visualiser"),
          owner (ownerToUse),
          settings (settingsToUse),
          fifo (fifoCapacitySamples),
          fifoData ((size_t) fifoCapacitySamples * 2, 0.0f)
    {
        const auto pixels = (size_t) settings.width * settings.height * 3;

        for (auto& buffer : frames)
            buffer.assign (pixels, 0);

        scratch.assign (pixels, 0);
    }

    ~Renderer() override
    {
        stopThread (4000);
    }

    /** Starts the thread and waits for it to say whether the context and
        projectM came up, so `Visualizer::start` can report a real reason
        rather than a hopeful yes. */
    bool startUp (juce::String& error)
    {
        startThread (juce::Thread::Priority::normal);

        if (! startupDone.wait (15000))
        {
            error = "The visualiser did not finish starting within fifteen seconds.";
            signalThreadShouldExit();
            return false;
        }

        if (! startupSucceeded)
        {
            error = startupError;
            return false;
        }

        return true;
    }

    void shutDown()
    {
        signalThreadShouldExit();
        stopThread (4000);
    }

    //==========================================================================
    // Audio thread
    //==========================================================================

    void writeAudio (const juce::AudioBuffer<float>& master, int numSamples)
    {
        const auto scope = fifo.write (numSamples);
        const auto taken = scope.blockSize1 + scope.blockSize2;

        if (taken < numSamples)
            owner.droppedSamples.fetch_add (numSamples - taken, std::memory_order_relaxed);

        const auto* left = master.getReadPointer (0);
        const auto* right = master.getNumChannels() > 1 ? master.getReadPointer (1) : left;

        auto interleave = [&] (int start, int count, int sourceOffset)
        {
            for (int i = 0; i < count; ++i)
            {
                fifoData[(size_t) (start + i) * 2]     = left[sourceOffset + i];
                fifoData[(size_t) (start + i) * 2 + 1] = right[sourceOffset + i];
            }
        };

        interleave (scope.startIndex1, scope.blockSize1, 0);
        interleave (scope.startIndex2, scope.blockSize2, scope.blockSize1);
    }

    //==========================================================================
    // Any thread
    //==========================================================================

    bool copyLatestFrame (std::vector<unsigned char>& destination) const
    {
        const juce::ScopedLock lock (frameLock);

        if (readyFrame < 0)
            return false;

        destination = frames[(size_t) readyFrame];
        return true;
    }

    juce::String currentPreset() const
    {
        const juce::ScopedLock lock (presetLock);
        return presetName;
    }

    void requestNextPreset() { nextPresetWanted.store (true, std::memory_order_relaxed); }

private:
    //==========================================================================
    void run() override
    {
        // Everything OpenGL, projectM included, has to be made and destroyed
        // on the thread whose context it belongs to, which is why none of this
        // happens in the constructor.
        startupSucceeded = createContext (startupError) && createProjectM (startupError);
        startupDone.signal();

        if (! startupSucceeded)
        {
            destroyProjectM();
            destroyContext();
            return;
        }

        owner.running.store (true, std::memory_order_relaxed);

        const auto frameIntervalMs = 1000.0 / juce::jmax (1, settings.fps);
        auto nextFrameMs = juce::Time::getMillisecondCounterHiRes();

        while (! threadShouldExit())
        {
            glContext.pumpMessages();
            feedAudioToProjectM();

            if (nextPresetWanted.exchange (false, std::memory_order_relaxed))
                projectm_playlist_play_next (playlist, true);

            const auto drawingSinceMs = juce::Time::getMillisecondCounterHiRes();
            renderOneFrame();
            skipPresetIfTooSlow (juce::Time::getMillisecondCounterHiRes() - drawingSinceMs);

            // Paced against a running deadline rather than sleeping a fixed
            // interval, so a slow frame is absorbed instead of making every
            // frame after it late as well.
            nextFrameMs += frameIntervalMs;
            const auto waitMs = nextFrameMs - juce::Time::getMillisecondCounterHiRes();

            if (waitMs > 0.0)
                wait ((int) waitMs);
            else
                nextFrameMs = juce::Time::getMillisecondCounterHiRes();
        }

        owner.running.store (false, std::memory_order_relaxed);
        destroyProjectM();
        destroyContext();
    }

    void feedAudioToProjectM()
    {
        // projectM keeps only its newest few hundred samples and writes each
        // one it is given over the oldest, so anything older than those is
        // let go unread. Taking no more than that a frame instead, as this
        // once did, left the FIFO filling faster than it emptied: within half
        // a second it was full, every new block was dropped at the door, and
        // the visuals were drawn from the music of a third of a second before.
        const auto wanted = (int) projectm_pcm_get_max_samples();
        const auto ready = fifo.getNumReady();

        if (ready <= 0)
            return;

        if (ready > wanted)
            fifo.finishedRead (ready - wanted);

        const auto available = juce::jmin (wanted, ready);
        const auto scope = fifo.read (available);
        pcm.resize ((size_t) available * 2);

        auto gather = [&] (int start, int count, int destinationOffset)
        {
            for (int i = 0; i < count; ++i)
            {
                pcm[(size_t) (destinationOffset + i) * 2]     = fifoData[(size_t) (start + i) * 2];
                pcm[(size_t) (destinationOffset + i) * 2 + 1] = fifoData[(size_t) (start + i) * 2 + 1];
            }
        };

        gather (scope.startIndex1, scope.blockSize1, 0);
        gather (scope.startIndex2, scope.blockSize2, scope.blockSize1);

        projectm_pcm_add_float (projectM, pcm.data(), (unsigned int) available, PROJECTM_STEREO);
    }

    void renderOneFrame()
    {
        glBindFramebuffer (GL_FRAMEBUFFER, framebuffer);
        glViewport (0, 0, settings.width, settings.height);

        projectm_opengl_render_frame (projectM);

        // The picture is asked for now and collected a frame later, from a
        // buffer the GPU copies it into by itself. Reading it back at once
        // would mean standing still until the GPU had finished drawing it.
        // BGRA because that is how a GPU holds it, so the copy is only a copy.
        glBindFramebuffer (GL_FRAMEBUFFER, framebuffer);
        glBindBuffer (GL_PIXEL_PACK_BUFFER, readback[(size_t) nextReadback]);
        glReadPixels (0, 0, settings.width, settings.height,
                      GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, nullptr);

        nextReadback = 1 - nextReadback;

        // Straight into a scratch buffer rather than the one a reader might
        // be copying out of, so a frame is only ever published whole.
        const auto collected = readbacksAsked++ > 0 && collectFrame (readback[(size_t) nextReadback]);

        glBindBuffer (GL_PIXEL_PACK_BUFFER, 0);
        glBindFramebuffer (GL_FRAMEBUFFER, 0);

        if (! collected)
            return;

        if (owner.frameOverlay != nullptr)
            owner.frameOverlay (scratch.data(), settings.width, settings.height);

        const auto published = publishFrame();
        owner.framesRendered.fetch_add (1, std::memory_order_relaxed);

        // The frame that was just drawn is in frames[published], not in
        // scratch: publishing swaps the two, so scratch comes back holding
        // whatever that slot gave up, which is the frame from two renders ago.
        // Reading the slot here without the lock is safe for the same reason a
        // reader's copy is -- this thread does not write it again until two
        // frames from now, by which time any reader has let go.
        if (owner.frameSink != nullptr)
            owner.frameSink (frames[(size_t) published].data(),
                             (int) frames[(size_t) published].size());
    }

    /** Unpacks the frame waiting in a pixel buffer into scratch.

        OpenGL hands rows back bottom first, and everything downstream -- the
        panel's image, ffmpeg's raw video -- wants them top first. Turned over
        once here rather than in each of those, which would be two places to
        get it wrong and one of them a `vflip` filter in a command line nobody
        would think to look at. */
    bool collectFrame (GLuint buffer)
    {
        const auto width = (size_t) settings.width;
        const auto height = (size_t) settings.height;

        glBindBuffer (GL_PIXEL_PACK_BUFFER, buffer);

        const auto* pixels = static_cast<const unsigned char*> (
            glMapBufferRange (GL_PIXEL_PACK_BUFFER, 0, (GLsizeiptr) (width * height * 4), GL_MAP_READ_BIT));

        if (pixels == nullptr)
            return false;

        for (size_t y = 0; y < height; ++y)
        {
            const auto* source = pixels + (height - 1 - y) * width * 4;
            auto* destination = scratch.data() + y * width * 3;

            for (size_t x = 0; x < width; ++x)
            {
                destination[x * 3 + 0] = source[x * 4 + 2];
                destination[x * 3 + 1] = source[x * 4 + 1];
                destination[x * 3 + 2] = source[x * 4 + 0];
            }
        }

        // False means the buffer was lost while it was mapped, a display
        // changing mode say, and what was read is not to be trusted.
        return glUnmapBuffer (GL_PIXEL_PACK_BUFFER) == GL_TRUE;
    }

    /** Moves on from a preset this machine cannot keep up with. The big packs
        hold a few that take a tenth of a second a frame, and those are no
        fun in the window and worse in a broadcast. */
    void skipPresetIfTooSlow (double frameMs)
    {
        if (! settings.skipSlowPresets || projectm_playlist_size (playlist) < 2)
            return;

        const auto now = juce::Time::getMillisecondCounterHiRes();

        // Two presets are drawn at once while one blends into the next, and
        // the first frames compile shaders, so those are not held against it.
        if (now - presetStartedMs < presetSettlesMs)
        {
            averageFrameMs = frameMs;
            slowSinceMs = now;
            return;
        }

        averageFrameMs += (frameMs - averageFrameMs) * 0.1;

        if (averageFrameMs < juce::jmax (slowestFrameMs, 2000.0 / juce::jmax (1, settings.fps)))
        {
            slowSinceMs = now;
            slowPresetsInARow = 0;
        }
        else if (now - slowSinceMs > 3000.0 && slowPresetsInARow < 3)
        {
            // Three in a row is the machine being busy, not the presets, and
            // changing every few seconds would only make that worse.
            ++slowPresetsInARow;
            slowSinceMs = now;
            projectm_playlist_play_next (playlist, true);
        }
    }

    /** Hands the finished frame to the readers, and says which of the two
        buffers it landed in, since the caller has one more thing to do with
        it and scratch is no longer where it is. */
    int publishFrame()
    {
        // Two buffers and an index rather than one buffer and a longer lock:
        // the swap is what a reader waits on, and it is a pointer's worth of
        // work, not a frame's. The swap itself happens outside the lock, and
        // what makes that safe is that a reader holds the lock for its whole
        // copy while this thread takes it once between every two writes to
        // the same buffer; so by the time a buffer is written again, whoever
        // was reading it has let go.
        const auto target = writeFrame;
        frames[(size_t) target].swap (scratch);

        {
            const juce::ScopedLock lock (frameLock);
            readyFrame = target;
        }

        writeFrame = 1 - target;
        scratch.resize ((size_t) settings.width * settings.height * 3);

        return target;
    }

    //==========================================================================
    bool createContext (juce::String& error)
    {
        if (! glContext.create (error))
            return false;

        // Rows come back tightly packed. OpenGL's default is to pad every row
        // of a read to a multiple of four bytes, and three bytes a pixel means
        // that only matches a tightly packed frame when the width happens to
        // divide by four. 1280 and 1920 do, and so does the 320 the tests use,
        // which is exactly why this was invisible until a broadcast was set to
        // 854 wide: every row after the first landed two bytes further along
        // than it should, shearing the picture and speckling it with the
        // colour channels sliding out of order.
        glPixelStorei (GL_PACK_ALIGNMENT, 1);

        return createFramebuffer (error);
    }

    bool createFramebuffer (juce::String& error)
    {
        glGenTextures (1, &colourTexture);
        glBindTexture (GL_TEXTURE_2D, colourTexture);
        glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, settings.width, settings.height,
                      0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

        glGenFramebuffers (1, &framebuffer);
        glBindFramebuffer (GL_FRAMEBUFFER, framebuffer);
        glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                GL_TEXTURE_2D, colourTexture, 0);

        // projectM draws with a depth buffer, and a framebuffer without one
        // renders the warp mesh in the wrong order.
        glGenRenderbuffers (1, &depthBuffer);
        glBindRenderbuffer (GL_RENDERBUFFER, depthBuffer);
        glRenderbufferStorage (GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, settings.width, settings.height);
        glFramebufferRenderbuffer (GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT,
                                   GL_RENDERBUFFER, depthBuffer);

        if (glCheckFramebufferStatus (GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            error = "The offscreen framebuffer came out incomplete at "
                  + juce::String (settings.width) + "x" + juce::String (settings.height) + ".";
            return false;
        }

        glBindFramebuffer (GL_FRAMEBUFFER, 0);

        glGenBuffers ((GLsizei) readback.size(), readback.data());

        for (const auto buffer : readback)
        {
            glBindBuffer (GL_PIXEL_PACK_BUFFER, buffer);
            glBufferData (GL_PIXEL_PACK_BUFFER, (GLsizeiptr) settings.width * settings.height * 4,
                          nullptr, GL_STREAM_READ);
        }

        glBindBuffer (GL_PIXEL_PACK_BUFFER, 0);
        return true;
    }

    void destroyContext()
    {
        // The objects go while the context is still current and can still be
        // asked to let them go; whatever the platform half holds goes after.
        // create() can fail at any step, so this runs on that path too, and
        // everything it touches is guarded.
        if (glContext.isValid())
        {
            if (readback[0] != 0)    glDeleteBuffers ((GLsizei) readback.size(), readback.data());
            if (framebuffer != 0)    glDeleteFramebuffers (1, &framebuffer);
            if (depthBuffer != 0)    glDeleteRenderbuffers (1, &depthBuffer);
            if (colourTexture != 0)  glDeleteTextures (1, &colourTexture);
        }

        glContext.destroy();

        framebuffer = depthBuffer = colourTexture = 0;
        readback = {};
    }

    //==========================================================================
    bool createProjectM (juce::String& error)
    {
        projectM = projectm_create();

        if (projectM == nullptr)
        {
            error = "projectM would not start.";
            return false;
        }

        projectm_set_window_size (projectM, (size_t) settings.width, (size_t) settings.height);
        projectm_set_fps (projectM, settings.fps);
        projectm_set_preset_duration (projectM, settings.presetDurationSeconds);
        projectm_set_beat_sensitivity (projectM, settings.beatSensitivity);

        // The grid the picture is warped over. projectM's own 32x24 shows as
        // straight edges in what should be a smooth swirl at these sizes.
        projectm_set_mesh_size (projectM, (size_t) settings.meshWidth, (size_t) settings.meshHeight);

        playlist = projectm_playlist_create (projectM);

        if (playlist == nullptr)
        {
            error = "projectM's playlist would not start.";
            return false;
        }

        projectm_playlist_set_preset_switched_event_callback (playlist, presetSwitched, this);
        projectm_playlist_set_shuffle (playlist, true);

        // Before any preset is loaded: this reloads every texture, so doing
        // it after would throw away the work of the first preset.
        setTextureSearchPaths();

        // No presets anywhere is deliberately not an error: projectM has an
        // idle preset built in, and drawing that is far better than refusing
        // to show anything because nobody has downloaded a pack yet.
        // Duplicates are allowed because looking for them compares every file
        // with every one before it, which is seconds of nothing happening with
        // a big library, and two folders never hold the same path.
        for (const auto& folder : settings.presetFolders)
            if (folder.isDirectory())
                projectm_playlist_add_path (playlist, folder.getFullPathName().toRawUTF8(), true, true);

        if (projectm_playlist_size (playlist) > 0)
            projectm_playlist_play_next (playlist, true);

        return true;
    }

    void setTextureSearchPaths()
    {
        std::vector<std::string> paths;

        for (const auto& folder : settings.textureFolders)
            if (folder.isDirectory())
                paths.push_back (folder.getFullPathName().toStdString());

        if (paths.empty())
            return;

        std::vector<const char*> raw;
        raw.reserve (paths.size());

        for (const auto& path : paths)
            raw.push_back (path.c_str());

        projectm_set_texture_search_paths (projectM, raw.data(), raw.size());
    }

    void destroyProjectM()
    {
        if (playlist != nullptr)
        {
            projectm_playlist_destroy (playlist);
            playlist = nullptr;
        }

        if (projectM != nullptr)
        {
            projectm_destroy (projectM);
            projectM = nullptr;
        }
    }

    static void presetSwitched (bool, unsigned int index, void* userData)
    {
        auto* self = static_cast<Renderer*> (userData);
        self->presetStartedMs = juce::Time::getMillisecondCounterHiRes();

        if (auto* name = projectm_playlist_item (self->playlist, index))
        {
            const juce::ScopedLock lock (self->presetLock);
            self->presetName = juce::File (juce::String::fromUTF8 (name)).getFileNameWithoutExtension();
            projectm_playlist_free_string (name);
        }
    }

    //==========================================================================
    Visualizer& owner;
    VisualizerSettings settings;

    juce::AbstractFifo fifo;
    std::vector<float> fifoData;
    std::vector<float> pcm;

    // Two finished frames and one being drawn into, so a reader always has a
    // whole frame to copy while the next one is filled in.
    std::array<std::vector<unsigned char>, 2> frames;
    std::vector<unsigned char> scratch;
    int writeFrame = 0;
    int readyFrame = -1;
    juce::CriticalSection frameLock;

    juce::String presetName;
    mutable juce::CriticalSection presetLock;
    std::atomic<bool> nextPresetWanted { false };

    OffscreenGlContext glContext;
    GLuint framebuffer = 0, colourTexture = 0, depthBuffer = 0;

    // One being filled by the GPU while the other is read.
    std::array<GLuint, 2> readback {};
    int nextReadback = 0;
    juce::int64 readbacksAsked = 0;

    static constexpr double presetSettlesMs = 5000.0;
    static constexpr double slowestFrameMs = 40.0;
    double presetStartedMs = 0.0, slowSinceMs = 0.0, averageFrameMs = 0.0;
    int slowPresetsInARow = 0;

    projectm_handle projectM = nullptr;
    projectm_playlist_handle playlist = nullptr;

    juce::WaitableEvent startupDone;
    bool startupSucceeded = false;
    juce::String startupError;
};

#else

// Without the visuals there is no renderer, but the unique_ptr member still has
// to know how to destroy one: a pimpl's deleter needs a complete type, even in
// a build where nothing ever makes one. An empty class costs nothing and keeps
// the header honest on every platform.
class Visualizer::Renderer final
{
};

#endif // OPENDJ_HAVE_VISUALIZER

//==============================================================================
Visualizer::Visualizer() = default;

Visualizer::~Visualizer()
{
    stop();
}

bool Visualizer::start ([[maybe_unused]] const VisualizerSettings& settings, juce::String& error)
{
#if OPENDJ_HAVE_VISUALIZER
    stop();

    frameWidth = settings.width;
    frameHeight = settings.height;

    renderer = std::make_unique<Renderer> (*this, settings);

    if (! renderer->startUp (error))
    {
        renderer.reset();

        const juce::ScopedLock lock (failureLock);
        failureReason = error;
        return false;
    }

    {
        const juce::ScopedLock lock (failureLock);
        failureReason.clear();
    }

    return true;
#else
    error = "This build has no visualiser: see the visualiser note in ROADMAP.md.";

    const juce::ScopedLock lock (failureLock);
    failureReason = error;
    return false;
#endif
}

void Visualizer::stop()
{
#if OPENDJ_HAVE_VISUALIZER
    if (renderer != nullptr)
    {
        renderer->shutDown();
        renderer.reset();
    }
#endif

    running.store (false, std::memory_order_relaxed);
}

void Visualizer::write ([[maybe_unused]] const juce::AudioBuffer<float>& master,
                        [[maybe_unused]] int numSamples)
{
#if OPENDJ_HAVE_VISUALIZER
    // The audio thread calls this whether or not anything is running, so the
    // cheap way out has to come first: one relaxed load and a branch.
    if (! running.load (std::memory_order_relaxed) || renderer == nullptr)
        return;

    if (numSamples > 0 && master.getNumChannels() > 0)
    {
        renderer->writeAudio (master, numSamples);

        // Only ever raised here, and only by this thread, so a load and a
        // store will do; the reader takes it back to zero.
        auto peak = 0.0f;

        for (int channel = 0; channel < juce::jmin (2, master.getNumChannels()); ++channel)
            peak = juce::jmax (peak, master.getMagnitude (channel, 0, numSamples));

        if (peak > inputPeak.load (std::memory_order_relaxed))
            inputPeak.store (peak, std::memory_order_relaxed);
    }
#endif
}

bool Visualizer::copyLatestFrame ([[maybe_unused]] std::vector<unsigned char>& destination) const
{
#if OPENDJ_HAVE_VISUALIZER
    return renderer != nullptr && renderer->copyLatestFrame (destination);
#else
    return false;
#endif
}

juce::String Visualizer::getCurrentPresetName() const
{
#if OPENDJ_HAVE_VISUALIZER
    return renderer != nullptr ? renderer->currentPreset() : juce::String();
#else
    return {};
#endif
}

void Visualizer::nextPreset()
{
#if OPENDJ_HAVE_VISUALIZER
    if (renderer != nullptr)
        renderer->requestNextPreset();
#endif
}

juce::String Visualizer::getStatusMessage() const
{
    {
        const juce::ScopedLock lock (failureLock);

        if (failureReason.isNotEmpty())
            return "Visuals: " + failureReason;
    }

    if (! isRunning())
        return {};

    juce::String message;
    message << "Visuals " << getFrameWidth() << "x" << getFrameHeight();

    if (const auto preset = getCurrentPresetName(); preset.isNotEmpty())
        message << ", " << preset;

    return message;
}

} // namespace opendj

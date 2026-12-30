cmake_minimum_required(VERSION 3.22)

project(OpenDJ
    VERSION 0.2.1
    DESCRIPTION "Free and open source DJ software"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()

option(OPENDJ_BUILD_TESTS "Build the unit test target" ON)
option(OPENDJ_ENABLE_ASIO "Enable ASIO output on Windows (requires the ASIO SDK)" OFF)
set(OPENDJ_ASIO_SDK_PATH "" CACHE PATH "Path to a local copy of the Steinberg ASIO SDK")

# ---------------------------------------------------------------------------
# Dependencies
# ---------------------------------------------------------------------------
# Keep the existing default, while allowing platform scripts to isolate their
# dependency sources and build trees with -DFETCHCONTENT_BASE_DIR.
set(FETCHCONTENT_BASE_DIR "${CMAKE_SOURCE_DIR}/external" CACHE PATH "")
include(FetchContent)

FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.15
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(JUCE)

# Rubber Band does the time stretching behind key lock. It ships a single
# compilation unit with no dependencies of its own, which is the whole reason it
# is compiled here rather than built with its own (Meson) build system. GPLv2 or
# later, so licence compatible.
FetchContent_Declare(rubberband
    URL https://github.com/breakfastquay/rubberband/archive/refs/tags/v4.0.0.tar.gz)
FetchContent_MakeAvailable(rubberband)

add_library(opendj_rubberband STATIC "${rubberband_SOURCE_DIR}/single/RubberBandSingle.cpp")
target_include_directories(opendj_rubberband SYSTEM PUBLIC "${rubberband_SOURCE_DIR}")
target_compile_options(opendj_rubberband PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>)
set_target_properties(opendj_rubberband PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(WIN32)
    # windows.h defines min and max as macros, which turns every
    # std::numeric_limits<T>::max() inside Rubber Band into a syntax error.
    # NOMINMAX is the standard cure and the reason this target would not
    # compile on MSVC at all.
    target_compile_definitions(opendj_rubberband PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(opendj_rubberband PRIVATE /utf-8)
endif()

# LAME encodes the MP3 the recorder writes. JUCE bundles a FLAC encoder and a
# Vorbis one but no MP3 encoder at all: its LAMEEncoderAudioFormat shells out to
# a lame binary the user has to install, and buffers the whole recording to a
# temporary WAV before converting it, which for a three hour set is gigabytes of
# scratch file and minutes of waiting after the stop button. Compiling the
# library in costs one dependency and removes both. LGPL 2.1 or later, so
# licence compatible.
# SourceForge is the upstream host and goes down for hours at a time, which
# fails every build at configure. The hash is pinned, so the mirrors below it,
# which carry the identical tarball, are tried in order and cost nothing in trust.
FetchContent_Declare(lame
    URL      https://downloads.sourceforge.net/project/lame/lame/3.100/lame-3.100.tar.gz
             https://deb.debian.org/debian/pool/main/l/lame/lame_3.100.orig.tar.gz
             https://ftp.osuosl.org/pub/blfs/conglomeration/lame/lame-3.100.tar.gz
    URL_HASH SHA256=ddfe36cab873794038ae2c1210557ad34857a4b6bdc515785d1da9e175b1da1e)
FetchContent_MakeAvailable(lame)

include("${CMAKE_SOURCE_DIR}/cmake/lame.cmake")

# SQLite holds the track library. The system library is used where the
# platform has one, and the public domain amalgamation is fetched and compiled
# in otherwise, which is the Windows case.
find_package(SQLite3 QUIET)

if(SQLite3_FOUND)
    add_library(opendj_sqlite3 INTERFACE)
    target_link_libraries(opendj_sqlite3 INTERFACE SQLite::SQLite3)
else()
    FetchContent_Declare(sqlite3
        URL https://www.sqlite.org/2026/sqlite-amalgamation-3510200.zip)
    FetchContent_MakeAvailable(sqlite3)

    add_library(opendj_sqlite3 STATIC "${sqlite3_SOURCE_DIR}/sqlite3.c")
    target_include_directories(opendj_sqlite3 SYSTEM PUBLIC "${sqlite3_SOURCE_DIR}")
    target_compile_definitions(opendj_sqlite3 PRIVATE
        SQLITE_THREADSAFE=1
        SQLITE_OMIT_LOAD_EXTENSION=1
        SQLITE_DQS=0)
    target_compile_options(opendj_sqlite3 PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>)
    set_target_properties(opendj_sqlite3 PROPERTIES POSITION_INDEPENDENT_CODE ON)

    if(UNIX)
        target_link_libraries(opendj_sqlite3 PUBLIC ${CMAKE_DL_LIBS})
    endif()
endif()

# OpenVINO runs the stem separation model in this process. Optional on purpose:
# it is a large dependency and a hundred megabytes of weights, and a build
# without it is a complete DJ application that simply cannot separate stems.
find_package(OpenVINO QUIET COMPONENTS Runtime)

if(OpenVINO_FOUND)
    message(STATUS "OpenVINO found: stem separation will be built in")

    # Windows does not look in OpenVINO's install folder for its DLLs, and the
    # winget package does not put it on PATH, so a program linked against it
    # fails to start (0xC0000135) unless they sit next to it. The CPU and GPU
    # plugins and the reader for the converted model are what stem separation
    # uses; the NPU compiler alone is eighty megabytes it never loads.
    if(WIN32)
        get_filename_component(OPENDJ_OPENVINO_ROOT "${OpenVINO_DIR}/.." ABSOLUTE)
        set(OPENDJ_OPENVINO_DLLS
            "${OPENDJ_OPENVINO_ROOT}/bin/intel64/Release/openvino.dll"
            "${OPENDJ_OPENVINO_ROOT}/bin/intel64/Release/openvino_ir_frontend.dll"
            "${OPENDJ_OPENVINO_ROOT}/bin/intel64/Release/openvino_intel_cpu_plugin.dll"
            "${OPENDJ_OPENVINO_ROOT}/bin/intel64/Release/openvino_intel_gpu_plugin.dll"
            "${OPENDJ_OPENVINO_ROOT}/bin/intel64/Release/openvino_auto_plugin.dll"
            "${OPENDJ_OPENVINO_ROOT}/3rdparty/tbb/bin/tbb12.dll"
            "${OPENDJ_OPENVINO_ROOT}/3rdparty/tbb/bin/tbbmalloc.dll"
            "${OPENDJ_OPENVINO_ROOT}/3rdparty/tbb/bin/tbbbind_2_5.dll")

        function(opendj_copy_openvino_dlls target)
            foreach(dll IN LISTS OPENDJ_OPENVINO_DLLS)
                if(EXISTS "${dll}")
                    add_custom_command(TARGET ${target} POST_BUILD
                        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dll}" "$<TARGET_FILE_DIR:${target}>")
                endif()
            endforeach()
        endfunction()
    endif()
else()
    message(STATUS "OpenVINO not found: OpenDJ will build without stem separation")
endif()

# ONNX Runtime puts stem separation on a GPU OpenVINO cannot reach: NVIDIA
# through CUDA, or a Mac's through Core ML. Optional like OpenVINO, and found
# only where asked for, as the root of one of Microsoft's release archives;
# setup-windows.ps1 fetches the CUDA one and build.ps1 passes it here.
set(OPENDJ_ONNXRUNTIME_ROOT "" CACHE PATH "Root of an ONNX Runtime release archive, for stems on the GPU")

file(TO_CMAKE_PATH "${OPENDJ_ONNXRUNTIME_ROOT}" OPENDJ_ONNXRUNTIME_ROOT)

if(OPENDJ_ONNXRUNTIME_ROOT AND EXISTS "${OPENDJ_ONNXRUNTIME_ROOT}/include/onnxruntime_cxx_api.h")
    find_library(OPENDJ_ONNXRUNTIME_LIBRARY NAMES onnxruntime
        PATHS "${OPENDJ_ONNXRUNTIME_ROOT}/lib" NO_DEFAULT_PATH REQUIRED)

    add_library(opendj_onnxruntime INTERFACE)
    target_include_directories(opendj_onnxruntime SYSTEM INTERFACE "${OPENDJ_ONNXRUNTIME_ROOT}/include")
    target_link_libraries(opendj_onnxruntime INTERFACE "${OPENDJ_ONNXRUNTIME_LIBRARY}")
    target_compile_definitions(opendj_onnxruntime INTERFACE OPENDJ_HAVE_ONNXRUNTIME=1)
    # The real file behind libonnxruntime.dylib's symlinks, for copying.
    file(REAL_PATH "${OPENDJ_ONNXRUNTIME_LIBRARY}" OPENDJ_ONNXRUNTIME_LIBRARY_FILE)
    set(OPENDJ_HAVE_ONNXRUNTIME ON)

    message(STATUS "ONNX Runtime found: stems can be separated on the GPU")

    # The runtime and its CUDA provider go next to the program, as OpenVINO's
    # do. NVIDIA's own libraries do not: they are 1.5 GB, and StemModel finds
    # them where setup-windows.ps1 put them. The Mac app carries the runtime in
    # its Frameworks folder, so it runs without the archive it was built from;
    # the library is found there by its install name, libonnxruntime.1.dylib.
    function(opendj_use_onnxruntime target)
        target_link_libraries(${target} PRIVATE opendj_onnxruntime)
        get_target_property(bundle ${target} MACOSX_BUNDLE)

        if(WIN32)
            foreach(dll onnxruntime onnxruntime_providers_shared onnxruntime_providers_cuda)
                if(EXISTS "${OPENDJ_ONNXRUNTIME_ROOT}/lib/${dll}.dll")
                    add_custom_command(TARGET ${target} POST_BUILD
                        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                            "${OPENDJ_ONNXRUNTIME_ROOT}/lib/${dll}.dll" "$<TARGET_FILE_DIR:${target}>")
                endif()
            endforeach()
        elseif(APPLE AND bundle)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:${target}>/Frameworks"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${OPENDJ_ONNXRUNTIME_LIBRARY_FILE}" "$<TARGET_BUNDLE_CONTENT_DIR:${target}>/Frameworks/libonnxruntime.1.dylib")
            # Only the bundle's own folder: CMake would otherwise also add the
            # archive's, a path on the build machine.
            set_property(TARGET ${target} APPEND PROPERTY INSTALL_RPATH "@executable_path/../Frameworks")
            set_property(TARGET ${target} PROPERTY BUILD_WITH_INSTALL_RPATH ON)
        else()
            set_property(TARGET ${target} APPEND PROPERTY BUILD_RPATH "${OPENDJ_ONNXRUNTIME_ROOT}/lib")
        endif()
    endfunction()
endif()

# Ableton Link shares tempo and beat with other applications on the network. It
# is GPLv2 or later, so it can be part of this, and is nothing but headers. Its
# own CMake file is passed over: it would build Link's examples and tests, and
# set this project's C++ standard back to 17.
option(OPENDJ_ENABLE_LINK "Share tempo with other applications through Ableton Link" ON)

if(OPENDJ_ENABLE_LINK)
    FetchContent_Declare(ableton_link
        GIT_REPOSITORY https://github.com/Ableton/link.git
        GIT_TAG        Link-4.1.1
        GIT_SHALLOW    TRUE
        SOURCE_SUBDIR  no-cmake-file-here)
    FetchContent_MakeAvailable(ableton_link)

    include("${ableton_link_SOURCE_DIR}/cmake_include/ConfigureAbletonLink.cmake")
    ConfigureAbletonLink("${ableton_link_SOURCE_DIR}")
endif()

# projectM draws the MilkDrop visuals, both in the window and into the
# broadcast. Optional in the same spirit as OpenVINO above: a build without it
# is a complete DJ application that simply has no visualiser.
#
# It needs an OpenGL context that does not belong to a window, so that the
# visuals keep being drawn with the panel closed and so a test can measure real
# pixels on a machine with no display at all. On Linux that context comes from
# EGL, which is what is looked for here; the visualiser is built only if it is
# there. Windows gets it from WGL and macOS from CGL, both part of the OS.
option(OPENDJ_ENABLE_VISUALIZER "Build the projectM visualiser" ON)

set(OPENDJ_VISUALIZER_AVAILABLE OFF)

if(OPENDJ_ENABLE_VISUALIZER)
    if(UNIX AND NOT APPLE)
        find_package(OpenGL QUIET COMPONENTS OpenGL EGL)

        if(TARGET OpenGL::EGL AND TARGET OpenGL::GL)
            set(OPENDJ_VISUALIZER_AVAILABLE ON)
        else()
            message(STATUS "EGL not found: OpenDJ will build without the visualiser")
        endif()
    elseif(WIN32)
        # Windows has no surfaceless anything, so the context comes from WGL
        # and hangs off a window that is never shown; see Visualizer.cpp. This
        # asks for nothing but opengl32, which is part of the OS, so it is
        # effectively always on. Whether the machine can actually give out a
        # 3.3 core context is a question only the driver can answer, and it is
        # asked at run time, where a no becomes a sentence in the status bar
        # rather than a build without visuals.
        find_package(OpenGL QUIET COMPONENTS OpenGL)

        if(TARGET OpenGL::GL)
            set(OPENDJ_VISUALIZER_AVAILABLE ON)
        else()
            message(STATUS "No OpenGL found: OpenDJ will build without the visualiser")
        endif()
    elseif(APPLE)
        # CGL hands out a context that belongs to no window, and the framework
        # it lives in is part of the OS. Apple has deprecated OpenGL but still
        # ships it, with a 4.1 core profile, on Apple Silicon and Intel alike.
        find_package(OpenGL QUIET COMPONENTS OpenGL)

        if(TARGET OpenGL::GL)
            set(OPENDJ_VISUALIZER_AVAILABLE ON)
        else()
            message(STATUS "No OpenGL found: OpenDJ will build without the visualiser")
        endif()
    endif()
endif()

if(OPENDJ_VISUALIZER_AVAILABLE)
    # v4, not the 3.x most distributions package: the C API used here only
    # exists in v4, and the two are not source compatible. Built here rather
    # than found so every platform gets the same version. LGPL 2.1 or later,
    # so licence compatible.
    FetchContent_Declare(projectm
        GIT_REPOSITORY https://github.com/projectM-visualizer/projectm.git
        GIT_TAG        v4.1.8
        GIT_SHALLOW    TRUE
        # Draws into the framebuffer it is called with; see the script.
        PATCH_COMMAND  ${CMAKE_COMMAND} -P ${CMAKE_SOURCE_DIR}/cmake/PatchProjectM.cmake
        UPDATE_DISCONNECTED TRUE)

    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(ENABLE_PLAYLIST ON CACHE BOOL "" FORCE)
    set(ENABLE_SYSTEM_PROJECTM_EVAL OFF CACHE BOOL "" FORCE)
    set(ENABLE_SDL_UI OFF CACHE BOOL "" FORCE)
    set(ENABLE_INSTALL OFF CACHE BOOL "" FORCE)

    if(WIN32)
        # projectM reaches OpenGL through GLEW on Windows -- its own
        # projectM-opengl.h includes <GL/glew.h> and <GL/wglew.h> there, where
        # on Linux it takes the entry points Mesa exports -- and it asks for it
        # with find_package(GLEW REQUIRED). Everyone else answers that with
        # vcpkg; this repository builds its dependencies, so GLEW is built here
        # too, like JUCE and Rubber Band and projectM itself.
        #
        # Perlmint's fork rather than the original because it ships the
        # generated glew.c. The original generates it from the OpenGL registry
        # as part of its release tarball, so its git tree alone will not build.
        # Modified BSD, so licence compatible.
        FetchContent_Declare(glew
            GIT_REPOSITORY https://github.com/Perlmint/glew-cmake.git
            GIT_TAG        glew-cmake-2.2.0-1
            GIT_SHALLOW    TRUE)

        set(glew-cmake_BUILD_SHARED OFF CACHE BOOL "" FORCE)
        set(glew-cmake_BUILD_STATIC ON CACHE BOOL "" FORCE)
        set(ONLY_LIBS ON CACHE BOOL "" FORCE)
        FetchContent_MakeAvailable(glew)

        # projectM looks for a target called GLEW::glew, and no GLEW build
        # defines that name in its own tree: this one calls it libglew_static,
        # and the original only puts the GLEW:: namespace on an installed
        # export set. So the name it looks for is made here. Without this the
        # configure succeeds, GLEW quietly drops out of projectM's link line,
        # and the build ends in hundreds of unresolved __glew symbols.
        add_library(GLEW::glew ALIAS libglew_static)

        # ...and cmake/FindGLEW.cmake, which only reports that target, goes
        # where projectM's find_package(GLEW REQUIRED) will find it. Windows
        # only, so nothing about the Linux configure changes.
        list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")
    endif()

    FetchContent_MakeAvailable(projectm)

    message(STATUS "projectM found: the visualiser will be built in")
endif()

# Sources shared by the application and the test binary, so the two cannot
# drift apart. Nothing in here includes a UI header.
set(OPENDJ_ENGINE_SOURCES
    ${CMAKE_SOURCE_DIR}/src/core/AudioEngine.cpp
    ${CMAKE_SOURCE_DIR}/src/core/AppCapture.cpp
    $<$<PLATFORM_ID:Darwin>:${CMAKE_SOURCE_DIR}/src/core/AppCapture_mac.mm>
    $<$<PLATFORM_ID:Windows>:${CMAKE_SOURCE_DIR}/src/core/AppCapture_windows.cpp>
    $<$<PLATFORM_ID:Linux>:${CMAKE_SOURCE_DIR}/src/core/AppCapture_linux.cpp>
    ${CMAKE_SOURCE_DIR}/src/online/ArchiveCatalogue.cpp
    ${CMAKE_SOURCE_DIR}/src/visual/CdgTrack.cpp
    ${CMAKE_SOURCE_DIR}/src/online/ArchiveClient.cpp
    ${CMAKE_SOURCE_DIR}/src/core/Deck.cpp
    ${CMAKE_SOURCE_DIR}/src/core/AutoMix.cpp
    ${CMAKE_SOURCE_DIR}/src/core/LinkSession.cpp
    ${CMAKE_SOURCE_DIR}/src/core/MixPoints.cpp
    ${CMAKE_SOURCE_DIR}/src/core/MicInput.cpp
    ${CMAKE_SOURCE_DIR}/src/core/TimecodeInput.cpp
    ${CMAKE_SOURCE_DIR}/src/core/TimecodeTracker.cpp
    ${CMAKE_SOURCE_DIR}/src/core/Mixer.cpp
    ${CMAKE_SOURCE_DIR}/src/core/MasterEffects.cpp
    ${CMAKE_SOURCE_DIR}/src/core/StemEffect.cpp
    ${CMAKE_SOURCE_DIR}/src/core/WiredMemory.cpp
    ${CMAKE_SOURCE_DIR}/src/core/ResidentAudio.cpp
    ${CMAKE_SOURCE_DIR}/src/core/DeviceEndpoint.cpp
    ${CMAKE_SOURCE_DIR}/src/core/PluginHost.cpp
    ${CMAKE_SOURCE_DIR}/src/core/OutputRouter.cpp
    ${CMAKE_SOURCE_DIR}/src/stream/Broadcaster.cpp
    ${CMAKE_SOURCE_DIR}/src/stream/IcecastConnection.cpp
    ${CMAKE_SOURCE_DIR}/src/stream/RtmpBroadcaster.cpp
    ${CMAKE_SOURCE_DIR}/src/stream/RtmpConnection.cpp
    ${CMAKE_SOURCE_DIR}/src/core/Sampler.cpp
    ${CMAKE_SOURCE_DIR}/src/core/SetRecorder.cpp
    ${CMAKE_SOURCE_DIR}/src/core/Mp3Writer.cpp
    ${CMAKE_SOURCE_DIR}/src/analysis/KeyDetector.cpp
    ${CMAKE_SOURCE_DIR}/src/analysis/Loudness.cpp
    ${CMAKE_SOURCE_DIR}/src/analysis/TrackAnalysis.cpp
    ${CMAKE_SOURCE_DIR}/src/analysis/TrackAnalyser.cpp
    ${CMAKE_SOURCE_DIR}/src/analysis/TrackDecoder.cpp
    ${CMAKE_SOURCE_DIR}/src/analysis/StemDsp.cpp
    ${CMAKE_SOURCE_DIR}/src/analysis/StemQueue.cpp
    ${CMAKE_SOURCE_DIR}/src/analysis/StemSeparator.cpp
    ${CMAKE_SOURCE_DIR}/src/analysis/StemModel.cpp
    ${CMAKE_SOURCE_DIR}/src/control/Action.cpp
    ${CMAKE_SOURCE_DIR}/src/control/ActionDispatcher.cpp
    ${CMAKE_SOURCE_DIR}/src/control/KeyMap.cpp
    ${CMAKE_SOURCE_DIR}/src/control/MidiMapping.cpp
    ${CMAKE_SOURCE_DIR}/src/control/MidiLearn.cpp
    ${CMAKE_SOURCE_DIR}/src/control/MidiControlSurface.cpp
    ${CMAKE_SOURCE_DIR}/src/control/AlsaMidiCompat.cpp
    ${CMAKE_SOURCE_DIR}/src/light/DmxOutput.cpp
    ${CMAKE_SOURCE_DIR}/src/light/LightController.cpp
    ${CMAKE_SOURCE_DIR}/src/light/LightSettings.cpp
    ${CMAKE_SOURCE_DIR}/src/light/LightShow.cpp
    ${CMAKE_SOURCE_DIR}/src/light/MulticastSocket.cpp
    ${CMAKE_SOURCE_DIR}/src/light/Os2l.cpp
    ${CMAKE_SOURCE_DIR}/src/light/SerialPort.cpp
    ${CMAKE_SOURCE_DIR}/src/light/ServiceFinder.cpp
    ${CMAKE_SOURCE_DIR}/src/library/Library.cpp
    ${CMAKE_SOURCE_DIR}/src/library/LibraryScanner.cpp
    ${CMAKE_SOURCE_DIR}/src/library/PioneerAnalysis.cpp
    ${CMAKE_SOURCE_DIR}/src/library/PioneerAudio.cpp
    ${CMAKE_SOURCE_DIR}/src/library/PioneerDatabase.cpp
    ${CMAKE_SOURCE_DIR}/src/library/PioneerExport.cpp
    ${CMAKE_SOURCE_DIR}/src/library/PioneerAnalysis.cpp
    ${CMAKE_SOURCE_DIR}/src/library/PioneerAudio.cpp
    ${CMAKE_SOURCE_DIR}/src/library/PioneerDatabase.cpp
    ${CMAKE_SOURCE_DIR}/src/library/PioneerAnalysis.cpp
    ${CMAKE_SOURCE_DIR}/src/library/PioneerDatabase.cpp
    ${CMAKE_SOURCE_DIR}/src/library/PioneerDatabase.cpp
    ${CMAKE_SOURCE_DIR}/src/library/CollectionImport.cpp
    ${CMAKE_SOURCE_DIR}/src/library/CoverArt.cpp
    ${CMAKE_SOURCE_DIR}/src/library/ITunesImport.cpp
    ${CMAKE_SOURCE_DIR}/src/library/RekordboxImport.cpp
    ${CMAKE_SOURCE_DIR}/src/library/SeratoImport.cpp
    ${CMAKE_SOURCE_DIR}/src/library/TagContainers.cpp
    ${CMAKE_SOURCE_DIR}/src/library/TagReader.cpp
    ${CMAKE_SOURCE_DIR}/src/library/TagWriter.cpp
    ${CMAKE_SOURCE_DIR}/src/visual/Visualizer.cpp)

# ---------------------------------------------------------------------------
# Application target
# ---------------------------------------------------------------------------
set(OPENDJ_MACOS_APP_OPTIONS)
if(APPLE)
    list(APPEND OPENDJ_MACOS_APP_OPTIONS
        MICROPHONE_PERMISSION_ENABLED TRUE
        MICROPHONE_PERMISSION_TEXT "OpenDJ uses audio input for the microphone mixer, broadcasts, and turntables with control records."
        PLIST_TO_MERGE "<plist><dict><key>NSLocalNetworkUsageDescription</key><string>OpenDJ uses the local network to share its tempo with other music applications through Ableton Link, and to control lights.</string><key>NSAudioCaptureUsageDescription</key><string>OpenDJ can play another application, such as a browser, through its aux channel. It hears only what you choose for the aux.</string></dict></plist>")
endif()

juce_add_gui_app(OpenDJ
    PRODUCT_NAME  "OpenDJ"
    COMPANY_NAME  "OpenDJ"
    BUNDLE_ID     "me.interdo.opendj"
    VERSION       ${PROJECT_VERSION}
    # The same mark the repository carries, so the taskbar, the title bar and
    # the readme are recognisably one product. JUCE builds the platform icon
    # from these: an .ico on Windows, an .icns in a macOS bundle.
    ICON_BIG      ${CMAKE_SOURCE_DIR}/images/icon.png
    ICON_SMALL    ${CMAKE_SOURCE_DIR}/images/icon-256.png
    NEEDS_CURL    TRUE
    ${OPENDJ_MACOS_APP_OPTIONS})

if(APPLE)
    juce_add_bundle_resources_directory(OpenDJ "${CMAKE_SOURCE_DIR}/mappings")
endif()

juce_generate_juce_header(OpenDJ)

target_sources(OpenDJ PRIVATE
    ${OPENDJ_ENGINE_SOURCES}
    src/app/Main.cpp
    src/app/MainComponent.cpp
    src/app/PerformanceProbe.cpp
    $<$<PLATFORM_ID:Darwin>:${CMAKE_SOURCE_DIR}/src/ui/WindowLayer_mac.mm>
    src/app/Settings.cpp
    src/ui/BeatMatchComponent.cpp
    src/ui/BrowserComponent.cpp
    src/ui/TagEditorComponent.cpp
    src/ui/DeckComponent.cpp
    src/ui/BeatGridEditor.cpp
    src/ui/KeyboardSetupComponent.cpp
    src/ui/LightsComponent.cpp
    src/ui/TimecodeSetupComponent.cpp
    src/ui/ArchiveComponent.cpp
    src/ui/KaraokeComponent.cpp
    src/ui/MidiSetupComponent.cpp
    src/ui/PlatterComponent.cpp
    src/ui/WaveformComponent.cpp
    src/ui/MixerComponent.cpp
    src/ui/MasterFxComponent.cpp
    src/ui/SamplerComponent.cpp
    src/ui/MicComponent.cpp
    src/ui/AudioRolesComponent.cpp
    src/ui/VisualizerComponent.cpp
    src/ui/NowPlayingOverlay.cpp
    src/ui/PlaylistComponent.cpp)

target_include_directories(OpenDJ PRIVATE src)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(OpenDJ PRIVATE "LINKER:--as-needed")
endif()

# On a Mac, JUCE can draw the window through a CAMetalLayer of its own rather
# than the layer AppKit gives a view. Measured for #48, the difference is not
# the GPU but what gets painted: AppKit hands a view one rectangle, the union
# of everything that changed, so two waveforms and the meters between them
# repainted every button across the top of the window, every frame. JUCE's
# Metal layer paints each changed rectangle by itself into a bitmap it keeps,
# and copies that to the screen from a Metal thread without the message thread
# waiting for it. Nothing new to link: JUCE already links Metal weakly, and
# falls back to the ordinary layer on a Mac where no Metal device is found.
option(OPENDJ_ENABLE_METAL "On macOS, draw the window through JUCE's Metal layer" OFF)

if(APPLE AND OPENDJ_ENABLE_METAL)
    target_compile_definitions(OpenDJ PRIVATE JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS=1)
    message(STATUS "The window will be drawn through JUCE's Metal layer")
endif()

# HTTPS for the Internet Archive tab. On Linux that is libcurl, loaded the
# first time it is wanted, so OpenDJ still starts on a system without it and
# only that tab says so. --as-needed keeps the linker from making it a hard
# dependency all the same. NEEDS_CURL above sets JUCE_USE_CURL itself.
target_compile_definitions(OpenDJ PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_LOAD_CURL_SYMBOLS_LAZILY=1
    JUCE_STRICT_REFCOUNTEDPOINTER=1
    # VST3 effects in the master FX slots. JUCE carries the VST3 SDK itself,
    # so this needs nothing installed.
    JUCE_PLUGINHOST_VST3=1
    # MP3 is what most record collections are made of, and JUCE leaves its
    # decoder off by default. The patents it was guarding against expired in
    # 2017.
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:OpenDJ,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:OpenDJ,JUCE_VERSION>")

if(UNIX AND NOT APPLE)
    # JACK is how a Linux desktop gets at all four outputs of a controller's
    # audio interface with low latency. PipeWire presents itself as a JACK
    # server, so this covers a stock modern desktop too. JUCE loads libjack at
    # run time, so a machine without it still starts and falls back to ALSA.
    target_compile_definitions(OpenDJ PRIVATE JUCE_JACK=1)
endif()

if(OPENDJ_ENABLE_ASIO AND WIN32)
    if(NOT OPENDJ_ASIO_SDK_PATH)
        message(FATAL_ERROR "OPENDJ_ENABLE_ASIO is ON but OPENDJ_ASIO_SDK_PATH is not set.")
    endif()
    target_compile_definitions(OpenDJ PRIVATE JUCE_ASIO=1)
    target_include_directories(OpenDJ PRIVATE "${OPENDJ_ASIO_SDK_PATH}/common")
endif()

if(OpenVINO_FOUND)
    target_compile_definitions(OpenDJ PRIVATE OPENDJ_HAVE_OPENVINO=1)
    target_link_libraries(OpenDJ PRIVATE openvino::runtime)

    if(WIN32)
        opendj_copy_openvino_dlls(OpenDJ)
    endif()
endif()

if(OPENDJ_HAVE_ONNXRUNTIME)
    opendj_use_onnxruntime(OpenDJ)
endif()

if(OPENDJ_ENABLE_LINK)
    target_compile_definitions(OpenDJ PRIVATE OPENDJ_HAVE_LINK=1)
    target_link_libraries(OpenDJ PRIVATE Ableton::Link)
endif()

if(OPENDJ_VISUALIZER_AVAILABLE)
    target_compile_definitions(OpenDJ PRIVATE OPENDJ_HAVE_VISUALIZER=1)
    target_link_libraries(OpenDJ PRIVATE libprojectM::projectM libprojectM::playlist)

    if(WIN32)
        # opengl32 for wgl* and the 1.1 entry points, GLEW for everything
        # after them, gdi32 for the pixel format and user32 for the hidden
        # window. JUCE asks for user32 with a pragma of its own, but the test
        # binary has no graphics module in it, so both are named here rather
        # than arriving by luck.
        target_link_libraries(OpenDJ PRIVATE GLEW::glew OpenGL::GL gdi32 user32)
    elseif(APPLE)
        target_link_libraries(OpenDJ PRIVATE OpenGL::GL)
    else()
        target_link_libraries(OpenDJ PRIVATE OpenGL::EGL OpenGL::GL)
    endif()
endif()

target_link_libraries(OpenDJ PRIVATE
    juce::juce_audio_utils
    juce::juce_audio_devices
    juce::juce_dsp
    opendj_rubberband
    opendj_sqlite3
    opendj_lame
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags)

if(MSVC)
    target_compile_options(OpenDJ PRIVATE /utf-8)
endif()

# ---------------------------------------------------------------------------
# Installation
#
# The mappings have to land somewhere the application will look. It searches
# up from its own executable for share/opendj/mappings, so an installed
# /usr/local/bin/opendj finds /usr/local/share/opendj/mappings, and it reads
# the XDG data directories too, so a user's own mappings in
# ~/.local/share/opendj/mappings take precedence over the ones installed here.
#
# Everything here is in the "opendj" component, and installing means
#
#     cmake --install build --component opendj
#
# rather than a bare `cmake --install`. JUCE is brought in with FetchContent and
# carries its own install rules, which are not guarded by anything, so a plain
# install would also deposit the JUCE CMake package and its juceaide build tool
# into the prefix. Naming a component leaves all of that behind.
# ---------------------------------------------------------------------------
include(GNUInstallDirs)

# Lower case on the command line, whatever the product is called in the window
# title, because that is what a binary in the path is expected to look like.
install(PROGRAMS "$<TARGET_FILE:OpenDJ>"
        DESTINATION "${CMAKE_INSTALL_BINDIR}"
        RENAME opendj
        COMPONENT opendj)

# `cmake --install --strip` only knows how to strip what install(TARGETS) put
# there, and the rename above rules that form out. The default configuration
# carries debug info that is over ninety percent of the binary, so honour the
# flag by hand for the one file it matters for.
if(CMAKE_STRIP)
    install(CODE "
        if(CMAKE_INSTALL_DO_STRIP)
            execute_process(COMMAND \"${CMAKE_STRIP}\"
                \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/opendj\")
        endif()"
        COMPONENT opendj)
endif()

install(DIRECTORY mappings/
        DESTINATION "${CMAKE_INSTALL_DATADIR}/opendj/mappings"
        COMPONENT opendj
        FILES_MATCHING PATTERN "*.json")

if(UNIX AND NOT APPLE)
    install(FILES packaging/opendj.desktop
            DESTINATION "${CMAKE_INSTALL_DATADIR}/applications"
            COMPONENT opendj)

    install(FILES packaging/opendj.svg
            DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
            COMPONENT opendj)

    # -----------------------------------------------------------------------
    # Packaging: `cpack -G RPM` in the build folder, which is what
    # scripts/package-fedora.sh does. Only the opendj component goes in, for
    # the same reason the install above names it: JUCE's own install rules
    # would otherwise put its CMake package and build tool in too.
    # -----------------------------------------------------------------------
    set(CPACK_PACKAGE_NAME "opendj")
    set(CPACK_PACKAGE_VENDOR "OpenDJ")
    set(CPACK_PACKAGE_CONTACT "OpenDJ <https://github.com/s4turns/opendj>")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
    set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/s4turns/opendj")
    set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/LICENSE")
    set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
    # A one-package build ignores the component list and packs everything,
    # so it has to be a component build that puts its one component in one
    # package under the plain name.
    set(CPACK_COMPONENTS_ALL opendj)
    set(CPACK_RPM_COMPONENT_INSTALL ON)
    set(CPACK_COMPONENTS_GROUPING ALL_COMPONENTS_IN_ONE)
    set(CPACK_STRIP_FILES ON)

    set(CPACK_RPM_PACKAGE_LICENSE "GPL-3.0-or-later")
    set(CPACK_RPM_PACKAGE_GROUP "Applications/Multimedia")
    set(CPACK_RPM_PACKAGE_URL "${CPACK_PACKAGE_HOMEPAGE_URL}")
    set(CPACK_RPM_PACKAGE_DESCRIPTION
        "Free and open source DJ software: decks with time stretching and key lock, \
a mixer with EQ and effects, beat matching, a library, controller mappings, \
recording and broadcasting.")
    set(CPACK_RPM_PACKAGE_RELEASE "1")
    set(CPACK_RPM_PACKAGE_RELEASE_DIST ON)
    set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
    # rpmbuild finds what the binary links, but JUCE opens X11 and its
    # extensions with dlopen, so those have to be named. JACK is dlopen'd too
    # and is optional: without it the program falls back to ALSA.
    set(CPACK_RPM_PACKAGE_AUTOREQ ON)
    set(CPACK_RPM_PACKAGE_REQUIRES
        "libX11, libXext, libXinerama, libXrandr, libXcursor, libXcomposite, alsa-lib, freetype, fontconfig, hicolor-icon-theme, libcurl.so.4()(64bit)")
    set(CPACK_RPM_PACKAGE_SUGGESTS "pipewire-jack-audio-connection-kit, ffmpeg")
    # Directories every Fedora system already owns, which the package must not
    # claim as its own or it conflicts with filesystem and hicolor-icon-theme.
    set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
        /usr/share/applications
        /usr/share/icons
        /usr/share/icons/hicolor
        /usr/share/icons/hicolor/scalable
        /usr/share/icons/hicolor/scalable/apps)

    include(CPack)
endif()

if(OPENDJ_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

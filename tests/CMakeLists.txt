include(FetchContent)

FetchContent_Declare(Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG        v3.7.1
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(Catch2)

# A console app rather than a bare executable, so the JUCE modules the engine
# needs are configured exactly as they are for the application itself.
juce_add_console_app(opendj-tests
    PRODUCT_NAME "OpenDJ tests"
    NEEDS_CURL   FALSE)

target_sources(opendj-tests PRIVATE
    ActionDispatcher_test.cpp
    AudioEngine_test.cpp
    RealtimeStats_test.cpp
    Broadcast_test.cpp
    RtmpBroadcast_test.cpp
    Visualizer_test.cpp
    FramePixels_test.cpp
    Mixer_test.cpp
    WiredDelayLine_test.cpp
    DriftRing_test.cpp
    DeviceEndpoint_test.cpp
    DeviceHardware_test.cpp
    AppCapture_test.cpp
    MasterEffects_test.cpp
    PluginHost_test.cpp
    PluginSlot_test.cpp
    OutputRouter_test.cpp
    Deck_test.cpp
    Loop_test.cpp
    MicInput_test.cpp
    TimecodeTracker_test.cpp
    TimecodeInput_test.cpp
    Archive_test.cpp
    CdgTrack_test.cpp
    Sampler_test.cpp
    Settings_test.cpp
    ${CMAKE_SOURCE_DIR}/src/app/Settings.cpp
    ${CMAKE_SOURCE_DIR}/src/ui/WaveformComponent.cpp
    SetRecorder_test.cpp
    TrackDecoder_test.cpp
    TrackAnalyser_test.cpp
    KeyDetector_test.cpp
    KeyMap_test.cpp
    MidiMapping_test.cpp
    MidiLearn_test.cpp
    AngleMath_test.cpp
    OverlayMath_test.cpp
    AutoMix_test.cpp
    MixPoints_test.cpp
    Loudness_test.cpp
    TempoMath_test.cpp
    TapTempo_test.cpp
    StemModel_test.cpp
    StemSpeed_test.cpp
    ResidentAudio_test.cpp
    StemQueue_test.cpp
    WaveformMath_test.cpp
    WaveformComponent_test.cpp
    StemDsp_test.cpp
    Lights_test.cpp
    LinkSession_test.cpp
    OwnedProcess_test.cpp
    Library_test.cpp
    ITunesImport_test.cpp
    RekordboxImport_test.cpp
    PioneerAnalysis_test.cpp
    PioneerAudio_test.cpp
    PioneerDatabase_test.cpp
    PioneerExport_test.cpp
    PioneerAnalysis_test.cpp
    PioneerAudio_test.cpp
    PioneerDatabase_test.cpp
    PioneerAnalysis_test.cpp
    PioneerDatabase_test.cpp
    PioneerDatabase_test.cpp
    SeratoImport_test.cpp
    TagWriter_test.cpp
    LibraryScanner_test.cpp
    TagReader_test.cpp
    ${OPENDJ_ENGINE_SOURCES})

target_include_directories(opendj-tests PRIVATE ${CMAKE_SOURCE_DIR}/src)

target_compile_definitions(opendj-tests PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_PLUGINHOST_VST3=1
    JUCE_STANDALONE_APPLICATION=1
    JUCE_MODAL_LOOPS_PERMITTED=1)

if(OpenVINO_FOUND)
    target_compile_definitions(opendj-tests PRIVATE OPENDJ_HAVE_OPENVINO=1)
    target_link_libraries(opendj-tests PRIVATE openvino::runtime)

    if(WIN32)
        opendj_copy_openvino_dlls(opendj-tests)
    endif()
endif()

if(OPENDJ_HAVE_ONNXRUNTIME)
    opendj_use_onnxruntime(opendj-tests)
endif()

if(OPENDJ_ENABLE_LINK)
    target_compile_definitions(opendj-tests PRIVATE OPENDJ_HAVE_LINK=1)
    target_link_libraries(opendj-tests PRIVATE Ableton::Link)
endif()

if(OPENDJ_VISUALIZER_AVAILABLE)
    target_compile_definitions(opendj-tests PRIVATE OPENDJ_HAVE_VISUALIZER=1)
    target_link_libraries(opendj-tests PRIVATE libprojectM::projectM libprojectM::playlist)

    if(WIN32)
        # opengl32 for wgl* and the 1.1 entry points, GLEW for everything
        # after them, gdi32 for the pixel format and user32 for the hidden
        # window. JUCE asks for user32 with a pragma of its own, but the test
        # binary has no graphics module in it, so both are named here rather
        # than arriving by luck.
        target_link_libraries(opendj-tests PRIVATE GLEW::glew OpenGL::GL gdi32 user32)
    elseif(APPLE)
        target_link_libraries(opendj-tests PRIVATE OpenGL::GL)
    else()
        target_link_libraries(opendj-tests PRIVATE OpenGL::EGL OpenGL::GL)
    endif()
endif()

target_link_libraries(opendj-tests PRIVATE
    Catch2::Catch2WithMain
    juce::juce_audio_devices
    juce::juce_audio_formats
    juce::juce_audio_processors
    juce::juce_dsp
    opendj_rubberband
    opendj_sqlite3
    opendj_lame
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

if(MSVC)
    target_compile_options(opendj-tests PRIVATE /utf-8)
endif()

list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
include(Catch)
catch_discover_tests(opendj-tests)

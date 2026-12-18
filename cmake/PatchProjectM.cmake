# Run by FetchContent in projectM's source folder, once it has been fetched.
# Two changes to projectM 4.1, each applied once however often this is run.

function(opendj_stop source)
    message(FATAL_ERROR "${source} is not the projectM this patch was written for: see ${CMAKE_CURRENT_LIST_FILE}")
endfunction()

# 1. projectM 4.1 draws its finished picture into framebuffer 0, the window's
#    own. The visualiser has no window, so there is no framebuffer 0: the
#    picture went nowhere, and what was read back was whichever of projectM's
#    working buffers happened to be bound last. That is close to the picture,
#    but it is missing the blend from one preset to the next. This has it draw
#    into whatever was bound when it was called instead.

set(source "src/libprojectM/ProjectM.cpp")
file(READ "${source}" text)

if(NOT text MATCHES "openDjTarget")
    set(start "    // Update FPS and other timer values.\n")
    set(bind "    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);\n")

    foreach(expected start bind)
        string(FIND "${text}" "${${expected}}" at)

        if(at EQUAL -1)
            opendj_stop("${source}")
        endif()
    endforeach()

    string(REPLACE "${start}"
        "    GLint openDjTarget = 0;\n    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &openDjTarget);\n\n${start}" text "${text}")
    string(REPLACE "${bind}"
        "    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(openDjTarget));\n" text "${text}")
    file(WRITE "${source}" "${text}")
endif()

# 2. Every shape, wave and grid row is drawn from one small buffer, written
#    over for the next. Writing over a buffer that is waiting to be drawn makes
#    the driver hand the GPU everything so far, and on a Mac that is slow
#    enough that a preset of a few hundred shapes manages ten frames a second.
#    Replacing the buffer's contents outright costs nothing: the old ones are
#    left for whoever is still reading them.

foreach(name CustomShape CustomWaveform Waveform MotionVectors PerPixelMesh FinalComposite Border)
    set(source "src/libprojectM/MilkdropPreset/${name}.cpp")
    file(READ "${source}" text)

    if(text MATCHES "OpenDJ: replaced")
        continue()
    endif()

    # Not through a regular expression: CMake's lists would take the source's
    # semicolons and brackets for its own.
    string(FIND "${text}" "glBufferSubData(" at)

    if(at EQUAL -1)
        opendj_stop("${source}")
    endif()

    string(REPLACE "glBufferSubData(" "openDjReplaceBuffer(" text "${text}")
    set(helper "// OpenDJ: replaced rather than written over; see PatchProjectM.cmake.\n")
    string(APPEND helper "#include <projectM-opengl.h>\n\n")
    string(APPEND helper "static void openDjReplaceBuffer(GLenum target, GLintptr, GLsizeiptr size, const void* data)\n")
    string(APPEND helper "{\n    glBufferData(target, size, data, GL_STREAM_DRAW);\n}\n\n")
    string(FIND "${text}" "namespace libprojectM {" at)

    if(at EQUAL -1)
        opendj_stop("${source}")
    endif()

    string(REPLACE "namespace libprojectM {" "${helper}namespace libprojectM {" text "${text}")
    file(WRITE "${source}" "${text}")
endforeach()

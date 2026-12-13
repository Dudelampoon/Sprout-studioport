# Tests/CMakeLists.txt — standalone build for the Sprout engine tests
# (no JUCE). Run from the repo root:
#   cmake -S Tests -B build-tests -DCMAKE_BUILD_TYPE=Release
#   cmake --build build-tests
#   ctest --test-dir build-tests --output-on-failure

cmake_minimum_required(VERSION 3.22)
project(SproutEngineTests C CXX) # C is needed when the JUCE export test is enabled

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(test_generator
    test_generator.cpp
    ../Source/Engine/IdeaGenerator.cpp
)
target_include_directories(test_generator PRIVATE ../Source/Engine)

add_executable(test_player
    test_player.cpp
    ../Source/Engine/IdeaGenerator.cpp
    ../Source/Engine/PatternPlayer.cpp
    ../Source/Engine/BuiltinSynth.cpp
)
target_include_directories(test_player PRIVATE ../Source/Engine)

add_executable(test_v4
    test_v4.cpp
    ../Source/Engine/IdeaGenerator.cpp
)
target_include_directories(test_v4 PRIVATE ../Source/Engine ../Source/Plugin)

# Bundle vs Split MIDI export test (needs JUCE for juce::MidiFile).
# Only added when a JUCE source tree is available next to the repo
# (the build VM keeps one at ~/workspace/juce-9.0.5).
if (EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../../juce-9.0.5/CMakeLists.txt)
    include(FetchContent)
    FetchContent_Declare(JUCE SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../juce-9.0.5)
    FetchContent_MakeAvailable(JUCE)
    add_executable(test_export
        test_export.cpp
        ../Source/Engine/IdeaGenerator.cpp
        ../Source/Plugin/MidiExport.cpp
    )
    target_include_directories(test_export PRIVATE ../Source/Engine ../Source/Plugin)
    target_link_libraries(test_export PRIVATE juce::juce_audio_basics)
    # juce_core pulls in <curl/curl.h> unless told not to; the export
    # test does no networking.
    target_compile_definitions(test_export PRIVATE JUCE_USE_CURL=0)
    if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(test_export PRIVATE -Wall -Wextra -O2)
    endif()

    # "Every control wired" editor test (needs JUCE GUI + a display:
    # run under xvfb-run on Linux). Builds the real processor +
    # editor, clicks every control, and asserts the state changed.
    add_executable(test_editor
        test_editor.cpp
        ../Source/Engine/IdeaGenerator.cpp
        ../Source/Engine/PatternPlayer.cpp
        ../Source/Engine/BuiltinSynth.cpp
    ../Source/Engine/BuiltinSynth.cpp
        ../Source/Plugin/SproutAudioProcessor.cpp
        ../Source/Plugin/SproutEditor.cpp
        ../Source/Plugin/MidiDrag.cpp
        ../Source/Plugin/MidiExport.cpp
    )
    target_include_directories(test_editor PRIVATE ../Source/Engine ../Source/Plugin)
    target_link_libraries(test_editor PRIVATE juce::juce_audio_utils)
    target_compile_definitions(test_editor PRIVATE JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0)
    # VM quirk (same as the main Linux build): the X11 extension
    # headers/libs live in an unpacked root, not the system paths.
    if (EXISTS $ENV{HOME}/workspace/.x11-dev/root/usr/include)
        target_include_directories(test_editor SYSTEM PRIVATE
            $ENV{HOME}/workspace/.x11-dev/root/usr/include)
        target_link_directories(test_editor PRIVATE
            $ENV{HOME}/workspace/.x11-dev/root/usr/lib/x86_64-linux-gnu)
    endif()
    if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(test_editor PRIVATE -Wall -Wextra -O2)
    endif()

    # v5 drag-and-drop + live record-through test (needs JUCE GUI for
    # the real processor + a fake host playhead; run under xvfb-run
    # like the editor test).
    add_executable(test_drag
        test_drag.cpp
        ../Source/Engine/IdeaGenerator.cpp
        ../Source/Engine/PatternPlayer.cpp
        ../Source/Engine/BuiltinSynth.cpp
    ../Source/Engine/BuiltinSynth.cpp
        ../Source/Plugin/SproutAudioProcessor.cpp
        ../Source/Plugin/SproutEditor.cpp
        ../Source/Plugin/MidiDrag.cpp
        ../Source/Plugin/MidiExport.cpp
    )
    target_include_directories(test_drag PRIVATE ../Source/Engine ../Source/Plugin)
    target_link_libraries(test_drag PRIVATE juce::juce_audio_utils)
    target_compile_definitions(test_drag PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
    # VM quirk (same as the main Linux build): the X11 extension
    # headers/libs live in an unpacked root, not the system paths.
    if (EXISTS $ENV{HOME}/workspace/.x11-dev/root/usr/include)
        target_include_directories(test_drag SYSTEM PRIVATE
            $ENV{HOME}/workspace/.x11-dev/root/usr/include)
        target_link_directories(test_drag PRIVATE
            $ENV{HOME}/workspace/.x11-dev/root/usr/lib/x86_64-linux-gnu)
    endif()
    if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(test_drag PRIVATE -Wall -Wextra -O2)
    endif()

    # Live-screenshot tool (NOT a test): renders the real editor to a
    # PNG for the README. Run under xvfb-run:
    #   xvfb-run -a ./screenshot_editor <output.png>
    add_executable(screenshot_editor
        screenshot_editor.cpp
        ../Source/Engine/IdeaGenerator.cpp
        ../Source/Engine/PatternPlayer.cpp
        ../Source/Engine/BuiltinSynth.cpp
    ../Source/Engine/BuiltinSynth.cpp
        ../Source/Plugin/SproutAudioProcessor.cpp
        ../Source/Plugin/SproutEditor.cpp
        ../Source/Plugin/MidiDrag.cpp
        ../Source/Plugin/MidiExport.cpp
    )
    target_include_directories(screenshot_editor PRIVATE ../Source/Engine ../Source/Plugin)
    target_link_libraries(screenshot_editor PRIVATE juce::juce_audio_utils)
    target_compile_definitions(screenshot_editor PRIVATE JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0)
    if (EXISTS $ENV{HOME}/workspace/.x11-dev/root/usr/include)
        target_include_directories(screenshot_editor SYSTEM PRIVATE
            $ENV{HOME}/workspace/.x11-dev/root/usr/include)
        target_link_directories(screenshot_editor PRIVATE
            $ENV{HOME}/workspace/.x11-dev/root/usr/lib/x86_64-linux-gnu)
    endif()
    if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(screenshot_editor PRIVATE -Wall -Wextra -O2)
    endif()

    # v7 key picker test (needs JUCE GUI + a display: run under
    # xvfb-run like the editor test). Drives the real key button and
    # picker, and asserts picking a key re-keys the ideas from the
    # same seed, locked lanes stay frozen, and Random restores the
    # random-per-generation behaviour.
    add_executable(test_v7
        test_v7.cpp
        ../Source/Engine/IdeaGenerator.cpp
        ../Source/Engine/PatternPlayer.cpp
        ../Source/Engine/BuiltinSynth.cpp
    ../Source/Engine/BuiltinSynth.cpp
        ../Source/Plugin/SproutAudioProcessor.cpp
        ../Source/Plugin/SproutEditor.cpp
        ../Source/Plugin/MidiDrag.cpp
        ../Source/Plugin/MidiExport.cpp
    )
    target_include_directories(test_v7 PRIVATE ../Source/Engine ../Source/Plugin)
    target_link_libraries(test_v7 PRIVATE juce::juce_audio_utils)
    target_compile_definitions(test_v7 PRIVATE JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0)
    if (EXISTS $ENV{HOME}/workspace/.x11-dev/root/usr/include)
        target_include_directories(test_v7 SYSTEM PRIVATE
            $ENV{HOME}/workspace/.x11-dev/root/usr/include)
        target_link_directories(test_v7 PRIVATE
            $ENV{HOME}/workspace/.x11-dev/root/usr/lib/x86_64-linux-gnu)
    endif()
    if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(test_v7 PRIVATE -Wall -Wextra -O2)
    endif()

    # StudioPort variant: MIDI-out primary, built-in sounds, transport.
    add_executable(test_studioport
        test_studioport.cpp
        ../Source/Engine/IdeaGenerator.cpp
        ../Source/Engine/PatternPlayer.cpp
        ../Source/Engine/BuiltinSynth.cpp
        ../Source/Plugin/SproutAudioProcessor.cpp
        ../Source/Plugin/SproutEditor.cpp
        ../Source/Plugin/MidiDrag.cpp
        ../Source/Plugin/MidiExport.cpp
    )
    target_include_directories(test_studioport PRIVATE ../Source/Engine ../Source/Plugin)
    target_link_libraries(test_studioport PRIVATE juce::juce_audio_utils)
    target_compile_definitions(test_studioport PRIVATE
        JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0
        JUCE_PLUGINHOST_AU=0 JUCE_PLUGINHOST_VST3=0 JUCE_PLUGINHOST_VST=0
        JUCE_PLUGINHOST_LV2=0 JUCE_PLUGINHOST_LADSPA=0 JUCE_PLUGINHOST_ARA=0)
    if (EXISTS $ENV{HOME}/workspace/.x11-dev/root/usr/include)
        target_include_directories(test_studioport SYSTEM PRIVATE
            $ENV{HOME}/workspace/.x11-dev/root/usr/include)
        target_link_directories(test_studioport PRIVATE
            $ENV{HOME}/workspace/.x11-dev/root/usr/lib/x86_64-linux-gnu)
    endif()
    if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(test_studioport PRIVATE -Wall -Wextra -O2)
    endif()

endif()

if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(test_generator PRIVATE -Wall -Wextra -O2)
    target_compile_options(test_player PRIVATE -Wall -Wextra -O2)
    target_compile_options(test_v4 PRIVATE -Wall -Wextra -O2)
endif()

enable_testing()
add_test(NAME generator COMMAND test_generator)
add_test(NAME player COMMAND test_player)
add_test(NAME v4 COMMAND test_v4)
if (TARGET test_export)
    add_test(NAME export COMMAND test_export ${CMAKE_CURRENT_BINARY_DIR})
endif()
if (TARGET test_editor)
    # The editor test needs a display: xvfb-run on Linux, direct
    # elsewhere (macOS CI does not run these tests).
    find_program(XVFB_RUN xvfb-run)
    if (XVFB_RUN)
        add_test(NAME editor COMMAND ${XVFB_RUN} -a $<TARGET_FILE:test_editor>)
    else()
        add_test(NAME editor COMMAND test_editor)
    endif()
endif()
if (TARGET test_drag)
    # The drag test needs a display (it constructs the real processor;
    # run under xvfb-run like the editor test).
    find_program(XVFB_RUN xvfb-run)
    if (XVFB_RUN)
        add_test(NAME drag COMMAND ${XVFB_RUN} -a $<TARGET_FILE:test_drag>)
    else()
        add_test(NAME drag COMMAND test_drag)
    endif()
endif()
if (TARGET test_v7)
    # The v7 key picker test needs a display like the editor test.
    find_program(XVFB_RUN xvfb-run)
    if (XVFB_RUN)
        add_test(NAME v7 COMMAND ${XVFB_RUN} -a $<TARGET_FILE:test_v7>)
    else()
        add_test(NAME v7 COMMAND test_v7)
    endif()
endif()

if (TARGET test_studioport)
    find_program(XVFB_RUN xvfb-run)
    if (XVFB_RUN)
        add_test(NAME studioport COMMAND ${XVFB_RUN} -a $<TARGET_FILE:test_studioport>)
    else()
        add_test(NAME studioport COMMAND test_studioport)
    endif()
endif()

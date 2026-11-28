cmake_minimum_required(VERSION 3.22)
project(Pitchline VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/utf-8>)
endif()
set(PITCHLINE_JUCE_DIR "" CACHE PATH "JUCE 8.0.6 source directory")
option(PITCHLINE_DSP_ONLY "Build the DSP tests without JUCE" OFF)

enable_testing()
add_library(PitchlineCore STATIC Source/PitchEngine.cpp Source/Clip.cpp)
target_include_directories(PitchlineCore PUBLIC Source)
target_include_directories(PitchlineCore SYSTEM PRIVATE third_party)
add_executable(PitchlineTests Tests/dsp.cpp)
target_link_libraries(PitchlineTests PRIVATE PitchlineCore)
add_test(NAME PitchlineDSP COMMAND PitchlineTests)

if(PITCHLINE_DSP_ONLY)
    return()
endif()

if(NOT PITCHLINE_JUCE_DIR)
    foreach(candidate "${CMAKE_CURRENT_SOURCE_DIR}/.tools/JUCE-8.0.6"
                      "${CMAKE_CURRENT_SOURCE_DIR}/../SightLine/.tools/JUCE-8.0.6")
        if(EXISTS "${candidate}/CMakeLists.txt")
            set(PITCHLINE_JUCE_DIR "${candidate}")
            break()
        endif()
    endforeach()
endif()
if(NOT EXISTS "${PITCHLINE_JUCE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "Set PITCHLINE_JUCE_DIR to a JUCE 8.0.6 source tree, or select PITCHLINE_DSP_ONLY.")
endif()
if(MINGW)
    set(ENV{SIGHTLINE_MANIFEST_RC} "${CMAKE_CURRENT_SOURCE_DIR}/Source/platform/app.rc")
endif()
add_subdirectory("${PITCHLINE_JUCE_DIR}" "${CMAKE_BINARY_DIR}/juce" EXCLUDE_FROM_ALL)

juce_add_binary_data(PitchlineBrand NAMESPACE PitchlineBrand SOURCES Assets/icon.svg)
juce_add_plugin(Pitchline
    COMPANY_NAME "Cdbx"
    BUNDLE_ID "com.codebuff.pitchline"
    PLUGIN_MANUFACTURER_CODE Cdbx
    PLUGIN_CODE PtLn
    PRODUCT_NAME "pitchline"
    DESCRIPTION "Pitch and timing editor for prerecorded audio"
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/Assets/icon.svg"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    FORMATS VST3 AU Standalone
    VST3_CATEGORIES Fx PitchShift)

target_sources(Pitchline PRIVATE Source/PluginProcessor.cpp Source/PluginEditor.cpp)
target_compile_definitions(Pitchline PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(Pitchline PRIVATE PitchlineCore PitchlineBrand juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

add_executable(PitchlineSmoke Tests/smoke.cpp)
target_include_directories(PitchlineSmoke PRIVATE Source "${PITCHLINE_JUCE_DIR}/modules")
target_compile_definitions(PitchlineSmoke PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 JUCE_STANDALONE_APPLICATION=1)
target_link_libraries(PitchlineSmoke PRIVATE Pitchline PitchlineCore)
add_test(NAME PitchlineSmoke COMMAND PitchlineSmoke)

if(WIN32)
    # JUCE's native dialog helpers expect Windows common controls v6.
    add_library(PitchlineWindows INTERFACE)
    target_link_libraries(PitchlineWindows INTERFACE
        wininet winmm ws2_32 ole32 oleaut32 uuid version shlwapi user32 gdi32 shell32
        comdlg32 imm32 rstrtmgr dwmapi d2d1 d3d11 dxgi dcomp windowscodecs setupapi
        crypt32 secur32 winhttp uxtheme oleacc propsys hid shcore dbghelp comctl32 avrt ksuser)
    target_link_libraries(Pitchline PRIVATE PitchlineWindows)
    target_link_libraries(PitchlineSmoke PRIVATE PitchlineWindows)
    target_sources(Pitchline_Standalone PRIVATE Source/platform/app.rc)
    target_sources(PitchlineSmoke PRIVATE Source/platform/app.rc)
    target_sources(Pitchline_VST3 PRIVATE Source/platform/plugin.rc)
    if(MINGW)
        set_source_files_properties(Source/platform/app.rc Source/platform/plugin.rc
            PROPERTIES COMPILE_OPTIONS "--include-dir=${CMAKE_CURRENT_SOURCE_DIR}/Source/platform")
        # Recent GCC builds inject a default executable manifest. Keep the custom
        # DPI/common-controls manifest as the single RT_MANIFEST resource.
        execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -dumpspecs OUTPUT_VARIABLE mingw_specs)
        string(REGEX MATCH "\\*endfile:[\r\n]+[^\r\n]+" mingw_endfile "${mingw_specs}")
        if(mingw_endfile MATCHES "default-manifest\\.o")
            string(REPLACE "%{!shared:%:if-exists(default-manifest.o%s)}" "" mingw_endfile "${mingw_endfile}")
            set(mingw_manifest_specs "${CMAKE_BINARY_DIR}/pitchline-manifest.specs")
            file(WRITE "${mingw_manifest_specs}" "${mingw_endfile}\n\n")
            foreach(target Pitchline_Standalone PitchlineSmoke)
                target_link_options(${target} PRIVATE "-specs=${mingw_manifest_specs}")
            endforeach()
        endif()
        foreach(target PitchlineTests Pitchline_Standalone Pitchline_VST3 PitchlineSmoke)
            target_link_options(${target} PRIVATE -static -static-libgcc -static-libstdc++)
        endforeach()
    elseif(MSVC)
        foreach(target Pitchline_Standalone Pitchline_VST3 PitchlineSmoke)
            target_include_directories(${target} PRIVATE Source/platform)
            target_link_options(${target} PRIVATE /MANIFEST:NO)
        endforeach()
    endif()
endif()

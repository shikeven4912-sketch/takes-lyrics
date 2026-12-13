cmake_minimum_required(VERSION 3.22)
project(TakesLyrics VERSION 0.1.19 LANGUAGES C CXX OBJCXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(DEFINED JUCE_SOURCE_DIR)
    add_subdirectory("${JUCE_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/JUCE")
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        URL https://codeload.github.com/juce-framework/JUCE/tar.gz/refs/tags/8.0.12
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

# JUCE limits AUv3 to Xcode by default. The command-line release embeds and signs it separately.
if(APPLE AND NOT CMAKE_GENERATOR STREQUAL "Xcode")
    function(_juce_get_platform_plugin_kinds out)
        set(${out} AUv3 PARENT_SCOPE)
    endfunction()
    _juce_add_plugin_wrapper_target(AUv3 "${JUCE_MODULES_DIR}/juce_audio_plugin_client" "${JUCE_MODULES_DIR}")
endif()

set(takes_bundle_id "local.keven.takeslyrics")
set(takes_product "Takes Lyrics")

juce_add_plugin(TakesLyrics
    COMPANY_NAME "Keven Studio"
    BUNDLE_ID "${takes_bundle_id}"
    PLUGIN_MANUFACTURER_CODE KvnS
    PLUGIN_CODE TkRz
    FORMATS AUv3
    PRODUCT_NAME "${takes_product}"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    SUPPRESS_AU_PLIST_RESOURCE_USAGE TRUE
    AU_MAIN_TYPE kAudioUnitType_Effect)

target_sources(TakesLyrics PRIVATE Plugin.cpp LyricsFilePicker.mm third_party/qqmusicdes/des.c)
target_link_libraries(TakesLyrics PRIVATE "-framework AppKit")
set(qrc_license "${CMAKE_CURRENT_SOURCE_DIR}/third_party/qqmusicdes/LICENSE")
set_source_files_properties("${qrc_license}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
set(local_qrc_license "${CMAKE_CURRENT_SOURCE_DIR}/third_party/qrc2lrc/LICENSE")
set_source_files_properties("${local_qrc_license}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources/qrc2lrc)
target_sources(TakesLyrics_AUv3 PRIVATE "${qrc_license}" "${local_qrc_license}")
target_compile_definitions(TakesLyrics PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
option(TAKES_LYRICS_SMPTE_DIAGNOSTICS "Record raw AUv3 SMPTE timestamps" OFF)
if(TAKES_LYRICS_SMPTE_DIAGNOSTICS)
    set(wrapper "${JUCE_MODULES_DIR}/juce_audio_plugin_client/juce_audio_plugin_client_AUv3.mm")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${wrapper}")
    file(READ "${wrapper}" wrapper_source)
    string(FIND "${wrapper_source}" "lastTimeStamp = *timestamp;" hook_offset)
    if(hook_offset LESS 0)
        message(FATAL_ERROR "The JUCE AUv3 timestamp hook was not found.")
    endif()
    string(REPLACE "lastTimeStamp = *timestamp;"
        "lastTimeStamp = *timestamp;\n            takesRecordSmpte (processor, *timestamp);"
        wrapper_source "${wrapper_source}")
    string(REPLACE "#include <future>"
        "#include <future>\n\nvoid takesRecordSmpte (juce::AudioProcessor&, const AudioTimeStamp&) noexcept;"
        wrapper_source "${wrapper_source}")
    set(diagnostic_wrapper "${CMAKE_CURRENT_BINARY_DIR}/TakesLyricsDiagnosticAUv3.mm")
    file(GENERATE OUTPUT "${diagnostic_wrapper}" CONTENT "${wrapper_source}")
    set_source_files_properties("${wrapper}" PROPERTIES HEADER_FILE_ONLY TRUE)
    target_sources(TakesLyrics_AUv3 PRIVATE "${diagnostic_wrapper}")
    target_compile_definitions(TakesLyrics PRIVATE TAKES_LYRICS_SMPTE_DIAGNOSTICS=1)
endif()
if(NOT CMAKE_GENERATOR STREQUAL "Xcode")
    target_link_options(TakesLyrics_AUv3 PRIVATE LINKER:-e,_NSExtensionMain)
    target_link_libraries(TakesLyrics_AUv3 PRIVATE "-framework CoreAudioKit")
    set_target_properties(TakesLyrics_AUv3 PROPERTIES
        MACOSX_BUNDLE_GUI_IDENTIFIER "${takes_bundle_id}.audioUnit")
endif()
add_executable(TakesLyricsApp MACOSX_BUNDLE AppMain.mm)
target_link_libraries(TakesLyricsApp PRIVATE "-framework AppKit")
set_target_properties(TakesLyricsApp PROPERTIES
    OUTPUT_NAME "${takes_product}"
    MACOSX_BUNDLE_GUI_IDENTIFIER "${takes_bundle_id}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}")
add_dependencies(TakesLyricsApp TakesLyrics_AUv3)
add_custom_target(TakesLyricsAppBundle
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_DIR:TakesLyricsApp>/Contents/PlugIns"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "$<TARGET_BUNDLE_DIR:TakesLyrics_AUv3>"
        "$<TARGET_BUNDLE_DIR:TakesLyricsApp>/Contents/PlugIns/$<TARGET_BUNDLE_DIR_NAME:TakesLyrics_AUv3>"
    DEPENDS TakesLyricsApp TakesLyrics_AUv3
    VERBATIM)
target_link_libraries(TakesLyrics PRIVATE juce::juce_audio_processors juce::juce_gui_basics)

cmake_minimum_required(VERSION 3.22)

project(Kamehameha VERSION 0.6.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "macOS minimum")
if(APPLE)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal binary")
endif()

if(MSVC)
    add_compile_options($<$<CONFIG:Release>:/Zi>)
    add_link_options($<$<CONFIG:Release>:/DEBUG> $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>)
endif()

# JUCE : dossier local (KMH_JUCE_DIR) ou téléchargement automatique
if(DEFINED KMH_JUCE_DIR)
    add_subdirectory(${KMH_JUCE_DIR} JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.15
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

# Sources communes au plugin et à l'outil de test
set(KMH_CORE_SOURCES
    source/engine/Preset.cpp
    source/engine/Voice.cpp
    source/engine/Hybrid.cpp
    source/engine/SampleClean.cpp
    source/engine/Engine.cpp
    source/engine/FxChain.cpp
    source/library/Library.cpp
    source/PluginProcessor.cpp)

# Interface web (même code que l'aperçu en ligne)
file(GLOB KMH_UI_FILES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/ui/index.html
    ${CMAKE_CURRENT_SOURCE_DIR}/ui/assets/*.webp
    ${CMAKE_CURRENT_SOURCE_DIR}/ui/assets/*.png
    ${CMAKE_CURRENT_SOURCE_DIR}/common/licensing/rl_license_ui.js)
juce_add_binary_data(KamehamehaData SOURCES ${KMH_UI_FILES})

# Nom sans accent dans l'hôte (leçon Tortue Génial : FL Studio et les noms accentués)
juce_add_plugin(Kamehameha
    COMPANY_NAME "Room Labs Audio"
    COMPANY_WEBSITE "https://7throomacademy.fr"
    COMPANY_COPYRIGHT "Copyright 2026 Room Labs Audio"
    BUNDLE_ID com.roomlabs.kamehameha
    PLUGIN_NAME "Kamehameha"
    PRODUCT_NAME "Kamehameha"
    DESCRIPTION "Kamehameha - generateur de presets par analyse de sample, Room Labs Audio"
    VERSION ${PROJECT_VERSION}
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    PLUGIN_MANUFACTURER_CODE Rmlb
    PLUGIN_CODE Kmhm
    FORMATS VST3 AU Standalone
    VST3_CATEGORIES Instrument Synth
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
    NEEDS_WEB_BROWSER TRUE
    NEEDS_WEBVIEW2 TRUE)

target_sources(Kamehameha PRIVATE ${KMH_CORE_SOURCES} source/PluginEditor.cpp)

# Licence Moonbase partagée Room Labs Audio (réglages : licensing.json)
include(${CMAKE_CURRENT_SOURCE_DIR}/common/licensing/RoomLabsLicensing.cmake)
rl_add_licensing(Kamehameha ${CMAKE_CURRENT_SOURCE_DIR}/licensing.json)
target_include_directories(Kamehameha PRIVATE source)
if(MSVC)
    target_compile_options(Kamehameha PRIVATE /utf-8)
endif()
target_compile_definitions(Kamehameha PUBLIC
    JUCE_USE_CURL=0
    JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0
    KMH_VERSION_STRING="${PROJECT_VERSION}")
target_link_libraries(Kamehameha
    PRIVATE
        KamehamehaData
        juce::juce_audio_utils
        juce::juce_audio_formats
        juce::juce_dsp
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Outil de test hors DAW : rend chaque preset de test et vérifie le son
option(KMH_BUILD_TESTS "Construire l'outil de rendu de test" OFF)
if(KMH_BUILD_TESTS)
    juce_add_console_app(KamehamehaRenderTest PRODUCT_NAME "KamehamehaRenderTest")
    target_sources(KamehamehaRenderTest PRIVATE tests/RenderTest.cpp ${KMH_CORE_SOURCES})
    target_include_directories(KamehamehaRenderTest PRIVATE source)
    rl_add_licensing(KamehamehaRenderTest ${CMAKE_CURRENT_SOURCE_DIR}/licensing.json)
    if(MSVC)
        target_compile_options(KamehamehaRenderTest PRIVATE /utf-8)
        target_link_options(KamehamehaRenderTest PRIVATE /STACK:8388608)   # 8 Mo comme sous Linux/macOS
    endif()
    target_compile_definitions(KamehamehaRenderTest PRIVATE
        JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 KMH_HEADLESS=1
        KMH_VERSION_STRING="${PROJECT_VERSION}" JucePlugin_Name="Kamehameha")
    target_link_libraries(KamehamehaRenderTest PRIVATE
        juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
        juce::juce_recommended_config_flags)
    juce_add_console_app(KamehamehaDemo PRODUCT_NAME "KamehamehaDemo")
    target_sources(KamehamehaDemo PRIVATE tests/DemoRender.cpp ${KMH_CORE_SOURCES})
    target_include_directories(KamehamehaDemo PRIVATE source)
    rl_add_licensing(KamehamehaDemo ${CMAKE_CURRENT_SOURCE_DIR}/licensing.json)
    target_compile_definitions(KamehamehaDemo PRIVATE
        JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 KMH_HEADLESS=1
        KMH_VERSION_STRING="${PROJECT_VERSION}" JucePlugin_Name="Kamehameha")
    target_link_libraries(KamehamehaDemo PRIVATE
        juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
        juce::juce_recommended_config_flags)
    if(MSVC)
        target_compile_options(KamehamehaDemo PRIVATE /utf-8)
    endif()
endif()

# The Little Elephant — JUCE plugin wrapper.
# Everything audible is in ../dsp; this target only hosts it.

include(FetchContent)
FetchContent_Declare(JUCE
  GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
  GIT_TAG        8.0.15
  GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(JUCE)

set(LE_FORMATS VST3 Standalone)
if(APPLE)
  list(APPEND LE_FORMATS AU)
endif()

juce_add_plugin(LittleElephant
  PRODUCT_NAME            "The Little Elephant"
  COMPANY_NAME            "Piloni"
  BUNDLE_ID               "com.piloni.littleelephant"
  PLUGIN_MANUFACTURER_CODE Plni
  PLUGIN_CODE             LElp
  FORMATS                 ${LE_FORMATS}
  ICON_BIG                "${CMAKE_CURRENT_SOURCE_DIR}/Resources/icon-1024.png"   # the standalone app's icon
  IS_SYNTH                TRUE
  NEEDS_MIDI_INPUT        TRUE
  NEEDS_MIDI_OUTPUT       FALSE
  IS_MIDI_EFFECT          FALSE
  EDITOR_WANTS_KEYBOARD_FOCUS FALSE
  NEEDS_WEB_BROWSER       TRUE      # the panel is HTML in a WebView (WKWebView on macOS)
  COPY_PLUGIN_AFTER_BUILD TRUE      # installs into ~/Library/Audio/Plug-Ins on macOS
  VST3_CATEGORIES         Instrument Synth
  AU_MAIN_TYPE            kAudioUnitType_MusicDevice)

# Data that ships inside the plugin: the SEED voices, the factory presets,
# and the panel (ui/index.html) with the host side of its bridge (ui/bridge.js).
juce_add_binary_data(LittleElephantPresets SOURCES
  Presets/seed-voices.json
  Presets/factory.json
  ui/index.html
  ui/bridge.js)
set_target_properties(LittleElephantPresets PROPERTIES POSITION_INDEPENDENT_CODE TRUE)

target_sources(LittleElephant PRIVATE
  Source/PluginProcessor.cpp
  Source/PluginEditor.cpp)

target_include_directories(LittleElephant PRIVATE Source)

target_compile_definitions(LittleElephant PUBLIC
  JUCE_WEB_BROWSER=1
  JUCE_USE_CURL=0
  JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(LittleElephant
  PRIVATE
    le_dsp
    LittleElephantPresets
    juce::juce_audio_utils
    juce::juce_gui_extra
  PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags)

# Headless smoke test of the processor (no host needed).
juce_add_console_app(LittleElephantSmoke PRODUCT_NAME "le_smoke" NEEDS_WEB_BROWSER TRUE)
target_sources(LittleElephantSmoke PRIVATE smoke/smoke.cpp Source/PluginProcessor.cpp Source/PluginEditor.cpp)
target_include_directories(LittleElephantSmoke PRIVATE Source)
target_compile_definitions(LittleElephantSmoke PRIVATE
  JUCE_WEB_BROWSER=1 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=1 JucePlugin_Name="The Little Elephant")
target_link_libraries(LittleElephantSmoke PRIVATE le_dsp LittleElephantPresets juce::juce_audio_utils juce::juce_gui_extra
  juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

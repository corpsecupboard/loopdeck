cmake_minimum_required(VERSION 3.22)
project(Loopdeck VERSION 0.1.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4)
FetchContent_MakeAvailable(JUCE)
juce_add_plugin(Loopdeck
  PRODUCT_NAME "Loopdeck"
  PLUGIN_MANUFACTURER_CODE Lpdk
  PLUGIN_CODE Lpd1
  FORMATS VST3 Standalone
  NEEDS_MIDI_INPUT TRUE)
target_sources(Loopdeck PRIVATE Plugin.cpp)
target_compile_definitions(Loopdeck PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(Loopdeck PRIVATE juce::juce_audio_utils PUBLIC juce::juce_recommended_config_flags)

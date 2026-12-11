juce_add_plugin(DustShot
    COMPANY_NAME "dBerg Beats"
    PLUGIN_MANUFACTURER_CODE Dbrg
    PLUGIN_CODE DQxc
    PRODUCT_NAME "Dust Shot"
    VERSION 1.4.0
    FORMATS ${DBERG_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    VST3_CATEGORIES Fx Distortion Reverb
    AU_MAIN_TYPE kAudioUnitType_Effect
    COPY_PLUGIN_AFTER_BUILD FALSE)

juce_add_binary_data(DustShotData SOURCES
    "${DBERG_PLUGINS}/Dust Shot/assets/dust_bg.png" "${DBERG_PLUGINS}/Dust Shot/assets/dust_knob.png" ${CMAKE_SOURCE_DIR}/common/TitilliumWeb-Regular.ttf)

target_sources(DustShot PRIVATE DustShotDesktop.cpp)
target_include_directories(DustShot PRIVATE ${CMAKE_SOURCE_DIR}/common ${DBERG_SDK_FRAMEWORK} "${DBERG_PLUGINS}/Dust Shot/src")
target_compile_definitions(DustShot PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0 NOMINMAX)
target_link_libraries(DustShot PRIVATE DustShotData juce::juce_audio_utils juce::juce_audio_processors
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags juce::juce_recommended_warning_flags)

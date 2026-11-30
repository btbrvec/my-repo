cmake_minimum_required(VERSION 3.22)
project(TimelineVideo VERSION 0.1.0)

# Placez le dossier JUCE (git clone https://github.com/juce-framework/JUCE) à côté de ce fichier
add_subdirectory(JUCE)

juce_add_plugin(TimelineVideo
    COMPANY_NAME "MonStudio"
    PLUGIN_MANUFACTURER_CODE Mnst
    PLUGIN_CODE Tlvd
    FORMATS VST3
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    COPY_PLUGIN_AFTER_BUILD TRUE
    PRODUCT_NAME "Timeline Video")

target_sources(TimelineVideo PRIVATE Plugin.cpp)

target_compile_definitions(TimelineVideo PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_DIRECTSHOW=1        # lecture vidéo sous Windows (JUCE 7)
    JUCE_MEDIAFOUNDATION=1)  # idem pour les versions récentes de JUCE

target_link_libraries(TimelineVideo PRIVATE
    juce::juce_audio_utils
    juce::juce_video
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

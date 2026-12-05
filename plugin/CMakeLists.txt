# The zeitlogik plugin wrapper: what Logic sees (an AU MIDI effect, type aumi), the controls and the panel.
# The clocks, the logic gates and the note handling live in ../engine.
#
# The identifiers below were chosen once, for the first build, and must never change
# (Logic finds saved projects' plugins by them). Declared as a MIDI effect the same way as Continuo.

juce_add_plugin(Zeitlogik
    COMPANY_NAME                "particledots"
    BUNDLE_ID                   com.particledots.zeitlogik
    PLUGIN_MANUFACTURER_CODE    Pdot
    PLUGIN_CODE                 Zlgk
    FORMATS                     AU VST3
    PRODUCT_NAME                "zeitlogik"
    PLUGIN_NAME                 "zeitlogik"
    DESCRIPTION                 "Clock and logic MIDI effect (inspired by the Instruo gloc and eas; not affiliated)"
    IS_SYNTH                    FALSE
    IS_MIDI_EFFECT              TRUE
    NEEDS_MIDI_INPUT            TRUE
    NEEDS_MIDI_OUTPUT           TRUE
    COPY_PLUGIN_AFTER_BUILD     FALSE
    VST3_CATEGORIES             Fx
    AU_MAIN_TYPE                kAudioUnitType_MIDIProcessor
)

target_sources(Zeitlogik PRIVATE
    Source/Parameters.h
    Source/Parameters.cpp
    Source/PluginProcessor.h
    Source/PluginProcessor.cpp
    Source/PluginEditor.h
    Source/PluginEditor.cpp
    Source/Controls.h
    Source/Controls.cpp
    Source/Style.h
)

target_compile_definitions(Zeitlogik PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(Zeitlogik
    PRIVATE
        zeitlogik_engine
        ZeitlogikFonts
        juce::juce_audio_processors
        juce::juce_gui_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

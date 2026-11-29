#define PLUG_NAME "IPlugInstrument"
#define PLUG_MFR "AcmeInc"
#define PLUG_VERSION_HEX 0x00010000
#define PLUG_VERSION_STR "1.0.0"
#define PLUG_UNIQUE_ID 'PmBl'
#define PLUG_MFR_ID 'Acme'
#define PLUG_URL_STR "https://iplug2.github.io"
#define PLUG_EMAIL_STR "spam@me.com"
#define PLUG_COPYRIGHT_STR "Copyright 2025 Acme Inc"
#define PLUG_CLASS_NAME IPlugInstrument

#define BUNDLE_NAME "IPlugInstrument"
#define BUNDLE_MFR "AcmeInc"
#define BUNDLE_DOMAIN "com"

#define PLUG_CHANNEL_IO "0-2"
#define SHARED_RESOURCES_SUBPATH "IPlugInstrument"

#define PLUG_LATENCY 0
#define PLUG_TYPE 1
#define PLUG_DOES_MIDI_IN 1
#define PLUG_DOES_MIDI_OUT 1
#define PLUG_DOES_MPE 1
#define PLUG_DOES_STATE_CHUNKS 0
#define PLUG_HAS_UI 1
#define PLUG_WIDTH 1024
#define PLUG_HEIGHT 669
#define PLUG_FPS 60
#define PLUG_SHARED_RESOURCES 0
#define PLUG_HOST_RESIZE 0

#define AUV2_ENTRY IPlugInstrument_Entry
#define AUV2_ENTRY_STR "IPlugInstrument_Entry"
#define AUV2_FACTORY IPlugInstrument_Factory
#define AUV2_VIEW_CLASS IPlugInstrument_View
#define AUV2_VIEW_CLASS_STR "IPlugInstrument_View"

#define AAX_TYPE_IDS 'IPI1', 'IPI2'
#define AAX_PLUG_MFR_STR "Acme"
#define AAX_PLUG_NAME_STR "IPlugInstrument\nIPIS"
#define AAX_DOES_AUDIOSUITE 0
#define AAX_PLUG_CATEGORY_STR "Synth"

#define VST3_SUBCATEGORY "Instrument|Synth"
// MPE needs all 16 MIDI channels. A VST3 plug-in gets MIDI CCs, channel pressure and pitch bend as parameters, so it needs those for each
// channel too. VST3_NUM_MIDI_IN_CHANS=16 and VST3_NUM_CC_CHANS=16 are set in CMakeLists.txt, config/IPlugInstrument-mac.xcconfig and
// config/IPlugInstrument-win.props, not here: the VST3 sources of iPlug2 that use them don't include config.h
#define CLAP_MANUAL_URL "https://iplug2.github.io/manuals/example_manual.pdf"
#define CLAP_SUPPORT_URL "https://github.com/iPlug2/iPlug2/wiki"
#define CLAP_DESCRIPTION "iPlug2 instrument example"
#define CLAP_FEATURES "instrument"//, "synth"

#define APP_NUM_CHANNELS 2
#define APP_N_VECTOR_WAIT 0
#define APP_MULT 1
#define APP_COPY_AUV3 0
#define APP_SIGNAL_VECTOR_SIZE 64

#define ROBOTO_FN "Roboto-Regular.ttf"

cmake_minimum_required(VERSION 3.14)
project(IPlugInstrument VERSION 1.0.0)

if(NOT DEFINED IPLUG2_DIR)
  set(IPLUG2_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." CACHE PATH "iPlug2 root directory")
endif()

include(${IPLUG2_DIR}/iPlug2.cmake)
find_package(iPlug2 REQUIRED)

iplug_add_plugin(${PROJECT_NAME}
  SOURCES
    IPlugInstrument.cpp
    IPlugInstrument.h
    IPlugInstrument_DSP.h
    IPlugInstrument_MPEDisplay.h
    resources/resource.h
  RESOURCES
    resources/fonts/Roboto-Regular.ttf
  LINK
    iPlug2::Extras::Synth
  DEFINES
    # MPE needs all 16 MIDI channels, see config.h
    VST3_NUM_MIDI_IN_CHANS=16
    VST3_NUM_CC_CHANS=16
)

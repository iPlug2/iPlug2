cmake_minimum_required(VERSION 3.14)
project(IPlugOSCEditor VERSION 1.0.0)

if(NOT DEFINED IPLUG2_DIR)
  set(IPLUG2_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." CACHE PATH "iPlug2 root directory")
endif()

include(${IPLUG2_DIR}/iPlug2.cmake)
find_package(iPlug2 REQUIRED)

iplug_add_plugin(${PROJECT_NAME}
  SOURCES
    IPlugOSCEditor.cpp
    IPlugOSCEditor.h
    resources/resource.h
  RESOURCES
    resources/fonts/Roboto-Regular.ttf
  LINK
    iPlug2::Extras::OSC
    iPlug2::Extras::IWebViewControl
  # A WCLAP's module stands alone: it has no sockets for OSC, and no UI for the log to go to
  EXCLUDE_FORMATS WCLAP
)

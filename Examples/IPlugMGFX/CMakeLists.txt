cmake_minimum_required(VERSION 3.14)

# The minimum OS versions that MGFX.xcframework was built for
if(NOT CMAKE_SYSTEM_NAME OR CMAKE_SYSTEM_NAME STREQUAL "Darwin")
  set(CMAKE_OSX_DEPLOYMENT_TARGET "15.0" CACHE STRING "Minimum macOS version")
endif()
set(IPLUG2_IOS_DEPLOYMENT_TARGET "16.4" CACHE STRING "Minimum iOS version")

project(IPlugMGFX VERSION 1.0.0)

# MGFX.xcframework only contains slices for Apple platforms
if(NOT APPLE)
  message(STATUS "IPlugMGFX requires MGFX.xcframework, which is only available for Apple platforms. Skipping.")
  return()
endif()

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/MGFX.xcframework")
  message(STATUS "IPlugMGFX requires MGFX.xcframework, which is not part of this repo. See IPlugMGFX/README.md. Skipping.")
  return()
endif()

# Discover IPLUG2_DIR if not already set (for independent builds)
if(NOT DEFINED IPLUG2_DIR)
  set(IPLUG2_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." CACHE PATH "iPlug2 root directory")
endif()

# MGFX's headers require C++20
set(IPLUG2_CXX_STANDARD 20)

# Include iPlug2 CMake configuration
include(${IPLUG2_DIR}/iPlug2.cmake)

find_package(iPlug2 REQUIRED)

# The MGFX_HAS_ definitions must match those that MGFX.xcframework was built with, because they affect class layouts
set(MGFX_DEFS MGFX_HAS_GRAPHITE MGFX_HAS_SVG MGFX_HAS_SKPARAGRAPH MGFX_HAS_JS MGFX_HAS_CAMERA MGFX_HAS_SFX)

if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
  set(MGFX_SLICE macos-arm64)
  list(APPEND MGFX_DEFS MGFX_HAS_IMGUI MGFX_HAS_WEBVIEW)
  set(MGFX_FRAMEWORKS AppKit AudioToolbox AVFoundation Carbon CoreAudio CoreGraphics CoreHaptics CoreMedia
    CoreServices CoreText CoreVideo ForceFeedback GameController IOKit IOSurface Metal QuartzCore
    UniformTypeIdentifiers WebKit)
else()
  if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
    set(MGFX_SLICE ios-arm64-simulator)
  else()
    set(MGFX_SLICE ios-arm64)
  endif()
  set(MGFX_FRAMEWORKS AudioToolbox AVFoundation CoreBluetooth CoreGraphics CoreHaptics CoreMedia CoreMotion
    CoreText CoreVideo GameController IOSurface Metal OpenGLES QuartzCore UIKit)
endif()

set(MGFX_DIR ${CMAKE_CURRENT_SOURCE_DIR}/MGFX.xcframework/${MGFX_SLICE})

add_library(IPlugMGFX_mgfx INTERFACE)
target_include_directories(IPlugMGFX_mgfx INTERFACE ${MGFX_DIR}/Headers)
target_link_libraries(IPlugMGFX_mgfx INTERFACE ${MGFX_DIR}/libmgfx.a)
foreach(_framework ${MGFX_FRAMEWORKS})
  target_link_libraries(IPlugMGFX_mgfx INTERFACE "-framework ${_framework}")
endforeach()

set(MGFX_DELEGATE_DIR ${IPLUG2_DIR}/IPlug/Extras/MGFX)
set_source_files_properties(${MGFX_DELEGATE_DIR}/IPlugMGFXEditorDelegate.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")

# Build all formats except AUv3 (AUv3 is opt-in)
# To include AUv3: FORMATS ALL_AUV3
# To select specific formats: FORMATS APP VST3 AU
iplug_add_plugin(${PROJECT_NAME}
  SOURCES
    IPlugMGFX.cpp
    IPlugMGFX.h
    ${MGFX_DELEGATE_DIR}/IPlugMGFXEditorDelegate.h
    ${MGFX_DELEGATE_DIR}/IPlugMGFXEditorDelegate.mm
    ShowcaseDSP.h
    ShowcaseScene.h
    ShowcaseUI.h
    resources/resource.h
    ${IPLUG2_DIR}/WDL/fft.c
  RESOURCES
    resources/fonts/Roboto-Regular.ttf
  UI NONE
  DEFINES NO_IGRAPHICS MGFX_EDITOR_DELEGATE ${MGFX_DEFS}
  LINK IPlugMGFX_mgfx "-framework Accelerate"
  EXCLUDE_FORMATS WAM WASM_DSP WASM_UI
)

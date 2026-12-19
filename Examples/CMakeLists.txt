cmake_minimum_required(VERSION 3.14)
project(iPlug2Examples)

# Standard IGraphics examples
set(CMAKE_FOLDER "Examples/IGraphics")
add_subdirectory(IPlugEffect)
add_subdirectory(IPlugInstrument)
add_subdirectory(IPlugControls)
add_subdirectory(IPlugConvoEngine)
add_subdirectory(IPlugChunks)
add_subdirectory(IPlugDrumSynth)
add_subdirectory(IPlugMidiEffect)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message(STATUS "Skipping IPlugOSCEditor: IWebViewControl is not implemented on Linux.")
else()
  add_subdirectory(IPlugOSCEditor)
endif()
add_subdirectory(IPlugResponsiveUI)
add_subdirectory(IPlugSideChain)
add_subdirectory(IPlugSurroundEffect)
add_subdirectory(IPlugVisualizer)

# ARA examples
set(CMAKE_FOLDER "Examples/ARA")
add_subdirectory(IPlugARAExample)

# Faust examples (skipped if Faust is not installed)
set(CMAKE_FOLDER "Examples/Faust")
add_subdirectory(IPlugFaustDSP)

# WebView examples
set(CMAKE_FOLDER "Examples/WebView")
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR IPLUG_LINUX_WEBVIEW_EXAMPLES)
  add_subdirectory(IPlugWebUI)
  add_subdirectory(IPlugP5js)
  add_subdirectory(IPlugSvelteUI)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message(STATUS "Skipping WebView examples (enable IPLUG_LINUX_WEBVIEW_EXAMPLES and install WebKitGTK 4.1 to build).")
endif()

# Swift/Cocoa examples (requires Xcode generator)
if(APPLE AND XCODE)
  set(CMAKE_FOLDER "Examples/Native UI")
  add_subdirectory(IPlugSwiftUI)
  add_subdirectory(IPlugCocoaUI)
endif()

# REAPER examples
set(CMAKE_FOLDER "Examples/REAPER")
add_subdirectory(IPlugReaperExtension)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message(STATUS "Skipping IPlugReaperExtensionWebUI: WebView is not implemented on Linux.")
else()
  add_subdirectory(IPlugReaperExtensionWebUI)
endif()
add_subdirectory(IPlugReaperPlugin)

# Opt-in because Visage downloads and compiles additional graphics dependencies.
option(IPLUG2_BUILD_VISAGE "Build the Visage UI example" OFF)
if(IPLUG2_BUILD_VISAGE)
  set(CMAKE_FOLDER "Examples/Visage")
  add_subdirectory(IPlugVisage)
endif()

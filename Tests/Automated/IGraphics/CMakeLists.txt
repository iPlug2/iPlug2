#  ==============================================================================
#
#  This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.
#
#  See LICENSE.txt for  more info.
#
#  ==============================================================================

# IGraphicsTests - unit and integration tests for IGraphics
#
# The platform-independent core of IGraphics (control stack, event dispatch,
# layout, the control library) is compiled against IGraphicsHeadless, a test
# implementation of the drawing/platform layer. No drawing backend, GPU, window
# server or font is needed, so the same tests run on every platform and in CI.

set(IGRAPHICS_DIR ${IPLUG2_DIR}/IGraphics)

file(GLOB IGRAPHICS_TEST_SRC CONFIGURE_DEPENDS
  ${CMAKE_CURRENT_SOURCE_DIR}/Unit/*.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/Integration/*.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/Harness/*.h
)

set(IGRAPHICS_CORE_SRC
  ${IGRAPHICS_DIR}/IControl.cpp
  ${IGRAPHICS_DIR}/IGraphics.cpp
  ${IGRAPHICS_DIR}/IGraphicsEditorDelegate.cpp
  ${IGRAPHICS_DIR}/Controls/IControls.cpp
  ${IGRAPHICS_DIR}/Controls/IPopupMenuControl.cpp
  ${IGRAPHICS_DIR}/Controls/ITextEntryControl.cpp
)

add_executable(IGraphicsTests ${IGRAPHICS_TEST_SRC})
set(IGRAPHICS_TEST_TARGETS IGraphicsTests)

if(IGRAPHICS_BACKEND STREQUAL "BLEND2D" AND NOT EMSCRIPTEN)
  include(${IPLUG2_DIR}/Scripts/cmake/Blend2D.cmake)
  add_executable(IGraphicsBlend2DTests
    Drawing/Blend2DTests.cpp
    ${IGRAPHICS_DIR}/Drawing/IGraphicsBlend2D.cpp
  )
  target_link_libraries(IGraphicsBlend2DTests PRIVATE iPlug2::Blend2D)
  target_include_directories(IGraphicsBlend2DTests PRIVATE ${IGRAPHICS_DIR}/Drawing)
  target_compile_definitions(IGraphicsBlend2DTests PRIVATE
    TEST_RESOURCES="${IPLUG2_DIR}/Tests/IGraphicsTest/resources")
  if(APPLE AND IGRAPHICS_RENDERER STREQUAL "METAL")
    set_source_files_properties(Drawing/Blend2DTests.cpp ${IGRAPHICS_DIR}/Drawing/IGraphicsBlend2D.cpp
      PROPERTIES LANGUAGE OBJCXX)
    set_target_properties(IGraphicsBlend2DTests PROPERTIES OBJCXX_STANDARD 20)
    target_compile_definitions(IGraphicsBlend2DTests PRIVATE IGRAPHICS_METAL)
    target_link_libraries(IGraphicsBlend2DTests PRIVATE "-framework Metal" "-framework QuartzCore")
  else()
    target_compile_definitions(IGraphicsBlend2DTests PRIVATE IGRAPHICS_CPU)
  endif()
  list(APPEND IGRAPHICS_TEST_TARGETS IGraphicsBlend2DTests)
endif()

set(IGRAPHICS_TEST_INCLUDES
  ${CMAKE_CURRENT_SOURCE_DIR}/Harness
  ${CMAKE_CURRENT_SOURCE_DIR}/../IPlug/Harness
  ${IGRAPHICS_DIR}
  ${IGRAPHICS_DIR}/Controls
  ${IGRAPHICS_DIR}/Extras
  ${IPLUG2_DIR}/Dependencies/IGraphics/NanoSVG/src
  ${IPLUG2_DIR}/Dependencies/IGraphics/NanoVG/src
  ${IPLUG2_DIR}/Dependencies/IGraphics/STB
  ${IPLUG2_DIR}/Dependencies/IGraphics/yoga
)

# IGRAPHICS_NANOVG only selects the lightest set of backend types (an int bitmap
# handle and nanosvg): none of the NanoVG sources are compiled.
target_compile_definitions(IGraphicsTests PRIVATE IGRAPHICS_NANOVG)

foreach(target IN LISTS IGRAPHICS_TEST_TARGETS)
  target_sources(${target} PRIVATE ${IGRAPHICS_CORE_SRC})
  if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    # Must come before IGraphics/Platforms: see Harness/LinuxShim/IGraphicsLinux.h
    target_include_directories(${target} BEFORE PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Harness/LinuxShim)
  endif()
  target_include_directories(${target} PRIVATE ${IGRAPHICS_TEST_INCLUDES})
  target_compile_definitions(${target} PRIVATE IPLUG_AUTOMATED_TESTS)
  target_link_libraries(${target} PRIVATE iPlug2::IPlug)
  if(APPLE)
    target_link_libraries(${target} PRIVATE "-framework CoreText" "-framework CoreGraphics")
  endif()
  iplug_add_automated_test(${target})
endforeach()

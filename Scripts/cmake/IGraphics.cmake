#  ==============================================================================
#  
#  This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers. 
#
#  See LICENSE.txt for  more info.
#
#  ==============================================================================

# IGraphics configuration for iPlug2

include(${CMAKE_CURRENT_LIST_DIR}/IPlug.cmake)

set(IGRAPHICS_DEPS_DIR ${DEPS_DIR}/IGraphics)

# Optional accessibility support (screen readers etc.) on macOS, iOS, Windows and Linux, using AccessKit
# Requires the prebuilt libraries, see Dependencies/IGraphics/download-accesskit.sh
option(IGRAPHICS_ACCESSKIT "Enable IGraphics accessibility support via AccessKit" OFF)

if(NOT TARGET iPlug2::IGraphics)
  add_library(iPlug2::IGraphics INTERFACE IMPORTED)

  set(IGRAPHICS_DIR ${IPLUG2_DIR}/IGraphics)

  set(IGRAPHICS_SRC
    ${IGRAPHICS_DIR}/IControl.cpp
    ${IGRAPHICS_DIR}/IGraphics.cpp
    ${IGRAPHICS_DIR}/IGraphicsEditorDelegate.cpp
    ${IGRAPHICS_DIR}/Controls/IControls.cpp
    ${IGRAPHICS_DIR}/Controls/IPopupMenuControl.cpp
    ${IGRAPHICS_DIR}/Controls/ITextEntryControl.cpp
  )

  if(WIN32)
    list(APPEND IGRAPHICS_SRC ${IGRAPHICS_DIR}/Platforms/IGraphicsWin.cpp)
  elseif(IOS)
    # iOS-specific platform sources
    list(APPEND IGRAPHICS_SRC
      ${IGRAPHICS_DIR}/Platforms/IGraphicsIOS.mm
      ${IGRAPHICS_DIR}/Platforms/IGraphicsIOS_view.mm
      ${IGRAPHICS_DIR}/Platforms/IGraphicsCoreText.mm
    )
  elseif(APPLE)
    # macOS platform sources
    list(APPEND IGRAPHICS_SRC
      ${IGRAPHICS_DIR}/Platforms/IGraphicsMac.mm
      ${IGRAPHICS_DIR}/Platforms/IGraphicsMac_view.mm
      ${IGRAPHICS_DIR}/Platforms/IGraphicsCoreText.mm
    )
  elseif(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    list(APPEND IGRAPHICS_SRC ${IGRAPHICS_DIR}/Platforms/IGraphicsLinux.cpp)
  endif()

  target_sources(iPlug2::IGraphics INTERFACE ${IGRAPHICS_SRC})

  target_include_directories(iPlug2::IGraphics INTERFACE
    ${IGRAPHICS_DIR}
    ${IGRAPHICS_DIR}/Controls
    ${IGRAPHICS_DIR}/Drawing
    ${IGRAPHICS_DIR}/Platforms
    ${IGRAPHICS_DIR}/Extras
    ${IGRAPHICS_DEPS_DIR}/STB
    ${IGRAPHICS_DEPS_DIR}/NanoSVG/src
  )

  if(IOS)
    # iOS-specific compile options and frameworks
    # Note: ObjC prefix header is set per source file in platform-specific modules
    # OBJC_PREFIX is set per-target in iplug_configure_target
    target_link_libraries(iPlug2::IGraphics INTERFACE
      "-framework UIKit"
      "-framework QuartzCore"
      "-framework CoreText"
      "-framework CoreGraphics"
      "-framework Accelerate"
    )
  elseif(APPLE)
    # macOS-specific compile options and frameworks
    # Note: ObjC prefix header is set per source file in platform-specific modules
    # OBJC_PREFIX is set per-target in iplug_configure_target
    target_link_libraries(iPlug2::IGraphics INTERFACE
      "-framework Cocoa"
      "-framework Carbon"
      "-framework Accelerate"
      "-framework QuartzCore"
    )
  elseif(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    find_package(X11 REQUIRED COMPONENTS X11_xcb xcb)
    find_package(OpenGL REQUIRED)
    target_include_directories(iPlug2::IGraphics INTERFACE
      ${X11_INCLUDE_DIR}
    )
    target_link_libraries(iPlug2::IGraphics INTERFACE
      ${X11_LIBRARIES}
      X11::X11_xcb
      X11::xcb
      OpenGL::GL
      dl
      pthread
    )
  endif()

  if(IGRAPHICS_ACCESSKIT AND (WIN32 OR APPLE OR (UNIX AND NOT EMSCRIPTEN)) AND NOT "${IPLUG2_IOS_PLATFORM}" MATCHES "VISIONOS")
    set(ACCESSKIT_DIR "${DEPS_DIR}/Build/accesskit" CACHE PATH "Location of the prebuilt AccessKit C bindings")

    if(WIN32)
      if(CMAKE_GENERATOR_PLATFORM MATCHES "^(ARM64|arm64)$" OR (NOT CMAKE_GENERATOR_PLATFORM AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$"))
        set(ACCESSKIT_ARCH "arm64")
      elseif(CMAKE_SIZEOF_VOID_P EQUAL 4)
        set(ACCESSKIT_ARCH "x86")
      else()
        set(ACCESSKIT_ARCH "x86_64")
      endif()
      set(ACCESSKIT_LIB_DIR "${ACCESSKIT_DIR}/lib/windows/${ACCESSKIT_ARCH}/msvc/static")
      set(ACCESSKIT_LIB "${ACCESSKIT_LIB_DIR}/accesskit.lib")
    elseif(IOS)
      if(CMAKE_OSX_SYSROOT MATCHES "simulator")
        set(ACCESSKIT_LIB_DIR "${ACCESSKIT_DIR}/lib/ios-simulator/universal/static")
      else()
        set(ACCESSKIT_LIB_DIR "${ACCESSKIT_DIR}/lib/ios/arm64/static")
      endif()
      set(ACCESSKIT_LIB "${ACCESSKIT_LIB_DIR}/libaccesskit.a")
    elseif(APPLE)
      set(ACCESSKIT_LIB_DIR "${ACCESSKIT_DIR}/lib/macos/universal/static")
      set(ACCESSKIT_LIB "${ACCESSKIT_LIB_DIR}/libaccesskit.a")
    else()
      # The AccessKit release only has x86_64 and x86 libraries for Linux. For other architectures,
      # build accesskit-c from source and put libaccesskit.a in lib/linux/<arch>/static
      if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$")
        set(ACCESSKIT_ARCH "arm64")
      elseif(CMAKE_SIZEOF_VOID_P EQUAL 4)
        set(ACCESSKIT_ARCH "x86")
      else()
        set(ACCESSKIT_ARCH "x86_64")
      endif()
      set(ACCESSKIT_LIB_DIR "${ACCESSKIT_DIR}/lib/linux/${ACCESSKIT_ARCH}/static")
      set(ACCESSKIT_LIB "${ACCESSKIT_LIB_DIR}/libaccesskit.a")
    endif()

    if(NOT EXISTS "${ACCESSKIT_LIB}")
      message(FATAL_ERROR "IGRAPHICS_ACCESSKIT is ON but ${ACCESSKIT_LIB} was not found. Run Dependencies/IGraphics/download-accesskit.sh")
    endif()

    target_compile_definitions(iPlug2::IGraphics INTERFACE IGRAPHICS_ACCESSKIT)
    target_include_directories(iPlug2::IGraphics INTERFACE "${ACCESSKIT_DIR}/include")
    target_link_libraries(iPlug2::IGraphics INTERFACE "${ACCESSKIT_LIB}")

    if(WIN32)
      # IGraphicsWin.cpp links accesskit.lib and the system libraries that it needs with #pragma comment(lib, ...)
      target_link_directories(iPlug2::IGraphics INTERFACE "${ACCESSKIT_LIB_DIR}")
    elseif(UNIX AND NOT APPLE)
      target_link_libraries(iPlug2::IGraphics INTERFACE dl pthread m)
      target_link_options(iPlug2::IGraphics INTERFACE
        # Don't export AccessKit's symbols, so that plug-ins with different versions of it can't interfere with each other
        "LINKER:--exclude-libs,libaccesskit.a"
        # AccessKit's AT-SPI thread runs for as long as the process does, so a plug-in must stay loaded once it has opened a UI
        "LINKER:-z,nodelete"
      )
    endif()

    message(STATUS "IGraphics: accessibility enabled (AccessKit)")
  endif()

  target_link_libraries(iPlug2::IGraphics INTERFACE iPlug2::IPlug)
endif()

# NanoVG OpenGL object library (macOS only)
# Compiles IGraphicsNanoVG_src.m which includes nanovg.c
# Shared by GL2 and GL3 targets on macOS
if(NOT TARGET iPlug2_IGraphics_NanoVG_GL_obj)
  if(APPLE AND NOT IOS)
    add_library(iPlug2_IGraphics_NanoVG_GL_obj OBJECT
      ${IGRAPHICS_DIR}/Drawing/IGraphicsNanoVG_src.m
    )

    target_include_directories(iPlug2_IGraphics_NanoVG_GL_obj PRIVATE
      ${IGRAPHICS_DEPS_DIR}/NanoVG/src
      ${IGRAPHICS_DEPS_DIR}/NanoSVG/src
      ${IGRAPHICS_DIR}
      ${IGRAPHICS_DIR}/Controls
      ${IGRAPHICS_DIR}/Platforms
      ${IGRAPHICS_DIR}/Drawing
    )

    # Define IGRAPHICS_NANOVG but NOT IGRAPHICS_METAL so nanovg_mtl.m is not included
    target_compile_definitions(iPlug2_IGraphics_NanoVG_GL_obj PRIVATE
      IGRAPHICS_NANOVG
    )

    # This source file requires ARC
    target_compile_options(iPlug2_IGraphics_NanoVG_GL_obj PRIVATE -fobjc-arc)

    set_target_properties(iPlug2_IGraphics_NanoVG_GL_obj PROPERTIES
      POSITION_INDEPENDENT_CODE ON
    )
  endif()
endif()

# NanoVG drawing backend with OpenGL GL2 (simpler cross-platform option)
if(NOT TARGET iPlug2::IGraphics::NanoVG)
  add_library(iPlug2::IGraphics::NanoVG INTERFACE IMPORTED)

  # Platform-specific NanoVG source handling:
  # - Windows: IGraphicsWin.cpp unity-builds nanovg.c and glad.c
  # - macOS: Use the object library above
  if(NOT WIN32 AND NOT APPLE)
    set(NANOVG_SRC ${IGRAPHICS_DEPS_DIR}/NanoVG/src/nanovg.c)
    target_sources(iPlug2::IGraphics::NanoVG INTERFACE ${NANOVG_SRC})
  endif()

  target_include_directories(iPlug2::IGraphics::NanoVG INTERFACE
    ${IGRAPHICS_DEPS_DIR}/NanoVG/src
    ${IGRAPHICS_DEPS_DIR}/NanoSVG/src
  )

  if(WIN32)
    # glad_GL2/src is needed because IGraphicsWin.cpp does #include "glad.c"
    # nanovg/src is needed because IGraphicsWin.cpp does #include "nanovg.c"
    target_include_directories(iPlug2::IGraphics::NanoVG INTERFACE
      ${IGRAPHICS_DEPS_DIR}/glad_GL2/include
      ${IGRAPHICS_DEPS_DIR}/glad_GL2/src
    )
  elseif(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    target_include_directories(iPlug2::IGraphics::NanoVG INTERFACE
      ${IGRAPHICS_DEPS_DIR}/glad_GL2/include
      ${IGRAPHICS_DEPS_DIR}/glad_GL2/src
    )
    target_sources(iPlug2::IGraphics::NanoVG INTERFACE
      ${IGRAPHICS_DEPS_DIR}/glad_GL2/src/glad.c
    )
    target_link_libraries(iPlug2::IGraphics::NanoVG INTERFACE OpenGL::GL)
  endif()

  target_compile_definitions(iPlug2::IGraphics::NanoVG INTERFACE
    IGRAPHICS_NANOVG
    IGRAPHICS_GL2
  )

  if(APPLE AND NOT IOS)
    # Force-include OpenGL header so GL types are defined before NanoVG uses them
    target_compile_options(iPlug2::IGraphics::NanoVG INTERFACE
      -include OpenGL/gl.h
    )
    # Link object files from the GL object library
    target_sources(iPlug2::IGraphics::NanoVG INTERFACE
      $<TARGET_OBJECTS:iPlug2_IGraphics_NanoVG_GL_obj>
    )
    target_link_libraries(iPlug2::IGraphics::NanoVG INTERFACE
      "-framework OpenGL"
    )
  endif()

  target_link_libraries(iPlug2::IGraphics::NanoVG INTERFACE iPlug2::IGraphics)
endif()

# NanoVG with GL3 backend
if(NOT TARGET iPlug2::IGraphics::NanoVG::GL3)
  add_library(iPlug2::IGraphics::NanoVG::GL3 INTERFACE IMPORTED)

  # Platform-specific NanoVG source handling (same as GL2)
  if(NOT WIN32 AND NOT APPLE)
    set(NANOVG_GL3_SRC ${IGRAPHICS_DEPS_DIR}/NanoVG/src/nanovg.c)
    target_sources(iPlug2::IGraphics::NanoVG::GL3 INTERFACE ${NANOVG_GL3_SRC})
  endif()

  target_include_directories(iPlug2::IGraphics::NanoVG::GL3 INTERFACE
    ${IGRAPHICS_DEPS_DIR}/NanoVG/src
    ${IGRAPHICS_DEPS_DIR}/NanoSVG/src
  )

  if(WIN32)
    # glad_GL3/src is needed because IGraphicsWin.cpp does #include "glad.c"
    target_include_directories(iPlug2::IGraphics::NanoVG::GL3 INTERFACE
      ${IGRAPHICS_DEPS_DIR}/glad_GL3/include
      ${IGRAPHICS_DEPS_DIR}/glad_GL3/src
    )
  elseif(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    target_include_directories(iPlug2::IGraphics::NanoVG::GL3 INTERFACE
      ${IGRAPHICS_DEPS_DIR}/glad_GL3/include
      ${IGRAPHICS_DEPS_DIR}/glad_GL3/src
    )
    target_sources(iPlug2::IGraphics::NanoVG::GL3 INTERFACE
      ${IGRAPHICS_DEPS_DIR}/glad_GL3/src/glad.c
    )
    target_link_libraries(iPlug2::IGraphics::NanoVG::GL3 INTERFACE OpenGL::GL)
  endif()

  target_compile_definitions(iPlug2::IGraphics::NanoVG::GL3 INTERFACE
    IGRAPHICS_NANOVG
    IGRAPHICS_GL3
  )

  if(APPLE AND NOT IOS)
    target_compile_options(iPlug2::IGraphics::NanoVG::GL3 INTERFACE
      -include OpenGL/gl3.h
    )
    # Link object files from the GL object library
    target_sources(iPlug2::IGraphics::NanoVG::GL3 INTERFACE
      $<TARGET_OBJECTS:iPlug2_IGraphics_NanoVG_GL_obj>
    )
    target_link_libraries(iPlug2::IGraphics::NanoVG::GL3 INTERFACE
      "-framework OpenGL"
    )
  endif()

  target_link_libraries(iPlug2::IGraphics::NanoVG::GL3 INTERFACE iPlug2::IGraphics)
endif()

# NanoVG with Metal backend (macOS and iOS)
# IGraphicsNanoVG_src.m (which includes nanovg_mtl.m) is compiled in each
# consuming target, not in a shared OBJECT library: nanovg_mtl.m defines
# Objective-C classes (MNVGcontext, MNVGbuffers, MNVGtexture) that
# IPlugOBJCPrefix.pch renames using the target's OBJC_PREFIX and format API.
# A shared object library is built without them, so every plug-in would export
# the same class names, and the Objective-C runtime would pick one of them when
# two such plug-ins are loaded in the same process.
# The file requires ARC; iplug_configure_target() sets -fobjc-arc on it for
# each target.
set(IGRAPHICS_NANOVG_METAL_SRC ${IGRAPHICS_DIR}/Drawing/IGraphicsNanoVG_src.m)

if(NOT TARGET iPlug2::IGraphics::NanoVG::Metal)
  if(APPLE OR IOS)
    add_library(iPlug2::IGraphics::NanoVG::Metal INTERFACE IMPORTED)

    target_include_directories(iPlug2::IGraphics::NanoVG::Metal INTERFACE
      ${IGRAPHICS_DEPS_DIR}/NanoVG/src
      ${IGRAPHICS_DEPS_DIR}/NanoSVG/src
      ${IGRAPHICS_DEPS_DIR}/MetalNanoVG/src
    )

    target_compile_definitions(iPlug2::IGraphics::NanoVG::Metal INTERFACE
      IGRAPHICS_NANOVG
      IGRAPHICS_METAL
    )

    # Compiled in the consuming target (see IGRAPHICS_NANOVG_METAL_SRC above)
    target_sources(iPlug2::IGraphics::NanoVG::Metal INTERFACE
      ${IGRAPHICS_NANOVG_METAL_SRC}
    )

    target_link_libraries(iPlug2::IGraphics::NanoVG::Metal INTERFACE
      "-framework Metal"
      "-framework MetalKit"
      iPlug2::IGraphics
    )
  endif()
endif()

# OpenGL configurations
if(NOT TARGET iPlug2::IGraphics::GL2)
  add_library(iPlug2::IGraphics::GL2 INTERFACE IMPORTED)
  target_include_directories(iPlug2::IGraphics::GL2 INTERFACE 
    ${IGRAPHICS_DEPS_DIR}/glad_GL2/include 
    ${IGRAPHICS_DEPS_DIR}/glad_GL2/src
  )
  target_compile_definitions(iPlug2::IGraphics::GL2 INTERFACE IGRAPHICS_GL2)
endif()

if(NOT TARGET iPlug2::IGraphics::GL3)
  add_library(iPlug2::IGraphics::GL3 INTERFACE IMPORTED)
  target_include_directories(iPlug2::IGraphics::GL3 INTERFACE 
    ${IGRAPHICS_DEPS_DIR}/glad_GL3/include 
    ${IGRAPHICS_DEPS_DIR}/glad_GL3/src
  )
  target_compile_definitions(iPlug2::IGraphics::GL3 INTERFACE IGRAPHICS_GL3)
endif()

# Metal configuration for Apple platforms (macOS and iOS)
if(APPLE OR IOS)
  if(NOT TARGET iPlug2::IGraphics::Metal)
    add_library(iPlug2::IGraphics::Metal INTERFACE IMPORTED)
    target_compile_definitions(iPlug2::IGraphics::Metal INTERFACE IGRAPHICS_METAL)
  endif()
endif()

# Skia drawing backend
if(NOT TARGET iPlug2::IGraphics::Skia)
  add_library(iPlug2::IGraphics::Skia INTERFACE IMPORTED)
  target_link_libraries(iPlug2::IGraphics::Skia INTERFACE iPlug2::IGraphics)
  # The prebuilt Skia libraries are Release builds: keep the headers' ABI (SkRefCnt etc.) in
  # Release mode even when the consuming plug-in is built in Debug mode.
  target_compile_definitions(iPlug2::IGraphics::Skia INTERFACE IGRAPHICS_SKIA SK_RELEASE)
  # Skia's public headers (chrome/m158) use C++20 features such as std::span and <bit>.
  # Keep u8"" literals as const char* (C++17 behaviour), so existing plugin code still builds.
  target_compile_features(iPlug2::IGraphics::Skia INTERFACE cxx_std_20)
  target_compile_options(iPlug2::IGraphics::Skia INTERFACE
    $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/Zc:char8_t->
    $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<NOT:$<CXX_COMPILER_ID:MSVC>>>:-fno-char8_t>
  )

  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND IGRAPHICS_BACKEND STREQUAL "SKIA")
    set(IPLUG_SKIA_LINUX_DIR "${DEPS_DIR}/Build/linux" CACHE PATH
      "Linux Skia installation (src/skia headers and lib archives)")
    set(SKIA_PATH "${IPLUG_SKIA_LINUX_DIR}/src/skia")
  elseif(WIN32)
    set(IPLUG_SKIA_WIN_DIR "${DEPS_DIR}/Build" CACHE PATH "Windows Skia tree containing src/skia and win")
    set(SKIA_PATH "${IPLUG_SKIA_WIN_DIR}/src/skia")
  else()
    set(SKIA_PATH ${DEPS_DIR}/Build/src/skia)
  endif()
  target_include_directories(iPlug2::IGraphics::Skia INTERFACE
    ${SKIA_PATH}
    ${SKIA_PATH}/include
    ${SKIA_PATH}/include/core
    ${SKIA_PATH}/include/effects
    ${SKIA_PATH}/include/config
    ${SKIA_PATH}/include/utils
    ${SKIA_PATH}/include/utils/mac
    ${SKIA_PATH}/include/gpu
    ${SKIA_PATH}/include/private
    ${SKIA_PATH}/modules/svg/include
    ${SKIA_PATH}/modules/skcms
  )

  if(WIN32)
    set(SKIA_ARCH "${CMAKE_VS_PLATFORM_NAME}")
    if(NOT SKIA_ARCH)
      set(SKIA_ARCH "${CMAKE_SYSTEM_PROCESSOR}")
    endif()
    if(SKIA_ARCH MATCHES "^(AMD64|amd64|x86_64)$")
      set(SKIA_ARCH x64)
    endif()
    set(SKIA_LIB_PATH "${IPLUG_SKIA_WIN_DIR}/win/${SKIA_ARCH}/$<IF:$<CONFIG:Debug>,Debug,Release>")
    target_link_directories(iPlug2::IGraphics::Skia INTERFACE "${SKIA_LIB_PATH}")
    target_link_libraries(iPlug2::IGraphics::Skia INTERFACE skia.lib svg.lib)
  elseif(APPLE)
    set(SKIA_LIB_PATH ${DEPS_DIR}/Build/mac/lib)
    target_link_libraries(iPlug2::IGraphics::Skia INTERFACE
      ${SKIA_LIB_PATH}/libskia.a
      ${SKIA_LIB_PATH}/libsvg.a
      ${SKIA_LIB_PATH}/libskshaper.a
      ${SKIA_LIB_PATH}/libskparagraph.a
      ${SKIA_LIB_PATH}/libskunicode_core.a
      ${SKIA_LIB_PATH}/libskunicode_icu.a
    )
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND IGRAPHICS_BACKEND STREQUAL "SKIA")
    if(NOT IGRAPHICS_RENDERER MATCHES "^(CPU|GL3|VULKAN)$")
      message(FATAL_ERROR "Skia on Linux requires IGRAPHICS_RENDERER=GL3, CPU or VULKAN.")
    endif()
    # Use archives built from the same Skia revision as the headers. System
    # packages commonly ship an incompatible Skia API or omit the modules.
    # build-skia-linux.sh builds Release archives (SK_RELEASE is set above).
    set(SKIA_LIB_PATH "${IPLUG_SKIA_LINUX_DIR}/lib")
    set(SKIA_LINUX_LIBS svg skparagraph skshaper skunicode_icu skunicode_core skia)
    if(NOT EXISTS "${SKIA_PATH}/include/core/SkSurface.h")
      message(FATAL_ERROR "Linux Skia headers missing: ${SKIA_PATH}. Build Skia chrome/m158 and set IPLUG_SKIA_LINUX_DIR.")
    endif()
    foreach(lib IN LISTS SKIA_LINUX_LIBS)
      if(NOT EXISTS "${SKIA_LIB_PATH}/lib${lib}.a")
        message(FATAL_ERROR "Linux Skia archive missing: ${SKIA_LIB_PATH}/lib${lib}.a. Build Skia chrome/m158 and set IPLUG_SKIA_LINUX_DIR.")
      endif()
      target_link_libraries(iPlug2::IGraphics::Skia INTERFACE "${SKIA_LIB_PATH}/lib${lib}.a")
    endforeach()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SKIA_FONTCONFIG REQUIRED IMPORTED_TARGET fontconfig)
    pkg_check_modules(SKIA_EXPAT REQUIRED IMPORTED_TARGET expat)
    target_link_libraries(iPlug2::IGraphics::Skia INTERFACE
      PkgConfig::SKIA_FONTCONFIG PkgConfig::SKIA_EXPAT)
  endif()

  # Skia Graphite with Vulkan (Windows and Linux). The Vulkan loader is opened at
  # runtime, so the plug-in still loads without it and falls back to Skia CPU.
  if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_library(iPlug2::IGraphics::Skia::Vulkan INTERFACE IMPORTED)
    target_compile_definitions(iPlug2::IGraphics::Skia::Vulkan INTERFACE IGRAPHICS_VULKAN)
    target_link_libraries(iPlug2::IGraphics::Skia::Vulkan INTERFACE iPlug2::IGraphics::Skia ${CMAKE_DL_LIBS})
  endif()
endif()

# Skia with Metal backend (macOS and iOS)
if(APPLE OR IOS)
  if(NOT TARGET iPlug2::IGraphics::Skia::Metal)
    add_library(iPlug2::IGraphics::Skia::Metal INTERFACE IMPORTED)

    target_compile_definitions(iPlug2::IGraphics::Skia::Metal INTERFACE
      IGRAPHICS_SKIA
      IGRAPHICS_METAL
    )

    target_link_libraries(iPlug2::IGraphics::Skia::Metal INTERFACE
      "-framework Metal"
      "-framework MetalKit"
      iPlug2::IGraphics::Skia
    )
  endif()
endif()

# Skia with GL3 backend
if(NOT TARGET iPlug2::IGraphics::Skia::GL3)
  add_library(iPlug2::IGraphics::Skia::GL3 INTERFACE IMPORTED)

  target_compile_definitions(iPlug2::IGraphics::Skia::GL3 INTERFACE
    IGRAPHICS_SKIA
    IGRAPHICS_GL3
  )

  if(APPLE)
    target_link_libraries(iPlug2::IGraphics::Skia::GL3 INTERFACE
      "-framework OpenGL"
    )
  elseif(WIN32)
    target_include_directories(iPlug2::IGraphics::Skia::GL3 INTERFACE
      ${IGRAPHICS_DEPS_DIR}/glad_GL3/include
      ${IGRAPHICS_DEPS_DIR}/glad_GL3/src)
    target_link_libraries(iPlug2::IGraphics::Skia::GL3 INTERFACE opengl32)
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_include_directories(iPlug2::IGraphics::Skia::GL3 INTERFACE
      ${IGRAPHICS_DEPS_DIR}/glad_GL3/include)
    target_sources(iPlug2::IGraphics::Skia::GL3 INTERFACE
      ${IGRAPHICS_DEPS_DIR}/glad_GL3/src/glad.c)
    target_link_libraries(iPlug2::IGraphics::Skia::GL3 INTERFACE OpenGL::GL)
  endif()

  target_link_libraries(iPlug2::IGraphics::Skia::GL3 INTERFACE
    iPlug2::IGraphics::Skia
  )
endif()

# Skia with CPU backend (software rendering)
if(NOT TARGET iPlug2::IGraphics::Skia::CPU)
  add_library(iPlug2::IGraphics::Skia::CPU INTERFACE IMPORTED)

  target_compile_definitions(iPlug2::IGraphics::Skia::CPU INTERFACE
    IGRAPHICS_SKIA
    IGRAPHICS_CPU
  )

  target_link_libraries(iPlug2::IGraphics::Skia::CPU INTERFACE
    iPlug2::IGraphics::Skia
  )
endif()

# =============================================================================
# IGraphics Extras - Optional modules
# =============================================================================

# FlexBox layout support (requires Yoga)
# Use OBJECT library to avoid duplicate symbols when multiple targets link to FlexBox.
# IGraphicsFlexBox.cpp uses a unity build pattern (#includes Yoga sources), so the
# object library is the only place Yoga gets compiled.
# Yoga 3.x requires C++20 to compile. Its public API (yoga/Yoga.h) is plain C, so
# only this object library needs C++20; consumers can stay on IPLUG2_CXX_STANDARD.
set(YOGA_DIR ${IGRAPHICS_DEPS_DIR}/yoga)
set(YOGA_CXX_STANDARD 20)
if(IPLUG2_CXX_STANDARD GREATER 20)
  set(YOGA_CXX_STANDARD ${IPLUG2_CXX_STANDARD})
endif()

if(NOT TARGET iPlug2_Extras_FlexBox_obj)
  add_library(iPlug2_Extras_FlexBox_obj OBJECT
    ${IGRAPHICS_DIR}/Extras/IGraphicsFlexBox.cpp
  )

  target_include_directories(iPlug2_Extras_FlexBox_obj PUBLIC
    ${YOGA_DIR}
    ${YOGA_DIR}/yoga
    ${IGRAPHICS_DIR}
    ${IGRAPHICS_DIR}/Controls
    ${IGRAPHICS_DIR}/Platforms
    ${IGRAPHICS_DIR}/Drawing
    ${IGRAPHICS_DIR}/Extras
    ${IGRAPHICS_DEPS_DIR}/STB
    ${IGRAPHICS_DEPS_DIR}/NanoSVG/src
    ${IPLUG_DIR}
    ${WDL_DIR}
  )

  set_target_properties(iPlug2_Extras_FlexBox_obj PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    CXX_STANDARD ${YOGA_CXX_STANDARD}
    CXX_STANDARD_REQUIRED ON
  )

  if(WIN32)
    target_compile_definitions(iPlug2_Extras_FlexBox_obj PRIVATE NOMINMAX)
  endif()
  if(MSVC)
    target_compile_options(iPlug2_Extras_FlexBox_obj PRIVATE /MT$<$<CONFIG:Debug>:d>)
  endif()
  if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    # This object library does not link iPlug2::IPlug, so repeat its Linux compile options
    target_compile_options(iPlug2_Extras_FlexBox_obj PRIVATE -fsigned-char -include "${IPLUG_DIR}/IPlugLinuxHeaders.h")
  endif()
endif()

if(NOT TARGET iPlug2::Extras::FlexBox)
  add_library(iPlug2::Extras::FlexBox INTERFACE IMPORTED)

  target_sources(iPlug2::Extras::FlexBox INTERFACE
    $<TARGET_OBJECTS:iPlug2_Extras_FlexBox_obj>
  )

  target_include_directories(iPlug2::Extras::FlexBox INTERFACE
    ${YOGA_DIR}
    ${YOGA_DIR}/yoga
  )

  target_link_libraries(iPlug2::Extras::FlexBox INTERFACE iPlug2::IGraphics)
endif()

# =============================================================================
# IGraphics Backend Selection - Convenience Variables
# =============================================================================
# These can be overridden by setting IGRAPHICS_BACKEND and/or IGRAPHICS_RENDERER
# BEFORE including iPlug2.cmake or calling find_package(iPlug2)

# Backend selection (NANOVG or SKIA)
if(NOT DEFINED IGRAPHICS_BACKEND)
  set(IGRAPHICS_BACKEND "NANOVG" CACHE STRING "IGraphics drawing backend")
  set_property(CACHE IGRAPHICS_BACKEND PROPERTY STRINGS "NANOVG" "SKIA")
endif()

# Renderer selection with platform-aware defaults
# NANOVG supports: GL2, GL3, METAL (Metal is macOS/iOS only)
# SKIA supports: GL3, METAL, CPU, VULKAN (Windows and Linux)
if(NOT DEFINED IGRAPHICS_RENDERER)
  if(WIN32 AND IGRAPHICS_BACKEND STREQUAL "SKIA")
    set(DEFAULT_RENDERER "GL3")
  elseif(WIN32)
    set(DEFAULT_RENDERER "GL2")
  elseif(APPLE OR IOS)
    set(DEFAULT_RENDERER "METAL")
  elseif(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    # GL3 is required on Linux: NANOVG_FBO_VALID is only defined for GL3+,
    # so nvgluCreateFramebuffer always returns NULL when built with GL2.
    set(DEFAULT_RENDERER "GL3")
  else()
    set(DEFAULT_RENDERER "GL2")
  endif()
  set(IGRAPHICS_RENDERER "${DEFAULT_RENDERER}" CACHE STRING "IGraphics renderer")
  set_property(CACHE IGRAPHICS_RENDERER PROPERTY STRINGS "GL2" "GL3" "METAL" "CPU" "VULKAN")
endif()

# Construct IGRAPHICS_LIB target based on selections
if(NOT DEFINED IGRAPHICS_LIB)
  if(IGRAPHICS_RENDERER STREQUAL "VULKAN")
    if(NOT (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux") OR NOT IGRAPHICS_BACKEND STREQUAL "SKIA")
      message(FATAL_ERROR "VULKAN requires the SKIA backend on Windows or Linux")
    endif()
    if(NOT EXISTS "${SKIA_PATH}/src/gpu/vk/vulkanmemoryallocator/VulkanMemoryAllocatorPriv.h")
      message(FATAL_ERROR "VULKAN requires Skia m158 built with Graphite, Vulkan and its VMA headers. See Documentation/SkiaGraphiteWindows.md or Documentation/SkiaGraphiteLinux.md.")
    endif()
    set(IGRAPHICS_LIB iPlug2::IGraphics::Skia::Vulkan)
  elseif(IGRAPHICS_BACKEND STREQUAL "SKIA")
    if(IGRAPHICS_RENDERER STREQUAL "CPU")
      set(IGRAPHICS_LIB iPlug2::IGraphics::Skia::CPU)
    elseif(IGRAPHICS_RENDERER STREQUAL "GL3")
      set(IGRAPHICS_LIB iPlug2::IGraphics::Skia::GL3)
    else()
      set(IGRAPHICS_LIB iPlug2::IGraphics::Skia::Metal)
    endif()
  else()
    # NanoVG
    if(IGRAPHICS_RENDERER STREQUAL "GL3")
      set(IGRAPHICS_LIB iPlug2::IGraphics::NanoVG::GL3)
    elseif(IGRAPHICS_RENDERER STREQUAL "METAL")
      set(IGRAPHICS_LIB iPlug2::IGraphics::NanoVG::Metal)
    else()
      # Default to GL2 for NanoVG
      set(IGRAPHICS_LIB iPlug2::IGraphics::NanoVG)
    endif()
  endif()
  message(STATUS "IGraphics: ${IGRAPHICS_BACKEND}/${IGRAPHICS_RENDERER} -> ${IGRAPHICS_LIB}")
endif()

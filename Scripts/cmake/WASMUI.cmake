#  ==============================================================================
#
#  This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.
#
#  See LICENSE.txt for  more info.
#
#  ==============================================================================

# WASMUI.cmake - Wasm Web UI module configuration for iPlug2
# Creates the UI/IGraphics WASM module for the wasm split architecture
#
# The UI module runs on the main thread with:
# - Asynchronous WASM loading
# - Full IGraphics support with NanoVG/WebGL
# - IndexedDB filesystem for persistent storage

include(${CMAKE_CURRENT_LIST_DIR}/IPlug.cmake)

set(IPLUG2_WASM_UI_OPTIMIZATION "-O3" CACHE STRING "Optimization flag for non-Debug CMake Wasm UI builds")
set_property(CACHE IPLUG2_WASM_UI_OPTIMIZATION PROPERTY STRINGS -O0 -O1 -O2 -O3 -Os -Oz)

if(NOT TARGET iPlug2::WasmUI)
  # Only create target when building with Emscripten
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Emscripten")
    message(STATUS "WasmUI target requires Emscripten toolchain - skipping")
    return()
  endif()

  add_library(iPlug2::WasmUI INTERFACE IMPORTED)

  set(IGRAPHICS_DIR ${IPLUG2_DIR}/IGraphics)
  set(IGRAPHICS_DEPS_DIR ${DEPS_DIR}/IGraphics)
  set(IPLUG_WEB_DIR ${IPLUG_DIR}/WEB)

  # WasmUI sources (IGraphics + IPlugWasmUI)
  # Note: IGraphicsWeb.cpp #includes IGraphicsNanoVG.cpp (unity build style)
  # so we do NOT compile IGraphicsNanoVG.cpp separately
  set(WASM_UI_SRC
    # IPlug Wasm UI API
    ${IPLUG_WEB_DIR}/IPlugWasmUI.cpp
    # IGraphics core
    ${IGRAPHICS_DIR}/IGraphics.cpp
    ${IGRAPHICS_DIR}/IControl.cpp
    ${IGRAPHICS_DIR}/IGraphicsEditorDelegate.cpp
    # IGraphics controls
    ${IGRAPHICS_DIR}/Controls/IControls.cpp
    ${IGRAPHICS_DIR}/Controls/IPopupMenuControl.cpp
    ${IGRAPHICS_DIR}/Controls/ITextEntryControl.cpp
    # IGraphics Web platform (includes IGraphicsNanoVG.cpp)
    ${IGRAPHICS_DIR}/Platforms/IGraphicsWeb.cpp
  )

  if(IPLUG2_WASM_WEBMCP)
    list(APPEND WASM_UI_SRC
      ${IGRAPHICS_DIR}/IGraphicsIntrospect.cpp
      ${IGRAPHICS_DIR}/Platforms/IGraphicsWebMCP.cpp
    )
  endif()

  target_sources(iPlug2::WasmUI INTERFACE ${WASM_UI_SRC})

  target_include_directories(iPlug2::WasmUI INTERFACE
    ${IPLUG_WEB_DIR}
    ${IGRAPHICS_DIR}
    ${IGRAPHICS_DIR}/Controls
    ${IGRAPHICS_DIR}/Platforms
    ${IGRAPHICS_DIR}/Drawing
    ${IGRAPHICS_DIR}/Extras
    ${IGRAPHICS_DEPS_DIR}/NanoVG/src
    ${IGRAPHICS_DEPS_DIR}/NanoSVG/src
    ${IGRAPHICS_DEPS_DIR}/STB
    ${IGRAPHICS_DEPS_DIR}/yoga
    ${IGRAPHICS_DEPS_DIR}/yoga/yoga
  )

  target_compile_definitions(iPlug2::WasmUI INTERFACE
    WASM_UI_API
    IPLUG_EDITOR=1
    IGRAPHICS_NANOVG
    IGRAPHICS_GLES2
    WDL_NO_DEFINE_MINMAX
    NDEBUG=1
  )

  # UI module exported functions
  set(WASM_UI_EXPORTS "'_malloc','_free','_main','_iplug_fsready','_iplug_syncfs','_iplug_popup_menu_selected'")
  if(IPLUG2_WASM_LIVE_EDIT)
    string(APPEND WASM_UI_EXPORTS ",'_iplug_set_live_edit'")
  endif()
  if(IPLUG2_WASM_WEBMCP)
    message(STATUS "WebMCP preview enabled: page scripts can control the plugin and read state. Keep this build local.")
    set(WEBMCP_EXPORTS
      version num_graphics get_graphics last_error
      live_edit_available get_ui_tree get_control set_control_value
      set_control_default set_control_hidden set_control_disabled set_control_text
      set_control_prop set_control_bounds set_background_color mouse
      wheel key flush_draw
    )
    foreach(name IN LISTS WEBMCP_EXPORTS)
      string(APPEND WASM_UI_EXPORTS ",'_iplug_webmcp_${name}'")
    endforeach()
  endif()
  set(WASM_UI_OPT)
  if(IPLUG2_WASM_UI_OPTIMIZATION)
    message(STATUS "iPlug2::WasmUI optimization: ${IPLUG2_WASM_UI_OPTIMIZATION}")
    set(WASM_UI_OPT "$<$<NOT:$<CONFIG:Debug>>:${IPLUG2_WASM_UI_OPTIMIZATION}>")
  endif()

  # Emscripten link flags for WasmUI
  # - BINARYEN_ASYNC_COMPILATION=1: Async compilation (can run on main thread)
  # - FORCE_FILESYSTEM=1: Enable IndexedDB filesystem
  # - USE_WEBGL2=0, FULL_ES3=1: WebGL/GLES configuration for NanoVG
  # Older SDKs expose the heap views automatically and warn on explicit exports.
  set(WASM_UI_HEAP_EXPORTS ",'HEAPU8'")
  if(EMSCRIPTEN_VERSION VERSION_LESS_EQUAL "3.1.44")
    set(WASM_UI_HEAP_EXPORTS "")
  endif()

  target_link_options(iPlug2::WasmUI INTERFACE
    ${WASM_UI_OPT}
    "SHELL:-s ALLOW_MEMORY_GROWTH=1"
    "--bind"
    "SHELL:-s EXPORTED_FUNCTIONS=[${WASM_UI_EXPORTS}]"
    "SHELL:-s EXPORTED_RUNTIME_METHODS=['ccall','UTF8ToString'${WASM_UI_HEAP_EXPORTS}]"
    "SHELL:-s BINARYEN_ASYNC_COMPILATION=1"
    "SHELL:-s FORCE_FILESYSTEM=1"
    "SHELL:-s ENVIRONMENT=web"
    "SHELL:-s DEFAULT_LIBRARY_FUNCS_TO_INCLUDE=['\$Browser']"
    "-lidbfs.js"
    "SHELL:-s ASSERTIONS=0"
    # NanoVG WebGL settings
    "SHELL:-s USE_WEBGL2=0"
    "SHELL:-s FULL_ES3=1"
  )

  target_compile_options(iPlug2::WasmUI INTERFACE
    ${WASM_UI_OPT}
    -Wno-bitwise-op-parentheses
    -Wno-deprecated-declarations
    # Force-include GLES2 header so GL types are defined before NanoVG
    -include GLES2/gl2.h
  )

  if(IPLUG2_WASM_WEBMCP)
    target_compile_definitions(iPlug2::WasmUI INTERFACE IPLUG_WEBMCP=1)
  endif()

  if(IPLUG2_WASM_LIVE_EDIT)
    target_compile_definitions(iPlug2::WasmUI INTERFACE IPLUG_LIVE_EDIT=1)
    if(IPLUG2_WASM_UI_OPTIMIZATION STREQUAL "-O0")
      target_compile_definitions(iPlug2::WasmUI INTERFACE IPLUG_LIVE_EDIT_CLASS_NAME=1)
    else()
      target_compile_definitions(iPlug2::WasmUI INTERFACE "$<$<CONFIG:Debug>:IPLUG_LIVE_EDIT_CLASS_NAME=1>")
    endif()
  endif()

  target_link_libraries(iPlug2::WasmUI INTERFACE iPlug2::IPlug)
endif()

# Configuration function for WasmUI targets
function(iplug_configure_wasm_ui target project_name)
  target_link_libraries(${target} PUBLIC iPlug2::WasmUI)

  set_target_properties(${target} PROPERTIES
    OUTPUT_NAME "${project_name}-ui"
    SUFFIX ".js"
  )
endfunction()

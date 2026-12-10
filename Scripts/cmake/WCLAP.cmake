#  ==============================================================================
#
#  This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.
#
#  See LICENSE.txt for  more info.
#
#  ==============================================================================

# WCLAP.cmake - WCLAP target configuration for iPlug2
#
# A WCLAP is a CLAP plug-in that is compiled to WebAssembly, in a bundle with the web page that is
# its UI. A host fetches the bundle as a .tar.gz:
#
#   <Name>.wclap/
#     module.wasm    the plug-in: a standalone WASM module, with no JavaScript of its own
#     ui/            an IGraphics UI: the Wasm UI module (as the WASM_UI format builds) and its page
#     web/           a WebView UI: the plug-in's own pages
#
# See IPlug/CLAP/IPlugWCLAP.h for how the two halves talk to each other.

include(${CMAKE_CURRENT_LIST_DIR}/IPlug.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/CLAP.cmake)

# Only available with Emscripten toolchain
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Emscripten")
  return()
endif()

if(NOT IPLUG2_CLAP_SUPPORTED)
  message(STATUS "CLAP SDK not found. WCLAP targets will not be available.")
  set(IPLUG2_WCLAP_SUPPORTED FALSE CACHE INTERNAL "WCLAP targets available")
  return()
endif()

set(IPLUG2_WCLAP_SUPPORTED TRUE CACHE INTERNAL "WCLAP targets available")

# Python packages the bundle, and node checks the module
find_package(Python3 REQUIRED COMPONENTS Interpreter)

if(CMAKE_CROSSCOMPILING_EMULATOR)
  set(IPLUG2_WCLAP_NODE ${CMAKE_CROSSCOMPILING_EMULATOR})
else()
  find_program(IPLUG2_WCLAP_NODE node)
endif()

set(WCLAP_TEMPLATE_DIR ${IPLUG2_DIR}/IPlug/WEB/TemplateWCLAP)
set(WCLAP_PACKAGE_SCRIPT ${CMAKE_CURRENT_LIST_DIR}/wclap_package.py)
set(WCLAP_CHECK_SCRIPT ${CMAKE_CURRENT_LIST_DIR}/check_wclap_module.mjs)

if(NOT TARGET iPlug2::WCLAP)
  add_library(iPlug2::WCLAP INTERFACE IMPORTED)

  set(IGRAPHICS_DIR ${IPLUG2_DIR}/IGraphics)
  set(IGRAPHICS_DEPS_DIR ${DEPS_DIR}/IGraphics)

  target_sources(iPlug2::WCLAP INTERFACE
    ${IPLUG_DIR}/CLAP/IPlugCLAP.cpp
    ${IPLUG_DIR}/CLAP/IPlugWCLAP.cpp
  )

  # Include IGraphics paths so plugin sources can find headers even with NO_IGRAPHICS
  target_include_directories(iPlug2::WCLAP INTERFACE
    ${IPLUG_DIR}/CLAP
    ${CLAP_SDK_DIR}/include
    ${CLAP_HELPERS_DIR}/include
    ${CLAP_HELPERS_DIR}/include/clap/helpers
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

  # A WCLAP is a CLAP. An IGraphics UI is in another module, so there is no IPLUG_EDITOR here:
  # iplug_configure_wclap() defines it for the plug-ins that have their editor in this one.
  target_compile_definitions(iPlug2::WCLAP INTERFACE
    CLAP_API
    WCLAP_API
    IPLUG_DSP=1
    NO_IGRAPHICS
    WDL_NO_DEFINE_MINMAX
  )

  target_compile_options(iPlug2::WCLAP INTERFACE
    -Wno-bitwise-op-parentheses
    -Wno-deprecated-declarations
  )

  # A host instantiates module.wasm itself, and gives it nothing but WASI. So the module is linked
  # to stand alone, as a library (no main()), exporting what a host looks for: the CLAP entry
  # point, malloc(), its memory and a function table that the host can add its callbacks to.
  # Nothing that needs Emscripten's JavaScript can be linked: no embind, no EM_ASM, no threads,
  # no files, and a C++ exception aborts.
  target_link_options(iPlug2::WCLAP INTERFACE
    --no-entry
    -sSTANDALONE_WASM=1
    -sPURE_WASI=1
    -sEXPORTED_FUNCTIONS=_clap_entry,_malloc
    -sALLOW_MEMORY_GROWTH=1
    -sALLOW_TABLE_GROWTH=1
    -sSTACK_SIZE=1048576
  )

  target_link_libraries(iPlug2::WCLAP INTERFACE iPlug2::IPlug)

  # A WebView UI is part of the module: WebViewEditorDelegate, with the host's web view for its own.
  # (Not iPlug2::WebView, which for Emscripten is the web view of a page that Emscripten is running in.)
  add_library(iPlug2::WCLAP_WebView INTERFACE IMPORTED)

  set(WCLAP_WEBVIEW_DIR ${IPLUG_DIR}/Extras/WebView)

  target_sources(iPlug2::WCLAP_WebView INTERFACE
    ${WCLAP_WEBVIEW_DIR}/IPlugWebViewEditorDelegate.cpp
    ${WCLAP_WEBVIEW_DIR}/IPlugWebView_wclap.cpp
  )

  target_include_directories(iPlug2::WCLAP_WebView INTERFACE
    ${WCLAP_WEBVIEW_DIR}
    ${DEPS_DIR}/Extras/nlohmann
  )

  target_compile_definitions(iPlug2::WCLAP_WebView INTERFACE
    WEBVIEW_EDITOR_DELEGATE
    IPLUG_EDITOR=1
  )

  target_link_libraries(iPlug2::WCLAP_WebView INTERFACE iPlug2::WCLAP)
endif()

# ============================================================================
# The kind of UI that a plug-in's WCLAP has: IGRAPHICS, WEBVIEW or NONE.
# ============================================================================
function(_iplug_wclap_ui_type ui_type out_var)
  if(NOT ui_type)
    set(ui_type "NONE")
  elseif(ui_type STREQUAL "IGRAPHICS")
    # A plug-in that has no UI (PLUG_HAS_UI 0) may still be one that links IGraphics
    iplug_parse_wasm_config(${PROJECT_DIR})
    if(NOT WASM_HAS_UI)
      set(ui_type "NONE")
    endif()
  endif()
  set(${out_var} ${ui_type} PARENT_SCOPE)
endfunction()

# ============================================================================
# Configuration function for the WCLAP module target.
# ============================================================================
function(iplug_configure_wclap target project_name ui_type)
  _iplug_wclap_ui_type(${ui_type} ui_type)

  if(ui_type STREQUAL "WEBVIEW")
    target_link_libraries(${target} PUBLIC iPlug2::WCLAP_WebView)
  else()
    target_link_libraries(${target} PUBLIC iPlug2::WCLAP)

    if(ui_type STREQUAL "NONE")
      # As a CLAP is built: there is no other module for an editor to be in
      target_compile_definitions(${target} PUBLIC IPLUG_EDITOR=1)
    endif()
  endif()

  set_target_properties(${target} PROPERTIES
    OUTPUT_NAME "module"
    SUFFIX ".wasm"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/wclap/${project_name}"
  )

  if(IPLUG2_WCLAP_NODE)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${IPLUG2_WCLAP_NODE} ${WCLAP_CHECK_SCRIPT} $<TARGET_FILE:${target}>
      COMMENT "Checking that ${project_name}'s module.wasm is one a WCLAP host can load"
      VERBATIM
    )
  endif()
endfunction()

# ============================================================================
# Build the WCLAP bundle, and the .tar.gz of it.
#   MODULE_TARGET - the target that iplug_configure_wclap() configured
#   UI            - IGRAPHICS, WEBVIEW or NONE
#   UI_TARGET     - for an IGraphics UI, the Wasm UI module's target, which
#                   iplug_build_wasm_ui_dist() has been called for
#   WEB_RESOURCES - for a WebView UI, the plug-in's web resources
# ============================================================================
function(iplug_build_wclap_dist project_name)
  cmake_parse_arguments(PARSE_ARGV 1 WCLAP_DIST
    ""
    "MODULE_TARGET;UI;UI_TARGET"
    "WEB_RESOURCES"
  )

  if(NOT WCLAP_DIST_MODULE_TARGET)
    message(FATAL_ERROR "iplug_build_wclap_dist(${project_name}): MODULE_TARGET is required")
  endif()

  _iplug_wclap_ui_type("${WCLAP_DIST_UI}" ui_type)
  string(TOLOWER ${project_name} project_name_lc)

  set(work_dir "${CMAKE_BINARY_DIR}/wclap/${project_name}")
  set(bundle_dir "${CMAKE_BINARY_DIR}/out/${project_name}.wclap")
  set(archive "${CMAKE_BINARY_DIR}/out/${project_name}.wclap.tar.gz")
  set(manifest "${work_dir}/manifest.txt")
  set(protocol_script "${WCLAP_TEMPLATE_DIR}/scripts/IPlugWclapProtocol.js")

  # Each entry is a file of the bundle: its path there, then the file(s) to make it from
  set(entries "module.wasm\t$<TARGET_FILE:${WCLAP_DIST_MODULE_TARGET}>")
  set(depends ${WCLAP_DIST_MODULE_TARGET})
  set(package_args)

  if(ui_type STREQUAL "IGRAPHICS")
    if(NOT WCLAP_DIST_UI_TARGET OR NOT TARGET ${project_name}-wasm-ui-dist)
      message(FATAL_ERROR "iplug_build_wclap_dist(${project_name}): an IGraphics UI needs the Wasm UI module (UI_TARGET)")
    endif()

    # The UI is what the WASM_UI format builds: the IGraphics module, the custom element that
    # hosts it and the plug-in's resources. Its page is not: this one connects the element to
    # the plug-in through the WCLAP host, where that one makes an AudioWorklet for it.
    _iplug_wasm_default_output_dir(${project_name} ui_dist_dir)
    set(ui_scripts_dir "${ui_dist_dir}/scripts")
    set(ui_bundle_script "${ui_scripts_dir}/${project_name}-bundle.js")
    set(controller_script "${WCLAP_TEMPLATE_DIR}/scripts/IPlugWclapController.js")
    set(index_template "${WCLAP_TEMPLATE_DIR}/index.html")
    set(index_output "${work_dir}/ui/index.html")

    iplug_detect_web_resources(${PLUG_RESOURCES_DIR})

    add_custom_command(
      OUTPUT ${index_output}
      COMMAND ${CMAKE_COMMAND}
        -DINPUT_FILE=${index_template}
        -DOUTPUT_FILE=${index_output}
        -DNAME_PLACEHOLDER=${project_name}
        -DNAME_PLACEHOLDER_LC=${project_name_lc}
        -DFOUND_FONTS=${WEB_FOUND_FONTS}
        -DFOUND_SVGS=${WEB_FOUND_SVGS}
        -DFOUND_IMGS=${WEB_FOUND_IMGS}
        -DFOUND_IMGS2X=${WEB_FOUND_IMGS2X}
        -P ${IPLUG2_CMAKE_SCRIPTS_DIR}/configure_wasm_template.cmake
      DEPENDS ${index_template} ${IPLUG2_CMAKE_SCRIPTS_DIR}/configure_wasm_template.cmake
      COMMENT "Configuring the WCLAP UI page for ${project_name}"
      VERBATIM
    )

    list(APPEND entries
      "ui/index.html\t${index_output}"
      "ui/scripts/${project_name}-bundle.js\t${ui_bundle_script}"
      "ui/scripts/${project_name}-ui.js\t$<TARGET_FILE:${WCLAP_DIST_UI_TARGET}>"
      "ui/scripts/${project_name}-ui.wasm\t$<TARGET_FILE_DIR:${WCLAP_DIST_UI_TARGET}>/${project_name}-ui.wasm"
      "ui/scripts/IPlugWclapController.js\t${protocol_script}\t${controller_script}"
    )
    list(APPEND depends
      ${project_name}-wasm-ui-dist
      ${WCLAP_DIST_UI_TARGET}
      ${index_output}
      ${ui_bundle_script}
      ${protocol_script}
      ${controller_script}
    )

    foreach(pair FONTS:fonts SVGS:svgs IMGS:imgs IMGS2X:imgs@2x)
      string(REPLACE ":" ";" pair_list "${pair}")
      list(GET pair_list 0 flag)
      list(GET pair_list 1 base)

      if("${WEB_FOUND_${flag}}" STREQUAL "true")
        # The script of a resource package fetches its data from beside the page, not beside itself
        list(APPEND entries
          "ui/scripts/${base}.js\t${ui_scripts_dir}/${base}.js"
          "ui/${base}.data\t${ui_scripts_dir}/${base}.data"
        )
        list(APPEND depends ${ui_scripts_dir}/${base}.js ${ui_scripts_dir}/${base}.data)
      endif()
    endforeach()
  elseif(ui_type STREQUAL "WEBVIEW")
    # The UI is the plug-in's own pages, with a script added to each for IPlugSendMsg() etc.
    set(bridge_script "${WCLAP_TEMPLATE_DIR}/scripts/IPlugWclapWebViewBridge.js")
    set(bridge_name "web/IPlugWclapBridge.js")

    if(NOT WCLAP_DIST_WEB_RESOURCES)
      message(WARNING "${project_name}: no WEB_RESOURCES were provided for the WebView UI of its WCLAP")
    endif()

    foreach(resource IN LISTS WCLAP_DIST_WEB_RESOURCES)
      get_filename_component(abs_resource "${resource}" ABSOLUTE)
      if(NOT EXISTS "${abs_resource}")
        message(WARNING "${project_name}: WebView resource not found: ${resource}")
        continue()
      endif()

      # As in a plug-in's bundle on other platforms, the tree under resources/web/ is kept
      string(FIND "${abs_resource}" "/resources/web/" web_pos)
      if(web_pos GREATER -1)
        math(EXPR rel_start "${web_pos} + 15") # length of "/resources/web/"
        string(SUBSTRING "${abs_resource}" ${rel_start} -1 rel_path)
      else()
        get_filename_component(rel_path "${abs_resource}" NAME)
      endif()

      list(APPEND entries "web/${rel_path}\t${abs_resource}")
      list(APPEND depends ${abs_resource})
    endforeach()

    list(APPEND entries "${bridge_name}\t${protocol_script}\t${bridge_script}")
    list(APPEND depends ${protocol_script} ${bridge_script})
    list(APPEND package_args --inject-script ${bridge_name})
  endif()

  list(JOIN entries "\n" manifest_content)
  file(GENERATE OUTPUT ${manifest} CONTENT "${manifest_content}\n")

  add_custom_command(
    OUTPUT ${archive}
    COMMAND ${Python3_EXECUTABLE} ${WCLAP_PACKAGE_SCRIPT}
      --manifest ${manifest}
      --bundle ${bundle_dir}
      --archive ${archive}
      ${package_args}
    DEPENDS ${depends} ${manifest} ${WCLAP_PACKAGE_SCRIPT}
    COMMENT "Packaging ${project_name}.wclap"
    VERBATIM
  )

  add_custom_target(${project_name}-wclap-dist ALL
    DEPENDS ${archive}
    COMMENT "Building WCLAP distribution for ${project_name}"
  )

  message(STATUS "${project_name} WCLAP output: ${archive}")
endfunction()

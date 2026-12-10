#  ==============================================================================
#
#  This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.
#
#  See LICENSE.txt for  more info.
#
#  ==============================================================================

# IPlugPlugin.cmake
# Provides iplug_add_plugin() macro to simplify example/project CMakeLists.txt files
# Reduces ~190 lines of boilerplate to ~15 lines

#[=============================================================================[
iplug_add_plugin(<name>
  SOURCES <file1> [file2 ...]
  [RESOURCES <file1> [file2 ...]]        # Goes into Resources/
  [WEB_RESOURCES <file1> [file2 ...]]    # Goes into Resources/web/ (for WebView UI)
  [FORMATS <format1> [format2 ...]]      # Defaults to ALL
  [EXCLUDE_FORMATS <format1> [format2 ...]]
  [LINK <library1> [library2 ...]]       # Extra dependencies
  [DEFINES <def1> [def2 ...]]
  [UI <IGRAPHICS|WEBVIEW|NONE>]          # Defaults to IGRAPHICS
  [WAM_SITE_ORIGIN <origin>]             # Defaults to "/"
  [RC_INCLUDE_DIRS <dir1> [dir2 ...]]    # Windows: extra resource compiler include dirs for main.rc
)

Format names:
  APP        - Standalone application (no embedded AUv3 by default)
  VST2       - VST2 plugin (if SDK available) - DEPRECATED
  VST3       - VST3 plugin
  VST3_ARA   - ARA-enabled VST3 plugin (ARA SDK fetched on demand) - use instead of VST3, not alongside it
  CLAP       - CLAP plugin (if SDK available)
  AAX        - AAX plugin (if SDK available)
  AU         - AUv2 (macOS only)
  AUV3       - AUv3 with framework/appex/embedding (macOS + iOS) - OPT-IN
  WAM        - Web Audio Module (Emscripten only)
  WASM_DSP   - Wasm Web DSP module (AudioWorklet, Emscripten only)
  WASM_UI    - Wasm Web UI module (IGraphics on main thread, Emscripten only)
  WCLAP      - WCLAP bundle: the plugin as a WebAssembly CLAP module, with its UI (Emscripten only)

Format groups:
  ALL            - All formats (APP, VST2, VST3, CLAP, AAX, AU, AUV3, WAM, WASM_DSP, WASM_UI, WCLAP)
  ALL_PLUGINS    - All plugin formats without APP (VST2, VST3, CLAP, AAX, AU, AUV3, WAM, WASM_DSP, WASM_UI)
  ALL_DESKTOP    - All desktop formats including AUv3 (APP, VST2, VST3, CLAP, AAX, AU, AUV3)
  MINIMAL_PLUGINS - Core plugin formats (VST3, CLAP, AU)
  DESKTOP        - Desktop formats without AUv3/VST2 (APP, VST3, CLAP, AAX, AU)
  WEB            - Web formats only (WAM, WASM_DSP, WASM_UI, WCLAP)
  WASM           - Both Wasm modules (WASM_DSP, WASM_UI)
#]=============================================================================]

# ============================================================================
# Expand format groups to individual formats
# ============================================================================
function(_iplug_expand_formats input_formats output_var)
  set(result)
  foreach(fmt ${input_formats})
    if(fmt STREQUAL "ALL")
      list(APPEND result APP VST2 VST3 CLAP AAX AU AUV3 WAM WASM_DSP WASM_UI WCLAP)
    elseif(fmt STREQUAL "ALL_PLUGINS")
      list(APPEND result VST2 VST3 CLAP AAX AU AUV3 WAM WASM_DSP WASM_UI)
    elseif(fmt STREQUAL "ALL_DESKTOP")
      list(APPEND result APP VST2 VST3 CLAP AAX AU AUV3)
    elseif(fmt STREQUAL "MINIMAL_PLUGINS")
      list(APPEND result VST3 CLAP AU)
    elseif(fmt STREQUAL "DESKTOP")
      list(APPEND result APP VST3 CLAP AAX AU)
    elseif(fmt STREQUAL "WEB")
      list(APPEND result WAM WASM_DSP WASM_UI WCLAP)
    elseif(fmt STREQUAL "WASM")
      list(APPEND result WASM_DSP WASM_UI)
    else()
      list(APPEND result ${fmt})
    endif()
  endforeach()
  list(REMOVE_DUPLICATES result)
  set(${output_var} ${result} PARENT_SCOPE)
endfunction()

# ============================================================================
# Add resources to a bundle target (macOS/iOS); copy next to executable on Linux.
# ============================================================================
function(_iplug_add_resources target resources)
  if(NOT resources)
    return()
  endif()
  target_sources(${target} PRIVATE ${resources})
  set_source_files_properties(${resources} PROPERTIES
    MACOSX_PACKAGE_LOCATION Resources
  )
  if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    # Linux copies resources in POST_BUILD steps, which only run after a link.
    # Make the link depend on the resource inputs so that a resource-only edit
    # is copied (and deployed) too.
    foreach(_res IN LISTS resources)
      get_filename_component(_abs_res "${_res}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
      set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${_abs_res}")
    endforeach()

    # On Linux: copy resources so that IPlugPaths.cpp's LocateResource can find them.
    #   Flat APP/CLAP targets -> <target-file>.resources/<type>/<file>
    #   VST3 (SHARED_LIBRARY, bundle) -> <libdir>/../Resources/<type>/<file>
    #                                    (i.e. Contents/Resources/ in the bundle)
    get_target_property(_target_type ${target} TYPE)
    if("${_target_type}" STREQUAL "EXECUTABLE")
      get_target_property(_outdir ${target} RUNTIME_OUTPUT_DIRECTORY)
    elseif("${_target_type}" STREQUAL "SHARED_LIBRARY" OR "${_target_type}" STREQUAL "MODULE_LIBRARY")
      get_target_property(_outdir ${target} LIBRARY_OUTPUT_DIRECTORY)
    else()
      set(_outdir "")
    endif()
    if(_outdir)
      foreach(_res ${resources})
        # Resolve to absolute path (resources may be specified relative to the
        # project source dir, but add_custom_command runs in the build dir).
        get_filename_component(_abs_res "${_res}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        get_filename_component(_filename "${_abs_res}" NAME)
        get_filename_component(_ext "${_abs_res}" LAST_EXT)
        string(TOLOWER "${_ext}" _ext_lower)
        string(REPLACE "." "" _type "${_ext_lower}")
        # VST3 bundles place the .so inside Contents/<arch>-linux/; resources go
        # in the sibling Contents/Resources/ directory (one level up).
        if("${_outdir}" MATCHES "-linux$")
          set(_res_dest "${_outdir}/../Resources/${_type}/${_filename}")
          set(_res_dir  "${_outdir}/../Resources/${_type}")
        else()
          set(_res_dest "$<TARGET_FILE:${target}>.resources/${_type}/${_filename}")
          set(_res_dir  "$<TARGET_FILE:${target}>.resources/${_type}")
        endif()
        add_custom_command(TARGET ${target} POST_BUILD
          COMMAND ${CMAKE_COMMAND} -E make_directory "${_res_dir}"
          COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_abs_res}" "${_res_dest}"
          COMMENT "Copying resource ${_filename} for ${target}"
          VERBATIM
        )
      endforeach()
    endif()
  endif()
endfunction()

# ============================================================================
# _iplug_add_windows_rc (internal)
# On Windows, compile the project's resources/main.rc (if present) into a target.
# The .rc file references files like "Roboto-Regular.ttf" without a path, so the
# RC compiler is told where to find fonts, images etc.
# ============================================================================
function(_iplug_add_windows_rc target)
  set(_rc_file "${CMAKE_CURRENT_SOURCE_DIR}/resources/main.rc")
  if(NOT WIN32 OR NOT EXISTS "${_rc_file}")
    return()
  endif()
  target_sources(${target} PRIVATE "${_rc_file}")
  set_source_files_properties("${_rc_file}" PROPERTIES
    COMPILE_FLAGS "/I\"${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts\" /I\"${CMAKE_CURRENT_SOURCE_DIR}/resources/img\" /I\"${CMAKE_CURRENT_SOURCE_DIR}/resources\""
  )
endfunction()

# ============================================================================
# Create APP, VST3, CLAP, AAX targets (macOS/Windows only)
# ============================================================================
function(_iplug_create_desktop_targets plugin_name formats sources ui_lib resources web_resources base_lib rc_include_dirs)
  # Skip on iOS and Emscripten
  if(IOS OR CMAKE_SYSTEM_NAME STREQUAL "Emscripten")
    return()
  endif()

  # On Windows, resources/main.rc is what embeds resources in a binary: fonts,
  # images and VS_VERSION_INFO. Plugins need it as much as the app does --
  # IGraphicsWin looks fonts up in the module that asks for them, so a
  # .vst3/.clap built without the .rc ships without its fonts.
  # The RESOURCES mechanism (_iplug_add_resources) only covers macOS bundles.
  set(_rc_sources "")
  set(_rc_file "${CMAKE_CURRENT_SOURCE_DIR}/resources/main.rc")
  if(WIN32 AND EXISTS "${_rc_file}")
    set(_rc_sources "${_rc_file}")
    # Tell RC compiler where to find resources (fonts, images, etc.)
    # The .rc file references files like "Roboto-Regular.ttf" without path
    set(_rc_flags "/I\"${CMAKE_CURRENT_SOURCE_DIR}/resources/fonts\" /I\"${CMAKE_CURRENT_SOURCE_DIR}/resources/img\" /I\"${CMAKE_CURRENT_SOURCE_DIR}/resources\"")
    # Extra include dirs, e.g. resource folders shared between several projects
    foreach(_dir IN LISTS rc_include_dirs)
      get_filename_component(_dir "${_dir}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
      string(APPEND _rc_flags " /I\"${_dir}\"")
    endforeach()
    set_source_files_properties("${_rc_file}" PROPERTIES COMPILE_FLAGS "${_rc_flags}")
  endif()

  # APP target (uses add_executable)
  if("APP" IN_LIST formats)
    add_executable(${plugin_name}-app ${sources} ${_rc_sources})
    iplug_add_target(${plugin_name}-app PUBLIC
      LINK iPlug2::APP ${ui_lib} ${base_lib}
    )
    iplug_configure_target(${plugin_name}-app APP ${plugin_name} DEFER_DEPLOYMENT)
    _iplug_add_resources(${plugin_name}-app "${resources}")
    _iplug_add_web_resources(${plugin_name}-app "${web_resources}")
    iplug_deploy_target(${plugin_name}-app APP ${plugin_name})
  endif()

  # VST2 (conditional on SDK availability - deprecated)
  if("VST2" IN_LIST formats AND IPLUG2_VST2_SUPPORTED)
    add_library(${plugin_name}-vst2 MODULE ${sources} ${_rc_sources})
    iplug_add_target(${plugin_name}-vst2 PUBLIC
      LINK iPlug2::VST2 ${ui_lib} ${base_lib}
    )
    iplug_configure_target(${plugin_name}-vst2 VST2 ${plugin_name} DEFER_DEPLOYMENT)
    _iplug_add_resources(${plugin_name}-vst2 "${resources}")
    _iplug_add_web_resources(${plugin_name}-vst2 "${web_resources}")
    iplug_deploy_target(${plugin_name}-vst2 VST2 ${plugin_name})
  endif()

  # VST3 (always available)
  if("VST3" IN_LIST formats AND IPLUG2_VST3_SUPPORTED)
    add_library(${plugin_name}-vst3 MODULE ${sources} ${_rc_sources})
    iplug_add_target(${plugin_name}-vst3 PUBLIC
      LINK iPlug2::VST3 ${ui_lib} ${base_lib}
    )
    iplug_configure_target(${plugin_name}-vst3 VST3 ${plugin_name} DEFER_DEPLOYMENT)
    _iplug_add_resources(${plugin_name}-vst3 "${resources}")
    _iplug_add_web_resources(${plugin_name}-vst3 "${web_resources}")
    iplug_deploy_target(${plugin_name}-vst3 VST3 ${plugin_name})
  endif()

  # ARA-enabled VST3 (fetches the ARA SDK on demand)
  if("VST3_ARA" IN_LIST formats)
    include(${IPLUG2_CMAKE_DIR}/ARA.cmake)
    add_library(${plugin_name}-vst3-ara MODULE ${sources})
    # On Windows, loose resource files cannot be loaded from inside the .vst3 bundle,
    # so compile resources/main.rc (fonts, images) into the module instead
    _iplug_add_windows_rc(${plugin_name}-vst3-ara)
    iplug_add_target(${plugin_name}-vst3-ara PUBLIC
      LINK iPlug2::VST3 iPlug2::ARA ${ui_lib} ${base_lib}
    )
    iplug_configure_target(${plugin_name}-vst3-ara VST3ARA ${plugin_name} DEFER_DEPLOYMENT)
    _iplug_add_resources(${plugin_name}-vst3-ara "${resources}")
    _iplug_add_web_resources(${plugin_name}-vst3-ara "${web_resources}")
    # An ARA target produces a regular .vst3 bundle, so deploy it as VST3
    iplug_deploy_target(${plugin_name}-vst3-ara VST3 ${plugin_name})
  endif()

  # CLAP (conditional on SDK availability)
  if("CLAP" IN_LIST formats AND IPLUG2_CLAP_SUPPORTED)
    add_library(${plugin_name}-clap MODULE ${sources} ${_rc_sources})
    iplug_add_target(${plugin_name}-clap PUBLIC
      LINK iPlug2::CLAP ${ui_lib} ${base_lib}
    )
    iplug_configure_target(${plugin_name}-clap CLAP ${plugin_name} DEFER_DEPLOYMENT)
    _iplug_add_resources(${plugin_name}-clap "${resources}")
    _iplug_add_web_resources(${plugin_name}-clap "${web_resources}")
    iplug_deploy_target(${plugin_name}-clap CLAP ${plugin_name})
  endif()

  # AAX (conditional on SDK availability)
  if("AAX" IN_LIST formats AND IPLUG2_AAX_SUPPORTED)
    add_library(${plugin_name}-aax MODULE ${sources} ${_rc_sources})
    iplug_add_target(${plugin_name}-aax PUBLIC
      LINK iPlug2::AAX ${ui_lib} ${base_lib}
    )
    iplug_configure_target(${plugin_name}-aax AAX ${plugin_name} DEFER_DEPLOYMENT)
    _iplug_add_resources(${plugin_name}-aax "${resources}")
    _iplug_add_web_resources(${plugin_name}-aax "${web_resources}")
    iplug_deploy_target(${plugin_name}-aax AAX ${plugin_name})
  endif()
endfunction()

# ============================================================================
# Create AUv2 target (macOS only)
# ============================================================================
function(_iplug_create_au_targets plugin_name formats sources ui_lib resources web_resources base_lib)
  # AUv2 is macOS desktop only
  if(NOT APPLE OR IOS)
    return()
  endif()

  if("AU" IN_LIST formats)
    add_library(${plugin_name}-au MODULE ${sources})
    iplug_add_target(${plugin_name}-au PUBLIC
      LINK iPlug2::AUv2 ${ui_lib} ${base_lib}
    )
    iplug_configure_target(${plugin_name}-au AUv2 ${plugin_name} DEFER_DEPLOYMENT)
    _iplug_add_resources(${plugin_name}-au "${resources}")
    _iplug_add_web_resources(${plugin_name}-au "${web_resources}")
    iplug_deploy_target(${plugin_name}-au AUv2 ${plugin_name})
  endif()
endfunction()

# ============================================================================
# Create AUv3 targets (macOS only) - Framework + Appex + embedding in APP
# This is OPT-IN - only created if AUV3 is explicitly in formats
# ============================================================================
function(_iplug_create_auv3_targets plugin_name formats sources ui_lib resources web_resources base_lib)
  # AUv3 on macOS requires explicit opt-in
  if(NOT APPLE OR IOS)
    return()
  endif()

  if(NOT "AUV3" IN_LIST formats)
    return()
  endif()

  # Framework containing AUv3 plugin code
  add_library(${plugin_name}AU-framework SHARED ${sources})
  iplug_add_target(${plugin_name}AU-framework PUBLIC
    LINK iPlug2::AUv3 ${ui_lib} ${base_lib}
  )
  iplug_configure_target(${plugin_name}AU-framework AUv3Framework ${plugin_name})
  # Add resources to framework for macOS sandbox compatibility
  # (AUv3 appex cannot access container app's resources in sandbox)
  _iplug_add_resources(${plugin_name}AU-framework "${resources}")
  _iplug_add_web_resources(${plugin_name}AU-framework "${web_resources}")

  # App Extension (appex) - executable using NSExtensionMain entry point
  iplug_get_auv3appex_source(${plugin_name} APPEX_SOURCE)
  add_executable(${plugin_name}AUv3-appex ${APPEX_SOURCE})
  iplug_configure_target(${plugin_name}AUv3-appex AUv3Appex ${plugin_name})

  # Embed AUv3 appex in the APP target if it exists
  if("APP" IN_LIST formats AND TARGET ${plugin_name}-app)
    iplug_embed_auv3_in_app(${plugin_name}-app ${plugin_name})
  endif()
endfunction()

# ============================================================================
# Create iOS targets - AUv3 Framework + Appex + Standalone App
# iOS always builds AUv3 (it's the only plugin format for iOS)
# ============================================================================
function(_iplug_create_ios_targets plugin_name formats sources ui_lib resources web_resources base_lib)
  if(NOT IOS)
    return()
  endif()

  # iOS AUv3 Framework containing plugin code
  # Note: Resources are NOT added to the framework - the appex loads them
  # from the parent app's Resources folder (see IPlugPaths.mm)
  add_library(${plugin_name}AU-ios-framework SHARED ${sources})
  iplug_add_target(${plugin_name}AU-ios-framework PUBLIC
    LINK iPlug2::AUv3iOS ${ui_lib} ${base_lib}
  )
  iplug_configure_target(${plugin_name}AU-ios-framework AUv3iOSFramework ${plugin_name})

  # iOS AUv3 App Extension (appex)
  iplug_get_auv3ios_appex_source(${plugin_name} IOS_APPEX_SOURCE)
  add_executable(${plugin_name}AUv3-ios-appex ${IOS_APPEX_SOURCE})
  iplug_configure_target(${plugin_name}AUv3-ios-appex AUv3iOSAppex ${plugin_name})

  # iOS Standalone App that hosts the AUv3 for testing
  add_executable(${plugin_name}-ios-app ${sources})
  iplug_add_target(${plugin_name}-ios-app PUBLIC
    LINK iPlug2::AUv3iOS ${ui_lib} ${base_lib}
  )
  iplug_configure_target(${plugin_name}-ios-app IOSApp ${plugin_name})
  _iplug_add_resources(${plugin_name}-ios-app "${resources}")
  _iplug_add_web_resources(${plugin_name}-ios-app "${web_resources}")

  # Embed AUv3 appex and framework in the iOS app
  iplug_embed_auv3ios_in_app(${plugin_name}-ios-app ${plugin_name})
endfunction()

# ============================================================================
# Create WAM/Web targets (Emscripten only)
# ============================================================================
function(_iplug_create_wam_targets plugin_name formats sources site_origin base_lib)
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Emscripten")
    return()
  endif()

  if(NOT "WAM" IN_LIST formats)
    return()
  endif()

  # Default site origin
  if(NOT site_origin)
    set(site_origin "/")
  endif()

  # WAM Processor target (DSP/audio worklet)
  add_executable(${plugin_name}-wam ${sources})
  iplug_add_target(${plugin_name}-wam PUBLIC
    LINK iPlug2::WAM ${base_lib}
  )
  iplug_configure_target(${plugin_name}-wam WAM ${plugin_name})

  # Web Controller target (UI/graphics)
  add_executable(${plugin_name}-web ${sources})
  iplug_add_target(${plugin_name}-web PUBLIC
    LINK iPlug2::Web ${base_lib}
  )
  iplug_configure_target(${plugin_name}-web WEB ${plugin_name})

  # Combined WAM distribution target
  iplug_build_wam_dist(${plugin_name}
    WAM_TARGET ${plugin_name}-wam
    WEB_TARGET ${plugin_name}-web
    SITE_ORIGIN "${site_origin}"
  )
endfunction()

# ============================================================================
# Create Wasm Web targets (Emscripten only).
# ============================================================================
function(_iplug_create_wasm_targets plugin_name formats sources base_lib ui_type web_resources)
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Emscripten")
    return()
  endif()

  set(_want_wasm_dsp FALSE)
  set(_want_wasm_ui FALSE)
  if("WASM_DSP" IN_LIST formats)
    set(_want_wasm_dsp TRUE)
  endif()
  if("WASM_UI" IN_LIST formats)
    set(_want_wasm_ui TRUE)
  endif()

  if(NOT _want_wasm_dsp AND NOT _want_wasm_ui)
    return()
  endif()

  if(_want_wasm_dsp)
    add_executable(${plugin_name}-wasm-dsp ${sources})
    iplug_add_target(${plugin_name}-wasm-dsp PUBLIC
      LINK iPlug2::WasmDSP ${base_lib}
    )
    iplug_configure_wasm_dsp(${plugin_name}-wasm-dsp ${plugin_name})
    iplug_build_wasm_dsp_dist(${plugin_name}
      DSP_TARGET ${plugin_name}-wasm-dsp
    )
  endif()

  if(_want_wasm_ui)
    if(ui_type STREQUAL "WEBVIEW")
      add_executable(${plugin_name}-wasm-ui ${sources})
      iplug_add_target(${plugin_name}-wasm-ui PUBLIC
        LINK iPlug2::WasmUI iPlug2::WebView ${base_lib}
      )
      iplug_configure_wasm_ui(${plugin_name}-wasm-ui ${plugin_name})
      iplug_build_wasm_webview_ui_dist(${plugin_name}
        UI_TARGET ${plugin_name}-wasm-ui
        WEB_RESOURCES ${web_resources}
      )
    else()
      add_executable(${plugin_name}-wasm-ui ${sources})
      iplug_add_target(${plugin_name}-wasm-ui PUBLIC
        LINK iPlug2::WasmUI ${base_lib}
      )
      iplug_configure_wasm_ui(${plugin_name}-wasm-ui ${plugin_name})
      iplug_build_wasm_ui_dist(${plugin_name}
        UI_TARGET ${plugin_name}-wasm-ui
      )
    endif()
  endif()

  if(_want_wasm_dsp AND _want_wasm_ui)
    iplug_build_wasm_dist(${plugin_name}
      DSP_TARGET ${plugin_name}-wasm-dsp
      UI_TARGET ${plugin_name}-wasm-ui
    )
  endif()
endfunction()

# ============================================================================
# Create the WCLAP targets (Emscripten only): the module, and the bundle with its UI.
# Call after _iplug_create_wasm_targets(), which may have made the Wasm UI module already.
# ============================================================================
function(_iplug_create_wclap_targets plugin_name formats sources base_lib ui_type web_resources)
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Emscripten")
    return()
  endif()

  if(NOT "WCLAP" IN_LIST formats)
    return()
  endif()

  if(NOT IPLUG2_WCLAP_SUPPORTED)
    message(STATUS "Skipping WCLAP targets for '${plugin_name}' - CLAP SDK not available")
    return()
  endif()

  add_executable(${plugin_name}-wclap ${sources})
  iplug_add_target(${plugin_name}-wclap PUBLIC
    LINK ${base_lib}
  )
  iplug_configure_wclap(${plugin_name}-wclap ${plugin_name} ${ui_type})

  # An IGraphics UI can't be part of the WCLAP's module, which has nothing to draw with: it is
  # the Wasm UI module, in the page that the WCLAP host shows.
  _iplug_wclap_ui_type(${ui_type} _wclap_ui_type)
  set(_wclap_ui_args)
  if(_wclap_ui_type STREQUAL "IGRAPHICS")
    if(NOT TARGET ${plugin_name}-wasm-ui)
      add_executable(${plugin_name}-wasm-ui ${sources})
      iplug_add_target(${plugin_name}-wasm-ui PUBLIC
        LINK iPlug2::WasmUI ${base_lib}
      )
      iplug_configure_wasm_ui(${plugin_name}-wasm-ui ${plugin_name})
      iplug_build_wasm_ui_dist(${plugin_name}
        UI_TARGET ${plugin_name}-wasm-ui
      )
    endif()
    set(_wclap_ui_args UI_TARGET ${plugin_name}-wasm-ui)
  endif()

  iplug_build_wclap_dist(${plugin_name}
    MODULE_TARGET ${plugin_name}-wclap
    UI ${ui_type}
    ${_wclap_ui_args}
    WEB_RESOURCES ${web_resources}
  )
endfunction()

# ============================================================================
# Add web resources to a bundle target (preserves subdirectory structure under Resources/web/)
# ============================================================================
function(_iplug_add_web_resources target resources)
  if(NOT resources)
    return()
  endif()
  target_sources(${target} PRIVATE ${resources})
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    if(target MATCHES "-clap$")
      set_property(TARGET ${target} PROPERTY IPLUG_LINUX_WEB_RESOURCES TRUE)
    endif()
    foreach(resource IN LISTS resources)
      get_filename_component(_abs_path "${resource}" ABSOLUTE)
      string(FIND "${_abs_path}" "/resources/web/" _web_pos)
      if(_web_pos GREATER -1)
        math(EXPR _start "${_web_pos} + 15")
        string(SUBSTRING "${_abs_path}" ${_start} -1 _rel_path)
      else()
        get_filename_component(_rel_path "${resource}" NAME)
      endif()
      get_filename_component(_linux_web_subdir "${_rel_path}" DIRECTORY)
      if(target MATCHES "-vst3$")
        set(_linux_web_dir "$<TARGET_FILE_DIR:${target}>/../../Resources/web")
      elseif(target MATCHES "-clap$")
        set(_linux_web_dir "$<TARGET_FILE:${target}>.resources/web")
      else()
        set(_linux_web_dir "$<TARGET_FILE_DIR:${target}>/Resources/web")
      endif()
      add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${_linux_web_dir}/${_linux_web_subdir}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_abs_path}"
          "${_linux_web_dir}/${_rel_path}"
        VERBATIM)
    endforeach()
  endif()
  foreach(resource ${resources})
    # Get the path relative to resources/web/ to preserve subdirectories
    get_filename_component(_abs_path "${resource}" ABSOLUTE)
    string(FIND "${_abs_path}" "/resources/web/" _web_pos)
    if(_web_pos GREATER -1)
      math(EXPR _start "${_web_pos} + 15")  # length of "/resources/web/"
      string(SUBSTRING "${_abs_path}" ${_start} -1 _rel_path)
      get_filename_component(_subdir "${_rel_path}" DIRECTORY)
      if(_subdir)
        set(_location "Resources/web/${_subdir}")
      else()
        set(_location "Resources/web")
      endif()
    else()
      set(_location "Resources/web")
    endif()
    set_source_files_properties(${resource} PROPERTIES
      MACOSX_PACKAGE_LOCATION "${_location}"
    )
  endforeach()
endfunction()

# ============================================================================
# Main macro: iplug_add_plugin
# ============================================================================
macro(iplug_add_plugin plugin_name)
  cmake_parse_arguments(PLUGIN
    ""
    "UI;WAM_SITE_ORIGIN"
    "SOURCES;RESOURCES;WEB_RESOURCES;FORMATS;EXCLUDE_FORMATS;LINK;DEFINES;RC_INCLUDE_DIRS"
    ${ARGN}
  )

  # ---------------------------------------------------------------------------
  # Input validation
  # ---------------------------------------------------------------------------

  # Check for unparsed/unknown arguments
  if(PLUGIN_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "iplug_add_plugin(${plugin_name}): Unknown arguments: ${PLUGIN_UNPARSED_ARGUMENTS}\n"
      "Valid options: SOURCES, RESOURCES, WEB_RESOURCES, FORMATS, EXCLUDE_FORMATS, LINK, DEFINES, RC_INCLUDE_DIRS, UI, WAM_SITE_ORIGIN")
  endif()

  # Validate plugin name
  if("${plugin_name}" STREQUAL "")
    message(FATAL_ERROR "iplug_add_plugin: Plugin name is required")
  endif()
  if("${plugin_name}" MATCHES "^[0-9]" OR "${plugin_name}" MATCHES "[^a-zA-Z0-9_-]")
    message(FATAL_ERROR "iplug_add_plugin: Invalid plugin name '${plugin_name}'\n"
      "Plugin name must start with a letter and contain only alphanumeric characters, underscores, and hyphens")
  endif()

  # Validate SOURCES (required)
  if(NOT PLUGIN_SOURCES)
    message(FATAL_ERROR "iplug_add_plugin(${plugin_name}): SOURCES is required")
  endif()

  # Validate UI type
  set(_iplug_valid_ui_types IGRAPHICS WEBVIEW NONE)
  if(PLUGIN_UI AND NOT PLUGIN_UI IN_LIST _iplug_valid_ui_types)
    message(FATAL_ERROR "iplug_add_plugin(${plugin_name}): Invalid UI type '${PLUGIN_UI}'\n"
      "Valid UI types: ${_iplug_valid_ui_types}")
  endif()

  # Validate FORMATS
  set(_iplug_valid_formats APP VST2 VST3 VST3_ARA CLAP AAX AU AUV3 WAM WASM_DSP WASM_UI WCLAP)
  set(_iplug_valid_format_groups ALL ALL_PLUGINS ALL_DESKTOP MINIMAL_PLUGINS DESKTOP WEB WASM)
  if(PLUGIN_FORMATS)
    foreach(_fmt ${PLUGIN_FORMATS})
      if(NOT _fmt IN_LIST _iplug_valid_formats AND NOT _fmt IN_LIST _iplug_valid_format_groups)
        message(FATAL_ERROR "iplug_add_plugin(${plugin_name}): Invalid format '${_fmt}'\n"
          "Valid formats: ${_iplug_valid_formats}\n"
          "Valid format groups: ${_iplug_valid_format_groups}")
      endif()
    endforeach()
  endif()

  # Validate EXCLUDE_FORMATS
  if(PLUGIN_EXCLUDE_FORMATS)
    foreach(_fmt ${PLUGIN_EXCLUDE_FORMATS})
      if(NOT _fmt IN_LIST _iplug_valid_formats)
        message(FATAL_ERROR "iplug_add_plugin(${plugin_name}): Invalid exclude format '${_fmt}'\n"
          "Valid formats for exclusion: ${_iplug_valid_formats}")
      endif()
    endforeach()
  endif()

  # Set defaults
  if(NOT PLUGIN_UI)
    set(PLUGIN_UI "IGRAPHICS")
  endif()
  if(NOT PLUGIN_FORMATS)
    set(PLUGIN_FORMATS "ALL")
  endif()

  # Expand format groups and apply exclusions
  _iplug_expand_formats("${PLUGIN_FORMATS}" _iplug_formats)
  if(PLUGIN_EXCLUDE_FORMATS)
    list(REMOVE_ITEM _iplug_formats ${PLUGIN_EXCLUDE_FORMATS})
  endif()

  # VST3 and VST3_ARA both produce ${plugin_name}.vst3 and would overwrite each other
  if("VST3" IN_LIST _iplug_formats AND "VST3_ARA" IN_LIST _iplug_formats)
    message(FATAL_ERROR "iplug_add_plugin(${plugin_name}): VST3 and VST3_ARA cannot be combined - "
      "both produce ${plugin_name}.vst3. Use VST3_ARA on its own (it is also a regular VST3 plug-in), "
      "or add VST3 to EXCLUDE_FORMATS when using a format group.")
  endif()

  # Determine UI library and include necessary modules
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND "iPlug2::Extras::IWebViewControl" IN_LIST PLUGIN_LINK)
    message(FATAL_ERROR "iplug_add_plugin(${plugin_name}): IWebViewControl is not implemented on Linux. Remove the WebView control and its LINK dependency.")
  endif()

  if(PLUGIN_UI STREQUAL "IGRAPHICS")
    set(_iplug_ui_lib ${IGRAPHICS_LIB})
  elseif(PLUGIN_UI STREQUAL "WEBVIEW")
    include(${IPLUG2_CMAKE_DIR}/WebView.cmake)
    set(_iplug_ui_lib iPlug2::WebView)
  else()
    set(_iplug_ui_lib "")
  endif()

  # Standard project setup
  set(PROJECT_DIR ${CMAKE_CURRENT_SOURCE_DIR})
  set(PLUG_RESOURCES_DIR ${PROJECT_DIR}/resources)

  # Create base interface library for shared configuration
  add_library(_${plugin_name}-base INTERFACE)
  iplug_add_target(_${plugin_name}-base INTERFACE
    INCLUDE ${PROJECT_DIR} ${PROJECT_DIR}/resources
    LINK iPlug2::IPlug ${PLUGIN_LINK}
    DEFINE ${PLUGIN_DEFINES}
  )

  # Create format targets
  _iplug_create_desktop_targets(${plugin_name} "${_iplug_formats}" "${PLUGIN_SOURCES}" "${_iplug_ui_lib}" "${PLUGIN_RESOURCES}" "${PLUGIN_WEB_RESOURCES}" "_${plugin_name}-base" "${PLUGIN_RC_INCLUDE_DIRS}")
  _iplug_create_au_targets(${plugin_name} "${_iplug_formats}" "${PLUGIN_SOURCES}" "${_iplug_ui_lib}" "${PLUGIN_RESOURCES}" "${PLUGIN_WEB_RESOURCES}" "_${plugin_name}-base")
  _iplug_create_auv3_targets(${plugin_name} "${_iplug_formats}" "${PLUGIN_SOURCES}" "${_iplug_ui_lib}" "${PLUGIN_RESOURCES}" "${PLUGIN_WEB_RESOURCES}" "_${plugin_name}-base")
  _iplug_create_ios_targets(${plugin_name} "${_iplug_formats}" "${PLUGIN_SOURCES}" "${_iplug_ui_lib}" "${PLUGIN_RESOURCES}" "${PLUGIN_WEB_RESOURCES}" "_${plugin_name}-base")
  _iplug_create_wam_targets(${plugin_name} "${_iplug_formats}" "${PLUGIN_SOURCES}" "${PLUGIN_WAM_SITE_ORIGIN}" "_${plugin_name}-base")
  _iplug_create_wasm_targets(${plugin_name} "${_iplug_formats}" "${PLUGIN_SOURCES}" "_${plugin_name}-base" "${PLUGIN_UI}" "${PLUGIN_WEB_RESOURCES}")
  _iplug_create_wclap_targets(${plugin_name} "${_iplug_formats}" "${PLUGIN_SOURCES}" "_${plugin_name}-base" "${PLUGIN_UI}" "${PLUGIN_WEB_RESOURCES}")
endmacro()

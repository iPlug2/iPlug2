#  ==============================================================================
#
#  This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.
#
#  See LICENSE.txt for more info.
#
#  ==============================================================================

# Plugin deployment configuration for iPlug2
# Supports symlink and copy deployment to standard system directories

# Capture script directory at include time (CMAKE_CURRENT_LIST_DIR changes inside functions)
set(_IPLUG_DEPLOY_SCRIPT_DIR "${CMAKE_CURRENT_LIST_DIR}" CACHE INTERNAL "")

#------------------------------------------------------------------------
# Options
#------------------------------------------------------------------------
option(IPLUG_DEPLOY_PLUGINS "Deploy built plugins to system directories" ON)

set(_IPLUG_DEPLOY_CODESIGN_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/deploy_codesign.cmake")

set(IPLUG_DEPLOY_METHOD "COPY" CACHE STRING "Deployment method: SYMLINK or COPY")
set_property(CACHE IPLUG_DEPLOY_METHOD PROPERTY STRINGS "SYMLINK" "COPY")

# User-overridable paths (empty = use platform default)
set(IPLUG_VST2_DEPLOY_PATH "" CACHE PATH "Override default VST2 deployment path")
set(IPLUG_VST3_DEPLOY_PATH "" CACHE PATH "Override default VST3 deployment path")
set(IPLUG_CLAP_DEPLOY_PATH "" CACHE PATH "Override default CLAP deployment path")
set(IPLUG_AU_DEPLOY_PATH "" CACHE PATH "Override default AU deployment path")
set(IPLUG_AAX_DEPLOY_PATH "" CACHE PATH "Override default AAX deployment path")
set(IPLUG_APP_DEPLOY_PATH "" CACHE PATH "Override default APP deployment path")
set(IPLUG_REAPEREXT_DEPLOY_PATH "" CACHE PATH "Override default REAPER extension deployment path")

# macOS code signing identity applied to deployed bundles.
# "-" means ad-hoc, which is all that is needed to load a plug-in locally.
# Set to a "Developer ID Application: ..." identity to produce a distributable signature.
if(APPLE)
  set(IPLUG_CODESIGN_IDENTITY "-" CACHE STRING "macOS signing identity for deployed plug-ins ('-' = ad-hoc, empty = don't sign)")
endif()

#------------------------------------------------------------------------
# _iplug_codesign_bundle (internal)
# Sign a bundle in place after it has been deployed.
#
# With the Xcode generator this is required rather than merely convenient:
# CMake POST_BUILD commands become a build phase, and Xcode's own CodeSign
# step runs after every build phase, so the deploy copy would otherwise
# capture an unsigned binary alongside the previous build's stale
# _CodeSignature, which macOS rejects outright.
#
# @param target     The CMake target
# @param dest_path  Full path to the deployed bundle
# @param label      Name used in the progress message
#------------------------------------------------------------------------
function(_iplug_codesign_bundle target dest_path label)
  if(NOT APPLE OR "${IPLUG_CODESIGN_IDENTITY}" STREQUAL "")
    return()
  endif()

  # Ad-hoc signatures cannot carry a secure timestamp; real identities want one
  if("${IPLUG_CODESIGN_IDENTITY}" STREQUAL "-")
    set(timestamp_flag "--timestamp=none")
  else()
    set(timestamp_flag "--timestamp")
  endif()

  add_custom_command(TARGET ${target} POST_BUILD
    # Nested code, such as an embedded AUv3, has to be signed first
    COMMAND ${CMAKE_COMMAND} "-DDEPLOY_PATH=${dest_path}" "-DCODESIGN_IDENTITY=${IPLUG_CODESIGN_IDENTITY}"
            "-DCODESIGN_TIMESTAMP=${timestamp_flag}" -P "${_IPLUG_DEPLOY_SCRIPT_DIR}/codesign_nested.cmake"
    COMMAND /usr/bin/codesign --force --sign "${IPLUG_CODESIGN_IDENTITY}" ${timestamp_flag}
            --generate-entitlement-der "${dest_path}"
    COMMENT "[iPlug2] Codesigning ${label} (${IPLUG_CODESIGN_IDENTITY})"
    VERBATIM
  )
endfunction()

#------------------------------------------------------------------------
# iplug_get_default_deploy_path
# Get the default deployment path for a plugin format
# Sets IPLUG_DEPLOY_PATH_${format} in parent scope
#
# @param format  Plugin format: VST2, VST3, CLAP, AU, AAX, APP, REAPEREXT
#------------------------------------------------------------------------
function(iplug_get_default_deploy_path format)
  # Check for user override first (AUv2 is overridden with IPLUG_AU_DEPLOY_PATH)
  set(override_format ${format})
  if(format STREQUAL "AUv2")
    set(override_format AU)
  endif()
  if(NOT "${IPLUG_${override_format}_DEPLOY_PATH}" STREQUAL "")
    set(IPLUG_DEPLOY_PATH_${format} "${IPLUG_${override_format}_DEPLOY_PATH}" PARENT_SCOPE)
    return()
  endif()

  if(APPLE)
    if(format STREQUAL "VST2")
      set(default_path "$ENV{HOME}/Library/Audio/Plug-Ins/VST")
    elseif(format STREQUAL "VST3")
      set(default_path "$ENV{HOME}/Library/Audio/Plug-Ins/VST3")
    elseif(format STREQUAL "CLAP")
      set(default_path "$ENV{HOME}/Library/Audio/Plug-Ins/CLAP")
    elseif(format STREQUAL "AU" OR format STREQUAL "AUv2")
      set(default_path "$ENV{HOME}/Library/Audio/Plug-Ins/Components")
    elseif(format STREQUAL "AAX")
      set(default_path "/Library/Application Support/Avid/Audio/Plug-Ins")
    elseif(format STREQUAL "APP")
      set(default_path "$ENV{HOME}/Applications")
    elseif(format STREQUAL "REAPEREXT")
      set(default_path "$ENV{HOME}/Library/Application Support/REAPER/UserPlugins")
    else()
      message(WARNING "[iPlug2] Unknown plugin format: ${format}")
      return()
    endif()
  elseif(WIN32)
    if(format STREQUAL "VST2")
      set(default_path "$ENV{PROGRAMFILES}/VstPlugins")
    elseif(format STREQUAL "VST3")
      set(default_path "$ENV{LOCALAPPDATA}/Programs/Common/VST3")
    elseif(format STREQUAL "CLAP")
      set(default_path "$ENV{LOCALAPPDATA}/Programs/Common/CLAP")
    elseif(format STREQUAL "AU" OR format STREQUAL "AUv2")
      # AU not supported on Windows
      return()
    elseif(format STREQUAL "AAX")
      set(default_path "$ENV{PROGRAMFILES}/Common Files/Avid/Audio/Plug-Ins")
    elseif(format STREQUAL "APP")
      # Leave APP in build directory on Windows
      set(default_path "")
    elseif(format STREQUAL "REAPEREXT")
      set(default_path "$ENV{APPDATA}/REAPER/UserPlugins")
    else()
      message(WARNING "[iPlug2] Unknown plugin format: ${format}")
      return()
    endif()
  elseif(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    # Linux
    if(format STREQUAL "VST2")
      set(default_path "$ENV{HOME}/.vst")
    elseif(format STREQUAL "VST3")
      set(default_path "$ENV{HOME}/.vst3")
    elseif(format STREQUAL "CLAP")
      set(default_path "$ENV{HOME}/.clap")
    elseif(format STREQUAL "AU" OR format STREQUAL "AUv2")
      # AU not supported on Linux
      return()
    elseif(format STREQUAL "AAX")
      # AAX not supported on Linux
      return()
    elseif(format STREQUAL "REAPEREXT")
      set(default_path "$ENV{HOME}/.config/REAPER/UserPlugins")
    elseif(format STREQUAL "APP")
      # Leave APP in build directory on Linux
      set(default_path "")
    else()
      message(WARNING "[iPlug2] Unknown plugin format: ${format}")
      return()
    endif()
  endif()

  set(IPLUG_DEPLOY_PATH_${format} "${default_path}" PARENT_SCOPE)
endfunction()

#------------------------------------------------------------------------
# _iplug_create_plugin_link (internal)
# Create symlink from built plugin to destination
#
# @param target       The CMake target
# @param source_path  Full path to built plugin (or generator expression)
# @param dest_dir     Destination directory
# @param plugin_name  Name of the plugin file/bundle
#------------------------------------------------------------------------
function(_iplug_create_plugin_link target source_path dest_dir plugin_name)
  set(dest_path "${dest_dir}/${plugin_name}")

  if(WIN32)
    # Windows symlink handling
    # Note: Requires Developer Mode or admin privileges on Windows 10+
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E echo "[iPlug2] Creating symlink: ${dest_path}"
      COMMAND ${CMAKE_COMMAND} -E make_directory "${dest_dir}"
      COMMAND ${CMAKE_COMMAND} -E rm -rf "${dest_path}"
      COMMAND ${CMAKE_COMMAND} -E create_symlink "${source_path}" "${dest_path}"
      COMMENT "[iPlug2] Deploying ${plugin_name} (symlink)"
    )
  else()
    # macOS/Linux symlink using ln for better compatibility with bundles
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E echo "[iPlug2] Creating symlink: ${dest_path}"
      COMMAND ${CMAKE_COMMAND} -E make_directory "${dest_dir}"
      COMMAND rm -rf "${dest_path}"
      COMMAND ln -sfv "${source_path}" "${dest_path}"
      COMMENT "[iPlug2] Deploying ${plugin_name} (symlink)"
    )
  endif()
endfunction()

#------------------------------------------------------------------------
# _iplug_copy_plugin (internal)
# Copy built plugin to destination
#
# @param target       The CMake target
# @param source_path  Full path to built plugin (or generator expression)
# @param dest_dir     Destination directory
# @param plugin_name  Name of the plugin file/bundle
# @param is_bundle    TRUE if plugin is a directory/bundle, FALSE if single file
#------------------------------------------------------------------------
function(_iplug_copy_plugin target source_path dest_dir plugin_name is_bundle)
  set(dest_path "${dest_dir}/${plugin_name}")

  # Xcode signs the build product after POST_BUILD runs, so the copy would be
  # unsigned (and unloadable on Apple Silicon). Sign the copy ourselves.
  set(sign_command "")
  if(APPLE AND CMAKE_GENERATOR MATCHES "Xcode")
    set(sign_command COMMAND ${CMAKE_COMMAND} -DDEPLOY_PATH=${dest_path} -P ${_IPLUG_DEPLOY_CODESIGN_SCRIPT})
  endif()

  # `cmake -E copy_directory` replaces the symlinks in an embedded framework with
  # copies, which makes it an invalid bundle
  if(APPLE)
    set(copy_bundle cp -R)
  else()
    set(copy_bundle ${CMAKE_COMMAND} -E copy_directory)
  endif()

  if(is_bundle)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E echo "[iPlug2] Copying plugin: ${dest_path}"
      COMMAND ${CMAKE_COMMAND} -E make_directory "${dest_dir}"
      COMMAND ${CMAKE_COMMAND} -E rm -rf "${dest_path}"
      COMMAND ${copy_bundle} "${source_path}" "${dest_path}"
      ${sign_command}
      COMMENT "[iPlug2] Deploying ${plugin_name} (copy)"
      VERBATIM
    )
    _iplug_codesign_bundle(${target} "${dest_path}" "${plugin_name}")
  else()
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E echo "[iPlug2] Copying plugin: ${dest_path}"
      COMMAND ${CMAKE_COMMAND} -E make_directory "${dest_dir}"
      COMMAND ${CMAKE_COMMAND} -E rm -f "${dest_path}"
      COMMAND ${CMAKE_COMMAND} -E copy "${source_path}" "${dest_path}"
      ${sign_command}
      COMMENT "[iPlug2] Deploying ${plugin_name} (copy)"
      VERBATIM
    )
    if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
      set(_res_src "${source_path}.resources")
      set(_res_dst "${dest_path}.resources")
      add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND}
          "-Dsrc=${_res_src}" "-Ddst=${_res_dst}"
          -P "${_IPLUG_DEPLOY_SCRIPT_DIR}/CopyIfExists.cmake"
        COMMENT "[iPlug2] Deploying resources -> ${_res_dst}"
        VERBATIM
      )
    endif()
  endif()
endfunction()

#------------------------------------------------------------------------
# iplug_deploy_target
# Deploy a plugin target to its system directory
# Creates symlink or copies based on IPLUG_DEPLOY_METHOD
#
# @param target       The CMake target for the plugin
# @param format       Plugin format: VST3, CLAP, AU, APP
# @param project_name The plugin name (used for the bundle/file name)
#------------------------------------------------------------------------
function(iplug_deploy_target target format project_name)
  if(NOT IPLUG_DEPLOY_PLUGINS)
    return()
  endif()

  # Get deployment path
  iplug_get_default_deploy_path(${format})
  set(deploy_path "${IPLUG_DEPLOY_PATH_${format}}")

  if("${deploy_path}" STREQUAL "")
    message(STATUS "[iPlug2] No deployment path for ${format} on this platform, skipping")
    return()
  endif()

  # Determine plugin file/bundle name, extension, and whether it's a bundle or single file
  # is_bundle: TRUE for directory bundles (macOS bundles, VST3 bundles), FALSE for single files
  set(is_bundle TRUE)
  if(format STREQUAL "VST2")
    if(APPLE)
      set(plugin_name "${project_name}.vst")
    else()
      set(plugin_name "${project_name}.dll")
      set(is_bundle FALSE)
    endif()
  elseif(format STREQUAL "VST3")
    set(plugin_name "${project_name}.vst3")
    # VST3 is a bundle on all platforms
  elseif(format STREQUAL "CLAP")
    set(plugin_name "${project_name}.clap")
    # CLAP is a bundle on macOS, single file on Windows/Linux
    if(NOT APPLE)
      set(is_bundle FALSE)
    endif()
  elseif(format STREQUAL "AU" OR format STREQUAL "AUv2")
    set(plugin_name "${project_name}.component")
  elseif(format STREQUAL "AAX")
    set(plugin_name "${project_name}.aaxplugin")
    # AAX is always a bundle
  elseif(format STREQUAL "APP")
    if(APPLE)
      set(plugin_name "${project_name}.app")
    else()
      set(plugin_name "${project_name}")
      set(is_bundle FALSE)
    endif()
  elseif(format STREQUAL "REAPEREXT")
    if(APPLE)
      set(plugin_name "${project_name}.dylib")
    elseif(UNIX AND NOT EMSCRIPTEN)
      set(plugin_name "${project_name}.so")
    else()
      set(plugin_name "${project_name}.dll")
    endif()
    set(is_bundle FALSE)
  else()
    message(WARNING "[iPlug2] Unknown format ${format} for deployment")
    return()
  endif()

  # Get source path - handle both Xcode and Ninja/Make generators
  if(CMAKE_GENERATOR MATCHES "Xcode")
    # Xcode: use generator expression that resolves at build time
    # REAPEREXT is a dylib (not a bundle), so use TARGET_FILE instead
    if(format STREQUAL "REAPEREXT")
      set(source_path "$<TARGET_FILE:${target}>")
    else()
      set(source_path "$<TARGET_BUNDLE_DIR:${target}>")
    endif()
  else()
    # Ninja/Make: plugin is in CMAKE_BINARY_DIR/out
    set(source_path "${CMAKE_BINARY_DIR}/out/${plugin_name}")
  endif()

  message(STATUS "[iPlug2] Will deploy ${target} to ${deploy_path} using ${IPLUG_DEPLOY_METHOD}")

  # Create deployment command based on method
  if(IPLUG_DEPLOY_METHOD STREQUAL "COPY")
    _iplug_copy_plugin(${target} "${source_path}" "${deploy_path}" "${plugin_name}" ${is_bundle})
  else()
    # Default to SYMLINK
    _iplug_create_plugin_link(${target} "${source_path}" "${deploy_path}" "${plugin_name}")
  endif()
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND format STREQUAL "CLAP")
    get_target_property(_has_web_resources ${target} IPLUG_LINUX_WEB_RESOURCES)
    if(_has_web_resources)
      set(_web_source "$<TARGET_FILE:${target}>.resources")
      set(_web_dest "${deploy_path}/${plugin_name}.resources")
      if(IPLUG_DEPLOY_METHOD STREQUAL "COPY")
        add_custom_command(TARGET ${target} POST_BUILD
          COMMAND ${CMAKE_COMMAND} -E rm -rf "${_web_dest}"
          COMMAND ${CMAKE_COMMAND} -E copy_directory "${_web_source}" "${_web_dest}"
          VERBATIM)
      else()
        add_custom_command(TARGET ${target} POST_BUILD
          COMMAND ${CMAKE_COMMAND} -E rm -rf "${_web_dest}"
          COMMAND ${CMAKE_COMMAND} -E create_symlink "${_web_source}" "${_web_dest}"
          VERBATIM)
      endif()
    endif()
  endif()
endfunction()

#------------------------------------------------------------------------
# iplug_deploy_all
# Deploy all plugin formats for a project
# Call this after all targets are configured
#
# @param project_name  The project name (used to find targets)
# @param FORMATS       List of formats to deploy (VST3, CLAP, AU, APP)
#------------------------------------------------------------------------
function(iplug_deploy_all project_name)
  cmake_parse_arguments(PARSE_ARGV 1 DEPLOY "" "" "FORMATS")

  if(NOT DEPLOY_FORMATS)
    # Default to all common formats
    set(DEPLOY_FORMATS VST3 CLAP)
    if(APPLE)
      list(APPEND DEPLOY_FORMATS AU APP)
    endif()
  endif()

  foreach(format ${DEPLOY_FORMATS})
    # Construct target name based on common naming convention
    string(TOLOWER ${format} format_lower)
    set(target_name "${project_name}-${format_lower}")

    # Handle AU special case (target is -au, format is AU or AUv2)
    if(format STREQUAL "AUv2")
      set(target_name "${project_name}-au")
    endif()

    if(TARGET ${target_name})
      iplug_deploy_target(${target_name} ${format} ${project_name})
    else()
      message(STATUS "[iPlug2] Target ${target_name} not found, skipping deployment")
    endif()
  endforeach()
endfunction()

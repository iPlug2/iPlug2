#  ==============================================================================
#
#  This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.
#
#  See LICENSE.txt for  more info.
#
#  ==============================================================================

# AUv3 (Audio Unit v3) shared definitions for iPlug2 iOS
# Defines iPlug2::AUv3iOS interface and helper functions
# Included by AUv3iOSFramework.cmake and AUv3iOSAppex.cmake

include(${CMAKE_CURRENT_LIST_DIR}/IPlug.cmake)

# Match the bundle prefix used by the project's iOS metadata scripts.
function(_iplug_ios_bundle_id project_name out)
  if(IPLUG2_IOS_CONFIG_HEADER)
    get_filename_component(config "${IPLUG2_IOS_CONFIG_HEADER}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
  else()
    get_filename_component(config "${PLUG_RESOURCES_DIR}/../config.h" ABSOLUTE)
  endif()

  set(BUNDLE_DOMAIN com)
  set(BUNDLE_MFR AcmeInc)
  set(BUNDLE_NAME "${project_name}")
  if(EXISTS "${config}")
    # Make-based regeneration can miss same-second edits. Reconfigure explicitly in that case.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${config}")
    file(STRINGS "${config}" definitions REGEX "^[ \t]*#[ \t]*define[ \t]+BUNDLE_")
    set(missing BUNDLE_DOMAIN BUNDLE_MFR BUNDLE_NAME)
    foreach(line IN LISTS definitions)
      # Only accept a single quoted literal, never a partial macro expression.
      if(line MATCHES "define[ \t]+(BUNDLE_DOMAIN|BUNDLE_MFR|BUNDLE_NAME)[ \t]+\"([^\"]*)\"[ \t]*(//.*|/\\*.*\\*/[ \t]*)?$")
        set(key "${CMAKE_MATCH_1}")
        set(value "${CMAKE_MATCH_2}")
        if(NOT value MATCHES "^[A-Za-z0-9-]+([.][A-Za-z0-9-]+)*$")
          message(FATAL_ERROR "${config}: invalid ${key} '${value}' for an iOS bundle identifier")
        endif()
        set(${key} "${value}")
        list(REMOVE_ITEM missing "${key}")
      endif()
    endforeach()
    if(missing)
      message(STATUS "${config}: using defaults for missing or non-literal definitions: ${missing}")
    endif()
  else()
    message(STATUS "${config} not found, using default iOS bundle ID for ${project_name}. Set IPLUG2_IOS_CONFIG_HEADER to override the path.")
  endif()
  set(${out} "${BUNDLE_DOMAIN}.${BUNDLE_MFR}.${BUNDLE_NAME}" PARENT_SCOPE)
endfunction()

# Other generators do not expand Xcode build settings in the app or extension plist.
function(_iplug_ios_bundle_plist filename bundle_id out)
  set(source "${PLUG_RESOURCES_DIR}/${filename}")
  if(XCODE)
    set(${out} "${source}" PARENT_SCOPE)
    return()
  endif()
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
  file(READ "${source}" contents)
  string(REPLACE "$(PRODUCT_BUNDLE_IDENTIFIER)" "${bundle_id}" contents "${contents}")
  set(path "${CMAKE_CURRENT_BINARY_DIR}/${filename}")
  set(existing "")
  if(EXISTS "${path}")
    file(READ "${path}" existing)
  endif()
  if(NOT existing STREQUAL contents)
    file(WRITE "${path}" "${contents}")
  endif()
  set(${out} "${path}" PARENT_SCOPE)
endfunction()

function(_iplug_ios_add_storyboard target name)
  set(board "${PLUG_RESOURCES_DIR}/${name}.storyboard")
  if(NOT EXISTS "${board}")
    return()
  endif()
  if(XCODE)
    target_sources(${target} PRIVATE "${board}")
    set_source_files_properties("${board}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  else()
    # A storyboardc is a directory. CMake's single-file resource copy leaves it
    # empty, so compile directly into each target's own bundle before embedding.
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${board}")
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ibtool --compile "$<TARGET_BUNDLE_DIR:${target}>/${name}.storyboardc" "${board}"
        ${IPLUG2_IBTOOL_TARGET_DEVICES}
      COMMENT "Compiling ${name}.storyboard for ${target}"
      VERBATIM
    )
  endif()
endfunction()

if(NOT TARGET iPlug2::AUv3iOS)
  if(NOT IOS)
    message(WARNING "AUv3iOS is only supported when building for iOS (CMAKE_SYSTEM_NAME=iOS)")
    return()
  endif()

  add_library(iPlug2::AUv3iOS INTERFACE IMPORTED)

  # iPlug2 AUv3 wrapper sources (same as macOS)
  set(AUV3_IOS_IPLUG_SRC
    ${IPLUG_DIR}/AUv3/IPlugAUv3.mm
    ${IPLUG_DIR}/AUv3/IPlugAUAudioUnit.mm
    ${IPLUG_DIR}/AUv3/IPlugAUViewController.mm
  )

  target_sources(iPlug2::AUv3iOS INTERFACE ${AUV3_IOS_IPLUG_SRC})

  target_include_directories(iPlug2::AUv3iOS INTERFACE
    ${IPLUG_DIR}/AUv3
  )

  target_compile_definitions(iPlug2::AUv3iOS INTERFACE
    AUv3_API
    IPLUG_EDITOR=1
    IPLUG_DSP=1
  )

  # iOS AUv3 headers need UIKit (not Cocoa like macOS)
  # Force-include ObjC prefix header to customize class names and avoid conflicts
  # Note: Use $<COMPILE_LANGUAGE:> to avoid applying to Swift sources (Swift doesn't support -include)
  target_compile_options(iPlug2::AUv3iOS INTERFACE
    "$<$<NOT:$<COMPILE_LANGUAGE:Swift>>:SHELL:-include ${IPLUG_DIR}/IPlugOBJCPrefix.pch>"
  )

  # iOS-specific frameworks for AUv3
  target_link_libraries(iPlug2::AUv3iOS INTERFACE
    "-framework AudioToolbox"
    "-framework AVFoundation"
    "-framework CoreAudioKit"
    "-framework CoreMIDI"
    "-framework UIKit"
    "-framework QuartzCore"
    "-framework CoreText"
    "-framework CoreGraphics"
    "-framework UniformTypeIdentifiers"
    iPlug2::IPlug
  )
endif()

# ============================================================================
# Get or generate the appex source file for iOS
# Returns the path in APPEX_SOURCE_OUT variable
# ============================================================================
function(iplug_get_auv3ios_appex_source project_name APPEX_SOURCE_OUT)
  # Check for existing appex source with either naming convention
  if(EXISTS "${PLUG_RESOURCES_DIR}/${project_name}AUv3Appex.m")
    set(${APPEX_SOURCE_OUT} "${PLUG_RESOURCES_DIR}/${project_name}AUv3Appex.m" PARENT_SCOPE)
  else()
    # Generate a minimal appex source file
    set(GENERATED_APPEX "${CMAKE_CURRENT_BINARY_DIR}/${project_name}AUv3Appex-iOS.m")
    file(WRITE ${GENERATED_APPEX}
"// Auto-generated AUv3 appex source for iOS
#import <Foundation/Foundation.h>
// Dummy function to ensure linking
void AUv3iOSAppexDummy(void) {}
")
    set(${APPEX_SOURCE_OUT} "${GENERATED_APPEX}" PARENT_SCOPE)
  endif()
endfunction()

# ============================================================================
# Embed AUv3 appex and framework in an existing iOS APP target
# iOS structure: framework at App/Frameworks/, appex at App/PlugIns/
# (Note: iOS uses flat bundle structure, not Contents/ like macOS)
# ============================================================================
function(iplug_embed_auv3ios_in_app app_target project_name)
  set(appex_target ${project_name}AUv3-ios-appex)
  set(framework_target ${project_name}AU-ios-framework)

  add_dependencies(${app_target} ${appex_target})

  # Post-build: Embed framework and appex in iOS app bundle
  # iOS bundles have flat structure (no Contents/ directory)
  if(XCODE)
    add_custom_command(TARGET ${app_target} POST_BUILD
      # Copy framework to App/Frameworks/ (preserving structure)
      COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_BUNDLE_DIR:${app_target}>/Frameworks"
      COMMAND cp -R
        "${CMAKE_BINARY_DIR}/out/$<CONFIG>/${project_name}AU.framework"
        "$<TARGET_BUNDLE_DIR:${app_target}>/Frameworks/"
      # Copy appex to App/PlugIns/ (removing the <project>AUv3.appex that older versions of these scripts embedded)
      COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_BUNDLE_DIR:${app_target}>/PlugIns"
      COMMAND ${CMAKE_COMMAND} -E rm -rf "$<TARGET_BUNDLE_DIR:${app_target}>/PlugIns/${project_name}AUv3.appex"
      COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_BINARY_DIR}/out/$<CONFIG>/${project_name}AppExtension.appex"
        "$<TARGET_BUNDLE_DIR:${app_target}>/PlugIns/${project_name}AppExtension.appex"
      COMMENT "Embedding iOS AUv3 (framework + appex) in ${project_name}.app"
    )
  else()
    # Refresh the embedded bundles when an extension or framework input changes.
    set_property(TARGET ${app_target} APPEND PROPERTY LINK_DEPENDS
      "$<TARGET_FILE:${appex_target}>" "$<TARGET_FILE:${framework_target}>")
    add_custom_command(TARGET ${app_target} POST_BUILD
      # Copy framework to App/Frameworks/
      COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_BUNDLE_DIR:${app_target}>/Frameworks"
      COMMAND cp -R
        "${CMAKE_BINARY_DIR}/out/${project_name}AU.framework"
        "$<TARGET_BUNDLE_DIR:${app_target}>/Frameworks/"
      # Copy appex to App/PlugIns/ (removing the <project>AUv3.appex that older versions of these scripts embedded)
      COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_BUNDLE_DIR:${app_target}>/PlugIns"
      COMMAND ${CMAKE_COMMAND} -E rm -rf "$<TARGET_BUNDLE_DIR:${app_target}>/PlugIns/${project_name}AUv3.appex"
      COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_BINARY_DIR}/out/${project_name}AppExtension.appex"
        "$<TARGET_BUNDLE_DIR:${app_target}>/PlugIns/${project_name}AppExtension.appex"
      COMMENT "Embedding iOS AUv3 (framework + appex) in ${project_name}.app"
    )
  endif()
endfunction()

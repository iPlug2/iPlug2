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
  set(config "${PLUG_RESOURCES_DIR}/../config.h")
  set(BUNDLE_DOMAIN com)
  set(BUNDLE_MFR AcmeInc)
  set(BUNDLE_NAME "${project_name}")
  if(EXISTS "${config}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${config}")
    file(STRINGS "${config}" definitions REGEX "^[ \t]*#[ \t]*define[ \t]+BUNDLE_")
    foreach(line IN LISTS definitions)
      if(line MATCHES "define[ \t]+(BUNDLE_DOMAIN|BUNDLE_MFR|BUNDLE_NAME)[ \t]+\"([^\"]+)\"")
        set(${CMAKE_MATCH_1} "${CMAKE_MATCH_2}")
      endif()
    endforeach()
  endif()
  set(${out} "${BUNDLE_DOMAIN}.${BUNDLE_MFR}.${BUNDLE_NAME}" PARENT_SCOPE)
endfunction()

# The app and extension load MainInterface from their own main bundles.
function(_iplug_ios_add_main_interface target project_name)
  set(board "${PLUG_RESOURCES_DIR}/${project_name}-iOS-MainInterface.storyboard")
  if(NOT EXISTS "${board}")
    return()
  endif()
  if(NOT XCODE)
    # Each target owns its output so parallel builds cannot race.
    set(compiled "${CMAKE_CURRENT_BINARY_DIR}/${target}/${project_name}-iOS-MainInterface.storyboardc")
    add_custom_command(
      OUTPUT "${compiled}"
      COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/${target}"
      COMMAND ibtool --compile "${compiled}" "${board}" ${IPLUG2_IBTOOL_TARGET_DEVICES}
      DEPENDS "${board}"
      VERBATIM
    )
    set(board "${compiled}")
  endif()
  target_sources(${target} PRIVATE "${board}")
  set_source_files_properties("${board}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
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

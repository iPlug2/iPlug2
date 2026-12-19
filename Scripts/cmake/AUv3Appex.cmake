#  ==============================================================================
#
#  This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.
#
#  See LICENSE.txt for  more info.
#
#  ==============================================================================

# AUv3 Appex target configuration for iPlug2
# The appex is an app extension (executable) that hosts the framework

include(${CMAKE_CURRENT_LIST_DIR}/AUv3.cmake)

function(iplug_configure_auv3appex target project_name)
  set(framework_target ${project_name}AU-framework)

  # Appex is an app bundle (executable) with .appex extension
  # Uses NSExtensionMain entry point from Foundation
  # OUTPUT_NAME matches CFBundleExecutable in Info.plist, and the bundle is
  # ${project_name}.appex, as the Xcode projects produce. App Store validation
  # rejects an appex whose CFBundleExecutable differs from its bundle name
  # (ITMS-90362 "Invalid Info.plist value"), so the bundle must not be renamed
  # after the build.
  #
  # For Ninja: Use separate output dir to avoid collision with APP target
  if(XCODE)
    set(APPEX_OUTPUT_DIR "${CMAKE_BINARY_DIR}/out")
  else()
    set(APPEX_OUTPUT_DIR "${CMAKE_BINARY_DIR}/out/appex-build")
  endif()

  # Xcode's bundle ID build setting has to match the project's Info.plist, which is used as it is on disk.
  # CMake doesn't update it from config.h: only the Xcode projects run prepare_resources-mac.py.
  set(APPEX_PLIST "${PLUG_RESOURCES_DIR}/${project_name}-macOS-AUv3-Info.plist")
  set(APPEX_BUNDLE_ID "com.AcmeInc.app.${project_name}.AUv3")
  if(EXISTS "${APPEX_PLIST}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${APPEX_PLIST}")
    file(READ "${APPEX_PLIST}" APPEX_PLIST_CONTENTS)
    if(APPEX_PLIST_CONTENTS MATCHES "<key>CFBundleIdentifier</key>[ \t\r\n]*<string>([A-Za-z0-9.-]+)</string>")
      set(APPEX_BUNDLE_ID "${CMAKE_MATCH_1}")
    endif()
  endif()

  set_target_properties(${target} PROPERTIES
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_INFO_PLIST ${APPEX_PLIST}
    RUNTIME_OUTPUT_DIRECTORY "${APPEX_OUTPUT_DIR}"
    OUTPUT_NAME "${project_name}"
    XCODE_ATTRIBUTE_WRAPPER_EXTENSION "appex"
    # Product type must be app-extension for proper Xcode validation
    XCODE_PRODUCT_TYPE "com.apple.product-type.app-extension"
    # Skip code signing during build - we handle it separately
    XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO"
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${APPEX_BUNDLE_ID}"
    # Skip install paths check
    XCODE_ATTRIBUTE_SKIP_INSTALL "YES"
  )

  # Use NSExtensionMain as entry point (provided by Foundation)
  # Add rpath to find framework at App/Contents/Frameworks/ (two levels up from appex MacOS)
  target_link_options(${target} PRIVATE
    "-e" "_NSExtensionMain"
    "-Wl,-rpath,@executable_path/../../Frameworks"
  )

  # Appex links to the framework binary at build time
  # At runtime, it finds the framework via rpath in the host app
  add_dependencies(${target} ${framework_target})

  # Use generator expression to get the correct framework path
  # For Xcode, LIBRARY_OUTPUT_DIRECTORY gets config subdirectory appended
  target_link_libraries(${target} PRIVATE
    "$<TARGET_FILE:${framework_target}>"
    "-framework Foundation"
  )

  # Enable ARC for appex source
  set(APPEX_SOURCE ${PLUG_RESOURCES_DIR}/${project_name}AUv3Appex.m)
  if(EXISTS ${APPEX_SOURCE})
    set_source_files_properties(${APPEX_SOURCE}
      PROPERTIES COMPILE_FLAGS "-fobjc-arc"
    )
  endif()

  # Post-build: Create PkgInfo; for non-Xcode generators also copy the bundle to out/
  # NOTE: Framework is NOT embedded in appex - it goes at app level (see iplug_embed_auv3_in_app)
  # NOTE: For Xcode generator, XCODE_ATTRIBUTE_WRAPPER_EXTENSION handles the .appex extension
  # PkgInfo via staged source + `cmake -E copy` (see APP.cmake for rationale).
  set(AUV3_APPEX_PKGINFO_SRC "${CMAKE_CURRENT_BINARY_DIR}/PkgInfo_${target}")
  file(WRITE "${AUV3_APPEX_PKGINFO_SRC}" "XPC!????")
  set(APPEX_BUNDLE_NAME "${project_name}.appex")

  if(XCODE)
    # For Xcode: XCODE_ATTRIBUTE_WRAPPER_EXTENSION creates ${APPEX_BUNDLE_NAME} directly
    set(APPEX_BUNDLE "${CMAKE_BINARY_DIR}/out/$<CONFIG>/${APPEX_BUNDLE_NAME}")
    add_custom_command(TARGET ${target} POST_BUILD
      # Create PkgInfo
      COMMAND ${CMAKE_COMMAND} -E copy "${AUV3_APPEX_PKGINFO_SRC}" "${APPEX_BUNDLE}/Contents/PkgInfo"
      COMMENT "Building ${APPEX_BUNDLE_NAME}"
    )
  else()
    # For Ninja/other generators: Copy the .app to its final .appex location
    # Bundle is built in appex-build/ subdir to avoid collision with APP target, and
    # stays there so that incremental builds still find the linked executable
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${APPEX_PLIST}")
    set(APPEX_BUNDLE "${CMAKE_BINARY_DIR}/out/${APPEX_BUNDLE_NAME}")
    add_custom_command(TARGET ${target} POST_BUILD
      # Create PkgInfo
      COMMAND ${CMAKE_COMMAND} -E copy "${AUV3_APPEX_PKGINFO_SRC}" "$<TARGET_BUNDLE_DIR:${target}>/Contents/PkgInfo"
      # Copy Info.plist (CMake may not process it correctly for non-Xcode)
      COMMAND ${CMAKE_COMMAND} -E copy
        "${APPEX_PLIST}"
        "$<TARGET_BUNDLE_DIR:${target}>/Contents/Info.plist"
      COMMAND ${CMAKE_COMMAND} -E rm -rf "${APPEX_BUNDLE}"
      COMMAND ${CMAKE_COMMAND} -E copy_directory
        "$<TARGET_BUNDLE_DIR:${target}>"
        "${APPEX_BUNDLE}"
      COMMENT "Building ${APPEX_BUNDLE_NAME}"
    )
  endif()
endfunction()

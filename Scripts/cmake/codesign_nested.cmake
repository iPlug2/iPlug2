#  ==============================================================================
#  
#  This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers. 
#  
#  See LICENSE.txt for  more info.
#  
#  ==============================================================================

# codesign_nested.cmake - Sign the nested code bundles inside a deployed bundle.
#
# codesign refuses to sign a bundle that contains unsigned nested code
# ("code object is not signed at all. In subcomponent: ..."). Signing every
# nested framework / app extension / XPC service bottom-up first makes the
# top-level signing succeed. Bundles without nested code are a no-op.
#
# Required variables:
#   DEPLOY_PATH        - Absolute path to the deployed bundle
#   CODESIGN_IDENTITY  - Signing identity ('-' for ad-hoc)
#   CODESIGN_TIMESTAMP - Timestamp flag ('--timestamp' or '--timestamp=none')

if(NOT DEPLOY_PATH OR NOT CODESIGN_IDENTITY)
  message(FATAL_ERROR "codesign_nested.cmake: DEPLOY_PATH and CODESIGN_IDENTITY must be set")
endif()

set(_sign_args --force --sign "${CODESIGN_IDENTITY}")
if(CODESIGN_TIMESTAMP)
  list(APPEND _sign_args "${CODESIGN_TIMESTAMP}")
endif()

# Subdirectories of Contents/ that can hold nested code bundles
set(_nested_subdirs Frameworks PlugIns XPCServices Library/Frameworks Library/PlugIns)

function(_iplug_sign_nested bundle_path)
  set(_contents "${bundle_path}/Contents")
  if(NOT IS_DIRECTORY "${_contents}")
    return()
  endif()

  foreach(_sub IN LISTS _nested_subdirs)
    file(GLOB _children "${_contents}/${_sub}/*")
    foreach(_child IN LISTS _children)
      if(IS_DIRECTORY "${_child}")
        # Recurse first so nested code is signed bottom-up
        _iplug_sign_nested("${_child}")

        execute_process(
          COMMAND /usr/bin/codesign ${_sign_args} "${_child}"
          RESULT_VARIABLE _result
          ERROR_VARIABLE _error
        )
        if(NOT _result EQUAL 0)
          message(FATAL_ERROR "[iPlug2] Failed to sign nested code ${_child}:\n${_error}")
        endif()
        message(STATUS "[iPlug2] Signed nested code: ${_child}")
      endif()
    endforeach()
  endforeach()
endfunction()

_iplug_sign_nested("${DEPLOY_PATH}")
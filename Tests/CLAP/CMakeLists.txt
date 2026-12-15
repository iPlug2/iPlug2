cmake_minimum_required(VERSION 3.14)
project(CLAPX11Tests LANGUAGES C CXX)

find_package(X11 REQUIRED)
find_program(XVFB_RUN xvfb-run)
if(NOT XVFB_RUN)
  message(FATAL_ERROR "Install xvfb-run and xauth to run the X11 floating editor test")
endif()

option(IPLUG_DEPLOY_PLUGINS "Deploy built plugins to system directories" OFF)
add_subdirectory(../../Examples/IPlugEffect IPlugEffect EXCLUDE_FROM_ALL)
if(NOT TARGET IPlugEffect-clap)
  message(FATAL_ERROR "IPlugEffect-clap requires the CLAP SDK and helpers")
endif()

add_executable(test-clap-x11 x11-floating.cpp)
target_compile_features(test-clap-x11 PRIVATE cxx_std_17)
target_include_directories(test-clap-x11 PRIVATE ../../Dependencies/IPlug/CLAP_SDK/include)
target_link_libraries(test-clap-x11 PRIVATE X11::X11 ${CMAKE_DL_LIBS})
add_dependencies(test-clap-x11 IPlugEffect-clap)

enable_testing()
add_test(NAME x11-floating COMMAND "${XVFB_RUN}" -a
  $<TARGET_FILE:test-clap-x11> $<TARGET_FILE:IPlugEffect-clap>)
set_tests_properties(x11-floating PROPERTIES TIMEOUT 30)

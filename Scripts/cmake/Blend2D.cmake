# The dependency is only needed when the Blend2D backend is selected.
if(TARGET iPlug2::Blend2D)
  return()
endif()

if(NOT TARGET blend2d::blend2d)
  if(CMAKE_VERSION VERSION_LESS 3.24)
    message(FATAL_ERROR "Building Blend2D from source requires CMake 3.24 or newer.")
  endif()
  include(FetchContent)
  set(BLEND2D_STATIC ON)
  set(BLEND2D_NO_INSTALL ON)
  # Plug-ins cannot assume that the host allows executable memory.
  option(BLEND2D_NO_JIT "Build Blend2D without the AsmJit dependency" ON)
  FetchContent_Declare(blend2d
    URL https://codeload.github.com/blend2d/blend2d/tar.gz/58ca9460b4138af6e793184682e9324e0a8053b2
    URL_HASH SHA256=b7887f581dc1340ce4c7198a4ccc96c79fd832fe099367db065c3b9ff5dfffd8
    DOWNLOAD_EXTRACT_TIMESTAMP FALSE
  )
  FetchContent_MakeAvailable(blend2d)
  set_target_properties(blend2d PROPERTIES POSITION_INDEPENDENT_CODE ON FOLDER "Dependencies")
endif()

add_library(iPlug2::Blend2D INTERFACE IMPORTED)
target_link_libraries(iPlug2::Blend2D INTERFACE blend2d::blend2d)
target_compile_definitions(iPlug2::Blend2D INTERFACE IGRAPHICS_BLEND2D)
# Blend2D requests C++20. Keep iPlug's UTF-8 string literals compatible with C++17.
target_compile_options(iPlug2::Blend2D INTERFACE
  $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/Zc:char8_t->
  $<$<AND:$<COMPILE_LANGUAGE:CXX,OBJCXX>,$<NOT:$<CXX_COMPILER_ID:MSVC>>>:-fno-char8_t>
)

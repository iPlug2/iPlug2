#!/bin/bash

# Ensure script is run from the Dependencies/IGraphics folder
if [[ $(basename "$PWD") != "IGraphics" ]]; then
    echo "Error: This script must be run from the IGraphics folder."
    exit 1
fi

BASE_DIR="$PWD/../Build"
DEPOT_TOOLS_PATH="$BASE_DIR/tmp/depot_tools"
SKIA_SRC_DIR="$BASE_DIR/src/skia"
TMP_DIR="$BASE_DIR/tmp/skia"
WIN_LIB_DIR="$BASE_DIR/win"
WIN_BIN_DIR="$BASE_DIR/win/bin"

ERROR_MSG="Error: Please provide 'Debug' or 'Release' as the first argument, and 'x64', 'ARM64EC' or 'Win32' as the second argument."

LIBS=(
  "skia.lib"
  "skottie.lib"
  "sksg.lib"
  "skshaper.lib"
  "skparagraph.lib"
  "skunicode_icu.lib"
  "skunicode_core.lib"
  "svg.lib"
)

ICU_DATA="icudtl.dat"

setup_depot_tools() {
  if [ ! -d "$DEPOT_TOOLS_PATH" ]; then
    echo "Checking out Depot Tools..."
    git clone 'https://chromium.googlesource.com/chromium/tools/depot_tools.git' "$DEPOT_TOOLS_PATH"
  fi
  export PATH="$DEPOT_TOOLS_PATH:${PATH}"
}

sync_deps() {
  cd "$SKIA_SRC_DIR"
  echo "Syncing Deps..."
  python tools/git-sync-deps
  # depot_tools' ninja wrapper needs a bootstrapped depot_tools, so use the
  # ninja binary that Skia pins in DEPS instead
  python bin/fetch-ninja
}

# clang-cl defines _M_X64 when targeting ARM64EC, which makes Skia take its
# x86/SSE paths and include x86 intrinsics headers that don't compile for ARM.
# Treat ARM64EC as ARM. This is a no-op for the other architectures.
patch_skia_for_arm64ec() {
  local features="$SKIA_SRC_DIR/include/private/base/SkFeatures.h"
  if ! grep -q "_M_ARM64EC" "$features"; then
    sed -i 's/^#if defined(__i386) || defined(_M_IX86) ||  defined(__x86_64__) || defined(_M_X64)$/#if (defined(__i386) || defined(_M_IX86) || defined(__x86_64__) || defined(_M_X64)) \&\& !defined(_M_ARM64EC)/' "$features"
    if ! grep -q "_M_ARM64EC" "$features"; then
      echo "Error: could not patch $features for ARM64EC"
      exit 1
    fi
  fi
}

generate_build_files() {
  local config=$1
  local arch=$2
  local output_dir="$TMP_DIR/$arch/$config"

  local runtime_flag="/MT"
  if [ "$config" = "Debug" ]; then
    runtime_flag="/MTd"
  fi

  local extra_args=""
  if [ "$arch" = "Win32" ]; then
    extra_args="
      extra_cflags = [ \"$runtime_flag\" ]
      target_cpu = \"x86\"
    "
  elif [ "$arch" = "ARM64EC" ]; then
    # Skia has no ARM64EC target: build its arm64 code paths, and have clang-cl
    # emit ARM64EC objects. extra_cflags come after Skia's own
    # --target=arm64-windows, so this --target wins.
    extra_args="
      extra_cflags = [ \"$runtime_flag\", \"--target=arm64ec-pc-windows-msvc\" ]
      target_cpu = \"arm64\"
    "
  else
    extra_args="
      extra_cflags = [ \"$runtime_flag\" ]
      target_cpu = \"x64\"
    "
  fi

  ./bin/gn gen "$output_dir" --args="
    is_debug = false
    is_official_build = true
    skia_use_system_libjpeg_turbo = false
    skia_use_system_libpng = false
    skia_use_system_zlib = false
    skia_use_system_expat = false
    skia_use_system_icu = false
    skia_use_system_harfbuzz = false
    skia_use_libwebp_decode = false
    skia_use_libwebp_encode = false
    skia_use_xps = false
    skia_use_dng_sdk = false
    skia_use_expat = true
    skia_use_icu = true
    skia_use_gl = true
    skia_use_dawn = false
    skia_use_direct3d = false
    skia_enable_svg = true
    skia_enable_skottie = true
    skia_enable_pdf = false
    skia_enable_gpu = true
    skia_enable_graphite = true
    skia_enable_skparagraph = true
    cc = \"clang\"
    cxx = \"clang++\"
    clang_win = \"C:\\Program Files\\LLVM\"
    $extra_args
  "
}

build_skia() {
  local config=$1
  local arch=$2
  local output_dir="$TMP_DIR/$arch/$config"
  
  # Build only the libraries we ship, not Skia's tools and tests
  local targets=("${LIBS[@]%.lib}")
  ./third_party/ninja/ninja -C "$output_dir" "${targets[@]}"
  
  if [ $? -ne 0 ]; then
    echo "Error: Build failed for $arch $config"
    exit 1
  fi
}

move_libs() {
  local config=$1
  local arch=$2
  local src_dir="$TMP_DIR/$arch/$config"
  local dest_dir="$WIN_LIB_DIR/$arch/$config"
  
  mkdir -p "$dest_dir"
  
  for lib in "${LIBS[@]}"; do
    if [ -f "$src_dir/$lib" ]; then
      mv "$src_dir/$lib" "$dest_dir"
      echo "Moved $lib to $dest_dir"
    else
      echo "Warning: $lib not found in $src_dir"
    fi
  done

  if [ "$config" = "Release" ] && [ "$arch" = "x64" ]; then
    local icu_data="$src_dir/$ICU_DATA"
    if [ ! -f "$icu_data" ]; then
      icu_data="$SKIA_SRC_DIR/third_party/externals/icu/common/$ICU_DATA"
    fi
    if [ -f "$icu_data" ]; then
      mkdir -p "$WIN_BIN_DIR"
      cp "$icu_data" "$WIN_BIN_DIR"
      echo "Copied $ICU_DATA to $WIN_BIN_DIR"
    else
      echo "Warning: $ICU_DATA not found"
    fi
  fi
}

main() {
  if [ "$#" -ne 2 ]; then
    echo "$ERROR_MSG"
    exit 1
  fi

  local config=$1
  local arch=$2

  case "$config" in
    "Debug"|"Release") ;;
    *) echo "$ERROR_MSG"; exit 1 ;;
  esac

  case "$arch" in
    "x64"|"ARM64EC"|"Win32") ;;
    *) echo "$ERROR_MSG"; exit 1 ;;
  esac

  setup_depot_tools
  sync_deps
  patch_skia_for_arm64ec
  generate_build_files "$config" "$arch"
  build_skia "$config" "$arch"
  move_libs "$config" "$arch"
}

main "$@"

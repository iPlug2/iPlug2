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
  # googlesource rate-limits (HTTP 429) parallel CI jobs, so retry
  local attempt
  for attempt in 1 2 3 4; do
    if python tools/git-sync-deps; then
      break
    fi
    if [ "$attempt" = 4 ]; then
      echo "Error: git-sync-deps failed"
      exit 1
    fi
    echo "git-sync-deps failed, retrying in $((attempt * 60))s..."
    sleep $((attempt * 60))
  done
  # depot_tools' ninja wrapper needs a bootstrapped depot_tools, so use the
  # ninja binary that Skia pins in DEPS instead
  python bin/fetch-ninja
}

# For ARM64EC, clang-cl defines the x86-64 macros (_M_X64, _M_AMD64,
# __x86_64__, __amd64__) and not __aarch64__, so Skia and its third-party code
# take x86/SSE paths and include x86 intrinsics that don't compile for ARM.
# The compiler's own headers rely on those macros for ARM64EC (undefining
# __x86_64__ hides e.g. _BitScanForward64 in clang's intrin.h, and the Windows
# SDK needs _M_X64), so instead the checks for them in Skia's sources and its
# third-party deps are rewritten to exclude ARM64EC. The rewrite is a no-op for
# other architectures.
X64_MACROS='_M_X64|_M_AMD64|__x86_64__|__x86_64|__amd64__|__amd64'
ARM64EC_PERL='
  s/^(\s*)#(\s*)ifdef\s+('"$X64_MACROS"')\b/$1#$2if defined($3)/;
  s/^(\s*)#(\s*)ifndef\s+('"$X64_MACROS"')\b/$1#$2if !defined($3)/;
  s/\bdefined\s*\(\s*('"$X64_MACROS"')\s*\)/(defined($1) && !defined(_M_ARM64EC))/g;
  s/\bdefined\s+('"$X64_MACROS"')\b/(defined($1) && !defined(_M_ARM64EC))/g;
'

# SkTypeface_win.h forward-declares LOGFONT from UNICODE, which clashes with
# windows.h in projects whose UNICODE setting differs (C2371 in iPlug2's VST3
# targets). Skia's own sources need the typedefs, so keep them only when Skia
# itself is compiled (SKIA_IMPLEMENTATION); projects using the prebuilt headers
# don't see them, as with the hand-edited header the packages used to ship.
patch_skia_logfont() {
  local header="$SKIA_SRC_DIR/include/ports/SkTypeface_win.h"
  if grep -q "iPlug2: LOGFONT" "$header"; then
    return
  fi
  perl -0pi -e 's{^#ifdef UNICODE\ntypedef struct tagLOGFONTW LOGFONTW;\n.*?#endif  // UNICODE\n}{#if defined(SKIA_IMPLEMENTATION) && SKIA_IMPLEMENTATION  // iPlug2: LOGFONT\n$&#endif\n}ms' "$header"
  if ! grep -q "iPlug2: LOGFONT" "$header"; then
    echo "Error: could not patch $header"
    exit 1
  fi
}

patch_skia_for_arm64ec() {
  # Skia has no extra_arflags; add an iplug2_arflags GN arg to the MSVC
  # librarian so ARM64EC builds can pass /machine:arm64ec to lld-link /lib
  local toolchain="$SKIA_SRC_DIR/gn/toolchain/BUILD.gn"
  if ! grep -q "iplug2_arflags" "$toolchain"; then
    perl -0pi -e 's/^declare_args\(\) \{\n/declare_args() {\n  iplug2_arflags = ""\n/m; s/\{\{arflags\}\} \/OUT:/{{arflags}} \$iplug2_arflags \/OUT:/' "$toolchain"
    if ! grep -q 'arflags}} $iplug2_arflags /OUT:' "$toolchain"; then
      echo "Error: could not patch $toolchain for ARM64EC"
      exit 1
    fi
  fi

  local marker="$SKIA_SRC_DIR/.iplug2-arm64ec-patched"
  if [ -f "$marker" ]; then
    return
  fi
  local files
  files=$(grep -rlE --include='*.h' --include='*.hh' --include='*.hpp' --include='*.inc' \
    --include='*.c' --include='*.cc' --include='*.cpp' "\b($X64_MACROS)\b" \
    "$SKIA_SRC_DIR/include" "$SKIA_SRC_DIR/src" "$SKIA_SRC_DIR/modules" "$SKIA_SRC_DIR/third_party")
  for f in $files; do
    perl -pi -e "$ARM64EC_PERL" "$f"
    echo "Patched $f for ARM64EC"
  done
  # SkFeatures.h is in include/private/base up to m130, include/private later
  local features
  for features in "$SKIA_SRC_DIR"/include/private/{base/,}SkFeatures.h; do
    [ -f "$features" ] && break
  done
  if ! grep -q "_M_ARM64EC" "$features"; then
    echo "Error: could not patch SkFeatures.h for ARM64EC"
    exit 1
  fi
  # _MSC_VER is defined for clang-cl, but clang doesn't support __vectorcall
  # for ARM64EC
  local pipeline="$SKIA_SRC_DIR/src/opts/SkRasterPipeline_opts.h"
  perl -pi -e 's/^#elif defined\(_MSC_VER\)\s*$/#elif defined(_MSC_VER) && !defined(_M_ARM64EC)\n/' "$pipeline"
  if ! grep -q "_MSC_VER) && !defined(_M_ARM64EC)" "$pipeline"; then
    echo "Error: could not patch $pipeline for ARM64EC"
    exit 1
  fi
  touch "$marker"
}

generate_build_files() {
  local config=$1
  local arch=$2
  local output_dir="$TMP_DIR/$arch/$config"

  local runtime_flag="/MT"
  if [ "$config" = "Debug" ]; then
    runtime_flag="/MTd"
  fi

  # clang 20's immintrin.h always includes rtmintrin.h, whose _xend clashes
  # with the declaration in clang's intrin.h (included first via SkAssert.h)
  # in Skia's SSSE3/AVX opts files. Skia doesn't use RTM, so skip the header.
  local x86_cflags="\"/D__RTMINTRIN_H\""

  local extra_args=""
  if [ "$arch" = "Win32" ]; then
    extra_args="
      extra_cflags = [ \"$runtime_flag\", $x86_cflags ]
      target_cpu = \"x86\"
    "
  elif [ "$arch" = "ARM64EC" ]; then
    # Skia has no ARM64EC target: build its arm64 code paths, and have clang-cl
    # emit ARM64EC objects. extra_cflags come after Skia's own
    # --target=arm64-windows, so this --target wins.
    extra_args="
      extra_cflags = [ \"$runtime_flag\", \"--target=arm64ec-pc-windows-msvc\" ]
      target_cpu = \"arm64\"
      iplug2_arflags = \"/machine:arm64ec\"
    "
  else
    extra_args="
      extra_cflags = [ \"$runtime_flag\", $x86_cflags ]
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
    skia_use_partition_alloc = false
    skia_enable_skottie = true
    skia_enable_pdf = false
    skia_enable_ganesh = true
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
  patch_skia_logfont
  patch_skia_for_arm64ec
  generate_build_files "$config" "$arch"
  build_skia "$config" "$arch"
  move_libs "$config" "$arch"
}

main "$@"

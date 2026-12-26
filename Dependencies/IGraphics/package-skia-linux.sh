#!/usr/bin/env bash
set -euo pipefail

# Package a Skia installation made by build-skia-linux.sh as an archive that
# download-prebuilt-libs.sh unpacks into Dependencies/Build/linux. The archive's
# top folder is named after the zip, e.g. IPLUG2_DEPS_LINUX_X64.zip holds IPLUG2_DEPS_LINUX_X64/linux.
# Only the static libraries and headers are kept. The Skia source tree is several GB.
# Usage: package-skia-linux.sh [output.zip]   (IPLUG_SKIA_LINUX_DIR selects the installation)
root="$(cd "$(dirname "$0")/.." && pwd)"
install_dir="${IPLUG_SKIA_LINUX_DIR:-$root/Build/linux}"
src="$install_dir/src/skia"
case "$(uname -m)" in
  aarch64|arm64) default_zip=IPLUG2_DEPS_LINUX_ARM64.zip ;;
  *) default_zip=IPLUG2_DEPS_LINUX_X64.zip ;;
esac
zip_path="$(realpath -m "${1:-$default_zip}")"
zip_name="$(basename "$zip_path" .zip)"
libs=(skia svg skparagraph skshaper skunicode_core skunicode_icu)

command -v zip >/dev/null || { echo "Missing tool: zip" >&2; exit 1; }
for lib in "${libs[@]}"; do
  [[ -f "$install_dir/lib/lib${lib}.a" ]] || { echo "Missing $install_dir/lib/lib${lib}.a" >&2; exit 1; }
done
# IGRAPHICS_VULKAN needs this private header (see Documentation/BuildingSkiaGraphite.md).
[[ -f "$src/src/gpu/vk/vulkanmemoryallocator/VulkanMemoryAllocatorPriv.h" ]] || {
  echo "Skia at $src was not built with Graphite and Vulkan" >&2
  exit 1
}

staging="$(mktemp -d)"
trap 'rm -rf "$staging"' EXIT
dest="$staging/$zip_name/linux"
mkdir -p "$dest/lib" "$dest/src/skia"
for lib in "${libs[@]}"; do
  cp "$install_dir/lib/lib${lib}.a" "$dest/lib/"
done

# Public headers, module headers and the private headers that public headers and
# iPlug2 include (src/core, src/gpu/vk/vulkanmemoryallocator, ...).
(cd "$src" && find include modules src -type f \( -name '*.h' -o -name '*.hpp' -o -name '*.inc' \) \
  -exec cp --parents -t "$dest/src/skia" {} +)
cp "$src/LICENSE" "$dest/src/skia/LICENSE"
git -C "$src" rev-parse HEAD > "$dest/src/skia/REVISION"

mkdir -p "$(dirname "$zip_path")"
rm -f "$zip_path"
(cd "$staging" && zip -qr -9 "$zip_path" "$zip_name")
echo "Wrote $zip_path ($(du -h "$zip_path" | cut -f1))"

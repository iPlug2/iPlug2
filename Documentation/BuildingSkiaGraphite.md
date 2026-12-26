# Building Skia m158 for Graphite

The Windows and Linux builds include both Ganesh for GL3 and Graphite for Vulkan. Keep the headers and libraries from the same build. Both Vulkan backends use Skia's private VMA factory and need `src/gpu/GpuTypesPriv.h` and `src/gpu/vk/vulkanmemoryallocator/VulkanMemoryAllocatorPriv.h`.

## Windows

The Windows dependency pipeline applies `Scripts/skia-m158-win-vulkan.patch` before compiling Skia and preserves the two private headers when slimming the archive.

The original `deps-skia-m158` Windows archive lacks the Vulkan backend and the private VMA headers. Use a full Skia source checkout. The patch enables Vulkan in Windows GN builds and skips two unsupported YUV format queries on pre-1.3 devices. Skia supplies the Vulkan headers and allocator. The Vulkan SDK is optional for validation.

Run the following from the iPlug2 root in Git Bash with Visual Studio 2022, the Windows SDK, LLVM, Python and Git installed. This builds in a separate tree so an existing Skia installation stays intact.

```bash
set -e
mkdir -p build-vulkan/IGraphics build-vulkan/Build/src
cp Dependencies/IGraphics/build-skia-win.sh build-vulkan/IGraphics/
git clone --depth 1 --branch chrome/m158 https://github.com/google/skia.git build-vulkan/Build/src/skia
git -C build-vulkan/Build/src/skia apply "$PWD/Scripts/skia-m158-win-vulkan.patch"
(cd build-vulkan/IGraphics && bash build-skia-win.sh Release x64)
```

The build script enables both Ganesh and Graphite. Keep the matching source tree next to the libraries. Graphite requires a client-provided allocator, and iPlug2 uses the m158 factory declared in `src/gpu/vk/vulkanmemoryallocator/VulkanMemoryAllocatorPriv.h`.

## Linux

Once the Linux archives are published on the `deps-skia-m158` release, install the one for your machine (x86_64 or arm64) into `Dependencies/Build/linux`:

```bash
cd Dependencies && ./download-prebuilt-libs.sh
```

Pass `linux-x64` or `linux-arm64` to pick an architecture. This replaces anything already in `Dependencies/Build/linux`, including a Skia built from source there. Each archive (`IPLUG2_DEPS_LINUX_X64.zip`, `IPLUG2_DEPS_LINUX_ARM64.zip`) contains only the static libraries and headers. They are built on Ubuntu 22.04 with its default GCC, so they need glibc 2.35 and libstdc++ 11 or newer, plus the system Fontconfig, Expat and FreeType. The `Linux Skia Deps` GitHub workflow (`.github/workflows/linux-skia-deps.yml`) builds them with the steps below, tests them on Ubuntu 22.04 (x64 and arm64) and 24.04 and, when run manually from master with `upload` checked, attaches them to the `deps-skia-m158` release. To package your own build, run `Dependencies/IGraphics/package-skia-linux.sh`.

### Build from source

`Dependencies/IGraphics/build-skia-linux.sh` builds the pinned `chrome/m158` revision with Ganesh, Graphite and Vulkan enabled. Skia bundles the Vulkan headers and the Vulkan Memory Allocator, so no Vulkan SDK is required. Run it from the iPlug2 root with Ninja, Python 3, Git and development headers for Fontconfig, Expat and FreeType installed:

```bash
Dependencies/IGraphics/build-skia-linux.sh
```

The script installs into `Dependencies/Build/linux`. Set `IPLUG_SKIA_LINUX_DIR` to install somewhere else and pass the same path to CMake. Set `CC` and `CXX` to choose the compiler and `SKIA_JOBS` for the number of parallel jobs (default 3). The script keeps the source tree under `src/skia`, because Graphite requires a client-provided allocator and iPlug2 uses the m158 factory declared in `src/gpu/vk/vulkanmemoryallocator/VulkanMemoryAllocatorPriv.h`. Skia archives built without Graphite and Vulkan (for example by an earlier version of the script) do not work with `IGRAPHICS_VULKAN`. Rebuild them, or download the prebuilt archive.

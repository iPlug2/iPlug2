# Skia Graphite on Linux

Select `IGRAPHICS_SKIA` and `IGRAPHICS_VULKAN` together. When the editor opens, the renderer loads the system Vulkan loader (`libvulkan.so.1`) at runtime and presents to the editor's X11 window through `VK_KHR_xlib_surface`. If Vulkan initialization fails, Skia draws to a CPU surface and presents it with `XPutImage`, as Skia/CPU does. Check `GetDrawingAPIStr()` after opening the editor to see which path is active. GL3 continues to use Ganesh.

The plug-in does not link against the Vulkan loader, so it still loads on machines without Vulkan. At runtime you need a Vulkan 1.1+ driver with X11 WSI, such as Mesa (ANV, RADV, NVK, lavapipe) or the NVIDIA proprietary driver. Native Wayland is not supported. Editors run through XWayland.

## Get Skia m158

Download the prebuilt archive, which is built on Ubuntu 22.04 with Ganesh, Graphite and Vulkan enabled, and install it into `Dependencies/Build/linux`:

```bash
cd Dependencies && ./download-prebuilt-libs.sh
```

The archive contains only the static libraries and headers. The `Linux Skia Deps` GitHub workflow (`.github/workflows/linux-skia-deps.yml`) builds it with the steps below, then tests it and, when run manually with `upload` checked, attaches it to the `deps-skia-m158` release. To package your own build, run `Dependencies/IGraphics/package-skia-linux.sh`.

### Build from source

`Dependencies/IGraphics/build-skia-linux.sh` builds the pinned `chrome/m158` revision with Ganesh, Graphite and Vulkan enabled. Skia bundles the Vulkan headers and the Vulkan Memory Allocator, so no Vulkan SDK is required. Run it from the iPlug2 root with Ninja, Python 3, Git and development headers for Fontconfig, Expat and FreeType installed:

```bash
Dependencies/IGraphics/build-skia-linux.sh
```

The script installs into `Dependencies/Build/linux`. Set `IPLUG_SKIA_LINUX_DIR` to install somewhere else and pass the same path to CMake. Set `CC` and `CXX` to choose the compiler and `SKIA_JOBS` for the number of parallel jobs (default 3). The script keeps the source tree under `src/skia`, because Graphite requires a client-provided allocator and iPlug2 uses the m158 factory declared in `src/gpu/vk/vulkanmemoryallocator/VulkanMemoryAllocatorPriv.h`. Skia archives built without Graphite and Vulkan (for example by an earlier version of the script) do not work with `IGRAPHICS_VULKAN`. Rebuild them, or download the prebuilt archive.

## Build IPlugEffect

```bash
cmake -S Examples/IPlugEffect -B build/linux-skia-vulkan -G Ninja \
  -DIGRAPHICS_BACKEND=SKIA -DIGRAPHICS_RENDERER=VULKAN
cmake --build build/linux-skia-vulkan --target IPlugEffect-app
```

## Smoke test

Run the following from the repo root, with `SKIA` set to the Skia installation directory:

```bash
SKIA=Dependencies/Build/linux
c++ -std=c++20 -fno-char8_t -O1 -DOS_LINUX -I$SKIA/src/skia -IIGraphics/Platforms \
  Tests/SkiaVulkanLinux.cpp -o build/skia-vulkan-test \
  $SKIA/lib/libskia.a -lX11 -lfontconfig -lexpat -lfreetype -lpthread -ldl
./build/skia-vulkan-test
```

The test creates an X11 window, presents 60 frames across two device lifetimes, resizes the swapchain and checks a pixel read back from both the offscreen surface and the presented window. It fails if Vulkan initialization fails, even when the app could use the CPU fallback. Set `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation` if the validation layer is installed.

To run the test headlessly, start `Xvfb` and use Mesa's lavapipe driver (hardware drivers usually need DRI3, which `Xvfb` lacks):

```bash
Xvfb :99 -screen 0 1280x720x24 &
DISPLAY=:99 VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.x86_64.json ./build/skia-vulkan-test
```

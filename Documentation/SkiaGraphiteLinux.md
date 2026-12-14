# Skia Graphite on Linux

Select `IGRAPHICS_SKIA` and `IGRAPHICS_VULKAN` together. When the editor opens, the renderer loads the system Vulkan loader (`libvulkan.so.1`) at runtime and presents to the editor's X11 window through `VK_KHR_xlib_surface`. If Vulkan initialization fails, Skia draws to a CPU surface and presents it with `XPutImage`, as Skia/CPU does. Check `GetDrawingAPIStr()` after opening the editor to see which path is active. GL3 continues to use Ganesh.

The plug-in does not link against the Vulkan loader, so it still loads on machines without Vulkan. At runtime you need a Vulkan 1.1+ driver with X11 WSI, such as Mesa (ANV, RADV, NVK, lavapipe) or the NVIDIA proprietary driver. Native Wayland is not supported. Editors run through XWayland.

Follow the [Linux installation instructions](BuildingSkiaGraphite.md#linux) for a Vulkan-enabled m158 build. The default installation is `Dependencies/Build/linux`. For a custom location, set `IPLUG_SKIA_LINUX_DIR` when building Skia and pass the same path to CMake.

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
mkdir -p build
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

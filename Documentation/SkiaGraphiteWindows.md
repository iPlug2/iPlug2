# Skia Graphite on Windows

Select `IGRAPHICS_SKIA` and `IGRAPHICS_VULKAN` together. The renderer loads the system Vulkan runtime when the editor opens. If initialization fails, Skia draws to a CPU surface. Check `GetDrawingAPIStr()` after opening the editor to see which path is active. GL3 continues to use Ganesh.

## Build Skia m158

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

## Build IPlugEffect

From PowerShell at the repo root, configure the app with the directory containing `src/skia` and `win/x64/Release`.

```powershell
$skia = "$PWD/build-vulkan/Build"
cmake -S Examples/IPlugEffect -B build-vulkan/app -G "Visual Studio 17 2022" -A x64 -DIGRAPHICS_BACKEND=SKIA -DIGRAPHICS_RENDERER=VULKAN "-DIPLUG_SKIA_WIN_DIR=$skia"
cmake --build build-vulkan/app --config Release --target IPlugEffect-app
```

For Visual Studio projects using `common-win.props`, point `SKIA_PATH` at the matching Skia source tree and add the matching library directory to the linker search path. Replace the existing backend and renderer definitions with `IGRAPHICS_SKIA;IGRAPHICS_VULKAN`.

## Smoke test

With the same PowerShell variable and LLVM on PATH, run the following from the repo root. Set `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation` if the SDK validation layer is installed.

```powershell
clang-cl /nologo /std:c++20 /EHsc /MT /O1 "/I$skia/src/skia" /IIGraphics/Platforms Tests/SkiaVulkanWin.cpp /Fobuild-vulkan/test.obj /Febuild-vulkan/test.exe /link "$skia/win/x64/Release/skia.lib" user32.lib gdi32.lib ole32.lib advapi32.lib usp10.lib fontsub.lib
./build-vulkan/test.exe
```

The test creates a hidden window, presents 60 frames across two device lifetimes, resizes the swapchain and checks a pixel read back from the offscreen surface. It fails if Vulkan initialization fails, even when the app could use the CPU fallback.

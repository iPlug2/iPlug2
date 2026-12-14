# Skia Graphite on Windows

Select `IGRAPHICS_SKIA` and `IGRAPHICS_VULKAN` together. The renderer loads the system Vulkan runtime when the editor opens. If initialization fails, Skia draws to a CPU surface. Check `GetDrawingAPIStr()` after opening the editor to see which path is active. GL3 continues to use Ganesh.

Follow the [Windows build instructions](BuildingSkiaGraphite.md#windows) to prepare a Vulkan-enabled m158 build in `build-vulkan/Build`. The original Windows package lacks Vulkan and the two private allocator headers.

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

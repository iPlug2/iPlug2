# AAX SDK

The AAX SDK is not distributed with iPlug2. Sign up as an AAX developer at [developer.avid.com/audio](https://developer.avid.com/audio), download the SDK from [my.avid.com](https://my.avid.com/products/cppsdk) and extract it here, so that this folder contains `Interfaces`, `Libs`, `CMakeLists.txt` etc.

These instructions were checked with **AAX SDK 2.10.0**.

**NOTE:** the SDK archive contains its own `README.md`, which overwrites this file when you extract it. The rest of the SDK is ignored by git, but this file is tracked, so restore it afterwards and don't commit the SDK's version:

```
git checkout -- Dependencies/IPlug/AAX_SDK/README.md
```

You do not need to build or modify any of the projects in the SDK. iPlug2 builds the SDK's `AAXLibrary` static library from source as part of building your plug-in.

# CMake (macOS and Windows)

Nothing to do. If the SDK is found here, `Scripts/cmake/AAX.cmake` adds it to the build and an `-aax` target is created for each plug-in. If it is not found, the AAX targets are skipped.

To use an SDK in a different location, set `IPLUG2_AAX_SDK_PATH`:

```
cmake -B build -DIPLUG2_AAX_SDK_PATH=/path/to/AAX_SDK
```

# Windows (Visual Studio projects)

Nothing to do. `common-win.props` builds `IPlug/AAX/IPlugAAXLibrary.vcxproj` before linking any AAX plug-in project. That project compiles the SDK's `AAXLibrary` sources with the settings iPlug2 needs (static runtime, x64 and ARM64EC, Debug/Release/Tracer) and writes the library to:

```
Dependencies/IPlug/AAX_SDK/Libs/iPlug2/<Platform>/<Configuration>/AAXLibrary.lib
```

Do not link the library built by the SDK's own `Libs/AAXLibrary/WinBuild/vs/AAXLibrary.sln`. It uses the DLL runtime (`/MD`), which does not match the iPlug2 projects (`/MT`), and it is x64 only.

To use an SDK in a different location, set the `AAX_SDK` MSBuild property or environment variable to its path.

# macOS (Xcode projects)

The iPlug2 Xcode projects reference the SDK's `Libs/AAXLibrary/MacBuild/AAXLibrary.xcodeproj` as a sub-project, so its `AAXLibrary_libcpp` target is built automatically with the AAX target of your plug-in.

This has not been re-checked with SDK 2.10.0. If you get warnings about the library being built for a newer macOS version than your plug-in, set `MACOSX_DEPLOYMENT_TARGET` in the SDK's `Libs/AAXLibrary/MacBuild/AAXLibrary_common.xcconfig` to match the value in iPlug2's `common-mac.xcconfig`.

# Running your plug-in

- Plug-ins are installed to `/Library/Application Support/Avid/Audio/Plug-Ins` (macOS) or `C:\Program Files\Common Files\Avid\Audio\Plug-Ins` (Windows).
- Release builds of Pro Tools only load plug-ins that are digitally signed with the PACE tools. To request access, write to <audiosdk@avid.com>.
- Unsigned plug-ins can be loaded in a Pro Tools developer build, which is available from [my.avid.com](https://my.avid.com/products/cppsdk).

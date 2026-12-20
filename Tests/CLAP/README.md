# Linux CLAP X11 floating editor smoke test

Install the Linux build dependencies for IPlugEffect, the CLAP SDK and
CLAP Helpers (see `Dependencies/IPlug/download-clap-sdks.sh`), Xvfb and
xauth. From the repository root, run the following commands.

```sh
cmake -S Tests/CLAP -B build/x11-floating -DCMAKE_BUILD_TYPE=Release
cmake --build build/x11-floating --target test-clap-x11
(cd build/x11-floating && ctest --output-on-failure)
```

The test target builds IPlugEffect-clap without deploying it. CTest starts
a private Xvfb server without a window manager. To check for intermittent
failures with CTest 3.17 or later, run the following command.

```sh
(cd build/x11-floating && ctest --repeat until-fail:100 --output-on-failure)
```

The test checks the UTF-8 title, transient parent and scaled minimum size.
It verifies that host hide/show and repeated WM closes reuse the same X11
window and timer. Each `WM_DELETE_WINDOW` must send one `closed(false)`
notification and allow another `show()`. The test then destroys the editor
and creates it again with an empty API string.

The test queries support for both null and empty floating APIs. It passes
an empty string to `create()` because CLAP Helpers assigns the API pointer
to a `std::string` before calling the plug-in, which fails for a null pointer.

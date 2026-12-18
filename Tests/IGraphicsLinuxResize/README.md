# X11 host resize regression

This test embeds the real `IGraphicsLinux` editor in an X11 window. The test host
changes the parent without a plug-in-format size callback or a child resize.
It checks that the delegate receives the parent dimensions once and resizes the
child, including for a change on just one axis. It also checks position-only
moves, delayed and coalesced responses to UI size requests, dragging through the
original size, host overrides, reparenting, closing, and disabled host resizing.

The embedding parent is assumed to represent the editor's client area. Hosts
that put other widgets in that window may give the editor too much space.

Run from the iPlug2 root on Linux with the normal X11/NanoVG build dependencies
and a running X11 or XWayland display with GLX support:

```sh
cmake -S Tests/IGraphicsLinuxResize -B build/x11-resize -G Ninja \
  -DIGRAPHICS_BACKEND=NANOVG -DIGRAPHICS_RENDERER=GL3
cmake --build build/x11-resize
ctest --test-dir build/x11-resize --output-on-failure
```

For a headless run, replace the last command with the following. Each case
opens its own X connection. Use `-noreset` to keep Xvfb running between cases.

```sh
xvfb-run -a -s "-screen 0 1600x1200x24 +extension GLX -noreset" \
  ctest --test-dir build/x11-resize --repeat until-fail:100 --output-on-failure
```

No plug-in SDK, DAW, or audio device is needed.

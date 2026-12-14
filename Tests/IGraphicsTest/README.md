# IGraphicsTest
Various test controls to demonstrate/test IGraphics functionality

## Windows rendering benchmark

Build the opt-in `IGraphicsBenchmark` target with the same compiler, build type, and graphics settings on both revisions. The executable runs IGraphicsWin directly, without a DAW or audio engine. The following PowerShell commands start in the repository root and use Visual Studio 2022.

```powershell
$build = Join-Path $PWD 'build/graphics-benchmark'
cmake -S Tests/IGraphicsTest -B $build -G "Visual Studio 17 2022" -A x64 -DIGRAPHICS_BACKEND=D2D -DIPLUG_DEPLOY_PLUGINS=OFF
cmake --build $build --config Release --target IGraphicsBenchmark
$exe = Join-Path $build 'Release/IGraphicsBenchmark.exe'
Push-Location Tests/IGraphicsStressTest/resources
try {
  & $exe 0 3
  & $exe 0 3 labels
  & $exe 0 3 paced
} finally {
  Pop-Location
}
```

For NanoVG, configure another build directory with `-DIGRAPHICS_BACKEND=NANOVG -DIGRAPHICS_RENDERER=GL2`. For a baseline without this target, copy the benchmark source and its CMake block into that checkout, keeping the drawing sources unchanged.

The arguments are the zero-based trial index, seconds per scene, and optional mode. Each process opens a 1024 × 768 window at 1× scale and forces full repaints. The default scenes draw 48 animated dials labelled “Level”, 1,000 arcs, 200 PNGs, and four SVGs. The trial index rotates their order. Run trials 0 through 3 in fresh processes and alternate which executable goes first.

- `labels` compares 48 distinct static labels with 48 numeric values changing every frame.
- `paced` runs the original dial panel on a 60 Hz timer schedule. It requires high-resolution waitable timers.
- On D2D, a new file path in place of the mode captures three phases of each default scene as packed BGRA frames for byte comparisons. The file must not already exist.

CSV columns are backend, trial, scene, frames, elapsed seconds, FPS, mean working set in MiB, and mean private commit in MiB. Timing counts completed paint calls including the return from presentation. Monitor refresh can be much lower. The default and label scenes warm up for 0.75 seconds, and paced runs warm up for 60 frames. Process memory is sampled about every 100 ms. Working set includes shared resident pages. Private commit can include nonresident pages. GPU VRAM is outside these measurements.

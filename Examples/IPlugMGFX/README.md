# IPlugMGFX
A filter, drive and delay effect with an MGFX GUI, instead of IGraphics

- `MGFX.xcframework` is too big for this repo. Build it with `scripts/build-xcframework.sh` in the MGFX repo, and put it in this folder
- macOS (arm64) and iOS only, since it links that framework. The Windows and web projects are not supported
- `MGFXEditorDelegate`, in `IPlug/Extras/MGFX`, hosts an MGFX widget tree in a native view and links it to the plug-in's parameters. It scales the UI when the window is resized
- `ShowcaseUI.h` has the widgets, including custom ones: knobs, tabs, meters and a draggable filter display
- `ShowcaseScene.h` draws the spectrum landscape and the glass panels with WebGPU, as an MGFX post-processing effect
- `ShowcaseDSP.h` has the audio processing. Choose "Demo synth" in the header to see the UI move without any input

`ISender`s carry the spectrum, scope and level data from the audio thread to the UI, via `SendControlMsgFromDelegate()`

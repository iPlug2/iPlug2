# Built-in control coverage

What each stock control exposes by default, and what to do about it. This is the same data `scripts/audit_a11y.py` uses. Keep both in sync if the framework changes. To confirm a row, grep `mAccessibleRole` and `GetAccessibleNodes` in `IGraphics/`.

Status key: **ok** works as is (just check the label) · **fix** exposed but wrong · **hidden** role None by default · **internal** framework plumbing, leave alone.

## Interactive controls

| Control | Status | Default exposure | Action |
|---|---|---|---|
| IVKnobControl, ISVGKnobControl, IBKnobControl, IBKnobRotaterControl | ok | Slider | label from IV label, else param name. Bitmap/SVG knobs without a param need `SetAccessibleLabel` |
| IVSliderControl, ISVGSliderControl, IBSliderControl, IWheelControl | ok | Slider | as above |
| IVButtonControl, ISVGButtonControl, IBButtonControl | ok | Button | IV buttons fall back to their value string. SVG/bitmap buttons have no text, so give them a label |
| IVSwitchControl, IVToggleControl, IVSlideSwitchControl, ISVGToggleControl, ISVGSwitchControl, IBSwitchControl | ok | Toggle (2 states) / ComboBox | switches without a param read their state as "1", "2"…, so prefer linking a param |
| IVTabSwitchControl, IVRadioButtonControl | ok | RadioGroup + RadioButton per option | `SetAccessibleRole(EAccessibleRole::TabList)` if it switches pages |
| IVMenuButtonControl | ok | ComboBox | |
| IVRangeSliderControl, IVMultiSliderControl | ok | Group + Slider per track | track names, else param names, else "Label 1…" |
| IVMultiToggleControl | review | Group + Slider per step (0–1, 1% steps) | exposed as sliders, not toggles. Explain to the user; a proper fix needs an override |
| IVXYPadControl | ok | Group + X/Y Sliders | |
| IVNumberBoxControl | ok | Slider (inner parts hidden) | |
| ICaptionControl | **fix** | Label whose label is the *value text* | `->SetAccessibleRole(EAccessibleRole::ComboBox)->SetAccessibleLabel("Name")` for enum/menu params, or Slider for continuous ones. The label must be set explicitly, because `ITextControl` would otherwise use the displayed string |
| ITextToggleControl | **fix** | Label "ON"/"OFF" | `->SetAccessibleRole(EAccessibleRole::Toggle)->SetAccessibleLabel("Name")` |
| IURLControl | **fix** | Label | `->SetAccessibleRole(EAccessibleRole::Button)` (Click opens the URL). The text is fine as the label |
| IEditableTextControl | **fix** | Label | `->SetAccessibleRole(EAccessibleRole::TextInput)->SetAccessibleLabel("Name")`. Click opens platform text entry |
| IVColorSwatchControl | hidden | None | if users can pick colours: `SetAccessibleRole(EAccessibleRole::Button)` + label per swatch purpose |
| IVKeyboardControl | hidden | None (known limitation) | tell the user. Mention that QWERTY/MIDI input is the accessible path |
| IVBakedPresetManagerControl, IVDiskPresetManagerControl | partial | container, None; child buttons exposed | check that the child buttons have meaningful labels |
| IVTabbedPagesControl / IVTabPage | partial | None; the visible page's children are exposed | no tab list is exposed. Consider driving pages from an IVTabSwitchControl with TabList role |
| ILambdaControl | hidden | None | if interactive: `SetAccessibleRole(...)` + label |
| PlaceHolder | n/a | Label | development only |

## Display-only controls

| Control | Status | Default | Action |
|---|---|---|---|
| ITextControl, IVLabelControl, IBTextControl, IRTTextControl, IMultiLineTextControl | ok | Label (text = label) | hide (`None`) when it only repeats an adjacent control's name; keep headings and information |
| IVGroupControl | ok | Group | nests its children |
| IVMeterControl, IVPeakAvgMeterControl, IVLEDMeterControl | ok | Meter, no value | label it ("Output level") |
| IBMeterControl | hidden | None | `SetAccessibleRole(EAccessibleRole::Meter)` + label if useful |
| ILEDControl | hidden | None | usually fine. If it signals state (clip, active), consider Meter/Label with a label |
| IVScopeControl, IVDisplayControl, IVPlotControl, IVSpectrumAnalyzerControl, IVBarGraphSpectrumAnalyzerControl | hidden | None | fine to leave hidden, or `SetAccessibleRole(EAccessibleRole::Image)` + a label describing it |
| IBitmapControl, ISVGControl, IPanelControl, IVPanelControl | hidden | None | decorative: leave hidden. A logo might become Image with the product name |
| IShaderControl | hidden | None | decorative |

## Internal / not applicable

IPopupMenuControl (exposed as a Menu of MenuItem nodes while it is open, with keyboard support: nothing to do), IColorPickerControl (exposed as a Group of Saturation/Brightness/Hue/Opacity sliders and a Hex text input while it is open, with keyboard support: nothing to do), ITextEntryControl (contents not exposed: a known limitation), IBubbleControl, ICornerResizerControl, IFPSDisplayControl, IAboutBoxControl.

IWebViewControl and IPlatformViewControl host native views that have their own platform accessibility, and the IGraphics layer doesn't describe them.

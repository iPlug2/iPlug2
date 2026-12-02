---
name: igraphics-accessibility
description: Add or audit accessibility (screen reader and keyboard navigation) support for IGraphics UIs and IControls in iPlug2, using the AccessKit-based layer (IGRAPHICS_ACCESSKIT, GetAccessibleNodes, OnAccessibleAction, SetAccessibleRole, SetAccessibleLabel, EAccessibleRole, IAccessibleNode, EnableKeyboardNavigation, SetKeyboardFocus). Use this skill whenever the user mentions accessibility, a11y, VoiceOver, Narrator, NVDA, JAWS, screen readers, blind or low-vision users, keyboard navigation, tab focus, focus rings, or AccessKit in an iPlug2 / IGraphics context — including making a plugin UI or a custom control "accessible", checking which controls a screen reader can see, enabling IGRAPHICS_ACCESSKIT in a CMake/Xcode/Visual Studio build, or fixing a control that VoiceOver reads wrongly or skips.
---

# IGraphics accessibility

IGraphics exposes controls to assistive technology (VoiceOver on macOS; Narrator, NVDA, JAWS on Windows) through AccessKit, and adds keyboard navigation (Tab/arrows/space). It is opt-in (`IGRAPHICS_ACCESSKIT`) and only works on macOS and Windows. The user-facing docs are in `Documentation/accessibility.md`.

The model is simple: every frame where controls are dirty, IGraphics asks each visible control for a list of `IAccessibleNode`s via `IControl::GetAccessibleNodes()`. It sends only the nodes that changed to the platform. Actions from the screen reader or keyboard come back on the UI thread as `IControl::OnAccessibleAction()`. So making a UI accessible comes down to making sure each meaningful control describes itself correctly and responds to actions.

## Workflow

Depending on the request, do some or all of these steps:

1. **Enable it in the build** (if not already) — see "Enabling" below.
2. **Audit the layout** — run the audit script on the plugin's source to find controls that are hidden, mislabelled or wrongly classified:
   ```bash
   python3 .claude/skills/igraphics-accessibility/scripts/audit_a11y.py Examples/MyPlugin/MyPlugin.cpp [more .h/.cpp files]
   ```
   It knows the default role of every built-in control and flags custom `IControl` subclasses that don't describe themselves. It reads source text, so treat its output as a checklist to confirm, not as the final word.
3. **Fix built-in controls** with `SetAccessibleRole()` / `SetAccessibleLabel()` at the attach site (see "Quick fixes").
4. **Fix custom controls** by setting a role in the constructor, or by overriding `GetAccessibleNodes()` / `OnAccessibleAction()` (see "Custom controls").
5. **Check keyboard navigation**: focus order, controls that swallow keys, focus ring colour.
6. **Verify** with the platform tools (see "Verifying"). Build the standalone app target first, because it is quickest to test.

Keep changes in the plugin's own code unless the user asks to improve the framework's built-in controls. When the fix belongs in a built-in control (e.g. `IVKeyboardControl` should be exposed), say so, and only edit `IGraphics/` if asked.

## Enabling

```bash
./Dependencies/IGraphics/download-accesskit.sh   # once; fetches prebuilt static libs to Dependencies/Build/accesskit
```

| Build system | What to change |
|---|---|
| CMake | Configure with `-DIGRAPHICS_ACCESSKIT=ON` (fails with a clear message if the libs weren't downloaded) |
| Xcode | In `config/MyPlugin-mac.xcconfig`: add `IGRAPHICS_ACCESSKIT` to `EXTRA_ALL_DEFS` and `$(ACCESSKIT_LNK_FLAGS)` to `EXTRA_LNK_FLAGS` |
| Visual Studio | In `config/MyPlugin-win.props`: add `IGRAPHICS_ACCESSKIT` to `EXTRA_ALL_DEFS` (the lib is linked automatically via `common-win.props`) |

No source files need adding: `IGraphicsAccessibility.cpp` is included from `IGraphics.cpp` when the macro is defined. iOS, Linux and Web are not supported, so leave the define out of those configs. The static library adds several MB per binary, which is a reasonable thing to mention to the user.

Keyboard navigation doesn't need AccessKit. It's on by default only when `IGRAPHICS_ACCESSKIT` is defined. Call `pGraphics->EnableKeyboardNavigation(true/false)` in the layout function to override that.

## What the base classes already do

Most stock controls need nothing. In summary:

| Base class / control | Role | Notes |
|---|---|---|
| `IKnobControlBase`, `ISliderControlBase` (IV/ISVG/IB knobs & sliders, `IWheelControl`) | Slider | value/min/max/step and display text come from the param |
| `IButtonControlBase` | Button | Click synthesises a mouse down/up at the centre |
| `ISwitchControlBase` | Toggle if 2 states, else ComboBox | arrows step through states |
| `IVTabSwitchControl`, `IVRadioButtonControl` | RadioGroup with RadioButton children | set `TabList` role to get Tab children |
| `IVMenuButtonControl` | ComboBox | Click opens the menu |
| `IVRangeSliderControl`, `IVMultiSliderControl`, `IVXYPadControl` | Group with one Slider child per value | |
| `IVNumberBoxControl` | Slider | inner label and +/- buttons hidden |
| `IVMeterControl` family | Meter | no value exposed |
| `ITextControl`, `IVLabelControl` | Label | label is the displayed text |
| `IVGroupControl` | Group | children nest under it |
| Anything deriving straight from `IControl` | **None (hidden)** | includes all custom controls |

`references/control-coverage.md` has the full per-control list, including the controls that are exposed *wrongly* (`ICaptionControl`, `ITextToggleControl`, `IURLControl`, `IEditableTextControl`) and the ones that are hidden.

**Label resolution order**: `SetAccessibleLabel()` → IVControl label (`IVectorBase::GetLabelStr()`) → linked param's name → (buttons only) IVControl value string → tooltip. The tooltip becomes the node's description when it isn't already the label. So a knob linked to a param named "Gain" reads "Gain, -6.0 dB, slider" with no extra code. A knob with an empty label and no param reads as an anonymous slider. Those are worth fixing.

## Quick fixes at the attach site

`SetAccessibleRole()` and `SetAccessibleLabel()` return `IControl*`, so they chain off `AttachControl()`:

```cpp
// Unlabelled bitmap knob with no param name worth reading
pGraphics->AttachControl(new IBKnobControl(b, knobBitmap, kParamCutoff))
  ->SetAccessibleLabel("Filter cutoff");

// Custom-drawn control with a single param: just give it a role
pGraphics->AttachControl(new MyDial(b, kParamDrive))
  ->SetAccessibleRole(EAccessibleRole::Slider);

// ICaptionControl reads its value text as a label by default: make it a combo box and name it
pGraphics->AttachControl(new ICaptionControl(b, kParamMode, text, bg))
  ->SetAccessibleRole(EAccessibleRole::ComboBox)
  ->SetAccessibleLabel("Mode");

// Decorative or duplicate controls: hide them
pGraphics->AttachControl(new IVLabelControl(b, "GAIN"))->SetAccessibleRole(EAccessibleRole::None);
```

Things to keep in mind:
- **Hide redundant text.** If a visible caption "CUTOFF" sits next to a knob that already reads "Cutoff", hide the caption. Otherwise screen reader users hear everything twice. Keep section headings, or better, group the section with `IVGroupControl`.
- **Don't hide things that carry information** (e.g. a read-only value display that is the only place a value appears).
- `ISwitchControlBase` re-derives Toggle/ComboBox in `OnInit()` from the number of states. A role you set to something else (e.g. Button) survives.
- An interactive role only makes a control focusable if the control receives the mouse. Plain `ITextControl`/`IVLabelControl` set `mIgnoreMouse = true`, so giving one a Button role won't put it in the Tab order.
- Labels should be short, human words ("Filter cutoff"), not param IDs or ALL-CAPS panel text. The value text and role are read out separately, so don't put "knob" or the value in the label.

## Custom controls

Pick the lightest option that describes the control honestly:

1. **Single value, behaves like a slider/button/toggle** → set `mAccessibleRole` in the constructor. The default `GetAccessibleNodes()` and `OnAccessibleAction()` handle value, stepping, Home/End and click.
2. **Several values** → override `GetAccessibleNodes()` and add nodes in the order `[parent, value 0, value 1, …]`. The default `OnAccessibleAction()` maps `nodeIdx` to `valIdx = nodeIdx - 1`, so increment, decrement and set-value then work without overriding it. Give each child its own `bounds` so the VoiceOver cursor and focus ring land on the right part.
3. **State that isn't a control value** (internal selection, non-normalised ranges, a list of items, a click that shouldn't land at the centre) → override both methods.

```cpp
// Option 1
MyDial(const IRECT& b, int paramIdx) : IControl(b, paramIdx) { mAccessibleRole = EAccessibleRole::Slider; }

// Option 2: ADSR-style control linked to 4 params
void GetAccessibleNodes(IAccessibleNodeList& nodes) override
{
  if (mAccessibleRole == EAccessibleRole::None) return; // respect SetAccessibleRole(None)
  nodes.emplace_back();
  InitAccessibleNode(nodes.back(), EAccessibleRole::Group);       // parent: label from SetAccessibleLabel/tooltip
  for (int v = 0; v < NVals(); v++)
  {
    nodes.emplace_back();
    IAccessibleNode& node = nodes.back();
    InitAccessibleNode(node, EAccessibleRole::Slider, v);         // label, value, range, step from the param
    node.bounds = GetHandleBounds(v);
  }
}
```

`InitAccessibleNode(node, role, valIdx)` fills label, description, bounds (whole control), disabled, focusable, and for Slider/Toggle/ComboBox the value fields from the linked param (or a 0–1 percentage if there is none). Override fields after calling it. Use the protected helpers `StepValueFromUserInput(valIdx, nSteps)` and `SetNonNormalizedValueFromUserInput(valIdx, value)` in your own `OnAccessibleAction()`. They wrap the change in Begin/EndInformHostOfParamChangeFromUI, so host automation records it as a gesture.

Read `references/custom-controls.md` for complete worked examples (multi-value, non-param state, list/selection controls, custom click, containers) and the `IAccessibleNode` field semantics. Read it before writing any non-trivial override.

## Keyboard navigation

| Key | Effect on the focused node |
|---|---|
| Tab / Shift+Tab | next / previous focusable node, in control attach order |
| Up/Right, Down/Left | Increment/Decrement for Slider; for RadioGroup/TabList/ComboBox Down/Right = next option |
| Page Up / Page Down | ±10 steps (Slider only) |
| Home / End | SetValue to node.min / node.max (any node with `hasNumericValue`) |
| Space / Return | Click (not for RadioGroup/TabList) |
| Escape | clear focus |

- **Focus order = attach order.** If Tab jumps around the window, reorder the `AttachControl` calls to read left-to-right, top-to-bottom. Don't fight it any other way.
- A node is focusable if its role is interactive (Button, Toggle, Slider, ComboBox, RadioButton, Tab, TextInput), and the control isn't disabled or `mIgnoreMouse`. Set `node.focusable` yourself for a group that should take focus as a unit, as `IVTabSwitchControl` does.
- **The focused control's `OnKeyDown()` is called first**, at its centre. A custom `OnKeyDown()` that returns `true` for keys it doesn't use will break arrow/space handling. Return `false` for anything you don't handle.
- Clicking a control gives it focus without showing the ring. The ring appears on the first navigation key. Change its colour with `pGraphics->SetFocusRingColor(...)` to fit the UI's theme.
- Whether Tab/arrows reach the plugin at all depends on the host. Test in the standalone app first.
- **Overlays** (preset browsers, dialogs, about boxes that cover the UI): call `pGraphics->SetModalControl(pOverlay)` when shown and `SetModalControl(nullptr)` when dismissed, so Tab and the screen reader stay inside it. Move the focus into it on show and restore the previous focus on dismiss. A control whose `OnKeyDown()` treats every printable key as typing (e.g. type-to-search) must return `false` for Space/Return when a button inside the overlay has the keyboard focus, or those buttons can't be pressed.
- Collapsible section headers: set `node.expanded` (0/1) on the header's Button node.

## Keeping the tree up to date

The tree is rebuilt only on frames where some control is dirty, and hidden controls (`Hide(true)`) are skipped. So if a custom control's accessible info changes, call `SetDirty(false)` when it does. Examples: a selection, a label set at runtime, a mode that changes which nodes exist. Otherwise the screen reader keeps the stale description. Anything that runs in `GetAccessibleNodes()` runs often, so keep it cheap and allocation-light: no file I/O, no heavy string formatting.

## Verifying

- **macOS**: Accessibility Inspector (Xcode → Open Developer Tool) to inspect roles, labels and values without a screen reader. Then VoiceOver (Cmd+F5): VO = Ctrl+Option, VO+arrows to move, VO+Space to press, VO+Shift+Down to interact with a group.
- **Windows**: Accessibility Insights for Windows or `Inspect.exe` (Windows SDK) for the UIA tree. Then Narrator (Win+Ctrl+Enter) or NVDA.
- Check that every interactive control has a sensible label, that values read with units, that Tab order is logical, and that changes from the screen reader show up in the host's automation.
- In Debug standalone builds, the screenshot skill can confirm the focus ring renders.

Mention the current limitations when relevant: no Linux/iOS/Web; the IGraphics-drawn `ITextEntryControl` isn't exposed (platform text entry is; menus are exposed either way, see `IPopupMenuControl`); meters have no value; `IVKeyboardControl` isn't exposed.

## Key source files

| What | Where |
|---|---|
| `EAccessibleRole`, `EAccessibleAction`, `IAccessibleNode` | `IGraphics/IGraphicsStructs.h` |
| `IControl` accessibility API and default impl | `IGraphics/IControl.h`, `IGraphics/IControl.cpp` (`InitAccessibleNode`, `OnAccessibleAction`) |
| Keyboard navigation, focus ring | `IGraphics/IGraphics.cpp` (`OnKeyboardNavigation`, `MoveKeyboardFocus`) |
| Tree building, AccessKit bridge | `IGraphics/IGraphicsAccessibility.cpp` |
| Reference for nested nodes (`IAccessibleNode::parent`), handling `EAccessibleAction::Focus`, and a modal that manages its own focus | `IGraphics/Controls/IPopupMenuControl.cpp` |
| Reference multi-part controls | `IVTabSwitchControl`, `IVXYPadControl`, `IVMenuButtonControl` in `IGraphics/Controls/IControls.cpp`; `IVNumberBoxControl.h`; `IVTrackControlBase` in `IControl.h` |

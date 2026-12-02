# Accessible custom controls: worked examples

Contents
1. IAccessibleNode fields
2. How actions arrive
3. Single-value control (role only)
4. Multi-value control (nodes only)
5. Control with internal, non-parameter state
6. List / selection control
7. Custom Click behaviour
8. Containers and child controls
9. Checklist

## 1. IAccessibleNode fields

Defined in `IGraphics/IGraphicsStructs.h`. `InitAccessibleNode()` fills most of them. Set the rest yourself.

| Field | Meaning |
|---|---|
| `role` | `EAccessibleRole`: None, Group, Label, Button, Toggle, Slider, ComboBox, RadioGroup, RadioButton, TabList, Tab, Meter, Image, TextInput, Menu, MenuItem |
| `label` | Name read first, e.g. "Cutoff". Not the value, not the role |
| `valueText` | Value as spoken, e.g. "1.2 kHz". For Slider/ComboBox with a param, `InitAccessibleNode` uses the param display text plus its unit label |
| `description` | Extra hint (tooltip by default when it differs from the label) |
| `bounds` | Rect in IGraphics coordinates (same space as `GetRECT()`). Drives VoiceOver's cursor and the focus ring (the ring is clipped to the control's RECT) |
| `hasNumericValue`, `value`, `min`, `max`, `step` | Numeric value in **the node's own units**: the param's real units if linked, else 0–1. `SetValue` actions arrive in the same units, and Home/End send `min`/`max` |
| `toggled` | -1 not toggleable, 0 off, 1 on |
| `selected` | For RadioButton / Tab children |
| `disabled` | Greyed out. Disabled nodes aren't focusable |
| `focusable` | Takes keyboard focus. Defaults to "interactive role and not disabled and not `mIgnoreMouse`" |
| `parent` | For nodes after the first: the index of the node it is a child of, which must come earlier in the list. Defaults to 0 (the control's own node). Use it for deeper trees, e.g. a sub-menu under a menu item (see `IPopupMenuControl::GetAccessibleNodes`) |

Node 0 describes the control itself, and nodes 1..n become its children in the tree. If node 0's role is `None` or the list is empty, the control and all its nodes are hidden. Child *controls* (via `IContainerBase`) are separate: they nest under the closest exposed ancestor control, not under your extra nodes.

## 2. How actions arrive

`bool OnAccessibleAction(EAccessibleAction action, int nodeIdx, double value)` runs on the UI thread. That's true both for keyboard navigation and for screen reader requests, which are queued and processed at the start of the next frame. Return `true` if you handled it.

| Action | `value` means | Sent by |
|---|---|---|
| `Click` | unused | Space/Return, VO+Space, UIA Invoke/Toggle |
| `Increment` / `Decrement` | number of steps (1, or 10 for PgUp/PgDn) | arrows, VO+Up/Down, UIA RangeValue |
| `SetValue` | new value in node units | Home/End, UIA SetValue |
| `Focus` | unused | AT moving focus. Return `false` (the default) and IGraphics moves the keyboard focus to the node. Return `true` if the control keeps track of the focus within itself and has moved it (see `IPopupMenuControl`) |

The default implementation:
- maps `nodeIdx` to `valIdx = max(0, nodeIdx - 1)`, and rejects it if that's `>= NVals()`;
- Increment/Decrement step the value by the param's step if it's stepped, otherwise by 1% of the normalised range;
- SetValue converts from param units to normalised (or clips 0–1);
- Click synthesises `OnMouseDown`+`OnMouseUp` at the control's centre (but not for Slider role), wrapped in Begin/EndInformHostOfParamChangeFromUI for every linked param.

## 3. Single-value control (role only)

A custom-drawn control linked to one param that behaves like a knob, fader or toggle:

```cpp
class MyDial : public IControl
{
public:
  MyDial(const IRECT& bounds, int paramIdx)
  : IControl(bounds, paramIdx)
  {
    mAccessibleRole = EAccessibleRole::Slider; // or Toggle / Button / ComboBox
  }
  // Draw, OnMouseDrag etc. unchanged
};
```

That's it. Label = param name, value text = param display + unit, arrows step it, Home/End jump to min/max. If the control isn't linked to a param, also give it a label (constructor arg → `mAccessibleLabel.Set(...)`, or `SetAccessibleLabel` at the attach site). Without a param the value text reads as a percentage. If that's wrong for the control, override `GetAccessibleNodes()` and set `valueText`.

If the control should be a slider but derives from `IKnobControlBase`/`ISliderControlBase`, it already is one: inherit from those when you can.

## 4. Multi-value control (nodes only)

Example: an envelope editor linked to Attack, Decay, Sustain and Release params, with a draggable handle per value.

```cpp
class EnvelopeControl : public IControl
{
public:
  EnvelopeControl(const IRECT& bounds, const std::initializer_list<int>& params)
  : IControl(bounds, params)
  {
    mAccessibleRole = EAccessibleRole::Group;
    mAccessibleLabel.Set("Amp envelope");
  }

  void GetAccessibleNodes(IAccessibleNodeList& nodes) override
  {
    if (mAccessibleRole == EAccessibleRole::None)
      return;

    nodes.emplace_back();
    InitAccessibleNode(nodes.back(), mAccessibleRole); // node 0: the group

    for (int v = 0; v < NVals(); v++)
    {
      nodes.emplace_back();
      IAccessibleNode& node = nodes.back();
      InitAccessibleNode(node, EAccessibleRole::Slider, v); // label/value/range/step from param v
      node.bounds = GetHandleRect(v).GetPadded(4.f);        // where the user would touch it
    }
  }
  // No OnAccessibleAction override needed: node v+1 ↔ value v
};
```

Notes:
- `InitAccessibleNode(..., valIdx)` uses `mAccessibleLabel` for the label if it is set. With a group label set, override each child's label: `node.label.Set(GetParam(v)->GetName());` (see `IVXYPadControl::GetAccessibleNodes`). Otherwise every child is called "Amp envelope".
- Keep node order stable, and keep it matching the value indices. If the order must differ from the value order, override `OnAccessibleAction()` and translate `nodeIdx` yourself.
- Each child Slider is focusable, so Tab visits each handle in turn. That's usually what you want.

## 5. Control with internal, non-parameter state

Example: a zoom control whose value lives in a member (`mZoom`, 1–16×), not in `GetValue()`.

```cpp
void GetAccessibleNodes(IAccessibleNodeList& nodes) override
{
  if (mAccessibleRole == EAccessibleRole::None)
    return;

  nodes.emplace_back();
  IAccessibleNode& node = nodes.back();
  InitAccessibleNode(node, EAccessibleRole::Slider);
  node.hasNumericValue = true;
  node.min = 1.;
  node.max = 16.;
  node.step = 1.;
  node.value = mZoom;
  node.valueText.SetFormatted(16, "%gx", mZoom);
}

bool OnAccessibleAction(EAccessibleAction action, int nodeIdx, double value) override
{
  if (IsDisabled())
    return false;

  const int nSteps = std::max(1, static_cast<int>(std::round(value)));

  switch (action)
  {
    case EAccessibleAction::Increment: SetZoom(mZoom + nSteps); return true;
    case EAccessibleAction::Decrement: SetZoom(mZoom - nSteps); return true;
    case EAccessibleAction::SetValue:  SetZoom(value);          return true;
    default: return false;
  }
}

void SetZoom(double z) { mZoom = Clip(z, 1., 16.); SetDirty(false); } // SetDirty so the tree refreshes
```

If the state *is* tied to a param but stored in real units (like `IVNumberBoxControl::mRealValue`), wrap the change in `GetDelegate()->BeginInformHostOfParamChangeFromUI(paramIdx)` / `End...`, as `IVNumberBoxControl::OnAccessibleAction` does. That way the host records the edit as a gesture.

## 6. List / selection control

Example: a sample browser listing N items with one selected (not a param). Model it as a RadioGroup the user moves through with arrows, with one RadioButton per visible item. Compare `IVTabSwitchControl::GetAccessibleNodes`.

```cpp
void GetAccessibleNodes(IAccessibleNodeList& nodes) override
{
  if (mAccessibleRole == EAccessibleRole::None)
    return;

  nodes.emplace_back();
  IAccessibleNode& group = nodes.back();
  InitAccessibleNode(group, EAccessibleRole::RadioGroup);
  group.focusable = !IsDisabled();                 // the list takes focus as one stop
  if (mSelected >= 0) group.valueText.Set(mItems.Get(mSelected)->Get());

  for (int i = 0; i < mItems.GetSize(); i++)
  {
    nodes.emplace_back();
    IAccessibleNode& item = nodes.back();
    item.role = EAccessibleRole::RadioButton;      // not focusable by itself: arrows move the selection
    item.label.Set(mItems.Get(i)->Get());
    item.bounds = GetRowRect(i);
    item.selected = i == mSelected;
    item.disabled = IsDisabled();
  }
}

bool OnAccessibleAction(EAccessibleAction action, int nodeIdx, double value) override
{
  if (IsDisabled() || mItems.GetSize() == 0)
    return false;

  const int nSteps = std::max(1, static_cast<int>(std::round(value)));

  switch (action)
  {
    case EAccessibleAction::Click:     if (nodeIdx < 1) return false; Select(nodeIdx - 1); return true;
    case EAccessibleAction::Increment: Select(std::min(mSelected + nSteps, mItems.GetSize() - 1)); return true;
    case EAccessibleAction::Decrement: Select(std::max(mSelected - nSteps, 0)); return true;
    default: return false;
  }
}
```

`Select()` must call `SetDirty(...)` (pass `true` if it should trigger the action function). For long lists, consider exposing only the visible rows. Every node is rebuilt on every dirty frame.

## 7. Custom Click behaviour

The default Click presses the mouse at the control's centre. Override Click when that point does the wrong thing (a split button, a control whose centre is empty, a drag-only control) or when you'd rather call the action directly:

```cpp
bool OnAccessibleAction(EAccessibleAction action, int nodeIdx, double value) override
{
  if (action == EAccessibleAction::Click && !IsDisabled())
  {
    if (auto func = GetActionFunction())
      func(this);
    return true;
  }
  return IControl::OnAccessibleAction(action, nodeIdx, value);
}
```

For a control that opens a menu or text entry, call the same code the mouse path uses (e.g. `PromptUserInput(bounds)`, as `IVMenuButtonControl` does) and set the role to ComboBox.

## 8. Containers and child controls

`IContainerBase` has role None by default, so its children are exposed directly under the window. Give the container a role to nest them:

- **Group**: `mAccessibleRole = EAccessibleRole::Group;` plus a label. Children appear inside it (VoiceOver: VO+Shift+Down to enter). Good for panels and sections. `IVGroupControl` does this.
- **Present the container as one control** (e.g. a number box made of a label and +/- buttons): give the container the real role and value, and call `child->SetAccessibleRole(EAccessibleRole::None)` on the parts in `OnAttached`/the attach func. Then the screen reader sees one slider rather than three loose pieces. See `IVNumberBoxControl` and `IVMenuButtonControl`.

The tree follows `GetParent()`, so this only applies to children added with `AddChildControl`. Controls that merely sit on top of a panel are siblings, not children.

## 9. Checklist

- [ ] First line of `GetAccessibleNodes()` returns if `mAccessibleRole == EAccessibleRole::None`, so `SetAccessibleRole(None)` still hides it
- [ ] Node 0 is the control itself, and its role isn't None
- [ ] Every interactive node has a short human label
- [ ] Numeric nodes set `hasNumericValue`, `min`, `max`, `step` and `value` in matching units, plus readable `valueText`
- [ ] Child nodes have their own `bounds`
- [ ] `OnAccessibleAction()` returns `false` when disabled or for actions it ignores, and falls back to the base class for the rest
- [ ] Param changes go through `SetValueFromUserInput`/the helpers, or are wrapped in Begin/EndInformHostOfParamChangeFromUI
- [ ] State changes that affect nodes call `SetDirty(false)`
- [ ] `OnKeyDown()` returns `false` for keys the control doesn't use

#!/usr/bin/env python3
"""Audit iPlug2 IGraphics source for accessibility coverage.

Usage:
  audit_a11y.py <file-or-dir> [...]   (dirs are scanned for .cpp/.h/.hpp/.mm)

Reports:
  1. Every control created inside AttachControl(...) / AddChildControl(...),
     with its default accessibility status and whether the attach statement
     already sets a role or label.
  2. Custom control classes defined in the scanned files, and whether they
     describe themselves (set mAccessibleRole or override GetAccessibleNodes).

This is a text scan, not a compiler: treat the output as a checklist to confirm.
"""
import os
import re
import sys

# class -> (status, default exposure, hint). Keep in sync with references/control-coverage.md
KNOWN = {}

def _add(names, status, exposure, hint=""):
  for n in names.split():
    KNOWN[n] = (status, exposure, hint)

_add("IVKnobControl ISVGKnobControl IBKnobControl IBKnobRotaterControl", "ok", "Slider",
     "label = IV label, else param name; label it if neither is meaningful")
_add("IVSliderControl ISVGSliderControl IBSliderControl IWheelControl", "ok", "Slider",
     "label = IV label, else param name")
_add("IVButtonControl", "ok", "Button", "label = IV label, else value string")
_add("ISVGButtonControl IBButtonControl", "ok", "Button", "no text: needs SetAccessibleLabel unless it has a tooltip")
_add("IVSwitchControl IVToggleControl IVSlideSwitchControl ISVGToggleControl ISVGSwitchControl IBSwitchControl",
     "ok", "Toggle/ComboBox", "without a param, needs a label")
_add("IVTabSwitchControl IVRadioButtonControl", "ok", "RadioGroup", "use TabList role if it switches pages")
_add("IVMenuButtonControl IVRangeSliderControl IVXYPadControl IVNumberBoxControl IVMultiSliderControl", "ok", "per-part nodes", "")
_add("IVMultiToggleControl", "review", "Group of Sliders", "steps exposed as 0-1 sliders, not toggles")
_add("ICaptionControl", "fix", "Label (reads value text)",
     "->SetAccessibleRole(EAccessibleRole::ComboBox or Slider)->SetAccessibleLabel(\"...\")")
_add("ITextToggleControl", "fix", "Label (reads ON/OFF)",
     "->SetAccessibleRole(EAccessibleRole::Toggle)->SetAccessibleLabel(\"...\")")
_add("IURLControl", "fix", "Label", "->SetAccessibleRole(EAccessibleRole::Button)")
_add("IEditableTextControl", "fix", "Label", "->SetAccessibleRole(EAccessibleRole::TextInput)->SetAccessibleLabel(\"...\")")
_add("ITextControl IVLabelControl IBTextControl IRTTextControl IMultiLineTextControl", "ok", "Label",
     "hide with None if it just repeats a neighbouring control's name")
_add("IVGroupControl", "ok", "Group", "")
_add("IVMeterControl IVPeakAvgMeterControl IVLEDMeterControl", "ok", "Meter (no value)", "give it a label")
_add("IBMeterControl", "hidden", "None", "SetAccessibleRole(EAccessibleRole::Meter) + label if useful")
_add("IVColorSwatchControl ILambdaControl", "hidden", "None", "if interactive: set a role + label")
_add("IColorPickerControl", "hidden", "None", "needs a custom GetAccessibleNodes override")
_add("IVKeyboardControl", "hidden", "None", "known limitation of the framework")
_add("IVBakedPresetManagerControl IVDiskPresetManagerControl", "partial", "children only", "check child button labels")
_add("IVTabbedPagesControl IVTabPage", "partial", "children only", "no tab list exposed")
_add("ILEDControl IVScopeControl IVDisplayControl IVPlotControl IVSpectrumAnalyzerControl IVBarGraphSpectrumAnalyzerControl",
     "hidden", "None", "ok if decorative; else Image/Meter role + label")
_add("IBitmapControl ISVGControl IPanelControl IVPanelControl IShaderControl", "hidden", "None", "decorative: usually fine")
_add("IWebViewControl IPlatformViewControl", "native", "native view", "has its own platform accessibility")
_add("PlaceHolder IAboutBoxControl ICornerResizerControl IFPSDisplayControl IBubbleControl IPopupMenuControl ITextEntryControl",
     "internal", "-", "")

# Base classes a custom control may derive from -> default role it inherits
BASE_ROLES = {
  "IControl": None, "IContainerBase": None,
  "IKnobControlBase": "Slider", "ISliderControlBase": "Slider", "IButtonControlBase": "Button",
  "ISwitchControlBase": "Toggle/ComboBox", "ITextControl": "Label", "IVTrackControlBase": None,
  "IBitmapControl": None, "ISVGControl": None,
}

ATTACH_RE = re.compile(r"\b(AttachControl|AddChildControl)\s*\(")
NEW_RE = re.compile(r"\bnew\s+([A-Za-z_]\w*)")
CLASS_RE = re.compile(r"\b(?:class|struct)\s+([A-Za-z_]\w*)\s*(?:final\s*)?:\s*([^{;]+)\{")
SRC_EXT = (".cpp", ".h", ".hpp", ".mm", ".cc")


def strip_comments(src):
  src = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), src, flags=re.S)
  return re.sub(r"//[^\n]*", "", src)


def statement_from(src, start):
  """Return text from start to the ';' that ends the statement (paren/brace depth 0)."""
  depth = 0
  i = start
  while i < len(src):
    c = src[i]
    if c in "([{":
      depth += 1
    elif c in ")]}":
      depth -= 1
      if depth < 0:
        break
    elif c == ";" and depth == 0:
      return src[start:i + 1]
    i += 1
  return src[start:i]


def rel(path):
  r = os.path.relpath(path)
  return path if r.startswith("..") else r


def gather(paths):
  files = []
  for p in paths:
    if os.path.isdir(p):
      for root, dirs, names in os.walk(p):
        dirs[:] = [d for d in dirs if not d.startswith((".", "build"))]
        files += [os.path.join(root, n) for n in names if n.endswith(SRC_EXT)]
    elif os.path.isfile(p):
      files.append(p)
    else:
      print(f"warning: {p} not found", file=sys.stderr)
  return sorted(set(files))


def main(argv):
  if len(argv) < 2:
    print(__doc__)
    return 1

  files = gather(argv[1:])
  sources = {}
  for f in files:
    with open(f, encoding="utf-8", errors="replace") as fh:
      sources[f] = strip_comments(fh.read())

  # Custom classes defined in the scanned files
  customs = {}
  for f, src in sources.items():
    for m in CLASS_RE.finditer(src):
      name, bases = m.group(1), m.group(2)
      base_names = re.findall(r"(?:public|protected|private)?\s*([A-Za-z_]\w*)(?:\s*<[^>]*>)?", bases)
      base_names = [b for b in base_names if b not in ("public", "protected", "private", "virtual")]
      ctrl_bases = [b for b in base_names if b in BASE_ROLES or b in KNOWN or b.endswith("Control") or b.endswith("ControlBase")]
      if not ctrl_bases:
        continue
      body = statement_from(src, m.end() - 1)
      customs[name] = {
        "file": f, "line": src.count("\n", 0, m.start()) + 1, "bases": ctrl_bases,
        "sets_role": "mAccessibleRole" in body or "SetAccessibleRole" in body,
        "overrides_nodes": "GetAccessibleNodes" in body,
        "overrides_action": "OnAccessibleAction" in body,
        "has_keydown": "OnKeyDown" in body,
      }
  # Out-of-line definitions (MyControl::GetAccessibleNodes in a .cpp)
  for src in sources.values():
    for name, info in customs.items():
      if re.search(rf"\b{name}::GetAccessibleNodes\b", src):
        info["overrides_nodes"] = True
      if re.search(rf"\b{name}::OnAccessibleAction\b", src):
        info["overrides_action"] = True
      if re.search(rf"\b{name}::{name}\s*\([^;{{]*\)[^{{;]*\{{[^}}]*mAccessibleRole", src, re.S):
        info["sets_role"] = True

  def custom_status(name, seen=None):
    seen = seen or set()
    info = customs[name]
    if info["overrides_nodes"] or info["sets_role"]:
      return "custom-ok", "self-described"
    for b in info["bases"]:
      if b in customs and b not in seen:
        return custom_status(b, seen | {name})
      if b in KNOWN:
        return KNOWN[b][0], f"inherits {b}: {KNOWN[b][1]}"
      if BASE_ROLES.get(b):
        return "ok", f"inherits {b}: {BASE_ROLES[b]}"
    return "hidden", "derives from " + ", ".join(info["bases"]) + " without a role"

  print("## Attached controls\n")
  print("| Location | Control | Status | Default | Set here | Hint |")
  print("|---|---|---|---|---|---|")
  counts = {}
  for f, src in sources.items():
    for m in ATTACH_RE.finditer(src):
      stmt = statement_from(src, m.start())
      nm = NEW_RE.search(stmt)
      if not nm:
        continue
      cls = nm.group(1)
      line = src.count("\n", 0, m.start()) + 1
      if cls in customs:
        status, exposure = custom_status(cls)
        hint = "see Custom classes below"
      elif cls in KNOWN:
        status, exposure, hint = KNOWN[cls]
      else:
        status, exposure, hint = "unknown", "?", "not a known built-in: check its base class"
      set_here = []
      if "SetAccessibleRole" in stmt:
        r = re.search(r"SetAccessibleRole\s*\(\s*(?:EAccessibleRole::)?(\w+)", stmt)
        set_here.append("role=" + (r.group(1) if r else "?"))
      if "SetAccessibleLabel" in stmt:
        set_here.append("label")
      if "SetTooltip" in stmt:
        set_here.append("tooltip")
      if any(s != "tooltip" for s in set_here) and status in ("fix", "hidden", "unknown", "review", "partial"):
        status = "addressed?"
      counts[status] = counts.get(status, 0) + 1
      print(f"| {rel(f)}:{line} | {cls} | {status} | {exposure} | {', '.join(set_here) or '-'} | {hint} |")

  if customs:
    print("\n## Custom classes\n")
    print("| Class | Location | Bases | Status | Role/nodes/action/keydown |")
    print("|---|---|---|---|---|")
    for name, info in sorted(customs.items()):
      status, why = custom_status(name)
      flags = "/".join("y" if info[k] else "-" for k in ("sets_role", "overrides_nodes", "overrides_action", "has_keydown"))
      print(f"| {name} | {rel(info['file'])}:{info['line']} | {', '.join(info['bases'])} | {status} ({why}) | {flags} |")
    if any(i["has_keydown"] for i in customs.values()):
      print("\nClasses with OnKeyDown: make sure they return false for keys they don't handle (arrows, space, Tab).")

  print("\n## Summary\n")
  for k in sorted(counts):
    print(f"- {k}: {counts[k]}")
  print("\nStatus: ok = exposed sensibly (check labels) · fix = exposed but wrong · hidden = not exposed · "
        "review/partial = needs judgement · addressed? = role/label set at the attach site, so verify it")
  return 0


if __name__ == "__main__":
  sys.exit(main(sys.argv))

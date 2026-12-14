#include "IPlugControls.h"
#include "IPlug_include_in_plug_src.h"
#include "IPlugPaths.h"
#include "IconsForkAwesome.h"
#include "IconsFontaudio.h"

#if IPLUG_EDITOR
#include "IVBarGraphSpectrumAnalyzerControl.h"
#ifdef IGRAPHICS_SKIA
#include "IShaderControl.h"
#endif

/** Sets a tooltip on a control. A tooltip only shows for the control under the mouse, so the control is made to receive
 * the mouse (labels and panels ignore it by default), and the controls inside a container get the tooltip too */
static void SetTooltipDeep(IControl* pControl, const char* tooltip)
{
  pControl->SetTooltip(tooltip);
  pControl->SetIgnoreMouse(false);

  if (auto* pContainer = pControl->As<IContainerBase>())
  {
    pContainer->ForAllChildrenFunc([tooltip](int, IControl* pChild) {
      SetTooltipDeep(pChild, tooltip);
    });
  }
}

/** An IVTabPage that lays its children out in a grid of cells, each with an optional title.
 * In the build function, call Cell() to start a cell and Add() to put controls in it.
 * Each control is placed by a function that maps the cell's content area to the control's bounds,
 * so the layout is recalculated whenever the page is resized. */
class GridPage : public IVTabPage
{
public:
  using BuildFunc = std::function<void(GridPage& page)>;
  using PlaceFunc = std::function<IRECT(const IRECT& content)>;

  static IRECT Fill(const IRECT& r) { return r; }

  GridPage(int nRows, int nCols, BuildFunc buildFunc)
  : IVTabPage([buildFunc](IVTabPage* pPage, const IRECT&) { buildFunc(*pPage->As<GridPage>()); },
              [](IContainerBase* pPage, const IRECT& r) { pPage->As<GridPage>()->Layout(r); })
  , mNRows(nRows)
  , mNCols(nCols)
  , mOccupied(nRows * nCols, false)
  {
  }

  /** Start a new cell, in the first free position where it fits
   * @param title Drawn at the top of the cell. Pass nullptr for vector controls, which draw their own label
   * @param colSpan, rowSpan How many grid columns and rows the cell covers */
  GridPage& Cell(const char* title = nullptr, int colSpan = 1, int rowSpan = 1)
  {
    for (int i = 0; i < mNRows * mNCols; i++)
    {
      const int row = i / mNCols;
      const int col = i % mNCols;

      if (Fits(row, col, rowSpan, colSpan))
      {
        for (int r = row; r < row + rowSpan; r++)
          for (int c = col; c < col + colSpan; c++)
            mOccupied[r * mNCols + c] = true;

        mCells.push_back({row, col, rowSpan, colSpan, title != nullptr});

        if (title)
          AddItem(new ITextControl(IRECT(), title, IText(12.f)), nullptr, kNoTag, "");

        return *this;
      }
    }

    assert(false && "GridPage: no room for this cell");
    return *this;
  }

  /** Add a control to the current cell
   * @param place Maps the cell's content area to the control's bounds. Defaults to filling the cell */
  IControl* Add(IControl* pControl, PlaceFunc place = Fill, int ctrlTag = kNoTag, const char* group = "")
  {
    assert(mCells.size() && "GridPage: call Cell() before Add()");
    return AddItem(pControl, place, ctrlTag, group);
  }

  void Draw(IGraphics& g) override
  {
    // A card behind each cell. The page is drawn before its children, so the cards are underneath
    for (auto& r : mCellRects)
      g.FillRoundRect(COLOR_BLACK.WithOpacity(0.07f), r, 6.f);
  }

  /** Set the tooltip of the control added last */
  void Tip(const char* tooltip)
  {
    assert(mItems.size() && mItems.back().place && "GridPage: call Add() before Tip()");
    SetTooltipDeep(mItems.back().pControl, tooltip);
  }

private:
  static constexpr float kCellGap = 4.f;
  static constexpr float kCellPadding = 6.f;
  static constexpr float kTitleHeight = 20.f;

  struct CellInfo
  {
    int row, col, rowSpan, colSpan;
    bool hasTitle;
  };

  struct Item
  {
    IControl* pControl;
    int cellIdx;
    PlaceFunc place; // nullptr for a cell title
  };

  bool Fits(int row, int col, int rowSpan, int colSpan) const
  {
    if (row + rowSpan > mNRows || col + colSpan > mNCols)
      return false;

    for (int r = row; r < row + rowSpan; r++)
      for (int c = col; c < col + colSpan; c++)
        if (mOccupied[r * mNCols + c])
          return false;

    return true;
  }

  IControl* AddItem(IControl* pControl, PlaceFunc place, int ctrlTag, const char* group)
  {
    mItems.push_back({pControl, static_cast<int>(mCells.size()) - 1, place});
    return AddChildControl(pControl, ctrlTag, group);
  }

  void Layout(const IRECT& bounds)
  {
    // The page is attached with empty bounds, and only sized once it is added to the tabbed control
    if (bounds.W() <= 0.f || bounds.H() <= 0.f)
      return;

    const IRECT grid = bounds.GetPadded(-static_cast<float>(GetPadding()));

    mCellRects.clear();
    for (auto& c : mCells)
      mCellRects.push_back(CellRect(grid, c));

    for (auto& item : mItems)
    {
      const CellInfo& c = mCells[item.cellIdx];
      const IRECT cell = mCellRects[item.cellIdx].GetPadded(-kCellPadding);

      if (!item.place)
        item.pControl->SetTargetAndDrawRECTs(cell.GetFromTop(kTitleHeight));
      else
        item.pControl->SetTargetAndDrawRECTs(item.place(c.hasTitle ? cell.GetReducedFromTop(kTitleHeight) : cell));
    }
  }

  IRECT CellRect(const IRECT& grid, const CellInfo& c) const
  {
    const IRECT first = grid.GetGridCell(c.row, c.col, mNRows, mNCols);
    const IRECT last = grid.GetGridCell(c.row + c.rowSpan - 1, c.col + c.colSpan - 1, mNRows, mNCols);
    return first.Union(last).GetPadded(-kCellGap);
  }

  int mNRows, mNCols;
  std::vector<IRECT> mCellRects;
  std::vector<bool> mOccupied;
  std::vector<CellInfo> mCells;
  std::vector<Item> mItems;
};

/** A checkbox with its label on the right, for the style editor */
class CheckBox : public IControl
{
public:
  CheckBox(const IRECT& bounds, const char* label, IActionFunction actionFunc, bool on = false)
  : IControl(bounds, kNoParameter, actionFunc)
  , mLabel(label)
  {
    SetValue(on ? 1. : 0.);
  }

  void Draw(IGraphics& g) override
  {
    if (mMouseIsOver)
      g.FillRoundRect(COLOR_BLACK.WithOpacity(0.08f), mRECT, 3.f);

    const IRECT box = GetBox();
    g.FillRoundRect(GetValue() > 0.5 ? COLOR_DARK_GRAY : COLOR_WHITE, box, 2.f);
    g.DrawRoundRect(COLOR_DARK_GRAY, box, 2.f);

    if (GetValue() > 0.5)
    {
      g.DrawLine(COLOR_WHITE, box.L + 3.f, box.MH(), box.MW() - 1.f, box.B - 3.f, nullptr, 2.f);
      g.DrawLine(COLOR_WHITE, box.MW() - 1.f, box.B - 3.f, box.R - 3.f, box.T + 3.f, nullptr, 2.f);
    }

    g.DrawText(IText(13.f, EAlign::Near), mLabel.Get(), mRECT.GetReducedFromLeft(box.R - mRECT.L + 6.f));
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    SetValue(GetValue() > 0.5 ? 0. : 1.);
    SetDirty(true);
  }

private:
  IRECT GetBox() const { return mRECT.GetFromLeft(mRECT.H()).GetCentredInside(14.f); }

  WDL_String mLabel;
};

/** Group for all the vector controls on the pages, so that the style editor can change them */
static const char* kVGroup = "vcontrols";

static void PromptForFont(IGraphics* pGraphics, bool valueText)
{
  WDL_String fileName, path;
  pGraphics->PromptForFile(fileName, path, EFileAction::Open, "ttf", [pGraphics, valueText](const WDL_String& fileName, const WDL_String& path) {
    if (fileName.GetLength() && pGraphics->LoadFont(fileName.get_filepart(), fileName.Get()))
    {
      pGraphics->ForControlInGroup(kVGroup, [&](IControl* pControl) {
        IVectorBase* pVControl = pControl->As<IVectorBase>();
        const IVStyle& style = pVControl->GetStyle();

        if (valueText)
        {
          IText newText = style.valueText.WithFont(fileName.get_filepart());
          pVControl->SetStyle(style.WithValueText(newText));
          pControl->SetText(newText);
        }
        else
        {
          pVControl->SetStyle(style.WithLabelText(style.labelText.WithFont(fileName.get_filepart())));
        }

        pControl->OnResize();
        pControl->SetDirty(false);
      });
    }
  });
}
#endif

IPlugControls::IPlugControls(const InstanceInfo& info)
: iplug::Plugin(info, MakeConfig(kNumParams, kNumPresets))
{
  GetParam(kParamGain)->InitDouble("Gain", 100., 0., 100.0, 0.01, "%");
  GetParam(kParamMode)->InitEnum("Mode", 0, 4, "", IParam::kFlagsNone, "", "one", "two", "three", "four");
  GetParam(kParamFreq1)->InitDouble("Freq 1 - X", 0.5, 0.001, 10., 0.01, "Hz", IParam::kFlagsNone, "", IParam::ShapePowCurve(1.));
  GetParam(kParamFreq2)->InitDouble("Freq 2 - Y", 0.5, 0.001, 10., 0.01, "Hz", IParam::kFlagsNone, "", IParam::ShapePowCurve(1.));

  // Factory presets, for IVBakedPresetManagerControl
  MakePreset("Slow", 100., 0, 0.25, 0.5);
  MakePreset("Medium", 75., 1, 1., 2.);
  MakePreset("Fast", 50., 2, 5., 8.);

#if IPLUG_EDITOR // http://bit.ly/2S64BDd
  mMakeGraphicsFunc = [&]() {
    return MakeGraphics(*this, PLUG_WIDTH, PLUG_HEIGHT, PLUG_FPS, GetScaleForScreen(PLUG_WIDTH, PLUG_HEIGHT));
  };

  mLayoutFunc = [&](IGraphics* pGraphics) {
    if(pGraphics->NControls())
    {
      //Could handle new layout here
      return;
    }

//    pGraphics->EnableLiveEdit(true);
    pGraphics->EnableMouseOver(true);
    pGraphics->EnableMultiTouch(true);
    pGraphics->EnableTooltips(true);

    pGraphics->AttachCornerResizer(EUIResizerMode::Scale, true);
    pGraphics->AttachPanelBackground(mBGControlPattern);
    pGraphics->AttachTextEntryControl();
    pGraphics->AttachColorPickerControl();

#ifndef OS_IOS
    pGraphics->AttachPopupMenuControl(DEFAULT_LABEL_TEXT);
#endif
    pGraphics->AttachBubbleControl();

    const IRECT b = pGraphics->GetBounds().GetPadded(-5.f);

    pGraphics->LoadFont("Roboto-Regular", ROBOTO_FN);
    pGraphics->LoadFont("ForkAwesome", FORK_AWESOME_FN);
    pGraphics->LoadFont("Fontaudio", FONTAUDIO_FN);

    const IBitmap knobBitmap = pGraphics->LoadBitmap(PNGKNOB_FN, 60);
    const IBitmap knobRotateBitmap = pGraphics->LoadBitmap(PNGKNOBROTATE_FN);
    const IBitmap switchBitmap = pGraphics->LoadBitmap((PNGSWITCH_FN), 2, true);
    const IBitmap buttonBitmap = pGraphics->LoadBitmap(PNGBUTTON_FN, 10);
    const IBitmap sliderHandleBitmap = pGraphics->LoadBitmap(PNGSLIDERHANDLE_FN);
    const IBitmap sliderTrackBitmap = pGraphics->LoadBitmap(PNGSLIDERTRACK_FN);
    const IBitmap bitmapText = pGraphics->LoadBitmap(PNGTEXT_FN, 95, true);
    const ISVG sliderHandleSVG = pGraphics->LoadSVG(SVGSLIDERHANDLE_FN);
    const ISVG sliderTrackSVG = pGraphics->LoadSVG(SVGSLIDERTRACK_FN);
    const ISVG hsliderHandleSVG = pGraphics->LoadSVG(SVGHSLIDERHANDLE_FN);
    const ISVG hsliderTrackSVG = pGraphics->LoadSVG(SVGHSLIDERTRACK_FN);
    const ISVG knobSVG = pGraphics->LoadSVG(SVGKNOBROTATE_FN);

    const IVStyle style {
      true, // Show label
      true, // Show value
      {
        DEFAULT_BGCOLOR, // Background
        DEFAULT_FGCOLOR, // Foreground
        DEFAULT_PRCOLOR, // Pressed
        COLOR_BLACK, // Frame
        DEFAULT_HLCOLOR, // Highlight
        DEFAULT_SHCOLOR, // Shadow
        COLOR_BLACK, // Extra 1
        DEFAULT_X2COLOR, // Extra 2
        DEFAULT_X3COLOR  // Extra 3
      }, // Colors
      IText(12.f, EAlign::Center) // Label text
    };

    const IText forkAwesomeText {16.f, "ForkAwesome"};
    const IText fontaudioText {32.f, "Fontaudio"};
    const IVStyle meterStyle = style.WithColor(kFG, COLOR_WHITE.WithOpacity(0.3f));

    // Some helpers for placing controls inside a cell
    auto rows = [](int n, int idx) { return [n, idx](const IRECT& r) { return r.SubRectVertical(n, idx); }; };
    auto centred = [](float w, float h) { return [w, h](const IRECT& r) { return r.GetCentredInside(w, h); }; };
    auto rowCentred = [](int n, int idx, float h) { return [n, idx, h](const IRECT& r) { return r.SubRectVertical(n, idx).GetMidVPadded(h / 2.f); }; };
    // A fixed size, centred in the cell and shrunk if the cell is smaller
    auto fit = [](float w, float h) { return [w, h](const IRECT& r) { return r.GetCentredInside(std::min(w, r.W()), std::min(h, r.H())); }; };
    // Item idx of a column of items with the given heights, centred in the cell as a block
    auto vstack = [](std::vector<float> heights, int idx, float w, float gap = 10.f) {
      return [heights, idx, w, gap](const IRECT& r) {
        float total = gap * (heights.size() - 1);
        for (auto h : heights) total += h;
        float y = r.MH() - total / 2.f;
        for (int i = 0; i < idx; i++) y += heights[i] + gap;
        const float halfW = std::min(w, r.W()) / 2.f;
        return IRECT(r.MW() - halfW, y, r.MW() + halfW, y + heights[idx]);
      };
    };
    auto stack = [vstack](int n, int idx, float w, float h) { return vstack(std::vector<float>(n, h), idx, w); };

    // Standard sizes, so that controls of the same kind look the same
    const auto knob = fit(150.f, 110.f);
    const float buttonW = 150.f, buttonH = 56.f;

    const IRECT styleEditorArea = b.GetFromBottom(150.f);
    const IRECT pagesArea = b.GetReducedFromBottom(155.f);

#pragma mark Knobs & Sliders page -

    auto* pKnobsPage = new GridPage(3, 5, [=](GridPage& p) {
      p.Cell();
      p.Add(new IVKnobControl(IRECT(), kParamGain, "IVKnobControl", style, true), knob, kNoTag, kVGroup);
      p.Tip("IVKnobControl: a vector knob. Drag to change, double-click to reset, click the value to type one");

      p.Cell();
      // The marks take up some of the bounds, so this one is bigger to draw the knob at the same size
      p.Add(new IVKnobControlWithMarks(IRECT(), kParamGain, "IVKnobControlWithMarks", style, true, false, -135.f, 135.f, -135.f,
                                       EDirection::Vertical, DEFAULT_GEARING, 2.f, {"0", "25", "50", "75", "100"},
                                       DEFAULT_MARK_STYLE.WithNumMajor(5).WithNumMinor(4)), fit(190.f, 170.f), kNoTag, kVGroup);
      p.Tip("IVKnobControlWithMarks: an IVKnobControl with tick marks and labels around its arc");

      p.Cell();
      p.Add(new IVKnobControl(IRECT(), kParamFreq1, "IVKnobControl Bipolar", style, true, false, -135.f, 135.f, 0.f), knob, kNoTag, kVGroup);
      p.Tip("IVKnobControl with its anchor at 12 o'clock, for bipolar values");

      p.Cell(nullptr, 1, 2);
      p.Add(new IVSliderControl(IRECT(), kParamGain, "IVSliderControl", style.WithRoundness(1.f), true, EDirection::Vertical,
                                DEFAULT_GEARING, 6.f, 6.f, true), fit(100.f, 300.f), kNoTag, kVGroup);
      p.Tip("IVSliderControl: a vector slider, here with the handle inside a thick track");

      p.Cell(nullptr, 1, 2);
      p.Add(new IVSliderControlWithMarks(IRECT(), kParamGain, "IVSliderControlWithMarks", style, true, EDirection::Vertical,
                                         DEFAULT_GEARING, 8.f, 2.f, false, 0.f, 0.f, {"0", "25", "50", "75", "100"},
                                         DEFAULT_MARK_STYLE.WithNumMajor(5).WithNumMinor(4)), fit(140.f, 300.f), kNoTag, kVGroup);
      p.Tip("IVSliderControlWithMarks: an IVSliderControl with tick marks and labels beside its track");

      p.Cell();
      p.Add(new IVXYPadControl(IRECT(), {kParamFreq1, kParamFreq2}, "IVXYPadControl", style), fit(150.f, 150.f), kNoTag, kVGroup);
      p.Tip("IVXYPadControl: controls two parameters at once, Freq 1 on X and Freq 2 on Y");

      p.Cell();
      p.Add(new IVMultiSliderControl<4>(IRECT(), "IVMultiSliderControl", style), fit(150.f, 150.f), kNoTag, kVGroup);
      p.Tip("IVMultiSliderControl: a row of sliders not linked to parameters. Drag across them to draw values");

      p.Cell();
      p.Add(new IVRangeSliderControl(IRECT(), {kParamFreq1, kParamFreq2}, "IVRangeSliderControl", style, EDirection::Vertical, false, 8.f, 2.f), fit(100.f, 150.f), kNoTag, kVGroup);
      p.Tip("IVRangeSliderControl: a slider with a handle for each of two parameters (Freq 1 and Freq 2)");

      p.Cell(nullptr, 2);
      p.Add(new IVSliderControl(IRECT(), kParamGain, "IVSliderControl Horizontal", style, true, EDirection::Horizontal), vstack({74.f, 84.f}, 0, 340.f, 4.f), kNoTag, kVGroup);
      p.Tip("IVSliderControl, horizontal");
      p.Add(new IVSliderControlWithMarks(IRECT(), kParamGain, "IVSliderControlWithMarks Horizontal", style, false, EDirection::Horizontal,
                                         DEFAULT_GEARING, 8.f, 2.f, false, 0.f, 0.f, {"0", "50", "100"},
                                         DEFAULT_MARK_STYLE.WithNumMajor(3).WithNumMinor(4)), vstack({74.f, 84.f}, 1, 340.f, 4.f), kNoTag, kVGroup);
      p.Tip("IVSliderControlWithMarks, horizontal");

      p.Cell(nullptr, 2);
      p.Add(new IVRangeSliderControl(IRECT(), {kParamFreq1, kParamFreq2}, "IVRangeSliderControl Horizontal", style, EDirection::Horizontal, true, 8.f, 2.f), fit(340.f, 50.f), kNoTag, kVGroup);
      p.Tip("IVRangeSliderControl, horizontal, drawing only the handles");

      p.Cell();
      p.Add(new IVNumberBoxControl(IRECT(), kParamGain, nullptr, "IVNumberBoxControl", style, true, 50.f, 1.f, 100.f, "%0.0f", false), stack(2, 0, buttonW, buttonH), kNoTag, kVGroup);
      p.Tip("IVNumberBoxControl: drag the box, use the +/- buttons, or double-click to type a value");
      p.Add(new IVNumberBoxControl(IRECT(), kParamFreq1, nullptr, "IVNumberBoxControl", style, false, 0.5, 0.001, 10., "%0.2f"), stack(2, 1, buttonW, buttonH), kNoTag, kVGroup);
      p.Tip("IVNumberBoxControl without buttons, showing a fractional value");
    });

#pragma mark Buttons & Switches page -

    auto* pButtonsPage = new GridPage(3, 5, [=](GridPage& p) {
      auto messageBoxAction = [pGraphics](IControl* pCaller) {
        SplashClickActionFunc(pCaller);
        pGraphics->ShowMessageBox("Message", "Title", kMB_YESNO, [pGraphics](EMsgBoxResult result) {
          WDL_String str;
          str.SetFormatted(32, "%s pressed", kMessageResultStrs[result]);
          pGraphics->GetControlWithTag(kCtrlTagDialogResult)->As<ITextControl>()->SetStr(str.Get());
        });
      };

      p.Cell();
      p.Add(new IVButtonControl(IRECT(), messageBoxAction, "IVButtonControl", style, false), vstack({buttonH, 40.f, 24.f}, 0, buttonW), kNoTag, kVGroup);
      p.Tip("IVButtonControl: a momentary button with its label outside. Opens a message box");
      p.Add(new IVButtonControl(IRECT(), messageBoxAction, "Label in button", style, true), vstack({buttonH, 40.f, 24.f}, 1, buttonW), kNoTag, kVGroup);
      p.Tip("IVButtonControl with its label drawn inside the button");
      p.Add(new ITextControl(IRECT(), "Result...", DEFAULT_TEXT, COLOR_LIGHT_GRAY), vstack({buttonH, 40.f, 24.f}, 2, buttonW), kCtrlTagDialogResult);
      p.Tip("ITextControl showing which message box button was pressed");

      p.Cell();
      p.Add(new IVButtonControl(IRECT(), [pGraphics](IControl* pCaller) {
        SplashClickActionFunc(pCaller);
        static IPopupMenu menu {"Menu", {"one", "two", "three"}, [pCaller](IPopupMenu* pMenu) {
          if (auto* pItemChosen = pMenu->GetChosenItem())
            pCaller->As<IVButtonControl>()->SetValueStr(pItemChosen->GetText());
        }};

        float x, y;
        pGraphics->GetMouseDownPoint(x, y);
        pGraphics->CreatePopupMenu(*pCaller, menu, x, y);
      }, "IVButtonControl + menu", style.WithValueText(IText(24.f, EVAlign::Middle)), false, true), stack(2, 0, buttonW, buttonH), kNoTag, kVGroup)
      ->As<IVButtonControl>()->SetValueStr("one");
      p.Tip("IVButtonControl that opens an IPopupMenu and shows the chosen item");
      p.Add(new IVMenuButtonControl(IRECT(), kParamMode, "IVMenuButtonControl", style), stack(2, 1, buttonW, buttonH), kNoTag, kVGroup);
      p.Tip("IVMenuButtonControl: shows an enum parameter and opens a menu of its values");

      p.Cell();
      p.Add(new IVSwitchControl(IRECT(), kParamMode, "IVSwitchControl", style.WithValueText(IText(24.f, EAlign::Center))), stack(2, 0, buttonW, buttonH), kNoTag, kVGroup);
      p.Tip("IVSwitchControl: steps through the values of an enum parameter on each click");
      p.Add(new IVToggleControl(IRECT(), SplashClickActionFunc, "IVToggleControl", style.WithValueText(forkAwesomeText), "", ICON_FK_CHECK), stack(2, 1, buttonW, buttonH), kNoTag, kVGroup);
      p.Tip("IVToggleControl: a two-state button, here with an icon font for the on state");

      p.Cell();
      p.Add(new IVSlideSwitchControl(IRECT(), kParamMode, "IVSlideSwitchControl", style, true), stack(2, 0, buttonW, buttonH), kNoTag, kVGroup);
      p.Tip("IVSlideSwitchControl linked to an enum parameter, with the value in the handle");
      p.Add(new IVSlideSwitchControl(IRECT(), SplashClickActionFunc, "IVSlideSwitchControl", style, false), stack(2, 1, buttonW, buttonH), kNoTag, kVGroup);
      p.Tip("IVSlideSwitchControl with two states and no parameter");

      p.Cell(nullptr, 1, 2);
      p.Add(new IVRadioButtonControl(IRECT(), kParamMode, {"one", "two", "three", "four"}, "IVRadioButtonControl", style,
                                     EVShape::Ellipse, EDirection::Vertical, 10.f), fit(buttonW, 200.f), kNoTag, kVGroup);
      p.Tip("IVRadioButtonControl: picks one value of an enum parameter");

      p.Cell(nullptr, 2);
      p.Add(new IVTabSwitchControl(IRECT(), SplashClickActionFunc, {ICON_FAU_FILTER_LOWPASS, ICON_FAU_FILTER_BANDPASS, ICON_FAU_FILTER_HIGHPASS},
                                   "IVTabSwitchControl", style.WithValueText(fontaudioText), EVShape::EndsRounded), stack(2, 0, 340.f, 70.f), kNoTag, kVGroup);
      p.Tip("IVTabSwitchControl: a row of exclusive buttons, here labelled with icon font glyphs");
      p.Add(new IVTabSwitchControl(IRECT(), kParamMode, {}, "IVTabSwitchControl linked to a parameter", style, EVShape::AllRounded), stack(2, 1, 340.f, 70.f), kNoTag, kVGroup);
      p.Tip("IVTabSwitchControl linked to an enum parameter, which supplies the tab labels");

      p.Cell(nullptr, 2);
      p.Add(new IVRadioButtonControl(IRECT(), kParamMode, {"one", "two", "three", "four"}, "IVRadioButtonControl Horizontal", style,
                                     EVShape::Rectangle, EDirection::Horizontal, 10.f), fit(340.f, 50.f), kNoTag, kVGroup);
      p.Tip("IVRadioButtonControl laid out horizontally, with rectangular buttons");

      p.Cell(nullptr, 3);
      p.Add(new IVMultiToggleControl<16>(IRECT(), "IVMultiToggleControl", style, EDirection::Vertical), fit(540.f, 100.f), kNoTag, kVGroup);
      p.Tip("IVMultiToggleControl: a row of toggles, e.g. for a step sequencer. Click or drag to set steps");

      p.Cell(nullptr, 2);
      p.Add(new IVColorSwatchControl(IRECT(), "IVColorSwatchControl", [](int, IColor){}, style,
                                     IVColorSwatchControl::ECellLayout::kHorizontal, {kX1, kX2, kX3}, {"", "", ""}), vstack({50.f, 100.f}, 0, 340.f), kNoTag, kVGroup);
      p.Tip("IVColorSwatchControl: click a swatch to pick a color");
      p.Add(new IVColorSwatchControl(IRECT(), "IVColorSwatchControl Grid", [](int, IColor){}, style), vstack({50.f, 100.f}, 1, 340.f), kNoTag, kVGroup);
      p.Tip("IVColorSwatchControl showing every color of an IVStyle in a grid");
    });

#pragma mark Meters & Visualizers page -

    auto* pMetersPage = new GridPage(3, 5, [=](GridPage& p) {
      p.Cell();
      p.Add(new IVMeterControl<2>(IRECT(), "IVMeterControl - Lin", meterStyle, EDirection::Vertical, {"L", "R"}), fit(140.f, 1000.f), kCtrlTagMeter, kVGroup);
      p.Tip("IVMeterControl: a peak meter with a linear scale, fed by an IPeakSender");

      p.Cell();
      p.Add(new IVPeakAvgMeterControl<2>(IRECT(), "IVPeakAvgMeterControl - Log", meterStyle), fit(140.f, 1000.f), kCtrlTagPeakAvgMeter, kVGroup);
      p.Tip("IVPeakAvgMeterControl: peak and average (RMS) levels on a dB scale, fed by an IPeakAvgSender");

      p.Cell();
      p.Add(new IVLEDMeterControl<2>(IRECT(), "IVLEDMeterControl", style, EDirection::Vertical, {"L", "R"}), fit(140.f, 1000.f), kCtrlTagLEDMeter, kVGroup);
      p.Tip("IVLEDMeterControl: an IVPeakAvgMeterControl drawn as colored LED segments");

      p.Cell(nullptr, 2);
      p.Add(new IVScopeControl<2, kScopeBufferSize*2>(IRECT(), "IVScopeControl", style.WithColor(kFG, COLOR_BLACK)), GridPage::Fill, kCtrlTagScope, kVGroup);
      p.Tip("IVScopeControl: an oscilloscope, fed by an IBufferSender");

      p.Cell(nullptr, 2);
      p.Add(new IVSpectrumAnalyzerControl<2>(IRECT(), "IVSpectrumAnalyzerControl", style), GridPage::Fill, kCtrlTagSpectrum, kVGroup);
      p.Tip("IVSpectrumAnalyzerControl: an FFT display fed by an ISpectrumSender. Right-click for options");

      p.Cell(nullptr, 2);
      p.Add(new IVBarGraphSpectrumAnalyzerControl<2>(IRECT(), "IVBarGraphSpectrumAnalyzerControl", style), GridPage::Fill, kCtrlTagBarGraphSpectrum, kVGroup);
      p.Tip("IVBarGraphSpectrumAnalyzerControl: an FFT display drawn as segmented bars. Right-click for options");

      p.Cell();
      p.Add(new IVDisplayControl(IRECT(), "IVDisplayControl", style, EDirection::Vertical, -1., 1., 0., 512), GridPage::Fill, kCtrlTagDisplay, kVGroup);
      p.Tip("IVDisplayControl: a scrolling history of values, fed by an IBufferSender");

      p.Cell(nullptr, 2);
      p.Add(new IVPlotControl(IRECT(), {{COLOR_RED,   [](double x){ return std::sin(x * 6.2); }},
                                        {COLOR_BLUE,  [](double x){ return std::cos(x * 6.2); }},
                                        {COLOR_GREEN, [](double x){ return x > 0.5; }}}, 32, "IVPlotControl", style), GridPage::Fill, kNoTag, kVGroup);
      p.Tip("IVPlotControl: plots functions of x, here sine, cosine and a step");

      p.Cell("ILEDControl");
      p.Add(new ILEDControl(IRECT(), COLOR_RED), [=](const IRECT& r) { return vstack({20.f, 20.f}, 0, 150.f, 20.f)(r).SubRectHorizontal(3, 0).GetCentredInside(20.f); }, kCtrlTagRedLED);
      p.Tip("ILEDControl: lights when the left LFO is positive");
      p.Add(new ILEDControl(IRECT(), COLOR_GREEN), [=](const IRECT& r) { return vstack({20.f, 20.f}, 0, 150.f, 20.f)(r).SubRectHorizontal(3, 1).GetCentredInside(20.f); }, kCtrlTagGreenLED);
      p.Tip("ILEDControl: lights when the left LFO is negative");
      p.Add(new ILEDControl(IRECT(), 0.5f), [=](const IRECT& r) { return vstack({20.f, 20.f}, 0, 150.f, 20.f)(r).SubRectHorizontal(3, 2).GetCentredInside(20.f); }, kCtrlTagBlueLED);
      p.Tip("ILEDControl with a hue: flashes and decays on MIDI note on");
      p.Add(new ITextControl(IRECT(), "Blue flashes on MIDI note on", IText(11.f)), vstack({20.f, 20.f}, 1, 200.f, 20.f));

      p.Cell("IRTTextControl");
      p.Add(new IRTTextControl<1, float>(IRECT(), "Output: %0.2f", ":", "IRTTextControl"), fit(200.f, 30.f), kCtrlTagRTText);
      p.Tip("IRTTextControl: text formatted from values sent by the audio thread with an ISender");
    });

#pragma mark Bitmap & SVG page -

    auto* pBitmapPage = new GridPage(3, 6, [=](GridPage& p) {
      p.Cell("IBKnobControl");
      p.Add(new IBKnobControl(IRECT(), knobBitmap, kParamGain), centred((float) knobBitmap.FW(), (float) knobBitmap.FH()));
      p.Tip("IBKnobControl: a knob drawn from a strip of bitmap frames");

      p.Cell("IBKnobRotaterControl");
      p.Add(new IBKnobRotaterControl(IRECT(), knobRotateBitmap, kParamGain), centred((float) knobRotateBitmap.W(), (float) knobRotateBitmap.H()));
      p.Tip("IBKnobRotaterControl: a knob drawn by rotating a single bitmap");

      p.Cell("IBButtonControl / IBSwitchControl");
      p.Add(new IBButtonControl(IRECT(), buttonBitmap, [](IControl* pCaller) {
        pCaller->SetAnimation([](IControl* pCaller) {
          auto progress = pCaller->GetAnimationProgress();
          if (progress > 1.) {
            pCaller->OnEndAnimation();
            return;
          }
          pCaller->SetValue(Clip(progress + .5, 0., 1.));
        }, 100);
      }), [](const IRECT& r) { return r.SubRectHorizontal(2, 0).GetCentredInside(50.f); });
      p.Tip("IBButtonControl: a momentary button drawn from bitmap frames, animated when clicked");
      p.Add(new IBSwitchControl(IRECT(), switchBitmap), [](const IRECT& r) { return r.SubRectHorizontal(2, 1).GetCentredInside(30.f, 40.f); });
      p.Tip("IBSwitchControl: a switch drawn from a two-frame bitmap");

      p.Cell("IBSliderControl", 1, 2);
      p.Add(new IBSliderControl(IRECT(), sliderHandleBitmap, sliderTrackBitmap, kParamGain, EDirection::Vertical),
            [=](const IRECT& r) { return r.GetCentredInside((float) sliderHandleBitmap.W(), r.H() - 20.f); });
      p.Tip("IBSliderControl: a slider with bitmap handle and track");

      p.Cell("IBTextControl");
      p.Add(new IBTextControl(IRECT(), bitmapText, DEFAULT_LABEL_TEXT, "HELLO", 10, 16, 0, false), rows(3, 1));
      p.Tip("IBTextControl: text drawn from a bitmap font");

      p.Cell("IBMeterControl");
      p.Add(new IBMeterControl(IRECT(), knobBitmap), centred((float) knobBitmap.FW(), (float) knobBitmap.FH()), kCtrlTagBitmapMeter);
      p.Tip("IBMeterControl: a meter that picks a bitmap frame from the level. This example reuses the knob strip");

      p.Cell("IBitmapControl");
      p.Add(new IBitmapControl(IRECT(), knobRotateBitmap), centred((float) knobRotateBitmap.W(), (float) knobRotateBitmap.H()));
      p.Tip("IBitmapControl: draws a bitmap, or one of its frames when linked to a parameter");

      p.Cell("IRadialMarksControl");
      // Marks go behind the knob, so are attached first
      p.Add(new IRadialMarksControl(IRECT(), {"0", "50", "100"}, DEFAULT_MARK_STYLE.WithNumMajor(3).WithNumMinor(4)), centred(130.f, 130.f));
      p.Tip("IRadialMarksControl: draws marks and labels around a knob it sits behind");
      p.Add(new ISVGKnobControl(IRECT(), knobSVG, kParamGain), centred(90.f, 90.f));
      p.Tip("ISVGKnobControl inside an IRadialMarksControl");

      p.Cell("ISVGKnobControl");
      p.Add(new ISVGKnobControl(IRECT(), knobSVG, kParamGain), centred(90.f, 90.f));
      p.Tip("ISVGKnobControl: a knob drawn by rotating an SVG");

      p.Cell("ISVGSliderControl");
      p.Add(new ISVGSliderControl(IRECT(), sliderHandleSVG, sliderTrackSVG, kParamGain, EDirection::Vertical), centred(30.f, 120.f));
      p.Tip("ISVGSliderControl: a slider with SVG handle and track");

      p.Cell("ILinearMarksControl");
      p.Add(new ILinearMarksControl(IRECT(), EDirection::Vertical, {"0", "50", "100"}, DEFAULT_MARK_STYLE.WithNumMajor(3).WithNumMinor(4)),
            centred(90.f, 130.f));
      p.Tip("ILinearMarksControl: draws marks and labels beside a slider it sits behind");
      p.Add(new ISVGSliderControl(IRECT(), sliderHandleSVG, sliderTrackSVG, kParamGain, EDirection::Vertical), centred(30.f, 120.f));
      p.Tip("ISVGSliderControl inside an ILinearMarksControl");

      p.Cell("ISVGSliderControl Horizontal", 2);
      p.Add(new ISVGSliderControl(IRECT(), hsliderHandleSVG, hsliderTrackSVG, kParamGain, EDirection::Horizontal), fit(300.f, 30.f));
      p.Tip("ISVGSliderControl, horizontal");

      p.Cell("ISVGButton / ISVGToggle");
      p.Add(new ISVGButtonControl(IRECT(), SplashClickActionFunc, knobSVG), [](const IRECT& r) { return r.SubRectHorizontal(2, 0).GetCentredInside(60.f); });
      p.Tip("ISVGButtonControl: a momentary button drawn from an SVG, recolored for each state");
      p.Add(new ISVGToggleControl(IRECT(), SplashClickActionFunc, knobSVG, {COLOR_DARK_GRAY, COLOR_ORANGE, COLOR_GRAY, COLOR_LIGHT_GRAY}),
            [](const IRECT& r) { return r.SubRectHorizontal(2, 1).GetCentredInside(60.f); });
      p.Tip("ISVGToggleControl: a two-state button drawn from an SVG, with custom state colors");

      p.Cell("ISVGSwitchControl");
      p.Add(new ISVGSwitchControl(IRECT(), {knobSVG, sliderHandleSVG, hsliderHandleSVG}, kNoParameter, SplashClickActionFunc), centred(60.f, 60.f));
      p.Tip("ISVGSwitchControl: steps through a list of SVGs on each click");

      p.Cell("ISVGControl");
      p.Add(new ISVGControl(IRECT(), knobSVG), centred(90.f, 90.f));
      p.Tip("ISVGControl: draws an SVG");
    });

#pragma mark Text page -

    auto* pTextPage = new GridPage(2, 5, [=](GridPage& p) {
      p.Cell("ITextControl");
      p.Add(new ITextControl(IRECT(), "Near", DEFAULT_TEXT.WithAlign(EAlign::Near), COLOR_LIGHT_GRAY), stack(4, 0, 160.f, 24.f));
      p.Tip("ITextControl with near (left) alignment");
      p.Add(new ITextControl(IRECT(), "Center", DEFAULT_TEXT, COLOR_LIGHT_GRAY), stack(4, 1, 160.f, 24.f));
      p.Tip("ITextControl with centred alignment");
      p.Add(new ITextControl(IRECT(), "Far", DEFAULT_TEXT.WithAlign(EAlign::Far), COLOR_LIGHT_GRAY), stack(4, 2, 160.f, 24.f));
      p.Tip("ITextControl with far (right) alignment");
      p.Add(new ITextControl(IRECT(), "Colored", DEFAULT_TEXT.WithFGColor(COLOR_WHITE), COLOR_BLUE), stack(4, 3, 160.f, 24.f));
      p.Tip("ITextControl with custom text and background colors");

      p.Cell("IURLControl");
      p.Add(new IURLControl(IRECT(), "iplug2.github.io", "https://iplug2.github.io", DEFAULT_TEXT), fit(160.f, 24.f));
      p.Tip("IURLControl: opens a URL in the browser when clicked");

      p.Cell("IEditableTextControl");
      p.Add(new IEditableTextControl(IRECT(), "Click to edit", DEFAULT_TEXT), fit(160.f, 24.f));
      p.Tip("IEditableTextControl: click to edit the text");

      p.Cell("ICaptionControl", 2);
      p.Add(new ICaptionControl(IRECT(), kParamGain, IText(24.f), DEFAULT_FGCOLOR, false), [](const IRECT& r) { return r.SubRectHorizontal(2, 0).GetPadded(-5.f).GetMidVPadded(15.f); });
      p.Tip("ICaptionControl: shows a parameter value. Drag to change, double-click to type");
      p.Add(new ICaptionControl(IRECT(), kParamMode, IText(24.f), DEFAULT_FGCOLOR, false), [](const IRECT& r) { return r.SubRectHorizontal(2, 1).GetPadded(-5.f).GetMidVPadded(15.f); });
      p.Tip("ICaptionControl with an enum parameter: click for a menu of its values");

      p.Cell("IMultiLineTextControl", 2);
      p.Add(new IMultiLineTextControl(IRECT(), "IMultiLineTextControl wraps long strings of text onto several lines, "
                                                "so that they fit inside the control's bounds.", DEFAULT_TEXT, COLOR_LIGHT_GRAY), fit(340.f, 120.f));
      p.Tip("IMultiLineTextControl: wraps text onto several lines");

      p.Cell("ITextToggleControl");
      p.Add(new ITextToggleControl(IRECT(), nullptr, ICON_FK_SQUARE_O, ICON_FK_CHECK_SQUARE, forkAwesomeText), [](const IRECT& r) { return r.SubRectVertical(3, 0).SubRectHorizontal(3, 0); });
      p.Tip("ITextToggleControl: a two-state button showing different text for each state, here icon font glyphs");
      p.Add(new ITextToggleControl(IRECT(), nullptr, ICON_FK_CIRCLE_O, ICON_FK_CHECK_CIRCLE, forkAwesomeText), [](const IRECT& r) { return r.SubRectVertical(3, 0).SubRectHorizontal(3, 1); });
      p.Tip("ITextToggleControl using circle glyphs");
      p.Add(new ITextToggleControl(IRECT(), nullptr, ICON_FK_PLUS_SQUARE, ICON_FK_MINUS_SQUARE, forkAwesomeText), [](const IRECT& r) { return r.SubRectVertical(3, 0).SubRectHorizontal(3, 2); });
      p.Tip("ITextToggleControl using plus/minus glyphs");
      p.Add(new ITextToggleControl(IRECT(), nullptr, "OFF", "ON"), rowCentred(3, 1, 20.f));
      p.Tip("ITextToggleControl with plain text");

      p.Cell();
      p.Add(new IVLabelControl(IRECT(), "IVLabelControl"), rowCentred(3, 1, 30.f), kNoTag, kVGroup);
      p.Tip("IVLabelControl: a text label styled with an IVStyle, here with a drop shadow");

      p.Cell("Fonts");
      p.Add(new ITextControl(IRECT(), "Roboto-Regular", IText(20.f, "Roboto-Regular")), stack(3, 0, 1000.f, 40.f));
      p.Tip("Text in a TTF font loaded with LoadFont()");
      p.Add(new ITextControl(IRECT(), ICON_FK_MUSIC " " ICON_FK_HEADPHONES " " ICON_FK_VOLUME_UP " " ICON_FK_SLIDERS, forkAwesomeText.WithSize(24.f)), stack(3, 1, 1000.f, 40.f));
      p.Tip("Icons from the ForkAwesome icon font");
      p.Add(new ITextControl(IRECT(), ICON_FAU_FILTER_LOWPASS " " ICON_FAU_FILTER_BANDPASS " " ICON_FAU_FILTER_HIGHPASS, fontaudioText), stack(3, 2, 1000.f, 40.f));
      p.Tip("Icons from the Fontaudio icon font");
    });

#pragma mark Containers & Misc page -

    auto* pMiscPage = new GridPage(3, 5, [=](GridPage& p) {
      p.Cell(nullptr, 2);
      p.Add(new IVTabbedPagesControl(IRECT(),
      {
        {"Red", new IVTabPage([](IVTabPage* pPage, const IRECT& r) {
          pPage->AddChildControl(new IPanelControl(IRECT(), COLOR_RED));
        })},
        {"Green", new IVTabPage([](IVTabPage* pPage, const IRECT& r) {
          pPage->AddChildControl(new IPanelControl(IRECT(), COLOR_GREEN));
        })},
        {"Blue", new IVTabPage([](IVTabPage* pPage, const IRECT& r) {
          pPage->AddChildControl(new IPanelControl(IRECT(), COLOR_BLUE));
        })}
      }, "IVTabbedPagesControl", style), GridPage::Fill, kNoTag, kVGroup);
      p.Tip("IVTabbedPagesControl: tabs that switch between pages of controls. These tabs use one too");

      p.Cell(nullptr, 2);
      // The group only draws a frame, so it is attached first and the grouped controls are drawn on top of it
      p.Add(new IVGroupControl(IRECT(), "IVGroupControl", 10.f, style), GridPage::Fill, kNoTag, kVGroup);
      p.Tip("IVGroupControl: draws a labelled frame around a group of controls");
      auto groupedKnob = [knob](int idx) { return [idx, knob](const IRECT& r) { return knob(r.GetPadded(-10.f).GetReducedFromTop(10.f).SubRectHorizontal(2, idx)); }; };
      p.Add(new IVKnobControl(IRECT(), kParamFreq1, "Freq 1", style), groupedKnob(0), kNoTag, kVGroup);
      p.Tip("IVKnobControl inside an IVGroupControl");
      p.Add(new IVKnobControl(IRECT(), kParamFreq2, "Freq 2", style), groupedKnob(1), kNoTag, kVGroup);
      p.Tip("IVKnobControl inside an IVGroupControl");

      p.Cell();
      p.Add(new IVPanelControl(IRECT(), "IVPanelControl", style.WithColor(kFG, COLOR_TRANSLUCENT).WithEmboss(true)), rows(2, 0), kNoTag, kVGroup);
      p.Tip("IVPanelControl: a styled panel to put controls on");
      p.Add(new IPanelControl(IRECT(), COLOR_ORANGE),
            [](const IRECT& r) { return r.SubRectVertical(2, 1).GetPadded(-5.f); });
      p.Tip("IPanelControl: fills its bounds with a color or gradient");

      p.Cell("IControlZStack");
      p.Add(new IVTabSwitchControl(IRECT(), kParamMode, {}, "", style), rows(4, 0), kNoTag, kVGroup);
      p.Tip("Changes the Mode parameter, which picks the child the IControlZStack below shows");
      p.Add(new IControlZStack(IRECT(), kParamMode, [](IContainerBase* pStack, const IRECT&) {
        const IColor colors[] = {COLOR_RED, COLOR_GREEN, COLOR_BLUE, COLOR_ORANGE};
        const char* names[] = {"one", "two", "three", "four"};
        for (int i = 0; i < 4; i++)
          pStack->AddChildControl(new ITextControl(IRECT(), names[i], IText(24.f, COLOR_WHITE), colors[i]));
      }), [](const IRECT& r) { return r.GetReducedFromTop(r.H() / 4.f + 5.f); });
      p.Tip("IControlZStack: stacks children and shows the one chosen by a parameter (Mode)");

      p.Cell("IControlVStack");
      p.Add(new IControlVStack(IRECT(), [=](IContainerBase* pStack, const IRECT&) {
        for (auto label : {"A", "B", "C"})
          pStack->AddChildControl(new IVButtonControl(IRECT(), SplashClickActionFunc, label, style, true), kNoTag, kVGroup);
      }), fit(buttonW, 150.f));
      p.Tip("IControlVStack: lays out its children from top to bottom");

      p.Cell("PlaceHolder");
      p.Add(new PlaceHolder(IRECT()), GridPage::Fill);
      p.Tip("PlaceHolder: marks where a control will go, showing its position and size. Double-click to rename");

      p.Cell("ILambdaControl");
      p.Add(new ILambdaControl(IRECT(), [](ILambdaControl* pCaller, IGraphics& g, IRECT& r) {
        const float radius = r.W();
        const float x = r.MW();
        const float y = r.MH();
        const float rotate = float(pCaller->GetAnimationProgress() * PI);

        for (int index = 0, limit = 40; index < limit; ++index)
        {
          float firstAngle = float((index * 2 * PI) / limit);
          float secondAngle = float(((index + 1) * 2 * PI) / limit);

          g.PathTriangle(x, y,
                         x + std::sin(firstAngle + rotate) * radius, y + std::cos(firstAngle + rotate) * radius,
                         x + std::sin(secondAngle + rotate) * radius, y + std::cos(secondAngle + rotate) * radius);

          if (index % 2)
            g.PathFill(COLOR_RED);
          else
            g.PathFill(pCaller->mMouseInfo.ms.L ? COLOR_VIOLET : COLOR_BLUE);
        }
      }, 1000, false), [](const IRECT& r) { return r.GetCentredInside(std::min(r.W(), r.H()) / 2.f); });
      p.Tip("ILambdaControl: draws with a lambda function. Click to animate");

      p.Cell("IShaderControl");
#ifdef IGRAPHICS_SKIA
      p.Add(new IShaderControl(IRECT()), GridPage::Fill);
      p.Tip("IShaderControl: draws with a Skia runtime shader");
#else
      p.Add(new IMultiLineTextControl(IRECT(), "Needs the Skia backend", DEFAULT_TEXT, COLOR_LIGHT_GRAY), GridPage::Fill);
      p.Tip("IShaderControl only works with the Skia graphics backend");
#endif

      p.Cell("IVKeyboardControl / IWheelControl", 3);
      p.Add(new IWheelControl(IRECT()), [](const IRECT& r) { return r.GetFromLeft(30.f); });
      p.Tip("IWheelControl: a pitch bend wheel that springs back to the centre");
      p.Add(new IWheelControl(IRECT(), IMidiMsg::kModWheel), [](const IRECT& r) { return r.GetReducedFromLeft(35.f).GetFromLeft(30.f); });
      p.Tip("IWheelControl linked to the mod wheel MIDI CC");
      p.Add(new IVKeyboardControl(IRECT(), 36, 72), [](const IRECT& r) { return r.GetReducedFromLeft(70.f); })
      ->SetActionFunction([this](IControl*) { FlashBlueLED(); });
      p.Tip("IVKeyboardControl: an on-screen MIDI keyboard. Notes also flash the blue LED on the Meters page");

      p.Cell(nullptr, 2);
      p.Add(new IVBakedPresetManagerControl(IRECT(), "IVBakedPresetManagerControl", style), stack(2, 0, 360.f, 60.f), kNoTag, kVGroup);
      p.Tip("IVBakedPresetManagerControl: steps through or picks the factory presets compiled into the plug-in");
#if !defined OS_WEB && !defined OS_IOS
      WDL_String presetPath;
      DesktopPath(presetPath);
      p.Add(new IVDiskPresetManagerControl(IRECT(), presetPath.Get(), "vstpreset", true, "IVDiskPresetManagerControl (Desktop)", style), stack(2, 1, 360.f, 60.f), kNoTag, kVGroup);
      p.Tip("IVDiskPresetManagerControl: browses preset files in a folder, here the Desktop");
#endif
    });

    IControl* pMainTabs = pGraphics->AttachControl(new IVTabbedPagesControl(pagesArea,
    {
      {"Knobs & Sliders", pKnobsPage},
      {"Buttons & Switches", pButtonsPage},
      {"Meters & Visualizers", pMetersPage},
      {"Bitmap & SVG", pBitmapPage},
      {"Text", pTextPage},
      {"Containers & Misc", pMiscPage}
    }, "", style.WithColor(kPR, COLOR_BLACK.WithOpacity(0.1f)).WithLabelText(style.labelText.WithSize(14.f)), 30.f, 1.f));

    // macOS registers tooltip areas only for visible controls, so refresh them when the tabs show another page
    IControl* pTabSwitch = pMainTabs->As<IContainerBase>()->GetChild(0);
    pTabSwitch->SetActionFunction([showPage = pTabSwitch->GetActionFunction(), pGraphics](IControl* pCaller) {
      showPage(pCaller);
      pGraphics->UpdateTooltips();
    });

#pragma mark Style editor -
    // These controls apply to every vector control on the pages, via the kVGroup group

    pGraphics->AttachControl(new IPanelControl(styleEditorArea, COLOR_MID_GRAY));

    auto editorCell = [&](int idx) { return styleEditorArea.GetPadded(-5.f).SubRectHorizontal(7, idx).GetPadded(-5.f); };

    int slider = 0;
    const char* sliderTips[] = {
      "How much of each control's bounds its widget fills",
      "How rounded the corners of the widgets are",
      "How far the drop shadows are offset",
      "How thick the frames are",
      "Rotates the widgets of the controls that support it"
    };

    for (auto label : {"Widget Frac", "Roundness", "Shadow Offset", "Frame Thickness", "Angle"})
    {
      IControl* pSlider = pGraphics->AttachControl(new IVSliderControl(editorCell(0).SubRectVertical(5, slider), [pGraphics, slider](IControl* pCaller) {
        SplashClickActionFunc(pCaller);
        const float val = static_cast<float>(pCaller->GetValue());

        pGraphics->ForControlInGroup(kVGroup, [val, slider](IControl* pControl) {
          IVectorBase* pVControl = pControl->As<IVectorBase>();

          switch (slider) {
            case 0 : pVControl->SetWidgetFrac(val); break;
            case 1 : pVControl->SetRoundness(val); break;
            case 2 : pVControl->SetShadowOffset(val * 5.f); break;
            case 3 : pVControl->SetFrameThickness(val * 5.f); break;
            case 4 : pVControl->SetAngle(val * 360.f); break;
            default: break;
          }
        });
      }, label, style, true, EDirection::Horizontal));
      pSlider->SetValue(slider == 0 ? 1.f : 0.f);
      pSlider->SetTooltip(sliderTips[slider]);

      slider++;
    }

    int toggle = 0;
    const char* styleToggleTips[] = {
      "Draw a frame around each widget",
      "Draw drop shadows",
      "Draw widgets embossed",
      "Show the labels of the controls",
      "Show the values of the controls"
    };

    for (auto label : {"Frame", "Shadows", "Emboss", "Show Label", "Show Value"})
    {
      pGraphics->AttachControl(new CheckBox(editorCell(1).SubRectVertical(5, toggle).GetMidVPadded(11.f), label, [pGraphics, toggle](IControl* pCaller) {
        const bool val = pCaller->GetValue() > 0.5;

        pGraphics->ForControlInGroup(kVGroup, [val, toggle](IControl* pControl) {
          IVectorBase* pVControl = pControl->As<IVectorBase>();

          switch (toggle) {
            case 0 : pVControl->SetDrawFrame(val); break;
            case 1 : pVControl->SetDrawShadows(val); break;
            case 2 : pVControl->SetEmboss(val); break;
            case 3 : pVControl->SetShowLabel(val); break;
            case 4 : pVControl->SetShowValue(val); break;
            default: break;
          }
        });
      }, toggle != 2))->SetTooltip(styleToggleTips[toggle]);

      toggle++;
    }

    toggle = 0;
    const char* optionTips[] = {
      "Disable every control on the pages",
      "Show a bubble with the value while dragging a control linked to the Gain parameter",
      "Use the platform's text entry instead of the IGraphics ITextEntryControl",
      "Use platform menus instead of the IGraphics IPopupMenuControl",
      "Use the platform's color picker instead of the IGraphics IColorPickerControl",
      "Show an IFPSDisplayControl with the frame rate of the UI"
    };

    for (auto label : {"Disable", "Show Bubble", "OS Text Entry", "OS Menu", "OS Color", "FPS Display"})
    {
      pGraphics->AttachControl(new CheckBox(editorCell(2).SubRectVertical(6, toggle).GetMidVPadded(10.f), label, [pGraphics, toggle](IControl* pCaller) {
        const bool state = pCaller->GetValue() > 0.5;

        switch (toggle) {
          case 0:
            // Only the controls on the pages, not the tabs or the style editor
            pGraphics->ForStandardControlsFunc([state](IControl* pControl) {
              if (IControl* pParent = pControl->GetParent(); pParent && pParent->As<GridPage>())
                pControl->SetDisabled(state);
            });
            break;
          case 1:
            pGraphics->ForStandardControlsFunc([pCaller, state](IControl* pControl) {
              if (pControl != pCaller && pControl->GetParamIdx() == kParamGain)
                pControl->SetActionFunction(state ? ShowBubbleHorizontalActionFunc : nullptr);
            });
            break;
          case 2:
            if (state)
              pGraphics->RemoveTextEntryControl();
            else
              pGraphics->AttachTextEntryControl();
            break;
          case 3:
            if (state)
              pGraphics->RemovePopupMenuControl();
            else
              pGraphics->AttachPopupMenuControl();
            break;
          case 4:
            if (state)
              pGraphics->RemoveColorPickerControl();
            else
              pGraphics->AttachColorPickerControl();
            break;
          case 5:
            pGraphics->ShowFPSDisplay(state);
            break;
          default:
            break;
        }
      }))->SetTooltip(optionTips[toggle]);

      toggle++;
    }

    pGraphics->AttachControl(new IVRadioButtonControl(editorCell(3), [pGraphics](IControl* pCaller) {
      SplashClickActionFunc(pCaller);
      EVShape shape = (EVShape) pCaller->As<IVRadioButtonControl>()->GetSelectedIdx();
      pGraphics->ForControlInGroup(kVGroup, [shape](IControl* pControl) {
        pControl->As<IVectorBase>()->SetShape(shape);
      });
    }, {"Rect", "Ellipse", "Triangle", "EndsRounded", "AllRounded"}, "Shape", style, EVShape::Ellipse, EDirection::Vertical, 10.f))
    ->SetTooltip("The shape of buttons and handles");

    pGraphics->AttachControl(new IVColorSwatchControl(editorCell(4), "ColorSpec", [pGraphics](int cell, IColor color) {
      pGraphics->ForControlInGroup(kVGroup, [cell, color](IControl* pControl) {
        pControl->As<IVectorBase>()->SetColor(static_cast<EVColor>(cell), color);
      });
    }, style, IVColorSwatchControl::ECellLayout::kVertical))
    ->SetTooltip("The colors of an IVStyle. Click one to change it on every vector control");

    const IRECT colorsCell = editorCell(5);

    pGraphics->AttachControl(new IVColorSwatchControl(colorsCell.SubRectVertical(4, 0), "", [pGraphics](int cell, IColor color) {
      // The background is the bottom layer, so it must be opaque. Otherwise whatever was drawn before (e.g. a color picker) shows through it
      color.A = 255;
      pGraphics->GetControlWithTag(kCtrlTagBackgroundSwatch)->As<IVColorSwatchControl>()->SetColor(kBG, color);
      pGraphics->GetBackgroundControl()->As<IPanelControl>()->SetPattern(color);
    }, style.WithColors({COLOR_GRAY}), IVColorSwatchControl::ECellLayout::kVertical, {kBG}, {"Background"}), kCtrlTagBackgroundSwatch)
    ->SetTooltip("The background color of the window");

    pGraphics->AttachControl(new IVColorSwatchControl(colorsCell.SubRectVertical(4, 1), "", [pGraphics](int cell, IColor color) {
      pGraphics->ForControlInGroup(kVGroup, [color](IControl* pControl) {
        IVectorBase* pVControl = pControl->As<IVectorBase>();
        IText newText = pVControl->GetStyle().labelText.WithFGColor(color);
        pVControl->SetStyle(pVControl->GetStyle().WithLabelText(newText));
        pControl->SetText(newText);
        pControl->SetDirty(false);
      });
    }, style.WithColor(kBG, DEFAULT_TEXT_FGCOLOR), IVColorSwatchControl::ECellLayout::kVertical, {kBG}, {"Label Text"}))
    ->SetTooltip("The color of the controls' labels");

    pGraphics->AttachControl(new IVColorSwatchControl(colorsCell.SubRectVertical(4, 2), "", [pGraphics](int cell, IColor color) {
      pGraphics->ForControlInGroup(kVGroup, [color](IControl* pControl) {
        IVectorBase* pVControl = pControl->As<IVectorBase>();
        IText newText = pVControl->GetStyle().valueText.WithFGColor(color);
        pVControl->SetStyle(pVControl->GetStyle().WithValueText(newText));
        pControl->SetDirty(false);
      });
    }, style.WithColor(kBG, DEFAULT_TEXT_FGCOLOR), IVColorSwatchControl::ECellLayout::kVertical, {kBG}, {"Value Text"}))
    ->SetTooltip("The color of the controls' values");

    pGraphics->AttachControl(new IVButtonControl(colorsCell.SubRectVertical(4, 3).FracRectHorizontal(0.5f), SplashClickActionFunc, "Label font...", style.WithDrawShadows(false)))
    ->SetAnimationEndActionFunction([pGraphics](IControl*) { PromptForFont(pGraphics, false); })
    ->SetTooltip("Load a TTF file for the labels");

    pGraphics->AttachControl(new IVButtonControl(colorsCell.SubRectVertical(4, 3).FracRectHorizontal(0.5f, true), SplashClickActionFunc, "Value font...", style.WithDrawShadows(false)))
    ->SetAnimationEndActionFunction([pGraphics](IControl*) { PromptForFont(pGraphics, true); })
    ->SetTooltip("Load a TTF file for the values");

    const IRECT sizesCell = editorCell(6);

    auto setTextSize = [pGraphics](IControl* pCaller, bool valueText) {
      const float newSize = (float) pCaller->As<IVNumberBoxControl>()->GetRealValue();
      pGraphics->ForControlInGroup(kVGroup, [newSize, valueText](IControl* pControl) {
        IVectorBase* pVControl = pControl->As<IVectorBase>();
        const IVStyle& style = pVControl->GetStyle();

        if (valueText)
        {
          IText newText = style.valueText.WithSize(newSize);
          pVControl->SetStyle(style.WithValueText(newText));
          pControl->SetText(newText);
        }
        else
        {
          pVControl->SetStyle(style.WithLabelText(style.labelText.WithSize(newSize)));
        }

        pControl->OnResize();
        pControl->SetDirty(false);
      });
    };

    SetTooltipDeep(pGraphics->AttachControl(new IVNumberBoxControl(sizesCell.SubRectVertical(3, 0), kNoParameter, [setTextSize](IControl* pCaller) { setTextSize(pCaller, false); },
                                                    "Label Size", style, false, (double) style.labelText.mSize, 6., 100.)),
                   "The text size of the controls' labels");
    SetTooltipDeep(pGraphics->AttachControl(new IVNumberBoxControl(sizesCell.SubRectVertical(3, 1), kNoParameter, [setTextSize](IControl* pCaller) { setTextSize(pCaller, true); },
                                                    "Value Size", style, false, (double) style.valueText.mSize, 6., 100.)),
                   "The text size of the controls' values");

#pragma mark About Box -
    pGraphics->AttachControl(new IVButtonControl(sizesCell.SubRectVertical(3, 2).GetCentredInside(40.f), SplashClickActionFunc, ICON_FK_INFO_CIRCLE,
                                                 style.WithLabelText(forkAwesomeText.WithSize(32.f)).WithDrawFrame(false).WithDrawShadows(false), true))
    ->SetTooltip("IAboutBoxControl: shows an about box over the UI")
    ->SetAnimationEndActionFunction([pGraphics](IControl* pCaller){
      pGraphics->GetControlWithTag(kCtrlTagAboutBox)->As<IAboutBoxControl>()->Show();
    });

    pGraphics->AttachControl(new IAboutBoxControl(pGraphics->GetBounds(),
            COLOR_BLACK.WithOpacity(0.95f),
            // AttachFunc
            [](IContainerBase* pParent, const IRECT& r) {
              pParent->AddChildControl(new ITextControl(IRECT(), "IPlugControls Example", {DEFAULT_TEXT_SIZE * 5, COLOR_WHITE}));
              WDL_String versionStr {"Version "};
              versionStr.Append(PLUG_VERSION_STR);
              pParent->AddChildControl(new IVLabelControl(IRECT(), versionStr.Get()));
              pParent->AddChildControl(new IVLabelControl(IRECT(), "IAboutBoxControl"));
              pParent->AddChildControl(new IURLControl(IRECT(),
                                                        "https://iplug2.github.io",
                                                        "https://iplug2.github.io", {DEFAULT_TEXT_SIZE, COLOR_WHITE}));
            },
            // ResizeFunc
            [](IContainerBase* pParent, const IRECT& r) {
              const auto logo = r.GetFromTop(300).GetCentredInside(r.W(), 100);
              const auto links = logo.GetVShifted(100);
              pParent->GetChild(0)->SetTargetAndDrawRECTs(logo);
              pParent->GetChild(1)->SetTargetAndDrawRECTs(links.SubRectVertical(4, 0));
              pParent->GetChild(2)->SetTargetAndDrawRECTs(links.SubRectVertical(4, 2));
              pParent->GetChild(3)->SetTargetAndDrawRECTs(links.SubRectVertical(4, 3));
            }), kCtrlTagAboutBox)->Hide(true);
  };
#endif
}

#if IPLUG_EDITOR
void IPlugControls::FlashBlueLED()
{
  GetUI()->GetControlWithTag(kCtrlTagBlueLED)->As<ILEDControl>()->TriggerWithDecay(1000);
}

void IPlugControls::OnMidiMsgUI(const IMidiMsg& msg)
{
  if(GetUI())
  {
    switch (msg.StatusMsg()) {
      case iplug::IMidiMsg::kNoteOn:
        FlashBlueLED();
        break;
      default:
        break;
    }
  }
}

void IPlugControls::OnUIOpen()
{
  Plugin::OnUIOpen(); // sends the current parameter values to the controls

#if IPLUG_DSP
  SendSpectrumSettingsToUI();
#endif
}

void IPlugControls::OnUIClose()
{
  // store the background pattern. No modifications to other controls are stored, and this would also need to be serialized in plugin state, for recall!
  mBGControlPattern = GetUI()->GetBackgroundControl()->As<IPanelControl>()->GetPattern();
}

#endif

#if IPLUG_DSP
void IPlugControls::OnIdle()
{
  mScopeSender.TransmitData(*this);
  mMeterSender.TransmitData(*this);
  mRTTextSender.TransmitData(*this);
  mDisplaySender.TransmitData(*this);
  mPeakAvgMeterSender.TransmitData(*this);
  mLEDMeterSender.TransmitData(*this);
  mBitmapMeterSender.TransmitData(*this);
  mSpectrumSender.TransmitData(*this);
  mBarGraphSpectrumSender.TransmitData(*this);

  float val = std::fabs(mLastOutputData.vals[0]);
  SendControlValueFromDelegate(kCtrlTagRedLED, std::copysign(val, mLastOutputData.vals[0]));
  SendControlValueFromDelegate(kCtrlTagGreenLED, std::copysign(val, -mLastOutputData.vals[0]));
}

void IPlugControls::OnReset()
{
  mPeakAvgMeterSender.Reset(GetSampleRate());
  mLEDMeterSender.Reset(GetSampleRate());
  mBitmapMeterSender.Reset(GetSampleRate());
  SendSpectrumSettingsToUI();
}

bool IPlugControls::OnMessage(int msgTag, int ctrlTag, int dataSize, const void* pData)
{
  // The spectrum analyzers' menus send these without a control tag, so the setting is applied to both senders and both controls
  using TSpectrumSender = decltype(mSpectrumSender);

  switch (msgTag)
  {
    case IVSpectrumAnalyzerControl<>::kMsgTagFFTSize:
    {
      const int fftSize = *static_cast<const int*>(pData);
      mSpectrumSender.SetFFTSize(fftSize);
      mBarGraphSpectrumSender.SetFFTSize(fftSize);
      break;
    }
    case IVSpectrumAnalyzerControl<>::kMsgTagOverlap:
    {
      const int overlap = *static_cast<const int*>(pData);
      mSpectrumSender.SetFFTSizeAndOverlap(mSpectrumSender.GetFFTSize(), overlap);
      mBarGraphSpectrumSender.SetFFTSizeAndOverlap(mBarGraphSpectrumSender.GetFFTSize(), overlap);
      break;
    }
    case IVSpectrumAnalyzerControl<>::kMsgTagWindowType:
    {
      const auto windowType = static_cast<TSpectrumSender::EWindowType>(*static_cast<const int*>(pData));
      mSpectrumSender.SetWindowType(windowType);
      mBarGraphSpectrumSender.SetWindowType(windowType);
      break;
    }
    default:
      return false;
  }

  // Only the analyzer whose menu was used has updated itself, so bring both up to date with the senders
  SendSpectrumSettingsToUI();
  return true;
}

void IPlugControls::SendSpectrumSettingsToUI()
{
  const double sr = GetSampleRate();
  const int fftSize = mSpectrumSender.GetFFTSize();
  const int overlap = mSpectrumSender.GetOverlap();
  const int windowType = static_cast<int>(mSpectrumSender.GetWindowType());

  for (int ctrlTag : {kCtrlTagSpectrum, kCtrlTagBarGraphSpectrum})
  {
    SendControlMsgFromDelegate(ctrlTag, IVSpectrumAnalyzerControl<>::kMsgTagSampleRate, sizeof(double), &sr);
    SendControlMsgFromDelegate(ctrlTag, IVSpectrumAnalyzerControl<>::kMsgTagFFTSize, sizeof(int), &fftSize);
    SendControlMsgFromDelegate(ctrlTag, IVSpectrumAnalyzerControl<>::kMsgTagOverlap, sizeof(int), &overlap);
    SendControlMsgFromDelegate(ctrlTag, IVSpectrumAnalyzerControl<>::kMsgTagWindowType, sizeof(int), &windowType);
  }
}

void IPlugControls::ProcessBlock(sample** inputs, sample** outputs, int nFrames)
{
  const double sr = GetSampleRate();
  const double phaseIncr1 = (1. / sr) * GetParam(kParamFreq1)->Value();
  const double phaseIncr2 = (1. / sr) * GetParam(kParamFreq2)->Value();

  // Two slow LFOs drive the meters, scope and display
  for (int s = 0; s < nFrames; s++) {
    outputs[0][s] = cos(mPhase1 += phaseIncr1);
    outputs[1][s] = sin(mPhase2 += phaseIncr2);
  }

  mDisplaySender.ProcessBlock(outputs, nFrames, kCtrlTagDisplay);
  mScopeSender.ProcessBlock(outputs, nFrames, kCtrlTagScope);
  mMeterSender.ProcessBlock(outputs, nFrames, kCtrlTagMeter);
  mPeakAvgMeterSender.ProcessBlock(outputs, nFrames, kCtrlTagPeakAvgMeter);
  mLEDMeterSender.ProcessBlock(outputs, nFrames, kCtrlTagLEDMeter);
  mBitmapMeterSender.ProcessBlock(outputs, nFrames, kCtrlTagBitmapMeter);

  mLastOutputData.vals[0] = (float) outputs[0][0]; // just take first value in block

  mRTTextSender.PushData(mLastOutputData);

  // The spectrum analyzers get sines that the LFOs sweep from 100 Hz to 6.4 kHz.
  // The output buffers are reused to hold them, since they are silenced afterwards anyway
  for (int s = 0; s < nFrames; s++) {
    const double sweepFreq1 = 100. * std::pow(2., 3. * (1. + outputs[0][s]));
    const double sweepFreq2 = 100. * std::pow(2., 3. * (1. + outputs[1][s]));
    mSweepPhase += sweepFreq1 / sr;
    mSweepPhase2 += sweepFreq2 / sr;
    outputs[0][s] = 0.5 * std::sin(2. * PI * mSweepPhase);
    outputs[1][s] = 0.5 * std::sin(2. * PI * mSweepPhase2);
  }

  mSweepPhase -= std::floor(mSweepPhase);
  mSweepPhase2 -= std::floor(mSweepPhase2);

  mSpectrumSender.ProcessBlock(outputs, nFrames, kCtrlTagSpectrum);
  mBarGraphSpectrumSender.ProcessBlock(outputs, nFrames, kCtrlTagBarGraphSpectrum);

  for (int s = 0; s < nFrames; s++) {
    outputs[0][s] = 0.;
    outputs[1][s] = 0.;
  }
}
#endif

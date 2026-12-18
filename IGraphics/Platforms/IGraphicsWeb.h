/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

#pragma once

#include <emscripten.h>
#include <emscripten/val.h>
#include <emscripten/bind.h>
#include <emscripten/html5.h>

#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>
#include <string>

#include "IPlugPlatform.h"

#include "IGraphics_select.h"

using namespace emscripten;

BEGIN_IPLUG_NAMESPACE
BEGIN_IGRAPHICS_NAMESPACE

static val GetPreloadedImages()
{
  return val::global("Browser")["preloadedImages"];
}

extern void GetScreenDimensions(int& width, int& height);

/** IGraphics platform class for the web
* @ingroup PlatformClasses */
class IGraphicsWeb final : public IGRAPHICS_DRAW_CLASS
{
  class Font;
  class FileFont;
  class MemoryFont;
public:
  /** Constructor
   * @param dlg The editor delegate
   * @param w Width in logical pixels
   * @param h Height in logical pixels
   * @param fps Frames per second (0 = use default)
   * @param scale Draw scale
   * @param canvas Optional canvas element. If undefined, falls back to document.getElementById("canvas") */
  IGraphicsWeb(IGEditorDelegate& dlg, int w, int h, int fps, float scale, val canvas = val::undefined());
  ~IGraphicsWeb();

  /** Get the canvas element for this instance */
  val GetCanvas() const { return mCanvas; }

  /** Check if this instance is running inside Shadow DOM */
  bool IsInShadowDOM() const { return mInShadowDOM; }

  void DrawResize() override;
  void PostResize() override;

  const char* GetPlatformAPIStr() override { return "WEB"; }

  void HideMouseCursor(bool hide, bool lock) override;
  void MoveMouseCursor(float x, float y) override { /* NOT SUPPORTABLE*/ }
  ECursor SetMouseCursor(ECursor cursorType) override;
  void GetMouseLocation(float& x, float&y) const override;

  void ForceEndUserEdit() override;
  void* OpenWindow(void* pParent) override;
  void CloseWindow() override {} // TODO:
  void* GetWindow() override { return nullptr; } // TODO:
  bool WindowIsOpen() override { return GetWindow(); } // TODO: ??
  bool GetTextFromClipboard(WDL_String& str) override { str.Set(mClipboardText.Get()); return true; }
  bool SetTextInClipboard(const char* str) override { mClipboardText.Set(str); return true; }
  void UpdateTooltips() override {} // TODO:
  EMsgBoxResult ShowMessageBox(const char* str, const char* title, EMsgBoxType type, IMsgBoxCompletionHandlerFunc completionHandler) override;
  
  void PromptForFile(WDL_String& filename, WDL_String& path, EFileAction action, const char* ext, IFileDialogCompletionHandlerFunc completionHandler) override;
  void PromptForDirectory(WDL_String& path, IFileDialogCompletionHandlerFunc completionHandler) override;
  bool OpenURL(const char* url, const char* msgWindowTitle, const char* confirmMsg, const char* errMsgOnFailure) override;

  bool PlatformSupportsMultiTouch() const override { return true; }
  
  //IGraphicsWeb
  static void OnMainLoopTimer();
  double mPrevX = 0.;
  double mPrevY = 0.;

  // Called from the browser popover callback when the menu is selected or dismissed.
  void OnPopupMenuSelectedAsync(const char* path);

  // Called when the platform text entry closes. The string is ignored unless commit is true.
  void OnTextEntryFinished(const char* str, bool commit);
  
protected:
  IPopupMenu* CreatePlatformPopupMenu(IPopupMenu& menu, const IRECT bounds, bool& isAsync) override;
  bool CreatePlatformColorPicker(IColor& color, const char* str, IColorPickerHandlerFunc func) override;
  void CreatePlatformTextEntry(int paramIdx, const IText& text, const IRECT& bounds, int length, const char* str) override;
    
private:
  /** A font loaded by IGraphics, as used by the platform text entry */
  struct WebFont
  {
    PlatformFontPtr mFont;              // Set until the font data has been handed to the browser
    std::string mFamily = "sans-serif"; // CSS font-family
    double mEMRatio = 0.85;             // IText sizes are line heights, CSS font sizes are EMs
  };

  const WebFont& GetWebFont(const char* fontID);

  void RegisterCanvasEvents();
  void UnregisterCanvasEvents();

  PlatformFontPtr LoadPlatformFont(const char* fontID, const char* fileNameOrResID) override;
  PlatformFontPtr LoadPlatformFont(const char* fontID, const char* fontName, ETextStyle style) override;
  PlatformFontPtr LoadPlatformFont(const char* fontID, void* pData, int dataSize) override;
  void CachePlatformFont(const char* fontID, const PlatformFontPtr& font) override {}

  WDL_String mClipboardText;
  val mPointer = val::undefined();        // Per-canvas pointer lock and capture handlers
  val mCanvas = val::undefined();         // Canvas element reference
  val mRootNode = val::undefined();       // Document or ShadowRoot containing the canvas
  bool mInShadowDOM = false;              // True if canvas is inside a Shadow DOM
  std::string mCanvasSelector;            // Unique CSS selector for this instance's canvas
  std::unordered_map<std::string, WebFont> mWebFonts; // Keyed by font ID
  IPopupMenu* mCurrentPopupMenu = nullptr; // Current async platform popup menu
};

END_IGRAPHICS_NAMESPACE
END_IPLUG_NAMESPACE

// Instance registry for multi-instance support (Shadow DOM / web components).
// Defined in IGraphicsWeb.cpp so that builds which compile IGraphicsWeb.cpp
// without an IGraphics plugin (e.g. the WebView UI module) still link.
extern std::vector<iplug::igraphics::IGraphicsWeb*> gGraphicsInstances;
void RegisterGraphicsInstance(iplug::igraphics::IGraphicsWeb* pGraphics);
void UnregisterGraphicsInstance(iplug::igraphics::IGraphicsWeb* pGraphics);

// Canvas event entry points defined in IGraphicsWeb.cpp (CSS pixel coordinates)
extern "C" void iGraphicsMouseCallback(void* pGraphics, int eventType, double x, double y, double dx, double dy, int buttons, int button, int shift, int ctrl, int alt);
extern "C" void iGraphicsWheelCallback(void* pGraphics, double x, double y, double deltaY, int shift, int ctrl, int alt);

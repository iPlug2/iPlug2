/*
 ==============================================================================
 
 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.
 
 See LICENSE.txt for  more info.
 
 ==============================================================================
*/

#pragma once

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>

#include "IPlugEditorDelegate.h"

/**
 * @file
 * @copydoc MGFXEditorDelegate
 */

namespace mgfx { class WidgetContext; }

BEGIN_IPLUG_NAMESPACE

/** How the design size is fitted to the editor: scaled uniformly and centred. Anything outside the design area is
 * still part of the window, so a background can fill it */
struct MGFXEditorFit
{
  float scale = 1.f;
  float x = 0.f; // where the design area starts, in the same units as the editor's size
  float y = 0.f;

  MGFXEditorFit(float editorW, float editorH, float designW, float designH)
  : scale(std::max(std::min(editorW / designW, editorH / designH), 0.001f))
  , x(std::floor((editorW - designW * scale) * 0.5f))
  , y(std::floor((editorH - designH * scale) * 0.5f))
  {}
};

/** Owns whatever an MGFX editor needs apart from needs apart from its widgets. Destroyed before the widgets and the window */
class MGFXEditorUI
{
public:
  virtual ~MGFXEditorUI() = default;

  /** Called on the main thread before each frame. The editor redraws continuously when there is an MGFXEditorUI
   *  @param dt Seconds since the previous frame */
  virtual void OnFrame(double dt) = 0;
};

/** An editor delegate base class that uses MGFX for the UI. It hosts a widget tree in a native view (NSView/UIView) and
 * links widgets to parameters by index. To use it, define MGFX_EDITOR_DELEGATE and NO_IGRAPHICS, compile
 * IPlugMGFXEditorDelegate.mm with ARC, link MGFX and set mLayoutFunc in the plug-in's constructor.
 * Everything, including rendering, happens on the main thread, so widgets need no locking.
 *
 * Resizing scales the design. Hosts can resize the editor if PLUG_HOST_RESIZE is 1, between PLUG_MIN_WIDTH/HEIGHT and
 * PLUG_MAX_WIDTH/HEIGHT, and mCornerResizer adds a handle for the user. To keep the size with the plug-in's state, call
 * SerializeEditorState() and UnserializeEditorState() from SerializeState() and UnserializeState().
* @ingroup EditorDelegates */
class MGFXEditorDelegate : public IEditorDelegate
{
public:
  /** Called when the editor opens, in order to populate WidgetContext::root(). Coordinates are in the
   *  w * h (PLUG_WIDTH * PLUG_HEIGHT) design size
   *  @return An optional object for animation, or nullptr to redraw only when a widget changes */
  using LayoutFunc = std::function<std::unique_ptr<MGFXEditorUI>(mgfx::WidgetContext& ctx, float w, float h)>;

  MGFXEditorDelegate(int nParams);
  virtual ~MGFXEditorDelegate();

  //IEditorDelegate
  void* OpenWindow(void* pParent) override;
  void CloseWindow() override;
  void SendParameterValueFromDelegate(int paramIdx, double value, bool normalized) override;
  void OnParentWindowResize(int width, int height) override;
  bool ConstrainEditorResize(int& w, int& h) const override;
  bool SerializeEditorState(IByteChunk& chunk) const override;
  int UnserializeEditorState(const IByteChunk& chunk, int startPos) override;

  /** Ask the host to resize the editor, as if the user had. The size is constrained, and applied before the next frame */
  void ResizeEditor(int width, int height);

  /** @return What mLayoutFunc returned, or nullptr if the editor is closed */
  MGFXEditorUI* GetMGFXEditorUI() const;

protected:
  LayoutFunc mLayoutFunc;

  /** Set to true in the constructor for a handle in the bottom right corner. It isn't shown on iOS or
   *  in AUv3, which don't support it, or in the standalone app if PLUG_HOST_RESIZE is 1, because its window has one */
  bool mCornerResizer = false;

private:
  struct Impl;
  std::shared_ptr<Impl> mImpl;
};

END_IPLUG_NAMESPACE

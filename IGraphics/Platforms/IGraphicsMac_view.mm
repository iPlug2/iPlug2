/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

#import <QuartzCore/QuartzCore.h>

#if defined IGRAPHICS_METAL || defined IGRAPHICS_GLES2 || defined IGRAPHICS_GLES3
#import <Metal/Metal.h>
#endif

#include "wdlutf8.h"

#import "IGraphicsMac_view.h"
#include "IControl.h"
#include "IPlugParameter.h"
#include "IPlugLogger.h"

using namespace iplug;
using namespace igraphics;

static int MacKeyCodeToVK(int code)
{
  switch (code)
  {
    case 51: return kVK_BACK;
    case 65: return kVK_DECIMAL;
    case 67: return kVK_MULTIPLY;
    case 69: return kVK_ADD;
    case 71: return kVK_NUMLOCK;
    case 75: return kVK_DIVIDE;
    case 76: return kVK_RETURN | 0x8000;
    case 78: return kVK_SUBTRACT;
    case 81: return kVK_SEPARATOR;
    case 82: return kVK_NUMPAD0;
    case 83: return kVK_NUMPAD1;
    case 84: return kVK_NUMPAD2;
    case 85: return kVK_NUMPAD3;
    case 86: return kVK_NUMPAD4;
    case 87: return kVK_NUMPAD5;
    case 88: return kVK_NUMPAD6;
    case 89: return kVK_NUMPAD7;
    case 91: return kVK_NUMPAD8;
    case 92: return kVK_NUMPAD9;
    case 96: return kVK_F5;
    case 97: return kVK_F6;
    case 98: return kVK_F7;
    case 99: return kVK_F3;
    case 100: return kVK_F8;
    case 101: return kVK_F9;
    case 109: return kVK_F10;
    case 103: return kVK_F11;
    case 111: return kVK_F12;
    case 114: return kVK_INSERT;
    case 115: return kVK_HOME;
    case 117: return kVK_DELETE;
    case 116: return kVK_PRIOR;
    case 118: return kVK_F4;
    case 119: return kVK_END;
    case 120: return kVK_F2;
    case 121: return kVK_NEXT;
    case 122: return kVK_F1;
    case 123: return kVK_LEFT;
    case 124: return kVK_RIGHT;
    case 125: return kVK_DOWN;
    case 126: return kVK_UP;
    case 0x69: return kVK_F13;
    case 0x6B: return kVK_F14;
    case 0x71: return kVK_F15;
    case 0x6A: return kVK_F16;
  }
  return kVK_NONE;
}

static int MacKeyEventToVK(NSEvent* pEvent, int& flag)
{
  int code = kVK_NONE;
  
  const NSInteger mod = [pEvent modifierFlags];
  
  if (mod & NSShiftKeyMask) flag |= kFSHIFT;
  if (mod & NSCommandKeyMask) flag |= kFCONTROL;
  if (mod & NSAlternateKeyMask) flag |= kFALT;
  if ((mod & NSControlKeyMask) /*&& !IsRightClickEmulateEnabled()*/) flag |= kFLWIN;

  int rawcode = [pEvent keyCode];
  
  code = MacKeyCodeToVK(rawcode);
  if (code == kVK_NONE)
  {
    NSString *str = NULL;
    
    if (!str || ![str length]) str = [pEvent charactersIgnoringModifiers];
    
    if (!str || ![str length])
    {
      if (!code)
      {
        code = 1024 + rawcode; // raw code
        flag |= kFVIRTKEY;
      }
    }
    else
    {
      code = [str characterAtIndex:0];
      if (code >= NSF1FunctionKey && code <= NSF24FunctionKey)
      {
        flag |= kFVIRTKEY;
        code += static_cast<int>(kVK_F1) - static_cast<int>(NSF1FunctionKey);
      }
      else
      {
        if (code >= 'a' && code <= 'z') code += 'A'-'a';
        if (code == 25 && (flag & kFSHIFT)) code = kVK_TAB;
        if (isalnum(code) || code==' ' || code == '\r' || code == '\n' || code ==27 || code == kVK_TAB) flag |= kFVIRTKEY;
      }
    }
  }
  else
  {
    flag |= kFVIRTKEY;
    if (code == 8) code = '\b';
  }
  
  if (!(flag & kFVIRTKEY)) flag &= ~kFSHIFT;
  
  return code;
}

#ifndef IGRAPHICS_MENU_RCVR
#warning The iPlug2 Obj-C namespace is not customized. Did you forget to include IPlugOBJCPrefix.pch?
#endif

@implementation IGRAPHICS_MENU_RCVR

- (NSMenuItem*) menuItem
{
  return nsMenuItem;
}

- (void) onMenuSelection:(id) sender
{
  nsMenuItem = sender;
}

@end

@implementation IGRAPHICS_MENU

- (id) initWithIPopupMenuAndReceiver: (IPopupMenu*) pMenu : (NSView*) pView
{
  [self initWithTitle: @""];

  NSMenuItem* nsMenuItem = nil;
  NSMutableString* nsMenuItemTitle = nil;

  [self setAutoenablesItems:NO];

  int numItems = pMenu->NItems();

  for (int i = 0; i < numItems; ++i)
  {
    IPopupMenu::Item* pMenuItem = pMenu->GetItem(i);

    nsMenuItemTitle = [[[NSMutableString alloc] initWithUTF8String:pMenuItem->GetText()] autorelease];

    if (pMenu->GetPrefix())
    {
      NSString* prefixString = 0;

      switch (pMenu->GetPrefix())
      {
        case 0: prefixString = [NSString stringWithUTF8String:""]; break;
        case 1: prefixString = [NSString stringWithFormat:@"%1d: ", i+1]; break;
        case 2: prefixString = [NSString stringWithFormat:@"%02d: ", i+1]; break;
        case 3: prefixString = [NSString stringWithFormat:@"%03d: ", i+1]; break;
      }

      [nsMenuItemTitle insertString:prefixString atIndex:0];
    }

    if (pMenuItem->GetIsSeparator())
    {
      [self addItem:[NSMenuItem separatorItem]];
    }
    else if (pMenuItem->GetSubmenu())
    {
      nsMenuItem = [self addItemWithTitle:nsMenuItemTitle action:nil keyEquivalent:@""];
      NSMenu* subMenu = [[IGRAPHICS_MENU alloc] initWithIPopupMenuAndReceiver:pMenuItem->GetSubmenu() :pView];
      [self setSubmenu: subMenu forItem:nsMenuItem];
      [subMenu release];
    }
    else
    {
      nsMenuItem = [self addItemWithTitle:nsMenuItemTitle action:@selector(onMenuSelection:) keyEquivalent:@""];
      
      [nsMenuItem setTarget:pView];
    }
    
    if (nsMenuItem && !pMenuItem->GetIsSeparator())
    {
      [nsMenuItem setIndentationLevel:pMenuItem->GetIsTitle() ? 1 : 0 ];
      [nsMenuItem setEnabled:pMenuItem->GetEnabled() ? YES : NO];
      [nsMenuItem setState:pMenuItem->GetChecked() ? NSOnState : NSOffState];
    }
  }

  mIPopupMenu = pMenu;

  return self;
}

- (IPopupMenu*) iPopupMenu
{
  return mIPopupMenu;
}

@end

@implementation IGRAPHICS_TEXTFIELD

- (bool) becomeFirstResponder;
{
  bool success = [super becomeFirstResponder];
  if (success)
  {
    NSTextView *textField = (NSTextView*) [self currentEditor];
    if( [textField respondsToSelector: @selector(setInsertionPointColor:)] )
      [textField setInsertionPointColor: [self textColor]];
  }
  return success;
}

@end

// IGRAPHICS_TEXTFIELDCELL based on...

// https://red-sweater.com/blog/148/what-a-difference-a-cell-makes

// This source code is provided to you compliments of Red Sweater Software under the license as described below. NOTE: This is the MIT License.
//
// Copyright (c) 2006 Red Sweater Software
//
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

@implementation IGRAPHICS_TEXTFIELDCELL

- (NSRect) drawingRectForBounds: (NSRect) inRect
{
  // Get the parent's idea of where we should draw
  NSRect outRect = [super drawingRectForBounds:inRect];
  
  // When the text field is being
  // edited or selected, we have to turn off the magic because it screws up
  // the configuration of the field editor.  We sneak around this by
  // intercepting selectWithFrame and editWithFrame and sneaking a
  // reduced, centered rect in at the last minute.
  if (mIsEditingOrSelecting == NO)
  {
    // Get our ideal size for current text
    NSSize textSize = [self cellSize];
    
    // Center that in the proposed rect
    float heightDelta = outRect.size.height - textSize.height;
    
    outRect.size.height -= heightDelta;
    outRect.origin.y += (heightDelta / 2);
  }
  
  return outRect;
}

- (void) selectWithFrame: (NSRect) aRect inView: (NSView*) controlView editor: (NSText*) textObj delegate: (id) anObject start: (NSInteger) selStart length: (NSInteger) selLength
{
  aRect = [self drawingRectForBounds:aRect];
  mIsEditingOrSelecting = YES;
  [super selectWithFrame:aRect inView:controlView editor:textObj delegate:anObject start:selStart length:selLength];
  mIsEditingOrSelecting = NO;
}

- (void) editWithFrame: (NSRect) aRect inView: (NSView*) controlView editor: (NSText*) textObj delegate: (id) anObject event: (NSEvent*) theEvent
{
  aRect = [self drawingRectForBounds:aRect];
  mIsEditingOrSelecting = YES;
  [super editWithFrame:aRect inView:controlView editor:textObj delegate:anObject event:theEvent];
  mIsEditingOrSelecting = NO;
}
@end


@implementation IGRAPHICS_FORMATTER

- (void) dealloc
{
  [filterCharacterSet release];
  [super dealloc];
}

- (BOOL) isPartialStringValid:(NSString*) partialString newEditingString:(NSString**) newString errorDescription:(NSString**) error
{
  if (filterCharacterSet != nil)
  {
    int i = 0;
    int len = (int) [partialString length];

    for (i = 0; i < len; i++)
    {
      if (![filterCharacterSet characterIsMember:[partialString characterAtIndex:i]])
      {
        return NO;
      }
    }
  }

  if (maxLength)
  {
    if ([partialString length] > maxLength)
    {
      return NO;
    }
  }

  if (maxValue && [partialString intValue] > maxValue)
  {
    return NO;
  }

  return YES;
}

- (void) setAcceptableCharacterSet: (NSCharacterSet*) inCharacterSet
{
  [inCharacterSet retain];
  [filterCharacterSet release];
  filterCharacterSet = inCharacterSet;
}

- (void) setMaximumLength: (int) inLength
{
  maxLength = inLength;
}

- (void) setMaximumValue: (int) inValue
{
  maxValue = inValue;
}

- (NSString*) stringForObjectValue: (id) anObject
{
  if ([anObject isKindOfClass:[NSString class]])
  {
    return anObject;
  }

  return nil;
}

- (BOOL) getObjectValue: (id*) anObject forString:(NSString*) string errorDescription: (NSString **) error
{
  if (anObject && string)
  {
    *anObject = [NSString stringWithString:string];
  }

  return YES;
}
@end

#pragma mark -

extern StaticStorage<CoreTextFontDescriptor> sFontDescriptorCache;

#ifdef IGRAPHICS_ACCESSKIT
IGraphicsAccessibilityMac::IGraphicsAccessibilityMac(IGraphics& graphics, NSView* pView)
: IGraphicsAccessibility(graphics)
{
  mAdapter = accesskit_macos_adapter_new((void*) pView, false, ActionHandler, this);
}

IGraphicsAccessibilityMac::~IGraphicsAccessibilityMac()
{
  accesskit_macos_adapter_free(mAdapter);
}

void IGraphicsAccessibilityMac::UpdateIfActive(accesskit_tree_update_factory factory, void* pUserData)
{
  if (accesskit_macos_queued_events* pEvents = accesskit_macos_adapter_update_if_active(mAdapter, factory, pUserData))
    accesskit_macos_queued_events_raise(pEvents);
}

void IGraphicsAccessibilityMac::SetViewFocused(bool focused)
{
  if (focused == mViewFocused)
    return;

  mViewFocused = focused;

  if (accesskit_macos_queued_events* pEvents = accesskit_macos_adapter_update_view_focus_state(mAdapter, focused))
    accesskit_macos_queued_events_raise(pEvents);
}

NSArray* IGraphicsAccessibilityMac::GetChildren()
{
  return (NSArray*) accesskit_macos_adapter_view_children(mAdapter, ActivationHandler, this);
}

id IGraphicsAccessibilityMac::GetFocus()
{
  return (id) accesskit_macos_adapter_focus(mAdapter, ActivationHandler, this);
}

id IGraphicsAccessibilityMac::HitTest(NSPoint point)
{
  return (id) accesskit_macos_adapter_hit_test(mAdapter, point.x, point.y, ActivationHandler, this);
}
#endif

@implementation IGRAPHICS_VIEW

- (CALayer *)makeBackingLayer
{
  // CAMetalLayer is correct for both Metal and GLES - ANGLE uses Metal backend on macOS
  // NB: this file is not ARC; the caller retains, so the layer must be autoreleased
  // or it is stranded (with its drawable pool) every time the window closes
#if defined IGRAPHICS_METAL || defined IGRAPHICS_GLES2 || defined IGRAPHICS_GLES3
  return [[[CAMetalLayer alloc] init] autorelease];
#else
  return [[[CALayer alloc] init] autorelease];
#endif
}

- (id) initWithIGraphics: (IGraphicsMac*) pGraphics
{
  TRACE

  mGraphics = pGraphics;
  NSRect r = NSMakeRect(0.f, 0.f, (float) pGraphics->WindowWidth(), (float) pGraphics->WindowHeight());
  self = [super initWithFrame:r];
  
  mMouseOutDuringDrag = false;

#if defined AU_API
  [self setPostsFrameChangedNotifications:YES];
  [[NSNotificationCenter defaultCenter] addObserver:self
                                           selector:@selector(hostFrameDidChange:)
                                               name:NSViewFrameDidChangeNotification
                                             object:self];
#endif

  self.layer.frame = r;
  self.wantsLayer = YES;
  self.layer.opaque = YES;
  self.layerContentsRedrawPolicy = NSViewLayerContentsRedrawDuringViewResize;
  [self registerForDraggedTypes:[NSArray arrayWithObjects: NSFilenamesPboardType, nil]];
  
  #if defined IGRAPHICS_METAL || defined IGRAPHICS_GLES2 || defined IGRAPHICS_GLES3
  CAMetalLayer* mtlLayer = (CAMetalLayer*) self.layer;
  [mtlLayer setPixelFormat:MTLPixelFormatBGRA8Unorm];
  mtlLayer.device = [MTLCreateSystemDefaultDevice() autorelease]; // Create-rule +1, property assignment retains
  mtlLayer.framebufferOnly = YES;
  #elif defined IGRAPHICS_GL2 || defined IGRAPHICS_GL3
  NSOpenGLPixelFormatAttribute profile = NSOpenGLProfileVersionLegacy;
  #if defined IGRAPHICS_GL3
    profile = (NSOpenGLPixelFormatAttribute)NSOpenGLProfileVersion3_2Core;
  #endif
  const NSOpenGLPixelFormatAttribute attrs[] =  {
    NSOpenGLPFAAccelerated,
    NSOpenGLPFANoRecovery,
    NSOpenGLPFADoubleBuffer,
    NSOpenGLPFAAlphaSize, 8,
    NSOpenGLPFAColorSize, 24,
    NSOpenGLPFADepthSize, 0,
    NSOpenGLPFAStencilSize, 8,
    NSOpenGLPFAOpenGLProfile, profile,
    (NSOpenGLPixelFormatAttribute) 0
  };
  NSOpenGLPixelFormat* pPixelFormat = [[NSOpenGLPixelFormat alloc] initWithAttributes:attrs];
  NSOpenGLContext* pGLContext = [[NSOpenGLContext alloc] initWithFormat:pPixelFormat shareContext:nil];
  
  #ifdef DEBUG
  // CGLEnable([context CGLContextObj], kCGLCECrashOnRemovedFunctions); //SKIA_GL2 will crash
  #endif

  self.pixelFormat = pPixelFormat;
  self.openGLContext = pGLContext;
  self.wantsBestResolutionOpenGLSurface = YES;
  #endif // IGRAPHICS_GL2 || defined IGRAPHICS_GL3
  
  #if defined IGRAPHICS_GLES2 || defined IGRAPHICS_GLES3
  EGLDisplay display = eglGetPlatformDisplay(EGLenum(EGL_PLATFORM_ANGLE_ANGLE), 0, 0);
  
  if (!display) {
    DBGMSG("eglGetPlatformDisplay() returned error %i", eglGetError());
  }
  
  if (eglInitialize(display, nil, nil) == 0) {
    DBGMSG("eglInitialize() returned error %i", eglGetError());
  }
  
  const EGLint configAttribs[9] = {
    EGL_BLUE_SIZE, 8,
    EGL_GREEN_SIZE, 8,
    EGL_RED_SIZE, 8,
    EGL_DEPTH_SIZE, 24,
    EGL_NONE};
  EGLint numConfigs = 0;
  EGLConfig configs[1];
  
  if (eglChooseConfig(display, configAttribs, configs, 1, &numConfigs) == 0) {
    DBGMSG("eglChooseConfig() returned error %i", eglGetError());
  }
  
  if (!configs[0]) {
    DBGMSG("Empty config returned in eglChooseConfig()");
  }
  
  #if defined IGRAPHICS_GLES2
  const EGLint contextAttribs [5] = {
    EGL_CONTEXT_MAJOR_VERSION, 2,
    EGL_CONTEXT_MINOR_VERSION, 0,
    EGL_NONE,
  };
  #elif defined IGRAPHICS_GLES3
  const EGLint contextAttribs [5] = {
    EGL_CONTEXT_MAJOR_VERSION, 3,
    EGL_CONTEXT_MINOR_VERSION, 0,
    EGL_NONE,
  };
  #endif
  
  EGLContext context = eglCreateContext(display, configs[0], nullptr, contextAttribs);
  
  if (!context) {
    DBGMSG("eglCreateContext() returned error %d", eglGetError());
  }
  
  EGLSurface surface = eglCreateWindowSurface(display, configs[0], (__bridge EGLNativeWindowType) [self layer], nullptr);
  
  if (!surface) {
    DBGMSG("eglCreateWindowSurface() returned error %d", eglGetError());
  }

  mEGLSurface = surface;
  mEGLDisplay = display;
  mEGLContext = context;
  #endif


  #if !defined IGRAPHICS_GL2 && !defined IGRAPHICS_GL3
  [self setTimer];
  #endif
  
  return self;
}

#if defined IGRAPHICS_GL2 || defined IGRAPHICS_GL3
- (void) prepareOpenGL
{
  [super prepareOpenGL];
  
  [self activateGLContext];
  
  // Synchronize buffer swaps with vertical refresh rate
  GLint swapInt = 1;
  [[self openGLContext] setValues:&swapInt forParameter:NSOpenGLCPSwapInterval];
  
  [self setTimer];
}
#endif

static CVReturn displayLinkCallback(CVDisplayLinkRef displayLink, const CVTimeStamp* now, const CVTimeStamp* outputTime, CVOptionFlags flagsIn, CVOptionFlags* flagsOut, void* displayLinkContext)
{
  dispatch_source_t source = (dispatch_source_t) displayLinkContext;
  dispatch_source_merge_data(source, 1);
  
  return kCVReturnSuccess;
}

- (void) onTimer: (NSTimer*) pTimer
{
  [self render];
}

- (void) setTimer
{
#ifdef IGRAPHICS_CVDISPLAYLINK
  mDisplaySource = dispatch_source_create(DISPATCH_SOURCE_TYPE_DATA_ADD, 0, 0, dispatch_get_main_queue());
  dispatch_source_set_event_handler(mDisplaySource, ^(){
    [self render];
  });
  dispatch_resume(mDisplaySource);

  CVReturn cvReturn;

  cvReturn = CVDisplayLinkCreateWithActiveCGDisplays(&mDisplayLink);
  
  assert(cvReturn == kCVReturnSuccess);

  cvReturn = CVDisplayLinkSetOutputCallback(mDisplayLink, &displayLinkCallback, (void*) mDisplaySource);
  assert(cvReturn == kCVReturnSuccess);

  #if defined IGRAPHICS_GL2 || defined IGRAPHICS_GL3
  CGLContextObj cglContext = [[self openGLContext] CGLContextObj];
  CGLPixelFormatObj cglPixelFormat = [[self pixelFormat] CGLPixelFormatObj];
  CVDisplayLinkSetCurrentCGDisplayFromOpenGLContext(mDisplayLink, cglContext, cglPixelFormat);
  #endif
  
  CGDirectDisplayID viewDisplayID =
      (CGDirectDisplayID) [self.window.screen.deviceDescription[@"NSScreenNumber"] unsignedIntegerValue];;

  cvReturn = CVDisplayLinkSetCurrentCGDisplay(mDisplayLink, viewDisplayID);

  assert(cvReturn == kCVReturnSuccess);
  
  CVDisplayLinkStart(mDisplayLink);
#else
  double sec = 1.0 / (double) mGraphics->FPS();
  mTimer = [NSTimer timerWithTimeInterval:sec target:self selector:@selector(onTimer:) userInfo:nil repeats:YES];
  [[NSRunLoop currentRunLoop] addTimer: mTimer forMode: (NSString*) kCFRunLoopCommonModes];
#endif
}

- (void) killTimer
{
#if defined AU_API
  // A host may retain the Cocoa view after IGraphics has closed. Stop geometry
  // callbacks before its mGraphics pointer can outlive the C++ object.
  mHostResizeClosed = true;
  [[NSNotificationCenter defaultCenter] removeObserver:self
                                                  name:NSViewFrameDidChangeNotification object:nil];
#endif
#ifdef IGRAPHICS_CVDISPLAYLINK
  CVDisplayLinkStop(mDisplayLink);
  dispatch_source_cancel(mDisplaySource);
  CVDisplayLinkRelease(mDisplayLink);
  mDisplayLink = nil;
#else
  [mTimer invalidate];
  mTimer = nullptr;
#endif
}

- (void) dealloc
{
  if([NSColorPanel sharedColorPanelExists])
    [[NSColorPanel sharedColorPanel] close];
  
  mColorPickerFunc = nullptr;
  [mMoveCursor release];
  [mTrackingArea release];
  [[NSNotificationCenter defaultCenter] removeObserver:self];
  [super dealloc];
}


- (BOOL) isOpaque
{
  return mGraphics ? YES : NO;
}

- (BOOL) isFlipped
{
  return YES;
}

- (void) viewDidChangeEffectiveAppearance
{
  if (@available(macOS 10.14, *)) {
    BOOL isDarkMode = [[[self effectiveAppearance] name] isEqualToString: (NSAppearanceNameDarkAqua)];
    mGraphics->OnAppearanceChanged(isDarkMode ? EUIAppearance::Dark : EUIAppearance::Light);
  }
}

- (BOOL) acceptsFirstResponder
{
  return YES;
}

#ifdef IGRAPHICS_ACCESSKIT
- (void) updateAccessibilityFocus
{
  if (mAccessibility)
  {
    NSWindow* pWindow = [self window];
    mAccessibility->SetViewFocused(pWindow && [pWindow isKeyWindow] && [pWindow firstResponder] == self);
  }
}

- (BOOL) becomeFirstResponder
{
  BOOL result = [super becomeFirstResponder];

  // The window's first responder hasn't been updated yet
  dispatch_async(dispatch_get_main_queue(), ^{ [self updateAccessibilityFocus]; });

  return result;
}

- (BOOL) resignFirstResponder
{
  BOOL result = [super resignFirstResponder];
  dispatch_async(dispatch_get_main_queue(), ^{ [self updateAccessibilityFocus]; });
  return result;
}

- (void) windowKeyStateChanged: (NSNotification*) pNotification
{
  [self updateAccessibilityFocus];
}

- (NSArray*) accessibilityChildren
{
  NSArray* pChildren = [super accessibilityChildren];

  if (mAccessibility)
  {
    NSArray* pControlChildren = mAccessibility->GetChildren();

    // Any subviews (e.g. a text entry) come after the controls
    if (pControlChildren)
      pChildren = pChildren ? [pControlChildren arrayByAddingObjectsFromArray: pChildren] : pControlChildren;
  }

  return pChildren;
}

- (id) accessibilityFocusedUIElement
{
  if (mAccessibility && [[self window] firstResponder] == self)
  {
    id pElement = mAccessibility->GetFocus();

    if (pElement)
      return pElement;
  }

  return [super accessibilityFocusedUIElement];
}

- (id) accessibilityHitTest: (NSPoint) point
{
  // Subviews take priority, since they are on top of the controls
  for (NSView* pSubview in [self subviews])
  {
    if (![pSubview isHidden] && NSPointInRect([self convertPoint: [[self window] convertPointFromScreen: point] fromView: nil], [pSubview frame]))
      return [super accessibilityHitTest: point];
  }

  if (mAccessibility)
  {
    id pElement = mAccessibility->HitTest(point);

    if (pElement)
      return pElement;
  }

  return [super accessibilityHitTest: point];
}
#endif

- (BOOL) acceptsFirstMouse: (NSEvent*) pEvent
{
  return YES;
}

#if defined AU_API
- (void) viewWillMoveToSuperview: (NSView*) pNewSuperview
{
  NSNotificationCenter* pCenter = [NSNotificationCenter defaultCenter];
  if ([self superview])
    [pCenter removeObserver:self name:NSViewFrameDidChangeNotification object:[self superview]];

  [super viewWillMoveToSuperview:pNewSuperview];
  mHostParentSize = pNewSuperview ? [pNewSuperview bounds].size : NSZeroSize;

  if (!mHostResizeClosed && pNewSuperview && mGraphics && mGraphics->GetDelegate()->GetHostResizeEnabled())
  {
    [pNewSuperview setPostsFrameChangedNotifications:YES];
    [pCenter addObserver:self selector:@selector(hostFrameDidChange:)
                   name:NSViewFrameDidChangeNotification object:pNewSuperview];
  }
}

- (void) hostFrameDidChange: (NSNotification*) pNotification
{
  if (mHostResizeClosed || !mGraphics || !mGraphics->GetDelegate()->GetHostResizeEnabled())
    return;

  NSSize size = [self bounds].size;
  if ([pNotification object] != self)
  {
    NSView* pParent = [self superview];
    if ([pNotification object] != pParent)
      return;

    size = [pParent bounds].size;
    const bool changed = !NSEqualSizes(size, mHostParentSize);
    mHostParentSize = size;
    // If the editor is the window's content view, its superview includes the
    // title bar. The editor's own frame notification supplies the usable size.
    if (!changed || [[self window] contentView] == self)
      return;
  }

  // IGraphics updates its dimensions before PlatformResize changes the view.
  // Do not report those UI requests back as host resizes, or reenter a delegate
  // that fits the view to the size currently being reported.
  if (mNotifyingHostResize || size.width <= 0 || size.height <= 0 ||
      NSEqualSizes(size, NSMakeSize(mGraphics->WindowWidth(), mGraphics->WindowHeight())))
    return;

  mNotifyingHostResize = true;
  const auto scale = mGraphics->GetPlatformWindowScale();
  mGraphics->GetDelegate()->OnParentWindowResize(static_cast<int>(size.width * scale),
                                               static_cast<int>(size.height * scale));
  mNotifyingHostResize = false;
}
#endif

- (void) viewDidMoveToWindow
{
  NSWindow* pWindow = [self window];

#ifdef IGRAPHICS_ACCESSKIT
  [[NSNotificationCenter defaultCenter] removeObserver:self name:NSWindowDidBecomeKeyNotification object:nil];
  [[NSNotificationCenter defaultCenter] removeObserver:self name:NSWindowDidResignKeyNotification object:nil];

  if (pWindow)
  {
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(windowKeyStateChanged:) name:NSWindowDidBecomeKeyNotification object:pWindow];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(windowKeyStateChanged:) name:NSWindowDidResignKeyNotification object:pWindow];
  }

  dispatch_async(dispatch_get_main_queue(), ^{ [self updateAccessibilityFocus]; });
#endif
  
  if (pWindow)
  {
    [pWindow makeFirstResponder: self];
    [pWindow setAcceptsMouseMovedEvents: YES];
    
    CGFloat newScale = [pWindow backingScaleFactor];

    if (mGraphics)
      mGraphics->SetScreenScale(newScale);
    
    #if defined IGRAPHICS_METAL || defined IGRAPHICS_GLES2 || defined IGRAPHICS_GLES3
    [[NSNotificationCenter defaultCenter] addObserver:self
                                             selector:@selector(frameDidChange:)
                                                 name:NSViewFrameDidChangeNotification
                                               object:self];
    #endif
    
    #if defined IGRAPHICS_GL2 || defined IGRAPHICS_GL3
    [[NSNotificationCenter defaultCenter] addObserver:self
                                             selector:@selector(frameDidChange:)
                                                 name:NSViewGlobalFrameDidChangeNotification
                                               object:self];
    #endif
    
//    [[NSNotificationCenter defaultCenter] addObserver:self
//                                             selector:@selector(windowResized:) name:NSWindowDidEndLiveResizeNotification
//                                               object:pWindow];
//
//    [[NSNotificationCenter defaultCenter] addObserver:self
//                                             selector:@selector(windowFullscreened:) name:NSWindowDidEnterFullScreenNotification
//                                               object:pWindow];
//
//    [[NSNotificationCenter defaultCenter] addObserver:self
//                                             selector:@selector(windowFullscreened:) name:NSWindowDidExitFullScreenNotification
//                                               object:pWindow];
  }
}

- (void) viewDidChangeBackingProperties:(NSNotification*) pNotification
{
  NSWindow* pWindow = [self window];
  
  if (!pWindow)
    return;
  
  CGFloat newScale = [pWindow backingScaleFactor];
  
  mGraphics->SetPlatformContext(nullptr);
  
  if (newScale != mGraphics->GetScreenScale())
    mGraphics->SetScreenScale(newScale);

  self.layer.contentsScale = [[self window] backingScaleFactor];

#if defined IGRAPHICS_GL2 || defined IGRAPHICS_GL3
  self.layer.contentsScale = 1./newScale;
#elif defined IGRAPHICS_METAL || defined IGRAPHICS_GLES2 || defined IGRAPHICS_GLES3
  [(CAMetalLayer*)[self layer] setDrawableSize:CGSizeMake(self.frame.size.width * newScale,
                                                          self.frame.size.height * newScale)];
#endif
}

- (CGContextRef) getCGContextRef
{
  CGContextRef pCGC = [NSGraphicsContext currentContext].CGContext;
  return [NSGraphicsContext graphicsContextWithCGContext: pCGC flipped: YES].CGContext;
}

// not called for layer backed views
- (void) drawRect: (NSRect) bounds
{
  #if defined IGRAPHICS_CPU
  if (mGraphics)
  {
    mGraphics->SetPlatformContext([self getCGContextRef]);
      
    if (mGraphics->GetPlatformContext())
    {
      const NSRect *rects;
      NSInteger numRects;
      [self getRectsBeingDrawn:&rects count:&numRects];
      IRECTList drawRects;

      for (int i = 0; i < numRects; i++)
        drawRects.Add(ToIRECT(mGraphics, &rects[i]));
      
      mGraphics->Draw(drawRects);
    }
  }
  #endif
}

- (void) render
{
  mDirtyRects.Clear();
  
  if (mGraphics->IsDirty(mDirtyRects))
  {
    mGraphics->SetAllControlsClean();
      
    #if defined IGRAPHICS_CPU
      for (int i = 0; i < mDirtyRects.Size(); i++)
        [self setNeedsDisplayInRect:ToNSRect(mGraphics, mDirtyRects.Get(i))];
    #else
    IGraphics::ScopedGLContext scopedGLCtx {mGraphics};
      // so just draw on each frame, if something is dirty
    mGraphics->Draw(mDirtyRects);
    [self swapBuffers]; // No-op for Metal
    #endif
  }
}

- (void) getMouseXY: (NSEvent*) pEvent : (float&) x : (float&) y
{
  if (mGraphics)
  {
    NSPoint pt = [self convertPoint:[pEvent locationInWindow] fromView:nil];
    x = pt.x / mGraphics->GetDrawScale();
    y = pt.y / mGraphics->GetDrawScale();
   
    mGraphics->DoCursorLock(x, y, mPrevX, mPrevY);
    mGraphics->SetTabletInput(pEvent.subtype == NSTabletPointEventSubtype);
  }
}

- (IMouseInfo) getMouseLeft: (NSEvent*) pEvent
{
  IMouseInfo info;
  [self getMouseXY:pEvent : info.x : info.y];
  int mods = (int) [pEvent modifierFlags];
  info.ms = IMouseMod(true, (mods & NSCommandKeyMask), (mods & NSShiftKeyMask), (mods & NSControlKeyMask), (mods & NSAlternateKeyMask));

  return info;
}

- (IMouseInfo) getMouseRight: (NSEvent*) pEvent
{
  IMouseInfo info;
  [self getMouseXY:pEvent : info.x : info.y];
  int mods = (int) [pEvent modifierFlags];
  info.ms = IMouseMod(false, true, (mods & NSShiftKeyMask), (mods & NSControlKeyMask), (mods & NSAlternateKeyMask));

  return info;
}

- (void) updateTrackingAreas
{
  [super updateTrackingAreas]; // This is needed to get mouseEntered and mouseExited
    
  if (mTrackingArea != nil)
  {
    [self removeTrackingArea:mTrackingArea];
    [mTrackingArea release];
  }
    
  int opts = (NSTrackingMouseEnteredAndExited | NSTrackingActiveAlways | NSTrackingEnabledDuringMouseDrag);
  mTrackingArea = [ [NSTrackingArea alloc] initWithRect:[self bounds] options:opts owner:self userInfo:nil];
  [self addTrackingArea:mTrackingArea];
}

- (void) mouseEntered: (NSEvent*) pEvent
{
  mMouseOutDuringDrag = false;
  
  if (mGraphics)
  {
    mGraphics->OnSetCursor();
  }
}

- (void) mouseExited: (NSEvent*) pEvent
{
  if (mGraphics)
  {
    if (!mGraphics->ControlIsCaptured())
    {
      mGraphics->OnMouseOut();
    }
    else
    {
      mMouseOutDuringDrag = true;
    }
  }
}

- (void) mouseDown: (NSEvent*) pEvent
{
  IMouseInfo info = [self getMouseLeft:pEvent];
  if (mGraphics)
  {
    if (([pEvent clickCount] - 1) % 2)
    {
      mGraphics->OnMouseDblClick(info.x, info.y, info.ms);
    }
    else
    {
      std::vector<IMouseInfo> list {info};
      mGraphics->OnMouseDown(list);
    }
  }
}

- (void) mouseUp: (NSEvent*) pEvent
{
  IMouseInfo info = [self getMouseLeft:pEvent];
  if (mGraphics)
  {
    std::vector<IMouseInfo> list {info};
    mGraphics->OnMouseUp(list);

    if (mMouseOutDuringDrag)
    {
      mGraphics->OnMouseOut();
      mMouseOutDuringDrag = false;
    }
  }
}

- (void) mouseDragged: (NSEvent*) pEvent
{
  // Cache previous values before retrieving the new mouse position (which will update them)
  float prevX = mPrevX;
  float prevY = mPrevY;
  IMouseInfo info = [self getMouseLeft:pEvent];
  if (mGraphics && !mGraphics->IsInPlatformTextEntry())
  {
    info.dX = info.x - prevX;
    info.dY = info.y - prevY;
    std::vector<IMouseInfo> list {info};
    mGraphics->OnMouseDrag(list);
  }
}

- (void) rightMouseDown: (NSEvent*) pEvent
{
  IMouseInfo info = [self getMouseRight:pEvent];
  if (mGraphics)
  {
    if (([pEvent clickCount] - 1) % 2)
    {
      mGraphics->OnMouseDblClick(info.x, info.y, info.ms);
    }
    else
    {
      std::vector<IMouseInfo> list {info};
      mGraphics->OnMouseDown(list);
    }
  }
}

- (void) rightMouseUp: (NSEvent*) pEvent
{
  IMouseInfo info = [self getMouseRight:pEvent];
  if (mGraphics)
  {
    std::vector<IMouseInfo> list {info};
    mGraphics->OnMouseUp(list);
  }
}

- (void) rightMouseDragged: (NSEvent*) pEvent
{
  // Cache previous values before retrieving the new mouse position (which will update them)
  float prevX = mPrevX;
  float prevY = mPrevY;
  IMouseInfo info = [self getMouseRight:pEvent];

  if (mGraphics && !mTextFieldView)
  {
    info.dX = info.x - prevX;
    info.dY = info.y - prevY;
    std::vector<IMouseInfo> list {info};
    mGraphics->OnMouseDrag(list);
  }
}

- (void) mouseMoved: (NSEvent*) pEvent
{
  IMouseInfo info = [self getMouseLeft:pEvent];
  if (mGraphics)
    mGraphics->OnMouseOver(info.x, info.y, info.ms);
}

- (void) keyDown: (NSEvent*) pEvent
{
  int flag = 0;
  int code = MacKeyEventToVK(pEvent, flag);
  NSString *s = [pEvent charactersIgnoringModifiers];

  unichar c = 0;
  
  if ([s length] == 1)
    c = [s characterAtIndex:0];
  
  if(!static_cast<bool>(flag & kFVIRTKEY))
  {
    code = kVK_NONE;
  }
  
  char utf8[5];
  WDL_MakeUTFChar(utf8, c, 4);
  
  IKeyPress keyPress {utf8, code, static_cast<bool>(flag & kFSHIFT),
                                  static_cast<bool>(flag & kFCONTROL),
                                  static_cast<bool>(flag & kFALT)};
  
  bool handle = mGraphics->OnKeyDown(mPrevX, mPrevY, keyPress);
  
  if (!handle)
  {
    [[self nextResponder] keyDown:pEvent];
  }
}

- (void) keyUp: (NSEvent*) pEvent
{
  int flag = 0;
  int code = MacKeyEventToVK(pEvent, flag);
  NSString *s = [pEvent charactersIgnoringModifiers];
  
  unichar c = 0;
  
  if ([s length] == 1)
    c = [s characterAtIndex:0];
  
  if(!static_cast<bool>(flag & kFVIRTKEY))
  {
    code = kVK_NONE;
  }
  
  char utf8[5];
  WDL_MakeUTFChar(utf8, c, 4);
  
  IKeyPress keyPress {utf8, code, static_cast<bool>(flag & kFSHIFT),
                                  static_cast<bool>(flag & kFCONTROL),
                                  static_cast<bool>(flag & kFALT)};
  
  bool handle = mGraphics->OnKeyUp(mPrevX, mPrevY, keyPress);
  
  if (!handle)
  {
    [[self nextResponder] keyUp:pEvent];
  }
}

- (void) scrollWheel: (NSEvent*) pEvent
{
  if (mTextFieldView) [self endUserInput ];
  IMouseInfo info = [self getMouseLeft:pEvent];
  float d = [pEvent deltaY];
  if (mGraphics)
    mGraphics->OnMouseWheel(info.x, info.y, info.ms, d);
}

static void MakeCursorFromName(NSCursor*& cursor, const char *name)
{
  // get paths and intialise images etc.
  const char* basePath = "/System/Library/Frameworks/ApplicationServices.framework/Versions/A/Frameworks/HIServices.framework/Versions/A/Resources/cursors/";
  
  NSString* imagePath = [NSString stringWithFormat:@"%s%s/cursor.pdf", basePath, name];
  NSString* infoPath = [NSString stringWithFormat:@"file:%s%s/info.plist", basePath, name];
  NSImage* fileImage = [[NSImage alloc] initByReferencingFile: imagePath];
  NSImage *cursorImage = [[NSImage alloc] initWithSize:[fileImage size]];
  NSDictionary* info = [NSDictionary dictionaryWithContentsOfURL:[NSURL URLWithString:infoPath]];
  
  // get info from dictionary
  double hotX = [info[@"hotx-scaled"] doubleValue];
  double hotY = [info[@"hoty-scaled"] doubleValue];
  double blur = [info[@"blur"] doubleValue];
  double offsetX = [info[@"shadowoffsetx"] doubleValue];
  double offsetY = [info[@"shadowoffsety"] doubleValue];
  double red = [info[@"shadowcolor"][0] doubleValue];
  double green = [info[@"shadowcolor"][1] doubleValue];
  double blue = [info[@"shadowcolor"][2] doubleValue];
  double alpha = [info[@"shadowcolor"][3] doubleValue];
  CGColorRef shadowColor = CGColorCreateGenericRGB(red, green, blue, alpha);
  
  for (int scale = 1; scale <= 4; scale++)
  {
    // scale
    NSAffineTransform* xform = [NSAffineTransform transform];
    [xform scaleBy:scale];
    id hints = @{ NSImageHintCTM: xform };
    CGImageRef rasterCGImage = [fileImage CGImageForProposedRect:NULL context:nil hints:hints];
    
    // apply shadow
    size_t width = CGImageGetWidth(rasterCGImage);
    size_t height = CGImageGetHeight(rasterCGImage);
    CGSize offset = CGSize { static_cast<CGFloat>(offsetX * scale), static_cast<CGFloat>(offsetY * scale) };
    CGContextRef shadowContext = CGBitmapContextCreate(NULL, width, height, CGImageGetBitsPerComponent(rasterCGImage), 0, CGImageGetColorSpace(rasterCGImage), CGImageGetBitmapInfo(rasterCGImage));
    CGContextSetShadowWithColor(shadowContext, offset, blur * scale, shadowColor);
    CGContextDrawImage(shadowContext, CGRectMake(0, 0, width, height), rasterCGImage);
    CGImageRef shadowCGImage = CGBitmapContextCreateImage(shadowContext);
    
    // add to cursor inmge
    NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithCGImage:shadowCGImage];
    [rep setSize:[fileImage size]];
    [cursorImage addRepresentation:rep];
    
    // release
    [rep release];
    CGContextRelease(shadowContext);
    CGImageRelease(shadowCGImage);
  }
  
  // create cursor
  cursor = [[NSCursor alloc] initWithImage:cursorImage hotSpot:NSMakePoint(hotX, hotY)];
  
  // release
  [cursorImage release];
  [fileImage release];
  CGColorRelease(shadowColor);
}

- (void) setMouseCursor: (ECursor) cursorType
{
  NSCursor* pCursor = nullptr;
  
  bool helpCurrent = false;
  bool helpRequested = false;
    
  switch (cursorType)
  {
    case ECursor::ARROW: pCursor = [NSCursor arrowCursor]; break;
    case ECursor::IBEAM: pCursor = [NSCursor IBeamCursor]; break;
    case ECursor::WAIT:
      if ([NSCursor respondsToSelector:@selector(busyButClickableCursor)])
        pCursor = [NSCursor performSelector:@selector(busyButClickableCursor)];
      break;
    case ECursor::CROSS: pCursor = [NSCursor crosshairCursor]; break;
    case ECursor::UPARROW:
      if ([NSCursor respondsToSelector:@selector(_windowResizeNorthCursor)])
          pCursor = [NSCursor performSelector:@selector(_windowResizeNorthCursor)];
      else
          pCursor = [NSCursor resizeUpCursor];
      break;
    case ECursor::SIZENWSE:
      if ([NSCursor respondsToSelector:@selector(_windowResizeNorthWestSouthEastCursor)])
        pCursor = [NSCursor performSelector:@selector(_windowResizeNorthWestSouthEastCursor)];
      break;
    case ECursor::SIZENESW:
      if ([NSCursor respondsToSelector:@selector(_windowResizeNorthEastSouthWestCursor)])
        pCursor = [NSCursor performSelector:@selector(_windowResizeNorthEastSouthWestCursor)];
      break;
    case ECursor::SIZEWE:
      if ([NSCursor respondsToSelector:@selector(_windowResizeEastWestCursor)])
        pCursor = [NSCursor performSelector:@selector(_windowResizeEastWestCursor)];
      else
        pCursor = [NSCursor resizeLeftRightCursor];
      break;
    case ECursor::SIZENS:
      if ([NSCursor respondsToSelector:@selector(_windowResizeNorthSouthCursor)])
        pCursor = [NSCursor performSelector:@selector(_windowResizeNorthSouthCursor)];
      else
        pCursor = [NSCursor resizeUpDownCursor];
      break;
    case ECursor::SIZEALL:
    {
      if (!mMoveCursor)
        MakeCursorFromName(mMoveCursor, "move");
      pCursor = mMoveCursor;
      break;
    }
    case ECursor::INO: pCursor = [NSCursor operationNotAllowedCursor]; break;
    case ECursor::HAND: pCursor = [NSCursor pointingHandCursor]; break;
    case ECursor::APPSTARTING:
      if ([NSCursor respondsToSelector:@selector(busyButClickableCursor)])
        pCursor = [NSCursor performSelector:@selector(busyButClickableCursor)];
       break;
    case ECursor::HELP:
      if ([NSCursor respondsToSelector:@selector(_helpCursor)])
        pCursor = [NSCursor performSelector:@selector(_helpCursor)];
      helpRequested = true;
      break;
    default: pCursor = [NSCursor arrowCursor]; break;
  }

  if ([NSCursor respondsToSelector:@selector(helpCursorShown)])
    helpCurrent = [NSCursor performSelector:@selector(helpCursorShown)];
    
  if (helpCurrent && !helpRequested)
  {
    // N.B. - suppress warnings for this call only
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wobjc-method-access"
    [NSCursor _setHelpCursor : false];
#pragma clang diagnostic pop
  }
    
  if (!pCursor)
    pCursor = [NSCursor arrowCursor];

  [pCursor set];
}

- (void) removeFromSuperview
{
  if (mTextFieldView)
    [self endUserInput ];
  
  mGraphics->SetPlatformContext(nullptr);
    
  //For some APIs (AUv2) this is where we know about the window being closed, close via delegate
  mGraphics->GetDelegate()->CloseWindow();
  [super removeFromSuperview];
}

- (void) controlTextDidEndEditing: (NSNotification*) aNotification
{
  char* txt = (char*)[[mTextFieldView stringValue] UTF8String];

  mGraphics->SetControlValueAfterTextEdit(txt);
  mGraphics->SetAllControlsDirty();

  [self endUserInput ];
}

// Escape cancels text entry (as on Windows) instead of committing it.
- (BOOL) control: (NSControl*) control textView: (NSTextView*) textView doCommandBySelector: (SEL) commandSelector
{
  if (commandSelector == @selector(cancelOperation:))
  {
    [self endUserInput ];
    mGraphics->SetAllControlsDirty();
    return YES;
  }
  return NO;
}

- (IPopupMenu*) createPopupMenu: (IPopupMenu&) menu : (NSRect) bounds;
{
  IGRAPHICS_MENU_RCVR* pDummyView = [[[IGRAPHICS_MENU_RCVR alloc] initWithFrame:bounds] autorelease];
  NSMenu* pNSMenu = [[[IGRAPHICS_MENU alloc] initWithIPopupMenuAndReceiver:&menu : pDummyView] autorelease];
  NSPoint wp = {bounds.origin.x, bounds.origin.y + bounds.size.height + 4};

  NSMenuItem* pSelectedItem = nil;
  
  auto selectedItemIdx = menu.GetChosenItemIdx();

  if (selectedItemIdx > -1)
  {
    pSelectedItem = [pNSMenu itemAtIndex:selectedItemIdx];
  }
  
  if (pSelectedItem != nil)
  {
    wp = {bounds.origin.x, bounds.origin.y};
  }
  
  [pNSMenu popUpMenuPositioningItem:pSelectedItem atLocation:wp inView:self];
  
  NSMenuItem* pChosenItem = [pDummyView menuItem];
  NSMenu* pChosenMenu = [pChosenItem menu];
  IPopupMenu* pIPopupMenu = [(IGRAPHICS_MENU*) pChosenMenu iPopupMenu];

  long chosenItemIdx = [pChosenMenu indexOfItem: pChosenItem];

  if (chosenItemIdx > -1 && pIPopupMenu)
  {
    pIPopupMenu->SetChosenItemIdx((int) chosenItemIdx);
    return pIPopupMenu;
  }
  else
    return nullptr;
}

- (void) createTextEntry: (int) paramIdx : (const IText&) text : (const char*) str : (int) length : (NSRect) areaRect;
{
  if (mTextFieldView)
    return;

  mTextFieldView = [[IGRAPHICS_TEXTFIELD alloc] initWithFrame: areaRect];
  
  if (text.mVAlign == EVAlign::Middle)
  {
    IGRAPHICS_TEXTFIELDCELL* pCell = [[IGRAPHICS_TEXTFIELDCELL alloc] initTextCell:@"textfield"];
    [mTextFieldView setCell: pCell];
    [mTextFieldView setEditable: TRUE];
    [mTextFieldView setDrawsBackground: TRUE];
  }

  CoreTextFontDescriptor* CTFontDescriptor = CoreTextHelpers::GetCTFontDescriptor(text, sFontDescriptorCache);
  double ratio = CTFontDescriptor->GetEMRatio() * mGraphics->GetDrawScale();
  NSFontDescriptor* fontDescriptor = (NSFontDescriptor*) CTFontDescriptor->GetDescriptor();
  NSFont* font = [NSFont fontWithDescriptor: fontDescriptor size: text.mSize * ratio];
  [mTextFieldView setFont: font];
  
  switch (text.mAlign)
  {
    case EAlign::Near:
      [mTextFieldView setAlignment: NSLeftTextAlignment];
      break;
    case EAlign::Center:
      [mTextFieldView setAlignment: NSCenterTextAlignment];
      break;
    case EAlign::Far:
      [mTextFieldView setAlignment: NSRightTextAlignment];
      break;
    default:
      break;
  }

  const IParam* pParam = paramIdx > kNoParameter ? mGraphics->GetDelegate()->GetParam(paramIdx) : nullptr;

  // set up formatter
  if (pParam)
  {
    NSMutableCharacterSet *characterSet = [[NSMutableCharacterSet alloc] init];

    switch ( pParam->Type() )
    {
      case IParam::kTypeEnum:
      case IParam::kTypeInt:
      case IParam::kTypeBool:
        [characterSet addCharactersInString:@"0123456789-+"];
        break;
      case IParam::kTypeDouble:
        [characterSet addCharactersInString:@"0123456789.-+"];
        break;
      default:
        break;
    }

    [mTextFieldView setFormatter:[[[IGRAPHICS_FORMATTER alloc] init] autorelease]];
    [[mTextFieldView formatter] setAcceptableCharacterSet:characterSet];
    [[mTextFieldView formatter] setMaximumLength:length];
    [characterSet release];
  }

  [[mTextFieldView cell] setLineBreakMode: NSLineBreakByTruncatingTail];
  [mTextFieldView setAllowsEditingTextAttributes:NO];
  [mTextFieldView setTextColor:ToNSColor(text.mTextEntryFGColor)];
  [mTextFieldView setBackgroundColor:ToNSColor(text.mTextEntryBGColor)];

  [mTextFieldView setStringValue: [NSString stringWithUTF8String:str]];

#ifndef COCOA_TEXTENTRY_BORDERED
  [mTextFieldView setBordered: NO];
  [mTextFieldView setFocusRingType:NSFocusRingTypeNone];
#endif

  [mTextFieldView setDelegate: self];

  [self addSubview: mTextFieldView];
  NSWindow* pWindow = [self window];
  [pWindow makeKeyAndOrderFront:nil];
  [pWindow makeFirstResponder: mTextFieldView];
}

- (void) endUserInput
{
  [mTextFieldView setDelegate: nil];
  [mTextFieldView removeFromSuperview];

  NSWindow* pWindow = [self window];
  [pWindow makeFirstResponder: self];

  mTextFieldView = nullptr;
  mGraphics->ClearInTextEntryControl();
}

- (BOOL) promptForColor: (IColor&) color : (IColorPickerHandlerFunc) func;
{
  NSColorPanel* colorPanel = [NSColorPanel sharedColorPanel];
  mColorPickerFunc = func;

  [colorPanel setTarget:self];
  [colorPanel setShowsAlpha: TRUE];
  [colorPanel setAction:@selector(onColorPicked:)];
  [colorPanel setColor:ToNSColor(color)];
  [colorPanel orderFront:nil];

  return colorPanel != nil;
}

- (void) onColorPicked: (NSColorPanel*) pColorPanel
{
  mColorPickerFunc(FromNSColor([pColorPanel color]));
}

- (NSString*) view: (NSView*) pView stringForToolTip: (NSToolTipTag) tag point: (NSPoint) point userData: (void*) pData
{
  int c = mGraphics ? GetMouseOver(mGraphics) : -1;
  if (c < 0) return @"";

  const char* tooltip = mGraphics->GetControl(c)->GetTooltip();
  return CStringHasContents(tooltip) ? [NSString stringWithUTF8String:tooltip] : @"";
}

- (void) registerToolTip: (IRECT&) bounds
{
  [self addToolTipRect: ToNSRect(mGraphics, bounds) owner: self userData: nil];
}

- (NSDragOperation) draggingEntered: (id<NSDraggingInfo>) sender
{
  NSPasteboard *pPasteBoard = [sender draggingPasteboard];

  if ([[pPasteBoard types] containsObject:NSFilenamesPboardType])
    return NSDragOperationGeneric;
  else
    return NSDragOperationNone;
}

- (BOOL) performDragOperation: (id<NSDraggingInfo>) sender
{
  NSPasteboard* pPasteBoard = [sender draggingPasteboard];

  if ([[pPasteBoard types] containsObject:NSFilenamesPboardType])
  {
    NSArray* pFiles = [pPasteBoard propertyListForType:NSFilenamesPboardType];
    NSPoint point = [sender draggingLocation];
    NSPoint relativePoint = [self convertPoint: point fromView:nil];

    const float scale = mGraphics->GetDrawScale();
    const float x = relativePoint.x / scale;
    const float y = relativePoint.y / scale;
    if ([pFiles count] == 1)
    {
      NSString* pFirstFile = [pFiles firstObject];
      mGraphics->OnDrop([pFirstFile UTF8String], x, y);
    }
    else if ([pFiles count] > 1)
    {
      std::vector<const char*> paths([pFiles count]);
      for (auto i = 0; i < [pFiles count]; i++)
      {
        NSString* pFile = [pFiles objectAtIndex: i];
        paths[i] = [pFile UTF8String];
      }
      mGraphics->OnDropMultiple(paths, x, y);
    }
  }
  return YES;
}

- (NSDragOperation)draggingSession:(NSDraggingSession*) session sourceOperationMaskForDraggingContext:(NSDraggingContext)context
{
  return NSDragOperationCopy;
}

#if defined IGRAPHICS_METAL || defined IGRAPHICS_GLES2 || defined IGRAPHICS_GLES3
- (void) frameDidChange:(NSNotification*) pNotification
{
  CGFloat scale = [[self window] backingScaleFactor];

  [(CAMetalLayer*)[self layer] setDrawableSize:CGSizeMake(self.frame.size.width * scale,
                                                          self.frame.size.height * scale)];
}
#endif
#if defined IGRAPHICS_GL2 || defined IGRAPHICS_GL3
- (void) frameDidChange:(NSNotification*) pNotification
{
  [self activateGLContext];
}
#endif

//- (void) windowResized: (NSNotification*) notification;
//{
//  if(!mGraphics)
//    return;
//
//  NSSize windowSize = [[self window] frame].size;
//  NSRect viewFrameInWindowCoords = [self convertRect: [self bounds] toView: nil];
//
//  float width = windowSize.width - viewFrameInWindowCoords.origin.x;
//  float height = windowSize.height - viewFrameInWindowCoords.origin.y;
//
//  float scaleX = width / mGraphics->Width();
//  float scaleY = height / mGraphics->Height();
//
//  if(mGraphics->GetUIResizerMode() == EUIResizerMode::Scale)
//    mGraphics->Resize(width, height, mGraphics->GetDrawScale());
//  else // EUIResizerMode::Size
//    mGraphics->Resize(mGraphics->Width(), mGraphics->Height(), Clip(std::min(scaleX, scaleY), 0.1f, 10.f));
//}
//
//- (void) windowFullscreened: (NSNotification*) pNotification;
//{
//  NSSize windowSize = [[self window] frame].size;
//  NSRect viewFrameInWindowCoords = [self convertRect: [self bounds] toView: nil];
//
//  float width = windowSize.width - viewFrameInWindowCoords.origin.x;
//  float height = windowSize.height - viewFrameInWindowCoords.origin.y;
//
//  float scaleX = width / mGraphics->Width();
//  float scaleY = height / mGraphics->Height();
//
//  if(mGraphics->GetUIResizerMode() == EUIResizerMode::Scale)
//    mGraphics->Resize(width, height, mGraphics->GetDrawScale());
//  else // EUIResizerMode::Size
//    mGraphics->Resize(mGraphics->Width(), mGraphics->Height(), Clip(std::min(scaleX, scaleY), 0.1f, 10.f));
//}

- (void) activateGLContext
{
#if defined IGRAPHICS_GL2 || defined IGRAPHICS_GL3
  [[self openGLContext] makeCurrentContext];
#endif

#if defined IGRAPHICS_GLES2 || defined IGRAPHICS_GLES3
  if (mEGLDisplay != EGL_NO_DISPLAY && mEGLContext != EGL_NO_CONTEXT)
    eglMakeCurrent(mEGLDisplay, mEGLSurface, mEGLSurface, mEGLContext);
#endif
}

- (void) deactivateGLContext
{
#if defined IGRAPHICS_GL2 || defined IGRAPHICS_GL3
  [NSOpenGLContext clearCurrentContext];
#endif

#if defined IGRAPHICS_GLES2 || defined IGRAPHICS_GLES3
  if (mEGLDisplay != EGL_NO_DISPLAY)
    eglMakeCurrent(mEGLDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
#endif
}

- (void) swapBuffers
{
#if defined IGRAPHICS_GL2 || defined IGRAPHICS_GL3
  [[self openGLContext] flushBuffer];
#endif

#if defined IGRAPHICS_GLES2 || defined IGRAPHICS_GLES3
  if (mEGLDisplay != EGL_NO_DISPLAY && mEGLSurface != EGL_NO_SURFACE)
    eglSwapBuffers(mEGLDisplay, mEGLSurface);
#endif
}

#if defined IGRAPHICS_GLES2 || defined IGRAPHICS_GLES3
- (EGLDisplay) getEGLDisplay
{
  return mEGLDisplay;
}

- (EGLSurface) getEGLSurface
{
  return mEGLSurface;
}

- (EGLContext) getEGLContext
{
  return mEGLContext;
}
#endif

@end

/*
 ==============================================================================

 iPlug2 WebView Library
 Copyright (c) 2026 Oliver Larkin

 Permission is hereby granted, free of charge, to any person obtaining a copy
 of this software and associated documentation files (the "Software"), to deal
 in the Software without restriction, including without limitation the rights
 to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 copies of the Software, and to permit persons to whom the Software is
 furnished to do so, subject to the following conditions:

 The above copyright notice and this permission notice shall be included in all
 copies or substantial portions of the Software.

 THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 SOFTWARE.

 ==============================================================================
*/

// The web view of a WCLAP is the host's: the plug-in is a WASM module that has no window, and that
// says which page of its bundle the host should show. This forwards to the IPlugWCLAP that the
// IWebView is part of, which talks to the page through the host. See IPlugWCLAP.h.

#include "IPlugWebView.h"
#include "IPlugWCLAPProtocol.h"

BEGIN_IPLUG_NAMESPACE

class IWebViewImpl
{
public:
  IWebViewImpl(IWebView* owner);

  void* OpenWebView(void* pParent, float x, float y, float w, float h, float scale);
  void CloseWebView() {}
  void HideWebView(bool hide) {}
  void LoadHTML(const char* html);
  void LoadURL(const char* url);
  void LoadFile(const char* fileName, const char* bundleID);
  void ReloadPageContent();
  void EvaluateJavaScript(const char* scriptStr, IWebView::completionHandlerFunc func);
  void EnableScroll(bool enable) {}
  void EnableInteraction(bool enable) {}
  void SetWebViewBounds(float x, float y, float w, float h, float scale) {}
  void GetWebRoot(WDL_String& path) const { path.Set("web"); }
  void GetLocalDownloadPathForFile(const char* fileName, WDL_String& localPath);

private:
  /** The IPlugWCLAP that the IWebView is part of. It is not there to find until the plug-in is constructed */
  IWCLAPWebViewTransport* GetTransport();

  IWebView* mIWebView = nullptr;
  IWCLAPWebViewTransport* mTransport = nullptr;
};

END_IPLUG_NAMESPACE

using namespace iplug;

IWebViewImpl::IWebViewImpl(IWebView* owner)
: mIWebView(owner)
{
}

IWCLAPWebViewTransport* IWebViewImpl::GetTransport()
{
  if (!mTransport)
    mTransport = dynamic_cast<IWCLAPWebViewTransport*>(mIWebView);

  return mTransport;
}

void* IWebViewImpl::OpenWebView(void* pParent, float x, float y, float w, float h, float scale)
{
  mIWebView->OnWebViewReady();

  return mIWebView;
}

void IWebViewImpl::LoadHTML(const char* html)
{
  // The host loads the page from a URI, so there is nowhere to put this
  DBGMSG("IWebView::LoadHTML() is not supported in a WCLAP\n");
}

void IWebViewImpl::LoadURL(const char* url)
{
  if (auto* pTransport = GetTransport(); pTransport && url)
    pTransport->WCLAPSetUIPage(url);
}

void IWebViewImpl::LoadFile(const char* fileName, const char* bundleID)
{
  // Web resources are in the bundle's "web" folder, whatever the path was on the machine that built it
  WDL_String filePart;

  if (fileName && fileName[0])
  {
    WDL_String requestedFile(fileName);
    filePart.Set(requestedFile.get_filepart());
  }

  if (!filePart.GetLength())
    filePart.Set("index.html");

  WDL_String page;
  page.SetFormatted(1024, "web/%s", filePart.Get());

  if (auto* pTransport = GetTransport())
    pTransport->WCLAPSetUIPage(page.Get());
}

void IWebViewImpl::ReloadPageContent()
{
  if (auto* pTransport = GetTransport())
    pTransport->WCLAPEvaluateJavaScript("window.location.reload()");
}

void IWebViewImpl::EvaluateJavaScript(const char* scriptStr, IWebView::completionHandlerFunc func)
{
  if (auto* pTransport = GetTransport(); pTransport && scriptStr)
    pTransport->WCLAPEvaluateJavaScript(scriptStr);

  // The script runs later, in the page, and its result does not come back
  if (func)
    func("");
}

void IWebViewImpl::GetLocalDownloadPathForFile(const char* fileName, WDL_String& localPath)
{
  localPath.Set(fileName ? fileName : "");
}

#include "IPlugWebView.cpp"

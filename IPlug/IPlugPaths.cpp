/*
 ==============================================================================
 
 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers. 
 
 See LICENSE.txt for  more info.
 
 ==============================================================================
*/

/**
 * @file
 * @brief IPlugPaths implementation for Windows and Linux
 */

#include "IPlugPlatform.h"
#include "IPlugConstants.h"
#include "IPlugPaths.h"

#if defined OS_WEB
  #if !defined WCLAP_API // a WCLAP is a standalone WASM module, with no JS to call
  #include <emscripten/val.h>
  #endif
#elif defined OS_LINUX
#include <cerrno>
#include <unistd.h>
#include <climits>
#include <dlfcn.h>
#elif defined OS_WIN
#include <windows.h>
#include <Shlobj.h>
#include <Shlwapi.h>
#endif

BEGIN_IPLUG_NAMESPACE

#if defined OS_WIN
#pragma mark - OS_WIN

 // Helper for getting a known folder in UTF8
void GetKnownFolder(WDL_String &path, int identifier, int flags = 0)
{
  wchar_t wideBuffer[1024];

  SHGetFolderPathW(NULL, identifier, NULL, flags, wideBuffer);
  UTF16ToUTF8(path, wideBuffer);
}

static void GetModulePath(HMODULE hModule, WDL_String& path)
{
  wchar_t pathCStrW[MAX_WIN32_PATH_LEN] = {'\0'};

  path.Set("");

  if (GetModuleFileNameW(hModule, pathCStrW, MAX_WIN32_PATH_LEN))
  {
    UTF16AsUTF8 pathTemp(pathCStrW);

    int s = -1;
    for (int i = 0; i < strlen(pathTemp.Get()); ++i)
    {
      if (pathTemp.Get()[i] == '\\')
      {
        s = i;
      }
    }
    if (s >= 0 && s + 1 < strlen(pathTemp.Get()))
    {
      path.Set(pathTemp.Get(), s + 1);
    }
  }
}

void HostPath(WDL_String& path, const char* bundleID)
{
  GetModulePath(0, path);
}

void PluginPath(WDL_String& path, HMODULE pExtra)
{
  GetModulePath(pExtra, path);
}

void BundleResourcePath(WDL_String& path, HMODULE pExtra)
{
#ifdef VST3_API
  GetModulePath(pExtra, path);
#ifdef ARCH_64BIT
  path.SetLen(path.GetLength() - strlen("x86_64-win/"));
#else
  path.SetLen(path.GetLength() - strlen("arm64ec-win/"));
#endif
  path.Append("Resources\\");
#endif
}

void DesktopPath(WDL_String& path)
{
  GetKnownFolder(path, CSIDL_DESKTOP);
}

void UserHomePath(WDL_String & path)
{
  GetKnownFolder(path, CSIDL_PROFILE);
}

void AppSupportPath(WDL_String& path, bool isSystem)
{
  GetKnownFolder(path, isSystem ? CSIDL_COMMON_APPDATA : CSIDL_LOCAL_APPDATA);
}

void VST3PresetsPath(WDL_String& path, const char* mfrName, const char* pluginName, bool isSystem)
{
  if (!isSystem)
    GetKnownFolder(path, CSIDL_PERSONAL, SHGFP_TYPE_CURRENT);
  else
    AppSupportPath(path, true);
  
  path.AppendFormatted(MAX_WIN32_PATH_LEN, "\\VST3 Presets\\%s\\%s", mfrName, pluginName);
}

void INIPath(WDL_String& path, const char * pluginName)
{
  GetKnownFolder(path, CSIDL_LOCAL_APPDATA);

  path.AppendFormatted(MAX_WIN32_PATH_LEN, "\\%s", pluginName);
}

void WebViewCachePath(WDL_String& path)
{
  GetKnownFolder(path, CSIDL_APPDATA);
  path.Append("\\iPlug2\\WebViewCache"); // tmp
}

struct WinResourceSearch
{
  WinResourceSearch(const char* name)
  {
    UTF16ToUTF8(mName, UTF8AsUTF16(name).ToLowerCase().Get());
  }

  WDL_String mName;
  bool mFound = false;
};

static BOOL CALLBACK EnumResNameProc(HMODULE module, LPCWSTR type, LPWSTR name, LONG_PTR param)
{
  if (IS_INTRESOURCE(name))
    return true; // integer resources not wanted
  else
  {
    WinResourceSearch* search = reinterpret_cast<WinResourceSearch*>(param);
   
    if (search != nullptr && name != nullptr)
    {
      WDL_String searchName(search->mName);

      //strip off extra quotes
      WDL_String strippedName((UTF16AsUTF8(name).Get() + 1));
      strippedName.SetLen(strippedName.GetLength() - 1);

      // convert the stripped name to lower case (the search is already lower case)
      UTF16ToUTF8(strippedName, UTF8AsUTF16(strippedName).ToLowerCase().Get());

      if (strcmp(searchName.Get(), strippedName.Get()) == 0) // if we are looking for a resource with this name
      {
        UTF16ToUTF8(search->mName, name);
        search->mFound = true;
        return false;
      }
    }
  }

  return true; // keep enumerating
}

static UTF8AsUTF16 TypeToUpper(const char* type)
{
  return UTF8AsUTF16(type).ToUpperCase();
}

EResourceLocation LocateResource(const char* name, const char* type, WDL_String& result, const char*, void* pHInstance, const char*)
{
  if (CStringHasContents(name))
  {
    WinResourceSearch search(name);
    auto typeUpper = TypeToUpper(type);

    HMODULE hInstance = static_cast<HMODULE>(pHInstance);

    EnumResourceNamesW(hInstance, typeUpper.Get(), EnumResNameProc, (LONG_PTR) &search);

    if (search.mFound)
    {
      result.Set(search.mName.Get());
      return EResourceLocation::kWinBinary;
    }
    else
    {
      if (PathFileExistsW(UTF8AsUTF16(name).Get()))
      {
        result.Set(name);
        return EResourceLocation::kAbsolutePath;
      }
    }
  }
  return EResourceLocation::kNotFound;
}

const void* LoadWinResource(const char* resid, const char* type, int& sizeInBytes, void* pHInstance)
{
  auto typeUpper = TypeToUpper(type);

  HMODULE hInstance = static_cast<HMODULE>(pHInstance);

  HRSRC hResource = FindResourceW(hInstance, UTF8AsUTF16(resid).Get(), typeUpper.Get());

  if (!hResource)
    return NULL;

  DWORD size = SizeofResource(hInstance, hResource);

  if (size < 8)
    return NULL;

  HGLOBAL res = LoadResource(hInstance, hResource);

  const void* pResourceData = LockResource(res);

  if (!pResourceData)
  {
    sizeInBytes = 0;
    return NULL;
  }
  else
  {
    sizeInBytes = size;
    return pResourceData;
  }
}

#elif defined OS_LINUX
#pragma mark - OS_LINUX

#include <cstdlib>
#include <sys/stat.h>

void AppSupportPath(WDL_String& path, bool isSystem)
{
  if (isSystem)
  {
    path.Set("/etc");
  }
  else
  {
    const char* xdgConfig = getenv("XDG_CONFIG_HOME");
    if (IsSafeAbsoluteDir(xdgConfig))
      path.Set(xdgConfig);
    else
    {
      const char* home = getenv("HOME");
      if (!IsSafeAbsoluteDir(home)) return;
      path.SetFormatted(PATH_MAX, "%s/.config", home);
    }
  }
}

void DesktopPath(WDL_String& path)
{
  const char* home = getenv("HOME");
  if (!IsSafeAbsoluteDir(home)) return;
  path.SetFormatted(PATH_MAX, "%s/Desktop", home);
}

void VST3PresetsPath(WDL_String& path, const char* mfrName, const char* pluginName, bool isSystem)
{
  if (isSystem)
    path.SetFormatted(PATH_MAX, "/usr/share/vst3/presets/%s/%s", mfrName, pluginName);
  else
  {
    const char* home = getenv("HOME");
    if (!IsSafeAbsoluteDir(home)) return;
    path.SetFormatted(PATH_MAX, "%s/.vst3/presets/%s/%s", home, mfrName, pluginName);
  }
}

// dladdr only needs an address inside this shared object to resolve the module
// path; a dedicated file-scope anchor is more robust than &LocateResource, which
// the compiler may inline or clone, moving the address out of this TU.
static void IPlugPathsDladdrAnchor() {}

EResourceLocation LocateResource(const char* name, const char* type, WDL_String& result,
                                  const char*, void*, const char* sharedResourcesSubPath)
{
  if (!name || !name[0])
    return EResourceLocation::kNotFound;

  // If it's already an absolute path that exists, use it directly
  struct stat st;
  if (name[0] == '/' && stat(name, &st) == 0)
  {
    result.Set(name);
    return EResourceLocation::kAbsolutePath;
  }

  const char* fileNameOnly = strrchr(name, '/');
  fileNameOnly = fileNameOnly ? fileNameOnly + 1 : name;

  // Reject traversal: fileNameOnly is composed into trusted base dirs below, so a
  // "." or ".." basename would escape the resource directory.
  if (!strcmp(fileNameOnly, ".") || !strcmp(fileNameOnly, ".."))
    return EResourceLocation::kNotFound;

  WDL_String candidate;

  // Compose <fmt> with the given args, stat it, and on success store it in result.
  // Note: routing through this lambda drops SetFormatted's printf format-attribute
  // checking (fmt is no longer a literal at the call). Every call site below passes
  // a string literal with only const char* args, so this is safe.
  auto tryPath = [&](const char* fmt, auto... args) -> bool {
    candidate.SetFormatted(PATH_MAX, fmt, args...);
    if (stat(candidate.Get(), &st) == 0)
    {
      result.Set(candidate.Get());
      return true;
    }
    return false;
  };

  // Use dladdr to find the directory of this plugin's own shared library (or executable).
  // This correctly handles VST3/CLAP plugins loaded into a host — /proc/self/exe would
  // give the host's path, not the plugin's.
  Dl_info dlInfo = {};
  const bool moduleLocated = dladdr((void*)&IPlugPathsDladdrAnchor, &dlInfo) && dlInfo.dli_fname;
  if (moduleLocated)
  {
    WDL_String modulePath;
    char resolvedPath[PATH_MAX];
    if (realpath(dlInfo.dli_fname, resolvedPath))
      modulePath.Set(resolvedPath);
    else
    {
      fprintf(stderr, "Could not resolve resource module path '%s': %s\n",
              dlInfo.dli_fname, strerror(errno));
      modulePath.Set(dlInfo.dli_fname);
    }

    if (tryPath("%s.resources/%s/%s", modulePath.Get(), type, fileNameOnly))
      return EResourceLocation::kAbsolutePath;

    if (tryPath("%s.resources/%s", modulePath.Get(), fileNameOnly))
      return EResourceLocation::kAbsolutePath;

#if defined VST3_API || defined VST3C_API || defined VST3P_API
    WDL_String soDir(modulePath.Get());
    soDir.remove_filepart(true);
    if (tryPath("%s../Resources/%s/%s", soDir.Get(), type, fileNameOnly))
      return EResourceLocation::kAbsolutePath;

    if (tryPath("%s../Resources/%s", soDir.Get(), fileNameOnly))
      return EResourceLocation::kAbsolutePath;
#endif
  }

  // Only use the executable fallback when the module could not be identified.
  char buf[PATH_MAX];
  ssize_t len = moduleLocated ? -1 : readlink("/proc/self/exe", buf, sizeof(buf) - 1);
  if (len > 0)
  {
    buf[len] = '\0';
    if (tryPath("%s.resources/%s/%s", buf, type, fileNameOnly))
      return EResourceLocation::kAbsolutePath;

    if (tryPath("%s.resources/%s", buf, fileNameOnly))
      return EResourceLocation::kAbsolutePath;
  }

  // Try path as-is relative to cwd
  if (stat(name, &st) == 0)
  {
    result.Set(name);
    return EResourceLocation::kAbsolutePath;
  }

  return EResourceLocation::kNotFound;
}

#elif defined OS_WEB
#pragma mark - OS_WEB

void AppSupportPath(WDL_String& path, bool isSystem)
{
  path.Set("Settings");
}

void DesktopPath(WDL_String& path)
{
  path.Set("");
}

void VST3PresetsPath(WDL_String& path, const char* mfrName, const char* pluginName, bool isSystem)
{
  path.Set("Presets");
}

#if defined WCLAP_API
// A standalone WASM module can't open files, so the DSP half of a WCLAP has no resources.
// The UI's resources are served to its page by the host, from the bundle.
EResourceLocation LocateResource(const char*, const char*, WDL_String&, const char*, void*, const char*)
{
  return EResourceLocation::kNotFound;
}
#else
EResourceLocation LocateResource(const char* name, const char* type, WDL_String& result, const char*, void*, const char*)
{
  if (CStringHasContents(name))
  {
    WDL_String plusSlash;
    WDL_String path(name);
    const char* file = path.get_filepart();

    bool foundResource = false;
    
    //TODO: FindResource is not sufficient here
    
    if(strcmp(type, "png") == 0) { //TODO: lowercase/uppercase png
      plusSlash.SetFormatted(strlen("/resources/img/") + strlen(file) + 1, "/resources/img/%s", file);
      foundResource = emscripten::val::global("Browser")["preloadedImages"].call<bool>("hasOwnProperty", std::string(plusSlash.Get()));
    }
    else if(strcmp(type, "ttf") == 0) { //TODO: lowercase/uppercase ttf
      plusSlash.SetFormatted(strlen("/resources/fonts/") + strlen(file) + 1, "/resources/fonts/%s", file);
      foundResource = true; // TODO: check ttf
    }
    else if(strcmp(type, "svg") == 0) { //TODO: lowercase/uppercase svg
      plusSlash.SetFormatted(strlen("/resources/img/") + strlen(file) + 1, "/resources/img/%s", file);
      foundResource = true; // TODO: check svg
    }
    
    if(foundResource)
    {
      result.Set(plusSlash.Get());
      return EResourceLocation::kAbsolutePath;
    }
  }
  return EResourceLocation::kNotFound;
}
#endif // !WCLAP_API

#endif

END_IPLUG_NAMESPACE

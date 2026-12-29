#include "ExplorerClover.h"
#include "ChromeTheme.h"
#include "ExplorerBookmarksCore.h"
#include "StExBarIntegration.h"

#include <windowsx.h>
#include <ShellAPI.h>
#include <ShlObj.h>
#include <ShlGuid.h>
#include <Shlwapi.h>
#include <ExDisp.h>
#include <CommCtrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <gdiplus.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

namespace
{
    constexpr wchar_t kRegEpKey[]            = L"Software\\ExplorerPatcher";
    constexpr wchar_t kValTabsMode[]         = L"ExplorerCloverTabs";
    constexpr wchar_t kValBookmarkBar[]      = L"ExplorerBookmarkBar";
    constexpr wchar_t kValStExBar[]          = L"ExplorerStExBar";
    constexpr wchar_t kValChromeTheme[]      = L"ExplorerChromeTheme";
    constexpr wchar_t kValChromeThemePath[]  = L"ExplorerChromeThemePath";
    constexpr wchar_t kValChromeThemeDwm[]   = L"ExplorerChromeThemeDwm";
    constexpr wchar_t kValWheelSwitch[]      = L"ExplorerCloverWheelSwitch";
    constexpr wchar_t kValMiddleClickClose[] = L"ExplorerCloverMiddleClickClose";
    constexpr wchar_t kValDoubleClickClose[] = L"ExplorerCloverDoubleClickClose";
    constexpr wchar_t kValDoubleClickUp[]    = L"ExplorerCloverDoubleClickUp";

    constexpr wchar_t kCloverBarClass[]      = L"EP_CloverExplorerBarWnd";
    constexpr wchar_t kEditDlgClass[]        = L"EP_CloverBookmarkEditWnd";
    constexpr wchar_t kMgrDlgClass[]         = L"EP_CloverBookmarkMgrWnd";

    constexpr UINT_PTR kTimerSyncId          = 1;
    constexpr UINT kMsgReloadSettings        = WM_APP + 0x61;
    constexpr UINT kMsgActionHotkey          = WM_APP + 0x62;
    constexpr UINT kMsgExplorerEvent         = WM_APP + 0x63;
    constexpr UINT kMsgCheckDoubleClickUp    = WM_APP + 0x64;

    // Hotkey / action codes posted from keyboard hook to UI thread
    enum CloverAction : WPARAM
    {
        kActNewTab          = 1,
        kActCloseTab        = 2,
        kActReopenTab       = 3,
        kActNextTab         = 4,
        kActPrevTab         = 5,
        kActDuplicateTab    = 6,
        kActBookmarkCurrent = 7,
        kActBookmarkAll     = 8,
        kActToggleBookmarks = 9,
        kActStExConsole     = 10,
        kActStExCopyPaths   = 11,
        kActStExNewFolder   = 12,
        kActTabIndexBase    = 100 // 101..109 for Ctrl+1..9
    };

    // Context menu IDs
    constexpr UINT kCmdTabNew           = 4001;
    constexpr UINT kCmdTabDuplicate     = 4002;
    constexpr UINT kCmdTabPin           = 4003;
    constexpr UINT kCmdTabBookmark      = 4004;
    constexpr UINT kCmdTabBookmarkAll   = 4005;
    constexpr UINT kCmdTabReopen        = 4006;
    constexpr UINT kCmdTabDetach        = 4007;
    constexpr UINT kCmdTabClose         = 4008;
    constexpr UINT kCmdTabCloseOthers   = 4009;
    constexpr UINT kCmdTabCloseRight    = 4010;
    constexpr UINT kCmdToggleBmBar      = 4011;
    constexpr UINT kCmdToggleStExBar    = 4012;

    constexpr UINT kCmdBmOpenCur        = 4101;
    constexpr UINT kCmdBmOpenNewTab     = 4102;
    constexpr UINT kCmdBmOpenNewWin     = 4103;
    constexpr UINT kCmdBmEdit           = 4104;
    constexpr UINT kCmdBmMoveLeft       = 4105;
    constexpr UINT kCmdBmMoveRight      = 4106;
    constexpr UINT kCmdBmDelete         = 4107;
    constexpr UINT kCmdBmAddCurrent     = 4108;
    constexpr UINT kCmdBmAddFolder      = 4109;
    constexpr UINT kCmdBmManage         = 4110;
    constexpr UINT kCmdBmImportHtml     = 4111;
    constexpr UINT kCmdBmExportHtml     = 4112;

    constexpr UINT kCmdThemePresetBase  = 4200; // 4200..4205
    constexpr UINT kCmdThemeBrowseCrx   = 4210;
    constexpr UINT kCmdThemeToggleDwm   = 4211;

    constexpr UINT kCmdStExDownload     = 4301;
    constexpr UINT kCmdStExEnableCache  = 4302;
    constexpr UINT kCmdStExWebsite      = 4303;

    constexpr UINT kCmdDynamicBmBase    = 5000; // Dynamic folder/overflow popup menu items

    enum StExBtnId : int
    {
        kStExBtnOptions      = 0,
        kStExBtnShowSys      = 1,
        kStExBtnShowExt      = 2,
        kStExBtnConsole      = 3,
        kStExBtnPowerShell   = 4,
        kStExBtnCopyNames    = 5,
        kStExBtnCopyPaths    = 6,
        kStExBtnNewFolder    = 7,
        kStExBtnRename       = 8,
        kStExBtnMoveSub      = 9,
        kStExBtnCount        = 10
    };

    struct StExBtnVisual
    {
        int id = 0;
        RECT rc = {};
    };

    struct CloverSettings
    {
        DWORD tabsMode          = EP_CLOVER_TABS_DISABLED;
        DWORD bookmarkBar       = 0;
        DWORD stExBar           = 0;
        DWORD chromeTheme       = ep_chrome_theme::PresetSystemChrome;
        std::wstring themePath;
        DWORD chromeThemeDwm    = 1;
        DWORD wheelSwitch       = 1;
        DWORD middleClickClose  = 1;
        DWORD doubleClickClose  = 1;
        DWORD doubleClickUp     = 1;
    };

    struct TabEntry
    {
        HWND hwndExplorer = nullptr;
        std::wstring title;
        std::wstring path;
        bool pinned = false;
        RECT rcTab = {};
        RECT rcClose = {};
    };

    struct BookmarkVisualItem
    {
        size_t index = 0;
        RECT rc = {};
    };

    struct TabGroup
    {
        uint64_t id = 0;
        HWND hwndBar = nullptr;
        HWND hwndStExEdit = nullptr;
        std::vector<TabEntry> tabs;
        int activeTab = 0;
        RECT lastExplorerRect = {};
        bool activeWindow = false;

        // Hit-test / hover / drag state
        int hoverTab = -1;
        int hoverCloseTab = -1;
        bool hoverNewTab = false;
        int hoverBm = -1;
        bool hoverOverflow = false;
        bool hoverAddBm = false;
        int hoverStExBtn = -1;

        bool draggingTab = false;
        int dragTabIdx = -1;
        POINT dragStartScreen = {};

        RECT rcNewTab = {};
        RECT rcOverflow = {};
        RECT rcAddBm = {};
        std::vector<BookmarkVisualItem> visibleBms;
        std::vector<StExBtnVisual> visibleStExBtns;
        size_t overflowStartIndex = 0;
        bool hasOverflow = false;
    };

    struct DynamicMenuTarget
    {
        std::string target;
        std::string arguments;
    };

    struct CloverState
    {
        HWND hwndMsg = nullptr;
        DWORD uiThreadId = 0;
        CloverSettings cfg;
        ep_chrome_theme::LoadedTheme theme;
        std::vector<ep_bookmarks::BookmarkItem> bookmarks;
        std::deque<std::wstring> closedTabs;

        std::vector<TabGroup> groups;
        uint64_t nextGroupId = 1;
        uint64_t lastActiveGroupId = 0;
        uint64_t pendingAttachGroupId = 0;
        ULONGLONG pendingAttachDeadline = 0;

        HFONT hFontUi = nullptr;
        HFONT hFontBold = nullptr;
        HBRUSH hStExEditBrush = nullptr;
        UINT fontDpi = 96;

        std::map<std::wstring, HICON> iconCache;
        HICON hFolderIcon = nullptr;
        HICON hComputerIcon = nullptr;

        HWINEVENTHOOK hWinEvent = nullptr;
        HHOOK hKeyHook = nullptr;
        HHOOK hMouseHook = nullptr;

        std::atomic<bool> activeAny{ false };
        std::atomic<bool> tabsEnabled{ false };
        std::atomic<bool> stExEnabled{ false };
        std::atomic<bool> doubleClickUpEnabled{ false };
    };

    CloverState g_cl;
    volatile LONG g_cloverStarted = 0;
    std::mutex g_bmIoMutex;

    // -------------------------------------------------------------------------
    // Utility helpers
    // -------------------------------------------------------------------------
    int ScaleDip(int dip, UINT dpi)
    {
        return MulDiv(dip, static_cast<int>(dpi), 96);
    }

    UINT GetWindowDpiSafe(HWND hwnd)
    {
        if (hwnd)
        {
            using FnGetDpiForWindow = UINT(WINAPI*)(HWND);
            static auto pGetDpi = reinterpret_cast<FnGetDpiForWindow>(
                GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
            if (pGetDpi)
            {
                UINT d = pGetDpi(hwnd);
                if (d >= 96) return d;
            }
        }
        return 96;
    }

    std::string WideToUtf8(const std::wstring& w)
    {
        if (w.empty()) return "";
        int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        if (n <= 0) return "";
        std::string s(static_cast<size_t>(n), '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
        return s;
    }

    std::wstring Utf8ToWide(const std::string& s)
    {
        if (s.empty()) return L"";
        int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
        if (n <= 0) return L"";
        std::wstring w(static_cast<size_t>(n), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
        return w;
    }

    DWORD ReadRegDword(HKEY root, const wchar_t* subKey, const wchar_t* valueName, DWORD defaultVal)
    {
        DWORD val = defaultVal;
        DWORD cb = sizeof(val);
        if (RegGetValueW(root, subKey, valueName, RRF_RT_REG_DWORD, nullptr, &val, &cb) == ERROR_SUCCESS)
            return val;
        return defaultVal;
    }

    void WriteRegDword(HKEY root, const wchar_t* subKey, const wchar_t* valueName, DWORD val)
    {
        HKEY hKey = nullptr;
        if (RegCreateKeyExW(root, subKey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &hKey, nullptr) == ERROR_SUCCESS)
        {
            RegSetValueExW(hKey, valueName, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(val));
            RegCloseKey(hKey);
        }
    }

    std::wstring ReadRegString(HKEY root, const wchar_t* subKey, const wchar_t* valueName)
    {
        DWORD cb = 0;
        if (RegGetValueW(root, subKey, valueName, RRF_RT_REG_SZ, nullptr, nullptr, &cb) != ERROR_SUCCESS || cb < sizeof(wchar_t))
            return L"";
        std::wstring out(cb / sizeof(wchar_t), L'\0');
        if (RegGetValueW(root, subKey, valueName, RRF_RT_REG_SZ, nullptr, out.data(), &cb) != ERROR_SUCCESS)
            return L"";
        while (!out.empty() && out.back() == L'\0') out.pop_back();
        return out;
    }

    void WriteRegString(HKEY root, const wchar_t* subKey, const wchar_t* valueName, const std::wstring& val)
    {
        HKEY hKey = nullptr;
        if (RegCreateKeyExW(root, subKey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &hKey, nullptr) == ERROR_SUCCESS)
        {
            DWORD cb = static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t));
            RegSetValueExW(hKey, valueName, 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()), cb);
            RegCloseKey(hKey);
        }
    }

    bool QuerySystemDarkApps()
    {
        return ReadRegDword(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"AppsUseLightTheme",
            1
        ) == 0;
    }

    bool IsExplorerWindow(HWND hwnd)
    {
        if (!hwnd || !IsWindow(hwnd)) return false;
        wchar_t cls[64] = {};
        return GetClassNameW(hwnd, cls, ARRAYSIZE(cls)) > 0 && _wcsicmp(cls, L"CabinetWClass") == 0;
    }

    std::wstring GetBookmarksFilePath()
    {
        wchar_t appData[MAX_PATH] = {};
        if (FAILED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, appData)))
            return L"";
        std::wstring dir = std::wstring(appData) + L"\\ExplorerPatcher";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\bookmarks.json";
    }

    bool ReadUtf8File(const std::wstring& path, std::string& out)
    {
        out.clear();
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER sz = {};
        if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 8LL * 1024LL * 1024LL)
        {
            CloseHandle(h);
            return false;
        }
        out.resize(static_cast<size_t>(sz.QuadPart));
        DWORD rd = 0;
        BOOL ok = ReadFile(h, out.data(), static_cast<DWORD>(out.size()), &rd, nullptr);
        CloseHandle(h);
        if (!ok || rd == 0) { out.clear(); return false; }
        out.resize(rd);
        return true;
    }

    bool WriteUtf8File(const std::wstring& path, const std::string& data)
    {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD wr = 0;
        BOOL ok = WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &wr, nullptr);
        CloseHandle(h);
        return ok && wr == data.size();
    }

    std::vector<ep_bookmarks::BookmarkItem> BuildDefaultBookmarks()
    {
        std::vector<ep_bookmarks::BookmarkItem> list;
        auto addSpecial = [&](const char* title, int csidl)
        {
            wchar_t p[MAX_PATH] = {};
            if (SUCCEEDED(SHGetFolderPathW(nullptr, csidl, nullptr, SHGFP_TYPE_CURRENT, p)) && p[0])
            {
                ep_bookmarks::BookmarkItem bm;
                bm.title = title;
                bm.target = WideToUtf8(p);
                list.push_back(std::move(bm));
            }
        };

        addSpecial("Desktop", CSIDL_DESKTOPDIRECTORY);
        addSpecial("Documents", CSIDL_PERSONAL);
        {
            PWSTR dl = nullptr;
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &dl)) && dl)
            {
                ep_bookmarks::BookmarkItem bm;
                bm.title = "Downloads";
                bm.target = WideToUtf8(dl);
                list.push_back(std::move(bm));
                CoTaskMemFree(dl);
            }
        }
        {
            ep_bookmarks::BookmarkItem bm;
            bm.title = "This PC";
            bm.target = "shell:MyComputerFolder";
            list.push_back(std::move(bm));
        }
        {
            ep_bookmarks::BookmarkItem bm;
            bm.title = "C:\\";
            bm.target = "C:\\";
            list.push_back(std::move(bm));
        }
        return list;
    }

    void LoadBookmarksFromDisk(std::vector<ep_bookmarks::BookmarkItem>& out)
    {
        std::lock_guard<std::mutex> lock(g_bmIoMutex);
        std::wstring path = GetBookmarksFilePath();
        std::string json;
        if (!path.empty() && ReadUtf8File(path, json))
        {
            if (ep_bookmarks::ParseBookmarksJson(json, out))
                return;
        }
        out = BuildDefaultBookmarks();
        if (!path.empty())
            WriteUtf8File(path, ep_bookmarks::SerializeBookmarksJson(out));
    }

    void SaveBookmarksToDisk(const std::vector<ep_bookmarks::BookmarkItem>& items)
    {
        std::lock_guard<std::mutex> lock(g_bmIoMutex);
        std::wstring path = GetBookmarksFilePath();
        if (!path.empty())
            WriteUtf8File(path, ep_bookmarks::SerializeBookmarksJson(items));
    }

    // -------------------------------------------------------------------------
    // Shell COM Integration (IShellWindows / IWebBrowser2)
    // -------------------------------------------------------------------------
    bool QueryExplorerWindowPath(HWND hwndExplorer, std::wstring& outPath, std::wstring& outTitle)
    {
        outPath.clear();
        wchar_t wndTitle[256] = {};
        GetWindowTextW(hwndExplorer, wndTitle, ARRAYSIZE(wndTitle));
        outTitle = wndTitle;

        IShellWindows* psw = nullptr;
        if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER | CLSCTX_INPROC_SERVER,
                                    IID_IShellWindows, reinterpret_cast<void**>(&psw))) || !psw)
        {
            return false;
        }

        long count = 0;
        psw->get_Count(&count);
        bool found = false;
        for (long i = 0; i < count; ++i)
        {
            VARIANT vi;
            VariantInit(&vi);
            vi.vt = VT_I4;
            vi.lVal = i;
            IDispatch* pDisp = nullptr;
            if (SUCCEEDED(psw->Item(vi, &pDisp)) && pDisp)
            {
                IWebBrowser2* pwb = nullptr;
                if (SUCCEEDED(pDisp->QueryInterface(IID_IWebBrowser2, reinterpret_cast<void**>(&pwb))) && pwb)
                {
                    SHANDLE_PTR h = 0;
                    if (SUCCEEDED(pwb->get_HWND(&h)) && reinterpret_cast<HWND>(h) == hwndExplorer)
                    {
                        BSTR bUrl = nullptr;
                        if (SUCCEEDED(pwb->get_LocationURL(&bUrl)) && bUrl)
                        {
                            std::string urlUtf8 = WideToUtf8(std::wstring(bUrl, SysStringLen(bUrl)));
                            if (!urlUtf8.empty())
                                outPath = Utf8ToWide(ep_bookmarks::FileUrlToPath(urlUtf8));
                            SysFreeString(bUrl);
                        }
                        BSTR bName = nullptr;
                        if (SUCCEEDED(pwb->get_LocationName(&bName)) && bName)
                        {
                            std::wstring nm(bName, SysStringLen(bName));
                            if (!nm.empty()) outTitle = nm;
                            SysFreeString(bName);
                        }
                        found = true;
                    }
                    pwb->Release();
                }
                pDisp->Release();
            }
            if (found) break;
        }
        psw->Release();

        if (outTitle.empty()) outTitle = L"File Explorer";
        if (outPath.empty()) outPath = L"shell:MyComputerFolder";
        return found;
    }

    bool NavigateExplorerInPlace(HWND hwndExplorer, const std::wstring& target)
    {
        if (!hwndExplorer || !IsWindow(hwndExplorer) || target.empty()) return false;

        // Only navigate in-place for directories, drives, UNC shares, or shell: paths
        bool isShellUri = (_wcsnicmp(target.c_str(), L"shell:", 6) == 0);
        DWORD attrs = isShellUri ? FILE_ATTRIBUTE_DIRECTORY : GetFileAttributesW(target.c_str());
        bool isDir = isShellUri || (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY));
        if (!isDir) return false;

        IShellWindows* psw = nullptr;
        if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER | CLSCTX_INPROC_SERVER,
                                    IID_IShellWindows, reinterpret_cast<void**>(&psw))) || !psw)
        {
            return false;
        }

        long count = 0;
        psw->get_Count(&count);
        bool ok = false;
        for (long i = 0; i < count; ++i)
        {
            VARIANT vi;
            VariantInit(&vi);
            vi.vt = VT_I4;
            vi.lVal = i;
            IDispatch* pDisp = nullptr;
            if (SUCCEEDED(psw->Item(vi, &pDisp)) && pDisp)
            {
                IWebBrowser2* pwb = nullptr;
                if (SUCCEEDED(pDisp->QueryInterface(IID_IWebBrowser2, reinterpret_cast<void**>(&pwb))) && pwb)
                {
                    SHANDLE_PTR h = 0;
                    if (SUCCEEDED(pwb->get_HWND(&h)) && reinterpret_cast<HWND>(h) == hwndExplorer)
                    {
                        BSTR bTarget = SysAllocString(target.c_str());
                        if (bTarget)
                        {
                            VARIANT vTarget, vEmpty;
                            VariantInit(&vTarget);
                            VariantInit(&vEmpty);
                            vTarget.vt = VT_BSTR;
                            vTarget.bstrVal = bTarget;
                            HRESULT hrNav = pwb->Navigate2(&vTarget, &vEmpty, &vEmpty, &vEmpty, &vEmpty);
                            SysFreeString(bTarget);
                            ok = SUCCEEDED(hrNav);
                        }
                    }
                    pwb->Release();
                }
                pDisp->Release();
            }
            if (ok) break;
        }
        psw->Release();
        return ok;
    }

    void OpenTargetInNewExplorer(const std::wstring& target, const std::wstring& args, uint64_t attachToGroupId)
    {
        if (attachToGroupId != 0)
        {
            g_cl.pendingAttachGroupId = attachToGroupId;
            g_cl.pendingAttachDeadline = GetTickCount64() + 4500ULL;
        }

        bool isShellUri = (_wcsnicmp(target.c_str(), L"shell:", 6) == 0);
        bool isWebUrl   = (_wcsnicmp(target.c_str(), L"http://", 7) == 0 || _wcsnicmp(target.c_str(), L"https://", 8) == 0);
        DWORD attrs     = (isShellUri || isWebUrl) ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(target.c_str());
        bool isDir      = isShellUri || (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY));

        if (isDir)
        {
            std::wstring param = L"/n,\"" + target + L"\"";
            if (isShellUri) param = target;
            ShellExecuteW(nullptr, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOWNORMAL);
        }
        else
        {
            ShellExecuteW(nullptr, L"open", target.c_str(), args.empty() ? nullptr : args.c_str(), nullptr, SW_SHOWNORMAL);
        }
    }

    void OpenBookmarkTarget(TabGroup* group, const std::string& targetUtf8, const std::string& argsUtf8, bool forceNewTab, bool forceNewWindow)
    {
        std::wstring target = Utf8ToWide(targetUtf8);
        std::wstring args   = Utf8ToWide(argsUtf8);
        if (target.empty()) return;

        if (forceNewWindow)
        {
            OpenTargetInNewExplorer(target, args, 0);
            return;
        }
        if (forceNewTab && group && g_cl.cfg.tabsMode != EP_CLOVER_TABS_DISABLED)
        {
            OpenTargetInNewExplorer(target, args, group->id);
            return;
        }

        if (group && group->activeTab >= 0 && group->activeTab < static_cast<int>(group->tabs.size()))
        {
            HWND hExp = group->tabs[static_cast<size_t>(group->activeTab)].hwndExplorer;
            if (args.empty() && NavigateExplorerInPlace(hExp, target))
            {
                SetForegroundWindow(hExp);
                return;
            }
        }
        OpenTargetInNewExplorer(target, args, (group && g_cl.cfg.tabsMode != EP_CLOVER_TABS_DISABLED) ? group->id : 0);
    }

    // -------------------------------------------------------------------------
    // Shell Icon Cache
    // -------------------------------------------------------------------------
    void EnsureDefaultIcons()
    {
        if (!g_cl.hFolderIcon)
        {
            SHFILEINFOW sfi = {};
            if (SHGetFileInfoW(L"folder", FILE_ATTRIBUTE_DIRECTORY, &sfi, sizeof(sfi),
                               SHGFI_ICON | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES))
                g_cl.hFolderIcon = sfi.hIcon;
        }
        if (!g_cl.hComputerIcon)
        {
            LPITEMIDLIST pidl = nullptr;
            if (SUCCEEDED(SHGetSpecialFolderLocation(nullptr, CSIDL_DRIVES, &pidl)) && pidl)
            {
                SHFILEINFOW sfi = {};
                if (SHGetFileInfoW(reinterpret_cast<LPCWSTR>(pidl), 0, &sfi, sizeof(sfi),
                                   SHGFI_PIDL | SHGFI_ICON | SHGFI_SMALLICON))
                    g_cl.hComputerIcon = sfi.hIcon;
                CoTaskMemFree(pidl);
            }
        }
    }

    HICON GetSmallIconForPath(const std::wstring& path, bool isFolderBookmark)
    {
        EnsureDefaultIcons();
        if (isFolderBookmark) return g_cl.hFolderIcon;
        if (path.empty() || _wcsnicmp(path.c_str(), L"shell:MyComputer", 16) == 0)
            return g_cl.hComputerIcon ? g_cl.hComputerIcon : g_cl.hFolderIcon;

        auto it = g_cl.iconCache.find(path);
        if (it != g_cl.iconCache.end())
            return it->second;

        if (g_cl.iconCache.size() > 160)
        {
            for (auto& kv : g_cl.iconCache)
                if (kv.second) DestroyIcon(kv.second);
            g_cl.iconCache.clear();
        }

        SHFILEINFOW sfi = {};
        HICON hIcon = nullptr;
        if (SHGetFileInfoW(path.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_SMALLICON) && sfi.hIcon)
        {
            hIcon = sfi.hIcon;
        }
        else if (SHGetFileInfoW(path.c_str(), FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi),
                                SHGFI_ICON | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES) && sfi.hIcon)
        {
            hIcon = sfi.hIcon;
        }

        if (hIcon)
        {
            g_cl.iconCache[path] = hIcon;
            return hIcon;
        }
        return g_cl.hFolderIcon;
    }

    // -------------------------------------------------------------------------
    // Fonts & Dimensions
    // -------------------------------------------------------------------------
    void EnsureFonts(UINT dpi)
    {
        if (g_cl.hFontUi && g_cl.fontDpi == dpi) return;
        if (g_cl.hFontUi)   { DeleteObject(g_cl.hFontUi);   g_cl.hFontUi = nullptr; }
        if (g_cl.hFontBold) { DeleteObject(g_cl.hFontBold); g_cl.hFontBold = nullptr; }

        int hPx = -MulDiv(9, static_cast<int>(dpi), 72);
        g_cl.hFontUi   = CreateFontW(hPx, 0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        g_cl.hFontBold = CreateFontW(hPx, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        g_cl.fontDpi = dpi;
    }

    int GetTabRowHeightPx(UINT dpi)
    {
        return (g_cl.cfg.tabsMode != EP_CLOVER_TABS_DISABLED) ? ScaleDip(32, dpi) : 0;
    }

    int GetBookmarkRowHeightPx(UINT dpi)
    {
        return (g_cl.cfg.bookmarkBar != 0) ? ScaleDip(28, dpi) : 0;
    }

    int GetStExRowHeightPx(UINT dpi)
    {
        return (g_cl.cfg.stExBar != 0) ? ScaleDip(28, dpi) : 0;
    }

    int GetTotalBarHeightPx(UINT dpi)
    {
        return GetTabRowHeightPx(dpi) + GetBookmarkRowHeightPx(dpi) + GetStExRowHeightPx(dpi);
    }

    // -------------------------------------------------------------------------
    // Pure Win32 Modal Bookmark Add/Edit & Manager Windows (Zero .rc Dependencies)
    // -------------------------------------------------------------------------
    struct EditBmDialogData
    {
        bool isFolder = false;
        bool accepted = false;
        std::wstring title;
        std::wstring target;
        std::wstring arguments;
        HWND hTitle = nullptr;
        HWND hTarget = nullptr;
        HWND hArgs = nullptr;
    };

    LRESULT CALLBACK EditBmWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* d = reinterpret_cast<EditBmDialogData*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (msg)
        {
        case WM_CREATE:
        {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            d = reinterpret_cast<EditBmDialogData*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(d));
            UINT dpi = GetWindowDpiSafe(hwnd);
            EnsureFonts(dpi);

            auto mkCtrl = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, DWORD exStyle, int x, int y, int w, int h, int id) -> HWND
            {
                HWND hw = CreateWindowExW(exStyle, cls, txt, WS_CHILD | WS_VISIBLE | style,
                                          ScaleDip(x, dpi), ScaleDip(y, dpi), ScaleDip(w, dpi), ScaleDip(h, dpi),
                                          hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
                if (hw) SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(g_cl.hFontUi), TRUE);
                return hw;
            };

            mkCtrl(L"STATIC", L"Name:", 0, 0, 14, 16, 75, 20, 0);
            d->hTitle = mkCtrl(L"EDIT", d->title.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 96, 13, 310, 24, 101);

            if (!d->isFolder)
            {
                mkCtrl(L"STATIC", L"Folder / URL:", 0, 0, 14, 48, 80, 20, 0);
                d->hTarget = mkCtrl(L"EDIT", d->target.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 96, 45, 232, 24, 102);
                mkCtrl(L"BUTTON", L"Browse...", BS_PUSHBUTTON | WS_TABSTOP, 0, 334, 44, 72, 26, 104);

                mkCtrl(L"STATIC", L"Arguments:", 0, 0, 14, 80, 75, 20, 0);
                d->hArgs = mkCtrl(L"EDIT", d->arguments.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 96, 77, 310, 24, 103);
            }

            int btnY = d->isFolder ? 52 : 114;
            mkCtrl(L"BUTTON", L"OK", BS_DEFPUSHBUTTON | WS_TABSTOP, 0, 242, btnY, 78, 28, IDOK);
            mkCtrl(L"BUTTON", L"Cancel", BS_PUSHBUTTON | WS_TABSTOP, 0, 328, btnY, 78, 28, IDCANCEL);
            SetFocus(d->hTitle);
            return 0;
        }
        case WM_COMMAND:
        {
            int id = LOWORD(wp);
            if (id == 104 && d && d->hTarget)
            {
                BROWSEINFOW bi = {};
                bi.hwndOwner = hwnd;
                bi.lpszTitle = L"Select Folder for Bookmark";
                bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
                LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
                if (pidl)
                {
                    wchar_t chosen[MAX_PATH] = {};
                    if (SHGetPathFromIDListW(pidl, chosen) && chosen[0])
                        SetWindowTextW(d->hTarget, chosen);
                    CoTaskMemFree(pidl);
                }
                return 0;
            }
            if (id == IDOK && d)
            {
                wchar_t buf[1024] = {};
                GetWindowTextW(d->hTitle, buf, ARRAYSIZE(buf));
                d->title = buf;
                if (!d->isFolder)
                {
                    GetWindowTextW(d->hTarget, buf, ARRAYSIZE(buf));
                    d->target = buf;
                    GetWindowTextW(d->hArgs, buf, ARRAYSIZE(buf));
                    d->arguments = buf;
                }
                if (!d->title.empty() && (d->isFolder || !d->target.empty()))
                {
                    d->accepted = true;
                    DestroyWindow(hwnd);
                }
                return 0;
            }
            if (id == IDCANCEL)
            {
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    bool ShowEditBookmarkModal(HWND hwndOwner, const wchar_t* caption, EditBmDialogData& data)
    {
        static bool s_reg = false;
        if (!s_reg)
        {
            WNDCLASSEXW wc = { sizeof(wc) };
            wc.lpfnWndProc = EditBmWndProc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
            wc.lpszClassName = kEditDlgClass;
            RegisterClassExW(&wc);
            s_reg = true;
        }

        UINT dpi = GetWindowDpiSafe(hwndOwner);
        int w = ScaleDip(436, dpi);
        int h = ScaleDip(data.isFolder ? 132 : 196, dpi);
        int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
        int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

        if (hwndOwner && IsWindow(hwndOwner)) EnableWindow(hwndOwner, FALSE);
        HWND hwnd = CreateWindowExW(
            WS_EX_DLGMODALFRAME | WS_EX_TOPMOST,
            kEditDlgClass, caption,
            WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
            x, y, w, h, hwndOwner, nullptr, GetModuleHandleW(nullptr), &data);

        if (hwnd)
        {
            MSG msg = {};
            while (IsWindow(hwnd) && GetMessageW(&msg, nullptr, 0, 0) > 0)
            {
                if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE)
                {
                    DestroyWindow(hwnd);
                    break;
                }
                if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN)
                {
                    SendMessageW(hwnd, WM_COMMAND, IDOK, 0);
                    continue;
                }
                if (!IsDialogMessageW(hwnd, &msg))
                {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
            }
        }
        if (hwndOwner && IsWindow(hwndOwner))
        {
            EnableWindow(hwndOwner, TRUE);
            SetForegroundWindow(hwndOwner);
        }
        return data.accepted;
    }

    bool ImportHtmlBookmarksInteractive(HWND hwndOwner, std::vector<ep_bookmarks::BookmarkItem>& list)
    {
        wchar_t path[MAX_PATH * 2] = {};
        OPENFILENAMEW ofn = { sizeof(ofn) };
        ofn.hwndOwner = hwndOwner;
        ofn.lpstrFilter = L"HTML Bookmark Files (*.html;*.htm)\0*.html;*.htm\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile = path;
        ofn.nMaxFile = ARRAYSIZE(path);
        ofn.lpstrTitle = L"Import Bookmarks from HTML (Clover / Chrome Format)";
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
        if (!GetOpenFileNameW(&ofn)) return false;

        std::string html;
        if (!ReadUtf8File(path, html)) return false;

        std::vector<ep_bookmarks::BookmarkItem> imported;
        if (!ep_bookmarks::ImportBookmarksHtml(html, imported) || imported.empty())
            return false;

        for (auto& bm : imported)
            list.push_back(std::move(bm));
        SaveBookmarksToDisk(list);
        return true;
    }

    bool ExportHtmlBookmarksInteractive(HWND hwndOwner, const std::vector<ep_bookmarks::BookmarkItem>& list)
    {
        wchar_t path[MAX_PATH * 2] = L"ExplorerPatcher_Bookmarks.html";
        OPENFILENAMEW ofn = { sizeof(ofn) };
        ofn.hwndOwner = hwndOwner;
        ofn.lpstrFilter = L"HTML Bookmark File (*.html)\0*.html\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile = path;
        ofn.nMaxFile = ARRAYSIZE(path);
        ofn.lpstrDefExt = L"html";
        ofn.lpstrTitle = L"Export Bookmarks to HTML";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_EXPLORER;
        if (!GetSaveFileNameW(&ofn)) return false;

        return WriteUtf8File(path, ep_bookmarks::ExportBookmarksHtml(list));
    }

    // Bookmark Manager modal window
    struct MgrDialogData
    {
        std::vector<ep_bookmarks::BookmarkItem> items;
        bool modified = false;
        HWND hList = nullptr;
    };

    void RefreshMgrList(MgrDialogData* d)
    {
        if (!d || !d->hList) return;
        SendMessageW(d->hList, LB_RESETCONTENT, 0, 0);
        for (const auto& bm : d->items)
        {
            std::wstring row;
            if (bm.isFolder)
                row = L"[Folder] " + Utf8ToWide(bm.title) + L" (" + std::to_wstring(bm.children.size()) + L" items)";
            else
                row = Utf8ToWide(bm.title) + L"  ->  " + Utf8ToWide(bm.target);
            SendMessageW(d->hList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row.c_str()));
        }
    }

    LRESULT CALLBACK MgrWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* d = reinterpret_cast<MgrDialogData*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (msg)
        {
        case WM_CREATE:
        {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            d = reinterpret_cast<MgrDialogData*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(d));
            UINT dpi = GetWindowDpiSafe(hwnd);
            EnsureFonts(dpi);

            auto mkCtrl = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, DWORD exStyle, int x, int y, int w, int h, int id) -> HWND
            {
                HWND hw = CreateWindowExW(exStyle, cls, txt, WS_CHILD | WS_VISIBLE | style,
                                          ScaleDip(x, dpi), ScaleDip(y, dpi), ScaleDip(w, dpi), ScaleDip(h, dpi),
                                          hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
                if (hw) SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(g_cl.hFontUi), TRUE);
                return hw;
            };

            d->hList = mkCtrl(L"LISTBOX", L"", LBS_NOTIFY | WS_VSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 12, 12, 410, 270, 201);
            mkCtrl(L"BUTTON", L"Add Bookmark...", BS_PUSHBUTTON | WS_TABSTOP, 0, 434, 12, 120, 28, 202);
            mkCtrl(L"BUTTON", L"Add Folder...",   BS_PUSHBUTTON | WS_TABSTOP, 0, 434, 46, 120, 28, 203);
            mkCtrl(L"BUTTON", L"Edit...",         BS_PUSHBUTTON | WS_TABSTOP, 0, 434, 80, 120, 28, 204);
            mkCtrl(L"BUTTON", L"Delete",          BS_PUSHBUTTON | WS_TABSTOP, 0, 434, 114, 120, 28, 205);
            mkCtrl(L"BUTTON", L"Move Up",         BS_PUSHBUTTON | WS_TABSTOP, 0, 434, 154, 120, 26, 206);
            mkCtrl(L"BUTTON", L"Move Down",       BS_PUSHBUTTON | WS_TABSTOP, 0, 434, 184, 120, 26, 207);
            mkCtrl(L"BUTTON", L"Import HTML...",  BS_PUSHBUTTON | WS_TABSTOP, 0, 434, 222, 120, 26, 208);
            mkCtrl(L"BUTTON", L"Export HTML...",  BS_PUSHBUTTON | WS_TABSTOP, 0, 434, 252, 120, 26, 209);
            mkCtrl(L"BUTTON", L"Close",           BS_DEFPUSHBUTTON | WS_TABSTOP, 0, 434, 294, 120, 28, IDCANCEL);

            RefreshMgrList(d);
            return 0;
        }
        case WM_COMMAND:
        {
            if (!d) break;
            int id = LOWORD(wp);
            int sel = static_cast<int>(SendMessageW(d->hList, LB_GETCURSEL, 0, 0));
            if (id == 202)
            {
                EditBmDialogData ed;
                if (ShowEditBookmarkModal(hwnd, L"Add Bookmark", ed))
                {
                    ep_bookmarks::BookmarkItem bm;
                    bm.title = WideToUtf8(ed.title);
                    bm.target = WideToUtf8(ed.target);
                    bm.arguments = WideToUtf8(ed.arguments);
                    d->items.push_back(std::move(bm));
                    d->modified = true;
                    RefreshMgrList(d);
                }
            }
            else if (id == 203)
            {
                EditBmDialogData ed;
                ed.isFolder = true;
                if (ShowEditBookmarkModal(hwnd, L"Add Bookmark Folder", ed))
                {
                    ep_bookmarks::BookmarkItem bm;
                    bm.isFolder = true;
                    bm.title = WideToUtf8(ed.title);
                    d->items.push_back(std::move(bm));
                    d->modified = true;
                    RefreshMgrList(d);
                }
            }
            else if (id == 204 && sel >= 0 && sel < static_cast<int>(d->items.size()))
            {
                auto& bm = d->items[static_cast<size_t>(sel)];
                EditBmDialogData ed;
                ed.isFolder = bm.isFolder;
                ed.title = Utf8ToWide(bm.title);
                ed.target = Utf8ToWide(bm.target);
                ed.arguments = Utf8ToWide(bm.arguments);
                if (ShowEditBookmarkModal(hwnd, L"Edit Bookmark", ed))
                {
                    bm.title = WideToUtf8(ed.title);
                    bm.target = WideToUtf8(ed.target);
                    bm.arguments = WideToUtf8(ed.arguments);
                    d->modified = true;
                    RefreshMgrList(d);
                    SendMessageW(d->hList, LB_SETCURSEL, sel, 0);
                }
            }
            else if (id == 205 && sel >= 0 && sel < static_cast<int>(d->items.size()))
            {
                d->items.erase(d->items.begin() + sel);
                d->modified = true;
                RefreshMgrList(d);
            }
            else if (id == 206 && sel > 0 && sel < static_cast<int>(d->items.size()))
            {
                std::swap(d->items[static_cast<size_t>(sel)], d->items[static_cast<size_t>(sel - 1)]);
                d->modified = true;
                RefreshMgrList(d);
                SendMessageW(d->hList, LB_SETCURSEL, sel - 1, 0);
            }
            else if (id == 207 && sel >= 0 && sel + 1 < static_cast<int>(d->items.size()))
            {
                std::swap(d->items[static_cast<size_t>(sel)], d->items[static_cast<size_t>(sel + 1)]);
                d->modified = true;
                RefreshMgrList(d);
                SendMessageW(d->hList, LB_SETCURSEL, sel + 1, 0);
            }
            else if (id == 208)
            {
                if (ImportHtmlBookmarksInteractive(hwnd, d->items))
                {
                    d->modified = true;
                    RefreshMgrList(d);
                }
            }
            else if (id == 209)
            {
                ExportHtmlBookmarksInteractive(hwnd, d->items);
            }
            else if (id == IDCANCEL)
            {
                DestroyWindow(hwnd);
            }
            return 0;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    // -------------------------------------------------------------------------
    // Tab Group Management
    // -------------------------------------------------------------------------
    TabGroup* FindGroupByBar(HWND hwndBar)
    {
        for (auto& g : g_cl.groups)
            if (g.hwndBar == hwndBar) return &g;
        return nullptr;
    }

    TabGroup* FindGroupById(uint64_t id)
    {
        for (auto& g : g_cl.groups)
            if (g.id == id) return &g;
        return nullptr;
    }

    TabGroup* FindGroupContainingExplorer(HWND hwndExp, int* outIdx = nullptr)
    {
        for (auto& g : g_cl.groups)
        {
            for (int i = 0; i < static_cast<int>(g.tabs.size()); ++i)
            {
                if (g.tabs[static_cast<size_t>(i)].hwndExplorer == hwndExp)
                {
                    if (outIdx) *outIdx = i;
                    return &g;
                }
            }
        }
        return nullptr;
    }

    LRESULT CALLBACK StExEditSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
    {
        if (msg == WM_KEYDOWN)
        {
            if (wp == VK_RETURN)
            {
                HWND hBar = GetParent(hwnd);
                TabGroup* g = FindGroupByBar(hBar);
                if (g && !g->tabs.empty())
                {
                    wchar_t buf[1024] = {};
                    GetWindowTextW(hwnd, buf, ARRAYSIZE(buf));
                    HWND hExp = g->tabs[static_cast<size_t>(g->activeTab)].hwndExplorer;
                    bool elevated = ((GetKeyState(VK_LWIN) & 0x8000) != 0) ||
                                    (((GetKeyState(VK_CONTROL) & 0x8000) != 0) && ((GetKeyState(VK_SHIFT) & 0x8000) != 0));
                    StExBar_ExecuteInlineCommandOrFilter(hExp, buf, elevated ? TRUE : FALSE);
                    if (buf[0] != L'/' && buf[0] != L':')
                        SetWindowTextW(hwnd, L"");
                    SetForegroundWindow(hExp);
                }
                return 0;
            }
            if (wp == VK_ESCAPE)
            {
                SetWindowTextW(hwnd, L"");
                HWND hBar = GetParent(hwnd);
                TabGroup* g = FindGroupByBar(hBar);
                if (g && !g->tabs.empty())
                    SetForegroundWindow(g->tabs[static_cast<size_t>(g->activeTab)].hwndExplorer);
                return 0;
            }
        }
        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    HWND CreateBarWindowForGroup(HWND hwndOwner)
    {
        HWND hwndBar = CreateWindowExW(
            WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_ACCEPTFILES,
            kCloverBarClass,
            L"ExplorerPatcher Clover Bar",
            WS_POPUP,
            0, 0, 600, 60,
            hwndOwner, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (hwndBar) DragAcceptFiles(hwndBar, TRUE);
        return hwndBar;
    }

    void EnsureStExEditControl(TabGroup& g, UINT dpi)
    {
        if (!g.hwndBar || !IsWindow(g.hwndBar)) return;
        if (!g.hwndStExEdit || !IsWindow(g.hwndStExEdit))
        {
            g.hwndStExEdit = CreateWindowExW(
                WS_EX_CLIENTEDGE,
                L"EDIT",
                L"",
                WS_CHILD | ES_AUTOHSCROLL,
                0, 0, ScaleDip(160, dpi), ScaleDip(22, dpi),
                g.hwndBar, nullptr, GetModuleHandleW(nullptr), nullptr);
            if (g.hwndStExEdit)
            {
                EnsureFonts(dpi);
                SendMessageW(g.hwndStExEdit, WM_SETFONT, reinterpret_cast<WPARAM>(g_cl.hFontUi), TRUE);
                SendMessageW(g.hwndStExEdit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Cmd or /filter..."));
                SetWindowSubclass(g.hwndStExEdit, StExEditSubclassProc, 1, 0);
            }
        }
    }

    void SyncBarPlacement(TabGroup& g)
    {
        if (g.tabs.empty()) return;
        if (g.activeTab < 0 || g.activeTab >= static_cast<int>(g.tabs.size()))
            g.activeTab = 0;

        HWND hActiveExp = g.tabs[static_cast<size_t>(g.activeTab)].hwndExplorer;
        if (!IsWindow(hActiveExp)) return;

        UINT dpi = GetWindowDpiSafe(hActiveExp);
        int barH = GetTotalBarHeightPx(dpi);
        if (barH <= 0 || !IsWindowVisible(hActiveExp) || IsIconic(hActiveExp))
        {
            if (g.hwndBar && IsWindow(g.hwndBar))
                ShowWindow(g.hwndBar, SW_HIDE);
            return;
        }

        RECT rcExp = {};
        if (!GetWindowRect(hActiveExp, &rcExp)) return;

        // Account for invisible DWM drop-shadow borders if available
        RECT rcExt = rcExp;
        if (SUCCEEDED(DwmGetWindowAttribute(hActiveExp, DWMWA_EXTENDED_FRAME_BOUNDS, &rcExt, sizeof(rcExt))))
        {
            if (rcExt.right > rcExt.left && rcExt.bottom > rcExt.top)
                rcExp = rcExt;
        }

        g.lastExplorerRect = rcExp;
        int x = rcExp.left;
        int w = (std::max)(ScaleDip(240, dpi), static_cast<int>(rcExp.right - rcExp.left));
        int y = rcExp.top - barH;

        // If maximized or too close to top of monitor work area, dock cleanly right along the top edge
        HMONITOR hMon = MonitorFromWindow(hActiveExp, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi = { sizeof(mi) };
        if (GetMonitorInfoW(hMon, &mi))
        {
            if (y < mi.rcWork.top)
                y = mi.rcWork.top;
        }

        if (!g.hwndBar || !IsWindow(g.hwndBar))
            g.hwndBar = CreateBarWindowForGroup(hActiveExp);
        if (!g.hwndBar) return;

        if (g_cl.cfg.stExBar != 0)
            EnsureStExEditControl(g, dpi);

        // Re-owner to the currently active tab's Explorer window so Z-order tracks natively
        SetWindowLongPtrW(g.hwndBar, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(hActiveExp));

        HWND hFg = GetForegroundWindow();
        g.activeWindow = (hFg == hActiveExp || hFg == g.hwndBar);

        SetWindowPos(g.hwndBar, HWND_TOP, x, y, w, barH,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        InvalidateRect(g.hwndBar, nullptr, FALSE);
    }

    void SwitchGroupActiveTab(TabGroup& g, int newIdx)
    {
        if (newIdx < 0 || newIdx >= static_cast<int>(g.tabs.size())) return;
        if (newIdx == g.activeTab)
        {
            SetForegroundWindow(g.tabs[static_cast<size_t>(newIdx)].hwndExplorer);
            SyncBarPlacement(g);
            return;
        }

        HWND hOld = g.tabs[static_cast<size_t>(g.activeTab)].hwndExplorer;
        HWND hNew = g.tabs[static_cast<size_t>(newIdx)].hwndExplorer;
        RECT rc = {};
        if (IsWindow(hOld) && GetWindowRect(hOld, &rc))
        {
            BOOL wasZoomed = IsZoomed(hOld);
            if (wasZoomed)
                ShowWindow(hNew, SW_MAXIMIZE);
            else
                SetWindowPos(hNew, HWND_TOP, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, SWP_SHOWWINDOW);
            ShowWindow(hOld, SW_HIDE);
        }
        else
        {
            ShowWindow(hNew, SW_SHOW);
        }

        g.activeTab = newIdx;
        g_cl.lastActiveGroupId = g.id;
        SetForegroundWindow(hNew);
        SyncBarPlacement(g);
    }

    void CloseTabInGroup(TabGroup& g, int idx)
    {
        if (idx < 0 || idx >= static_cast<int>(g.tabs.size())) return;
        TabEntry entry = g.tabs[static_cast<size_t>(idx)];
        if (!entry.path.empty())
        {
            g_cl.closedTabs.push_front(entry.path);
            if (g_cl.closedTabs.size() > 32) g_cl.closedTabs.pop_back();
        }

        g.tabs.erase(g.tabs.begin() + idx);
        if (IsWindow(entry.hwndExplorer))
        {
            ep_chrome_theme::ApplyThemeToExplorerDwm(entry.hwndExplorer, g_cl.theme, false);
            PostMessageW(entry.hwndExplorer, WM_CLOSE, 0, 0);
        }

        if (!g.tabs.empty())
        {
            int nextIdx = (std::min)(idx, static_cast<int>(g.tabs.size()) - 1);
            g.activeTab = -1;
            SwitchGroupActiveTab(g, nextIdx);
        }
        else if (g.hwndBar && IsWindow(g.hwndBar))
        {
            DestroyWindow(g.hwndBar);
            g.hwndBar = nullptr;
        }
    }

    void DetachTabFromGroup(TabGroup& g, int idx, POINT dropScreen)
    {
        if (g.tabs.size() <= 1 || idx < 0 || idx >= static_cast<int>(g.tabs.size())) return;
        TabEntry detached = g.tabs[static_cast<size_t>(idx)];
        g.tabs.erase(g.tabs.begin() + idx);
        int nextIdx = (std::min)(idx, static_cast<int>(g.tabs.size()) - 1);
        g.activeTab = -1;
        SwitchGroupActiveTab(g, nextIdx);

        TabGroup ng;
        ng.id = g_cl.nextGroupId++;
        ng.tabs.push_back(detached);
        ng.activeTab = 0;

        RECT rc = {};
        if (GetWindowRect(detached.hwndExplorer, &rc))
        {
            int w = rc.right - rc.left;
            int h = rc.bottom - rc.top;
            SetWindowPos(detached.hwndExplorer, HWND_TOP, dropScreen.x - w / 3, dropScreen.y, w, h, SWP_SHOWWINDOW);
        }
        else
        {
            ShowWindow(detached.hwndExplorer, SW_SHOW);
        }
        SetForegroundWindow(detached.hwndExplorer);
        g_cl.groups.push_back(std::move(ng));
        SyncBarPlacement(g_cl.groups.back());
    }

    void ReconcileExplorerWindows()
    {
        const bool wantBar = (g_cl.cfg.tabsMode != EP_CLOVER_TABS_DISABLED) || (g_cl.cfg.bookmarkBar != 0) || (g_cl.cfg.stExBar != 0);
        const bool wantDwm = (g_cl.cfg.chromeTheme != ep_chrome_theme::PresetSystemChrome || g_cl.theme.data.isCustom) &&
                             (g_cl.cfg.chromeThemeDwm != 0);

        // 1. Collect all existing CabinetWClass windows
        std::vector<HWND> liveExplorers;
        EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL
        {
            if (IsExplorerWindow(hwnd))
            {
                auto* vec = reinterpret_cast<std::vector<HWND>*>(lp);
                vec->push_back(hwnd);
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&liveExplorers));

        // If completely disabled, restore any hidden tabs & DWM attributes and tear down bars
        if (!wantBar)
        {
            for (auto& g : g_cl.groups)
            {
                for (auto& t : g.tabs)
                {
                    if (IsWindow(t.hwndExplorer))
                    {
                        ShowWindow(t.hwndExplorer, SW_SHOW);
                        ep_chrome_theme::ApplyThemeToExplorerDwm(t.hwndExplorer, g_cl.theme, wantDwm);
                    }
                }
                if (g.hwndBar && IsWindow(g.hwndBar)) DestroyWindow(g.hwndBar);
            }
            g_cl.groups.clear();
            for (HWND h : liveExplorers)
                ep_chrome_theme::ApplyThemeToExplorerDwm(h, g_cl.theme, wantDwm);
            return;
        }

        // 2. Prune closed Explorer windows from groups
        for (auto it = g_cl.groups.begin(); it != g_cl.groups.end(); )
        {
            auto& g = *it;
            for (int i = static_cast<int>(g.tabs.size()) - 1; i >= 0; --i)
            {
                if (!IsWindow(g.tabs[static_cast<size_t>(i)].hwndExplorer))
                {
                    g.tabs.erase(g.tabs.begin() + i);
                    if (g.activeTab >= i && g.activeTab > 0) g.activeTab--;
                }
            }
            if (g.tabs.empty())
            {
                if (g.hwndBar && IsWindow(g.hwndBar)) DestroyWindow(g.hwndBar);
                it = g_cl.groups.erase(it);
            }
            else
            {
                if (g.activeTab < 0 || g.activeTab >= static_cast<int>(g.tabs.size()))
                    g.activeTab = 0;
                // Ensure the active tab is visible if it was hidden earlier
                HWND hAct = g.tabs[static_cast<size_t>(g.activeTab)].hwndExplorer;
                if (IsWindow(hAct) && !IsWindowVisible(hAct) && !IsIconic(hAct))
                    ShowWindow(hAct, SW_SHOW);
                ++it;
            }
        }

        // 3. Attach newly discovered Explorer windows
        for (HWND hExp : liveExplorers)
        {
            if (FindGroupContainingExplorer(hExp)) continue;
            if (!IsWindowVisible(hExp)) continue;

            TabEntry entry;
            entry.hwndExplorer = hExp;
            QueryExplorerWindowPath(hExp, entry.path, entry.title);

            TabGroup* targetGroup = nullptr;
            if (g_cl.cfg.tabsMode != EP_CLOVER_TABS_DISABLED)
            {
                if (g_cl.pendingAttachGroupId != 0 && GetTickCount64() <= g_cl.pendingAttachDeadline)
                {
                    targetGroup = FindGroupById(g_cl.pendingAttachGroupId);
                    g_cl.pendingAttachGroupId = 0;
                }
                else if (g_cl.cfg.tabsMode == EP_CLOVER_TABS_AUTO_ATTACH && !g_cl.groups.empty())
                {
                    targetGroup = FindGroupById(g_cl.lastActiveGroupId);
                    if (!targetGroup) targetGroup = &g_cl.groups.front();
                }
            }

            if (targetGroup)
            {
                targetGroup->tabs.push_back(std::move(entry));
                SwitchGroupActiveTab(*targetGroup, static_cast<int>(targetGroup->tabs.size()) - 1);
            }
            else
            {
                TabGroup ng;
                ng.id = g_cl.nextGroupId++;
                ng.tabs.push_back(std::move(entry));
                ng.activeTab = 0;
                g_cl.groups.push_back(std::move(ng));
                g_cl.lastActiveGroupId = g_cl.groups.back().id;
            }
        }

        // 4. Refresh active titles, DWM caption colors, and bar placement
        HWND hFg = GetForegroundWindow();
        for (auto& g : g_cl.groups)
        {
            for (int i = 0; i < static_cast<int>(g.tabs.size()); ++i)
            {
                auto& t = g.tabs[static_cast<size_t>(i)];
                if (i == g.activeTab)
                {
                    QueryExplorerWindowPath(t.hwndExplorer, t.path, t.title);
                    if (hFg == t.hwndExplorer) g_cl.lastActiveGroupId = g.id;
                }
                ep_chrome_theme::ApplyThemeToExplorerDwm(t.hwndExplorer, g_cl.theme, wantDwm);
            }
            SyncBarPlacement(g);
        }
    }

    // -------------------------------------------------------------------------
    // GDI+ Painting for Chrome-Style Tab Bar & Bookmark Bar
    // -------------------------------------------------------------------------
    void DrawRoundedRectPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r)
    {
        float d = r * 2.0f;
        path.AddArc(x, y, d, d, 180.0f, 90.0f);
        path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
        path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
        path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
        path.CloseFigure();
    }

    void DrawChromeTabShape(Gdiplus::Graphics& g, const RECT& rc, float radius, const ep_chrome_theme::RgbColor& fill,
                            const ep_chrome_theme::RgbColor& border, bool isActive)
    {
        float x = static_cast<float>(rc.left);
        float y = static_cast<float>(rc.top);
        float w = static_cast<float>(rc.right - rc.left);
        float h = static_cast<float>(rc.bottom - rc.top);
        if (w <= 4.0f || h <= 4.0f) return;

        float d = radius * 2.0f;
        Gdiplus::GraphicsPath path;
        path.AddLine(x, y + h, x, y + radius);
        path.AddArc(x, y, d, d, 180.0f, 90.0f);
        path.AddLine(x + radius, y, x + w - radius, y);
        path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
        path.AddLine(x + w, y + radius, x + w, y + h);
        path.CloseFigure();

        Gdiplus::SolidBrush br(Gdiplus::Color(255, fill.r, fill.g, fill.b));
        g.FillPath(&br, &path);

        if (isActive)
        {
            Gdiplus::Pen pen(Gdiplus::Color(110, border.r, border.g, border.b), 1.0f);
            g.DrawPath(&pen, &path);
        }
    }

    void PaintCloverBar(HWND hwnd, TabGroup& g)
    {
        PAINTSTRUCT ps = {};
        HDC hdcScreen = BeginPaint(hwnd, &ps);
        RECT rcClient = {};
        GetClientRect(hwnd, &rcClient);
        int cw = rcClient.right - rcClient.left;
        int ch = rcClient.bottom - rcClient.top;
        if (cw <= 0 || ch <= 0)
        {
            EndPaint(hwnd, &ps);
            return;
        }

        HDC hdc = CreateCompatibleDC(hdcScreen);
        HBITMAP hBmp = CreateCompatibleBitmap(hdcScreen, cw, ch);
        HGDIOBJ hOldBmp = SelectObject(hdc, hBmp);

        UINT dpi = GetWindowDpiSafe(hwnd);
        EnsureFonts(dpi);
        ep_chrome_theme::EnsureGdiplusStarted();

        const auto& td = g_cl.theme.data;
        int tabRowH = GetTabRowHeightPx(dpi);
        int bmRowH  = GetBookmarkRowHeightPx(dpi);

        // 1. Paint Chrome-style Tab Strip
        if (tabRowH > 0)
        {
            RECT rcTabStrip = { 0, 0, cw, tabRowH };
            ep_chrome_theme::PaintThemeBackground(hdc, rcTabStrip, g_cl.theme, ep_chrome_theme::kSurfaceFrame, g.activeWindow);

            Gdiplus::Graphics gfx(hdc);
            gfx.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

            int padX = ScaleDip(8, dpi);
            int topPad = ScaleDip(4, dpi);
            int newBtnW = ScaleDip(28, dpi);
            int availW = (std::max)(ScaleDip(60, dpi), cw - padX * 2 - newBtnW - ScaleDip(8, dpi));

            int pinnedCount = 0;
            int normalCount = 0;
            for (const auto& t : g.tabs)
                if (t.pinned) ++pinnedCount; else ++normalCount;

            int pinW = ScaleDip(36, dpi);
            int remW = (std::max)(ScaleDip(40, dpi), availW - pinnedCount * (pinW + ScaleDip(2, dpi)));
            int normW = (normalCount > 0) ? (std::min)(ScaleDip(210, dpi), (std::max)(ScaleDip(74, dpi), remW / normalCount)) : ScaleDip(160, dpi);

            int curX = padX;
            SetBkMode(hdc, TRANSPARENT);

            for (int i = 0; i < static_cast<int>(g.tabs.size()); ++i)
            {
                auto& tab = g.tabs[static_cast<size_t>(i)];
                int tw = tab.pinned ? pinW : normW;
                if (curX + tw > cw - newBtnW - padX) tw = (std::max)(ScaleDip(32, dpi), cw - newBtnW - padX - curX);

                tab.rcTab = { curX, topPad, curX + tw, tabRowH };
                bool isAct = (i == g.activeTab);
                bool isHov = (i == g.hoverTab);

                if (isAct)
                {
                    DrawChromeTabShape(gfx, tab.rcTab, static_cast<float>(ScaleDip(8, dpi)), td.toolbar, td.separator, true);
                    // Subtle accent top highlight
                    Gdiplus::Pen accPen(Gdiplus::Color(220, td.accent.r, td.accent.g, td.accent.b), 2.0f);
                    gfx.DrawLine(&accPen,
                                 static_cast<float>(tab.rcTab.left + ScaleDip(8, dpi)),
                                 static_cast<float>(tab.rcTab.top + 1),
                                 static_cast<float>(tab.rcTab.right - ScaleDip(8, dpi)),
                                 static_cast<float>(tab.rcTab.top + 1));
                }
                else if (isHov)
                {
                    DrawChromeTabShape(gfx, tab.rcTab, static_cast<float>(ScaleDip(8, dpi)), td.tabHover, td.separator, false);
                }
                else
                {
                    // Vertical separator between inactive tabs
                    if (i > 0 && (i - 1) != g.activeTab)
                    {
                        Gdiplus::Pen sepPen(Gdiplus::Color(130, td.separator.r, td.separator.g, td.separator.b), 1.0f);
                        gfx.DrawLine(&sepPen,
                                     static_cast<float>(tab.rcTab.left),
                                     static_cast<float>(tab.rcTab.top + ScaleDip(6, dpi)),
                                     static_cast<float>(tab.rcTab.left),
                                     static_cast<float>(tab.rcTab.bottom - ScaleDip(6, dpi)));
                    }
                }

                // Draw small Shell icon
                int icoSz = ScaleDip(16, dpi);
                int icoX = tab.rcTab.left + (tab.pinned ? (tw - icoSz) / 2 : ScaleDip(9, dpi));
                int icoY = tab.rcTab.top + ((tab.rcTab.bottom - tab.rcTab.top) - icoSz) / 2;
                HICON hIco = GetSmallIconForPath(tab.path, false);
                if (hIco) DrawIconEx(hdc, icoX, icoY, hIco, icoSz, icoSz, 0, nullptr, DI_NORMAL);

                // Close button & text for non-pinned tabs
                if (!tab.pinned)
                {
                    int closeSz = ScaleDip(16, dpi);
                    tab.rcClose = {
                        tab.rcTab.right - closeSz - ScaleDip(6, dpi),
                        tab.rcTab.top + ((tab.rcTab.bottom - tab.rcTab.top) - closeSz) / 2,
                        tab.rcTab.right - ScaleDip(6, dpi),
                        tab.rcTab.top + ((tab.rcTab.bottom - tab.rcTab.top) + closeSz) / 2
                    };

                    if (i == g.hoverCloseTab)
                    {
                        Gdiplus::SolidBrush cbr(Gdiplus::Color(70, td.tabText.r, td.tabText.g, td.tabText.b));
                        gfx.FillEllipse(&cbr,
                                        static_cast<float>(tab.rcClose.left),
                                        static_cast<float>(tab.rcClose.top),
                                        static_cast<float>(closeSz),
                                        static_cast<float>(closeSz));
                    }

                    const auto& xCol = isAct ? td.tabText : td.tabBackgroundText;
                    Gdiplus::Pen xPen(Gdiplus::Color(210, xCol.r, xCol.g, xCol.b), 1.4f);
                    int m = ScaleDip(4, dpi);
                    gfx.DrawLine(&xPen,
                                 static_cast<float>(tab.rcClose.left + m),  static_cast<float>(tab.rcClose.top + m),
                                 static_cast<float>(tab.rcClose.right - m), static_cast<float>(tab.rcClose.bottom - m));
                    gfx.DrawLine(&xPen,
                                 static_cast<float>(tab.rcClose.right - m), static_cast<float>(tab.rcClose.top + m),
                                 static_cast<float>(tab.rcClose.left + m),  static_cast<float>(tab.rcClose.bottom - m));

                    RECT rcText = {
                        icoX + icoSz + ScaleDip(6, dpi),
                        tab.rcTab.top,
                        tab.rcClose.left - ScaleDip(4, dpi),
                        tab.rcTab.bottom
                    };
                    SelectObject(hdc, isAct ? g_cl.hFontBold : g_cl.hFontUi);
                    SetTextColor(hdc, ep_chrome_theme::ToColorRef(isAct ? td.tabText : td.tabBackgroundText));
                    DrawTextW(hdc, tab.title.c_str(), -1, &rcText, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                }
                else
                {
                    tab.rcClose = {};
                }

                curX += tw + ScaleDip(2, dpi);
            }

            // "+" New Tab Button
            int plusSz = ScaleDip(24, dpi);
            g.rcNewTab = {
                curX + ScaleDip(4, dpi),
                topPad + ((tabRowH - topPad) - plusSz) / 2,
                curX + ScaleDip(4, dpi) + plusSz,
                topPad + ((tabRowH - topPad) + plusSz) / 2
            };
            if (g.hoverNewTab)
            {
                Gdiplus::SolidBrush nbh(Gdiplus::Color(55, td.tabBackgroundText.r, td.tabBackgroundText.g, td.tabBackgroundText.b));
                gfx.FillEllipse(&nbh,
                                static_cast<float>(g.rcNewTab.left), static_cast<float>(g.rcNewTab.top),
                                static_cast<float>(plusSz), static_cast<float>(plusSz));
            }
            Gdiplus::Pen plusPen(Gdiplus::Color(230, td.buttonIcon.r, td.buttonIcon.g, td.buttonIcon.b), 1.6f);
            float cx = (g.rcNewTab.left + g.rcNewTab.right) * 0.5f;
            float cy = (g.rcNewTab.top + g.rcNewTab.bottom) * 0.5f;
            float arm = static_cast<float>(ScaleDip(5, dpi));
            gfx.DrawLine(&plusPen, cx - arm, cy, cx + arm, cy);
            gfx.DrawLine(&plusPen, cx, cy - arm, cx, cy + arm);
        }

        // 2. Paint Clover / Chrome Bookmark Bar
        g.visibleBms.clear();
        g.hasOverflow = false;
        g.overflowStartIndex = g_cl.bookmarks.size();

        if (bmRowH > 0)
        {
            RECT rcBmStrip = { 0, tabRowH, cw, tabRowH + bmRowH };
            ep_chrome_theme::PaintThemeBackground(hdc, rcBmStrip, g_cl.theme, ep_chrome_theme::kSurfaceToolbar, g.activeWindow);

            Gdiplus::Graphics gfx(hdc);
            gfx.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

            int padX = ScaleDip(8, dpi);
            int rightReserve = ScaleDip(58, dpi); // space for overflow chevron + add star button
            int curX = padX;
            int icoSz = ScaleDip(16, dpi);
            int itemH = bmRowH - ScaleDip(4, dpi);
            int itemY = tabRowH + ScaleDip(2, dpi);

            SelectObject(hdc, g_cl.hFontUi);
            SetBkMode(hdc, TRANSPARENT);

            for (size_t i = 0; i < g_cl.bookmarks.size(); ++i)
            {
                const auto& bm = g_cl.bookmarks[i];
                std::wstring titleW = Utf8ToWide(bm.title);
                if (titleW.empty()) titleW = Utf8ToWide(bm.target);

                SIZE textSz = {};
                GetTextExtentPoint32W(hdc, titleW.c_str(), static_cast<int>(titleW.size()), &textSz);
                int maxLabelW = ScaleDip(135, dpi);
                int labelW = (std::min)(static_cast<int>(textSz.cx), maxLabelW);
                int itemW = ScaleDip(6, dpi) + icoSz + ScaleDip(5, dpi) + labelW + ScaleDip(8, dpi) + (bm.isFolder ? ScaleDip(10, dpi) : 0);

                if (curX + itemW > cw - rightReserve)
                {
                    g.hasOverflow = true;
                    g.overflowStartIndex = i;
                    break;
                }

                RECT rcItem = { curX, itemY, curX + itemW, itemY + itemH };
                if (static_cast<int>(i) == g.hoverBm)
                {
                    Gdiplus::GraphicsPath hp;
                    DrawRoundedRectPath(hp, static_cast<float>(rcItem.left), static_cast<float>(rcItem.top),
                                        static_cast<float>(itemW), static_cast<float>(itemH), static_cast<float>(ScaleDip(4, dpi)));
                    Gdiplus::SolidBrush hbr(Gdiplus::Color(255, td.bookmarkHover.r, td.bookmarkHover.g, td.bookmarkHover.b));
                    gfx.FillPath(&hbr, &hp);
                }

                HICON hIco = GetSmallIconForPath(Utf8ToWide(bm.target), bm.isFolder);
                if (hIco)
                {
                    DrawIconEx(hdc, rcItem.left + ScaleDip(6, dpi), rcItem.top + (itemH - icoSz) / 2,
                               hIco, icoSz, icoSz, 0, nullptr, DI_NORMAL);
                }

                RECT rcLabel = {
                    rcItem.left + ScaleDip(6, dpi) + icoSz + ScaleDip(5, dpi),
                    rcItem.top,
                    rcItem.right - ScaleDip(bm.isFolder ? 14 : 6, dpi),
                    rcItem.bottom
                };
                SetTextColor(hdc, ep_chrome_theme::ToColorRef(td.bookmarkText));
                DrawTextW(hdc, titleW.c_str(), -1, &rcLabel, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

                if (bm.isFolder)
                {
                    // Small downward triangle indicator for bookmark folder
                    float tx = static_cast<float>(rcItem.right - ScaleDip(9, dpi));
                    float ty = static_cast<float>(rcItem.top + itemH / 2 - ScaleDip(1, dpi));
                    Gdiplus::PointF pts[3] = {
                        { tx, ty },
                        { tx + ScaleDip(5, dpi), ty },
                        { tx + ScaleDip(2, dpi) + 0.5f, ty + ScaleDip(3, dpi) }
                    };
                    Gdiplus::SolidBrush triBr(Gdiplus::Color(190, td.bookmarkText.r, td.bookmarkText.g, td.bookmarkText.b));
                    gfx.FillPolygon(&triBr, pts, 3);
                }

                g.visibleBms.push_back({ i, rcItem });
                curX += itemW + ScaleDip(2, dpi);
            }

            // Right-side Quick Add Bookmark ("+") button
            int btnSz = ScaleDip(22, dpi);
            g.rcAddBm = { cw - padX - btnSz, itemY + (itemH - btnSz) / 2, cw - padX, itemY + (itemH + btnSz) / 2 };
            if (g.hoverAddBm)
            {
                Gdiplus::GraphicsPath hp;
                DrawRoundedRectPath(hp, static_cast<float>(g.rcAddBm.left), static_cast<float>(g.rcAddBm.top),
                                    static_cast<float>(btnSz), static_cast<float>(btnSz), static_cast<float>(ScaleDip(4, dpi)));
                Gdiplus::SolidBrush hbr(Gdiplus::Color(255, td.bookmarkHover.r, td.bookmarkHover.g, td.bookmarkHover.b));
                gfx.FillPath(&hbr, &hp);
            }
            SetTextColor(hdc, ep_chrome_theme::ToColorRef(td.accent));
            SelectObject(hdc, g_cl.hFontBold);
            DrawTextW(hdc, L"\u2605", -1, &g.rcAddBm, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            // Overflow chevron ">>" button if needed
            if (g.hasOverflow)
            {
                g.rcOverflow = { g.rcAddBm.left - btnSz - ScaleDip(4, dpi), g.rcAddBm.top, g.rcAddBm.left - ScaleDip(4, dpi), g.rcAddBm.bottom };
                if (g.hoverOverflow)
                {
                    Gdiplus::GraphicsPath hp;
                    DrawRoundedRectPath(hp, static_cast<float>(g.rcOverflow.left), static_cast<float>(g.rcOverflow.top),
                                        static_cast<float>(btnSz), static_cast<float>(btnSz), static_cast<float>(ScaleDip(4, dpi)));
                    Gdiplus::SolidBrush hbr(Gdiplus::Color(255, td.bookmarkHover.r, td.bookmarkHover.g, td.bookmarkHover.b));
                    gfx.FillPath(&hbr, &hp);
                }
                SetTextColor(hdc, ep_chrome_theme::ToColorRef(td.bookmarkText));
                DrawTextW(hdc, L"\u00BB", -1, &g.rcOverflow, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
            else
            {
                g.rcOverflow = {};
            }
        }

        // 3. Paint Inline StExBar Command & Filter Row (tools.stefankueng.com/StExBar.html)
        g.visibleStExBtns.clear();
        int stExRowH = GetStExRowHeightPx(dpi);
        if (stExRowH > 0)
        {
            int stY = tabRowH + bmRowH;
            RECT rcStStrip = { 0, stY, cw, stY + stExRowH };
            ep_chrome_theme::PaintThemeBackground(hdc, rcStStrip, g_cl.theme, ep_chrome_theme::kSurfaceToolbar, g.activeWindow);

            if (bmRowH > 0)
            {
                HPEN hRowSep = CreatePen(PS_SOLID, 1, ep_chrome_theme::ToColorRef(td.separator));
                HGDIOBJ hOldP = SelectObject(hdc, hRowSep);
                MoveToEx(hdc, 0, stY, nullptr);
                LineTo(hdc, cw, stY);
                SelectObject(hdc, hOldP);
                DeleteObject(hRowSep);
            }

            Gdiplus::Graphics gfx(hdc);
            gfx.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            SelectObject(hdc, g_cl.hFontUi);
            SetBkMode(hdc, TRANSPARENT);

            int padX = ScaleDip(8, dpi);
            int editW = (std::min)(ScaleDip(196, dpi), (std::max)(ScaleDip(110, dpi), cw / 5));
            int maxBtnRight = cw - padX - editW - ScaleDip(8, dpi);
            int curX = padX;
            int itemY = stY + ScaleDip(3, dpi);
            int itemH = stExRowH - ScaleDip(6, dpi);

            // "StEx" badge label
            SelectObject(hdc, g_cl.hFontBold);
            SetTextColor(hdc, ep_chrome_theme::ToColorRef(td.accent));
            RECT rcBrand = { curX, itemY, curX + ScaleDip(34, dpi), itemY + itemH };
            DrawTextW(hdc, L"StEx", -1, &rcBrand, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            curX += ScaleDip(36, dpi);

            SelectObject(hdc, g_cl.hFontUi);
            bool sysShown = (StExBar_AreSystemFilesShown() != FALSE);
            bool extShown = (StExBar_AreExtensionsShown() != FALSE);

            static const wchar_t* kStLabels[kStExBtnCount] = {
                L"Options",
                L"Show system files",
                L"Show extensions",
                L"Console",
                L"PowerShell",
                L"Copy Names",
                L"Copy Paths",
                L"New Folder",
                L"Rename",
                L"Move to subfolder"
            };

            for (int b = 0; b < kStExBtnCount; ++b)
            {
                SIZE tsz = {};
                const wchar_t* lbl = kStLabels[b];
                GetTextExtentPoint32W(hdc, lbl, static_cast<int>(wcslen(lbl)), &tsz);
                int bw = static_cast<int>(tsz.cx) + ScaleDip(14, dpi);
                if (curX + bw > maxBtnRight) break;

                RECT rcB = { curX, itemY, curX + bw, itemY + itemH };
                bool isToggled = (b == kStExBtnShowSys && sysShown) || (b == kStExBtnShowExt && extShown);
                bool isHov = (b == g.hoverStExBtn);

                if (isToggled || isHov)
                {
                    Gdiplus::GraphicsPath hp;
                    DrawRoundedRectPath(hp, static_cast<float>(rcB.left), static_cast<float>(rcB.top),
                                        static_cast<float>(bw), static_cast<float>(itemH), static_cast<float>(ScaleDip(4, dpi)));
                    if (isToggled)
                    {
                        Gdiplus::SolidBrush tbr(Gdiplus::Color(isHov ? 85 : 55, td.accent.r, td.accent.g, td.accent.b));
                        gfx.FillPath(&tbr, &hp);
                        Gdiplus::Pen tpen(Gdiplus::Color(170, td.accent.r, td.accent.g, td.accent.b), 1.0f);
                        gfx.DrawPath(&tpen, &hp);
                    }
                    else
                    {
                        Gdiplus::SolidBrush hbr(Gdiplus::Color(255, td.bookmarkHover.r, td.bookmarkHover.g, td.bookmarkHover.b));
                        gfx.FillPath(&hbr, &hp);
                    }
                }

                SetTextColor(hdc, ep_chrome_theme::ToColorRef(td.bookmarkText));
                DrawTextW(hdc, lbl, -1, &rcB, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                g.visibleStExBtns.push_back({ b, rcB });
                curX += bw + ScaleDip(3, dpi);
            }

            // Position inline Command / Filter EDIT box on the right edge
            if (g.hwndStExEdit && IsWindow(g.hwndStExEdit))
            {
                int ex = cw - padX - editW;
                int ey = stY + ScaleDip(3, dpi);
                int eh = stExRowH - ScaleDip(6, dpi);
                SetWindowPos(g.hwndStExEdit, nullptr, ex, ey, editW, eh, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            }
        }
        else if (g.hwndStExEdit && IsWindow(g.hwndStExEdit))
        {
            ShowWindow(g.hwndStExEdit, SW_HIDE);
        }

        // Bottom 1px border separating bar from Explorer content
        HPEN hSep = CreatePen(PS_SOLID, 1, ep_chrome_theme::ToColorRef(td.separator));
        HGDIOBJ hOldPen = SelectObject(hdc, hSep);
        MoveToEx(hdc, 0, ch - 1, nullptr);
        LineTo(hdc, cw, ch - 1);
        SelectObject(hdc, hOldPen);
        DeleteObject(hSep);

        BitBlt(hdcScreen, 0, 0, cw, ch, hdc, 0, 0, SRCCOPY);
        SelectObject(hdc, hOldBmp);
        DeleteObject(hBmp);
        DeleteDC(hdc);
        EndPaint(hwnd, &ps);
    }

    // -------------------------------------------------------------------------
    // Bookmark Popup Menus & Context Menus
    // -------------------------------------------------------------------------
    void PopulateFolderSubmenu(HMENU hMenu, const std::vector<ep_bookmarks::BookmarkItem>& items,
                               size_t startIdx, std::vector<DynamicMenuTarget>& targets)
    {
        for (size_t i = startIdx; i < items.size(); ++i)
        {
            const auto& bm = items[i];
            std::wstring label = Utf8ToWide(bm.title.empty() ? bm.target : bm.title);
            if (bm.isFolder)
            {
                HMENU hSub = CreatePopupMenu();
                PopulateFolderSubmenu(hSub, bm.children, 0, targets);
                if (bm.children.empty())
                    AppendMenuW(hSub, MF_STRING | MF_GRAYED, 0, L"(Empty)");
                AppendMenuW(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(hSub), label.c_str());
            }
            else
            {
                UINT cmdId = kCmdDynamicBmBase + static_cast<UINT>(targets.size());
                targets.push_back({ bm.target, bm.arguments });
                AppendMenuW(hMenu, MF_STRING, cmdId, label.c_str());
            }
        }
    }

    void ShowBookmarkFolderPopup(HWND hwndBar, TabGroup& g, const std::vector<ep_bookmarks::BookmarkItem>& items, size_t startIdx, POINT ptScreen)
    {
        HMENU hMenu = CreatePopupMenu();
        std::vector<DynamicMenuTarget> targets;
        PopulateFolderSubmenu(hMenu, items, startIdx, targets);
        if (GetMenuItemCount(hMenu) == 0)
            AppendMenuW(hMenu, MF_STRING | MF_GRAYED, 0, L"(Empty)");

        SetForegroundWindow(hwndBar);
        UINT cmd = TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, ptScreen.x, ptScreen.y, 0, hwndBar, nullptr);
        DestroyMenu(hMenu);

        if (cmd >= kCmdDynamicBmBase && (cmd - kCmdDynamicBmBase) < targets.size())
        {
            const auto& t = targets[cmd - kCmdDynamicBmBase];
            bool ctrlDown = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            OpenBookmarkTarget(&g, t.target, t.arguments, ctrlDown, false);
        }
    }

    void AppendChromeThemeSubmenu(HMENU hParent)
    {
        HMENU hSub = CreatePopupMenu();
        static const wchar_t* kNames[6] = {
            L"System / Classic Chrome",
            L"Chrome Dark Slate",
            L"Clover Classic Green",
            L"Ocean Blue",
            L"Sunset Rose",
            L"High Contrast Midnight"
        };
        for (UINT i = 0; i < 6; ++i)
        {
            UINT flags = MF_STRING | ((g_cl.cfg.chromeTheme == i) ? MF_CHECKED : 0);
            AppendMenuW(hSub, flags, kCmdThemePresetBase + i, kNames[i]);
        }
        AppendMenuW(hSub, MF_SEPARATOR, 0, nullptr);
        std::wstring customLabel = L"Browse Chrome Theme (.crx / .zip / folder)...";
        if (g_cl.cfg.chromeTheme == ep_chrome_theme::PresetCustomCrx && !g_cl.theme.data.name.empty())
            customLabel = L"Custom: " + Utf8ToWide(g_cl.theme.data.name) + L" (Browse...)";
        AppendMenuW(hSub, MF_STRING | (g_cl.cfg.chromeTheme == ep_chrome_theme::PresetCustomCrx ? MF_CHECKED : 0),
                    kCmdThemeBrowseCrx, customLabel.c_str());
        AppendMenuW(hSub, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(hSub, MF_STRING | (g_cl.cfg.chromeThemeDwm ? MF_CHECKED : 0),
                    kCmdThemeToggleDwm, L"Tint Explorer Titlebar & Border (DWM)");

        AppendMenuW(hParent, MF_POPUP, reinterpret_cast<UINT_PTR>(hSub), L"Chrome Theme");
    }

    void HandleThemeMenuCommand(HWND hwndOwner, UINT cmd)
    {
        if (cmd >= kCmdThemePresetBase && cmd < kCmdThemePresetBase + 6)
        {
            DWORD preset = cmd - kCmdThemePresetBase;
            WriteRegDword(HKEY_CURRENT_USER, kRegEpKey, kValChromeTheme, preset);
            ExplorerClover_ReloadSettings();
        }
        else if (cmd == kCmdThemeBrowseCrx)
        {
            ExplorerClover_BrowseChromeTheme(hwndOwner);
        }
        else if (cmd == kCmdThemeToggleDwm)
        {
            DWORD next = g_cl.cfg.chromeThemeDwm ? 0u : 1u;
            WriteRegDword(HKEY_CURRENT_USER, kRegEpKey, kValChromeThemeDwm, next);
            ExplorerClover_ReloadSettings();
        }
    }

    void BookmarkActiveTabWithDialog(HWND hwndOwner, TabGroup& g)
    {
        if (g.tabs.empty()) return;
        const auto& t = g.tabs[static_cast<size_t>(g.activeTab)];
        EditBmDialogData ed;
        ed.title = t.title.empty() ? L"Folder" : t.title;
        ed.target = t.path;
        if (ShowEditBookmarkModal(hwndOwner, L"Add Folder Bookmark (Ctrl+D)", ed))
        {
            ep_bookmarks::BookmarkItem bm;
            bm.title = WideToUtf8(ed.title);
            bm.target = WideToUtf8(ed.target);
            bm.arguments = WideToUtf8(ed.arguments);
            g_cl.bookmarks.push_back(std::move(bm));
            SaveBookmarksToDisk(g_cl.bookmarks);
            for (auto& grp : g_cl.groups)
                if (grp.hwndBar) InvalidateRect(grp.hwndBar, nullptr, FALSE);
        }
    }

    void BookmarkAllTabsInGroup(TabGroup& g)
    {
        if (g.tabs.empty()) return;
        SYSTEMTIME st = {};
        GetLocalTime(&st);
        char folderName[64];
        sprintf_s(folderName, "Saved Tabs (%04u-%02u-%02u)", st.wYear, st.wMonth, st.wDay);

        ep_bookmarks::BookmarkItem folder;
        folder.isFolder = true;
        folder.title = folderName;
        for (const auto& t : g.tabs)
        {
            ep_bookmarks::BookmarkItem bm;
            bm.title = WideToUtf8(t.title.empty() ? t.path : t.title);
            bm.target = WideToUtf8(t.path);
            folder.children.push_back(std::move(bm));
        }
        g_cl.bookmarks.push_back(std::move(folder));
        SaveBookmarksToDisk(g_cl.bookmarks);
        for (auto& grp : g_cl.groups)
            if (grp.hwndBar) InvalidateRect(grp.hwndBar, nullptr, FALSE);
    }

    void ShowTabContextMenu(HWND hwndBar, TabGroup& g, int tabIdx, POINT ptScreen)
    {
        HMENU hMenu = CreatePopupMenu();
        AppendMenuW(hMenu, MF_STRING, kCmdTabNew, L"New Tab\tCtrl+T");
        if (tabIdx >= 0 && tabIdx < static_cast<int>(g.tabs.size()))
        {
            AppendMenuW(hMenu, MF_STRING, kCmdTabDuplicate, L"Duplicate Tab\tCtrl+K");
            AppendMenuW(hMenu, MF_STRING, kCmdTabPin, g.tabs[static_cast<size_t>(tabIdx)].pinned ? L"Unpin Tab" : L"Pin Tab");
            AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(hMenu, MF_STRING, kCmdTabBookmark, L"Bookmark This Folder...\tCtrl+D");
            AppendMenuW(hMenu, MF_STRING, kCmdTabBookmarkAll, L"Bookmark All Tabs\tCtrl+Shift+D");
            AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
            if (g.tabs.size() > 1)
                AppendMenuW(hMenu, MF_STRING, kCmdTabDetach, L"Detach Tab to New Window");
            AppendMenuW(hMenu, MF_STRING, kCmdTabClose, L"Close Tab\tCtrl+W");
            if (g.tabs.size() > 1)
                AppendMenuW(hMenu, MF_STRING, kCmdTabCloseOthers, L"Close Other Tabs");
            if (tabIdx + 1 < static_cast<int>(g.tabs.size()))
                AppendMenuW(hMenu, MF_STRING, kCmdTabCloseRight, L"Close Tabs to the Right");
        }
        AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(hMenu, MF_STRING | (g_cl.closedTabs.empty() ? MF_GRAYED : 0), kCmdTabReopen, L"Reopen Closed Tab\tCtrl+Shift+T");
        AppendMenuW(hMenu, MF_STRING | (g_cl.cfg.bookmarkBar ? MF_CHECKED : 0), kCmdToggleBmBar, L"Show Bookmark Bar\tCtrl+Shift+B");
        AppendChromeThemeSubmenu(hMenu);

        SetForegroundWindow(hwndBar);
        UINT cmd = TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, ptScreen.x, ptScreen.y, 0, hwndBar, nullptr);
        DestroyMenu(hMenu);

        switch (cmd)
        {
        case kCmdTabNew:
            OpenTargetInNewExplorer(L"shell:MyComputerFolder", L"", g.id);
            break;
        case kCmdTabDuplicate:
            if (tabIdx >= 0 && tabIdx < static_cast<int>(g.tabs.size()))
                OpenTargetInNewExplorer(g.tabs[static_cast<size_t>(tabIdx)].path, L"", g.id);
            break;
        case kCmdTabPin:
            if (tabIdx >= 0 && tabIdx < static_cast<int>(g.tabs.size()))
            {
                g.tabs[static_cast<size_t>(tabIdx)].pinned = !g.tabs[static_cast<size_t>(tabIdx)].pinned;
                InvalidateRect(hwndBar, nullptr, FALSE);
            }
            break;
        case kCmdTabBookmark:
            BookmarkActiveTabWithDialog(hwndBar, g);
            break;
        case kCmdTabBookmarkAll:
            BookmarkAllTabsInGroup(g);
            break;
        case kCmdTabReopen:
            if (!g_cl.closedTabs.empty())
            {
                std::wstring p = g_cl.closedTabs.front();
                g_cl.closedTabs.pop_front();
                OpenTargetInNewExplorer(p, L"", g.id);
            }
            break;
        case kCmdTabDetach:
            DetachTabFromGroup(g, tabIdx, ptScreen);
            break;
        case kCmdTabClose:
            CloseTabInGroup(g, tabIdx);
            break;
        case kCmdTabCloseOthers:
            for (int i = static_cast<int>(g.tabs.size()) - 1; i >= 0; --i)
                if (i != tabIdx && !g.tabs[static_cast<size_t>(i)].pinned)
                    CloseTabInGroup(g, i);
            break;
        case kCmdTabCloseRight:
            for (int i = static_cast<int>(g.tabs.size()) - 1; i > tabIdx; --i)
                if (!g.tabs[static_cast<size_t>(i)].pinned)
                    CloseTabInGroup(g, i);
            break;
        case kCmdToggleBmBar:
            WriteRegDword(HKEY_CURRENT_USER, kRegEpKey, kValBookmarkBar, g_cl.cfg.bookmarkBar ? 0u : 1u);
            ExplorerClover_ReloadSettings();
            break;
        default:
            HandleThemeMenuCommand(hwndBar, cmd);
            break;
        }
    }

    void ShowBookmarkContextMenu(HWND hwndBar, TabGroup& g, int bmIdx, POINT ptScreen)
    {
        HMENU hMenu = CreatePopupMenu();
        bool validBm = (bmIdx >= 0 && bmIdx < static_cast<int>(g_cl.bookmarks.size()));
        if (validBm)
        {
            const auto& bm = g_cl.bookmarks[static_cast<size_t>(bmIdx)];
            if (!bm.isFolder)
            {
                AppendMenuW(hMenu, MF_STRING, kCmdBmOpenCur, L"Open in Current Tab");
                if (g_cl.cfg.tabsMode != EP_CLOVER_TABS_DISABLED)
                    AppendMenuW(hMenu, MF_STRING, kCmdBmOpenNewTab, L"Open in New Tab");
                AppendMenuW(hMenu, MF_STRING, kCmdBmOpenNewWin, L"Open in New Window");
                AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
            }
            AppendMenuW(hMenu, MF_STRING, kCmdBmEdit, L"Edit Bookmark...");
            if (bmIdx > 0) AppendMenuW(hMenu, MF_STRING, kCmdBmMoveLeft, L"Move Left");
            if (bmIdx + 1 < static_cast<int>(g_cl.bookmarks.size())) AppendMenuW(hMenu, MF_STRING, kCmdBmMoveRight, L"Move Right");
            AppendMenuW(hMenu, MF_STRING, kCmdBmDelete, L"Delete Bookmark");
            AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
        }

        AppendMenuW(hMenu, MF_STRING, kCmdBmAddCurrent, L"Bookmark Current Folder...\tCtrl+D");
        AppendMenuW(hMenu, MF_STRING, kCmdBmAddFolder, L"Add Bookmark Folder...");
        AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(hMenu, MF_STRING, kCmdBmManage, L"Bookmark Manager...");
        AppendMenuW(hMenu, MF_STRING, kCmdBmImportHtml, L"Import Bookmarks from HTML...");
        AppendMenuW(hMenu, MF_STRING, kCmdBmExportHtml, L"Export Bookmarks to HTML...");
        AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(hMenu, MF_STRING | MF_CHECKED, kCmdToggleBmBar, L"Show Bookmark Bar\tCtrl+Shift+B");
        AppendChromeThemeSubmenu(hMenu);

        SetForegroundWindow(hwndBar);
        UINT cmd = TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, ptScreen.x, ptScreen.y, 0, hwndBar, nullptr);
        DestroyMenu(hMenu);

        auto repaintAll = []()
        {
            for (auto& grp : g_cl.groups)
                if (grp.hwndBar) InvalidateRect(grp.hwndBar, nullptr, FALSE);
        };

        switch (cmd)
        {
        case kCmdBmOpenCur:
            if (validBm) OpenBookmarkTarget(&g, g_cl.bookmarks[static_cast<size_t>(bmIdx)].target, g_cl.bookmarks[static_cast<size_t>(bmIdx)].arguments, false, false);
            break;
        case kCmdBmOpenNewTab:
            if (validBm) OpenBookmarkTarget(&g, g_cl.bookmarks[static_cast<size_t>(bmIdx)].target, g_cl.bookmarks[static_cast<size_t>(bmIdx)].arguments, true, false);
            break;
        case kCmdBmOpenNewWin:
            if (validBm) OpenBookmarkTarget(&g, g_cl.bookmarks[static_cast<size_t>(bmIdx)].target, g_cl.bookmarks[static_cast<size_t>(bmIdx)].arguments, false, true);
            break;
        case kCmdBmEdit:
            if (validBm)
            {
                auto& bm = g_cl.bookmarks[static_cast<size_t>(bmIdx)];
                EditBmDialogData ed;
                ed.isFolder = bm.isFolder;
                ed.title = Utf8ToWide(bm.title);
                ed.target = Utf8ToWide(bm.target);
                ed.arguments = Utf8ToWide(bm.arguments);
                if (ShowEditBookmarkModal(hwndBar, L"Edit Bookmark", ed))
                {
                    bm.title = WideToUtf8(ed.title);
                    bm.target = WideToUtf8(ed.target);
                    bm.arguments = WideToUtf8(ed.arguments);
                    SaveBookmarksToDisk(g_cl.bookmarks);
                    repaintAll();
                }
            }
            break;
        case kCmdBmMoveLeft:
            if (validBm && bmIdx > 0)
            {
                std::swap(g_cl.bookmarks[static_cast<size_t>(bmIdx)], g_cl.bookmarks[static_cast<size_t>(bmIdx - 1)]);
                SaveBookmarksToDisk(g_cl.bookmarks);
                repaintAll();
            }
            break;
        case kCmdBmMoveRight:
            if (validBm && bmIdx + 1 < static_cast<int>(g_cl.bookmarks.size()))
            {
                std::swap(g_cl.bookmarks[static_cast<size_t>(bmIdx)], g_cl.bookmarks[static_cast<size_t>(bmIdx + 1)]);
                SaveBookmarksToDisk(g_cl.bookmarks);
                repaintAll();
            }
            break;
        case kCmdBmDelete:
            if (validBm)
            {
                g_cl.bookmarks.erase(g_cl.bookmarks.begin() + bmIdx);
                SaveBookmarksToDisk(g_cl.bookmarks);
                repaintAll();
            }
            break;
        case kCmdBmAddCurrent:
            BookmarkActiveTabWithDialog(hwndBar, g);
            break;
        case kCmdBmAddFolder:
        {
            EditBmDialogData ed;
            ed.isFolder = true;
            if (ShowEditBookmarkModal(hwndBar, L"Add Bookmark Folder", ed))
            {
                ep_bookmarks::BookmarkItem folder;
                folder.isFolder = true;
                folder.title = WideToUtf8(ed.title);
                g_cl.bookmarks.push_back(std::move(folder));
                SaveBookmarksToDisk(g_cl.bookmarks);
                repaintAll();
            }
            break;
        }
        case kCmdBmManage:
            ExplorerClover_ManageBookmarks(hwndBar);
            LoadBookmarksFromDisk(g_cl.bookmarks);
            repaintAll();
            break;
        case kCmdBmImportHtml:
            if (ImportHtmlBookmarksInteractive(hwndBar, g_cl.bookmarks))
                repaintAll();
            break;
        case kCmdBmExportHtml:
            ExportHtmlBookmarksInteractive(hwndBar, g_cl.bookmarks);
            break;
        case kCmdToggleBmBar:
            WriteRegDword(HKEY_CURRENT_USER, kRegEpKey, kValBookmarkBar, g_cl.cfg.bookmarkBar ? 0u : 1u);
            ExplorerClover_ReloadSettings();
            break;
        default:
            HandleThemeMenuCommand(hwndBar, cmd);
            break;
        }
    }

    // -------------------------------------------------------------------------
    // Clover Bar Window Procedure
    // -------------------------------------------------------------------------
    void ShowStExBarOptionsMenu(HWND hwndBar, POINT ptScreen)
    {
        HMENU hMenu = CreatePopupMenu();
        bool officialInstalled = (StExBar_IsOfficialInstalled() != FALSE);
        AppendMenuW(hMenu, MF_STRING, kCmdStExDownload,
                    officialInstalled ? L"Reinstall / Update Official StExBar MSI (tools.stefankueng.com)..."
                                      : L"Download, Install & Enable Official StExBar MSI...");
        AppendMenuW(hMenu, MF_STRING, kCmdStExEnableCache, L"Clear Explorer Toolbar Cache & Enable StExBar");
        AppendMenuW(hMenu, MF_STRING, kCmdStExWebsite, L"Open StExBar Website (tools.stefankueng.com/StExBar.html)");
        AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(hMenu, MF_STRING | (g_cl.cfg.stExBar ? MF_CHECKED : 0), kCmdToggleStExBar, L"Show Inline StExBar Command & Filter Bar");
        AppendMenuW(hMenu, MF_STRING | (g_cl.cfg.bookmarkBar ? MF_CHECKED : 0), kCmdToggleBmBar, L"Show Bookmark Bar\tCtrl+Shift+B");
        AppendChromeThemeSubmenu(hMenu);

        SetForegroundWindow(hwndBar);
        UINT cmd = TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, ptScreen.x, ptScreen.y, 0, hwndBar, nullptr);
        DestroyMenu(hMenu);

        switch (cmd)
        {
        case kCmdStExDownload:
            StExBar_DownloadInstallAndEnable(hwndBar);
            break;
        case kCmdStExEnableCache:
            StExBar_EnableInstalledInteractive(hwndBar);
            break;
        case kCmdStExWebsite:
            ShellExecuteW(hwndBar, L"open", L"https://tools.stefankueng.com/StExBar.html", nullptr, nullptr, SW_SHOWNORMAL);
            break;
        case kCmdToggleStExBar:
            WriteRegDword(HKEY_CURRENT_USER, kRegEpKey, kValStExBar, g_cl.cfg.stExBar ? 0u : 1u);
            ExplorerClover_ReloadSettings();
            break;
        case kCmdToggleBmBar:
            WriteRegDword(HKEY_CURRENT_USER, kRegEpKey, kValBookmarkBar, g_cl.cfg.bookmarkBar ? 0u : 1u);
            ExplorerClover_ReloadSettings();
            break;
        default:
            HandleThemeMenuCommand(hwndBar, cmd);
            break;
        }
    }

    void HandleStExBarButtonClick(HWND hwndBar, TabGroup& g, int btnId, const RECT& rcBtn)
    {
        if (g.tabs.empty()) return;
        HWND hExp = g.tabs[static_cast<size_t>(g.activeTab)].hwndExplorer;
        bool elevated = ((GetKeyState(VK_LWIN) & 0x8000) != 0) || ((GetKeyState(VK_SHIFT) & 0x8000) != 0);

        switch (btnId)
        {
        case kStExBtnOptions:
        {
            POINT scr = { rcBtn.left, rcBtn.bottom };
            ClientToScreen(hwndBar, &scr);
            ShowStExBarOptionsMenu(hwndBar, scr);
            break;
        }
        case kStExBtnShowSys:
            StExBar_ToggleSystemFiles(hExp);
            InvalidateRect(hwndBar, nullptr, FALSE);
            break;
        case kStExBtnShowExt:
            StExBar_ToggleExtensions(hExp);
            InvalidateRect(hwndBar, nullptr, FALSE);
            break;
        case kStExBtnConsole:
            StExBar_OpenConsole(hExp, FALSE, elevated ? TRUE : FALSE);
            break;
        case kStExBtnPowerShell:
            StExBar_OpenConsole(hExp, TRUE, elevated ? TRUE : FALSE);
            break;
        case kStExBtnCopyNames:
            StExBar_CopySelectedItems(hExp, FALSE);
            break;
        case kStExBtnCopyPaths:
            StExBar_CopySelectedItems(hExp, TRUE);
            break;
        case kStExBtnNewFolder:
            StExBar_CreateNewFolder(hExp);
            break;
        case kStExBtnRename:
            StExBar_ShowRegexRenameDialog(hwndBar, hExp);
            break;
        case kStExBtnMoveSub:
            StExBar_MoveSelectedToSubfolder(hwndBar, hExp);
            break;
        }
    }

    LRESULT CALLBACK CloverBarWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        TabGroup* g = FindGroupByBar(hwnd);
        UINT dpi = GetWindowDpiSafe(hwnd);
        int tabRowH = GetTabRowHeightPx(dpi);
        int bmRowH  = GetBookmarkRowHeightPx(dpi);
        int stRowY  = tabRowH + bmRowH;

        switch (msg)
        {
        case WM_MOUSEACTIVATE:
            if (g && g->hwndStExEdit && IsWindow(g->hwndStExEdit))
            {
                POINT pt = {};
                GetCursorPos(&pt);
                RECT rcEd = {};
                if (GetWindowRect(g->hwndStExEdit, &rcEd) && PtInRect(&rcEd, pt))
                    return MA_ACTIVATE;
            }
            return MA_NOACTIVATE;

        case WM_CTLCOLOREDIT:
        {
            HDC hdcEd = reinterpret_cast<HDC>(wp);
            const auto& td = g_cl.theme.data;
            COLORREF bg = ep_chrome_theme::ToColorRef(td.frame);
            SetTextColor(hdcEd, ep_chrome_theme::ToColorRef(td.bookmarkText));
            SetBkColor(hdcEd, bg);
            if (!g_cl.hStExEditBrush)
                g_cl.hStExEditBrush = CreateSolidBrush(bg);
            return reinterpret_cast<LRESULT>(g_cl.hStExEditBrush);
        }

        case WM_PAINT:
            if (g) PaintCloverBar(hwnd, *g);
            else
            {
                PAINTSTRUCT ps;
                BeginPaint(hwnd, &ps);
                EndPaint(hwnd, &ps);
            }
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_MOUSEMOVE:
        {
            if (!g) return 0;
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };

            if (g->draggingTab && g->dragTabIdx >= 0 && g->dragTabIdx < static_cast<int>(g->tabs.size()))
            {
                // Reorder horizontally while dragging
                for (int i = 0; i < static_cast<int>(g->tabs.size()); ++i)
                {
                    if (i != g->dragTabIdx && pt.x >= g->tabs[static_cast<size_t>(i)].rcTab.left && pt.x <= g->tabs[static_cast<size_t>(i)].rcTab.right)
                    {
                        std::swap(g->tabs[static_cast<size_t>(g->dragTabIdx)], g->tabs[static_cast<size_t>(i)]);
                        if (g->activeTab == g->dragTabIdx) g->activeTab = i;
                        else if (g->activeTab == i) g->activeTab = g->dragTabIdx;
                        g->dragTabIdx = i;
                        InvalidateRect(hwnd, nullptr, FALSE);
                        break;
                    }
                }
                return 0;
            }

            TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&tme);

            int oldHoverTab = g->hoverTab, oldHoverClose = g->hoverCloseTab, oldHoverBm = g->hoverBm, oldHoverSt = g->hoverStExBtn;
            bool oldNew = g->hoverNewTab, oldOv = g->hoverOverflow, oldAdd = g->hoverAddBm;

            g->hoverTab = -1;
            g->hoverCloseTab = -1;
            g->hoverNewTab = (tabRowH > 0 && PtInRect(&g->rcNewTab, pt) != FALSE);
            g->hoverBm = -1;
            g->hoverOverflow = (bmRowH > 0 && g->hasOverflow && PtInRect(&g->rcOverflow, pt) != FALSE);
            g->hoverAddBm = (bmRowH > 0 && PtInRect(&g->rcAddBm, pt) != FALSE);
            g->hoverStExBtn = -1;

            if (tabRowH > 0 && pt.y < tabRowH)
            {
                for (int i = 0; i < static_cast<int>(g->tabs.size()); ++i)
                {
                    if (PtInRect(&g->tabs[static_cast<size_t>(i)].rcTab, pt))
                    {
                        g->hoverTab = i;
                        if (PtInRect(&g->tabs[static_cast<size_t>(i)].rcClose, pt))
                            g->hoverCloseTab = i;
                        break;
                    }
                }
            }
            else if (bmRowH > 0 && pt.y < stRowY)
            {
                for (const auto& vb : g->visibleBms)
                {
                    if (PtInRect(&vb.rc, pt))
                    {
                        g->hoverBm = static_cast<int>(vb.index);
                        break;
                    }
                }
            }
            else if (pt.y >= stRowY)
            {
                for (const auto& sb : g->visibleStExBtns)
                {
                    if (PtInRect(&sb.rc, pt))
                    {
                        g->hoverStExBtn = sb.id;
                        break;
                    }
                }
            }

            if (oldHoverTab != g->hoverTab || oldHoverClose != g->hoverCloseTab || oldHoverBm != g->hoverBm ||
                oldHoverSt != g->hoverStExBtn || oldNew != g->hoverNewTab || oldOv != g->hoverOverflow || oldAdd != g->hoverAddBm)
            {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            if (g)
            {
                g->hoverTab = -1;
                g->hoverCloseTab = -1;
                g->hoverNewTab = false;
                g->hoverBm = -1;
                g->hoverOverflow = false;
                g->hoverAddBm = false;
                g->hoverStExBtn = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONDOWN:
        {
            if (!g) return 0;
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            if (tabRowH > 0 && pt.y < tabRowH)
            {
                if (PtInRect(&g->rcNewTab, pt))
                {
                    OpenTargetInNewExplorer(L"shell:MyComputerFolder", L"", g->id);
                    return 0;
                }
                for (int i = 0; i < static_cast<int>(g->tabs.size()); ++i)
                {
                    if (PtInRect(&g->tabs[static_cast<size_t>(i)].rcClose, pt))
                    {
                        CloseTabInGroup(*g, i);
                        return 0;
                    }
                    if (PtInRect(&g->tabs[static_cast<size_t>(i)].rcTab, pt))
                    {
                        SwitchGroupActiveTab(*g, i);
                        g->draggingTab = true;
                        g->dragTabIdx = i;
                        GetCursorPos(&g->dragStartScreen);
                        SetCapture(hwnd);
                        return 0;
                    }
                }
            }
            else if (bmRowH > 0 && pt.y < stRowY)
            {
                if (PtInRect(&g->rcAddBm, pt))
                {
                    BookmarkActiveTabWithDialog(hwnd, *g);
                    return 0;
                }
                if (g->hasOverflow && PtInRect(&g->rcOverflow, pt))
                {
                    POINT scr = { g->rcOverflow.left, g->rcOverflow.bottom };
                    ClientToScreen(hwnd, &scr);
                    ShowBookmarkFolderPopup(hwnd, *g, g_cl.bookmarks, g->overflowStartIndex, scr);
                    return 0;
                }
                for (const auto& vb : g->visibleBms)
                {
                    if (PtInRect(&vb.rc, pt) && vb.index < g_cl.bookmarks.size())
                    {
                        const auto& bm = g_cl.bookmarks[vb.index];
                        if (bm.isFolder)
                        {
                            POINT scr = { vb.rc.left, vb.rc.bottom };
                            ClientToScreen(hwnd, &scr);
                            ShowBookmarkFolderPopup(hwnd, *g, bm.children, 0, scr);
                        }
                        else
                        {
                            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                            OpenBookmarkTarget(g, bm.target, bm.arguments, ctrl, false);
                        }
                        return 0;
                    }
                }
            }
            else if (pt.y >= stRowY)
            {
                for (const auto& sb : g->visibleStExBtns)
                {
                    if (PtInRect(&sb.rc, pt))
                    {
                        HandleStExBarButtonClick(hwnd, *g, sb.id, sb.rc);
                        return 0;
                    }
                }
            }
            return 0;
        }

        case WM_LBUTTONUP:
            if (g && g->draggingTab)
            {
                ReleaseCapture();
                POINT cur = {};
                GetCursorPos(&cur);
                int dy = std::abs(cur.y - g->dragStartScreen.y);
                int idx = g->dragTabIdx;
                g->draggingTab = false;
                g->dragTabIdx = -1;
                if (dy > ScaleDip(44, dpi) && g->tabs.size() > 1)
                {
                    DetachTabFromGroup(*g, idx, cur);
                }
            }
            return 0;

        case WM_LBUTTONDBLCLK:
        {
            if (!g) return 0;
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            if (tabRowH > 0 && pt.y < tabRowH)
            {
                for (int i = 0; i < static_cast<int>(g->tabs.size()); ++i)
                {
                    if (PtInRect(&g->tabs[static_cast<size_t>(i)].rcTab, pt))
                    {
                        if (g_cl.cfg.doubleClickClose && !g->tabs[static_cast<size_t>(i)].pinned)
                            CloseTabInGroup(*g, i);
                        return 0;
                    }
                }
                // Double-click empty tab strip space opens a new tab
                OpenTargetInNewExplorer(L"shell:MyComputerFolder", L"", g->id);
            }
            return 0;
        }

        case WM_MBUTTONDOWN:
        {
            if (!g) return 0;
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            if (tabRowH > 0 && pt.y < tabRowH)
            {
                if (g_cl.cfg.middleClickClose)
                {
                    for (int i = 0; i < static_cast<int>(g->tabs.size()); ++i)
                    {
                        if (PtInRect(&g->tabs[static_cast<size_t>(i)].rcTab, pt) && !g->tabs[static_cast<size_t>(i)].pinned)
                        {
                            CloseTabInGroup(*g, i);
                            return 0;
                        }
                    }
                }
            }
            else if (bmRowH > 0 && pt.y < stRowY)
            {
                for (const auto& vb : g->visibleBms)
                {
                    if (PtInRect(&vb.rc, pt) && vb.index < g_cl.bookmarks.size() && !g_cl.bookmarks[vb.index].isFolder)
                    {
                        OpenBookmarkTarget(g, g_cl.bookmarks[vb.index].target, g_cl.bookmarks[vb.index].arguments, true, false);
                        return 0;
                    }
                }
            }
            return 0;
        }

        case WM_RBUTTONUP:
        {
            if (!g) return 0;
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            POINT scr = pt;
            ClientToScreen(hwnd, &scr);

            if (tabRowH > 0 && pt.y < tabRowH)
            {
                int hit = -1;
                for (int i = 0; i < static_cast<int>(g->tabs.size()); ++i)
                    if (PtInRect(&g->tabs[static_cast<size_t>(i)].rcTab, pt)) { hit = i; break; }
                ShowTabContextMenu(hwnd, *g, hit, scr);
            }
            else if (bmRowH > 0 && pt.y < stRowY)
            {
                int hitBm = -1;
                for (const auto& vb : g->visibleBms)
                    if (PtInRect(&vb.rc, pt)) { hitBm = static_cast<int>(vb.index); break; }
                ShowBookmarkContextMenu(hwnd, *g, hitBm, scr);
            }
            else
            {
                ShowStExBarOptionsMenu(hwnd, scr);
            }
            return 0;
        }

        case WM_MOUSEWHEEL:
        {
            if (!g || !g_cl.cfg.wheelSwitch || g->tabs.size() <= 1) return 0;
            short delta = GET_WHEEL_DELTA_WPARAM(wp);
            int next = (delta > 0)
                ? (g->activeTab - 1 + static_cast<int>(g->tabs.size())) % static_cast<int>(g->tabs.size())
                : (g->activeTab + 1) % static_cast<int>(g->tabs.size());
            SwitchGroupActiveTab(*g, next);
            return 0;
        }

        case WM_DROPFILES:
        {
            HDROP hDrop = reinterpret_cast<HDROP>(wp);
            UINT count = DragQueryFileW(hDrop, 0xFFFFFFFFu, nullptr, 0);
            bool added = false;
            for (UINT i = 0; i < count; ++i)
            {
                wchar_t filePath[MAX_PATH * 2] = {};
                if (DragQueryFileW(hDrop, i, filePath, ARRAYSIZE(filePath)) > 0 && filePath[0])
                {
                    const wchar_t* name = PathFindFileNameW(filePath);
                    ep_bookmarks::BookmarkItem bm;
                    bm.title = WideToUtf8((name && name[0]) ? name : filePath);
                    bm.target = WideToUtf8(filePath);
                    g_cl.bookmarks.push_back(std::move(bm));
                    added = true;
                }
            }
            DragFinish(hDrop);
            if (added)
            {
                SaveBookmarksToDisk(g_cl.bookmarks);
                for (auto& grp : g_cl.groups)
                    if (grp.hwndBar) InvalidateRect(grp.hwndBar, nullptr, FALSE);
            }
            return 0;
        }
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    // -------------------------------------------------------------------------
    // Hotkey Dispatch & Hidden Coordinator Message Window
    // -------------------------------------------------------------------------
    void ExecuteCloverHotkeyAction(WPARAM action)
    {
        HWND hFg = GetForegroundWindow();
        TabGroup* g = FindGroupContainingExplorer(hFg);
        if (!g && !g_cl.groups.empty()) g = FindGroupById(g_cl.lastActiveGroupId);
        if (!g && !g_cl.groups.empty()) g = &g_cl.groups.front();

        if (action == kActToggleBookmarks)
        {
            WriteRegDword(HKEY_CURRENT_USER, kRegEpKey, kValBookmarkBar, g_cl.cfg.bookmarkBar ? 0u : 1u);
            ExplorerClover_ReloadSettings();
            return;
        }

        if (!g) return;

        switch (action)
        {
        case kActNewTab:
            if (g_cl.cfg.tabsMode != EP_CLOVER_TABS_DISABLED)
                OpenTargetInNewExplorer(L"shell:MyComputerFolder", L"", g->id);
            break;
        case kActCloseTab:
            if (g_cl.cfg.tabsMode != EP_CLOVER_TABS_DISABLED && !g->tabs.empty())
                CloseTabInGroup(*g, g->activeTab);
            break;
        case kActReopenTab:
            if (!g_cl.closedTabs.empty())
            {
                std::wstring p = g_cl.closedTabs.front();
                g_cl.closedTabs.pop_front();
                OpenTargetInNewExplorer(p, L"", g_cl.cfg.tabsMode != EP_CLOVER_TABS_DISABLED ? g->id : 0);
            }
            break;
        case kActNextTab:
            if (g->tabs.size() > 1)
                SwitchGroupActiveTab(*g, (g->activeTab + 1) % static_cast<int>(g->tabs.size()));
            break;
        case kActPrevTab:
            if (g->tabs.size() > 1)
                SwitchGroupActiveTab(*g, (g->activeTab - 1 + static_cast<int>(g->tabs.size())) % static_cast<int>(g->tabs.size()));
            break;
        case kActDuplicateTab:
            if (!g->tabs.empty())
                OpenTargetInNewExplorer(g->tabs[static_cast<size_t>(g->activeTab)].path, L"",
                                        g_cl.cfg.tabsMode != EP_CLOVER_TABS_DISABLED ? g->id : 0);
            break;
        case kActBookmarkCurrent:
            if (g->hwndBar) BookmarkActiveTabWithDialog(g->hwndBar, *g);
            break;
        case kActBookmarkAll:
            BookmarkAllTabsInGroup(*g);
            break;
        case kActStExConsole:
            if (!g->tabs.empty())
            {
                bool elevated = (GetAsyncKeyState(VK_LWIN) & 0x8000) != 0;
                StExBar_OpenConsole(g->tabs[static_cast<size_t>(g->activeTab)].hwndExplorer, FALSE, elevated ? TRUE : FALSE);
            }
            break;
        case kActStExCopyPaths:
            if (!g->tabs.empty())
                StExBar_CopySelectedItems(g->tabs[static_cast<size_t>(g->activeTab)].hwndExplorer, TRUE);
            break;
        case kActStExNewFolder:
            if (!g->tabs.empty())
                StExBar_CreateNewFolder(g->tabs[static_cast<size_t>(g->activeTab)].hwndExplorer);
            break;
        default:
            if (action >= kActTabIndexBase + 1 && action <= kActTabIndexBase + 9 && !g->tabs.empty())
            {
                int idx = static_cast<int>(action - kActTabIndexBase - 1);
                if (action == kActTabIndexBase + 9 || idx >= static_cast<int>(g->tabs.size()))
                    idx = static_cast<int>(g->tabs.size()) - 1;
                SwitchGroupActiveTab(*g, idx);
            }
            break;
        }
    }

    void ReloadSettingsOnUiThread()
    {
        g_cl.cfg.tabsMode         = ReadRegDword(HKEY_CURRENT_USER, kRegEpKey, kValTabsMode, EP_CLOVER_TABS_DISABLED);
        g_cl.cfg.bookmarkBar      = ReadRegDword(HKEY_CURRENT_USER, kRegEpKey, kValBookmarkBar, 0);
        g_cl.cfg.stExBar          = ReadRegDword(HKEY_CURRENT_USER, kRegEpKey, kValStExBar, 0);
        g_cl.cfg.chromeTheme      = ReadRegDword(HKEY_CURRENT_USER, kRegEpKey, kValChromeTheme, ep_chrome_theme::PresetSystemChrome);
        g_cl.cfg.themePath        = ReadRegString(HKEY_CURRENT_USER, kRegEpKey, kValChromeThemePath);
        g_cl.cfg.chromeThemeDwm   = ReadRegDword(HKEY_CURRENT_USER, kRegEpKey, kValChromeThemeDwm, 1);
        g_cl.cfg.wheelSwitch      = ReadRegDword(HKEY_CURRENT_USER, kRegEpKey, kValWheelSwitch, 1);
        g_cl.cfg.middleClickClose = ReadRegDword(HKEY_CURRENT_USER, kRegEpKey, kValMiddleClickClose, 1);
        g_cl.cfg.doubleClickClose = ReadRegDword(HKEY_CURRENT_USER, kRegEpKey, kValDoubleClickClose, 1);
        g_cl.cfg.doubleClickUp    = ReadRegDword(HKEY_CURRENT_USER, kRegEpKey, kValDoubleClickUp, 1);

        ep_chrome_theme::LoadActiveTheme(g_cl.cfg.chromeTheme, g_cl.cfg.themePath, QuerySystemDarkApps(), g_cl.theme);
        if (g_cl.hStExEditBrush) { DeleteObject(g_cl.hStExEditBrush); g_cl.hStExEditBrush = nullptr; }
        LoadBookmarksFromDisk(g_cl.bookmarks);

        bool any = (g_cl.cfg.tabsMode != EP_CLOVER_TABS_DISABLED) || (g_cl.cfg.bookmarkBar != 0) || (g_cl.cfg.stExBar != 0);
        g_cl.activeAny.store(any);
        g_cl.tabsEnabled.store(g_cl.cfg.tabsMode != EP_CLOVER_TABS_DISABLED);
        g_cl.stExEnabled.store(g_cl.cfg.stExBar != 0);
        g_cl.doubleClickUpEnabled.store(any && g_cl.cfg.doubleClickUp != 0);

        ReconcileExplorerWindows();
        for (auto& g : g_cl.groups)
            if (g.hwndBar) InvalidateRect(g.hwndBar, nullptr, FALSE);
    }

    bool IsExplorerSelectionEmpty(HWND hwndExplorer);

    LRESULT CALLBACK CoordinatorWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        switch (msg)
        {
        case WM_CREATE:
            SetTimer(hwnd, kTimerSyncId, 250, nullptr);
            return 0;
        case WM_TIMER:
            if (wp == kTimerSyncId) ReconcileExplorerWindows();
            return 0;
        case kMsgReloadSettings:
        case WM_SETTINGCHANGE:
            ReloadSettingsOnUiThread();
            return 0;
        case kMsgActionHotkey:
            ExecuteCloverHotkeyAction(wp);
            return 0;
        case kMsgExplorerEvent:
            ReconcileExplorerWindows();
            return 0;
        case kMsgCheckDoubleClickUp:
        {
            HWND hExp = reinterpret_cast<HWND>(wp);
            if (hExp && IsWindow(hExp) && hExp == GetForegroundWindow() && IsExplorerSelectionEmpty(hExp))
            {
                INPUT inputs[4] = {};
                inputs[0].type = INPUT_KEYBOARD; inputs[0].ki.wVk = VK_MENU;
                inputs[1].type = INPUT_KEYBOARD; inputs[1].ki.wVk = VK_UP;
                inputs[2].type = INPUT_KEYBOARD; inputs[2].ki.wVk = VK_UP;   inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
                inputs[3].type = INPUT_KEYBOARD; inputs[3].ki.wVk = VK_MENU; inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;
                SendInput(4, inputs, sizeof(INPUT));
            }
            return 0;
        }
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    // -------------------------------------------------------------------------
    // Lightweight Explorer Keyboard & Double-Click-Up Hooks
    // -------------------------------------------------------------------------
    bool IsTypingInEditControl(HWND hwndRoot)
    {
        GUITHREADINFO gti = { sizeof(gti) };
        DWORD tid = GetWindowThreadProcessId(hwndRoot, nullptr);
        if (GetGUIThreadInfo(tid, &gti) && gti.hwndFocus)
        {
            wchar_t cls[64] = {};
            if (GetClassNameW(gti.hwndFocus, cls, ARRAYSIZE(cls)) > 0)
            {
                if (_wcsicmp(cls, L"Edit") == 0 || _wcsicmp(cls, L"RichEditD2DPT") == 0 ||
                    _wcsicmp(cls, L"SearchEditBoxWrapperClass") == 0)
                    return true;
            }
        }
        return false;
    }

    LRESULT CALLBACK CloverKeyboardHookProc(int nCode, WPARAM wp, LPARAM lp)
    {
        if (nCode == HC_ACTION && (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) && g_cl.activeAny.load())
        {
            auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
            if (kb && (kb->flags & LLKHF_INJECTED) == 0)
            {
                bool ctrl  = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                bool shift = (GetAsyncKeyState(VK_SHIFT)   & 0x8000) != 0;
                bool alt   = (GetAsyncKeyState(VK_MENU)    & 0x8000) != 0;

                if (ctrl && !alt)
                {
                    HWND hFg = GetForegroundWindow();
                    if (IsExplorerWindow(hFg) && !IsTypingInEditControl(hFg))
                    {
                        WPARAM act = 0;
                        bool tabsOn = g_cl.tabsEnabled.load();
                        bool stExOn = g_cl.stExEnabled.load();
                        if (kb->vkCode == 'T' && !shift && tabsOn)         act = kActNewTab;
                        else if (kb->vkCode == 'W' && !shift && tabsOn)    act = kActCloseTab;
                        else if (kb->vkCode == 'T' && shift && tabsOn)     act = kActReopenTab;
                        else if (kb->vkCode == VK_TAB && !shift && tabsOn) act = kActNextTab;
                        else if (kb->vkCode == VK_TAB && shift && tabsOn)  act = kActPrevTab;
                        else if (kb->vkCode == 'K' && !shift && tabsOn)    act = kActDuplicateTab;
                        else if (kb->vkCode == 'D' && !shift)              act = kActBookmarkCurrent;
                        else if (kb->vkCode == 'D' && shift)               act = kActBookmarkAll;
                        else if (kb->vkCode == 'B' && shift)               act = kActToggleBookmarks;
                        else if (kb->vkCode == 'M' && !shift && stExOn)    act = kActStExConsole;
                        else if (kb->vkCode == 'C' && shift && stExOn)     act = kActStExCopyPaths;
                        else if (tabsOn && !shift && kb->vkCode >= '1' && kb->vkCode <= '9')
                            act = kActTabIndexBase + (kb->vkCode - '0');

                        if (act != 0 && g_cl.hwndMsg)
                        {
                            PostMessageW(g_cl.hwndMsg, kMsgActionHotkey, act, 0);
                            return 1;
                        }
                    }
                }
            }
        }
        return CallNextHookEx(g_cl.hKeyHook, nCode, wp, lp);
    }

    void NotifyLiveCloverCoordinator()
    {
        if (g_cl.hwndMsg && IsWindow(g_cl.hwndMsg))
        {
            PostMessageW(g_cl.hwndMsg, kMsgReloadSettings, 0, 0);
            return;
        }
        // Cross-process notification (e.g., when invoked via rundll32 from ep_gui)
        HWND hTarget = FindWindowExW(HWND_MESSAGE, nullptr, L"EP_CloverCoordinatorWnd", nullptr);
        if (hTarget)
            PostMessageW(hTarget, kMsgReloadSettings, 0, 0);
    }

    bool IsExplorerSelectionEmpty(HWND hwndExplorer)
    {
        IShellWindows* psw = nullptr;
        if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER | CLSCTX_INPROC_SERVER,
                                    IID_IShellWindows, reinterpret_cast<void**>(&psw))) || !psw)
            return false;

        bool empty = false;
        long count = 0;
        psw->get_Count(&count);
        for (long i = 0; i < count; ++i)
        {
            VARIANT vi;
            VariantInit(&vi);
            vi.vt = VT_I4;
            vi.lVal = i;
            IDispatch* pDisp = nullptr;
            if (SUCCEEDED(psw->Item(vi, &pDisp)) && pDisp)
            {
                IWebBrowser2* pwb = nullptr;
                if (SUCCEEDED(pDisp->QueryInterface(IID_IWebBrowser2, reinterpret_cast<void**>(&pwb))) && pwb)
                {
                    SHANDLE_PTR h = 0;
                    if (SUCCEEDED(pwb->get_HWND(&h)) && reinterpret_cast<HWND>(h) == hwndExplorer)
                    {
                        IServiceProvider* psp = nullptr;
                        if (SUCCEEDED(pwb->QueryInterface(IID_IServiceProvider, reinterpret_cast<void**>(&psp))) && psp)
                        {
                            IShellBrowser* psb = nullptr;
                            if (SUCCEEDED(psp->QueryService(SID_STopLevelBrowser, IID_IShellBrowser, reinterpret_cast<void**>(&psb))) && psb)
                            {
                                IShellView* psv = nullptr;
                                if (SUCCEEDED(psb->QueryActiveShellView(&psv)) && psv)
                                {
                                    IFolderView* pfv = nullptr;
                                    if (SUCCEEDED(psv->QueryInterface(IID_IFolderView, reinterpret_cast<void**>(&pfv))) && pfv)
                                    {
                                        int selCount = -1;
                                        if (SUCCEEDED(pfv->ItemCount(SVGIO_SELECTION, &selCount)))
                                            empty = (selCount == 0);
                                        pfv->Release();
                                    }
                                    psv->Release();
                                }
                                psb->Release();
                            }
                            psp->Release();
                        }
                        pwb->Release();
                        pDisp->Release();
                        break;
                    }
                    pwb->Release();
                }
                pDisp->Release();
            }
        }
        psw->Release();
        return empty;
    }

    LRESULT CALLBACK CloverMouseHookProc(int nCode, WPARAM wp, LPARAM lp)
    {
        if (nCode == HC_ACTION && wp == WM_LBUTTONDOWN && g_cl.doubleClickUpEnabled.load())
        {
            static DWORD s_lastTick = 0;
            static POINT s_lastPt = {};
            auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
            if (ms && (ms->flags & LLMHF_INJECTED) == 0)
            {
                DWORD now = ms->time;
                DWORD dblTime = GetDoubleClickTime();
                int dx = std::abs(ms->pt.x - s_lastPt.x);
                int dy = std::abs(ms->pt.y - s_lastPt.y);
                bool isDbl = (s_lastTick != 0 && (now - s_lastTick) <= dblTime &&
                              dx <= GetSystemMetrics(SM_CXDOUBLECLK) &&
                              dy <= GetSystemMetrics(SM_CYDOUBLECLK));
                s_lastTick = isDbl ? 0 : now;
                s_lastPt = ms->pt;

                if (isDbl)
                {
                    HWND hUnder = WindowFromPoint(ms->pt);
                    HWND hRoot = hUnder ? GetAncestor(hUnder, GA_ROOT) : nullptr;
                    if (hRoot && IsExplorerWindow(hRoot) && hRoot == GetForegroundWindow())
                    {
                        wchar_t cls[64] = {};
                        if (GetClassNameW(hUnder, cls, ARRAYSIZE(cls)) > 0 &&
                            (_wcsicmp(cls, L"DirectUIHWND") == 0 || _wcsicmp(cls, L"SysListView32") == 0))
                        {
                            if (g_cl.hwndMsg)
                                PostMessageW(g_cl.hwndMsg, kMsgCheckDoubleClickUp, reinterpret_cast<WPARAM>(hRoot), 0);
                        }
                    }
                }
            }
        }
        return CallNextHookEx(g_cl.hMouseHook, nCode, wp, lp);
    }

    void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG, DWORD, DWORD)
    {
        if (idObject != OBJID_WINDOW || !hwnd) return;
        if (!g_cl.activeAny.load()) return;

        if (event == EVENT_SYSTEM_FOREGROUND || IsExplorerWindow(hwnd))
        {
            if (g_cl.hwndMsg)
                PostMessageW(g_cl.hwndMsg, kMsgExplorerEvent, 0, 0);
        }
    }

    DWORD WINAPI ExplorerCloverThreadProc(LPVOID)
    {
        Sleep(2200);
        HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        g_cl.uiThreadId = GetCurrentThreadId();

        WNDCLASSEXW wc = { sizeof(wc) };
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        wc.lpfnWndProc = CloverBarWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kCloverBarClass;
        RegisterClassExW(&wc);

        WNDCLASSEXW wcMsg = { sizeof(wcMsg) };
        wcMsg.lpfnWndProc = CoordinatorWndProc;
        wcMsg.hInstance = GetModuleHandleW(nullptr);
        wcMsg.lpszClassName = L"EP_CloverCoordinatorWnd";
        RegisterClassExW(&wcMsg);

        g_cl.hwndMsg = CreateWindowExW(0, L"EP_CloverCoordinatorWnd", L"", 0, 0, 0, 0, 0,
                                       HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);

        ReloadSettingsOnUiThread();

        g_cl.hWinEvent = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_OBJECT_NAMECHANGE,
                                         nullptr, WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT);
        g_cl.hKeyHook   = SetWindowsHookExW(WH_KEYBOARD_LL, CloverKeyboardHookProc, GetModuleHandleW(nullptr), 0);
        g_cl.hMouseHook = SetWindowsHookExW(WH_MOUSE_LL,    CloverMouseHookProc,    GetModuleHandleW(nullptr), 0);

        if (g_cl.hwndMsg)
        {
            MSG msg = {};
            while (GetMessageW(&msg, nullptr, 0, 0) > 0)
            {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }

        if (g_cl.hMouseHook) { UnhookWindowsHookEx(g_cl.hMouseHook); g_cl.hMouseHook = nullptr; }
        if (g_cl.hKeyHook)   { UnhookWindowsHookEx(g_cl.hKeyHook);   g_cl.hKeyHook = nullptr; }
        if (g_cl.hWinEvent)  { UnhookWinEvent(g_cl.hWinEvent);       g_cl.hWinEvent = nullptr; }
        if (SUCCEEDED(hrCo)) CoUninitialize();
        return 0;
    }
} // namespace

// -----------------------------------------------------------------------------
// Public C Exports
// -----------------------------------------------------------------------------
extern "C" void ExplorerClover_Start(void)
{
    if (InterlockedCompareExchange(&g_cloverStarted, 1, 0) != 0)
        return;

    HANDLE hThread = CreateThread(nullptr, 0, ExplorerCloverThreadProc, nullptr, 0, nullptr);
    if (hThread) CloseHandle(hThread);
}

extern "C" void ExplorerClover_ReloadSettings(void)
{
    NotifyLiveCloverCoordinator();
}

extern "C" void ExplorerClover_BrowseChromeTheme(HWND hwndOwner)
{
    std::wstring chosen;
    if (!ep_chrome_theme::BrowseChromeThemeFile(hwndOwner, chosen) || chosen.empty())
        return;

    // Validate the theme before activating
    ep_chrome_theme::LoadedTheme probe;
    ep_chrome_theme::LoadActiveTheme(ep_chrome_theme::PresetCustomCrx, chosen, QuerySystemDarkApps(), probe);
    if (!probe.data.isCustom)
    {
        MessageBoxW(hwndOwner,
                    L"The selected file is not a valid Chrome Theme (.crx, .zip, or manifest.json with a \"theme\" block).",
                    L"Explorer Patcher Extended — Chrome Theme",
                    MB_OK | MB_ICONWARNING);
        return;
    }

    WriteRegString(HKEY_CURRENT_USER, kRegEpKey, kValChromeThemePath, chosen);
    WriteRegDword(HKEY_CURRENT_USER, kRegEpKey, kValChromeTheme, ep_chrome_theme::PresetCustomCrx);
    ExplorerClover_ReloadSettings();

    std::wstring msg = L"Applied Chrome Theme: " + Utf8ToWide(probe.data.name) + L"\n\nSource: " + chosen;
    MessageBoxW(hwndOwner, msg.c_str(), L"Explorer Patcher Extended — Chrome Theme", MB_OK | MB_ICONINFORMATION);
}

extern "C" void ExplorerClover_ManageBookmarks(HWND hwndOwner)
{
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    static bool s_reg = false;
    if (!s_reg)
    {
        WNDCLASSEXW wc = { sizeof(wc) };
        wc.lpfnWndProc = MgrWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = kMgrDlgClass;
        RegisterClassExW(&wc);
        s_reg = true;
    }

    MgrDialogData data;
    LoadBookmarksFromDisk(data.items);

    UINT dpi = GetWindowDpiSafe(hwndOwner);
    int w = ScaleDip(578, dpi);
    int h = ScaleDip(372, dpi);
    int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    if (hwndOwner && IsWindow(hwndOwner)) EnableWindow(hwndOwner, FALSE);
    HWND hwnd = CreateWindowExW(
        WS_EX_DLGMODALFRAME,
        kMgrDlgClass,
        L"Explorer Patcher Extended — Bookmark Manager",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        x, y, w, h, hwndOwner, nullptr, GetModuleHandleW(nullptr), &data);

    if (hwnd)
    {
        MSG msg = {};
        while (IsWindow(hwnd) && GetMessageW(&msg, nullptr, 0, 0) > 0)
        {
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE)
            {
                DestroyWindow(hwnd);
                break;
            }
            if (!IsDialogMessageW(hwnd, &msg))
            {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
    }
    if (hwndOwner && IsWindow(hwndOwner))
    {
        EnableWindow(hwndOwner, TRUE);
        SetForegroundWindow(hwndOwner);
    }

    if (data.modified)
    {
        SaveBookmarksToDisk(data.items);
        ExplorerClover_ReloadSettings();
    }

    if (SUCCEEDED(hrCo)) CoUninitialize();
}

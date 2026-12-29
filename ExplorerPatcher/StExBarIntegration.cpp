#include "StExBarIntegration.h"
#include "StExBarCore.h"
#include "ExplorerClover.h"
#include "ExplorerBookmarksCore.h"

#include <CommCtrl.h>
#include <ExDisp.h>
#include <ShellAPI.h>
#include <ShlGuid.h>
#include <ShlObj.h>
#include <Shlwapi.h>
#include <WinInet.h>

#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

#pragma comment(lib, "wininet.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")

namespace
{
    constexpr wchar_t kRegEpKey[]            = L"Software\\ExplorerPatcher";
    constexpr wchar_t kValStExBar[]          = L"ExplorerStExBar";
    constexpr wchar_t kRegExplorerAdv[]      = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";
    constexpr wchar_t kClsidStExBar64[]      = L"{6C7A85A7-27C6-49ce-98B2-A8479B0DD63D}";
    constexpr wchar_t kClsidStExBar32[]      = L"{367D8B32-F9FD-474b-8E65-9E521F35DE99}";

    constexpr wchar_t kDlWndClass[]          = L"EP_StExBarInstallerWnd";
    constexpr wchar_t kPromptWndClass[]      = L"EP_StExBarPromptWnd";
    constexpr wchar_t kRenameWndClass[]      = L"EP_StExBarRenameWnd";

    constexpr UINT kMsgDlStatus              = WM_APP + 0x71;
    constexpr UINT kMsgDlProgress            = WM_APP + 0x72;
    constexpr UINT kMsgDlFinished            = WM_APP + 0x73;

    int ScaleDip(int dip, UINT dpi)
    {
        return MulDiv(dip, static_cast<int>(dpi), 96);
    }

    UINT GetDpiSafe(HWND hwnd)
    {
        if (hwnd)
        {
            using FnGetDpi = UINT(WINAPI*)(HWND);
            static auto pFn = reinterpret_cast<FnGetDpi>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
            if (pFn)
            {
                UINT d = pFn(hwnd);
                if (d >= 96) return d;
            }
        }
        return 96;
    }

    HFONT CreateUiFont(UINT dpi)
    {
        int hPx = -MulDiv(9, static_cast<int>(dpi), 72);
        return CreateFontW(hPx, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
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

    DWORD ReadRegDword(HKEY root, const wchar_t* subKey, const wchar_t* valName, DWORD defVal)
    {
        DWORD v = defVal;
        DWORD cb = sizeof(v);
        if (RegGetValueW(root, subKey, valName, RRF_RT_REG_DWORD, nullptr, &v, &cb) == ERROR_SUCCESS)
            return v;
        return defVal;
    }

    void WriteRegDword(HKEY root, const wchar_t* subKey, const wchar_t* valName, DWORD v)
    {
        HKEY hk = nullptr;
        if (RegCreateKeyExW(root, subKey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &hk, nullptr) == ERROR_SUCCESS)
        {
            RegSetValueExW(hk, valName, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof(v));
            RegCloseKey(hk);
        }
    }

    void WriteRegString(HKEY root, const wchar_t* subKey, const wchar_t* valName, const wchar_t* s)
    {
        HKEY hk = nullptr;
        if (RegCreateKeyExW(root, subKey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &hk, nullptr) == ERROR_SUCCESS)
        {
            DWORD cb = static_cast<DWORD>((wcslen(s) + 1) * sizeof(wchar_t));
            RegSetValueExW(hk, valName, 0, REG_SZ, reinterpret_cast<const BYTE*>(s), cb);
            RegCloseKey(hk);
        }
    }

    void CopyToClipboard(HWND hwndOwner, const std::wstring& text)
    {
        if (text.empty() || !OpenClipboard(hwndOwner)) return;
        EmptyClipboard();
        size_t cb = (text.size() + 1) * sizeof(wchar_t);
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, cb);
        if (hMem)
        {
            void* p = GlobalLock(hMem);
            if (p)
            {
                memcpy(p, text.c_str(), cb);
                GlobalUnlock(hMem);
                SetClipboardData(CF_UNICODETEXT, hMem);
            }
            else
            {
                GlobalFree(hMem);
            }
        }
        CloseClipboard();
    }

    // -------------------------------------------------------------------------
    // Shell COM Helpers for Active File Explorer Window
    // -------------------------------------------------------------------------
    struct ExplorerViewContext
    {
        std::wstring currentDir;
        std::vector<std::wstring> selectedFullPaths;
        std::vector<std::wstring> selectedNames;
        std::vector<std::wstring> allNames;
    };

    bool QueryExplorerContext(HWND hwndExplorer, ExplorerViewContext& out, bool collectAllItems = false)
    {
        out = ExplorerViewContext{};
        if (!hwndExplorer || !IsWindow(hwndExplorer)) return false;

        IShellWindows* psw = nullptr;
        if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER | CLSCTX_INPROC_SERVER,
                                    IID_IShellWindows, reinterpret_cast<void**>(&psw))) || !psw)
            return false;

        bool found = false;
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
                        found = true;
                        BSTR bUrl = nullptr;
                        if (SUCCEEDED(pwb->get_LocationURL(&bUrl)) && bUrl)
                        {
                            std::string u8 = WideToUtf8(std::wstring(bUrl, SysStringLen(bUrl)));
                            if (!u8.empty())
                                out.currentDir = Utf8ToWide(ep_bookmarks::FileUrlToPath(u8));
                            SysFreeString(bUrl);
                        }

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
                                        IPersistFolder2* ppf2 = nullptr;
                                        if (SUCCEEDED(pfv->GetFolder(IID_IPersistFolder2, reinterpret_cast<void**>(&ppf2))) && ppf2)
                                        {
                                            LPITEMIDLIST pidlFolder = nullptr;
                                            if (SUCCEEDED(ppf2->GetCurFolder(&pidlFolder)) && pidlFolder)
                                            {
                                                wchar_t dirBuf[MAX_PATH * 2] = {};
                                                if (SHGetPathFromIDListW(pidlFolder, dirBuf) && dirBuf[0])
                                                    out.currentDir = dirBuf;
                                                CoTaskMemFree(pidlFolder);
                                            }
                                            ppf2->Release();
                                        }

                                        IShellFolder* psf = nullptr;
                                        if (SUCCEEDED(pfv->GetFolder(IID_IShellFolder, reinterpret_cast<void**>(&psf))) && psf)
                                        {
                                            auto collectScope = [&](UINT scope, std::vector<std::wstring>& namesDst, std::vector<std::wstring>* fullDst)
                                            {
                                                IEnumIDList* penum = nullptr;
                                                if (SUCCEEDED(pfv->Items(scope, IID_IEnumIDList, reinterpret_cast<void**>(&penum))) && penum)
                                                {
                                                    PITEMID_CHILD child = nullptr;
                                                    ULONG fetched = 0;
                                                    while (penum->Next(1, &child, &fetched) == S_OK && fetched == 1 && child)
                                                    {
                                                        STRRET sr = {};
                                                        if (SUCCEEDED(psf->GetDisplayNameOf(child, SHGDN_INFOLDER | SHGDN_FORPARSING, &sr)))
                                                        {
                                                            PWSTR nm = nullptr;
                                                            if (SUCCEEDED(StrRetToStrW(&sr, child, &nm)) && nm)
                                                            {
                                                                namesDst.emplace_back(nm);
                                                                CoTaskMemFree(nm);
                                                            }
                                                        }
                                                        if (fullDst)
                                                        {
                                                            STRRET srFull = {};
                                                            if (SUCCEEDED(psf->GetDisplayNameOf(child, SHGDN_FORPARSING, &srFull)))
                                                            {
                                                                PWSTR fp = nullptr;
                                                                if (SUCCEEDED(StrRetToStrW(&srFull, child, &fp)) && fp)
                                                                {
                                                                    fullDst->emplace_back(fp);
                                                                    CoTaskMemFree(fp);
                                                                }
                                                            }
                                                        }
                                                        CoTaskMemFree(child);
                                                    }
                                                    penum->Release();
                                                }
                                            };

                                            collectScope(SVGIO_SELECTION, out.selectedNames, &out.selectedFullPaths);
                                            if (collectAllItems)
                                                collectScope(SVGIO_ALLVIEW, out.allNames, nullptr);
                                            psf->Release();
                                        }
                                        pfv->Release();
                                    }
                                    psv->Release();
                                }
                                psb->Release();
                            }
                            psp->Release();
                        }
                    }
                    pwb->Release();
                }
                pDisp->Release();
            }
            if (found) break;
        }
        psw->Release();
        return found;
    }

    void RefreshExplorerWindow(HWND hwndExplorer)
    {
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        if (hwndExplorer && IsWindow(hwndExplorer))
        {
            PostMessageW(hwndExplorer, WM_COMMAND, 0xA220, 0); // Refresh view
            SendNotifyMessageW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"ShellState"));
        }
    }

    // Select items matching filter query directly in active Explorer IFolderView
    int SelectMatchingItemsInExplorer(HWND hwndExplorer, const std::wstring& query)
    {
        if (!hwndExplorer || !IsWindow(hwndExplorer)) return 0;
        IShellWindows* psw = nullptr;
        if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER | CLSCTX_INPROC_SERVER,
                                    IID_IShellWindows, reinterpret_cast<void**>(&psw))) || !psw)
            return 0;

        int matched = 0;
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
                                        IShellFolder* psf = nullptr;
                                        if (SUCCEEDED(pfv->GetFolder(IID_IShellFolder, reinterpret_cast<void**>(&psf))) && psf)
                                        {
                                            int total = 0;
                                            if (SUCCEEDED(pfv->ItemCount(SVGIO_ALLVIEW, &total)))
                                            {
                                                bool firstFocus = true;
                                                for (int idx = 0; idx < total; ++idx)
                                                {
                                                    PITEMID_CHILD child = nullptr;
                                                    if (SUCCEEDED(pfv->Item(idx, &child)) && child)
                                                    {
                                                        STRRET sr = {};
                                                        std::wstring name;
                                                        if (SUCCEEDED(psf->GetDisplayNameOf(child, SHGDN_INFOLDER | SHGDN_FORPARSING, &sr)))
                                                        {
                                                            PWSTR nm = nullptr;
                                                            if (SUCCEEDED(StrRetToStrW(&sr, child, &nm)) && nm)
                                                            {
                                                                name = nm;
                                                                CoTaskMemFree(nm);
                                                            }
                                                        }
                                                        bool hit = !query.empty() && ep_stexbar::MatchesFilterQuery(name, query);
                                                        UINT flags = hit ? (SVSI_SELECT | (firstFocus ? (SVSI_FOCUSED | SVSI_ENSUREVISIBLE) : 0)) : SVSI_DESELECT;
                                                        psv->SelectItem(child, flags);
                                                        if (hit)
                                                        {
                                                            ++matched;
                                                            firstFocus = false;
                                                        }
                                                        CoTaskMemFree(child);
                                                    }
                                                }
                                            }
                                            psf->Release();
                                        }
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
        return matched;
    }

    // -------------------------------------------------------------------------
    // Pure Win32 Single-Input Prompt Dialog (New Folder / Move to Subfolder)
    // -------------------------------------------------------------------------
    struct PromptData
    {
        std::wstring label;
        std::wstring value;
        bool accepted = false;
        HWND hEdit = nullptr;
        HFONT hFont = nullptr;
    };

    LRESULT CALLBACK PromptWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* d = reinterpret_cast<PromptData*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (msg)
        {
        case WM_CREATE:
        {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            d = reinterpret_cast<PromptData*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(d));
            UINT dpi = GetDpiSafe(hwnd);
            d->hFont = CreateUiFont(dpi);

            auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD st, DWORD ex, int x, int y, int w, int h, int id) -> HWND
            {
                HWND hw = CreateWindowExW(ex, cls, txt, WS_CHILD | WS_VISIBLE | st,
                                          ScaleDip(x, dpi), ScaleDip(y, dpi), ScaleDip(w, dpi), ScaleDip(h, dpi),
                                          hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
                if (hw && d->hFont) SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(d->hFont), TRUE);
                return hw;
            };

            mk(L"STATIC", d->label.c_str(), 0, 0, 14, 14, 340, 20, 0);
            d->hEdit = mk(L"EDIT", d->value.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 14, 38, 340, 24, 101);
            mk(L"BUTTON", L"OK",     BS_DEFPUSHBUTTON | WS_TABSTOP, 0, 190, 74, 78, 28, IDOK);
            mk(L"BUTTON", L"Cancel", BS_PUSHBUTTON | WS_TABSTOP,    0, 276, 74, 78, 28, IDCANCEL);
            SendMessageW(d->hEdit, EM_SETSEL, 0, -1);
            SetFocus(d->hEdit);
            return 0;
        }
        case WM_COMMAND:
            if (LOWORD(wp) == IDOK && d)
            {
                wchar_t buf[512] = {};
                GetWindowTextW(d->hEdit, buf, ARRAYSIZE(buf));
                d->value = buf;
                if (!d->value.empty())
                {
                    d->accepted = true;
                    DestroyWindow(hwnd);
                }
                return 0;
            }
            if (LOWORD(wp) == IDCANCEL)
            {
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        case WM_DESTROY:
            if (d && d->hFont) { DeleteObject(d->hFont); d->hFont = nullptr; }
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    bool ShowTextPromptModal(HWND hwndOwner, const wchar_t* title, const wchar_t* label, std::wstring& inOutValue)
    {
        static bool s_reg = false;
        if (!s_reg)
        {
            WNDCLASSEXW wc = { sizeof(wc) };
            wc.lpfnWndProc = PromptWndProc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
            wc.lpszClassName = kPromptWndClass;
            RegisterClassExW(&wc);
            s_reg = true;
        }

        PromptData data;
        data.label = label;
        data.value = inOutValue;

        UINT dpi = GetDpiSafe(hwndOwner);
        int w = ScaleDip(384, dpi);
        int h = ScaleDip(152, dpi);
        int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
        int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

        if (hwndOwner && IsWindow(hwndOwner)) EnableWindow(hwndOwner, FALSE);
        HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, kPromptWndClass, title,
                                    WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                                    x, y, w, h, hwndOwner, nullptr, GetModuleHandleW(nullptr), &data);
        if (hwnd)
        {
            MSG msg = {};
            while (IsWindow(hwnd) && GetMessageW(&msg, nullptr, 0, 0) > 0)
            {
                if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) { DestroyWindow(hwnd); break; }
                if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) { SendMessageW(hwnd, WM_COMMAND, IDOK, 0); continue; }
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
        if (data.accepted) inOutValue = data.value;
        return data.accepted;
    }

    // -------------------------------------------------------------------------
    // StExBar-Style Regex Batch Rename Modal Dialog
    // -------------------------------------------------------------------------
    struct RenameDlgData
    {
        std::wstring dir;
        std::vector<std::wstring> filenames;
        std::vector<ep_stexbar::RenamePreviewRow> preview;
        bool performed = false;

        HWND hMatch = nullptr;
        HWND hReplace = nullptr;
        HWND hCaseCheck = nullptr;
        HWND hStatus = nullptr;
        HWND hList = nullptr;
        HFONT hFont = nullptr;
    };

    void UpdateRenamePreview(RenameDlgData* d)
    {
        if (!d || !d->hList) return;
        wchar_t matchBuf[512] = {};
        wchar_t replBuf[512] = {};
        GetWindowTextW(d->hMatch, matchBuf, ARRAYSIZE(matchBuf));
        GetWindowTextW(d->hReplace, replBuf, ARRAYSIZE(replBuf));
        bool icase = (SendMessageW(d->hCaseCheck, BM_GETCHECK, 0, 0) == BST_CHECKED);

        std::wstring err;
        SendMessageW(d->hList, LB_RESETCONTENT, 0, 0);
        if (!ep_stexbar::BuildRegexRenamePreview(d->filenames, matchBuf, replBuf, icase, d->preview, err))
        {
            SetWindowTextW(d->hStatus, (L"Regex error: " + err).c_str());
            return;
        }

        int changedCount = 0;
        for (const auto& row : d->preview)
        {
            if (row.changed) ++changedCount;
            std::wstring line = row.originalName + L"   ->   " + row.newName + (row.valid ? L"" : L"  [INVALID]");
            SendMessageW(d->hList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(line.c_str()));
        }
        std::wstring stat = std::to_wstring(changedCount) + L" of " + std::to_wstring(d->preview.size()) + L" file(s) will be renamed.";
        SetWindowTextW(d->hStatus, stat.c_str());
    }

    LRESULT CALLBACK RenameWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* d = reinterpret_cast<RenameDlgData*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (msg)
        {
        case WM_CREATE:
        {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            d = reinterpret_cast<RenameDlgData*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(d));
            UINT dpi = GetDpiSafe(hwnd);
            d->hFont = CreateUiFont(dpi);

            auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD st, DWORD ex, int x, int y, int w, int h, int id) -> HWND
            {
                HWND hw = CreateWindowExW(ex, cls, txt, WS_CHILD | WS_VISIBLE | st,
                                          ScaleDip(x, dpi), ScaleDip(y, dpi), ScaleDip(w, dpi), ScaleDip(h, dpi),
                                          hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
                if (hw && d->hFont) SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(d->hFont), TRUE);
                return hw;
            };

            mk(L"STATIC", L"Match (Regex):", 0, 0, 14, 15, 96, 20, 0);
            d->hMatch = mk(L"EDIT", L"(.*)", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 114, 12, 468, 24, 301);

            mk(L"STATIC", L"Replace:", 0, 0, 14, 46, 96, 20, 0);
            d->hReplace = mk(L"EDIT", L"$1", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 114, 43, 468, 24, 302);

            d->hCaseCheck = mk(L"BUTTON", L"Case-insensitive regex", BS_AUTOCHECKBOX | WS_TABSTOP, 0, 114, 73, 210, 22, 303);
            SendMessageW(d->hCaseCheck, BM_SETCHECK, BST_CHECKED, 0);

            d->hStatus = mk(L"STATIC", L"", SS_RIGHT, 0, 330, 75, 252, 20, 304);
            d->hList   = mk(L"LISTBOX", L"", WS_VSCROLL | WS_HSCROLL | LBS_NOINTEGRALHEIGHT | WS_TABSTOP, WS_EX_CLIENTEDGE, 14, 102, 568, 212, 305);

            mk(L"BUTTON", L"Rename", BS_DEFPUSHBUTTON | WS_TABSTOP, 0, 412, 324, 82, 28, IDOK);
            mk(L"BUTTON", L"Cancel", BS_PUSHBUTTON | WS_TABSTOP,    0, 500, 324, 82, 28, IDCANCEL);

            UpdateRenamePreview(d);
            SetFocus(d->hMatch);
            return 0;
        }
        case WM_COMMAND:
        {
            if (!d) break;
            int id = LOWORD(wp);
            int code = HIWORD(wp);
            if ((id == 301 || id == 302) && code == EN_CHANGE)
            {
                UpdateRenamePreview(d);
                return 0;
            }
            if (id == 303 && code == BN_CLICKED)
            {
                UpdateRenamePreview(d);
                return 0;
            }
            if (id == IDOK)
            {
                int renamed = 0;
                int failed = 0;
                for (const auto& row : d->preview)
                {
                    if (!row.changed || !row.valid) continue;
                    std::wstring src = d->dir + L"\\" + row.originalName;
                    std::wstring dst = d->dir + L"\\" + row.newName;
                    if (MoveFileExW(src.c_str(), dst.c_str(), 0))
                        ++renamed;
                    else
                        ++failed;
                }
                d->performed = (renamed > 0);
                if (failed > 0)
                {
                    std::wstring m = L"Renamed " + std::to_wstring(renamed) + L" item(s); " + std::to_wstring(failed) + L" item(s) could not be renamed.";
                    MessageBoxW(hwnd, m.c_str(), L"StExBar Regex Rename", MB_OK | MB_ICONWARNING);
                }
                DestroyWindow(hwnd);
                return 0;
            }
            if (id == IDCANCEL)
            {
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }
        case WM_DESTROY:
            if (d && d->hFont) { DeleteObject(d->hFont); d->hFont = nullptr; }
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    // -------------------------------------------------------------------------
    // Native WinINet HTTPS Download & MSI Install Dialog for Official StExBar
    // -------------------------------------------------------------------------
    struct InstallerState
    {
        HWND hwnd = nullptr;
        HWND hStatus = nullptr;
        HWND hProgress = nullptr;
        HFONT hFont = nullptr;
        std::atomic<bool> cancelRequested{ false };
        bool success = false;
        std::wstring finalMessage;
    };

    bool HttpGetString(HINTERNET hInet, const wchar_t* url, std::string& out)
    {
        out.clear();
        HINTERNET hUrl = InternetOpenUrlW(hInet, url,
            L"Accept: application/vnd.github+json\r\n", static_cast<DWORD>(-1),
            INTERNET_FLAG_RELOAD | INTERNET_FLAG_SECURE | INTERNET_FLAG_NO_CACHE_WRITE, 0);
        if (!hUrl) return false;

        char buf[8192];
        DWORD rd = 0;
        while (InternetReadFile(hUrl, buf, sizeof(buf), &rd) && rd > 0)
        {
            out.append(buf, rd);
            if (out.size() > 2u * 1024u * 1024u) break;
        }
        InternetCloseHandle(hUrl);
        return !out.empty();
    }

    bool HttpDownloadFile(HINTERNET hInet, const wchar_t* url, const std::wstring& destPath, InstallerState* st)
    {
        HINTERNET hUrl = InternetOpenUrlW(hInet, url, nullptr, 0,
            INTERNET_FLAG_RELOAD | INTERNET_FLAG_SECURE | INTERNET_FLAG_NO_CACHE_WRITE, 0);
        if (!hUrl) return false;

        DWORD totalBytes = 0;
        DWORD cb = sizeof(totalBytes);
        HttpQueryInfoW(hUrl, HTTP_QUERY_CONTENT_LENGTH | HTTP_QUERY_FLAG_NUMBER, &totalBytes, &cb, nullptr);

        HANDLE hFile = CreateFileW(destPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            InternetCloseHandle(hUrl);
            return false;
        }

        BYTE buf[16384];
        DWORD rd = 0;
        DWORD downloaded = 0;
        bool ok = true;
        while (InternetReadFile(hUrl, buf, sizeof(buf), &rd) && rd > 0)
        {
            if (st && st->cancelRequested.load())
            {
                ok = false;
                break;
            }
            DWORD wr = 0;
            if (!WriteFile(hFile, buf, rd, &wr, nullptr) || wr != rd)
            {
                ok = false;
                break;
            }
            downloaded += rd;
            if (st && st->hwnd && totalBytes > 0)
            {
                int pct = static_cast<int>((static_cast<ULONGLONG>(downloaded) * 100ULL) / totalBytes);
                PostMessageW(st->hwnd, kMsgDlProgress, static_cast<WPARAM>((std::min)(100, pct)), 0);
            }
        }
        CloseHandle(hFile);
        InternetCloseHandle(hUrl);
        if (!ok || downloaded < 16384)
        {
            DeleteFileW(destPath.c_str());
            return false;
        }
        return true;
    }

    void PostDlStatus(InstallerState* st, const std::wstring& text)
    {
        if (!st || !st->hwnd) return;
        auto* copy = new std::wstring(text);
        PostMessageW(st->hwnd, kMsgDlStatus, 0, reinterpret_cast<LPARAM>(copy));
    }

    DWORD WINAPI StExBarInstallerWorker(LPVOID param)
    {
        auto* st = reinterpret_cast<InstallerState*>(param);
        HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

#if defined(_M_X64) || defined(_M_ARM64)
        constexpr bool kIs64Bit = true;
#else
        constexpr bool kIs64Bit = false;
#endif
        ep_stexbar::StExBarReleaseInfo rel = ep_stexbar::DefaultStExBarRelease(kIs64Bit);

        HINTERNET hInet = InternetOpenW(L"ExplorerPatcherExtended/72.5", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
        if (!hInet)
        {
            st->finalMessage = L"Failed to initialize WinINet HTTPS session.";
            PostMessageW(st->hwnd, kMsgDlFinished, 0, 0);
            if (SUCCEEDED(hrCo)) CoUninitialize();
            return 0;
        }

        PostDlStatus(st, L"Resolving latest StExBar release from github.com/stefankueng/tools...");
        std::string apiJson;
        if (HttpGetString(hInet, L"https://api.github.com/repos/stefankueng/tools/releases?per_page=20", apiJson))
        {
            ep_stexbar::StExBarReleaseInfo parsed;
            if (ep_stexbar::ParseStExBarLatestReleaseJson(apiJson, kIs64Bit, parsed))
                rel = std::move(parsed);
        }

        if (st->cancelRequested.load())
        {
            InternetCloseHandle(hInet);
            st->finalMessage = L"Download canceled.";
            PostMessageW(st->hwnd, kMsgDlFinished, 0, 0);
            if (SUCCEEDED(hrCo)) CoUninitialize();
            return 0;
        }

        wchar_t tempDir[MAX_PATH] = {};
        GetTempPathW(ARRAYSIZE(tempDir), tempDir);
        std::wstring workDir = std::wstring(tempDir) + L"ExplorerPatcher_StExBar";
        CreateDirectoryW(workDir.c_str(), nullptr);
        std::wstring msiPath = workDir + L"\\" + Utf8ToWide(rel.assetName);

        PostDlStatus(st, L"Downloading " + Utf8ToWide(rel.assetName) + L" (StExBar " + Utf8ToWide(rel.version) + L")...");
        std::wstring wUrl = Utf8ToWide(rel.downloadUrl);
        bool downloaded = HttpDownloadFile(hInet, wUrl.c_str(), msiPath, st);
        InternetCloseHandle(hInet);

        if (!downloaded)
        {
            st->finalMessage = L"Could not download " + Utf8ToWide(rel.assetName) +
                               L".\n\nYou can still enable the built-in Inline StExBar Command & Filter Bar in Properties -> File Explorer, or download manually from https://tools.stefankueng.com/StExBar.html";
            PostMessageW(st->hwnd, kMsgDlFinished, 0, 0);
            if (SUCCEEDED(hrCo)) CoUninitialize();
            return 0;
        }

        PostMessageW(st->hwnd, kMsgDlProgress, 100, 0);
        PostDlStatus(st, L"Installing " + Utf8ToWide(rel.assetName) + L" via Windows Installer (msiexec)...");

        std::wstring msiParams = L"/i \"" + msiPath + L"\" /qb";
        SHELLEXECUTEINFOW sei = { sizeof(sei) };
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.hwnd = st->hwnd;
        sei.lpVerb = L"runas";
        sei.lpFile = L"msiexec.exe";
        sei.lpParameters = msiParams.c_str();
        sei.nShow = SW_SHOWNORMAL;

        DWORD exitCode = 1;
        if (ShellExecuteExW(&sei) && sei.hProcess)
        {
            WaitForSingleObject(sei.hProcess, 180000);
            GetExitCodeProcess(sei.hProcess, &exitCode);
            CloseHandle(sei.hProcess);
        }

        PostDlStatus(st, L"Clearing Explorer toolbar cache and enabling StExBar inline...");
        StExBar_EnableOfficialRegistry();

        if (exitCode == 0 || exitCode == 3010)
        {
            st->success = true;
            st->finalMessage =
                L"StExBar " + Utf8ToWide(rel.version) + L" has been downloaded, installed, and enabled!\n\n"
                L"- Cleared Windows Explorer cached toolbar Component Categories\n"
                L"- Enabled third-party Explorer browser extensions\n"
                L"- Enabled Explorer Patcher Extended's Inline StExBar Command & Filter Bar (works on Windows 10, Windows 11 24H2-26H2, and Windows Server 2019-2028)\n\n"
                L"Open or focus any File Explorer window to use StExBar immediately (Ctrl+M Console, Ctrl+Shift+C Copy Paths, Ctrl+Shift+N New Folder, Regex Rename, and Inline Command/Filter Box).";
        }
        else
        {
            st->finalMessage =
                L"The StExBar MSI installer exited with code " + std::to_wstring(exitCode) +
                L" (it may have been canceled or requires elevation).\n\n"
                L"Explorer Patcher Extended's built-in Inline StExBar Command & Filter Bar has still been enabled for you.";
        }

        PostMessageW(st->hwnd, kMsgDlFinished, st->success ? 1 : 0, 0);
        if (SUCCEEDED(hrCo)) CoUninitialize();
        return 0;
    }

    LRESULT CALLBACK InstallerWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* st = reinterpret_cast<InstallerState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (msg)
        {
        case WM_CREATE:
        {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = reinterpret_cast<InstallerState*>(cs->lpCreateParams);
            st->hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

            INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_PROGRESS_CLASS };
            InitCommonControlsEx(&icc);

            UINT dpi = GetDpiSafe(hwnd);
            st->hFont = CreateUiFont(dpi);

            st->hStatus = CreateWindowExW(0, L"STATIC", L"Preparing StExBar download...",
                                          WS_CHILD | WS_VISIBLE,
                                          ScaleDip(16, dpi), ScaleDip(16, dpi), ScaleDip(420, dpi), ScaleDip(36, dpi),
                                          hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
            if (st->hStatus && st->hFont) SendMessageW(st->hStatus, WM_SETFONT, reinterpret_cast<WPARAM>(st->hFont), TRUE);

            st->hProgress = CreateWindowExW(0, PROGRESS_CLASSW, nullptr,
                                            WS_CHILD | WS_VISIBLE | PBS_SMOOTH,
                                            ScaleDip(16, dpi), ScaleDip(58, dpi), ScaleDip(420, dpi), ScaleDip(20, dpi),
                                            hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
            SendMessageW(st->hProgress, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

            HWND hCancel = CreateWindowExW(0, L"BUTTON", L"Cancel",
                                           WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                           ScaleDip(356, dpi), ScaleDip(90, dpi), ScaleDip(80, dpi), ScaleDip(28, dpi),
                                           hwnd, reinterpret_cast<HMENU>(IDCANCEL), GetModuleHandleW(nullptr), nullptr);
            if (hCancel && st->hFont) SendMessageW(hCancel, WM_SETFONT, reinterpret_cast<WPARAM>(st->hFont), TRUE);

            HANDLE hThread = CreateThread(nullptr, 0, StExBarInstallerWorker, st, 0, nullptr);
            if (hThread) CloseHandle(hThread);
            return 0;
        }
        case kMsgDlStatus:
        {
            auto* text = reinterpret_cast<std::wstring*>(lp);
            if (text)
            {
                if (st && st->hStatus) SetWindowTextW(st->hStatus, text->c_str());
                delete text;
            }
            return 0;
        }
        case kMsgDlProgress:
            if (st && st->hProgress) SendMessageW(st->hProgress, PBM_SETPOS, wp, 0);
            return 0;
        case kMsgDlFinished:
            if (st)
            {
                MessageBoxW(hwnd, st->finalMessage.c_str(), L"Explorer Patcher Extended — StExBar",
                            MB_OK | (st->success ? MB_ICONINFORMATION : MB_ICONWARNING));
            }
            DestroyWindow(hwnd);
            return 0;
        case WM_COMMAND:
            if (LOWORD(wp) == IDCANCEL && st)
            {
                st->cancelRequested.store(true);
                SetWindowTextW(st->hStatus, L"Canceling...");
            }
            return 0;
        case WM_CLOSE:
            if (st) st->cancelRequested.store(true);
            return 0;
        case WM_DESTROY:
            if (st && st->hFont) { DeleteObject(st->hFont); st->hFont = nullptr; }
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
} // namespace

// -----------------------------------------------------------------------------
// Public C Interface
// -----------------------------------------------------------------------------
extern "C" BOOL StExBar_IsOfficialInstalled(void)
{
#if defined(_M_X64) || defined(_M_ARM64)
    const wchar_t* clsid = kClsidStExBar64;
#else
    const wchar_t* clsid = kClsidStExBar32;
#endif
    std::wstring key = std::wstring(L"CLSID\\") + clsid + L"\\InprocServer32";
    wchar_t dllPath[MAX_PATH] = {};
    DWORD cb = sizeof(dllPath);
    if (RegGetValueW(HKEY_CLASSES_ROOT, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, dllPath, &cb) == ERROR_SUCCESS && dllPath[0])
    {
        return (GetFileAttributesW(dllPath) != INVALID_FILE_ATTRIBUTES) ? TRUE : FALSE;
    }
    return FALSE;
}

extern "C" void StExBar_EnableOfficialRegistry(void)
{
    // Clear Explorer's Component Categories toolbar cache as documented on tools.stefankueng.com/StExBar.html
    RegDeleteTreeW(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Discardable\\PostSetup\\Component Categories\\{00021493-0000-0000-C000-000000000046}\\Enum");
    RegDeleteTreeW(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Discardable\\PostSetup\\Component Categories\\{00021494-0000-0000-C000-000000000046}\\Enum");

    // Ensure third-party Explorer extensions are enabled
    WriteRegString(HKEY_CURRENT_USER, L"Software\\Microsoft\\Internet Explorer\\Main", L"Enable Browser Extensions", L"yes");

    // Enable Explorer Patcher Extended's Inline StExBar Command & Filter Bar immediately
    WriteRegDword(HKEY_CURRENT_USER, kRegEpKey, kValStExBar, 1);
    ExplorerClover_ReloadSettings();
}

extern "C" void StExBar_DownloadInstallAndEnable(HWND hwndOwner)
{
    static bool s_reg = false;
    if (!s_reg)
    {
        WNDCLASSEXW wc = { sizeof(wc) };
        wc.lpfnWndProc = InstallerWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = kDlWndClass;
        RegisterClassExW(&wc);
        s_reg = true;
    }

    InstallerState st;
    UINT dpi = GetDpiSafe(hwndOwner);
    int w = ScaleDip(468, dpi);
    int h = ScaleDip(168, dpi);
    int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    if (hwndOwner && IsWindow(hwndOwner)) EnableWindow(hwndOwner, FALSE);
    HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME, kDlWndClass,
                                L"Download & Enable StExBar (tools.stefankueng.com)",
                                WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                                x, y, w, h, hwndOwner, nullptr, GetModuleHandleW(nullptr), &st);
    if (hwnd)
    {
        MSG msg = {};
        while (IsWindow(hwnd) && GetMessageW(&msg, nullptr, 0, 0) > 0)
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (hwndOwner && IsWindow(hwndOwner))
    {
        EnableWindow(hwndOwner, TRUE);
        SetForegroundWindow(hwndOwner);
    }
}

extern "C" void StExBar_EnableInstalledInteractive(HWND hwndOwner)
{
    StExBar_EnableOfficialRegistry();
    BOOL installed = StExBar_IsOfficialInstalled();
    std::wstring msg = installed
        ? L"Official StExBar COM band was detected.\n\nCleared Explorer's toolbar Component Categories cache, enabled third-party Explorer extensions, and enabled Explorer Patcher Extended's Inline StExBar Command & Filter Bar.\n\nReopen File Explorer windows to see both the classic StExBar band and the inline bar."
        : L"Official StExBar MSI is not currently installed, so Explorer Patcher Extended enabled its built-in Inline StExBar Command & Filter Bar and cleared Explorer's toolbar cache.\n\nUse 'Download, Install & Enable StExBar...' to also install the official StExBar MSI.";
    MessageBoxW(hwndOwner, msg.c_str(), L"Explorer Patcher Extended — StExBar", MB_OK | MB_ICONINFORMATION);
}

extern "C" BOOL StExBar_AreSystemFilesShown(void)
{
    DWORD hidden = ReadRegDword(HKEY_CURRENT_USER, kRegExplorerAdv, L"Hidden", 2);
    DWORD superH = ReadRegDword(HKEY_CURRENT_USER, kRegExplorerAdv, L"ShowSuperHidden", 0);
    return (hidden == 1 && superH == 1) ? TRUE : FALSE;
}

extern "C" BOOL StExBar_AreExtensionsShown(void)
{
    return (ReadRegDword(HKEY_CURRENT_USER, kRegExplorerAdv, L"HideFileExt", 1) == 0) ? TRUE : FALSE;
}

extern "C" void StExBar_ToggleSystemFiles(HWND hwndExplorer)
{
    BOOL shown = StExBar_AreSystemFilesShown();
    WriteRegDword(HKEY_CURRENT_USER, kRegExplorerAdv, L"Hidden",          shown ? 2u : 1u);
    WriteRegDword(HKEY_CURRENT_USER, kRegExplorerAdv, L"ShowSuperHidden", shown ? 0u : 1u);
    RefreshExplorerWindow(hwndExplorer);
}

extern "C" void StExBar_ToggleExtensions(HWND hwndExplorer)
{
    BOOL shown = StExBar_AreExtensionsShown();
    WriteRegDword(HKEY_CURRENT_USER, kRegExplorerAdv, L"HideFileExt", shown ? 1u : 0u);
    RefreshExplorerWindow(hwndExplorer);
}

extern "C" void StExBar_OpenConsole(HWND hwndExplorer, BOOL powerShell, BOOL elevated)
{
    ExplorerViewContext ctx;
    QueryExplorerContext(hwndExplorer, ctx, false);
    std::wstring dir = ctx.currentDir;
    if (dir.empty() || GetFileAttributesW(dir.c_str()) == INVALID_FILE_ATTRIBUTES)
    {
        wchar_t prof[MAX_PATH] = {};
        if (GetEnvironmentVariableW(L"USERPROFILE", prof, ARRAYSIZE(prof)) > 0)
            dir = prof;
        else
            dir = L"C:\\";
    }

    const wchar_t* verb = elevated ? L"runas" : L"open";
    if (powerShell)
    {
        wchar_t pwshPath[MAX_PATH] = {};
        const wchar_t* exe = (SearchPathW(nullptr, L"pwsh.exe", nullptr, MAX_PATH, pwshPath, nullptr) > 0) ? pwshPath : L"powershell.exe";
        std::wstring params = L"-NoExit -Command \"Set-Location -LiteralPath '" + dir + L"'\"";
        ShellExecuteW(hwndExplorer, verb, exe, params.c_str(), dir.c_str(), SW_SHOWNORMAL);
    }
    else
    {
        std::wstring params = L"/K cd /d \"" + dir + L"\"";
        ShellExecuteW(hwndExplorer, verb, L"cmd.exe", params.c_str(), dir.c_str(), SW_SHOWNORMAL);
    }
}

extern "C" void StExBar_CopySelectedItems(HWND hwndExplorer, BOOL fullPaths)
{
    ExplorerViewContext ctx;
    QueryExplorerContext(hwndExplorer, ctx, false);
    const auto& src = fullPaths ? ctx.selectedFullPaths : ctx.selectedNames;
    std::wstring joined;
    if (!src.empty())
    {
        for (size_t i = 0; i < src.size(); ++i)
        {
            if (i > 0) joined += L"\r\n";
            joined += src[i];
        }
    }
    else if (!ctx.currentDir.empty())
    {
        joined = fullPaths ? ctx.currentDir : std::wstring(PathFindFileNameW(ctx.currentDir.c_str()));
    }
    CopyToClipboard(hwndExplorer, joined);
}

extern "C" void StExBar_CreateNewFolder(HWND hwndExplorer)
{
    ExplorerViewContext ctx;
    QueryExplorerContext(hwndExplorer, ctx, false);
    if (ctx.currentDir.empty() || GetFileAttributesW(ctx.currentDir.c_str()) == INVALID_FILE_ATTRIBUTES)
        return;

    std::wstring name = L"New folder";
    if (!ShowTextPromptModal(hwndExplorer, L"StExBar — New Folder (Ctrl+Shift+N)", L"Enter new folder name:", name))
        return;

    if (ep_stexbar::HasInvalidWindowsFilenameChars(name))
    {
        MessageBoxW(hwndExplorer, L"Folder name contains invalid Windows filename characters.", L"StExBar — New Folder", MB_OK | MB_ICONWARNING);
        return;
    }

    std::wstring full = ctx.currentDir;
    if (!full.empty() && full.back() != L'\\') full.push_back(L'\\');
    full += name;
    if (CreateDirectoryW(full.c_str(), nullptr))
        RefreshExplorerWindow(hwndExplorer);
}

extern "C" void StExBar_ShowRegexRenameDialog(HWND hwndOwner, HWND hwndExplorer)
{
    ExplorerViewContext ctx;
    QueryExplorerContext(hwndExplorer, ctx, true);
    if (ctx.currentDir.empty()) return;

    const auto& items = !ctx.selectedNames.empty() ? ctx.selectedNames : ctx.allNames;
    if (items.empty())
    {
        MessageBoxW(hwndOwner, L"No files found in the current File Explorer folder to rename.", L"StExBar Regex Rename", MB_OK | MB_ICONINFORMATION);
        return;
    }

    static bool s_reg = false;
    if (!s_reg)
    {
        WNDCLASSEXW wc = { sizeof(wc) };
        wc.lpfnWndProc = RenameWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = kRenameWndClass;
        RegisterClassExW(&wc);
        s_reg = true;
    }

    RenameDlgData data;
    data.dir = ctx.currentDir;
    data.filenames = items;

    UINT dpi = GetDpiSafe(hwndOwner);
    int w = ScaleDip(612, dpi);
    int h = ScaleDip(404, dpi);
    int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    if (hwndOwner && IsWindow(hwndOwner)) EnableWindow(hwndOwner, FALSE);
    HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, kRenameWndClass,
                                L"StExBar — Regex Batch Rename",
                                WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                                x, y, w, h, hwndOwner, nullptr, GetModuleHandleW(nullptr), &data);
    if (hwnd)
    {
        MSG msg = {};
        while (IsWindow(hwnd) && GetMessageW(&msg, nullptr, 0, 0) > 0)
        {
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) { DestroyWindow(hwnd); break; }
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

    if (data.performed) RefreshExplorerWindow(hwndExplorer);
}

extern "C" void StExBar_MoveSelectedToSubfolder(HWND hwndOwner, HWND hwndExplorer)
{
    ExplorerViewContext ctx;
    QueryExplorerContext(hwndExplorer, ctx, false);
    if (ctx.currentDir.empty() || ctx.selectedFullPaths.empty())
    {
        MessageBoxW(hwndOwner, L"Select one or more files or folders in File Explorer first.", L"StExBar — Move to Subfolder", MB_OK | MB_ICONINFORMATION);
        return;
    }

    std::wstring sub = L"Subfolder";
    if (!ShowTextPromptModal(hwndOwner, L"StExBar — Move to Subfolder", L"Subfolder name to create and move selected items into:", sub))
        return;
    if (ep_stexbar::HasInvalidWindowsFilenameChars(sub)) return;

    std::wstring dstDir = ctx.currentDir;
    if (!dstDir.empty() && dstDir.back() != L'\\') dstDir.push_back(L'\\');
    dstDir += sub;
    CreateDirectoryW(dstDir.c_str(), nullptr);

    // Double-null terminated source list for SHFileOperationW
    std::wstring fromBuf;
    for (const auto& p : ctx.selectedFullPaths)
    {
        fromBuf += p;
        fromBuf.push_back(L'\0');
    }
    fromBuf.push_back(L'\0');

    std::wstring toBuf = dstDir;
    toBuf.push_back(L'\0');
    toBuf.push_back(L'\0');

    SHFILEOPSTRUCTW op = {};
    op.hwnd = hwndOwner;
    op.wFunc = FO_MOVE;
    op.pFrom = fromBuf.c_str();
    op.pTo = toBuf.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMMKDIR;
    if (SHFileOperationW(&op) == 0)
        RefreshExplorerWindow(hwndExplorer);
}

extern "C" void StExBar_ExecuteInlineCommandOrFilter(HWND hwndExplorer, const wchar_t* inputText, BOOL elevated)
{
    if (!inputText || !inputText[0]) return;
    std::wstring text = inputText;
    while (!text.empty() && (text.front() == L' ' || text.front() == L'\t')) text.erase(text.begin());
    while (!text.empty() && (text.back()  == L' ' || text.back()  == L'\t')) text.pop_back();
    if (text.empty()) return;

    // Prefix '/' or ':' triggers StExBar live Explorer item filter/selection
    if (text[0] == L'/' || text[0] == L':')
    {
        SelectMatchingItemsInExplorer(hwndExplorer, text.substr(1));
        return;
    }

    // Otherwise execute as lightweight console command in the current Explorer directory (just like StExBar!)
    ExplorerViewContext ctx;
    QueryExplorerContext(hwndExplorer, ctx, false);
    std::wstring dir = ctx.currentDir;
    if (dir.empty() || GetFileAttributesW(dir.c_str()) == INVALID_FILE_ATTRIBUTES)
        dir = L"C:\\";

    std::wstring params = L"/K cd /d \"" + dir + L"\" && " + text;
    ShellExecuteW(hwndExplorer, elevated ? L"runas" : L"open", L"cmd.exe", params.c_str(), dir.c_str(), SW_SHOWNORMAL);
}

#include "ChromeTheme.h"

#include <commdlg.h>
#include <dwmapi.h>
#include <objidl.h>
#include <shlwapi.h>
#include <gdiplus.h>
#include <vector>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shlwapi.lib")

#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWA_CAPTION_COLOR
#define DWMWA_CAPTION_COLOR 35
#endif
#ifndef DWMWA_TEXT_COLOR
#define DWMWA_TEXT_COLOR 36
#endif
#ifndef DWMWA_COLOR_DEFAULT
#define DWMWA_COLOR_DEFAULT 0xFFFFFFFFu
#endif

namespace ep_chrome_theme
{
    namespace
    {
        ULONG_PTR g_gdiplusToken = 0;
        volatile LONG g_gdiplusInit = 0;

        bool ReadWholeFile(const std::wstring& path, std::vector<uint8_t>& out)
        {
            out.clear();
            HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                       nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hFile == INVALID_HANDLE_VALUE) return false;

            LARGE_INTEGER sz = {};
            if (!GetFileSizeEx(hFile, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 64LL * 1024LL * 1024LL)
            {
                CloseHandle(hFile);
                return false;
            }

            out.resize(static_cast<size_t>(sz.QuadPart));
            DWORD totalRead = 0;
            while (totalRead < static_cast<DWORD>(out.size()))
            {
                DWORD chunk = 0;
                if (!ReadFile(hFile, out.data() + totalRead, static_cast<DWORD>(out.size()) - totalRead, &chunk, nullptr) || chunk == 0)
                {
                    CloseHandle(hFile);
                    out.clear();
                    return false;
                }
                totalRead += chunk;
            }
            CloseHandle(hFile);
            return true;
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

        Gdiplus::Bitmap* DecodeBitmapFromMemory(const std::vector<uint8_t>& bytes)
        {
            if (bytes.empty()) return nullptr;
            EnsureGdiplusStarted();

            HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes.size());
            if (!hMem) return nullptr;
            void* dst = GlobalLock(hMem);
            if (!dst)
            {
                GlobalFree(hMem);
                return nullptr;
            }
            memcpy(dst, bytes.data(), bytes.size());
            GlobalUnlock(hMem);

            IStream* pStream = nullptr;
            if (FAILED(CreateStreamOnHGlobal(hMem, TRUE, &pStream)) || !pStream)
            {
                GlobalFree(hMem);
                return nullptr;
            }

            Gdiplus::Bitmap* tmp = Gdiplus::Bitmap::FromStream(pStream, FALSE);
            Gdiplus::Bitmap* cloned = nullptr;
            if (tmp && tmp->GetLastStatus() == Gdiplus::Ok && tmp->GetWidth() > 0 && tmp->GetHeight() > 0)
            {
                cloned = tmp->Clone(0, 0, static_cast<INT>(tmp->GetWidth()), static_cast<INT>(tmp->GetHeight()), PixelFormat32bppPARGB);
            }
            delete tmp;
            pStream->Release();
            return cloned;
        }

        bool LoadUnpackedDirectory(const std::wstring& dirPath, ThemeData& outData, bool systemDark)
        {
            std::wstring manifestPath = dirPath;
            if (!manifestPath.empty() && manifestPath.back() != L'\\' && manifestPath.back() != L'/')
                manifestPath.push_back(L'\\');
            manifestPath += L"manifest.json";

            std::vector<uint8_t> mBytes;
            if (!ReadWholeFile(manifestPath, mBytes))
                return false;

            std::string mText(reinterpret_cast<const char*>(mBytes.data()), mBytes.size());
            if (!ParseChromeManifestJson(mText, outData, systemDark))
                return false;

            auto readRel = [&](const std::string& rel, std::vector<uint8_t>& dst)
            {
                if (rel.empty()) return;
                std::wstring wRel = Utf8ToWide(rel);
                for (wchar_t& ch : wRel) if (ch == L'/') ch = L'\\';
                while (!wRel.empty() && wRel.front() == L'\\') wRel.erase(wRel.begin());
                std::wstring full = dirPath;
                if (!full.empty() && full.back() != L'\\') full.push_back(L'\\');
                full += wRel;
                ReadWholeFile(full, dst);
            };

            readRel(outData.imgFramePath, outData.imgFrame);
            readRel(outData.imgFrameInactivePath, outData.imgFrameInactive);
            readRel(outData.imgToolbarPath, outData.imgToolbar);
            readRel(outData.imgTabBackgroundPath, outData.imgTabBackground);
            return true;
        }
    } // namespace

    LoadedTheme::~LoadedTheme()
    {
        ReleaseBitmaps();
    }

    void LoadedTheme::ReleaseBitmaps()
    {
        delete bmpFrame;         bmpFrame = nullptr;
        delete bmpFrameInactive; bmpFrameInactive = nullptr;
        delete bmpToolbar;       bmpToolbar = nullptr;
        delete bmpTabBackground; bmpTabBackground = nullptr;
    }

    void EnsureGdiplusStarted()
    {
        if (InterlockedCompareExchange(&g_gdiplusInit, 1, 0) == 0)
        {
            Gdiplus::GdiplusStartupInput input;
            Gdiplus::GdiplusStartup(&g_gdiplusToken, &input, nullptr);
        }
    }

    bool LoadActiveTheme(uint32_t preset, const std::wstring& customPath, bool systemDark, LoadedTheme& outTheme)
    {
        outTheme.ReleaseBitmaps();

        if (preset == PresetCustomCrx && !customPath.empty())
        {
            DWORD attrs = GetFileAttributesW(customPath.c_str());
            bool loaded = false;
            if (attrs != INVALID_FILE_ATTRIBUTES)
            {
                if (attrs & FILE_ATTRIBUTE_DIRECTORY)
                {
                    loaded = LoadUnpackedDirectory(customPath, outTheme.data, systemDark);
                }
                else
                {
                    // Check if user selected manifest.json directly
                    const wchar_t* fname = PathFindFileNameW(customPath.c_str());
                    if (fname && _wcsicmp(fname, L"manifest.json") == 0)
                    {
                        std::wstring parent = customPath.substr(0, static_cast<size_t>(fname - customPath.c_str()));
                        loaded = LoadUnpackedDirectory(parent, outTheme.data, systemDark);
                    }
                    else
                    {
                        std::vector<uint8_t> raw;
                        if (ReadWholeFile(customPath, raw))
                        {
                            loaded = LoadChromeThemeFromCrxOrZipMemory(raw.data(), raw.size(), outTheme.data, systemDark);
                        }
                    }
                }
            }

            if (loaded)
            {
                outTheme.bmpFrame         = DecodeBitmapFromMemory(outTheme.data.imgFrame);
                outTheme.bmpFrameInactive = DecodeBitmapFromMemory(outTheme.data.imgFrameInactive);
                outTheme.bmpToolbar       = DecodeBitmapFromMemory(outTheme.data.imgToolbar);
                outTheme.bmpTabBackground = DecodeBitmapFromMemory(outTheme.data.imgTabBackground);
                return true;
            }
        }

        outTheme.data = BuildBuiltinPreset(preset == PresetCustomCrx ? PresetSystemChrome : preset, systemDark);
        return true;
    }

    void PaintThemeBackground(HDC hdc, const RECT& rc, const LoadedTheme& theme, int surfaceKind, bool activeWindow)
    {
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        if (w <= 0 || h <= 0) return;

        RgbColor baseColor = theme.data.frame;
        Gdiplus::Bitmap* bmp = nullptr;

        if (surfaceKind == kSurfaceFrame)
        {
            baseColor = activeWindow ? theme.data.frame : theme.data.frameInactive;
            bmp = activeWindow ? theme.bmpFrame : (theme.bmpFrameInactive ? theme.bmpFrameInactive : theme.bmpFrame);
        }
        else if (surfaceKind == kSurfaceToolbar)
        {
            baseColor = theme.data.toolbar;
            bmp = theme.bmpToolbar;
        }
        else
        {
            baseColor = theme.data.tabBackground;
            bmp = theme.bmpTabBackground ? theme.bmpTabBackground : theme.bmpFrame;
        }

        HBRUSH hBr = CreateSolidBrush(ToColorRef(baseColor));
        FillRect(hdc, &rc, hBr);
        DeleteObject(hBr);

        if (bmp)
        {
            EnsureGdiplusStarted();
            Gdiplus::Graphics g(hdc);
            g.SetInterpolationMode(Gdiplus::InterpolationModeBilinear);
            g.SetClip(Gdiplus::Rect(rc.left, rc.top, w, h));

            INT bw = static_cast<INT>(bmp->GetWidth());
            INT bh = static_cast<INT>(bmp->GetHeight());
            if (bw > 0 && bh > 0)
            {
                for (int x = rc.left; x < rc.right; x += bw)
                {
                    g.DrawImage(bmp, x, rc.top, bw, (bh < h) ? h : bh);
                }
            }
        }
    }

    void ApplyThemeToExplorerDwm(HWND hwndExplorer, const LoadedTheme& theme, bool enable)
    {
        if (!hwndExplorer || !IsWindow(hwndExplorer)) return;

        if (!enable)
        {
            DWORD defVal = DWMWA_COLOR_DEFAULT;
            DwmSetWindowAttribute(hwndExplorer, DWMWA_CAPTION_COLOR, &defVal, sizeof(defVal));
            DwmSetWindowAttribute(hwndExplorer, DWMWA_TEXT_COLOR, &defVal, sizeof(defVal));
            DwmSetWindowAttribute(hwndExplorer, DWMWA_BORDER_COLOR, &defVal, sizeof(defVal));
            return;
        }

        COLORREF capColor = ToColorRef(theme.data.frame);
        COLORREF txtColor = ToColorRef(theme.data.tabBackgroundText);
        COLORREF brdColor = ToColorRef(theme.data.accent);
        DwmSetWindowAttribute(hwndExplorer, DWMWA_CAPTION_COLOR, &capColor, sizeof(capColor));
        DwmSetWindowAttribute(hwndExplorer, DWMWA_TEXT_COLOR, &txtColor, sizeof(txtColor));
        DwmSetWindowAttribute(hwndExplorer, DWMWA_BORDER_COLOR, &brdColor, sizeof(brdColor));
    }

    bool BrowseChromeThemeFile(HWND hwndOwner, std::wstring& outPath)
    {
        wchar_t buf[MAX_PATH * 2] = {};
        OPENFILENAMEW ofn = {};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwndOwner;
        ofn.lpstrFilter =
            L"Chrome Themes (*.crx;*.zip;manifest.json)\0*.crx;*.zip;manifest.json\0"
            L"Chrome Extension Package (*.crx)\0*.crx\0"
            L"ZIP Archive (*.zip)\0*.zip\0"
            L"Unpacked Theme Manifest (manifest.json)\0manifest.json\0"
            L"All Files (*.*)\0*.*\0";
        ofn.lpstrFile = buf;
        ofn.nMaxFile = ARRAYSIZE(buf);
        ofn.lpstrTitle = L"Select Chrome Theme (.crx, .zip, or manifest.json)";
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;

        if (GetOpenFileNameW(&ofn))
        {
            outPath = buf;
            return true;
        }
        return false;
    }
} // namespace ep_chrome_theme

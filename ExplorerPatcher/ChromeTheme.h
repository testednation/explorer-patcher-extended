#pragma once

#include <Windows.h>
#include <string>
#include "ChromeThemeCore.h"

namespace Gdiplus { class Bitmap; }

namespace ep_chrome_theme
{
    struct LoadedTheme
    {
        ThemeData data;
        Gdiplus::Bitmap* bmpFrame = nullptr;
        Gdiplus::Bitmap* bmpFrameInactive = nullptr;
        Gdiplus::Bitmap* bmpToolbar = nullptr;
        Gdiplus::Bitmap* bmpTabBackground = nullptr;

        LoadedTheme() = default;
        ~LoadedTheme();
        LoadedTheme(const LoadedTheme&) = delete;
        LoadedTheme& operator=(const LoadedTheme&) = delete;

        void ReleaseBitmaps();
    };

    void EnsureGdiplusStarted();

    // Load active theme according to preset index and optional custom path (.crx, .zip, manifest.json, or folder).
    bool LoadActiveTheme(uint32_t preset, const std::wstring& customPath, bool systemDark, LoadedTheme& outTheme);

    inline COLORREF ToColorRef(const RgbColor& c)
    {
        return RGB(c.r, c.g, c.b);
    }

    // Fill a rect with the theme's frame/toolbar/tab background image (tiled horizontally) or solid color.
    void PaintThemeBackground(HDC hdc, const RECT& rc, const LoadedTheme& theme, int surfaceKind, bool activeWindow);

    // Surface kinds for PaintThemeBackground
    constexpr int kSurfaceFrame         = 0;
    constexpr int kSurfaceToolbar       = 1;
    constexpr int kSurfaceTabBackground = 2;

    // Apply Chrome theme colors to the File Explorer window caption/border via DWM (Windows 11 / Server 2025+).
    void ApplyThemeToExplorerDwm(HWND hwndExplorer, const LoadedTheme& theme, bool enable);

    // Show a native Win32 Open File dialog to pick a Chrome Theme (.crx, .zip, or unpacked manifest.json).
    bool BrowseChromeThemeFile(HWND hwndOwner, std::wstring& outPath);
} // namespace ep_chrome_theme

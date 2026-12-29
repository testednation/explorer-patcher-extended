#ifndef _H_EXPLORER_CLOVER_H_
#define _H_EXPLORER_CLOVER_H_

#include <Windows.h>

#ifdef __cplusplus
extern "C" {
#endif

// Registry values under HKCU\Software\ExplorerPatcher:
//   ExplorerCloverTabs              (DWORD): 0 = Disabled, 1 = Enabled, 2 = Enabled + Auto-Attach New Windows
//   ExplorerBookmarkBar             (DWORD): 0 = Disabled, 1 = Enabled
//   ExplorerChromeTheme             (DWORD): 0 = System/Classic Chrome, 1 = Chrome Dark Slate,
//                                            2 = Clover Classic Green, 3 = Ocean Blue,
//                                            4 = Sunset Rose, 5 = High Contrast Midnight,
//                                            6 = Custom Chrome Theme (.crx / .zip / folder)
//   ExplorerChromeThemePath         (SZ)   : Path to custom .crx / .zip / manifest.json / folder
//   ExplorerChromeThemeDwm          (DWORD): 0 = Off, 1 = Tint Explorer titlebar/border via DWM
//   ExplorerCloverWheelSwitch       (DWORD): 0 = Off, 1 = Mouse wheel on tab strip switches tabs
//   ExplorerCloverMiddleClickClose  (DWORD): 0 = Off, 1 = Middle-click tab closes it
//   ExplorerCloverDoubleClickClose  (DWORD): 0 = Off, 1 = Double-click tab closes it
//   ExplorerCloverDoubleClickUp     (DWORD): 0 = Off, 1 = Double-click empty folder space goes Up

#define EP_CLOVER_TABS_DISABLED         0
#define EP_CLOVER_TABS_ENABLED          1
#define EP_CLOVER_TABS_AUTO_ATTACH      2

void ExplorerClover_Start(void);
void ExplorerClover_ReloadSettings(void);
void ExplorerClover_BrowseChromeTheme(HWND hwndOwner);
void ExplorerClover_ManageBookmarks(HWND hwndOwner);

#ifdef __cplusplus
}
#endif

#endif // _H_EXPLORER_CLOVER_H_

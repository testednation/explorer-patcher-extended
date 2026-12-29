#ifndef _H_MFT_SEARCH_H_
#define _H_MFT_SEARCH_H_

#include <Windows.h>

#ifdef __cplusplus
extern "C" {
#endif

// Registry values under HKCU\Software\ExplorerPatcher:
//   ExplorerMftSearchMode (DWORD):
//     0 = Disabled (Default — stock Windows Search)
//     1 = Replace File Explorer Search (Ctrl+F / Ctrl+E / F3 in Explorer)
//     2 = Replace File Explorer Search & Global Windows Search (Win+S / Win+Q / Win+Alt+F)
//   ExplorerMftSearchHotkey (DWORD):
//     0 = Off, 1 = Register global Win+Alt+F instant MFT Search hotkey (Default: 1 when enabled)

#define EP_MFT_SEARCH_DISABLED      0
#define EP_MFT_SEARCH_EXPLORER_ONLY 1
#define EP_MFT_SEARCH_GLOBAL        2

void MftSearch_Start(void);
void MftSearch_ReloadSettings(void);
void MftSearch_Open(const wchar_t* scopeDir, const wchar_t* initialQuery);
void MftSearch_BuildElevatedMftCache(HWND hwndOwner);

#ifdef __cplusplus
}
#endif

#endif // _H_MFT_SEARCH_H_

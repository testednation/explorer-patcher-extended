#ifndef _H_STEXBAR_INTEGRATION_H_
#define _H_STEXBAR_INTEGRATION_H_

#include <Windows.h>

#ifdef __cplusplus
extern "C" {
#endif

// Registry value under HKCU\Software\ExplorerPatcher:
//   ExplorerStExBar (DWORD): 0 = Disabled (Default), 1 = Enabled (Inline StExBar Command & Filter Bar)
//
// Official StExBar (https://tools.stefankueng.com/StExBar.html):
//   x64 COM Band CLSID: {6C7A85A7-27C6-49ce-98B2-A8479B0DD63D}
//   x86 COM Band CLSID: {367D8B32-F9FD-474b-8E65-9E521F35DE99}

BOOL StExBar_IsOfficialInstalled(void);
void StExBar_EnableOfficialRegistry(void);
void StExBar_DownloadInstallAndEnable(HWND hwndOwner);
void StExBar_EnableInstalledInteractive(HWND hwndOwner);

// Inline StExBar Explorer actions (operate directly on the target CabinetWClass window)
BOOL StExBar_AreSystemFilesShown(void);
BOOL StExBar_AreExtensionsShown(void);
void StExBar_ToggleSystemFiles(HWND hwndExplorer);
void StExBar_ToggleExtensions(HWND hwndExplorer);
void StExBar_OpenConsole(HWND hwndExplorer, BOOL powerShell, BOOL elevated);
void StExBar_CopySelectedItems(HWND hwndExplorer, BOOL fullPaths);
void StExBar_CreateNewFolder(HWND hwndExplorer);
void StExBar_ShowRegexRenameDialog(HWND hwndOwner, HWND hwndExplorer);
void StExBar_MoveSelectedToSubfolder(HWND hwndOwner, HWND hwndExplorer);
void StExBar_ExecuteInlineCommandOrFilter(HWND hwndExplorer, const wchar_t* inputText, BOOL elevated);

#ifdef __cplusplus
}
#endif

#endif // _H_STEXBAR_INTEGRATION_H_

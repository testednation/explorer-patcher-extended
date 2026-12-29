#include "MftSearch.h"
#include "MftSearchCore.h"
#include "ExplorerBookmarksCore.h"

#include <WinIoCtl.h>
#include <CommCtrl.h>
#include <ExDisp.h>
#include <ShellAPI.h>
#include <ShlGuid.h>
#include <ShlObj.h>
#include <Shlwapi.h>
#include <dwmapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

namespace
{
    constexpr wchar_t kRegEpKey[]            = L"Software\\ExplorerPatcher";
    constexpr wchar_t kValMftMode[]          = L"ExplorerMftSearchMode";
    constexpr wchar_t kValMftHotkey[]        = L"ExplorerMftSearchHotkey";

    constexpr wchar_t kMftWndClass[]         = L"EP_MftSearchWnd";
    constexpr wchar_t kMftCoordClass[]       = L"EP_MftSearchCoordWnd";

    constexpr int kHotkeyMftId               = 0x4D46; // 'MF'
    constexpr UINT_PTR kTimerUsnPollId       = 1;
    constexpr UINT_PTR kTimerSearchDebounce  = 2;

    constexpr UINT kMsgMftReload             = WM_APP + 0x81;
    constexpr UINT kMsgMftOpen               = WM_APP + 0x82;
    constexpr UINT kMsgMftIndexUpdated       = WM_APP + 0x83;
    constexpr UINT kMsgMftTriggerFromHook    = WM_APP + 0x84;

    // Control IDs in EP_MftSearchWnd
    constexpr int kIdSearchEdit              = 6001;
    constexpr int kIdListView                = 6002;
    constexpr int kIdStatusText              = 6003;
    constexpr int kIdBtnAll                  = 6010;
    constexpr int kIdBtnFiles                = 6011;
    constexpr int kIdBtnFolders              = 6012;
    constexpr int kIdBtnDocs                 = 6013;
    constexpr int kIdBtnImages               = 6014;
    constexpr int kIdBtnCode                 = 6015;
    constexpr int kIdBtnScope                = 6016;
    constexpr int kIdBtnRebuild              = 6017;
    constexpr int kIdBtnElevate              = 6018;

    // Context menu IDs
    constexpr UINT kCtxOpen                  = 6101;
    constexpr UINT kCtxOpenFolder            = 6102;
    constexpr UINT kCtxRunAdmin              = 6103;
    constexpr UINT kCtxCopyPath              = 6104;
    constexpr UINT kCtxCopyName              = 6105;
    constexpr UINT kCtxProperties            = 6106;
    constexpr UINT kCtxDelete                = 6107;

    struct VolumeUsnCursor
    {
        uint8_t volumeIdx = 0;
        wchar_t driveLetter = L'C';
        DWORDLONG journalId = 0;
        USN nextUsn = 0;
        bool rawMftOk = false;
    };

    struct OpenRequest
    {
        std::wstring scopeDir;
        std::wstring initialQuery;
    };

    struct MftSearchState
    {
        HWND hwndCoord = nullptr;
        HWND hwndUi = nullptr;
        HWND hwndEdit = nullptr;
        HWND hwndList = nullptr;
        HWND hwndStatus = nullptr;
        HWND hwndBtnScope = nullptr;
        HWND hwndBtnElevate = nullptr;
        HFONT hFontUi = nullptr;
        HFONT hFontSearch = nullptr;
        HBRUSH hBgBrush = nullptr;
        HBRUSH hEditBrush = nullptr;
        bool darkMode = true;
        bool hotkeyRegistered = false;

        std::atomic<DWORD> mode{ EP_MFT_SEARCH_DISABLED };
        std::atomic<DWORD> enableHotkey{ 1 };
        std::atomic<bool> indexing{ false };
        std::atomic<bool> cancelScan{ false };
        std::atomic<bool> usedRawMft{ false };

        mutable std::shared_mutex indexLock;
        ep_mft_search::MftIndex index;
        std::vector<VolumeUsnCursor> volumes;

        // UI search state (UI thread only)
        std::wstring scopeDir;
        bool useScope = false;
        std::wstring quickFilterPrefix;
        std::vector<ep_mft_search::SearchHit> hits;
        double lastQueryMs = 0.0;
        std::wstring scanSummary = L"Idle";

        HHOOK hKeyHook = nullptr;
    };

    MftSearchState g_mft;
    volatile LONG g_mftStarted = 0;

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

    DWORD ReadRegDword(HKEY root, const wchar_t* subKey, const wchar_t* valName, DWORD defVal)
    {
        DWORD v = defVal;
        DWORD cb = sizeof(v);
        if (RegGetValueW(root, subKey, valName, RRF_RT_REG_DWORD, nullptr, &v, &cb) == ERROR_SUCCESS)
            return v;
        return defVal;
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

    std::wstring GetMftCachePath()
    {
        wchar_t localApp[MAX_PATH] = {};
        if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, localApp)))
            return L"";
        std::wstring dir = std::wstring(localApp) + L"\\ExplorerPatcher";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\mft_cache.bin";
    }

    std::wstring FormatSizeHuman(uint64_t bytes)
    {
        wchar_t buf[64] = {};
        if (bytes < 1024ULL)
            swprintf_s(buf, L"%llu B", bytes);
        else if (bytes < 1024ULL * 1024ULL)
            swprintf_s(buf, L"%.1f KB", static_cast<double>(bytes) / 1024.0);
        else if (bytes < 1024ULL * 1024ULL * 1024ULL)
            swprintf_s(buf, L"%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
        else
            swprintf_s(buf, L"%.2f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
        return buf;
    }

    std::wstring FormatFileTimeLocal(uint64_t ft64)
    {
        if (ft64 == 0) return L"";
        FILETIME ft;
        ft.dwLowDateTime  = static_cast<DWORD>(ft64 & 0xFFFFFFFFULL);
        ft.dwHighDateTime = static_cast<DWORD>(ft64 >> 32);
        FILETIME lft = {};
        SYSTEMTIME st = {};
        if (!FileTimeToLocalFileTime(&ft, &lft) || !FileTimeToSystemTime(&lft, &st))
            return L"";
        wchar_t buf[32] = {};
        swprintf_s(buf, L"%04u-%02u-%02u %02u:%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
        return buf;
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

    std::wstring QueryForegroundExplorerPath(HWND hwndExplorer)
    {
        if (!hwndExplorer || !IsWindow(hwndExplorer)) return L"";
        wchar_t cls[64] = {};
        if (!GetClassNameW(hwndExplorer, cls, ARRAYSIZE(cls)) || _wcsicmp(cls, L"CabinetWClass") != 0)
            return L"";

        IShellWindows* psw = nullptr;
        if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER | CLSCTX_INPROC_SERVER,
                                    IID_IShellWindows, reinterpret_cast<void**>(&psw))) || !psw)
            return L"";

        std::wstring result;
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
                        BSTR bUrl = nullptr;
                        if (SUCCEEDED(pwb->get_LocationURL(&bUrl)) && bUrl)
                        {
                            int n = WideCharToMultiByte(CP_UTF8, 0, bUrl, static_cast<int>(SysStringLen(bUrl)), nullptr, 0, nullptr, nullptr);
                            if (n > 0)
                            {
                                std::string u8(static_cast<size_t>(n), '\0');
                                WideCharToMultiByte(CP_UTF8, 0, bUrl, static_cast<int>(SysStringLen(bUrl)), u8.data(), n, nullptr, nullptr);
                                std::string p8 = ep_bookmarks::FileUrlToPath(u8);
                                int wn = MultiByteToWideChar(CP_UTF8, 0, p8.data(), static_cast<int>(p8.size()), nullptr, 0);
                                if (wn > 0)
                                {
                                    result.resize(static_cast<size_t>(wn));
                                    MultiByteToWideChar(CP_UTF8, 0, p8.data(), static_cast<int>(p8.size()), result.data(), wn);
                                }
                            }
                            SysFreeString(bUrl);
                        }
                    }
                    pwb->Release();
                }
                pDisp->Release();
            }
            if (!result.empty()) break;
        }
        psw->Release();
        return result;
    }

    // -------------------------------------------------------------------------
    // Core Raw NTFS MFT Scanner (FSCTL_ENUM_USN_DATA) + Fast Win32 Fallback
    // -------------------------------------------------------------------------
    bool ScanNtfsVolumeRawMft(wchar_t driveLetter, ep_mft_search::MftIndex& targetIdx, VolumeUsnCursor& outCursor)
    {
        wchar_t volPath[16] = {};
        swprintf_s(volPath, L"\\\\.\\%c:", driveLetter);
        HANDLE hVol = CreateFileW(volPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, OPEN_EXISTING, 0, nullptr);
        if (hVol == INVALID_HANDLE_VALUE)
            return false;

        USN_JOURNAL_DATA_V0 ujd = {};
        DWORD cb = 0;
        if (!DeviceIoControl(hVol, FSCTL_QUERY_USN_JOURNAL, nullptr, 0, &ujd, sizeof(ujd), &cb, nullptr))
        {
            CloseHandle(hVol);
            return false;
        }

        uint8_t volIdx = static_cast<uint8_t>(towupper(driveLetter) - L'A');
        outCursor.volumeIdx   = volIdx;
        outCursor.driveLetter = driveLetter;
        outCursor.journalId   = ujd.UsnJournalID;
        outCursor.nextUsn     = ujd.NextUsn;
        outCursor.rawMftOk    = true;

        MFT_ENUM_DATA_V0 med = {};
        med.StartFileReferenceNumber = 0;
        med.LowUsn = 0;
        med.HighUsn = ujd.NextUsn;

        std::vector<BYTE> buffer(64 * 1024);
        while (!g_mft.cancelScan.load())
        {
            DWORD bytesReturned = 0;
            if (!DeviceIoControl(hVol, FSCTL_ENUM_USN_DATA, &med, sizeof(med),
                                 buffer.data(), static_cast<DWORD>(buffer.size()), &bytesReturned, nullptr))
            {
                break;
            }
            if (bytesReturned <= sizeof(DWORDLONG)) break;

            DWORDLONG nextStartFrn = 0;
            memcpy(&nextStartFrn, buffer.data(), sizeof(DWORDLONG));
            med.StartFileReferenceNumber = nextStartFrn;

            DWORD offset = sizeof(DWORDLONG);
            while (offset + sizeof(USN_RECORD_V2) <= bytesReturned)
            {
                auto* rec = reinterpret_cast<const USN_RECORD_V2*>(buffer.data() + offset);
                if (rec->RecordLength == 0 || offset + rec->RecordLength > bytesReturned)
                    break;

                if (rec->MajorVersion == 2 && rec->FileNameLength > 0 &&
                    rec->FileNameOffset + rec->FileNameLength <= rec->RecordLength)
                {
                    const wchar_t* namePtr = reinterpret_cast<const wchar_t*>(
                        reinterpret_cast<const BYTE*>(rec) + rec->FileNameOffset);
                    size_t nameChars = rec->FileNameLength / sizeof(wchar_t);
                    std::wstring name(namePtr, nameChars);
                    targetIdx.AddOrUpdate(
                        volIdx,
                        rec->FileReferenceNumber,
                        rec->ParentFileReferenceNumber,
                        name,
                        rec->FileAttributes,
                        0,
                        0,
                        false);
                }
                offset += rec->RecordLength;
            }
        }

        CloseHandle(hVol);
        return true;
    }

    // Fast Win32 FindFirstFileExW fallback for non-elevated sessions (indexes User Profile + fixed roots)
    void ScanDirectoryTreeWin32(
        const std::wstring& rootDir,
        uint8_t volIdx,
        uint64_t parentFrn,
        ep_mft_search::MftIndex& targetIdx,
        uint64_t& nextSyntheticFrn,
        int depth,
        size_t maxEntries)
    {
        if (depth > 16 || g_mft.cancelScan.load() || targetIdx.RecordCount() >= maxEntries)
            return;

        std::wstring pattern = rootDir;
        if (!pattern.empty() && pattern.back() != L'\\') pattern.push_back(L'\\');
        pattern.push_back(L'*');

        WIN32_FIND_DATAW fd = {};
        HANDLE hFind = FindFirstFileExW(
            pattern.c_str(),
            FindExInfoBasic,
            &fd,
            FindExSearchNameMatch,
            nullptr,
            FIND_FIRST_EX_LARGE_FETCH);
        if (hFind == INVALID_HANDLE_VALUE) return;

        std::vector<std::pair<std::wstring, uint64_t>> subdirs;
        do
        {
            if (g_mft.cancelScan.load() || targetIdx.RecordCount() >= maxEntries) break;
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;

            // Skip reparse points (junctions/symlinks) to prevent directory cycles
            bool isReparse = (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
            bool isDir     = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;

            uint64_t myFrn = nextSyntheticFrn++;
            uint64_t fsize = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
            uint64_t mtime = (static_cast<uint64_t>(fd.ftLastWriteTime.dwHighDateTime) << 32) | fd.ftLastWriteTime.dwLowDateTime;

            targetIdx.AddOrUpdate(volIdx, myFrn, parentFrn, fd.cFileName, fd.dwFileAttributes, fsize, mtime, true);

            if (isDir && !isReparse)
            {
                // Skip giant noisy WinSxS / package caches in fallback mode so scanning stays <3s
                if (depth == 0 && (_wcsicmp(fd.cFileName, L"$Recycle.Bin") == 0 || _wcsicmp(fd.cFileName, L"System Volume Information") == 0))
                    continue;
                if (_wcsicmp(fd.cFileName, L"WinSxS") == 0 || _wcsicmp(fd.cFileName, L"node_modules") == 0 || _wcsicmp(fd.cFileName, L".git") == 0)
                    continue;

                std::wstring childPath = rootDir;
                if (!childPath.empty() && childPath.back() != L'\\') childPath.push_back(L'\\');
                childPath += fd.cFileName;
                subdirs.emplace_back(std::move(childPath), myFrn);
            }
        } while (FindNextFileW(hFind, &fd));
        FindClose(hFind);

        for (const auto& sd : subdirs)
        {
            if (g_mft.cancelScan.load() || targetIdx.RecordCount() >= maxEntries) break;
            ScanDirectoryTreeWin32(sd.first, volIdx, sd.second, targetIdx, nextSyntheticFrn, depth + 1, maxEntries);
        }
    }

    bool LoadCachedMftSnapshot(ep_mft_search::MftIndex& outIdx)
    {
        std::wstring path = GetMftCachePath();
        if (path.empty()) return false;
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER sz = {};
        if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 16 || sz.QuadPart > 256LL * 1024LL * 1024LL)
        {
            CloseHandle(h);
            return false;
        }
        std::vector<uint8_t> buf(static_cast<size_t>(sz.QuadPart));
        DWORD total = 0;
        while (total < static_cast<DWORD>(buf.size()))
        {
            DWORD chunk = 0;
            if (!ReadFile(h, buf.data() + total, static_cast<DWORD>(buf.size()) - total, &chunk, nullptr) || chunk == 0)
            {
                CloseHandle(h);
                return false;
            }
            total += chunk;
        }
        CloseHandle(h);
        return outIdx.DeserializeBinary(buf.data(), buf.size());
    }

    bool SaveCachedMftSnapshot(const ep_mft_search::MftIndex& idx)
    {
        std::wstring path = GetMftCachePath();
        if (path.empty()) return false;
        std::vector<uint8_t> buf;
        if (!idx.SerializeBinary(buf)) return false;
        HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD total = 0;
        while (total < static_cast<DWORD>(buf.size()))
        {
            DWORD chunk = 0;
            if (!WriteFile(h, buf.data() + total, static_cast<DWORD>(buf.size()) - total, &chunk, nullptr) || chunk == 0)
            {
                CloseHandle(h);
                return false;
            }
            total += chunk;
        }
        CloseHandle(h);
        return true;
    }

    // Incremental USN Journal poll for live file create/rename/delete updates
    void PollUsnJournalsOnce()
    {
        if (g_mft.indexing.load() || !g_mft.usedRawMft.load()) return;

        std::unique_lock<std::shared_mutex> lock(g_mft.indexLock);
        bool changed = false;
        std::vector<BYTE> buf(32 * 1024);

        for (auto& vol : g_mft.volumes)
        {
            if (!vol.rawMftOk) continue;
            wchar_t volPath[16] = {};
            swprintf_s(volPath, L"\\\\.\\%c:", vol.driveLetter);
            HANDLE hVol = CreateFileW(volPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      nullptr, OPEN_EXISTING, 0, nullptr);
            if (hVol == INVALID_HANDLE_VALUE) continue;

            READ_USN_JOURNAL_DATA_V0 rjd = {};
            rjd.StartUsn = vol.nextUsn;
            rjd.ReasonMask = USN_REASON_FILE_CREATE | USN_REASON_FILE_DELETE | USN_REASON_RENAME_NEW_NAME;
            rjd.UsnJournalID = vol.journalId;

            DWORD bytesRet = 0;
            if (DeviceIoControl(hVol, FSCTL_READ_USN_JOURNAL, &rjd, sizeof(rjd),
                                buf.data(), static_cast<DWORD>(buf.size()), &bytesRet, nullptr) &&
                bytesRet > sizeof(USN))
            {
                USN newNext = 0;
                memcpy(&newNext, buf.data(), sizeof(USN));
                vol.nextUsn = newNext;

                DWORD off = sizeof(USN);
                while (off + sizeof(USN_RECORD_V2) <= bytesRet)
                {
                    auto* rec = reinterpret_cast<const USN_RECORD_V2*>(buf.data() + off);
                    if (rec->RecordLength == 0 || off + rec->RecordLength > bytesRet) break;
                    if (rec->MajorVersion == 2 && rec->FileNameLength > 0 &&
                        rec->FileNameOffset + rec->FileNameLength <= rec->RecordLength)
                    {
                        if (rec->Reason & USN_REASON_FILE_DELETE)
                        {
                            g_mft.index.MarkDeleted(vol.volumeIdx, rec->FileReferenceNumber);
                            changed = true;
                        }
                        else
                        {
                            const wchar_t* namePtr = reinterpret_cast<const wchar_t*>(
                                reinterpret_cast<const BYTE*>(rec) + rec->FileNameOffset);
                            std::wstring nm(namePtr, rec->FileNameLength / sizeof(wchar_t));
                            g_mft.index.AddOrUpdate(vol.volumeIdx, rec->FileReferenceNumber, rec->ParentFileReferenceNumber,
                                                    nm, rec->FileAttributes, 0, 0, false);
                            changed = true;
                        }
                    }
                    off += rec->RecordLength;
                }
            }
            CloseHandle(hVol);
        }
        lock.unlock();

        if (changed && g_mft.hwndUi && IsWindowVisible(g_mft.hwndUi))
            PostMessageW(g_mft.hwndUi, kMsgMftIndexUpdated, 0, 0);
    }

    DWORD WINAPI IndexRebuildWorker(LPVOID param)
    {
        bool forceRescan = (param != nullptr);
        if (g_mft.indexing.exchange(true)) return 0;
        g_mft.cancelScan.store(false);

        auto t0 = std::chrono::steady_clock::now();

        ep_mft_search::MftIndex fresh;
        fresh.Reserve(262144);
        std::vector<VolumeUsnCursor> cursors;
        bool anyRawMft = false;
        bool loadedFromCache = false;

        // 1. Try direct raw NTFS MFT scan across all fixed NTFS drives (works instantaneously when elevated/Server)
        DWORD driveMask = GetLogicalDrives();
        std::vector<wchar_t> fixedDrives;
        for (int i = 0; i < 26; ++i)
        {
            if ((driveMask & (1u << i)) == 0) continue;
            wchar_t root[4] = { static_cast<wchar_t>(L'A' + i), L':', L'\\', L'\0' };
            if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
            fixedDrives.push_back(root[0]);

            wchar_t fsName[32] = {};
            if (GetVolumeInformationW(root, nullptr, 0, nullptr, nullptr, nullptr, fsName, ARRAYSIZE(fsName)) &&
                _wcsicmp(fsName, L"NTFS") == 0)
            {
                VolumeUsnCursor cur;
                if (ScanNtfsVolumeRawMft(root[0], fresh, cur))
                {
                    cursors.push_back(cur);
                    anyRawMft = true;
                }
            }
        }

        // 2. If non-elevated (raw \\.\X: denied), load existing elevated MFT cache if present (unless user forced fresh Win32 rescan)
        if (!anyRawMft && !forceRescan)
        {
            if (LoadCachedMftSnapshot(fresh) && fresh.AliveCount() > 0)
                loadedFromCache = true;
        }

        // 3. Otherwise perform fast Win32 FindFirstFileExW(LARGE_FETCH) scan across User Profile & fixed drives
        if (!anyRawMft && !loadedFromCache)
        {
            uint64_t nextFrn = 1000;
            constexpr size_t kFallbackCap = 350000;
            for (wchar_t drv : fixedDrives)
            {
                if (g_mft.cancelScan.load() || fresh.RecordCount() >= kFallbackCap) break;
                uint8_t volIdx = static_cast<uint8_t>(towupper(drv) - L'A');
                wchar_t root[4] = { drv, L':', L'\\', L'\0' };
                ScanDirectoryTreeWin32(root, volIdx, 5, fresh, nextFrn, 0, kFallbackCap);
            }
        }
        else if (anyRawMft)
        {
            SaveCachedMftSnapshot(fresh);
        }

        auto elapsedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        size_t count = fresh.AliveCount();

        {
            std::unique_lock<std::shared_mutex> lock(g_mft.indexLock);
            g_mft.index = std::move(fresh);
            g_mft.volumes = std::move(cursors);
        }
        g_mft.usedRawMft.store(anyRawMft);

        wchar_t summary[160] = {};
        if (anyRawMft)
            swprintf_s(summary, L"Raw NTFS MFT (%zu items in %.0f ms)", count, elapsedMs);
        else if (loadedFromCache)
            swprintf_s(summary, L"NTFS MFT Cache (%zu items in %.0f ms)", count, elapsedMs);
        else
            swprintf_s(summary, L"Fast Win32 Index (%zu items in %.0f ms) — click Elevate MFT for full NTFS", count, elapsedMs);

        g_mft.scanSummary = summary;
        g_mft.indexing.store(false);

        if (g_mft.hwndUi && IsWindow(g_mft.hwndUi))
            PostMessageW(g_mft.hwndUi, kMsgMftIndexUpdated, 0, 0);
        return 0;
    }

    void StartIndexRebuildAsync(bool forceRescan)
    {
        if (g_mft.indexing.load()) return;
        HANDLE h = CreateThread(nullptr, 0, IndexRebuildWorker, forceRescan ? reinterpret_cast<LPVOID>(1) : nullptr, 0, nullptr);
        if (h) CloseHandle(h);
    }

    // -------------------------------------------------------------------------
    // Search Execution & Virtual ListView Display
    // -------------------------------------------------------------------------
    void RunSearchAndRefreshUi()
    {
        if (!g_mft.hwndUi || !g_mft.hwndList || !g_mft.hwndEdit) return;

        wchar_t qBuf[512] = {};
        GetWindowTextW(g_mft.hwndEdit, qBuf, ARRAYSIZE(qBuf));
        std::wstring fullQuery = g_mft.quickFilterPrefix;
        if (!fullQuery.empty() && qBuf[0]) fullQuery.push_back(L' ');
        fullQuery += qBuf;

        std::wstring activeScope = g_mft.useScope ? g_mft.scopeDir : L"";
        auto parsed = ep_mft_search::ParseSearchQuery(fullQuery, activeScope);

        auto t0 = std::chrono::steady_clock::now();
        size_t totalAlive = 0;
        {
            std::shared_lock<std::shared_mutex> lock(g_mft.indexLock);
            totalAlive = g_mft.index.AliveCount();
            g_mft.index.Search(parsed, g_mft.hits, 2000);
        }
        g_mft.lastQueryMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

        ListView_SetItemCountEx(g_mft.hwndList, static_cast<int>(g_mft.hits.size()), LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
        InvalidateRect(g_mft.hwndList, nullptr, FALSE);

        if (g_mft.hwndStatus)
        {
            wchar_t st[256] = {};
            if (g_mft.indexing.load())
            {
                swprintf_s(st, L"Indexing local NTFS volumes... (%zu hits so far)", g_mft.hits.size());
            }
            else
            {
                swprintf_s(st, L"%zu result(s) from %zu indexed items in %.1f ms  |  %s",
                           g_mft.hits.size(), totalAlive, g_mft.lastQueryMs, g_mft.scanSummary.c_str());
            }
            SetWindowTextW(g_mft.hwndStatus, st);
        }
    }

    bool GetSelectedHitPath(std::wstring& outFullPath, std::wstring* outName = nullptr, bool* outIsDir = nullptr)
    {
        if (!g_mft.hwndList) return false;
        int sel = ListView_GetNextItem(g_mft.hwndList, -1, LVNI_SELECTED);
        if (sel < 0 || static_cast<size_t>(sel) >= g_mft.hits.size()) return false;
        uint32_t recIdx = g_mft.hits[static_cast<size_t>(sel)].recordIndex;

        std::shared_lock<std::shared_mutex> lock(g_mft.indexLock);
        if (recIdx >= g_mft.index.RecordCount()) return false;
        outFullPath = g_mft.index.ResolveFullPath(recIdx);
        if (outName) *outName = g_mft.index.GetName(recIdx);
        if (outIsDir) *outIsDir = (g_mft.index.GetRecord(recIdx).attributes & ep_mft_search::kAttrDirectory) != 0;
        return !outFullPath.empty();
    }

    void ExecuteHitAction(UINT cmd)
    {
        std::wstring fullPath, name;
        bool isDir = false;
        if (!GetSelectedHitPath(fullPath, &name, &isDir)) return;

        switch (cmd)
        {
        case kCtxOpen:
            ShellExecuteW(g_mft.hwndUi, L"open", fullPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            ShowWindow(g_mft.hwndUi, SW_HIDE);
            break;
        case kCtxOpenFolder:
        {
            std::wstring param = L"/select,\"" + fullPath + L"\"";
            ShellExecuteW(g_mft.hwndUi, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOWNORMAL);
            ShowWindow(g_mft.hwndUi, SW_HIDE);
            break;
        }
        case kCtxRunAdmin:
            ShellExecuteW(g_mft.hwndUi, L"runas", fullPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            ShowWindow(g_mft.hwndUi, SW_HIDE);
            break;
        case kCtxCopyPath:
            CopyToClipboard(g_mft.hwndUi, fullPath);
            break;
        case kCtxCopyName:
            CopyToClipboard(g_mft.hwndUi, name);
            break;
        case kCtxProperties:
        {
            SHELLEXECUTEINFOW sei = { sizeof(sei) };
            sei.hwnd = g_mft.hwndUi;
            sei.lpVerb = L"properties";
            sei.lpFile = fullPath.c_str();
            sei.fMask = SEE_MASK_INVOKEIDLIST;
            ShellExecuteExW(&sei);
            break;
        }
        case kCtxDelete:
        {
            std::wstring from = fullPath;
            from.push_back(L'\0');
            from.push_back(L'\0');
            SHFILEOPSTRUCTW op = {};
            op.hwnd = g_mft.hwndUi;
            op.wFunc = FO_DELETE;
            op.pFrom = from.c_str();
            op.fFlags = FOF_ALLOWUNDO;
            if (SHFileOperationW(&op) == 0)
                StartIndexRebuildAsync(false);
            break;
        }
        }
    }

    void UpdateScopeButtonText()
    {
        if (!g_mft.hwndBtnScope) return;
        if (g_mft.useScope && !g_mft.scopeDir.empty())
            SetWindowTextW(g_mft.hwndBtnScope, L"Scope: Folder");
        else
            SetWindowTextW(g_mft.hwndBtnScope, L"Scope: All Drives");
    }

    void LayoutMftWindow(HWND hwnd)
    {
        RECT rc = {};
        GetClientRect(hwnd, &rc);
        int cw = rc.right - rc.left;
        int ch = rc.bottom - rc.top;
        UINT dpi = GetDpiSafe(hwnd);
        int pad = ScaleDip(10, dpi);
        int editH = ScaleDip(30, dpi);
        int barH  = ScaleDip(26, dpi);
        int statH = ScaleDip(22, dpi);

        if (g_mft.hwndEdit)
            MoveWindow(g_mft.hwndEdit, pad, pad, cw - pad * 2, editH, TRUE);

        int by = pad + editH + ScaleDip(6, dpi);
        int bx = pad;
        auto placeBtn = [&](int id, int wDip)
        {
            HWND h = GetDlgItem(hwnd, id);
            int w = ScaleDip(wDip, dpi);
            if (h) MoveWindow(h, bx, by, w, barH, TRUE);
            bx += w + ScaleDip(4, dpi);
        };
        placeBtn(kIdBtnAll,     44);
        placeBtn(kIdBtnFiles,   48);
        placeBtn(kIdBtnFolders, 60);
        placeBtn(kIdBtnDocs,    48);
        placeBtn(kIdBtnImages,  58);
        placeBtn(kIdBtnCode,    48);
        placeBtn(kIdBtnScope,   112);

        int rBtnW = ScaleDip(92, dpi);
        int eBtnW = ScaleDip(96, dpi);
        if (HWND hEl = GetDlgItem(hwnd, kIdBtnElevate))
            MoveWindow(hEl, cw - pad - eBtnW, by, eBtnW, barH, TRUE);
        if (HWND hRb = GetDlgItem(hwnd, kIdBtnRebuild))
            MoveWindow(hRb, cw - pad - eBtnW - ScaleDip(4, dpi) - rBtnW, by, rBtnW, barH, TRUE);

        int ly = by + barH + ScaleDip(8, dpi);
        int lh = (std::max)(ScaleDip(100, dpi), ch - ly - statH - pad);
        if (g_mft.hwndList)
        {
            MoveWindow(g_mft.hwndList, pad, ly, cw - pad * 2, lh, TRUE);
            int lw = cw - pad * 2 - ScaleDip(24, dpi);
            ListView_SetColumnWidth(g_mft.hwndList, 0, (lw * 30) / 100);
            ListView_SetColumnWidth(g_mft.hwndList, 1, (lw * 46) / 100);
            ListView_SetColumnWidth(g_mft.hwndList, 2, (lw * 10) / 100);
            ListView_SetColumnWidth(g_mft.hwndList, 3, (lw * 14) / 100);
        }

        if (g_mft.hwndStatus)
            MoveWindow(g_mft.hwndStatus, pad, ch - statH - ScaleDip(4, dpi), cw - pad * 2, statH, TRUE);
    }

    LRESULT CALLBACK SearchEditSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
    {
        if (msg == WM_KEYDOWN)
        {
            if (wp == VK_ESCAPE)
            {
                ShowWindow(GetParent(hwnd), SW_HIDE);
                return 0;
            }
            if (wp == VK_DOWN && g_mft.hwndList)
            {
                SetFocus(g_mft.hwndList);
                if (!g_mft.hits.empty())
                    ListView_SetItemState(g_mft.hwndList, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                return 0;
            }
            if (wp == VK_RETURN && !g_mft.hits.empty())
            {
                if (ListView_GetNextItem(g_mft.hwndList, -1, LVNI_SELECTED) < 0)
                    ListView_SetItemState(g_mft.hwndList, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                bool ctrl  = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                bool shift = (GetKeyState(VK_SHIFT)   & 0x8000) != 0;
                if (ctrl && shift) ExecuteHitAction(kCtxRunAdmin);
                else if (ctrl)     ExecuteHitAction(kCtxOpenFolder);
                else               ExecuteHitAction(kCtxOpen);
                return 0;
            }
        }
        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    void ApplyThemeToMftUi(HWND hwnd)
    {
        g_mft.darkMode = QuerySystemDarkApps();
        BOOL dark = g_mft.darkMode ? TRUE : FALSE;
        DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));

        if (g_mft.hBgBrush)   { DeleteObject(g_mft.hBgBrush);   g_mft.hBgBrush = nullptr; }
        if (g_mft.hEditBrush) { DeleteObject(g_mft.hEditBrush); g_mft.hEditBrush = nullptr; }

        COLORREF bg   = g_mft.darkMode ? RGB(28, 30, 34) : RGB(246, 248, 250);
        COLORREF edBg = g_mft.darkMode ? RGB(18, 20, 24) : RGB(255, 255, 255);
        COLORREF fg   = g_mft.darkMode ? RGB(240, 244, 248) : RGB(24, 26, 30);

        g_mft.hBgBrush   = CreateSolidBrush(bg);
        g_mft.hEditBrush = CreateSolidBrush(edBg);

        if (g_mft.hwndList)
        {
            ListView_SetBkColor(g_mft.hwndList, edBg);
            ListView_SetTextBkColor(g_mft.hwndList, edBg);
            ListView_SetTextColor(g_mft.hwndList, fg);
        }
        InvalidateRect(hwnd, nullptr, TRUE);
    }

    LRESULT CALLBACK MftSearchWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        switch (msg)
        {
        case WM_CREATE:
        {
            INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES };
            InitCommonControlsEx(&icc);

            UINT dpi = GetDpiSafe(hwnd);
            g_mft.hFontUi     = CreateFontW(-MulDiv(9,  static_cast<int>(dpi), 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
            g_mft.hFontSearch = CreateFontW(-MulDiv(11, static_cast<int>(dpi), 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

            g_mft.hwndEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                             WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | WS_TABSTOP,
                                             0, 0, 100, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdSearchEdit)),
                                             GetModuleHandleW(nullptr), nullptr);
            SendMessageW(g_mft.hwndEdit, WM_SETFONT, reinterpret_cast<WPARAM>(g_mft.hFontSearch), TRUE);
            SendMessageW(g_mft.hwndEdit, EM_SETCUEBANNER, TRUE,
                         reinterpret_cast<LPARAM>(L"Instant NTFS MFT Search  (e.g. *.cpp  |  ext:png;jpg  |  folder:  |  size:>10mb  |  !temp)"));
            SetWindowSubclass(g_mft.hwndEdit, SearchEditSubclassProc, 1, 0);

            auto mkBtn = [&](int id, const wchar_t* text) -> HWND
            {
                HWND h = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                         0, 0, 60, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                         GetModuleHandleW(nullptr), nullptr);
                if (h) SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(g_mft.hFontUi), TRUE);
                return h;
            };
            mkBtn(kIdBtnAll,     L"All");
            mkBtn(kIdBtnFiles,   L"Files");
            mkBtn(kIdBtnFolders, L"Folders");
            mkBtn(kIdBtnDocs,    L"Docs");
            mkBtn(kIdBtnImages,  L"Images");
            mkBtn(kIdBtnCode,    L"Code");
            g_mft.hwndBtnScope   = mkBtn(kIdBtnScope,   L"Scope: All Drives");
            mkBtn(kIdBtnRebuild, L"Rebuild MFT");
            g_mft.hwndBtnElevate = mkBtn(kIdBtnElevate, L"Elevate MFT");

            g_mft.hwndList = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                                             WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_OWNERDATA | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP,
                                             0, 0, 100, 100, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdListView)),
                                             GetModuleHandleW(nullptr), nullptr);
            ListView_SetExtendedListViewStyle(g_mft.hwndList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
            SendMessageW(g_mft.hwndList, WM_SETFONT, reinterpret_cast<WPARAM>(g_mft.hFontUi), TRUE);

            LVCOLUMNW col = {};
            col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
            const wchar_t* cols[4] = { L"Name", L"Path", L"Size", L"Date Modified" };
            int fmts[4] = { LVCFMT_LEFT, LVCFMT_LEFT, LVCFMT_RIGHT, LVCFMT_LEFT };
            for (int c = 0; c < 4; ++c)
            {
                col.pszText = const_cast<LPWSTR>(cols[c]);
                col.cx = 160;
                col.fmt = fmts[c];
                ListView_InsertColumn(g_mft.hwndList, c, &col);
            }

            g_mft.hwndStatus = CreateWindowExW(0, L"STATIC", L"Initializing local NTFS MFT index...",
                                               WS_CHILD | WS_VISIBLE | SS_LEFTNOWORDWRAP,
                                               0, 0, 100, 22, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdStatusText)),
                                               GetModuleHandleW(nullptr), nullptr);
            SendMessageW(g_mft.hwndStatus, WM_SETFONT, reinterpret_cast<WPARAM>(g_mft.hFontUi), TRUE);

            ApplyThemeToMftUi(hwnd);
            LayoutMftWindow(hwnd);
            return 0;
        }
        case WM_SIZE:
            LayoutMftWindow(hwnd);
            return 0;

        case WM_ERASEBKGND:
        {
            RECT rc = {};
            GetClientRect(hwnd, &rc);
            FillRect(reinterpret_cast<HDC>(wp), &rc, g_mft.hBgBrush ? g_mft.hBgBrush : reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1));
            return 1;
        }

        case WM_CTLCOLORSTATIC:
        {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, g_mft.darkMode ? RGB(200, 208, 218) : RGB(40, 44, 52));
            return reinterpret_cast<LRESULT>(g_mft.hBgBrush);
        }

        case WM_CTLCOLOREDIT:
        {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetBkColor(hdc, g_mft.darkMode ? RGB(18, 20, 24) : RGB(255, 255, 255));
            SetTextColor(hdc, g_mft.darkMode ? RGB(244, 248, 252) : RGB(20, 22, 26));
            return reinterpret_cast<LRESULT>(g_mft.hEditBrush);
        }

        case WM_TIMER:
            if (wp == kTimerSearchDebounce)
            {
                KillTimer(hwnd, kTimerSearchDebounce);
                RunSearchAndRefreshUi();
                return 0;
            }
            break;

        case kMsgMftIndexUpdated:
            RunSearchAndRefreshUi();
            return 0;

        case WM_COMMAND:
        {
            int id = LOWORD(wp);
            int code = HIWORD(wp);
            if (id == kIdSearchEdit && code == EN_CHANGE)
            {
                SetTimer(hwnd, kTimerSearchDebounce, 35, nullptr);
                return 0;
            }
            if (code == BN_CLICKED)
            {
                switch (id)
                {
                case kIdBtnAll:     g_mft.quickFilterPrefix.clear(); break;
                case kIdBtnFiles:   g_mft.quickFilterPrefix = L"file:"; break;
                case kIdBtnFolders: g_mft.quickFilterPrefix = L"folder:"; break;
                case kIdBtnDocs:    g_mft.quickFilterPrefix = L"ext:pdf;doc;docx;xls;xlsx;ppt;pptx;txt;md;rtf;csv"; break;
                case kIdBtnImages:  g_mft.quickFilterPrefix = L"ext:png;jpg;jpeg;gif;bmp;webp;svg;ico;psd"; break;
                case kIdBtnCode:    g_mft.quickFilterPrefix = L"ext:c;cc;cpp;h;hpp;cs;py;js;ts;rs;go;java;json;xml;reg"; break;
                case kIdBtnScope:
                    g_mft.useScope = !g_mft.useScope;
                    UpdateScopeButtonText();
                    break;
                case kIdBtnRebuild:
                    StartIndexRebuildAsync(true);
                    return 0;
                case kIdBtnElevate:
                {
                    wchar_t dllPath[MAX_PATH] = {};
                    if (GetModuleFileNameW(GetModuleHandleW(L"ExplorerPatcher.amd64.dll"), dllPath, MAX_PATH) == 0)
                        GetModuleFileNameW(GetModuleHandleW(L"ExplorerPatcher.arm64.dll"), dllPath, MAX_PATH);
                    if (dllPath[0])
                    {
                        std::wstring args = L"\"" + std::wstring(dllPath) + L"\",ZZMftBuildCache";
                        ShellExecuteW(hwnd, L"runas", L"rundll32.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
                    }
                    return 0;
                }
                }
                RunSearchAndRefreshUi();
                SetFocus(g_mft.hwndEdit);
                return 0;
            }
            break;
        }

        case WM_NOTIFY:
        {
            auto* hdr = reinterpret_cast<NMHDR*>(lp);
            if (!hdr || hdr->idFrom != kIdListView) break;

            if (hdr->code == LVN_GETDISPINFOW)
            {
                auto* di = reinterpret_cast<NMLVDISPINFOW*>(lp);
                size_t row = static_cast<size_t>(di->item.iItem);
                if (row < g_mft.hits.size() && (di->item.mask & LVIF_TEXT))
                {
                    uint32_t recIdx = g_mft.hits[row].recordIndex;
                    std::wstring text;
                    {
                        std::shared_lock<std::shared_mutex> lock(g_mft.indexLock);
                        if (recIdx < g_mft.index.RecordCount())
                        {
                            const auto& rec = g_mft.index.GetRecord(recIdx);
                            if (di->item.iSubItem == 0)
                            {
                                text = g_mft.index.GetName(recIdx);
                            }
                            else if (di->item.iSubItem == 1)
                            {
                                text = g_mft.index.ResolveParentPath(recIdx);
                            }
                            else if (di->item.iSubItem == 2 || di->item.iSubItem == 3)
                            {
                                bool isDir = (rec.attributes & ep_mft_search::kAttrDirectory) != 0;
                                uint64_t fsz = rec.fileSize;
                                uint64_t mt  = rec.modifiedTime;
                                bool hasMeta = (rec.flags & 2u) != 0;
                                std::wstring fp;
                                if (!hasMeta) fp = g_mft.index.ResolveFullPath(recIdx);
                                lock.unlock();

                                if (!hasMeta && !fp.empty())
                                {
                                    WIN32_FILE_ATTRIBUTE_DATA fad = {};
                                    if (GetFileAttributesExW(fp.c_str(), GetFileExInfoStandard, &fad))
                                    {
                                        fsz = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
                                        mt  = (static_cast<uint64_t>(fad.ftLastWriteTime.dwHighDateTime) << 32) | fad.ftLastWriteTime.dwLowDateTime;
                                        std::unique_lock<std::shared_mutex> wlock(g_mft.indexLock);
                                        if (recIdx < g_mft.index.RecordCount())
                                        {
                                            auto& mrec = g_mft.index.GetRecordMutable(recIdx);
                                            mrec.fileSize = fsz;
                                            mrec.modifiedTime = mt;
                                            mrec.flags |= 2u;
                                        }
                                    }
                                }

                                if (di->item.iSubItem == 2)
                                    text = isDir ? L"<DIR>" : FormatSizeHuman(fsz);
                                else
                                    text = FormatFileTimeLocal(mt);
                            }
                        }
                    }
                    wcsncpy_s(di->item.pszText, di->item.cchTextMax, text.c_str(), _TRUNCATE);
                }
                return 0;
            }
            if (hdr->code == NM_DBLCLK)
            {
                ExecuteHitAction(kCtxOpen);
                return 0;
            }
            if (hdr->code == NM_RCLICK)
            {
                POINT pt = {};
                GetCursorPos(&pt);
                HMENU hMenu = CreatePopupMenu();
                AppendMenuW(hMenu, MF_STRING, kCtxOpen,       L"Open\tEnter");
                AppendMenuW(hMenu, MF_STRING, kCtxOpenFolder, L"Open Containing Folder\tCtrl+Enter");
                AppendMenuW(hMenu, MF_STRING, kCtxRunAdmin,   L"Run as Administrator\tCtrl+Shift+Enter");
                AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
                AppendMenuW(hMenu, MF_STRING, kCtxCopyPath,   L"Copy Full Path\tCtrl+C");
                AppendMenuW(hMenu, MF_STRING, kCtxCopyName,   L"Copy Filename");
                AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
                AppendMenuW(hMenu, MF_STRING, kCtxProperties, L"Properties\tAlt+Enter");
                AppendMenuW(hMenu, MF_STRING, kCtxDelete,     L"Delete to Recycle Bin\tDel");
                UINT cmd = TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, 0, hwnd, nullptr);
                DestroyMenu(hMenu);
                if (cmd) ExecuteHitAction(cmd);
                return 0;
            }
            if (hdr->code == LVN_KEYDOWN)
            {
                auto* kd = reinterpret_cast<NMLVKEYDOWN*>(lp);
                bool ctrl  = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                bool shift = (GetKeyState(VK_SHIFT)   & 0x8000) != 0;
                bool alt   = (GetKeyState(VK_MENU)    & 0x8000) != 0;
                if (kd->wVKey == VK_ESCAPE) ShowWindow(hwnd, SW_HIDE);
                else if (kd->wVKey == VK_RETURN) ExecuteHitAction((ctrl && shift) ? kCtxRunAdmin : (alt ? kCtxProperties : (ctrl ? kCtxOpenFolder : kCtxOpen)));
                else if (kd->wVKey == 'C' && ctrl) ExecuteHitAction(kCtxCopyPath);
                else if (kd->wVKey == VK_DELETE) ExecuteHitAction(kCtxDelete);
                return 0;
            }
            break;
        }

        case WM_CLOSE:
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    void ShowMftSearchWindowOnUiThread(const std::wstring& scopeDir, const std::wstring& initialQuery)
    {
        if (!g_mft.hwndUi || !IsWindow(g_mft.hwndUi))
        {
            UINT dpi = GetDpiSafe(nullptr);
            int w = ScaleDip(940, dpi);
            int h = ScaleDip(580, dpi);
            int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
            int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

            g_mft.hwndUi = CreateWindowExW(
                WS_EX_APPWINDOW,
                kMftWndClass,
                L"Explorer Patcher Extended — Instant Local NTFS MFT Search",
                WS_OVERLAPPEDWINDOW,
                x, y, w, h, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        }
        if (!g_mft.hwndUi) return;

        g_mft.scopeDir = scopeDir;
        g_mft.useScope = !scopeDir.empty();
        UpdateScopeButtonText();

        if (!initialQuery.empty() && g_mft.hwndEdit)
            SetWindowTextW(g_mft.hwndEdit, initialQuery.c_str());

        if (g_mft.index.AliveCount() == 0 && !g_mft.indexing.load())
            StartIndexRebuildAsync(false);

        ApplyThemeToMftUi(g_mft.hwndUi);
        ShowWindow(g_mft.hwndUi, SW_SHOWNORMAL);
        SetForegroundWindow(g_mft.hwndUi);
        if (g_mft.hwndEdit)
        {
            SetFocus(g_mft.hwndEdit);
            SendMessageW(g_mft.hwndEdit, EM_SETSEL, 0, -1);
        }
        RunSearchAndRefreshUi();
    }

    // -------------------------------------------------------------------------
    // Global & Explorer Search Replacement Keyboard Hook
    // -------------------------------------------------------------------------
    bool IsExplorerWindow(HWND hwnd)
    {
        if (!hwnd || !IsWindow(hwnd)) return false;
        wchar_t cls[64] = {};
        return GetClassNameW(hwnd, cls, ARRAYSIZE(cls)) > 0 && _wcsicmp(cls, L"CabinetWClass") == 0;
    }

    LRESULT CALLBACK MftKeyboardHookProc(int nCode, WPARAM wp, LPARAM lp)
    {
        DWORD mode = g_mft.mode.load();
        if (nCode == HC_ACTION && (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) && mode != EP_MFT_SEARCH_DISABLED)
        {
            auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
            if (kb && (kb->flags & LLKHF_INJECTED) == 0)
            {
                bool ctrl  = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                bool alt   = (GetAsyncKeyState(VK_MENU)    & 0x8000) != 0;
                bool shift = (GetAsyncKeyState(VK_SHIFT)   & 0x8000) != 0;
                bool win   = ((GetAsyncKeyState(VK_LWIN) & 0x8000) != 0) || ((GetAsyncKeyState(VK_RWIN) & 0x8000) != 0);

                // Mode 2: Global Windows Search Replacement (Win+S / Win+Q)
                if (mode == EP_MFT_SEARCH_GLOBAL && win && !ctrl && !alt && !shift &&
                    (kb->vkCode == 'S' || kb->vkCode == 'Q'))
                {
                    if (g_mft.hwndCoord)
                        PostMessageW(g_mft.hwndCoord, kMsgMftTriggerFromHook, 0, 0); // All drives
                    return 1;
                }

                // Mode 1 & 2: File Explorer Search Replacement (Ctrl+F, Ctrl+E, F3 inside CabinetWClass)
                if (!win && !alt && !shift)
                {
                    bool isExpSearchKey = (ctrl && (kb->vkCode == 'F' || kb->vkCode == 'E')) || (!ctrl && kb->vkCode == VK_F3);
                    if (isExpSearchKey)
                    {
                        HWND hFg = GetForegroundWindow();
                        if (IsExplorerWindow(hFg))
                        {
                            if (g_mft.hwndCoord)
                                PostMessageW(g_mft.hwndCoord, kMsgMftTriggerFromHook, 1, reinterpret_cast<LPARAM>(hFg));
                            return 1;
                        }
                    }
                }
            }
        }
        return CallNextHookEx(g_mft.hKeyHook, nCode, wp, lp);
    }

    void ReloadMftSettingsOnUiThread()
    {
        DWORD mode = ReadRegDword(HKEY_CURRENT_USER, kRegEpKey, kValMftMode, EP_MFT_SEARCH_DISABLED);
        DWORD hk   = ReadRegDword(HKEY_CURRENT_USER, kRegEpKey, kValMftHotkey, 1);
        g_mft.mode.store(mode);
        g_mft.enableHotkey.store(hk);

        if (g_mft.hwndCoord)
        {
            if (g_mft.hotkeyRegistered)
            {
                UnregisterHotKey(g_mft.hwndCoord, kHotkeyMftId);
                g_mft.hotkeyRegistered = false;
            }
            if (mode != EP_MFT_SEARCH_DISABLED && hk != 0)
            {
                if (RegisterHotKey(g_mft.hwndCoord, kHotkeyMftId, MOD_WIN | MOD_ALT | MOD_NOREPEAT, 'F'))
                    g_mft.hotkeyRegistered = true;
            }
        }

        if (mode != EP_MFT_SEARCH_DISABLED && g_mft.index.AliveCount() == 0 && !g_mft.indexing.load())
            StartIndexRebuildAsync(false);
    }

    LRESULT CALLBACK MftCoordinatorWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        switch (msg)
        {
        case WM_CREATE:
            SetTimer(hwnd, kTimerUsnPollId, 2500, nullptr);
            return 0;
        case WM_TIMER:
            if (wp == kTimerUsnPollId) PollUsnJournalsOnce();
            return 0;
        case WM_HOTKEY:
            if (wp == kHotkeyMftId)
            {
                HWND hFg = GetForegroundWindow();
                std::wstring scope = IsExplorerWindow(hFg) ? QueryForegroundExplorerPath(hFg) : L"";
                ShowMftSearchWindowOnUiThread(scope, L"");
            }
            return 0;
        case kMsgMftReload:
            ReloadMftSettingsOnUiThread();
            return 0;
        case kMsgMftOpen:
        {
            auto* req = reinterpret_cast<OpenRequest*>(lp);
            if (req)
            {
                ShowMftSearchWindowOnUiThread(req->scopeDir, req->initialQuery);
                delete req;
            }
            else
            {
                ShowMftSearchWindowOnUiThread(L"", L"");
            }
            return 0;
        }
        case kMsgMftTriggerFromHook:
        {
            std::wstring scope;
            if (wp == 1 && lp != 0)
                scope = QueryForegroundExplorerPath(reinterpret_cast<HWND>(lp));
            ShowMftSearchWindowOnUiThread(scope, L"");
            return 0;
        }
        case WM_COPYDATA:
        {
            auto* cds = reinterpret_cast<const COPYDATASTRUCT*>(lp);
            if (cds && cds->dwData == 0x4D465453u && cds->lpData && cds->cbData >= sizeof(wchar_t))
            {
                std::wstring payload(reinterpret_cast<const wchar_t*>(cds->lpData), cds->cbData / sizeof(wchar_t));
                while (!payload.empty() && payload.back() == L'\0') payload.pop_back();
                size_t sep = payload.find(L'\n');
                std::wstring scope = (sep == std::wstring::npos) ? payload : payload.substr(0, sep);
                std::wstring query = (sep == std::wstring::npos) ? L"" : payload.substr(sep + 1);
                ShowMftSearchWindowOnUiThread(scope, query);
                return TRUE;
            }
            if (cds && cds->dwData == 0x4D465452u) // Cache rebuilt notification from elevated helper
            {
                StartIndexRebuildAsync(false);
                return TRUE;
            }
            return 0;
        }
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    DWORD WINAPI MftSearchThreadProc(LPVOID)
    {
        Sleep(2500);
        HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

        WNDCLASSEXW wc = { sizeof(wc) };
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = MftSearchWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        wc.lpszClassName = kMftWndClass;
        RegisterClassExW(&wc);

        WNDCLASSEXW wcCoord = { sizeof(wcCoord) };
        wcCoord.lpfnWndProc = MftCoordinatorWndProc;
        wcCoord.hInstance = GetModuleHandleW(nullptr);
        wcCoord.lpszClassName = kMftCoordClass;
        RegisterClassExW(&wcCoord);

        g_mft.hwndCoord = CreateWindowExW(0, kMftCoordClass, L"", 0, 0, 0, 0, 0,
                                          HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);

        ReloadMftSettingsOnUiThread();
        g_mft.hKeyHook = SetWindowsHookExW(WH_KEYBOARD_LL, MftKeyboardHookProc, GetModuleHandleW(nullptr), 0);

        if (g_mft.hwndCoord)
        {
            MSG msg = {};
            while (GetMessageW(&msg, nullptr, 0, 0) > 0)
            {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }

        if (g_mft.hKeyHook) { UnhookWindowsHookEx(g_mft.hKeyHook); g_mft.hKeyHook = nullptr; }
        if (SUCCEEDED(hrCo)) CoUninitialize();
        return 0;
    }
} // namespace

// -----------------------------------------------------------------------------
// Public C Exports
// -----------------------------------------------------------------------------
extern "C" void MftSearch_Start(void)
{
    if (InterlockedCompareExchange(&g_mftStarted, 1, 0) != 0)
        return;

    HANDLE h = CreateThread(nullptr, 0, MftSearchThreadProc, nullptr, 0, nullptr);
    if (h) CloseHandle(h);
}

extern "C" void MftSearch_ReloadSettings(void)
{
    if (g_mft.hwndCoord && IsWindow(g_mft.hwndCoord))
    {
        PostMessageW(g_mft.hwndCoord, kMsgMftReload, 0, 0);
        return;
    }
    HWND hTarget = FindWindowExW(HWND_MESSAGE, nullptr, kMftCoordClass, nullptr);
    if (hTarget) PostMessageW(hTarget, kMsgMftReload, 0, 0);
}

extern "C" void MftSearch_Open(const wchar_t* scopeDir, const wchar_t* initialQuery)
{
    std::wstring s = scopeDir ? scopeDir : L"";
    std::wstring q = initialQuery ? initialQuery : L"";

    if (g_mft.hwndCoord && IsWindow(g_mft.hwndCoord))
    {
        auto* req = new OpenRequest{ std::move(s), std::move(q) };
        PostMessageW(g_mft.hwndCoord, kMsgMftOpen, 0, reinterpret_cast<LPARAM>(req));
        return;
    }

    // Cross-process open (e.g. from rundll32 / ep_gui)
    HWND hTarget = FindWindowExW(HWND_MESSAGE, nullptr, kMftCoordClass, nullptr);
    if (hTarget)
    {
        std::wstring payload = s + L"\n" + q;
        COPYDATASTRUCT cds = {};
        cds.dwData = 0x4D465453u;
        cds.cbData = static_cast<DWORD>((payload.size() + 1) * sizeof(wchar_t));
        cds.lpData = const_cast<wchar_t*>(payload.c_str());
        SendMessageW(hTarget, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds));
    }
}

extern "C" void MftSearch_BuildElevatedMftCache(HWND hwndOwner)
{
    // Scan raw NTFS MFT across all fixed NTFS drives (when elevated) and persist compact snapshot cache
    ep_mft_search::MftIndex fresh;
    fresh.Reserve(262144);
    DWORD driveMask = GetLogicalDrives();
    int rawCount = 0;

    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 26; ++i)
    {
        if ((driveMask & (1u << i)) == 0) continue;
        wchar_t root[4] = { static_cast<wchar_t>(L'A' + i), L':', L'\\', L'\0' };
        if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
        wchar_t fsName[32] = {};
        if (GetVolumeInformationW(root, nullptr, 0, nullptr, nullptr, nullptr, fsName, ARRAYSIZE(fsName)) &&
            _wcsicmp(fsName, L"NTFS") == 0)
        {
            VolumeUsnCursor cur;
            if (ScanNtfsVolumeRawMft(root[0], fresh, cur))
                ++rawCount;
        }
    }
    auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    if (rawCount > 0 && SaveCachedMftSnapshot(fresh))
    {
        // Notify live explorer.exe MFT coordinator to hot-load the fresh raw NTFS MFT cache
        HWND hTarget = FindWindowExW(HWND_MESSAGE, nullptr, kMftCoordClass, nullptr);
        if (hTarget)
        {
            COPYDATASTRUCT cds = {};
            cds.dwData = 0x4D465452u;
            SendMessageW(hTarget, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds));
        }
        wchar_t msg[256] = {};
        swprintf_s(msg, L"Indexed %zu NTFS MFT entries across %d volume(s) in %.0f ms and updated the live MFT Search cache.",
                   fresh.AliveCount(), rawCount, ms);
        MessageBoxW(hwndOwner, msg, L"Explorer Patcher Extended — Raw NTFS MFT Cache", MB_OK | MB_ICONINFORMATION);
    }
    else
    {
        MessageBoxW(hwndOwner,
                    L"Raw NTFS MFT enumeration requires Administrator privileges (SeManageVolumePrivilege).\n\n"
                    L"Re-run this action with elevation, or use the automatic Fast Win32 index mode.",
                    L"Explorer Patcher Extended — Raw NTFS MFT Cache",
                    MB_OK | MB_ICONWARNING);
    }
}

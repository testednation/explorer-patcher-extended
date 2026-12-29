# Explorer Patcher Extended

![Explorer Patcher Extended — Clover-Style Chrome Tabs, Bookmark Bar & Chrome Themes](screenshots/explorer-patcher-extended.png)

**Explorer Patcher Extended** ([`testednation/explorer-patcher-extended`](https://github.com/testednation/explorer-patcher-extended)) is a 100% native **C/C++** extended edition of [valinet/ExplorerPatcher](https://github.com/valinet/ExplorerPatcher) for Windows 10, Windows 11, and **Windows Server** (2019, 2022, 2025, and 2028/vNext). In addition to restoring classic taskbar & shell ergonomics, it adds optional **Clover-style File Explorer Chrome Tabs**, a **Bookmark Bar** with nested folders and HTML import/export, a native **Google Chrome Theme (`.crx` / `.zip` / unpacked) engine**, a **Windows XP-style global Address Bar v2**, and **Windows Server administrator & enterprise GPO tools**.

## Highlights

### 1. Optional Clover-Style File Explorer Chrome Tabs, Bookmark Bar & Chrome Themes (Pure C/C++)
Inspired by [Clover](http://cn.ejie.me/) (EJIE Technology) and implemented natively in zero-dependency Win32 + GDI+ C/C++ (`ExplorerPatcher/ExplorerClover.cpp`, `ExplorerPatcher/ChromeTheme.cpp`) — every feature is optional and live-configurable under **Properties → File Explorer**:
- **Chrome-Style Tab Bar (`ExplorerCloverTabs`):**
  - Choose **Disabled**, **Enabled (Chrome-style Tab Bar)**, or **Enabled + Auto-Attach New Explorer Windows as Tabs** (automatically groups newly opened Explorer windows into the active tab bar).
  - Full Clover keyboard shortcuts: **`Ctrl+T`** (New Tab), **`Ctrl+W`** (Close Tab), **`Ctrl+Shift+T`** (Reopen Closed Tab, 32-entry history stack), **`Ctrl+Tab`** / **`Ctrl+Shift+Tab`** (Cycle Tabs), **`Ctrl+1`–`Ctrl+9`** (Jump to Tab), **`Ctrl+K`** (Duplicate Tab).
  - Tab pinning, horizontal drag-to-reorder, vertical drag-to-detach into a new window, mouse-wheel tab switching (`ExplorerCloverWheelSwitch`), middle-click close (`ExplorerCloverMiddleClickClose`), double-click close (`ExplorerCloverDoubleClickClose`), double-click empty tab strip for New Tab, and safe double-click empty folder pane to navigate Up (`ExplorerCloverDoubleClickUp`).
- **Lightning-Fast Bookmark Bar (`ExplorerBookmarkBar`):**
  - Independently toggleable via **Properties → File Explorer** or **`Ctrl+Shift+B`** (works standalone or directly beneath the Chrome tab bar).
  - Press **`Ctrl+D`** (or click **`★`**) to bookmark the current folder, **`Ctrl+Shift+D`** to bookmark all open tabs into a folder, or **drag & drop** any folder, drive, or file straight onto the Bookmark Bar.
  - Displays live Windows Shell icons, nested bookmark folders with popup submenus, automatic `»` overflow menu, in-place Explorer navigation via `IShellWindows`/`IWebBrowser2`, middle-click/`Ctrl+Click` to open in a new tab, and optional launch arguments.
  - Built-in native Win32 **Bookmark Manager** (`Properties → File Explorer → Manage / Import / Export Explorer Bookmarks`), UTF-8 JSON persistence (`%APPDATA%\ExplorerPatcher\bookmarks.json`), and Clover/Chrome-compatible **Netscape HTML Import & Export**.
- **Google Chrome Themes Engine (`ExplorerChromeTheme` / `ExplorerChromeThemePath`):**
  - Pure C++20 **CRX2 / CRX3 / ZIP** reader with built-in RFC 1951 Inflate decompressor, `manifest.json` parser (`colors`, `images`, and Chromium HSL `tints`), GDI+ background image tiling (`theme_frame`, `theme_frame_inactive`, `theme_toolbar`, `theme_tab_background`), and optional DWM Explorer titlebar/border accent tinting (`ExplorerChromeThemeDwm`).
  - Includes 6 built-in presets (*System / Classic Chrome*, *Chrome Dark Slate*, *Clover Classic Green*, *Ocean Blue*, *Sunset Rose*, *High Contrast Midnight*) plus live custom **`.crx` / `.zip` / unpacked `manifest.json`** loading directly from **Properties → File Explorer** or the tab/bookmark bar context menu.

### 2. Optional Inline StExBar Command & Filter Bar + One-Click Official StExBar Downloader (Pure C/C++)
Direct integration with Stefan Küng's [StExBar](https://tools.stefankueng.com/StExBar.html) (`stefankueng/tools`, GPLv2), implemented in 100% pure C/C++ (`ExplorerPatcher/StExBarCore.h`, `ExplorerPatcher/StExBarIntegration.cpp`):

![Official StExBar Toolbar in Windows Explorer (tools.stefankueng.com/StExBar.html)](screenshots/stexbar-official.png)
*Official StExBar toolbar reference screenshot from [tools.stefankueng.com/StExBar.html](https://tools.stefankueng.com/StExBar.html) (`stefankueng/tools`, GPLv2).*

- **One-Click Download, Install & Enable Official StExBar MSI:** Open **Properties → File Explorer → Download, Install & Enable Official StExBar MSI (tools.stefankueng.com)...** (or click **`StEx → Options`** on the inline bar). Automatically fetches the latest `StExBar64-*.msi` / `StExBar-*.msi` over WinINet HTTPS, runs `msiexec`, clears Explorer's cached toolbar Component Categories (`{00021493-...}` / `{00021494-...}`), enables third-party Explorer extensions, and enables the inline bar immediately.
- **Native Inline StExBar Command & Filter Bar (`ExplorerStExBar`):** Docks cleanly inline inside File Explorer (even on Windows 11 24H2/25H2/26H2 and Windows Server 2025/2028 where legacy COM toolbar bands are blocked) and inherits your active **Chrome Theme**:
  - **Show system files** & **Show extensions** live toggles (highlighted when active, instant Explorer refresh).
  - **Console (`Ctrl+M`)** & **PowerShell** (`pwsh.exe` / `powershell.exe`) opened directly in the current directory (hold **Left Win** or **Shift** to launch as Administrator).
  - **Copy Names** & **Copy Paths (`Ctrl+Shift+C`)** for selected files/folders (or current path).
  - **New Folder**, **Regex Batch Rename** (live `std::wregex` preview modal with `$1`/`$2` capture groups), and **Move to subfolder**.
  - **Inline Command / Filter Box:** Type any command (`git status`, `dir`, `code .`) and press `Enter` to execute in the current directory (hold Left Win or `Ctrl+Shift+Enter` for elevated), or type `/query` (e.g. `/*.cpp` or `/png`) to live-filter and select matching items in File Explorer!

### 3. Optional Local NTFS MFT Windows Search Replacement (Voidtools Everything / UltraSearch Style — Pure C/C++)
Replaces slow Windows Search Indexer / Bing web search in File Explorer and/or system-wide with an instant, zero-dependency pure **C/C++** local NTFS Master File Table search engine (`ExplorerPatcher/MftSearchCore.h`, `ExplorerPatcher/MftSearch.cpp`):

![Explorer Patcher Extended — Local NTFS MFT Search Replacement](screenshots/mft-search.png)

- **Real NTFS MFT & Live USN Journal Indexing:** Streams all fixed NTFS volumes directly from the kernel via `FSCTL_QUERY_USN_JOURNAL` and `FSCTL_ENUM_USN_DATA` (with live `FSCTL_READ_USN_JOURNAL` incremental tracking for new/renamed/deleted files), automatic fast `FindFirstFileExW(FIND_FIRST_EX_LARGE_FETCH)` fallback when non-elevated, and one-click elevated **Raw NTFS MFT Snapshot Cache** (`Rebuild Raw NTFS MFT Cache (Administrator)...` -> `%LOCALAPPDATA%\ExplorerPatcher\mft_cache.bin`).
- **Flexible Replacement Modes (`ExplorerMftSearchMode` in Properties → File Explorer):**
  - **Replace File Explorer Search:** Intercepts **`Ctrl+F`**, **`Ctrl+E`**, and **`F3`** inside File Explorer, opening instant MFT Search pre-scoped to the current folder (1-click switch to **All Drives**).
  - **Replace File Explorer & Global Windows Search:** Also replaces **`Win+S`** / **`Win+Q`** system-wide and registers global **`Win+Alt+F`** anywhere in Windows (plus `!mft <query>` / `!f <query>` in the XP Address Bar).
- **Voidtools Everything / UltraSearch Query Syntax & Virtual ListView UI:**
  - Supports multi-term AND, `|` OR, `!` NOT exclusion, `"exact phrases"`, `*`/`?` wildcards, `regex:<pattern>`, `ext:cpp;h;png`, `folder:`, `file:`, `path:<substr>`, `size:>10mb` / `size:<500kb`, and `case:`.
  - Owner-Data Virtual ListView (`LVS_OWNERDATA`) with instant search-as-you-type, quick filter buttons (`All`, `Files`, `Folders`, `Docs`, `Images`, `Code`, `Scope`), and keyboard shortcuts (`Enter` Open, `Ctrl+Enter` Open Containing Folder, `Ctrl+Shift+Enter` Run as Admin, `Ctrl+C` Copy Path, `Alt+Enter` Properties, `Del` Recycle Bin).

### 4. Windows XP-Style Global Address Bar v2 (Browser Available Anywhere in Windows)
- Restores the classic Windows XP **Address** toolbar (`Address` label, grip handle, autocomplete dropdown history, and green-arrow **Go** button) right on the taskbar or floating anywhere on screen.
- Works on both the **Windows 10 (ExplorerPatcher)** taskbar and the **Windows 11** taskbar, with optional **multi-monitor mirroring** (`XPAddressBarMultiMonitor`), **live left-edge width resizing**, and optional **native COM `IDeskBand` registration** (`XPAddressBarDeskBand`).
- Press **`Win+Alt+A`** (automatic fallback: `Ctrl+Alt+A`) from any window anywhere in Windows to immediately focus or summon the Address Bar.
- **Embedded WebView2 Inline Quick-Browser Drawer:** Open pages in a quick popup browser drawer right above the taskbar (`inline:<url>` prefix or set target browser to **Inline WebView2 Quick Browser Drawer**), complete with Back, Forward, Reload, and Open-in-Browser controls.
- **Browser Picker & Prefix Routing:** Choose a default browser (`System Default`, `Microsoft Edge`, `Google Chrome`, `Mozilla Firefox`, `Brave`, or `Inline WebView2`) and override per query using `edge:`, `chrome:`, `ff:`, `brave:`, or `inline:`.
- **Built-in & Custom `!bangs`:**
  - `!gh <query>` (GitHub search), `!ms <query>` (Microsoft Learn), `!kb <KB/query>` (Microsoft Support / KB), `!yt <query>` (YouTube)
  - `!rdp <host>` (Remote Desktop `mstsc /v:<host>`), `!ssh <host>` (Windows Terminal / `ssh`), `!ping <host>` (`ping -t`)
  - Add your own bangs as `REG_SZ` entries (using `%s` for the query) under `HKCU\Software\ExplorerPatcher\XPAddressBarBangs`.
- **Smart Navigation & Elevated Run:**
  - Web URLs, bare domains (`github.com`, `localhost:3000`, `192.168.1.1`), web searches (Google, DuckDuckGo, Bing, or Direct Open Only), local paths (`C:\Windows`, `%USERPROFILE%`, `\\server\share`), and commands (`notepad`, `cmd`, `powershell`, `wt`, `ms-settings:...`).
  - Press **`Ctrl+Shift+Enter`** to run any command or path elevated (**Run as Administrator** / `runas`).
- Built-in Windows Shell **`SHAutoComplete`**, persistent MRU history (`HKCU\Software\ExplorerPatcher\XPAddressBarHistory`), automatic Dark/Light theme matching, and a right-click context menu.

### 5. Windows Server Admin Tools, Insider 2028 & Enterprise Deployment
- **Latest Windows Server & Server Insider 2028 Support:**
  - Full support for **Windows Server 2028 Insider Preview / vNext LTSC** (`29531`–`29716+` across Standard, Datacenter, and Datacenter: Azure Edition), **Windows Server 2025** (`26100.34034`), **Windows Server 2022** (`20348.6019`), and **Windows Server 2019** (`17763.9625`).
  - Pure-NTDLL Windows Server & Insider edition detection, **Server Core / Dynamic Desktop** guard in setup (`/force` and `/extract` supported), and **optional WOW64 Feature-on-Demand** safety (automatically skips 32-bit `ExplorerPatcher.IA-32.dll` / `WOW6432Node` registration on Server 2028 hosts without WOW64).
- **Taskbar Server Status Badge & `Win+Alt+S` Admin / RDP Quick-Launch Menu:**
  - Compact live taskbar badge (`HOSTNAME | IPv4 | CPU% RAM% | Build`, with `[2028]` tag on Server 2028 Insider Preview and `[RDP]` tag over Remote Desktop), auto-enabled on Windows Server (or enable on desktop Windows via `ServerStatusBadge`).
  - Click the badge or press **`Win+Alt+S`** to launch Server Manager, Services, Event Viewer, Task Manager, Computer Management, Hyper-V Manager, Admin Terminal, **PowerShell 7 inbox (`pwsh.exe`)**, **WSLc Linux Containers**, **Entra ID / Work or School**, and your recent Remote Desktop (`mstsc`) hosts.
- **RDP Low-Bandwidth Mode (`ServerRdpLowBandwidth`):** Automatically detects Remote Desktop sessions (`SM_REMOTESESSION`) and disables taskbar blur/acrylic effects to save bandwidth and improve responsiveness.
- **Group Policy (ADMX/ADML) & Unattended Profile Deployment:**
  - Ready-to-deploy GPO templates in [`gpo/ExplorerPatcher.admx`](gpo/ExplorerPatcher.admx) and [`gpo/en-US/ExplorerPatcher.adml`](gpo/en-US/ExplorerPatcher.adml) (covering Taskbar, XP Address Bar, Clover Tabs, Bookmark Bar, Chrome Themes, Inline StExBar, Local NTFS MFT Search, and Server Tools) plus profiles [`gpo/profiles/windows-server-default.reg`](gpo/profiles/windows-server-default.reg) and [`gpo/profiles/windows-server-2028-insider.reg`](gpo/profiles/windows-server-2028-insider.reg) (packaged as `ep_gpo_templates_<ver>.zip`).
  - Deploy silently with a preconfigured profile: `ep_64_<ver>.exe /profile windows-server-2028-insider.reg`.

### 6. Changing-Build Safety & Automation
- **Automated Build Tracker:** Live tracking of Windows Server LTSC releases, Hotpatch builds, official **Microsoft Tech Community Windows Server 2028 Insider Preview** flights, Flight Hub `29xxx` previews, GitHub runner images, and upstream `valinet/ExplorerPatcher` / `ep_taskbar` updates in [`WINDOWS_SERVER_BUILDS.md`](WINDOWS_SERVER_BUILDS.md) and [`windows-server-builds.json`](windows-server-builds.json) (updated daily via [`.github/workflows/track-windows-server-builds.yml`](.github/workflows/track-windows-server-builds.yml)).
- **Build Guard:** Verifies the running Windows Server / Server 2028 Insider / client OS build against verified build ceilings (`ExplorerPatcher/BuildGuard.h`) and shows live compatibility status in Properties → About and startup logs.
- **One-Click Diagnostics Bundle:** Open **Properties → Settings and Uninstall → Export diagnostics bundle to Desktop** (or run `rundll32.exe ExplorerPatcher.amd64.dll,ZZExportDiagnostics`) to export a `.zip` (using PowerShell 7 `pwsh.exe` or PowerShell 5.1) with OS/build info, Server edition, BuildLabEx, WOW64/PowerShell 7 status, Build Guard status, registry settings, and module versions.
- **Automated Upstream Sync:** Daily workflow [`.github/workflows/upstream-sync.yml`](.github/workflows/upstream-sync.yml) checks `valinet/ExplorerPatcher` and opens a draft PR (or conflict report) whenever new upstream commits land.

### 7. Classic XP / Win7 Shell Additions
- **Classic XP Quick Launch Setup:** One-click **Setup Classic XP Quick Launch toolbar folder** in **Properties → Taskbar** creates `%APPDATA%\Microsoft\Internet Explorer\Quick Launch` populated with `Show Desktop.scf` and default shortcuts.
- **Classic XP File Explorer `Backspace` → Up (`XPBackspaceGoesUp`):** Enabled in **Properties → File Explorer**, pressing `Backspace` while browsing a folder navigates up one parent directory (`Alt+Up`) instead of Back.

## How to Install

1. Download the latest versioned release binaries from the [Releases page](https://github.com/testednation/explorer-patcher-extended/releases/latest):
   * **Installers:** `ep_64_<version>.exe` (64-bit x64) or `ep_arm64_<version>.exe` (64-bit ARM64).
   * **Portable Binaries:** `ep_64_<version>.zip` (x64 + IA-32 DLLs/EXEs), `ep_arm64_<version>.zip` (ARM64 + IA-32 DLLs/EXEs), and `ep_32_<version>.zip` (standalone 32-bit `ExplorerPatcher.IA-32.dll` WOW64 companion binary).
   * **Enterprise GPO Templates & Profiles:** `ep_gpo_templates_<version>.zip` (`ExplorerPatcher.admx`, `en-US/ExplorerPatcher.adml`, `profiles/windows-server-default.reg`, `profiles/windows-server-2028-insider.reg`).
   * **Symbols & Checksums:** `ep_symbols_<version>.zip` and `SHA256SUMS.txt`.
2. Run `ep_64_<version>.exe` (or `ep_64_<version>.exe /profile path\to\profile.reg` for enterprise deployment). It will prompt for elevation, briefly restart `explorer.exe`, and install Explorer Patcher Extended.
3. Right-click the taskbar and choose **Properties**:
   * **File Explorer**: Enable optional **Clover-Style Chrome Tab Bar**, **Bookmark Bar**, **Chrome Theme** (built-in presets or custom `.crx`/`.zip`/folder), **Bookmark Manager / HTML Import-Export**, **Inline StExBar Command & Filter Bar**, **One-Click Official StExBar Download/Install/Enable**, **Local NTFS MFT Windows Search Replacement** (`Ctrl+F` / `Win+S` / `Win+Alt+F`), **DWM Chrome Theme titlebar tinting**, mouse gestures, and **Classic XP Backspace key navigates Up**.
   * **Taskbar**: Configure Taskbar style, **XP Address Bar** (mode, target browser / WebView2 drawer, search engine, Always on Top, multi-monitor mirroring, COM DeskBand), **Windows Server status badge**, **RDP low-bandwidth mode**, and **Classic XP Quick Launch setup**.
   * **Settings and Uninstall / About**: Export a Diagnostics Bundle to Desktop and view live **Build Guard** status.

**Note:** Some features may be unavailable on some Windows versions.

## Versioning

Releases follow ExplorerPatcher's 4-part version format aligned to the latest tracked Windows Server build:

```text
<OSMajorBuild>.<UBR>.<EPMajor>.<EPMinor>
```

For example, **`26100.34034.72.6`** targets Windows Server 2025 build `26100.34034` (`KB5143580`) and Windows Server 2028 Insider Preview (`29716+`), Explorer Patcher Extended release `72.6`.

## Uninstalling

* Right-click the taskbar, click **Properties** (or search for **ExplorerPatcher**), and open the **Settings and Uninstall** section, or
* Use **Programs and Features** in Control Panel or **Apps & features** in Settings, or
* Run `ep_64_<version>.exe /uninstall`, or
* Rename the setup executable to `ep_uninstall.exe` and run it.

## Updating

* **Built-in updater:** Go to **Properties → Updates** to check for and install releases directly from this repository (automatically resolves versioned `ep_64_<version>.exe` / `ep_arm64_<version>.exe` releases via the GitHub Releases API).
* **Manual update:** Download the latest `ep_64_<version>.exe` (x64) or `ep_arm64_<version>.exe` (ARM64) from the [Latest Release](https://github.com/testednation/explorer-patcher-extended/releases/latest) and run it.

## Credits & Upstream

Based on [valinet/ExplorerPatcher](https://github.com/valinet/ExplorerPatcher) by Valentin-Gabriel Radu and Amrsatrio, licensed under GPLv2.
File Explorer tab bar, bookmark bar, and Chrome theme concepts inspired by [Clover](http://cn.ejie.me/) (EJIE Technology), cleanly re-implemented from scratch in native C/C++.
Inline Explorer command/filter bar and one-click installer integrate with [StExBar](https://tools.stefankueng.com/StExBar.html) by Stefan Küng (`stefankueng/tools`, GPLv2).
For general ExplorerPatcher documentation and upstream sponsorship:
* [Upstream Wiki](https://github.com/valinet/ExplorerPatcher/wiki)
* [Sponsor Upstream Development](https://github.com/valinet/ExplorerPatcher?sponsor)

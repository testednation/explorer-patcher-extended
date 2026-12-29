#include "../ExplorerPatcher/ChromeThemeCore.h"
#include "../ExplorerPatcher/ExplorerBookmarksCore.h"
#include "../ExplorerPatcher/StExBarCore.h"
#include "../ExplorerPatcher/MftSearchCore.h"

#include <cassert>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

static std::vector<uint8_t> ReadFileBytes(const std::string& path)
{
    std::ifstream ifs(path, std::ios::binary);
    assert(ifs.good());
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

static void TestBuiltinPresetsAndTints()
{
    using namespace ep_chrome_theme;
    ThemeData light = BuildBuiltinPreset(PresetSystemChrome, false);
    assert(!light.isDark);
    assert(light.toolbar.r == 255 && light.toolbar.g == 255 && light.toolbar.b == 255);

    ThemeData dark = BuildBuiltinPreset(PresetChromeDark, false);
    assert(dark.isDark);
    assert(dark.frame.r == 32 && dark.frame.g == 33 && dark.frame.b == 36);

    ThemeData clover = BuildBuiltinPreset(PresetCloverGreen, false);
    assert(clover.name == "Clover Classic Green");
    assert(clover.frame.g > clover.frame.r);

    // HSL tint: lighten & saturate
    RgbColor base{ 100, 100, 100, 255, true };
    HslTint tint{ 0.33, 0.8, 0.6, true };
    RgbColor tinted = ApplyHslTint(base, tint);
    assert(tinted.g > tinted.r && tinted.g > tinted.b);
    std::cout << "[PASS] Built-in Chrome theme presets & HSL tinting\n";
}

static void TestManifestJsonParser()
{
    using namespace ep_chrome_theme;
    const std::string manifest = R"({
      // Chrome Theme manifest with comments & trailing commas
      "manifest_version": 3,
      "version": "1.2",
      "name": "Clover Emerald Theme",
      "theme": {
        "images": {
          "theme_frame": "images/theme_frame.png",
          "theme_toolbar": "images/theme_toolbar.png",
          "theme_tab_background": "images/tab_bg.png",
        },
        "colors": {
          "frame": [24, 92, 64],
          "toolbar": [38, 124, 88, 1.0],
          "tab_text": [255, 255, 255],
          "tab_background_text": [210, 240, 224],
          "bookmark_text": [240, 252, 245]
        },
        "tints": {
          "buttons": [0.4, 0.5, 0.8]
        }
      }
    })";

    ThemeData theme;
    assert(ParseChromeManifestJson(manifest, theme, false));
    assert(theme.isCustom);
    assert(theme.name == "Clover Emerald Theme");
    assert(theme.frame.r == 24 && theme.frame.g == 92 && theme.frame.b == 64);
    assert(theme.toolbar.r == 38 && theme.toolbar.g == 124 && theme.toolbar.b == 88);
    assert(theme.tabText.r == 255 && theme.tabText.g == 255 && theme.tabText.b == 255);
    assert(theme.bookmarkText.r == 240 && theme.bookmarkText.g == 252 && theme.bookmarkText.b == 245);
    assert(theme.imgFramePath == "images/theme_frame.png");
    assert(theme.imgToolbarPath == "images/theme_toolbar.png");
    assert(theme.imgTabBackgroundPath == "images/tab_bg.png");
    assert(theme.isDark);

    // Invalid manifest (no "theme" object) must return false
    ThemeData bad;
    assert(!ParseChromeManifestJson(R"({"name":"Not A Theme"})", bad, false));
    std::cout << "[PASS] Chrome manifest.json parser\n";
}

static void TestBookmarksJsonAndHtmlRoundTrip()
{
    using namespace ep_bookmarks;

    assert(FileUrlToPath("file:///C:/Users/Test%20User/Documents") == "C:\\Users\\Test User\\Documents");
    assert(FileUrlToPath("file://fileserver/shared%20docs") == "\\\\fileserver\\shared docs");
    assert(PathToFileUrl("C:\\Users\\Test User\\Documents") == "file:///C:/Users/Test%20User/Documents");
    assert(PathToFileUrl("\\\\fileserver\\shared docs") == "file://fileserver/shared%20docs");

    std::vector<BookmarkItem> orig;
    orig.push_back({ false, "Projects & Code", "C:\\Dev\\Projects", "", {} });
    orig.push_back({ false, "Server Share", "\\\\srv01\\Deploy", "", {} });
    BookmarkItem folder;
    folder.isFolder = true;
    folder.title = "Quick Tools";
    folder.children.push_back({ false, "PowerShell 7", "C:\\Program Files\\PowerShell\\7\\pwsh.exe", "-NoLogo", {} });
    folder.children.push_back({ false, "Downloads", "C:\\Users\\Admin\\Downloads", "", {} });
    orig.push_back(folder);

    // JSON round-trip
    std::string json = SerializeBookmarksJson(orig);
    std::vector<BookmarkItem> parsedJson;
    assert(ParseBookmarksJson(json, parsedJson));
    assert(parsedJson.size() == 3);
    assert(parsedJson[0].title == "Projects & Code");
    assert(parsedJson[0].target == "C:\\Dev\\Projects");
    assert(parsedJson[2].isFolder);
    assert(parsedJson[2].children.size() == 2);
    assert(parsedJson[2].children[0].arguments == "-NoLogo");

    // Netscape HTML round-trip (Clover / Chrome format)
    std::string html = ExportBookmarksHtml(orig);
    std::vector<BookmarkItem> parsedHtml;
    assert(ImportBookmarksHtml(html, parsedHtml));
    assert(parsedHtml.size() == 3);
    assert(parsedHtml[0].title == "Projects & Code");
    assert(parsedHtml[0].target == "C:\\Dev\\Projects");
    assert(parsedHtml[1].target == "\\\\srv01\\Deploy");
    assert(parsedHtml[2].isFolder);
    assert(parsedHtml[2].title == "Quick Tools");
    assert(parsedHtml[2].children.size() == 2);
    assert(parsedHtml[2].children[1].target == "C:\\Users\\Admin\\Downloads");

    std::cout << "[PASS] Bookmarks JSON & Clover/Chrome Netscape HTML round-trip\n";
}

static void TestCrxAndZipExtraction(const std::string& crx2Path, const std::string& crx3Path, const std::string& zipPath)
{
    using namespace ep_chrome_theme;
    for (const auto& p : { crx2Path, crx3Path, zipPath })
    {
        auto bytes = ReadFileBytes(p);
        ThemeData t;
        bool ok = LoadChromeThemeFromCrxOrZipMemory(bytes.data(), bytes.size(), t, false);
        assert(ok);
        assert(t.isCustom);
        assert(t.name == "Unit Test Deflated CRX Theme");
        assert(t.frame.r == 18 && t.frame.g == 52 && t.frame.b == 86);
        assert(t.toolbar.r == 34 && t.toolbar.g == 85 && t.toolbar.b == 136);
        assert(t.imgFrame.size() > 64);
        assert(t.imgToolbar.size() > 64);
        // Verify PNG magic signature in inflated image bytes
        assert(t.imgFrame[0] == 0x89 && t.imgFrame[1] == 'P' && t.imgFrame[2] == 'N' && t.imgFrame[3] == 'G');
        assert(t.imgToolbar[0] == 0x89 && t.imgToolbar[1] == 'P' && t.imgToolbar[2] == 'N' && t.imgToolbar[3] == 'G');
    }
    std::cout << "[PASS] Pure C++ RFC 1951 Inflate + CRX2 / CRX3 / ZIP theme loading\n";
}

static void TestStExBarCore()
{
    using namespace ep_stexbar;

    const std::string fakeReleases = R"([
      {"tag_name": "grepWin_2.1.5", "assets": [{"name": "grepWin-2.1.5.msi", "browser_download_url": "https://example.com/grepwin.msi"}]},
      {"tag_name": "StExBar_1.11.2", "assets": [
        {"name": "StExBar-1.11.2.msi", "browser_download_url": "https://github.com/stefankueng/tools/releases/download/StExBar_1.11.2/StExBar-1.11.2.msi"},
        {"name": "StExBar64-1.11.2.msi", "browser_download_url": "https://github.com/stefankueng/tools/releases/download/StExBar_1.11.2/StExBar64-1.11.2.msi"}
      ]}
    ])";

    StExBarReleaseInfo r64, r32;
    assert(ParseStExBarLatestReleaseJson(fakeReleases, true, r64));
    assert(r64.version == "1.11.2");
    assert(r64.assetName == "StExBar64-1.11.2.msi");
    assert(ParseStExBarLatestReleaseJson(fakeReleases, false, r32));
    assert(r32.assetName == "StExBar-1.11.2.msi");

    // StExBar's classic regex rename example from tools.stefankueng.com/StExBar.html
    std::vector<std::wstring> files = {
        L"Dire Straits - Brothers In Arms - Money For Nothing.mp3",
        L"Dire Straits - Brothers In Arms - Walk Of Life.mp3"
    };
    std::vector<RenamePreviewRow> rows;
    std::wstring err;
    assert(BuildRegexRenamePreview(files, L"(.*) - (.*) - (.*)\\.mp3", L"$3.mp3", true, rows, err));
    assert(rows.size() == 2);
    assert(rows[0].newName == L"Money For Nothing.mp3" && rows[0].changed && rows[0].valid);
    assert(rows[1].newName == L"Walk Of Life.mp3" && rows[1].changed && rows[1].valid);

    assert(HasInvalidWindowsFilenameChars(L"bad:name.txt"));
    assert(!HasInvalidWindowsFilenameChars(L"good_name.txt"));

    // Filter matching (substring & wildcard glob)
    assert(MatchesFilterQuery(L"ExplorerClover.cpp", L"clover"));
    assert(MatchesFilterQuery(L"ExplorerClover.cpp", L"*.cpp"));
    assert(!MatchesFilterQuery(L"ExplorerClover.cpp", L"*.h"));
    std::cout << "[PASS] StExBar release resolver, Regex batch rename, & filter matcher\n";
}

static void TestMftSearchCore()
{
    using namespace ep_mft_search;

    MftIndex idx;
    // Build a realistic NTFS FRN hierarchy on C: (volIdx = 2)
    idx.AddOrUpdate(2, 5,   5,   L"",            kAttrDirectory);
    idx.AddOrUpdate(2, 10,  5,   L"Dev",         kAttrDirectory);
    idx.AddOrUpdate(2, 11,  10,  L"Explorer",    kAttrDirectory);
    idx.AddOrUpdate(2, 12,  11,  L"MftSearch.cpp", 0x20, 48 * 1024, 133000000000000000ULL, true);
    idx.AddOrUpdate(2, 13,  11,  L"MftSearch.h",   0x20, 2 * 1024,  133000000000000000ULL, true);
    idx.AddOrUpdate(2, 14,  11,  L"test_temp.tmp", 0x20, 128,       133000000000000000ULL, true);
    idx.AddOrUpdate(2, 15,  5,   L"Windows",     kAttrDirectory);
    idx.AddOrUpdate(2, 16,  15,  L"explorer.exe", 0x20, 15 * 1024 * 1024, 133000000000000000ULL, true);
    idx.AddOrUpdate(2, 17,  5,   L"$MFT",        0x06, 0, 0, true); // NTFS metafile should be skipped

    assert(idx.ResolveFullPath(idx.AddOrUpdate(2, 12, 11, L"MftSearch.cpp", 0x20, 48 * 1024, 133000000000000000ULL, true)) == L"C:\\Dev\\Explorer\\MftSearch.cpp");

    std::vector<SearchHit> hits;

    // 1. Extension list + exclusion
    idx.Search(ParseSearchQuery(L"ext:cpp;h !temp"), hits, 100);
    assert(hits.size() == 2);

    // 2. Folder-only query
    idx.Search(ParseSearchQuery(L"folder: explorer"), hits, 100);
    assert(hits.size() == 1 && idx.GetName(hits[0].recordIndex) == L"Explorer");

    // 3. Size filter (>10MB)
    idx.Search(ParseSearchQuery(L"size:>10mb"), hits, 100);
    assert(hits.size() == 1 && idx.GetName(hits[0].recordIndex) == L"explorer.exe");

    // 4. OR clause + regex
    idx.Search(ParseSearchQuery(L"regex:^Mft.*\\.h$ | explorer.exe"), hits, 100);
    assert(hits.size() == 2);

    // 5. Scoped folder search (C:\Dev\Explorer)
    idx.Search(ParseSearchQuery(L"mft", L"C:\\Dev\\Explorer"), hits, 100);
    assert(hits.size() == 2);
    idx.Search(ParseSearchQuery(L"explorer.exe", L"C:\\Dev\\Explorer"), hits, 100);
    assert(hits.empty());

    // 6. Live USN delete removes item from search results
    idx.MarkDeleted(2, 14);
    idx.Search(ParseSearchQuery(L"test_temp"), hits, 100);
    assert(hits.empty());

    // 7. Binary MFT cache serialize/deserialize round-trip
    std::vector<uint8_t> bin;
    assert(idx.SerializeBinary(bin));
    MftIndex restored;
    assert(restored.DeserializeBinary(bin.data(), bin.size()));
    assert(restored.AliveCount() == idx.AliveCount());
    restored.Search(ParseSearchQuery(L"MftSearch.cpp"), hits, 100);
    assert(hits.size() == 1 && restored.ResolveFullPath(hits[0].recordIndex) == L"C:\\Dev\\Explorer\\MftSearch.cpp");

    std::cout << "[PASS] Local NTFS MFT index, Everything/UltraSearch query parser, & binary cache round-trip\n";
}

int main(int argc, char** argv)
{
    TestBuiltinPresetsAndTints();
    TestManifestJsonParser();
    TestBookmarksJsonAndHtmlRoundTrip();
    TestStExBarCore();
    TestMftSearchCore();
    if (argc == 4)
    {
        TestCrxAndZipExtraction(argv[1], argv[2], argv[3]);
    }
    std::cout << "ALL EXPLORER PATCHER EXTENDED C++ CORE TESTS PASSED!\n";
    return 0;
}

#pragma once

#include "ChromeThemeCore.h"
#include <algorithm>
#include <cctype>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

namespace ep_stexbar
{
    struct StExBarReleaseInfo
    {
        std::string tagName     = "StExBar_1.11.2";
        std::string version     = "1.11.2";
        std::string assetName   = "StExBar64-1.11.2.msi";
        std::string downloadUrl = "https://github.com/stefankueng/tools/releases/download/StExBar_1.11.2/StExBar64-1.11.2.msi";
    };

    inline StExBarReleaseInfo DefaultStExBarRelease(bool is64Bit)
    {
        StExBarReleaseInfo info;
        if (!is64Bit)
        {
            info.assetName   = "StExBar-1.11.2.msi";
            info.downloadUrl = "https://github.com/stefankueng/tools/releases/download/StExBar_1.11.2/StExBar-1.11.2.msi";
        }
        return info;
    }

    inline std::string ToLowerAscii(std::string s)
    {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }

    // Parse GitHub Releases API JSON from https://api.github.com/repos/stefankueng/tools/releases
    // to find the latest StExBar_* release MSI matching the architecture.
    inline bool ParseStExBarLatestReleaseJson(const std::string& jsonText, bool is64Bit, StExBarReleaseInfo& out)
    {
        ep_chrome_theme::JsonValue root;
        if (!ep_chrome_theme::ParseJson(jsonText, root) || root.type != ep_chrome_theme::JsonValue::Type::Array)
            return false;

        for (const auto& rel : root.arrVal)
        {
            if (rel.type != ep_chrome_theme::JsonValue::Type::Object) continue;
            const auto* tagVal = rel.Get("tag_name");
            if (!tagVal || tagVal->type != ep_chrome_theme::JsonValue::Type::String) continue;
            std::string tagLow = ToLowerAscii(tagVal->strVal);
            if (tagLow.find("stexbar") == std::string::npos) continue;

            const auto* assets = rel.Get("assets");
            if (!assets || assets->type != ep_chrome_theme::JsonValue::Type::Array) continue;

            for (const auto& asset : assets->arrVal)
            {
                if (asset.type != ep_chrome_theme::JsonValue::Type::Object) continue;
                const auto* nameVal = asset.Get("name");
                const auto* urlVal  = asset.Get("browser_download_url");
                if (!nameVal || nameVal->type != ep_chrome_theme::JsonValue::Type::String) continue;
                if (!urlVal  || urlVal->type  != ep_chrome_theme::JsonValue::Type::String) continue;

                std::string nameLow = ToLowerAscii(nameVal->strVal);
                if (nameLow.size() < 4 || nameLow.compare(nameLow.size() - 4, 4, ".msi") != 0)
                    continue;

                bool assetIs64 = (nameLow.find("stexbar64") != std::string::npos);
                bool assetIs32 = (!assetIs64 && nameLow.find("stexbar") != std::string::npos);
                if ((is64Bit && assetIs64) || (!is64Bit && assetIs32))
                {
                    out.tagName = tagVal->strVal;
                    out.assetName = nameVal->strVal;
                    out.downloadUrl = urlVal->strVal;
                    // Extract version suffix after '_' if present
                    size_t us = out.tagName.find('_');
                    out.version = (us != std::string::npos && us + 1 < out.tagName.size())
                        ? out.tagName.substr(us + 1)
                        : out.tagName;
                    return true;
                }
            }
        }
        return false;
    }

    // -------------------------------------------------------------------------
    // StExBar-Compatible Regular Expression Batch Rename Engine
    // -------------------------------------------------------------------------
    struct RenamePreviewRow
    {
        std::wstring originalName;
        std::wstring newName;
        bool changed = false;
        bool valid   = true;
    };

    inline bool HasInvalidWindowsFilenameChars(const std::wstring& name)
    {
        if (name.empty() || name == L"." || name == L"..") return true;
        for (wchar_t ch : name)
        {
            if (ch < 32 || ch == L'<' || ch == L'>' || ch == L':' || ch == L'"' ||
                ch == L'/' || ch == L'\\' || ch == L'|' || ch == L'?' || ch == L'*')
                return true;
        }
        return false;
    }

    inline bool BuildRegexRenamePreview(
        const std::vector<std::wstring>& filenames,
        const std::wstring& matchPattern,
        const std::wstring& replacePattern,
        bool caseInsensitive,
        std::vector<RenamePreviewRow>& outRows,
        std::wstring& outError)
    {
        outRows.clear();
        outError.clear();

        if (matchPattern.empty())
        {
            for (const auto& fn : filenames)
                outRows.push_back({ fn, fn, false, true });
            return true;
        }

        try
        {
            auto flags = std::regex_constants::ECMAScript;
            if (caseInsensitive) flags |= std::regex_constants::icase;
            std::wregex rx(matchPattern, flags);

            for (const auto& fn : filenames)
            {
                std::wstring renamed = std::regex_replace(fn, rx, replacePattern);
                RenamePreviewRow row;
                row.originalName = fn;
                row.newName = renamed;
                row.changed = (renamed != fn);
                row.valid = !HasInvalidWindowsFilenameChars(renamed);
                outRows.push_back(std::move(row));
            }
            return true;
        }
        catch (const std::regex_error& e)
        {
            std::string what = e.what();
            outError.assign(what.begin(), what.end());
            return false;
        }
    }

    // Case-insensitive wildcard/substring matcher for StExBar inline filter box
    inline bool MatchesFilterQuery(const std::wstring& filename, const std::wstring& query)
    {
        if (query.empty()) return true;
        std::wstring fn = filename;
        std::wstring q = query;
        for (wchar_t& c : fn) c = static_cast<wchar_t>(towlower(c));
        for (wchar_t& c : q)  c = static_cast<wchar_t>(towlower(c));

        // If query contains '*' or '?', do glob matching; otherwise substring match
        if (q.find(L'*') == std::wstring::npos && q.find(L'?') == std::wstring::npos)
            return fn.find(q) != std::wstring::npos;

        size_t fi = 0, qi = 0, starIdx = std::wstring::npos, matchIdx = 0;
        while (fi < fn.size())
        {
            if (qi < q.size() && (q[qi] == L'?' || q[qi] == fn[fi]))
            {
                ++fi; ++qi;
            }
            else if (qi < q.size() && q[qi] == L'*')
            {
                starIdx = qi++;
                matchIdx = fi;
            }
            else if (starIdx != std::wstring::npos)
            {
                qi = starIdx + 1;
                fi = ++matchIdx;
            }
            else
            {
                return false;
            }
        }
        while (qi < q.size() && q[qi] == L'*') ++qi;
        return qi == q.size();
    }
} // namespace ep_stexbar

#pragma once

#include "ChromeThemeCore.h"
#include <algorithm>
#include <cctype>
#include <sstream>
#include <string>
#include <vector>

namespace ep_bookmarks
{
    struct BookmarkItem
    {
        bool isFolder = false;
        std::string title;
        std::string target;    // Local path, UNC path, shell:::{CLSID}, file://, or https:// URL
        std::string arguments; // Optional launch parameters for executable/shortcut bookmarks
        std::vector<BookmarkItem> children;
    };

    inline std::string JsonEscape(const std::string& in)
    {
        std::string out;
        out.reserve(in.size() + 8);
        for (unsigned char ch : in)
        {
            switch (ch)
            {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (ch < 0x20)
                {
                    char buf[8];
                    static const char kHex[] = "0123456789abcdef";
                    buf[0] = '\\'; buf[1] = 'u'; buf[2] = '0'; buf[3] = '0';
                    buf[4] = kHex[(ch >> 4) & 0xF];
                    buf[5] = kHex[ch & 0xF];
                    buf[6] = '\0';
                    out += buf;
                }
                else
                {
                    out.push_back(static_cast<char>(ch));
                }
                break;
            }
        }
        return out;
    }

    inline std::string HtmlEscape(const std::string& in)
    {
        std::string out;
        out.reserve(in.size() + 8);
        for (char c : in)
        {
            switch (c)
            {
            case '&':  out += "&amp;"; break;
            case '<':  out += "&lt;"; break;
            case '>':  out += "&gt;"; break;
            case '"':  out += "&quot;"; break;
            default:   out.push_back(c); break;
            }
        }
        return out;
    }

    inline std::string HtmlUnescape(const std::string& in)
    {
        std::string out;
        out.reserve(in.size());
        for (size_t i = 0; i < in.size(); ++i)
        {
            if (in[i] == '&')
            {
                if (in.compare(i, 5, "&amp;") == 0)       { out.push_back('&'); i += 4; continue; }
                if (in.compare(i, 4, "&lt;") == 0)        { out.push_back('<'); i += 3; continue; }
                if (in.compare(i, 4, "&gt;") == 0)        { out.push_back('>'); i += 3; continue; }
                if (in.compare(i, 6, "&quot;") == 0)      { out.push_back('"'); i += 5; continue; }
                if (in.compare(i, 5, "&#39;") == 0)       { out.push_back('\''); i += 4; continue; }
                if (in.compare(i, 6, "&apos;") == 0)      { out.push_back('\''); i += 5; continue; }
            }
            out.push_back(in[i]);
        }
        return out;
    }

    inline std::string PercentDecode(const std::string& in)
    {
        auto hexVal = [](char c) -> int
        {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        };
        std::string out;
        out.reserve(in.size());
        for (size_t i = 0; i < in.size(); ++i)
        {
            if (in[i] == '%' && i + 2 < in.size())
            {
                int hi = hexVal(in[i + 1]);
                int lo = hexVal(in[i + 2]);
                if (hi >= 0 && lo >= 0)
                {
                    out.push_back(static_cast<char>((hi << 4) | lo));
                    i += 2;
                    continue;
                }
            }
            out.push_back(in[i]);
        }
        return out;
    }

    // Convert file:///C:/Users/Name%20Here or file://server/share to Windows path
    inline std::string FileUrlToPath(const std::string& url)
    {
        if (url.size() < 7) return url;
        std::string low = url.substr(0, 7);
        for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (low != "file://") return url;

        std::string rest = PercentDecode(url.substr(7));
        if (!rest.empty() && rest[0] == '/')
        {
            // file:///C:/... -> C:\...
            while (rest.size() > 2 && rest[0] == '/' && rest[2] == ':')
                rest.erase(rest.begin());
            for (char& c : rest) if (c == '/') c = '\\';
            return rest;
        }
        // file://server/share -> \\server\share
        for (char& c : rest) if (c == '/') c = '\\';
        return "\\\\" + rest;
    }

    inline std::string PathToFileUrl(const std::string& path)
    {
        if (path.empty()) return "";
        if (path.rfind("http://", 0) == 0 || path.rfind("https://", 0) == 0 ||
            path.rfind("file://", 0) == 0 || path.rfind("shell:", 0) == 0)
            return path;

        std::string out;
        if (path.size() >= 2 && path[0] == '\\' && path[1] == '\\')
        {
            out = "file://";
            for (size_t i = 2; i < path.size(); ++i)
            {
                char c = path[i];
                if (c == '\\') out.push_back('/');
                else if (c == ' ') out += "%20";
                else out.push_back(c);
            }
            return out;
        }
        out = "file:///";
        for (char c : path)
        {
            if (c == '\\') out.push_back('/');
            else if (c == ' ') out += "%20";
            else out.push_back(c);
        }
        return out;
    }

    namespace detail
    {
        inline void SerializeItemJson(const BookmarkItem& item, std::ostringstream& os, int indent)
        {
            std::string pad(static_cast<size_t>(indent), ' ');
            os << pad << "{\n";
            os << pad << "  \"type\": \"" << (item.isFolder ? "folder" : "bookmark") << "\",\n";
            os << pad << "  \"title\": \"" << JsonEscape(item.title) << "\"";
            if (!item.isFolder)
            {
                os << ",\n" << pad << "  \"target\": \"" << JsonEscape(item.target) << "\"";
                if (!item.arguments.empty())
                    os << ",\n" << pad << "  \"arguments\": \"" << JsonEscape(item.arguments) << "\"";
                os << "\n";
            }
            else
            {
                os << ",\n" << pad << "  \"children\": [";
                if (!item.children.empty())
                {
                    os << "\n";
                    for (size_t i = 0; i < item.children.size(); ++i)
                    {
                        SerializeItemJson(item.children[i], os, indent + 4);
                        if (i + 1 < item.children.size()) os << ",";
                        os << "\n";
                    }
                    os << pad << "  ";
                }
                os << "]\n";
            }
            os << pad << "}";
        }

        inline bool ParseItemJson(const ep_chrome_theme::JsonValue& v, BookmarkItem& out, int depth = 0)
        {
            if (depth > 16 || v.type != ep_chrome_theme::JsonValue::Type::Object) return false;
            const auto* titleVal = v.Get("title");
            if (!titleVal || titleVal->type != ep_chrome_theme::JsonValue::Type::String) return false;

            out = BookmarkItem{};
            out.title = titleVal->strVal;

            const auto* typeVal = v.Get("type");
            if (typeVal && typeVal->type == ep_chrome_theme::JsonValue::Type::String && typeVal->strVal == "folder")
            {
                out.isFolder = true;
                if (const auto* ch = v.Get("children"); ch && ch->type == ep_chrome_theme::JsonValue::Type::Array)
                {
                    for (const auto& elem : ch->arrVal)
                    {
                        BookmarkItem child;
                        if (ParseItemJson(elem, child, depth + 1))
                            out.children.push_back(std::move(child));
                    }
                }
                return true;
            }

            out.isFolder = false;
            if (const auto* targetVal = v.Get("target"); targetVal && targetVal->type == ep_chrome_theme::JsonValue::Type::String)
                out.target = targetVal->strVal;
            if (const auto* argVal = v.Get("arguments"); argVal && argVal->type == ep_chrome_theme::JsonValue::Type::String)
                out.arguments = argVal->strVal;
            return !out.target.empty();
        }

        inline void ExportHtmlList(const std::vector<BookmarkItem>& items, std::ostringstream& os, int indent)
        {
            std::string pad(static_cast<size_t>(indent), ' ');
            for (const auto& item : items)
            {
                if (item.isFolder)
                {
                    os << pad << "<DT><H3>" << HtmlEscape(item.title) << "</H3>\n";
                    os << pad << "<DL><p>\n";
                    ExportHtmlList(item.children, os, indent + 4);
                    os << pad << "</DL><p>\n";
                }
                else
                {
                    os << pad << "<DT><A HREF=\"" << HtmlEscape(PathToFileUrl(item.target)) << "\">"
                       << HtmlEscape(item.title) << "</A>\n";
                }
            }
        }
    } // namespace detail

    inline std::string SerializeBookmarksJson(const std::vector<BookmarkItem>& items)
    {
        std::ostringstream os;
        os << "{\n  \"version\": 1,\n  \"bookmarks\": [\n";
        for (size_t i = 0; i < items.size(); ++i)
        {
            detail::SerializeItemJson(items[i], os, 4);
            if (i + 1 < items.size()) os << ",";
            os << "\n";
        }
        os << "  ]\n}\n";
        return os.str();
    }

    inline bool ParseBookmarksJson(const std::string& jsonText, std::vector<BookmarkItem>& outItems)
    {
        ep_chrome_theme::JsonValue root;
        if (!ep_chrome_theme::ParseJson(jsonText, root) || root.type != ep_chrome_theme::JsonValue::Type::Object)
            return false;

        const auto* arr = root.Get("bookmarks");
        if (!arr || arr->type != ep_chrome_theme::JsonValue::Type::Array)
            return false;

        outItems.clear();
        for (const auto& elem : arr->arrVal)
        {
            BookmarkItem item;
            if (detail::ParseItemJson(elem, item, 0))
                outItems.push_back(std::move(item));
        }
        return true;
    }

    inline std::string ExportBookmarksHtml(const std::vector<BookmarkItem>& items)
    {
        std::ostringstream os;
        os << "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n"
           << "<!-- Explorer Patcher Extended Bookmark Export (Clover/Chrome Compatible) -->\n"
           << "<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=UTF-8\">\n"
           << "<TITLE>Explorer Patcher Extended Bookmarks</TITLE>\n"
           << "<H1>Bookmarks Bar</H1>\n"
           << "<DL><p>\n";
        detail::ExportHtmlList(items, os, 4);
        os << "</DL><p>\n";
        return os.str();
    }

    inline bool ImportBookmarksHtml(const std::string& html, std::vector<BookmarkItem>& outItems)
    {
        outItems.clear();
        std::vector<std::vector<BookmarkItem>*> stack;
        stack.push_back(&outItems);

        std::string lower = html;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

        size_t pos = 0;
        bool pendingFolder = false;
        while (pos < html.size())
        {
            size_t lt = html.find('<', pos);
            if (lt == std::string::npos) break;
            size_t gt = html.find('>', lt + 1);
            if (gt == std::string::npos) break;

            std::string tagLow = lower.substr(lt + 1, gt - lt - 1);
            // Trim leading spaces
            size_t firstNonWs = tagLow.find_first_not_of(" \t\r\n");
            if (firstNonWs != std::string::npos) tagLow.erase(0, firstNonWs);

            if (tagLow.rfind("h3", 0) == 0)
            {
                size_t closeTag = lower.find("</h3>", gt + 1);
                if (closeTag != std::string::npos)
                {
                    BookmarkItem folder;
                    folder.isFolder = true;
                    folder.title = HtmlUnescape(html.substr(gt + 1, closeTag - (gt + 1)));
                    stack.back()->push_back(std::move(folder));
                    pendingFolder = true;
                    pos = closeTag + 5;
                    continue;
                }
            }
            else if (tagLow.rfind("dl", 0) == 0)
            {
                if (pendingFolder && !stack.back()->empty() && stack.back()->back().isFolder)
                {
                    stack.push_back(&stack.back()->back().children);
                    pendingFolder = false;
                }
            }
            else if (tagLow.rfind("/dl", 0) == 0)
            {
                pendingFolder = false;
                if (stack.size() > 1)
                    stack.pop_back();
            }
            else if (tagLow.rfind("a ", 0) == 0 || tagLow.rfind("a\t", 0) == 0)
            {
                pendingFolder = false;
                size_t hrefPos = tagLow.find("href=");
                if (hrefPos != std::string::npos)
                {
                    std::string origTag = html.substr(lt + 1, gt - lt - 1);
                    if (firstNonWs != std::string::npos) origTag.erase(0, firstNonWs);
                    size_t valStart = hrefPos + 5;
                    std::string href;
                    if (valStart < origTag.size() && (origTag[valStart] == '"' || origTag[valStart] == '\''))
                    {
                        char q = origTag[valStart++];
                        size_t valEnd = origTag.find(q, valStart);
                        if (valEnd != std::string::npos)
                            href = origTag.substr(valStart, valEnd - valStart);
                    }
                    else
                    {
                        size_t valEnd = origTag.find_first_of(" \t\r\n>", valStart);
                        href = origTag.substr(valStart, valEnd == std::string::npos ? std::string::npos : valEnd - valStart);
                    }

                    size_t closeA = lower.find("</a>", gt + 1);
                    if (closeA != std::string::npos && !href.empty())
                    {
                        BookmarkItem bm;
                        bm.isFolder = false;
                        bm.target = FileUrlToPath(HtmlUnescape(href));
                        bm.title = HtmlUnescape(html.substr(gt + 1, closeA - (gt + 1)));
                        if (bm.title.empty()) bm.title = bm.target;
                        stack.back()->push_back(std::move(bm));
                        pos = closeA + 4;
                        continue;
                    }
                }
            }

            pos = gt + 1;
        }

        return !outItems.empty();
    }
} // namespace ep_bookmarks

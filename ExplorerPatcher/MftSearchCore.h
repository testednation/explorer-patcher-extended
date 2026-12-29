#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <regex>
#include <string>
#include <unordered_map>
#include <vector>

namespace ep_mft_search
{
    constexpr uint32_t kAttrDirectory = 0x10u; // FILE_ATTRIBUTE_DIRECTORY
    constexpr uint32_t kAttrHidden    = 0x02u; // FILE_ATTRIBUTE_HIDDEN
    constexpr uint32_t kAttrSystem    = 0x04u; // FILE_ATTRIBUTE_SYSTEM

    struct FileRecord
    {
        uint64_t frn          = 0;
        uint64_t parentFrn    = 0;
        uint32_t nameOffset   = 0;
        uint16_t nameLen      = 0;
        uint8_t  volumeIdx    = 0; // 0='A', 2='C', ...
        uint8_t  flags        = 0; // bit 0: alive, bit 1: hasSize/mtime
        uint32_t attributes   = 0;
        uint64_t fileSize     = 0;
        uint64_t modifiedTime = 0; // Windows FILETIME (100ns since 1601)
    };

    inline uint64_t MakeFrnKey(uint8_t volumeIdx, uint64_t frn)
    {
        return (static_cast<uint64_t>(volumeIdx) << 56) | (frn & 0x00FFFFFFFFFFFFFFULL);
    }

    inline std::wstring ToLowerWide(const std::wstring& s)
    {
        std::wstring out = s;
        for (wchar_t& c : out) c = static_cast<wchar_t>(std::towlower(c));
        return out;
    }

    inline bool GlobMatch(const wchar_t* text, size_t textLen, const wchar_t* pat, size_t patLen, bool caseSensitive)
    {
        size_t ti = 0, pi = 0, star = std::wstring::npos, match = 0;
        auto eq = [caseSensitive](wchar_t a, wchar_t b) -> bool
        {
            if (caseSensitive) return a == b;
            return std::towlower(a) == std::towlower(b);
        };
        while (ti < textLen)
        {
            if (pi < patLen && (pat[pi] == L'?' || eq(pat[pi], text[ti])))
            {
                ++ti; ++pi;
            }
            else if (pi < patLen && pat[pi] == L'*')
            {
                star = pi++;
                match = ti;
            }
            else if (star != std::wstring::npos)
            {
                pi = star + 1;
                ti = ++match;
            }
            else
            {
                return false;
            }
        }
        while (pi < patLen && pat[pi] == L'*') ++pi;
        return pi == patLen;
    }

    inline bool SubstringMatch(const wchar_t* text, size_t textLen, const wchar_t* needle, size_t needleLen, bool caseSensitive)
    {
        if (needleLen == 0) return true;
        if (needleLen > textLen) return false;
        if (caseSensitive)
        {
            for (size_t i = 0; i + needleLen <= textLen; ++i)
            {
                if (std::wmemcmp(text + i, needle, needleLen) == 0)
                    return true;
            }
            return false;
        }
        wchar_t first = static_cast<wchar_t>(std::towlower(needle[0]));
        for (size_t i = 0; i + needleLen <= textLen; ++i)
        {
            if (static_cast<wchar_t>(std::towlower(text[i])) == first)
            {
                bool ok = true;
                for (size_t j = 1; j < needleLen; ++j)
                {
                    if (static_cast<wchar_t>(std::towlower(text[i + j])) != static_cast<wchar_t>(std::towlower(needle[j])))
                    {
                        ok = false;
                        break;
                    }
                }
                if (ok) return true;
            }
        }
        return false;
    }

    inline bool PrefixMatch(const wchar_t* text, size_t textLen, const wchar_t* prefix, size_t prefixLen, bool caseSensitive)
    {
        if (prefixLen > textLen) return false;
        for (size_t i = 0; i < prefixLen; ++i)
        {
            wchar_t a = caseSensitive ? text[i] : static_cast<wchar_t>(std::towlower(text[i]));
            wchar_t b = caseSensitive ? prefix[i] : static_cast<wchar_t>(std::towlower(prefix[i]));
            if (a != b) return false;
        }
        return true;
    }

    // -------------------------------------------------------------------------
    // Everything / UltraSearch Compatible Query Parser
    // -------------------------------------------------------------------------
    enum class TermKind
    {
        NameSubstr,
        NameGlob,
        PathSubstr,
        Regex,
        ExtList,
        FolderOnly,
        FileOnly,
        SizeCmp
    };

    struct QueryTerm
    {
        TermKind kind = TermKind::NameSubstr;
        bool negated = false;
        std::wstring text;
        std::vector<std::wstring> exts; // lowercase without leading dot
        int sizeOp = 0;                 // -1 (<), 0 (==), 1 (>), -2 (<=), 2 (>=)
        uint64_t sizeBytes = 0;
        bool regexValid = false;
        std::wregex rx;
    };

    struct QueryClause // AND group of terms; multiple clauses are OR'ed
    {
        std::vector<QueryTerm> terms;
    };

    struct ParsedQuery
    {
        bool caseSensitive = false;
        std::wstring scopeDirLower; // Optional directory scope (e.g. "c:\dev\projects")
        std::vector<QueryClause> orClauses;
    };

    inline bool ParseSizeSpec(const std::wstring& raw, int& outOp, uint64_t& outBytes)
    {
        if (raw.empty()) return false;
        size_t pos = 0;
        outOp = 1; // default >
        if (raw[pos] == L'>')
        {
            ++pos;
            if (pos < raw.size() && raw[pos] == L'=') { outOp = 2; ++pos; }
            else outOp = 1;
        }
        else if (raw[pos] == L'<')
        {
            ++pos;
            if (pos < raw.size() && raw[pos] == L'=') { outOp = -2; ++pos; }
            else outOp = -1;
        }
        else if (raw[pos] == L'=')
        {
            outOp = 0;
            ++pos;
        }

        uint64_t num = 0;
        bool hasDigit = false;
        while (pos < raw.size() && raw[pos] >= L'0' && raw[pos] <= L'9')
        {
            num = num * 10ULL + static_cast<uint64_t>(raw[pos] - L'0');
            ++pos;
            hasDigit = true;
        }
        if (!hasDigit) return false;

        std::wstring unit = ToLowerWide(raw.substr(pos));
        uint64_t mult = 1ULL;
        if (unit == L"k" || unit == L"kb")      mult = 1024ULL;
        else if (unit == L"m" || unit == L"mb") mult = 1024ULL * 1024ULL;
        else if (unit == L"g" || unit == L"gb") mult = 1024ULL * 1024ULL * 1024ULL;
        outBytes = num * mult;
        return true;
    }

    inline ParsedQuery ParseSearchQuery(const std::wstring& input, const std::wstring& scopeDir = L"")
    {
        ParsedQuery pq;
        if (!scopeDir.empty())
        {
            pq.scopeDirLower = ToLowerWide(scopeDir);
            while (pq.scopeDirLower.size() > 3 && pq.scopeDirLower.back() == L'\\')
                pq.scopeDirLower.pop_back();
        }

        // Tokenize respecting quotes and '|' OR separators
        std::vector<std::wstring> tokens;
        size_t i = 0;
        while (i < input.size())
        {
            while (i < input.size() && std::iswspace(input[i])) ++i;
            if (i >= input.size()) break;
            if (input[i] == L'|')
            {
                tokens.emplace_back(L"|");
                ++i;
                continue;
            }
            std::wstring tok;
            bool inQuote = false;
            while (i < input.size())
            {
                wchar_t c = input[i];
                if (c == L'"')
                {
                    inQuote = !inQuote;
                    ++i;
                    continue;
                }
                if (!inQuote && (std::iswspace(c) || c == L'|'))
                    break;
                tok.push_back(c);
                ++i;
            }
            if (!tok.empty()) tokens.push_back(std::move(tok));
        }

        QueryClause cur;
        for (const auto& rawTok : tokens)
        {
            if (rawTok == L"|")
            {
                if (!cur.terms.empty())
                {
                    pq.orClauses.push_back(std::move(cur));
                    cur = QueryClause{};
                }
                continue;
            }

            std::wstring tok = rawTok;
            bool neg = false;
            if (!tok.empty() && tok[0] == L'!' && tok.size() > 1)
            {
                neg = true;
                tok.erase(tok.begin());
            }

            std::wstring low = ToLowerWide(tok);
            if (low == L"case:")
            {
                pq.caseSensitive = true;
                continue;
            }

            QueryTerm qt;
            qt.negated = neg;

            if (low == L"folder:" || low == L"dir:")
            {
                qt.kind = TermKind::FolderOnly;
            }
            else if (low == L"file:")
            {
                qt.kind = TermKind::FileOnly;
            }
            else if (low.rfind(L"ext:", 0) == 0 && tok.size() > 4)
            {
                qt.kind = TermKind::ExtList;
                std::wstring rest = low.substr(4);
                size_t p = 0;
                while (p < rest.size())
                {
                    size_t sep = rest.find_first_of(L";,", p);
                    std::wstring ext = (sep == std::wstring::npos) ? rest.substr(p) : rest.substr(p, sep - p);
                    if (!ext.empty() && ext[0] == L'.') ext.erase(ext.begin());
                    if (!ext.empty()) qt.exts.push_back(std::move(ext));
                    if (sep == std::wstring::npos) break;
                    p = sep + 1;
                }
            }
            else if (low.rfind(L"path:", 0) == 0 && tok.size() > 5)
            {
                qt.kind = TermKind::PathSubstr;
                qt.text = tok.substr(5);
            }
            else if (low.rfind(L"size:", 0) == 0 && tok.size() > 5)
            {
                qt.kind = TermKind::SizeCmp;
                if (!ParseSizeSpec(tok.substr(5), qt.sizeOp, qt.sizeBytes))
                    continue;
            }
            else if (low.rfind(L"regex:", 0) == 0 && tok.size() > 6)
            {
                qt.kind = TermKind::Regex;
                qt.text = tok.substr(6);
                try
                {
                    auto flags = std::regex_constants::ECMAScript;
                    if (!pq.caseSensitive) flags |= std::regex_constants::icase;
                    qt.rx = std::wregex(qt.text, flags);
                    qt.regexValid = true;
                }
                catch (...)
                {
                    qt.regexValid = false;
                }
            }
            else if (tok.find(L'*') != std::wstring::npos || tok.find(L'?') != std::wstring::npos)
            {
                qt.kind = TermKind::NameGlob;
                qt.text = tok;
            }
            else
            {
                qt.kind = TermKind::NameSubstr;
                qt.text = tok;
            }

            cur.terms.push_back(std::move(qt));
        }
        if (!cur.terms.empty())
            pq.orClauses.push_back(std::move(cur));

        return pq;
    }

    // -------------------------------------------------------------------------
    // Compact In-Memory NTFS MFT Index + Binary Snapshot Serialization
    // -------------------------------------------------------------------------
    struct SearchHit
    {
        uint32_t recordIndex = 0;
        int score = 0;
    };

    class MftIndex
    {
    public:
        void Clear()
        {
            records_.clear();
            namePool_.clear();
            frnMap_.clear();
            aliveCount_ = 0;
        }

        void Reserve(size_t estRecords)
        {
            records_.reserve(estRecords);
            namePool_.reserve(estRecords * 24);
            frnMap_.reserve(estRecords);
        }

        uint32_t AddOrUpdate(
            uint8_t volumeIdx,
            uint64_t frn,
            uint64_t parentFrn,
            const std::wstring& name,
            uint32_t attributes,
            uint64_t fileSize = 0,
            uint64_t modifiedTime = 0,
            bool hasMeta = false)
        {
            if (name.empty() || name.size() > 65535) return UINT32_MAX;
            uint64_t key = MakeFrnKey(volumeIdx, frn);

            uint32_t nameOff = static_cast<uint32_t>(namePool_.size());
            namePool_.append(name);
            namePool_.push_back(L'\0');

            auto it = frnMap_.find(key);
            if (it != frnMap_.end())
            {
                auto& rec = records_[it->second];
                if ((rec.flags & 1u) == 0) ++aliveCount_;
                rec.parentFrn    = parentFrn;
                rec.nameOffset   = nameOff;
                rec.nameLen      = static_cast<uint16_t>(name.size());
                rec.attributes   = attributes;
                rec.flags        = static_cast<uint8_t>(1u | (hasMeta ? 2u : 0u));
                if (hasMeta)
                {
                    rec.fileSize     = fileSize;
                    rec.modifiedTime = modifiedTime;
                }
                return it->second;
            }

            FileRecord rec;
            rec.frn          = frn;
            rec.parentFrn    = parentFrn;
            rec.nameOffset   = nameOff;
            rec.nameLen      = static_cast<uint16_t>(name.size());
            rec.volumeIdx    = volumeIdx;
            rec.flags        = static_cast<uint8_t>(1u | (hasMeta ? 2u : 0u));
            rec.attributes   = attributes;
            rec.fileSize     = fileSize;
            rec.modifiedTime = modifiedTime;

            uint32_t idx = static_cast<uint32_t>(records_.size());
            records_.push_back(rec);
            frnMap_[key] = idx;
            ++aliveCount_;
            return idx;
        }

        void MarkDeleted(uint8_t volumeIdx, uint64_t frn)
        {
            auto it = frnMap_.find(MakeFrnKey(volumeIdx, frn));
            if (it != frnMap_.end())
            {
                auto& rec = records_[it->second];
                if (rec.flags & 1u)
                {
                    rec.flags &= static_cast<uint8_t>(~1u);
                    if (aliveCount_ > 0) --aliveCount_;
                }
            }
        }

        size_t AliveCount() const { return aliveCount_; }
        size_t RecordCount() const { return records_.size(); }

        const FileRecord& GetRecord(uint32_t idx) const { return records_[idx]; }
        FileRecord& GetRecordMutable(uint32_t idx) { return records_[idx]; }

        const wchar_t* GetNamePtr(const FileRecord& rec) const
        {
            return namePool_.data() + rec.nameOffset;
        }

        std::wstring GetName(uint32_t idx) const
        {
            const auto& rec = records_[idx];
            return std::wstring(namePool_.data() + rec.nameOffset, rec.nameLen);
        }

        std::wstring ResolveParentPath(uint32_t idx) const
        {
            const auto& rec = records_[idx];
            std::vector<uint32_t> chain;
            chain.reserve(16);

            uint64_t curParent = rec.parentFrn;
            uint8_t vol = rec.volumeIdx;
            for (int depth = 0; depth < 64; ++depth)
            {
                auto it = frnMap_.find(MakeFrnKey(vol, curParent));
                if (it == frnMap_.end()) break;
                uint32_t pIdx = it->second;
                const auto& pRec = records_[pIdx];
                if (pRec.frn == pRec.parentFrn) break; // root
                chain.push_back(pIdx);
                if (pRec.parentFrn == curParent) break;
                curParent = pRec.parentFrn;
            }

            std::wstring path;
            path.reserve(128);
            path.push_back(static_cast<wchar_t>(L'A' + vol));
            path.push_back(L':');
            for (auto it = chain.rbegin(); it != chain.rend(); ++it)
            {
                path.push_back(L'\\');
                const auto& pRec = records_[*it];
                path.append(namePool_.data() + pRec.nameOffset, pRec.nameLen);
            }
            if (path.size() == 2) path.push_back(L'\\');
            return path;
        }

        std::wstring ResolveFullPath(uint32_t idx) const
        {
            std::wstring parent = ResolveParentPath(idx);
            const auto& rec = records_[idx];
            if (!parent.empty() && parent.back() != L'\\')
                parent.push_back(L'\\');
            parent.append(namePool_.data() + rec.nameOffset, rec.nameLen);
            return parent;
        }

        // Fast instant search returning up to maxResults ranked record indices
        void Search(const ParsedQuery& q, std::vector<SearchHit>& outHits, size_t maxResults = 1000) const
        {
            outHits.clear();
            if (records_.empty()) return;

            const bool hasScope = !q.scopeDirLower.empty();
            const bool emptyQuery = q.orClauses.empty();

            for (uint32_t idx = 0; idx < static_cast<uint32_t>(records_.size()); ++idx)
            {
                const auto& rec = records_[idx];
                if ((rec.flags & 1u) == 0) continue;

                const wchar_t* namePtr = namePool_.data() + rec.nameOffset;
                const size_t nameLen = rec.nameLen;

                // Skip NTFS internal metafiles ($MFT, $LogFile, etc.)
                if (nameLen > 0 && namePtr[0] == L'$') continue;

                int bestScore = -1;
                std::wstring cachedFullPath;
                bool fullPathResolved = false;

                auto getFullPath = [&]() -> const std::wstring&
                {
                    if (!fullPathResolved)
                    {
                        cachedFullPath = ResolveFullPath(idx);
                        fullPathResolved = true;
                    }
                    return cachedFullPath;
                };

                if (emptyQuery)
                {
                    bestScore = (rec.attributes & kAttrDirectory) ? 10 : 5;
                }
                else
                {
                    for (const auto& clause : q.orClauses)
                    {
                        bool clauseOk = true;
                        int score = 0;

                        for (const auto& term : clause.terms)
                        {
                            bool matched = false;
                            switch (term.kind)
                            {
                            case TermKind::FolderOnly:
                                matched = (rec.attributes & kAttrDirectory) != 0;
                                break;
                            case TermKind::FileOnly:
                                matched = (rec.attributes & kAttrDirectory) == 0;
                                break;
                            case TermKind::ExtList:
                            {
                                if ((rec.attributes & kAttrDirectory) == 0)
                                {
                                    // Find last '.'
                                    const wchar_t* dot = nullptr;
                                    for (size_t k = nameLen; k > 0; --k)
                                    {
                                        if (namePtr[k - 1] == L'.') { dot = namePtr + k; break; }
                                    }
                                    if (dot && dot < namePtr + nameLen)
                                    {
                                        std::wstring ext = ToLowerWide(std::wstring(dot, static_cast<size_t>((namePtr + nameLen) - dot)));
                                        for (const auto& wanted : term.exts)
                                            if (ext == wanted) { matched = true; break; }
                                    }
                                }
                                break;
                            }
                            case TermKind::SizeCmp:
                            {
                                if ((rec.attributes & kAttrDirectory) == 0)
                                {
                                    if (term.sizeOp == 1)       matched = rec.fileSize > term.sizeBytes;
                                    else if (term.sizeOp == 2)  matched = rec.fileSize >= term.sizeBytes;
                                    else if (term.sizeOp == -1) matched = rec.fileSize < term.sizeBytes;
                                    else if (term.sizeOp == -2) matched = rec.fileSize <= term.sizeBytes;
                                    else                        matched = rec.fileSize == term.sizeBytes;
                                }
                                break;
                            }
                            case TermKind::NameGlob:
                                matched = GlobMatch(namePtr, nameLen, term.text.data(), term.text.size(), q.caseSensitive);
                                if (matched) score += 40;
                                break;
                            case TermKind::NameSubstr:
                                matched = SubstringMatch(namePtr, nameLen, term.text.data(), term.text.size(), q.caseSensitive);
                                if (matched)
                                {
                                    if (nameLen == term.text.size()) score += 100;
                                    else if (PrefixMatch(namePtr, nameLen, term.text.data(), term.text.size(), q.caseSensitive)) score += 60;
                                    else score += 20;
                                }
                                break;
                            case TermKind::PathSubstr:
                            {
                                const auto& fp = getFullPath();
                                matched = SubstringMatch(fp.data(), fp.size(), term.text.data(), term.text.size(), q.caseSensitive);
                                if (matched) score += 25;
                                break;
                            }
                            case TermKind::Regex:
                                if (term.regexValid)
                                {
                                    matched = std::regex_search(namePtr, namePtr + nameLen, term.rx);
                                    if (matched) score += 35;
                                }
                                break;
                            }

                            if (term.negated) matched = !matched;
                            if (!matched) { clauseOk = false; break; }
                        }

                        if (clauseOk)
                        {
                            if (rec.attributes & kAttrDirectory) score += 5;
                            if (score > bestScore) bestScore = score;
                            break;
                        }
                    }
                }

                if (bestScore < 0) continue;

                if (hasScope)
                {
                    const auto& fp = getFullPath();
                    if (fp.size() < q.scopeDirLower.size()) continue;
                    if (!PrefixMatch(fp.data(), fp.size(), q.scopeDirLower.data(), q.scopeDirLower.size(), false))
                        continue;
                    if (fp.size() > q.scopeDirLower.size() && q.scopeDirLower.back() != L'\\' && fp[q.scopeDirLower.size()] != L'\\')
                        continue;
                }

                outHits.push_back({ idx, bestScore });
                if (outHits.size() >= maxResults * 4)
                    break;
            }

            std::stable_sort(outHits.begin(), outHits.end(), [&](const SearchHit& a, const SearchHit& b)
            {
                if (a.score != b.score) return a.score > b.score;
                return records_[a.recordIndex].nameLen < records_[b.recordIndex].nameLen;
            });
            if (outHits.size() > maxResults)
                outHits.resize(maxResults);
        }

        // Compact binary cache serialization (magic "EPMF", version 1)
        static constexpr uint32_t kCacheMagic = 0x464D5045u; // 'EPMF'
        static constexpr uint32_t kCacheVer   = 1u;

        bool SerializeBinary(std::vector<uint8_t>& out) const
        {
            out.clear();
            uint32_t recCount  = static_cast<uint32_t>(records_.size());
            uint32_t poolChars = static_cast<uint32_t>(namePool_.size());
            size_t totalBytes = 16 + static_cast<size_t>(recCount) * sizeof(FileRecord) + static_cast<size_t>(poolChars) * sizeof(wchar_t);
            out.resize(totalBytes);

            uint8_t* p = out.data();
            auto writeU32 = [&](uint32_t v) { std::memcpy(p, &v, 4); p += 4; };
            writeU32(kCacheMagic);
            writeU32(kCacheVer);
            writeU32(recCount);
            writeU32(poolChars);
            if (recCount > 0)
            {
                std::memcpy(p, records_.data(), static_cast<size_t>(recCount) * sizeof(FileRecord));
                p += static_cast<size_t>(recCount) * sizeof(FileRecord);
            }
            if (poolChars > 0)
            {
                std::memcpy(p, namePool_.data(), static_cast<size_t>(poolChars) * sizeof(wchar_t));
            }
            return true;
        }

        bool DeserializeBinary(const uint8_t* data, size_t len)
        {
            Clear();
            if (!data || len < 16) return false;
            uint32_t magic = 0, ver = 0, recCount = 0, poolChars = 0;
            std::memcpy(&magic,     data + 0,  4);
            std::memcpy(&ver,       data + 4,  4);
            std::memcpy(&recCount,  data + 8,  4);
            std::memcpy(&poolChars, data + 12, 4);
            if (magic != kCacheMagic || ver != kCacheVer) return false;

            size_t recBytes  = static_cast<size_t>(recCount) * sizeof(FileRecord);
            size_t poolBytes = static_cast<size_t>(poolChars) * sizeof(wchar_t);
            if (16 + recBytes + poolBytes != len) return false;

            records_.resize(recCount);
            if (recCount > 0) std::memcpy(records_.data(), data + 16, recBytes);
            namePool_.resize(poolChars);
            if (poolChars > 0) std::memcpy(namePool_.data(), data + 16 + recBytes, poolBytes);

            frnMap_.reserve(recCount);
            aliveCount_ = 0;
            for (uint32_t i = 0; i < recCount; ++i)
            {
                const auto& r = records_[i];
                if (static_cast<size_t>(r.nameOffset) + r.nameLen > namePool_.size())
                {
                    Clear();
                    return false;
                }
                frnMap_[MakeFrnKey(r.volumeIdx, r.frn)] = i;
                if (r.flags & 1u) ++aliveCount_;
            }
            return true;
        }

    private:
        std::vector<FileRecord> records_;
        std::wstring namePool_;
        std::unordered_map<uint64_t, uint32_t> frnMap_;
        size_t aliveCount_ = 0;
    };
} // namespace ep_mft_search
